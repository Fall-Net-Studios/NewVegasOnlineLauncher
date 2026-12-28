#include "DLLGuard.h"
#include "SystemUtils.h"
#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>
#include <iterator>
#include <windows.h>

extern bool g_NVRAllowedThisLaunch;
extern bool g_NVGXAllowedThisLaunch;
namespace fs = std::filesystem;

namespace fs = std::filesystem;

static void CollectImportedDlls(const std::filesystem::path& exePath, std::vector<std::string>& out) {
    std::ifstream file(exePath, std::ios::binary);
    if (!file) return;
    std::vector<char> buf((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());

    auto at = [&](size_t off, size_t size) -> const char* {
        return (size <= buf.size() && off <= buf.size() - size) ? buf.data() + off : nullptr;
    };

    const char* dosRaw = at(0, sizeof(IMAGE_DOS_HEADER));
    if (!dosRaw) return;
    auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(dosRaw);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew < 0) return;

    const char* ntRaw = at(static_cast<size_t>(dos->e_lfanew), sizeof(IMAGE_NT_HEADERS32));
    if (!ntRaw) return;
    auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(ntRaw);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return;

    DWORD importRVA = 0;
    if (nt->OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR32_MAGIC) {
        importRVA = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;
    }
    else if (nt->OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC) {
        const char* nt64Raw = at(static_cast<size_t>(dos->e_lfanew), sizeof(IMAGE_NT_HEADERS64));
        if (!nt64Raw) return;
        auto* nt64 = reinterpret_cast<const IMAGE_NT_HEADERS64*>(nt64Raw);
        importRVA = nt64->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;
    }
    else return;
    if (importRVA == 0) return;

    const WORD sectionCount = nt->FileHeader.NumberOfSections;
    const size_t sectionsOff = static_cast<size_t>(dos->e_lfanew)
        + offsetof(IMAGE_NT_HEADERS32, OptionalHeader) + nt->FileHeader.SizeOfOptionalHeader;
    const char* sectionsRaw = at(sectionsOff, sizeof(IMAGE_SECTION_HEADER) * sectionCount);
    if (!sectionsRaw) return;
    auto* sections = reinterpret_cast<const IMAGE_SECTION_HEADER*>(sectionsRaw);

    auto toOffset = [&](DWORD rva) -> size_t {
        for (WORD i = 0; i < sectionCount; ++i) {
            const IMAGE_SECTION_HEADER& s = sections[i];
            const DWORD span = (s.Misc.VirtualSize > s.SizeOfRawData) ? s.Misc.VirtualSize : s.SizeOfRawData;
            if (rva >= s.VirtualAddress && rva < s.VirtualAddress + span)
                return s.PointerToRawData + (rva - s.VirtualAddress);
        }
        return 0;
    };

    size_t descOff = toOffset(importRVA);
    if (descOff == 0) return;

    for (int guard = 0; guard < 512; ++guard, descOff += sizeof(IMAGE_IMPORT_DESCRIPTOR)) {
        const char* descRaw = at(descOff, sizeof(IMAGE_IMPORT_DESCRIPTOR));
        if (!descRaw) break;
        auto* desc = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(descRaw);
        if (desc->Name == 0) break;

        const size_t nameOff = toOffset(desc->Name);
        if (nameOff == 0 || nameOff >= buf.size()) continue;

        const char* raw = buf.data() + nameOff;
        const size_t name_len = strnlen(raw, buf.size() - nameOff);
        if (name_len == 0) continue;

        std::string name(raw, name_len);
        std::transform(name.begin(), name.end(), name.begin(), ::tolower);
        if (std::find(out.begin(), out.end(), name) == out.end()) out.push_back(name);
    }
}

static bool IsDll(const fs::path& p) {
    return _wcsicmp(p.extension().c_str(), L".dll") == 0;
}

static bool IsX86Image(const fs::path& p) {
    std::ifstream file(p, std::ios::binary);
    if (!file) return true;
    IMAGE_DOS_HEADER dos{};
    if (!file.read(reinterpret_cast<char*>(&dos), sizeof(dos)) || dos.e_magic != IMAGE_DOS_SIGNATURE
        || dos.e_lfanew <= 0) return true;
    file.seekg(dos.e_lfanew);
    DWORD signature = 0;
    IMAGE_FILE_HEADER header{};
    if (!file.read(reinterpret_cast<char*>(&signature), sizeof(signature)) || signature != IMAGE_NT_SIGNATURE)
        return true;
    if (!file.read(reinterpret_cast<char*>(&header), sizeof(header))) return true;
    return header.Machine == IMAGE_FILE_MACHINE_I386;
}

static bool IsWindowsLibrary(const std::string& name) {
    const std::wstring wide(name.begin(), name.end());
    wchar_t dir[MAX_PATH];
    UINT n = GetSystemWow64DirectoryW(dir, MAX_PATH);
    if (n > 0 && n < MAX_PATH && GetFileAttributesW((std::wstring(dir) + L"\\" + wide).c_str()) != INVALID_FILE_ATTRIBUTES) return true;
    n = GetSystemDirectoryW(dir, MAX_PATH);
    if (n > 0 && n < MAX_PATH && GetFileAttributesW((std::wstring(dir) + L"\\" + wide).c_str()) != INVALID_FILE_ATTRIBUTES) return true;
    return false;
}

DLLGuard::DLLGuard(const fs::path& root) : fnvRoot(root), armed(false) {
    backupRootFolder = fnvRoot / "NVO_DLL_Backups" / "Root";
    backupNvseFolder = fnvRoot / "NVO_DLL_Backups" / "NVSE";

    CollectImportedDlls(fnvRoot / "FalloutNV.exe", requiredByGame);
    CollectImportedDlls(fnvRoot / "nvse_loader.exe", requiredByGame);

    requiredByGame.erase(std::remove_if(requiredByGame.begin(), requiredByGame.end(),
        [](const std::string& name) { return IsWindowsLibrary(name); }), requiredByGame.end());
}


DLLGuard::~DLLGuard() {
    restore();
}

bool DLLGuard::isVanillaDLL(const std::string& name) {
    std::string lowerName = name;
    std::transform(lowerName.begin(), lowerName.end(), lowerName.begin(), ::tolower);

    if (g_NVRAllowedThisLaunch && (lowerName == "newvegasreloaded.dll")) {
        return true;
    }

    if (g_NVGXAllowedThisLaunch && (lowerName == "nvgx.dll" || lowerName == "newvegasreloaded.dll")) {
        return true;
    }

    for (const auto& needed : requiredByGame) {
        if (lowerName == needed) return true;
    }

    static const std::vector<std::string> whitelist = {
        "binkw32.dll", "libvorbis.dll", "libvorbisfile.dll", "steam_api.dll",
        "nvse_1_4.dll", "nvse_1_4ng.dll", "nvse_steam_loader.dll", "nvse_dbg.dll", "nvse_editor_1_4.dll",

        "libcurl.dll", "d3d9.dll",
        "d3dcompiler_43.dll", "d3dcompiler_46.dll", "d3dcompiler_47.dll", "dinput8.dll",

        "nvoph2.dll", "discord_game_sdk.dll",

        "crashlogger.dll",
        "fallout shader loader.dll",
        "jip_nvse.dll",
        "johnnyguitar.dll",
        "knvse.dll",
        "lodflickerfix.dll",
        "nvse_stewie_tweaks.dll",
        "nvtf.dll",
        "showoffnvse.dll",
        "ui_organizer.dll",
        "vanillaplusterrain.dll",

        "zlib1.dll",

        "atimgpud.dll",
        "gdffalloutnv.dll",
        "ssce5432.dll",

        "galaxy.dll",
        "galaxy64.dll",
        "galaxypeer.dll",
        "galaxywrp.dll",
    };

    for (const auto& w : whitelist) {
        if (lowerName == w) return true;
    }

    for (const auto& extra : allowedExtraDlls()) {
        std::string lowerExtra = extra;
        std::transform(lowerExtra.begin(), lowerExtra.end(), lowerExtra.begin(), ::tolower);
        if (lowerName == lowerExtra) return true;
    }

    for (const auto& agreed : extraAllowed)
        if (lowerName == agreed) return true;

    return false;
}

void DLLGuard::hideNonVanilla() {
    std::error_code ec;
    hidden.clear();
    fs::create_directories(backupRootFolder, ec);
    fs::create_directories(backupNvseFolder, ec);

    for (const auto& entry : fs::directory_iterator(fnvRoot, ec)) {
        if (entry.is_regular_file() && IsDll(entry.path()) && IsX86Image(entry.path())) {
            if (!isVanillaDLL(entry.path().filename().string())) {
                fs::path dest = backupRootFolder / entry.path().filename();
                fs::remove(dest, ec);
                fs::rename(entry.path(), dest, ec);
                hidden.push_back(entry.path().filename().string());
            }
        }
    }

    fs::path nvsePlugins = fnvRoot / "Data" / "NVSE" / "Plugins";
    if (fs::exists(nvsePlugins, ec)) {
        for (const auto& entry : fs::directory_iterator(nvsePlugins, ec)) {
            if (entry.is_regular_file() && IsDll(entry.path()) && IsX86Image(entry.path())) {
                if (!isVanillaDLL(entry.path().filename().string())) {
                    fs::path dest = backupNvseFolder / entry.path().filename();
                    fs::remove(dest, ec);
                    fs::rename(entry.path(), dest, ec);
                    hidden.push_back(entry.path().filename().string());
                }
            }
        }
    }
    if (hideLoose) hideLooseFiles();
    armed = true;
}

static const char* const kLooseFolders[] = { "Data/NVSE/Plugins/scripts", "Data/MCM", "Data/NVSE/Plugins/tweaks/inis" };

void DLLGuard::hideLooseFiles() {
    std::error_code ec;
    const fs::path backup = fnvRoot / "NVO_DLL_Backups" / "Loose";
    for (const char* folder : kLooseFolders) {
        const fs::path dir = fnvRoot / folder;
        if (!fs::exists(dir, ec)) continue;
        std::vector<fs::path> files;
        for (auto it = fs::recursive_directory_iterator(dir, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
            if (it->is_regular_file(ec)) files.push_back(it->path());
        for (const auto& f : files) {
            const fs::path rel = fs::relative(f, fnvRoot, ec);
            if (ec) continue;
            const std::u8string u = rel.generic_u8string();
            std::string relLower(reinterpret_cast<const char*>(u.data()), u.size());
            for (char& c : relLower) c = (char)std::tolower((unsigned char)c);
            if (std::find(keepLoose.begin(), keepLoose.end(), relLower) != keepLoose.end()) continue;
            const fs::path dest = backup / rel;
            fs::create_directories(dest.parent_path(), ec);
            fs::remove(dest, ec);
            fs::rename(f, dest, ec);
            if (!ec) looseHidden++;
        }
    }
}

void DLLGuard::recordNVODLLs() {
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(fnvRoot, ec)) {
        if (entry.is_regular_file() && IsDll(entry.path())) {
            if (!isVanillaDLL(entry.path().filename().string())) nvoDlls.push_back(entry.path());
        }
    }
    fs::path nvsePlugins = fnvRoot / "Data" / "NVSE" / "Plugins";
    if (fs::exists(nvsePlugins, ec)) {
        for (const auto& entry : fs::directory_iterator(nvsePlugins, ec)) {
            if (entry.is_regular_file() && IsDll(entry.path())) {
                if (!isVanillaDLL(entry.path().filename().string())) nvoDlls.push_back(entry.path());
            }
        }
    }
}

void DLLGuard::restore() {
    if (!armed) return;
    std::error_code ec;
    putBack();
    armed = false;
}

void DLLGuard::putBack() {
    std::error_code ec;

    if (fs::exists(backupRootFolder, ec)) {
        for (const auto& entry : fs::directory_iterator(backupRootFolder, ec)) {
            fs::path dest = fnvRoot / entry.path().filename();
            fs::remove(dest, ec);
            fs::rename(entry.path(), dest, ec);
        }
    }

    fs::path nvsePlugins = fnvRoot / "Data" / "NVSE" / "Plugins";
    fs::create_directories(nvsePlugins, ec);
    if (fs::exists(backupNvseFolder, ec)) {
        for (const auto& entry : fs::directory_iterator(backupNvseFolder, ec)) {
            fs::path dest = nvsePlugins / entry.path().filename();
            fs::remove(dest, ec);
            fs::rename(entry.path(), dest, ec);
        }
    }

    const fs::path loose = fnvRoot / "NVO_DLL_Backups" / "Loose";
    if (fs::exists(loose, ec)) {
        std::vector<fs::path> files;
        for (auto it = fs::recursive_directory_iterator(loose, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
            if (it->is_regular_file(ec)) files.push_back(it->path());
        for (const auto& f : files) {
            const fs::path dest = fnvRoot / fs::relative(f, loose, ec);
            fs::create_directories(dest.parent_path(), ec);
            fs::remove(dest, ec);
            fs::rename(f, dest, ec);
        }
    }

    fs::remove_all(fnvRoot / "NVO_DLL_Backups", ec);
}

bool DLLGuard::recoverStranded(const fs::path& root) {
    std::error_code ec;
    if (!fs::exists(root / "NVO_DLL_Backups", ec)) return false;

    DLLGuard guard(root);
    guard.putBack();
    return true;
}
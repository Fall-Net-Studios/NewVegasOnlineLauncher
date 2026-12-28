#include "SystemUtils.h"
#include <TlHelp32.h>
#include <algorithm>
#include <fstream>
#include <vector>
#include <wincrypt.h>
#include <iomanip>
#include <sstream>
#include <cstring>
#include <cstdint>
#pragma comment(lib, "advapi32.lib")

std::string CalculateFileSHA256(const std::wstring& filename) {
    HCRYPTPROV hProv = 0;
    HCRYPTHASH hHash = 0;
    HANDLE hFile = CreateFileW(filename.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (hFile == INVALID_HANDLE_VALUE) return "";

    if (!CryptAcquireContext(&hProv, NULL, NULL, PROV_RSA_AES, CRYPT_VERIFYCONTEXT)) {
        CloseHandle(hFile);
        return "";
    }

    if (!CryptCreateHash(hProv, CALG_SHA_256, 0, 0, &hHash)) {
        CryptReleaseContext(hProv, 0);
        CloseHandle(hFile);
        return "";
    }

    BYTE buffer[8192];
    DWORD bytesRead = 0;
    while (ReadFile(hFile, buffer, sizeof(buffer), &bytesRead, NULL) && bytesRead > 0) {
        CryptHashData(hHash, buffer, bytesRead, 0);
    }

    BYTE hash[32];
    DWORD hashLen = 32;
    CryptGetHashParam(hHash, HP_HASHVAL, hash, &hashLen, 0);

    std::stringstream ss;
    for (DWORD i = 0; i < hashLen; i++) {
        ss << std::hex << std::setw(2) << std::setfill('0') << (int)hash[i];
    }

    CryptDestroyHash(hHash);
    CryptReleaseContext(hProv, 0);
    CloseHandle(hFile);

    return ss.str();
}

namespace fs = std::filesystem;

bool runProcessAndWait(const std::wstring& cmdLine) {
    std::vector<wchar_t> buf(cmdLine.begin(), cmdLine.end());
    buf.push_back(L'\0');
    STARTUPINFOW si{}; PROCESS_INFORMATION pi{}; si.cb = sizeof(si);
    if (!CreateProcessW(nullptr, buf.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) return false;
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD exitCode = 1; GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
    return exitCode == 0;
}

bool backupFile(const fs::path& src, const fs::path& backup) {
    std::error_code ec; fs::create_directories(backup.parent_path(), ec); ec.clear();
    fs::copy_file(src, backup, fs::copy_options::overwrite_existing, ec);
    return !ec;
}

bool restoreFile(const fs::path& backup, const fs::path& target) {
    std::error_code ec; if (!fs::exists(backup, ec)) return false; ec.clear();
    fs::copy_file(backup, target, fs::copy_options::overwrite_existing, ec);
    return !ec;
}

const std::vector<std::string>& vanillaMasters() {
    static const std::vector<std::string> masters = {
        "FalloutNV.esm", "DeadMoney.esm", "HonestHearts.esm",
        "OldWorldBlues.esm", "LonesomeRoad.esm", "GunRunnersArsenal.esm",
        "CaravanPack.esm", "ClassicPack.esm", "MercenaryPack.esm", "TribalPack.esm"
    };
    return masters;
}

static const std::vector<std::string>& builtInPlugins() {
    static const std::vector<std::string> plugins = {
        "NVOPlr.esp",
        "Titans of The New West.esp",
        "T60StandardPowerArmor.esp",
        "NVOVendors.esp",
        "NVOPerks.esp",
        "NVOFactionCustom.esp"
    };
    return plugins;
}

static std::vector<std::string> g_ListedPlugins;
static std::vector<std::string> g_ListedDlls;

static std::string trimEnds(std::string s) {
    const char* ws = " \t\r\n";
    const size_t a = s.find_first_not_of(ws);
    if (a == std::string::npos) return "";
    const size_t b = s.find_last_not_of(ws);
    return s.substr(a, b - a + 1);
}

static std::string lowered(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
        [](unsigned char ch) { return (char)::tolower(ch); });
    return s;
}

static bool endsWith(const std::string& s, const char* suffix) {
    const std::string low = lowered(s);
    const size_t n = std::strlen(suffix);
    return low.size() > n && low.compare(low.size() - n, n, suffix) == 0;
}

static bool nameIsSane(const std::string& name) {
    if (name.empty() || name.size() > 128) return false;
    if (name.find("..") != std::string::npos) return false;
    for (unsigned char ch : name) {
        if (ch < 0x20) return false;
        if (ch == '/' || ch == '\\' || ch == ':' || ch == '*'
            || ch == '?' || ch == '<' || ch == '>' || ch == '|' || ch == '"') return false;
    }
    return true;
}

static bool alreadyListed(const std::vector<std::string>& list, const std::string& name) {
    const std::string low = lowered(name);
    for (const auto& have : list) if (lowered(have) == low) return true;
    return false;
}

AllowedListResult applyAllowedList(const std::string& text) {
    AllowedListResult result;

    std::vector<std::string> plugins, dlls;
    std::istringstream in(text);
    std::string line;
    bool firstLine = true;

    while (std::getline(in, line)) {
        if (firstLine && line.size() >= 3 && (unsigned char)line[0] == 0xEF
            && (unsigned char)line[1] == 0xBB && (unsigned char)line[2] == 0xBF) {
            line.erase(0, 3);
        }
        firstLine = false;

        const size_t hash = line.find('#');
        if (hash != std::string::npos) line.erase(hash);

        line = trimEnds(line);
        if (line.empty() || line[0] == '[') continue;

        const bool isPlugin = endsWith(line, ".esp") || endsWith(line, ".esm");
        const bool isDll = endsWith(line, ".dll");
        if (!isPlugin && !isDll) continue;

        if (!nameIsSane(line)) {
            result.why = "'" + line.substr(0, 40) + "' is not a plain filename";
            return result;
        }

        if (isPlugin) {
            if (alreadyListed(vanillaMasters(), line)) continue;
            if (!alreadyListed(plugins, line)) plugins.push_back(line);
        }
        else if (!alreadyListed(dlls, line)) {
            dlls.push_back(line);
        }
    }

    if (plugins.empty()) {
        result.why = "it names no plugins";
        return result;
    }
    if (!alreadyListed(plugins, "NVOPlr.esp")) {
        result.why = "it does not name NVOPlr.esp";
        return result;
    }
    if (plugins.size() > 200 || dlls.size() > 200) {
        result.why = "it is longer than anything this could really be";
        return result;
    }

    g_ListedPlugins = plugins;
    g_ListedDlls = dlls;

    result.ok = true;
    result.plugins = plugins.size();
    result.dlls = dlls.size();
    return result;
}

const std::vector<std::string>& nvoPlugins() {
    return g_ListedPlugins.empty() ? builtInPlugins() : g_ListedPlugins;
}

const std::vector<std::string>& allowedExtraDlls() {
    return g_ListedDlls;
}

std::vector<std::string> nvoPluginsToRemove() {
    std::vector<std::string> all = builtInPlugins();
    for (const auto& name : g_ListedPlugins)
        if (!alreadyListed(all, name)) all.push_back(name);
    return all;
}

std::vector<std::string> nvoPluginsThatCanLoad(const fs::path& dataFolder,
    std::vector<std::string>* droppedOut) {

    std::vector<std::string> keep;
    for (const auto& name : nvoPlugins())
        if (fs::exists(dataFolder / name)) keep.push_back(name);

    bool changed = true;
    while (changed) {
        changed = false;
        for (size_t i = 0; i < keep.size(); ) {
            std::string needed;
            for (const auto& master : readPluginMasters(dataFolder / keep[i])) {
                if (alreadyListed(vanillaMasters(), master)) continue;
                if (alreadyListed(keep, master)) continue;
                needed = master;
                break;
            }

            if (needed.empty()) { ++i; continue; }

            if (droppedOut) droppedOut->push_back(keep[i] + " (needs " + needed + ")");
            keep.erase(keep.begin() + (long long)i);
            changed = true;
        }
    }
    return keep;
}

static bool writePluginList(const fs::path& target, const fs::path& fnvRoot) {
    std::ofstream out(target, std::ios::out | std::ios::trunc);
    if (!out.is_open()) return false;

    const fs::path dataFolder = fnvRoot / "Data";

    for (const auto& name : vanillaMasters())
        if (fs::exists(dataFolder / name)) out << name << "\n";

    for (const auto& name : nvoPluginsThatCanLoad(dataFolder, nullptr))
        out << name << "\n";

    return true;
}

bool writeVanillaLoadOrder(const fs::path& loadOrderPath, const fs::path& fnvRoot) {
    return writePluginList(loadOrderPath, fnvRoot);
}

bool writeVanillaPlugins(const fs::path& pluginsPath, const fs::path& fnvRoot) {
    return writePluginList(pluginsPath, fnvRoot);
}

std::vector<std::string> readPluginMasters(const fs::path& espPath) {
    std::vector<std::string> masters;

    std::ifstream in(espPath, std::ios::binary);
    if (!in) return masters;

    char sig[4] = {};
    in.read(sig, 4);
    if (in.gcount() != 4 || std::memcmp(sig, "TES4", 4) != 0) return masters;

    std::uint32_t dataSize = 0;
    in.read(reinterpret_cast<char*>(&dataSize), 4);

    if (!in || dataSize == 0 || dataSize > (1u << 20)) return masters;

    in.seekg(16, std::ios::cur);

    std::vector<char> body(dataSize);
    in.read(body.data(), static_cast<std::streamsize>(dataSize));
    if (static_cast<std::uint32_t>(in.gcount()) != dataSize) return masters;

    size_t i = 0;
    while (i + 6 <= body.size()) {
        std::uint16_t size = 0;
        std::memcpy(&size, body.data() + i + 4, sizeof(size));
        if (i + 6 + size > body.size()) break;

        if (std::memcmp(body.data() + i, "MAST", 4) == 0 && size > 0) {
            std::string name(body.data() + i + 6, size);
            while (!name.empty() && name.back() == '\0') name.pop_back();
            if (!name.empty()) masters.push_back(name);
        }

        i += 6 + size;
    }

    return masters;
}

std::vector<std::string> missingMastersFor(const fs::path& espPath, const fs::path& dataFolder) {
    std::vector<std::string> missing;
    std::error_code ec;

    for (const auto& master : readPluginMasters(espPath)) {
        if (!fs::exists(dataFolder / master, ec)) missing.push_back(master);
    }

    return missing;
}

DWORD findProcessIdByName(const std::wstring& exeName) {
    DWORD foundPid = 0; HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W pe{}; pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, exeName.c_str()) == 0) { foundPid = pe.th32ProcessID; break; }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap); return foundPid;
}

RestoreGuard::~RestoreGuard() {
    if (!armed) return;
    restoreFile(loadOrderBackup, loadOrderPath);
    restoreFile(pluginsBackup, pluginsPath);
}
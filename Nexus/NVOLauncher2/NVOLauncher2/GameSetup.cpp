#include "GameSetup.h"
#include "FalloutIniReference.h"

#define NOMINMAX
#include <windows.h>
#include <shlobj.h>
#include <knownfolders.h>
#include <TlHelp32.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <map>
#include <sstream>

#pragma comment(lib, "version.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")

namespace fs = std::filesystem;

namespace {

bool Exists(const fs::path& p) { return GetFileAttributesW(p.wstring().c_str()) != INVALID_FILE_ATTRIBUTES; }

std::string U8(const fs::path& p)
{
    const std::u8string u = p.u8string();
    return std::string(reinterpret_cast<const char*>(u.data()), u.size());
}

std::string Lower(std::string s)
{
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

std::string Trim(const std::string& s)
{
    const char* ws = " \t\r\n";
    const size_t a = s.find_first_not_of(ws);
    if (a == std::string::npos) return std::string();
    return s.substr(a, s.find_last_not_of(ws) - a + 1);
}

bool GameIsRunning()
{
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    bool found = false;
    if (Process32FirstW(snap, &pe)) {
        do { if (_wcsicmp(pe.szExeFile, L"FalloutNV.exe") == 0) { found = true; break; } } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return found;
}

struct Ini {
    std::map<std::string, std::map<std::string, std::string>> values;
    std::map<std::string, std::string> keyNames;
};

Ini Parse(const std::vector<std::string>& lines)
{
    Ini ini;
    std::string section;
    for (const auto& raw : lines) {
        const std::string line = Trim(raw);
        if (line.empty() || line[0] == ';' || line[0] == '#') continue;
        if (line[0] == '[') {
            const size_t close = line.find(']');
            section = Lower(Trim(line.substr(1, close == std::string::npos ? std::string::npos : close - 1)));
            continue;
        }
        const size_t eq = line.find('=');
        if (eq == std::string::npos || section.empty()) continue;
        const std::string key = Trim(line.substr(0, eq));
        if (key.empty()) continue;
        auto& sec = ini.values[section];
        const std::string lk = Lower(key);
        if (sec.count(lk)) continue;
        sec[lk] = Trim(line.substr(eq + 1));
        ini.keyNames[section + "|" + lk] = key;
    }
    return ini;
}

std::vector<std::string> ReadLines(const fs::path& p, bool* ok)
{
    std::vector<std::string> lines;
    std::ifstream in(p, std::ios::binary);
    *ok = (bool)in;
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        lines.push_back(line);
    }
    return lines;
}

std::vector<std::string> ReferenceLines()
{
    return std::vector<std::string>(kReferenceFalloutIni, kReferenceFalloutIni + kReferenceFalloutIniLines);
}

bool LeftAlone(const std::string& section, const std::string& key)
{
    if (section == "fonts" || section == "generalwarnings" || section == "copyprotectionstrings" || section == "controls") return true;
    if (section == "general" && key == "slanguage") return true;
    if (section == "display" && (key == "fdefaultfov" || key == "fdefault1stpersonfov" || key == "fpipboy1stpersonfov" || key == "fgamma")) return true;
    if (section == "interface" && (key.rfind("isystemcolor", 0) == 0 || key.rfind("finterfacetint", 0) == 0 || key.rfind("isafezone", 0) == 0)) return true;
    if (section == "audio" && ((key.rfind("fdefault", 0) == 0 && key.find("volume") != std::string::npos) || key == "fmainmenumusicvolume")) return true;
    return false;
}

bool SameValue(const std::string& a, const std::string& b)
{
    if (Lower(a) == Lower(b)) return true;
    char* ea = nullptr;
    char* eb = nullptr;
    const double da = std::strtod(a.c_str(), &ea);
    const double db = std::strtod(b.c_str(), &eb);
    if (ea && eb && *ea == '\0' && *eb == '\0' && !a.empty() && !b.empty())
        return std::fabs(da - db) <= 1e-6 * std::max(1.0, std::max(std::fabs(da), std::fabs(db)));
    return false;
}

std::string SectionName(const std::string& lowered, const std::vector<std::string>& reference)
{
    for (const auto& l : reference) {
        const std::string t = Trim(l);
        if (t.size() > 2 && t[0] == '[' && Lower(t.substr(1, t.find(']') - 1)) == lowered) return t.substr(1, t.find(']') - 1);
    }
    return lowered;
}

}

XnvseCheck CheckXnvse(const fs::path& root)
{
    XnvseCheck c;
    c.loader = Exists(root / "nvse_loader.exe");
    const fs::path dll = root / "nvse_1_4.dll";
    c.dll = Exists(dll);
    if (!c.dll) return c;

    DWORD handle = 0;
    const DWORD size = GetFileVersionInfoSizeW(dll.wstring().c_str(), &handle);
    if (size == 0) return c;
    std::vector<unsigned char> data(size);
    if (!GetFileVersionInfoW(dll.wstring().c_str(), 0, size, data.data())) return c;
    VS_FIXEDFILEINFO* info = nullptr;
    UINT len = 0;
    if (!VerQueryValueW(data.data(), L"\\", reinterpret_cast<void**>(&info), &len) || !info) return c;
    const unsigned a = HIWORD(info->dwFileVersionMS), b = LOWORD(info->dwFileVersionMS);
    const unsigned d = HIWORD(info->dwFileVersionLS), e = LOWORD(info->dwFileVersionLS);
    if (a == 0) {
        c.version = std::to_string(b) + "." + std::to_string(d) + "." + std::to_string(e);
        c.tooOld = b < 6;
    }
    else {
        c.version = std::to_string(a) + "." + std::to_string(b) + "." + std::to_string(d);
    }
    return c;
}

LargeAddress CheckLargeAddress(const fs::path& root)
{
    std::ifstream in(root / "FalloutNV.exe", std::ios::binary);
    if (!in) return LargeAddress::Unknown;
    unsigned char head[4096];
    in.read(reinterpret_cast<char*>(head), sizeof(head));
    const std::streamsize got = in.gcount();
    if (got < 0x40 || head[0] != 'M' || head[1] != 'Z') return LargeAddress::Unknown;
    std::uint32_t pe = 0;
    std::memcpy(&pe, head + 0x3C, 4);
    if (pe + 24 > (std::uint32_t)got || std::memcmp(head + pe, "PE\0\0", 4) != 0) return LargeAddress::Unknown;
    std::uint16_t characteristics = 0;
    std::memcpy(&characteristics, head + pe + 4 + 18, 2);
    return (characteristics & IMAGE_FILE_LARGE_ADDRESS_AWARE) ? LargeAddress::Patched : LargeAddress::NotPatched;
}

fs::path FindPatcher(const fs::path& root)
{
    const fs::path p = root / "FalloutNVpatch.exe";
    return Exists(p) ? p : fs::path();
}

fs::path MyGamesFolder()
{
    PWSTR docs = nullptr;
    fs::path out;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &docs)) && docs) out = fs::path(docs) / "My Games" / "FalloutNV";
    if (docs) CoTaskMemFree(docs);
    return out;
}

bool PrefsIniExists()
{
    const fs::path folder = MyGamesFolder();
    return !folder.empty() && Exists(folder / "FalloutPrefs.ini");
}

IniCheck CheckFalloutIni(const fs::path& folder)
{
    IniCheck c;
    if (folder.empty()) { c.readable = false; return c; }
    c.path = folder / "Fallout.ini";
    c.exists = Exists(c.path);
    if (!c.exists) return c;

    bool ok = false;
    const std::vector<std::string> theirs = ReadLines(c.path, &ok);
    if (!ok) { c.readable = false; return c; }
    const std::vector<std::string> refLines = ReferenceLines();
    const Ini ref = Parse(refLines);
    const Ini own = Parse(theirs);

    auto add = [&](const std::string& s) { ++c.differences; if (c.lines.size() < 60) c.lines.push_back(s); };
    for (const auto& [section, keys] : ref.values) {
        const std::string shown = SectionName(section, refLines);
        for (const auto& [key, value] : keys) {
            if (LeftAlone(section, key)) continue;
            const std::string name = ref.keyNames.at(section + "|" + key);
            auto sec = own.values.find(section);
            if (sec == own.values.end() || !sec->second.count(key)) { add("[" + shown + "] " + name + " is missing, NV:O uses " + (value.empty() ? std::string("nothing") : value)); continue; }
            const std::string& mine = sec->second.at(key);
            if (!SameValue(mine, value)) add("[" + shown + "] " + name + " is " + (mine.empty() ? std::string("empty") : mine) + ", NV:O uses " + (value.empty() ? std::string("nothing") : value));
        }
    }
    for (const auto& [section, keys] : own.values) {
        for (const auto& [key, value] : keys) {
            if (LeftAlone(section, key)) continue;
            auto sec = ref.values.find(section);
            if (sec != ref.values.end() && sec->second.count(key)) continue;
            add("[" + SectionName(section, refLines) + "] " + own.keyNames.at(section + "|" + key) + " is " + value + ", NV:O does not set it");
        }
    }
    return c;
}

bool ApplyRecommendedIni(std::string& message, const fs::path& folder)
{
    if (GameIsRunning()) { message = "Close Fallout: New Vegas first. It reads Fallout.ini while it runs."; return false; }
    if (folder.empty()) { message = "Windows did not say where your Documents folder is."; return false; }
    std::error_code ec;
    fs::create_directories(folder, ec);
    const fs::path target = folder / "Fallout.ini";

    bool ok = false;
    const std::vector<std::string> theirs = Exists(target) ? ReadLines(target, &ok) : std::vector<std::string>();
    const Ini own = Parse(theirs);

    std::string out;
    std::string section;
    for (const auto& raw : ReferenceLines()) {
        std::string line = raw;
        const std::string t = Trim(raw);
        if (!t.empty() && t[0] == '[') {
            const size_t close = t.find(']');
            section = Lower(Trim(t.substr(1, close == std::string::npos ? std::string::npos : close - 1)));
        }
        else if (!t.empty() && t[0] != ';') {
            const size_t eq = t.find('=');
            if (eq != std::string::npos) {
                const std::string key = Trim(t.substr(0, eq));
                const std::string lk = Lower(key);
                auto sec = own.values.find(section);
                if (LeftAlone(section, lk) && sec != own.values.end() && sec->second.count(lk))
                    line = key + "=" + sec->second.at(lk);
            }
        }
        out += line + "\r\n";
    }

    std::string backupNote;
    DWORD attrs = INVALID_FILE_ATTRIBUTES;
    if (Exists(target)) {
        fs::path backup = folder / "Fallout.ini.nvo-backup";
        if (Exists(backup)) {
            std::time_t now = std::time(nullptr);
            std::tm local{};
            localtime_s(&local, &now);
            char stamp[32];
            std::strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", &local);
            backup = folder / ("Fallout.ini.nvo-backup-" + std::string(stamp));
        }
        if (!CopyFileW(target.wstring().c_str(), backup.wstring().c_str(), TRUE)) {
            message = "Could not keep a copy of your Fallout.ini, so it was left as it is.";
            return false;
        }
        backupNote = " Your old file is " + U8(backup.filename()) + ", beside it.";
        attrs = GetFileAttributesW(target.wstring().c_str());
        if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_READONLY))
            SetFileAttributesW(target.wstring().c_str(), attrs & ~FILE_ATTRIBUTE_READONLY);
    }

    {
        std::ofstream f(target, std::ios::binary | std::ios::trunc);
        if (!f) { message = "Could not write " + U8(target) + "."; return false; }
        f.write(out.data(), (std::streamsize)out.size());
        if (!f) { message = "Could not write all of " + U8(target) + "."; return false; }
    }
    if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_READONLY))
        SetFileAttributesW(target.wstring().c_str(), attrs);

    const IniCheck after = CheckFalloutIni(folder);
    if (after.differences != 0) {
        message = "Fallout.ini was written but still differs in " + std::to_string(after.differences) + " places." + backupNote;
        return false;
    }
    message = "Fallout.ini now has NV:O's settings." + backupNote;
    return true;
}

std::string ReferenceIniStamp()
{
    unsigned long long h = 1469598103934665603ull;
    for (int i = 0; i < kReferenceFalloutIniLines; ++i) {
        for (const char* p = kReferenceFalloutIni[i]; *p; ++p) { h ^= (unsigned char)*p; h *= 1099511628211ull; }
        h ^= '\n';
        h *= 1099511628211ull;
    }
    char buf[24];
    std::snprintf(buf, sizeof(buf), "%016llx", h);
    return buf;
}

#pragma once

#include <filesystem>
#include <string>
#include <vector>

inline const char* kXnvseDownloadPage = "https://www.nexusmods.com/newvegas/mods/67883";
inline const char* k4GBPatcherPage = "https://www.nexusmods.com/newvegas/mods/62552";

struct XnvseCheck {
    bool loader = false;
    bool dll = false;
    std::string version;
    bool tooOld = false;
    bool ok() const { return loader && dll && !tooOld; }
};
XnvseCheck CheckXnvse(const std::filesystem::path& fnvRoot);

enum class LargeAddress { Unknown, Patched, NotPatched };

LargeAddress CheckLargeAddress(const std::filesystem::path& fnvRoot);

std::filesystem::path FindPatcher(const std::filesystem::path& fnvRoot);

std::filesystem::path MyGamesFolder();

struct IniCheck {
    std::filesystem::path path;
    bool exists = false;
    bool readable = true;
    size_t differences = 0;
    std::vector<std::string> lines;
};

IniCheck CheckFalloutIni(const std::filesystem::path& folder = MyGamesFolder());

bool ApplyRecommendedIni(std::string& message, const std::filesystem::path& folder = MyGamesFolder());

std::string ReferenceIniStamp();

bool PrefsIniExists();

#pragma once

#include <windows.h>
#include <string>
#include <filesystem>
#include <string>
#include <vector>

std::string CalculateFileSHA256(const std::wstring& filename);
bool runProcessAndWait(const std::wstring& cmdLine);
bool backupFile(const std::filesystem::path& src, const std::filesystem::path& backup);
bool restoreFile(const std::filesystem::path& backup, const std::filesystem::path& target);
const std::vector<std::string>& vanillaMasters();

const std::vector<std::string>& nvoPlugins();

const std::vector<std::string>& allowedExtraDlls();

std::vector<std::string> nvoPluginsToRemove();

std::vector<std::string> nvoPluginsThatCanLoad(const std::filesystem::path& dataFolder,
    std::vector<std::string>* droppedOut);

struct AllowedListResult {
    bool        ok = false;
    size_t      plugins = 0;
    size_t      dlls = 0;
    std::string why;
};
AllowedListResult applyAllowedList(const std::string& text);

bool writeVanillaLoadOrder(const std::filesystem::path& loadOrderPath, const std::filesystem::path& fnvRoot);
bool writeVanillaPlugins(const std::filesystem::path& pluginsPath, const std::filesystem::path& fnvRoot);

std::vector<std::string> readPluginMasters(const std::filesystem::path& espPath);

std::vector<std::string> missingMastersFor(const std::filesystem::path& espPath,
    const std::filesystem::path& dataFolder);
DWORD findProcessIdByName(const std::wstring& exeName);

struct RestoreGuard {
    std::filesystem::path loadOrderPath;
    std::filesystem::path loadOrderBackup;
    std::filesystem::path pluginsPath;
    std::filesystem::path pluginsBackup;
    bool armed = false;
    ~RestoreGuard();
};
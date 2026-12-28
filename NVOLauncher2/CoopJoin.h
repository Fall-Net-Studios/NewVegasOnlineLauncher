#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

inline const int kCoopProtocol = 1;

inline const char* kCoopSavesSub = "NVO Coop Saves\\";

inline const char* kCoopPluginsMarker = "# Written by the NV:O launcher for a co-op session";

struct CoopServerEntry {
    std::string id, name, host, address;
    int port = 0, voicePort = 0, players = 0, maxPlayers = 0, protocol = 0, plugins = 0, files = 0;
    std::uint64_t bytes = 0;
    bool password = false, nvoContent = false, hosted = false;
    int reachable = -1;
};

bool ParseCoopList(const std::string& body, std::vector<CoopServerEntry>& out, std::string& why);

struct CoopFile {
    std::string path;
    std::uint64_t size = 0;
    std::string sha256;
};

struct CoopManifest {
    bool nvoContent = false;
    std::vector<std::string> loadOrder;
    std::vector<CoopFile> files;
    std::uint64_t bytes = 0;
};

bool ParseCoopManifest(const std::string& body, CoopManifest& out, std::string& why);

bool CoopManifestPathOk(const std::string& path);

std::vector<std::string> CoopManifestDlls(const CoopManifest& m);

std::string CoopConsentKey(const std::string& serverId, const CoopManifest& m);

bool CoopManifestHasStewieIni(const CoopManifest& m);

bool CoopPackFileWanted(const std::string& packPath, bool nvoContent);

size_t PruneCoopPack(const std::filesystem::path& extracted, bool nvoContent);

bool CoopPluginReady(const std::filesystem::path& dll);

std::vector<std::string> CoopHostDllsUnderPack(const std::filesystem::path& extracted, const CoopManifest& m);

std::vector<std::string> CoopNvoPlugins(const std::filesystem::path& dataFolder);

std::vector<std::string> CoopPluginList(const std::filesystem::path& dataFolder, bool nvoContent,
    const std::vector<std::string>& hostOrder);

bool WriteCoopPluginList(const std::filesystem::path& target, const std::vector<std::string>& names);

size_t DateCoopPlugins(const std::filesystem::path& dataFolder, const std::vector<std::string>& hostOrder);

std::vector<std::string> CoopPluginMasters(const std::filesystem::path& plugin);

std::string CoopFileSha256(const std::filesystem::path& file);

struct CoopReply {
    bool reached = false;
    long status = 0;
    std::string body;
};

CoopReply CoopRequest(const std::string& method, const std::string& url, const std::string& jsonBody,
    const std::vector<std::string>& headers, long timeoutSeconds);

enum class CoopGot {
    Done,
    Stopped,
    NoSession,
    Corrupt,
    LocalError,
};

CoopGot CoopDownloadFile(const std::string& url, const std::string& session, const CoopFile& file,
    const std::filesystem::path& into, const std::function<void(std::uint64_t)>& progress, std::string& why);

std::vector<std::string> CoopAdoptOwnFiles(const std::filesystem::path& cache, const std::vector<CoopFile>& wanted,
    const std::vector<std::filesystem::path>& folders, const std::filesystem::path& skip,
    const std::function<void(const std::string&)>& status);

bool CoopSameFiles(const CoopManifest& a, const CoopManifest& b);

std::string CoopMessageOf(const std::string& body, const std::string& fallback);
std::string CoopReasonOf(const std::string& body);

std::string CoopSize(std::uint64_t bytes);

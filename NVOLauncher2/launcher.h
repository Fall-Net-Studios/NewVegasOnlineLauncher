#pragma once

#define NOMINMAX
#include <Windows.h>
#include <shellapi.h>
#include <curl/curl.h>
#include <thread>

#include <string>
#include <filesystem>
#include <atomic>
#include <unordered_map>
#include <memory>
#include <shlobj.h>

namespace fs = std::filesystem;

inline const std::string BASE_URL = "https://nvo.newvegasonline.com";
inline const std::string MULTIPLAYER_SERVER_URL = "https://nvo.newvegasonline.com";

struct GameServerInfo {
    const char* name;
    std::string gameUrl;
    std::string downloadsUrl;
    const char* zipName;
    const char* listName;
    int voicePort;
};

inline const GameServerInfo kGameServers[] = {
    { "No Gods, No Masters", "https://nvo.newvegasonline.com",
      "https://nvo.newvegasonline.com/downloads", "NVO_1.zip", "nvo_allowedlist.txt", 4501 },
    { "NVO Test Server", "https://nvo.newvegasonline.com/test",
      "https://nvo.newvegasonline.com/test/downloads", "NVO_1_test.zip", "nvo_allowedlist_test.txt", 4601 },
};

inline const char* kTesterRoleId = "1495710886445449287";

extern std::atomic<bool> g_pingRunning;
extern std::atomic<bool> g_overlayRunning;
extern std::atomic<DWORD> g_gamePid;

extern CRITICAL_SECTION g_overlayLock;
extern std::wstring g_overlayText;
extern HWND g_overlayWnd;

void infotext(const std::string& text);
void errortext(const std::string& text);
std::string LastErrorText();
bool OpenUrl(const std::string& url);
void trim_string(std::string& s);

size_t WriteCallback(void* contents, size_t size, size_t nmemb, void* userp);

bool configureCurlCa(CURL* curl);
std::string UrlEncode(const std::string& value);

bool httpGet(const std::string& url, std::string& out, long timeout_seconds = 5);
bool httpPostJson(const std::string& url, const std::string& jsonBody, std::string& out,
    long timeout_seconds = 5, const std::string& extraHeader = "");
bool downloadFile(const std::string& url, const fs::path& outPath, long timeout_seconds = 0);
long long httpFileSize(const std::string& url);
double measurePingMs(const std::string& url);

struct AuthStartResult
{
    std::string sessionId;
    std::string discordUrl;
    std::string steamUrl;
    bool ok = false;
};

struct LoginStatusResult
{
    std::string discordId;
    std::string steamId;
    std::string accountId;
    bool hasAccount = false;
    bool complete = false;
    bool valid = false;
};

struct AuthenticatedSession
{
    std::string sessionId;
    std::string discordId;
    std::string steamId;
    std::string accountId;
};

AuthStartResult StartAuth();
LoginStatusResult GetLoginStatus(const std::string& sessionId);

bool NotifyMultiplayerServer(const AuthenticatedSession& auth,
    const std::string& serverUrl = MULTIPLAYER_SERVER_URL);

bool runProcessAndWait(const std::wstring& cmdLine);
bool backupFile(const fs::path& src, const fs::path& backup);
bool restoreFile(const fs::path& backup, const fs::path& target);
bool writeVanillaLoadOrder(const std::filesystem::path& loadOrderPath, const std::filesystem::path& fnvRoot);
bool writeVanillaPlugins(const std::filesystem::path& pluginsPath, const std::filesystem::path& fnvRoot);
DWORD findProcessIdByName(const std::wstring& exeName);

void setOverlayText(const std::wstring& text);
HWND FindMainWindowByPid(DWORD pid);
LRESULT CALLBACK OverlayProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
void overlayLoop();
void pingLoop();


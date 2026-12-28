#include "LauncherUI.h"
#include "SystemUtils.h"
#include "DLLGuard.h"
#include "OverlayManager.h"
#include "launcher.h"
#include "LauncherScreens.h"
#include "LauncherSettings.h"
#include "LauncherTerms.h"
#include "GameSetup.h"
#include "PackInstall.h"
#include "LauncherVersion.h"
#include "CoopJoin.h"
#include "P2PLink.h"

#include "ImGui/imgui.h"
#include <windows.h>
#include <winreg.h>
#include <thread>
#include <string>
#include <vector>
#include <mutex>
#include <atomic>
#include <optional>
#include <set>
#include <map>
#include <fstream>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <algorithm>
#include <random>
#include <functional>
#include <nlohmann/json.hpp>
#include <d3d11.h>

extern ID3D11ShaderResourceView* g_ThumbnailTexture;
extern int g_ThumbWidth;
extern int g_ThumbHeight;

extern ID3D11ShaderResourceView* g_ModernThumbnailTexture;
extern int g_ModernThumbWidth;
extern int g_ModernThumbHeight;

extern HWND g_LauncherWindow;

extern ID3D11ShaderResourceView* g_EditionLogoTexture;
extern int g_EditionLogoWidth;
extern int g_EditionLogoHeight;

using json = nlohmann::json;

extern std::wstring OpenFolderDialog();

const std::string CURRENT_LAUNCHER_VERSION = NVO_LAUNCHER_VERSION_TEXT;

static LauncherState g_State = LauncherState::Initializing;
float g_Progress = 0.0f;
static std::string g_AuthErrorMessage = "";

static std::string g_PathErrorMessage = "";

static bool g_IsTester = false;
static int g_SelectedServer = 0;
static AuthenticatedSession g_AuthSession;
static bool g_DebugMode = false;

static std::vector<std::string> g_Logs;
static std::mutex g_LogMutex;


bool g_NVRAllowedThisLaunch = false;

static std::atomic<int> g_NVRStatus{ -1 };

bool g_NVGXAllowedThisLaunch = false;
static std::atomic<int> g_NVGXStatus{ -1 };

void AppLog(const std::string& message, bool debugOnly = false);
static std::wstring TarCommand(const std::filesystem::path& zip, const std::filesystem::path& into);

static void RemoveFolderFully(const std::filesystem::path& folder)
{
    std::error_code ec;
    std::wstring full = folder.wstring();
    if (full.rfind(L"\\\\", 0) != 0) {
        full = L"\\\\?\\" + full;
    }
    std::filesystem::remove_all(full, ec);
}

static bool VersionIsNewer(const std::string& theirs, const std::string& ours)
{
    auto parts = [](const std::string& v) {
        std::vector<int> out;
        int n = 0;
        bool digits = false;
        for (char c : v) {
            if (c >= '0' && c <= '9') { n = n * 10 + (c - '0'); digits = true; }
            else if (c == '.' && digits) { out.push_back(n); n = 0; digits = false; }
            else break;
        }
        if (digits) out.push_back(n);
        return out;
    };
    std::vector<int> a = parts(theirs), b = parts(ours);
    if (a.empty()) return false;
    const size_t n = (std::max)(a.size(), b.size());
    a.resize(n, 0);
    b.resize(n, 0);
    return a > b;
}


static std::string g_CurrentActionText = "Preparing engine...";
static double g_LastTipChangeTime = 0.0;
static int g_CurrentTipIndex = 0;

static std::vector<std::string> g_LoadingTips = {
    "Tip: Patrolling the Mojave almost makes you wish for a nuclear winter.",
    "Tip: Always rely on Fall-Net for all your multiplayer needs.",
    "Tip: Keep your iron sights steady and your powder dry.",
    "Tip: The House always wins... unless you have a 9 iron.",
    "Tip: NVO automatically syncs dropped items and containers. Share your loot!",
    "Tip: 18 Gojiras is generally considered a bad idea.",
    "Tip: If you're missing textures, ensure you own all DLCs.",
    "Tip: Are you even going to read these?",
    "Tip: To confuse your enemy, you must first confuse yourself.",
    "Tip: Never trust in yes man - sponsored by Mr. House.",
    "Tip: Donating on Fall-Net's patreon is always appreciated, and you get sweet perks too!",
    "Tip: It Just Works!"
};

static const char* kLaunchSteps[] = {
    "Checking in with the server", "Sending the last session's logs", "Checking the content pack",
    "Downloading the content pack", "Unpacking", "Installing into the game", "Setting the load order",
    "Starting the game" };
static std::atomic<int> g_LaunchStep{ 0 };
static std::atomic<int> g_LaunchServer{ 0 };

static std::atomic<bool> g_LaunchBusy{ false };

static const char* kCoopLaunchSteps[] = {
    "Asking NV:O for a ticket", "Joining the host", "Reading the host's mods", "Downloading the host's mods",
    "Checking NV:O's files", "Installing into the game", "Setting the load order", "Starting the game" };
static std::mutex g_CoopLock;
static std::vector<CoopServerEntry> g_CoopServers;
static std::string g_CoopNote;
static std::string g_CoopPlayingOn;
static bool g_CoopView = false;
static LauncherPage g_Page = LauncherPage::Play;
static std::atomic<bool> g_CoopListShowing{ false };
static std::atomic<bool> g_CoopListNow{ true };
static std::string g_CoopSelected;
static std::atomic<bool> g_CoopLaunching{ false };

struct CoopQuestion {
    std::string id, title, body, hint;
    std::vector<std::string> lines, buttons;
    bool input = false, secret = false;
    std::vector<PromptField> fields;
};
static std::optional<CoopQuestion> g_CoopQuestion;
static int g_CoopAnswer = -1;
static std::string g_CoopAnswerText;
static std::vector<std::string> g_CoopAnswerFields;

static int CoopAsk(const CoopQuestion& q, std::string* typed = nullptr, std::vector<std::string>* fields = nullptr)
{
    {
        std::lock_guard<std::mutex> lock(g_CoopLock);
        g_CoopQuestion = q;
        g_CoopAnswer = -1;
        g_CoopAnswerText.clear();
        g_CoopAnswerFields.clear();
    }
    for (;;) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        std::lock_guard<std::mutex> lock(g_CoopLock);
        if (g_CoopAnswer < 0) continue;
        const int answer = g_CoopAnswer;
        if (typed) *typed = g_CoopAnswerText;
        if (fields) *fields = g_CoopAnswerFields;
        g_CoopQuestion.reset();
        g_CoopAnswer = -1;
        g_CoopAnswerText.clear();
        g_CoopAnswerFields.clear();
        return answer;
    }
}

static void CoopShowQuestion(const CoopQuestion& q)
{
    std::lock_guard<std::mutex> lock(g_CoopLock);
    g_CoopQuestion = q;
    g_CoopAnswer = -1;
    g_CoopAnswerText.clear();
    g_CoopAnswerFields.clear();
}

static int CoopPollAnswer()
{
    std::lock_guard<std::mutex> lock(g_CoopLock);
    return g_CoopAnswer;
}

static void CoopHideQuestion()
{
    std::lock_guard<std::mutex> lock(g_CoopLock);
    g_CoopQuestion.reset();
    g_CoopAnswer = -1;
    g_CoopAnswerText.clear();
    g_CoopAnswerFields.clear();
}

static void StartFallNet(std::function<void()> fn);
static void FallNetAfterLogin();

static void PutSaveFolderBack(const std::filesystem::path& fnvRoot);

static void LegacyCleanup(const std::filesystem::path& fnvRoot) {
    std::error_code ec;

    std::filesystem::path pluginsDir = fnvRoot / "Data" / "NVSE" / "Plugins";
    std::filesystem::remove(pluginsDir / "NVOPh2.dll", ec);
    std::filesystem::remove(pluginsDir / "NVOPh2.pdb", ec);

    std::filesystem::path dataDir = fnvRoot / "Data";
    if (!std::filesystem::exists(dataDir, ec)) return;

    for (const auto& name : nvoPluginsToRemove())
        std::filesystem::remove(dataDir / name, ec);

    for (const auto& entry : std::filesystem::directory_iterator(dataDir, ec)) {
        if (!entry.is_regular_file()) continue;

        std::string ext = entry.path().extension().string();
        const std::string filename = entry.path().filename().string();
        std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);

        if ((ext == ".esp" || ext == ".esm") && filename.rfind("NVO", 0) == 0) {
            std::filesystem::remove(entry.path(), ec);
        }
    }
}

void CleanupMultiplayerFiles(const std::filesystem::path& fnvRoot) {
    const PackRemoveResult r = RemovePack(fnvRoot);
    if (!r.hadRecord) {
        LegacyCleanup(fnvRoot);
        return;
    }
    AppLog("Took NV:O's " + std::to_string(r.removed) + " files back out of the game folder"
        + (r.restored ? " and put " + std::to_string(r.restored) + " of yours back." : std::string(".")));
    if (r.failed) {
        AppLog(std::to_string(r.failed) + " could not be taken out yet (" + r.firstFailure
            + "). The launcher tries again the next time it starts.");
    }
}

struct AccessResult {
    bool ok = false;
    std::string message;
    std::string logLine;
};

static std::string ThisUsersLauncherId();

static AccessResult CheckBetaAccess(const std::string& sessionId) {
    AccessResult result;

    std::string statusRes;
    std::string accId = "";
    if (!httpGet(BASE_URL + "/login/status?session=" + sessionId, statusRes)) {
        result.message = "Could not reach the login server. Check your connection and try again.";
        result.logLine = "ACCESS: /login/status did not answer.";
        return result;
    }

    try {
        json sJson = json::parse(statusRes);
        accId = sJson.value("account_id", "");
    }
    catch (...) {}

    if (accId.empty()) {
        result.message = "Your session has expired. Please log in again.";
        result.logLine = "ACCESS: no account on this session.";
        return result;
    }

    std::string valRes;
    std::string valUrl = BASE_URL + "/auth/validate?session=" + sessionId + "&account=" + accId;
    const std::string launcherId = ThisUsersLauncherId();
    if (!launcherId.empty()) valUrl += "&device=" + launcherId;
    if (!httpGet(valUrl, valRes)) {
        result.message = "Could not reach the login server. Check your connection and try again.";
        result.logLine = "ACCESS: /auth/validate did not answer.";
        return result;
    }

    json vJson;
    try { vJson = json::parse(valRes); }
    catch (...) {
        result.message = "The login server sent something this launcher could not read.";
        result.logLine = "ACCESS: /auth/validate was not JSON: " + valRes;
        return result;
    }

    if (vJson.contains("valid")) {
        if (vJson.value("valid", false)) {
            g_IsTester = false;
            if (vJson.contains("roles") && vJson["roles"].is_array()) {
                for (const auto& r : vJson["roles"]) {
                    if (r.is_string() && r.get<std::string>() == kTesterRoleId) g_IsTester = true;
                }
            }
            if (!g_IsTester) g_SelectedServer = 0;

            result.ok = true;
            return result;
        }

        std::string why = vJson.value("reason", "");

        if (why == "missing_role") {
            std::string needed;
            if (vJson.contains("needed") && vJson["needed"].is_array()) {
                for (const auto& r : vJson["needed"]) {
                    if (!r.is_string()) continue;
                    if (!needed.empty()) needed += ", ";
                    needed += r.get<std::string>();
                }
            }
            result.message = needed.empty()
                ? "Your Discord account does not have a role that allows you to play."
                : ("You need one of these Discord roles to play: " + needed + ".");
            result.logLine = "ACCESS: no qualifying role. Accepted: "
                + (needed.empty() ? std::string("(server did not say)") : needed);
        }
        else if (why == "session_expired") {
            result.message = "Your session has expired. Please log in again.";
            result.logLine = "ACCESS: session expired or did not match the account.";
        }
        else if (why == "account_not_linked") {
            result.message = "This login has no way into its account any more. Log in again.";
            result.logLine = "ACCESS: the account has no password, Steam or Discord matching this login.";
        }
        else if (why == "discord_unavailable") {
            result.message = "Discord could not be reached just now. Please try again in a moment.";
            result.logLine = "ACCESS: Discord did not answer, so nobody can be admitted.";
        }
        else {
            const std::string said = (vJson.contains("message") && vJson["message"].is_string())
                ? vJson["message"].get<std::string>() : std::string();
            result.message = said.empty() ? "The login server refused this account." : said;
            result.logLine = "ACCESS: refused with reason '" + why + "'.";
        }
        return result;
    }

    if (vJson.contains("roles") && vJson["roles"].is_array()) {
        for (const auto& r : vJson["roles"]) {
            if (!r.is_string()) continue;
            std::string rs = r.get<std::string>();
            if (rs == "1523418351240482867" || rs == "1495710886445449287" ||
                rs == "1442934180966043842" || rs == "1442931743962304602" ||
                rs == "1442931509026750465" || rs == "1443997475458252962") {
                result.ok = true;
                return result;
            }
        }
    }

    result.message = "Your Discord account does not have a role that allows you to play.";
    result.logLine = "ACCESS: old server, and no accepted role in the list it sent.";
    return result;
}

void AppLog(const std::string& message, bool debugOnly) {
    if (debugOnly && !g_DebugMode) return;

    std::lock_guard<std::mutex> lock(g_LogMutex);
    g_Logs.push_back(message);

    static bool firstLog = true;

    std::ofstream logFile("NVO_Launcher.log", firstLog ? std::ios::trunc : std::ios::app);
    if (logFile.is_open()) {
        logFile << message << "\n";
        firstLog = false;
    }
}

std::wstring FindGameDirectoryW() {
    wchar_t iniPath[MAX_PATH];
    GetPrivateProfileStringW(L"General", L"FNVRoot", L"", iniPath, MAX_PATH, L".\\NVOPrefs.ini");
    const std::wstring saved = iniPath;
    if (!saved.empty() && std::filesystem::exists(std::filesystem::path(saved) / L"FalloutNV.exe")) return saved;

    HKEY key; wchar_t value[MAX_PATH]; DWORD size;

    size = sizeof(value);
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Steam App 22380", 0, KEY_READ, &key) == ERROR_SUCCESS) {
        if (RegQueryValueExW(key, L"InstallLocation", NULL, NULL, (LPBYTE)value, &size) == ERROR_SUCCESS) {
            RegCloseKey(key); WritePrivateProfileStringW(L"General", L"FNVRoot", value, L".\\NVOPrefs.ini"); return std::wstring(value);
        }
        RegCloseKey(key);
    }

    size = sizeof(value);
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\GOG.com\\Games\\1402209525", 0, KEY_READ, &key) == ERROR_SUCCESS) {
        if (RegQueryValueExW(key, L"path", NULL, NULL, (LPBYTE)value, &size) == ERROR_SUCCESS) {
            RegCloseKey(key); WritePrivateProfileStringW(L"General", L"FNVRoot", value, L".\\NVOPrefs.ini"); return std::wstring(value);
        }
        RegCloseKey(key);
    }

    size = sizeof(value);
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\GOG.com\\Games\\1402209525", 0, KEY_READ, &key) == ERROR_SUCCESS) {
        if (RegQueryValueExW(key, L"path", NULL, NULL, (LPBYTE)value, &size) == ERROR_SUCCESS) {
            RegCloseKey(key); WritePrivateProfileStringW(L"General", L"FNVRoot", value, L".\\NVOPrefs.ini"); return std::wstring(value);
        }
        RegCloseKey(key);
    }

    std::vector<std::wstring> commonPaths = {
        L"C:\\Program Files (x86)\\Steam\\steamapps\\common\\Fallout New Vegas",
        L"C:\\Program Files (x86)\\GOG Galaxy\\Games\\Fallout New Vegas",
        L"C:\\GOG Games\\Fallout New Vegas",
        L"D:\\SteamLibrary\\steamapps\\common\\Fallout New Vegas",
        L"D:\\GOG Games\\Fallout New Vegas"
    };

    for (const auto& cp : commonPaths) {
        if (std::filesystem::exists(cp + L"\\FalloutNV.exe")) {
            WritePrivateProfileStringW(L"General", L"FNVRoot", cp.c_str(), L".\\NVOPrefs.ini");
            return cp;
        }
    }
    return saved;
}

void RefreshAllowedList(const GameServerInfo& server) {
    const std::filesystem::path cache = std::filesystem::current_path() / server.listName;

    std::string text;
    if (httpGet(server.downloadsUrl + "/nvo_allowedlist.txt", text)) {
        const AllowedListResult res = applyAllowedList(text);
        if (res.ok) {
            std::ofstream out(cache, std::ios::trunc | std::ios::binary);
            if (out) out << text;
            AppLog("Allowed list: " + std::to_string(res.plugins) + " plugin(s) and "
                + std::to_string(res.dlls) + " library name(s) from " + server.name + ".");
            return;
        }
        AppLog("The allowed list on the server does not check out (" + res.why
            + "). Using the one saved here instead.");
    }

    std::ifstream in(cache, std::ios::binary);
    if (in) {
        const std::string saved((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        const AllowedListResult res = applyAllowedList(saved);
        if (res.ok) {
            AppLog("Allowed list: using the copy saved beside the launcher ("
                + std::to_string(res.plugins) + " plugin(s)).", true);
            return;
        }
    }

    AppLog("No allowed list to read; the launcher's own list stands.", true);
    AppLog("If the pack has changed since this launcher was built, some of NVO will be missing.");
}

void PerformAutoUpdate() {
    AppLog("Checking for launcher updates...", true);

    std::string latestVersionStr;
    if (!httpGet(BASE_URL + "/downloads/launcher_version.txt", latestVersionStr)) {
        AppLog("Update server unreachable. Skipping update.", true);
        return;
    }

    latestVersionStr.erase(latestVersionStr.find_last_not_of(" \n\r\t") + 1);
    latestVersionStr.erase(0, latestVersionStr.find_first_not_of(" \n\r\t"));

    if (!latestVersionStr.empty() && VersionIsNewer(latestVersionStr, CURRENT_LAUNCHER_VERSION)) {
        if (SettingValue("manual_mode") != 0) {
            CoopQuestion q;
            q.id = "manual_update";
            q.title = "A launcher update is ready";
            q.body = "Manual mode is on, so the launcher asks before it updates itself. It cannot be used until it is updated: "
                     "Update downloads it and starts it again, Close closes the launcher.";
            q.lines = { "This launcher: v" + CURRENT_LAUNCHER_VERSION, "Newest: v" + latestVersionStr };
            q.buttons = { "Update", "Close" };
            if (CoopAsk(q) != 0) {
                AppLog("The update was not agreed to, so the launcher closes: it cannot be used until it is updated.");
                PostMessageW(g_LauncherWindow, WM_CLOSE, 0, 0);
                return;
            }
        }
        AppLog("Downloading launcher update v" + latestVersionStr + "...");

        std::filesystem::path currentPath = std::filesystem::current_path();
        std::filesystem::path zipPath = currentPath / "NVOLauncher_Update.zip";
        std::filesystem::path extractPath = currentPath / "update_extract";

        downloadFile(BASE_URL + "/downloads/NVOLauncher_Update.zip", zipPath, 0);

        if (std::filesystem::exists(zipPath)) {
            AppLog("Extracting update...", true);

            std::error_code ec;
            std::filesystem::remove_all(extractPath, ec);
            std::filesystem::create_directories(extractPath, ec);

            std::wstring cmd = TarCommand(zipPath, extractPath);

            if (runProcessAndWait(cmd)) {
                AppLog("Applying update...", true);

                std::filesystem::path actualSource = extractPath;
                int fileCount = 0; int dirCount = 0; std::filesystem::path nestedDir;

                for (const auto& entry : std::filesystem::directory_iterator(extractPath)) {
                    if (entry.is_directory()) { dirCount++; nestedDir = entry.path(); }
                    else { fileCount++; }
                }

                if (fileCount == 0 && dirCount == 1) {
                    actualSource = nestedDir;
                    AppLog("Nested folder detected.", true);
                }

                for (const auto& entry : std::filesystem::directory_iterator(actualSource)) {
                    auto targetPath = currentPath / entry.path().filename();
                    if (std::filesystem::exists(targetPath)) {
                        std::filesystem::path oldPath = targetPath.string() + ".old";
                        std::filesystem::remove(oldPath, ec);
                        std::filesystem::rename(targetPath, oldPath, ec);
                    }
                }

                for (const auto& entry : std::filesystem::directory_iterator(actualSource)) {
                    auto destPath = currentPath / entry.path().filename();
                    std::filesystem::copy(entry.path(), destPath, std::filesystem::copy_options::overwrite_existing | std::filesystem::copy_options::recursive, ec);
                }

                std::filesystem::remove_all(extractPath, ec);
                std::filesystem::remove(zipPath, ec);

                std::string newExePath = (currentPath / "NVOLauncher2.exe").string();
                ShellExecuteA(NULL, "open", newExePath.c_str(), NULL, NULL, SW_SHOW);
                exit(0);
            }
            else {
                AppLog("Error: Update extraction failed.");
                std::filesystem::remove_all(extractPath, ec);
                std::filesystem::remove(zipPath, ec);
            }
        }
        else {
            AppLog("Error: Update download failed.");
        }
    }
    else {
        AppLog("Launcher is up to date (v" + CURRENT_LAUNCHER_VERSION + ").", true);
    }
}

void UpdateGlobalCheatListener() {
    static std::string inputSequence = "";
    const std::string targetSecret = "The House Always Wins";
    ImGuiIO& io = ImGui::GetIO();

    for (int i = 0; i < io.InputQueueCharacters.Size; i++) {
        ImWchar c = io.InputQueueCharacters[i];
        if (c > 0 && c < 0x10000) {
            inputSequence += (char)c;
            if (inputSequence.length() > targetSecret.length()) {
                inputSequence.erase(0, inputSequence.length() - targetSecret.length());
            }
            if (inputSequence == targetSecret) {
                g_DebugMode = !g_DebugMode;
                if (g_DebugMode) {
                    AppLog("[DEBUG] Debug mode enabled.");
                }
                else {
                    AppLog("[DEBUG] Debug mode disabled.");
                }
                inputSequence.clear();
            }
        }
    }
}

void SaveSession(const AuthenticatedSession& session) {
    std::filesystem::path rootPath = std::filesystem::path(FindGameDirectoryW());
    std::filesystem::path nvoFolder = rootPath / "NVO";

    std::error_code ec;
    std::filesystem::create_directories(nvoFolder, ec);

    std::filesystem::path path = nvoFolder / "session.dat";
    std::ofstream out(path, std::ios::trunc);
    if (out.is_open()) {
        auto now = std::chrono::system_clock::now().time_since_epoch();
        long long timestamp = std::chrono::duration_cast<std::chrono::seconds>(now).count();
        out << session.sessionId << "\n" << session.accountId << "\n" << session.steamId << "\n" << session.discordId << "\n" << timestamp << "\n";
        AppLog("Session saved.", true);
    }
    else {
        AppLog("Error: Failed to save session.dat to disk.", true);
    }
}

bool LoadSession(AuthenticatedSession& session) {
    std::filesystem::path rootPath = std::filesystem::path(FindGameDirectoryW());
    if (rootPath.empty()) return false;

    std::filesystem::path path = rootPath / "NVO" / "session.dat";
    std::ifstream in(path);
    if (!in.is_open()) return false;

    std::string ts_str;
    std::getline(in, session.sessionId); std::getline(in, session.accountId);
    std::getline(in, session.steamId); std::getline(in, session.discordId);
    std::getline(in, ts_str);

    if (session.sessionId.empty() || ts_str.empty()) return false;

    try {
        long long saved_time = std::stoll(ts_str);
        long long current_time = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
        return (current_time - saved_time <= 2592000);
    }
    catch (...) { return false; }
}

void ClearSession() {
    std::filesystem::path rootPath = std::filesystem::path(FindGameDirectoryW());
    std::filesystem::path path = rootPath / "NVO" / "session.dat";
    std::error_code ec;
    std::filesystem::remove(path, ec);
    g_AuthSession = AuthenticatedSession();
}

static std::string DescribeBadGameFolder(const std::filesystem::path& root) {
    if (root.empty())
        return "No Fallout: New Vegas folder has been chosen yet.";

    std::error_code ec;
    if (!std::filesystem::exists(root, ec))
        return "That folder no longer exists: " + root.string();

    if (!std::filesystem::exists(root / "FalloutNV.exe", ec))
        return "FalloutNV.exe is not in " + root.string()
             + ". Choose the folder Fallout: New Vegas is installed in, the one FalloutNV.exe is in.";

    return "";
}

static std::wstring TarCommand(const std::filesystem::path& zip, const std::filesystem::path& into)
{
    std::wstring tar = L"tar.exe";
    wchar_t sys[MAX_PATH];
    const UINT n = GetSystemDirectoryW(sys, MAX_PATH);
    if (n > 0 && n < MAX_PATH) {
        const std::wstring full = std::wstring(sys) + L"\\tar.exe";
        if (GetFileAttributesW(full.c_str()) != INVALID_FILE_ATTRIBUTES) tar = L"\"" + full + L"\"";
    }
    return tar + L" -xf \"" + zip.wstring() + L"\" -C \"" + into.wstring() + L"\"";
}

static bool GameIsRunning() { return findProcessIdByName(L"FalloutNV.exe") != 0; }

static std::wstring FolderStatePath(const std::filesystem::path& fnvRoot) { return (fnvRoot / "NVO" / "launcher_state.ini").wstring(); }

static std::string FolderState(const std::filesystem::path& fnvRoot, const wchar_t* section, const wchar_t* key)
{
    wchar_t buf[256] = L"";
    GetPrivateProfileStringW(section, key, L"", buf, 256, FolderStatePath(fnvRoot).c_str());
    std::string out;
    for (const wchar_t* p = buf; *p; ++p) out += (char)(*p < 128 ? *p : '?');
    return out;
}

static void SetFolderState(const std::filesystem::path& fnvRoot, const wchar_t* section, const wchar_t* key, const std::string& value)
{
    std::error_code ec;
    std::filesystem::create_directories(fnvRoot / "NVO", ec);
    WritePrivateProfileStringW(section, key, std::wstring(value.begin(), value.end()).c_str(), FolderStatePath(fnvRoot).c_str());
}

static std::atomic<bool> g_TermsAccepted{ false };
static std::atomic<bool> g_TermsAsked{ false };
static bool g_ShowTermsAgain = false;

static std::string ThisUsersLauncherId()
{
    char localAppData[MAX_PATH];
    if (FAILED(SHGetFolderPathA(NULL, CSIDL_LOCAL_APPDATA, NULL, 0, localAppData))) return std::string();
    const std::filesystem::path folder = std::filesystem::path(localAppData) / "NVO";
    const std::filesystem::path file = folder / "launcher_id.txt";

    const auto read = [&file]() {
        std::string line;
        std::ifstream in(file);
        if (in) std::getline(in, line);
        return line;
    };
    const std::string kept = read();
    if (kept.size() == 32 && kept.find_first_not_of("0123456789abcdef") == std::string::npos) return kept;

    std::random_device dice;
    char made[33];
    std::snprintf(made, sizeof(made), "%08x%08x%08x%08x", dice(), dice(), dice(), dice());
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
    {
        std::ofstream out(file, std::ios::trunc);
        if (out) out << made << "\n";
    }

    return read() == made ? std::string(made) : std::string();
}

static std::string LauncherFingerprint()
{
    static std::string cached;
    if (!cached.empty()) return cached;

    const std::string who = ThisUsersLauncherId();

    wchar_t self[MAX_PATH];
    std::string exeHash = GetModuleFileNameW(nullptr, self, MAX_PATH) ? CalculateFileSHA256(self) : std::string();

    unsigned long long h = 1469598103934665603ull;
    for (char c : CURRENT_LAUNCHER_VERSION + "|" + exeHash + "|" + who) { h ^= (unsigned char)c; h *= 1099511628211ull; }
    char buf[48];
    std::snprintf(buf, sizeof(buf), "%s-%016llx", CURRENT_LAUNCHER_VERSION.c_str(), h);
    cached = buf;
    return cached;
}

static void RecordTermsAccepted()
{
    WritePrivateProfileStringA("Terms", "Accepted", LauncherFingerprint().c_str(), ".\\NVOPrefs.ini");
    std::time_t now = std::time(nullptr);
    std::tm local{};
    localtime_s(&local, &now);
    char when[32];
    std::strftime(when, sizeof(when), "%Y-%m-%d %H:%M", &local);
    WritePrivateProfileStringA("Terms", "AcceptedOn", when, ".\\NVOPrefs.ini");
    AppLog("Terms and rules accepted for launcher v" + CURRENT_LAUNCHER_VERSION + ".");
}

static const char* kNVRSha256 = "0B160BDA59444193BF561EF1380E185E0DD0DBDFCB5752B606D5545E3118B541";

static bool NVRFileIsGenuine(const std::filesystem::path& file)
{
    std::error_code ec;
    if (!std::filesystem::exists(file, ec)) return false;
    return _stricmp(CalculateFileSHA256(file.wstring()).c_str(), kNVRSha256) == 0;
}

static const char* kNVGXSha256 = "7F21A44643C7B1FDB8389DE03311730BF30BCA9C20AD12E477DD57F354666168";
static const char* kNVGXStubSha256 = "9264A4CC8F3A39D957E9B8B9108A8AAC2FC86BF67BFF004C5B1E439A1DB5C174";

static bool NVGXFilesAreGenuine(const std::filesystem::path& nvsePlugins)
{
    std::error_code ec;
    const std::filesystem::path nvgx = nvsePlugins / "NVGX.dll";
    const std::filesystem::path stub = nvsePlugins / "NewVegasReloaded.dll";
    if (!std::filesystem::exists(nvgx, ec) || !std::filesystem::exists(stub, ec)) {
        return false;
    }
    if (_stricmp(CalculateFileSHA256(nvgx.wstring()).c_str(), kNVGXSha256) != 0) {
        return false;
    }
    return _stricmp(CalculateFileSHA256(stub.wstring()).c_str(), kNVGXStubSha256) == 0;
}

static void RefreshNVGXStatus(const std::filesystem::path& fnvRoot)
{
    const std::filesystem::path nvsePlugins = fnvRoot / "Data" / "NVSE" / "Plugins";
    std::error_code ec;
    std::filesystem::path nvgxRead = nvsePlugins / "NVGX.dll";
    if (!std::filesystem::exists(nvgxRead, ec)) {
        nvgxRead = nvsePlugins / "NVGX.dll.disabled";
    }
    std::filesystem::path stubRead = nvsePlugins / "NewVegasReloaded.dll";
    if (!std::filesystem::exists(stubRead, ec)) {
        stubRead = nvsePlugins / "NewVegasReloaded.dll.disabled";
    }

    if (!std::filesystem::exists(nvgxRead, ec)) {
        g_NVGXStatus = 0;
        return;
    }
    if (_stricmp(CalculateFileSHA256(nvgxRead.wstring()).c_str(), kNVGXSha256) != 0) {
        g_NVGXStatus = 2;
        return;
    }
    if (!std::filesystem::exists(stubRead, ec) || _stricmp(CalculateFileSHA256(stubRead.wstring()).c_str(), kNVGXStubSha256) != 0) {
        g_NVGXStatus = 3;
        return;
    }
    g_NVGXStatus = 1;
}

static void RefreshNVRStatus(const std::filesystem::path& fnvRoot)
{
    const std::filesystem::path nvsePlugins = fnvRoot / "Data" / "NVSE" / "Plugins";
    const std::filesystem::path nvrPath = nvsePlugins / "NewVegasReloaded.dll";
    const std::filesystem::path nvrDisabled = nvsePlugins / "NewVegasReloaded.dll.disabled";
    std::error_code ec;

    std::filesystem::path nvrRead;
    if (std::filesystem::exists(nvrPath, ec)) nvrRead = nvrPath;
    else if (std::filesystem::exists(nvrDisabled, ec)) nvrRead = nvrDisabled;

    if (nvrRead.empty()) g_NVRStatus = 0;
    else g_NVRStatus = NVRFileIsGenuine(nvrRead) ? 1 : 2;

    if (g_NVRStatus == 2 && _stricmp(CalculateFileSHA256(nvrRead.wstring()).c_str(), kNVGXStubSha256) == 0) {
        g_NVRStatus = 3;
    }
}

struct SetupState {
    bool checked = false;
    std::filesystem::path root;
    XnvseCheck xnvse;
    LargeAddress laa = LargeAddress::Unknown;
    std::filesystem::path patcher;
    bool gameLauncher = false;
    IniCheck ini;
    bool iniSuppressed = false;
    bool prefs = true;
    bool leftoversScanning = false;
    bool leftoversScanned = false;
    std::shared_ptr<const LeftoverScan> leftovers = std::make_shared<LeftoverScan>();
    std::string leftoversDecided;
};
static std::mutex g_SetupLock;
static SetupState g_Setup;
static std::atomic<bool> g_SetupBusy{ false };
static std::atomic<float> g_LeftoverProgress{ 0.0f };
static std::atomic<bool> g_OpenedXnvsePage{ false };

static SetupState SetupSnapshot()
{
    std::lock_guard<std::mutex> lock(g_SetupLock);
    return g_Setup;
}

static std::string Megabytes(std::uint64_t bytes)
{
    char buf[32];
    if (bytes >= (1ull << 30)) std::snprintf(buf, sizeof(buf), "%.1f GB", bytes / 1073741824.0);
    else if (bytes >= (1ull << 20)) std::snprintf(buf, sizeof(buf), "%.0f MB", bytes / 1048576.0);
    else std::snprintf(buf, sizeof(buf), "%.0f KB", (std::max)(1.0, bytes / 1024.0));
    return buf;
}

static std::string Count(size_t n, const char* one, const char* many)
{
    return std::to_string(n) + " " + (n == 1 ? one : many);
}

static void RunSetupChecks(const std::filesystem::path& fnvRoot, bool scanLeftovers)
{
    SetupState s;
    s.root = fnvRoot;
    s.xnvse = CheckXnvse(fnvRoot);
    s.laa = CheckLargeAddress(fnvRoot);
    s.patcher = FindPatcher(fnvRoot);
    std::error_code ec;
    s.gameLauncher = std::filesystem::exists(fnvRoot / "FalloutNVLauncher.exe", ec);
    s.ini = CheckFalloutIni();
    char dontAsk[64] = "";
    GetPrivateProfileStringA("Setup", "IniDontAsk", "", dontAsk, sizeof(dontAsk), ".\\NVOPrefs.ini");
    s.iniSuppressed = dontAsk[0] && ReferenceIniStamp() == dontAsk;
    s.prefs = PrefsIniExists();
    s.leftoversDecided = FolderState(fnvRoot, L"Leftovers", L"Decided");
    {
        std::lock_guard<std::mutex> lock(g_SetupLock);
        s.leftoversScanned = g_Setup.leftoversScanned && g_Setup.root == fnvRoot;
        s.leftovers = s.leftoversScanned ? g_Setup.leftovers : std::make_shared<LeftoverScan>();
        s.checked = true;
        g_Setup = s;
    }

    AppLog(std::string("Setup: xNVSE ") + (s.xnvse.ok() ? s.xnvse.version : (s.xnvse.tooOld ? "too old (" + s.xnvse.version + ")" : "missing"))
        + ", " + (s.laa == LargeAddress::Patched ? "4GB patched" : s.laa == LargeAddress::NotPatched ? "NOT 4GB patched" : "4GB patch unknown")
        + ", Fallout.ini " + (!s.ini.exists ? "missing" : s.ini.differences ? std::to_string(s.ini.differences) + " difference(s)" : "matches"), true);

    if (!s.xnvse.ok() && !g_OpenedXnvsePage.exchange(true)) {
        AppLog("xNVSE is not installed in your game folder. Its download page has been opened in your browser.");
        OpenUrl(kXnvseDownloadPage);
    }
    static std::atomic<int> saidLaa{ -1 };
    if (saidLaa.exchange((int)s.laa) != (int)s.laa && s.laa == LargeAddress::NotPatched)
        AppLog("Fallout: New Vegas is not 4GB patched, so it can use only 2 GB of memory. See Setup.");

    if (!scanLeftovers || !s.leftoversDecided.empty() || s.leftoversScanned || PackIsInstalled(fnvRoot)) return;
    {
        std::lock_guard<std::mutex> lock(g_SetupLock);
        g_Setup.leftoversScanning = true;
    }
    g_LeftoverProgress = 0.0f;
    auto scan = std::make_shared<LeftoverScan>(FindLeftovers(fnvRoot,
        { fnvRoot / "NVO" / kGameServers[0].zipName, fnvRoot / "NVO" / kGameServers[1].zipName }, &g_LeftoverProgress, &g_LaunchBusy));
    {
        std::lock_guard<std::mutex> lock(g_SetupLock);
        g_Setup.leftoversScanning = false;
        g_Setup.leftoversScanned = !scan->cancelled;
        if (!scan->cancelled) g_Setup.leftovers = scan;
    }
    if (scan->cancelled) AppLog("The look for leftover files was stopped by Join; it runs again next time.", true);
    else if (scan->files > 0)
        AppLog(Count(scan->files, "file", "files") + " (" + Megabytes(scan->bytes) + ") left in your game folder by older launchers. See Setup.");
}

static void StartSetupCheck(bool scanLeftovers)
{
    if (g_SetupBusy.exchange(true)) return;
    const std::filesystem::path root = std::filesystem::path(FindGameDirectoryW());
    std::thread([root, scanLeftovers]() {
        RunSetupChecks(root, scanLeftovers);
        g_SetupBusy = false;
    }).detach();
}

struct ServerFigures {
    int players = 0, maxPlayers = 64, tier = 0, prioTotal = 0, prioUsed = 0;
    bool answered = false;
};
static std::mutex g_PingLock;
static ServerFigures g_Figures[2];

static void PingThread()
{
    for (;;) {
        const LauncherState st = g_State;
        if (st == LauncherState::Dashboard || st == LauncherState::Processing || st == LauncherState::GameRunning) {
            const int serverCount = g_IsTester ? 2 : 1;
            for (int si = 0; si < serverCount; ++si) {
                ServerFigures f;
                {
                    std::lock_guard<std::mutex> lock(g_PingLock);
                    f = g_Figures[si];
                }
                std::string pingRes;
                std::string pingUrl = kGameServers[si].gameUrl + "/ping";
                const std::string account = g_AuthSession.accountId;
                if (!account.empty()) pingUrl += "?account=" + account;
                f.answered = false;
                if (httpGet(pingUrl, pingRes)) {
                    try {
                        json pJson = json::parse(pingRes);
                        f.players = pJson.value("players", 0);
                        f.maxPlayers = pJson.value("max_players", 64);
                        f.tier = pJson.value("your_tier", 0);
                        f.prioTotal = pJson.value("your_priority_total", 0);
                        f.prioUsed = pJson.value("your_priority_used", 0);
                        f.answered = true;
                    }
                    catch (...) {}
                }
                std::lock_guard<std::mutex> lock(g_PingLock);
                g_Figures[si] = f;
            }
        }
        std::this_thread::sleep_for(std::chrono::seconds(3));
    }
}

static void CoopListThread()
{
    auto last = std::chrono::steady_clock::now() - std::chrono::hours(1);
    for (;;) {
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
        const LauncherState st = g_State;
        if (st != LauncherState::Dashboard && st != LauncherState::Processing && st != LauncherState::GameRunning) continue;
        const auto every = g_CoopListShowing ? std::chrono::seconds(3) : std::chrono::seconds(10);
        if (!g_CoopListNow.exchange(false) && std::chrono::steady_clock::now() - last < every) continue;
        last = std::chrono::steady_clock::now();
        {
            const CoopReply r = CoopRequest("GET", BASE_URL + "/api/coop/list", "", {}, 8);
            std::vector<CoopServerEntry> list;
            std::string why;
            const bool ok = r.reached && r.status == 200 && ParseCoopList(r.body, list, why);
            std::lock_guard<std::mutex> lock(g_CoopLock);
            if (ok) {
                g_CoopServers = list;
                g_CoopNote = list.empty() ? "No co-op servers are up right now." : "";
            }
            else if (g_CoopServers.empty()) g_CoopNote = "NV:O's co-op list could not be reached.";
        }
    }
}

static void RecoverInterruptedSession(const std::filesystem::path& fnvRoot) {
    if (GameIsRunning()) {
        AppLog("Fallout: New Vegas is running, so the game folder is left alone until it closes.");
        return;
    }

    size_t strandedDlls = 0;
    {
        std::error_code dec;
        for (auto it = std::filesystem::recursive_directory_iterator(fnvRoot / "NVO_DLL_Backups", dec);
             !dec && it != std::filesystem::recursive_directory_iterator(); it.increment(dec))
            if (it->is_regular_file(dec)) ++strandedDlls;
    }
    if (DLLGuard::recoverStranded(fnvRoot) && strandedDlls > 0) {
        AppLog("Plugins left set aside by an earlier session have been put back.");
    }

    {
        const std::filesystem::path nvsePlugins = fnvRoot / "Data" / "NVSE" / "Plugins";
        const std::filesystem::path nvrPath = nvsePlugins / "NewVegasReloaded.dll";
        const std::filesystem::path nvrDisabled = nvsePlugins / "NewVegasReloaded.dll.disabled";
        std::error_code nvrEc;
        if (std::filesystem::exists(nvrDisabled, nvrEc) && !std::filesystem::exists(nvrPath, nvrEc)) {
            std::filesystem::rename(nvrDisabled, nvrPath, nvrEc);
            if (!nvrEc) AppLog("New Vegas Reloaded was left disabled by an earlier session; restored.");
        }

        const std::filesystem::path nvgxPath = nvsePlugins / "NVGX.dll";
        const std::filesystem::path nvgxDisabled = nvsePlugins / "NVGX.dll.disabled";
        if (std::filesystem::exists(nvgxDisabled, nvrEc) && !std::filesystem::exists(nvgxPath, nvrEc)) {
            std::filesystem::rename(nvgxDisabled, nvgxPath, nvrEc);
            if (!nvrEc) {
                AppLog("New Vegas Graphics Extender was left disabled by an earlier session; restored.");
            }
        }
    }

    PutSaveFolderBack(fnvRoot);

    bool tookPackOut = false;
    if (PackIsInstalled(fnvRoot)) {
        const PackRemoveResult r = RemovePack(fnvRoot);
        tookPackOut = true;
        AppLog("The last session did not end through the launcher, so NV:O's files were still in your game "
            "folder. Took " + std::to_string(r.removed) + " back out and put " + std::to_string(r.restored) + " of yours back.");
        if (r.failed) AppLog(std::to_string(r.failed) + " could not be taken out yet (" + r.firstFailure + ").");
    }

    char localAppData[MAX_PATH];
    if (FAILED(SHGetFolderPathA(NULL, CSIDL_LOCAL_APPDATA, NULL, 0, localAppData))) return;

    const std::filesystem::path appData = std::filesystem::path(localAppData) / "FalloutNV";
    const std::filesystem::path pluginsTxt = appData / "plugins.txt";
    const std::filesystem::path pluginsBackup = appData / "plugins.txt.backup";
    const std::filesystem::path loadOrderTxt = appData / "loadorder.txt";
    const std::filesystem::path loadOrderBackup = appData / "loadorder.txt.backup";

    std::error_code ec;
    if (!std::filesystem::exists(pluginsBackup, ec)) return;

    bool ours = false;
    {
        std::ifstream in(pluginsTxt);
        std::string line;
        while (std::getline(in, line)) {
            if (line.find("NVOPlr.esp") != std::string::npos || line.find(kCoopPluginsMarker) != std::string::npos) { ours = true; break; }
        }
    }

    if (!ours) {
        std::filesystem::remove(pluginsBackup, ec);
        std::filesystem::remove(loadOrderBackup, ec);
        return;
    }

    restoreFile(pluginsBackup, pluginsTxt);
    restoreFile(loadOrderBackup, loadOrderTxt);
    std::filesystem::remove(pluginsBackup, ec);
    std::filesystem::remove(loadOrderBackup, ec);
    if (!tookPackOut) LegacyCleanup(fnvRoot);

    AppLog("The last session did not close through the launcher, so New Vegas: Online was still "
        "switched on in your load order. It has been put back the way you had it.");
}

void StartupThread() {
    std::filesystem::path currentPath = std::filesystem::current_path();
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(currentPath)) {
        if (entry.path().extension() == ".old") std::filesystem::remove(entry.path(), ec);
    }

    AppLog("Starting launcher...", true);
    PerformAutoUpdate();

    AppLog("Checking game directories...", true);
    std::filesystem::path fnvRoot = std::filesystem::path(FindGameDirectoryW());

    g_PathErrorMessage = DescribeBadGameFolder(fnvRoot);

    if (g_PathErrorMessage.empty()) RecoverInterruptedSession(fnvRoot);

    if (!g_TermsAccepted) {
        char saved[128] = "";
        GetPrivateProfileStringA("Terms", "Accepted", "", saved, sizeof(saved), ".\\NVOPrefs.ini");
        if (saved[0] && LauncherFingerprint() == saved) g_TermsAccepted = true;
        else {
            AppLog("Waiting for the terms and rules to be accepted.", true);
            g_TermsAsked = true;
            while (!g_TermsAccepted) std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
    }

    RefreshAllowedList(kGameServers[g_SelectedServer]);

    if (!g_PathErrorMessage.empty()) {
        AppLog("Error: " + g_PathErrorMessage);
        g_State = LauncherState::PathPrompt;
        return;
    }

    AppLog("Game directory: " + fnvRoot.string(), true);
    RefreshNVRStatus(fnvRoot);
    RefreshNVGXStatus(fnvRoot);
    LoadGameSettings(fnvRoot);
    StartSetupCheck(true);

    static std::once_flag pinging;
    std::call_once(pinging, []() { std::thread(PingThread).detach(); std::thread(CoopListThread).detach(); });

    AppLog("Loading saved session...", true);

    if (LoadSession(g_AuthSession)) {
        AppLog("Validating session...", true);
        LoginStatusResult status = GetLoginStatus(g_AuthSession.sessionId);

        if (status.valid && !status.accountId.empty()) {

            AccessResult access = CheckBetaAccess(g_AuthSession.sessionId);
            if (!access.ok) {
                AppLog("LOGIN FAILED: " + access.logLine);
                g_AuthErrorMessage = access.message;
                ClearSession();
                g_State = LauncherState::Login;
                return;
            }

            AppLog("Login successful.", true);

            if (NotifyMultiplayerServer(g_AuthSession)) {
                g_State = LauncherState::Dashboard;
                StartFallNet(FallNetAfterLogin);
                return;
            }
            else {
                AppLog("Error: Multiplayer server is offline.");
                g_AuthErrorMessage = "Server unreachable. Please log in again.";
            }
        }
        else {
            g_AuthErrorMessage = "Session expired. Please log in again.";
        }
        ClearSession();
    }

    AppLog("Waiting for login...", true);
    g_State = LauncherState::Login;
}

static std::atomic<bool> g_FallNetBusy{ false };
static std::string g_FallNetName;
static std::atomic<bool> g_WaitingForSteam{ true };

static void StartFallNet(std::function<void()> fn)
{
    g_FallNetBusy = true;
    std::thread([fn]() {
        try { fn(); }
        catch (...) { AppLog("Fall-Net: something went wrong in that form. Try again."); }
        g_FallNetBusy = false;
    }).detach();
}

static json FallNetCall(const std::string& path, const json& body)
{
    const CoopReply c = CoopRequest("POST", BASE_URL + "/auth/fallnet/" + path, body.dump(), {}, 20);
    json r = json::parse(c.body, nullptr, false);
    if (!r.is_object()) r = json::object();
    if (!c.reached) return { {"ok", false}, {"message", "Fall-Net could not be reached. Check your connection and try again."} };
    if (c.status != 200 || !r.value("ok", false)) {
        r["ok"] = false;
        if (!r.contains("message") || !r["message"].is_string() || r["message"].get<std::string>().empty())
            r["message"] = "Fall-Net said no (" + std::to_string(c.status) + ").";
    }
    return r;
}

static void FallNetSay(const std::string& id, const std::string& title, const std::string& body)
{
    CoopQuestion q;
    q.id = id;
    q.title = title;
    q.body = body;
    q.buttons = { "OK" };
    CoopAsk(q);
}

static std::atomic<bool> g_Moderator{ false };
static std::atomic<bool> g_ModBusy{ false };
static std::atomic<bool> g_ModLoading{ false };
static std::vector<ModRow> g_ModRows;
static std::string g_ModNote;
static int g_ModSelected = -1;

static void ModerationRefresh(AuthenticatedSession auth)
{
    if (g_ModLoading.exchange(true)) {
        return;
    }
    const json r = FallNetCall("moderation/list", { {"session", auth.sessionId}, {"account", auth.accountId} });
    g_ModLoading = false;
    if (!r.value("ok", false)) {
        const std::string reason = r.value("reason", "");
        std::lock_guard<std::mutex> lock(g_CoopLock);
        if (reason == "missing_role" || reason == "account_not_linked" || reason == "not_a_member" || reason == "session_expired") {
            g_Moderator = false;
            g_ModRows.clear();
            return;
        }
        g_ModNote = r.value("message", "The list could not be loaded.");
        return;
    }
    std::vector<ModRow> rows;
    if (r.contains("people") && r["people"].is_array()) {
        for (const json& person : r["people"]) {
            ModRow row;
            row.accountId = person.value("account_id", "");
            row.name = person.value("name", "");
            row.kind = person.value("state", "");
            row.reason = person.value("reason", "");
            row.by = person.value("by", "");
            char until[32] = "";
            const std::time_t when = (std::time_t)person.value("until", 0.0);
            std::tm local = {};
            localtime_s(&local, &when);
            std::strftime(until, sizeof(until), "%d %b %H:%M", &local);
            row.state = "Banned";
            if (row.kind == "timed_out") {
                row.state = std::string("Timed out until ") + until;
            }
            if (row.kind == "kicked") {
                row.state = std::string("Kicked until ") + until;
            }
            rows.push_back(row);
        }
    }
    if (!g_Moderator) {
        AppLog("Moderation: this login holds the moderator role, so the Moderation tab is open.");
    }
    std::lock_guard<std::mutex> lock(g_CoopLock);
    g_Moderator = true;
    g_ModRows = rows;
    g_ModNote.clear();
}

static void ModerationAct(AuthenticatedSession auth, std::string action, std::string who)
{
    json body = { {"session", auth.sessionId}, {"account", auth.accountId}, {"action", action}, {"target", who} };
    if (action == "ban" || action == "timeout" || action == "kick") {
        CoopQuestion q;
        q.id = "moderation_" + action;
        q.title = "Ban a player";
        q.body = "Bans the Fall-Net account from NV:O until it is unbanned. It is taken out of the game at once, and the reason is shown to them.";
        q.buttons = { "Ban", "Cancel" };
        if (action == "timeout") {
            q.title = "Time a player out";
            q.body = "Keeps the Fall-Net account out of NV:O for the minutes given (up to 28 days). It is taken out of the game at once.";
            q.buttons = { "Time out", "Cancel" };
        }
        if (action == "kick") {
            q.title = "Kick a player";
            q.body = "Takes the player out of the game. They can join again in 10 minutes, or straight away if you unkick them.";
            q.buttons = { "Kick", "Cancel" };
        }
        q.fields = { { "Fall-Net username", false, who }, { "Reason (they see it)" } };
        if (action == "timeout") {
            q.fields.push_back({ "Minutes", false, "60" });
        }
        std::vector<std::string> typed;
        if (CoopAsk(q, nullptr, &typed) != 0 || typed.empty()) {
            g_ModBusy = false;
            return;
        }
        body["target"] = typed[0];
        if (typed.size() > 1) {
            body["reason"] = typed[1];
        }
        if (action == "timeout" && typed.size() > 2) {
            body["minutes"] = std::atoi(typed[2].c_str());
        }
    }
    const json r = FallNetCall("moderation/act", body);
    AppLog("Moderation: " + r.value("message", std::string("no answer")));
    FallNetSay("moderation_done", "Moderation", r.value("message", std::string("Done.")));
    ModerationRefresh(auth);
    g_ModBusy = false;
}

static bool FallNetClaim()
{
    std::string note = "NV:O accounts now have their own username and password, so you can log in without Steam or Discord. "
                       "Your account, saves and everything else stay as they are.";
    std::string name;
    for (int attempt = 0; attempt < 8; ++attempt) {
        CoopQuestion q;
        q.id = "fallnet_claim_" + std::to_string(attempt);
        q.title = "Pick your Fall-Net username";
        q.body = note;
        q.fields = { { "Username (3 to 20 letters, numbers or _)", false, name }, { "Password (8 or more characters)", true },
                     { "Password again", true } };
        q.buttons = { "Save", "Later" };
        std::vector<std::string> typed;
        if (CoopAsk(q, nullptr, &typed) != 0) { AppLog("Fall-Net username left for later. It is asked again at the next login.", true); return false; }
        typed.resize(3);
        name = typed[0];
        if (typed[1] != typed[2]) { note = "The two passwords were not the same. Try again."; continue; }

        const json r = FallNetCall("claim", { {"session", g_AuthSession.sessionId}, {"username", name}, {"password", typed[1]} });
        if (r.value("ok", false)) {
            { std::lock_guard<std::mutex> lock(g_CoopLock); g_FallNetName = r.value("username", ""); }
            AppLog("Your Fall-Net username is " + r.value("username", "") + ".");
            return true;
        }
        note = r.value("message", "");
    }
    return false;
}

static void FallNetAfterLogin()
{
    const json me = FallNetCall("me", { {"session", g_AuthSession.sessionId} });
    if (!me.value("ok", false)) return;
    const std::string name = me.value("username", "");
    { std::lock_guard<std::mutex> lock(g_CoopLock); g_FallNetName = name; }
    if (name.empty() && (me.value("steam", false) || me.value("discord", false))) FallNetClaim();
}

static void FallNetLoggedIn(const AuthenticatedSession& auth, const std::string& username)
{
    g_AuthSession = auth;
    { std::lock_guard<std::mutex> lock(g_CoopLock); g_FallNetName = username; }
    AccessResult access = CheckBetaAccess(auth.sessionId);
    if (!access.ok) {
        AppLog("LOGIN FAILED: " + access.logLine);
        g_AuthErrorMessage = access.message;
        g_AuthSession = AuthenticatedSession();
        g_State = LauncherState::Login;
        return;
    }
    if (!NotifyMultiplayerServer(g_AuthSession)) {
        g_AuthErrorMessage = "Error: Failed to connect to multiplayer server.";
        g_State = LauncherState::Login;
        return;
    }
    SaveSession(g_AuthSession);
    AppLog(username.empty() ? std::string("Logged in.") : "Logged in as " + username + ".");
    g_State = LauncherState::Dashboard;
    FallNetAfterLogin();
}

static void FallNetLoginThread()
{
    g_AuthErrorMessage.clear();
    std::string note = "Your Fall-Net username and password.";
    std::string name;
    for (int attempt = 0; attempt < 8; ++attempt) {
        CoopQuestion q;
        q.id = "fallnet_login_" + std::to_string(attempt);
        q.title = "Log in to Fall-Net";
        q.body = note;
        q.fields = { { "Username", false, name }, { "Password", true } };
        q.buttons = { "Log in", "Cancel" };
        std::vector<std::string> typed;
        if (CoopAsk(q, nullptr, &typed) != 0) return;
        typed.resize(2);
        name = typed[0];

        const json r = FallNetCall("login", { {"username", name}, {"password", typed[1]}, {"device", ThisUsersLauncherId()} });
        if (r.value("ok", false)) {
            AuthenticatedSession auth;
            auth.sessionId = r.value("session_id", "");
            auth.accountId = r.value("account_id", "");
            FallNetLoggedIn(auth, r.value("username", ""));
            return;
        }
        note = r.value("message", "");
        AppLog("Fall-Net login refused: " + note, true);
    }
}

static bool FallNetVerifyEmail(std::string note)
{
    for (int attempt = 0; attempt < 6; ++attempt) {
        CoopQuestion q;
        q.id = "fallnet_code_" + std::to_string(attempt);
        q.title = "Check your email";
        q.body = note + " If it does not come, look in spam, or verify it later from Account.";
        q.fields = { { "The 6-digit code" } };
        q.buttons = { "Verify", "Later" };
        std::vector<std::string> typed;
        if (CoopAsk(q, nullptr, &typed) != 0) return false;
        typed.resize(1);

        const json r = FallNetCall("email/verify", { {"session", g_AuthSession.sessionId}, {"code", typed[0]} });
        if (r.value("ok", false)) { AppLog("Your email is verified.", true); return true; }
        note = r.value("message", "");
    }
    return false;
}

static void FallNetSignUpThread()
{
    g_AuthErrorMessage.clear();
    std::string note = "A username and password are all you need: no Steam or Discord. An email is optional, and only gets a code "
                       "if you lose your password.";
    std::string name, email;
    for (int attempt = 0; attempt < 8; ++attempt) {
        CoopQuestion q;
        q.id = "fallnet_signup_" + std::to_string(attempt);
        q.title = "Create a Fall-Net account";
        q.body = note;
        q.fields = { { "Username (3 to 20 letters, numbers or _)", false, name }, { "Password (8 or more characters)", true },
                     { "Password again", true }, { "Email (optional)", false, email } };
        q.buttons = { "Create account", "Cancel" };
        std::vector<std::string> typed;
        if (CoopAsk(q, nullptr, &typed) != 0) return;
        typed.resize(4);
        name = typed[0];
        email = typed[3];
        if (typed[1] != typed[2]) { note = "The two passwords were not the same. Try again."; continue; }

        const json r = FallNetCall("register", { {"username", name}, {"password", typed[1]}, {"email", email},
                                                 {"device", ThisUsersLauncherId()} });
        if (!r.value("ok", false)) { note = r.value("message", ""); continue; }

        AuthenticatedSession auth;
        auth.sessionId = r.value("session_id", "");
        auth.accountId = r.value("account_id", "");
        g_AuthSession = auth;
        AppLog("Fall-Net account " + name + " created.");
        const std::string emailNote = r.value("message", "");
        if (r.value("email_code", "") == "sent") FallNetVerifyEmail(emailNote);
        else if (!emailNote.empty()) FallNetSay("fallnet_email_note", "Your email", emailNote);
        FallNetLoggedIn(auth, r.value("username", ""));
        return;
    }
}

static void FallNetRecoverThread()
{
    g_AuthErrorMessage.clear();

    std::string note = "Type the email on your Fall-Net account. A code goes to it, with your username.";
    std::string email;
    bool sent = false;
    for (int attempt = 0; attempt < 6 && !sent; ++attempt) {
        CoopQuestion q;
        q.id = "fallnet_recover_" + std::to_string(attempt);
        q.title = "Forgot your password?";
        q.body = note;
        q.fields = { { "Email", false, email } };
        q.buttons = { "Send code", "Cancel" };
        std::vector<std::string> typed;
        if (CoopAsk(q, nullptr, &typed) != 0) return;
        typed.resize(1);
        email = typed[0];

        const json r = FallNetCall("recover/start", { {"email", email} });
        note = r.value("message", "");
        sent = r.value("ok", false);
        if (r.value("reason", "") == "email_off") { FallNetSay("fallnet_recover_off", "Forgot your password?", note); return; }
    }
    if (!sent) return;

    std::string code;
    for (int attempt = 0; attempt < 8; ++attempt) {
        CoopQuestion q;
        q.id = "fallnet_reset_" + std::to_string(attempt);
        q.title = "Pick a new password";
        q.body = note;
        q.fields = { { "The code from the email", false, code }, { "New password (8 or more characters)", true }, { "New password again", true } };
        q.buttons = { "Change password", "Cancel" };
        std::vector<std::string> typed;
        if (CoopAsk(q, nullptr, &typed) != 0) return;
        typed.resize(3);
        code = typed[0];
        if (typed[1] != typed[2]) { note = "The two passwords were not the same. Try again."; continue; }

        const json r = FallNetCall("recover/finish", { {"email", email}, {"code", code}, {"password", typed[1]} });
        if (r.value("ok", false)) {
            const std::string name = r.value("username", "");
            FallNetSay("fallnet_recovered", "Password changed", name.empty() ? std::string("You are logged in.")
                : "You are logged in as " + name + ". Log in with that username and your new password from now on.");
            AuthenticatedSession auth;
            auth.sessionId = r.value("session_id", "");
            auth.accountId = r.value("account_id", "");
            FallNetLoggedIn(auth, name);
            return;
        }
        if (r.value("reason", "") == "wrong_code") code.clear();
        note = r.value("message", "");
    }
}

static void FallNetBrowserLoginThread(bool steam)
{
    const std::string what = steam ? "Steam" : "Discord";
    g_AuthErrorMessage.clear();
    g_WaitingForSteam = steam;
    g_State = LauncherState::WaitingForBrowser;
    const AuthStartResult start = StartAuth();
    if (!start.ok) { g_AuthErrorMessage = "Fall-Net could not be reached. Check your connection and try again."; g_State = LauncherState::Login; return; }
    if (!OpenUrl(steam ? start.steamUrl : start.discordUrl)) { g_AuthErrorMessage = "Your browser could not be opened."; g_State = LauncherState::Login; return; }

    const auto until = std::chrono::steady_clock::now() + std::chrono::minutes(5);
    while (std::chrono::steady_clock::now() < until) {
        std::this_thread::sleep_for(std::chrono::milliseconds(750));
        const LoginStatusResult status = GetLoginStatus(start.sessionId);
        if (!status.valid) break;
        if ((steam ? status.steamId : status.discordId).empty()) continue;
        if (status.accountId.empty()) {
            g_AuthErrorMessage = "That " + what + " account is not linked to a Fall-Net account. Log in with your username and link it "
                                 "from Account, or create a Fall-Net account.";
            g_State = LauncherState::Login;
            return;
        }
        AuthenticatedSession auth;
        auth.sessionId = start.sessionId;
        auth.accountId = status.accountId;
        auth.steamId = status.steamId;
        auth.discordId = status.discordId;
        FallNetLoggedIn(auth, std::string());
        return;
    }
    g_AuthErrorMessage = "The " + what + " login did not finish. Try again.";
    g_State = LauncherState::Login;
}

static void FallNetAccountThread()
{
    for (int round = 0; round < 100; ++round) {
        const json me = FallNetCall("me", { {"session", g_AuthSession.sessionId} });
        if (!me.value("ok", false)) { FallNetSay("fallnet_account_no", "Fall-Net account", me.value("message", "")); return; }

        const std::string name = me.value("username", ""), email = me.value("email", ""), pending = me.value("pending_email", "");
        const std::string discordName = me.value("discord_username", "");
        const bool steam = me.value("steam", false), discord = me.value("discord", false), hasPassword = me.value("has_password", false);
        { std::lock_guard<std::mutex> lock(g_CoopLock); g_FallNetName = name; }

        CoopQuestion page;
        page.id = "fallnet_account_" + std::to_string(round);
        page.title = name.empty() ? std::string("Your Fall-Net account") : name;
        page.body = "Change your password, add an email for a lost password, and link Steam or Discord as other ways to log in.";
        page.lines = {
            "Username:  " + (name.empty() ? std::string("none yet") : name),
            std::string("Password:  ") + (hasPassword ? "set" : "none yet"),
            "Email:     " + (!email.empty() ? email + (me.value("email_verified", false) ? " (verified)" : "")
                            : !pending.empty() ? pending + " (not verified yet)" : std::string("none")),
            std::string("Steam:     ") + (steam ? "linked" : "not linked"),
            "Discord:   " + (discord ? "linked" + (discordName.empty() ? std::string() : " (" + discordName + ")") : std::string("not linked")),
        };
        page.buttons = { "Password", "Email", "Steam", "Discord", "Close" };
        const int pressed = CoopAsk(page);

        if (pressed == 0 && name.empty()) {
            FallNetClaim();
        }
        else if (pressed == 0) {
            const bool needsOld = hasPassword && me.value("method", "") == "password";
            std::string note = needsOld ? "Your current password, then the new one." : "Pick a new password.";
            for (int attempt = 0; attempt < 6; ++attempt) {
                CoopQuestion q;
                q.id = "fallnet_password_" + std::to_string(attempt);
                q.title = "Change your password";
                q.body = note;
                if (needsOld) q.fields.push_back({ "Current password", true });
                q.fields.push_back({ "New password (8 or more characters)", true });
                q.fields.push_back({ "New password again", true });
                q.buttons = { "Change", "Cancel" };
                std::vector<std::string> typed;
                if (CoopAsk(q, nullptr, &typed) != 0) break;
                typed.resize(q.fields.size());
                const std::string& newPassword = typed[needsOld ? 1 : 0];
                if (newPassword != typed[needsOld ? 2 : 1]) { note = "The two new passwords were not the same. Try again."; continue; }

                json body = { {"session", g_AuthSession.sessionId}, {"password", newPassword} };
                if (needsOld) body["old_password"] = typed[0];
                const json r = FallNetCall("password", body);
                if (r.value("ok", false)) { FallNetSay("fallnet_password_done", "Password changed", r.value("message", "")); break; }
                note = r.value("message", "");
            }
        }
        else if (pressed == 1) {
            bool typeNew = true;
            if (!pending.empty() && me.value("email_ready", false)) {
                CoopQuestion q;
                q.id = "fallnet_email_pending";
                q.title = "Verify your email";
                q.body = pending + " is waiting to be verified. Codes for a lost password only go to a verified email.";
                q.buttons = { "Send a code", "Use another", "Back" };
                const int a = CoopAsk(q);
                typeNew = (a == 1);
                if (a == 0) {
                    const json r = FallNetCall("email", { {"session", g_AuthSession.sessionId}, {"email", pending} });
                    if (!r.value("ok", false)) FallNetSay("fallnet_email_no", "Your email", r.value("message", ""));
                    else if (r.value("email_code", "") == "sent") FallNetVerifyEmail(r.value("message", ""));
                    else FallNetSay("fallnet_email_note", "Your email", r.value("message", ""));
                }
            }
            else if (!email.empty()) {
                CoopQuestion q;
                q.id = "fallnet_email_have";
                q.title = "Your email";
                q.body = email + " gets a code if you lose your password.";
                q.buttons = { "Change it", "Remove it", "Back" };
                const int a = CoopAsk(q);
                typeNew = (a == 0);
                if (a == 1) {
                    const json r = FallNetCall("email/remove", { {"session", g_AuthSession.sessionId} });
                    if (!r.value("ok", false)) FallNetSay("fallnet_email_no", "Your email", r.value("message", ""));
                }
            }
            std::string note = "Codes for a lost password go to this address, and nowhere else. Nobody else sees it.";
            std::string typedEmail;
            for (int attempt = 0; typeNew && attempt < 6; ++attempt) {
                CoopQuestion q;
                q.id = "fallnet_email_" + std::to_string(attempt);
                q.title = "Add an email";
                q.body = note;
                q.fields = { { "Email", false, typedEmail } };
                q.buttons = { "Send code", "Cancel" };
                std::vector<std::string> typed;
                if (CoopAsk(q, nullptr, &typed) != 0) break;
                typed.resize(1);
                typedEmail = typed[0];

                const json r = FallNetCall("email", { {"session", g_AuthSession.sessionId}, {"email", typedEmail} });
                if (!r.value("ok", false)) { note = r.value("message", ""); continue; }
                if (r.value("email_code", "") == "sent") FallNetVerifyEmail(r.value("message", ""));
                else FallNetSay("fallnet_email_note", "Your email", r.value("message", ""));
                break;
            }
        }
        else if (pressed == 2 || pressed == 3) {
            const bool forSteam = (pressed == 2);
            const std::string what = forSteam ? "Steam" : "Discord", kind = forSteam ? "steam" : "discord";
            if (forSteam ? steam : discord) {
                CoopQuestion q;
                q.id = "fallnet_unlink_" + kind;
                q.title = "Unlink " + what + "?";
                q.body = "You will not be able to log in with " + what + " any more. Your account and saves stay as they are."
                    + (forSteam ? std::string() : std::string(" Discord roles (supporter tiers and the rest) stop counting until you link it again."));
                q.buttons = { "Unlink", "Back" };
                if (CoopAsk(q) != 0) continue;
                const json r = FallNetCall("unlink", { {"session", g_AuthSession.sessionId}, {"kind", kind} });
                if (!r.value("ok", false)) FallNetSay("fallnet_unlink_no", "Unlink " + what, r.value("message", ""));
                continue;
            }

            const json start = FallNetCall("link/start", { {"session", g_AuthSession.sessionId}, {"kind", kind} });
            if (!start.value("ok", false)) { FallNetSay("fallnet_link_no", "Link " + what, start.value("message", "")); continue; }
            if (!OpenUrl(start.value("url", ""))) { FallNetSay("fallnet_link_no", "Link " + what, "Your browser could not be opened."); continue; }
            CoopQuestion wait;
            wait.id = "fallnet_linking_" + kind;
            wait.title = "Link " + what;
            wait.body = "Log in to " + what + " on the page that just opened. This carries on by itself once you have.";
            wait.buttons = { "Cancel" };
            CoopShowQuestion(wait);
            bool done = false;
            const auto until = std::chrono::steady_clock::now() + std::chrono::minutes(5);
            while (!done && std::chrono::steady_clock::now() < until && CoopPollAnswer() < 0) {
                std::this_thread::sleep_for(std::chrono::milliseconds(750));
                const LoginStatusResult status = GetLoginStatus(g_AuthSession.sessionId);
                done = !(forSteam ? status.steamId : status.discordId).empty();
            }
            CoopHideQuestion();
            if (!done) continue;
            const json r = FallNetCall("link/finish", { {"session", g_AuthSession.sessionId}, {"kind", kind} });
            FallNetSay("fallnet_linked", "Link " + what, r.value("ok", false) ? what + " is linked. You can log in with it from now on." : r.value("message", ""));
        }
        else return;
    }
}

struct OptionalPluginGuard {
    std::vector<std::pair<std::filesystem::path, std::filesystem::path>> renamedFiles;

    void apply(const std::filesystem::path& targetFolder, const std::vector<std::string>& dllNames, bool isAllowed) {
        std::error_code ec;

        for (const auto& dllName : dllNames) {
            std::filesystem::path dllPath = targetFolder / dllName;
            std::filesystem::path disabledPath = targetFolder / (dllName + ".disabled");

            if (isAllowed) {
                if (std::filesystem::exists(disabledPath)) {
                    std::filesystem::rename(disabledPath, dllPath, ec);
                }
            }
            else {
                if (std::filesystem::exists(dllPath)) {
                    std::filesystem::rename(dllPath, disabledPath, ec);
                    renamedFiles.push_back({ disabledPath, dllPath });
                }
            }
        }
    }

    void restore() {
        std::error_code ec;
        for (const auto& pair : renamedFiles) {
            if (std::filesystem::exists(pair.first)) {
                std::filesystem::rename(pair.first, pair.second, ec);
            }
        }
        renamedFiles.clear();
    }

    ~OptionalPluginGuard() { restore(); }
};

static bool HDRIsOn()
{
    const std::wstring prefs = (MyGamesFolder() / "FalloutPrefs.ini").wstring();
    const std::wstring ini = (MyGamesFolder() / "Fallout.ini").wstring();
    int hdr = GetPrivateProfileIntW(L"BlurShaderHDR", L"bDoHighDynamicRange", 1, ini.c_str());
    hdr = GetPrivateProfileIntW(L"BlurShaderHDR", L"bDoHighDynamicRange", hdr, prefs.c_str());
    return hdr != 0;
}

static bool ENBIsInstalled(const std::filesystem::path& fnvRoot)
{
    std::error_code ec;
    if (!std::filesystem::exists(fnvRoot / "d3d9.dll", ec)) {
        return false;
    }
    if (std::filesystem::exists(fnvRoot / "enbseries.ini", ec)) {
        return true;
    }
    return std::filesystem::exists(fnvRoot / "enblocal.ini", ec);
}

static void ApplyLODFlickerFix(OptionalPluginGuard& pluginGuard, const std::filesystem::path& fnvRoot, const std::filesystem::path& dataFolder)
{
    std::error_code ec;
    const std::filesystem::path nvsePlugins = dataFolder / "NVSE" / "Plugins";
    const std::filesystem::path shaders = dataFolder / "Shaders";
    const bool hdr = HDRIsOn();
    const bool shaderMod = g_NVRAllowedThisLaunch || g_NVGXAllowedThisLaunch;
    const bool enb = ENBIsInstalled(fnvRoot);
    bool allowed = false;
    if (hdr && (shaderMod || enb)) {
        allowed = true;
    }

    pluginGuard.apply(nvsePlugins, { "LODFlickerFix.dll" }, allowed);
    pluginGuard.apply(shaders, { "Loose" }, allowed);

    bool terrainAllowed = false;
    if (allowed && std::filesystem::exists(nvsePlugins / "LODFlickerFix.dll", ec)) {
        terrainAllowed = true;
    }
    pluginGuard.apply(nvsePlugins, { "VanillaPlusTerrain.dll" }, terrainAllowed);
    if (!terrainAllowed) {
        AppLog("Vanilla Plus Terrain is off this session too, since LOD Flicker Fix is not loading.");
    }

    if (allowed) {
        AppLog("LOD Flicker Fix is on this session (HDR is on, with a shader mod or an ENB).");
        return;
    }

    if (std::filesystem::exists(shaders / "Loose", ec)) {
        pluginGuard.apply(nvsePlugins, { "Fallout Shader Loader.dll" }, false);
        AppLog("LOD Flicker Fix: Data\\Shaders\\Loose could not be set aside, so Fallout Shader Loader is off this session instead.");
    }
    if (!hdr) {
        AppLog("LOD Flicker Fix is off this session: HDR is off in the game's own launcher (it turns the sky and grass black without it).");
    }
    else {
        AppLog("LOD Flicker Fix is off this session: no New Vegas Reloaded, NVGX or ENB is running (without one, walls and robots go see-through).");
    }
}

static const size_t kReportTailBytes = 192 * 1024;

static std::string ReportPlainText(const std::string& raw)
{
    std::string out;
    out.reserve(raw.size());
    for (unsigned char c : raw) {
        if (c == 10 || c == 13 || c == 9) out += (char)c;
        else if (c >= 0x20 && c <= 0x7E) out += (char)c;
        else out += '.';
    }
    return out;
}

static std::string ReportTail(const std::filesystem::path& path, size_t maxBytes)
{
    std::error_code ec;
    if (path.empty() || !std::filesystem::exists(path, ec)) return "";

    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) return "";

    const std::streamoff size = in.tellg();
    const std::streamoff from = (size > (std::streamoff)maxBytes) ? size - (std::streamoff)maxBytes : 0;
    in.seekg(from, std::ios::beg);

    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    text = ReportPlainText(text);
    if (from > 0) text = "[... earlier lines not sent ...]\n" + text;
    return text;
}

static std::filesystem::path NewestCrashLog(const std::filesystem::path& folder)
{
    std::error_code ec;
    if (!std::filesystem::is_directory(folder, ec)) return std::filesystem::path();

    std::filesystem::path newest;
    std::filesystem::file_time_type newestTime{};
    for (auto& entry : std::filesystem::directory_iterator(folder, ec)) {
        if (ec) break;
        if (!entry.is_regular_file(ec)) continue;

        const std::string ext = entry.path().extension().string();
        if (_stricmp(ext.c_str(), ".log") != 0 && _stricmp(ext.c_str(), ".txt") != 0) continue;

        const auto when = std::filesystem::last_write_time(entry.path(), ec);
        if (ec) { ec.clear(); continue; }
        if (newest.empty() || when > newestTime) {
            newest = entry.path();
            newestTime = when;
        }
    }
    if (newest.empty()) return std::filesystem::path();

    const auto age = std::filesystem::file_time_type::clock::now() - newestTime;
    if (age > std::chrono::hours(24 * 14)) return std::filesystem::path();
    return newest;
}

static std::string NvoCrashLogForReport(const std::filesystem::path& path, size_t maxBytes, bool& endedBadly)
{
    static const size_t kHeaderBytes = 256;
    static const size_t kLineBytes = 160;

    endedBadly = false;
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) return "";

    std::ifstream in(path, std::ios::binary);
    if (!in) return "";
    const std::string all((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (all.size() < kHeaderBytes) return "";

    std::string header = all.substr(0, kHeaderBytes - 1);
    endedBadly = header.find("RUNNING") != std::string::npos;
    const size_t headerEnd = header.find_last_not_of(' ');
    header = (headerEnd == std::string::npos) ? "" : header.substr(0, headerEnd + 1);

    std::vector<std::pair<unsigned long, std::string>> lines;
    for (size_t at = kHeaderBytes; at + kLineBytes <= all.size(); at += kLineBytes) {
        if (all[at] != '#') continue;
        std::string line = all.substr(at, kLineBytes - 1);
        const unsigned long seq = strtoul(line.c_str() + 1, nullptr, 10);
        const size_t end = line.find_last_not_of(' ');
        lines.emplace_back(seq, end == std::string::npos ? std::string() : line.substr(0, end + 1));
    }
    std::sort(lines.begin(), lines.end(),
        [](const auto& a, const auto& b) { return a.first < b.first; });

    size_t first = lines.size();
    size_t used = 0;
    while (first > 0 && used + lines[first - 1].second.size() + 1 <= maxBytes) {
        --first;
        used += lines[first].second.size() + 1;
    }

    std::string out = header + "\n";
    if (first > 0) out += "[... " + std::to_string(first) + " older line(s) not sent ...]\n";
    for (size_t i = first; i < lines.size(); ++i) out += lines[i].second + "\n";
    return ReportPlainText(out);
}

static std::string FileMark(const std::filesystem::path& path)
{
    std::error_code ec;
    if (path.empty() || !std::filesystem::exists(path, ec)) return "";

    const auto size = std::filesystem::file_size(path, ec);
    if (ec) return "";
    const auto when = std::filesystem::last_write_time(path, ec);
    if (ec) return "";

    return path.filename().string() + ":" + std::to_string((unsigned long long)size)
        + ":" + std::to_string((long long)when.time_since_epoch().count());
}

static void SendProblemReport(const std::filesystem::path& fnvRoot,
    const AuthenticatedSession& auth, const std::string& gameUrl)
{
    try {
        if (auth.sessionId.empty()) return;

        const std::filesystem::path logPath = fnvRoot / "nvoph2.log";
        const std::filesystem::path crashPath = NewestCrashLog(fnvRoot / "Crash Logs");
        const std::filesystem::path nvoCrashLogPath = fnvRoot / "nvo_crashlog.log";

        const std::string mark = FileMark(logPath) + "|" + FileMark(crashPath) + "|" + FileMark(nvoCrashLogPath);
        if (mark == "||") return;

        const std::filesystem::path markPath = fnvRoot / "NVO" / "reported.txt";
        {
            std::ifstream in(markPath);
            std::string was;
            if (in && std::getline(in, was) && was == mark) {
                AppLog("Problem reports: nothing new since the last launch.", true);
                return;
            }
        }

        json files = json::array();

        const std::string logText = ReportTail(logPath, kReportTailBytes);
        if (!logText.empty())
            files.push_back(json{ { "name", "nvoph2.log" }, { "text", logText } });

        if (!crashPath.empty()) {
            const std::string crashText = ReportTail(crashPath, kReportTailBytes);
            if (!crashText.empty())
                files.push_back(json{ { "name", crashPath.filename().string() }, { "text", crashText } });
        }

        bool endedBadly = false;
        const std::string nvoCrashLog = NvoCrashLogForReport(nvoCrashLogPath, 256 * 1024, endedBadly);
        if (!nvoCrashLog.empty())
            files.push_back(json{ { "name", "nvo_crashlog.log" }, { "text", nvoCrashLog } });

        const std::string launcherLog = ReportTail("NVO_Launcher.log", 24 * 1024);
        if (!launcherLog.empty())
            files.push_back(json{ { "name", "NVO_Launcher.log" }, { "text", launcherLog } });

        if (files.empty()) return;

        json body;
        body["reason"] = endedBadly ? "crash" : (crashPath.empty() ? "logs" : "crash log present");
        body["note"] = endedBadly
            ? "Collected by the launcher. nvo_crashlog.log says the last session did not exit through the game's menu."
            : "Collected by the launcher before this session started.";
        body["name"] = auth.accountId;
        body["files"] = files;

        std::string response;
        if (httpPostJson(gameUrl + "/report", body.dump(), response, 30,
            "X-Session-ID: " + auth.sessionId)) {
            AppLog("Sent the last session's logs to the server (" + std::to_string(files.size())
                + " file(s)). The server keeps them for a week.");

            std::error_code ec;
            std::filesystem::create_directories(markPath.parent_path(), ec);
            std::ofstream out(markPath, std::ios::trunc);
            if (out) out << mark;
        }
        else {
            const std::string why = LastErrorText();
            AppLog("Could not send the last session's logs" + (why.empty() ? std::string() : " (" + why + ")")
                + ". Carrying on regardless.");
        }
    }
    catch (...) {
        AppLog("Problem reports: skipped, something could not be read.", true);
    }
}

static bool LoadOrderIsOurs(const std::filesystem::path& pluginsTxt, const std::filesystem::path& fnvRoot)
{
    const std::filesystem::path dataFolder = fnvRoot / "Data";
    std::vector<std::string> expected;
    std::error_code ec;
    for (const auto& name : vanillaMasters())
        if (std::filesystem::exists(dataFolder / name, ec)) expected.push_back(name);
    for (const auto& name : nvoPluginsThatCanLoad(dataFolder, nullptr)) expected.push_back(name);

    std::ifstream in(pluginsTxt);
    if (!in) return false;
    std::vector<std::string> got;
    std::string line;
    while (std::getline(in, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) line.pop_back();
        if (!line.empty() && line[0] != '#') got.push_back(line);
    }
    if (got.size() != expected.size()) return false;
    for (size_t i = 0; i < got.size(); ++i)
        if (_stricmp(got[i].c_str(), expected[i].c_str()) != 0) return false;
    return true;
}

static void ClearReadOnly(const std::filesystem::path& file)
{
    const DWORD attrs = GetFileAttributesW(file.wstring().c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_READONLY))
        SetFileAttributesW(file.wstring().c_str(), attrs & ~FILE_ATTRIBUTE_READONLY);
}

static void TexturesOutOfGameMemory(const std::filesystem::path& extracted)
{
    const std::filesystem::path ini = extracted / "Data" / "NVSE" / "Plugins" / "NVTF.ini";
    std::ifstream in(ini, std::ios::binary);
    if (!in) { AppLog("NVTF: no NVTF.ini among this session's files, so its texture setting is whatever your game has."); return; }
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    in.close();
    const std::wstring prefs = (MyGamesFolder() / "FalloutPrefs.ini").wstring();
    if (GetPrivateProfileIntW(L"Display", L"bFull Screen", 1, prefs.c_str()) != 0) {
        AppLog("NVTF: the game runs in exclusive fullscreen, so NVTF keeps its own copy of every texture. Big mods can "
            "run out of memory that way: windowed or borderless lets the launcher turn that off.");
        return;
    }
    const size_t at = text.find("bUseDefaultPoolForTextures");
    const size_t eq = at == std::string::npos ? std::string::npos : text.find('=', at);
    const size_t end = at == std::string::npos ? std::string::npos : text.find_first_of(";\r\n", at);
    const size_t value = (eq == std::string::npos || (end != std::string::npos && eq > end)) ? std::string::npos : text.find_first_not_of(" \t", eq + 1);
    if (value == std::string::npos) { AppLog("NVTF: NVTF.ini has no bUseDefaultPoolForTextures line the launcher can read, so it is left as it is."); return; }
    if (text[value] != '0') { AppLog("NVTF: textures are already kept out of the game's own memory.", true); return; }
    text[value] = '1';
    std::error_code ec;
    std::filesystem::remove(ini, ec);
    std::ofstream out(ini, std::ios::binary | std::ios::trunc);
    if (out << text) AppLog("NVTF: the game runs in a window, so textures are kept out of the game's own memory this session.");
    else AppLog("NVTF: NVTF.ini could not be written, so textures stay in the game's own memory this session.");
}

static std::filesystem::path FalloutIniPath() { return MyGamesFolder() / "Fallout.ini"; }

static std::string SavePathNow()
{
    wchar_t buf[MAX_PATH] = L"";
    GetPrivateProfileStringW(L"General", L"SLocalSavePath", L"", buf, MAX_PATH, FalloutIniPath().wstring().c_str());
    std::string out;
    for (const wchar_t* p = buf; *p; ++p) out += (char)(*p < 128 ? *p : '?');
    return out;
}

static bool SavePathIsCoop(const std::string& value) { return _stricmp(value.c_str(), kCoopSavesSub) == 0; }

static bool WriteSavePath(const std::string& value)
{
    ClearReadOnly(FalloutIniPath());
    return WritePrivateProfileStringW(L"General", L"SLocalSavePath", std::wstring(value.begin(), value.end()).c_str(),
        FalloutIniPath().wstring().c_str()) != 0;
}

static bool UseCoopSaveFolder(const std::filesystem::path& fnvRoot)
{
    const std::string now = SavePathNow();
    if (!SavePathIsCoop(now)) SetFolderState(fnvRoot, L"Coop", L"SavePathBefore", now.empty() ? std::string("Saves\\") : now);
    std::error_code ec;
    std::filesystem::create_directories(MyGamesFolder() / "NVO Coop Saves", ec);
    return WriteSavePath(kCoopSavesSub) && SavePathIsCoop(SavePathNow());
}

static void PutSaveFolderBack(const std::filesystem::path& fnvRoot)
{
    if (!SavePathIsCoop(SavePathNow())) return;
    std::string before = FolderState(fnvRoot, L"Coop", L"SavePathBefore");
    if (before.empty() || SavePathIsCoop(before)) before = "Saves\\";
    if (WriteSavePath(before)) AppLog("Your saves point at " + before + " again (they were on the co-op folder).");
}

static bool AgreesToPack(const GameServerInfo& server, const std::string& url)
{
    const long long size = httpFileSize(url);
    CoopQuestion q;
    q.id = "nexus_pack";
    q.title = "NV:O needs to download its files";
    q.body = "This is NV:O's plugin (NVOPh2.dll) and the other mods NV:O is played with, including DLLs that run inside the game. "
             "They go into your game folder while you play and come back out when the session ends. Nothing is downloaded "
             "unless you press OK.";
    q.lines = { "NVO_1.zip, " + (size >= 0 ? Megabytes((std::uint64_t)size) : std::string("size not given by the server")),
                "from " + server.downloadsUrl };
    q.buttons = { "OK", "Cancel" };
    if (CoopAsk(q) == 0) return true;
    AppLog("Download called off: NV:O's files were not agreed to, so the game was not started.");
    return false;
}

struct PackSession {
    std::filesystem::path root;
    bool installed = false;
    void finish() {
        if (!installed) return;
        installed = false;
        CleanupMultiplayerFiles(root);
    }
    ~PackSession() { finish(); }
};

void LaunchGameThread() {
    struct Busy { Busy() { g_LaunchBusy = true; } ~Busy() { g_LaunchBusy = false; } } busy;
    try {
        const int serverIndex = (g_IsTester && g_SelectedServer == 1) ? 1 : 0;
        const GameServerInfo& server = kGameServers[serverIndex];
        g_LaunchServer = serverIndex;
        g_LaunchStep = 0;
        AppLog(std::string("Launching on ") + server.name + ".");

        std::filesystem::path fnvRoot = std::filesystem::path(FindGameDirectoryW());

        if (GameIsRunning()) {
            AppLog("Fallout: New Vegas is already running. Close it, then press Join.");
            g_State = LauncherState::Dashboard; return;
        }
        PutSaveFolderBack(fnvRoot);

        const XnvseCheck xnvse = CheckXnvse(fnvRoot);
        if (!xnvse.ok()) {
            AppLog(xnvse.tooOld ? "Cannot launch: the NVSE in your game folder is the original one, " + xnvse.version + ". NV:O needs xNVSE."
                                : std::string("Cannot launch: xNVSE is not installed in your game folder. See Setup."));
            g_State = LauncherState::Dashboard; return;
        }

        RefreshAllowedList(server);

        g_CurrentActionText = "Verifying server handshake before launch...";
        g_Progress = 0.05f;
        if (!NotifyMultiplayerServer(g_AuthSession, server.gameUrl)) {
            AppLog("CRITICAL ERROR: Multiplayer server connection lost.");
            ClearSession();
            g_AuthErrorMessage = "Disconnected from server. Please log in again.";
            g_State = LauncherState::Login;
            return;
        }

        g_CurrentActionText = "Locating mapped game directory binary tree...";
        g_Progress = 0.1f;

        g_LaunchStep = 1;
        if (SettingValue("reports") != 0 && SettingValue("offline_mode") == 0) SendProblemReport(fnvRoot, g_AuthSession, server.gameUrl);

        g_LaunchStep = 2;
        g_CurrentActionText = "Checking multiplayer content integrity...";
        g_Progress = 0.2f;

        std::string remoteHash;
        bool needsDownload = true;
        std::filesystem::path zipPath = fnvRoot / "NVO" / server.zipName;

        auto now = std::chrono::system_clock::now().time_since_epoch();
        long long timestamp = std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
        std::string hashUrl = server.downloadsUrl + "/nvo_1_hash.txt?t=" + std::to_string(timestamp);

        if (httpGet(hashUrl, remoteHash)) {
            remoteHash.erase(remoteHash.find_last_not_of(" \n\r\t") + 1);
            remoteHash.erase(0, remoteHash.find_first_not_of(" \n\r\t"));

            if (std::filesystem::exists(zipPath)) {
                g_CurrentActionText = "Scanning local cache for tampering...";
                std::string localHash = CalculateFileSHA256(zipPath.wstring());

                if (_stricmp(localHash.c_str(), remoteHash.c_str()) == 0) {
                    needsDownload = false;
                    AppLog("Integrity verified. Content pack is secure and up-to-date.");
                }
                else {
                    AppLog("WARNING: Integrity check failed! File modified or outdated. Forcing clean wipe...");
                    std::error_code ec;
                    std::filesystem::remove(zipPath, ec);
                }
            }
        }
        else {
            AppLog("Warning: Could not fetch security hash from server. Proceeding with risk accepted.");
            if (std::filesystem::exists(zipPath)) needsDownload = false;
        }

        if (needsDownload) {
            g_LaunchStep = 3;
            g_CurrentActionText = "Downstreaming pure multiplayer content pack (" + std::string(server.zipName) + ")...";
            g_Progress = 0.25f;
            std::string zipUrl = server.downloadsUrl + "/NVO_1.zip?t=" + std::to_string(timestamp);
            if (SettingValue("manual_mode") != 0 && !AgreesToPack(server, zipUrl)) { g_State = LauncherState::Dashboard; return; }
            downloadFile(zipUrl, zipPath, 0);

            if (!remoteHash.empty()) {
                g_CurrentActionText = "Verifying downloaded payload...";
                std::string verifyHash = CalculateFileSHA256(zipPath.wstring());

                if (_stricmp(verifyHash.c_str(), remoteHash.c_str()) != 0) {
                    AppLog("CRITICAL ERROR: Downloaded file failed integrity check. Network compromised?");
                    g_State = LauncherState::Dashboard; return;
                }
            }
        }

        std::error_code ec;

        if (PackIsInstalled(fnvRoot)) {
            const PackRemoveResult left = RemovePack(fnvRoot);
            AppLog("Took out what an earlier session left behind (" + std::to_string(left.removed) + " files).", true);
            if (left.failed) {
                AppLog("Cannot launch: " + std::to_string(left.failed) + " files from an earlier session could not be taken out ("
                    + left.firstFailure + "). Close anything that has the game folder open, then press Join.");
                g_State = LauncherState::Dashboard; return;
            }
        }

        g_LaunchStep = 4;
        g_CurrentActionText = "Expanding compressed architecture payloads...";
        g_Progress = 0.65f;
        std::filesystem::path tempExtract = fnvRoot / "NVO" / "temp_extract";
        RemoveFolderFully(tempExtract);
        std::filesystem::create_directories(tempExtract, ec);

        if (!runProcessAndWait(TarCommand(zipPath, tempExtract))) {
            AppLog("Runtime Crash: Assets decompression error occurred.");
            RemoveFolderFully(tempExtract);
            g_State = LauncherState::Dashboard; return;
        }

        g_LaunchStep = 5;
        g_CurrentActionText = "Synchronizing localized binary tree indexes...";
        g_Progress = 0.75f;
        PackSession pack;
        pack.root = fnvRoot;
        TexturesOutOfGameMemory(tempExtract);
        const PackInstallResult installed = InstallPack(tempExtract, fnvRoot);
        RemoveFolderFully(tempExtract);
        if (!installed.ok) {
            AppLog("Cannot launch: the content pack could not be installed (" + installed.error + "). Nothing of it was left in your game folder.");
            g_State = LauncherState::Dashboard; return;
        }
        pack.installed = true;
        AppLog("Installed " + std::to_string(installed.installed) + " files"
            + (installed.setAside ? ", setting " + std::to_string(installed.setAside) + " of yours aside until the session ends" : std::string())
            + ".", true);

        {
            const std::wstring stewieIni =
                (fnvRoot / "Data" / "NVSE" / "Plugins" / "nvse_stewie_tweaks.ini").wstring();
            if (std::filesystem::exists(stewieIni, ec)) {
                const DWORD attrs = GetFileAttributesW(stewieIni.c_str());
                if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_READONLY))
                    SetFileAttributesW(stewieIni.c_str(), attrs & ~FILE_ATTRIBUTE_READONLY);
                WritePrivateProfileStringW(L"Tweaks", L"bModifySkillPointsEarned", L"1", stewieIni.c_str());
                WritePrivateProfileStringW(L"Skill Points", L"iSkillPointBase", L"5", stewieIni.c_str());
                WritePrivateProfileStringW(L"Skill Points", L"fPointsPerInt", L"0.500000", stewieIni.c_str());

                WritePrivateProfileStringW(L"Hotkeys", L"iConsoleKey", L"0", stewieIni.c_str());
            }
            else {
                AppLog("nvse_stewie_tweaks.ini is missing after installing the pack, so the game will");
                AppLog("refuse to go online. Press Join again to reinstall the pack.");
            }
        }

        g_CurrentActionText = "Checking that the game has every file NVO needs...";
        std::filesystem::path nvoPlugin = fnvRoot / "Data" / "NVOPlr.esp";

        if (!std::filesystem::exists(nvoPlugin, ec)) {
            AppLog("Cannot launch: NVOPlr.esp is not in your Data folder, so the content pack");
            AppLog("did not install. Press Join again to download it a second time.");
            g_State = LauncherState::Dashboard; return;
        }

        std::vector<std::string> dropped;
        const std::vector<std::string> loading =
            nvoPluginsThatCanLoad(fnvRoot / "Data", &dropped);

        for (const auto& note : dropped)
            AppLog("Not loading " + note + ". That part of NVO will be missing this session.");

        std::vector<std::string> missingMasters;
        for (const auto& name : loading) {
            const std::filesystem::path plugin = fnvRoot / "Data" / name;
            if (!std::filesystem::exists(plugin, ec)) continue;

            for (const auto& master : missingMastersFor(plugin, fnvRoot / "Data")) {
                if (std::find(missingMasters.begin(), missingMasters.end(), master) == missingMasters.end())
                    missingMasters.push_back(master);
            }
        }

        if (!missingMasters.empty()) {
            std::string list;
            for (const auto& name : missingMasters) {
                if (!list.empty()) list += ", ";
                list += name;
            }

            AppLog("Cannot launch. These files are missing from your Data folder:");
            AppLog("    " + list);
            AppLog("New Vegas: Online needs Fallout: New Vegas Ultimate Edition, which is the");
            AppLog("base game plus all four add-ons and all four pre-order packs. Without every");
            AppLog("one of them Fallout closes the moment it starts, with no error and no crash");
            AppLog("log, which is what you have been seeing.");
            AppLog("Install the missing content, verify the game files in Steam, then press Join.");
            AppLog("Nothing was changed here; your own load order has been left alone.");
            g_State = LauncherState::Dashboard; return;
        }

        g_LaunchStep = 6;
        g_CurrentActionText = "Configuring AppData load order...";
        g_Progress = 0.85f;

        std::optional<RestoreGuard> loadOrderGuard;
        loadOrderGuard.emplace();
        char localAppData[MAX_PATH];
        if (SUCCEEDED(SHGetFolderPathA(NULL, CSIDL_LOCAL_APPDATA, NULL, 0, localAppData))) {
            std::filesystem::path falloutNvAppData = std::filesystem::path(localAppData) / "FalloutNV";
            std::filesystem::create_directories(falloutNvAppData, ec);

            std::filesystem::path pluginsTxt = falloutNvAppData / "plugins.txt";
            std::filesystem::path loadOrderTxt = falloutNvAppData / "loadorder.txt";

            loadOrderGuard->pluginsPath = pluginsTxt;
            loadOrderGuard->pluginsBackup = falloutNvAppData / "plugins.txt.backup";
            loadOrderGuard->loadOrderPath = loadOrderTxt;
            loadOrderGuard->loadOrderBackup = falloutNvAppData / "loadorder.txt.backup";

            backupFile(pluginsTxt, loadOrderGuard->pluginsBackup);
            backupFile(loadOrderTxt, loadOrderGuard->loadOrderBackup);
            loadOrderGuard->armed = true;

            ClearReadOnly(pluginsTxt);
            ClearReadOnly(loadOrderTxt);
            writeVanillaPlugins(pluginsTxt, fnvRoot);
            writeVanillaLoadOrder(loadOrderTxt, fnvRoot);

            if (!LoadOrderIsOurs(pluginsTxt, fnvRoot)) {
                AppLog("Cannot launch: your load order (" + pluginsTxt.string() + ") could not be written,");
                AppLog("so the game would load your own plugins instead of NV:O's. Close any mod manager");
                AppLog("that is open, then press Join. Your own load order has been put back.");
                g_State = LauncherState::Dashboard; return;
            }
        }
        else {
            AppLog("Cannot launch: Windows did not say where your AppData folder is, so the load order cannot be set.");
            g_State = LauncherState::Dashboard; return;
        }

        g_CurrentActionText = "Applying Optional Plugin settings...";
        OptionalPluginGuard pluginGuard;
        std::filesystem::path nvsePlugins = fnvRoot / "Data" / "NVSE" / "Plugins";

        const bool nvrGenuine = NVRFileIsGenuine(nvsePlugins / "NewVegasReloaded.dll");
        g_NVRAllowedThisLaunch = SettingValue("nvr") != 0 && nvrGenuine;
        if (SettingValue("nvr") != 0 && !nvrGenuine && std::filesystem::exists(nvsePlugins / "NewVegasReloaded.dll", ec))
            AppLog("New Vegas Reloaded is ticked, but the NewVegasReloaded.dll in your game is not the one NV:O knows, so it stays off this session.");
        const bool nvgxGenuine = NVGXFilesAreGenuine(nvsePlugins);
        g_NVGXAllowedThisLaunch = SettingValue("nvgx") != 0 && nvgxGenuine;
        if (SettingValue("nvgx") != 0 && !nvgxGenuine && std::filesystem::exists(nvsePlugins / "NVGX.dll", ec)) {
            AppLog("New Vegas Graphics Extender is ticked, but its files in your game are not the 3.4.1 build NV:O knows, so it stays off this session.");
        }
        if (g_NVGXAllowedThisLaunch) {
            AppLog("New Vegas Graphics Extender is on this session.");
        }
        pluginGuard.apply(nvsePlugins, { "NewVegasReloaded.dll" }, g_NVRAllowedThisLaunch || g_NVGXAllowedThisLaunch);
        pluginGuard.apply(nvsePlugins, { "NVGX.dll" }, g_NVGXAllowedThisLaunch);
        ApplyLODFlickerFix(pluginGuard, fnvRoot, fnvRoot / "Data");

        g_CurrentActionText = "Setting aside unrecognised plugins...";
        DLLGuard dllGuard(fnvRoot);
        dllGuard.hideLoose = true;
        dllGuard.keepLoose = PackInstalledPaths(fnvRoot);
        dllGuard.hideNonVanilla();
        if (!dllGuard.hidden.empty()) {
            std::string moved;
            for (const auto& name : dllGuard.hidden) {
                if (!moved.empty()) moved += ", ";
                moved += name;
            }
            AppLog("Set aside for this session: " + moved);
        }
        if (dllGuard.looseHidden)
            AppLog("Loose scripts, menus and settings that are not NV:O's (" + std::to_string(dllGuard.looseHidden)
                + " files) are set aside for this session.");

        g_LaunchStep = 7;
        g_CurrentActionText = "Bootstrapping Script Extender process thread...";
        g_Progress = 0.95f;

        const bool appIdWasThere = std::filesystem::exists(fnvRoot / "steam_appid.txt");
        if (!appIdWasThere) {
            std::ofstream appidFile(fnvRoot / "steam_appid.txt", std::ios::trunc);
            if (appidFile.is_open()) {
                appidFile << "22380";
                appidFile.flush();
                appidFile.close();
            }
        }
        SetEnvironmentVariableA("SteamAppId", "22380");
        _putenv_s("SteamAppId", "22380");

        {
            std::error_code rec;
            std::filesystem::create_directories(fnvRoot / "NVO", rec);
            std::ofstream reportOut(fnvRoot / "NVO" / "report.ini", std::ios::trunc);
            if (reportOut) {
                reportOut << "; Written by the launcher from the Send Problem Reports checkbox.\n";
                reportOut << "; On: a session that ends badly sends this game's log and the newest\n";
                reportOut << "; crash log to the server, which deletes them after a day.\n";
                reportOut << "; Off: nothing ever leaves this machine.\n";
                int send = 0;
                if (SettingValue("reports") != 0 && SettingValue("offline_mode") == 0) {
                    send = 1;
                }
                reportOut << "send=" << send << "\n";
            }
        }

        std::string posBase = server.gameUrl;
        {
            const std::string viaCloudflare = "https://nvo.newvegasonline.com";
            if (server.gameUrl.compare(0, viaCloudflare.size(), viaCloudflare) == 0) {
                const std::string direct = "https://game.newvegasonline.com" + server.gameUrl.substr(viaCloudflare.size());
                std::string answer;
                if (httpGet(direct + "/ping", answer) && answer.find("players") != std::string::npos) {
                    posBase = direct;
                    AppLog("Game updates go straight to NV:O's server.");
                }
                else AppLog("NV:O's direct address did not answer, so game updates go through Cloudflare.");
            }
        }
        {
            json serverJson = {
                { "name", server.name },
                { "pos", posBase + "/pos" },
                { "voiceHost", "voice.newvegasonline.com" },
                { "voicePort", server.voicePort },
            };
            std::filesystem::path serverFile = fnvRoot / "NVO" / "server.json";
            std::ofstream serverOut(serverFile, std::ios::trunc);
            if (serverOut.is_open()) {
                serverOut << serverJson.dump(2);
            }
            else {
                std::filesystem::remove(serverFile, ec);
                AppLog("Warning: could not write NVO\\server.json; the game will use the public server.");
            }
        }

        std::filesystem::path targetExe = fnvRoot / "nvse_loader.exe";
        std::string exeStr = targetExe.string();
        std::string dirStr = fnvRoot.string();

        AppLog("Executing nvse_loader.exe directly...");

        SHELLEXECUTEINFOA sei = { sizeof(sei) };
        sei.fMask = SEE_MASK_NOCLOSEPROCESS;
        sei.lpVerb = "open";
        sei.lpFile = exeStr.c_str();
        sei.lpDirectory = dirStr.c_str();
        sei.nShow = SW_SHOW;

        if (!ShellExecuteExA(&sei)) {
            AppLog("Runtime Crash: Shell command failed to execute nvse_loader.");
            if (!appIdWasThere) {
                std::filesystem::remove(fnvRoot / "steam_appid.txt", ec);
            }
            g_State = LauncherState::Dashboard; return;
        }

        g_CurrentActionText = "Awaiting client execution window handle...";
        g_Progress = 1.0f;

        int missingTicks = 0;
        bool gameFound = false;

        while (true) {
            DWORD currentPid = findProcessIdByName(L"FalloutNV.exe");

            if (currentPid != 0) {
                if (!gameFound) {
                    AppLog("Multiplayer core engine fully connected. Protecting structure directory...");
                    g_State = LauncherState::GameRunning;
                    gameFound = true;
                }
                g_gamePid.store(currentPid);
                missingTicks = 0;
            }
            else {
                missingTicks++;
                if (gameFound) {
                    if (missingTicks > 10) break;
                }
                else {
                    DWORD waitResult = WaitForSingleObject(sei.hProcess, 0);
                    if (waitResult == WAIT_OBJECT_0) {
                        if (missingTicks > 4) {
                            AppLog("Launch Aborted: Game process failed to spawn.");
                            break;
                        }
                    }
                    else if (missingTicks > 30) {
                        AppLog("Runtime Crash: Game took too long to start.");
                        break;
                    }
                }
            }
            std::this_thread::sleep_for(std::chrono::seconds(1));
        }

        if (sei.hProcess) CloseHandle(sei.hProcess);
        g_gamePid.store(0);

        AppLog("Process frame link closed. Restoring vanilla configuration...");

        if (!appIdWasThere) {
            std::filesystem::remove(fnvRoot / "steam_appid.txt", ec);
        }
        dllGuard.restore();
        pluginGuard.restore();
        loadOrderGuard.reset();
        pack.finish();

        g_State = LauncherState::Dashboard;
        AppLog("System stand-by ready.");
    }
    catch (...) {
        AppLog("Critical Loop Exception: Game lifecycle tracker dropped.");
        g_State = LauncherState::Dashboard;
    }
}

static std::string JsonText(const json& j, const char* key)
{
    if (!j.is_object()) return std::string();
    auto it = j.find(key);
    return (it != j.end() && it->is_string()) ? it->get<std::string>() : std::string();
}

static int JsonInt(const json& j, const char* key, int fallback)
{
    if (!j.is_object()) return fallback;
    auto it = j.find(key);
    return (it != j.end() && it->is_number_integer()) ? it->get<int>() : fallback;
}

static std::filesystem::path Utf8Path(const std::string& s)
{
    return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
}

static std::string LowerText(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), ::tolower);
    return s;
}

static bool CachedCopyIsGood(const std::filesystem::path& file, const CoopFile& f, json& index)
{
    std::error_code ec;
    if (!std::filesystem::exists(file, ec) || std::filesystem::file_size(file, ec) != f.size) return false;
    const long long stamp = (long long)std::filesystem::last_write_time(file, ec).time_since_epoch().count();
    if (ec) return false;
    const json& known = index.contains(f.path) ? index[f.path] : json();
    if (known.is_object() && known.value("time", 0LL) == stamp && known.value("size", 0ULL) == f.size
        && JsonText(known, "sha256") == f.sha256) return true;
    if (CoopFileSha256(file) != f.sha256) return false;
    index[f.path] = { {"size", f.size}, {"time", stamp}, {"sha256", f.sha256} };
    return true;
}

static void CoopLaunchThread(std::string serverId, std::string password, int packServer)
{
    struct Busy {
        Busy() { g_LaunchBusy = true; g_CoopLaunching = true; }
        ~Busy() { g_CoopLaunching = false; g_LaunchBusy = false; }
    } busy;
    auto fail = [](const std::string& why) {
        AppLog("Cannot join: " + why);
        CoopQuestion q;
        q.id = "coop_failed";
        q.title = "Could not join";
        q.body = why;
        if (!q.body.empty()) q.body[0] = (char)std::toupper((unsigned char)q.body[0]);
        q.buttons = { "OK" };
        CoopAsk(q);
        g_State = LauncherState::Dashboard;
    };
    try {
        CoopServerEntry server;
        {
            std::lock_guard<std::mutex> lock(g_CoopLock);
            auto it = std::find_if(g_CoopServers.begin(), g_CoopServers.end(), [&](const CoopServerEntry& e) { return e.id == serverId; });
            if (it == g_CoopServers.end()) { g_State = LauncherState::Dashboard; AppLog("Cannot join: that co-op server is not on the list any more."); return; }
            server = *it;
            g_CoopPlayingOn = server.name;
        }
        if (server.id.empty() || server.id.size() > 40 || server.id.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-") != std::string::npos) {
            fail("NV:O's list named that server oddly.");
            return;
        }
        g_LaunchStep = 0;
        g_Progress = 0.02f;
        AppLog("Joining the co-op server " + server.name + ".");

        const std::filesystem::path fnvRoot = std::filesystem::path(FindGameDirectoryW());
        if (GameIsRunning()) { fail("Fallout: New Vegas is already running. Close it, then press Join."); return; }
        const XnvseCheck xnvse = CheckXnvse(fnvRoot);
        if (!xnvse.ok()) { fail("xNVSE is not installed in your game folder. See Setup."); return; }
        std::error_code ec;
        if (!std::filesystem::exists(FalloutIniPath(), ec)) { fail("the game has no Fallout.ini yet. Start it once from Steam, then press Join."); return; }

        std::string session, player;
        json features = json::object();
        std::string address = server.address;
        int port = server.port, voicePort = server.voicePort;
        bool nvoAllowed = server.nvoContent;
        int asked = 0;
        std::unique_ptr<P2PJoin> p2p;
        std::string p2pWhy;
        auto p2pRetryAt = std::chrono::steady_clock::now();
        auto hostUrlNow = [&]() {
            return p2p ? "http://127.0.0.1:" + std::to_string(p2p->LocalPort()) : "http://" + address + ":" + std::to_string(port);
        };
        const std::string kJoinCalledOff(1, '\x01');
        auto joinHost = [&](bool again) -> std::string {
            session.clear();
            for (int attempt = 0; attempt < 6 && session.empty(); ++attempt) {
                if (!again) g_LaunchStep = 0;
                g_CurrentActionText = again ? "Joining " + server.name + " again..." : "Asking NV:O for a ticket to " + server.name + "...";
                const CoopReply t = CoopRequest("POST", BASE_URL + "/api/coop/ticket",
                    json{ {"session", g_AuthSession.sessionId}, {"account", g_AuthSession.accountId}, {"server_id", server.id} }.dump(), {}, 10);
                if (!t.reached || t.status != 200) return CoopMessageOf(t.body, "NV:O's co-op list could not be reached.");
                const json tj = json::parse(t.body, nullptr, false);
                const std::string ticket = JsonText(tj, "ticket");
                if (ticket.empty()) return "NV:O gave no ticket.";
                const bool admin = tj.is_object() && tj.contains("admin") && tj["admin"].is_boolean() && tj["admin"].get<bool>();
                if (admin && attempt == 0 && !again && server.password) AppLog("Joining as an NV:O admin: no password needed.");
                if (!admin && server.password && password.empty()) {
                    CoopQuestion q;
                    q.id = "coop_password_" + std::to_string(asked);
                    q.title = server.name + " has a password";
                    q.body = asked == 0 ? "The host gives its players a password. Type it to join."
                                        : "That was not the password. Try again.";
                    q.buttons = { "Join", "Cancel" };
                    q.input = true;
                    q.secret = true;
                    q.hint = "Password";
                    ++asked;
                    const auto askedAt = std::chrono::steady_clock::now();
                    std::string typed;
                    if (CoopAsk(q, &typed) != 0) { AppLog("Join called off."); return kJoinCalledOff; }
                    password = typed;
                    if (std::chrono::steady_clock::now() - askedAt > std::chrono::seconds(90)) continue;
                }
                if (tj.is_object() && tj.contains("server") && tj["server"].is_object()) {
                    const json& sj = tj["server"];
                    if (!JsonText(sj, "address").empty()) address = JsonText(sj, "address");
                    port = JsonInt(sj, "port", port);
                    voicePort = JsonInt(sj, "voice_port", voicePort);
                    if (sj.contains("nvo_content") && sj["nvo_content"].is_boolean()) nvoAllowed = sj["nvo_content"].get<bool>();
                }

                if (!again) { g_LaunchStep = 1; g_Progress = 0.06f; }
                const json pj = (tj.is_object() && tj.contains("p2p") && tj["p2p"].is_object()) ? tj["p2p"] : json();
                if (!p2p && pj.is_object()) {
                    const json meet = (pj.contains("meet") && pj["meet"].is_object()) ? pj["meet"] : json::object();
                    P2PJoinConfig config;
                    config.meetHost = JsonText(meet, "host");
                    config.meetPort = JsonInt(meet, "port", 0);
                    g_CurrentActionText = "Connecting straight to " + server.name + "...";
                    auto link = std::make_unique<P2PJoin>(config, [](const std::string& line) { AppLog(line); });
                    if (link->Connect(JsonText(pj, "token"), p2pWhy)) p2p = std::move(link);
                    else AppLog("Could not connect straight to the host's PC: " + p2pWhy + ". Trying its address instead.");
                }
                else if (p2p && !p2p->Alive() && pj.is_object()) {
                    std::string why;
                    if (p2p->Connect(JsonText(pj, "token"), why)) AppLog("Connected straight to the host's PC again.");
                    else AppLog("Could not connect straight to the host's PC again: " + why + ".");
                }
                else if (!p2p && attempt == 0 && !again && tj.is_object() && !JsonText(tj, "p2p_off").empty()) AppLog(JsonText(tj, "p2p_off"));
                g_CurrentActionText = "Joining " + server.name + (again ? " again..." : "...");
                const std::string url = hostUrlNow();
                const CoopReply j = CoopRequest("POST", url + "/join",
                    json{ {"ticket", ticket}, {"password", password}, {"protocol", kCoopProtocol} }.dump(), {}, 15);
                if (!j.reached) {
                    if (p2p) return "the host's server did not answer through the direct connection.";
                    if (!p2pWhy.empty())
                        return "there was no way through to the host's PC: a direct connection failed (" + p2pWhy
                             + "), and its address did not answer on port " + std::to_string(port) + ".";
                    return "the host's server did not answer. Its router may not be passing port " + std::to_string(port) + " on to it.";
                }
                if (j.status == 403 && CoopReasonOf(j.body) == "password") { password.clear(); server.password = true; continue; }
                if (j.status != 200) return CoopMessageOf(j.body, "the host's server said no (" + std::to_string(j.status) + ").");
                const json jj = json::parse(j.body, nullptr, false);
                session = JsonText(jj, "session");
                player = JsonText(jj, "player");
                if (jj.is_object() && jj.contains("features") && jj["features"].is_object()) features = jj["features"];
                if (session.empty()) return "the host's server gave no session.";
            }
            return session.empty() ? "the password was wrong too many times." : "";
        };
        {
            const std::string w = joinHost(false);
            if (w == kJoinCalledOff) { g_State = LauncherState::Dashboard; return; }
            if (!w.empty()) { fail(w); return; }
        }
        std::string hostUrl = hostUrlNow();

        g_LaunchStep = 2;
        g_Progress = 0.1f;
        g_CurrentActionText = "Reading the host's mods...";
        const CoopReply m = CoopRequest("GET", hostUrl + "/coop/manifest", "", { "X-Coop-Session: " + session }, 20);
        CoopManifest manifest;
        std::string why;
        if (!m.reached || m.status != 200) { fail(CoopMessageOf(m.body, "the host's list of mods could not be read.")); return; }
        if (!ParseCoopManifest(m.body, manifest, why)) { fail(why); return; }
        AppLog("The host sends " + std::to_string(manifest.files.size()) + " file(s), " + CoopSize(manifest.bytes) + ", with "
            + std::to_string(manifest.loadOrder.size()) + " plugin(s)" + (manifest.nvoContent ? ", and NV:O's content on." : "."));
        if (manifest.nvoContent && !nvoAllowed) {
            manifest.nvoContent = false;
            AppLog("The host's server asks for NV:O's content, but NV:O only gives it to Lucky 38 Penthouse hosts, so it stays out.");
        }

        const std::vector<std::string> dlls = CoopManifestDlls(manifest);
        if (!dlls.empty()) {
            const std::string key = CoopConsentKey(server.id, manifest);
            const std::filesystem::path consentFile = fnvRoot / "NVO" / "coop_consent.txt";
            bool agreed = false;
            {
                std::ifstream in(consentFile);
                std::string line;
                while (std::getline(in, line)) if (line == key) agreed = true;
            }
            if (!agreed) {
                CoopQuestion q;
                q.id = "coop_dlls_" + key;
                q.title = "This server's mods include programs";
                q.body = "These run inside the game and can do anything the game can. Install them only if you trust "
                    + (server.host.empty() ? std::string("the host") : server.host) + ". They come back out when the session ends.";
                q.lines = dlls;
                q.buttons = { "Install them and join", "Cancel" };
                if (CoopAsk(q) != 0) { AppLog("Join called off: the host's programs were not agreed to."); g_State = LauncherState::Dashboard; return; }
                std::filesystem::create_directories(consentFile.parent_path(), ec);
                std::ofstream out(consentFile, std::ios::app);
                out << key << "\n";
            }
        }

        g_LaunchStep = 3;
        struct Awake {
            Awake() { SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED); }
            ~Awake() { SetThreadExecutionState(ES_CONTINUOUS); }
        };
        std::optional<Awake> awake(std::in_place);
        const std::filesystem::path cache = fnvRoot / "NVO" / "CoopCache" / server.id;
        json index = json::object();
        {
            std::ifstream in(cache / "index.json");
            if (in) { index = json::parse(in, nullptr, false); if (!index.is_object()) index = json::object(); }
        }
        auto saveIndex = [&]() {
            std::filesystem::create_directories(cache, ec);
            std::ofstream out(cache / "index.json", std::ios::trunc);
            if (out) out << index.dump();
        };

        std::set<std::string> inPlace;
        {
            const std::filesystem::path gameIndexFile = fnvRoot / "NVO" / "coop_game_files.json";
            json gameIndex = json::object();
            {
                std::ifstream in(gameIndexFile);
                if (in) { gameIndex = json::parse(in, nullptr, false); if (!gameIndex.is_object()) gameIndex = json::object(); }
            }
            const std::vector<std::string> recorded = PackInstalledPaths(fnvRoot);
            const std::set<std::string> installedBefore(recorded.begin(), recorded.end());
            g_CurrentActionText = "Looking for the host's mods in your game folder...";
            std::vector<std::pair<const CoopFile*, long long>> toHash;
            for (const auto& f : manifest.files) {
                if (installedBefore.count(LowerText(f.path))) continue;
                const std::filesystem::path p = fnvRoot / Utf8Path(f.path);
                std::error_code e;
                if (std::filesystem::file_size(p, e) != f.size || e) continue;
                const long long stamp = (long long)std::filesystem::last_write_time(p, e).time_since_epoch().count();
                if (e) continue;
                const json& known = gameIndex.contains(f.path) ? gameIndex[f.path] : json();
                if (known.is_object() && known.value("time", 0LL) == stamp && known.value("size", 0ULL) == f.size && JsonText(known, "sha256") == f.sha256)
                    inPlace.insert(f.path);
                else
                    toHash.push_back({ &f, stamp });
            }
            std::vector<std::string> sums(toHash.size());
            std::atomic<size_t> next{ 0 }, hashed{ 0 };
            std::vector<std::thread> workers;
            for (int w = 0; w < 8; ++w)
                workers.emplace_back([&]() {
                    for (size_t i; (i = next++) < toHash.size(); ++hashed)
                        sums[i] = CoopFileSha256(fnvRoot / Utf8Path(toHash[i].first->path));
                });
            while (hashed < toHash.size()) {
                g_CurrentActionText = "Checking your copies of the host's mods (" + std::to_string(hashed.load()) + " of " + std::to_string(toHash.size()) + ")...";
                std::this_thread::sleep_for(std::chrono::milliseconds(200));
            }
            for (auto& w : workers) w.join();
            for (size_t i = 0; i < toHash.size(); ++i) {
                const CoopFile& f = *toHash[i].first;
                if (sums[i] != f.sha256) continue;
                gameIndex[f.path] = { {"size", f.size}, {"time", toHash[i].second}, {"sha256", f.sha256} };
                inPlace.insert(f.path);
            }
            std::uint64_t inPlaceBytes = 0;
            for (const auto& f : manifest.files) if (inPlace.count(f.path)) inPlaceBytes += f.size;
            std::filesystem::create_directories(gameIndexFile.parent_path(), ec);
            std::ofstream out(gameIndexFile, std::ios::trunc);
            if (out) out << gameIndex.dump();
            if (!inPlace.empty())
                AppLog(Count(inPlace.size(), "of the host's files is", "of the host's files are") + " (" + CoopSize(inPlaceBytes)
                    + ") already in your game folder, so they are used where they are.");
        }

        g_CurrentActionText = "Looking at what is already downloaded...";
        std::vector<CoopFile> missing;
        std::uint64_t missingBytes = 0;
        for (const auto& f : manifest.files)
            if (!inPlace.count(f.path) && !CachedCopyIsGood(cache / Utf8Path(f.path), f, index)) { missing.push_back(f); missingBytes += f.size; }
        if (missingBytes >= (100ULL << 20)) {
            const std::filesystem::path ownList = fnvRoot / "NVO" / "coop_own_mods.txt";
            std::vector<std::filesystem::path> folders = { fnvRoot / "Data" };
            bool allFromHost = false;
            {
                std::ifstream in(ownList);
                std::string line;
                while (std::getline(in, line)) {
                    if (line.rfind("folder\t", 0) == 0) folders.push_back(Utf8Path(line.substr(7)));
                    else if (line == "all\t" + server.id) allFromHost = true;
                }
            }
            if (missingBytes >= (1ULL << 30) && !allFromHost) {
                CoopQuestion q;
                q.id = "coop_own_mods";
                q.title = server.name + " needs " + CoopSize(missingBytes) + " of mods";
                q.body = "They come from the host's PC, only while it is on, as fast as both connections allow. If you have some of "
                         "these mods, or download them from Nexus (unpacked, or installed with Mod Organizer or Vortex), pick their "
                         "folder: every file that is exactly the host's is taken from there, and only the rest is downloaded.";
                for (size_t k = 0; k < manifest.loadOrder.size() && k < 12; ++k) q.lines.push_back(manifest.loadOrder[k]);
                if (manifest.loadOrder.size() > 12) q.lines.push_back("and " + std::to_string(manifest.loadOrder.size() - 12) + " more");
                q.buttons = { "Pick a folder", "Download them all", "Cancel" };
                const int a = CoopAsk(q);
                if (a != 0 && a != 1) { AppLog("Join called off."); g_State = LauncherState::Dashboard; return; }
                std::filesystem::create_directories(ownList.parent_path(), ec);
                std::ofstream out(ownList, std::ios::app);
                if (a == 1) out << "all\t" << server.id << "\n";
                else if (const std::wstring picked = OpenFolderDialog(); !picked.empty()) {
                    const std::u8string u = std::filesystem::path(picked).u8string();
                    folders.push_back(std::filesystem::path(picked));
                    out << "folder\t" << std::string(reinterpret_cast<const char*>(u.data()), u.size()) << "\n";
                }
            }
            const std::vector<std::string> own = CoopAdoptOwnFiles(cache, missing, folders, fnvRoot / "NVO",
                [](const std::string& s) { g_CurrentActionText = s; });
            const std::set<std::string> ownSet(own.begin(), own.end());
            std::uint64_t ownBytes = 0;
            for (const auto& f : missing) {
                if (!ownSet.count(f.path)) continue;
                const long long t = (long long)std::filesystem::last_write_time(cache / Utf8Path(f.path), ec).time_since_epoch().count();
                index[f.path] = { {"size", f.size}, {"time", t}, {"sha256", f.sha256} };
                ownBytes += f.size;
            }
            if (!own.empty()) {
                saveIndex();
                AppLog("Took " + std::to_string(own.size()) + " of the host's files (" + CoopSize(ownBytes) + ") from your own copies, so they are not downloaded.");
            }
        }

        std::uint64_t done = 0;
        size_t fetched = 0;
        std::set<std::string> keep;
        const auto downloadStart = std::chrono::steady_clock::now();
        auto savedAt = downloadStart;
        bool waited = false;
        for (size_t i = 0; i < manifest.files.size(); ++i) {
            const CoopFile& f = manifest.files[i];
            const std::filesystem::path local = cache / Utf8Path(f.path);
            if (inPlace.count(f.path)) { done += f.size; continue; }
            keep.insert(LowerText(f.path));
            if (!CachedCopyIsGood(local, f, index)) {
                const std::uint64_t base = done;
                const std::string shortName = f.path.substr(5);
                std::uint64_t reached = 0;
                auto progress = [&](std::uint64_t got) {
                    reached = got;
                    g_Progress = 0.1f + 0.45f * (float)((double)(base + got) / (double)std::max<std::uint64_t>(1, manifest.bytes));
                };
                int stuck = 0, wrong = 0;
                for (;;) {
                    g_CurrentActionText = "Downloading " + shortName + " (" + std::to_string(i + 1) + " of " + std::to_string(manifest.files.size()) + ")...";
                    const std::uint64_t before = reached;
                    const CoopGot got = CoopDownloadFile(hostUrl + "/coop/file?path=" + UrlEncode(f.path), session, f, local, progress, why);
                    if (got == CoopGot::Done) break;
                    saveIndex();
                    if (got == CoopGot::LocalError) { fail(shortName + " could not be saved: " + why + "."); return; }
                    if (got == CoopGot::Corrupt && ++wrong >= 3) { fail(shortName + " came down wrong three times (" + why + "). Press Join again later."); return; }
                    AppLog(shortName + " stopped: " + why + ". What came down is kept.");
                    stuck = reached > before ? 0 : stuck + 1;
                    if (got == CoopGot::NoSession || stuck >= 3) {
                        std::string note = why;
                        bool showing = false, shownListed = false, stopped = false, changed = false;
                        auto nextTry = std::chrono::steady_clock::now();
                        for (;;) {
                            if (showing && CoopPollAnswer() >= 0) { CoopHideQuestion(); stopped = true; break; }
                            bool listed = false;
                            {
                                std::lock_guard<std::mutex> lock(g_CoopLock);
                                for (const auto& e : g_CoopServers) if (e.id == server.id) listed = true;
                            }
                            if (listed && std::chrono::steady_clock::now() >= nextTry) {
                                const std::string w = joinHost(true);
                                if (w == kJoinCalledOff) { if (showing) CoopHideQuestion(); stopped = true; break; }
                                if (w.empty()) {
                                    hostUrl = hostUrlNow();
                                    const CoopReply fresh = CoopRequest("GET", hostUrl + "/coop/manifest", "", { "X-Coop-Session: " + session }, 20);
                                    CoopManifest freshManifest;
                                    if (fresh.reached && fresh.status == 200 && ParseCoopManifest(fresh.body, freshManifest, note)) {
                                        if (showing) CoopHideQuestion();
                                        changed = !CoopSameFiles(freshManifest, manifest);
                                        break;
                                    }
                                    if (!fresh.reached || fresh.status != 200) note = CoopMessageOf(fresh.body, "its list of mods could not be read");
                                }
                                else note = w;
                                while (!note.empty() && note.back() == '.') note.pop_back();
                                AppLog("Could not join " + server.name + " again yet (" + note + "). Trying again in 2 minutes.");
                                nextTry = std::chrono::steady_clock::now() + std::chrono::minutes(2);
                                showing = false;
                            }
                            if (!showing || listed != shownListed) {
                                CoopQuestion q;
                                q.id = "coop_waiting";
                                q.title = (listed ? "Cannot reach " : "Waiting for ") + server.name;
                                q.body = CoopSize(done) + " of " + CoopSize(manifest.bytes) + " is downloaded and kept. "
                                    + (listed ? "The host's server did not answer (" + note + "), so it is tried again every 2 minutes."
                                              : std::string("The host's server is not up. The download goes on by itself when it is back."))
                                    + " Leave the launcher open: your PC is kept awake meanwhile.";
                                q.buttons = { "Stop" };
                                CoopShowQuestion(q);
                                showing = true;
                                shownListed = listed;
                                waited = true;
                            }
                            g_CurrentActionText = "Waiting for " + server.name + "...";
                            std::this_thread::sleep_for(std::chrono::seconds(1));
                        }
                        if (stopped) { AppLog("Download stopped. What came down is kept: press Join to go on from there."); g_State = LauncherState::Dashboard; return; }
                        if (changed) { fail("the host changed its mods while you were downloading. Press Join again: what came down is kept."); return; }
                        AppLog("Joined " + server.name + " again. The download goes on from where it stopped.");
                        stuck = 0;
                        continue;
                    }
                    std::this_thread::sleep_for(std::chrono::seconds(stuck == 0 ? 1 : 5 * stuck));
                }
                const long long t = (long long)std::filesystem::last_write_time(local, ec).time_since_epoch().count();
                index[f.path] = { {"size", f.size}, {"time", t}, {"sha256", f.sha256} };
                fetched++;
                if (std::chrono::steady_clock::now() - savedAt > std::chrono::seconds(30)) { saveIndex(); savedAt = std::chrono::steady_clock::now(); }
            }
            done += f.size;
            g_Progress = 0.1f + 0.45f * (float)((double)done / (double)std::max<std::uint64_t>(1, manifest.bytes));
        }
        {
            std::vector<std::filesystem::path> stale;
            for (auto it = std::filesystem::recursive_directory_iterator(cache, ec); !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
                if (!it->is_regular_file(ec)) continue;
                const std::u8string rel = std::filesystem::relative(it->path(), cache, ec).generic_u8string();
                const std::string relText(reinterpret_cast<const char*>(rel.data()), rel.size());
                if (relText == "index.json") continue;
                if (!keep.count(LowerText(relText))) { stale.push_back(it->path()); index.erase(relText); }
            }
            for (const auto& p : stale) std::filesystem::remove(p, ec);
            saveIndex();
        }
        AppLog(fetched ? "Downloaded " + std::to_string(fetched) + " of the host's files." : std::string("The host's files were all here from last time."));
        awake.reset();

        if (fetched && (waited || std::chrono::steady_clock::now() - downloadStart > std::chrono::minutes(10))) {
            CoopQuestion q;
            q.id = "coop_downloaded";
            q.title = server.name + "'s mods are downloaded";
            q.body = "Start the game and join now?";
            q.buttons = { "Join", "Later" };
            const auto askedAt = std::chrono::steady_clock::now();
            if (CoopAsk(q) != 0) { AppLog("The host's mods are downloaded and kept. Press Join to play."); g_State = LauncherState::Dashboard; return; }
            if (std::chrono::steady_clock::now() - askedAt > std::chrono::minutes(5)) {
                const std::string w = joinHost(true);
                if (w == kJoinCalledOff) { g_State = LauncherState::Dashboard; return; }
                if (!w.empty()) { fail(w); return; }
                hostUrl = hostUrlNow();
                const CoopReply fresh = CoopRequest("GET", hostUrl + "/coop/manifest", "", { "X-Coop-Session: " + session }, 20);
                CoopManifest freshManifest;
                if (!fresh.reached || fresh.status != 200) { fail(CoopMessageOf(fresh.body, "its list of mods could not be read")); return; }
                if (!ParseCoopManifest(fresh.body, freshManifest, why)) { fail(why); return; }
                if (!CoopSameFiles(freshManifest, manifest)) { fail("the host changed its mods meanwhile. Press Join again: what came down is kept."); return; }
            }
        }

        g_LaunchStep = 4;
        g_Progress = 0.56f;
        g_CurrentActionText = "Checking NV:O's files...";
        const GameServerInfo& nvo = kGameServers[packServer == 1 ? 1 : 0];
        if (packServer == 1) AppLog("Using the test server's NV:O files (TEST is picked).");
        const std::filesystem::path zipPath = fnvRoot / "NVO" / nvo.zipName;
        {
            const long long t = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
            std::string remoteHash;
            bool needsDownload = !std::filesystem::exists(zipPath, ec);
            if (httpGet(nvo.downloadsUrl + "/nvo_1_hash.txt?t=" + std::to_string(t), remoteHash)) {
                remoteHash.erase(remoteHash.find_last_not_of(" \n\r\t") + 1);
                remoteHash.erase(0, remoteHash.find_first_not_of(" \n\r\t"));
                if (!needsDownload && _stricmp(CalculateFileSHA256(zipPath.wstring()).c_str(), remoteHash.c_str()) != 0) {
                    std::filesystem::remove(zipPath, ec);
                    needsDownload = true;
                }
            }
            if (needsDownload) {
                if (SettingValue("manual_mode") != 0 && !AgreesToPack(nvo, nvo.downloadsUrl + "/NVO_1.zip?t=" + std::to_string(t))) { g_State = LauncherState::Dashboard; return; }
                g_CurrentActionText = "Downloading NV:O's files...";
                downloadFile(nvo.downloadsUrl + "/NVO_1.zip?t=" + std::to_string(t), zipPath, 0);
                if (!remoteHash.empty() && _stricmp(CalculateFileSHA256(zipPath.wstring()).c_str(), remoteHash.c_str()) != 0) {
                    fail("NV:O's files did not download whole. Press Join again.");
                    return;
                }
            }
            if (!std::filesystem::exists(zipPath, ec)) { fail("NV:O's files could not be downloaded."); return; }
        }

        if (PackIsInstalled(fnvRoot)) {
            const PackRemoveResult left = RemovePack(fnvRoot);
            if (left.failed) {
                fail(std::to_string(left.failed) + " files from an earlier session could not be taken out (" + left.firstFailure
                    + "). Close anything that has the game folder open, then press Join.");
                return;
            }
        }

        g_LaunchStep = 5;
        g_Progress = 0.66f;
        g_CurrentActionText = "Unpacking NV:O's files...";
        const std::filesystem::path tempExtract = fnvRoot / "NVO" / "temp_extract";
        RemoveFolderFully(tempExtract);
        std::filesystem::create_directories(tempExtract, ec);
        if (!runProcessAndWait(TarCommand(zipPath, tempExtract))) {
            RemoveFolderFully(tempExtract);
            fail("NV:O's files could not be unpacked.");
            return;
        }
        const size_t pruned = PruneCoopPack(tempExtract, manifest.nvoContent);
        if (pruned) AppLog("NV:O's content stays out this session (" + std::to_string(pruned) + " files); only what the plugin runs on goes in.", true);
        std::set<std::string> nvoOwn;
        for (const std::string& p : CoopHostDllsUnderPack(tempExtract, manifest)) {
            nvoOwn.insert(p);
            AppLog("The host's " + p.substr(5) + " is left out: NV:O ships its own copy, and that one is used.");
        }

        g_CurrentActionText = "Adding the host's mods...";
        for (const auto& f : manifest.files) {
            if (nvoOwn.count(f.path)) continue;
            if (inPlace.count(f.path)) { std::filesystem::remove(tempExtract / Utf8Path(f.path), ec); continue; }
            const std::filesystem::path from = cache / Utf8Path(f.path);
            const std::filesystem::path to = tempExtract / Utf8Path(f.path);
            std::filesystem::create_directories(to.parent_path(), ec);
            SetFileAttributesW(to.wstring().c_str(), FILE_ATTRIBUTE_NORMAL);
            std::filesystem::remove(to, ec);
            if (!CreateHardLinkW(to.wstring().c_str(), from.wstring().c_str(), nullptr)) {
                std::filesystem::copy_file(from, to, std::filesystem::copy_options::overwrite_existing, ec);
                if (ec) { RemoveFolderFully(tempExtract); fail(f.path.substr(5) + " could not be added."); return; }
            }
        }

        if (!CoopPluginReady(tempExtract / "Data" / "NVSE" / "Plugins" / "NVOPh2.dll")) {
            RemoveFolderFully(tempExtract);
            AppLog("NV:O's plugin in " + std::string(nvo.zipName) + " was built before co-op servers.", true);
            fail("co-op servers need an NV:O update that is not out yet. Nothing in your game folder was changed.");
            return;
        }

        g_CurrentActionText = "Installing into the game...";
        PackSession pack;
        pack.root = fnvRoot;
        TexturesOutOfGameMemory(tempExtract);
        const PackInstallResult installed = InstallPack(tempExtract, fnvRoot);
        RemoveFolderFully(tempExtract);
        if (!installed.ok) { fail("the files could not be installed (" + installed.error + "). Nothing of them was left in your game folder."); return; }
        pack.installed = true;

        g_LaunchStep = 6;
        g_Progress = 0.85f;
        g_CurrentActionText = "Setting the load order...";
        const std::filesystem::path dataFolder = fnvRoot / "Data";
        const std::vector<std::string> plugins = CoopPluginList(dataFolder, manifest.nvoContent, manifest.loadOrder);
        if (manifest.nvoContent && !std::filesystem::exists(dataFolder / "NVOPlr.esp", ec)) { fail("NVOPlr.esp did not install. Press Join again."); return; }
        {
            std::vector<std::string> missing;
            for (const auto& name : plugins) {
                for (const auto& master : CoopPluginMasters(dataFolder / Utf8Path(name))) {
                    if (std::filesystem::exists(dataFolder / Utf8Path(master), ec)) continue;
                    const std::string line = master + " (for " + name + ")";
                    if (std::find(missing.begin(), missing.end(), line) == missing.end()) missing.push_back(line);
                }
            }
            if (!missing.empty()) {
                AppLog("Cannot join. The host's mods need files that are not here:");
                for (const auto& l : missing) AppLog("    " + l);
                AppLog("Fallout would close the moment it started. The host's server has to send them too.");
                g_State = LauncherState::Dashboard;
                return;
            }
        }
        DateCoopPlugins(dataFolder, manifest.loadOrder);

        std::optional<RestoreGuard> loadOrderGuard;
        loadOrderGuard.emplace();
        char localAppData[MAX_PATH];
        if (FAILED(SHGetFolderPathA(NULL, CSIDL_LOCAL_APPDATA, NULL, 0, localAppData))) { fail("Windows did not say where your AppData folder is."); return; }
        {
            const std::filesystem::path appData = std::filesystem::path(localAppData) / "FalloutNV";
            std::filesystem::create_directories(appData, ec);
            const std::filesystem::path pluginsTxt = appData / "plugins.txt";
            const std::filesystem::path loadOrderTxt = appData / "loadorder.txt";
            loadOrderGuard->pluginsPath = pluginsTxt;
            loadOrderGuard->pluginsBackup = appData / "plugins.txt.backup";
            loadOrderGuard->loadOrderPath = loadOrderTxt;
            loadOrderGuard->loadOrderBackup = appData / "loadorder.txt.backup";
            backupFile(pluginsTxt, loadOrderGuard->pluginsBackup);
            backupFile(loadOrderTxt, loadOrderGuard->loadOrderBackup);
            loadOrderGuard->armed = true;
            ClearReadOnly(pluginsTxt);
            ClearReadOnly(loadOrderTxt);
            std::string first;
            if (WriteCoopPluginList(pluginsTxt, plugins) && WriteCoopPluginList(loadOrderTxt, plugins)) {
                std::ifstream back(pluginsTxt);
                std::getline(back, first);
                while (!first.empty() && (first.back() == '\r' || first.back() == '\n')) first.pop_back();
            }
            if (first != kCoopPluginsMarker) {
                fail("your load order (" + pluginsTxt.string() + ") could not be written. Close any mod manager that is open, then press Join.");
                return;
            }
        }
        AppLog("Load order: " + std::to_string(plugins.size()) + " plugin(s), the host's " + std::to_string(manifest.loadOrder.size()) + " last.", true);

        OptionalPluginGuard pluginGuard;
        const std::filesystem::path nvsePlugins = dataFolder / "NVSE" / "Plugins";
        const bool nvrGenuine = NVRFileIsGenuine(nvsePlugins / "NewVegasReloaded.dll");
        g_NVRAllowedThisLaunch = SettingValue("nvr") != 0 && nvrGenuine;
        g_NVGXAllowedThisLaunch = SettingValue("nvgx") != 0 && NVGXFilesAreGenuine(nvsePlugins);
        pluginGuard.apply(nvsePlugins, { "NewVegasReloaded.dll" }, g_NVRAllowedThisLaunch || g_NVGXAllowedThisLaunch);
        pluginGuard.apply(nvsePlugins, { "NVGX.dll" }, g_NVGXAllowedThisLaunch);
        ApplyLODFlickerFix(pluginGuard, fnvRoot, dataFolder);
        DLLGuard dllGuard(fnvRoot);
        for (const auto& d : dlls) dllGuard.extraAllowed.push_back(LowerText(Utf8Path(d).filename().string()));
        dllGuard.hideLoose = true;
        dllGuard.keepLoose = PackInstalledPaths(fnvRoot);
        for (const auto& p : inPlace) dllGuard.keepLoose.push_back(LowerText(p));
        dllGuard.hideNonVanilla();
        if (!dllGuard.hidden.empty()) {
            std::string moved;
            for (const auto& name : dllGuard.hidden) moved += (moved.empty() ? "" : ", ") + name;
            AppLog("Set aside for this session: " + moved);
        }
        if (dllGuard.looseHidden)
            AppLog("Your other mods' loose scripts, menus and settings (" + std::to_string(dllGuard.looseHidden)
                + " files) are set aside for this session too.");

        g_LaunchStep = 7;
        g_Progress = 0.95f;
        g_CurrentActionText = "Starting the game...";
        if (!UseCoopSaveFolder(fnvRoot)) { fail("Fallout.ini could not be pointed at the co-op save folder."); return; }
        struct SavesBack { std::filesystem::path root; ~SavesBack() { PutSaveFolderBack(root); } } savesBack{ fnvRoot };

        const bool appIdWasThere = std::filesystem::exists(fnvRoot / "steam_appid.txt");
        if (!appIdWasThere) {
            std::ofstream appidFile(fnvRoot / "steam_appid.txt", std::ios::trunc);
            if (appidFile.is_open()) {
                appidFile << "22380";
                appidFile.close();
            }
        }
        SetEnvironmentVariableA("SteamAppId", "22380");
        _putenv_s("SteamAppId", "22380");
        {
            std::ofstream reportOut(fnvRoot / "NVO" / "report.ini", std::ios::trunc);
            if (reportOut) reportOut << "; Written by the launcher. A co-op session never sends logs anywhere.\nsend=0\n";
        }

        const std::filesystem::path serverFile = fnvRoot / "NVO" / "server.json";
        {
            const json serverJson = {
                { "mode", "coop" }, { "name", server.name }, { "pos", hostUrl + "/pos" },
                { "voiceHost", address }, { "voiceIP", address }, { "voicePort", voicePort },
                { "session", session }, { "player", player }, { "coopId", server.id }, { "password", password },
                { "features", features }, { "hostStewieIni", CoopManifestHasStewieIni(manifest) },
            };
            std::ofstream out(serverFile, std::ios::trunc);
            if (!out) { fail("NVO\\server.json could not be written."); return; }
            out << serverJson.dump(2);
        }
        struct ServerFileBack { std::filesystem::path file; ~ServerFileBack() { std::error_code e; std::filesystem::remove(file, e); } } serverFileBack{ serverFile };

        const std::string exeStr = (fnvRoot / "nvse_loader.exe").string();
        const std::string dirStr = fnvRoot.string();
        SHELLEXECUTEINFOA sei = { sizeof(sei) };
        sei.fMask = SEE_MASK_NOCLOSEPROCESS;
        sei.lpVerb = "open";
        sei.lpFile = exeStr.c_str();
        sei.lpDirectory = dirStr.c_str();
        sei.nShow = SW_SHOW;
        if (!ShellExecuteExA(&sei)) {
            if (!appIdWasThere) {
                std::filesystem::remove(fnvRoot / "steam_appid.txt", ec);
            }
            fail("nvse_loader.exe would not start.");
            return;
        }
        g_Progress = 1.0f;

        int missingTicks = 0;
        bool gameFound = false;
        while (true) {
            const DWORD pid = findProcessIdByName(L"FalloutNV.exe");
            if (pid != 0) {
                if (!gameFound) {
                    AppLog("Multiplayer core engine fully connected. Co-op session on " + server.name + ".");
                    g_State = LauncherState::GameRunning;
                    gameFound = true;
                }
                g_gamePid.store(pid);
                missingTicks = 0;
            }
            else {
                missingTicks++;
                if (gameFound) { if (missingTicks > 10) break; }
                else if (WaitForSingleObject(sei.hProcess, 0) == WAIT_OBJECT_0) { if (missingTicks > 4) { AppLog("Launch Aborted: Game process failed to spawn."); break; } }
                else if (missingTicks > 30) { AppLog("Runtime Crash: Game took too long to start."); break; }
            }
            if (p2p && gameFound && !p2p->Alive() && std::chrono::steady_clock::now() >= p2pRetryAt) {
                p2pRetryAt = std::chrono::steady_clock::now() + std::chrono::seconds(15);
                AppLog("The direct connection to the host's PC dropped. Connecting again...");
                const CoopReply t = CoopRequest("POST", BASE_URL + "/api/coop/ticket",
                    json{ {"session", g_AuthSession.sessionId}, {"account", g_AuthSession.accountId}, {"server_id", server.id} }.dump(), {}, 10);
                const json tj = json::parse(t.body, nullptr, false);
                const std::string token = (tj.is_object() && tj.contains("p2p") && tj["p2p"].is_object()) ? JsonText(tj["p2p"], "token") : "";
                std::string why = (tj.is_object() && !JsonText(tj, "p2p_off").empty()) ? JsonText(tj, "p2p_off") : "NV:O gave no way to meet the host";
                if (!token.empty() && p2p->Connect(token, why)) AppLog("Connected straight to the host's PC again.");
                else AppLog("Could not connect again yet: " + why + ". Trying again in 15 seconds.");
            }
            std::this_thread::sleep_for(std::chrono::seconds(1));
        }
        if (sei.hProcess) CloseHandle(sei.hProcess);
        g_gamePid.store(0);
        p2p.reset();

        AppLog("Process frame link closed. Restoring vanilla configuration...");
        if (!appIdWasThere) {
            std::filesystem::remove(fnvRoot / "steam_appid.txt", ec);
        }
        dllGuard.restore();
        pluginGuard.restore();
        loadOrderGuard.reset();
        pack.finish();

        g_State = LauncherState::Dashboard;
        AppLog("System stand-by ready.");
    }
    catch (...) {
        AppLog("Critical Loop Exception: the co-op session's tracker dropped.");
        g_State = LauncherState::Dashboard;
    }
}

enum class SetupAction {
    OpenXnvsePage, OpenGameFolder, Recheck, RunPatcher, ShowPatcher, OpenPatcherPage,
    ApplyIni, SuppressIni, OpenGameLauncher, RemoveLeftovers, KeepLeftovers, OpenRemovedFolder, Later
};
struct Choice { std::string label; SetupAction action; };

static std::map<std::string, std::vector<Choice>> g_ItemChoices;
static std::vector<Choice> g_PromptChoices;
static std::set<std::string> g_PromptsAnswered;

static std::string FolderText(const std::filesystem::path& p)
{
    const std::u8string u = p.u8string();
    return std::string(reinterpret_cast<const char*>(u.data()), u.size());
}

static SetupItem MakeItem(const std::string& id, SetupLevel level, const std::string& name, const std::string& status,
    const std::string& title, const std::string& detail, const std::vector<Choice>& choices)
{
    SetupItem it;
    it.id = id; it.level = level; it.name = name; it.status = status; it.title = title; it.detail = detail;
    for (const auto& c : choices) it.buttons.push_back(c.label);
    g_ItemChoices[id] = choices;
    return it;
}

static std::vector<SetupItem> BuildSetupItems(const SetupState& s)
{
    std::vector<SetupItem> items;
    g_ItemChoices.clear();
    const std::string folder = FolderText(s.root);
    if (!s.checked) {
        items.push_back(MakeItem("xnvse", SetupLevel::Checking, "xNVSE", "Checking", "Looking at your game folder.", "", {}));
        return items;
    }

    if (s.xnvse.ok()) {
        items.push_back(MakeItem("xnvse", SetupLevel::Good, "xNVSE", s.xnvse.version.empty() ? "Installed" : s.xnvse.version,
            "xNVSE " + s.xnvse.version + " is installed.", "", {}));
    }
    else {
        const std::string what = s.xnvse.tooOld ? "This is the original NVSE, " + s.xnvse.version + ", not xNVSE."
            : (s.xnvse.loader || s.xnvse.dll) ? std::string("xNVSE is only partly installed.") : std::string("xNVSE is not installed.");
        items.push_back(MakeItem("xnvse", SetupLevel::Blocking, "xNVSE", s.xnvse.tooOld ? "Too old" : "Not installed", what,
            "NV:O runs on xNVSE, the New Vegas Script Extender, and cannot start without it. Download it from Nexus Mods and copy "
            "everything in the archive into your game folder, next to FalloutNV.exe:\n" + folder + "\nThen press Check again.",
            { { "Open the download page", SetupAction::OpenXnvsePage }, { "Open the game folder", SetupAction::OpenGameFolder },
              { "Check again", SetupAction::Recheck } }));
    }

    if (s.laa == LargeAddress::Patched) {
        items.push_back(MakeItem("4gb", SetupLevel::Good, "4GB patch", "Patched", "Fallout: New Vegas is 4GB patched.", "", {}));
    }
    else if (s.laa == LargeAddress::NotPatched && !s.patcher.empty()) {
        items.push_back(MakeItem("4gb", SetupLevel::Warning, "4GB patch", "Not patched", "Fallout: New Vegas is not 4GB patched.",
            "Without the patch the game can use only 2 GB of memory, and NV:O's content runs out of it, which ends in crashes. "
            "The patcher is already in your game folder:\n" + FolderText(s.patcher) + "\nRun it once with the game closed, then press Check again.",
            { { "Run FalloutNVpatch.exe", SetupAction::RunPatcher }, { "Show it in its folder", SetupAction::ShowPatcher },
              { "Check again", SetupAction::Recheck } }));
    }
    else if (s.laa == LargeAddress::NotPatched) {
        items.push_back(MakeItem("4gb", SetupLevel::Warning, "4GB patch", "Not patched", "Fallout: New Vegas is not 4GB patched.",
            "Without the patch the game can use only 2 GB of memory, and NV:O's content runs out of it, which ends in crashes. "
            "Download the 4GB patcher from Nexus Mods, put FalloutNVpatch.exe in your game folder:\n" + folder
            + "\nand run it once with the game closed. Then press Check again.",
            { { "Get the 4GB patcher", SetupAction::OpenPatcherPage }, { "Open the game folder", SetupAction::OpenGameFolder },
              { "Check again", SetupAction::Recheck } }));
    }
    else {
        items.push_back(MakeItem("4gb", SetupLevel::Advice, "4GB patch", "Unknown",
            "The launcher could not read FalloutNV.exe to see whether it is patched.", "", { { "Check again", SetupAction::Recheck } }));
    }

    if (!s.ini.readable) {
        items.push_back(MakeItem("ini", SetupLevel::Advice, "Fallout.ini", "Unreadable", "Your Fallout.ini could not be read.", "", { { "Check again", SetupAction::Recheck } }));
    }
    else if (!s.ini.exists) {
        items.push_back(MakeItem("ini", SetupLevel::Advice, "Fallout.ini", "Not made yet", "Fallout.ini does not exist yet.",
            "The game makes one the first time it runs. NV:O can make it now, with the settings it is tested with.",
            { { "Make it with NV:O's settings", SetupAction::ApplyIni } }));
    }
    else if (s.ini.differences == 0) {
        items.push_back(MakeItem("ini", SetupLevel::Good, "Fallout.ini", "Matches", "Fallout.ini has the settings NV:O is tested with.", "", {}));
    }
    else {
        std::string examples;
        for (size_t i = 0; i < s.ini.lines.size() && i < 3; ++i) examples += "\n    " + s.ini.lines[i];
        std::vector<Choice> choices = { { "Use NV:O's settings", SetupAction::ApplyIni } };
        if (!s.iniSuppressed) choices.push_back({ "Don't ask again", SetupAction::SuppressIni });
        items.push_back(MakeItem("ini", SetupLevel::Advice, "Fallout.ini", Count(s.ini.differences, "difference", "differences"),
            "Your Fallout.ini is not set up the way NV:O is tested.",
            Count(s.ini.differences, "setting differs", "settings differ") + " from NV:O's, for example:" + examples
            + "\nUsing NV:O's settings keeps a copy of your file as Fallout.ini.nvo-backup. Your field of view, controls, interface "
              "colours, volumes and language stay as they are, and your resolution and graphics options are in FalloutPrefs.ini, "
              "which is not touched.", choices));
    }

    if (s.prefs) {
        items.push_back(MakeItem("prefs", SetupLevel::Good, "Graphics settings", "Found", "FalloutPrefs.ini is there, with your resolution and graphics options.", "", {}));
    }
    else {
        std::vector<Choice> choices;
        if (s.gameLauncher) choices.push_back({ "Open the game's launcher", SetupAction::OpenGameLauncher });
        choices.push_back({ "Check again", SetupAction::Recheck });
        items.push_back(MakeItem("prefs", SetupLevel::Advice, "Graphics settings", "Missing", "The game's own launcher has never been run.",
            "Fallout: New Vegas keeps your resolution and graphics options in FalloutPrefs.ini, which its own launcher writes the "
            "first time it runs. Open it once, choose your options, then close it without playing.", choices));
    }

    if (s.leftoversScanning) {
        char pct[16];
        std::snprintf(pct, sizeof(pct), "%d%%", (int)(g_LeftoverProgress.load() * 100.0f));
        items.push_back(MakeItem("leftovers", SetupLevel::Checking, "Leftover files", pct, "Looking for files older launchers left in your game folder.", "", {}));
    }
    else if (s.leftoversDecided == "removed") {
        items.push_back(MakeItem("leftovers", SetupLevel::Good, "Leftover files", "Removed", "Files older launchers left behind have been removed.",
            "They were moved, not deleted, into this folder inside your game folder:\n" + FolderText(RemovedLeftoversFolder(s.root))
            + "\nDelete it once you are sure you do not miss anything, or move what you want back.",
            { { "Open that folder", SetupAction::OpenRemovedFolder } }));
    }
    else if (s.leftoversDecided == "kept") {
        items.push_back(MakeItem("leftovers", SetupLevel::Good, "Leftover files", "Kept", "You chose to keep the files older launchers left behind.",
            "They are not touched by NV:O's sessions: anything of NV:O's that shares a name with one of them is set aside for the "
            "session and put back afterwards.", {}));
    }
    else if (s.leftoversScanned && s.leftovers->files > 0) {
        items.push_back(MakeItem("leftovers", SetupLevel::Advice, "Leftover files", Count(s.leftovers->files, "file", "files"),
            "Files left behind by older versions of the launcher.",
            Count(s.leftovers->files, "file", "files") + " (" + Megabytes(s.leftovers->bytes) + ") from NV:O's content pack " + (s.leftovers->files == 1 ? "is" : "are") + " still in "
            "your game folder from earlier sessions: animations, models, textures, sounds, menus and NVSE plugins. They change your "
            "single-player game. This launcher takes back out everything it installs when you stop playing, and can remove these too.\n"
            "Removing them moves them into NVO\\RemovedLeftovers, so nothing is lost by it. If you installed some of the same mods "
            "yourself, keep them. Files the older launchers overwrote were not kept; Steam's \"Verify integrity of game files\" "
            "brings back the game's own.",
            { { "Remove them", SetupAction::RemoveLeftovers }, { "Keep them", SetupAction::KeepLeftovers } }));
    }
    else {
        items.push_back(MakeItem("leftovers", SetupLevel::Good, "Leftover files", "None", "Nothing from older launchers is left in your game folder.", "", {}));
    }
    return items;
}

static SetupPrompt BuildPrompt(const SetupState& s, const std::vector<SetupItem>& items)
{
    SetupPrompt p;
    g_PromptChoices.clear();
    if (!s.checked) return p;
    auto find = [&](const char* id) -> const SetupItem* {
        for (const auto& it : items) if (it.id == id) return &it;
        return nullptr;
    };
    auto ask = [&](const char* id, SetupLevel level, const std::string& title, const std::string& body,
        const std::vector<std::string>& lines, const std::vector<Choice>& choices) {
        p.open = true; p.id = id; p.level = level; p.title = title; p.body = body; p.lines = lines;
        for (const auto& c : choices) p.buttons.push_back(c.label);
        g_PromptChoices = choices;
    };

    if (!s.xnvse.ok() && !g_PromptsAnswered.count("xnvse")) {
        const SetupItem* it = find("xnvse");
        ask("xnvse", SetupLevel::Blocking, it ? it->title : "xNVSE is not installed.", it ? it->detail : "",
            {}, { { "Open the download page", SetupAction::OpenXnvsePage }, { "Later", SetupAction::Later } });
    }
    else if (s.laa == LargeAddress::NotPatched && !g_PromptsAnswered.count("4gb")) {
        const SetupItem* it = find("4gb");
        if (!s.patcher.empty())
            ask("4gb", SetupLevel::Warning, "Fallout: New Vegas is not 4GB patched", it ? it->detail : "",
                {}, { { "Run FalloutNVpatch.exe", SetupAction::RunPatcher }, { "Show it in its folder", SetupAction::ShowPatcher }, { "Later", SetupAction::Later } });
        else
            ask("4gb", SetupLevel::Warning, "Fallout: New Vegas is not 4GB patched", it ? it->detail : "",
                {}, { { "Get the 4GB patcher", SetupAction::OpenPatcherPage }, { "Later", SetupAction::Later } });
    }
    else if (s.ini.readable && (!s.ini.exists || s.ini.differences > 0) && !s.iniSuppressed && !g_PromptsAnswered.count("ini")) {
        const std::string body = !s.ini.exists
            ? "You have no Fallout.ini yet. NV:O can make one with the settings it is tested with."
            : Count(s.ini.differences, "setting in your Fallout.ini is", "settings in your Fallout.ini are") + " different from the ones NV:O is tested with. "
              "NV:O can set them for you and keep a copy of your file as Fallout.ini.nvo-backup. Your field of view, controls, "
              "colours, volumes and language stay as they are.";
        ask("ini", SetupLevel::Advice, "Use NV:O's game settings?", body, s.ini.lines,
            { { "Use NV:O's settings", SetupAction::ApplyIni }, { "Not now", SetupAction::Later }, { "Don't ask again", SetupAction::SuppressIni } });
    }
    else if (s.leftoversScanned && s.leftovers->files > 0 && s.leftoversDecided.empty() && !g_PromptsAnswered.count("leftovers")) {
        const SetupItem* it = find("leftovers");
        ask("leftovers", SetupLevel::Advice, "Remove the files older launchers left behind?", it ? it->detail : "",
            {}, { { "Remove them", SetupAction::RemoveLeftovers }, { "Not now", SetupAction::Later }, { "Keep them", SetupAction::KeepLeftovers } });
    }
    return p;
}

static void OpenInExplorer(const std::filesystem::path& target, bool select)
{
    if (select) {
        const std::wstring args = L"/select,\"" + target.wstring() + L"\"";
        ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
    }
    else {
        ShellExecuteW(nullptr, L"open", target.wstring().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }
}

static void DoSetupAction(SetupAction action, const std::string& id)
{
    const SetupState s = SetupSnapshot();
    const std::filesystem::path root = s.root.empty() ? std::filesystem::path(FindGameDirectoryW()) : s.root;
    switch (action) {
    case SetupAction::OpenXnvsePage:
        OpenUrl(kXnvseDownloadPage);
        g_PromptsAnswered.insert(id);
        break;
    case SetupAction::OpenGameFolder:
        OpenInExplorer(root, false);
        break;
    case SetupAction::Recheck:
        StartSetupCheck(false);
        break;
    case SetupAction::RunPatcher: {
        if (s.patcher.empty() || GameIsRunning()) { AppLog("Close Fallout: New Vegas before running the 4GB patcher."); break; }
        g_PromptsAnswered.insert(id);
        if (g_SetupBusy.exchange(true)) break;
        AppLog("Running " + FolderText(s.patcher) + "...");
        const std::filesystem::path patcher = s.patcher;
        std::thread([patcher, root]() {
            SHELLEXECUTEINFOW sei = { sizeof(sei) };
            sei.fMask = SEE_MASK_NOCLOSEPROCESS;
            sei.lpVerb = L"open";
            const std::wstring file = patcher.wstring(), dir = root.wstring();
            sei.lpFile = file.c_str();
            sei.lpDirectory = dir.c_str();
            sei.nShow = SW_SHOW;
            if (ShellExecuteExW(&sei) && sei.hProcess) {
                WaitForSingleObject(sei.hProcess, INFINITE);
                CloseHandle(sei.hProcess);
            }
            else {
                AppLog("FalloutNVpatch.exe did not start. If Windows said MSVCP120.dll is missing, install the Visual C++ 2013 runtime (x86) and try again.");
            }
            RunSetupChecks(root, false);
            const SetupState after = SetupSnapshot();
            AppLog(after.laa == LargeAddress::Patched ? "The game is 4GB patched now." : "The game is still not 4GB patched.");
            g_SetupBusy = false;
        }).detach();
        break;
    }
    case SetupAction::ShowPatcher:
        if (!s.patcher.empty()) OpenInExplorer(s.patcher, true);
        break;
    case SetupAction::OpenPatcherPage:
        OpenUrl(k4GBPatcherPage);
        g_PromptsAnswered.insert(id);
        break;
    case SetupAction::ApplyIni: {
        g_PromptsAnswered.insert(id);
        if (g_SetupBusy.exchange(true)) break;
        std::thread([root]() {
            std::string message;
            ApplyRecommendedIni(message);
            AppLog(message);
            RunSetupChecks(root, false);
            g_SetupBusy = false;
        }).detach();
        break;
    }
    case SetupAction::SuppressIni:
        WritePrivateProfileStringA("Setup", "IniDontAsk", ReferenceIniStamp().c_str(), ".\\NVOPrefs.ini");
        g_PromptsAnswered.insert(id);
        StartSetupCheck(false);
        break;
    case SetupAction::OpenGameLauncher:
        ShellExecuteW(nullptr, L"open", (root / "FalloutNVLauncher.exe").wstring().c_str(), nullptr, root.wstring().c_str(), SW_SHOWNORMAL);
        break;
    case SetupAction::RemoveLeftovers: {
        g_PromptsAnswered.insert(id);
        if (GameIsRunning()) { AppLog("Close Fallout: New Vegas before removing files from its folder."); break; }
        if (g_LaunchBusy) { AppLog("Wait for the session to finish tidying up, then remove them from Setup."); break; }
        if (g_SetupBusy.exchange(true)) break;
        const std::shared_ptr<const LeftoverScan> scan = s.leftovers;
        std::thread([root, scan]() {
            const LeftoverRemoval r = RemoveLeftovers(root, *scan);
            AppLog("Removed " + std::to_string(r.moved) + " of the " + Count(scan->files, "file", "files") + " older launchers left behind ("
                + Megabytes(r.bytes) + "), into " + FolderText(RemovedLeftoversFolder(root)) + "."
                + (r.changed ? " " + Count(r.changed, "file had", "files had") + " changed since they were found and stayed where they were." : std::string())
                + (r.firstFailure.empty() ? std::string() : " Not moved: " + r.firstFailure + "."));
            SetFolderState(root, L"Leftovers", L"Decided", "removed");
            RunSetupChecks(root, false);
            g_SetupBusy = false;
        }).detach();
        break;
    }
    case SetupAction::OpenRemovedFolder:
        OpenInExplorer(RemovedLeftoversFolder(root), false);
        break;
    case SetupAction::KeepLeftovers:
        SetFolderState(root, L"Leftovers", L"Decided", "kept");
        g_PromptsAnswered.insert(id);
        StartSetupCheck(false);
        break;
    case SetupAction::Later:
        g_PromptsAnswered.insert(id);
        break;
    }
}

void RenderLauncherUI() {
    UpdateGlobalCheatListener();

    if (g_State == LauncherState::Initializing) {
        static bool started = false;
        if (!started) {
            std::thread(StartupThread).detach();
            started = true;
        }
    }

    static LauncherState lastState = g_State;
    if (g_State != lastState) {
        if (lastState == LauncherState::GameRunning && g_LauncherWindow) SetForegroundWindow(g_LauncherWindow);
        lastState = g_State;
    }

    const int serverCount = g_IsTester ? 2 : 1;
    if (!g_IsTester) g_SelectedServer = 0;
    ServerFigures figures[2];
    {
        std::lock_guard<std::mutex> lock(g_PingLock);
        figures[0] = g_Figures[0];
        figures[1] = g_Figures[1];
    }
    const ServerFigures& sel = figures[g_SelectedServer];

    const bool serverFull = (sel.players >= sel.maxPlayers);
    const int  prioLeft = (sel.prioTotal > sel.prioUsed) ? (sel.prioTotal - sel.prioUsed) : 0;
    const bool hasPriority = (sel.tier > 0 && prioLeft > 0);

    const SetupState setup = SetupSnapshot();
    const bool xnvseMissing = setup.checked && !setup.xnvse.ok();

    std::vector<CoopServerEntry> coopList;
    std::string coopNote, coopPlayingOn, fallNetName;
    std::optional<CoopQuestion> coopQuestion;
    {
        std::lock_guard<std::mutex> lock(g_CoopLock);
        coopList = g_CoopServers;
        coopNote = g_CoopNote;
        coopPlayingOn = g_CoopPlayingOn;
        coopQuestion = g_CoopQuestion;
        fallNetName = g_FallNetName;
    }
    int coopIndex = -1;
    for (size_t i = 0; i < coopList.size(); ++i) if (coopList[i].id == g_CoopSelected) coopIndex = (int)i;
    const CoopServerEntry* coopSel = coopIndex >= 0 ? &coopList[(size_t)coopIndex] : nullptr;

    LauncherView view;
    view.theme = SettingValue("theme");
    view.page = g_Page;
    view.settings = SettingRows(g_NVRStatus, g_NVGXStatus);
    view.textScale = SettingValue("text_size") / 100.0f;
    view.animations = SettingValue("animations") != 0;
    view.offline = SettingValue("offline_mode") != 0;
    view.webProblem = WebPageProblem();
    static std::string s_ModAskedFor;
    if (view.offline) {
        s_ModAskedFor.clear();
        g_Moderator = false;
    }
    if (!view.offline && !g_AuthSession.sessionId.empty() && s_ModAskedFor != g_AuthSession.sessionId) {
        s_ModAskedFor = g_AuthSession.sessionId;
        std::thread(ModerationRefresh, g_AuthSession).detach();
    }
    view.moderator = g_Moderator;
    {
        std::lock_guard<std::mutex> lock(g_CoopLock);
        view.moderation = g_ModRows;
        view.moderationNote = g_ModNote;
    }
    if (g_ModSelected >= (int)view.moderation.size()) {
        g_ModSelected = -1;
    }
    view.selectedMod = g_ModSelected;
    view.moderationBusy = g_ModBusy;
    if (g_Page == LauncherPage::Moderation && !view.moderator) {
        g_Page = LauncherPage::Play;
        view.page = g_Page;
    }
    view.version = "v" + CURRENT_LAUNCHER_VERSION;
    view.operative = g_AuthSession.accountId.substr(0, 8);
    view.username = fallNetName;
    view.waitingFor = g_WaitingForSteam ? "Steam" : "Discord";
    view.gameFolder = FolderText(setup.root);

    if (g_ShowTermsAgain) { view.screen = LauncherScreen::Terms; view.termsReadOnly = true; }
    else if (g_TermsAsked && !g_TermsAccepted) view.screen = LauncherScreen::Terms;
    else {
        switch (g_State) {
        case LauncherState::Initializing: view.screen = LauncherScreen::Boot; break;
        case LauncherState::PathPrompt: view.screen = LauncherScreen::Folder; view.message = g_PathErrorMessage; break;
        case LauncherState::Login: view.screen = LauncherScreen::Login; view.message = g_AuthErrorMessage; break;
        case LauncherState::WaitingForBrowser: view.screen = LauncherScreen::Waiting; break;
        case LauncherState::Dashboard: view.screen = LauncherScreen::Dashboard; break;
        case LauncherState::Processing: view.screen = LauncherScreen::Launching; break;
        case LauncherState::GameRunning: view.screen = LauncherScreen::Playing; break;
        }
    }
    static LauncherScreen lastScreen = LauncherScreen::Boot;
    static double screenSince = 0.0;
    if (view.screen != lastScreen) { lastScreen = view.screen; screenSince = ImGui::GetTime(); }
    view.screenTime = (float)(ImGui::GetTime() - screenSince);
    view.appTime = (float)ImGui::GetTime();
    if (view.screen == LauncherScreen::Playing) {
        view.sessionSeconds = (int)view.screenTime;
    }
    if (!view.animations) {
        view.screenTime = 1000.0f;
        view.appTime = 1000.0f;
    }

    for (int i = 0; i < serverCount; ++i) {
        ServerRow row;
        row.name = kGameServers[i].name;
        row.tag = i == 1 ? "TEST" : "MAIN";
        row.players = figures[i].players;
        row.maxPlayers = figures[i].maxPlayers;
        row.answered = figures[i].answered;
        view.servers.push_back(row);
    }
    view.selectedServer = g_SelectedServer;
    for (const auto& c : coopList) {
        ServerRow row;
        row.name = c.name;
        row.tag = c.hosted ? "HOSTED" : "CO-OP";
        row.players = c.players;
        row.maxPlayers = c.maxPlayers;
        row.answered = c.reachable != 0;
        row.locked = c.password;
        row.detail = c.plugins > 0 ? std::to_string(c.plugins) + (c.plugins == 1 ? " mod, " : " mods, ") + CoopSize(c.bytes)
                   : c.files > 0 ? std::to_string(c.files) + " files, " + CoopSize(c.bytes) : std::string("No mods");
        if (c.nvoContent) row.detail += ", NV:O content";
        if (!c.host.empty()) row.detail += ", by " + c.host;
        view.coop.push_back(row);
    }
    view.selectedCoop = coopIndex;
    view.coopView = g_CoopView;
    view.coopNote = coopNote;
    if (sel.tier > 0) {
        char prioText[128];
        sprintf_s(prioText, "%s priority: %d of %d free",
            (sel.tier == 2) ? "Lucky 38 Penthouse" : "Tops Presidential Suite", prioLeft, sel.prioTotal);
        view.priorityText = prioText;
    }
    view.serverFull = serverFull && !hasPriority;
    view.canJoin = (!serverFull || hasPriority) && !xnvseMissing && !g_LaunchBusy && g_State == LauncherState::Dashboard;
    view.joinLabel = (g_SelectedServer == 1) ? "Join the test server" : (serverFull && hasPriority) ? "Join on a priority slot" : "Join server";
    if (xnvseMissing) view.joinBlockedBecause = "Install xNVSE first";
    else if (g_LaunchBusy) view.joinBlockedBecause = "Tidying up after the last session";
    else if (serverFull && !hasPriority) view.joinBlockedBecause = sel.tier > 0 ? "Server full, no priority slots left" : "Server full";

    if (g_CoopView) {
        const bool coopFull = coopSel && coopSel->players >= coopSel->maxPlayers;
        const bool coopOld = coopSel && coopSel->protocol != kCoopProtocol;
        view.serverFull = coopFull;
        view.priorityText.clear();
        view.canJoin = coopSel && !coopFull && !coopOld && !xnvseMissing && !g_LaunchBusy && g_State == LauncherState::Dashboard;
        view.joinLabel = (coopSel && coopSel->password) ? "Join (it has a password)" : "Join co-op server";
        view.joinBlockedBecause = !coopSel ? "Pick a co-op server" : xnvseMissing ? "Install xNVSE first"
            : g_LaunchBusy ? "Tidying up after the last session"
            : coopOld ? (coopSel->protocol > kCoopProtocol ? "The host's server is newer than this launcher" : "The host's server needs updating")
            : coopFull ? "Server full" : "";
    }

    static float s_VisualProgress = 0.0f;
    s_VisualProgress += (g_Progress - s_VisualProgress) * 0.08f;
    view.progress = s_VisualProgress;
    view.actionText = g_CurrentActionText;
    if (g_CoopLaunching) for (const char* step : kCoopLaunchSteps) view.steps.push_back(step);
    else for (const char* step : kLaunchSteps) view.steps.push_back(step);
    view.currentStep = g_LaunchStep;
    if (ImGui::GetTime() - g_LastTipChangeTime > 15.0) {
        g_CurrentTipIndex = rand() % g_LoadingTips.size();
        g_LastTipChangeTime = ImGui::GetTime();
    }
    view.tip = g_LoadingTips[g_CurrentTipIndex];
    view.playingOn = g_CoopLaunching ? coopPlayingOn : std::string(kGameServers[g_LaunchServer].name);

    {
        std::lock_guard<std::mutex> lock(g_LogMutex);
        const size_t from = g_Logs.size() > 400 ? g_Logs.size() - 400 : 0;
        view.logs.assign(g_Logs.begin() + (long long)from, g_Logs.end());
    }

    view.edition = NVO_EDITION_TEXT;
    if (g_EditionLogoTexture) { view.editionLogo = (ImTextureID)(intptr_t)g_EditionLogoTexture; view.editionLogoSize = ImVec2((float)g_EditionLogoWidth, (float)g_EditionLogoHeight); }

    view.setup = BuildSetupItems(setup);
    view.setupBusy = g_SetupBusy;
    if (coopQuestion) {
        g_PromptChoices.clear();
        view.prompt.open = true;
        view.prompt.id = coopQuestion->id;
        view.prompt.level = SetupLevel::Advice;
        view.prompt.title = coopQuestion->title;
        view.prompt.body = coopQuestion->body;
        view.prompt.lines = coopQuestion->lines;
        view.prompt.buttons = coopQuestion->buttons;
        if (coopQuestion->input) view.prompt.fields.push_back({ coopQuestion->hint, coopQuestion->secret });
        for (const auto& f : coopQuestion->fields) view.prompt.fields.push_back(f);
    }
    else if (view.screen == LauncherScreen::Dashboard && !g_SetupBusy && !g_LaunchBusy) view.prompt = BuildPrompt(setup, view.setup);
    else g_PromptChoices.clear();

    view.terms = kTermsAndRules;
    view.termsCount = kTermsAndRulesCount;
    if (g_ThumbnailTexture) { view.splash = (ImTextureID)(intptr_t)g_ThumbnailTexture; view.splashSize = ImVec2((float)g_ThumbWidth, (float)g_ThumbHeight); }
    if (g_ModernThumbnailTexture) { view.banner = (ImTextureID)(intptr_t)g_ModernThumbnailTexture; view.bannerSize = ImVec2((float)g_ModernThumbWidth, (float)g_ModernThumbHeight); }

    LauncherActions a;
    DrawLauncher(view, a);

    auto gameRoot = []() { return std::filesystem::path(FindGameDirectoryW()); };
    const std::string site = "https://ngnm.newvegasonline.com/";
    if (!a.webPage.empty() && !view.prompt.open && !view.offline) {
        ShowWebPage(site + a.webPage + ".html", (int)a.webRect.x, (int)a.webRect.y, (int)a.webRect.z, (int)a.webRect.w);
    }
    else {
        HideWebPage();
    }
    if (a.modPick >= 0) {
        g_ModSelected = a.modPick;
    }
    if (a.page == (int)LauncherPage::Moderation && view.moderator && !g_ModBusy) {
        std::thread(ModerationRefresh, g_AuthSession).detach();
    }
    if (!a.modAction.empty() && view.moderator && !g_ModBusy) {
        std::string who;
        std::string kind;
        std::string accountId;
        if (g_ModSelected >= 0 && g_ModSelected < (int)view.moderation.size()) {
            who = view.moderation[(size_t)g_ModSelected].name;
            kind = view.moderation[(size_t)g_ModSelected].kind;
            accountId = view.moderation[(size_t)g_ModSelected].accountId;
        }
        std::string action = a.modAction;
        if (action == "lift") {
            action = "";
            if (kind == "banned") {
                action = "unban";
            }
            if (kind == "timed_out") {
                action = "untimeout";
            }
            if (kind == "kicked") {
                action = "unkick";
            }
            who = accountId;
        }
        if (action == "refresh") {
            std::thread(ModerationRefresh, g_AuthSession).detach();
        }
        else if (!action.empty()) {
            g_ModSelected = -1;
            g_ModBusy = true;
            std::thread(ModerationAct, g_AuthSession, action, who).detach();
        }
    }
    if (a.webInBrowser && !view.offline) {
        std::string page = "map.html";
        if (g_Page == LauncherPage::Factions) {
            page = "factions.html";
        }
        OpenUrl(site + page);
    }
    if (a.quit && SettingValue("tray") != 0 && g_LauncherWindow) {
        HideToTray();
    }
    else if (a.quit || a.declineTerms) {
        PostQuitMessage(0);
    }
    if (a.minimize && g_LauncherWindow) ShowWindow(g_LauncherWindow, SW_MINIMIZE);
    if (a.acceptTerms && !g_TermsAccepted) {
        RecordTermsAccepted();
        g_TermsAccepted = true;
    }
    if (a.page >= 0 && a.page <= (int)LauncherPage::Moderation) {
        g_Page = (LauncherPage)a.page;
        if (g_Page == LauncherPage::Coop) {
            g_CoopView = true;
        }
        if (g_Page == LauncherPage::Play || g_Page == LauncherPage::Setup) {
            g_CoopView = false;
        }
    }
    if (a.setting == "redownload") {
        a.redownload = true;
    }
    else if (a.setting == "open_folder") {
        a.openGameFolder = true;
    }
    else if (a.setting == "terms") {
        a.showTerms = true;
    }
    else if (!a.setting.empty()) {
        ChangeSetting(a.setting, a.settingValue);
    }
    if (a.server >= 0 && a.server < serverCount) { g_SelectedServer = a.server; g_CoopView = false; }
    if (a.coopView == 0 || a.coopView == 1) {
        g_CoopView = (a.coopView == 1);
        g_Page = LauncherPage::Play;
        if (g_CoopView) {
            g_Page = LauncherPage::Coop;
        }
    }
    if (a.coopServer >= 0 && a.coopServer < (int)coopList.size()) { g_CoopSelected = coopList[(size_t)a.coopServer].id; g_CoopView = true; }
    if (g_CoopView && !g_CoopListShowing.exchange(true)) g_CoopListNow = true;
    if (!g_CoopView) g_CoopListShowing = false;
    if (coopQuestion && a.promptButton >= 0) {
        std::lock_guard<std::mutex> lock(g_CoopLock);
        g_CoopAnswer = a.promptButton;
        g_CoopAnswerText = a.promptText;
        g_CoopAnswerFields = a.promptFields;
    }
    if (a.showTerms) g_ShowTermsAgain = true;
    if (a.closeTerms) g_ShowTermsAgain = false;
    if (a.recheckSetup) StartSetupCheck(false);
    if (a.openGameFolder) { const std::filesystem::path root = gameRoot(); if (!root.empty()) OpenInExplorer(root, false); }
    if (a.redownload) {
        std::error_code ec;
        const std::filesystem::path zip = gameRoot() / "NVO" / kGameServers[g_SelectedServer].zipName;
        if (std::filesystem::remove(zip, ec)) AppLog(std::string("Removed ") + kGameServers[g_SelectedServer].zipName + ". The next Join downloads it again.");
        else AppLog(std::string(kGameServers[g_SelectedServer].zipName) + " was not there to remove. The next Join downloads it.");
    }
    if (a.join && view.canJoin) {
        g_State = LauncherState::Processing;
        if (g_CoopView && coopSel) std::thread(CoopLaunchThread, coopSel->id, std::string(), (g_IsTester && g_SelectedServer == 1) ? 1 : 0).detach();
        else std::thread(LaunchGameThread).detach();
    }
    if (g_State == LauncherState::Login && !g_FallNetBusy) {
        if (a.login) StartFallNet(FallNetLoginThread);
        else if (a.signUp) StartFallNet(FallNetSignUpThread);
        else if (a.forgotPassword) StartFallNet(FallNetRecoverThread);
        else if (a.loginSteam) StartFallNet([] { FallNetBrowserLoginThread(true); });
        else if (a.loginDiscord) StartFallNet([] { FallNetBrowserLoginThread(false); });
    }
    if (a.account && g_State == LauncherState::Dashboard && !g_FallNetBusy && !g_LaunchBusy) StartFallNet(FallNetAccountThread);
    if (a.signOut && g_State == LauncherState::Dashboard && !g_FallNetBusy) {
        const std::string session = g_AuthSession.sessionId;
        if (!session.empty()) std::thread([session]() { FallNetCall("logout", { {"session", session} }); }).detach();
        { std::lock_guard<std::mutex> lock(g_CoopLock); g_FallNetName.clear(); }
        ClearSession();
        g_State = LauncherState::Login;
    }
    if (a.chooseFolder && g_State == LauncherState::PathPrompt) {
        std::wstring customWPath = OpenFolderDialog();
        if (!customWPath.empty()) {
            std::filesystem::path chosen(customWPath);
            std::string bad = DescribeBadGameFolder(chosen);
            if (bad.empty()) {
                WritePrivateProfileStringW(L"General", L"FNVRoot", customWPath.c_str(), L".\\NVOPrefs.ini");
                g_PathErrorMessage.clear();
                g_State = LauncherState::Initializing;
                std::thread(StartupThread).detach();
            }
            else {
                g_PathErrorMessage = bad;
                AppLog("Folder refused: " + bad);
            }
        }
    }
    if (!a.setupId.empty() && a.setupButton >= 0) {
        auto it = g_ItemChoices.find(a.setupId);
        if (it != g_ItemChoices.end() && a.setupButton < (int)it->second.size()) DoSetupAction(it->second[a.setupButton].action, a.setupId);
    }
    if (a.promptButton >= 0 && a.promptButton < (int)g_PromptChoices.size()) DoSetupAction(g_PromptChoices[a.promptButton].action, view.prompt.id);
    if (!a.command.empty()) {
        if (a.command == "clear") { std::lock_guard<std::mutex> l(g_LogMutex); g_Logs.clear(); }
        else AppLog("> " + a.command);
    }
}

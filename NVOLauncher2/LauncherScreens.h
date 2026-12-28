#pragma once

#include "ImGui/imgui.h"
#include <string>
#include <vector>

enum class LauncherScreen {
    Boot,
    Terms,
    Folder,
    Login,
    Waiting,
    Dashboard,
    Launching,
    Playing
};

enum class SetupLevel {
    Good,
    Checking,
    Advice,
    Warning,
    Blocking
};

struct SetupItem {
    std::string id;
    SetupLevel level = SetupLevel::Good;
    std::string name;
    std::string status;
    std::string title;
    std::string detail;
    std::vector<std::string> buttons;
};

struct ModRow {
    std::string accountId;
    std::string name;
    std::string kind;
    std::string state;
    std::string reason;
    std::string by;
};

struct PromptField {
    std::string hint;
    bool secret = false;
    std::string value;
};

struct SetupPrompt {
    bool open = false;
    std::string id;
    SetupLevel level = SetupLevel::Advice;
    std::string title;
    std::string body;
    std::vector<std::string> lines;
    std::vector<std::string> buttons;
    std::vector<PromptField> fields;
};

struct ServerRow {
    std::string name;
    std::string tag;
    int players = 0;
    int maxPlayers = 64;
    bool answered = false;
    bool locked = false;
    std::string detail;
};

struct TermsBlock {
    const char* heading;
    const char* body;
};

enum class LauncherPage {
    Play,
    Coop,
    Setup,
    Settings,
    Logs,
    Map,
    Factions,
    Moderation
};

enum class SettingKind {
    Toggle,
    Bar,
    Choice,
    Button
};

struct SettingRow {
    std::string id;
    std::string group;
    std::string label;
    std::string detail;
    SettingKind kind = SettingKind::Toggle;
    int value = 0;
    int minValue = 0;
    int maxValue = 100;
    int step = 10;
    std::string unit;
    std::vector<std::string> choices;
    bool locked = false;
    std::string lockedBecause;
};

struct LauncherView {
    LauncherScreen screen = LauncherScreen::Boot;
    float screenTime = 0.0f;
    float appTime = 0.0f;
    int theme = 0;
    LauncherPage page = LauncherPage::Play;
    std::vector<SettingRow> settings;
    float textScale = 1.0f;
    bool animations = true;
    bool offline = false;
    std::string webProblem;
    bool moderator = false;
    std::vector<ModRow> moderation;
    int selectedMod = -1;
    std::string moderationNote;
    bool moderationBusy = false;

    std::string version;
    std::string operative;
    std::string username;
    std::string waitingFor;
    std::string message;
    std::string gameFolder;

    std::vector<ServerRow> servers;
    int selectedServer = 0;
    std::vector<ServerRow> coop;
    int selectedCoop = -1;
    bool coopView = false;
    std::string coopNote;
    std::string priorityText;
    bool canJoin = false;
    bool serverFull = false;
    std::string joinLabel;
    std::string joinBlockedBecause;

    float progress = 0.0f;
    std::string actionText;
    std::vector<std::string> steps;
    int currentStep = 0;
    std::string tip;
    std::string playingOn;
    int sessionSeconds = 0;

    std::vector<std::string> logs;


    std::string edition;
    ImTextureID editionLogo = ImTextureID();
    ImVec2 editionLogoSize = ImVec2(0, 0);

    std::vector<SetupItem> setup;
    bool setupBusy = false;
    SetupPrompt prompt;

    const TermsBlock* terms = nullptr;
    int termsCount = 0;
    bool termsReadOnly = false;

    ImTextureID splash = ImTextureID();
    ImVec2 splashSize = ImVec2(0, 0);
    ImTextureID banner = ImTextureID();
    ImVec2 bannerSize = ImVec2(0, 0);
};

struct LauncherActions {
    bool join = false;
    bool login = false;
    bool signUp = false;
    bool loginSteam = false;
    bool loginDiscord = false;
    bool forgotPassword = false;
    bool account = false;
    bool chooseFolder = false;
    bool signOut = false;
    bool redownload = false;
    bool openGameFolder = false;
    bool showTerms = false;
    bool closeTerms = false;
    bool quit = false;
    bool minimize = false;
    bool acceptTerms = false;
    bool declineTerms = false;
    bool recheckSetup = false;
    int page = -1;
    std::string setting;
    int settingValue = 0;
    std::string webPage;
    ImVec4 webRect = ImVec4(0, 0, 0, 0);
    bool webInBrowser = false;
    std::string modAction;
    int modPick = -1;
    int server = -1;
    int coopServer = -1;
    int coopView = -1;
    std::string promptText;
    std::vector<std::string> promptFields;
    std::string setupId;
    int setupButton = -1;
    int promptButton = -1;
    std::string command;
};

struct LauncherFonts {
    ImFont* terminal = nullptr;
    ImFont* display = nullptr;
    ImFont* ui = nullptr;
    ImFont* uiSemibold = nullptr;
    ImFont* uiBold = nullptr;
    ImFont* mono = nullptr;
};
extern LauncherFonts g_LauncherFonts;

void DrawLauncher(const LauncherView& view, LauncherActions& out);

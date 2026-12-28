#define NOMINMAX
#include <windows.h>
#include <d3d11.h>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "ImGui/imgui.h"
#include "ImGui/imgui_impl_dx11.h"
#include "LauncherScreens.h"
#include "LauncherTerms.h"
#include "LauncherSettings.h"

void AppLog(const std::string&, bool) {}

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

#pragma comment(lib, "d3d11.lib")

static ID3D11Device* g_dev = nullptr;
static ID3D11DeviceContext* g_ctx = nullptr;

static ImTextureID LoadTex(const char* path, ImVec2* size, bool trim = false)
{
    int iw = 0, ih = 0;
    unsigned char* data = stbi_load(path, &iw, &ih, nullptr, 4);
    if (!data) return ImTextureID();
    int x0 = 0, y0 = 0, x1 = iw, y1 = ih;
    if (trim) {
        x0 = iw; y0 = ih; x1 = 0; y1 = 0;
        for (int y = 0; y < ih; ++y)
            for (int x = 0; x < iw; ++x)
                if (data[(y * iw + x) * 4 + 3] > 8) { x0 = std::min(x0, x); y0 = std::min(y0, y); x1 = std::max(x1, x + 1); y1 = std::max(y1, y + 1); }
        if (x1 <= x0 || y1 <= y0) { stbi_image_free(data); return ImTextureID(); }
    }
    const int w = x1 - x0, h = y1 - y0;
    D3D11_TEXTURE2D_DESC d{};
    d.Width = w; d.Height = h; d.MipLevels = 1; d.ArraySize = 1; d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    d.SampleDesc.Count = 1; d.Usage = D3D11_USAGE_DEFAULT; d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA sd{ data + ((size_t)y0 * iw + x0) * 4, (UINT)iw * 4, 0 };
    ID3D11Texture2D* tex = nullptr;
    g_dev->CreateTexture2D(&d, &sd, &tex);
    ID3D11ShaderResourceView* srv = nullptr;
    g_dev->CreateShaderResourceView(tex, nullptr, &srv);
    tex->Release();
    stbi_image_free(data);
    *size = ImVec2((float)w, (float)h);
    return (ImTextureID)(intptr_t)srv;
}

static ImFont* Font(const std::wstring& path, float size)
{
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) return nullptr;
    char utf8[MAX_PATH * 3];
    WideCharToMultiByte(CP_UTF8, 0, path.c_str(), -1, utf8, sizeof(utf8), nullptr, nullptr);
    return ImGui::GetIO().Fonts->AddFontFromFileTTF(utf8, size);
}

static void Fill(LauncherView& v, std::string scene)
{
    const bool nexus = scene.rfind("nexus_", 0) == 0;
    if (nexus) scene = scene.substr(6);
    v.edition = nexus ? "NEXUS MODS VERSION" : "ORIGINAL VERSION";
    if (scene.size() > 4 && scene.substr(scene.size() - 4) == "+big") {
        scene = scene.substr(0, scene.size() - 4);
        v.textScale = 1.3f;
    }
    if (scene.size() > 4 && scene.substr(scene.size() - 4) == "+mod") {
        scene = scene.substr(0, scene.size() - 4);
        v.moderator = true;
        v.moderation = { { "ACC_1", "Desert_Ranger", "banned", "Banned", "Duplicating caps with two saves", "ModBoss" },
                         { "ACC_2", "Benny_Fan", "timed_out", "Timed out until 07 Dec 18:30", "Spam in global chat", "ModBoss" },
                         { "ACC_3", "Cazador99", "kicked", "Kicked until 16:40", "", "OtherMod" } };
        v.selectedMod = 1;
    }
    if (scene.size() > 8 && scene.substr(scene.size() - 8) == "+offline") {
        scene = scene.substr(0, scene.size() - 8);
        v.offline = true;
    }
    if (scene.size() > 6 && scene.substr(scene.size() - 6) == "+still") {
        scene = scene.substr(0, scene.size() - 6);
        v.animations = false;
    }
    std::string page;
    std::string group;
    const size_t at = scene.find('@');
    if (at != std::string::npos) {
        page = scene.substr(at + 1);
        scene = scene.substr(0, at);
        const size_t colon = page.find(':');
        if (colon != std::string::npos) {
            group = page.substr(colon + 1);
            page = page.substr(0, colon);
        }
    }
    if (page == "coop") v.page = LauncherPage::Coop;
    if (page == "setup") v.page = LauncherPage::Setup;
    if (page == "settings") v.page = LauncherPage::Settings;
    if (page == "logs") v.page = LauncherPage::Logs;
    if (page == "map") v.page = LauncherPage::Map;
    if (page == "factions") v.page = LauncherPage::Factions;
    if (page == "moderation") v.page = LauncherPage::Moderation;
    const std::vector<SettingRow> rows = SettingRows(1, 0);
    for (const SettingRow& r : rows) {
        if (r.group == group) {
            v.settings.push_back(r);
        }
    }
    for (const SettingRow& r : rows) {
        if (r.group != group) {
            v.settings.push_back(r);
        }
    }
    v.sessionSeconds = 754;
    v.version = "v1.18.0";
    v.operative = "7f3c91ab";
    v.gameFolder = "C:\\Games\\Steam\\steamapps\\common\\Fallout New Vegas";
    v.servers = { { "No Gods, No Masters", "MAIN", 23, 64, true }, { "NVO Test Server", "TEST", 3, 16, true } };
    v.selectedServer = 0;
    v.canJoin = true;
    v.joinLabel = "Join server";
    v.logs = {
        "Starting launcher...", "Launcher is up to date (v1.18.0).", "Allowed list: 13 plugin(s) and 2 library name(s) from the server.",
        "Game directory: C:\\Games\\Steam\\steamapps\\common\\Fallout New Vegas", "Loading saved session...", "Validating session...",
        "Login successful.", "Integrity verified. Content pack is secure and up-to-date.",
        "Set aside for this session: ReShade.dll", "Warning: could not write NVO\\server.json; the game will use the public server.",
        "Process frame link closed. Restoring vanilla configuration...", "Put back 3291 files and restored 2 of yours.", "System stand-by ready." };
    v.terms = kTermsAndRules; v.termsCount = kTermsAndRulesCount;
    v.tip = "Tip: NVO automatically syncs dropped items and containers. Share your loot!";
    v.playingOn = "No Gods, No Masters";

    SetupItem x{ "xnvse", SetupLevel::Good, "xNVSE", "6.4.8", "xNVSE 6.4.8 is installed.", "", {} };
    SetupItem g{ "4gb", SetupLevel::Warning, "4GB patch", "Not patched", "Fallout: New Vegas is not 4GB patched.",
        "Without the patch the game can use only 2 GB of memory, and NV:O's content runs out of it. FalloutNVpatch.exe is already in your game folder:\n"
        "C:\\Games\\Steam\\steamapps\\common\\Fallout New Vegas\\FalloutNVpatch.exe\nRun it once with the game closed, then press Check again.",
        { "Run FalloutNVpatch.exe", "Show it in its folder", "Check again" } };
    SetupItem i{ "ini", SetupLevel::Advice, "Fallout.ini", "4 differences", "Your Fallout.ini is not set up the way NV:O is tested.",
        "4 settings differ from NV:O's. Using NV:O's keeps a copy of your file as Fallout.ini.nvo-backup. Resolution and graphics options live in FalloutPrefs.ini and are left alone.",
        { "Use NV:O's settings", "Don't ask again" } };
    SetupItem p{ "prefs", SetupLevel::Good, "Graphics settings", "Found", "FalloutPrefs.ini is there.", "", {} };
    SetupItem l{ "leftovers", SetupLevel::Advice, "Leftover files", "3,280 files", "Files left behind by older versions of the launcher.",
        "3,280 files (1.6 GB) from NV:O's content pack are still in your game folder from earlier sessions.", { "Remove them", "Keep them" } };
    v.setup = { x, g, i, p, l };

    v.steps = { "Checking in with the server", "Sending the last session's logs", "Checking the content pack", "Downloading the content pack",
                "Unpacking", "Installing into the game", "Setting the load order", "Starting the game" };
    v.currentStep = 4;
    v.progress = 0.66f;
    v.actionText = "Expanding compressed architecture payloads...";

    if (scene == "old") {
        v.screen = LauncherScreen::Boot;
        v.prompt.open = true;
        v.prompt.id = "nexus_old_version";
        v.prompt.title = "This is an old launcher version";
        v.prompt.body = "WARNING: This is an old launcher version. Download the new version on Nexus or use the original launcher for automatic updates.";
        v.prompt.lines = { "This launcher: v1.18.0", "Newest: v1.19.0" };
        v.prompt.buttons = { "OK" };
    }
    else if (scene == "pack") {
        v.screen = LauncherScreen::Launching;
        v.currentStep = 3;
        v.progress = 0.25f;
        v.prompt.open = true;
        v.prompt.id = "nexus_pack";
        v.prompt.title = "NV:O needs to download its files";
        v.prompt.body = "This is NV:O's plugin (NVOPh2.dll) and the other mods NV:O is played with, including DLLs that run inside the game. "
                        "They go into your game folder while you play and come back out when the session ends. Nothing is downloaded "
                        "unless you press OK.";
        v.prompt.lines = { "NVO_1.zip, 412 MB", "from https://nvo.newvegasonline.com/downloads" };
        v.prompt.buttons = { "OK", "Cancel" };
    }
    else if (scene == "boot") v.screen = LauncherScreen::Boot;
    else if (scene == "terms") v.screen = LauncherScreen::Terms;
    else if (scene == "termsro") { v.screen = LauncherScreen::Terms; v.termsReadOnly = true; }
    else if (scene == "folder") { v.screen = LauncherScreen::Folder; v.message = "nvse_loader.exe is not in C:\\Games\\Fallout New Vegas. Install xNVSE into the game folder."; }
    else if (scene == "login") { v.screen = LauncherScreen::Login; v.message = "Your session has expired. Please log in again."; }
    else if (scene == "fallnet_login" || scene == "fallnet_signup") {
        v.screen = LauncherScreen::Login;
        v.prompt.open = true;
        v.prompt.level = SetupLevel::Advice;
        if (scene == "fallnet_login") {
            v.prompt.id = "fallnet_login_1";
            v.prompt.title = "Log in to Fall-Net";
            v.prompt.body = "That username and password do not match.";
            v.prompt.fields = { { "Username", false, "JohnDoe123" }, { "Password", true } };
            v.prompt.buttons = { "Log in", "Cancel" };
        }
        else {
            v.prompt.id = "fallnet_signup_0";
            v.prompt.title = "Create a Fall-Net account";
            v.prompt.body = "A username and password are all you need: no Steam or Discord. An email is optional, and only gets a code if you lose your password.";
            v.prompt.fields = { { "Username (3 to 20 letters, numbers or _)" }, { "Password (8 or more characters)", true },
                                { "Password again", true }, { "Email (optional)" } };
            v.prompt.buttons = { "Create account", "Cancel" };
        }
    }
    else if (scene == "waiting") { v.screen = LauncherScreen::Waiting; v.waitingFor = "Discord"; }
    else if (scene == "launching") v.screen = LauncherScreen::Launching;
    else if (scene == "playing") v.screen = LauncherScreen::Playing;
    else {
        v.screen = LauncherScreen::Dashboard;
        if (scene == "prompt") {
            v.prompt.open = true;
            v.prompt.id = "ini";
            v.prompt.level = SetupLevel::Advice;
            v.prompt.title = "Use NV:O's game settings?";
            v.prompt.body = "4 settings in your Fallout.ini are different from the ones NV:O is tested with. NV:O can set them for you and keep a copy of your file as Fallout.ini.nvo-backup.";
            v.prompt.lines = { "[General] bUseThreadedAI is 1, NV:O uses 0", "[General] iNumHWThreads is 2, NV:O does not set it",
                               "[General] uGridsToLoad is 7, NV:O uses 5", "[BackgroundLoad] bBackgroundCellLoads is 0, NV:O uses 1" };
            v.prompt.buttons = { "Use NV:O's settings", "Not now", "Don't ask again" };
        }
        if (scene == "blocked") {
            v.setup[0] = SetupItem{ "xnvse", SetupLevel::Blocking, "xNVSE", "Not installed", "xNVSE is not installed.",
                "NV:O runs on xNVSE, the New Vegas Script Extender. The download page is open in your browser.", { "Open the download page", "Check again" } };
            v.canJoin = false;
            v.joinBlockedBecause = "Install xNVSE first";
        }
        if (scene == "full") { v.servers[0].players = 64; v.canJoin = false; v.serverFull = true; v.priorityText = "Lucky 38 Penthouse priority: 0 of 2 free"; }
        if (scene.rfind("coop", 0) == 0) {
            v.coopView = true;
            v.page = LauncherPage::Coop;
            v.coop = {
                { "Mojave Wasteland Co-op", "CO-OP", 7, 20, true, false, "48 mods, 6.2 GB, NV:O content, by ringo" },
                { "Hardcore Couriers", "CO-OP", 3, 4, true, true, "12 mods, 900 MB, by cass" },
                { "Lucky 38 Lounge", "HOSTED", 11, 20, true, false, "No mods, by mrhouse" },
                { "Brotherhood Outpost", "CO-OP", 1, 40, true, true, "203 mods, 31.4 GB, by veronica" },
                { "Primm Speedrunners", "CO-OP", 0, 4, false, false, "No mods, by sunny" },
            };
            v.selectedCoop = 1;
            v.joinLabel = "Join (it has a password)";
            if (scene == "coop_empty") { v.coop.clear(); v.selectedCoop = -1; v.canJoin = false; v.joinBlockedBecause = "Pick a co-op server"; v.coopNote = "No co-op servers are up right now."; }
            if (scene == "coop_password") {
                v.prompt.open = true;
                v.prompt.id = "coop_password_0";
                v.prompt.level = SetupLevel::Advice;
                v.prompt.title = "Hardcore Couriers has a password";
                v.prompt.body = "The host gives its players a password. Type it to join.";
                v.prompt.buttons = { "Join", "Cancel" };
                v.prompt.fields = { { "Password", true } };
            }
            if (scene == "coop_dlls") {
                v.prompt.open = true;
                v.prompt.id = "coop_dlls_x";
                v.prompt.level = SetupLevel::Advice;
                v.prompt.title = "This server's mods include programs";
                v.prompt.body = "These run inside the game and can do anything the game can. Install them only if you trust cass. They come back out when the session ends.";
                v.prompt.lines = { "NVSE/Plugins/hot_reload.dll", "NVSE/Plugins/someones_tweaks.dll" };
                v.prompt.buttons = { "Install them and join", "Cancel" };
            }
            if (scene == "coop_missing") {
                v.prompt.open = true;
                v.prompt.id = "nexus_coop_missing_14";
                v.prompt.level = SetupLevel::Advice;
                v.prompt.title = "Hardcore Couriers needs 14 files you do not have";
                v.prompt.body = "The Nexus Mods version of the launcher never downloads mods from the host. Get these mods (from Nexus, "
                                "unpacked or installed with Mod Organizer or Vortex) and pick their folder: only files that are exactly "
                                "the host's are used. The original launcher can download them from the host instead.";
                for (int k = 0; k < 14; ++k) v.prompt.lines.push_back("meshes/armor/courier/outfit" + std::to_string(k) + ".nif, " + std::to_string(120 + k * 7) + " KB");
                v.prompt.buttons = { "Pick a folder", "Cancel" };
            }
        }
    }
}

int main(int argc, char** argv)
{
    if (argc < 7) { std::printf("usage: preview theme scene seconds width height out.rgba [mx my] [page]\n"); return 2; }
    const int theme = std::atoi(argv[1]);
    const std::string scene = argv[2];
    const float seconds = (float)std::atof(argv[3]);
    const int width = std::atoi(argv[4]), height = std::atoi(argv[5]);
    const char* out = argv[6];
    const float mx = argc > 8 ? (float)std::atof(argv[7]) : -1000.0f;
    const float my = argc > 8 ? (float)std::atof(argv[8]) : -1000.0f;
    const bool click = argc > 10;
    const float cx = click ? (float)std::atof(argv[9]) : 0.0f;
    const float cy = click ? (float)std::atof(argv[10]) : 0.0f;
    const float clickAt = argc > 11 ? (float)std::atof(argv[11]) : 0.0f;

    D3D_FEATURE_LEVEL fl;
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &g_dev, &fl, &g_ctx))
        && FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &g_dev, &fl, &g_ctx))) {
        std::printf("no device\n");
        return 1;
    }
    D3D11_TEXTURE2D_DESC td{};
    td.Width = width; td.Height = height; td.MipLevels = 1; td.ArraySize = 1; td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1; td.Usage = D3D11_USAGE_DEFAULT; td.BindFlags = D3D11_BIND_RENDER_TARGET;
    ID3D11Texture2D* rt = nullptr;
    g_dev->CreateTexture2D(&td, nullptr, &rt);
    ID3D11RenderTargetView* rtv = nullptr;
    g_dev->CreateRenderTargetView(rt, nullptr, &rtv);

    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = ImVec2((float)width, (float)height);
    io.BackendFlags |= ImGuiBackendFlags_HasMouseCursors;

    wchar_t win[MAX_PATH];
    GetWindowsDirectoryW(win, MAX_PATH);
    const std::wstring fonts = std::wstring(win) + L"\\Fonts\\";
    wchar_t assets[MAX_PATH] = L"";
    GetEnvironmentVariableW(L"NVO_SELFTEST_ASSETS", assets, MAX_PATH);
    const std::wstring rel = std::wstring(assets) + L"\\";
    char assetsUtf8[MAX_PATH * 3];
    WideCharToMultiByte(CP_UTF8, 0, rel.c_str(), -1, assetsUtf8, sizeof(assetsUtf8), nullptr, nullptr);
    g_LauncherFonts.terminal = Font(rel + L"fixedsys.ttf", 16.0f);
    g_LauncherFonts.display = Font(rel + L"Overseer.otf", 24.0f);
    g_LauncherFonts.ui = Font(fonts + L"segoeui.ttf", 18.0f);
    g_LauncherFonts.uiSemibold = Font(fonts + L"seguisb.ttf", 18.0f);
    g_LauncherFonts.uiBold = Font(fonts + L"segoeuib.ttf", 18.0f);
    g_LauncherFonts.mono = Font(fonts + L"consola.ttf", 16.0f);
    if (!g_LauncherFonts.terminal) g_LauncherFonts.terminal = io.Fonts->AddFontDefault();

    ImGui_ImplDX11_Init(g_dev, g_ctx);

    LauncherView v;
    Fill(v, scene);
    v.theme = theme;
    v.splash = LoadTex((std::string(assetsUtf8) + "nvo_thumbnail.png").c_str(), &v.splashSize);
    v.banner = LoadTex((std::string(assetsUtf8) + "nvo_modern_thumbnail.png").c_str(), &v.bannerSize);
    v.editionLogo = LoadTex((std::string(assetsUtf8) + (scene.rfind("nexus_", 0) == 0 ? "nexuslogo.png" : "NVO_Logo_27.png")).c_str(), &v.editionLogoSize, true);

    const float dt = 1.0f / 60.0f;
    const int frames = std::max(1, (int)(seconds / dt));
    for (int f = 0; f < frames; ++f) {
        io.DeltaTime = dt;
        const int clickFrame = (int)(clickAt / (1.0f / 60.0f));
        if (click && f >= clickFrame && f < clickFrame + 4) {
            io.AddMousePosEvent(cx, cy);
            io.AddMouseButtonEvent(0, f == clickFrame + 1);
        }
        else io.AddMousePosEvent(mx, my);
        v.screenTime = f * dt;
        v.appTime = (scene == "boot" ? 0.0f : 30.0f) + f * dt;
        if (!v.animations) {
            v.screenTime = 1000.0f;
            v.appTime = 1000.0f;
        }
        ImGui_ImplDX11_NewFrame();
        ImGui::NewFrame();
        LauncherActions a;
        DrawLauncher(v, a);
        if (a.page >= 0) {
            v.page = (LauncherPage)a.page;
        }
        ImGui::Render();
        const float clear[4] = { 0, 0, 0, 1 };
        g_ctx->OMSetRenderTargets(1, &rtv, nullptr);
        g_ctx->ClearRenderTargetView(rtv, clear);
        D3D11_VIEWPORT vp{ 0, 0, (float)width, (float)height, 0, 1 };
        g_ctx->RSSetViewports(1, &vp);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    }

    D3D11_TEXTURE2D_DESC sdsc = td;
    sdsc.Usage = D3D11_USAGE_STAGING; sdsc.BindFlags = 0; sdsc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ID3D11Texture2D* staging = nullptr;
    g_dev->CreateTexture2D(&sdsc, nullptr, &staging);
    g_ctx->CopyResource(staging, rt);
    D3D11_MAPPED_SUBRESOURCE m{};
    if (FAILED(g_ctx->Map(staging, 0, D3D11_MAP_READ, 0, &m))) { std::printf("map failed\n"); return 1; }
    FILE* f = nullptr;
    fopen_s(&f, out, "wb");
    if (!f) return 1;
    unsigned int dims[2] = { (unsigned)width, (unsigned)height };
    fwrite(dims, sizeof(dims), 1, f);
    for (int y = 0; y < height; ++y) fwrite((const char*)m.pData + (size_t)y * m.RowPitch, 1, (size_t)width * 4, f);
    fclose(f);
    g_ctx->Unmap(staging, 0);
    std::printf("ok\n");
    return 0;
}

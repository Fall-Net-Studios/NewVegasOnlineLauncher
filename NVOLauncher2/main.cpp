#include "SystemUtils.h"
#include "OverlayManager.h"
#include "LauncherUI.h"
#include "LauncherScreens.h"
#include "launcher.h" 
#include "LauncherSettings.h"
#include "resource.h"
#include <shellapi.h>
#include <shlobj.h>
#include <wrl.h>
#include "WebView2.h"

#include "ImGui/imgui.h"
#include "ImGui/imgui_impl_win32.h"
#include "ImGui/imgui_impl_dx11.h"
#include <d3d11.h>
#include <thread>

#include "LauncherVersion.h"

#pragma comment(lib, "d3d11.lib")

static ID3D11Device* g_pd3dDevice = nullptr;
static ID3D11DeviceContext* g_pd3dDeviceContext = nullptr;
static IDXGISwapChain* g_pSwapChain = nullptr;
static ID3D11RenderTargetView* g_mainRenderTargetView = nullptr;
ImFont* g_FontTerminal = nullptr;
ImFont* g_FontModern = nullptr;

HWND g_LauncherWindow = nullptr;

static NOTIFYICONDATAW g_Tray = {};
const UINT kTrayMessage = WM_APP + 1;

void HideToTray()
{
    g_Tray.cbSize = sizeof(g_Tray);
    g_Tray.hWnd = g_LauncherWindow;
    g_Tray.uID = 1;
    g_Tray.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g_Tray.uCallbackMessage = kTrayMessage;
    g_Tray.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_ICON1));
    wcscpy_s(g_Tray.szTip, L"New Vegas: Online");
    Shell_NotifyIconW(NIM_ADD, &g_Tray);
    ShowWindow(g_LauncherWindow, SW_HIDE);
}

void ShowFromTray()
{
    Shell_NotifyIconW(NIM_DELETE, &g_Tray);
    ShowWindow(g_LauncherWindow, SW_SHOW);
    SetForegroundWindow(g_LauncherWindow);
}

static Microsoft::WRL::ComPtr<ICoreWebView2Controller> g_WebController;
static Microsoft::WRL::ComPtr<ICoreWebView2> g_WebView;
static bool g_WebStarting = false;
static std::string g_WebProblem;
static std::wstring g_WebWanted;
static std::wstring g_WebLoaded;
static RECT g_WebRect = {};
static bool g_WebShown = false;
static const wchar_t* kSiteRoot = L"https://ngnm.newvegasonline.com/";

static void PlaceWebPage()
{
    if (!g_WebController) {
        return;
    }
    g_WebController->put_Bounds(g_WebRect);
    g_WebController->put_IsVisible(g_WebShown ? TRUE : FALSE);
    if (g_WebShown && g_WebView && g_WebWanted != g_WebLoaded) {
        g_WebLoaded = g_WebWanted;
        g_WebView->Navigate(g_WebWanted.c_str());
    }
}

static void OpenOutside(const std::wstring& where)
{
    if (where.rfind(L"https://", 0) == 0) {
        ShellExecuteW(nullptr, L"open", where.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }
}

void ShowWebPage(const std::string& url, int x, int y, int w, int h)
{
    g_WebWanted = std::wstring(url.begin(), url.end());
    g_WebRect = { x, y, x + w, y + h };
    g_WebShown = true;
    if (g_WebController) {
        PlaceWebPage();
        return;
    }
    if (g_WebStarting || !g_WebProblem.empty()) {
        return;
    }
    g_WebStarting = true;
    wchar_t localAppData[MAX_PATH] = L"";
    SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, localAppData);
    const std::wstring dataFolder = std::wstring(localAppData) + L"\\NVOLauncher\\WebView2";
    const HRESULT started = CreateCoreWebView2EnvironmentWithOptions(nullptr, dataFolder.c_str(), nullptr,
        Microsoft::WRL::Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
            [](HRESULT result, ICoreWebView2Environment* environment) -> HRESULT {
                if (FAILED(result) || environment == nullptr) {
                    g_WebStarting = false;
                    g_WebProblem = "The website's pages could not open inside the launcher. Open them in your browser instead.";
                    return S_OK;
                }
                environment->CreateCoreWebView2Controller(g_LauncherWindow,
                    Microsoft::WRL::Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                        [](HRESULT result, ICoreWebView2Controller* controller) -> HRESULT {
                            g_WebStarting = false;
                            if (FAILED(result) || controller == nullptr) {
                                g_WebProblem = "The website's pages could not open inside the launcher. Open them in your browser instead.";
                                return S_OK;
                            }
                            g_WebController = controller;
                            g_WebController->get_CoreWebView2(&g_WebView);
                            Microsoft::WRL::ComPtr<ICoreWebView2Controller2> controller2;
                            if (SUCCEEDED(g_WebController.As(&controller2))) {
                                COREWEBVIEW2_COLOR dark = { 255, 11, 12, 14 };
                                controller2->put_DefaultBackgroundColor(dark);
                            }
                            g_WebView->add_NavigationStarting(
                                Microsoft::WRL::Callback<ICoreWebView2NavigationStartingEventHandler>(
                                    [](ICoreWebView2* sender, ICoreWebView2NavigationStartingEventArgs* args) -> HRESULT {
                                        wchar_t* uri = nullptr;
                                        args->get_Uri(&uri);
                                        std::wstring where = L"";
                                        if (uri != nullptr) {
                                            where = uri;
                                        }
                                        CoTaskMemFree(uri);
                                        if (where.rfind(kSiteRoot, 0) != 0) {
                                            args->put_Cancel(TRUE);
                                            OpenOutside(where);
                                        }
                                        return S_OK;
                                    }).Get(), nullptr);
                            g_WebView->add_NewWindowRequested(
                                Microsoft::WRL::Callback<ICoreWebView2NewWindowRequestedEventHandler>(
                                    [](ICoreWebView2* sender, ICoreWebView2NewWindowRequestedEventArgs* args) -> HRESULT {
                                        wchar_t* uri = nullptr;
                                        args->get_Uri(&uri);
                                        std::wstring where = L"";
                                        if (uri != nullptr) {
                                            where = uri;
                                        }
                                        CoTaskMemFree(uri);
                                        args->put_Handled(TRUE);
                                        OpenOutside(where);
                                        return S_OK;
                                    }).Get(), nullptr);
                            PlaceWebPage();
                            return S_OK;
                        }).Get());
                return S_OK;
            }).Get());
    if (FAILED(started)) {
        g_WebStarting = false;
        g_WebProblem = "The map and factions pages need Microsoft Edge WebView2, which this PC does not have. Open them in your browser instead.";
    }
}

void HideWebPage()
{
    g_WebShown = false;
    if (g_WebController) {
        g_WebController->put_IsVisible(FALSE);
    }
}

std::string WebPageProblem()
{
    return g_WebProblem;
}

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);
LRESULT WINAPI WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam)) return true;
    if (msg == WM_DESTROY) { PostQuitMessage(0); return 0; }
    if (msg == kTrayMessage) {
        const UINT what = LOWORD(lParam);
        if (what == WM_LBUTTONUP || what == WM_LBUTTONDBLCLK) {
            ShowFromTray();
        }
        if (what == WM_RBUTTONUP || what == WM_CONTEXTMENU) {
            HMENU menu = CreatePopupMenu();
            AppendMenuW(menu, MF_STRING, 1, L"Open New Vegas: Online");
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(menu, MF_STRING, 2, L"Exit");
            POINT at;
            GetCursorPos(&at);
            SetForegroundWindow(hWnd);
            const int picked = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON, at.x, at.y, 0, hWnd, nullptr);
            DestroyMenu(menu);
            if (picked == 1) {
                ShowFromTray();
            }
            if (picked == 2) {
                Shell_NotifyIconW(NIM_DELETE, &g_Tray);
                PostQuitMessage(0);
            }
        }
        return 0;
    }
    return DefWindowProc(hWnd, msg, wParam, lParam);
}

bool CreateDeviceD3D(HWND hWnd) {
    DXGI_SWAP_CHAIN_DESC sd;
    ZeroMemory(&sd, sizeof(sd));
    sd.BufferCount = 2;
    sd.BufferDesc.Width = 0;
    sd.BufferDesc.Height = 0;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferDesc.RefreshRate.Numerator = 60;
    sd.BufferDesc.RefreshRate.Denominator = 1;
    sd.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hWnd;
    sd.SampleDesc.Count = 1;
    sd.SampleDesc.Quality = 0;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    const D3D_FEATURE_LEVEL featureLevelArray[2] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0 };
    D3D_FEATURE_LEVEL featureLevel;

    if (D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, featureLevelArray, 2, D3D11_SDK_VERSION, &sd, &g_pSwapChain, &g_pd3dDevice, &featureLevel, &g_pd3dDeviceContext) != S_OK) {
        return false;
    }

    ID3D11Texture2D* pBackBuffer;
    g_pSwapChain->GetBuffer(0, IID_PPV_ARGS(&pBackBuffer));
    g_pd3dDevice->CreateRenderTargetView(pBackBuffer, nullptr, &g_mainRenderTargetView);
    pBackBuffer->Release();

    return true;
}

void CleanupDeviceD3D() {
    if (g_mainRenderTargetView) { g_mainRenderTargetView->Release(); g_mainRenderTargetView = nullptr; }
    if (g_pSwapChain) { g_pSwapChain->Release(); g_pSwapChain = nullptr; }
    if (g_pd3dDeviceContext) { g_pd3dDeviceContext->Release(); g_pd3dDeviceContext = nullptr; }
    if (g_pd3dDevice) { g_pd3dDevice->Release(); g_pd3dDevice = nullptr; }
}

#define _CRT_SECURE_NO_WARNINGS
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

ID3D11ShaderResourceView* g_ThumbnailTexture = nullptr;
int g_ThumbWidth = 0;
int g_ThumbHeight = 0;

ID3D11ShaderResourceView* g_ModernThumbnailTexture = nullptr;
int g_ModernThumbWidth = 0;
int g_ModernThumbHeight = 0;

ID3D11ShaderResourceView* g_EditionLogoTexture = nullptr;
int g_EditionLogoWidth = 0;
int g_EditionLogoHeight = 0;

bool LoadTextureFromFile(const char* filename, ID3D11ShaderResourceView** out_srv, int* out_width, int* out_height, bool trim = false) {
    int image_width = 0;
    int image_height = 0;
    unsigned char* image_data = stbi_load(filename, &image_width, &image_height, NULL, 4);
    if (image_data == NULL) return false;

    int x0 = 0, y0 = 0, x1 = image_width, y1 = image_height;
    if (trim) {
        x0 = image_width; y0 = image_height; x1 = 0; y1 = 0;
        for (int y = 0; y < image_height; ++y)
            for (int x = 0; x < image_width; ++x)
                if (image_data[(y * image_width + x) * 4 + 3] > 8) {
                    x0 = (std::min)(x0, x); y0 = (std::min)(y0, y);
                    x1 = (std::max)(x1, x + 1); y1 = (std::max)(y1, y + 1);
                }
        if (x1 <= x0 || y1 <= y0) { stbi_image_free(image_data); return false; }
    }

    D3D11_TEXTURE2D_DESC desc;
    ZeroMemory(&desc, sizeof(desc));
    desc.Width = x1 - x0;
    desc.Height = y1 - y0;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    desc.CPUAccessFlags = 0;

    ID3D11Texture2D* pTexture = NULL;
    D3D11_SUBRESOURCE_DATA subResource;
    subResource.pSysMem = image_data + ((size_t)y0 * image_width + x0) * 4;
    subResource.SysMemPitch = image_width * 4;
    subResource.SysMemSlicePitch = 0;
    g_pd3dDevice->CreateTexture2D(&desc, &subResource, &pTexture);

    D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc;
    ZeroMemory(&srvDesc, sizeof(srvDesc));
    srvDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Texture2D.MipLevels = desc.MipLevels;
    srvDesc.Texture2D.MostDetailedMip = 0;
    g_pd3dDevice->CreateShaderResourceView(pTexture, &srvDesc, out_srv);
    pTexture->Release();

    *out_width = (int)desc.Width;
    *out_height = (int)desc.Height;
    stbi_image_free(image_data);
    return true;
}

int main() {

    if (HMODULE user32 = GetModuleHandleW(L"user32.dll")) {
        using SetContext = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
        if (auto set = reinterpret_cast<SetContext>(GetProcAddress(user32, "SetProcessDpiAwarenessContext")))
            set(reinterpret_cast<DPI_AWARENESS_CONTEXT>(-4));
        else
            SetProcessDPIAware();
    }

    {
        wchar_t self[MAX_PATH];
        if (GetModuleFileNameW(nullptr, self, MAX_PATH))
            SetCurrentDirectoryW(std::filesystem::path(self).parent_path().c_str());
    }

    HANDLE single = CreateMutexW(nullptr, TRUE, L"Local\\NVOLauncher.SingleInstance");
    if (single && GetLastError() == ERROR_ALREADY_EXISTS) {
        const DWORD waited = WaitForSingleObject(single, 8000);
        if (waited != WAIT_OBJECT_0 && waited != WAIT_ABANDONED) {
            if (HWND other = FindWindowW(L"NVO_Launcher", nullptr)) {
                ShowWindow(other, SW_RESTORE);
                SetForegroundWindow(other);
            }
            return 0;
        }
    }

    InitializeOverlayLocks();
    std::thread(overlayLoop).detach();
    std::thread(pingLoop).detach();

    int screenWidth = GetSystemMetrics(SM_CXSCREEN);
    int screenHeight = GetSystemMetrics(SM_CYSCREEN);

    WNDCLASSEXW wc = { sizeof(wc), CS_CLASSDC, WndProc, 0L, 0L, GetModuleHandle(nullptr), nullptr, nullptr, nullptr, nullptr, L"NVO_Launcher", nullptr };
    ::RegisterClassExW(&wc);

    HWND hwnd = ::CreateWindowExW(0, wc.lpszClassName, L"Robco Industries: New Vegas Online", WS_POPUP | WS_VISIBLE, 0, 0, screenWidth, screenHeight, nullptr, nullptr, wc.hInstance, nullptr);
    SetWindowLongPtrW(hwnd, GWL_STYLE, GetWindowLongPtrW(hwnd, GWL_STYLE) | WS_CLIPCHILDREN);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    if (!CreateDeviceD3D(hwnd)) {
        CleanupDeviceD3D();
        ::UnregisterClassW(wc.lpszClassName, wc.hInstance);
        return 1;
    }

    ::ShowWindow(hwnd, SW_SHOWDEFAULT);
    ::UpdateWindow(hwnd);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO(); (void)io;

    ImGui::StyleColorsDark();

    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowRounding = 0.0f;
    style.ChildRounding = 0.0f;
    style.FrameRounding = 0.0f;
    style.PopupRounding = 0.0f;
    style.ScrollbarRounding = 0.0f;
    style.GrabRounding = 0.0f;
    style.TabRounding = 0.0f;

    style.FrameBorderSize = 1.0f;
    style.WindowBorderSize = 1.0f;

    style.ItemSpacing = ImVec2(8.0f, 12.0f);
    style.ItemInnerSpacing = ImVec2(8.0f, 6.0f);
    style.WindowPadding = ImVec2(16.0f, 16.0f);

    ImVec4 termBlack = ImVec4(0.02f, 0.02f, 0.02f, 1.0f);
    ImVec4 termGreen = ImVec4(0.12f, 0.75f, 0.22f, 1.0f);
    ImVec4 termDarkBg = ImVec4(0.03f, 0.12f, 0.04f, 1.0f);
    ImVec4 termHoverBg = ImVec4(0.05f, 0.25f, 0.08f, 1.0f);
    ImVec4 termBorder = ImVec4(0.20f, 0.50f, 0.20f, 0.5f);

    style.Colors[ImGuiCol_WindowBg] = termBlack;
    style.Colors[ImGuiCol_ChildBg] = termBlack;
    style.Colors[ImGuiCol_PopupBg] = termBlack;

    style.Colors[ImGuiCol_Text] = termGreen;
    style.Colors[ImGuiCol_TextDisabled] = ImVec4(0.05f, 0.35f, 0.10f, 1.0f);

    style.Colors[ImGuiCol_Border] = termBorder;
    style.Colors[ImGuiCol_Separator] = termBorder;

    style.Colors[ImGuiCol_Button] = termDarkBg;
    style.Colors[ImGuiCol_ButtonHovered] = termHoverBg;
    style.Colors[ImGuiCol_ButtonActive] = termBorder;

    style.Colors[ImGuiCol_FrameBg] = termDarkBg;
    style.Colors[ImGuiCol_FrameBgHovered] = termHoverBg;
    style.Colors[ImGuiCol_FrameBgActive] = termDarkBg;

    style.Colors[ImGuiCol_Header] = termDarkBg;
    style.Colors[ImGuiCol_HeaderHovered] = termHoverBg;
    style.Colors[ImGuiCol_HeaderActive] = ImVec4(0.08f, 0.35f, 0.12f, 1.0f);

    auto font = [&](const std::wstring& path, float size) -> ImFont* {
        if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) return nullptr;
        char utf8[MAX_PATH * 3];
        if (!WideCharToMultiByte(CP_UTF8, 0, path.c_str(), -1, utf8, sizeof(utf8), nullptr, nullptr)) return nullptr;
        return io.Fonts->AddFontFromFileTTF(utf8, size);
    };
    wchar_t windowsDir[MAX_PATH] = L"C:\\Windows";
    GetWindowsDirectoryW(windowsDir, MAX_PATH);
    const std::wstring systemFonts = std::wstring(windowsDir) + L"\\Fonts\\";

    g_FontTerminal = font(L"fixedsys.ttf", 16.0f);
    if (!g_FontTerminal) g_FontTerminal = io.Fonts->AddFontDefault();
    g_FontModern = font(L"overseer.otf", 24.0f);

    g_LauncherFonts.terminal = g_FontTerminal;
    g_LauncherFonts.display = g_FontModern;
    g_LauncherFonts.ui = font(systemFonts + L"segoeui.ttf", 18.0f);
    g_LauncherFonts.uiSemibold = font(systemFonts + L"seguisb.ttf", 18.0f);
    g_LauncherFonts.uiBold = font(systemFonts + L"segoeuib.ttf", 18.0f);
    g_LauncherFonts.mono = font(systemFonts + L"consola.ttf", 16.0f);

    ImGui_ImplWin32_Init(hwnd);
    ImGui_ImplDX11_Init(g_pd3dDevice, g_pd3dDeviceContext);
    g_LauncherWindow = hwnd;

    char exePath[MAX_PATH];
    GetModuleFileNameA(NULL, exePath, MAX_PATH);
    std::filesystem::path exeDir = std::filesystem::path(exePath).parent_path();

    std::string thumbPath = (exeDir / "nvo_thumbnail.png").string();
    std::string modernThumbPath = (exeDir / "nvo_modern_thumbnail.png").string();

    bool ret = LoadTextureFromFile(thumbPath.c_str(), &g_ThumbnailTexture, &g_ThumbWidth, &g_ThumbHeight);
    if (!ret) g_ThumbnailTexture = nullptr;

    bool retMod = LoadTextureFromFile(modernThumbPath.c_str(), &g_ModernThumbnailTexture, &g_ModernThumbWidth, &g_ModernThumbHeight);
    if (!retMod) g_ModernThumbnailTexture = nullptr;

    if (!LoadTextureFromFile((exeDir / NVO_EDITION_LOGO).string().c_str(), &g_EditionLogoTexture, &g_EditionLogoWidth, &g_EditionLogoHeight, true))
        g_EditionLogoTexture = nullptr;

    LoadLauncherSettings();

    bool done = false;
    while (!done) {
        MSG msg;
        while (::PeekMessage(&msg, nullptr, 0U, 0U, PM_REMOVE)) {
            ::TranslateMessage(&msg);
            ::DispatchMessage(&msg);
            if (msg.message == WM_QUIT) done = true;
        }
        if (done) break;

        if (!IsWindowVisible(hwnd)) {
            Sleep(50);
        }
        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        RenderLauncherUI();

        ImGui::Render();
        const float clear_color[4] = { 0.05f, 0.05f, 0.05f, 1.0f };
        g_pd3dDeviceContext->OMSetRenderTargets(1, &g_mainRenderTargetView, nullptr);
        g_pd3dDeviceContext->ClearRenderTargetView(g_mainRenderTargetView, clear_color);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        g_pSwapChain->Present(1, 0);
    }

    g_overlayRunning.store(false);
    g_pingRunning.store(false);
    CleanupOverlayLocks();

    if (g_EditionLogoTexture) {
        g_EditionLogoTexture->Release();
        g_EditionLogoTexture = nullptr;
    }
    if (g_ThumbnailTexture) {
        g_ThumbnailTexture->Release();
        g_ThumbnailTexture = nullptr;
    }
    if (g_ModernThumbnailTexture) {
        g_ModernThumbnailTexture->Release();
        g_ModernThumbnailTexture = nullptr;
    }

    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();

    CleanupDeviceD3D();

    ::DestroyWindow(hwnd);
    ::UnregisterClassW(wc.lpszClassName, wc.hInstance);

    return 0;
}
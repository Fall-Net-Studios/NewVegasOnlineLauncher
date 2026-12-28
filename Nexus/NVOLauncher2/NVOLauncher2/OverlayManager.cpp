#include "OverlayManager.h"
#include "launcher.h"

#include <thread>
#include <chrono>

std::atomic<bool> g_pingRunning{ false };
std::atomic<bool> g_overlayRunning{ false };
std::atomic<DWORD> g_gamePid{ 0 };

static CRITICAL_SECTION g_overlayLock;
static std::wstring g_overlayText = L"Ping: -- ms";
static HWND g_overlayWnd = nullptr;

void InitializeOverlayLocks() {
    InitializeCriticalSection(&g_overlayLock);
}

void CleanupOverlayLocks() {
    DeleteCriticalSection(&g_overlayLock);
}

void setOverlayText(const std::wstring& text) {
    EnterCriticalSection(&g_overlayLock);
    g_overlayText = text;
    LeaveCriticalSection(&g_overlayLock);

    if (g_overlayWnd) {
        InvalidateRect(g_overlayWnd, nullptr, TRUE);
    }
}

struct EnumWindowData {
    DWORD pid;
    HWND hwnd;
};

BOOL CALLBACK EnumWindowsProc(HWND hwnd, LPARAM lParam) {
    EnumWindowData* data = reinterpret_cast<EnumWindowData*>(lParam);

    DWORD windowPid = 0;
    GetWindowThreadProcessId(hwnd, &windowPid);

    if (windowPid != data->pid) return TRUE;
    if (!IsWindowVisible(hwnd)) return TRUE;
    if (GetWindow(hwnd, GW_OWNER) != nullptr) return TRUE;

    LONG style = GetWindowLongW(hwnd, GWL_STYLE);
    if (!(style & WS_VISIBLE)) return TRUE;

    data->hwnd = hwnd;
    return FALSE;
}

HWND FindMainWindowByPid(DWORD pid) {
    EnumWindowData data{};
    data.pid = pid;
    data.hwnd = nullptr;
    EnumWindows(EnumWindowsProc, reinterpret_cast<LPARAM>(&data));
    return data.hwnd;
}

LRESULT CALLBACK OverlayProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_NCHITTEST:
        return HTTRANSPARENT;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
    {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);

        RECT client{};
        GetClientRect(hwnd, &client);

        HBRUSH bg = CreateSolidBrush(RGB(0, 0, 0));
        FillRect(hdc, &client, bg);
        DeleteObject(bg);

        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, RGB(255, 255, 255));

        HFONT font = CreateFontW(24, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Arial");

        HFONT oldFont = static_cast<HFONT>(SelectObject(hdc, font));

        std::wstring textCopy;
        EnterCriticalSection(&g_overlayLock);
        textCopy = g_overlayText;
        LeaveCriticalSection(&g_overlayLock);

        RECT textRect{ 12, 12, 500, 60 };
        DrawTextW(hdc, textCopy.c_str(), -1, &textRect, DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOCLIP);

        SelectObject(hdc, oldFont);
        DeleteObject(font);
        EndPaint(hwnd, &ps);
        return 0;
    }
    default:
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

void overlayLoop() {
    HINSTANCE hInstance = GetModuleHandleW(nullptr);

    WNDCLASSW wc{};
    wc.lpfnWndProc = OverlayProc;
    wc.hInstance = hInstance;
    wc.lpszClassName = L"NVOOverlayWindowClass";
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);

    RegisterClassW(&wc);

    g_overlayWnd = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        wc.lpszClassName, L"NVOOverlay", WS_POPUP,
        0, 0, 300, 100, nullptr, nullptr, hInstance, nullptr
    );

    if (!g_overlayWnd) return;

    SetLayeredWindowAttributes(g_overlayWnd, RGB(0, 0, 0), 255, LWA_COLORKEY);
    ShowWindow(g_overlayWnd, SW_HIDE);
    UpdateWindow(g_overlayWnd);

    MSG msg{};
    while (g_overlayRunning.load()) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }

        DWORD pid = g_gamePid.load();
        if (pid != 0) {
            HWND gameWnd = FindMainWindowByPid(pid);
            if (gameWnd) {
                RECT rc{};
                if (GetWindowRect(gameWnd, &rc)) {
                    SetWindowPos(g_overlayWnd, HWND_TOPMOST, rc.left, rc.top,
                        rc.right - rc.left, rc.bottom - rc.top,
                        SWP_NOACTIVATE | SWP_SHOWWINDOW);
                }
            }
            else {
                ShowWindow(g_overlayWnd, SW_HIDE);
            }
        }
        else {
            ShowWindow(g_overlayWnd, SW_HIDE);
        }

        Sleep(16);
    }

    if (g_overlayWnd) {
        DestroyWindow(g_overlayWnd);
        g_overlayWnd = nullptr;
    }
    UnregisterClassW(wc.lpszClassName, hInstance);
}

void pingLoop() {
    while (g_pingRunning.load()) {
        double ping = measurePingMs(BASE_URL + "/health");
        if (ping >= 0.0) {
            setOverlayText(L"Ping: " + std::to_wstring(static_cast<int>(ping + 0.5)) + L" ms");
        }
        else {
            setOverlayText(L"Ping: -- ms");
        }
        std::this_thread::sleep_for(std::chrono::seconds(1));
    }
}
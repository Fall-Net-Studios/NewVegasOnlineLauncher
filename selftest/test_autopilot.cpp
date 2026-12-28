#define NOMINMAX
#include <windows.h>
#include <d3d11.h>
#include <cstdio>
#include <cstdlib>
#include <string>
#include "LauncherScreens.h"
#include "ImGui/imgui.h"

void AppLog(const std::string& message, bool debugOnly);

static std::string g_Capture;
static std::string Plan()
{
    char buf[32] = "";
    GetEnvironmentVariableA("NVO_TEST_PLAN", buf, sizeof(buf));
    return buf;
}

static int ButtonCalled(const SetupPrompt& p, const char* label)
{
    for (size_t i = 0; i < p.buttons.size(); ++i) if (p.buttons[i] == label) return (int)i;
    return -1;
}

void TestAutopilot(const LauncherView& v, LauncherActions& a)
{
    static const std::string plan = Plan();
    static bool sawPlaying = false, joined = false, captured[8] = {};
    static double dashboardSince = -1.0, joinedAt = 0.0;
    const double now = ImGui::GetTime();
    if (now > 150.0) { AppLog("[TEST] gave up waiting", false); a.quit = true; return; }

    if (v.screen == LauncherScreen::Terms && !v.termsReadOnly) {
        if (!captured[0] && v.screenTime > 1.0f) { captured[0] = true; g_Capture = plan + "_terms"; return; }
        if (v.screenTime > 1.2f) { AppLog("[TEST] accepting the terms", false); a.acceptTerms = true; }
        return;
    }
    if (v.prompt.open) {
        if (v.screenTime < 0.5f) return;
        static std::string lastPrompt;
        static double promptSince = 0.0;
        if (lastPrompt != v.prompt.id) { lastPrompt = v.prompt.id; promptSince = now; }
        if (now - promptSince < 0.8) return;
        if (v.prompt.id == "ini" && !captured[1]) { captured[1] = true; g_Capture = plan + "_prompt_ini"; return; }
        int b = -1;
        if (v.prompt.id.rfind("fallnet_login", 0) == 0) {
            a.promptFields = { "JohnDoe123", "correct horse" };
            a.promptText = a.promptFields[0];
            AppLog("[TEST] prompt " + v.prompt.id + " -> Log in", false);
            a.promptButton = 0;
            return;
        }
        if (v.prompt.id.rfind("coop_password", 0) == 0) {
            a.promptText = v.prompt.id == "coop_password_0" ? "wrong" : "hunter2";
            AppLog("[TEST] prompt " + v.prompt.id + " -> Join", false);
            a.promptButton = 0;
            return;
        }
        if (v.prompt.id.rfind("coop_dlls", 0) == 0) b = ButtonCalled(v.prompt, "Install them and join");
        else if (v.prompt.id == "ini") b = ButtonCalled(v.prompt, "Use NV:O's settings");
        else if (v.prompt.id == "leftovers") b = ButtonCalled(v.prompt, "Remove them");
        else if (v.prompt.id == "coop_failed") b = ButtonCalled(v.prompt, "OK");
        else if (v.prompt.id == "coop_own_mods") b = ButtonCalled(v.prompt, "Download them all");
        else if (v.prompt.id == "coop_downloaded") b = ButtonCalled(v.prompt, "Join");
        else if (v.prompt.id == "coop_waiting") b = ButtonCalled(v.prompt, "Stop");
        else b = ButtonCalled(v.prompt, "Later");
        AppLog("[TEST] prompt " + v.prompt.id + " -> " + (b >= 0 ? v.prompt.buttons[b] : std::string("?")), false);
        a.promptButton = b;
        return;
    }
    if (plan == "s7" && v.screen == LauncherScreen::Login) {
        static bool pressed = false;
        if (!pressed && v.screenTime > 2.0f) { pressed = true; AppLog("[TEST] pressing Log in", false); a.login = true; }
        return;
    }
    if (v.screen == LauncherScreen::Playing) {
        sawPlaying = true;
        if (!captured[3] && v.screenTime > 1.0f) { captured[3] = true; g_Capture = plan + "_playing"; }
        return;
    }
    if (v.screen != LauncherScreen::Dashboard) { dashboardSince = -1.0; return; }
    if (dashboardSince < 0) dashboardSince = now;
    if (now - dashboardSince < 2.0 || v.setupBusy) return;

    if (plan == "s3" || plan == "s0" || plan == "s7") {
        if (!captured[4]) { captured[4] = true; g_Capture = plan + "_dashboard"; return; }
        AppLog("[TEST] leaving after the startup", false);
        a.quit = true;
        return;
    }
    if ((plan == "s4" || plan == "s5" || plan == "s5b" || plan == "s6") && !joined) {
        if (!v.coopView) { a.coopView = 1; return; }
        if (v.coop.empty()) return;
        if (v.selectedCoop != 0) { a.coopServer = 0; return; }
        if (!captured[5]) { captured[5] = true; g_Capture = plan + "_coop"; return; }
    }
    if (!joined) {
        if (!captured[2]) { captured[2] = true; g_Capture = plan + "_dashboard"; return; }
        if (!v.canJoin) return;
        AppLog("[TEST] pressing Join", false);
        joined = true;
        joinedAt = now;
        a.join = true;
        return;
    }
    if (plan == "s6" && v.canJoin && now - joinedAt > 3.0) {
        AppLog("[TEST] join refused, leaving", false);
        a.quit = true;
        return;
    }
    if (sawPlaying && v.canJoin) {
        AppLog("[TEST] session over, leaving", false);
        a.quit = true;
    }
}

void TestCapture(ID3D11Device* dev, ID3D11DeviceContext* ctx, IDXGISwapChain* chain)
{
    if (g_Capture.empty()) return;
    const std::string name = g_Capture;
    g_Capture.clear();
    ID3D11Texture2D* back = nullptr;
    if (FAILED(chain->GetBuffer(0, IID_PPV_ARGS(&back)))) return;
    D3D11_TEXTURE2D_DESC d;
    back->GetDesc(&d);
    d.Usage = D3D11_USAGE_STAGING; d.BindFlags = 0; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ; d.MiscFlags = 0;
    ID3D11Texture2D* staging = nullptr;
    if (SUCCEEDED(dev->CreateTexture2D(&d, nullptr, &staging))) {
        ctx->CopyResource(staging, back);
        D3D11_MAPPED_SUBRESOURCE m{};
        if (SUCCEEDED(ctx->Map(staging, 0, D3D11_MAP_READ, 0, &m))) {
            FILE* f = nullptr;
            fopen_s(&f, (name + ".rgba").c_str(), "wb");
            if (f) {
                unsigned int dims[2] = { d.Width, d.Height };
                fwrite(dims, sizeof(dims), 1, f);
                for (UINT y = 0; y < d.Height; ++y) fwrite((const char*)m.pData + (size_t)y * m.RowPitch, 1, (size_t)d.Width * 4, f);
                fclose(f);
            }
            ctx->Unmap(staging, 0);
        }
        staging->Release();
    }
    back->Release();
}

HRESULT TestLocalAppData(char* out)
{
    return GetEnvironmentVariableA("NVO_TEST_APPDATA", out, MAX_PATH) ? S_OK : E_FAIL;
}

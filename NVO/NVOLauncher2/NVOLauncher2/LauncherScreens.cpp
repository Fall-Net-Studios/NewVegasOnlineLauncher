#define IMGUI_DEFINE_MATH_OPERATORS
#include "LauncherScreens.h"
#include "ImGui/imgui_internal.h"

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>
#include <unordered_map>
#include <vector>

LauncherFonts g_LauncherFonts;

namespace {

const float kPi = 3.14159265f;

float S = 1.0f;
ImVec2 W(1920, 1080);
float T = 0.0f;
float DT = 1.0f / 60.0f;
const LauncherView* V = nullptr;
LauncherActions* A = nullptr;

float Clamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }
float Smooth(float v) { v = Clamp01(v); return v * v * (3.0f - 2.0f * v); }
float EaseOut(float v) { v = Clamp01(v); const float i = 1.0f - v; return 1.0f - i * i * i; }
float Wave(float speed) { return 0.5f + 0.5f * std::sin(T * speed); }
float Px(float v) { return std::floor(v * S + 0.5f); }

ImVec4 Hex(unsigned rgb, float a = 1.0f)
{
    return ImVec4(((rgb >> 16) & 255) / 255.0f, ((rgb >> 8) & 255) / 255.0f, (rgb & 255) / 255.0f, a);
}
ImVec4 Mix(const ImVec4& a, const ImVec4& b, float t)
{
    return ImVec4(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t);
}
ImU32 C(const ImVec4& c, float alpha = 1.0f)
{
    return ImGui::ColorConvertFloat4ToU32(ImVec4(c.x, c.y, c.z, Clamp01(c.w * alpha)));
}

ImGuiID Key(const char* s)
{
    ImGuiID h = 2166136261u;
    for (; *s; ++s) { h ^= (unsigned char)*s; h *= 16777619u; }
    return h;
}

float Follow(ImGuiID id, float target, float speed = 14.0f)
{
    if (!V->animations) {
        return target;
    }
    static std::unordered_map<ImGuiID, float> values;
    auto it = values.find(id);
    if (it == values.end()) { values[id] = target; return target; }
    const float k = 1.0f - std::exp(-speed * DT);
    it->second += (target - it->second) * k;
    if (std::fabs(target - it->second) < 0.0005f) it->second = target;
    return it->second;
}
float Follow(const char* key, float target, float speed = 14.0f) { return Follow(Key(key), target, speed); }

float SinceChanged(const char* key, const std::string& value)
{
    if (!V->animations) {
        return 1000.0f;
    }
    struct Seen { std::string value; float at; };
    static std::unordered_map<ImGuiID, Seen> seen;
    Seen& s = seen[Key(key)];
    if (s.value != value || s.at == 0.0f) { s.value = value; s.at = T + 0.0001f; }
    return T - s.at;
}

std::string Upper(std::string s)
{
    for (char& c : s) c = (char)std::toupper((unsigned char)c);
    return s;
}

ImFont* Pick(ImFont* f) { return f ? f : ImGui::GetFont(); }

ImVec2 Measure(ImFont* f, float px, const char* s, float wrap = 0.0f)
{
    return Pick(f)->CalcTextSizeA(px * V->textScale, FLT_MAX, wrap, s);
}
ImVec2 Measure(ImFont* f, float px, const std::string& s, float wrap = 0.0f) { return Measure(f, px, s.c_str(), wrap); }

void Text(ImDrawList* dl, ImFont* f, float px, ImVec2 p, ImU32 col, const char* s, float wrap = 0.0f)
{
    dl->AddText(Pick(f), px * V->textScale, ImFloor(p), col, s, nullptr, wrap);
}
void Text(ImDrawList* dl, ImFont* f, float px, ImVec2 p, ImU32 col, const std::string& s, float wrap = 0.0f)
{
    Text(dl, f, px, p, col, s.c_str(), wrap);
}
void TextRight(ImDrawList* dl, ImFont* f, float px, ImVec2 rightTop, ImU32 col, const std::string& s)
{
    Text(dl, f, px, ImVec2(rightTop.x - Measure(f, px, s).x, rightTop.y), col, s);
}
void TextCentre(ImDrawList* dl, ImFont* f, float px, ImVec2 centreTop, ImU32 col, const std::string& s, float wrap = 0.0f)
{
    if (wrap <= 0.0f) {
        Text(dl, f, px, ImVec2(centreTop.x - Measure(f, px, s).x * 0.5f, centreTop.y), col, s);
        return;
    }
    ImFont* font = Pick(f);
    const char* p = s.c_str();
    const char* end = p + s.size();
    float y = centreTop.y;
    while (p < end) {
        const char* lineEnd = font->CalcWordWrapPosition(px * V->textScale, p, end, wrap);
        if (lineEnd == p) lineEnd = p + 1;
        std::string line(p, lineEnd);
        while (!line.empty() && (line.back() == ' ' || line.back() == '\n')) line.pop_back();
        Text(dl, f, px, ImVec2(centreTop.x - Measure(f, px, line).x * 0.5f, y), col, line);
        y += px * V->textScale * 1.25f;
        p = lineEnd;
        while (p < end && (*p == ' ' || *p == '\n')) ++p;
    }
}

float EditionLogo(ImDrawList* dl, ImVec2 p, float h)
{
    if (!V->editionLogo || V->editionLogoSize.y <= 0) return 0.0f;
    const float w = std::floor(h * V->editionLogoSize.x / V->editionLogoSize.y);
    if (dl) dl->AddImage((ImTextureRef)V->editionLogo, p, p + ImVec2(w, h));
    return w;
}

struct Hit {
    bool hovered = false;
    bool held = false;
    bool pressed = false;
    bool doubleClicked = false;
    float hover = 0.0f;
    float down = 0.0f;
};

Hit Press(const char* key, ImVec2 p, ImVec2 size, bool enabled = true)
{
    Hit h;
    size = ImMax(size, ImVec2(1, 1));
    ImGui::SetCursorScreenPos(p);
    ImGui::PushID(key);
    if (enabled) {
        h.pressed = ImGui::InvisibleButton("##press", size);
        h.hovered = ImGui::IsItemHovered();
        h.held = ImGui::IsItemActive();
        h.doubleClicked = h.hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
    }
    else {
        ImGui::Dummy(size);
    }
    ImGui::PopID();
    const ImGuiID id = Key(key);
    h.hover = Follow(id, h.hovered ? 1.0f : 0.0f, 18.0f);
    h.down = Follow(id ^ 0x5bd1e995u, h.held ? 1.0f : 0.0f, 30.0f);
    if (h.hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    return h;
}

void BeginScroll(const char* key, ImVec2 p, ImVec2 size, ImVec4 grab, float bar, ImVec4 track = ImVec4(0, 0, 0, 0), float rounding = -1.0f)
{
    ImGui::SetCursorScreenPos(p);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_ScrollbarBg, track);
    ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab, grab);
    ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabHovered, Mix(grab, ImVec4(1, 1, 1, 1), 0.2f));
    ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabActive, Mix(grab, ImVec4(1, 1, 1, 1), 0.35f));
    ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, bar);
    ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarRounding, rounding < 0.0f ? bar * 0.5f : rounding);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, Px(4)));
    ImGui::BeginChild(key, ImMax(size, ImVec2(4, 4)), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
}

void EndScroll()
{
    ImGui::EndChild();
    ImGui::PopStyleVar(4);
    ImGui::PopStyleColor(5);
}

struct LogColours { ImVec4 normal, warn, bad, dim; };

LogColours* g_LogColours = nullptr;

ImVec4 LogColour(const std::string& line, const LogColours& c)
{
    auto has = [&](const char* w) { return line.find(w) != std::string::npos; };
    if (has("CRITICAL") || has("Error") || has("ERROR") || has("Cannot") || has("failed")
        || has("Runtime Crash") || has("refused") || has("LOGIN FAILED") || has("Aborted"))
        return c.bad;
    if (has("WARNING") || has("Warning") || has("Not loading") || has("Set aside") || has("missing"))
        return c.warn;
    if (line.rfind("[DEBUG]", 0) == 0 || line.rfind("> ", 0) == 0) return c.dim;
    return c.normal;
}

void LogBox(const char* key, ImVec2 p, ImVec2 size, ImFont* f, float px, const LogColours& c, ImVec4 grab,
    ImVec4 track = ImVec4(0, 0, 0, 0), float rounding = -1.0f, float bar = 0.0f)
{
    BeginScroll(key, p, size, grab, bar > 0.0f ? bar : Px(8), track, rounding);
    ImGui::PushFont(Pick(f), px);
    ImGui::PushTextWrapPos(0.0f);
    for (const auto& line : V->logs) {
        ImGui::PushStyleColor(ImGuiCol_Text, LogColour(line, c));
        ImGui::TextUnformatted(line.c_str());
        ImGui::PopStyleColor();
    }
    ImGui::PopTextWrapPos();
    if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY()) ImGui::SetScrollHereY(1.0f);
    ImGui::PopFont();
    EndScroll();
}

struct TermsStyle {
    ImFont* titleFont; float titlePx; ImVec4 title;
    ImFont* headFont; float headPx; ImVec4 head;
    ImFont* bodyFont; float bodyPx; ImVec4 body;
    ImVec4 grab;
    bool upperTitles;
    float headIndent = 0.0f;
    float bodyIndent = 0.0f;
    float bar = 0.0f;
    ImVec4 track = ImVec4(0, 0, 0, 0);
    float barRounding = -1.0f;
};

bool TermsBox(const char* key, ImVec2 p, ImVec2 size, const TermsStyle& st, float* scrollFraction)
{
    static bool seenEnd = false;
    if (V->screenTime < 0.05f) seenEnd = false;

    BeginScroll(key, p, size, st.grab, st.bar > 0.0f ? st.bar : Px(10), st.track, st.barRounding);
    const float wrapRight = ImGui::GetContentRegionAvail().x - Px(18);
    ImGui::PushTextWrapPos(wrapRight);
    for (int i = 0; i < V->termsCount; ++i) {
        const TermsBlock& b = V->terms[i];
        if (!b.body) {
            if (i > 0) ImGui::Dummy(ImVec2(0, Px(18)));
            ImGui::PushFont(Pick(st.titleFont), st.titlePx);
            ImGui::PushStyleColor(ImGuiCol_Text, st.title);
            ImGui::TextUnformatted(st.upperTitles ? Upper(b.heading).c_str() : b.heading);
            ImGui::PopStyleColor();
            ImGui::PopFont();
            ImGui::Dummy(ImVec2(0, Px(6)));
            continue;
        }
        if (b.heading && b.heading[0]) {
            if (st.headIndent > 0.0f) ImGui::Indent(st.headIndent);
            ImGui::PushFont(Pick(st.headFont), st.headPx);
            ImGui::PushStyleColor(ImGuiCol_Text, st.head);
            ImGui::TextUnformatted(b.heading);
            ImGui::PopStyleColor();
            ImGui::PopFont();
            if (st.headIndent > 0.0f) ImGui::Unindent(st.headIndent);
        }
        if (st.bodyIndent > 0.0f) ImGui::Indent(st.bodyIndent);
        ImGui::PushFont(Pick(st.bodyFont), st.bodyPx);
        ImGui::PushStyleColor(ImGuiCol_Text, st.body);
        ImGui::TextUnformatted(b.body);
        ImGui::PopStyleColor();
        ImGui::PopFont();
        if (st.bodyIndent > 0.0f) ImGui::Unindent(st.bodyIndent);
        ImGui::Dummy(ImVec2(0, Px(10)));
    }
    ImGui::PopTextWrapPos();
    const float maxY = ImGui::GetScrollMaxY();
    if (maxY <= 1.0f || ImGui::GetScrollY() >= maxY - Px(6)) seenEnd = true;
    if (scrollFraction) *scrollFraction = maxY <= 1.0f ? 1.0f : Clamp01(ImGui::GetScrollY() / maxY);
    EndScroll();
    return seenEnd || V->termsReadOnly;
}

void CommandLine(const char* key, ImVec2 p, float width, ImFont* f, float px, ImVec4 text, ImVec4 hint, const char* hintText)
{
    static char buffer[256] = "";
    ImGui::SetCursorScreenPos(p);
    ImGui::PushFont(Pick(f), px);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_Text, text);
    ImGui::PushStyleColor(ImGuiCol_TextDisabled, hint);
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0, Px(2)));
    ImGui::PushItemWidth(width);
    if (ImGui::InputTextWithHint(key, hintText, buffer, sizeof(buffer), ImGuiInputTextFlags_EnterReturnsTrue)) {
        if (buffer[0]) A->command = buffer;
        buffer[0] = '\0';
        ImGui::SetKeyboardFocusHere(-1);
    }
    ImGui::PopItemWidth();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(6);
    ImGui::PopFont();
}

void BeginLayer(const char* key)
{
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(W);
    ImGui::SetNextWindowFocus();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::Begin(key, nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings
        | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse
        | ImGuiWindowFlags_NoNav);
    ImGui::PopStyleVar(2);
}
void EndLayer()
{
    ImGui::SetCursorScreenPos(ImVec2(0, 0));
    ImGui::Dummy(ImVec2(1, 1));
    ImGui::End();
}

const SetupItem* FirstProblem()
{
    for (const auto& it : V->setup)
        if (it.level == SetupLevel::Blocking) return &it;
    for (const auto& it : V->setup)
        if (it.level == SetupLevel::Warning) return &it;
    return nullptr;
}

const ServerRow* Selected()
{
    if (V->coopView) return (V->selectedCoop >= 0 && V->selectedCoop < (int)V->coop.size()) ? &V->coop[(size_t)V->selectedCoop] : nullptr;
    if (V->servers.empty()) return nullptr;
    const int i = (V->selectedServer >= 0 && V->selectedServer < (int)V->servers.size()) ? V->selectedServer : 0;
    return &V->servers[i];
}

char g_PromptText[4][128] = {};
int g_PromptFocus = -1;
bool PromptInput(size_t i, ImVec2 p, float width, ImFont* f, float px, ImVec4 text, ImVec4 frame, ImVec4 hint)
{
    static std::string forPrompt;
    const std::vector<PromptField>& fields = V->prompt.fields;
    if (forPrompt != V->prompt.id) {
        forPrompt = V->prompt.id;
        g_PromptFocus = 0;
        for (size_t k = 0; k < 4; ++k) {
            std::memset(g_PromptText[k], 0, sizeof(g_PromptText[k]));
            if (k < fields.size()) std::snprintf(g_PromptText[k], sizeof(g_PromptText[k]), "%s", fields[k].value.c_str());
            if (g_PromptFocus == (int)k && g_PromptText[k][0]) g_PromptFocus = (int)k + 1;
        }
        if (g_PromptFocus >= (int)fields.size()) g_PromptFocus = 0;
    }
    if (i >= fields.size() || i >= 4) return false;
    ImGui::SetCursorScreenPos(p);
    ImGui::PushFont(Pick(f), px);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, frame);
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, frame);
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, frame);
    ImGui::PushStyleColor(ImGuiCol_Text, text);
    ImGui::PushStyleColor(ImGuiCol_TextDisabled, hint);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(Px(10), Px(8)));
    ImGui::PushItemWidth(width);
    if (g_PromptFocus == (int)i) { ImGui::SetKeyboardFocusHere(); g_PromptFocus = -1; }
    else if (g_PromptFocus < 0 && fields.size() == 1 && !ImGui::IsAnyItemActive()) ImGui::SetKeyboardFocusHere();
    const ImGuiInputTextFlags flags = ImGuiInputTextFlags_EnterReturnsTrue | (fields[i].secret ? ImGuiInputTextFlags_Password : 0);
    const std::string key = "##prompt_input" + std::to_string(i);
    bool enter = ImGui::InputTextWithHint(key.c_str(), fields[i].hint.c_str(), g_PromptText[i], sizeof(g_PromptText[i]), flags);
    ImGui::PopItemWidth();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(5);
    ImGui::PopFont();
    if (enter && i + 1 < fields.size()) { g_PromptFocus = (int)i + 1; enter = false; }
    return enter;
}

float PromptInputHeight(float px) { return px + Px(16); }

void PromptPressed(int button)
{
    A->promptButton = button;
    A->promptFields.clear();
    for (size_t k = 0; k < V->prompt.fields.size() && k < 4; ++k) A->promptFields.push_back(g_PromptText[k]);
    A->promptText = A->promptFields.empty() ? std::string() : A->promptFields[0];
    for (size_t k = 0; k < V->prompt.fields.size() && k < 4; ++k)
        if (V->prompt.fields[k].secret) std::memset(g_PromptText[k], 0, sizeof(g_PromptText[k]));
}

std::string ClockText(bool twelveHour)
{
    std::time_t now = std::time(nullptr);
    std::tm local{};
    localtime_s(&local, &now);
    char buf[32];
    if (twelveHour) {
        int h = local.tm_hour % 12;
        if (h == 0) h = 12;
        std::snprintf(buf, sizeof(buf), "%d:%02d %s", h, local.tm_min, local.tm_hour < 12 ? "AM" : "PM");
    }
    else {
        std::snprintf(buf, sizeof(buf), "%02d:%02d:%02d", local.tm_hour, local.tm_min, local.tm_sec);
    }
    return buf;
}

std::string g_SettingsGroup;

std::vector<std::string> SettingGroups()
{
    std::vector<std::string> groups;
    for (const SettingRow& r : V->settings) {
        if (std::find(groups.begin(), groups.end(), r.group) == groups.end()) {
            groups.push_back(r.group);
        }
    }
    if (!groups.empty() && std::find(groups.begin(), groups.end(), g_SettingsGroup) == groups.end()) {
        g_SettingsGroup = groups[0];
    }
    return groups;
}

void StepSetting(const SettingRow& r, int dir)
{
    if (r.locked) {
        return;
    }
    A->setting = r.id;
    A->settingValue = r.value;
    if (r.kind == SettingKind::Toggle) {
        A->settingValue = 1;
        if (r.value != 0) {
            A->settingValue = 0;
        }
    }
    if (r.kind == SettingKind::Choice && !r.choices.empty()) {
        A->settingValue = r.value + dir;
        if (A->settingValue < 0) {
            A->settingValue = (int)r.choices.size() - 1;
        }
        if (A->settingValue >= (int)r.choices.size()) {
            A->settingValue = 0;
        }
    }
    if (r.kind == SettingKind::Bar) {
        A->settingValue = std::max(r.minValue, std::min(r.maxValue, r.value + dir * r.step));
    }
}

void SetBarAt(const SettingRow& r, float fraction)
{
    if (r.locked || r.step <= 0) {
        return;
    }
    const int steps = (int)std::floor(Clamp01(fraction) * (float)(r.maxValue - r.minValue) / (float)r.step + 0.5f);
    A->setting = r.id;
    A->settingValue = r.minValue + steps * r.step;
}

void SettingKeys(const SettingRow& r)
{
    if (ImGui::IsAnyItemActive()) {
        return;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) {
        StepSetting(r, -1);
    }
    if (ImGui::IsKeyPressed(ImGuiKey_RightArrow)) {
        StepSetting(r, 1);
    }
    const bool enter = ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_Space, false);
    if (enter && (r.kind == SettingKind::Toggle || r.kind == SettingKind::Button)) {
        StepSetting(r, 1);
    }
}

std::string SettingText(const SettingRow& r)
{
    if (r.kind == SettingKind::Toggle) {
        if (r.value != 0) {
            return "On";
        }
        return "Off";
    }
    if (r.kind == SettingKind::Bar) {
        return std::to_string(r.value) + r.unit;
    }
    if (r.kind == SettingKind::Choice && r.value >= 0 && r.value < (int)r.choices.size()) {
        return r.choices[(size_t)r.value];
    }
    return "";
}

std::string LiftLabel()
{
    if (V->selectedMod < 0 || V->selectedMod >= (int)V->moderation.size()) {
        return "";
    }
    const std::string& kind = V->moderation[(size_t)V->selectedMod].kind;
    if (kind == "banned") {
        return "Unban";
    }
    if (kind == "timed_out") {
        return "End timeout";
    }
    return "Unkick";
}

void WebPage(ImDrawList* dl, ImRect r, const char* page, ImFont* font, float px, ImVec4 text, ImVec4 dim)
{
    std::string why;
    if (V->offline) {
        why = "Offline mode is on, so the website's pages are not shown here.";
    }
    else if (!V->webProblem.empty()) {
        why = V->webProblem;
    }
    if (why.empty()) {
        A->webPage = page;
        A->webRect = ImVec4(r.Min.x, r.Min.y, r.GetWidth(), r.GetHeight());
        TextCentre(dl, font, px, ImVec2(r.GetCenter().x, r.GetCenter().y - px), C(dim), "Loading the page...");
        return;
    }
    TextCentre(dl, font, px, ImVec2(r.GetCenter().x, r.GetCenter().y - px * 2.0f), C(text), why, r.GetWidth() * 0.6f);
}

std::string SettingDetail(const std::string& hovered)
{
    for (const SettingRow& r : V->settings) {
        if (r.group != g_SettingsGroup) {
            continue;
        }
        if (!hovered.empty() && r.id != hovered) {
            continue;
        }
        if (r.locked && !r.lockedBecause.empty()) {
            return r.detail + " " + r.lockedBecause;
        }
        return r.detail;
    }
    return "";
}

}

namespace robco {

const ImVec4 kGreen = Hex(0x21E779);
const ImVec4 kBlack = Hex(0x010703);
const ImVec4 kGlass = Hex(0x03140A);

ImRect g_Screen;
float g_Body = 20.0f;

ImFont* F() { return g_LauncherFonts.terminal; }
ImVec4 G(float a = 1.0f) { return ImVec4(kGreen.x, kGreen.y, kGreen.z, a); }

std::string Typed(const std::string& s, float start, float perSecond = 120.0f)
{
    if (!V->animations) {
        return s;
    }
    const float t = V->screenTime - start;
    if (t <= 0.0f) return std::string();
    const size_t n = (size_t)(t * perSecond);
    return n >= s.size() ? s : s.substr(0, n);
}
void Glow(ImDrawList* dl, float px, ImVec2 p, ImVec4 col, const std::string& s)
{
    const float o = std::max(1.0f, S * 1.2f);
    const ImU32 halo = C(col, 0.10f);
    Text(dl, F(), px, p + ImVec2(-o, 0), halo, s);
    Text(dl, F(), px, p + ImVec2(o, 0), halo, s);
    Text(dl, F(), px, p + ImVec2(0, -o), halo, s);
    Text(dl, F(), px, p + ImVec2(0, o), halo, s);
    Text(dl, F(), px, p, C(col), s);
}

void Cursor(ImDrawList* dl, ImVec2 p, float px)
{
    if (std::fmod(T, 1.0f) < 0.55f)
        dl->AddRectFilled(p + ImVec2(0, px * 0.1f), p + ImVec2(px * 0.55f, px * 1.0f), C(G()));
}

float Line(ImDrawList* dl, ImVec2 p, const std::string& s, float start, float px, ImVec4 col, float perSecond = 120.0f)
{
    const std::string shown = Typed(s, start, perSecond);
    Glow(dl, px, p, col, shown);
    const float typedFor = V->screenTime - start;
    if (typedFor > 0.0f && (size_t)(typedFor * perSecond) < s.size() && shown.size() < s.size()) {
        Cursor(dl, p + ImVec2(Measure(F(), px, shown).x + Px(2), 0), px);
    }
    return px * 1.35f;
}

bool Row(const char* key, ImVec2 p, float width, const std::string& label, bool enabled = true,
    const std::string& right = std::string(), bool marked = false, float px = 0.0f, float rightAlpha = 1.0f, float pulse = 0.0f)
{
    if (px <= 0.0f) px = g_Body;
    const float h = std::floor(px * 1.55f);
    Hit hit = Press(key, p, ImVec2(width, h), enabled);
    ImDrawList* dl = ImGui::GetWindowDrawList();

    const float sweep = EaseOut(hit.hover);
    const float barEnd = p.x + width * sweep;
    const ImVec2 tp = p + ImVec2(Px(10), (h - px) * 0.5f);
    const std::string text = (marked ? "> " : "  ") + Upper(label);
    const ImVec4 fg = enabled ? G() : G(0.38f);

    if (pulse > 0.0f) dl->AddRectFilled(p, ImVec2(p.x + width, p.y + h), C(G(), pulse * 0.14f));
    if (sweep > 0.002f) {
        dl->AddRectFilled(p, ImVec2(barEnd, p.y + h), C(G(), 0.92f + 0.08f * hit.down));
        dl->PushClipRect(p, ImVec2(barEnd, p.y + h), true);
        Text(dl, F(), px, tp, C(kBlack), text);
        if (!right.empty()) TextRight(dl, F(), px, ImVec2(p.x + width - Px(10), tp.y), C(kBlack), Upper(right));
        dl->PopClipRect();
    }
    dl->PushClipRect(ImVec2(barEnd, p.y), ImVec2(p.x + width + 1, p.y + h), true);
    Glow(dl, px, tp, fg, text);
    if (!right.empty()) Glow(dl, px, ImVec2(p.x + width - Px(10) - Measure(F(), px, Upper(right)).x, tp.y), ImVec4(fg.x, fg.y, fg.z, fg.w * rightAlpha), Upper(right));
    dl->PopClipRect();
    return hit.pressed;
}

std::string Bar(float fraction, int cells)
{
    const int filled = (int)std::floor(Clamp01(fraction) * cells + 0.5f);
    return "[" + std::string((size_t)filled, '#') + std::string((size_t)(cells - filled), '-') + "]";
}

char Spinner() { return "|/-\\"[(int)(T * 10.0f) % 4]; }

float Heading(ImDrawList* dl, ImVec2 p, const std::string& s, float start)
{
    const float px = g_Body * 1.05f;
    const float h = Line(dl, p, Upper(s), start, px, G(), 160.0f);
    const float w = Measure(F(), px, Typed(Upper(s), start, 160.0f)).x;
    const float y = p.y + px * V->textScale * 1.2f;
    dl->AddRectFilled(ImVec2(p.x, y), ImVec2(p.x + w, y + std::max(1.0f, Px(2))), C(G(), 0.6f));
    return h + Px(10);
}

void Rule(ImDrawList* dl, float x0, float x1, float y)
{
    for (float x = x0; x < x1; x += Px(14))
        dl->AddRectFilled(ImVec2(x, y), ImVec2(std::min(x + Px(8), x1), y + std::max(1.0f, Px(2))), C(G(), 0.55f));
}

void Glass(ImDrawList* dl)
{
    const float m = Px(18);
    g_Screen = ImRect(ImVec2(m, m), W - ImVec2(m, m));
    const float r = Px(34);
    dl->AddRectFilledMultiColor(ImVec2(0, 0), W, C(Hex(0x101411)), C(Hex(0x101411)), C(Hex(0x050605)), C(Hex(0x050605)));
    dl->AddRectFilled(g_Screen.Min, g_Screen.Max, C(kBlack), r);
    const ImVec2 c = g_Screen.GetCenter();
    for (int i = 6; i >= 1; --i) {
        const float k = i / 6.0f;
        const ImVec2 half = g_Screen.GetSize() * 0.5f * (0.35f + 0.65f * k);
        dl->AddRectFilled(c - half, c + half, C(kGlass, 0.16f), r * k);
    }
    dl->AddRect(g_Screen.Min, g_Screen.Max, C(G(), 0.10f), r, 0, Px(3));
}

void Tube(const ImRect& screen)
{
    ImDrawList* fg = ImGui::GetForegroundDrawList();
    fg->PushClipRect(screen.Min, screen.Max, true);

    if (!V->animations) {
        const float v = Px(170);
        const ImU32 dark = IM_COL32(0, 0, 0, 150), none = IM_COL32(0, 0, 0, 0);
        fg->AddRectFilledMultiColor(screen.Min, ImVec2(screen.Max.x, screen.Min.y + v), dark, dark, none, none);
        fg->AddRectFilledMultiColor(ImVec2(screen.Min.x, screen.Max.y - v), screen.Max, none, none, dark, dark);
        fg->AddRectFilledMultiColor(screen.Min, ImVec2(screen.Min.x + v, screen.Max.y), dark, none, none, dark);
        fg->AddRectFilledMultiColor(ImVec2(screen.Max.x - v, screen.Min.y), screen.Max, none, dark, dark, none);
        fg->PopClipRect();
        return;
    }
    const float step = std::max(2.0f, std::floor(3.0f * S));
    for (float y = screen.Min.y; y < screen.Max.y; y += step)
        fg->AddRectFilled(ImVec2(screen.Min.x, y), ImVec2(screen.Max.x, y + std::max(1.0f, std::floor(S))), IM_COL32(0, 0, 0, 48));

    const float period = 6.5f;
    const float band = Px(180);
    const float by = screen.Min.y - band + (screen.GetHeight() + band * 2.0f) * (std::fmod(T, period) / period);
    const ImU32 clear = C(G(), 0.0f), lit = C(G(), 0.045f);
    fg->AddRectFilledMultiColor(ImVec2(screen.Min.x, by - band), ImVec2(screen.Max.x, by), clear, clear, lit, lit);
    fg->AddRectFilledMultiColor(ImVec2(screen.Min.x, by), ImVec2(screen.Max.x, by + band), lit, lit, clear, clear);

    const float v = Px(170);
    const ImU32 dark = IM_COL32(0, 0, 0, 150), none = IM_COL32(0, 0, 0, 0);
    fg->AddRectFilledMultiColor(screen.Min, ImVec2(screen.Max.x, screen.Min.y + v), dark, dark, none, none);
    fg->AddRectFilledMultiColor(ImVec2(screen.Min.x, screen.Max.y - v), screen.Max, none, none, dark, dark);
    fg->AddRectFilledMultiColor(screen.Min, ImVec2(screen.Min.x + v, screen.Max.y), dark, none, none, dark);
    fg->AddRectFilledMultiColor(ImVec2(screen.Max.x - v, screen.Min.y), screen.Max, none, dark, dark, none);

    const float flicker = 0.035f * (0.5f + 0.5f * std::sin(T * 61.0f) * std::sin(T * 7.7f + 1.3f));
    fg->AddRectFilled(screen.Min, screen.Max, IM_COL32(0, 0, 0, (int)(255 * flicker)));

    const float t = V->appTime;
    if (t < 1.0f) {
        const ImVec2 c = screen.GetCenter();
        const float open = EaseOut((t - 0.18f) / 0.45f);
        const float half = screen.GetHeight() * 0.5f * open;
        fg->AddRectFilled(screen.Min, ImVec2(screen.Max.x, c.y - half), IM_COL32(0, 0, 0, 255));
        fg->AddRectFilled(ImVec2(screen.Min.x, c.y + half), screen.Max, IM_COL32(0, 0, 0, 255));
        const float across = EaseOut(t / 0.18f) * screen.GetWidth() * 0.5f;
        const float lineAlpha = 1.0f - Smooth((t - 0.25f) / 0.5f);
        fg->AddRectFilled(ImVec2(c.x - across, c.y - Px(2)), ImVec2(c.x + across, c.y + Px(2)), C(Mix(G(), ImVec4(1, 1, 1, 1), 0.6f), lineAlpha));
        if (t > 0.18f) fg->AddRectFilled(screen.Min, screen.Max, C(G(), 0.25f * (1.0f - Smooth((t - 0.18f) / 0.6f))));
    }
    fg->PopClipRect();
}

float Header(ImDrawList* dl, ImVec2 p, float width, const std::string& second)
{
    const float px = g_Body;
    float y = p.y;
    y += Line(dl, ImVec2(p.x, y), "ROBCO INDUSTRIES (TM) TERMLINK PROTOCOL", 0.05f, px, G());
    y += Line(dl, ImVec2(p.x, y), second, 0.35f, px, G(0.75f));
    TextRight(dl, F(), px, ImVec2(p.x + width, p.y), C(G(0.75f)), ClockText(false));
    const std::string launcher = "LAUNCHER " + Upper(V->version);
    TextRight(dl, F(), px, ImVec2(p.x + width, p.y + px * 1.35f), C(G(0.5f)), launcher);
    if (!V->edition.empty()) {
        const float right = p.x + width - Measure(F(), px, launcher + "   ").x;
        TextRight(dl, F(), px, ImVec2(right, p.y + px * 1.35f), C(G(0.75f)), V->edition);
        const float lw = EditionLogo(nullptr, ImVec2(), px * 1.2f);
        EditionLogo(dl, ImVec2(right - Measure(F(), px, V->edition).x - Px(8) - lw, p.y + px * 1.25f), px * 1.2f);
    }
    y += Px(10);
    Rule(dl, p.x, p.x + width, y);
    return y + Px(20) - p.y;
}

void Detail(ImDrawList* dl, ImVec2 p, float width, const std::string& s, ImVec4 col, float* height)
{
    const float px = g_Body * 0.9f;
    const ImVec2 size = Measure(F(), px, s, width);
    Text(dl, F(), px, p, C(col), s, width);
    *height = size.y;
}

void Prompt()
{
    const SetupPrompt& pr = V->prompt;
    BeginLayer("##robco_prompt");
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float since = SinceChanged("robco_prompt", pr.id);
    dl->AddRectFilled(ImVec2(0, 0), W, IM_COL32(0, 0, 0, (int)(170 * Smooth(since / 0.2f))));

    const float px = g_Body;
    const float w = std::min(Px(1000), g_Screen.GetWidth() - Px(120));
    const float inner = w - Px(56);
    float h = Px(40) + px * 1.6f + Px(18);
    h += Measure(F(), px * 0.95f, pr.body, inner).y + Px(16);
    const float listH = std::min((float)pr.lines.size() * px * 1.3f, Px(260));
    if (!pr.lines.empty()) h += listH + Px(18);
    h += (float)pr.fields.size() * (PromptInputHeight(px) + Px(16));
    h += pr.buttons.size() * std::floor(px * 1.55f) + Px(30);

    const float grow = EaseOut(since / 0.18f);
    const ImVec2 c = g_Screen.GetCenter();
    const ImRect box(c - ImVec2(w * 0.5f, h * 0.5f * grow), c + ImVec2(w * 0.5f, h * 0.5f * grow));
    dl->AddRectFilled(box.Min, box.Max, C(kBlack));
    dl->AddRect(box.Min, box.Max, C(G()), 0, 0, Px(2));
    dl->AddRect(box.Min + ImVec2(Px(6), Px(6)), box.Max - ImVec2(Px(6), Px(6)), C(G(), 0.6f), 0, 0, Px(1));
    if (grow < 0.98f) { EndLayer(); return; }

    float y = box.Min.y + Px(22);
    const float x = box.Min.x + Px(28);
    const float bar = std::floor(px * 1.6f);
    dl->AddRectFilled(ImVec2(x, y), ImVec2(x + inner, y + bar), C(G()));
    Text(dl, F(), px, ImVec2(x + Px(12), y + (bar - px) * 0.5f), C(kBlack),
        (pr.level == SetupLevel::Blocking ? "!! " : pr.level == SetupLevel::Warning ? "! " : "") + Upper(pr.title));
    y += bar + Px(18);
    Text(dl, F(), px * 0.95f, ImVec2(x, y), C(G(0.9f)), pr.body, inner);
    y += Measure(F(), px * 0.95f, pr.body, inner).y + Px(16);
    if (!pr.lines.empty()) {
        BeginScroll("##robco_prompt_lines", ImVec2(x, y), ImVec2(inner, listH), G(0.5f), Px(8));
        ImGui::PushFont(Pick(F()), px * 0.9f);
        ImGui::PushStyleColor(ImGuiCol_Text, G(0.75f));
        for (const auto& l : pr.lines) ImGui::TextUnformatted(("  " + l).c_str());
        ImGui::PopStyleColor();
        ImGui::PopFont();
        EndScroll();
        y += listH + Px(18);
    }
    for (size_t i = 0; i < pr.fields.size(); ++i) {
        if (PromptInput(i, ImVec2(x, y), inner, F(), px, G(), G(0.08f), G(0.4f)) && !pr.buttons.empty()) PromptPressed(0);
        y += PromptInputHeight(px) + Px(16);
    }
    for (size_t i = 0; i < pr.buttons.size(); ++i) {
        const std::string k = "robco_prompt_btn" + std::to_string(i);
        if (Row(k.c_str(), ImVec2(x - Px(10), y), inner + Px(20), "[ " + pr.buttons[i] + " ]", true, "", i == 0))
            PromptPressed((int)i);
        y += std::floor(px * 1.55f);
    }
    EndLayer();
}

void Boot(ImDrawList* dl, ImVec2 p, float width)
{
    const float px = g_Body;
    float y = p.y;
    const char* head[] = { "ROBCO INDUSTRIES UNIFIED OPERATING SYSTEM", "COPYRIGHT 2075-2077 ROBCO INDUSTRIES", "-SERVER 6-" };
    for (int i = 0; i < 3; ++i) {
        const std::string s = Typed(head[i], 0.1f + i * 0.25f, 140.0f);
        Glow(dl, px, ImVec2(p.x + (width - Measure(F(), px, head[i]).x) * 0.5f, y), G(), s);
        y += px * 1.4f;
    }
    y += Px(30);
    const size_t from = V->logs.size() > 14 ? V->logs.size() - 14 : 0;
    for (size_t i = from; i < V->logs.size(); ++i) {
        Glow(dl, px, ImVec2(p.x, y), G(0.85f), "> " + Upper(V->logs[i]));
        y += px * 1.35f;
    }
    Cursor(dl, ImVec2(p.x, y), px);
}

void Terms(ImDrawList* dl, ImVec2 p, ImVec2 size)
{
    const float px = g_Body;
    float y = p.y + Header(dl, p, size.x, "TERMS AND RULES OF NEW VEGAS: ONLINE");
    if (!V->termsReadOnly) {
        y += Line(dl, ImVec2(p.x, y), "READ AND ACCEPT TO CONTINUE. YOU WILL BE ASKED AGAIN ONLY WHEN YOU DOWNLOAD A NEW VERSION.", 0.6f, px * 0.9f, G(0.7f), 200.0f);
        y += Px(10);
    }
    const float rows = std::floor(px * 1.55f) * 2 + Px(20);
    const ImVec2 boxMin(p.x, y), boxMax(p.x + size.x, p.y + size.y - rows);
    dl->AddRect(boxMin, boxMax, C(G(), 0.55f), 0, 0, Px(1));
    TermsStyle st{ F(), px * 1.1f, G(), F(), px, G(), F(), px * 0.9f, G(0.78f), G(0.45f), true };
    float frac = 0.0f;
    const bool seen = TermsBox("##robco_terms", boxMin + ImVec2(Px(18), Px(14)), (boxMax - boxMin) - ImVec2(Px(30), Px(28)), st, &frac);
    TextRight(dl, F(), px * 0.8f, ImVec2(boxMax.x - Px(10), boxMax.y + Px(4)), C(G(0.5f)), std::to_string((int)(frac * 100)) + "%");

    float ry = boxMax.y + Px(16);
    if (V->termsReadOnly) {
        if (Row("robco_terms_back", ImVec2(p.x - Px(10), ry), Px(520), "[ BACK ]", true, "", true)) A->closeTerms = true;
        return;
    }
    if (seen) { if (Row("robco_terms_ok", ImVec2(p.x - Px(10), ry), Px(520), "[ I AGREE ]", true, "", true)) A->acceptTerms = true; }
    else Glow(dl, px, ImVec2(p.x, ry + Px(6)), G(0.35f + 0.35f * Wave(4.0f)), "  [ SCROLL TO THE END TO AGREE ]");
    ry += std::floor(px * 1.55f);
    if (Row("robco_terms_no", ImVec2(p.x - Px(10), ry), Px(520), "[ DECLINE AND EXIT ]")) A->declineTerms = true;
}

void Folder(ImDrawList* dl, ImVec2 p, ImVec2 size)
{
    const float px = g_Body;
    float y = p.y + Header(dl, p, size.x, "NEW VEGAS: ONLINE // GAME DIRECTORY");
    y += Line(dl, ImVec2(p.x, y), "!! ERROR: GAME DIRECTORY NOT FOUND", 0.5f, px * 1.1f, G());
    y += Px(10);
    float h = 0.0f;
    Detail(dl, ImVec2(p.x, y), std::min(size.x, Px(1100)), V->message, G(0.85f), &h);
    y += h + Px(30);
    if (Row("robco_folder_pick", ImVec2(p.x - Px(10), y), Px(620), "[ SELECT GAME DIRECTORY ]", true, "", true)) A->chooseFolder = true;
    y += std::floor(px * 1.55f);
    if (Row("robco_folder_exit", ImVec2(p.x - Px(10), y), Px(620), "[ EXIT TERMLINK ]")) A->quit = true;
}

void Login(ImDrawList* dl, ImVec2 p, ImVec2 size)
{
    const float px = g_Body;
    float y = p.y + Header(dl, p, size.x, "NEW VEGAS: ONLINE // LOGON");
    const char* flavour[] = { "> SET TERMINAL/INQUIRE", "RIT-V300", "> SET FILE/PROTECTION=OWNER:RWED ACCOUNTS.F",
                              "> SET HALT RESTART/MAINT", "> RUN LOGON.EXE" };
    for (int i = 0; i < 5; ++i) y += Line(dl, ImVec2(p.x, y), flavour[i], 0.6f + i * 0.22f, px, G(0.8f), 150.0f);
    y += Px(18);
    if (!V->message.empty()) {
        float h = 0.0f;
        Detail(dl, ImVec2(p.x, y), std::min(size.x, Px(1100)), "!! " + Upper(V->message), G(), &h);
        y += h + Px(18);
    }
    if (V->screen == LauncherScreen::Waiting) {
        y += Line(dl, ImVec2(p.x, y), std::string("AWAITING AUTHORIZATION FROM YOUR BROWSER  ") + Spinner(), 0.0f, px * 1.1f, G());
        y += Line(dl, ImVec2(p.x, y), "FINISH LOGGING IN ON THE PAGE THAT OPENED. THIS TERMINAL CARRIES ON BY ITSELF.", 0.2f, px * 0.9f, G(0.65f), 200.0f);
        return;
    }
    if (V->screenTime < 1.7f) return;
    const float rowH = std::floor(px * 1.55f);
    if (Row("robco_login", ImVec2(p.x - Px(10), y), Px(700), "[ LOG IN ]", true, "", true)) A->login = true;
    y += rowH;
    if (Row("robco_signup", ImVec2(p.x - Px(10), y), Px(700), "[ CREATE A FALL-NET ACCOUNT ]")) A->signUp = true;
    y += rowH;
    if (Row("robco_forgot", ImVec2(p.x - Px(10), y), Px(700), "[ FORGOT PASSWORD ]")) A->forgotPassword = true;
    y += rowH;
    if (Row("robco_steam", ImVec2(p.x - Px(10), y), Px(700), "[ LOG IN WITH STEAM ]")) A->loginSteam = true;
    y += rowH;
    if (Row("robco_discord", ImVec2(p.x - Px(10), y), Px(700), "[ LOG IN WITH DISCORD ]")) A->loginDiscord = true;
    y += rowH;
    if (Row("robco_login_exit", ImVec2(p.x - Px(10), y), Px(700), "[ EXIT TERMLINK ]")) A->quit = true;
}

std::string Tag(SetupLevel l)
{
    switch (l) {
    case SetupLevel::Good: return "[ OK ]";
    case SetupLevel::Checking: return std::string("[ ") + Spinner() + Spinner() + " ]";
    case SetupLevel::Advice: return "[ -- ]";
    case SetupLevel::Warning: return "[ !! ]";
    case SetupLevel::Blocking: return "[ XX ]";
    }
    return "";
}

float Tabs(ImDrawList* dl, ImVec2 p, float width)
{
    const float px = g_Body;
    const float h = std::floor(px * 1.8f);
    const float thick = std::max(1.0f, Px(2));
    std::vector<LauncherPage> pages = { LauncherPage::Play, LauncherPage::Coop, LauncherPage::Map, LauncherPage::Factions, LauncherPage::Settings, LauncherPage::Logs };
    std::vector<std::string> names = { "PLAY", "CO-OP (" + std::to_string(V->coop.size()) + ")", "MAP", "FACTIONS", "SETTINGS", "LOGS" };
    if (V->moderator) {
        pages.push_back(LauncherPage::Moderation);
        names.push_back("MODERATION");
    }
    const int count = (int)pages.size();
    LauncherPage showing = V->page;
    if (showing == LauncherPage::Setup) {
        showing = LauncherPage::Play;
    }
    int at = 0;
    float x = p.x;
    float boxLeft = p.x;
    float boxRight = p.x;
    for (int i = 0; i < count; ++i) {
        const float w = Measure(F(), px, names[i]).x + Px(40);
        Hit hit = Press(("robco_tab" + std::to_string(i)).c_str(), ImVec2(x, p.y), ImVec2(w, h));
        if (hit.pressed) {
            A->page = (int)pages[i];
        }
        ImVec4 col = G(0.5f + 0.5f * hit.hover);
        if (pages[i] == showing) {
            at = i;
            col = G();
            boxLeft = x;
            boxRight = x + w;
            dl->AddRectFilled(ImVec2(x, p.y), ImVec2(x + w, p.y + thick), C(G()));
            dl->AddRectFilled(ImVec2(x, p.y), ImVec2(x + thick, p.y + h + thick), C(G()));
            dl->AddRectFilled(ImVec2(x + w - thick, p.y), ImVec2(x + w, p.y + h + thick), C(G()));
        }
        Glow(dl, px, ImVec2(x + Px(20), p.y + (h - px * V->textScale) * 0.5f + Px(1)), col, names[i]);
        x += w + Px(12);
    }
    dl->AddRectFilled(ImVec2(p.x - Px(10), p.y + h), ImVec2(boxLeft + thick, p.y + h + thick), C(G()));
    dl->AddRectFilled(ImVec2(boxRight - thick, p.y + h), ImVec2(p.x + width, p.y + h + thick), C(G()));
    TextRight(dl, F(), px * 0.8f, ImVec2(p.x + width, p.y + (h - px * 0.8f) * 0.5f), C(G(0.45f)), "[Q] [E] SWITCH TAB");
    if (!ImGui::IsAnyItemActive() && !V->prompt.open) {
        if (ImGui::IsKeyPressed(ImGuiKey_Q, false)) {
            A->page = (int)pages[(at + count - 1) % count];
        }
        if (ImGui::IsKeyPressed(ImGuiKey_E, false)) {
            A->page = (int)pages[(at + 1) % count];
        }
    }
    return h + Px(28);
}

void PlayPage(ImDrawList* dl, ImVec2 p, ImVec2 size)
{
    static std::string open;
    const float px = g_Body;
    const float rowH = std::floor(px * 1.55f);
    const float gap = Px(48);
    const float tailH = px * 1.3f * 5.0f + px * 1.6f + Px(30);
    const float bodyBottom = p.y + size.y - tailH;
    const float leftW = std::floor((size.x - gap) * 0.5f);
    const float rightX = p.x + leftW + gap;
    const float rightW = size.x - leftW - gap;

    float ly = p.y;
    ly += Heading(dl, ImVec2(p.x, ly), "Servers", 0.3f);
    for (size_t i = 0; i < V->servers.size(); ++i) {
        const ServerRow& s = V->servers[i];
        float full = 0.0f;
        if (s.maxPlayers > 0) {
            full = (float)s.players / s.maxPlayers;
        }
        const float fill = Follow(("robco_pop" + std::to_string(i)).c_str(), full, 4.0f);
        const std::string right = std::to_string(s.players) + "/" + std::to_string(s.maxPlayers) + "  " + Bar(fill, 12);
        std::string name = s.name;
        if (s.tag == "TEST") {
            name = "[TEST] " + s.name;
        }
        const std::string k = "robco_server" + std::to_string(i);
        if (Row(k.c_str(), ImVec2(p.x - Px(10), ly), leftW, name, true, right, (int)i == V->selectedServer)) {
            A->server = (int)i;
        }
        ly += rowH;
    }
    if (!V->priorityText.empty()) {
        Glow(dl, px * 0.85f, ImVec2(p.x + Px(30), ly + Px(2)), G(0.6f), Upper(V->priorityText));
        ly += px * 1.3f;
    }
    ly += Px(16);
    const float joinPx = px * 1.15f;
    if (V->canJoin) {
        if (Row("robco_join", ImVec2(p.x - Px(10), ly), leftW, "[ " + V->joinLabel + " ]", true, "", true, joinPx, 1.0f, 0.4f + 0.6f * Wave(3.0f))) {
            A->join = true;
        }
    }
    else {
        std::string why = V->joinBlockedBecause;
        if (why.empty()) {
            why = "Server full";
        }
        Row("robco_join_off", ImVec2(p.x - Px(10), ly), leftW, "[ " + why + " ]", false, "", true, joinPx);
    }
    ly += std::floor(joinPx * 1.55f) + Px(30);
    ly += Heading(dl, ImVec2(p.x, ly), "Account", 0.5f);
    if (Row("robco_account", ImVec2(p.x - Px(10), ly), leftW, "[ Fall-Net account ]")) {
        A->account = true;
    }
    ly += rowH;
    if (Row("robco_signout", ImVec2(p.x - Px(10), ly), leftW, "[ Sign out ]")) {
        A->signOut = true;
    }
    ly += rowH;
    if (Row("robco_exit", ImVec2(p.x - Px(10), ly), leftW, "[ Exit termlink ]")) {
        A->quit = true;
    }

    BeginScroll("##robco_right", ImVec2(rightX - Px(10), p.y), ImVec2(rightW + Px(10), bodyBottom - p.y), G(0.4f), Px(6));
    ImDrawList* rdl = ImGui::GetWindowDrawList();
    const ImVec2 o = ImGui::GetCursorScreenPos();
    float ry = o.y;
    const float rx = o.x + Px(10);
    const float rw = rightW - Px(16);
    ry += Heading(rdl, ImVec2(rx, ry), "System status", 0.45f);
    Text(rdl, F(), px * 0.8f, ImVec2(rx, ry), C(G(0.6f)), "[ OK ] READY   [ -- ] ADVICE   [ !! ] NEEDS A LOOK   [ XX ] BLOCKS JOINING");
    ry += px * 0.8f * V->textScale * 1.5f;
    Text(rdl, F(), px * 0.8f, ImVec2(rx, ry), C(G(0.6f)), "PICK A LINE TO SEE WHAT TO DO ABOUT IT.");
    ry += px * 0.8f * V->textScale * 1.5f + Px(8);
    for (const auto& it : V->setup) {
        const std::string tag = Tag(it.level);
        const bool alarm = it.level == SetupLevel::Warning || it.level == SetupLevel::Blocking;
        const std::string k = "robco_setup_" + it.id;
        const std::string name = Upper(it.name);
        const float dotsW = rw - Measure(F(), px, "  " + name + " ").x - Measure(F(), px, " " + tag).x - Px(20);
        const int dots = std::max(2, (int)(dotsW / std::max(1.0f, Measure(F(), px, ".").x)));
        const std::string label = name + " " + std::string((size_t)dots, '.');
        float blink = 1.0f;
        if (alarm && std::fmod(T, 1.2f) < 0.6f) {
            blink = 0.3f;
        }
        if (Row(k.c_str(), ImVec2(rx - Px(10), ry), rw + Px(10), label, true, tag, open == it.id, 0.0f, blink)) {
            if (open == it.id) {
                open.clear();
            }
            else {
                open = it.id;
            }
        }
        ry += rowH;
        if (open != it.id) {
            continue;
        }
        float h = 0.0f;
        Detail(rdl, ImVec2(rx + Px(24), ry + Px(2)), rw - Px(30), it.title, G(), &h);
        ry += h + Px(6);
        if (!it.detail.empty()) {
            Detail(rdl, ImVec2(rx + Px(24), ry), rw - Px(30), it.detail, G(0.72f), &h);
            ry += h + Px(10);
        }
        for (size_t b = 0; b < it.buttons.size(); ++b) {
            const std::string bk = k + "_b" + std::to_string(b);
            if (Row(bk.c_str(), ImVec2(rx + Px(14), ry), rw - Px(14), "[ " + it.buttons[b] + " ]", !V->setupBusy, "", false, px * 0.92f)) {
                A->setupId = it.id;
                A->setupButton = (int)b;
            }
            ry += std::floor(px * 0.92f * 1.55f);
        }
        ry += Px(8);
    }
    if (Row("robco_recheck", ImVec2(rx - Px(10), ry), rw + Px(10), "[ Check again ]", !V->setupBusy)) {
        A->recheckSetup = true;
    }
    ry += rowH;
    ImGui::SetCursorScreenPos(ImVec2(o.x, ry));
    ImGui::Dummy(ImVec2(1, Px(10)));
    EndScroll();

    const float tailTop = bodyBottom + Px(14);
    Rule(dl, p.x, p.x + size.x, tailTop);
    Glow(dl, px * 0.85f, ImVec2(p.x, tailTop + Px(14)), G(0.7f), "LATEST FROM THE LAUNCHER  (ALL OF IT ON LOGS)");
    float ty = tailTop + Px(14) + px * V->textScale * 1.5f;
    size_t from = 0;
    if (V->logs.size() > 5) {
        from = V->logs.size() - 5;
    }
    dl->PushClipRect(ImVec2(p.x, tailTop), ImVec2(p.x + size.x, p.y + size.y), true);
    for (size_t i = from; i < V->logs.size(); ++i) {
        Text(dl, F(), px * 0.85f, ImVec2(p.x, ty), C(G(0.75f)), V->logs[i]);
        ty += px * 0.85f * V->textScale * 1.5f;
    }
    dl->PopClipRect();
}

void CoopPage(ImDrawList* dl, ImVec2 p, ImVec2 size)
{
    const float px = g_Body;
    const float rowH = std::floor(px * 1.55f);
    float y = p.y;
    y += Heading(dl, ImVec2(p.x, y), "Co-op servers", 0.3f);
    const std::string intro = "SERVERS PLAYERS HOST ON THEIR OWN PCS. THEIR MODS ARE INSTALLED FOR THE SESSION AND TAKEN BACK OUT AFTER.";
    Text(dl, F(), px * 0.85f, ImVec2(p.x, y), C(G(0.6f)), intro, size.x);
    y += Measure(F(), px * 0.85f, intro, size.x).y + Px(18);
    const float joinPx = px * 1.15f;
    const float joinTop = p.y + size.y - std::floor(joinPx * 1.55f);
    if (V->coop.empty()) {
        std::string note = V->coopNote;
        if (note.empty()) {
            note = "No co-op servers are up right now.";
        }
        Glow(dl, px * 0.9f, ImVec2(p.x + Px(20), y), G(0.6f), Upper(note));
    }
    else {
        BeginScroll("##robco_coop", ImVec2(p.x - Px(10), y), ImVec2(size.x + Px(10), joinTop - y - Px(24)), G(0.4f), Px(6));
        const ImVec2 o = ImGui::GetCursorScreenPos();
        float cy = o.y;
        for (size_t i = 0; i < V->coop.size(); ++i) {
            const ServerRow& s = V->coop[i];
            std::string right = std::to_string(s.players) + "/" + std::to_string(s.maxPlayers);
            if (!s.detail.empty()) {
                right += "  " + s.detail;
            }
            std::string name = s.name;
            if (s.locked) {
                name = "[LOCKED] " + s.name;
            }
            const std::string k = "robco_coop" + std::to_string(i);
            if (Row(k.c_str(), ImVec2(o.x, cy), size.x - Px(4), name, true, right, (int)i == V->selectedCoop)) {
                A->coopServer = (int)i;
            }
            cy += rowH;
        }
        ImGui::SetCursorScreenPos(ImVec2(o.x, cy));
        ImGui::Dummy(ImVec2(1, 1));
        EndScroll();
    }
    if (V->canJoin) {
        if (Row("robco_coop_join", ImVec2(p.x - Px(10), joinTop), size.x * 0.5f, "[ " + V->joinLabel + " ]", true, "", true, joinPx, 1.0f, 0.4f + 0.6f * Wave(3.0f))) {
            A->join = true;
        }
    }
    else {
        std::string why = V->joinBlockedBecause;
        if (why.empty()) {
            why = "Pick a co-op server";
        }
        Row("robco_coop_join_off", ImVec2(p.x - Px(10), joinTop), size.x * 0.5f, "[ " + why + " ]", false, "", true, joinPx);
    }
}

void SettingsPage(ImDrawList* dl, ImVec2 p, ImVec2 size)
{
    const float px = g_Body;
    const float gpx = px * 0.9f;
    const float gh = std::floor(px * 1.6f);
    const std::vector<std::string> groups = SettingGroups();
    float gx = p.x;
    for (size_t i = 0; i < groups.size(); ++i) {
        const std::string name = Upper(groups[i]);
        const float w = Measure(F(), gpx, name).x + Px(24);
        Hit hit = Press(("robco_group" + std::to_string(i)).c_str(), ImVec2(gx, p.y), ImVec2(w, gh));
        if (hit.pressed) {
            g_SettingsGroup = groups[i];
        }
        const ImVec2 tp(gx + Px(12), p.y + (gh - gpx * V->textScale) * 0.5f);
        if (groups[i] == g_SettingsGroup) {
            dl->AddRectFilled(ImVec2(gx, p.y), ImVec2(gx + w, p.y + gh), C(G()));
            Text(dl, F(), gpx, tp, C(kBlack), name);
        }
        else {
            dl->AddRect(ImVec2(gx, p.y), ImVec2(gx + w, p.y + gh), C(G(), 0.25f + 0.5f * hit.hover), 0, 0, Px(1));
            Glow(dl, gpx, tp, G(0.6f + 0.4f * hit.hover), name);
        }
        gx += w + Px(10);
    }
    const float top = p.y + gh + Px(24);

    const float rowH = std::floor(px * 1.75f);
    const float boxH = px * 4.4f;
    const float listBottom = p.y + size.y - boxH - Px(24);
    const float valueW = std::min(Px(560), size.x * 0.45f);
    std::string hovered;
    BeginScroll("##robco_settings", ImVec2(p.x - Px(10), top), ImVec2(size.x + Px(10), listBottom - top), G(0.4f), Px(6));
    ImDrawList* sdl = ImGui::GetWindowDrawList();
    const ImVec2 o = ImGui::GetCursorScreenPos();
    const float rw = size.x - Px(8);
    float y = o.y;
    for (const SettingRow& r : V->settings) {
        if (r.group != g_SettingsGroup) {
            continue;
        }
        const ImVec2 rp(o.x, y);
        Hit hit = Press(("robco_set_" + r.id).c_str(), rp, ImVec2(rw, rowH));
        if (hit.hovered) {
            hovered = r.id;
            SettingKeys(r);
        }
        const float sweep = EaseOut(hit.hover);
        if (sweep > 0.002f) {
            sdl->AddRectFilled(rp, ImVec2(rp.x + rw * sweep, rp.y + rowH), C(G(), 0.92f));
        }
        ImVec4 fg = G();
        if (r.locked) {
            fg = G(0.4f);
        }
        if (hit.hover > 0.5f) {
            fg = kBlack;
        }
        const float ty = rp.y + (rowH - px * V->textScale) * 0.5f;
        Text(sdl, F(), px, ImVec2(rp.x + Px(10), ty), C(fg), Upper(r.label));

        const float vx = rp.x + rw - valueW;
        const float vr = rp.x + rw - Px(10);
        const float arrowW = Measure(F(), px, "<").x;
        float barLeft = 0.0f;
        float barRight = 0.0f;
        float valueLeft = vx;
        if (r.kind == SettingKind::Button) {
            TextRight(sdl, F(), px, ImVec2(vr, ty), C(fg), "[ SELECT ]");
        }
        else if (r.kind == SettingKind::Bar) {
            const float numberW = Measure(F(), px, "200%").x;
            Text(sdl, F(), px, ImVec2(vx, ty), C(fg), "<");
            TextRight(sdl, F(), px, ImVec2(vr, ty), C(fg), SettingText(r));
            Text(sdl, F(), px, ImVec2(vr - numberW - Px(16) - arrowW, ty), C(fg), ">");
            barLeft = vx + arrowW + Px(12);
            barRight = vr - numberW - Px(28) - arrowW;
            const int cells = std::max(1, (r.maxValue - r.minValue) / std::max(1, r.step));
            const int filled = (r.value - r.minValue) / std::max(1, r.step);
            const float cellW = (barRight - barLeft) / (float)cells;
            for (int c = 0; c < cells; ++c) {
                const ImVec2 a(barLeft + c * cellW + Px(1), ty + px * V->textScale * 0.1f);
                const ImVec2 b(barLeft + (c + 1) * cellW - Px(2), ty + px * V->textScale * 0.9f);
                if (c < filled) {
                    sdl->AddRectFilled(a, b, C(fg));
                }
                else {
                    sdl->AddRect(a, b, C(fg, 0.45f), 0, 0, Px(1));
                }
            }
        }
        else {
            const std::string text = "<  " + Upper(SettingText(r)) + "  >";
            valueLeft = vr - Measure(F(), px, text).x;
            TextRight(sdl, F(), px, ImVec2(vr, ty), C(fg), text);
        }
        if (r.locked) {
            const float lw = Measure(F(), px * 0.8f, "LOCKED").x;
            Text(sdl, F(), px * 0.8f, ImVec2(std::min(vx, valueLeft) - lw - Px(24), ty + Px(2)), C(fg), "LOCKED");
        }

        if (hit.pressed) {
            const float mx = ImGui::GetIO().MousePos.x;
            int dir = 1;
            if (r.kind == SettingKind::Bar && mx >= barLeft && mx <= barRight) {
                SetBarAt(r, (mx - barLeft) / (barRight - barLeft));
                dir = 0;
            }
            if (r.kind == SettingKind::Bar && mx >= vx && mx < barLeft) {
                dir = -1;
            }
            if (r.kind == SettingKind::Choice && mx >= valueLeft && mx < (valueLeft + vr) * 0.5f) {
                dir = -1;
            }
            if (dir != 0) {
                StepSetting(r, dir);
            }
        }
        y += rowH + Px(4);
    }
    ImGui::SetCursorScreenPos(ImVec2(o.x, y));
    ImGui::Dummy(ImVec2(1, Px(6)));
    EndScroll();

    const ImVec2 boxMin(p.x, listBottom + Px(16));
    const ImVec2 boxMax(p.x + size.x, listBottom + Px(16) + boxH);
    dl->AddRect(boxMin, boxMax, C(G(), 0.6f), 0, 0, Px(1));
    Text(dl, F(), px * 0.9f, boxMin + ImVec2(Px(18), Px(14)), C(G(0.85f)), Upper(SettingDetail(hovered)), size.x - Px(36));
}

void LogsPage(ImDrawList* dl, ImVec2 p, ImVec2 size)
{
    const float px = g_Body;
    static LogColours lc{ G(0.8f), G(1.0f), G(1.0f), G(0.45f) };
    LogBox("##robco_log", p, ImVec2(size.x, size.y - px * 2.6f), F(), px * 0.85f, lc, G(0.4f));
    const ImVec2 cmd(p.x, p.y + size.y - px * 1.3f);
    Glow(dl, px * 0.9f, cmd, G(), ">");
    CommandLine("##robco_cmd", cmd + ImVec2(Px(22), -Px(2)), size.x - Px(30), F(), px * 0.9f, G(), G(0.35f), "ENTER COMMAND (CLEAR)");
}

void ModerationPage(ImDrawList* dl, ImVec2 p, ImVec2 size)
{
    const float px = g_Body;
    const float rowH = std::floor(px * 1.55f);
    float y = p.y;
    y += Heading(dl, ImVec2(p.x, y), "Moderation", 0.3f);
    const std::string intro = "FALL-NET ACCOUNTS THAT ARE BANNED, TIMED OUT OR KICKED. A BAN, TIMEOUT OR KICK TAKES THE PLAYER OUT OF THE GAME AT ONCE. PICK SOMEBODY TO LIFT IT.";
    Text(dl, F(), px * 0.85f, ImVec2(p.x, y), C(G(0.6f)), intro, size.x);
    y += Measure(F(), px * 0.85f, intro, size.x).y + Px(18);
    const float buttonTop = p.y + size.y - rowH;
    const float reasonTop = buttonTop - rowH * 2.0f;
    if (V->moderation.empty()) {
        std::string note = V->moderationNote;
        if (note.empty()) {
            note = "Nobody is banned, timed out or kicked.";
        }
        Glow(dl, px * 0.9f, ImVec2(p.x + Px(20), y), G(0.6f), Upper(note));
    }
    else {
        BeginScroll("##robco_mod", ImVec2(p.x - Px(10), y), ImVec2(size.x + Px(10), reasonTop - y - Px(12)), G(0.4f), Px(6));
        const ImVec2 o = ImGui::GetCursorScreenPos();
        float cy = o.y;
        for (size_t i = 0; i < V->moderation.size(); ++i) {
            const ModRow& m = V->moderation[i];
            const std::string k = "robco_mod" + std::to_string(i);
            if (Row(k.c_str(), ImVec2(o.x, cy), size.x - Px(4), m.name, true, Upper(m.state), (int)i == V->selectedMod)) {
                A->modPick = (int)i;
            }
            cy += rowH;
        }
        ImGui::SetCursorScreenPos(ImVec2(o.x, cy));
        ImGui::Dummy(ImVec2(1, 1));
        EndScroll();
    }
    if (V->selectedMod >= 0 && V->selectedMod < (int)V->moderation.size()) {
        const ModRow& m = V->moderation[(size_t)V->selectedMod];
        std::string reason = m.reason;
        if (reason.empty()) {
            reason = "none given";
        }
        Text(dl, F(), px * 0.85f, ImVec2(p.x, reasonTop), C(G(0.8f)), Upper("Reason: " + reason + "    By: " + m.by), size.x);
    }
    const std::string lift = LiftLabel();
    const std::string labels[] = { "[ BAN ]", "[ TIME OUT ]", "[ KICK ]", "[ " + Upper(lift) + " ]", "[ REFRESH ]" };
    const char* actions[] = { "ban", "timeout", "kick", "lift", "refresh" };
    const float bw = size.x / 5.0f;
    for (int i = 0; i < 5; ++i) {
        bool enabled = !V->moderationBusy;
        if (i == 3 && lift.empty()) {
            enabled = false;
        }
        std::string label = labels[i];
        if (i == 3 && lift.empty()) {
            label = "[ PICK SOMEBODY ]";
        }
        const std::string k = "robco_mod_button" + std::to_string(i);
        if (Row(k.c_str(), ImVec2(p.x - Px(10) + bw * (float)i, buttonTop), bw - Px(12), label, enabled)) {
            A->modAction = actions[i];
        }
    }
}

void WebTab(ImDrawList* dl, ImVec2 p, ImVec2 size, const char* page)
{
    const float px = g_Body;
    const float buttonH = std::floor(px * 1.55f);
    const ImRect r(p, ImVec2(p.x + size.x, p.y + size.y - buttonH - Px(20)));
    dl->AddRect(r.Min - ImVec2(Px(3), Px(3)), r.Max + ImVec2(Px(3), Px(3)), C(G(), 0.6f), 0, 0, Px(1));
    WebPage(dl, r, page, F(), px, G(), G(0.5f));
    if (!V->offline && Row("robco_web_browser", ImVec2(p.x - Px(10), r.Max.y + Px(14)), size.x * 0.4f, "[ Open in your browser ]")) {
        A->webInBrowser = true;
    }
}

void Playing(ImDrawList* dl, ImVec2 p, ImVec2 size)
{
    const float px = g_Body;
    const ImVec2 c = p + size * 0.5f;
    const std::string big = "ENGINE ENGAGED";
    const float bigPx = px * 3.0f;
    Glow(dl, bigPx, ImVec2(c.x - Measure(F(), bigPx, big).x * 0.5f, c.y - Px(170)), G(0.55f + 0.45f * Wave(3.0f)), big);
    const std::string on = "CONNECTED TO " + Upper(V->playingOn);
    Glow(dl, px * 1.2f, ImVec2(c.x - Measure(F(), px * 1.2f, on).x * 0.5f, c.y - Px(90)), G(0.85f), on);

    const float w = std::min(size.x * 0.7f, Px(1200));
    const float x0 = c.x - w * 0.5f;
    const float base = c.y + Px(20);
    ImVec2 prev;
    for (int i = 0; i <= 240; ++i) {
        const float u = i / 240.0f;
        const float phase = std::fmod(u * 3.0f - T * 0.6f, 1.0f);
        float ph = phase;
        if (ph < 0) {
            ph += 1.0f;
        }
        float yv = 0.0f;
        if (ph > 0.42f && ph < 0.47f) {
            yv = -std::sin((ph - 0.42f) / 0.05f * kPi) * Px(70);
        }
        else if (ph > 0.47f && ph < 0.52f) {
            yv = std::sin((ph - 0.47f) / 0.05f * kPi) * Px(30);
        }
        const ImVec2 pt(x0 + w * u, base + yv);
        if (i > 0) {
            dl->AddLine(prev, pt, C(G(), 0.85f), Px(2));
        }
        prev = pt;
    }
    const float noteW = std::min(size.x, Px(1000));
    TextCentre(dl, F(), px * 0.9f, ImVec2(c.x, c.y + Px(130)), C(G(0.65f)),
        "DO NOT CLOSE THIS TERMINAL. WHEN YOU QUIT THE GAME IT PUTS YOUR GAME FOLDER BACK THE WAY IT WAS.", noteW);
    TextCentre(dl, F(), px * 0.9f, ImVec2(c.x, c.y + Px(210)), C(G(0.65f)),
        "SETTINGS CAN BE CHANGED WHILE YOU PLAY: THE GAME PICKS THEM UP WITHIN A SECOND.", noteW);
}

void Dashboard(ImDrawList* dl, ImVec2 p, ImVec2 size)
{
    std::string second = "NEW VEGAS: ONLINE  //  OPERATIVE " + Upper(V->operative);
    if (!V->username.empty()) {
        second = "NEW VEGAS: ONLINE  //  OPERATIVE " + Upper(V->username);
    }
    if (V->screen == LauncherScreen::Playing) {
        second = "NEW VEGAS: ONLINE  //  SESSION IN PROGRESS";
    }
    float y = p.y + Header(dl, p, size.x, second);
    y += Tabs(dl, ImVec2(p.x, y), size.x);
    const ImVec2 body(p.x, y);
    const ImVec2 bodySize(size.x, p.y + size.y - y);
    if (V->page == LauncherPage::Coop) {
        CoopPage(dl, body, bodySize);
    }
    else if (V->page == LauncherPage::Settings) {
        SettingsPage(dl, body, bodySize);
    }
    else if (V->page == LauncherPage::Logs) {
        LogsPage(dl, body, bodySize);
    }
    else if (V->page == LauncherPage::Map) {
        WebTab(dl, body, bodySize, "map");
    }
    else if (V->page == LauncherPage::Factions) {
        WebTab(dl, body, bodySize, "factions");
    }
    else if (V->page == LauncherPage::Moderation) {
        ModerationPage(dl, body, bodySize);
    }
    else if (V->screen == LauncherScreen::Playing) {
        Playing(dl, body, bodySize);
    }
    else {
        PlayPage(dl, body, bodySize);
    }
}

void Launching(ImDrawList* dl, ImVec2 p, ImVec2 size)
{
    const float px = g_Body;
    float y = p.y + Header(dl, p, size.x, "NEW VEGAS: ONLINE  //  INITIATING MULTIPLAYER LINK");

    const float top = y;
    const float picW = std::min(size.x * 0.5f, Px(900));
    const float textW = size.x - picW - Px(60);
    for (size_t i = 0; i < V->steps.size(); ++i) {
        const int cur = V->currentStep;
        std::string tag = (int)i < cur ? "[ OK ] " : (int)i == cur ? std::string("[ ") + Spinner() + Spinner() + " ] " : "[    ] ";
        const ImVec4 col = (int)i < cur ? G(0.7f) : (int)i == cur ? G() : G(0.3f);
        Glow(dl, px, ImVec2(p.x, y), col, tag + Upper(V->steps[i]));
        y += px * 1.6f;
    }
    y += Px(24);
    float h = 0.0f;
    Detail(dl, ImVec2(p.x, y), textW, "> " + Upper(V->actionText), G(0.85f), &h);
    y += h;

    float picBottom = top;
    if (V->splash && V->splashSize.x > 0) {
        const float picH = std::min(picW * V->splashSize.y / V->splashSize.x, size.y * 0.58f);
        const float drawW = picH * V->splashSize.x / V->splashSize.y;
        const ImVec2 pm(p.x + size.x - drawW - Px(8), top + Px(8));
        dl->AddImage((ImTextureRef)V->splash, pm, pm + ImVec2(drawW, picH), ImVec2(0, 0), ImVec2(1, 1), C(G(), 0.85f));
        for (float ly = pm.y; ly < pm.y + picH; ly += Px(4)) dl->AddRectFilled(ImVec2(pm.x, ly), ImVec2(pm.x + drawW, ly + Px(2)), IM_COL32(0, 0, 0, 110));
        dl->AddRect(pm - ImVec2(Px(8), Px(8)), pm + ImVec2(drawW + Px(8), picH + Px(8)), C(G(), 0.6f), 0, 0, Px(2));
        picBottom = pm.y + picH + Px(8);
    }

    const float barY = std::max(y, picBottom) + Px(44);
    const float barPx = px * 1.35f;
    const float shown = Follow("robco_launch_progress", V->progress, 5.0f);
    char pct[16];
    std::snprintf(pct, sizeof(pct), "  %3d%%", (int)(shown * 100.0f + 0.5f));
    const int cells = std::max(10, (int)((size.x - Measure(F(), barPx, pct).x) / Measure(F(), barPx, "#").x) - 2);
    Glow(dl, barPx, ImVec2(p.x, barY), G(), Bar(shown, cells) + pct);
    if (!V->tip.empty()) {
        const float tipFade = Smooth(SinceChanged("robco_tip", V->tip) / 0.6f);
        Text(dl, F(), px * 0.9f, ImVec2(p.x, barY + barPx * 2.2f), C(G(0.6f), tipFade), Upper(V->tip), size.x);
    }
}


void Draw()
{
    g_Body = std::floor(21.0f * S);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    Glass(dl);
    const float pad = Px(48);
    const ImVec2 p = g_Screen.Min + ImVec2(pad, pad * 0.85f);
    const ImVec2 size = g_Screen.GetSize() - ImVec2(pad * 2.0f, pad * 1.7f);

    switch (V->screen) {
    case LauncherScreen::Boot: Boot(dl, p, size.x); break;
    case LauncherScreen::Terms: Terms(dl, p, size); break;
    case LauncherScreen::Folder: Folder(dl, p, size); break;
    case LauncherScreen::Login:
    case LauncherScreen::Waiting: Login(dl, p, size); break;
    case LauncherScreen::Dashboard: Dashboard(dl, p, size); break;
    case LauncherScreen::Launching: Launching(dl, p, size); break;
    case LauncherScreen::Playing: Dashboard(dl, p, size); break;
    }
}

}

namespace classic {

const ImVec4 kBack = Hex(0x012456);
const ImVec4 kFore = Hex(0xEEEDF0);
const ImVec4 kGray = Hex(0xCCCCCC);
const ImVec4 kDark = Hex(0x8A8A8A);
const ImVec4 kBlack = Hex(0x0C0C0C);
const ImVec4 kYellow = Hex(0xF9F1A5);
const ImVec4 kRed = Hex(0xE74856);
const ImVec4 kGreen = Hex(0x16C60C);
const ImVec4 kCyan = Hex(0x61D6D6);
const ImVec4 kString = Hex(0x3A96DD);
const ImVec4 kComment = Hex(0x13A10E);
const ImVec4 kBand = Hex(0x008080);

float g_Px = 16.0f;
float g_Lh = 19.0f;
float g_Cw = 9.0f;
float g_TitleH = 31.0f;
ImRect g_Con;
float g_Y = 0.0f;
float g_Due = 0.0f;
bool g_Held = false;


ImFont* F() { return g_LauncherFonts.mono ? g_LauncherFonts.mono : g_LauncherFonts.terminal; }

std::string PromptText()
{
    return "PS " + (V->gameFolder.empty() ? std::string("C:\\NVO") : V->gameFolder) + "> ";
}

int Cols() { return std::max(20, (int)(g_Con.GetWidth() / g_Cw)); }
float X(float col) { return g_Con.Min.x + col * g_Cw; }

void Put(ImDrawList* dl, float col, const std::string& s, ImVec4 fg, const ImVec4* bg = nullptr)
{
    const ImVec2 p(X(col), g_Y);
    if (bg && !s.empty()) dl->AddRectFilled(p, p + ImVec2(s.size() * g_Cw, g_Lh), C(*bg));
    Text(dl, F(), g_Px, ImVec2(p.x, p.y + (g_Lh - g_Px * V->textScale) * 0.5f), C(fg), s);
}

float Due(float length)
{
    if (g_Held) return -1.0f;
    const float t = V->screenTime - g_Due;
    g_Due += length;
    if (t < 0.0f) { g_Held = true; return -1.0f; }
    if (t < length) g_Held = true;
    return t;
}

bool Line(ImDrawList* dl, const std::string& s, ImVec4 fg, const ImVec4* bg = nullptr, float col = 0.0f)
{
    if (Due(0.01f) < 0.0f) return false;
    Put(dl, col, s, fg, bg);
    g_Y += g_Lh;
    return true;
}

void Blank()
{
    if (Due(0.01f) >= 0.0f) g_Y += g_Lh;
}

void Cursor(ImDrawList* dl, float col)
{
    if (std::fmod(T, 1.06f) < 0.53f)
        dl->AddRectFilled(ImVec2(X(col), g_Y + g_Lh - std::max(2.0f, std::floor(g_Lh * 0.16f))), ImVec2(X(col) + g_Cw, g_Y + g_Lh), C(kFore));
}

std::string Fit(const std::string& s, int width)
{
    if ((int)s.size() <= width) return s;
    return width > 3 ? s.substr(0, (size_t)width - 3) + "..." : s.substr(0, (size_t)std::max(0, width));
}

std::vector<std::string> Wrap(const std::string& s, int width, int indent = 0)
{
    std::vector<std::string> out;
    const std::string pad((size_t)std::max(0, indent), ' ');
    width = std::max(width, indent + 8);
    std::string line;
    bool words = false;
    auto next = [&]() { out.push_back(line); line = pad; words = false; };
    size_t i = 0;
    while (i < s.size()) {
        if (s[i] == '\n') { next(); ++i; continue; }
        if (s[i] == ' ') { ++i; continue; }
        size_t j = i;
        while (j < s.size() && s[j] != ' ' && s[j] != '\n') ++j;
        std::string word = s.substr(i, j - i);
        i = j;
        for (;;) {
            const size_t need = word.size() + (words ? 1 : 0);
            if (line.size() + need <= (size_t)width) {
                if (words) line += ' ';
                line += word;
                words = true;
                break;
            }
            if (words) { next(); continue; }
            const size_t room = (size_t)width - line.size();
            line += word.substr(0, room);
            word = word.substr(room);
            next();
            if (word.empty()) break;
        }
    }
    out.push_back(line);
    return out;
}

float Colored(ImDrawList* dl, float col, const std::string& cmd, size_t shown)
{
    const std::string s = cmd.substr(0, std::min(shown, cmd.size()));
    bool command = true;
    size_t i = 0;
    while (i < s.size()) {
        const char c = s[i];
        size_t j = i + 1;
        ImVec4 colour = kFore;
        if (c == ' ') { while (j < s.size() && s[j] == ' ') ++j; }
        else if (c == '\'' || c == '"') { while (j < s.size() && s[j] != c) ++j; if (j < s.size()) ++j; colour = kString; }
        else if (c == '|') { colour = kDark; command = true; }
        else if (c == '#') { j = s.size(); colour = kComment; }
        else {
            while (j < s.size() && s[j] != ' ' && s[j] != '|') ++j;
            if (c == '-') colour = kDark;
            else if (command) { colour = kYellow; command = false; }
        }
        Put(dl, col + (float)i, s.substr(i, j - i), colour);
        i = j;
    }
    return col + (float)s.size();
}

bool Command(ImDrawList* dl, const std::string& cmd)
{
    const float rate = 60.0f;
    const float length = cmd.size() / rate + 0.12f;
    const float t = Due(length);
    if (t < 0.0f) return false;
    const std::string prompt = PromptText();
    Put(dl, 0, prompt, kFore);
    const size_t shown = std::min(cmd.size(), (size_t)(t * rate));
    const float end = Colored(dl, (float)prompt.size(), cmd, shown);
    if (t < length) Cursor(dl, end);
    g_Y += g_Lh;
    return t >= length;
}

void Tagged(ImDrawList* dl, const char* tag, const std::string& text)
{
    for (const auto& l : Wrap(std::string(tag) + text, Cols()))
        if (!Line(dl, l, kYellow, &kBlack)) return;
}

void Error(ImDrawList* dl, const std::string& cmd, const std::string& message, const std::string& category, const std::string& id)
{
    std::vector<std::string> lines = Wrap(cmd + " : " + message, Cols());
    lines.push_back("At line:1 char:1");
    lines.push_back("+ " + cmd);
    lines.push_back("+ " + std::string(cmd.size(), '~'));
    lines.push_back("    + CategoryInfo          : " + category);
    lines.push_back("    + FullyQualifiedErrorId : " + id);
    for (const auto& l : lines)
        if (!Line(dl, l, kRed, &kBlack)) return;
}

struct Column { const char* head; int width; bool right; };

void Head(ImDrawList* dl, const std::vector<Column>& cols)
{
    for (int pass = 0; pass < 2; ++pass) {
        if (Due(0.01f) < 0.0f) return;
        float c = 0;
        for (const auto& col : cols) {
            const std::string s = pass == 0 ? std::string(col.head) : std::string(std::strlen(col.head), '-');
            Put(dl, col.right ? c + col.width - (float)s.size() : c, s, kFore);
            c += col.width + 1;
        }
        g_Y += g_Lh;
    }
}

bool Row(ImDrawList* dl, const char* key, const std::vector<Column>& cols, const std::vector<std::string>& cells,
    const std::vector<ImVec4>& colours, bool pressable = true)
{
    if (Due(0.01f) < 0.0f) return false;
    int total = -1;
    for (const auto& c : cols) total += c.width + 1;
    const ImVec2 p(X(0), g_Y);
    const ImVec2 size(total * g_Cw, g_Lh);
    Hit h = Press(key, p, size, pressable);
    if (h.hover > 0.01f) dl->AddRectFilled(p, p + size, C(kFore, h.hover));
    float c = 0;
    for (size_t i = 0; i < cols.size(); ++i) {
        const std::string s = Fit(i < cells.size() ? cells[i] : std::string(), cols[i].width);
        const ImVec4 fg = i < colours.size() ? colours[i] : kFore;
        Put(dl, cols[i].right ? c + cols[i].width - (float)s.size() : c, s, Mix(fg, kBack, h.hover));
        c += cols[i].width + 1;
    }
    g_Y += g_Lh;
    return h.pressed;
}

int Choices(ImDrawList* dl, const std::string& key, const std::vector<std::string>& labels, int def, unsigned disabled, bool keys)
{
    if (Due(0.01f) < 0.0f) return -1;
    std::vector<char> letter(labels.size(), 0);
    std::string used;
    for (size_t i = 0; i < labels.size(); ++i)
        for (char ch : labels[i]) {
            const char up = (char)std::toupper((unsigned char)ch);
            if (up >= 'A' && up <= 'Z' && used.find(up) == std::string::npos) { letter[i] = up; used += up; break; }
        }
    int picked = -1;
    float col = 0;
    const int cols = Cols();
    for (size_t i = 0; i < labels.size(); ++i) {
        const std::string seg = std::string("[") + (letter[i] ? letter[i] : '?') + "] " + labels[i];
        if (col > 0 && col + seg.size() + 2 > (size_t)cols) { g_Y += g_Lh; col = 0; }
        const bool on = !(disabled & (1u << i));
        const ImVec2 p(X(col), g_Y);
        const ImVec2 size(seg.size() * g_Cw, g_Lh);
        Hit h = Press((key + std::to_string(i)).c_str(), p, size, on);
        if (h.hover > 0.01f) dl->AddRectFilled(p, p + size, C(kFore, h.hover));
        const ImVec4 fg = !on ? kDark : ((int)i == def ? kYellow : kFore);
        Put(dl, col, seg, Mix(fg, kBack, h.hover));
        if (h.pressed) picked = (int)i;
        if (keys && on && letter[i] && ImGui::IsKeyPressed((ImGuiKey)(ImGuiKey_A + (letter[i] - 'A')), false)) picked = (int)i;
        col += (float)(seg.size() + 2);
    }
    const bool hasDefault = def >= 0 && def < (int)labels.size() && letter[def] && !(disabled & (1u << def));
    const std::string tail = hasDefault ? std::string("(default is \"") + letter[def] + "\"): " : std::string(": ");
    if (col > 0 && col + tail.size() > (size_t)cols) { g_Y += g_Lh; col = 0; }
    Put(dl, col, tail, kFore);
    Cursor(dl, col + (float)tail.size());
    if (keys && hasDefault && (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false))) picked = def;
    g_Y += g_Lh;
    return picked;
}

void ListLine(ImDrawList* dl, const std::string& label, const std::string& value, ImVec4 colour = kFore)
{
    std::string head = label;
    head.resize(7, ' ');
    head += ": ";
    const std::vector<std::string> lines = Wrap(value, Cols() - (int)head.size());
    for (size_t i = 0; i < lines.size(); ++i) {
        if (Due(0.01f) < 0.0f) return;
        if (i == 0) Put(dl, 0, head, kFore);
        Put(dl, (float)head.size(), lines[i], colour);
        g_Y += g_Lh;
    }
}

float Band(ImDrawList* dl, float top, const std::string& activity, const std::string& status, float fraction)
{
    const float h = g_Lh * 5.0f;
    dl->AddRectFilled(ImVec2(0, top), ImVec2(g_Con.Max.x, top + h), C(kBand));
    const float keep = g_Y;
    g_Y = top + g_Lh;
    Put(dl, 1, Fit(activity, Cols() - 2), kYellow);
    g_Y += g_Lh;
    Put(dl, 4, Fit(status, Cols() - 5), kYellow);
    g_Y += g_Lh;
    const int width = std::max(10, Cols() - 10);
    std::string bar((size_t)width, ' ');
    if (fraction >= 0.0f) {
        const int filled = (int)(Clamp01(fraction) * width + 0.5f);
        for (int i = 0; i < filled; ++i) bar[(size_t)i] = 'o';
    }
    else {
        const int at = (int)(T * 30.0f) % (width + 12) - 12;
        for (int i = 0; i < 12; ++i) if (at + i >= 0 && at + i < width) bar[(size_t)(at + i)] = 'o';
    }
    Put(dl, 4, "[" + bar + "]", kYellow);
    g_Y = keep;
    return h;
}

void TitleBar()
{
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float h = g_TitleH;
    dl->AddRectFilled(ImVec2(0, 0), ImVec2(W.x, h), C(Hex(0xFFFFFF)));
    const float is = std::floor(16.0f * S);
    const ImVec2 ip(std::floor(9.0f * S), std::floor((h - is) * 0.5f));
    dl->AddRectFilled(ip, ip + ImVec2(is, is), C(Hex(0x2671BE)), is * 0.18f);
    const float t = std::max(1.0f, S * 1.6f);
    dl->AddLine(ip + ImVec2(is * 0.24f, is * 0.28f), ip + ImVec2(is * 0.5f, is * 0.5f), C(kFore), t);
    dl->AddLine(ip + ImVec2(is * 0.5f, is * 0.5f), ip + ImVec2(is * 0.24f, is * 0.72f), C(kFore), t);
    dl->AddLine(ip + ImVec2(is * 0.55f, is * 0.74f), ip + ImVec2(is * 0.8f, is * 0.74f), C(kFore), t);
    const float tp = std::floor(12.5f * S);
    const bool tabs = V->screen == LauncherScreen::Dashboard || V->screen == LauncherScreen::Playing;
    if (!tabs) {
        Text(dl, g_LauncherFonts.ui, tp, ImVec2(ip.x + is + Px(8), std::floor((h - tp * V->textScale) * 0.5f) - 1), C(Hex(0x000000)), "Windows PowerShell");
    }
    if (tabs) {
        std::vector<LauncherPage> pages = { LauncherPage::Play, LauncherPage::Coop, LauncherPage::Map, LauncherPage::Factions, LauncherPage::Settings, LauncherPage::Logs };
        std::vector<std::string> names = { "Play", "Co-op (" + std::to_string(V->coop.size()) + ")", "Map", "Factions", "Settings", "Logs" };
        if (V->moderator) {
            pages.push_back(LauncherPage::Moderation);
            names.push_back("Moderation");
        }
        const int count = (int)pages.size();
        LauncherPage showing = V->page;
        if (showing == LauncherPage::Setup) {
            showing = LauncherPage::Play;
        }
        int at = 0;
        float x = ip.x + is + Px(10);
        for (int i = 0; i < count; ++i) {
            const float w = Measure(g_LauncherFonts.ui, tp, names[i]).x + Px(36);
            const ImVec2 a(x, Px(5));
            const ImVec2 b(x + w, h);
            Hit hit = Press(("ps_tab" + std::to_string(i)).c_str(), a, b - a);
            if (hit.pressed) {
                A->page = (int)pages[i];
            }
            ImVec4 fg = Hex(0x000000);
            if (pages[i] == showing) {
                at = i;
                dl->AddRectFilled(a, b, C(kBack), Px(6), ImDrawFlags_RoundCornersTop);
                fg = kFore;
            }
            else if (hit.hover > 0.01f) {
                dl->AddRectFilled(a, b, C(Hex(0xE5E5E5), hit.hover), Px(6), ImDrawFlags_RoundCornersTop);
            }
            Text(dl, g_LauncherFonts.ui, tp, ImVec2(x + Px(18), std::floor(Px(5) + (h - Px(5) - tp * V->textScale) * 0.5f)), C(fg), names[i]);
            x += w + Px(2);
        }
        const bool ctrl = ImGui::GetIO().KeyCtrl;
        if (ctrl && ImGui::IsKeyPressed(ImGuiKey_Tab, false) && !V->prompt.open) {
            int next = (at + 1) % count;
            if (ImGui::GetIO().KeyShift) {
                next = (at + count - 1) % count;
            }
            A->page = (int)pages[next];
        }
    }

    const float bw = std::floor(46.0f * S);
    const ImVec2 close(W.x - bw, 0), restore(W.x - bw * 2, 0), minimise(W.x - bw * 3, 0);
    Hit hc = Press("ps_close", close, ImVec2(bw, h));
    Hit hm = Press("ps_min", minimise, ImVec2(bw, h));
    dl->AddRectFilled(close, close + ImVec2(bw, h), C(Hex(0xE81123), hc.hover));
    dl->AddRectFilled(minimise, minimise + ImVec2(bw, h), C(Hex(0xE5E5E5), hm.hover));
    const float g = std::floor(5.0f * S);
    const float lw = std::max(1.0f, std::floor(S));
    const ImVec2 cc = close + ImVec2(bw, h) * 0.5f;
    const ImU32 xc = C(Mix(Hex(0x000000), Hex(0xFFFFFF), hc.hover));
    dl->AddLine(cc - ImVec2(g, g), cc + ImVec2(g, g), xc, lw);
    dl->AddLine(cc + ImVec2(-g, g), cc + ImVec2(g, -g), xc, lw);
    const ImVec2 mc = minimise + ImVec2(bw, h) * 0.5f;
    dl->AddLine(mc - ImVec2(g, 0), mc + ImVec2(g, 0), C(Hex(0x000000)), lw);
    const ImVec2 rc = restore + ImVec2(bw, h) * 0.5f;
    dl->AddRect(rc + ImVec2(-g, -g * 0.6f), rc + ImVec2(g * 0.6f, g), C(Hex(0x000000)), 0, 0, lw);
    dl->AddLine(rc + ImVec2(-g * 0.6f, -g), rc + ImVec2(g, -g), C(Hex(0x000000)), lw);
    dl->AddLine(rc + ImVec2(g, -g), rc + ImVec2(g, g * 0.6f), C(Hex(0x000000)), lw);
    if (hc.pressed) A->quit = true;
    if (hm.pressed) A->minimize = true;
}

void ScrollTrack(ImDrawList* dl, ImRect r)
{
    dl->AddRectFilled(r.Min, r.Max, C(Hex(0xF0F0F0)));
    const float w = r.GetWidth();
    const ImVec2 up(r.GetCenter().x, r.Min.y + w * 0.5f), down(r.GetCenter().x, r.Max.y - w * 0.5f);
    const float a = w * 0.2f;
    dl->AddTriangleFilled(up + ImVec2(-a, a * 0.5f), up + ImVec2(a, a * 0.5f), up + ImVec2(0, -a * 0.6f), C(Hex(0xA3A3A3)));
    dl->AddTriangleFilled(down + ImVec2(-a, -a * 0.5f), down + ImVec2(0, a * 0.6f), down + ImVec2(a, -a * 0.5f), C(Hex(0xA3A3A3)));
}

float BarWidth() { return std::floor(17.0f * S); }

void Banner(ImDrawList* dl)
{
    Line(dl, "Windows PowerShell", kFore);
    Line(dl, "New Vegas: Online launcher " + V->version + (V->operative.empty() ? std::string(".") : ", signed in as " + (V->username.empty() ? "operative " + V->operative : V->username) + "."), kFore);
    if (!V->edition.empty()) {
        const float y = g_Y;
        const float lw = EditionLogo(nullptr, ImVec2(), g_Lh);
        if (Line(dl, V->edition, kFore, nullptr, lw > 0.0f ? std::ceil(lw / g_Cw) + 1.0f : 0.0f)) EditionLogo(dl, ImVec2(X(0), y), g_Lh);
    }
    Blank();
}

bool Section(ImDrawList* dl, const std::string& name)
{
    if (!Line(dl, name, kYellow)) {
        return false;
    }
    return Line(dl, std::string(name.size(), '-'), kYellow);
}

struct Button {
    std::string label;
    std::string about;
    bool enabled = true;
};

int ButtonBar(ImDrawList* dl, const char* key, const std::vector<Button>& buttons)
{
    if (buttons.empty() || Due(0.01f) < 0.0f) {
        return -1;
    }
    float c = 0;
    int pressed = -1;
    int hovered = -1;
    for (size_t i = 0; i < buttons.size(); ++i) {
        const std::string label = "[ " + buttons[i].label + " ]";
        if (c > 0 && c + label.size() > (size_t)Cols()) {
            g_Y += g_Lh;
            c = 0;
        }
        const ImVec2 p(X(c), g_Y);
        const ImVec2 size(label.size() * g_Cw, g_Lh);
        Hit h = Press((std::string(key) + std::to_string(i)).c_str(), p, size, buttons[i].enabled);
        if (h.hovered) {
            hovered = (int)i;
        }
        if (h.hover > 0.01f) {
            dl->AddRectFilled(p, p + size, C(kFore, h.hover));
        }
        ImVec4 fg = kFore;
        if (i == 0) {
            fg = kYellow;
        }
        if (!buttons[i].enabled) {
            fg = kDark;
        }
        Put(dl, c, label, Mix(fg, kBack, h.hover));
        if (h.pressed) {
            pressed = (int)i;
        }
        c += (float)(label.size() + 2);
    }
    g_Y += g_Lh;
    int describe = 0;
    if (hovered >= 0) {
        describe = hovered;
    }
    Put(dl, 0, Fit(buttons[(size_t)describe].about, Cols()), kGray);
    g_Y += g_Lh;
    return pressed;
}

void Servers(ImDrawList* dl)
{
    if (!Section(dl, "NV:O servers")) {
        return;
    }
    const std::vector<Column> cols = { { "Name", 26, false }, { "Type", 7, false }, { "Players", 8, true }, { "Status", 10, false } };
    Head(dl, cols);
    for (size_t i = 0; i < V->servers.size(); ++i) {
        const ServerRow& s = V->servers[i];
        const bool sel = (int)i == V->selectedServer;
        std::string name = "  " + s.name;
        ImVec4 nameColour = kFore;
        if (sel) {
            name = "> " + s.name;
            nameColour = kYellow;
        }
        std::string type = "Public";
        if (s.tag == "TEST") {
            type = "Test";
        }
        std::string status = "No answer";
        ImVec4 statusColour = kDark;
        if (s.answered) {
            status = "Online";
            statusColour = kGreen;
        }
        const std::vector<std::string> cells = { name, type, std::to_string(s.players) + "/" + std::to_string(s.maxPlayers), status };
        const std::vector<ImVec4> colours = { nameColour, kFore, kFore, statusColour };
        if (Row(dl, ("ps_server" + std::to_string(i)).c_str(), cols, cells, colours)) {
            A->server = (int)i;
        }
    }
    if (!V->priorityText.empty()) {
        Line(dl, V->priorityText, kGray);
    }
    Blank();
}

void ModerationTable(ImDrawList* dl, float bottomTop)
{
    if (!Section(dl, "Fall-Net moderation (banned, timed out and kicked accounts)")) {
        return;
    }
    if (V->moderation.empty()) {
        std::string note = V->moderationNote;
        if (note.empty()) {
            note = "Nobody is banned, timed out or kicked.";
        }
        Line(dl, note, kGray);
        Blank();
        return;
    }
    const std::vector<Column> cols = { { "Name", 24, false }, { "State", 30, false }, { "Reason", 44, false }, { "By", 16, false } };
    Head(dl, cols);
    const int room = std::max(1, (int)((bottomTop - g_Y) / g_Lh) - 2);
    const int shown = std::min((int)V->moderation.size(), room);
    for (int i = 0; i < shown; ++i) {
        const ModRow& m = V->moderation[(size_t)i];
        std::string name = "  " + m.name;
        ImVec4 nameColour = kFore;
        if (i == V->selectedMod) {
            name = "> " + m.name;
            nameColour = kYellow;
        }
        ImVec4 stateColour = kYellow;
        if (m.kind == "banned") {
            stateColour = kRed;
        }
        const std::vector<std::string> cells = { name, m.state, m.reason, m.by };
        const std::vector<ImVec4> colours = { nameColour, stateColour, kFore, kGray };
        if (Row(dl, ("ps_mod" + std::to_string(i)).c_str(), cols, cells, colours)) {
            A->modPick = i;
        }
    }
    if (shown < (int)V->moderation.size()) {
        Line(dl, "... and " + std::to_string(V->moderation.size() - (size_t)shown) + " more.", kGray);
    }
}

void CoopServers(ImDrawList* dl, float bottomTop)
{
    if (!Section(dl, "Co-op servers (hosted by players)")) {
        return;
    }
    if (V->coop.empty()) {
        std::string note = V->coopNote;
        if (note.empty()) {
            note = "No co-op servers are up right now.";
        }
        Line(dl, note, kGray);
        Blank();
        return;
    }
    const std::vector<Column> cols = { { "Name", 30, false }, { "Players", 8, true }, { "Password", 8, false }, { "Mods", 34, false } };
    Head(dl, cols);
    const int room = std::max(1, (int)((bottomTop - g_Y) / g_Lh) - 2);
    const int shown = std::min((int)V->coop.size(), room);
    for (int i = 0; i < shown; ++i) {
        const ServerRow& s = V->coop[(size_t)i];
        const bool sel = i == V->selectedCoop;
        std::string name = "  " + s.name;
        ImVec4 nameColour = kFore;
        if (sel) {
            name = "> " + s.name;
            nameColour = kYellow;
        }
        std::string password = "No";
        ImVec4 passwordColour = kGray;
        if (s.locked) {
            password = "Yes";
            passwordColour = kYellow;
        }
        const std::vector<std::string> cells = { name, std::to_string(s.players) + "/" + std::to_string(s.maxPlayers), password, s.detail };
        const std::vector<ImVec4> colours = { nameColour, kFore, passwordColour, kGray };
        if (Row(dl, ("ps_coop" + std::to_string(i)).c_str(), cols, cells, colours)) {
            A->coopServer = i;
        }
    }
    if (shown < (int)V->coop.size()) {
        Line(dl, "... and " + std::to_string(V->coop.size() - (size_t)shown) + " more, with fewer players.", kGray);
    }
    Blank();
}

void SetupDetail(ImDrawList* dl, const SetupItem& it)
{
    Blank();
    ListLine(dl, "Check", it.name);
    ListLine(dl, "Status", it.status);
    if (!it.detail.empty()) {
        ListLine(dl, "Detail", it.detail);
    }
    if (!it.buttons.empty()) {
        Blank();
        unsigned disabled = 0;
        if (V->setupBusy) {
            disabled = ~0u;
        }
        const int picked = Choices(dl, "ps_setup_" + it.id, it.buttons, 0, disabled, false);
        if (picked >= 0) {
            A->setupId = it.id;
            A->setupButton = picked;
        }
    }
    Blank();
}

void SetupTable(ImDrawList* dl)
{
    static std::string open;
    if (!Section(dl, "Setup check (pick a line to see what to do)")) {
        return;
    }
    const std::vector<Column> cols = { { "Check", 19, false }, { "Status", 12, false }, { "Detail", std::max(20, Cols() - 33), false } };
    Head(dl, cols);
    for (const auto& it : V->setup) {
        std::string status;
        ImVec4 colour = kFore;
        switch (it.level) {
        case SetupLevel::Good: status = "OK"; colour = kGreen; break;
        case SetupLevel::Checking: status = std::string("Checking ") + "|/-\\"[(int)(T * 8.0f) % 4]; colour = kGray; break;
        case SetupLevel::Advice: status = "Advice"; colour = kCyan; break;
        case SetupLevel::Warning: status = "Warning"; colour = kYellow; break;
        case SetupLevel::Blocking: status = "Error"; colour = kRed; break;
        }
        std::string name = "  " + it.name;
        ImVec4 nameColour = kFore;
        if (open == it.id) {
            name = "> " + it.name;
            nameColour = kYellow;
        }
        if (Row(dl, ("ps_setup_row_" + it.id).c_str(), cols, { name, status, it.title }, { nameColour, colour, kGray })) {
            if (open == it.id) {
                open.clear();
            }
            else {
                open = it.id;
            }
        }
        if (open == it.id) {
            SetupDetail(dl, it);
        }
    }
    Blank();
}

void SettingsTable(ImDrawList* dl)
{
    if (!Section(dl, "Settings (click a value, or point at a row and use the Left and Right arrow keys)")) {
        return;
    }
    const std::vector<std::string> groups = SettingGroups();
    if (Due(0.01f) >= 0.0f) {
        float c = 0;
        for (size_t i = 0; i < groups.size(); ++i) {
            const std::string label = " " + groups[i] + " ";
            const ImVec2 p(X(c), g_Y);
            const ImVec2 size(label.size() * g_Cw, g_Lh);
            Hit h = Press(("ps_group" + std::to_string(i)).c_str(), p, size);
            float sel = h.hover;
            if (groups[i] == g_SettingsGroup) {
                sel = 1.0f;
            }
            if (sel > 0.01f) {
                dl->AddRectFilled(p, p + size, C(kFore, sel));
            }
            Put(dl, c, label, Mix(kFore, kBack, sel));
            if (h.pressed) {
                g_SettingsGroup = groups[i];
            }
            c += (float)(label.size() + 2);
        }
        g_Y += g_Lh;
    }
    Blank();
    const int nameW = 26;
    const int valueW = 38;
    const std::vector<Column> cols = { { "Setting", nameW, false }, { "Value", valueW, false }, { "", 8, false } };
    Head(dl, cols);
    std::string hovered;
    for (const SettingRow& r : V->settings) {
        if (r.group != g_SettingsGroup) {
            continue;
        }
        if (Due(0.01f) < 0.0f) {
            break;
        }
        const ImVec2 p(X(0), g_Y);
        const ImVec2 size((float)(nameW + valueW + 10) * g_Cw, g_Lh);
        Hit h = Press(("ps_set_" + r.id).c_str(), p, size);
        if (h.hovered) {
            hovered = r.id;
            SettingKeys(r);
        }
        if (h.hover > 0.01f) {
            dl->AddRectFilled(p, p + size, C(kFore, h.hover));
        }

        std::string value;
        ImVec4 colour = kFore;
        int barFrom = 0;
        int cells = 0;
        if (r.kind == SettingKind::Toggle) {
            value = SettingText(r);
            colour = kGray;
            if (r.value != 0) {
                colour = kGreen;
            }
        }
        if (r.kind == SettingKind::Bar) {
            cells = std::max(1, (r.maxValue - r.minValue) / std::max(1, r.step));
            const int filled = (r.value - r.minValue) / std::max(1, r.step);
            value = "[" + std::string((size_t)filled, '#') + std::string((size_t)(cells - filled), '-') + "] " + SettingText(r);
            barFrom = 1;
            colour = kCyan;
        }
        if (r.kind == SettingKind::Choice) {
            value = "< " + SettingText(r) + " >";
            colour = kYellow;
        }
        if (r.kind == SettingKind::Button) {
            value = "[ Run ]";
        }
        ImVec4 nameColour = kFore;
        std::string note;
        if (r.locked) {
            nameColour = kDark;
            colour = kDark;
            note = "Locked";
        }
        Put(dl, 0, Fit(r.label, nameW), Mix(nameColour, kBack, h.hover));
        Put(dl, (float)(nameW + 1), Fit(value, valueW), Mix(colour, kBack, h.hover));
        Put(dl, (float)(nameW + valueW + 2), note, Mix(kDark, kBack, h.hover));

        if (h.pressed) {
            const float col = (ImGui::GetIO().MousePos.x - X((float)(nameW + 1))) / g_Cw;
            int dir = 1;
            if (r.kind == SettingKind::Bar && col >= barFrom && col <= barFrom + cells) {
                SetBarAt(r, (col - barFrom) / (float)cells);
                dir = 0;
            }
            if (r.kind == SettingKind::Choice && col < value.size() * 0.5f) {
                dir = -1;
            }
            if (dir != 0) {
                StepSetting(r, dir);
            }
        }
        g_Y += g_Lh;
    }
    Blank();
    for (const auto& l : Wrap(SettingDetail(hovered), Cols())) {
        Line(dl, l, kGray);
    }
}

void PlayPage(ImDrawList* dl, float bottomTop)
{
    if (V->screen == LauncherScreen::Playing) {
        if (!Section(dl, "Session")) {
            return;
        }
        const std::vector<Column> cols = { { "Server", 26, false }, { "State", 9, false }, { "Elapsed", 8, true } };
        Head(dl, cols);
        const int secs = V->sessionSeconds;
        char elapsed[16];
        std::snprintf(elapsed, sizeof(elapsed), "%02d:%02d:%02d", secs / 3600, (secs / 60) % 60, secs % 60);
        Row(dl, "ps_session", cols, { V->playingOn, "Running", elapsed }, { kFore, kGreen, kFore }, false);
        Blank();
        for (const auto& l : Wrap("Keep this window open. When you quit the game it puts your game folder back the way it was. Settings can be changed while you play; the game picks them up within a second.", Cols())) {
            Line(dl, l, kFore);
        }
        Blank();
    }
    else {
        Servers(dl);
        SetupTable(dl);
    }
    const int room = (int)((bottomTop - g_Y) / g_Lh) - 2;
    if (room < 2 || !Section(dl, "Latest from the launcher (all of it on Logs)")) {
        return;
    }
    size_t from = 0;
    if (V->logs.size() > (size_t)room) {
        from = V->logs.size() - (size_t)room;
    }
    static const LogColours lc{ kFore, kYellow, kRed, kDark };
    for (size_t i = from; i < V->logs.size(); ++i) {
        const ImVec4 fg = LogColour(V->logs[i], lc);
        const bool marked = fg.x == kRed.x || fg.x == kYellow.x;
        const ImVec4* bg = nullptr;
        if (marked) {
            bg = &kBlack;
        }
        Line(dl, Fit(V->logs[i], Cols()), fg, bg);
    }
}

void TypedLine(float col)
{
    static char buffer[256] = "";
    ImGui::SetCursorScreenPos(ImVec2(X(col), g_Y + (g_Lh - g_Px * V->textScale) * 0.5f - Px(2)));
    ImGui::PushFont(Pick(F()), g_Px);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_Text, kYellow);
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_InputTextCursor, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0, Px(2)));
    ImGui::PushItemWidth(g_Con.Max.x - X(col));
    if (!V->prompt.open && !ImGui::IsAnyItemActive()) {
        ImGui::SetKeyboardFocusHere();
    }
    if (ImGui::InputText("##ps_input", buffer, sizeof(buffer), ImGuiInputTextFlags_EnterReturnsTrue)) {
        std::string typed = buffer;
        while (!typed.empty() && typed.back() == ' ') {
            typed.pop_back();
        }
        while (!typed.empty() && typed.front() == ' ') {
            typed.erase(0, 1);
        }
        buffer[0] = '\0';
        const std::string low = Upper(typed);
        if (low == "CLS" || low == "CLEAR" || low == "CLEAR-HOST") {
            A->command = "clear";
        }
        else if (!typed.empty()) {
            A->command = typed;
        }
    }
    int caret = (int)std::strlen(buffer);
    if (ImGuiInputTextState* state = ImGui::GetInputTextState(ImGui::GetItemID())) {
        caret = state->GetCursorPos();
    }
    ImGui::PopItemWidth();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(6);
    ImGui::PopFont();
    Cursor(ImGui::GetWindowDrawList(), col + (float)caret);
}

void Dashboard(ImDrawList* dl)
{
    std::vector<Button> buttons;
    const bool playing = V->screen == LauncherScreen::Playing;
    if (!playing && (V->page == LauncherPage::Play || V->page == LauncherPage::Setup || V->page == LauncherPage::Coop)) {
        const ServerRow* s = Selected();
        Button join;
        join.label = V->joinLabel;
        if (join.label.empty()) {
            join.label = "Join";
        }
        join.enabled = V->canJoin;
        join.about = "Joins the picked server.";
        if (s) {
            join.about = "Joins " + s->name + ", " + std::to_string(s->players) + " of " + std::to_string(s->maxPlayers) + " players online.";
        }
        if (!V->canJoin) {
            std::string why = V->joinBlockedBecause;
            if (why.empty()) {
                why = "the server is full";
            }
            join.about = "Cannot join now: " + why + ".";
        }
        buttons.push_back(join);
        if (V->page != LauncherPage::Coop) {
            buttons.push_back({ "Check setup again", "Checks xNVSE, the 4GB patch, Fallout.ini and the rest again.", !V->setupBusy });
            buttons.push_back({ "Fall-Net account", "Your Fall-Net account: password, email, Steam and Discord.", true });
            buttons.push_back({ "Sign out", "Signs out of this launcher.", true });
            buttons.push_back({ "Exit", "Closes the launcher.", true });
        }
    }
    const bool web = V->page == LauncherPage::Map || V->page == LauncherPage::Factions;
    if (web && !V->offline) {
        buttons.push_back({ "Open in your browser", "Opens this page in your own browser.", true });
    }
    const bool moderation = V->page == LauncherPage::Moderation;
    if (moderation) {
        std::string lift = LiftLabel();
        bool canLift = !lift.empty() && !V->moderationBusy;
        if (lift.empty()) {
            lift = "Lift";
        }
        buttons.push_back({ "Ban", "Bans a Fall-Net account from NV:O until it is unbanned. It is taken out of the game at once.", !V->moderationBusy });
        buttons.push_back({ "Time out", "Keeps a Fall-Net account out of NV:O for a number of minutes.", !V->moderationBusy });
        buttons.push_back({ "Kick", "Takes a player out of the game; they can join again in 10 minutes.", !V->moderationBusy });
        buttons.push_back({ lift, "Lifts the picked person's ban, timeout or kick.", canLift });
        buttons.push_back({ "Refresh", "Loads the list again.", !V->moderationBusy });
    }
    float bottomTop = g_Con.Max.y;
    if (!buttons.empty()) {
        bottomTop = g_Con.Max.y - g_Lh * 4.0f;
    }

    ImGui::PushClipRect(g_Con.Min, ImVec2(W.x, bottomTop), true);
    Banner(dl);
    if (V->page == LauncherPage::Coop) {
        CoopServers(dl, bottomTop);
    }
    else if (V->page == LauncherPage::Settings) {
        SettingsTable(dl);
    }
    else if (moderation) {
        ModerationTable(dl, bottomTop);
    }
    else if (web) {
        std::string heading = "Live map (ngnm.newvegasonline.com/map.html)";
        const char* page = "map";
        if (V->page == LauncherPage::Factions) {
            heading = "Factions (ngnm.newvegasonline.com/factions.html)";
            page = "factions";
        }
        if (Section(dl, heading)) {
            const ImRect r(ImVec2(g_Con.Min.x, g_Y + g_Lh * 0.5f), ImVec2(g_Con.Max.x, bottomTop - g_Lh * 0.5f));
            WebPage(dl, r, page, F(), g_Px, kFore, kGray);
        }
    }
    else if (V->page == LauncherPage::Logs) {
        if (Section(dl, "Everything the launcher has done this session")) {
            const float boxH = bottomTop - g_Y - g_Lh * 2.0f;
            static const LogColours lc{ kFore, kYellow, kRed, kDark };
            LogBox("##ps_log", ImVec2(g_Con.Min.x, g_Y), ImVec2(W.x - g_Con.Min.x, boxH), F(), g_Px, lc, Hex(0xCDCDCD), Hex(0xF0F0F0), 0.0f, BarWidth());
            g_Y += boxH + g_Lh * 0.5f;
            if (Due(0.01f) >= 0.0f) {
                const std::string prompt = PromptText();
                Put(dl, 0, prompt, kFore);
                TypedLine((float)prompt.size());
                g_Y += g_Lh;
            }
        }
    }
    else {
        PlayPage(dl, bottomTop);
    }
    ImGui::PopClipRect();

    if (buttons.empty()) {
        return;
    }
    g_Y = bottomTop + g_Lh;
    const int picked = ButtonBar(dl, "ps_button", buttons);
    if (web) {
        if (picked == 0) {
            A->webInBrowser = true;
        }
        return;
    }
    if (moderation) {
        const char* actions[] = { "ban", "timeout", "kick", "lift", "refresh" };
        if (picked >= 0 && picked < 5) {
            A->modAction = actions[picked];
        }
        return;
    }
    if (picked == 0) {
        A->join = true;
    }
    if (picked == 1) {
        A->recheckSetup = true;
    }
    if (picked == 2) {
        A->account = true;
    }
    if (picked == 3) {
        A->signOut = true;
    }
    if (picked == 4) {
        A->quit = true;
    }
}

void Boot(ImDrawList* dl)
{
    const float band = Band(dl, g_Con.Min.y, "Start-NVOLauncher", "Starting up", -1.0f);
    g_Y = g_Con.Min.y + band + g_Lh;
    Banner(dl);
    if (!Command(dl, "Start-NVOLauncher -Verbose")) return;
    const int room = std::max(1, (int)((g_Con.Max.y - g_Y) / g_Lh) - 2);
    const size_t from = V->logs.size() > (size_t)room ? V->logs.size() - (size_t)room : 0;
    for (size_t i = from; i < V->logs.size(); ++i) Tagged(dl, "VERBOSE: ", V->logs[i]);
    if (!g_Held) Cursor(dl, 0);
}

void Terms(ImDrawList* dl)
{
    if (!Command(dl, "Get-Help about_NVO_Terms -Full")) return;
    Blank();
    const char* preamble[] = { "TOPIC", "    about_NVO_Terms", "", "SHORT DESCRIPTION",
        "    The terms and rules of New Vegas: Online, agreed to once for every download of the launcher.", "", "LONG DESCRIPTION" };
    for (const char* l : preamble) if (!Line(dl, l, kFore)) return;
    const float bottom = g_Con.Max.y - g_Lh * 4.0f;
    TermsStyle st{ F(), g_Px, kFore, F(), g_Px, kFore, F(), g_Px, kGray, Hex(0xCDCDCD), true };
    st.headIndent = 4.0f * g_Cw;
    st.bodyIndent = 8.0f * g_Cw;
    st.bar = BarWidth();
    st.track = Hex(0xF0F0F0);
    st.barRounding = 0.0f;
    if (Due(0.01f) < 0.0f) return;
    const bool seen = TermsBox("##ps_terms", ImVec2(g_Con.Min.x, g_Y + g_Lh * 0.5f), ImVec2(W.x - g_Con.Min.x, bottom - g_Y - g_Lh), st, nullptr);
    g_Y = bottom + g_Lh * 0.5f;
    if (V->termsReadOnly) {
        if (Choices(dl, "ps_terms_back", { "Back" }, 0, 0, true) == 0 || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) A->closeTerms = true;
        return;
    }
    Line(dl, seen ? "Do you agree to the terms and rules of New Vegas: Online?"
                  : "Do you agree to the terms and rules of New Vegas: Online? Scroll to the end of them to agree.", kFore);
    const int picked = Choices(dl, "ps_terms", { "I agree", "Decline and close the launcher" }, seen ? 0 : -1, seen ? 0u : 1u, true);
    if (picked == 0) A->acceptTerms = true;
    if (picked == 1) A->declineTerms = true;
}

void Folder(ImDrawList* dl)
{
    Banner(dl);
    if (!Command(dl, "Set-NVOGameFolder")) return;
    Error(dl, "Set-NVOGameFolder", V->message, "ObjectNotFound: (FalloutNV.exe:String) [Set-NVOGameFolder], ItemNotFoundException", "GameFolderNotFound");
    Blank();
    Line(dl, "Where is Fallout: New Vegas?", kFore);
    for (const auto& l : Wrap("Choose the folder the game is installed in, the one FalloutNV.exe is in.", Cols())) Line(dl, l, kFore);
    const int picked = Choices(dl, "ps_folder", { "Browse...", "Exit" }, 0, 0, true);
    if (picked == 0) A->chooseFolder = true;
    if (picked == 1) A->quit = true;
}

void Login(ImDrawList* dl)
{
    const bool waiting = V->screen == LauncherScreen::Waiting;
    if (waiting) g_Y = g_Con.Min.y + Band(dl, g_Con.Min.y, "Connect-NVOAccount", "Waiting for your browser", -1.0f) + g_Lh;
    Banner(dl);
    if (!Command(dl, waiting ? "Connect-NVOAccount -" + (V->waitingFor.empty() ? std::string("Steam") : V->waitingFor) : std::string("Connect-NVOAccount"))) return;
    if (!V->message.empty() && !waiting)
        Error(dl, "Connect-NVOAccount", V->message, "AuthenticationError: (:) [Connect-NVOAccount], LoginException", "LoginRefused");
    Blank();
    if (waiting) {
        for (const auto& l : Wrap("Finish logging in on the page that just opened. This window carries on by itself once you have.", Cols()))
            Line(dl, l, kFore);
        if (!g_Held) Cursor(dl, 0);
        return;
    }
    Line(dl, "Sign in to New Vegas: Online", kFore);
    for (const auto& l : Wrap("Log in with your Fall-Net username and password, or with a Steam or Discord account linked to it. "
                              "New players create a Fall-Net account: no Steam or Discord needed.", Cols()))
        Line(dl, l, kFore);
    const int picked = Choices(dl, "ps_login", { "Log in", "Create a Fall-Net account", "Forgot password", "Steam login", "Discord login", "Exit" }, 0, 0, true);
    if (picked == 0) A->login = true;
    if (picked == 1) A->signUp = true;
    if (picked == 2) A->forgotPassword = true;
    if (picked == 3) A->loginSteam = true;
    if (picked == 4) A->loginDiscord = true;
    if (picked == 5) A->quit = true;
}

void Launching(ImDrawList* dl)
{
    const ServerRow* s = Selected();
    const int cur = std::max(0, std::min(V->currentStep, (int)V->steps.size() - 1));
    const float shown = Follow("ps_progress", V->progress, 5.0f);
    char pct[24];
    std::snprintf(pct, sizeof(pct), " (%d%%)", (int)(shown * 100.0f + 0.5f));
    const std::string step = V->steps.empty() ? std::string("Working") : V->steps[(size_t)cur];
    g_Y = g_Con.Min.y + Band(dl, g_Con.Min.y, "Join-NVOServer", step + pct, shown) + g_Lh;
    if (!Command(dl, "Join-NVOServer -Name '" + (s ? s->name : std::string("No Gods, No Masters")) + "'")) return;
    for (int i = 0; i < cur && i < (int)V->steps.size(); ++i) Tagged(dl, "VERBOSE: ", V->steps[(size_t)i]);
    Tagged(dl, "VERBOSE: ", step + "...");
    for (const auto& l : Wrap(V->actionText, Cols() - 4)) Line(dl, "    " + l, kDark);
    if (!g_Held) Cursor(dl, 0);
    if (!V->tip.empty()) {
        g_Y = g_Con.Max.y - g_Lh * 2.0f;
        const float tf = Smooth(SinceChanged("ps_tip", V->tip) / 0.6f);
        Text(dl, F(), g_Px, ImVec2(X(0), g_Y + (g_Lh - g_Px) * 0.5f), C(kComment, tf), Fit("# " + V->tip, Cols()));
    }
    ImGui::SetMouseCursor(ImGuiMouseCursor_Progress);
}


void Prompt()
{
    const SetupPrompt& pr = V->prompt;
    BeginLayer("##ps_prompt");
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float in = Smooth(SinceChanged("ps_prompt", pr.id) / 0.15f);
    dl->AddRectFilled(ImVec2(0, g_TitleH), ImVec2(g_Con.Max.x, W.y), C(kBack, 0.6f * in));

    std::vector<std::string> body = Wrap(pr.body, Cols());
    const size_t most = 12;
    std::vector<std::string> extra;
    for (size_t i = 0; i < pr.lines.size() && i < most; ++i) extra.push_back("    " + Fit(pr.lines[i], Cols() - 4));
    if (pr.lines.size() > most) extra.push_back("    ... and " + std::to_string(pr.lines.size() - most) + " more");
    const float lines = 1.0f + (float)body.size() + (float)extra.size() + (extra.empty() ? 0.0f : 1.0f) + 3.0f + 2.0f * (float)pr.fields.size();
    const float top = g_Con.Max.y - lines * g_Lh;
    dl->AddRectFilled(ImVec2(0, top - g_Lh * 0.5f), ImVec2(g_Con.Max.x, W.y), C(kBack));

    g_Y = top;
    g_Due = -1000.0f;
    g_Held = false;
    Line(dl, pr.title, pr.level == SetupLevel::Blocking ? kRed : pr.level == SetupLevel::Warning ? kYellow : kFore);
    for (const auto& l : body) Line(dl, l, kFore);
    if (!extra.empty()) {
        Blank();
        for (const auto& l : extra) Line(dl, l, kGray);
    }
    Blank();
    for (size_t i = 0; i < pr.fields.size(); ++i) {
        if (PromptInput(i, ImVec2(X(0), g_Y), (float)std::min(Cols(), 60) * g_Cw, F(), g_Px, kYellow, kBlack, kDark) && !pr.buttons.empty())
            PromptPressed(0);
        g_Y += g_Lh * 2.0f;
    }
    const int picked = Choices(dl, "ps_prompt_" + pr.id, pr.buttons, 0, 0, pr.fields.empty());
    if (picked >= 0) PromptPressed(picked);
    EndLayer();
}

void Draw()
{
    g_Px = std::floor(16.0f * S);
    g_Cw = Measure(F(), g_Px, "M").x;
    g_Lh = std::floor(g_Px * V->textScale * 1.2f);
    g_TitleH = std::floor(31.0f * S);
    const float bar = BarWidth();
    g_Con = ImRect(ImVec2(Px(6), g_TitleH + Px(4)), ImVec2(W.x - bar - Px(4), W.y - Px(6)));
    g_Y = g_Con.Min.y;
    g_Due = 0.15f;
    g_Held = false;
    const float sinceView = SinceChanged("ps_view", std::to_string((int)V->page));
    if (V->screen == LauncherScreen::Dashboard && sinceView < V->screenTime) g_Due += V->screenTime - sinceView;

    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(ImVec2(0, g_TitleH), W, C(kBack));
    ScrollTrack(dl, ImRect(ImVec2(W.x - bar, g_TitleH), W));
    TitleBar();

    switch (V->screen) {
    case LauncherScreen::Boot: Boot(dl); break;
    case LauncherScreen::Terms: Terms(dl); break;
    case LauncherScreen::Folder: Folder(dl); break;
    case LauncherScreen::Login:
    case LauncherScreen::Waiting: Login(dl); break;
    case LauncherScreen::Dashboard: Dashboard(dl); break;
    case LauncherScreen::Launching: Launching(dl); break;
    case LauncherScreen::Playing: Dashboard(dl); break;
    }

    if (V->appTime < 0.3f) ImGui::GetForegroundDrawList()->AddRectFilled(ImVec2(0, 0), W, IM_COL32(0, 0, 0, (int)(255 * (1.0f - EaseOut(V->appTime / 0.3f)))));
}

}

namespace modern {

const ImVec4 kBg = Hex(0x0B0C0E);
const ImVec4 kRail = Hex(0x0F1114);
const ImVec4 kCard = Hex(0x15171C);
const ImVec4 kCard2 = Hex(0x1C1F26);
const ImVec4 kLine = ImVec4(1, 1, 1, 0.07f);
const ImVec4 kText = Hex(0xEDEEF0);
const ImVec4 kMuted = Hex(0x9AA0A9);
const ImVec4 kFaint = Hex(0x5F656E);
const ImVec4 kAccent = Hex(0xFFB233);
const ImVec4 kAccentDeep = Hex(0xFF8A1F);
const ImVec4 kGood = Hex(0x3DDC84);
const ImVec4 kWarn = Hex(0xFFB020);
const ImVec4 kBad = Hex(0xFF5A5A);
const ImVec4 kBlue = Hex(0x5AA9FF);

ImFont* UI() { return g_LauncherFonts.ui; }
ImFont* Semi() { return g_LauncherFonts.uiSemibold ? g_LauncherFonts.uiSemibold : g_LauncherFonts.ui; }
ImFont* Bold() { return g_LauncherFonts.uiBold ? g_LauncherFonts.uiBold : g_LauncherFonts.ui; }
ImFont* Display() { return g_LauncherFonts.display ? g_LauncherFonts.display : Bold(); }
ImFont* Mono() { return g_LauncherFonts.mono ? g_LauncherFonts.mono : g_LauncherFonts.terminal; }

int g_Page = 0;

const LauncherPage kPages[] = { LauncherPage::Play, LauncherPage::Setup, LauncherPage::Settings, LauncherPage::Logs, LauncherPage::Coop, LauncherPage::Map, LauncherPage::Factions, LauncherPage::Moderation };

ImVec4 LevelColour(SetupLevel l)
{
    switch (l) {
    case SetupLevel::Good: return kGood;
    case SetupLevel::Checking: return kMuted;
    case SetupLevel::Advice: return kBlue;
    case SetupLevel::Warning: return kWarn;
    case SetupLevel::Blocking: return kBad;
    }
    return kMuted;
}

void Shadow(ImDrawList* dl, ImRect r, float rounding, float spread, float alpha, ImVec2 offset = ImVec2(0, 0))
{
    for (int i = 1; i <= 6; ++i) {
        const float g = spread * i / 6.0f;
        dl->AddRectFilled(r.Min - ImVec2(g, g) + offset, r.Max + ImVec2(g, g) + offset, IM_COL32(0, 0, 0, (int)(255 * alpha * (1.0f - i / 7.0f) / 4.0f)), rounding + g);
    }
}

void GlowRect(ImDrawList* dl, ImRect r, float rounding, float spread, ImVec4 col, float alpha)
{
    for (int i = 1; i <= 6; ++i) {
        const float g = spread * i / 6.0f;
        dl->AddRect(r.Min - ImVec2(g, g), r.Max + ImVec2(g, g), C(col, alpha * (1.0f - i / 7.0f) * 0.5f), rounding + g, 0, Px(2));
    }
}

void Spinner(ImDrawList* dl, ImVec2 c, float r, ImVec4 col, float thickness)
{
    const float a = T * 5.0f;
    dl->PathClear();
    dl->PathArcTo(c, r, a, a + kPi * 1.4f, 24);
    dl->PathStroke(C(col), 0, thickness);
}

bool Btn(const char* key, ImRect r, const std::string& label, int kind = 1, bool enabled = true, float px = 0.0f)
{
    if (px <= 0.0f) px = Px(16);
    Hit h = Press(key, r.Min, r.GetSize(), enabled);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float round = std::min(r.GetHeight() * 0.5f, Px(12));
    const float lift = -Px(1.5f) * h.hover + Px(1) * h.down;
    r.Translate(ImVec2(0, lift));
    ImVec4 fill, text = kText, border = ImVec4(0, 0, 0, 0);
    if (!enabled) { fill = kCard2; text = kFaint; }
    else if (kind == 0) { fill = Mix(kAccent, Hex(0xFFC964), h.hover * 0.6f); text = Hex(0x1A1205); }
    else if (kind == 3) { fill = Mix(ImVec4(kBad.x, kBad.y, kBad.z, 0.14f), ImVec4(kBad.x, kBad.y, kBad.z, 0.28f), h.hover); text = Mix(kBad, Hex(0xFFD0D0), h.hover); }
    else if (kind == 2) { fill = ImVec4(1, 1, 1, 0.05f * h.hover); text = Mix(kMuted, kText, h.hover); }
    else { fill = Mix(kCard2, Hex(0x262A33), h.hover); border = Mix(kLine, ImVec4(1, 1, 1, 0.14f), h.hover); }
    if (enabled && kind == 0) Shadow(dl, r, round, Px(10), 0.5f + 0.3f * h.hover, ImVec2(0, Px(3)));
    dl->AddRectFilled(r.Min, r.Max, C(fill), round);
    if (enabled && kind == 0) dl->AddRectFilled(r.Min, ImVec2(r.Max.x, r.Min.y + r.GetHeight() * 0.5f), IM_COL32(255, 255, 255, 26), round, ImDrawFlags_RoundCornersTop);
    if (border.w > 0) dl->AddRect(r.Min, r.Max, C(border), round, 0, Px(1));
    const ImVec2 ts = Measure(Semi(), px, label);
    Text(dl, Semi(), px, r.GetCenter() - ts * 0.5f, C(text), label);
    return h.pressed;
}

bool Toggle(const char* key, ImVec2 p, bool on, bool enabled = true)
{
    const ImVec2 size(Px(46), Px(26));
    Hit h = Press(key, p, size, enabled);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float k = Follow((std::string(key) + "_k").c_str(), on ? 1.0f : 0.0f, 16.0f);
    const ImVec4 track = enabled ? Mix(Hex(0x2A2E37), kAccent, k) : Hex(0x1E2128);
    dl->AddRectFilled(p, p + size, C(track), size.y * 0.5f);
    const float r = size.y * 0.5f - Px(3);
    const ImVec2 c(p.x + size.y * 0.5f + (size.x - size.y) * k, p.y + size.y * 0.5f);
    dl->AddCircleFilled(c + ImVec2(0, Px(1)), r, IM_COL32(0, 0, 0, 70));
    dl->AddCircleFilled(c, r * (1.0f + 0.08f * h.hover), C(enabled ? kText : kFaint));
    return h.pressed;
}

void Pill(ImDrawList* dl, ImVec2 p, const std::string& s, ImVec4 col, float px, bool dot = false)
{
    const ImVec2 ts = Measure(Semi(), px, s);
    const float padX = Px(10), h = px * 1.7f;
    const float dotW = dot ? Px(14) : 0.0f;
    const ImRect r(p, p + ImVec2(ts.x + padX * 2 + dotW, h));
    dl->AddRectFilled(r.Min, r.Max, C(col, 0.14f), h * 0.5f);
    if (dot) {
        const ImVec2 dc(r.Min.x + padX + Px(4), r.GetCenter().y);
        dl->AddCircleFilled(dc, Px(4) + Px(3) * Wave(3.0f), C(col, 0.25f));
        dl->AddCircleFilled(dc, Px(4), C(col));
    }
    Text(dl, Semi(), px, ImVec2(r.Min.x + padX + dotW, r.GetCenter().y - ts.y * 0.5f), C(col), s);
}

float PillWidth(const std::string& s, float px, bool dot = false) { return Measure(Semi(), px, s).x + Px(20) + (dot ? Px(14) : 0.0f); }

void Card(ImDrawList* dl, ImRect r, float round = 0.0f, float lift = 0.0f)
{
    if (round <= 0.0f) round = Px(16);
    Shadow(dl, r, round, Px(14) + Px(8) * lift, 0.45f + 0.25f * lift, ImVec2(0, Px(6)));
    dl->AddRectFilled(r.Min, r.Max, C(kCard), round);
    dl->AddRect(r.Min, r.Max, C(Mix(kLine, ImVec4(1, 1, 1, 0.12f), lift)), round, 0, Px(1));
}

void Art(ImDrawList* dl, ImRect r, ImTextureID tex, ImVec2 texSize, float round = 0.0f, ImDrawFlags flags = 0, float alpha = 1.0f, float anchorX = 0.5f)
{
    if (!tex || texSize.x <= 0 || texSize.y <= 0) {
        dl->AddRectFilledMultiColor(r.Min, r.Max, C(Hex(0x2A1C0A)), C(Hex(0x14100A)), C(kBg), C(kBg));
        return;
    }
    const float boxAspect = r.GetWidth() / std::max(1.0f, r.GetHeight());
    const float texAspect = texSize.x / texSize.y;
    ImVec2 uv0(0, 0), uv1(1, 1);
    if (texAspect > boxAspect) { const float w = boxAspect / texAspect; uv0.x = (1 - w) * anchorX; uv1.x = uv0.x + w; }
    else { const float h = texAspect / boxAspect; uv0.y = (1 - h) * 0.35f; uv1.y = uv0.y + h; }
    const float zoom = 1.0f / (1.06f + 0.03f * std::sin(T * 0.07f));
    const ImVec2 mid = (uv0 + uv1) * 0.5f + ImVec2(0.012f * std::sin(T * 0.05f), 0.008f * std::cos(T * 0.04f));
    const ImVec2 half = (uv1 - uv0) * 0.5f * zoom;
    uv0 = mid - half; uv1 = mid + half;
    if (round > 0.0f) dl->AddImageRounded((ImTextureRef)tex, r.Min, r.Max, uv0, uv1, C(ImVec4(1, 1, 1, 1), alpha), round, flags);
    else dl->AddImage((ImTextureRef)tex, r.Min, r.Max, uv0, uv1, C(ImVec4(1, 1, 1, 1), alpha));
}

void Logo(ImDrawList* dl, ImVec2 c, float size, float alpha = 1.0f)
{
    const ImRect r(c - ImVec2(size, size) * 0.5f, c + ImVec2(size, size) * 0.5f);
    GlowRect(dl, r, size * 0.28f, Px(10), kAccent, 0.35f * alpha);
    dl->AddRectFilled(r.Min, r.Max, C(kAccent, alpha), size * 0.28f);
    dl->AddRectFilled(r.Min, ImVec2(r.Max.x, r.GetCenter().y), IM_COL32(255, 255, 255, (int)(40 * alpha)), size * 0.28f, ImDrawFlags_RoundCornersTop);
    const ImVec2 ts = Measure(Display(), size * 0.5f, "NV");
    Text(dl, Display(), size * 0.5f, c - ts * 0.5f, C(Hex(0x1A1205), alpha), "NV");
}

enum class Glyph { Play, Setup, Settings, Logs, Power, Minus, Close, Folder, Check, Alert, Cross, People, Map, Flag, Gavel };

void DrawGlyph(ImDrawList* dl, ImVec2 c, float s, Glyph g, ImVec4 col, float thick = 0.0f)
{
    if (thick <= 0.0f) thick = Px(2);
    const ImU32 u = C(col);
    switch (g) {
    case Glyph::Play:
        dl->AddTriangleFilled(c + ImVec2(-s * 0.32f, -s * 0.4f), c + ImVec2(s * 0.42f, 0), c + ImVec2(-s * 0.32f, s * 0.4f), u);
        break;
    case Glyph::Setup:
        dl->PathClear();
        dl->PathLineTo(c + ImVec2(0, -s * 0.48f));
        dl->PathLineTo(c + ImVec2(s * 0.4f, -s * 0.3f));
        dl->PathLineTo(c + ImVec2(s * 0.36f, s * 0.12f));
        dl->PathLineTo(c + ImVec2(0, s * 0.48f));
        dl->PathLineTo(c + ImVec2(-s * 0.36f, s * 0.12f));
        dl->PathLineTo(c + ImVec2(-s * 0.4f, -s * 0.3f));
        dl->PathStroke(u, ImDrawFlags_Closed, thick);
        dl->AddLine(c + ImVec2(-s * 0.16f, 0), c + ImVec2(-s * 0.02f, s * 0.14f), u, thick);
        dl->AddLine(c + ImVec2(-s * 0.02f, s * 0.14f), c + ImVec2(s * 0.2f, -s * 0.14f), u, thick);
        break;
    case Glyph::Settings:
        for (int i = 0; i < 8; ++i) {
            const float a = i * kPi / 4.0f;
            dl->AddLine(c + ImVec2(std::cos(a), std::sin(a)) * s * 0.3f, c + ImVec2(std::cos(a), std::sin(a)) * s * 0.48f, u, thick * 1.6f);
        }
        dl->AddCircle(c, s * 0.3f, u, 0, thick);
        dl->AddCircle(c, s * 0.12f, u, 0, thick);
        break;
    case Glyph::Logs:
        for (int i = 0; i < 4; ++i) dl->AddLine(c + ImVec2(-s * 0.4f, -s * 0.33f + i * s * 0.22f), c + ImVec2(s * (i == 3 ? 0.05f : 0.4f), -s * 0.33f + i * s * 0.22f), u, thick);
        break;
    case Glyph::Power:
        dl->PathClear();
        dl->PathArcTo(c, s * 0.38f, -kPi * 0.5f + 0.7f, kPi * 1.5f - 0.7f, 24);
        dl->PathStroke(u, 0, thick);
        dl->AddLine(c + ImVec2(0, -s * 0.48f), c + ImVec2(0, -s * 0.05f), u, thick);
        break;
    case Glyph::Minus:
        dl->AddLine(c - ImVec2(s * 0.35f, 0), c + ImVec2(s * 0.35f, 0), u, thick);
        break;
    case Glyph::Close:
    case Glyph::Cross:
        dl->AddLine(c - ImVec2(s * 0.32f, s * 0.32f), c + ImVec2(s * 0.32f, s * 0.32f), u, thick);
        dl->AddLine(c + ImVec2(-s * 0.32f, s * 0.32f), c + ImVec2(s * 0.32f, -s * 0.32f), u, thick);
        break;
    case Glyph::Folder:
        dl->AddRectFilled(c + ImVec2(-s * 0.48f, -s * 0.34f), c + ImVec2(-s * 0.05f, -s * 0.18f), u, Px(2));
        dl->AddRectFilled(c + ImVec2(-s * 0.48f, -s * 0.24f), c + ImVec2(s * 0.48f, s * 0.38f), u, Px(4));
        break;
    case Glyph::Check:
        dl->AddLine(c + ImVec2(-s * 0.3f, 0), c + ImVec2(-s * 0.08f, s * 0.22f), u, thick);
        dl->AddLine(c + ImVec2(-s * 0.08f, s * 0.22f), c + ImVec2(s * 0.32f, -s * 0.22f), u, thick);
        break;
    case Glyph::Alert:
        dl->AddLine(c + ImVec2(0, -s * 0.28f), c + ImVec2(0, s * 0.08f), u, thick);
        dl->AddCircleFilled(c + ImVec2(0, s * 0.26f), thick * 0.8f, u);
        break;
    case Glyph::People:
        dl->AddCircle(c + ImVec2(-s * 0.14f, -s * 0.18f), s * 0.15f, u, 0, thick);
        dl->AddCircle(c + ImVec2(s * 0.22f, -s * 0.1f), s * 0.12f, u, 0, thick);
        dl->PathArcTo(c + ImVec2(-s * 0.14f, s * 0.42f), s * 0.28f, kPi, kPi * 2.0f, 16);
        dl->PathStroke(u, 0, thick);
        dl->PathArcTo(c + ImVec2(s * 0.24f, s * 0.38f), s * 0.2f, kPi * 1.2f, kPi * 2.0f, 12);
        dl->PathStroke(u, 0, thick);
        break;
    case Glyph::Map:
        dl->PathClear();
        dl->PathLineTo(c + ImVec2(-s * 0.45f, -s * 0.32f));
        dl->PathLineTo(c + ImVec2(-s * 0.15f, -s * 0.42f));
        dl->PathLineTo(c + ImVec2(s * 0.15f, -s * 0.32f));
        dl->PathLineTo(c + ImVec2(s * 0.45f, -s * 0.42f));
        dl->PathLineTo(c + ImVec2(s * 0.45f, s * 0.32f));
        dl->PathLineTo(c + ImVec2(s * 0.15f, s * 0.42f));
        dl->PathLineTo(c + ImVec2(-s * 0.15f, s * 0.32f));
        dl->PathLineTo(c + ImVec2(-s * 0.45f, s * 0.42f));
        dl->PathStroke(u, ImDrawFlags_Closed, thick);
        dl->AddLine(c + ImVec2(-s * 0.15f, -s * 0.42f), c + ImVec2(-s * 0.15f, s * 0.32f), u, thick);
        dl->AddLine(c + ImVec2(s * 0.15f, -s * 0.32f), c + ImVec2(s * 0.15f, s * 0.42f), u, thick);
        break;
    case Glyph::Flag:
        dl->AddLine(c + ImVec2(-s * 0.32f, -s * 0.46f), c + ImVec2(-s * 0.32f, s * 0.46f), u, thick);
        dl->PathClear();
        dl->PathLineTo(c + ImVec2(-s * 0.32f, -s * 0.42f));
        dl->PathLineTo(c + ImVec2(s * 0.4f, -s * 0.42f));
        dl->PathLineTo(c + ImVec2(s * 0.22f, -s * 0.2f));
        dl->PathLineTo(c + ImVec2(s * 0.4f, s * 0.02f));
        dl->PathLineTo(c + ImVec2(-s * 0.32f, s * 0.02f));
        dl->PathStroke(u, ImDrawFlags_Closed, thick);
        break;
    case Glyph::Gavel:
        dl->PathClear();
        dl->PathLineTo(c + ImVec2(s * 0.417f, s * 0.007f));
        dl->PathLineTo(c + ImVec2(s * 0.247f, s * 0.177f));
        dl->PathLineTo(c + ImVec2(-s * 0.177f, -s * 0.247f));
        dl->PathLineTo(c + ImVec2(-s * 0.007f, -s * 0.417f));
        dl->PathStroke(u, ImDrawFlags_Closed, thick);
        dl->AddLine(c + ImVec2(-s * 0.44f, s * 0.44f), c + ImVec2(s * 0.035f, -s * 0.035f), u, thick);
        break;
    }
}

void StatusDot(ImDrawList* dl, ImVec2 c, float r, SetupLevel l)
{
    const ImVec4 col = LevelColour(l);
    dl->AddCircleFilled(c, r, C(col, 0.16f));
    if (l == SetupLevel::Checking) { Spinner(dl, c, r * 0.55f, col, Px(2)); return; }
    const Glyph g = l == SetupLevel::Good ? Glyph::Check : l == SetupLevel::Blocking ? Glyph::Cross : Glyph::Alert;
    DrawGlyph(dl, c, r * 1.1f, g, col, Px(2.2f));
}

void WindowButtons()
{
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float s = Px(46), h = Px(34);
    const ImVec2 p(W.x - s * 2, 0);
    Hit mn = Press("modern_min", p, ImVec2(s, h));
    Hit cl = Press("modern_close", p + ImVec2(s, 0), ImVec2(s, h));
    dl->AddRectFilled(p, p + ImVec2(s, h), C(ImVec4(1, 1, 1, 0.08f * mn.hover)));
    dl->AddRectFilled(p + ImVec2(s, 0), p + ImVec2(s * 2, h), C(ImVec4(0.85f, 0.2f, 0.2f, 0.9f * cl.hover)));
    DrawGlyph(dl, p + ImVec2(s * 0.5f, h * 0.5f), Px(14), Glyph::Minus, kMuted, Px(1.5f));
    DrawGlyph(dl, p + ImVec2(s * 1.5f, h * 0.5f), Px(14), Glyph::Close, Mix(kMuted, kText, cl.hover), Px(1.5f));
    if (mn.pressed) A->minimize = true;
    if (cl.pressed) A->quit = true;
}

float PageFade() { return EaseOut(SinceChanged("modern_page", std::to_string(g_Page)) / 0.3f); }

void Rail()
{
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float w = Px(84);
    dl->AddRectFilled(ImVec2(0, 0), ImVec2(w, W.y), C(kRail));
    dl->AddRectFilled(ImVec2(w - Px(1), 0), ImVec2(w, W.y), C(kLine));
    Logo(dl, ImVec2(w * 0.5f, Px(52)), Px(44));

    const int pages[] = { 0, 4, 5, 6, 1, 2, 3, 7 };
    const Glyph glyphs[] = { Glyph::Play, Glyph::People, Glyph::Map, Glyph::Flag, Glyph::Setup, Glyph::Settings, Glyph::Logs, Glyph::Gavel };
    const char* names[] = { "Play", "Co-op", "Map", "Factions", "Setup", "Settings", "Logs", "Moderation" };
    int places = 7;
    if (V->moderator) {
        places = 8;
    }
    const float top = Px(120), step = Px(72);
    int slot = 0;
    for (int i = 0; i < places; ++i) if (pages[i] == g_Page) slot = i;
    const float indicator = Follow("modern_rail_ind", top + slot * step, 16.0f);
    dl->AddRectFilled(ImVec2(0, indicator + Px(14)), ImVec2(Px(4), indicator + step - Px(14)), C(kAccent), Px(2));
    for (int i = 0; i < places; ++i) {
        const ImVec2 p(Px(12), top + i * step + Px(6));
        const ImVec2 size(w - Px(24), step - Px(12));
        Hit h = Press((std::string("modern_nav") + names[i]).c_str(), p, size);
        if (h.pressed) {
            A->page = (int)kPages[pages[i]];
        }
        const bool sel = g_Page == pages[i];
        dl->AddRectFilled(p, p + size, C(ImVec4(1, 1, 1, sel ? 0.06f : 0.04f * h.hover)), Px(12));
        const ImVec4 col = sel ? kAccent : Mix(kFaint, kText, h.hover);
        DrawGlyph(dl, p + ImVec2(size.x * 0.5f, size.y * 0.4f), Px(22), glyphs[i], col);
        TextCentre(dl, Semi(), Px(12), ImVec2(p.x + size.x * 0.5f, p.y + size.y * 0.68f), C(col), names[i]);
        if (pages[i] == 1) {
            const SetupItem* bad = FirstProblem();
            if (bad) dl->AddCircleFilled(p + ImVec2(size.x * 0.72f, size.y * 0.2f), Px(5), C(LevelColour(bad->level)));
        }
    }
    const ImVec2 qp(Px(12), W.y - Px(84));
    Hit q = Press("modern_quit", qp, ImVec2(w - Px(24), Px(60)));
    dl->AddRectFilled(qp, qp + ImVec2(w - Px(24), Px(60)), C(ImVec4(kBad.x, kBad.y, kBad.z, 0.12f * q.hover)), Px(12));
    DrawGlyph(dl, qp + ImVec2((w - Px(24)) * 0.5f, Px(30)), Px(22), Glyph::Power, Mix(kFaint, kBad, q.hover));
    if (q.pressed) A->quit = true;
}

void Account(ImVec2 rightTop)
{
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const std::string name = V->username.empty() ? "Operative " + V->operative : V->username;
    const float px = Px(15);
    const float w = Measure(Semi(), px, name).x + Px(60);
    const ImRect r(ImVec2(rightTop.x - w, rightTop.y), ImVec2(rightTop.x, rightTop.y + Px(42)));
    dl->AddRectFilled(r.Min, r.Max, IM_COL32(10, 11, 13, 170), Px(21));
    dl->AddRect(r.Min, r.Max, C(kLine), Px(21), 0, Px(1));
    const ImVec2 ac(r.Min.x + Px(21), r.GetCenter().y);
    dl->AddCircleFilled(ac, Px(15), C(kAccent, 0.22f));
    TextCentre(dl, Bold(), Px(13), ImVec2(ac.x, ac.y - Px(8)), C(kAccent), Upper(name.substr(V->username.empty() ? 10 : 0, 2)));
    Text(dl, Semi(), px, ImVec2(r.Min.x + Px(44), r.GetCenter().y - px * 0.55f), C(kText), name);
    const float sw = Measure(Semi(), px, "Sign out").x + Px(28);
    if (Btn("modern_signout", ImRect(ImVec2(r.Min.x - sw - Px(10), r.Min.y), ImVec2(r.Min.x - Px(10), r.Max.y)), "Sign out", 2, true, px)) A->signOut = true;
    const float aw = Measure(Semi(), px, "Account").x + Px(28);
    if (Btn("modern_account", ImRect(ImVec2(r.Min.x - sw - aw - Px(20), r.Min.y), ImVec2(r.Min.x - sw - Px(20), r.Max.y)), "Account", 2, true, px)) A->account = true;
}

void PlayPage(ImRect area)
{
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float fade = PageFade();
    const float heroH = std::floor(area.GetHeight() * 0.56f);
    const ImRect hero(area.Min, ImVec2(area.Max.x, area.Min.y + heroH));
    Art(dl, hero, V->banner, V->bannerSize, 0.0f, 0, fade);
    dl->AddRectFilledMultiColor(hero.Min, ImVec2(hero.Min.x + hero.GetWidth() * 0.5f, hero.Max.y), C(kBg, 0.55f), C(kBg, 0.0f), C(kBg, 0.0f), C(kBg, 0.55f));
    dl->AddRectFilledMultiColor(ImVec2(hero.Min.x, hero.Max.y - heroH * 0.5f), hero.Max, C(kBg, 0.0f), C(kBg, 0.0f), C(kBg), C(kBg));
    dl->AddRectFilledMultiColor(hero.Min, ImVec2(hero.Max.x, hero.Min.y + Px(120)), C(kBg, 0.6f), C(kBg, 0.6f), C(kBg, 0.0f), C(kBg, 0.0f));

    const float x = area.Min.x + Px(56);
    const float rise = (1.0f - fade) * Px(14);
    const ServerRow* sel = Selected();
    float y = hero.Max.y - Px(200) + rise;
    Text(dl, Semi(), Px(15), ImVec2(x, y), C(kAccent, fade), "READY TO JOIN");
    y += Px(26);
    Text(dl, Bold(), Px(44), ImVec2(x, y), C(kText, fade), sel ? sel->name : std::string("New Vegas: Online"));
    y += Px(66);
    float px0 = x;
    if (sel) {
        const std::string online = std::to_string(sel->players) + " / " + std::to_string(sel->maxPlayers) + " online";
        Pill(dl, ImVec2(px0, y), online, sel->answered ? kGood : kFaint, Px(14), true);
        px0 += PillWidth(online, Px(14), true) + Px(10);
    }
    Pill(dl, ImVec2(px0, y), "Launcher " + V->version, kMuted, Px(14));
    if (!V->edition.empty()) {
        px0 += PillWidth("Launcher " + V->version, Px(14)) + Px(10);
        const float ph = Px(14) * 1.7f, lh = ph - Px(8);
        const float lw = EditionLogo(nullptr, ImVec2(), lh);
        const ImVec2 ts = Measure(Semi(), Px(14), V->edition);
        const ImRect r(ImVec2(px0, y), ImVec2(px0 + Px(10) + (lw > 0.0f ? lw + Px(8) : 0.0f) + ts.x + Px(10), y + ph));
        dl->AddRectFilled(r.Min, r.Max, C(kMuted, 0.14f), ph * 0.5f);
        EditionLogo(dl, ImVec2(r.Min.x + Px(8), r.Min.y + Px(4)), lh);
        Text(dl, Semi(), Px(14), ImVec2(r.Max.x - Px(10) - ts.x, r.GetCenter().y - ts.y * 0.5f), C(kText), V->edition);
    }
    Account(ImVec2(area.Max.x - Px(36), area.Min.y + Px(46)));

    y = hero.Max.y + Px(8) + rise;
    const SetupItem* bad = FirstProblem();
    if (bad) {
        const ImRect alert(ImVec2(x, y - Px(64)), ImVec2(area.Max.x - Px(56), y - Px(14)));
        const ImVec4 col = LevelColour(bad->level);
        dl->AddRectFilled(alert.Min, alert.Max, C(col, 0.12f), Px(12));
        dl->AddRect(alert.Min, alert.Max, C(col, 0.35f), Px(12), 0, Px(1));
        StatusDot(dl, ImVec2(alert.Min.x + Px(26), alert.GetCenter().y), Px(13), bad->level);
        Text(dl, Semi(), Px(16), ImVec2(alert.Min.x + Px(50), alert.GetCenter().y - Px(10)), C(kText), bad->title);
        if (Btn("modern_fix", ImRect(ImVec2(alert.Max.x - Px(140), alert.Min.y + Px(8)), alert.Max - ImVec2(Px(10), Px(8))), "Fix it", 1, true, Px(15))) {
            A->page = (int)LauncherPage::Setup;
        }
    }
    Text(dl, Semi(), Px(18), ImVec2(x, y), C(kText, fade), "Servers");
    y += Px(36);
    const float playW = Px(330), playH = Px(112);
    const float cardsRight = area.Max.x - Px(56) - playW - Px(28);
    const float cardW = std::min(Px(390), (cardsRight - x - Px(18) * (std::max<size_t>(V->servers.size(), 1) - 1)) / std::max<size_t>(V->servers.size(), 1));
    const float cardH = Px(132);
    for (size_t i = 0; i < V->servers.size(); ++i) {
        const ServerRow& s = V->servers[i];
        const ImRect base(ImVec2(x + i * (cardW + Px(18)), y), ImVec2(x + i * (cardW + Px(18)) + cardW, y + cardH));
        Hit h = Press(("modern_server" + std::to_string(i)).c_str(), base.Min, base.GetSize());
        if (h.pressed) A->server = (int)i;
        const bool chosen = (int)i == V->selectedServer;
        const float sel = Follow(("modern_sel" + std::to_string(i)).c_str(), chosen ? 1.0f : 0.0f, 12.0f);
        ImRect r = base;
        r.Translate(ImVec2(0, -Px(4) * h.hover));
        Card(dl, r, Px(16), h.hover);
        if (sel > 0.01f) {
            GlowRect(dl, r, Px(16), Px(12), kAccent, 0.6f * sel);
            dl->AddRect(r.Min, r.Max, C(kAccent, sel), Px(16), 0, Px(2));
        }
        const ImVec2 cp = r.Min + ImVec2(Px(22), Px(20));
        Text(dl, Semi(), Px(19), cp, C(kText), s.name);
        const ImVec4 tagCol = s.tag == "TEST" ? kBlue : kAccent;
        Pill(dl, ImVec2(r.Max.x - Px(22) - PillWidth(s.tag, Px(12)), cp.y), s.tag, tagCol, Px(12));
        const std::string count = std::to_string(s.players) + " of " + std::to_string(s.maxPlayers) + " players";
        Text(dl, UI(), Px(15), cp + ImVec2(0, Px(34)), C(kMuted), count);
        const float fill = Follow(("modern_fill" + std::to_string(i)).c_str(), s.maxPlayers > 0 ? (float)s.players / s.maxPlayers : 0.0f, 4.0f);
        const ImRect bar(ImVec2(r.Min.x + Px(22), r.Max.y - Px(30)), ImVec2(r.Max.x - Px(22), r.Max.y - Px(22)));
        dl->AddRectFilled(bar.Min, bar.Max, C(Hex(0x262A33)), Px(4));
        if (fill > 0.0f) dl->AddRectFilled(bar.Min, ImVec2(bar.Min.x + std::max(Px(8), bar.GetWidth() * fill), bar.Max.y), C(fill >= 1.0f ? kBad : kAccent), Px(4));
    }
    if (!V->priorityText.empty()) Text(dl, UI(), Px(14), ImVec2(x, y + cardH + Px(12)), C(kMuted), V->priorityText);

    float cy = y + cardH + Px(V->priorityText.empty() ? 34.0f : 54.0f);
    Text(dl, Semi(), Px(18), ImVec2(x, cy), C(kText, fade), "Game setup");
    cy += Px(36);
    float chipX = x;
    for (const auto& it : V->setup) {
        const std::string label = it.name + "  " + it.status;
        const float cw = Measure(Semi(), Px(14), label).x + Px(50);
        if (chipX + cw > area.Max.x - Px(56)) break;
        const ImRect chip(ImVec2(chipX, cy), ImVec2(chipX + cw, cy + Px(40)));
        Hit h = Press(("modern_chip_" + it.id).c_str(), chip.Min, chip.GetSize());
        if (h.pressed) {
            A->page = (int)LauncherPage::Setup;
        }
        dl->AddRectFilled(chip.Min, chip.Max, C(Mix(kCard, kCard2, h.hover)), Px(20));
        dl->AddRect(chip.Min, chip.Max, C(kLine), Px(20), 0, Px(1));
        StatusDot(dl, ImVec2(chip.Min.x + Px(20), chip.GetCenter().y), Px(10), it.level);
        Text(dl, Semi(), Px(14), ImVec2(chip.Min.x + Px(38), chip.GetCenter().y - Px(9)), C(kText), it.name);
        Text(dl, UI(), Px(14), ImVec2(chip.Min.x + Px(38) + Measure(Semi(), Px(14), it.name + "  ").x, chip.GetCenter().y - Px(9)), C(LevelColour(it.level)), it.status);
        chipX += cw + Px(10);
    }

    const ImRect play(ImVec2(area.Max.x - Px(56) - playW, y + cardH - playH), ImVec2(area.Max.x - Px(56), y + cardH));
    Hit ph = Press("modern_play", play.Min, play.GetSize(), V->canJoin);
    ImRect pr = play;
    pr.Translate(ImVec2(0, -Px(3) * ph.hover + Px(2) * ph.down));
    if (V->canJoin) {
        GlowRect(dl, pr, Px(20), Px(16) + Px(6) * Wave(2.2f), kAccent, 0.55f + 0.25f * ph.hover);
        Shadow(dl, pr, Px(20), Px(16), 0.6f, ImVec2(0, Px(8)));
        dl->AddRectFilled(pr.Min, pr.Max, C(Mix(kAccent, Hex(0xFFC964), ph.hover * 0.5f)), Px(20));
        dl->AddRectFilledMultiColor(ImVec2(pr.Min.x + Px(10), pr.Min.y), ImVec2(pr.Max.x - Px(10), pr.Max.y), IM_COL32(255, 255, 255, 0), C(kAccentDeep, 0.55f), C(kAccentDeep, 0.55f), IM_COL32(255, 255, 255, 0));
        dl->AddRectFilled(pr.Min, ImVec2(pr.Max.x, pr.Min.y + pr.GetHeight() * 0.48f), IM_COL32(255, 255, 255, 30), Px(20), ImDrawFlags_RoundCornersTop);
        const float period = 3.6f;
        const float u = std::fmod(T, period) / 0.9f;
        if (u < 1.0f) {
            const float sx = pr.Min.x - Px(120) + (pr.GetWidth() + Px(240)) * EaseOut(u);
            dl->PushClipRect(pr.Min + ImVec2(Px(6), 0), pr.Max - ImVec2(Px(6), 0), true);
            dl->AddQuadFilled(ImVec2(sx, pr.Max.y), ImVec2(sx + Px(50), pr.Max.y), ImVec2(sx + Px(110), pr.Min.y), ImVec2(sx + Px(60), pr.Min.y), IM_COL32(255, 255, 255, 60));
            dl->PopClipRect();
        }
        const ImVec4 ink = Hex(0x1A1205);
        DrawGlyph(dl, ImVec2(pr.Min.x + Px(54), pr.GetCenter().y), Px(30), Glyph::Play, ink);
        Text(dl, Display(), Px(40), ImVec2(pr.Min.x + Px(92), pr.Min.y + Px(18)), C(ink), "PLAY");
        Text(dl, Semi(), Px(15), ImVec2(pr.Min.x + Px(94), pr.Min.y + Px(68)), C(ink, 0.75f), V->joinLabel);
    }
    else {
        dl->AddRectFilled(pr.Min, pr.Max, C(kCard2), Px(20));
        dl->AddRect(pr.Min, pr.Max, C(kLine), Px(20), 0, Px(1));
        Text(dl, Display(), Px(34), ImVec2(pr.Min.x + Px(30), pr.Min.y + Px(20)), C(kFaint), V->serverFull ? "SERVER FULL" : "NOT READY");
        Text(dl, Semi(), Px(14), ImVec2(pr.Min.x + Px(32), pr.Min.y + Px(66)), C(kMuted), V->joinBlockedBecause.empty() ? std::string("Try again in a moment") : V->joinBlockedBecause);
    }
    if (ph.pressed && V->canJoin) A->join = true;

    if (!V->tip.empty()) {
        const float tf = Smooth(SinceChanged("modern_tip", V->tip) / 0.8f);
        Text(dl, UI(), Px(14), ImVec2(x, area.Max.y - Px(44)), C(kFaint, tf), V->tip, area.GetWidth() - Px(112));
    }
}

float PageTitle(ImDrawList* dl, ImRect area, const std::string& title, const std::string& sub)
{
    const float fade = PageFade();
    const float x = area.Min.x + Px(56), rise = (1.0f - fade) * Px(14);
    Text(dl, Bold(), Px(34), ImVec2(x, area.Min.y + Px(56) + rise), C(kText, fade), title);
    Text(dl, UI(), Px(16), ImVec2(x, area.Min.y + Px(104) + rise), C(kMuted, fade), sub);
    return area.Min.y + Px(150) + rise;
}

void SetupPage(ImRect area)
{
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float top = PageTitle(dl, area, "Game setup", "NV:O checks these every time it starts, so a game that is set up wrong is caught before you join.");
    const float x = area.Min.x + Px(56), w = std::min(area.GetWidth() - Px(112), Px(1180));
    if (Btn("modern_recheck", ImRect(ImVec2(x + w - Px(160), area.Min.y + Px(60)), ImVec2(x + w, area.Min.y + Px(104))), "Check again", 1, !V->setupBusy, Px(15))) A->recheckSetup = true;

    BeginScroll("##modern_setup", ImVec2(x - Px(12), top), ImVec2(w + Px(30), area.Max.y - top - Px(20)), Hex(0x2A2E37), Px(8));
    ImDrawList* sdl = ImGui::GetWindowDrawList();
    const ImVec2 o = ImGui::GetCursorScreenPos() + ImVec2(Px(12), Px(10));
    float y = o.y;
    int index = 0;
    for (const auto& it : V->setup) {
        const float appear = EaseOut((SinceChanged("modern_page", std::to_string(g_Page)) - index * 0.05f) / 0.35f);
        ++index;
        const float textW = w - Px(120);
        const float detailH = it.detail.empty() ? 0.0f : Measure(UI(), Px(15), it.detail, textW).y + Px(8);
        const float buttonsH = it.buttons.empty() ? 0.0f : Px(56);
        const float h = Px(84) + detailH + buttonsH;
        ImRect r(ImVec2(o.x, y), ImVec2(o.x + w, y + h));
        r.Translate(ImVec2(0, (1.0f - appear) * Px(16)));
        Card(sdl, r, Px(16));
        if (it.level == SetupLevel::Warning || it.level == SetupLevel::Blocking)
            sdl->AddRectFilled(r.Min, ImVec2(r.Min.x + Px(4), r.Max.y), C(LevelColour(it.level)), Px(16), ImDrawFlags_RoundCornersLeft);
        StatusDot(sdl, ImVec2(r.Min.x + Px(46), r.Min.y + Px(44)), Px(20), it.level);
        const float tx = r.Min.x + Px(86);
        Text(sdl, Semi(), Px(18), ImVec2(tx, r.Min.y + Px(20)), C(kText), it.name);
        Pill(sdl, ImVec2(tx + Measure(Semi(), Px(18), it.name).x + Px(12), r.Min.y + Px(21)), it.status, LevelColour(it.level), Px(12));
        Text(sdl, UI(), Px(15), ImVec2(tx, r.Min.y + Px(50)), C(Mix(kMuted, kText, 0.5f)), it.title, textW);
        if (!it.detail.empty()) Text(sdl, UI(), Px(15), ImVec2(tx, r.Min.y + Px(78)), C(kMuted), it.detail, textW);
        float bx = tx;
        for (size_t b = 0; b < it.buttons.size(); ++b) {
            const float bw = Measure(Semi(), Px(15), it.buttons[b]).x + Px(36);
            const ImRect br(ImVec2(bx, r.Max.y - Px(56)), ImVec2(bx + bw, r.Max.y - Px(16)));
            if (Btn(("modern_setup_" + it.id + std::to_string(b)).c_str(), br, it.buttons[b], b == 0 ? 0 : 1, !V->setupBusy, Px(15))) {
                A->setupId = it.id;
                A->setupButton = (int)b;
            }
            bx += bw + Px(10);
        }
        y += h + Px(16);
    }
    ImGui::SetCursorScreenPos(ImVec2(o.x, y));
    ImGui::Dummy(ImVec2(1, Px(10)));
    EndScroll();
}


void SettingsPage(ImRect area)
{
    ImDrawList* dl = ImGui::GetWindowDrawList();
    float y = PageTitle(dl, area, "Settings", "The launcher's own settings, and the game's. Changes take effect straight away, even while you play.");
    const float x = area.Min.x + Px(56);
    const float w = std::min(area.GetWidth() - Px(112), Px(1180));

    const std::vector<std::string> groups = SettingGroups();
    float gx = x;
    const float gh = Px(40);
    for (size_t i = 0; i < groups.size(); ++i) {
        const float gw = Measure(Semi(), Px(15), groups[i]).x + Px(36);
        Hit h = Press(("modern_group" + std::to_string(i)).c_str(), ImVec2(gx, y), ImVec2(gw, gh));
        if (h.pressed) {
            g_SettingsGroup = groups[i];
        }
        const bool sel = groups[i] == g_SettingsGroup;
        ImVec4 fill = ImVec4(1, 1, 1, 0.04f + 0.04f * h.hover);
        ImVec4 text = Mix(kMuted, kText, h.hover);
        if (sel) {
            fill = kAccent;
            text = Hex(0x1A1205);
        }
        dl->AddRectFilled(ImVec2(gx, y), ImVec2(gx + gw, y + gh), C(fill), gh * 0.5f);
        TextCentre(dl, Semi(), Px(15), ImVec2(gx + gw * 0.5f, y + (gh - Px(15) * V->textScale) * 0.5f), C(text), groups[i]);
        gx += gw + Px(10);
    }
    y += gh + Px(24);

    BeginScroll("##modern_settings", ImVec2(x - Px(12), y), ImVec2(w + Px(30), area.Max.y - y - Px(20)), Hex(0x2A2E37), Px(8));
    ImDrawList* sdl = ImGui::GetWindowDrawList();
    const ImVec2 o = ImGui::GetCursorScreenPos();
    const float cx = o.x + Px(12);
    const float rowH = Px(84);
    int count = 0;
    for (const SettingRow& r : V->settings) {
        if (r.group == g_SettingsGroup) {
            ++count;
        }
    }
    const ImRect card(ImVec2(cx, o.y), ImVec2(cx + w, o.y + rowH * (float)count + Px(16)));
    Card(sdl, card);
    float ry = card.Min.y + Px(8);
    int index = 0;
    for (const SettingRow& r : V->settings) {
        if (r.group != g_SettingsGroup) {
            continue;
        }
        const ImRect row(ImVec2(card.Min.x + Px(8), ry), ImVec2(card.Max.x - Px(8), ry + rowH));
        if (index > 0) {
            sdl->AddRectFilled(ImVec2(row.Min.x + Px(20), row.Min.y), ImVec2(row.Max.x - Px(20), row.Min.y + Px(1)), C(kLine));
        }
        const bool over = ImGui::IsMouseHoveringRect(row.Min, row.Max) && ImGui::IsWindowHovered();
        const float hover = Follow(("modern_set_hover_" + r.id).c_str(), over ? 1.0f : 0.0f, 18.0f);
        sdl->AddRectFilled(row.Min, row.Max, C(ImVec4(1, 1, 1, 0.03f * hover)), Px(12));
        if (over) {
            SettingKeys(r);
        }
        ImVec4 labelColour = kText;
        if (r.locked) {
            labelColour = kFaint;
        }
        const float controlW = Px(360);
        const float textW = row.GetWidth() - controlW - Px(60);
        Text(sdl, Semi(), Px(16), ImVec2(row.Min.x + Px(20), row.Min.y + Px(16)), C(labelColour), r.label);
        std::string detail = r.detail;
        if (r.locked && !r.lockedBecause.empty()) {
            detail = r.detail + " " + r.lockedBecause;
        }
        Text(sdl, UI(), Px(14), ImVec2(row.Min.x + Px(20), row.Min.y + Px(42)), C(kMuted), detail, textW);

        const float right = row.Max.x - Px(20);
        const float mid = row.GetCenter().y;
        const std::string key = "modern_set_" + r.id;
        if (r.kind == SettingKind::Toggle) {
            if (Toggle(key.c_str(), ImVec2(right - Px(46), mid - Px(13)), r.value != 0, !r.locked)) {
                StepSetting(r, 1);
            }
        }
        if (r.kind == SettingKind::Button) {
            const float bw = Measure(Semi(), Px(15), r.label).x + Px(40);
            if (Btn(key.c_str(), ImRect(ImVec2(right - bw, mid - Px(21)), ImVec2(right, mid + Px(21))), r.label, 1, !r.locked, Px(15))) {
                StepSetting(r, 1);
            }
        }
        if (r.kind == SettingKind::Choice) {
            const float bw = Px(40);
            const ImRect left(ImVec2(right - controlW, mid - Px(20)), ImVec2(right - controlW + bw, mid + Px(20)));
            const ImRect next(ImVec2(right - bw, mid - Px(20)), ImVec2(right, mid + Px(20)));
            if (Btn((key + "_l").c_str(), left, "<", 1, !r.locked, Px(16))) {
                StepSetting(r, -1);
            }
            if (Btn((key + "_r").c_str(), next, ">", 1, !r.locked, Px(16))) {
                StepSetting(r, 1);
            }
            ImVec4 valueColour = kText;
            if (r.locked) {
                valueColour = kFaint;
            }
            const float midX = (left.Max.x + next.Min.x) * 0.5f;
            sdl->PushClipRect(ImVec2(left.Max.x + Px(6), row.Min.y), ImVec2(next.Min.x - Px(6), row.Max.y), true);
            TextCentre(sdl, Semi(), Px(15), ImVec2(midX, mid - Px(15) * V->textScale * 0.55f), C(valueColour), SettingText(r));
            sdl->PopClipRect();
        }
        if (r.kind == SettingKind::Bar) {
            const float numberW = Px(64);
            const ImRect track(ImVec2(right - controlW, mid - Px(14)), ImVec2(right - numberW - Px(12), mid + Px(14)));
            Hit h = Press(key.c_str(), track.Min, track.GetSize(), !r.locked);
            const float span = (float)std::max(1, r.maxValue - r.minValue);
            const float fraction = Clamp01((float)(r.value - r.minValue) / span);
            const float shown = Follow((key + "_fill").c_str(), fraction, 20.0f);
            const float ty = track.GetCenter().y;
            const float tx0 = track.Min.x + Px(8);
            const float tx1 = track.Max.x - Px(8);
            sdl->AddRectFilled(ImVec2(tx0, ty - Px(3)), ImVec2(tx1, ty + Px(3)), C(Hex(0x2A2E37)), Px(3));
            ImVec4 fill = kAccent;
            if (r.locked) {
                fill = kFaint;
            }
            const float kx = tx0 + (tx1 - tx0) * shown;
            sdl->AddRectFilled(ImVec2(tx0, ty - Px(3)), ImVec2(kx, ty + Px(3)), C(fill), Px(3));
            sdl->AddCircleFilled(ImVec2(kx, ty + Px(1)), Px(9), IM_COL32(0, 0, 0, 70));
            sdl->AddCircleFilled(ImVec2(kx, ty), Px(8) * (1.0f + 0.12f * h.hover), C(kText));
            if (h.held && !r.locked) {
                const float at = (ImGui::GetIO().MousePos.x - tx0) / (tx1 - tx0);
                const int steps = (int)std::floor(Clamp01(at) * span / (float)std::max(1, r.step) + 0.5f);
                const int value = r.minValue + steps * r.step;
                if (value != r.value) {
                    SetBarAt(r, at);
                }
            }
            TextRight(sdl, Semi(), Px(15), ImVec2(right, mid - Px(15) * V->textScale * 0.55f), C(labelColour), SettingText(r));
        }
        ry += rowH;
        ++index;
    }
    ImGui::SetCursorScreenPos(ImVec2(o.x, card.Max.y));
    ImGui::Dummy(ImVec2(1, Px(10)));
    EndScroll();
}

void ModerationPage(ImRect area)
{
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float top = PageTitle(dl, area, "Moderation",
        "Fall-Net accounts that are banned, timed out or kicked. A ban, timeout or kick takes the player out of the game at once. Pick somebody to lift it.");
    const float x = area.Min.x + Px(56);
    const float right = area.Max.x - Px(56);
    const float buttonH = Px(56);
    const ImRect list(ImVec2(x, top), ImVec2(right, area.Max.y - Px(40) - buttonH - Px(24)));
    if (V->moderation.empty()) {
        const ImRect card(list.Min, ImVec2(list.Max.x, list.Min.y + Px(96)));
        Card(dl, card, Px(16));
        std::string note = V->moderationNote;
        if (note.empty()) {
            note = "Nobody is banned, timed out or kicked.";
        }
        Text(dl, Semi(), Px(18), card.Min + ImVec2(Px(28), Px(34)), C(kText), note);
    }
    else {
        BeginScroll("##modern_mod", list.Min, list.GetSize(), Hex(0x2A2E37), Px(6));
        const ImVec2 o = ImGui::GetCursorScreenPos();
        ImDrawList* cdl = ImGui::GetWindowDrawList();
        const float rowH = Px(84);
        const float w = list.GetWidth() - Px(16);
        float y = o.y;
        for (size_t i = 0; i < V->moderation.size(); ++i) {
            const ModRow& m = V->moderation[i];
            const ImRect r(ImVec2(o.x, y), ImVec2(o.x + w, y + rowH - Px(10)));
            Hit h = Press(("modern_mod" + std::to_string(i)).c_str(), r.Min, r.GetSize());
            if (h.pressed) {
                A->modPick = (int)i;
            }
            cdl->AddRectFilled(r.Min, r.Max, C(Mix(kCard, kCard2, h.hover)), Px(14));
            if ((int)i == V->selectedMod) {
                cdl->AddRect(r.Min, r.Max, C(kAccent), Px(14), 0, Px(2));
            }
            else {
                cdl->AddRect(r.Min, r.Max, C(kLine), Px(14), 0, Px(1));
            }
            Text(cdl, Semi(), Px(18), r.Min + ImVec2(Px(22), Px(14)), C(kText), m.name);
            std::string reason = m.reason;
            if (reason.empty()) {
                reason = "No reason given";
            }
            Text(cdl, UI(), Px(14), r.Min + ImVec2(Px(22), Px(42)), C(kMuted), reason + "  \xC2\xB7  by " + m.by);
            ImVec4 colour = kWarn;
            if (m.kind == "banned") {
                colour = kBad;
            }
            if (m.kind == "kicked") {
                colour = kBlue;
            }
            Pill(cdl, ImVec2(r.Max.x - Px(22) - PillWidth(m.state, Px(13)), r.Min.y + Px(24)), m.state, colour, Px(13));
            y += rowH;
        }
        ImGui::SetCursorScreenPos(ImVec2(o.x, y));
        ImGui::Dummy(ImVec2(1, 1));
        EndScroll();
    }
    const std::string lift = LiftLabel();
    std::string liftLabel = lift;
    if (liftLabel.empty()) {
        liftLabel = "Pick somebody";
    }
    const std::string labels[] = { "Ban", "Time out", "Kick", liftLabel, "Refresh" };
    const char* actions[] = { "ban", "timeout", "kick", "lift", "refresh" };
    const float bw = Px(170);
    const float gap = Px(12);
    float bx = right - bw * 5.0f - gap * 4.0f;
    for (int i = 0; i < 5; ++i) {
        bool enabled = !V->moderationBusy;
        if (i == 3 && lift.empty()) {
            enabled = false;
        }
        int kind = 1;
        if (i == 0) {
            kind = 0;
        }
        const ImRect b(ImVec2(bx, area.Max.y - Px(40) - buttonH), ImVec2(bx + bw, area.Max.y - Px(40)));
        if (Btn(("modern_mod_button" + std::to_string(i)).c_str(), b, labels[i], kind, enabled, Px(16))) {
            A->modAction = actions[i];
        }
        bx += bw + gap;
    }
}

void WebTab(ImRect area, const char* page, const char* title, const char* sub)
{
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float top = PageTitle(dl, area, title, sub);
    const ImRect panel(ImVec2(area.Min.x + Px(56), top), ImVec2(area.Max.x - Px(56), area.Max.y - Px(40)));
    if (!V->offline) {
        const float bw = Measure(Semi(), Px(15), "Open in browser").x + Px(40);
        if (Btn("modern_web_browser", ImRect(ImVec2(panel.Max.x - bw, area.Min.y + Px(60)), ImVec2(panel.Max.x, area.Min.y + Px(104))), "Open in browser", 1, true, Px(15))) {
            A->webInBrowser = true;
        }
    }
    dl->AddRectFilled(panel.Min, panel.Max, C(Hex(0x0E1013)), Px(16));
    dl->AddRect(panel.Min, panel.Max, C(kLine), Px(16), 0, Px(1));
    WebPage(dl, ImRect(panel.Min + ImVec2(Px(2), Px(2)), panel.Max - ImVec2(Px(2), Px(2))), page, UI(), Px(16), kText, kMuted);
}

void CoopPage(ImRect area)
{
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float top = PageTitle(dl, area, "Co-op servers",
        "Servers players host on their own PCs. Most bring mods of their own, which are installed for the session and taken back out after.");
    Account(ImVec2(area.Max.x - Px(36), area.Min.y + Px(46)));
    const float x = area.Min.x + Px(56), right = area.Max.x - Px(56);
    const float joinH = Px(64);
    const ImRect list(ImVec2(x, top), ImVec2(right, area.Max.y - Px(40) - joinH - Px(24)));
    if (V->coop.empty()) {
        const ImRect card(list.Min, ImVec2(list.Max.x, list.Min.y + Px(116)));
        Card(dl, card, Px(16));
        Text(dl, Semi(), Px(18), card.Min + ImVec2(Px(28), Px(30)), C(kText), V->coopNote.empty() ? std::string("No co-op servers are up right now.") : V->coopNote);
        Text(dl, UI(), Px(15), card.Min + ImVec2(Px(28), Px(64)), C(kMuted), "Anybody can host one with the NV:O Co-op Server app.");
    }
    else {
        BeginScroll("##modern_coop", list.Min, list.GetSize(), Hex(0x2A2E37), Px(6));
        const ImVec2 o = ImGui::GetCursorScreenPos();
        ImDrawList* cdl = ImGui::GetWindowDrawList();
        const float rowH = Px(84), w = list.GetWidth() - Px(16);
        float y = o.y;
        for (size_t i = 0; i < V->coop.size(); ++i) {
            const ServerRow& s = V->coop[i];
            const ImRect r(ImVec2(o.x, y), ImVec2(o.x + w, y + rowH - Px(10)));
            Hit h = Press(("modern_coop" + std::to_string(i)).c_str(), r.Min, r.GetSize());
            if (h.pressed) A->coopServer = (int)i;
            const float sel = Follow(("modern_coop_sel" + std::to_string(i)).c_str(), (int)i == V->selectedCoop ? 1.0f : 0.0f, 12.0f);
            cdl->AddRectFilled(r.Min, r.Max, C(Mix(kCard, kCard2, h.hover)), Px(14));
            if (sel > 0.01f) cdl->AddRect(r.Min, r.Max, C(kAccent, sel), Px(14), 0, Px(2));
            else cdl->AddRect(r.Min, r.Max, C(kLine), Px(14), 0, Px(1));
            Text(cdl, Semi(), Px(18), r.Min + ImVec2(Px(22), Px(14)), C(kText), s.name);
            Text(cdl, UI(), Px(14), r.Min + ImVec2(Px(22), Px(42)), C(kMuted), s.detail);
            float pillX = r.Max.x - Px(22);
            const std::string count = std::to_string(s.players) + " / " + std::to_string(s.maxPlayers);
            pillX -= PillWidth(count, Px(13), true);
            Pill(cdl, ImVec2(pillX, r.Min.y + Px(24)), count, s.answered ? kGood : kFaint, Px(13), true);
            if (s.locked) {
                pillX -= PillWidth("Password", Px(13)) + Px(10);
                Pill(cdl, ImVec2(pillX, r.Min.y + Px(24)), "Password", kWarn, Px(13));
            }
            if (s.tag == "HOSTED") {
                pillX -= PillWidth("On NV:O", Px(13)) + Px(10);
                Pill(cdl, ImVec2(pillX, r.Min.y + Px(24)), "On NV:O", kBlue, Px(13));
            }
            y += rowH;
        }
        ImGui::SetCursorScreenPos(ImVec2(o.x, y));
        ImGui::Dummy(ImVec2(1, 1));
        EndScroll();
    }
    const ImRect join(ImVec2(right - Px(330), area.Max.y - Px(40) - joinH), ImVec2(right, area.Max.y - Px(40)));
    const std::string label = V->canJoin ? V->joinLabel : (V->joinBlockedBecause.empty() ? std::string("Pick a server") : V->joinBlockedBecause);
    if (Btn("modern_coop_join", join, label, 0, V->canJoin, Px(17))) A->join = true;
}

void LogsPage(ImRect area)
{
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float top = PageTitle(dl, area, "Logs", "What the launcher has done this session. The same lines are in NVO_Launcher.log beside it.");
    const ImRect panel(ImVec2(area.Min.x + Px(56), top), ImVec2(area.Max.x - Px(56), area.Max.y - Px(40)));
    dl->AddRectFilled(panel.Min, panel.Max, C(Hex(0x0E1013)), Px(16));
    dl->AddRect(panel.Min, panel.Max, C(kLine), Px(16), 0, Px(1));
    static LogColours lc{ Hex(0xC9CDD3), kWarn, kBad, kFaint };
    const float inputH = Px(52);
    LogBox("##modern_log", panel.Min + ImVec2(Px(22), Px(18)), panel.GetSize() - ImVec2(Px(30), Px(18) + inputH + Px(12)), Mono(), Px(15), lc, Hex(0x2A2E37));
    const ImRect in(ImVec2(panel.Min.x + Px(14), panel.Max.y - inputH - Px(8)), ImVec2(panel.Max.x - Px(14), panel.Max.y - Px(8)));
    dl->AddRectFilled(in.Min, in.Max, C(kCard2), Px(12));
    Text(dl, Mono(), Px(15), ImVec2(in.Min.x + Px(16), in.GetCenter().y - Px(9)), C(kAccent), ">");
    CommandLine("##modern_cmd", ImVec2(in.Min.x + Px(36), in.GetCenter().y - Px(11)), in.GetWidth() - Px(52), Mono(), Px(15), kText, kFaint, "Type a command (clear) and press Enter");
}

void Playing();

void Dashboard()
{
    const float rail = Px(84);
    const ImRect area(ImVec2(rail, 0), W);
    ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(0, 0), W, C(kBg));
    if (g_Page == 0 && V->screen == LauncherScreen::Playing) {
        Playing();
    }
    else if (g_Page == 0) PlayPage(area);
    else if (g_Page == 1) SetupPage(area);
    else if (g_Page == 2) SettingsPage(area);
    else if (g_Page == 4) CoopPage(area);
    else if (g_Page == 5) WebTab(area, "map", "Live map", "Who holds what across the Mojave, as the website shows it.");
    else if (g_Page == 6) WebTab(area, "factions", "Factions", "Every faction, its members and what it holds, as the website shows it.");
    else if (g_Page == 7) ModerationPage(area);
    else LogsPage(area);
    Rail();
    WindowButtons();
}

void Centre(ImDrawList* dl)
{
    dl->AddRectFilled(ImVec2(0, 0), W, C(kBg));
    Art(dl, ImRect(ImVec2(0, 0), W), V->banner, V->bannerSize, 0.0f, 0, 0.22f);
    dl->AddRectFilledMultiColor(ImVec2(0, 0), W, C(kBg, 0.55f), C(kBg, 0.55f), C(kBg, 0.95f), C(kBg, 0.95f));
}

void Boot()
{
    ImDrawList* dl = ImGui::GetWindowDrawList();
    Centre(dl);
    const ImVec2 c = W * 0.5f;
    const float in = EaseOut(V->appTime / 0.7f);
    Logo(dl, c - ImVec2(0, Px(70)), Px(96) * (0.85f + 0.15f * in), in);
    TextCentre(dl, Display(), Px(40), ImVec2(c.x, c.y + Px(10)), C(kText, in), "NEW VEGAS: ONLINE");
    const ImRect bar(ImVec2(c.x - Px(160), c.y + Px(80)), ImVec2(c.x + Px(160), c.y + Px(83)));
    dl->AddRectFilled(bar.Min, bar.Max, C(kCard2), Px(2));
    const float u = std::fmod(T * 0.8f, 1.0f);
    const float a = bar.Min.x + bar.GetWidth() * Smooth(u * 1.3f - 0.3f), b = bar.Min.x + bar.GetWidth() * Smooth(u * 1.3f);
    dl->AddRectFilled(ImVec2(a, bar.Min.y), ImVec2(b, bar.Max.y), C(kAccent), Px(2));
    TextCentre(dl, UI(), Px(15), ImVec2(c.x, c.y + Px(104)), C(kMuted, in), V->logs.empty() ? std::string() : V->logs.back());
    WindowButtons();
}

ImRect CentreCard(float w, float h)
{
    w = std::min(w, W.x - Px(80));
    h = std::min(h, W.y - Px(80));
    return ImRect(ImFloor(W * 0.5f - ImVec2(w, h) * 0.5f), ImFloor(W * 0.5f + ImVec2(w, h) * 0.5f));
}

void Terms()
{
    ImDrawList* dl = ImGui::GetWindowDrawList();
    Centre(dl);
    const float in = EaseOut(V->screenTime / 0.4f);
    ImRect r = CentreCard(Px(1080), W.y - Px(120));
    r.Translate(ImVec2(0, (1.0f - in) * Px(20)));
    Card(dl, r, Px(22));
    const float x = r.Min.x + Px(44);
    Text(dl, Bold(), Px(32), ImVec2(x, r.Min.y + Px(36)), C(kText, in), "Terms & Rules");
    Text(dl, UI(), Px(16), ImVec2(x, r.Min.y + Px(82)), C(kMuted, in), V->termsReadOnly
        ? "What you agreed to when you downloaded this version of the launcher."
        : "Read them through and accept to continue. You will only be asked again when you download a new version.");
    const ImRect box(ImVec2(x, r.Min.y + Px(128)), ImVec2(r.Max.x - Px(44), r.Max.y - Px(104)));
    dl->AddRectFilled(box.Min, box.Max, C(Hex(0x101216)), Px(14));
    TermsStyle st{ Display(), Px(28), kAccent, Semi(), Px(17), kText, UI(), Px(16), Hex(0xB8BDC5), Hex(0x2A2E37), false };
    float frac = 0.0f;
    const bool seen = TermsBox("##modern_terms", box.Min + ImVec2(Px(26), Px(20)), box.GetSize() - ImVec2(Px(34), Px(30)), st, &frac);
    const float shownFrac = Follow("modern_terms_frac", frac, 10.0f);
    dl->AddRectFilled(ImVec2(box.Min.x + Px(14), box.Min.y), ImVec2(box.Min.x + Px(14) + (box.GetWidth() - Px(28)) * shownFrac, box.Min.y + Px(3)), C(kAccent), Px(2));

    const float by = r.Max.y - Px(78);
    if (V->termsReadOnly) {
        if (Btn("modern_terms_close", ImRect(ImVec2(r.Max.x - Px(44) - Px(160), by), ImVec2(r.Max.x - Px(44), by + Px(50))), "Close", 0)) A->closeTerms = true;
        return;
    }
    if (!seen) Text(dl, UI(), Px(15), ImVec2(x, by + Px(15)), C(kMuted, 0.6f + 0.4f * Wave(3.0f)), "Scroll to the end to continue");
    if (Btn("modern_terms_ok", ImRect(ImVec2(r.Max.x - Px(44) - Px(180), by), ImVec2(r.Max.x - Px(44), by + Px(50))), "I agree", 0, seen)) A->acceptTerms = true;
    if (Btn("modern_terms_no", ImRect(ImVec2(r.Max.x - Px(44) - Px(180) - Px(12) - Px(150), by), ImVec2(r.Max.x - Px(44) - Px(192), by + Px(50))), "Decline", 1)) A->declineTerms = true;
    WindowButtons();
}

void Folder()
{
    ImDrawList* dl = ImGui::GetWindowDrawList();
    Centre(dl);
    const float in = EaseOut(V->screenTime / 0.4f);
    const float textW = Px(560);
    const float h = Px(250) + Measure(UI(), Px(16), V->message, textW).y;
    ImRect r = CentreCard(Px(660), h);
    r.Translate(ImVec2(0, (1.0f - in) * Px(20)));
    Card(dl, r, Px(22));
    const ImVec2 ic(r.Min.x + Px(70), r.Min.y + Px(70));
    dl->AddCircleFilled(ic, Px(30), C(kAccent, 0.15f));
    DrawGlyph(dl, ic, Px(30), Glyph::Folder, kAccent);
    Text(dl, Bold(), Px(26), ImVec2(r.Min.x + Px(120), r.Min.y + Px(50)), C(kText), "Where is Fallout: New Vegas?");
    Text(dl, UI(), Px(16), ImVec2(r.Min.x + Px(120), r.Min.y + Px(92)), C(kMuted), V->message, textW - Px(60));
    if (Btn("modern_folder_pick", ImRect(ImVec2(r.Max.x - Px(40) - Px(190), r.Max.y - Px(78)), ImVec2(r.Max.x - Px(40), r.Max.y - Px(30))), "Choose folder", 0)) A->chooseFolder = true;
    if (Btn("modern_folder_exit", ImRect(ImVec2(r.Max.x - Px(40) - Px(190) - Px(132), r.Max.y - Px(78)), ImVec2(r.Max.x - Px(40) - Px(202), r.Max.y - Px(30))), "Exit", 2)) A->quit = true;
    WindowButtons();
}

void Login()
{
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(ImVec2(0, 0), W, C(kBg));
    const float split = std::floor(W.x * 0.58f);
    const ImRect art(ImVec2(0, 0), ImVec2(split, W.y));
    Art(dl, art, V->banner, V->bannerSize, 0.0f, 0, 1.0f, 0.0f);
    dl->AddRectFilledMultiColor(ImVec2(split - Px(260), 0), ImVec2(split, W.y), C(kBg, 0.0f), C(kBg), C(kBg), C(kBg, 0.0f));
    dl->AddRectFilledMultiColor(ImVec2(0, W.y * 0.6f), ImVec2(split, W.y), C(kBg, 0.0f), C(kBg, 0.0f), C(kBg, 0.9f), C(kBg, 0.9f));
    Text(dl, Semi(), Px(15), ImVec2(Px(64), W.y - Px(80)), C(kAccent), "MULTIPLAYER FOR FALLOUT: NEW VEGAS");

    const float in = EaseOut(V->screenTime / 0.45f);
    const float x = split + Px(70) + (1.0f - in) * Px(30), w = W.x - split - Px(140);
    float y = W.y * 0.5f - Px(250);
    Logo(dl, ImVec2(x + Px(28), y), Px(56), in);
    y += Px(66);
    if (V->screen == LauncherScreen::Waiting) {
        Text(dl, Bold(), Px(34), ImVec2(x, y), C(kText, in), "Check your browser");
        y += Px(56);
        Text(dl, UI(), Px(16), ImVec2(x, y), C(kMuted, in), "Finish logging in on the page that just opened. The launcher carries on by itself once you have.", w);
        y += Px(90);
        Spinner(dl, ImVec2(x + Px(20), y + Px(20)), Px(18), kAccent, Px(3));
        Text(dl, Semi(), Px(16), ImVec2(x + Px(54), y + Px(9)), C(kText, in), "Waiting for " + (V->waitingFor.empty() ? std::string("Steam") : V->waitingFor));
        WindowButtons();
        return;
    }
    Text(dl, Bold(), Px(34), ImVec2(x, y), C(kText, in), "Welcome");
    y += Px(56);
    Text(dl, UI(), Px(16), ImVec2(x, y), C(kMuted, in), "Log in with your Fall-Net account. New here? Create one: no Steam or Discord needed.", w);
    y += Px(56);
    if (!V->message.empty()) {
        const float mh = Measure(UI(), Px(15), V->message, w - Px(60)).y + Px(28);
        const ImRect m(ImVec2(x, y), ImVec2(x + w, y + mh));
        dl->AddRectFilled(m.Min, m.Max, C(kBad, 0.12f), Px(12));
        dl->AddRect(m.Min, m.Max, C(kBad, 0.35f), Px(12), 0, Px(1));
        DrawGlyph(dl, ImVec2(m.Min.x + Px(24), m.Min.y + Px(24)), Px(18), Glyph::Alert, kBad);
        Text(dl, UI(), Px(15), ImVec2(m.Min.x + Px(46), m.Min.y + Px(14)), C(kText), V->message, w - Px(60));
        y += mh + Px(20);
    }
    if (Btn("modern_login", ImRect(ImVec2(x, y), ImVec2(x + w, y + Px(56))), "Log in", 0, true, Px(17))) A->login = true;
    y += Px(70);
    if (Btn("modern_signup", ImRect(ImVec2(x, y), ImVec2(x + w, y + Px(56))), "Create a Fall-Net account", 1, true, Px(16))) A->signUp = true;
    y += Px(70);
    const float half = std::floor((w - Px(12)) * 0.5f);
    if (Btn("modern_steam", ImRect(ImVec2(x, y), ImVec2(x + half, y + Px(48))), "Log in with Steam", 2, true, Px(15))) A->loginSteam = true;
    if (Btn("modern_discord", ImRect(ImVec2(x + w - half, y), ImVec2(x + w, y + Px(48))), "Log in with Discord", 2, true, Px(15))) A->loginDiscord = true;
    y += Px(60);
    if (Btn("modern_forgot", ImRect(ImVec2(x, y), ImVec2(x + w, y + Px(44))), "Forgot your password?", 2, true, Px(15))) A->forgotPassword = true;
    y += Px(74);
    Text(dl, UI(), Px(14), ImVec2(x, y), C(kFaint), "Launcher " + V->version);
    if (!V->edition.empty()) {
        const float lx = x + Measure(UI(), Px(14), "Launcher " + V->version).x + Px(16);
        const float lw = EditionLogo(dl, ImVec2(lx, y - Px(3)), Px(22));
        Text(dl, Semi(), Px(14), ImVec2(lx + (lw > 0.0f ? lw + Px(8) : 0.0f), y), C(kMuted), V->edition);
    }
    WindowButtons();
}

void Launching()
{
    ImDrawList* dl = ImGui::GetWindowDrawList();
    Centre(dl);
    const float in = EaseOut(V->screenTime / 0.45f);
    const float stepsH = V->steps.size() * Px(38);
    ImRect r = CentreCard(Px(820), Px(480) + stepsH);
    r.Translate(ImVec2(0, (1.0f - in) * Px(24)));
    Card(dl, r, Px(22));
    const ImRect pic(r.Min, ImVec2(r.Max.x, r.Min.y + Px(300)));
    if (V->splash && V->splashSize.x > 0) Art(dl, pic, V->splash, V->splashSize, Px(22), ImDrawFlags_RoundCornersTop, in);
    else Art(dl, pic, V->banner, V->bannerSize, Px(22), ImDrawFlags_RoundCornersTop, in);
    dl->AddRectFilledMultiColor(ImVec2(pic.Min.x, pic.Max.y - Px(150)), pic.Max, C(kCard, 0.0f), C(kCard, 0.0f), C(kCard), C(kCard));

    const float x = r.Min.x + Px(44), w = r.GetWidth() - Px(88);
    float y = pic.Max.y - Px(40);
    const ServerRow* s = Selected();
    Text(dl, Bold(), Px(28), ImVec2(x, y), C(kText), "Joining " + (s ? s->name : std::string("the server")));
    y += Px(54);
    for (size_t i = 0; i < V->steps.size(); ++i) {
        const int cur = V->currentStep;
        const ImVec2 c(x + Px(12), y + Px(12));
        if ((int)i < cur) {
            dl->AddCircleFilled(c, Px(12), C(kGood, 0.18f));
            DrawGlyph(dl, c, Px(16), Glyph::Check, kGood, Px(2.2f));
        }
        else if ((int)i == cur) {
            dl->AddCircle(c, Px(11), C(kAccent, 0.2f), 0, Px(2.5f));
            Spinner(dl, c, Px(11), kAccent, Px(2.5f));
        }
        else dl->AddCircle(c, Px(10), C(kFaint, 0.6f), 0, Px(1.5f));
        Text(dl, (int)i == cur ? Semi() : UI(), Px(16), ImVec2(x + Px(40), y + Px(2)), C((int)i < cur ? kMuted : (int)i == cur ? kText : kFaint), V->steps[i]);
        y += Px(38);
    }
    y += Px(14);
    const float shown = Follow("modern_launch_progress", V->progress, 5.0f);
    const ImRect bar(ImVec2(x, y), ImVec2(x + w, y + Px(10)));
    dl->AddRectFilled(bar.Min, bar.Max, C(kCard2), Px(5));
    const float fillX = bar.Min.x + bar.GetWidth() * shown;
    if (shown > 0.0f) {
        dl->AddRectFilledMultiColor(bar.Min, ImVec2(fillX, bar.Max.y), C(kAccentDeep), C(kAccent), C(kAccent), C(kAccentDeep));
        const float u = std::fmod(T * 0.7f, 1.0f);
        const float sx = bar.Min.x + (fillX - bar.Min.x) * u;
        dl->PushClipRect(bar.Min, ImVec2(fillX, bar.Max.y), true);
        dl->AddRectFilledMultiColor(ImVec2(sx - Px(60), bar.Min.y), ImVec2(sx, bar.Max.y), IM_COL32(255, 255, 255, 0), IM_COL32(255, 255, 255, 110), IM_COL32(255, 255, 255, 110), IM_COL32(255, 255, 255, 0));
        dl->PopClipRect();
        GlowRect(dl, ImRect(bar.Min, ImVec2(fillX, bar.Max.y)), Px(5), Px(6), kAccent, 0.4f);
    }
    char pct[16];
    std::snprintf(pct, sizeof(pct), "%d%%", (int)(shown * 100.0f + 0.5f));
    TextRight(dl, Semi(), Px(15), ImVec2(bar.Max.x, y + Px(20)), C(kText), pct);
    Text(dl, UI(), Px(14), ImVec2(x, y + Px(20)), C(kMuted), V->actionText, w - Px(70));
    if (!V->tip.empty()) {
        const float tf = Smooth(SinceChanged("modern_launch_tip", V->tip) / 0.8f);
        dl->AddRectFilled(ImVec2(x, y + Px(62)), ImVec2(x + w, y + Px(63)), C(kLine));
        Text(dl, UI(), Px(14), ImVec2(x, y + Px(78)), C(kFaint, tf), V->tip, w);
    }
    ImGui::SetMouseCursor(ImGuiMouseCursor_Progress);
}

void Playing()
{
    ImDrawList* dl = ImGui::GetWindowDrawList();
    Centre(dl);
    const float in = EaseOut(V->screenTime / 0.45f);
    ImRect r = CentreCard(Px(720), Px(300));
    r.Translate(ImVec2(0, (1.0f - in) * Px(24)));
    Card(dl, r, Px(22));
    const ImVec2 dot(r.Min.x + Px(56), r.Min.y + Px(62));
    for (int i = 0; i < 2; ++i) {
        const float u = std::fmod(T * 0.8f + i * 0.5f, 1.0f);
        dl->AddCircle(dot, Px(8) + Px(26) * u, C(kGood, 0.5f * (1.0f - u)), 0, Px(2));
    }
    dl->AddCircleFilled(dot, Px(8), C(kGood));
    Text(dl, Bold(), Px(15), ImVec2(dot.x + Px(24), dot.y - Px(10)), C(kGood), "LIVE");
    Text(dl, Bold(), Px(30), ImVec2(r.Min.x + Px(44), r.Min.y + Px(108)), C(kText), "Playing on " + V->playingOn);
    Text(dl, UI(), Px(16), ImVec2(r.Min.x + Px(44), r.Min.y + Px(160)), C(kMuted),
        "Keep the launcher open while you play. When you quit the game it puts your game folder back the way it was.", r.GetWidth() - Px(88));
    for (int i = 0; i < 28; ++i) {
        const float hgt = Px(6) + Px(26) * (0.5f + 0.5f * std::sin(T * 2.4f + i * 0.55f) * std::sin(T * 1.1f + i * 0.21f));
        const float bx = r.Min.x + Px(44) + i * Px(14);
        dl->AddRectFilled(ImVec2(bx, r.Max.y - Px(30) - hgt), ImVec2(bx + Px(7), r.Max.y - Px(30)), C(kAccent, 0.35f + 0.4f * (hgt / Px(32))), Px(3));
    }
}

void Prompt()
{
    const SetupPrompt& pr = V->prompt;
    BeginLayer("##modern_prompt");
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float since = SinceChanged("modern_prompt", pr.id);
    const float in = EaseOut(since / 0.25f);
    dl->AddRectFilled(ImVec2(0, 0), W, IM_COL32(4, 5, 6, (int)(190 * in)));
    const float w = Px(760), textW = w - Px(88);
    float h = Px(150) + Measure(UI(), Px(16), pr.body, textW).y;
    const float listH = std::min((float)pr.lines.size() * Px(22) + Px(24), Px(240));
    if (!pr.lines.empty()) h += listH + Px(18);
    if (!pr.fields.empty()) h += Px(58) * (float)pr.fields.size() + Px(6);
    h += Px(80);
    ImRect r = CentreCard(w, h);
    const ImVec2 c = r.GetCenter();
    const float scale = 0.96f + 0.04f * in;
    r = ImRect(c - r.GetSize() * 0.5f * scale, c + r.GetSize() * 0.5f * scale);
    r.Translate(ImVec2(0, (1.0f - in) * Px(16)));
    Card(dl, r, Px(22));
    const ImVec4 col = LevelColour(pr.level);
    const ImVec2 ic(r.Min.x + Px(64), r.Min.y + Px(64));
    dl->AddCircleFilled(ic, Px(24), C(col, 0.16f));
    DrawGlyph(dl, ic, Px(26), pr.level == SetupLevel::Blocking ? Glyph::Cross : Glyph::Alert, col, Px(2.6f));
    const float x = r.Min.x + Px(44);
    Text(dl, Bold(), Px(24), ImVec2(r.Min.x + Px(108), r.Min.y + Px(48)), C(kText), pr.title, w - Px(150));
    float y = r.Min.y + Px(112);
    Text(dl, UI(), Px(16), ImVec2(x, y), C(kMuted), pr.body, textW);
    y += Measure(UI(), Px(16), pr.body, textW).y + Px(18);
    if (!pr.lines.empty()) {
        const ImRect box(ImVec2(x, y), ImVec2(r.Max.x - Px(44), y + listH));
        dl->AddRectFilled(box.Min, box.Max, C(Hex(0x101216)), Px(12));
        BeginScroll("##modern_prompt_lines", box.Min + ImVec2(Px(16), Px(12)), box.GetSize() - ImVec2(Px(22), Px(20)), Hex(0x2A2E37), Px(6));
        ImGui::PushFont(Pick(Mono()), Px(14));
        ImGui::PushStyleColor(ImGuiCol_Text, Hex(0xC9CDD3));
        for (const auto& l : pr.lines) ImGui::TextUnformatted(l.c_str());
        ImGui::PopStyleColor();
        ImGui::PopFont();
        EndScroll();
    }
    for (size_t i = 0; i < pr.fields.size(); ++i) {
        const float iy = r.Max.y - Px(82) - Px(58) * (float)(pr.fields.size() - i);
        dl->AddRectFilled(ImVec2(x, iy), ImVec2(r.Max.x - Px(44), iy + Px(46)), C(kCard2), Px(10));
        if (PromptInput(i, ImVec2(x + Px(4), iy + Px(5)), r.Max.x - Px(44) - x - Px(8), UI(), Px(16), kText, kCard2, kFaint) && !pr.buttons.empty())
            PromptPressed(0);
    }
    float bx = r.Max.x - Px(44);
    for (int i = (int)pr.buttons.size() - 1; i >= 0; --i) {
        const float bw = Measure(Semi(), Px(15), pr.buttons[i]).x + Px(44);
        const ImRect br(ImVec2(bx - bw, r.Max.y - Px(78)), ImVec2(bx, r.Max.y - Px(30)));
        if (Btn(("modern_prompt_btn" + std::to_string(i)).c_str(), br, pr.buttons[i], i == 0 ? 0 : (i == (int)pr.buttons.size() - 1 ? 2 : 1), true, Px(15)))
            PromptPressed(i);
        bx -= bw + Px(10);
    }
    EndLayer();
}

void Draw()
{
    for (int i = 0; i < 8; ++i) {
        if (kPages[i] == V->page) {
            g_Page = i;
        }
    }
    switch (V->screen) {
    case LauncherScreen::Boot: Boot(); break;
    case LauncherScreen::Terms: Terms(); break;
    case LauncherScreen::Folder: Folder(); break;
    case LauncherScreen::Login:
    case LauncherScreen::Waiting: Login(); break;
    case LauncherScreen::Dashboard: Dashboard(); break;
    case LauncherScreen::Launching: Launching(); break;
    case LauncherScreen::Playing: Dashboard(); break;
    }
}

}

void DrawLauncher(const LauncherView& view, LauncherActions& out)
{
    V = &view;
    A = &out;
    ImGui::GetStyle().FontScaleMain = view.textScale;
    ImGuiIO& io = ImGui::GetIO();
    W = io.DisplaySize;
    T = (float)ImGui::GetTime();
    DT = std::max(1.0f / 500.0f, std::min(io.DeltaTime, 0.1f));
    S = std::max(0.7f, std::min(2.5f, std::min(W.x / 1920.0f, W.y / 1080.0f)));

    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(W);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 1));
    ImGui::Begin("##NVOLauncher", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings
        | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoNav);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(3);

    const int theme = (view.theme >= 0 && view.theme <= 2) ? view.theme : 0;
    if (theme == 0) robco::Draw();
    else if (theme == 1) classic::Draw();
    else modern::Draw();

    ImGui::SetCursorScreenPos(ImVec2(0, 0));
    ImGui::Dummy(ImVec2(1, 1));
    ImGui::End();

    if (view.prompt.open && view.screen != LauncherScreen::Terms) {
        if (theme == 0) robco::Prompt();
        else if (theme == 1) classic::Prompt();
        else modern::Prompt();
    }
    if (theme == 0) robco::Tube(robco::g_Screen);
}

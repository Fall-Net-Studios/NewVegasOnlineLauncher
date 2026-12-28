#include "LauncherSettings.h"

#include <windows.h>
#include <mmsystem.h>
#include <string>
#include <vector>

#pragma comment(lib, "winmm.lib")

void AppLog(const std::string& message, bool debugOnly = false);

struct LauncherSetting {
    const char* id;
    const char* group;
    const char* label;
    const char* detail;
    SettingKind kind = SettingKind::Toggle;
    int value = 0;
    int minValue = 0;
    int maxValue = 1;
    int step = 1;
    const char* unit = "";
    bool inGame = false;
    const wchar_t* key = nullptr;
};

static LauncherSetting g_Settings[] = {
    {
        .id = "text_size",
        .group = "Interface",
        .label = "Text size",
        .detail = "How big the launcher's text is.",
        .kind = SettingKind::Bar,
        .value = 100,
        .minValue = 80,
        .maxValue = 130,
        .step = 10,
        .unit = "%",
        .key = L"TextSize",
    },
    {
        .id = "theme",
        .group = "Interface",
        .label = "Theme",
        .detail = "How the launcher looks: a RobCo terminal, a Windows PowerShell window, or a dark modern one.",
        .kind = SettingKind::Choice,
        .value = 0,
        .maxValue = 2,
        .key = L"Theme",
    },
    {
        .id = "animations",
        .group = "Interface",
        .label = "UI animation",
        .detail = "Text typing itself out, CRT scan lines, flicker and fades in the launcher.",
        .value = 1,
        .key = L"Animations",
    },
    {
        .id = "tray",
        .group = "Interface",
        .label = "Minimize to tray",
        .detail = "Closing the launcher keeps it running in the system tray, next to the clock. Right-click its icon there to exit.",
        .value = 0,
        .key = L"MinimizeToTray",
    },

    {
        .id = "game_look",
        .group = "Player interface",
        .label = "In-game look",
        .detail = "Fallout HUD draws NV:O's windows in the game's own font and your HUD colour. Terminal keeps the old green RobCo terminal look.",
        .kind = SettingKind::Choice,
        .value = 0,
        .maxValue = 1,
        .inGame = true,
        .key = L"UILook",
    },
    {
        .id = "game_ui_size",
        .group = "Player interface",
        .label = "UI size",
        .detail = "How big NV:O's own windows are in the game: chat, panels, nameplates. The game's own HUD stays as it is.",
        .kind = SettingKind::Bar,
        .value = 100,
        .minValue = 50,
        .maxValue = 200,
        .step = 10,
        .unit = "%",
        .inGame = true,
        .key = L"UISize",
    },
    {
        .id = "game_text_size",
        .group = "Player interface",
        .label = "Text size",
        .detail = "How big the text in NV:O's own windows is in the game.",
        .kind = SettingKind::Bar,
        .value = 100,
        .minValue = 50,
        .maxValue = 200,
        .step = 10,
        .unit = "%",
        .inGame = true,
        .key = L"TextSize",
    },
    {
        .id = "colored_chat",
        .group = "Player interface",
        .label = "Colored chat",
        .detail = "Every player's name in chat gets a colour of its own that never changes. A custom tag colour is used instead when they have one.",
        .value = 1,
        .inGame = true,
        .key = L"ColoredChat",
    },
    {
        .id = "chat_background",
        .group = "Player interface",
        .label = "Chat background",
        .detail = "How solid the chat's background is while you are not typing in it: 0% is invisible, 100% fully visible.",
        .kind = SettingKind::Bar,
        .value = 20,
        .minValue = 0,
        .maxValue = 100,
        .step = 10,
        .unit = "%",
        .inGame = true,
        .key = L"ChatBackground",
    },
    {
        .id = "game_animations",
        .group = "Player interface",
        .label = "UI animation",
        .detail = "Scan lines, fades and other animations in NV:O's windows in the game.",
        .value = 1,
        .inGame = true,
        .key = L"Animations",
    },
    {
        .id = "chat_timestamps",
        .group = "Player interface",
        .label = "Chat timestamp",
        .detail = "Shows the time each chat message was sent.",
        .value = 0,
        .inGame = true,
        .key = L"ChatTimestamps",
    },
    {
        .id = "less_ui",
        .group = "Player interface",
        .label = "Less UI",
        .detail = "Hides NV:O's extra windows in the game: the pinned missions and the microphone meter. Chat and nameplates stay.",
        .value = 0,
        .inGame = true,
        .key = L"LessUI",
    },
    {
        .id = "ping_indicator",
        .group = "Player interface",
        .label = "Ping indicator",
        .detail = "Shows each player's ping next to their name.",
        .value = 1,
        .inGame = true,
        .key = L"PingIndicator",
    },
    {
        .id = "damage_numbers",
        .group = "Player interface",
        .label = "Damage numbers",
        .detail = "Floating numbers for the damage your hits do.",
        .value = 1,
        .inGame = true,
        .key = L"DamageNumbers",
    },

    {
        .id = "nvr",
        .group = "Graphics",
        .label = "New Vegas Reloaded",
        .detail = "Loads New Vegas Reloaded v4.4.1's lighting and shaders in NV:O, when it is installed. Only the build NV:O recognises can load.",
        .value = 0,
        .key = L"AllowNVR",
    },
    {
        .id = "nvgx",
        .group = "Graphics",
        .label = "Graphics Extender (NVGX)",
        .detail = "Loads NVGX v3.4.1, an unofficial fork of New Vegas Reloaded that takes its place, when it is installed. Get it from nexusmods.com/newvegas/mods/100877. Only that build can load.",
        .value = 0,
        .key = L"AllowNVGX",
    },

    {
        .id = "manual_mode",
        .group = "Security & Privacy",
        .label = "Manual Mode",
        .detail = "The launcher asks before updating itself and before downloading NV:O's files. Both are still needed to play.",
        .value = 0,
        .key = L"ManualMode",
    },
    {
        .id = "offline_mode",
        .group = "Security & Privacy",
        .label = "Offline Mode",
        .detail = "Turns off the online extras NV:O does not need to run: problem reports.",
        .value = 0,
        .key = L"OfflineMode",
    },
    {
        .id = "reports",
        .group = "Security & Privacy",
        .label = "Send problem reports",
        .detail = "After a crash, send the game's log and crash log to the server. Kept for 24 hours, then deleted.",
        .value = 1,
        .key = L"SendReports",
    },

    {
        .id = "voice_enabled",
        .group = "Voice chat",
        .label = "Enable voice chat",
        .detail = "Hear players near you and talk to them.",
        .value = 1,
        .inGame = true,
        .key = L"Enabled",
    },
    {
        .id = "push_to_talk",
        .group = "Voice chat",
        .label = "Push-to-talk",
        .detail = "Hold V to talk. Off, your microphone sends whenever you speak.",
        .value = 1,
        .inGame = true,
        .key = L"PushToTalk",
    },
    {
        .id = "voice_volume",
        .group = "Voice chat",
        .label = "Voice volume",
        .detail = "How loud other players are.",
        .kind = SettingKind::Bar,
        .value = 100,
        .minValue = 0,
        .maxValue = 200,
        .step = 10,
        .unit = "%",
        .inGame = true,
        .key = L"VoiceVolume",
    },
    {
        .id = "mic_volume",
        .group = "Voice chat",
        .label = "Microphone volume",
        .detail = "How loud you are to other players.",
        .kind = SettingKind::Bar,
        .value = 100,
        .minValue = 0,
        .maxValue = 200,
        .step = 10,
        .unit = "%",
        .inGame = true,
        .key = L"MicVolume",
    },
    {
        .id = "input_device",
        .group = "Voice chat",
        .label = "Input device",
        .detail = "The microphone voice chat listens to.",
        .kind = SettingKind::Choice,
        .inGame = true,
        .key = L"InputDevice",
    },
    {
        .id = "output_device",
        .group = "Voice chat",
        .label = "Output device",
        .detail = "The speakers or headphones voice chat plays through.",
        .kind = SettingKind::Choice,
        .inGame = true,
        .key = L"OutputDevice",
    },
    {
        .id = "voice_indicator",
        .group = "Voice chat",
        .label = "Voice chat indicator",
        .detail = "Shows who is talking: [TALKING] on their nameplate, and your own microphone meter.",
        .value = 1,
        .inGame = true,
        .key = L"Indicator",
    },

    {
        .id = "redownload",
        .group = "Game files",
        .label = "Redownload game files",
        .detail = "Downloads NV:O's content pack again at the next Join.",
        .kind = SettingKind::Button,
    },
    {
        .id = "open_folder",
        .group = "Game files",
        .label = "Open game folder",
        .detail = "Opens the game folder in Explorer.",
        .kind = SettingKind::Button,
    },
    {
        .id = "terms",
        .group = "Game files",
        .label = "Terms and rules",
        .detail = "Shows the terms and rules of New Vegas: Online again.",
        .kind = SettingKind::Button,
    },
};

static const wchar_t* kLauncherFile = L".\\NVOPrefs.ini";
static std::wstring g_GameFile;

static std::wstring g_InputDevice;
static std::wstring g_OutputDevice;
static std::vector<std::wstring> g_Mics;
static std::vector<std::wstring> g_Speakers;
static ULONGLONG g_DevicesAt = 0;

static std::string Utf8(const std::wstring& w)
{
    if (w.empty()) {
        return std::string();
    }
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}

static void SaveSetting(const LauncherSetting& s)
{
    if (s.key == nullptr) {
        return;
    }
    std::wstring text = std::to_wstring(s.value);
    if (std::string(s.id) == "input_device") {
        text = g_InputDevice;
    }
    if (std::string(s.id) == "output_device") {
        text = g_OutputDevice;
    }
    if (!s.inGame) {
        WritePrivateProfileStringW(L"Preferences", s.key, text.c_str(), kLauncherFile);
        return;
    }
    if (g_GameFile.empty()) {
        AppLog("Setting not saved yet: the game folder is not known.", true);
        return;
    }
    const wchar_t* section = L"Interface";
    if (std::string(s.group) == "Voice chat") {
        section = L"Voice";
    }
    WritePrivateProfileStringW(section, s.key, text.c_str(), g_GameFile.c_str());
}

void LoadLauncherSettings()
{
    for (LauncherSetting& s : g_Settings) {
        if (s.inGame || s.key == nullptr) {
            continue;
        }
        s.value = GetPrivateProfileIntW(L"Preferences", s.key, s.value, kLauncherFile);
        if (s.value < s.minValue) {
            s.value = s.minValue;
        }
        if (s.value > s.maxValue) {
            s.value = s.maxValue;
        }
    }
    for (LauncherSetting& s : g_Settings) {
        if (std::string(s.id) == "manual_mode" || std::string(s.id) == "offline_mode") {
            s.value = 1;
        }
    }
}

void LoadGameSettings(const std::filesystem::path& fnvRoot)
{
    std::error_code ec;
    std::filesystem::create_directories(fnvRoot / "NVO", ec);
    g_GameFile = (fnvRoot / "NVO" / "game_settings.ini").wstring();
    for (LauncherSetting& s : g_Settings) {
        if (!s.inGame) {
            continue;
        }
        const wchar_t* section = L"Interface";
        if (std::string(s.group) == "Voice chat") {
            section = L"Voice";
        }
        if (std::string(s.id) == "input_device" || std::string(s.id) == "output_device") {
            wchar_t name[128] = L"";
            GetPrivateProfileStringW(section, s.key, L"", name, 128, g_GameFile.c_str());
            if (std::string(s.id) == "input_device") {
                g_InputDevice = name;
            }
            else {
                g_OutputDevice = name;
            }
            continue;
        }
        s.value = GetPrivateProfileIntW(section, s.key, s.value, g_GameFile.c_str());
        if (s.value < s.minValue) {
            s.value = s.minValue;
        }
        if (s.value > s.maxValue) {
            s.value = s.maxValue;
        }
    }
    for (const LauncherSetting& s : g_Settings) {
        if (s.inGame) {
            SaveSetting(s);
        }
    }
    AppLog("Game settings: " + Utf8(g_GameFile), true);
}

int SettingValue(const char* id)
{
    for (const LauncherSetting& s : g_Settings) {
        if (std::string(s.id) == id) {
            return s.value;
        }
    }
    return 0;
}

std::vector<SettingRow> SettingRows(int nvrStatus, int nvgxStatus)
{
    if (GetTickCount64() - g_DevicesAt > 3000) {
        g_DevicesAt = GetTickCount64();
        g_Mics.clear();
        g_Speakers.clear();
        const UINT mics = waveInGetNumDevs();
        for (UINT i = 0; i < mics; ++i) {
            WAVEINCAPSW caps{};
            if (waveInGetDevCapsW(i, &caps, sizeof(caps)) == MMSYSERR_NOERROR) {
                g_Mics.push_back(caps.szPname);
            }
        }
        const UINT speakers = waveOutGetNumDevs();
        for (UINT i = 0; i < speakers; ++i) {
            WAVEOUTCAPSW caps{};
            if (waveOutGetDevCapsW(i, &caps, sizeof(caps)) == MMSYSERR_NOERROR) {
                g_Speakers.push_back(caps.szPname);
            }
        }
    }

    const bool offline = SettingValue("offline_mode") != 0;
    std::vector<SettingRow> rows;
    for (const LauncherSetting& s : g_Settings) {
        const std::string id = s.id;
        if (id == "reports") {
            continue;
        }
        SettingRow r;
        r.id = id;
        r.group = s.group;
        r.label = s.label;
        r.detail = s.detail;
        r.kind = s.kind;
        r.value = s.value;
        r.minValue = s.minValue;
        r.maxValue = s.maxValue;
        r.step = s.step;
        r.unit = s.unit;

        if (id == "theme") {
            r.choices = { "RobCo Terminal", "Classic", "Modern" };
        }
        if (id == "game_look") {
            r.choices = { "Fallout HUD", "Terminal" };
        }
        if (id == "input_device" || id == "output_device") {
            const std::vector<std::wstring>* list = &g_Mics;
            std::wstring picked = g_InputDevice;
            if (id == "output_device") {
                list = &g_Speakers;
                picked = g_OutputDevice;
            }
            r.choices.push_back("Windows default");
            r.value = 0;
            for (size_t i = 0; i < list->size(); ++i) {
                r.choices.push_back(Utf8((*list)[i]));
                if ((*list)[i] == picked) {
                    r.value = (int)i + 1;
                }
            }
            if (!picked.empty() && r.value == 0) {
                r.choices.push_back(Utf8(picked) + " (not plugged in)");
                r.value = (int)r.choices.size() - 1;
            }
            r.maxValue = (int)r.choices.size() - 1;
        }
        if (id == "nvr" && nvrStatus != 1) {
            r.locked = true;
            r.value = 0;
            r.lockedBecause = "Not installed.";
            if (nvrStatus == 2) {
                r.lockedBecause = "The NewVegasReloaded.dll in your game is not one NV:O recognises, so it stays off.";
            }
            if (nvrStatus == 3) {
                r.lockedBecause = "NVGX is installed, and it replaces New Vegas Reloaded. Use Graphics Extender (NVGX) below.";
            }
        }
        if (id == "nvgx" && nvgxStatus != 1) {
            r.locked = true;
            r.value = 0;
            r.lockedBecause = "Not installed.";
            if (nvgxStatus == 2) {
                r.lockedBecause = "The NVGX.dll in your game is not the 3.4.1 build NV:O recognises, so it stays off.";
            }
            if (nvgxStatus == 3) {
                r.lockedBecause = "NVGX.dll is the right build, but NewVegasReloaded.dll is not the one NVGX comes with. Install all of NVGX's files, replacing New Vegas Reloaded's.";
            }
        }
        if (id == "reports" && offline) {
            r.locked = true;
            r.value = 0;
            r.lockedBecause = "Off while Offline Mode is on.";
        }
        if (id == "manual_mode" || id == "offline_mode") {
            r.locked = true;
            r.lockedBecause = "Always on in the Nexus Mods version.";
        }
        rows.push_back(r);
    }
    return rows;
}

void ChangeSetting(const std::string& id, int value)
{
    for (LauncherSetting& s : g_Settings) {
        if (id != s.id) {
            continue;
        }
        if (s.kind == SettingKind::Button) {
            return;
        }
        if (id == "manual_mode" || id == "offline_mode") {
            AppLog(std::string(s.label) + " is always on in the Nexus Mods version.");
            return;
        }
        if (id == "input_device" || id == "output_device") {
            const std::vector<std::wstring>* list = &g_Mics;
            std::wstring* picked = &g_InputDevice;
            if (id == "output_device") {
                list = &g_Speakers;
                picked = &g_OutputDevice;
            }
            if (value == 0) {
                picked->clear();
            }
            else if (value - 1 < (int)list->size()) {
                *picked = (*list)[(size_t)value - 1];
            }
            SaveSetting(s);
            std::string name = Utf8(*picked);
            if (name.empty()) {
                name = "the Windows default";
            }
            AppLog(std::string(s.label) + ": " + name + ".");
            return;
        }
        if (value < s.minValue) {
            value = s.minValue;
        }
        if (value > s.maxValue) {
            value = s.maxValue;
        }
        if (value == s.value) {
            return;
        }
        s.value = value;
        SaveSetting(s);
        std::string said = std::to_string(value) + s.unit;
        if (s.kind == SettingKind::Toggle) {
            said = "off";
            if (value != 0) {
                said = "on";
            }
        }
        AppLog(std::string(s.label) + ": " + said + ".", s.kind == SettingKind::Bar);

        return;
    }
    AppLog("No setting called " + id + ".", true);
}

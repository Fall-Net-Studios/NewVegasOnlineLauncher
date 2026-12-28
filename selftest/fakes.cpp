#define NOMINMAX
#include <windows.h>
#include <string>

int wmain(int, wchar_t**)
{
#ifdef FAKE_LOADER
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    std::wstring dir(self);
    dir = dir.substr(0, dir.find_last_of(L'\\'));
    std::wstring game = dir + L"\\fake\\FalloutNV.exe";
    STARTUPINFOW si{ sizeof(si) };
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(game.c_str(), nullptr, nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, dir.c_str(), &si, &pi)) return 1;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return 0;
#else
    wchar_t secs[16] = L"6";
    GetEnvironmentVariableW(L"NVO_FAKE_GAME_SECONDS", secs, 16);
    Sleep((DWORD)(_wtoi(secs) * 1000));
    return 0;
#endif
}

#pragma once
#include <windows.h>
#include <string>
#include <atomic>

extern std::atomic<bool> g_pingRunning;
extern std::atomic<bool> g_overlayRunning;
extern std::atomic<DWORD> g_gamePid;

void InitializeOverlayLocks();
void CleanupOverlayLocks();
void setOverlayText(const std::wstring& text);
void overlayLoop();
void pingLoop();
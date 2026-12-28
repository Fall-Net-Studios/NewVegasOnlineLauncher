#pragma once

enum class LauncherState {
    Initializing,
    PathPrompt,
    Login,
    WaitingForBrowser,
    Dashboard,
    Processing,
    GameRunning
};

void RenderLauncherUI();
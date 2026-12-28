#pragma once
#include "LauncherScreens.h"
#include <filesystem>
#include <string>
#include <vector>

void LoadLauncherSettings();
void LoadGameSettings(const std::filesystem::path& fnvRoot);
std::vector<SettingRow> SettingRows(int nvrStatus, int nvgxStatus);
void ChangeSetting(const std::string& id, int value);
int SettingValue(const char* id);

void HideToTray();
void ShowWebPage(const std::string& url, int x, int y, int w, int h);
void HideWebPage();
std::string WebPageProblem();

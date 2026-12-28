#pragma once
#include <filesystem>
#include <vector>
#include <string>

struct DLLGuard {
    std::filesystem::path fnvRoot;
    std::filesystem::path backupRootFolder;
    std::filesystem::path backupNvseFolder;
    std::vector<std::filesystem::path> nvoDlls;
    bool armed;

    std::vector<std::string> requiredByGame;

    DLLGuard(const std::filesystem::path& root);
    ~DLLGuard();

    bool isVanillaDLL(const std::string& name);
    void hideNonVanilla();
    void recordNVODLLs();

    void putBack();

    std::vector<std::string> extraAllowed;

    bool hideLoose = false;
    std::vector<std::string> keepLoose;
    int looseHidden = 0;
    void hideLooseFiles();

    std::vector<std::string> hidden;

    static bool recoverStranded(const std::filesystem::path& root);
    void restore();
};
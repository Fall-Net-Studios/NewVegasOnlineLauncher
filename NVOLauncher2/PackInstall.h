#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

struct PackInstallResult {
    bool ok = false;
    size_t installed = 0;
    size_t setAside = 0;
    size_t skipped = 0;
    std::string error;
};

PackInstallResult InstallPack(const std::filesystem::path& extracted, const std::filesystem::path& fnvRoot);

struct PackRemoveResult {
    bool hadRecord = false;
    size_t removed = 0;
    size_t restored = 0;
    size_t failed = 0;
    std::string firstFailure;
};

PackRemoveResult RemovePack(const std::filesystem::path& fnvRoot);

bool PackIsInstalled(const std::filesystem::path& fnvRoot);

std::vector<std::string> PackInstalledPaths(const std::filesystem::path& fnvRoot);

struct LeftoverScan {
    bool packFound = false;
    bool cancelled = false;
    size_t files = 0;
    std::uint64_t bytes = 0;
    std::vector<std::filesystem::path> paths;
    std::vector<std::uint64_t> sizes;
    std::vector<std::uint32_t> crcs;
};

LeftoverScan FindLeftovers(const std::filesystem::path& fnvRoot, const std::vector<std::filesystem::path>& packs,
    std::atomic<float>* progress, const std::atomic<bool>* cancel = nullptr);

std::filesystem::path RemovedLeftoversFolder(const std::filesystem::path& fnvRoot);

struct LeftoverRemoval {
    size_t moved = 0;
    std::uint64_t bytes = 0;
    size_t changed = 0;
    std::string firstFailure;
};

LeftoverRemoval RemoveLeftovers(const std::filesystem::path& fnvRoot, const LeftoverScan& scan);

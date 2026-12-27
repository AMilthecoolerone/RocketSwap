#pragma once
#include "app/Uninstall.h"
#include <windows.h>
#include <wincrypt.h>

namespace rs::app::uninstall {
struct PendingRemoval {
    std::filesystem::path folder;
    std::vector<std::filesystem::path> files;
    bool restart = false;
    bool retrying = false;
    std::wstring remaining;
};
bool RemoveRocketSwapRoots(HCERTSTORE store);
bool RemoveUserRoots();
bool FinishPending(PendingRemoval& pending);
bool RemoveFiles(const std::filesystem::path& executable, bool backup = false,
                 std::wstring* failure = nullptr, PendingRemoval* pending = nullptr);
bool Cleanup(const Plan& plan, bool full, PendingRemoval* pending = nullptr);
bool StartBatch(const std::filesystem::path& root);
}

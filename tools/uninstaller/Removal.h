#pragma once
#include "app/Uninstall.h"

namespace rs::app::uninstall {
bool RemoveFiles(const std::filesystem::path& executable, bool backup = false);
bool Cleanup(const Plan& plan, bool full);
bool StartBatch(const std::filesystem::path& root);
}

#pragma once
#include "backend/Types.h"
#include <filesystem>
#include <string>
#include <utility>

namespace rs::backend {
void SetSaveProfilePlatform(LaunchPlatform platform);
LaunchPlatform SelectedSaveProfilePlatform();
std::wstring SaveProfileArguments();
}

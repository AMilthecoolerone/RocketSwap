#include "backend/SaveProfiles.h"
#include <atomic>

namespace rs::backend {
namespace {
std::atomic<LaunchPlatform> selected{LaunchPlatform::Epic};
std::wstring PlatformArg(LaunchPlatform platform){return platform==LaunchPlatform::Steam?L" --platform steam":L" --platform epic";}

}
void SetSaveProfilePlatform(LaunchPlatform platform){selected.store(platform);}
LaunchPlatform SelectedSaveProfilePlatform(){return selected.load();}
// The closed-game interfaces do not expose an authenticated game account.
// Pass the launcher; the helper detects compatible saves automatically.
// Discord or a linked/spoofed Epic identity is never used as game ownership.
std::wstring SaveProfileArguments(){return PlatformArg(selected.load());}
}

#include "backend/ControllerInput.h"
#include "backend/ControllerSampleCache.h"
#include "backend/ControllerRouting.h"
#include "backend/LegacyControllerClient.h"
#include <utility>

namespace rs::backend {
namespace {
detail::ControllerSample ReadXInput() {
    detail::ControllerSample sample;
    for (DWORD i = 0; i < XUSER_MAX_COUNT; ++i) {
        XINPUT_STATE state{};
        if (XInputGetState(i, &state) != ERROR_SUCCESS) continue;
        sample.connected = true;
        DecodeXInputButtons(state.Gamepad, sample.buttons);
    }
    return sample;
}
detail::ControllerSample CachedXInput() {
    static detail::ControllerSampleCache cache;
    return cache.Sample(ReadXInput, [] { return std::chrono::steady_clock::now(); });
}
detail::ControllerSample IsolatedLegacy() {
    static detail::LegacyControllerClient client([] {
        wchar_t path[32768]{};
        const DWORD size = GetModuleFileNameW(nullptr, path, 32768);
        if (!size || size >= 32768) return std::filesystem::path{};
        return std::filesystem::path(path).parent_path() / L"RocketSwap.ControllerHost.exe";
    }());
    return client.Read();
}
}
std::vector<int> ControllerButtons(bool* connected) {
    auto sample = detail::ReadControllerRequest({true, detail::LegacyRead::Always}, CachedXInput, IsolatedLegacy);
    if (connected) *connected = sample.connected;
    return std::move(sample.buttons);
}
std::vector<int> ControllerButtonsForBindings(const std::vector<int>& bindings) {
    auto sample = detail::ReadControllerRequest(detail::RequestForBindings(bindings), CachedXInput, IsolatedLegacy);
    return std::move(sample.buttons);
}
}

#pragma once
#include <cstdint>
namespace rs::backend::detail {
inline constexpr std::uint32_t ControllerFrameMagic = 0x52534331;
struct ControllerFrame {
    std::uint32_t magic = ControllerFrameMagic;
    std::uint32_t buttons = 0;
    std::uint32_t dpad = 0;
    std::uint32_t connected = 0;
};
static_assert(sizeof(ControllerFrame) == 16);
inline bool ValidControllerFrame(const ControllerFrame& frame) {
    return frame.magic == ControllerFrameMagic && frame.connected <= 1 &&
        (frame.dpad & ~15u) == 0 && (frame.connected || !(frame.buttons | frame.dpad));
}
}

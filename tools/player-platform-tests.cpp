#include "backend/PlayerPlatform.h"
#include <cassert>
int main() {
    using namespace rs::backend;
    for (const auto* id : {"Steam|76561190000000000|0", "Epic|account|0", "EPIC|account|0"})
        assert(PlatformFromPrimaryId(id) == PlayerPlatform::Pc);
    for (const auto* id : {"PS4|account|0", "PS5|account|0", "PSN|account|0"})
        assert(PlatformFromPrimaryId(id) == PlayerPlatform::PlayStation);
    for (const auto* id : {"XboxOne|account|0", "XBL|account|0", "Xbox|account|0"})
        assert(PlatformFromPrimaryId(id) == PlayerPlatform::Xbox);
    for (const auto* id : {"Switch|account|0", "NintendoSwitch|account|0"})
        assert(PlatformFromPrimaryId(id) == PlayerPlatform::NintendoSwitch);
    for (const auto* id : {"", "Epic", "Epic|", "Steam||0", "PsyNet|account|0", "Unknown|account|0"})
        assert(PlatformFromPrimaryId(id) == PlayerPlatform::Unknown);
}

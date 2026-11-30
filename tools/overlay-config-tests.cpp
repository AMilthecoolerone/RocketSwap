#include "backend/OverlayConfigEdit.h"
#include <cassert>
#include <iostream>
int main() {
    using namespace rs::backend;
    const std::string original="[Other]\r\nPacketSendRate=99\r\nBind=Jump\r\n[TAGame.MatchStatsExporter_TA]\r\nPort=49123\r\nPacketSendRate=5\r\nWebPort=49124\r\n";
    const auto fixed=EditOverlayPacketRate(original);
    assert(fixed.find("PacketSendRate=15")!=std::string::npos);
    assert(fixed.find("PacketSendRate=99")!=std::string::npos);
    assert(EditOverlayPacketRate(fixed)==fixed);
    const auto later=fixed+"[NewSettings]\r\nBind=Boost\r\n";
    const auto reverted=EditOverlayPacketRate(later,&original);
    assert(reverted.find("PacketSendRate=5")!=std::string::npos);
    assert(reverted.find("PacketSendRate=15")==std::string::npos);
    assert(reverted.find("Bind=Jump")!=std::string::npos && reverted.find("Bind=Boost")!=std::string::npos);
    assert(reverted.find("Port=49123")!=std::string::npos && reverted.find("WebPort=49124")!=std::string::npos);
    const std::string absent="[Bindings]\nJump=Space\n";
    const auto added=EditOverlayPacketRate(absent);
    const auto removed=EditOverlayPacketRate(added,&absent);
    assert(removed.find("PacketSendRate=")==std::string::npos && removed.find("Jump=Space")!=std::string::npos);
    const std::string spaced="[TAGame.MatchStatsExporter_TA]\n PacketSendRate = 3\nPacketSendRate=4\n[Other]\nPacketSendRate=8\n";
    const auto restored=EditOverlayPacketRate(EditOverlayPacketRate(spaced),&spaced);
    assert(restored.find(" PacketSendRate = 3")!=std::string::npos && restored.find("PacketSendRate=4")!=std::string::npos);
    std::cout<<"Overlay fix/revert preserves other settings: passed\n";
}

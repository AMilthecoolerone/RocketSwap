#include "backend/LoadoutBody.h"
#include <cassert>
#include <iostream>
int main() {
    using namespace rs::backend;
    Item fennec; fennec.id="bodies/4284";fennec.name="Fennec";
    fennec.productId=4284;fennec.category=ItemCategory::Body;
    Item octane=fennec;octane.id="bodies/23";octane.name="Octane";octane.productId=23;
    Item audio=fennec;audio.id="engine_audio/4295";audio.category=ItemCategory::EngineAudio;audio.productId=4295;
    std::vector<Item> items{fennec,octane,audio};
    assert(ResolveLoadoutBody(items,"bodies/4284")->productId==4284);
    assert(ResolveLoadoutBody(items,"bodies/Fennec")->productId==4284);
    assert(ResolveLoadoutBody(items,"bodies/Octane")->productId==23);
    assert(!ResolveLoadoutBody(items,"engine_audio/4295"));
    assert(!ResolveLoadoutBody(items,"bodies/Unknown"));
    assert(!ResolveLoadoutBody(items,""));
    Item conflicting=fennec;conflicting.id="bodies/999";conflicting.productId=999;items.push_back(conflicting);
    assert(!ResolveLoadoutBody(items,"bodies/Fennec"));
    std::cout<<"PASS: current and legacy body IDs, category isolation, unknown and ambiguous bodies.\n";
}

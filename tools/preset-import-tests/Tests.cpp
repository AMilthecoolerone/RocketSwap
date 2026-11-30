#include <iostream>
#include "ui/pages/PresetImport.h"

int main() {
    using nlohmann::json;
    rs::backend::Item paintable;
    paintable.productId = 42;
    paintable.paintable = true;
    paintable.experimentalPaintMask = 1u << 18;
    rs::backend::Item unpainted;
    unpainted.productId = 43;
    std::vector<rs::backend::Item> items{paintable, unpainted};
    // Game paint identifiers need not match their vector positions.
    std::vector<rs::backend::Paint> paints{
        {"none", "Unpainted", 0, true, 0},
        {"extra", "Extra paint", 0, false, 18, true},
        {"red", "Crimson", 0, false, 1}};
    auto entry = [](int product, int paint) {
        return json{{"productId", product}, {"paintId", paint}};
    };
    std::size_t skipped = 0;
    auto result = rs::ui::ResolveSpawnPreset(json::array({
        entry(42, 18), entry(999, 0), entry(43, 1), entry(42, 99),
        entry(3036, 0), entry(43, 0), entry(42, 1)}), items, paints, skipped);
    if (result.size() != 3 || skipped != 4 || result[0].paint->gameId != 18 ||
        result[1].item->productId != 43 || result[1].paint->gameId != 0 ||
        result[2].paint->gameId != 1) return 1;
    result = rs::ui::ResolveSpawnPreset(json::array({entry(42, 1)}), items, paints, skipped);
    if (result.size() != 1 || skipped != 0) return 2;
    result = rs::ui::ResolveSpawnPreset(json::array({entry(999, 0)}), items, paints, skipped);
    if (!result.empty() || skipped != 1) return 3;
    result = rs::ui::ResolveSpawnPreset(json::array(), items, paints, skipped);
    if (!result.empty() || skipped != 0) return 4;
    for (const auto& malformed : {json{{"productId", 42}},
            json{{"productId", 42}, {"paintId", "1"}}, json(42)}) {
        bool rejected = false;
        try { rs::ui::ResolveSpawnPreset(json::array({entry(42, 0), malformed}), items, paints, skipped); }
        catch (...) { rejected = true; }
        if (!rejected) return 5;
    }
    std::cout << "Preset import regression checks passed.\n";
}

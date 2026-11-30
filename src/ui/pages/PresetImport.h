#pragma once

#include <algorithm>
#include <stdexcept>
#include <unordered_map>
#include <nlohmann/json.hpp>
#include "backend/Types.h"

namespace rs::ui {
struct SpawnPresetEntry {
    const backend::Item* item;
    const backend::Paint* paint;
};

inline std::vector<SpawnPresetEntry> ResolveSpawnPreset(
    const nlohmann::json& entries, const std::vector<backend::Item>& items,
    const std::vector<backend::Paint>& paints, std::size_t& unavailable) {
    unavailable = 0;
    std::unordered_map<int, const backend::Item*> products;
    for (const auto& item : items)
        if (item.productId > 0) products.try_emplace(item.productId, &item);
    std::vector<SpawnPresetEntry> result;
    for (const auto& entry : entries) {
        // Malformed entries are errors; catalogue differences can be skipped.
        if (!entry.at("productId").is_number_integer() ||
            !entry.at("paintId").is_number_integer())
            throw std::invalid_argument("Invalid preset item identifiers");
        const int productId = entry.at("productId").get<int>();
        const int paintId = entry.at("paintId").get<int>();
        const auto product = products.find(productId);
        const auto paint = std::find_if(paints.begin(), paints.end(),
            [paintId](const backend::Paint& candidate) { return candidate.gameId == paintId; });
        if (product == products.end() || productId == 3036 || paint == paints.end() ||
            !backend::SupportsSpawnPaint(*product->second, *paint)) {
            ++unavailable;
            continue;
        }
        result.push_back({product->second, &*paint});
    }
    return result;
}
} // namespace rs::ui

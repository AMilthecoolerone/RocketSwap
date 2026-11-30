#pragma once
#include "backend/Services.h"

namespace rs::backend {
// A selection is an explicit unpainted batch, not the complete catalogue.
// SpawnAllLocal validates full catalogue coverage and expands paint variants.
inline bool SpawnSelectedItems(ILoadoutService& loadouts, const std::vector<Item>& items,
                               std::size_t& added, std::size_t& skipped) {
    std::vector<std::pair<Item, int>> variants;
    variants.reserve(items.size());
    for (const Item& item : items) variants.emplace_back(item, 0);
    return loadouts.SpawnItemVariants(variants, added, skipped);
}
}

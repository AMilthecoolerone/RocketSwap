#pragma once
#include "backend/Types.h"
#include <string_view>
#include <vector>

namespace rs::backend {
// Saved loadouts used category/name identifiers before the catalogue switched
// to category/product-ID. Resolve both without guessing an unrelated body.
inline const Item* ResolveLoadoutBody(const std::vector<Item>& items,
                                      std::string_view savedId) {
    for (const auto& item : items)
        if (item.category == ItemCategory::Body && item.productId > 0 &&
            item.id == savedId) return &item;
    constexpr std::string_view prefix = "bodies/";
    if (!savedId.starts_with(prefix)) return nullptr;
    const auto name = savedId.substr(prefix.size());
    const Item* match = nullptr;
    for (const auto& item : items)
        if (item.category == ItemCategory::Body && item.productId > 0 &&
            item.name == name) {
            if (match && match->productId != item.productId) return nullptr;
            match = &item;
        }
    return match;
}
}

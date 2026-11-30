#pragma once

#include <fstream>
#include <filesystem>
#include <string>
#include <unordered_set>
#include <nlohmann/json.hpp>

namespace rs::backend {

// Missing, unknown or malformed metadata must never enable painted spawning.
inline std::unordered_set<int> LoadPaintableProducts(const std::filesystem::path& path) {
    std::unordered_set<int> result;
    try {
        std::ifstream input(path, std::ios::binary);
        const auto root = nlohmann::json::parse(input);
        const auto& products = root.at("products");
        if (!products.is_object()) return {};
        for (const auto& [id, paintable] : products.items()) {
            if (!paintable.is_boolean() || !paintable.get<bool>()) continue;
            try {
                std::size_t consumed = 0;
                const int productId = std::stoi(id, &consumed);
                if (productId > 0 && consumed == id.size()) result.insert(productId);
            } catch (...) { }
        }
    } catch (...) { return {}; }
    return result;
}

} // namespace rs::backend

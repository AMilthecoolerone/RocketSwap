#include "backend/CatalogPaintability.h"
#include <cassert>
#include <iostream>

int main() {
    const auto products = rs::backend::LoadPaintableProducts("assets/catalog/paintability.json");
    assert(!products.empty());
    assert(!products.contains(11330)); // Cosmological
    assert(!products.contains(32));    // Alpha Gold Rush
    assert(!products.contains(1));     // 8-Ball
    assert(products.contains(23));     // Octane
    assert(products.contains(4284));   // Fennec
    assert(!products.contains(999999));
    assert(rs::backend::LoadPaintableProducts("missing-paintability.json").empty());
    const auto fixture = std::filesystem::temp_directory_path() / "rs-paintability-test.json";
    { std::ofstream out(fixture); out << R"({"products":{"23":true,"32":false,"99":"true","23junk":true,"-1":true}})"; }
    assert(rs::backend::LoadPaintableProducts(fixture) == std::unordered_set<int>{23});
    { std::ofstream out(fixture); out << "invalid"; }
    assert(rs::backend::LoadPaintableProducts(fixture).empty());
    std::filesystem::remove(fixture);
    std::cout << "Paintability regression tests passed\n";
}

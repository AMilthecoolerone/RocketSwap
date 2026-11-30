#include "backend/Types.h"

namespace rs::backend {

const char* CategoryLabel(ItemCategory category) {
    switch (category) {
        case ItemCategory::Body: return "Bodies";
        case ItemCategory::Wheels: return "Wheels";
        case ItemCategory::Boost: return "Boosts";
        case ItemCategory::Decal: return "Decals";
        case ItemCategory::Topper: return "Toppers";
        case ItemCategory::Antenna: return "Antennas";
        case ItemCategory::Trail: return "Trails";
        case ItemCategory::Explosion: return "Explosions";
        case ItemCategory::Banner: return "Banners";
        case ItemCategory::PlayerAnthem: return "Anthems";
        case ItemCategory::EngineAudio: return "Engine Audio";
        case ItemCategory::AvatarBorder: return "Avatar Borders";
        case ItemCategory::Other: return "Other";
        case ItemCategory::PaintFinish: return "Paint Finishes";
        case ItemCategory::Crate: return "Crates";
        case ItemCategory::Blueprint: return "Blueprints";
        case ItemCategory::BoostAudio: return "Boost Audio";
        case ItemCategory::PlayerTitle: return "Titles";
        case ItemCategory::Currency: return "Currency";
        default: return "Items";
    }
}

const char* CategorySlug(ItemCategory category) {
    switch (category) {
        case ItemCategory::Body: return "bodies";
        case ItemCategory::Wheels: return "wheels";
        case ItemCategory::Boost: return "boosts";
        case ItemCategory::Decal: return "decals";
        case ItemCategory::Topper: return "toppers";
        case ItemCategory::Antenna: return "antennas";
        case ItemCategory::Trail: return "trails";
        case ItemCategory::Explosion: return "explosions";
        case ItemCategory::Banner: return "banners";
        case ItemCategory::PlayerAnthem: return "anthems";
        case ItemCategory::EngineAudio: return "engine-audio";
        case ItemCategory::AvatarBorder: return "avatar-borders";
        case ItemCategory::Other: return "other";
        case ItemCategory::PaintFinish: return "paint-finishes";
        case ItemCategory::Crate: return "crates";
        case ItemCategory::Blueprint: return "blueprints";
        case ItemCategory::BoostAudio: return "boost-audio";
        case ItemCategory::PlayerTitle: return "titles";
        case ItemCategory::Currency: return "currency";
        default: return "items";
    }
}

const char* RarityLabel(Rarity rarity) {
    switch (rarity) {
        case Rarity::Common: return "Common";
        case Rarity::Uncommon: return "Uncommon";
        case Rarity::Rare: return "Rare";
        case Rarity::VeryRare: return "Very Rare";
        case Rarity::Import: return "Import";
        case Rarity::Exotic: return "Exotic";
        case Rarity::BlackMarket: return "Black Market";
        case Rarity::Limited: return "Limited";
        default: return "Unknown";
    }
}

unsigned int RarityColor(Rarity rarity) {
    // Muted relatives of the in-game rarity colours; saturated enough to read
    // as a category, restrained enough not to fight the accent.
    switch (rarity) {
        case Rarity::Common: return 0x8A949C;
        case Rarity::Uncommon: return 0x5FA9C9;
        case Rarity::Rare: return 0x5C7FE0;
        case Rarity::VeryRare: return 0x9A6FE0;
        case Rarity::Import: return 0xD05F6B;
        case Rarity::Exotic: return 0xE0B04A;
        case Rarity::BlackMarket: return 0xC46BD4;
        case Rarity::Limited: return 0xD98A46;
        default: return 0x8A949C;
    }
}

const char* PlatformLabel(LaunchPlatform platform) {
    switch (platform) {
        case LaunchPlatform::Epic: return "Epic Games";
        case LaunchPlatform::Steam: return "Steam";
        case LaunchPlatform::Heroic: return "Heroic";
        default: return "Unknown";
    }
}

}  // namespace rs::backend

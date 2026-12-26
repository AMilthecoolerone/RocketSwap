// Backend pipeline for the native 3D Decal Studio:
// car/skin catalog, local UModel preparation, WIC RGBA image I/O, and
// RocketSwap decal pack ZIP / Custom Textures library export.
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace rs::backend {

struct RgbaImage {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> pixels;  // width * height * 4 (RGBA)

    bool valid() const {
        return width > 0 && height > 0 &&
               pixels.size() == static_cast<size_t>(width) * static_cast<size_t>(height) * 4;
    }
};

struct StudioSkin {
    int id = 0;
    std::string name;
    std::string skinUpk;
};

struct StudioCar {
    int id = 0;
    std::string name;
    std::string bodyUpk;
    bool available = false;
    bool popular = false;
    std::vector<StudioSkin> skins;
};

struct PreparedCarAssets {
    int bodyId = 0;
    std::string carName;
    std::filesystem::path modelGltf;
    std::filesystem::path wheelsGltf;
    std::filesystem::path bodyTexture;
    std::filesystem::path chassisTexture;
    std::filesystem::path maskTexture;
    std::filesystem::path wheelTexture;
    std::filesystem::path decalTexture;
    bool decalIsDiffuse = false;  // finished artwork rather than a colour mask
    std::vector<int> materialRoles{0, 1};
    std::string warning;
};

// Monotonic revision bumped whenever Decal Studio saves a pack to the
// Custom Decals library so CustomTexturesPage refreshes automatically.
uint64_t CustomTexturesLibraryRevision();
void BumpCustomTexturesLibraryRevision();

// Loads all cars from bodies_catalog.json & skins_catalog.json, marking which
// packages exist in |installRoot|/TAGame/CookedPCConsole.
bool LoadStudioCatalog(const std::filesystem::path& assetsDir,
                       const std::filesystem::path& installRoot,
                       std::vector<StudioCar>& outCars,
                       std::string& outError);

// Locates umodel_64.exe / umodel.exe if installed on disk.
std::filesystem::path FindUModelExecutable(const std::filesystem::path& assetsDir);

// Pinned SHA-256 of the verified gildor.org umodel_win32.zip archive.
inline constexpr const char* kPinnedUModelArchiveSha256 =
    "2cead261b360dbcc3e703f091837b415f868250dd6a73a154f4232d09e226ef8";

// Verifies |filePath| against |expectedSha256Hex| (64 lowercase hex digits).
bool VerifyFileSha256(const std::filesystem::path& filePath,
                      std::string_view expectedSha256Hex,
                      std::string& outError);

// Downloads UE Viewer (umodel_win32.zip) into %LOCALAPPDATA%\RocketSwapRS\Tools\umodel.
bool DownloadUModelExecutable(std::filesystem::path& outExecutable, std::string& outError);

// Exports glTF meshes and PNG textures for |car| into %LOCALAPPDATA%\RocketSwapRS\GarageCache.
// Never modifies the Rocket League installation.
bool PrepareCarAssets(const std::filesystem::path& assetsDir,
                      const std::filesystem::path& installRoot,
                      const std::filesystem::path& umodelExe,
                      const StudioCar& car,
                      int decalId,
                      PreparedCarAssets& outAssets,
                      std::string& outError);

// Image helpers (WIC-backed).
bool LoadRgbaImage(const std::filesystem::path& path, RgbaImage& outImage, std::string& outError);
bool SaveRgbaPng(const std::filesystem::path& path, const RgbaImage& image,
                 bool forceOpaqueAlpha, std::string& outError);
RgbaImage ResizeRgbaImage(const RgbaImage& source, int targetWidth, int targetHeight);

// Validates that a named target decal has editable full-color artwork.
bool InspectDecalTarget(const std::filesystem::path& assetsDir,
                        const std::filesystem::path& installRoot,
                        int skinId,
                        std::string& outError);

// Filters a car's skin IDs down to those with editable full-color artwork.
bool FilterUsableCarDecals(const std::filesystem::path& assetsDir,
                           const std::filesystem::path& installRoot,
                           const std::vector<int>& skinIds,
                           std::vector<int>& outValidIds);

// Creates a RocketSwap-importable decal pack ZIP containing decal.json + diffuse.png.
bool ExportDecalZip(const std::filesystem::path& outZipPath,
                    int bodyId,
                    const std::string& decalName,
                    const RgbaImage& diffuse,
                    std::string& outError,
                    int targetSkinId = 0);

// Saves a decal directly into %LOCALAPPDATA%\RocketSwapRS\CustomTextures\Mods\Custom Decals.
bool SaveDecalToLibrary(int bodyId,
                        const std::string& carName,
                        const std::string& decalName,
                        const RgbaImage& diffuse,
                        std::filesystem::path& outFolder,
                        std::string& outError,
                        int targetSkinId = 0,
                        const std::string& targetSkinName = {});

}  // namespace rs::backend

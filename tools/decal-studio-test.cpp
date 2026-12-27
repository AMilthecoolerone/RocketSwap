#include <cassert>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

#include "backend/DecalStudio.h"
#include "backend/GltfMesh.h"
#include "backend/ZipArchive.h"

namespace fs = std::filesystem;
using Json = nlohmann::json;

namespace {

void AppendFloat(std::vector<uint8_t>& buf, float value) {
    const uint8_t* ptr = reinterpret_cast<const uint8_t*>(&value);
    buf.insert(buf.end(), ptr, ptr + sizeof(float));
}

void AppendUint32(std::vector<uint8_t>& buf, uint32_t value) {
    const uint8_t* ptr = reinterpret_cast<const uint8_t*>(&value);
    buf.insert(buf.end(), ptr, ptr + sizeof(uint32_t));
}

void WriteSyntheticGltf(const fs::path& dir) {
    // Two triangles at y = 0.5 facing +Y, one on z >= 0 (right side) and one on z <= 0 (left side).
    const float positions[] = {
        -0.5f, 0.5f, 0.0f,  0.5f, 0.5f, 0.0f,  0.0f, 0.5f, 0.6f,   // tri 0 (+Z)
        -0.5f, 0.5f, 0.0f,  0.0f, 0.5f, -0.6f, 0.5f, 0.5f, 0.0f,   // tri 1 (-Z)
    };
    const float normals[] = {
        0.0f, 1.0f, 0.0f,  0.0f, 1.0f, 0.0f,  0.0f, 1.0f, 0.0f,
        0.0f, 1.0f, 0.0f,  0.0f, 1.0f, 0.0f,  0.0f, 1.0f, 0.0f,
    };
    const float uvs[] = {
        0.1f, 0.2f,  0.9f, 0.2f,  0.5f, 0.8f,
        0.1f, 0.2f,  0.5f, 0.9f,  0.9f, 0.2f,
    };
    const uint32_t indices[] = {0, 1, 2, 3, 4, 5};

    std::vector<uint8_t> bin;
    const size_t posOffset = 0;
    for (float v : positions) AppendFloat(bin, v);
    const size_t posLen = bin.size() - posOffset;

    const size_t normOffset = bin.size();
    for (float v : normals) AppendFloat(bin, v);
    const size_t normLen = bin.size() - normOffset;

    const size_t uvOffset = bin.size();
    for (float v : uvs) AppendFloat(bin, v);
    const size_t uvLen = bin.size() - uvOffset;

    const size_t idxOffset = bin.size();
    for (uint32_t i : indices) AppendUint32(bin, i);
    const size_t idxLen = bin.size() - idxOffset;

    {
        std::ofstream binOut(dir / "car.bin", std::ios::binary | std::ios::trunc);
        binOut.write(reinterpret_cast<const char*>(bin.data()),
                     static_cast<std::streamsize>(bin.size()));
    }

    const Json gltf = {
        {"asset", {{"version", "2.0"}}},
        {"buffers", {{{"uri", "car.bin"}, {"byteLength", bin.size()}}}},
        {"bufferViews",
         {
             {{"buffer", 0}, {"byteOffset", posOffset}, {"byteLength", posLen}},
             {{"buffer", 0}, {"byteOffset", normOffset}, {"byteLength", normLen}},
             {{"buffer", 0}, {"byteOffset", uvOffset}, {"byteLength", uvLen}},
             {{"buffer", 0}, {"byteOffset", idxOffset}, {"byteLength", idxLen}},
         }},
        {"accessors",
         {
             {{"bufferView", 0},
              {"componentType", 5126},
              {"count", 6},
              {"type", "VEC3"},
              {"min", {-0.5, 0.5, -0.6}},
              {"max", {0.5, 0.5, 0.6}}},
             {{"bufferView", 1}, {"componentType", 5126}, {"count", 6}, {"type", "VEC3"}},
             {{"bufferView", 2}, {"componentType", 5126}, {"count", 6}, {"type", "VEC2"}},
             {{"bufferView", 3}, {"componentType", 5125}, {"count", 6}, {"type", "SCALAR"}},
         }},
        {"meshes",
         {{{"primitives",
            {{{"attributes", {{"POSITION", 0}, {"NORMAL", 1}, {"TEXCOORD_0", 2}}},
              {"indices", 3},
              {"material", 0}}}}}}},
        {"nodes",
         {{{"name", "BodyRoot"},
           {"mesh", 0},
           {"translation", {0.0, 0.0, 0.0}},
           {"children", {1}}},
          {{"name", "FR_WheelTranslation_jnt"}, {"translation", {1.2, -0.1, 0.7}}}}},
        {"scenes", {{{"nodes", {0}}}}},
        {"scene", 0},
    };

    std::ofstream gltfOut(dir / "car.gltf", std::ios::binary | std::ios::trunc);
    gltfOut << gltf.dump(2);
}

void TestGltfRaycast(const fs::path& scratch) {
    const fs::path gltfDir = scratch / "gltf";
    fs::create_directories(gltfDir);
    WriteSyntheticGltf(gltfDir);

    rs::backend::GltfModel model;
    std::string error;
    const bool loaded = rs::backend::LoadGltfModel(gltfDir / "car.gltf", model, error);
    assert(loaded && error.empty());
    assert(model.valid);
    assert(model.primitives.size() == 1);
    assert(model.primitives[0].vertices.size() == 6);
    assert(model.primitives[0].indices.size() == 6);

    bool foundWheelBone = false;
    for (const auto& node : model.nodes) {
        if (node.name == "FR_WheelTranslation_jnt") {
            foundWheelBone = true;
            assert(std::abs(node.position.x - 1.2f) < 1e-4f);
            assert(std::abs(node.position.z - 0.7f) < 1e-4f);
        }
    }
    assert(foundWheelBone);

    rs::backend::RayHit hit;
    const std::vector<int> prims = {0};
    const bool hitOk = rs::backend::RaycastPrimitives(
        model, prims, {0.0f, 2.0f, 0.3f}, {0.0f, -1.0f, 0.0f}, hit);
    assert(hitOk && hit.hit);
    assert(hit.point.z > 0.25f);
    assert(hit.u > 0.45f && hit.u < 0.55f);
    assert(hit.v > 0.45f && hit.v < 0.55f);
}

void TestResizeAndExportDecalZip(const fs::path& scratch) {
    rs::backend::RgbaImage img;
    img.width = 4;
    img.height = 4;
    img.pixels.resize(4 * 4 * 4);
    for (int i = 0; i < 16; ++i) {
        img.pixels[static_cast<size_t>(i) * 4 + 0] = 200;
        img.pixels[static_cast<size_t>(i) * 4 + 1] = 80;
        img.pixels[static_cast<size_t>(i) * 4 + 2] = 40;
        img.pixels[static_cast<size_t>(i) * 4 + 3] = 0;  // intentionally 0; export forces 255
    }

    const rs::backend::RgbaImage resized = rs::backend::ResizeRgbaImage(img, 16, 16);
    assert(resized.valid());
    assert(resized.width == 16 && resized.height == 16);
    assert(resized.pixels[0] == 200);

    const fs::path zipPath = scratch / "fennec_test_decal.zip";
    std::string error;
    const bool exported =
        rs::backend::ExportDecalZip(zipPath, 4284, "Contract Test Decal", resized, error);
    assert(exported && error.empty());
    assert(fs::is_regular_file(zipPath));

    const fs::path extracted = scratch / "extracted";
    const bool unzipped = rs::backend::ExtractZipSafely(zipPath, extracted, error);
    assert(unzipped && error.empty());
    assert(fs::is_regular_file(extracted / "decal.json"));
    assert(fs::is_regular_file(extracted / "diffuse.png"));

    Json manifest;
    std::ifstream in(extracted / "decal.json", std::ios::binary);
    in >> manifest;
    assert(manifest.contains("Contract Test Decal"));
    assert(manifest["Contract Test Decal"]["BodyID"].get<int>() == 4284);
    assert(manifest["Contract Test Decal"]["SkinID"].get<int>() == 0);
    assert(manifest["Contract Test Decal"]["Body"]["Diffuse"].get<std::string>() == "diffuse.png");

    rs::backend::RgbaImage reloaded;
    const bool pngOk = rs::backend::LoadRgbaImage(extracted / "diffuse.png", reloaded, error);
    assert(pngOk && error.empty());
    assert(reloaded.width == 16 && reloaded.height == 16);
    assert(reloaded.pixels[3] == 255);  // opaque alpha enforced for Body.Diffuse
    // Red and blue keep their places in the saved picture.
    assert(reloaded.pixels[0] == 200 && reloaded.pixels[1] == 80 && reloaded.pixels[2] == 40);
}

void TestFileSha256Verification(const fs::path& scratch) {
    const fs::path sampleFile = scratch / "sample.bin";
    {
        std::ofstream out(sampleFile, std::ios::binary | std::ios::trunc);
        out << "abc";
    }
    std::string error = "stale";
    const bool exactOk = rs::backend::VerifyFileSha256(
        sampleFile, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", error);
    assert(exactOk && error.empty());

    const bool badHash = rs::backend::VerifyFileSha256(
        sampleFile, rs::backend::kPinnedUModelArchiveSha256, error);
    assert(!badHash && !error.empty());

    const bool missingOk = rs::backend::VerifyFileSha256(
        scratch / "missing.zip", rs::backend::kPinnedUModelArchiveSha256, error);
    assert(!missingOk && !error.empty());
}

}  // namespace

int main(int argc, char** argv) {
    const fs::path baseScratch =
        argc > 1 ? fs::path(argv[1]) : (fs::temp_directory_path() / "rocketswap-decal-studio-test");
    std::error_code ec;
    fs::remove_all(baseScratch, ec);
    fs::create_directories(baseScratch, ec);

    TestGltfRaycast(baseScratch);
    TestResizeAndExportDecalZip(baseScratch);
    TestFileSha256Verification(baseScratch);

    if (argc > 2) {
        std::vector<rs::backend::StudioCar> cars;
        std::string error;
        const bool catOk = rs::backend::LoadStudioCatalog(fs::path(argv[2]), {}, cars, error);
        assert(catOk && error.empty());
        assert(!cars.empty());
        bool foundFennec = false;
        for (const auto& car : cars) {
            if (car.id == 4284 && car.name == "Fennec") {
                foundFennec = true;
                break;
            }
        }
        assert(foundFennec);
    }

    fs::remove_all(baseScratch, ec);
    std::cout << "RocketSwapDecalStudioContracts PASS\n";
    return 0;
}

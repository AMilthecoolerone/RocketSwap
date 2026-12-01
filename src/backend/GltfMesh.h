// Minimal glTF 2.0 mesh & skeleton loader plus CPU ray-triangle picking.
#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace rs::backend {

struct Vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

struct Mat4 {
    std::array<float, 16> m{
        1.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f,
    };

    static Mat4 Identity() { return {}; }
    static Mat4 Translation(float x, float y, float z);
    static Mat4 RotationY(float radians);
    static Mat4 RotationX(float radians);
    static Mat4 Perspective(float fovYRadians, float aspect, float nearZ, float farZ);
    static Mat4 LookAt(const Vec3& eye, const Vec3& target, const Vec3& up);
    static Mat4 Multiply(const Mat4& a, const Mat4& b);
    static Mat4 Transpose(const Mat4& a);
};

struct GltfVertex {
    float px = 0.0f;
    float py = 0.0f;
    float pz = 0.0f;
    float nx = 0.0f;
    float ny = 1.0f;
    float nz = 0.0f;
    float u = 0.0f;
    float v = 0.0f;
};

struct GltfPrimitive {
    std::vector<GltfVertex> vertices;
    std::vector<uint32_t> indices;
    int materialIndex = 0;
};

struct GltfNodeTransform {
    std::string name;
    Vec3 position;
};

struct GltfModel {
    std::vector<GltfPrimitive> primitives;
    std::vector<GltfNodeTransform> nodes;
    Vec3 minBounds{0.0f, 0.0f, 0.0f};
    Vec3 maxBounds{0.0f, 0.0f, 0.0f};
    bool valid = false;
};

struct RayHit {
    bool hit = false;
    float distance = 0.0f;
    float u = 0.0f;
    float v = 0.0f;
    Vec3 point;
    Vec3 normal;
    int primitiveIndex = -1;
};

bool LoadGltfModel(const std::filesystem::path& path, GltfModel& outModel, std::string& error);

// Raycasts the selected primitive indices of |model| in model local space.
bool RaycastPrimitives(const GltfModel& model, const std::vector<int>& primitiveIndices,
                       const Vec3& origin, const Vec3& direction, RayHit& outHit);

}  // namespace rs::backend

#include "backend/GltfMesh.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <nlohmann/json.hpp>

namespace rs::backend {
namespace {

using Json = nlohmann::json;

Vec3 Sub(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 Add(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 Scale(const Vec3& v, float s) { return {v.x * s, v.y * s, v.z * s}; }
float Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 Cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
float Length(const Vec3& v) { return std::sqrt(Dot(v, v)); }
Vec3 Normalize(const Vec3& v) {
    const float len = Length(v);
    return len > 1e-7f ? Scale(v, 1.0f / len) : Vec3{0.0f, 1.0f, 0.0f};
}

Mat4 FromQuat(float qx, float qy, float qz, float qw) {
    const float xx = qx * qx, yy = qy * qy, zz = qz * qz;
    const float xy = qx * qy, xz = qx * qz, yz = qy * qz;
    const float wx = qw * qx, wy = qw * qy, wz = qw * qz;
    Mat4 out;
    out.m = {
        1.0f - 2.0f * (yy + zz), 2.0f * (xy + wz),        2.0f * (xz - wy),        0.0f,
        2.0f * (xy - wz),        1.0f - 2.0f * (xx + zz), 2.0f * (yz + wx),        0.0f,
        2.0f * (xz + wy),        2.0f * (yz - wx),        1.0f - 2.0f * (xx + yy), 0.0f,
        0.0f,                    0.0f,                    0.0f,                    1.0f,
    };
    return out;
}

Mat4 FromScale(float sx, float sy, float sz) {
    Mat4 out;
    out.m[0] = sx;
    out.m[5] = sy;
    out.m[10] = sz;
    return out;
}

Vec3 TransformPoint(const Mat4& mat, const Vec3& p) {
    return {
        p.x * mat.m[0] + p.y * mat.m[4] + p.z * mat.m[8] + mat.m[12],
        p.x * mat.m[1] + p.y * mat.m[5] + p.z * mat.m[9] + mat.m[13],
        p.x * mat.m[2] + p.y * mat.m[6] + p.z * mat.m[10] + mat.m[14],
    };
}

Vec3 TransformDir(const Mat4& mat, const Vec3& d) {
    return Normalize({
        d.x * mat.m[0] + d.y * mat.m[4] + d.z * mat.m[8],
        d.x * mat.m[1] + d.y * mat.m[5] + d.z * mat.m[9],
        d.x * mat.m[2] + d.y * mat.m[6] + d.z * mat.m[10],
    });
}

Mat4 NodeLocalMatrix(const Json& node) {
    if (node.contains("matrix") && node["matrix"].is_array() && node["matrix"].size() == 16) {
        Mat4 out;
        for (size_t i = 0; i < 16; ++i) out.m[i] = node["matrix"][i].get<float>();
        return out;
    }
    Mat4 t = Mat4::Identity();
    if (node.contains("translation") && node["translation"].is_array() && node["translation"].size() == 3) {
        t = Mat4::Translation(node["translation"][0].get<float>(),
                              node["translation"][1].get<float>(),
                              node["translation"][2].get<float>());
    }
    Mat4 r = Mat4::Identity();
    if (node.contains("rotation") && node["rotation"].is_array() && node["rotation"].size() == 4) {
        r = FromQuat(node["rotation"][0].get<float>(), node["rotation"][1].get<float>(),
                     node["rotation"][2].get<float>(), node["rotation"][3].get<float>());
    }
    Mat4 s = Mat4::Identity();
    if (node.contains("scale") && node["scale"].is_array() && node["scale"].size() == 3) {
        s = FromScale(node["scale"][0].get<float>(), node["scale"][1].get<float>(),
                      node["scale"][2].get<float>());
    }
    // glTF defines M = T * R * S in column-vector convention, which in our
    // row-vector storage (p' = p * M) corresponds to S * R * T.
    return Mat4::Multiply(Mat4::Multiply(s, r), t);
}

bool ReadBytes(const std::filesystem::path& path, std::vector<uint8_t>& out) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) return false;
    const auto sz = in.tellg();
    if (sz <= 0) return false;
    out.resize(static_cast<size_t>(sz));
    in.seekg(0);
    return static_cast<bool>(in.read(reinterpret_cast<char*>(out.data()), sz));
}

struct AccessorView {
    const uint8_t* base = nullptr;
    size_t count = 0;
    size_t stride = 0;
    int componentType = 0;
    size_t components = 0;
    bool valid = false;

    float ReadFloat(size_t index, size_t comp) const {
        const uint8_t* ptr = base + index * stride + comp * sizeof(float);
        float v = 0.0f;
        std::memcpy(&v, ptr, sizeof(float));
        return v;
    }

    uint32_t ReadUint(size_t index) const {
        const uint8_t* ptr = base + index * stride;
        if (componentType == 5123) {
            uint16_t v = 0;
            std::memcpy(&v, ptr, sizeof(uint16_t));
            return v;
        }
        if (componentType == 5125) {
            uint32_t v = 0;
            std::memcpy(&v, ptr, sizeof(uint32_t));
            return v;
        }
        return *ptr;
    }
};

size_t ComponentByteSize(int type) {
    switch (type) {
        case 5120:
        case 5121: return 1;
        case 5122:
        case 5123: return 2;
        case 5125:
        case 5126: return 4;
        default: return 0;
    }
}

size_t TypeComponents(const std::string& type) {
    if (type == "SCALAR") return 1;
    if (type == "VEC2") return 2;
    if (type == "VEC3") return 3;
    if (type == "VEC4") return 4;
    return 0;
}

AccessorView OpenAccessor(const Json& doc, const std::vector<std::vector<uint8_t>>& buffers,
                          int accessorIndex) {
    AccessorView view;
    if (!doc.contains("accessors") || accessorIndex < 0 ||
        static_cast<size_t>(accessorIndex) >= doc["accessors"].size())
        return view;
    const auto& acc = doc["accessors"][static_cast<size_t>(accessorIndex)];
    const int bvIndex = acc.value("bufferView", -1);
    if (bvIndex < 0 || !doc.contains("bufferViews") ||
        static_cast<size_t>(bvIndex) >= doc["bufferViews"].size())
        return view;
    const auto& bv = doc["bufferViews"][static_cast<size_t>(bvIndex)];
    const int bufIdx = bv.value("buffer", -1);
    if (bufIdx < 0 || static_cast<size_t>(bufIdx) >= buffers.size()) return view;

    const auto& buf = buffers[static_cast<size_t>(bufIdx)];
    const size_t compSize = ComponentByteSize(acc.value("componentType", 0));
    const size_t numComp = TypeComponents(acc.value("type", std::string{}));
    const size_t count = acc.value("count", size_t{0});
    if (compSize == 0 || numComp == 0 || count == 0) return view;

    const size_t elemSize = compSize * numComp;
    const size_t stride = bv.value("byteStride", size_t{0}) ? bv.value("byteStride", size_t{0}) : elemSize;
    const size_t offset = bv.value("byteOffset", size_t{0}) + acc.value("byteOffset", size_t{0});
    if (stride < elemSize || offset >= buf.size()) return view;
    const size_t required = (count - 1) * stride + elemSize;
    if (required > buf.size() - offset) return view;

    view.base = buf.data() + offset;
    view.count = count;
    view.stride = stride;
    view.componentType = acc.value("componentType", 0);
    view.components = numComp;
    view.valid = true;
    return view;
}

}  // namespace

Mat4 Mat4::Translation(float x, float y, float z) {
    Mat4 out;
    out.m[12] = x;
    out.m[13] = y;
    out.m[14] = z;
    return out;
}

Mat4 Mat4::RotationY(float radians) {
    const float c = std::cos(radians);
    const float s = std::sin(radians);
    Mat4 out;
    out.m[0] = c;
    out.m[2] = -s;
    out.m[8] = s;
    out.m[10] = c;
    return out;
}

Mat4 Mat4::RotationX(float radians) {
    const float c = std::cos(radians);
    const float s = std::sin(radians);
    Mat4 out;
    out.m[5] = c;
    out.m[6] = s;
    out.m[9] = -s;
    out.m[10] = c;
    return out;
}

Mat4 Mat4::Perspective(float fovYRadians, float aspect, float nearZ, float farZ) {
    const float f = 1.0f / std::tan(fovYRadians * 0.5f);
    Mat4 out{};
    out.m.fill(0.0f);
    out.m[0] = f / std::max(0.01f, aspect);
    out.m[5] = f;
    out.m[10] = farZ / (farZ - nearZ);
    out.m[11] = 1.0f;
    out.m[14] = (-nearZ * farZ) / (farZ - nearZ);
    return out;
}

Mat4 Mat4::LookAt(const Vec3& eye, const Vec3& target, const Vec3& up) {
    const Vec3 zAxis = Normalize(Sub(target, eye));  // Left-handed D3D view (+Z forward)
    const Vec3 xAxis = Normalize(Cross(up, zAxis));
    const Vec3 yAxis = Cross(zAxis, xAxis);
    Mat4 out;
    out.m = {
        xAxis.x,           yAxis.x,           zAxis.x,           0.0f,
        xAxis.y,           yAxis.y,           zAxis.y,           0.0f,
        xAxis.z,           yAxis.z,           zAxis.z,           0.0f,
        -Dot(xAxis, eye),  -Dot(yAxis, eye),  -Dot(zAxis, eye),  1.0f,
    };
    return out;
}

Mat4 Mat4::Multiply(const Mat4& a, const Mat4& b) {
    Mat4 out{};
    for (int row = 0; row < 4; ++row) {
        for (int col = 0; col < 4; ++col) {
            float sum = 0.0f;
            for (int k = 0; k < 4; ++k) {
                sum += a.m[static_cast<size_t>(row * 4 + k)] *
                       b.m[static_cast<size_t>(k * 4 + col)];
            }
            out.m[static_cast<size_t>(row * 4 + col)] = sum;
        }
    }
    return out;
}

Mat4 Mat4::Transpose(const Mat4& a) {
    Mat4 out{};
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) {
            out.m[static_cast<size_t>(c * 4 + r)] = a.m[static_cast<size_t>(r * 4 + c)];
        }
    }
    return out;
}

bool LoadGltfModel(const std::filesystem::path& path, GltfModel& outModel, std::string& error) {
    outModel = {};
    error.clear();

    Json doc;
    try {
        std::ifstream in(path, std::ios::binary);
        if (!in) {
            error = "Could not open glTF file.";
            return false;
        }
        in >> doc;
    } catch (const std::exception& exc) {
        error = std::string("Invalid glTF JSON: ") + exc.what();
        return false;
    }

    if (!doc.contains("buffers") || !doc["buffers"].is_array() ||
        !doc.contains("meshes") || !doc["meshes"].is_array()) {
        error = "glTF is missing buffers or meshes.";
        return false;
    }

    const auto baseDir = path.parent_path();
    std::vector<std::vector<uint8_t>> buffers;
    for (const auto& buf : doc["buffers"]) {
        const std::string uri = buf.value("uri", std::string{});
        std::vector<uint8_t> bytes;
        if (uri.empty() || !ReadBytes(baseDir / std::filesystem::u8path(uri), bytes)) {
            error = "Could not read glTF binary buffer: " + uri;
            return false;
        }
        buffers.push_back(std::move(bytes));
    }

    // Walk scene node hierarchy to record skeleton/wheel bone world positions
    // and mesh transforms.
    std::vector<Mat4> meshTransforms(doc["meshes"].size(), Mat4::Identity());
    if (doc.contains("nodes") && doc["nodes"].is_array()) {
        const auto& nodes = doc["nodes"];
        std::vector<int> roots;
        if (doc.contains("scenes") && doc["scenes"].is_array() && !doc["scenes"].empty() &&
            doc["scenes"][0].contains("nodes")) {
            for (const auto& idx : doc["scenes"][0]["nodes"]) roots.push_back(idx.get<int>());
        } else if (!nodes.empty()) {
            roots.push_back(0);
        }

        auto walk = [&](auto& self, int nodeIdx, const Mat4& parentWorld) -> void {
            if (nodeIdx < 0 || static_cast<size_t>(nodeIdx) >= nodes.size()) return;
            const auto& node = nodes[static_cast<size_t>(nodeIdx)];
            const Mat4 world = Mat4::Multiply(NodeLocalMatrix(node), parentWorld);
            outModel.nodes.push_back({
                node.value("name", std::string{}),
                {world.m[12], world.m[13], world.m[14]},
            });
            if (node.contains("mesh") && node["mesh"].is_number_integer()) {
                const int meshIdx = node["mesh"].get<int>();
                if (meshIdx >= 0 && static_cast<size_t>(meshIdx) < meshTransforms.size()) {
                    meshTransforms[static_cast<size_t>(meshIdx)] = world;
                }
            }
            if (node.contains("children") && node["children"].is_array()) {
                for (const auto& child : node["children"]) {
                    self(self, child.get<int>(), world);
                }
            }
        };
        for (int r : roots) walk(walk, r, Mat4::Identity());
    }

    Vec3 minB{std::numeric_limits<float>::max(), std::numeric_limits<float>::max(),
              std::numeric_limits<float>::max()};
    Vec3 maxB{std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest(),
              std::numeric_limits<float>::lowest()};

    for (size_t meshIdx = 0; meshIdx < doc["meshes"].size(); ++meshIdx) {
        const auto& mesh = doc["meshes"][meshIdx];
        const Mat4& world = meshTransforms[meshIdx];
        if (!mesh.contains("primitives") || !mesh["primitives"].is_array()) continue;

        for (const auto& prim : mesh["primitives"]) {
            if (!prim.contains("attributes") || !prim["attributes"].contains("POSITION")) continue;
            const auto& attrs = prim["attributes"];
            const AccessorView posView = OpenAccessor(doc, buffers, attrs["POSITION"].get<int>());
            if (!posView.valid || posView.componentType != 5126 || posView.components < 3) {
                error = "Unsupported glTF POSITION accessor.";
                return false;
            }

            AccessorView normView;
            if (attrs.contains("NORMAL")) {
                normView = OpenAccessor(doc, buffers, attrs["NORMAL"].get<int>());
            }
            AccessorView uvView;
            if (attrs.contains("TEXCOORD_0")) {
                uvView = OpenAccessor(doc, buffers, attrs["TEXCOORD_0"].get<int>());
            }

            GltfPrimitive outPrim;
            outPrim.materialIndex = prim.value("material", 0);
            outPrim.vertices.resize(posView.count);

            for (size_t i = 0; i < posView.count; ++i) {
                const Vec3 p = TransformPoint(world, {
                    posView.ReadFloat(i, 0),
                    posView.ReadFloat(i, 1),
                    posView.ReadFloat(i, 2),
                });
                Vec3 n{0.0f, 1.0f, 0.0f};
                if (normView.valid && normView.componentType == 5126 && normView.components >= 3 &&
                    i < normView.count) {
                    n = TransformDir(world, {
                        normView.ReadFloat(i, 0),
                        normView.ReadFloat(i, 1),
                        normView.ReadFloat(i, 2),
                    });
                }
                float u = 0.0f;
                float v = 0.0f;
                if (uvView.valid && uvView.componentType == 5126 && uvView.components >= 2 &&
                    i < uvView.count) {
                    u = uvView.ReadFloat(i, 0);
                    v = uvView.ReadFloat(i, 1);
                }
                outPrim.vertices[i] = {p.x, p.y, p.z, n.x, n.y, n.z, u, v};
                minB.x = std::min(minB.x, p.x);
                minB.y = std::min(minB.y, p.y);
                minB.z = std::min(minB.z, p.z);
                maxB.x = std::max(maxB.x, p.x);
                maxB.y = std::max(maxB.y, p.y);
                maxB.z = std::max(maxB.z, p.z);
            }

            if (prim.contains("indices") && prim["indices"].is_number_integer()) {
                const AccessorView idxView = OpenAccessor(doc, buffers, prim["indices"].get<int>());
                if (!idxView.valid || idxView.components != 1) {
                    error = "Unsupported glTF indices accessor.";
                    return false;
                }
                outPrim.indices.resize(idxView.count);
                for (size_t i = 0; i < idxView.count; ++i) {
                    const uint32_t idx = idxView.ReadUint(i);
                    outPrim.indices[i] = idx < outPrim.vertices.size() ? idx : 0;
                }
            } else {
                outPrim.indices.resize(outPrim.vertices.size());
                for (size_t i = 0; i < outPrim.indices.size(); ++i) {
                    outPrim.indices[i] = static_cast<uint32_t>(i);
                }
            }

            if (!normView.valid) {
                for (size_t i = 0; i + 2 < outPrim.indices.size(); i += 3) {
                    auto& a = outPrim.vertices[outPrim.indices[i]];
                    auto& b = outPrim.vertices[outPrim.indices[i + 1]];
                    auto& c = outPrim.vertices[outPrim.indices[i + 2]];
                    const Vec3 n = Normalize(Cross(
                        Sub({b.px, b.py, b.pz}, {a.px, a.py, a.pz}),
                        Sub({c.px, c.py, c.pz}, {a.px, a.py, a.pz})));
                    a.nx = b.nx = c.nx = n.x;
                    a.ny = b.ny = c.ny = n.y;
                    a.nz = b.nz = c.nz = n.z;
                }
            }

            outModel.primitives.push_back(std::move(outPrim));
        }
    }

    if (outModel.primitives.empty()) {
        error = "glTF contains no renderable primitives.";
        return false;
    }
    outModel.minBounds = minB;
    outModel.maxBounds = maxB;
    outModel.valid = true;
    return true;
}

bool RaycastPrimitives(const GltfModel& model, const std::vector<int>& primitiveIndices,
                       const Vec3& origin, const Vec3& direction, RayHit& outHit) {
    outHit = {};
    float bestT = std::numeric_limits<float>::max();
    const Vec3 dir = Normalize(direction);

    for (int primIdx : primitiveIndices) {
        if (primIdx < 0 || static_cast<size_t>(primIdx) >= model.primitives.size()) continue;
        const auto& prim = model.primitives[static_cast<size_t>(primIdx)];
        for (size_t i = 0; i + 2 < prim.indices.size(); i += 3) {
            const auto& v0 = prim.vertices[prim.indices[i]];
            const auto& v1 = prim.vertices[prim.indices[i + 1]];
            const auto& v2 = prim.vertices[prim.indices[i + 2]];

            const Vec3 p0{v0.px, v0.py, v0.pz};
            const Vec3 p1{v1.px, v1.py, v1.pz};
            const Vec3 p2{v2.px, v2.py, v2.pz};
            const Vec3 e1 = Sub(p1, p0);
            const Vec3 e2 = Sub(p2, p0);
            const Vec3 pvec = Cross(dir, e2);
            const float det = Dot(e1, pvec);
            if (std::fabs(det) < 1e-7f) continue;

            const float invDet = 1.0f / det;
            const Vec3 tvec = Sub(origin, p0);
            const float b1 = Dot(tvec, pvec) * invDet;
            if (b1 < 0.0f || b1 > 1.0f) continue;

            const Vec3 qvec = Cross(tvec, e1);
            const float b2 = Dot(dir, qvec) * invDet;
            if (b2 < 0.0f || b1 + b2 > 1.0f) continue;

            const float t = Dot(e2, qvec) * invDet;
            if (t <= 1e-4f || t >= bestT) continue;

            bestT = t;
            const float b0 = 1.0f - b1 - b2;
            outHit.hit = true;
            outHit.distance = t;
            outHit.primitiveIndex = primIdx;
            outHit.point = Add(origin, Scale(dir, t));
            outHit.u = b0 * v0.u + b1 * v1.u + b2 * v2.u;
            outHit.v = b0 * v0.v + b1 * v1.v + b2 * v2.v;
            outHit.normal = Normalize({
                b0 * v0.nx + b1 * v1.nx + b2 * v2.nx,
                b0 * v0.ny + b1 * v1.ny + b2 * v2.ny,
                b0 * v0.nz + b1 * v1.nz + b2 * v2.nz,
            });
        }
    }
    return outHit.hit;
}

}  // namespace rs::backend

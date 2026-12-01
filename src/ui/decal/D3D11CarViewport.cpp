#include "ui/decal/D3D11CarViewport.h"

#include <d3dcompiler.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace rs::ui {
namespace {

constexpr float kPi = 3.1415926535f;
constexpr float kFovY = 42.0f * kPi / 180.0f;

template <typename T>
void SafeRelease(T*& ptr) {
    if (ptr != nullptr) {
        ptr->Release();
        ptr = nullptr;
    }
}

struct alignas(16) DrawConstants {
    float worldViewProj[16];
    float world[16];
    float eyePos[4];
    float baseTint[4];
    float accentTint[4];
    float params[4];  // x=roughness, y=metalness, z=hasTexture, w=isGlass
};

struct LineVertex {
    float x, y, z;
    float r, g, b, a;
};

const char* kCarShaderSource = R"(
cbuffer DrawConstants : register(b0) {
    row_major float4x4 uWorldViewProj;
    row_major float4x4 uWorld;
    float4 uEyePos;
    float4 uBaseTint;
    float4 uAccentTint;
    float4 uParams;
};

Texture2D uTex : register(t0);
SamplerState uSamp : register(s0);

struct VSIn {
    float3 pos : POSITION;
    float3 normal : NORMAL;
    float2 uv : TEXCOORD0;
};

struct VSOut {
    float4 clipPos : SV_POSITION;
    float3 worldPos : TEXCOORD0;
    float3 worldNormal : TEXCOORD1;
    float2 uv : TEXCOORD2;
};

VSOut VSMain(VSIn input) {
    VSOut o;
    float4 wp = mul(float4(input.pos, 1.0), uWorld);
    o.worldPos = wp.xyz;
    o.worldNormal = normalize(mul(float4(input.normal, 0.0), uWorld).xyz);
    o.uv = input.uv;
    o.clipPos = mul(float4(input.pos, 1.0), uWorldViewProj);
    return o;
}

float4 PSMain(VSOut input) : SV_TARGET {
    float3 N = normalize(input.worldNormal);
    float3 V = normalize(uEyePos.xyz - input.worldPos);
    // Double-sided normals so thin panels shade consistently from inside/outside.
    if (dot(N, V) < 0.0) N = -N;

    float4 texel = uParams.z > 0.5 ? uTex.Sample(uSamp, input.uv) : float4(1.0, 1.0, 1.0, 1.0);
    float3 albedo = texel.rgb * uBaseTint.rgb;
    float rough = clamp(uParams.x, 0.04, 0.98);
    float metal = clamp(uParams.y, 0.0, 1.0);

    float3 keyDir = normalize(float3(2.4, 3.6, 2.2));
    float3 rimDir = normalize(float3(-2.5, 1.8, -2.0));
    float3 fillDir = normalize(float3(0.5, 0.9, -2.6));

    float diffKey = max(dot(N, keyDir), 0.0);
    float diffRim = max(dot(N, rimDir), 0.0);
    float diffFill = max(dot(N, fillDir), 0.0);

    float hemi = N.y * 0.5 + 0.5;
    float3 ambient = lerp(float3(0.11, 0.13, 0.17), float3(0.32, 0.36, 0.44), hemi);

    float specPow = lerp(180.0, 10.0, rough * rough);
    float3 Hkey = normalize(keyDir + V);
    float3 Hrim = normalize(rimDir + V);
    float specKey = pow(max(dot(N, Hkey), 0.0), specPow) * (1.0 - rough * 0.72);
    float specRim = pow(max(dot(N, Hrim), 0.0), specPow * 0.6) * (1.0 - rough * 0.75);

    float fresnel = pow(1.0 - max(dot(N, V), 0.0), 4.0);
    float3 R = reflect(-V, N);
    float studioBand = smoothstep(0.12, 0.65, R.y) * (1.0 - rough * 0.82);

    float3 diffuseCol = albedo * (1.0 - metal * 0.45);
    float3 specCol = lerp(float3(0.05, 0.05, 0.06), albedo, metal);

    float3 lit = diffuseCol * (ambient + diffKey * 0.92 + diffFill * 0.28 + diffRim * 0.34 * lerp(float3(0.65, 0.78, 1.0), uAccentTint.rgb, 0.35));
    lit += specCol * (specKey * 1.15 + specRim * 0.55 + studioBand * 0.45);
    lit += fresnel * lerp(float3(0.18, 0.24, 0.34), uAccentTint.rgb, 0.45) * (0.25 + (1.0 - rough) * 0.45);

    if (uParams.w > 0.5) {
        lit = lerp(float3(0.03, 0.04, 0.07), float3(0.28, 0.36, 0.52), fresnel * 0.8 + studioBand * 0.5);
    }

    return float4(saturate(lit), 1.0);
}
)";

const char* kLineShaderSource = R"(
cbuffer DrawConstants : register(b0) {
    row_major float4x4 uWorldViewProj;
    row_major float4x4 uWorld;
    float4 uEyePos;
    float4 uBaseTint;
    float4 uAccentTint;
    float4 uParams;
};

struct VSIn {
    float3 pos : POSITION;
    float4 col : COLOR;
};

struct VSOut {
    float4 clipPos : SV_POSITION;
    float4 col : COLOR;
};

VSOut VSMain(VSIn input) {
    VSOut o;
    o.clipPos = mul(float4(input.pos, 1.0), uWorldViewProj);
    o.col = input.col;
    return o;
}

float4 PSMain(VSOut input) : SV_TARGET {
    return input.col;
}
)";

void ColorToRgbaFloat(ImU32 col, float out[4]) {
    out[0] = static_cast<float>((col >> IM_COL32_R_SHIFT) & 0xFF) / 255.0f;
    out[1] = static_cast<float>((col >> IM_COL32_G_SHIFT) & 0xFF) / 255.0f;
    out[2] = static_cast<float>((col >> IM_COL32_B_SHIFT) & 0xFF) / 255.0f;
    out[3] = static_cast<float>((col >> IM_COL32_A_SHIFT) & 0xFF) / 255.0f;
}

ID3D11ShaderResourceView* CreateSrvFromImage(ID3D11Device* device, const backend::RgbaImage* img) {
    if (!device || !img || !img->valid()) return nullptr;
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = static_cast<UINT>(img->width);
    desc.Height = static_cast<UINT>(img->height);
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_IMMUTABLE;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA init{};
    init.pSysMem = img->pixels.data();
    init.SysMemPitch = static_cast<UINT>(img->width * 4);

    ID3D11Texture2D* tex = nullptr;
    if (FAILED(device->CreateTexture2D(&desc, &init, &tex)) || !tex) return nullptr;

    D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
    srvDesc.Format = desc.Format;
    srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Texture2D.MipLevels = 1;
    ID3D11ShaderResourceView* srv = nullptr;
    device->CreateShaderResourceView(tex, &srvDesc, &srv);
    tex->Release();
    return srv;
}

bool CompileShader(const char* src, const char* entry, const char* target, ID3DBlob** outBlob) {
    ID3DBlob* err = nullptr;
    const HRESULT hr = D3DCompile(src, std::strlen(src), nullptr, nullptr, nullptr,
                                  entry, target, D3DCOMPILE_ENABLE_STRICTNESS, 0,
                                  outBlob, &err);
    if (err) err->Release();
    return SUCCEEDED(hr) && *outBlob != nullptr;
}

}  // namespace

D3D11CarViewport::~D3D11CarViewport() {
    Shutdown();
}

void D3D11CarViewport::Shutdown() {
    ReleaseCarGpu();
    ReleaseRenderTarget();
    ReleasePipeline();
    SafeRelease(paintSrv_);
    SafeRelease(paintTex_);
    paintW_ = paintH_ = 0;
    device_ = nullptr;
}

void D3D11CarViewport::ReleaseCarGpu() {
    for (auto& part : bodyParts_) {
        SafeRelease(part.vb);
        SafeRelease(part.ib);
    }
    bodyParts_.clear();
    for (auto& part : wheelParts_) {
        SafeRelease(part.vb);
        SafeRelease(part.ib);
    }
    wheelParts_.clear();
    wheelTransforms_.clear();
    SafeRelease(chassisSrv_);
    SafeRelease(wheelSrv_);
    paintPrimIndices_.clear();
    carModel_ = {};
}

void D3D11CarViewport::ReleaseRenderTarget() {
    SafeRelease(dsv_);
    SafeRelease(dsvTex_);
    SafeRelease(rtvSrv_);
    SafeRelease(rtv_);
    SafeRelease(rtvTex_);
    vpWidth_ = vpHeight_ = 0;
}

void D3D11CarViewport::ReleasePipeline() {
    SafeRelease(gridVb_);
    gridVertexCount_ = 0;
    cachedGridColor_ = 0;
    cachedAccentColor_ = 0;
    SafeRelease(blend_);
    SafeRelease(depth_);
    SafeRelease(raster_);
    SafeRelease(sampler_);
    SafeRelease(cbPerDraw_);
    SafeRelease(lineLayout_);
    SafeRelease(linePs_);
    SafeRelease(lineVs_);
    SafeRelease(carLayout_);
    SafeRelease(carPs_);
    SafeRelease(carVs_);
}

bool D3D11CarViewport::EnsurePipeline(ID3D11Device* device) {
    if (!device) return false;
    if (device_ != device) {
        Shutdown();
        device_ = device;
    }
    if (carVs_ != nullptr) return true;

    ID3DBlob* vsBlob = nullptr;
    ID3DBlob* psBlob = nullptr;
    if (!CompileShader(kCarShaderSource, "VSMain", "vs_4_0", &vsBlob) ||
        !CompileShader(kCarShaderSource, "PSMain", "ps_4_0", &psBlob)) {
        SafeRelease(vsBlob);
        SafeRelease(psBlob);
        return false;
    }
    device->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, &carVs_);
    device->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr, &carPs_);
    const D3D11_INPUT_ELEMENT_DESC carInput[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"NORMAL",   0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,    0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0},
    };
    device->CreateInputLayout(carInput, 3, vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), &carLayout_);
    SafeRelease(vsBlob);
    SafeRelease(psBlob);

    if (!CompileShader(kLineShaderSource, "VSMain", "vs_4_0", &vsBlob) ||
        !CompileShader(kLineShaderSource, "PSMain", "ps_4_0", &psBlob)) {
        SafeRelease(vsBlob);
        SafeRelease(psBlob);
        return false;
    }
    device->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, &lineVs_);
    device->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr, &linePs_);
    const D3D11_INPUT_ELEMENT_DESC lineInput[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 0,  D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"COLOR",    0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
    };
    device->CreateInputLayout(lineInput, 2, vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), &lineLayout_);
    SafeRelease(vsBlob);
    SafeRelease(psBlob);

    D3D11_BUFFER_DESC cbDesc{};
    cbDesc.ByteWidth = sizeof(DrawConstants);
    cbDesc.Usage = D3D11_USAGE_DYNAMIC;
    cbDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    device->CreateBuffer(&cbDesc, nullptr, &cbPerDraw_);

    D3D11_SAMPLER_DESC sampDesc{};
    sampDesc.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sampDesc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampDesc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampDesc.MaxLOD = D3D11_FLOAT32_MAX;
    device->CreateSamplerState(&sampDesc, &sampler_);

    D3D11_RASTERIZER_DESC rastDesc{};
    rastDesc.FillMode = D3D11_FILL_SOLID;
    rastDesc.CullMode = D3D11_CULL_NONE;
    rastDesc.DepthClipEnable = TRUE;
    device->CreateRasterizerState(&rastDesc, &raster_);

    D3D11_DEPTH_STENCIL_DESC dsDesc{};
    dsDesc.DepthEnable = TRUE;
    dsDesc.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
    dsDesc.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
    device->CreateDepthStencilState(&dsDesc, &depth_);

    D3D11_BLEND_DESC blendDesc{};
    blendDesc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    device->CreateBlendState(&blendDesc, &blend_);

    return carVs_ && carPs_ && carLayout_ && lineVs_ && linePs_ && lineLayout_ && cbPerDraw_;
}

bool D3D11CarViewport::EnsureRenderTarget(ID3D11Device* device, int width, int height) {
    width = std::clamp(width, 64, 4096);
    height = std::clamp(height, 64, 4096);
    if (rtv_ && vpWidth_ == width && vpHeight_ == height) return true;

    ReleaseRenderTarget();

    D3D11_TEXTURE2D_DESC colorDesc{};
    colorDesc.Width = static_cast<UINT>(width);
    colorDesc.Height = static_cast<UINT>(height);
    colorDesc.MipLevels = 1;
    colorDesc.ArraySize = 1;
    colorDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    colorDesc.SampleDesc.Count = 1;
    colorDesc.Usage = D3D11_USAGE_DEFAULT;
    colorDesc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;

    if (FAILED(device->CreateTexture2D(&colorDesc, nullptr, &rtvTex_)) || !rtvTex_) return false;
    if (FAILED(device->CreateRenderTargetView(rtvTex_, nullptr, &rtv_)) || !rtv_) return false;
    if (FAILED(device->CreateShaderResourceView(rtvTex_, nullptr, &rtvSrv_)) || !rtvSrv_) return false;

    D3D11_TEXTURE2D_DESC depthDesc{};
    depthDesc.Width = static_cast<UINT>(width);
    depthDesc.Height = static_cast<UINT>(height);
    depthDesc.MipLevels = 1;
    depthDesc.ArraySize = 1;
    depthDesc.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
    depthDesc.SampleDesc.Count = 1;
    depthDesc.Usage = D3D11_USAGE_DEFAULT;
    depthDesc.BindFlags = D3D11_BIND_DEPTH_STENCIL;

    if (FAILED(device->CreateTexture2D(&depthDesc, nullptr, &dsvTex_)) || !dsvTex_) return false;
    if (FAILED(device->CreateDepthStencilView(dsvTex_, nullptr, &dsv_)) || !dsv_) return false;

    vpWidth_ = width;
    vpHeight_ = height;
    return true;
}

bool D3D11CarViewport::LoadCar(ID3D11Device* device, ID3D11DeviceContext*,
                               const backend::GltfModel& body,
                               const backend::GltfModel* wheel,
                               const std::vector<int>& materialRoles,
                               const backend::RgbaImage* chassisTex,
                               const backend::RgbaImage* wheelTex) {
    if (!EnsurePipeline(device) || !body.valid) return false;
    ReleaseCarGpu();

    carModel_ = body;
    chassisSrv_ = CreateSrvFromImage(device, chassisTex);
    wheelSrv_ = CreateSrvFromImage(device, wheelTex);

    auto uploadPrimitives = [&](const backend::GltfModel& model, std::vector<GpuMeshPart>& dest,
                                bool isWheel) {
        for (size_t i = 0; i < model.primitives.size(); ++i) {
            const auto& prim = model.primitives[i];
            if (prim.vertices.empty() || prim.indices.empty()) continue;

            GpuMeshPart part;
            if (isWheel) {
                part.role = 2;
            } else {
                const size_t slot = static_cast<size_t>(std::max(0, prim.materialIndex));
                part.role = slot < materialRoles.size() ? materialRoles[slot] : (slot == 1 ? 1 : 0);
                if (part.role == 1) paintPrimIndices_.push_back(static_cast<int>(i));
            }

            D3D11_BUFFER_DESC vbDesc{};
            vbDesc.ByteWidth = static_cast<UINT>(prim.vertices.size() * sizeof(backend::GltfVertex));
            vbDesc.Usage = D3D11_USAGE_IMMUTABLE;
            vbDesc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
            D3D11_SUBRESOURCE_DATA vbInit{};
            vbInit.pSysMem = prim.vertices.data();
            if (FAILED(device->CreateBuffer(&vbDesc, &vbInit, &part.vb))) continue;

            D3D11_BUFFER_DESC ibDesc{};
            ibDesc.ByteWidth = static_cast<UINT>(prim.indices.size() * sizeof(uint32_t));
            ibDesc.Usage = D3D11_USAGE_IMMUTABLE;
            ibDesc.BindFlags = D3D11_BIND_INDEX_BUFFER;
            D3D11_SUBRESOURCE_DATA ibInit{};
            ibInit.pSysMem = prim.indices.data();
            if (FAILED(device->CreateBuffer(&ibDesc, &ibInit, &part.ib))) {
                SafeRelease(part.vb);
                continue;
            }
            part.indexCount = static_cast<UINT>(prim.indices.size());
            dest.push_back(part);
        }
    };

    uploadPrimitives(carModel_, bodyParts_, false);
    if (paintPrimIndices_.empty() && !carModel_.primitives.empty()) {
        for (size_t i = 0; i < bodyParts_.size(); ++i) {
            bodyParts_[i].role = 1;
            paintPrimIndices_.push_back(static_cast<int>(i));
        }
    }

    float minPaintZ = 1e9f, maxPaintZ = -1e9f;
    for (int idx : paintPrimIndices_) {
        for (const auto& v : carModel_.primitives[static_cast<size_t>(idx)].vertices) {
            minPaintZ = std::min(minPaintZ, v.pz);
            maxPaintZ = std::max(maxPaintZ, v.pz);
        }
    }
    symZ_ = minPaintZ <= maxPaintZ ? (minPaintZ + maxPaintZ) * 0.5f : 0.0f;

    float minY = carModel_.minBounds.y;
    float maxY = carModel_.maxBounds.y;

    if (wheel && wheel->valid) {
        uploadPrimitives(*wheel, wheelParts_, true);
        const char* targets[] = {"FL_WheelTranslation_jnt", "FR_WheelTranslation_jnt",
                                 "BL_WheelTranslation_jnt", "BR_WheelTranslation_jnt"};
        const char* fallbacks[] = {"FL_axleShaft_jnt", "FR_axleShaft_jnt",
                                   "BL_axleShaft_jnt", "BR_axleShaft_jnt"};
        for (int w = 0; w < 4; ++w) {
            const backend::GltfNodeTransform* found = nullptr;
            for (const auto& node : carModel_.nodes) {
                if (_stricmp(node.name.c_str(), targets[w]) == 0) {
                    found = &node;
                    break;
                }
            }
            if (!found) {
                for (const auto& node : carModel_.nodes) {
                    if (_stricmp(node.name.c_str(), fallbacks[w]) == 0) {
                        found = &node;
                        break;
                    }
                }
            }
            if (found) {
                backend::Mat4 m = backend::Mat4::Translation(found->position.x,
                                                             found->position.y,
                                                             found->position.z);
                if (found->position.z < symZ_) {
                    m = backend::Mat4::Multiply(backend::Mat4::RotationY(kPi), m);
                }
                wheelTransforms_.push_back(m);
                minY = std::min(minY, found->position.y + wheel->minBounds.y);
                maxY = std::max(maxY, found->position.y + wheel->maxBounds.y);
            }
        }
    }

    floorY_ = minY;
    orbitTarget_ = {
        (carModel_.minBounds.x + carModel_.maxBounds.x) * 0.5f,
        (minY + maxY) * 0.5f,
        symZ_,
    };
    return !bodyParts_.empty();
}

void D3D11CarViewport::UpdatePaintTexture(ID3D11Device* device, ID3D11DeviceContext* context,
                                          const backend::RgbaImage& composite,
                                          int dirtyMinX, int dirtyMinY,
                                          int dirtyMaxX, int dirtyMaxY) {
    if (!device || !context || !composite.valid()) return;
    if (!paintTex_ || paintW_ != composite.width || paintH_ != composite.height) {
        SafeRelease(paintSrv_);
        SafeRelease(paintTex_);
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = static_cast<UINT>(composite.width);
        desc.Height = static_cast<UINT>(composite.height);
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

        D3D11_SUBRESOURCE_DATA init{};
        init.pSysMem = composite.pixels.data();
        init.SysMemPitch = static_cast<UINT>(composite.width * 4);
        if (FAILED(device->CreateTexture2D(&desc, &init, &paintTex_)) || !paintTex_) return;

        D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
        srvDesc.Format = desc.Format;
        srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        srvDesc.Texture2D.MipLevels = 1;
        device->CreateShaderResourceView(paintTex_, &srvDesc, &paintSrv_);
        paintW_ = composite.width;
        paintH_ = composite.height;
        return;
    }

    if (dirtyMaxX < dirtyMinX || dirtyMaxY < dirtyMinY) {
        context->UpdateSubresource(paintTex_, 0, nullptr, composite.pixels.data(),
                                   static_cast<UINT>(composite.width * 4), 0);
        return;
    }

    const int x0 = std::clamp(dirtyMinX, 0, composite.width - 1);
    const int y0 = std::clamp(dirtyMinY, 0, composite.height - 1);
    const int x1 = std::clamp(dirtyMaxX + 1, x0 + 1, composite.width);
    const int y1 = std::clamp(dirtyMaxY + 1, y0 + 1, composite.height);
    D3D11_BOX box{static_cast<UINT>(x0), static_cast<UINT>(y0), 0,
                  static_cast<UINT>(x1), static_cast<UINT>(y1), 1};
    const UINT stride = static_cast<UINT>(composite.width * 4);
    const uint8_t* ptr = composite.pixels.data() + static_cast<size_t>(y0) * stride +
                         static_cast<size_t>(x0) * 4;
    context->UpdateSubresource(paintTex_, 0, &box, ptr, stride, 0);
}

backend::Vec3 D3D11CarViewport::CameraEye(float yaw, float pitch, float distance) const {
    const float cp = std::cos(pitch);
    return {
        orbitTarget_.x + distance * cp * std::cos(yaw),
        orbitTarget_.y + distance * std::sin(pitch),
        orbitTarget_.z + distance * cp * std::sin(yaw),
    };
}

void D3D11CarViewport::Render(ID3D11Device* device, ID3D11DeviceContext* context,
                              int width, int height,
                              ImU32 clearColor, ImU32 gridColor, ImU32 accentColor,
                              float yaw, float pitch, float distance,
                              bool showWheels, bool showGrid,
                              float roughness, float metalness) {
    if (!EnsurePipeline(device) || !EnsureRenderTarget(device, width, height) || !context) return;

    float clear[4]{};
    ColorToRgbaFloat(clearColor, clear);
    context->OMSetRenderTargets(1, &rtv_, dsv_);
    context->ClearRenderTargetView(rtv_, clear);
    context->ClearDepthStencilView(dsv_, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);

    D3D11_VIEWPORT vp{0.0f, 0.0f, static_cast<float>(vpWidth_),
                      static_cast<float>(vpHeight_), 0.0f, 1.0f};
    context->RSSetViewports(1, &vp);
    context->RSSetState(raster_);
    context->OMSetDepthStencilState(depth_, 0);
    const float blendFactor[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    context->OMSetBlendState(blend_, blendFactor, 0xFFFFFFFF);

    const float aspect = static_cast<float>(vpWidth_) / static_cast<float>(std::max(1, vpHeight_));
    const backend::Vec3 eye = CameraEye(yaw, pitch, distance);
    const backend::Mat4 view = backend::Mat4::LookAt(eye, orbitTarget_, {0.0f, 1.0f, 0.0f});
    const backend::Mat4 proj = backend::Mat4::Perspective(kFovY, aspect, 0.03f, 40.0f);
    const backend::Mat4 viewProj = backend::Mat4::Multiply(view, proj);

    float accentRgba[4]{};
    ColorToRgbaFloat(accentColor, accentRgba);

    // Draw garage floor grid
    if (showGrid) {
        if (!gridVb_ || cachedGridColor_ != gridColor || cachedAccentColor_ != accentColor) {
            SafeRelease(gridVb_);
            float gc[4]{};
            ColorToRgbaFloat(gridColor, gc);
            std::vector<LineVertex> lines;
            const int halfCells = 10;
            const float step = 0.25f;
            const float extent = halfCells * step;
            for (int i = -halfCells; i <= halfCells; ++i) {
                const float pos = i * step;
                const bool center = (i == 0);
                const float r = center ? accentRgba[0] : gc[0];
                const float g = center ? accentRgba[1] : gc[1];
                const float b = center ? accentRgba[2] : gc[2];
                const float a = center ? 0.55f : 0.45f;
                lines.push_back({-extent, 0.0f, pos, r, g, b, a});
                lines.push_back({ extent, 0.0f, pos, r, g, b, a});
                lines.push_back({pos, 0.0f, -extent, r, g, b, a});
                lines.push_back({pos, 0.0f,  extent, r, g, b, a});
            }
            gridVertexCount_ = static_cast<UINT>(lines.size());
            D3D11_BUFFER_DESC desc{};
            desc.ByteWidth = static_cast<UINT>(lines.size() * sizeof(LineVertex));
            desc.Usage = D3D11_USAGE_IMMUTABLE;
            desc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
            D3D11_SUBRESOURCE_DATA init{};
            init.pSysMem = lines.data();
            device->CreateBuffer(&desc, &init, &gridVb_);
            cachedGridColor_ = gridColor;
            cachedAccentColor_ = accentColor;
        }
        if (gridVb_ && gridVertexCount_ > 0) {
            const backend::Mat4 gridWorld = backend::Mat4::Translation(0.0f, floorY_, symZ_);
            const backend::Mat4 gridWvp = backend::Mat4::Multiply(gridWorld, viewProj);
            D3D11_MAPPED_SUBRESOURCE mapped{};
            if (SUCCEEDED(context->Map(cbPerDraw_, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
                auto* cb = static_cast<DrawConstants*>(mapped.pData);
                std::memcpy(cb->worldViewProj, gridWvp.m.data(), sizeof(cb->worldViewProj));
                std::memcpy(cb->world, gridWorld.m.data(), sizeof(cb->world));
                context->Unmap(cbPerDraw_, 0);
            }
            const UINT stride = sizeof(LineVertex), offset = 0;
            context->IASetInputLayout(lineLayout_);
            context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_LINELIST);
            context->IASetVertexBuffers(0, 1, &gridVb_, &stride, &offset);
            context->VSSetShader(lineVs_, nullptr, 0);
            context->VSSetConstantBuffers(0, 1, &cbPerDraw_);
            context->PSSetShader(linePs_, nullptr, 0);
            context->Draw(gridVertexCount_, 0);
        }
    }

    // Draw car body and wheels
    context->IASetInputLayout(carLayout_);
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->VSSetShader(carVs_, nullptr, 0);
    context->PSSetShader(carPs_, nullptr, 0);
    context->VSSetConstantBuffers(0, 1, &cbPerDraw_);
    context->PSSetConstantBuffers(0, 1, &cbPerDraw_);
    context->PSSetSamplers(0, 1, &sampler_);

    auto drawPart = [&](const GpuMeshPart& part, const backend::Mat4& world) {
        const backend::Mat4 wvp = backend::Mat4::Multiply(world, viewProj);
        ID3D11ShaderResourceView* srv = nullptr;
        float tint[4] = {1.0f, 1.0f, 1.0f, 1.0f};
        float partRough = 0.6f;
        float partMetal = 0.25f;
        float isGlass = 0.0f;

        if (part.role == 1) {
            srv = paintSrv_;
            partRough = roughness;
            partMetal = metalness;
        } else if (part.role == 2) {
            srv = wheelSrv_;
            partRough = 0.45f;
            partMetal = 0.40f;
            if (!srv) { tint[0] = 0.14f; tint[1] = 0.16f; tint[2] = 0.20f; }
        } else if (part.role == 3) {
            tint[0] = 0.10f; tint[1] = 0.11f; tint[2] = 0.14f;
            partRough = 0.72f;
            partMetal = 0.15f;
        } else if (part.role == 4) {
            tint[0] = 0.06f; tint[1] = 0.09f; tint[2] = 0.14f;
            partRough = 0.08f;
            partMetal = 0.55f;
            isGlass = 1.0f;
        } else {
            srv = chassisSrv_;
            partRough = 0.62f;
            partMetal = 0.25f;
            if (!srv) { tint[0] = 0.14f; tint[1] = 0.16f; tint[2] = 0.20f; }
        }

        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (SUCCEEDED(context->Map(cbPerDraw_, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
            auto* cb = static_cast<DrawConstants*>(mapped.pData);
            std::memcpy(cb->worldViewProj, wvp.m.data(), sizeof(cb->worldViewProj));
            std::memcpy(cb->world, world.m.data(), sizeof(cb->world));
            cb->eyePos[0] = eye.x; cb->eyePos[1] = eye.y; cb->eyePos[2] = eye.z; cb->eyePos[3] = 1.0f;
            std::memcpy(cb->baseTint, tint, sizeof(tint));
            std::memcpy(cb->accentTint, accentRgba, sizeof(accentRgba));
            cb->params[0] = partRough;
            cb->params[1] = partMetal;
            cb->params[2] = srv ? 1.0f : 0.0f;
            cb->params[3] = isGlass;
            context->Unmap(cbPerDraw_, 0);
        }

        ID3D11ShaderResourceView* srvs[1] = {srv};
        context->PSSetShaderResources(0, 1, srvs);
        const UINT stride = sizeof(backend::GltfVertex), offset = 0;
        context->IASetVertexBuffers(0, 1, &part.vb, &stride, &offset);
        context->IASetIndexBuffer(part.ib, DXGI_FORMAT_R32_UINT, 0);
        context->DrawIndexed(part.indexCount, 0, 0);
    };

    const backend::Mat4 identity = backend::Mat4::Identity();
    for (const auto& part : bodyParts_) drawPart(part, identity);
    if (showWheels) {
        for (const auto& wWorld : wheelTransforms_) {
            for (const auto& wPart : wheelParts_) drawPart(wPart, wWorld);
        }
    }

    ID3D11ShaderResourceView* nullSrv[1] = {nullptr};
    context->PSSetShaderResources(0, 1, nullSrv);
    context->OMSetRenderTargets(0, nullptr, nullptr);
}

bool D3D11CarViewport::RaycastCar(float normX, float normY, int vpWidth, int vpHeight,
                                  float yaw, float pitch, float distance,
                                  backend::RayHit& outHit) const {
    if (!carModel_.valid || paintPrimIndices_.empty() || vpWidth <= 0 || vpHeight <= 0) {
        return false;
    }
    const backend::Vec3 eye = CameraEye(yaw, pitch, distance);
    const auto sub = [](const backend::Vec3& a, const backend::Vec3& b) {
        return backend::Vec3{a.x - b.x, a.y - b.y, a.z - b.z};
    };
    const auto cross = [](const backend::Vec3& a, const backend::Vec3& b) {
        return backend::Vec3{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
    };
    const auto norm = [](const backend::Vec3& v) {
        const float len = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
        return len > 1e-7f ? backend::Vec3{v.x / len, v.y / len, v.z / len}
                           : backend::Vec3{0.0f, 0.0f, 1.0f};
    };

    const backend::Vec3 zAxis = norm(sub(orbitTarget_, eye));
    const backend::Vec3 xAxis = norm(cross({0.0f, 1.0f, 0.0f}, zAxis));
    const backend::Vec3 yAxis = cross(zAxis, xAxis);

    const float aspect = static_cast<float>(vpWidth) / static_cast<float>(vpHeight);
    const float halfH = std::tan(kFovY * 0.5f);
    const float halfW = halfH * aspect;
    const float ndcX = normX * 2.0f - 1.0f;
    const float ndcY = 1.0f - normY * 2.0f;

    const backend::Vec3 dir = norm({
        zAxis.x + xAxis.x * (ndcX * halfW) + yAxis.x * (ndcY * halfH),
        zAxis.y + xAxis.y * (ndcX * halfW) + yAxis.y * (ndcY * halfH),
        zAxis.z + xAxis.z * (ndcX * halfW) + yAxis.z * (ndcY * halfH),
    });

    return backend::RaycastPrimitives(carModel_, paintPrimIndices_, eye, dir, outHit);
}

}  // namespace rs::ui

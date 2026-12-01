// Offscreen Direct3D 11 3D viewport for RocketSwap's Decal Studio.
#pragma once

#include <d3d11.h>
#include <imgui.h>

#include <cstdint>
#include <vector>

#include "backend/DecalStudio.h"
#include "backend/GltfMesh.h"

namespace rs::ui {

class D3D11CarViewport {
public:
    D3D11CarViewport() = default;
    ~D3D11CarViewport();
    D3D11CarViewport(const D3D11CarViewport&) = delete;
    D3D11CarViewport& operator=(const D3D11CarViewport&) = delete;

    void Shutdown();

    bool LoadCar(ID3D11Device* device, ID3D11DeviceContext* context,
                 const backend::GltfModel& body,
                 const backend::GltfModel* wheel,
                 const std::vector<int>& materialRoles,
                 const backend::RgbaImage* chassisTex,
                 const backend::RgbaImage* wheelTex);

    void UpdatePaintTexture(ID3D11Device* device, ID3D11DeviceContext* context,
                            const backend::RgbaImage& composite,
                            int dirtyMinX = 0, int dirtyMinY = 0,
                            int dirtyMaxX = -1, int dirtyMaxY = -1);

    void Render(ID3D11Device* device, ID3D11DeviceContext* context,
                int width, int height,
                ImU32 clearColor, ImU32 gridColor, ImU32 accentColor,
                float yaw, float pitch, float distance,
                bool showWheels, bool showGrid,
                float roughness, float metalness);

    bool RaycastCar(float normX, float normY, int vpWidth, int vpHeight,
                    float yaw, float pitch, float distance,
                    backend::RayHit& outHit) const;

    ImTextureID ViewportTextureId() const { return reinterpret_cast<ImTextureID>(rtvSrv_); }
    ImTextureID PaintTextureId() const { return reinterpret_cast<ImTextureID>(paintSrv_); }
    bool HasCar() const { return carModel_.valid; }
    const backend::GltfModel& CarModel() const { return carModel_; }
    const std::vector<int>& PaintPrimitiveIndices() const { return paintPrimIndices_; }

private:
    struct GpuMeshPart {
        ID3D11Buffer* vb = nullptr;
        ID3D11Buffer* ib = nullptr;
        UINT indexCount = 0;
        int role = 0;  // 0=chassis, 1=paint, 2=wheel, 3=trim, 4=glass
    };

    bool EnsurePipeline(ID3D11Device* device);
    bool EnsureRenderTarget(ID3D11Device* device, int width, int height);
    void ReleaseCarGpu();
    void ReleaseRenderTarget();
    void ReleasePipeline();
    backend::Vec3 CameraEye(float yaw, float pitch, float distance) const;

    ID3D11Device* device_ = nullptr;

    ID3D11VertexShader* carVs_ = nullptr;
    ID3D11PixelShader* carPs_ = nullptr;
    ID3D11InputLayout* carLayout_ = nullptr;
    ID3D11VertexShader* lineVs_ = nullptr;
    ID3D11PixelShader* linePs_ = nullptr;
    ID3D11InputLayout* lineLayout_ = nullptr;
    ID3D11Buffer* cbPerDraw_ = nullptr;
    ID3D11SamplerState* sampler_ = nullptr;
    ID3D11RasterizerState* raster_ = nullptr;
    ID3D11DepthStencilState* depth_ = nullptr;
    ID3D11BlendState* blend_ = nullptr;

    ID3D11Buffer* gridVb_ = nullptr;
    UINT gridVertexCount_ = 0;
    ImU32 cachedGridColor_ = 0;
    ImU32 cachedAccentColor_ = 0;

    ID3D11Texture2D* rtvTex_ = nullptr;
    ID3D11RenderTargetView* rtv_ = nullptr;
    ID3D11ShaderResourceView* rtvSrv_ = nullptr;
    ID3D11Texture2D* dsvTex_ = nullptr;
    ID3D11DepthStencilView* dsv_ = nullptr;
    int vpWidth_ = 0;
    int vpHeight_ = 0;

    ID3D11Texture2D* paintTex_ = nullptr;
    ID3D11ShaderResourceView* paintSrv_ = nullptr;
    int paintW_ = 0;
    int paintH_ = 0;

    ID3D11ShaderResourceView* chassisSrv_ = nullptr;
    ID3D11ShaderResourceView* wheelSrv_ = nullptr;

    std::vector<GpuMeshPart> bodyParts_;
    std::vector<GpuMeshPart> wheelParts_;
    std::vector<backend::Mat4> wheelTransforms_;

    backend::GltfModel carModel_;
    std::vector<int> paintPrimIndices_;
    backend::Vec3 orbitTarget_{0.05f, 0.08f, 0.0f};
    float floorY_ = -0.22f;
    float symZ_ = 0.0f;
};

}  // namespace rs::ui

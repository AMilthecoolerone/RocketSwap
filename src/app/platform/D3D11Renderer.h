// Direct3D 11 presentation surface.
//
// Deliberately small: create a flip-model swap chain, hand ImGui a device, and
// resize cleanly. All drawing goes through ImGui's draw lists.
#pragma once

#include <d3d11.h>
#include <dxgi1_2.h>
#include <windows.h>

#include <imgui.h>

namespace rs::platform {

class D3D11Renderer {
public:
    D3D11Renderer() = default;
    ~D3D11Renderer();
    D3D11Renderer(const D3D11Renderer&) = delete;
    D3D11Renderer& operator=(const D3D11Renderer&) = delete;

    bool Create(HWND hwnd);
    void Destroy();

    void Resize(int width, int height);
    void BeginFrame(const ImVec4& clearColor);
    // vsync keeps the shell at the display's refresh rate; the UI is event
    // driven, so there is nothing to gain from spinning faster.
    void Present(bool vsync = true);

    ID3D11Device* device() const { return device_; }
    ID3D11DeviceContext* context() const { return context_; }
    bool valid() const { return device_ != nullptr; }

private:
    void CreateRenderTarget();
    void ReleaseRenderTarget();

    ID3D11Device* device_ = nullptr;
    ID3D11DeviceContext* context_ = nullptr;
    IDXGISwapChain1* swapChain_ = nullptr;
    ID3D11RenderTargetView* renderTarget_ = nullptr;
    HWND hwnd_ = nullptr;
    int pendingWidth_ = 0;
    int pendingHeight_ = 0;
};

}  // namespace rs::platform

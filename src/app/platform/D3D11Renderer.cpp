#include "app/platform/D3D11Renderer.h"

#include <dxgi1_3.h>

#include <algorithm>

namespace rs::platform {
namespace {

template <typename T>
void SafeRelease(T*& resource) {
    if (resource != nullptr) {
        resource->Release();
        resource = nullptr;
    }
}

}  // namespace

D3D11Renderer::~D3D11Renderer() {
    Destroy();
}

bool D3D11Renderer::Create(HWND hwnd) {
    hwnd_ = hwnd;

    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
#if defined(RS_DEBUG)
    flags |= D3D11_CREATE_DEVICE_DEBUG;
#endif

    const D3D_FEATURE_LEVEL requested[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0,
                                           D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0};
    D3D_FEATURE_LEVEL obtained{};

    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, requested,
                                   ARRAYSIZE(requested), D3D11_SDK_VERSION, &device_, &obtained,
                                   &context_);
    if (hr == DXGI_ERROR_UNSUPPORTED) {
        // No hardware device (remote session, stripped driver): WARP still
        // renders the shell correctly, just on the CPU.
        hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags, requested,
                               ARRAYSIZE(requested), D3D11_SDK_VERSION, &device_, &obtained,
                               &context_);
    }
#if defined(RS_DEBUG)
    if (FAILED(hr)) {
        // The debug layer is unavailable unless the Graphics Tools feature is
        // installed; retry without it rather than failing to start.
        flags &= ~static_cast<UINT>(D3D11_CREATE_DEVICE_DEBUG);
        hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, requested,
                               ARRAYSIZE(requested), D3D11_SDK_VERSION, &device_, &obtained,
                               &context_);
    }
#endif
    if (FAILED(hr)) {
        return false;
    }

    IDXGIDevice* dxgiDevice = nullptr;
    IDXGIAdapter* adapter = nullptr;
    IDXGIFactory2* factory = nullptr;
    if (FAILED(device_->QueryInterface(IID_PPV_ARGS(&dxgiDevice))) ||
        FAILED(dxgiDevice->GetAdapter(&adapter)) ||
        FAILED(adapter->GetParent(IID_PPV_ARGS(&factory)))) {
        SafeRelease(factory);
        SafeRelease(adapter);
        SafeRelease(dxgiDevice);
        Destroy();
        return false;
    }

    RECT client{};
    GetClientRect(hwnd, &client);

    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width = static_cast<UINT>(std::max<LONG>(1, client.right - client.left));
    desc.Height = static_cast<UINT>(std::max<LONG>(1, client.bottom - client.top));
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 2;
    desc.Scaling = DXGI_SCALING_NONE;  // no stretch smear while live-resizing
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;

    hr = factory->CreateSwapChainForHwnd(device_, hwnd, &desc, nullptr, nullptr, &swapChain_);
    if (FAILED(hr)) {
        // Flip-discard needs Windows 10; fall back for older compositors.
        desc.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
        desc.Scaling = DXGI_SCALING_STRETCH;
        hr = factory->CreateSwapChainForHwnd(device_, hwnd, &desc, nullptr, nullptr, &swapChain_);
    }

    // The shell owns Alt+Enter; let it not toggle exclusive fullscreen.
    factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);

    SafeRelease(factory);
    SafeRelease(adapter);
    SafeRelease(dxgiDevice);

    if (FAILED(hr)) {
        Destroy();
        return false;
    }

    CreateRenderTarget();
    return true;
}

void D3D11Renderer::Destroy() {
    ReleaseRenderTarget();
    SafeRelease(swapChain_);
    if (context_ != nullptr) {
        context_->ClearState();
        context_->Flush();
    }
    SafeRelease(context_);
    SafeRelease(device_);
}

void D3D11Renderer::CreateRenderTarget() {
    if (swapChain_ == nullptr) {
        return;
    }
    ID3D11Texture2D* backBuffer = nullptr;
    if (SUCCEEDED(swapChain_->GetBuffer(0, IID_PPV_ARGS(&backBuffer))) && backBuffer != nullptr) {
        device_->CreateRenderTargetView(backBuffer, nullptr, &renderTarget_);
        backBuffer->Release();
    }
}

void D3D11Renderer::ReleaseRenderTarget() {
    SafeRelease(renderTarget_);
}

void D3D11Renderer::Resize(int width, int height) {
    if (swapChain_ == nullptr || width <= 0 || height <= 0) {
        return;
    }
    pendingWidth_ = width;
    pendingHeight_ = height;
    ReleaseRenderTarget();
    swapChain_->ResizeBuffers(0, static_cast<UINT>(width), static_cast<UINT>(height),
                              DXGI_FORMAT_UNKNOWN, 0);
    CreateRenderTarget();
}

void D3D11Renderer::BeginFrame(const ImVec4& clearColor) {
    if (renderTarget_ == nullptr) {
        CreateRenderTarget();
        if (renderTarget_ == nullptr) {
            return;
        }
    }
    const float clear[4] = {clearColor.x, clearColor.y, clearColor.z, clearColor.w};
    context_->OMSetRenderTargets(1, &renderTarget_, nullptr);
    context_->ClearRenderTargetView(renderTarget_, clear);
}

void D3D11Renderer::Present(bool vsync) {
    if (swapChain_ == nullptr) {
        return;
    }
    const HRESULT hr = swapChain_->Present(vsync ? 1 : 0, 0);
    if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) {
        // A driver reset invalidates everything; the shell restarts the device
        // on the next frame via Create().
        Destroy();
    }
}

}  // namespace rs::platform

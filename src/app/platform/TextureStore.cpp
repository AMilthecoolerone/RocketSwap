#include "app/platform/TextureStore.h"

#include <objbase.h>
#include <wincodec.h>

#include <vector>

namespace rs::platform {
namespace {

template <typename T>
void SafeRelease(T*& resource) {
    if (resource != nullptr) {
        resource->Release();
        resource = nullptr;
    }
}

std::wstring Widen(const std::string& utf8) {
    if (utf8.empty()) {
        return {};
    }
    const int length = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(),
                                           static_cast<int>(utf8.size()), nullptr, 0);
    std::wstring wide(static_cast<size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), static_cast<int>(utf8.size()), wide.data(),
                        length);
    return wide;
}

IWICImagingFactory* Factory() {
    static IWICImagingFactory* factory = nullptr;
    if (factory == nullptr) {
        CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                         IID_PPV_ARGS(&factory));
    }
    return factory;
}

}  // namespace

TextureStore::~TextureStore() {
    Shutdown();
}

bool TextureStore::Initialize(ID3D11Device* device) {
    device_ = device;
    const HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    comInitialized_ = SUCCEEDED(hr);
    return device_ != nullptr && Factory() != nullptr;
}

void TextureStore::Shutdown() {
    for (ID3D11ShaderResourceView* view : views_) {
        if (view != nullptr) {
            view->Release();
        }
    }
    views_.clear();
    cache_.clear();
    device_ = nullptr;
    if (comInitialized_) {
        CoUninitialize();
        comInitialized_ = false;
    }
}

bool TextureStore::Attempted(const std::string& path) const {
    return cache_.find(path) != cache_.end();
}

Texture TextureStore::Get(const std::string& path) {
    const auto it = cache_.find(path);
    if (it != cache_.end()) {
        return it->second;
    }
    const Texture texture = Load(path);
    cache_.emplace(path, texture);
    return texture;
}

Texture TextureStore::Load(const std::string& path) {
    Texture result;
    IWICImagingFactory* factory = Factory();
    if (factory == nullptr || device_ == nullptr) {
        return result;
    }

    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICFormatConverter* converter = nullptr;

    const std::wstring wide = Widen(path);
    HRESULT hr = factory->CreateDecoderFromFilename(wide.c_str(), nullptr, GENERIC_READ,
                                                    WICDecodeMetadataCacheOnDemand, &decoder);
    if (SUCCEEDED(hr)) {
        hr = decoder->GetFrame(0, &frame);
    }
    if (SUCCEEDED(hr)) {
        hr = factory->CreateFormatConverter(&converter);
    }
    if (SUCCEEDED(hr)) {
        // Straight RGBA to match ImGui's expected texture format.
        hr = converter->Initialize(frame, GUID_WICPixelFormat32bppRGBA,
                                   WICBitmapDitherTypeNone, nullptr, 0.0,
                                   WICBitmapPaletteTypeCustom);
    }

    UINT width = 0;
    UINT height = 0;
    if (SUCCEEDED(hr)) {
        hr = converter->GetSize(&width, &height);
    }
    if (FAILED(hr) || width == 0 || height == 0) {
        SafeRelease(converter);
        SafeRelease(frame);
        SafeRelease(decoder);
        return result;
    }

    const UINT stride = width * 4;
    std::vector<unsigned char> pixels(static_cast<size_t>(stride) * height);
    hr = converter->CopyPixels(nullptr, stride, static_cast<UINT>(pixels.size()), pixels.data());

    SafeRelease(converter);
    SafeRelease(frame);
    SafeRelease(decoder);

    if (FAILED(hr)) {
        return result;
    }

    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = width;
    desc.Height = height;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_IMMUTABLE;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA data{};
    data.pSysMem = pixels.data();
    data.SysMemPitch = stride;

    ID3D11Texture2D* texture = nullptr;
    if (FAILED(device_->CreateTexture2D(&desc, &data, &texture)) || texture == nullptr) {
        return result;
    }

    D3D11_SHADER_RESOURCE_VIEW_DESC viewDesc{};
    viewDesc.Format = desc.Format;
    viewDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    viewDesc.Texture2D.MipLevels = 1;

    ID3D11ShaderResourceView* view = nullptr;
    const HRESULT viewResult = device_->CreateShaderResourceView(texture, &viewDesc, &view);
    texture->Release();
    if (FAILED(viewResult) || view == nullptr) {
        return result;
    }

    views_.push_back(view);
    result.id = reinterpret_cast<ImTextureID>(view);
    result.size = ImVec2(static_cast<float>(width), static_cast<float>(height));
    return result;
}

}  // namespace rs::platform

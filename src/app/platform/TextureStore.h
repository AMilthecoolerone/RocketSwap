// Image loading and GPU residency.
//
// Decodes PNG/JPEG through WIC (no third-party image library) and caches the
// resulting shader resource views by path. Lookups are cheap enough to call
// from paint code every frame.
#pragma once

#include <d3d11.h>

#include <string>
#include <unordered_map>
#include <vector>

#include <imgui.h>

namespace rs::platform {

struct Texture {
    ImTextureID id = ImTextureID_Invalid;
    ImVec2 size{0.0f, 0.0f};

    bool valid() const { return id != ImTextureID_Invalid; }
};

class TextureStore {
public:
    TextureStore() = default;
    ~TextureStore();
    TextureStore(const TextureStore&) = delete;
    TextureStore& operator=(const TextureStore&) = delete;

    bool Initialize(ID3D11Device* device);
    void Shutdown();

    // Loads on first request and caches thereafter. A missing or unreadable
    // file yields an invalid Texture and is remembered so the failure is not
    // retried every frame.
    Texture Get(const std::string& path);

    // True once the file has been attempted, regardless of outcome.
    bool Attempted(const std::string& path) const;

    int loadedCount() const { return static_cast<int>(cache_.size()); }

private:
    Texture Load(const std::string& path);

    ID3D11Device* device_ = nullptr;
    bool comInitialized_ = false;
    std::unordered_map<std::string, Texture> cache_;
    std::vector<ID3D11ShaderResourceView*> views_;
};

}  // namespace rs::platform

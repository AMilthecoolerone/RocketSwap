// Standalone validation regression checks. Does not modify game files.
#define ROCKETSWAP_TEXTURE_VALIDATION_TEST
#include "ui/pages/CustomTexturesPage.cpp"
#include <cassert>
#include <iostream>

// Validation errors are asserted locally; never send reports from this test.
namespace rs::ui {
void Log(LogLevel, const std::string&, const std::string&) {}
}

int main() {
    using namespace rs::ui;
    PageContext context;
    assert(ValidateTextures(Json::array(), 1, context).find("RS-T01") != std::string::npos);
    assert(ValidateTextures(Json::object(), 1, context).find("RS-T02") != std::string::npos);
    assert(ValidateTextures(Json{{"textures", {{"Background", "x.png"}}}}, 2, context).find("RS-T02") != std::string::npos);
    assert(ValidateTextures(Json{{"diffusePath", "test.dds"}}, 1, context).find("RS-T04") != std::string::npos);
    assert(ValidateTextures(Json{{"diffusePath", "missing.png"}}, 1, context).find("RS-T05") != std::string::npos);
    assert(ValidateTextures(Json{{"diffusePath", "test.png"}, {"bodyId", -1}}, 0, context).find("RS-T03") != std::string::npos);
    const auto fields = TextureFields(Json{{"diffusePath", "a.png"}, {"decalFields", {{"Skin", "a.png"}}}});
    assert(fields.size() == 1);
    assert(ValidateTextures(Json{{"diffusePath", "test.png"}, {"bodyId", 999999}}, 0, context).find("RS-T03") != std::string::npos);
    assert(ValidateTextures(Json{{"diffusePath", "test.png"}, {"bodyId", 23}, {"skinId", 8951}, {"bodyTextureMode", true}}, 0, context).find("RS-T03") != std::string::npos);
    assert(ValidateTextures(Json{{"diffusePath", "test.png"}, {"bodyId", 23}, {"skinId", 3649},
                                 {"bodyTextureMode", true}}, 0, context).find("RS-T03") != std::string::npos);
    ID3D11Device* device = nullptr;
    const auto hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0,
        D3D11_SDK_VERSION, &device, nullptr, nullptr);
    assert(SUCCEEDED(hr));
    {
        rs::platform::TextureStore textures;
        assert(textures.Initialize(device));
        context.textures = &textures;
        assert(ValidateTextures(Json{{"diffusePath", "assets/images/logo.png"}}, 1, context).empty());
        assert(ValidateTextures(Json{{"diffusePath", "assets/images/logo.png"}, {"bodyId", 23}, {"skinId", 3649}}, 0, context).empty());
        assert(ValidateTextures(Json{{"diffusePath", "assets/images/logo.png"}, {"bodyId", 23}, {"skinId", 0},
                                     {"targetSkinId", 0}, {"bodyTextureMode", true}}, 0, context).empty());
        assert(ValidateTextures(Json{{"textures", {{"Background", "assets/images/logo.png"}, {"Fill", "assets/images/logo.png"}}}}, 2, context).empty());
    }
    device->Release();
    std::cout << "14 texture validation checks passed\n";
}

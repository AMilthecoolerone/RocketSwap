// Exercise the production font selection in a headless ImGui context.
#include "ui/theme/Typography.cpp"
#include <chrono>
#include <iostream>
#include <stdexcept>

namespace fs = std::filesystem;

void Require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

int main(int argc, char** argv) {
    Require(argc == 2, "Supply the bundled fonts directory");
    const auto bundled = fs::u8path(argv[1]);
    const auto root = fs::temp_directory_path() / ("rs-fonts-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(root);
    struct Cleanup { fs::path root; ~Cleanup() { std::error_code error; fs::remove_all(root, error); } } cleanup{root};
    const auto relocated = root / fs::u8path("Windows-\xe6\xb5\x8b\xe8\xaf\x95") / "Fonts";
    fs::create_directories(relocated);
    for (const auto* name : {"arial.ttf", "arialbd.ttf", "seguisb.ttf"})
        fs::copy_file(bundled / "Inter-Regular.ttf", relocated / name);
    const auto test = [](auto run) {
        ImGui::CreateContext();
        try { run(); } catch (...) { ImGui::DestroyContext(); throw; }
        ImGui::DestroyContext();
    };
    const auto named = [](ImFont* font, const char* name) {
        return font && std::string(font->GetDebugName()).find(name) != std::string::npos;
    };
    test([&] {
        const auto faces = rs::type::LoadFaces(bundled, relocated);
        Require(named(faces.regular, "arial.ttf"), "Relocated/Unicode system fonts were missed");
        Require(named(faces.semibold, "arialbd.ttf"), "Preferred bold face was missed");
        Require(named(faces.display, "seguisb.ttf"), "Preferred display face was missed");
    });
    test([&] {
        const auto faces = rs::type::LoadFaces(bundled, root / "missing-system-fonts");
        Require(named(faces.regular, "Inter-Regular.ttf"), "Bundled regular fallback failed");
        Require(named(faces.medium, "Inter-Medium.ttf"), "Bundled medium fallback failed");
        Require(named(faces.semibold, "Inter-SemiBold.ttf"), "Bundled bold fallback failed");
        Require(named(faces.display, "InterDisplay-SemiBold.ttf"), "Bundled display fallback failed");
    });
    fs::remove(relocated / "arialbd.ttf");
    test([&] {
        const auto faces = rs::type::LoadFaces(bundled, relocated);
        Require(named(faces.regular, "arial.ttf"), "Existing system regular face changed");
        Require(named(faces.semibold, "Inter-SemiBold.ttf"), "Individual missing-face fallback failed");
    });
    test([&] {
        const auto faces = rs::type::LoadFaces(root / "missing-assets", {});
        Require(faces.regular && faces.medium == faces.regular &&
                faces.semibold == faces.regular && faces.display == faces.regular,
                "Embedded font did not cover missing external fonts");
    });
    test([&] {
        std::string error;
        Require(rs::type::LoadFonts("missing-assets", &error), "Production font initialization failed");
        Require(rs::type::Get(rs::type::Role::Body).font != nullptr, "UI styles have no usable font");
    });
    std::cout << "PASS fonts: relocated Windows folder, Unicode paths, bundled and per-face fallbacks, embedded default, production initialization\n";
}

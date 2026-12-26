#include "backend/GraphicsSettings.h"
#include "app/FpsComparison.h"
#include <iostream>

namespace fs = std::filesystem;
void Check(bool ok) {
    if (!ok) throw std::runtime_error("Graphics contract failed");
}

int wmain(int argc, wchar_t** argv) {
    try {
        using namespace rs::graphics;
        const auto folder = fs::temp_directory_path() / (L"rs-graphics-" + std::to_wstring(GetCurrentProcessId()));
        Check(fs::create_directory(folder));
        const auto path = folder / L"settings.ini";
        const std::string fixture = "\xEF\xBB\xBF[SystemSettings]\r\nDynamicLights=True\r\n"
            "  ScreenPercentage = 100.000000 ; scale\r\nDistortion=True\r\n"
            "[SystemSettingsEditor]\r\nScreenPercentage=90.000000\r\nDistortion=True";
        std::ofstream(path, std::ios::binary) << fixture;
        Config config;
        config.Load(path);
        config.Select(Preset(2));
        bool blocked = false;
        try { config.Save(false, true); } catch (...) { blocked = true; }
        Check(blocked && !fs::exists(config.Backup()) && Read(path) == fixture);
        config.Save(false, false);
        Check(Read(config.Backup()) == fixture);
        Check(Read(path).find("  ScreenPercentage = 85.000000 ; scale\r\nDistortion=False") != std::string::npos);
        Check(Read(path).ends_with("[SystemSettingsEditor]\r\nScreenPercentage=90.000000\r\nDistortion=True"));
        Check(Read(path).find("DynamicLights=True") != std::string::npos);
        for (int i = 1; i <= 4; ++i) {
            config.Select(Preset(i));
            config.Save(false, false);
            Check(Read(config.Backup()) == fixture);
        }
        std::ofstream(path, std::ios::binary | std::ios::app) << "\r\nKeep=1";
        blocked = false;
        try { config.Save(true, false); } catch (...) { blocked = true; }
        Check(blocked);
        config.Load(path);
        config.Save(true, false);
        Check(Read(path) == fixture + "\r\nKeep=1");
        fs::remove(config.Backup());
        if (argc == 2) {
            const auto original = Read(argv[1]);
            std::ofstream(path, std::ios::binary) << original;
            config.Load(path);
            config.Select(Preset(2));
            for (size_t i = 0; i < keys.size(); ++i)
                if (config.pending[i] != config.current[i]) std::cout << keys[i] << " -> " << config.pending[i] << '\n';
            config.Save(false, false);
            config.Save(true, false);
            Check(Read(path) == original);
            fs::remove(config.Backup());
        }
        fs::remove(path);
        fs::remove(folder);
        rs::app::FpsComparison sample;
        sample.Start(1);
        for (int i = 0; i < 3500; ++i) sample.Add(10);
        Check(!sample.slot && sample.before == 100);
        sample.Start(2);
        for (int i = 0; i < 7000; ++i) sample.Add(5);
        Check(!sample.slot && sample.after == 200 && sample.before == 100);
        std::cout << "PASS: presets, backup, restore, running game guard, stale file guard and FPS comparison\n";
        return 0;
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}

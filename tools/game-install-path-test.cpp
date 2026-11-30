#include "backend/GameInstallPath.h"
#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>

int main() {
    namespace fs = std::filesystem;
    const auto fixture = fs::temp_directory_path() / ("rs-install-path-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(fixture);
    struct Cleanup { fs::path path; ~Cleanup(){std::error_code error; fs::remove_all(path,error);} } cleanup{fixture};
    const auto check = [](bool value){if(!value)throw std::runtime_error("Incorrect installation root");};
    const auto game = [](const fs::path& root){
        fs::create_directories(root / L"Binaries/Win64");
        fs::create_directories(root / L"TAGame/CookedPCConsole");
        std::ofstream(root / L"Binaries/Win64/RocketLeague.exe") << "fixture";
    };
    const auto direct = fixture / L"direct";
    const auto nested = fixture / L"epic/rocketleague";
    const auto steam = fixture / L"steam/steamapps/common/rocketleague";
    const auto unicode = fixture / fs::u8path("\xe6\xb5\x8b\xe8\xaf\x95") / L"rocketleague";
    for (const auto& root : {direct, nested, steam, unicode}) game(root);
    check(rs::backend::NormalizeGameInstallRoot({}).empty());
    check(rs::backend::NormalizeGameInstallRoot(fixture / L"missing").empty());
    check(rs::backend::NormalizeGameInstallRoot(direct) == direct);
    check(rs::backend::NormalizeGameInstallRoot(fixture / L"epic") == nested);
    check(rs::backend::NormalizeGameInstallRoot(fixture / L"steam") == steam);
    check(rs::backend::NormalizeGameInstallRoot(fs::u8path(unicode.u8string())) == unicode);
    using rs::backend::LaunchPlatform;
    using rs::backend::SelectGameInstallRoot;
    check(SelectGameInstallRoot(LaunchPlatform::Epic, unicode, nested, steam) == nested);
    check(SelectGameInstallRoot(LaunchPlatform::Steam, unicode, nested, steam) == steam);
    check(SelectGameInstallRoot(LaunchPlatform::Heroic, unicode, nested, steam) == unicode);
    check(SelectGameInstallRoot(LaunchPlatform::Epic, unicode, {}, steam) == unicode);
    check(SelectGameInstallRoot(LaunchPlatform::Steam, {}, nested, {}).empty());
    check(SelectGameInstallRoot(LaunchPlatform::Heroic, {}, {}, {}).empty());
    fs::remove(direct / L"Binaries/Win64/RocketLeague.exe");
    check(rs::backend::NormalizeGameInstallRoot(direct).empty());
    std::cout << "PASS game folders: direct, nested Epic, Steam library, Unicode, incomplete installs\n";
}

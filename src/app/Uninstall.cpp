#include "app/Uninstall.h"
#include <windows.h>
#include <shlobj.h>
#include <stdexcept>
#include <string_view>

namespace rs::app::uninstall {
namespace fs = std::filesystem;
bool Plain(const fs::path& path, bool directory) {
    const DWORD attr = GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_REPARSE_POINT)
        && bool(attr & FILE_ATTRIBUTE_DIRECTORY) == directory;
}

bool Installation(const fs::path& exe) {
    const auto root = exe.parent_path();
    if (!exe.is_absolute() || root == root.root_path() || exe != exe.lexically_normal() ||
        _wcsicmp(exe.filename().c_str(), L"RocketSwap.exe") || !Plain(exe, false)) return false;
    for (auto dir = root; dir != dir.root_path(); dir = dir.parent_path())
        if (!Plain(dir, true)) return false;
    return Plain(root / "assets", true) && Plain(root / "assets/fonts", true) &&
           Plain(root / "assets/fonts/Inter-Regular.ttf", false) &&
           Plain(root / "assets/images", true) && Plain(root / "assets/images/logo.png", false) &&
           !Plain(root / ".git", true) && !Plain(root / "CMakeLists.txt", false);
}

Plan Inspect(const fs::path& root) {
    if (!Installation(root / L"RocketSwap.exe") || !Plain(root / L"Uninstall.exe", false))
        throw std::runtime_error("Invalid installation");
    Plan plan{root, {}, {}};
    for (auto id : {FOLDERID_LocalAppData, FOLDERID_RoamingAppData}) {
        PWSTR path = nullptr;
        if (FAILED(SHGetKnownFolderPath(id, 0, nullptr, &path))) continue;
        const auto data = fs::path(path) / L"RocketSwapRS";
        CoTaskMemFree(path);
        if (Plain(data, true)) plan.data.push_back(data);
    }
    // Only the dedicated Setup folder owns adjacent Setup backups.
    if (!_wcsicmp(root.filename().c_str(), L"RocketSwapApp")) {
        std::error_code ec;
        for (const auto& entry : fs::directory_iterator(root.parent_path(), ec)) {
            const auto name = entry.path().filename().wstring();
            constexpr std::wstring_view prefix = L"RocketSwapApp-backup-";
            GUID guid{};
            if (name.starts_with(prefix) && name.size() == prefix.size() + 38 &&
                SUCCEEDED(IIDFromString(name.c_str() + prefix.size(), &guid)) &&
                Installation(entry.path() / L"RocketSwap.exe"))
                plan.backups.push_back(entry.path());
        }
    }
    return plan;
}

} // namespace rs::app::uninstall

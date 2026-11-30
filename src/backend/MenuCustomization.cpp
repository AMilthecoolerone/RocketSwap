#include "backend/MenuCustomization.h"
#include <windows.h>
#include <bcrypt.h>
#include <nlohmann/json.hpp>
#include <fstream>
#include <array>
#include <algorithm>
#include <cctype>

namespace rs::backend {
namespace {
using Json = nlohmann::json;
std::filesystem::path Folder() {
    wchar_t local[32768]{};
    if (!GetEnvironmentVariableW(L"LOCALAPPDATA", local, 32768)) throw std::runtime_error("Local settings are unavailable.");
    return std::filesystem::path(local) / L"RocketSwapRS/menu-customization";
}
Json Read(const std::filesystem::path& path) { std::ifstream in(path); Json value; in >> value; return value; }
std::string Hash(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) return {};
    BCRYPT_ALG_HANDLE algorithm{}; BCRYPT_HASH_HANDLE hash{};
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) return {};
    std::string result;
    if (BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0) >= 0) {
        std::array<unsigned char, 65536> buffer{}; bool good = true;
        while (in) { in.read(reinterpret_cast<char*>(buffer.data()), buffer.size()); if (in.gcount() && BCryptHashData(hash, buffer.data(), static_cast<ULONG>(in.gcount()), 0) < 0) good = false; }
        unsigned char digest[32]{};
        if (good && in.eof() && BCryptFinishHash(hash, digest, 32, 0) >= 0) {
            constexpr char hex[] = "0123456789abcdef";
            for (auto value : digest) { result += hex[value >> 4]; result += hex[value & 15]; }
        }
        BCryptDestroyHash(hash);
    }
    BCryptCloseAlgorithmProvider(algorithm, 0); return result;
}
bool Owned(const char* mode, const std::filesystem::path& file) {
    try {
        const auto state = Read(Folder() / (std::string(mode) + ".json"));
        if (!state.value("active", false)) return false;
        const auto record = state.at("files").at(file.filename().string());
        const auto recorded = std::filesystem::u8path(record.at("path").get<std::string>());
        std::error_code error;
        if (!std::filesystem::equivalent(file, recorded, error) || error) return false;
        const auto expected = record.at("applied").get<std::string>();
        return expected.size() == 64 && Hash(file) == expected;
    } catch (...) { return false; }
}
std::wstring Quote(const std::filesystem::path& path) { return L"\"" + path.wstring() + L"\""; }
std::pair<bool, std::string> Run(const std::filesystem::path& game, const std::filesystem::path& assets,
    const wchar_t* mode) {
    try {
        if (!std::filesystem::is_directory(game / L"TAGame/CookedPCConsole")) return {false, "Select your Rocket League location in Settings first."};
        const auto root = Folder(); std::filesystem::create_directories(root);
        const auto resultPath = root / L"operation-result.json";
        std::error_code error; std::filesystem::remove(resultPath, error);
        const auto executable = assets / L"tools/menu-customization/runtime/rocketswap_menu_customization.exe";
        if (!std::filesystem::is_regular_file(executable)) return {false, "The menu helper is missing. Use Settings > Repair."};
        std::wstring command = Quote(executable) + L" --game " + Quote(game) +
            L" --state " + Quote(root) + L" --keys " + Quote(assets / L"tools/custom-textures/keys.txt") +
            L" --result " + Quote(resultPath) + L" --mode " + mode;
        command += L" --restore";
        STARTUPINFOW startup{sizeof(startup)}; PROCESS_INFORMATION process{};
        startup.dwFlags = STARTF_USESHOWWINDOW; startup.wShowWindow = SW_HIDE;
        if (!CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
            nullptr, executable.parent_path().c_str(), &startup, &process)) return {false, "The menu helper could not start."};
        const auto wait = WaitForSingleObject(process.hProcess, 120000); DWORD code = 1;
        if (wait == WAIT_OBJECT_0) GetExitCodeProcess(process.hProcess, &code);
        else { TerminateProcess(process.hProcess, 124); WaitForSingleObject(process.hProcess, 5000); }
        CloseHandle(process.hThread); CloseHandle(process.hProcess);
        if (wait != WAIT_OBJECT_0) return {false, "Menu preparation timed out. Close the game and retry."};
        const auto result = Read(resultPath);
        return {code == 0 && result.value("success", false), result.value("message", std::string("Menu preparation failed."))};
    } catch (...) { return {false, "Menu preparation stopped. Your recovery files were kept."}; }
}
std::pair<bool, std::string> RestoreRemovedCustomization(const std::filesystem::path& game,
    const std::filesystem::path& assets, const wchar_t* name) {
    try {
        auto state = Folder() / name;
        state += L".json";
        if (!std::filesystem::exists(state) || !Read(state).value("active", false)) return {true, ""};
        return Run(game, assets, name);
    } catch (...) {
        return {false, "The original menu recovery record could not be read."};
    }
}
}
bool ExtraLobbyReady() {
    try { const auto data = Read(Folder() / L"lobby.json");
        const auto path = std::filesystem::u8path(data.at("files").at("MENU_Main_p.upk").at("path").get<std::string>());
        return Owned("lobby", path); } catch (...) { return false; }
}
std::pair<bool, std::string> RestoreRemovedMenuText(const std::filesystem::path& game, const std::filesystem::path& assets) {
    return RestoreRemovedCustomization(game, assets, L"text");
}
std::pair<bool, std::string> RestoreRemovedLobby(const std::filesystem::path& game,
    const std::filesystem::path& assets) {
    if (!Owned("lobby", game / L"TAGame/CookedPCConsole/MENU_Main_p.upk")) return {true, ""};
    return Run(game, assets, L"lobby");
}
}

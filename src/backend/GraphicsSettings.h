#pragma once

#include <windows.h>
#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

namespace rs::graphics {
namespace fs = std::filesystem;
inline constexpr std::array keys{
    "DynamicShadows", "MotionBlur", "DepthOfField", "AmbientOcclusion", "Bloom",
    "bAllowLightShafts", "LensFlares", "Distortion", "UseVsync",
    "ScreenPercentage", "DetailMode", "ParticleLODBias", "MaxAnisotropy"
};
using Values = std::array<std::string, keys.size()>;

inline std::string Read(const fs::path& path) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file || file.tellg() <= 0 || file.tellg() > 4194304)
        throw std::runtime_error("Cannot read graphics settings. Run Rocket League once, close it and reload.");
    std::string data(static_cast<size_t>(file.tellg()), '\0');
    file.seekg(0);
    if (!file.read(data.data(), data.size()) || data.find('\0') != std::string::npos)
        throw std::runtime_error("Could not read the graphics file as text.");
    return data;
}

// Keep every other section, comment, line ending and unsupported option byte-for-byte.
inline Values Parse(std::string& data, const Values* changes = nullptr) {
    Values found{};
    bool active = false;
    for (size_t pos = data.starts_with("\xEF\xBB\xBF") ? 3 : 0; pos < data.size();) {
        size_t end = data.find('\n', pos);
        if (end == std::string::npos) end = data.size();
        const auto start = data.find_first_not_of(" \t\r\n", pos);
        if (start < end && data[start] == '[') {
            active = data.compare(start, sizeof("[SystemSettings]") - 1, "[SystemSettings]") == 0;
        } else if (active && start < end && data[start] != ';' && data[start] != '#') {
            const auto eq = data.find('=', start);
            if (eq < end) {
                const auto name = data.substr(start, data.find_last_not_of(" \t", eq - 1) + 1 - start);
                for (size_t i = 0; i < keys.size(); ++i) {
                    if (name != keys[i]) continue;
                    const auto first = data.find_first_not_of(" \t", eq + 1);
                    if (first >= end || !found[i].empty())
                        throw std::runtime_error("Empty or duplicate graphics setting. No changes made.");
                    const auto last = (std::min)(end, data.find_first_of(" \t\r;#", first));
                    found[i] = data.substr(first, last - first);
                    if (found[i].empty()) throw std::runtime_error("Invalid graphics setting.");
                    if (changes && !(*changes)[i].empty()) {
                        data.replace(first, last - first, (*changes)[i]);
                        end = end - (last - first) + (*changes)[i].size();
                    }
                    break;
                }
            }
        }
        pos = end + 1;
    }
    if (found[9].empty()) throw std::runtime_error("No supported SystemSettings section found.");
    return found;
}

inline Values Preset(int index) {
    Values v{};
    for (size_t i = 0; i < 9; ++i) v[i] = "False";
    v[9] = index == 1 ? "70.000000" : index == 2 ? "85.000000" : "100.000000";
    v[10] = index <= 2 ? "0" : index == 3 ? "1" : "2";
    v[11] = index <= 2 ? "1" : "0";
    v[12] = index == 1 ? "1" : index == 2 ? "4" : index == 3 ? "8" : "16";
    if (index >= 3) v[0] = v[7] = "True";
    if (index == 4) v[2] = v[3] = v[4] = v[5] = v[6] = "True";
    return v;
}

struct Config {
    fs::path path;
    std::string original;
    Values current{}, pending{};
    fs::path Backup() const { return path.wstring() + L".rocketswap-original"; }

    void Load(const fs::path& file) {
        auto bytes = Read(file);
        auto values = Parse(bytes);
        path = file;
        original = std::move(bytes);
        current = pending = values;
    }
    void Select(Values values) {
        for (size_t i = 0; i < keys.size(); ++i)
            pending[i] = current[i].empty() || values[i].empty() ? current[i] : values[i];
    }
    void Save(bool restore, bool running) {
        if (running) throw std::runtime_error("Close Rocket League first.");
        if (Read(path) != original) throw std::runtime_error("Game settings changed. Reload before applying.");
        Values values = pending;
        if (restore) {
            auto saved = Read(Backup());
            values = Parse(saved);
        }
        auto next = original;
        Parse(next, &values);
        if (next != original) {
            if (!fs::exists(Backup()) && !CopyFileW(path.c_str(), Backup().c_str(), TRUE))
                throw std::runtime_error("Could not back up the original graphics settings.");
            auto backup = Read(Backup());
            Parse(backup);
            const auto temp = path.wstring() + L".rs-" + std::to_wstring(GetCurrentProcessId()) + L".tmp";
            HANDLE out = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (out == INVALID_HANDLE_VALUE) throw std::runtime_error("Cannot write to the game config folder.");
            DWORD count = 0;
            const bool ok = WriteFile(out, next.data(), static_cast<DWORD>(next.size()), &count, nullptr)
                         && count == next.size() && FlushFileBuffers(out);
            CloseHandle(out);
            if (!ok || !MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
                DeleteFileW(temp.c_str());
                throw std::runtime_error("Cannot save graphics settings. Check file permissions.");
            }
        }
        Load(path);
    }
};
} // namespace rs::graphics

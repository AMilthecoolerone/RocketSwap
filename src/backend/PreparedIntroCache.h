#pragma once
#include <windows.h>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <unordered_set>
#include <nlohmann/json.hpp>

namespace rs::backend {
inline bool IntroCacheFileIsConfirmedMissing(const std::filesystem::path& file) {
    const auto cache = file.parent_path();
    if (_wcsicmp(cache.filename().c_str(), L"WebCache") != 0 ||
        _wcsicmp(cache.parent_path().filename().c_str(), L"Cache") != 0)
        return false;
    const DWORD attributes = GetFileAttributesW(cache.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES ||
        (attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != FILE_ATTRIBUTE_DIRECTORY)
        return false;
    return GetFileAttributesW(file.c_str()) == INVALID_FILE_ATTRIBUTES && GetLastError() == ERROR_FILE_NOT_FOUND;
}

enum class IntroCacheRecovery { Keep, Restore, Blocked };

// Rocket League owns WebCache. It can delete a branded entry between sessions,
// or download a newer picture over it. In both cases the branding is already
// gone, so there is nothing to put back and the game's own file stays. An
// unreadable file and a damaged backup still block, because they prove nothing.
template<class Hash>
IntroCacheRecovery ChooseIntroCacheRecovery(const std::filesystem::path& live, const std::filesystem::path& backup,
    const std::string& originalHash, const std::string& installedHash, Hash hash) {
    const std::string liveHash = hash(live);
    if (liveHash.empty())
        return IntroCacheFileIsConfirmedMissing(live) ? IntroCacheRecovery::Keep : IntroCacheRecovery::Blocked;
    if (liveHash != installedHash) return IntroCacheRecovery::Keep;
    if (liveHash == originalHash) return IntroCacheRecovery::Keep;
    return hash(backup) == originalHash ? IntroCacheRecovery::Restore : IntroCacheRecovery::Blocked;
}

inline std::string DecodeIntroCacheName(std::string_view encoded) {
    std::string decoded;
    unsigned int bits = 0;
    int available = 0;
    bool padding = false;
    for (const char ch : encoded) {
        if (ch == '=') { padding = true; continue; }
        if (padding) return {};
        int value = -1;
        if (ch >= 'A' && ch <= 'Z') value = ch - 'A';
        else if (ch >= 'a' && ch <= 'z') value = ch - 'a' + 26;
        else if (ch >= '0' && ch <= '9') value = ch - '0' + 52;
        else if (ch == '+' || ch == '-') value = 62;
        else if (ch == '/' || ch == '_') value = 63;
        if (value < 0) return {};
        bits = (bits << 6) | static_cast<unsigned int>(value);
        available += 6;
        if (available >= 8) {
            available -= 8;
            decoded.push_back(static_cast<char>((bits >> available) & 0xff));
        }
    }
    return decoded;
}

inline bool IsIntroLogoCacheName(std::string_view decoded) {
    const auto suffix = decoded.find_first_of("?#");
    decoded = decoded.substr(0, suffix);
    std::string lowered;
    lowered.reserve(decoded.size());
    for (const unsigned char ch : decoded)
        lowered.push_back(static_cast<char>(std::tolower(ch)));
    if (!lowered.ends_with(".png")) return false;
    std::string normalized;
    normalized.reserve(decoded.size());
    for (const unsigned char ch : lowered) {
        if (std::isalnum(ch)) normalized.push_back(static_cast<char>(ch));
    }
    return normalized.find("logoimages") != std::string::npos ||
        (normalized.find("event") != std::string::npos &&
         normalized.find("logo") != std::string::npos);
}

template<class Hash>
bool PreparedIntroMatches(const std::filesystem::path& root,const std::filesystem::path& modded,
    const std::filesystem::path& live,const std::string& key,Hash hash) {
    try {
        if(key.size()<128) return false;
        std::string saved; std::ifstream(root/L"prepared-key.txt")>>saved;
        if(saved!=key) return false;
        nlohmann::json manifest; std::ifstream(modded/L"intro_logo_manifest.json")>>manifest;
        const auto& files=manifest.at("files");
        if(!files.is_array() || files.empty()) return false;
        std::unordered_set<std::string> preparedNames;
        for(const auto& entry:files) {
            const std::string name=entry.at("name");
            if(name.empty() || name=="." || name==".." || name.find_first_of("/\\:")!=std::string::npos) return false;
            preparedNames.insert(name);
            const std::string input=entry.at("inputSha256"),output=entry.at("outputSha256");
            if(input.size()!=64 || output.size()!=64 ||
               hash(live/std::filesystem::u8path(name))!=input ||
               hash(modded/std::filesystem::u8path(name))!=output) return false;
        }
        // A new season can add another logo while every previously prepared
        // entry remains byte-for-byte unchanged. Do not reuse that stale set.
        for (const auto& entry : std::filesystem::directory_iterator(live)) {
            const auto filename = entry.path().filename().string();
            if (preparedNames.contains(filename) || !entry.is_regular_file()) continue;
            if (IsIntroLogoCacheName(DecodeIntroCacheName(filename))) return false;
        }
        return true;
    } catch (...) { return false; }
}
}

#pragma once

#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include <nlohmann/json.hpp>

namespace rs::app {

inline std::string CapturedDiagnosticDetail(std::string_view publicMessage, std::string_view reason) {
    constexpr std::string_view separator = "\nTechnical cause:\n";
    const auto detail = reason.find(separator);
    // Strip a repeated summary from simple helper failures. A multiline
    // launch/rollback report can carry more than one cause, so keep its context.
    if (detail != std::string_view::npos && detail == reason.find('\n'))
        reason.remove_prefix(detail + separator.size());
    if (reason == publicMessage || reason.find_first_not_of(" \t\r\n") == std::string_view::npos)
        return {};
    return std::string(reason);
}

// The last [RS-X00] code in a public message, or empty.
inline std::string DiagnosticErrorCode(std::string_view message) {
    std::string code;
    for (size_t at = message.find("[RS-"); at != std::string_view::npos; at = message.find("[RS-", at + 1)) {
        if (at + 8 > message.size() || message[at + 7] != ']') continue;
        const char letter = message[at + 4], tens = message[at + 5], ones = message[at + 6];
        if (std::isupper(static_cast<unsigned char>(letter)) && std::isdigit(static_cast<unsigned char>(tens)) &&
            std::isdigit(static_cast<unsigned char>(ones)))
            code = std::string(message.substr(at + 1, 6));
    }
    return code;
}

using DiagnosticEvidence = std::vector<std::pair<std::string, std::string>>;

namespace evidence_detail {
constexpr size_t kMaximumFields = 16, kMaximumKey = 40, kMaximumValue = 120;

inline bool ValidKey(std::string_view key) {
    if (key.empty() || key.size() > kMaximumKey || !std::isalpha(static_cast<unsigned char>(key.front()))) return false;
    return std::all_of(key.begin(), key.end(), [](unsigned char ch) { return std::isalnum(ch) || ch == '_'; });
}

inline bool IsSha256(std::string_view value) {
    return value.size() == 64 && std::all_of(value.begin(), value.end(), [](unsigned char ch) {
        return std::isdigit(ch) || (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F'); });
}

inline std::string Trimmed(std::string_view value) {
    while (!value.empty() && std::string_view(",;.)\"'").find(value.back()) != std::string_view::npos) value.remove_suffix(1);
    while (!value.empty() && std::string_view("(\"'").find(value.front()) != std::string_view::npos) value.remove_prefix(1);
    return std::string(value);
}

inline void Add(DiagnosticEvidence& out, std::string key, std::string value) {
    std::transform(key.begin(), key.end(), key.begin(), [](unsigned char ch) { return char(std::tolower(ch)); });
    if (!ValidKey(key) || value.empty() || out.size() >= kMaximumFields) return;
    if (std::any_of(out.begin(), out.end(), [&](const auto& field) { return field.first == key; })) return;
    if (value.size() > kMaximumValue) value.resize(kMaximumValue);
    out.emplace_back(std::move(key), std::move(value));
}

inline std::string Scalar(const nlohmann::json& value) {
    if (value.is_string()) return value.get<std::string>();
    if (value.is_boolean()) return value.get<bool>() ? "true" : "false";
    if (value.is_number()) return value.dump();
    return {};
}

inline void AddJson(DiagnosticEvidence& out, const nlohmann::json& object, const std::string& prefix) {
    for (auto it = object.begin(); it != object.end(); ++it) {
        if (it.value().is_object()) { if (prefix.empty()) AddJson(out, it.value(), it.key() + "_"); continue; }
        Add(out, prefix + it.key(), Scalar(it.value()));
    }
}
}  // namespace evidence_detail

// Structured fields from a technical cause: key=value tokens, the top level of
// an embedded JSON object, and (when not named) the game package and the
// observed SHA-256. The same rules run in the Worker for older clients.
inline DiagnosticEvidence ParseDiagnosticEvidence(std::string_view text) {
    using namespace evidence_detail;
    DiagnosticEvidence out;
    std::vector<std::string> tokens;
    size_t at = 0;
    while (at < text.size()) {
        while (at < text.size() && std::isspace(static_cast<unsigned char>(text[at]))) ++at;
        if (at >= text.size()) break;
        if (text[at] == '{') {
            int depth = 0; bool quoted = false, escaped = false; size_t end = at;
            for (; end < text.size(); ++end) {
                const char ch = text[end];
                if (escaped) { escaped = false; continue; }
                if (ch == '\\') { escaped = quoted; continue; }
                if (ch == '"') quoted = !quoted;
                else if (!quoted && ch == '{') ++depth;
                else if (!quoted && ch == '}' && --depth == 0) break;
            }
            if (end < text.size()) {
                try {
                    const auto object = nlohmann::json::parse(text.substr(at, end - at + 1));
                    if (object.is_object()) { AddJson(out, object, ""); at = end + 1; continue; }
                } catch (...) {}
            }
        }
        size_t end = at;
        while (end < text.size() && !std::isspace(static_cast<unsigned char>(text[end]))) ++end;
        tokens.emplace_back(text.substr(at, end - at));
        at = end;
    }
    for (const auto& token : tokens) {
        const auto equals = token.find('=');
        if (equals == std::string::npos || equals == 0) continue;
        Add(out, token.substr(0, equals), Trimmed(std::string_view(token).substr(equals + 1)));
    }
    const auto has = [&](std::string_view key) {
        return std::any_of(out.begin(), out.end(), [&](const auto& field) { return field.first == key; }); };
    if (!has("package")) {
        for (const auto& token : tokens) {
            const auto value = Trimmed(token);
            if (value.find('=') == std::string::npos && value.size() > 4 &&
                std::equal(value.end() - 4, value.end(), ".upk",
                           [](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == b; })) {
                Add(out, "package", value); break;
            }
        }
    }
    if (!has("observed_sha256")) {
        std::string hash;
        for (const auto& field : out) if (IsSha256(field.second)) { hash = field.second; break; }
        if (hash.empty())
            for (const auto& token : tokens) if (IsSha256(Trimmed(token))) { hash = Trimmed(token); break; }
        if (!hash.empty()) Add(out, "observed_sha256", hash);
    }
    return out;
}

}  // namespace rs::app

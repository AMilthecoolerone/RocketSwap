#include "backend/RLBotWire.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>
#include <sstream>

namespace rs::backend {
namespace {

std::string Trim(std::string s) {
    const auto first = s.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    s.erase(0, first);
    s.erase(s.find_last_not_of(" \t\r\n") + 1);
    return s;
}

std::string Lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::string PathToUtf8(const std::filesystem::path& p) {
    const auto u8 = p.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

std::string StripInlineComment(const std::string& line) {
    bool inDouble = false, inSingle = false, escape = false;
    for (size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (escape) { escape = false; continue; }
        if (inDouble && c == '\\') { escape = true; continue; }
        if (c == '"' && !inSingle) inDouble = !inDouble;
        else if (c == '\'' && !inDouble) inSingle = !inSingle;
        else if (c == '#' && !inDouble && !inSingle) return line.substr(0, i);
    }
    return line;
}

std::string UnquoteTomlString(std::string raw) {
    raw = Trim(std::move(raw));
    if (raw.size() >= 2 && raw.front() == '\'' && raw.back() == '\'') {
        return raw.substr(1, raw.size() - 2);
    }
    if (raw.size() >= 2 && raw.front() == '"' && raw.back() == '"') {
        std::string out;
        out.reserve(raw.size() - 2);
        for (size_t i = 1; i + 1 < raw.size(); ++i) {
            if (raw[i] == '\\' && i + 2 < raw.size()) {
                ++i;
                switch (raw[i]) {
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    case '\\': out.push_back('\\'); break;
                    case '"': out.push_back('"'); break;
                    default: out.push_back(raw[i]); break;
                }
            } else {
                out.push_back(raw[i]);
            }
        }
        return out;
    }
    return raw;
}

std::vector<std::string> ParseTomlStringArray(std::string raw) {
    std::vector<std::string> items;
    raw = Trim(std::move(raw));
    if (raw.size() < 2 || raw.front() != '[' || raw.back() != ']') return items;
    const std::string inner = raw.substr(1, raw.size() - 2);
    std::string cur;
    bool inDouble = false, inSingle = false, escape = false;
    for (char c : inner) {
        if (escape) { cur.push_back(c); escape = false; continue; }
        if (inDouble && c == '\\') { cur.push_back(c); escape = true; continue; }
        if (c == '"' && !inSingle) { inDouble = !inDouble; cur.push_back(c); continue; }
        if (c == '\'' && !inDouble) { inSingle = !inSingle; cur.push_back(c); continue; }
        if (c == ',' && !inDouble && !inSingle) {
            auto v = UnquoteTomlString(cur);
            if (!v.empty()) items.push_back(std::move(v));
            cur.clear();
            continue;
        }
        cur.push_back(c);
    }
    auto last = UnquoteTomlString(cur);
    if (!last.empty()) items.push_back(std::move(last));
    return items;
}

bool IsSafeRelativeSubpath(const std::filesystem::path& base, const std::filesystem::path& rel,
                           std::filesystem::path& outResolved) {
    if (rel.empty() || rel.is_absolute()) return false;
    std::error_code ec;
    const auto canonBase = std::filesystem::weakly_canonical(base, ec);
    if (ec) return false;
    const auto canonTarget = std::filesystem::weakly_canonical(base / rel, ec);
    if (ec) return false;
    auto bIt = canonBase.begin(), tIt = canonTarget.begin();
    for (; bIt != canonBase.end(); ++bIt, ++tIt) {
        if (tIt == canonTarget.end() || *bIt != *tIt) return false;
    }
    outResolved = canonTarget;
    return true;
}

// Direct, explicit FlatBuffers serializer using exact forward byte layout
// (0 ambiguity on offsets/alignment, easy to inspect & verify byte-for-byte).
std::vector<uint8_t> WrapTcpFrame(const std::vector<uint8_t>& payload) {
    std::vector<uint8_t> out;
    const uint16_t len = static_cast<uint16_t>(payload.size());
    out.reserve(2 + payload.size());
    out.push_back(static_cast<uint8_t>((len >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>(len & 0xFF));
    out.insert(out.end(), payload.begin(), payload.end());
    return out;
}

template <typename T>
void WriteLE(std::vector<uint8_t>& buf, size_t offset, T val) {
    std::memcpy(buf.data() + offset, &val, sizeof(T));
}

template <typename T>
void AppendLE(std::vector<uint8_t>& buf, T val) {
    const size_t pos = buf.size();
    buf.resize(pos + sizeof(T));
    std::memcpy(buf.data() + pos, &val, sizeof(T));
}

void Align4(std::vector<uint8_t>& buf) {
    while ((buf.size() % 4) != 0) buf.push_back(0);
}

const char* SkillToToml(RLBotPsyonixSkill skill) {
    switch (skill) {
        case RLBotPsyonixSkill::Beginner: return "Beginner";
        case RLBotPsyonixSkill::Rookie: return "Rookie";
        case RLBotPsyonixSkill::Pro: return "Pro";
        case RLBotPsyonixSkill::AllStar: return "AllStar";
    }
    return "AllStar";
}

}  // namespace

bool ParseBotToml(const std::filesystem::path& tomlPath, RLBotBotEntry& out) {
    out = {};
    std::ifstream in(tomlPath, std::ios::binary);
    if (!in) return false;

    std::string section;
    std::string line;
    std::string agentId;
    std::string logoRel;
    bool hasRunCommand = false;
    bool inMultiline = false;
    std::string multiKey;
    std::string multiSection;
    std::string multiAccum;

    auto applyField = [&](const std::string& sec, const std::string& key, const std::string& val, bool alreadyUnquoted) {
        auto text = [&]() { return alreadyUnquoted ? val : UnquoteTomlString(val); };
        if (sec == "settings") {
            if (key == "name") out.name = text();
            else if (key == "agent_id") agentId = text();
            else if (key == "logo_file") logoRel = text();
            else if (key == "run_command" || key == "run_command_windows") {
                if (!text().empty()) hasRunCommand = true;
            }
        } else if (sec == "details") {
            if (key == "developer") out.developer = text();
            else if (key == "description") out.description = text();
            else if (key == "fun_fact") out.funFact = text();
            else if (key == "github" || key == "source_link") out.github = text();
            else if (key == "language") out.language = text();
            else if (key == "tags" && !alreadyUnquoted) out.tags = ParseTomlStringArray(val);
        }
    };

    while (std::getline(in, line)) {
        if (inMultiline) {
            const size_t endPos = line.find("\"\"\"");
            if (endPos != std::string::npos) {
                if (!multiAccum.empty() && endPos > 0) multiAccum.push_back(' ');
                multiAccum += Trim(line.substr(0, endPos));
                applyField(multiSection, multiKey, Trim(multiAccum), true);
                inMultiline = false;
                multiAccum.clear();
            } else {
                const std::string chunk = Trim(line);
                if (!chunk.empty()) {
                    if (!multiAccum.empty()) multiAccum.push_back(' ');
                    multiAccum += chunk;
                }
            }
            continue;
        }
        line = Trim(StripInlineComment(line));
        if (line.empty()) continue;
        if (line.front() == '[' && line.back() == ']') {
            section = Lower(Trim(line.substr(1, line.size() - 2)));
            continue;
        }
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = Lower(Trim(line.substr(0, eq)));
        const std::string val = Trim(line.substr(eq + 1));
        if (val.rfind("\"\"\"", 0) == 0) {
            const std::string rest = val.substr(3);
            const size_t endPos = rest.find("\"\"\"");
            if (endPos != std::string::npos) {
                applyField(section, key, Trim(rest.substr(0, endPos)), true);
            } else {
                inMultiline = true;
                multiSection = section;
                multiKey = key;
                multiAccum = Trim(rest);
            }
            continue;
        }
        applyField(section, key, val, false);
    }

    if (out.name.empty() || !hasRunCommand) return false;
    std::error_code ec;
    out.tomlPath = std::filesystem::weakly_canonical(tomlPath, ec);
    if (ec) out.tomlPath = tomlPath;
    out.id = agentId.empty() ? PathToUtf8(out.tomlPath) : agentId;

    if (!logoRel.empty()) {
        std::filesystem::path resolved;
        if (IsSafeRelativeSubpath(out.tomlPath.parent_path(), std::filesystem::u8path(logoRel), resolved) &&
            std::filesystem::is_regular_file(resolved, ec)) {
            out.logoPath = resolved;
        }
    }
    if (out.logoPath.empty()) {
        for (const char* fallback : {"logo.png", "Logo.png", "logo.jpg", "Logo.jpg"}) {
            const auto cand = out.tomlPath.parent_path() / fallback;
            if (std::filesystem::is_regular_file(cand, ec)) {
                out.logoPath = cand;
                break;
            }
        }
    }
    return true;
}

std::vector<RLBotBotEntry> ScanBotDirectory(const std::filesystem::path& root) {
    std::vector<RLBotBotEntry> bots;
    std::error_code ec;
    if (!std::filesystem::is_directory(root, ec)) return bots;

    auto walk = [&](auto&& self, const std::filesystem::path& dir, int depth) -> void {
        if (depth > 3) return;
        std::error_code iterEc;
        for (const auto& entry : std::filesystem::directory_iterator(dir, iterEc)) {
            if (entry.is_symlink(iterEc)) continue;
            if (entry.is_regular_file(iterEc)) {
                const auto fname = Lower(PathToUtf8(entry.path().filename()));
                const bool isBotConfig =
                    fname == "bot.toml" ||
                    (fname.size() > 9 && fname.compare(fname.size() - 9, 9, ".bot.toml") == 0);
                if (isBotConfig) {
                    RLBotBotEntry bot;
                    if (ParseBotToml(entry.path(), bot)) bots.push_back(std::move(bot));
                }
            } else if (entry.is_directory(iterEc) && depth < 3) {
                const auto name = Lower(PathToUtf8(entry.path().filename()));
                if (name == ".git" || name == "torch-archive" || name == "__pycache__" || name == "node_modules")
                    continue;
                self(self, entry.path(), depth + 1);
            }
        }
    };
    walk(walk, root, 0);

    std::sort(bots.begin(), bots.end(), [](const RLBotBotEntry& a, const RLBotBotEntry& b) {
        return Lower(a.name) < Lower(b.name);
    });
    return bots;
}

std::string EscapeTomlString(const std::string& value) {
    std::string out;
    out.reserve(value.size() + 8);
    for (char c : value) {
        switch (c) {
            case '\\': out += "\\\\"; break;
            case '"': out += "\\\""; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default: out.push_back(c); break;
        }
    }
    return out;
}

std::string BuildMatchToml(const RLBotMatchConfig& config) {
    std::ostringstream out;
    out << "[rlbot]\n";
    out << "launcher = \"" << EscapeTomlString(config.launcher) << "\"\n";
    out << "launcher_arg = \"\"\n";
    out << "auto_start_agents = true\n";
    out << "wait_for_agents = true\n\n";

    out << "[match]\n";
    out << "game_mode = \"" << EscapeTomlString(config.gameMode) << "\"\n";
    out << "game_map_upk = \"" << EscapeTomlString(config.gameMapUpk) << "\"\n";
    out << "skip_replays = " << (config.skipReplays ? "true" : "false") << "\n";
    out << "start_without_countdown = " << (config.instantStart ? "true" : "false") << "\n";
    out << "existing_match_behavior = \"Restart\"\n";
    out << "enable_rendering = \"OffByDefault\"\n";
    out << "enable_state_setting = " << (config.enableStateSetting ? "true" : "false") << "\n";
    out << "auto_save_replay = false\n";
    out << "freeplay = " << (config.freeplay ? "true" : "false") << "\n\n";

    out << "[mutators]\n";
    out << "match_length = \"" << EscapeTomlString(config.matchLength) << "\"\n";
    out << "boost_amount = \"" << EscapeTomlString(config.boostAmount) << "\"\n";
    out << "game_speed = \"" << EscapeTomlString(config.gameSpeed) << "\"\n";
    out << "ball_type = \"" << EscapeTomlString(config.ballType) << "\"\n";
    out << "gravity = \"" << EscapeTomlString(config.gravity) << "\"\n";

    for (const auto& slot : config.players) {
        out << "\n[[cars]]\n";
        out << "team = " << (slot.team == 1 ? 1 : 0) << "\n";
        if (slot.kind == RLBotPlayerKind::Human) {
            out << "type = \"human\"\n";
        } else if (slot.kind == RLBotPlayerKind::PsyonixBot) {
            out << "type = \"psyonix\"\n";
            out << "skill = \"" << SkillToToml(slot.skill) << "\"\n";
            if (!slot.name.empty()) out << "name = \"" << EscapeTomlString(slot.name) << "\"\n";
        } else {
            out << "type = \"rlbot\"\n";
            out << "config_file = \"" << EscapeTomlString(PathToUtf8(slot.configFile)) << "\"\n";
            if (!slot.name.empty()) out << "name = \"" << EscapeTomlString(slot.name) << "\"\n";
        }
    }
    return out.str();
}

std::vector<uint8_t> EncodeRLBotStartCommand(const std::string& configPathUtf8) {
    // Exact FlatBuffers binary layout for InterfacePacket(StartCommand):
    //   [0..3]   uoffset32 root_table (InterfacePacket)
    //   vtable_packet:  u16 vtable_len=8, u16 obj_len=12, u16 f0_off=4 (message_type), u16 f1_off=8 (message)
    //   table_packet:   soffset32 (table_packet - vtable_packet), u8 message_type=2 (StartCommand), 3 pad, uoffset32 -> table_start
    //   vtable_start:   u16 vtable_len=6, u16 obj_len=8, u16 f0_off=4 (config_path), 2 pad
    //   table_start:    soffset32 (table_start - vtable_start), uoffset32 -> string
    //   string:         u32 len, utf8 bytes, NUL, align 4
    std::vector<uint8_t> buf;
    buf.reserve(64 + configPathUtf8.size());
    AppendLE<uint32_t>(buf, 0);  // root offset placeholder

    const size_t vtPacket = buf.size();
    AppendLE<uint16_t>(buf, 8);   // vtable size
    AppendLE<uint16_t>(buf, 12);  // table object size
    AppendLE<uint16_t>(buf, 4);   // field 0: message_type (u8)
    AppendLE<uint16_t>(buf, 8);   // field 1: message (uoffset32)

    const size_t tblPacket = buf.size();
    WriteLE<uint32_t>(buf, 0, static_cast<uint32_t>(tblPacket));
    AppendLE<int32_t>(buf, static_cast<int32_t>(tblPacket - vtPacket));
    buf.push_back(2);  // InterfaceMessage::StartCommand == 2
    buf.push_back(0); buf.push_back(0); buf.push_back(0);
    const size_t msgOffPos = buf.size();
    AppendLE<uint32_t>(buf, 0);  // offset to StartCommand table

    const size_t vtStart = buf.size();
    AppendLE<uint16_t>(buf, 6);  // vtable size
    AppendLE<uint16_t>(buf, 8);  // table object size
    AppendLE<uint16_t>(buf, 4);  // field 0: config_path (uoffset32)
    AppendLE<uint16_t>(buf, 0);  // align to 4

    const size_t tblStart = buf.size();
    WriteLE<uint32_t>(buf, msgOffPos, static_cast<uint32_t>(tblStart - msgOffPos));
    AppendLE<int32_t>(buf, static_cast<int32_t>(tblStart - vtStart));
    const size_t strOffPos = buf.size();
    AppendLE<uint32_t>(buf, 0);  // offset to config_path string

    const size_t strPos = buf.size();
    WriteLE<uint32_t>(buf, strOffPos, static_cast<uint32_t>(strPos - strOffPos));
    AppendLE<uint32_t>(buf, static_cast<uint32_t>(configPathUtf8.size()));
    buf.insert(buf.end(), configPathUtf8.begin(), configPathUtf8.end());
    buf.push_back(0);
    Align4(buf);

    return WrapTcpFrame(buf);
}

std::vector<uint8_t> EncodeRLBotStopCommand(bool shutdownServer) {
    // Exact FlatBuffers binary layout for InterfacePacket(StopCommand):
    //   InterfaceMessage::StopCommand == 10
    //   StopCommand field 0: shutdown_server (bool / u8) at offset +4
    std::vector<uint8_t> buf;
    buf.reserve(48);
    AppendLE<uint32_t>(buf, 0);  // root offset placeholder

    const size_t vtPacket = buf.size();
    AppendLE<uint16_t>(buf, 8);
    AppendLE<uint16_t>(buf, 12);
    AppendLE<uint16_t>(buf, 4);   // message_type
    AppendLE<uint16_t>(buf, 8);   // message

    const size_t tblPacket = buf.size();
    WriteLE<uint32_t>(buf, 0, static_cast<uint32_t>(tblPacket));
    AppendLE<int32_t>(buf, static_cast<int32_t>(tblPacket - vtPacket));
    buf.push_back(10);  // InterfaceMessage::StopCommand == 10
    buf.push_back(0); buf.push_back(0); buf.push_back(0);
    const size_t msgOffPos = buf.size();
    AppendLE<uint32_t>(buf, 0);

    const size_t vtStop = buf.size();
    AppendLE<uint16_t>(buf, 6);
    AppendLE<uint16_t>(buf, 8);
    AppendLE<uint16_t>(buf, 4);  // field 0: shutdown_server (u8)
    AppendLE<uint16_t>(buf, 0);  // align 4

    const size_t tblStop = buf.size();
    WriteLE<uint32_t>(buf, msgOffPos, static_cast<uint32_t>(tblStop - msgOffPos));
    AppendLE<int32_t>(buf, static_cast<int32_t>(tblStop - vtStop));
    buf.push_back(shutdownServer ? 1 : 0);
    buf.push_back(0); buf.push_back(0); buf.push_back(0);

    return WrapTcpFrame(buf);
}

}  // namespace rs::backend

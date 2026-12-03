#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace rs::backend {

enum class RLBotPlayerKind {
    Human,
    CustomBot,
    PsyonixBot,
};

enum class RLBotPsyonixSkill {
    Beginner = 0,
    Rookie = 1,
    Pro = 2,
    AllStar = 3,
};

struct RLBotBotEntry {
    std::string id;           // Unique identifier (agent_id or relative path)
    std::string name;
    std::string developer;
    std::string description;
    std::string funFact;
    std::string github;
    std::string language;
    std::vector<std::string> tags;
    std::filesystem::path tomlPath;
    std::filesystem::path logoPath;
    bool isCustom = false;    // True when loaded from a user-added custom file or folder
};

struct RLBotSlot {
    RLBotPlayerKind kind = RLBotPlayerKind::CustomBot;
    int team = 0;  // 0 = Blue, 1 = Orange
    std::string name;
    std::string developer;
    std::filesystem::path configFile;  // Required when kind == CustomBot
    std::filesystem::path logoPath;    // Optional bot icon for team roster display
    RLBotPsyonixSkill skill = RLBotPsyonixSkill::AllStar;
};

struct RLBotMatchConfig {
    std::string launcher = "Epic";  // "Epic" or "Steam"
    std::string gameMapUpk = "Stadium_P";
    std::string gameMode = "Soccar";
    bool skipReplays = false;
    bool instantStart = false;
    bool enableStateSetting = true;
    bool freeplay = false;

    // Mutators (RLBot v5 enum names)
    std::string matchLength = "FiveMinutes";
    std::string boostAmount = "NormalBoost";
    std::string gameSpeed = "Default";
    std::string ballType = "Default";
    std::string gravity = "Default";

    std::vector<RLBotSlot> players;
};

// Parses an RLBot v5 bot.toml file into |out|. Returns false if the file does
// not define a valid [settings] name.
bool ParseBotToml(const std::filesystem::path& tomlPath, RLBotBotEntry& out);

// Scans |root| up to recursion depth 3 for bot.toml files (matching RLBot GUI).
std::vector<RLBotBotEntry> ScanBotDirectory(const std::filesystem::path& root);

// Escapes a string for a TOML double-quoted basic string literal.
std::string EscapeTomlString(const std::string& value);

// Serializes |config| to an RLBot v5 rlbot.toml match file.
std::string BuildMatchToml(const RLBotMatchConfig& config);

// Builds length-prefixed RLBot v5 TCP FlatBuffers frames:
//   [uint16 big-endian length][InterfacePacket FlatBuffer]
std::vector<uint8_t> EncodeRLBotStartCommand(const std::string& configPathUtf8);
std::vector<uint8_t> EncodeRLBotStopCommand(bool shutdownServer);

}  // namespace rs::backend

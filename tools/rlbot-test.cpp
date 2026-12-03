#include "backend/RLBotService.h"
#include "backend/RLBotWire.h"

#include <cassert>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

uint16_t ReadU16LE(const std::vector<uint8_t>& b, size_t off) {
    uint16_t v = 0;
    std::memcpy(&v, b.data() + off, sizeof(v));
    return v;
}

uint32_t ReadU32LE(const std::vector<uint8_t>& b, size_t off) {
    uint32_t v = 0;
    std::memcpy(&v, b.data() + off, sizeof(v));
    return v;
}

int32_t ReadI32LE(const std::vector<uint8_t>& b, size_t off) {
    int32_t v = 0;
    std::memcpy(&v, b.data() + off, sizeof(v));
    return v;
}

void TestBotTomlAndScan(const fs::path& scratch) {
    const fs::path botDir = scratch / "Nexto";
    fs::create_directories(botDir);
    {
        std::ofstream out(botDir / "logo.png", std::ios::binary);
        out << "PNG";
    }
    {
        std::ofstream out(botDir / "bot.toml", std::ios::binary);
        out << "[settings]\n"
            << "name = \"Nexto\"\n"
            << "agent_id = \"rlbot/nexto\"\n"
            << "run_command = \"python src/bot.py\"\n"
            << "logo_file = \"logo.png\"\n"
            << "[details]\n"
            << "developer = \"Rolv & Soren\"\n"
            << "description = \"Deep RL bot\"\n"
            << "language = \"Python\"\n"
            << "tags = [\"1v1\", \"2v2\", \"3v3\"]\n";
    }
    // Path traversal logo must be ignored.
    const fs::path badDir = scratch / "TraversalBot";
    fs::create_directories(badDir);
    {
        std::ofstream out(badDir / "bot.toml", std::ios::binary);
        out << "[settings]\n"
            << "name = \"Sneaky\"\n"
            << "run_command = \"bot.exe\"\n"
            << "logo_file = \"../Nexto/logo.png\"\n";
    }

    // Multiline """...""" description + fallback Logo.jpg (no logo_file key)
    const fs::path multiDir = scratch / "Chronos";
    fs::create_directories(multiDir);
    {
        std::ofstream out(multiDir / "Logo.jpg", std::ios::binary);
        out << "JPG";
    }
    {
        std::ofstream out(multiDir / "bot.toml", std::ios::binary);
        out << "[settings]\n"
            << "name = \"ChronosV2\"\n"
            << "agent_id = \"rlbot/chronos\"\n"
            << "run_command = \"chronos.exe\"\n"
            << "[details]\n"
            << "developer = \"Community\"\n"
            << "description = \"\"\"\n"
            << "Line one of bot.\n"
            << "Line two of bot.\n"
            << "\"\"\"\n"
            << "tags = [\"1v1\", \"teamplay\"]\n";
    }

    // Multi-variant *.bot.toml files in the same folder (like Ripple v1.0 & v1.1)
    const fs::path rippleDir = scratch / "Ripple";
    fs::create_directories(rippleDir);
    {
        std::ofstream out(rippleDir / "ripple-v1.0.bot.toml", std::ios::binary);
        out << "[settings]\nname = \"Ripple v1.0\"\nagent_id = \"rolv/ripple/1.0\"\nrun_command = 'bot.exe'\n";
    }
    {
        std::ofstream out(rippleDir / "ripple-v1.1.bot.toml", std::ios::binary);
        out << "[settings]\nname = \"Ripple v1.1\"\nagent_id = \"rolv/ripple/1.1\"\nrun_command = 'bot.exe'\n";
    }

    const auto bots = rs::backend::ScanBotDirectory(scratch);
    assert(bots.size() == 5);
    // ScanBotDirectory sorts alphabetically: ChronosV2, Nexto, Ripple v1.0, Ripple v1.1, Sneaky
    assert(bots[0].name == "ChronosV2");
    assert(bots[0].description.find("Line one of bot.") != std::string::npos);
    assert(bots[0].description.find("Line two of bot.") != std::string::npos);
    assert(!bots[0].logoPath.empty());
    assert(bots[1].name == "Nexto");
    assert(bots[1].id == "rlbot/nexto");
    assert(bots[1].developer == "Rolv & Soren");
    assert(bots[1].language == "Python");
    assert(bots[1].tags.size() == 3 && bots[1].tags[0] == "1v1");
    assert(!bots[1].logoPath.empty());
    assert(bots[2].name == "Ripple v1.0");
    assert(bots[3].name == "Ripple v1.1");
    assert(bots[4].name == "Sneaky");
    assert(bots[4].logoPath.empty());  // traversal rejected
}

void TestMatchTomlGeneration() {
    rs::backend::RLBotMatchConfig cfg;
    cfg.launcher = "Epic";
    cfg.gameMapUpk = "Stadium_P";
    cfg.gameMode = "Soccar";
    cfg.boostAmount = "UnlimitedBoost";
    cfg.players = {
        {rs::backend::RLBotPlayerKind::Human, 0, "You", "", {}, {}, rs::backend::RLBotPsyonixSkill::AllStar},
        {rs::backend::RLBotPlayerKind::CustomBot, 1, "Nexto", "Rolv", fs::path("C:/Bots/Nexto/bot.toml"), {}, rs::backend::RLBotPsyonixSkill::AllStar},
        {rs::backend::RLBotPlayerKind::PsyonixBot, 1, "", "", {}, {}, rs::backend::RLBotPsyonixSkill::Pro},
    };
    const std::string toml = rs::backend::BuildMatchToml(cfg);
    assert(toml.find("launcher = \"Epic\"") != std::string::npos);
    assert(toml.find("game_map_upk = \"Stadium_P\"") != std::string::npos);
    assert(toml.find("boost_amount = \"UnlimitedBoost\"") != std::string::npos);
    assert(toml.find("type = \"human\"") != std::string::npos);
    assert(toml.find("type = \"rlbot\"") != std::string::npos);
    assert(toml.find("config_file = \"C:/Bots/Nexto/bot.toml\"") != std::string::npos);
    assert(toml.find("skill = \"Pro\"") != std::string::npos);
}

void TestFlatBuffersFraming() {
    const std::string path = "C:/Users/test/rlbot.toml";
    const auto frame = rs::backend::EncodeRLBotStartCommand(path);
    assert(frame.size() > 2);
    const uint16_t framedLen = static_cast<uint16_t>((frame[0] << 8) | frame[1]);
    assert(framedLen == frame.size() - 2);

    std::vector<uint8_t> fb(frame.begin() + 2, frame.end());
    const uint32_t rootOff = ReadU32LE(fb, 0);
    const int32_t vtDelta = ReadI32LE(fb, rootOff);
    const size_t vtPos = static_cast<size_t>(static_cast<int32_t>(rootOff) - vtDelta);
    assert(ReadU16LE(fb, vtPos) == 8);
    const uint16_t typeOff = ReadU16LE(fb, vtPos + 4);
    const uint16_t msgOff = ReadU16LE(fb, vtPos + 6);
    assert(fb[rootOff + typeOff] == 2);  // InterfaceMessage::StartCommand

    const size_t startTbl = rootOff + msgOff + ReadU32LE(fb, rootOff + msgOff);
    const int32_t startVtDelta = ReadI32LE(fb, startTbl);
    const size_t startVt = static_cast<size_t>(static_cast<int32_t>(startTbl) - startVtDelta);
    const uint16_t cfgFieldOff = ReadU16LE(fb, startVt + 4);
    const size_t strPos = startTbl + cfgFieldOff + ReadU32LE(fb, startTbl + cfgFieldOff);
    const uint32_t strLen = ReadU32LE(fb, strPos);
    assert(strLen == path.size());
    const std::string decoded(reinterpret_cast<const char*>(fb.data() + strPos + 4), strLen);
    assert(decoded == path);

    const auto stopFrame = rs::backend::EncodeRLBotStopCommand(true);
    const uint16_t stopLen = static_cast<uint16_t>((stopFrame[0] << 8) | stopFrame[1]);
    assert(stopLen == stopFrame.size() - 2);
    std::vector<uint8_t> sfb(stopFrame.begin() + 2, stopFrame.end());
    const uint32_t sRoot = ReadU32LE(sfb, 0);
    assert(sfb[sRoot + 4] == 10);  // InterfaceMessage::StopCommand
    const size_t stopTbl = sRoot + 8 + ReadU32LE(sfb, sRoot + 8);
    assert(sfb[stopTbl + 4] == 1);  // shutdown_server == true
}

void TestSha256Verification(const fs::path& scratch) {
    const fs::path sample = scratch / "sample.bin";
    {
        std::ofstream out(sample, std::ios::binary | std::ios::trunc);
        out << "abc";
    }
    std::string err = "stale";
    assert(rs::backend::VerifyRLBotFileSha256(
        sample, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", err));
    assert(err.empty());
    assert(!rs::backend::VerifyRLBotFileSha256(sample, rs::backend::kPinnedRLBotServerSha256, err));
    assert(!err.empty());
}

void TestCustomBotPaths(const fs::path& scratch) {
    const fs::path store = scratch / "custom_paths.txt";
    const fs::path customDir = scratch / "MyCustomBots";
    const fs::path singleBotDir = customDir / "MyBot";
    fs::create_directories(singleBotDir);
    const fs::path tomlFile = singleBotDir / "bot.toml";
    {
        std::ofstream out(tomlFile, std::ios::binary);
        out << "[settings]\nname = \"MyCustomBot\"\nrun_command = \"mybot.exe\"\n";
    }
    const fs::path badFile = scratch / "not_a_bot.txt";
    {
        std::ofstream out(badFile, std::ios::binary);
        out << "hello world\n";
    }

    int found = 0;
    std::string err;
    assert(!rs::backend::AddCustomRLBotPath(badFile, found, err, store));
    assert(!err.empty());

    assert(rs::backend::AddCustomRLBotPath(tomlFile, found, err, store));
    assert(found == 1);
    assert(rs::backend::AddCustomRLBotPath(customDir, found, err, store));
    assert(found == 1);
    // Duplicate add should not create a third entry
    assert(rs::backend::AddCustomRLBotPath(customDir, found, err, store));
    const auto loaded = rs::backend::LoadCustomRLBotPaths(store);
    assert(loaded.size() == 2);

    assert(rs::backend::RemoveCustomRLBotPath(tomlFile, store));
    assert(rs::backend::LoadCustomRLBotPaths(store).size() == 1);
}

}  // namespace

int main(int argc, char** argv) {
    const fs::path scratch = argc > 1 ? fs::path(argv[1]) : (fs::temp_directory_path() / "rs-rlbot-contracts");
    std::error_code ec;
    fs::remove_all(scratch, ec);
    fs::create_directories(scratch, ec);

    TestBotTomlAndScan(scratch);
    TestMatchTomlGeneration();
    TestFlatBuffersFraming();
    TestSha256Verification(scratch);
    TestCustomBotPaths(scratch);

    fs::remove_all(scratch, ec);
    std::cout << "RocketSwapRLBotContracts PASS\n";
    return 0;
}

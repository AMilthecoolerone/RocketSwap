#include "backend/EpicAccount.h"
#include <chrono>
#include <iostream>
#include <stdexcept>

namespace fs = std::filesystem;
using nlohmann::json;
using rs::backend::DetectEpicAccountId;

void Check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

void Write(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream file(path, std::ios::binary);
    file << text;
    Check(bool(file), "Could not write fixture");
}

// Sets a file's time to a Unix time in milliseconds.
void Touch(const fs::path& path, long long ms) {
    const std::chrono::sys_time<std::chrono::milliseconds> when{std::chrono::milliseconds(ms)};
    fs::last_write_time(path, std::chrono::clock_cast<fs::file_time_type::clock>(when));
}

int main() {
    const auto fixture = fs::temp_directory_path() / ("rs-epic-account-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(fixture);
    struct Cleanup {
        fs::path root;
        ~Cleanup() { std::error_code error; fs::remove_all(root, error); }
    } cleanup{fixture};

    // Made-up IDs only.
    const std::string first = "0123456789abcdef0123456789abcdef";
    const std::string second = "fedcba9876543210fedcba9876543210";
    const std::string third = "00112233445566778899aabbccddeeff";
    const auto oldData = fixture / "EpicGamesLauncher/Saved/Data";
    const auto retained = fixture / "com.epicgames.eglv2/auth/retained-accounts.json";
    const auto accounts = [](std::initializer_list<std::pair<std::string, long long>> list) {
        json prod = json::array();
        for (const auto& [id, at] : list) prod.push_back({{"account_id", id}, {"display_name", "Fixture"}, {"retained_at_ms", at}});
        return json{{"prod", prod}}.dump();
    };

    Check(DetectEpicAccountId(fixture).empty(), "An ID was found with no launcher data");

    // New launcher only: the old launcher's Saved\Data folder does not exist.
    Write(retained, accounts({{second, 1700000000000}}));
    Check(!fs::exists(oldData), "Regression fixture unexpectedly has old launcher data");
    Check(DetectEpicAccountId(fixture) == second, "New launcher account was missed");
    Write(retained, accounts({{first, 1700000000000}, {third, 1700000005000}, {second, 1700000001000}}));
    Check(DetectEpicAccountId(fixture) == third, "Latest new launcher sign-in did not win");
    std::string upper = first;
    for (auto& ch : upper) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    Write(retained, accounts({{upper, 1700000000000}}));
    Check(DetectEpicAccountId(fixture) == first, "Upper-case ID was not lower-cased");
    Write(retained, json{{"prod", json::array({{{"account_id", first}}})}}.dump());
    Check(DetectEpicAccountId(fixture) == first, "Account without a sign-in time was missed");

    // Bad new launcher data finds nothing rather than a wrong ID.
    for (const std::string& bad : {std::string("{truncated"), std::string("[]"), json{{"prod", "wrong type"}}.dump(),
                                   json{{"dev", json::array({{{"account_id", first}}})}}.dump(),
                                   accounts({{"not-an-id", 1700000000000}}), accounts({{first + "00", 1700000000000}}),
                                   std::string(1024 * 1024 + 1, ' ')}) {
        Write(retained, bad);
        Check(DetectEpicAccountId(fixture).empty(), "Malformed new launcher data accepted");
    }
    fs::remove(retained);
    fs::create_directories(retained);
    Check(DetectEpicAccountId(fixture).empty(), "Directory treated as the account list");
    fs::remove(retained);

    // Old launcher only, as before.
    Write(oldData / (first + ".dat"), "fixture only");
    Touch(oldData / (first + ".dat"), 1700000000000);
    Write(oldData / ("OC_" + second + ".dat"), "fixture only");
    Touch(oldData / ("OC_" + second + ".dat"), 1700000009000);
    Write(oldData / "not-an-account.dat", "fixture only");
    Check(DetectEpicAccountId(fixture) == second, "Latest old launcher account was missed");

    // Both launchers: whichever account signed in last wins.
    Write(retained, accounts({{third, 1700000010000}}));
    Check(DetectEpicAccountId(fixture) == third, "Newer new launcher sign-in did not win");
    Write(retained, accounts({{third, 1700000005000}}));
    Check(DetectEpicAccountId(fixture) == second, "Newer old launcher sign-in did not win");
    Write(retained, "{truncated");
    Check(DetectEpicAccountId(fixture) == second, "Malformed new launcher data blocked the old launcher");

    std::cout << "PASS Epic account auto-fill: new launcher, old launcher, both, malformed/oversized data\n";
}

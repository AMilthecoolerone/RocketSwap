#include "ui/PublicError.h"
#include "backend/HelperLaunchError.h"
#include "backend/SkippedFeature.h"
#include <iostream>
#include <stdexcept>
#include <string>

int main() {
    const std::pair<std::string, const char*> cases[] = {
        {"Unsupported [RS-S01]\nTechnical cause:\nprivate-user legacy offset 1869760118", "RS-S01"},
        {"Unverified [RS-S02] C:\\private-user\\player.save", "RS-S02"},
        {"Rocket League did not start after RocketSwap handed it to your launcher. [RS-L05]", "RS-L05"},
        {"Local scoreboard titles were skipped for this launch because a game file could not be prepared. [RS-P06]", "RS-P06"},
        {"No Rocket League save was found, so your saved spawned items were not added this time. [RS-S08] C:\\private-user\\x", "RS-S08"},
        {"System.InvalidOperationException: Safe redirect blocked: TAGame.upk changed outside this app. Use Epic/Steam Verify, then reopen the app; no file was changed.     at RocketSwapRedirect.RedirectEngine.EnsureLiveHash", "RS-R05"},
        {"Safe redirect blocked: TAGame.upk changed outside this app. [RS-R05] stage=redirect_live_check package=TAGame.upk observed_sha256=aa recorded_sha256=bb", "RS-R05"},
        {"System.InvalidOperationException: Safe paint blocked: multiple swaps use Boost_Sparkles_SF.upk. A painted donor package cannot be shared.     at RocketSwapRedirect.RedirectEngine.BuildAuxiliaryFiles", "RS-I05"},
        {"Wheel camber skipped 1 car(s) whose game files are a version RocketSwap does not support yet: body_berry_SF.upk. [RS-P05]", "RS-P05"},
        {"Wheel camber was skipped because the game file TAGame.upk is a version RocketSwap does not support. [RS-P05]", "RS-P05"},
        {"Live appearance changes were skipped because the game file MENU_Main_p.upk is a version RocketSwap does not support. [RS-P05]", "RS-P05"},
        {"Ambiguous [RS-S03] {private-user:secret}", "RS-S03"},
        {"Locked [RS-S04] C:\\private-user\\player.save", "RS-S04"},
        {"Pending [RS-S05] C:\\private-user\\backup.save", "RS-S05"},
        {"Blocked [RS-S09] C:\\private-user\\player.save", "RS-S09"},
        {"Another app is using a required local port. Close other RocketSwap copies or game customization tools, then retry. [RS-H01]\nTechnical cause:\nSystem.InvalidOperationException: C:\\private-user\\proxy.cs", "RS-H01"},
        {"Windows blocked the required changes. Run RocketSwap as administrator and check your security app's blocked actions. [RS-H01]\nTechnical cause:\nSystem.UnauthorizedAccessException: private-user", "RS-H01"},
        // Report 33: a swap engine that cannot start names the Windows reason, not RS-P06.
        {rs::backend::HelperLaunchError(4551) + "\nTechnical cause:\nThe verified swap engine could not start. stage=swap_engine api=CreateProcessW win32=4551", "RS-H07"},
        {rs::backend::HelperLaunchError(225) + "\nTechnical cause:\nThe verified swap engine could not start. stage=swap_engine api=CreateProcessW win32=225", "RS-H06"},
        {rs::backend::HelperLaunchError(5) + "\nTechnical cause:\nstage=helper_check api=GetBinaryTypeW helper=RocketSwap.SaveDataBridge win32=5", "RS-H08"},
        {"The game service address points back to this PC. Close other game tools that redirect connections and check any DNS filtering or ad blocker, then retry. [RS-H01]\nTechnical cause:\nstage=upstream_dns result=local_only answers=2", "RS-H01"},
        {"Restore verification failed: TAGame.upk does not match the immutable pre-swap backup.", "RS-R01"},
        {"The game package changed outside avatar preparation; it was preserved: TAGame.upk", "RS-R02"},
        {"The game package changed outside the color session; the saved backup was retained", "RS-R02"},
        {"The immutable TAGame.upk backup failed its SHA-256 check. No game file was changed.", "RS-R03"},
        {"Avatar recovery backup failed verification", "RS-R03"},
        {"Fennec: Two pack fields resolve to the same texture. Use the pack's original compatible decal material. (Decrypting skin_grain_complexity_home_SF.upk)", "RS-T01"},
        {"Octane: The pack field 'curvaturepack' has no compatible texture in this decal material. (Decrypting skin_octane_ultralite_SF.upk)", "RS-T01"},
        {"[Errno 2] No such file or directory: 'C:\\private-user\\file'", "RS-F01"},
        {"[Errno 22] Invalid argument\nTraceback: C:\\private-user\\session_recovery.py", "RS-F03"},
        {"[WinError 2] The system cannot find the file specified: 'C:\\private-user\\file'", "RS-F01"},
        {"Item preparation and recovery failed. [RS-L04]\nPreparation failure: secret\nRecovery failure: C:\\private-user\\file.upk", "RS-L04"},
        {"Inventory session recovery could not finish. [RS-R04]\nExit code 0xC0000005 C:\\private-user\\file.py", "RS-R04"},
        {"Could not find a part of the path 'C:\\private-user\\file'.", "RS-F01"},
        {"Watcher executable was missing or Windows CreateProcess failed (error 4551).", "RS-H07"},
        {"[WinError 4551] An Application Control policy has blocked this file", "RS-H07"},
        {"An error occurred trying to start process 'C:\\private-user\\file'", "RS-H06"},
        {"Unrecognized failure in C:\\private-user\\helper.cpp", "RS-E01"},
        {"{\"private-user\":\"secret\"}", "RS-E01"}
    };
    for (const auto& [raw, code] : cases) {
        const auto result = rs::ui::PublicError(raw);
        if (result.find(code) == std::string::npos || result.find("private-user") != std::string::npos ||
            result.find(".upk") != std::string::npos || result != rs::ui::PublicError(result))
            throw std::runtime_error("Incorrect/private/non-idempotent public error: " + result);
    }
    for (const auto& [error, code] : {std::pair{4551UL, "RS-H07"}, {1260UL, "RS-H07"},
            {577UL, "RS-H10"}, {2UL, "RS-H02"}, {3UL, "RS-H02"}, {5UL, "RS-H08"},
            {193UL, "RS-H09"}, {216UL, "RS-H09"}, {999UL, "RS-H06"}}) {
        if (rs::backend::HelperLaunchError(error).find(code) == std::string::npos)
            throw std::runtime_error("Incorrect process error translation");
    }
    // RS-L05: game never started after the launcher handoff. The message is
    // stable through sanitization and the report fields are structured.
    if (rs::ui::PublicError(rs::ui::kGameNotStarted) != rs::ui::kGameNotStarted ||
        std::string(rs::ui::kGameNotStarted).find("sign in") == std::string::npos ||
        rs::ui::GameNotStartedTechnical("Epic Games", 90) != "stage=launch_handoff launcher=epic waited_s=90 game_process=not_seen")
        throw std::runtime_error("RS-L05 message or fields changed");
    // RS-H11 picks its message from the proxy's recorded facts (report 24) and
    // keeps it through repeat sanitization.
    const std::string tls = "Titles: Local TLS handshake failed: stage=local_tls client=";
    const auto other = rs::ui::LocalTlsMessage(tls + "other win32=0x80090327 trusted_machine=yes trusted_user=yes certificate_age_s=40 System.Security...");
    const auto removed = rs::ui::LocalTlsMessage(tls + "game win32=0x80090327 trusted_machine=no trusted_user=no certificate_age_s=900");
    const auto game = rs::ui::LocalTlsMessage(tls + "game win32=0x80090327 trusted_machine=yes trusted_user=yes certificate_age_s=40");
    const auto old = rs::ui::LocalTlsMessage("Titles: Local TLS handshake failed: System.Security.Authentication.AuthenticationException");
    if (other.find("antivirus") == std::string::npos || removed.find("was removed") == std::string::npos ||
        game.find("Rocket League rejected") == std::string::npos || old != game ||
        rs::ui::LocalTlsMessage(tls + "otherwise trusted_machine=yes") != game)
        throw std::runtime_error("RS-H11 message chosen incorrectly");
    if (other.find("exception") == std::string::npos || game.find("exception") == std::string::npos)
        throw std::runtime_error("RS-H11 must suggest an exception");
    for (const auto& message : {other, removed, game}) {
        if (message.find("[RS-H11]") == std::string::npos || rs::ui::PublicError(message) != message)
            throw std::runtime_error("RS-H11 message changed by sanitization: " + message);
        // Players are asked for an exception, never to switch protection off.
        if (message.find("urn off") != std::string::npos || message.find("isable") != std::string::npos)
            throw std::runtime_error("RS-H11 tells players to turn protection off: " + message);
    }
    // RS-P05 must never show the Profile Pictures (RS-P04) text, and the two
    // underglow/camber cases keep their own wording.
    const auto cars = rs::ui::PublicError("Wheel camber skipped 1 car(s): body_berry_SF.upk. [RS-P05]\nTechnical cause:\nx");
    const auto file = rs::ui::PublicError("Underglow was skipped because the game file TAGame.upk is a version RocketSwap does not support. [RS-P05]");
    const auto menu = rs::ui::PublicError("Live appearance changes were skipped because the game file MENU_Main_p.upk is a version RocketSwap does not support. [RS-P05]");
    if (menu.find("lobby backgrounds") == std::string::npos) throw std::runtime_error("Lobby menu RS-P05 message mapped incorrectly: " + menu);
    if (cars.find("Profile Pictures") != std::string::npos || file.find("Profile Pictures") != std::string::npos ||
        cars.find("cars whose game files") == std::string::npos || file.find("Verify game files") == std::string::npos ||
        cars.find("body_berry") != std::string::npos || file.find("TAGame") != std::string::npos)
        throw std::runtime_error("Underglow/camber RS-P05 message mapped incorrectly");
    // Issue 128: Credits are left out with a warning, in their own words, and
    // the helper's reason stays in the technical part.
    const auto credits = rs::backend::ReadSkippedFeature("Appearance was not prepared.\nCredits were skipped because the game file "
        "TAGame.upk is a version RocketSwap does not support. [RS-P05]\nTechnical cause:\nstage=appearance_compatibility features=credits");
    const auto creditsShown = credits ? rs::ui::PublicError(credits->message) : std::string{};
    if (!credits || credits->detail != "stage=appearance_compatibility features=credits" ||
        creditsShown.find("Credits were skipped") != 0 || creditsShown.find("Verify game files") == std::string::npos ||
        creditsShown.find("TAGame") != std::string::npos || creditsShown.find("Underglow") != std::string::npos ||
        rs::ui::PublicError(creditsShown) != creditsShown)
        throw std::runtime_error("Credits RS-P05 message mapped incorrectly: " + creditsShown);
    if (rs::backend::ReadSkippedFeature("Headlights and cosmetic credits prepared. Originals restore after game exit.") ||
        rs::backend::ReadSkippedFeature("Failed\nwithout a notice"))
        throw std::runtime_error("A result without an RS-P05 notice is not a skipped feature");
    const std::string safe = "Close Rocket League before launching.";
    if (rs::ui::PublicError(safe) != safe) throw std::runtime_error("Actionable error changed");
    if (rs::ui::PublicError(safe + "\nTechnical cause:\nSystem.IOException: C:\\private-user\\file") != safe)
        throw std::runtime_error("Private exception detail hid the actionable public message");
    std::cout << "PASS public errors: supplied causes, Windows launch errors, privacy, repeat sanitization\n";
}

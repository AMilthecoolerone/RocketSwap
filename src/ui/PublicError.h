#pragma once
#include <algorithm>
#include <cctype>
#include <string>
#include "backend/HelperLaunchError.h"
#include "backend/NameHelperStart.h"

namespace rs::ui {
// RS-H11: a program connecting to the local item/title proxy rejected its
// certificate. The proxy records client=game|rocketswap|other|unknown and
// whether the certificate was still trusted (report 24).
inline const char* kLocalTlsOther = "Another program on your PC, usually antivirus or firewall HTTPS scanning, rejected RocketSwap's local item and title connection. Add Rocket League as an exception in that program, then restart Rocket League. [RS-H11]";
inline const char* kLocalTlsRemoved = "RocketSwap's local certificate was removed while Rocket League was running, so items and titles could not load. Close Rocket League, restart RocketSwap and launch again. [RS-H11]";
inline const char* kLocalTlsGame = "Rocket League rejected RocketSwap's local item and title connection. Close Rocket League, restart RocketSwap and retry; if it repeats, add Rocket League as an exception in your antivirus. [RS-H11]";
// RS-L05: the launcher accepted RocketSwap's request but Rocket League never
// started (Epic's silent launch hides sign-in, install, update and verify
// prompts). Shown after kGameStartWaitSeconds without RocketLeague.exe.
inline constexpr int kGameStartWaitSeconds = 90;
inline const char* kGameNotStarted = "Rocket League did not start after RocketSwap handed it to your launcher. Open the launcher and start Rocket League there to see why: it may need you to sign in, install, update or verify the game. [RS-L05]";
// launcher is a one-word slug (epic, steam, heroic) so report fields parse.
inline std::string GameNotStartedTechnical(const std::string& launcher, int waitedSeconds) {
    std::string slug;
    for (const char ch : launcher) { if (ch == ' ') break; slug += char(std::tolower(static_cast<unsigned char>(ch))); }
    return "stage=launch_handoff launcher=" + (slug.empty() ? std::string("unknown") : slug) +
           " waited_s=" + std::to_string(waitedSeconds) + " game_process=not_seen";
}
inline std::string LocalTlsMessage(const std::string& detail) {
    const auto has = [&](const char* field) {
        const auto at = detail.find(field);
        if (at == std::string::npos) return false;
        const auto end = at + std::char_traits<char>::length(field);
        return end == detail.size() || detail[end] == ' ' || detail[end] == '\n' || detail[end] == '\r';
    };
    if (has("trusted_machine=no")) return kLocalTlsRemoved;
    if (has("client=other")) return kLocalTlsOther;
    return kLocalTlsGame;
}
// Preserve short actionable messages, but never expose raw helper output,
// source locations, stack traces, payloads or local paths in the public console.
inline std::string PublicError(const std::string& input) {
    // A helper can retain its exception chain alongside its existing actionable
    // message. Only that message is eligible for display; sanitize it normally.
    if (const auto detail = input.find("\nTechnical cause:\n"); detail != std::string::npos)
        return PublicError(input.substr(0, detail));
    std::string lower=input;
    std::transform(lower.begin(),lower.end(),lower.begin(),[](unsigned char c){return char(std::tolower(c));});
    if(lower.find("[rs-l04]")!=std::string::npos)
        return "Item preparation and recovery failed. Close Rocket League and retry recovery; if it persists, contact support. [RS-L04]";
    if(lower.find("[rs-s01]")!=std::string::npos)return "This game save uses a format RocketSwap does not support yet. Keep the save unchanged and contact support. [RS-S01]";
    if(lower.find("[rs-s02]")!=std::string::npos)return "The selected game save could not be verified. Let Rocket League finish saving and retry; keep your backups. [RS-S02]";
    if(lower.find("[rs-s03]")!=std::string::npos)return "RocketSwap could not identify the game save. Open Rocket League through your launcher once, close it, then retry. [RS-S03]";
    if(lower.find("[rs-s04]")!=std::string::npos)return "The game save is temporarily unavailable or changing. Wait for saving and cloud sync to finish, then retry. [RS-S04]";
    if(lower.find("[rs-s05]")!=std::string::npos)return "A managed game save still needs recovery. Close Rocket League and retry; keep the recovery backups. [RS-S05]";
    if(lower.find("[rs-s09]")!=std::string::npos)return "Windows did not let RocketSwap create a file in your Rocket League save folder. In Windows Security, open Ransomware protection, choose Allow an app through Controlled folder access and add RocketSwap.SaveDataBridge.exe, then retry. If you use another antivirus, allow it there. [RS-S09]";
    if(lower.find("[rs-s06]")!=std::string::npos)return "RocketSwap found saves for a different launcher. Check the launcher selected in Launch. Open Rocket League through the launcher you use, reach the main menu, then close it. [RS-S06]";
    if(lower.find("[rs-l05]")!=std::string::npos)return kGameNotStarted;
    for(const char* message:backend::kNameHelperMessages)
        if(input.find(message)!=std::string::npos)return message;
    if(lower.find("[rs-p06]")!=std::string::npos)
        return "Local scoreboard titles were skipped for this launch because a game file could not be prepared. Everything else still works. Verify game files in your launcher if this repeats. [RS-P06]";
    if(lower.find("[rs-s08]")!=std::string::npos)
        return "No Rocket League save was found, so your saved spawned items were not added this time. Rocket League creates its save when it starts; they will be added on your next launch. [RS-S08]";
    if(lower.find("[rs-r05]")!=std::string::npos||lower.find("safe redirect blocked: tagame.upk changed outside")!=std::string::npos)
        return "Item swaps found a game file changed by another program, so no file was changed. Verify game files in your launcher, then reopen RocketSwap; if it repeats, close other tools that change game files. [RS-R05]";
    if(lower.find("[rs-i05]")!=std::string::npos||lower.find("safe paint blocked: multiple swaps use")!=std::string::npos)
        return "Two of your item swaps use the same painted target item. Remove or unpaint one of the duplicate swaps in Item Swapping, then retry. [RS-I05]";
    if(lower.find("[rs-h11]")!=std::string::npos){
        if(lower.find("another program")!=std::string::npos)return kLocalTlsOther;
        if(lower.find("was removed")!=std::string::npos)return kLocalTlsRemoved;
        return kLocalTlsGame;
    }
    if(lower.find("[rs-p05]")!=std::string::npos){
        // Underglow / wheel camber skipped unverified game files. Package names
        // and hashes stay in the technical part for consented reports.
        if(lower.find("credits were skipped")!=std::string::npos)
            return "Credits were skipped for this launch because a game file is damaged or is a version RocketSwap does not support. No game files were changed and other features still work. Verify game files in your launcher, then launch again. [RS-P05]";
        if(lower.find("live appearance changes were skipped")!=std::string::npos ||
           lower.find("added lobby backgrounds were skipped")!=std::string::npos)
            return "Underglow, wheel camber and the added lobby backgrounds were skipped for this launch because a game file is damaged or is a version RocketSwap does not support. No game files were changed and other features still work. Verify game files in your launcher, then launch again. [RS-P05]";
        if(lower.find("skipped because")!=std::string::npos)
            return "Underglow or wheel camber was skipped because a game file is a version RocketSwap does not support. No game files were changed and other features still work. Verify game files in your launcher, then retry. [RS-P05]";
        return "Wheel camber skipped cars whose game files RocketSwap does not support yet. Other cars and features still work. [RS-P05]";
    }
    if(lower.find("[rs-p04]")!=std::string::npos)return "Profile Pictures and Instant Suite do not support this game version yet, so no game files were changed. Verify game files in your launcher and retry; if it repeats, turn off Profile Pictures and Instant Suite to launch. [RS-P04]";
    // Translate recognized causes before the privacy filter. Return only fixed
    // messages: package names, paths and helper output stay in consented reports.
    if (lower.find("error 4551") != std::string::npos || lower.find("winerror 4551") != std::string::npos ||
        lower.find("an application control policy has blocked this file") != std::string::npos)
        return backend::HelperLaunchError(4551);
    if (lower.find("[rs-l04]") != std::string::npos)
        return "Item preparation and recovery failed. Close Rocket League and retry recovery; if it persists, contact support. [RS-L04]";
    if (lower.find("[rs-r04]") != std::string::npos)
        return "Inventory session recovery could not finish. Close Rocket League and restart RocketSwap; use Settings > Repair if it repeats. [RS-R04]";
    if (lower.find("restore verification failed: tagame.upk") != std::string::npos)
        return "Item recovery could not verify the restored game file. Close Rocket League and restart RocketSwap; if it persists, contact support. [RS-R01]";
    if (lower.find("changed outside avatar preparation") != std::string::npos ||
        lower.find("changed outside the color session") != std::string::npos)
        return "A game file changed outside this session. Recovery was kept. Close Rocket League and retry recovery; contact support if it persists. [RS-R02]";
    if ((lower.find("immutable") != std::string::npos || lower.find("recovery backup") != std::string::npos) &&
        (lower.find("failed verification") != std::string::npos || lower.find("failed its sha-256") != std::string::npos))
        return "A recovery backup failed verification. Recovery was kept. Contact support before retrying changes to the game. [RS-R03]";
    if (lower.find("two pack fields resolve to the same") != std::string::npos ||
        (lower.find("pack field") != std::string::npos && lower.find("has no compatible texture") != std::string::npos))
        return "This decal pack does not match the selected decal material. Choose the pack's original compatible material or a compatible pack. [RS-T01]";
    if (lower.find("[errno 2]") != std::string::npos ||
        lower.find("[winerror 2]") != std::string::npos || lower.find("[winerror 3]") != std::string::npos ||
        lower.find("could not find file '") != std::string::npos ||
        lower.find("could not find a part of the path '") != std::string::npos)
        return "A required file is missing. Use Settings > Repair and check the selected game folder and custom texture files. [RS-F01]";
    if (lower.find("[errno 22]") != std::string::npos)
        return "A local save or recovery operation failed. Wait for game saving and cloud sync to finish, then retry. Recovery files were kept. [RS-F03]";
    if (lower.find("an error occurred trying to start process") != std::string::npos)
        return backend::HelperLaunchError(0);
    for(const char* marker: {"traceback", "stack trace", ".cpp", ".cs:", ".py", "exception:",
        "system.", "0x", ":\\", ":/", "https://", "http://", "{", "\n   at ", "hostfxr",
        "fiddler", "psynet", "proxy", "thumbprint", "sha256", "offset", "decrypt", "encrypt",
        "payload", ".upk", ".tfc", ".dll", "certificate", "named pipe"})
        if(lower.find(marker)!=std::string::npos)
            return "The operation could not complete. Retry it; if the issue continues, report this error code. [RS-E01]";
    std::string text=input.substr(0,320);
    for(char& c:text) if(c=='\r'||c=='\n'||c=='\t') c=' ';
    return text;
}
}

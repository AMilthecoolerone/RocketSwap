#pragma once
#include <atomic>
#include <chrono>
#include <string>

namespace rs::backend {
// True while Windows is asking the player to trust RocketSwap's certificate.
inline std::atomic_bool certificateApprovalPending{false};
// Set when RocketSwap closes, so shutdown does not wait for an unanswered prompt.
inline std::atomic_bool certificateApprovalAbandoned{false};

inline constexpr auto kNameHelperStartLimit = std::chrono::seconds(20);
// The prompt has its own limit. The rank and title helpers restore their files
// when the game has not started within two minutes, so it must stay well below.
inline constexpr auto kCertificateApprovalLimit = std::chrono::seconds(60);

inline constexpr char kApprovalDeclined[] =
    "Windows asked to trust RocketSwap's certificate and it was not approved. Launch again and choose Yes, or turn off Name Spoofing and Fake Friends to launch without it. [RS-H12]";
inline constexpr char kApprovalUnanswered[] =
    "Windows is asking to trust RocketSwap's certificate, and the launch stopped waiting for an answer. Launch again and choose Yes; the question may be behind another window. To launch without it, turn off Name Spoofing and Fake Friends. [RS-H12]";
inline constexpr char kApprovalRefused[] =
    "Windows did not accept RocketSwap's certificate, which Name Spoofing and Fake Friends need. Check your security app's blocked actions, or turn both off to launch without it. [RS-H12]";
inline constexpr char kNameHelperPortBusy[] =
    "Another program is using a local port that Name Spoofing and Fake Friends need. Close other RocketSwap copies and network tools, then retry. Restart your PC if it repeats. [RS-H13]";
inline constexpr char kNameHelperSlow[] =
    "Name Spoofing and Fake Friends were not ready in time. Restart RocketSwap and launch again. If it repeats, check your security app's blocked actions. [RS-H13]";
inline constexpr char kNameHelperStopped[] =
    "Name Spoofing and Fake Friends could not start. Restart RocketSwap and launch again, or turn both off to launch without them. [RS-H13]";
// PublicError shows only these fixed texts for RS-H12 and RS-H13.
inline constexpr const char* kNameHelperMessages[] = {
    kApprovalDeclined, kApprovalUnanswered, kApprovalRefused,
    kNameHelperPortBusy, kNameHelperSlow, kNameHelperStopped};

enum class NameHelperWait { Ready, Exited, Slow, Unanswered, Abandoned };

// Time spent on the Windows prompt never counts as a slow start.
template <class Ready, class Exited, class Approving, class Abandoned, class Now, class Sleep>
NameHelperWait WaitForNameHelper(Ready ready, Exited exited, Approving approving,
                                 Abandoned abandoned, Now now, Sleep sleep) {
    std::chrono::steady_clock::duration starting{}, answering{};
    for (auto last = now();;) {
        if (ready()) return NameHelperWait::Ready;
        if (exited()) return ready() ? NameHelperWait::Ready : NameHelperWait::Exited;
        const bool prompt = approving();
        const auto current = now();
        (prompt ? answering : starting) += current - last;
        last = current;
        if (prompt && abandoned()) return NameHelperWait::Abandoned;
        if (starting >= kNameHelperStartLimit) return NameHelperWait::Slow;
        if (answering >= kCertificateApprovalLimit) return NameHelperWait::Unanswered;
        sleep();
    }
}

// Exit codes come from tools/NameSpoofBridge/HelperStart.cs. failure is the
// helper's error type and code, already in key=value form, or empty.
inline std::string NameHelperFailure(NameHelperWait wait, unsigned long exitCode, const std::string& failure) {
    const char* message = kNameHelperStopped;
    std::string evidence = "stage=name_helper_start result=";
    if (wait == NameHelperWait::Slow) { message = kNameHelperSlow; evidence += "not_ready"; }
    else if (wait == NameHelperWait::Unanswered) { message = kApprovalUnanswered; evidence += "approval_unanswered"; }
    else if (wait == NameHelperWait::Abandoned) return "RocketSwap closed before the launch finished.";
    else {
        if (exitCode == 10) { message = kApprovalDeclined; evidence += "approval_declined"; }
        else if (exitCode == 11) { message = kApprovalRefused; evidence += "approval_refused"; }
        else if (exitCode == 12) { message = kNameHelperPortBusy; evidence += "port_unavailable"; }
        else evidence += "exited";
        evidence += " exit_code=" + std::to_string(exitCode);
    }
    if (!failure.empty()) evidence += " " + failure;
    return std::string(message) + "\nTechnical cause:\n" + evidence;
}
}

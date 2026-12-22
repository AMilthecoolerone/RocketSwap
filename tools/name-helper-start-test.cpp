#include "backend/NameHelperStart.h"
#include "app/DiagnosticEvidence.h"
#include "ui/PublicError.h"
#include <iostream>
#include <stdexcept>
#include <string>

using namespace std::chrono_literals;
using rs::backend::NameHelperWait;

namespace {
void Check(bool ok, const std::string& what) { if (!ok) throw std::runtime_error(what); }

// A helper that asks for approval from promptAt to answeredAt, then becomes
// ready or exits. No process, Windows prompt or real waiting is involved.
struct Helper {
    std::chrono::seconds promptAt{1h}, answeredAt{1h}, readyAt{1h}, exitsAt{1h}, closesAt{1h};
    std::chrono::steady_clock::duration waited{};
    NameHelperWait Wait() {
        waited = {};
        const std::chrono::steady_clock::time_point start{};
        return rs::backend::WaitForNameHelper(
            [&] { return waited >= readyAt; }, [&] { return waited >= exitsAt; },
            [&] { return waited >= promptAt && waited < answeredAt; }, [&] { return waited >= closesAt; },
            [&] { return start + waited; }, [&] { waited += 20ms; });
    }
};
}

int main() try {
    Check(Helper{.readyAt = 2s}.Wait() == NameHelperWait::Ready, "A quick helper must be ready");
    // Issue #62: reading the Windows prompt used the 20 seconds meant for the helper.
    Check(Helper{.promptAt = 1s, .answeredAt = 46s, .readyAt = 48s}.Wait() == NameHelperWait::Ready,
          "Answering the prompt after 45 seconds must still launch");
    Check(Helper{.promptAt = 18s, .answeredAt = 70s, .readyAt = 71s}.Wait() == NameHelperWait::Ready,
          "The prompt must not count towards the start limit");
    Helper slow;
    Check(slow.Wait() == NameHelperWait::Slow && slow.waited >= 20s && slow.waited < 21s,
          "Without a prompt the limit stays 20 seconds");
    Helper hung{.promptAt = 1s, .answeredAt = 10s};
    Check(hung.Wait() == NameHelperWait::Slow && hung.waited >= 29s && hung.waited < 30s,
          "A helper that hangs after approval must still time out");
    Helper ignored{.promptAt = 1s};
    Check(ignored.Wait() == NameHelperWait::Unanswered && ignored.waited >= 60s && ignored.waited < 62s,
          "An unanswered prompt must end after its own limit");
    // The rank and title helpers undo their changes after two minutes without the game.
    Check(rs::backend::kNameHelperStartLimit + rs::backend::kCertificateApprovalLimit <= 90s,
          "The longest wait must leave time for the game to start");
    Helper declined{.promptAt = 1s, .answeredAt = 5s, .exitsAt = 5s};
    Check(declined.Wait() == NameHelperWait::Exited && declined.waited < 6s, "A helper that exits must end the wait");
    Helper closing{.promptAt = 1s, .closesAt = 3s};
    Check(closing.Wait() == NameHelperWait::Abandoned && closing.waited < 4s,
          "Closing RocketSwap must not wait for the prompt");
    Check(Helper{.readyAt = 5s, .closesAt = 1s}.Wait() == NameHelperWait::Ready,
          "Closing without a prompt open must not change the launch");

    const struct { NameHelperWait wait; unsigned long exit; const char *code, *says, *evidence; } failures[] = {
        {NameHelperWait::Exited, 10, "RS-H12", "choose Yes", "approval_declined"},
        {NameHelperWait::Unanswered, 0, "RS-H12", "behind another window", "approval_unanswered"},
        {NameHelperWait::Exited, 11, "RS-H12", "did not accept", "approval_refused"},
        {NameHelperWait::Exited, 12, "RS-H13", "local port", "port_unavailable"},
        {NameHelperWait::Slow, 0, "RS-H13", "not ready in time", "not_ready"},
        {NameHelperWait::Exited, 1, "RS-H13", "could not start", "exited"}};
    for (const auto& item : failures) {
        const auto raw = rs::backend::NameHelperFailure(item.wait, item.exit, "failure=IOException hresult=0x80070020");
        const auto shown = rs::ui::PublicError(raw);
        Check(shown.find(item.code) != std::string::npos && shown.find(item.says) != std::string::npos,
              "Players must see the specific reason: " + shown);
        Check(shown == rs::ui::PublicError(shown), "The shown message must survive a second pass");
        Check(shown == raw.substr(0, raw.find('\n')), "The whole message must be shown");
        const auto detail = rs::app::CapturedDiagnosticDetail(shown, raw);
        Check(detail.find(std::string("result=") + item.evidence) != std::string::npos &&
              detail.find("failure=IOException") != std::string::npos, "Reports must keep the technical reason");
    }
    Check(rs::ui::PublicError("C:\\private-user\\x certificate [RS-H12]").find("private-user") == std::string::npos,
          "Unknown RS-H12 text must stay private");
    std::cout << "Name helper start, approval wait and failure messages passed.\n";
} catch (const std::exception& error) {
    std::cerr << "FAIL: " << error.what() << "\n";
    return 1;
}

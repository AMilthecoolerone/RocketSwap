#pragma once
#include "ui/pages/Page.h"
#include <filesystem>
#include <string>

namespace rs::ui {
class PingDiagnosticsPage final : public IPage {
public:
    PingDiagnosticsPage();
    void Draw(const ImRect& content, PageContext& context) override;
private:
    bool SavePingSettings(bool enabled);
    void PollPingStatus();
    std::string fixedText_ = "999";
    std::string minimumText_ = "900";
    std::string maximumText_ = "999";
    int pingMode_ = 0;
    int fixedPing_ = 999;
    int minimumPing_ = 900;
    int maximumPing_ = 999;
    std::string pingStatus_ = "Off. No ping changes are being sent.";
    bool pingEnabled_ = false;
    double lastPingPoll_ = 0;
};
}

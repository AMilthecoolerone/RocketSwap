#pragma once

#include "backend/RLBotService.h"
#include "ui/pages/Page.h"

#include <atomic>
#include <future>
#include <mutex>
#include <string>
#include <vector>

namespace rs::ui {

class RLBotPage final : public IPage {
public:
    RLBotPage();
    ~RLBotPage() override;

    void Draw(const ImRect& content, PageContext& context) override;

private:
    struct DragPayload {
        bool pressed = false;
        bool dragging = false;
        int fromRosterIndex = -1;  // -1 when dragging from bot pool
        ImVec2 pressPos{0.0f, 0.0f};
        backend::RLBotSlot slot;
    };

    void RefreshDiscovery();
    void BeginInstallServer();
    void BeginDownloadBotPack();
    void BeginStartMatch(PageContext& context);
    void BeginStopMatch();

    bool initialized_ = false;
    bool serverInstalled_ = false;
    std::vector<backend::RLBotBotEntry> bots_;
    std::vector<std::filesystem::path> customPaths_;
    bool showCustomBots_ = false;

    // Match builder state
    std::string search_;
    int filterTab_ = 0;  // 0=All, 1=Built-in, 2=Custom, 3=1v1, 4=Teamplay, 5=Special
    int launcherIndex_ = 0;  // 0=Epic, 1=Steam
    int mapIndex_ = 0;
    int modeIndex_ = 0;
    int lengthIndex_ = 0;
    int boostIndex_ = 0;
    int speedIndex_ = 0;
    int ballTypeIndex_ = 0;
    int gravityIndex_ = 0;
    bool showMutators_ = false;
    bool skipReplays_ = false;
    bool instantStart_ = false;
    bool freeplay_ = false;
    bool applyCosmetics_ = true;
    std::vector<backend::RLBotSlot> roster_;
    DragPayload drag_;

    // Async background tasks
    bool busy_ = false;
    std::string busyKind_;
    std::future<std::pair<bool, std::string>> task_;
    std::atomic<bool> cancelDownload_{false};
    std::mutex progressMutex_;
    backend::RLBotProgress progress_;
    std::string statusBanner_;
    bool statusError_ = false;
};

}  // namespace rs::ui

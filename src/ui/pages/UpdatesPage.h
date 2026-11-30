#pragma once

#include <atomic>
#include <future>
#include <string>

#include "app/UpdateService.h"
#include "ui/components/PublishedUpdates.h"
#include "ui/pages/Page.h"

namespace rs::ui {

class UpdatesPage final : public IPage {
public:
    void Draw(const ImRect& content, PageContext& context) override;

private:
    void Check();
    void Install();
    std::future<app::UpdateCheckResult> check_;
    std::future<app::UpdateInstallResult> install_;
    app::UpdateManifest manifest_;
    std::string latest_;
    std::string error_;
    std::atomic<int> installProgress_{0};
    bool checking_ = false;
    bool installing_ = false;
    bool checked_ = false;
    bool updateAvailable_ = false;
    PublishedUpdates publishedUpdates_;
};

}  // namespace rs::ui

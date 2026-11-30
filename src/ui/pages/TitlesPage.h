#pragma once

#include <string>
#include <future>
#include <utility>
#include <vector>

#include "ui/pages/Page.h"

namespace rs::ui {

class TitlesPage final : public IPage {
public:
    void Draw(const ImRect& content, PageContext& context) override;

private:
    void DrawList(const ImRect& bounds, PageContext& context);
    void DrawPreview(const ImRect& bounds, PageContext& context);
    void DrawCustomTitleModal(PageContext& context);

    bool customModalRequested_ = false;
    std::future<std::pair<std::vector<std::string>, std::string>> ownedTask_;
    bool detectingOwned_ = false;
    bool scanAfterLaunch_ = false;
    void StartOwnedScan(PageContext& context);
    void DrawOwnedPrompt(PageContext& context);
    std::future<std::string> spawnTask_;
    unsigned int spawnToast_ = 0;
    double successUntil_ = 0.0;
};

}  // namespace rs::ui

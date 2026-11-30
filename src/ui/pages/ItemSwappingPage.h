#pragma once

#include <future>
#include <string>
#include <utility>
#include <vector>
#include <unordered_set>

#include "ui/pages/Page.h"

namespace rs::ui {

class ItemSwappingPage final : public IPage {
public:
    void Draw(const ImRect& content, PageContext& context) override;

private:
    // Indices into the catalogue, rebuilt whenever the query changes.
    void RebuildQuery(PageContext& context);
    // `categoryLabels` non-null folds the category picker into the toolbar,
    // for windows too narrow to carry a full tab strip.
    void DrawToolbar(const ImRect& bounds, PageContext& context,
                     const std::vector<std::string>* categoryLabels);
    void DrawGrid(const ImRect& bounds, PageContext& context);
    void DrawDetail(const ImRect& bounds, PageContext& context);
    void DrawReplacementPicker(PageContext& context);

    void SelectCatalogItem(const backend::Item& item, PageContext& context);
    std::unordered_set<std::string> selectedSpawnIds_;
    bool spawningSelection_ = false;
    std::vector<int> results_;
    std::string queryKey_;
    bool pickerOpen_ = false;
    std::string pickerSearch_;
    double successUntil_ = 0.0;
    std::future<std::pair<bool, std::string>> applyTask_;
    bool applying_ = false;
    std::future<std::pair<bool, std::string>> spawnTask_;
    bool spawning_ = false;
    std::future<std::pair<bool,std::string>> creditsTask_;
    bool updatingCredits_ = false;
    bool spawningAllPaints_ = false;
    bool spawningEverything_ = false;
    std::future<std::pair<std::vector<int>, std::string>> ownedTask_;
    bool detectingOwned_ = false;
    bool scanAfterLaunch_ = false;
    void StartOwnedScan(PageContext& context);
    void DrawOwnedPrompt(PageContext& context);
    std::string reviewedReplacementId_;
    bool swapClickReady_ = false;
};

}  // namespace rs::ui

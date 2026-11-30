#pragma once

#include <string>
#include <future>
#include <utility>

#include "ui/pages/Page.h"

namespace rs::ui {

class EquipItemsPage final : public IPage {
public:
    void Draw(const ImRect& content, PageContext& context) override;

private:
    bool reverting_ = false;
    bool revertingAll_ = false;
    std::string restoringLabel_;
    std::future<std::pair<bool, std::string>> revertTask_;
    bool spawning_ = false;
    bool spawningAll_ = false;
    std::future<std::pair<bool, std::string>> spawnTask_;
    bool removingSpawned_ = false;
    bool removingAllSpawned_ = false;
    bool removingSpawnedTitle_ = false;
    std::future<std::pair<bool, std::string>> removeSpawnedTask_;
    void StartRevert(backend::IItemSwapService* service,
                     const backend::AppliedSwap* selected);
    void DrawSlotGrid(const ImRect& bounds, PageContext& context,
                      const backend::Loadout& loadout);
    void DrawSlotDetail(const ImRect& bounds, PageContext& context,
                        const backend::Loadout& loadout);
    void DrawLocalInventory(const ImRect& bounds, PageContext& context);
    void DrawSpawnedItems(const ImRect& bounds, PageContext& context);
    void DrawSpawnedTitles(const ImRect& bounds, PageContext& context);
};

}  // namespace rs::ui

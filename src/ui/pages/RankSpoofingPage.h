#pragma once
#include "ui/pages/Page.h"
#include <array>
#include <string>
namespace rs::ui {
class RankSpoofingPage final : public IPage {
public:
    static constexpr int kPlaylistCount = 8;
    explicit RankSpoofingPage(bool rewardsOnly = false) : rewardsOnly_(rewardsOnly), tab_(rewardsOnly ? 1 : 0) {}
    void Draw(const ImRect&, PageContext&) override;
private:
    struct Entry { bool set = false; int tier = 22; int mmr = 2000; };
    void Load();
    void Save();
    bool SaveRanks(const char* title, const std::string& body);
    bool Restore(PageContext&);
    void DrawSeasonRewards(const ImRect&, PageContext&);
    std::array<Entry, kPlaylistCount> entries_{};
    std::string restoreError_;
    bool rewardsOnly_ = false, loaded_ = false, restoreSeason_ = false;
    int selected_ = 1, tier_ = 22, mmr_ = 2000, reward_ = 0, wins_ = 0, tab_ = 0;
};
}

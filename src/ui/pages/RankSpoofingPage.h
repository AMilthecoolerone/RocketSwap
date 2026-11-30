#pragma once
#include "ui/pages/Page.h"
#include <string>
namespace rs::ui { class RankSpoofingPage final:public IPage{public:explicit RankSpoofingPage(bool rewardsOnly=false):rewardsOnly_(rewardsOnly),tab_(rewardsOnly?1:0){} void Draw(const ImRect&,PageContext&)override;private:void Load();void Save();bool Restore(PageContext&);std::string restoreError_;bool rewardsOnly_=false,loaded_=false,enabled_=true,medals_=true,mmrShown_=true;int playlist_=1,tier_=22,mmr_=2000,reward_=0,wins_=0,tab_=0,restoreChoice_=0;double successUntil_=0;}; }

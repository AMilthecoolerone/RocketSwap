#pragma once

#include <string>
#include <vector>

#include "ui/pages/Page.h"

namespace rs::ui {

class FakeFriendsPage final : public IPage {
public:
    void Draw(const ImRect& content, PageContext& context) override;

private:
    struct Entry {
        std::string accountId;
        std::string displayName;
        bool active = true;
        bool favorite = false;
    };

    void Load();
    bool Save() const;
    bool Add();

    bool loaded_ = false;
    std::vector<Entry> entries_;
    std::string accountId_;
    std::string displayName_;
    bool favorite_ = false;
};

}  // namespace rs::ui

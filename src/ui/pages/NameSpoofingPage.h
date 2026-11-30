#pragma once
#include "ui/pages/Page.h"
#include <string>

namespace rs::ui {
class NameSpoofingPage final : public IPage {
public: void Draw(const ImRect& content, PageContext& context) override;
private: void Load(); bool Save(); bool loaded_=false, enabled_=false; std::string accountId_, name_; double successUntil_=0.0;
};
}

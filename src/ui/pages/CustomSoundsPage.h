#pragma once
#include "ui/pages/Page.h"
#include "backend/CustomSounds.h"
#include <future>
namespace rs::ui {
class CustomSoundsPage {
public:
    void Draw(const ImRect& content,PageContext& context);
private:
    int selectedSound_ = 0;
    bool loaded_=false,dirty_=false;
    std::string install_;
    backend::sounds::Config config_;
    std::array<bool,3> applied_{};
    std::future<backend::sounds::Result> task_;
    int taskKind_=-1;
};
}

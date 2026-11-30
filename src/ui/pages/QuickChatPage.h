#pragma once
#include "ui/pages/Page.h"
#include "backend/QuickChat.h"
namespace rs::ui {
class QuickChatPage {
  public:
    void Draw(const ImRect &, PageContext &);

  private:
    backend::quickchat::Config config_;
    bool loaded_ = false;
    int capture_ = -1, captureType_ = 0;
    double captureAfter_ = 0;
    int controllerCount_ = 0, firstControllerButton_ = 0;
    bool controllerReleased_ = false;
    std::string error_;
};
} // namespace rs::ui

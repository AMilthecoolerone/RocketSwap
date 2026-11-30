#pragma once
#include <string>
#include "ui/pages/Page.h"
namespace rs::ui {
class WheelTrimPage {
public:
    void Draw(const ImRect&, PageContext&);
private:
    std::string hexInput_;
};
}

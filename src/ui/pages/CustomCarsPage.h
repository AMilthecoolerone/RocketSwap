#pragma once
#include "ui/pages/Page.h"
#include <future>
namespace rs::ui {
class CustomCarsPage {
public:
    void Draw(const ImRect&, PageContext&);
private:
    std::future<std::pair<bool,std::string>> import_;
};
}

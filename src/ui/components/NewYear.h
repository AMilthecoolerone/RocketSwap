#pragma once

#include "app/NewYear.h"
#include <imgui.h>
#include <imgui_internal.h>

namespace rs::ui {

bool DrawNewYearBanner(const ImRect& bounds, app::NewYear date, bool playing, bool fireworksBackground);

}  // namespace rs::ui

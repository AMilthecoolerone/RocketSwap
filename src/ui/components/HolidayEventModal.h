#pragma once

#include <imgui.h>
#include <imgui_internal.h>

#include "app/HolidayEvent.h"
#include "ui/pages/Page.h"

namespace rs::ui {

void DrawHolidayEventBanner(const ImRect& bounds, app::HolidayEvent& event, PageContext& context);
bool DrawHolidayEventModal(app::HolidayEvent& event, PageContext& context, bool canPresent = true);

}  // namespace rs::ui

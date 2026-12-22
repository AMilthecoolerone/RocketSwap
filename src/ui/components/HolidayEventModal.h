#pragma once

#include <imgui.h>
#include <imgui_internal.h>

#include "app/HolidayEvent.h"
#include "ui/pages/Page.h"

namespace rs::ui {

void ApplyChristmasBrandingChoice(app::ChristmasBrandingMode mode, PageContext& context,
                                  bool markPromptSeen = false);
void DrawHolidayEventBanner(const ImRect& bounds, app::HolidayEvent& event,
                            app::ChristmasBrandingPrompt& brandingPrompt, PageContext& context);
bool DrawHolidayEventModal(app::HolidayEvent& event, PageContext& context, bool canPresent = true);
bool DrawChristmasBrandingModal(app::ChristmasBrandingPrompt& prompt, PageContext& context,
                                bool canPresent = true);

}  // namespace rs::ui

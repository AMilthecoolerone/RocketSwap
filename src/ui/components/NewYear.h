#pragma once

#include "app/NewYear.h"
#include <imgui.h>
#include <imgui_internal.h>

namespace rs::ui {

struct PageContext;

inline constexpr float kNewYearBannerHeight = 96.0f;
inline constexpr double kNewYearShowSeconds = 20.0;

// Forbidden Temple at night with the countdown to local midnight. showStart is the
// ImGui time the midnight fireworks began, or a negative value if they have not.
// Returns the button the player clicked, if any.
enum class NewYearBannerAction { None, Branding, Event };
NewYearBannerAction DrawNewYearBanner(const ImRect& bounds, app::NewYear date, double showStart,
                       bool holidayEvent, PageContext& context);

}  // namespace rs::ui

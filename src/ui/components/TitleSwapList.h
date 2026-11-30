#pragma once
#include "backend/Types.h"
#include <imgui_internal.h>
#include <string>
#include <vector>
namespace rs::ui {
// Returns the source ID of a clicked Restore action.
std::string TitleSwapList(const ImRect& bounds, const std::vector<backend::PreparedTitleSwap>& titles);
}

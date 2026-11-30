#pragma once

#include <imgui.h>
#include <imgui_internal.h>

namespace rs::ui {

float PaginationHeight();

// Range summary on the left, page controls centered.
// `page` is zero-based. Returns true when the page changed.
bool Pagination(const char* id, const ImRect& bounds, int& page, int pageSize, int totalItems,
                const char* noun = "items");

}  // namespace rs::ui

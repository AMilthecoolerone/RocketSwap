#pragma once
#include <imgui.h>
#include <imgui_internal.h>

#include "app/CratesAnnouncement.h"
#include "ui/pages/Page.h"

namespace rs::ui {

void OpenCratesWebsite();
// Set while the Secret Santa crate is open, null the rest of the year.
const char* EventCrateNote();
// The Rocket Swap crates side by side, with the event crate in the middle while it is open.
void DrawCrateRow(const ImRect& bounds, PageContext& context);
bool DrawCratesModal(app::CratesAnnouncement& announcement, PageContext& context, bool canPresent = true);

}  // namespace rs::ui

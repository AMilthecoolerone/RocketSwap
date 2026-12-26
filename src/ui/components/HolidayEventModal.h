#pragma once

#include <imgui.h>
#include <imgui_internal.h>

#include "app/HolidayEvent.h"
#include "ui/pages/Page.h"

namespace rs::ui {

// Wording and pictures that differ between Christmas and New Year branding.
struct BrandingText {
    const char* name;
    const char* dates;
    const char* intro;
    const char* introOnly;
    const char* introAndLobby;
    const char* settings;
    const char* introTile;
    const char* lobbyTile;
    const char* arenaId;
    const char* arena;
    const char* picture;
};
const BrandingText& TextFor(app::BrandingSeason season);

void ApplyBrandingChoice(app::BrandingSeason season, app::BrandingMode mode, PageContext& context,
                         bool markPromptSeen = false);
void DrawHolidayEventBanner(const ImRect& bounds, app::HolidayEvent& event,
                            app::BrandingPrompt& brandingPrompt, PageContext& context);
bool DrawHolidayEventModal(app::HolidayEvent& event, PageContext& context, bool canPresent = true);
bool DrawBrandingModal(app::BrandingPrompt& prompt, PageContext& context, bool canPresent = true);

}  // namespace rs::ui

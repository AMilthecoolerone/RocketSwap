// Application shell.
//
// Owns the window chrome, the sidebar, the page host and the notification
// layer. Everything the user sees is composed here; the pages themselves only
// know about the rectangle they were given.
#pragma once

#include <array>
#include <memory>
#include <string>

#include <imgui.h>
#include <imgui_internal.h>

#include "app/AppState.h"
#include "app/CratesAnnouncement.h"
#include "app/DonationReminder.h"
#include "app/HolidayEvent.h"
#include "app/platform/TextureStore.h"
#include "app/platform/Win32Window.h"
#include "backend/Services.h"
#include "ui/pages/Page.h"

namespace rs::platform {
class D3D11Renderer;
}

namespace rs::ui {

class Shell {
public:
    Shell();
    ~Shell();

    void Initialize(const backend::ServiceHub& services, app::AppState* state,
                    platform::TextureStore* textures, platform::Win32Window* window,
                    std::string assetsDir, platform::D3D11Renderer* renderer = nullptr);

    // Builds one frame of interface. Call between ImGui::NewFrame and Render.
    void Draw();
    void Shutdown();

private:
    void DrawWindowChrome(const ImRect& bounds);
    void DrawPage(const ImRect& bounds);

    app::DonationReminder donationReminder_;
    app::HolidayEvent holidayEvent_;
    app::BrandingPrompt brandingPrompt_;
    app::CratesAnnouncement cratesAnnouncement_;
    double newYearShowStart_ = -1.0;
    const wchar_t* lastWindowIcon_ = nullptr;
    void DrawFeatureSearch(const ImRect& bar);
    std::string featureQuery_;
    int featureSelection_ = 0;
    PageContext context_;
    platform::Win32Window* window_ = nullptr;
    std::array<std::unique_ptr<IPage>, static_cast<size_t>(app::PageId::COUNT_)> pages_;
};

}  // namespace rs::ui

// Page contract.
//
// A page receives the content rectangle and a context holding the backend
// interfaces, the shared application state and the texture store. Pages never
// own state and never touch the platform layer directly.
#pragma once

#include <imgui.h>
#include <imgui_internal.h>

#include <string>

#include "app/AppState.h"
#include "app/platform/TextureStore.h"
#include "backend/Services.h"

namespace rs::platform {
class D3D11Renderer;
}

namespace rs::ui {

struct PageContext {
    backend::ServiceHub services;
    app::AppState* state = nullptr;
    platform::TextureStore* textures = nullptr;
    platform::D3D11Renderer* renderer = nullptr;
    std::string assetsDir;
    // One-frame destination within the page, supplied by global search.
    int requestedSection = -1;

    // Resolves a path relative to the assets root, e.g. "images/logo.png".
    platform::Texture Image(const std::string& relativePath) const;
};

class IPage {
public:
    virtual ~IPage() = default;
    virtual void Draw(const ImRect& content, PageContext& context) = 0;
};

// Shared helpers used by more than one page.

// Standard page padding applied to the shell's content rectangle.
// `maxWidth` of 0 uses the reading measure; grid pages pass
// theme::M().pageWideMaxWidth.
ImRect PageContentRect(const ImRect& content, float maxWidth = 0.0f);

// Call immediately after BeginScrollArea. Returns a very tall, padded and
// width-limited column anchored at the current scroll position, which pages
// then slice from the top down.
ImRect PageColumn(float availableWidth, float maxWidth = 0.0f);
ImRect MiscToolColumn(float availableWidth);

// Bottom padding reserved under the last element of a scrolling page.
float PageBottomPadding();

// A labelled statistic block: overline, value, optional delta.
void StatBlock(const ImRect& bounds, const char* label, const char* value,
               const char* detail = nullptr, int trend = 0);

}  // namespace rs::ui

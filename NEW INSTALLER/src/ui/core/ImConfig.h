// Project-wide Dear ImGui configuration.
//
// Wired in through the IMGUI_USER_CONFIG compile definition so that
// third_party/imgui stays an unmodified upstream checkout.
#pragma once

// IMGUI_DEFINE_MATH_OPERATORS is set on the command line by CMake so that both
// the imgui target and the application agree on it before any header is read.

// The shell owns its own window chrome and never shows an ImGui demo window,
// file dialog or debug tool, so the stock demo/metrics code is dead weight.
#define IMGUI_DISABLE_DEMO_WINDOWS

// Keep the .ini persistence out of the user's working directory; window
// layout is fully driven by our own state, not by ImGui.
#define IMGUI_DISABLE_WIN32_DEFAULT_IME_FUNCTIONS 0

// Debug builds keep the asserts; release builds must never pop a message box.
#ifndef RS_DEBUG
#define IM_ASSERT(_EXPR) ((void)(_EXPR))
#endif

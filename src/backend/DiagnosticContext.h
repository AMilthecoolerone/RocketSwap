#pragma once

#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "app/DiagnosticReporting.h"
#include "backend/InstallCheck.h"

namespace rs::backend {

// The game folder last shown in the app. Call from the UI thread whenever the
// game status is read; the reporter's threads only read the saved copy.
void SetDiagnosticGameRoot(const std::string& installPathUtf8);

// Cheap state at the moment of an error: launcher, enabled features (fixed
// names), RocketSwap recovery sessions still pending.
app::DiagnosticContext DiagnosticContextAtError();

// File checks run once per report on the reporting thread, cached for ten
// minutes: game version and executable fingerprint, helper fingerprints, and
// the installed helpers compared with RocketSwap's own recovery archive.
app::DiagnosticContext DiagnosticContextBeforeSend();

// Registers both with the reporter.
void InstallDiagnosticContextProviders();

}  // namespace rs::backend

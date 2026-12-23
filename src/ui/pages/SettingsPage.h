#pragma once

#include "app/DiagnosticReporting.h"
#include "ui/pages/Page.h"
#include <vector>
#include <string>
#include <future>

namespace rs::ui {

class SettingsPage final : public IPage {
public:
    void Draw(const ImRect& content, PageContext& context) override;

private:
    app::uninstall::Plan uninstallPlan_;
    bool showUninstall_ = false;
    bool fullRemoval_ = false;
    void DrawUninstall(PageContext& context);
    unsigned long long joyToKeyCheckAt_ = 0;
    bool repairing_=false;
    std::future<std::pair<bool,std::string>> repairTask_;
    std::string repairStatus_;
    bool fixingItems_ = false;
    std::string itemsFixStatus_;
    std::vector<app::SavedDiagnosticReport> reports_;
    unsigned long long reportsRefreshAt_ = 0;
    struct InstallationResult { std::string name, detail; bool good; };
    std::vector<InstallationResult> installationResults_;
    void DrawSettings(ImRect& area, PageContext& context);
    void DrawHealth(ImRect& area, PageContext& context);
    void DrawLanguageSettings(ImRect& area, PageContext& context);
    void DrawBackgrounds(ImRect& area, PageContext& context);
    void DrawPresets(ImRect& area, PageContext& context);
    void DrawFolderSetup(PageContext& context);
    void DrawAbout(ImRect& area, PageContext& context);
    void DrawErrorReports(ImRect& area);
};

}  // namespace rs::ui

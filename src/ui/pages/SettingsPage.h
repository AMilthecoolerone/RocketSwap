#pragma once

#include "app/DiagnosticReporting.h"
#include "ui/pages/Page.h"
#include <vector>
#include <string>
#include <future>
#include <memory>
#include <mutex>

namespace rs::ui {

class SettingsPage final : public IPage {
public:
    ~SettingsPage() override;
    void Draw(const ImRect& content, PageContext& context) override;

private:
    enum class RepairStepStatus { Pending, Running, Passed, Failed };
    struct RepairStepData {
        std::string name;
        std::string detail;
        RepairStepStatus status = RepairStepStatus::Pending;
        bool fixed = false;
        float progress = 0.0f;
    };
    struct RepairStepAnim {
        float reveal = 0.0f;
        float progress = 0.0f;
        float check = 0.0f;
    };
    struct GuidedRepairShared {
        std::mutex mutex;
        std::vector<RepairStepData> steps;
        bool finished = false;
        bool allOk = true;
        int fixedCount = 0;
        std::string summary;
    };

    unsigned long long joyToKeyCheckAt_ = 0;
    bool repairing_=false;
    std::future<std::pair<bool,std::string>> repairTask_;
    std::string repairStatus_;
    bool fixingItems_ = false;
    std::string itemsFixStatus_;

    std::future<void> guidedRepairTask_;
    std::shared_ptr<GuidedRepairShared> guidedRepair_;
    std::vector<RepairStepAnim> repairAnims_;
    bool repairDropdownOpen_ = false;
    bool guidedRepairToastSent_ = false;
    int repairVisibleSteps_ = 0;
    float repairDropdownHeight_ = 0.0f;

    std::vector<app::SavedDiagnosticReport> reports_;
    unsigned long long reportsRefreshAt_ = 0;
    struct InstallationResult { std::string name, detail; bool good; };
    std::vector<InstallationResult> installationResults_;
    void StartGuidedRepair(PageContext& context);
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

#pragma once

#include <future>
#include <filesystem>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>
#include "ui/pages/Page.h"

namespace rs::ui {
class PresetsPage final : public IPage {
public:
    void Draw(const ImRect& content, PageContext& context) override;
private:
    struct Entry {
        int productId = 0;
        int paintId = 0;
        std::string target;
        std::string donor;
        std::string paint;
        std::string label;
    };
    int selectedKind_ = 2;
    std::string carCode_, carCodeError_;
    std::string carPresetName_ = "My car preset", carPresetCreator_;
    nlohmann::json carPreview_;
    nlohmann::json carLibrary_ = nlohmann::json::array();
    bool carLibraryWritable_ = true;
    bool SaveCarLibrary(const nlohmann::json& entries);
    bool RememberCarDesign(const nlohmann::json& preset);
    std::future<std::pair<nlohmann::json,std::string>> carTask_;
    int carJob_ = 0;
    bool carStateLoaded_ = false;
    nlohmann::json garageSlots_ = nlohmann::json::object();
    int garageTarget_ = -1;
    int garageExportTarget_ = -1;
    bool garageReplaceConfirmed_ = false;
    int carSelected_ = -1, carTeam_ = 0;
    int carDialogRequest_ = 0, carCloseDialog_ = 0;
    std::string carSearch_, garageName_, garageError_;
    void DrawCarCodes(ImRect& area, PageContext& context);
    std::string search_;
    int importedCategory_ = -1;
    std::string previewName_;
    std::filesystem::path previewSourcePath_;
    std::vector<Entry> preview_;
    std::string previewError_;
    std::size_t previewUnavailable_ = 0;
    bool closePreviewRequested_ = false;
    std::future<std::pair<int, std::string>> importTask_;
    bool importing_ = false;
    bool PreparePreview(const std::filesystem::path& path, int expectedKind,
                        PageContext& context);
};
}  // namespace rs::ui

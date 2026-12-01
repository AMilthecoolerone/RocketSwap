#pragma once

#include <cstdint>
#include <filesystem>
#include <future>
#include <string>
#include <vector>

#include "ui/pages/Page.h"

namespace rs::ui {

class CustomTexturesPage final : public IPage {
public:
    static bool RestoreSessionTextures(const std::filesystem::path& assets, const std::string& installPath);
    void Draw(const ImRect& content, PageContext& context) override;

private:
    struct Pack {
        std::string name;
        int category = 0;
        std::string manifest;
        std::string equipTarget;
    };

    void Refresh();
    void Upload(const PageContext& context);
    void Start(const Pack& pack, bool restore, const PageContext& context);
    void Remove(const Pack& pack, bool categoryApplied, const PageContext& context);
    bool Rename(const Pack& pack, const std::string& newName);

    bool loaded_ = false;
    uint64_t libraryRevision_ = 0;
    int category_ = 0;
    std::vector<Pack> packs_;
    std::future<std::pair<bool, std::string>> task_;
    bool working_ = false;
    bool importing_ = false;
    bool removing_ = false;
    bool restoring_ = false;
    std::filesystem::path pendingRemoval_;
    std::string workingName_;
    int pendingDecalProductId_ = 0;
    std::string pendingDecalEquipTarget_;
    std::string renamingManifest_;
    std::string renameValue_;
    std::string previewManifest_;
    std::string previewIssue_;
    std::vector<std::pair<std::string, std::string>> previewFields_;

};

}  // namespace rs::ui

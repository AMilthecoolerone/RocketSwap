#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <future>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "backend/AlphaConsoleCatalog.h"
#include "ui/pages/Page.h"

namespace rs::ui {

class CustomTexturesPage final : public IPage {
public:
    struct PreviewQueue;
    static bool RestoreSessionTextures(const std::filesystem::path& assets, const std::string& installPath);
    // Repairs a custom decal applied on top of Underglow's session (which made
    // launches stop with RS-R02). Returns false when there was nothing to repair.
    static std::pair<bool, std::string> SettleDecalUnderUnderglow(
        const std::filesystem::path& assets, const std::string& installPath);
    static constexpr const char* kDecalNotReapplied =
        "Underglow was repaired, but this custom decal could not be applied again: ";
    // True while a custom decal is applied to the game files.
    static bool CustomDecalApplied();
    void Draw(const ImRect& content, PageContext& context) override;

private:
    struct Pack {
        std::string name;
        int category = 0;
        std::string manifest;
        std::string equipTarget;
        std::string alphaconsoleId;  // set for packs downloaded from AlphaConsole
        std::string author;          // AlphaConsole creator, when known
        std::string image;           // absolute path of the main texture, for the card
    };

    void Refresh();
    void Upload(const PageContext& context);
    void Start(const Pack& pack, bool restore, const PageContext& context);
    void Remove(const Pack& pack, bool categoryApplied, const PageContext& context);
    bool Rename(const Pack& pack, const std::string& newName);
    void DrawGrid(ImRect& area, float width, PageContext& context,
                  const std::string& activeName, bool hasRecord);
    void DownloadAlphaConsole(const backend::alphaconsole::Item& item);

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

    // AlphaConsole catalog shown in the grid.
    bool catalogLoaded_ = false;
    std::vector<backend::alphaconsole::Item> catalog_;
    std::string catalogSearch_;
    int catalogSort_ = 0;
    int catalogPage_ = 0;
    std::string downloadingId_;
    std::shared_ptr<std::atomic<float>> downloadProgress_ =
        std::make_shared<std::atomic<float>>(-1.0f);
    std::map<std::string, int> variantChoice_;
    std::shared_ptr<PreviewQueue> previews_;

};

}  // namespace rs::ui

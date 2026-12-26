#include "ui/pages/PresetsPage.h"
#include "ui/pages/PresetImport.h"
#include "backend/CarPreset.h"
#include "backend/CarPresetCode.h"
#include "backend/CarPresetLibrary.h"
#include "backend/BakkesPresetCode.h"
#include "ui/PublicError.h"
#include "ui/components/Checkbox.h"
#include <shellapi.h>

#include <windows.h>
#include <commdlg.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#include <nlohmann/json.hpp>

#include "ui/components/Button.h"
#include "ui/components/Dropdown.h"
#include "ui/components/Modal.h"
#include "ui/components/PageHeader.h"
#include "ui/components/Panel.h"
#include "ui/components/SearchField.h"
#include "ui/components/Toast.h"
#include "ui/components/Tabs.h"
#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/core/ScrollArea.h"
#include "ui/core/Widget.h"
#include "ui/theme/Theme.h"
#include "ui/theme/Typography.h"

namespace rs::ui {
namespace {
constexpr std::size_t kMaxEntries = 10000;
constexpr std::uintmax_t kMaxJsonBytes = 4 * 1024 * 1024;

std::string TrimName(const std::string& name) {
    const auto first = name.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    const auto last = name.find_last_not_of(" \t\r\n");
    return name.substr(first, last - first + 1);
}

std::wstring Wide(const std::string& text) {
    if (text.empty()) return {};
    const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
                                           text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (length <= 0) return {};
    std::wstring result(static_cast<std::size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                        static_cast<int>(text.size()), result.data(), length);
    return result;
}

std::wstring SaveJsonDialog(const std::string& presetName) {
    std::wstring suggested = Wide(presetName);
    for (wchar_t& ch : suggested)
        if (ch < 32 || std::wstring_view(L"<>:\"/\\|?*").find(ch) != std::wstring_view::npos)
            ch = L'_';
    if (suggested.empty()) suggested = L"RocketSwap preset";
    wchar_t file[32768]{};
    const std::wstring filename = suggested + L".json";
    wcsncpy_s(file, filename.c_str(), _TRUNCATE);
    OPENFILENAMEW dialog{sizeof(dialog)};
    dialog.hwndOwner = GetActiveWindow();
    dialog.lpstrFile = file;
    dialog.nMaxFile = static_cast<DWORD>(std::size(file));
    dialog.lpstrFilter = L"RocketSwap item preset (*.json)\0*.json\0\0";
    dialog.lpstrDefExt = L"json";
    dialog.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    return GetSaveFileNameW(&dialog) ? file : L"";
}

std::wstring OpenJsonDialog() {
    wchar_t file[32768]{};
    OPENFILENAMEW dialog{sizeof(dialog)};
    dialog.hwndOwner = GetActiveWindow();
    dialog.lpstrFile = file;
    dialog.nMaxFile = static_cast<DWORD>(std::size(file));
    dialog.lpstrFilter = L"RocketSwap item preset (*.json)\0*.json\0\0";
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    return GetOpenFileNameW(&dialog) ? file : L"";
}

bool WriteJson(const std::filesystem::path& path, const nlohmann::json& doc,
               std::string& error) {
    const std::string body = doc.dump(2);
    if (body.size() > kMaxJsonBytes) {
        error = "The preset is too large to export."; return false;
    }
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) { error = "Could not create the JSON file."; return false; }
    output.write(body.data(), static_cast<std::streamsize>(body.size()));
    output.close();
    if (!output) { error = "Could not finish the JSON file."; return false; }
    return true;
}

bool ReadJson(const std::filesystem::path& path, nlohmann::json& doc,
              std::string& error) {
    try {
        if (std::filesystem::file_size(path) > kMaxJsonBytes) {
            error = "The preset file is too large."; return false;
        }
        std::ifstream input(path, std::ios::binary);
        if (!input) { error = "Could not open the JSON file."; return false; }
        input >> doc;
        if (!doc.is_object() || doc.value("app", std::string{}) != "RocketSwap" ||
            doc.value("format", 0) != 3 || !doc.contains("items") ||
            !doc["items"].is_array() || doc["items"].size() > kMaxEntries ||
            TrimName(doc.value("name", std::string{})).empty()) {
            error = "This item preset format is not supported."; return false;
        }
    } catch (...) { error = "The preset data is damaged."; return false; }
    return true;
}

std::filesystem::path LibraryRoot() {
    wchar_t local[MAX_PATH]{};
    return GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH)
        ? std::filesystem::path(local) / L"RocketSwapRS" / L"presets"
        : std::filesystem::path{};
}

bool SaveLibraryCopy(const nlohmann::json& doc, std::string& error) {
    const auto root = LibraryRoot();
    if (root.empty()) { error = "Local preset storage is unavailable."; return false; }
    std::error_code ec;
    std::filesystem::create_directories(root, ec);
    if (ec) { error = "Could not create local preset storage."; return false; }
    std::wstring name = Wide(doc.value("name", std::string{}));
    for (wchar_t& ch : name)
        if (ch < 32 || std::wstring_view(L"<>:\"/\\|?*").find(ch) != std::wstring_view::npos)
            ch = L'_';
    if (name.empty()) name = L"Preset";
    const std::wstring prefix = doc.value("kind", std::string{}) == "spawned"
        ? L"spawned-" : L"swapped-";
    for (int index = 0; index < 10000; ++index) {
        const std::wstring suffix = index == 0 ? L"" : L"-" + std::to_wstring(index + 1);
        const auto file = root / (prefix + name + suffix + L".json");
        if (!std::filesystem::exists(file, ec)) return WriteJson(file, doc, error);
        if (ec) break;
    }
    error = "Could not choose a local preset filename.";
    return false;
}

struct SavedPreset {
    std::filesystem::path path;
    std::string name;
    int kind = 0;
    std::size_t count = 0;
};

std::vector<SavedPreset> SavedPresets() {
    std::vector<SavedPreset> result;
    const auto root = LibraryRoot();
    std::error_code ec;
    if (root.empty() || !std::filesystem::is_directory(root, ec)) return result;
    for (std::filesystem::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec) || it->path().extension() != L".json") continue;
        nlohmann::json doc;
        std::string error;
        if (!ReadJson(it->path(), doc, error)) continue;
        const std::string kind = doc.value("kind", std::string{});
        if (kind != "spawned" && kind != "swapped") continue;
        result.push_back({it->path(), doc.value("name", std::string{}),
                          kind == "spawned" ? 0 : 1, doc["items"].size()});
    }
    std::sort(result.begin(), result.end(), [](const SavedPreset& a, const SavedPreset& b) {
        return a.name < b.name;
    });
    return result;
}

const backend::Item* FindProduct(PageContext& context, int productId) {
    for (const auto& item : context.services.items->All())
        if (item.productId == productId) return &item;
    return nullptr;
}

const backend::Item* FindName(PageContext& context, const std::string& name) {
    for (const auto& item : context.services.items->All())
        if (item.name == name) return &item;
    return nullptr;
}

const backend::Paint* PaintByName(PageContext& context, const std::string& name) {
    for (const auto& paint : context.services.items->Paints())
        if (paint.id == name || paint.name == name) return &paint;
    return nullptr;
}

nlohmann::json CurrentPreset(PageContext& context, int kind, const std::string& name) {
    nlohmann::json doc = {{"app", "RocketSwap"}, {"format", 3}, {"name", name},
        {"kind", kind == 0 ? "spawned" : "swapped"}, {"items", nlohmann::json::array()}};
    if (kind == 0) {
        std::unordered_set<int> catalogProducts;
        for (const auto& item : context.services.items->All())
            if (item.productId > 0) catalogProducts.insert(item.productId);
        std::unordered_set<unsigned long long> seen;
        for (const auto& spawned : context.services.loadouts->SpawnedItems()) {
            if (spawned.productId == 3036 || !catalogProducts.contains(spawned.productId)) continue;
            const auto key = (static_cast<unsigned long long>(static_cast<unsigned int>(spawned.productId)) << 8) |
                             static_cast<unsigned int>(spawned.paintId);
            if (seen.insert(key).second)
                doc["items"].push_back({{"productId", spawned.productId}, {"paintId", spawned.paintId}});
        }
    } else {
        for (const auto& swap : context.services.swaps->Active())
            doc["items"].push_back({{"target", swap.targetName}, {"donor", swap.donorName},
                                     {"paint", swap.paint}});
    }
    return doc;
}
}  // namespace

bool PresetsPage::PreparePreview(const std::filesystem::path& path, int expectedKind,
                                 PageContext& context) {
    preview_.clear(); previewName_.clear(); previewSourcePath_.clear();
    importedCategory_ = -1; previewError_.clear();
    previewUnavailable_ = 0;
    nlohmann::json incoming;
    if (!ReadJson(path, incoming, previewError_)) return false;
    try {
        const std::string fileKind = incoming.at("kind").get<std::string>();
        importedCategory_ = fileKind == "spawned" ? 0 : fileKind == "swapped" ? 1 : -1;
        previewName_ = TrimName(incoming.at("name").get<std::string>());
    } catch (...) { previewError_ = "This preset type is not supported."; }
    if (importedCategory_ != expectedKind)
        previewError_ = "This file belongs to the other item section.";
    std::unordered_map<std::string, const backend::Item*> names;
    for (const auto& catalogItem : context.services.items->All()) {
        names.try_emplace(catalogItem.name, &catalogItem);
    }
    if (previewError_.empty() && expectedKind == 0) {
        try {
            for (const auto& resolved : ResolveSpawnPreset(incoming["items"],
                    context.services.items->All(), context.services.items->SpawnPaints(),
                    previewUnavailable_)) {
                Entry item;
                item.productId = resolved.item->productId;
                item.paintId = resolved.paint->gameId;
                item.label = resolved.item->name;
                if (item.paintId > 0) item.label += " - " + resolved.paint->name;
                preview_.push_back(std::move(item));
            }
        } catch (...) { previewError_ = "The preset has an invalid item."; }
    }
    if (expectedKind == 1) for (const auto& saved : incoming["items"]) {
        if (!previewError_.empty()) break;
        if (!saved.is_object()) { previewError_ = "The preset has an invalid item."; break; }
        Entry item;
        try {
            {
                item.target = saved.at("target").get<std::string>();
                item.donor = saved.at("donor").get<std::string>();
                item.paint = saved.at("paint").get<std::string>();
                const auto targetFound = names.find(item.target);
                const auto donorFound = names.find(item.donor);
                const auto* target = targetFound == names.end() ? nullptr : targetFound->second;
                const auto* donor = donorFound == names.end() ? nullptr : donorFound->second;
                const auto* paint = PaintByName(context, item.paint);
                if (!target || !donor || !paint || target->category != donor->category) {
                    previewError_ = "The preset contains an unavailable or mismatched swap."; break;
                }
                item.label = item.target + " -> " + item.donor;
                if (!paint->none) item.label += " - " + paint->name;
            }
        } catch (...) { previewError_ = "The preset has an invalid item."; break; }
        preview_.push_back(std::move(item));
    }
    if (!previewError_.empty() || preview_.empty()) {
        if (previewError_.empty()) previewError_ = previewUnavailable_ > 0
            ? "None of this preset's items or paints are available in your catalogue."
            : "This preset has no items to import.";
        preview_.clear(); previewName_.clear(); importedCategory_ = -1;
        return false;
    }
    previewSourcePath_ = path;
    return true;
}

void PresetsPage::Draw(const ImRect& content, PageContext& context) {
    const auto& m = theme::M();
    const auto& c = theme::C();
    const float scale = theme::Active().scale();
    ImRect viewport = PageContentRect(content, m.pageMaxWidth);
    ImGui::SetCursorScreenPos(viewport.Min);
    if (!BeginScrollArea("##itemPresetsScroll", viewport.GetSize())) {
        EndScrollArea(); return;
    }
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    auto* dl = ImGui::GetWindowDrawList();
    ImRect area(origin.x, origin.y, origin.x + viewport.GetWidth() - m.xl,
                origin.y + 1.0e5f);
    PageHeader(TakeTop(area, PageHeaderHeight("Share a car design, or save and import your items and swaps.", area.GetWidth())), "Presets", "Share a car design, or save and import your items and swaps.");
    SkipTop(area, m.xl);

    if (importing_ && importTask_.valid() &&
        importTask_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        auto result = importTask_.get();
        importing_ = false;
        if (result.second.empty()) {
            if (!previewSourcePath_.empty() && previewSourcePath_.parent_path() != LibraryRoot()) {
                nlohmann::json importedDoc;
                std::string libraryError;
                if (ReadJson(previewSourcePath_, importedDoc, libraryError) &&
                    !SaveLibraryCopy(importedDoc, libraryError))
                    PushToast(ToastTone::Error, "Local save failed", libraryError.c_str());
            }
            closePreviewRequested_ = true;
            const std::string message = std::to_string(result.first) + " items applied." +
                (previewUnavailable_ ? " " + std::to_string(previewUnavailable_) +
                    " unavailable entries skipped." : "");
            PushToast(previewUnavailable_ ? ToastTone::Warning : ToastTone::Success,
                      "Preset imported", message.c_str());
        } else {
            const std::string message=std::to_string(result.first)+" applied before: "+result.second;
            PushToast(ToastTone::Error, "Import stopped", message.c_str());
        }
    }

    const float bh = ButtonHeight(ButtonSize::Medium);
    if (context.requestedSection >= 0) selectedKind_ = context.requestedSection;
    Tabs("##presetKind", TakeTop(area, TabsHeight()), {{"Spawned items", -1}, {"Item swaps", -1}, {"Preset codes", -1}}, selectedKind_);
    SkipTop(area,m.lg);
    if(selectedKind_==2) { DrawCarCodes(area,context);EndScrollArea();return; }
    {
        const int kind = selectedKind_;
        nlohmann::json doc = CurrentPreset(context, kind, "");
        const std::size_t itemCount=doc["items"].size();
        const std::string heading=std::to_string(itemCount)+(kind==0?(itemCount==1?" spawned item":" spawned items"):(itemCount==1?" item swap":" item swaps"));
        ImRect panel=TakeTop(area,std::round(86.0f*scale));Surface(panel);
        ImRect body=Inset(panel,m.xl,m.lg);
        ButtonOptions exportButton;exportButton.variant=ButtonVariant::Primary;
        exportButton.disabled=doc["items"].empty() || doc["items"].size()>kMaxEntries || importing_;
        ButtonOptions importButton;importButton.variant=ButtonVariant::Secondary;importButton.disabled=importing_;
        const float exportWidth=ButtonWidth("Export presets",exportButton),importWidth=ButtonWidth("Import preset",importButton);
        ImRect buttons=TakeRight(body,exportWidth+m.md+importWidth);body.Max.x-=m.lg;
        buttons.Min.y=panel.GetCenter().y-bh*.5f;buttons.Max.y=buttons.Min.y+bh;
        draw::TextIn(dl,type::Role::BodyStrong,TakeTop(body,type::LineHeight(type::Role::BodyStrong)),c.textPrimary,heading.c_str());
        SkipTop(body,m.xs);
        draw::TextIn(dl,type::Role::Secondary,TakeTop(body,type::LineHeight(type::Role::Secondary)),c.textSecondary,"Export these items with an automatic filename.");
        if(Button(kind==0?"##saveSpawnedPreset":"##saveSwappedPreset",ImRect(buttons.Min.x,buttons.Min.y,buttons.Min.x+exportWidth,buttons.Max.y),"Export presets",exportButton)) {
            SYSTEMTIME now{};GetLocalTime(&now);
            char stamp[40];std::snprintf(stamp,sizeof(stamp),"%04u-%02u-%02u %02u-%02u-%02u",now.wYear,now.wMonth,now.wDay,now.wHour,now.wMinute,now.wSecond);
            doc["name"]=std::string(kind==0?"Spawned preset ":"Swap preset ")+stamp;
            std::string error;
            const auto path=SaveJsonDialog(doc["name"].get<std::string>());
            if(!path.empty()) {
                auto extension=std::filesystem::path(path).extension().wstring();
                std::transform(extension.begin(),extension.end(),extension.begin(),[](wchar_t ch){return static_cast<wchar_t>(std::towlower(ch));});
                if(extension!=L".json")PushToast(ToastTone::Error,"Export failed","Choose a .json filename.");
                else if(WriteJson(path,doc,error))PushToast(ToastTone::Success,"Preset exported","Your preset file is ready to share.");
                else PushToast(ToastTone::Error,"Export failed",error.c_str());
            }
        }
        if (Button(kind == 0 ? "##importSpawnedJson" : "##importSwappedJson",
                   ImRect(buttons.Min.x+exportWidth+m.md,buttons.Min.y,
                          buttons.Min.x+exportWidth+m.md+importWidth,buttons.Max.y),
                   "Import preset", importButton)) {
            const auto path = OpenJsonDialog();
            if (!path.empty()) {
                if (PreparePreview(path, kind, context)) OpenModal("##presetPreview");
                else PushToast(ToastTone::Error, "Import failed", previewError_.c_str());
            }
        }
        SkipTop(area, m.lg);
    }

    const auto saved = SavedPresets();
    SkipTop(area, m.sm);
    SectionHeading(TakeTop(area, SectionHeadingHeight("Saved presets", nullptr, area.GetWidth()) + m.md),
                   "Saved presets", nullptr);
    SearchFieldOptions filter;filter.placeholder="Search saved presets";
    SearchField("##savedPresetSearch",TakeTop(area,SearchFieldHeight()),search_,filter);
    SkipTop(area,m.md);
    const auto matches=[&](const SavedPreset& preset){std::string name=preset.name,query=search_;std::transform(name.begin(),name.end(),name.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});std::transform(query.begin(),query.end(),query.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});return preset.kind==selectedKind_ && name.find(query)!=std::string::npos;};
    if (std::none_of(saved.begin(),saved.end(),matches)) {
        ImRect empty = TakeTop(area, std::round(72.0f * scale)); Surface(empty);
        draw::TextIn(dl, type::Role::Secondary, Inset(empty, m.lg, m.md), c.textSecondary,
                     "Imported presets appear here. Export your current items or import a preset file.",
                     draw::Align::Left);
    } else {
        for (const auto& preset : saved) {
            if(!matches(preset))continue;
            ImRect row = TakeTop(area, std::round(66.0f * scale)); Surface(row);
            ImRect inner = Inset(row, m.lg, m.md);
            ButtonOptions open; open.variant = ButtonVariant::Subtle; open.size = ButtonSize::Small;
            ButtonOptions share; share.variant = ButtonVariant::Primary; share.size = ButtonSize::Small;
            ButtonOptions remove; remove.variant = ButtonVariant::Danger; remove.size = ButtonSize::Small;
            remove.disabled = importing_;
            const float openWidth = ButtonWidth("Preview", open);
            const float shareWidth = ButtonWidth("Export", share);
            const float removeWidth = ButtonWidth("Delete", remove);
            ImRect controls = inner;
            controls.Min.y=inner.GetCenter().y-ButtonHeight(ButtonSize::Small)*.5f;
            controls.Max.y=controls.Min.y+ButtonHeight(ButtonSize::Small);
            const ImRect deleteBox = TakeRight(controls, removeWidth); controls.Max.x -= m.sm;
            const ImRect exportBox = TakeRight(controls, shareWidth); controls.Max.x -= m.sm;
            const ImRect previewBox = TakeRight(controls, openWidth);
            const float nameHeight = type::LineHeight(type::Role::BodyStrong);
            draw::TextIn(dl, type::Role::BodyStrong,
                         ImRect(inner.Min.x, inner.Min.y, controls.Max.x - m.md, inner.Min.y + nameHeight),
                         c.textPrimary, preset.name.c_str(), draw::Align::Left, false);
            const std::string detail = std::to_string(preset.count) +
                (preset.kind == 0 ? (preset.count == 1 ? " spawned item" : " spawned items")
                                  : (preset.count == 1 ? " item swap" : " item swaps"));
            draw::TextIn(dl, type::Role::Caption,
                         ImRect(inner.Min.x, inner.Min.y + nameHeight, controls.Max.x - m.md, inner.Max.y),
                         c.textSecondary, detail.c_str(), draw::Align::Left, false);
            const std::string key = preset.path.filename().string();
            if (Button(("##openSaved" + key).c_str(), previewBox, "Preview", open)) {
                if (PreparePreview(preset.path, preset.kind, context)) OpenModal("##presetPreview");
                else PushToast(ToastTone::Error, "Preview failed", previewError_.c_str());
            }
            if (Button(("##shareSaved" + key).c_str(), exportBox, "Export", share)) {
                const auto path = SaveJsonDialog(preset.name);
                if (!path.empty()) {
                    std::error_code ec;
                    auto extension = std::filesystem::path(path).extension().wstring();
                    std::transform(extension.begin(), extension.end(), extension.begin(),
                                   [](wchar_t ch) { return static_cast<wchar_t>(std::towlower(ch)); });
                    if (extension == L".json")
                        std::filesystem::copy_file(preset.path, path,
                            std::filesystem::copy_options::overwrite_existing, ec);
                    else ec = std::make_error_code(std::errc::invalid_argument);
                    if (ec) PushToast(ToastTone::Error, "Export failed",
                                      extension == L".json" ? ec.message().c_str() : "Choose a .json filename.");
                    else PushToast(ToastTone::Success, "Preset exported", "The JSON file is ready to share.");
                }
            }
            if (Button(("##deleteSaved" + key).c_str(), deleteBox, "Delete", remove)) {
                std::error_code ec;
                std::filesystem::remove(preset.path, ec);
                if (ec) PushToast(ToastTone::Error, "Delete failed", ec.message().c_str());
                else PushToast(ToastTone::Success, "Preset deleted", "Removed from RocketSwap's saved presets.");
            }
            SkipTop(area, m.sm);
        }
    }
    ReserveTo(area.Min.y + m.xl);

    const std::string modalTitle = "Preview: " + previewName_;
    const std::string modalDetail = std::to_string(preview_.size()) +
        (importedCategory_ == 0 ? " spawned items" : " item swaps") +
        (previewUnavailable_ ? ". " + std::to_string(previewUnavailable_) +
            " unavailable entries will be skipped." : "");
    ModalOptions previewOptions;
    previewOptions.title = modalTitle.c_str();
    previewOptions.description = modalDetail.c_str();
    const ImVec2 viewportSize = ImGui::GetMainViewport()->Size;
    previewOptions.width = std::min(std::round(500.0f * scale),
                                    viewportSize.x - std::round(32.0f * scale));
    previewOptions.showCloseButton = !importing_;
    previewOptions.closeOnEscape = !importing_;
    const float previewHeight = std::min(std::round(160.0f * scale),
        std::max(std::round(80.0f * scale), viewportSize.y - std::round(200.0f * scale)));
    const ModalFrame frame = BeginModal("##presetPreview", previewOptions,
                                        previewHeight, bh);
    if (frame.open) {
        if (closePreviewRequested_) {
            CloseModal();
            closePreviewRequested_ = false;
            preview_.clear(); previewName_.clear(); previewSourcePath_.clear();
            importedCategory_ = -1;
        } else {
            ImGui::SetCursorScreenPos(frame.body.Min);
            if (BeginScrollArea("##presetModalList", frame.body.GetSize())) {
                auto* listDraw = ImGui::GetWindowDrawList();
                ImRect cursor(ImGui::GetCursorScreenPos(),
                              ImVec2(frame.body.Max.x, ImGui::GetCursorScreenPos().y + 1.0e5f));
                for (const auto& item : preview_) {
                    ImRect itemRow = TakeTop(cursor, m.rowHeight);
                    if (itemRow.Max.y < frame.body.Min.y || itemRow.Min.y > frame.body.Max.y) continue;
                    const backend::Item* catalogItem = importedCategory_ == 0
                        ? FindProduct(context, item.productId) : FindName(context, item.donor);
                    const float artSize = std::min(std::round(34.0f * scale), itemRow.GetHeight() - m.sm);
                    ImRect art = LeftCenter(itemRow, ImVec2(artSize, artSize));
                    if (catalogItem) {
                        const auto texture = context.Image(catalogItem->iconPath);
                        if (texture.valid()) draw::ImageCover(listDraw, texture.id, texture.size, art, m.radiusSm);
                        else draw::Rect(listDraw, art, c.surfaceInset, m.radiusSm);
                    }
                    itemRow.Min.x = art.Max.x + m.md;
                    draw::TextIn(listDraw, type::Role::Body, itemRow, c.textPrimary,
                                 item.label.c_str(), draw::Align::Left, false);
                    if (&item != &preview_.back())
                        draw::HDivider(listDraw, itemRow.Min.x, itemRow.Max.x, itemRow.Max.y, c.borderSubtle);
                }
                ReserveSpace(ImVec2(frame.body.GetWidth(), m.rowHeight * preview_.size()));
            }
            EndScrollArea();
            ButtonOptions apply; apply.variant = ButtonVariant::Primary; apply.disabled = importing_;
            if (importedCategory_ == 1) {
                context.services.game->Refresh();
                apply.disabled = apply.disabled || context.services.game->Status().running;
            }
            ButtonOptions cancel; cancel.variant = ButtonVariant::Secondary; cancel.disabled = importing_;
            const char* applyLabel = importing_ ? "Importing..." : "Import preset";
            const float applyWidth = ButtonWidth(applyLabel, apply);
            const float cancelWidth = ButtonWidth("Cancel", cancel);
            ImRect footer = frame.footer;
            const ImRect cancelBox = TakeRight(footer, cancelWidth); footer.Max.x -= m.md;
            const ImRect applyBox = TakeRight(footer, applyWidth);
            if (Button("##cancelPresetPreview", cancelBox, "Cancel", cancel)) CloseModal();
            if (Button("##confirmPresetImport", applyBox, applyLabel, apply)) {
                const auto entries = preview_;
                const int kind = importedCategory_;
                auto* loadouts = context.services.loadouts;
                auto* swaps = context.services.swaps;
                auto* catalog = context.services.items;
                importing_ = true;
                importTask_ = std::async(std::launch::async,[entries,kind,loadouts,swaps,catalog]() {
                    std::unordered_map<int, const backend::Item*> products;
                    std::unordered_map<std::string, const backend::Item*> names;
                    for (const auto& item : catalog->All()) {
                        if (item.productId > 0) products.try_emplace(item.productId, &item);
                        names.try_emplace(item.name, &item);
                    }
                    if (kind == 0) {
                        std::vector<std::pair<backend::Item,int>> requested;
                        requested.reserve(entries.size());
                        for (const auto& entry : entries) {
                            const auto product = products.find(entry.productId);
                            if (product == products.end())
                                return std::make_pair(0, std::string("An item is no longer in the catalog."));
                            requested.emplace_back(*product->second, entry.paintId);
                        }
                        std::size_t added = 0, skipped = 0;
                        if (!loadouts->SpawnItemVariants(requested, added, skipped))
                            return std::make_pair(0, loadouts->LastError());
                        return std::make_pair(static_cast<int>(added), std::string{});
                    }
                    int applied = 0;
                    for (const auto& entry : entries) {
                        const auto target = names.find(entry.target);
                        const auto donor = names.find(entry.donor);
                        const backend::Paint* paint = nullptr;
                        for (const auto& candidate : catalog->Paints())
                            if (candidate.id == entry.paint || candidate.name == entry.paint) {
                                paint = &candidate; break;
                            }
                        if (target == names.end() || donor == names.end() || !paint ||
                            !swaps->Apply(*target->second,*donor->second,*paint))
                            return std::make_pair(applied, swaps->LastError().empty()
                                ? std::string("An item swap could not be imported.") : swaps->LastError());
                        ++applied;
                    }
                    return std::make_pair(applied, std::string{});
                });
            }
            if (importedCategory_ == 1 && apply.disabled && !importing_) {
                draw::TextIn(ImGui::GetWindowDrawList(), type::Role::Caption,
                    ImRect(frame.body.Min.x, frame.body.Max.y - type::LineHeight(type::Role::Caption),
                           frame.body.Max.x, frame.body.Max.y),
                    c.warning, "Close Rocket League before importing swaps.", draw::Align::Left);
            }
        }
    }
    EndModal(frame);
    EndScrollArea();
}
bool PresetsPage::SaveCarLibrary(const nlohmann::json& entries) {
    if(!carLibraryWritable_){PushToast(ToastTone::Error,"Preset library","Your saved library could not be read. It has been kept unchanged.");return false;}
    try{backend::SaveCarPresetLibrary(backend::CarPresetLibraryPath(),entries);carLibrary_=entries;return true;}
    catch(const std::exception& error){PushToast(ToastTone::Error,"Preset library",error.what());return false;}
}
bool PresetsPage::RememberCarDesign(const nlohmann::json& preset) {
    auto entries=carLibrary_;backend::RememberCarPreset(entries,preset);
    if(!SaveCarLibrary(entries))return false;
    for(size_t i=0;i<carLibrary_.size();++i)if(carLibrary_[i]["preset"]==preset){carSelected_=static_cast<int>(i);return true;}
    return false;
}
void PresetsPage::DrawCarCodes(ImRect& area,PageContext& context) {
    const auto& m=theme::M();const auto& c=theme::C();const float scale=theme::Active().scale();
    auto* dl=ImGui::GetWindowDrawList();const float bh=ButtonHeight(ButtonSize::Medium);
    constexpr const char* dialogs[]={"","##carCodeImport","##carDesignPreview","##carGarageSave","##carCodeExport"};
    const auto& all=context.services.items->All();const auto& paints=context.services.items->SpawnPaints();
    auto itemName=[&](int id,int paintId=0){
        const auto item=std::find_if(all.begin(),all.end(),[id](const backend::Item& i){return i.productId==id;});
        std::string value=item==all.end()?"None":item->name;
        for(const auto& paint:paints)if(paintId && paint.gameId==paintId){value=paint.name+" "+value;break;}
        return value;
    };
    auto bodyItem=[](const nlohmann::json& preset,int team){
        for(const auto& item:preset["teams"][team]["items"])if(item[0]==0)return std::make_pair(item[1].get<int>(),item[2].get<int>());
        return std::make_pair(0,0);
    };
    auto selectForSave=[&](int index){
        carSelected_=index;garageTarget_=-1;garageReplaceConfirmed_=false;garageError_.clear();
        const auto& entry=carLibrary_[index];garageName_=entry.value("slotName",entry["preset"].value("name",std::string{"Car preset"}));
        if(TrimName(garageName_).empty())garageName_="Car preset";
        carDialogRequest_=3;
    };
    if(!carStateLoaded_){carStateLoaded_=true;
        try{
            const auto path=backend::CarPresetLibraryPath();const bool first=!std::filesystem::exists(path);
            carLibrary_=backend::LoadCarPresetLibrary(path);
            if(first)try{std::ifstream in(path.parent_path()/L"car-preset-active.json");if(in){auto active=nlohmann::json::parse(in);backend::ValidateCarPreset(active.at("preset"));RememberCarDesign(active.at("preset"));}}catch(...){/* Optional legacy library migration. */}
        }catch(const std::exception& error){carLibraryWritable_=false;PushToast(ToastTone::Error,"Preset library",error.what());}
    }
    if(carJob_ && carTask_.valid() && carTask_.wait_for(std::chrono::seconds(0))==std::future_status::ready){
        const int completed=carJob_;carJob_=0;std::pair<nlohmann::json,std::string> result;
        try{result=carTask_.get();}catch(const std::exception& error){result.second=error.what();}catch(...){result.second="The preset operation could not finish. Please try again.";}
        if(!result.second.empty()){
            if(completed==4)carCodeError_=result.second;else garageError_=result.second;
            PushToast(ToastTone::Error,"Car preset",result.second);
        }else if(completed==3){
            garageSlots_=result.first;garageError_.clear();
            if(garageExportTarget_<0 || garageExportTarget_>=static_cast<int>(garageSlots_["slots"].size())){
                garageExportTarget_=garageSlots_["slots"].empty()?-1:0;
                for(const auto& slot:garageSlots_["slots"])if(slot.value("active",false))garageExportTarget_=slot.at("slot").get<int>();
                if(garageExportTarget_>=0)carPresetName_=garageSlots_["slots"][garageExportTarget_].value("name",std::string{"Car preset"});
            }
            if(garageTarget_>=static_cast<int>(garageSlots_["slots"].size()))garageTarget_=-1;
            garageReplaceConfirmed_=false;
        }else if(completed==4){
            try{
                carPreview_=backend::DecodeBakkesPreset(carCode_,result.first);backend::ValidateCarPresetCatalog(carPreview_,all);
                if(RememberCarDesign(carPreview_)){carSearch_.clear();carCodeError_.clear();carTeam_=0;carCloseDialog_=1;carDialogRequest_=2;}
            }catch(const std::exception& error){carCodeError_=error.what();}
        }else if(completed==1){
            try{
                result.first["name"]=TrimName(carPresetName_);result.first["creator"]=TrimName(carPresetCreator_);
                backend::ValidateCarPresetCatalog(result.first,all);const auto code=backend::EncodeCarPreset(result.first);
                RememberCarDesign(result.first);carSearch_.clear();ImGui::SetClipboardText(code.c_str());carCloseDialog_=4;
                PushToast(ToastTone::Success,"Code copied","Your preset code is ready to share.");
            }catch(const std::exception& error){garageError_=error.what();}
        }else{
            garageSlots_=result.first;garageReplaceConfirmed_=false;carCloseDialog_=3;garageError_.clear();
            PushToast(ToastTone::Success,"Preset saved","Saved to Preset "+std::to_string(result.first.at("importedSlot").get<int>()+1)+". Select it in Rocket League's Garage.");
        }
    }
    auto refreshGarage=[&]{
        garageError_.clear();carJob_=3;const auto assets=context.assetsDir;
        carTask_=std::async(std::launch::async,[assets]{return backend::ListGameCarPresets(std::filesystem::u8path(assets));});
    };
    const bool busy=carJob_!=0 || importing_,running=context.services.game->Status().running;
    const bool garageReady=garageSlots_.contains("slots") && garageSlots_["slots"].is_array() && garageError_.empty();
    const bool compact=area.GetWidth()<620.f*scale;
    ImRect panel=TakeTop(area,(compact?122.f:86.f)*scale);Surface(panel);auto inner=Inset(panel,m.xl,m.lg);
    ButtonOptions primary;primary.variant=ButtonVariant::Primary;primary.disabled=busy||!carLibraryWritable_;
    ButtonOptions secondary;secondary.variant=ButtonVariant::Secondary;secondary.disabled=busy;
    ImRect controls=compact?ImRect(inner.Min.x,inner.Max.y-bh,inner.Max.x,inner.Max.y):TakeRight(inner,ButtonWidth("Import code",primary)+ButtonWidth("Export code",secondary)+m.md);
    if(!compact){inner.Max.x-=m.lg;controls.Min.y=controls.GetCenter().y-bh*.5f;controls.Max.y=controls.Min.y+bh;}
    if(Button("##importCarCode",TakeLeft(controls,ButtonWidth("Import code",primary)),"Import code",primary)){carCode_.clear();carCodeError_.clear();carDialogRequest_=1;}
    controls.Min.x+=m.md;
    if(Button("##exportCarCode",TakeLeft(controls,ButtonWidth("Export code",secondary)),"Export code",secondary)){garageExportTarget_=-1;garageError_.clear();carDialogRequest_=4;refreshGarage();}
    const std::string summary=std::to_string(carLibrary_.size())+(carLibrary_.size()==1?" saved design":" saved designs");
    draw::TextIn(dl,type::Role::BodyStrong,TakeTop(inner,24.f*scale),c.textPrimary,summary.c_str());
    draw::TextIn(dl,type::Role::Caption,TakeTop(inner,22.f*scale),c.textSecondary,"Share a design or save it to an in-game preset.");
    SkipTop(area,m.lg);
    SectionHeading(TakeTop(area,SectionHeadingHeight("Saved presets",nullptr,area.GetWidth())+m.md),"Saved presets",nullptr);
    SearchFieldOptions filter;filter.placeholder="Search saved presets";filter.disabled=busy;
    SearchField("##savedCarSearch",TakeTop(area,SearchFieldHeight()),carSearch_,filter);SkipTop(area,m.md);
    bool found=false;
    auto lower=[](std::string value){std::transform(value.begin(),value.end(),value.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});return value;};
    for(size_t index=0;index<carLibrary_.size();++index){
        const auto& preset=carLibrary_[index]["preset"];const auto [bodyId,bodyPaint]=bodyItem(preset,0);
        const std::string name=preset.value("name",std::string{"Car preset"});
        const std::string detail=itemName(bodyId,bodyPaint)+(preset.value("creator",std::string{}).empty()?" · Both teams":" · "+preset["creator"].get<std::string>());
        if(lower(name+" "+detail).find(lower(carSearch_))==std::string::npos)continue;
        found=true;ImGui::PushID(static_cast<int>(index));
        ImRect row=TakeTop(area,(compact?112.f:74.f)*scale);Surface(row);auto content=Inset(row,m.lg,m.md);
        ButtonOptions open;open.variant=ButtonVariant::Subtle;open.size=ButtonSize::Small;open.disabled=busy;
        ButtonOptions copy=open;copy.variant=ButtonVariant::Secondary;
        ButtonOptions save=open;save.variant=ButtonVariant::Primary;
        const float actionWidth=ButtonWidth("Preview",open)+ButtonWidth("Copy code",copy)+ButtonWidth("Save to game",save)+m.sm*2;
        ImRect actions=compact?ImRect(content.Min.x,content.Max.y-ButtonHeight(ButtonSize::Small),content.Max.x,content.Max.y):TakeRight(content,actionWidth);
        if(!compact){content.Max.x-=m.lg;actions.Min.y=actions.GetCenter().y-ButtonHeight(ButtonSize::Small)*.5f;actions.Max.y=actions.Min.y+ButtonHeight(ButtonSize::Small);}
        if(Button("##previewCarDesign",TakeLeft(actions,ButtonWidth("Preview",open)),"Preview",open)){carSelected_=static_cast<int>(index);carTeam_=0;carDialogRequest_=2;}
        actions.Min.x+=m.sm;
        if(Button("##copyCarDesign",TakeLeft(actions,ButtonWidth("Copy code",copy)),"Copy code",copy)){const auto code=backend::EncodeCarPreset(preset);ImGui::SetClipboardText(code.c_str());PushToast(ToastTone::Success,"Code copied","Your preset code is ready to share.");}
        actions.Min.x+=m.sm;
        if(Button("##saveCarDesign",TakeLeft(actions,ButtonWidth("Save to game",save)),"Save to game",save)){selectForSave(static_cast<int>(index));refreshGarage();}
        ImRect art=TakeLeft(content,46.f*scale);art.Max.y=art.Min.y+46.f*scale;content.Min.x+=m.md;
        const auto item=std::find_if(all.begin(),all.end(),[bodyId](const backend::Item& i){return i.productId==bodyId;});
        if(item!=all.end()){const auto image=context.Image(item->iconPath);if(image.valid())draw::ImageContain(dl,image.id,image.size,art);}
        draw::TextIn(dl,type::Role::BodyStrong,TakeTop(content,24.f*scale),c.textPrimary,name.empty()?"Car preset":name.c_str());
        draw::TextIn(dl,type::Role::Caption,TakeTop(content,20.f*scale),c.textSecondary,detail.c_str());
        SkipTop(area,m.sm);ImGui::PopID();
    }
    if(!found){auto empty=TakeTop(area,78.f*scale);Surface(empty);auto body=Inset(empty,m.lg,m.md);
        draw::TextIn(dl,type::Role::BodyStrong,TakeTop(body,26.f*scale),c.textPrimary,carSearch_.empty()?"No saved presets yet":"No matching presets");
        draw::TextIn(dl,type::Role::Caption,body,c.textSecondary,carSearch_.empty()?"Import a code or export a preset from your game.":"Try a different name or car.");}
    ReserveTo(area.Min.y+PageBottomPadding());
    bool dialogOpen=false;for(int i=1;i<=4;++i)dialogOpen|=ImGui::IsPopupOpen(dialogs[i]);
    if(carDialogRequest_ && !dialogOpen){OpenModal(dialogs[carDialogRequest_]);carDialogRequest_=0;}
    auto options=[&](const char* title,const char* description){ModalOptions o;o.title=title;o.description=description;o.width=540.f*scale;o.showCloseButton=!busy;o.closeOnEscape=!busy;return o;};
    auto errorText=[&](ImRect& body,const std::string& message){if(!message.empty()){SkipTop(body,m.md);const auto safe=PublicError(message);draw::TextWrapped(ImGui::GetWindowDrawList(),type::Role::Caption,body.Min,body.GetWidth(),c.error,safe.c_str());}};
    auto cancelButton=[&](ImRect& footer){ButtonOptions o;o.variant=ButtonVariant::Secondary;o.disabled=busy;if(Button("##cancelCarDialog",TakeLeft(footer,ButtonWidth("Cancel",o)),"Cancel",o))CloseModal();};
    auto closeFinished=[&](int dialog){if(carCloseDialog_==dialog){CloseModal();carCloseDialog_=0;}};

    auto importFrame=BeginModal(dialogs[1],options("Import code","Use a RocketSwap or BakkesPlugins car code."),carCodeError_.empty()?96.f*scale:172.f*scale,bh);
    if(importFrame.open){
        closeFinished(1);auto body=importFrame.body;
        auto line=TakeTop(body,SearchFieldHeight());ButtonOptions paste;paste.variant=ButtonVariant::Secondary;paste.disabled=busy;
        auto pasteBox=TakeRight(line,ButtonWidth("Paste",paste));line.Max.x-=m.md;
        TextFieldOptions input;input.placeholder="Paste your code here";input.maxLength=8100;input.disabled=busy;
        if(TextField("##carPresetCode",line,carCode_,input))carCodeError_.clear();
        if(Button("##pasteCarCode",pasteBox,"Paste",paste)){const char* text=ImGui::GetClipboardText();if(text && std::char_traits<char>::length(text)<=8100){carCode_=text;carCodeError_.clear();}else carCodeError_="The clipboard does not contain a valid preset code.";}
        SkipTop(body,m.md);ButtonOptions browse;browse.variant=ButtonVariant::Subtle;browse.size=ButtonSize::Small;browse.disabled=busy;
        if(Button("##browseCommunityCars",TakeTop(body,ButtonHeight(ButtonSize::Small)),"Browse community cars",browse))ShellExecuteW(nullptr,L"open",L"https://bakkesplugins.com/cars",nullptr,nullptr,SW_SHOWNORMAL);
        errorText(body,carCodeError_);auto footer=importFrame.footer;cancelButton(footer);
        ButtonOptions import;import.variant=ButtonVariant::Primary;import.disabled=busy||TrimName(carCode_).empty()||!carLibraryWritable_;
        const char* label=carJob_==4?"Reading code...":"Import code";
        if(Button("##readCarCode",TakeRight(footer,ButtonWidth(label,import)),label,import))try{
            const auto first=carCode_.find_first_not_of(" \r\n\t");
            if(carCode_.compare(first,4,"RS1.")==0 || carCode_.compare(first,4,"RS2.")==0){
                carPreview_=backend::DecodeCarPreset(carCode_);backend::ValidateCarPresetCatalog(carPreview_,all);
                if(RememberCarDesign(carPreview_)){carSearch_.clear();carCodeError_.clear();carTeam_=0;CloseModal();carDialogRequest_=2;}
            }else{carJob_=4;const auto install=context.services.game->Status().installPath,assets=context.assetsDir;
                carTask_=std::async(std::launch::async,[install,assets]{return backend::CaptureCarPreset(install,std::filesystem::u8path(assets),-1);});}
        }catch(const std::exception& error){carCodeError_=error.what();}
    }EndModal(importFrame);

    const bool selected=carSelected_>=0 && carSelected_<static_cast<int>(carLibrary_.size());
    const std::string previewTitle=selected?carLibrary_[carSelected_]["preset"].value("name",std::string{"Car preset"}):"";
    int visibleParts=0;
    if(selected)for(const auto& team:carLibrary_[carSelected_]["preset"]["teams"]){int count=0;for(const auto& item:team["items"])if(item[0]==1 || (item[0]!=0 && item[1]!=0))++count;visibleParts=std::max(visibleParts,count);}
    const float detailHeight=TabsHeight()+m.md*3+m.sm+92.f*scale+visibleParts*25.f*scale+
        (selected && carLibrary_[carSelected_]["preset"].value("inheritsUnspecified",false)?42.f*scale:0.f);
    const float previewHeight=std::max(150.f*scale,std::min(detailHeight,ImGui::GetMainViewport()->Size.y-270.f*scale));
    auto previewFrame=BeginModal(dialogs[2],options("Preset preview",previewTitle.c_str()),previewHeight,bh);
    if(previewFrame.open){
        if(!selected)CloseModal();else{
            const auto preset=carLibrary_[carSelected_]["preset"];auto body=previewFrame.body;
            Tabs("##carPreviewTeam",TakeTop(body,TabsHeight()),{{"Blue team",-1},{"Orange team",-1}},carTeam_);SkipTop(body,m.md);
            ImGui::SetCursorScreenPos(body.Min);
            if(BeginScrollArea("##carPreviewDetails",body.GetSize())){
                const auto pos=ImGui::GetCursorScreenPos();ImRect detail(pos,ImVec2(pos.x+body.GetWidth()-m.md,pos.y+10000));
                const auto [bodyId,bodyPaint]=bodyItem(preset,carTeam_);auto hero=TakeTop(detail,48.f*scale);auto art=TakeLeft(hero,54.f*scale);hero.Min.x+=m.md;
                const auto item=std::find_if(all.begin(),all.end(),[bodyId](const backend::Item& i){return i.productId==bodyId;});
                if(item!=all.end()){const auto image=context.Image(item->iconPath);if(image.valid())draw::ImageContain(ImGui::GetWindowDrawList(),image.id,image.size,art);}
                const auto carName=itemName(bodyId,bodyPaint);draw::TextIn(ImGui::GetWindowDrawList(),type::Role::BodyStrong,hero,c.textPrimary,carName.c_str());SkipTop(detail,m.sm);
                auto colors=TakeTop(detail,44.f*scale);const float width=(colors.GetWidth()-m.md)*.5f;
                for(int i=0;i<2;++i){ImRect box(colors.Min.x+i*(width+m.md),colors.Min.y,colors.Min.x+i*(width+m.md)+width,colors.Max.y);const auto hex=preset["teams"][carTeam_][i?"secondary":"primary"].get<std::string>();const auto rgb=static_cast<unsigned>(std::stoul(hex,nullptr,16));
                    auto swatch=TakeLeft(box,26.f*scale);swatch.Min.y+=8.f*scale;swatch.Max.y-=8.f*scale;draw::Panel(ImGui::GetWindowDrawList(),swatch,IM_COL32((rgb>>16)&255,(rgb>>8)&255,rgb&255,255),c.borderStrong,m.radiusSm);box.Min.x+=m.sm;
                    draw::TextIn(ImGui::GetWindowDrawList(),type::Role::Caption,TakeTop(box,20.f*scale),c.textSecondary,i?"Accent":"Primary");draw::TextIn(ImGui::GetWindowDrawList(),type::Role::Caption,box,c.textPrimary,("#"+hex).c_str());}
                SkipTop(detail,m.md);
                for(const auto& entry:preset["teams"][carTeam_]["items"]){const int slot=entry[0].get<int>();if(slot==0 || (entry[1]==0 && slot!=1))continue;
                    auto row=TakeTop(detail,25.f*scale);const auto label=slot==1?"Decal":slot==7?"Primary finish":slot==12?"Accent finish":backend::CategoryLabel(backend::CarPresetCategory(slot));
                    auto key=TakeLeft(row,142.f*scale);row.Min.x+=m.md;draw::TextIn(ImGui::GetWindowDrawList(),type::Role::Caption,key,c.textSecondary,label);
                    const auto value=itemName(entry[1].get<int>(),entry[2].get<int>());draw::TextIn(ImGui::GetWindowDrawList(),type::Role::Secondary,row,c.textPrimary,value.c_str());}
                if(preset.value("inheritsUnspecified",false)){SkipTop(detail,m.md);detail.Min.y+=draw::TextWrapped(ImGui::GetWindowDrawList(),type::Role::Caption,detail.Min,detail.GetWidth(),c.textTertiary,"Missing body, wheels, boost, finishes or colors use your saved car.");}
                ReserveTo(detail.Min.y+m.md);
            }EndScrollArea();
            auto footer=previewFrame.footer;ButtonOptions remove;remove.variant=ButtonVariant::Danger;remove.disabled=busy||!carLibraryWritable_;
            if(Button("##deleteCarDesign",TakeLeft(footer,ButtonWidth("Delete",remove)),"Delete",remove)){auto entries=carLibrary_;entries.erase(entries.begin()+carSelected_);if(SaveCarLibrary(entries)){carSelected_=-1;CloseModal();}}
            ButtonOptions save;save.variant=ButtonVariant::Primary;save.disabled=busy;
            if(Button("##previewSaveCar",TakeRight(footer,ButtonWidth("Save to game",save)),"Save to game",save)){CloseModal();selectForSave(carSelected_);refreshGarage();}
            footer.Max.x-=m.sm;ButtonOptions copy;copy.variant=ButtonVariant::Secondary;copy.disabled=busy;
            if(Button("##previewCopyCar",TakeRight(footer,ButtonWidth("Copy code",copy)),"Copy code",copy)){const auto code=backend::EncodeCarPreset(preset);ImGui::SetClipboardText(code.c_str());PushToast(ToastTone::Success,"Code copied","Your preset code is ready to share.");}
        }
    }EndModal(previewFrame);

    auto slotPicker=[&](ImRect& body,bool exporting){
        draw::TextIn(ImGui::GetWindowDrawList(),type::Role::Caption,TakeTop(body,22.f*scale),c.textSecondary,exporting?"Game preset":"Save into");
        auto line=TakeTop(body,DropdownHeight());ButtonOptions refresh;refresh.variant=ButtonVariant::Secondary;refresh.disabled=busy;
        auto button=TakeRight(line,ButtonWidth("Refresh",refresh));line.Max.x-=m.md;
        std::vector<std::string> labels;if(!exporting)labels.push_back("Create a new preset");
        if(garageSlots_.contains("slots"))for(const auto& slot:garageSlots_["slots"])labels.push_back("Preset "+std::to_string(slot.at("slot").get<int>()+1)+" · "+slot.value("name",std::string{}));
        int destination=exporting?garageExportTarget_:garageTarget_+1;DropdownOptions choice;choice.searchable=true;choice.disabled=busy||!garageReady;choice.placeholder=carJob_==3?"Reading game presets...":"Choose a preset";
        if(Dropdown("##carGameSlot",line,labels,destination,choice)){
            if(exporting){garageExportTarget_=destination;carPresetName_=garageSlots_["slots"][destination].value("name",std::string{"Car preset"});}
            else{garageTarget_=destination-1;garageReplaceConfirmed_=false;}
        }
        if(Button("##refreshCarSlots",button,carJob_==3?"Reading...":"Refresh",refresh))refreshGarage();
    };
    auto saveFrame=BeginModal(dialogs[3],options("Save to game","Choose where this design appears in your Garage."),garageError_.empty()?218.f*scale:294.f*scale,bh);
    if(saveFrame.open){
        closeFinished(3);if(!selected)CloseModal();else{
            auto body=saveFrame.body;draw::TextIn(ImGui::GetWindowDrawList(),type::Role::Caption,TakeTop(body,22.f*scale),c.textSecondary,"Preset name");
            TextFieldOptions name;name.maxLength=80;name.disabled=busy;TextField("##garageSlotName",TakeTop(body,SearchFieldHeight()),garageName_,name);SkipTop(body,m.md);
            slotPicker(body,false);SkipTop(body,m.md);
            if(garageTarget_>=0){CheckboxOptions confirm;confirm.disabled=busy||running;CheckboxWithLabel("##confirmGarageReplace",TakeTop(body,26.f*scale),"Replace this preset",garageReplaceConfirmed_,confirm);}
            else draw::TextIn(ImGui::GetWindowDrawList(),type::Role::Caption,TakeTop(body,26.f*scale),c.textSecondary,"Adds a separate preset to your Garage.");
            SkipTop(body,m.sm);draw::TextWrapped(ImGui::GetWindowDrawList(),type::Role::Caption,body.Min,body.GetWidth(),running?c.warning:c.textTertiary,running?"Close Rocket League to save a preset.":"After saving, select this preset in Rocket League's Garage.");SkipTop(body,32.f*scale);errorText(body,garageError_);
            auto footer=saveFrame.footer;cancelButton(footer);ButtonOptions save;save.variant=ButtonVariant::Primary;
            save.disabled=busy||running||!garageReady||TrimName(garageName_).empty()||(garageTarget_>=0&&!garageReplaceConfirmed_);
            const char* label=carJob_==2?"Saving...":garageTarget_<0?"Create preset":"Replace preset";
            if(Button("##applyCarCode",TakeRight(footer,ButtonWidth(label,save)),label,save)){
                auto preset=carLibrary_[carSelected_]["preset"];preset["name"]=TrimName(garageName_);auto entries=carLibrary_;entries[carSelected_]["slotName"]=garageName_;SaveCarLibrary(entries);
                carJob_=2;garageError_.clear();const auto install=context.services.game->Status().installPath,assets=context.assetsDir,revision=garageSlots_.at("revision").get<std::string>();const int slot=garageTarget_;const bool confirmed=garageReplaceConfirmed_;
                carTask_=std::async(std::launch::async,[preset,install,assets,revision,slot,confirmed]{return backend::ImportGameCarPreset(preset,slot,revision,confirmed,install,std::filesystem::u8path(assets));});
            }
        }
    }EndModal(saveFrame);
    auto exportFrame=BeginModal(dialogs[4],options("Export code","Copy a saved game preset to share with someone."),garageError_.empty()?180.f*scale:256.f*scale,bh);
    if(exportFrame.open){
        closeFinished(4);auto body=exportFrame.body;slotPicker(body,true);SkipTop(body,m.md);
        auto fields=TakeTop(body,60.f*scale);auto nameBox=TakeLeft(fields,(fields.GetWidth()-m.md)*.5f);fields.Min.x+=m.md;
        draw::TextIn(ImGui::GetWindowDrawList(),type::Role::Caption,TakeTop(nameBox,22.f*scale),c.textSecondary,"Name");TextFieldOptions name;name.disabled=busy;name.maxLength=80;TextField("##sharedCarName",TakeTop(nameBox,SearchFieldHeight()),carPresetName_,name);
        draw::TextIn(ImGui::GetWindowDrawList(),type::Role::Caption,TakeTop(fields,22.f*scale),c.textSecondary,"Creator (optional)");TextField("##sharedCarCreator",TakeTop(fields,SearchFieldHeight()),carPresetCreator_,name);
        SkipTop(body,m.sm);draw::TextIn(ImGui::GetWindowDrawList(),type::Role::Caption,TakeTop(body,26.f*scale),c.textTertiary,"Includes both teams, items, finishes and colors.");errorText(body,garageError_);
        auto footer=exportFrame.footer;cancelButton(footer);ButtonOptions copy;copy.variant=ButtonVariant::Primary;copy.disabled=busy||!garageReady||garageExportTarget_<0||TrimName(carPresetName_).empty();
        const char* label=carJob_==1?"Reading preset...":"Export & copy";
        if(Button("##copyEquippedCar",TakeRight(footer,ButtonWidth(label,copy)),label,copy)){carJob_=1;const auto install=context.services.game->Status().installPath,assets=context.assetsDir;const int slot=garageExportTarget_;
            carTask_=std::async(std::launch::async,[install,assets,slot]{return backend::CaptureCarPreset(install,std::filesystem::u8path(assets),slot);});}
    }EndModal(exportFrame);
}

}  // namespace rs::ui

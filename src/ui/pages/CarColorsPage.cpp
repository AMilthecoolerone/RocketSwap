#include "ui/pages/CarColorsPage.h"
#include "backend/CarPaletteStore.h"

#include <algorithm>

#include <array>

#include <chrono>

#include <cmath>

#include <cctype>

#include <cstdio>

#include <filesystem>

#include <fstream>

#include <stdexcept>

#include <windows.h>
#include <nlohmann/json.hpp>

#include "ui/components/Button.h"

#include "ui/components/ColorWheel.h"

#include "ui/components/PageHeader.h"

#include "ui/components/SearchField.h"

#include "ui/components/Toast.h"

#include "ui/core/Draw.h"

#include "ui/core/Layout.h"

#include "ui/core/ScrollArea.h"

#include "ui/core/Widget.h"

#include "ui/theme/Theme.h"

#include "ui/theme/Typography.h"

namespace rs::ui {

namespace {

bool ParseHex(std::string value, std::array<int, 3>& rgb) {
  if (!value.empty() && value[0] == '#') value.erase(0, 1);

  if (value.size() != 6 ||

      !std::all_of(value.begin(), value.end(),

                   [](unsigned char c) { return std::isxdigit(c) != 0; }))

    return false;

  for (int i = 0; i < 3; ++i)

    rgb[i] = std::stoi(value.substr(i * 2, 2), nullptr, 16);

  return true;
}

std::string HexFromColor(const float color[3]) {
  char value[8];

  std::snprintf(value, sizeof(value), "%02X%02X%02X",

                std::clamp(int(color[0] * 255.f + .5f), 0, 255),

                std::clamp(int(color[1] * 255.f + .5f), 0, 255),

                std::clamp(int(color[2] * 255.f + .5f), 0, 255));

  return value;
}

std::vector<std::string> ResampleRow(const std::vector<std::string>& source,

                                     int count) {
  std::vector<std::string> out;

  if (source.empty()) return out;

  for (int i = 0; i < count; ++i) {
    size_t index = static_cast<size_t>(

        std::round(float(i) * float(source.size() - 1) / float(count - 1)));

    out.push_back(source[std::min(index, source.size() - 1)]);
  }

  return out;
}

std::vector<std::string> GradientRow(const std::string& first,

                                     const std::string& last, int count = 15) {
  std::array<int, 3> a{}, b{};

  ParseHex(first, a);

  ParseHex(last, b);

  std::vector<std::string> row;

  for (int i = 0; i < count; ++i) {
    float color[3]{};

    for (int j = 0; j < 3; ++j)

      color[j] = (a[j] + (b[j] - a[j]) * float(i) / float(count - 1)) / 255.f;

    row.push_back(HexFromColor(color));
  }

  return row;
}

std::filesystem::path CarColorsPalette() {
  wchar_t local[MAX_PATH]{};

  if (!GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH)) return {};

  return std::filesystem::path(local) / L"RocketSwapRS" / L"car-colors.txt";
}

}  // namespace

bool CarColorsPage::Start(PageContext&, bool restore, bool notify) {
  const auto path = CarColorsPalette();

  if (path.empty()) {
    PushToast(ToastTone::Error, "Car Colors",

              "Your settings folder is unavailable.");

    return false;
  }

  const auto previousPrimary=primaryRows_;
  const auto previousAccent=accentRows_;
  const auto previousOverrides=overrides_;
  const int previousSelection=selectedRow_;
  try {
    if (restore) {
      // Persist an empty palette below so live game rows cannot resurrect it.

      primaryRows_.clear();

      accentRows_.clear();

      overrides_ = {};

      selectedRow_ = selectedColor_ = 0;
      selectedCustom_ = false;


    }

    if (primaryRows_.size() != accentRows_.size() || accentRows_.size() > 32)

      throw std::runtime_error(

          "Use up to 32 complete primary and secondary rows.");

    nlohmann::json saved = {{"version", 2},

                            {"primaryRows", primaryRows_},

                            {"secondaryRows", accentRows_}};

    for (int kind = 0; kind < 2; ++kind) {
      int width = kind == 0 ? 10 : 15;

      const auto& rows = kind == 0 ? primaryRows_ : accentRows_;

      for (const auto& row : rows) {
        if (row.size() != width)

          throw std::runtime_error(

              "A palette row has an incomplete set of colors.");

        for (const auto& hex : row) {
          std::array<int, 3> rgb{};

          if (!ParseHex(hex, rgb))

            throw std::runtime_error(

                "Every box needs a valid six-digit hex color.");
        }
      }

      auto edits = nlohmann::json::object();

      for (const auto& [index, hex] : overrides_[kind]) {
        std::array<int, 3> rgb{};

        if (index < 0 || index >= width * 7 || !ParseHex(hex, rgb))

          throw std::runtime_error("A palette box has an invalid color.");

        edits[std::to_string(index)] = hex;
      }

      saved[kind == 0 ? "primaryOverrides" : "secondaryOverrides"] =

          std::move(edits);
    }

    loadedPaletteWrite_ = backend::SaveCarPaletteFile(path, saved);
    paletteLoaded_ = true;
    if (restore) {
      PushToast(ToastTone::Success, "Default colors selected", "Your next RocketSwap launch will use the original palette.");
    } else if (notify) {
    PushToast(ToastTone::Success, "Car colors saved",

              "This palette will apply automatically every time you launch "

              "through RocketSwap.");

    }
    return true;
  } catch (const std::exception& error) {
    if(restore) {primaryRows_=previousPrimary;accentRows_=previousAccent;overrides_=previousOverrides;selectedRow_=previousSelection;}
    PushToast(ToastTone::Error, "Car Colors", error.what());
    return false;
  }
}

void CarColorsPage::Draw(const ImRect& content, PageContext& context) {
  DrawContent(content, context, true);
}

void CarColorsPage::DrawEmbedded(const ImRect& content, PageContext& context) {
  DrawContent(content, context, false);
}

void CarColorsPage::DrawContent(const ImRect& content, PageContext& context,

                                bool showHeader) {
  // Preset imports can append colors while this page is already initialized.
  std::error_code paletteError;
  auto paletteWrite = std::filesystem::last_write_time(CarColorsPalette(), paletteError);
  if (paletteError) paletteWrite = {};
  if (paletteLoaded_ && paletteWrite != loadedPaletteWrite_) {
    paletteLoaded_ = false;
    primaryRows_.clear(); accentRows_.clear(); overrides_ = {};
    selectedRow_ = selectedColor_ = 0;
  }
  loadedPaletteWrite_ = paletteWrite;
  if (!paletteLoaded_) {
    paletteLoaded_ = true;

    const auto path = CarColorsPalette();

    try {
      if (std::filesystem::is_regular_file(path)) {
        if (std::filesystem::file_size(path) > 131072)

          throw std::runtime_error("Saved color palette is too large.");

        std::ifstream in(path, std::ios::binary);

        in >> std::ws;

        if (in.peek() == '{') {
          nlohmann::json saved;

          in >> saved;

          if (saved.value("version", 0) != 2)

            throw std::runtime_error("Unsupported saved palette version.");

          primaryRows_ = saved
                             .at("primaryRows")

                             .get<std::vector<std::vector<std::string>>>();

          accentRows_ = saved
                            .at("secondaryRows")

                            .get<std::vector<std::vector<std::string>>>();

          if (primaryRows_.size() != accentRows_.size() ||

              accentRows_.size() > 32)

            throw std::runtime_error("Invalid saved palette rows.");

          for (int kind = 0; kind < 2; ++kind) {
            int width = kind == 0 ? 10 : 15;

            const auto& rows = kind == 0 ? primaryRows_ : accentRows_;

            for (const auto& row : rows) {
              if (row.size() != width)

                throw std::runtime_error("Incomplete saved color row.");

              for (const auto& hex : row) {
                std::array<int, 3> rgb{};

                if (!ParseHex(hex, rgb))

                  throw std::runtime_error("Invalid saved color.");
              }
            }

            const auto& edits =

                saved.at(kind == 0 ? "primaryOverrides" : "secondaryOverrides");

            if (!edits.is_object() || edits.size() > width * 7)

              throw std::runtime_error("Invalid saved color boxes.");

            for (auto it = edits.begin(); it != edits.end(); ++it) {
              int index = std::stoi(it.key());

              std::string hex = it.value().get<std::string>();

              std::array<int, 3> rgb{};

              if (std::to_string(index) != it.key() || index < 0 ||

                  index >= width * 7 || !ParseHex(hex, rgb))

                throw std::runtime_error("Invalid saved color box.");

              overrides_[kind][index] = hex;
            }
          }

        } else {
          std::string line;

          while (std::getline(in, line) && accentRows_.size() < 32) {
            if (!line.empty() && line.back() == '\r') line.pop_back();

            std::vector<std::string> row;

            size_t p = 0;

            while (true) {
              size_t next = line.find(',', p);

              std::string token =

                  line.substr(p, next == std::string::npos ? next : next - p);

              std::array<int, 3> rgb{};

              if (ParseHex(token, rgb)) {
                float value[3]{rgb[0] / 255.f, rgb[1] / 255.f, rgb[2] / 255.f};

                row.push_back(HexFromColor(value));
              }

              if (next == std::string::npos) break;

              p = next + 1;
            }

            if (row.size() == 15) {
              primaryRows_.push_back(ResampleRow(row, 10));

              accentRows_.push_back(std::move(row));
            }
          }
        }
      }

    } catch (const std::exception& error) {
      primaryRows_.clear();

      accentRows_.clear();

      overrides_ = {};

      PushToast(ToastTone::Error, "Saved colors could not be read",

                error.what());
    }
  }

  const std::string install = context.services.game->Status().installPath;

  if (reading_ && readTask_.wait_for(std::chrono::seconds(0)) ==

                      std::future_status::ready) {
    auto result = readTask_.get();

    reading_ = false;

    readError_ = result.error;

    if (result.success) {
      gameRows_ = std::move(result.palettes);

      // Existing live custom rows can be recovered as a draft without touching

      // saved settings.

      if (!std::filesystem::is_regular_file(CarColorsPalette()) &&
          accentRows_.empty() && gameRows_[2].size() > 7 &&
          gameRows_[0].size() == gameRows_[2].size()) {
        accentRows_.assign(gameRows_[2].begin() + 7, gameRows_[2].end());

        primaryRows_.assign(gameRows_[0].begin() + 7, gameRows_[0].end());
      }
    }
  }

  auto readGame = [&] {
    if (reading_) return;

    reading_ = true;

    readStarted_ = true;

    loadedInstall_ = install;

    readError_.clear();

    readTask_ = std::async(

        std::launch::async,

        [install, assets = std::filesystem::u8path(context.assetsDir)] {
          return backend::ReadCarColors(install, assets);
        });
  };

  if (!reading_ && (!readStarted_ || loadedInstall_ != install)) {
    gameRows_ = {};

    readGame();
  }

  const auto& m = theme::M();

  const auto& c = theme::C();

  float scale = theme::Active().scale();

  ImGui::SetCursorScreenPos(content.Min);

  if (!BeginScrollArea("##carColors", content.GetSize())) {
    EndScrollArea();

    return;
  }

  ImRect area = showHeader ? PageColumn(content.GetWidth(), std::round(1080.f * scale)) :
                            MiscToolColumn(content.GetWidth());

  auto* dl = ImGui::GetWindowDrawList();

  if (showHeader) {
    PageHeader(

        TakeTop(area, PageHeaderHeight("Customize your garage color palette.",

                                       area.GetWidth())),

        "Car Colors", "Customize your garage color palette.");

    SkipTop(area, m.lg);
  }

  ButtonOptions secondary;

  secondary.variant = ButtonVariant::Secondary;

  secondary.size = ButtonSize::Small;

  ButtonOptions save;

  save.variant = ButtonVariant::Primary;

  save.size = ButtonSize::Small;

  save.disabled =

      accentRows_.empty() && overrides_[0].empty() && overrides_[1].empty();

  ImRect toolbar = TakeTop(area, ButtonHeight(ButtonSize::Small));

  ImRect saveBox = TakeRight(toolbar, 126.f * scale);

  toolbar.Max.x -= m.sm;

  ImRect restoreBox = TakeRight(toolbar, 132.f * scale);

  toolbar.Max.x -= m.sm;

  ImRect refreshBox = TakeRight(toolbar, 126.f * scale);

  toolbar.Max.x -= m.md;

  if (Button("##savePalette", saveBox, "Save palette", save))

    Start(context, false);

  if (Button("##restorePalette", restoreBox, "Restore default", secondary))

    Start(context, true);

  secondary.disabled = reading_;

  if (Button("##readGameColors", refreshBox,

             reading_ ? "Reading..." : "Refresh colors", secondary))

    readGame();

  secondary.disabled = false;

  if (toolbar.GetWidth() > 90.f * scale)

    draw::TextIn(dl, type::Role::BodyStrong, toolbar, c.textPrimary,

                 "Game palette", draw::Align::Left);

  SkipTop(area, m.sm);

  draw::TextIn(

      dl, type::Role::Caption,

      TakeTop(area, type::LineHeight(type::Role::Caption)), c.textSecondary,

      "Click any box to change that color. Add row creates more colors.",

      draw::Align::Left);

  SkipTop(area, m.lg);

  if (!readError_.empty()) {
    draw::TextIn(dl, type::Role::Secondary,

                 TakeTop(area, type::LineHeight(type::Role::Secondary) * 2),

                 c.textSecondary, readError_.c_str(), draw::Align::Left);

    SkipTop(area, m.md);
  }

  int removeRow = -1;

  bool openEditor = false;

  auto color = [&](const std::string& hex) {
    std::array<int, 3> rgb{255, 255, 255};

    ParseHex(hex, rgb);

    return IM_COL32(rgb[0], rgb[1], rgb[2], 255);
  };

  ImRect addBar = TakeTop(area, ButtonHeight(ButtonSize::Small));

  ImRect add = TakeRight(addBar, 108.f * scale);

  draw::TextIn(dl, type::Role::Caption, addBar, c.textSecondary,

               "Primary and secondary custom rows are shared by both teams.",

               draw::Align::Left);

  secondary.disabled = accentRows_.size() >= 32;

  if (Button("##addPaletteRow", add, "Add row", secondary)) {
    primaryRows_.push_back(

        !primaryRows_.empty()

            ? primaryRows_.back()

            : (!gameRows_[0].empty() ? gameRows_[0][0]

                                     : std::vector<std::string>(10, "FFFFFF")));

    accentRows_.push_back(!accentRows_.empty()

                              ? accentRows_.back()

                              : (!gameRows_[2].empty()

                                     ? gameRows_[2][0]

                                     : std::vector<std::string>(15, "FFFFFF")));

    selectedRow_ = static_cast<int>(accentRows_.size()) - 1;
    selectedColor_ = 0;
    selectedPalette_ = 0;
    selectedCustom_ = true;
  }

  secondary.disabled = false;

  SkipTop(area, m.md);

  auto palettePanel = [&](ImRect panel, int palette, const char* label) {
    draw::Rect(dl, panel, c.surface, m.radiusLg);

    draw::RectOutline(dl, panel, c.borderSubtle, m.radiusLg);

    ImRect body = Inset(panel, m.lg, m.lg);

    draw::TextIn(dl, type::Role::BodyStrong,

                 TakeTop(body, type::LineHeight(type::Role::BodyStrong)),

                 c.textPrimary, label, draw::Align::Left);

    SkipTop(body, m.sm);

    draw::TextIn(dl, type::Role::Caption,

                 TakeTop(body, type::LineHeight(type::Role::Caption)),

                 c.textSecondary, "Click a box to customize its color",

                 draw::Align::Left);

    SkipTop(body, m.md);

    int columns = palette == 2 ? 15 : 10;

    float gap = std::round(5.f * scale);

    float cell = std::floor(std::min(

        28.f * scale, (body.GetWidth() - (columns - 1) * gap) / columns));

    auto swatches = [&](ImRect rowBox, const std::vector<std::string>& colors,

                        int row, bool custom) {
      for (int column = 0; column < columns; ++column) {
        ImRect box(rowBox.Min.x + column * (cell + gap), rowBox.Min.y,

                   rowBox.Min.x + column * (cell + gap) + cell,

                   rowBox.Min.y + cell);

        if (!InView(box)) continue;

        draw::Rect(dl, box, color(colors[column]), 3.f * scale);

        bool active = selectedPalette_ == palette &&

                      selectedCustom_ == custom && selectedRow_ == row &&

                      selectedColor_ == column;

        draw::RectOutline(dl, box,

                          active ? c.textPrimary : IM_COL32(255, 255, 255, 20),

                          3.f * scale, active ? 1.5f * scale : 1.f);

        auto hit =

            Interactive(("##paletteBox" + std::to_string(palette) + "_" +

                         std::to_string(custom) + "_" + std::to_string(row) +

                         "_" + std::to_string(column))

                            .c_str(),

                        box);

        if (hit.hovered) {
          draw::RectOutline(dl, box, c.textPrimary, 3.f * scale, 1.5f * scale);

          ImGui::SetTooltip("#%s", colors[column].c_str());
        }

        if (hit.pressed) {
          selectedPalette_ = palette;

          selectedCustom_ = custom;

          selectedRow_ = row;

          selectedColor_ = column;

          openEditor = true;
        }
      }
    };

    if (gameRows_[palette].empty()) {
      draw::TextIn(dl, type::Role::Secondary, TakeTop(body, 7 * (cell + gap)),

                   c.textTertiary,

                   reading_ ? "Reading installed colors..."

                            : "Refresh to read your installed colors.",

                   draw::Align::Left);

    } else {
      for (int row = 0; row < 7; ++row) {
        auto values = gameRows_[palette][row];

        const auto& edits = overrides_[palette == 2 ? 1 : 0];

        for (int col = 0; col < columns; ++col) {
          auto edit = edits.find(row * columns + col);

          if (edit != edits.end()) values[col] = edit->second;
        }

        swatches(TakeTop(body, cell), values, row, false);

        SkipTop(body, gap);
      }
    }

    SkipTop(body, m.md);

    draw::HDivider(dl, body.Min.x, body.Max.x, body.Min.y, c.borderSubtle);

    SkipTop(body, m.md);

    if (accentRows_.empty())

      draw::TextIn(dl, type::Role::Secondary, TakeTop(body, 40.f * scale),

                   c.textSecondary, "Edit any box above or add a new row.",

                   draw::Align::Left);

    for (size_t row = 0; row < accentRows_.size(); ++row) {
      ImRect controls = TakeTop(body, ButtonHeight(ButtonSize::Small));

      std::string number = std::to_string(row + 1);

      ImRect remove = TakeRight(controls, 64.f * scale);

      controls.Max.x -= m.sm;

      ImRect gradient = TakeRight(controls, 84.f * scale);

      controls.Max.x -= m.md;

      draw::TextIn(dl, type::Role::Caption, controls, c.textSecondary,

                   ("Custom row " + number).c_str(), draw::Align::Left);

      auto& customRows = palette == 2 ? accentRows_ : primaryRows_;

      if (Button(("##gradient" + std::to_string(palette) + number).c_str(),

                 gradient, "Gradient", secondary))

        customRows[row] = GradientRow(customRows[row].front(),

                                      customRows[row].back(), columns);

      if (Button(("##remove" + std::to_string(palette) + number).c_str(),

                 remove, "Remove", secondary))

        removeRow = static_cast<int>(row);

      SkipTop(body, m.sm);

      const auto& values = customRows[row];

      swatches(TakeTop(body, cell), values, static_cast<int>(row), true);

      SkipTop(body, m.md);
    }
  };

  const bool wide = area.GetWidth() > 900.f * scale;

  float baseHeight = 360.f * scale;

  float customHeight = accentRows_.size() * 84.f * scale;

  float panelHeight = baseHeight + customHeight;

  if (wide) {
    ImRect panels = TakeTop(area, panelHeight);

    ImRect primary = TakeLeft(panels, (panels.GetWidth() - m.md) * .5f);

    panels.Min.x += m.md;

    palettePanel(primary, 0, "Primary");

    palettePanel(panels, 2, "Secondary");

  } else {
    palettePanel(TakeTop(area, panelHeight), 0, "Primary");

    SkipTop(area, m.md);

    palettePanel(TakeTop(area, panelHeight), 2, "Secondary");
  }

  if (removeRow >= 0) {
    const auto previousPrimary = primaryRows_;
    const auto previousAccent = accentRows_;
    const int previousSelectedRow = selectedRow_;
    primaryRows_.erase(primaryRows_.begin() + removeRow);

    accentRows_.erase(accentRows_.begin() + removeRow);

    if (selectedCustom_) {
      if (selectedRow_ == removeRow)

        selectedRow_ = 0;

      else if (selectedRow_ > removeRow)

        --selectedRow_;
    }

    if (!Start(context, false, false)) {
      primaryRows_ = previousPrimary;
      accentRows_ = previousAccent;
      selectedRow_ = previousSelectedRow;
    }
    openEditor = false;
  }

  auto selectedColor = [&]() -> std::string {
    if (selectedCustom_) {
      const auto& rows = selectedPalette_ == 2 ? accentRows_ : primaryRows_;

      if (selectedRow_ < 0 || selectedRow_ >= static_cast<int>(rows.size()))

        return {};

      return rows[selectedRow_][selectedColor_];
    }

    if (gameRows_[selectedPalette_].empty()) return {};

    const auto& edits = overrides_[selectedPalette_ == 2 ? 1 : 0];

    int width = selectedPalette_ == 2 ? 15 : 10;

    auto it = edits.find(selectedRow_ * width + selectedColor_);

    return it == edits.end()

               ? gameRows_[selectedPalette_][selectedRow_][selectedColor_]

               : it->second;
  };

  auto setColor = [&](const std::string& hex) {
    if (selectedCustom_)

      (selectedPalette_ == 2 ? accentRows_

                             : primaryRows_)[selectedRow_][selectedColor_] =

          hex;

    else

      overrides_[selectedPalette_ == 2 ? 1 : 0]

                [selectedRow_ * (selectedPalette_ == 2 ? 15 : 10) +

                 selectedColor_] = hex;
  };

  SkipTop(area, m.md);

  draw::TextIn(dl, type::Role::Caption,

               TakeTop(area, type::LineHeight(type::Role::Caption) * 2),

               c.textTertiary,

               "Save palette to apply your custom rows on the next RocketSwap "

               "launch. Gradient blends the first and last box.",

               draw::Align::Left);

  if (openEditor && !selectedColor().empty()) {
    editorHex_ = selectedColor();

    ImGui::OpenPopup("##carColorEditor");
  }

  ImGui::SetNextWindowSize(ImVec2(300.f * scale, 0), ImGuiCond_Always);

  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(m.lg, m.lg));

  ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, m.radiusLg);

  ImGui::PushStyleColor(ImGuiCol_PopupBg, c.surface);

  ImGui::PushStyleColor(ImGuiCol_Border, c.borderStrong);

  if (ImGui::BeginPopup("##carColorEditor")) {
    if (selectedColor().empty())

      ImGui::CloseCurrentPopup();

    else {
      auto* popupDl = ImGui::GetWindowDrawList();

      ImRect body(ImGui::GetCursorScreenPos(),

                  ImVec2(ImGui::GetCursorScreenPos().x +

                             ImGui::GetContentRegionAvail().x,

                         ImGui::GetCursorScreenPos().y + 10000));

      std::string label =

          std::string(selectedPalette_ == 2 ? "Secondary" : "Primary") +

          " · Row " + std::to_string(selectedRow_ + 1) + " · Color " +

          std::to_string(selectedColor_ + 1);

      draw::TextIn(popupDl, type::Role::BodyStrong,

                   TakeTop(body, type::LineHeight(type::Role::BodyStrong)),

                   c.textPrimary, label.c_str(), draw::Align::Left);

      SkipTop(body, m.md);

      std::array<int, 3> rgb{};

      ParseHex(selectedColor(), rgb);

      float value[3]{rgb[0] / 255.f, rgb[1] / 255.f, rgb[2] / 255.f};

      if (ColorWheel("##carColorWheel", TakeTop(body, 215.f * scale), value)) {
        editorHex_ = HexFromColor(value);

        setColor(editorHex_);
      }

      SkipTop(body, m.lg);

      TextFieldOptions hex;

      hex.placeholder = "RRGGBB";

      hex.maxLength = 7;

      if (TextField("##carColorHex", TakeTop(body, SearchFieldHeight()),

                    editorHex_, hex) &&

          ParseHex(editorHex_, rgb)) {
        float edited[3]{rgb[0] / 255.f, rgb[1] / 255.f, rgb[2] / 255.f};

        setColor(HexFromColor(edited));
      }

      SkipTop(body, m.md);

      if (Button("##closeCarColor",

                 TakeTop(body, ButtonHeight(ButtonSize::Small)), "Close",

                 secondary))

        ImGui::CloseCurrentPopup();

      ImGui::Dummy(ImVec2(0, body.Min.y - ImGui::GetCursorScreenPos().y));
    }

    ImGui::EndPopup();
  }

  ImGui::PopStyleColor(2);

  ImGui::PopStyleVar(2);

  ReserveTo(area.Min.y + PageBottomPadding());

  EndScrollArea();
}

}  // namespace rs::ui

#pragma once
#include <future>
#include <map>
#include <string>
#include <vector>
#include "ui/pages/Page.h"
#include "backend/CarColors.h"

namespace rs::ui {
class CarColorsPage final : public IPage {
 public:
  void Draw(const ImRect&, PageContext&) override;
  void DrawEmbedded(const ImRect&, PageContext&);

 private:
  void DrawContent(const ImRect&, PageContext&, bool showHeader);
  bool Start(PageContext&, bool restore, bool notify = true);
  std::vector<std::vector<std::string>> primaryRows_, accentRows_;
  std::array<std::vector<std::vector<std::string>>, 3> gameRows_;
  std::array<std::map<int, std::string>, 2> overrides_;
  std::future<backend::CarPaletteSnapshot> readTask_;
  std::string loadedInstall_, readError_, editorHex_;
  bool readStarted_ = false, reading_ = false;
  int selectedRow_ = 0, selectedColor_ = 0;
  int selectedPalette_ = 0;
  bool selectedCustom_ = false;
  bool paletteLoaded_ = false;
  std::filesystem::file_time_type loadedPaletteWrite_{};
};
}  // namespace rs::ui

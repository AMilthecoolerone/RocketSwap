#pragma once

#include <future>
#include <string>
#include <utility>
#include <vector>

#include <future>
#include <string>
#include <utility>
#include <vector>

#include "backend/Types.h"
#include "ui/pages/Page.h"

namespace rs::ui {

class WorkshopMapsPage final : public IPage {
public:
    void Draw(const ImRect& content, PageContext& context) override;
private:
    enum class Operation { None, Install, Restore, RestoreAll };

    std::vector<std::string> arenas_;
    std::vector<backend::InstalledWorkshopSlot> installedSlots_;
    std::string syncedCooked_;
    bool manualArenaChosen_ = false;
    std::future<std::pair<bool, std::string>> operationTask_;
    Operation operation_ = Operation::None;
    std::string operationMapId_;
    std::string operationMapName_;
    std::string operationArena_;
};

}  // namespace rs::ui

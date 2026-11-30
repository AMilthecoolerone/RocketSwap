#pragma once
#include <string>
#include <unordered_set>
namespace rs::ui {
inline void SelectSpawnItem(std::unordered_set<std::string>& selected,
                            std::string& focused, const std::string& id, bool ctrl) {
    if (ctrl) {
        if (selected.empty() && !focused.empty()) selected.insert(focused);
        if (!selected.erase(id)) selected.insert(id);
        focused.clear();
    } else {
        selected.clear();
        focused = id;
    }
}
}

#include "backend/TrackerPreference.h"
#include "ui/pages/ItemSelection.h"
#include <cassert>
#include <iostream>
int main() {
    using namespace rs;
    std::unordered_set<std::string> selected;
    std::string focused;
    ui::SelectSpawnItem(selected, focused, "octane", false);
    assert(focused == "octane" && selected.empty());
    ui::SelectSpawnItem(selected, focused, "fennec", true);
    assert(focused.empty() && selected.size() == 2 && selected.contains("octane") && selected.contains("fennec"));
    ui::SelectSpawnItem(selected, focused, "fennec", true);
    assert(selected.size() == 1 && selected.contains("octane"));
    ui::SelectSpawnItem(selected, focused, "octane", true);
    assert(selected.empty() && focused.empty());
    ui::SelectSpawnItem(selected, focused, "cosmological", true);
    assert(selected.size() == 1);
    ui::SelectSpawnItem(selected, focused, "fennec", false);
    assert(selected.empty() && focused == "fennec");
    const auto folder = std::filesystem::temp_directory_path() / ("rs-tracker-preference-test-" + std::to_string(GetCurrentProcessId()));
    std::filesystem::create_directories(folder);
    assert(!backend::TrackerOptedIn({}));
    assert(!backend::TrackerOptedIn(folder));
    { std::ofstream out(folder / "tracker-disabled.flag"); out << "disabled"; }
    assert(!backend::TrackerOptedIn(folder));
    { std::ofstream out(folder / "tracker-enabled.flag"); out << "enabled"; }
    assert(!backend::TrackerOptedIn(folder));
    std::filesystem::remove(folder / "tracker-disabled.flag");
    assert(backend::TrackerOptedIn(folder));
    std::filesystem::remove(folder / "tracker-enabled.flag");
    assert(!backend::TrackerOptedIn(folder));
    std::filesystem::remove(folder);
    std::cout << "Selection toggles and tracker opt-in regression tests passed\n";
}

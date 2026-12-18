#include "ui/WorkshopFormat.h"

#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>

int main() {
    using namespace rs::ui::workshopfmt;
    const auto check = [](bool value, const char* what) {
        if (!value) throw std::runtime_error(std::string("Workshop format contract failed: ") + what);
    };

    check(CompactCount(0) == "0", "zero");
    check(CompactCount(-5) == "0", "negative");
    check(CompactCount(940) == "940", "hundreds");
    check(CompactCount(1864) == "1.9K", "low thousands");
    check(CompactCount(14000) == "14K", "round thousands");
    check(CompactCount(14650) == "15K", "thousands");
    check(CompactCount(92992) == "93K", "tens of thousands");
    check(CompactCount(1000000) == "1M", "round million");
    check(CompactCount(1280000) == "1.3M", "millions");

    check(Size(0.0f).empty(), "unknown size");
    check(Size(0.4f) == "< 1 MB", "tiny size");
    check(Size(4.2f) == "4.2 MB", "small size");
    check(Size(163.9f) == "164 MB", "large size");
    check(Size(1536.0f) == "1.5 GB", "gigabytes");

    check(MonthYear("2022-07-02") == "Jul 2022", "date");
    check(MonthYear("2025-12-31") == "Dec 2025", "december");
    check(MonthYear("").empty(), "no date");
    check(MonthYear("2022-13-01") == "2022-13-01", "bad month kept");
    check(MonthYear("Updated 3 days ago") == "Updated 3 days ago", "text kept");

    // Install progress moves forward through the backend's steps.
    const float size = 100.0f;
    const float finding = InstallProgress("Finding download...", size);
    const float starting = InstallProgress("Starting download...", size);
    const float half = InstallProgress("Downloading... 50.0 MB", size);
    const float full = InstallProgress("Downloading... 100.0 MB", size);
    const float unpacking = InstallProgress("Unpacking map...", size);
    const float staging = InstallProgress("Staging Workshop files...", size);
    const float installing = InstallProgress("Installing into Underpass...", size);
    check(finding > 0.0f && finding < starting, "finding before starting");
    check(starting < half && half < full, "download grows");
    check(std::fabs(half - 0.45f) < 0.001f, "half of the download");
    check(full < unpacking && unpacking < staging && staging < installing && installing < 1.0f,
          "later steps");
    check(InstallProgress("Downloading... 250.0 MB", size) == full, "download capped");
    check(InstallProgress("Downloading... 5.0 MB", 0.0f) < 0.0f, "unknown size has no fill");
    check(InstallProgress("Something new", size) < 0.0f, "unknown step has no fill");

    std::cout << "Workshop format contracts passed.\n";
    return 0;
}

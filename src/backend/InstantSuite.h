#pragma once
#include <string>
namespace rs::backend {
struct InstantSuiteSettings {
    bool enabled = false;
    bool queue = true;
    bool casual = false;
    bool privateMatches = false;
    bool autoGG = false;
    float delay = 1.f;
    std::string action = "freeplay";
    std::string map = "current";
};
InstantSuiteSettings LoadInstantSuite();
bool SaveInstantSuite(const InstantSuiteSettings& settings, std::string& error);
}

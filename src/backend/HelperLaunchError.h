#pragma once
#include <string>

namespace rs::backend {
// Windows error values are kept here so this translation can also be tested
// without creating a process or changing the machine's security policy.
inline std::string HelperLaunchError(unsigned long error) {
    if (error == 4551 || error == 1260)
        return "Windows Application Control blocked a required helper. Use a build approved by your administrator. [RS-H07]";
    if (error == 577)
        return "Windows could not verify a required helper's signature. Use a verified build approved by your administrator. [RS-H10]";
    if (error == 2 || error == 3)
        return "A required helper is missing. Keep the complete RocketSwap folder together and use Settings > Repair. [RS-H02]";
    if (error == 5)
        return "Windows denied access to a required helper. Check file permissions and your security app's blocked actions. [RS-H08]";
    if (error == 193 || error == 216)
        return "A required helper is damaged or incompatible with this Windows installation. Use Settings > Repair. [RS-H09]";
    return "A required helper could not start. Use Settings > Repair and check your security app's blocked actions. [RS-H06]";
}
}

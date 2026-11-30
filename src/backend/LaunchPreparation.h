#pragma once
#include <atomic>
#include <future>
#include <exception>
#include <string>
#include <utility>

namespace rs::backend {
inline std::atomic_bool launchPreparing{false};
// While a launch is prepared, the selected launcher and game folder must not
// change: every preparation step, its rollback and the final launch must target
// the same installation and save profile. Changes are refused until it ends.
inline bool LaunchSelectionLocked() { return launchPreparing.load(); }
// Catalog preparation and local item preparation have independent inputs.
// Do not launch after an item failure: rollback may also have failed.
struct IgnoreLaunchFailure { void operator()(const std::string&) const {} };
template<class Titles, class Items, class Launch, class Cleanup,class Failure=IgnoreLaunchFailure>
std::pair<bool,std::string> PrepareLaunch(Titles titles,Items items,Launch launch,Cleanup cleanup,Failure failure={}) {
    bool expected = false;
    if (!launchPreparing.compare_exchange_strong(expected, true))
        return {false, "A launch is already being prepared."};
    struct PreparationGuard { ~PreparationGuard() { launchPreparing.store(false); } } preparation;
    auto rollback=[&] { try { cleanup(); } catch (...) {} };
    auto failed=[&](const std::string& reason){try{failure(reason);}catch(...){}rollback();return std::make_pair(false,reason);};
    try {
        auto catalog=std::async(std::launch::async,titles);
        const auto itemResult=items();
        auto catalogError=catalog.get();
        if(!itemResult.first) return failed(itemResult.second);
        if(!catalogError.empty()) return failed(catalogError);
        const auto launched=launch();
        if(!launched.first) return failed(launched.second);
        return {true,{}};
    } catch (const std::exception& error) {
        return failed(std::string("Launch preparation stopped unexpectedly. Restart RocketSwap and retry. [RS-L01]\nTechnical cause:\n")+error.what());
    } catch (...) {
        return failed("Launch preparation stopped unexpectedly. Restart RocketSwap and retry. [RS-L01]");
    }
}
}

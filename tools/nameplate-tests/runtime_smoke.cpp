// A bounded diagnostic host for the real tracker and native-nameplate bridge.
// Runs without the desktop UI so packaging and in-game transport can be tested.
#include "backend/TrackerRuntime.h"
#include <chrono>
#include <thread>
int main() {
    rs::backend::tracker::Runtime runtime;
    std::this_thread::sleep_for(std::chrono::minutes(10));
}

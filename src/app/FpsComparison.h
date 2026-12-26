#pragma once

#include <cmath>

namespace rs::app {
struct FpsComparison {
    double before = 0, after = 0, elapsed = 0;
    unsigned frames = 0;
    int slot = 0;
    void Start(int target) {
        slot = target;
        elapsed = -5000; // Discard the first five seconds after returning to the game.
        frames = 0;
    }
    void Add(double ms) {
        if (!slot || !std::isfinite(ms) || ms <= 0) return;
        if (elapsed < 0) {
            elapsed += ms;
            if (elapsed >= 0) elapsed = 0;
            return;
        }
        elapsed += ms;
        ++frames;
        if (elapsed >= 30000) {
            if (slot == 1) { before = frames * 1000.0 / elapsed; after = 0; }
            else after = frames * 1000.0 / elapsed;
            slot = 0;
        }
    }
};
}

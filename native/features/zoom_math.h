// SPDX-License-Identifier: GPL-3.0-or-later
// Zoom calculations with no Windows dependencies
#pragma once
#include <cmath>
#include <cstdint>

namespace vareon {
constexpr float MinZoom = 1.5f, MaxZoom = 20.0f;

inline float ClampZoom(float amount) { return !(amount >= MinZoom) ? MinZoom : amount > MaxZoom ? MaxZoom : amount; }

// One scroll notch changes the zoom by the same proportion at any level
inline float ScrollZoom(float amount, int notches) { return ClampZoom(amount * std::pow(1.15f, (float)notches)); }

// Eases towards the target at the same speed whatever the frame rate
inline float Ease(float current, float target, float seconds) {
    float next = current + (target - current) * (1 - std::exp(-14 * seconds));
    return std::fabs(next - target) < 0.005f ? target : next;
}

// The game reads running totals from the mouse, so slowing or freezing it means keeping a second total.
// Reading the same report twice gives the same answer.
struct MouseAxis {
    bool started = false; int64_t last = 0; double shown = 0;
    // `keep` is the share of movement since the last reading that the game should see
    int64_t Filter(int64_t real, double keep) {
        if (!started) { started = true; last = real; shown = (double)real; }
        shown += (double)(real - last) * keep; last = real;
        return std::llround(shown);
    }
};
}

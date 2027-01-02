#pragma once

// Plain C++ (no il2cpp), so the tests build it too.
namespace Qamera2 {
    // A draw counts half a headset frame early, so timing jitter can't make it slip a frame.
    struct FramePacer {
        float accumulator = 0, sinceDraw = 0;

        // hz: 0 if unknown. Negative: don't draw now.
        float Step(int fps, float dt, float hz) {
            sinceDraw += dt;
            accumulator += dt;
            float const interval = 1.0f / float(fps);
            float const early = hz > 0 ? .5f / hz : 0;
            if (accumulator < interval - early) return -1;
            accumulator -= interval;
            if (accumulator > interval) accumulator = 0;
            float const step = sinceDraw;
            sinceDraw = 0;
            return step;
        }
    };
}

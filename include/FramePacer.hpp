#pragma once

// Plain C++ (no il2cpp): compiled into the mod and into the on-device tests.
namespace BeatCam {
    // When the cameras draw. A draw counts half a headset frame early, so when the refresh rate is
    // a multiple of the frame rate every Nth headset frame draws, evenly (timing jitter can't make
    // it slip a frame), and when the game falls behind the refresh rate, time still brings the frames.
    struct FramePacer {
        float accumulator = 0, sinceDraw = 0;

        // hz: the headset's refresh rate, 0 if unknown. The time since the last draw when this
        // frame draws, or a negative value.
        float Step(int fps, float dt, float hz) {
            sinceDraw += dt;
            accumulator += dt;
            float const interval = 1.0f / float(fps);
            float const early = hz > 0 ? .5f / hz : 0;
            if (accumulator < interval - early) return -1;
            accumulator -= interval;
            if (accumulator > interval) accumulator = 0;  // after a stall, start over instead of drawing a burst
            float const step = sinceDraw;
            sinceDraw = 0;
            return step;
        }
    };
}

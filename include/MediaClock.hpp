#pragma once

#include <cstdint>

namespace BeatCam {
    // Recording time: wall time since Start minus the time spent paused, so a paused game
    // leaves no gap in the video. Not thread-safe; Recording guards it.
    struct MediaClock {
        int64_t startNs = 0;
        int64_t pausedTotalNs = 0;
        int64_t pausedAtNs = -1;

        void Start(int64_t now) { *this = {now, 0, -1}; }
        bool Paused() const { return pausedAtNs >= 0; }
        void Pause(int64_t now) {
            if (!Paused()) pausedAtNs = now;
        }
        void Resume(int64_t now) {
            if (!Paused()) return;
            pausedTotalNs += now - pausedAtNs;
            pausedAtNs = -1;
        }
        int64_t Elapsed(int64_t now) const { return (Paused() ? pausedAtNs : now) - startNs - pausedTotalNs; }
    };
}

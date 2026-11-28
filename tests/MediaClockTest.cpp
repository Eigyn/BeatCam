// Runs on the Quest: scripts/test.ps1
#include <cstdio>

#include "MediaClock.hpp"

static int failures = 0;
static void Check(bool ok, char const* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        failures++;
    }
}

int main() {
    BeatCam::MediaClock c;
    c.Start(1000);
    Check(c.Elapsed(1500) == 500, "runs from start");

    c.Pause(2000);
    Check(c.Elapsed(2000) == 1000, "stops at pause");
    Check(c.Elapsed(9000) == 1000, "stands still while paused");
    c.Pause(3000);  // a second pause must not move the pause point
    c.Resume(5000);
    Check(c.Elapsed(5000) == 1000, "resumes where it paused");
    Check(c.Elapsed(6000) == 2000, "runs again after resume");
    c.Resume(7000);  // resume without pause is ignored
    Check(c.Elapsed(7000) == 3000, "ignores resume while running");

    c.Pause(8000);
    c.Resume(8500);
    Check(c.Elapsed(9000) == 4500, "adds up several pauses");

    c.Start(0);
    Check(!c.Paused() && c.Elapsed(10) == 10, "restart clears pauses");

    std::printf(failures ? "%d failed\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}

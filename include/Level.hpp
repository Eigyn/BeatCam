#pragma once

// What the hooks learned about the level being loaded. Main thread only.
namespace BeatCam::Level {
    inline bool is360 = false;
    // Some active camera shows walls transparent or hidden, so wall parts go on their own layers
    // (Camera2 HarmonyPatches/TransparentWalls.cs).
    inline bool relayerWalls = false;
}

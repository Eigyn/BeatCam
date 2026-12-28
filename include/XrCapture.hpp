#pragma once

#include <vector>

#include "RenderBridge.hpp"

// Shows BeatCam's frame to the headset's recorder, casting and streaming apps in place of the
// game's view, while the headset itself keeps showing the game. The frame goes in a head-locked
// OpenXR layer behind the game's layers, and the game's layers are marked hidden from capture
// (XR_FB_composition_layer_secure_content). Main thread only.
namespace BeatCam::XrCapture {
    // Queues the cameras' latest render (layers back to front, in a width x height frame).
    // portrait: the recorder or stream is set to portrait.
    void Show(std::vector<FrameLayer> layers, int width, int height, bool portrait);
    // Before the cameras' textures are released, when other cameras take over soon: capture keeps
    // BeatCam's last frame until the next Show, for a few seconds at most.
    void Hold();
    // BeatCam has nothing to show: capture shows the game again.
    void Stop();
    // The headset's display refresh rate in Hz, or 0 if unknown.
    float RefreshRate();
}

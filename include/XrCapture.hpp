#pragma once

#include <vector>

#include "RenderBridge.hpp"

// BeatCam's frame goes in a head-locked OpenXR layer behind the game's, which are marked hidden from capture
// (XR_FB_composition_layer_secure_content), so the headset keeps showing the game. Main thread only.
namespace BeatCam::XrCapture {
    void Show(std::vector<FrameLayer> layers, int width, int height, bool portrait);
    // Before the cameras' textures are released, when other cameras take over soon.
    void Hold();
    void Stop();
    // In Hz; 0 if unknown.
    float RefreshRate();
}

#pragma once

#include "AvatarSettings.hpp"

namespace BeatSaber::BeatAvatarSDK {
    class BeatAvatarVisualController;
}

namespace BeatCam::Avatar {
    void Start();
    void Apply(AvatarSettings const& settings);
    void Woke(BeatSaber::BeatAvatarSDK::BeatAvatarVisualController* avatar);
    // For one camera's render. The headset draws last, so finish with Unhide and ShowTo(Headset).
    void ShowTo(AvatarViewer viewer);
    void HideAll();
    void Unhide();
}

#pragma once

#include <functional>

#include "HMUI/FlowCoordinator.hpp"

// The movement script studio: the game's Default Environment loaded around the menu, with the
// studio's screens over parent. Main thread.
namespace BeatCam::Studio {
    // onExit runs once the menu is back. False if the studio could not open.
    bool Enter(HMUI::FlowCoordinator* parent, std::function<void()> onExit);
    // From Enter until the menu is back; the level loaded for the environment gets no spectator.
    bool Active();
}

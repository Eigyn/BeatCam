#pragma once

#include <functional>

#include "HMUI/FlowCoordinator.hpp"
#include "UnityEngine/GameObject.hpp"
#include "UnityEngine/Transform.hpp"

// The Avatar Settings menu: its own screens over BeatCam's settings, in the current scene. Main thread.
namespace BeatCam::AvatarMenu {
    // showPreview opens the camera preview on the given screen and returns its panel. The menu closes both
    // before parent is back, so parent must have closed its own preview. False if the menu could not open.
    bool Open(HMUI::FlowCoordinator* parent, std::function<UnityEngine::GameObject*(UnityEngine::Transform*)> showPreview);
}

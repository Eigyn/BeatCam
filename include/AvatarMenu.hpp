#pragma once

#include <functional>

#include "HMUI/FlowCoordinator.hpp"
#include "UnityEngine/GameObject.hpp"
#include "UnityEngine/Transform.hpp"

namespace BeatCam::AvatarMenu {
    // There is only one camera preview, so parent has to close its own first.
    bool Open(HMUI::FlowCoordinator* parent, std::function<UnityEngine::GameObject*(UnityEngine::Transform*)> showPreview);
}

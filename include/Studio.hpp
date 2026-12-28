#pragma once

#include <functional>

#include "HMUI/FlowCoordinator.hpp"

namespace BeatCam::Studio {
    bool Enter(HMUI::FlowCoordinator* parent, std::function<void()> onExit);
    bool Active();
}

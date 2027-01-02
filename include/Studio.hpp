#pragma once

#include <functional>

#include "HMUI/FlowCoordinator.hpp"

namespace Qamera2::Studio {
    bool Enter(HMUI::FlowCoordinator* parent, std::function<void()> onExit);
    bool Active();
}

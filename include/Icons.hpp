#pragma once

#include "UnityEngine/Sprite.hpp"

namespace BeatCam::Icons {
    UnityEngine::Sprite* Magnifier(bool magnified);
    UnityEngine::Sprite* Undo();
    UnityEngine::Sprite* Redo();
    UnityEngine::Sprite* CameraNames(bool on);
}

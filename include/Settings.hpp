#pragma once

#include "UnityEngine/Component.hpp"

namespace BeatCam::Settings {
    void Register();

    // BSML builds canvases on the default layer, where cameras with UI hidden still show them: call this after building.
    void MoveCanvasesToUI(UnityEngine::Component* root);
}

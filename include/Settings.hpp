#pragma once

#include "UnityEngine/Component.hpp"

namespace BeatCam::Settings {
    void Register();

    // BSML builds canvases on the default layer, so cameras with UI hidden still showed them. main.cpp moves
    // each screen's when it activates; what is built later needs this again.
    void MoveCanvasesToUI(UnityEngine::Component* root);
}

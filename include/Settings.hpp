#pragma once

#include "UnityEngine/Component.hpp"

namespace BeatCam::Settings {
    // Adds the BeatCam button to the main menu.
    void Register();

    // BSML builds screens and dialogs (ours and other mods') on the default layer, and Unity shows
    // or hides UI by its canvas's layer, so cameras with UI hidden still showed them. Moves every
    // default-layer canvas under root to the game's UI layer; other layers are left alone.
    void MoveCanvasesToUI(UnityEngine::Component* root);
}

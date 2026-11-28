#pragma once

#include <map>
#include <string>
#include <vector>

#include "CameraConfig.hpp"
#include "MovementScript.hpp"
#include "Scenes.hpp"

namespace BeatCam {
    // Camera2's layout under Mods/BeatCam/: Cameras/<name>.json, Scenes.json and
    // MovementScripts/<name>.json, so a PC Camera2 folder can be copied over as is.
    struct CameraSetup {
        std::vector<CameraConfig> cameras;
        ScenesConfig scenes;
        std::map<std::string, MovementScript> scripts;  // the ones the cameras name
    };

    // Read fresh at every song start, like BeatCam.json. Writes a default camera and
    // Scenes.json when there are none; never rewrites existing files.
    CameraSetup LoadCameraSetup();
}

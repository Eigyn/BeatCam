#pragma once

#include <functional>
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

    // Read fresh at every song start, like BeatCam.json. Initializes a fresh setup
    // with a default camera and Scenes.json.
    CameraSetup LoadCameraSetup();
    // Every script in MovementScripts/, nullopt for one that does not parse.
    std::map<std::string, std::optional<MovementScript>> LoadMovementScripts();

    bool AddCamera(std::string const& name);
    bool RenameCamera(std::string const& name, std::string const& replacement);
    bool DeleteCamera(std::string const& name);
    std::optional<CameraConfig> UpdateCamera(std::string const& name, std::function<void(CameraConfig&)> const& change);

    // An empty name in this group is never a scene identifier.
    bool SetSceneCamera(bool custom, std::string const& scene, std::string const& camera, bool assigned);
    bool AddCustomScene(std::string const& name);

    // A manual scene selection lasts for this session and is shared by the menu and song rigs.
    std::string const& SelectedCustomScene();
    void SelectCustomScene(std::string name);
    std::vector<CameraConfig> CamerasFor(CameraSetup const& setup, std::vector<SceneType> const& candidates);
}

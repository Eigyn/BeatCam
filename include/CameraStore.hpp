#pragma once

#include <functional>
#include <map>
#include <string>
#include <vector>

#include "CameraConfig.hpp"
#include "MovementScript.hpp"
#include "Scenes.hpp"

namespace BeatCam {
    // Camera2's layout: Cameras/<name>.json, Scenes.json and MovementScripts/<name>.json, so a PC Camera2
    // folder can be copied over as is.
    struct CameraSetup {
        std::vector<CameraConfig> cameras;
        ScenesConfig scenes;
        std::map<std::string, MovementScript> scripts;  // the ones the cameras name
    };

    // Read fresh at every song start, like BeatCam.json. A fresh setup gets a default camera and Scenes.json.
    // LoadCameras before LoadScenes: a missing Scenes.json, which LoadScenes writes, marks the fresh setup.
    std::vector<CameraConfig> LoadCameras();
    ScenesConfig LoadScenes();
    CameraSetup LoadCameraSetup();
    // nullopt for a script that does not parse.
    std::map<std::string, std::optional<MovementScript>> LoadMovementScripts();

    enum class CameraNameStatus { Available, Invalid, InUse, Unavailable };
    CameraNameStatus CheckCameraName(std::string const& name);
    // An empty name becomes the style's, numbered if that is taken.
    std::optional<std::string> AddCamera(std::string name, CameraStyle style, int layer);
    bool RenameCamera(std::string const& name, std::string const& replacement);
    bool DeleteCamera(std::string const& name);
    // Deletes every camera and custom scene; movement scripts stay.
    bool ResetCameraSetup();
    std::optional<CameraConfig> UpdateCamera(std::string const& name, std::function<void(CameraConfig&)> const& change);

    CameraNameStatus CheckScriptName(std::string const& name);
    std::optional<std::string> CreateMovementScript();
    bool SaveMovementScript(std::string const& name, MovementScript const& script);
    std::optional<std::string> CloneMovementScript(std::string const& name);
    // Cameras using the script follow a rename and drop it on delete.
    bool RenameMovementScript(std::string const& name, std::string const& replacement);
    bool DeleteMovementScript(std::string const& name);

    bool SetSceneCamera(bool custom, std::string const& scene, std::string const& camera, bool assigned);
    bool AddCustomScene(std::string const& name);

    // Kept until the game restarts; empty picks the scene automatically.
    std::string const& SelectedCustomScene();
    void SelectCustomScene(std::string name);
    std::vector<CameraConfig> CamerasFor(CameraSetup const& setup, std::vector<SceneType> const& candidates);
}

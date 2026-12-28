#pragma once

#include <functional>
#include <map>
#include <string>
#include <vector>

#include "CameraConfig.hpp"
#include "MovementScript.hpp"
#include "Scenes.hpp"

namespace BeatCam {
    // Camera2's folder layout, so a PC Camera2 folder can be copied over as is.
    struct CameraSetup {
        std::vector<CameraConfig> cameras;
        ScenesConfig scenes;
        std::map<std::string, MovementScript> scripts;
    };

    // LoadCameras before LoadScenes: a missing Scenes.json, which LoadScenes writes, marks a fresh setup.
    std::vector<CameraConfig> LoadCameras();
    ScenesConfig LoadScenes();
    CameraSetup LoadCameraSetup();
    std::map<std::string, std::optional<MovementScript>> LoadMovementScripts();

    enum class CameraNameStatus { Available, Invalid, InUse, Unavailable };
    CameraNameStatus CheckCameraName(std::string const& name);
    std::optional<std::string> AddCamera(std::string name, CameraStyle style, int layer);
    bool RenameCamera(std::string const& name, std::string const& replacement);
    bool DeleteCamera(std::string const& name);
    bool ResetCameraSetup();
    std::optional<CameraConfig> UpdateCamera(std::string const& name, std::function<void(CameraConfig&)> const& change);

    CameraNameStatus CheckScriptName(std::string const& name);
    std::optional<std::string> CreateMovementScript();
    bool SaveMovementScript(std::string const& name, MovementScript const& script);
    std::optional<std::string> CloneMovementScript(std::string const& name);
    bool RenameMovementScript(std::string const& name, std::string const& replacement);
    bool DeleteMovementScript(std::string const& name);

    bool SetSceneCamera(bool custom, std::string const& scene, std::string const& camera, bool assigned);
    bool AddCustomScene(std::string const& name);

    std::string const& SelectedCustomScene();
    void SelectCustomScene(std::string name);
    std::vector<CameraConfig> CamerasFor(CameraSetup const& setup, std::vector<SceneType> const& candidates);
}

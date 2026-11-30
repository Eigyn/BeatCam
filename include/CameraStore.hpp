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

    enum class CameraNameStatus { Available, Invalid, InUse, Unavailable };
    CameraNameStatus CheckCameraName(std::string const& name);
    // An empty request uses the style name and the first free numeric suffix if needed.
    std::optional<std::string> AddCamera(std::string name, CameraStyle style, int layer);
    bool RenameCamera(std::string const& name, std::string const& replacement);
    bool DeleteCamera(std::string const& name);
    // Back to a fresh install: only the default camera and scenes. Movement scripts stay.
    bool ResetCameraSetup();
    std::optional<CameraConfig> UpdateCamera(std::string const& name, std::function<void(CameraConfig&)> const& change);

    // Movement script files, named by the camera rules.
    CameraNameStatus CheckScriptName(std::string const& name);
    // "Movement Script N" holding DefaultMovementScript.
    std::optional<std::string> CreateMovementScript();
    // Writes an edited script over its file, keeping the file's other keys.
    bool SaveMovementScript(std::string const& name, MovementScript const& script);
    // "<name> - Copy", then " - Copy 2" and so on.
    std::optional<std::string> CloneMovementScript(std::string const& name);
    // Cameras using the script follow a rename and drop it on delete.
    bool RenameMovementScript(std::string const& name, std::string const& replacement);
    bool DeleteMovementScript(std::string const& name);

    // An empty name in this group is never a scene identifier.
    bool SetSceneCamera(bool custom, std::string const& scene, std::string const& camera, bool assigned);
    bool AddCustomScene(std::string const& name);

    // A manual scene selection lasts for this session and is shared by the menu and song rigs.
    std::string const& SelectedCustomScene();
    void SelectCustomScene(std::string name);
    std::vector<CameraConfig> CamerasFor(CameraSetup const& setup, std::vector<SceneType> const& candidates);
}

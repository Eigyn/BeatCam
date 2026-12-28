#pragma once

#include <map>
#include <string>
#include <vector>

// Plain C++ (no il2cpp): compiled into the mod and into the on-device tests.
namespace BeatCam {
    // Ported from Camera2 Configuration/SceneSettings.cs and Managers/ScenesManager.cs (MIT).
    // kSceneNames, in the enum's order, are the names in Scenes.json.
    enum class SceneType { Menu, MultiplayerMenu, Playing, Playing360, PlayingModmap, PlayingMulti, SpectatingMulti, Replay, FPFC };
    constexpr char const* kSceneNames[] = {"Menu", "MultiplayerMenu", "Playing", "Playing360", "PlayingModmap",
                                           "PlayingMulti", "SpectatingMulti", "Replay", "FPFC"};

    struct ScenesConfig {
        std::map<SceneType, std::vector<std::string>> scenes;
        std::map<std::string, std::vector<std::string>> customScenes;
        bool usable = true;  // false: not an object, or a scene group in it isn't one, so the scene toggles can't edit it
    };

    ScenesConfig ParseScenes(std::string const& json);
    std::string DefaultScenesJson();

    // The first candidate scene naming an existing camera wins; otherwise Menu, where an empty list means
    // every camera (Camera2's FindSceneToUse and SwitchToScene).
    std::vector<std::string> ResolveCameras(ScenesConfig const& config, std::vector<SceneType> const& candidates,
                                            std::vector<std::string> const& existing);
}

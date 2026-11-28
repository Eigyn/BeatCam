#pragma once

#include <map>
#include <string>
#include <vector>

// Plain C++ (no il2cpp): compiled into the mod and into the on-device tests.
namespace BeatCam {
    // Ported from Camera2 Configuration/SceneSettings.cs and Managers/ScenesManager.cs (MIT).
    // Same names and order as Camera2's Scenes.json; BeatCam currently resolves only the
    // in-song ones.
    enum class SceneType { Menu, MultiplayerMenu, Playing, Playing360, PlayingModmap, PlayingMulti, SpectatingMulti, Replay, FPFC };
    constexpr char const* kSceneNames[] = {"Menu", "MultiplayerMenu", "Playing", "Playing360", "PlayingModmap",
                                           "PlayingMulti", "SpectatingMulti", "Replay", "FPFC"};

    struct ScenesConfig {
        std::map<SceneType, std::vector<std::string>> scenes;
        std::map<std::string, std::vector<std::string>> customScenes;
    };

    ScenesConfig ParseScenes(std::string const& json);
    // Every scene type with an empty camera list, as Camera2 writes a fresh Scenes.json.
    std::string DefaultScenesJson();

    // Camera2's FindSceneToUse + SwitchToScene: the first candidate scene naming at least one
    // existing camera wins; otherwise Menu, where an empty list means every camera.
    std::vector<std::string> ResolveCameras(ScenesConfig const& config, std::vector<SceneType> const& candidates,
                                            std::vector<std::string> const& existing);
}

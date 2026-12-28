#pragma once

#include <map>
#include <string>
#include <vector>

// Plain C++ (no il2cpp), so the tests build it too.
namespace BeatCam {
    // Ported from Camera2 Configuration/SceneSettings.cs and Managers/ScenesManager.cs (MIT).
    // kSceneNames has the enum's order.
    enum class SceneType { Menu, MultiplayerMenu, Playing, Playing360, PlayingModmap, PlayingMulti, SpectatingMulti, Replay, FPFC };
    constexpr char const* kSceneNames[] = {"Menu", "MultiplayerMenu", "Playing", "Playing360", "PlayingModmap",
                                           "PlayingMulti", "SpectatingMulti", "Replay", "FPFC"};

    struct ScenesConfig {
        std::map<SceneType, std::vector<std::string>> scenes;
        std::map<std::string, std::vector<std::string>> customScenes;
        bool usable = true;
    };

    ScenesConfig ParseScenes(std::string const& json);
    std::string DefaultScenesJson();

    std::vector<std::string> ResolveCameras(ScenesConfig const& config, std::vector<SceneType> const& candidates,
                                            std::vector<std::string> const& existing);
}

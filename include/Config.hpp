#pragma once

#include <functional>
#include <optional>
#include <string>

#include "AvatarSettings.hpp"

namespace BeatCam {
    enum class PreviewVisibility { Hidden, Menus, MenusAndSongs };

    // BeatCam.json. Read fresh at every song start, so it can be edited over adb between songs.
    struct Config {
        bool enabled = false;  // record every song
        bool renderEnabled = true;  // only in the file. false: songs aren't recorded, like enabled
        bool audio = true;
        bool microphone = false;     // needs the game patched with microphone access
        int gameVolume = 100;        // percent, 0..100
        int microphoneVolume = 200;  // percent, 0..400: the headset mic records much quieter than the game
        PreviewVisibility preview = PreviewVisibility::Hidden;
        bool cameraNames = true;
        bool portrait = false;  // the previews mark the canvas's middle 9:16, and BeatCam's videos are that part alone
        int width = 1280;       // the canvas, one of CanvasLayout::kSizes
        int height = 720;
        int fps = 30;
        int bitrate = 8'000'000;
        std::string outputDir = "/sdcard/Oculus/VideoShots";
        AvatarSettings avatar;
    };

    std::string const& DataDir();
    Config LoadConfig();
    std::optional<Config> UpdateConfig(std::function<void(Config&)> const& change);
    bool ResetConfig();
}

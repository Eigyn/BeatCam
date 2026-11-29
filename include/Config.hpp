#pragma once

#include <string>

namespace BeatCam {
    enum class PreviewVisibility { Hidden, Menus, MenusAndSongs };

    // BeatCam.json in the mod data folder: output and recording settings (cameras are in
    // Cameras/, see CameraStore). Read fresh at every song start, so it can be
    // edited over adb between songs.
    struct Config {
        bool enabled = true;
        // false: no spectator render or recording, only frame-time stats (baseline for S1).
        bool renderEnabled = true;
        bool audio = true;
        // Mix the headset microphone into recordings; needs the game patched with microphone access.
        bool microphone = false;
        // Percent. The headset mic records much quieter than the game, hence the boost.
        int gameVolume = 100;        // 0..100
        int microphoneVolume = 200;  // 0..400
        PreviewVisibility preview = PreviewVisibility::Hidden;
        // The headset's recorder or stream is set to portrait: the middle of BeatCam's frame fills it.
        bool portraitCapture = false;
        // The previews mark what a portrait recorder or stream would show.
        bool showPortrait = false;
        // The canvas, one of CanvasLayout::kSizes.
        int width = 1280;
        int height = 720;
        int fps = 30;
        int bitrate = 8'000'000;
        std::string outputDir = "/sdcard/Oculus/VideoShots";
    };

    std::string const& DataDir();
    Config LoadConfig();
    bool SaveConfig(Config const& config);
    // Rewrites BeatCam.json with only the defaults.
    bool ResetConfig();
}

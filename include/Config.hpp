#pragma once

#include <string>

namespace BeatCam {
    // BeatCam.json in the mod data folder. Read fresh at every song start, so it can be
    // edited over adb between songs.
    struct Config {
        bool enabled = true;
        // false: no spectator render or recording, only frame-time stats (baseline for S1).
        bool renderEnabled = true;
        bool audio = true;
        int width = 1280;
        int height = 720;
        int fps = 30;
        int bitrate = 8'000'000;
        float fov = 70.0f;
        float position[3] = {0.0f, 1.8f, -2.8f};
        float rotation[3] = {12.0f, 0.0f, 0.0f};
        std::string outputDir = "/sdcard/Oculus/VideoShots";
    };

    std::string const& DataDir();
    Config LoadConfig();
    void SaveConfig(Config const& config);
}

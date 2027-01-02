#pragma once

#include <filesystem>
#include <functional>
#include <optional>
#include <string>

#include "AvatarSettings.hpp"

namespace Qamera2 {
    enum class PreviewVisibility { Hidden, Menus, MenusAndSongs };

    struct Config {
        bool enabled = false;  // record every song
        bool renderEnabled = true;  // only in the file
        bool audio = true;
        bool microphone = false;
        int gameVolume = 100;
        int microphoneVolume = 200;  // percent, up to 400: the headset mic records much quieter than the game
        PreviewVisibility preview = PreviewVisibility::Hidden;
        bool cameraNames = true;
        bool portrait = false;
        int width = 1280;
        int height = 720;
        int fps = 30;
        int bitrate = 8'000'000;
        std::string outputDir = "/sdcard/Oculus/VideoShots";
        AvatarSettings avatar;
    };

    std::string const& DataDir();
    // Copies another data folder's settings, unless the new folder is there already.
    void ImportData(std::filesystem::path const& from, std::filesystem::path const& to);
    Config LoadConfig();
    std::optional<Config> UpdateConfig(std::function<void(Config&)> const& change);
    bool ResetConfig();
}

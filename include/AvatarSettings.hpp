#pragma once

#include <array>
#include <iterator>

#include "JsonFile.hpp"

// Plain C++ (no il2cpp), so the tests build it too.
namespace BeatCam {
    enum class AvatarContext { Menus, Gameplay, MenusAndGameplay };

    // In the order the menu lists them. Hair is the game's "head top", which includes hats.
    enum class AvatarPart { Head, Hair, Eyes, Mouth, Glasses, FacialHair, Body, LeftHand, RightHand };
    constexpr char const* kAvatarPartKeys[]{"head", "hair", "eyes", "mouth", "glasses", "facialHair", "body", "leftHand", "rightHand"};
    using AvatarParts = std::array<bool, std::size(kAvatarPartKeys)>;

    // Who sees the avatar. Each has its own parts, as a headset and a first person camera share a pose
    // but not what they show. Attached cameras count as Positionable, as everywhere but in their file.
    enum class AvatarViewer { Headset, FirstPerson, Positionable };
    constexpr char const* kAvatarViewerKeys[]{"xr", "firstPerson", "positionable"};

    constexpr float kAvatarScaleMin = .5f, kAvatarScaleMax = 3, kAvatarScaleStep = .1f;
    constexpr int kAvatarScaleSteps = 26;  // both ends included

    // The nearest tenth in range: sliders and files give values like 1.1000001.
    float SnapAvatarScale(double scale);

    // The "avatar" object in BeatCam.json.
    struct AvatarSettings {
        bool enabled = false;
        AvatarContext showIn = AvatarContext::MenusAndGameplay;
        float scale = 1;
        // Without the head where it would surround the view.
        std::array<AvatarParts, std::size(kAvatarViewerKeys)> parts{{
            {false, false, false, false, false, false, true, true, true},
            {false, false, false, false, false, false, true, true, true},
            {true, true, true, true, false, false, true, true, true},
        }};

        bool& Shows(AvatarViewer viewer, AvatarPart part) { return parts[int(viewer)][int(part)]; }
        bool Shows(AvatarViewer viewer, AvatarPart part) const { return parts[int(viewer)][int(part)]; }
        bool operator==(AvatarSettings const&) const = default;
    };

    // config: BeatCam.json's root object. Missing or invalid values keep their defaults, and keys BeatCam
    // doesn't know stay in the file.
    AvatarSettings ReadAvatar(rapidjson::Value const& config);
    void WriteAvatar(rapidjson::Document& config, AvatarSettings const& settings);
}

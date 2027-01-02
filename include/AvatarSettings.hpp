#pragma once

#include <array>
#include <iterator>

#include "JsonFile.hpp"

// Plain C++ (no il2cpp), so the tests build it too.
namespace Qamera2 {
    enum class AvatarContext { Menus, Gameplay, MenusAndGameplay };
    enum class AvatarGlasses { None, Glasses, Sunglasses };
    enum class AvatarFacialHair { None, Beard, Moustache1, Moustache2 };

    // Avatar.cpp and AvatarMenu.cpp list the parts in this order too.
    enum class AvatarPart { Head, Hair, Eyes, Glasses, FacialHair, Body, LeftHand, RightHand };
    constexpr char const* kAvatarPartKeys[]{"head", "hair", "eyes", "glasses", "facialHair", "body", "leftHand", "rightHand"};
    using AvatarParts = std::array<bool, std::size(kAvatarPartKeys)>;

    enum class AvatarViewer { Headset, FirstPerson, Positionable };
    constexpr char const* kAvatarViewerKeys[]{"xr", "firstPerson", "positionable"};

    constexpr float kAvatarScaleMin = .5f, kAvatarScaleMax = 3, kAvatarScaleStep = .1f;
    constexpr int kAvatarScaleSteps = 26;

    float SnapAvatarScale(double scale);

    struct AvatarSettings {
        bool enabled = false;
        AvatarContext showIn = AvatarContext::MenusAndGameplay;
        float scale = 1;
        AvatarGlasses glasses = AvatarGlasses::None;
        AvatarFacialHair facialHair = AvatarFacialHair::None;
        std::array<AvatarParts, std::size(kAvatarViewerKeys)> parts{{
            {false, false, false, false, false, true, true, true},
            {false, false, false, false, false, true, true, true},
            {true, true, true, false, false, true, true, true},
        }};

        bool& Shows(AvatarViewer viewer, AvatarPart part) { return parts[int(viewer)][int(part)]; }
        bool Shows(AvatarViewer viewer, AvatarPart part) const { return parts[int(viewer)][int(part)]; }
        bool operator==(AvatarSettings const&) const = default;
    };

    AvatarSettings ReadAvatar(rapidjson::Value const& config);
    void WriteAvatar(rapidjson::Document& config, AvatarSettings const& settings);
}

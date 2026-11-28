#pragma once

#include "CameraConfig.hpp"

// Plain C++ (no il2cpp): compiled into the mod and into the on-device tests.
namespace BeatCam {
    // Ported from Camera2 Utils/VisibilityMasks.cs (MIT): the game layers BeatCam toggles.
    namespace Layer {
        constexpr int ThirdPerson = 3, Floor = 4, UI = 5, FirstPerson = 6, Notes = 8, Debris = 9, Avatar = 10, Walls = 11,
                      Sabers = 12, CutParticles = 16, CustomNotes = 24, WallTextures = 25, PlayerPlatform = 28;
        // Layers other Quest mods use to show objects only in the headset or only on spectator
        // cameras (the CameraUtils convention; numbers only, no code taken).
        constexpr int HmdOnly = 17, DesktopOnly = 18, AlwaysVisible = 21, DesktopOnlyAndReflected = 23,
                      HmdOnlyAndReflected = 24, AlwaysVisibleAndReflected = 26;
    }

    constexpr int Bit(int layer) { return 1 << layer; }

    constexpr int kControlledLayers = Bit(Layer::ThirdPerson) | Bit(Layer::Floor) | Bit(Layer::UI) | Bit(Layer::FirstPerson) |
                                      Bit(Layer::Notes) | Bit(Layer::Debris) | Bit(Layer::Avatar) | Bit(Layer::Walls) |
                                      Bit(Layer::Sabers) | Bit(Layer::CutParticles) | Bit(Layer::CustomNotes) |
                                      Bit(Layer::WallTextures) | Bit(Layer::PlayerPlatform);

    // Ported from Camera2 CameraSettings.ApplyLayerBitmask (MIT). gameMask: the headset
    // camera's culling mask, which supplies "everything else".
    constexpr int BuildCullingMask(int gameMask, CameraConfig const& c) {
        auto const& v = c.visible;
        int m = v.everythingElse ? (gameMask & ~kControlledLayers) : 0;
        if (v.walls == WallVisibility::Visible) {
            m |= Bit(Layer::Walls) | Bit(Layer::WallTextures);
        } else if (v.walls == WallVisibility::Transparent) {
            m |= Bit(Layer::Walls);
        }
        // shortcut: ForceCustomNotes shows the normal notes; Camera2's custom-note layer is the
        // HMD-only layer on Quest. Revisit with a Quest custom notes mod that marks its notes.
        if (v.notes != NoteVisibility::Hidden) m |= Bit(Layer::Notes);
        if (v.avatar != AvatarVisibility::Hidden) {
            m |= Bit(Layer::Avatar);
            bool const firstPersonModel = c.type == CameraType::FirstPerson && v.avatar != AvatarVisibility::ForceVisibleInFP;
            m |= Bit(firstPersonModel ? Layer::FirstPerson : Layer::ThirdPerson);
        }
        if (v.floor) m |= Bit(Layer::Floor) | Bit(Layer::PlayerPlatform);
        if (v.debris) m |= Bit(Layer::Debris);
        if (v.cutParticles) m |= Bit(Layer::CutParticles);
        if (v.sabers) m |= Bit(Layer::Sabers);
        if (v.ui) m |= Bit(Layer::UI);
        m &= ~(Bit(Layer::HmdOnly) | Bit(Layer::HmdOnlyAndReflected));
        m |= Bit(Layer::DesktopOnly) | Bit(Layer::DesktopOnlyAndReflected) | Bit(Layer::AlwaysVisible) |
             Bit(Layer::AlwaysVisibleAndReflected);
        return m;
    }
}

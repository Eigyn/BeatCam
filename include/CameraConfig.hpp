#pragma once

#include <limits>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

#include "Canvas.hpp"

// Plain C++ (no il2cpp), so the tests build it too.
namespace Qamera2 {
    // Ported from Camera2 Configuration/CameraSettings.cs (MIT). The names and defaults match its JSON.
    enum class CameraType { FirstPerson, Attached, Positionable };
    enum class CameraStyle { Default, Side, Back, ThirdPerson, Avatar };
    enum class WallVisibility { Visible, Transparent, Hidden };
    enum class NoteVisibility { Hidden, Visible, ForceCustomNotes };
    enum class AvatarVisibility { Hidden, Visible, ForceVisibleInFP };

    struct Range {
        float min = -std::numeric_limits<float>::infinity();
        float max = std::numeric_limits<float>::infinity();
        bool IsSet() const { return min != -std::numeric_limits<float>::infinity() || max != std::numeric_limits<float>::infinity(); }
        bool operator==(Range const&) const = default;
    };

    struct CameraConfig {
        std::string name;
        CameraType type = CameraType::FirstPerson;
        float fov = 90.0f;
        int layer = 0;
        bool orthographic = false;
        float farZ = 5000.0f;
        float nearZ = -1.0f;  // negative: keep the game camera's

        struct {
            WallVisibility walls = WallVisibility::Visible;
            bool debris = true;
            bool ui = true;
            AvatarVisibility avatar = AvatarVisibility::Visible;
            bool excludeAvatars = false;
            bool floor = true;
            bool cutParticles = true;
            NoteVisibility notes = NoteVisibility::Visible;
            bool everythingElse = true;
            bool sabers = true;
        } visible;

        CanvasLayout::Area viewRect;  // CanvasLayout::Fit before use

        struct {
            float position = 10.0f;
            float rotation = 4.0f;
            bool pivotingOffset = true;
            Range posX, posY, posZ, rotX, rotY, rotZ;
        } smoothFollow;

        struct {
            bool enabled = true;
            float smoothing = 10.0f;
        } follow360;

        struct {
            std::vector<std::string> scripts;
            bool fromOrigin = true;
        } movement;

        float targetPos[3] = {0, 0, 0};
        float targetRot[3] = {0, 0, 0};
    };

    // The drawing order: low layers first, and equal ones by name.
    inline bool DrawsBefore(CameraConfig const& a, CameraConfig const& b) {
        return std::tie(a.layer, a.name) < std::tie(b.layer, b.name);
    }

    std::optional<CameraConfig> ParseCamera(std::string const& name, std::string const& json, std::string* error);
    // Writes only what changed, so the file keeps the Camera2 settings Qamera2 doesn't know.
    std::optional<std::string> PatchCameraJson(std::string const& json, CameraConfig const& before, CameraConfig const& after);
    std::string DefaultCameraJson();
    std::optional<std::string> CameraStyleJson(CameraStyle style, int layer);

    Range ParseRange(std::string const& text);
}

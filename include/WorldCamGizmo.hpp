#pragma once

#include "GlobalNamespace/VRController.hpp"
#include "UnityEngine/GameObject.hpp"
#include "UnityEngine/Material.hpp"
#include "UnityEngine/Color.hpp"
#include "UnityEngine/Pose.hpp"

namespace BeatCam {
    // An unlit material in the game's glowing shader (alpha 0: no bloom), or null if the shader is missing.
    UnityEngine::Material* GlowingMaterial(UnityEngine::Color color);

    class WorldCamGizmo {
       public:
        enum class Change { Idle, Moving, Released };

        explicit WorldCamGizmo(UnityEngine::Pose pose);
        ~WorldCamGizmo();
        WorldCamGizmo(WorldCamGizmo const&) = delete;
        WorldCamGizmo& operator=(WorldCamGizmo const&) = delete;

        // The handle's root, for things that move with it. On BeatCam's HMD-only layer.
        UnityEngine::Transform* Root() const;
        UnityEngine::Pose Pose() const;
        void SetPose(UnityEngine::Pose pose);
        Change Update();

       private:
        void Highlight(bool on);

        struct Hand {
            SafePtrUnity<GlobalNamespace::VRController> controller;
            bool armed = false;
        };

        SafePtrUnity<UnityEngine::GameObject> handle;
        SafePtrUnity<UnityEngine::Material> materials[2];  // body, lens
        Hand hands[2];
        int grabbed = -1;
        bool highlighted = false;
        UnityEngine::Vector3 localPosition{0, 0, 0};
        UnityEngine::Quaternion localRotation{0, 0, 0, 1};
    };
}

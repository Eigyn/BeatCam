#pragma once

#include "GlobalNamespace/VRController.hpp"
#include "UnityEngine/GameObject.hpp"
#include "UnityEngine/Material.hpp"
#include "UnityEngine/Pose.hpp"

namespace BeatCam {
    class WorldCamGizmo {
       public:
        enum class Change { Idle, Moving, Released };

        explicit WorldCamGizmo(UnityEngine::Pose pose);
        ~WorldCamGizmo();
        WorldCamGizmo(WorldCamGizmo const&) = delete;
        WorldCamGizmo& operator=(WorldCamGizmo const&) = delete;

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

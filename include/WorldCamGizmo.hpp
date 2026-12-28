#pragma once

#include "UnityEngine/Color.hpp"
#include "UnityEngine/Material.hpp"
#include "UnityEngine/Pose.hpp"
#include "UnityEngine/Renderer.hpp"
#include "UnityEngine/Transform.hpp"

namespace BeatCam {
    // In the game's glowing shader, unlit (alpha 0: no bloom). Null if the shader is missing.
    UnityEngine::Material* GlowingMaterial(UnityEngine::Color color);

    // A grabbable camera model in the world, on BeatCam's HMD-only layer.
    class WorldCamGizmo {
       public:
        enum class Change { Idle, Moving, Released };

        // The left and right controllers, read once a frame for every handle.
        struct Hands {
            struct {
                bool valid = false;
                float trigger = 0;
                UnityEngine::Vector3 position{0, 0, 0}, forward{0, 0, 1};
                UnityEngine::Quaternion rotation{0, 0, 0, 1};
            } hand[2];
        };
        static Hands ReadHands();

        explicit WorldCamGizmo(UnityEngine::Pose pose);
        ~WorldCamGizmo();
        WorldCamGizmo(WorldCamGizmo const&) = delete;
        WorldCamGizmo& operator=(WorldCamGizmo const&) = delete;

        UnityEngine::Transform* Root() const { return root.ptr(); }
        UnityEngine::Pose Pose() const { return current; }
        void SetPose(UnityEngine::Pose pose);  // ignored while grabbed
        bool IsAimed() const { return highlighted; }
        Change Update(Hands const& hands);

       private:
        void Highlight(bool on);

        SafePtrUnity<UnityEngine::Transform> root;
        SafePtrUnity<UnityEngine::Renderer> body[2];  // the parts that change color
        UnityEngine::Pose current;                    // root's: nothing else moves it
        bool armed[2]{};
        int grabbed = -1;
        bool highlighted = false;
        UnityEngine::Vector3 localPosition{0, 0, 0};
        UnityEngine::Quaternion localRotation{0, 0, 0, 1};
    };
}

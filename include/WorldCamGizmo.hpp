#pragma once

#include "UnityEngine/Color.hpp"
#include "UnityEngine/Material.hpp"
#include "UnityEngine/Pose.hpp"
#include "UnityEngine/Renderer.hpp"
#include "UnityEngine/Transform.hpp"

namespace Qamera2 {
    // An alpha of 0 means no bloom. Null if the shader is missing.
    UnityEngine::Material* GlowingMaterial(UnityEngine::Color color);

    class WorldCamGizmo {
       public:
        enum class Change { Idle, Moving, Released };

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
        SafePtrUnity<UnityEngine::Renderer> body[2];
        UnityEngine::Pose current;
        bool armed[2]{};
        int grabbed = -1;
        bool highlighted = false;
        UnityEngine::Vector3 localPosition{0, 0, 0};
        UnityEngine::Quaternion localRotation{0, 0, 0, 1};
    };
}

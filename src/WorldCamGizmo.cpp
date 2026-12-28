#include "WorldCamGizmo.hpp"

#include "CullingMask.hpp"
#include "GlobalNamespace/VRController.hpp"
#include "PoseMath.hpp"
#include "UnityEngine/Collider.hpp"
#include "UnityEngine/GameObject.hpp"
#include "UnityEngine/PrimitiveType.hpp"
#include "UnityEngine/Resources.hpp"
#include "UnityEngine/Shader.hpp"
#include "UnityEngine/Time.hpp"
#include "UnityEngine/XR/XRNode.hpp"
#include "VRUIControls/VRPointer.hpp"
#include "logging.hpp"

using namespace UnityEngine;

namespace BeatCam {
    namespace {
        // Unity's default primitive material may be stripped from the game; BSML's screen handle
        // uses this game shader instead. Kept, as finding it searches every loaded shader.
        Shader* GlowingShader() {
            static SafePtrUnity<Shader> found;
            if (!found)
                for (auto shader : Resources::FindObjectsOfTypeAll<Shader*>())
                    if (shader->get_name() == "Custom/Glowing") {
                        found = shader;
                        break;
                    }
            return found ? found.ptr() : nullptr;
        }

        enum Look { Body, Lens, Aimed };

        // Shared by every handle, so Unity doesn't switch materials for each part of each keyframe's.
        // Made again when a scene change unloaded one that no handle was using.
        Material* HandleMaterial(Look look) {
            static Color const colors[]{Color(0.6f, 0.6f, 0.65f, 0), Color(0.2f, 0.6f, 1, 0), Color(1, 0.8f, 0.2f, 0)};
            static SafePtrUnity<Material> materials[3];
            auto& material = materials[look];
            if (!material) material = GlowingMaterial(colors[look]);
            return material ? material.ptr() : nullptr;
        }

        // The controllers the menu pointer uses (left, right).
        SafePtrUnity<GlobalNamespace::VRController> controllers[2];

        // Searches the scene, so only a new handle does this, and only when one of them is gone.
        void FindControllers() {
            if (controllers[0] && controllers[1]) return;
            for (auto& controller : controllers) controller.clear();
            for (auto pointer : Object::FindObjectsOfType<VRUIControls::VRPointer*>()) {
                if (!pointer->get_isActiveAndEnabled()) continue;
                controllers[0] = pointer->_leftVRController.ptr();
                controllers[1] = pointer->_rightVRController.ptr();
                if (controllers[0] || controllers[1]) break;
            }
            for (auto controller : Object::FindObjectsOfType<GlobalNamespace::VRController*>()) {
                if (controller->get_mouseMode()) continue;
                auto const node = controller->get_node();
                int const hand = node == XR::XRNode::LeftHand ? 0 : node == XR::XRNode::RightHand ? 1 : -1;
                if (hand >= 0 && !controllers[hand]) controllers[hand] = controller;
            }
        }

        // The frame whose trigger press already grabbed a handle: one press grabs one handle.
        int claimedFrame = -1;

        Renderer* AddPart(Transform* parent, Look look, PrimitiveType type, Vector3 position, Vector3 scale, Quaternion rotation) {
            auto part = GameObject::CreatePrimitive(type);
            part->set_layer(Layer::HmdOnly);
            if (auto collider = part->GetComponent<Collider*>()) Object::DestroyImmediate(collider);
            auto renderer = part->GetComponent<Renderer*>();
            if (auto material = HandleMaterial(look)) renderer->set_sharedMaterial(material);
            auto transform = part->get_transform();
            transform->SetParent(parent, false);
            transform->set_localPosition(position);
            transform->set_localScale(scale);
            transform->set_localRotation(rotation);
            return renderer;
        }
    }

    Material* GlowingMaterial(Color color) {
        auto shader = GlowingShader();
        if (!shader) {
            WARNING("Shader Custom/Glowing not found; BeatCam's handles and lines may be invisible");
            return nullptr;
        }
        auto material = Material::New_ctor(shader);
        material->SetColor("_Color", color);
        return material;
    }

    WorldCamGizmo::Hands WorldCamGizmo::ReadHands() {
        Hands hands;
        for (int i = 0; i < 2; ++i) {
            auto const& controller = controllers[i];
            if (!controller || !controller->_poseValid) continue;
            auto& hand = hands.hand[i];
            hand.valid = true;
            hand.trigger = controller->get_triggerValue();
            // The menu laser hangs off the view anchor; the tracked pose points about 20° away (BSML's
            // screen handle grabs with the anchor too).
            auto aim = controller->_viewAnchorTransform;
            if (!aim) aim = controller->get_transform();
            aim->GetPositionAndRotation(byref(hand.position), byref(hand.rotation));
            hand.forward = PoseMath::Rotate(hand.rotation, Vector3(0, 0, 1));
        }
        return hands;
    }

    WorldCamGizmo::WorldCamGizmo(UnityEngine::Pose pose) {
        auto handle = GameObject::New_ctor("BeatCam Camera Handle");
        handle->set_layer(Layer::HmdOnly);
        root = handle->get_transform().ptr();
        body[0] = AddPart(root.ptr(), Body, PrimitiveType::Cube, Vector3(0, 0, -0.10f), Vector3(0.29f, 0.18f, 0.20f),
                          Quaternion(0, 0, 0, 1));
        AddPart(root.ptr(), Lens, PrimitiveType::Cylinder, Vector3(0, 0, 0.025f), Vector3(0.15f, 0.045f, 0.15f),
                Quaternion::Euler(90, 0, 0));
        body[1] = AddPart(root.ptr(), Body, PrimitiveType::Cube, Vector3(-0.06f, 0.106f, -0.11f), Vector3(0.10f, 0.04f, 0.11f),
                          Quaternion(0, 0, 0, 1));
        SetPose(pose);
        FindControllers();
    }

    WorldCamGizmo::~WorldCamGizmo() {
        if (!root) return;
        auto handle = root->get_gameObject();
        handle->SetActive(false);
        Object::Destroy(handle);
    }

    void WorldCamGizmo::Highlight(bool on) {
        if (on == highlighted) return;
        highlighted = on;
        if (auto material = HandleMaterial(on ? Aimed : Body))
            for (auto& part : body) part->set_sharedMaterial(material);
    }

    void WorldCamGizmo::SetPose(UnityEngine::Pose pose) {
        if (grabbed >= 0) return;
        current = pose;
        root->SetPositionAndRotation(pose.position, pose.rotation);
    }

    WorldCamGizmo::Change WorldCamGizmo::Update(Hands const& hands) {
        using namespace PoseMath;
        if (grabbed >= 0) {
            auto const& hand = hands.hand[grabbed];
            if (!hand.valid || hand.trigger < 0.35f) {
                grabbed = -1;
                return Change::Released;
            }
            current = UnityEngine::Pose(Add(hand.position, Rotate(hand.rotation, localPosition)), Mul(hand.rotation, localRotation));
            root->SetPositionAndRotation(current.position, current.rotation);
            return Change::Moving;
        }

        bool aimed = false;
        for (int i = 0; i < 2; ++i) {
            auto const& hand = hands.hand[i];
            if (!hand.valid) continue;
            auto const delta = Sub(current.position, hand.position);
            float const distance = Dot(delta, hand.forward);
            float const offAxis2 = Dot(delta, delta) - distance * distance;
            bool const onHandle = distance >= 0 && distance <= 8 && offAxis2 <= 0.20f * 0.20f;
            aimed |= onHandle;
            if (hand.trigger < 0.35f) armed[i] = true;
            if (hand.trigger < 0.7f || !armed[i]) continue;
            armed[i] = false;
            int const frame = Time::get_frameCount();
            if (!onHandle || claimedFrame == frame) continue;
            claimedFrame = frame;
            auto const inverse = Quaternion::Inverse(hand.rotation);
            localPosition = Rotate(inverse, delta);
            localRotation = Mul(inverse, current.rotation);
            grabbed = i;
            Highlight(true);
            return Change::Moving;
        }
        Highlight(aimed);
        return Change::Idle;
    }
}

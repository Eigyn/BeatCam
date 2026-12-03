#include "WorldCamGizmo.hpp"

#include <array>

#include "CullingMask.hpp"
#include "UnityEngine/Collider.hpp"
#include "UnityEngine/Color.hpp"
#include "UnityEngine/PrimitiveType.hpp"
#include "UnityEngine/Renderer.hpp"
#include "UnityEngine/Resources.hpp"
#include "UnityEngine/Shader.hpp"
#include "UnityEngine/Time.hpp"
#include "UnityEngine/Transform.hpp"
#include "UnityEngine/XR/XRNode.hpp"
#include "VRUIControls/VRPointer.hpp"
#include "logging.hpp"

using namespace UnityEngine;

namespace BeatCam {
    namespace {
        // Alpha 0: no bloom glow. kAimed: a controller points at the handle.
        Color const kBody(0.6f, 0.6f, 0.65f, 0), kLens(0.2f, 0.6f, 1, 0), kAimed(1, 0.8f, 0.2f, 0);

        // Unity's default primitive material may be stripped from the game; BSML's screen handle
        // uses this game shader instead. Found once: a search of every loaded shader for each
        // handle and line adds up over a script's keyframes.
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

        // The controllers the menu pointer uses (left, right), kept while both last, for the same reason.
        std::array<GlobalNamespace::VRController*, 2> Controllers() {
            static SafePtrUnity<GlobalNamespace::VRController> found[2];
            if (!found[0] || !found[1]) {
                for (auto& hand : found) hand.clear();
                for (auto pointer : Object::FindObjectsOfType<VRUIControls::VRPointer*>()) {
                    if (!pointer->get_isActiveAndEnabled()) continue;
                    found[0] = pointer->_leftVRController.ptr();
                    found[1] = pointer->_rightVRController.ptr();
                    if (found[0] || found[1]) break;
                }
                for (auto controller : Object::FindObjectsOfType<GlobalNamespace::VRController*>()) {
                    if (controller->get_mouseMode()) continue;
                    auto const node = controller->get_node();
                    int const hand = node == XR::XRNode::LeftHand ? 0 : node == XR::XRNode::RightHand ? 1 : -1;
                    if (hand >= 0 && !found[hand]) found[hand] = controller;
                }
            }
            return {found[0] ? found[0].ptr() : nullptr, found[1] ? found[1].ptr() : nullptr};
        }

        // The frame whose trigger press already grabbed a handle: one press grabs one handle.
        int claimedFrame = -1;

        void AddPart(Transform* parent, Material* material, PrimitiveType type, Vector3 position, Vector3 scale,
                     Quaternion rotation) {
            auto part = GameObject::CreatePrimitive(type);
            part->set_layer(Layer::HmdOnly);
            if (auto collider = part->GetComponent<Collider*>()) Object::DestroyImmediate(collider);
            if (material) part->GetComponent<Renderer*>()->set_sharedMaterial(material);
            auto transform = part->get_transform();
            transform->SetParent(parent, false);
            transform->set_localPosition(position);
            transform->set_localScale(scale);
            transform->set_localRotation(rotation);
        }

        // The menu laser hangs off the view anchor; the tracked pose points about 20° away (BSML's
        // screen handle grabs with the anchor too).
        Transform* Aim(GlobalNamespace::VRController* control) {
            if (auto anchor = control->get_viewAnchorTransform()) return anchor.ptr();
            return control->get_transform();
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

    WorldCamGizmo::WorldCamGizmo(UnityEngine::Pose pose) {
        handle = GameObject::New_ctor("BeatCam Camera Handle");
        handle->set_layer(Layer::HmdOnly);
        materials[0] = GlowingMaterial(kBody);
        materials[1] = GlowingMaterial(kLens);
        auto root = handle->get_transform();
        AddPart(root, materials[0].ptr(), PrimitiveType::Cube, Vector3(0, 0, -0.10f), Vector3(0.29f, 0.18f, 0.20f),
                Quaternion(0, 0, 0, 1));
        AddPart(root, materials[1].ptr(), PrimitiveType::Cylinder, Vector3(0, 0, 0.025f), Vector3(0.15f, 0.045f, 0.15f),
                Quaternion::Euler(90, 0, 0));
        AddPart(root, materials[0].ptr(), PrimitiveType::Cube, Vector3(-0.06f, 0.106f, -0.11f), Vector3(0.10f, 0.04f, 0.11f),
                Quaternion(0, 0, 0, 1));
        SetPose(pose);
        // Use the same controller poses and trigger values as the menu pointer.
        auto const controllers = Controllers();
        hands[0].controller = controllers[0];
        hands[1].controller = controllers[1];
    }

    WorldCamGizmo::~WorldCamGizmo() {
        if (handle) {
            handle->SetActive(false);
            Object::Destroy(handle.ptr());
        }
        for (auto& material : materials)
            if (material) Object::Destroy(material.ptr());    }

    Transform* WorldCamGizmo::Root() const { return handle->get_transform().ptr(); }

    UnityEngine::Pose WorldCamGizmo::Pose() const {
        auto root = handle->get_transform();
        return UnityEngine::Pose(root->get_position(), root->get_rotation());
    }

    void WorldCamGizmo::Highlight(bool on) {
        if (on == highlighted || !materials[0]) return;
        highlighted = on;
        materials[0]->SetColor("_Color", on ? kAimed : kBody);
    }

    void WorldCamGizmo::SetPose(UnityEngine::Pose pose) {
        if (grabbed < 0) handle->get_transform()->SetPositionAndRotation(pose.position, pose.rotation);
    }

    WorldCamGizmo::Change WorldCamGizmo::Update() {
        if (grabbed >= 0) {
            auto& hand = hands[grabbed];
            auto control = hand.controller ? hand.controller.ptr() : nullptr;
            if (!control || !control->get_poseValid() || control->get_triggerValue() < 0.35f) {
                grabbed = -1;
                return Change::Released;
            }
            auto const aim = Aim(control);
            auto const rotation = aim->get_rotation();
            handle->get_transform()->SetPositionAndRotation(
                Vector3::op_Addition(aim->get_position(), Quaternion::op_Multiply(rotation, localPosition)),
                Quaternion::op_Multiply(rotation, localRotation));
            return Change::Moving;
        }

        auto const pose = Pose();
        bool aimed = false;
        for (int i = 0; i < 2; ++i) {
            auto& hand = hands[i];
            auto control = hand.controller ? hand.controller.ptr() : nullptr;
            if (!control || !control->get_poseValid()) continue;
            auto const aim = Aim(control);
            auto const delta = Vector3::op_Subtraction(pose.position, aim->get_position());
            float const distance = Vector3::Dot(delta, aim->get_forward());
            float const offAxis2 = Vector3::Dot(delta, delta) - distance * distance;
            bool const onHandle = distance >= 0 && distance <= 8 && offAxis2 <= 0.20f * 0.20f;
            aimed |= onHandle;
            float const trigger = control->get_triggerValue();
            if (trigger < 0.35f) hand.armed = true;
            if (trigger < 0.7f || !hand.armed) continue;
            hand.armed = false;
            int const frame = Time::get_frameCount();
            if (!onHandle || claimedFrame == frame) continue;
            claimedFrame = frame;
            auto const inverse = Quaternion::Inverse(aim->get_rotation());
            localPosition = Quaternion::op_Multiply(inverse, delta);
            localRotation = Quaternion::op_Multiply(inverse, pose.rotation);
            grabbed = i;
            Highlight(true);
            return Change::Moving;
        }
        Highlight(aimed);
        return Change::Idle;
    }
}

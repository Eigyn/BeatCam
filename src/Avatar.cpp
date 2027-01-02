#include "Avatar.hpp"

#include <array>
#include <cstring>
#include <exception>
#include <limits>
#include <list>
#include <string>
#include <utility>
#include <vector>

#include "BeatSaber/AvatarCore/AvatarController.hpp"
#include "BeatSaber/BeatAvatarSDK/AvatarData.hpp"
#include "BeatSaber/BeatAvatarSDK/AvatarDataModel.hpp"
#include "BeatSaber/BeatAvatarSDK/AvatarPropertyBlockColorSetter.hpp"
#include "BeatSaber/BeatAvatarSDK/BeatAvatarPoseController.hpp"
#include "BeatSaber/BeatAvatarSDK/BeatAvatarVisualController.hpp"
#include "Config.hpp"
#include "CullingMask.hpp"
#include "GlobalNamespace/BeatAvatarEditorFlowCoordinator.hpp"
#include "GlobalNamespace/BloomPrePassBackgroundNonLightRenderer.hpp"
#include "GlobalNamespace/MultiplayerConnectedPlayerFacade.hpp"
#include "GlobalNamespace/VRController.hpp"
#include "Studio.hpp"
#include "UnityEngine/Camera.hpp"
#include "UnityEngine/Collider.hpp"
#include "UnityEngine/GameObject.hpp"
#include "UnityEngine/MeshFilter.hpp"
#include "UnityEngine/MonoBehaviour.hpp"
#include "UnityEngine/Pose.hpp"
#include "UnityEngine/Quaternion.hpp"
#include "UnityEngine/Renderer.hpp"
#include "UnityEngine/Resources.hpp"
#include "UnityEngine/SceneManagement/Scene.hpp"
#include "UnityEngine/Time.hpp"
#include "UnityEngine/Transform.hpp"
#include "UnityEngine/Vector3.hpp"
#include "UnityEngine/XR/XRNode.hpp"
#include "VRUIControls/VRPointer.hpp"
#include "custom-types/shared/macros.hpp"
#include "logging.hpp"

DECLARE_CLASS_CODEGEN(Qamera2, AvatarHost, UnityEngine::MonoBehaviour) {
    DECLARE_INSTANCE_METHOD(void, Update);
    DECLARE_INSTANCE_METHOD(void, LateUpdate);
};

DEFINE_TYPE(Qamera2, AvatarHost);

using namespace UnityEngine;
using namespace BeatSaber::BeatAvatarSDK;
using GlobalNamespace::BeatAvatarEditorFlowCoordinator;
using GlobalNamespace::BloomPrePassBackgroundNonLightRenderer;
using GlobalNamespace::VRController;

namespace Qamera2::Avatar {
    namespace {
        constexpr float kCheckSeconds = .5f;
        constexpr char const* kGlassesIds[]{"None", "Glasses01", "Glasses02"};
        constexpr char const* kFacialHairIds[]{"None", "Beard01", "Moustache01", "Moustache02"};

        AvatarSettings settings;
        SafePtrUnity<AvatarHost> host;

        SafePtrUnity<BeatAvatarVisualController> body;
        SafePtrUnity<BeatAvatarPoseController> pose;
        std::array<SafePtrUnity<Renderer>, std::size(kAvatarPartKeys)> parts;
        AvatarParts shown{};

        SafePtrUnity<BeatAvatarEditorFlowCoordinator> source;
        SafePtr<AvatarData> look;
        bool dressed = false;

        SafePtrUnity<Camera> camera;
        std::array<SafePtrUnity<VRController>, 2> controllers;
        std::array<UnityEngine::Pose, 2> hands{UnityEngine::Pose(Vector3(0, 0, 0), Quaternion(0, 0, 0, 1)),
                                               UnityEngine::Pose(Vector3(0, 0, 0), Quaternion(0, 0, 0, 1))};
        bool inMenu = true, worn = false, posed = false, handsTracked = false, ownRig = false;
        float untilCheck = 0;

        std::list<SafePtrUnity<BeatAvatarVisualController>> awake;
        std::vector<SafePtrUnity<Renderer>> hidden;

        void Remove() {
            if (host) {
                auto go = host->get_gameObject();
                go->SetActive(false);
                Object::Destroy(go);
            }
            host.clear();
            body.clear();
            pose.clear();
            for (auto& part : parts) part.clear();
            look = {};
            camera.clear();
            worn = false;
        }

        void CreateBody() {
            auto staging = GameObject::New_ctor("Qamera2 Avatar Staging");
            staging->SetActive(false);
            staging->get_transform()->SetParent(host->get_transform(), false);
            auto go = Object::Instantiate(source->_avatarVisualController->get_gameObject(), staging->get_transform(), false);
            go->set_name("Qamera2 Avatar Body");
            for (auto collider : go->GetComponentsInChildren<Collider*>(true)) Object::DestroyImmediate(collider);
            // These would darken the glow behind hidden parts too.
            for (auto glow : go->GetComponentsInChildren<BloomPrePassBackgroundNonLightRenderer*>(true)) Object::DestroyImmediate(glow);
            for (auto t : go->GetComponentsInChildren<Transform*>(true)) t->get_gameObject()->set_layer(Layer::AlwaysVisible);

            body = go->GetComponent<BeatAvatarVisualController*>();
            pose = go->GetComponent<BeatAvatarPoseController*>();
            auto mesh = [](UnityW<MeshFilter> filter) { return filter->GetComponent<Renderer*>(); };
            Renderer* const found[]{body->_skinPropertyBlockColorSetter->_renderer.ptr(),
                                    mesh(body->_headTopMeshFilter),
                                    body->_eyesSprite.ptr(),
                                    mesh(body->_glassesMeshFilter),
                                    mesh(body->_facialHairMeshFilter),
                                    mesh(body->_bodyMeshFilter),
                                    mesh(body->_leftHandsHairMeshFilter),
                                    mesh(body->_rightHandsHairMeshFilter)};
            static_assert(std::size(found) == std::size(kAvatarPartKeys));
            for (size_t i = 0; i < parts.size(); ++i) {
                parts[i] = found[i];
                found[i]->set_enabled(false);
                found[i]->get_gameObject()->SetActive(true);
            }
            shown = {};

            go->SetActive(false);
            go->get_transform()->SetParent(host->get_transform(), false);
            Object::Destroy(staging);
            worn = false;
            INFO("Avatar created");
        }

        bool SameLook(AvatarData* a, AvatarData* b) {
            constexpr size_t header = sizeof(Il2CppObject);
            return std::memcmp(reinterpret_cast<char*>(a) + header, reinterpret_cast<char*>(b) + header, sizeof(AvatarData) - header) == 0;
        }

        void UpdateLook() {
            if (!source)
                for (auto flow : Resources::FindObjectsOfTypeAll<BeatAvatarEditorFlowCoordinator*>())
                    if (flow->_avatarDataModel && flow->_avatarVisualController) source = flow;
            if (!source) return;
            auto model = source->_avatarDataModel;
            if (!model->_avatarData || !model->_avatarPartsModel) return;
            if (!body) CreateBody();
            if (look && SameLook(look.ptr(), model->_avatarData)) return;
            look = model->_avatarData->Clone();
            body->_avatarPartsModel = model->_avatarPartsModel;
            dressed = false;
        }

        void Dress() {
            auto outfit = look->Clone();
            outfit->set_glassesId(kGlassesIds[int(settings.glasses)]);
            outfit->set_facialHairId(kFacialHairIds[int(settings.facialHair)]);
            body->UpdateAvatarVisual(outfit);
        }

        constexpr int kOtherRig = std::numeric_limits<int>::max();

        int StepsToRig(Transform* controller) {
            int steps = 0;
            for (auto t = camera->get_transform()->get_parent(); t; t = t->get_parent(), ++steps)
                if (controller->IsChildOf(t)) return steps;
            return kOtherRig;
        }

        // Rigs left over from multiplayer can stay active, even while the player's own controllers sleep.
        void FindControllers() {
            auto const before = controllers[0] ? controllers[0].ptr() : nullptr;
            for (auto& controller : controllers) controller.clear();
            ownRig = camera->get_transform()->get_root()->GetComponentInChildren<VRController*>(true);
            std::array<int, 2> steps{kOtherRig, kOtherRig};
            auto take = [&](VRController* controller, int hand) {
                if (!controller || !controller->_viewAnchorTransform || !controller->get_isActiveAndEnabled() ||
                    controller->GetComponentInParent<GlobalNamespace::MultiplayerConnectedPlayerFacade*>()) return;
                int const found = StepsToRig(controller->get_transform());
                if ((ownRig && found == kOtherRig) || (controllers[hand] && found >= steps[hand])) return;
                controllers[hand] = controller;
                steps[hand] = found;
            };
            for (auto pointer : Object::FindObjectsOfType<VRUIControls::VRPointer*>()) {
                if (!pointer->get_isActiveAndEnabled()) continue;
                take(pointer->_leftVRController.ptr(), 0);
                take(pointer->_rightVRController.ptr(), 1);
            }
            for (auto controller : Object::FindObjectsOfType<VRController*>()) {
                if (controller->_mouseMode) continue;
                if (controller->_node == XR::XRNode::LeftHand) take(controller, 0);
                else if (controller->_node == XR::XRNode::RightHand) take(controller, 1);
            }
            if (controllers[0] && controllers[0].ptr() != before)
                INFO("Hands follow {} in {} ({})", static_cast<std::string>(controllers[0]->get_name()),
                     static_cast<std::string>(controllers[0]->get_gameObject()->get_scene().get_name()),
                     ownRig ? "the camera's rig" : "another rig");
        }

        bool HandsTracked() {
            for (auto& controller : controllers)
                if (!controller || !controller->get_isActiveAndEnabled()) return false;
            return true;
        }

        void Follow() {
            float const scale = settings.scale;
            auto local = [scale](Vector3 p) { return Vector3(p.x / scale, p.y / scale, p.z / scale); };
            UnityEngine::Pose head(Vector3(0, 0, 0), Quaternion(0, 0, 0, 1));
            camera->get_transform()->GetPositionAndRotation(byref(head.position), byref(head.rotation));
            for (size_t i = 0; i < hands.size(); ++i)
                if (controllers[i] && controllers[i]->_viewAnchorTransform)
                    controllers[i]->_viewAnchorTransform->GetPositionAndRotation(byref(hands[i].position), byref(hands[i].rotation));
            // Divided by the scale, so the head and hands of a bigger avatar stay where the player's are.
            body->get_transform()->set_localScale(Vector3(scale, scale, scale));
            pose->UpdateTransforms(local(head.position), local(hands[0].position), local(hands[1].position), head.rotation,
                                   hands[0].rotation, hands[1].rotation);
        }

        void Track() {
            if (std::exchange(posed, true)) return;
            auto main = Camera::get_main();
            if (!main) {
                if (std::exchange(worn, false) && body) body->get_gameObject()->SetActive(false);
                return;
            }
            bool check = untilCheck <= 0;
            if (check) untilCheck = kCheckSeconds;
            if (!camera || camera.ptr() != main.ptr()) {
                camera = main;
                auto const scene = static_cast<std::string>(main->get_gameObject()->get_scene().get_name());
                inMenu = scene.contains("Menu");
                handsTracked = false;
                for (auto& controller : controllers) controller.clear();
                check = true;
                INFO("Avatar follows {} in {} ({})", static_cast<std::string>(main->get_name()), scene, inMenu ? "menus" : "gameplay");
            }
            if (check && inMenu) UpdateLook();
            if (!body) return;
            if (look && !std::exchange(dressed, true)) Dress();

            bool const wear = settings.showIn == AvatarContext::MenusAndGameplay ||
                              (settings.showIn == AvatarContext::Menus) == inMenu || Studio::Active();
            if (std::exchange(worn, wear) != wear) body->get_gameObject()->SetActive(wear);
            if (!worn) return;

            if (check)
                if (int const mask = main->get_cullingMask(); !(mask & Bit(Layer::AlwaysVisible)))
                    main->set_cullingMask(mask | Bit(Layer::AlwaysVisible));
            bool const tracked = HandsTracked();
            if (tracked ? check && !ownRig : handsTracked || check) FindControllers();
            handsTracked = tracked;
            Follow();
        }
    }

    void Start() {
        if (!host) Apply(LoadConfig().avatar);
    }

    void Apply(AvatarSettings const& changed) {
        dressed &= changed.glasses == settings.glasses && changed.facialHair == settings.facialHair;
        settings = changed;
        if (!settings.enabled) {
            Remove();
            return;
        }
        if (!host) {
            auto go = GameObject::New_ctor("Qamera2 Avatar");
            Object::DontDestroyOnLoad(go);
            host = go->AddComponent<AvatarHost*>();
        }
        untilCheck = 0;
    }

    void ShowTo(AvatarViewer viewer) {
        if (!settings.enabled || !host) return;
        try {
            Track();
            if (!worn) return;
            auto const& wanted = settings.parts[int(viewer)];
            for (size_t i = 0; i < parts.size(); ++i)
                if (wanted[i] != shown[i]) parts[i]->set_enabled(wanted[i]);
            shown = wanted;
        } catch (std::exception const& error) {
            ERROR("The avatar stopped: {}", error.what());
            Remove();
        }
    }

    void Woke(BeatAvatarVisualController* avatar) {
        std::erase_if(awake, [](auto& known) { return !known; });
        awake.emplace_back(avatar);
    }

    void HideAll() {
        for (auto& avatar : awake) {
            if (!avatar || !avatar->get_isActiveAndEnabled()) continue;
            auto controller = avatar->GetComponentInParent<BeatSaber::AvatarCore::AvatarController*>();  // holds its shadow
            auto root = controller ? controller->get_transform() : avatar->get_transform();
            for (auto renderer : root->GetComponentsInChildren<Renderer*>())
                if (renderer->get_enabled()) {
                    renderer->set_enabled(false);
                    hidden.emplace_back(renderer);
                }
        }
    }

    void Unhide() {
        for (auto& renderer : hidden)
            if (renderer) renderer->set_enabled(true);
        hidden.clear();
    }
}

namespace Qamera2 {
    void AvatarHost::Update() {
        Avatar::posed = false;
        Avatar::untilCheck -= Time::get_unscaledDeltaTime();
    }

    void AvatarHost::LateUpdate() { Avatar::ShowTo(AvatarViewer::Headset); }
}

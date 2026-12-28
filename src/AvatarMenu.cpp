#include "AvatarMenu.hpp"

#include <exception>
#include <format>
#include <optional>
#include <string>
#include <utility>

#include "BeatSaber/AvatarCore/BeatAvatarSelectionView.hpp"
#include "BeatSaber/BeatAvatarAdapter/BeatAvatar.hpp"
#include "BeatSaber/BeatAvatarSDK/AvatarData.hpp"
#include "BeatSaber/BeatAvatarSDK/AvatarDataModel.hpp"
#include "BeatSaber/BeatAvatarSDK/AvatarPropertyBlockColorSetter.hpp"
#include "BeatSaber/BeatAvatarSDK/BeatAvatarVisualController.hpp"
#include "Config.hpp"
#include "HMUI/ViewController.hpp"
#include "Settings.hpp"
#include "SpectatorCamera.hpp"
#include "UiKit.hpp"
#include "UnityEngine/Material.hpp"
#include "UnityEngine/MeshFilter.hpp"
#include "UnityEngine/Renderer.hpp"
#include "UnityEngine/Resources.hpp"
#include "UnityEngine/SceneManagement/Scene.hpp"
#include "UnityEngine/Shader.hpp"
#include "UnityEngine/SpriteRenderer.hpp"
#include "UnityEngine/Time.hpp"
#include "bsml/shared/BSML-Lite.hpp"
#include "bsml/shared/BSML/Components/Settings/SliderSetting.hpp"
#include "bsml/shared/BSML/Components/Settings/ToggleSetting.hpp"
#include "bsml/shared/Helpers/creation.hpp"
#include "custom-types/shared/macros.hpp"
#include "logging.hpp"

DECLARE_CLASS_CODEGEN(BeatCam, AvatarView, HMUI::ViewController) {
    DECLARE_INSTANCE_METHOD(void, LateUpdate);
};

DECLARE_CLASS_CODEGEN(BeatCam, AvatarFlow, HMUI::FlowCoordinator) {
    DECLARE_OVERRIDE_METHOD_MATCH(void, DidActivate, &HMUI::FlowCoordinator::DidActivate, bool firstActivation, bool addedToHierarchy,
                                  bool screenSystemEnabling);
    DECLARE_OVERRIDE_METHOD_MATCH(void, DidDeactivate, &HMUI::FlowCoordinator::DidDeactivate, bool removedFromHierarchy,
                                  bool screenSystemDisabling);
    DECLARE_OVERRIDE_METHOD_MATCH(void, BackButtonWasPressed, &HMUI::FlowCoordinator::BackButtonWasPressed,
                                  HMUI::ViewController* topViewController);
    DECLARE_INSTANCE_FIELD(BeatCam::AvatarView*, view);
    DECLARE_INSTANCE_FIELD(HMUI::ViewController*, left);
};

DEFINE_TYPE(BeatCam, AvatarView);
DEFINE_TYPE(BeatCam, AvatarFlow);

using namespace UnityEngine;

namespace BeatCam::AvatarMenu {
    using namespace Ui;

    namespace {
        constexpr char const* kPartLabels[]{"Head", "Hair", "Eyes", "Mouth", "Glasses", "Facial Hair", "Body", "Left Hand", "Right Hand"};
        static_assert(std::size(kPartLabels) == std::size(kAvatarPartKeys));

        SafePtrUnity<AvatarFlow> flow;  // kept, and shown again on the next Open
        SafePtrUnity<GameObject> page, previewPanel;
        std::function<GameObject*(Transform*)> showPreview;
        AvatarSettings settings;  // as saved
        std::string status;
        int tab = 0;
        bool active = false;  // from the menu's activation until Back
        bool rebuild = false;
        bool previewOpen = false;
        // The scale is saved once the slider settles, not at every step of a drag.
        std::optional<float> draggedScale;
        float dragSettle = 0;  // seconds left

        void Save(std::function<void(AvatarSettings&)> const& change) {
            auto const saved = UpdateConfig([&](Config& c) { change(c.avatar); });
            if (saved) settings = saved->avatar;
            // A failed change goes back to what is saved.
            std::string const message = saved ? "" : "Avatar settings could not be saved.";
            rebuild |= !saved || message != status;
            status = message;
        }

        void SaveScale() {
            if (auto const scale = std::exchange(draggedScale, std::nullopt)) Save([&](AvatarSettings& s) { s.scale = *scale; });
        }

        // The settings menu opens its own once it is back, and there is only one, so this closes no other.
        void ClosePreview() {
            if (!std::exchange(previewOpen, false)) return;
            CloseCameraPreview();
            RemovePanel(previewPanel);
        }

        void GeneralPage(GameObject* rows) {
            Hint(BSML::Lite::CreateToggle(rows, "Enable Avatar", settings.enabled, [](bool value) {
                Save([=](AvatarSettings& s) { s.enabled = value; });
            }), "Wear your Beat Saber avatar. Its scale and parts are kept while this is off.");
            Choice(rows->get_transform(), "Show in", "Where you wear the avatar.", {"Menus", "Gameplay", "Menus & Gameplay"},
                   size_t(settings.showIn), [](size_t i) { Save([=](AvatarSettings& s) { s.showIn = AvatarContext(i); }); });
            auto scale = BSML::Lite::CreateSliderSetting(rows, "Avatar Scale", kAvatarScaleStep, settings.scale, kAvatarScaleMin,
                                                         kAvatarScaleMax, .5f, true, {0, 0}, [](float value) {
                float const snapped = SnapAvatarScale(value);
                // Setting the slider up reports its value too, and a drag can go on after Back.
                if (!active || snapped == draggedScale.value_or(settings.scale)) return;
                draggedScale = snapped;
                dragSettle = .25f;
            });
            scale->slider->set_numberOfSteps(kAvatarScaleSteps);
            scale->formatter = [](float value) -> StringW { return std::format("{:.1f}", value); };
            scale->slider->Refresh();
            Hint(scale, "How big the avatar is. 1.0 is its normal size.");
        }

        void PartsPage(GameObject* rows, AvatarViewer viewer) {
            constexpr char const* hints[]{"Show this part to you in the headset.", "Show this part to first person cameras.",
                                          "Show this part to positionable cameras."};
            for (size_t i = 0; i < std::size(kPartLabels); ++i) {
                auto const part = AvatarPart(i);
                Hint(BSML::Lite::CreateToggle(rows, kPartLabels[i], settings.Shows(viewer, part), [=](bool value) {
                    Save([=](AvatarSettings& s) { s.Shows(viewer, part) = value; });
                }), hints[int(viewer)]);
            }
        }

        void Build() {
            rebuild = false;
            RemovePanel(page);
            auto root = Panel(flow->view->get_transform(), 0, 0, 1, 1);
            page = root->get_gameObject();
            auto body = Panel(root, .07f, .08f, .93f, .92f);
            constexpr float height = 6;
            SubTabBar(body, {"General", "Visibility (XR)", "Visibility (FP)", "Visibility (Positionable)"}, height, tab, [](int index) {
                if (tab == index) return;
                SaveScale();
                tab = index;
                rebuild = true;
            }, true);
            auto area = Panel(body, 0, 0, 1, 1);
            area->set_offsetMax(Vector2(0, -(height + 1.5f - kSubTabRaise)));
            auto rows = SettingsRows(area);
            if (tab == 0) GeneralPage(rows);
            else PartsPage(rows, AvatarViewer(tab - 1));
            Label(root, status, 3.1f, .07f, .02f, .93f, .075f);
            Settings::MoveCanvasesToUI(flow->view);
        }

        std::string PathOf(Transform* t) {
            auto path = static_cast<std::string>(t->get_name());
            for (auto up = t->get_parent(); up; up = up->get_parent()) path = static_cast<std::string>(up->get_name()) + "/" + path;
            return path;
        }

        // shortcut: only for building the avatar itself, which has to know which avatars Quest's menu holds and
        // how their parts hang together. Goes once that is in.
        void LogGameAvatars() {
            auto const avatars = Resources::FindObjectsOfTypeAll<BeatSaber::BeatAvatarSDK::BeatAvatarVisualController*>();
            INFO("Game avatars: {}", avatars.size());
            auto of = [](UnityW<MeshFilter> mesh) -> Renderer* { return mesh ? mesh->GetComponent<Renderer*>() : nullptr; };
            for (auto avatar : avatars) {
                auto go = avatar->get_gameObject();
                auto skin = avatar->_skinPropertyBlockColorSetter;
                INFO("Avatar {} (in a scene: {}, active: {}, BeatAvatar: {}, parts model: {})", PathOf(avatar->get_transform()),
                     go->get_scene().IsValid(), go->get_activeInHierarchy(),
                     bool(go->GetComponentInParent<BeatSaber::BeatAvatarAdapter::BeatAvatar*>(true)), avatar->_avatarPartsModel != nullptr);
                Renderer* const parts[]{skin ? skin->_renderer.ptr() : nullptr, of(avatar->_headTopMeshFilter),
                                        avatar->_eyesSprite.ptr(), avatar->_mouthSprite.ptr(),
                                        of(avatar->_glassesMeshFilter), of(avatar->_facialHairMeshFilter),
                                        of(avatar->_bodyMeshFilter), of(avatar->_leftHandsHairMeshFilter),
                                        of(avatar->_rightHandsHairMeshFilter)};
                static_assert(std::size(parts) == std::size(kPartLabels));
                for (size_t i = 0; i < std::size(parts); ++i) {
                    if (!parts[i]) {
                        INFO("  {}: no renderer", kPartLabels[i]);
                        continue;
                    }
                    auto material = parts[i]->get_sharedMaterial();
                    INFO("  {}: {} (layer {}, enabled: {}, shader: {})", kPartLabels[i], PathOf(parts[i]->get_transform()),
                         parts[i]->get_gameObject()->get_layer(), parts[i]->get_enabled(),
                         material ? static_cast<std::string>(material->get_shader()->get_name()) : "none");
                }
                // What the nine parts leave out would stay visible with all of them off.
                for (auto renderer : go->GetComponentsInChildren<Renderer*>(true))
                    if (!std::ranges::contains(parts, renderer)) INFO("  Other renderer: {}", PathOf(renderer->get_transform()));
            }
            for (auto view : Resources::FindObjectsOfTypeAll<BeatSaber::AvatarCore::BeatAvatarSelectionView*>()) {
                auto model = view->_avatarDataModel;
                INFO("Avatar data on {}: model {}, avatar {}", PathOf(view->get_transform()), model != nullptr,
                     model && model->get_avatarData() != nullptr);
            }
        }
    }

    bool Open(HMUI::FlowCoordinator* parent, std::function<GameObject*(Transform*)> preview) {
        try {
            if (!flow) {
                flow = BSML::Helpers::CreateFlowCoordinator<AvatarFlow*>();
                flow->view = BSML::Helpers::CreateViewController<AvatarView*>();
                flow->left = BSML::Helpers::CreateViewController();
                try {
                    LogGameAvatars();
                } catch (std::exception const& error) {
                    WARNING("Could not log the game's avatars: {}", error.what());
                }
            }
            showPreview = std::move(preview);
            parent->PresentFlowCoordinator(flow.ptr(), nullptr, HMUI::ViewController::AnimationDirection::Horizontal, false, false);
            return true;
        } catch (std::exception const& error) {
            ERROR("Could not open the avatar settings: {}", error.what());
            return false;
        }
    }
}

namespace BeatCam {
    void AvatarView::LateUpdate() {
        using namespace AvatarMenu;
        if (!active) return;
        try {
            if (draggedScale && (dragSettle -= Time::get_unscaledDeltaTime()) < 0) SaveScale();
            if (!std::exchange(previewOpen, true)) previewPanel = showPreview(flow->left->get_transform());
            if (rebuild) Build();
        } catch (std::exception const& error) {
            ERROR("Could not build the avatar settings: {}", error.what());
        }
    }

    void AvatarFlow::DidActivate(bool firstActivation, bool addedToHierarchy, bool) {
        using namespace AvatarMenu;
        if (firstActivation) {
            set_showBackButton(true);
            SetTitle("Avatar Settings", HMUI::ViewController::AnimationType::In);
            ProvideInitialViewControllers(view, left, nullptr, nullptr, nullptr);
        }
        if (addedToHierarchy) tab = 0;
        settings = LoadConfig().avatar;
        status.clear();
        active = rebuild = true;
    }

    void AvatarFlow::DidDeactivate(bool removedFromHierarchy, bool) {
        using namespace AvatarMenu;
        SaveScale();
        active = false;
        ClosePreview();
        if (removedFromHierarchy) showPreview = nullptr;
    }

    void AvatarFlow::BackButtonWasPressed(HMUI::ViewController*) {
        using namespace AvatarMenu;
        if (!active) return;  // already on the way out
        SaveScale();
        active = false;
        ClosePreview();
        _parentFlowCoordinator->DismissFlowCoordinator(this, HMUI::ViewController::AnimationDirection::Horizontal, nullptr, false);
    }
}

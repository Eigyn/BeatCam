#include "AvatarMenu.hpp"

#include <exception>
#include <format>
#include <optional>
#include <string>
#include <utility>

#include "Avatar.hpp"
#include "Config.hpp"
#include "HMUI/ViewController.hpp"
#include "Settings.hpp"
#include "SpectatorCamera.hpp"
#include "UiKit.hpp"
#include "UnityEngine/Time.hpp"
#include "bsml/shared/BSML-Lite.hpp"
#include "bsml/shared/BSML/Components/Settings/SliderSetting.hpp"
#include "bsml/shared/Helpers/creation.hpp"
#include "custom-types/shared/macros.hpp"
#include "logging.hpp"

DECLARE_CLASS_CODEGEN(Qamera2, AvatarView, HMUI::ViewController) {
    DECLARE_INSTANCE_METHOD(void, LateUpdate);
};

DECLARE_CLASS_CODEGEN(Qamera2, AvatarFlow, HMUI::FlowCoordinator) {
    DECLARE_OVERRIDE_METHOD_MATCH(void, DidActivate, &HMUI::FlowCoordinator::DidActivate, bool firstActivation, bool addedToHierarchy,
                                  bool screenSystemEnabling);
    DECLARE_OVERRIDE_METHOD_MATCH(void, DidDeactivate, &HMUI::FlowCoordinator::DidDeactivate, bool removedFromHierarchy,
                                  bool screenSystemDisabling);
    DECLARE_OVERRIDE_METHOD_MATCH(void, BackButtonWasPressed, &HMUI::FlowCoordinator::BackButtonWasPressed,
                                  HMUI::ViewController* topViewController);
    DECLARE_INSTANCE_FIELD(Qamera2::AvatarView*, view);
    DECLARE_INSTANCE_FIELD(HMUI::ViewController*, left);
};

DEFINE_TYPE(Qamera2, AvatarView);
DEFINE_TYPE(Qamera2, AvatarFlow);

using namespace UnityEngine;

namespace Qamera2::AvatarMenu {
    using namespace Ui;

    namespace {
        constexpr char const* kPartLabels[]{"Head", "Hair", "Eyes", "Glasses", "Facial Hair", "Body", "Left Hand", "Right Hand"};
        static_assert(std::size(kPartLabels) == std::size(kAvatarPartKeys));

        SafePtrUnity<AvatarFlow> flow;
        SafePtrUnity<GameObject> page, previewPanel;
        std::function<GameObject*(Transform*)> showPreview;
        AvatarSettings settings;
        std::string status;
        int tab = 0;
        bool active = false;
        bool rebuild = false;
        bool previewOpen = false;
        std::optional<float> draggedScale;
        float dragSettle = 0;

        void Save(std::function<void(AvatarSettings&)> const& change) {
            auto const saved = UpdateConfig([&](Config& c) {
                change(c.avatar);
                if (draggedScale) c.avatar.scale = *draggedScale;
            });
            draggedScale.reset();
            if (saved) settings = saved->avatar;
            Avatar::Apply(settings);
            std::string const message = saved ? "" : "Avatar settings could not be saved.";
            rebuild |= !saved || message != status;
            status = message;
        }

        void SaveScale() {
            if (draggedScale) Save([](AvatarSettings&) {});
        }

        void ClosePreview() {
            if (!std::exchange(previewOpen, false)) return;
            CloseCameraPreview();
            RemovePanel(previewPanel);
        }

        void Note(GameObject* rows, StringW text) {
            auto layout = Label(rows->get_transform(), text, 3.1f, 0, 0, 1, 1)->get_gameObject()->AddComponent<UI::LayoutElement*>();
            layout->set_preferredWidth(kSettingWidth);
            layout->set_preferredHeight(10);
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
                // Setting the slider up reports its value too.
                if (!active || snapped == draggedScale.value_or(settings.scale)) return;
                draggedScale = snapped;
                dragSettle = .25f;
                auto live = settings;
                live.scale = snapped;
                Avatar::Apply(live);
            });
            scale->slider->set_numberOfSteps(kAvatarScaleSteps);
            scale->formatter = [](float value) -> StringW { return std::format("{:.1f}", value); };
            scale->slider->Refresh();
            Hint(scale, "How big the avatar is. 1.0 is its normal size.");
            Panel(rows->get_transform(), 0, 0, 1, 1)->get_gameObject()->AddComponent<UI::LayoutElement*>()->set_preferredHeight(4);
            Note(rows, "Beat Saber has these unused avatar meshes in the game files for some reason... "
                       "now you can really spice up yo avatar!");
            Choice(rows->get_transform(), "Glasses", "Shown where Glasses is on in the Visibility tabs.",
                   {"None", "Glasses", "Sunglasses"}, size_t(settings.glasses),
                   [](size_t i) { Save([=](AvatarSettings& s) { s.glasses = AvatarGlasses(i); }); });
            Choice(rows->get_transform(), "Facial Hair", "Shown where Facial Hair is on in the Visibility tabs.",
                   {"None", "Beard", "Moustache 1", "Moustache 2"}, size_t(settings.facialHair),
                   [](size_t i) { Save([=](AvatarSettings& s) { s.facialHair = AvatarFacialHair(i); }); });
        }

        void PartsPage(GameObject* rows, AvatarViewer viewer) {
            constexpr char const* labels[]{
                "Visibility of different avatar parts to the headset display\n(what you see through the lenses)",
                "Visibility of different avatar parts to first person cameras",
                "Visibility of different avatar parts to positionable cameras"};
            Note(rows, labels[int(viewer)]);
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
    }

    bool Open(HMUI::FlowCoordinator* parent, std::function<GameObject*(Transform*)> preview) {
        try {
            if (!flow) {
                flow = BSML::Helpers::CreateFlowCoordinator<AvatarFlow*>();
                flow->view = BSML::Helpers::CreateViewController<AvatarView*>();
                flow->left = BSML::Helpers::CreateViewController();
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

namespace Qamera2 {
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
        if (!active) return;
        SaveScale();
        active = false;
        ClosePreview();
        _parentFlowCoordinator->DismissFlowCoordinator(this, HMUI::ViewController::AnimationDirection::Horizontal, nullptr, false);
    }
}

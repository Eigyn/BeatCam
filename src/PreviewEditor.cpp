#include "PreviewEditor.hpp"

#include <algorithm>
#include <utility>

#include "HMUI/ImageView.hpp"
#include "Icons.hpp"
#include "PoseMath.hpp"
#include "UnityEngine/Events/UnityAction.hpp"
#include "UnityEngine/EventSystems/BaseInputModule.hpp"
#include "UnityEngine/EventSystems/EventSystem.hpp"
#include "UnityEngine/GameObject.hpp"
#include "UnityEngine/Rect.hpp"
#include "UnityEngine/UI/ColorBlock.hpp"
#include "VRUIControls/VRInputModule.hpp"
#include "VRUIControls/VRPointer.hpp"
#include "bsml/shared/BSML-Lite.hpp"
#include "bsml/shared/BSML/FloatingScreen/FloatingScreen.hpp"
#include "bsml/shared/Helpers/utilities.hpp"
#include "custom-types/shared/delegate.hpp"

DEFINE_TYPE(BeatCam, PreviewSurface);

using namespace UnityEngine;

namespace BeatCam {
    namespace {
        constexpr float kButton = 7, kGap = 2, kReach = 4.5f;
        constexpr float kSide = kGap + kButton + 1, kTop = 2;

        GlobalNamespace::VRController* PointerController() {
            auto events = EventSystems::EventSystem::get_current();
            if (!events) return nullptr;
            auto input = events->get_currentInputModule().try_cast<VRUIControls::VRInputModule>().value_or(nullptr);
            auto pointer = input ? input->_vrPointer : nullptr;
            auto controller = pointer ? pointer->_lastSelectedVrController : nullptr;
            return controller ? controller.ptr() : nullptr;
        }

        // Adapted from StandaloneStreamChat's ChatPanel::CreateSideButton (MIT-0).
        UI::Button* AddButton(Transform* screen, int slot, Sprite* sprite, std::function<void()> const& onClick) {
            auto icon = BSML::Lite::CreateImage(screen, sprite);
            auto rect = icon->get_rectTransform();
            rect->set_anchorMin(Vector2(0, 1));
            rect->set_anchorMax(Vector2(0, 1));
            rect->set_pivot(Vector2(1, 1));
            rect->set_anchoredPosition(Vector2(kSide - kGap, -kTop - slot * (kButton + 1.2f)));
            rect->set_sizeDelta(Vector2(kButton, kButton));
            icon->set_preserveAspect(true);
            icon->set_raycastTarget(true);
            auto button = icon->get_gameObject()->AddComponent<UI::Button*>();
            button->set_targetGraphic(icon);
            auto colors = button->get_colors();
            colors.set_normalColor(Color(1, 1, 1, .7f));
            colors.set_selectedColor(Color(1, 1, 1, .7f));
            colors.set_highlightedColor(Color(1, 1, 1, 1));
            colors.set_pressedColor(Color(.6f, .6f, .6f, 1));
            colors.set_disabledColor(Color(1, 1, 1, .2f));
            button->set_colors(colors);
            button->get_onClick()->AddListener(custom_types::MakeDelegate<Events::UnityAction*>(onClick));
            return button;
        }
    }

    void PreviewSurface::OnPointerEnter(EventSystems::PointerEventData*) { over = true; }
    void PreviewSurface::OnPointerExit(EventSystems::PointerEventData*) { over = false; }
    void PreviewSurface::OnPointerDown(EventSystems::PointerEventData*) { pressed = held = true; }
    void PreviewSurface::OnPointerUp(EventSystems::PointerEventData*) { held = false; }
    void PreviewSurface::OnDisable() { over = held = pressed = false; }

    PreviewEditor::PreviewEditor(Actions const& actions) {
        auto floating = BSML::Lite::CreateFloatingScreen(Vector2(1, 1), Vector3(0, 0, 0), Vector3(0, 0, 0), 0, false, false);
        auto object = floating->get_gameObject();
        object->set_name("BeatCam Preview Editor");
        screen = object->GetComponent<RectTransform*>();

        auto image = BSML::Lite::CreateImage(screen.ptr(), BSML::Utilities::ImageResources::GetWhitePixel());
        image->set_color(Color(0, 0, 0, 0));
        image->set_raycastTarget(true);
        auto rect = image->get_rectTransform();
        rect->set_anchorMin(Vector2(0, 0));
        rect->set_anchorMax(Vector2(1, 1));
        constexpr float outside = kReach * CanvasLayout::kReachOutside;
        rect->set_offsetMin(Vector2(kSide - outside, kTop - outside));
        rect->set_offsetMax(Vector2(outside - kSide, outside - kTop));
        surface = image->get_gameObject()->AddComponent<PreviewSurface*>();

        buttons[0] = AddButton(screen.ptr(), 0, Icons::Undo(), actions.undo);
        buttons[1] = AddButton(screen.ptr(), 1, Icons::Redo(), actions.redo);
        buttons[2] = AddButton(screen.ptr(), 2, Icons::CameraNames(true), actions.toggleNames);
        object->SetActive(false);
    }

    PreviewEditor::~PreviewEditor() {
        if (screen) Object::Destroy(screen->get_gameObject());
    }

    void PreviewEditor::Follow(RectTransform* frame) {
        if (!screen) return;
        auto object = screen->get_gameObject();
        if (object->get_activeSelf() != bool(frame)) object->SetActive(bool(frame));
        if (!frame) return;
        auto rect = frame->get_rect();
        size = Vector2(std::max(rect.get_width(), 1.f), std::max(rect.get_height(), 1.f));
        screen->SetPositionAndRotation(frame->get_position(), frame->get_rotation());
        screen->set_localScale(frame->get_lossyScale());
        screen->set_sizeDelta(Vector2(size.x + 2 * kSide, size.y + 2 * kTop));
    }

    void PreviewEditor::ShowState(bool canUndo, bool canRedo, bool names) {
        std::array const state{canUndo, canRedo, names};
        if (state == shown || !std::ranges::all_of(buttons, [](auto const& b) { return bool(b); })) return;
        shown = state;
        buttons[0]->set_interactable(canUndo);
        buttons[1]->set_interactable(canRedo);
        buttons[2]->GetComponent<HMUI::ImageView*>()->set_sprite(Icons::CameraNames(names));
    }

    std::optional<Vector2> PreviewEditor::Aim() const {
        if (!screen || !surface || !(surface->over || surface->held)) return std::nullopt;
        auto const controller = surface->held && holding ? holding.ptr() : PointerController();
        if (!controller) return std::nullopt;
        auto anchor = controller->_viewAnchorTransform;
        if (!anchor) anchor = controller->get_transform();
        auto const from = screen->InverseTransformPoint(anchor->get_position());
        auto const along = screen->InverseTransformDirection(PoseMath::Rotate(anchor->get_rotation(), Vector3(0, 0, 1)));
        if (from.z >= 0 || along.z <= .01f) return std::nullopt;
        float const t = -from.z / along.z;
        return Vector2((from.x + along.x * t) / size.x + .5f, (from.y + along.y * t) / size.y + .5f);
    }

    CanvasLayout::Reach PreviewEditor::EdgeReach() const { return {kReach / size.x, kReach / size.y}; }

    bool PreviewEditor::TakePress() {
        if (!surface || !std::exchange(surface->pressed, false)) return false;
        holding = PointerController();
        return true;
    }

    bool PreviewEditor::Held() const { return surface && surface->held; }
}

#pragma once

#include <array>
#include <functional>
#include <optional>

#include "Canvas.hpp"
#include "GlobalNamespace/VRController.hpp"
#include "UnityEngine/EventSystems/IEventSystemHandler.hpp"
#include "UnityEngine/EventSystems/IPointerDownHandler.hpp"
#include "UnityEngine/EventSystems/IPointerEnterHandler.hpp"
#include "UnityEngine/EventSystems/IPointerExitHandler.hpp"
#include "UnityEngine/EventSystems/IPointerUpHandler.hpp"
#include "UnityEngine/EventSystems/PointerEventData.hpp"
#include "UnityEngine/MonoBehaviour.hpp"
#include "UnityEngine/RectTransform.hpp"
#include "UnityEngine/UI/Button.hpp"
#include "UnityEngine/Vector2.hpp"
#include "custom-types/shared/macros.hpp"

DECLARE_CLASS_CODEGEN_INTERFACES(BeatCam, PreviewSurface, UnityEngine::MonoBehaviour, UnityEngine::EventSystems::IPointerEnterHandler*,
                                 UnityEngine::EventSystems::IPointerExitHandler*, UnityEngine::EventSystems::IPointerDownHandler*,
                                 UnityEngine::EventSystems::IPointerUpHandler*, UnityEngine::EventSystems::IEventSystemHandler*) {
    DECLARE_OVERRIDE_METHOD_MATCH(void, OnPointerEnter, &UnityEngine::EventSystems::IPointerEnterHandler::OnPointerEnter,
                                  UnityEngine::EventSystems::PointerEventData* eventData);
    DECLARE_OVERRIDE_METHOD_MATCH(void, OnPointerExit, &UnityEngine::EventSystems::IPointerExitHandler::OnPointerExit,
                                  UnityEngine::EventSystems::PointerEventData* eventData);
    DECLARE_OVERRIDE_METHOD_MATCH(void, OnPointerDown, &UnityEngine::EventSystems::IPointerDownHandler::OnPointerDown,
                                  UnityEngine::EventSystems::PointerEventData* eventData);
    DECLARE_OVERRIDE_METHOD_MATCH(void, OnPointerUp, &UnityEngine::EventSystems::IPointerUpHandler::OnPointerUp,
                                  UnityEngine::EventSystems::PointerEventData* eventData);
    DECLARE_INSTANCE_METHOD(void, OnDisable);

   public:
    bool over = false, held = false, pressed = false;
};

namespace BeatCam {
    // On a flat screen of its own: the game's pointer aims at the menu's curved one, and the preview stands in
    // front of that.
    class PreviewEditor {
       public:
        struct Actions {
            std::function<void()> undo, redo, toggleNames;
        };
        explicit PreviewEditor(Actions const& actions);
        ~PreviewEditor();
        PreviewEditor(PreviewEditor const&) = delete;
        PreviewEditor& operator=(PreviewEditor const&) = delete;

        void Follow(UnityEngine::RectTransform* frame);  // null hides it
        void ShowState(bool canUndo, bool canRedo, bool names);
        std::optional<UnityEngine::Vector2> Aim() const;
        CanvasLayout::Reach EdgeReach() const;
        bool TakePress();
        bool Held() const;

       private:
        SafePtrUnity<UnityEngine::RectTransform> screen;
        SafePtrUnity<PreviewSurface> surface;
        std::array<SafePtrUnity<UnityEngine::UI::Button>, 3> buttons;
        // The controller of the last press: during a drag the pointer may switch to the other one.
        SafePtrUnity<GlobalNamespace::VRController> holding;
        std::optional<std::array<bool, 3>> shown;
        UnityEngine::Vector2 size{1, 1};
    };
}

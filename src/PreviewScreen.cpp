#include "PreviewScreen.hpp"

#include <algorithm>

#include "CullingMask.hpp"
#include "UnityEngine/Canvas.hpp"
#include "UnityEngine/Color.hpp"
#include "UnityEngine/Rect.hpp"
#include "UnityEngine/RectTransform.hpp"
#include "UnityEngine/RenderMode.hpp"
#include "UnityEngine/UI/AspectRatioFitter.hpp"
#include "UnityEngine/UI/RawImage.hpp"
#include "UnityEngine/Vector2.hpp"

using namespace UnityEngine;

namespace BeatCam {
    namespace {
        RectTransform* NewRect(char const* name, Transform* parent) {
            auto object = GameObject::New_ctor(name, ArrayW<System::Type*>({static_cast<System::Type*>(csTypeOf(RectTransform*))}));
            object->set_layer(Layer::HmdOnly);
            auto rect = object->GetComponent<RectTransform*>();
            if (parent) rect->SetParent(parent, false);
            return rect;
        }

        void AddImage(Transform* parent, Texture* texture, Color color, Rect area, Rect uv) {
            auto rect = NewRect("BeatCam Preview Image", parent);
            rect->set_anchorMin(Vector2(area.x, area.y));
            rect->set_anchorMax(Vector2(area.x + area.width, area.y + area.height));
            rect->set_offsetMin(Vector2(0, 0));
            rect->set_offsetMax(Vector2(0, 0));
            // The default RawImage material keeps the preview flat on the menu canvas.
            auto image = rect->get_gameObject()->AddComponent<UI::RawImage*>();
            image->set_texture(texture);
            image->set_color(color);
            image->set_uvRect(uv);
            image->set_raycastTarget(false);
        }
    }

    PreviewScreen::PreviewScreen(Transform* parent) {
        auto rect = NewRect("BeatCam Preview", parent);
        screen = rect->get_gameObject();
        if (parent) {
            rect->set_anchorMin(Vector2(0, 0));
            rect->set_anchorMax(Vector2(1, 1));
            rect->set_offsetMin(Vector2(0, 0));
            rect->set_offsetMax(Vector2(0, 0));
            // On a menu screen the screen's canvas layer decides who sees it (a nested canvas of its
            // own did not draw), so this preview shows in recordings whenever UI does.
        } else {
            screen->AddComponent<Canvas*>()->set_renderMode(RenderMode::WorldSpace);
        }
    }

    PreviewScreen::~PreviewScreen() {
        if (screen) {
            screen->SetActive(false);
            Object::Destroy(screen.ptr());
        }
    }

    void PreviewScreen::PlaceInWorld(Vector3 position, Quaternion rotation, float width, float height) {
        auto rect = screen->GetComponent<RectTransform*>();
        rect->set_sizeDelta(Vector2(width * 100, height * 100));
        rect->set_localScale(Vector3(0.01f, 0.01f, 0.01f));
        rect->SetPositionAndRotation(position, rotation);
    }

    void PreviewScreen::FaceViewer(Vector3 viewer) {
        auto transform = screen->get_transform();
        auto const position = transform->get_position();
        // The front of a Unity canvas faces its local negative Z axis.
        Vector3 const away(position.x - viewer.x, 0, position.z - viewer.z);
        if (away.x * away.x + away.z * away.z > .01f)
            transform->set_rotation(Quaternion::LookRotation(away));
    }

    void PreviewScreen::PullForward(float meters) {
        auto transform = screen->get_transform();
        float const scale = transform->get_lossyScale().x;
        if (scale <= 0) return;
        // A canvas faces its local negative Z; its units are scaled down from meters.
        auto position = transform->get_localPosition();
        position.z = -meters / scale;
        transform->set_localPosition(position);
    }

    void PreviewScreen::SetTexture(Texture* texture) {
        ClearImages();
        if (!texture) return;
        auto frame = NewRect("BeatCam Preview Frame", screen->get_transform());
        auto aspect = frame->get_gameObject()->AddComponent<UI::AspectRatioFitter*>();
        aspect->set_aspectRatio(float(texture->get_width()) / texture->get_height());
        aspect->set_aspectMode(UI::AspectRatioFitter::AspectMode::FitInParent);
        Rect const whole(0, 0, 1, 1);
        AddImage(frame, nullptr, Color(0, 0, 0, 1), whole, whole);
        AddImage(frame, texture, Color(1, 1, 1, 1), whole, whole);
    }

    void PreviewScreen::ClearImages() {
        auto parent = screen->get_transform();
        for (int i = parent->get_childCount() - 1; i >= 0; --i) {
            auto child = parent->GetChild(i)->get_gameObject();
            child->SetActive(false);
            Object::Destroy(child);
        }
    }

    void PreviewScreen::SetLayers(std::span<PreviewLayer const> layers, int width, int height) {
        ClearImages();
        auto parent = screen->get_transform();
        Rect const whole(0, 0, 1, 1);
        AddImage(parent, nullptr, Color(0, 0, 0, 1), whole, whole);
        for (auto const& layer : layers) {
            auto const& r = layer.rect;
            float const x0 = std::clamp(float(r.x), 0.0f, float(width));
            float const y0 = std::clamp(float(r.y), 0.0f, float(height));
            float const x1 = std::clamp(float(r.x) + r.width, 0.0f, float(width));
            float const y1 = std::clamp(float(r.y) + r.height, 0.0f, float(height));
            if (x1 <= x0 || y1 <= y0 || !layer.texture) continue;
            Rect const area(x0 / width, y0 / height, (x1 - x0) / width, (y1 - y0) / height);
            Rect const uv((x0 - r.x) / r.width, (y0 - r.y) / r.height, (x1 - x0) / r.width, (y1 - y0) / r.height);
            AddImage(parent, layer.texture, Color(1, 1, 1, 1), area, uv);
        }
    }
}

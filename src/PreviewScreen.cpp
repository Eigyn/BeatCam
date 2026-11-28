#include "PreviewScreen.hpp"

#include <algorithm>

#include "CullingMask.hpp"
#include "UnityEngine/Canvas.hpp"
#include "UnityEngine/Color.hpp"
#include "UnityEngine/Rect.hpp"
#include "UnityEngine/RectTransform.hpp"
#include "UnityEngine/RenderMode.hpp"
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

    void PreviewScreen::SetTexture(Texture* texture, float screenAspect) {
        constexpr int frame = 10000;
        int w = frame, h = frame;
        if (texture && screenAspect > 0) {
            float const aspect = float(texture->get_width()) / texture->get_height() / screenAspect;
            w = int(frame * std::min(1.0f, aspect));
            h = int(frame * std::min(1.0f, 1 / aspect));
        }
        PreviewLayer const layer{texture, {0, (frame - w) / 2, (frame - h) / 2, w, h}};
        SetLayers(texture ? std::span(&layer, 1) : std::span<PreviewLayer const>{}, frame, frame);
    }

    void PreviewScreen::SetLayers(std::span<PreviewLayer const> layers, int width, int height) {
        auto parent = screen->get_transform();
        for (int i = parent->get_childCount() - 1; i >= 0; --i) {
            auto child = parent->GetChild(i)->get_gameObject();
            child->SetActive(false);
            Object::Destroy(child);
        }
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

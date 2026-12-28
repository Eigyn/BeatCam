#include "PreviewScreen.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <tuple>
#include <utility>
#include <vector>

#include "CullingMask.hpp"
#include "PoseMath.hpp"
#include "TMPro/TextAlignmentOptions.hpp"
#include "TMPro/TextMeshProUGUI.hpp"
#include "bsml/shared/Helpers/getters.hpp"
#include "UnityEngine/Canvas.hpp"
#include "UnityEngine/Color.hpp"
#include "UnityEngine/Rect.hpp"
#include "UnityEngine/RenderMode.hpp"
#include "UnityEngine/UI/AspectRatioFitter.hpp"
#include "UnityEngine/UI/Graphic.hpp"
#include "UnityEngine/UI/Image.hpp"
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

        // area: as fractions of the parent.
        void Anchor(RectTransform* rect, Rect area) {
            rect->set_anchorMin(Vector2(area.m_XMin, area.m_YMin));
            rect->set_anchorMax(Vector2(area.m_XMin + area.m_Width, area.m_YMin + area.m_Height));
            rect->set_offsetMin(Vector2(0, 0));
            rect->set_offsetMax(Vector2(0, 0));
        }

        // Where the part of a layer inside a width x height frame goes (as fractions of the frame), and
        // which part of its texture that is. Nothing when none of it is inside.
        std::optional<std::pair<Rect, Rect>> Placement(FrameLayer const& r, int width, int height) {
            float const x0 = std::clamp(float(r.x), 0.0f, float(width));
            float const y0 = std::clamp(float(r.y), 0.0f, float(height));
            float const x1 = std::clamp(float(r.x) + r.width, 0.0f, float(width));
            float const y1 = std::clamp(float(r.y) + r.height, 0.0f, float(height));
            if (x1 <= x0 || y1 <= y0) return std::nullopt;
            return std::pair{Rect(x0 / width, y0 / height, (x1 - x0) / width, (y1 - y0) / height),
                             Rect((x0 - r.x) / r.width, (y0 - r.y) / r.height, (x1 - x0) / r.width, (y1 - y0) / r.height)};
        }

        RectTransform* AddImage(Transform* parent, Texture* texture, Color color, Rect area, Rect uv) {
            auto rect = NewRect("BeatCam Preview Image", parent);
            Anchor(rect, area);
            // The default RawImage material keeps the preview flat on the menu canvas.
            auto image = rect->get_gameObject()->AddComponent<UI::RawImage*>();
            image->set_texture(texture);
            image->set_color(color);
            image->set_uvRect(uv);
            image->set_raycastTarget(false);
            return rect;
        }

        // A thin line along each edge of area, just outside or inside it.
        void AddFrame(Transform* area, Color color = Color(1, 1, 1, .5f), bool inside = false) {
            constexpr float t = .4f;  // canvas units
            struct Edge {
                Vector2 anchorMin, anchorMax, offsetMin, offsetMax;
            };
            Edge const outer[]{
                {Vector2(0, 1), Vector2(1, 1), Vector2(-t, 0), Vector2(t, t)},    // top
                {Vector2(0, 0), Vector2(1, 0), Vector2(-t, -t), Vector2(t, 0)},   // bottom
                {Vector2(0, 0), Vector2(0, 1), Vector2(-t, 0), Vector2(0, 0)},    // left
                {Vector2(1, 0), Vector2(1, 1), Vector2(0, 0), Vector2(t, 0)},     // right
            };
            Edge const inner[]{
                {Vector2(0, 1), Vector2(1, 1), Vector2(0, -t), Vector2(0, 0)},
                {Vector2(0, 0), Vector2(1, 0), Vector2(0, 0), Vector2(0, t)},
                {Vector2(0, 0), Vector2(0, 1), Vector2(0, 0), Vector2(t, 0)},
                {Vector2(1, 0), Vector2(1, 1), Vector2(-t, 0), Vector2(0, 0)},
            };
            for (auto const& e : inside ? inner : outer) {
                auto rect = NewRect("BeatCam Preview Edge", area);
                rect->set_anchorMin(e.anchorMin);
                rect->set_anchorMax(e.anchorMax);
                rect->set_offsetMin(e.offsetMin);
                rect->set_offsetMax(e.offsetMax);
                auto image = rect->get_gameObject()->AddComponent<UI::Image*>();
                image->set_color(color);
                image->set_raycastTarget(false);
            }
        }

        void AddGuides(Transform* frame, std::span<float const> guides) {
            for (float const x : guides) {
                auto rect = NewRect("BeatCam Preview Guide", frame);
                rect->set_anchorMin(Vector2(x, 0));
                rect->set_anchorMax(Vector2(x, 1));
                rect->set_offsetMin(Vector2(-.2f, 0));
                rect->set_offsetMax(Vector2(.2f, 0));
                auto image = rect->get_gameObject()->AddComponent<UI::Image*>();
                image->set_color(Color(1, .8f, 0, .9f));
                image->set_raycastTarget(false);
            }
        }

        // PaintOutlines goes by the order of its children: AddFrame's edges, then the name.
        constexpr int kNameChild = 4;

        RectTransform* AddCameraOutline(Transform* frame, Rect area, std::string const& name, bool showName) {
            auto rect = NewRect("BeatCam Preview Camera", frame);
            Anchor(rect, area);
            AddFrame(rect, Color(1, 1, 1, 1), true);
            // Flat text: the menu's curved text bends onto the panel's surface, which drops the
            // preview's pull toward the viewer and leaves the label far from its outline.
            auto labelRect = NewRect("BeatCam Preview Camera Name", rect);
            labelRect->set_anchorMin(Vector2(0, 0));
            labelRect->set_anchorMax(Vector2(1, 1));
            labelRect->set_offsetMin(Vector2(1, 1));
            labelRect->set_offsetMax(Vector2(-1, -.6f));
            auto label = labelRect->get_gameObject()->AddComponent<TMPro::TextMeshProUGUI*>();
            label->set_font(BSML::Helpers::GetMainTextFont());
            label->set_fontSharedMaterial(BSML::Helpers::GetMainUIFontMaterial());
            label->set_fontSize(2.6f);
            label->set_text(name);
            label->set_alignment(TMPro::TextAlignmentOptions::TopLeft);
            label->set_raycastTarget(false);
            labelRect->get_gameObject()->SetActive(showName);
            return rect;
        }
    }

    PreviewScreen::PreviewScreen(Transform* parent) {
        auto rect = NewRect("BeatCam Preview", parent);
        screen = rect->get_gameObject();
        if (parent) {
            Anchor(rect, Rect(0, 0, 1, 1));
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
            transform->set_rotation(PoseMath::LookRotation<Quaternion>(away));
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

    void PreviewScreen::MoveToward(Vector3 target, float meters) {
        auto transform = screen->get_transform();
        auto const at = transform->get_position();
        float const x = target.x - at.x, z = target.z - at.z;
        float const distance = std::sqrt(x * x + z * z);
        if (distance <= meters) return;
        transform->set_position(Vector3(at.x + x / distance * meters, at.y, at.z + z / distance * meters));
    }

    void PreviewScreen::ClearImages() {
        named.clear();
        grip.reset();
        auto parent = screen->get_transform();
        for (int i = parent->get_childCount() - 1; i >= 0; --i) {
            auto child = parent->GetChild(i)->get_gameObject();
            child->SetActive(false);
            Object::Destroy(child);
        }
    }

    void PreviewScreen::SetLayers(std::span<PreviewLayer const> layers, int width, int height, std::span<float const> guides) {
        ClearImages();
        frameWidth = width;
        frameHeight = height;
        // The output's shape inside the screen, which on a menu panel has another shape.
        auto parent = NewRect("BeatCam Preview Frame", screen->get_transform());
        frame = parent;
        auto aspect = parent->get_gameObject()->AddComponent<UI::AspectRatioFitter*>();
        aspect->set_aspectRatio(float(width) / height);
        aspect->set_aspectMode(UI::AspectRatioFitter::AspectMode::FitInParent);
        AddFrame(parent);
        Rect const whole(0, 0, 1, 1);
        AddImage(parent, nullptr, Color(0, 0, 0, 1), whole, whole);
        std::vector<std::tuple<Rect, PreviewLayer const*, RectTransform*>> outlined;
        for (auto const& layer : layers) {
            auto const place = Placement(layer.rect, width, height);
            if (!place || !layer.texture) continue;
            auto picture = AddImage(parent, layer.texture, Color(1, 1, 1, 1), place->first, place->second);
            if (!layer.name.empty()) outlined.emplace_back(place->first, &layer, picture);
        }
        // Over every picture, so a covered camera still shows where it sits.
        for (auto const& [area, layer, picture] : outlined)
            named.try_emplace(layer->name, Placed{picture, AddCameraOutline(parent, area, layer->name, showNames)});
        PaintOutlines();
        AddGuides(parent, guides);
    }

    bool PreviewScreen::MoveLayer(std::string const& name, FrameLayer const& rect, Texture* texture) {
        auto const it = named.find(name);
        auto const place = Placement(rect, frameWidth, frameHeight);
        if (it == named.end() || !it->second.picture || !place) return false;
        Anchor(it->second.picture.ptr(), place->first);
        auto image = it->second.picture->GetComponent<UI::RawImage*>();
        image->set_uvRect(place->second);
        if (texture) image->set_texture(texture);
        if (it->second.outline) Anchor(it->second.outline.ptr(), place->first);
        return true;
    }

    void PreviewScreen::Highlight(std::string const& name) {
        highlighted = name;
        PaintOutlines();
    }

    void PreviewScreen::ShowGrip(std::string const& name, std::optional<CanvasLayout::Grip> held) {
        if (held == grip && (!held || name == gripped)) return;
        gripped = name;
        grip = held;
        PaintOutlines();
    }

    void PreviewScreen::ShowNames(bool show) {
        showNames = show;
        for (auto const& [name, placed] : named)
            if (placed.outline) placed.outline->GetChild(kNameChild)->get_gameObject()->SetActive(show);
    }

    void PreviewScreen::PaintOutlines() {
        for (auto const& [name, placed] : named) {
            if (!placed.outline) continue;
            Color const color = name == highlighted ? Color(0, .75f, 1, 1) : Color(1, 1, 1, .6f);
            bool lit[kNameChild + 1]{};
            if (grip && name == gripped) {
                bool const whole = grip->x == 0 && grip->y == 0;
                lit[0] = whole || grip->y > 0;
                lit[1] = whole || grip->y < 0;
                lit[2] = whole || grip->x < 0;
                lit[3] = whole || grip->x > 0;
            }
            for (int i = 0; i <= kNameChild; ++i)
                placed.outline->GetChild(i)->GetComponent<UI::Graphic*>()->set_color(lit[i] ? Color(1, .8f, .2f, 1) : color);
        }
    }
}

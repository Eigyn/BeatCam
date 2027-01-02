#include "Icons.hpp"

#include <algorithm>
#include <cmath>

#include "UnityEngine/Color.hpp"
#include "UnityEngine/Texture2D.hpp"
#include "bsml/shared/Helpers/utilities.hpp"

using namespace UnityEngine;

namespace Qamera2::Icons {
    namespace {
        constexpr int kSize = 64;

        // distance(x, y): to the shape's edge, below 0 inside it.
        template <typename Distance>
        Sprite* Draw(SafePtrUnity<Sprite>& icon, Distance distance) {
            if (!icon) {
                ArrayW<Color> pixels(kSize * kSize);
                for (int y = 0; y < kSize; ++y)
                    for (int x = 0; x < kSize; ++x)
                        pixels[y * kSize + x] = Color(1, 1, 1, std::clamp(.5f - distance(float(x), float(y)), 0.f, 1.f));
                auto texture = Texture2D::New_ctor(kSize, kSize);
                texture->SetPixels(pixels);
                texture->Apply();
                icon = BSML::Utilities::LoadSpriteFromTexture(texture);
            }
            return icon.ptr();
        }

        float Line(float x, float y, float x0, float y0, float x1, float y1) {
            float const dx = x1 - x0, dy = y1 - y0;
            float const t = std::clamp(((x - x0) * dx + (y - y0) * dy) / (dx * dx + dy * dy), 0.f, 1.f);
            return std::hypot(x - x0 - t * dx, y - y0 - t * dy);
        }

        float TurnArrow(float x, float y) {
            constexpr float bend = 39, top = 42, bottom = 14, tip = 9;
            float const turn = x < bend ? 100 : std::abs(std::hypot(x - bend, y - (top + bottom) / 2) - (top - bottom) / 2);
            return std::min({Line(x, y, tip, top, bend, top), Line(x, y, 24, bottom, bend, bottom), turn,
                             Line(x, y, tip, top, tip + 12, top + 12), Line(x, y, tip, top, tip + 12, top - 12)}) - 3.2f;
        }
    }

    Sprite* Magnifier(bool magnified) {
        static SafePtrUnity<Sprite> icons[2];
        return Draw(icons[magnified], [magnified](float x, float y) {
            float const dx = x - 25, dy = y - 38;
            float const lens = std::abs(std::hypot(dx, dy) - 19) - 2.8f;
            float const t = std::clamp((dx - dy) * .5f, 13.f, 31.f);
            float const handle = std::hypot(dx - t, dy + t) - 3.5f;
            float mark = std::max(std::abs(dx) - 10, std::abs(dy) - 2);
            if (!magnified) mark = std::min(mark, std::max(std::abs(dy) - 10, std::abs(dx) - 2));
            return std::min({lens, handle, mark});
        });
    }

    Sprite* Undo() {
        static SafePtrUnity<Sprite> icon;
        return Draw(icon, TurnArrow);
    }

    Sprite* Redo() {
        static SafePtrUnity<Sprite> icon;
        return Draw(icon, [](float x, float y) { return TurnArrow(kSize - 1 - x, y); });
    }

    Sprite* CameraNames(bool on) {
        static SafePtrUnity<Sprite> icons[2];
        return Draw(icons[on], [on](float x, float y) {
            float const frame = std::abs(std::max(std::abs(x - 31.5f) - 27, std::abs(y - 31.5f) - 20)) - 2.4f;
            float const shape = std::min(frame, Line(x, y, 14, 42, 32, 42) - 3.2f);
            if (on) return shape;
            float const cross = Line(x, y, 8, 6, 55, 57);
            return std::min(std::max(shape, 7 - cross), cross - 2.8f);
        });
    }
}

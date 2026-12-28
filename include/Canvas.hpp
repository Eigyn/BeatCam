#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <span>
#include <vector>

// The canvas: the 16:9 screen BeatCam's cameras are laid out on, like Camera2's monitor. The
// settings controls, previews, recordings and the headset's capture all place cameras through
// these functions, so they agree to the pixel.
namespace BeatCam::CanvasLayout {
    struct Size {
        int width, height;
        char const* name;
    };
    inline constexpr std::array<Size, 3> kSizes{{{1280, 720, "720p"}, {1920, 1080, "1080p"}, {2560, 1440, "1440p"}}};

    // The lower one on a tie.
    constexpr Size const& Nearest(int height) {
        auto distance = [height](Size const& s) { return s.height > height ? s.height - height : height - s.height; };
        Size const* best = &kSizes[0];
        for (auto const& size : kSizes)
            if (distance(size) < distance(*best)) best = &size;
        return *best;
    }

    // A portrait (9:16) video of the canvas is its middle at full height. The width is a multiple of
    // 16 for the encoder, so it can be a few pixels off 9:16.
    constexpr int PortraitWidth(int width, int height) {
        int const w = int(height * 9.0 / 16 / 16 + .5) * 16;
        return w < width ? w : width;
    }

    // A camera's part of the canvas as fractions of it, x and y from the lower-left corner.
    struct Area {
        float x = 0, y = 0, width = 1, height = 1;
        bool operator==(Area const&) const = default;
    };
    inline constexpr float kMinSize = .05f;

    // NaN-safe: anything not >= lo becomes lo.
    constexpr float Clamp(float v, float lo, float hi) { return v >= lo ? (v <= hi ? v : hi) : lo; }

    // Inside the canvas: the size fitted first, then the corner shifted in. Older files can reach past it.
    constexpr Area Fit(Area a) {
        a.width = Clamp(a.width, kMinSize, 1);
        a.height = Clamp(a.height, kMinSize, 1);
        a.x = Clamp(a.x, 0, 1 - a.width);
        a.y = Clamp(a.y, 0, 1 - a.height);
        return a;
    }

    constexpr Area Move(Area a, float x, float y) {
        a = Fit(a);
        a.x = Clamp(x, 0, 1 - a.width);
        a.y = Clamp(y, 0, 1 - a.height);
        return a;
    }

    constexpr Area Resize(Area a, float width, float height) {
        a = Fit(a);
        a.width = Clamp(width, kMinSize, 1 - a.x);
        a.height = Clamp(height, kMinSize, 1 - a.y);
        return a;
    }

    struct Grip {
        int x = 0, y = 0;  // -1: left or bottom edge, 1: right or top, both 0: the middle
        bool operator==(Grip const&) const = default;
    };

    struct Reach {
        float x, y;
    };
    inline constexpr float kReachOutside = 1.f / 3;

    constexpr std::optional<int> GripSide(float at, float size, float reach) {
        float const inside = std::min(reach, size / 4), outside = reach * kReachOutside;
        if (at < -outside || at > size + outside) return std::nullopt;
        return at < inside ? -1 : at > size - inside ? 1 : 0;
    }

    constexpr std::optional<Grip> GripAt(Area a, float x, float y, Reach reach) {
        auto const h = GripSide(x - a.x, a.width, reach.x), v = GripSide(y - a.y, a.height, reach.y);
        if (!h || !v) return std::nullopt;
        return Grip{*h, *v};
    }

    constexpr bool Within(Area inner, Area outer) {
        constexpr float slack = 1e-4f;
        return inner.x >= outer.x - slack && inner.x + inner.width <= outer.x + outer.width + slack &&
               inner.y >= outer.y - slack && inner.y + inner.height <= outer.y + outer.height + slack;
    }

    struct PickedFrame {
        size_t index;
        Grip grip;
    };

    // frames: in drawing order. The top one is picked, or one within it, as outlines show through pictures.
    constexpr std::optional<PickedFrame> PickFrame(std::span<Area const> frames, std::optional<size_t> selected, float x, float y,
                                                   Reach reach) {
        std::optional<PickedFrame> picked;
        for (size_t i = frames.size(); i-- > 0;) {
            auto const grip = GripAt(frames[i], x, y, reach);
            if (!grip) continue;
            if (picked) {
                auto const& top = frames[picked->index];
                if (!Within(frames[i], top) || (Within(top, frames[i]) && selected != i)) continue;
            }
            picked = PickedFrame{i, *grip};
        }
        return picked;
    }

    inline float Step(float from, float by) { return std::abs(by) < .005f ? from : std::round((from + by) * 100) / 100; }

    inline Area Drag(Area a, Grip grip, float dx, float dy) {
        a = Fit(a);
        if (grip == Grip{}) return Move(a, Step(a.x, dx), Step(a.y, dy));
        auto pull = [](float& low, float& size, int side, float by) {
            float const high = low + size;
            if (side < 0) {
                low = Clamp(Step(low, by), 0, high - kMinSize);
                size = high - low;
            } else if (side > 0) {
                size = Clamp(Step(high, by), low + kMinSize, 1) - low;
            }
        };
        pull(a.x, a.width, grip.x, dx);
        pull(a.y, a.height, grip.y, dy);
        return a;
    }

    // Grown to fill the canvas with its shape kept, centered.
    constexpr Area Enlarge(Area a) {
        a = Fit(a);
        float const scale = 1 / (a.width > a.height ? a.width : a.height);
        a.width *= scale;
        a.height *= scale;
        a.x = (1 - a.width) / 2;
        a.y = (1 - a.height) / 2;
        return a;
    }

    enum class PreviewMode { All, Selected, Magnified };

    // Filtering out other cameras must leave this camera in its recorded position.
    constexpr Area PreviewArea(Area area, PreviewMode mode) {
        return mode == PreviewMode::Magnified ? Enlarge(area) : area;
    }

    struct Pixels {
        int x, y, width, height;
    };

    // The area in a width x height canvas. Its size depends only on the area's size, so a moved
    // camera keeps its texture, and the corner is clamped after rounding so no pixel spills over.
    inline Pixels ToPixels(Area a, int width, int height) {
        a = Fit(a);
        auto round = [](float v, int lo, int hi) { int const r = int(std::lround(v)); return r < lo ? lo : r > hi ? hi : r; };
        int const w = round(a.width * width, 1, width), h = round(a.height * height, 1, height);
        return {round(a.x * width, 0, width - w), round(a.y * height, 0, height - h), w, h};
    }

    // Whether the pictures drawn over one hide all of it, together (camera pictures are opaque).
    inline bool Covered(Pixels below, std::span<Pixels const> above) {
        std::vector<Pixels> open{below};  // its parts that still show
        for (auto const& a : above) {
            std::vector<Pixels> rest;
            for (auto const& b : open) {
                int const ax = a.x + a.width, ay = a.y + a.height, bx = b.x + b.width, by = b.y + b.height;
                if (a.x >= bx || ax <= b.x || a.y >= by || ay <= b.y) {
                    rest.push_back(b);
                    continue;
                }
                // What a leaves of b: the strips below and above it, then the ones beside it.
                int const y0 = std::max(a.y, b.y), y1 = std::min(ay, by);
                if (b.y < a.y) rest.push_back({b.x, b.y, b.width, a.y - b.y});
                if (ay < by) rest.push_back({b.x, ay, b.width, by - ay});
                if (b.x < a.x) rest.push_back({b.x, y0, a.x - b.x, y1 - y0});
                if (ax < bx) rest.push_back({ax, y0, bx - ax, y1 - y0});
            }
            open = std::move(rest);
        }
        return open.empty();
    }
}

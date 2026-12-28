#pragma once

#include <cmath>
#include <numbers>

// Unity's pose math in plain C++, for code that runs every frame: a binding call goes through il2cpp's
// runtime_invoke, which boxes each returned vector or quaternion on the GC heap.
// V is any type with x, y, z and Q any with x, y, z, w, so the tests run without Unity.
namespace BeatCam::PoseMath {
    template <typename V>
    constexpr V Add(V a, V b) { return V{a.x + b.x, a.y + b.y, a.z + b.z}; }

    template <typename V>
    constexpr V Sub(V a, V b) { return V{a.x - b.x, a.y - b.y, a.z - b.z}; }

    template <typename V>
    constexpr float Dot(V a, V b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

    // Vector3.LerpUnclamped.
    template <typename V>
    constexpr V Lerp(V a, V b, float t) { return V{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t}; }

    // a * b: b's rotation first, then a's.
    template <typename Q>
    constexpr Q Mul(Q a, Q b) {
        return Q{a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y + a.y * b.w + a.z * b.x - a.x * b.z,
                 a.w * b.z + a.z * b.w + a.x * b.y - a.y * b.x, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
    }

    // q * v, for a unit quaternion.
    template <typename Q, typename V>
    constexpr V Rotate(Q q, V v) {
        float const x = 2 * (q.y * v.z - q.z * v.y), y = 2 * (q.z * v.x - q.x * v.z), z = 2 * (q.x * v.y - q.y * v.x);
        return V{v.x + q.w * x + q.y * z - q.z * y, v.y + q.w * y + q.z * x - q.x * z, v.z + q.w * z + q.x * y - q.y * x};
    }

    // Quaternion.Euler: degrees, turning around z, then x, then y.
    template <typename Q>
    Q Euler(float x, float y, float z) {
        constexpr float kHalf = std::numbers::pi_v<float> / 360;
        float const sx = std::sin(x * kHalf), cx = std::cos(x * kHalf), sy = std::sin(y * kHalf), cy = std::cos(y * kHalf),
                    sz = std::sin(z * kHalf), cz = std::cos(z * kHalf);
        return Q{sx * cy * cz + cx * sy * sz, cx * sy * cz - sx * cy * sz, cx * cy * sz - sx * sy * cz, cx * cy * cz + sx * sy * sz};
    }

    // Quaternion.LookRotation with world up. direction needs no particular length.
    template <typename Q, typename V>
    Q LookRotation(V direction) {
        constexpr float kDegrees = 180 / std::numbers::pi_v<float>;
        return Euler<Q>(-std::atan2(direction.y, std::hypot(direction.x, direction.z)) * kDegrees,
                        std::atan2(direction.x, direction.z) * kDegrees, 0);
    }
}

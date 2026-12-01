#pragma once

#include <cmath>
#include <cstdint>

namespace dmc {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;

struct Vec2 {
    float x = 0.0f;
    float y = 0.0f;

    float length_sq() const { return x * x + y * y; }
    float length() const { return std::sqrt(length_sq()); }
};

struct Vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;

    Vec3 operator+(const Vec3& rhs) const { return {x + rhs.x, y + rhs.y, z + rhs.z}; }
    Vec3 operator-(const Vec3& rhs) const { return {x - rhs.x, y - rhs.y, z - rhs.z}; }
    Vec3 operator*(float s) const { return {x * s, y * s, z * s}; }

    float length_sq() const { return x * x + y * y + z * z; }
    float length() const { return std::sqrt(length_sq()); }
};

struct AABB {
    Vec3 min;
    Vec3 max;

    bool contains_xz(const Vec3& p) const {
        return p.x >= min.x && p.x <= max.x && p.z >= min.z && p.z <= max.z;
    }

    bool contains(const Vec3& p) const {
        return p.x >= min.x && p.x <= max.x &&
               p.y >= min.y && p.y <= max.y &&
               p.z >= min.z && p.z <= max.z;
    }
};

// Formato nativo de cor do PSP GU: ABGR8888 (0xAABBGGRR)
constexpr uint32_t rgba8(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {
    return (static_cast<uint32_t>(a) << 24) |
           (static_cast<uint32_t>(b) << 16) |
           (static_cast<uint32_t>(g) << 8)  |
           static_cast<uint32_t>(r);
}

inline float clampf(float v, float lo, float hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

inline float lerpf(float a, float b, float t) {
    return a + (b - a) * t;
}

inline Vec3 cross(const Vec3& a, const Vec3& b) {
    return {
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x
    };
}

inline Vec3 normalize_or_zero(const Vec3& v) {
    float len = v.length();
    if (len < 1e-5f) return {0.0f, 0.0f, 0.0f};
    float inv = 1.0f / len;
    return {v.x * inv, v.y * inv, v.z * inv};
}

inline float wrap_angle(float rad) {
    while (rad > kPi) rad -= kTwoPi;
    while (rad < -kPi) rad += kTwoPi;
    return rad;
}

inline float move_angle_towards(float current, float target, float max_step) {
    float diff = wrap_angle(target - current);
    if (std::fabs(diff) <= max_step) {
        return target;
    }
    return wrap_angle(current + (diff > 0.0f ? max_step : -max_step));
}

} // namespace dmc

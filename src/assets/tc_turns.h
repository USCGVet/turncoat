#pragma once

// Turns of bones: small helpers for whoever poses arms and legs.

#include "../core/math.h"

#include <cmath>

namespace turncoat::assets::turns {

constexpr float kDeg = 3.14159265f / 180.0f;
constexpr float kRound = 6.28318531f;

inline float eased(float x) {
    x = clamp_val(x, 0.0f, 1.0f);
    return x * x * (3.0f - 2.0f * x);
}
inline float part_of(float x) { return x - std::floor(x); }
inline Quat back_of(const Quat& q) { return { -q.x, -q.y, -q.z, q.w }; }
inline Vec3 turned(const Quat& q, const Vec3& v) {
    const Vec3 u{ q.x, q.y, q.z }, t = cross(u, v) * 2.0f;
    return v + t * q.w + cross(u, t);
}
inline Quat about(const Vec3& axis, float a) {
    const float s = std::sin(0.5f * a);
    return { axis.x * s, axis.y * s, axis.z * s, std::cos(0.5f * a) };
}
// How something is turned that looks `yaw` to the right, leans ahead by `lean` and has its right side up by `roll`
inline Quat turn(float yaw, float lean, float roll = 0.0f) {
    Quat q = about({ 0.0f, 1.0f, 0.0f }, yaw) * about({ 1.0f, 0.0f, 0.0f }, lean);
    if (roll != 0.0f) q = q * about({ 0.0f, 0.0f, 1.0f }, roll);
    return q;
}
inline Quat mixed(const Quat& a, const Quat& b, float t) { // the short way round
    const float s = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w < 0.0f ? -t : t, r = 1.0f - t;
    return Quat{ a.x * r + b.x * s, a.y * r + b.y * s, a.z * r + b.z * s, a.w * r + b.w * s }.normalized();
}
inline Quat share_of(const Quat& q, float k) { return mixed(Quat::identity(), q, k); }
inline Quat between(const Vec3& a, const Vec3& b) { // the shortest turn from one direction to another
    const Vec3 n = cross(a, b);
    const float c = dot(a, b);
    if (c < -0.9999f) return about(normalize(cross(a, std::fabs(a.x) < 0.8f ? Vec3{ 1.0f, 0.0f, 0.0f } : Vec3{ 0.0f, 1.0f, 0.0f })), 3.14159265f);
    return Quat{ n.x, n.y, n.z, 1.0f + c }.normalized();
}
inline Quat of_axes(const Vec3& x, const Vec3& y, const Vec3& z) { // where the three axes go
    Quat q;
    const float t = x.x + y.y + z.z;
    if (t > 0.0f) {
        const float s = std::sqrt(t + 1.0f) * 2.0f;
        q = { (y.z - z.y) / s, (z.x - x.z) / s, (x.y - y.x) / s, 0.25f * s };
    } else if (x.x > y.y && x.x > z.z) {
        const float s = std::sqrt(1.0f + x.x - y.y - z.z) * 2.0f;
        q = { 0.25f * s, (y.x + x.y) / s, (z.x + x.z) / s, (y.z - z.y) / s };
    } else if (y.y > z.z) {
        const float s = std::sqrt(1.0f + y.y - x.x - z.z) * 2.0f;
        q = { (y.x + x.y) / s, 0.25f * s, (z.y + y.z) / s, (z.x - x.z) / s };
    } else {
        const float s = std::sqrt(1.0f + z.z - x.x - y.y) * 2.0f;
        q = { (z.x + x.z) / s, (z.y + y.z) / s, 0.25f * s, (x.y - y.x) / s };
    }
    return q.normalized();
}
inline Quat frame(const Vec3& along, const Vec3& toward) { // first axis exactly there, second as near as it can be
    const Vec3 a = normalize(along), b = normalize(toward - a * dot(a, toward), { 0.0f, 1.0f, 0.0f });
    return of_axes(a, b, cross(a, b));
}
inline Mat4 matrix_of(const Quat& q, const Vec3& at) {
    Mat4 m = q.to_mat4();
    m.m[3][0] = at.x;
    m.m[3][1] = at.y;
    m.m[3][2] = at.z;
    return m;
}

} // namespace turncoat::assets::turns

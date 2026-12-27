#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <xmmintrin.h>

namespace turncoat {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;
constexpr float kHalfPi = 1.57079632679489661923f;

inline float deg_to_rad(float deg) { return deg * (kPi / 180.0f); }
inline float rad_to_deg(float rad) { return rad * (180.0f / kPi); }

template <typename T>
inline T clamp_val(T v, T lo, T hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

inline float saturate(float v) { return clamp_val(v, 0.0f, 1.0f); }
inline float lerp(float a, float b, float t) { return a + (b - a) * t; }

inline float smoothstep(float edge0, float edge1, float x) {
    float t = saturate((x - edge0) / (edge1 - edge0));
    return t * t * (3.0f - 2.0f * t);
}

inline float wrap_angle(float rad) {
    while (rad > kPi) rad -= kTwoPi;
    while (rad < -kPi) rad += kTwoPi;
    return rad;
}

struct Vec2 {
    float x = 0.0f;
    float y = 0.0f;

    constexpr Vec2() = default;
    constexpr Vec2(float x_, float y_) : x(x_), y(y_) {}

    Vec2 operator+(const Vec2& o) const { return {x + o.x, y + o.y}; }
    Vec2 operator-(const Vec2& o) const { return {x - o.x, y - o.y}; }
    Vec2 operator*(float s) const { return {x * s, y * s}; }
    Vec2 operator/(float s) const { return {x / s, y / s}; }
    Vec2 operator-() const { return {-x, -y}; }
    Vec2& operator+=(const Vec2& o) { x += o.x; y += o.y; return *this; }
    Vec2& operator-=(const Vec2& o) { x -= o.x; y -= o.y; return *this; }
    Vec2& operator*=(float s) { x *= s; y *= s; return *this; }
};

struct Vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;

    constexpr Vec3() = default;
    constexpr Vec3(float x_, float y_, float z_) : x(x_), y(y_), z(z_) {}
    explicit constexpr Vec3(float v) : x(v), y(v), z(v) {}

    Vec3 operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec3 operator-(const Vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    Vec3 operator*(float s) const { return {x * s, y * s, z * s}; }
    Vec3 operator*(const Vec3& o) const { return {x * o.x, y * o.y, z * o.z}; }
    Vec3 operator/(float s) const { return {x / s, y / s, z / s}; }
    Vec3 operator-() const { return {-x, -y, -z}; }
    Vec3& operator+=(const Vec3& o) { x += o.x; y += o.y; z += o.z; return *this; }
    Vec3& operator-=(const Vec3& o) { x -= o.x; y -= o.y; z -= o.z; return *this; }
    Vec3& operator*=(float s) { x *= s; y *= s; z *= s; return *this; }
    Vec3& operator/=(float s) { x /= s; y /= s; z /= s; return *this; }
};

inline Vec3 operator*(float s, const Vec3& v) { return {v.x * s, v.y * s, v.z * s}; }

struct Vec4 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float w = 0.0f;

    constexpr Vec4() = default;
    constexpr Vec4(float x_, float y_, float z_, float w_) : x(x_), y(y_), z(z_), w(w_) {}
    constexpr Vec4(const Vec3& v, float w_) : x(v.x), y(v.y), z(v.z), w(w_) {}

    Vec4 operator+(const Vec4& o) const { return {x + o.x, y + o.y, z + o.z, w + o.w}; }
    Vec4 operator-(const Vec4& o) const { return {x - o.x, y - o.y, z - o.z, w - o.w}; }
    Vec4 operator*(float s) const { return {x * s, y * s, z * s, w * s}; }
    Vec3 xyz() const { return {x, y, z}; }
};

inline float dot(const Vec2& a, const Vec2& b) { return a.x * b.x + a.y * b.y; }
inline float length_sq(const Vec2& v) { return dot(v, v); }
inline float length(const Vec2& v) { return std::sqrt(length_sq(v)); }

inline float dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 cross(const Vec3& a, const Vec3& b) {
    return {
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x
    };
}
inline float length_sq(const Vec3& v) { return dot(v, v); }
inline float length(const Vec3& v) { return std::sqrt(length_sq(v)); }
inline float distance_sq(const Vec3& a, const Vec3& b) { return length_sq(a - b); }
inline float distance(const Vec3& a, const Vec3& b) { return length(a - b); }

inline Vec3 normalize(const Vec3& v, const Vec3& fallback = {0.0f, 1.0f, 0.0f}) {
    float len_sq = length_sq(v);
    if (len_sq <= 1e-12f) return fallback;
    float inv = 1.0f / std::sqrt(len_sq);
    return {v.x * inv, v.y * inv, v.z * inv};
}

inline Vec3 lerp(const Vec3& a, const Vec3& b, float t) {
    return {lerp(a.x, b.x, t), lerp(a.y, b.y, t), lerp(a.z, b.z, t)};
}

inline Vec4 lerp(const Vec4& a, const Vec4& b, float t) {
    return {lerp(a.x, b.x, t), lerp(a.y, b.y, t), lerp(a.z, b.z, t), lerp(a.w, b.w, t)};
}

inline Vec3 vec_min(const Vec3& a, const Vec3& b) {
    return {std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)};
}

inline Vec3 vec_max(const Vec3& a, const Vec3& b) {
    return {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)};
}

// ============================================================================
// Mat4: DirectX Left-Handed (+X right, +Y up, +Z forward), Row-Major Storage
// ============================================================================
// Convention (matches DirectXMath):
// - Memory layout is row-major: m[row][col].
// - Translation lives in row 3: (m[3][0], m[3][1], m[3][2], 1.0f).
// - Basis vectors live in rows 0 (Right), 1 (Up), 2 (Forward).
// - Point transform is row-vector: v_out = v * M.
// - Concatenation: (A * B) applies A first, then B (so World * View * Proj).
//
// HLSL Interop:
// - Option A (recommended): Declare `row_major float4x4` in HLSL cbuffers,
//   upload Mat4 directly without transposing, and compute `mul(float4(p, 1), M)`.
// - Option B: Upload `M.transposed()` into default (column_major) HLSL
//   `float4x4` cbuffers, and compute `mul(M, float4(p, 1))`.
struct Mat4 {
    float m[4][4] = {
        {1, 0, 0, 0},
        {0, 1, 0, 0},
        {0, 0, 1, 0},
        {0, 0, 0, 1}
    };

    static Mat4 identity() { return Mat4{}; }

    static Mat4 translation(const Vec3& t) {
        Mat4 r;
        r.m[3][0] = t.x;
        r.m[3][1] = t.y;
        r.m[3][2] = t.z;
        return r;
    }

    static Mat4 scale(const Vec3& s) {
        Mat4 r;
        r.m[0][0] = s.x;
        r.m[1][1] = s.y;
        r.m[2][2] = s.z;
        return r;
    }

    static Mat4 scale(float s) { return scale({s, s, s}); }

    // Left-handed clockwise rotations when looking along +axis toward origin
    static Mat4 rotation_x(float rad) {
        float c = std::cos(rad), s = std::sin(rad);
        Mat4 r;
        r.m[1][1] = c;  r.m[1][2] = s;
        r.m[2][1] = -s; r.m[2][2] = c;
        return r;
    }

    static Mat4 rotation_y(float rad) {
        float c = std::cos(rad), s = std::sin(rad);
        Mat4 r;
        r.m[0][0] = c; r.m[0][2] = -s;
        r.m[2][0] = s; r.m[2][2] = c;
        return r;
    }

    static Mat4 rotation_z(float rad) {
        float c = std::cos(rad), s = std::sin(rad);
        Mat4 r;
        r.m[0][0] = c;  r.m[0][1] = s;
        r.m[1][0] = -s; r.m[1][1] = c;
        return r;
    }

    Mat4 operator*(const Mat4& b) const {
        Mat4 r;
        const __m128 b0 = _mm_loadu_ps(b.m[0]), b1 = _mm_loadu_ps(b.m[1]), b2 = _mm_loadu_ps(b.m[2]), b3 = _mm_loadu_ps(b.m[3]);
        for (int row = 0; row < 4; ++row) {
            __m128 v = _mm_mul_ps(_mm_set1_ps(m[row][0]), b0);
            v = _mm_add_ps(v, _mm_mul_ps(_mm_set1_ps(m[row][1]), b1));
            v = _mm_add_ps(v, _mm_mul_ps(_mm_set1_ps(m[row][2]), b2));
            v = _mm_add_ps(v, _mm_mul_ps(_mm_set1_ps(m[row][3]), b3));
            _mm_storeu_ps(r.m[row], v);
        }
        return r;
    }

    // Apply roll (Z), then pitch (X), then yaw (Y)
    static Mat4 rotation_yaw_pitch_roll(float yaw_rad, float pitch_rad, float roll_rad) {
        return rotation_z(roll_rad) * rotation_x(pitch_rad) * rotation_y(yaw_rad);
    }

    // TC2 StaticObjects.con rotation is (yaw, pitch, roll) in degrees
    static Mat4 from_tc2_transform(const Vec3& pos, const Vec3& yaw_pitch_roll_deg, const Vec3& sc = {1.0f, 1.0f, 1.0f}) {
        return scale(sc) *
               rotation_yaw_pitch_roll(
                   deg_to_rad(yaw_pitch_roll_deg.x),
                   deg_to_rad(yaw_pitch_roll_deg.y),
                   deg_to_rad(yaw_pitch_roll_deg.z)) *
               translation(pos);
    }

    static Mat4 look_at_lh(const Vec3& eye, const Vec3& target, const Vec3& up) {
        Vec3 zaxis = normalize(target - eye, {0.0f, 0.0f, 1.0f});
        Vec3 xaxis = normalize(cross(up, zaxis), {1.0f, 0.0f, 0.0f});
        Vec3 yaxis = cross(zaxis, xaxis);

        Mat4 r;
        r.m[0][0] = xaxis.x; r.m[0][1] = yaxis.x; r.m[0][2] = zaxis.x; r.m[0][3] = 0.0f;
        r.m[1][0] = xaxis.y; r.m[1][1] = yaxis.y; r.m[1][2] = zaxis.y; r.m[1][3] = 0.0f;
        r.m[2][0] = xaxis.z; r.m[2][1] = yaxis.z; r.m[2][2] = zaxis.z; r.m[2][3] = 0.0f;
        r.m[3][0] = -dot(xaxis, eye);
        r.m[3][1] = -dot(yaxis, eye);
        r.m[3][2] = -dot(zaxis, eye);
        r.m[3][3] = 1.0f;
        return r;
    }

    // Direct3D 11 left-handed perspective (NDC Z in [0, 1])
    static Mat4 perspective_lh(float fov_y_rad, float aspect, float near_z, float far_z) {
        float y_scale = 1.0f / std::tan(fov_y_rad * 0.5f);
        float x_scale = y_scale / std::max(aspect, 1e-4f);
        float inv_range = far_z / (far_z - near_z);

        Mat4 r{};
        r.m[0][0] = x_scale; r.m[0][1] = 0;       r.m[0][2] = 0;                  r.m[0][3] = 0;
        r.m[1][0] = 0;       r.m[1][1] = y_scale; r.m[1][2] = 0;                  r.m[1][3] = 0;
        r.m[2][0] = 0;       r.m[2][1] = 0;       r.m[2][2] = inv_range;          r.m[2][3] = 1.0f;
        r.m[3][0] = 0;       r.m[3][1] = 0;       r.m[3][2] = -near_z * inv_range; r.m[3][3] = 0;
        return r;
    }

    // Direct3D 11 left-handed orthographic (NDC Z in [0, 1])
    static Mat4 ortho_lh(float width, float height, float near_z, float far_z) {
        float inv_range = 1.0f / (far_z - near_z);
        Mat4 r{};
        r.m[0][0] = 2.0f / width;  r.m[0][1] = 0;              r.m[0][2] = 0;                   r.m[0][3] = 0;
        r.m[1][0] = 0;             r.m[1][1] = 2.0f / height;  r.m[1][2] = 0;                   r.m[1][3] = 0;
        r.m[2][0] = 0;             r.m[2][1] = 0;              r.m[2][2] = inv_range;           r.m[2][3] = 0;
        r.m[3][0] = 0;             r.m[3][1] = 0;              r.m[3][2] = -near_z * inv_range; r.m[3][3] = 1.0f;
        return r;
    }

    static Mat4 ortho_off_center_lh(float l, float r_edge, float b, float t, float near_z, float far_z) {
        float inv_w = 1.0f / (r_edge - l);
        float inv_h = 1.0f / (t - b);
        float inv_d = 1.0f / (far_z - near_z);
        Mat4 r{};
        r.m[0][0] = 2.0f * inv_w;          r.m[0][1] = 0;                   r.m[0][2] = 0;                r.m[0][3] = 0;
        r.m[1][0] = 0;                     r.m[1][1] = 2.0f * inv_h;        r.m[1][2] = 0;                r.m[1][3] = 0;
        r.m[2][0] = 0;                     r.m[2][1] = 0;                     r.m[2][2] = inv_d;            r.m[2][3] = 0;
        r.m[3][0] = -(l + r_edge) * inv_w; r.m[3][1] = -(t + b) * inv_h;    r.m[3][2] = -near_z * inv_d;  r.m[3][3] = 1.0f;
        return r;
    }

    Mat4 transposed() const {
        Mat4 r;
        for (int i = 0; i < 4; ++i)
            for (int j = 0; j < 4; ++j)
                r.m[i][j] = m[j][i];
        return r;
    }

    Mat4 inverse() const {
        const float* a = &m[0][0];
        float inv[16];
        inv[0] = a[5] * a[10] * a[15] - a[5] * a[11] * a[14] - a[9] * a[6] * a[15] +
                 a[9] * a[7] * a[14] + a[13] * a[6] * a[11] - a[13] * a[7] * a[10];
        inv[4] = -a[4] * a[10] * a[15] + a[4] * a[11] * a[14] + a[8] * a[6] * a[15] -
                 a[8] * a[7] * a[14] - a[12] * a[6] * a[11] + a[12] * a[7] * a[10];
        inv[8] = a[4] * a[9] * a[15] - a[4] * a[11] * a[13] - a[8] * a[5] * a[15] +
                 a[8] * a[7] * a[13] + a[12] * a[5] * a[11] - a[12] * a[7] * a[9];
        inv[12] = -a[4] * a[9] * a[14] + a[4] * a[10] * a[13] + a[8] * a[5] * a[14] -
                  a[8] * a[6] * a[13] - a[12] * a[5] * a[10] + a[12] * a[6] * a[9];
        inv[1] = -a[1] * a[10] * a[15] + a[1] * a[11] * a[14] + a[9] * a[2] * a[15] -
                 a[9] * a[3] * a[14] - a[13] * a[2] * a[11] + a[13] * a[3] * a[10];
        inv[5] = a[0] * a[10] * a[15] - a[0] * a[11] * a[14] - a[8] * a[2] * a[15] +
                 a[8] * a[3] * a[14] + a[12] * a[2] * a[11] - a[12] * a[3] * a[10];
        inv[9] = -a[0] * a[9] * a[15] + a[0] * a[11] * a[13] + a[8] * a[1] * a[15] -
                 a[8] * a[3] * a[13] - a[12] * a[1] * a[11] + a[12] * a[3] * a[9];
        inv[13] = a[0] * a[9] * a[14] - a[0] * a[10] * a[13] - a[8] * a[1] * a[14] +
                  a[8] * a[2] * a[13] + a[12] * a[1] * a[10] - a[12] * a[2] * a[9];
        inv[2] = a[1] * a[6] * a[15] - a[1] * a[7] * a[14] - a[5] * a[2] * a[15] +
                 a[5] * a[3] * a[14] + a[13] * a[2] * a[7] - a[13] * a[3] * a[6];
        inv[6] = -a[0] * a[6] * a[15] + a[0] * a[7] * a[14] + a[4] * a[2] * a[15] -
                 a[4] * a[3] * a[14] - a[12] * a[2] * a[7] + a[12] * a[3] * a[6];
        inv[10] = a[0] * a[5] * a[15] - a[0] * a[7] * a[13] - a[4] * a[1] * a[15] +
                  a[4] * a[3] * a[13] + a[12] * a[1] * a[7] - a[12] * a[3] * a[5];
        inv[14] = -a[0] * a[5] * a[14] + a[0] * a[6] * a[13] + a[4] * a[1] * a[14] -
                  a[4] * a[2] * a[13] - a[12] * a[1] * a[6] + a[12] * a[2] * a[5];
        inv[3] = -a[1] * a[6] * a[11] + a[1] * a[7] * a[10] + a[5] * a[2] * a[11] -
                 a[5] * a[3] * a[10] - a[9] * a[2] * a[7] + a[9] * a[3] * a[6];
        inv[7] = a[0] * a[6] * a[11] - a[0] * a[7] * a[10] - a[4] * a[2] * a[11] +
                 a[4] * a[3] * a[10] + a[8] * a[2] * a[7] - a[8] * a[3] * a[6];
        inv[11] = -a[0] * a[5] * a[11] + a[0] * a[7] * a[9] + a[4] * a[1] * a[11] -
                  a[4] * a[3] * a[9] - a[8] * a[1] * a[7] + a[8] * a[3] * a[5];
        inv[15] = a[0] * a[5] * a[10] - a[0] * a[6] * a[9] - a[4] * a[1] * a[10] +
                  a[4] * a[2] * a[9] + a[8] * a[1] * a[6] - a[8] * a[2] * a[5];

        float det = a[0] * inv[0] + a[1] * inv[4] + a[2] * inv[8] + a[3] * inv[12];
        if (std::fabs(det) < 1e-12f) return identity();
        float inv_det = 1.0f / det;
        Mat4 r{};
        for (int i = 0; i < 16; ++i) {
            (&r.m[0][0])[i] = inv[i] * inv_det;
        }
        return r;
    }

    Vec3 transform_point(const Vec3& p) const {
        return {
            p.x * m[0][0] + p.y * m[1][0] + p.z * m[2][0] + m[3][0],
            p.x * m[0][1] + p.y * m[1][1] + p.z * m[2][1] + m[3][1],
            p.x * m[0][2] + p.y * m[1][2] + p.z * m[2][2] + m[3][2]
        };
    }

    Vec3 transform_dir(const Vec3& d) const {
        return {
            d.x * m[0][0] + d.y * m[1][0] + d.z * m[2][0],
            d.x * m[0][1] + d.y * m[1][1] + d.z * m[2][1],
            d.x * m[0][2] + d.y * m[1][2] + d.z * m[2][2]
        };
    }

    Vec4 transform_vec4(const Vec4& v) const {
        return {
            v.x * m[0][0] + v.y * m[1][0] + v.z * m[2][0] + v.w * m[3][0],
            v.x * m[0][1] + v.y * m[1][1] + v.z * m[2][1] + v.w * m[3][1],
            v.x * m[0][2] + v.y * m[1][2] + v.z * m[2][2] + v.w * m[3][2],
            v.x * m[0][3] + v.y * m[1][3] + v.z * m[2][3] + v.w * m[3][3]
        };
    }

    Vec3 translation_part() const { return {m[3][0], m[3][1], m[3][2]}; }
    Vec3 right_axis() const { return {m[0][0], m[0][1], m[0][2]}; }
    Vec3 up_axis() const { return {m[1][0], m[1][1], m[1][2]}; }
    Vec3 forward_axis() const { return {m[2][0], m[2][1], m[2][2]}; }
};

struct Quat {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float w = 1.0f;

    static Quat identity() { return {0.0f, 0.0f, 0.0f, 1.0f}; }

    static Quat from_axis_angle(const Vec3& axis, float rad) {
        Vec3 n = normalize(axis);
        float half = rad * 0.5f;
        float s = std::sin(half);
        return {n.x * s, n.y * s, n.z * s, std::cos(half)};
    }

    static Quat from_yaw_pitch_roll(float yaw, float pitch, float roll) {
        float cy = std::cos(yaw * 0.5f), sy = std::sin(yaw * 0.5f);
        float cp = std::cos(pitch * 0.5f), sp = std::sin(pitch * 0.5f);
        float cr = std::cos(roll * 0.5f), sr = std::sin(roll * 0.5f);
        return {
            cy * sp * cr + sy * cp * sr,
            sy * cp * cr - cy * sp * sr,
            cy * cp * sr - sy * sp * cr,
            cy * cp * cr + sy * sp * sr
        };
    }

    Quat normalized() const {
        float len = std::sqrt(x * x + y * y + z * z + w * w);
        if (len <= 1e-8f) return identity();
        float inv = 1.0f / len;
        return {x * inv, y * inv, z * inv, w * inv};
    }

    Quat operator*(const Quat& b) const {
        return {
            w * b.x + x * b.w + y * b.z - z * b.y,
            w * b.y - x * b.z + y * b.w + z * b.x,
            w * b.z + x * b.y - y * b.x + z * b.w,
            w * b.w - x * b.x - y * b.y - z * b.z
        };
    }

    Mat4 to_mat4() const {
        Quat q = normalized();
        float xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z;
        float xy = q.x * q.y, xz = q.x * q.z, yz = q.y * q.z;
        float wx = q.w * q.x, wy = q.w * q.y, wz = q.w * q.z;

        Mat4 r;
        r.m[0][0] = 1.0f - 2.0f * (yy + zz);
        r.m[0][1] = 2.0f * (xy + wz);
        r.m[0][2] = 2.0f * (xz - wy);
        r.m[1][0] = 2.0f * (xy - wz);
        r.m[1][1] = 1.0f - 2.0f * (xx + zz);
        r.m[1][2] = 2.0f * (yz + wx);
        r.m[2][0] = 2.0f * (xz + wy);
        r.m[2][1] = 2.0f * (yz - wx);
        r.m[2][2] = 1.0f - 2.0f * (xx + yy);
        return r;
    }
};

struct AABB {
    Vec3 min_pt = {1e30f, 1e30f, 1e30f};
    Vec3 max_pt = {-1e30f, -1e30f, -1e30f};

    bool valid() const {
        return min_pt.x <= max_pt.x && min_pt.y <= max_pt.y && min_pt.z <= max_pt.z;
    }

    void expand(const Vec3& p) {
        min_pt = vec_min(min_pt, p);
        max_pt = vec_max(max_pt, p);
    }

    void expand(const AABB& o) {
        if (!o.valid()) return;
        min_pt = vec_min(min_pt, o.min_pt);
        max_pt = vec_max(max_pt, o.max_pt);
    }

    Vec3 center() const { return (min_pt + max_pt) * 0.5f; }
    Vec3 extents() const { return (max_pt - min_pt) * 0.5f; }
    float radius() const { return valid() ? length(extents()) : 0.0f; }

    bool intersects(const AABB& o) const {
        return (min_pt.x <= o.max_pt.x && max_pt.x >= o.min_pt.x) &&
               (min_pt.y <= o.max_pt.y && max_pt.y >= o.min_pt.y) &&
               (min_pt.z <= o.max_pt.z && max_pt.z >= o.min_pt.z);
    }
};

struct Frustum {
    // Planes stored as (nx, ny, nz, d) where dot(n, p) + d >= 0 is inside
    std::array<Vec4, 6> planes{};

    static Frustum from_view_proj(const Mat4& vp) {
        Frustum f;
        // Gribb-Hartmann plane extraction for row-vector D3D (z in [0, w])
        // Left:   col3 + col0
        f.planes[0] = {vp.m[0][3] + vp.m[0][0], vp.m[1][3] + vp.m[1][0], vp.m[2][3] + vp.m[2][0], vp.m[3][3] + vp.m[3][0]};
        // Right:  col3 - col0
        f.planes[1] = {vp.m[0][3] - vp.m[0][0], vp.m[1][3] - vp.m[1][0], vp.m[2][3] - vp.m[2][0], vp.m[3][3] - vp.m[3][0]};
        // Bottom: col3 + col1
        f.planes[2] = {vp.m[0][3] + vp.m[0][1], vp.m[1][3] + vp.m[1][1], vp.m[2][3] + vp.m[2][1], vp.m[3][3] + vp.m[3][1]};
        // Top:    col3 - col1
        f.planes[3] = {vp.m[0][3] - vp.m[0][1], vp.m[1][3] - vp.m[1][1], vp.m[2][3] - vp.m[2][1], vp.m[3][3] - vp.m[3][1]};
        // Near:   col2 (D3D z >= 0)
        f.planes[4] = {vp.m[0][2], vp.m[1][2], vp.m[2][2], vp.m[3][2]};
        // Far:    col3 - col2
        f.planes[5] = {vp.m[0][3] - vp.m[0][2], vp.m[1][3] - vp.m[1][2], vp.m[2][3] - vp.m[2][2], vp.m[3][3] - vp.m[3][2]};

        for (auto& p : f.planes) {
            float len = std::sqrt(p.x * p.x + p.y * p.y + p.z * p.z);
            if (len > 1e-8f) {
                float inv = 1.0f / len;
                p.x *= inv; p.y *= inv; p.z *= inv; p.w *= inv;
            }
        }
        return f;
    }

    bool contains_sphere(const Vec3& center, float radius) const {
        for (const auto& p : planes) {
            float dist = p.x * center.x + p.y * center.y + p.z * center.z + p.w;
            if (dist < -radius) return false;
        }
        return true;
    }

    bool contains_aabb(const AABB& box) const {
        if (!box.valid()) return false;
        for (const auto& p : planes) {
            Vec3 positive = {
                p.x >= 0.0f ? box.max_pt.x : box.min_pt.x,
                p.y >= 0.0f ? box.max_pt.y : box.min_pt.y,
                p.z >= 0.0f ? box.max_pt.z : box.min_pt.z
            };
            if (p.x * positive.x + p.y * positive.y + p.z * positive.z + p.w < 0.0f) {
                return false;
            }
        }
        return true;
    }
};

} // namespace turncoat

#pragma once

// Small helpers shared by the three files of TcHud.

#include "../core/tc_ui_draw.h"
#include "../core/math.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <string>
#include <string_view>

namespace turncoat::render::tchud {

inline float Sat(float v) { return std::clamp(v, 0.0f, 1.0f); }
inline float Smooth(float v) { v = Sat(v); return v * v * (3.0f - 2.0f * v); }
inline float EaseOut(float v) { v = 1.0f - Sat(v); return 1.0f - v * v * v; }
inline Vec4 Rgb(int r, int g, int b, float a = 1.0f) {
    return {static_cast<float>(r) / 255.0f, static_cast<float>(g) / 255.0f, static_cast<float>(b) / 255.0f, a};
}
inline Vec4 Fade(Vec4 c, float a) { c.w *= a; return c; }

// Colors of the HUD's color blind table, "normal" row.
inline constexpr Vec4 kFriendBlue = {0.118f, 0.569f, 1.0f, 1.0f};
inline constexpr Vec4 kEnemyOrange = {1.0f, 0.376f, 0.0f, 1.0f};
inline constexpr Vec4 kSquadGreen = {0.455f, 0.863f, 0.314f, 1.0f};
inline constexpr Vec4 kGlowBlue = {0.451f, 0.765f, 1.0f, 1.0f};
inline constexpr Vec4 kHeader = {0.973f, 0.525f, 0.075f, 0.92f};
inline constexpr Vec4 kPanel = {0.075f, 0.155f, 0.205f, 0.82f};

inline std::string Upper(std::string_view s) {
    std::string o(s);
    for (char& c : o) {
        if (static_cast<unsigned char>(c) < 128u) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    }
    return o;
}

// Appears over `in` seconds and goes over the last `out` seconds of `life`.
inline float LifeAlpha(float age, float life, float in = 0.15f, float out = 0.4f) {
    if (age < 0.0f || age >= life) return 0.0f;
    return std::min(Sat(age / std::max(0.01f, in)), Sat((life - age) / std::max(0.01f, out)));
}

inline const char* ClassIcon(uint8_t cls) {
    static constexpr const char* kIcons[4] = {
        "iconsingame/mc_iconsingamesmall/kitassault", "iconsingame/mc_iconsingamesmall/kitengineer",
        "iconsingame/mc_iconsingamesmall/kitsupport", "iconsingame/mc_iconsingamesmall/kitrecon"};
    return kIcons[cls < 4u ? cls : 0u];
}

} // namespace turncoat::render::tchud

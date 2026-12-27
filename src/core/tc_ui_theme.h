#pragma once

#include "math.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>

namespace turncoat {

// ============================================================================
// Wave B R1: Unified Resolution-Aware UI Scaling & Proportional Font Metrics
// (Pure C++20: zero <windows.h>, <d3d*>, <dxgi*>, or render/ includes!)
// ============================================================================

inline constexpr uint32_t kHudFontCellW = 64u;
inline constexpr uint32_t kHudFontCellH = 64u;
inline constexpr uint32_t kHudFontCols = 16u;
inline constexpr uint32_t kHudFontRows = 6u;
inline constexpr float kHudFontAdvanceRatio = 0.625f;

inline constexpr uint32_t kHudFontGlyphCount = 96u; // indices 0..94 => ASCII 32..126, 95 => solid white 127
inline constexpr float    kHudFontEmUnits    = 8.0f; // 1.0em at scale=1.0 equals 8.0 logical px

struct HudFontGlyphMetric {
    float advance_em; // horizontal cursor step in 1.0em units (e.g. 'I' ~ 0.34f, 'W' ~ 0.94f, ' ' ~ 0.30f)
    float uv_u0;      // tight ink U0 in 1024x384 atlas
    float uv_v0;      // tight ink V0
    float uv_u1;      // tight ink U1
    float uv_v1;      // tight ink V1
    float quad_off_x; // left offset in 1.0em units relative to cursor x
    float quad_off_y; // top offset in 1.0em units relative to line top y
    float quad_w;     // drawn quad width in 1.0em units (matches tight ink UV aspect)
    float quad_h;     // drawn quad height in 1.0em units (aligned to common cap-height / baseline!)
};

namespace detail {
inline constexpr std::array<float, kHudFontGlyphCount> kDefaultGlyphAdvancesEm = {
    // 32..47: ' ' .. '/'
    0.30f, 0.32f, 0.44f, 0.66f, 0.60f, 0.84f, 0.72f, 0.28f,
    0.38f, 0.38f, 0.50f, 0.62f, 0.30f, 0.38f, 0.30f, 0.48f,
    // 48..63: '0' .. '?'
    0.58f, 0.46f, 0.58f, 0.58f, 0.60f, 0.58f, 0.58f, 0.56f,
    0.58f, 0.58f, 0.30f, 0.30f, 0.60f, 0.60f, 0.60f, 0.54f,
    // 64..79: '@' .. 'O'
    0.86f, 0.635f, 0.615f, 0.620f, 0.630f, 0.700f, 0.56f, 0.70f,
    0.70f, 0.350f, 0.54f, 0.760f, 0.56f, 0.86f, 0.72f, 0.72f,
    // 80..95: 'P' .. '_'
    0.64f, 0.74f, 0.66f, 0.64f, 0.660f, 0.68f, 0.66f, 0.94f,
    0.66f, 0.64f, 0.62f, 0.38f, 0.48f, 0.38f, 0.56f, 0.54f,
    // 96..111: '`' .. 'o'
    0.32f, 0.56f, 0.58f, 0.52f, 0.58f, 0.56f, 0.38f, 0.58f,
    0.58f, 0.28f, 0.30f, 0.54f, 0.28f, 0.82f, 0.58f, 0.58f,
    // 112..127: 'p' .. '~' + solid white 127
    0.58f, 0.58f, 0.40f, 0.50f, 0.38f, 0.58f, 0.54f, 0.78f,
    0.54f, 0.54f, 0.50f, 0.40f, 0.30f, 0.40f, 0.60f, 0.625f
};

inline constexpr std::array<HudFontGlyphMetric, kHudFontGlyphCount> MakeDefaultHudFontMetrics() {
    std::array<HudFontGlyphMetric, kHudFontGlyphCount> out{};
    const float atlas_w = static_cast<float>(kHudFontCols * kHudFontCellW);
    const float atlas_h = static_cast<float>(kHudFontRows * kHudFontCellH);
    for (uint32_t g = 0u; g < kHudFontGlyphCount; ++g) {
        const float adv = kDefaultGlyphAdvancesEm[g];
        const uint32_t col = g % kHudFontCols;
        const uint32_t row = g / kHudFontCols;
        const float cx = static_cast<float>(col * kHudFontCellW);
        const float cy = static_cast<float>(row * kHudFontCellH);
        const float pad = (g == 95u) ? 4.0f : 6.0f;
        const float gw = (g == 95u) ? 1.0f : std::max(0.18f, adv - 0.06f);
        const float gh = (g == 95u) ? 1.0f : 0.96f;
        const float qx = (g == 95u) ? 0.0f : 0.03f;
        out[g] = HudFontGlyphMetric{
            adv,
            (cx + pad) / atlas_w,
            (cy + pad) / atlas_h,
            (cx + static_cast<float>(kHudFontCellW) - pad) / atlas_w,
            (cy + static_cast<float>(kHudFontCellH) - pad) / atlas_h,
            qx,
            0.0f,
            gw,
            gh
        };
    }
    return out;
}

inline std::array<HudFontGlyphMetric, kHudFontGlyphCount>& MutableHudFontMetrics() {
    static std::array<HudFontGlyphMetric, kHudFontGlyphCount> metrics = MakeDefaultHudFontMetrics();
    return metrics;
}
} // namespace detail

inline const std::array<HudFontGlyphMetric, kHudFontGlyphCount>& GetHudFontGlyphMetrics() {
    return detail::MutableHudFontMetrics();
}

inline void SetHudFontGlyphMetric(uint32_t idx, const HudFontGlyphMetric& m) {
    if (idx < kHudFontGlyphCount) {
        detail::MutableHudFontMetrics()[idx] = m;
    }
}

inline float ClampUserUiScale(float v) {
    return std::isfinite(v) ? clamp_val(v, 0.75f, 2.00f) : 1.0f;
}

inline float ComputeEffectiveUiScale(uint32_t screen_w, uint32_t screen_h, float user_ui_scale = 1.0f) {
    const float w = static_cast<float>(std::max<uint32_t>(320u, screen_w));
    const float h = static_cast<float>(std::max<uint32_t>(240u, screen_h));
    // Primary height ratio with aspect guard for ultra-narrow windows:
    // At 1920x1080 -> 1.00x; 2560x1440 -> 1.3333x; 3840x2160 -> 2.00x; 1280x720 -> 0.68f
    const float res_scale = std::min(h / 1080.0f, w / 1920.0f);
    return clamp_val(res_scale * ClampUserUiScale(user_ui_scale), 0.68f, 3.00f);
}

// Pixels to a unit of TC's stage for the display in the game. The menus fill the window; on the PC the display is drawn at two thirds
// of that, one pixel to a unit at 1080 lines, and never smaller than the pictures are.
inline float TcHudScale(float w, float h, float user = 1.0f) {
    const float fit = std::max(0.1f, std::min(h / 720.0f, w / 1280.0f));
    return std::min(fit, std::max(1.0f, fit * 2.0f / 3.0f)) * clamp_val(std::isfinite(user) ? user : 1.0f, 0.75f, 1.5f);
}

inline float MeasureUiTextWidth(std::string_view text, float scale) {
    if (text.empty() || !(scale > 0.0f)) return 0.0f;
    const auto& metrics = GetHudFontGlyphMetrics();
    float sum = 0.0f;
    for (unsigned char uc : text) {
        const uint32_t g = (uc >= 32u && uc <= 126u) ? static_cast<uint32_t>(uc - 32u) : 0u;
        sum += metrics[g].advance_em * kHudFontEmUnits * scale;
    }
    return std::max(0.0f, sum);
}

inline float MeasureUiGlyphHeight(float scale) {
    return (scale > 0.0f) ? (kHudFontEmUnits * scale) : 0.0f;
}

// ============================================================================
// Wave B R2: Authentic Turncoat UI Color Palette Tokens
// ============================================================================

inline constexpr Vec4 kTcBgDark         = { 0.024f, 0.047f, 0.075f, 0.88f };
inline constexpr Vec4 kTcPanelBg        = { 0.039f, 0.078f, 0.125f, 0.78f }; // rgba(10, 20, 32, 0.78)
inline constexpr Vec4 kTcPanelBgDeep    = { 0.024f, 0.051f, 0.086f, 0.88f };
inline constexpr Vec4 kTcHeaderBg       = { 0.055f, 0.118f, 0.188f, 0.92f };
inline constexpr Vec4 kTcBorderCyan     = { 0.322f, 0.769f, 1.000f, 0.82f }; // #52C4FF
inline constexpr Vec4 kTcBorderDim      = { 0.180f, 0.420f, 0.580f, 0.55f };
inline constexpr Vec4 kTcIceCyan        = { 0.322f, 0.769f, 1.000f, 1.00f }; // #52C4FF
inline constexpr Vec4 kTcIceCyanBright  = { 0.549f, 0.886f, 1.000f, 1.00f }; // #8CE2FF
inline constexpr Vec4 kTcAmber          = { 1.000f, 0.549f, 0.102f, 1.00f }; // #FF8C1A
inline constexpr Vec4 kTcAmberBright    = { 1.000f, 0.667f, 0.200f, 1.00f }; // #FFAA33
inline constexpr Vec4 kTcFriendlyBlue   = { 0.243f, 0.651f, 1.000f, 1.00f }; // #3EA6FF
inline constexpr Vec4 kTcSquadGreen     = { 0.357f, 0.890f, 0.427f, 1.00f }; // #5BE36D
inline constexpr Vec4 kTcEnemyRedOrange = { 1.000f, 0.302f, 0.141f, 1.00f }; // #FF4D24
inline constexpr Vec4 kTcTextPrimary    = { 0.935f, 0.970f, 1.000f, 1.00f };
inline constexpr Vec4 kTcTextMuted      = { 0.620f, 0.785f, 0.900f, 0.92f };
inline constexpr Vec4 kTcScanlineCol    = { 0.322f, 0.769f, 1.000f, 0.045f };

inline Vec4 TcWithAlpha(const Vec4& c, float alpha) {
    return { c.x, c.y, c.z, alpha };
}

namespace TcTheme {
using turncoat::kTcBgDark;
using turncoat::kTcPanelBg;
using turncoat::kTcPanelBgDeep;
using turncoat::kTcHeaderBg;
using turncoat::kTcBorderCyan;
using turncoat::kTcBorderDim;
using turncoat::kTcIceCyan;
using turncoat::kTcIceCyanBright;
using turncoat::kTcAmber;
using turncoat::kTcAmberBright;
using turncoat::kTcFriendlyBlue;
using turncoat::kTcSquadGreen;
using turncoat::kTcEnemyRedOrange;
using turncoat::kTcTextPrimary;
using turncoat::kTcTextMuted;
using turncoat::kTcScanlineCol;
} // namespace TcTheme

} // namespace turncoat

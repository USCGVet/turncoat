#pragma once

#include "../core/tc_ui_theme.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace turncoat::render {

// ============================================================================
// An original 8x8 bitmap font drawn for this project (ASCII 32..127, 96 glyphs), released with it under the project
// license and not derived from any existing font file. It stands in where Windows cannot draw a font for us.
//
// The pixel art below IS the font's source: '#' is a lit pixel, '.' is empty, 8 columns by 8 rows per glyph. It is
// converted to bitmasks at compile time, and a malformed row is a compile error.
//
// Design rules, so new glyphs match:
//   - capitals and digits are 6 pixels wide (columns 0-5) and 7 tall (rows 0-6), with 2-pixel vertical stems;
//     M, W and a few symbols use 7 columns
//   - lowercase sits on rows 2-6; descenders use row 7
//   - corners are cut square, not rounded
//   - column 7 (the rightmost) stays empty in every printable glyph: it is the letter spacing
//   - glyph 127 is a solid block: the UI samples it to draw filled rectangles
// ============================================================================
namespace font_detail {

struct GlyphArt {
    const char* row[8];
};

inline constexpr GlyphArt kGlyphArt[96] = {
    // 32 ' '
    {{ "........", "........", "........", "........", "........", "........", "........", "........" }},
    // 33 '!'
    {{ "..##....", "..##....", "..##....", "..##....", "..##....", "........", "..##....", "........" }},
    // 34 '"'
    {{ ".##.##..", ".##.##..", ".##.##..", "........", "........", "........", "........", "........" }},
    // 35 '#'
    {{ ".##.##..", "#######.", ".##.##..", ".##.##..", "#######.", ".##.##..", "........", "........" }},
    // 36 '$'
    {{ "..##....", ".#####..", "##......", ".####...", "....##..", "#####...", "..##....", "........" }},
    // 37 '%'
    {{ "##...#..", "##..##..", "...##...", "..##....", ".##.....", "##..##..", "#...##..", "........" }},
    // 38 '&'
    {{ ".###....", "##.##...", ".###....", ".###.#..", "##.###..", "##..##..", ".###.#..", "........" }},
    // 39 '''
    {{ "..##....", "..##....", ".##.....", "........", "........", "........", "........", "........" }},
    // 40 '('
    {{ "...##...", "..##....", ".##.....", ".##.....", ".##.....", "..##....", "...##...", "........" }},
    // 41 ')'
    {{ ".##.....", "..##....", "...##...", "...##...", "...##...", "..##....", ".##.....", "........" }},
    // 42 '*'
    {{ "........", "##..##..", ".####...", "######..", ".####...", "##..##..", "........", "........" }},
    // 43 '+'
    {{ "........", "..##....", "..##....", "######..", "..##....", "..##....", "........", "........" }},
    // 44 ','
    {{ "........", "........", "........", "........", "........", "..##....", "..##....", ".##....." }},
    // 45 '-'
    {{ "........", "........", "........", "######..", "........", "........", "........", "........" }},
    // 46 '.'
    {{ "........", "........", "........", "........", "........", "..##....", "..##....", "........" }},
    // 47 '/'
    {{ "....##..", "....##..", "...##...", "..##....", ".##.....", "##......", "##......", "........" }},
    // 48 '0'
    {{ ".####...", "##..##..", "##.###..", "######..", "###.##..", "##..##..", ".####...", "........" }},
    // 49 '1'
    {{ "..##....", ".###....", "..##....", "..##....", "..##....", "..##....", "######..", "........" }},
    // 50 '2'
    {{ ".####...", "##..##..", "....##..", "...##...", "..##....", ".##.....", "######..", "........" }},
    // 51 '3'
    {{ "#####...", "....##..", "....##..", ".####...", "....##..", "....##..", "#####...", "........" }},
    // 52 '4'
    {{ "...###..", "..####..", ".##.##..", "##..##..", "######..", "....##..", "....##..", "........" }},
    // 53 '5'
    {{ "######..", "##......", "##......", "#####...", "....##..", "....##..", "#####...", "........" }},
    // 54 '6'
    {{ ".####...", "##......", "##......", "#####...", "##..##..", "##..##..", ".####...", "........" }},
    // 55 '7'
    {{ "######..", "....##..", "....##..", "...##...", "..##....", "..##....", "..##....", "........" }},
    // 56 '8'
    {{ ".####...", "##..##..", "##..##..", ".####...", "##..##..", "##..##..", ".####...", "........" }},
    // 57 '9'
    {{ ".####...", "##..##..", "##..##..", ".#####..", "....##..", "....##..", ".####...", "........" }},
    // 58 ':'
    {{ "........", "..##....", "..##....", "........", "..##....", "..##....", "........", "........" }},
    // 59 ';'
    {{ "........", "..##....", "..##....", "........", "..##....", "..##....", ".##.....", "........" }},
    // 60 '<'
    {{ "....##..", "...##...", "..##....", ".##.....", "..##....", "...##...", "....##..", "........" }},
    // 61 '='
    {{ "........", "........", "######..", "........", "######..", "........", "........", "........" }},
    // 62 '>'
    {{ ".##.....", "..##....", "...##...", "....##..", "...##...", "..##....", ".##.....", "........" }},
    // 63 '?'
    {{ ".####...", "##..##..", "....##..", "...##...", "..##....", "........", "..##....", "........" }},
    // 64 '@'
    {{ ".####...", "##..##..", "##.###..", "##.###..", "##.##...", "##......", ".#####..", "........" }},
    // 65 'A'
    {{ ".####...", "##..##..", "##..##..", "######..", "##..##..", "##..##..", "##..##..", "........" }},
    // 66 'B'
    {{ "#####...", "##..##..", "##..##..", "#####...", "##..##..", "##..##..", "#####...", "........" }},
    // 67 'C'
    {{ ".#####..", "##......", "##......", "##......", "##......", "##......", ".#####..", "........" }},
    // 68 'D'
    {{ "#####...", "##..##..", "##..##..", "##..##..", "##..##..", "##..##..", "#####...", "........" }},
    // 69 'E'
    {{ "######..", "##......", "##......", "#####...", "##......", "##......", "######..", "........" }},
    // 70 'F'
    {{ "######..", "##......", "##......", "#####...", "##......", "##......", "##......", "........" }},
    // 71 'G'
    {{ ".#####..", "##......", "##......", "##.###..", "##..##..", "##..##..", ".#####..", "........" }},
    // 72 'H'
    {{ "##..##..", "##..##..", "##..##..", "######..", "##..##..", "##..##..", "##..##..", "........" }},
    // 73 'I'
    {{ "######..", "..##....", "..##....", "..##....", "..##....", "..##....", "######..", "........" }},
    // 74 'J'
    {{ "....##..", "....##..", "....##..", "....##..", "##..##..", "##..##..", ".####...", "........" }},
    // 75 'K'
    {{ "##..##..", "##.##...", "####....", "###.....", "####....", "##.##...", "##..##..", "........" }},
    // 76 'L'
    {{ "##......", "##......", "##......", "##......", "##......", "##......", "######..", "........" }},
    // 77 'M'
    {{ "##...##.", "###.###.", "#######.", "##.#.##.", "##...##.", "##...##.", "##...##.", "........" }},
    // 78 'N'
    {{ "##..##..", "###.##..", "######..", "######..", "##.###..", "##..##..", "##..##..", "........" }},
    // 79 'O'
    {{ ".####...", "##..##..", "##..##..", "##..##..", "##..##..", "##..##..", ".####...", "........" }},
    // 80 'P'
    {{ "#####...", "##..##..", "##..##..", "#####...", "##......", "##......", "##......", "........" }},
    // 81 'Q'
    {{ ".####...", "##..##..", "##..##..", "##..##..", "##.###..", ".####...", "....###.", "........" }},
    // 82 'R'
    {{ "#####...", "##..##..", "##..##..", "#####...", "####....", "##.##...", "##..##..", "........" }},
    // 83 'S'
    {{ ".#####..", "##......", "##......", ".####...", "....##..", "....##..", "#####...", "........" }},
    // 84 'T'
    {{ "######..", "..##....", "..##....", "..##....", "..##....", "..##....", "..##....", "........" }},
    // 85 'U'
    {{ "##..##..", "##..##..", "##..##..", "##..##..", "##..##..", "##..##..", ".####...", "........" }},
    // 86 'V'
    {{ "##..##..", "##..##..", "##..##..", "##..##..", "##..##..", ".####...", "..##....", "........" }},
    // 87 'W'
    {{ "##...##.", "##...##.", "##...##.", "##.#.##.", "#######.", "###.###.", "##...##.", "........" }},
    // 88 'X'
    {{ "##..##..", "##..##..", ".####...", "..##....", ".####...", "##..##..", "##..##..", "........" }},
    // 89 'Y'
    {{ "##..##..", "##..##..", "##..##..", ".####...", "..##....", "..##....", "..##....", "........" }},
    // 90 'Z'
    {{ "######..", "....##..", "...##...", "..##....", ".##.....", "##......", "######..", "........" }},
    // 91 '['
    {{ ".####...", ".##.....", ".##.....", ".##.....", ".##.....", ".##.....", ".####...", "........" }},
    // 92 '\'
    {{ "##......", "##......", ".##.....", "..##....", "...##...", "....##..", "....##..", "........" }},
    // 93 ']'
    {{ ".####...", "...##...", "...##...", "...##...", "...##...", "...##...", ".####...", "........" }},
    // 94 '^'
    {{ "..##....", ".####...", "##..##..", "........", "........", "........", "........", "........" }},
    // 95 '_'
    {{ "........", "........", "........", "........", "........", "........", "........", "######.." }},
    // 96 '`'
    {{ ".##.....", "..##....", "...##...", "........", "........", "........", "........", "........" }},
    // 97 'a'
    {{ "........", "........", ".####...", "....##..", ".#####..", "##..##..", ".#####..", "........" }},
    // 98 'b'
    {{ "##......", "##......", "#####...", "##..##..", "##..##..", "##..##..", "#####...", "........" }},
    // 99 'c'
    {{ "........", "........", ".#####..", "##......", "##......", "##......", ".#####..", "........" }},
    // 100 'd'
    {{ "....##..", "....##..", ".#####..", "##..##..", "##..##..", "##..##..", ".#####..", "........" }},
    // 101 'e'
    {{ "........", "........", ".####...", "##..##..", "######..", "##......", ".#####..", "........" }},
    // 102 'f'
    {{ "..###...", ".##.....", ".##.....", "#####...", ".##.....", ".##.....", ".##.....", "........" }},
    // 103 'g'
    {{ "........", "........", ".#####..", "##..##..", "##..##..", ".#####..", "....##..", ".####..." }},
    // 104 'h'
    {{ "##......", "##......", "#####...", "##..##..", "##..##..", "##..##..", "##..##..", "........" }},
    // 105 'i'
    {{ "..##....", "........", ".###....", "..##....", "..##....", "..##....", ".####...", "........" }},
    // 106 'j'
    {{ "....##..", "........", "...###..", "....##..", "....##..", "....##..", "##..##..", ".####..." }},
    // 107 'k'
    {{ "##......", "##......", "##..##..", "##.##...", "####....", "##.##...", "##..##..", "........" }},
    // 108 'l'
    {{ ".###....", "..##....", "..##....", "..##....", "..##....", "..##....", ".####...", "........" }},
    // 109 'm'
    {{ "........", "........", "###.##..", "#######.", "##.#.##.", "##.#.##.", "##...##.", "........" }},
    // 110 'n'
    {{ "........", "........", "#####...", "##..##..", "##..##..", "##..##..", "##..##..", "........" }},
    // 111 'o'
    {{ "........", "........", ".####...", "##..##..", "##..##..", "##..##..", ".####...", "........" }},
    // 112 'p'
    {{ "........", "........", "#####...", "##..##..", "##..##..", "#####...", "##......", "##......" }},
    // 113 'q'
    {{ "........", "........", ".#####..", "##..##..", "##..##..", ".#####..", "....##..", "....##.." }},
    // 114 'r'
    {{ "........", "........", "##.###..", "###.....", "##......", "##......", "##......", "........" }},
    // 115 's'
    {{ "........", "........", ".#####..", "##......", ".####...", "....##..", "#####...", "........" }},
    // 116 't'
    {{ ".##.....", ".##.....", "#####...", ".##.....", ".##.....", ".##.....", "..###...", "........" }},
    // 117 'u'
    {{ "........", "........", "##..##..", "##..##..", "##..##..", "##..##..", ".#####..", "........" }},
    // 118 'v'
    {{ "........", "........", "##..##..", "##..##..", "##..##..", ".####...", "..##....", "........" }},
    // 119 'w'
    {{ "........", "........", "##...##.", "##.#.##.", "##.#.##.", "#######.", ".##.##..", "........" }},
    // 120 'x'
    {{ "........", "........", "##..##..", ".####...", "..##....", ".####...", "##..##..", "........" }},
    // 121 'y'
    {{ "........", "........", "##..##..", "##..##..", "##..##..", ".#####..", "....##..", ".####..." }},
    // 122 'z'
    {{ "........", "........", "######..", "...##...", "..##....", ".##.....", "######..", "........" }},
    // 123 '{'
    {{ "...###..", "..##....", "..##....", ".##.....", "..##....", "..##....", "...###..", "........" }},
    // 124 '|'
    {{ "..##....", "..##....", "..##....", "..##....", "..##....", "..##....", "..##....", "........" }},
    // 125 '}'
    {{ ".###....", "...##...", "...##...", "....##..", "...##...", "...##...", ".###....", "........" }},
    // 126 '~'
    {{ "........", "........", ".###.##.", "##.###..", "........", "........", "........", "........" }},
    // 127 solid block (used by the UI for filled rectangles: must stay fully lit)
    {{ "########", "########", "########", "########", "########", "########", "########", "########" }},
};

// Converts one row of pixel art to a bitmask (leftmost pixel = bit 7).
// Anything other than exactly eight '#' / '.' characters fails the build.
constexpr uint8_t RowBits(const char* s) {
    uint8_t bits = 0;
    for (int x = 0; x < 8; ++x) {
        if (s[x] == '#') {
            bits = static_cast<uint8_t>(bits | (0x80u >> x));
        } else if (s[x] != '.') {
            throw "hud_font.h: glyph rows may contain only '#' and '.'";
        }
    }
    if (s[8] != '\0') throw "hud_font.h: every glyph row must be exactly 8 characters";
    return bits;
}

constexpr std::array<std::array<uint8_t, 8>, 96> BuildGlyphBits() {
    std::array<std::array<uint8_t, 8>, 96> out{};
    for (int g = 0; g < 96; ++g) {
        for (int y = 0; y < 8; ++y) {
            const uint8_t bits = RowBits(kGlyphArt[g].row[y]);
            // Column 7 is reserved as letter spacing in every glyph except the solid block.
            if (g != 95 && (bits & 0x01u) != 0u) throw "hud_font.h: column 7 must be empty in printable glyphs";
            out[static_cast<size_t>(g)][static_cast<size_t>(y)] = bits;
        }
    }
    return out;
}

} // namespace font_detail

// 96 glyphs (ASCII 32..127), 8 rows each, MSB on the left (bit 7 = x=0, bit 0 = x=7).
inline constexpr std::array<std::array<uint8_t, 8>, 96> kFont8x8 = font_detail::BuildGlyphBits();

// The UI relies on glyph 127 being a solid block.
static_assert(kFont8x8[95][0] == 0xFF && kFont8x8[95][7] == 0xFF, "glyph 127 must be a solid block");

namespace detail {

inline void BuildFallbackSupersampledAtlas(uint32_t out_w, uint32_t out_h, std::vector<uint8_t>& rgba) {
    constexpr uint32_t kCols = 16u;
    constexpr uint32_t kCellW = kHudFontCellW;
    constexpr uint32_t kCellH = kHudFontCellH;
    const float atlas_w = static_cast<float>(out_w);
    const float atlas_h = static_cast<float>(out_h);

    auto sample_8x8 = [](uint32_t g, float fx, float fy) -> float {
        const float px = fx - 0.5f;
        const float py = fy - 0.5f;
        const int x0 = static_cast<int>(std::floor(px));
        const int y0 = static_cast<int>(std::floor(py));
        const float tx = px - static_cast<float>(x0);
        const float ty = py - static_cast<float>(y0);
        auto tap = [&](int x, int y) -> float {
            if (x < 0 || x >= 8 || y < 0 || y >= 8) return 0.0f;
            return ((kFont8x8[g][y] & (0x80u >> x)) != 0) ? 1.0f : 0.0f;
        };
        const float a = tap(x0, y0) * (1.0f - tx) + tap(x0 + 1, y0) * tx;
        const float b = tap(x0, y0 + 1) * (1.0f - tx) + tap(x0 + 1, y0 + 1) * tx;
        return a * (1.0f - ty) + b * ty;
    };

    const float cap_top_y = 6.0f;
    const float cap_bot_y = 54.0f;
    const float cap_h_px  = cap_bot_y - cap_top_y;

    for (uint32_t g = 0u; g < 95u; ++g) {
        const uint32_t col = g % kCols;
        const uint32_t row = g / kCols;
        const uint32_t ox = col * kCellW;
        const uint32_t oy = row * kCellH;
        const float adv = ::turncoat::detail::kDefaultGlyphAdvancesEm[g];

        const float span_x = clamp_val(adv * 46.0f, 12.0f, 54.0f);
        const float pad_x = (static_cast<float>(kCellW) - span_x) * 0.5f;
        const float pad_y = 6.0f;
        const float span_y = static_cast<float>(kCellH) - pad_y * 2.0f;

        uint32_t min_x = kCellW, max_x = 0u, min_y = kCellH, max_y = 0u;
        for (uint32_t y = 3u; y < kCellH - 3u; ++y) {
            for (uint32_t x = 3u; x < kCellW - 3u; ++x) {
                const float u = (static_cast<float>(x) + 0.5f - pad_x) / span_x;
                const float v = (static_cast<float>(y) + 0.5f - pad_y) / span_y;
                if (u < -0.08f || u > 1.08f || v < -0.08f || v > 1.08f) continue;
                const float c0 = sample_8x8(g, u * 8.0f, v * 8.0f);
                const float c1 = sample_8x8(g, (u - 0.045f) * 8.0f, v * 8.0f);
                const float c2 = sample_8x8(g, (u + 0.045f) * 8.0f, v * 8.0f);
                const float c3 = sample_8x8(g, u * 8.0f, (v - 0.045f) * 8.0f);
                const float c4 = sample_8x8(g, u * 8.0f, (v + 0.045f) * 8.0f);
                const float cov = std::max(c0, 0.72f * std::max(std::max(c1, c2), std::max(c3, c4)));
                const float sharp = clamp_val((cov - 0.11f) / 0.56f, 0.0f, 1.0f);
                const uint8_t alpha = static_cast<uint8_t>(std::round(sharp * 255.0f));
                if (alpha > 0u) {
                    min_x = std::min(min_x, x);
                    max_x = std::max(max_x, x);
                    min_y = std::min(min_y, y);
                    max_y = std::max(max_y, y);
                }
                const size_t idx = (static_cast<size_t>(oy + y) * out_w + (ox + x)) * 4u;
                rgba[idx + 3u] = alpha;
            }
        }

        if (min_x > max_x || min_y > max_y) {
            SetHudFontGlyphMetric(g, HudFontGlyphMetric{ adv, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f });
        } else {
            const float bw = static_cast<float>(max_x - min_x + 1u);
            const float bh = static_cast<float>(max_y - min_y + 1u);
            const float u0 = (static_cast<float>(ox + min_x) - 0.5f) / atlas_w;
            const float v0 = (static_cast<float>(oy + min_y) - 0.5f) / atlas_h;
            const float u1 = (static_cast<float>(ox + max_x + 1u) + 0.5f) / atlas_w;
            const float v1 = (static_cast<float>(oy + max_y + 1u) + 0.5f) / atlas_h;
            const float qw = clamp_val((bw + 1.0f) / cap_h_px * 0.96f, 0.14f, adv);
            const float qh = clamp_val((bh + 1.0f) / cap_h_px * 0.96f, 0.12f, 1.18f);
            const float qox = std::max(0.01f, (adv - qw) * 0.5f);
            const float qoy = ((static_cast<float>(min_y) - 0.5f) - cap_top_y) / cap_h_px * 0.96f + 0.02f;
            SetHudFontGlyphMetric(g, HudFontGlyphMetric{ adv, u0, v0, u1, v1, qox, qoy, qw, qh });
        }
    }
}

#ifdef _WIN32
inline int CALLBACK EnumFontCheckProc(
    const LOGFONTW*,
    const TEXTMETRICW*,
    DWORD,
    LPARAM lparam)
{
    bool* found = reinterpret_cast<bool*>(lparam);
    if (found) *found = true;
    return 0;
}

inline bool FontFamilyExistsW(HDC hdc, const wchar_t* face_name) {
    LOGFONTW lf{};
    lf.lfCharSet = DEFAULT_CHARSET;
    std::wcsncpy(lf.lfFaceName, face_name, LF_FACESIZE - 1);
    bool found = false;
    EnumFontFamiliesExW(hdc, &lf, EnumFontCheckProc, reinterpret_cast<LPARAM>(&found), 0);
    return found;
}

inline bool BuildGdiCondensedAtlas(uint32_t out_w, uint32_t out_h, std::vector<uint8_t>& rgba) {
    constexpr uint32_t kCols = 16u;
    constexpr uint32_t kCellW = kHudFontCellW;
    constexpr uint32_t kCellH = kHudFontCellH;
    constexpr uint32_t kScratchW = 128u;
    constexpr uint32_t kScratchH = 96u;
    const float atlas_w = static_cast<float>(out_w);
    const float atlas_h = static_cast<float>(out_h);

    HDC mem_dc = CreateCompatibleDC(nullptr);
    if (!mem_dc) return false;

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = static_cast<LONG>(kScratchW);
    bmi.bmiHeader.biHeight = -static_cast<LONG>(kScratchH); // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* dib_bits = nullptr;
    HBITMAP dib = CreateDIBSection(mem_dc, &bmi, DIB_RGB_COLORS, &dib_bits, nullptr, 0);
    if (!dib || !dib_bits) {
        if (dib) DeleteObject(dib);
        DeleteDC(mem_dc);
        return false;
    }

    HGDIOBJ old_bmp = SelectObject(mem_dc, dib);

    struct FontCandidate {
        const wchar_t* name;
        int width;
        int weight;
    };
    const FontCandidate candidates[] = {
        { L"Purista SemiBold",     0, FW_SEMIBOLD },
        { L"Bahnschrift SemiBold", 0, FW_SEMIBOLD },
        { L"Bahnschrift",          0, FW_BOLD },
        { L"Segoe UI",             0, FW_BOLD },
        { L"Arial",                0, FW_BOLD }
    };

    const FontCandidate* chosen = &candidates[sizeof(candidates) / sizeof(candidates[0]) - 1];
    for (const auto& c : candidates) {
        if (FontFamilyExistsW(mem_dc, c.name)) {
            chosen = &c;
            break;
        }
    }

    HFONT font = CreateFontW(
        -52,
        chosen->width,
        0,
        0,
        chosen->weight,
        FALSE,
        FALSE,
        FALSE,
        DEFAULT_CHARSET,
        OUT_TT_PRECIS,
        CLIP_DEFAULT_PRECIS,
        ANTIALIASED_QUALITY,
        DEFAULT_PITCH | FF_SWISS,
        chosen->name);

    if (!font) {
        SelectObject(mem_dc, old_bmp);
        DeleteObject(dib);
        DeleteDC(mem_dc);
        return false;
    }

    HGDIOBJ old_font = SelectObject(mem_dc, font);
    SetBkMode(mem_dc, TRANSPARENT);
    SetTextColor(mem_dc, RGB(255, 255, 255));

    TEXTMETRICW tm{};
    GetTextMetricsW(mem_dc, &tm);
    const int total_font_h = static_cast<int>(tm.tmAscent + tm.tmDescent);
    const int draw_y = std::max(8, (static_cast<int>(kScratchH) - total_font_h) / 2);

    const uint32_t* pixels = static_cast<const uint32_t*>(dib_bits);
    const size_t scratch_bytes = static_cast<size_t>(kScratchW) * kScratchH * 4u;

    auto raster_glyph = [&](wchar_t wch, int& out_draw_x, uint32_t& min_x, uint32_t& max_x, uint32_t& min_y, uint32_t& max_y, float& out_raw_adv_px) {
        std::memset(dib_bits, 0, scratch_bytes);
        SIZE ext{};
        GetTextExtentPoint32W(mem_dc, &wch, 1, &ext);
        ABCFLOAT abcf{};
        if (GetCharABCWidthsFloatW(mem_dc, static_cast<UINT>(wch), static_cast<UINT>(wch), &abcf)) {
            out_raw_adv_px = abcf.abcfA + abcf.abcfB + abcf.abcfC;
        } else {
            out_raw_adv_px = static_cast<float>(ext.cx);
        }
        out_draw_x = std::max(16, (static_cast<int>(kScratchW) - static_cast<int>(std::ceil(std::max(1.0f, out_raw_adv_px)))) / 2);
        TextOutW(mem_dc, out_draw_x, draw_y, &wch, 1);
        GdiFlush();

        min_x = kScratchW; max_x = 0u;
        min_y = kScratchH; max_y = 0u;
        for (uint32_t y = 0u; y < kScratchH; ++y) {
            for (uint32_t x = 0u; x < kScratchW; ++x) {
                const uint32_t px = pixels[static_cast<size_t>(y) * kScratchW + x];
                const uint8_t a = static_cast<uint8_t>((px >> 8) & 0xFFu);
                if (a > 0u) {
                    min_x = std::min(min_x, x);
                    max_x = std::max(max_x, x);
                    min_y = std::min(min_y, y);
                    max_y = std::max(max_y, y);
                }
            }
        }
    };

    // Measure capital reference box from 'H'
    int ref_dx = 0;
    uint32_t h_min_x = 0u, h_max_x = 0u, h_min_y = 0u, h_max_y = 0u;
    float h_raw_adv = 0.0f;
    raster_glyph(L'H', ref_dx, h_min_x, h_max_x, h_min_y, h_max_y, h_raw_adv);
    const float cap_top_y = (h_min_y <= h_max_y) ? static_cast<float>(h_min_y) : static_cast<float>(draw_y + 4);
    const float cap_height_px = (h_min_y <= h_max_y)
        ? std::max(20.0f, static_cast<float>(h_max_y - h_min_y + 1u))
        : std::max(20.0f, static_cast<float>(tm.tmAscent) * 0.72f);

    for (uint32_t g = 0u; g < 95u; ++g) {
        const wchar_t wch = static_cast<wchar_t>(32u + g);
        int draw_x = 0;
        uint32_t min_x = kScratchW, max_x = 0u, min_y = kScratchH, max_y = 0u;
        float raw_adv_px = 0.0f;
        raster_glyph(wch, draw_x, min_x, max_x, min_y, max_y, raw_adv_px);

        float adv_em = clamp_val((raw_adv_px / cap_height_px) * 0.96f + 0.025f, 0.24f, 1.24f);
        if (g == ('I' - 32u)) {
            adv_em = std::min(adv_em, 0.40f);
        } else if (g == ('W' - 32u)) {
            adv_em = std::max(adv_em, 0.90f);
        }

        if (min_x > max_x || min_y > max_y) {
            const float space_adv = clamp_val((raw_adv_px / cap_height_px) * 0.96f, 0.26f, 0.46f);
            SetHudFontGlyphMetric(g, HudFontGlyphMetric{
                (g == 0u) ? space_adv : adv_em,
                0.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 0.0f, 0.0f
            });
            continue;
        }

        const uint32_t col = g % kCols;
        const uint32_t row = g / kCols;
        const uint32_t ox = col * kCellW;
        const uint32_t oy = row * kCellH;

        const uint32_t bw = (max_x - min_x) + 1u;
        const uint32_t bh = (max_y - min_y) + 1u;
        constexpr uint32_t kSafePad = 3u;
        const uint32_t max_dst_w = kCellW - kSafePad * 2u;
        const uint32_t max_dst_h = kCellH - kSafePad * 2u;

        // Uniform aspect-preserving fit inside [3..60] cell interior
        const float fit_scale = std::min(1.0f, std::min(
            static_cast<float>(max_dst_w) / static_cast<float>(bw),
            static_cast<float>(max_dst_h) / static_cast<float>(bh)));
        const uint32_t dst_w = std::max<uint32_t>(1u, static_cast<uint32_t>(std::lround(static_cast<float>(bw) * fit_scale)));
        const uint32_t dst_h = std::max<uint32_t>(1u, static_cast<uint32_t>(std::lround(static_cast<float>(bh) * fit_scale)));

        const uint32_t dst_x0 = clamp_val((kCellW - dst_w) / 2u, kSafePad, kCellW - kSafePad - dst_w);
        const uint32_t dst_y0 = clamp_val((kCellH - dst_h) / 2u, kSafePad, kCellH - kSafePad - dst_h);

        for (uint32_t dy = 0u; dy < dst_h; ++dy) {
            const float sy_f = static_cast<float>(min_y) + (static_cast<float>(dy) + 0.5f) / fit_scale - 0.5f;
            const int sy0 = clamp_val(static_cast<int>(std::floor(sy_f)), static_cast<int>(min_y), static_cast<int>(max_y));
            const int sy1 = clamp_val(sy0 + 1, static_cast<int>(min_y), static_cast<int>(max_y));
            const float ty = clamp_val(sy_f - static_cast<float>(sy0), 0.0f, 1.0f);

            for (uint32_t dx = 0u; dx < dst_w; ++dx) {
                const float sx_f = static_cast<float>(min_x) + (static_cast<float>(dx) + 0.5f) / fit_scale - 0.5f;
                const int sx0 = clamp_val(static_cast<int>(std::floor(sx_f)), static_cast<int>(min_x), static_cast<int>(max_x));
                const int sx1 = clamp_val(sx0 + 1, static_cast<int>(min_x), static_cast<int>(max_x));
                const float tx = clamp_val(sx_f - static_cast<float>(sx0), 0.0f, 1.0f);

                auto tap_a = [&](int x, int y) -> float {
                    const uint32_t p = pixels[static_cast<size_t>(y) * kScratchW + static_cast<size_t>(x)];
                    const float r = static_cast<float>((p >> 16) & 0xFFu);
                    const float gr = static_cast<float>((p >> 8) & 0xFFu);
                    const float b = static_cast<float>(p & 0xFFu);
                    return (r + gr + b) / (3.0f * 255.0f);
                };

                const float a0 = tap_a(sx0, sy0) * (1.0f - tx) + tap_a(sx1, sy0) * tx;
                const float a1 = tap_a(sx0, sy1) * (1.0f - tx) + tap_a(sx1, sy1) * tx;
                const float cov = clamp_val(a0 * (1.0f - ty) + a1 * ty, 0.0f, 1.0f);
                const uint8_t alpha = static_cast<uint8_t>(std::round(cov * 255.0f));

                const size_t idx = (static_cast<size_t>(oy + dst_y0 + dy) * out_w + (ox + dst_x0 + dx)) * 4u;
                rgba[idx + 3u] = alpha;
            }
        }

        const float pad_src = 0.5f / fit_scale;
        const float u0 = (static_cast<float>(ox + dst_x0) - 0.5f) / atlas_w;
        const float v0 = (static_cast<float>(oy + dst_y0) - 0.5f) / atlas_h;
        const float u1 = (static_cast<float>(ox + dst_x0 + dst_w) + 0.5f) / atlas_w;
        const float v1 = (static_cast<float>(oy + dst_y0 + dst_h) + 0.5f) / atlas_h;

        float qox = (static_cast<float>(static_cast<int>(min_x) - draw_x) - pad_src) / cap_height_px * 0.96f;
        const float qoy = ((static_cast<float>(min_y) - pad_src) - cap_top_y) / cap_height_px * 0.96f + 0.02f;
        const float qw  = (static_cast<float>(bw) + 2.0f * pad_src) / cap_height_px * 0.96f;
        const float qh  = (static_cast<float>(bh) + 2.0f * pad_src) / cap_height_px * 0.96f;

        if (qox < -0.02f) qox = -0.02f;
        if (qox + qw > adv_em - 0.01f && g != ('W' - 32u)) {
            adv_em = clamp_val(qox + qw + 0.02f, adv_em, 1.24f);
        }

        SetHudFontGlyphMetric(g, HudFontGlyphMetric{
            adv_em, u0, v0, u1, v1, qox, qoy, qw, qh
        });
    }

    SelectObject(mem_dc, old_font);
    DeleteObject(font);
    SelectObject(mem_dc, old_bmp);
    DeleteObject(dib);
    DeleteDC(mem_dc);
    return true;
}
#endif

} // namespace detail

// Builds a 1024x384 RGBA8 high-DPI condensed military font atlas (16 columns x 6 rows of 64x64 cells).
// ASCII 127 (col 15, row 5) is filled completely solid white (255,255,255,255) across all 64x64 pixels
// so sampling around (15.5/16, 5.5/6) with linear filtering returns exact (1,1,1,1) with zero bleed!
inline std::vector<uint8_t> BuildFontAtlasRGBA8(uint32_t& out_w, uint32_t& out_h) {
    constexpr uint32_t kCols = 16u;
    constexpr uint32_t kRows = 6u;
    out_w = kCols * kHudFontCellW; // 1024
    out_h = kRows * kHudFontCellH; // 384

    std::vector<uint8_t> rgba(static_cast<size_t>(out_w) * out_h * 4u, 0u);
    // Pure white RGB everywhere with 0 alpha so linear filtering never causes dark edge halos
    for (size_t i = 0; i < rgba.size(); i += 4u) {
        rgba[i + 0u] = 255u;
        rgba[i + 1u] = 255u;
        rgba[i + 2u] = 255u;
        rgba[i + 3u] = 0u;
    }

    bool gdi_ok = false;
#ifdef _WIN32
    gdi_ok = detail::BuildGdiCondensedAtlas(out_w, out_h, rgba);
#endif
    if (!gdi_ok) {
        detail::BuildFallbackSupersampledAtlas(out_w, out_h, rgba);
    }

    // Fill glyph 127 (col 15, row 5) completely solid white (64x64 => >= 32px margin around center)
    const uint32_t w_ox = 15u * kHudFontCellW;
    const uint32_t w_oy = 5u * kHudFontCellH;
    for (uint32_t y = 0u; y < kHudFontCellH; ++y) {
        for (uint32_t x = 0u; x < kHudFontCellW; ++x) {
            const size_t idx = (static_cast<size_t>(w_oy + y) * out_w + (w_ox + x)) * 4u;
            rgba[idx + 0u] = 255u;
            rgba[idx + 1u] = 255u;
            rgba[idx + 2u] = 255u;
            rgba[idx + 3u] = 255u;
        }
    }

    return rgba;
}

// Builds a complete mipmap chain (1024x384 down to 16x6, 7 levels) for crisp linear/trilinear
// sampling across small 1080p HUD labels (11-14px) and large 4K headers without stroke dropout.
inline void BuildFontAtlasMipsRGBA8(
    uint32_t& out_w,
    uint32_t& out_h,
    std::vector<std::vector<uint8_t>>& out_mips)
{
    out_mips.clear();
    std::vector<uint8_t> mip0 = BuildFontAtlasRGBA8(out_w, out_h);
    out_mips.push_back(std::move(mip0));

    uint32_t pw = out_w;
    uint32_t ph = out_h;
    while (pw > 16u && ph > 6u && out_mips.size() < 7u) {
        const uint32_t nw = std::max(16u, pw / 2u);
        const uint32_t nh = std::max(6u, ph / 2u);
        const std::vector<uint8_t>& prev = out_mips.back();
        std::vector<uint8_t> next(static_cast<size_t>(nw) * nh * 4u, 0u);

        for (uint32_t y = 0u; y < nh; ++y) {
            const uint32_t sy0 = std::min(ph - 1u, y * 2u);
            const uint32_t sy1 = std::min(ph - 1u, sy0 + 1u);
            for (uint32_t x = 0u; x < nw; ++x) {
                const uint32_t sx0 = std::min(pw - 1u, x * 2u);
                const uint32_t sx1 = std::min(pw - 1u, sx0 + 1u);

                const size_t i00 = (static_cast<size_t>(sy0) * pw + sx0) * 4u + 3u;
                const size_t i10 = (static_cast<size_t>(sy0) * pw + sx1) * 4u + 3u;
                const size_t i01 = (static_cast<size_t>(sy1) * pw + sx0) * 4u + 3u;
                const size_t i11 = (static_cast<size_t>(sy1) * pw + sx1) * 4u + 3u;

                const float avg = (static_cast<float>(prev[i00]) +
                                   static_cast<float>(prev[i10]) +
                                   static_cast<float>(prev[i01]) +
                                   static_cast<float>(prev[i11])) * 0.25f;
                const int boosted = std::min(255, static_cast<int>(std::round(avg * 1.18f)));

                const size_t dst = (static_cast<size_t>(y) * nw + x) * 4u;
                next[dst + 0u] = 255u;
                next[dst + 1u] = 255u;
                next[dst + 2u] = 255u;
                next[dst + 3u] = static_cast<uint8_t>(boosted);
            }
        }

        // Keep glyph 127 (col 15, row 5) completely solid white on every mip level
        const uint32_t cw = nw / 16u;
        const uint32_t ch = nh / 6u;
        const uint32_t wx0 = 15u * cw;
        const uint32_t wy0 = 5u * ch;
        for (uint32_t y = wy0; y < nh; ++y) {
            for (uint32_t x = wx0; x < nw; ++x) {
                const size_t dst = (static_cast<size_t>(y) * nw + x) * 4u;
                next[dst + 0u] = 255u;
                next[dst + 1u] = 255u;
                next[dst + 2u] = 255u;
                next[dst + 3u] = 255u;
            }
        }

        out_mips.push_back(std::move(next));
        pw = nw;
        ph = nh;
    }
}

} // namespace turncoat::render

#pragma once

// The dog tags SILENT KNIFE, for the first takedown in the days of core/holiday.h. They were nobody's, so they have a drawing of
// their own instead of TC's pictures: a knife in the snow under the moon, a snowflake, and the bow all presents have.

#include "tc_menu_pen.h"

#include <array>
#include <cmath>
#include <vector>

namespace turncoat::ui {

// A place on the page, turned a little, on which something is drawn
struct TurnedSheet {
    TcPen& p;
    float x, y, turn;

    Vec2 At(const Vec2& a) const {
        const float c = std::cos(turn), s = std::sin(turn);
        return { x + a.x * c - a.y * s, y + a.x * s + a.y * c };
    }
    void Shape(const std::vector<Vec2>& corners, const Vec4& color) const { // one without dents
        for (size_t i = 2u; i < corners.size(); ++i) {
            const Vec2 a = At(corners[0]), b = At(corners[i - 1u]), c = At(corners[i]);
            p.Tri(a.x, a.y, b.x, b.y, c.x, c.y, color);
        }
    }
    void Stroke(const Vec2& from, const Vec2& to, float wide, const Vec4& color) const {
        const Vec2 a = At(from), b = At(to);
        TcUiCmd& o = p.Add(TcUiCmdType::Line);
        o.x = p.ox + a.x * p.s;
        o.y = p.oy + a.y * p.s;
        o.w = p.ox + b.x * p.s;
        o.h = p.oy + b.y * p.s;
        o.p0 = wide * p.s;
        o.color = color;
    }
    void Edge(const std::vector<Vec2>& corners, float wide, const Vec4& color) const {
        for (size_t i = 0u; i < corners.size(); ++i) Stroke(corners[i], corners[(i + 1u) % corners.size()], wide, color);
    }
    // A plate with round corners; a circle if they are as large as it is
    static std::vector<Vec2> Round(const Vec2& middle, float half_w, float half_h, float corner) {
        std::vector<Vec2> out;
        for (int i = 0; i < 24; ++i) {
            const float a = 2.0f * kPi * (static_cast<float>(i) + 0.5f) / 24.0f, c = std::cos(a), s = std::sin(a);
            out.push_back({ middle.x + std::copysign(half_w - corner, c) + corner * c, middle.y + std::copysign(half_h - corner, s) + corner * s });
        }
        return out;
    }
};

// x/y = the middle of the pair, which is about 190 wide and 90 high
inline void SilentKnifeTags(TcPen& p, float x, float y) {
    constexpr float kHalfW = 46.0f, kHalfH = 28.0f, kCorner = 17.0f;
    const Vec4 steel = Rgb(176, 188, 200), light = Rgb(226, 234, 240), shade = Rgb(84, 94, 106), snow = Rgb(232, 242, 250), red = Rgb(196, 18, 28);
    const auto plate = [&](const TurnedSheet& t, const Vec4& color, float hole) {
        t.Shape(TurnedSheet::Round({ 1.5f, 2.5f }, kHalfW, kHalfH, kCorner), Rgb(0, 0, 0, 0.45f)); // what it lies on
        t.Shape(TurnedSheet::Round({}, kHalfW, kHalfH, kCorner), steel);
        t.Shape(TurnedSheet::Round({}, kHalfW - 2.6f, kHalfH - 2.6f, kCorner - 2.0f), color);
        t.Edge(TurnedSheet::Round({}, kHalfW - 0.5f, kHalfH - 0.5f, kCorner - 0.3f), 1.2f, light);
        t.Edge(TurnedSheet::Round({}, kHalfW - 2.6f, kHalfH - 2.6f, kCorner - 2.0f), 1.0f, shade);
        t.Shape(TurnedSheet::Round({ hole, 0.0f }, 3.4f, 3.4f, 3.4f), steel);
        t.Shape(TurnedSheet::Round({ hole, 0.0f }, 2.1f, 2.1f, 2.1f), Rgb(10, 14, 18));
    };

    const TurnedSheet flake{ p, x + 46.0f, y + 5.0f, -0.10f };
    plate(flake, Rgb(96, 112, 130), 38.0f);
    for (int i = 0; i < 6; ++i) {
        const float a = kPi * static_cast<float>(i) / 3.0f;
        const auto along = [&](float far_, float side) { return Vec2{ std::sin(a) * far_ + std::cos(a) * side, std::cos(a) * far_ - std::sin(a) * side }; };
        flake.Stroke({}, along(20.0f, 0.0f), 2.2f, snow);
        for (const float side : { -1.0f, 1.0f }) {
            flake.Stroke(along(8.0f, 0.0f), along(12.5f, 4.6f * side), 1.6f, snow);
            flake.Stroke(along(13.5f, 0.0f), along(17.5f, 4.0f * side), 1.6f, snow);
        }
    }

    const TurnedSheet night{ p, x - 46.0f, y + 2.0f, 0.13f };
    const Vec4 sky = Rgb(20, 34, 72);
    plate(night, sky, -38.0f);
    night.Shape(TurnedSheet::Round({ -22.0f, -10.0f }, 7.0f, 7.0f, 7.0f), Rgb(250, 236, 176)); // the moon, and what the sky covers of it
    night.Shape(TurnedSheet::Round({ -18.8f, -11.6f }, 5.8f, 5.8f, 5.8f), sky);
    for (const Vec2& star : { Vec2{ -9.0f, -17.0f }, Vec2{ 14.0f, -18.0f }, Vec2{ 25.0f, -9.0f }, Vec2{ 33.0f, -1.0f }, Vec2{ -30.0f, 3.0f }, Vec2{ 17.0f, -4.0f }, Vec2{ -13.0f, 1.0f } }) {
        night.Stroke(star - Vec2{ 1.0f, 0.0f }, star + Vec2{ 1.0f, 0.0f }, 1.0f, snow);
        night.Stroke(star - Vec2{ 0.0f, 1.0f }, star + Vec2{ 0.0f, 1.0f }, 1.0f, snow);
    }
    // The blade goes into the snow, so it comes first
    night.Shape({ { 1.0f, -5.0f }, { 4.0f, -5.0f }, { 4.0f, 14.0f }, { 1.0f, 14.0f } }, light);
    night.Shape({ { 4.0f, -5.0f }, { 7.0f, -5.0f }, { 7.0f, 14.0f }, { 4.0f, 14.0f } }, Rgb(140, 154, 170));
    night.Shape({ { -1.6f, -7.6f }, { 9.6f, -7.6f }, { 9.6f, -4.8f }, { -1.6f, -4.8f } }, shade);
    night.Shape({ { 1.2f, -21.0f }, { 6.8f, -21.0f }, { 6.8f, -7.6f }, { 1.2f, -7.6f } }, Rgb(58, 40, 30));
    for (const float grip : { -18.0f, -14.8f, -11.6f }) night.Stroke({ 1.4f, grip }, { 6.6f, grip }, 1.0f, Rgb(120, 88, 62));
    std::vector<Vec2> hill;
    for (const Vec2& c : TurnedSheet::Round({}, kHalfW - 3.0f, kHalfH - 3.0f, kCorner - 2.2f)) if (c.y > 13.0f) hill.push_back(c); // from the right to the left
    for (int i = 0; i <= 10; ++i) {
        const float u = lerp(-39.5f, 39.5f, static_cast<float>(i) / 10.0f);
        hill.push_back({ u, 8.0f + 6.0f * (u / 40.0f) * (u / 40.0f) });
    }
    night.Shape(hill, snow);
    for (const Vec2& drop : { Vec2{ 4.0f, 10.6f }, Vec2{ 10.0f, 13.0f }, Vec2{ 13.5f, 11.2f } }) night.Stroke(drop - Vec2{ 1.4f, 0.0f }, drop + Vec2{ 1.4f, 0.0f }, 2.0f, red);

    const TurnedSheet bow{ p, x - 1.0f, y - 26.0f, 0.04f };
    const Vec4 fold = Rgb(120, 6, 14), silk = Rgb(228, 48, 52);
    for (const float side : { -1.0f, 1.0f }) {
        const auto m = [&](float u, float v) { return Vec2{ side * u, v }; };
        bow.Shape({ m(0.0f, 1.0f), m(9.0f, 8.0f), m(15.0f, 25.0f), m(10.5f, 22.0f), m(6.0f, 25.0f), m(2.0f, 10.0f) }, red);
        bow.Shape({ m(0.0f, 0.0f), m(13.0f, -10.0f), m(21.0f, -9.0f), m(24.0f, -1.0f), m(21.0f, 7.0f), m(13.0f, 7.0f) }, red);
        bow.Shape({ m(5.0f, -0.6f), m(14.0f, -5.6f), m(19.0f, -4.6f), m(20.0f, -0.8f), m(18.0f, 3.2f), m(12.0f, 3.2f) }, fold);
        bow.Stroke(m(4.0f, -4.0f), m(13.5f, -10.0f), 1.4f, silk);
        bow.Stroke(m(13.5f, -10.0f), m(21.0f, -9.0f), 1.4f, silk);
    }
    bow.Shape(TurnedSheet::Round({ 0.0f, 0.4f }, 5.2f, 5.0f, 3.0f), red);
    bow.Edge(TurnedSheet::Round({ 0.0f, 0.4f }, 5.0f, 4.8f, 3.0f), 1.0f, silk);
}

} // namespace turncoat::ui

#pragma once

// Drawing vocabulary of the TC screens: text looks and the commands the TC menus write into
// UiDrawList::tc. The renderer draws them with TC's own fonts, icons and pictures when the
// install provides them and with the game's font and plain shapes otherwise.

#include "tc_side_colors.h"
#include "math.h"

#include <cstdint>
#include <string>
#include <vector>

namespace turncoat {

enum class TcFace : uint8_t { HudMedium = 0, HudBold = 1, MenuMedium = 2, MenuBold = 3 };

struct TcTextGlow {
    Vec4 color = {0.0f, 0.0f, 0.0f, 0.0f};
    float blur = 0.0f;       // pixels on a 720 line screen
    float strength = 0.0f;
};

struct TcTextStyle {
    TcFace face = TcFace::MenuMedium;
    float size = 18.0f;      // pixels on the actual screen
    Vec4 color = {1.0f, 1.0f, 1.0f, 1.0f};
    TcTextGlow glow{};
    TcTextGlow outline{};
    float spacing = 0.0f;    // extra pixels between letters
};

// The color families TC uses all over its HUD, as set in its movies.
enum class TcLook : uint8_t { Plain, Dark, Hud, Friend, Enemy, Squad, Warning, Neutral, Orange, Dim, Spy, Score, Ai };

inline TcTextStyle TcStyle(TcLook look, TcFace face, float size_px, float alpha = 1.0f) {
    auto rgb = [](int r, int g, int b, float a) {
        return Vec4{static_cast<float>(r) / 255.0f, static_cast<float>(g) / 255.0f, static_cast<float>(b) / 255.0f, a};
    };
    TcTextStyle s;
    s.face = face;
    s.size = size_px;
    switch (look) {
    case TcLook::Plain:   s.color = rgb(255, 255, 255, 1.0f); break;
    case TcLook::Dark:    s.color = rgb(16, 22, 28, 1.0f); break;
    case TcLook::Dim:     s.color = rgb(160, 185, 200, 1.0f); break;
    case TcLook::Orange:  s.color = rgb(255, 160, 60, 1.0f); break;
    case TcLook::Hud:     s.color = rgb(255, 255, 255, 0.9f);  s.glow = {rgb(115, 195, 255, 1.0f), 8.0f, 2.0f}; break;
    case TcLook::Score:   s.color = rgb(255, 255, 255, 1.0f);  s.glow = {rgb(115, 195, 255, 1.0f), 8.0f, 1.4f};
                           s.outline = {rgb(0, 100, 200, 1.0f), 2.0f, 2.0f}; break; // TC lays a blue copy under these letters
    case TcLook::Neutral: s.color = rgb(255, 255, 255, 0.95f); s.glow = {rgb(150, 170, 185, 1.0f), 6.0f, 1.2f}; break;
    case TcLook::Friend:  s.color = rgb(174, 234, 248, 1.0f);  s.glow = {rgb(0, 100, 200, 1.0f), 5.0f, 1.7f}; break;
    case TcLook::Enemy:   s.color = TcEnemyTint(rgb(255, 234, 185, 1.0f));  s.glow = {TcEnemyTint(rgb(255, 96, 0, 1.0f)), 6.0f, 1.7f}; break;
    case TcLook::Squad:   s.color = TcSquadTint(rgb(228, 255, 157, 1.0f));  s.glow = {TcSquadTint(rgb(116, 220, 33, 1.0f)), 8.0f, 1.7f};
                           s.outline = {TcSquadTint(rgb(0, 102, 0, 0.8f)), 2.0f, 2.0f}; break;
    case TcLook::Spy:     s.color = rgb(228, 206, 255, 1.0f);  s.glow = {rgb(132, 52, 255, 1.0f), 8.0f, 2.0f}; break;
    case TcLook::Ai:      s.color = rgb(150, 255, 240, 1.0f);  s.glow = {rgb(0, 190, 170, 1.0f), 8.0f, 1.6f}; break;
    case TcLook::Warning: s.color = rgb(255, 125, 125, 1.0f);  s.glow = {rgb(255, 0, 0, 1.0f), 8.0f, 1.25f}; break;
    }
    s.color.w *= alpha;
    s.glow.color.w *= alpha;
    s.outline.color.w *= alpha;
    return s;
}

enum class TcUiCmdType : uint8_t {
    Rect,        // x,y,w,h, color
    Gradient,    // color on top (p0 = 0) or left (p0 = 1), color2 on the other side
    Outline,     // p0 = thickness
    Line,        // x,y -> w,h, p0 = thickness
    Triangle,    // (x,y) (w,h) (p0,p1)
    Text,        // x, baseline y, style, align in p0 (0 left, 1 centre, 2 right), w = clip width or 0
    Picture,     // asset picture `text` fitted into the box, keeping its shape
    Icon,        // movie symbol `text` with its origin at x,y; p0 = zoom, p1 = angle
    Stretch,     // movie symbol `text` pulled to the box
    DogTags,     // a pair with its corner at x,y; p0 = pixels per unit of TC's pair, w and h = numbers of the left and the right one, text = name
    Map,         // the level map with flags and spawn points; p0 = selected spawn option
    ClipPush,    // x,y,w,h
    ClipPop
};

struct TcUiCmd {
    TcUiCmdType type = TcUiCmdType::Rect;
    float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
    float p0 = 0.0f, p1 = 0.0f;
    Vec4 color = {1.0f, 1.0f, 1.0f, 1.0f};
    Vec4 color2 = {1.0f, 1.0f, 1.0f, 1.0f};
    std::string text;
    TcTextStyle style{};
};

} // namespace turncoat

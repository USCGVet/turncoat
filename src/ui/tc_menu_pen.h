#pragma once

// Drawing and mouse helpers for the TC screens. Positions are TC's 1280x720 stage units.

#include "../assets/tc_ui_assets.h"
#include "../core/tc_ui_draw.h"
#include "../core/tc_ui_names.h"
#include "../core/engine_interfaces.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

namespace turncoat::ui {

inline Vec4 Rgb(int r, int g, int b, float a = 1.0f) {
    return {static_cast<float>(r) / 255.0f, static_cast<float>(g) / 255.0f, static_cast<float>(b) / 255.0f, a};
}
inline Vec4 WithA(Vec4 c, float a) { c.w = a; return c; }

enum class TcBar : uint8_t { Orange, Friend, Enemy, Dark, Teal };
enum class TcBtn : uint8_t { Normal, Main, Off };

struct TcPen {
    const MenuContext& ctx;
    const UiMouseInput& in;
    UiDrawList& dl;
    float s = 1.0f, ox = 0.0f, oy = 0.0f;      // stage to pixels
    float mx = 0.0f, my = 0.0f;                // mouse in stage units
    bool live = true;                          // widgets react to the mouse
    mutable float hot_x = 0.0f, hot_y = 0.0f, hot_w = 0.0f, hot_h = 0.0f;  // what the mouse was found over last

    TcPen(const MenuContext& c, const UiMouseInput& i, UiDrawList& d) : ctx(c), in(i), dl(d) {
        const float w = static_cast<float>(std::max<uint32_t>(320u, c.screen_w)), h = static_cast<float>(std::max<uint32_t>(240u, c.screen_h));
        s = std::min(w / 1280.0f, h / 720.0f);
        ox = std::round((w - 1280.0f * s) * 0.5f);
        oy = std::round((h - 720.0f * s) * 0.5f);
        mx = (i.x - ox) / s;
        my = (i.y - oy) / s;
    }

    // The stage with that many pixels to a unit, in the middle of the window
    void Resize(float pixels) {
        ox = std::round(ox + 640.0f * (s - pixels));
        oy = std::round(oy + 360.0f * (s - pixels));
        mx = (in.x - ox) / pixels;
        my = (in.y - oy) / pixels;
        s = pixels;
    }

    // Whatever is drawn after this lies that much lower
    void Lower(float dy) {
        const float px = std::round(dy * s);
        oy += px;
        my -= px / s;
    }

    float X(float x) const { return std::round(ox + x * s); }
    float Y(float y) const { return std::round(oy + y * s); }

    TcUiCmd& Add(TcUiCmdType type) {
        dl.tc.emplace_back();
        dl.tc.back().type = type;
        return dl.tc.back();
    }
    TcUiCmd& Box(TcUiCmdType type, float x, float y, float w, float h, const Vec4& c) {
        TcUiCmd& o = Add(type);
        o.x = X(x);
        o.y = Y(y);
        o.w = X(x + w) - o.x;
        o.h = Y(y + h) - o.y;
        o.color = c;
        return o;
    }
    void Rect(float x, float y, float w, float h, const Vec4& c) { Box(TcUiCmdType::Rect, x, y, w, h, c); }
    void Down(float x, float y, float w, float h, const Vec4& top, const Vec4& bottom) { Box(TcUiCmdType::Gradient, x, y, w, h, top).color2 = bottom; }
    void Across(float x, float y, float w, float h, const Vec4& left, const Vec4& right) {
        TcUiCmd& o = Box(TcUiCmdType::Gradient, x, y, w, h, left);
        o.p0 = 1.0f;
        o.color2 = right;
    }
    void Frame(float x, float y, float w, float h, const Vec4& c, float t = 1.0f) { Box(TcUiCmdType::Outline, x, y, w, h, c).p0 = std::max(1.0f, std::round(t * s)); }
    void Tri(float x0, float y0, float x1, float y1, float x2, float y2, const Vec4& c) {
        TcUiCmd& o = Add(TcUiCmdType::Triangle);
        o.x = ox + x0 * s; o.y = oy + y0 * s;
        o.w = ox + x1 * s; o.h = oy + y1 * s;
        o.p0 = ox + x2 * s; o.p1 = oy + y2 * s;
        o.color = c;
    }
    // The violet triangle the own side sees above its spy
    void SpyMark(float x, float y, float alpha) {
        for (const float k : {9.6f, 6.8f}) Tri(x - 1.12f * k, y - 0.72f * k, x + 1.12f * k, y - 0.72f * k, x, y + 1.10f * k, k > 8.0f ? Rgb(255, 255, 255, 0.95f * alpha) : Rgb(168, 92, 255, alpha));
    }
    // An AI player: the turquoise hexagon they have in the match as well. `r`: from its middle to a corner
    void AiMark(float x, float y, float r = 7.4f, float alpha = 1.0f) {
        const auto hex = [&](float k, const Vec4& c) {
            const float h = 0.866f * k;
            Tri(x - k, y, x - 0.5f * k, y - h, x - 0.5f * k, y + h, c);
            Tri(x + k, y, x + 0.5f * k, y + h, x + 0.5f * k, y - h, c);
            Tri(x - 0.5f * k, y - h, x + 0.5f * k, y - h, x + 0.5f * k, y + h, c);
            Tri(x - 0.5f * k, y - h, x + 0.5f * k, y + h, x - 0.5f * k, y + h, c);
        };
        hex(1.24f * r, {0.0f, 0.10f, 0.12f, alpha});
        hex(r, Rgb(46, 236, 216, alpha));
        if (1.25f * r * s >= 7.0f) Ink(x, y + 0.45f * r, "AI", 1.25f * r, {0.0f, 0.10f, 0.12f, alpha}, 1, 0.0f, TcFace::MenuBold); // smaller ones nobody can read
    }
    void Clip(float x, float y, float w, float h) { Box(TcUiCmdType::ClipPush, x, y, w, h, {}); }
    void Unclip() { Add(TcUiCmdType::ClipPop); }

    void Picture(std::string_view name, float x, float y, float w, float h, const Vec4& tint = {1.0f, 1.0f, 1.0f, 1.0f}) {
        Box(TcUiCmdType::Picture, x, y, w, h, tint).text = name;
    }
    // Fills the box whatever shape the picture has: what is too much is cut off on both sides. False = there is no such picture
    bool Cover(std::string_view name, float x, float y, float w, float h, const Vec4& tint = {1.0f, 1.0f, 1.0f, 1.0f}) {
        const assets::TcUiAssets* ui = assets::GetTcUiAssets();
        const int id = ui && !name.empty() ? ui->FindImage(name) : -1;
        if (id < 0) return false;
        const float iw = static_cast<float>(ui->images[static_cast<size_t>(id)].w), ih = static_cast<float>(ui->images[static_cast<size_t>(id)].h);
        const float k = std::max(w / iw, h / ih);
        Clip(x, y, w, h);
        Picture(name, x + (w - iw * k) * 0.5f, y + (h - ih * k) * 0.5f, iw * k, ih * k, tint);
        Unclip();
        return true;
    }
    // The whole of it in the middle of the box, as large as its own shape allows
    void Contain(std::string_view name, float x, float y, float w, float h, const Vec4& tint = {1.0f, 1.0f, 1.0f, 1.0f}) {
        const assets::TcUiAssets* ui = assets::GetTcUiAssets();
        const int id = ui && !name.empty() ? ui->FindImage(name) : -1;
        if (id < 0) return;
        const float iw = static_cast<float>(ui->images[static_cast<size_t>(id)].w), ih = static_cast<float>(ui->images[static_cast<size_t>(id)].h);
        const float k = std::min(w / iw, h / ih);
        Picture(name, x + (w - iw * k) * 0.5f, y + (h - ih * k) * 0.5f, iw * k, ih * k, tint);
    }
    void Persistence(const char* name, float x, float y, float w, float h, const Vec4& tint = {1.0f, 1.0f, 1.0f, 1.0f}) {
        if (name && name[0]) Picture(std::string("ui/art/persistence/") + name, x, y, w, h, tint);
    }
    void DogTags(float x, float y, float size, const TcDogTags& tags, std::string_view name, const Vec4& tint = {1.0f, 1.0f, 1.0f, 1.0f}) {
        TcUiCmd& c = Add(TcUiCmdType::DogTags);
        c.x = X(x);
        c.y = Y(y);
        c.w = static_cast<float>(tags.left);
        c.h = static_cast<float>(tags.right);
        c.p0 = size * s;
        c.p1 = static_cast<float>(tags.kind) + (tags.human ? 4.0f : 0.0f);
        c.color = tint;
        c.text = name;
    }
    void Icon(const char* name, float x, float y, float zoom = 1.0f, const Vec4& tint = {1.0f, 1.0f, 1.0f, 1.0f}) {
        TcUiCmd& o = Add(TcUiCmdType::Icon);
        o.x = X(x);
        o.y = Y(y);
        o.p0 = zoom;
        o.color = tint;
        o.text = name;
    }

    // The symbol centred in a box, whatever its own origin is, never larger than TC draws it.
    void IconIn(const char* name, float x, float y, float w, float h, const Vec4& tint = {1.0f, 1.0f, 1.0f, 1.0f}) {
        const assets::TcUiAssets* ui = assets::GetTcUiAssets();
        const int id = ui ? ui->FindSprite(name) : -1;
        if (id < 0) return;
        const assets::TcUiSprite& sp = ui->sprites[static_cast<size_t>(id)];
        const float zoom = std::min({1.0f, w / std::max(1.0f, sp.x1 - sp.x0), h / std::max(1.0f, sp.y1 - sp.y0)});
        Icon(name, x + w * 0.5f - (sp.x0 + sp.x1) * 0.5f * zoom, y + h * 0.5f - (sp.y0 + sp.y1) * 0.5f * zoom, zoom, tint);
    }

    void Styled(float x, float base, std::string_view text, const TcTextStyle& style, int align = 0, float max_w = 0.0f) {
        if (text.empty()) return;
        TcUiCmd& o = Add(TcUiCmdType::Text);
        o.x = X(x);
        o.y = Y(base);
        o.w = max_w * s;
        o.p0 = static_cast<float>(align);
        o.text = text;
        o.style = style;
    }
    void Text(float x, float base, std::string_view text, float size, TcLook look = TcLook::Plain, int align = 0, float max_w = 0.0f,
              TcFace face = TcFace::MenuMedium, float alpha = 1.0f) {
        Styled(x, base, text, TcStyle(look, face, size * s, alpha), align, max_w);
    }
    void Bold(float x, float base, std::string_view text, float size, TcLook look = TcLook::Plain, int align = 0, float max_w = 0.0f, float alpha = 1.0f) {
        Text(x, base, text, size, look, align, max_w, TcFace::MenuBold, alpha);
    }
    void Ink(float x, float base, std::string_view text, float size, const Vec4& color, int align = 0, float max_w = 0.0f, TcFace face = TcFace::MenuMedium) {
        TcTextStyle st = TcStyle(TcLook::Plain, face, size * s);
        st.color = color;
        Styled(x, base, text, st, align, max_w);
    }

    // Width in stage units, for texts that something follows or that are wrapped.
    float Width(std::string_view text, float size, TcFace face = TcFace::MenuMedium) const {
        const assets::TcUiAssets* ui = assets::GetTcUiAssets();
        if (!ui) return static_cast<float>(text.size()) * size * 0.56f;
        const assets::TcUiFont& f = ui->fonts[static_cast<size_t>(face)];
        const assets::TcUiFont& spare = ui->fonts[static_cast<size_t>(TcFace::MenuMedium)];
        float w = 0.0f;
        for (size_t i = 0u; i < text.size();) {
            uint32_t c = static_cast<unsigned char>(text[i]);
            size_t n = 1u;
            if (c >= 0xE0u && i + 2u < text.size()) {
                c = ((c & 0x0Fu) << 12u) | ((static_cast<unsigned char>(text[i + 1u]) & 0x3Fu) << 6u) | (static_cast<unsigned char>(text[i + 2u]) & 0x3Fu);
                n = 3u;
            } else if (c >= 0xC0u && i + 1u < text.size()) {
                c = ((c & 0x1Fu) << 6u) | (static_cast<unsigned char>(text[i + 1u]) & 0x3Fu);
                n = 2u;
            }
            i += n;
            int g = f.Find(c);
            const assets::TcUiFont* from = &f;
            if (g < 0) { g = spare.Find(c); from = &spare; }
            w += g >= 0 ? from->glyphs[static_cast<size_t>(g)].advance : 0.5f;
        }
        return w * size;
    }

    // The size at which a name has room: rather a little smaller than cut. Those of AI players are long
    float NameSize(std::string_view name, float size, float width, TcFace face = TcFace::MenuBold) const {
        const float w = Width(name, size, face);
        return w > width ? size * std::max(0.72f, width / w) : size;
    }

    // As much of a name as there is room for. People may call a server or a map anything.
    std::string Fit(std::string_view text, float size, float width, TcFace face = TcFace::MenuBold) const {
        std::string t(text);
        if (Width(t, size, face) <= width) return t;
        const float room = width - Width("...", size, face);
        while (!t.empty() && Width(t, size, face) > room) {
            while (t.size() > 1u && (static_cast<unsigned char>(t.back()) & 0xC0u) == 0x80u) t.pop_back();    // the rest of a longer letter
            t.pop_back();
        }
        while (!t.empty() && t.back() == ' ') t.pop_back();
        return t + "...";
    }

    std::vector<std::string> Wrap(std::string_view text, float size, float width, size_t max_lines) const {
        std::vector<std::string> out;
        std::string line;
        size_t i = 0u;
        while (i < text.size()) {
            while (i < text.size() && (text[i] == ' ' || text[i] == '\n' || text[i] == '\r')) ++i;
            size_t e = i;
            while (e < text.size() && text[e] != ' ' && text[e] != '\n') ++e;
            if (e == i) break;
            const std::string word(text.substr(i, e - i));
            i = e;
            const std::string longer = line.empty() ? word : line + " " + word;
            if (!line.empty() && Width(longer, size) > width) {
                if (out.size() + 1u >= max_lines) { line += " ..."; out.push_back(line); return out; }
                out.push_back(line);
                line = word;
            } else {
                line = longer;
            }
        }
        if (!line.empty()) out.push_back(line);
        return out;
    }

    bool Over(float x, float y, float w, float h) const { return mx >= x && my >= y && mx < x + w && my < y + h; }
    bool Hot(float x, float y, float w, float h) const {
        if (!live || !Over(x, y, w, h)) return false;
        hot_x = x;
        hot_y = y;
        hot_w = w;
        hot_h = h;
        return true;
    }
    bool Click(float x, float y, float w, float h) const { return in.lmb_clicked && Hot(x, y, w, h); }

    // Q and E go through the tabs, and so does TAB, unless somebody is writing
    int TabStep(bool writing = false) const {
        if (in.tab != 0) return in.tab > 0 ? 1 : -1;
        if (writing) return 0;
        return in.typed_char == 'e' || in.typed_char == 'E' ? 1 : in.typed_char == 'q' || in.typed_char == 'Q' ? -1 : 0;
    }

    // --- TC's panels ---
    // The night over the scene behind a menu
    void Backdrop(float shade) {
        const float w = static_cast<float>(ctx.screen_w), h = static_cast<float>(ctx.screen_h);
        const auto full = [&](TcUiCmdType type, float y, float hh, const Vec4& a, const Vec4& b) {
            TcUiCmd& c = Add(type);
            c.x = 0.0f;
            c.y = y;
            c.w = w;
            c.h = hh;
            c.color = a;
            c.color2 = b;
        };
        full(TcUiCmdType::Rect, 0.0f, h, {0.012f, 0.032f, 0.048f, shade}, {});
        full(TcUiCmdType::Gradient, 0.0f, h * 0.34f, {0.10f, 0.24f, 0.34f, 0.42f}, {0.10f, 0.24f, 0.34f, 0.0f});
        full(TcUiCmdType::Gradient, h * 0.66f, h * 0.34f, {0.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 0.01f, 0.02f, 0.55f});
    }
    // The line of tabs of TC (Widget.Button.TabBar): two units between them, and each as much wider than its word as the others.
    // The chosen one is white with dark letters. Returns which one was clicked, -1 = none.
    int Tabs(float x, float y, float w, float h, const std::vector<std::string>& names, int chosen, float size = 0.0f) {
        if (names.empty()) return -1;
        if (size <= 0.0f) size = h * 0.76f;
        constexpr float gap = 2.0f;
        float words = 0.0f;
        for (const std::string& n : names) words += Width(n, size, TcFace::MenuBold);
        const float more = (w - gap * static_cast<float>(names.size() - 1u) - words) / static_cast<float>(names.size());
        int clicked = -1;
        for (size_t i = 0u; i < names.size(); ++i) {
            const float tw = Width(names[i], size, TcFace::MenuBold) + more;
            const bool on = static_cast<int>(i) == chosen, hot = Hot(x, y, tw, h);
            if (on) Rect(x, y, tw, h, Rgb(255, 255, 255, 0.90f));
            else if (hot) Rect(x, y, tw, h, Rgb(89, 120, 140, 0.96f));
            else Down(x, y, tw, h, Rgb(38, 53, 62, 0.92f), Rgb(48, 67, 78, 0.92f));
            Bold(x + tw * 0.5f, y + h * 0.5f + size * 0.355f, names[i], size, on ? TcLook::Dark : TcLook::Hud, 1, tw - 6.0f);
            if (hot && in.lmb_clicked) clicked = static_cast<int>(i);
            x += tw + gap;
        }
        return clicked;
    }
    void Bar(float x, float y, float w, float h, TcBar kind) {
        switch (kind) {
        case TcBar::Orange: Down(x, y, w, h, Rgb(251, 146, 43, 0.96f), Rgb(197, 118, 36, 0.96f)); break;
        case TcBar::Friend: Down(x, y, w, h, Rgb(104, 170, 226, 0.94f), Rgb(74, 126, 170, 0.94f)); break;
        case TcBar::Enemy:  Down(x, y, w, h, Rgb(150, 48, 46, 0.94f), Rgb(108, 38, 42, 0.94f)); break;
        case TcBar::Teal:   Down(x, y, w, h, Rgb(48, 112, 150, 0.94f), Rgb(38, 88, 118, 0.94f)); break;
        case TcBar::Dark:   Down(x, y, w, h, Rgb(16, 20, 23, 0.94f), Rgb(34, 40, 45, 0.94f)); break;
        }
    }
    void Panel(float x, float y, float w, float h) { Down(x, y, w, h, Rgb(9, 13, 16, 0.88f), Rgb(36, 43, 49, 0.82f)); }
    // One line of a list: dark, blue when chosen, lit under the mouse
    void Row(float x, float y, float w, float h, bool chosen, bool hot, float alpha = 1.0f) {
        if (chosen) Down(x, y, w, h, Rgb(92, 156, 178, 0.96f * alpha), Rgb(62, 110, 128, 0.96f * alpha));
        else Down(x, y, w, h, Rgb(46, 52, 57, 0.80f * alpha), Rgb(27, 31, 35, 0.80f * alpha));
        if (hot) Down(x, y, w, h, Rgb(190, 226, 245, 0.34f), Rgb(120, 170, 200, 0.16f));
        Rect(x, y, w, std::max(1.0f, 1.0f / s), Rgb(170, 205, 225, (hot ? 0.55f : 0.12f) * alpha));
    }
    bool Button(float x, float y, float w, float h, std::string_view label, TcBtn kind = TcBtn::Normal, float size = 18.0f) {
        const bool hot = kind != TcBtn::Off && Hot(x, y, w, h);
        const bool down = hot && in.lmb_down;
        if (kind == TcBtn::Main) {
            if (hot) Down(x, y, w, h, Rgb(255, 178, 92, 0.98f), Rgb(226, 138, 46, 0.98f));
            else Bar(x, y, w, h, TcBar::Orange);
        } else if (kind == TcBtn::Off) {
            Down(x, y, w, h, Rgb(46, 43, 41, 0.86f), Rgb(56, 53, 51, 0.86f));
        } else if (hot) {
            Down(x, y, w, h, Rgb(94, 130, 154, 0.96f), Rgb(80, 108, 128, 0.96f));
        } else {
            Down(x, y, w, h, Rgb(38, 53, 62, 0.92f), Rgb(48, 67, 78, 0.92f));
        }
        if (down) Rect(x, y, w, h, Rgb(0, 0, 0, 0.22f));
        Frame(x, y, w, h, Rgb(170, 215, 240, hot ? 0.60f : 0.16f));
        Bold(x + w * 0.5f, y + h * 0.5f + size * 0.355f, label, size, kind == TcBtn::Off ? TcLook::Dim : TcLook::Hud, 1, w - 12.0f, kind == TcBtn::Off ? 0.55f : 1.0f);
        return hot && in.lmb_clicked;
    }
};

inline const char* Txt(const char* id, const char* fallback) { return assets::TcUiText(id, fallback); }
inline const char* TeamName(uint8_t team) { return team == 2u ? "RU" : "US"; }
inline uint8_t OwnTeam(const RenderFrameData& f) { return TcOwnSide(f.hud.tc, f.hud.player_team); }
// ALPHA to DELTA in Squad Deathmatch, else US and RU
inline const char* SideName(const RenderFrameData& f, uint8_t side) { return f.hud.tc.side != 0u ? Txt(TcSideId(side), TcSquadName(side)) : TeamName(side); }
inline void RankIcon(TcPen& p, uint8_t rank, float x, float y, float side) {
    if (rank == 0u) return;
    char n[64];
    std::snprintf(n, sizeof(n), "ui/art/persistence/ranks/icons/rank%03u", std::min<unsigned>(rank, 45u));    // 45 = colonel, the last picture
    p.Picture(n, x, y, side, side);
}
inline std::string UpperText(std::string_view s) {
    std::string o(s);
    for (char& c : o) if (static_cast<unsigned char>(c) < 128u) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return o;
}
inline std::string ClockText(float sec) {
    const int t = std::max(0, static_cast<int>(sec));
    char b[16];
    std::snprintf(b, sizeof(b), "%02d:%02d", t / 60, t % 60);
    return b;
}
inline std::string NameOfItem(const TcUiName& n) { return UpperText(n.name_id[0] ? assets::TcUiText(n.name_id, n.name) : n.name); }
// With hundreds of bots there are more squads than TC has names
inline std::string SquadLabel(uint8_t id) { return TcSquadLabel(id); }
// Squad Deathmatch: a squad bears the name of its side. With more people than TC has, a side has several: ALPHA, ALPHA 2 ...
inline std::string SquadLabelOf(const RenderFrameData& f, uint8_t side, uint8_t id) {
    if (f.hud.tc.side == 0u) return SquadLabel(id);
    return std::string(SideName(f, side)) + (id > 1u ? " " + std::to_string(id) : "");
}
inline const char* ClassPicture(TcSoldierClass c) {
    static constexpr const char* k[4] = {"ui/art/menu/icons/menukitassaultxl", "ui/art/menu/icons/menukitengineerxl",
                                         "ui/art/menu/icons/menukitsupportxl", "ui/art/menu/icons/menukitreconxl"};
    return k[static_cast<size_t>(c) & 3u];
}
inline const char* ClassName(TcSoldierClass c) {
    static constexpr const char* k[4] = {"ASSAULT", "ENGINEER", "SUPPORT", "RECON"};
    return k[static_cast<size_t>(c) & 3u];
}
inline const char* SmallClassIcon(uint8_t cls) {
    static constexpr const char* k[4] = {"iconsingame/mc_iconsingamesmall/kitassault", "iconsingame/mc_iconsingamesmall/kitengineer",
                                         "iconsingame/mc_iconsingamesmall/kitsupport", "iconsingame/mc_iconsingamesmall/kitrecon"};
    return k[cls & 3u];
}

} // namespace turncoat::ui

#pragma once

// The lines of TC's option pages: a name, and at its right a slider, ON or OFF or one of several words. The mouse or the arrow
// keys are on one of them.

#include "tc_menu_pen.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <string>

namespace turncoat::ui {

constexpr float kX = 96.0f, kTop = 133.0f;                 // below the tabs
constexpr float kRow = 23.0f, kStep = 24.5f, kBase = 17.0f;

struct Lines {
    TcPen& p;
    float w;                                               // how wide they are
    int& chosen;                                           // the one the arrow keys are on, below 0 = none
    bool writing;                                          // somebody is typing a name, and the arrow keys do nothing
    float y = kTop;
    int count = 0;
    float x = kX;

    void Heading(const char* name) {
        p.Bar(x, y, w, kRow, TcBar::Orange);
        p.Bold(x + 9.0f, y + kBase, name, 16.0f, TcLook::Dark);
        y += kStep;
    }
    bool Line(const char* name, float name_w) {
        const bool hot = p.Hot(x, y, w, kRow);
        p.Row(x, y, w, kRow, false, hot || count == chosen);
        if (count == chosen) p.Rect(x, y, 3.0f, kRow, Rgb(255, 146, 43));
        p.Bold(x + 10.0f, y + kBase, name, 16.0f, TcLook::Hud, 0, name_w);
        return hot;
    }
    int Sideways() const { return count == chosen && !writing ? p.in.step_x : 0; }
    void Next() {
        y += kStep;
        ++count;
    }
    void Note(const char* text, float height = 19.0f) {
        p.Text(x + 10.0f, y + 11.0f, text, 14.0f, TcLook::Dim, 0, w - 20.0f);
        y += height;
    }
};

// Lines with a value between `from` and `to`
struct ValueLines : Lines {
    int& drag;                                             // the slider the mouse holds, -1 = none
    float from, to;
    const char* about = "";                                // what the line the player is on is for

    bool Begin(const char* name, const char* what) {
        const bool hot = Line(name, from - x - 20.0f);
        if (hot || count == chosen) about = what;
        return hot;
    }
    void Arrows(bool hot) {
        const Vec4 c = Rgb(200, 230, 245, hot ? 0.95f : 0.45f);
        const float m = y + kRow * 0.5f;
        p.Tri(from, m, from + 7.0f, m - 6.0f, from + 7.0f, m + 6.0f, c);
        p.Tri(to, m, to - 7.0f, m - 6.0f, to - 7.0f, m + 6.0f, c);
    }
    // step: of the arrow keys and the wheel, and the value keeps to it; 0 = any value
    void Slider(const char* name, const char* what, float& v, float low, float high, float step, const char* format, float shown_scale = 1.0f) {
        const bool hot = Begin(name, what);
        const float bw = to - from, mid = y + kRow * 0.5f, before = v;
        if (hot && p.in.lmb_clicked) drag = count;
        if (drag == count) {
            if (p.in.lmb_down || p.in.lmb_clicked) v = low + std::clamp((p.mx - from) / bw, 0.0f, 1.0f) * (high - low);
            else drag = -1;
        }
        if (hot && p.in.wheel_delta != 0) v += (p.in.wheel_delta > 0 ? 1.0f : -1.0f) * (step > 0.0f ? step : 0.02f * (high - low));
        if (Sideways() != 0) v += static_cast<float>(Sideways()) * (step > 0.0f ? step : 0.05f * (high - low));
        if (v != before) v = std::clamp(step > 0.0f ? std::round(v / step) * step : v, low, high);
        const float k = std::clamp((v - low) / std::max(1e-6f, high - low), 0.0f, 1.0f);
        p.Rect(from, mid - 6.0f, bw, 12.0f, Rgb(0, 0, 0, 0.65f));
        p.Across(from + 1.0f, mid - 5.0f, (bw - 2.0f) * k, 10.0f, Rgb(84, 150, 190, 0.95f), Rgb(196, 230, 246, 0.95f));
        p.Frame(from, mid - 6.0f, bw, 12.0f, Rgb(200, 225, 240, 0.45f));
        char t[24];
        std::snprintf(t, sizeof(t), format, static_cast<double>(v * shown_scale));
        p.Bold(x + w - 10.0f, y + kBase, t, 16.0f, TcLook::Friend, 2);
        Next();
    }
    void Choice(const char* name, const char* what, bool& v, const char* yes = "ON", const char* no = "OFF") {
        const bool hot = Begin(name, what);
        if ((hot && p.in.lmb_clicked) || Sideways() != 0 || (count == chosen && !writing && p.in.enter)) v = !v;
        p.Bold(0.5f * (from + to), y + kBase, v ? yes : no, 16.0f, v ? TcLook::Hud : TcLook::Dim, 1);
        Arrows(hot);
        Next();
    }
    // One of several: the left half goes back, the right half on. `other` stands there when none of them is chosen (-1).
    int Pick(const char* name, const char* what, int now, const auto& names, const char* other = "") {
        const int n = static_cast<int>(std::size(names));
        const bool hot = Begin(name, what);
        const int go = hot && p.in.lmb_clicked ? (p.mx < 0.5f * (from + to) ? -1 : 1) : Sideways();
        if (go != 0) now = now < 0 ? (go > 0 ? 0 : n - 1) : (now + n + go) % n;
        p.Bold(0.5f * (from + to), y + kBase, now < 0 ? std::string(other) : std::string(names[static_cast<size_t>(std::min(now, n - 1))]), 16.0f, TcLook::Hud, 1, to - from - 30.0f);
        Arrows(hot);
        Next();
        return now;
    }
};

} // namespace turncoat::ui

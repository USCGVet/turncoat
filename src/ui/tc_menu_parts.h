#pragma once

// What TC's pages after a round and those of the assignments are put together from, in the measures of its movies.

#include "tc_menu_pen.h"

#include <cstring>

namespace turncoat::ui {

inline const Vec4 kWhite = Rgb(255, 255, 255), kSky = Rgb(115, 195, 255), kGrey = Rgb(153, 153, 153), kInk = Rgb(12, 16, 20);

inline float Unit(float v) { return std::clamp(v, 0.0f, 1.0f); }

// top: the upper edge of TC's text field. zoom: grows around its middle.
inline void Say(TcPen& p, float x, float top, std::string_view text, float size, int align = 0, const Vec4& color = kWhite, float alpha = 1.0f, float max_w = 0.0f,
         TcFace face = TcFace::MenuBold, float zoom = 1.0f) {
    if (x < 0.0f || x > 1280.0f) return;                // on its way in or out
    TcTextStyle st;
    st.face = face;
    st.size = size * zoom * p.s;
    st.color = WithA(color, color.w * alpha);
    if (color.x + color.y + color.z > 1.0f) st.glow = {WithA(color.x > 0.95f ? kSky : color, color.w * alpha), 8.0f, 1.0f};
    const float middle = top + 2.0f + 0.73f * size;
    p.Styled(x, middle + 0.356f * size * zoom, text, st, align, max_w);
}
inline std::string Num(int32_t v) { return std::to_string(v); }

// TC has a large picture of most things for these pages: ".../weapons/fancy/m416", of awards ".../ribbons/fancy/r07_fancy"
inline std::string LargePicture(const char* picture) {
    if (picture[0] == '\0') return {};
    const std::string plain = std::string("ui/art/persistence/") + picture;
    const size_t cut = plain.rfind('/') + 1u;
    const std::string large = plain.substr(0u, cut) + "fancy/" + plain.substr(cut) + (std::strncmp(picture, "award/", 6u) == 0 ? "_fancy" : "");
    const assets::TcUiAssets* ui = assets::GetTcUiAssets();
    return ui && ui->FindImage(large) >= 0 ? large : plain;
}

// The marks in the corners of TC's boxes
inline void Corners(TcPen& p, float x, float y, float w, float h, float alpha = 1.0f) {
    const Vec4 c = Rgb(176, 190, 200, 0.55f * alpha);
    constexpr float kArm = 5.0f;
    p.Rect(x, y, 1.0f, h, WithA(c, 0.16f * alpha));
    p.Rect(x + w - 1.0f, y, 1.0f, h, WithA(c, 0.16f * alpha));
    for (const float at : {y, y + h - 1.0f}) {
        p.Rect(x, at, kArm, 1.0f, c);
        p.Rect(x + w - kArm, at, kArm, 1.0f, c);
    }
}
inline void BlueBox(TcPen& p, float x, float y, float w, float h) { p.Down(x, y, w, h, Rgb(48, 109, 148), Rgb(58, 94, 119)); }
inline void DarkBox(TcPen& p, float x, float y, float w, float h) { p.Down(x, y, w, h, Rgb(22, 23, 24, 0.94f), Rgb(44, 48, 53, 0.94f)); }

inline void NoneInRound(TcPen& p) { // TC leaves the tab out then
    p.Panel(96.0f, 140.0f, 1088.0f, 290.0f);
    Say(p, 640.0f, 262.0f, "NONE IN THIS ROUND", 24.0f, 1, kGrey);
}

} // namespace turncoat::ui

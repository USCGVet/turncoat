#pragma once

// 2D canvas for TC's HUD and menus. Text is drawn from the install's glyph outlines at the
// exact pixel size, with the soft glow TC puts behind it; icons and pictures are resampled to
// the size they are shown at. Everything lands in one texture that grows as things are first
// used, so a whole screen of text and icons is a single draw call.

#include "hud_geometry.h"

#include "../core/tc_ui_draw.h"
#include "../core/math.h"

#include <cstdint>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace turncoat::assets {
class TcUiAssets;
}

namespace turncoat::render {

// A piece of a picture, in its pixels.
struct TcCut { int16_t x0 = 0, y0 = 0, x1 = 0, y1 = 0; };

class TcCanvas {
public:
    void SetAssets(const assets::TcUiAssets* ui);
    const assets::TcUiAssets* ui() const { return ui_; }
    bool ready() const { return ui_ != nullptr; }

    // Pixels of the screen. Picks the texture size and empties a texture that ran full.
    void BeginFrame(float width, float height);
    float width() const { return width_; }
    float height() const { return height_; }
    float scale() const { return scale_; }  // pixels per unit of TC's 1280x720 stage
    void SetScale(float pixels_per_unit) { scale_ = pixels_per_unit; }

    // Positions and sizes below are pixels.
    void Rect(float x, float y, float w, float h, const Vec4& c);
    void GradientV(float x, float y, float w, float h, const Vec4& top, const Vec4& bottom);
    void GradientH(float x, float y, float w, float h, const Vec4& left, const Vec4& right);
    void Outline(float x, float y, float w, float h, float t, const Vec4& c);
    void Line(float x0, float y0, float x1, float y1, float t, const Vec4& c);
    void Triangle(float x0, float y0, float x1, float y1, float x2, float y2, const Vec4& c);
    // Angles in turns, 0 = up, clockwise. Soft edges.
    void Ring(float cx, float cy, float r_in, float r_out, float from, float to, const Vec4& c);
    void Disc(float cx, float cy, float r, const Vec4& c);
    void Band(const Vec2* in, const Vec2* out, int n, const Vec4& c_in, const Vec4& c_out); // n + 1 points each; from one colour to the other in between

    // Returns the width. align: 0 left, 1 centre, 2 right of x.
    float Text(float x, float baseline, const TcTextStyle& style, std::string_view utf8, int align = 0);
    float TextWidth(const TcTextStyle& style, std::string_view utf8);

    // Picture stretched to the box.
    void Picture(int image, float x, float y, float w, float h, const Vec4& tint);
    // A piece of a picture with its middle at x,y; at zoom 1 its pixel is a unit.
    void Cut(int image, const TcCut& cut, float x, float y, float zoom, const Vec4& tint, float angle = 0.0f);
    // Movie symbol with its own origin at x,y. angle in turns, clockwise. flip mirrors left and right.
    void Icon(int sprite, float x, float y, float zoom, const Vec4& tint, float angle = 0.0f, bool flip = false);
    void Icon(const char* sprite, float x, float y, float zoom = 1.0f, const Vec4& tint = {1.0f, 1.0f, 1.0f, 1.0f}, float angle = 0.0f);
    // For large things whose size changes all the time (pulses): kept in a few sizes and stretched by the
    // graphics card. A size of its own for every frame would fill the texture.
    void Pulse(int sprite, float x, float y, float zoom, const Vec4& tint, float angle = 0.0f);
    // Movie symbol or soft picture pulled to the box.
    void Stretch(int sprite, float x, float y, float w, float h, const Vec4& tint);
    // filled: only its outline, in the colour of the tint
    void StretchPicture(int image, float x, float y, float w, float h, const Vec4& tint, bool flip_x = false, bool filled = false);

    // Leans what follows around an origin, as TC does with its corner panels and menus. The eye
    // looks at (eye_x, eye_y) from eye_dist pixels away. Angles in degrees.
    void SetTilt(float origin_x, float origin_y, float eye_x, float eye_y, float eye_dist, float xrot, float yrot);
    // Turns what follows around a point, degrees clockwise. Until ClearTilt.
    void SetTurn(float x, float y, float degrees);
    void ClearTilt() { tilt_.on = false; }

    void PushClip(float x, float y, float w, float h);
    void PopClip();

    // Textured triangle of the level map.
    void MapTriangle(const HudVertex& a, const HudVertex& b, const HudVertex& c);

    // Symbol and picture ids by name, remembered. -1 = the install does not have it.
    int SpriteId(const char* name);
    int ImageId(std::string_view name);

    void FadeAll(float a) { for (HudVertex& v : verts_) v.a *= a; }
    // Moves everything drawn since then: `first` = verts().size() of that moment
    void ShiftSince(size_t first, float dx, float dy) { for (size_t i = first; i < verts_.size(); ++i) { verts_[i].x += dx; verts_[i].y += dy; } }
    void ClearGeometry() { verts_.clear(); batches_.clear(); }
    const std::vector<HudVertex>& verts() const { return verts_; }
    const std::vector<HudDrawBatch>& batches() const { return batches_; }
    HudDynamicTexture& atlas() { return atlas_; }

private:
    struct Slot { uint16_t x = 0u, y = 0u, w = 0u, h = 0u; int16_t ox = 0, oy = 0; bool empty = false; };
    struct GlyphSet { uint8_t face = 0u; float px = 0.0f, blur = 0.0f, strength = 0.0f; std::vector<int32_t> slots; };
    struct Shelf { uint32_t y = 0u, h = 0u, x = 0u; };
    struct ClipBox { float x0, y0, x1, y1; };

    void ResetAtlas();
    bool Alloc(uint32_t w, uint32_t h, uint16_t& x, uint16_t& y);
    int32_t AddSlot(const std::vector<uint8_t>& rgba, uint32_t w, uint32_t h, int ox, int oy);
    uint32_t FindGlyphSet(TcFace face, float px, float blur, float strength);
    const Slot* Glyph(uint32_t set, uint32_t glyph);
    int32_t SpriteSlot(int sprite, float sx, float sy, int px_w, int px_h);
    int32_t ImageSlot(int image, int px_w, int px_h, bool filled = false);
    int32_t CutSlot(int image, const TcCut& cut);
    void IconQuad(int sprite, float drawn, float shown, float x, float y, const Vec4& tint, float angle, bool flip);
    void Turned(const Slot& slot, float x0, float y0, float x1, float y1, float x, float y, const Vec4& tint, float angle, bool flip);
    void Batch(HudTextureKind kind, size_t count);
    void Quad(float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, const Vec4& c, bool soft_edges = true);
    void Free4(const float p[4][2], const float uv[4][2], const Vec4 c[4]);
    void SlotQuad(const Slot& s, float x0, float y0, float x1, float y1, const Vec4& c, bool soft_edges = true);
    void Layout(const TcTextStyle& style, std::string_view utf8, float& width);
    void Lean(size_t first);

    const assets::TcUiAssets* ui_ = nullptr;
    float width_ = 0.0f, height_ = 0.0f, scale_ = 1.0f;

    HudDynamicTexture atlas_;
    bool full_ = false;
    std::vector<Shelf> shelves_;
    uint32_t shelf_top_ = 0u;
    std::vector<Slot> slots_;
    std::vector<GlyphSet> sets_;
    std::unordered_map<uint64_t, uint32_t> set_index_;
    std::unordered_map<uint64_t, int32_t> picture_index_;
    std::unordered_map<std::string, int> sprite_ids_;
    std::unordered_map<int, bool> of_enemy_; // symbols in the colour of the enemy (true) or of the squad
    bool colorblind_ = false;
    std::unordered_map<std::string, int> image_ids_;

    struct Tilt { bool on = false; float ox = 0.0f, oy = 0.0f, ex = 0.0f, ey = 0.0f, d = 1.0f, sx = 0.0f, cx = 1.0f, sy = 0.0f, cy = 1.0f, sz = 0.0f, cz = 1.0f; };
    Tilt tilt_;
    struct PenGlyph { int32_t glyph; uint8_t face; float x; };
    std::vector<PenGlyph> pen_;
    std::vector<ClipBox> clips_;
    std::vector<HudVertex> verts_;
    std::vector<HudDrawBatch> batches_;
};

} // namespace turncoat::render

#include "tc_canvas.h"

#include "../assets/tc_ui_assets.h"
#include "../core/tc_ui_cost.h"
#include "../core/on_all_cores.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <utility>

namespace turncoat::render {

namespace {

using assets::TcUiAssets;
using assets::TcUiFont;
using assets::TcUiGlyph;
using assets::TcUiImage;
using assets::TcUiQuad;
using assets::TcUiSprite;

constexpr float kWhite = 2.0f;     // middle of the white block in the corner of the texture
constexpr float kTurn = 6.28318530718f;

struct Bitmap {
    int w = 0, h = 0;
    std::vector<float> px;         // premultiplied rgba
    void Reset(int nw, int nh) { w = nw; h = nh; px.assign(static_cast<size_t>(w) * h * 4u, 0.0f); }
};

// Decoded source textures. Icon sheets are used again and again; pictures come and go.
struct SourceCache {
    const TcUiAssets* owner = nullptr;
    std::unordered_map<int, std::vector<uint8_t>> images;
    size_t bytes = 0u;

    const std::vector<uint8_t>* Get(const TcUiAssets& ui, int image) {
        if (owner != &ui || bytes > 48u * 1024u * 1024u) { images.clear(); bytes = 0u; owner = &ui; }
        const auto it = images.find(image);
        if (it != images.end()) return &it->second;
        std::vector<uint8_t> px;
        if (!ui.DecodeImage(image, px)) return nullptr;
        bytes += px.size();
        return &images.emplace(image, std::move(px)).first->second;
    }
};

SourceCache& Sources() {
    static thread_local SourceCache c;
    return c;
}

// Area of an outline's edge on every pixel it crosses; summed along a row this gives coverage.
void EdgeCoverage(std::vector<float>& acc, int stride, int h, float x0, float y0, float x1, float y1) {
    if (y0 == y1) return;
    float dir = 1.0f;
    if (y0 > y1) { std::swap(x0, x1); std::swap(y0, y1); dir = -1.0f; }
    const float dxdy = (x1 - x0) / (y1 - y0);
    float x = x0;
    if (y0 < 0.0f) { x -= y0 * dxdy; y0 = 0.0f; }
    const int y_end = std::min(h, static_cast<int>(std::ceil(y1)));
    for (int y = static_cast<int>(y0); y < y_end; ++y) {
        float* row = acc.data() + static_cast<size_t>(y) * stride;
        const float dy = std::min(static_cast<float>(y + 1), y1) - std::max(static_cast<float>(y), y0);
        const float xn = x + dxdy * dy;
        const float d = dy * dir;
        const float xa = std::max(0.0f, std::min(x, xn));
        const float xb = std::max(0.0f, std::max(x, xn));
        const int i0 = std::min(static_cast<int>(xa), stride - 2);
        const int i1 = std::min(static_cast<int>(std::ceil(xb)), stride - 1);
        if (i1 <= i0 + 1) {
            const float mid = 0.5f * (xa + xb) - static_cast<float>(i0);
            row[i0] += d - d * mid;
            row[i0 + 1] += d * mid;
        } else {
            const float s = 1.0f / (xb - xa);
            const float f0 = xa - static_cast<float>(i0);
            const float a0 = 0.5f * s * (1.0f - f0) * (1.0f - f0);
            const float f1 = xb - static_cast<float>(i1) + 1.0f;
            const float am = 0.5f * s * f1 * f1;
            row[i0] += d * a0;
            if (i1 == i0 + 2) {
                row[i0 + 1] += d * (1.0f - a0 - am);
            } else {
                const float a1 = s * (1.5f - f0);
                row[i0 + 1] += d * (a1 - a0);
                for (int i = i0 + 2; i < i1 - 1; ++i) row[i] += d * s;
                const float a2 = a1 + static_cast<float>(i1 - i0 - 3) * s;
                row[i1 - 1] += d * (1.0f - a2 - am);
            }
            row[i1] += d * am;
        }
        x = xn;
    }
}

// Coverage of a glyph with `pad` empty pixels around it.
void RasterGlyph(const TcUiFont& font, const TcUiGlyph& g, float px, int pad,
                 std::vector<float>& cov, int& w, int& h, int& ox, int& oy) {
    ox = static_cast<int>(std::floor(g.x0 * px)) - pad;
    oy = static_cast<int>(std::floor(g.y0 * px)) - pad;
    w = static_cast<int>(std::ceil(g.x1 * px)) + pad - ox;
    h = static_cast<int>(std::ceil(g.y1 * px)) + pad - oy;
    const int stride = w + 2;
    std::vector<float> acc(static_cast<size_t>(stride) * h, 0.0f);
    const float k = px / 20480.0f;
    for (uint32_t l = 0u; l < g.loop_count; ++l) {
        const uint32_t li = g.first_loop + l;
        const uint32_t begin = li == 0u ? 0u : font.loop_ends[li - 1u];
        const uint32_t end = font.loop_ends[li];
        if (end <= begin + 2u) continue;
        auto pt = [&](uint32_t i, float& x, float& y) {
            x = static_cast<float>(font.points[i * 2u]) * k - static_cast<float>(ox);
            y = static_cast<float>(font.points[i * 2u + 1u]) * k - static_cast<float>(oy);
        };
        float ax, ay;
        pt(end - 1u, ax, ay);
        for (uint32_t i = begin; i < end; ++i) {
            float bx, by;
            pt(i, bx, by);
            EdgeCoverage(acc, stride, h, ax, ay, bx, by);
            ax = bx; ay = by;
        }
    }
    cov.assign(static_cast<size_t>(w) * h, 0.0f);
    for (int y = 0; y < h; ++y) {
        float sum = 0.0f;
        for (int x = 0; x < w; ++x) {
            sum += acc[static_cast<size_t>(y) * stride + x];
            cov[static_cast<size_t>(y) * w + x] = std::min(1.0f, std::fabs(sum));
        }
    }
}

// Running mean over `size` pixels (fractions allowed) along rows or columns.
void BoxBlur(std::vector<float>& a, int w, int h, float size, bool rows) {
    const int n = rows ? w : h;
    const int lines = rows ? h : w;
    const int step = rows ? 1 : w;
    const float r = std::max(0.0f, (size - 1.0f) * 0.5f);
    const int ri = static_cast<int>(r);
    const float rf = r - static_cast<float>(ri);
    const float inv = 1.0f / (2.0f * r + 1.0f);
    std::vector<float> line(static_cast<size_t>(n));
    for (int l = 0; l < lines; ++l) {
        float* p = a.data() + (rows ? static_cast<size_t>(l) * w : static_cast<size_t>(l));
        for (int i = 0; i < n; ++i) line[static_cast<size_t>(i)] = p[static_cast<size_t>(i) * step];
        auto at = [&](int i) { return (i >= 0 && i < n) ? line[static_cast<size_t>(i)] : 0.0f; };
        float sum = 0.0f;
        for (int i = -ri; i <= ri; ++i) sum += at(i);
        for (int i = 0; i < n; ++i) {
            p[static_cast<size_t>(i) * step] = (sum + rf * (at(i - ri - 1) + at(i + ri + 1))) * inv;
            sum += at(i + ri + 1) - at(i - ri);
        }
    }
}

float Cubic(float x) {  // Catmull-Rom
    x = std::fabs(x);
    if (x < 1.0f) return (1.5f * x - 2.5f) * x * x + 1.0f;
    if (x < 2.0f) return ((-0.5f * x + 2.5f) * x - 4.0f) * x + 2.0f;
    return 0.0f;
}

// One axis of a resize: which source texels make up each target pixel, and how much of the
// pixel the piece covers.
struct Axis {
    int first = 0, count = 0;      // target pixels touched
    std::vector<int> start, taps;
    std::vector<float> weights;
    std::vector<float> cover;
    int max_taps = 0;

    // Target position p maps to texel a*p + b; texels outside [lo, hi) repeat the border.
    void Build(float from, float to, int size, float a, float b, int lo, int hi) {
        if (from > to) std::swap(from, to);
        first = std::max(0, static_cast<int>(std::floor(from)));
        const int last = std::min(size, static_cast<int>(std::ceil(to)));
        count = std::max(0, last - first);
        const float width = std::max(1.0f, std::fabs(a));
        const float reach = 2.0f * width;
        max_taps = static_cast<int>(std::ceil(reach * 2.0f)) + 2;
        start.resize(static_cast<size_t>(count));
        taps.resize(static_cast<size_t>(count));
        cover.resize(static_cast<size_t>(count));
        weights.assign(static_cast<size_t>(count) * max_taps, 0.0f);
        lo_ = lo; hi_ = hi;
        for (int i = 0; i < count; ++i) {
            const float p = static_cast<float>(first + i);
            cover[static_cast<size_t>(i)] = std::clamp(std::min(p + 1.0f, to) - std::max(p, from), 0.0f, 1.0f);
            const float c = a * std::clamp(p + 0.5f, from, to) + b - 0.5f;
            const int s = static_cast<int>(std::floor(c - reach)) + 1;
            float sum = 0.0f;
            int n = 0;
            float* w = weights.data() + static_cast<size_t>(i) * max_taps;
            for (int k = 0; k < max_taps; ++k) {
                const float d = (static_cast<float>(s + k) - c) / width;
                if (d > 2.0f) break;
                w[k] = Cubic(d);
                sum += w[k];
                n = k + 1;
            }
            for (int k = 0; k < n; ++k) w[k] /= sum;
            start[static_cast<size_t>(i)] = s;
            taps[static_cast<size_t>(i)] = n;
        }
    }
    int Texel(int i, int k) const { return std::clamp(start[static_cast<size_t>(i)] + k, lo_, hi_ - 1); }

private:
    int lo_ = 0, hi_ = 1;
};

void Over(float* d, float r, float g, float b, float a) { // premultiplied source
    const float k = 1.0f - a;
    d[0] = r + d[0] * k; d[1] = g + d[1] * k; d[2] = b + d[2] * k; d[3] = a + d[3] * k;
}

// Rows that do not ask each other anything. A big picture is wanted in the middle of a match, and on one core it would hold up the frame.
template <class Row>
void EachRow(int count, size_t samples, Row&& row) {
    const int parts = samples > 200000u ? std::min(8, count) : 1;
    OnAllCores(static_cast<size_t>(parts), [&](size_t p) {
        for (int r = count * static_cast<int>(p) / parts; r < count * (static_cast<int>(p) + 1) / parts; ++r) row(r);
    });
}

// Draws one piece of a symbol. (sx, sy) pixels per unit, (-ox, -oy) = origin inside the bitmap.
void DrawPiece(const TcUiAssets& ui, const TcUiQuad& q, float sx, float sy, float ox, float oy, Bitmap& bm) {
    const float A = q.m[0] * sx, B = q.m[1] * sy, C = q.m[2] * sx, D = q.m[3] * sy;
    const float X = q.m[4] * sx - ox, Y = q.m[5] * sy - oy;
    const bool upright = std::fabs(B) < 0.01f && std::fabs(C) < 0.01f;
    const bool lying = std::fabs(A) < 0.01f && std::fabs(D) < 0.01f;

    const std::vector<uint8_t>* tex = nullptr;
    int tw = 0;
    if (q.image >= 0) {
        tex = Sources().Get(ui, q.image);
        if (!tex) return;
        tw = ui.images[static_cast<size_t>(q.image)].w;
    }
    auto finish = [&](float* dst, float r, float g, float b, float a, float cover) {
        // Un-premultiply, apply the movie's color transform, lay over what is there.
        const float inv = a > 1.0e-4f ? 1.0f / a : 0.0f;
        r = std::clamp(r * inv * q.mul[0] + q.add[0], 0.0f, 1.0f);
        g = std::clamp(g * inv * q.mul[1] + q.add[1], 0.0f, 1.0f);
        b = std::clamp(b * inv * q.mul[2] + q.add[2], 0.0f, 1.0f);
        a = std::clamp(a * q.mul[3] + (a > 0.0f ? q.add[3] : 0.0f), 0.0f, 1.0f) * cover;
        Over(dst, r * a, g * a, b * a, a);
    };

    if (upright || lying) {
        // Upright: x runs along s, y along t. Lying: x along t, y along s.
        const float px = upright ? A : C, py = upright ? D : B;
        if (std::fabs(px) < 0.001f || std::fabs(py) < 0.001f) return;
        const float ux = (upright ? q.us : q.ut) / px, vx = (upright ? q.vs : q.vt) / px;
        const float uy = (upright ? q.ut : q.us) / py, vy = (upright ? q.vt : q.vs) / py;
        const bool straight = std::fabs(ux) >= std::fabs(vx); // texture rows run along x
        const float u_lo = std::min({q.u, q.u + q.us, q.u + q.ut, q.u + q.us + q.ut});
        const float u_hi = std::max({q.u, q.u + q.us, q.u + q.ut, q.u + q.us + q.ut});
        const float v_lo = std::min({q.v, q.v + q.vs, q.v + q.vt, q.v + q.vs + q.vt});
        const float v_hi = std::max({q.v, q.v + q.vs, q.v + q.vt, q.v + q.vs + q.vt});
        const int ul = static_cast<int>(std::floor(u_lo + 0.01f)), uh = std::max(ul + 1, static_cast<int>(std::ceil(u_hi - 0.01f)));
        const int vl = static_cast<int>(std::floor(v_lo + 0.01f)), vh = std::max(vl + 1, static_cast<int>(std::ceil(v_hi - 0.01f)));
        Axis ax, ay;
        if (straight) {
            ax.Build(X, X + px, bm.w, ux, q.u - ux * X, ul, uh);
            ay.Build(Y, Y + py, bm.h, vy, q.v - vy * Y, vl, vh);
        } else {
            ax.Build(X, X + px, bm.w, vx, q.v - vx * X, vl, vh);
            ay.Build(Y, Y + py, bm.h, uy, q.u - uy * Y, ul, uh);
        }
        if (ax.count <= 0 || ay.count <= 0) return;
        if (!tex) {
            for (int j = 0; j < ay.count; ++j) {
                for (int i = 0; i < ax.count; ++i) {
                    finish(bm.px.data() + (static_cast<size_t>(ay.first + j) * bm.w + ax.first + i) * 4u,
                           1.0f, 1.0f, 1.0f, 1.0f, ax.cover[static_cast<size_t>(i)] * ay.cover[static_cast<size_t>(j)]);
                }
            }
            return;
        }
        // Rows of the source that any target row needs, resized along x first.
        int lo = 1 << 30, hi = -(1 << 30);
        for (int j = 0; j < ay.count; ++j) {
            lo = std::min(lo, ay.Texel(j, 0));
            hi = std::max(hi, ay.Texel(j, ay.taps[static_cast<size_t>(j)] - 1));
        }
        const int rows = hi - lo + 1;
        std::vector<float> tmp(static_cast<size_t>(rows) * ax.count * 4u, 0.0f);
        EachRow(rows, static_cast<size_t>(rows) * ax.count * ax.max_taps, [&](int r) {
            for (int i = 0; i < ax.count; ++i) {
                float s[4] = {};
                const float* w = ax.weights.data() + static_cast<size_t>(i) * ax.max_taps;
                for (int k = 0; k < ax.taps[static_cast<size_t>(i)]; ++k) {
                    const int e = ax.Texel(i, k);
                    const int tu = straight ? e : lo + r, tv = straight ? lo + r : e;
                    const uint8_t* t = tex->data() + (static_cast<size_t>(tv) * tw + tu) * 4u;
                    const float a = static_cast<float>(t[3]) * w[k] * (1.0f / 255.0f);
                    s[0] += static_cast<float>(t[0]) * a; s[1] += static_cast<float>(t[1]) * a;
                    s[2] += static_cast<float>(t[2]) * a; s[3] += a;
                }
                float* o = tmp.data() + (static_cast<size_t>(r) * ax.count + i) * 4u;
                o[0] = s[0] / 255.0f; o[1] = s[1] / 255.0f; o[2] = s[2] / 255.0f; o[3] = s[3];
            }
        });
        EachRow(ay.count, static_cast<size_t>(ay.count) * ax.count * ay.max_taps, [&](int j) {
            const float* w = ay.weights.data() + static_cast<size_t>(j) * ay.max_taps;
            for (int i = 0; i < ax.count; ++i) {
                float s[4] = {};
                for (int k = 0; k < ay.taps[static_cast<size_t>(j)]; ++k) {
                    const float* t = tmp.data() + (static_cast<size_t>(ay.Texel(j, k) - lo) * ax.count + i) * 4u;
                    for (int c = 0; c < 4; ++c) s[c] += t[c] * w[k];
                }
                if (s[3] <= 0.001f) continue;
                finish(bm.px.data() + (static_cast<size_t>(ay.first + j) * bm.w + ax.first + i) * 4u,
                       s[0], s[1], s[2], std::min(1.0f, s[3]), ax.cover[static_cast<size_t>(i)] * ay.cover[static_cast<size_t>(j)]);
            }
        });
        return;
    }

    // Turned pieces: four samples per pixel straight through the inverse matrix.
    const float det = A * D - B * C;
    if (std::fabs(det) < 1.0e-6f) return;
    float bx0 = X, bx1 = X, by0 = Y, by1 = Y;
    for (int c = 1; c < 4; ++c) {
        const float s = (c & 1) ? 1.0f : 0.0f, t = (c & 2) ? 1.0f : 0.0f;
        bx0 = std::min(bx0, X + A * s + C * t); bx1 = std::max(bx1, X + A * s + C * t);
        by0 = std::min(by0, Y + B * s + D * t); by1 = std::max(by1, Y + B * s + D * t);
    }
    const int x0 = std::max(0, static_cast<int>(std::floor(bx0))), x1 = std::min(bm.w, static_cast<int>(std::ceil(bx1)));
    const int y0 = std::max(0, static_cast<int>(std::floor(by0))), y1 = std::min(bm.h, static_cast<int>(std::ceil(by1)));
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            float s4[4] = {};
            for (int n = 0; n < 4; ++n) {
                const float dx = static_cast<float>(x) + ((n & 1) ? 0.75f : 0.25f) - X;
                const float dy = static_cast<float>(y) + ((n & 2) ? 0.75f : 0.25f) - Y;
                const float s = (D * dx - C * dy) / det, t = (A * dy - B * dx) / det;
                if (s < 0.0f || s > 1.0f || t < 0.0f || t > 1.0f) continue;
                if (!tex) { for (float& v : s4) v += 0.25f; continue; }
                const float u = q.u + q.us * s + q.ut * t - 0.5f, v = q.v + q.vs * s + q.vt * t - 0.5f;
                const int th = ui.images[static_cast<size_t>(q.image)].h;
                const int iu = static_cast<int>(std::floor(u)), iv = static_cast<int>(std::floor(v));
                const float fu = u - static_cast<float>(iu), fv = v - static_cast<float>(iv);
                for (int k = 0; k < 4; ++k) {
                    const int tu = std::clamp(iu + (k & 1), 0, tw - 1), tv = std::clamp(iv + (k >> 1), 0, th - 1);
                    const float wt = ((k & 1) ? fu : 1.0f - fu) * ((k >> 1) ? fv : 1.0f - fv) * 0.25f;
                    const uint8_t* p = tex->data() + (static_cast<size_t>(tv) * tw + tu) * 4u;
                    const float a = static_cast<float>(p[3]) / 255.0f * wt;
                    for (int c = 0; c < 3; ++c) s4[c] += static_cast<float>(p[c]) / 255.0f * a;
                    s4[3] += a;
                }
            }
            if (s4[3] > 0.001f) finish(bm.px.data() + (static_cast<size_t>(y) * bm.w + x) * 4u, s4[0], s4[1], s4[2], s4[3], 1.0f);
        }
    }
}

void ToStraight(const Bitmap& bm, std::vector<uint8_t>& out) {
    const size_t n = static_cast<size_t>(bm.w) * bm.h;
    out.resize(n * 4u);
    EachRow(bm.h, n * 8u, [&](int y) {
        for (size_t i = static_cast<size_t>(y) * bm.w; i < (static_cast<size_t>(y) + 1u) * bm.w; ++i) {
            const float* p = bm.px.data() + i * 4u;
            const float a = std::clamp(p[3], 0.0f, 1.0f);
            const float inv = a > 1.0e-4f ? 255.0f / a : 0.0f;
            for (int c = 0; c < 3; ++c) out[i * 4u + c] = static_cast<uint8_t>(std::clamp(p[c] * inv + 0.5f, 0.0f, 255.0f));
            out[i * 4u + 3u] = static_cast<uint8_t>(a * 255.0f + 0.5f);
        }
    });
}

uint32_t NextCode(std::string_view s, size_t& i) {
    const uint8_t c = static_cast<uint8_t>(s[i++]);
    if (c < 0x80u) return c;
    uint32_t n = c >= 0xE0u ? 2u : 1u;
    uint32_t v = c >= 0xE0u ? (c & 0x0Fu) : (c & 0x1Fu);
    while (n-- > 0u && i < s.size() && (static_cast<uint8_t>(s[i]) & 0xC0u) == 0x80u) v = (v << 6) | (static_cast<uint8_t>(s[i++]) & 0x3Fu);
    return v;
}

} // namespace

void TcCanvas::SetAssets(const TcUiAssets* ui) {
    if (ui_ == ui) return;
    ui_ = ui;
    sprite_ids_.clear();
    of_enemy_.clear();
    image_ids_.clear();
    atlas_.w = 0u;
}

void TcCanvas::BeginFrame(float width, float height) {
    width_ = width;
    height_ = height;
    scale_ = std::max(0.35f, std::min(height / 720.0f, width / 1280.0f));
    const uint32_t want_w = height > 1700.0f ? 4096u : 2048u;
    const uint32_t want_h = height > 1500.0f ? 4096u : 2048u;
    if (ui_ && (atlas_.w != want_w || atlas_.h != want_h)) {
        atlas_.Resize(want_w, want_h);
        full_ = true;
    }
    if (const bool now = TcColorblindOn(); now != colorblind_) { // the symbols are kept in colour
        colorblind_ = now;
        full_ = true;
    }
    if (full_) ResetAtlas();
    clips_.clear();
    tilt_.on = false;
    ClearGeometry();
}

void TcCanvas::SetTilt(float origin_x, float origin_y, float eye_x, float eye_y, float eye_dist, float xrot, float yrot) {
    tilt_ = {true, origin_x, origin_y, eye_x, eye_y, std::max(1.0f, eye_dist),
             std::sin(deg_to_rad(xrot)), std::cos(deg_to_rad(xrot)), std::sin(deg_to_rad(yrot)), std::cos(deg_to_rad(yrot))};
}

void TcCanvas::SetTurn(float x, float y, float degrees) {
    tilt_ = {};
    tilt_.on = true;
    tilt_.ox = tilt_.ex = x;
    tilt_.oy = tilt_.ey = y;
    tilt_.sz = std::sin(deg_to_rad(degrees));
    tilt_.cz = std::cos(deg_to_rad(degrees));
}

void TcCanvas::Lean(size_t first) {
    if (!tilt_.on) return;
    for (size_t i = first; i < verts_.size(); ++i) {
        HudVertex& v = verts_[i];
        const float x0 = v.x - tilt_.ox, y0 = v.y - tilt_.oy;
        const float x = x0 * tilt_.cz - y0 * tilt_.sz, y = x0 * tilt_.sz + y0 * tilt_.cz;
        const float z1 = -x * tilt_.sy;
        const float z = y * tilt_.sx + z1 * tilt_.cx;
        const float k = tilt_.d / std::max(1.0f, tilt_.d + z);
        v.x = tilt_.ex + (tilt_.ox + x * tilt_.cy - tilt_.ex) * k;
        v.y = tilt_.ey + (tilt_.oy + y * tilt_.cx - z1 * tilt_.sx - tilt_.ey) * k;
    }
}

void TcCanvas::ResetAtlas() {
    full_ = false;
    if (TcUiCost::On()) std::printf("[HudTiming] texture %ux%u emptied, %zu pictures and glyphs\n", atlas_.w, atlas_.h, slots_.size());
    std::fill(atlas_.rgba.begin(), atlas_.rgba.end(), static_cast<uint8_t>(0u));
    atlas_.Touch(0u, 0u, atlas_.w, atlas_.h);
    for (uint32_t y = 0u; y < 4u && y < atlas_.h; ++y) std::memset(atlas_.rgba.data() + static_cast<size_t>(y) * atlas_.w * 4u, 255, 16u);
    shelves_.clear();
    shelves_.push_back({0u, 6u, 6u});
    shelf_top_ = 6u;
    slots_.clear();
    sets_.clear();
    set_index_.clear();
    picture_index_.clear();
}

bool TcCanvas::Alloc(uint32_t w, uint32_t h, uint16_t& x, uint16_t& y) {
    w += 2u;
    h += 2u;
    Shelf* best = nullptr;
    for (Shelf& s : shelves_) {
        if (s.h < h || s.h > h + h / 3u + 4u || s.x + w > atlas_.w) continue;
        if (!best || s.h < best->h) best = &s;
    }
    if (!best) {
        const uint32_t sh = (h + 3u) & ~3u;
        if (shelf_top_ + sh > atlas_.h || w > atlas_.w) { full_ = true; return false; }
        shelves_.push_back({shelf_top_, sh, 0u});
        shelf_top_ += sh;
        best = &shelves_.back();
    }
    x = static_cast<uint16_t>(best->x + 1u);
    y = static_cast<uint16_t>(best->y + 1u);
    best->x += w;
    return true;
}

int32_t TcCanvas::AddSlot(const std::vector<uint8_t>& rgba, uint32_t w, uint32_t h, int ox, int oy) {
    Slot s;
    s.ox = static_cast<int16_t>(ox);
    s.oy = static_cast<int16_t>(oy);
    s.w = static_cast<uint16_t>(w);
    s.h = static_cast<uint16_t>(h);
    if (w == 0u || h == 0u || !Alloc(w, h, s.x, s.y)) return -1;
    for (uint32_t y = 0u; y < h; ++y) {
        std::memcpy(atlas_.rgba.data() + (static_cast<size_t>(s.y + y) * atlas_.w + s.x) * 4u, rgba.data() + static_cast<size_t>(y) * w * 4u, w * 4u);
    }
    atlas_.Touch(s.x, s.y, s.x + w, s.y + h);
    slots_.push_back(s);
    return static_cast<int32_t>(slots_.size() - 1u);
}

uint32_t TcCanvas::FindGlyphSet(TcFace face, float px, float blur, float strength) {
    const uint32_t pq = static_cast<uint32_t>(px * 4.0f + 0.5f);
    const uint32_t bq = static_cast<uint32_t>(blur * 4.0f + 0.5f);
    const uint32_t sq = blur > 0.0f ? static_cast<uint32_t>(strength * 16.0f + 0.5f) : 0u;
    const uint64_t key = (static_cast<uint64_t>(face) << 60) | (static_cast<uint64_t>(pq & 0xFFFFu) << 32) | ((bq & 0xFFFu) << 12) | (sq & 0xFFFu);
    if (const auto it = set_index_.find(key); it != set_index_.end()) return it->second;
    GlyphSet s;
    s.face = static_cast<uint8_t>(face);
    s.px = static_cast<float>(pq) * 0.25f;
    s.blur = static_cast<float>(bq) * 0.25f;
    s.strength = static_cast<float>(sq) / 16.0f;
    s.slots.assign(ui_->fonts[s.face].glyphs.size(), -2);
    sets_.push_back(std::move(s));
    const uint32_t id = static_cast<uint32_t>(sets_.size() - 1u);
    set_index_[key] = id;
    return id;
}

const TcCanvas::Slot* TcCanvas::Glyph(uint32_t set, uint32_t glyph) {
    int32_t& id = sets_[set].slots[glyph];
    if (id == -2) {
        const GlyphSet& gs = sets_[set];
        const TcUiFont& font = ui_->fonts[gs.face];
        const TcUiGlyph& g = font.glyphs[glyph];
        id = -1;
        if (g.loop_count > 0u && gs.px >= 1.0f) {
            std::vector<float> cov;
            int w = 0, h = 0, ox = 0, oy = 0;
            const int pad = gs.blur > 0.0f ? static_cast<int>(std::ceil(gs.blur * 0.5f)) + 1 : 0;
            RasterGlyph(font, g, gs.px, pad, cov, w, h, ox, oy);
            if (gs.blur > 0.0f) {
                // Two passes of half the width come close to the soft glow of the original.
                for (int pass = 0; pass < 2; ++pass) {
                    BoxBlur(cov, w, h, std::max(1.0f, gs.blur * 0.5f), true);
                    BoxBlur(cov, w, h, std::max(1.0f, gs.blur * 0.5f), false);
                }
                for (float& c : cov) c = std::min(1.0f, c * gs.strength);
            }
            std::vector<uint8_t> px(static_cast<size_t>(w) * h * 4u, 255u);
            for (size_t i = 0u; i < cov.size(); ++i) px[i * 4u + 3u] = static_cast<uint8_t>(cov[i] * 255.0f + 0.5f);
            id = AddSlot(px, static_cast<uint32_t>(w), static_cast<uint32_t>(h), ox, oy);
        }
    }
    return id >= 0 ? &slots_[static_cast<size_t>(id)] : nullptr;
}

static void InSideColor(std::vector<uint8_t>& rgba, bool enemy) {
    for (size_t i = 0u; i + 3u < rgba.size(); i += 4u) {
        const Vec4 usual{rgba[i] / 255.0f, rgba[i + 1u] / 255.0f, rgba[i + 2u] / 255.0f, 1.0f};
        const Vec4 c = enemy ? TcEnemyTint(usual) : TcSquadTint(usual);
        rgba[i] = static_cast<uint8_t>(c.x * 255.0f + 0.5f);
        rgba[i + 1u] = static_cast<uint8_t>(c.y * 255.0f + 0.5f);
        rgba[i + 2u] = static_cast<uint8_t>(c.z * 255.0f + 0.5f);
    }
}

int32_t TcCanvas::SpriteSlot(int sprite, float sx, float sy, int px_w, int px_h) {
    const uint64_t key = (1ull << 63) | (static_cast<uint64_t>(sprite) << 40) |
                         (static_cast<uint64_t>(std::lround(sx * 256.0f) & 0xFFFFF) << 20) | static_cast<uint64_t>(std::lround(sy * 256.0f) & 0xFFFFF);
    if (const auto it = picture_index_.find(key); it != picture_index_.end()) return it->second;
    const TcUiSprite& sp = ui_->sprites[static_cast<size_t>(sprite)];
    const int ox = static_cast<int>(std::floor(sp.x0 * sx + 0.01f));
    const int oy = static_cast<int>(std::floor(sp.y0 * sy + 0.01f));
    const int w = px_w > 0 ? px_w : std::max(1, static_cast<int>(std::ceil(sp.x1 * sx - 0.01f)) - ox);
    const int h = px_h > 0 ? px_h : std::max(1, static_cast<int>(std::ceil(sp.y1 * sy - 0.01f)) - oy);
    int32_t id = -1;
    if (w <= 1500 && h <= 1500) {
        Bitmap bm;
        bm.Reset(w, h);
        for (uint32_t i = 0u; i < sp.count; ++i) {
            DrawPiece(*ui_, ui_->quads[sp.first + i], sx, sy, static_cast<float>(ox), static_cast<float>(oy), bm);
        }
        std::vector<uint8_t> px;
        ToStraight(bm, px);
        if (const auto side = of_enemy_.find(sprite); colorblind_ && side != of_enemy_.end()) InSideColor(px, side->second);
        id = AddSlot(px, static_cast<uint32_t>(w), static_cast<uint32_t>(h), ox, oy);
        if (id < 0 && full_) return -1; // try again when the texture has been emptied
    }
    picture_index_[key] = id;
    return id;
}

int32_t TcCanvas::ImageSlot(int image, int px_w, int px_h, bool filled) {
    const uint64_t key = (static_cast<uint64_t>(filled) << 62) | (static_cast<uint64_t>(image) << 40) | (static_cast<uint64_t>(px_w & 0xFFFF) << 20) | static_cast<uint64_t>(px_h & 0xFFFF);
    if (const auto it = picture_index_.find(key); it != picture_index_.end()) return it->second;
    const TcUiImage& im = ui_->images[static_cast<size_t>(image)];
    TcUiQuad q;
    q.image = image;
    q.us = static_cast<float>(im.w);
    q.vt = static_cast<float>(im.h);
    q.m[0] = static_cast<float>(px_w);
    q.m[3] = static_cast<float>(px_h);
    Bitmap bm;
    bm.Reset(px_w, px_h);
    DrawPiece(*ui_, q, 1.0f, 1.0f, 0.0f, 0.0f, bm);
    std::vector<uint8_t> px;
    ToStraight(bm, px);
    if (filled) for (size_t i = 0u; i < px.size(); ++i) if (i % 4u != 3u) px[i] = 255u;
    const int32_t id = AddSlot(px, static_cast<uint32_t>(px_w), static_cast<uint32_t>(px_h), 0, 0);
    if (id < 0 && full_) return -1;
    picture_index_[key] = id;
    return id;
}

int32_t TcCanvas::CutSlot(int image, const TcCut& cut) {
    const uint64_t key = (3ull << 62) | (static_cast<uint64_t>(image) << 40) | (static_cast<uint64_t>(cut.x0) << 20) | static_cast<uint64_t>(cut.y0);
    if (const auto it = picture_index_.find(key); it != picture_index_.end()) return it->second;
    const int w = cut.x1 - cut.x0, h = cut.y1 - cut.y0;
    TcUiQuad q;
    q.image = image;
    q.u = static_cast<float>(cut.x0);
    q.v = static_cast<float>(cut.y0);
    q.us = q.m[0] = static_cast<float>(w);
    q.vt = q.m[3] = static_cast<float>(h);
    Bitmap bm;
    bm.Reset(w, h);
    DrawPiece(*ui_, q, 1.0f, 1.0f, 0.0f, 0.0f, bm);
    std::vector<uint8_t> px;
    ToStraight(bm, px);
    if (colorblind_) { // orange ones are the enemy's, green ones the squad's
        float r = 0.0f, g = 0.0f, b = 0.0f;
        for (size_t i = 0u; i + 3u < px.size(); i += 4u) {
            const float a = px[i + 3u];
            r += a * px[i];
            g += a * px[i + 1u];
            b += a * px[i + 2u];
        }
        if (r > 1.1f * g && r > 1.25f * b) InSideColor(px, true);
        else if (g > 1.08f * r && g > 1.2f * b) InSideColor(px, false);
    }
    const int32_t id = AddSlot(px, static_cast<uint32_t>(w), static_cast<uint32_t>(h), 0, 0);
    if (id < 0 && full_) return -1;
    picture_index_[key] = id;
    return id;
}

int TcCanvas::SpriteId(const char* name) {
    if (!ui_) return -1;
    const auto it = sprite_ids_.find(name);
    if (it != sprite_ids_.end()) return it->second;
    const int id = ui_->FindSprite(name);
    const std::string_view n = name;
    const bool enemy = n.find("/enemy") != n.npos || n == "hudprogress/#25" || n == "hudprogress/#36";
    if (id >= 0 && (enemy || n.find("/squad") != n.npos || n.find("small/kit") != n.npos || n.find("small/dead") != n.npos)) of_enemy_[id] = enemy; // those small ones are green
    return sprite_ids_[name] = id;
}

int TcCanvas::ImageId(std::string_view name) {
    if (!ui_) return -1;
    std::string key(name);
    const auto it = image_ids_.find(key);
    if (it != image_ids_.end()) return it->second;
    const int id = ui_->FindImage(name);
    if (id >= 0 || image_ids_.size() < 4096u) image_ids_.emplace(std::move(key), id); // a server may send any names
    return id;
}

void TcCanvas::Batch(HudTextureKind kind, size_t count) {
    if (!batches_.empty() && batches_.back().texture == kind) {
        batches_.back().vertex_count += static_cast<uint32_t>(count);
    } else {
        batches_.push_back({kind, static_cast<uint32_t>(verts_.size()), static_cast<uint32_t>(count)});
    }
}

void TcCanvas::Quad(float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, const Vec4& c, bool soft_edges) {
    if (x1 <= x0 || y1 <= y0 || c.w <= 0.002f) return;
    if (!clips_.empty()) {
        const ClipBox& k = clips_.back();
        if (x1 <= k.x0 || x0 >= k.x1 || y1 <= k.y0 || y0 >= k.y1) return;
        const float iu = (u1 - u0) / (x1 - x0), iv = (v1 - v0) / (y1 - y0);
        if (x0 < k.x0) { u0 += (k.x0 - x0) * iu; x0 = k.x0; }
        if (x1 > k.x1) { u1 -= (x1 - k.x1) * iu; x1 = k.x1; }
        if (y0 < k.y0) { v0 += (k.y0 - y0) * iv; y0 = k.y0; }
        if (y1 > k.y1) { v1 -= (y1 - k.y1) * iv; y1 = k.y1; }
    }
    const float iw = 1.0f / static_cast<float>(atlas_.w), ih = 1.0f / static_cast<float>(atlas_.h);
    if (tilt_.on && soft_edges && x1 - x0 > 2.0f && y1 - y0 > 2.0f) {
        // A leaning edge crosses the pixels at a slant: fade it out over one pixel.
        const float du = (u1 - u0) / (x1 - x0) * 0.5f, dv = (v1 - v0) / (y1 - y0) * 0.5f;
        const float xs[4] = {x0 - 0.5f, x0 + 0.5f, x1 - 0.5f, x1 + 0.5f}, ys[4] = {y0 - 0.5f, y0 + 0.5f, y1 - 0.5f, y1 + 0.5f};
        const float us[4] = {u0, u0 + du, u1 - du, u1}, vs[4] = {v0, v0 + dv, v1 - dv, v1};
        const size_t first = verts_.size();
        Batch(HudTextureKind::TcAtlas, 54u);
        for (int j = 0; j < 3; ++j) {
            for (int i = 0; i < 3; ++i) {
                HudVertex q[4];
                for (int n = 0; n < 4; ++n) {
                    const int xi = i + ((n == 1 || n == 2) ? 1 : 0), yi = j + (n >= 2 ? 1 : 0);
                    const bool rim = xi == 0 || xi == 3 || yi == 0 || yi == 3;
                    q[n] = {xs[xi], ys[yi], us[xi] * iw, vs[yi] * ih, c.x, c.y, c.z, rim ? 0.0f : c.w};
                }
                // The corner cells are split so that their outer corner stays clear
                const bool flip = (i == 0) != (j == 0) && i != 1 && j != 1;
                const HudVertex six[6] = {q[0], q[1], flip ? q[3] : q[2], flip ? q[1] : q[0], q[2], q[3]};
                verts_.insert(verts_.end(), six, six + 6);
            }
        }
        Lean(first);
        return;
    }
    Batch(HudTextureKind::TcAtlas, 6u);
    const HudVertex a{x0, y0, u0 * iw, v0 * ih, c.x, c.y, c.z, c.w}, b{x1, y0, u1 * iw, v0 * ih, c.x, c.y, c.z, c.w};
    const HudVertex d{x1, y1, u1 * iw, v1 * ih, c.x, c.y, c.z, c.w}, e{x0, y1, u0 * iw, v1 * ih, c.x, c.y, c.z, c.w};
    const HudVertex six[6] = {a, b, d, a, d, e};
    verts_.insert(verts_.end(), six, six + 6);
    Lean(verts_.size() - 6u);
}

void TcCanvas::Free4(const float p[4][2], const float uv[4][2], const Vec4 c[4]) {
    if (!clips_.empty()) {
        const ClipBox& k = clips_.back();
        const float x0 = std::min({p[0][0], p[1][0], p[2][0], p[3][0]}), x1 = std::max({p[0][0], p[1][0], p[2][0], p[3][0]});
        const float y0 = std::min({p[0][1], p[1][1], p[2][1], p[3][1]}), y1 = std::max({p[0][1], p[1][1], p[2][1], p[3][1]});
        if (x1 <= k.x0 || x0 >= k.x1 || y1 <= k.y0 || y0 >= k.y1) return;
    }
    Batch(HudTextureKind::TcAtlas, 6u);
    const float iw = 1.0f / static_cast<float>(atlas_.w), ih = 1.0f / static_cast<float>(atlas_.h);
    static constexpr int kOrder[6] = {0, 1, 2, 0, 2, 3};
    for (const int i : kOrder) {
        verts_.push_back({p[i][0], p[i][1], uv[i][0] * iw, uv[i][1] * ih, c[i].x, c[i].y, c[i].z, c[i].w});
    }
    Lean(verts_.size() - 6u);
}

void TcCanvas::SlotQuad(const Slot& s, float x0, float y0, float x1, float y1, const Vec4& c, bool soft_edges) {
    Quad(x0, y0, x1, y1, s.x, s.y, static_cast<float>(s.x + s.w), static_cast<float>(s.y + s.h), c, soft_edges);
}

void TcCanvas::Rect(float x, float y, float w, float h, const Vec4& c) {
    // Whole pixels, and never thinner than one.
    const float x0 = std::round(x), y0 = std::round(y);
    const float x1 = std::max(x0 + (w > 0.0f ? 1.0f : 0.0f), std::round(x + w)), y1 = std::max(y0 + (h > 0.0f ? 1.0f : 0.0f), std::round(y + h));
    Quad(x0, y0, x1, y1, kWhite, kWhite, kWhite, kWhite, c);
}

void TcCanvas::GradientV(float x, float y, float w, float h, const Vec4& top, const Vec4& bottom) {
    float x0 = std::round(x), y0 = std::round(y), x1 = std::round(x + w), y1 = std::round(y + h);
    if (x1 <= x0 || y1 <= y0) return;
    Vec4 a = top, b = bottom;
    if (!clips_.empty()) {
        const ClipBox& k = clips_.back();
        const float cy0 = std::max(y0, k.y0), cy1 = std::min(y1, k.y1);
        x0 = std::max(x0, k.x0); x1 = std::min(x1, k.x1);
        if (x1 <= x0 || cy1 <= cy0) return;
        const float t0 = (cy0 - y0) / (y1 - y0), t1 = (cy1 - y0) / (y1 - y0);
        a = top + (bottom - top) * t0;
        b = top + (bottom - top) * t1;
        y0 = cy0; y1 = cy1;
    }
    const float p[4][2] = {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}};
    const float uv[4][2] = {{kWhite, kWhite}, {kWhite, kWhite}, {kWhite, kWhite}, {kWhite, kWhite}};
    const Vec4 c[4] = {a, a, b, b};
    Free4(p, uv, c);
}

void TcCanvas::GradientH(float x, float y, float w, float h, const Vec4& left, const Vec4& right) {
    float x0 = std::round(x), y0 = std::round(y), x1 = std::round(x + w), y1 = std::round(y + h);
    if (x1 <= x0 || y1 <= y0) return;
    Vec4 a = left, b = right;
    if (!clips_.empty()) {
        const ClipBox& k = clips_.back();
        const float cx0 = std::max(x0, k.x0), cx1 = std::min(x1, k.x1);
        y0 = std::max(y0, k.y0); y1 = std::min(y1, k.y1);
        if (y1 <= y0 || cx1 <= cx0) return;
        const float t0 = (cx0 - x0) / (x1 - x0), t1 = (cx1 - x0) / (x1 - x0);
        a = left + (right - left) * t0;
        b = left + (right - left) * t1;
        x0 = cx0; x1 = cx1;
    }
    const float p[4][2] = {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}};
    const float uv[4][2] = {{kWhite, kWhite}, {kWhite, kWhite}, {kWhite, kWhite}, {kWhite, kWhite}};
    const Vec4 c[4] = {a, b, b, a};
    Free4(p, uv, c);
}

void TcCanvas::Outline(float x, float y, float w, float h, float t, const Vec4& c) {
    t = std::max(1.0f, std::round(t));
    const float x0 = std::round(x), y0 = std::round(y), x1 = std::round(x + w), y1 = std::round(y + h);
    Rect(x0, y0, x1 - x0, t, c);
    Rect(x0, y1 - t, x1 - x0, t, c);
    Rect(x0, y0 + t, t, y1 - y0 - 2.0f * t, c);
    Rect(x1 - t, y0 + t, t, y1 - y0 - 2.0f * t, c);
}

void TcCanvas::Line(float x0, float y0, float x1, float y1, float t, const Vec4& c) {
    const float dx = x1 - x0, dy = y1 - y0;
    const float len = std::sqrt(dx * dx + dy * dy);
    if (len < 0.01f || c.w <= 0.002f) return;
    const float nx = -dy / len, ny = dx / len;
    const float half = std::max(0.5f, t * 0.5f);
    const float uv[4][2] = {{kWhite, kWhite}, {kWhite, kWhite}, {kWhite, kWhite}, {kWhite, kWhite}};
    const Vec4 clear{c.x, c.y, c.z, 0.0f};
    // Solid core with a soft pixel on both sides.
    const float in = std::max(0.0f, half - 0.5f), out = half + 0.5f;
    auto band = [&](float a, float b, const Vec4& ca, const Vec4& cb) {
        const float p[4][2] = {{x0 + nx * a, y0 + ny * a}, {x1 + nx * a, y1 + ny * a}, {x1 + nx * b, y1 + ny * b}, {x0 + nx * b, y0 + ny * b}};
        const Vec4 col[4] = {ca, ca, cb, cb};
        Free4(p, uv, col);
    };
    if (in > 0.0f) band(-in, in, c, c);
    band(in, out, c, clear);
    band(-out, -in, clear, c);
}

void TcCanvas::Triangle(float x0, float y0, float x1, float y1, float x2, float y2, const Vec4& c) {
    const float p[4][2] = {{x0, y0}, {x1, y1}, {x2, y2}, {x2, y2}};
    const float uv[4][2] = {{kWhite, kWhite}, {kWhite, kWhite}, {kWhite, kWhite}, {kWhite, kWhite}};
    const Vec4 col[4] = {c, c, c, c};
    Free4(p, uv, col);
}

void TcCanvas::Ring(float cx, float cy, float r_in, float r_out, float from, float to, const Vec4& c) {
    if (to <= from || c.w <= 0.002f || r_out <= 0.0f) return;
    const float uv[4][2] = {{kWhite, kWhite}, {kWhite, kWhite}, {kWhite, kWhite}, {kWhite, kWhite}};
    const Vec4 clear{c.x, c.y, c.z, 0.0f};
    const int n = std::max(1, static_cast<int>(std::ceil((to - from) * std::clamp(r_out * 1.6f, 16.0f, 128.0f))));
    auto band = [&](float a, float b, const Vec4& ca, const Vec4& cb) {
        if (b <= a) return;
        for (int i = 0; i < n; ++i) {
            const float t0 = (from + (to - from) * static_cast<float>(i) / static_cast<float>(n)) * kTurn;
            const float t1 = (from + (to - from) * static_cast<float>(i + 1) / static_cast<float>(n)) * kTurn;
            const float s0 = std::sin(t0), k0 = -std::cos(t0), s1 = std::sin(t1), k1 = -std::cos(t1);
            const float p[4][2] = {{cx + s0 * a, cy + k0 * a}, {cx + s0 * b, cy + k0 * b}, {cx + s1 * b, cy + k1 * b}, {cx + s1 * a, cy + k1 * a}};
            const Vec4 col[4] = {ca, cb, cb, ca};
            Free4(p, uv, col);
        }
    };
    const float in = r_in > 0.0f ? r_in + 0.5f : 0.0f;
    if (r_in > 0.0f) band(std::max(0.0f, r_in - 0.5f), in, clear, c);
    band(in, r_out - 0.5f, c, c);
    band(std::max(in, r_out - 0.5f), r_out + 0.5f, c, clear);
}

void TcCanvas::Disc(float cx, float cy, float r, const Vec4& c) { Ring(cx, cy, 0.0f, r, 0.0f, 1.0f, c); }

void TcCanvas::Band(const Vec2* in, const Vec2* out, int n, const Vec4& c_in, const Vec4& c_out) {
    if (c_in.w <= 0.002f && c_out.w <= 0.002f) return;
    const float uv[4][2] = {{kWhite, kWhite}, {kWhite, kWhite}, {kWhite, kWhite}, {kWhite, kWhite}};
    const Vec4 col[4] = {c_in, c_out, c_out, c_in};
    for (int i = 0; i < n; ++i) {
        const float p[4][2] = {{in[i].x, in[i].y}, {out[i].x, out[i].y}, {out[i + 1].x, out[i + 1].y}, {in[i + 1].x, in[i + 1].y}};
        Free4(p, uv, col);
    }
}

void TcCanvas::Layout(const TcTextStyle& style, std::string_view s, float& width) {
    pen_.clear();
    width = 0.0f;
    if (!ui_) return;
    // The two HUD faces hold figures only; letters come from the menu face of the same weight.
    const uint8_t face = static_cast<uint8_t>(style.face);
    const uint8_t spare = face < 2u ? static_cast<uint8_t>(face + 2u) : face;
    const TcUiFont& f0 = ui_->fonts[face];
    const TcUiFont& f1 = ui_->fonts[spare];
    float x = 0.0f;
    uint32_t prev = 0u;
    for (size_t i = 0u; i < s.size();) {
        const uint32_t c = NextCode(s, i);
        const TcUiFont* f = &f0;
        uint8_t used = face;
        int g = f0.Find(c);
        if (g < 0 && spare != face) { f = &f1; used = spare; g = f1.Find(c); }
        if (g < 0) continue;
        if (prev != 0u) x += f->Kerning(prev, c) * style.size;
        pen_.push_back({g, used, x});
        x += f->glyphs[static_cast<size_t>(g)].advance * style.size + style.spacing;
        prev = c;
    }
    width = pen_.empty() ? 0.0f : x - style.spacing;
}

float TcCanvas::TextWidth(const TcTextStyle& style, std::string_view s) {
    float w = 0.0f;
    Layout(style, s, w);
    return w;
}

float TcCanvas::Text(float x, float baseline, const TcTextStyle& style, std::string_view s, int align) {
    float w = 0.0f;
    Layout(style, s, w);
    if (pen_.empty() || style.color.w <= 0.002f) return w;
    if (align == 1) x -= w * 0.5f;
    else if (align == 2) x -= w;
    // Leaned text does not land on whole pixels: letters twice as fine keep it sharp.
    const bool fine = tilt_.on && style.size < 96.0f;
    const float by = tilt_.on ? baseline : std::round(baseline);
    auto pass = [&](float blur, float strength, const Vec4& c) {
        uint32_t set[4] = {~0u, ~0u, ~0u, ~0u};
        const float k = fine && blur <= 0.0f ? 0.5f : 1.0f;
        for (const PenGlyph& p : pen_) {
            if (set[p.face] == ~0u) set[p.face] = FindGlyphSet(static_cast<TcFace>(p.face), style.size / k, blur, strength);
            const Slot* slot = Glyph(set[p.face], static_cast<uint32_t>(p.glyph));
            if (!slot) continue;
            const float at = tilt_.on ? x + p.x : std::round(x + p.x);
            const float px = at + static_cast<float>(slot->ox) * k, py = by + static_cast<float>(slot->oy) * k;
            SlotQuad(*slot, px, py, px + static_cast<float>(slot->w) * k, py + static_cast<float>(slot->h) * k, c, false);
        }
    };
    if (style.glow.strength > 0.0f && style.glow.color.w > 0.002f) pass(style.glow.blur * scale_, style.glow.strength, style.glow.color);
    if (style.outline.strength > 0.0f && style.outline.color.w > 0.002f) pass(style.outline.blur * scale_, style.outline.strength, style.outline.color);
    pass(0.0f, 0.0f, style.color);
    return w;
}

void TcCanvas::Picture(int image, float x, float y, float w, float h, const Vec4& tint) {
    if (!ui_ || image < 0 || w < 1.0f || h < 1.0f || tint.w <= 0.002f) return;
    if (!clips_.empty()) {
        const ClipBox& k = clips_.back();
        if (x + w <= k.x0 || x >= k.x1 || y + h <= k.y0 || y >= k.y1) return;
    }
    const float x0 = std::round(x), y0 = std::round(y), x1 = std::round(x + w), y1 = std::round(y + h);
    const int pw = std::clamp(static_cast<int>(x1 - x0), 1, 1536), ph = std::clamp(static_cast<int>(y1 - y0), 1, 1536);
    const int32_t id = ImageSlot(image, pw, ph);
    if (id >= 0) SlotQuad(slots_[static_cast<size_t>(id)], x0, y0, x1, y1, tint);
}

void TcCanvas::Cut(int image, const TcCut& cut, float x, float y, float zoom, const Vec4& tint, float angle) {
    if (!ui_ || image < 0 || zoom <= 0.01f || tint.w <= 0.002f || cut.x1 <= cut.x0 || cut.y1 <= cut.y0) return;
    const int32_t id = CutSlot(image, cut);
    if (id < 0) return;
    const float k = scale_ * zoom, w = static_cast<float>(cut.x1 - cut.x0) * k, h = static_cast<float>(cut.y1 - cut.y0) * k;
    if (angle == 0.0f && !tilt_.on && std::fabs(k - 1.0f) < 0.02f) { // as it is, pixel for pixel
        x = std::round(x - w * 0.5f) + w * 0.5f;
        y = std::round(y - h * 0.5f) + h * 0.5f;
    }
    Turned(slots_[static_cast<size_t>(id)], w * -0.5f, h * -0.5f, w * 0.5f, h * 0.5f, x, y, tint, angle, false);
}

void TcCanvas::Icon(int sprite, float x, float y, float zoom, const Vec4& tint, float angle, bool flip) {
    if (!ui_ || sprite < 0 || zoom <= 0.01f || tint.w <= 0.002f) return;
    // Turned and leaned icons are kept twice as fine, like leaned text.
    const TcUiSprite& sp = ui_->sprites[static_cast<size_t>(sprite)];
    const bool fine = (angle != 0.0f || tilt_.on) && (sp.x1 - sp.x0) * scale_ * zoom < 200.0f;
    const float k = fine ? 0.5f : 1.0f;
    // Sizes in steps of 1/16 so that something growing smoothly does not fill the texture.
    IconQuad(sprite, std::max(1.0f, std::round(scale_ * zoom / k * 16.0f)) / 16.0f, k, x, y, tint, angle, flip);
}

void TcCanvas::Pulse(int sprite, float x, float y, float zoom, const Vec4& tint, float angle) {
    if (!ui_ || sprite < 0 || zoom <= 0.01f || tint.w <= 0.002f) return;
    const float want = scale_ * zoom;
    float s = 0.25f;
    while (s < want && s < 6.0f) s *= 1.5f;
    IconQuad(sprite, s, want / s, x, y, tint, angle, false);
}

// The symbol as kept at `drawn` pixels per unit, shown `k` times as large.
void TcCanvas::IconQuad(int sprite, float drawn, float k, float x, float y, const Vec4& tint, float angle, bool flip) {
    const int32_t id = SpriteSlot(sprite, drawn, drawn, 0, 0);
    if (id < 0) return;
    const Slot& slot = slots_[static_cast<size_t>(id)];
    const float x0 = static_cast<float>(slot.ox) * k, y0 = static_cast<float>(slot.oy) * k;
    Turned(slot, x0, y0, x0 + static_cast<float>(slot.w) * k, y0 + static_cast<float>(slot.h) * k, x, y, tint, angle, flip);
}

// What is kept in the slot, in the box around x,y, turned about that point.
void TcCanvas::Turned(const Slot& slot, float x0, float y0, float x1, float y1, float x, float y, const Vec4& tint, float angle, bool flip) {
    float u0 = static_cast<float>(slot.x), u1 = static_cast<float>(slot.x + slot.w);
    const float v0 = static_cast<float>(slot.y), v1 = static_cast<float>(slot.y + slot.h);
    if (flip) { std::swap(u0, u1); const float t = -x0; x0 = -x1; x1 = t; }
    if (angle == 0.0f) { Quad(x + x0, y + y0, x + x1, y + y1, u0, v0, u1, v1, tint); return; }
    const float ca = std::cos(angle * kTurn), sa = std::sin(angle * kTurn);
    const float in[4][2] = {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}};
    const float uv[4][2] = {{u0, v0}, {u1, v0}, {u1, v1}, {u0, v1}};
    float p[4][2];
    for (int i = 0; i < 4; ++i) {
        p[i][0] = x + in[i][0] * ca - in[i][1] * sa;
        p[i][1] = y + in[i][0] * sa + in[i][1] * ca;
    }
    const Vec4 c[4] = {tint, tint, tint, tint};
    Free4(p, uv, c);
}

void TcCanvas::Icon(const char* sprite, float x, float y, float zoom, const Vec4& tint, float angle) {
    Icon(SpriteId(sprite), x, y, zoom, tint, angle);
}

void TcCanvas::Stretch(int sprite, float x, float y, float w, float h, const Vec4& tint) {
    if (!ui_ || sprite < 0 || w < 1.0f || h < 1.0f) return;
    const int32_t id = SpriteSlot(sprite, 1.0f, 1.0f, 0, 0);
    if (id < 0) return;
    const Slot& s = slots_[static_cast<size_t>(id)];
    Quad(std::round(x), std::round(y), std::round(x + w), std::round(y + h), s.x + 0.5f, s.y + 0.5f,
         static_cast<float>(s.x + s.w) - 0.5f, static_cast<float>(s.y + s.h) - 0.5f, tint);
}

void TcCanvas::StretchPicture(int image, float x, float y, float w, float h, const Vec4& tint, bool flip_x, bool filled) {
    if (!ui_ || image < 0 || w < 1.0f || h < 1.0f || tint.w <= 0.002f) return;
    const TcUiImage& im = ui_->images[static_cast<size_t>(image)];
    const int32_t id = ImageSlot(image, std::min<int>(im.w, 512), std::min<int>(im.h, 512), filled);
    if (id < 0) return;
    const Slot& s = slots_[static_cast<size_t>(id)];
    float u0 = static_cast<float>(s.x) + 0.5f, u1 = static_cast<float>(s.x + s.w) - 0.5f;
    if (flip_x) std::swap(u0, u1);
    Quad(x, y, x + w, y + h, u0, static_cast<float>(s.y) + 0.5f, u1, static_cast<float>(s.y + s.h) - 0.5f, tint);
}

void TcCanvas::PushClip(float x, float y, float w, float h) {
    ClipBox c{std::round(x), std::round(y), std::round(x + w), std::round(y + h)};
    if (!clips_.empty()) {
        const ClipBox& k = clips_.back();
        c.x0 = std::max(c.x0, k.x0); c.y0 = std::max(c.y0, k.y0);
        c.x1 = std::min(c.x1, k.x1); c.y1 = std::min(c.y1, k.y1);
    }
    clips_.push_back(c);
}

void TcCanvas::PopClip() { if (!clips_.empty()) clips_.pop_back(); }

void TcCanvas::MapTriangle(const HudVertex& a, const HudVertex& b, const HudVertex& c) {
    Batch(HudTextureKind::TcMap, 3u);
    verts_.push_back(a);
    verts_.push_back(b);
    verts_.push_back(c);
    Lean(verts_.size() - 3u);
}

} // namespace turncoat::render

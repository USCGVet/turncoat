#include "holiday_shapes.h"

#include "../core/tc_held_model.h"
#include "../core/game_state.h"
#include "holiday_builder.h"

#include <future>

namespace turncoat::render {

using namespace holiday;

namespace {

struct Pictures { int32_t felt = -1, felt_bumps = -1, fur = -1, fur_bumps = -1, silk = -1; };

Pictures AddPictures(LoadedLevel& level) {
    Pictures p;
    const auto fibres = [](float u, float v) { return 0.6f * Noise(u, v, 16, 16, 1) + 0.4f * Noise(u, v, 32, 32, 2); };
    p.felt = AddPicture(level, "holiday_felt", 64u, [&](float u, float v) {
        const float c = 0.80f + 0.20f * fibres(u, v);
        return Vec4{ c, c, c, 1.0f };
    });
    p.felt_bumps = AddBumps(level, "holiday_felt_n", 64u, [&](float u, float v) { return 0.007f * fibres(u, v); });
    // Locks of wool: round lumps, darker between them
    const auto wool = [](float u, float v) {
        const float a = Noise(u, v, 8, 8, 3), b = Noise(u, v, 16, 16, 4), c = Noise(u, v, 32, 16, 5);
        return 0.55f * a + 0.30f * b + 0.15f * c;
    };
    p.fur = AddPicture(level, "holiday_fur", 64u, [&](float u, float v) {
        const float c = 0.86f + 0.14f * smoothstep(0.25f, 0.60f, wool(u, v));
        return Vec4{ c, c, 0.985f * c, 1.0f };
    });
    p.fur_bumps = AddBumps(level, "holiday_fur_n", 64u, [&](float u, float v) { return 0.055f * wool(u, v); });
    p.silk = AddPicture(level, "holiday_silk", 32u, [](float u, float) {
        const float edge = std::fabs(u - 0.5f) * 2.0f;
        const float c = edge > 0.86f ? 0.62f : 0.90f + 0.10f * std::cos(edge * 9.0f);
        return Vec4{ c, c, c, 1.0f };
    });
    return p;
}

// ---- Hats ------------------------------------------------------------------------------------------------------------

// The outside of a head with whatever it wears, seen from its middle: how far it reaches in every direction from the plane
// of the hat's rim upwards. A cloth drawn over it: hollows are spanned, and nothing sticks out.
struct Head {
    static constexpr int kAround = 32, kUp = 9;   // steps round the head, and from the plane of the rim to the crown
    bool found = false;
    uint32_t bone = 0u;
    Vec3 middle{};                                // in the plane of the rim
    float tilt = 0.0f;                            // of that plane: higher above the eyes than at the neck
    std::array<std::array<float, kAround>, kUp + 1> reach{};

    Vec3 Toward(float around, float up) const {   // both in radians; around 0 = where the face looks
        const Vec3 d{ std::cos(up) * std::sin(around), std::sin(up), std::cos(up) * std::cos(around) };
        const float c = std::cos(tilt), s = std::sin(tilt);
        return { d.x, d.y * c + d.z * s, d.z * c - d.y * s };
    }
    // The other way round: around from 0 to 2 pi
    std::pair<float, float> Seen(const Vec3& d) const {
        const float c = std::cos(tilt), s = std::sin(tilt), up = d.y * c - d.z * s, ahead = d.z * c + d.y * s;
        const float around = std::atan2(d.x, ahead);
        return { around < 0.0f ? around + 2.0f * kPi : around, std::atan2(up, std::sqrt(d.x * d.x + ahead * ahead)) };
    }
    float Reach(float around, float up) const {
        const float a = around / (2.0f * kPi) * static_cast<float>(kAround), u = clamp_val(up / (0.5f * kPi), 0.0f, 1.0f) * static_cast<float>(kUp);
        const int a0 = static_cast<int>(std::floor(a)), u0 = std::min(static_cast<int>(u), kUp - 1);
        const float fa = a - static_cast<float>(a0), fu = u - static_cast<float>(u0);
        const auto at = [&](int k, int i) { return reach[static_cast<size_t>(k)][static_cast<size_t>((i % kAround + kAround) % kAround)]; };
        return lerp(lerp(at(u0, a0), at(u0, a0 + 1), fa), lerp(at(u0 + 1, a0), at(u0 + 1, a0 + 1), fa), fu);
    }
    Vec3 Skin(float around, float up, float above) const { return middle + Toward(around, up) * (Reach(around, up) + above); }
};

bool Hits(const Vec3& from, const Vec3& dir, const Vec3& a, const Vec3& b, const Vec3& c, float& t) {
    const Vec3 ab = b - a, ac = c - a, p = cross(dir, ac);
    const float det = dot(ab, p);
    if (std::fabs(det) < 1e-12f) return false;
    const Vec3 s = from - a;
    const float u = dot(s, p) / det;
    if (u < 0.0f || u > 1.0f) return false;
    const Vec3 q = cross(s, ab);
    const float v = dot(dir, q) / det;
    if (v < 0.0f || u + v > 1.0f) return false;
    t = dot(ac, q) / det;
    return t > 0.0f;
}

Head MeasureHead(const LoadedMesh& m) {
    Head h;
    if (!m.valid() || !m.skinning_valid() || !m.bounds.valid()) return h;
    const auto main_bone = [&](size_t v) {
        const SkinVertexData& w = m.skin_vertices[v];
        int best = 0;
        for (int k = 1; k < 4; ++k) if (w.bone_weights[k] > w.bone_weights[best]) best = k;
        return w.bone_indices[best];
    };
    const float top = m.bounds.max_pt.y;
    std::array<uint32_t, 256> votes{}, all{};
    for (size_t i = 0u; i < m.vertices.size(); ++i) {
        const uint8_t bone = main_bone(i);
        ++all[bone];
        if (m.vertices[i].pos.y > top - 0.14f) ++votes[bone];
    }
    h.bone = static_cast<uint32_t>(std::max_element(votes.begin(), votes.end()) - votes.begin());
    if (votes[h.bone] < 12u) return h;
    // What moves with the head: bones that have most of what they move up there
    std::vector<uint32_t> faces;
    AABB box;
    const auto of_head = [&](uint32_t v) { const uint8_t b = main_bone(v); return b == h.bone || votes[b] * 2u > all[b]; };
    for (size_t t = 0u; t + 2u < m.indices.size(); t += 3u) {
        const uint32_t i[3] = { m.indices[t], m.indices[t + 1u], m.indices[t + 2u] };
        if (!of_head(i[0]) || !of_head(i[1]) || !of_head(i[2])) continue;
        for (const uint32_t v : i) {
            faces.push_back(v);
            const Vec3& p = m.vertices[v].pos;
            if (p.y > top - 0.13f) box.expand(p);
        }
    }
    if (faces.empty() || !box.valid()) return h;
    // The bone sits in the same place of every head: the rim goes above the eyes whatever is worn on it
    Mat4 bind = h.bone < m.inv_bind_poses.size() ? m.inv_bind_poses[h.bone].inverse() : Mat4::translation({ 0.0f, top - 0.21f, 0.0f });
    if (m.has_skin_post_transform) bind = bind * m.skin_post_transform;
    h.tilt = deg_to_rad(10.0f);
    h.middle = { box.center().x, bind.m[3][1] + 0.080f, box.center().z };
    for (int k = 0; k <= Head::kUp; ++k) {
        for (int i = 0; i < Head::kAround; ++i) {
            const Vec3 d = h.Toward(2.0f * kPi * static_cast<float>(i) / Head::kAround, 0.5f * kPi * static_cast<float>(k) / Head::kUp);
            float& r = h.reach[static_cast<size_t>(k)][static_cast<size_t>(i)];
            for (size_t t = 0u; t < faces.size(); t += 3u) {
                float far_hit = 0.0f;
                if (Hits(h.middle, d, m.vertices[faces[t]].pos, m.vertices[faces[t + 1u]].pos, m.vertices[faces[t + 2u]].pos, far_hit)) r = std::max(r, far_hit);
            }
        }
    }
    // Drawn over like cloth: a little room around everything that sticks out, then as tight as it goes without letting anything through
    const auto at = [](const auto& r, int k, int i) { return r[static_cast<size_t>(std::clamp(k, 0, Head::kUp))][static_cast<size_t>((i + Head::kAround) % Head::kAround)]; };
    auto least = h.reach;
    for (const uint32_t v : faces) {
        const Vec3 d = m.vertices[v].pos - h.middle;
        const float far_out = length(d);
        const auto [around, up] = h.Seen(d);
        if (up < 0.0f) continue;
        const int i = static_cast<int>(around / (2.0f * kPi) * Head::kAround), k = static_cast<int>(up / (0.5f * kPi) * Head::kUp);
        for (int c = 0; c < 4; ++c) {
            float& r = least[static_cast<size_t>(std::min(k + (c >> 1), Head::kUp))][static_cast<size_t>((i + (c & 1)) % Head::kAround)];
            r = std::max(r, far_out);
        }
    }
    h.reach = least;
    for (int round = 0; round < 40; ++round) {
        const auto r = h.reach;
        for (int k = 0; k <= Head::kUp; ++k) {
            for (int i = 0; i < Head::kAround; ++i) {
                const float mean = 0.25f * (at(r, k, i - 1) + at(r, k, i + 1) + at(r, k - 1, i) + at(r, k + 1, i));
                h.reach[static_cast<size_t>(k)][static_cast<size_t>(i)] = std::max(at(least, k, i), mean);
            }
        }
        float crown = 0.0f; // all its places are the same one
        for (const float r1 : h.reach[Head::kUp]) crown = std::max(crown, r1);
        h.reach[Head::kUp].fill(crown);
    }
    // The band at the rim is tight, only the cloth above it goes round what sticks out up there
    auto band = least[0];
    for (int round = 0; round < 40; ++round) {
        const auto r = band;
        for (size_t i = 0u; i < band.size(); ++i) band[i] = std::max(least[0][i], 0.5f * (r[(i + 1u) % band.size()] + r[(i + band.size() - 1u) % band.size()]));
    }
    for (size_t i = 0u; i < band.size(); ++i) {
        h.reach[0][i] = lerp(band[i], h.reach[0][i], 0.25f);
        h.reach[1][i] = std::max(least[1][i], lerp(h.reach[0][i], h.reach[2][i], 0.6f));
    }
    h.found = true;
    return h;
}

constexpr float kFold = 0.043f, kBobble = 0.038f; // half the thickness of the hat at its fold, and of the ball of wool

struct HatColors { Cloth felt, fur; };

MeshLodLevel MakeCap(const Head& h, const HatColors& c, int detail, Vec3& fold) {
    const int around = std::array{ Head::kAround, 16, 12, 8 }[static_cast<size_t>(detail)], up = std::array{ 4, 3, 2, 1 }[static_cast<size_t>(detail)];
    const int rise = std::array{ 4, 3, 2, 1 }[static_cast<size_t>(detail)], section = std::array{ 7, 6, 5, 4 }[static_cast<size_t>(detail)];
    const float room = std::array{ 0.006f, 0.009f, 0.012f, 0.016f }[static_cast<size_t>(detail)]; // fewer corners cut deeper into what is below
    const auto angle = [&](int i) { return 2.0f * kPi * static_cast<float>(i) / static_cast<float>(around); };
    const Vec3 normal = h.Toward(0.0f, 0.5f * kPi);
    const float kLast = 0.5f * kPi * 4.0f / static_cast<float>(Head::kUp);
    Builder b;
    b.Begin(c.felt);
    std::vector<Builder::Ring> rings;
    Vec3 middle{};
    for (int k = 0; k <= up; ++k) {
        Builder::Ring r;
        for (int i = 0; i < around; ++i) r.push_back(h.Skin(angle(i), kLast * static_cast<float>(k) / static_cast<float>(up), room));
        if (k == up) for (const Vec3& p : r) middle += p / static_cast<float>(around);
        rings.push_back(std::move(r));
    }
    // From there it narrows up to the fold, leaning back a little
    const Vec3 crown = h.Skin(0.0f, 0.5f * kPi, 0.0f), ahead = h.Toward(0.0f, 0.0f), right = cross(normal, ahead);
    fold = crown + normal * 0.062f - ahead * 0.024f;
    const Builder::Ring last = rings.back();
    for (int j = 1; j <= rise; ++j) {
        const float w = static_cast<float>(j) / static_cast<float>(rise);
        const Vec3 at = lerp(middle, fold, w) - ahead * (0.018f * std::sin(w * kPi));
        Builder::Ring r;
        for (int i = 0; i < around; ++i) {
            const Vec3 round = right * (std::sin(angle(i)) * kFold) + ahead * (std::cos(angle(i)) * kFold);
            const float wrinkle = 1.0f + 0.09f * std::sin(3.0f * angle(i) + 2.2f * static_cast<float>(j)) * std::sin(w * kPi);
            Vec3 p = at + lerp(last[static_cast<size_t>(i)] - middle, round, w) * wrinkle;
            const auto [turn, height] = h.Seen(p - h.middle);
            if (const float least = h.Reach(turn, height) + room; distance(p, h.middle) < least) p = h.middle + normalize(p - h.middle) * least;
            r.push_back(p);
        }
        rings.push_back(std::move(r));
    }
    const int cap = detail < 2 ? 2 : 1;
    for (int j = 1; j <= cap; ++j) { // rounded off
        const float lat = 0.5f * kPi * static_cast<float>(j) / static_cast<float>(cap);
        Builder::Ring r;
        for (int i = 0; i < around; ++i) r.push_back(fold + normal * (std::sin(lat) * kFold) + (right * std::sin(angle(i)) + ahead * std::cos(angle(i))) * (std::cos(lat) * kFold));
        rings.push_back(std::move(r));
    }
    b.Skin(rings, 4.0f, 2.0f);
    b.Smooth();
    if (detail < 2) { // the inside, for those who look up at it
        std::vector<Builder::Ring> lid(2u);
        for (int i = 0; i < around; ++i) {
            const Vec3 out = h.Skin(angle(i), 0.0f, 0.004f);
            lid[0].push_back(lerp(h.middle, out, 0.45f) - normal * 0.006f);
            lid[1].push_back(out - normal * 0.012f);
        }
        b.Skin(lid, 4.0f, 0.5f);
        b.Smooth();
    }
    b.Begin(c.fur);
    rings.clear();
    for (int k = 0; k <= section; ++k) { // round the band, beginning inside
        const float a = 2.0f * kPi * static_cast<float>(k) / static_cast<float>(section);
        Builder::Ring r;
        for (int i = 0; i < around; ++i) {
            const float lump = 1.0f + (detail < 3 ? 0.20f : 0.0f) * (Hash01(i * 5 + (k % section) * 17, i + 3) - 0.5f);
            r.push_back(h.Skin(angle(i), 0.0f, 0.009f - std::cos(a) * 0.020f * lump) - normal * (std::sin(a) * 0.030f * lump));
        }
        rings.push_back(std::move(r));
    }
    b.Skin(rings, 9.0f, 1.6f);
    return b.Take();
}

// Hangs along y from the fold
MeshLodLevel MakeTail(const HatColors& c, int detail) {
    const int around = std::array{ 14, 10, 8, 5 }[static_cast<size_t>(detail)], along = std::array{ 5, 4, 3, 1 }[static_cast<size_t>(detail)];
    Builder b;
    b.Begin(c.felt);
    std::vector<Builder::Ring> rings;
    const auto ring = [&](float y, float radius, float wrinkle, float turn) {
        Builder::Ring r;
        for (int i = 0; i < around; ++i) {
            const float a = 2.0f * kPi * static_cast<float>(i) / static_cast<float>(around), w = radius * (1.0f + wrinkle * std::sin(2.0f * a + turn));
            r.push_back({ std::sin(a) * w, y, std::cos(a) * w });
        }
        rings.push_back(std::move(r));
    };
    if (detail < 3) ring(-kFold, 0.0f, 0.0f, 0.0f);
    if (detail < 2) ring(-0.7f * kFold, 0.7f * kFold, 0.0f, 0.0f);
    for (int k = 0; k <= along; ++k) {
        const float w = static_cast<float>(k) / static_cast<float>(along);
        ring(w * (kTailLength - 0.4f * kBobble), lerp(kFold, 0.015f, w), k == 0 ? 0.0f : 0.13f, 1.7f * static_cast<float>(k));
    }
    b.Skin(rings, 2.0f, 2.0f);
    b.Begin(c.fur);
    Bobble(b, { 0.0f, kTailLength, 0.0f }, kBobble, std::array{ 12, 9, 7, 5 }[static_cast<size_t>(detail)], detail < 2 ? 0.16f : 0.0f);
    return b.Take();
}

// ---- Ribbons ---------------------------------------------------------------------------------------------------------

struct Ribbon {
    Cloth silk;
    float width, bow;              // of the band, and from one end of the bow to the other
    int second;                    // the axis the second band goes across: the first one always lies across x
    float second_at;               // where on that axis, as a share of the thing's size
};

// What a slice of a thing reaches in the two other axes, as the band drawn tight around it: a convex outline, clockwise
// when the first of them points to the right and the second up
std::vector<Vec2> Outline(const std::vector<Vec3>& corners, int across, float from, float to) {
    const auto axis = [](const Vec3& p, int a) { return a == 0 ? p.x : a == 1 ? p.y : p.z; };
    const int a = across == 0 ? 2 : 0, b = across == 1 ? 2 : 1;
    std::vector<Vec2> all;
    for (size_t t = 0u; t + 2u < corners.size(); t += 3u) {
        std::vector<Vec3> face{ corners[t], corners[t + 1u], corners[t + 2u] }, kept;
        for (const float side : { 1.0f, -1.0f }) {
            const float limit = side > 0.0f ? from : -to;
            kept.clear();
            for (size_t i = 0u; i < face.size(); ++i) {
                const Vec3 &p = face[i], &q = face[(i + 1u) % face.size()];
                const float dp = side * axis(p, across) - limit, dq = side * axis(q, across) - limit;
                if (dp >= 0.0f) kept.push_back(p);
                if ((dp >= 0.0f) != (dq >= 0.0f)) kept.push_back(lerp(p, q, dp / (dp - dq)));
            }
            face = kept;
        }
        for (const Vec3& p : face) all.push_back({ axis(p, a), axis(p, b) });
    }
    std::sort(all.begin(), all.end(), [](const Vec2& p, const Vec2& q) { return p.x < q.x || (p.x == q.x && p.y < q.y); });
    std::vector<Vec2> hull;
    for (int half = 0; half < 2; ++half) {
        const size_t start = hull.size();
        for (const Vec2& p : all) {
            while (hull.size() >= start + 2u) {
                const Vec2 u = hull[hull.size() - 1u] - hull[hull.size() - 2u], w = p - hull[hull.size() - 2u];
                if (u.x * w.y - u.y * w.x < -1e-9f) break;
                hull.pop_back();
            }
            if (hull.size() == start || length_sq(hull.back() - p) > 1e-6f) hull.push_back(p);
        }
        if (!hull.empty()) hull.pop_back();
        std::reverse(all.begin(), all.end());
    }
    return hull;
}

// A strip along a way, `wide` = from its middle to one edge. Seen from both sides
void Strip(Builder& b, const std::vector<Vec3>& way, const std::vector<Vec3>& wide, bool sharp) {
    uint32_t before[2] = {};
    float along = 0.0f;
    for (size_t i = 0u; i < way.size(); ++i) {
        if (i > 0u) along += distance(way[i], way[i - 1u]) * 8.0f;
        const uint32_t now[2] = { b.Corner(way[i] - wide[i], 0.0f, along), b.Corner(way[i] + wide[i], 1.0f, along) };
        if (i > 0u) {
            b.Face(before[0], now[0], now[1]);
            b.Face(before[0], now[1], before[1]);
            if (sharp) b.Smooth();
        }
        before[0] = now[0];
        before[1] = now[1];
        if (sharp && i > 0u && i + 1u < way.size()) {
            before[0] = b.Corner(way[i] - wide[i], 0.0f, along);
            before[1] = b.Corner(way[i] + wide[i], 1.0f, along);
        }
    }
    b.Smooth();
}

// Four loops, two ends and a knot, lying on y = 0 and `size` wide along x
void Bow(Builder& b, const Vec3& at, float size, int detail) {
    const int steps = std::array{ 9, 6, 4, 3 }[static_cast<size_t>(detail)];
    const float half = 0.5f * size;
    const auto bezier = [](const Vec2& p0, const Vec2& p1, const Vec2& p2, const Vec2& p3, float t) {
        const float s = 1.0f - t;
        return p0 * (s * s * s) + p1 * (3.0f * s * s * t) + p2 * (3.0f * s * t * t) + p3 * (t * t * t);
    };
    for (int k = 0; k < (detail < 3 ? 4 : 2); ++k) {
        // A drop from the knot outwards and back, leaning over to the front or to the back
        const float side = (k & 1) != 0 ? 1.0f : -1.0f, scale = k < 2 ? 1.0f : 0.80f, lean = k < 2 ? 0.62f : -0.72f;
        const Vec3 out{ side, 0.0f, 0.0f }, rise{ 0.0f, std::cos(lean), std::sin(lean) }, wide{ 0.0f, -std::sin(lean), std::cos(lean) };
        std::vector<Vec3> way, edge;
        for (int i = 0; i <= steps; ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(steps);
            const Vec2 p = bezier({ 0.04f, 0.16f }, { 0.75f, 1.05f }, { 1.55f, 0.32f }, { 0.04f, 0.06f }, t);
            way.push_back(at + out * (p.x * half * scale) + rise * (p.y * half * scale + 0.02f * half));
            edge.push_back(wide * (half * scale * lerp(0.12f, 0.30f, std::sin(t * kPi))));
        }
        Strip(b, way, edge, false);
    }
    for (int k = 0; k < 2; ++k) { // the ends, a little curled
        const float side = k == 0 ? 1.0f : -1.0f;
        std::vector<Vec3> way, edge;
        const int n = std::max(2, steps / 2);
        for (int i = 0; i <= n; ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(n);
            way.push_back(at + Vec3{ side * half * (0.05f + 0.62f * t), half * (0.12f + 0.16f * std::sin(t * 5.0f) * (1.0f - 0.5f * t)), half * (0.10f + 0.72f * t) });
            edge.push_back(normalize(Vec3{ -0.72f * side, 0.18f, 0.62f }) * (half * lerp(0.13f, 0.21f, t)) * (side > 0.0f ? -1.0f : 1.0f));
        }
        Strip(b, way, edge, false);
    }
    // The knot
    std::vector<Builder::Ring> rings;
    const int around = detail < 2 ? 8 : 5;
    for (int k = 0; k <= 4; ++k) {
        const float lat = kPi * (static_cast<float>(k) / 4.0f - 0.5f);
        Builder::Ring r;
        for (int i = 0; i < around; ++i) {
            const float a = 2.0f * kPi * static_cast<float>(i) / static_cast<float>(around);
            r.push_back(at + Vec3{ std::sin(a) * std::cos(lat) * 0.15f, 0.12f + std::sin(lat) * 0.13f, std::cos(a) * std::cos(lat) * 0.19f } * half);
        }
        rings.push_back(std::move(r));
    }
    b.Skin(rings, 1.0f, 1.0f);
    b.Smooth();
}

// Two bands round a thing, crossing at the top or in front, and a bow on top. `corners` = its triangles
MeshLodLevel Wrap(const std::vector<Vec3>& corners, const AABB& box, const Ribbon& r, int detail) {
    Builder b;
    b.Begin(r.silk);
    const Vec3 middle = box.center(), size = box.max_pt - box.min_pt;
    float top = box.max_pt.y;
    for (const int across : { 0, r.second }) {
        const float at = across == 0 ? middle.x : across == 1 ? box.min_pt.y + size.y * r.second_at : box.min_pt.z + size.z * r.second_at;
        const std::vector<Vec2> outline = Outline(corners, across, at - 0.5f * r.width, at + 0.5f * r.width);
        if (outline.size() < 3u) continue;
        Vec2 centre{};
        for (const Vec2& p : outline) centre += p / static_cast<float>(outline.size());
        if (across == 0) { // how high the bow sits
            for (size_t i = 0u; i < outline.size(); ++i) {
                const Vec2 &p = outline[i], &q = outline[(i + 1u) % outline.size()];
                if ((p.x < middle.z) != (q.x < middle.z) && std::max(p.y, q.y) > centre.y) top = lerp(p.y, q.y, (middle.z - p.x) / (q.x - p.x));
            }
        }
        std::vector<Vec3> way, wide;
        for (size_t i = 0u; i <= outline.size(); ++i) {
            const Vec2 &p = outline[i % outline.size()], out = (p - centre) * (0.0025f / std::max(0.01f, length(p - centre)));
            const Vec2 q = p + out;
            way.push_back(across == 0 ? Vec3{ at, q.y, q.x } : across == 1 ? Vec3{ q.x, at, q.y } : Vec3{ q.x, q.y, at });
            const float half = 0.5f * r.width;
            wide.push_back(across == 0 ? Vec3{ half, 0.0f, 0.0f } : across == 1 ? Vec3{ 0.0f, half, 0.0f } : Vec3{ 0.0f, 0.0f, half });
        }
        Strip(b, way, wide, true);
    }
    Bow(b, { middle.x, top, middle.z }, r.bow, detail);
    return b.Take();
}

// The triangles of a thing that lies about
std::vector<Vec3> CornersOf(const CarriedSet& set, int32_t mesh, AABB& box) {
    std::vector<Vec3> corners;
    if (mesh < 0 || static_cast<size_t>(mesh) >= set.shapes.size() || !set.all) return corners;
    const LoadedMesh& all = set.all->parts[HeldModel::Always];
    const CarriedSet::Level& l = set.shapes[static_cast<size_t>(mesh)].level[0];
    for (uint32_t s = l.first_sub; s < l.first_sub + l.subs && s < all.submeshes.size(); ++s) {
        const SubMesh& sub = all.submeshes[s];
        for (uint32_t i = sub.index_offset; i < sub.index_offset + sub.index_count && i < all.indices.size(); ++i) {
            corners.push_back(all.vertices[all.indices[i]].pos);
            box.expand(corners.back());
        }
    }
    return corners;
}

} // namespace

HolidayShapes AddHolidayShapes(LoadedLevel& level) {
    HolidayShapes s;
    const Pictures pictures = AddPictures(level);
    const Cloth fur{ "holiday_fur", { 0.86f, 0.86f, 0.84f, 1.0f }, pictures.fur, pictures.fur_bumps, 1.1f };
    const HatColors colors[2] = { // Santa's for the US uniform, Grandfather Frost's for the Russian one
        { { "holiday_felt", { 0.44f, 0.004f, 0.008f, 1.0f }, pictures.felt, pictures.felt_bumps, 1.1f }, fur },
        { { "holiday_felt", { 0.006f, 0.040f, 0.34f, 1.0f }, pictures.felt, pictures.felt_bumps, 1.1f }, fur } };
    int32_t tails[2] = { -1, -1 };
    s.hats.resize(level.soldier_variant_meshes.size());
    std::vector<std::future<Head>> heads;
    for (const LoadedMesh& m : level.soldier_variant_meshes) heads.push_back(std::async(std::launch::async, [&m] { return MeasureHead(m); }));
    for (size_t v = 0u; v < s.hats.size(); ++v) {
        const LoadedMesh& m = level.soldier_variant_meshes[v];
        const Head h = heads[v].get();
        if (!h.found) continue;
        size_t side = 0u;
        for (const auto& kit : level.soldier_variant_map[1]) for (const int32_t of : kit) if (of == static_cast<int32_t>(v)) side = 1u;
        HatShape& hat = s.hats[v];
        std::vector<MeshLodLevel> cap, tail;
        for (int detail = 0; detail < 4; ++detail) {
            Vec3 fold{};
            cap.push_back(MakeCap(h, colors[side], detail, fold));
            if (detail == 0) hat.fold = fold;
        }
        hat.bone = h.bone;
        hat.middle = h.middle;
        for (int i = 0; i < Head::kAround; ++i) hat.round += (h.reach[3][static_cast<size_t>(i)] + 0.8f * kBobble) / static_cast<float>(Head::kAround);
        hat.mirror = m.needs_palette_mirror_x();
        hat.moved = m.has_skin_post_transform;
        if (hat.moved) {
            hat.post = m.skin_post_transform;
            hat.inv_post = hat.post.inverse();
        }
        hat.cap = AddMesh(level, "holiday_cap_" + std::to_string(v), std::move(cap));
        if (tails[side] < 0) {
            for (int detail = 0; detail < 4; ++detail) tail.push_back(MakeTail(colors[side], detail));
            tails[side] = AddMesh(level, side == 0u ? "holiday_tail_red" : "holiday_tail_blue", std::move(tail));
        }
        hat.tail = tails[side];
    }

    if (!level.tc_carried) return s;
    const Cloth silk{ "holiday_silk", { 0.66f, 0.004f, 0.009f, 1.0f }, pictures.silk, -1, 0.85f, true, 0.0625f }; // still red in the dark
    const auto wrap = [&](KitGadgetId gadget, const Ribbon& r) {
        std::array<int32_t, 2> done{ -1, -1 };
        for (size_t side = 0u; side < 2u; ++side) {
            s.ribbons[side].resize(static_cast<size_t>(KitGadgetId::Count), -1);
            const auto& placed = level.tc_carried->placed;
            const size_t g = static_cast<size_t>(gadget);
            const int32_t mesh = g < placed[side].size() ? placed[side][g] : -1;
            if (side == 1u && g < placed[0].size() && mesh == placed[0][g]) done[1] = done[0]; // both sides have the same one
            else {
                AABB box;
                const std::vector<Vec3> corners = CornersOf(*level.tc_carried, mesh, box);
                if (corners.empty()) continue;
                std::vector<MeshLodLevel> levels;
                for (int detail = 0; detail < 4; ++detail) levels.push_back(Wrap(corners, box, r, detail));
                done[side] = AddMesh(level, "holiday_ribbon_" + std::to_string(g), std::move(levels));
            }
            s.ribbons[side][g] = done[side];
        }
    };
    wrap(KitGadgetId::MedkitBag, { silk, 0.042f, 0.28f, 2, 0.5f });
    wrap(KitGadgetId::AmmoBox, { silk, 0.042f, 0.28f, 2, 0.5f });
    wrap(KitGadgetId::C4Explosive, { silk, 0.018f, 0.135f, 2, 0.5f });
    wrap(KitGadgetId::AtMine, { silk, 0.028f, 0.20f, 2, 0.5f });
    wrap(KitGadgetId::Claymore, { silk, 0.024f, 0.20f, 1, 0.66f }); // round the plate, not round its legs
    return s;
}

} // namespace turncoat::render

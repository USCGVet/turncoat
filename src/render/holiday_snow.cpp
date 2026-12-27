#include "holiday_snow.h"

#include "../core/tc_look_data.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <future>

namespace turncoat::render {

namespace {

constexpr float kNothing = -1.0e6f, kUnknown = 1.0e6f; // m
constexpr float kAround = 60.0f;                       // m round the ground one may walk on

float Hash01(uint32_t n) {
    n = (n ^ 61u) ^ (n >> 16u);
    n *= 9u;
    n ^= n >> 4u;
    n *= 0x27D4EB2Du;
    n ^= n >> 15u;
    return static_cast<float>(n & 0xFFFFFFu) / 16777216.0f;
}

// Two boxes round the camera, a small dense one and a wide one: what leaves a box on one side comes in again on the other
struct Box { float wide, high; uint32_t flakes; };
constexpr Box kBoxes[] = { { 18.0f, 12.0f, 1100u }, { 56.0f, 20.0f, 2400u } };

// A number of 16 bits that is not below zero
float FromHalf(uint16_t h) {
    const int exponent = (h >> 10) & 31;
    const float rest = static_cast<float>(h & 1023u) / 1024.0f;
    return exponent == 0 ? std::ldexp(rest, -14) : std::ldexp(1.0f + rest, exponent - 15);
}

// 0..0.87, see TcLook::OpenSky
float SkyInSight(const LoadedLevel& level, const Vec3& p) {
    if (!level.tc_look || !level.tc_look->baked.valid()) return 1.0f;
    const TcBakedLight& b = level.tc_look->baked;
    const float at[3] = { (p.x - b.field_min.x) / b.field_step.x, (p.y - b.field_min.y) / b.field_step.y, (p.z - b.field_min.z) / b.field_step.z };
    size_t cell = 0u, stride = 1u;
    for (int a = 0; a < 3; ++a) {
        cell += stride * static_cast<size_t>(clamp_val(at[a], 0.0f, static_cast<float>(b.field_dim[a] - 1u)));
        stride *= b.field_dim[a];
    }
    return FromHalf(b.field[3][cell * 4u + 3u]) * 0.866f;
}

} // namespace

// Everything a triangle touches is as high as the triangle is there, or higher
void RoofMap::Triangle(const Vec3& a, const Vec3& b, const Vec3& c) {
    const float ax = (a.x - x0_) / kCell, az = (a.z - z0_) / kCell, bx = (b.x - x0_) / kCell, bz = (b.z - z0_) / kCell, cx = (c.x - x0_) / kCell, cz = (c.z - z0_) / kCell;
    const int from_x = std::max(0, static_cast<int>(std::floor(std::min({ ax, bx, cx })))), to_x = std::min(w_ - 1, static_cast<int>(std::floor(std::max({ ax, bx, cx }))));
    const int from_z = std::max(0, static_cast<int>(std::floor(std::min({ az, bz, cz })))), to_z = std::min(h_ - 1, static_cast<int>(std::floor(std::max({ az, bz, cz }))));
    if (from_x > to_x || from_z > to_z) return;
    const float high = std::max({ a.y, b.y, c.y });
    if (to_x - from_x < 2 && to_z - from_z < 2) {
        for (int z = from_z; z <= to_z; ++z) for (int x = from_x; x <= to_x; ++x) Raise(x, z, high);
        return;
    }
    const float area = (bx - ax) * (cz - az) - (bz - az) * (cx - ax), side = area < 0.0f ? -1.0f : 1.0f;
    struct Edge { float x, z, off; };
    const auto edge = [&](float px, float pz, float qx, float qz) { // below zero: the whole cell lies outside of it
        const float ex = -(qz - pz) * side, ez = (qx - px) * side;
        return Edge{ ex, ez, -(ex * px + ez * pz) + 0.5f * (std::fabs(ex) + std::fabs(ez)) };
    };
    const Edge edges[3] = { edge(ax, az, bx, bz), edge(bx, bz, cx, cz), edge(cx, cz, ax, az) };
    // How the height changes from cell to cell, not at all where the triangle stands upright
    float dx = 0.0f, dz = 0.0f;
    if (std::fabs(area) > 0.05f) {
        dx = ((b.y - a.y) * (cz - az) - (c.y - a.y) * (bz - az)) / area;
        dz = ((c.y - a.y) * (bx - ax) - (b.y - a.y) * (cx - ax)) / area;
    }
    const float more = 0.5f * (std::fabs(dx) + std::fabs(dz)), flat = dx == 0.0f && dz == 0.0f ? high : kNothing;
    for (int z = from_z; z <= to_z; ++z) {
        const float mz = static_cast<float>(z) + 0.5f;
        for (int x = from_x; x <= to_x; ++x) {
            const float mx = static_cast<float>(x) + 0.5f;
            bool in = true;
            for (const Edge& e : edges) in = in && e.x * mx + e.z * mz + e.off >= 0.0f;
            if (in) Raise(x, z, std::min(high, std::max(flat, a.y + dx * (mx - ax) + dz * (mz - az) + more)));
        }
    }
}

void RoofMap::Build(const LoadedLevel& level) {
    AABB area;
    for (const ControlPointDef& c : level.control_points) {
        area.expand(c.pos);
        for (const Vec3& s : c.spawn_points) area.expand(s);
    }
    for (const PlayArea& a : level.play_areas) for (const Vec2& p : a.outline) area.expand({ p.x, 0.0f, p.y });
    if (area.min_pt.x > area.max_pt.x) return;
    x0_ = area.min_pt.x - kAround;
    z0_ = area.min_pt.z - kAround;
    w_ = std::clamp(static_cast<int>((area.max_pt.x - area.min_pt.x + 2.0f * kAround) / kCell), kBlock, 2400);
    h_ = std::clamp(static_cast<int>((area.max_pt.z - area.min_pt.z + 2.0f * kAround) / kCell), kBlock, 2400);
    top_.assign(static_cast<size_t>(w_) * static_cast<size_t>(h_), kNothing);

    const TerrainData& t = level.terrain;
    if (t.valid()) {
        const float sx = static_cast<float>(t.width - 1u) / t.world_size_x, sz = static_cast<float>(t.height - 1u) / t.world_size_z;
        for (int z = 0; z < h_; ++z) {
            for (int x = 0; x < w_; ++x) {
                const float u = (x0_ + (static_cast<float>(x) + 0.5f) * kCell + 0.5f * t.world_size_x) * sx, v = (z0_ + (static_cast<float>(z) + 0.5f) * kCell + 0.5f * t.world_size_z) * sz;
                if (u < 0.0f || v < 0.0f || u >= static_cast<float>(t.width - 1u) || v >= static_cast<float>(t.height - 1u)) continue;
                const size_t at = static_cast<size_t>(v) * t.width + static_cast<size_t>(u);
                const float h00 = t.heights[at], h10 = t.heights[at + 1u], h01 = t.heights[at + t.width], h11 = t.heights[at + t.width + 1u];
                if (!t.is_open(h00, h10, h01, h11)) Raise(x, z, std::max({ h00, h10, h01, h11 }));
            }
        }
    }
    // In parts, each with a map of its own
    std::array<RoofMap, 6> maps;
    std::array<std::future<void>, 6> parts;
    for (size_t k = 0u; k < parts.size(); ++k) {
        maps[k] = *this;
        parts[k] = std::async(std::launch::async, [&, k] { maps[k].Place(level, k, parts.size()); });
    }
    for (std::future<void>& p : parts) p.get();
    for (const RoofMap& m : maps) for (size_t i = 0u; i < top_.size(); ++i) top_[i] = std::max(top_[i], m.top_[i]);
    // Where nothing is known at all, and where the light that is baked into the level says that no sky is in sight, there is no snow
    for (int z = 0; z < h_; ++z) {
        for (int x = 0; x < w_; ++x) {
            float& top = top_[static_cast<size_t>(z) * static_cast<size_t>(w_) + static_cast<size_t>(x)];
            if (top <= kNothing || SkyInSight(level, { x0_ + (static_cast<float>(x) + 0.5f) * kCell, top + 1.5f, z0_ + (static_cast<float>(z) + 0.5f) * kCell }) < 0.12f) top = kUnknown;
        }
    }

    blocks_w_ = (w_ + kBlock - 1) / kBlock;
    blocks_h_ = (h_ + kBlock - 1) / kBlock;
    lowest_.assign(static_cast<size_t>(blocks_w_) * static_cast<size_t>(blocks_h_), kUnknown);
    for (int z = 0; z < h_; ++z) {
        for (int x = 0; x < w_; ++x) {
            float& low = lowest_[static_cast<size_t>(z / kBlock) * static_cast<size_t>(blocks_w_) + static_cast<size_t>(x / kBlock)];
            low = std::min(low, top_[static_cast<size_t>(z) * static_cast<size_t>(w_) + static_cast<size_t>(x)]);
        }
    }
}

// Every `of`th of the things that stand in the level
void RoofMap::Place(const LoadedLevel& level, size_t first, size_t of) {
    const float x1 = x0_ + static_cast<float>(w_) * kCell, z1 = z0_ + static_cast<float>(h_) * kCell;
    std::vector<Vec3> corners;
    for (size_t i = first; i < level.static_placements.size(); i += of) {
        const StaticPlacement& p = level.static_placements[i];
        const int32_t id = p.ShownMesh();
        if (id < 0 || static_cast<size_t>(id) >= level.meshes.size() || p.collider_only || p.start_hidden) continue;
        const LoadedMesh& mesh = level.meshes[static_cast<size_t>(id)];
        AABB box;
        for (int k = 0; k < 8; ++k) {
            box.expand(p.transform.transform_point({ (k & 1) != 0 ? mesh.bounds.max_pt.x : mesh.bounds.min_pt.x, (k & 2) != 0 ? mesh.bounds.max_pt.y : mesh.bounds.min_pt.y,
                                                     (k & 4) != 0 ? mesh.bounds.max_pt.z : mesh.bounds.min_pt.z }));
        }
        if (box.max_pt.x < x0_ || box.max_pt.z < z0_ || box.min_pt.x > x1 || box.min_pt.z > z1) continue;
        if (std::max(box.max_pt.x - box.min_pt.x, box.max_pt.z - box.min_pt.z) < 1.0f) continue; // no shelter from the snow
        const bool simpler = !mesh.extra_lods.empty() && std::none_of(mesh.submeshes.begin(), mesh.submeshes.end(), [](const SubMesh& s) { return s.leaves; });
        const std::vector<MeshVertex>& vertices = simpler ? mesh.extra_lods[0].vertices : mesh.vertices;
        const std::vector<uint32_t>& indices = simpler ? mesh.extra_lods[0].indices : mesh.indices;
        corners.clear();
        for (const MeshVertex& v : vertices) corners.push_back(p.transform.transform_point(v.pos));
        for (const SubMesh& s : simpler ? mesh.extra_lods[0].submeshes : mesh.submeshes) {
            if (s.leaves || s.is_decal_overlay) continue;                                              // it falls through the trees
            for (size_t k = s.index_offset; k + 2u < static_cast<size_t>(s.index_offset) + s.index_count && k + 2u < indices.size(); k += 3u) {
                Triangle(corners[indices[k]], corners[indices[k + 1u]], corners[indices[k + 2u]]);
            }
        }
    }
}

float RoofMap::Top(float x, float z) const {
    const int cx = static_cast<int>(std::floor((x - x0_) / kCell)), cz = static_cast<int>(std::floor((z - z0_) / kCell));
    return cx >= 0 && cz >= 0 && cx < w_ && cz < h_ ? top_[static_cast<size_t>(cz) * static_cast<size_t>(w_) + static_cast<size_t>(cx)] : kUnknown;
}

float RoofMap::Lowest(float x0, float z0, float x1, float z1) const {
    const float size = kCell * static_cast<float>(kBlock);
    const int fx = std::max(0, static_cast<int>(std::floor((x0 - x0_) / size))), fz = std::max(0, static_cast<int>(std::floor((z0 - z0_) / size)));
    const int tx = std::min(blocks_w_ - 1, static_cast<int>(std::floor((x1 - x0_) / size))), tz = std::min(blocks_h_ - 1, static_cast<int>(std::floor((z1 - z0_) / size)));
    float low = kUnknown;
    for (int z = fz; z <= tz; ++z) for (int x = fx; x <= tx; ++x) low = std::min(low, lowest_[static_cast<size_t>(z) * static_cast<size_t>(blocks_w_) + static_cast<size_t>(x)]);
    return low;
}

void HolidaySnow::Fall(RenderFrameData& f) {
    if (!level_ || !f.fx.active) return;
    if (!roofs_.ready()) roofs_.Build(*level_);
    if (!roofs_.ready()) level_ = nullptr;
    if (!level_) return;
    const Vec3 cam = f.camera_pos;
    if (roofs_.Lowest(cam.x - 28.0f, cam.z - 28.0f, cam.x + 28.0f, cam.z + 28.0f) > cam.y + 10.0f) return; // deep below ground
    const Vec3 ahead = f.camera_fwd;
    const float narrow_x = std::fabs(f.camera_proj.m[0][0]), narrow_y = std::fabs(f.camera_proj.m[1][1]);
    if (seeds_.empty()) {
        for (const Box& b : kBoxes) {
            for (uint32_t i = 0u; i < b.flakes; ++i) {
                const uint32_t n = static_cast<uint32_t>(seeds_.size()) * 5u;
                seeds_.push_back({ { Hash01(n) * b.wide, Hash01(n + 1u) * b.high, Hash01(n + 2u) * b.wide }, Hash01(n + 3u), 6.2832f * Hash01(n + 4u) });
            }
        }
    }
    const double now = static_cast<double>(f.time_sec);
    const float t = static_cast<float>(std::fmod(now, 3600.0));
    const auto past = [](double way, float size) { const double r = std::fmod(way, static_cast<double>(size)); return static_cast<float>(r < 0.0 ? r + static_cast<double>(size) : r); };
    flakes_.clear();
    order_.clear();
    size_t next_seed = 0u;
    for (const Box& b : kBoxes) {
        // Seen from the low corner of the box, with the wind and four speeds to fall at
        const Vec3 low = cam - Vec3{ 0.5f * b.wide, 0.5f * b.high, 0.5f * b.wide };
        const float east = past(0.32 * now - static_cast<double>(low.x), b.wide), north = past(0.17 * now - static_cast<double>(low.z), b.wide);
        float up[4];
        for (int k = 0; k < 4; ++k) up[k] = past(-(0.65 + 0.18 * k) * now - static_cast<double>(low.y), b.high);
        const auto in_box = [](float at, float size) { return at >= size ? at - size : at; };
        for (uint32_t i = 0u; i < b.flakes; ++i) {
            const Seed& seed = seeds_[next_seed++];
            const float h = seed.size;
            const Vec3 in{ in_box(seed.at.x + east, b.wide), in_box(seed.at.y + up[i & 3u], b.high), in_box(seed.at.z + north, b.wide) };
            const Vec3 to = in - Vec3{ 0.5f * b.wide, 0.5f * b.high, 0.5f * b.wide };
            const float depth = dot(to, ahead);
            if (depth < 0.4f || std::fabs(dot(to, f.camera_right)) * narrow_x > depth + 0.4f || std::fabs(dot(to, f.camera_up)) * narrow_y > depth + 0.4f) continue;
            Vec3 p = low + in;
            const float sway = (0.6f + 0.9f * h) * t + seed.phase;
            p.x += 0.16f * std::sin(sway);
            p.z += 0.13f * std::cos(0.83f * sway);
            if (p.y < roofs_.Top(p.x, p.z)) continue;
            // Nothing begins or ends all of a sudden, and nothing hangs right before the eye
            const float away = length(to), edge = std::min({ 0.5f * b.wide - std::max(std::fabs(to.x), std::fabs(to.z)), 0.5f * b.high - std::fabs(to.y) });
            float seen = saturate(edge / (0.15f * b.wide)) * saturate((away - 0.6f) / 1.6f);
            const float size = 0.010f + 0.011f * h, least = away * 0.00105f; // m; never smaller than a pixel, but fainter
            if (size < least) seen *= size / least;
            if (seen < 0.02f) continue;
            order_.push_back({ depth, static_cast<uint32_t>(flakes_.size()) });
            TcFxQuad& q = flakes_.emplace_back();
            q.pos = p;
            q.half_w = q.half_h = std::max(size, least);
            q.color = { 2.7f, 2.85f, 3.0f }; // light comes through them: before the bright sky they must not look like soot
            q.alpha = 0.5f * seen;
            q.kind = 4.0f; // a soft dot without a picture
            q.level_min = 0.0f;
        }
    }
    if (flakes_.empty()) return;
    std::sort(order_.begin(), order_.end(), [](const Order& a, const Order& b) { return a.depth > b.depth; });
    // Sorted in from the near end: most of what is farther away than the snow stays where it is
    std::vector<TcFxQuad>& all = f.fx.quads;
    const auto depth_of = [&](size_t i) { return i > 0u ? dot(all[i - 1u].pos - cam, ahead) : 1e9f; };
    size_t old = all.size(), left = order_.size();
    all.resize(old + left);
    for (float depth = depth_of(old); left > 0u;) {
        TcFxQuad& to = all[old + left - 1u];
        if (depth <= order_[left - 1u].depth) {
            to = all[--old];
            depth = depth_of(old);
        } else {
            to = flakes_[order_[--left].flake];
        }
    }
}

} // namespace turncoat::render

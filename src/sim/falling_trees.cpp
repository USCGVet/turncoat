#include "falling_trees.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>

namespace turncoat::sim {

namespace {

constexpr float kGravity = 9.81f;
constexpr float kStep = 1.0f / 240.0f;
constexpr float kMiddle = 0.42f;        // of its length: where a tree's weight is
constexpr float kWood = 0.15f;          // half as thick as the trunk
constexpr float kGives = 0.65f;         // how far twigs give way before branches carry
constexpr float kHard = 30.0f, kHardDamp = 4.0f;
constexpr float kUpright = 1.2f;        // a joint this high above the ground: what fell slides off its stump
constexpr float kLongest = 12.0f;       // seconds until it lies still at the latest
constexpr uint32_t kFirstId = 0x3D000000u;

float chance(uint32_t& r) { // 0..1
    r ^= r << 13; r ^= r >> 17; r ^= r << 5;
    return static_cast<float>(r >> 8) * (1.0f / 16777216.0f);
}

} // namespace

void FallingTrees::Build(const LoadedLevel& level) {
    *this = FallingTrees{};
    trees_ = level.destruction.trees;
    outline_.resize(trees_.size());
    for (size_t t = 0u; t < trees_.size(); ++t) {
        for (const DestructTree::Section& s : trees_[t].sections) {
            std::vector<Vec3>& twigs = outline_[t].emplace_back();
            if (s.mesh_id < 0 || static_cast<size_t>(s.mesh_id) >= level.meshes.size()) continue;
            // Per metre of height the vertex that sticks out most, in twelve directions
            const LoadedMesh& m = level.meshes[static_cast<size_t>(s.mesh_id)];
            constexpr int kWays = 12;
            const int floors = std::clamp(static_cast<int>(m.bounds.max_pt.y - m.bounds.min_pt.y) + 1, 1, 64);
            std::vector<int32_t> best(static_cast<size_t>(floors * kWays), -1);
            std::vector<float> far_out(best.size(), -1e9f);
            for (size_t v = 0u; v < m.vertices.size(); ++v) {
                const Vec3& p = m.vertices[v].pos;
                const int f = std::clamp(static_cast<int>(p.y - m.bounds.min_pt.y), 0, floors - 1);
                for (int w = 0; w < kWays; ++w) {
                    const float ang = kTwoPi * static_cast<float>(w) / static_cast<float>(kWays);
                    const float out = p.x * std::cos(ang) + p.z * std::sin(ang);
                    const size_t at = static_cast<size_t>(f * kWays + w);
                    if (out > far_out[at]) { far_out[at] = out; best[at] = static_cast<int32_t>(v); }
                }
            }
            for (int32_t v : best) if (v >= 0) twigs.push_back(m.vertices[static_cast<size_t>(v)].pos);
        }
    }
    is_tree_.assign(level.static_placements.size(), 0u);
    for (size_t p = 0u; p < is_tree_.size(); ++p) {
        const int32_t t = level.static_placements[p].destruct_type;
        if (t >= 0 && static_cast<size_t>(t) < level.destruction.types.size() && level.destruction.types[static_cast<size_t>(t)].tree >= 0) is_tree_[p] = 1u;
    }
}

// What lies between two points; other trees let it through
bool FallingTrees::look(const Vec3& a, const Vec3& b, const ShotWorld& shots, const StaticCollider& ground, Vec3& at, Vec3& normal) const {
    Vec3 end = b;
    bool any = false;
    Vec3 from = a;
    const Vec3 way = normalize(b - a, {0.0f, -1.0f, 0.0f});
    for (int tries = 0; tries < 8; ++tries) {
        ShotHit h;
        if (!shots.Raycast(from, b, h)) break;
        if (h.placement < is_tree_.size() && is_tree_[h.placement] != 0u) {
            from = h.pos + way * 0.05f;
            if (dot(b - from, way) <= 0.0f) break;
            continue;
        }
        at = end = h.pos;
        normal = h.normal;
        any = true;
        break;
    }
    float t = 1.0f;
    Vec3 n{};
    bool station = false;
    if (ground.RaycastGroundAndStations(a, end, t, n, station)) {
        at = lerp(a, end, t);
        normal = dot(n, way) > 0.0f ? -n : n;
        any = true;
    }
    return any;
}

void FallingTrees::look_around(Fallen& f, const ShotWorld& shots, const StaticCollider& ground) const {
    const float tall = static_cast<float>(f.slices);
    Vec3 at{}, n{};
    for (int k = 0; k < kSpots; ++k) {
        const Vec3 p = f.joint + f.dir * static_cast<float>(k - kSpotsBehind);
        const Vec3 top = p + Vec3{0.0f, tall + 1.0f, 0.0f}, deep = p - Vec3{0.0f, 15.0f, 0.0f};
        f.ground[k] = look(top, deep, shots, ground, at, n) ? at.y - f.joint.y : -15.0f;
    }
    f.wall = 1e9f;
    for (float h : {1.5f, 3.0f, 5.0f, 8.0f, 12.0f}) {
        if (h > tall) break;
        const Vec3 a = f.joint + Vec3{0.0f, h, 0.0f};
        if (!look(a, a + f.dir * tall, shots, ground, at, n) || std::fabs(n.y) > 0.6f) continue;
        const float d = dot(at - a, f.dir);
        if (d < f.wall) {
            f.wall = d;
            const int behind = std::clamp(static_cast<int>(d + 1.0f) + kSpotsBehind, 0, kSpots - 1);
            f.wall_top = std::max(h + 0.5f, f.ground[behind]);
        }
    }
}

float FallingTrees::ground_at(const Fallen& f, float x) {
    const float at = std::clamp(x + static_cast<float>(kSpotsBehind), 0.0f, static_cast<float>(kSpots) - 1.001f);
    const int k = static_cast<int>(at);
    const float a = f.ground[k], b = f.ground[k + 1];
    // A step is not a slope
    if (std::fabs(a - b) > 1.5f) return x < f.wall ? std::min(a, b) : (at - static_cast<float>(k) < 0.5f ? a : b);
    return lerp(a, b, at - static_cast<float>(k));
}

void FallingTrees::Add(const DestructionWorld::Fall& fall, const ShotWorld& shots, const StaticCollider& ground) {
    if (fall.tree < 0 || static_cast<size_t>(fall.tree) >= trees_.size()) return;
    const DestructTree& how = trees_[static_cast<size_t>(fall.tree)];
    if (fall.section >= how.sections.size() || how.lies_s <= 1.0f) return;
    Fallen f;
    f.id = next_id_++ & 0xFFFFu;
    f.tree = fall.tree;
    f.stood = fall.world;
    f.joint = fall.world.transform_point(how.sections[fall.section].joint);
    for (uint64_t s = fall.sections; s != 0ull; s &= s - 1ull) {
        const uint32_t k = static_cast<uint32_t>(std::countr_zero(s));
        if (how.sections[k].mesh_id >= 0) f.sections |= 1ull << k;
    }
    if (f.sections == 0ull) return;
    std::vector<Vec3> twigs; // from the joint
    float tall = 1.0f;
    for (uint64_t s = f.sections; s != 0ull; s &= s - 1ull) {
        for (const Vec3& p : outline_[static_cast<size_t>(f.tree)][static_cast<size_t>(std::countr_zero(s))]) {
            twigs.push_back(f.stood.transform_point(p) - f.joint);
            tall = std::max(tall, twigs.back().y);
        }
    }
    f.slices = std::clamp(static_cast<int>(std::ceil(tall)), 1, kSlices);

    // Away from the blow, more or less, and rather not against a wall
    uint32_t r = (fall.placement + 1u) * 2654435761u ^ (fall.section + 1u) * 40503u;
    for (int k = 0; k < 4; ++k) chance(r);
    const Vec3 away = f.joint - fall.from;
    const float wild = chance(r);
    const float yaw = std::hypot(away.x, away.z) > 0.05f ? std::atan2(away.x, away.z) + (wild - 0.5f) : wild * kTwoPi;
    float freest = -1.0f;
    Fallen best = f;
    for (float turn : {0.0f, 0.6f, -0.6f, 1.2f, -1.2f, 1.9f, -1.9f, 2.7f}) {
        f.dir = {std::sin(yaw + turn), 0.0f, std::cos(yaw + turn)};
        look_around(f, shots, ground);
        if (f.wall > freest) { freest = f.wall; best = f; }
        if (freest >= std::min(tall, 10.0f)) break;
    }
    f = best;
    for (float& out : f.reach) out = 0.0f;
    for (const Vec3& p : twigs) {
        const int k = std::clamp(static_cast<int>(p.y), 0, kSlices - 1);
        f.reach[k] = std::max(f.reach[k], dot(p, f.dir));
    }
    f.tip = 0.01f;
    f.turn = 0.12f + 0.2f * std::clamp(fall.impulse / 4000.0f, 0.0f, 1.0f);
    f.roll_to = (chance(r) - 0.5f) * 0.5f;
    f.left = how.lies_s;
    if (fallen_.size() >= kMost) {
        // The one that has been down longest goes
        auto old = std::min_element(fallen_.begin(), fallen_.end(), [](const Fallen& a, const Fallen& b) { return a.left < b.left; });
        old->left = 0.0f;
    }
    fallen_.push_back(f);
}

Vec3 FallingTrees::along(const Fallen& f) { return f.dir * std::sin(f.tip) + Vec3{0.0f, std::cos(f.tip), 0.0f}; }

Mat4 FallingTrees::pose(const Fallen& f) {
    const Vec3 up{0.0f, 1.0f, 0.0f}, side = cross(up, f.dir);
    const Vec3 to_up = along(f), to_dir = f.dir * std::cos(f.tip) - up * std::sin(f.tip);
    const Vec3 of_dir = to_dir * std::cos(f.roll) + side * std::sin(f.roll), of_side = side * std::cos(f.roll) - to_dir * std::sin(f.roll);
    Mat4 m = Mat4::identity();
    const Vec3 axes[3] = {{1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}};
    for (int k = 0; k < 3; ++k) {
        const Vec3 image = of_dir * dot(axes[k], f.dir) + of_side * dot(axes[k], side) + to_up * dot(axes[k], up);
        m.m[k][0] = image.x;
        m.m[k][1] = image.y;
        m.m[k][2] = image.z;
    }
    return f.stood * Mat4::translation(-f.joint) * m * Mat4::translation(f.joint + f.dir * f.x + up * (f.y - f.sunk));
}

// The pole with everything it touches, forces per unit of its mass
void FallingTrees::move(Fallen& f, float dt) const {
    const float tall = static_cast<float>(f.slices), mid = kMiddle * tall, inertia = tall * tall * (1.1f / 12.0f);
    float width = 0.0f;
    int crown = 0;
    for (int k = 0; k < f.slices; ++k) if (f.reach[k] > 0.5f) { width += f.reach[k]; ++crown; }
    const float carriers = std::max(1.0f, 0.6f * static_cast<float>(crown));
    const float soft = crown > 0 ? 0.6f * kGravity / (carriers * 0.45f * width / static_cast<float>(crown)) : kHard;
    const float soft_damp = 1.1f * std::sqrt(soft * carriers) / carriers;

    f.step_left += dt;
    while (f.step_left >= kStep) {
        f.step_left -= kStep;
        const float s = std::sin(f.tip), c = std::cos(f.tip);
        float fx = 0.0f, fy = -kGravity, about_end = kGravity * mid * s, about_middle = 0.0f;
        const auto push = [&](float h, float px, float py) {
            fx += px;
            fy += py;
            about_end += px * h * c - py * h * s;
            about_middle += (px * c - py * s) * (h - mid);
        };
        float met = 0.0f, met_x = 0.0f;
        for (int k = 0; k < f.slices; ++k) {
            const float h = static_cast<float>(k) + 0.5f, x = f.x + h * s, y = f.y + h * c;
            const float vx = f.vx + h * c * f.turn, vy = f.vy - h * s * f.turn;
            const float hangs = f.reach[k] * std::max(0.0f, s), depth = ground_at(f, x) + kWood + hangs - y;
            if (depth > 0.0f && !(k == 0 && f.holds_on)) {
                const float gives = kGives * hangs, hard = std::max(0.0f, depth - gives);
                const float up = std::clamp(soft * std::min(depth, gives) + kHard * hard - (hard > 0.0f ? kHardDamp : soft_damp) * vy, 0.0f, 60.0f);
                push(h, -std::clamp(3.0f * vx, -1.0f, 1.0f) * 0.6f * up, up);
                if (depth > 0.2f * hangs) { met += 1.0f; met_x += x; }
            }
            const float into = x + kWood + (1.0f - kGives) * f.reach[k] * c - f.wall;
            if (into > 0.0f && y < f.wall_top) push(h, -std::clamp(kHard * into + kHardDamp * vx, 0.0f, 60.0f), 0.0f);
        }
        if (!f.holds_on && s > 0.2f) {
            // It may come to lie across its own stump
            const float h = -f.x / s, y = f.y + h * c;
            if (h > 0.0f && h < tall && y < kWood && y > -0.6f) push(h, 0.0f, std::clamp(kHard * (kWood - y) - kHardDamp * (f.vy - h * s * f.turn), 0.0f, 60.0f));
        }
        if (met > 0.0f && !f.touched) f.touched = true;
        if (met > 0.0f) f.touch_x = met_x / met;

        if (f.holds_on) {
            f.turn += about_end / (inertia + mid * mid) * kStep;
            f.tip += f.turn * kStep;
            if (f.ground[kSpotsBehind] < -kUpright && (f.tip > 0.95f || f.touched)) {
                f.holds_on = false;
                f.vx = -0.4f;
            }
        } else {
            float mx = f.x + mid * s, my = f.y + mid * c, vx = f.vx + mid * c * f.turn, vy = f.vy - mid * s * f.turn;
            vx += fx * kStep;
            vy += fy * kStep;
            f.turn += about_middle / inertia * kStep;
            mx += vx * kStep;
            my += vy * kStep;
            f.tip += f.turn * kStep;
            f.x = mx - mid * std::sin(f.tip);
            f.y = my - mid * std::cos(f.tip);
            f.vx = vx - mid * std::cos(f.tip) * f.turn;
            f.vy = vy + mid * std::sin(f.tip) * f.turn;
        }
        f.fastest = std::max(f.fastest, std::fabs(f.turn));
    }
    if (f.touched) f.roll += (f.roll_to - f.roll) * std::min(1.0f, 2.5f * dt);
}

void FallingTrees::Step(float dt, std::vector<TcFxEvent>& effects, std::vector<Leaves>& leaves) {
    const Vec3 up{0.0f, 1.0f, 0.0f};
    const auto each_part = [&](const Fallen& f, auto&& fn) {
        for (uint64_t s = f.sections; s != 0ull; s &= s - 1ull) fn(trees_[static_cast<size_t>(f.tree)].sections[static_cast<size_t>(std::countr_zero(s))].mesh_id);
    };
    for (Fallen& f : fallen_) {
        const DestructTree& how = trees_[static_cast<size_t>(f.tree)];
        if (!f.rests) {
            const bool touched = f.touched;
            f.age += dt;
            move(f, dt);
            if (f.touched && !touched && how.splash != 0u) effects.push_back({how.splash, f.joint + f.dir * f.x + up * f.y, along(f), 1.0f});
            if (f.touched && !f.landed && std::fabs(f.turn) < 0.35f * f.fastest) {
                f.landed = true;
                if (how.lands != 0u) effects.push_back({how.lands, f.joint + f.dir * f.touch_x + up * ground_at(f, f.touch_x), up, 1.0f});
            }
            const bool still = f.touched && std::fabs(f.turn) < 0.012f && std::hypot(f.vx, f.vy) < 0.04f && std::fabs(f.roll_to - f.roll) < 0.01f;
            f.still = still ? f.still + dt : 0.0f;
            if (f.still > 0.5f || f.age > kLongest) {
                f.rests = true;
                const Mat4 lies = pose(f);
                each_part(f, [&](int32_t mesh) { leaves.push_back({mesh, lies, true}); });
            }
            continue;
        }
        const bool there = f.left > 0.0f;
        f.left -= dt;
        if (f.left > 0.0f) continue;
        if (there) {
            const Mat4 lies = pose(f);
            each_part(f, [&](int32_t mesh) { leaves.push_back({mesh, lies, false}); });
        }
        f.sunk = 1.2f * f.left * f.left;
    }
    std::erase_if(fallen_, [](const Fallen& f) { return f.rests && f.sunk > 9.0f; });
}

void FallingTrees::Append(std::vector<MeshInstance>& out) const {
    for (const Fallen& f : fallen_) {
        const Mat4 now = pose(f);
        for (uint64_t s = f.sections; s != 0ull; s &= s - 1ull) {
            const uint32_t k = static_cast<uint32_t>(std::countr_zero(s));
            out.push_back({trees_[static_cast<size_t>(f.tree)].sections[k].mesh_id, kFirstId + f.id * 64u + k, now});
        }
    }
}

} // namespace turncoat::sim

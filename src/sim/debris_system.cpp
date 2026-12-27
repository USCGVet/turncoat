#include "debris_system.h"

#include "ragdoll.h"

#include <algorithm>
#include <cmath>

namespace turncoat::sim {

namespace {

constexpr float kGravity = 9.81f;
constexpr float kStep = 1.0f / 60.0f;

bool ray(const ShotWorld& shots, const StaticCollider& ground, const Vec3& a, const Vec3& b, Vec3& at, Vec3& normal, DebrisSystem::Plane* what = nullptr) {
    ShotHit h;
    const bool any = shots.Raycast(a, b, h);
    Vec3 end = any ? h.pos : b;
    if (any) { at = h.pos; normal = h.normal; }
    if (any && what) {
        what->made_of = h.surface;
        what->placement = h.placement;
        what->piece = h.piece;
    }
    float t = 1.0f;
    Vec3 n{};
    bool station = false;
    if (ground.RaycastGroundAndStations(a, end, t, n, station)) {
        at = lerp(a, end, t);
        normal = dot(n, b - a) > 0.0f ? -n : n;
        if (what) {
            what->made_of = station ? TcSurface::Metal : TcSurface::Grass; // the terrain is the park's
            what->placement = UINT32_MAX;
        }
        return true;
    }
    return any;
}

bool gone(const ShotWorld& shots, uint32_t placement, uint32_t piece) {
    const uint64_t hidden = shots.Hidden(placement);
    return hidden == kAllPiecesHidden || (piece < 64u && ((hidden >> piece) & 1ull) != 0ull);
}

} // namespace

void DebrisSystem::Add(int32_t cluster, const Mat4& world, const Vec3& from, float impulse, uint32_t by, uint8_t team, const Vec3& street) {
    if (cluster < 0 || static_cast<size_t>(cluster) >= clusters_.size()) return;
    const DebrisClusterDef& c = clusters_[static_cast<size_t>(cluster)];
    if (c.pieces.empty()) return;
    Vec3 middle{};
    for (const DebrisPieceDef& d : c.pieces) middle += d.center;
    middle = middle / static_cast<float>(c.pieces.size());
    const auto volume = [](const DebrisPieceDef& d) { return d.half.x * d.half.y * d.half.z; };
    float whole = 1e-6f;
    for (const DebrisPieceDef& d : c.pieces) whole += volume(d);
    const float scale = std::max(0.05f, length(world.up_axis()));
    const Quat rot = rag::quat_of(world);
    // Light things fly further than heavy ones
    const float hit = std::clamp(0.35f * std::sqrt(std::max(0.0f, impulse) / std::max(1.0f, c.mass)), impulse > 900.0f ? 2.2f : 0.0f, 8.0f);
    const bool body = c.pieces.size() == 1u;
    Vec3 across = c.rubble ? normalize(world.forward_axis()) : Vec3{}; // of the wall, away from the blast
    if (dot(world.transform_point(middle) - from, across) < 0.0f) across = -across;

    if (pieces_.size() + c.pieces.size() > kMost) {
        // Those at rest make room first, the farthest from everybody who could see them; then the oldest of those that still fall on somebody.
        // What lies at somebody's feet stays as long as there is anything else.
        constexpr float kAtHand = 40.0f * 40.0f; // m^2
        const auto turn = [&](const Piece& p) { return !p.asleep ? 1 : p.away > kAtHand ? 0 : 2; };
        for (Piece& p : pieces_) {
            p.away = 1e30f;
            for (const Vec3& eye : eyes) p.away = std::min(p.away, distance_sq(p.pos, eye));
        }
        const size_t need = std::min(pieces_.size(), pieces_.size() + c.pieces.size() - kMost + 64u);
        std::nth_element(pieces_.begin(), pieces_.begin() + static_cast<ptrdiff_t>(need == pieces_.size() ? need - 1u : need), pieces_.end(),
                         [&](const Piece& a, const Piece& b) {
                             if (const int x = turn(a), y = turn(b); x != y) return x < y;
                             return a.asleep && a.away != b.away ? a.away > b.away : a.id < b.id;
                         });
        pieces_.erase(pieces_.begin(), pieces_.begin() + static_cast<ptrdiff_t>(need));
    }
    const uint32_t group = next_id_;
    for (const DebrisPieceDef& d : c.pieces) {
        if (d.mesh_id < 0) continue;
        Piece p;
        p.mesh_id = d.mesh_id;
        p.group = group;
        p.id = next_id_++;
        p.center = d.center;
        p.half = {std::max(0.01f, d.half.x * scale), std::max(0.01f, d.half.y * scale), std::max(0.01f, d.half.z * scale)};
        p.scale = scale;
        p.pos = world.transform_point(d.center);
        p.rot = rot;
        p.friction = std::clamp(c.friction, 0.25f, 0.95f);
        p.bounce = std::clamp(c.restitution, 0.05f, 0.45f);
        p.mass = c.mass;
        p.life = c.lifetime;
        p.collides = c.collides;
        p.cluster = static_cast<uint16_t>(cluster);
        p.by = by;
        p.team = team;
        p.weight = c.mass * volume(d) / whole;
        Vec3 fly = length_sq(d.velocity) > 0.01f ? normalize(d.velocity) : normalize(d.center - middle, {0.0f, 1.0f, 0.0f});
        fly = Vec3{fly.x * c.push.x, fly.y * c.push.y, fly.z * c.push.z} * 0.8f +
              Vec3{roll() * c.push_random.x, roll() * c.push_random.y, roll() * c.push_random.z} * 0.35f;
        if (body) fly = {};
        const Vec3 away = normalize(p.pos - from, {0.0f, 1.0f, 0.0f});
        const float d_hit = distance(p.pos, from);
        p.vel = rag::rotate(rot, fly) + away * (hit * (0.75f + 0.25f * roll()) / (1.0f + 0.15f * d_hit * d_hit));
        if (hit > 2.0f) p.vel.y += 0.25f * hit;
        if (c.rubble) {
            // The blast drives a wall out across its own plane, and where the hole ends it crumbles to either side. Hit from the
            // street, half of it comes down there all the same: a front's bricks are its outer layer. The clusters lie on the
            // inner face, a third of a metre behind it
            const float push = std::max(1.0f, 1.2f * hit) * (0.6f + 0.4f * roll());
            const bool back = roll() < (dot(across, street) < -0.5f ? 0.0f : d_hit < 1.5f ? -0.7f : -0.4f);
            p.vel += across * (back ? -push : push) + Vec3{0.0f, 0.4f * hit, 0.0f};
            p.pos += across * (back ? -0.1f : 0.35f);
        }
        const float v = length(p.vel);
        if (v > 13.0f) p.vel = p.vel * (13.0f / v);
        const float turn = 1.2f + 0.9f * std::min(6.0f, v);
        const float size = std::max({p.half.x, p.half.y, p.half.z});
        p.spin = Vec3{roll(), roll(), roll()} * (turn / (0.6f + 2.0f * size));
        pieces_.push_back(p);
    }
}

void DebrisSystem::Push(const Vec3& pos, float radius, float impulse) {
    for (Piece& p : pieces_) {
        if (distance_sq(p.pos + Vec3{0.0f, 0.1f, 0.0f}, pos) > radius * radius) continue;
        const float x = roll(), y = roll(), z = roll();
        Blow(p, pos, radius, impulse, {x, y, z});
    }
}

void DebrisSystem::Blow(Piece& p, const Vec3& pos, float radius, float impulse, const Vec3& turn) {
    const Vec3 to = p.pos + Vec3{0.0f, 0.1f, 0.0f} - pos;
    const float d = length(to);
    if (d > radius) return;
    const float v = std::clamp(0.35f * std::sqrt(impulse / std::max(1.0f, p.mass)), 0.5f, 8.0f) * (1.0f - d / radius);
    if (p.asleep && v < 0.25f) return;
    p.vel += normalize(to, {0.0f, 1.0f, 0.0f}) * v + Vec3{0.0f, 0.4f * v, 0.0f};
    p.spin += turn * (2.0f * v);
    p.asleep = false;
    p.still = p.awake = 0.0f;
    p.floor.valid = false;
}

void DebrisSystem::WakeIfNothingBelow(Piece& p, const ShotWorld& shots, const StaticCollider& ground) {
    if (!p.asleep || !p.floor.valid) return;
    const Plane now = floor_under(p, length(p.half) + 0.05f, shots, ground);
    if (now.valid && std::fabs(now.at.y - p.floor.at.y) < 0.03f) return;
    p.asleep = false;
    p.still = p.awake = 0.0f;
    p.floor = now;
    p.floor_seen = p.pos;
}

// A box against a plane: the corners behind it are pushed back out, together as one contact.
bool DebrisSystem::against(Piece& p, const Plane& plane) {
    const Vec3 ax = rag::rotate(p.rot, {p.half.x, 0.0f, 0.0f}), ay = rag::rotate(p.rot, {0.0f, p.half.y, 0.0f}), az = rag::rotate(p.rot, {0.0f, 0.0f, p.half.z});
    const float mid = dot(p.pos - plane.at, plane.n);
    Vec3 sum{}, touching[8];
    float weight = 0.0f, deepest = 0.0f;
    int n = 0;
    const int corners = p.gun ? 16 : 8; // a gun is no box: blunt at its sides, sharp at sight and magazine
    for (int k = 0; k < corners; ++k) {
        float x = (k & 1) ? 1.0f : -1.0f, y = (k & 2) ? 1.0f : -1.0f;
        if (p.gun) (((k & 8) != 0) ? x : y) *= 0.3f;
        const Vec3 r = ax * x + ay * y + az * ((k & 4) ? 1.0f : -1.0f);
        const float d = mid + dot(r, plane.n);
        if (d >= 0.004f) continue;
        const float w = 0.004f - d;
        sum += r * w;
        weight += w;
        deepest = std::max(deepest, -d);
        if (!p.gun) touching[n++] = r;
    }
    if (weight <= 0.0f) return false;
    if (p.gun) push_out(p, sum / weight, plane.n, deepest);
    else strike(p, touching, n, plane.n, deepest);
    return true;
}

// A box on several corners. Each takes its own blow: with one blow for all of them, in their middle, it loses nothing when it
// tips from edge to edge and rocks on the spot for ever.
void DebrisSystem::strike(Piece& p, const Vec3* r, int count, const Vec3& n, float deepest) {
    const Vec3 h = p.half;
    const Vec3 ii = {3.0f / (h.y * h.y + h.z * h.z), 3.0f / (h.x * h.x + h.z * h.z), 3.0f / (h.x * h.x + h.y * h.y)}; // mass 1
    const Quat back = rag::inverse(p.rot);
    const auto turn = [&](const Vec3& t) {
        const Vec3 l = rag::rotate(back, t);
        return rag::rotate(p.rot, {l.x * ii.x, l.y * ii.y, l.z * ii.z});
    };
    float wanted[8], pressed[8] = {}, per_n[8];
    for (int k = 0; k < count; ++k) {
        const float into = dot(p.vel + cross(p.spin, r[k]), n);
        wanted[k] = into < -0.8f ? -p.bounce * into : 0.0f;
        per_n[k] = 1.0f + dot(n, cross(turn(cross(r[k], n)), r[k]));
        p.hit = std::max(p.hit, -into);
    }
    p.slide = std::max(p.slide, length(p.vel - n * dot(p.vel, n)));
    for (int pass = 0; pass < 4; ++pass) {
        for (int k = 0; k < count; ++k) {
            const float into = dot(p.vel + cross(p.spin, r[k]), n);
            const float more = std::max(-pressed[k], (wanted[k] - into) / per_n[k]);
            pressed[k] += more;
            p.vel += n * more;
            p.spin += turn(cross(r[k], n * more));
            const Vec3 v = p.vel + cross(p.spin, r[k]);
            const Vec3 slide = v - n * dot(v, n);
            const float s = length(slide);
            if (s < 1e-4f || pressed[k] <= 0.0f) continue;
            const Vec3 t = slide / s;
            const float jt = std::min(0.25f * p.friction * pressed[k] + 0.001f, s / (1.0f + dot(t, cross(turn(cross(r[k], t)), r[k])))); // a quarter in each pass
            p.vel -= t * jt;
            p.spin -= turn(cross(r[k], t * jt));
        }
    }
    if (deepest > 0.002f) p.pos += n * (0.6f * (deepest - 0.002f));
}

// A gun across steps: every part of it has a floor of its own.
bool DebrisSystem::on_steps(Piece& p) {
    const Vec3 ax = rag::rotate(p.rot, {p.half.x, 0.0f, 0.0f}), ay = rag::rotate(p.rot, {0.0f, p.half.y, 0.0f}), az = rag::rotate(p.rot, {0.0f, 0.0f, p.half.z});
    Vec3 corner[8]; // of its cross-section
    for (int k = 0; k < 8; ++k) corner[k] = ax * ((k & 1 ? 1.0f : -1.0f) * (k & 4 ? 0.3f : 1.0f)) + ay * ((k & 2 ? 1.0f : -1.0f) * (k & 4 ? 1.0f : 0.3f));
    Vec3 sum{};
    float weight = 0.0f, deepest = 0.0f;
    for (int i = 0; i < 7; ++i) {
        const Vec3 along = az * (static_cast<float>(i - 3) / 3.0f);
        if (p.pos.y + along.y < p.floor.y[i] - 0.3f) continue; // so high up it is no step but something it lies next to
        for (const Vec3& c : corner) {
            const Vec3 r = along + c;
            const float d = p.pos.y + r.y - p.floor.y[i];
            if (d >= 0.004f) continue;
            const float w = 0.004f - d;
            sum += r * w;
            weight += w;
            deepest = std::max(deepest, -d);
        }
    }
    if (weight <= 0.0f) return false;
    push_out(p, sum / weight, {0.0f, 1.0f, 0.0f}, deepest);
    return true;
}

// Contact at `r` from the middle of the piece: stops what goes into the surface, slows down what slides along it.
void DebrisSystem::push_out(Piece& p, const Vec3& r, const Vec3& n, float deepest) {
    // Inverse inertia of the box, mass 1
    const Vec3 h = p.half;
    const Vec3 ii = {3.0f / (h.y * h.y + h.z * h.z), 3.0f / (h.x * h.x + h.z * h.z), 3.0f / (h.x * h.x + h.y * h.y)};
    const auto turn = [&](const Vec3& t) { // torque -> change of spin
        const Vec3 l = rag::rotate(rag::inverse(p.rot), t);
        return rag::rotate(p.rot, {l.x * ii.x, l.y * ii.y, l.z * ii.z});
    };
    const Vec3 v = p.vel + cross(p.spin, r);
    const float into = dot(v, n);
    p.hit = std::max(p.hit, -into);
    p.slide = std::max(p.slide, length(p.vel - n * dot(p.vel, n)));
    if (into < 0.0f) {
        const float e = into < -0.8f ? p.bounce : 0.0f;
        const float jn = -(1.0f + e) * into / (1.0f + dot(n, cross(turn(cross(r, n)), r)));
        p.vel += n * jn;
        p.spin += turn(cross(r, n * jn));
        const Vec3 v2 = p.vel + cross(p.spin, r);
        const Vec3 slide = v2 - n * dot(v2, n);
        const float s = length(slide);
        if (s > 1e-4f) {
            const Vec3 t = slide / s;
            const float jt = std::min(p.friction * jn + 0.004f, s / (1.0f + dot(t, cross(turn(cross(r, t)), r))));
            p.vel -= t * jt;
            p.spin -= turn(cross(r, t * jt));
        }
    }
    if (deepest > 0.002f) p.pos += n * (0.6f * (deepest - 0.002f));
}

// What is below it. A gun is longer than a step is deep, so on stairs it needs to know more than the height in the middle.
DebrisSystem::Plane DebrisSystem::floor_under(const Piece& p, float drop, const ShotWorld& shots, const StaticCollider& ground) {
    const Vec3 mid = p.pos + Vec3{0.0f, std::min({0.03f, p.half.x, p.half.y, p.half.z}), 0.0f};
    Plane f;
    f.valid = ray(shots, ground, mid, p.pos - Vec3{0.0f, drop, 0.0f}, f.at, f.n, &f);
    if (!p.gun) return f;
    f.along = rag::rotate(p.rot, {0.0f, 0.0f, 1.0f});
    const Vec3 flat{f.along.x * p.half.z, 0.0f, f.along.z * p.half.z};
    if (!f.valid || f.n.y < 0.5f || length(flat) < 0.15f) return f;
    const float slope = -dot(f.n, flat) / f.n.y;
    f.y[3] = f.at.y;
    for (int side = -1; side <= 1; side += 2) {
        float last = f.at.y;
        Vec3 was = mid;
        bool more = true;
        for (int k = 1; k <= 3; ++k) {
            const float t = static_cast<float>(side * k) / 3.0f;
            const Vec3 at = p.pos + flat * t;
            const Vec3 from{at.x, last + 0.42f, at.z};
            float& y = f.y[3 + side * k];
            y = -1e6f;
            Vec3 hit{}, n{};
            if (more && ray(shots, ground, was, from, hit, n)) more = false; // it lies at a wall
            else if (more && !ray(shots, ground, from, {at.x, last - 0.6f, at.z}, hit, n)) { more = false; f.uneven = true; } // and here over an edge
            if (!more) continue;
            y = last = hit.y;
            was = from;
            if (std::fabs(y - f.at.y - slope * t) > 0.03f) f.uneven = true;
        }
    }
    return f;
}

void DebrisSystem::step_piece(Piece& p, float dt, const ShotWorld& shots, const StaticCollider& ground) {
    p.vel.y -= kGravity * dt;
    p.vel = p.vel * (1.0f / (1.0f + 0.12f * dt));
    p.spin = p.spin * (1.0f / (1.0f + 0.5f * dt));
    const float turn = length(p.spin);
    if (turn > 25.0f) p.spin = p.spin * (25.0f / turn);
    const Vec3 move = p.vel * dt;
    const float len = length(move);
    const float thin = std::min({p.half.x, p.half.y, p.half.z}), size = length(p.half);
    if (!p.collides) {
        p.pos += move;
        p.rot = rag::turned(p.rot, p.spin * dt);
        return;
    }
    Plane wall;
    if (len > 1e-5f) {
        const Vec3 dir = move / len;
        wall.valid = ray(shots, ground, p.pos, p.pos + dir * (len + std::max(thin, 0.02f)), wall.at, wall.n, &wall);
        if (wall.valid) {
            const float room = std::max(0.0f, dot(wall.at - p.pos, dir) - thin * 0.5f);
            p.pos += dir * std::min(len, room);
        } else {
            p.pos += move;
        }
    }
    p.rot = rag::turned(p.rot, p.spin * dt);
    const bool turned = p.gun && p.floor.valid && dot(rag::rotate(p.rot, {0.0f, 0.0f, 1.0f}), p.floor.along) < 0.99f;
    const bool higher = wall.valid && wall.n.y > 0.5f && (!p.floor.valid || wall.at.y > p.floor.at.y + 0.01f); // something has come up below it since
    if (!p.floor.valid || turned || higher || distance_sq(p.pos, p.floor_seen) > 0.0016f + 0.02f * thin) {
        p.floor = floor_under(p, size + 0.05f + len, shots, ground);
        p.floor_seen = p.pos;
    }
    bool rests = false;
    if (p.floor.valid) {
        const bool met = p.floor.uneven ? on_steps(p) : against(p, p.floor);
        rests = met && (p.floor.uneven || p.floor.n.y > 0.5f);
        if (met) { p.on = p.floor.made_of; p.on_n = p.floor.n; }
    }
    if (wall.valid && dot(wall.n, p.floor.n) < 0.95f && against(p, wall)) { p.on = wall.made_of; p.on_n = wall.n; }
    if (rests) {
        p.spin = p.spin * (1.0f / (1.0f + 3.0f * dt));
        bool moving = length_sq(p.vel) + length_sq(p.spin) * size * size > 0.09f;
        if (p.gun) { // on the edges of steps it may tremble on the spot
            const Vec3 along = rag::rotate(p.rot, {0.0f, 0.0f, 1.0f});
            moving = distance_sq(p.pos, p.still_at) > 0.0006f || dot(along, p.still_along) < 0.996f;
            if (moving) {
                p.still_at = p.pos;
                p.still_along = along;
            }
        }
        p.still = moving ? 0.0f : p.still + dt;
        if (p.still > (p.gun ? 0.5f : 0.35f)) {
            p.asleep = true;
            p.vel = p.spin = {};
        }
    } else {
        p.still = 0.0f;
    }
}

void DebrisSystem::Move(Piece& p, float dt, const ShotWorld& shots, const StaticCollider& ground) {
    p.age += dt;
    p.hit = p.slide = 0.0f;
    p.on = TcSurface::Count;
    if (p.asleep) {
        if (!p.floor.valid || p.floor.placement == UINT32_MAX || !gone(shots, p.floor.placement, p.floor.piece)) return;
        p.asleep = p.floor.valid = false; // what it lay on has been shot away
        p.still = p.awake = 0.0f;
    }
    p.awake += dt;
    if (p.awake > (p.gun ? 20.0f : 8.0f) && p.vel.y > -3.0f) { p.asleep = true; p.vel = p.spin = {}; return; } // it may tremble for ever otherwise
    const int n = std::clamp(static_cast<int>(std::ceil(dt / kStep - 0.01f)), 1, 4);
    for (int k = 0; k < n && !p.asleep; ++k) step_piece(p, dt / static_cast<float>(n), shots, ground);
}

Mat4 DebrisSystem::World(const Piece& p, float scale) {
    return Mat4::translation(-p.center) * Mat4::scale({scale, scale, scale}) * rag::matrix_of(p.rot, p.pos);
}

void DebrisSystem::Step(float dt, const ShotWorld& shots, const StaticCollider& ground, ThreadPool* pool) {
    if (pieces_.empty()) return;
    const auto run = [&](uint32_t, uint32_t b, uint32_t e) {
        for (uint32_t i = b; i < e; ++i) Move(pieces_[i], dt, shots, ground);
    };
    if (pool) pool->parallel_for(static_cast<uint32_t>(pieces_.size()), 32u, run);
    else run(0u, 0u, static_cast<uint32_t>(pieces_.size()));
    burst_pieces();
    std::erase_if(pieces_, [&](const Piece& p) {
        return (p.burst && clusters_[p.cluster].gone) || (p.life > 0.0f && p.age > p.life) || p.pos.y < -200.0f || (!p.collides && p.age > 3.0f) || !std::isfinite(p.pos.x + p.pos.y + p.pos.z);
    });
}

// Panes shatter into shards, and the shards into nothing once they reach the floor. Of a house front that comes down the
// first piece to land takes along whoever stands there.
void DebrisSystem::burst_pieces() {
    for (Piece& p : pieces_) {
        const DebrisClusterDef& c = clusters_[p.cluster];
        if (c.bursts_at < 0.0f || p.burst || p.on == TcSurface::Count || p.hit < c.bursts_at) continue;
        p.burst = true;
        if (c.burst_fx != 0u) burst_effects_.push_back({c.burst_fx, p.pos, p.on_n, 1.0f});
        if (c.burst < 0) continue;
        if (c.burst_once && p.group_burst) continue;
        for (Piece& o : pieces_) o.group_burst = o.group_burst || o.group == p.group;
        burst_blasts_.push_back(p);
    }
}

void DebrisSystem::Touches(const Vec3& ears, float reach, std::vector<TcLooseTouch>& out) const {
    for (const Piece& p : pieces_) {
        if (p.on == TcSurface::Count || p.asleep || distance_sq(p.pos, ears) > reach * reach) continue;
        const uint32_t sound = clusters_[p.cluster].sounds[static_cast<size_t>(p.on)];
        if (sound != 0u && (p.hit > 0.5f || p.slide > 0.25f)) out.push_back({p.id, sound, p.pos, p.hit, p.slide});
    }
}

void DebrisSystem::Append(std::vector<MeshInstance>& out) const {
    out.reserve(out.size() + pieces_.size());
    for (const Piece& p : pieces_) {
        const float s = p.life > 0.0f ? p.scale * std::clamp((p.life - p.age) * 2.5f, 0.02f, 1.0f) : p.scale; // shrinks away at the end
        MeshInstance m;
        m.mesh_id = p.mesh_id;
        m.id = p.id;
        m.world = World(p, s);
        out.push_back(m);
    }
}

} // namespace turncoat::sim

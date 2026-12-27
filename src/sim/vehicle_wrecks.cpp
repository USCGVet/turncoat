#include "vehicle_wrecks.h"

#include "player_and_vehicles.h"
#include "ragdoll.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace turncoat::sim {
namespace {

uint64_t next(uint64_t& s) {
    s ^= s << 13; s ^= s >> 7; s ^= s << 17;
    return s;
}
float roll01(uint64_t& s) { return static_cast<float>(next(s) >> 40) * (1.0f / 16777216.0f); }
float roll(uint64_t& s) { return roll01(s) * 2.0f - 1.0f; }

struct Contact {
    Vec3 r{}, n{};
    float depth = 0.0f, bounce = 0.0f, pressed = 0.0f;
};

float ground(const TerrainData& terrain, const StaticCollider* solid, float x, float z, float y, float up) {
    return solid ? solid->SampleSupportHeight(terrain, x, z, y, up) : sample_terrain_exact(terrain, x, z);
}

} // namespace

Mat4 VehicleWrecks::Piece::world() const {
    Mat4 m = rot.to_mat4();
    for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c) m.m[r][c] *= scale;
    const Vec3 at = pos - rag::rotate(rot, centre * scale);
    m.m[3][0] = at.x; m.m[3][1] = at.y; m.m[3][2] = at.z;
    return m;
}

VehicleWrecks::Shape VehicleWrecks::fill(const LoadedMesh& mesh) {
    Shape s;
    if (!mesh.bounds.valid()) return s;
    s.low = mesh.bounds.min_pt - Vec3{ 0.5f * kCell, 0.5f * kCell, 0.5f * kCell };
    const Vec3 size = mesh.bounds.max_pt - s.low;
    s.nx = clamp_val(static_cast<int32_t>(size.x / kCell) + 1, 1, 96);
    s.ny = clamp_val(static_cast<int32_t>(size.y / kCell) + 1, 1, 64);
    s.nz = clamp_val(static_cast<int32_t>(size.z / kCell) + 1, 1, 128);
    s.bits.assign((static_cast<size_t>(s.nx) * static_cast<size_t>(s.ny) * static_cast<size_t>(s.nz) + 63u) / 64u, 0ull);
    const auto mark = [&](const Vec3& p) {
        const Vec3 q = (p - s.low) * (1.0f / kCell);
        s.set(clamp_val(static_cast<int32_t>(q.x), 0, s.nx - 1), clamp_val(static_cast<int32_t>(q.y), 0, s.ny - 1),
              clamp_val(static_cast<int32_t>(q.z), 0, s.nz - 1));
    };
    // The coarsest level of detail that still has the shape
    const std::vector<MeshVertex>* v = &mesh.vertices;
    const std::vector<uint32_t>* ix = &mesh.indices;
    if (!mesh.extra_lods.empty() && mesh.extra_lods[0].valid()) { v = &mesh.extra_lods[0].vertices; ix = &mesh.extra_lods[0].indices; }
    for (size_t i = 0; i + 2u < ix->size(); i += 3u) {
        const Vec3 a = (*v)[(*ix)[i]].pos, b = (*v)[(*ix)[i + 1u]].pos, c = (*v)[(*ix)[i + 2u]].pos;
        const float longest = std::sqrt(std::max({ length_sq(b - a), length_sq(c - a), length_sq(c - b) }));
        const int n = clamp_val(static_cast<int>(longest / (0.6f * kCell)) + 1, 1, 64);
        for (int x = 0; x <= n; ++x) {
            for (int y = 0; x + y <= n; ++y) {
                mark(a + (b - a) * (static_cast<float>(x) / static_cast<float>(n)) + (c - a) * (static_cast<float>(y) / static_cast<float>(n)));
            }
        }
    }
    return s;
}

void VehicleWrecks::SetVehicles(const std::vector<VehicleDamageDef>& vehicles, const std::vector<LoadedMesh>& meshes) {
    pieces_.clear();
    shapes_.clear();
    defs_ = vehicles;
    for (VehicleDamageDef& d : defs_) {
        const auto number = [](std::vector<VehicleFire>& fires) { 
            for (VehicleFire& f : fires) {
                f.fx = TcName(f.effect);
                f.flames = f.effect.find("fire") != std::string::npos;
            }
        };
        for (auto& s : d.stage) number(s);
        for (VehicleWreckPiece& p : d.pieces) number(p.fires);
    }
    shape_of_.assign(defs_.size(), {});
    for (size_t v = 0; v < defs_.size(); ++v) {
        shape_of_[v].assign(defs_[v].pieces.size(), -1);
        for (size_t p = 0; p < defs_[v].pieces.size(); ++p) {
            const VehicleWreckPiece& d = defs_[v].pieces[p];
            if (d.debris || d.mesh_id < 0 || static_cast<size_t>(d.mesh_id) >= meshes.size()) continue;
            shape_of_[v][p] = static_cast<int32_t>(shapes_.size());
            shapes_.push_back(fill(meshes[static_cast<size_t>(d.mesh_id)]));
        }
    }
}

void VehicleWrecks::add(const Start& s, const VehicleDamageDef& def, size_t index, uint64_t& rng) {
    const VehicleWreckPiece& d = def.pieces[index];
    if (d.mesh_id < 0 || !d.box.valid()) return;
    Piece p;
    p.def = &d;
    p.shape = shape_of_[static_cast<size_t>(s.damage)][index];
    p.id = next_id_++ & 0x3FFFFFu;
    p.vehicle = s.vehicle;
    const Mat4 at = d.at * s.body;
    p.scale = length(Vec3{ at.m[0][0], at.m[0][1], at.m[0][2] });
    p.rot = rag::quat_of(at);
    const Vec3 size = (d.box.max_pt - d.box.min_pt) * p.scale;
    p.centre = d.box.center();
    if (!d.debris) p.centre.y -= 0.12f * (d.box.max_pt.y - d.box.min_pt.y); // floor pan, engine and tracks are down there
    p.pos = at.transform_point(p.centre);
    const float w = d.mass / 12.0f;
    // Never thinner than 40 cm, a sheet of metal would spin like a top
    const Vec3 sq{ std::max(size.x, 0.4f) * std::max(size.x, 0.4f), std::max(size.y, 0.4f) * std::max(size.y, 0.4f), std::max(size.z, 0.4f) * std::max(size.z, 0.4f) };
    p.heavy = { w * (sq.y + sq.z), w * (sq.x + sq.z), w * (sq.x + sq.y) };
    p.radius = 0.0f;
    for (const Vec3& c : d.corners) p.radius = std::max(p.radius, length(c - p.centre) * p.scale);
    p.dice = static_cast<uint16_t>(1u << (next(rng) & 15u));

    const Vec3 middle = s.body.translation_part();
    p.vel = s.vel + cross(s.spin, p.pos - middle);
    p.spin = s.spin;
    if (s.calm) {
        if (d.debris) p.pos += Vec3{ roll(rng) * 1.5f, 0.0f, roll(rng) * 1.5f };
    } else if (d.debris) {
        // The blast of the vehicle: 200 N s, more than enough for what weighs so little
        const Vec3 away = normalize(p.pos - middle + Vec3{ roll(rng) * 0.5f, 0.6f + roll01(rng), roll(rng) * 0.5f });
        p.vel += away * (def.blast_impulse / std::max(d.mass, 20.0f) * (0.6f + 0.7f * roll01(rng))) + s.body.transform_dir(d.velocity) * 2.0f;
        p.spin += Vec3{ roll(rng), roll(rng), roll(rng) } * 5.0f;
    } else {
        const float up = deg_to_rad(lerp(d.up_deg[0], d.up_deg[1], roll01(rng))), side = deg_to_rad(lerp(d.side_deg[0], d.side_deg[1], roll01(rng)));
        const Vec3 way = s.body.transform_dir({ std::sin(side) * std::cos(up), std::sin(up), std::cos(side) * std::cos(up) });
        const Vec3 push = normalize(way) * std::min(lerp(d.push[0], d.push[1], roll01(rng)), 22.0f * d.mass); // some of TC's weigh next to nothing
        p.vel += push * (1.0f / d.mass);
        // It is pushed at the origin of its mesh, not in the middle
        const Vec3 turn = cross(rag::rotate(p.rot, p.centre * -p.scale), push);
        const Vec3 mine = rag::rotate(rag::inverse(p.rot), turn);
        Vec3 spin = rag::rotate(p.rot, { mine.x / p.heavy.x, mine.y / p.heavy.y, mine.z / p.heavy.z });
        spin += Vec3{ roll(rng), roll(rng) * 0.6f, roll(rng) } * (0.06f * length(push) / d.mass);
        if (const float l = length(spin); l > 6.0f) spin *= 6.0f / l;
        p.spin += spin;
    }
    pieces_.push_back(p);
}

void VehicleWrecks::make_room() {
    for (const bool debris : { false, true }) {
        const size_t most = debris ? kMostDebris : kMostPieces;
        size_t n = static_cast<size_t>(std::count_if(pieces_.begin(), pieces_.end(), [&](const Piece& p) { return p.def->debris == debris; }));
        for (size_t i = 0; i < pieces_.size() && n > most;) { // in the order they came
            if (pieces_[i].def->debris == debris) { pieces_.erase(pieces_.begin() + static_cast<std::ptrdiff_t>(i)); --n; }
            else ++i;
        }
    }
}

void VehicleWrecks::Clear(const Vec3& at, float radius) {
    std::erase_if(pieces_, [&](const Piece& p) {
        const float x = p.pos.x - at.x, z = p.pos.z - at.z, r = radius + 0.6f * p.radius;
        return x * x + z * z < r * r && std::fabs(p.pos.y - at.y) < 8.0f;
    });
}

bool VehicleWrecks::BreakUp(const Start& s) {
    const VehicleDamageDef* def = Find(s.damage);
    if (!def || !def->breaks_up()) return false;
    uint64_t rng = s.seed | 1ull;
    for (int i = 0; i < 4; ++i) next(rng);
    const size_t first = pieces_.size();
    for (size_t i = 0; i < def->pieces.size(); ++i) {
        bool gone = false; // shot off earlier
        for (size_t k = 0; k < def->parts.size(); ++k) gone |= def->parts[k].piece == static_cast<int16_t>(i) && ((s.lost >> k) & 1ull);
        if (!gone) add(s, *def, i, rng);
    }
    // TC throws dice for every piece, and now and then none of them burns: then the heaviest one that could does
    Piece* lit = nullptr;
    bool burns = false;
    for (size_t i = first; i < pieces_.size() && !burns; ++i) {
        for (const VehicleFire& f : pieces_[i].def->fires) {
            if (!f.flames || f.when == 0u) continue;
            burns |= (f.when & pieces_[i].dice) != 0u;
            if (!lit || pieces_[i].def->mass > lit->def->mass) lit = &pieces_[i];
        }
    }
    if (!burns && lit) {
        for (const VehicleFire& f : lit->def->fires) if (f.flames && f.when != 0u) { lit->dice = static_cast<uint16_t>(f.when & (~f.when + 1u)); break; }
    }
    make_room();
    return true;
}

void VehicleWrecks::Drop(const Start& s, int32_t piece) {
    const VehicleDamageDef* def = Find(s.damage);
    if (!def || piece < 0 || static_cast<size_t>(piece) >= def->pieces.size()) return;
    uint64_t rng = s.seed | 1ull;
    for (int i = 0; i < 4; ++i) next(rng);
    add(s, *def, static_cast<size_t>(piece), rng);
    make_room();
}

void VehicleWrecks::Push(const Vec3& pos, float radius, float impulse, int32_t except) {
    for (Piece& p : pieces_) {
        if (except >= 0 && p.vehicle == except && p.age < 0.5f) continue;
        const Vec3 away = p.pos - pos;
        const float d = std::max(0.0f, length(away) - 0.5f * p.radius);
        if (d >= radius) continue;
        const float speed = impulse * (1.0f - d / radius) / std::max(p.def->mass, 8.0f);
        if (speed < 0.05f) continue;
        p.asleep = false;
        p.still = 0.0f;
        p.vel += normalize(away + Vec3{ 0.0f, 0.5f * p.radius, 0.0f }) * std::min(speed, 14.0f);
        const float turn = std::min(speed, 8.0f) / std::max(p.radius, 0.3f);
        p.spin += cross(normalize(away), Vec3{ 0.0f, 1.0f, 0.0f }) * -turn;
    }
}

// One rigid body on the ground and against walls. Its corners are what touches.
void VehicleWrecks::move(Piece& p, float dt, const TerrainData& terrain, const StaticCollider* solid) {
    const VehicleWreckPiece& d = *p.def;
    const float inv = 1.0f / d.mass;
    const auto turn_of = [&](const Vec3& t) { // angular speed that a turning impulse causes
        const Vec3 m = rag::rotate(rag::inverse(p.rot), t);
        return rag::rotate(p.rot, { m.x / p.heavy.x, m.y / p.heavy.y, m.z / p.heavy.z });
    };
    const size_t corners = std::min<size_t>(d.corners.size(), d.debris ? 10u : 26u);
    const size_t stride = std::max<size_t>(1u, d.corners.size() / std::max<size_t>(corners, 1u));
    const float grip = clamp_val(std::sqrt(d.friction), 0.45f, 1.2f);

    // Walls near it, looked for once: from its middle to every corner
    struct Wall { Vec3 at, n; size_t corner; };
    std::array<Wall, 8> walls;
    size_t wall_count = 0u;
    if (solid && !solid->Empty()) {
        for (size_t c = 0; c < d.corners.size() && wall_count < walls.size(); c += stride) {
            const Vec3 r = rag::rotate(p.rot, (d.corners[c] - p.centre) * p.scale) + p.vel * dt;
            float t = 0.0f;
            Vec3 n{};
            if (!solid->RaycastSegment(p.pos, p.pos + r, t, n) || std::fabs(n.y) > 0.6f) continue;
            n = normalize(Vec3{ n.x, 0.0f, n.z }, { 1.0f, 0.0f, 0.0f });
            if (dot(n, r) > 0.0f) continue;
            walls[wall_count++] = { p.pos + r * t, n, c };
        }
    }

    p.hit = 0.0f;
    p.touching = false;
    const int steps = clamp_val(static_cast<int>(std::ceil(dt * 90.0f)), 1, 8);
    const float h = dt / static_cast<float>(steps);
    for (int s = 0; s < steps; ++s) {
        p.wet = terrain.valid() ? clamp_val((terrain.water_height - (p.pos.y - 0.5f * p.radius)) / std::max(p.radius, 0.2f), 0.0f, 1.0f) : 0.0f;
        p.vel.y -= 9.81f * h * (1.0f - 0.75f * p.wet);
        const float drag = 0.02f + 1.6f * p.wet;
        p.vel *= std::exp(-drag * h);
        p.spin *= std::exp(-(d.spin_damping + 0.1f + 1.5f * p.wet) * h);

        std::array<Contact, 34> contacts;
        size_t n = 0u;
        const float up = std::max(0.6f, -p.vel.y * h * 1.5f);
        if (p.pos.y - p.radius < ground(terrain, solid, p.pos.x, p.pos.z, p.pos.y, up) + 1.5f) {
            for (size_t c = 0; c < d.corners.size() && n < 26u; c += stride) {
                const Vec3 r = rag::rotate(p.rot, (d.corners[c] - p.centre) * p.scale);
                const Vec3 at = p.pos + r;
                const float y = ground(terrain, solid, at.x, at.z, at.y, up);
                if (y - at.y < -0.01f) continue;
                Contact& k = contacts[n++];
                k.r = r;
                k.depth = y - at.y;
                const float dx = ground(terrain, solid, at.x + 0.3f, at.z, at.y, up) - y, dz = ground(terrain, solid, at.x, at.z + 0.3f, at.y, up) - y;
                k.n = std::fabs(dx) < 0.35f && std::fabs(dz) < 0.35f ? normalize(Vec3{ -dx, 0.3f, -dz }) : Vec3{ 0.0f, 1.0f, 0.0f };
            }
        }
        for (size_t w = 0; w < wall_count; ++w) {
            const Vec3 r = rag::rotate(p.rot, (d.corners[walls[w].corner] - p.centre) * p.scale);
            const float depth = dot(walls[w].at - (p.pos + r), walls[w].n);
            if (depth < -0.01f) continue;
            contacts[n++] = { r, walls[w].n, std::min(depth, 0.5f) };
        }
        if (n != 0u) {
            p.touching = true;
            float deepest = 0.0f;
            Vec3 out{};
            for (size_t i = 0; i < n; ++i) {
                Contact& k = contacts[i];
                const float into = -dot(p.vel + cross(p.spin, k.r), k.n);
                if (into > 1.2f) k.bounce = into * d.bounce * 0.4f; // steel on earth
                if (into > p.hit) { p.hit = into; p.hit_at = p.pos + k.r; }
                if (k.depth > deepest) { deepest = k.depth; out = k.n; }
            }
            for (int it = 0; it < 6; ++it) {
                for (size_t i = 0; i < n; ++i) {
                    Contact& k = contacts[i];
                    Vec3 v = p.vel + cross(p.spin, k.r);
                    const float vn = dot(v, k.n);
                    const float want = std::max(k.bounce, clamp_val((k.depth - 0.015f) * 5.0f, 0.0f, 0.5f));
                    const float mn = inv + dot(k.n, cross(turn_of(cross(k.r, k.n)), k.r));
                    const float before = k.pressed;
                    k.pressed = std::max(0.0f, before + (want - vn) / mn);
                    const Vec3 j = k.n * (k.pressed - before);
                    p.vel += j * inv;
                    p.spin += turn_of(cross(k.r, j));
                    // Friction
                    v = p.vel + cross(p.spin, k.r);
                    Vec3 slide = v - k.n * dot(v, k.n);
                    const float speed = length(slide);
                    if (speed > 1e-4f && k.pressed > 0.0f) {
                        slide = slide * (1.0f / speed);
                        const float mt = inv + dot(slide, cross(turn_of(cross(k.r, slide)), k.r));
                        const Vec3 f = slide * -std::min(speed / mt, grip * k.pressed * 0.5f);
                        p.vel += f * inv;
                        p.spin += turn_of(cross(k.r, f));
                    }
                }
            }
            if (deepest > 0.12f) p.pos += out * ((deepest - 0.1f) * 0.35f);
            p.spin *= std::exp(-1.2f * h);
        }
        if (const float l = length(p.spin); l > 14.0f) p.spin *= 14.0f / l;
        if (const float l = length(p.vel); l > 160.0f) p.vel *= 160.0f / l;
        p.pos += p.vel * h;
        p.rot = rag::turned(p.rot, p.spin * h);
    }
    // Lies still
    const bool calm = p.touching && length_sq(p.vel) < 0.09f && length_sq(p.spin) < 0.09f;
    p.still = calm ? p.still + dt : 0.0f;
    if (p.still > 0.7f || (p.wet >= 1.0f && p.touching && p.still > 0.2f)) {
        p.asleep = true;
        p.vel = p.spin = {};
    }
}

// A vehicle drives into it: both seen from above
void VehicleWrecks::meet(Piece& p, Mover& m) {
    const VehicleWreckPiece& d = *p.def;
    if (length_sq(p.pos - m.box.at) > (p.radius + 12.0f) * (p.radius + 12.0f)) return;
    const Mat4 w = p.world();
    SolidBox b;
    b.at = w.transform_point(d.box.center());
    b.x = normalize(w.right_axis()); b.y = normalize(w.up_axis()); b.z = normalize(w.forward_axis());
    b.half = d.box.extents() * p.scale;
    // Blades and torn sheets stick out far, they give way
    b.half.x = std::min(b.half.x, 1.7f);
    const auto reach = [](const SolidBox& q, const Vec3& n) {
        return std::fabs(dot(q.x, n)) * q.half.x + std::fabs(dot(q.y, n)) * q.half.y + std::fabs(dot(q.z, n)) * q.half.z;
    };
    const Vec3 between = b.at - m.box.at;
    if (std::fabs(between.y) > reach(b, { 0.0f, 1.0f, 0.0f }) + reach(m.box, { 0.0f, 1.0f, 0.0f })) return;
    float least = 1e30f;
    Vec3 out{};
    for (const Vec3& axis : { m.box.x, m.box.z, b.x, b.z }) {
        const Vec3 n0{ axis.x, 0.0f, axis.z };
        if (length_sq(n0) < 0.05f) continue;
        Vec3 n = normalize(n0);
        if (dot(n, between) < 0.0f) n = n * -1.0f;
        const float over = reach(b, n) + reach(m.box, n) - dot(between, n);
        if (over <= 0.0f) return;
        if (over < least) { least = over; out = n; }
    }
    if (least > 1e29f) return;
    const float share = m.mass / (m.mass + d.mass); // of the way that the piece gives
    p.pos += out * std::min(least * share, 0.35f);
    const float closing = dot(m.vel - p.vel, out);
    if (closing > 0.0f) {
        const float j = closing / (1.0f / m.mass + 1.0f / d.mass);
        p.vel += out * (j / d.mass);
        m.slowed += out * (-j / m.mass);
        const Vec3 where = m.box.at + between * 0.5f - p.pos;
        p.spin += Vec3{ 0.0f, clamp_val(cross(where, out * j).y / std::max(p.heavy.y, 1.0f), -2.0f, 2.0f), 0.0f };
    }
    p.asleep = false;
    p.still = 0.0f;
}

void VehicleWrecks::Step(float dt, const TerrainData& terrain, const StaticCollider* solid, std::vector<Mover>& movers) {
    if (pieces_.empty() || dt <= 0.0f) return;
    for (Piece& p : pieces_) {
        p.age += dt;
        p.hit = 0.0f;
        if (p.age <= dt * 1.5f) { // wrecks are lower than what they were made of: lift them out of the ground first
            float under = 0.0f;
            for (const Vec3& c : p.def->corners) {
                const Vec3 at = p.pos + rag::rotate(p.rot, (c - p.centre) * p.scale);
                under = std::max(under, ground(terrain, solid, at.x, at.z, p.pos.y, 0.6f) - at.y);
            }
            p.pos.y += std::min(under, 1.6f);
        }
        if (!p.def->debris) for (Mover& m : movers) meet(p, m);
        if (p.age > p.def->life_s) { // sinks into the ground
            p.asleep = true;
            p.pos.y -= 0.35f * (p.def->debris ? 0.4f : 1.0f) * dt;
        }
        if (!p.asleep) move(p, dt, terrain, solid);
    }
    std::erase_if(pieces_, [&](const Piece& p) {
        const float sunk = p.def->debris ? 1.5f : 6.0f;
        return p.age > p.def->life_s + sunk || !std::isfinite(p.pos.x + p.pos.y + p.pos.z);
    });
}

const VehicleWrecks::Piece* VehicleWrecks::Main(int32_t vehicle) const {
    const Piece* best = nullptr;
    for (const Piece& p : pieces_) {
        if (p.vehicle == vehicle && !p.def->debris && (!best || p.def->mass > best->def->mass)) best = &p;
    }
    return best;
}

void VehicleWrecks::Append(std::vector<MeshInstance>& out) const {
    for (const Piece& p : pieces_) out.push_back({ p.def->mesh_id, 0x3E000000u | p.id, p.world() });
}

void VehicleWrecks::ListFires(std::vector<BurningFx>& out) const {
    for (const Piece& p : pieces_) {
        if (p.wet > 0.6f || p.age > p.def->life_s || p.def->fires.empty()) continue;
        const Mat4 world = p.world();
        // Turned back by the shortest way from the piece's own up to the real one
        const Vec3 up = normalize(world.up_axis(), { 0.0f, 1.0f, 0.0f }), axis = cross(up, { 0.0f, 1.0f, 0.0f });
        const float s = length(axis);
        const Quat back = Quat::from_axis_angle(s > 1e-3f ? axis / s : Vec3{ 1.0f, 0.0f, 0.0f }, std::atan2(s, up.y));
        for (size_t k = 0; k < p.def->fires.size() && k < 256u; ++k) {
            const VehicleFire& f = p.def->fires[k];
            if (!(f.when & p.dice)) continue;
            const Mat4 at = f.at * world;
            BurningFx b;
            b.key = 1ull << 63u | static_cast<uint64_t>(p.id) << 8u | k;
            b.fx = f.fx;
            b.at = rag::matrix_of(back * rag::quat_of(at), at.translation_part());
            out.push_back(b);
        }
    }
}

bool VehicleWrecks::ResolveCircle(Vec3& pos, float radius, float height) const {
    bool moved = false;
    for (const Piece& p : pieces_) {
        if (p.shape < 0 || length_sq(pos + Vec3{ 0.0f, 0.5f * height, 0.0f } - p.pos) > (p.radius + height) * (p.radius + height)) continue;
        const Shape& s = shapes_[static_cast<size_t>(p.shape)];
        const Mat4 w = p.world(), back = w.inverse();
        const float to_cell = 1.0f / kCell, reach = radius + 0.5f * kCell * p.scale;
        for (int pass = 0; pass < 4; ++pass) {
            // The filled cell that is deepest inside the upright body of the soldier; what is no higher than a step does not count
            float worst = 0.0f;
            Vec3 out{};
            AABB box;
            for (const float y : { pos.y + 0.5f, pos.y + height }) {
                for (const float x : { -reach, reach }) for (const float z : { -reach, reach }) box.expand(back.transform_point({ pos.x + x, y, pos.z + z }));
            }
            const Vec3 lo = (box.min_pt - s.low) * to_cell, hi = (box.max_pt - s.low) * to_cell;
            for (int32_t z = std::max(0, static_cast<int32_t>(lo.z)); z <= std::min(s.nz - 1, static_cast<int32_t>(hi.z)); ++z) {
                for (int32_t y = std::max(0, static_cast<int32_t>(lo.y)); y <= std::min(s.ny - 1, static_cast<int32_t>(hi.y)); ++y) {
                    for (int32_t x = std::max(0, static_cast<int32_t>(lo.x)); x <= std::min(s.nx - 1, static_cast<int32_t>(hi.x)); ++x) {
                        if (!s.at(x, y, z)) continue;
                        const Vec3 c = w.transform_point(s.low + Vec3{ static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f, static_cast<float>(z) + 0.5f } * kCell);
                        if (c.y < pos.y + 0.5f || c.y > pos.y + height) continue;
                        const Vec3 away{ pos.x - c.x, 0.0f, pos.z - c.z };
                        const float far_ = length(away), deep = reach - far_;
                        if (deep > worst) { worst = deep; out = normalize(away, { 1.0f, 0.0f, 0.0f }); }
                    }
                }
            }
            if (worst <= 1e-3f) break;
            pos += out * worst;
            moved = true;
        }
    }
    return moved;
}

float VehicleWrecks::SupportBelow(float x, float z, float ref_y, float step_up) const {
    float best = -1e30f;
    for (const Piece& p : pieces_) {
        const float dx = x - p.pos.x, dz = z - p.pos.z;
        if (p.shape < 0 || dx * dx + dz * dz > p.radius * p.radius || p.pos.y - p.radius > ref_y + step_up) continue;
        const Shape& s = shapes_[static_cast<size_t>(p.shape)];
        const Mat4 back = p.world().inverse();
        const float top = std::min(ref_y + step_up, p.pos.y + p.radius), low = std::max(p.pos.y - p.radius, best);
        for (float y = top; y > low; y -= 0.4f * kCell) {
            const Vec3 q = (back.transform_point({ x, y, z }) - s.low) * (1.0f / kCell);
            if (q.x < 0.0f || q.y < 0.0f || q.z < 0.0f) continue;
            if (s.at(static_cast<int32_t>(q.x), static_cast<int32_t>(q.y), static_cast<int32_t>(q.z))) { best = y; break; }
        }
    }
    return best;
}

bool VehicleWrecks::Raycast(const Vec3& a, const Vec3& b, float& out_t, Vec3& out_normal) const {
    bool any = false;
    float best = 1.0f;
    const Vec3 way = b - a;
    const float len2 = std::max(length_sq(way), 1e-8f);
    for (const Piece& p : pieces_) {
        if (p.shape < 0) continue;
        const float nearest = clamp_val(dot(p.pos - a, way) / len2, 0.0f, 1.0f);
        if (length_sq(a + way * nearest - p.pos) > p.radius * p.radius) continue;
        const Shape& s = shapes_[static_cast<size_t>(p.shape)];
        const Mat4 back = p.world().inverse();
        const Vec3 from = (back.transform_point(a) - s.low) * (1.0f / kCell), to = (back.transform_point(b) - s.low) * (1.0f / kCell);
        const Vec3 d = to - from;
        // Into the grid ...
        float t0 = 0.0f, t1 = best;
        int face = -1;
        const float f[3] = { from.x, from.y, from.z }, g[3] = { d.x, d.y, d.z };
        const int32_t size[3] = { s.nx, s.ny, s.nz };
        bool out = false;
        for (int k = 0; k < 3 && !out; ++k) {
            if (std::fabs(g[k]) < 1e-9f) { out = f[k] < 0.0f || f[k] >= static_cast<float>(size[k]); continue; }
            float u = -f[k] / g[k], v = (static_cast<float>(size[k]) - f[k]) / g[k];
            if (u > v) std::swap(u, v);
            if (u > t0) { t0 = u; face = k; }
            t1 = std::min(t1, v);
            out = t0 >= t1;
        }
        if (out) continue;
        // ... and from cell to cell
        int32_t cell[3];
        float next_t[3], step_t[3];
        for (int k = 0; k < 3; ++k) {
            cell[k] = clamp_val(static_cast<int32_t>(std::floor(f[k] + g[k] * t0)), 0, size[k] - 1);
            step_t[k] = std::fabs(g[k]) < 1e-9f ? 1e30f : 1.0f / std::fabs(g[k]);
            next_t[k] = std::fabs(g[k]) < 1e-9f ? 1e30f : ((g[k] > 0.0f ? static_cast<float>(cell[k] + 1) : static_cast<float>(cell[k])) - f[k]) / g[k];
        }
        float t = t0;
        while (t < t1) {
            if (s.at(cell[0], cell[1], cell[2])) {
                best = t;
                any = true;
                Vec3 n{ 0.0f, 1.0f, 0.0f };
                if (face >= 0) { n = {}; (face == 0 ? n.x : face == 1 ? n.y : n.z) = g[face] > 0.0f ? -1.0f : 1.0f; }
                out_normal = normalize(rag::rotate(p.rot, n));
                break;
            }
            face = next_t[0] < next_t[1] ? (next_t[0] < next_t[2] ? 0 : 2) : (next_t[1] < next_t[2] ? 1 : 2);
            t = next_t[face];
            next_t[face] += step_t[face];
            cell[face] += g[face] > 0.0f ? 1 : -1;
            if (cell[face] < 0 || cell[face] >= size[face]) break;
        }
    }
    if (any) out_t = best;
    return any;
}

} // namespace turncoat::sim

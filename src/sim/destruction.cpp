#include "destruction.h"

#include "../core/tc_fx_data.h"

#include <algorithm>
#include <bit>
#include <cmath>

namespace turncoat::sim {

namespace {

AABB world_box(const AABB& b, const Mat4& m) {
    AABB out;
    for (int k = 0; k < 8; ++k) {
        out.expand(m.transform_point({(k & 1) ? b.max_pt.x : b.min_pt.x, (k & 2) ? b.max_pt.y : b.min_pt.y, (k & 4) ? b.max_pt.z : b.min_pt.z}));
    }
    return out;
}

Vec3 closest_in(const AABB& b, const Vec3& p) {
    return {std::clamp(p.x, b.min_pt.x, b.max_pt.x), std::clamp(p.y, b.min_pt.y, b.max_pt.y), std::clamp(p.z, b.min_pt.z, b.max_pt.z)};
}

float off_triangle(const Vec3& p, const Vec3 (&v)[3]) {
    const Vec3 n = normalize(cross(v[1] - v[0], v[2] - v[0]), {0.0f, 1.0f, 0.0f});
    float edge = 1e30f;
    bool over = true;
    for (int k = 0; k < 3; ++k) {
        const Vec3 along = v[(k + 1) % 3] - v[k], to = p - v[k];
        over = over && dot(cross(along, to), n) >= 0.0f;
        edge = std::min(edge, length(to - along * std::clamp(dot(to, along) / std::max(1e-9f, dot(along, along)), 0.0f, 1.0f)));
    }
    return over ? std::fabs(dot(p - v[0], n)) : edge;
}

float off_box(const Vec3& p, const SolidBox& b) {
    const Vec3 d = p - b.center;
    const Vec3 out{std::fabs(dot(d, b.axis_x)) - b.half.x, std::fabs(dot(d, b.axis_y)) - b.half.y, std::fabs(dot(d, b.axis_z)) - b.half.z};
    return length(Vec3{std::max(0.0f, out.x), std::max(0.0f, out.y), std::max(0.0f, out.z)});
}

// Whether an effect goes on until somebody ends it
bool burns_on(const TcFxData& fx, uint32_t name) {
    const int32_t at = fx.Find(name);
    if (at < 0) return false;
    const std::vector<TcFxEffect::Part>& parts = fx.effects[static_cast<size_t>(at)].parts;
    return std::any_of(parts.begin(), parts.end(), [&](const TcFxEffect::Part& p) {
        if (p.emitter < 0 || (p.computers & TcFxEffect::kHighEndPc) == 0u) return false;
        const TcFxEmitter& e = fx.emitters[static_cast<size_t>(p.emitter)];
        return e.loop || e.lifetime <= 0.0f;
    });
}

// The same for a thing every time, 0 to 1: chance that needs no draw
float dice(uint32_t placement, uint32_t part) {
    uint32_t h = placement * 2654435761u + part * 40503u;
    h = (h ^ (h >> 15u)) * 0x2C1B3C6Du;
    h = (h ^ (h >> 12u)) * 0x297A2D39u;
    return static_cast<float>((h ^ (h >> 15u)) >> 8u) / 16777216.0f;
}

} // namespace

const DestructType* DestructionWorld::type_of(uint32_t placement) const {
    if (placement >= objects_.size()) return nullptr;
    const int32_t t = objects_[placement].type;
    return t >= 0 && static_cast<size_t>(t) < data_.types.size() ? &data_.types[static_cast<size_t>(t)] : nullptr;
}

void DestructionWorld::Build(const LoadedLevel& level, ShotWorld& shots, StaticCollider& collider) {
    *this = DestructionWorld{};
    if (level.destruction.empty()) return;
    data_ = level.destruction;
    for (DestructType& t : data_.types) { // off_part() looks them up by their piece
        if (t.wall) std::stable_sort(t.solid_tris.begin(), t.solid_tris.end(), [](const SolidTri& a, const SolidTri& b) { return a.piece < b.piece; });
    }
    objects_.resize(level.static_placements.size());
    for (size_t i = 0u; i < objects_.size(); ++i) {
        const StaticPlacement& sp = level.static_placements[i];
        objects_[i] = {sp.transform, sp.destruct_type, {}};
        if (sp.mesh_id >= 0 && static_cast<size_t>(sp.mesh_id) < level.meshes.size()) objects_[i].box = level.meshes[static_cast<size_t>(sp.mesh_id)].bounds;
    }
    for (DestructType& t : data_.types) {
        for (DestructPart& p : t.parts) for (DestructState& s : p.states) for (DestructSpawn& e : s.spawns) {
            e.lasts = e.kind == DestructSpawnKind::Effect && (e.seconds > 0.0f || (level.tc_fx && burns_on(*level.tc_fx, e.name)));
        }
    }
    shots_ = &shots;
    collider_ = &collider;
    const size_t n = level.static_placements.size();
    base_mask_ = InitialPieceMasks(level);
    mask_slot_.assign(n, -1);
    first_.assign(n + 1u, 0u);
    AABB span;
    for (uint32_t pi = 0u; pi < n; ++pi) {
        first_[pi] = static_cast<uint32_t>(health_.size());
        const DestructType* t = type_of(pi);
        if (!t || !t->breakable) continue;
        const Mat4& tm = level.static_placements[pi].transform;
        for (size_t p = 0u; p < t->parts.size(); ++p) {
            const DestructPart& part = t->parts[p];
            health_.push_back(part.states.empty() ? 0.0f : part.states[0].health);
            state_.push_back(0u);
            if (!part.breakable()) continue;
            ++breakable_parts_;
            // Nobody on foot knocks over what TC calls fragile, but they go through a pane
            const bool glass = part.states[0].material < data_.materials.size() &&
                               data_.materials[part.states[0].material].surface == TcSurface::Glass;
            if (glass || t->body >= 0) {
                fragile_.push_back({pi, static_cast<uint8_t>(p), world_box(part.bounds, tm)});
                span.expand(fragile_.back().box);
            }
        }
    }
    first_[n] = static_cast<uint32_t>(health_.size());
    for (uint32_t pi = 0u; pi < n; ++pi) {
        if (level.static_placements[pi].modes != kModeBitAll) mode_only_.push_back({pi, level.static_placements[pi].modes});
    }

    ruins_ = data_.ruins;
    std::sort(ruins_.begin(), ruins_.end(), [](const DestructRuin& a, const DestructRuin& b) {
        return a.parent != b.parent ? a.parent < b.parent : a.placement < b.placement;
    });
    ruin_first_.assign(n + 1u, 0u);
    for (const DestructRuin& r : ruins_) if (r.parent < n) ++ruin_first_[r.parent + 1u];
    for (size_t i = 0u; i < n; ++i) ruin_first_[i + 1u] += ruin_first_[i];

    if (!fragile_.empty()) {
        grid_x_ = span.min_pt.x;
        grid_z_ = span.min_pt.z;
        grid_w_ = std::clamp(static_cast<int>((span.max_pt.x - grid_x_) / kCell) + 1, 1, 1024);
        grid_d_ = std::clamp(static_cast<int>((span.max_pt.z - grid_z_) / kCell) + 1, 1, 1024);
        const auto each_cell = [&](const AABB& b, auto&& fn) {
            const int x0 = std::clamp(static_cast<int>((b.min_pt.x - 1.0f - grid_x_) / kCell), 0, grid_w_ - 1);
            const int x1 = std::clamp(static_cast<int>((b.max_pt.x + 1.0f - grid_x_) / kCell), 0, grid_w_ - 1);
            const int z0 = std::clamp(static_cast<int>((b.min_pt.z - 1.0f - grid_z_) / kCell), 0, grid_d_ - 1);
            const int z1 = std::clamp(static_cast<int>((b.max_pt.z + 1.0f - grid_z_) / kCell), 0, grid_d_ - 1);
            for (int z = z0; z <= z1; ++z) for (int x = x0; x <= x1; ++x) fn(static_cast<size_t>(z * grid_w_ + x));
        };
        std::vector<AABB> reach; // of each, wherever it may get to
        for (const Fragile& f : fragile_) reach.push_back(f.box);
        for (const LevelSequence& s : level.sequences) {
            if (s.scenery) continue;
            for (const LevelMove& m : s.moves) {
                for (size_t i = 0u; i < fragile_.size(); ++i) {
                    if (fragile_[i].placement != m.placement) continue;
                    fragile_[i].slides = true;
                    s.EachMoment([&](float t) { reach[i].expand(world_box(fragile_[i].box, m.At(t))); });
                }
            }
        }
        cell_first_.assign(static_cast<size_t>(grid_w_ * grid_d_) + 1u, 0u);
        for (const AABB& r : reach) each_cell(r, [&](size_t c) { ++cell_first_[c + 1u]; });
        for (size_t c = 1u; c < cell_first_.size(); ++c) cell_first_[c] += cell_first_[c - 1u];
        cell_items_.resize(cell_first_.back());
        std::vector<uint32_t> at = cell_first_;
        for (uint32_t i = 0u; i < fragile_.size(); ++i) each_cell(reach[i], [&](size_t c) { cell_items_[at[c]++] = i; });
    }
    if (data_.hangs) find_what_hangs();
}

// TC leaves a picture in the air when its wall is gone, and the pot when its table is (tables are made of sections as walls
// are). What touches nothing else goes with the section it stands on, or with the one behind its nail, in the middle near
// the top. What is fixed to something else stays, and so do the bars inside a wall: the hole is there to show them.
void DestructionWorld::find_what_hangs() {
    constexpr float kReach = 0.08f, kLargest = 1.8f; // m; the second is half of its longest side
    struct Thing { DestructTie tie; float off = 1e30f; bool held = false; std::vector<uint32_t> beside; };
    std::vector<Thing> things;
    std::vector<int32_t> thing_of(objects_.size(), -1);
    constexpr int kStays = 0xFF;
    const auto section = [&](const ShotHit& h) { // that can be blown out, kStays = the rest of such a wall, -1 = something else
        const DestructType* t = type_of(h.placement);
        if (!t || !t->wall || !t->breakable) return -1;
        const int part = h.piece < 64u ? t->piece_part[h.piece] : kStays;
        return part != kStays && t->parts[static_cast<size_t>(part)].breakable() && t->parts[static_cast<size_t>(part)].states.back().piece < 0 ? part : kStays;
    };
    for (uint32_t pi = 0u; pi < objects_.size(); ++pi) {
        const DestructType* t = type_of(pi);
        if (!shots_->Has(pi) || base_mask_[pi] == kAllPiecesHidden || !objects_[pi].box.valid() || (t && (t->wall || t->tree >= 0))) continue;
        const AABB box = world_box(objects_[pi].box, objects_[pi].world);
        const Vec3 mid = box.center(), ext = box.extents();
        if (std::max({ext.x, ext.y, ext.z}) > kLargest) continue;
        bool at_wall = false;
        shots_->EachNear(mid, length(ext) + kReach, [&](uint32_t q) {
            const DestructType* w = type_of(q);
            if (at_wall || !w || !w->wall || !w->breakable) return;
            const AABB b = world_box(objects_[q].box, objects_[q].world);
            const Vec3 d = b.center() - mid, e = b.extents() + ext;
            at_wall = std::fabs(d.x) < e.x + kReach && std::fabs(d.y) < e.y + kReach && std::fabs(d.z) < e.z + kReach;
        });
        if (!at_wall) continue;
        thing_of[pi] = static_cast<int32_t>(things.size());
        things.push_back({{UINT32_MAX, 0u, pi}});
    }
    for (Thing& a : things) {
        const Object& o = objects_[a.tie.takes];
        const Vec3 mid = o.world.transform_point(o.box.center()), half = o.box.extents();
        const Vec3 side[3] = {o.world.transform_dir({half.x, 0.0f, 0.0f}), o.world.transform_dir({0.0f, half.y, 0.0f}), o.world.transform_dir({0.0f, 0.0f, half.z})};
        const AABB box = world_box(o.box, o.world);
        const Vec3 nail = box.center() + Vec3{0.0f, box.extents().y * 0.6f, 0.0f}, foot = box.center() - Vec3{0.0f, box.extents().y, 0.0f};
        for (int k = 0; k < 54 && !a.held; ++k) {
            const Vec3 &out = side[k % 3], &u = side[(k + 1) % 3], &v = side[(k + 2) % 3];
            const float way = (k / 3) % 2 == 0 ? 1.0f : -1.0f;
            const Vec3 from = mid + u * (static_cast<float>((k / 6) % 3 - 1) * 0.85f) + v * (static_cast<float>(k / 18 - 1) * 0.85f);
            const Vec3 dir = normalize(o.world.transform_dir({k % 3 == 0 ? way : 0.0f, k % 3 == 1 ? way : 0.0f, k % 3 == 2 ? way : 0.0f}), {0.0f, 1.0f, 0.0f});
            ShotHit h;
            if (!shots_->Raycast(from, from + out * way + dir * kReach, h, a.tie.takes)) continue;
            if (const int part = section(h); part >= 0) {
                if (const float off = dir.y < -0.7f ? length(h.pos - foot) : 100.0f + length(h.pos - nail); off < a.off) {
                    a.off = off;
                    a.tie.placement = h.placement;
                    a.tie.part = static_cast<uint8_t>(part);
                }
            } else if (h.placement < thing_of.size() && thing_of[h.placement] >= 0) {
                a.beside.push_back(static_cast<uint32_t>(thing_of[h.placement]));
            } else {
                a.held = true;
            }
        }
        if (a.held || a.tie.placement == UINT32_MAX) continue;
        const Object& w = objects_[a.tie.placement];
        const Vec3 thick = w.box.extents();
        if (std::min(thick.x, thick.z) > 0.15f) continue; // a table, a shelf
        const Vec3 through = normalize(w.world.transform_dir(thick.x < thick.z ? Vec3{1.0f, 0.0f, 0.0f} : Vec3{0.0f, 0.0f, 1.0f}), {0.0f, 0.0f, 1.0f});
        bool seen = false;
        for (int k = 0; k < 54 && !seen; ++k) {
            const Vec3 at = mid + side[(k / 6) % 3] * (static_cast<float>(k % 3 - 1) * 0.85f) + side[(k / 6 + 1) % 3] * (static_cast<float>(k / 18 - 1) * 0.85f);
            const Vec3 off = through * ((k / 3) % 2 == 0 ? 0.5f : -0.5f);
            ShotHit h;
            seen = shots_->Raycast(at + off, at - off * 0.1f, h) && h.placement == a.tie.takes;
        }
        a.held = !seen;
    }
    // The books on a shelf, the picture in its frame: held if the other one is, else they come down together
    for (bool more = true; more;) {
        more = false;
        for (Thing& a : things) {
            for (uint32_t b : a.beside) if (!a.held && things[b].held) a.held = more = true;
        }
    }
    for (bool more = true; more;) {
        more = false;
        for (Thing& a : things) {
            for (uint32_t b : a.beside) {
                if (a.held || a.tie.placement != UINT32_MAX || things[b].tie.placement == UINT32_MAX) continue;
                a.tie.placement = things[b].tie.placement;
                a.tie.part = things[b].tie.part;
                more = true;
            }
        }
    }
    for (const Thing& a : things) if (!a.held && a.tie.placement != UINT32_MAX && a.tie.part != kStays) hangs_.push_back(a.tie);
}

// Off the wall: loose things fall, the rest bursts and is gone with the plaster
void DestructionWorld::let_go(uint32_t placement, const Vec3& from) {
    const DestructType* t = type_of(placement);
    if (t && t->body >= 0) return push_over(placement, from, 10.0f);
    if (t && t->breakable) BreakRest(placement, from);
    set_mask(placement, kAllPiecesHidden);
}

void DestructionWorld::Reset() {
    if (Empty()) return;
    for (const PieceMaskState& m : masks_) {
        shots_->SetHidden(m.placement_idx, base_mask_[m.placement_idx]);
        collider_->SetHidden(m.placement_idx, base_mask_[m.placement_idx]);
        mask_slot_[m.placement_idx] = -1;
    }
    masks_.clear();
    history_.clear();
    fires_.clear();
    for (uint32_t pi = 0u; pi < objects_.size(); ++pi) make_whole(pi);
    for (const ModeOnly& m : mode_only_) if ((m.modes & mode_) == 0u) set_mask(m.placement, kAllPiecesHidden);
    ClearEvents();
    break_places();
    ++version_;
}

// What a round begins with. Nobody sees or hears it break.
void DestructionWorld::break_places() {
    const bool was = std::exchange(quiet_, true);
    opening_ = true;
    for (const BrokenPlace& b : data_.broken) {
        if ((b.modes & mode_) == 0u) continue;
        std::vector<std::pair<uint32_t, uint32_t>> reached; // placement, part
        shots_->EachNear(b.pos, b.radius, [&](uint32_t pi) {
            if (first_[pi] == first_[pi + 1u] || mask_of(pi) == kAllPiecesHidden) return;
            const DestructType& t = *type_of(pi);
            const Vec3 at = shots_->ToObject(pi, b.pos);
            const float scale = length(objects_[pi].world.up_axis());
            for (uint32_t p = 0u; p < t.parts.size(); ++p) {
                const DestructPart& part = t.parts[p];
                if (!part.breakable() || state_[first_[pi] + p] + 1u >= part.states.size()) continue;
                if (off_part(t, p, at) * scale <= b.radius) reached.push_back({pi, p});
            }
        });
        std::sort(reached.begin(), reached.end());
        for (const auto& [pi, p] : reached) {
            const uint32_t last = static_cast<uint32_t>(type_of(pi)->parts[p].states.size()) - 1u;
            if (state_[first_[pi] + p] < last) enter_state(pi, p, last, b.pos, 0.0f);
        }
    }
    quiet_ = was;
    opening_ = false;
}

// How far a spot is from a part, all in the space of the object. The corner of a house does not fill its box, so of walls
// the faces count.
float DestructionWorld::off_part(const DestructType& t, uint32_t part, const Vec3& at) {
    const DestructPart& p = t.parts[part];
    float best = 1e30f;
    if (t.wall && p.states[0].piece >= 0) {
        const uint8_t piece = static_cast<uint8_t>(p.states[0].piece);
        const auto from = std::lower_bound(t.solid_tris.begin(), t.solid_tris.end(), piece, [](const SolidTri& s, uint8_t k) { return s.piece < k; });
        for (auto s = from; s != t.solid_tris.end() && s->piece == piece; ++s) best = std::min(best, off_triangle(at, s->v));
        for (const SolidBox& b : t.solid_boxes) if (b.piece == piece) best = std::min(best, off_box(at, b));
    }
    return best < 1e29f ? best : length(closest_in(p.bounds, at) - at);
}

void DestructionWorld::make_whole(uint32_t placement) {
    if (first_[placement] == first_[placement + 1u]) return;
    const DestructType& t = *type_of(placement);
    for (size_t p = 0u; p < t.parts.size(); ++p) {
        health_[first_[placement] + p] = t.parts[p].states.empty() ? 0.0f : t.parts[p].states[0].health;
        state_[first_[placement] + p] = 0u;
    }
    if (mask_slot_[placement] >= 0) masks_[static_cast<size_t>(mask_slot_[placement])].state = 0u;
}

void DestructionWorld::SetGameMode(uint8_t mode_bit) {
    if (Empty()) return;
    const uint8_t before = mode_;
    mode_ = mode_bit;
    collider_->SetGameMode(mode_bit); // walls only soldiers feel, and it needs to know the mode
    for (const ModeOnly& m : mode_only_) {
        const bool now = (m.modes & mode_bit) != 0u;
        if (!now) {
            set_mask(m.placement, kAllPiecesHidden);
        } else if ((m.modes & before) == 0u) {
            make_whole(m.placement);
            set_mask(m.placement, base_mask_[m.placement]);
        }
        // The collider has just made it whole
        shots_->SetHidden(m.placement, mask_of(m.placement));
        collider_->SetHidden(m.placement, mask_of(m.placement));
    }
    break_places(); // of what has just come up
}

AABB DestructionWorld::PartBounds(uint32_t placement, uint8_t part) const {
    const DestructType* t = type_of(placement);
    if (!t || part >= t->parts.size()) return {};
    return world_box(t->parts[part].bounds, objects_[placement].world);
}

float DestructionWorld::StandingShare(uint32_t placement) const {
    if (Empty() || placement >= objects_.size() || first_[placement] == first_[placement + 1u]) return 1.0f;
    if (mask_of(placement) == kAllPiecesHidden) return 0.0f;
    const DestructType& t = *type_of(placement);
    uint32_t all = 0u, up = 0u;
    for (size_t p = 0u; p < t.parts.size(); ++p) {
        if (!t.parts[p].breakable()) continue;
        ++all;
        const uint32_t st = state_[first_[placement] + p];
        if (st + 1u < t.parts[p].states.size() && t.parts[p].states[st].piece >= 0) ++up;
    }
    return all > 0u ? static_cast<float>(up) / static_cast<float>(all) : 1.0f;
}

void DestructionWorld::BreakRest(uint32_t placement, const Vec3& from) {
    if (Empty() || placement >= objects_.size() || first_[placement] == first_[placement + 1u]) return;
    const DestructType& t = *type_of(placement);
    for (uint32_t p = 0u; p < t.parts.size(); ++p) {
        if (!t.parts[p].breakable() || mask_of(placement) == kAllPiecesHidden) continue;
        const uint32_t last = static_cast<uint32_t>(t.parts[p].states.size()) - 1u;
        if (state_[first_[placement] + p] < last) enter_state(placement, p, last, from, 60.0f);
    }
}

std::vector<DestructionWorld::Gap> DestructionWorld::Gaps(uint32_t placement) const {
    std::vector<Gap> gaps;
    if (Empty() || placement >= objects_.size() || first_[placement] == first_[placement + 1u]) return gaps;
    const DestructType& t = *type_of(placement);
    if (!t.wall) return gaps;
    const Mat4& world = objects_[placement].world;
    const float foot = world_box(objects_[placement].box, world).min_pt.y;
    for (size_t p = 0u; p < t.parts.size(); ++p) {
        if (!t.parts[p].breakable() || state_[first_[placement] + p] + 1u < t.parts[p].states.size()) continue;
        const AABB& box = t.parts[p].bounds;
        const Vec3 mid = world.transform_point((box.min_pt + box.max_pt) * 0.5f), size = box.max_pt - box.min_pt;
        const bool there = std::any_of(gaps.begin(), gaps.end(), [&](const Gap& g) { return std::hypot(g.at.x - mid.x, g.at.z - mid.z) < 0.15f; }); // one above the other
        if (!there) gaps.push_back({ { mid.x, foot, mid.z }, normalize(size.x < size.z ? world.right_axis() : world.forward_axis()) });
    }
    return gaps;
}

bool DestructionWorld::IsThinWall(uint32_t placement, float most_health) const {
    const DestructType* t = Empty() || placement >= objects_.size() ? nullptr : type_of(placement);
    return t && t->wall && std::all_of(t->parts.begin(), t->parts.end(), [&](const DestructPart& p) { return !p.breakable() || p.states[0].health <= most_health; });
}

bool DestructionWorld::HasThinWalls(float most_health) const {
    for (uint32_t i = 0u; i < objects_.size(); ++i) if (IsThinWall(i, most_health)) return true;
    return false;
}

int32_t DestructionWorld::Standing(const std::string& blueprint, const Vec3& at) const {
    for (size_t i = 0u; i < objects_.size(); ++i) {
        const int32_t t = objects_[i].type;
        if (t >= 0 && data_.types[static_cast<size_t>(t)].name == blueprint && distance_sq(objects_[i].world.translation_part(), at) < 0.05f) return static_cast<int32_t>(i);
    }
    return -1;
}

void DestructionWorld::Show(uint32_t placement, bool visible, uint64_t without) {
    if (Empty() || placement >= objects_.size()) return;
    uint64_t mask = kAllPiecesHidden;
    if (visible) {
        const DestructType* t = type_of(placement);
        mask = (t ? t->hidden : 0ull) | without;
        if (first_[placement] != first_[placement + 1u]) {
            for (size_t p = 0u; p < t->parts.size(); ++p) {
                if (state_[first_[placement] + p] != 0u && t->parts[p].states[0].piece >= 0) mask |= 1ull << static_cast<uint32_t>(t->parts[p].states[0].piece);
            }
        }
    }
    set_mask(placement, mask);
}

void DestructionWorld::MovePlacement(uint32_t placement, const Mat4& world) {
    if (Empty() || placement >= objects_.size()) return;
    objects_[placement].world = world;
    for (Fragile& f : fragile_) if (f.placement == placement) f.box = PartBounds(placement, f.part);
}

void DestructionWorld::set_mask(uint32_t placement, uint64_t mask) {
    if (mask_of(placement) == mask) return;
    if (mask_slot_[placement] < 0) {
        mask_slot_[placement] = static_cast<int32_t>(masks_.size());
        masks_.push_back({placement, mask});
    } else {
        masks_[static_cast<size_t>(mask_slot_[placement])].hidden = mask;
    }
    shots_->SetHidden(placement, mask);
    collider_->SetHidden(placement, mask);
    ++version_;
    changed.push_back(placement);
}

namespace {

// The state a part is in, as far as the pieces of its object tell. They say nothing about whatever comes after a state that
// looks the same.
uint32_t state_seen(const DestructPart& p, uint64_t hidden) {
    for (uint32_t s = 0u; s < p.states.size(); ++s) if (p.states[s].piece >= 0 && ((hidden >> static_cast<uint32_t>(p.states[s].piece)) & 1ull) == 0ull) return s;
    return static_cast<uint32_t>(p.states.size()) - 1u;
}

} // namespace

// The list of the pieces goes to everybody who plays on another computer, and so do the states that do not show in it
void DestructionWorld::tell_state(uint32_t placement, uint32_t part, uint32_t state) {
    const bool shows = state_seen(type_of(placement)->parts[part], mask_of(placement)) == state;
    if (!shows && mask_slot_[placement] < 0) {
        mask_slot_[placement] = static_cast<int32_t>(masks_.size());
        masks_.push_back({placement, base_mask_[placement]});
    }
    if (mask_slot_[placement] < 0) return;
    PieceMaskState& m = masks_[static_cast<size_t>(mask_slot_[placement])];
    if (shows && (m.state == 0u || m.part != part)) return;
    m.part = shows ? uint8_t{ 0u } : static_cast<uint8_t>(part);
    m.state = shows ? uint8_t{ 0u } : static_cast<uint8_t>(state);
    ++version_;
}

void DestructionWorld::note(const Break& b) {
    history_.push_back(b);
    if (!quiet_) breaks.push_back(b);
}

void DestructionWorld::Hit(uint32_t placement, uint32_t piece, const Vec3& pos, const Vec3& dir, float damage, DestructHit kind, float impulse) {
    if (Empty() || placement >= objects_.size() || first_[placement] == first_[placement + 1u]) return;
    const DestructType& t = *type_of(placement);
    if (mask_of(placement) == kAllPiecesHidden) return;
    const Vec3 from = pos - dir * 0.5f;

    uint32_t part = piece < 64u ? t.piece_part[piece] : 0xFFu;
    if (part == 0xFFu) part = 0u;
    const DestructPart& dp = t.parts[part];
    const uint32_t st = state_[first_[placement] + part];
    if (!dp.breakable() || st + 1u >= dp.states.size()) return;
    const float takes = data_.materials[dp.states[st].material].Takes(kind, damage);
    if (takes <= 0.0f && t.body < 0) return;
    damage_part(placement, part, takes, from, impulse);
    if (t.body >= 0) push_over(placement, from, impulse);
}

void DestructionWorld::Blast(const Vec3& pos, float inner, float radius, float damage, DestructHit kind, float impulse) {
    if (Empty() || radius <= 0.0f) return;
    struct Target { uint32_t placement, part; float damage, distance; };
    std::vector<Target> targets;
    std::vector<uint32_t> push;
    shots_->EachNear(pos, std::max(radius, 3.0f), [&](uint32_t pi) {
        if (first_[pi] == first_[pi + 1u] || mask_of(pi) == kAllPiecesHidden) return;
        const DestructType& t = *type_of(pi);
        const Mat4& tm = objects_[pi].world;
        const Vec3 at = shots_->ToObject(pi, pos);
        const float scale = length(tm.up_axis());
        for (uint32_t p = 0u; p < t.parts.size(); ++p) {
            const DestructPart& part = t.parts[p];
            const uint32_t st = state_[first_[pi] + p];
            if (!part.breakable() || st + 1u >= part.states.size()) continue;
            const DestructMaterial& stuff = data_.materials[part.states[st].material];
            if (stuff.factor[static_cast<size_t>(kind)] <= 0.0f && t.body < 0) continue;
            const Vec3 near_pt = closest_in(part.bounds, at);
            float d = length(near_pt - at) * scale;
            const auto left = [&](float off) { return off <= inner ? damage : damage * std::max(0.0f, 1.0f - (off - inner) / std::max(0.01f, radius - inner)); };
            // The physics of a section reaches a little beyond what is seen of it
            if (t.wall) d = stuff.Takes(kind, left(d - 0.3f)) > 0.0f ? off_part(t, p, at) * scale : radius;
            if (d >= radius) continue;
            const float takes = stuff.Takes(kind, left(d));
            if (takes <= 0.0f && t.body < 0) continue;
            // What stands fast is reached behind other things too (DisableStaticEntityOcclusion of TC's explosions); a loose
            // body only straight to its middle or to its nearest spot
            bool open = t.body < 0 || d < 0.15f;
            for (int k = 0; k < 2 && !open; ++k) {
                const Vec3 to = tm.transform_point(k == 0 ? part.bounds.center() : lerp(near_pt, part.bounds.center(), 0.1f));
                ShotHit h;
                if (!shots_->Raycast(pos, to, h, UINT32_MAX, true)) { open = true; break; }
                const bool same = h.placement == pi && (h.piece >= 64u || t.piece_part[h.piece] == p || t.piece_part[h.piece] == 0xFFu);
                open = same || length(h.pos - to) < 0.12f;
            }
            if (!open) continue;
            if (t.body >= 0) push.push_back(pi);
            targets.push_back({pi, p, takes, t.wall ? 0.0f : d}); // the bricks of a wall fly with the full force
        }
    });
    // The search order depends on the tree, the outcome must not
    std::sort(targets.begin(), targets.end(), [](const Target& a, const Target& b) {
        return a.placement != b.placement ? a.placement < b.placement : a.part < b.part;
    });
    std::sort(push.begin(), push.end());
    for (const Target& t : targets) damage_part(t.placement, t.part, t.damage, pos, impulse / (1.0f + t.distance));
    for (uint32_t pi : push) push_over(pi, pos, impulse);
}

void DestructionWorld::Touch(const Vec3& feet, float radius, float height, const Vec3& velocity, const std::function<bool(const Vec3&)>& goes_on) {
    if (fragile_.empty()) return;
    const int cx = static_cast<int>((feet.x - grid_x_) / kCell), cz = static_cast<int>((feet.z - grid_z_) / kCell);
    if (feet.x < grid_x_ || feet.z < grid_z_ || cx >= grid_w_ || cz >= grid_d_) return;
    const size_t c = static_cast<size_t>(cz * grid_w_ + cx);
    for (uint32_t i = cell_first_[c]; i < cell_first_[c + 1u]; ++i) {
        const Fragile& f = fragile_[cell_items_[i]];
        const float dx = std::max({f.box.min_pt.x - feet.x, 0.0f, feet.x - f.box.max_pt.x});
        const float dz = std::max({f.box.min_pt.z - feet.z, 0.0f, feet.z - f.box.max_pt.z});
        if (dx * dx + dz * dz > radius * radius || f.box.min_pt.y > feet.y + height || f.box.max_pt.y < feet.y + 0.25f) continue;
        const DestructType& t = *type_of(f.placement);
        const uint32_t st = state_[first_[f.placement] + f.part];
        if (mask_of(f.placement) == kAllPiecesHidden || st + 1u >= t.parts[f.part].states.size()) continue;
        // Only when moving towards it
        const Vec3 to = f.box.center() - feet;
        if (velocity.x * to.x + velocity.z * to.z < 0.0f) continue;
        const Vec3 from = feet + Vec3{0.0f, std::min(height * 0.6f, 1.0f), 0.0f} - velocity * 0.05f;
        if (t.body >= 0) {
            push_over(f.placement, from, 25.0f + 15.0f * length(velocity));
            continue;
        }
        // The window of a tower and the glass of a railing hold: behind them is nothing to stand on
        const Vec3 flat = t.parts[f.part].bounds.extents();
        Vec3 out = objects_[f.placement].world.transform_dir(flat.x < flat.z ? Vec3{1.0f, 0.0f, 0.0f} : Vec3{0.0f, 0.0f, 1.0f});
        out = normalize({out.x, 0.0f, out.z}, {0.0f, 0.0f, 1.0f});
        const Vec3 near_pt = closest_in(f.box, feet);
        if (f.slides) { // the flap of a ticket gate that is open waits inside the post
            const Vec3 chest = feet + Vec3{0.0f, std::min(height * 0.6f, 1.0f), 0.0f};
            const Vec3 pane = closest_in(f.box, chest);
            ShotHit h;
            if (shots_->Raycast(chest, pane + (pane - chest) * 0.1f, h) && h.placement != f.placement) continue;
        }
        if (!goes_on({near_pt.x + (dot(out, to) < 0.0f ? -out.x : out.x) * 0.7f, feet.y, near_pt.z + (dot(out, to) < 0.0f ? -out.z : out.z) * 0.7f})) continue;
        damage_part(f.placement, f.part, 1e6f, from, 60.0f);
    }
}

void DestructionWorld::damage_part(uint32_t placement, uint32_t part, float damage, const Vec3& from, float impulse) {
    if (damage <= 0.0f || mask_of(placement) == kAllPiecesHidden) return;
    const DestructPart& p = type_of(placement)->parts[part];
    const size_t at = first_[placement] + part;
    const float left = std::max(0.0f, health_[at] - damage);
    uint32_t to = state_[at];
    while (to + 1u < p.states.size() && left <= p.states[to + 1u].health) ++to; // a heavy blow goes straight to the end
    if (to != state_[at]) {
        enter_state(placement, part, to, from, impulse);
        if (state_[at] != to) return; // fell with its neighbours meanwhile
        if (to + 1u < p.states.size() && p.states[to].next > dice(placement, part)) return enter_state(placement, part, to + 1u, from, impulse);
    }
    health_[at] = left;
}

void DestructionWorld::enter_state(uint32_t placement, uint32_t part, uint32_t state, const Vec3& from, float impulse) {
    const DestructType& t = *type_of(placement);
    if (t.tree >= 0) return fell(placement, part, from, impulse);
    const DestructPart& p = t.parts[part];
    const size_t at = first_[placement] + part;
    const DestructState& before = p.states[state_[at]];
    const DestructState& after = p.states[state];
    state_[at] = static_cast<uint8_t>(state);
    health_[at] = after.health;
    note({placement, static_cast<uint8_t>(part), static_cast<uint8_t>(state), from, impulse});

    uint64_t mask = mask_of(placement);
    if (before.piece >= 0) mask |= 1ull << static_cast<uint32_t>(before.piece);
    if (after.piece >= 0) mask &= ~(1ull << static_cast<uint32_t>(after.piece));
    for (size_t k = 0u; k < t.parts.size(); ++k) if (!t.parts[k].states.empty()) mask |= t.parts[k].states[state_[first_[placement] + k]].hides;
    // Nothing left to see: the whole object goes, with whatever belongs to no part
    bool any = false;
    for (size_t k = 0u; k < t.parts.size() && !any; ++k) any = t.parts[k].states[state_[first_[placement] + k]].piece >= 0;
    set_mask(placement, any ? mask : kAllPiecesHidden);
    tell_state(placement, part, state);

    change_fires(placement, part, state);
    const Mat4& tm = objects_[placement].world;
    for (const DestructSpawn& s : after.spawns) {
        if (s.kind == DestructSpawnKind::Ruin || s.lasts) continue;
        if (quiet_) break;
        const Mat4 w = s.local * tm;
        const Vec3 pos = w.transform_point({0.0f, 0.0f, 0.0f});
        if (s.kind == DestructSpawnKind::Blast) bursts.push_back({s.ref, pos, normalize(w.transform_dir({0.0f, 1.0f, 0.0f}), {0.0f, 1.0f, 0.0f}), data_.blasts[static_cast<size_t>(s.ref)].delay});
        else if (s.kind == DestructSpawnKind::Debris) loose.push_back({s.ref, w, from, impulse});
        else if (s.kind == DestructSpawnKind::Effect) effects.push_back({s.name, pos, normalize(w.transform_dir({0.0f, 1.0f, 0.0f}), {0.0f, 1.0f, 0.0f}), 1.0f});
        else sounds.push_back({s.name, pos, 1.0f});
    }
    for (uint32_t i = ruin_first_[placement]; i < ruin_first_[placement + 1u]; ++i) {
        const DestructRuin& r = ruins_[i];
        if (r.part != part || r.state != state) continue;
        const DestructType* rt = type_of(r.placement);
        set_mask(r.placement, rt ? rt->hidden : 0ull);
    }
    if (p.clears && state + 1u == p.states.size()) take_neighbours(placement, part);
    if (state + 1u == p.states.size()) {
        bool stands = false; // anything that can break
        for (size_t k = 0u; k < t.parts.size() && !stands; ++k) stands = t.parts[k].breakable() && state_[first_[placement] + k] + 1u < t.parts[k].states.size();
        for (const DestructTie& tie : data_.ties) {
            if (tie.placement != placement || (tie.part != part && (tie.part != DestructTie::kAllParts || stands))) continue;
            if (type_of(tie.takes)->breakable && !tie.vanishes) BreakRest(tie.takes, from);
            else set_mask(tie.takes, kAllPiecesHidden); // a flag has no state to break into
        }
        for (const DestructTie& h : hangs_) if (h.placement == placement && h.part == part) let_go(h.takes, from);
    }
    if (t.falls_below > 0.0f && p.rooted && !after.supports) {
        uint32_t all = 0u, up = 0u;
        for (size_t k = 0u; k < t.parts.size(); ++k) {
            if (!t.parts[k].rooted) continue;
            ++all;
            up += t.parts[k].states[state_[first_[placement] + k]].supports;
        }
        // The one that crosses the line brings down the rest, not every one after it
        if (static_cast<float>(up) < t.falls_below * static_cast<float>(all) && static_cast<float>(up + 1u) >= t.falls_below * static_cast<float>(all)) {
            BreakRest(placement, from);
            return;
        }
    }
    if (t.linked && !after.supports) drop_unsupported(placement, part, from);
}

// The smoke of the state before ends, that of the new one begins
void DestructionWorld::change_fires(uint32_t placement, uint32_t part, uint32_t state, bool long_ago) {
    std::erase_if(fires_, [&](const Fire& f) { return f.placement == placement && f.part == part; });
    if (opening_) return;
    const std::vector<DestructSpawn>& spawns = type_of(placement)->parts[part].states[state].spawns;
    for (size_t k = 0u; k < spawns.size() && k < 255u; ++k) {
        if (spawns[k].lasts && !(long_ago && spawns[k].seconds > 0.0f)) fires_.push_back({placement, static_cast<uint8_t>(part), static_cast<uint8_t>(state), static_cast<uint8_t>(k)});
    }
}

void DestructionWorld::ListFires(std::vector<BurningFx>& out, float now) const {
    for (const Fire& f : fires_) {
        const DestructSpawn& s = type_of(f.placement)->parts[f.part].states[f.state].spawns[f.spawn];
        if (f.since < 0.0f) f.since = now;
        if (s.seconds > 0.0f && now - f.since > s.seconds) continue;
        out.push_back({1ull << 63u | static_cast<uint64_t>(f.placement) << 24u | static_cast<uint64_t>(f.part) << 16u | static_cast<uint64_t>(f.state) << 8u | f.spawn, s.name,
                       s.local * objects_[f.placement].world});
    }
}

// A tree breaks at one of its joints: whatever stands on it comes down too
void DestructionWorld::fell(uint32_t placement, uint32_t section, const Vec3& from, float impulse) {
    const DestructType& t = *type_of(placement);
    const DestructTree& tree = data_.trees[static_cast<size_t>(t.tree)];
    const size_t base = first_[placement];
    uint64_t down = 0ull;
    bool stands = false;
    for (uint32_t s = 0u; s < tree.sections.size(); ++s) {
        const int32_t below = tree.sections[s].below;
        if (state_[base + s] != 0u) continue;
        if (s == section || (below >= 0 && ((down >> static_cast<uint32_t>(below)) & 1ull) != 0ull)) down |= 1ull << s;
        else stands = true;
    }
    if (down == 0ull) return;
    note({placement, static_cast<uint8_t>(section), 1u, from, impulse});
    for (uint64_t d = down; d != 0ull; d &= d - 1ull) {
        const size_t at = base + static_cast<size_t>(std::countr_zero(d));
        state_[at] = 1u;
        health_[at] = 0.0f;
    }
    set_mask(placement, stands ? mask_of(placement) | down : kAllPiecesHidden); // section and piece have the same number
    if (quiet_) return;
    const Mat4& tm = objects_[placement].world;
    if (tree.falls != 0u) effects.push_back({tree.falls, tm.transform_point(tree.sections[section].joint), normalize(tm.up_axis(), {0.0f, 1.0f, 0.0f}), 1.0f});
    falls.push_back({placement, t.tree, section, down, tm, from, impulse});
}

void DestructionWorld::drop_unsupported(uint32_t placement, uint32_t gave_way, const Vec3& from) {
    const DestructType& t = *type_of(placement);
    const size_t base = first_[placement];
    uint64_t held = 0ull;
    for (size_t p = 0u; p < t.parts.size(); ++p) if (t.parts[p].rooted) held |= 1ull << p;
    for (uint64_t open = held; open != 0ull;) {
        const uint32_t p = static_cast<uint32_t>(std::countr_zero(open));
        open &= open - 1ull;
        if (!t.parts[p].states[state_[base + p]].supports) continue; // a cracked pane still hangs in its frame, but nothing hangs on it
        const uint64_t more = t.parts[p].links & ~held;
        held |= more;
        open |= more;
    }
    for (uint32_t p = 0u; p < t.parts.size(); ++p) {
        const DestructPart& part = t.parts[p];
        if (p == gave_way || ((held >> p) & 1ull) || part.links == 0ull || !part.breakable()) continue; // that one goes by its own health
        const uint32_t last = static_cast<uint32_t>(part.states.size()) - 1u;
        if (state_[base + p] < last) enter_state(placement, p, last, from, 0.0f);
    }
}

void DestructionWorld::push_over(uint32_t placement, const Vec3& from, float impulse) {
    const DestructType& t = *type_of(placement);
    if (t.body < 0 || mask_of(placement) == kAllPiecesHidden || state_[first_[placement]] != 0u) return;
    note({placement, 0u, kPushedOver, from, impulse});
    if (!quiet_) loose.push_back({t.body, objects_[placement].world, from, impulse});
    set_mask(placement, kAllPiecesHidden);
}

// A section of a facade takes along whatever hangs on it
void DestructionWorld::take_neighbours(uint32_t placement, uint32_t part) {
    const AABB box = PartBounds(placement, static_cast<uint8_t>(part));
    if (!box.valid()) return;
    const Vec3 mid = box.center(), ext = box.extents() + Vec3{0.3f, 0.1f, 0.3f};
    std::vector<uint32_t> hit;
    shots_->EachNear(mid, length(ext), [&](uint32_t pi) {
        if (pi == placement || mask_of(pi) == kAllPiecesHidden) return;
        const AABB b = world_box(objects_[pi].box, objects_[pi].world);
        const Vec3 c = b.center(), e = b.extents();
        if (e.x > ext.x || e.y > ext.y || e.z > ext.z) return;
        if (std::fabs(c.x - mid.x) < ext.x && std::fabs(c.y - mid.y) < ext.y && std::fabs(c.z - mid.z) < ext.z) hit.push_back(pi);
    });
    std::sort(hit.begin(), hit.end());
    for (uint32_t pi : hit) set_mask(pi, kAllPiecesHidden);
}

void DestructionWorld::Repeat(const Break& b) {
    if (Empty() || b.placement >= objects_.size() || first_[b.placement] == first_[b.placement + 1u]) return;
    const DestructType& t = *type_of(b.placement);
    if (b.state == kPushedOver) {
        push_over(b.placement, b.from, b.impulse);
    } else if (t.tree >= 0) {
        if (b.part < t.parts.size()) fell(b.placement, b.part, b.from, b.impulse);
    } else if (b.part < t.parts.size() && b.state < t.parts[b.part].states.size() && b.state > state_[first_[b.placement] + b.part]) {
        enter_state(b.placement, b.part, b.state, b.from, b.impulse);
    }
}

bool DestructionWorld::Agrees(const PieceMaskState& told) const {
    if (Empty() || told.placement_idx >= objects_.size()) return true; // it can say what it likes
    if (mask_of(told.placement_idx) != told.hidden) return false;
    const size_t at = first_[told.placement_idx] + told.part;
    return told.state == 0u || at >= first_[told.placement_idx + 1u] || state_[at] >= told.state;
}

void DestructionWorld::Follow(const PieceMaskState& told) {
    const uint32_t placement = told.placement_idx;
    if (Empty() || placement >= objects_.size()) return;
    if (first_[placement] != first_[placement + 1u]) {
        const DestructType& t = *type_of(placement);
        for (uint32_t p = 0u; p < t.parts.size(); ++p) {
            if (t.tree >= 0) { // section and piece have the same number
                if (((told.hidden >> p) & 1ull) == 0ull) continue;
                state_[first_[placement] + p] = 1u;
                health_[first_[placement] + p] = 0.0f;
                continue;
            }
            const std::vector<DestructState>& states = t.parts[p].states;
            if (states.empty()) continue;
            const uint32_t now = p == told.part && told.state != 0u && told.state < states.size() ? told.state : state_seen(t.parts[p], told.hidden);
            const size_t at = first_[placement] + p;
            if (now <= state_[at]) continue;
            state_[at] = static_cast<uint8_t>(now);
            health_[at] = states[now].health;
            change_fires(placement, p, now, true);
        }
    }
    set_mask(placement, told.hidden);
}

} // namespace turncoat::sim

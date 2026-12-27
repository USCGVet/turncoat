#pragma once

// What the soldiers of a picture carry on TC maps and what lies about or flies, sorted so that equal things of equal
// detail are one draw call. Both renderers draw from these lists; the pieces come from RenderFrameData::carried and
// ::things, the models from CarriedSet.

#include "../core/tc_held_model.h"
#include "../core/types.h"

#include <algorithm>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace turncoat::render {

class CarriedDraws {
public:
    static constexpr float kShadowRange = 60.0f;
    static constexpr float kRtRange = 30.0f;
    static constexpr float kBigRadius = 0.10f;       // what is smaller casts no shadow of its own
    static constexpr size_t kMaxNear = 128u;         // the nearest ones, a crowd has more

    struct Instance { Mat4 world, before; float warm = 0.0f; }; // warm = how much of it an infrared sight shows, 0 to 1
    static constexpr float kGearWarmth = 0.9f; // mines, beacons and the like stand out in an infrared sight (TC's hint MP58)
    struct Batch { uint32_t first_sub = 0u, subs = 0u, first = 0u, count = 0u; int32_t coat = -1; }; // coat = index into RenderFrameData::coats
    struct Near { uint16_t mesh; uint8_t level; float dist; Mat4 world; };
    std::vector<Instance> instances;                 // of the picture, then those of the shadow maps
    std::vector<Batch> seen, shadow;
    std::vector<Near> near_by;                       // for ray tracing, in the picture or not

    // `own` is the player's own body when it is drawn: hanging from the parachute or lying on the ground.
    void Build(const RenderFrameData& f, const CarriedSet& set, const Frustum6Planes& frustum, const SoldierInstance* own,
               float fov_y_rad, float viewport_h, bool shadow_maps, bool ray_tracing) {
        instances.clear();
        seen.clear();
        shadow.clear();
        near_by.clear();
        picture_.clear();
        shade_.clear();
        coated_.clear();
        guns_was_.swap(guns_now_);
        guns_now_.clear();
        was_.swap(now_);
        now_.assign(f.soldiers.size() + 1u, Mat4::translation({ 0.0f, -1.0e6f, 0.0f }));
        const float px_per_radius = ComputeProjectedScreenPx(1.0f, 100.0f, fov_y_rad, viewport_h) * 100.0f;
        for (size_t k = 0u; k < f.carried.size();) {
            const uint32_t who = f.carried[k].soldier;
            size_t end = k + 1u;
            while (end < f.carried.size() && f.carried[end].soldier == who) ++end;
            const size_t begin = k;
            k = end;
            Mat4 at;
            const DroppedGun* gun = nullptr;
            if (who != UINT32_MAX && (who & CarriedMeshInstance::kDropped) != 0u) {
                if (const uint32_t n = who & ~CarriedMeshInstance::kDropped; n < f.dropped.size()) gun = &f.dropped[n];
                if (!gun) continue;
                at = gun->world;
            } else if (!Place(f, who, own, at)) {
                continue;
            }
            const Vec3 pos{ at.m[3][0], at.m[3][1], at.m[3][2] };
            const auto near_to = [&](const Mat4& m) { return distance_sq({ m.m[3][0], m.m[3][1], m.m[3][2] }, pos) < 1.0f; };
            const Mat4* before = &at;
            if (gun) {
                guns_now_[gun->id] = at;
                if (const auto was = guns_was_.find(gun->id); was != guns_was_.end() && near_to(was->second)) before = &was->second;
            } else {
                const size_t slot = std::min<size_t>(who, f.soldiers.size());
                now_[slot] = at;
                if (slot < was_.size() && near_to(was_[slot])) before = &was_[slot];
            }
            const float dist = std::max(0.5f, length(pos - f.camera_pos));
            const float px = px_per_radius / dist;
            const uint32_t level = SelectMeshLodIndex(0.4f * px);
            const bool visible = TestSphereInFrustum(frustum, pos, 0.9f);
            const bool shades = shadow_maps && dist < kShadowRange;
            const bool traced = ray_tracing && dist < kRtRange;
            if (!visible && !shades && !traced) continue;
            for (size_t i = begin; i < end; ++i) {
                const CarriedMeshInstance& c = f.carried[i];
                if (c.mesh >= set.shapes.size() || c.place >= set.places.size()) continue;
                const CarriedSet::Shape& s = set.shapes[c.mesh];
                const bool big = s.radius >= kBigRadius;
                const bool shows = visible && s.radius * px >= 1.5f;
                if (!shows && !big) continue;
                const Mat4 world = set.places[c.place] * at;
                if (shows && c.coat != 0u) coated_.push_back({ s.level[level], static_cast<int32_t>(c.coat) - 1, { world, set.places[c.place] * *before } });
                else if (shows) picture_.push_back({ level * static_cast<uint32_t>(set.shapes.size()) + c.mesh, { world, set.places[c.place] * *before } });
                if (big && shades) shade_.push_back({ std::max(1u, std::min(3u, level + 1u)) * static_cast<uint32_t>(set.shapes.size()) + c.mesh, { world, world } });
                if (big && traced) near_by.push_back({ c.mesh, static_cast<uint8_t>(std::min(level, 1u)), dist, world });
            }
        }
        AddThings(f, set, frustum, px_per_radius, shadow_maps, ray_tracing);
        if (near_by.size() > kMaxNear) {
            std::nth_element(near_by.begin(), near_by.begin() + kMaxNear, near_by.end(), [](const Near& a, const Near& b) { return a.dist < b.dist; });
            near_by.resize(kMaxNear);
        }
        Sort(set, picture_, seen);
        for (const Coated& c : coated_) {
            if (c.level.subs == 0u) continue;
            seen.push_back({ c.level.first_sub, c.level.subs, static_cast<uint32_t>(instances.size()), 1u, c.coat });
            instances.push_back(c.inst);
        }
        Sort(set, shade_, shadow);
    }

    // Which paint of a coat goes on a piece of CarriedSet::all, -1 = the piece keeps its own
    static int32_t CoatPaint(const CarriedSet& set, const HeldModel* coat, uint32_t sub) {
        const auto& subs = set.all->parts[HeldModel::Always].submeshes;
        const uint32_t m = coat && sub < subs.size() ? subs[sub].material_id : UINT32_MAX;
        return coat && m < coat->paints.size() && coat->paints[m].kind != GunPaint::None ? static_cast<int32_t>(m) : -1;
    }

    // Whether a gadget that lies about is drawn from here
    static bool Has(const CarriedSet* set, uint32_t gadget, uint8_t team) {
        if (!set) return false;
        const auto& of = set->placed[UniformOf(team) - 1u];
        return gadget < of.size() && of[gadget] >= 0;
    }

private:
    struct Item { uint32_t key; Instance inst; };
    struct Coated { CarriedSet::Level level; int32_t coat; Instance inst; }; // few: each is a draw call of its own
    std::vector<Item> picture_, shade_;
    std::vector<Coated> coated_;
    std::vector<Mat4> now_, was_;                    // weapon bones of this and the last picture, for the motion vectors
    std::unordered_map<uint32_t, Mat4> things_now_, things_was_, guns_now_, guns_was_;
    std::vector<uint32_t> start_;

    static bool Place(const RenderFrameData& f, uint32_t who, const SoldierInstance* own, Mat4& at) {
        if (who >= f.soldiers.size()) {
            if (!own) return false;
            if (f.player_downed_3p && !f.player_parachuting && !f.hud.parachuting) {
                at = f.player_downed_weapon;
                return f.player_downed_has_weapon;
            }
            at = Stance(*own);
            return true;
        }
        const SoldierInstance& s = f.soldiers[who];
        if (unpack_soldier_swimming(s.team_and_flags)) return false;
        if (who < f.soldier_weapon_transforms.size() && f.soldier_weapon_transforms[who].m[3][3] > 0.5f) {
            at = f.soldier_weapon_transforms[who];
            return true;
        }
        if ((s.team_and_flags & 64u) != 0u) return false; // the dead have let go of it
        at = Stance(s);
        return true;
    }
    // Where a gun is held when no pose says so
    static Mat4 Stance(const SoldierInstance& s) {
        const uint32_t fl = s.team_and_flags;
        const bool prone = unpack_soldier_prone(fl), crouched = !prone && (fl & 128u) != 0u;
        const float aim = std::max(unpack_soldier_aim_blend(fl), (fl & 16u) != 0u ? 0.85f : 0.0f);
        const Vec3 at = prone ? Vec3{ 0.10f, 0.22f, 0.10f } : Vec3{ 0.13f, crouched ? 0.88f : 1.28f, 0.06f };
        return Mat4::rotation_x(prone ? 0.0f : deg_to_rad(38.0f) * (1.0f - aim)) * Mat4::rotation_y(prone ? 0.0f : deg_to_rad(-22.0f) * (1.0f - aim)) *
               Mat4::translation(at) * Mat4::rotation_y(s.yaw) * Mat4::translation(s.pos);
    }

    void AddThings(const RenderFrameData& f, const CarriedSet& set, const Frustum6Planes& frustum, float px_per_radius, bool shadow_maps, bool ray_tracing) {
        things_was_.swap(things_now_);
        things_now_.clear();
        for (const LooseThing& t : f.things) {
            if (!Has(&set, t.gadget, t.team)) continue;
            const uint32_t mesh = static_cast<uint32_t>(set.placed[UniformOf(t.team) - 1u][t.gadget]);
            if (mesh >= set.shapes.size()) continue;
            const CarriedSet::Shape& s = set.shapes[mesh];
            const Vec3 pos{ t.world.m[3][0], t.world.m[3][1], t.world.m[3][2] };
            things_now_[t.id] = t.world;
            const auto was = things_was_.find(t.id);
            const bool known = was != things_was_.end() && distance_sq({ was->second.m[3][0], was->second.m[3][1], was->second.m[3][2] }, pos) < 9.0f;
            const float dist = std::max(0.5f, length(pos - f.camera_pos)), px = px_per_radius / dist;
            const uint32_t level = SelectMeshLodIndex(std::max(0.25f, s.radius) * px), n = static_cast<uint32_t>(set.shapes.size());
            const bool big = s.radius >= kBigRadius;
            if (s.radius * px >= 1.0f && TestSphereInFrustum(frustum, pos, s.radius + 0.3f)) picture_.push_back({ level * n + mesh, { t.world, known ? was->second : t.world, f.flir_mode == 3u ? kGearWarmth : 0.0f } });
            if (big && shadow_maps && dist < kShadowRange) shade_.push_back({ std::max(1u, std::min(3u, level + 1u)) * n + mesh, { t.world, t.world } });
            if (big && ray_tracing && dist < kRtRange) near_by.push_back({ static_cast<uint16_t>(mesh), static_cast<uint8_t>(std::min(level, 1u)), dist, t.world });
        }
    }

    void Sort(const CarriedSet& set, const std::vector<Item>& items, std::vector<Batch>& out) {
        const uint32_t n = static_cast<uint32_t>(set.shapes.size());
        start_.assign(static_cast<size_t>(n) * 4u + 1u, 0u);
        for (const Item& i : items) ++start_[i.key + 1u];
        for (size_t k = 1u; k < start_.size(); ++k) start_[k] += start_[k - 1u];
        const uint32_t base = static_cast<uint32_t>(instances.size());
        for (uint32_t k = 0u; k < n * 4u; ++k) {
            const uint32_t count = start_[k + 1u] - start_[k];
            const CarriedSet::Level& l = set.shapes[k % n].level[k / n];
            if (count > 0u && l.subs > 0u) out.push_back({ l.first_sub, l.subs, base + start_[k], count });
        }
        instances.resize(base + items.size());
        for (const Item& i : items) instances[base + start_[i.key]++] = i.inst;
    }
};

} // namespace turncoat::render

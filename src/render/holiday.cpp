#include "holiday.h"

#include "../core/tc_things.h"
#include "../core/holiday.h"

#include <algorithm>
#include <cmath>

namespace turncoat::render {

namespace {

// Numbers of our own for RenderFrameData::loose_meshes: the renderers give no shadow to what is above 0x40000000
constexpr uint32_t kNearIds = 0x3B000000u, kFarIds = 0xBB000000u, kRibbonIds = 0xBA000000u;
bool IsOurs(const MeshInstance& m) { return (m.id & 0x7C000000u) == 0x38000000u; }

constexpr float kHatRange = 80.0f, kHatShadow = 28.0f;  // m
constexpr size_t kMostHats = 128u;
constexpr float kRibbonRange = 45.0f;

} // namespace

void HolidayDress::SetLevel(LoadedLevel& level) {
    shapes_ = AddHolidayShapes(level);
    tree_.Plant(level);
    snow_.SetLevel(level);
    tails_.clear();
}

void HolidayDress::Dress(RenderFrameData& f) {
    std::erase_if(f.loose_meshes, IsOurs);
    if (!HolidayNow().on) return;
    ++picture_;
    was_dt_ = dt_;
    dt_ = std::clamp(f.time_sec - time_, 0.0f, 0.05f);
    time_ = f.time_sec;
    Hats(f);
    Ribbons(f);
    tree_.Show(f, kNearIds | 0xFFFFFFu);
    snow_.Fall(f);
}

// Whatever somebody has put down for others is a present
void HolidayDress::Ribbons(RenderFrameData& f) const {
    for (const LooseThing& t : f.things) {
        const std::vector<int32_t>& of = shapes_.ribbons[t.team == 2u ? 1u : 0u];
        if (t.gadget >= of.size() || of[t.gadget] < 0) continue;
        const float away = distance_sq({ t.world.m[3][0], t.world.m[3][1], t.world.m[3][2] }, f.camera_pos);
        if (away < kRibbonRange * kRibbonRange) f.loose_meshes.push_back({ of[t.gadget], kRibbonIds | ((t.id * 2654435761u) >> 8u), t.world });
    }
}

void HolidayDress::Hats(RenderFrameData& f) {
    if (shapes_.hats.empty()) return;
    const Frustum6Planes frustum = ExtractFrustum6Planes(f.camera_view_proj);
    const size_t count = std::min({ f.soldiers.size(), f.soldier_ids.size(), f.soldier_palette_offsets.size(), f.soldier_palette_counts.size(), f.soldier_variant_indices.size() });
    near_.clear();
    for (uint32_t i = 0u; i < count; ++i) {
        const float away = distance_sq(f.soldiers[i].pos, f.camera_pos);
        if (away > kHatRange * kHatRange || f.soldier_palette_offsets[i] == UINT32_MAX) continue;
        // Those outside the picture may still throw a shadow into it
        if (away > kHatShadow * kHatShadow && !TestSphereInFrustum(frustum, f.soldiers[i].pos + Vec3{ 0.0f, 0.9f, 0.0f }, 2.0f)) continue;
        near_.push_back({ away, i });
    }
    // In a crowd the nearest ones have theirs, and nobody sees the last ones come and go: they get smaller and smaller
    float reach = kHatRange;
    if (near_.size() > kMostHats) {
        std::nth_element(near_.begin(), near_.begin() + kMostHats, near_.end(), [](const Near& a, const Near& b) { return a.away < b.away; });
        reach = std::sqrt(near_[kMostHats].away);
        near_.resize(kMostHats);
    }
    reach_ = std::min(reach, reach_ + 30.0f * dt_);
    for (const Near& n : near_) {
        const SoldierInstance& s = f.soldiers[n.index];
        const uint32_t model = f.soldier_variant_indices[n.index], first = f.soldier_palette_offsets[n.index];
        if (model >= shapes_.hats.size() || shapes_.hats[model].cap < 0 || shapes_.hats[model].bone >= f.soldier_palette_counts[n.index]) continue;
        const float size = saturate((reach_ - std::sqrt(n.away)) / (0.12f * reach_ + 0.01f));
        if (size <= 0.02f || static_cast<size_t>(first) + f.soldier_palette_counts[n.index] > f.skin_palettes.size()) continue;
        const bool lying = (s.team_and_flags & (1u << 6)) != 0u;
        Hat(f, shapes_.hats[model], Mat4::rotation_y(s.yaw) * Mat4::translation(s.pos), first, f.soldier_ids[n.index], lying, size);
    }
    // The player's own body, seen from outside
    if (f.player_downed_3p && f.player_downed_variant >= 0 && static_cast<size_t>(f.player_downed_variant) < shapes_.hats.size()) {
        const HatShape& hat = shapes_.hats[static_cast<size_t>(f.player_downed_variant)];
        const uint32_t first = f.player_downed_palette_offset, bones = f.player_downed_palette_count;
        if (hat.cap >= 0 && hat.bone < bones && static_cast<size_t>(first) + bones <= f.skin_palettes.size()) {
            Hat(f, hat, Mat4::rotation_y(f.player_downed_yaw) * Mat4::translation(f.player_downed_pos), first, kMaxSoldiers, !f.outside.on, 1.0f);
        }
    }
    std::erase_if(tails_, [&](const auto& t) { return picture_ - t.second.seen > 30u; });
}

void HolidayDress::Hat(RenderFrameData& f, const HatShape& hat, const Mat4& place, uint32_t palette, uint32_t who, bool lying, float size) {
    const Mat4& raw = f.skin_palettes[palette + hat.bone];
    Mat4 head = hat.mirror ? ConjugateMirrorX(raw) : raw;
    if (hat.moved) head = hat.inv_post * head * hat.post;
    head = head * place;
    const uint32_t ids = distance_sq(head.transform_point(hat.middle), f.camera_pos) < kHatShadow * kHatShadow ? kNearIds : kFarIds;
    Mat4 cap = head;
    if (size < 1.0f) cap = Mat4::translation(-hat.middle) * Mat4::scale(size) * Mat4::translation(hat.middle) * head;
    f.loose_meshes.push_back({ hat.cap, ids | (who * 2u), cap });

    // A ball of wool on a string: it falls, the air holds it back, the head is in its way, and so is the ground
    constexpr float kGravity = 9.81f, kAir = 3.2f, kStiff = 9.0f;
    const Vec3 fold = cap.transform_point(hat.fold), middle = cap.transform_point(hat.middle);
    const Vec3 up = normalize(fold - middle), side = normalize(head.transform_dir({ (who & 1u) != 0u ? 1.0f : -1.0f, 0.0f, -0.45f }));
    const Vec3 rest = normalize(side * 0.75f - up * 0.65f) * kTailLength;  // as the cloth would like to lie
    Tail& t = tails_[who];
    const bool fresh = t.seen == 0u || picture_ - t.seen > 2u || distance_sq(t.fold, fold) > 1.0f;
    if (fresh) {
        t.tip = t.was = fold + rest;
    } else if (dt_ > 0.0f) {
        const Vec3 speed = was_dt_ > 0.0f ? (t.tip - t.was) * (1.0f / was_dt_) : Vec3{};
        t.was = t.tip;
        t.tip += speed * (std::exp(-kAir * dt_) * dt_) + (Vec3{ 0.0f, -kGravity, 0.0f } + (fold + rest - t.tip) * (kStiff / kTailLength)) * (dt_ * dt_);
    }
    const float ground = lying ? place.m[3][1] + 0.05f : -1e9f;
    for (int round = 0; round < 3; ++round) {
        if (const Vec3 d = t.tip - middle; length_sq(d) < hat.round * hat.round) t.tip = middle + normalize(d, side) * hat.round;
        t.tip.y = std::max(t.tip.y, ground);
        t.tip = fold + normalize(t.tip - fold, side) * kTailLength;
    }
    t.fold = fold;
    t.seen = picture_;
    const Vec3 along = normalize(t.tip - fold), ahead = head.transform_dir({ 0.0f, 0.0f, 1.0f });
    const Vec3 right = normalize(cross(along, ahead), head.transform_dir({ 1.0f, 0.0f, 0.0f }));
    f.loose_meshes.push_back({ hat.tail, ids | (who * 2u + 1u), Mat4::scale(size) * AxesAt(right, along, cross(right, along), fold) });
}

} // namespace turncoat::render

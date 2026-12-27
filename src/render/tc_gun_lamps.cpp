#include "tc_gun_lamps.h"

#include "../core/tc_held_model.h"

#include <algorithm>
#include <cmath>

namespace turncoat::render {

namespace {

constexpr float kHalfPixel = 0.0007f; // metres one metre away: thinner lines are drawn this wide and fainter

// The beam before the glass, see FxQuadPS: kind 3
TcFxQuad beam_of(const GunLight& g, const CarriedSet::Beam& b, const Vec3& color, float at_end, const Vec3& eye) {
    TcFxQuad q;
    q.kind = 3.0f;
    q.pos = g.pos + g.dir * (b.length * 0.5f);
    q.dir = g.dir;
    q.half_w = b.length * 0.5f;
    q.half_h = std::max(b.width, std::max(distance(g.pos, eye), distance(g.pos + g.dir * b.length, eye)) * kHalfPixel);
    q.color = color * (b.width / q.half_h);
    q.level_min = b.width > 0.0f ? b.width_at_lens / b.width : 1.0f;
    q.level_max = at_end;
    q.light = 0.0f;
    return q;
}

} // namespace

void TcGunLamps::Update(const RenderFrameData& f, const TcFxData& data, const CarriedSet& set, const Frustum6Planes& frustum, float dt, float now) {
    lights.clear();
    quads.clear();
    found_.clear();
    for (Lit& l : lit_) l.hold -= dt;
    for (const GunLight& g : f.gun_lights) {
        if (g.kind == GunLight::Kind::Glint) continue;
        const float away = distance(g.pos, f.camera_pos);
        const bool lamp = g.kind == GunLight::Kind::Lamp;
        const CarriedSet::Beam& b = set.beams[lamp ? 0u : 1u];
        if (away < 40.0f && TestSphereInFrustum(frustum, g.pos, b.length)) {
            // Seen from the side the light goes through both walls of the cone; a laser's flickers
            if (lamp) quads.push_back(beam_of(g, b, Vec3{ 0.0083f, 0.0083f, 0.0068f }, 0.0f, f.camera_pos));
            else quads.push_back(beam_of(g, b, Vec3{ 20.0f, 0.0f, 0.0f } * std::fabs(std::sin(now * 60.0f)), 1.0f, f.camera_pos));
        }
        if (!lamp) {
            if (g.reach <= 0.0f || length_sq(g.normal) < 0.5f) continue;
            const Vec3 at = g.pos + g.dir * g.reach;
            const float from_eye = distance(at, f.camera_pos);
            if (from_eye > 80.0f || !TestSphereInFrustum(frustum, at, 0.1f)) continue;
            TcFxQuad q; // the red dot: kind 4
            q.kind = 4.0f;
            q.pos = at + normalize(f.camera_pos - at) * std::min(0.03f, from_eye * 0.5f) + g.normal * 0.01f;
            const float true_size = g.reach * std::tan(data.laser.half_angle);
            q.half_w = q.half_h = std::max(true_size, from_eye * kHalfPixel * 2.4f);
            // What a grey wall sends back of its light; there is no wet shine in it
            q.color = data.laser.color * (0.3f * data.laser.half_m2 / (data.laser.half_m2 + g.reach * g.reach) * std::sqrt(true_size / q.half_w));
            q.light = 0.0f;
            quads.push_back(q);
            continue;
        }
        const uint32_t id = g.soldier < f.soldier_ids.size() ? f.soldier_ids[g.soldier] : g.soldier;
        const auto was = std::find_if(lit_.begin(), lit_.end(), [&](const Lit& l) { return l.soldier == id; });
        if (was != lit_.end()) { was->light.pos = g.pos; was->light.axis = g.dir; }
        if (!g.seen && !g.spot_seen) continue; // on another floor or behind a wall, which would not stop its light
        const float len = g.reach > 0.0f ? std::min(g.reach, data.lamp_3p.radius) : data.lamp_3p.radius;
        if (!TestSphereInFrustum(frustum, g.pos + g.dir * (len * 0.5f), len * 0.5f + 2.0f)) continue;
        const float near_by = distance(f.camera_pos, g.pos + g.dir * clamp_val(dot(f.camera_pos - g.pos, g.dir), 0.0f, len));
        found_.push_back({ &g, id, was != lit_.end() ? near_by * 0.7f : near_by }); // no toggling between two at the same distance
    }
    std::sort(found_.begin(), found_.end(), [](const Found& a, const Found& b) { return a.away < b.away; });
    if (found_.size() > kMostLights) found_.resize(kMostLights);
    for (const Found& n : found_) {
        auto it = std::find_if(lit_.begin(), lit_.end(), [&](const Lit& l) { return l.soldier == n.soldier; });
        if (it == lit_.end()) {
            Lit l;
            l.soldier = n.soldier;
            l.light.pos = n.of->pos;
            l.light.axis = n.of->dir;
            it = lit_.insert(lit_.end(), l);
        }
        it->hold = 0.25f;
    }
    for (Lit& l : lit_) l.power = saturate(l.power + (l.hold > 0.0f ? dt : -dt) * 6.0f);
    std::erase_if(lit_, [](const Lit& l) { return l.power <= 0.0f && l.hold <= 0.0f; });
    std::sort(lit_.begin(), lit_.end(), [](const Lit& a, const Lit& b) { return a.power > b.power; });
    for (const Lit& l : lit_) {
        if (lights.size() == kMostLights) break;
        TcFxLight o = l.light;
        o.lamp = true;
        o.radius = data.lamp_3p.radius;
        o.color = data.lamp_3p.color * (l.power * l.power);
        o.half_m2 = data.lamp_3p.half_m2;
        o.cos_outer = data.lamp_3p.cos_outer;
        o.cos_inner = data.lamp_3p.cos_inner;
        lights.push_back(o);
    }
}

} // namespace turncoat::render

#pragma once

// Gadgets that stand, lie or fly about on TC maps: how they are turned. The simulation and joined clients fill
// RenderFrameData::things with it, both renderers draw that list (render/carried_draws.h).

#include "types.h"

#include <bit>
#include <cmath>
#include <vector>

namespace turncoat {

inline Mat4 AxesAt(const Vec3& right, const Vec3& up, const Vec3& fwd, const Vec3& pos) {
    Mat4 m = Mat4::identity();
    const Vec3 row[4] = { right, up, fwd, pos };
    for (int r = 0; r < 4; ++r) {
        m.m[r][0] = row[r].x;
        m.m[r][1] = row[r].y;
        m.m[r][2] = row[r].z;
    }
    return m;
}

// On a surface: its own up along the normal, facing `yaw` (0 = +z) as far as the slope allows.
inline Mat4 StandingOn(const Vec3& pos, const Vec3& normal, float yaw) {
    const Vec3 up = normalize(normal, { 0.0f, 1.0f, 0.0f });
    Vec3 fwd{ std::sin(yaw), 0.0f, std::cos(yaw) };
    fwd = fwd - up * dot(fwd, up);
    if (length_sq(fwd) < 0.01f) fwd = Vec3{ 0.0f, 1.0f, 0.0f } - up * up.y; // flat against the wall somebody looks at
    fwd = normalize(fwd, { 0.0f, 0.0f, 1.0f });
    return AxesAt(cross(up, fwd), up, fwd, pos);
}

// How far the origin of its model is above what it stands on: the MAV has long legs, the robot's belts reach 8 cm below it.
inline float LiftOf(KitGadgetId gadget) { return gadget == KitGadgetId::Mav ? 0.42f : (gadget == KitGadgetId::EodBot ? 0.08f : 0.0f); }

inline Mat4 StandingOn(const Vec3& pos, const Vec3& normal, float yaw, KitGadgetId gadget) {
    return StandingOn(pos + normalize(normal, { 0.0f, 1.0f, 0.0f }) * LiftOf(gadget), normal, yaw);
}

// A rocket or a shell.
inline Mat4 FlyingAlong(const Vec3& pos, const Vec3& vel) {
    const Vec3 fwd = normalize(vel, { 0.0f, 0.0f, 1.0f });
    const Vec3 right = normalize(cross(std::fabs(fwd.y) < 0.98f ? Vec3{ 0.0f, 1.0f, 0.0f } : Vec3{ 1.0f, 0.0f, 0.0f }, fwd), { 1.0f, 0.0f, 0.0f });
    return AxesAt(right, cross(fwd, right), fwd, pos);
}

// Something thrown: it turns with the way it makes, so it lies still when it has come to rest.
inline Mat4 TumblingAt(const Vec3& pos) {
    return Mat4::rotation_x((pos.x + pos.z) * 2.3f + pos.y * 3.1f) * Mat4::rotation_y((pos.x - pos.z) * 1.7f) * Mat4::translation(pos);
}

// What a joined client knows of them: no numbers, but whatever lies still can be told by its place.
inline void ThingsOfOthers(const std::vector<DeployedGadgetRenderInstance>& gadgets, const std::vector<Vec3>& grenades, std::vector<LooseThing>& out) {
    out.clear();
    for (const DeployedGadgetRenderInstance& g : gadgets) {
        LooseThing t;
        t.id = (std::bit_cast<uint32_t>(g.pos.x) * 31u ^ std::bit_cast<uint32_t>(g.pos.z)) | 0x80000000u;
        t.gadget = static_cast<uint8_t>(g.gadget_id);
        t.team = static_cast<uint8_t>(g.team);
        t.world = StandingOn(g.pos, g.normal, g.yaw, static_cast<KitGadgetId>(g.gadget_id));
        out.push_back(t);
    }
    for (size_t k = 0u; k < grenades.size(); ++k) out.push_back({ 0x40000000u | static_cast<uint32_t>(k), 0u, 1u, TumblingAt(grenades[k]) });
}

} // namespace turncoat

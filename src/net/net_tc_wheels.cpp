#include "net_tc_wheels.h"

#include <algorithm>

namespace turncoat::net {

namespace {

constexpr float kRunsOn = 0.1f;       // s a vehicle goes on by itself when the next word of it is late
constexpr float kOtherPlace = 12.0f;  // m between two stands: it has not driven there

NetWheel Told(const VehicleRenderState& v, uint32_t index, uint8_t side) {
    NetWheel w;
    w.index = index;
    w.kind = v.kind;
    w.tc_no = v.tc_no;
    w.mesh_set = std::min<uint8_t>(v.mesh_set, 63u);
    w.absent = v.absent;
    if (w.absent) return w;
    w.team = static_cast<uint8_t>(clamp_val(v.team, 0, 2));
    w.wreck = v.is_wreck;
    w.burns = v.on_fire;
    w.turbo = v.turbo_active;
    w.spotted = side >= 1u && side <= 2u && (v.spotted_by & (1u << (side - 1u))) != 0u;
    w.at = v.transform.translation_part();
    w.fwd = normalize(v.transform.forward_axis(), { 0.0f, 0.0f, 1.0f });
    w.up = normalize(v.transform.up_axis(), { 0.0f, 1.0f, 0.0f });
    w.turret_yaw = v.turret_yaw;
    w.turret_pitch = v.turret_pitch;
    w.rotor = v.rotor_angle - kTwoPi * std::floor(v.rotor_angle / kTwoPi);
    w.speed = v.speed;
    w.left01 = v.is_wreck || v.hp <= 0.0f ? 0.0f : std::max(1.0f / 255.0f, saturate(v.hp / std::max(1.0f, v.max_hp)));
    w.pylons = std::min<uint8_t>(v.hardpoint_count, 32u);
    w.missiles = v.mounted_missile_mask;
    w.crew = v.crew;
    for (size_t k = 0u; k < w.crew.size(); ++k) {
        w.crew_yaw[k] = wrap_angle(v.crew_yaw[k]);
        w.crew_pitch[k] = v.crew_pitch[k];
    }
    w.recoil = v.recoil;
    return w;
}

} // namespace

std::vector<std::vector<uint8_t>> WriteWheels(const RenderFrameData& f, uint32_t tick, uint32_t step, uint8_t side, bool all) {
    std::vector<std::vector<uint8_t>> out;
    NetWheels p;
    p.tick = tick;
    p.time_sec = f.time_sec;
    p.all = static_cast<uint32_t>(std::min<size_t>(f.vehicles.size(), kMaxVehicles));
    const auto send = [&] {
        if (p.wheels.empty()) return;
        HudWriter w;
        VisitWheels(w, p);
        out.push_back(w.to.Done());
        p.wheels.clear();
    };
    for (uint32_t i = 0u; i < p.all; ++i) {
        const VehicleRenderState& v = f.vehicles[i];
        const bool busy = !v.absent && (v.speed > 0.02f || std::any_of(v.crew.begin(), v.crew.end(), [](uint16_t who) { return who != 0xFFFFu; }));
        if (!all && !busy && (i + step) % kStandingWheelsEvery != 0u) continue;
        p.wheels.push_back(Told(v, i, side));
        if (p.wheels.size() == kWheelsPerPacket) send();
    }
    send();
    return out;
}

void WheelsIn::Take(const uint8_t* payload, size_t n) {
    HudReader r(payload, n);
    NetWheels p;
    VisitWheels(r, p);
    if (!r.Done()) return;
    if (p.time_sec < newest_ - 2.0f) of_.clear(); // another round
    if (of_.empty()) newest_ = p.time_sec;
    newest_ = std::max(newest_, p.time_sec);
    if (of_.size() != p.all) of_.assign(p.all, Way{});
    for (const NetWheel& w : p.wheels) {
        if (w.index >= of_.size()) continue;
        Way& way = of_[w.index];
        if (way.n > 0u) {
            const Stand& last = way.of[way.n - 1u];
            if (p.time_sec <= last.time_sec) continue;
            if (last.w.absent != w.absent || last.w.wreck != w.wreck || last.w.tc_no != w.tc_no || distance_sq(last.w.at, w.at) > kOtherPlace * kOtherPlace) way.n = 0u;
        }
        if (way.n == way.of.size()) {
            std::move(way.of.begin() + 1, way.of.end(), way.of.begin());
            --way.n;
        }
        way.of[way.n++] = { p.time_sec, w };
    }
}

bool WheelsIn::At(size_t index, double clock, NetWheel& out) const {
    if (index >= of_.size() || of_[index].n == 0u) return false;
    const Way& way = of_[index];
    uint32_t at = way.n - 1u;
    while (at > 0u && way.of[at].time_sec > clock) --at;
    const Stand& a = way.of[at];
    out = way.of[way.n - 1u].w; // whatever does not move is as it was told last
    out.at = a.w.at;
    out.fwd = a.w.fwd;
    out.up = a.w.up;
    out.turret_yaw = a.w.turret_yaw;
    out.turret_pitch = a.w.turret_pitch;
    out.rotor = a.w.rotor;
    out.speed = a.w.speed;
    out.recoil = a.w.recoil;
    out.crew_yaw = a.w.crew_yaw;
    out.crew_pitch = a.w.crew_pitch;
    const bool late = at + 1u == way.n; // no news from beyond that time: it goes on as it went
    if (late && (at == 0u || a.time_sec - way.of[at - 1u].time_sec > 2.0f * kRunsOn)) return true;
    const Stand& b = late ? a : way.of[at + 1u];
    const Stand& from = late ? way.of[at - 1u] : a;
    const float apart = std::max(1.0e-4f, b.time_sec - from.time_sec);
    const float k = late ? 1.0f + clamp_val(static_cast<float>(clock - a.time_sec), 0.0f, kRunsOn) / apart : saturate(static_cast<float>(clock - from.time_sec) / apart);
    out.at = from.w.at + (b.w.at - from.w.at) * k;
    out.fwd = normalize(from.w.fwd + (b.w.fwd - from.w.fwd) * k, b.w.fwd);
    out.up = normalize(from.w.up + (b.w.up - from.w.up) * k, b.w.up);
    out.turret_yaw = wrap_angle(from.w.turret_yaw + wrap_angle(b.w.turret_yaw - from.w.turret_yaw) * std::min(1.0f, k));
    out.turret_pitch = lerp(from.w.turret_pitch, b.w.turret_pitch, std::min(1.0f, k));
    out.rotor = from.w.rotor + wrap_angle(b.w.rotor - from.w.rotor) * k;
    out.speed = lerp(from.w.speed, b.w.speed, std::min(1.0f, k));
    out.recoil = lerp(from.w.recoil, b.w.recoil, std::min(1.0f, k));
    for (size_t c = 0u; c < out.crew.size(); ++c) {
        if (from.w.crew[c] != b.w.crew[c]) continue;
        out.crew_yaw[c] = wrap_angle(from.w.crew_yaw[c] + wrap_angle(b.w.crew_yaw[c] - from.w.crew_yaw[c]) * std::min(1.0f, k));
        out.crew_pitch[c] = lerp(from.w.crew_pitch[c], b.w.crew_pitch[c], std::min(1.0f, k));
    }
    return true;
}

void WheelsIn::Show(std::vector<VehicleRenderState>& out, double clock, const LoadedLevel* level, uint8_t team) const {
    out.assign(of_.size(), VehicleRenderState{});
    for (size_t i = 0u; i < out.size(); ++i) {
        VehicleRenderState& v = out[i];
        NetWheel w;
        const bool told = At(i, clock, w);
        v.vehicle_id = static_cast<int32_t>(i);
        v.kind = w.kind;
        v.tc_no = w.tc_no;
        v.mesh_set = w.mesh_set;
        v.absent = !told || w.absent;
        if (v.absent) { // nothing to be seen of it
            v.is_wreck = v.broke_up = true;
            v.hp = 0.0f;
            v.hardpoint_count = 0u;
            continue;
        }
        const Vec3 right = normalize(cross(w.up, w.fwd), { 1.0f, 0.0f, 0.0f }), up = cross(w.fwd, right);
        Mat4 turn = Mat4::identity();
        const Vec3* const axes[3] = { &right, &up, &w.fwd };
        for (size_t r = 0u; r < 3u; ++r) {
            turn.m[r][0] = axes[r]->x;
            turn.m[r][1] = axes[r]->y;
            turn.m[r][2] = axes[r]->z;
        }
        v.pos = w.at;
        v.yaw = std::atan2(w.fwd.x, w.fwd.z);
        v.rotor_angle = w.rotor;
        v.speed = w.speed;
        v.max_hp = 100.0f;
        v.hp = w.left01 * v.max_hp;
        v.team = w.team;
        v.turbo_active = w.turbo;
        v.is_wreck = w.wreck;
        v.damage_frac = w.wreck ? 1.0f : saturate(1.0f - w.left01);
        v.on_fire = w.burns;
        v.turret_yaw = w.turret_yaw;
        v.turret_pitch = w.turret_pitch;
        v.crew = w.crew;
        v.crew_yaw = w.crew_yaw;
        v.crew_pitch = w.crew_pitch;
        v.recoil = w.recoil;
        v.hardpoint_count = w.pylons;
        v.mounted_missile_mask = w.missiles;
        v.spotted_for_player = w.spotted && !w.wreck && w.team != 0u && w.team != team;
        v.spotted_timer = v.spotted_for_player ? 9.0f : 0.0f;
        float scale = 1.0f;
        if (level != nullptr) {
            const auto sets = VehicleMeshSets(*level);
            if (w.mesh_set < sets.size()) {
                const VehicleMeshSet& m = *sets[w.mesh_set];
                v.body_mesh_id = m.body_mesh_id;
                v.main_rotor_mesh_id = m.main_rotor_mesh_id;
                v.tail_rotor_mesh_id = m.tail_rotor_mesh_id;
                v.main_rotor_offset = m.main_rotor_offset;
                v.tail_rotor_offset = m.tail_rotor_offset;
                v.interior_mesh_id = m.interior_mesh_id;
                v.turret_mesh_id = m.turret_mesh_id;
                v.turret_offset = m.turret_offset;
                scale = m.scale;
            }
        }
        v.transform = Mat4::scale(scale) * turn * Mat4::translation(w.at);
    }
}

} // namespace turncoat::net

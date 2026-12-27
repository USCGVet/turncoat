#include "vehicle_rigs.h"

#include <algorithm>
#include <cmath>

namespace turncoat::sim {

namespace {

using Rig = TcWheelRig;

constexpr float kBonesTo = 420.0f;     // m: beyond that nobody sees whether a wheel turns
constexpr float kTurretTo = 950.0f;    // a barrel that points up is seen from further away
constexpr float kGroundTo = 90.0f;     // and what the ground under a wheel is like from here only
constexpr float kElsewhere = 8.0f;     // m between two pictures: it has not driven there
constexpr float kFlapTurns = 0.32f;    // radians at full stick for a RotationScale of 1
constexpr float kLegFolds = 1.45f;     // radians a leg of the landing gear folds by

Mat4 around(const Mat4& at, const Mat4& turn) { return at.inverse() * turn * at; }

float eased(float from, float to, float rate, float dt) { return from + (to - from) * (1.0f - std::exp(-rate * dt)); }

float whole_turns_off(float a) { return a - kTwoPi * std::floor(a / kTwoPi); }

bool is_track(uint8_t role) { return role >= static_cast<uint8_t>(VehicleBoneRole::TrackLeft) && role <= static_cast<uint8_t>(VehicleBoneRole::TrackWheelRight); }

// The joint the turret of its own mesh turns with, -1 = there is none
int32_t turret_of(const Rig& rig, const VehicleRenderState& v) {
    if (v.turret_mesh_id < 0 || v.kind == VehicleKind::BlackHawk) return -1; // door guns are drawn like the body
    int32_t best = -1;
    float near_ = 0.6f;
    for (size_t j = 0u; j < rig.joints.size(); ++j) {
        const Rig::Joint& k = rig.joints[j];
        const float d = std::hypot(k.at.m[3][0] - v.turret_offset.x, k.at.m[3][2] - v.turret_offset.z);
        if (k.by == Rig::Joint::By::Yaw && k.on < 0 && d < near_) { near_ = d; best = static_cast<int32_t>(j); }
    }
    return best;
}

Mat4 roller_moves(const Rig::Roller& w, const Vec3& at, float roll, float steer, float lift) {
    Mat4 m = Mat4::translation({ -at.x, -at.y, -at.z }) * Mat4::rotation_x(roll);
    if (w.steered) m = m * Mat4::rotation_y(steer);
    return m * Mat4::translation({ at.x, at.y + lift, at.z });
}

} // namespace

void VehicleRigs::Begin(const LoadedLevel& level) {
    models_.clear();
    of_.clear();
    time_ = -1.0f;
    const auto add = [&](int32_t id, const std::vector<uint8_t>& roles, const TcVehicleBoneRoles& all) {
        if (id < 0 || static_cast<size_t>(id) >= level.meshes.size() || models_.count(id) != 0u) return;
        const LoadedMesh& mesh = level.meshes[static_cast<size_t>(id)];
        Model m;
        m.skinned = mesh.skinning_valid() && !mesh.inv_bind_poses.empty();
        m.roles = roles;
        m.track_v = all.track_v_per_m;
        if (mesh.has_skin_post_transform) m.moved = mesh.skin_post_transform;
        m.mirrored = mesh.needs_palette_mirror_x();
        for (const Mat4& inv : mesh.inv_bind_poses) {
            const Mat4 rest = inv.inverse();
            m.at.push_back({ m.mirrored ? -rest.m[3][0] : rest.m[3][0], rest.m[3][1], rest.m[3][2] });
        }
        models_.emplace(id, std::move(m));
    };
    for (const VehicleMeshSet* s : VehicleMeshSets(level)) {
        if (!s || s->body_mesh_id < 0) continue;
        add(s->body_mesh_id, s->bone_roles.body_roles, s->bone_roles);
        add(s->turret_mesh_id, s->bone_roles.turret_roles, s->bone_roles);
        add(s->main_rotor_mesh_id, {}, s->bone_roles);
        add(s->tail_rotor_mesh_id, {}, s->bone_roles);
    }
}

void VehicleRigs::Drive(Memory& m, const Rig& rig, VehicleRenderState& v, float dt, float far_m, const Ground& ground) {
    const Mat4& now = v.transform;
    const Mat4 moved = models_.find(m.body)->second.moved;
    const Vec3 fwd = normalize(now.forward_axis(), { 0.0f, 0.0f, 1.0f }), right = normalize(now.right_axis(), { 1.0f, 0.0f, 0.0f });
    const Vec3 up = normalize(now.up_axis(), { 0.0f, 1.0f, 0.0f });
    const Vec3 was_up = normalize(m.was.up_axis(), up), was_right = normalize(m.was.right_axis(), right);
    m.forward = eased(m.forward, dot(now.translation_part() - m.was.translation_part(), fwd) / dt, 10.0f, dt);
    const float yaws = std::asin(clamp_val(dot(fwd, was_right), -1.0f, 1.0f)) / dt;
    m.turn = eased(m.turn, yaws, 10.0f, dt);
    m.lean[0] = eased(m.lean[0], -std::asin(clamp_val(dot(right, was_up), -1.0f, 1.0f)) / dt, 6.0f, dt); // to the right
    m.lean[1] = eased(m.lean[1], std::asin(clamp_val(dot(fwd, was_up), -1.0f, 1.0f)) / dt, 6.0f, dt);    // nose up
    m.lean[2] = eased(m.lean[2], yaws, 6.0f, dt);

    // The wheels in front point along the bend it drives. Standing still they stay as they are.
    if (std::fabs(m.forward) > 0.3f) {
        const float pace = std::copysign(std::max(std::fabs(m.forward), 1.5f), m.forward);
        m.steer = eased(m.steer, clamp_val(m.turn / pace, -0.25f, 0.25f), 6.0f, dt);
    }
    float axle = 0.0f; // the one that does not steer
    uint32_t fixed = 0u;
    for (const Rig::Roller& w : rig.rollers) if (!w.steered && w.track < 0) { axle += w.at.z; ++fixed; }
    if (fixed > 0u) axle /= static_cast<float>(fixed);

    std::array<float, 2> went{};
    std::array<bool, 2> told{};
    const bool feels = ground && far_m < kGroundTo;
    for (size_t k = 0u; k < rig.rollers.size(); ++k) {
        const Rig::Roller& w = rig.rollers[k];
        const Vec3 at = moved.transform_point(w.at), here = now.transform_point(at), step = here - m.was.transform_point(at);
        float along = dot(step, fwd);
        if (w.steered) {
            const float a = std::atan((w.at.z - axle) * m.steer);
            along = along * std::cos(a) + dot(step, right) * std::sin(a);
        }
        m.roll[k] = whole_turns_off(m.roll[k] + along / w.radius);
        if (w.track >= 0 && !told[static_cast<size_t>(w.track)]) {
            told[static_cast<size_t>(w.track)] = true;
            went[static_cast<size_t>(w.track)] = along;
        }
        if (w.rides != Rig::Roller::Rides::Ground) continue;
        const float want = feels ? clamp_val(ground(here) + w.radius - here.y, -w.down, w.up) : 0.0f;
        m.lift[k] = eased(m.lift[k], want, 16.0f, dt);
    }
    // Some of them go along with the two next to them
    for (size_t k = 0u; k < rig.rollers.size(); ++k) {
        const Rig::Roller& w = rig.rollers[k];
        if (w.rides != Rig::Roller::Rides::Between) continue;
        float before = 1.0e9f, behind = 1.0e9f, a = 0.0f, b = 0.0f;
        for (size_t o = 0u; o < rig.rollers.size(); ++o) {
            const Rig::Roller& n = rig.rollers[o];
            if (n.rides != Rig::Roller::Rides::Ground || n.track != w.track || (n.at.x < 0.0f) != (w.at.x < 0.0f)) continue;
            const float d = n.at.z - w.at.z;
            if (d >= 0.0f && d < before) { before = d; a = m.lift[o]; }
            if (d <= 0.0f && -d < behind) { behind = -d; b = m.lift[o]; }
        }
        m.lift[k] = before > 1.0e8f ? (behind > 1.0e8f ? 0.0f : b) : behind > 1.0e8f ? a : (a * behind + b * before) / std::max(1.0e-3f, before + behind);
    }
    // A link of a track that lies on the ground stays where it is, however fast the hull goes over it
    const std::array<float, 2>& v_per_m = models_.find(m.body)->second.track_v;
    for (size_t t = 0u; t < 2u; ++t) {
        m.slid[t] += went[t] * v_per_m[t];
        m.slid[t] -= std::floor(m.slid[t]);
    }

    if (!rig.rotors.empty()) {
        const bool runs = v.crew[0] != 0xFFFFu;
        m.engine = eased(m.engine, runs ? rig.engine_top : 0.0f, runs ? rig.engine_up : rig.engine_down, dt);
        for (const Rig::Rotor& r : rig.rotors) {
            float& a = m.rotor[r.lies ? 0u : 1u];
            a = whole_turns_off(a + m.engine * r.times * dt);
        }
    }
    if (v.kind == VehicleKind::Jet || v.kind == VehicleKind::A10Warthog) { // the wheels of a helicopter stay out
        const float high = ground ? v.pos.y - ground(v.pos) : 0.0f;
        const float want = high < 4.0f || (high < 22.0f && m.forward < 62.0f) ? 1.0f : 0.0f;
        m.gear = clamp_val(m.gear + clamp_val(want - m.gear, -0.5f * dt, 0.5f * dt), 0.0f, 1.0f);
        m.hover = eased(m.hover, high > 3.0f ? clamp_val(1.0f - (m.forward - 12.0f) / 22.0f, 0.0f, 1.0f) : 0.0f, 1.4f, dt);
    }
}

void VehicleRigs::Aim(Memory& m, const Rig& rig, const VehicleRenderState& v, int32_t turret) {
    const Vec3 fwd = normalize(v.transform.forward_axis(), { 0.0f, 0.0f, 1.0f }), right = normalize(v.transform.right_axis(), { 1.0f, 0.0f, 0.0f });
    const Vec3 up = normalize(v.transform.up_axis(), { 0.0f, 1.0f, 0.0f });
    // The same direction as the vehicle sees it, however it leans
    const auto seen = [&](float yaw, float pitch, float& to_side, float& to_top) {
        const Vec3 d{ std::sin(yaw) * std::cos(pitch), std::sin(pitch), std::cos(yaw) * std::cos(pitch) };
        to_side = std::atan2(dot(d, right), dot(d, fwd));
        to_top = std::asin(clamp_val(dot(d, up), -1.0f, 1.0f));
    };
    for (size_t j = 0u; j < rig.joints.size(); ++j) {
        const Rig::Joint& k = rig.joints[j];
        const bool main = turret >= 0 && (static_cast<int32_t>(j) == turret || (k.on >= 0 && k.seat == rig.joints[static_cast<size_t>(turret)].seat));
        const bool manned = k.seat < v.crew.size() && v.crew[k.seat] != 0xFFFFu;
        float side = 0.0f, top = 0.0f;
        if (main) seen(v.turret_yaw, v.turret_pitch, side, top);
        else if (manned) seen(v.crew_yaw[k.seat], v.crew_pitch[k.seat], side, top);
        if (main || manned) {
            if (k.by == Rig::Joint::By::Yaw) {
                side -= std::atan2(k.at.m[2][0], k.at.m[2][2]);
                for (int16_t p = k.on; p >= 0; p = rig.joints[static_cast<size_t>(p)].on) if (rig.joints[static_cast<size_t>(p)].by == Rig::Joint::By::Yaw) side -= m.yaw[static_cast<size_t>(p)];
                m.yaw[j] = wrap_angle(side);
            } else if (k.by == Rig::Joint::By::Pitch) {
                m.pitch[j] = top;
            }
        }
        Mat4 t = Mat4::identity();
        switch (k.by) {
            case Rig::Joint::By::Yaw: t = around(k.at, Mat4::rotation_y(m.yaw[j])); break;
            case Rig::Joint::By::Pitch: t = around(k.at, Mat4::rotation_x(-m.pitch[j])); break;
            case Rig::Joint::By::Recoil: t = main ? Mat4::translation(normalize(k.at.forward_axis(), { 0.0f, 0.0f, 1.0f }) * (-0.4f * v.recoil)) : t; break;
            case Rig::Joint::By::Gear: t = around(k.at, Mat4::rotation_x((1.0f - m.gear) * kLegFolds)); break;
            default: break;
        }
        m.joints[j] = k.on >= 0 ? t * m.joints[static_cast<size_t>(k.on)] : t; // what a joint hangs on comes before it
    }
}

void VehicleRigs::Bones(const Memory& m, const Rig& rig, const Model& model, const VehicleRenderState& v, int32_t turret, bool on_turret, std::vector<Mat4>& out) const {
    const size_t n = model.at.size();
    out.assign(n, Mat4::identity());
    float axle = 0.0f;
    uint32_t fixed = 0u;
    for (const Rig::Roller& w : rig.rollers) if (!w.steered && w.track < 0) { axle += w.at.z; ++fixed; }
    if (fixed > 0u) axle /= static_cast<float>(fixed);
    const auto put = [&](int16_t part, const Mat4& t) { if (part >= 0 && static_cast<size_t>(part) < n) out[static_cast<size_t>(part)] = t; };

    for (size_t k = 0u; k < rig.rollers.size(); ++k) {
        const Rig::Roller& w = rig.rollers[k];
        put(w.part, roller_moves(w, w.at, m.roll[k], std::atan((w.at.z - axle) * m.steer), m.lift[k]));
    }
    for (const Rig::Flap& f : rig.flaps) {
        const float stick = f.by == Rig::Flap::By::Pitch ? m.lean[1] / 0.9f : f.by == Rig::Flap::By::Yaw ? m.lean[2] / 0.6f : m.lean[0] / 1.8f;
        const float a = clamp_val(-f.times * clamp_val(stick, -1.0f, 1.0f) * kFlapTurns, -0.6f, 0.6f);
        put(f.part, around(f.at, f.by == Rig::Flap::By::Yaw ? Mat4::rotation_y(a) : Mat4::rotation_x(a)));
    }
    for (const Rig::Rotor& r : rig.rotors) {
        const float a = m.rotor[r.lies ? 0u : 1u];
        const Mat4 t = around(r.at, r.lies ? Mat4::rotation_y(a) : Mat4::rotation_x(a));
        const bool fast = r.fast >= 0 && r.slow >= 0 && m.engine > 0.95f * std::min(r.fast_above, rig.engine_top);
        put(r.slow, fast ? Mat4::scale(0.0f) : t);
        put(r.fast, r.slow >= 0 && !fast ? Mat4::scale(0.0f) : t);
    }
    for (size_t b = 0u; b < n; ++b) {
        const uint8_t role = b < model.roles.size() ? model.roles[b] : uint8_t{ 0u };
        if (is_track(role)) {
            const size_t side = role == static_cast<uint8_t>(VehicleBoneRole::TrackRight) || role == static_cast<uint8_t>(VehicleBoneRole::TrackWheelRight) ? 1u : 0u;
            int32_t with = -1; // the wheel this bone sits at
            float near_ = 0.3f;
            for (size_t k = 0u; k < rig.rollers.size(); ++k) {
                const Rig::Roller& w = rig.rollers[k];
                const float d = std::fabs(w.at.z - model.at[b].z);
                if (w.track == static_cast<int8_t>(side) && w.rides != Rig::Roller::Rides::Fixed && d < near_) { near_ = d; with = static_cast<int32_t>(k); }
            }
            if (role >= static_cast<uint8_t>(VehicleBoneRole::TrackWheelLeft)) {
                if (with >= 0) out[b] = roller_moves(rig.rollers[static_cast<size_t>(with)], model.at[b], m.roll[static_cast<size_t>(with)], 0.0f, m.lift[static_cast<size_t>(with)]);
                continue;
            }
            if (with >= 0) out[b] = Mat4::translation({ 0.0f, m.lift[static_cast<size_t>(with)], 0.0f });
            out[b].m[2][3] = m.slid[side]; // nobody else uses that corner: the shaders push the picture along by it (TrackSlide)
            continue;
        }
        if (role == static_cast<uint8_t>(VehicleBoneRole::Radar) && !v.is_wreck) {
            out[b] = around(Mat4::translation(model.at[b]), Mat4::rotation_y(whole_turns_off(time_ * 3.1f)));
        } else if (role == static_cast<uint8_t>(VehicleBoneRole::HoverNozzle)) { // down while it hovers
            out[b] = around(Mat4::translation(model.at[b]), Mat4::rotation_x(m.hover * 1.52f));
        }
        const int16_t j = b < rig.hangs_on.size() ? rig.hangs_on[b] : int16_t{ -1 };
        if (j >= 0) out[b] = out[b] * m.joints[static_cast<size_t>(j)];
        else if (on_turret && turret >= 0) out[b] = out[b] * m.joints[static_cast<size_t>(turret)];
        if (j >= 0 && rig.joints[static_cast<size_t>(j)].by == Rig::Joint::By::Gear && m.gear < 0.02f) out[b] = Mat4::scale(0.0f); // behind its doors
    }
}

void VehicleRigs::Turn(RenderFrameData& frame, const std::vector<TcWheelSpec>& specs, const Ground& ground) {
    float dt = time_ < 0.0f ? 0.0f : frame.time_sec - time_;
    if (time_ < 0.0f || dt < 0.0f || dt > 1.0f) {
        for (Memory& m : of_) m.known = false;
        dt = 0.0f;
    }
    time_ = frame.time_sec;
    of_.resize(frame.vehicles.size());
    const auto give = [&](const std::vector<Mat4>& now, std::vector<Mat4>& before, uint32_t& at, uint32_t& was_at, uint32_t& count, bool& there) {
        at = static_cast<uint32_t>(frame.skin_palettes.size());
        frame.skin_palettes.insert(frame.skin_palettes.end(), now.begin(), now.end());
        was_at = static_cast<uint32_t>(frame.prev_skin_palettes.size());
        const std::vector<Mat4>& was = before.size() == now.size() ? before : now;
        frame.prev_skin_palettes.insert(frame.prev_skin_palettes.end(), was.begin(), was.end());
        count = static_cast<uint32_t>(now.size());
        there = true;
        before = now;
    };
    for (size_t i = 0u; i < of_.size(); ++i) {
        VehicleRenderState& v = frame.vehicles[i];
        Memory& m = of_[i];
        const auto model = models_.find(v.body_mesh_id);
        if (v.tc_no < 0 || static_cast<size_t>(v.tc_no) >= specs.size() || v.absent || v.broke_up || model == models_.end()) {
            m.known = false;
            continue;
        }
        const Rig& rig = specs[static_cast<size_t>(v.tc_no)].rig;
        const bool other = m.body != v.body_mesh_id || m.roll.size() != rig.rollers.size() || m.joints.size() != rig.joints.size();
        if (!m.known || other || (m.wreck && !v.is_wreck) || distance_sq(m.was.translation_part(), v.transform.translation_part()) > kElsewhere * kElsewhere) {
            m = Memory{};
            m.body = v.body_mesh_id;
            m.roll.assign(rig.rollers.size(), 0.0f);
            m.lift.assign(rig.rollers.size(), 0.0f);
            m.yaw.assign(rig.joints.size(), 0.0f);
            m.pitch.assign(rig.joints.size(), 0.0f);
            m.joints.assign(rig.joints.size(), Mat4::identity());
            m.was = v.transform;
        }
        m.wreck = v.is_wreck;
        const float far_m = distance(v.pos, frame.camera_pos);
        if (!v.is_wreck && dt > 0.0f) Drive(m, rig, v, dt, far_m, ground); // a wreck stands still
        m.was = v.transform;
        m.known = true;
        const int32_t turret = turret_of(rig, v);
        if (!v.is_wreck) Aim(m, rig, v, turret);

        if (model->second.skinned && far_m < kBonesTo) {
            Bones(m, rig, model->second, v, turret, false, bones_);
            if (model->second.mirrored) for (Mat4& b : bones_) b = ConjugateMirrorX(b);
            give(bones_, m.body_was, v.palette_offset, v.prev_palette_offset, v.bone_count, v.has_skinning);
        } else {
            m.body_was.clear();
        }
        const auto top = models_.find(v.turret_mesh_id);
        if (top != models_.end() && top->second.skinned && far_m < kTurretTo) {
            Bones(m, rig, top->second, v, turret, true, bones_);
            if (turret >= 0) {
                // It is drawn standing upright on its place, turned by `turret_yaw`: these bring it back to where the hull holds it
                const Mat4 shown = Mat4::translation({ -v.turret_offset.x, -v.turret_offset.y, -v.turret_offset.z }) * Mat4::rotation_y(v.turret_yaw) *
                                   Mat4::translation(v.transform.transform_point(v.turret_offset));
                const Mat4 held = model->second.moved * v.transform * shown.inverse() * model->second.moved.inverse();
                for (Mat4& b : bones_) b = b * held;
            }
            if (top->second.mirrored) for (Mat4& b : bones_) b = ConjugateMirrorX(b);
            give(bones_, m.turret_was, v.turret_palette_offset, v.turret_prev_palette_offset, v.turret_bone_count, v.turret_has_skinning);
            v.turret_barrel_skinned_independently = true;
        } else {
            m.turret_was.clear();
        }
        // The rotors are drawn turned by an angle of their own: here they have the one of TC's engine instead
        if (!rig.rotors.empty() && v.has_skinning) {
            const auto of_mesh = [&](int32_t id) { const auto it = models_.find(id); return it != models_.end() && it->second.skinned && it->second.at.size() == v.bone_count; };
            if (of_mesh(v.main_rotor_mesh_id)) {
                v.main_rotor_palette_offset = v.palette_offset;
                v.main_rotor_prev_palette_offset = v.prev_palette_offset;
                v.main_rotor_bone_count = v.bone_count;
                v.main_rotor_has_skinning = true;
                v.rotor_angle = 0.0f;
            }
            if (of_mesh(v.tail_rotor_mesh_id)) {
                v.tail_rotor_palette_offset = v.palette_offset;
                v.tail_rotor_prev_palette_offset = v.prev_palette_offset;
                v.tail_rotor_bone_count = v.bone_count;
                v.tail_rotor_has_skinning = true;
            }
        }
    }
}

Mat4 VehicleRigs::Carried(size_t vehicle, int16_t joint) const {
    if (vehicle >= of_.size() || !of_[vehicle].known || joint < 0 || static_cast<size_t>(joint) >= of_[vehicle].joints.size()) return Mat4::identity();
    const Mat4& moved = models_.find(of_[vehicle].body)->second.moved;
    return moved.inverse() * of_[vehicle].joints[static_cast<size_t>(joint)] * moved;
}

float VehicleRigs::Steering(size_t vehicle) const { return vehicle < of_.size() ? of_[vehicle].steer : 0.0f; }

} // namespace turncoat::sim

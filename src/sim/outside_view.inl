// Included by war_simulation.cpp. The player seen from outside although they live: a key puts the camera behind their shoulder,
// as in Skyrim, and once nobody has touched anything for a while it goes off and circles them slowly. TC has neither.
// Shots still leave from the eyes and go where those look; the cross is drawn where that line ends, and whoever aims looks through
// the sights as always.

namespace {
constexpr float kOutIdleS = 30.0f;                                    // without a touch until the camera goes off
constexpr float kOutBack = 2.4f, kOutBeside = 0.62f, kOutAbove = 0.3f; // m, over the right shoulder
constexpr float kOutLying = 0.42f;                                    // m above the eyes of somebody who lies there
constexpr float kOutMeets = 15.0f;                                    // m: there the line of fire goes through the middle of the picture
constexpr float kRoundAway = 3.4f, kRoundPitch = -0.17f, kRoundTurn = 0.157f; // m, rad, rad/s: once round in 40 s
constexpr float kOutGap = 0.2f;                                       // m between the camera and what is behind it
constexpr float kOutLeast = 0.8f, kOutAgain = 1.15f;                  // m: with less room behind them nobody is in the picture, and the view
                                                                      // stays in their eyes until there is as much as this again
constexpr float kRoundLeast = 1.3f;                                   // m the circling camera wants; before it has less it turns round
constexpr float kRoundHurry = 7.0f;                                   // m/s at most that it comes closer, whatever gets in between

float out_eased(float x) {
    x = clamp_val(x, 0.0f, 1.0f);
    return x * x * (3.0f - 2.0f * x);
}

Vec3 out_ahead(float yaw, float pitch) { return { std::sin(yaw) * std::cos(pitch), std::sin(pitch), std::cos(yaw) * std::cos(pitch) }; }

// Somebody is at the keys. Being down does not count: that key switches.
bool out_touched(const PlayerInputState& in) {
    return in.touched || in.toggle_outside || in.move_forward != 0.0f || in.move_right != 0.0f || std::fabs(in.mouse_dx) + std::fabs(in.mouse_dy) > 1.5f ||
           in.fire || in.alt_fire || in.sprint || in.jump || in.crouch_key || in.reload || in.interact_e || in.interact_held || in.spot_held ||
           in.toggle_freecam_f || in.heal_q || in.throw_grenade_g || in.melee || in.toggle_veh_cam_c || in.scoreboard_held || in.equip_slot != 0 ||
           in.scroll_slot_delta != 0 || in.toggle_prone_z || in.toggle_ordnance_v || in.toggle_commo_t || in.toggle_laser || in.toggle_flir_n ||
           in.use_gadget_1 || in.use_gadget_2 || in.detonate_c4 || in.tc_call != 0u;
}
} // namespace

// How much of the way from `from` to `to` a camera has room for, 0 to 1. What can be seen past its middle counts as well.
float WarSimulation::Impl::outside_room(const Vec3& from, const Vec3& to) const {
    const Vec3 way = to - from;
    const float len = length(way);
    if (len < 0.02f) return 1.0f;
    const Vec3 dir = way / len, side = normalize(cross({ 0.0f, 1.0f, 0.0f }, dir), { 1.0f, 0.0f, 0.0f }), up = cross(dir, side);
    float free = 1.0f;
    const Vec3 past = to + dir * kOutGap;
    for (const Vec3& off : { Vec3{}, side * 0.24f, side * -0.24f, up * 0.16f, up * -0.16f }) {
        const Vec3 end = past + off;
        float reached = 1.0f;
        if (rules_) {
            ShotHit h;
            if (tc_ray(from, end, h, UINT32_MAX, false)) reached = distance(from, h.pos) / std::max(0.01f, distance(from, end));
        } else {
            Vec3 p{}, n{};
            if (collider_.RaycastSegment(from, end, p, n)) reached = distance(from, p) / std::max(0.01f, distance(from, end));
        }
        if (reached < 1.0f) free = std::min(free, std::max(0.0f, reached * (len + kOutGap) - kOutGap) / len);
    }
    return free;
}

// Where a shot without any spread would end: the place for the cross
float WarSimulation::Impl::outside_aim(const Vec3& eye, const Vec3& dir) const {
    float reach = 200.0f;
    if (rules_) {
        ShotHit h;
        if (tc_ray(eye, eye + dir * reach, h, UINT32_MAX, true)) reach = distance(eye, h.pos);
    } else {
        TacticalBeamRenderState beam;
        ComputeLaserSightBeam(eye, dir, reach, &terrain_, &collider_, gadget_vehicle_scratch_, beam);
        reach = std::min(reach, distance(eye, beam.laser_end));
    }
    for (uint32_t i = 0u; i < army_.active_count; ++i) {
        if (i == me_ || i == outside_own_ || army_.alive[i] == 0u || army_.in_vehicle_cabin[i] != 0u) continue;
        const float tall = army_.prone[i] != 0u ? 0.4f : (army_.crouched[i] != 0u ? 1.15f : 1.8f);
        const Vec3 to = Vec3{ army_.pos_x[i], army_.pos_y[i] + 0.5f * tall, army_.pos_z[i] } - eye;
        const float along = dot(to, dir);
        if (along < 0.4f || along > reach) continue;
        const Vec3 off = to - dir * along;
        if (off.x * off.x + off.z * off.z < 0.35f * 0.35f && std::fabs(off.y) < 0.5f * tall) reach = along;
    }
    return reach;
}

// Comrades between the player and the camera are not drawn, or a crowd would hide everything. Whoever wears the other side's
// uniform stays in the picture.
bool WarSimulation::Impl::outside_hidden(uint32_t who, const Vec3& from) const {
    const uint8_t wears = rules_ && tc_[who].uniform != 0u ? tc_[who].uniform : army_.team[who];
    if (wears != UniformOf(static_cast<uint32_t>(player_.team))) return false;
    const Vec3 way = player_.outside.eye - from;
    const float px = army_.pos_x[who] - from.x, pz = army_.pos_z[who] - from.z, len2 = way.x * way.x + way.z * way.z;
    const float t = len2 > 1e-4f ? clamp_val((px * way.x + pz * way.z) / len2, 0.0f, 0.75f) : 0.0f;
    const float dx = px - way.x * t, dz = pz - way.z * t, near_by = 0.6f - 0.25f * t;
    if (dx * dx + dz * dz > near_by * near_by) return false;
    const float tall = army_.prone[who] != 0u ? 0.5f : (army_.crouched[who] != 0u ? 1.3f : 1.95f), above = from.y + way.y * t - army_.pos_y[who];
    return above > -0.2f && above < tall + 0.2f;
}

void WarSimulation::Impl::update_outside_view(float dt, const PlayerInputState& in) {
    OutsideView& o = player_.outside;
    // The legs go by the ground they cover, as those of the bots do
    const float speed = std::hypot(player_.vel.x, player_.vel.z);
    if (player_.player_alive && speed > 0.05f) {
        const float s = std::sin(player_.yaw), c = std::cos(player_.yaw);
        const uint32_t stance = player_.prone ? 2u : (player_.crouched ? 1u : 0u);
        const SoldierGait g = soldier_gait(stance, speed, (player_.vel.x * s + player_.vel.z * c) / speed, (player_.vel.x * c - player_.vel.z * s) / speed);
        o.steps = std::fmod(o.steps + speed * dt / g.stride, 2000.0f);
    }
    if (in.toggle_outside && outside_allowed_) outside_wanted_ = !outside_wanted_;

    const TcPlayerState& b = player_.tc;
    const bool scene = b.scene_view > 0.0f || (rules_ && tc_of(me_).scene >= 0);
    OutsideEyes e;
    e.can = !has_net_override_ && player_.player_alive && !player_.menu_bg_mode && !player_.free_cam && player_.in_vehicle_idx < 0 &&
            !player_.parachuting && !b.in_the_air && b.watch == TcPlayerState::Watch::None && !scene;
    e.aims = player_.ads_active || player_.ads_blend > 0.4f || player_.tc.goggles > 0.0f;
    e.hurt = player_.since_damaged_timer < 1.0f;
    e.alive = player_.player_alive;
    e.prone = player_.prone;
    // As the camera on foot (player_and_vehicles.cpp)
    const float steepest = rules_ ? 1.5f : 1.42f;
    e.eye_h = std::max(rules_ ? 0.25f : 0.42f, player_.eye_height + player_.landing_dip);
    e.yaw = wrap_angle(player_.yaw + player_.sniper_sway_yaw + player_.recoil_cam_yaw);
    e.pitch = clamp_val(player_.pitch + player_.sniper_sway_pitch + player_.recoil_cam_pitch + player_.hit_punch_pitch, -steepest, steepest);
    e.eye = player_.pos + Vec3{ 0.0f, e.eye_h, 0.0f };
    step_outside_view(dt, in, e);
}

void WarSimulation::Impl::step_outside_view(float dt, const PlayerInputState& in, const OutsideEyes& e) {
    OutsideView& o = player_.outside;
    if (!e.can || !outside_allowed_) {
        const float steps = o.steps;
        o = OutsideView{};
        o.steps = steps;
        o.fresh = !e.alive;
        return;
    }
    o.idle_s = !outside_rests_ || out_touched(in) || e.hurt ? 0.0f : o.idle_s + dt;
    const bool aims = e.aims;
    const float eye_h = e.eye_h, yaw = e.yaw, pitch = e.pitch;
    o.eye = e.eye;
    o.dir = out_ahead(yaw, pitch);
    const auto above_eyes = [&](float round) { return lerp(e.prone ? kOutLying : kOutAbove, e.prone ? 0.2f : -0.22f * eye_h, round); };
    const auto aside = [](float look_yaw) { return Vec3{ std::cos(look_yaw), 0.0f, -std::sin(look_yaw) } * kOutBeside; };
    const auto room_round = [&](float turn, float round = 1.0f) { // m that the circling camera has there, or on its way there
        const float look_yaw = wrap_angle(yaw + turn);
        const Vec3 from = o.eye + Vec3{ 0.0f, above_eyes(round), 0.0f } + aside(look_yaw) * (o.beside01 * (1.0f - round));
        return kRoundAway * outside_room(from, from - out_ahead(look_yaw, lerp(pitch, kRoundPitch, round)) * kRoundAway);
    };

    bool rests = o.idle_s > kOutIdleS && !aims;
    if (rests && !o.resting) { // which way out: straight back, or to where there is room
        o.first_turn = 0.0f;
        for (uint32_t k = 1u; k < 18u && room_round(o.first_turn) < kRoundLeast; ++k) {
            o.first_turn = static_cast<float>((k + 1u) / 2u) * deg_to_rad(20.0f) * ((k & 1u) != 0u ? 1.0f : -1.0f);
        }
        rests = room_round(o.first_turn) >= kRoundLeast;
        if (!rests) o.idle_s -= 5.0f; // in a cupboard; perhaps later
        o.leave01 = o.turn = o.spin = 0.0f;
        o.way = 1.0f;
        o.away = o.least = std::min(kOutBack, room_round(o.first_turn));
        o.least_s = 0.0f;
    }
    if (rests) { // slowly out of the head, then round
        o.leave01 = std::min(1.0f, o.leave01 + dt / 1.8f);
        o.behind01 = std::max(o.behind01, o.leave01);
        if (o.leave01 < 1.0f) {
            o.turn = o.first_turn * out_eased(o.leave01);
        } else { // and back again where something is in the way. It comes closer in time for whatever will be between them
            o.circle01 = std::min(1.0f, o.circle01 + dt / 5.0f);
            const float here = room_round(o.turn);
            float soon = kRoundAway;
            for (uint32_t k = 1u; k <= 6u; ++k) soon = std::min(soon, room_round(o.turn + 0.06f * static_cast<float>(k) * o.way));
            if (o.circle01 < 1.0f) { // still coming down from over the shoulder
                for (uint32_t k = 0u; k <= 3u; ++k) {
                    const float turn = o.turn + 0.08f * static_cast<float>(k) * o.way;
                    for (const float later : { 0.0f, 0.12f, 0.3f, 0.6f }) soon = std::min(soon, std::max(kRoundLeast, room_round(turn, out_eased(std::min(1.0f, o.circle01 + later)))));
                }
            }
            const bool blocked = soon < kRoundLeast, both = blocked && room_round(o.turn - 0.3f * o.way) < kRoundLeast;
            if (blocked && !both) o.way = -o.way;
            o.least_s -= dt;
            if (std::min(here, soon) < o.least || o.least_s <= 0.0f) { // a thin post is seen only for a moment: kept until it has gone by
                o.least = std::min(here, soon);
                o.least_s = 0.4f / kRoundTurn;
            }
            o.away += (std::max(o.least, kRoundLeast) - o.away) * (1.0f - std::exp(-2.0f * dt));
            o.spin += ((both ? 0.0f : o.way * kRoundTurn * out_eased(o.circle01)) - o.spin) * (1.0f - std::exp(-1.6f * dt));
            o.turn = wrap_angle(o.turn + o.spin * dt);
        }
    } else {
        bool out = outside_wanted_ && !aims;
        if (out) {
            const Vec3 over = o.eye + Vec3{ 0.0f, above_eyes(0.0f), 0.0f };
            const float free_right = outside_room(over, over + aside(yaw)), free_left = outside_room(over, over - aside(yaw));
            if (o.left ? free_right > 0.8f : free_right < 0.5f && free_left > free_right + 0.3f) o.left = !o.left; // the other shoulder, along a wall
            const Vec3 from = over + aside(yaw) * (o.left ? -free_left : free_right);
            const Vec3 back = from - o.dir * kOutBack;
            const float room = kOutBack * std::min(outside_room(from, back), outside_room(o.eye, back)); // over a low wall their head counts as well
            o.tight = room < (o.tight ? kOutAgain : kOutLeast);
            out = !o.tight;
        }
        if (o.circle01 > 0.0f || (o.resting && !outside_wanted_)) o.behind01 = out ? 1.0f : 0.0f; // back at once
        if (o.fresh && out) o.behind01 = 1.0f; // whoever comes onto the field is seen from there
        o.circle01 = o.turn = 0.0f;
        o.behind01 = clamp_val(o.behind01 + (out ? dt / 0.24f : -dt / 0.13f), 0.0f, 1.0f);
    }
    o.resting = rests;
    o.fresh = false;
    o.on = o.behind01 > 0.0f;
    if (!o.on) {
        o.room01 = 1.0f;
        o.beside01 = o.left ? -1.0f : 1.0f;
        o.aim_far = 0.0f;
        return;
    }

    const float out = out_eased(o.behind01), round = out_eased(o.circle01);
    const float look_yaw = wrap_angle(yaw + o.turn);
    const Vec3 ahead = out_ahead(look_yaw, lerp(pitch, kRoundPitch, round));
    const float above = above_eyes(round) * out;
    const float settles = 1.0f - std::exp(-5.0f * dt);
    const Vec3 over = o.eye + Vec3{ 0.0f, above * outside_room(o.eye, o.eye + Vec3{ 0.0f, above, 0.0f }), 0.0f };
    const Vec3 to_side = aside(look_yaw) * (out * (1.0f - round));
    o.beside01 = clamp_val(o.beside01 + ((o.left ? -1.0f : 1.0f) - o.beside01) * settles, -outside_room(over, over - to_side), outside_room(over, over + to_side));
    const Vec3 shoulder = over + to_side * o.beside01;
    const Vec3 back = ahead * -(lerp(kOutBack, o.away, round) * out);
    const float hurry = rests ? o.room01 - kRoundHurry * dt / std::max(0.5f, length(back)) : 0.0f;
    o.room01 = std::min(o.room01 + (1.0f - o.room01) * settles, std::max(hurry, outside_room(shoulder, shoulder + back)));
    o.cam = shoulder + back * o.room01;
    if (!rules_ && terrain_.valid()) o.cam.y = std::max(o.cam.y, sample_terrain_exact(terrain_, o.cam.x, o.cam.z) + 0.25f);

    // The nearer something stands, the further the cross is off the middle: it glides there
    const float closer = 1.0f / std::max(0.4f, outside_aim(o.eye, o.dir));
    o.aim_far = o.aim_far <= 0.0f ? closer : o.aim_far + (closer - o.aim_far) * (1.0f - std::exp(-25.0f * dt));
    o.aim = o.eye + o.dir * (1.0f / o.aim_far);
    const Vec3 meets = normalize(o.eye + o.dir * kOutMeets - o.cam, o.dir);
    o.look = normalize(lerp(meets, ahead, round), ahead);
}

// The player has joined a server: their eyes are where the picture `f` has its camera, and everybody else is where it shows them.
void WarSimulation::Impl::outside_view_elsewhere(RenderFrameData& f, const PlayerInputState& in, float dt) {
    if (in.toggle_outside && outside_allowed_) outside_wanted_ = !outside_wanted_;
    const TcOwnHands& h = f.own_hands;
    OutsideEyes e;
    e.alive = h.alive;
    e.can = f.own_soldier >= 0 && h.alive && h.arms && !h.post && h.scene == 0u;
    e.aims = h.aims || h.aim01 > 0.4f;
    e.hurt = f.hud.damage_flash_timer > 0.0f;
    e.prone = h.stance == 2u;
    e.eye = f.camera_pos;
    e.eye_h = std::max(0.25f, f.camera_pos.y - f.hud.pos.y);
    e.yaw = std::atan2(f.camera_fwd.x, f.camera_fwd.z);
    e.pitch = std::asin(clamp_val(f.camera_fwd.y, -1.0f, 1.0f));
    outside_own_ = static_cast<uint32_t>(f.own_soldier);
    if (followed_) tc_change_places();
    step_outside_view(dt, in, e);
    if (followed_) tc_change_places();
    outside_own_ = UINT32_MAX;
    const OutsideView& o = player_.outside;
    if (!o.on) return;
    f.outside = { true, o.circle01, o.eye, o.dir, o.aim };
    const float aspect = f.camera_proj.m[0][0] > 1.0e-4f ? f.camera_proj.m[1][1] / f.camera_proj.m[0][0] : 16.0f / 9.0f;
    f.camera_pos = o.cam;
    f.camera_fwd = o.look;
    f.camera_right = normalize(cross({ 0.0f, 1.0f, 0.0f }, o.look), { 1.0f, 0.0f, 0.0f });
    f.camera_up = cross(o.look, f.camera_right);
    f.camera_fov_deg = lerp(kTcFovDeg, f.camera_fov_deg, h.aim01);
    f.near_plane = 0.1f;
    f.camera_view = Mat4::look_at_lh(o.cam, o.cam + o.look * 10.0f, f.camera_up);
    f.camera_proj = Mat4::perspective_lh(deg_to_rad(f.camera_fov_deg), aspect, f.near_plane, f.far_plane);
    f.camera_view_proj = f.camera_view * f.camera_proj;
}

// Whom the camera out there must not show: comrades right before it, and the player as long as it is still in their head.
void WarSimulation::Impl::tc_leave_out(RenderFrameData& f) const {
    const size_t n = f.soldiers.size();
    std::vector<uint8_t> away(n, 0u);
    size_t left = n;
    for (size_t k = 0u; k < n; ++k) {
        const bool out = f.IsOwnSoldier(k) ? !f.outside.on || distance_sq(f.outside.eye, f.camera_pos) < 0.6f * 0.6f
                       : f.outside.on && (f.soldiers[k].team_and_flags & (1u << 6)) == 0u && f.soldier_ids[k] < army_.capacity && outside_hidden(f.soldier_ids[k], f.camera_pos);
        away[k] = out ? 1u : 0u;
        left -= away[k];
    }
    if (left == n) return;
    const auto thin = [&](auto& list) {
        if (list.size() != n) return;
        size_t to = 0u;
        for (size_t k = 0u; k < n; ++k) if (away[k] == 0u) list[to++] = list[k];
        list.resize(left);
    };
    thin(f.soldier_looks);
    thin(f.soldier_iff_flags);
    thin(f.soldier_variant_indices);
    thin(f.soldier_camo_ids);
    thin(f.soldier_palette_offsets);
    thin(f.soldier_prev_palette_offsets);
    thin(f.soldier_palette_counts);
    thin(f.soldier_weapon_transforms);
    thin(f.soldier_ids);
    thin(f.soldiers);
}

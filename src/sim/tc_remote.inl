// Part of war_simulation.cpp: what the player steers from afar on TC maps (the MAV, the EOD bot, the camera of the SOFLAM)
// and the mortar, which is aimed on the map.

namespace {

// Cameras, reach and shells are those of TC's mav, eodbot, soflam_projectile and m224_deployed. How fast the first two get
// it does not say: it only knows forces.
constexpr float kMavSpeed = 13.0f, kMavClimb = 7.0f, kMavPush = 15.0f, kMavLift = 20.0f, kMavSize = 0.34f, kMavTop = 170.0f;
constexpr float kMavCrash = 10.0f, kMavCrashHarm = 5.0f, kMavKills = 10.0f; // m/s, health per m/s beyond that, m/s
constexpr float kBotSpeed = 3.4f, kBotTurn = 1.7f, kBotSize = 0.30f, kBotTorch = 8.0f;
constexpr float kBotStep = 0.30f;       // m, the highest step it climbs
constexpr float kBotHands = 0.59f;      // m ahead of its middle: the tip of its torch, from there it reaches a station
constexpr float kTap = 0.25f;           // s, [E] pressed no longer than this at a station leaves the robot
constexpr float kMortarFar = 400.0f, kMortarNear = 18.0f, kMortarLoad = 4.0f, kMortarChange = 1.9f;
constexpr float kShellSeen = 1.1f;                                          // s before it strikes it becomes a projectile
constexpr float kMendAfter = 5.0f, kMendPerSec = 20.0f;                     // MAV and robot repair themselves

struct RemoteEye {
    Vec3 at;             // right, up and ahead of the origin of its model
    float fov, fov_near; // degrees, without and with the right mouse button
    float low, high;     // degrees
    float aside;         // degrees to each side of straight ahead, 0 = all around
    float spots;         // degrees: how wide [Q] looks
};

RemoteEye remote_eye(KitGadgetId id) {
    switch (id) {
    case KitGadgetId::Mav: return { { -0.083f, -0.044f, 0.102f }, 55.0f, 30.0f, -80.0f, 40.0f, 0.0f, 10.0f };
    case KitGadgetId::EodBot: return { { 0.0f, 0.75f, -0.10f }, 65.0f, 65.0f, -30.0f, 30.0f, 135.0f, 5.0f };
    case KitGadgetId::Mortar: return { { -0.20f, 0.95f, -0.62f }, 55.0f, 45.0f, 6.0f, 6.0f, 45.0f, 4.0f };
    default: return { { 0.105f, 0.603f, 0.125f }, 50.0f, 20.0f, -30.0f, 30.0f, 0.0f, 4.0f }; // SOFLAM
    }
}

constexpr const char* kTakeControl = "TAKE CONTROL";
bool is_steered(KitGadgetId id) { return id == KitGadgetId::Mav || id == KitGadgetId::EodBot || id == KitGadgetId::Soflam; }

Vec3 looking(float yaw, float pitch) { return { std::sin(yaw) * std::cos(pitch), std::sin(pitch), std::cos(yaw) * std::cos(pitch) }; }

// How long a mortar shell falls from this high: its engine pushes it until it is at its top speed.
float seconds_to_fall(const TcGadgetSpec& g, float height) {
    const float v = std::max(1.0f, g.engine[0].leaves_mps), top = std::max(v, g.speed_mps), a = g.engine[0].push_mps2;
    if (a <= 0.0f || top <= v) return height / v;
    const float s = (top - v) / a, way = 0.5f * (v + top) * s;
    return way < height ? s + (height - way) / top : (std::sqrt(v * v + 2.0f * a * height) - v) / a;
}

} // namespace

TcThing* WarSimulation::Impl::tc_thing(uint32_t id) {
    for (TcThing& t : tc_things_) if (t.id == id && t.health > 0.0f) return &t;
    return nullptr;
}

// No mortar where the enemy cannot get to, the own base for example (TC's hint MP77)
bool WarSimulation::Impl::tc_enemy_may_come(uint8_t team, const Vec3& at) const {
    const TcArea* const theirs = tc_ground(static_cast<uint8_t>(NextSide(team, sides())));
    return !theirs || theirs->Empty() || theirs->Contains(at);
}

// Nothing overhead: a mortar shell gets out.
bool WarSimulation::Impl::tc_open_sky(const Vec3& at) const {
    ShotHit h;
    return !tc_ray(at + Vec3{ 0.0f, 0.4f, 0.0f }, at + Vec3{ 0.0f, 250.0f, 0.0f }, h, UINT32_MAX, true);
}

void WarSimulation::Impl::tc_remote_eye(const TcThing& t) {
    remote_.at = t.pos;
    const Mat4 stands = StandingOn(t.pos, t.normal, remote_.kind == KitGadgetId::Mortar ? t.yaw : remote_.yaw, t.kind);
    remote_.eye = stands.transform_point(remote_eye(remote_.kind).at);
}

void WarSimulation::Impl::tc_take_over(uint32_t thing) {
    const TcThing* t = tc_thing(thing);
    if (!t) return;
    if (std::string_view(tooltip_.text[0]) == kTakeControl) tooltip_.life_sec = std::min(tooltip_.life_sec, tooltip_.age_sec); // that has been understood
    remote_ = TcRemote{};
    remote_.kind = t->kind;
    remote_.thing = thing;
    remote_.yaw = t->yaw;
    if (t->kind == KitGadgetId::Soflam) {
        remote_.yaw = t->look_yaw;
        remote_.pitch = t->look_pitch;
        lock_ = TcLock{ t->looks_on, 0u, t->looks_s };
    }
    if (t->kind == KitGadgetId::Mortar) {
        remote_.pitch = deg_to_rad(remote_eye(t->kind).low);
        remote_.load = 1.0f;
        remote_.range = mortar_range_;
        remote_.smoke = mortar_smoke_;
    }
    tc_remote_eye(*t);
}

void WarSimulation::Impl::tc_let_go() {
    if (TcThing* t = tc_thing(remote_.thing)) {
        if (remote_.kind == KitGadgetId::EodBot && remote_.fall > 0.0f) t->resting = false;
        if (remote_.kind == KitGadgetId::Soflam) { // it stays the way it is left, and on what it is on
            t->look_yaw = remote_.yaw;
            t->look_pitch = remote_.pitch;
            t->looks_on = lock_.thing;
            t->looks_s = lock_.on_it;
        }
        if (remote_.kind == KitGadgetId::Mav) { // nobody keeps it in the air any more (DICE's patch of September 2012)
            t->resting = false;
            t->still = 0.0f;
            t->vel = remote_.vel;
        }
    }
    remote_ = TcRemote{};
    player_.tc.busy = std::max(player_.tc.busy, 0.25f);
}

// The camera the player looks through: their own eyes or those of the thing they steer.
float WarSimulation::Impl::tc_looks_from(Vec3& eye, Vec3& dir) const {
    if (remote_.kind != KitGadgetId::None) {
        eye = remote_.eye;
        dir = looking(remote_.yaw, remote_.pitch);
        return remote_eye(remote_.kind).spots;
    }
    eye = player_.pos + Vec3{ 0.0f, player_.eye_height, 0.0f };
    dir = looking(player_.yaw + player_.recoil_cam_yaw, player_.pitch + player_.recoil_cam_pitch);
    return rules_->soldier.spot_fov_deg;
}

// Where somebody can work at something: with their own hands, or the player with those of the robot.
Vec3 WarSimulation::Impl::tc_hands_of(uint32_t who, float& yaw) const {
    if (who == me_ && remote_.kind == KitGadgetId::EodBot) {
        yaw = remote_.yaw;
        return remote_.at + looking(yaw, 0.0f) * kBotHands;
    }
    yaw = who == me_ ? player_.yaw : army_.yaw[who];
    return tc_feet_of(who);
}

// Before the player moves: the thing gets the keys and the mouse, the soldier stands there with the tablet.
void WarSimulation::Impl::tc_steer(float dt, PlayerInputState& in) {
    TcRemote& r = remote_;
    r.working = false;
    player_.tc.steers = KitGadgetId::None;
    for (const TcThing& t : tc_things_) if (t.owner == me_ && is_steered(t.kind) && t.health > 0.0f) player_.tc.steers = t.kind;
    if (r.kind == KitGadgetId::None) return;
    TcThing* t = tc_thing(r.thing);
    if (!t || !tc_is_up(me_) || player_.in_vehicle_idx >= 0 || player_.tc.in_the_air) return tc_let_go();
    const bool mortar = r.kind == KitGadgetId::Mortar;
    // The robot at a station: [E] held works there, a short press leaves
    const bool at_crate = r.kind == KitGadgetId::EodBot && tc_crate_for(me_) >= 0;
    const bool tapped = at_crate && !in.interact_held && r.keyed > 0.0f && r.keyed <= kTap;
    r.keyed = in.interact_held && (at_crate || r.keyed > 0.0f) ? r.keyed + dt : 0.0f;
    // Taking something else in hand ends it; at the mortar the first two keys choose the shell
    if (tapped || (in.interact_e && !at_crate && r.since > 0.2f) || in.throw_grenade_g || (in.equip_slot != 0 && (!mortar || in.equip_slot > 2))) {
        in.interact_e = in.interact_held = false;
        return tc_let_go();
    }
    const PlayerInputState ask = in;
    in.move_forward = in.move_right = in.mouse_dx = in.mouse_dy = 0.0f;
    in.jump = in.sprint = in.fire = in.alt_fire = in.reload = in.toggle_prone_z = in.toggle_ordnance_v = false;
    in.toggle_freecam_f = in.interact_e = in.interact_held = in.use_gadget_1 = in.use_gadget_2 = false;
    in.toggle_commo_t = in.toggle_laser = in.detonate_c4 = false;
    in.equip_slot = in.weapon_slot = 0;
    in.scroll_slot_delta = 0;
    in.crouch = mortar || player_.tc.stance == 1u;
    r.since += dt;

    const RemoteEye e = remote_eye(r.kind);
    r.zoom = clamp_val(r.zoom + (ask.alt_fire && e.fov_near < e.fov ? dt : -dt) / 0.12f, 0.0f, 1.0f);
    const float sens = ask.mouse_sens > 1e-5f && ask.mouse_sens < 0.05f ? ask.mouse_sens : 0.0022f;
    const float turn = sens * lerp(1.0f, 0.75f * e.fov_near / e.fov, r.zoom);
    r.yaw = wrap_angle(r.yaw + ask.mouse_dx * turn);
    if (!mortar) r.pitch = clamp_val(r.pitch - ask.mouse_dy * turn, deg_to_rad(e.low), deg_to_rad(e.high));

    if (r.kind == KitGadgetId::Mav) tc_fly_mav(*t, dt, ask);
    else if (r.kind == KitGadgetId::EodBot) tc_drive_robot(*t, dt, ask);
    if (mortar) r.yaw = wrap_angle(r.yaw + ask.move_right * 0.5f * dt);
    if (e.aside > 0.0f) r.yaw = wrap_angle(t->yaw + clamp_val(wrap_angle(r.yaw - t->yaw), -deg_to_rad(e.aside), deg_to_rad(e.aside)));
    if (mortar) tc_work_mortar(*t, dt, ask, sens);
    if (mortar) { // it stays the way it is left
        TcLooks& l = tc_of(me_).looks;
        l.post = t->id;
        l.post_yaw = r.yaw;
    }
    tc_remote_eye(*t);
}

// A small helicopter that keeps itself level: it goes where the keys say and stays where it is without them.
void WarSimulation::Impl::tc_fly_mav(TcThing& t, float dt, const PlayerInputState& in) {
    TcRemote& r = remote_;
    const Vec3 fwd{ std::sin(r.yaw), 0.0f, std::cos(r.yaw) }, right{ fwd.z, 0.0f, -fwd.x };
    Vec3 want = fwd * in.move_forward + right * in.move_right;
    if (length_sq(want) > 1.0f) want = normalize(want);
    want = want * kMavSpeed;
    want.y = ((in.jump ? 1.0f : 0.0f) - (in.crouch ? 1.0f : 0.0f)) * kMavClimb;
    // It does not leave the level
    if (t.pos.y > kMavTop) want.y = std::min(want.y, 0.0f);
    if (std::fabs(t.pos.x) > 215.0f && t.pos.x * want.x > 0.0f) want.x = 0.0f;
    if ((t.pos.z > 480.0f && want.z > 0.0f) || (t.pos.z < -465.0f && want.z < 0.0f)) want.z = 0.0f;
    const auto towards = [&](float v, float goal, float push) { return v + clamp_val(goal - v, -push * dt, push * dt); };
    r.vel = { towards(r.vel.x, want.x, kMavPush), towards(r.vel.y, want.y, kMavLift), towards(r.vel.z, want.z, kMavPush) };

    // It flies until something is in the way and slides on along that. Measured from the middle of the machine
    const Vec3 middle{ 0.0f, LiftOf(KitGadgetId::Mav), 0.0f };
    t.pos += middle;
    const Vec3 was = t.pos;
    float left = 1.0f;
    for (int k = 0; k < 3 && left > 1e-3f; ++k) {
        const Vec3 move = r.vel * (dt * left);
        const float len = length(move);
        if (len < 1e-5f) break;
        const Vec3 dir = move / len;
        ShotHit h;
        if (!tc_ray(t.pos, t.pos + dir * (len + kMavSize), h, UINT32_MAX, false)) {
            t.pos += move;
            break;
        }
        const float go = clamp_val(distance(t.pos, h.pos) - kMavSize, 0.0f, len);
        t.pos += dir * go;
        left *= (1.0f - go / len) * 0.8f;
        const float into = std::max(0.0f, -dot(r.vel, h.normal));
        if (into > kMavCrash) tc_hurt_thing(t, (into - kMavCrash) * kMavCrashHarm, kTcNobody);
        r.vel += h.normal * (into * 1.15f);
    }
    for (const Vec3& d : { Vec3{ 1, 0, 0 }, Vec3{ -1, 0, 0 }, Vec3{ 0, 0, 1 }, Vec3{ 0, 0, -1 }, Vec3{ 0, 1, 0 }, Vec3{ 0, -1, 0 } }) {
        ShotHit h;
        const float room = d.y < 0.0f ? middle.y : kMavSize;
        if (tc_ray(t.pos, t.pos + d * room, h, UINT32_MAX, false)) t.pos += d * (distance(t.pos, h.pos) - room);
    }
    const Vec3 is = t.pos;
    t.pos = is - middle;
    t.normal = { 0.0f, 1.0f, 0.0f };
    t.yaw = r.yaw;
    t.placement = UINT32_MAX; // it stands on nothing any more
    t.resting = true;

    // Whoever is hit by it at full speed is dead
    const float speed = length(r.vel);
    if (speed < kMavKills) return;
    const Vec3 to = is + r.vel * (0.35f / speed);
    const uint8_t team = tc_team_of(me_);
    for (uint32_t i = 0u; i < army_.active_count; ++i) {
        if (i == me_ || !tc_may_hurt(me_, team, i) || !tc_is_up(i) || distance_sq(tc_feet_of(i) + Vec3{ 0.0f, 1.0f, 0.0f }, is) > 4.0f) continue;
        float at = 1.0f;
        TcBodyZone zone = TcBodyZone::Body;
        if (!tc_ray_body(i, was, to, workers_[0].tc_pose, at, zone)) continue;
        TcHarm h;
        h.target = i;
        h.by = me_;
        h.by_team = team;
        h.damage = 100.0f;
        h.arm = { TcArmKind::Gadget, static_cast<uint8_t>(KitGadgetId::Mav) };
        h.from = was;
        h.push = r.vel * 0.3f;
        h.distance = distance(t.pos, player_.pos);
        tc_hurt(h);
        r.vel = r.vel * 0.4f;
        if (TcThing* const mav = tc_thing(r.thing)) tc_hurt_thing(*mav, 2.0f * mav->health, kTcNobody); // nor does it survive that
        break;
    }
}

// On tracks: it climbs stairs and kerbs, and falls off edges.
void WarSimulation::Impl::tc_drive_robot(TcThing& t, float dt, const PlayerInputState& in) {
    TcRemote& r = remote_;
    const float yaw_step = clamp_val(in.move_right, -1.0f, 1.0f) * kBotTurn * dt;
    t.yaw = wrap_angle(t.yaw + yaw_step);
    r.yaw = wrap_angle(r.yaw + yaw_step);
    const Vec3 fwd{ std::sin(t.yaw), 0.0f, std::cos(t.yaw) };
    const float goal = in.move_forward > 0.1f ? kBotSpeed : (in.move_forward < -0.1f ? -0.6f * kBotSpeed : 0.0f);
    r.speed += clamp_val(goal - r.speed, -9.0f * dt, 9.0f * dt);
    t.placement = UINT32_MAX;
    t.resting = true;
    const auto floor_at = [&](const Vec3& p) { return collider_.SampleSupportHeight(terrain_, p.x, p.z, t.pos.y, 0.42f); };
    if (std::fabs(r.speed) > 0.01f) {
        const float way = r.speed > 0.0f ? 1.0f : -1.0f;
        const Vec3 nose = t.pos + Vec3{ 0.0f, 0.34f, 0.0f };
        ShotHit wall;
        // On stairs and escalators the nose meets a step while the floor soldiers walk on leads up there
        const auto climbs = [&](const Vec3& at) {
            const Vec3 p = at + fwd * (way * 0.05f);
            const float y = floor_at(p);
            return y - t.pos.y < kBotStep && at.y < y + 0.12f;
        };
        if (tc_ray(nose, nose + fwd * (way * (0.42f + std::fabs(r.speed) * dt)), wall, UINT32_MAX, false) && wall.normal.y < 0.6f && !climbs(wall.pos)) {
            r.speed = 0.0f;
        } else {
            Vec3 to = t.pos + fwd * (r.speed * dt);
            collider_.ResolveCircleXZ(to, kBotSize, 0.75f);
            t.pos.x = to.x;
            t.pos.z = to.z;
        }
    }
    // The floor under both ends of the tracks and in between
    const float front = floor_at(t.pos + fwd * 0.26f), rear = floor_at(t.pos - fwd * 0.26f), mid = floor_at(t.pos);
    const auto near_it = [&](float y) { return y > t.pos.y - 0.60f; };
    const bool a = near_it(front), b = near_it(rear), c = near_it(mid);
    if (a || b || c) {
        const float y = a && b ? std::max(0.5f * (front + rear), c ? mid - 0.05f : -1e9f) : (c ? mid : (a ? front : rear));
        if (y < t.pos.y - 0.02f || r.fall > 0.0f) {
            r.fall += 9.81f * dt;
            t.pos.y -= r.fall * dt;
        }
        if (t.pos.y <= y) {
            t.pos.y = t.pos.y < y - 0.02f ? std::min(y, t.pos.y + 1.6f * dt + (y - t.pos.y) * std::min(1.0f, 12.0f * dt)) : y;
            r.fall = 0.0f;
        }
        const Vec3 slope = normalize(fwd * 0.52f + Vec3{ 0.0f, a && b ? clamp_val(front - rear, -0.35f, 0.35f) : 0.0f, 0.0f });
        const Vec3 side = normalize(cross(Vec3{ 0.0f, 1.0f, 0.0f }, slope), { 1.0f, 0.0f, 0.0f });
        t.normal = normalize(lerp(t.normal, cross(slope, side), std::min(1.0f, 9.0f * dt)));
    } else {
        r.fall += 9.81f * dt;
        t.pos.y -= r.fall * dt;
        if (r.fall > 25.0f) t.health = 0.0f;
    }

    // Its arm: a cutting torch, and it can work at an M-COM station
    const TcGadgetSpec& torch = GetTcGadgetSpec(KitGadgetId::RepairTorch);
    r.heat = std::max(0.0f, r.heat - torch.cool_per_s * dt);
    if (r.heat <= std::max(0.01f, torch.cool_enough)) r.hot = false;
    const bool at_crate = tc_crate_for(me_) >= 0;
    r.working = in.fire || (at_crate && r.keyed > kTap);
    if (!in.fire || at_crate || r.hot) return;
    r.heat += torch.heat_per_hit * torch.per_second * dt;
    if (r.heat >= 1.0f) r.hot = true;
    const Vec3 dir = looking(r.yaw, r.pitch);
    tc_player_torch(dt, r.eye - Vec3{ 0.0f, 0.12f, 0.0f } + dir * 0.35f, dir, KitGadgetId::EodBot, kBotTorch);
}

// Aimed on the map: the mouse turns the tube and moves the point where the shell comes down.
void WarSimulation::Impl::tc_work_mortar(TcThing& t, float dt, const PlayerInputState& in, float sens) {
    TcRemote& r = remote_;
    r.load = std::max(0.0f, r.load - dt);
    r.range = clamp_val(r.range * std::exp(clamp_val(-in.mouse_dy * sens * 1.4f, -0.5f, 0.5f)) + in.move_forward * 45.0f * dt, kMortarNear, kMortarFar);
    const bool change = in.toggle_ordnance_v || in.scroll_slot_delta != 0;
    if (change || (in.equip_slot != 0 && r.smoke != (in.equip_slot == 2))) {
        r.smoke = !r.smoke;
        r.load = std::max(r.load, kMortarChange);
        tc_gadget_sound("attach_light_toggle", t.pos, KitGadgetId::Mortar, 0.6f);
    }
    mortar_range_ = r.range;
    mortar_smoke_ = r.smoke;
    if (!in.fire || r.load > 0.0f) return;
    tc_fire_mortar(me_, t.pos, t.pos + Vec3{ std::sin(r.yaw), 0.0f, std::cos(r.yaw) } * r.range, r.smoke);
    r.load = kMortarLoad;
    t.spotted = std::max(t.spotted, GetTcGadgetSpec(KitGadgetId::Mortar).spotted_s);
}

// One shell into a mortar at `from`: it slides down the tube, is fired and falls out of the sky, half a metre off at most.
void WarSimulation::Impl::tc_fire_mortar(uint32_t who, const Vec3& from, const Vec3& at, bool smoke) {
    const float turn = next_f01(main_rng_) * kTwoPi, off = 0.5f * std::sqrt(next_f01(main_rng_));
    const TcGadgetSpec& g = GetTcGadgetSpec(KitGadgetId::Mortar);
    TcFallingShell s;
    s.at = at + Vec3{ std::cos(turn) * off, 0.0f, std::sin(turn) * off };
    s.from = from;
    s.tube_s = g.slides_s;
    s.in_s = g.slides_s + seconds_to_fall(g, g.sky_m + g.sky_per_m * flat_distance(from, at));
    s.by = who;
    s.team = tc_team_of(who);
    s.smoke = smoke;
    tc_shells_.push_back(s);
    AudioEvent ev;
    ev.type = SoundEventType::CustomSound;
    ev.sound_name = "mortar_fire";
    ev.pos = from + Vec3{ 0.0f, 0.8f, 0.0f };
    ev.volume = 1.0f;
    tc_made_by(ev, who);
    ev.team = s.team;
    ev.max_dist = 400.0f;
    ev.gadget_id = static_cast<uint16_t>(KitGadgetId::Mortar);
    frame_audio_.push_back(std::move(ev));
}

void WarSimulation::Impl::tc_drop_shells(float dt) {
    const float fast = std::max(50.0f, GetTcGadgetSpec(KitGadgetId::Mortar).speed_mps);
    for (TcFallingShell& s : tc_shells_) {
        s.in_s -= dt;
        if (s.tube_s > 0.0f && (s.tube_s -= dt) <= 0.0f) {
            // Where the tube of TC's m224_deployed ends and where it points
            const Vec3 ahead = normalize(Vec3{ s.at.x - s.from.x, 0.0f, s.at.z - s.from.z }, { 0.0f, 0.0f, 1.0f });
            frame_fx_.push_back({ TcName("fx/weapons/muzzleflashes/generic/fx_muzz_generic_mortar"), s.from + ahead * 0.45f + Vec3{ 0.0f, 1.01f, 0.0f },
                                  normalize(ahead * 0.45f + Vec3{ 0.0f, 0.89f, 0.0f }), 1.0f });
        }
        if (s.in_s > kShellSeen) continue;
        ProjectileSpawnReq pr;
        pr.origin = s.at + Vec3{ 0.0f, fast * kShellSeen, 0.0f };
        pr.vel = { 0.0f, -fast, 0.0f };
        pr.color = { 1.0f, 0.7f, 0.3f, 1.0f };
        pr.thickness = 0.06f;
        pr.intensity = 0.6f;
        pr.team = s.team;
        pr.weapon_type = 2u;
        pr.owner_is_player = s.by == me_;
        pr.owner_soldier_id = s.by == me_ ? UINT32_MAX : s.by;
        pr.arm = { TcArmKind::Gadget, static_cast<uint8_t>(s.smoke ? KitGadgetId::M320Smoke : KitGadgetId::Mortar) };
        append_projectile(pr);
    }
    std::erase_if(tc_shells_, [](const TcFallingShell& s) { return s.in_s <= kShellSeen; });
}

// The nearest one of the other side whom the team has spotted out in the open, where a mortar at `from` can hit them.
bool WarSimulation::Impl::tc_mortar_target(uint8_t team, const Vec3& from, float yaw, float aside, Vec3& at) const {
    const std::vector<float>& spotted = army_.spotted_by(team);
    float best = 0.75f * kMortarFar;
    bool any = false;
    const auto look_at = [&](uint32_t o) {
        const Vec3 p = tc_feet_of(o);
        const float d = flat_distance(p, from);
        if (d < 28.0f || d >= best || std::fabs(wrap_angle(std::atan2(p.x - from.x, p.z - from.z) - yaw)) > aside || !tc_open_sky(p)) return;
        best = d;
        at = p;
        any = true;
    };
    for (uint32_t o = 0u; o < army_.active_count; ++o) if (army_.team[o] != team && spotted[o] > 0.0f && tc_is_up(o)) look_at(o);
    if (tc_team_of(me_) != team && player_shown_to(team) > 0.0f && tc_is_up(me_)) look_at(me_);
    return any;
}

// Support bots set theirs up where they stand guard under the open sky and shell whomever their side has spotted.
void WarSimulation::Impl::tc_bot_mortar(uint32_t i, bool calm, float step) {
    TcSoldier& s = tc_[i];
    const uint8_t team = army_.team[i];
    const Vec3 feet = tc_feet_of(i);
    Vec3 at{};
    for (TcThing& t : tc_things_) {
        if (t.owner != i || t.kind != KitGadgetId::Mortar || t.health <= 0.0f || !t.resting) continue;
        t.due = std::max(0.0f, t.due - step);
        const float away = flat_distance(t.pos, feet);
        if (away > 14.0f || t.still > 90.0f) { // packed up again
            t.health = 0.0f;
            s.gadget_left[1] = 1u;
            s.gadget_wait = 20.0f;
        } else if (calm && away < 2.4f && t.due <= 0.0f) {
            t.due = 1.0f;
            if (!tc_mortar_target(team, t.pos, t.yaw, deg_to_rad(remote_eye(KitGadgetId::Mortar).aside), at)) return;
            const float turn = next_f01(main_rng_) * kTwoPi, off = 3.5f * std::sqrt(next_f01(main_rng_));
            tc_fire_mortar(i, t.pos, at + Vec3{ std::cos(turn) * off, 0.0f, std::sin(turn) * off }, false);
            t.due = kMortarLoad + 2.0f * next_f01(main_rng_) + (next_f01(main_rng_) < 0.2f ? 12.0f : 0.0f);
            if (s.looks.post != t.id) s.looks.post_yaw = t.yaw;
            s.looks.post = t.id;
            s.looks.post_at = t.pos;
            s.looks.post_aim = std::atan2(at.x - t.pos.x, at.z - t.pos.z);
            s.looks.post_work = 0.0f;
            t.spotted = std::max(t.spotted, GetTcGadgetSpec(KitGadgetId::Mortar).spotted_s);
            army_.crouched[i] = 1u;
            army_.stance_hold_timer[i] = std::max(army_.stance_hold_timer[i], 4.5f);
            army_.fire_cooldown[i] = std::max(army_.fire_cooldown[i], 0.8f);
        }
        return;
    }
    const float speed2 = army_.vel_x[i] * army_.vel_x[i] + army_.vel_z[i] * army_.vel_z[i];
    if (!calm || s.gadget_wait > 0.0f || s.gadget_left[1] == 0u || s.post < 0 || s.errand != UINT32_MAX || speed2 > 0.36f || match_.time_s < 10.0f) return;
    s.gadget_wait = 2.0f;
    if (!tc_open_sky(feet) || !tc_enemy_may_come(team, feet) || !tc_mortar_target(team, feet, 0.0f, kPi, at)) return;
    const float yaw = std::atan2(at.x - feet.x, at.z - feet.z);
    ShotHit ground;
    if (!tc_ground_ahead(feet, 1.5f, yaw, 0.9f, ground)) return;
    if (!tc_begin_task(i, KitGadgetId::Mortar, 1u, ground.pos, yaw)) return;
    army_.look_yaw[i] = yaw;
    army_.stance_hold_timer[i] = std::max(army_.stance_hold_timer[i], 5.0f);
    s.gadget_wait = 6.0f;
}

// A soldier who fires a mortar kneels at it and turns with it, as TC has them there. They are only seen that way: bots stand where
// they stood before, and that is where other bots shoot at them.
void WarSimulation::Impl::tc_look_at_post(uint32_t who, float dt) {
    constexpr float kInto = 0.35f, kTurn = 1.0f, kStays = 19.0f; // s; rad/s; the longest they wait between two shells
    const TcSoldier& s = tc_[who];
    TcLooks& l = tc_[who].looks;
    l.post_work += dt;
    l.post_yaw = wrap_angle(l.post_yaw + clamp_val(wrap_angle(l.post_aim - l.post_yaw), -kTurn * dt, kTurn * dt));
    const float vx = army_.vel_x[who], vz = army_.vel_z[who];
    const bool there = l.post_work < kStays && army_.crouched[who] != 0u && vx * vx + vz * vz < 0.35f * 0.35f && l.shot < 0.0f && l.reload < 0.0f &&
                       s.task.t < 0.0f && s.scene < 0 && s.helped == 0u && s.at_patient <= 0.0f && army_.swimming[who] == 0u;
    l.at_post = saturate(l.at_post + (there ? dt : -dt) / kInto);
}

void WarSimulation::Impl::tc_pose_at_post(uint32_t who, assets::SoldierAntState& st) const {
    const TcLooks& l = tc_of(who).looks;
    const assets::AntClip* k = shared_ant_->bank.get_clip(assets::TcSoldierAnimClipId::MortarFire);
    if (l.at_post <= 0.0f || !k || st.scene) return;
    const float yaw = army_.yaw[who];
    const Vec3 to = l.post_at - tc_feet_of(who), fwd{ std::sin(yaw), 0.0f, std::cos(yaw) };
    st.scene = k;
    st.scene_time = l.post_work < assets::ClipSeconds(*k) ? l.post_work : 0.0f;
    st.scene_weight = smooth(l.at_post);
    st.scene_at = { fwd.x * to.z - fwd.z * to.x, to.y, dot(fwd, to) };
    st.scene_turn = wrap_angle(l.post_yaw - yaw);
}

// Which way something looks. A mortar turns with whoever is at it
float WarSimulation::Impl::tc_turned_to(const TcThing& t) const {
    if (t.kind != KitGadgetId::Mortar || (t.owner != me_ && t.owner >= army_.active_count)) return t.yaw;
    const TcLooks& l = tc_of(t.owner).looks;
    return l.post == t.id ? l.post_yaw : t.yaw;
}

// After the player has moved: what they look at.
void WarSimulation::Impl::tc_show_remote() {
    if (remote_.kind == KitGadgetId::None || !tc_is_up(me_) || player_.menu_bg_mode || player_.free_cam) return;
    const RemoteEye e = remote_eye(remote_.kind);
    TcPlayerState& b = player_.tc;
    b.watch = TcPlayerState::Watch::Remote;
    b.watch_self = remote_.kind != KitGadgetId::Mortar; // whoever kneels at the mortar does not see themself
    b.watch_at = remote_.eye;
    b.watch_dir = looking(remote_.yaw, remote_.pitch);
    if (const TcThing* t = remote_.kind == KitGadgetId::Mortar ? tc_thing(remote_.thing) : nullptr) {
        // The eyes are beside the tube, where the clip "Mounted_Mortar_IdlePose" has them, and turn around it with the whole mortar.
        // The steeper the tube, the further the camera looks down (MovingBody of the m224_deployed's camera and weapon)
        b.watch_at = StandingOn(t->pos, t->normal, remote_.yaw, t->kind).transform_point({ -0.19f, 0.92f, 0.0f });
        const float steep = 90.0f - 0.5f * rad_to_deg(std::asin(clamp_val(remote_.range / kMortarFar, 0.0f, 1.0f)));
        b.watch_dir = looking(remote_.yaw, deg_to_rad(-2.6f + clamp_val(63.4f - steep, -9.0f, 14.5f)));
    }
    b.watch_fov = lerp(e.fov, e.fov_near, remote_.zoom);
}

void WarSimulation::Impl::tc_fill_remote(TcMatchHud& m) const {
    const TcRemote& r = remote_;
    m.lock01 = player_.tc.lock01;
    if (r.kind == KitGadgetId::None) {
        // Through the sight of a launcher that locks on
        if (!tc_is_up(me_) || player_.ads_blend < 0.6f || !GetTcGadgetSpec(player_.tc.in_hand).only_locked) return;
        m.remote = TcRemoteView::Launcher;
        for (const TcThing& t : tc_things_) if (t.id == lock_.thing) m.remote_range_m = distance(t.pos, player_.pos);
        if (IsWheelNo(lock_.thing)) m.remote_range_m = distance(player_.tc.lock_at, player_.pos);
        m.lock_at = player_.tc.lock_at;
        m.lock_by_laser = player_.tc.lock_by_laser;
        return;
    }
    const bool mortar = r.kind == KitGadgetId::Mortar;
    TcRemoteState& o = m.remote_state;
    m.remote = mortar ? TcRemoteView::Mortar : (r.kind == KitGadgetId::Mav ? TcRemoteView::Mav : (r.kind == KitGadgetId::EodBot ? TcRemoteView::EodBot : TcRemoteView::Soflam));
    m.remote_range_m = mortar ? r.range : distance(r.at, player_.pos);
    m.remote_limit_m = mortar ? kMortarFar : 0.0f;
    o.age = r.since;
    o.near01 = r.zoom;
    o.smoke = r.smoke;
    o.load01 = mortar ? saturate(1.0f - r.load / kMortarLoad) : 1.0f;
    o.heat01 = r.hot ? 1.0f : saturate(r.heat);
    o.yaw = r.yaw;
    for (const TcThing& t : tc_things_) {
        if (t.id != r.thing) continue;
        o.health01 = saturate(t.health / std::max(1.0f, GetTcGadgetSpec(t.kind).health));
        o.at = t.pos;
        o.stands_yaw = t.yaw;
    }
    if (mortar) {
        o.strikes.clear();
        for (const auto& [at, when] : strikes_) {
            const float age = static_cast<float>(time_sec_ - when);
            if (age >= 0.0f && age < kStrikeShows) o.strikes.push_back({ at, age });
        }
        o.aim = r.at + Vec3{ std::sin(r.yaw), 0.0f, std::cos(r.yaw) } * r.range;
        o.radius_m = r.smoke ? GetTcGadgetSpec(KitGadgetId::M320Smoke).blast_radius_m : GetTcGadgetSpec(KitGadgetId::Mortar).blast_radius_m;
        o.aside_deg = remote_eye(r.kind).aside;
    }
}

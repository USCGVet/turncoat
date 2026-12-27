// How soldiers go down when no explosion throws them. TC has some fifty animations for that, each made for a certain hit: one
// of them plays until the body gives way, then physics takes over (ragdoll.h). On stairs and escalators the body goes on down
// to the next floor, where a medic can also get at it. Part of war_simulation.cpp.

namespace {

constexpr float kFallBlend = 0.14f;     // s from what they were doing into TC's animation
constexpr float kFallSettles = 0.35f;   // s until the place of the body is where its hips are

} // namespace

// Where the animation has the hips, seen from where the soldier stood when it began (x to the right, z ahead), without the
// part of it that the pose still shows (`shown`).
Vec3 WarSimulation::Impl::tc_way(const SharedAntCache::Fall& f, float t, Vec3* shown) {
    if (f.way.empty()) return {};
    const float x = std::max(0.0f, t) * 30.0f;
    const size_t last = f.way.size() - 1u, k = std::min(last, static_cast<size_t>(x)), next = std::min(last, k + 1u);
    const Vec3 hips = k == last ? f.way[last] : lerp(f.way[k], f.way[next], x - static_cast<float>(k));
    const float left = 1.0f - smooth(saturate(t / kFallSettles));
    const Vec3 o{ f.way[0].x * left, 0.0f, f.way[0].z * left };
    if (shown) *shown = o;
    return { hips.x - o.x, 0.0f, hips.z - o.z };
}

// Somebody has been shot, stabbed or has let go. Picks the death that suits it and works out how long TC's animation may have
// the body: it is made for level ground and open space, elsewhere physics takes over as soon as the legs go.
void WarSimulation::Impl::tc_collapse(const TcHarm& h) {
    using Fall = SharedAntCache::Fall;
    const uint32_t who = h.target;
    const bool me = who == me_;
    TcSoldier& s = tc_of(who);
    s.fall = 0u;
    s.rests = false;
    s.drift = {};
    if (!shared_ant_ || shared_ant_->falls.empty() || s.act != 0u || (me ? player_.swimming : army_.swimming[who] != 0u)) return;
    const std::vector<Fall>& falls = shared_ant_->falls;

    const uint32_t stance = tc_stance_of(who);
    const Vec3 at = tc_feet_of(who);
    const Vec3 vel = me ? player_.vel : Vec3{ army_.vel_x[who], army_.vel_y[who], army_.vel_z[who] };
    const float yaw = me ? player_.death_yaw : army_.yaw[who];
    const Vec3 ahead{ std::sin(yaw), 0.0f, std::cos(yaw) }, right{ std::cos(yaw), 0.0f, -std::sin(yaw) };

    // The hit as TC's animators sort them
    const Vec3 to_shot{ h.from.x - at.x, 0.0f, h.from.z - at.z };
    const bool struck = length_sq(to_shot) > 0.04f && h.arm.kind != TcArmKind::None && h.arm.kind <= TcArmKind::Knife;
    const float side = struck ? std::atan2(dot(to_shot, right), dot(to_shot, ahead)) : 0.0f;
    const uint8_t from = std::fabs(side) < kPi / 3.0f ? 1u : (std::fabs(side) > kPi / 1.5f ? 2u : (side < 0.0f ? 3u : 4u));
    const Vec3 bullet{ -std::sin(side), 0.0f, -std::cos(side) }; // the way it went, as the soldier sees it
    const float speed = std::hypot(vel.x, vel.z);
    uint8_t running = 0u;
    if (speed > (stance == 0u ? 2.6f : 1.4f) && stance != 2u) {
        const float x = dot(vel, right), z = dot(vel, ahead);
        running = std::fabs(z) >= std::fabs(x) ? (z > 0.0f ? 1u : 2u) : (x < 0.0f ? 3u : 4u);
    }
    Fall::Hit hit = Fall::Hit::Torso;
    if (h.zone == TcBodyZone::Head) hit = Fall::Hit::Head;
    else if (h.zone == TcBodyZone::Arms) hit = h.aside > 0.0f ? Fall::Hit::RightArm : Fall::Hit::LeftArm;
    else if (h.zone == TcBodyZone::Legs) hit = h.aside > 0.0f ? Fall::Hit::RightLeg : Fall::Hit::LeftLeg;
    Fall::Shot shot = Fall::Shot::Any;
    if (h.arm.kind == TcArmKind::Gun) {
        const TcWeaponCategory gun = TcPrimary(static_cast<PrimaryWeaponId>(h.arm.id)).cat;
        if (gun == TcWeaponCategory::Shotgun && h.distance < 18.0f) shot = Fall::Shot::Shotgun;
        else if (gun == TcWeaponCategory::BoltSniper || gun == TcWeaponCategory::SemiAutoSniper) shot = Fall::Shot::Sniper;
    }

    ThrownBody* const body = take_body(body_of(who));
    const auto suits = [&](const Fall& f, uint8_t going, Fall::Hit part) -> float {
        if (f.stance != stance || f.going != going || (!body && !f.lies)) return -1.0f;
        if (f.shot != Fall::Shot::Any && f.shot != shot) return -1.0f;
        float points = f.shot != Fall::Shot::Any ? 6.0f : 3.0f;
        if (f.from != 0u && f.from != from) {
            if (from < 3u || f.from >= 3u) return -1.0f;
            points -= 1.0f; // from the side there is hardly one: the body at least goes along with the bullet
        }
        if (f.from == from) points += 1.5f;
        if (f.hit == part) points += 3.0f;
        else if (f.hit == Fall::Hit::Legs && (part == Fall::Hit::LeftLeg || part == Fall::Hit::RightLeg)) points += 2.0f;
        else if (f.hit != Fall::Hit::Any) return -1.0f;
        const Vec3 went = f.way.back() - f.way.front();
        return points + 1.5f * dot(normalize(Vec3{ went.x, 0.0f, went.z }, bullet), bullet);
    };
    const Fall* fall = nullptr;
    struct Try { uint8_t going; Fall::Hit hit; };
    for (const Try& t : { Try{ running, hit }, Try{ running, Fall::Hit::Torso }, Try{ 0u, hit }, Try{ 0u, Fall::Hit::Torso } }) {
        float best = 0.0f;
        for (const Fall& f : falls) best = std::max(best, suits(f, t.going, t.hit));
        if (best <= 0.0f) continue;
        uint32_t fitting = 0u;
        for (const Fall& f : falls) {
            if (suits(f, t.going, t.hit) >= best - 1.0f && next_u64(main_rng_) % ++fitting == 0u) fall = &f;
        }
        break;
    }
    if (!fall) {
        if (body) release_thrown_body(body->who);
        return;
    }
    s.fall = static_cast<uint8_t>(1u + static_cast<size_t>(fall - falls.data()));

    // The run goes on for a moment, as far as the animation does not do that itself
    const Vec3 first = tc_way(*fall, 0.12f, nullptr) * (1.0f / 0.12f);
    s.drift = { vel.x - first.x * right.x - first.z * ahead.x, 0.0f, vel.z - first.x * right.z - first.z * ahead.z };
    const float fast = std::hypot(s.drift.x, s.drift.z);
    if (fast > 4.5f) s.drift *= 4.5f / fast;

    const auto over = [&](const Vec3& p) { return at + right * p.x + ahead * p.z; };
    const float floor = collider_.SampleSupportHeight(terrain_, at.x, at.z, at.y, 0.45f);
    s.let_go = fall->down;
    if (h.arm.kind == TcArmKind::Fall || at.y - floor > 0.5f) {
        s.let_go = 0.0f; // in the air, or just hit the ground: nothing holds them against the push of what struck them
        s.drift = { vel.x + h.push.x, std::max(-7.0f, vel.y + h.push.y), vel.z + h.push.z };
    } else if (body) {
        const Vec3 up{ 0.0f, 0.4f, 0.0f }, hips = over(fall->way.back()), head = over(fall->head), feet = over(fall->feet);
        bool level = true;
        for (const Vec3& p : { lerp(at, hips, 0.5f), hips, head, feet }) {
            level = level && std::fabs(collider_.SampleSupportHeight(terrain_, p.x, p.z, at.y, 0.45f) - floor) < 0.10f;
        }
        ShotHit wall;
        level = level && !tc_ray(at + up, hips + up, wall, UINT32_MAX, false) && !tc_ray(hips + up, head + up, wall, UINT32_MAX, false) &&
                !tc_ray(hips + up, feet + up, wall, UINT32_MAX, false);
        if (!level) s.let_go = std::min(fall->gives_way, 0.5f);
    }
    if (body) {
        body->waits = true;
        body->fall = fall;
        body->before = me ? player_pose_state(true) : soldier_pose_state(who, time_sec_, true);
        body->before.hit_reaction_timer = 0.0f;
        body->before.lay = nullptr;
    }
    if (me) player_.death_thud_played = true; // comes when the body arrives
}

// One tick of somebody who is going down, as long as physics does not have the body. Touches nobody else: runs on the workers.
void WarSimulation::Impl::tc_fall_on(uint32_t who, float dt) {
    const bool me = who == me_;
    TcSoldier& s = tc_of(who);
    if (s.fall == 0u || s.rests) return;
    const SharedAntCache::Fall& f = shared_ant_->falls[s.fall - 1u];
    const float t = me ? player_.death_fall_timer : army_.death_timer[who], yaw = me ? player_.death_yaw : army_.yaw[who];
    const Vec3 at = tc_feet_of(who);
    const bool plays = t - dt < f.seconds, lies = t > f.down + 0.15f;
    Vec3 step{};
    if (plays) step = Mat4::rotation_y(yaw).transform_dir(tc_way(f, t, nullptr) - tc_way(f, t - dt, nullptr));
    float pace = std::hypot(s.drift.x, s.drift.z);
    if (!lies) {
        step += Vec3{ s.drift.x, 0.0f, s.drift.z } * dt;
        const float left = std::exp(-dt / 0.18f);
        s.drift.x *= left;
        s.drift.z *= left;
    } else {
        // Down the stairs, as physics does it for the bodies the player can see
        Vec3 down{};
        const bool slides = rag::way_down(collider_, terrain_, at, down, pace > 0.3f) > 0.0f;
        const Vec3 way = slides || pace < 1e-3f ? down : Vec3{ s.drift.x, 0.0f, s.drift.z } * (1.0f / pace);
        pace = slides ? std::min(pace + rag::kSpeedsUp * dt, rag::kPaceDown) : std::max(0.0f, pace - 7.0f * dt);
        s.drift.x = way.x * pace;
        s.drift.z = way.z * pace;
        step += way * (pace * dt);
    }

    Vec3 to = at + step;
    if (length_sq(step) > 1e-10f) {
        collider_.ResolveCircleXZ(to, 0.28f, 0.9f);
        const float half_x = terrain_.world_size_x * 0.49f, half_z = terrain_.world_size_z * 0.49f;
        to.x = clamp_val(to.x, -half_x, half_x);
        to.z = clamp_val(to.z, -half_z, half_z);
    }
    const float floor = std::max(collider_.SampleSupportHeight(terrain_, to.x, to.z, at.y, 0.45f), terrain_.WaterAt(to.x, to.z) - 0.5f);
    const bool above = at.y - floor > 0.01f;
    if (above) {
        if (at.y - floor > 0.7f) s.let_go = std::min(s.let_go, t); // over an edge: that is one for physics
        s.drift.y -= 9.81f * dt;
        to.y = std::max(floor, at.y + s.drift.y * dt);
    } else {
        to.y = floor;
        s.drift.y = 0.0f;
    }
    const bool held = pace > 0.0f && std::hypot(to.x - at.x, to.z - at.z) < 0.25f * pace * dt; // something is in the way
    s.rests = !plays && lies && !above && (pace <= 0.0f || held);
    if (s.rests) s.drift = {};
    tc_lie_along(who, f.stance == 2u || t > f.gives_way, true, s.rests ? 1.0f : dt);

    if (me) {
        player_.death_pos = player_.pos = to;
        player_.death_ground_y = to.y;
    } else {
        army_.pos_x[who] = to.x;
        army_.pos_y[who] = to.y;
        army_.pos_z[who] = to.z;
    }
}

void WarSimulation::Impl::tc_pose_falling(uint32_t who, assets::SoldierAntState& st) const {
    const TcSoldier& s = tc_of(who);
    if (s.fall == 0u) return;
    const SharedAntCache::Fall& f = shared_ant_->falls[s.fall - 1u];
    Vec3 shown{};
    tc_way(f, st.death_time, &shown);
    st.fall = f.clip;
    st.fall_hips = rag::mirror(shown);
    if (st.death_time >= kFallBlend || thrown_.empty()) return;
    const int32_t place = thrown_at(who);
    if (place < 0 || !thrown_[static_cast<size_t>(place)].waits) return;
    st.before = &thrown_[static_cast<size_t>(place)].before;
    st.before_weight = 1.0f - smooth(st.death_time / kFallBlend);
}

// The pose they were in a moment before `now`, seen from where the body is now.
assets::SoldierAntState WarSimulation::Impl::tc_pose_before(uint32_t who, const assets::SoldierAntState& now, float ago) const {
    assets::SoldierAntState then = now;
    then.death_time = std::max(0.0f, now.death_time - ago);
    const uint8_t fall = tc_of(who).fall;
    if (!now.fall || fall == 0u) return then;
    const SharedAntCache::Fall& f = shared_ant_->falls[fall - 1u];
    Vec3 shown{};
    const Vec3 moved = tc_way(f, now.death_time, &shown) + shown, was = tc_way(f, then.death_time, &shown) + shown;
    then.fall_hips = now.fall_hips - rag::mirror(moved - was);
    return then;
}

// The body gives way: from here on physics moves it, with the speed the animation and the run have given it.
void WarSimulation::Impl::slump_body(ThrownBody& body) {
    const bool own = body.who == ThrownBody::kPlayer;
    const uint32_t who = own ? me_ : static_cast<uint32_t>(body.who);
    TcSoldier& s = tc_of(who);
    const Vec3 at = tc_feet_of(who);
    const float yaw = own ? player_.death_yaw : army_.yaw[who];
    const assets::SoldierAntState now = own ? player_pose_state(false) : soldier_pose_state(who, time_sec_, false);
    lay_out_body(body, now, at, yaw, !s.dropped);
    body.waits = false;
    body.slumped = true;
    if (now.fall) {
        const SharedAntCache::Fall& f = shared_ant_->falls[s.fall - 1u];
        const assets::SoldierAntState then = tc_pose_before(who, now, 1.0f / 30.0f);
        std::vector<assets::BoneTrs> pose;
        body.physics.SetMotion(body_bones(then, at, yaw, pose), now.death_time - then.death_time);
        body.physics.Push(rag::mirror(s.drift));
        body.fall = &f;
        body.fall_at = now.death_time;
        if (now.death_time >= f.down - 0.02f && (own || distance_sq(at, eyes_near(at)) < 30.0f * 30.0f)) {
            frame_audio_.push_back({ SoundEventType::BodyFallThud, at, 0.7f, 0.90f + 0.02f * static_cast<float>(who * 7u & 7u) });
            frame_audio_.back().tc_surface = tc_ground_at(at);
            tc_made_by(frame_audio_.back(), who);
        }
    }
    // Not all at the same speed, or they would end up in one heap
    body.physics.SetPace(rag::kPaceDown * (0.85f + 0.3f * static_cast<float>((who * 2654435761u) >> 24) / 255.0f));
    if (TcSeat* const person = body_owner(body.who)) {
        PlayerState& p = person->player_;
        p.death_thrown = true;
        p.death_vel = {};
        p.death_body_airborne = false;
        p.death_ragdoll_angle = p.death_ragdoll_roll = 0.0f;
        p.death_ragdoll_spin = p.death_ragdoll_roll_spin = 0.0f;
    }
}

// Whoever lies on the ground lies along it, on stairs and slopes as well (`look`: see what it is like here)
void WarSimulation::Impl::tc_lie_along(uint32_t who, bool lies, bool look, float dt) {
    TcSoldier& s = tc_of(who);
    if (!lies) {
        if (s.rise[0] == 0.0f && s.rise[1] == 0.0f) return;
        s.rise_to[0] = s.rise_to[1] = 0.0f;
    } else if (look) {
        const Vec3 at = tc_feet_of(who);
        const float yaw = who != me_ ? army_.yaw[who] : (player_.player_alive ? player_.yaw : player_.death_yaw);
        const auto rise = [&](const Vec3& way, float far_off) {
            const auto floor_at = [&](float k, float from) {
                return collider_.SampleSupportHeight(terrain_, at.x + way.x * k * far_off, at.z + way.z * k * far_off, from, 0.45f);
            };
            return (floor_at(1.0f, floor_at(0.5f, at.y)) - at.y) / far_off;
        };
        const Vec3 ways[2] = { { std::sin(yaw), 0.0f, std::cos(yaw) }, { std::cos(yaw), 0.0f, -std::sin(yaw) } };
        for (uint32_t k = 0u; k < 2u; ++k) {
            // The same way on both sides, or it is an edge
            const float reach = k == 0u ? 0.8f : 0.45f, a = rise(ways[k], reach), b = rise(ways[k], -reach);
            const float both = a * b <= 0.0f ? 0.0f : (std::fabs(a) < std::fabs(b) ? a : b);
            s.rise_to[k] = std::fabs(both) < 0.06f ? 0.0f : clamp_val(both, -0.8f, 0.8f);
        }
    }
    const float share = 1.0f - std::exp(-dt / 0.12f);
    for (uint32_t k = 0u; k < 2u; ++k) {
        s.rise[k] += (s.rise_to[k] - s.rise[k]) * share;
        if (std::fabs(s.rise[k] - s.rise_to[k]) < 0.004f) s.rise[k] = s.rise_to[k];
    }
}

// Whoever went down before they came into sight: close by, physics gets through the time since then at once.
void WarSimulation::Impl::tc_let_lie(ThrownBody& body, const Vec3& at, float seconds) {
    constexpr float kStep = 1.0f / 60.0f, kMost = 1.6f, kSeen = 35.0f;
    if (distance_sq(at, eyes_near(at)) > kSeen * kSeen) return;
    for (float t = 0.0f; t < std::min(seconds, kMost) && body.physics.Active() && !body.physics.Asleep(); t += kStep) {
        advance_thrown_body(body, kStep, thrown_scratch_[0]);
    }
    if (!body.physics.Active()) return;
    const Vec3 off = rag::mirror(at) - body.physics.At(0).pos;
    body.physics.Shift({ off.x, 0.0f, off.z });
}

// Bodies that went down where nobody looks closely, or while physics had its hands full, lie as the animation has left them,
// and that is half upright for some. Once somebody comes near and there is a place, physics has them after all.
void WarSimulation::Impl::tc_take_late_bodies() {
    constexpr uint32_t kLookedAt = 96u; // in one tick, and one of them is taken
    const uint32_t n = army_.active_count;
    if (n == 0u || !has_ragdolls()) return;
    for (uint32_t k = 0u; k < std::min(kLookedAt, n); ++k) {
        const uint32_t i = late_next_ = (late_next_ + 1u) % n;
        const TcSoldier& s = tc_[i];
        if (army_.alive[i] != 0u || s.fall == 0u || !s.rests || army_.death_timer[i] > corpse_seconds() - 1.0f || seat_of(i) != nullptr) continue;
        if (thrown_of_.size() > i && thrown_of_[i] >= 0) continue;
        ThrownBody* const body = take_body(static_cast<int32_t>(i));
        if (!body) continue;
        const Vec3 at = tc_feet_of(i);
        lay_out_body(*body, soldier_pose_state(i, time_sec_, false), at, army_.yaw[i], !s.dropped);
        body->slumped = true;
        tc_let_lie(*body, at, army_.death_timer[i]);
        return;
    }
}

// The scene of a takedown lays its victim down as if the ground were level. Where it is not, physics takes the body.
void WarSimulation::Impl::tc_settle(uint32_t who) {
    const Vec3 at = tc_feet_of(who);
    const float floor = collider_.SampleSupportHeight(terrain_, at.x, at.z, at.y, 0.45f);
    bool level = true;
    for (uint32_t k = 0u; k < 8u && level; ++k) {
        const float a = static_cast<float>(k) * 0.25f * kPi;
        level = std::fabs(collider_.SampleSupportHeight(terrain_, at.x + 0.7f * std::sin(a), at.z + 0.7f * std::cos(a), at.y, 0.45f) - floor) < 0.12f;
    }
    if (level) return;
    tc_lie_along(who, true, true, 1.0f);
    if (ThrownBody* body = take_body(body_of(who))) slump_body(*body);
}

// Bots and the vehicles of tc_wheels.inl: crews, where they drive and what they shoot at, and how those on foot deal with
// them. Runs between two ticks, in a fixed order, with main_rng_ alone: the same on any number of threads.

namespace {

constexpr float kMostAboard = 0.34f;        // share of a side that sits in vehicles
constexpr float kHoldFor = 30.0f;           // s a crew stays at a flag at most
constexpr float kHopeless = 5.0f;           // so many times in a row it could not get away from where it hangs
constexpr float kStandCalls = 28.0f;        // m from a launcher on its tripod: bots closer than that come to it
constexpr float kStandSees = 260.0f;        // m, a vehicle further away calls nobody to it
constexpr float kStandBores = 9.0f;         // s without a target, then they leave it

struct WheelRide { float top, push, turn, half, ford; bool tracks; };
WheelRide ride_of(const VehicleEntity& v, TcArmour a) {
    switch (a) {
    case TcArmour::Tank: return { 12.0f, 5.0f, 0.80f, 1.85f, 1.35f, true };
    case TcArmour::Ifv: return { 14.0f, 5.5f, 0.95f, 1.55f, 1.2f, true };
    case TcArmour::AntiAir: return { 14.0f, 5.5f, 0.95f, 1.6f, 1.2f, true };
    case TcArmour::Buggy: return { v.kind == VehicleKind::Boat ? 15.0f : 20.0f, 7.0f, 1.5f, 1.15f, 0.9f, false };
    default: return { 17.0f, 6.0f, 1.25f, 1.35f, 1.0f, false };
    }
}

uint32_t crew_wanted(TcArmour a) {
    switch (a) {
    case TcArmour::Tank: case TcArmour::AttackHeli: case TcArmour::Buggy: return 2u;
    case TcArmour::Ifv: case TcArmour::Jeep: return 3u;
    case TcArmour::Transport: return 5u;
    default: return 1u;
    }
}

} // namespace

// Instead of update_ai_vehicles
void WarSimulation::Impl::tc_wheels_tick(float dt) {
    if (wheels_.size() != vehicles_.size() || wheels_.empty()) return;
    const bool waits = tc_nobody_moves();
    ace_part_reqs_.clear();
    ace_flare_reqs_.clear();
    AssignAceWingmanPairs(vehicles_);
    tc_wheels_people();
    at_stands_.clear();
    const uint32_t n = static_cast<uint32_t>(wheels_.size());
    for (uint32_t vi = 0u; vi < n; ++vi) {
        VehicleEntity& v = vehicles_[vi];
        TcWheel& w = wheels_[vi];
        w.since_hurt = std::min(99.0f, w.since_hurt + dt);
        w.decoy = std::max(0.0f, w.decoy - dt);
        w.locked = std::max(0.0f, w.locked - dt);
        w.painted = std::max(0.0f, w.painted - dt);
        w.since_mended = std::min(99.0f, w.since_mended + dt);
        w.called = std::max(0.0f, w.called - dt);
        w.plan_s += dt;
        for (TcWheel::Wound& x : w.wounds) x.age = std::min(99.0f, x.age + dt);
        if (v.hp >= v.max_hp) w.wounds = {}; // all of it is mended: nobody has helped to destroy it
        if (v.is_wreck) {
            tc_wheel_wreck(vi, dt);
            continue;
        }
        for (uint32_t k = 0u; k < w.seats; ++k) { // whoever is no longer there
            const uint32_t who = w.seat[k].who;
            if (who == kTcNobody) continue;
            w.seat[k].since += dt;
            if (!tc_lives(who)) tc_wheel_leave(who, true);
        }
        if (v.dying_s > 0.0f) {
            if (v.grounded || v.pos.y - tc_floor_at(v.pos) < 4.0f) for (uint32_t k = 0u; k < w.seats; ++k) if (const uint32_t who = w.seat[k].who; who != kTcNobody && seat_of(who) == nullptr) tc_wheel_leave(who, false);
            tc_wheel_box(vi);
            continue;
        }
        tc_wheel_guns(vi, dt);
        const bool stands = tc_stands(vi);
        if (stands) tc_tend_stand(vi, dt);
        if (!terrain_.rivers.empty()) tc_wheel_drowns(vi, dt);
        if (!waits) {
            const uint32_t driver = w.seat[0].who;
            const bool bot = driver != kTcNobody && seat_of(driver) == nullptr;
            if (is_aircraft_kind(v.kind)) {
                if (bot) tc_wheel_fly(vi, dt);
            } else if (!v.player_occupied && !stands) {
                if (bot) tc_wheel_plan(vi, dt);
                else w.throttle = 0.0f;
                tc_wheel_roll(vi, dt);
                if (!bot) v.ai_controlled = std::fabs(w.speed) > 0.02f; // as it rolls out nothing else moves it
            }
            for (uint32_t k = 0u; k < w.seats; ++k) if (w.seat[k].who != kTcNobody && seat_of(w.seat[k].who) == nullptr) tc_wheel_gunner(vi, k, dt);
            tc_wheel_bail(vi, dt);
        }
        tc_wheel_box(vi);
        for (uint32_t k = 0u; k < w.seats; ++k) {
            const uint32_t who = w.seat[k].who;
            if (who == kTcNobody || who >= army_.active_count) continue;
            const Vec3 at = stands ? tc_behind_stand(vi) : v.pos;
            army_.pos_x[who] = at.x;
            army_.pos_y[who] = at.y;
            army_.pos_z[who] = at.z;
            if (stands) {
                army_.crouched[who] = 1u;
                at_stands_.push_back(who);
            }
            if (TcSeat* const person = seat_of(who)) {
                person->player_.pos = at;
                if (stands) person->player_.crouched = true;
            }
            else army_.yaw[who] = army_.aim_yaw[who] = w.seat[k].yaw;
        }
        tc_wheel_alone(vi, dt);
        tc_wheel_meets_people(vi, dt);
    }
    if (!waits) {
        tc_wheels_call(dt);
        tc_find_the_lost(dt);
        tc_wheels_hunt(dt);
        tc_wheels_mend(dt);
    }
    for (const auto& pt : ace_part_reqs_) append_particle(pt);
    for (const auto& fl : ace_flare_reqs_) append_flare(fl);
}

float WarSimulation::Impl::tc_floor_at(const Vec3& at) const {
    if (!terrain_.valid()) return 0.0f;
    const float y = collider_.WalkableEmpty() ? sample_terrain_exact(terrain_, at.x, at.z) : collider_.SampleSupportHeight(terrain_, at.x, at.z, at.y, 1.0f);
    return std::max(y, terrain_.water_height);
}

// One that has gone over the edge of a quay: after a moment whoever is inside has to swim, and it breaks down bit by bit. What swims by
// itself in TC goes under here as well
void WarSimulation::Impl::tc_wheel_drowns(uint32_t vi, float dt) {
    VehicleEntity& v = vehicles_[vi];
    TcWheel& w = wheels_[vi];
    if (v.kind == VehicleKind::Boat || is_aircraft_kind(v.kind) || tc_water_at(w.box.at) < w.box.at.y + w.spec->wet_over) {
        w.wet = 0.0f;
        return;
    }
    w.wet += dt;
    if (w.wet < w.spec->wet_after) return;
    for (uint32_t k = w.seats; k-- > 0u;) {
        const uint32_t who = w.seat[k].who;
        if (who == kTcNobody || tc_wheel_leave(who, false)) continue;
        v.disabled = true; // then there is always a way out through the roof
        tc_wheel_leave(who, false);
    }
    v.hp -= w.spec->wet_damage * dt;
    w.since_hurt = 0.0f;
}

// A launcher on its tripod: it turns with its gunner. A bot leaves it once there is nothing to shoot at, and whatever drives into it
// flattens it
void WarSimulation::Impl::tc_tend_stand(uint32_t vi, float dt) {
    VehicleEntity& v = vehicles_[vi];
    TcWheel& w = wheels_[vi];
    TcWheelSeatState& s = w.seat[0];
    v.ai_controlled = true; // nothing else moves it then
    v.player_occupied = false;
    const float tilts = deg_to_rad(w.spec->tilts);
    if (s.who != kTcNobody) {
        s.pitch = clamp_val(s.pitch, -tilts, tilts);
        v.turret_yaw = s.yaw;
        v.turret_pitch = s.pitch;
    }
    for (uint32_t o = 0u; o < static_cast<uint32_t>(wheels_.size()); ++o) {
        const VehicleEntity& other = vehicles_[o];
        const SolidBox& b = wheels_[o].box;
        if (o == vi || other.is_wreck || tc_stands(o) || length_sq(other.vel) < 1.0f) continue;
        const Vec3 to = w.box.at - b.at;
        if (std::fabs(dot(to, b.x)) > b.half.x + 0.4f || std::fabs(dot(to, b.y)) > b.half.y + 0.6f || std::fabs(dot(to, b.z)) > b.half.z + 0.4f) continue;
        w.by = wheels_[o].seat[0].who;
        w.by_team = tc_wheel_side(o);
        w.by_arm = { TcArmKind::Vehicle, static_cast<uint8_t>(wheels_[o].no | kRanOver) };
        w.by_from = other.pos;
        w.since_hurt = 0.0f;
        v.last_hit = 1.0f;
        v.hp = 0.0f;
        return;
    }
    if (s.who == kTcNobody || seat_of(s.who) != nullptr) return;
    w.still = s.target == kTcNobody ? w.still + dt : 0.0f;
    if (w.still < kStandBores) return;
    w.still = 0.0f;
    w.called = 6.0f + 6.0f * next_f01(main_rng_);
    tc_wheel_leave(s.who, false);
}

// The sides (1 and 2, as bits) that have something to shoot at from a free launcher
uint8_t WarSimulation::Impl::tc_stand_wanted_by(uint32_t vi) const {
    const TcWheel& w = wheels_[vi];
    if (w.seat[0].who != kTcNobody || std::any_of(w.coming.begin(), w.coming.end(), [](uint32_t c) { return c != kTcNobody; })) return 0u;
    const Vec3 eye = tc_wheel_muzzle(vi, 0u) + Vec3{ 0.0f, 0.25f, 0.0f };
    uint8_t sides = 0u;
    for (uint32_t o = 0u; o < static_cast<uint32_t>(wheels_.size()); ++o) {
        const uint8_t side = tc_wheel_side(o);
        if (side == 0u || tc_stands(o) || vehicles_[o].is_wreck || vehicles_[o].dying_s > 0.0f || distance_sq(wheels_[o].box.at, eye) > kStandSees * kStandSees) continue;
        const Vec3 to = normalize(wheels_[o].box.at - eye, { 0.0f, 0.0f, 1.0f });
        if (std::fabs(to.y) < std::sin(deg_to_rad(w.spec->tilts)) && tc_wheel_pick_gun(vi, 0u, WheelNo(o), distance(wheels_[o].box.at, eye), false) != 0xFFu && can_see(eye, wheels_[o].box.at)) {
            sides |= side == 1u ? uint8_t{ 2u } : uint8_t{ 1u };
        }
    }
    return sides;
}

// The wreck lies there for a while; then a new one stands at its place
void WarSimulation::Impl::tc_wheel_wreck(uint32_t vi, float dt) {
    VehicleEntity& v = vehicles_[vi];
    v.respawn_timer -= dt;
    if (v.respawn_timer > 0.0f) return;
    if (!wheel_spots_.empty()) tc_wheel_elsewhere(vi);
    for (const VehicleEntity& o : vehicles_) { // not on top of another one
        if (&o != &v && !o.is_wreck && distance_sq(o.pos, v.spawn_pos) < 6.5f * 6.5f && o.grounded) {
            v.respawn_timer = 2.0f;
            return;
        }
    }
    const int32_t side = tc_wheel_owner(vi);
    if (side < 1 || side > 2 || !makes_[vi][static_cast<size_t>(side - 1)].there) {
        const TcWheel& w = wheels_[vi];
        v.respawn_timer = w.stage >= 0 && w.stage != static_cast<int32_t>(tc_next_base()) ? std::max(1.0f, w.first) : 1.0f;
        return;
    }
    clear_vehicle_bullet_decals(v.id);
    wrecks_.Forget(v.id);
    wrecks_.Clear(v.spawn_pos, v.collision_radius + 2.5f);
    ++wheel_book_.back;
    tc_wheel_as_new(vi, side);
}

// Left standing about: TC takes it off the field, and it comes back where it belongs
void WarSimulation::Impl::tc_wheel_alone(uint32_t vi, float dt) {
    VehicleEntity& v = vehicles_[vi];
    TcWheel& w = wheels_[vi];
    if (tc_wheel_crew(vi) > 0u || (v.disabled && w.alone <= 0.0f && v.hp > 0.0f) || distance_sq(v.pos, v.spawn_pos) < kAloneRadius * kAloneRadius) { // a burning one goes by itself
        w.alone = 0.0f;
        return;
    }
    w.alone += dt;
    if (w.alone < kAloneFor + kAloneDies || w.since_hurt < 1.0f) return;
    w.by = kTcNobody;
    v.last_hit = 1.0f;
    v.hp = 0.0f;
}

// ---------------------------------------------------------------------------------------------------------------------
// Driving
// ---------------------------------------------------------------------------------------------------------------------

// The next flag for it. Crews spread out, and nobody drives where the way does not lead
void WarSimulation::Impl::tc_wheel_choose(uint32_t vi) {
    if (!crate_goal_.empty()) { tc_wheel_choose_crate(vi); return; }
    if (!wheel_spots_.empty()) { tc_wheel_roams(vi); return; }
    VehicleEntity& v = vehicles_[vi];
    TcWheel& w = wheels_[vi];
    const bool boat = v.kind == VehicleKind::Boat;
    const VehicleRoads& net = boat ? sea_ : roads_;
    const std::vector<int32_t>& goals = boat ? sea_goal_ : road_goal_;
    const Vec3 foot = v.pos - Vec3{ 0.0f, v.ground_offset_y, 0.0f };
    const bool held = w.plan == TcWheelPlan::Holds && w.plan_s > 3.5f;
    float best = -1e9f;
    int32_t pick = -1;
    for (size_t c = 0u; c < cps_.size() && c < goals.size(); ++c) {
        const RuntimeControlPoint& cp = cps_[c];
        if (goals[c] < 0 || cp.def.unable_to_change_team) continue;
        const float left = net.Left(goals[c], foot);
        if (left < 0.0f) continue;
        float score = 0.9f * next_f01(main_rng_) - 0.0045f * left;
        if (cp.owner_team != v.team) score += 1.6f;
        else if ((v.team == 1 ? cp.team2_count : cp.team1_count) > 0) score += 1.4f;
        if (static_cast<int32_t>(c) == w.flag) score -= held ? 6.0f : 0.8f; // others need them more
        for (uint32_t o = 0u; o < static_cast<uint32_t>(wheels_.size()); ++o) {
            if (o != vi && wheels_[o].flag == static_cast<int32_t>(c) && vehicles_[o].team == v.team && wheels_[o].seat[0].who != kTcNobody) score -= 0.55f;
        }
        if (score > best) { best = score; pick = static_cast<int32_t>(c); }
    }
    w.patrol = 0.0f;
    if (held && pick >= 0 && pick == w.flag && cps_[static_cast<size_t>(pick)].owner_team == v.team) { // no other one can be reached
        const int32_t home = tc_wheel_home(vi);
        w.flag = -1;
        w.plan_s = 0.0f;
        if (home >= 0 && net.Left(home, foot) > 80.0f) {
            w.goal = home;
            w.plan = TcWheelPlan::Goes;
            w.patrol = 14.0f + 12.0f * next_f01(main_rng_);
            return;
        }
        w.goal = -1; // they are of more use on foot
        w.plan = TcWheelPlan::Waits;
        w.called = 45.0f;
        for (uint32_t k = w.seats; k-- > 0u;) if (const uint32_t who = w.seat[k].who; who != kTcNobody && seat_of(who) == nullptr) tc_wheel_leave(who, false);
        return;
    }
    w.flag = pick;
    w.goal = pick >= 0 ? goals[static_cast<size_t>(pick)] : tc_wheel_home(vi);
    w.plan = TcWheelPlan::Goes;
    w.plan_s = 0.0f;
}

// What the driver has in mind; leaves throttle (-1..1) and the way to turn to
void WarSimulation::Impl::tc_wheel_plan(uint32_t vi, float dt) {
    VehicleEntity& v = vehicles_[vi];
    TcWheel& w = wheels_[vi];
    const bool boat = v.kind == VehicleKind::Boat, heavy = IsArmoured(w.spec->armour);
    const VehicleRoads& net = boat ? sea_ : roads_;
    const Vec3 foot = v.pos - Vec3{ 0.0f, v.ground_offset_y, 0.0f };
    const uint32_t driver = w.seat[0].who;
    const TcTalent talent = tc_[driver].talent;

    // Has it got anywhere?
    const float moved = std::hypot(v.pos.x - w.anchor.x, v.pos.z - w.anchor.z);
    if (moved > 2.5f) {
        w.anchor = v.pos;
        w.still = w.tries = 0.0f;
        if (w.plan == TcWheelPlan::Goes && w.stuck > 0u && w.plan_s > 4.0f) --w.stuck;
    } else {
        w.still += dt;
        w.longest = std::max(w.longest, w.still);
        if (std::fabs(w.throttle) > 0.05f && w.plan != TcWheelPlan::Unhooks) w.tries += dt;
    }

    const uint32_t foe = w.seat[0].target;
    const bool sees = foe != kTcNobody && w.seat[0].unseen < 0.6f;
    const Vec3 foe_at = foe == kTcNobody ? Vec3{} : IsWheelNo(foe) ? vehicles_[foe & 0xFFFFu].pos : tc_feet_of(foe);
    const float foe_d = foe == kTcNobody ? 1e9f : distance(foe_at, v.pos);
    const bool rocketeer = foe != kTcNobody && !IsWheelNo(foe) && foe < army_.active_count && army_.gear[foe].gadget1 == static_cast<uint8_t>(KitGadgetId::AtLauncher);
    const bool rocket = w.since_hurt < 0.5f && w.by_arm.kind == TcArmKind::Gadget && distance_sq(w.by_from, v.pos) < 70.0f * 70.0f;

    w.think -= dt;
    const auto set = [&](TcWheelPlan p) { w.plan = p; w.plan_s = 0.0f; };
    switch (w.plan) {
    case TcWheelPlan::Waits: {
        w.throttle = 0.0f;
        const bool coming = std::any_of(w.coming.begin(), w.coming.end(), [](uint32_t c) { return c != kTcNobody; });
        const float patience = w.since_hurt < 3.0f || sees ? 0.0f : (coming ? 7.0f : 2.5f);
        if (tc_wheel_crew(vi) >= std::min<uint32_t>(crew_wanted(w.spec->armour), w.seats) || w.plan_s > patience) tc_wheel_choose(vi);
        return;
    }
    case TcWheelPlan::Holds: {
        w.throttle = 0.0f;
        if (rocket && heavy) { set(TcWheelPlan::BacksOff); return; }
        const RuntimeControlPoint* cp = w.flag >= 0 && static_cast<size_t>(w.flag) < cps_.size() ? &cps_[static_cast<size_t>(w.flag)] : nullptr;
        const bool ours = !cp || cp->owner_team == v.team;
        const bool ashore = boat && !ours && (static_cast<size_t>(w.flag) >= tc_zones_.size() || !tc_zones_[static_cast<size_t>(w.flag)].Contains(v.pos)); // no closer by water
        if (((!heavy && !boat) || ashore) && w.plan_s > 0.6f && !ours) { // the jeep has brought them there: the rest is done on foot
            for (uint32_t k = w.seats; k-- > 0u;) {
                const uint32_t who = w.seat[k].who;
                if (who == kTcNobody || seat_of(who) != nullptr || std::fabs(w.speed) > 1.0f) continue;
                if (w.spec->seats[k].role == TcWheelSeat::Role::Gunner && w.spec->armour == TcArmour::Jeep && (vi & 1u) == 0u) continue; // somebody stays at the gun
                tc_wheel_leave(who, false);
            }
            return;
        }
        if (heavy || boat) { // those who ride along get out as well
            for (uint32_t k = 1u; k < w.seats && !ours; ++k) {
                const uint32_t who = w.seat[k].who;
                if (who != kTcNobody && seat_of(who) == nullptr && w.spec->seats[k].role == TcWheelSeat::Role::Passenger && std::fabs(w.speed) < 1.0f) tc_wheel_leave(who, false);
            }
        }
        if ((ours && w.plan_s > 4.0f) || w.plan_s > kHoldFor) tc_wheel_choose(vi);
        return;
    }
    case TcWheelPlan::Fights:
        w.throttle = 0.0f;
        if (rocket || (rocketeer && foe_d < 32.0f)) set(TcWheelPlan::BacksOff);
        else if (!sees || w.plan_s > (IsWheelNo(foe) ? 9.0f : 5.0f)) set(TcWheelPlan::Goes);
        return;
    case TcWheelPlan::BacksOff:
        w.throttle = -0.8f; // the front stays towards them
        w.turn_to = std::atan2(w.by_from.x - v.pos.x, w.by_from.z - v.pos.z);
        if (std::fabs(wrap_angle(w.turn_to - v.yaw)) > 1.3f) w.turn_to = v.yaw;
        if (w.plan_s > 3.5f) set(TcWheelPlan::Goes);
        return;
    case TcWheelPlan::Unhooks:
        w.throttle = (w.stuck & 1u) != 0u ? -0.7f : 0.7f;
        if (w.plan_s > 1.1f + 0.35f * static_cast<float>(w.stuck)) {
            set(TcWheelPlan::Goes);
            w.tries = 0.0f;
        }
        return;
    default: break;
    }

    // On the way
    if (w.tries > 2.2f) {
        w.tries = 0.0f;
        if (static_cast<float>(++w.stuck) > kHopeless) { // nobody gets it out of there again
            ++wheel_book_.given_up;
            for (uint32_t k = w.seats; k-- > 0u;) if (const uint32_t who = w.seat[k].who; who != kTcNobody && seat_of(who) == nullptr) tc_wheel_leave(who, !v.disabled && w.stuck > 12u);
            w.alone = kAloneFor;
            w.goal = -1;
            return;
        }
        w.turn_to = wrap_angle(v.yaw + (next_f01(main_rng_) < 0.5f ? 0.9f : -0.9f));
        set(TcWheelPlan::Unhooks);
        return;
    }
    if (heavy && sees && w.plan_s > 3.0f && !v.disabled && (IsWheelNo(foe) || foe_d < 70.0f)) {
        set(rocketeer && foe_d < 32.0f ? TcWheelPlan::BacksOff : TcWheelPlan::Fights);
        return;
    }
    if (rocket && heavy && next_f01(main_rng_) < 0.3f + 0.5f * talent.wits) {
        set(TcWheelPlan::BacksOff);
        return;
    }
    const int32_t home = tc_wheel_home(vi);
    if (heavy && home >= 0 && w.goal != home && !v.disabled && v.hp < v.max_hp * lerp(0.45f, 0.62f, talent.wits) && w.since_hurt < 6.0f) { // away from there until it runs well again
        w.goal = home;
        w.flag = -1;
        w.plan_s = 0.0f;
    }
    if (w.flag < 0 && w.goal >= 0 && (v.hp > 0.92f * v.max_hp || w.since_hurt > 25.0f) && w.plan_s > std::max(3.0f, w.patrol)) tc_wheel_choose(vi);
    if (w.goal < 0) {
        w.throttle = 0.0f;
        if (w.think <= 0.0f) { w.think = 2.0f; tc_wheel_choose(vi); }
        if (w.goal < 0 && w.still > 25.0f) for (uint32_t k = w.seats; k-- > 0u;) if (const uint32_t who = w.seat[k].who; who != kTcNobody && seat_of(who) == nullptr) tc_wheel_leave(who, false);
        return;
    }
    if (w.think <= 0.0f || !w.has_way) {
        w.think = 0.15f;
        w.has_way = net.Ahead(w.goal, foot, own_rules_ ? 9.0f + 0.9f * std::fabs(w.speed) : 5.0f + 0.55f * std::fabs(w.speed), w.ahead); // TC's streets are narrow
        if (!w.has_way) { // off the road: the closest cell of it
            const uint32_t node = net.Find(foot, 45.0f);
            if (node != VehicleRoads::kNone) { w.ahead = net.Middle(node); w.has_way = true; }
        }
        const float left = net.Left(w.goal, foot);
        const bool inside = w.flag >= 0 && static_cast<size_t>(w.flag) < tc_zones_.size() && tc_zones_[static_cast<size_t>(w.flag)].Contains(foot);
        if ((left >= 0.0f && left < (boat ? 14.0f : 9.0f)) || (inside && left < 22.0f)) {
            if (w.flag >= 0) set(TcWheelPlan::Holds);
            w.throttle = 0.0f;
            return;
        }
        // Somebody in the way: past them on the side that is open
        w.bias = 0.0f;
        const Vec3 way = normalize(Vec3{ w.ahead.x - v.pos.x, 0.0f, w.ahead.z - v.pos.z }, { std::sin(v.yaw), 0.0f, std::cos(v.yaw) });
        for (uint32_t o = 0u; o < static_cast<uint32_t>(wheels_.size()); ++o) {
            const VehicleEntity& ov = vehicles_[o];
            if (o == vi || ov.is_wreck || !ov.grounded || std::fabs(ov.pos.y - v.pos.y) > 4.0f) continue;
            const Vec3 to{ ov.pos.x - v.pos.x, 0.0f, ov.pos.z - v.pos.z };
            const float along = dot(to, way), aside = to.x * way.z - to.z * way.x, room = w.box.half.x + wheels_[o].box.half.x + 1.2f;
            if (along < 0.0f || along > 16.0f || std::fabs(aside) > room) continue;
            const float sign = aside > 0.2f ? -1.0f : aside < -0.2f ? 1.0f : ((vi & 1u) != 0u ? 1.0f : -1.0f);
            const Vec3 side{ way.z, 0.0f, -way.x };
            for (const float s : { sign, -sign }) {
                const float off = s * room + aside;
                if (!net.Straight(foot, foot + way * std::min(along + 3.0f, 12.0f) + side * off)) continue;
                w.bias = off;
                break;
            }
            break;
        }
        if (w.bias != 0.0f) w.ahead = w.ahead + Vec3{ way.z, 0.0f, -way.x } * w.bias;
    }
    const float dx = w.ahead.x - v.pos.x, dz = w.ahead.z - v.pos.z;
    w.turn_to = dx * dx + dz * dz > 1.0f ? std::atan2(dx, dz) : v.yaw;
    const float off = std::fabs(wrap_angle(w.turn_to - v.yaw));
    w.throttle = off > 1.0f ? 0.18f : lerp(1.0f, 0.35f, off);
    if (sees && !heavy) w.throttle = 1.0f - 0.5f * off;
}

// Moves it over the ground, or the water
void WarSimulation::Impl::tc_wheel_roll(uint32_t vi, float dt) {
    VehicleEntity& v = vehicles_[vi];
    TcWheel& w = wheels_[vi];
    const WheelRide r = ride_of(v, w.spec->armour);
    const bool boat = v.kind == VehicleKind::Boat;
    const float water = terrain_.valid() ? terrain_.water_height : -1e6f;
    const float want = w.throttle * r.top * (v.disabled ? 0.45f : 1.0f) * (w.throttle < 0.0f ? 0.55f : 1.0f);
    const bool slows = std::fabs(want) < std::fabs(w.speed) || want * w.speed < 0.0f;
    const float step = (w.seat[0].who == kTcNobody ? 0.5f : slows ? 2.2f : 1.0f) * r.push * dt; // nobody brakes one without a driver
    w.speed += clamp_val(want - w.speed, -step, step);
    const bool idle = std::fabs(w.speed) < 0.02f && w.throttle == 0.0f;
    if (idle && v.grounded && ((sim_tick_ + vi) & 15u) != 0u) { // nothing to do for one that stands
        v.vel = {};
        if (boat) tc_wheel_float(vi, dt);
        return;
    }
    if (std::fabs(w.throttle) > 0.01f) {
        const float turn = r.tracks ? r.turn : r.turn * clamp_val(std::fabs(w.speed) / 4.0f, 0.12f, 1.0f);
        v.yaw = wrap_angle(v.yaw + clamp_val(wrap_angle(w.turn_to - v.yaw), -turn * dt, turn * dt));
    }
    const Vec3 fwd{ std::sin(v.yaw), 0.0f, std::cos(v.yaw) }, right{ fwd.z, 0.0f, -fwd.x };
    const float wheels = v.pos.y - v.ground_offset_y, nose = std::max(0.0f, w.box.half.z - r.half);
    const auto floor_at = [&](float x, float z) {
        if (!terrain_.valid()) return 0.0f;
        return collider_.WalkableEmpty() ? sample_terrain_exact(terrain_, x, z) : collider_.SampleSupportHeight(terrain_, x, z, wheels, 1.3f);
    };
    Vec3 p = v.pos + fwd * (w.speed * dt);
    bool struck = false;
    if (!collider_.Empty()) { // walls, for the front and the rear half
        const float high = boat ? water + 0.6f : wheels + 0.75f;
        const bool street = !own_rules_; // TC's are full of low things, and they stop wheels as walls do
        const auto under = [&](float s) { // the ground at that end, as far as it goes up no faster than wheels do
            float y = wheels;
            for (float d = 0.25f; d <= nose && s != 0.0f; d += 0.25f) {
                const float g = collider_.SampleSupportHeight(terrain_, p.x + fwd.x * d * s, p.z + fwd.z * d * s, y, 1.3f);
                if (std::fabs(g - y) > 0.34f) break;
                y = g;
            }
            return y;
        };
        for (const float s : { w.speed < 0.0f ? -1.0f : 1.0f, 0.0f, w.speed < 0.0f ? 1.0f : -1.0f }) {
            Vec3 c{ p.x + fwd.x * nose * s, street ? under(s) + 0.02f : high, p.z + fwd.z * nose * s };
            const Vec3 was = c;
            if (!collider_.ResolveCircleXZ(c, street ? r.half * 0.85f : r.half, street ? 2.2f : 1.5f)) continue;
            Vec3 by{ c.x - was.x, 0.0f, c.z - was.z };
            const float far_ = std::hypot(by.x, by.z), most = 0.25f + std::fabs(w.speed) * dt;
            if (far_ > most) by = by * (most / far_);
            p += by;
            struck = struck || far_ > 0.04f;
            // A corner turns it a little
            if (s != 0.0f && far_ > 0.02f) v.yaw = wrap_angle(v.yaw + clamp_val((by.x * right.x + by.z * right.z) * s * 0.35f, -0.03f, 0.03f));
        }
    }
    // Other vehicles: an empty one gives way
    for (uint32_t o = 0u; o < static_cast<uint32_t>(vehicles_.size()); ++o) {
        VehicleEntity& ov = vehicles_[o];
        if (o == vi || ov.is_wreck || !ov.grounded || std::fabs(ov.pos.y - v.pos.y) > 3.0f) continue;
        const float dx = p.x - ov.pos.x, dz = p.z - ov.pos.z, d2 = dx * dx + dz * dz, reach = w.box.half.z + wheels_[o].box.half.z;
        if (d2 > reach * reach || d2 < 1e-4f) continue;
        // Half widths of both along the line between them
        const float d = std::sqrt(d2), nx = dx / d, nz = dz / d;
        const auto wide = [&](const TcWheel& x) { return std::fabs(x.box.x.x * nx + x.box.x.z * nz) * x.box.half.x + std::fabs(x.box.z.x * nx + x.box.z.z * nz) * x.box.half.z; };
        const float in = (wide(w) + wide(wheels_[o])) * 0.92f - d;
        if (in <= 0.0f) continue;
        const float give = std::min(in, 0.3f);
        const bool empty = tc_wheel_crew(o) == 0u && !is_aircraft_kind(ov.kind);
        if (empty) {
            const Vec3 there{ ov.pos.x - nx * give * 0.7f, ov.pos.y - ov.ground_offset_y, ov.pos.z - nz * give * 0.7f };
            Vec3 c = there + Vec3{ 0.0f, 0.75f, 0.0f };
            if (!collider_.ResolveCircleXZ(c, 1.2f, 1.4f)) {
                ov.pos.x = there.x;
                ov.pos.z = there.z;
                ov.pos.y = tc_floor_at(there + Vec3{ 0.0f, 0.4f, 0.0f }) + ov.ground_offset_y + 0.02f;
                tc_wheel_box(o);
            }
        }
        p.x += nx * give * (empty ? 0.35f : 0.9f);
        p.z += nz * give * (empty ? 0.35f : 0.9f);
        struck = struck || !empty;
    }
    const float limit_x = terrain_.valid() ? terrain_.world_size_x * 0.475f : 1e6f, limit_z = terrain_.valid() ? terrain_.world_size_z * 0.475f : 1e6f;
    p.x = clamp_val(p.x, -limit_x, limit_x);
    p.z = clamp_val(p.z, -limit_z, limit_z);

    if (boat) {
        const float bottom = terrain_.valid() ? sample_terrain_exact(terrain_, p.x + fwd.x * nose, p.z + fwd.z * nose) : -10.0f;
        if (bottom > water - 0.55f && w.speed > 0.0f) {
            w.speed = 0.0f;
            struck = true;
        } else {
            v.pos.x = p.x;
            v.pos.z = p.z;
        }
        v.vel = fwd * w.speed;
        tc_wheel_float(vi, dt);
        if (std::fabs(w.speed) > 3.0f && (sim_tick_ & 1u) == 0u && distance_sq(v.pos, ears_near(v.pos)) < 260.0f * 260.0f) {
            for (const float s : { -1.0f, 1.0f }) {
                ParticleSpawnReq f;
                f.pos = v.pos + fwd * 1.6f + right * (s * 1.1f) + Vec3{ 0.0f, 0.15f, 0.0f };
                f.vel = right * (s * 4.0f) - fwd * 2.5f + Vec3{ 0.0f, 2.2f + 1.6f * next_f01(main_rng_), 0.0f };
                f.color = { 0.92f, 0.96f, 1.0f, 0.8f };
                f.size = 1.1f;
                f.growth = 2.4f;
                f.life = 0.6f;
                f.type = ParticleType::WaterSplash;
                f.emissive = 0.0f;
                f.drag = 2.0f;
                f.gravity = 7.0f;
                append_particle(f);
            }
        }
        return;
    }

    const float here = floor_at(v.pos.x, v.pos.z), there = floor_at(p.x, p.z), run = std::hypot(p.x - v.pos.x, p.z - v.pos.z);
    const bool deep = there < water - r.ford && there < here - 0.01f, steep = there - here > 0.35f + 0.9f * run;
    if (deep || steep) {
        w.speed *= 0.2f;
        struck = true;
    } else {
        v.pos.x = p.x;
        v.pos.z = p.z;
    }
    if (struck) w.speed *= std::exp(-3.0f * dt);
    v.vel = fwd * w.speed;

    // On its wheels: the height and the lean of the ground under it
    const float lz = std::max(1.0f, w.box.half.z * 0.72f), lx = std::max(0.7f, w.box.half.x * 0.8f);
    const float f = floor_at(v.pos.x + fwd.x * lz, v.pos.z + fwd.z * lz), b = floor_at(v.pos.x - fwd.x * lz, v.pos.z - fwd.z * lz);
    const float l = floor_at(v.pos.x - right.x * lx, v.pos.z - right.z * lx), q = floor_at(v.pos.x + right.x * lx, v.pos.z + right.z * lx);
    const float mid = floor_at(v.pos.x, v.pos.z), y = std::max(std::max(mid, 0.5f * (f + b)), water - (r.ford + kGroundWaterFloodMargin)) + v.ground_offset_y + 0.02f;
    if (y < v.pos.y - 0.6f) { // over an edge
        v.vel.y = std::min(0.0f, v.vel.y) - 9.8f * dt;
        v.pos.y = std::max(y, v.pos.y + (v.vel.y - 4.0f) * dt);
    } else {
        v.pos.y = lerp(v.pos.y, y, saturate(dt * 14.0f));
    }
    const float ease = saturate(dt * 6.0f);
    v.pitch = lerp(v.pitch, clamp_val(std::atan2(f - b, 2.0f * lz), -0.5f, 0.5f), ease);
    v.roll = lerp(v.roll, clamp_val(std::atan2(l - q, 2.0f * lx), -0.45f, 0.45f), ease);
    v.grounded = true;
    v.water_submerge_sec = 0.0f;
}

void WarSimulation::Impl::tc_wheel_float(uint32_t vi, float dt) {
    VehicleEntity& v = vehicles_[vi];
    const float water = terrain_.valid() ? terrain_.water_height : 0.0f, t = time_sec_ * 2.6f + static_cast<float>(v.id) * 0.7f;
    const float ground = terrain_.valid() ? sample_terrain_exact(terrain_, v.pos.x, v.pos.z) : -10.0f;
    v.pos.y = std::max(water + 0.15f + std::sin(t) * 0.1f, ground + 0.15f);
    v.pitch = lerp(v.pitch, 0.004f * wheels_[vi].speed + std::cos(t) * 0.03f, saturate(dt * 5.0f));
    v.roll = lerp(v.roll, std::sin(t * 0.7f) * 0.03f, saturate(dt * 5.0f));
    v.grounded = true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Flying
// ---------------------------------------------------------------------------------------------------------------------

// Off the ground by itself, then as the pilots of the older rules fly. Their weapons are fired by tc_wheel_gunner
void WarSimulation::Impl::tc_wheel_fly(uint32_t vi, float dt) {
    VehicleEntity& v = vehicles_[vi];
    TcWheel& w = wheels_[vi];
    if (w.plan == TcWheelPlan::Waits) {
        const float patience = w.spec->armour == TcArmour::Transport ? 9.0f : (w.spec->armour == TcArmour::AttackHeli ? 5.0f : 1.5f);
        const bool full = tc_wheel_crew(vi) >= std::min<uint32_t>(crew_wanted(w.spec->armour), w.seats);
        v.rotor_rpm = std::min(28.0f, v.rotor_rpm + 6.0f * dt);
        if (!full && w.plan_s < patience) return;
        w.plan = TcWheelPlan::Flies;
        w.plan_s = w.airborne = 0.0f;
        w.anchor = v.pos;
    }
    w.airborne += dt;
    const float floor = tc_floor_at(v.pos);
    if (is_fixed_wing_kind(v.kind)) {
        if (v.grounded) { // along the runway, and up
            v.airspeed = std::min(95.0f, v.airspeed + (v.airspeed < 45.0f ? 17.0f : 22.0f) * dt);
            v.throttle = 1.0f;
            const float climb = v.airspeed < 52.0f ? 0.0f : std::min(0.24f, 0.012f * (v.airspeed - 52.0f));
            v.init_basis_from_yaw_pitch(v.spawn_yaw, 0.02f + climb, 0.0f);
            v.vel = wheel_dir(v.spawn_yaw, climb) * v.airspeed;
            v.pos += v.vel * dt;
            v.pos.y = std::max(v.pos.y, std::min(floor, v.pos.y + 4.0f * dt) + (floor > v.pos.y - v.ground_offset_y ? v.ground_offset_y : 0.0f));
            if (v.pos.y - floor > 32.0f || w.airborne > 14.0f) {
                v.grounded = false;
                v.throttle = 0.85f;
                v.airspeed = std::max(v.airspeed, 90.0f);
                v.vel = v.basis_fwd * v.airspeed;
                v.ace_ai = AcePilotState{};
            }
            return;
        }
    } else if (v.grounded) {
        v.rotor_rpm = std::min(28.0f, v.rotor_rpm + 9.0f * dt);
        if (w.airborne < 1.5f) return;
        v.vel = { v.vel.x * 0.98f, std::min(7.0f, v.vel.y + 3.0f * dt), v.vel.z * 0.98f };
        v.pos.y += v.vel.y * dt;
        if (v.pos.y - floor > 20.0f) {
            v.grounded = false;
            v.ace_ai = AcePilotState{};
        }
        return;
    }

    // The person they go for: at home there is one, on a server the closest of the other side, and one in the air first
    const TcSeat* foe = &home_;
    float least = 1e30f;
    for_people([&](const TcSeat& p) {
        if (!tc_lives(p.who) || tc_team_of(p.who) == v.team) return;
        const uint32_t on = tc_wheel_of(p.who);
        const float d = distance_sq(p.player_.pos, v.pos) * (on != kNoWheel && !vehicles_[on].grounded ? 0.1f : 1.0f);
        if (d < least) { least = d; foe = &p; }
    });
    const PlayerState& person = foe->player_;

    AcePilotContext c{};
    c.dt = dt;
    c.time_sec = time_sec_;
    c.terrain = &terrain_;
    c.collider = &collider_;
    c.influence = &influence_;
    c.battlefront_center = battlefront_center_;
    c.player_targetable = tc_lives(foe->who);
    c.player_team = person.team;
    c.player_vehicle_id = tc_wheel_of(foe->who) != kNoWheel ? static_cast<int32_t>(tc_wheel_of(foe->who)) : -1;
    c.player_pos = person.pos;
    c.player_vel = person.vel;
    c.counter_air_weight_t1 = c.counter_air_weight_t2 = 1.0f;
    c.vehicles = &vehicles_;
    c.projectiles = &projectiles_;
    c.rng = &main_rng_;
    c.out_proj = nullptr;
    c.out_part = &ace_part_reqs_;
    c.out_flares = nullptr;
    c.out_audio = nullptr;
    c.telemetry = &ace_telemetry_;
    v.ai_controlled = true;
    if (is_fixed_wing_kind(v.kind)) UpdateAceFighterJet(v, c);
    else UpdateNoeAttackChopper(v, c);
    // Into the ground, or a building
    const bool low = v.pos.y - v.ground_offset_y < floor + 0.2f && length(v.vel) > 12.0f;
    if (low && w.airborne > 4.0f) {
        v.last_hit = 1.0f;
        v.hp = 0.0f;
        if (w.since_hurt > 15.0f) w.by = kTcNobody;
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// Bots at the guns
// ---------------------------------------------------------------------------------------------------------------------

// The best weapon of a seat against that, 0xFF = none does any harm. `ready`: only one that can be fired now
uint8_t WarSimulation::Impl::tc_wheel_pick_gun(uint32_t vi, uint32_t seat, uint32_t target, float dist, bool ready) const {
    const TcWheel& w = wheels_[vi];
    const TcWheelData& all = assets::TcWheels();
    float best = 0.0f;
    uint8_t pick = 0xFFu;
    for (size_t g = 0u; g < w.spec->guns.size(); ++g) {
        const TcWheelGun& s = w.spec->guns[g];
        if (s.seat != seat || s.kind >= WheelKind::Flares) continue;
        const float reach = std::max(s.speed, s.top_speed) * s.life * 0.8f;
        if (dist > reach || (ready && !tc_wheel_ready(vi, static_cast<uint32_t>(g)))) continue;
        float worth = 0.0f;
        if (IsWheelNo(target)) {
            const VehicleEntity& tv = vehicles_[target & 0xFFFFu];
            const TcArmour a = wheels_[target & 0xFFFFu].spec->armour;
            const float direct = s.damage * all.Factor(s.material, a);
            worth = (direct >= all.Least(s.material, a) ? direct : 0.0f) + 0.4f * s.blast * all.Factor(s.blast_material, a);
            if (s.kind == WheelKind::Missile && (s.seeker.by == TcSeekerSpec::By::Heat || s.seeker.by == TcSeekerSpec::By::Radar) && tv.grounded) worth = 0.0f;
            if (s.kind == WheelKind::Rockets && !tv.grounded && dist > 160.0f) worth = 0.0f;
            if (s.kind == WheelKind::Shell && !tv.grounded && (dist > 120.0f || length_sq(tv.vel) > 15.0f * 15.0f)) worth = 0.0f;
            worth *= s.kind == WheelKind::Bullets ? std::min(s.rpm / 60.0f, 20.0f) * 0.5f : 1.0f;
        } else {
            if (s.kind == WheelKind::Missile) continue;
            const bool bullets = s.kind == WheelKind::Bullets;
            worth = bullets ? (dist < 170.0f ? s.damage * std::min(s.rpm / 60.0f, 15.0f) * 0.35f + 20.0f : 0.0f) : (dist > 14.0f ? 60.0f + 0.3f * s.blast : 0.0f);
        }
        if (worth > best) { best = worth; pick = static_cast<uint8_t>(g); }
    }
    return pick;
}

// Whom the one in that seat goes for
void WarSimulation::Impl::tc_wheel_look(uint32_t vi, uint32_t seat) {
    const VehicleEntity& v = vehicles_[vi];
    TcWheel& w = wheels_[vi];
    TcWheelSeatState& s = w.seat[seat];
    const uint8_t team = tc_team_of(s.who);
    const bool flies = !v.grounded && is_aircraft_kind(v.kind), pilot = seat == 0u && is_aircraft_kind(v.kind);
    const Vec3 eye = w.box.at + Vec3{ 0.0f, w.box.half.y + 0.4f, 0.0f };
    struct Pick { float score; uint32_t id; Vec3 at; };
    Pick best[6];
    uint32_t n = 0u;
    const auto offer = [&](float score, uint32_t id, const Vec3& at) {
        uint32_t k = n < 6u ? n++ : 5u;
        if (n == 6u && k == 5u && best[5].score <= score && best[5].id != 0u) return;
        best[k] = { score, id, at };
        for (; k > 0u && best[k].score < best[k - 1u].score; --k) std::swap(best[k], best[k - 1u]);
    };
    for (Pick& p : best) p = { 1e30f, 0u, {} };
    for (uint32_t o = 0u; o < static_cast<uint32_t>(wheels_.size()); ++o) {
        const VehicleEntity& ov = vehicles_[o];
        if (o == vi || ov.is_wreck || ov.hp <= 0.0f || ov.dying_s > 0.0f) continue;
        const uint8_t side = tc_wheel_side(o);
        if (side == team || side == 0u) continue;
        const float d = distance(ov.pos, v.pos), reach = is_aircraft_kind(ov.kind) && !ov.grounded ? 420.0f : (flies ? 420.0f : 260.0f);
        if (d > reach || tc_wheel_pick_gun(vi, seat, WheelNo(o), d, false) == 0xFFu) continue;
        float score = d * (IsArmoured(wheels_[o].spec->armour) ? 0.55f : 0.75f);
        if (WheelNo(o) == s.target) score *= 0.6f;
        if (w.by != kTcNobody && w.since_hurt < 5.0f && tc_wheel_of(w.by) == o) score *= 0.4f;
        offer(score, WheelNo(o), wheels_[o].box.at);
    }
    const float reach = flies ? 190.0f : 115.0f;
    const auto person = [&](uint32_t e, const Vec3& at, float shown) {
        const float d = distance(at, v.pos);
        if (d > reach || d < 3.0f) return;
        float score = d * (shown > 0.0f ? 0.8f : 1.15f);
        if (e == s.target) score *= 0.6f;
        if (e == w.by && w.since_hurt < 6.0f) score *= 0.35f;
        if (e < army_.active_count && army_.gear[e].gadget1 == static_cast<uint8_t>(KitGadgetId::AtLauncher)) score *= 0.7f;
        offer(score, e, at + Vec3{ 0.0f, kTcChestAt[tc_stance_of(e)], 0.0f });
    };
    if (tc_wheel_pick_gun(vi, seat, kTcMe, 60.0f, false) != 0xFFu) {
        const int x0 = grid_.cell_x(v.pos.x - reach), x1 = grid_.cell_x(v.pos.x + reach), z0 = grid_.cell_z(v.pos.z - reach), z1 = grid_.cell_z(v.pos.z + reach);
        for (int cz = z0; cz <= z1; ++cz) {
            for (int cx = x0; cx <= x1; ++cx) {
                for (uint32_t e = grid_.cell_head[static_cast<uint32_t>(cz * SpatialGrid::kGridDim + cx)].load(std::memory_order_relaxed); e != SpatialGrid::kInvalidId; e = grid_.next_soldier[e]) {
                    if (army_.team[e] == team || !tc_is_up(e) || tc_disguised(e)) continue;
                    person(e, tc_feet_of(e), army_.spotted_by(team)[e]);
                }
            }
        }
        if (tc_is_up(me_) && player_.in_vehicle_idx < 0 && tc_team_of(me_) != team && me_ >= army_.active_count && !tc_disguised(me_)) person(me_, player_.pos, player_shown_to(team));
    }
    const uint32_t had = s.target;
    s.target = kTcNobody;
    for (uint32_t k = 0u; k < n; ++k) {
        const Pick& p = best[k];
        if (p.score > 1e29f) break;
        if (pilot) { // only what lies ahead
            const Vec3 to = normalize(p.at - v.pos, { 0.0f, 0.0f, 1.0f });
            if (dot(to, wheel_dir(v.yaw, 0.0f)) < 0.2f) continue;
        }
        if (!tc_wheel_may_turn(vi, seat, p.at) || !can_see(eye, p.at)) continue;
        s.target = p.id;
        if (IsWheelNo(p.id) && next_f01(main_rng_) < 0.35f) tc_mark_wheel(p.id & 0xFFFFu, team, rules_->soldier.spot_active_s);
        break;
    }
    if (s.target != had) s.seen = 0.0f;
}

// Guns at a side of the hull cannot be turned to the other one
bool WarSimulation::Impl::tc_wheel_may_turn(uint32_t vi, uint32_t seat, const Vec3& to) const {
    const TcWheel& w = wheels_[vi];
    const VehicleEntity& v = vehicles_[vi];
    if (seat == 0u || tc_wheel_on_turret(vi, seat) || w.seat[seat].gun >= w.spec->guns.size()) return true;
    const TcWheelGun& g = w.spec->guns[w.seat[seat].gun];
    const float side = w.moved ? w.move.transform_point(g.at).x : g.at.x;
    const bool port = IsAircraft(w.spec->armour) ? w.spec->armour == TcArmour::Transport : IsArmoured(w.spec->armour);
    if (!port || std::fabs(side) < 0.4f * w.box.half.x) return true;
    const float a = wrap_angle(std::atan2(to.x - v.pos.x, to.z - v.pos.z) - v.yaw - (side > 0.0f ? 0.5f * kPi : -0.5f * kPi));
    return std::fabs(a) < deg_to_rad(IsArmoured(w.spec->armour) ? 40.0f : 72.0f);
}

void WarSimulation::Impl::tc_wheel_gunner(uint32_t vi, uint32_t seat, float dt) {
    VehicleEntity& v = vehicles_[vi];
    TcWheel& w = wheels_[vi];
    TcWheelSeatState& s = w.seat[seat];
    const TcTalent t = tc_[s.who].talent;
    // Flares, or smoke
    if (w.locked > 0.0f && w.decoy <= 0.0f && s.since > 1.0f) {
        for (size_t g = 0u; g < w.spec->guns.size(); ++g) {
            const WheelKind kind = w.spec->guns[g].kind;
            if (w.spec->guns[g].seat != seat || (kind != WheelKind::Flares && kind != WheelKind::Smoke) || !tc_wheel_ready(vi, static_cast<uint32_t>(g))) continue;
            if (next_f01(main_rng_) < dt * lerp(0.6f, 2.4f, t.reflex)) tc_wheel_shoot(vi, static_cast<uint32_t>(g), { 0.0f, 0.0f, 1.0f }, 0u);
        }
    }
    if (s.gun >= w.spec->guns.size()) return;
    const bool aircraft = is_aircraft_kind(v.kind), fixed = seat == 0u && aircraft;
    if (aircraft && v.grounded) return;

    s.look -= dt;
    if (s.look <= 0.0f) {
        s.look = 0.3f + 0.2f * next_f01(main_rng_);
        tc_wheel_look(vi, seat);
    }
    const bool armed = !fixed;
    float want_yaw = armed && tc_wheel_on_turret(vi, seat) ? w.seat[0].yaw : v.yaw, want_pitch = 0.0f;
    bool aims = false;
    float dist = 0.0f;
    uint8_t gun = s.gun;
    Vec3 dir{};
    if (s.target != kTcNobody) {
        const bool wheel = IsWheelNo(s.target);
        const uint32_t tv = s.target & 0xFFFFu;
        const bool gone = wheel ? vehicles_[tv].is_wreck || vehicles_[tv].dying_s > 0.0f || tc_wheel_side(tv) == 0u : !tc_is_up(s.target);
        if (gone) {
            s.target = kTcNobody;
            s.seen = 0.0f;
        } else {
            s.seen += dt;
            Vec3 at = wheel ? wheels_[tv].box.at : tc_feet_of(s.target) + Vec3{ 0.0f, kTcChestAt[tc_stance_of(s.target)] * 0.9f, 0.0f };
            const Vec3 vel = wheel ? vehicles_[tv].vel : (s.target == me_ ? player_.vel : Vec3{ army_.vel_x[s.target], 0.0f, army_.vel_z[s.target] });
            dist = distance(at, v.pos);
            const uint8_t pick = tc_wheel_pick_gun(vi, seat, s.target, dist, true);
            if (pick != 0xFFu) gun = pick;
            const TcWheelGun& g = w.spec->guns[gun];
            const Vec3 from = tc_wheel_muzzle(vi, gun);
            const float speed = std::max(30.0f, g.top_speed > 0.0f ? 0.7f * g.top_speed : g.speed), fly = distance(at, from) / speed;
            at += (vel - (aircraft ? v.vel : Vec3{})) * (fly * lerp(0.6f, 1.0f, t.wits));
            at.y += 0.5f * g.gravity * fly * fly;
            if (!wheel && g.blast_radius > 1.0f && g.kind != WheelKind::Bullets) at.y -= 0.9f; // at their feet
            dir = normalize(at - from, wheel_dir(v.yaw, 0.0f));
            want_yaw = std::atan2(dir.x, dir.z);
            want_pitch = std::asin(clamp_val(dir.y, -1.0f, 1.0f));
            aims = pick != 0xFFu;
        }
    }
    if (fixed) { // the whole aircraft is the gun
        if (!aims || s.seen < 0.3f) return;
        const TcWheelGun& g = w.spec->guns[gun];
        const Vec3 nose = v.use_basis ? v.basis_fwd : wheel_dir(v.yaw, v.pitch);
        const float off = rad_to_deg(std::acos(clamp_val(dot(nose, dir), -1.0f, 1.0f)));
        if (g.kind == WheelKind::Missile) {
            const float cone = g.seeker.cone_deg > 0.0f ? g.seeker.cone_deg : 12.0f, reach = g.seeker.range_m > 0.0f ? g.seeker.range_m : 400.0f;
            if (off < cone && dist < reach && IsWheelNo(s.target)) {
                wheels_[s.target & 0xFFFFu].locked = std::max(wheels_[s.target & 0xFFFFu].locked, 0.3f);
                if (s.seen > g.seeker.lock_s + 1.0f && tc_wheel_shoot(vi, gun, nose, s.target)) s.seen = 0.0f;
            }
            return;
        }
        const float most = g.kind == WheelKind::Rockets ? 7.0f : 5.0f;
        if (off > most || dist > 380.0f) return;
        // What the nose is off by, the pilot still brings in: it is the aim of a person at the stick
        const float err = deg_to_rad(lerp(1.7f, 0.5f, t.aim));
        const Vec3 right = cross(Vec3{ 0.0f, 1.0f, 0.0f }, dir);
        tc_wheel_shoot(vi, gun, normalize(dir + right * (bell(main_rng_) * err) + Vec3{ 0.0f, bell(main_rng_) * err, 0.0f }, dir), 0u);
        return;
    }

    // The gun follows
    const TcWheelGun& g = w.spec->guns[gun];
    const bool heavy = IsArmoured(w.spec->armour) && seat == 0u;
    const float turn = deg_to_rad(heavy ? 55.0f : 150.0f) * dt;
    const float dy = wrap_angle(want_yaw + s.off_x - s.yaw), dp = clamp_val(want_pitch + s.off_y, -0.35f, heavy && w.spec->armour != TcArmour::AntiAir ? 0.6f : 1.35f) - s.pitch;
    s.yaw = wrap_angle(s.yaw + clamp_val(dy, -turn, turn));
    s.pitch += clamp_val(dp, -turn, turn);
    if (heavy) {
        v.turret_yaw = s.yaw;
        v.turret_pitch = clamp_val(s.pitch, -0.2f, 1.2f);
    }
    if (!aims) return;
    s.gun = gun;
    if (s.pause > 0.0f) {
        s.pause -= dt;
        return;
    }
    if (s.seen < lerp(1.1f, 0.35f, t.reflex)) return;
    const float ready = g.kind == WheelKind::Bullets ? 0.035f : 0.012f;
    if (std::fabs(dy) > ready || std::fabs(dp) > ready || !tc_wheel_ready(vi, gun)) return;
    const bool big = g.kind != WheelKind::Bullets;
    if (s.burst <= 0.0f) { // a new burst, or shell: how far off the mark
        const float err = deg_to_rad(big ? lerp(0.95f, 0.2f, t.aim) : lerp(1.7f, 0.4f, t.aim)) * (1.0f + 0.03f * std::fabs(w.speed)) * std::max(0.35f, 1.0f - 0.1f * s.seen);
        s.off_x = bell(main_rng_) * err;
        s.off_y = bell(main_rng_) * err * 0.7f;
        s.burst = big ? 0.01f : 0.5f + 1.2f * next_f01(main_rng_);
        const Vec3 eye = tc_wheel_muzzle(vi, gun);
        ShotHit h;
        const Vec3 at = IsWheelNo(s.target) ? wheels_[s.target & 0xFFFFu].box.at : tc_feet_of(s.target) + Vec3{ 0.0f, 1.0f, 0.0f };
        if (tc_ray(w.box.at + Vec3{ 0.0f, w.box.half.y, 0.0f }, eye, h, UINT32_MAX, true) || !can_see(eye, at) ||
            (rule(TcRule::FriendlyFire) && big && !tc_spares_ours(s.who, at, g.blast_radius, main_rng_))) {
            s.pause = 0.35f;
            s.burst = 0.0f;
            s.unseen += 0.35f;
            return;
        }
        s.unseen = 0.0f;
        if (!big) return;
    }
    const Vec3 out = wheel_dir(s.yaw, s.pitch);
    uint32_t lock = 0u;
    if (g.kind == WheelKind::Missile && IsWheelNo(s.target)) lock = s.target;
    if (tc_wheel_shoot(vi, gun, out, lock) && big) s.burst = 0.0f;
    if (big) return;
    s.burst -= dt;
    if (s.burst <= 0.0f) s.pause = 0.25f + 0.5f * next_f01(main_rng_);
}

// ---------------------------------------------------------------------------------------------------------------------
// Crews
// ---------------------------------------------------------------------------------------------------------------------

// A burning one is left, sooner or later; some fight on
void WarSimulation::Impl::tc_wheel_bail(uint32_t vi, float dt) {
    VehicleEntity& v = vehicles_[vi];
    TcWheel& w = wheels_[vi];
    if (!v.disabled || v.hp <= 0.0f) return;
    const bool flies = is_aircraft_kind(v.kind) && !v.grounded;
    if (flies && v.pos.y - tc_floor_at(v.pos) > 6.0f) return; // there is no way out up there
    for (uint32_t k = w.seats; k-- > 0u;) {
        TcWheelSeatState& s = w.seat[k];
        if (s.who == kTcNobody || seat_of(s.who) != nullptr) continue;
        if (s.bails < 0.0f) {
            const bool stays = k == 0u && w.seat[0].target != kTcNobody && next_f01(main_rng_) < 0.35f;
            s.bails = stays ? 14.0f : 1.2f + 5.5f * next_f01(main_rng_);
        }
        s.bails -= dt;
        if (s.bails > 0.0f && v.hp > 0.12f * v.max_hp) continue;
        const uint32_t who = s.who;
        if (tc_wheel_leave(who, false)) ++wheel_book_.bailed;
        else s.bails = 0.5f;
    }
}

// People who have got in or out by the older code, with [E]
void WarSimulation::Impl::tc_wheels_people() {
    for_turns([&] {
        const int32_t in = player_.in_vehicle_idx;
        const uint32_t had = tc_wheel_of(me_);
        const uint32_t now = in >= 0 && in < static_cast<int32_t>(vehicles_.size()) && player_.player_alive ? static_cast<uint32_t>(in) : kNoWheel;
        if (had == now) return;
        if (had != kNoWheel) {
            const uint32_t seat = aboard_[tc_aboard_slot(me_)].seat;
            Vec3 at = player_.pos, beside{};
            const Vec3 vel = player_.vel;
            const bool jumps = player_.airborne_eject;
            if (!jumps && player_.player_alive && tc_wheel_beside(had, seat, beside)) at = beside;
            tc_wheel_leave(me_, true);
            player_.pos = at;
            if (jumps) player_.vel = vel;
            player_.in_vehicle_idx = in;
            tc_wheel_next_driver(had);
        }
        if (now == kNoWheel) return;
        TcWheel& w = wheels_[now];
        const uint8_t side = tc_wheel_side(now);
        if (side != 0u && side != tc_team_of(me_)) { // theirs
            vehicles_[now].player_occupied = false;
            player_.in_vehicle_idx = -1;
            return;
        }
        uint32_t seat = 0u;
        if (w.seat[0].who != kTcNobody) {
            uint32_t free = kNoWheel;
            for (uint32_t k = 1u; k < w.seats && free == kNoWheel; ++k) if (w.seat[k].who == kTcNobody) free = k;
            for (uint32_t k = w.seats; k-- > 1u && free == kNoWheel;) if (seat_of(w.seat[k].who) == nullptr && tc_wheel_leave(w.seat[k].who, false)) free = k; // the last bot gets out
            if (free != kNoWheel && seat_of(w.seat[0].who) == nullptr) tc_wheel_swap(now, 0u, free); // a bot makes room at the wheel
            else if (free != kNoWheel) seat = free;
        }
        if (!tc_wheel_enter(now, seat, me_)) {
            vehicles_[now].player_occupied = false;
            player_.in_vehicle_idx = -1;
            return;
        }
        player_.rides_along = !tc_steers(now, seat);
        if (tc_stands(now)) { // it points where it has pointed before
            player_.yaw = vehicles_[now].turret_yaw;
            player_.pitch = vehicles_[now].turret_pitch;
        }
        if (tc_steers(now, seat)) {
            vehicles_[now].ai_controlled = false;
            if (IsArmoured(w.spec->armour)) { // through the gunner's sight, as TC begins
                player_.vehicle_third_person = false;
                player_.vehicle_cam_mode = 0u;
            }
        } else {
            player_.vehicle_third_person = w.seat[seat].gun >= w.spec->guns.size();
            player_.vehicle_cam_mode = player_.vehicle_third_person ? 2u : 0u;
        }
        wheel_hands_ = TcWheelHands{};
    });
    // Whoever has got in or out of another seat has told the older code that the wheel is theirs, or free
    for (size_t vi = 0u; vi < wheels_.size(); ++vi) if (!vehicles_[vi].is_wreck) vehicles_[vi].player_occupied = seat_of(wheels_[vi].seat[0].who) != nullptr && !tc_stands(static_cast<uint32_t>(vi));
}

// Who gets into what. In TC one can deploy into a vehicle of the base and into one of the squad; the rest walk up to them
void WarSimulation::Impl::tc_wheels_call(float dt) {
    const uint32_t n = bots();
    if (n == 0u) return;
    if (known_life_.size() != n) known_life_.assign(n, 0u);
    std::array<uint32_t, kMaxSides + 1u> aboard{}, all{};
    for (uint32_t i = 0u; i < n; ++i) {
        const uint8_t t = army_.team[i];
        if (t < 1u || t > kMaxSides) continue;
        ++all[t];
        if (army_.alive[i] != 0u && army_.in_vehicle_cabin[i] != 0u) ++aboard[t];
    }
    const auto room = [&](uint8_t t) { return t >= 1u && t <= kMaxSides && static_cast<float>(aboard[t]) < std::max(2.0f, kMostAboard * static_cast<float>(all[t])); };
    const auto fits = [&](uint32_t vi, uint32_t i) {
        const VehicleEntity& v = vehicles_[vi];
        const TcWheel& w = wheels_[vi];
        if (v.is_wreck || v.hp <= 0.0f || v.disabled || v.dying_s > 0.0f || !v.grounded || std::fabs(w.speed) > 1.5f || w.stuck > static_cast<uint8_t>(kHopeless)) return false;
        const uint8_t side = tc_wheel_side(vi);
        return side == 0u || side == army_.team[i];
    };
    const auto free_seat = [&](uint32_t vi) -> uint32_t { // guns before the seats of those who only ride along
        const TcWheel& w = wheels_[vi];
        if (w.seat[0].who == kTcNobody) return 0u;
        for (const bool gun : { true, false }) {
            for (uint32_t k = 1u; k < w.seats; ++k) if (w.seat[k].who == kTcNobody && (w.seat[k].gun != 0xFFu && w.spec->guns[w.seat[k].gun].kind != WheelKind::Painter) == gun) return k;
        }
        return kNoWheel;
    };
    const auto leads = [&](uint32_t vi) { // a boat is of use only where the water leads to a flag that is not theirs
        const VehicleEntity& v = vehicles_[vi];
        if (v.kind != VehicleKind::Boat || wheels_[vi].seat[0].who != kTcNobody) return true;
        for (size_t c = 0u; c < cps_.size() && c < sea_goal_.size(); ++c) {
            if (sea_goal_[c] >= 0 && !cps_[c].def.unable_to_change_team && cps_[c].owner_team != v.team && sea_.Left(sea_goal_[c], v.pos - Vec3{ 0.0f, v.ground_offset_y, 0.0f }) > 60.0f) return true;
        }
        return false;
    };
    // Assault: the flags lie close together, and a jeep that has just brought its crew to one would call them back before it is theirs
    const bool assault = match_config_.mode == GameMode::Conquest && (tc_conquest().no_base[0] || tc_conquest().no_base[1]);
    const auto brought = [&](uint32_t vi) {
        const TcWheel& w = wheels_[vi];
        return assault && w.plan == TcWheelPlan::Holds && w.seat[0].who == kTcNobody && w.plan_s < 25.0f && !IsArmoured(w.spec->armour) &&
               w.flag >= 0 && static_cast<size_t>(w.flag) < cps_.size() && cps_[static_cast<size_t>(w.flag)].owner_team != vehicles_[vi].team;
    };
    const auto wants = [&](uint32_t vi) {
        if (tc_stands(vi) || !leads(vi) || brought(vi)) return false;
        const TcWheel& w = wheels_[vi];
        uint32_t coming = 0u;
        for (const uint32_t c : w.coming) if (c != kTcNobody) ++coming;
        return tc_wheel_crew(vi) + coming < std::min<uint32_t>(crew_wanted(w.spec->armour), w.seats) && (w.plan == TcWheelPlan::Waits || w.seat[0].who == kTcNobody || w.plan == TcWheelPlan::Holds);
    };

    // Those who have just come back
    for (uint32_t i = 0u; i < n; ++i) {
        if (army_.alive[i] == 0u || known_life_[i] == tc_[i].life_no + 1u) continue;
        known_life_[i] = tc_[i].life_no + 1u;
        const uint8_t t = army_.team[i];
        if (!room(t) || army_.in_vehicle_cabin[i] != 0u || tc_on_foot(i)) continue;
        const Vec3 at = tc_feet_of(i);
        uint32_t best = kNoWheel;
        float least = 170.0f;
        for (uint32_t vi = 0u; vi < static_cast<uint32_t>(wheels_.size()); ++vi) {
            const VehicleEntity& v = vehicles_[vi];
            if (!fits(vi, i) || !wants(vi) || distance_sq(v.pos, v.spawn_pos) > 20.0f * 20.0f) continue;
            if (tc_wheel_side(vi) == 0u && v.team != t) continue;
            float d = distance(v.pos, at) * (0.6f + 0.8f * next_f01(main_rng_));
            if (tc_wheel_side(vi) != 0u) d *= 0.6f;
            if (is_aircraft_kind(v.kind)) d = std::min(d * 0.7f, 90.0f + 160.0f * next_f01(main_rng_)); // one deploys right into it, wherever the base is
            if (d < least) { least = d; best = vi; }
        }
        if (best == kNoWheel) continue;
        const uint32_t seat = free_seat(best);
        if (seat != kNoWheel && tc_wheel_enter(best, seat, i)) ++aboard[t];
    }

    // Those who are close to one and have a long way to go
    for (uint32_t vi = 0u; vi < static_cast<uint32_t>(wheels_.size()); ++vi) {
        TcWheel& w = wheels_[vi];
        const VehicleEntity& v = vehicles_[vi];
        for (uint32_t& c : w.coming) {
            if (c == kTcNobody) continue;
            TcSoldier& s = tc_[c];
            const bool gone = c >= n || army_.alive[c] == 0u || army_.in_vehicle_cabin[c] != 0u || s.heads_s <= 0.0f || !fits(vi, c);
            if (gone) {
                if (c < n) s.heads_for = kTcNobody;
                c = kTcNobody;
                continue;
            }
            s.heads_s -= dt;
            if (distance_sq(tc_feet_of(c), v.pos) > (w.reach + 1.6f) * (w.reach + 1.6f)) continue;
            const uint32_t who = c, seat = free_seat(vi);
            c = kTcNobody;
            s.heads_for = kTcNobody;
            if (seat != kNoWheel) tc_wheel_enter(vi, seat, who);
        }
        const uint8_t calls = w.called <= 0.0f && !v.is_wreck && tc_stands(vi) ? tc_stand_wanted_by(vi) : uint8_t{ 0u };
        if (w.called > 0.0f || v.is_wreck || (!wants(vi) && calls == 0u)) continue;
        w.called = 1.0f + next_f01(main_rng_);
        uint32_t best = kTcNobody;
        float least = calls != 0u ? kStandCalls : 60.0f;
        const int x0 = grid_.cell_x(v.pos.x - least), x1 = grid_.cell_x(v.pos.x + least), z0 = grid_.cell_z(v.pos.z - least), z1 = grid_.cell_z(v.pos.z + least);
        for (int cz = z0; cz <= z1; ++cz) {
            for (int cx = x0; cx <= x1; ++cx) {
                for (uint32_t i = grid_.cell_head[static_cast<uint32_t>(cz * SpatialGrid::kGridDim + cx)].load(std::memory_order_relaxed); i != SpatialGrid::kInvalidId; i = grid_.next_soldier[i]) {
                    if (i >= n || !tc_is_up(i) || !fits(vi, i) || !room(army_.team[i])) continue;
                    if (calls != 0u && (calls & army_.team[i]) == 0u) continue;
                    const TcSoldier& s = tc_[i];
                    if (s.heads_for != kTcNobody || s.scene >= 0 || s.helped != 0u || s.task.t >= 0.0f || s.patient != kTcNobody || army_.own_sight_age[i] < 3.0f || tc_on_foot(i)) continue;
                    if (tc_wheel_side(vi) == 0u && v.team != army_.team[i] && distance_sq(v.pos, v.spawn_pos) < 30.0f * 30.0f && w.home_team != 0 && tc_base_of(v.spawn_pos) == w.home_team) continue; // not out of their base
                    const uint32_t cp = army_.target_cp[i];
                    if (calls == 0u && wheel_spots_.empty() && cp < cps_.size() && distance_sq(cps_[cp].def.pos, v.pos) < 85.0f * 85.0f) continue; // it is not far (Squad Deathmatch has no flags: its BMP-2 is the prize itself)
                    const float d = distance(tc_feet_of(i), v.pos);
                    if (d < least || (d == least && i < best)) { least = d; best = i; }
                }
            }
        }
        if (best == kTcNobody) continue;
        const uint32_t node = nav_.find_nearest_node_3d(v.pos.x, v.pos.y - v.ground_offset_y, v.pos.z, true);
        if (node >= nav_.num_nodes() || std::hypot(nav_.node_x[node] - v.pos.x, nav_.node_z[node] - v.pos.z) > w.reach + 4.0f) continue;
        for (uint32_t& c : w.coming) {
            if (c != kTcNobody) continue;
            c = best;
            tc_[best].heads_for = node;
            tc_[best].heads_s = 6.0f + least / 3.0f;
            break;
        }
    }
}

// The side whose base that is: a place no flag of either side is closer to than one that cannot be taken. 0 = nobody's
int32_t WarSimulation::Impl::tc_base_of(const Vec3& at) const {
    float least = 90.0f * 90.0f;
    int32_t side = 0;
    for (const RuntimeControlPoint& cp : cps_) {
        const float d2 = distance_sq(cp.def.pos, at);
        if (d2 >= least) continue;
        least = d2;
        side = cp.def.unable_to_change_team ? cp.owner_team : 0;
    }
    return side;
}

// ---------------------------------------------------------------------------------------------------------------------
// Those on foot
// ---------------------------------------------------------------------------------------------------------------------

// Whoever stands in front of a moving one jumps aside or is run over; nobody walks through one that stands
void WarSimulation::Impl::tc_wheel_meets_people(uint32_t vi, float dt) {
    const VehicleEntity& v = vehicles_[vi];
    const TcWheel& w = wheels_[vi];
    if (!v.grounded) return;
    const float speed = std::hypot(v.vel.x, v.vel.z), reach = w.reach + 1.0f + speed * 1.4f;
    const Vec3 way = speed > 0.5f ? Vec3{ v.vel.x / speed, 0.0f, v.vel.z / speed } : w.box.z;
    const uint32_t driver = w.seat[0].who;
    const uint8_t team = driver != kTcNobody ? tc_team_of(driver) : 0u;
    run_over_.clear();
    const auto meet = [&](uint32_t i, const Vec3& at) {
        const Vec3 to = at + Vec3{ 0.0f, 0.8f, 0.0f } - w.box.at;
        if (std::fabs(to.y) > w.box.half.y + 1.2f) return;
        const float lx = dot(to, w.box.x), lz = dot(to, w.box.z), ox = w.box.half.x + 0.32f - std::fabs(lx), oz = w.box.half.z + 0.32f - std::fabs(lz);
        const bool bot = i != me_ && seat_of(i) == nullptr;
        if (ox > 0.0f && oz > 0.0f) {
            const bool ahead = dot(to, way) > 0.0f;
            if (speed > w.spec->road_kill_speed && ahead && driver != kTcNobody && team != tc_team_of(i)) {
                run_over_.push_back(i);
                return;
            }
            if (!bot) return; // people have their own way of not walking through things
            // Out by the shorter way, and on along the side they were walking to
            const bool side = ox < oz || speed > 1.0f;
            const float sx = lx >= 0.0f ? 1.0f : -1.0f, sz = lz >= 0.0f ? 1.0f : -1.0f, most = std::max(3.0f, speed) * 1.3f * dt;
            Vec3 by = side ? w.box.x * (sx * std::min(ox, most)) : w.box.z * (sz * std::min(oz, most));
            const Vec3 heads{ std::sin(army_.yaw[i]), 0.0f, std::cos(army_.yaw[i]) }, along = side ? w.box.z : w.box.x;
            by += along * ((dot(heads, along) >= 0.0f ? 1.0f : -1.0f) * 1.6f * dt);
            Vec3 c{ at.x + by.x, at.y + 0.4f, at.z + by.z };
            collider_.ResolveCircleXZ(c, 0.3f, 1.3f);
            army_.pos_x[i] = c.x;
            army_.pos_z[i] = c.z;
            if (terrain_.valid()) army_.pos_y[i] = collider_.SampleSupportHeight(terrain_, c.x, c.z, at.y, 1.2f);
            return;
        }
        if (!bot || speed < 2.0f || tc_[i].flee_s > 0.0f) return;
        const float along = dot(to, way), aside = to.x * way.z - to.z * way.x;
        if (along < 0.0f || along > w.box.half.z + 1.0f + speed * 1.3f || std::fabs(aside) > w.box.half.x + 1.0f) return;
        const float sign = aside >= 0.0f ? 1.0f : -1.0f;
        tc_[i].flee_x = way.z * sign;
        tc_[i].flee_z = -way.x * sign;
        tc_[i].flee_s = 0.45f;
        if (tc_[i].task.t >= 0.0f && tc_[i].task.still) tc_[i].task.t = -1.0f;
    };
    const int x0 = grid_.cell_x(v.pos.x - reach), x1 = grid_.cell_x(v.pos.x + reach), z0 = grid_.cell_z(v.pos.z - reach), z1 = grid_.cell_z(v.pos.z + reach);
    near_wheel_.clear();
    for (int cz = z0; cz <= z1; ++cz) {
        for (int cx = x0; cx <= x1; ++cx) {
            for (uint32_t i = grid_.cell_head[static_cast<uint32_t>(cz * SpatialGrid::kGridDim + cx)].load(std::memory_order_relaxed); i != SpatialGrid::kInvalidId; i = grid_.next_soldier[i]) {
                if (std::fabs(army_.pos_x[i] - v.pos.x) < reach && std::fabs(army_.pos_z[i] - v.pos.z) < reach && tc_is_up(i) && tc_[i].scene < 0) near_wheel_.push_back(i);
            }
        }
    }
    std::sort(near_wheel_.begin(), near_wheel_.end()); // the lists of the grid depend on the threads
    for (const uint32_t i : near_wheel_) meet(i, tc_feet_of(i));
    if (tc_is_up(me_) && player_.in_vehicle_idx < 0 && me_ >= army_.active_count && speed > 0.5f) meet(me_, player_.pos);
    for (const uint32_t i : run_over_) {
        TcHarm h;
        h.target = i;
        h.by = driver;
        h.by_team = team;
        h.damage = 1000.0f;
        h.zone = TcBodyZone::Body;
        h.arm = { TcArmKind::Vehicle, static_cast<uint8_t>(w.no | kRanOver) };
        h.from = v.pos - way * 2.0f;
        h.push = way * std::min(speed, 9.0f) + Vec3{ 0.0f, 1.5f, 0.0f };
        h.blast_radius = 5.0f;
        h.blast_power = clamp_val(speed / 14.0f, 0.4f, 1.0f);
        tc_hurt(h);
        if (!tc_is_up(i)) {
            ++wheel_book_.ran_over;
            tc_score(driver, TcScore::RoadKill);
        }
    }
}

// Whoever has jumped out of an aircraft or a boat can be anywhere: at sea, on a rock, high in the air
bool WarSimulation::Impl::tc_off_the_ways(uint32_t i) const {
    const uint32_t node = army_.nav_node[i];
    if (!own_rules_ || node >= nav_.num_nodes()) return false;
    const float dx = nav_.node_x[node] - army_.pos_x[i], dy = nav_.node_y[node] - army_.pos_y[i], dz = nav_.node_z[node] - army_.pos_z[i];
    return dx * dx + 4.0f * dy * dy + dz * dz > 20.0f * 20.0f;
}

// The nearest step of the ways on foot. Far from all of them looking for it takes long, and there it is done now and then only
uint32_t WarSimulation::Impl::tc_step_near(uint32_t hint, float x, float y, float z) const {
    if (own_rules_ && hint < nav_.num_nodes() && ((sim_tick_ + hint) & 31u) != 0u) {
        const float dx = nav_.node_x[hint] - x, dy = nav_.node_y[hint] - y, dz = nav_.node_z[hint] - z;
        if (dx * dx + 4.0f * dy * dy + dz * dz > 20.0f * 20.0f) return hint;
    }
    return nav_.track_nearest_node_3d(hint, x, y, z);
}

// Those who do not find back to the ways from there give up and come back
void WarSimulation::Impl::tc_find_the_lost(float dt) {
    constexpr uint32_t kTurns = 30u;
    for (uint32_t i = static_cast<uint32_t>(sim_tick_ % kTurns); i < army_.active_count; i += kTurns) {
        TcSoldier& s = tc_[i];
        if (army_.alive[i] == 0u || army_.in_vehicle_cabin[i] != 0u || seat_of(i) != nullptr || !tc_off_the_ways(i)) {
            s.astray_s = 0.0f;
            continue;
        }
        const uint32_t node = army_.nav_node[i];
        const float left = std::hypot(nav_.node_x[node] - army_.pos_x[i], nav_.node_z[node] - army_.pos_z[i]) + std::fabs(nav_.node_y[node] - army_.pos_y[i]);
        if (s.astray_s == 0.0f) s.astray_m = left;
        s.astray_s += dt * static_cast<float>(kTurns);
        if (s.astray_s < 12.0f) continue;
        s.astray_s = 0.0f;
        if (left < s.astray_m - 12.0f) continue; // on the way back
        TcHarm h;
        h.target = h.by = i;
        h.by_team = army_.team[i];
        h.damage = 1000.0f;
        h.arm = { TcArmKind::GaveUp, 0u };
        h.from = tc_feet_of(i);
        ++wheel_book_.lost;
        tc_hurt(h);
    }
}

// Launchers against vehicles: engineers take their time and prefer a side that hurts it more
void WarSimulation::Impl::tc_wheels_hunt(float dt) {
    const uint32_t n = bots();
    if (hunts_.size() != n) hunts_.assign(n, 0u);
    for (uint32_t i = 0u; i < n; ++i) { // those who are taking aim follow it
        if (hunts_[i] == 0u) continue;
        const uint32_t vi = hunts_[i] & 0xFFFFu;
        TcTask& k = tc_[i].task;
        if (k.t < 0.0f || !IsTcLauncher(k.id) || army_.alive[i] == 0u) { hunts_[i] = 0u; continue; }
        k.to = wheels_[vi].box.at;
        const float dx = k.to.x - army_.pos_x[i], dz = k.to.z - army_.pos_z[i];
        k.yaw = std::atan2(dx, dz);
    }
    (void)dt;
    for (uint32_t i = static_cast<uint32_t>(sim_tick_ % 15u); i < n; i += 15u) {
        TcSoldier& s = tc_[i];
        const KitGadgetId id = static_cast<KitGadgetId>(army_.gear[i].gadget1);
        const bool air = id == KitGadgetId::AaMissile, guided = air || id == KitGadgetId::Javelin;
        if ((id != KitGadgetId::AtLauncher && !guided) || !tc_is_up(i) || s.launcher_rounds == 0u || s.launcher_wait > 0.0f || s.task.t >= 0.0f || s.scene >= 0 || s.helped != 0u ||
            army_.swimming[i] != 0u || s.flee_s > 0.0f || tc_stabber(i) != nullptr) continue;
        const uint8_t team = army_.team[i];
        const Vec3 eye = tc_feet_of(i) + Vec3{ 0.0f, kTcEyeAt[0], 0.0f };
        uint32_t best = kNoWheel;
        float least = 1e30f;
        for (uint32_t vi = 0u; vi < static_cast<uint32_t>(wheels_.size()); ++vi) {
            const VehicleEntity& v = vehicles_[vi];
            const uint8_t side = tc_wheel_side(vi);
            if (v.is_wreck || v.hp <= 0.0f || v.dying_s > 0.0f || side == 0u || side == team) continue;
            const bool up = is_aircraft_kind(v.kind) && !v.grounded;
            const float d = distance(wheels_[vi].box.at, eye), most = guided ? 320.0f : (up ? 90.0f : 150.0f);
            if (up != air && (air || length_sq(v.vel) > 20.0f * 20.0f)) continue;
            if (d < 12.0f || d > most) continue;
            const float dx = v.pos.x - eye.x, dz = v.pos.z - eye.z;
            const float ahead = (dx * std::sin(army_.aim_yaw[i]) + dz * std::cos(army_.aim_yaw[i])) / std::max(0.1f, std::hypot(dx, dz));
            if (ahead < -0.2f && wheels_[vi].since_hurt > 3.0f && d > 35.0f) continue; // has not noticed it
            const float score = d * (IsArmoured(wheels_[vi].spec->armour) ? 1.0f : 0.8f) * (v.disabled ? 0.7f : 1.0f);
            if (score < least && can_see(eye, wheels_[vi].box.at)) { least = score; best = vi; }
        }
        if (best == kNoWheel) continue;
        const TcWheel& w = wheels_[best];
        const Vec3 to = w.box.at - eye;
        const float d = length(to);
        const bool front = IsArmoured(w.spec->armour) && dot(normalize(to, { 0.0f, 0.0f, 1.0f }), w.box.z) < -0.75f;
        if (front && d > 30.0f && w.spec->armour == TcArmour::Tank && next_f01(main_rng_) < 0.35f + 0.4f * s.talent.wits) { // it will turn
            s.launcher_wait = 0.8f + next_f01(main_rng_);
            continue;
        }
        if (!tc_begin_task(i, id, 0xFFu, w.box.at, std::atan2(to.x, to.z))) continue;
        const float lock = guided ? std::max(1.0f, GetTcGadgetSpec(id, team).seeker[0].lock_s) : lerp(0.7f, 0.15f, s.talent.reflex);
        s.task.out += lock;
        s.task.over += lock;
        army_.crouched[i] = d > 40.0f ? 1u : 0u;
        army_.fire_cooldown[i] += lock;
        hunts_[i] = WheelNo(best);
        if (guided) wheels_[best].locked = std::max(wheels_[best].locked, lock);
    }
}

// The rocket leaves (tc_finish_task)
void WarSimulation::Impl::tc_hunter_fires(uint32_t i, const TcTask& k) {
    if (i >= hunts_.size() || hunts_[i] == 0u) return;
    const uint32_t vi = hunts_[i] & 0xFFFFu;
    hunts_[i] = 0u;
    TcSoldier& s = tc_[i];
    const VehicleEntity& v = vehicles_[vi];
    if (v.is_wreck || s.launcher_rounds == 0u) return;
    const uint8_t team = army_.team[i];
    const TcGadgetSpec& g = GetTcGadgetSpec(k.id, team);
    const bool guided = k.id != KitGadgetId::AtLauncher;
    const Vec3 eye = tc_feet_of(i) + Vec3{ 0.0f, kTcEyeAt[tc_stance_of(i)], 0.0f };
    const Vec3 mid = wheels_[vi].box.at;
    const float d = distance(mid, eye), fly = guided ? d / std::max(20.0f, g.speed_mps * 0.95f) : g.FlightTo(d);
    const Vec3 at = mid + v.vel * (fly * lerp(0.7f, 1.02f, s.talent.wits)) + Vec3{ 0.0f, 0.5f * g.gravity_mps2 * fly * fly - 0.15f, 0.0f };
    const float err = deg_to_rad(lerp(1.5f, 0.3f, s.talent.aim)) * (1.0f + s.suppression);
    const Vec3 line = normalize(at - eye, { 0.0f, 0.0f, 1.0f }), right = normalize(Vec3{ line.z, 0.0f, -line.x }, { 1.0f, 0.0f, 0.0f });
    const Vec3 dir = normalize(line + right * (bell(main_rng_) * err) + Vec3{ 0.0f, bell(main_rng_) * err, 0.0f }, line);
    ShotHit h;
    if (tc_ray(eye, eye + dir * std::min(9.0f, d * 0.6f), h, UINT32_MAX, true) || !tc_line_is_free(i, eye, mid - eye) || projectiles_.size() >= kMaxTracers) {
        s.launcher_wait = 1.0f;
        return;
    }
    --s.launcher_rounds;
    s.launcher_wait = std::max(1.5f, g.reload_s) + 1.5f * next_f01(main_rng_);
    ActiveProjectile p;
    p.pos = p.prev_pos = p.launch_origin = eye + dir * 0.45f;
    p.vel = dir * g.LeavesWith();
    p.color = tracer_color_for(team, 2u);
    p.thickness = kBotWeapons[2].tracer_thickness;
    p.intensity = kBotWeapons[2].tracer_intensity;
    p.team = team;
    p.weapon_type = 2u;
    p.owner_is_player = 0u;
    p.alive = 1u;
    p.owner_soldier_id = i;
    p.draw_tracer = 1u;
    tc_load_round(p, { TcArmKind::Gadget, static_cast<uint8_t>(k.id) }, nullptr);
    p.tc.report = 1u;
    if (guided) {
        const TcEngineSpec& e = g.engine[0];
        p.tc.target = WheelNo(vi);
        p.tc.aim = dir;
        if (e.leaves_mps > 0.0f) p.vel = dir * e.leaves_mps;
        if (e.blast_damage > 0.0f) { p.tc.blast_damage = e.blast_damage; p.tc.blast_impulse = e.blast_impulse; }
        if (e.direct_damage > 0.0f) p.start_damage = p.end_damage = p.damage = e.direct_damage;
        p.gravity = 0.0f;
        p.homing_target_veh_id = v.id;
        wheels_[vi].locked = 4.0f;
    }
    tc_report_shot(p);
    projectiles_.push_back(p);
    ++wheel_book_.rockets;
    s.hushed = false;
    army_.muzzle_timer[i] = 0.12f;
    army_.combat_ready_timer[i] = 2.2f;
    if (distance_sq(eye, ears_near(eye)) < 280.0f * 280.0f) {
        AudioEvent ae;
        ae.type = SoundEventType::RocketLaunch;
        ae.pos = p.pos;
        ae.volume = 0.96f;
        ae.pitch = 0.95f + next_f01(main_rng_) * 0.1f;
        ae.team = team;
        ae.max_dist = 400.0f;
        ae.gadget_id = static_cast<uint8_t>(k.id);
        frame_audio_.push_back(std::move(ae));
    }
}

// Engineers put a damaged one right again, and lay mines where the others drive
void WarSimulation::Impl::tc_wheels_mend(float dt) {
    const uint32_t n = bots();
    if (mends_.size() != n) mends_.assign(n, kNoWheel);
    const TcWheelData& all = assets::TcWheels();
    const float a_second = std::max(1.0f, GetTcGadgetSpec(KitGadgetId::RepairTorch).per_second) * all.torch_mends;
    for (uint32_t i = 0u; i < n; ++i) {
        TcSoldier& s = tc_[i];
        const BotGear& gear = army_.gear[i];
        const bool torch = gear.gadget1 == static_cast<uint8_t>(KitGadgetId::RepairTorch) || gear.gadget2 == static_cast<uint8_t>(KitGadgetId::RepairTorch);
        if (mends_[i] != kNoWheel) {
            const uint32_t vi = mends_[i];
            VehicleEntity& v = vehicles_[vi];
            TcWheel& w = wheels_[vi];
            TcTask& k = s.task;
            const Vec3 at = tc_feet_of(i);
            const bool on = k.t >= 0.0f && k.id == KitGadgetId::RepairTorch;
            const bool close = std::hypot(at.x - w.box.at.x, at.z - w.box.at.z) < w.reach + 1.4f;
            if (!tc_is_up(i) || !on || !close || v.is_wreck || v.hp <= 0.0f || v.hp >= v.max_hp || army_.own_sight_age[i] < 0.4f || std::fabs(w.speed) > 1.0f) {
                if (on) k.t = std::max(k.t, k.out);
                mends_[i] = kNoWheel;
                continue;
            }
            k.t = std::min(k.t, k.out - 0.05f); // goes on for as long as it takes
            if (k.t < k.begins) continue;
            if ((sim_tick_ + i) % 13u == 0u) tc_gadget_sound("repair_torch_mends", at + Vec3{ 0.0f, 1.1f, 0.0f }, KitGadgetId::RepairTorch, 0.72f, i);
            const float more = std::min(a_second * dt, v.max_hp - v.hp);
            v.hp += more;
            v.seen_hp = v.hp;
            v.unhurt_s = std::max(v.unhurt_s, 0.0f);
            w.since_mended = 0.0f;
            w.mended += more;
            wheel_book_.mended += more;
            if (v.hp > w.spec->disabled_at * 1.02f) w.was_disabled = v.disabled = false;
            tc_pay_repair(vi, i);
            continue;
        }
        if (((sim_tick_ + i) & 31u) != 0u || !tc_is_up(i) || s.scene >= 0 || s.helped != 0u || s.task.t >= 0.0f || army_.own_sight_age[i] < 4.0f || tc_stabber(i) != nullptr) continue;
        if (s.led && std::hypot(army_.vel_x[i], army_.vel_z[i]) > 0.5f) continue; // sent somewhere by an AI player: only what is within reach when they stand still
        const Vec3 at = tc_feet_of(i);
        if (torch && s.patient == kTcNobody) {
            uint32_t best = kNoWheel;
            float least = 32.0f;
            for (uint32_t vi = 0u; vi < static_cast<uint32_t>(wheels_.size()); ++vi) {
                const VehicleEntity& v = vehicles_[vi];
                const TcWheel& w = wheels_[vi];
                if (v.is_wreck || v.hp <= 0.0f || v.dying_s > 0.0f || !v.grounded || v.hp > 0.95f * v.max_hp || w.since_hurt < 2.5f || std::fabs(w.speed) > 1.0f || std::fabs(v.pos.y - at.y) > 3.0f) continue;
                const uint8_t side = tc_wheel_side(vi);
                if (side != 0u ? side != army_.team[i] : v.team != army_.team[i]) continue;
                const float d = distance(v.pos, at) * (v.disabled ? 0.5f : 1.0f);
                if (d < least) { least = d; best = vi; }
            }
            if (best != kNoWheel) {
                const TcWheel& w = wheels_[best];
                const float dx = w.box.at.x - at.x, dz = w.box.at.z - at.z;
                if (std::hypot(dx, dz) < w.reach + 1.0f) {
                    if (tc_begin_task(i, KitGadgetId::RepairTorch, 0xFFu, w.box.at, std::atan2(dx, dz))) {
                        mends_[i] = best;
                        s.heads_for = kTcNobody;
                    }
                } else if (s.heads_for == kTcNobody && !s.led) {
                    const uint32_t node = nav_.find_nearest_node_3d(w.box.at.x, vehicles_[best].pos.y, w.box.at.z, true);
                    if (node < nav_.num_nodes()) { s.heads_for = node; s.heads_s = 8.0f; }
                }
                continue;
            }
        }
        if (s.heads_for != kTcNobody && s.heads_s > 0.0f) { // somewhere it was going to
            const bool called = std::any_of(wheels_.begin(), wheels_.end(), [&](const TcWheel& w) { return std::find(w.coming.begin(), w.coming.end(), i) != w.coming.end(); });
            if (!called) {
                s.heads_s -= 32.0f * dt;
                if (s.heads_s <= 0.0f) s.heads_for = kTcNobody;
            }
        }
        for (uint8_t slot = 0u; slot < 2u; ++slot) {
            if ((slot == 0u ? gear.gadget1 : gear.gadget2) != static_cast<uint8_t>(KitGadgetId::AtMine) || s.gadget_left[slot] == 0u || s.gadget_wait > 0.0f || roads_.Empty()) continue;
            const uint32_t cp = army_.target_cp[i];
            const bool worth = cp < cps_.size() && distance_sq(cps_[cp].def.pos, at) < 90.0f * 90.0f && tc_base_of(at) == 0;
            if (!worth || !roads_.Open(at) || next_f01(main_rng_) > 0.3f) continue;
            const uint8_t team = army_.team[i];
            const bool there = std::any_of(tc_things_.begin(), tc_things_.end(), [&](const TcThing& t) { return t.kind == KitGadgetId::AtMine && t.team == team && distance_sq(t.pos, at) < 7.0f * 7.0f; });
            if (!there && tc_begin_task(i, KitGadgetId::AtMine, slot, at, army_.yaw[i])) {
                s.gadget_wait = 9.0f;
                ++wheel_book_.mines;
            }
        }
    }
}

// Where vehicles are about, engineers take something against them along, and something for their own
void WarSimulation::Impl::tc_wheels_gear(uint32_t i) {
    if (army_.kit_id[i] != static_cast<uint8_t>(KitId::AntiTank)) return;
    const uint8_t team = army_.team[i];
    uint32_t flies = 0u, armour = 0u;
    for (uint32_t vi = 0u; vi < static_cast<uint32_t>(wheels_.size()); ++vi) {
        if (wheels_[vi].home_team == team) continue;
        if (IsAircraft(wheels_[vi].spec->armour)) ++flies;
        else ++armour;
    }
    const uint32_t dice = (i * 2654435761u ^ (static_cast<uint32_t>(army_.deaths[i]) + 1u) * 2246822519u) >> 8u;
    const uint32_t aa = flies == 0u ? 0u : std::min(34u, 10u + 5u * flies);
    KitGadgetId first = KitGadgetId::AtLauncher;
    if (dice % 100u < aa || armour == 0u) first = KitGadgetId::AaMissile;
    else if (dice % 100u >= 88u) first = KitGadgetId::Javelin;
    army_.gear[i].gadget1 = static_cast<uint8_t>(first);
    army_.gear[i].gadget2 = static_cast<uint8_t>((dice / 100u) % 100u < 60u || armour == 0u ? KitGadgetId::RepairTorch : KitGadgetId::AtMine);
}

// Whether an enemy vehicle drives over a mine
bool WarSimulation::Impl::tc_on_the_mine(const TcThing& t, const TcGadgetSpec& spec) const {
    const float r = spec.vehicle_trigger_radius_m > 0.0f ? spec.vehicle_trigger_radius_m : 1.0f;
    for (uint32_t vi = 0u; vi < static_cast<uint32_t>(wheels_.size()); ++vi) {
        const VehicleEntity& v = vehicles_[vi];
        const TcWheel& w = wheels_[vi];
        if (v.is_wreck || !v.grounded || std::hypot(v.vel.x, v.vel.z) < w.spec->mine_speed) continue;
        const uint8_t side = tc_wheel_side(vi);
        if (side == 0u || side == t.team) continue;
        const Vec3 to = t.pos - w.box.at;
        if (std::fabs(dot(to, w.box.x)) < w.box.half.x + r * 0.5f && std::fabs(dot(to, w.box.z)) < w.box.half.z + r * 0.5f && std::fabs(to.y) < w.box.half.y + 1.2f) return true;
    }
    return false;
}

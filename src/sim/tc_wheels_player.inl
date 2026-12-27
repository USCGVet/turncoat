// A person in a vehicle of tc_wheels.inl: seats, weapons, locks and the display. The older code still steers it
// (player_and_vehicles.cpp) and leaves everything with a trigger to this file.

namespace {

constexpr float kEnterFrom = 1.9f;          // m from the hull, for [E]
constexpr float kEnterLooking = 3.6f;       // and with the eyes on it
constexpr float kSeatZoom = 2.2f;           // of a gun that has no second weapon beside it
constexpr float kPilotEjects = 8.0f;        // an aircraft above that is left with a parachute

bool is_trigger(WheelKind k) { return k == WheelKind::Bullets || k == WheelKind::Shell || k == WheelKind::Rockets || k == WheelKind::Missile; }

} // namespace

// The weapons of a seat that have a trigger, in the order of the keys
uint32_t WarSimulation::Impl::tc_seat_guns(uint32_t vi, uint32_t seat, std::array<uint8_t, 6>& out) const {
    const TcWheelSpec& spec = *wheels_[vi].spec;
    uint32_t n = 0u;
    for (size_t g = 0u; g < spec.guns.size() && n < out.size(); ++g) if (spec.guns[g].seat == seat && is_trigger(spec.guns[g].kind)) out[n++] = static_cast<uint8_t>(g);
    return n;
}

// The vehicle [E] opens for whoever stands here, -1 = none
int32_t WarSimulation::Impl::tc_wheel_ahead() const {
    if (wheels_.empty() || !tc_is_up(me_) || player_.in_vehicle_idx >= 0) return -1;
    const uint8_t team = tc_team_of(me_);
    const Vec3 body = player_.pos + Vec3{ 0.0f, 0.9f, 0.0f }, look = wheel_dir(player_.yaw, player_.pitch), eye = player_.pos + Vec3{ 0.0f, player_.eye_height, 0.0f };
    int32_t best = -1;
    float least = 1e9f;
    for (uint32_t vi = 0u; vi < static_cast<uint32_t>(wheels_.size()); ++vi) {
        const VehicleEntity& v = vehicles_[vi];
        const TcWheel& w = wheels_[vi];
        if (v.is_wreck || v.hp <= 0.0f || v.dying_s > 0.0f || distance_sq(w.box.at, body) > (w.reach + kEnterLooking) * (w.reach + kEnterLooking)) continue;
        const uint8_t side = tc_wheel_side(vi);
        if (side != 0u && side != team) continue;
        bool room = false; // free, or a bot that makes room
        for (uint32_t k = 0u; k < w.seats && !room; ++k) room = w.seat[k].who == kTcNobody || (k > 0u && seat_of(w.seat[k].who) == nullptr);
        if (!room) continue;
        const Vec3 to = body - w.box.at;
        const Vec3 in{ dot(to, w.box.x), dot(to, w.box.y), dot(to, w.box.z) };
        const Vec3 out{ std::max(0.0f, std::fabs(in.x) - w.box.half.x), std::max(0.0f, std::fabs(in.y) - w.box.half.y), std::max(0.0f, std::fabs(in.z) - w.box.half.z) };
        const float d = length(out);
        float t = 1.0f;
        Vec3 normal{};
        const bool looks = tc_ray_wheels(eye, eye + look * (kEnterLooking + 1.5f), kNoWheel, t, normal) == vi;
        if (d > (looks ? kEnterLooking : kEnterFrom)) continue;
        const float score = d - (looks ? 3.0f : 0.0f);
        if (score < least) { least = score; best = static_cast<int32_t>(vi); }
    }
    return best;
}

// From one seat to another. A bot in the way takes the one that is left; people stay where they are
bool WarSimulation::Impl::tc_wheel_sits(uint32_t vi, uint32_t to) {
    TcWheel& w = wheels_[vi];
    const uint32_t from = aboard_[tc_aboard_slot(me_)].seat;
    if (to >= w.seats || to == from) return false;
    const uint32_t there = w.seat[to].who;
    if (there != kTcNobody) {
        if (seat_of(there) != nullptr) return false;
        const TcWheelSeatState mine = w.seat[from];
        w.seat[from] = TcWheelSeatState{};
        w.seat[from].gun = mine.gun;
        if (!tc_wheel_swap(vi, to, from)) {
            w.seat[from] = mine;
            return false;
        }
        w.seat[to].who = me_;
        aboard_[tc_aboard_slot(me_)].seat = static_cast<uint8_t>(to);
    } else if (!tc_wheel_swap(vi, from, to)) {
        return false;
    }
    VehicleEntity& v = vehicles_[vi];
    v.player_occupied = seat_of(w.seat[0].who) != nullptr;
    if (to == 0u) {
        v.ai_controlled = false;
    } else if (w.seat[0].who == kTcNobody) { // somebody else drives on
        for (uint32_t k = w.seats; k-- > 1u;) {
            if (w.seat[k].who == kTcNobody || seat_of(w.seat[k].who) != nullptr) continue;
            tc_wheel_swap(vi, k, 0u);
            break;
        }
    }
    const bool turret = tc_wheel_on_turret(vi, to);
    player_.yaw = w.seat[to].yaw = turret || w.spec->armour == TcArmour::Jeep ? v.turret_yaw : v.yaw;
    player_.pitch = 0.0f;
    player_.vehicle_third_person = to == 0u ? !IsArmoured(w.spec->armour) && !is_aircraft_kind(v.kind) : w.seat[to].gun >= w.spec->guns.size(); // a passenger has nothing to see inside
    player_.vehicle_cam_mode = player_.vehicle_third_person ? 2u : 0u;
    wheel_hands_ = TcWheelHands{};
    return true;
}

// Before the older code sees the keys: what it may do with them
void WarSimulation::Impl::tc_wheels_input(PlayerInputState& in, float dt) {
    TcWheelHands& h = wheel_hands_;
    h.fire = h.second = h.counter = false;
    player_.only_vehicle = -1;
    const bool up = tc_is_up(me_) && player_.player_alive && !player_.menu_bg_mode && !player_.free_cam;
    const uint32_t vi = tc_wheel_of(me_);
    if (!up || vi == kNoWheel) {
        player_.rides_along = player_.seat_view = false;
        player_.seat_zoom = 1.0f;
        h = TcWheelHands{};
        if (!up) return;
        if (start_in_ != kNoWheel) { // deployed right into it
            const uint32_t at = start_in_;
            start_in_ = kNoWheel;
            const uint8_t side = at < wheels_.size() ? tc_wheel_side(at) : 0u;
            if (at < wheels_.size() && !vehicles_[at].is_wreck && (side == 0u || side == tc_team_of(me_)) && distance_sq(vehicles_[at].pos, player_.pos) < 13.0f * 13.0f) {
                player_.only_vehicle = static_cast<int32_t>(at);
                in.interact_e = true;
            }
        } else if (in.interact_e && tc_crate_for(me_) < 0 && tc_own_thing_ahead() == nullptr) {
            player_.only_vehicle = tc_wheel_ahead();
        }
        return;
    }

    TcWheel& w = wheels_[vi];
    if (in.seat_select > 0) tc_wheel_sits(vi, static_cast<uint32_t>(in.seat_select - 1));
    const uint32_t seat = aboard_[tc_aboard_slot(me_)].seat;
    TcWheelSeatState& s = w.seat[seat];
    std::array<uint8_t, 6> guns{};
    const int32_t n = static_cast<int32_t>(tc_seat_guns(vi, seat, guns));
    int32_t now = 0;
    for (int32_t k = 0; k < n; ++k) if (guns[static_cast<size_t>(k)] == s.gun) now = k;
    if (n > 0) {
        const int32_t key = in.equip_slot > 0 ? in.equip_slot : in.weapon_slot;
        int32_t next = now;
        if (key >= 1 && key <= n) next = key - 1;
        else if (in.scroll_slot_delta != 0) next = (now + (in.scroll_slot_delta > 0 ? 1 : n - 1)) % n;
        else if (in.toggle_ordnance_v) next = (now + 1) % n;
        if (next != now) h.since = 0.0f;
        now = next;
        s.gun = guns[static_cast<size_t>(now)];
    }
    h.since += dt;
    h.other = n > 1 ? guns[static_cast<size_t>((now + 1) % n)] : 0xFFu;
    h.fire = in.fire && n > 0;
    h.second = in.alt_fire && n > 1;
    h.counter = in.deploy_flares_x;
    const bool closer = in.alt_fire && n == 1 && !(seat == 0u && is_aircraft_kind(vehicles_[vi].kind));
    h.zoom01 = saturate(h.zoom01 + (closer ? dt : -dt) / 0.15f);
    player_.seat_zoom = lerp(1.0f, kSeatZoom, h.zoom01);
    in.mouse_dx /= player_.seat_zoom;
    in.mouse_dy /= player_.seat_zoom;
    player_.rides_along = !tc_steers(vi, seat);
    if (player_.rides_along) {
        if (in.toggle_veh_cam_c) player_.vehicle_third_person = !player_.vehicle_third_person;
        player_.vehicle_cam_mode = player_.vehicle_third_person ? 2u : 0u;
        in.toggle_veh_cam_c = false;
    }
    in.fire = in.alt_fire = in.deploy_flares_x = in.toggle_ordnance_v = in.reload = in.throw_grenade_g = false;
    in.use_gadget_1 = in.use_gadget_2 = in.detonate_c4 = in.toggle_laser = false;
    in.seat_select = in.equip_slot = in.weapon_slot = 0;
    in.scroll_slot_delta = 0;
}

// Where the player's gun of that seat points, and from where
void WarSimulation::Impl::tc_wheel_sight(uint32_t vi, uint32_t seat, uint32_t gun, Vec3& from, Vec3& dir) const {
    const VehicleEntity& v = vehicles_[vi];
    from = gun < wheels_[vi].spec->guns.size() ? tc_wheel_muzzle(vi, gun) : tc_wheel_seat_at(vi, seat);
    if (seat == 0u && is_aircraft_kind(v.kind)) dir = v.use_basis ? v.basis_fwd : v.compute_transform().forward_axis();
    else if (seat == 0u && IsArmoured(wheels_[vi].spec->armour)) dir = wheel_dir(v.turret_yaw, v.turret_pitch);
    else dir = wheel_dir(player_.yaw, player_.pitch);
    dir = normalize(dir, wheel_dir(v.yaw, 0.0f));
}

// One side sees where it is, on the map and in the world
void WarSimulation::Impl::tc_mark_wheel(uint32_t vi, uint8_t for_team, float seconds) {
    VehicleEntity& v = vehicles_[vi];
    float& left = for_team == 1u ? v.spotted_by_t1_timer : v.spotted_by_t2_timer;
    if (left <= 1.0f && seconds > 1.0f) (for_team == 1u ? v.spotted_age_t1 : v.spotted_age_t2) = 0.0f;
    left = std::max(left, seconds);
}

// Those of the other side in front of a person's cross, as tc_spot has it for soldiers
bool WarSimulation::Impl::tc_spot_wheels(const Vec3& eye, const Vec3& fwd, float half, bool pressed) {
    const TcSoldierRules& r = rules_->soldier;
    const uint8_t team = tc_team_of(me_);
    bool any = false;
    for (uint32_t vi = 0u; vi < static_cast<uint32_t>(wheels_.size()); ++vi) {
        const TcWheel& w = wheels_[vi];
        const uint8_t side = tc_wheel_side(vi);
        if (side == 0u || side == team || vehicles_[vi].is_wreck) continue;
        const Vec3 to = w.box.at - eye;
        const float along = dot(to, fwd);
        if (along < 0.6f || along > r.spot_range) continue;
        const float off = std::atan2(length(to - fwd * along), along) - std::atan2(0.7f * w.reach, along);
        if (off > (pressed ? half : 0.0f) || !can_see(eye, w.box.at + w.box.y * (0.8f * w.box.half.y))) continue;
        tc_mark_wheel(vi, team, pressed ? r.spot_active_s : 1.0f + r.spot_passive_s);
        vehicles_[vi].spotted_by_player = true;
        any = true;
    }
    return any;
}

// Nobody walks through one. Out by the shorter way, or on to its roof for whoever comes from above
void WarSimulation::Impl::tc_wheels_block() {
    if (!tc_is_up(me_) || player_.in_vehicle_idx >= 0 || player_.menu_bg_mode || player_.free_cam) return;
    for (uint32_t vi = 0u; vi < static_cast<uint32_t>(wheels_.size()); ++vi) {
        const TcWheel& w = wheels_[vi];
        if (vehicles_[vi].is_wreck && vehicles_[vi].broke_up) continue;
        const Vec3 mid = player_.pos + Vec3{ 0.0f, 0.9f, 0.0f }, to = mid - w.box.at;
        if (length_sq(to) > (w.reach + 1.5f) * (w.reach + 1.5f)) continue;
        const float lx = dot(to, w.box.x), lz = dot(to, w.box.z), ox = w.box.half.x + 0.33f - std::fabs(lx), oz = w.box.half.z + 0.33f - std::fabs(lz);
        const float roof = w.box.at.y + w.box.half.y, floor = w.box.at.y - w.box.half.y;
        if (ox <= 0.0f || oz <= 0.0f || player_.pos.y > roof - 0.05f || player_.pos.y + 1.7f < floor) continue;
        if (player_.pos.y > roof - 0.5f && player_.vel.y <= 0.0f) {
            player_.pos.y = roof;
            player_.vel.y = 0.0f;
            player_.grounded = true;
            continue;
        }
        const Vec3 by = ox < oz ? w.box.x * (lx >= 0.0f ? ox : -ox) : w.box.z * (lz >= 0.0f ? oz : -oz);
        Vec3 c{ player_.pos.x + by.x, player_.pos.y + 0.4f, player_.pos.z + by.z };
        collider_.ResolveCircleXZ(c, 0.3f, 1.3f);
        player_.pos.x = c.x;
        player_.pos.z = c.z;
    }
}

// After the vehicle has moved: aims, locks on and fires
void WarSimulation::Impl::tc_wheels_hands(float dt) {
    TcWheelHands& h = wheel_hands_;
    tc_wheels_block();
    if (!rule(TcRule::VehicleCam)) {
        player_.vehicle_third_person = false;
        if (player_.vehicle_cam_mode >= 2u) player_.vehicle_cam_mode = 0u;
    }
    player_.nearest_vehicle_idx = tc_wheel_ahead();
    const uint32_t vi = tc_wheel_of(me_);
    if (vi == kNoWheel || !tc_is_up(me_) || player_.in_vehicle_idx != static_cast<int32_t>(vi)) {
        player_.seat_view = false;
        return;
    }
    VehicleEntity& v = vehicles_[vi];
    TcWheel& w = wheels_[vi];
    const uint32_t seat = aboard_[tc_aboard_slot(me_)].seat;
    TcWheelSeatState& s = w.seat[seat];
    const bool steers = tc_steers(vi, seat);
    if (steers) {
        w.speed = v.vel.x * std::sin(v.yaw) + v.vel.z * std::cos(v.yaw);
    } else {
        player_.pos = tc_stands(vi) ? tc_behind_stand(vi) : v.pos;
        player_.vel = v.vel;
    }
    if (tc_stands(vi)) player_.pitch = clamp_val(player_.pitch, -deg_to_rad(w.spec->tilts), deg_to_rad(w.spec->tilts));
    const bool has = s.gun < w.spec->guns.size();
    Vec3 from{}, dir{};
    tc_wheel_sight(vi, seat, has ? s.gun : UINT32_MAX, from, dir);
    s.yaw = std::atan2(dir.x, dir.z);
    s.pitch = std::asin(clamp_val(dir.y, -1.0f, 1.0f));
    if (seat != 0u && has && w.spec->armour == TcArmour::Jeep) { // the gun on its roof
        v.turret_yaw = player_.yaw;
        v.turret_pitch = clamp_val(player_.pitch, -0.22f, 0.5f);
    }
    if (seat == 0u && w.spec->armour == TcArmour::Jeep) { // with another person at that gun it is not the driver's eyes it follows
        for (uint32_t k = 1u; k < w.seats; ++k) {
            if (w.seat[k].gun >= w.spec->guns.size() || seat_of(w.seat[k].who) == nullptr) continue;
            v.turret_yaw = w.seat[k].yaw;
            v.turret_pitch = clamp_val(w.seat[k].pitch, -0.22f, 0.5f);
        }
    }
    if (tc_stands(vi)) {
        v.turret_yaw = player_.yaw;
        v.turret_pitch = player_.pitch;
        from = tc_wheel_muzzle(vi, has ? s.gun : 0u);
    }
    // Through the sight of the gun, or from the seat
    player_.seat_view = !steers && !player_.vehicle_third_person;
    player_.seat_lift = v.kind == VehicleKind::Jet ? w.box.y * 0.22f : Vec3{};
    if (player_.seat_view) {
        const Vec3 flat = wheel_dir(player_.yaw, 0.0f);
        player_.seat_eye = !has ? tc_wheel_seat_at(vi, seat) + Vec3{ 0.0f, 0.62f, 0.0f }
                         : is_aircraft_kind(v.kind) ? from + dir * 0.5f : from + Vec3{ 0.0f, 0.34f, 0.0f } - flat * 0.9f; // below the nose, or behind the gun
        if (has) { // both on to the same point
            const Vec3 look = wheel_dir(player_.yaw, player_.pitch), out = player_.seat_eye + look * 400.0f;
            ShotHit hit;
            const Vec3 at = tc_ray(player_.seat_eye + look * 1.5f, out, hit, UINT32_MAX, true) ? hit.pos : out;
            if (distance_sq(at, from) > 36.0f) dir = normalize(at - from, dir);
        }
    }

    // What a missile could follow
    uint32_t seeks = 0xFFu;
    for (const uint32_t g : { static_cast<uint32_t>(has ? s.gun : 0xFFu), static_cast<uint32_t>(h.other) }) {
        if (seeks == 0xFFu && g < w.spec->guns.size() && w.spec->guns[g].kind == WheelKind::Missile) seeks = g;
    }
    tc_wheel_locks(vi, seeks, dir, dt);

    // One without a target goes where its gunner looks
    const Vec3 eye = player_.seat_view ? player_.seat_eye : from, look = player_.seat_view ? wheel_dir(player_.yaw, player_.pitch) : dir;
    for (ActiveProjectile& p : projectiles_) {
        if (p.alive == 0u || (p.owner_is_player != 0u ? kTcMe : p.owner_soldier_id) != me_ || p.tc.arm.kind != TcArmKind::Vehicle || p.tc.off != vi + 1u || p.tc.target != 0u || p.tc.wheel_gun >= w.spec->guns.size()) continue;
        const TcWheelGun& g = w.spec->guns[p.tc.wheel_gun];
        if (g.kind != WheelKind::Missile || g.seat != seat || g.seeker.by == TcSeekerSpec::By::Heat || g.seeker.by == TcSeekerSpec::By::Radar) continue;
        const float was = std::max(1.0f, length(p.vel)), top = std::max(g.speed, g.top_speed), now = std::min(std::max(was, top), was + g.push * dt);
        const Vec3 is = p.vel / was, want = normalize(eye + look * std::max(20.0f, dot(p.pos - eye, look) + 30.0f) - p.pos, is);
        const float off = std::acos(clamp_val(dot(is, want), -1.0f, 1.0f)), most = deg_to_rad(g.turn_deg_s > 0.0f ? g.turn_deg_s : 90.0f) * dt;
        p.vel = (off <= most ? want : normalize(is * std::sin(off - most) + want * std::sin(most), is)) * now;
    }

    if (tc_nobody_moves() || v.dying_s > 0.0f) return;
    const auto fire = [&](uint32_t g) {
        if (g >= w.spec->guns.size() || !tc_wheel_ready(vi, g)) return;
        const TcWheelGun& gun = w.spec->guns[g];
        Vec3 way = dir;
        uint32_t target = 0u;
        if (gun.kind == WheelKind::Missile) {
            if (h.lock != 0u && h.on_it >= gun.seeker.lock_s) target = h.lock;
            else if (gun.seeker.by == TcSeekerSpec::By::Heat || gun.seeker.by == TcSeekerSpec::By::Radar) return; // nothing to follow
        }
        if (tc_wheel_shoot(vi, g, way, target)) {
            const float kick = gun.kind == WheelKind::Bullets ? 0.0035f : 0.014f;
            v.recoil_cam_pitch = std::min(0.05f, v.recoil_cam_pitch + kick);
        }
    };
    if (h.fire && has) fire(s.gun);
    if (h.second) fire(h.other);
    if (h.counter) {
        for (uint32_t g = 0u; g < static_cast<uint32_t>(w.spec->guns.size()); ++g) {
            const WheelKind kind = w.spec->guns[g].kind;
            if (w.spec->guns[g].seat != seat || (kind != WheelKind::Flares && kind != WheelKind::Smoke) || !tc_wheel_ready(vi, g)) continue;
            tc_wheel_shoot(vi, g, dir, 0u);
            break;
        }
    }
}

// The best one in the sight, by the rules of the seeker (as tc_seek has it for people on foot)
uint32_t WarSimulation::Impl::tc_seek_wheel(const TcSeekerSpec& s, const Vec3& eye, const Vec3& dir, uint8_t team, uint32_t off, uint32_t now, bool& still, float& bad) const {
    uint32_t best = 0u;
    for (uint32_t vi = 0u; vi < static_cast<uint32_t>(wheels_.size()); ++vi) {
        const VehicleEntity& v = vehicles_[vi];
        const TcWheel& w = wheels_[vi];
        if (vi == off || v.is_wreck || v.hp <= 0.0f || v.dying_s > 0.0f || !w.spec->lockable || w.decoy > 0.0f) continue;
        const uint8_t side = tc_wheel_side(vi);
        if (side == team || (side == 0u && !s.takes_empty)) continue;
        const bool air = IsAircraft(w.spec->armour);
        const float gives = s.by == TcSeekerSpec::By::Heat ? w.spec->heat : s.by == TcSeekerSpec::By::Radar ? w.spec->radar
                          : s.by == TcSeekerSpec::By::Laser ? (w.painted > 0.0f ? 1.0f : 0.0f) : 1.0f;
        if (gives <= s.least || (air && v.grounded)) continue;
        const Vec3 to = w.box.at - eye;
        const float d = length(to), aside = rad_to_deg(std::acos(clamp_val(dot(to, dir) / std::max(0.01f, d), -1.0f, 1.0f)));
        if (d > s.range_m || aside > std::max(1.0f, s.cone_deg) + rad_to_deg(std::atan2(0.5f * w.reach, std::max(1.0f, d))) || (s.needs_sight && !can_see(eye, w.box.at + Vec3{ 0.0f, 0.5f * w.box.half.y, 0.0f }))) continue;
        still = still || WheelNo(vi) == now;
        const float b = s.aside_counts * aside / std::max(0.1f, s.cone_deg) + s.away_counts * d / std::max(1.0f, s.range_m);
        if (b >= bad) continue;
        bad = b;
        best = WheelNo(vi);
    }
    return best;
}

void WarSimulation::Impl::tc_wheel_locks(uint32_t vi, uint32_t gun, const Vec3& dir, float dt) {
    TcWheelHands& h = wheel_hands_;
    const TcWheel& w = wheels_[vi];
    if (gun >= w.spec->guns.size() || w.spec->guns[gun].seeker.by == TcSeekerSpec::By::Nothing) {
        h.lock = 0u;
        h.on_it = h.lost = 0.0f;
        return;
    }
    const TcSeekerSpec& s = w.spec->guns[gun].seeker;
    bool still = false;
    float bad = 1e9f;
    const uint32_t best = tc_seek_wheel(s, tc_wheel_muzzle(vi, gun) + dir * 1.5f, dir, tc_team_of(me_), vi, h.lock, still, bad);
    h.lost = still ? 0.0f : h.lost + dt;
    if (h.lock != 0u && h.lost > s.keep_s) h.lock = 0u;
    if (h.lock == 0u) {
        h.lock = best;
        h.on_it = 0.0f;
    } else if (still) {
        h.on_it += dt;
    }
    if (h.lock != 0u) wheels_[h.lock & 0xFFFFu].locked = std::max(wheels_[h.lock & 0xFFFFu].locked, 0.3f);
}

// What their own computer needs to look around by itself: as update_player_and_vehicles and compute_camera_matrices have it
void WarSimulation::Impl::tc_tell_ride(uint32_t vi, TcOwnBody& o) const {
    const VehicleEntity& v = vehicles_[vi];
    const TcWheel& w = wheels_[vi];
    const uint32_t seat = aboard_[tc_aboard_slot(me_)].seat;
    const bool flies = is_aircraft_kind(v.kind), tank = v.kind == VehicleKind::Tank || v.kind == VehicleKind::MobileAA;
    o.rides = true;
    o.feet = v.pos;
    o.look = 1.0f / std::max(1.0f, player_.seat_zoom);
    o.cockpit = seat == 0u && flies && !player_.vehicle_third_person && v.cockpit_mesh_id >= 0;
    o.eyes_in = v.cockpit_cam_offset + Vec3{ 0.0f, length(player_.seat_lift) / std::max(0.01f, v.mesh_scale), 0.0f };
    if (!player_.player_alive || player_.menu_bg_mode || player_.free_cam || (seat == 0u && flies)) return; // a pilot looks where the nose goes
    o.own_eyes = true;
    const bool steers = tc_steers(vi, seat);
    o.range = tc_stands(vi) ? TcLookRange{ -deg_to_rad(w.spec->tilts), deg_to_rad(w.spec->tilts) } : steers && v.dying_s <= 0.0f ? TcLookRange{ -0.45f, 0.65f } : steers ? TcLookRange{ -0.75f, 0.65f } : TcLookRange{ -1.1f, 1.2f };
    if (seat == 0u && !tank && !player_.vehicle_third_person && player_.vehicle_cam_mode == 0u && v.cockpit_mesh_id >= 0) {
        o.range.middle = v.yaw;
        o.range.side = 2.25f;
    }
    if (player_.vehicle_third_person) {
        o.tilt = 0.65f;
        o.swings = true;
        o.pivot = { 0.0f, player_.vehicle_cam_mode == 3u ? 4.8f : 3.4f, 0.0f };
    }
    o.turret_yaw = v.turret_yaw;
    o.turret_pitch = v.turret_pitch;
    if (seat == 0u && tank) {
        o.turret = TcOwnBody::Turret::Follows;
        o.sight = !player_.vehicle_third_person;
        if (o.sight) {
            o.swings = true;
            o.pivot = v.compute_transform().transform_point(v.turret_offset) + Vec3{ 0.0f, 0.92f, 0.0f } + player_.seat_lift - v.pos;
        }
        o.turret_turn = 2.8f;
        o.turret_tilt = 1.8f;
        o.turret_down = -0.12f;
        o.turret_up = 0.42f;
    } else if (w.spec->armour == TcArmour::Jeep && w.seat[seat].gun < w.spec->guns.size()) {
        o.turret = TcOwnBody::Turret::Goes;
        o.turret_down = -0.22f;
        o.turret_up = 0.5f;
    } else if (tc_stands(vi)) {
        o.turret = TcOwnBody::Turret::Goes;
        o.turret_down = -deg_to_rad(w.spec->tilts);
        o.turret_up = deg_to_rad(w.spec->tilts);
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// The display
// ---------------------------------------------------------------------------------------------------------------------

void WarSimulation::Impl::tc_fill_wheel(RenderFrameData& f) const {
    if (wheels_.empty()) return;
    TcMatchHud& m = f.hud.tc;
    m.wheel_kinds.resize(wheels_.size());
    for (size_t k = 0u; k < wheels_.size(); ++k) {
        m.wheel_kinds[k] = static_cast<uint8_t>(vehicles_[k].kind == VehicleKind::Boat ? 1u : static_cast<uint32_t>(wheels_[k].spec->armour));
    }
    const uint32_t vi = tc_wheel_of(me_);
    if (vi == kNoWheel) {
        if (player_.nearest_vehicle_idx >= 0 && m.interact.kind == TcInteractKind::None && tc_is_up(me_)) {
            m.interact.kind = TcInteractKind::EnterVehicle;
            const uint32_t close = static_cast<uint32_t>(player_.nearest_vehicle_idx);
            std::snprintf(m.interact.text, sizeof(m.interact.text), "ENTER %s", tc_wheel_name(wheels_[close].no).c_str());
        }
        return;
    }
    const VehicleEntity& v = vehicles_[vi];
    const TcWheel& w = wheels_[vi];
    const TcWheelHands& h = wheel_hands_;
    const uint32_t seat = aboard_[tc_aboard_slot(me_)].seat;
    const TcWheelSeatState& s = w.seat[seat];
    TcWheelHud& o = m.wheel;
    o.on = true;
    std::snprintf(o.name, sizeof(o.name), "%s", tc_wheel_name(w.no).c_str());
    o.armour = static_cast<uint8_t>(w.spec->armour);
    o.air = is_aircraft_kind(v.kind);
    o.health01 = saturate(v.hp / std::max(1.0f, v.max_hp));
    o.disabled_at = saturate(w.spec->disabled_at / std::max(1.0f, w.spec->health));
    o.disabled = v.disabled;
    o.seat = static_cast<uint8_t>(seat);
    o.third_person = player_.vehicle_third_person;
    for (uint32_t k = 0u; k < w.seats; ++k) {
        TcWheelHud::Seat q;
        const uint32_t who = w.seat[k].who;
        q.role = tc_steers(vi, k) ? 0u : (w.spec->seats[k].role == TcWheelSeat::Role::Gunner || w.seat[k].gun != 0xFFu ? 1u : 2u);
        if (who != kTcNobody) {
            q.who = who == me_ ? 3u : tc_same_squad(who, me_) ? 2u : 1u;
            std::snprintf(q.name, sizeof(q.name), "%s", tc_name_of(who).c_str());
        }
        o.seats.push_back(q);
    }
    std::array<uint8_t, 6> guns{};
    const uint32_t n = tc_seat_guns(vi, seat, guns);
    for (uint32_t k = 0u; k < n; ++k) {
        const TcWheelGun& g = w.spec->guns[guns[k]];
        const TcWheelGunState& st = w.gun[guns[k]];
        TcWheelHud::Gun q;
        q.kind = static_cast<uint8_t>(g.kind);
        q.in_hand = guns[k] == s.gun;
        q.second = guns[k] == h.other;
        q.jammed = st.jammed;
        q.guided = g.seeker.by == TcSeekerSpec::By::Heat || g.seeker.by == TcSeekerSpec::By::Radar;
        q.rounds = g.magazine > 0 ? std::max(0, st.rounds) : -1;
        q.magazine = g.magazine;
        q.heat01 = g.heat > 0.0f ? saturate(st.heat) : -1.0f;
        q.reload01 = st.reload > 0.0f ? 1.0f - saturate(st.reload / std::max(0.1f, g.reload_s)) : -1.0f;
        q.heavy = g.rpm < 700.0f;
        o.guns.push_back(q);
        if (q.in_hand) o.spread_deg = std::max(g.spread_min, st.spread);
    }
    for (uint32_t g = 0u; g < static_cast<uint32_t>(w.spec->guns.size()); ++g) {
        const TcWheelGun& c = w.spec->guns[g];
        if (c.seat != seat || (c.kind != WheelKind::Flares && c.kind != WheelKind::Smoke)) continue;
        o.counter = c.kind == WheelKind::Flares ? 1u : 2u;
        o.counter01 = w.gun[g].reload > 0.0f ? 1.0f - saturate(w.gun[g].reload / std::max(0.1f, c.reload_s)) : 1.0f;
        o.counter_left = std::max(0, w.gun[g].rounds);
        break;
    }
    if (s.gun < w.spec->guns.size()) {
        Vec3 from{}, dir{};
        tc_wheel_sight(vi, seat, s.gun, from, dir);
        const Vec3 out = from + dir * 500.0f;
        ShotHit hit;
        o.aims = true;
        o.aim_at = tc_ray(from + dir * 1.2f, out, hit, UINT32_MAX, true) ? hit.pos : out;
        o.aim_m = distance(o.aim_at, from);
    }
    if (h.lock != 0u && (h.lock & 0xFFFFu) < wheels_.size()) {
        float lock_s = 1.0f;
        for (uint32_t k = 0u; k < n; ++k) if (w.spec->guns[guns[k]].kind == WheelKind::Missile) lock_s = std::max(0.05f, w.spec->guns[guns[k]].seeker.lock_s);
        o.lock01 = saturate(h.on_it / lock_s);
        o.lock_at = wheels_[h.lock & 0xFFFFu].box.at;
    }
    for (const ActiveProjectile& p : projectiles_) if (p.alive != 0u && p.tc.target == WheelNo(vi)) o.warning = 2u;
    if (o.warning == 0u && w.locked > 0.0f) o.warning = 1u;
    o.mended = w.since_mended < 0.6f;
    o.heading = v.yaw;
    o.turret = tc_wheel_on_turret(vi, 0u) || w.spec->armour == TcArmour::Jeep ? wrap_angle(v.turret_yaw - v.yaw) : 0.0f;
    o.speed_kmh = length(v.vel) * 3.6f;
    o.alt_m = std::max(0.0f, v.pos.y - v.ground_offset_y - (terrain_.valid() ? std::max(terrain_.water_height, sample_terrain_exact(terrain_, v.pos.x, v.pos.z)) : 0.0f));
}

// Vehicles one can deploy into: those of the squad with a seat to spare, and what stands ready in the own base
void WarSimulation::Impl::tc_fill_wheel_spawns(const std::function<void(int32_t, const std::string&, const Vec3&, const char*)>& add) const {
    const uint8_t team = tc_team_of(me_);
    uint32_t in_base = 0u;
    for (uint32_t vi = 0u; vi < static_cast<uint32_t>(wheels_.size()); ++vi) {
        if (!tc_may_start_in(vi, team)) continue;
        const bool crewed = tc_wheel_side(vi) != 0u;
        if (!crewed && ++in_base > 8u) continue;
        const char* why_not = vehicles_[vi].disabled ? "DISABLED" : nullptr;
        std::string name = tc_wheel_name(wheels_[vi].no);
        for (char& c : name) c = c >= 'a' && c <= 'z' ? static_cast<char>(c - 32) : c;
        add(static_cast<int32_t>(vi), name, vehicles_[vi].pos, why_not);
    }
}

bool WarSimulation::Impl::tc_may_start_in(uint32_t vi, uint8_t team) const {
    if (vi >= wheels_.size()) return false;
    const VehicleEntity& v = vehicles_[vi];
    const TcWheel& w = wheels_[vi];
    if (v.is_wreck || v.hp <= 0.0f || v.dying_s > 0.0f || tc_stands(vi)) return false;
    const uint8_t side = tc_wheel_side(vi);
    if (side == 0u) {
        const bool at_base = !own_rules_ ? w.home_team == static_cast<int32_t>(team) : w.at_flag >= 0 && cps_[static_cast<size_t>(w.at_flag)].def.unable_to_change_team && cps_[static_cast<size_t>(w.at_flag)].owner_team == static_cast<int32_t>(team);
        return v.team == static_cast<int32_t>(team) && distance_sq(v.pos, v.spawn_pos) < 15.0f * 15.0f && (at_base || tc_base_of(v.spawn_pos) == static_cast<int32_t>(team));
    }
    if (side != team) return false;
    bool mate = false, room = false;
    for (uint32_t k = 0u; k < w.seats; ++k) {
        const uint32_t who = w.seat[k].who;
        if (who == kTcNobody || (k > 0u && seat_of(who) == nullptr && !tc_same_squad(who, me_))) room = true;
        else if (who != me_ && tc_same_squad(who, me_)) mate = true;
    }
    return mate && room;
}

// Whether a vehicle is of this side: by who sits in it, an empty one by whose it is
bool WarSimulation::Impl::tc_wheel_of(uint32_t vi, uint8_t team) const {
    const uint8_t side = tc_wheel_side(vi);
    return side != 0u ? side == team : vehicles_[vi].team == static_cast<int32_t>(team);
}

// Enough of it has been mended to be worth something, more to a squad with somebody inside
void WarSimulation::Impl::tc_pay_repair(uint32_t vi, uint32_t who) {
    TcWheel& w = wheels_[vi];
    if (w.mended < rules_->scoring.repair_step * vehicles_[vi].max_hp) return;
    w.mended = 0.0f;
    const bool squad = std::any_of(w.seat.begin(), w.seat.begin() + w.seats, [&](const auto& s) { return s.who != kTcNobody && s.who != who && tc_same_squad(s.who, who); });
    tc_score(who, squad ? TcScore::RepairSquad : TcScore::Repair);
}

// The repair tool of a person, once per tick of the tool: mends their own side's, cuts through theirs
void WarSimulation::Impl::tc_torch_wheel(uint32_t vi, KitGadgetId with, const Vec3& at, const Vec3& dir) {
    VehicleEntity& v = vehicles_[vi];
    TcWheel& w = wheels_[vi];
    if (v.is_wreck || v.hp <= 0.0f) return;
    const uint8_t team = tc_team_of(me_);
    if (tc_wheel_of(vi, team)) {
        const float more = std::min(assets::TcWheels().torch_mends, v.max_hp - v.hp);
        if (more <= 0.0f) return;
        v.hp += more;
        v.seen_hp = v.hp;
        w.mended += more;
        w.since_mended = 0.0f;
        wheel_book_.mended += more;
        if (v.hp > w.spec->disabled_at * 1.02f) w.was_disabled = v.disabled = false;
        tc_pay_repair(vi, me_);
        return;
    }
    const TcArm tool{ TcArmKind::Gadget, static_cast<uint8_t>(KitGadgetId::RepairTorch) };
    const float damage = GetTcGadgetSpec(KitGadgetId::RepairTorch, team).direct_damage * assets::TcWheels().Factor(tc_arm_material(tool, team, false), w.spec->armour);
    tc_hurt_wheel(vi, damage, me_, team, { TcArmKind::Gadget, static_cast<uint8_t>(with) }, player_.pos, at, dir, 0.0f);
    tc_hit_tick_ = true;
}

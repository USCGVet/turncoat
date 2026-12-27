// Vehicles by TC's rules, on the maps of TC2 (included by tc_metro_audio.cpp): motors and tracks, guns, what flies past, the
// warnings and whatever else is heard inside. Which of TC's sounds belong to which vehicle stands in TC's own files
// (TcWheelSpec, assets/tc_wheels_loader.cpp); how loud they are and how far they carry stands in the sounds.

namespace {

// What the motors are told. Where TC only has a number for it, the comment says what it does
constexpr uint32_t kTurning = TcFieldHash("AngularVelocity"), kRoll = TcFieldHash("Roll"), kContact = TcFieldHash("Contact");
constexpr uint32_t kBoost = TcFieldHash("Boost"), kHealth = TcFieldHash("Health"), kTurretRpm = TcFieldHash("RPM");
constexpr uint32_t kRevs = 2699701210u;         // of the motor, 0..1
constexpr uint32_t kNose = 2089313760u;         // up or down, radians
constexpr uint32_t kGivesUp = 3318533033u;      // share of its health below which the motor no longer pulls
constexpr uint32_t kCloses = 866456998u;        // m/s towards the ear: sets off the roar of what flies past
constexpr uint32_t kAboard = 2268626244u;       // 1: without that roar
constexpr uint32_t kStrain = 2594299519u;       // g
constexpr uint32_t kHarm = 483057589u;          // of a hit, in points of health

constexpr float kMotorsOnLand = 260.0f, kMotorsInAir = 900.0f, kWheelGuns = 900.0f; // metres; beyond them TC's own curves have come down to nothing
constexpr size_t kMostMotors = 10;              // the nearest; aircraft carry further
constexpr size_t kMostFarWheelGuns = 5;
constexpr double kPacketGap = 0.6;              // s; a vehicle nobody has told about for so long is gone
constexpr int32_t kInsideKey = -1, kLockKey = -2;

float eased(float from, float to, float dt, float per_second) { return from + (to - from) * std::min(1.0f, dt * per_second); }

} // namespace

// Which patch each gun of each vehicle fires. Before the first block is mixed: only then the patches can be asked.
void TcMetroAudio::build_wheels() {
    const std::vector<TcWheelSpec>& all = TcWheels().specs;
    wheel_guns_.resize(all.size());
    std::unordered_map<int32_t, bool> on_shot;
    for (size_t v = 0; v < all.size(); ++v) {
        for (const TcWheelGun& g : all[v].guns) {
            WheelGun w;
            w.sound.asset[0] = lib_.Find(g.sound);
            w.sound.period = 60.0f / std::clamp(g.rpm, 30.0f, 1400.0f);
            w.passes = lib_.Find(g.passes);
            w.passes_m = g.passes_m;
            if (const int32_t a = w.sound.asset[0]; a >= 0) {
                const auto [it, fresh] = on_shot.try_emplace(a, false);
                if (fresh) it->second = rt_.Reacts(a, kStartFire, 4.0f, {{kStepping, 1.0f}}) == 0 && rt_.Reacts(a, kStartFire, 0.0f, {{kStepping, 1.0f}, {kFirstPerson, 1.0f}}) == 0;
                w.sound.on_shot[0] = it->second;
            }
            wheel_guns_[v].push_back(w);
        }
    }
}

const TcMetroAudio::WheelGun* TcMetroAudio::wheel_gun(uint8_t vehicle, uint8_t gun) const {
    if (vehicle >= wheel_guns_.size() || gun >= wheel_guns_[vehicle].size()) return nullptr;
    const WheelGun& g = wheel_guns_[vehicle][gun];
    return g.sound.asset[0] >= 0 ? &g : nullptr;
}

// Loads what it will be heard with, once
void TcMetroAudio::prepare_wheel(size_t no) {
    if (no >= wheel_guns_.size() || !prepared_wheels_.insert(static_cast<uint32_t>(no)).second) return;
    const TcWheelSpec& spec = TcWheels().specs[no];
    if (const int32_t a = lib_.Find(spec.engine); a >= 0) store_.Prepare(a, false);
    for (const WheelGun& g : wheel_guns_[no]) if (g.sound.asset[0] >= 0) prepare_gun(&g.sound, false, false);
}

// One round, shell or rocket, or what is thrown out against missiles. From one's own seat the gun is in the ears, otherwise it
// is out there at its muzzle.
void TcMetroAudio::wheel_shot(const RenderFrameData& f, const TcShotEvent& s) {
    const WheelGun* g = wheel_gun(s.under, s.weapon);
    if (!g) return;
    last_wheels_ = now_;
    const TcWheelHud& hud = f.hud.tc.wheel;
    const bool inside = s.by_player && hud.on && !hud.third_person;
    if (!s.by_player && g->passes >= 0) {
        const Vec3 to = sub(ears_, s.pos);
        const float along = dot3(to, s.dir), off2 = dot3(to, to) - along * along;
        if (along > 3.0f && off2 < g->passes_m * g->passes_m) flyby(s, 0u, g->passes);
    }
    const float d = inside ? 0.0f : distance(s.pos);
    if (d > std::min(kWheelGuns, rt_.Range(g->sound.asset[0]))) return;
    const int32_t key = inside ? kInsideKey : s.soldier;
    auto known = wheel_shots_.find(key);
    if (known == wheel_shots_.end()) {
        if (d > kNearGuns && !s.by_player) {
            const auto far_ones = std::count_if(wheel_shots_.begin(), wheel_shots_.end(), [&](const auto& w) { return w.second.far_away && now_ - w.second.last < 0.6; });
            if (static_cast<size_t>(far_ones) >= kMostFarWheelGuns) return;
        }
        prepare_gun(&g->sound, false, false);
        known = wheel_shots_.try_emplace(key).first;
    }
    Gun& gun = known->second;
    gun.distance = d;
    gun.far_away = d > kNearGuns;
    fire(gun, g->sound, false, inside, inside ? ears_ : s.pos, inside ? 0.0f : blocked(s.pos), d / kSound, false);
}

// How it moves, from one frame to the next: the frame only says where it is and how fast
void TcMetroAudio::follow(Motor& m, const VehicleRenderState& v, float dt, double now) {
    if (m.seen < 0.0 || len(sub(v.pos, m.pos)) > 40.0f) {
        m = Motor{ .handle = m.handle, .pos = v.pos, .yaw = v.yaw, .speed = v.speed, .health = v.hp, .turret = v.turret_yaw, .seen = now, .left = m.left };
        return;
    }
    m.seen = now;
    if (dt < 0.0005f) return;
    const auto turned = [](float a, float b) { return std::remainder(a - b, 6.2831853f); };
    const Vec3 way = sub(v.pos, m.pos);
    const Vec3 before = m.vel;
    m.vel = { eased(m.vel.x, way.x / dt, dt, 8.0f), eased(m.vel.y, way.y / dt, dt, 8.0f), eased(m.vel.z, way.z / dt, dt, 8.0f) };
    const Vec3 pull{ (m.vel.x - before.x) / dt, (m.vel.y - before.y) / dt + 9.81f, (m.vel.z - before.z) / dt };
    m.strain = eased(m.strain, len(pull) / 9.81f, dt, 3.0f);
    m.push = eased(m.push, (v.speed - m.speed) / dt, dt, 4.0f);
    m.lost = m.speed - v.speed;
    m.turning = eased(m.turning, turned(v.yaw, m.yaw) / dt, dt, 8.0f);
    m.turret_turns = eased(m.turret_turns, turned(v.turret_yaw, m.turret) / dt, dt, 10.0f);
    m.speed = v.speed;
    m.yaw = v.yaw;
    m.turret = v.turret_yaw;
    m.pos = v.pos;
}

// The motor of one vehicle: TC's patch does the rest once it knows what the vehicle does
void TcMetroAudio::drive(Motor& m, const VehicleRenderState& v, const TcWheelSpec& spec, bool own, bool inside, float dt) {
    const bool air = IsAircraft(spec.armour);
    const bool jet = spec.armour == TcArmour::Jet || spec.armour == TcArmour::AttackJet;
    m.spin = std::clamp(m.spin + (v.team != 0 || v.speed > 8.0f ? dt / 4.0f : -dt / 6.0f), 0.0f, 1.0f);

    // TC's gears end at these speeds. Where a vehicle has one for everything it shifts like any other
    static const std::vector<float> kPlain{ 25.0f, 40.0f, 65.0f, 95.0f };
    const std::vector<float>& gears = spec.gears.size() >= 2u && spec.gears.front() > 5.0f && spec.gears.front() < 120.0f ? spec.gears : kPlain;
    const float kmh = m.speed * 3.6f;
    float throttle = 0.0f, revs = 0.0f;
    if (air) {
        throttle = jet ? (v.turbo_active ? 1.0f : 0.45f + 0.4f * std::min(1.0f, m.speed / 90.0f)) : 0.6f + 0.4f * std::min(1.0f, m.speed / 55.0f);
        revs = m.spin * throttle;
    } else {
        while (m.gear + 1u < gears.size() && kmh > gears[m.gear]) { ++m.gear; m.shifted = now_; }
        while (m.gear > 0u && kmh < 0.8f * gears[m.gear - 1u]) --m.gear;
        const bool goes = m.speed > 0.4f || std::fabs(m.turning) > 0.08f;
        if (goes && now_ - m.shifted > 0.25) throttle = std::clamp(0.3f + 0.4f * kmh / gears.back() + 0.25f * m.push + 0.3f * std::fabs(m.turning), 0.0f, 1.0f);
        revs = 0.18f + 0.82f * std::max(std::min(1.0f, kmh / gears[m.gear]), 0.4f * throttle);
    }
    // TC's patch takes speed that is lost faster than 20 m/s2 for a crash. The brakes of these vehicles are that good
    m.told = m.speed >= m.told || m.lost > 2.5f ? m.speed : std::max(m.speed, m.told - 18.0f * dt);
    m.throttle = eased(m.throttle, throttle, dt, 6.0f);
    m.revs = eased(m.revs, revs, dt, 5.0f);

    const Vec3 at{ v.pos.x, v.pos.y + 1.0f, v.pos.z };
    const float health = std::clamp(v.hp / std::max(1.0f, v.max_hp), 0.0f, 1.0f), gives_up = spec.disabled_at / std::max(1.0f, spec.health);
    if (m.handle == 0u || !rt_.Playing(m.handle)) {
        TcPlay p;
        p.asset = lib_.Find(spec.engine);
        if (p.asset < 0) return;
        p.pos = at;
        p.velocity = m.vel;
        p.occlusion = own ? 0.0f : blocked(at);
        m.looked = now_;
        p.tag = kWorldTag;
        p.params = {{kHealth, health}, {kGivesUp, gives_up}, {kRevs, m.revs}, {kMotorOn, air ? m.spin : 1.0f}, {kContact, 1.0f}, {kInside, inside ? 1.0f : 0.0f}, {kAboard, own ? 1.0f : 0.0f}};
        m.handle = rt_.Start(p);
        if (m.handle == 0u) return;
        ++counts_.motors;
    }
    rt_.Move(m.handle, at, m.vel);
    if (own || now_ - m.looked > 0.25) { // walls do not come and go from one frame to the next, and to look for them so far away takes time
        rt_.SetOcclusion(m.handle, own ? 0.0f : blocked(at));
        m.looked = now_;
    }
    const Vec3 to = sub(ears_, at), rel = sub(m.vel, ears_vel_);
    const float away = len(to);
    const std::pair<uint32_t, float> says[] = {
        {kVelocity, m.told}, {kTurning, std::fabs(m.turning)}, {kThrottle, m.throttle}, {kLoad, std::clamp(0.35f + 0.25f * m.push + 0.3f * m.throttle, 0.0f, 1.0f)},
        {kRevs, m.revs}, {kHealth, health}, {kBoost, v.turbo_active ? 1.0f : 0.0f}, {kInside, inside ? 1.0f : 0.0f}, {kAboard, own ? 1.0f : 0.0f},
        {kRoll, std::asin(std::clamp(v.transform.m[0][1], -1.0f, 1.0f))}, {kNose, std::asin(std::clamp(v.transform.m[2][1], -1.0f, 1.0f))},
        {kCloses, own || away < 0.1f ? 0.0f : dot3(rel, to) / away}, {kMotorOn, air ? m.spin : 1.0f}, {kStrain, m.strain} };
    for (const auto& [what, how_much] : says) rt_.Set(m.handle, what, how_much);
}

void TcMetroAudio::wheels(const RenderFrameData& f, float dt) {
    if (wheel_guns_.empty()) return;
    const std::vector<TcWheelSpec>& all = TcWheels().specs;
    const TcWheelHud& hud = f.hud.tc.wheel;
    struct Heard { float rank; const VehicleRenderState* v; Motor* m; bool own; };
    static thread_local std::vector<Heard> heard;
    heard.clear();
    const VehicleRenderState* mine = nullptr;
    const auto quiet = [&](Motor& m, float fade) { rt_.Kill(m.handle, fade); m.handle = 0u; m.stops = 0.0; };
    for (size_t i = 0; i < f.vehicles.size(); ++i) {
        const VehicleRenderState& v = f.vehicles[i];
        if (v.tc_no < 0 || static_cast<size_t>(v.tc_no) >= all.size()) continue;
        const TcWheelSpec& spec = all[static_cast<size_t>(v.tc_no)];
        const bool own = hud.on && f.hud.in_vehicle_idx == static_cast<int32_t>(i), air = IsAircraft(spec.armour);
        Motor& m = motors_[v.vehicle_id];
        follow(m, v, dt, now_);
        if (own) mine = &v;
        const float d = own ? 0.0f : distance(v.pos);
        if ((v.is_wreck || v.on_fire) && d < 26.0f) loop(TcName("loop/wheel_burns") ^ static_cast<uint32_t>(v.vehicle_id), find("sound/gamesounds/fires/fire_burn_medium"), v.pos, false, 0.4f);
        if (v.is_wreck) { quiet(m, 0.15f); continue; }
        if (v.team != 0) m.left = now_;
        if (now_ - m.left > 1.2 && !(air && v.speed > 8.0f)) { // nobody in it any more: the motor is switched off
            if (m.handle != 0u && m.stops == 0.0) {
                rt_.Stop(m.handle);
                m.stops = now_;
            }
            if (now_ - m.stops > 4.0) quiet(m, 0.5f); // that of a badly damaged one would warn for ever
            m.spin = 0.0f;
            continue;
        }
        if (m.stops != 0.0) quiet(m, 0.1f);
        if (d < kMotorsOnLand * 1.5f) prepare_wheel(static_cast<size_t>(v.tc_no));
        if (d > (air ? kMotorsInAir : kMotorsOnLand)) { quiet(m, 0.5f); continue; }
        heard.push_back({ own ? -1.0f : d * (air ? 0.3f : 1.0f) * (m.handle != 0u ? 0.85f : 1.0f), &v, &m, own });
    }
    std::sort(heard.begin(), heard.end(), [](const Heard& a, const Heard& b) { return a.rank < b.rank; });
    for (size_t i = 0; i < heard.size(); ++i) {
        if (i >= kMostMotors) quiet(*heard[i].m, 0.5f);
        else drive(*heard[i].m, *heard[i].v, all[static_cast<size_t>(heard[i].v->tc_no)], heard[i].own, heard[i].own && !hud.third_person, dt);
    }
    for (auto it = motors_.begin(); it != motors_.end();) {
        if (now_ - it->second.seen < kPacketGap) { ++it; continue; }
        rt_.Kill(it->second.handle, 0.3f);
        it = motors_.erase(it);
    }
    aboard(f, mine);
}

// What only those inside hear
void TcMetroAudio::aboard(const RenderFrameData& f, const VehicleRenderState* v) {
    const TcWheelHud& hud = f.hud.tc.wheel;
    if (!v) {
        wheel_ = -1;
        warned_ = 0.0;
        return;
    }
    const TcWheelSpec& spec = TcWheels().specs[static_cast<size_t>(v->tc_no)];
    Motor& m = motors_[v->vehicle_id];

    // Another seat, another weapon, another camera
    int32_t gun = -1;
    for (size_t k = 0; k < hud.guns.size(); ++k) if (hud.guns[k].in_hand) gun = static_cast<int32_t>(k);
    if (wheel_ != v->vehicle_id || wheel_seat_ != hud.seat) {
        if (hud.seat < spec.seats.size() && !spec.seats[hud.seat].enters.empty()) play_own(find(spec.seats[hud.seat].enters.c_str()));
        m.health = v->hp;
        loading_ = false;
    } else if (gun != wheel_gun_ && gun >= 0 && hud.seat < spec.seats.size()) {
        const std::string& takes = spec.seats[hud.seat].takes[static_cast<size_t>(std::min(gun, 2))];
        if (!takes.empty()) play_own(find(takes.c_str()));
    } else if (hud.third_person != wheel_outside_ && !spec.view.empty()) {
        play_own(find(spec.view.c_str()));
    }
    wheel_ = v->vehicle_id;
    wheel_seat_ = hud.seat;
    wheel_outside_ = hud.third_person;

    // A seat's guns are listed in the order of the file, and so they are on the display
    const WheelGun* held = nullptr;
    const WheelGun* seeks = nullptr;
    for (size_t k = 0, n = 0; k < spec.guns.size(); ++k) {
        if (spec.guns[k].seat != hud.seat || spec.guns[k].kind > TcWheelGun::Kind::Missile) continue; // the rest has a key of its own
        const WheelGun* w = wheel_gun(static_cast<uint8_t>(v->tc_no), static_cast<uint8_t>(k));
        if (static_cast<int32_t>(n++) == gun) held = w;
        if (spec.guns[k].kind == TcWheelGun::Kind::Missile) seeks = w;
    }
    const bool loads = gun >= 0 && hud.guns[static_cast<size_t>(gun)].reload01 >= 0.0f;
    if (loads && !loading_ && gun == wheel_gun_ && held) { // the next belt, shell or rocket
        Gun& g = wheel_shots_[kInsideKey];
        if (hold(g, held->sound, 0, true, ears_, 0.0f)) rt_.Raise(g.handle, kReload, 0.3f);
        g.last = now_;
        g.loads_until = now_ + 9.0;
    }
    loading_ = loads;
    wheel_gun_ = gun;

    // The own seeker, until it is locked on
    if (hud.lock01 > 0.0f && seeks) {
        Gun& g = wheel_shots_[kLockKey];
        const bool begins = g.handle == 0u || !rt_.Playing(g.handle) || locks_ <= 0.0f;
        if (hold(g, seeks->sound, 0, true, ears_, 0.0f)) {
            if (begins) rt_.Raise(g.handle, kLockOn);
            rt_.Set(g.handle, kLockProgress, hud.lock01);
        }
        g.last = now_;
        g.loads_until = now_ + 0.5;
    } else if (locks_ > 0.0f) {
        if (const auto g = wheel_shots_.find(kLockKey); g != wheel_shots_.end()) rt_.Set(g->second.handle, kLockProgress, 0.0f);
    }
    locks_ = hud.lock01;

    // Somebody else's: TC has one tone for as long as they try and another once they have it. How long they need nobody tells
    if (hud.warning == 0u) warned_ = 0.0;
    else if (warned_ == 0.0) warned_ = now_;
    if (hud.warning >= 2u) loop(TcName("loop/missile_comes"), lib_.Find(spec.missile), ears_, true, 0.15f);
    else if (hud.warning == 1u) {
        const bool has_it = now_ - warned_ > 1.5;
        loop(TcName(has_it ? "loop/locked_on" : "loop/locks_on"), lib_.Find(has_it ? spec.locked_on : spec.locks_on), ears_, true, 0.15f);
    }

    // An open turret is turned by hand
    if (!spec.turret.empty() && std::fabs(m.turret_turns) > 0.02f) {
        const uint32_t h = loop(TcName("loop/turret"), lib_.Find(spec.turret), ears_, true, 0.2f);
        rt_.Set(h, kTurretRpm, std::fabs(m.turret_turns) * 9.55f);
    }

    // What hits it is heard in here by how much it hurts, in TC's points
    if (const float harm = (m.health - v->hp) * spec.health / std::max(1.0f, v->max_hp); harm > 2.0f) play_own(lib_.Find(spec.struck), 0.0f, 1.0f, 0u, {{kHarm, harm}});
    m.health = v->hp;
}

void TcMetroAudio::leave_wheels() {
    for (auto& [id, m] : motors_) rt_.Kill(m.handle, 0.1f);
    for (auto& [id, g] : wheel_shots_) rt_.Kill(g.handle, 0.1f);
    motors_.clear();
    wheel_shots_.clear();
    last_wheels_ = -100.0;
    wheel_ = -1;
    locks_ = 0.0f;
    loading_ = false;
}

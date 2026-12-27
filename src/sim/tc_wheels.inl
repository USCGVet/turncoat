// Vehicles by TC's rules on the maps of TC2 (included by war_simulation.cpp): who sits in them, what hurts them and what
// they do to others. Where the bots drive, what they shoot at and how they fight them on foot is in tc_wheels_bots.inl.
// Everything here happens between two ticks or in the order of the projectiles; only tc_ray_wheels and tc_follow_wheel
// are called by the workers.

namespace {

using WheelKind = TcWheelGun::Kind;
constexpr float kFlaresLast = 3.0f;         // s in which no missile finds the vehicle. TC's files leave that to its code
constexpr float kSmokeLasts2 = 8.0f;        // the same for the smoke of a tank
constexpr float kAloneRadius = 15.0f;       // TC: a vehicle further away from its place than this,
constexpr float kAloneFor = 10.0f;          // left alone for so long,
constexpr float kAloneDies = 10.0f;         // is gone after so much more
constexpr float kBackLight = 30.0f, kBackHeavy = 60.0f; // s until a new one stands there, where the map does not say it

// Which of TC's vehicles stands for one that has none of its own
const char* wheel_doc_for(const VehicleEntity& v) {
    std::string n = v.name + " " + v.template_name;
    for (char& c : n) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    const auto has = [&](const char* s) { return n.find(s) != std::string::npos; };
    const bool ru = v.team == 2;
    switch (v.kind) {
    case VehicleKind::Tank:
        if (has("btr")) return "vehicles/xpack01/btr-90/btr90";
        if (has("aav")) return "vehicles/aav-7a1/aav-7a1";
        if (has("bmp") || has("wz551") || has("type")) return "vehicles/bmp2/bmp2";
        if (has("lav") || has("apc") || has("bradley") || has("m2a")) return ru ? "vehicles/bmp2/bmp2" : "vehicles/lav25/lav25";
        return ru ? "vehicles/t90/t90" : "vehicles/m1a2/m1abrams";
    case VehicleKind::MobileAA: return ru ? "vehicles/9k22_tunguska_m/9k22_tunguska_m" : "vehicles/lav25/lav_ad";
    case VehicleKind::Boat: return "vehicles/rhib/rhib";
    case VehicleKind::Heli:
        if (has("ah6") || has("ah-6") || has("little")) return "vehicles/ah6/ah6_littlebird";
        if (has("z11") || has("z-11") || has("scout")) return "vehicles/z11w/z-11w";
        return ru ? "vehicles/mi28/mi28" : "vehicles/ah1z/ah1z";
    case VehicleKind::BlackHawk:
    case VehicleKind::StealthHeli: return ru ? "vehicles/ka-60_kasatka/ka-60_kasatka" : "vehicles/venom/venom";
    case VehicleKind::A10Warthog: return ru ? "vehicles/su-25tm/su-25tm" : "vehicles/a-10_thunderbolt/a10_thunderbolt";
    case VehicleKind::Jet: return has("f35") || has("f-35") ? "vehicles/xpack01/f35/f35b" : ru ? "vehicles/su-35bm-e/su-35bm-e" : "vehicles/f18-f/f18";
    default:
        if (has("buggy") || has("fav") || has("dpv")) return ru ? "vehicles/vdv_buggy/vdv_buggy" : "vehicles/xpack01/dpv/dpv";
        return ru ? "vehicles/gaz-3937_vodnik/gaz-3937_vodnik" : "vehicles/humveearmored/humveearmored";
    }
}

Vec3 wheel_dir(float yaw, float pitch) {
    const float c = std::cos(pitch);
    return { std::sin(yaw) * c, std::sin(pitch), std::cos(yaw) * c };
}

} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// The vehicles of a map
// ---------------------------------------------------------------------------------------------------------------------

// Called instead of init_vehicles_for_level alone: only what the map itself has, all of it empty at its place
void WarSimulation::Impl::tc_wheels_begin(const LoadedLevel& level) {
    wheels_.clear();
    makes_.clear();
    aboard_.clear();
    roads_.Clear();
    sea_.Clear();
    road_goal_.clear();
    sea_goal_.clear();
    crate_goal_.clear();
    wheel_spots_.clear();
    at_stands_.clear();
    mends_.clear(); // numbers of vehicles, by soldier
    hunts_.clear();
    known_life_.clear();
    wheel_book_ = {};
    if (!own_rules_) {
        if (rules_ && rule(TcRule::Vehicles)) tc_wheels_put_up(level);
        return;
    }
    const bool fits = match_config_.mode == GameMode::Conquest || IsRushMode(match_config_.mode); // TC has none in its deathmatches
    if (!fits || !rule(TcRule::Vehicles)) vehicles_.clear();
    std::erase_if(vehicles_, [](const VehicleEntity& v) { return v.template_name.empty(); }); // the player's own cars and whatever was added for the bots
    if (vehicles_.empty()) return;
    const TcWheelData& all = assets::TcWheels();
    if (all.specs.empty()) {
        vehicles_.clear();
        return;
    }
    // What stands at a place depends on who holds the flag it belongs to
    wheels_.resize(vehicles_.size());
    makes_.assign(vehicles_.size(), {});
    std::vector<uint8_t> taken(level.vehicle_spawns.size(), 0u);
    for (size_t i = 0u; i < vehicles_.size(); ++i) {
        VehicleEntity& v = vehicles_[i];
        TcWheel& w = wheels_[i];
        v.id = static_cast<int32_t>(i);
        v.player_occupied = v.ai_controlled = v.ai_air_assault = v.ai_reserved_for_player = false;
        v.crew_count = v.embarked_count = 0u;
        if (is_aircraft_kind(v.kind)) ground_unpiloted_aircraft(v, terrain_, &collider_);
        const VehicleSpawnDef* def = nullptr;
        float least = 80.0f * 80.0f;
        for (size_t k = 0u; k < level.vehicle_spawns.size(); ++k) {
            const VehicleSpawnDef& s = level.vehicle_spawns[k];
            const float dx = s.pos.x - v.spawn_pos.x, dz = s.pos.z - v.spawn_pos.z, d2 = dx * dx + dz * dz;
            if (taken[k] != 0u || s.template_name != v.template_name || d2 >= least) continue;
            least = d2;
            def = &s;
        }
        if (def) taken[static_cast<size_t>(def - level.vehicle_spawns.data())] = 1u;
        const bool heavy = v.kind != VehicleKind::Jeep && v.kind != VehicleKind::Boat;
        w.back_min = def && def->back_min_s > 0.0f ? def->back_min_s : (heavy ? kBackHeavy : kBackLight);
        w.back_max = def && def->back_max_s > 0.0f ? def->back_max_s : w.back_min;
        w.back_min = clamp_val(w.back_min, 10.0f, 180.0f);
        w.back_max = clamp_val(w.back_max, w.back_min, 180.0f);
        for (size_t c = 0u; def && def->of_flag && c < cps_.size(); ++c) {
            if (std::hypot(cps_[c].def.pos.x - def->flag_pos.x, cps_[c].def.pos.z - def->flag_pos.z) < 2.0f) w.at_flag = static_cast<int32_t>(c);
        }
        for (int32_t side = 1; side <= 2; ++side) {
            TcWheelMake& m = makes_[i][static_cast<size_t>(side - 1)];
            const std::string& what = def ? def->for_side[static_cast<size_t>(side - 1)] : v.template_name;
            m.there = !what.empty() && (w.at_flag >= 0 || side == v.team);
            if (!m.there) continue;
            m.entity = v;
            m.entity.team = side;
            if (what != v.template_name || side != v.team) {
                m.entity.template_name = what;
                m.entity.name.clear();
                m.entity.kind = def->kinds[static_cast<size_t>(side - 1)];
                assign_vehicle_mesh(m.entity, level);
                m.entity.spawn_pos.y = m.entity.pos.y = v.spawn_pos.y - v.ground_offset_y + m.entity.ground_offset_y;
            }
            init_vehicle_ammo(m.entity);
            const VehicleDamageDef& d = damage_of(m.entity);
            m.spec = d.from_tc ? all.Find(d.name) : nullptr;
            if (!m.spec) m.spec = all.Find(wheel_doc_for(m.entity));
            if (!m.spec) m.spec = &all.specs.front();
            m.no = static_cast<uint8_t>(m.spec - all.specs.data());
            const int32_t body = m.entity.body_mesh_id;
            m.moved = body >= 0 && static_cast<size_t>(body) < level.meshes.size() && level.meshes[static_cast<size_t>(body)].has_skin_post_transform;
            if (m.moved) m.move = level.meshes[static_cast<size_t>(body)].skin_post_transform;
        }
        tc_wheel_as_new(static_cast<uint32_t>(i), tc_wheel_owner(static_cast<uint32_t>(i)));
    }
    aboard_.assign(static_cast<size_t>(army_.capacity) + 1u, TcAboard{});

    // The streets, and the water for boats
    bool drives = false, sails = false;
    for (const VehicleEntity& v : vehicles_) {
        if (v.kind == VehicleKind::Boat) sails = true;
        else if (!is_aircraft_kind(v.kind)) drives = true;
    }
    const float half_x = terrain_.valid() ? terrain_.world_size_x * 0.47f : 0.0f, half_z = terrain_.valid() ? terrain_.world_size_z * 0.47f : 0.0f;
    const auto on_all = [this](uint32_t n, const std::function<void(uint32_t)>& job) {
        pool_->parallel_for(n, 4u, [&](uint32_t, uint32_t b, uint32_t e) { for (uint32_t k = b; k < e; ++k) job(k); });
    };
    if (drives) roads_.Build(terrain_, collider_, half_x, half_z, 1.9f, 1.0f, false, on_all);
    if (sails) sea_.Build(terrain_, collider_, half_x, half_z, 1.8f, 1.1f, true, on_all);
    for (const RuntimeControlPoint& cp : cps_) {
        road_goal_.push_back(roads_.Empty() ? -1 : roads_.AddGoal(cp.def.pos, 45.0f));
        sea_goal_.push_back(sea_.Empty() ? -1 : sea_.AddGoal(cp.def.pos, 140.0f));
    }
    // And home, for each side: where its first vehicle stands
    for (int32_t t = 1; t <= 2; ++t) {
        int32_t home = -1;
        for (size_t i = 0u; i < vehicles_.size() && home < 0; ++i) {
            const VehicleEntity& v = vehicles_[i];
            if (v.team == t && !is_aircraft_kind(v.kind) && v.kind != VehicleKind::Boat && !roads_.Empty()) home = roads_.AddGoal(v.spawn_pos, 40.0f);
        }
        road_home_[static_cast<size_t>(t - 1)] = home;
    }
}

// The side a new one would be for, 0 = nobody holds the flag
int32_t WarSimulation::Impl::tc_wheel_owner(uint32_t vi) const {
    const int32_t c = wheels_[vi].at_flag;
    if (!own_rules_ && !tc_wheel_due(vi)) return 0;
    if (c >= 0) return cps_[static_cast<size_t>(c)].owner_team;
    return makes_[vi][0].there ? 1 : 2;
}

// Nobody in it, nothing broken, everything loaded
void WarSimulation::Impl::tc_wheel_as_new(uint32_t vi, int32_t side) {
    VehicleEntity& v = vehicles_[vi];
    TcWheel& w = wheels_[vi];
    TcWheel fresh;
    fresh.at_flag = w.at_flag;
    fresh.stage = w.stage;
    fresh.home = w.home;
    fresh.most = w.most;
    fresh.first = w.first;
    fresh.back_min = w.back_min;
    fresh.back_max = w.back_max;
    fresh.longest = w.longest;
    const bool there = (side == 1 || side == 2) && makes_[vi][static_cast<size_t>(side - 1)].there;
    const TcWheelMake& m = makes_[vi][there ? static_cast<size_t>(side - 1) : (makes_[vi][0].there ? 0u : 1u)];
    fresh.spec = m.spec;
    fresh.no = m.no;
    fresh.moved = m.moved;
    fresh.move = m.move;
    fresh.home_team = there ? side : 0;
    fresh.seats = static_cast<uint8_t>(std::clamp<size_t>(m.spec->seats.size(), 1u, fresh.seat.size()));
    w = std::move(fresh);
    const TcWheelSpec* spec = w.spec;
    w.gun.resize(spec->guns.size());
    for (size_t g = 0u; g < spec->guns.size(); ++g) {
        w.gun[g].rounds = spec->guns[g].magazine;
        w.gun[g].spread = spec->guns[g].spread_min;
        TcWheelSeatState& s = w.seat[std::min<size_t>(spec->guns[g].seat, w.seat.size() - 1u)];
        if (s.gun == 0xFFu && spec->guns[g].unlocked) s.gun = static_cast<uint8_t>(g);
    }
    v = m.entity;
    v.id = static_cast<int32_t>(vi);
    for (TcWheelSeatState& s : w.seat) s.yaw = v.yaw;
    v.max_hp = v.hp = v.seen_hp = spec->health;
    v.unhurt_s = 99.0f;
    w.anchor = v.pos;
    w.absent = !there;
    if (w.absent) {
        v.is_wreck = v.broke_up = true; // nothing to be seen of it
        v.hp = 0.0f;
        v.respawn_timer = 1.0f;
    }
    tc_wheel_box(vi);
}

void WarSimulation::Impl::tc_wheel_box(uint32_t vi) {
    TcWheel& w = wheels_[vi];
    w.box = vehicle_box(vehicles_[vi]);
    w.reach = length(w.box.half);
}

uint32_t WarSimulation::Impl::tc_wheel_of(uint32_t who) const {
    const size_t k = tc_aboard_slot(who);
    return k < aboard_.size() ? aboard_[k].wheel : kNoWheel;
}

// The side of those inside, 0 = nobody
uint8_t WarSimulation::Impl::tc_wheel_side(uint32_t vi) const {
    for (const TcWheelSeatState& s : wheels_[vi].seat) if (s.who != kTcNobody) return tc_team_of(s.who);
    return 0u;
}

uint32_t WarSimulation::Impl::tc_wheel_crew(uint32_t vi) const {
    uint32_t n = 0u;
    for (const TcWheelSeatState& s : wheels_[vi].seat) if (s.who != kTcNobody) ++n;
    return n;
}

std::string WarSimulation::Impl::tc_wheel_name(uint8_t no) const {
    const std::vector<TcWheelSpec>& specs = assets::TcWheels().specs;
    if ((no & 0x7Fu) >= specs.size()) return "VEHICLE";
    const std::string& id = specs[no & 0x7Fu].name_id;
    const std::string whole = assets::TcUiText(("ID_P_VNAME_" + id).c_str(), "");
    return !whole.empty() ? whole : assets::TcUiText(("ID_P_VNAME_" + id.substr(0u, id.find("Buggy"))).c_str(), id.c_str()); // the text of VDVBuggy is called VDV
}

// ---------------------------------------------------------------------------------------------------------------------
// Getting in and out
// ---------------------------------------------------------------------------------------------------------------------

bool WarSimulation::Impl::tc_wheel_enter(uint32_t vi, uint32_t seat, uint32_t who) {
    if (vi >= wheels_.size()) return false;
    VehicleEntity& v = vehicles_[vi];
    TcWheel& w = wheels_[vi];
    if (v.is_wreck || v.hp <= 0.0f || seat >= w.seats || w.seat[seat].who != kTcNobody || !tc_is_up(who)) return false;
    const uint8_t side = tc_wheel_side(vi), team = tc_team_of(who);
    if (side != 0u && side != team) return false;
    const size_t slot = tc_aboard_slot(who);
    if (slot >= aboard_.size() || aboard_[slot].wheel != kNoWheel) return false;
    aboard_[slot] = { vi, static_cast<uint8_t>(seat) };
    TcWheelSeatState& s = w.seat[seat];
    const uint8_t gun = s.gun;
    s = TcWheelSeatState{};
    s.gun = gun;
    s.who = who;
    s.yaw = seat == 0u ? v.turret_yaw : v.yaw;
    if (side == 0u) {
        v.team = static_cast<int32_t>(team);
        w.plan = TcWheelPlan::Waits;
        w.plan_s = 0.0f;
        w.goal = w.flag = -1;
        w.alone = 0.0f;
    }
    for (uint32_t& c : w.coming) if (c == who) c = kTcNobody;
    if (seat_of(who) == nullptr) {
        army_.in_vehicle_cabin[who] = 1u;
        army_.vel_x[who] = army_.vel_y[who] = army_.vel_z[who] = 0.0f;
        army_.crouched[who] = army_.prone[who] = 0u;
        army_.wp_count[who] = army_.wp_index[who] = 0u;
        army_.engaged_enemy[who] = SpatialGrid::kInvalidId;
        tc_[who].heads_for = kTcNobody;
        tc_[who].task.t = -1.0f;
        tc_[who].errand = UINT32_MAX;
        army_.pos_x[who] = v.pos.x;
        army_.pos_y[who] = v.pos.y;
        army_.pos_z[who] = v.pos.z;
        if (seat == 0u) v.ai_controlled = true;
    }
    return true;
}

// Where somebody can stand next to it. False: nowhere
bool WarSimulation::Impl::tc_wheel_beside(uint32_t vi, uint32_t seat, Vec3& out) const {
    const VehicleEntity& v = vehicles_[vi];
    const TcWheel& w = wheels_[vi];
    const Vec3 fwd{ std::sin(v.yaw), 0.0f, std::cos(v.yaw) }, right{ fwd.z, 0.0f, -fwd.x };
    const float side = w.box.half.x + 0.75f, along = w.box.half.z + 0.75f, sign = (seat & 1u) != 0u ? 1.0f : -1.0f;
    const Vec3 tries[] = { right * (sign * side), right * (-sign * side), right * (sign * side) - fwd * (0.6f * along), right * (-sign * side) - fwd * (0.6f * along),
                           fwd * -along, right * (sign * side) + fwd * (0.6f * along), right * (-sign * side) + fwd * (0.6f * along), fwd * along };
    const float floor = v.pos.y - v.ground_offset_y;
    for (const Vec3& t : tries) {
        Vec3 at = w.box.at + t;
        at.y = floor;
        const float y = terrain_.valid() ? collider_.SampleSupportHeight(terrain_, at.x, at.z, floor + 0.2f, 1.2f) : floor;
        if (std::fabs(y - floor) > 2.6f && v.grounded) continue;
        at.y = v.grounded ? y : std::max(y, floor);
        if (terrain_.valid() && at.y < terrain_.water_height - 1.0f && v.kind != VehicleKind::Boat) continue;
        Vec3 c = at + Vec3{ 0.0f, 0.4f, 0.0f };
        if (collider_.ResolveCircleXZ(c, 0.32f, 1.4f) && std::hypot(c.x - at.x, c.z - at.z) > 0.3f) continue;
        if (!collider_.Empty() && !collider_.HasLineOfSight(w.box.at + Vec3{ 0.0f, 0.4f, 0.0f }, at + Vec3{ 0.0f, 1.0f, 0.0f })) continue;
        out = at;
        return true;
    }
    return false;
}

// `there`: just off their seat, for whoever does not survive it
bool WarSimulation::Impl::tc_wheel_leave(uint32_t who, bool there) {
    const size_t slot = tc_aboard_slot(who);
    if (slot >= aboard_.size() || aboard_[slot].wheel == kNoWheel) return false;
    const uint32_t vi = aboard_[slot].wheel, seat = aboard_[slot].seat;
    VehicleEntity& v = vehicles_[vi];
    TcWheel& w = wheels_[vi];
    Vec3 at = v.pos + Vec3{ 0.0f, 0.3f, 0.0f };
    if (!there && !tc_wheel_beside(vi, seat, at)) {
        if (!v.disabled) return false;
        at = v.pos + Vec3{ 0.0f, w.box.half.y * 2.0f, 0.0f }; // over the roof
    }
    aboard_[slot] = TcAboard{};
    TcWheelSeatState& s = w.seat[seat];
    s.who = kTcNobody;
    s.target = kTcNobody;
    s.bails = -1.0f;
    if (TcTurn turn(*this, who); turn.person) {
        player_.in_vehicle_idx = -1;
        player_.rides_along = player_.seat_view = false;
        player_.pos = at;
        player_.vel = {};
    } else {
        army_.in_vehicle_cabin[who] = 0u;
        army_.pos_x[who] = at.x;
        army_.pos_y[who] = at.y;
        army_.pos_z[who] = at.z;
        army_.vel_x[who] = army_.vel_y[who] = army_.vel_z[who] = 0.0f;
        army_.yaw[who] = army_.aim_yaw[who] = v.yaw;
        army_.nav_node[who] = nav_.find_nearest_node_3d(at.x, at.y, at.z, true);
        army_.stuck_timer[who] = 0.0f;
        army_.stuck_anchor_x[who] = at.x;
        army_.stuck_anchor_z[who] = at.z;
        army_.fire_cooldown[who] = std::max(army_.fire_cooldown[who], 0.6f);
        if (who < prev_soldier_bone_cache_.size()) prev_soldier_bone_cache_[who].last_eval_tick = UINT64_MAX;
        tc_[who].zone_s = 0.0f;
    }
    if (seat == 0u) {
        v.ai_controlled = false;
        v.player_occupied = false;
        w.speed = seat_of(who) != nullptr ? v.vel.x * std::sin(v.yaw) + v.vel.z * std::cos(v.yaw) : 0.0f; // without a driver it rolls out
        if (!there) tc_wheel_next_driver(vi);
    }
    return true;
}

// Nobody is at the wheel: a bot aboard takes it, those with a gun of their own last
void WarSimulation::Impl::tc_wheel_next_driver(uint32_t vi) {
    const TcWheel& w = wheels_[vi];
    if (w.seat[0].who != kTcNobody || vehicles_[vi].disabled || vehicles_[vi].is_wreck) return;
    for (uint32_t k = w.seats; k-- > 1u;) if (w.seat[k].who != kTcNobody && seat_of(w.seat[k].who) == nullptr && tc_wheel_swap(vi, k, 0u)) return;
}

// From one seat to a free one
bool WarSimulation::Impl::tc_wheel_swap(uint32_t vi, uint32_t from, uint32_t to) {
    TcWheel& w = wheels_[vi];
    if (from == to || from >= w.seats || to >= w.seats || w.seat[from].who == kTcNobody || w.seat[to].who != kTcNobody) return false;
    const uint32_t who = w.seat[from].who;
    const uint8_t mine = w.seat[to].gun, left = w.seat[from].gun;
    w.seat[to] = TcWheelSeatState{};
    w.seat[to].who = who;
    w.seat[to].gun = mine;
    w.seat[to].yaw = vehicles_[vi].yaw;
    w.seat[from] = TcWheelSeatState{};
    w.seat[from].gun = left;
    aboard_[tc_aboard_slot(who)].seat = static_cast<uint8_t>(to);
    if (seat_of(who) == nullptr) {
        if (to == 0u) vehicles_[vi].ai_controlled = true;
        else if (from == 0u) vehicles_[vi].ai_controlled = false;
    }
    return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Being hit
// ---------------------------------------------------------------------------------------------------------------------

// The first vehicle on the way from a to b, kNoWheel if there is none before `t`. `off`: the one it was fired from. `behind`: s,
// where they were so long ago, as whoever shoots has seen them
uint32_t WarSimulation::Impl::tc_ray_wheels(const Vec3& a, const Vec3& b, uint32_t off, float& t, Vec3& normal, float behind) const {
    const Vec3 way = b - a;
    const float len2 = length_sq(way);
    uint32_t hit = kNoWheel;
    for (uint32_t i = 0u; i < static_cast<uint32_t>(wheels_.size()); ++i) {
        const TcWheel& w = wheels_[i];
        const VehicleEntity& v = vehicles_[i];
        if (i == off || v.is_wreck) continue;
        const Vec3 to = w.box.at + (behind > 0.0f ? tc_seen_off(army_.active_count + i, behind) : Vec3{}) - a;
        const float along = len2 > 1e-9f ? clamp_val(dot(to, way) / len2, 0.0f, 1.0f) : 0.0f;
        if (tc_stands(i) && w.seat[0].who != kTcNobody && len2 > 1e-9f) { // whoever kneels behind it
            const Vec3 mid = tc_behind_stand(i) + Vec3{ 0.0f, 0.55f, 0.0f } - a;
            const float at = dot(mid, way) / len2;
            const Vec3 off_by = mid - way * at;
            if (at > 0.0f && at < t && std::hypot(off_by.x, off_by.z) < 0.26f && std::fabs(off_by.y) < 0.6f) {
                t = at;
                hit = i;
                normal = normalize(-way, { 0.0f, 1.0f, 0.0f });
            }
        }
        if (length_sq(to - way * along) > w.reach * w.reach) continue;
        float in = 0.0f, out = t;
        int face = -1;
        float sign = 0.0f;
        bool misses = false;
        const Vec3 axes[3] = { w.box.x, w.box.y, w.box.z };
        const float half[3] = { w.box.half.x, w.box.half.y, w.box.half.z };
        for (int k = 0; k < 3 && !misses; ++k) {
            const float from = -dot(to, axes[k]), per = dot(way, axes[k]);
            if (std::fabs(per) < 1e-7f) {
                misses = std::fabs(from) > half[k];
                continue;
            }
            float t0 = (-half[k] - from) / per, t1 = (half[k] - from) / per;
            const float s = per > 0.0f ? -1.0f : 1.0f;
            if (t0 > t1) std::swap(t0, t1);
            if (t0 > in) { in = t0; face = k; sign = s; }
            out = std::min(out, t1);
            misses = in > out;
        }
        if (misses || in >= t) continue;
        t = in;
        hit = i;
        normal = face >= 0 ? axes[face] * sign : normalize(-way, { 0.0f, 1.0f, 0.0f });
    }
    return hit;
}

// The materials of what soldiers carry
uint8_t WarSimulation::Impl::tc_arm_material(const TcArm& arm, uint8_t team, bool burst) const {
    const TcWheelData& all = assets::TcWheels();
    const size_t side = UniformOf(team) == 2u ? 1u : 0u;
    if (arm.kind == TcArmKind::Gadget && IsCrossbow(static_cast<KitGadgetId>(arm.id))) return burst ? GetTcBoltSpec(arm.bolt).blast_material : GetTcBoltSpec(arm.bolt).material;
    switch (arm.kind) {
    case TcArmKind::Gun: return !burst && arm.id < all.gun.size() ? all.gun[arm.id] : uint8_t{ 0u };
    case TcArmKind::Sidearm: return !burst && arm.id < all.sidearm.size() ? all.sidearm[arm.id] : uint8_t{ 0u };
    case TcArmKind::Gadget: return arm.id < all.gadget[side].size() ? (burst ? all.gadget_blast[side][arm.id] : all.gadget[side][arm.id]) : uint8_t{ 0u };
    case TcArmKind::Grenade: return all.gadget_blast[side][0];
    default: return 0u;
    }
}

// A round strikes it: TC's damage of that round to that armour, more from behind and from the side
void WarSimulation::Impl::tc_wheel_struck(const TcStrike& s, const ActiveProjectile& p, uint32_t by) {
    const uint32_t vi = s.who;
    const TcRound& r = p.tc;
    const TcWheelData& all = assets::TcWheels();
    const TcWheel& w = wheels_[vi];
    tc_note_impact(s.pos, s.normal, s.dir, TcSurface::Metal, r.shell ? TcImpactKind::Fragment : (r.direct == DestructHit::HeavyBullet ? TcImpactKind::HeavyBullet : TcImpactKind::Bullet), by);
    if (!r.shell) { // whoever sits in the open can be hit there
        for (uint32_t k = 0u; k < w.seats; ++k) {
            const uint32_t who = w.seat[k].who;
            if (who == kTcNobody || (w.spec->seats[k].shielded && !w.spec->seats[k].seen) || w.spec->seats[k].shielded) continue;
            const float tall = tc_stands(vi) ? 1.12f : 0.85f, neck = tall - 0.23f;
            const Vec3 foot = tc_stands(vi) ? tc_behind_stand(vi) : tc_wheel_seat_at(vi, k), a = s.pos - s.dir * 0.3f;
            const float along = std::max(0.0f, dot(foot + Vec3{ 0.0f, 0.5f * tall, 0.0f } - a, s.dir));
            const Vec3 near_by = a + s.dir * along;
            const float up = clamp_val(near_by.y - foot.y, 0.0f, tall);
            if (along > 6.0f || distance(near_by, foot + Vec3{ 0.0f, up, 0.0f }) > (up > neck ? 0.14f : 0.26f)) continue;
            TcHarm h;
            h.target = who;
            h.by = by;
            h.by_team = p.team;
            h.zone = up > neck ? TcBodyZone::Head : TcBodyZone::Chest;
            h.damage = s.damage * r.body.hurt[static_cast<size_t>(h.zone)];
            h.arm = r.arm;
            h.from = p.launch_origin;
            h.push = s.dir * 2.0f;
            h.distance = distance(p.launch_origin, s.pos);
            tc_hurt_aboard(h);
            return;
        }
    }
    const uint32_t material = r.arm.kind == TcArmKind::Vehicle ? r.material : tc_arm_material(r.arm, p.team, false);
    float damage = s.damage * all.Factor(material, w.spec->armour);
    if (damage <= 0.0f || damage < all.Least(material, w.spec->armour)) return;
    // The side of the hull that was struck. TC's angle counts from the plate: a round that glances off does no more than usual
    const float right = dot(s.normal, w.box.x), ahead = dot(s.normal, w.box.z);
    if (std::max(std::fabs(right), std::fabs(ahead)) > 0.7f) {
        const TcWheelSpec::Side& side = w.spec->side[std::fabs(ahead) >= std::fabs(right) ? (ahead > 0.0f ? 0u : 1u) : (right < 0.0f ? 2u : 3u)];
        const float off = rad_to_deg(std::acos(clamp_val(-dot(s.dir, s.normal), -1.0f, 1.0f)));
        if (side.times > 1.0f && off < 90.0f - side.from_deg) damage *= side.times;
    }
    tc_hurt_wheel(vi, damage, by, p.team, r.arm, p.launch_origin, s.pos, s.dir, 0.0f);
}

// An explosion next to it
void WarSimulation::Impl::tc_wheels_blast(const TcBlast& b, uint32_t off) {
    const TcWheelData& all = assets::TcWheels();
    const uint32_t material = b.arm.kind == TcArmKind::Vehicle ? b.material : tc_arm_material(b.arm, b.team, true);
    if (b.material == 0u && material == 0u) return;
    for (uint32_t vi = 0u; vi < static_cast<uint32_t>(wheels_.size()); ++vi) {
        const TcWheel& w = wheels_[vi];
        if (vehicles_[vi].is_wreck || vi == off || distance(w.box.at, b.pos) > w.reach + b.radius) continue;
        const Vec3 to = b.pos - w.box.at;
        const Vec3 at = w.box.at + w.box.x * clamp_val(dot(to, w.box.x), -w.box.half.x, w.box.half.x) + w.box.y * clamp_val(dot(to, w.box.y), -w.box.half.y, w.box.half.y) +
                        w.box.z * clamp_val(dot(to, w.box.z), -w.box.half.z, w.box.half.z);
        const float d = distance(at, b.pos), share = tc_blast_falloff(d, b.inner, b.radius);
        const float damage = b.damage * share * all.Factor(material, w.spec->armour);
        if (damage <= 0.0f || damage < all.Least(material, w.spec->armour)) continue;
        ShotHit h;
        if (!b.through && d > 0.4f && tc_ray(b.pos, at, h, UINT32_MAX, false) && distance(h.pos, at) > 0.3f) continue;
        tc_hurt_wheel(vi, damage, b.by, b.team, b.arm, b.pos, at, normalize(at - b.pos, { 0.0f, 1.0f, 0.0f }), b.radius);
    }
}

void WarSimulation::Impl::tc_hurt_wheel(uint32_t vi, float damage, uint32_t by, uint8_t team, const TcArm& arm, const Vec3& from, const Vec3& at, const Vec3& dir, float radius) {
    VehicleEntity& v = vehicles_[vi];
    TcWheel& w = wheels_[vi];
    if (v.is_wreck || v.hp <= 0.0f || damage <= 0.0f || round_over_) return;
    const uint8_t side = tc_wheel_side(vi);
    const bool own = by != kTcNobody && tc_wheel_of(by) == vi;
    if (side != 0u && side == team && !own && by != kTcNobody && !rule(TcRule::FriendlyFire)) return;
    const float taken = std::min(v.hp, damage);
    if (w.painted > 0.0f && side != 0u && side != team) tc_thank_the_laser(w.painted_by, by, taken / std::max(1.0f, w.spec->health), tc_wheel_category(w.no));
    wear_vehicle(v, at, dir, damage, radius);
    v.hp -= damage;
    v.hurt_by_player = seat_of(by) != nullptr;
    w.since_hurt = 0.0f;
    if (by != kTcNobody) {
        w.by = by;
        w.by_team = team;
        w.by_arm = arm;
        w.by_from = from;
        TcWheel::Wound* x = nullptr;
        for (TcWheel::Wound& o : w.wounds) if (o.by == by) x = &o;
        if (!x) {
            x = &w.wounds[0];
            for (TcWheel::Wound& o : w.wounds) if (o.age > x->age) x = &o;
            *x = { by, 0.0f, 0.0f };
        }
        x->harm += taken;
        x->age = 0.0f;
        if (TcSeat* const s = seat_of(by); s != nullptr && !own) {
            s->tc_hit_tick_ = true;
            s->tc_hit_sum_ += damage;
        }
    }
    wheel_book_.damage += taken;
    if (!w.was_disabled && v.hp <= w.spec->disabled_at) {
        w.was_disabled = true;
        ++wheel_book_.disabled;
        if (v.hp > 0.0f && by != kTcNobody && side != 0u && side != team) {
            TcTurn turn(*this, by);
            tc_score(by, TcScore::VehicleDisabled);
            if (turn.person) tc_count(TcStat::Disabled, tc_wheel_category(w.no));
        }
    }
}

// Those who sit in it do not count as standing around, and so nothing else finds them there
void WarSimulation::Impl::tc_hurt_aboard(const TcHarm& h) {
    const uint32_t who = h.target;
    const uint32_t vi = tc_wheel_of(who);
    if (vi == kNoWheel || !tc_may_hurt(h.by, h.by_team, who)) return;
    const TcSeat* const person = seat_of(who);
    const bool bot = person == nullptr;
    if (bot) army_.in_vehicle_cabin[who] = 0u;
    const float left = bot ? army_.health[who] : person->player_.hp;
    if (h.damage >= left && tc_of(who).protect <= 0.0f) {
        tc_wheel_leave(who, true);
        tc_hurt(h);
        return;
    }
    tc_hurt(h);
    if (bot && army_.alive[who] != 0u) army_.in_vehicle_cabin[who] = 1u;
}

// It blows up: whoever is inside dies of what did that, and those around it are hurt as TC has it
void WarSimulation::Impl::tc_wheel_destroyed(uint32_t vi) {
    VehicleEntity& v = vehicles_[vi];
    TcWheel& w = wheels_[vi];
    const VehicleDamageDef def = damage_of(v);
    const Vec3 at = v.pos + kBlastAt;
    v.respawn_timer = lerp(w.back_min, w.back_max, next_f01(main_rng_));
    const uint8_t side = tc_wheel_side(vi);
    const bool known = w.by != kTcNobody && w.since_hurt < 30.0f;
    ++wheel_book_.wrecks;

    if (tc_fire_ && !def.explosion.empty()) {
        frame_fx_.push_back({ TcName(def.explosion), at });
    } else {
        EmitTcExplosion(at + Vec3{ 0.0f, 0.8f, 0.0f }, 14.0f, 1.35f, terrain_.valid() && v.pos.y <= terrain_.water_height + 0.45f, main_rng_,
            [&](const ExplosionParticleSpec& spec) { append_explosion_particle(spec); }, [](const ExplosionDebrisSpec&) {});
    }
    AudioEvent bang;
    bang.type = SoundEventType::Explosion;
    bang.pos = at;
    bang.volume = 1.0f;
    bang.pitch = 0.78f;
    bang.max_dist = 560.0f;
    frame_audio_.push_back(std::move(bang));
    if (v.grounded) add_scorch_decal(v.pos, 6.2f);
    if (distance_sq(at, ears_near(at)) < 250.0f * 250.0f) recent_explosion_energy_ = std::min(1.0f, recent_explosion_energy_ + 0.45f);

    for (uint32_t k = 0u; k < w.seats; ++k) {
        const uint32_t who = w.seat[k].who;
        if (who == kTcNobody) continue;
        tc_wheel_leave(who, true);
        TcHarm h;
        h.target = who;
        h.by = known ? w.by : kTcNobody;
        h.by_team = known ? w.by_team : 0u;
        h.damage = 1000.0f;
        h.arm = known ? w.by_arm : TcArm{ TcArmKind::Burst, 0u };
        h.from = v.pos - Vec3{ 0.0f, 0.4f, 0.0f };
        h.blast_radius = 6.0f;
        h.blast_power = 1.2f;
        h.distance = known ? distance(w.by_from, v.pos) : 0.0f;
        tc_of(who).protect = 0.0f;
        ++wheel_book_.crew_lost;
        tc_hurt(h);
        if (tc_is_up(who)) { // by one of their own, who may not
            h.by = kTcNobody;
            h.by_team = 0u;
            tc_hurt(h);
        }
    }
    if (known && w.by_team != side && (side != 0u || w.was_disabled)) {
        ++wheel_book_.destroyed;
        tc_credit_wheel(vi);
    }

    TcBlast b;
    b.pos = at;
    b.damage = def.blast_damage;
    b.inner = def.blast_inner;
    b.radius = def.blast_radius;
    b.impulse = def.blast_impulse;
    b.kind = DestructHit::RocketBlast;
    b.by = known ? w.by : kTcNobody;
    b.team = 0u;
    b.arm = { TcArmKind::Burst, 0u };
    b.fx = 0u;
    tc_blast(b);
}

// ---------------------------------------------------------------------------------------------------------------------
// Shooting
// ---------------------------------------------------------------------------------------------------------------------

Vec3 WarSimulation::Impl::tc_wheel_place(uint32_t vi, const Vec3& local, bool turns) const {
    const VehicleEntity& v = vehicles_[vi];
    const TcWheel& w = wheels_[vi];
    Vec3 at = w.moved ? w.move.transform_point(local) : local;
    if (turns) { // with the turret
        const float a = wrap_angle(v.turret_yaw - v.yaw), c = std::cos(a), s = std::sin(a);
        const float x = at.x - v.turret_offset.x, z = at.z - v.turret_offset.z;
        at.x = v.turret_offset.x + x * c + z * s;
        at.z = v.turret_offset.z - x * s + z * c;
    }
    return v.compute_transform().transform_point(at);
}

// A launcher on its tripod: it does not drive
bool WarSimulation::Impl::tc_stands(uint32_t vi) const { return wheels_[vi].spec->armour == TcArmour::Stand; }

// Whether whoever has that seat drives; all others ride along
bool WarSimulation::Impl::tc_steers(uint32_t vi, uint32_t seat) const { return seat == 0u && !tc_stands(vi); }

// Where the gunner of a launcher kneels
Vec3 WarSimulation::Impl::tc_behind_stand(uint32_t vi) const {
    Vec3 at = tc_wheel_seat_at(vi, 0u);
    at.y = vehicles_[vi].pos.y - vehicles_[vi].ground_offset_y;
    return at;
}

bool WarSimulation::Impl::tc_wheel_on_turret(uint32_t vi, uint32_t seat) const {
    const TcWheel& w = wheels_[vi];
    if (tc_stands(vi)) return true;
    return IsArmoured(w.spec->armour) && (seat == 0u || (seat < w.spec->seats.size() && w.spec->seats[seat].role == TcWheelSeat::Role::Gunner));
}

Vec3 WarSimulation::Impl::tc_wheel_seat_at(uint32_t vi, uint32_t seat) const {
    const TcWheel& w = wheels_[vi];
    return tc_wheel_place(vi, seat < w.spec->seats.size() ? w.spec->seats[seat].at : Vec3{}, tc_wheel_on_turret(vi, seat));
}

Vec3 WarSimulation::Impl::tc_wheel_muzzle(uint32_t vi, uint32_t gun) const {
    const TcWheelGun& g = wheels_[vi].spec->guns[gun];
    Vec3 at = g.at;
    if (g.twin && wheels_[vi].gun[gun].other) at.x = -at.x;
    if (length_sq(at) < 0.01f) at = vehicles_[vi].turret_offset + Vec3{ 0.0f, 0.3f, 0.0f };
    return tc_wheel_place(vi, at, tc_wheel_on_turret(vi, g.seat));
}

// Every weapon of it for one tick: cools down, is loaded again
void WarSimulation::Impl::tc_wheel_guns(uint32_t vi, float dt) {
    TcWheel& w = wheels_[vi];
    for (size_t k = 0u; k < w.gun.size(); ++k) {
        TcWheelGunState& g = w.gun[k];
        const TcWheelGun& spec = w.spec->guns[k];
        g.wait = std::max(-dt, g.wait - dt);
        if (g.reload > 0.0f && (g.reload -= dt) <= 0.0f) {
            g.reload = 0.0f;
            g.rounds = std::max(1, spec.magazine);
        }
        if (g.wait <= 0.0f) {
            g.heat = std::max(0.0f, g.heat - spec.cool * dt);
            g.spread = std::max(spec.spread_min, g.spread - spec.spread_less * dt);
        }
        if (g.jammed && g.heat <= spec.cool_enough) g.jammed = false;
    }
}

bool WarSimulation::Impl::tc_wheel_ready(uint32_t vi, uint32_t gun) const {
    const TcWheelGunState& g = wheels_[vi].gun[gun];
    const TcWheelGun& spec = wheels_[vi].spec->guns[gun];
    return g.wait <= 0.0f && g.reload <= 0.0f && !g.jammed && (spec.magazine <= 0 || g.rounds > 0);
}

// One round. `target`: what a missile has locked on to, 0 = nothing
bool WarSimulation::Impl::tc_wheel_shoot(uint32_t vi, uint32_t gun, const Vec3& dir, uint32_t target) {
    TcWheel& w = wheels_[vi];
    VehicleEntity& v = vehicles_[vi];
    const TcWheelGun& spec = w.spec->guns[gun];
    TcWheelGunState& g = w.gun[gun];
    const uint32_t who = w.seat[spec.seat].who;
    if (who == kTcNobody || !tc_wheel_ready(vi, gun) || projectiles_.size() >= kMaxTracers) return false;
    const bool person = seat_of(who) != nullptr;
    const uint8_t team = tc_team_of(who);
    g.wait += 60.0f / std::max(1.0f, spec.rpm);
    if (spec.magazine > 0 && --g.rounds <= 0) g.reload = std::max(0.1f, spec.reload_s);
    g.heat += spec.heat;
    if (spec.heat > 0.0f && g.heat >= 1.0f) g.jammed = true;

    AudioEvent ae;
    ae.pos = v.pos;
    ae.velocity = v.vel;
    ae.team = team;
    ae.is_player = who == me_;
    ae.pitch = 0.95f + next_f01(main_rng_) * 0.1f;
    if (spec.kind == WheelKind::Flares || spec.kind == WheelKind::Smoke) {
        tc_report_wheel_shot(vi, gun, v.pos, wheel_dir(w.seat[spec.seat].yaw, 0.0f));
        w.decoy = spec.kind == WheelKind::Flares ? kFlaresLast : kSmokeLasts2;
        if (spec.kind == WheelKind::Smoke) {
            const Vec3 ahead = wheel_dir(w.seat[spec.seat].yaw, 0.0f);
            tc_burst_smoke(v.pos + ahead * (w.box.half.z + 4.0f), { 0.0f, 1.0f, 0.0f });
        } else {
            for (int k = 0; k < 4; ++k) {
                FlareSpawnReq f;
                f.pos = v.pos - Vec3{ 0.0f, 0.6f, 0.0f };
                f.vel = v.vel * 0.7f + w.box.x * ((k & 1) != 0 ? 14.0f : -14.0f) + Vec3{ 0.0f, -5.0f - 2.0f * static_cast<float>(k), 0.0f };
                f.team = team;
                f.owner_veh_id = v.id;
                append_flare(f);
            }
        }
        return true;
    }
    if (spec.kind == WheelKind::Painter) return false;
    tc_mark_wheel(vi, static_cast<uint8_t>(3u - team), 0.9f); // whoever fires shows on their map

    ActiveProjectile p;
    const Vec3 from = tc_wheel_muzzle(vi, gun);
    g.other = !g.other;
    const float r1 = next_f01(main_rng_), r2 = next_f01(main_rng_);
    const Vec3 way = WithinCone(normalize(dir, wheel_dir(v.yaw, 0.0f)), g.spread, r1, r2);
    g.spread = std::min(std::max(spec.spread_min, spec.spread_max), g.spread + spec.spread_more);
    p.pos = p.prev_pos = p.launch_origin = from;
    const bool alone = spec.kind == WheelKind::Missile && !IsWheelNo(target) && !person; // nothing makes that one faster on its way
    p.vel = way * (alone ? std::max(spec.speed, spec.top_speed) : spec.speed) + (IsAircraft(w.spec->armour) ? v.vel : Vec3{});
    const bool shell = spec.blast_radius > 0.0f, big = shell && spec.kind != WheelKind::Bullets;
    p.team = team;
    p.weapon_type = big ? 2u : 1u;
    p.color = tracer_color_for(team, p.weapon_type);
    p.thickness = big ? 0.24f : 0.11f;
    p.intensity = big ? 8.0f : 5.0f;
    p.owner_is_player = who == kTcMe ? 1u : 0u;
    p.owner_soldier_id = who == kTcMe ? SpatialGrid::kInvalidId : who;
    p.alive = 1u;
    p.drag_coeff = 0.0f;
    p.coriolis_enabled = 0u;
    p.splash_radius = 0.0f;
    p.gravity = spec.gravity;
    p.max_life = std::max(0.2f, spec.life);
    p.damage = p.start_damage = spec.damage;
    p.end_damage = spec.end_damage > 0.0f ? spec.end_damage : spec.damage;
    p.falloff_start_m = spec.falloff_start;
    p.falloff_end_m = std::max(spec.falloff_start + 0.1f, spec.falloff_end);
    p.draw_tracer = big || spec.rpm < 700.0f || (g.rounds & 1) != 0 || (sim_tick_ & 3u) == 0u ? 1u : 0u;
    TcRound& r = p.tc;
    r.arm = { TcArmKind::Vehicle, w.no };
    r.body = spec.body;
    r.suppression = spec.suppression;
    r.shell = shell;
    r.direct = !shell ? DestructHit::HeavyBullet : (spec.kind == WheelKind::Bullets ? DestructHit::FragShell : (spec.kind == WheelKind::Shell ? DestructHit::ShellHit : DestructHit::RocketHit));
    r.burst = big ? DestructHit::RocketBlast : DestructHit::InnerBlast;
    r.fragments = shell && !big;
    r.blast_damage = spec.blast;
    r.blast_inner = spec.blast_inner;
    r.blast_radius = spec.blast_radius;
    r.blast_impulse = spec.blast_impulse;
    r.material = spec.material;
    r.blast_material = spec.blast_material;
    r.off = static_cast<uint16_t>(vi + 1u);
    r.wheel_gun = static_cast<uint8_t>(gun);
    r.meant = w.seat[spec.seat].target;
    if (const TcSeat* const s = seat_of(who)) r.behind = s->asks.tc_behind;
    if (spec.kind == WheelKind::Missile) {
        r.target = target;
        r.aim = way;
        if (IsWheelNo(target)) {
            p.homing_target_veh_id = static_cast<int32_t>(target & 0xFFFFu);
            wheels_[target & 0xFFFFu].locked = 2.0f;
        }
        p.gravity = 0.0f;
    }
    projectiles_.push_back(p);
    ++wheel_book_.shots;
    if (who != me_ && who < army_.active_count) army_.fire_reveal_timer[who] = 2.5f;

    // To be seen and heard
    tc_report_wheel_shot(vi, gun, from, way);
    ae.pos = from;
    ae.is_player = person && who == me_;
    if (big) {
        ae.type = SoundEventType::RocketLaunch;
        if (spec.kind == WheelKind::Shell) ae.sound_name = "tank_cannon";
        ae.volume = 0.95f;
        ae.max_dist = 420.0f;
        v.barrel_recoil = spec.kind == WheelKind::Shell ? 1.0f : v.barrel_recoil;
    } else {
        ae.type = shell || spec.rpm > 900.0f ? SoundEventType::StealthHeliCannon : SoundEventType::MgShot;
        ae.volume = 0.72f;
        ae.max_dist = 320.0f;
    }
    if (big || person || (frame_audio_.size() < 40u && distance_sq(from, ears_near(from)) < 320.0f * 320.0f)) frame_audio_.push_back(std::move(ae));
    if (distance_sq(from, ears_near(from)) < 220.0f * 220.0f) {
        ParticleSpawnReq f;
        f.pos = from + way * (big ? 0.6f : 0.25f);
        f.vel = way * 3.0f + v.vel;
        f.color = big ? Vec4{ 1.0f, 0.65f, 0.2f, 1.0f } : Vec4{ 1.0f, 0.88f, 0.45f, 1.0f };
        f.size = big ? 1.1f : 0.34f;
        f.growth = big ? 1.6f : 0.4f;
        f.life = big ? 0.09f : 0.05f;
        f.type = ParticleType::MuzzleFlash;
        f.emissive = 3.6f;
        append_particle(f);
    }
    return true;
}

// Tells the audio engine which gun of which vehicle fires. The event of `tc_wheel_shoot` is for the older engine
void WarSimulation::Impl::tc_report_wheel_shot(uint32_t vi, uint32_t gun, const Vec3& from, const Vec3& way) {
    const TcWheelGun& spec = wheels_[vi].spec->guns[gun];
    const uint32_t who = wheels_[vi].seat[spec.seat].who;
    TcShotEvent e;
    e.pos = from;
    e.dir = way;
    e.speed = spec.speed;
    e.soldier = static_cast<int32_t>(who == kTcMe ? army_.capacity : who);
    e.team = tc_team_of(who);
    e.weapon = static_cast<uint8_t>(gun);
    e.held = kTcShotOfWheel;
    e.under = wheels_[vi].no;
    e.by_player = who == kTcMe;
    frame_shots_.push_back(e);
}

// Something a vehicle has fired that flies with a motor
bool WarSimulation::Impl::tc_wheel_rocket(const ActiveProjectile& p) {
    if (p.tc.arm.kind != TcArmKind::Vehicle) return false;
    const std::vector<TcWheelSpec>& all = assets::TcWheels().specs;
    const size_t no = p.tc.arm.id & 0x7Fu;
    if (no >= all.size() || p.tc.wheel_gun >= all[no].guns.size()) return false;
    const WheelKind k = all[no].guns[p.tc.wheel_gun].kind;
    return k == WheelKind::Rockets || k == WheelKind::Missile;
}

// What its shells and rockets go off with
void WarSimulation::Impl::tc_wheel_bang(const TcRound& r, const Vec3& at) {
    const std::vector<TcWheelSpec>& all = assets::TcWheels().specs;
    const size_t no = r.arm.id & 0x7Fu;
    if (no >= all.size() || r.wheel_gun >= all[no].guns.size() || all[no].guns[r.wheel_gun].bang.empty()) return;
    frame_named_sounds_.push_back({ TcName(all[no].guns[r.wheel_gun].bang.c_str()), at, 1.0f });
}

// A missile on its way to a vehicle, on a worker. Flares and smoke lead it astray for good
void WarSimulation::Impl::tc_follow_wheel(ActiveProjectile& p, float dt) const {
    const uint32_t vi = p.tc.target & 0xFFFFu;
    if (vi >= wheels_.size() || vehicles_[vi].is_wreck) {
        p.tc.target = 0u;
        return;
    }
    const Vec3 at = wheels_[vi].box.at;
    float push = 60.0f, top = 200.0f, turn = 90.0f, starts = 0.0f, steers = 0.0f, over = 0.0f, short_m = 0.0f;
    if (p.tc.arm.kind == TcArmKind::Vehicle) {
        const TcWheelSpec& s = assets::TcWheels().specs[p.tc.arm.id & 0x7Fu];
        const TcWheelGun& g = s.guns[std::min<size_t>(p.tc.wheel_gun, s.guns.size() - 1u)];
        push = g.push;
        top = std::max(g.speed, g.top_speed);
        if (g.turn_deg_s > 0.0f) turn = g.turn_deg_s;
    } else {
        const TcGadgetSpec& g = GetTcGadgetSpec(static_cast<KitGadgetId>(p.tc.arm.id), p.team);
        const TcEngineSpec& e = g.engine[p.tc.seeker];
        push = e.push_mps2;
        top = g.speed_mps;
        starts = e.starts_s;
        steers = e.steers_s;
        if (e.turn_deg_s > 0.0f) turn = e.turn_deg_s;
        over = e.over_m;
        short_m = e.short_m;
    }
    float v = std::max(1.0f, length(p.vel));
    const Vec3 dir = p.vel / v, up{ 0.0f, 1.0f, 0.0f };
    if (wheels_[vi].decoy > 0.0f && distance_sq(at, p.pos) < 260.0f * 260.0f) {
        p.tc.target = 0u;
        p.homing_target_veh_id = -1;
        return;
    }
    if (p.age >= starts) v = std::min(std::max(v, top), v + push * dt);
    Vec3 to = at + vehicles_[vi].vel * std::min(1.2f, distance(at, p.pos) / std::max(60.0f, v)) - p.pos;
    if (p.age < steers) to = p.tc.aim * 30.0f + up * (over > 0.0f ? 20.0f : 0.0f);
    else if (over > 0.0f) {
        const Vec3 flat{ to.x, 0.0f, to.z };
        const float away = length(flat);
        if (away > short_m + v / std::max(1.0f, deg_to_rad(turn))) to = to - flat * (short_m / away) + up * over;
    }
    const Vec3 want = normalize(to, dir);
    const float off = std::acos(clamp_val(dot(dir, want), -1.0f, 1.0f)), most = std::max(0.6f, deg_to_rad(turn)) * dt;
    p.vel = (off <= most ? want : normalize(dir * std::sin(off - most) + want * std::sin(most), dir)) * v;
}

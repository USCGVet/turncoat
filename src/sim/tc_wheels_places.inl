// Vehicles on TC's own maps (included by war_simulation.cpp): its files say what stands at a base, at a flag for the side that
// holds it, or in a stage of Rush. Most of its infantry maps have none, and there nothing of this runs.

namespace {

VehicleKind kind_of(const TcWheelSpec& s) {
    switch (s.armour) {
    case TcArmour::Tank: case TcArmour::Ifv: return VehicleKind::Tank;
    case TcArmour::AntiAir: return VehicleKind::MobileAA;
    case TcArmour::Transport: return VehicleKind::BlackHawk;
    case TcArmour::AttackHeli: case TcArmour::ScoutHeli: return VehicleKind::Heli;
    case TcArmour::AttackJet: return VehicleKind::A10Warthog;
    case TcArmour::Jet: return VehicleKind::Jet;
    default: return s.doc.find("rhib") != std::string::npos ? VehicleKind::Boat : VehicleKind::Jeep;
    }
}

} // namespace

void WarSimulation::Impl::tc_wheels_put_up(const LoadedLevel& level) {
    struct Place { const TcVehiclePlace* at; int32_t flag, stage; };
    std::vector<Place> places;
    const auto add = [&](const std::vector<TcVehiclePlace>& some, int32_t flag, int32_t stage) { for (const TcVehiclePlace& p : some) places.push_back({ &p, flag, stage }); };
    const bool rush = IsRushMode(match_config_.mode);
    if (match_config_.mode == GameMode::Conquest && rules_->conquest.valid) {
        add(rules_->conquest.vehicles, -1, -1);
        for (const TcFlag& f : rules_->conquest.flags) {
            for (size_t c = 0u; c < cps_.size(); ++c) if (distance_sq(cps_[c].def.pos, f.pos) < 4.0f) add(f.vehicles, static_cast<int32_t>(c), -1);
        }
    } else if (rush && tc_rush().valid) {
        for (size_t s = 0u; s < tc_rush().stages.size(); ++s) add(tc_rush().stages[s].vehicles, -1, static_cast<int32_t>(s));
    } else if (match_config_.mode == GameMode::SquadDeathmatch && !tc_deathmatch().vehicles.empty()) {
        places.push_back({ &tc_deathmatch().vehicles.front(), -1, -1 });
    }
    const TcWheelData& all = assets::TcWheels();
    float wide = 0.0f;
    std::vector<Vec3> starts;
    const auto foot = [this](const Vec3& at) { // where it touches the ground
        const float floor = terrain_.valid() ? collider_.SampleSupportHeight(terrain_, at.x, at.z, at.y + 0.4f, 0.8f) : at.y;
        return Vec3{ at.x, std::fabs(floor - at.y) < 1.5f ? floor : at.y, at.z };
    };
    for (const Place& p : places) {
        const TcWheelSpec* spec = all.Find(p.at->vehicle);
        if (!spec) continue;
        const bool stands = spec->armour == TcArmour::Stand;
        VehicleEntity v;
        v.kind = kind_of(*spec);
        v.template_name = p.at->vehicle;
        v.team = p.at->team;
        assign_vehicle_mesh(v, level);
        if (v.body_mesh_id < 0) continue;
        if (stands) {
            AABB all_of_it = level.meshes[static_cast<size_t>(v.body_mesh_id)].bounds;
            if (v.turret_mesh_id >= 0) {
                const AABB& top = level.meshes[static_cast<size_t>(v.turret_mesh_id)].bounds;
                all_of_it.expand(top.min_pt + v.turret_offset);
                all_of_it.expand(top.max_pt + v.turret_offset);
            }
            v.obb_half_extents = { 0.45f, std::max(0.4f, 0.5f * all_of_it.max_pt.y), 0.45f }; // it turns: as wide as it is deep
            v.collision_radius = 0.7f;
        }
        v.id = static_cast<int32_t>(vehicles_.size());
        v.pos = foot(p.at->pos) + Vec3{ 0.0f, v.ground_offset_y + 0.02f, 0.0f };
        v.spawn_pos = v.pos;
        v.yaw = v.spawn_yaw = v.turret_yaw = p.at->yaw;
        v.grounded = true;
        if (is_fixed_wing_kind(v.kind)) v.init_basis_from_yaw_pitch(v.yaw, 0.0f, 0.0f); // everything else turns by its yaw: with a basis it would point for ever as it was parked
        init_vehicle_ammo(v);

        TcWheel w;
        w.at_flag = p.flag;
        w.stage = p.stage;
        w.first = p.at->first_s;
        w.most = p.at->most;
        if (p.at->first_most_s > w.first) w.first = lerp(w.first, p.at->first_most_s, next_f01(main_rng_));
        w.back_min = std::max(5.0f, p.at->back_s);
        w.back_max = std::max(w.back_min, p.at->back_most_s);
        w.no = static_cast<uint8_t>(spec - all.specs.data());
        std::array<TcWheelMake, 2> makes;
        TcWheelMake& m = makes[v.team == 2 ? 1u : 0u];
        m.there = true;
        m.entity = v;
        m.spec = spec;
        m.no = w.no;
        const LoadedMesh& body = level.meshes[static_cast<size_t>(v.body_mesh_id)];
        m.moved = body.has_skin_post_transform;
        if (m.moved) m.move = body.skin_post_transform;
        vehicles_.push_back(v);
        wheels_.push_back(std::move(w));
        makes_.push_back(std::move(makes));
        const uint32_t vi = static_cast<uint32_t>(vehicles_.size()) - 1u;
        tc_wheel_as_new(vi, wheels_[vi].first > 0.0f ? 0 : tc_wheel_owner(vi));
        vehicles_[vi].respawn_timer = wheels_[vi].first;
        if (!is_aircraft_kind(v.kind) && v.kind != VehicleKind::Boat && !stands) {
            starts.push_back(p.at->pos);
            wide = std::max(wide, spec->armour == TcArmour::Tank ? 1.85f : 1.55f);
        }
    }
    if (vehicles_.empty()) return;
    if (match_config_.mode == GameMode::SquadDeathmatch) {
        for (const TcVehiclePlace& p : tc_deathmatch().vehicles) {
            wheel_spots_.push_back({ foot(p.pos) + Vec3{ 0.0f, vehicles_[0].ground_offset_y + 0.02f, 0.0f }, p.yaw, -1 });
            starts.push_back(p.pos);
        }
    }
    aboard_.assign(static_cast<size_t>(army_.capacity) + 1u, TcAboard{});
    road_home_ = { -1, -1 };
    if (starts.empty()) return;

    // The streets inside of the ground of either side
    std::vector<const TcArea*> grounds;
    if (rush) for (const TcRushStage& s : tc_rush().stages) for (const TcArea& a : s.combat) grounds.push_back(&a);
    else if (!wheel_spots_.empty()) grounds.push_back(&tc_deathmatch().combat);
    else for (const TcArea& a : tc_conquest().combat) grounds.push_back(&a);
    float half = 0.0f;
    for (const Vec3& s : starts) half = std::max(half, std::max(std::fabs(s.x), std::fabs(s.z)));
    for (const TcArea* a : grounds) for (const Vec2& p : a->outline) half = std::max(half, std::max(std::fabs(p.x), std::fabs(p.y)));
    const auto open = [&](float x, float z) { return std::any_of(grounds.begin(), grounds.end(), [&](const TcArea* a) { return a->Contains(x, z); }); };
    const auto on_all = [this](uint32_t n, const std::function<void(uint32_t)>& job) {
        pool_->parallel_for(n, 4u, [&](uint32_t, uint32_t b, uint32_t e) { for (uint32_t k = b; k < e; ++k) job(k); });
    };
    roads_.BuildFrom(terrain_, collider_, starts, half + 6.0f, 2.0f, wide, 1.0f, open, on_all);
    for (const RuntimeControlPoint& cp : cps_) road_goal_.push_back(rush || roads_.Empty() ? -1 : roads_.AddGoal(cp.def.pos, 45.0f));
    if (rush && !roads_.Empty()) for (uint32_t m = 0u; m < rush_mcom_count_; ++m) crate_goal_.push_back(roads_.AddGoal(rush_mcoms_[m].state.pos, 45.0f));
    if (!wheel_spots_.empty()) { // no flags: the quarters of the town are what it drives to
        for (TcWheelSpot& s : wheel_spots_) s.goal = roads_.Empty() ? -1 : roads_.AddGoal(s.pos, 12.0f);
        for (const TcArea& zone : tc_deathmatch().zones) {
            Vec3 middle{ 0.0f, zone.y0, 0.0f };
            for (const Vec2& p : zone.outline) middle = middle + Vec3{ p.x, 0.0f, p.y } * (1.0f / static_cast<float>(zone.outline.size()));
            if (!roads_.Empty()) road_goal_.push_back(roads_.AddGoal(middle, 30.0f));
        }
        for (const TcWheelSpot& s : wheel_spots_) road_goal_.push_back(s.goal);
        tc_wheel_elsewhere(0u);
        return;
    }
    for (size_t i = 0u; i < wheels_.size(); ++i) wheels_[i].home = roads_.Empty() ? -1 : roads_.AddGoal(vehicles_[i].spawn_pos, 12.0f);
}

// The vehicle that is nobody's comes back at whichever of its places chance picks
void WarSimulation::Impl::tc_wheel_elsewhere(uint32_t vi) {
    const TcWheelSpot& s = wheel_spots_[next_u64(main_rng_) % wheel_spots_.size()];
    VehicleEntity& e = makes_[vi][0].entity;
    e.pos = e.spawn_pos = vehicles_[vi].spawn_pos = s.pos;
    e.yaw = e.spawn_yaw = e.turret_yaw = s.yaw;
    wheels_[vi].home = s.goal;
}

// Squad Deathmatch has no flags: from one quarter to another, the near ones rather than the far ones
void WarSimulation::Impl::tc_wheel_roams(uint32_t vi) {
    const VehicleEntity& v = vehicles_[vi];
    TcWheel& w = wheels_[vi];
    const Vec3 at = v.pos - Vec3{ 0.0f, v.ground_offset_y, 0.0f };
    float best = -1e9f, way = 0.0f;
    int32_t pick = -1;
    for (const int32_t goal : road_goal_) {
        const float left = goal >= 0 && goal != w.goal ? roads_.Left(goal, at) : -1.0f;
        if (left < 25.0f) continue;
        const float score = next_f01(main_rng_) - 0.004f * left;
        if (score > best) { best = score; way = left; pick = goal; }
    }
    w.flag = -1;
    w.goal = pick;
    w.plan = TcWheelPlan::Goes;
    w.plan_s = 0.0f;
    w.patrol = 5.0f + 0.25f * way; // time to get there and to look around
}

// Whether another one may come: in Rush only for the stage that is fought for, and not while as many of its kind are out as TC allows
bool WarSimulation::Impl::tc_wheel_due(uint32_t vi) const {
    const TcWheel& w = wheels_[vi];
    if (w.stage >= 0 && (static_cast<uint32_t>(w.stage) != tc_next_base() || !tc_base_open())) return false;
    uint32_t out = 0u;
    for (size_t o = 0u; o < wheels_.size() && w.most > 0u; ++o) if (o != vi && !vehicles_[o].is_wreck && wheels_[o].no == w.no) ++out;
    return w.most == 0u || out < w.most;
}

// In Rush the vehicles of the attackers go for the stations that still stand, and those of the defenders wait before them
void WarSimulation::Impl::tc_wheel_choose_crate(uint32_t vi) {
    VehicleEntity& v = vehicles_[vi];
    TcWheel& w = wheels_[vi];
    const Vec3 foot = v.pos - Vec3{ 0.0f, v.ground_offset_y, 0.0f };
    float best = -1e9f;
    int32_t pick = -1;
    for (uint32_t m = 0u; m < rush_mcom_count_ && m < crate_goal_.size() && tc_base_open(); ++m) {
        const auto& crate = rush_mcoms_[m].state;
        if (crate_goal_[m] < 0 || crate.sector != rush_sector_ || crate.state > 1u) continue; // blown up
        const float left = roads_.Left(crate_goal_[m], foot);
        if (left < 0.0f) continue;
        const float score = 0.9f * next_f01(main_rng_) - 0.0045f * left - (crate_goal_[m] == w.goal ? 0.6f : 0.0f);
        if (score > best) { best = score; pick = static_cast<int32_t>(m); }
    }
    w.patrol = 0.0f;
    w.flag = -1;
    w.goal = pick >= 0 ? crate_goal_[static_cast<size_t>(pick)] : -1;
    w.plan = TcWheelPlan::Goes;
    w.plan_s = 0.0f;
}

// Panes, chairs and crates in the way of one that rolls
void WarSimulation::Impl::tc_wheels_touch(const std::function<bool(const Vec3&)>& goes_on) {
    for (size_t vi = 0u; vi < std::min(wheels_.size(), vehicles_.size()); ++vi) {
        const VehicleEntity& v = vehicles_[vi];
        const auto& box = wheels_[vi].box;
        if (v.is_wreck || !v.grounded || length_sq(v.vel) < 1.0f) continue;
        const float end = (dot(v.vel, box.z) >= 0.0f ? 1.0f : -1.0f) * (box.half.z - 0.4f);
        for (const float side : { -0.65f, 0.0f, 0.65f }) {
            const Vec3 at = box.at + box.z * end + box.x * (side * box.half.x);
            destruction_.Touch({ at.x, v.pos.y - v.ground_offset_y, at.z }, 0.9f, 2.2f, v.vel, goes_on);
        }
    }
}

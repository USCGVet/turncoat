// TC's game modes: where everybody deploys, how flags and M-COM stations change hands, what a round costs and when it is over.
// Conquest, Rush, Squad Rush, Team Deathmatch and Squad Deathmatch by the numbers and places in the game's own files (TcRules).
// Member functions of WarSimulation::Impl, included at the end of war_simulation.cpp after tc_match.inl. TC maps only.

namespace {

constexpr float kSpotRest = 4.0f;       // s before somebody else deploys on the same spot
constexpr float kSpotApart = 1.1f;      // m between two spots
constexpr float kCrateNear = 1.45f;     // m from the middle of an M-COM station where a bot stops to use it
constexpr int32_t kSandboxTickets = 999;

// Around a flag TC has drawn no outline for
TcArea round_area(const Vec3& at, float radius) {
    TcArea a;
    for (int k = 0; k < 16; ++k) {
        const float t = kTwoPi * static_cast<float>(k) / 16.0f;
        a.outline.push_back({ at.x + std::cos(t) * radius, at.z + std::sin(t) * radius });
    }
    a.y0 = at.y;
    a.height = 4.0f;
    return a;
}

float flat_distance(const Vec3& a, const Vec3& b) {
    const float dx = a.x - b.x, dz = a.z - b.z;
    return std::sqrt(dx * dx + dz * dz);
}

// Where the bots go for a flag: to its pole, or to the middle of the ground that counts if the pole stands outside of that. In the ticket
// hall of the subway it stands just north of it: whoever comes from the north would stop there and take nothing, however many they are,
// while those from the south are on the ground that counts before they get to the pole. A few find room at the pole and spread from there.
// `inwards`: 0 = to the pole, 1 = to the middle.
uint32_t flag_node(const RuntimeNavGraph& nav, const Vec3& pole, const TcArea& area, float inwards) {
    const uint32_t at_pole = nav.find_nearest_node_3d(pole.x, pole.y, pole.z, true);
    if (inwards <= 0.0f || area.Empty() || area.Contains(pole.x, pole.z)) return at_pole;
    float twice = 0.0f, x = 0.0f, z = 0.0f; // seen from the pole
    for (size_t k = 0u, last = area.outline.size() - 1u; k < area.outline.size(); last = k++) {
        const Vec2 a{ area.outline[last].x - pole.x, area.outline[last].y - pole.z }, b{ area.outline[k].x - pole.x, area.outline[k].y - pole.z };
        const float cross = a.x * b.y - b.x * a.y;
        twice += cross;
        x += (a.x + b.x) * cross;
        z += (a.y + b.y) * cross;
    }
    if (std::fabs(twice) < 1.0f) return at_pole;
    const Vec3 there{ pole.x + inwards * x / (3.0f * twice), pole.y, pole.z + inwards * z / (3.0f * twice) };
    const uint32_t node = nav.find_nearest_node_3d(there.x, there.y, there.z, true);
    return node < nav.num_nodes() && area.Contains(nav.node_x[node], nav.node_z[node]) ? node : at_pole;
}

} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// What stands where in this mode
// ---------------------------------------------------------------------------------------------------------------------

const TcRushRules& WarSimulation::Impl::tc_rush() const {
    return match_config_.mode == GameMode::SquadRush ? rules_->squad_rush : rules_->rush;
}

// Domination has only the places of it: spawn points, zones, the edge of the map
const TcDeathmatchRules& WarSimulation::Impl::tc_deathmatch() const {
    if (match_config_.mode == GameMode::Domination) return rules_->domination_places;
    if (match_config_.mode == GameMode::GunMaster && rules_->gun_master.places.valid) return rules_->gun_master.places;
    return match_config_.mode == GameMode::SquadDeathmatch ? rules_->squad_deathmatch : rules_->team_deathmatch;
}

// The map as it stands in a mode
uint8_t WarSimulation::Impl::tc_stage_bit(uint32_t stage) const { return TcModeBit(match_config_.mode, stage); }

bool WarSimulation::Impl::tc_on_the_field(uint32_t who) const {
    if (who == me_) return tc_is_up(me_) && player_.in_vehicle_idx < 0;
    return tc_is_up(who);
}

void WarSimulation::Impl::tc_show_mode(uint8_t bit) {
    if (destruction_.Empty()) collider_.SetGameMode(bit);
    else destruction_.SetGameMode(bit);
}

bool WarSimulation::Impl::tc_load_level(const LoadedLevel& level) {
    if (later_fields_.valid()) later_fields_.wait();
    later_fields_ = {};
    tc_close_ways();
    first_roads_ = {};
    tc_navs_.clear();
    nav_mode_ = 0u;
    crate_objects_.clear();
    for (const McomObjects& o : level.mcoms) {
        CrateObjects c{ o, {} };
        for (size_t k = 0u; k < o.lamps.size(); ++k) if (o.lamps[k] >= 0) c.lamp_at[k] = level.static_placements[static_cast<size_t>(o.lamps[k])].pos;
        if (o.station >= 0) crate_objects_.push_back(c);
    }
    flag_cloths_ = level.flags;
    nav_source_ = TcNavSource(level);
    level_smokes_ = level.smokes;
    level_hurts_ = level.hurts;
    level_wrecks_ = WrecksOf(level);
    nav_bars_.clear();
    for (const DestructibleBarricade& b : barricades_) nav_bars_.push_back({ b.placement_idx, b.center, b.aabb_min, b.aabb_max });

    tc_level_cps_.clear();
    for (const ControlPointDef& def : level.control_points) if (tc_level_cps_.size() < kMaxControlPoints) tc_level_cps_.push_back(def);
    if (tc_level_cps_.empty()) { // a level without flags
        const float r = terrain_.valid() ? terrain_.world_size_x * 0.25f : 220.0f;
        for (int k = 0; k < 4; ++k) {
            ControlPointDef def;
            def.name = k == 0 ? "US BASE" : (k == 3 ? "RU BASE" : (k == 1 ? "ALPHA" : "BRAVO"));
            def.pos = { (static_cast<float>(k) / 1.5f - 1.0f) * r, 0.0f, (static_cast<float>(k) / 1.5f - 1.0f) * r * 0.5f };
            if (terrain_.valid()) def.pos.y = terrain_.sample_height(def.pos.x, def.pos.z);
            def.radius = 12.0f;
            def.initial_team = k == 0 ? 1 : (k == 3 ? 2 : 0);
            tc_level_cps_.push_back(def);
        }
    }
    tc_layout_ = level.control_points.empty() && rules_->team_deathmatch.valid; // a map for deathmatches only
    for (const TcFlag& f : rules_->Flags().flags) {
        for (const ControlPointDef& def : tc_level_cps_) tc_layout_ = tc_layout_ || distance_sq(f.pos, def.pos) < 1.0f;
    }
    return tc_load_mode();
}

// The floor bots walk on, one per state of the map. Building one takes a moment, so both of Rush's are made beforehand.
bool WarSimulation::Impl::tc_use_nav(uint8_t bit) {
    if (nav_mode_ == bit && nav_.valid()) return true;
    if (later_fields_.valid()) later_fields_.wait(); // it may still be reading one of them
    if (nav_mode_ != 0u) tc_navs_[nav_mode_] = std::move(nav_);
    nav_ = RuntimeNavGraph{};
    nav_mode_ = bit;
    const auto it = tc_navs_.find(bit);
    if (it != tc_navs_.end()) {
        nav_ = std::move(it->second);
        tc_navs_.erase(it);
    } else {
        nav_.BuildSubwayMultiLayer(nav_source_, terrain_, collider_, nav_bars_, nullptr);
        nav_.FindSmallRooms(collider_);
    }
    return nav_.valid();
}

bool WarSimulation::Impl::tc_load_mode() {
    match_config_.mode = ModeOnMap(map_name_, match_config_.mode);
    tc_read_gun_levels();
    if (static_cast<uint32_t>(player_.team) > sides()) player_.team = UniformOf(static_cast<uint32_t>(player_.team));
    if (later_fields_.valid()) later_fields_.wait();
    later_fields_ = {};
    tc_close_ways();
    rush_sector_ = 0u;
    match_ = TcMatch{};
    for_turns([&] {
        outside_s_ = -1.0f;
        tc_messages_.clear();
        objectives_ = TcObjectiveList{ objectives_.number };
        tooltip_ = TcTooltip{ tooltip_.number };
    });
    destruction_.Reset();
    falling_trees_.Clear();
    leaves_.Reset();
    const uint8_t bit = tc_stage_bit(0u);
    std::shared_ptr<const StaticCollider> later; // the walls of the bases to come
    if (bit == kModeBitRush) {
        tc_show_mode(kModeBitRushLater);
        tc_use_nav(kModeBitRushLater);
        later = std::make_shared<const StaticCollider>(collider_);
    }
    tc_show_mode(bit);
    tc_find_lookout();
    for (const PieceMaskState& m : destruction_.Masks()) leaves_.Tear(m.placement_idx, m.hidden); // bushes that were broken before the round
    match_.stage_bit = bit;
    level_moves_.Reset(bit);
    tc_reset_power();
    smoke_banks_.clear();
    for (const LevelSmoke& s : level_smokes_) if ((s.modes & bit) != 0u) smoke_banks_.push_back(s);
    if (!tc_use_nav(bit)) return false;
    nav_.reset_cleared_placements();

    tc_lay_out_flags();
    rush_mcom_count_ = 0u;
    if (IsRushMode(match_config_.mode)) init_rush_layout();
    else sync_rush_mcom_colliders();
    for (uint32_t m = 0u; m < rush_mcom_count_; ++m) { // each on the floor of its own stage
        RuntimeRushMcom& rm = rush_mcoms_[m];
        const auto it = tc_navs_.find(tc_stage_bit(rm.state.sector));
        const RuntimeNavGraph& floor = it == tc_navs_.end() ? nav_ : it->second;
        rm.nav_node = floor.find_nearest_node_3d(rm.state.pos.x, rm.state.pos.y, rm.state.pos.z, true);
    }
    tc_lay_out_spawns();
    tc_ready_ways();

    if (bit == kModeBitRush && match_config_.bot_count > 0u && rush_mcom_count_ > 0u) {
        // The routes for the bases to come, while the first one is being fought over
        const RuntimeNavGraph& floor = tc_navs_.at(kModeBitRushLater);
        std::vector<uint32_t> goals, from;
        tc_rush_goals(kModeBitRushLater, floor, goals, from);
        std::vector<float> reach;
        for (const uint32_t g : goals) reach.push_back(tc_hold_reach(g));
        later_fields_ = std::async(std::launch::async, [&floor, goals, from, reach, later, in_lines = tc_in_lines()] {
            NavGoalFields f;
            f.Build(floor, goals, 4u, from, std::vector<uint8_t>(goals.size(), uint8_t{ 1u }), reach, later.get());
            if (in_lines) f.AddFarSpots(floor, kFrontMost, kFarPlaces);
            return f;
        });
    }
    return true;
}

// Operation 925 has no camera that sees the building. There the deploy screen looks from the place with the most room before it, of
// all those where people come in on the storey that has the most of them.
void WarSimulation::Impl::tc_find_lookout() {
    constexpr float kFar = 30.0f; // m; what lies behind that makes no view any wider
    lookout_.clear();
    if (!rules_->views.any.empty()) return;
    const std::vector<TcSpawnPoint>& places = rules_->team_deathmatch.spawns;
    const auto beside = [&](const TcSpawnPoint& s) { return std::count_if(places.begin(), places.end(), [&](const TcSpawnPoint& o) { return std::fabs(o.pos.y - s.pos.y) < 1.5f; }); };
    std::ptrdiff_t most = 0;
    for (const TcSpawnPoint& s : places) most = std::max<std::ptrdiff_t>(most, beside(s));
    float widest = 0.0f;
    for (const TcSpawnPoint& s : places) {
        if (beside(s) < most) continue;
        const Vec3 eye = s.pos + Vec3{ 0.0f, 2.1f, 0.0f };
        for (uint32_t k = 0u; k < 24u; ++k) {
            const float yaw = static_cast<float>(k) * kPi / 12.0f;
            float room = 0.0f;
            for (int ray = -4; ray <= 4; ++ray) {
                const float a = yaw + 0.16f * static_cast<float>(ray);
                float t = 1.0f;
                Vec3 n{};
                room += collider_.RaycastSegment(eye, eye + Vec3{ std::sin(a), -0.03f, std::cos(a) } * kFar, t, n) ? std::sqrt(t) : 1.0f;
            }
            if (room <= widest) continue;
            widest = room;
            lookout_.assign(1u, { eye, normalize(Vec3{ std::sin(yaw), -0.1f, std::cos(yaw) }), 0 });
        }
    }
}

// A deathmatch zone goes through every storey, but its middle lies on one of those where people appear. A storey without such a
// place gets a middle of its own, or nobody would ever go there: the upper floor of a house, a roof.
void WarSimulation::Impl::tc_add_upper_floors(const TcArea& zone) {
    constexpr float kApart = 2.5f, kStep = 0.5f; // m between two storeys; of height looked at together
    constexpr uint32_t kLeast = 250u;            // places to stand
    const TcDeathmatchRules& dm = tc_deathmatch();
    std::map<int32_t, uint32_t> tall; // how much floor there is at each height
    const auto inside = [&](uint32_t n) {
        const Vec3 p{ nav_.node_x[n], nav_.node_y[n], nav_.node_z[n] };
        return zone.Contains(p) && dm.combat.Contains(p);
    };
    for (uint32_t n = 0u; n < nav_.num_nodes(); ++n) if (inside(n)) ++tall[static_cast<int32_t>(std::floor(nav_.node_y[n] / kStep))];
    const auto floor_at = [&](int32_t from, int32_t to) {
        uint32_t sum = 0u;
        for (int32_t k = from; k <= to; ++k) if (const auto it = tall.find(k); it != tall.end()) sum += it->second;
        return sum;
    };
    for (const auto& [k, much] : tall) {
        const float y = (static_cast<float>(k) + 0.5f) * kStep;
        const uint32_t here = floor_at(k - 1, k + 1);
        // A storey, not a slope: next to nothing just above and below it
        if (here < kLeast || much < floor_at(k - 1, k - 1) || much <= floor_at(k + 1, k + 1) || 4u * floor_at(k - 4, k - 2) > here || 4u * floor_at(k + 2, k + 4) > here) continue;
        if (std::any_of(dm.spawns.begin(), dm.spawns.end(), [&](const TcSpawnPoint& s) { return zone.Contains(s.pos) && std::fabs(s.pos.y - y) < kApart; })) continue;
        if (cps_.size() >= kMaxControlPoints) return;
        Vec3 mid{};
        float count = 0.0f;
        const auto on_it = [&](uint32_t n) { return std::fabs(nav_.node_y[n] - y) < kStep && inside(n); };
        for (uint32_t n = 0u; n < nav_.num_nodes(); ++n) if (on_it(n)) { mid += Vec3{ nav_.node_x[n], 0.0f, nav_.node_z[n] }; count += 1.0f; }
        mid = mid / std::max(1.0f, count);
        uint32_t best = RuntimeNavGraph::kInvalidNode;
        float least = 1e9f;
        for (uint32_t n = 0u; n < nav_.num_nodes(); ++n) {
            const float d = flat_distance(mid, { nav_.node_x[n], 0.0f, nav_.node_z[n] });
            if (d < least && on_it(n)) { least = d; best = n; }
        }
        if (best >= nav_.num_nodes()) continue;
        RuntimeControlPoint cp;
        cp.def.name = "SECTOR " + std::to_string(cps_.size() + 1u);
        cp.def.pos = { nav_.node_x[best], nav_.node_y[best], nav_.node_z[best] };
        cp.def.radius = 12.0f;
        cp.nav_node = best;
        // In a town that is a flat roof at the end of one narrow staircase, where a crowd gets stuck; the storeys of Close Quarters
        // are as wide as the ground floor
        if (TcPackOf(map_name_) != 2) cp.few = std::max(3u, here / 60u);
        cps_.push_back(std::move(cp));
    }
}

// Where the bots go for that flag, see flag_node
Vec3 WarSimulation::Impl::tc_goal_of(const RuntimeControlPoint& cp) const {
    if (!tc_crowded() || cp.nav_node >= nav_.num_nodes()) return cp.def.pos;
    const Vec3 at{ nav_.node_x[cp.nav_node], cp.def.pos.y, nav_.node_z[cp.nav_node] };
    return flat_distance(at, cp.def.pos) > 5.0f ? at : cp.def.pos;
}

// Flags and bases; in a deathmatch, the parts of the map the squads roam.
void WarSimulation::Impl::tc_lay_out_flags() {
    cps_.clear();
    tc_zones_.clear();
    if (IsDeathmatchMode(match_config_.mode) && tc_layout_ && tc_deathmatch().valid) {
        const TcDeathmatchRules& dm = tc_deathmatch();
        for (size_t k = 0u; k < dm.zones.size() && cps_.size() < kMaxControlPoints; ++k) {
            const Vec2 c = dm.zones[k].Center();
            // At the height of the closest place somebody deploys
            float y = dm.zones[k].y0, best = 1e9f;
            for (const TcSpawnPoint& s : dm.spawns) {
                const float d = (s.pos.x - c.x) * (s.pos.x - c.x) + (s.pos.z - c.y) * (s.pos.z - c.y);
                if (d < best) { best = d; y = s.pos.y; }
            }
            const uint32_t node = nav_.find_nearest_node_3d(c.x, y, c.y, true);
            if (node >= nav_.num_nodes()) continue;
            RuntimeControlPoint cp;
            cp.def.name = "SECTOR " + std::to_string(cps_.size() + 1u);
            cp.def.pos = { nav_.node_x[node], nav_.node_y[node], nav_.node_z[node] };
            cp.def.radius = 12.0f;
            cp.nav_node = node;
            cps_.push_back(std::move(cp));
        }
        for (const TcArea& zone : dm.zones) tc_add_upper_floors(zone);
        tc_zones_.resize(cps_.size());
        if (!cps_.empty()) return;
    }
    for (const ControlPointDef& def : tc_level_cps_) {
        RuntimeControlPoint cp;
        cp.def = def;
        cp.owner_team = clamp_val(def.initial_team, 0, 2);
        cp.capture_progress = cp.owner_team == 1 ? 1.0f : (cp.owner_team == 2 ? -1.0f : 0.0f);
        TcZone z;
        if (!def.unable_to_change_team) {
            for (const TcFlag& f : tc_conquest().flags) if (distance_sq(f.pos, def.pos) < 1.0f) z.area = f.area;
            if (z.area.Empty()) z.area = round_area(def.pos, std::max(5.0f, def.radius));
            z.x0 = z.z0 = 1e9f;
            z.x1 = z.z1 = -1e9f;
            for (const Vec2& p : z.area.outline) {
                z.x0 = std::min(z.x0, p.x);
                z.x1 = std::max(z.x1, p.x);
                z.z0 = std::min(z.z0, p.y);
                z.z1 = std::max(z.z1, p.y);
            }
        }
        cp.nav_node = flag_node(nav_, def.pos, z.area, tc_flag_inwards());
        tc_zones_.push_back(std::move(z));
        cps_.push_back(std::move(cp));
    }
}

void WarSimulation::Impl::tc_lay_out_rush() {
    const TcRushRules& r = tc_rush();
    rush_total_sectors_ = static_cast<uint8_t>(std::min<size_t>(r.stages.size(), rush_atk_spawns_.size()));
    rush_mcom_count_ = 0u;
    for (RuntimeRushMcom& rm : rush_mcoms_) rm = RuntimeRushMcom{};
    for (uint8_t s = 0u; s < rush_total_sectors_; ++s) {
        const TcRushStage& stage = r.stages[s];
        for (uint8_t k = 0u; k < stage.crates.size() && rush_mcom_count_ < rush_mcoms_.size(); ++k) {
            RuntimeRushMcom& rm = rush_mcoms_[rush_mcom_count_++];
            rm.state.pos = stage.crates[k].pos;
            rm.state.yaw = stage.crates[k].yaw;
            rm.state.sector = s;
            rm.state.index = k;
            rm.state.label[0] = static_cast<char>('A' + k);
            for (size_t o = 0u; o < crate_objects_.size(); ++o) {
                const McomObjects& ids = crate_objects_[o].ids;
                if ((ids.modes & tc_stage_bit(s)) != 0u && ids.stage == s && ids.index == k) rm.objects = static_cast<int32_t>(o);
            }
        }
        if (!stage.spawns[0].empty()) rush_atk_spawns_[s] = stage.spawns[0].front().pos;
        if (!stage.spawns[1].empty()) rush_def_spawns_[s] = stage.spawns[1].front().pos;
    }
    sync_rush_mcom_colliders();
    tc_dress_crates();
}

// A lamp of TC's charges is lit for the second half of every second.
static bool ChargeLampLit(float fuse_s, float fuse_left) {
    const float t = std::fmod(std::max(0.0f, fuse_s - fuse_left), 1.0f);
    return t >= 0.499f || t < 0.049f;
}

// The stations as they stand in the level: charges and red lamps are on those that are armed.
void WarSimulation::Impl::tc_dress_crates() {
    for (uint32_t m = 0u; m < rush_mcom_count_; ++m) {
        const RuntimeRushMcom& rm = rush_mcoms_[m];
        if (rm.objects < 0) continue;
        const McomObjects& o = crate_objects_[static_cast<size_t>(rm.objects)].ids;
        const bool armed = rm.state.state == 1u;
        const uint64_t unseen = ChargeLampLit(tc_rush().fuse_s, rm.state.fuse_timer) ? 1ull : 2ull;
        for (const int32_t c : o.charges) if (c >= 0) destruction_.Show(static_cast<uint32_t>(c), armed);
        for (const int32_t l : o.lamps) if (l >= 0) destruction_.Show(static_cast<uint32_t>(l), armed, unseen);
    }
}

void WarSimulation::Impl::tc_fill_lights(RenderFrameData& out) const {
    for (uint32_t m = 0u; m < rush_mcom_count_; ++m) {
        const RuntimeRushMcom& rm = rush_mcoms_[m];
        if (rm.objects < 0 || rm.state.state != 1u || !ChargeLampLit(tc_rush().fuse_s, rm.state.fuse_timer)) continue;
        for (const Vec3& at : crate_objects_[static_cast<size_t>(rm.objects)].lamp_at) {
            if (at.y != 0.0f) out.point_lights.push_back({ at, 4.0f, { 1.0f, 0.0f, 0.0f }, 3.0f });
        }
    }
}

// Where the bots of a state of the map may want to go, and where they come from.
void WarSimulation::Impl::tc_rush_goals(uint8_t bit, const RuntimeNavGraph& floor, std::vector<uint32_t>& goals, std::vector<uint32_t>& from) const {
    goals.clear();
    for (uint32_t m = 0u; m < rush_mcom_count_; ++m) {
        const RuntimeRushMcom& rm = rush_mcoms_[m];
        if (tc_stage_bit(rm.state.sector) != bit || rm.nav_node >= floor.num_nodes()) continue;
        if (std::find(goals.begin(), goals.end(), rm.nav_node) == goals.end()) goals.push_back(rm.nav_node);
    }
    from = goals;
    for (uint32_t s = 0u; s < rush_total_sectors_ && s < rush_atk_spawns_.size(); ++s) {
        if (tc_stage_bit(s) != bit) continue;
        for (const Vec3& p : { rush_atk_spawns_[s], rush_def_spawns_[s] }) from.push_back(floor.find_nearest_node_3d(p.x, p.y, p.z, true));
    }
}

// The floor has changed under everybody's feet: whatever refers to its nodes starts afresh.
void WarSimulation::Impl::tc_nav_changed() {
    OnAllCores(workers_.size(), [&](size_t w) { workers_[w].astar.init(nav_.num_nodes()); });
    tc_find_shores();
    for (size_t c = 0u; c < cps_.size(); ++c) cps_[c].nav_node = flag_node(nav_, cps_[c].def.pos, c < tc_zones_.size() ? tc_zones_[c].area : TcArea{}, tc_flag_inwards());
    for (uint32_t m = 0u; m < rush_mcom_count_; ++m) {
        RuntimeRushMcom& rm = rush_mcoms_[m];
        if (tc_stage_bit(rm.state.sector) == nav_mode_) rm.nav_node = nav_.find_nearest_node_3d(rm.state.pos.x, rm.state.pos.y, rm.state.pos.z, true);
    }
    for (const DestructibleBarricade& b : barricades_) if (b.destroyed) nav_.mark_placement_cleared(b.placement_idx);
    if (influence_.Valid()) build_flow_field();
    // In Rush the flags are nobody's goal: until everybody has made up their own mind they make for the stations that count now
    std::array<int32_t, 2> stations{ -1, -1 };
    if (IsRushMode(match_config_.mode)) {
        uint32_t found = 0u;
        for (uint32_t m = 0u; m < rush_mcom_count_ && found < stations.size(); ++m) {
            const RuntimeRushMcom& rm = rush_mcoms_[m];
            if (rm.state.sector == rush_sector_ && rm.state.state != 2u && rm.nav_node < nav_.num_nodes()) stations[found++] = static_cast<int32_t>(m);
        }
        if (found == 1u) stations[1] = stations[0];
    }
    for (SquadState& sq : squads_) {
        const int32_t station = stations[static_cast<size_t>(&sq - squads_.data()) & 1u];
        sq.target_cp_idx = cps_.empty() ? 0u : sq.target_cp_idx % static_cast<uint32_t>(cps_.size());
        sq.goal_nav_node = station >= 0 ? rush_mcoms_[static_cast<size_t>(station)].nav_node
                                        : (cps_.empty() || IsRushMode(match_config_.mode) ? RuntimeNavGraph::kInvalidNode : cps_[sq.target_cp_idx].nav_node);
        sq.target_mcom_idx = station;
        sq.approach = 0u;
        sq.approach_due = false;
        sq.order_age = 1e9f;
        sq.flank_reached = true;
    }
    for (uint32_t i = 0u; i < army_.active_count; ++i) {
        if (army_.alive[i] == 0u) continue;
        army_.nav_node[i] = nav_.find_nearest_node_3d(army_.pos_x[i], army_.pos_y[i], army_.pos_z[i], true);
        army_.goal_node[i] = RuntimeNavGraph::kInvalidNode;
        army_.wp_count[i] = army_.wp_index[i] = 0u;
        army_.hold_spot[i] = 0xFFu;
        army_.hold_timer[i] = 0.0f;
        army_.route_variant[i] = static_cast<uint8_t>(IsRushMode(match_config_.mode) ? next_u64(army_.rng_state[i]) % NavGoalFields::kVariants : 0u);
    }
    for_turns([&] { squad_order_goal_nav_ = RuntimeNavGraph::kInvalidNode; });
    assault_waves_ = {};
    cmd_seen_.clear();
    rush_picture_ = 0u;
    theater_cmd_timer_ = 2.5f; // the commanders think again at once
}

// ---------------------------------------------------------------------------------------------------------------------
// Standing guard
// ---------------------------------------------------------------------------------------------------------------------

// Which ways the other side may come to each objective: the last stretch of every road from where they set out. `only`: one
// goal and side after the other, 2 * goal + side, when the roads have changed in the middle of a round.
void WarSimulation::Impl::tc_plan_guards(int32_t only) {
    const std::vector<uint32_t>& goals = goal_fields_.Goals();
    const auto node_at = [&](const Vec3& p) { return nav_.find_nearest_node_3d(p.x, p.y, p.z, true); };
    for (uint32_t side = 0u; side < 2u; ++side) {
        std::vector<TcGuardPlan>& plans = tc_guards_[side];
        if (only < 0) plans.assign(goal_fields_.Valid() ? goals.size() : 0u, {});
        const int32_t enemy = side == 0u ? 2 : 1;
        OnAllCores(plans.size(), [&](size_t g) {
            const int32_t gf = static_cast<int32_t>(g);
            if (only >= 0 && only != 2 * gf + static_cast<int32_t>(side)) return;
            std::vector<uint32_t> from;
            if (IsRushMode(match_config_.mode)) {
                for (uint32_t m = 0u; m < rush_mcom_count_; ++m) {
                    const uint32_t s = rush_mcoms_[m].state.sector;
                    if (rush_mcoms_[m].nav_node != goals[g] || s >= rush_atk_spawns_.size() || tc_stage_bit(s) != nav_mode_) continue;
                    from.push_back(node_at(side == 0u ? rush_def_spawns_[s] : rush_atk_spawns_[s]));
                }
            } else {
                for (const RuntimeControlPoint& cp : cps_) {
                    if (cp.nav_node == goals[g] || (cp.def.unable_to_change_team && cp.owner_team != enemy)) continue;
                    from.push_back(cp.nav_node);
                }
                for (size_t z = 0u; z < zone_spots_.size(); ++z) from.push_back(tc_zone_node(static_cast<int32_t>(z)));
            }
            TcGuardPlan& plan = plans[g];
            plan.ways_in.clear();
            for (uint32_t m = 0u; m < rush_mcom_count_ && IsRushMode(match_config_.mode); ++m) {
                if (rush_mcoms_[m].nav_node != goals[g] || tc_stage_bit(rush_mcoms_[m].state.sector) != nav_mode_) continue;
                plan.station = rush_mcoms_[m].state.pos;
                plan.has_station = true;
            }
            const Vec3 at{ nav_.node_x[goals[g]], nav_.node_y[goals[g]], nav_.node_z[goals[g]] };
            for (const uint32_t f : from) {
                if (f >= nav_.num_nodes()) continue;
                for (uint32_t v = 0u; v < NavGoalFields::kVariants + goal_fields_.Flanks(gf); ++v) {
                    if (goal_fields_.Dist(gf, v, f) > 5000.0f) continue;
                    for (const uint32_t u : goal_fields_.Route(nav_, gf, v, f)) {
                        const Vec3 p{ nav_.node_x[u], nav_.node_y[u], nav_.node_z[u] };
                        const float d = flat_distance(p, at);
                        const bool aside = u < nav_.node_shut_in.size() && nav_.node_shut_in[u] != 0u && d > 12.0f; // some guards stand further out there
                        if (d < 6.0f || d > (aside ? 62.0f : 44.0f) || plan.ways_in.size() >= (aside ? 120u : 72u)) continue;
                        const bool known = std::any_of(plan.ways_in.begin(), plan.ways_in.end(), [&](const Vec3& q) { return distance_sq(p, q) < 2.6f * 2.6f; });
                        if (!known) plan.ways_in.push_back(p);
                    }
                }
            }
            if (only < 0) plan.spots.assign(goal_fields_.HoldSpots(gf).size(), {});
        }, only < 0);
    }
    if (only >= 0) return;
    tc_open_.assign(goal_fields_.Valid() ? goals.size() : 0u, {});
    for (size_t g = 0u; g < tc_open_.size(); ++g) tc_open_[g].assign(goal_fields_.WaitSpots(static_cast<int32_t>(g)).size(), 64u);
    tc_unseen_.clear();
    tc_guard_next_ = 0u;
    tc_guard_due_ = 0u;
    for (const auto& plans : tc_guards_) for (const TcGuardPlan& p : plans) tc_guard_due_ += static_cast<uint32_t>(p.spots.size());
    for (const auto& places : tc_open_) tc_guard_due_ += static_cast<uint32_t>(places.size());
}

// What the places see. With new objectives a good many at a time, then one after the other, for ever: a wall that has fallen
// opens a view. Places that have come with new ways first.
void WarSimulation::Impl::tc_look_out() {
    uint32_t total = 0u;
    for (const auto& plans : tc_guards_) for (const TcGuardPlan& p : plans) total += static_cast<uint32_t>(p.spots.size());
    for (const auto& waiting : tc_open_) total += static_cast<uint32_t>(waiting.size());
    if (total == 0u) return;
    uint32_t places = std::min(total, 48u), from = tc_guard_next_;
    if (tc_guard_due_ == 0u && ways_guards_ < 0 && !tc_unseen_.empty()) {
        places = 1u;
        from = tc_unseen_.back();
        tc_unseen_.pop_back();
    } else {
        if (tc_guard_due_ == 0u) {
            if ((sim_tick_ & 3u) != 0u) return;
            places = 1u;
        }
        tc_guard_next_ = (from + places) % total;
        tc_guard_due_ -= std::min(places, tc_guard_due_);
    }
    const auto look = [&](uint32_t k) {
        TcGuardPlan* plan = nullptr;
        size_t goal = 0u;
        for (auto& plans : tc_guards_) {
            for (size_t g = 0u; g < plans.size() && !plan; ++g) {
                if (k < plans[g].spots.size()) { plan = &plans[g]; goal = g; }
                else k -= static_cast<uint32_t>(plans[g].spots.size());
            }
            if (plan) break;
        }
        if (!plan) {
            // A place to wait for the others: do the guards see it?
            for (size_t g = 0u; g < tc_open_.size(); ++g) {
                if (k >= tc_open_[g].size()) {
                    k -= static_cast<uint32_t>(tc_open_[g].size());
                    continue;
                }
                const uint32_t at = goal_fields_.WaitSpots(static_cast<int32_t>(g))[k];
                const Vec3 head{ nav_.node_x[at], nav_.node_y[at] + 0.95f, nav_.node_z[at] };
                const std::vector<uint32_t>& guards = goal_fields_.HoldSpots(static_cast<int32_t>(g));
                uint32_t n = 0u, seen = 0u;
                for (size_t h = 0u; h < guards.size(); h += std::max<size_t>(1u, guards.size() / 16u), ++n) {
                    const Vec3 eye{ nav_.node_x[guards[h]], nav_.node_y[guards[h]] + 1.5f, nav_.node_z[guards[h]] };
                    if (!leaves_.Hides(eye, head) && collider_.HasLineOfSight(eye, head)) ++seen;
                }
                tc_open_[g][k] = static_cast<uint8_t>(n > 0u ? seen * 255u / n : 0u);
                return;
            }
            return;
        }
        const uint32_t node = goal_fields_.HoldSpots(static_cast<int32_t>(goal))[k];
        const Vec3 eye{ nav_.node_x[node], nav_.node_y[node] + 1.5f, nav_.node_z[node] };
        static constexpr uint32_t kSectors = 24u; // of 15 degrees
        std::array<float, kSectors> seen{};
        for (const Vec3& p : plan->ways_in) {
            const float dx = p.x - eye.x, dz = p.z - eye.z, d2 = dx * dx + dz * dz;
            if (d2 < 5.0f * 5.0f || d2 > 48.0f * 48.0f || !can_see(eye, p + Vec3{ 0.0f, 1.2f, 0.0f })) continue;
            const float a = std::atan2(dx, dz) / kTwoPi + 1.0f;
            seen[static_cast<uint32_t>(a * kSectors) % kSectors] += d2 < 12.0f * 12.0f ? 0.6f : 1.0f;
        }
        TcLookout view;
        if (plan->has_station) {
            // Whoever is at the station crouches before it, on this side of it
            const float dx = plan->station.x - eye.x, dz = plan->station.z - eye.z, d = std::hypot(dx, dz);
            const float part = d > 1.0f ? (d - 0.9f) / d : 0.0f;
            const Vec3 at{ eye.x + dx * part, plan->station.y + 0.85f, eye.z + dz * part };
            view.to_station = std::atan2(dx, dz);
            view.sees_station = d > 1.5f && d < 25.0f && !leaves_.Hides(eye, at) && collider_.HasLineOfSight(eye, at);
        }
        float first = 0.0f;
        while (view.n < view.yaw.size()) {
            float best = 0.0f;
            uint32_t at = 0u;
            for (uint32_t s = 0u; s < kSectors; ++s) {
                const float sum = seen[s] + 0.6f * (seen[(s + 1u) % kSectors] + seen[(s + kSectors - 1u) % kSectors]);
                if (sum > best) { best = sum; at = s; }
            }
            if (best <= 0.0f || best < 0.25f * first) break;
            first = std::max(first, best);
            const float lean = (seen[(at + 1u) % kSectors] - seen[(at + kSectors - 1u) % kSectors]) / std::max(0.5f, best);
            view.yaw[view.n++] = wrap_angle((static_cast<float>(at) + 0.5f + clamp_val(lean, -0.5f, 0.5f)) * (kTwoPi / kSectors));
            for (uint32_t s = 0u; s < 3u; ++s) seen[(at + kSectors - 1u + s) % kSectors] = 0.0f;
        }
        plan->spots[k] = view;
    };
    if (pool_ && places > 1u) pool_->parallel_for(places, 2u, [&](uint32_t, uint32_t b, uint32_t e) { for (uint32_t k = b; k < e; ++k) look((from + k) % total); });
    else for (uint32_t k = 0u; k < places; ++k) look((from + k) % total);
}

// ---------------------------------------------------------------------------------------------------------------------
// Deploying
// ---------------------------------------------------------------------------------------------------------------------

// TC has drawn six to a dozen spawn points per place, enough for its own 64 players. For more, the floor around them is used,
// closest first.
void WarSimulation::Impl::tc_lay_out_spawns() {
    tc_places_.clear();
    if (!nav_.valid()) return;
    std::vector<float> walked(nav_.num_nodes(), -1.0f);

    const auto add = [&](uint8_t team, int32_t cp, const std::vector<TcSpawnPoint>& points, float reach, size_t most, const TcSafeSpawn& safe = {}) {
        TcSpawnPlace pl;
        pl.team = team;
        pl.cp = cp;
        pl.safe = safe;
        std::unordered_map<uint64_t, std::vector<Vec3>> taken;
        const auto cell = [](float v) { return static_cast<int32_t>(std::floor(v / kSpotApart)); };
        const auto key = [](int32_t x, int32_t z) { return (static_cast<uint64_t>(static_cast<uint32_t>(x)) << 32u) | static_cast<uint32_t>(z); };
        const auto is_free = [&](const Vec3& p) {
            for (int32_t dz = -1; dz <= 1; ++dz) for (int32_t dx = -1; dx <= 1; ++dx) {
                const auto it = taken.find(key(cell(p.x) + dx, cell(p.z) + dz));
                if (it == taken.end()) continue;
                for (const Vec3& q : it->second) if (std::fabs(q.y - p.y) < 1.5f && flat_distance(p, q) < kSpotApart) return false;
            }
            return true;
        };
        const auto take = [&](const Vec3& p, float yaw, uint32_t node) {
            taken[key(cell(p.x), cell(p.z))].push_back(p);
            TcSpawnSpot s;
            s.pos = p;
            s.yaw = yaw;
            s.node = node;
            pl.spots.push_back(s);
        };
        for (const TcSpawnPoint& sp : points) {
            Vec3 at = sp.pos;
            const float y = collider_.SampleSupportHeight(terrain_, at.x, at.z, at.y, 1.0f);
            if (std::fabs(y - at.y) < 1.5f) at.y = y;
            collider_.ResolveCircleXZ(at, 0.30f, 1.8f);
            const uint32_t node = nav_.find_nearest_node_3d(at.x, at.y, at.z, true);
            if (node >= nav_.num_nodes()) continue;
            Vec3 again = at; // one of TC's points lies in a dumpster
            const Vec3 floor{ nav_.node_x[node], nav_.node_y[node], nav_.node_z[node] };
            const bool up_a_ladder = own_rules_ && (std::fabs(floor.y - at.y) > 1.5f || flat_distance(floor, at) > 1.5f); // some of TC2's
            if (up_a_ladder || collider_.ResolveCircleXZ(again, 0.24f, 1.8f)) at = floor;
            take(at, sp.yaw, node);
        }
        pl.drawn = static_cast<uint32_t>(pl.spots.size());

        std::vector<std::pair<uint32_t, uint32_t>> open; // node, the drawn point it belongs to
        for (uint32_t k = 0u; k < pl.drawn; ++k) {
            if (walked[pl.spots[k].node] >= 0.0f) continue;
            walked[pl.spots[k].node] = 0.0f;
            open.push_back({ pl.spots[k].node, k });
        }
        for (size_t at = 0u; at < open.size() && pl.spots.size() < most; ++at) {
            const auto [u, from] = open[at];
            for (uint32_t e = nav_.adj_offsets[u]; e < nav_.adj_offsets[u + 1u]; ++e) {
                if ((nav_.adj_flags[e] & (NAV_EDGE_VAULT | NAV_EDGE_BREACH)) != 0u) continue;
                const uint32_t v = nav_.adj_neighbors[e];
                const Vec3 a{ nav_.node_x[u], nav_.node_y[u], nav_.node_z[u] }, b{ nav_.node_x[v], nav_.node_y[v], nav_.node_z[v] };
                const float d = walked[u] + flat_distance(a, b);
                if (walked[v] >= 0.0f || d > reach) continue;
                walked[v] = d;
                open.push_back({ v, from });
                if (pl.spots.size() < most && is_free(b)) take(b, pl.spots[from].yaw, v);
            }
        }
        for (const auto& o : open) walked[o.first] = -1.0f;
        if (!pl.spots.empty()) tc_places_.push_back(std::move(pl));
    };
    const auto one = [](const Vec3& p) { return std::vector<TcSpawnPoint>{ TcSpawnPoint{ p, 0.0f } }; };

    if (IsRushMode(match_config_.mode) && rush_total_sectors_ > 0u) {
        const uint32_t s = std::min<uint32_t>(tc_next_base(), rush_total_sectors_ - 1u);
        const bool drawn = tc_layout_ && s < tc_rush().stages.size();
        for (uint8_t side = 0u; side < 2u; ++side) {
            const Vec3 p = side == 0u ? rush_atk_spawns_[s] : rush_def_spawns_[s];
            add(static_cast<uint8_t>(side + 1u), -1, drawn && !tc_rush().stages[s].spawns[side].empty() ? tc_rush().stages[s].spawns[side] : one(p), 45.0f, 600u,
                drawn ? tc_rush().stages[s].safe[side] : TcSafeSpawn{});
        }
        return;
    }
    if (tc_anywhere() && tc_layout_ && !tc_deathmatch().spawns.empty()) {
        add(0u, -1, tc_deathmatch().spawns, 7.0f, 900u);
        squad_zone_.fill(-1);
        zone_spots_.assign(tc_deathmatch().zones.size(), {});
        by_zones_ = sides() > 2u || match_config_.mode == GameMode::Domination || tc_zones_stacked() ||
                    (match_config_.mode == GameMode::TeamDeathmatch && tc_deathmatch().zones.size() > 1u);
        if (by_zones_ && !tc_places_.empty()) {
            const std::vector<TcSpawnSpot>& spots = tc_places_.back().spots;
            for (size_t k = 0u; k < spots.size(); ++k) {
                const uint32_t in = tc_zones_at(spots[k].pos);
                for (size_t z = 0u; z < zone_spots_.size(); ++z) if ((in >> z & 1u) != 0u) zone_spots_[z].push_back(static_cast<uint32_t>(k));
            }
        }
        return;
    }
    for (size_t c = 0u; c < cps_.size(); ++c) {
        const ControlPointDef& def = cps_[c].def;
        std::vector<TcSpawnPoint> own;
        for (size_t k = 0u; k < def.spawn_points.size(); ++k) own.push_back({ def.spawn_points[k], k < def.spawn_yaws.size() ? def.spawn_yaws[k] : 0.0f });
        if (own.empty()) own = one(def.pos);
        if (def.unable_to_change_team && cps_[c].owner_team >= 1) {
            const size_t side = cps_[c].owner_team == 2 ? 1u : 0u;
            const bool drawn = tc_layout_ && !rules_->conquest.base_spawns[side].empty();
            add(static_cast<uint8_t>(side + 1u), static_cast<int32_t>(c), drawn ? rules_->conquest.base_spawns[side] : own, 45.0f, 600u, rules_->conquest.base_safe[side]);
            continue;
        }
        const TcFlag* flag = nullptr;
        for (const TcFlag& f : rules_->conquest.flags) if (distance_sq(f.pos, def.pos) < 1.0f) flag = &f;
        if (!flag || flag->spawns[0].empty() || flag->spawns[1].empty()) {
            add(0u, static_cast<int32_t>(c), own, 20.0f, 200u);
            continue;
        }
        for (uint8_t side = 0u; side < 2u; ++side) add(static_cast<uint8_t>(side + 1u), static_cast<int32_t>(c), flag->spawns[side], 18.0f, 200u, flag->safe);
    }
}

// How far away the next enemy of this side is, up to `reach`.
float WarSimulation::Impl::tc_closest_enemy(uint8_t team, const Vec3& at, float reach, Vec3* where) const {
    float best = reach * reach;
    const auto check = [&](const Vec3& p) {
        const float dy = p.y - at.y;
        const float d = (p.x - at.x) * (p.x - at.x) + (p.z - at.z) * (p.z - at.z) + 4.0f * dy * dy; // another floor counts as farther
        if (d >= best) return;
        best = d;
        if (where) *where = p;
    };
    if (tc_on_the_field(me_) && tc_team_of(me_) != team && !tc_disguised(me_)) check(player_.pos);
    const int x0 = grid_.cell_x(at.x - reach), x1 = grid_.cell_x(at.x + reach);
    const int z0 = grid_.cell_z(at.z - reach), z1 = grid_.cell_z(at.z + reach);
    for (int cz = z0; cz <= z1; ++cz) for (int cx = x0; cx <= x1; ++cx) {
        uint32_t i = grid_.cell_head[static_cast<uint32_t>(cz * SpatialGrid::kGridDim + cx)].load(std::memory_order_relaxed);
        for (; i != SpatialGrid::kInvalidId; i = grid_.next_soldier[i]) {
            if (i >= army_.active_count || army_.alive[i] == 0u || army_.team[i] == team || tc_disguised(i)) continue;
            check({ army_.pos_x[i], army_.pos_y[i], army_.pos_z[i] });
        }
    }
    return std::sqrt(best);
}

// How many of a side have fallen within `reach` m of here in the last `lately` s
int32_t WarSimulation::Impl::tc_fallen_near(uint8_t team, const Vec3& at, float reach, float lately) const {
    int32_t n = 0;
    for (auto f = fallen_lately_.rbegin(); f != fallen_lately_.rend() && time_sec_ - f->when < lately; ++f) {
        n += f->team == team && distance_sq(f->at, at) < reach * reach ? 1 : 0;
    }
    return n;
}

// One of TC's own spots, or of the floor around them when those are taken: nobody has just appeared there or stands on it, no
// enemy is near or sees it, and not many of theirs have fallen there lately. If there is none like that, the least bad of a few.
uint32_t WarSimulation::Impl::tc_take_spot(TcSpawnPlace& pl, uint8_t team, uint64_t& rng, uint32_t who) {
    constexpr uint32_t kLooks = 8u;
    const uint32_t n = static_cast<uint32_t>(pl.spots.size()), drawn = std::min(n, std::max(1u, pl.drawn));
    const uint64_t roll = next_u64(rng);
    const float many = static_cast<float>(pl.safe.fallen) * std::max(1.0f, static_cast<float>(tc_size()) * (1.0f / 64.0f)); // the more play, the more fall
    uint32_t looks = 0u, pick = static_cast<uint32_t>(roll % n);
    float least = 1e9f;
    const auto takes = [&](uint32_t k) {
        const Vec3& at = pl.spots[k].pos;
        if (time_sec_ - pl.spots[k].used < kSpotRest || somebody_there(at, kRoom, who)) return false;
        float bad = 0.0f;
        if (match_.time_s >= 2.0f) {
            ++looks;
            if (const float d = tc_closest_enemy(team, at, pl.safe.enemy_m); d < pl.safe.enemy_m) bad += 4.0f - 2.0f * d / pl.safe.enemy_m;
            if (static_cast<float>(tc_fallen_near(team, at, pl.safe.enemy_m, pl.safe.fallen_s)) >= many) bad += 1.0f;
            if (bad < least && pl.safe.out_of_sight && tc_in_view(team, at)) bad += 1.5f;
        }
        if (bad < least) {
            least = bad;
            pick = k;
        }
        return bad <= 0.0f;
    };
    bool found = false;
    for (uint32_t k = 0u; k < drawn && !found && looks < kLooks; ++k) found = takes(static_cast<uint32_t>((roll + k) % drawn));
    for (uint32_t k = drawn; k < n && !found && looks < kLooks; ++k) found = takes(k);
    pl.spots[pick].used = time_sec_;
    return pick;
}

// Deathmatch: where nobody of the other side is near or looking.
uint32_t WarSimulation::Impl::tc_quiet_spot(TcSpawnPlace& pl, uint8_t team, uint64_t& rng, uint32_t who) {
    const uint32_t n = static_cast<uint32_t>(pl.spots.size());
    // To begin with, each side has its own end of the map
    float lo[2] = { 1e9f, 1e9f }, hi[2] = { -1e9f, -1e9f };
    const bool start = match_.time_s < 2.0f;
    if (start) {
        for (const TcSpawnSpot& s : pl.spots) {
            lo[0] = std::min(lo[0], s.pos.x); hi[0] = std::max(hi[0], s.pos.x);
            lo[1] = std::min(lo[1], s.pos.z); hi[1] = std::max(hi[1], s.pos.z);
        }
    }
    const bool along_z = hi[1] - lo[1] > hi[0] - lo[0];
    uint32_t best = static_cast<uint32_t>(next_u64(rng) % n);
    float best_score = -1e9f;
    for (uint32_t k = 0u; k < 14u; ++k) {
        const uint32_t at = static_cast<uint32_t>(next_u64(rng) % n);
        const TcSpawnSpot& s = pl.spots[at];
        float score = next_f01(rng) * 6.0f;
        if (time_sec_ - s.used < kSpotRest || somebody_there(s.pos, kRoom, who)) score -= 40.0f;
        if (start) {
            const float t = along_z ? (s.pos.z - lo[1]) / std::max(1.0f, hi[1] - lo[1]) : (s.pos.x - lo[0]) / std::max(1.0f, hi[0] - lo[0]);
            score -= 60.0f * (team == 1u ? 1.0f - t : t);
        } else {
            Vec3 foe{};
            const float d = tc_closest_enemy(team, s.pos, 40.0f, &foe);
            score += std::min(d, 35.0f);
            if (d < 40.0f && can_see(foe + Vec3{ 0.0f, 1.5f, 0.0f }, s.pos + Vec3{ 0.0f, 1.2f, 0.0f })) score -= 20.0f;
        }
        if (score > best_score) { best_score = score; best = at; }
    }
    pl.spots[best].used = time_sec_;
    return best;
}

// The zone of a deathmatch somebody stands in, -1 = none.
int32_t WarSimulation::Impl::tc_zone_at(const Vec3& at) const {
    const std::vector<TcArea>& zones = tc_deathmatch().zones;
    for (size_t z = 0u; z < zones.size(); ++z) if (zones[z].Contains(at)) return static_cast<int32_t>(z);
    return -1;
}

// One bit for each zone somebody counts in. Those of Domination overlap, and there it is all they stand in.
uint32_t WarSimulation::Impl::tc_zones_at(const Vec3& at) const {
    if (match_config_.mode != GameMode::Domination) {
        const int32_t z = tc_zone_at(at);
        return z < 0 || z > 31 ? 0u : 1u << z;
    }
    const std::vector<TcArea>& zones = tc_deathmatch().zones;
    uint32_t in = 0u;
    for (size_t z = 0u; z < std::min<size_t>(zones.size(), 32u); ++z) if (zones[z].Contains(at)) in |= 1u << z;
    return in;
}

// Domination: a place in the middle of one of the zones the sides come back in
uint32_t WarSimulation::Impl::tc_zone_node(int32_t zone) const {
    if (match_config_.mode != GameMode::Domination || zone < 0 || static_cast<size_t>(zone) >= zone_spots_.size() || tc_places_.empty()) return RuntimeNavGraph::kInvalidNode;
    const Vec2 mid = tc_deathmatch().zones[static_cast<size_t>(zone)].Center();
    uint32_t node = RuntimeNavGraph::kInvalidNode;
    float least = 1e9f;
    for (const uint32_t k : zone_spots_[static_cast<size_t>(zone)]) {
        const TcSpawnSpot& s = tc_places_.back().spots[k];
        const float off = std::hypot(s.pos.x - mid.x, s.pos.z - mid.y);
        if (s.node < nav_.num_nodes() && off < least) { least = off; node = s.node; }
    }
    return node;
}

// Whether whole floors are zones, one below the other. No side has an end of such a map to itself, so two teams come back
// by zones there in Gun Master too; elsewhere they look for a quiet place.
bool WarSimulation::Impl::tc_zones_stacked() const {
    const std::vector<TcArea>& zones = tc_deathmatch().zones;
    for (const TcArea& low : zones) for (const TcArea& high : zones) {
        if (low.height <= 0.0f || high.y0 < low.y0 + low.height) continue;
        AABB box;
        for (const Vec2& p : low.outline) box.expand({ p.x, 0.0f, p.y });
        for (float z = box.min_pt.z; z < box.max_pt.z; z += 2.0f) for (float x = box.min_pt.x; x < box.max_pt.x; x += 2.0f) {
            if (low.Contains(x, z) && high.Contains(x, z)) return true;
        }
    }
    return false;
}

// Domination: where a side begins. In TC the teams change ends after every round, for one end is always better than the other: on
// Donya Fortress whoever begins beside flag B in the cellar wins three of four with 250 bots. Here the ends change from match to match.
const Vec3& WarSimulation::Impl::tc_base(size_t side) const {
    return tc_conquest().base_pos[(name_set_ & 1u) != 0u ? 1u - side : side];
}

// Before the fighting begins each side has drawn a zone, no two of them the same one. In Domination it begins where the map
// shows its base.
void WarSimulation::Impl::tc_draw_zones(const TcSpawnPlace& pl) {
    std::vector<int32_t> open;
    for (size_t z = 0u; z < zone_spots_.size(); ++z) if (!zone_spots_[z].empty() && !pl.spots.empty()) open.push_back(static_cast<int32_t>(z));
    if (match_config_.mode == GameMode::Domination && open.size() >= 2u) {
        for (size_t s = 0u; s < 2u; ++s) {
            const Vec3& base = tc_base(s);
            const auto off = [&](int32_t z) {
                const Vec2 mid = tc_deathmatch().zones[static_cast<size_t>(z)].Center();
                return ((tc_zones_at(base) >> z & 1u) != 0u ? 0.0f : 1000.0f) + std::hypot(mid.x - base.x, mid.y - base.z);
            };
            const auto best = std::min_element(open.begin(), open.end(), [&](int32_t a, int32_t b) { return off(a) < off(b); });
            squad_zone_[s] = *best;
            open.erase(best);
        }
        return;
    }
    for (size_t k = open.size(); k > 1u; --k) std::swap(open[k - 1u], open[static_cast<size_t>(next_u64(main_rng_) % k)]);
    for (size_t s = 0u; s < squad_zone_.size(); ++s) squad_zone_[s] = open.empty() ? 0 : open[s % open.size()];
}

namespace {
// When the sides change ends, if they do so in this mode. TC's zones follow the fighting as long as a few people run about. A few
// hundred stand in a front that no zone gets past, and one half of a map is always the better one to hold: whoever has it shoots two
// for one until the end. On Donya Fortress it is the end beside flag B, whose room the others can only enter by one door.
struct TcEnds {
    float first, every, give_or_take; // s until the first time, and from one to the next
    float kept;                       // s that nothing else moves them after that
    float pull;                       // how gladly they come in there meanwhile, next to 12 for the zone of a side at other times
};
const TcEnds* ends_of(GameMode mode, uint32_t people) {
    static constexpr TcEnds kDeathmatch{ 65.0f, 65.0f, 20.0f, 25.0f, 30.0f }, kDomination{ 40.0f, 80.0f, 15.0f, 60.0f, 45.0f };
    static constexpr TcEnds kCrowd{ 65.0f, 65.0f, 20.0f, 25.0f, 45.0f }; // Team Deathmatch with a thousand, whose front takes more to break up
    if (mode == GameMode::Domination) return &kDomination;
    return mode != GameMode::TeamDeathmatch ? nullptr : people > 512u ? &kCrowd : &kDeathmatch;
}
} // namespace

// Each side comes back where the other did, for a while. True: that is going on.
bool WarSimulation::Impl::tc_change_ends() {
    const TcEnds* const e = ends_of(match_config_.mode, bots());
    if (e == nullptr) return false;
    if (match_.ends_s <= 0.0f) match_.ends_s = e->first;
    if (match_.time_s >= match_.ends_s) {
        std::swap(squad_zone_[0], squad_zone_[1]);
        match_.ends_kept_s = match_.time_s + e->kept;
        match_.ends_s = match_.time_s + e->every + e->give_or_take * (2.0f * next_f01(main_rng_) - 1.0f);
    }
    return match_.time_s < match_.ends_kept_s;
}

// Twice a second: where each side comes back next. TC counts who stands in a zone, and who of the side has just died there.
void WarSimulation::Impl::tc_weigh_zones() {
    if (!by_zones_ || zone_spots_.empty() || squad_zone_[0] < 0 || sim_tick_ % 30u != 0u || tc_change_ends()) return;
    const TcDeathmatchRules& dm = tc_deathmatch();
    const size_t zones = zone_spots_.size();
    static thread_local std::vector<float> worth; // [side][zone]
    worth.assign(kMaxSides * zones, 0.0f);
    const auto count = [&](uint32_t who) {
        if (!tc_somebody(who)) return;
        const uint8_t team = tc_team_of(who);
        if (tc_on_the_field(who)) {
            const uint32_t in = tc_zones_at(tc_feet_of(who));
            for (size_t z = 0u; z < zones; ++z) if ((in >> z & 1u) != 0u) {
                for (size_t s = 0u; s < kMaxSides; ++s) worth[s * zones + z] += s == SideIndex(team) ? dm.zone_friend : dm.zone_enemy;
            }
        }
        const TcSeat* const p = seat_of(who);
        const float when = p ? p->my_fall_s_ : minds_[who].fell[(minds_[who].falls + 3u) & 3u].when;
        if (time_sec_ - when < dm.zone_fallen_s) {
            const uint32_t in = tc_zones_at(p ? p->my_fall_ : minds_[who].fell[(minds_[who].falls + 3u) & 3u].at);
            for (size_t z = 0u; z < zones; ++z) if ((in >> z & 1u) != 0u) worth[SideIndex(team) * zones + z] += dm.zone_fallen;
        }
    };
    for (uint32_t i = 0u; i < army_.active_count; ++i) count(i);
    count(kTcMe);
    for (size_t s = 0u; s < kMaxSides && squad_zone_[s] >= 0; ++s) {
        const float* const w = &worth[s * zones];
        float most = -1e9f;
        for (size_t z = 0u; z < zones; ++z) if (!zone_spots_[z].empty()) most = std::max(most, w[z]);
        if (w[static_cast<size_t>(squad_zone_[s])] >= most) continue; // as good as any: they stay with it
        uint32_t ties = 0u;
        for (size_t z = 0u; z < zones; ++z) {
            if (!zone_spots_[z].empty() && w[z] >= most && next_u64(main_rng_) % ++ties == 0u) squad_zone_[s] = static_cast<int32_t>(z);
        }
    }
}

// Whether one of the others looks at this place from where they are: of all within 60 m, the nearest 24.
bool WarSimulation::Impl::tc_in_view(uint8_t side, const Vec3& at) const {
    constexpr float kFar = 60.0f;
    constexpr size_t kMost = 24u;
    std::array<std::pair<float, Vec3>, kMost> foes;
    size_t n = 0u;
    const auto add = [&](const Vec3& p) {
        const float d = distance_sq(p, at);
        if (d > kFar * kFar || (n == kMost && d >= foes[n - 1u].first)) return;
        size_t k = n < kMost ? n++ : n - 1u;
        for (; k > 0u && foes[k - 1u].first > d; --k) foes[k] = foes[k - 1u];
        foes[k] = { d, p };
    };
    if (tc_on_the_field(me_) && tc_team_of(me_) != side && !tc_disguised(me_)) add(player_.pos);
    const int x0 = grid_.cell_x(at.x - kFar), x1 = grid_.cell_x(at.x + kFar), z0 = grid_.cell_z(at.z - kFar), z1 = grid_.cell_z(at.z + kFar);
    for (int cz = z0; cz <= z1; ++cz) for (int cx = x0; cx <= x1; ++cx) {
        for (uint32_t i = grid_.cell_head[static_cast<uint32_t>(cz * SpatialGrid::kGridDim + cx)].load(std::memory_order_relaxed); i != SpatialGrid::kInvalidId; i = grid_.next_soldier[i]) {
            if (i < army_.active_count && army_.alive[i] != 0u && army_.team[i] != side && !tc_disguised(i)) add({ army_.pos_x[i], army_.pos_y[i], army_.pos_z[i] });
        }
    }
    return std::any_of(foes.begin(), foes.begin() + static_cast<std::ptrdiff_t>(n), [&](const auto& foe) {
        return can_see(foe.second + Vec3{ 0.0f, 1.5f, 0.0f }, at + Vec3{ 0.0f, 1.2f, 0.0f });
    });
}

// Deathmatch by zones: in the zone of the side, where nobody else is near or looking. Elsewhere only if that zone has no
// such place; in Squad Deathmatch three of four are enemies, so many are weighed.
uint32_t WarSimulation::Impl::tc_zone_spot(TcSpawnPlace& pl, uint8_t side, uint64_t& rng, uint32_t who) {
    if (squad_zone_[0] < 0) tc_draw_zones(pl);
    constexpr uint32_t kWeighed = 96u, kLooks = 16u;
    constexpr float kSeen = 25.0f;
    const uint32_t n = static_cast<uint32_t>(pl.spots.size());
    const int32_t zone = squad_zone_[SideIndex(side)];
    static const std::vector<uint32_t> kNone;
    const std::vector<uint32_t>& own = static_cast<size_t>(zone) < zone_spots_.size() ? zone_spots_[static_cast<size_t>(zone)] : kNone;
    const bool start = match_.time_s < 2.0f;
    const float safe = tc_deathmatch().safe_m;
    const TcEnds* const ends = match_.time_s < match_.ends_kept_s ? ends_of(match_config_.mode, bots()) : nullptr;
    const float pull = ends != nullptr ? ends->pull : 12.0f; // of the zone of the side
    // One staircase leads down from the floor above a zone's middle. A thousand people would stand in the queue there.
    const bool crowd = match_config_.mode == GameMode::TeamDeathmatch && bots() > 512u && zone >= 0 && static_cast<size_t>(zone) < cps_.size();
    const float upstairs = crowd ? cps_[static_cast<size_t>(zone)].def.pos.y + 3.0f : 1e9f;
    // At the start everybody is put on the map one after the other: whether those who have their places already look at this one
    const auto faces_foe = [&](const Vec3& at) {
        for (uint32_t j = 0u, all = army_.active_count; j < std::min(who, all) && bots() <= 128u; ++j) {
            if (!tc_somebody(j)) continue;
            const Vec3 foe{ army_.pos_x[j], army_.pos_y[j], army_.pos_z[j] };
            if (tc_team_of(j) != side && distance_sq(foe, at) < 3600.0f && can_see(foe + Vec3{ 0.0f, 1.5f, 0.0f }, at + Vec3{ 0.0f, 1.2f, 0.0f })) return true;
        }
        return false;
    };
    const auto to_mates = [&](const Vec3& at) { // to the nearest of the squad who has a place, 0 = nobody has
        float near_sq = 1e9f;
        for (uint32_t j = 0u, all = army_.active_count; j < std::min(who, all) && bots() <= 128u; ++j) {
            if (tc_somebody(j) && tc_team_of(j) == side) near_sq = std::min(near_sq, distance_sq({ army_.pos_x[j], army_.pos_y[j], army_.pos_z[j] }, at));
        }
        return near_sq < 1e9f ? std::sqrt(near_sq) : 0.0f;
    };
    static thread_local std::vector<std::pair<float, uint32_t>> worth; // of a place, if nobody looks at it
    worth.clear();
    for (uint32_t k = 0u; k < kWeighed; ++k) {
        const bool here = k < kWeighed / 2u && !own.empty();
        const uint32_t at = here ? own[static_cast<size_t>(next_u64(rng) % own.size())] : static_cast<uint32_t>(next_u64(rng) % n);
        const TcSpawnSpot& s = pl.spots[at];
        const int32_t there = here || (zone >= 0 && (tc_zones_at(s.pos) >> zone & 1u) != 0u) ? zone : tc_zone_at(s.pos);
        float score = next_f01(rng) * 6.0f + (there == zone ? pull : 0.0f);
        if (time_sec_ - s.used < kSpotRest || somebody_there(s.pos, kRoom, who)) score -= 40.0f;
        if (there == zone && s.pos.y > upstairs) score -= 20.0f;
        if (start) {
            // With more people than the zone holds they stand around it, and not in the zone of another side
            const Vec2 mid = tc_deathmatch().zones.empty() ? Vec2{ s.pos.x, s.pos.z } : tc_deathmatch().zones[static_cast<size_t>(zone)].Center();
            if (there != zone) score -= 0.5f * std::hypot(s.pos.x - mid.x, s.pos.z - mid.y);
            constexpr float kTogether = 15.0f; // a zone can be as long as half the map
            score -= std::max(0.0f, to_mates(s.pos) - kTogether);
            if (there >= 0 && there != zone && std::find(squad_zone_.begin(), squad_zone_.end(), there) != squad_zone_.end()) score -= 50.0f;
        } else {
            const float d = tc_closest_enemy(side, s.pos, 40.0f, nullptr);
            score += std::min(d, 35.0f) - (d < safe ? 12.0f : 0.0f);
        }
        worth.emplace_back(score, at);
    }
    std::sort(worth.begin(), worth.end(), [](const auto& a, const auto& b) { return a.first != b.first ? a.first > b.first : a.second < b.second; });
    uint32_t best = worth.front().second;
    float best_score = -1e9f;
    for (size_t k = 0u; k < std::min<size_t>(worth.size(), kLooks) && worth[k].first > best_score; ++k) {
        const Vec3& at = pl.spots[worth[k].second].pos;
        const float score = worth[k].first - ((start ? faces_foe(at) : tc_in_view(side, at)) ? kSeen : 0.0f);
        if (score > best_score) { best_score = score; best = worth[k].second; }
    }
    pl.spots[best].used = time_sec_;
    return best;
}

// A step or two away from some place, on the same floor.
bool WarSimulation::Impl::tc_step_aside(const Vec3& at, uint64_t& rng, Vec3& out, uint32_t& out_node) const {
    uint32_t node = nav_.find_nearest_node_3d(at.x, at.y, at.z, true);
    if (node >= nav_.num_nodes() || std::fabs(nav_.node_y[node] - at.y) > 1.2f || flat_distance(at, { nav_.node_x[node], 0.0f, nav_.node_z[node] }) > 2.0f) return false;
    for (uint32_t step = 0u; step < 4u; ++step) {
        const uint32_t b = nav_.adj_offsets[node], deg = nav_.adj_offsets[node + 1u] - b;
        if (deg == 0u) break;
        const uint32_t e = b + static_cast<uint32_t>(next_u64(rng) % deg);
        if ((nav_.adj_flags[e] & (NAV_EDGE_VAULT | NAV_EDGE_BREACH)) == 0u) node = nav_.adj_neighbors[e];
    }
    out = { nav_.node_x[node], nav_.node_y[node], nav_.node_z[node] };
    out_node = node;
    return true;
}

bool WarSimulation::Impl::tc_beside(uint32_t mate, uint64_t& rng, Vec3& out, uint32_t& out_node, float& out_yaw) const {
    out_yaw = mate == me_ ? player_.yaw : army_.yaw[mate];
    return tc_step_aside(tc_feet_of(mate), rng, out, out_node);
}

// Rush: where the attackers come from nobody can join a defender.
bool WarSimulation::Impl::tc_no_squad_spawn(uint32_t mate) const {
    if (!tc_layout_ || !IsRushMode(match_config_.mode) || tc_team_of(mate) != 2u || tc_spy(mate) != nullptr) return false; // a spy can be joined anywhere
    const std::vector<TcRushStage>& stages = tc_rush().stages;
    const uint32_t s = tc_next_base();
    return s < stages.size() && !stages[s].no_squad_spawn.Empty() && stages[s].no_squad_spawn.Contains(tc_feet_of(mate));
}

// Whether somebody may join this comrade. TC does not ask if they are in a fight, but a bot has a look at its chances first.
bool WarSimulation::Impl::tc_can_join(uint32_t mate, bool wisely) const {
    if (!tc_on_the_field(mate) || (mate == me_ ? player_.tc.vault != nullptr : army_.vault_active[mate] != 0u)) return false;
    if (tc_no_squad_spawn(mate) || (rule(TcRule::LeaderSpawn) && !tc_squad_starts_at(mate))) return false;
    if (!wisely) return true;
    const TcSoldier& s = tc_of(mate);
    const float strong = mate == me_ ? player_.hp / std::max(1.0f, player_.max_hp) : army_.health[mate] / std::max(1.0f, army_.max_health[mate]);
    if (s.since_hurt < 2.0f || s.suppression > 0.4f || strong < 0.4f) return false;
    const float safe = 0.5f * rules_->general.spawn_safe_radius;
    return tc_closest_enemy(tc_team_of(mate), tc_feet_of(mate), safe) >= safe;
}

// Is there anywhere bot i can come back at? Without a base and without a flag only with somebody of the squad, or at their beacon
bool WarSimulation::Impl::tc_has_a_place(uint32_t i) const {
    if (!tc_shut_out(army_.team[i])) return true;
    std::array<uint32_t, 4> squad{};
    const uint32_t mates = tc_members(tc_squad_of(i), squad);
    for (uint32_t k = 0u; k < mates; ++k) if (squad[k] != i && tc_can_join(squad[k], true)) return true;
    return std::any_of(tc_things_.begin(), tc_things_.end(), [&](const TcThing& t) {
        return t.kind == KitGadgetId::RadioBeacon && !t.fake && t.resting && t.health > 0.0f && (t.owner == i || tc_same_squad(t.owner, i));
    });
}

// Where bot i comes back into the game. False: this level has no place for its side.
bool WarSimulation::Impl::tc_pick_spawn(uint32_t i, uint64_t& rng, Vec3& out, uint32_t& out_node, float& out_yaw) {
    Thinker* const thinker = thinkers_.empty() ? nullptr : tc_thinker(i);
    tc_leaves_spy(i);
    if (!thinker) tc_send_spy(i, rng);
    tc_decide(i, true, rng); // where to is decided on the deploy screen
    if (thinker ? tc_thinker_comes_in(*thinker, out, out_node, out_yaw) : tc_joins_spy(i, rng, out, out_node, out_yaw)) return true;
    const bool joins = !thinker && tc_joins_party(i, rng);
    const SquadState sq = tc_orders(i);
    const uint8_t team = sq.team;
    const auto stand = [&](const TcSpawnSpot& s) {
        out = s.pos;
        out_node = s.node;
        out_yaw = s.yaw;
        return true;
    };
    if (joins) {
        TcSpawnPlace& pl = tc_places_[party_calls_[SideIndex(team)]->place];
        return stand(pl.spots[tc_take_spot(pl, team, rng, i)]);
    }
    const bool deathmatch = IsDeathmatchMode(match_config_.mode);
    // With a comrade who has got further
    const bool storms = IsRushMode(match_config_.mode) && team == 1u; // they have by far the longer way
    const float plays_along = tc_spy(i) != nullptr ? 0.0f : minds_[i].aim == TcAim::Sneak ? 0.15f : lerp(storms ? 0.7f : 0.15f, storms ? 0.98f : 0.9f, minds_[i].team);
    const bool nowhere_else = tc_shut_out(team);
    if (!deathmatch && match_.time_s > 5.0f && (next_f01(rng) < plays_along || nowhere_else)) {
        std::array<uint32_t, 4> squad{};
        const uint32_t mates = tc_members(tc_squad_of(i), squad);
        const uint32_t roll = static_cast<uint32_t>(next_u64(rng) & 3u);
        for (uint32_t k = 0u; k < mates; ++k) {
            const uint32_t m = squad[(roll + k) % mates];
            if (m == i || !tc_can_join(m, true) || !tc_beside(m, rng, out, out_node, out_yaw)) continue;
            tc_score(m, TcScore::SquadSpawn);
            if (!thinker && m < minds_.size() && minds_[i].aim != TcAim::Sneak) tc_goes_along(i, minds_[m].party); // and on with them
            return true;
        }
    }
    if (!deathmatch && match_.time_s > 5.0f) { // or at the squad's radio beacon
        for (const TcThing& t : tc_things_) {
            if (t.kind != KitGadgetId::RadioBeacon || t.fake || !t.resting || t.health <= 0.0f || (t.owner != i && !tc_same_squad(t.owner, i))) continue;
            const bool on_way = t.party != 0u && minds_[i].aim != TcAim::Sneak && minds_[i].aim != TcAim::Guard;
            const bool passes = next_f01(rng) > (storms || on_way ? 0.9f : 0.55f) || tc_closest_enemy(team, t.pos, 12.0f) < 12.0f;
            if ((passes && !nowhere_else) || !tc_step_aside(t.pos, rng, out, out_node)) continue;
            out_yaw = t.yaw;
            if (t.owner != i) tc_score(t.owner, TcScore::SquadSpawn);
            if (on_way && !thinker) tc_goes_along(i, t.party);
            if (TcTurn turn(*this, t.owner); turn.person) tc_count(TcStat::SquadSpawnOn, TcAwards::At(rules_->awards.placed, static_cast<size_t>(t.kind)));
            return true;
        }
    }
    if (tc_anywhere()) {
        for (TcSpawnPlace& pl : tc_places_) if (pl.team == 0u && pl.cp < 0) return stand(pl.spots[by_zones_ ? tc_zone_spot(pl, team, rng, i) : tc_quiet_spot(pl, team, rng, i)]);
    }
    // Close to where the squad is wanted, but not into the middle of a fight
    const Vec3 to = cps_.empty() ? Vec3{} : cps_[sq.target_cp_idx % cps_.size()].def.pos;
    std::array<float, 40> weight{};
    float sum = 0.0f;
    const size_t n = std::min(tc_places_.size(), weight.size());
    for (size_t k = 0u; k < n; ++k) {
        const TcSpawnPlace& pl = tc_places_[k];
        if (pl.team != 0u && pl.team != team) continue;
        float w = 1.0f;
        if (pl.cp >= 0) {
            const RuntimeControlPoint& cp = cps_[static_cast<size_t>(pl.cp)];
            if (cp.owner_team != static_cast<int32_t>(team)) continue;
            const float d = flat_distance(cp.def.pos, to) + 45.0f;
            w = 2000.0f / (d * d);
            // With the fight right outside the door, most rather come back one flag further behind
            if (const int32_t gf = goal_fields_.Valid() ? goal_fields_.Find(cp.nav_node) : -1; gf >= 0 && static_cast<size_t>(gf) < loud_.size()) {
                w *= lerp(1.0f, 0.1f, saturate(loud_[static_cast<size_t>(gf)] / (2.0f + 0.01f * static_cast<float>(tc_size())) - 1.0f));
            }
            if (cp.def.unable_to_change_team) {
                w *= 0.5f;
            } else {
                const int32_t foes = team == 1u ? cp.team2_count : cp.team1_count, mates = team == 1u ? cp.team1_count : cp.team2_count;
                if (foes > 0) w *= foes > mates ? 0.05f : 0.3f;
            }
        }
        weight[k] = w;
        sum += w;
    }
    if (sum <= 0.0f && nowhere_else) { // right where a comrade stands
        std::array<uint32_t, 4> squad{};
        const uint32_t mates = tc_members(tc_squad_of(i), squad);
        for (uint32_t k = 0u; k < mates; ++k) {
            const uint32_t m = squad[k];
            if (m == i || !tc_on_the_field(m)) continue;
            out = tc_feet_of(m);
            out_node = nav_.find_nearest_node_3d(out.x, out.y, out.z, true);
            out_yaw = 0.0f;
            return true;
        }
    }
    if (sum <= 0.0f) return false;
    float left = next_f01(rng) * sum;
    size_t pick = n;
    for (size_t k = 0u; k < n; ++k) {
        if (weight[k] <= 0.0f) continue;
        pick = k;
        left -= weight[k];
        if (left <= 0.0f) break;
    }
    const TcSpawnSpot& spot = tc_places_[pick].spots[tc_take_spot(tc_places_[pick], team, rng, i)];
    if (!thinker) tc_found_party(i, pick, spot.node, rng);
    return stand(spot);
}

// Squad Deathmatch: the player is the fourth of a squad. If nobody has fought yet, the bot in that place just is not there;
// later it plays its life to the end and does not come back (tc_sits_out).
void WarSimulation::Impl::tc_make_room() {
    if (sides() <= 2u || (!tc_nobody_moves() && match_.time_s >= 2.0f)) return;
    tc_find_squad();
    uint32_t people = 0u;
    for_people([&](const TcSeat& p) { people += !p.player_.menu_bg_mode && p.my_first_ == my_first_ ? 1u : 0u; });
    const uint32_t i = my_first_ == kTcNobody || people == 0u || people > 4u ? kTcNobody : my_first_ + 4u - people;
    if (i >= bots() || army_.alive[i] == 0u) return;
    army_.alive[i] = 0u;
    army_.death_timer[i] = 1e6f; // and leaves no body
    tc_[i].life = TcLife::Dead;
}

// Where the player asked to deploy, or the base if that place is no longer open.
void WarSimulation::Impl::tc_place_player(const DeployRequest& req, Vec3& pos, float& yaw) {
    const uint8_t team = tc_team_of(me_);
    tc_leaves_spy(me_);
    const auto stand = [&](const TcSpawnSpot& s) { pos = s.pos; yaw = s.yaw; };
    tc_from_above_ = false;
    start_in_ = kNoWheel;
    const auto get_in = [&](uint32_t vi) {
        Vec3 beside{};
        pos = tc_wheel_beside(vi, 0u, beside) ? beside : vehicles_[vi].pos;
        yaw = vehicles_[vi].yaw;
        start_in_ = vi;
    };
    if (req.spawn_kind == static_cast<uint8_t>(TcSpawnKind::SquadMate) && req.spawn_ref >= 0) {
        const uint32_t mate = static_cast<uint32_t>(req.spawn_ref);
        uint32_t node = 0u;
        if (const uint32_t vi = wheels_.empty() ? kNoWheel : tc_wheel_of(mate); vi != kNoWheel && tc_team_of(mate) == team && tc_may_start_in(vi, team)) {
            get_in(vi);
            tc_score(mate, TcScore::SquadSpawn);
            return;
        }
        if (tc_can_join(mate) && tc_team_of(mate) == team && tc_beside(mate, main_rng_, pos, node, yaw)) {
            tc_score(mate, TcScore::SquadSpawn);
            return;
        }
    }
    if (req.spawn_kind == static_cast<uint8_t>(TcSpawnKind::Vehicle) && req.spawn_ref >= 0 && tc_may_start_in(static_cast<uint32_t>(req.spawn_ref), team)) return get_in(static_cast<uint32_t>(req.spawn_ref));
    if (req.spawn_kind == static_cast<uint8_t>(TcSpawnKind::Spy) || req.spawn_kind == static_cast<uint8_t>(TcSpawnKind::SpyBeacon)) {
        TcSpy& s = spies_[team == 2u ? 1u : 0u];
        const bool room = std::find(s.guests.begin(), s.guests.end(), kTcNobody) != s.guests.end();
        const TcThing* const beacon = req.spawn_kind == static_cast<uint8_t>(TcSpawnKind::SpyBeacon) ? tc_spy_beacon(s) : nullptr;
        uint32_t node = 0u;
        if (!req.spy && room && s.who < army_.active_count) {
            if (beacon != nullptr && tc_step_aside(beacon->pos, main_rng_, pos, node)) {
                yaw = beacon->yaw;
                tc_comes_in(me_, s, true);
                return;
            }
            if (tc_on_the_field(s.who) && tc_beside(s.who, main_rng_, pos, node, yaw)) {
                tc_comes_in(me_, s, false);
                return;
            }
        }
    }
    if (req.spawn_kind == static_cast<uint8_t>(TcSpawnKind::Beacon)) {
        const TcGadgetSpec& spec = GetTcGadgetSpec(KitGadgetId::RadioBeacon);
        for (const TcThing& t : tc_things_) {
            if (static_cast<int32_t>(t.id) != req.spawn_ref || t.team != team || t.fake || t.health <= 0.0f) continue;
            const float a = next_f01(main_rng_) * kTwoPi, r = lerp(spec.chute_min_m, spec.chute_max_m, next_f01(main_rng_));
            const Vec3 beside = t.pos + Vec3{ std::sin(a) * r, 1.0f, std::cos(a) * r }, sky = beside + Vec3{ 0.0f, spec.chute_m, 0.0f };
            ShotHit h;
            uint32_t node = 0u;
            if (spec.chute_m > 0.0f && !tc_ray(beside, sky, h, UINT32_MAX, false)) { // down from the sky with a parachute
                pos = sky;
                tc_from_above_ = true;
            } else if (!tc_step_aside(t.pos, main_rng_, pos, node)) {
                break;
            }
            yaw = t.yaw;
            if (t.owner != me_) tc_score(t.owner, TcScore::SquadSpawn);
            return;
        }
    }
    if (tc_anywhere()) {
        for (TcSpawnPlace& pl : tc_places_) if (pl.team == 0u && pl.cp < 0) return stand(pl.spots[by_zones_ ? tc_zone_spot(pl, team, main_rng_, me_) : tc_quiet_spot(pl, team, main_rng_, me_)]);
    }
    const int32_t want = req.spawn_kind == static_cast<uint8_t>(TcSpawnKind::Flag) && req.spawn_ref >= 0 ? req.spawn_ref : req.cp_index;
    TcSpawnPlace* base = nullptr;
    for (TcSpawnPlace& pl : tc_places_) {
        if (pl.team != 0u && pl.team != team) continue;
        if (pl.cp >= 0) {
            const RuntimeControlPoint& cp = cps_[static_cast<size_t>(pl.cp)];
            if (cp.owner_team != static_cast<int32_t>(team)) continue;
            if (pl.cp == want) return stand(pl.spots[tc_take_spot(pl, team, main_rng_, me_)]);
            if (base && !cp.def.unable_to_change_team) continue;
        }
        base = &pl;
    }
    // The comrade they had chosen fell a moment ago, and their side holds nothing any more: at any flag
    if (!base && tc_shut_out(team)) for (TcSpawnPlace& pl : tc_places_) if (pl.cp >= 0) base = &pl;
    if (base) stand(base->spots[tc_take_spot(*base, team, main_rng_, me_)]);
}

// Before anybody has deployed: the camera and the player wait in the US base.
void WarSimulation::Impl::tc_first_spawn() {
    for (const TcSpawnPlace& pl : tc_places_) {
        if (pl.team == 2u || (pl.cp >= 0 && cps_[static_cast<size_t>(pl.cp)].owner_team != 1)) continue;
        player_respawn_pos_ = pl.spots.front().pos;
        player_respawn_yaw_ = pl.spots.front().yaw;
        break;
    }
    Vec3 sum{};
    float n = 0.0f;
    if (IsRushMode(match_config_.mode)) {
        for (uint32_t m = 0u; m < rush_mcom_count_; ++m) if (rush_mcoms_[m].state.sector == rush_sector_) { sum += rush_mcoms_[m].state.pos; n += 1.0f; }
    } else {
        for (const RuntimeControlPoint& cp : cps_) if (!cp.def.unable_to_change_team) { sum += cp.def.pos; n += 1.0f; }
    }
    if (n > 0.0f) battlefront_center_ = sum / n;
}

// ---------------------------------------------------------------------------------------------------------------------
// The round
// ---------------------------------------------------------------------------------------------------------------------

// How many times longer the defenders' bots stay away in Rush (kDefendersWait)
float WarSimulation::Impl::tc_defenders_wait() const {
    if (defenders_wait_ > 0.0f) return defenders_wait_;
    const bool squads = match_config_.mode == GameMode::SquadRush;
    return tc_by_size(squads ? kSquadDefendersWait : kDefendersWait, match_.scale) * tc_by_size(squads ? squad_rush_wait_ : rush_wait_, match_.scale);
}

// TC's own numbers up to the size of match they were made for; larger armies get more, so that a round lasts as long.
void WarSimulation::Impl::tc_fill_tickets() {
    const uint32_t bots = tc_size();
    const float players = static_cast<float>(bots);
    float scale = 1.0f;
    int32_t us = kSandboxTickets, ru = kSandboxTickets;
    if (IsRushMode(match_config_.mode)) {
        const float attackers = players * static_cast<float>(effective_team1_pct()) / 100.0f;
        scale = std::max(1.0f, attackers / (match_config_.mode == GameMode::SquadRush ? 4.0f : 16.0f));
        us = std::min(60000, static_cast<int32_t>(std::lround(static_cast<float>(tc_rush().tickets) * tc_rush_pool(scale)))); // at TC's own size TC's own number
    } else if (match_config_.mode == GameMode::GunMaster) { // no score to reach: the list has an end
        // Among many somebody is always lucky: with TC's two kills per weapon 256 need little more than half as long as 64
        scale = std::pow(std::max(1.0f, players / 64.0f), 0.2f);
        us = match_.kills[0];
        ru = match_.kills[1];
    } else if (IsDeathmatchMode(match_config_.mode)) {
        scale = std::max(1.0f, players / (match_config_.mode == GameMode::SquadDeathmatch ? 16.0f : 24.0f));
        match_.tickets_max = static_cast<int32_t>(std::lround(static_cast<float>(tc_deathmatch().kills) * scale));
        us = match_.kills[0];
        ru = match_.kills[1];
    } else {
        scale = std::max(1.0f, players / (match_config_.mode == GameMode::Domination ? 16.0f : 64.0f));
        if (bots > 0u) {
            us = static_cast<int32_t>(std::lround(static_cast<float>(tc_conquest().Tickets(0u)) * scale));
            ru = static_cast<int32_t>(std::lround(static_cast<float>(tc_conquest().Tickets(1u)) * scale));
        }
    }
    match_.scale = scale;
    if (!IsDeathmatchMode(match_config_.mode)) match_.tickets_max = IsRushMode(match_config_.mode) ? us : std::max(us, ru);
    team1_tickets_ = us;
    team2_tickets_ = ru;
}

// The commander of one side says something, and that side reads it on the screen.
void WarSimulation::Impl::tc_tell(TcAnnounce line, uint8_t team, int32_t arg) {
    if (team == 0u || team > sides()) return;
    frame_announcements_.push_back({ line, team, static_cast<int8_t>(arg) });
    const char at = static_cast<char>('A' + std::max(0, arg));
    char id[64] = "", text[64] = "";
    const auto tip = [&] { for_turns([&] { if (team == tc_team_of(me_) && !player_.menu_bg_mode) tc_tip(5.0f, "", id, text); }); };
    // "BASE A IS TAKEN" and "GO GO GO!" are in TC's files too, for a line that none of its screens for several players has: only the voice says so
    switch (line) {
    case TcAnnounce::McomArmedByUs:
    case TcAnnounce::McomArmedByThem:
        std::snprintf(id, sizeof(id), "ID_H_MES_UI_RUSH_OBJECTIVE_%c_ARMED", at);
        std::snprintf(text, sizeof(text), "OBJECTIVE %c ARMED!", at);
        tip();
        break;
    case TcAnnounce::McomDisarmedByUs:
    case TcAnnounce::McomDisarmedByThem:
        std::snprintf(id, sizeof(id), "ID_H_MES_UI_RUSH_OBJECTIVE_%c_DISARMED", at);
        std::snprintf(text, sizeof(text), "OBJECTIVE %c DISARMED!", at);
        tip();
        break;
    default: break;
    }
}

// A short line at the right edge of the player's screen, sometimes with a second one below it. There is only one at a time.
void WarSimulation::Impl::tc_tip(float life_s, const char* key, const char* id, const char* words, const char* key2, const char* id2, const char* words2) {
    tooltip_ = TcTooltip{ tooltip_.number + 1u };
    tooltip_.life_sec = life_s;
    const char* const rows[2][3] = { { key, id, words }, { key2, id2, words2 } };
    for (size_t k = 0u; k < 2u; ++k) {
        std::snprintf(tooltip_.key[k], sizeof(tooltip_.key[k]), "%s", rows[k][0]);
        std::snprintf(tooltip_.id[k], sizeof(tooltip_.id[k]), "%s", rows[k][1]);
        std::snprintf(tooltip_.text[k], sizeof(tooltip_.text[k]), "%s", rows[k][2]);
    }
}

// Rush: the list of objectives on the player's screen. It comes a while after a base has opened or fallen, and at once when one of
// its stations is gone (`gone`, -1 = none): that one is struck through while the player looks on.
void WarSimulation::Impl::tc_show_objectives(int32_t gone) {
    const TcRushRules& r = tc_rush();
    const bool attacks = tc_team_of(me_) == 1u, several = rush_mcom_count_ > rush_total_sectors_;
    TcObjectiveList l{ objectives_.number + 1u };
    const auto line = [&](const std::string& id, const std::string& words, bool sub) -> TcObjectiveLine& {
        TcObjectiveLine& o = l.lines.emplace_back();
        std::snprintf(o.id, sizeof(o.id), "ID_H_OBJ_UI_RUSH_%s", id.c_str());
        std::snprintf(o.text, sizeof(o.text), "%s", words.c_str());
        o.sub = sub;
        return o;
    };
    if (gone < 0 && match_.list_fallen) {
        line(attacks ? "BASE_TAKEN" : "BASE_LOST", attacks ? "BASE TAKEN" : "BASE LOST", false);
        TcObjectiveLine& what = line(attacks ? "AWAIT_ORDERS_TO_MOVE_UP_TO_NEXT_BASE" : "FALL_BACK", attacks ? "WAIT FOR THE ORDER TO ADVANCE" : "FALL BACK!", true);
        what.done = !attacks;
        const float whole = std::max(0.0f, r.fallen_text_s[attacks ? 0 : 1] - l.Complete());
        l.done_sec = attacks ? 0.0f : whole;
        l.stay_sec = attacks ? whole : whole + 1.0f;
    } else {
        line(std::string(attacks ? "ATTACK" : "DEFEND") + "_THE_BASE_OBJECTIVE" + (several ? "S" : ""),
             std::string(attacks ? "ATTACK" : "DEFEND") + " THE BASE OBJECTIVE" + (several ? "S!" : "!"), false);
        for (const bool done : { true, false }) { // those that are done stand first
            for (uint32_t m = 0u; m < rush_mcom_count_; ++m) {
                const RushMcomState& c = rush_mcoms_[m].state;
                if (c.sector != rush_sector_ || (c.state == 2u) != done) continue;
                const std::string at(1u, static_cast<char>('A' + c.index));
                TcObjectiveLine& o = line("OBJECTIVE_" + at, "OBJECTIVE " + at, true);
                o.done = done;
                o.was_done = done && static_cast<int32_t>(m) != gone;
            }
        }
        l.stay_sec = r.text_s;
    }
    objectives_ = std::move(l);
}

void WarSimulation::Impl::tc_end_round(uint8_t winner) {
    if (round_over_) return;
    round_over_ = true;
    winner_team_ = winner;
    match_.bleeding = 0u;
    match_.list_s = -1.0f;
    for_turns([&] {
        outside_s_ = -1.0f;
        seat_->objectives_.lines.clear();
    });
    tc_tell(TcAnnounce::Victory, winner, -1);
    for (uint8_t t = 1u; t <= sides(); ++t) if (t != winner) tc_tell(TcAnnounce::Defeat, t, -1);
}

// Whether a side can still send somebody: in Rush the attackers' reinforcements run out.
bool WarSimulation::Impl::tc_may_deploy(uint8_t team) const {
    if (round_over_) return false;
    if (!tc_match() || army_.active_count == 0u) return true;
    if (tc_bombers_come() && team == 2u) return false; // the next base can be reached in a moment; the attackers' new places are out here
    if (IsRushMode(match_config_.mode)) return team != 1u || team1_tickets_ > 0;
    return true;
}

// Conquest on a map where this side has no base: with its last flag gone it loses tickets faster, and one only comes back at the
// squad (TC's own description of Conquest Assault).
bool WarSimulation::Impl::tc_shut_out(uint8_t team) const {
    if (match_config_.mode != GameMode::Conquest || !rules_ || team < 1u || team > 2u || !tc_conquest().no_base[team - 1u]) return false;
    return std::none_of(cps_.begin(), cps_.end(), [&](const RuntimeControlPoint& cp) { return cp.owner_team == static_cast<int32_t>(team); });
}

// Once per tick, after everybody has moved and fought.
void WarSimulation::Impl::tc_update_match(float dt) {
    heckled_s_ += dt;
    for_turns([&] {
        for (TcMessage& m : tc_messages_) m.age_sec += dt;
        std::erase_if(tc_messages_, [](const TcMessage& m) { return m.age_sec > m.life_sec; });
        TcTooltip& tip = seat_->tooltip_;
        if (tip.life_sec > 0.0f && (tip.age_sec += dt) > tip.life_sec + TcTooltip::kLeaves) tip.life_sec = 0.0f;
        TcObjectiveList& list = seat_->objectives_;
        if (!list.lines.empty() && (list.age_sec += dt) > list.Gone()) list.lines.clear();
        tc_update_board();
        tc_update_career(dt);
    });
    tc_keep_diary(dt);
    if (round_over_) match_.over_s += dt;
    if (round_over_ || match_.hold) return;
    if (match_.preround_s > 0.0f) {
        match_.preround_s = std::max(0.0f, match_.preround_s - dt);
        return;
    }
    if (match_.time_s <= 0.0f) {
        if (IsRushMode(match_config_.mode)) {
            tc_tell(TcAnnounce::AttackStart, 1u);
            tc_tell(TcAnnounce::DefendStart, 2u);
            match_.list_s = tc_rush().text_after_s;
        } else {
            for (uint8_t t = 1u; t <= sides(); ++t) tc_tell(IsDeathmatchMode(match_config_.mode) ? TcAnnounce::DeathmatchStart : TcAnnounce::ConquestStart, t);
        }
    }
    match_.time_s += dt;
    if (IsRushMode(match_config_.mode)) {
        tc_update_rush(dt);
        tc_dress_crates();
    } else if (IsDeathmatchMode(match_config_.mode)) tc_update_deathmatch(dt);
    else tc_update_conquest(dt);
    if (round_over_) return;
    tc_park_event(dt);
    for_turns([&] { tc_watch_edge(dt); });
    tc_burn(dt);
    tc_lose_marks(dt);
    tc_catch_fallen();
    tc_tell_standing();
}

// Who is ahead, once it matters
void WarSimulation::Impl::tc_tell_standing() {
    if (army_.active_count == 0u || match_.tickets_max <= 0 || IsDeathmatchMode(match_config_.mode)) return; // tc_tell_score has those
    const float most = static_cast<float>(match_.tickets_max);
    if (IsRushMode(match_config_.mode)) {
        if ((match_.told_low & 1u) == 0u && static_cast<float>(team1_tickets_) <= 0.2f * most) {
            match_.told_low |= 1u;
            tc_tell(TcAnnounce::OurTicketsLow, 1u);
            tc_tell(TcAnnounce::TheirTicketsLow, 2u);
        }
        return;
    }
    const float us = static_cast<float>(team1_tickets_), ru = static_cast<float>(team2_tickets_);
    for (uint8_t t = 1u; t <= 2u; ++t) {
        const float own = t == 1u ? us : ru, other = t == 1u ? ru : us;
        const uint8_t low = static_cast<uint8_t>(1u << (t - 1u)), half = static_cast<uint8_t>(4u << (t - 1u));
        if ((match_.told_low & low) == 0u && own <= 0.2f * most) {
            match_.told_low |= low;
            tc_tell(TcAnnounce::OurTicketsLow, t);
            tc_tell(TcAnnounce::TheirTicketsLow, static_cast<uint8_t>(3u - t));
        }
        if ((match_.told_low & half) == 0u && own <= 0.5f * most && other - own > 0.1f * most) {
            match_.told_low |= half;
            tc_tell(TcAnnounce::Losing, t);
            tc_tell(TcAnnounce::Winning, static_cast<uint8_t>(3u - t));
        }
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// Conquest
// ---------------------------------------------------------------------------------------------------------------------

void WarSimulation::Impl::tc_update_conquest(float dt) {
    if (match_config_.mode == GameMode::Domination) tc_weigh_zones();
    for (RuntimeControlPoint& cp : cps_) cp.team1_count = cp.team2_count = 0;
    const uint32_t n = army_.active_count;
    const size_t flags = std::min(cps_.size(), tc_zones_.size());
    for (uint32_t k = 0u; k <= n; ++k) {
        const uint32_t who = tc_nth(k);
        TcSoldier& s = tc_of(who);
        uint8_t in = 0xFFu;
        if (tc_on_the_field(who) || (!wheels_.empty() && tc_wheel_of(who) != kNoWheel)) {
            const Vec3 at = tc_feet_of(who);
            for (size_t c = 0u; c < flags && in == 0xFFu; ++c) if (tc_zones_[c].Contains(at)) in = static_cast<uint8_t>(c);
        }
        s.zone_s = in == s.zone && in != 0xFFu ? s.zone_s + dt : 0.0f;
        s.zone = in;
        if (in == 0xFFu || tc_disguised(who)) continue; // whoever passes for one of the others takes no flag from them
        if (tc_team_of(who) == 1u) ++cps_[in].team1_count;
        else ++cps_[in].team2_count;
    }

    const TcConquestRules& r = tc_conquest();
    int32_t held[3] = {}, open = 0;
    for (uint32_t c = 0u; c < flags; ++c) {
        RuntimeControlPoint& cp = cps_[c];
        if (cp.def.unable_to_change_team) continue;
        ++open;
        const int32_t more = cp.team1_count - cp.team2_count;
        const float before = cp.capture_progress;
        if (more != 0) {
            const uint8_t side = more > 0 ? 1u : 2u;
            const float way = more > 0 ? 1.0f : -1.0f;
            const float hands = std::min(r.extra_max, 1.0f + r.extra_soldier * static_cast<float>(std::abs(more) - 1));
            const float needs = cp.capture_progress * way < 0.0f ? r.neutralize_s : r.capture_s;
            cp.capture_progress = clamp_val(cp.capture_progress + way * hands * dt / std::max(0.1f, needs), -1.0f, 1.0f);
            if (cp.owner_team != 0 && cp.owner_team != static_cast<int32_t>(side) && cp.capture_progress * way >= 0.0f) {
                cp.owner_team = 0;
                cp.capture_progress = 0.0f; // from here it goes up for the other side
                tc_flag_changed(c, side, false);
            } else if (cp.owner_team == 0 && cp.capture_progress * way >= 1.0f) {
                cp.owner_team = static_cast<int32_t>(side);
                tc_flag_changed(c, side, true);
            }
            if ((before == 0.0f || std::fabs(before) == 1.0f) && cp.capture_progress != before && cp.owner_team != static_cast<int32_t>(side)) {
                // Somebody calls it in
                uint32_t caller = kTcNobody;
                for (uint32_t i = 0u; i < bots() && caller == kTcNobody; ++i) if (tc_[i].zone == c && army_.team[i] == side) caller = i;
                tc_say(caller, TcVoice::TakingFlag);
            }
        } else if (cp.team1_count == 0) {
            // Nobody there: it goes back to whoever holds it
            const float rest = cp.owner_team == 1 ? 1.0f : (cp.owner_team == 2 ? -1.0f : 0.0f);
            const float step = r.return_share * dt / std::max(0.1f, cp.owner_team == 0 ? r.capture_s : r.neutralize_s);
            cp.capture_progress = std::fabs(rest - cp.capture_progress) <= step ? rest : cp.capture_progress + (rest > cp.capture_progress ? step : -step);
        }
        ++held[clamp_val(cp.owner_team, 0, 2)];
    }

    if (n == 0u) return; // nobody to play against
    // Whoever holds the larger part of the map wears the other side down
    uint8_t bleeding = 0u;
    for (uint8_t t = 1u; t <= 2u; ++t) {
        float loss = r.BleedPerMin(held[3u - t], held[t]);
        if (tc_shut_out(t)) {
            loss = std::max(loss, r.bleed_nothing_held);
            bool left = false; // once the last of them has fallen, and no beacon stands, nobody can take a flag back
            for (uint32_t i = 0u; i < n && !left; ++i) left = army_.team[i] == t && (tc_is_up(i) || tc_has_a_place(i));
            for_people([&](const TcSeat& p) { left = left || (tc_team_of(p.who) == t && tc_is_up(p.who)); });
            if (!left) (t == 1u ? team1_tickets_ : team2_tickets_) = 0;
        }
        if (loss <= 0.0f) continue;
        bleeding |= static_cast<uint8_t>(1u << (t - 1u));
        float& due = match_.bleed_due[t - 1u];
        due += loss * match_.scale * dt / 60.0f;
        const int32_t whole = static_cast<int32_t>(due);
        due -= static_cast<float>(whole);
        int32_t& tickets = t == 1u ? team1_tickets_ : team2_tickets_;
        tickets = std::max(0, tickets - whole);
    }
    const uint8_t all = open > 0 && held[1] == open ? 1u : (open > 0 && held[2] == open ? 2u : 0u);
    if (all != match_.all_held && all != 0u) {
        tc_tell(TcAnnounce::WeHoldAll, all);
        tc_tell(TcAnnounce::TheyHoldAll, static_cast<uint8_t>(3u - all));
    } else {
        for (uint8_t t = 1u; t <= 2u; ++t) {
            const uint8_t bit = static_cast<uint8_t>(1u << (t - 1u));
            if ((bleeding & bit) == 0u || (match_.bleeding & bit) != 0u) continue;
            tc_tell(TcAnnounce::WeBleed, t);
            tc_tell(TcAnnounce::TheyBleed, static_cast<uint8_t>(3u - t));
        }
    }
    match_.all_held = all;
    match_.bleeding = bleeding;
    if (team1_tickets_ <= 0 || team2_tickets_ <= 0) tc_end_round(team1_tickets_ >= team2_tickets_ ? 1u : 2u);
}

// A flag has come down, or gone up for `side`.
void WarSimulation::Impl::tc_flag_changed(uint32_t flag, uint8_t side, bool up) {
    // The one who has been there longest did it, the others helped
    uint32_t first = kTcNobody;
    float longest = -1.0f;
    const uint32_t n = army_.active_count;
    for (uint32_t k = 0u; k <= n; ++k) {
        const uint32_t who = tc_nth(k);
        const TcSoldier& s = tc_of(who);
        if (s.zone != flag || tc_team_of(who) != side || s.zone_s <= longest) continue;
        longest = s.zone_s;
        first = who;
    }
    for (uint32_t k = 0u; k <= n; ++k) {
        const uint32_t who = tc_nth(k);
        if (tc_of(who).zone != flag || tc_team_of(who) != side) continue;
        if (up) tc_score(who, who == first ? TcScore::FlagCapture : TcScore::FlagCaptureAssist);
        else tc_score(who, who == first ? TcScore::FlagNeutralize : TcScore::FlagNeutralizeAssist);
        if (up) tc_order_followed(who, true, static_cast<int32_t>(flag));
    }
    const uint8_t other = static_cast<uint8_t>(3u - side);
    if (up) {
        int32_t& tickets = other == 1u ? team1_tickets_ : team2_tickets_;
        tickets = std::max(0, tickets - static_cast<int32_t>(std::lround(static_cast<float>(tc_conquest().capture_cost) * match_.scale)));
        tc_tell(TcAnnounce::FlagCaptured, side, static_cast<int32_t>(flag));
        tc_say(first, TcVoice::HoldingFlag);
    } else {
        tc_tell(TcAnnounce::FlagNeutralized, side, static_cast<int32_t>(flag));
        tc_tell(TcAnnounce::FlagLost, other, static_cast<int32_t>(flag));
    }
    major_flag_flip_t1_ = major_flag_flip_t2_ = true;
    theater_cmd_timer_ = 2.5f;
}

// ---------------------------------------------------------------------------------------------------------------------
// Rush
// ---------------------------------------------------------------------------------------------------------------------

// The M-COM station this soldier can arm or disarm from where they stand, -1 = none.
int32_t WarSimulation::Impl::tc_crate_for(uint32_t who) const {
    if (!IsRushMode(match_config_.mode) || round_over_ || match_.hold || match_.preround_s > 0.0f || !tc_base_open() || !tc_on_the_field(who) || tc_of(who).scene >= 0) return -1;
    const uint8_t wants = tc_team_of(who) == 1u ? 0u : 1u; // attackers one that is whole, defenders one that is armed
    float yaw = 0.0f;
    const Vec3 at = tc_hands_of(who, yaw);
    const float reach = tc_rush().use_radius + 0.35f;
    int32_t best = -1;
    float nearest = reach;
    for (uint32_t m = 0u; m < rush_mcom_count_; ++m) {
        const RushMcomState& c = rush_mcoms_[m].state;
        if (c.sector != rush_sector_ || c.state != wants || std::fabs(c.pos.y - at.y) > 1.6f) continue;
        const float d = flat_distance(c.pos, at);
        if (d >= nearest) continue;
        if (who == me_ && d > 0.2f && (std::sin(yaw) * (c.pos.x - at.x) + std::cos(yaw) * (c.pos.z - at.z)) / d < 0.35f) continue;
        nearest = d;
        best = static_cast<int32_t>(m);
    }
    return best;
}

// Which bot goes to an M-COM station to use it. Before phase 3 only.
void WarSimulation::Impl::tc_plan_crates() {
    if (!IsRushMode(match_config_.mode) || !tc_match()) return;
    const uint32_t n = bots();
    for (uint32_t i = 0u; i < n; ++i) tc_[i].crate = -1;
    for (uint32_t m = 0u; m < rush_mcom_count_; ++m) {
        RuntimeRushMcom& rm = rush_mcoms_[m];
        const RushMcomState& c = rm.state;
        const bool open = c.sector == rush_sector_ && c.state != 2u && !round_over_ && !match_.hold && match_.preround_s <= 0.0f && tc_base_open();
        const uint8_t side = c.state == 0u ? 1u : 2u; // who wants something from it
        const auto willing = [&](uint32_t i, float far_m) {
            if (i >= n || army_.alive[i] == 0u || army_.team[i] != side || rm.since_s < station_wits_ * lerp(1.7f, 0.5f, tc_[i].talent.reflex) || (tc_[i].carries == TcCarries::Knife && (spies_[0].who != i || !spies_[0].sets || spies_[0].station != m)) || army_.in_vehicle_cabin[i] != 0u || tc_[i].patient != kTcNobody || army_.vault_active[i] != 0u || tc_[i].scene >= 0) return false;
            const Vec3 at = tc_feet_of(i);
            return std::fabs(at.y - c.pos.y) <= 1.8f && flat_distance(at, c.pos) <= far_m;
        };
        if (rm.sent != kTcNobody) {
            const bool ok = open && willing(rm.sent, 14.0f);
            const bool close = ok && flat_distance(tc_feet_of(rm.sent), c.pos) < 2.2f;
            if (!ok || (!close && army_.own_sight_age[rm.sent] < 0.4f)) rm.sent = kTcNobody;
        }
        if (open && rm.sent == kTcNobody && seat_of(rm.user) == nullptr && (sim_tick_ + m) % 4u == 0u) {
            float best = 9.0f;
            uint32_t who = kTcNobody;
            const int x0 = grid_.cell_x(c.pos.x - best), x1 = grid_.cell_x(c.pos.x + best);
            const int z0 = grid_.cell_z(c.pos.z - best), z1 = grid_.cell_z(c.pos.z + best);
            for (int cz = z0; cz <= z1; ++cz) for (int cx = x0; cx <= x1; ++cx) {
                uint32_t i = grid_.cell_head[static_cast<uint32_t>(cz * SpatialGrid::kGridDim + cx)].load(std::memory_order_relaxed);
                for (; i != SpatialGrid::kInvalidId; i = grid_.next_soldier[i]) {
                    if (!willing(i, 9.0f)) continue;
                    const Vec3 at = tc_feet_of(i);
                    const float d = flat_distance(at, c.pos);
                    if (d > best || (d == best && i > who)) continue;
                    if (d > 3.0f && army_.own_sight_age[i] < 1.5f) continue; // busy
                    // Up to the edge of the station: it would be in its own way
                    const Vec3 to = c.pos + (at - c.pos) * (0.9f / std::max(0.9f, d));
                    if (!can_see({ at.x, at.y + 1.1f, at.z }, { to.x, c.pos.y + 0.9f, to.z })) continue;
                    best = d;
                    who = i;
                }
            }
            rm.sent = who;
        }
        if (seat_of(rm.user) == nullptr) rm.user = kTcNobody; // people let go by themselves
        if (!open || rm.sent == kTcNobody) continue;
        tc_[rm.sent].crate = static_cast<int8_t>(m);
        if (rm.user == kTcNobody && flat_distance(tc_feet_of(rm.sent), c.pos) <= kCrateNear) {
            rm.user = rm.sent;
            army_.fire_cooldown[rm.sent] = std::max(army_.fire_cooldown[rm.sent], 0.25f); // both hands are taken
            army_.crouched[rm.sent] = 1u;
            army_.stance_hold_timer[rm.sent] = std::max(army_.stance_hold_timer[rm.sent], 0.3f);
        }
    }
}

void WarSimulation::Impl::tc_update_rush(float dt) {
    const TcRushRules& r = tc_rush();
    if (match_.fallback_s > 0.0f && (match_.fallback_s = std::max(0.0f, match_.fallback_s - dt)) <= 0.0f) tc_base_opens();
    if (match_.list_s >= 0.0f && (match_.list_s -= dt) < 0.0f) {
        match_.list_s = -1.0f;
        for_turns([&] { tc_show_objectives(-1); });
    }
    bool ticking = false, all_gone = rush_mcom_count_ > 0u;
    for (uint32_t m = 0u; m < rush_mcom_count_; ++m) {
        RuntimeRushMcom& rm = rush_mcoms_[m];
        RushMcomState& c = rm.state;
        if (c.sector != rush_sector_ || c.state == 2u) continue;
        const uint8_t side = c.state == 0u ? 1u : 2u;
        rm.since_s = std::min(99.0f, rm.since_s + dt);
        float yaw = 0.0f;
        const bool used = rm.user != kTcNobody && tc_on_the_field(rm.user) && tc_team_of(rm.user) == side &&
                          flat_distance(tc_hands_of(rm.user, yaw), c.pos) <= r.use_radius + 0.6f;
        const int32_t arg = c.index;
        float& progress = c.state == 0u ? c.arm_progress : c.defuse_progress;
        if (used) {
            if (progress <= 0.0f) {
                tc_say(rm.user, c.state == 0u ? TcVoice::ArmingMcom : TcVoice::DisarmingMcom);
                tc_shows_colours(rm.user); // none of the others would do that
            }
            progress += dt / std::max(0.1f, c.state == 0u ? r.arm_s : r.disarm_s);
            tc_hear_station(m, dt);
        } else {
            progress = 0.0f;
        }
        if (progress >= 1.0f) {
            const uint32_t by = rm.user;
            c.arm_progress = c.defuse_progress = 0.0f;
            rm.user = rm.sent = kTcNobody;
            rm.since_s = 0.0f;
            if (c.state == 0u) {
                c.state = 1u;
                tc_cover_station(m);
                c.fuse_timer = r.fuse_s;
                rm.armed_by = by;
                tc_score(by, TcScore::CrateArm);
                tc_who_saw_it(by, kTcNobody, TcBlown::Charge);
                tc_order_followed(by, true, -1, rm.nav_node);
                tc_tell(TcAnnounce::McomArmedByUs, 1u, arg);
                tc_tell(TcAnnounce::McomArmedByThem, 2u, arg);
            } else {
                c.state = 0u;
                c.fuse_timer = 0.0f;
                rm.armed_by = kTcNobody;
                tc_score(by, TcScore::CrateDisarm);
                tc_order_followed(by, false, -1, rm.nav_node);
                tc_tell(TcAnnounce::McomDisarmedByUs, 2u, arg);
                tc_tell(TcAnnounce::McomDisarmedByThem, 1u, arg);
            }
            rush_picture_ = 0u;
        } else if (c.state == 1u) {
            c.fuse_timer = std::max(0.0f, c.fuse_timer - dt);
            if (c.fuse_timer <= 0.0f && c.defuse_progress <= 0.0f) { // it waits for somebody who is at it
                c.state = 2u;
                tc_score(rm.armed_by, TcScore::CrateDestroy);
                tc_tell(TcAnnounce::McomDestroyedByUs, 1u, arg);
                tc_tell(TcAnnounce::McomDestroyedByThem, 2u, arg);
                tc_crate_blows(m);
                for_turns([&] { tc_show_objectives(static_cast<int32_t>(m)); });
            }
        }
        ticking = ticking || c.state == 1u;
        all_gone = all_gone && c.state == 2u;
    }
    if (all_gone) {
        if (rush_sector_ + 1u >= rush_total_sectors_) tc_end_round(1u);
        else if (tc_way_opens()) tc_next_stage();
        return;
    }
    if (team1_tickets_ > 0 || army_.active_count == 0u) return;
    // The attackers are spent. A charge that is ticking may still decide it, and so may those who are left.
    if (ticking) {
        if (!match_.overtime) {
            tc_tell(TcAnnounce::Overtime, 1u);
            tc_tell(TcAnnounce::Overtime, 2u);
        }
        match_.overtime = true;
        return;
    }
    tc_end_round(2u);
}

// Somebody is at work on a station: the others close by hear the keys and turn round, some sooner, some later, some not at all.
void WarSimulation::Impl::tc_hear_station(uint32_t m, float dt) {
    const RuntimeRushMcom& rm = rush_mcoms_[m];
    const Vec3 at = tc_feet_of(rm.user);
    const uint8_t team = tc_team_of(rm.user);
    if (tc_disguised(rm.user)) return;
    for (uint32_t i = 0u; i < bots(); ++i) {
        if (army_.alive[i] == 0u || army_.team[i] == team || std::fabs(army_.pos_y[i] - at.y) > 2.0f) continue;
        const float d = std::hypot(army_.pos_x[i] - at.x, army_.pos_z[i] - at.z);
        if (d > 7.0f || army_.own_sight_age[i] < 0.5f || army_.heard_threat_age[i] < 1.5f) continue; // busy
        const float rate = station_ears_ * lerp(0.15f, 0.75f, tc_[i].talent.wits) * (d < 3.0f ? 1.5f : 1.0f) * (1.0f - 0.6f * minds_[i].tunnel);
        if (next_f01(army_.rng_state[i]) >= rate * dt) continue;
        army_.heard_threat_x[i] = at.x;
        army_.heard_threat_z[i] = at.z;
        army_.heard_threat_age[i] = 0.0f;
    }
}

// The charge is set. Those who are there and have no view of it look for a better place, the bright ones first.
void WarSimulation::Impl::tc_cover_station(uint32_t m) {
    const int32_t goal = goal_fields_.Valid() ? goal_fields_.Find(rush_mcoms_[m].nav_node) : -1;
    if (goal < 0) return;
    for (uint32_t i = 0u; i < bots(); ++i) {
        const TcSoldier& s = tc_[i];
        if (army_.alive[i] == 0u || army_.team[i] != 1u || s.place_goal != goal || s.place_waits) continue;
        const TcLookout* view = tc_lookout(goal, 1u, s.place);
        if (view && view->sees_station) army_.look_yaw[i] = view->to_station;
        else army_.hold_timer[i] = std::min(army_.hold_timer[i], lerp(3.0f, 0.4f, s.talent.wits));
    }
}

// The charge goes off. In TC it wrecks the station and hurts nobody.
void WarSimulation::Impl::tc_crate_blows(uint32_t m) {
    const RuntimeRushMcom& rm = rush_mcoms_[m];
    sync_rush_mcom_colliders();
    const Vec3 at = rm.state.pos + Vec3{ 0.0f, 0.8f, 0.0f };
    if (rm.objects >= 0) {
        destruction_.BreakRest(static_cast<uint32_t>(crate_objects_[static_cast<size_t>(rm.objects)].ids.station), at);
    } else {
        static constexpr uint32_t kFx = TcName("fx/destruction/specific/props/capturepointcomputer/fx_capturepointcomputer_destruction");
        frame_fx_.push_back({ kFx, at, { 0.0f, 1.0f, 0.0f }, 1.0f });
    }
    loose_debris_.Push(at, 5.0f, 2000.0f);
    if (distance_sq(at, ears_near(at)) < 60.0f * 60.0f) recent_explosion_energy_ = std::min(1.0f, recent_explosion_energy_ + 0.4f);
    if (!tc_own_fx_) {
        EmitTcExplosion(at, 5.0f, 1.0f, false, main_rng_, [&](const ExplosionParticleSpec& spec) { append_explosion_particle(spec); },
                         [](const ExplosionDebrisSpec&) {});
    }
}

// Both stations of a base are gone: everybody hears of it, and the attackers get fresh tickets. The defenders may go on to the
// next base at once, the attackers have to wait for their orders.
void WarSimulation::Impl::tc_base_lost() {
    match_.fallback_s = tc_rush().fallback_s;
    match_.list_s = tc_rush().text_after_s;
    match_.list_fallen = true;
    match_.overtime = false;
    match_.told_low = 0u;
    tc_fill_tickets();
    tc_tell(TcAnnounce::AdvanceToNextBase, 1u);
    tc_tell(TcAnnounce::FallBackToNextBase, 2u);
}

// The orders are here: up to the next base.
void WarSimulation::Impl::tc_base_opens() {
    match_.list_s = tc_rush().text_after_s;
    match_.list_fallen = false;
    rush_picture_ = 0u;
    tc_tell(TcAnnounce::MoveUp, 1u);
    tc_tell(TcAnnounce::FallBack, 2u);
}

// The ground the attackers wait on until then, null = they need not wait.
const TcArea* WarSimulation::Impl::tc_waits_on() const {
    if (!tc_layout_ || !IsRushMode(match_config_.mode) || tc_base_open()) return nullptr;
    const uint32_t next = tc_next_base();
    return next > 0u && next <= tc_rush().stages.size() ? &tc_rush().stages[next - 1u].combat[0] : nullptr;
}

// Where this side may be at the moment, null = anywhere.
const TcArea* WarSimulation::Impl::tc_ground(uint8_t team) const {
    if (!tc_layout_ || team == 0u || team > sides()) return nullptr;
    if (IsDeathmatchMode(match_config_.mode)) return &tc_deathmatch().combat;
    if (!IsRushMode(match_config_.mode)) return &tc_conquest().combat[team - 1u];
    if (team == 1u) if (const TcArea* const old = tc_waits_on()) return old;
    const uint32_t s = tc_next_base();
    return s < tc_rush().stages.size() ? &tc_rush().stages[s].combat[team - 1u] : nullptr;
}

// Where the map changes with the base, bombs have to open the way first, and before them come the voices of their pilots.
// Until then nobody can get to the next base.
bool WarSimulation::Impl::tc_way_opens() {
    const TcRushEvent& e = tc_rush().first_fall;
    if (!tc_layout_ || tc_stage_bit(rush_sector_ + 1u) == match_.stage_bit) {
        tc_base_lost();
        return true;
    }
    if (!match_.event) {
        match_.event = true;
        match_.event_s = -e.talk_s;
        tc_base_lost();
        tc_lay_out_spawns();
        for (const TcRushEvent::Object& o : e.wrecks) {
            const int32_t at = destruction_.Standing(o.blueprint, o.pos);
            if (at >= 0) destruction_.BreakRest(static_cast<uint32_t>(at), o.pos + Vec3{ 0.0f, 1.5f, 0.0f });
        }
    }
    return match_.event_s >= e.opens_s;
}

// On to the next base.
void WarSimulation::Impl::tc_next_stage() {
    ++rush_sector_;
    const uint8_t bit = tc_stage_bit(rush_sector_);
    if (bit != match_.stage_bit) {
        tc_show_mode(bit);
        match_.stage_bit = bit;
        NavGoalFields routes;
        if (later_fields_.valid()) routes = later_fields_.get();
        tc_use_nav(bit);
        goal_fields_ = std::move(routes);
        tc_reach_.clear();
        for (const uint32_t g : goal_fields_.Goals()) tc_reach_.push_back(tc_hold_reach(g));
        tc_nav_changed();
        tc_plan_guards();
        tc_clear_places();
    }
    rush_picture_ = 0u;
    sync_rush_mcom_colliders();
    tc_lay_out_spawns();
}

// The first base has fallen: pilots on the radio, then their bombs bring the park entrance down on the way into the tunnel.
void WarSimulation::Impl::tc_park_event(float dt) {
    const TcRushEvent& e = tc_rush().first_fall;
    if (!match_.event) return;
    const float before = match_.event_s;
    match_.event_s += dt;
    const auto now = [&](float at) { return before <= at && match_.event_s > at; };
    for (const TcRushEvent::Effect& fx : e.effects) if (now(fx.at_s)) frame_fx_.push_back({ fx.name, fx.pos, fx.up, 1.0f });
    for (const TcRushEvent::Call& c : e.strike) if (now(c.at_s)) frame_named_sounds_.push_back({ c.sound, c.pos, 1.0f, c.event });
    if (before < e.harm_from_s && !e.area.Empty() && sim_tick_ % 8u == 0u) { // whoever has heard the pilots gets out of there
        const Vec2 mid = e.area.Center();
        for (uint32_t i = 0u; i < bots(); ++i) {
            TcSoldier& b = tc_[i];
            if (army_.alive[i] == 0u || !tc_on_the_field(i) || !e.area.Contains(tc_feet_of(i))) continue;
            if (match_.event_s + e.talk_s < lerp(4.0f, 0.8f, b.talent.wits)) continue; // it takes some of them a while
            const float x = army_.pos_x[i] - mid.x, z = army_.pos_z[i] - mid.y, d = std::max(0.1f, std::hypot(x, z));
            b.flee_x = x / d;
            b.flee_z = z / d;
            b.flee_s = std::max(b.flee_s, 0.3f);
        }
    }
    for (const TcRushEvent::Effect& s : e.sounds) {
        if (!now(s.at_s)) continue;
        frame_named_sounds_.push_back({ s.name, s.pos, 1.0f });
        const float d = distance(s.pos, ears_near(s.pos));
        recent_explosion_energy_ = std::min(1.0f, recent_explosion_energy_ + clamp_val(1.2f - d / 120.0f, 0.0f, 0.8f));
        loose_debris_.Push(s.pos, 14.0f, 4000.0f);
        if (!tc_own_fx_) {
            EmitTcExplosion(s.pos, 12.0f, 1.0f, false, main_rng_, [&](const ExplosionParticleSpec& spec) { append_explosion_particle(spec); },
                             [](const ExplosionDebrisSpec&) {});
        }
    }
    if (!e.area.Empty() && match_.event_s > e.harm_from_s && before < e.harm_from_s + e.harm_s) {
        for (uint32_t k = 0u; k <= army_.active_count; ++k) {
            const uint32_t who = tc_nth(k);
            if (!tc_on_the_field(who) || !e.area.Contains(tc_feet_of(who))) continue;
            TcHarm h;
            h.target = who;
            h.damage = e.harm_per_s * dt;
            h.arm = { TcArmKind::Wreckage, 0u };
            h.from = tc_feet_of(who) + Vec3{ 0.0f, 2.0f, 0.0f };
            h.push = { 0.0f, -2.0f, 0.0f };
            tc_hurt(h);
        }
    }
    if (match_.event_s > 30.0f && tc_stage_bit(rush_sector_) == match_.stage_bit) match_.event = false;
}

// ---------------------------------------------------------------------------------------------------------------------
// Deathmatch
// ---------------------------------------------------------------------------------------------------------------------

void WarSimulation::Impl::tc_update_deathmatch(float dt) {
    team1_tickets_ = match_.kills[0];
    team2_tickets_ = match_.kills[1];
    if (tc_gun_master()) {
        tc_tell_score(); // TC gives this mode the voices of a deathmatch: the first kill and whose side leads
        tc_weigh_zones();
        tc_update_gun_master(dt);
        return;
    }
    if (match_.tickets_max <= 0 || army_.active_count == 0u) return;
    if (sides() > 2u) {
        tc_tell_squads();
        tc_weigh_zones();
        size_t most = 0u;
        for (size_t s = 1u; s < kMaxSides; ++s) if (match_.kills[s] > match_.kills[most]) most = s;
        if (match_.kills[most] >= match_.tickets_max) tc_end_round(static_cast<uint8_t>(most + 1u));
        return;
    }
    tc_tell_score();
    tc_weigh_zones();
    if (team1_tickets_ >= match_.tickets_max || team2_tickets_ >= match_.tickets_max) tc_end_round(team1_tickets_ >= team2_tickets_ ? 1u : 2u);
}

// ---------------------------------------------------------------------------------------------------------------------
// The edge of the map, points for the place somebody died at
// ---------------------------------------------------------------------------------------------------------------------

// Smoke that burst round somebody took their mark off them, and for a while nobody can put it back.
void WarSimulation::Impl::tc_lose_marks(float dt) {
    for (uint32_t n = 0u; n <= army_.active_count; ++n) {
        const uint32_t who = tc_nth(n);
        float& left = tc_of(who).unspottable;
        if (left <= 0.0f) continue;
        left -= dt;
        tc_unspot(who);
    }
}

// The fires of the level. A bot that was pushed into one runs for the nearest place outside.
void WarSimulation::Impl::tc_burn(float dt) {
    static constexpr float kEvery = 0.2f;
    burn_s_ += dt;
    if (burn_s_ < kEvery) return;
    const float step = std::exchange(burn_s_, 0.0f);
    for (uint32_t k = 0u; k <= army_.active_count; ++k) {
        const uint32_t who = tc_nth(k);
        if (!tc_on_the_field(who)) continue;
        const Vec3 at = tc_feet_of(who);
        const LevelHurt* const fire = collider_.HurtAt(at, tc_stance_of(who) == 2u ? 0.4f : 1.2f);
        if (!fire) continue;
        TcHarm h;
        h.target = who;
        h.damage = fire->per_s * step;
        h.arm = { TcArmKind::Fire, 0u };
        h.from = at;
        tc_hurt(h);
        if (who >= bots() || !tc_is_up(who)) continue;
        const uint32_t out = nav_.find_nearest_node_3d(at.x, at.y, at.z, true);
        if (out >= nav_.num_nodes()) continue;
        const float x = nav_.node_x[out] - at.x, z = nav_.node_z[out] - at.z, d = std::hypot(x, z);
        if (d < 0.05f) continue;
        TcSoldier& b = tc_[who];
        b.flee_x = x / d;
        b.flee_z = z / d;
        b.flee_s = std::max(b.flee_s, 2.0f * kEvery);
    }
}

// Whoever leaves the ground their side may be on has a few seconds to come back.
void WarSimulation::Impl::tc_watch_edge(float dt) {
    const uint32_t side = tc_team_of(me_) - 1u;
    const TcArea* const ground = tc_ground(tc_team_of(me_));
    if (!ground || ground->Empty() || !tc_on_the_field(me_) || ground->Contains(player_.pos)) {
        outside_s_ = -1.0f;
        return;
    }
    if (outside_s_ < 0.0f) {
        outside_s_ = rules_->general.return_s;
        frame_announcements_.push_back({ TcAnnounce::OutOfBounds, static_cast<uint8_t>(side + 1u), -1, me_ });
    }
    outside_s_ -= dt;
    if (outside_s_ > 0.0f) return;
    outside_s_ = -1.0f;
    TcHarm h;
    h.target = h.by = me_;
    h.by_team = tc_team_of(me_);
    h.damage = 1000.0f;
    h.arm = { TcArmKind::OutOfBounds, 0u };
    h.from = player_.pos + Vec3{ 0.0f, 1.0f, 0.0f };
    tc_of(me_).protect = 0.0f;
    tc_hurt(h);
}

// Under the map there is nothing: whoever slips through is put back on the floor.
void WarSimulation::Impl::tc_catch_fallen() {
    const TcPlace& place = collider_.Place();
    if (place.one_building) {
        // Off the building, like the player: the floor under them is gone, or somebody has pushed them. The way down is long.
        for (uint32_t i = 0u; i < bots(); ++i) {
            if (army_.alive[i] == 0u || army_.pos_y[i] > place.low - 4.0f) continue;
            const uint32_t node = army_.nav_node[i];
            if (node < nav_.num_nodes()) army_.pos_y[i] = nav_.node_y[node];
            TcHarm h;
            h.target = h.by = i;
            h.by_team = army_.team[i];
            h.damage = 1000.0f;
            h.zone = TcBodyZone::Legs;
            h.arm = { TcArmKind::Fall, 0u };
            h.from = { army_.pos_x[i], army_.pos_y[i], army_.pos_z[i] };
            tc_[i].protect = 0.0f;
            tc_hurt(h);
        }
        return;
    }
    if (!terrain_.lowest_floor || sim_tick_ % 16u != 0u) return;
    const float below = terrain_.open_height + 1.0f;
    const auto back = [&](float& x, float& y, float& z) {
        const uint32_t node = nav_.find_nearest_node_3d(x, y + 6.0f, z, true);
        if (node >= nav_.num_nodes()) return;
        x = nav_.node_x[node];
        y = nav_.node_y[node];
        z = nav_.node_z[node];
    };
    for (uint32_t i = 0u; i < bots(); ++i) {
        if (army_.alive[i] == 0u || army_.pos_y[i] > below) continue;
        back(army_.pos_x[i], army_.pos_y[i], army_.pos_z[i]);
        army_.vel_x[i] = army_.vel_y[i] = army_.vel_z[i] = 0.0f;
        army_.wp_count[i] = army_.wp_index[i] = 0u;
    }
    if (tc_on_the_field(me_) && player_.pos.y < below) {
        back(player_.pos.x, player_.pos.y, player_.pos.z);
        player_.vel = {};
    }
}

// Points on top for a kill at a place that matters.
void WarSimulation::Impl::tc_score_ground(uint32_t killer, uint32_t victim) {
    const Vec3 at = tc_feet_of(victim);
    const uint8_t side = tc_team_of(killer);
    if (IsRushMode(match_config_.mode)) {
        for (uint32_t m = 0u; m < rush_mcom_count_; ++m) {
            const RushMcomState& c = rush_mcoms_[m].state;
            if (c.sector != rush_sector_ || c.state == 2u || distance_sq(c.pos, at) > 5.0f * 5.0f) continue; // DICE's patch of September 2012
            tc_score(killer, side == 1u ? TcScore::CrateAttack : TcScore::CrateDefend);
            tc_order_followed(killer, side == 1u, -1, rush_mcoms_[m].nav_node);
            return;
        }
        return;
    }
    if (IsDeathmatchMode(match_config_.mode)) return;
    for (size_t c = 0u; c < std::min(cps_.size(), tc_zones_.size()); ++c) {
        if (cps_[c].owner_team != static_cast<int32_t>(side) || cps_[c].def.unable_to_change_team || !tc_zones_[c].Contains(at)) continue;
        tc_score(killer, TcScore::FlagDefend);
        tc_order_followed(killer, false, static_cast<int32_t>(c));
        return;
    }
}

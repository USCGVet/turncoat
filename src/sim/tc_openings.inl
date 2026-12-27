// Holes that have been blown into walls are ways for the bots. Their floor is made while every wall stands. Where somebody fits
// through a gap, it gets a link across, and the roads to every goal are laid out again. That takes much longer than a frame, so
// it is done on the side and taken over at a tick that is known beforehand: every run of a match has to come out the same.
//
// Deathmatches only: in the other modes the roads around an objective are numbered, and those who go there together
// keep to a number.

namespace {

constexpr float kWaysEvery = 15.0f;       // s from one time the roads are laid out to the next
constexpr uint64_t kWaysTicks = 240u;     // that it may take
constexpr float kThinWall = 50.0f;        // health of a section: plasterboard. Stone is seldom broken through

void add_links(RuntimeNavGraph& nav, const std::vector<TcWay>& ways) {
    if (ways.empty()) return;
    std::vector<std::pair<uint32_t, uint32_t>> ends; // node, way
    for (uint32_t w = 0u; w < ways.size(); ++w) {
        ends.push_back({ ways[w].a, w });
        ends.push_back({ ways[w].b, w });
    }
    std::sort(ends.begin(), ends.end());
    std::vector<uint32_t> first(nav.adj_offsets.size()), to, payload;
    std::vector<float> cost;
    std::vector<uint8_t> flags;
    const size_t most = nav.adj_neighbors.size() + ends.size();
    to.reserve(most); payload.reserve(most); cost.reserve(most); flags.reserve(most);
    size_t next = 0u;
    for (uint32_t u = 0u; u < nav.num_nodes(); ++u) {
        first[u] = static_cast<uint32_t>(to.size());
        for (uint32_t e = nav.adj_offsets[u]; e < nav.adj_offsets[u + 1u]; ++e) {
            to.push_back(nav.adj_neighbors[e]);
            cost.push_back(nav.adj_costs[e]);
            flags.push_back(nav.adj_flags[e]);
            payload.push_back(nav.adj_payload[e]);
        }
        for (; next < ends.size() && ends[next].first == u; ++next) {
            const TcWay& w = ways[ends[next].second];
            to.push_back(w.a == u ? w.b : w.a);
            cost.push_back(w.length);
            flags.push_back(NAV_EDGE_WALK);
            payload.push_back(0u);
        }
    }
    first.back() = static_cast<uint32_t>(to.size());
    nav.adj_offsets = std::move(first);
    nav.adj_neighbors = std::move(to);
    nav.adj_costs = std::move(cost);
    nav.adj_flags = std::move(flags);
    nav.adj_payload = std::move(payload);
}

} // namespace

// Before the map is put up for another round: the floor as it was made. The roads are taken back by ensure_goal_fields().
void WarSimulation::Impl::tc_close_ways() {
    if (ways_job_.valid()) ways_job_.wait();
    ways_job_ = {};
    spare_roads_ = {};
    whole_walls_.reset();
    torn_walls_.clear();
    torn_gap_ = 0u;
    ways_guards_ = -1;
    if (ways_laid_ > 0u) {
        std::swap(first_roads_.nav.node_danger, nav_.node_danger);
        nav_ = std::move(first_roads_.nav);
        goal_fields_.Clear();
    }
    ways_.clear();
    ways_laid_ = 0u;
    ways_due_ = 0.0f;
}

// The map stands: a second floor to put the links into while the first one is in use.
void WarSimulation::Impl::tc_ready_ways() {
    if (!tc_anywhere() || !destruction_.HasThinWalls(kThinWall)) return;
    whole_walls_ = std::make_shared<const StaticCollider>(collider_);
    spare_roads_.nav = nav_;
}

// Looks for a link through a gap in a wall.
void WarSimulation::Impl::tc_look_through(const DestructionWorld::Gap& gap) {
    const auto at = [&](uint32_t n) { return Vec3{ nav_.node_x[n], nav_.node_y[n], nav_.node_z[n] }; };
    const auto close_to = [&](const Vec3& p) {
        constexpr float kReach = 0.75f;
        std::vector<uint32_t> out;
        const auto cell = [&](float v, float lo, float size) { return clamp_val(static_cast<int>((v - lo) / size), 0, nav_.grid_dim - 1); };
        for (int cz = cell(p.z - kReach, nav_.min_z, nav_.cell_d); cz <= cell(p.z + kReach, nav_.min_z, nav_.cell_d); ++cz) {
            for (int cx = cell(p.x - kReach, nav_.min_x, nav_.cell_w); cx <= cell(p.x + kReach, nav_.min_x, nav_.cell_w); ++cx) {
                const size_t c = static_cast<size_t>(cz) * static_cast<size_t>(nav_.grid_dim) + static_cast<size_t>(cx);
                for (uint32_t k = nav_.grid_offset[c]; k < nav_.grid_offset[c + 1u]; ++k) {
                    const uint32_t n = nav_.grid_nodes[k];
                    if (nav_.component_id[n] == nav_.main_component_id && flat_distance(at(n), p) < kReach && std::fabs(nav_.node_y[n] - p.y) < 0.7f) out.push_back(n);
                }
            }
        }
        return out;
    };
    const auto linked = [&](uint32_t a, uint32_t b) {
        for (uint32_t e = nav_.adj_offsets[a]; e < nav_.adj_offsets[a + 1u]; ++e) if (nav_.adj_neighbors[e] == b) return true;
        return std::any_of(ways_.begin(), ways_.end(), [&](const TcWay& w) { return (w.a == a && w.b == b) || (w.a == b && w.b == a); });
    };
    const auto fits = [&](const Vec3& a, const Vec3& b) { // TC's soldier, standing
        const uint32_t steps = static_cast<uint32_t>(std::ceil(flat_distance(a, b) / 0.18f));
        for (uint32_t k = 0u; k <= steps; ++k) { // from the middle outwards
            const uint32_t s = (k & 1u) != 0u ? steps / 2u + (k + 1u) / 2u : steps / 2u - k / 2u;
            const Vec3 p = lerp(a, b, std::min(1.0f, static_cast<float>(s) / static_cast<float>(std::max(1u, steps))));
            Vec3 q = p;
            if (collider_.ResolveCircleXZ(q, 0.35f, 1.72f) && flat_distance(p, q) > 0.10f) return false;
        }
        return true;
    };
    std::vector<TcWay> pairs;
    const std::vector<uint32_t> there = close_to(gap.at - gap.through * 0.7f);
    for (const uint32_t a : close_to(gap.at + gap.through * 0.7f)) for (const uint32_t b : there) {
        if (a == b || std::fabs(nav_.node_y[a] - nav_.node_y[b]) > 0.65f) continue;
        const Vec3 mid = (at(a) + at(b)) * 0.5f;
        if (std::fabs(dot(mid - gap.at, gap.through)) < 0.4f) pairs.push_back({ a, b, distance(at(a), at(b)) });
    }
    std::sort(pairs.begin(), pairs.end(), [](const TcWay& a, const TcWay& b) { return a.length != b.length ? a.length < b.length : std::pair(a.a, a.b) < std::pair(b.a, b.b); });
    for (size_t k = 0u; k < std::min<size_t>(pairs.size(), 6u); ++k) {
        if (linked(pairs[k].a, pairs[k].b)) return;
        if (!fits(at(pairs[k].a), at(pairs[k].b))) continue;
        ways_.push_back(pairs[k]);
        return;
    }
}

// One step a tick: a gap, or the roads.
void WarSimulation::Impl::tc_open_ways() {
    if (!whole_walls_ || !goal_fields_.Valid()) return;
    for (const uint32_t p : destruction_.changed) {
        if (destruction_.IsThinWall(p, kThinWall) && std::find(torn_walls_.begin() + (torn_gap_ > 0u ? 1 : 0), torn_walls_.end(), p) == torn_walls_.end()) torn_walls_.push_back(p);
    }
    if (ways_job_.valid()) {
        if (sim_tick_ < ways_ready_) return;
        spare_roads_ = ways_job_.get();
        if (spare_roads_.fields.Goals() != goal_fields_.Goals()) return;
        std::swap(nav_, spare_roads_.nav);
        std::swap(goal_fields_, spare_roads_.fields);
        std::swap(ways_laid_, spare_roads_.ways);
        std::swap(nav_.node_danger, spare_roads_.nav.node_danger); // what has been learned in the meantime
        std::swap(nav_.placement_cleared, spare_roads_.nav.placement_cleared);
        if (spare_roads_.ways == 0u) {
            first_roads_ = std::exchange(spare_roads_, {});
            first_roads_.mode = nav_mode_;
        }
        for (uint32_t i = 0u; i < army_.active_count; ++i) { // the ways around have other numbers
            if (army_.route_variant[i] >= NavGoalFields::kVariants) army_.route_variant[i] = static_cast<uint8_t>((i >> 2u) % NavGoalFields::kVariants);
        }
        // What each place sees goes with it: they have other numbers as well
        const NavGoalFields& old_roads = spare_roads_.fields.Valid() ? spare_roads_.fields : first_roads_.fields;
        std::vector<uint16_t> had(nav_.num_nodes());
        uint32_t first = 0u;
        tc_unseen_.clear();
        const auto carry = [&](const std::vector<uint32_t>& before, const std::vector<uint32_t>& after, auto& seen, const auto& unknown) {
            for (size_t k = 0u; k < before.size(); ++k) had[before[k]] = static_cast<uint16_t>(k + 1u);
            const auto old = std::move(seen);
            seen.assign(after.size(), unknown);
            for (size_t k = 0u; k < after.size(); ++k) {
                if (const uint16_t h = had[after[k]]; h != 0u && h <= old.size()) seen[k] = old[h - 1u];
                else tc_unseen_.push_back(first + static_cast<uint32_t>(k));
            }
            for (const uint32_t n : before) had[n] = 0u;
            first += static_cast<uint32_t>(after.size());
        };
        const int32_t goals = static_cast<int32_t>(goal_fields_.Goals().size());
        for (auto& plans : tc_guards_) for (int32_t g = 0; g < goals; ++g) carry(old_roads.HoldSpots(g), goal_fields_.HoldSpots(g), plans[static_cast<size_t>(g)].spots, TcLookout{});
        for (int32_t g = 0; g < goals; ++g) carry(old_roads.WaitSpots(g), goal_fields_.WaitSpots(g), tc_open_[static_cast<size_t>(g)], uint8_t{ 64u });
        tc_guard_next_ = tc_guard_due_ = 0u;
        tc_clear_places();
        ways_guards_ = 0;
        return;
    }
    if (ways_guards_ >= 0) {
        tc_plan_guards(ways_guards_);
        if (++ways_guards_ >= 2 * static_cast<int32_t>(goal_fields_.Goals().size())) ways_guards_ = -1;
        return;
    }
    if (!torn_walls_.empty()) {
        const std::vector<DestructionWorld::Gap> gaps = destruction_.Gaps(torn_walls_.front());
        if (torn_gap_ < gaps.size()) tc_look_through(gaps[torn_gap_]);
        if (++torn_gap_ < gaps.size()) return;
        torn_walls_.erase(torn_walls_.begin());
        torn_gap_ = 0u;
        return;
    }
    if (ways_.size() == ways_laid_ || time_sec_ < ways_due_) return;
    ways_due_ = time_sec_ + kWaysEvery;
    ways_ready_ = sim_tick_ + kWaysTicks;
    ways_job_ = std::async(std::launch::async, [r = std::move(spare_roads_), first = &first_roads_.nav, ways = ways_, goals = goal_fields_.Goals(), reach = tc_reach_, walls = whole_walls_]() mutable {
        if (!r.nav.valid()) r.nav = *first;
        add_links(r.nav, { ways.begin() + static_cast<ptrdiff_t>(r.ways), ways.end() });
        r.ways = ways.size();
        r.fields.Build(r.nav, goals, 2u, goals, {}, reach, walls.get());
        return std::move(r);
    });
}

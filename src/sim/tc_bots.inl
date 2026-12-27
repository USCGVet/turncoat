// Bots as people (included by war_simulation.cpp): how good each of them is, their own line through the halls instead of the one
// shortest path, room between them, a place of their own wherever they stop, and getting away from a grenade.

namespace {

// A bell curve: centre 0, two out of three within 1 of it
float gauss(uint64_t& rng) {
    const float u = std::max(1e-6f, 1.0f - next_f01(rng)), v = next_f01(rng);
    return std::sqrt(-2.0f * std::log(u)) * std::cos(kTwoPi * v);
}

// Like an IQ: most people are average, one in six is clearly better, one in six clearly slower, one in fifty brilliant or
// hopeless, and nobody is beyond three spreads. What somebody is good at mostly goes together, but the best shot is not always
// the cleverest. more: by how many spreads everybody is better than people are (TcHouseRules::bots_iq)
TcTalent draw_talent(uint64_t& rng, float more) {
    const float all = gauss(rng);
    const auto part = [&] { return clamp_val(0.5f + (more + 0.8f * all + 0.6f * gauss(rng)) * (1.0f / 6.0f), 0.02f, 0.98f); };
    TcTalent t;
    t.aim = part();
    t.reflex = part();
    t.wits = part();
    t.pace = 0.93f + 0.07f * next_f01(rng);
    return t;
}

} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// Who is next to whom
// ---------------------------------------------------------------------------------------------------------------------

// Everybody on their feet, by cells of two metres, in the order of their numbers: the same on any number of threads. And the
// cover they have picked, whether they are there yet or not.
void WarSimulation::Impl::tc_sort_neighbours() {
    const uint32_t n = army_.active_count;
    tc_unsorted_.clear();
    for (uint32_t i = 0u; i < n; ++i) {
        if (army_.alive[i] == 0u || army_.in_vehicle_cabin[i] != 0u) continue;
        tc_unsorted_.push_back({ army_.pos_x[i], army_.pos_y[i], army_.pos_z[i], army_.vel_x[i], army_.vel_z[i], i, army_.team[i], army_.vault_active[i] != 0u, static_cast<uint8_t>(tc_stance_of(i)) });
    }
    if (tc_is_up(me_) && player_.in_vehicle_idx < 0) {
        tc_unsorted_.push_back({ player_.pos.x, player_.pos.y, player_.pos.z, player_.vel.x, player_.vel.z, me_, tc_team_of(me_), player_.tc.vault != nullptr, static_cast<uint8_t>(tc_stance_of(me_)) });
    }
    sort_into_cells(near_);
    for (uint32_t i = 0u; i < n; ++i) {
        if (army_.alive[i] == 0u || army_.has_cover[i] == 0u) continue;
        const Vec3& at = army_.cover_pos[i];
        tc_unsorted_.push_back({ at.x, at.y, at.z, 0.0f, 0.0f, i, army_.team[i] });
    }
    sort_into_cells(covers_);
}

// How much soldier i would rather not take this cover, because others are there or on their way to it
float WarSimulation::Impl::tc_cover_taken(uint32_t i, const Vec3& at) const {
    float sum = 0.0f;
    const auto count = [&](const TcNeighbour& o) {
        if (o.who == i || std::fabs(o.y - at.y) > 1.6f) return;
        const float d2 = (o.x - at.x) * (o.x - at.x) + (o.z - at.z) * (o.z - at.z);
        if (d2 < 0.75f * 0.75f) sum += 200.0f;
        else if (d2 < 1.9f * 1.9f) sum += 1.6f;
    };
    tc_near(covers_, at.x, at.z, 1.9f, count);
    tc_near(near_, at.x, at.z, 1.9f, [&](const TcNeighbour& o) { if (o.vx * o.vx + o.vz * o.vz < 0.5f) count(o); });
    return sum;
}

// The closest people around soldier i, who walks towards (dx, dz) (nothing: stands).
auto WarSimulation::Impl::tc_elbow_room(uint32_t i, const Vec3& at, float dx, float dz, float space) const -> TcElbow {
    TcElbow e;
    const uint8_t team = army_.team[i];
    const bool walks = dx * dx + dz * dz > 0.25f;
    const float my_side = ((i * 2654435761u) >> 31u) != 0u ? 1.0f : -1.0f;
    tc_near(near_, at.x, at.z, 3.2f, [&](const TcNeighbour& o) {
        if (o.who == i || std::fabs(o.y - at.y) > 1.6f) return;
        float ox = o.x - at.x, oz = o.z - at.z;
        if (std::fabs(ox) + std::fabs(oz) < 0.02f) {
            // On the very same spot there is no direction to part in: give them one
            const float a = static_cast<float>((std::min(i, o.who) * 2654435761u) >> 20) * (kTwoPi / 4096.0f), s = i < o.who ? 0.05f : -0.05f;
            ox = std::cos(a) * s;
            oz = std::sin(a) * s;
        }
        const float d2 = ox * ox + oz * oz;
        if (d2 > 3.2f * 3.2f) return;
        const float d = std::sqrt(d2);
        const bool mate = o.team == team;
        if (mate && d2 < 2.5f * 2.5f) ++e.packed;
        const float along = ox * dx + oz * dz, their = o.vx * dx + o.vz * dz;
        // Nobody walks through anybody; and a little more room than that, if there is some
        const float push = std::max(0.0f, 0.60f - d) * 5.0f + std::max(0.0f, space - d) * 0.55f;
        if (push > 0.0f) {
            float ax = -ox / d * push, az = -oz / d * push;
            if (walks && mate && along > 0.0f) {
                // Not back but to the side: past whoever is in the way
                const float back = ax * dx + az * dz;
                ax -= back * dx * 0.8f;
                az -= back * dz * 0.8f;
                float side = ox * dz - oz * dx; // > 0: they are to the right
                side = std::fabs(side) < 0.08f ? -my_side : side;
                const float aside = std::fabs(back) * (side > 0.0f ? -0.6f : 0.6f);
                ax += dz * aside;
                az -= dx * aside;
            }
            e.apart_x += ax;
            e.apart_z += az;
        }
        if (walks && mate && their > 0.8f && along > 0.25f && along < e.ahead && std::fabs(ox * dz - oz * dx) < 0.50f) {
            e.ahead = along;
            e.ahead_speed = their;
        }
        if (walks && mate && (their < -1.0f || along < -0.05f)) return; // comrades coming the other way squeeze past, and nobody waits for those behind
        int slot = e.n;
        if (e.n < 6) {
            ++e.n;
        } else {
            slot = 0;
            for (int k = 1; k < 6; ++k) if (e.d2[k] > e.d2[slot]) slot = k;
            if (d2 >= e.d2[slot]) return;
        }
        e.pos[slot] = { at.x + ox, 0.0f, at.z + oz };
        e.vel[slot] = { o.vx, 0.0f, o.vz };
        e.d2[slot] = d2;
    });
    const float most = std::sqrt(e.apart_x * e.apart_x + e.apart_z * e.apart_z);
    if (most > 2.0f) {
        e.apart_x *= 2.0f / most;
        e.apart_z *= 2.0f / most;
    }
    const Vec3 aside = out_of_my_way(i, at);
    e.apart_x += aside.x;
    e.apart_z += aside.z;
    return e;
}

// ---------------------------------------------------------------------------------------------------------------------
// The way there
// ---------------------------------------------------------------------------------------------------------------------

// How many too many of their own are on the next 30 m of a road
float WarSimulation::Impl::tc_crowd_on(int32_t gf, uint32_t variant, uint32_t from, uint8_t team) const {
    float sum = 0.0f, gone = 0.0f, next = 2.0f;
    uint32_t u = from;
    for (uint32_t guard = 0u; guard < 90u && gone < 30.0f; ++guard) {
        const uint32_t v = goal_fields_.Next(nav_, gf, variant, u);
        if (v >= nav_.num_nodes()) break;
        gone += std::hypot(nav_.node_x[v] - nav_.node_x[u], nav_.node_z[v] - nav_.node_z[u]);
        u = v;
        if (gone < next) continue;
        next += 2.6f;
        int n = 0;
        const float x = nav_.node_x[u], y = nav_.node_y[u], z = nav_.node_z[u];
        tc_near(near_, x, z, 1.5f, [&](const TcNeighbour& o) {
            if (o.team == team && std::fabs(o.y - y) < 1.6f && (o.x - x) * (o.x - x) + (o.z - z) * (o.z - z) < 1.5f * 1.5f) ++n;
        });
        sum += static_cast<float>(std::max(0, n - 1));
    }
    return sum;
}

// Soldier i sets out for the next stretch: by the road of the squad, unless that is packed and they know another, and on it
// along a line of their own. The squad keeps to one side of a hall, everybody in it a little to the left or right of that.
bool WarSimulation::Impl::tc_own_way(uint32_t i, int32_t gf, const Vec3& at, uint64_t& rng, uint32_t& start, NavPathResult& out) {
    TcSoldier& me = tc_[i];
    uint32_t variant = army_.route_variant[i];
    start = goal_fields_.PickStart(nav_, collider_, gf, variant, at);
    if (start >= nav_.num_nodes() && variant >= NavGoalFields::kVariants) { // off the way around: never mind it
        army_.route_variant[i] = static_cast<uint8_t>(variant = (i >> 2u) % NavGoalFields::kVariants);
        start = goal_fields_.PickStart(nav_, collider_, gf, variant, at);
    }
    if (start >= nav_.num_nodes()) return false;

    const uint32_t roads = NavGoalFields::kVariants + goal_fields_.Flanks(gf);
    const float direct = goal_fields_.Dist(gf, variant, start);
    if (roads > 1u && direct > 14.0f && !(tc_match() && minds_[i].party != 0u)) {
        const uint8_t team = army_.team[i];
        const float now = tc_crowd_on(gf, variant, start, team);
        if (now > lerp(9.0f, 3.0f, me.talent.wits)) {
            // Whoever has stood in the queue for ten seconds could have run fifty metres in that time
            const float most = direct + 10.0f + (0.20f + 0.40f * me.talent.wits) * direct + 5.0f * me.waited;
            const uint32_t looks = me.waited > 3.0f ? 8u : 3u;
            float best = direct + 2.4f * now - 5.0f;
            for (uint32_t k = 0u; k < looks; ++k) {
                const uint32_t other = static_cast<uint32_t>(next_u64(rng) % roads);
                const float far_m = goal_fields_.Dist(gf, other, start);
                if (other == army_.route_variant[i] || far_m > most) continue;
                const float cost = far_m + 2.4f * tc_crowd_on(gf, other, start, team);
                if (cost >= best) continue;
                best = cost;
                variant = other;
            }
            if (variant != army_.route_variant[i]) me.waited = 0.0f;
            army_.route_variant[i] = static_cast<uint8_t>(variant);
        }
    }

    const SquadState sq = tc_orders(i);
    const bool together = !tc_match() || minds_[i].goal < 0 || crews_[i >> 2u].good; // the others do not look where the rest of the squad walks
    uint32_t h = (together ? i >> 2u : i + 0x40000u) * 2654435761u ^ (sq.target_cp_idx + 1u) * 2246822519u ^ (static_cast<uint32_t>(sq.approach) + 7u) * 3266489917u;
    h ^= h >> 15u;
    h *= 2246822519u;
    h ^= h >> 13u;
    const float side = (static_cast<float>(h & 0xFFFFu) * (2.0f / 65535.0f) - 1.0f) * 3.4f;
    me.lane = clamp_val(me.lane * 0.6f + 0.8f * gauss(rng), -2.4f, 2.4f);
    if (!goal_fields_.TraceOwn(nav_, collider_, gf, variant, start, at, side + me.lane * 1.5f, next_f01(rng), 15.0f + 11.0f * next_f01(rng),
                               SoldierArmySoA::kMaxWaypoints, out)) return false;

    // Nobody runs all the time
    const float mood = next_f01(rng);
    if (mood < 0.09f) {
        me.easy = 1.0f + 2.0f * next_f01(rng);
    } else if (mood < 0.12f) {
        me.pause = std::max(me.pause, 0.3f + 0.9f * next_f01(rng));
        army_.look_yaw[i] = army_.aim_yaw[i] + rand_signed(rng) * 1.3f;
    }
    return true;
}

// Do comrades stand in the way there, a few steps ahead? Better wait a moment than push into them.
bool WarSimulation::Impl::tc_full_ahead(uint32_t i, const Vec3& at, float dx, float dz) const {
    const float x = at.x + dx * 4.5f, z = at.z + dz * 4.5f;
    int n = 0;
    tc_near(near_, x, z, 2.4f, [&](const TcNeighbour& o) {
        if (o.who == i || o.team != army_.team[i] || std::fabs(o.y - at.y) > 2.6f || (o.x - x) * (o.x - x) + (o.z - z) * (o.z - z) > 2.4f * 2.4f) return;
        if (o.vx * dx + o.vz * dz < 1.6f) ++n;
    });
    return n >= 6;
}

// How far on along their road somebody with their eyes there cannot see them any more. As far as `most` or further: not worth a run,
// and nobody runs right past the one who shoots.
float WarSimulation::Impl::tc_out_of_sight(uint32_t i, int32_t gf, const Vec3& eye, float most) const {
    constexpr float kStep = 2.5f;
    uint32_t u = army_.nav_node[i];
    float gone = 0.0f, next = kStep, hidden = 1e9f;
    while (gf >= 0 && u < nav_.num_nodes() && gone < most + kStep) {
        const uint32_t v = goal_fields_.Next(nav_, gf, army_.route_variant[i], u);
        if (v >= nav_.num_nodes()) break;
        const Vec3 at{ nav_.node_x[v], nav_.node_y[v], nav_.node_z[v] };
        gone += std::hypot(at.x - nav_.node_x[u], at.z - nav_.node_z[u]);
        u = v;
        if (gone < next) continue;
        next += kStep;
        if (hidden > most && std::hypot(at.x - eye.x, at.z - eye.z) < 6.0f && std::fabs(eye.y - at.y) < 4.0f) return 1e9f;
        if (collider_.HasLineOfSight(eye, at + Vec3{ 0.0f, 1.3f, 0.0f })) hidden = 1e9f;
        else if (hidden < most) return hidden; // for two steps at least, not just behind a pillar
        else hidden = gone;
    }
    return 1e9f;
}

// ---------------------------------------------------------------------------------------------------------------------
// A place of their own
// ---------------------------------------------------------------------------------------------------------------------

uint32_t WarSimulation::Impl::tc_place_node(int32_t goal, bool waits, uint32_t place) const {
    const std::vector<uint32_t>& list = waits ? goal_fields_.WaitSpots(goal) : goal_fields_.HoldSpots(goal);
    return place < list.size() ? list[place] : RuntimeNavGraph::kInvalidNode;
}

void WarSimulation::Impl::tc_leave_place(uint32_t i) {
    TcSoldier& s = tc_[i];
    if (s.place_goal < 0) return;
    std::vector<uint32_t>& taken = tc_taken_[SideIndex(army_.team[i])][s.place_waits ? 1u : 0u];
    const size_t k = static_cast<size_t>(s.place_goal) * kPlaces + s.place;
    if (k < taken.size() && taken[k] == i) taken[k] = kTcNobody;
    s.place_goal = -1;
    s.place = 0xFFFFu;
}

// Who wants to stand guard, or to wait for the others, has asked for a place in the last tick. Everybody gets one of their own,
// not too far from the others of the squad, with something to see, and nobody stands on somebody's feet.
void WarSimulation::Impl::tc_give_places(float dt) {
    const uint32_t n = bots();
    const size_t goals = goal_fields_.Goals().size();
    if (n == 0u || !goal_fields_.Valid() || tc_taken_[0][0].size() != goals * kPlaces) return;
    for (uint32_t i = 0u; i < n; ++i) {
        TcSoldier& s = tc_[i];
        s.no_room = std::max(0.0f, s.no_room - dt);
        if (s.place_goal < 0) continue;
        s.place_idle += dt; // Phase 3 sets it back as long as they stand there or go there
        if (army_.alive[i] == 0u || s.place_idle > 5.0f || static_cast<size_t>(s.place_goal) >= goals) tc_leave_place(i);
    }

    uint32_t given = 0u;
    const uint32_t from = tc_place_next_;
    for (uint32_t step = 0u; step < n && given < 10u; ++step) {
        const uint32_t i = (from + step) % n;
        const int32_t goal = tc_[i].asks;
        tc_[i].asks = -1;
        if (goal < 0 || static_cast<size_t>(goal) >= goals || army_.alive[i] == 0u) continue;
        ++given;
        tc_place_next_ = (i + 1u) % n;
        const bool waits = tc_[i].asks_waits;
        // No room at the objective: stand by, further back
        if (!tc_find_place(i, goal, waits, false) && (waits || !tc_find_place(i, goal, true, true))) {
            tc_[i].no_room = 2.0f + 2.0f * next_f01(army_.rng_state[i]);
        }
    }
}

// One guard in three watches one of the quiet ways to a flag of theirs, as long as nobody is after it
bool WarSimulation::Impl::tc_watches_side(uint32_t i, int32_t goal) const {
    if (!tc_flags() || i >= minds_.size() || minds_[i].aim != TcAim::Guard || goal_fields_.NearHoldSpots(goal) >= goal_fields_.HoldSpots(goal).size() ||
        ((i + minds_[i].stints * 977u) * 2654435761u >> 16u) % 3u != 0u) return false;
    const uint8_t team = army_.team[i];
    const uint32_t node = goal_fields_.Goals()[static_cast<size_t>(goal)];
    return std::any_of(cps_.begin(), cps_.end(), [&](const RuntimeControlPoint& cp) {
        return cp.nav_node == node && cp.owner_team == static_cast<int32_t>(team) && (team == 1u ? cp.capture_progress : -cp.capture_progress) > 0.95f;
    });
}

bool WarSimulation::Impl::tc_find_place(uint32_t i, int32_t goal, bool waits, bool stands_by) {
    TcSoldier& s = tc_[i];
    const uint32_t n = army_.active_count;
    const size_t side = SideIndex(army_.team[i]);
    const std::vector<uint32_t>& list = waits ? goal_fields_.WaitSpots(goal) : goal_fields_.HoldSpots(goal);
    std::vector<uint32_t>& taken = tc_taken_[side][waits ? 1u : 0u];
    const Vec3 me = tc_feet_of(i);
    uint64_t& rng = army_.rng_state[i];

    // Where the others of the squad are, and which way they look
    struct Mate { Vec3 at; float yaw; bool same_four; };
    Mate mates[7];
    uint32_t n_mates = 0u;
    for (uint32_t m = i & ~7u; m < std::min(n, (i & ~7u) + 8u); ++m) {
        if (m == i || army_.alive[m] == 0u || army_.team[m] != army_.team[i] || tc_[m].place_goal != goal || tc_[m].place_waits != waits) continue;
        const uint32_t node = tc_place_node(goal, waits, tc_[m].place);
        if (node >= nav_.num_nodes()) continue;
        const TcLookout* view = waits ? nullptr : tc_lookout(goal, army_.team[i], tc_[m].place);
        mates[n_mates++] = { { nav_.node_x[node], nav_.node_y[node], nav_.node_z[node] }, view && view->n > 0u ? view->yaw[0] : 99.0f, (m >> 2u) == (i >> 2u) };
    }
    const bool ours = IsRushMode(match_config_.mode) ? side == 1u : std::any_of(cps_.begin(), cps_.end(), [&](const RuntimeControlPoint& cp) {
        return cp.nav_node == goal_fields_.Goals()[static_cast<size_t>(goal)] && cp.owner_team == static_cast<int32_t>(side + 1u); });
    const std::vector<uint8_t>& inside = tc_inside_[static_cast<size_t>(goal)];
    const std::vector<uint8_t>& open = tc_open_[static_cast<size_t>(goal)];
    const bool covers = waits && !stands_by && tc_covers_others(i); // wants to see them, the others do not want to be seen
    const bool outpost = waits && !stands_by && side == 1u && IsRushMode(match_config_.mode) && rush_sector_ < rush_atk_spawns_.size();
    const uint32_t middle = goal_fields_.Goals()[static_cast<size_t>(goal)];
    const Vec3 station{ nav_.node_x[middle], nav_.node_y[middle], nav_.node_z[middle] };
    const TcLine line = outpost && minds_[i].aim != TcAim::Sneak ? tc_line(i) : TcLine::Station;
    const bool forward = line != TcLine::Station; // far out, from place to place
    const float far_out = 50.0f + (kFrontMost - 55.0f) * static_cast<float>(((i >> 2u) * 2654435761u) >> 22u) * (1.0f / 1023.0f);
    const Vec3 towards = outpost ? normalize(Vec3{ rush_atk_spawns_[rush_sector_].x - station.x, 0.0f, rush_atk_spawns_[rush_sector_].z - station.z }) : Vec3{};
    const bool ticks = !waits && side == 0u && IsRushMode(match_config_.mode) && tc_ticks_near(station.x, station.z); // our charge: keep it in view
    const float my_way = waits ? goal_fields_.Dist(goal, 0u, army_.nav_node[i]) : 0.0f;
    const float fussy = lerp(3.4f, 1.0f, s.talent.wits); // the less they think, the more it is left to chance
    const int32_t old = (s.place_goal == goal && s.place_waits == waits) ? s.place : -1;

    float best = -1e9f;
    int32_t pick = -1;
    bool aside = !waits && tc_watches_side(i, goal);
    const auto weigh = [&](bool only_inside) {
        for (uint32_t k = 0u; k < (waits && !forward ? goal_fields_.NearWaitSpots(goal) : list.size()) && k < kPlaces - 1u; ++k) {
            if (only_inside ? (k >= inside.size() || inside[k] == 0u) : pick >= 0 && !waits && !ours) continue;
            if (!waits && (k >= goal_fields_.NearHoldSpots(goal)) != aside) continue;
            const uint32_t owner = taken[static_cast<size_t>(goal) * kPlaces + k];
            if (owner != kTcNobody && owner != i) continue;
            const uint32_t node = list[k];
            const Vec3 at{ nav_.node_x[node], nav_.node_y[node], nav_.node_z[node] };
            const float d2 = (at.x - me.x) * (at.x - me.x) + (at.z - me.z) * (at.z - me.z);
            if (waits && !outpost && d2 > (stands_by ? 45.0f * 45.0f : covers ? 28.0f * 28.0f : 20.0f * 20.0f)) continue;
            const float d = std::sqrt(d2);
            float score = fussy * next_f01(rng);
            if (outpost) {
                const Vec3 out{ at.x - station.x, 0.0f, at.z - station.z };
                const float gone = length(out), way = goal_fields_.Dist(goal, 0u, node), to_them = dot(out, towards) * (line == TcLine::Rear ? -1.0f : 1.0f);
                if ((forward ? d > 42.0f || way < (line == TcLine::Rear ? kRearLeast : kFrontLeast) : way > 45.0f) || to_them < (forward ? 0.2f : 0.45f) * gone) continue;
                if (forward) score -= 0.09f * std::fabs(way - far_out);
                score -= 0.06f * d;
                if (goal_fields_.Ring(node) == 2u) score += 2.4f;
            } else if (waits) {
                const float way = goal_fields_.Dist(goal, 0u, node);
                if (stands_by ? way > 48.0f : (std::fabs(at.y - me.y) > 2.6f || way > my_way + 7.0f || way < my_way - 16.0f)) continue;
                const float seen = k < open.size() ? static_cast<float>(open[k]) * (1.0f / 255.0f) : 0.25f;
                score -= 0.30f * d;
                score += covers ? 8.0f * std::min(seen, 0.4f) : -8.0f * std::min(seen, 0.5f);
                if (goal_fields_.Ring(node) == 2u) score += 1.8f;
            } else {
                if (aside && d > 42.0f) continue;
                score -= (aside ? 0.05f : 0.09f) * d;
                if (goal_fields_.Ring(node) == 2u) score += 1.0f;
                const TcLookout* view = tc_lookout(goal, army_.team[i], k);
                const bool sees = view && view->n > 0u;
                if (aside && !sees) continue;
                if (sees) score += 1.7f;
                if (ticks && view && view->sees_station) score += 3.0f;
                if (k < inside.size() && inside[k] != 0u) score += ours ? 0.6f : 2.8f;
                for (uint32_t m = 0u; m < n_mates && sees; ++m) {
                    if (mates[m].yaw < 90.0f && std::fabs(wrap_angle(mates[m].yaw - view->yaw[0])) < 0.7f) score -= 0.6f; // somebody watches that way already
                }
            }
            if (tc_veiled(at)) score += covers ? 1.2f : 2.0f; // nobody sees them there, and they see everybody
            float closest = 99.0f;
            for (uint32_t m = 0u; m < n_mates; ++m) {
                const float dm = std::hypot(mates[m].at.x - at.x, mates[m].at.z - at.z);
                if (dm < 4.0f) score -= (4.0f - dm) * 1.1f;
                if (mates[m].same_four) closest = std::min(closest, dm);
            }
            if (closest < 90.0f && closest > 11.0f && !aside) score -= 0.12f * (closest - 11.0f);
            if (static_cast<int32_t>(k) == old) score -= 2.5f;
            if (score > best) {
                best = score;
                pick = static_cast<int32_t>(k);
            }
        }
    };
    // A flag is not taken from outside its area: only when that is full do they stop short of it
    weigh(!waits && !ours);
    weigh(false);
    if (pick < 0 && std::exchange(aside, false)) weigh(false); // no post left on the quiet ways: the guard stays at the flag
    if (pick < 0) return false;
    tc_leave_place(i);
    s.place_goal = static_cast<int16_t>(goal);
    if (!waits && army_.route_variant[i] >= NavGoalFields::kVariants) army_.route_variant[i] = static_cast<uint8_t>((i >> 2u) % NavGoalFields::kVariants); // has got around
    s.place = static_cast<uint16_t>(pick);
    s.place_waits = waits;
    s.stands_by = stands_by;
    s.place_idle = 0.0f;
    taken[static_cast<size_t>(goal) * kPlaces + static_cast<size_t>(pick)] = i;
    army_.hold_spot[i] = static_cast<uint8_t>(pick % 255);
    army_.hold_timer[i] = 7.0f + 18.0f * next_f01(rng);
    if (forward && far_out - goal_fields_.Dist(goal, 0u, list[static_cast<size_t>(pick)]) > 15.0f) army_.hold_timer[i] *= 0.25f; // on to the next one
    if (aside) army_.hold_timer[i] *= 2.0f;
    if (pick != old) army_.wp_count[i] = army_.wp_index[i] = 0u;
    if (!waits) {
        if (const TcLookout* view = tc_lookout(goal, army_.team[i], s.place); view && view->n > 0u) army_.look_yaw[i] = view->yaw[0];
    }
    return true;
}

// The tables for a new set of objectives: nobody has a place yet, and which of the places count for taking a flag.
void WarSimulation::Impl::tc_clear_places() {
    const std::vector<uint32_t>& goals = goal_fields_.Goals();
    for (auto& side : tc_taken_) for (auto& kind : side) kind.assign(goals.size() * kPlaces, kTcNobody);
    tc_inside_.assign(goals.size(), {});
    for (size_t g = 0u; g < goals.size() && goal_fields_.Valid(); ++g) {
        const std::vector<uint32_t>& spots = goal_fields_.HoldSpots(static_cast<int32_t>(g));
        tc_inside_[g].assign(spots.size(), 0u);
        for (size_t k = 0u; k < spots.size() && IsRushMode(match_config_.mode); ++k) {
            // Whoever wants to blow up a station has to be close to it
            tc_inside_[g][k] = std::hypot(nav_.node_x[spots[k]] - nav_.node_x[goals[g]], nav_.node_z[spots[k]] - nav_.node_z[goals[g]]) < 10.0f &&
                std::fabs(nav_.node_y[spots[k]] - nav_.node_y[goals[g]]) < 2.0f ? 1u : 0u;
        }
        for (size_t c = 0u; c < std::min(cps_.size(), tc_zones_.size()); ++c) {
            if (cps_[c].nav_node != goals[g]) continue;
            for (size_t k = 0u; k < spots.size(); ++k) {
                tc_inside_[g][k] = tc_zones_[c].Contains(Vec3{ nav_.node_x[spots[k]], nav_.node_y[spots[k]], nav_.node_z[spots[k]] }) ? 1u : 0u;
            }
        }
    }
    for (TcSoldier& s : tc_) {
        s.place_goal = s.asks = -1;
        s.place = 0xFFFFu;
    }
}

// How far from its middle an objective is held: all of TC's area around a flag, not just the ground at the pole
float WarSimulation::Impl::tc_hold_reach(uint32_t goal_node) const {
    float reach = IsRushMode(match_config_.mode) ? 26.0f : 17.0f;
    for (size_t c = 0u; c < std::min(cps_.size(), tc_zones_.size()); ++c) {
        if (cps_[c].nav_node != goal_node) continue;
        for (const Vec2& p : tc_zones_[c].area.outline) reach = std::max(reach, std::hypot(p.x - nav_.node_x[goal_node], p.y - nav_.node_z[goal_node]) + 2.0f);
    }
    return std::min(reach, 32.0f);
}

// ---------------------------------------------------------------------------------------------------------------------
// Grenade!
// ---------------------------------------------------------------------------------------------------------------------

// The quick and the clever see it at once, others late or never. Whoever does runs, best of all around a corner.
void WarSimulation::Impl::tc_watch_for_grenades(uint32_t i, const Vec3& at, float dt, uint64_t& rng) {
    TcSoldier& me = tc_[i];
    me.flee_s = std::max(0.0f, me.flee_s - dt);
    if (me.flee_s > 0.0f || grenades_.empty() || ((sim_tick_ + i) & 3u) != 0u) return;
    const ActiveGrenade* danger = nullptr;
    float closest = 6.5f * 6.5f;
    for (const ActiveGrenade& g : grenades_) {
        if (!g.alive || g.fuse_timer > 2.9f || g.fuse_timer < 0.15f || std::fabs(g.pos.y - at.y) > 2.4f) continue;
        if (g.team == army_.team[i] && (g.owner_is_player || g.owner != i) && !rule(TcRule::FriendlyFire)) continue; // does not hurt them
        const float dx = g.pos.x - at.x, dz = g.pos.z - at.z, d2 = dx * dx + dz * dz;
        if (d2 >= closest || GetTcGadgetSpec(g.kind).blast_damage <= 0.0f) continue;
        closest = d2;
        danger = &g;
    }
    if (!danger) return;
    const float gx = danger->pos.x - at.x, gz = danger->pos.z - at.z, d = std::sqrt(closest);
    const bool in_view = d < 1.5f || (gx * std::sin(army_.aim_yaw[i]) + gz * std::cos(army_.aim_yaw[i])) / d > 0.35f;
    const float called_out = rule(TcRule::FriendlyFire) && danger->team == army_.team[i] ? 1.6f : 1.0f; // whoever throws one tells the others
    const float notices = lerp(0.03f, 0.30f, 0.5f * (me.talent.wits + me.talent.reflex)) * (in_view ? 1.4f : 0.6f) * (d < 3.0f ? 1.4f : 1.0f) * called_out;
    if (next_f01(rng) > notices) return;

    float ax = -gx, az = -gz;
    if (d < 0.2f) {
        const float a = next_f01(rng) * kTwoPi;
        ax = std::sin(a);
        az = std::cos(a);
    } else {
        ax /= d;
        az /= d;
    }
    float best = -1e9f;
    for (const float turn : { 0.0f, 0.6f, -0.6f, 1.2f, -1.2f, 1.9f, -1.9f }) {
        const float c = std::cos(turn), s = std::sin(turn), x = ax * c + az * s, z = az * c - ax * s;
        const Vec3 to{ at.x + x * 4.0f, at.y, at.z + z * 4.0f };
        const uint32_t node = nav_.find_nearest_node_3d(to.x, to.y, to.z, true);
        if (node >= nav_.num_nodes()) continue;
        const Vec3 there{ nav_.node_x[node], nav_.node_y[node], nav_.node_z[node] };
        if (std::hypot(there.x - to.x, there.z - to.z) > 0.7f || std::fabs(there.y - at.y) > 1.6f || !NavGoalFields::ClearWalk(collider_, at, there, 0.22f)) continue;
        float score = distance(there, danger->pos) + 0.8f * next_f01(rng) - 0.5f * std::fabs(turn);
        if (!collider_.HasLineOfSight(danger->pos + Vec3{ 0.0f, 0.15f, 0.0f }, there + Vec3{ 0.0f, 0.9f, 0.0f })) score += 5.0f;
        if (score <= best) continue;
        best = score;
        me.flee_x = x;
        me.flee_z = z;
    }
    if (best > -1e8f) me.flee_s = std::min(danger->fuse_timer + 0.15f, 1.6f);
}

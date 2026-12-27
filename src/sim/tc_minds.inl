// What each bot is up to (included by war_simulation.cpp). Most people on a public server play for themselves: they run for a
// flag they like, or to where it is loud, some stay behind to look after one, and a few slip around the back. Every squad has a
// different feel for playing together; the few best ones talk, listen to the commander, wait for each other and go in as one.
// Nobody stares at the map: they glance at it every now and then, and know nothing else but what they see and hear.

namespace {

constexpr float kGlanceLeast = 30.0f, kGlanceMost = 180.0f; // s between two looks at the map
constexpr float kGlanceKept = 3.0f;                          // s they still have it in mind
constexpr float kListens = 0.45f;                            // from this much teamwork on they hear what a squad mate calls out
constexpr float kHeedFor = 9.0f;                             // s: whoever has let something go past them does so for a while
constexpr float kStintLeast = 2.0f, kStintMost = 5.0f;       // min they stay with one thing
constexpr float kStintLikes[4] = { 1.25f, 0.55f, 0.75f, 1.0f }; // those things used to last for different times: so that everybody together does as much of each
constexpr uint32_t kCrewsPerTeam = 8u;                       // one squad in so many is a real team
constexpr uint32_t kRoads = NavGoalFields::kVariants + NavGoalFields::kMaxFlanks;

float smooth_step(float lo, float hi, float v) {
    const float t = saturate((v - lo) / (hi - lo));
    return t * t * (3.0f - 2.0f * t);
}

} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// Who they are
// ---------------------------------------------------------------------------------------------------------------------

void WarSimulation::Impl::tc_draw_minds() {
    minds_.assign(army_.capacity, TcMind{});
    fallen_lately_.clear();
    crews_.assign((static_cast<size_t>(army_.capacity) + 3u) / 4u, TcCrew{});
    minds_for_ = 0u;
    for (std::vector<TcGrave>& side : graves_) side.clear();
    parties_ = {};
    party_calls_ = {};
    party_in_ = {};
    spies_ = {}; // the first soldiers are put on the map before tc_new_round calls the old ones back
    gang_ = {};
    // What they have learned about the places of the map before
    toll_ = {};
    loud_.clear();
    guards_ = {};
    on_road_ = {};
    on_way_.clear();
    waiters_ = {};
    mind_next_ = 0u;
    front_ = { 0.0f, 0.0f, -1.0f };
    for (uint32_t i = 0u; i < army_.capacity; ++i) minds_[i] = tc_draw_mind(i);
}

TcMind WarSimulation::Impl::tc_draw_mind(uint32_t i) const {
    TcMind m;
    uint64_t r = (static_cast<uint64_t>(config_.seed) + 5u) * 0xA0761D6478BD642Full ^ (static_cast<uint64_t>(i) + 1u) * 0xE7037ED1A0B428DBull;
    next_u64(r);
    m.likes[0] = 0.55f * std::exp(0.45f * gauss(r));
    m.likes[1] = 0.20f * std::exp(0.60f * gauss(r));
    m.likes[2] = 0.13f * std::exp(0.70f * gauss(r));
    m.likes[3] = 0.025f * std::exp(0.90f * gauss(r));
    m.apart = gauss(r);
    m.tunnel = clamp_val(0.38f + 0.22f * gauss(r), 0.02f, 0.95f);
    m.temper = clamp_val(0.1f + 0.5f * gauss(r), -1.0f, 1.0f);
    m.nerve = clamp_val(0.5f + 0.2f * gauss(r), 0.02f, 0.98f);
    m.throws = clamp_val(0.28f * std::exp(0.7f * gauss(r)), 0.03f, 0.9f);
    m.radar_in = lerp(kGlanceLeast, kGlanceMost, next_f01(r));
    // The bright ones have an eye for what goes on around them: seven in ten drop what they are at for it, of the average ones
    // every other, of the slow ones three in ten. And the slower, the more they are lost in what they do
    const float wits = tc_[i].talent.wits;
    m.heeds = clamp_val(0.5f + 1.2f * (wits - 0.5f), 0.1f, 0.9f);
    m.tunnel = clamp_val(0.38f + 0.22f * (4.2f * (0.5f - wits) + 0.71f * (m.tunnel - 0.38f) * (1.0f / 0.22f)), 0.02f, 0.95f);
    m.stays = std::exp(0.3f * gauss(r));
    return m;
}

// How likely it is right now that something which is not in front of soldier i gets through to them
float WarSimulation::Impl::tc_ear(uint32_t i) const {
    const TcMind& m = minds_[i];
    // Whoever has only been standing about for a while has an ear for it
    const float idle = std::hypot(army_.vel_x[i], army_.vel_z[i]) < 0.6f ? saturate(0.2f * (m.calm_s - 3.0f)) : 0.0f;
    return m.heeds + 0.35f * idle * (1.0f - m.heeds);
}

// Something over there has got through to soldier i. If it is not in front of them it takes them a moment to understand; then they
// turn round, and if it `stops` them they do not run on before they have had a look.
void WarSimulation::Impl::tc_pricks_up(uint32_t i, const Vec3& from, bool stops) {
    if (i >= minds_.size()) return;
    TcMind& m = minds_[i];
    if (army_.heard_threat_age[i] > 2.0f) {
        const float off = std::fabs(wrap_angle(std::atan2(from.x - army_.pos_x[i], from.z - army_.pos_z[i]) - army_.aim_yaw[i]));
        m.puzzled = std::max(m.puzzled, std::exp(1.2f * (0.5f - tc_[i].talent.reflex)) * saturate(1.25f * (off - 0.9f)) * (0.15f + 0.4f * next_f01(army_.rng_state[i])));
    }
    army_.heard_threat_x[i] = from.x;
    army_.heard_threat_z[i] = from.z;
    army_.heard_threat_age[i] = 0.0f;
    if (stops) m.looks_s = m.puzzled + 1.0f + next_f01(army_.rng_state[i]);
}

// Something happens, and not right in front of soldier i: does it make them drop what they are at? Everybody hears the shots and the
// scream, but most people are busy with something. The answer is the same for some seconds, and another one for whatever comes next.
bool WarSimulation::Impl::tc_heeds(uint32_t i, uint32_t what, float more) const {
    if (i >= minds_.size()) return true;
    uint32_t h = (i * 2654435761u) ^ (what * 2246822519u);
    h = (h ^ (h >> 15u)) * 3266489917u;
    const uint32_t when = static_cast<uint32_t>(time_sec_ * (1.0f / kHeedFor) + static_cast<float>(h >> 22u) * (1.0f / 1024.0f));
    h ^= when * 668265263u;
    h = (h ^ (h >> 15u)) * 2246822519u;
    h = (h ^ (h >> 13u)) * 3266489917u;
    h ^= h >> 16u;
    return static_cast<float>(h & 0xFFFFu) * (1.0f / 65536.0f) < tc_ear(i) + more;
}

// How well the squads of each side play together. Being clever helps, but does not do it alone. The best ones of a side, one at
// the very least, are real teams; the others are spread from decent to clueless.
void WarSimulation::Impl::tc_rank_crews() {
    minds_for_ = bots();
    const uint32_t crews = (minds_for_ + 3u) / 4u;
    std::array<std::vector<std::pair<float, uint32_t>>, kMaxSides> order;
    for (uint32_t q = 0u; q < crews; ++q) {
        uint64_t r = (static_cast<uint64_t>(config_.seed) + 9u) * 0x8EBC6AF09C88C6E3ull ^ (static_cast<uint64_t>(q) + 1u) * 0x589965CC75374CC3ull;
        next_u64(r);
        float wits = 0.0f;
        for (uint32_t k = 0u; k < 4u; ++k) wits += 0.25f * tc_[std::min(q * 4u + k, army_.capacity - 1u)].talent.wits;
        const float score = 0.6f * (wits - 0.5f) * 12.0f + 0.8f * gauss(r);
        TcCrew& c = crews_[q];
        c = TcCrew{};
        c.skill = clamp_val(0.42f + 0.16f * score, 0.03f, 0.66f);
        order[SideIndex(tc_side(q * 4u))].push_back({ -score, q });
    }
    for (std::vector<std::pair<float, uint32_t>>& side : order) {
        std::sort(side.begin(), side.end());
        const size_t good = side.empty() ? 0u : std::max<size_t>(1u, (side.size() + kCrewsPerTeam / 2u) / kCrewsPerTeam);
        for (size_t k = 0u; k < good; ++k) {
            TcCrew& c = crews_[side[k].second];
            c.good = c.listens = true;
            c.skill = 0.92f;
        }
    }
    for (uint32_t i = 0u; i < minds_for_; ++i) {
        TcMind& m = minds_[i];
        const TcCrew& c = crews_[i >> 2u];
        m.team = tc_alone(i) ? 0.1f : clamp_val(c.skill + (c.good ? 0.03f : 0.12f) * m.apart, 0.02f, 0.98f);
        m.calls = 0.05f + 0.90f * smooth_step(0.40f, 0.85f, m.team);
        m.think = true;
    }
}

// What soldier i is out to do: the order of the squad, or whatever they have picked themselves.
SquadState WarSimulation::Impl::tc_orders(uint32_t i) const {
    const size_t s = army_.squad_id[i];
    SquadState sq = squads_[s];
    if (sides() > 2u) sq.team = tc_side(i); // the eight of a squad belong to two sides there
    if (i >= minds_.size() || !tc_match()) return sq;
    const TcMind& m = minds_[i];
    const TcCrew& crew = crews_[i >> 2u];
    // They know what one of their own four has called out, if they listen to each other at all
    sq.squad_last_threat_pos = crew.told;
    sq.squad_threat_age = crew.told_age >= 0.0f && m.team > kListens ? crew.told_age : 999.0f;
    if (!(crews_[s * 2u].listens && crews_[std::min(s * 2u + 1u, crews_.size() - 1u)].listens)) {
        sq.goap_plan = GoapPlanType::Standard; // that takes all eight of them
        if (sq.mission == SquadMission::BoundingOverwatch) sq.mission = SquadMission::AssaultFlag;
    }
    size_t g = static_cast<size_t>(std::max<int32_t>(0, m.goal));
    if (IsRushMode(match_config_.mode) && rush_mcom_count_ > 0u) {
        if (m.goal < 0 || !tc_station_stands(g)) {
            if (sq.target_mcom_idx >= 0 && tc_station_stands(static_cast<size_t>(sq.target_mcom_idx))) return sq;
            size_t live = 0u; // nobody has told them anything about this stage yet: half of them to either station
            for (size_t c = 0u; c < rush_mcom_count_; ++c) if (tc_station_stands(c) && (live++ == 0u || ((i >> 2u) & 1u) != 0u)) g = c;
            if (live == 0u) return sq;
        }
        sq.target_mcom_idx = static_cast<int32_t>(g);
        sq.goal_nav_node = rush_mcoms_[g].nav_node;
        sq.plan_focus_pos = rush_mcoms_[g].state.pos;
        sq.mission = sq.team == 2u ? SquadMission::DefendFlag : SquadMission::AssaultFlag;
    } else {
        if (m.goal < 0 || g >= cps_.size()) return sq;
        sq.target_cp_idx = static_cast<uint32_t>(g);
        sq.goal_nav_node = cps_[g].nav_node;
        sq.mission = cps_[g].owner_team == static_cast<int32_t>(sq.team) ? SquadMission::DefendFlag : SquadMission::AssaultFlag;
    }
    sq.approach = army_.route_variant[i];
    if (sq.mission == SquadMission::AssaultFlag && sq.approach >= NavGoalFields::kVariants) sq.mission = SquadMission::WideFlank;
    sq.role = sq.mission == SquadMission::DefendFlag ? 1u : (sq.mission == SquadMission::WideFlank ? 2u : 0u);
    sq.flank_reached = true;
    sq.goap_plan = GoapPlanType::Standard;
    sq.local_superiority = 0u;
    return sq;
}

// ---------------------------------------------------------------------------------------------------------------------
// Making up their minds
// ---------------------------------------------------------------------------------------------------------------------

// How much better somebody likes a way around because of the rooms, corridors and stairwells it leads through: nobody out in the
// open sees them there, and whoever meets them does so face to face. 40 m of them make it seven times as good.
float WarSimulation::Impl::tc_unseen_by(const std::vector<uint32_t>& route) const {
    return 1.0f + 6.0f * saturate(nav_.ThroughSmallRooms(route, NavGoalFields::kSampleStep) * (1.0f / 40.0f));
}

// How they will get there: along one of the usual roads, or around by one that few others take. Whoever has died on one of them
// not long ago would rather try another: that way a crowd finds the gaps, although nobody tells anybody. In a squad that talks
// one of them tells the others, and they go around together; and a few who are seen to go around draw others along.
uint8_t WarSimulation::Impl::tc_pick_road(uint32_t i, uint32_t from, uint64_t& rng) {
    const uint32_t s = i / 8u;
    TcMind& m = minds_[i];
    m.held = 0.0f;
    if (m.party != 0u && m.goal >= 0) return m.party_road;
    if (m.goal < 0 || from >= nav_.num_nodes()) return member_route(i, s, from);
    const SquadState sq = tc_orders(i);
    const uint32_t any = static_cast<uint32_t>(next_u64(rng) % NavGoalFields::kVariants);
    const float dares = next_f01(rng), pick = next_f01(rng);
    const int32_t gf = goal_fields_.Find(sq.goal_nav_node);
    if (gf < 0) return static_cast<uint8_t>(any);
    const bool sneaks = m.aim == TcAim::Sneak;
    const uint32_t first = (static_cast<uint32_t>(SideIndex(sq.team)) << 16u) + static_cast<uint32_t>(gf) * kRoads;
    const auto ahead = [&](uint32_t road) { // comrades who have only just set out by it
        const float here = goal_fields_.Dist(gf, road, from);
        uint32_t some = 0u;
        for (const TcOnWay& o : on_way_) if (o.road == first + road && o.left > here - 45.0f && o.left < here + 10.0f) ++some;
        return static_cast<float>(some);
    };
    float company = 0.0f;
    if (!sneaks && m.aim != TcAim::Guard) for (uint32_t w = 0u; w < goal_fields_.Flanks(gf); ++w) company += ahead(NavGoalFields::kVariants + w);
    const float around = sneaks ? 1.0f : (m.aim == TcAim::Guard ? 0.05f : lerp(0.10f, 0.55f, tc_[i].talent.wits) + 0.03f * std::min(company, 3.0f));
    const float direct = goal_fields_.Dist(gf, 0u, from);
    if (direct < 20.0f || direct > 1e8f) return static_cast<uint8_t>(any);
    TcCrew& crew = crews_[i >> 2u];
    const bool talks = !sneaks && !tc_alone(i) && m.aim != TcAim::Guard;
    const auto within = [&](uint32_t road, uint32_t node) {
        const float d = goal_fields_.Dist(gf, 0u, node);
        return d >= 40.0f && goal_fields_.Dist(gf, road, node) - d <= NavGoalFields::DetourLimit(d, goal_fields_.IsBackDoor(gf, road));
    };
    if (talks && crew.way_s > 0.0f && crew.way_goal == gf && within(crew.way, from) && next_f01(rng) < 1.2f * m.team) return crew.way;
    std::array<Vec3, 4> grave{};
    std::array<float, 4> fresh{};
    uint32_t graves = 0u;
    for (const TcMind::Fell& f : m.fell) {
        const float age = time_sec_ - f.when;
        if (age < 0.0f || age > 240.0f || flat_distance(f.at, { nav_.node_x[from], 0.0f, nav_.node_z[from] }) < 8.0f) continue;
        grave[graves] = f.at;
        fresh[graves++] = std::exp(-age * (1.0f / 120.0f));
    }
    if (graves == 0u && (dares >= around || direct < 40.0f)) return static_cast<uint8_t>(any);

    const std::vector<uint32_t> main_road = goal_fields_.Route(nav_, gf, 0u, from);
    const std::vector<uint32_t>& busy = on_road_[SideIndex(sq.team)];
    std::array<float, kRoads> weight{};
    float sum = 0.0f;
    const auto dread = [&](const std::vector<uint32_t>& route) { // how gladly they go there again
        float w = 1.0f;
        for (uint32_t k = 0u; k < graves; ++k) {
            float close = 1e9f;
            for (const uint32_t node : route) {
                if (std::fabs(nav_.node_y[node] - grave[k].y) > 2.5f) continue;
                close = std::min(close, flat_distance(grave[k], { nav_.node_x[node], 0.0f, nav_.node_z[node] }));
            }
            w *= 1.0f - 0.8f * fresh[k] * saturate((12.0f - close) * (1.0f / 6.0f));
        }
        return w;
    };
    if (dares >= around) { // one of the usual ones
        for (uint32_t road = 0u; road < NavGoalFields::kVariants; ++road) {
            const float w = dread(road == 0u ? main_road : goal_fields_.Route(nav_, gf, road, from));
            weight[road] = w * w;
            sum += weight[road];
        }
    }
    const float straight = sum;
    for (uint32_t w = 0u; w < goal_fields_.Flanks(gf); ++w) {
        const uint32_t road = NavGoalFields::kVariants + w;
        if (direct < 40.0f) break;
        const float detour = goal_fields_.Dist(gf, road, from) - direct;
        const bool behind = goal_fields_.IsBackDoor(gf, road);
        if (detour > NavGoalFields::DetourLimit(direct, behind)) continue;
        const std::vector<uint32_t> route = goal_fields_.Route(nav_, gf, road, from);
        const float apart = NavGoalFields::ShareApart(nav_, route, main_road);
        if (apart < 0.3f) continue; // seen from here it is the same road
        float v = sneaks ? apart * apart : apart / (1.0f + std::max(0.0f, detour) * (behind ? 1.0f / 140.0f : 1.0f / 60.0f)); // worth going a long way for
        const size_t at = static_cast<size_t>(gf) * kRoads + road;
        const uint32_t crowd = std::max(1u, tc_flags() ? std::min(bots(), 250u) : bots()); // no way gets any wider because more of them play
        if (at < busy.size()) v /= 1.0f + 30.0f * static_cast<float>(busy[at]) / static_cast<float>(crowd);
        if (!sneaks) v *= 1.0f + std::min(ahead(road), 3.0f);
        v *= dread(route) * tc_unseen_by(route);
        if (dares >= around) v *= 2.0f * (1.0f - straight / static_cast<float>(NavGoalFields::kVariants)); // rather than straight into it once more
        weight[road] = v;
        sum += v;
    }
    uint32_t chosen = any;
    float left = pick * sum;
    for (uint32_t road = 0u; road < weight.size() && sum > 0.0f; ++road) {
        if (weight[road] <= 0.0f) continue;
        chosen = road;
        left -= weight[road];
        if (left <= 0.0f) break;
    }
    if (chosen >= NavGoalFields::kVariants && tc_flags()) m.until = std::max(m.until, m.since + 0.35f * goal_fields_.Dist(gf, chosen, from)); // sees it through
    if (chosen >= NavGoalFields::kVariants && talks && next_f01(rng) < m.calls) {
        crew.way = static_cast<uint8_t>(chosen);
        crew.way_goal = static_cast<int16_t>(gf);
        crew.way_s = 40.0f;
        const Vec3 at{ nav_.node_x[from], nav_.node_y[from], nav_.node_z[from] };
        for (uint32_t k = i & ~3u; k < std::min(bots(), (i & ~3u) + 4u); ++k) {
            if (k == i || army_.alive[k] == 0u || tc_alone(k) || army_.own_sight_age[k] < 3.0f || army_.nav_node[k] >= nav_.num_nodes()) continue;
            if (goal_fields_.Find(tc_orders(k).goal_nav_node) != gf || flat_distance(tc_feet_of(k), at) > 45.0f || !within(chosen, army_.nav_node[k]) ||
                next_f01(rng) >= minds_[k].team) continue;
            army_.route_variant[k] = static_cast<uint8_t>(chosen);
            army_.wp_count[k] = army_.wp_index[k] = 0u;
        }
    }
    return static_cast<uint8_t>(chosen);
}

// How far soldier i still has to go on a way around; 0: is on none, or has got around.
float WarSimulation::Impl::tc_way_round_left(uint32_t i) const {
    if (army_.route_variant[i] < NavGoalFields::kVariants || army_.nav_node[i] >= nav_.num_nodes()) return 0.0f;
    const int32_t gf = goal_fields_.Find(tc_orders(i).goal_nav_node);
    if (gf < 0 || tc_[i].place_goal == gf) return 0.0f;
    const float left = goal_fields_.Dist(gf, army_.route_variant[i], army_.nav_node[i]);
    return left < 1e8f && left > 40.0f ? left : 0.0f;
}

// Going around is something for company. Whoever leads on such a road waits a moment for those who come close behind, until a few
// are there to go on together: one by one they would only run into whoever stands in the way.
void WarSimulation::Impl::tc_close_ranks(float dt) {
    on_way_.clear();
    for (uint32_t i = 0u; i < bots(); ++i) {
        const uint32_t road = army_.route_variant[i];
        if (army_.alive[i] == 0u || road < NavGoalFields::kVariants || road >= kRoads || minds_[i].aim == TcAim::Sneak || minds_[i].party != 0u || army_.nav_node[i] >= nav_.num_nodes() ||
            tc_stabber(i) != nullptr || tc_alone(i)) continue;
        const int32_t gf = goal_fields_.Find(tc_orders(i).goal_nav_node);
        if (gf < 0 || tc_[i].place_goal == gf) continue;
        const uint32_t from = army_.nav_node[i]; // where they planned the stretch they are on now
        const float left = goal_fields_.Dist(gf, road, from) - std::min(26.0f, flat_distance(tc_feet_of(i), { nav_.node_x[from], 0.0f, nav_.node_z[from] }));
        if (left < 1e8f) on_way_.push_back({ (static_cast<uint32_t>(SideIndex(army_.team[i])) << 16u) + static_cast<uint32_t>(gf) * kRoads + road, left, i });
    }
    std::sort(on_way_.begin(), on_way_.end(), [](const TcOnWay& a, const TcOnWay& b) {
        return a.road != b.road ? a.road < b.road : (a.left != b.left ? a.left < b.left : a.who < b.who);
    });
    for (size_t a = 0u, b = 0u; a < on_way_.size(); a = b) {
        const auto behind = [&](float most) { return b < on_way_.size() && on_way_[b].road == on_way_[a].road && on_way_[b].left - on_way_[b - 1u].left < most; };
        b = a + 1u;
        while (behind(9.0f)) ++b;
        if (b - a >= 3u || on_way_[a].left < 40.0f || !behind(45.0f)) continue;
        for (size_t k = a; k < b; ++k) {
            TcMind& m = minds_[on_way_[k].who];
            if (m.held > 10.0f) continue;
            m.held += dt;
            tc_[on_way_[k].who].company = 1.25f * dt;
        }
    }
}

// Somebody deploys and has an idea: all together around them, by a way hardly anybody takes. Whoever deploys at the same place
// within the next moments may come along. Those who play well together, and know what they do, have it far more often than others.
void WarSimulation::Impl::tc_found_party(uint32_t i, size_t place, uint32_t from, uint64_t& rng) {
    TcMind& m = minds_[i];
    const uint8_t team = army_.team[i];
    const size_t side = SideIndex(team);
    if (party_in_[side] > 0.0f || !tc_flags() || !goal_fields_.Valid() || from >= nav_.num_nodes() ||
        tc_alone(i) || tc_spy(i) != nullptr || m.aim == TcAim::Sneak || m.aim == TcAim::Guard) return;
    const float skill = crews_[i >> 2u].skill;
    if (next_f01(rng) >= 1.6f * skill * skill * lerp(0.3f, 1.0f, tc_[i].talent.wits)) return;
    struct Way { int16_t goal; uint8_t road; float worth; };
    std::array<Way, 48> ways{};
    uint32_t n = 0u;
    float sum = 0.0f;
    const Vec3 start{ nav_.node_x[from], nav_.node_y[from], nav_.node_z[from] };
    float next = 1e8f; // the way to the closest of their flags
    for (int pass = 0; pass < 2; ++pass) for (size_t g = 0u; g < cps_.size(); ++g) {
        if (cps_[g].def.unable_to_change_team || cps_[g].owner_team == static_cast<int32_t>(team)) continue;
        const int32_t gf = goal_fields_.Find(cps_[g].nav_node);
        if (gf < 0) continue;
        const float direct = goal_fields_.Dist(gf, 0u, from);
        if (pass == 0) next = std::min(next, direct);
        if (direct < 60.0f || direct > 1e8f || pass == 0) continue;
        std::vector<uint32_t> usual; // where everybody goes: every fifth step of it will do
        for (uint32_t road = 0u; road < NavGoalFields::kVariants; ++road) {
            const std::vector<uint32_t> steps = goal_fields_.Route(nav_, gf, road, from);
            for (size_t k = 0u; k < steps.size(); k += 5u) usual.push_back(steps[k]);
        }
        for (uint32_t w = 0u; w < goal_fields_.Flanks(gf) && n < ways.size(); ++w) {
            const uint32_t road = NavGoalFields::kVariants + w;
            const float detour = goal_fields_.Dist(gf, road, from) - direct;
            if (detour > 1.5f * NavGoalFields::DetourLimit(direct, goal_fields_.IsBackDoor(gf, road))) continue; // in company it does not seem that far
            const std::vector<uint32_t> route = goal_fields_.Route(nav_, gf, road, from);
            const float apart = NavGoalFields::ShareApart(nav_, route, usual);
            if (apart < 0.15f) continue;
            // Where that many are on their way already there is no getting past the others, least of all where they have to climb
            constexpr float kFull = 40.0f;
            const size_t on = static_cast<size_t>(gf) * kRoads + road;
            const float full = tc_crowded() && on < on_road_[side].size() ? static_cast<float>(on_road_[side][on]) / kFull : 0.0f;
            if (full >= 1.0f) continue;
            bool through = false; // right through the fight for another flag
            float known = 0.0f;   // they do not have to go where everybody gets shot
            Vec3 last{ 1e9f, 0.0f, 1e9f };
            for (const uint32_t node : route) {
                const Vec3 at{ nav_.node_x[node], nav_.node_y[node], nav_.node_z[node] };
                if (flat_distance(at, last) < 12.0f) continue;
                last = at;
                known += tc_toll_at(team, at, true);
                for (const RuntimeControlPoint& o : cps_) {
                    through = through || (!o.def.unable_to_change_team && &o != &cps_[g] && flat_distance(at, o.def.pos) < 24.0f && std::fabs(at.y - o.def.pos.y) < 5.0f &&
                                          flat_distance(start, o.def.pos) > 45.0f);
                }
            }
            known *= 8.0f / static_cast<float>(std::max(1u, tc_size()));
            const float worth = tc_unseen_by(route) * apart * apart / ((1.0f + std::max(0.0f, detour) * (1.0f / 250.0f)) * (1.0f + direct * (1.0f / 200.0f)) * (1.0f + known * known));
            ways[n++] = { static_cast<int16_t>(g), static_cast<uint8_t>(road), worth * (1.0f - full) * (through ? 0.25f : 1.0f) * (direct > next + 1.0f ? 0.5f : 1.0f) };
            sum += ways[n - 1u].worth;
        }
    }
    if (n == 0u) return;
    float left = next_f01(rng) * sum;
    uint32_t k = 0u;
    while (k + 1u < n && (left -= ways[k].worth) >= 0.0f) ++k;
    const float crowd = static_cast<float>(tc_size()) * (1.0f / 250.0f);
    uint8_t last = parties_[side].front().no; // counted from 0 nobody would ever come after 128
    for (const TcParty& o : parties_[side]) if (static_cast<uint8_t>(o.no - last) < 128u) last = o.no;
    const uint8_t no = static_cast<uint8_t>(last == 255u ? 8u : last + 1u);
    TcParty& p = parties_[side][no % 8u];
    p = TcParty{};
    p.no = no;
    p.goal = ways[k].goal;
    p.road = ways[k].road;
    p.place = static_cast<uint8_t>(place);
    p.way = goal_fields_.Dist(goal_fields_.Find(cps_[static_cast<size_t>(p.goal)].nav_node), p.road, from);
    p.room = static_cast<uint8_t>(clamp_val(3.2f * (9.0f + 7.0f * next_f01(rng)) * std::sqrt(crowd), 3.0f, 30.0f * std::max(1.0f, std::sqrt(crowd))));
    p.open_s = 26.0f;
    party_calls_[side] = &p;
    party_in_[side] = (8.0f + 20.0f * next_f01(rng)) / std::sqrt(std::max(0.25f, crowd));
    m.aim = TcAim::Flag;
    m.goal = p.goal;
    m.until = 120.0f;
    m.party = p.no;
    m.party_road = p.road;
}

// Soldier i is about to deploy: do they come along?
bool WarSimulation::Impl::tc_joins_party(uint32_t i, uint64_t& rng) {
    TcMind& m = minds_[i];
    const uint8_t team = army_.team[i];
    if (party_calls_[SideIndex(team)] == nullptr) return false;
    TcParty& p = *party_calls_[SideIndex(team)];
    if (p.open_s <= 0.0f || p.room == 0u || tc_alone(i) || tc_spy(i) != nullptr || m.aim == TcAim::Sneak || p.place >= tc_places_.size()) return false;
    const TcSpawnPlace& pl = tc_places_[p.place];
    if (pl.cp >= 0 && cps_[static_cast<size_t>(pl.cp)].owner_team != static_cast<int32_t>(team)) return false;
    if (next_f01(rng) >= lerp(0.15f, 0.95f, m.team) || !tc_goes_along(i, p.no)) return false;
    --p.room;
    return true;
}

// From here on soldier i is one of them. false: they have broken up, or what they were after is taken.
bool WarSimulation::Impl::tc_goes_along(uint32_t i, uint8_t party) {
    const uint8_t team = army_.team[i];
    const TcParty& p = parties_[SideIndex(team)][party % 8u];
    if (party == 0u || p.no != party || static_cast<size_t>(p.goal) >= cps_.size() || cps_[static_cast<size_t>(p.goal)].owner_team == static_cast<int32_t>(team)) return false;
    TcMind& m = minds_[i];
    m.aim = TcAim::Flag;
    m.goal = p.goal;
    m.until = 120.0f;
    m.party = p.no;
    m.party_road = p.road;
    return true;
}

TcParty* WarSimulation::Impl::tc_party_of(uint32_t i) {
    const uint8_t no = minds_[i].party;
    TcParty& p = parties_[SideIndex(army_.team[i])][no % 8u];
    return no != 0u && p.no == no ? &p : nullptr;
}

// Those who go around together stay together: the first ones wait until most of the others are right behind them. Where they would
// be shot at like the ones before them they gather, throw a few grenades and lay smoke, and then they all run.
void WarSimulation::Impl::tc_keep_together(float dt) {
    constexpr float kClose = 8.0f, kPatience = 22.0f; // m, s
    on_way_.clear();
    for (uint32_t i = 0u; i < bots(); ++i) {
        TcMind& m = minds_[i];
        if (m.party == 0u || army_.alive[i] == 0u) continue;
        const float left = tc_way_round_left(i);
        if (left <= 0.0f || army_.route_variant[i] != m.party_road || tc_party_of(i) == nullptr) {
            m.party = 0u; // they are there, or have lost each other
            continue;
        }
        const uint32_t from = army_.nav_node[i];
        const float gone = std::min(26.0f, flat_distance(tc_feet_of(i), { nav_.node_x[from], 0.0f, nav_.node_z[from] }));
        on_way_.push_back({ (static_cast<uint32_t>(SideIndex(army_.team[i])) << 8u) + m.party, left - gone, i });
    }
    std::sort(on_way_.begin(), on_way_.end(), [](const TcOnWay& a, const TcOnWay& b) {
        return a.road != b.road ? a.road < b.road : (a.left != b.left ? a.left < b.left : a.who < b.who);
    });
    const auto waits = [&](uint32_t i) { tc_[i].company = 1.25f * dt; };
    const auto faces = [&](uint32_t i, const Vec3& at) { // where they expect somebody
        army_.heard_threat_x[i] = at.x;
        army_.heard_threat_z[i] = at.z;
        army_.heard_threat_age[i] = 0.0f;
    };
    for (size_t a = 0u, b = 0u; a < on_way_.size(); a = b) {
        while (b < on_way_.size() && on_way_[b].road == on_way_[a].road) ++b;
        const float room = std::max(12.0f, 1.2f * static_cast<float>(b - a)); // m that so many take up on a road
        size_t lead = a, body = a; // the first of most of them, and how many are close behind
        for (size_t k = a, e = a; k < b; ++k) {
            while (e < b && on_way_[e].left < on_way_[k].left + room) ++e;
            if (e - k > body - lead) { lead = k; body = e; }
        }
        const uint32_t first = on_way_[lead].who;
        TcParty& p = *tc_party_of(first);
        p.stage_s += dt;
        if (p.stage == TcParty::Stage::Go) {
            for (size_t k = lead; k < body && !p.hidden && p.stage_s <= 2.0f; ++k) {
                tc_[on_way_[k].who].guns_up = 1.25f * dt;
                faces(on_way_[k].who, p.threat);
            }
            if (p.stage_s < 4.0f) continue;
            p.stage = TcParty::Stage::OnTheWay;
            p.stage_s = 0.0f;
        }
        const TcEdge edge = tc_edge_of_fire(first, goal_fields_.Find(tc_orders(first).goal_nav_node), 6.0f);
        if (p.stage == TcParty::Stage::OnTheWay) {
            if (edge.away > 3.5f || edge.away < 0.5f) { // still some way to go, or in the middle of it already
                p.stage_s = 0.0f;
                const float most = on_way_[a + (b - a) * 3u / 4u].left;
                for (size_t k = a; k < b && on_way_[k].left < most - kClose; ++k) {
                    TcMind& m = minds_[on_way_[k].who];
                    if (m.held > kPatience) continue;
                    m.held += dt;
                    waits(on_way_[k].who);
                }
                continue;
            }
            if ((body - lead) * 10u >= (b - a) * 7u || p.stage_s > 6.0f) {
                p.stage = TcParty::Stage::Ready;
                p.stage_s = 0.0f;
                p.frags = 3u;
                for (size_t k = lead; k < body; ++k) tc_[on_way_[k].who].gadget_wait = 0.0f;
            }
        } else {
            const Vec3 out = edge.away < 1e8f ? normalize(edge.from - edge.at, { 0.0f, 0.0f, 1.0f }) : Vec3{};
            const float away = distance(edge.from, edge.at);
            for (size_t k = lead; k < body && p.frags > 0u && edge.away < 1e8f; ++k) {
                const uint32_t i = on_way_[k].who;
                const Vec3 at = away < 16.0f ? edge.from : edge.at + out * (6.0f + 3.0f * static_cast<float>(p.frags));
                const float d = flat_distance(at, tc_feet_of(i));
                if (d > 7.0f && d < 28.0f && tc_throws_at(i, at, army_.rng_state[i])) --p.frags;
            }
            const bool now = p.stage_s > 1.2f && (edge.away > 3.5f || !tc_foe_in_view(army_.team[first], edge.at, 24.0f));
            if (now || p.stage_s > 3.5f || edge.away < 0.5f) {
                p.stage = TcParty::Stage::Go;
                p.stage_s = 0.0f;
                p.hidden = edge.away > 3.5f;
                continue;
            }
        }
        if (edge.away < 1e8f) p.threat = edge.from;
        for (size_t k = lead; k < body; ++k) {
            waits(on_way_[k].who);
            tc_[on_way_[k].who].hold = 1.25f * dt;
            faces(on_way_[k].who, p.threat);
        }
    }
}

// Whoever leans out there sees an enemy: one in our clothes does not count
bool WarSimulation::Impl::tc_foe_in_view(uint8_t team, const Vec3& at, float far_m) const {
    const Vec3 eye = at + Vec3{ 0.0f, 1.5f, 0.0f };
    for (uint32_t k = 0u; k < army_.active_count; ++k) {
        if (army_.alive[k] == 0u || army_.team[k] == team || tc_spy(k) != nullptr) continue;
        const Vec3 chest = tc_feet_of(k) + Vec3{ 0.0f, 1.2f, 0.0f };
        const float shows = std::min(far_m, tc_shows(k));
        if (distance_sq(chest, eye) < shows * shows && can_see(eye, chest)) return true;
    }
    return false;
}

// Soldier i winds up for a throw at that place; false: cannot, or there is no way through from here.
bool WarSimulation::Impl::tc_throws_at(uint32_t i, const Vec3& ground, uint64_t& rng) {
    if (army_.grenades_left[i] == 0u || army_.grenade_cd[i] > 0.0f || tc_[i].task.t >= 0.0f || army_.prone[i] != 0u || grenades_.size() >= 28u) return false;
    if (!tc_spares_ours(i, ground, GetTcGadgetSpec(KitGadgetId::None).blast_radius_m, rng)) {
        army_.grenade_cd[i] = 1.5f + 1.5f * next_f01(rng); // not now, and no second thoughts at once
        return false;
    }
    const Vec3 feet = tc_feet_of(i);
    Vec3 vel;
    if (!tc_lob(i, clamp_spawn_origin_los(collider_, feet + Vec3{ 0.0f, 0.85f, 0.0f }, feet + Vec3{ 0.0f, 1.48f, 0.0f }), ground, rng, vel)) return false;
    return tc_begin_task(i, KitGadgetId::None, 0xFFu, ground, std::atan2(vel.x, vel.z), vel);
}

// Soldier i decides what to do next: right away when deploying, else when done with the last thing, tired of it, or when the map
// shows that something is going on elsewhere.
void WarSimulation::Impl::tc_decide(uint32_t i, bool deploying, uint64_t& rng) {
    if (minds_for_ != bots()) tc_rank_crews();
    TcMind& m = minds_[i];
    if (tc_[i].led && !deploying) {
        m.think = false;
        return;
    }
    const TcCrew& crew = crews_[i >> 2u];
    const uint8_t team = tc_side(i);
    const bool rush = IsRushMode(match_config_.mode) && rush_mcom_count_ > 0u, deathmatch = IsDeathmatchMode(match_config_.mode);
    const int16_t was = m.goal;
    const TcAim was_aim = m.aim;
    const bool again = !deploying && m.since < m.until && was >= 0; // nothing has happened to it, they just wonder
    const bool torn = std::exchange(m.torn, false);
    // They looked after something, and it is gone: they want it back
    const bool lost = was_aim == TcAim::Guard && was >= 0 && !rush && !deathmatch && static_cast<size_t>(was) < cps_.size() && cps_[static_cast<size_t>(was)].owner_team != static_cast<int32_t>(team);
    m.party = 0u;
    m.think = false;
    m.since = m.waited = m.go_s = 0.0f;
    m.short_of = false;
    m.done = false;
    m.grenade = next_f01(rng) < m.throws;
    m.until = 1e9f;
    m.aim = TcAim::Orders;
    m.goal = -1;
    if (deploying) m.radar_in = lerp(kGlanceLeast, kGlanceMost, next_f01(rng)); // they have just had the whole map in front of them
    if (!goal_fields_.Valid()) {
        m.think = true;
        return;
    }
    const auto set_out = [&](TcAim aim, int16_t goal, float for_s) {
        m.aim = aim;
        m.goal = goal;
        m.until = for_s;
        if (deathmatch && goal >= 0 && goal != was && static_cast<size_t>(goal) < guards_[SideIndex(team)].size()) ++guards_[SideIndex(team)][static_cast<size_t>(goal)];
        if (deploying || (goal == was && (aim == TcAim::Sneak) == (was_aim == TcAim::Sneak))) return;
        army_.route_variant[i] = tc_pick_road(i, army_.nav_node[i], rng);
        army_.wp_count[i] = army_.wp_index[i] = 0u;
    };
    if (crew.order >= 0 && crew.obeys && !tc_alone(i) && !deathmatch && tc_goal_state(crew.order, team) != GoalState::Gone) { // an AI player commands their side and has sent them there
        set_out((rush ? team == 2u : tc_goal_state(crew.order, team) == GoalState::Ours) ? TcAim::Guard : TcAim::Flag, crew.order, 1e9f);
        return;
    }
    if (crew.listens && !tc_alone(i) && !deathmatch) {
        set_out(TcAim::Orders, -1, 1e9f);
        return;
    }

    // What there is to choose from
    struct Choice { int16_t goal; float d, loud, front; bool ours, falls, ways; float room; }; // room: for another guard
    std::array<Choice, 16> list{};
    uint32_t n = 0u;
    bool any_ours = false, any_theirs = false;
    float loudest = 1e-3f;
    const uint32_t from = deploying ? tc_zone_node(squad_zone_[SideIndex(team)]) : army_.nav_node[i];
    const size_t of = rush ? rush_mcom_count_ : cps_.size();
    for (size_t g = 0u; g < of && n < list.size(); ++g) {
        Choice c{};
        c.goal = static_cast<int16_t>(g);
        uint32_t node = RuntimeNavGraph::kInvalidNode;
        if (rush) {
            const RushMcomState& st = rush_mcoms_[g].state;
            if (!tc_station_stands(g)) continue;
            node = rush_mcoms_[g].nav_node;
            c.ours = team == 2u;
            c.falls = st.state == 1u;
        } else {
            const RuntimeControlPoint& cp = cps_[g];
            if (cp.def.unable_to_change_team && !deathmatch) continue;
            node = cp.nav_node;
            c.ours = cp.owner_team == static_cast<int32_t>(team);
            const float held = team == 1u ? cp.capture_progress : -cp.capture_progress;
            c.falls = !deathmatch && (c.ours ? held < 0.95f : held > -0.95f);
        }
        const int32_t gf = goal_fields_.Find(node);
        if (gf < 0) continue;
        c.d = 1e9f;
        if (from < nav_.num_nodes()) {
            c.d = goal_fields_.Dist(gf, 0u, from);
        } else if (!rush) { // from wherever they could deploy
            for (const RuntimeControlPoint& o : cps_) if (o.owner_team == static_cast<int32_t>(team)) c.d = std::min(c.d, goal_fields_.Dist(gf, 0u, o.nav_node));
        }
        if (c.d > 1e8f) c.d = 90.0f;
        c.front = 1e9f;
        for (const RuntimeControlPoint& o : cps_) if (!rush && o.owner_team != static_cast<int32_t>(team)) c.front = std::min(c.front, goal_fields_.Dist(gf, 0u, o.nav_node));
        c.loud = static_cast<size_t>(gf) < loud_.size() ? loud_[static_cast<size_t>(gf)] : 0.0f;
        c.ways = goal_fields_.Flanks(gf) > 0u;
        // Standing around where enough others do so already is no fun, and where nobody ever comes hardly anybody does
        const float all = static_cast<float>(tc_size()), risk = c.falls ? 1.0f : saturate(c.loud / (2.0f + 0.01f * all));
        const std::vector<uint32_t>& posted = guards_[SideIndex(team)];
        c.room = c.falls ? 1.0f : saturate(1.5f - (g < posted.size() ? static_cast<float>(posted[g]) : 0.0f) / (1.0f + (0.006f + 0.03f * risk) * all));
        loudest = std::max(loudest, c.loud);
        any_ours = any_ours || c.ours;
        any_theirs = any_theirs || !c.ours;
        list[n++] = c;
    }
    if (n == 0u) {
        m.think = true;
        m.until = 1e9f;
        return;
    }

    if (tc_is_guest(i)) { // has come in at their backs, and makes the most of it before anybody turns round
        size_t best = n;
        float least = 1e9f;
        for (size_t k = 0u; k < n; ++k) {
            if (list[k].ours && !rush && !deathmatch) continue;
            const float d = list[k].d * (0.6f + 0.8f * next_f01(rng));
            if (d < least) { least = d; best = k; }
        }
        if (best < n) {
            set_out(rush || deathmatch ? TcAim::Fight : TcAim::Flag, list[best].goal, 90.0f);
            m.go_s = 30.0f;
            return;
        }
    }

    // Squad and Team Deathmatch: nobody stays where they have got to until somebody comes along, or two squads that hear each other
    // through a wall sit there for good, and a team waits with its sights on the only street the other one can come by
    constexpr float kArrived = 18.0f;
    const auto been = [&](const Choice& c) { return (sides() > 2u || match_config_.mode == GameMode::TeamDeathmatch) && !deploying && c.d < kArrived; };
    // A small place with one way up: whoever is there may stay, the others look for something else once enough go there
    const auto full = [&](const Choice& c) {
        const size_t g = static_cast<size_t>(c.goal);
        const std::vector<uint32_t>& go = guards_[SideIndex(team)];
        return deathmatch && cps_[g].few > 0u && g < go.size() && go[g] >= cps_[g].few && (deploying || c.goal != was);
    };

    // Many just run after somebody they know
    std::array<uint32_t, 4> squad{};
    const uint32_t mates = tc_members(tc_squad_of(i), squad);
    const bool stays = m.stint_s > 0.0f && m.stint != TcAim::Orders && !torn && !lost && !deathmatch;
    const float follows = crew.good ? 1.0f : clamp_val(1.1f * m.team, 0.05f, 0.75f) * (stays ? (deploying ? 0.3f : 0.1f) : 1.0f);
    if (next_f01(rng) < follows) {
        const uint32_t roll = static_cast<uint32_t>(next_u64(rng) & 3u);
        for (uint32_t k = 0u; k < mates; ++k) {
            const uint32_t o = squad[(roll + k) % mates];
            if (o == i || o == me_ || o >= minds_.size() || army_.alive[o] == 0u) continue;
            const TcMind& mate = minds_[o];
            if (mate.goal < 0 || mate.think || mate.aim == TcAim::Sneak) continue;
            if (std::none_of(list.begin(), list.begin() + n, [&](const Choice& c) { return c.goal == mate.goal && !been(c) && !full(c); })) continue;
            set_out(mate.aim, mate.goal, std::max(12.0f, mate.until - mate.since));
            if (mate.stint_s > 0.0f && mate.stint != TcAim::Orders) {
                m.stint = mate.stint;
                m.stint_s = std::max(mate.stint_s, 30.0f);
            }
            return;
        }
    }

    // What they are in the mood for
    const float wits = tc_[i].talent.wits;
    const uint8_t kit = army_.kit_id[i];
    float likes[4] = { m.likes[0], m.likes[1], m.likes[2], m.likes[3] * lerp(0.3f, 1.7f, wits) };
    if (kit == static_cast<uint8_t>(KitId::Sniper)) { likes[2] *= 2.2f; likes[3] *= 1.6f; }
    if (kit == static_cast<uint8_t>(KitId::Support)) likes[2] *= 1.4f;
    if (tc_alone(i)) { likes[1] *= 0.6f; likes[3] *= 16.0f; } // nobody to keep them company: they have a plan of their own
    if (rush && team == 2u) { likes[0] = likes[3] = 0.0f; likes[1] *= 2.5f; likes[2] *= 4.0f; } // some stay with it, the others go to meet them
    if (rush && team == 1u) likes[2] = 0.0f;
    if (!any_theirs) likes[0] = likes[3] = 0.0f;
    if (!any_ours) likes[2] = 0.0f;
    if (!rush) {
        float room = 0.0f;
        for (uint32_t k = 0u; k < n; ++k) if (list[k].ours) room = std::max(room, list[k].room);
        likes[2] *= lerp(0.05f, 1.0f, room);
    }
    const float red = m.heat * std::max(0.0f, m.temper), wary = m.heat * std::max(0.0f, -m.temper);
    likes[0] *= 1.0f + red;
    likes[1] *= 1.0f + 2.0f * red;
    likes[2] *= 1.0f + 2.5f * wary;
    likes[3] *= 1.0f + 3.0f * wary;
    if (deathmatch) { likes[0] = likes[2] = likes[3] = 0.0f; likes[1] = 1.0f; }
    // That one again! Some have only one thing in mind: to get back at whoever has killed them
    if (const TcMind::Fell& last = m.fell[(m.falls + 3u) & 3u]; deploying && !deathmatch && time_sec_ - last.when < 40.0f && next_f01(rng) < red) {
        const Choice* to = nullptr;
        float close = 90.0f;
        for (uint32_t k = 0u; k < n; ++k) {
            const uint32_t node = rush ? rush_mcoms_[static_cast<size_t>(list[k].goal)].nav_node : cps_[static_cast<size_t>(list[k].goal)].nav_node;
            const float d = flat_distance(last.at, { nav_.node_x[node], 0.0f, nav_.node_z[node] });
            if (d >= close) continue;
            close = d;
            to = &list[k];
        }
        if (to != nullptr) {
            set_out(TcAim::Fight, to->goal, 45.0f + 30.0f * next_f01(rng));
            return;
        }
    }
    static constexpr TcAim kAims[4] = { TcAim::Flag, TcAim::Fight, TcAim::Guard, TcAim::Sneak };
    // People stay with one thing for a few minutes, and go on with it when they come back. Then they want to try something else
    int last = -1;
    for (int k = 0; k < 4; ++k) if (kAims[k] == m.stint) last = k;
    int mood = 0;
    if (stays && last >= 0 && likes[last] > 0.0f && next_f01(rng) < (deploying ? 0.9f : 0.97f)) {
        mood = last;
    } else {
        for (int k = 0; k < 4 && !deathmatch; ++k) likes[k] *= kStintLikes[k];
        if (last >= 0 && m.stint_s <= 0.0f && !deathmatch) likes[last] *= 0.35f;
        if (lost) likes[0] *= 3.0f;
        float roll = next_f01(rng) * (likes[0] + likes[1] + likes[2] + likes[3]);
        while (mood < 3 && (roll -= likes[mood]) >= 0.0f) ++mood;
        if (likes[mood] <= 0.0f) mood = 1;
        if (m.stint_s <= 0.0f) ++m.stints;
        if (m.stint_s <= 0.0f || mood != last) m.stint_s = 60.0f * lerp(kStintLeast, kStintMost, next_f01(rng)) * m.stays;
        m.stint = kAims[mood];
    }
    const TcAim aim = kAims[mood];

    // In Team Deathmatch there is shooting enough for everybody nearby. If all of them ran to where it is loudest, that one fight would
    // decide the match: whoever is ahead in it has more people on their feet, and so stays ahead. A thousand are everywhere anyway, and
    // would only fill the narrow ways to the quiet places.
    const float alone = match_config_.mode == GameMode::TeamDeathmatch && bots() <= 512u ? 1.0f : 0.15f; // what those are worth, next to 1 for the loudest

    float best = -1.0f;
    const Choice* pick = nullptr;
    for (uint32_t k = 0u; k < n; ++k) {
        const Choice& c = list[k];
        if (full(c)) continue;
        const float handy = 40.0f / (30.0f + c.d), loud = c.loud / loudest;
        float w = 0.0f;
        switch (aim) {
        case TcAim::Flag:
            if (!c.ours) w = std::pow(handy, 1.3f) * (c.falls ? 1.6f : 1.0f) * std::exp(0.45f * gauss(rng));
            break;
        case TcAim::Fight:
            w = handy * (alone + loud) * std::exp(0.35f * gauss(rng));
            break;
        case TcAim::Guard:
            if (c.ours) w = handy * (c.falls ? (rush ? 4.0f : 2.0f) : 1.0f) * 60.0f / (30.0f + std::min(c.front, 400.0f)) * std::exp(0.35f * gauss(rng));
            if (!rush) w *= std::max(0.05f, c.room);
            break;
        default:
            if (!c.ours) w = std::sqrt(std::max(1.0f, c.d)) * (c.ways ? 1.0f : 0.15f) * (1.3f - loud) * std::exp(0.25f * gauss(rng));
            break;
        }
        if (been(c)) w *= 0.05f;
        else if (c.goal == was && !deathmatch && stays) w *= 4.0f; // unfinished business
        else if (again && c.goal == was) w *= 2.5f; // a glance at the map does not turn everybody around
        if (aim != TcAim::Guard) { // it did not go well there the last few times
            float often = 0.0f;
            for (const TcMind::Fell& f : m.fell) if (f.goal == c.goal && time_sec_ >= f.when) often += std::exp((f.when - time_sec_) * (1.0f / 150.0f));
            w *= m.temper > 0.3f ? 1.0f + 0.5f * often * m.temper : 1.0f / (1.0f + 0.5f * often);
        }
        if (w > best) {
            best = w;
            pick = &c;
        }
    }
    if (pick == nullptr || best <= 0.0f) {
        set_out(TcAim::Fight, list[static_cast<size_t>(next_u64(rng) % n)].goal, 20.0f);
        return;
    }
    const float r = next_f01(rng);
    set_out(aim, pick->goal, aim == TcAim::Flag ? 80.0f + 70.0f * r : aim == TcAim::Fight ? 18.0f + 34.0f * r : aim == TcAim::Guard ? 45.0f + 100.0f * r : 160.0f);
}

// Soldier i looks at the map: where the red dots are, and whether another place needs them more.
void WarSimulation::Impl::tc_glance(uint32_t i, uint64_t& rng) {
    TcMind& m = minds_[i];
    m.radar_in = lerp(kGlanceLeast, kGlanceMost, next_f01(rng));
    m.radar_s = kGlanceKept;
    ++glances_;
    const uint8_t team = army_.team[i];
    const size_t side = SideIndex(team);
    const Vec3 at = tc_feet_of(i);
    // Whoever has been spotted, fires without a silencer or runs past a sensor shows up, on whatever floor
    const std::vector<float>& shown_to = army_.spotted_by(team);
    float best = 35.0f * 35.0f;
    Vec3 dot{};
    const auto look_at = [&](const Vec3& p, bool shown) {
        const float d2 = (p.x - at.x) * (p.x - at.x) + (p.z - at.z) * (p.z - at.z);
        if (!shown || d2 >= best) return;
        best = d2;
        dot = p;
    };
    for (uint32_t e = 0u; e < army_.active_count; ++e) {
        if (army_.alive[e] == 0u || army_.team[e] == team || army_.in_vehicle_cabin[e] != 0u || tc_disguised(e)) continue;
        look_at({ army_.pos_x[e], army_.pos_y[e], army_.pos_z[e] },
                shown_to[e] > 0.0f || army_.fire_reveal_timer[e] > 0.0f || tc_[e].sensed[side] > 0.0f);
    }
    if (tc_is_up(me_) && tc_team_of(me_) != team && !tc_disguised(me_)) {
        look_at(player_.pos, player_shown_to(team) > 0.0f || player_reveal_s_ > 0.0f || tc_of(me_).sensed[side] > 0.0f);
    }
    if (best < 35.0f * 35.0f && army_.own_sight_age[i] > 1.4f && tc_heeds(i, 0xD0000000u, 0.2f)) {
        army_.heard_threat_x[i] = dot.x;
        army_.heard_threat_z[i] = dot.z;
        army_.heard_threat_age[i] = 0.0f;
    }
    if (m.goal >= 0 && m.aim != TcAim::Sneak && !(tc_flags() && tc_way_round_left(i) > 0.0f) && next_f01(rng) < m.heeds) m.think = m.torn = true;
}

// Somebody of a squad that talks has seen an enemy there. It takes a moment to say it.
void WarSimulation::Impl::tc_call_out(uint32_t i, const Vec3& at) {
    if (i >= minds_.size() || tc_alone(i)) return;
    TcMind& m = minds_[i];
    if (m.say_in > 0.0f) return;
    uint64_t& rng = army_.rng_state[i];
    m.say_in = 1.5f + 2.5f * next_f01(rng);
    if (next_f01(rng) >= m.calls) return;
    TcCrew& c = crews_[i >> 2u];
    c.told = at;
    c.told_age = -0.4f - 0.7f * next_f01(rng);
    ++callouts_;
}

// Every tick: time passes for everybody, and a few make up their minds.
void WarSimulation::Impl::tc_think(float dt) {
    if (!tc_match() || !goal_fields_.Valid() || bots() == 0u || minds_.empty()) return;
    const uint32_t n = bots(), crews = (n + 3u) / 4u;
    const size_t goals = goal_fields_.Goals().size();
    if (minds_for_ != n) tc_rank_crews();
    player_reveal_s_ = player_muzzle_timer_ > 0.0f ? 2.5f : std::max(0.0f, player_reveal_s_ - dt);
    if (loud_.size() != goals) loud_.assign(goals, 0.0f);
    for (float& v : loud_) v *= std::exp(-dt * (1.0f / 18.0f));
    for (std::vector<float>& side : toll_) {
        if (side.size() != goals) side.assign(goals, 0.0f);
        for (float& v : side) v *= std::exp(-dt * (1.0f / 15.0f));
    }
    if (sim_tick_ % 8u == 0u || on_road_[0].size() != goals * kRoads) {
        for (std::vector<uint32_t>& side : on_road_) side.assign(goals * kRoads, 0u);
        for (std::vector<uint32_t>& side : guards_) side.assign(cps_.size(), 0u);
        for (uint32_t i = 0u; i < n; ++i) {
            if (army_.alive[i] != 0u && (minds_[i].aim == TcAim::Guard || IsDeathmatchMode(match_config_.mode)) && minds_[i].goal >= 0) {
                std::vector<uint32_t>& side = guards_[SideIndex(army_.team[i])];
                if (static_cast<size_t>(minds_[i].goal) < side.size()) ++side[static_cast<size_t>(minds_[i].goal)];
            }
            const int32_t gf = army_.alive[i] == 0u ? -1 : goal_fields_.Find(tc_orders(i).goal_nav_node);
            if (gf >= 0 && army_.route_variant[i] < kRoads) ++on_road_[SideIndex(army_.team[i])][static_cast<size_t>(gf) * kRoads + army_.route_variant[i]];
        }
    }
    if (sim_tick_ % 8u == 0u) {
        tc_keep_together(8.0f * dt);
        tc_close_ranks(8.0f * dt);
    }
    for (float& s : party_in_) s -= dt;
    for (TcParty* p : party_calls_) if (p != nullptr) p->open_s -= dt;
    const bool quiet = tc_nobody_moves();

    // The squads: whether they listen to the commander for now, and the real teams wait for each other before they go in
    for (uint32_t q = 0u; q < crews; ++q) {
        TcCrew& c = crews_[q];
        c.told_age = std::min(999.0f, c.told_age + dt);
        c.way_s = std::max(0.0f, c.way_s - dt);
        c.listen_s -= dt;
        if (!c.good && c.listen_s <= 0.0f) {
            const bool now = next_f01(main_rng_) < clamp_val(0.9f * (c.skill - 0.25f), 0.0f, 0.5f);
            c.listen_s = 60.0f + 90.0f * next_f01(main_rng_);
            if (now != c.listens) for (uint32_t k = q * 4u; k < std::min(n, q * 4u + 4u); ++k) minds_[k].think = true;
            c.listens = now;
        }
        if (!c.good) continue;
        uint32_t close = 0u, there = 0u;
        int32_t goal = -1;
        for (uint32_t k = q * 4u; k < std::min(n, q * 4u + 4u); ++k) {
            if (army_.alive[k] == 0u || tc_alone(k)) continue;
            const SquadState sq = tc_orders(k);
            const int32_t gf = sq.mission == SquadMission::DefendFlag ? -1 : goal_fields_.Find(sq.goal_nav_node);
            if (gf < 0 || (goal >= 0 && gf != goal)) continue;
            goal = gf;
            if (goal_fields_.Dist(gf, army_.route_variant[k], army_.nav_node[k]) < 80.0f) ++close;
            const TcSoldier& s = tc_[k];
            if (s.place_goal != gf || !s.place_waits || s.stands_by) continue;
            const uint32_t node = tc_place_node(gf, true, s.place);
            if (node < nav_.num_nodes() && flat_distance(tc_feet_of(k), { nav_.node_x[node], 0.0f, nav_.node_z[node] }) < 2.5f) ++there;
        }
        if (c.go_s > 0.0f) {
            c.go_s -= dt;
            c.wait_s = 0.0f;
        } else if (there == 0u) {
            c.wait_s = 0.0f;
        } else {
            c.wait_s += dt;
            if (there >= close || c.wait_s > 12.0f) {
                c.go_s = 14.0f;
                c.smoke = true;
            }
        }
        if (c.go_s < 11.0f) c.smoke = false;
    }

    if (sim_tick_ % 6u == 0u) tc_take_heart(6.0f * dt);

    uint32_t left = n > 400u ? 4u : 12u; // when a stage of Rush falls everybody thinks anew: not all of a crowd in the same few pictures
    const uint32_t first = mind_next_ % n;
    for (uint32_t step = 0u; step < n; ++step) {
        const uint32_t i = (first + step) % n;
        if (i >= guest_first_) continue;
        TcMind& m = minds_[i];
        m.say_in = std::max(0.0f, m.say_in - dt);
        m.go_s = std::max(0.0f, m.go_s - dt);
        m.stint_s = std::max(0.0f, m.stint_s - dt);
        m.looks_s = std::max(0.0f, m.looks_s - dt);
        if (army_.alive[i] == 0u) continue;
        if (tc_stabber(i) != nullptr) {
            m.think = false; // has only one thing in mind
            continue;
        }
        uint64_t& rng = army_.rng_state[i];
        m.since += dt;
        m.radar_s = std::max(0.0f, m.radar_s - dt);
        m.heat -= m.heat * dt * (1.0f / 150.0f);
        m.calm_s = army_.own_sight_age[i] < 1.4f || army_.heard_threat_age[i] < 3.0f || tc_[i].since_hurt < 3.0f || army_.suppression[i] > 0.1f ? 0.0f : m.calm_s + dt;
        if (tc_[i].led) { // somebody else has done the thinking
            m.think = false;
            continue;
        }
        const bool busy = army_.own_sight_age[i] < 2.0f || tc_[i].since_hurt < 2.0f || army_.suppression[i] > 0.4f;
        if (!quiet) {
            m.radar_in -= dt;
            if (m.radar_in <= 0.0f && !busy) tc_glance(i, rng); // nobody looks at the map in the middle of a fight
        }
        bool gone = false; // what they were after
        if (m.goal >= 0) {
            const size_t g = static_cast<size_t>(m.goal);
            if (IsRushMode(match_config_.mode) && rush_mcom_count_ > 0u) {
                gone = !tc_station_stands(g);
            } else if (g >= cps_.size()) {
                gone = true;
            } else if (!IsDeathmatchMode(match_config_.mode)) {
                const bool ours = cps_[g].owner_team == static_cast<int32_t>(army_.team[i]);
                if (ours && !m.done && (m.aim == TcAim::Flag || m.aim == TcAim::Sneak)) {
                    m.done = true; // that one is taken. A moment to catch their breath, then on
                    m.heat *= 0.5f;
                    m.until = m.since + 2.0f + 8.0f * next_f01(rng);
                }
                if (!ours && m.aim == TcAim::Guard) m.think = true;
                if (ours && m.aim == TcAim::Guard && m.calm_s > 25.0f && next_f01(rng) < 0.05f * dt) { // nothing ever happens here
                    m.think = true;
                    m.stint_s = 0.0f;
                }
            }
            if (m.aim == TcAim::Fight && !m.done && (sim_tick_ + i) % 32u == 0u && army_.own_sight_age[i] > 5.0f && army_.nav_node[i] < nav_.num_nodes()) {
                const int32_t gf = goal_fields_.Find(tc_orders(i).goal_nav_node);
                if (gf >= 0 && goal_fields_.Dist(gf, 0u, army_.nav_node[i]) < 12.0f) {
                    m.done = true; // nobody there: a look around, and off to the next place
                    m.until = std::min(m.until, m.since + 2.0f + 7.0f * next_f01(rng));
                }
            }
        }
        if (gone || m.since > m.until) m.think = true;
        if (!m.think || left == 0u || (busy && !gone && m.aim != TcAim::Sneak && m.goal >= 0 && m.since < m.until + 20.0f)) continue;
        --left;
        mind_next_ = i + 1u;
        tc_decide(i, false, rng);
    }
}

// Where people die, few want to be the first through the door. They stop short of it until there is company, until somebody else
// runs past them, or until they are tired of waiting. Nobody says a word, and still they come in waves.
void WarSimulation::Impl::tc_take_heart(float dt) {
    constexpr float kCompany = 15.0f; // m around them
    const uint32_t n = bots();
    for (std::vector<TcWaiter>& v : waiters_) v.clear();
    const auto together = [&](uint32_t i) { return crews_[i >> 2u].good && !tc_alone(i); };
    const auto at_door = [&](uint32_t i) { return tc_[i].place_goal >= 0 && tc_[i].place_waits && !tc_[i].stands_by; };
    for (uint32_t i = 0u; i < n; ++i) {
        if (army_.alive[i] == 0u) continue;
        const TcMind& m = minds_[i];
        const bool goes = m.go_s > 0.0f || (together(i) && crews_[i >> 2u].go_s > 0.0f);
        if (goes || (m.waited > 0.0f && (m.short_of || at_door(i)))) waiters_[SideIndex(army_.team[i])].push_back({ i, tc_feet_of(i), goes });
    }
    if (tc_is_up(me_)) {
        waiters_[SideIndex(tc_team_of(me_))].push_back({ me_, tc_feet_of(me_), player_.vel.x * player_.vel.x + player_.vel.z * player_.vel.z > 3.5f * 3.5f });
    }
    for (size_t side = 0u; side < waiters_.size(); ++side) for (const TcWaiter& w : waiters_[side]) {
        if (w.goes || w.who == me_) continue;
        TcMind& m = minds_[w.who];
        if (together(w.who) && !m.short_of) continue; // they give each other a sign
        float company = 0.0f;
        for (const TcWaiter& o : waiters_[side]) {
            if (o.who == w.who || std::fabs(o.at.y - w.at.y) > 3.0f || flat_distance(o.at, w.at) > kCompany) continue;
            company += o.goes ? 2.0f : 1.0f;
        }
        // The more have just died there, the more of them it takes
        const size_t goal = static_cast<size_t>(std::max<int16_t>(0, tc_[w.who].place_goal));
        const float toll = m.short_of ? m.toll : goal < toll_[side].size() ? toll_[side][goal] : 0.0f;
        const float nerve = tc_nerve(w.who);
        const float need = clamp_val(toll, 3.0f, 45.0f) * std::pow(1.0f - nerve, 1.3f) * (tc_covers_others(w.who) ? 2.0f : 1.0f);
        const float rate = company >= need ? 1.2f : (m.waited > lerp(30.0f, 4.5f, nerve) ? 0.4f : 0.0f);
        uint64_t& rng = army_.rng_state[w.who];
        if (rate <= 0.0f || next_f01(rng) >= 1.0f - std::exp(-rate * dt)) continue;
        const uint32_t from = together(w.who) ? w.who & ~3u : w.who, to = together(w.who) ? std::min(n, from + 4u) : w.who + 1u;
        const float go = 11.0f + 6.0f * next_f01(rng);
        for (uint32_t k = from; k < to; ++k) {
            if (k != w.who && (army_.alive[k] == 0u || !minds_[k].short_of)) continue;
            minds_[k].go_s = go;
            minds_[k].waited = 0.0f;
        }
    }
}

namespace {
constexpr float kMourned = 15.0f; // s until the ground where somebody fell does not scare anybody any more
constexpr float kKnown = 90.0f;   // s for which people keep in mind that one gets shot there

int32_t grave_cell(const Vec3& at, int32_t dx = 0, int32_t dz = 0) {
    const int32_t x = static_cast<int32_t>(std::floor(at.x * 0.25f)) + dx, z = static_cast<int32_t>(std::floor(at.z * 0.25f)) + dz;
    const int32_t y = static_cast<int32_t>(std::floor(at.y * (1.0f / 3.0f)));
    return ((x + 512) & 1023) | (((z + 512) & 1023) << 10) | (((y + 64) & 255) << 20);
}

uint32_t grave_slot(int32_t cell) { return (static_cast<uint32_t>(cell) * 2654435761u) >> 19u; }
} // namespace

// Somebody of that side has gone down here. Their comrades have seen it, or see them lie there.
void WarSimulation::Impl::tc_bury(uint8_t team, const Vec3& at, const TcHarm& h) {
    std::vector<TcGrave>& graves = graves_[SideIndex(team)];
    const bool shot = (h.arm.kind == TcArmKind::Gun || h.arm.kind == TcArmKind::Sidearm) && tc_is_up(h.by) && tc_team_of(h.by) != team;
    const Vec3 by = shot ? tc_feet_of(h.by) : Vec3{};
    if (graves.size() != kGraves) graves.assign(kGraves, {});
    const int32_t cell = grave_cell(at);
    const uint32_t first = grave_slot(cell);
    TcGrave* free = nullptr;
    for (uint32_t k = 0u; k < 4u; ++k) {
        TcGrave& g = graves[(first + k) & (kGraves - 1u)];
        const float left = g.toll * std::exp(std::min(0.0f, g.when - time_sec_) * (1.0f / kMourned));
        const float known = g.known * std::exp(std::min(0.0f, g.when - time_sec_) * (1.0f / kKnown));
        if (g.cell == cell) {
            g.toll = left + 1.0f;
            g.known = known + 1.0f;
            g.when = time_sec_;
            if (shot || left < 0.05f) { g.by = by; g.shot = shot; }
            return;
        }
        if (free == nullptr && (tc_flags() ? known : left) < 0.05f) free = &g; // only parties ask for what was long ago
    }
    if (free != nullptr) *free = { cell, 1.0f, 1.0f, time_sec_, by, shot };
}

// How many of them have just gone down here, or within a few steps; or over the last minutes.
float WarSimulation::Impl::tc_toll_at(uint8_t team, const Vec3& at, bool long_ago) const {
    const std::vector<TcGrave>& graves = graves_[SideIndex(team)];
    if (graves.size() != kGraves) return 0.0f;
    float sum = 0.0f;
    for (int32_t dz = -1; dz <= 1; ++dz) for (int32_t dx = -1; dx <= 1; ++dx) {
        const int32_t cell = grave_cell(at, dx, dz);
        const uint32_t first = grave_slot(cell);
        for (uint32_t k = 0u; k < 4u; ++k) {
            const TcGrave& g = graves[(first + k) & (kGraves - 1u)];
            if (g.cell != cell) continue;
            sum += (long_ago ? g.known : g.toll) * std::exp(std::min(0.0f, g.when - time_sec_) * (1.0f / (long_ago ? kKnown : kMourned)));
            break;
        }
    }
    return sum;
}

// From where they have been shot down around here over the last minutes: adds those places to the list, each of them once.
uint32_t WarSimulation::Impl::tc_shot_from(uint8_t team, const Vec3& at, Vec3* list, uint32_t n, uint32_t most) const {
    const std::vector<TcGrave>& graves = graves_[SideIndex(team)];
    if (graves.size() != kGraves) return n;
    for (int32_t dz = -1; dz <= 1; ++dz) for (int32_t dx = -1; dx <= 1; ++dx) {
        const int32_t cell = grave_cell(at, dx, dz);
        const uint32_t first = grave_slot(cell);
        for (uint32_t k = 0u; k < 4u && n < most; ++k) {
            const TcGrave& g = graves[(first + k) & (kGraves - 1u)];
            if (g.cell != cell) continue;
            const bool lately = g.shot && time_sec_ - g.when < kKnown;
            if (lately && std::none_of(list, list + n, [&](const Vec3& o) { return distance_sq(o, g.by) < 6.0f * 6.0f; })) list[n++] = g.by;
            break;
        }
    }
    return n;
}

// What the road ahead of soldier i looks like.
WarSimulation::Impl::TcPeril WarSimulation::Impl::tc_peril(uint32_t i, int32_t gf) const {
    constexpr float kAhead = 38.0f; // m of it
    TcPeril p;
    uint32_t node = army_.nav_node[i];
    if (node >= nav_.num_nodes()) return p;
    std::array<float, 16> toll{}, way{};
    std::array<Vec3, 16> at{};
    uint32_t n = 0u;
    Vec3 from{ nav_.node_x[node], nav_.node_y[node], nav_.node_z[node] };
    float gone = 0.0f;
    int32_t last = INT32_MIN;
    for (uint32_t step = 0u; step < 96u && n < toll.size() && gone < kAhead; ++step) {
        if (const int32_t cell = grave_cell(from); cell != last) {
            last = cell;
            toll[n] = tc_toll_at(army_.team[i], from) * (1.0f / 3.0f); // three cells in a row see the same one
            way[n] = gone;
            at[n] = from;
            p.toll += toll[n++];
        }
        node = goal_fields_.Next(nav_, gf, army_.route_variant[i], node);
        if (node >= nav_.num_nodes()) break;
        const Vec3 to{ nav_.node_x[node], nav_.node_y[node], nav_.node_z[node] };
        gone += length(to - from);
        from = to;
    }
    float sum = 0.0f, most = 0.0f;
    for (uint32_t k = 0u; k < n; ++k) {
        sum += toll[k];
        if (p.way > 1e8f && toll[k] > 0.0f && sum >= 0.2f * p.toll) p.way = way[k];
        if (toll[k] > most) {
            most = toll[k];
            p.at = at[k];
        }
    }
    if (most <= 0.0f) return p;
    // Where the last one there was shot from
    const std::vector<TcGrave>& graves = graves_[SideIndex(army_.team[i])];
    float last_one = -1e9f;
    for (int32_t dz = -1; dz <= 1; ++dz) for (int32_t dx = -1; dx <= 1; ++dx) {
        const int32_t cell = grave_cell(p.at, dx, dz);
        const uint32_t first = grave_slot(cell);
        for (uint32_t k = 0u; k < 4u; ++k) {
            const TcGrave& g = graves[(first + k) & (kGraves - 1u)];
            if (g.cell != cell) continue;
            if (g.shot && g.when > last_one) {
                last_one = g.when;
                p.by = g.by;
                p.shot = true;
            }
            break;
        }
    }
    return p;
}

// Somebody has been shot down: they will remember where, and are not pleased.
void WarSimulation::Impl::tc_remember(uint32_t who, uint32_t by, const Vec3& at) {
    if (who < minds_.size() && who < bots()) {
        TcMind& m = minds_[who];
        const bool again = std::any_of(m.fell.begin(), m.fell.end(), [&](const TcMind::Fell& f) { return time_sec_ - f.when < 150.0f && distance_sq(f.at, at) < 12.0f * 12.0f; });
        const SquadState sq = tc_orders(who);
        const int16_t goal = m.goal >= 0 ? m.goal : static_cast<int16_t>(IsRushMode(match_config_.mode) ? sq.target_mcom_idx : static_cast<int32_t>(sq.target_cp_idx));
        m.fell[m.falls++ & 3u] = { at, time_sec_, by, goal };
        m.heat = std::min(1.0f, m.heat + (again ? 0.4f : 0.22f));
        m.stint_s *= 0.8f; // it does not work out: they will not go on with it for ever
    }
    if (by < minds_.size() && by < bots() && by != who) minds_[by].heat = std::max(0.0f, minds_[by].heat - 0.2f);
}

// Nobody dies by the knife without a sound. Comrades close by hear it. Some drop everything and turn round, the others carry on.
void WarSimulation::Impl::tc_cries_out(uint32_t who, uint32_t by) {
    constexpr float kHeard = 11.0f, kClose = 6.0f; // m. Up to there nobody can miss it
    const Vec3 at = tc_feet_of(who), from = tc_feet_of(by);
    const uint8_t team = tc_team_of(who);
    for (uint32_t i = 0u; i < bots(); ++i) {
        if (i == who || army_.alive[i] == 0u || army_.team[i] != team || tc_[i].scene >= 0 || i >= minds_.size()) continue;
        const Vec3 p = tc_feet_of(i);
        const float d = flat_distance(p, at);
        if (d > kHeard || std::fabs(p.y - at.y) > 3.0f) continue;
        if (next_f01(army_.rng_state[i]) < 0.8f * saturate((d - kClose) / (kHeard - kClose)) || !tc_heeds(i, by)) continue;
        tc_pricks_up(i, from, true);
        // By the time they have turned round, half of them only see a comrade next to a body
        if (tc_disguised(by) && next_f01(army_.rng_state[i]) < 0.5f && can_see(p + Vec3{ 0.0f, 1.5f, 0.0f }, from + Vec3{ 0.0f, 1.2f, 0.0f })) tc_blow_cover(by, i, TcBlown::Heard);
    }
}

// Is it known that people die there?
bool WarSimulation::Impl::tc_feared(int32_t goal) const {
    return goal >= 0 && static_cast<size_t>(goal) < loud_.size() && loud_[static_cast<size_t>(goal)] > 2.0f + 0.01f * static_cast<float>(tc_size());
}

// Somebody has gone down here: others hear that there is a fight.
void WarSimulation::Impl::tc_grows_loud(const Vec3& at, uint8_t team) {
    const std::vector<uint32_t>& goals = goal_fields_.Goals();
    for (size_t g = 0u; g < loud_.size() && g < goals.size(); ++g) {
        const uint32_t node = goals[g];
        const float d = std::hypot(nav_.node_x[node] - at.x, nav_.node_z[node] - at.z);
        if (d < 60.0f) loud_[g] += 1.0f - d * (1.0f / 60.0f);
        std::vector<float>& toll = toll_[SideIndex(team)];
        if (d < 45.0f && g < toll.size() && std::fabs(nav_.node_y[node] - at.y) < 6.0f) toll[g] += 1.0f;
    }
}

// What they take along for it: whoever slips around the back wants a silencer, and a real team has somebody with smoke.
void WarSimulation::Impl::tc_fit_out(uint32_t i, uint64_t taste) {
    if (i >= minds_.size()) return;
    BotGear& gear = army_.gear[i];
    const KitId kit = static_cast<KitId>(std::min<uint8_t>(army_.kit_id[i], 4u));
    const auto hushed = [](const BotGear& g) {
        return g.barrel == static_cast<uint8_t>(BarrelAttachment::Suppressor) || g.underbarrel == static_cast<uint8_t>(UnderbarrelAttachment::Suppressor);
    };
    if (minds_[i].aim == TcAim::Sneak && kit == KitId::Assault && (taste & 2u) != 0u) gear.gadget1 = static_cast<uint8_t>(KitGadgetId::M320Smoke);
    // Those who go around together have somebody with smoke among them, or two
    if (TcParty* const p = tc_party_of(i); p != nullptr && kit == KitId::Assault && p->smoke < 3u) {
        gear.gadget1 = static_cast<uint8_t>(KitGadgetId::M320Smoke);
        ++p->smoke;
    } else if (p != nullptr && kit == KitId::Sniper && p->beacons < 2u) { // and somebody who sees to it that the others can follow
        gear.gadget2 = static_cast<uint8_t>(KitGadgetId::RadioBeacon);
        ++p->beacons;
    }
    if (minds_[i].aim == TcAim::Sneak && !hushed(gear)) {
        for (uint64_t k = 1u; k < 24u; ++k) {
            const BotGear other = PickBotGear(kit, army_.team[i], taste + k * 0x9E3779B97F4A7C15ull);
            if (!hushed(other)) continue;
            gear.gun = other.gun;
            gear.optic = other.optic;
            gear.barrel = other.barrel;
            gear.underbarrel = other.underbarrel;
            break;
        }
    }
    if (crews_[i >> 2u].good && kit == KitId::Assault && !tc_alone(i) && !IsDeathmatchMode(match_config_.mode)) {
        bool first = true;
        for (uint32_t k = i & ~3u; k < i; ++k) if (army_.kit_id[k] == static_cast<uint8_t>(KitId::Assault)) first = false;
        if (first) gear.gadget1 = static_cast<uint8_t>(KitGadgetId::M320Smoke);
    }
    if (!wheels_.empty()) tc_wheels_gear(i);
}

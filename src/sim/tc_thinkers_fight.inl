// AI players with a gun (tc_thinkers.h). Their body is a whole soldier: it shoots, takes cover, reloads, spots, brings people back and arms
// stations by itself, like every bot. Their head says where to and what for; as long as it says nothing, the body fights along with its squad.
// The squad of a leader is sent about in the same way. Member functions of WarSimulation::Impl, included at the end of war_simulation.cpp
// after tc_thinkers_play.inl.

namespace {

constexpr float kFightsFor = 45.0f, kHoldsFor = 60.0f; // s, unless they say otherwise
constexpr float kRests = 45.0f;       // s they stay where they were sent when nothing comes after it
constexpr float kBackAgain = 40.0f;   // s they wait for somebody who has gone down
constexpr float kThrowsNear = 7.0f, kThrowsFar = 27.0f, kSmokeNear = 8.0f, kSmokeFar = 55.0f; // m
constexpr float kStuck = 4.0f;        // s without getting anywhere: some other way

} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// What is fought about: flags, or stations in Rush. As a number of TcMind::goal, below 0 for none
// ---------------------------------------------------------------------------------------------------------------------

// The one that place belongs to
int16_t WarSimulation::Impl::tc_goal_at(uint32_t place) const {
    if (place >= map_words_.Places().size()) return -1;
    const MapWords::Flag& f = map_words_.Flags()[map_words_.Places()[place].flag];
    if (f.base || f.code.empty()) return -1;
    if (IsRushMode(match_config_.mode)) {
        for (uint32_t m = 0u; m < rush_mcom_count_; ++m) if (tc_station_stands(m) && f.code[0] == static_cast<char>('A' + rush_mcoms_[m].state.index)) return static_cast<int16_t>(m);
        return -1;
    }
    for (size_t c = 0u; c < std::min(cps_.size(), cp_words_.size()); ++c) if (cp_words_[c] == f.code && !cps_[c].def.unable_to_change_team) return static_cast<int16_t>(c);
    return -1;
}

// The closest one. With a side: of those it does not hold yet
int16_t WarSimulation::Impl::tc_goal_near(const Vec3& at, uint8_t team) const {
    int16_t pick = -1;
    float best = 1e9f;
    const auto look = [&](size_t goal, const Vec3& p) {
        const float d = distance(at, p);
        if (d < best) { best = d; pick = static_cast<int16_t>(goal); }
    };
    if (IsRushMode(match_config_.mode)) {
        for (uint32_t m = 0u; m < rush_mcom_count_; ++m) if (tc_station_stands(m)) look(m, rush_mcoms_[m].state.pos);
    } else {
        for (size_t c = 0u; c < cps_.size(); ++c) if (!cps_[c].def.unable_to_change_team && (team == 0u || cps_[c].owner_team != static_cast<int32_t>(team))) look(c, cps_[c].def.pos);
    }
    return pick;
}

Vec3 WarSimulation::Impl::tc_goal_pos(int16_t goal) const {
    if (goal < 0) return {};
    const size_t g = static_cast<size_t>(goal);
    if (IsRushMode(match_config_.mode)) return g < rush_mcom_count_ ? rush_mcoms_[g].state.pos : Vec3{};
    return g < cps_.size() ? tc_goal_of(cps_[g]) : Vec3{};
}

std::string WarSimulation::Impl::tc_goal_name(int16_t goal) const {
    if (goal < 0) return "?";
    const size_t g = static_cast<size_t>(goal);
    if (IsRushMode(match_config_.mode)) return g < rush_mcom_count_ ? std::string(1u, static_cast<char>('A' + rush_mcoms_[g].state.index)) : "?";
    return g < cp_words_.size() ? cp_words_[g] : "?";
}

// What there is to do about it for a side: nothing any more, take it, or look after it
WarSimulation::Impl::GoalState WarSimulation::Impl::tc_goal_state(int16_t goal, uint8_t team) const {
    const size_t g = static_cast<size_t>(std::max<int16_t>(goal, 0));
    if (IsRushMode(match_config_.mode)) {
        if (goal < 0 || g >= rush_mcom_count_ || !tc_station_stands(g)) return GoalState::Gone;
        return team == 1u && rush_mcoms_[g].state.state != 1u ? GoalState::Theirs : GoalState::Ours; // an armed one wants to be looked after, too
    }
    if (goal < 0 || g >= cps_.size()) return GoalState::Gone;
    return cps_[g].owner_team == static_cast<int32_t>(team) ? GoalState::Ours : GoalState::Theirs;
}

namespace {
} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// Sending somebody somewhere
// ---------------------------------------------------------------------------------------------------------------------

// For a flag or a station. How that is done the body knows itself
void WarSimulation::Impl::tc_sends_for(uint32_t i, TcAim aim, int16_t goal) {
    TcSoldier& b = tc_[i];
    TcMind& m = minds_[i];
    const bool anew = !b.led || b.walks_to != UINT32_MAX || m.aim != aim || m.goal != goal;
    b.led = true;
    b.walks_to = UINT32_MAX;
    m.think = false;
    army_.squad_ordered[i] = 0u;
    if (!anew) return;
    m.aim = aim;
    m.goal = goal;
    m.until = 1e9f;
    m.since = m.waited = m.go_s = 0.0f;
    m.party = 0u;
    m.short_of = m.done = m.torn = false;
    army_.wp_count[i] = army_.wp_index[i] = 0u;
    army_.hold_spot[i] = 0xFFu;
    tc_leave_place(i);
    if (army_.nav_node[i] < nav_.num_nodes()) army_.route_variant[i] = tc_pick_road(i, army_.nav_node[i], army_.rng_state[i]);
}

// To some other place. True: they are there, and stay
bool WarSimulation::Impl::tc_sends_to(Thinker& t, uint32_t i, uint32_t node, float close, bool may_run) {
    if (node >= nav_.num_nodes()) return false;
    TcSpy& s = tc_walk_of(t, i);
    TcSoldier& b = tc_[i];
    TcMind& m = minds_[i];
    const bool there = tc_thinker_goes(t, s, node, may_run, close), last = there || s.node == node;
    b.led = true;
    b.walks_to = there ? node : s.node;
    b.walks_close = there ? close + 0.5f : (last ? std::max(0.5f, close - 0.5f) : 0.0f); // up to it, not just to where it begins to count
    if (!may_run) b.easy = std::max(b.easy, 0.3f);
    m.think = false;
    m.party = 0u;
    army_.squad_ordered[i] = 0u;
    if (m.aim == TcAim::Sneak || m.goal < 0) { // the plans the commander has for all eight of them are not theirs for now
        m.aim = TcAim::Orders;
        m.goal = tc_goal_near(tc_feet_of(i), 0u);
    }
    return there;
}

// They think for themselves again
void WarSimulation::Impl::tc_lets_off(uint32_t i) {
    if (i >= tc_.size() || i >= minds_.size() || !tc_[i].led) return;
    tc_[i].led = false;
    tc_[i].walks_to = UINT32_MAX;
    army_.wp_count[i] = army_.wp_index[i] = 0u;
    army_.hold_spot[i] = 0xFFu;
    minds_[i].think = true;
}

// The way of one of the four in the squad of that AI player
TcSpy& WarSimulation::Impl::tc_walk_of(Thinker& t, uint32_t i) {
    TcSpy& s = t.walks[i & 3u];
    if (s.who != i) {
        s = TcSpy{};
        s.who = i;
    }
    return s;
}

// In the middle of something: a fight, somebody who needs help, a station
bool WarSimulation::Impl::tc_hands_full(uint32_t i) const {
    const TcSoldier& b = tc_[i];
    return army_.own_sight_age[i] < 2.5f || b.since_hurt < 2.0f || b.patient != kTcNobody || b.client != kTcNobody || b.crate >= 0 || b.task.t >= 0.0f || b.scene >= 0 || b.helped != 0u;
}

// Whether they are held up on their way. True once each time that has gone on for too long: the next way leads around that spot
bool WarSimulation::Impl::tc_held_up(TcSpy& s, float dt) {
    const uint32_t i = s.who;
    const TcSoldier& b = tc_[i];
    const Vec3 at = tc_feet_of(i);
    s.avoid_s = std::max(0.0f, s.avoid_s - dt);
    s.plan_s -= dt;
    const bool walks = b.led && b.walks_to < nav_.num_nodes() && s.does == TcSpyDoes::Walks;
    if (!walks || tc_hands_full(i) || flat_distance(at, s.anchor) > 1.5f) {
        s.anchor = at;
        s.held_s = 0.0f;
        return false;
    }
    if ((s.held_s += dt) < kStuck) return false;
    s.held_s = 0.0f;
    s.avoid = s.node;
    s.avoid_s = 30.0f;
    s.road_n = 0u;
    return true;
}

// An engineer and a vehicle of their own side: the one that whoever has asked sits in, or the closest one around there that needs it
WarSimulation::Impl::ThinkerStep WarSimulation::Impl::tc_thinker_mends(Thinker& t, const Vec3& around, float dt, std::string& why, const std::function<bool(uint32_t, float)>& goes) {
    using Step = ThinkerStep;
    constexpr float kLooksAround = 90.0f, kMendsFor = 180.0f;
    const uint32_t i = t.who;
    const TcSoldier& b = tc_[i];
    const Vec3 at = tc_feet_of(i);
    const auto fails = [&](const char* text) { why = text; return Step::Failed; };
    const auto gone = [&](uint32_t vi) { return vehicles_[vi].is_wreck || vehicles_[vi].hp <= 0.0f || vehicles_[vi].dying_s > 0.0f; };
    const auto ours = [&](uint32_t vi) { const uint8_t side = tc_wheel_side(vi); return (side != 0u ? side : vehicles_[vi].team) == army_.team[i]; };
    const auto whole = [&](uint32_t vi) { return vehicles_[vi].hp >= 0.985f * vehicles_[vi].max_hp; };
    if (t.wheel >= wheels_.size()) {
        const uint32_t theirs = t.goal_who != kTcNobody ? tc_wheel_of(t.goal_who) : kNoWheel;
        float least = kLooksAround;
        if (theirs < wheels_.size() && ours(theirs)) t.wheel = theirs;
        for (uint32_t vi = 0u; vi < wheels_.size() && theirs >= wheels_.size(); ++vi) {
            if (gone(vi) || !ours(vi) || whole(vi) || !vehicles_[vi].grounded) continue;
            if (const float d = flat_distance(wheels_[vi].box.at, around); d < least) { least = d; t.wheel = vi; }
        }
        if (t.wheel >= wheels_.size()) return fails("nothing of yours around there needs repairs");
    }
    const uint32_t vi = t.wheel;
    if (gone(vi)) return fails("too late, it is a wreck");
    if (whole(vi)) return Step::Done;
    if (i < mends_.size() && mends_[i] == vi) return Step::On; // at it
    const TcWheel& w = wheels_[vi];
    const float dx = w.box.at.x - at.x, dz = w.box.at.z - at.z;
    if (t.step_s > kMendsFor) return fails("it does not stand still long enough");
    if (std::hypot(dx, dz) > w.reach + 0.9f || std::fabs(vehicles_[vi].pos.y - at.y) > 3.0f) {
        if (t.slips_to >= nav_.num_nodes() || (sim_tick_ + i) % 30u == 0u) t.slips_to = nav_.find_nearest_node_3d(w.box.at.x, vehicles_[vi].pos.y, w.box.at.z, true);
        (void)goes(t.slips_to, 0.6f);
        t.lost_s = 0.0f;
        return Step::On;
    }
    t.slips_to = nav_.find_nearest_node_3d(at.x, at.y, at.z, true);
    (void)goes(t.slips_to, 2.5f);
    army_.look_yaw[i] = std::atan2(dx, dz);
    if (b.task.t < 0.0f && t.think_s <= 0.0f && i < mends_.size() && std::fabs(w.speed) <= 1.0f) {
        t.think_s = 0.5f;
        if (tc_begin_task(i, KitGadgetId::RepairTorch, 0xFFu, w.box.at, army_.look_yaw[i])) mends_[i] = vi;
    }
    (void)dt;
    return Step::On;
}

// An engineer and a vehicle of the others: into sight of it, the rockets their body fires by itself (tc_wheels_hunt)
WarSimulation::Impl::ThinkerStep WarSimulation::Impl::tc_thinker_hunts(Thinker& t, bool named, float dt, std::string& why, const std::function<bool(uint32_t, float)>& goes) {
    using Step = ThinkerStep;
    constexpr float kFar = 260.0f, kFires = 115.0f, kForgets = 12.0f, kHuntsFor = 150.0f;
    const uint32_t i = t.who;
    const TcSoldier& b = tc_[i];
    const uint8_t team = army_.team[i];
    const Vec3 at = tc_feet_of(i), eye = at + Vec3{ 0.0f, kTcEyeAt[0], 0.0f };
    const auto fails = [&](const char* text) { why = text; return Step::Failed; };
    const auto theirs = [&](uint32_t vi) {
        const uint8_t side = tc_wheel_side(vi);
        return side != 0u && side != team && !vehicles_[vi].is_wreck && vehicles_[vi].hp > 0.0f && vehicles_[vi].dying_s <= 0.0f && (!is_aircraft_kind(vehicles_[vi].kind) || vehicles_[vi].grounded);
    };
    const auto known = [&](uint32_t vi) { // they see it, or somebody has it on the map
        return (team == 1u ? vehicles_[vi].spotted_by_t1_timer : vehicles_[vi].spotted_by_t2_timer) > 0.0f || can_see(eye, wheels_[vi].box.at);
    };
    if (t.wheel < wheels_.size() && !theirs(t.wheel)) return Step::Done; // that was that
    if (t.wheel >= wheels_.size()) {
        if ((sim_tick_ + i) % 10u == 0u || t.step_s <= dt * 1.5f) {
            float least = kFar;
            const Vec3 around = named ? t.goal_at : at;
            for (uint32_t vi = 0u; vi < wheels_.size(); ++vi) {
                if (!theirs(vi) || !known(vi)) continue;
                if (const float d = flat_distance(wheels_[vi].box.at, around); d < least) { least = d; t.wheel = vi; }
            }
        }
        if (t.wheel < wheels_.size()) return Step::On;
        if (!named) return t.step_s > 3.0f ? fails("no vehicle of theirs in view, and none on the map. Say where: use rocket at B7") : Step::On;
        return goes(t.spot, 4.0f) && (t.there_s += dt) > 10.0f ? fails("no vehicle of theirs there") : Step::On;
    }
    if (b.launcher_rounds == 0u) return fails("no rockets left. Ammunition would help");
    if (t.step_s > kHuntsFor) return fails("it got away");
    const Vec3 to = wheels_[t.wheel].box.at;
    const bool sees = can_see(eye, to);
    if ((t.lost_s = known(t.wheel) ? 0.0f : t.lost_s + dt) > kForgets) return fails("lost it");
    if (!sees || distance(to, eye) > kFires) {
        if (t.slips_to >= nav_.num_nodes() || (sim_tick_ + i) % 60u == 0u) t.slips_to = nav_.find_nearest_node_3d(to.x, vehicles_[t.wheel].pos.y, to.z, true);
        (void)goes(t.slips_to, 25.0f);
        t.leg = 0u;
        return Step::On;
    }
    if (std::exchange(t.leg, uint8_t{ 1u }) == 0u) t.slips_to = nav_.find_nearest_node_3d(at.x, at.y, at.z, true);
    (void)goes(t.slips_to, 2.5f);
    army_.look_yaw[i] = std::atan2(to.x - at.x, to.z - at.z);
    return Step::On;
}

// ---------------------------------------------------------------------------------------------------------------------
// One step after the other
// ---------------------------------------------------------------------------------------------------------------------

// Every tick while they are up
void WarSimulation::Impl::tc_thinker_fights(Thinker& t, float dt) {
    const uint32_t i = t.who;
    const TcSoldier& b = tc_[i];
    TcSpy& s = tc_walk_of(t, i);
    if (tc_held_up(s, dt)) ++t.held;
    t.think_s = std::max(0.0f, t.think_s - dt);
    if (b.scene >= 0 || b.helped != 0u || army_.in_vehicle_cabin[i] != 0u) return;
    if (t.at >= t.wishes.size()) { // nothing of their own: still there for a while, and then with the others
        t.rests_s -= dt;
        if (t.rests_s <= 0.0f) tc_lets_off(i);
        return;
    }
    if (!t.begun) {
        t.begun = true;
        t.step_s = t.there_s = t.lost_s = t.think_s = 0.0f;
        t.leg = t.held = 0u;
        t.prey = kTcNobody;
        t.goal = -1;
        t.spot = t.slips_to = UINT32_MAX;
        t.goal_known = t.laying = false;
        t.tries = 0u;
        t.wheel = kNoWheel;
        t.ride = {};
        s.road_n = 0u;
    }
    t.step_s += dt;
    t.list_s += dt;
    std::string why;
    const bool shut = t.held >= kThinkerTries;
    const ThinkerStep step = shut ? ThinkerStep::Failed : tc_thinker_fight(t, dt, why);
    if (step == ThinkerStep::On) return;
    const WishDo did = t.wishes[t.at].does;
    tc_thinker_next(t, step == ThinkerStep::Done, shut ? "no way through" : why);
    if (t.at < t.wishes.size()) return;
    const bool stays = step == ThinkerStep::Done && (did == WishDo::Go || did == WishDo::Walk || did == WishDo::Look || did == WishDo::Throw || did == WishDo::Ride || did == WishDo::Use);
    t.rests_s = stays ? kRests : 0.0f;
}

WarSimulation::Impl::ThinkerStep WarSimulation::Impl::tc_thinker_fight(Thinker& t, float dt, std::string& why) {
    using Step = ThinkerStep;
    const Wish& w = t.wishes[t.at];
    const uint32_t i = t.who, nodes = nav_.num_nodes();
    const auto goes = [&](uint32_t node, float close) { return tc_sends_to(t, i, node, close, w.does != WishDo::Walk); };
    if (w.does == WishDo::Lights) return tc_thinker_switches(t, dt, why, [&](uint32_t node) { return goes(node, 1.0f); });
    if (w.does == WishDo::Ride) return tc_thinker_rides(t, w.at, w.what == "UP" ? 1 : (w.what == "DOWN" ? -1 : 0), dt, why, goes);
    TcSoldier& b = tc_[i];
    uint64_t& rng = army_.rng_state[i];
    const uint8_t team = army_.team[i];
    const Vec3 at = tc_feet_of(i), eye = at + Vec3{ 0.0f, kTcEyeAt[tc_stance_of(i)], 0.0f };
    const float now = match_.time_s;
    const bool last = t.at + 1u >= t.wishes.size();
    const auto fails = [&](std::string text) { why = std::move(text); return Step::Failed; };
    const auto node_at = [&](const Vec3& p) { return nav_.find_nearest_node_3d(p.x, p.y, p.z, true); };
    const bool first = t.step_s <= dt * 1.5f, looks = first || (sim_tick_ + i) % 20u == 0u; // people move: looked up three times a second
    const bool anybody = w.at.empty() || w.at == "ANY" || w.at == "AROUND", here = w.at == "HERE" || w.at == "ME";
    if (!anybody && (first || (looks && !here))) {
        const ThinkerGoal g = tc_thinker_finds(t, w.at);
        t.goal_known = g.known;
        if (g.known) { t.goal_at = g.at; t.goal_who = g.who; t.goal_place = g.place; t.spot = g.node; }
        else t.goal_who = kTcNobody;
    }
    const auto comes_by = [&] { // first past the place they have named
        if (t.leg > 0u) return true;
        if (!tc_thinker_comes_by(t, w.by, w.does == WishDo::Fight ? at : (t.goal >= 0 ? tc_goal_pos(t.goal) : t.goal_at), 4.0f, dt, goes)) return false;
        t.leg = 1u;
        return true;
    };
    const auto stands = [&] { // right here
        if (t.slips_to >= nodes) t.slips_to = node_at(at);
        tc_sends_to(t, i, t.slips_to, 2.5f, true);
    };
    const auto stays = [&](float otherwise) { // so long
        t.there_s += dt;
        const float secs = w.secs > 0.0f ? w.secs : (last ? 0.0f : otherwise);
        return secs > 0.0f && t.there_s >= secs ? Step::Done : Step::On;
    };
    const auto whole_flag = [&] { // "B", not just some place near it
        if (anybody || here || !t.goal_known || t.goal_who != kTcNobody || t.goal_place >= map_words_.Places().size()) return false;
        const MapWords::Place& p = map_words_.Places()[t.goal_place];
        return p.code == map_words_.Flags()[p.flag].code && !map_words_.Flags()[p.flag].base;
    };

    switch (w.does) {
    case WishDo::Take: {
        if (t.goal < 0) t.goal = anybody ? tc_goal_near(at, team) : (t.goal_known ? tc_goal_at(t.goal_place) : int16_t{ -1 });
        if (t.goal < 0) return fails(anybody ? "there is nothing to take" : "that is no flag");
        const GoalState state = tc_goal_state(t.goal, team);
        if (IsRushMode(match_config_.mode) ? state == GoalState::Gone : state == GoalState::Ours) return Step::Done;
        if (comes_by()) tc_sends_for(i, state == GoalState::Ours ? TcAim::Guard : TcAim::Flag, t.goal);
        return Step::On;
    }
    case WishDo::Hold: {
        if (whole_flag() || t.goal >= 0) {
            if (t.goal < 0) t.goal = tc_goal_at(t.goal_place);
            const GoalState state = tc_goal_state(t.goal, team);
            if (state == GoalState::Gone) return t.there_s > 0.0f ? Step::Done : fails("it is gone");
            if (!comes_by()) return Step::On;
            tc_sends_for(i, state == GoalState::Ours ? TcAim::Guard : TcAim::Flag, t.goal); // lost: they want it back
            return flat_distance(at, tc_goal_pos(t.goal)) < 25.0f && state == GoalState::Ours ? stays(kHoldsFor) : Step::On;
        }
        if (!anybody && !here) {
            if (!t.goal_known) return fails("lost them");
            if (!comes_by() || !tc_sends_to(t, i, t.spot, 1.5f, true)) return Step::On;
        } else {
            stands();
        }
        return stays(kHoldsFor);
    }
    case WishDo::Go:
    case WishDo::Walk:
        if (anybody || !t.goal_known) return fails("lost them");
        if (!comes_by()) return Step::On;
        return tc_sends_to(t, i, t.spot, t.goal_who != kTcNobody ? 3.0f : 1.5f, w.does == WishDo::Go) ? Step::Done : Step::On;
    case WishDo::Stay:
        if (!anybody && !here && t.goal_known) {
            if (!tc_sends_to(t, i, t.spot, 1.5f, true)) return Step::On;
        } else {
            stands();
        }
        return stays(kThinkerStays);
    case WishDo::Hide:
        if (t.leg == 0u) {
            if (!anybody && !here && t.goal_known && !tc_sends_to(t, i, t.spot, 6.0f, true)) return Step::On;
            t.leg = 1u;
            t.slips_to = tc_thinker_hideout(t, at, false);
        }
        if (t.slips_to >= nodes) return fails("nowhere to hide around here");
        return tc_sends_to(t, i, t.slips_to, 1.5f, true) ? stays(kThinkerStays) : Step::On;
    case WishDo::Follow: {
        if (!anybody && t.goal_who != kTcNobody) t.prey = t.goal_who;
        if (t.prey != kTcNobody && tc_somebody(t.prey) && tc_team_of(t.prey) != team) return fails("that is an enemy, say \"fight\"");
        if (t.prey == kTcNobody || !tc_somebody(t.prey) || !tc_is_up(t.prey)) { // they will be back. Meanwhile with the others
            tc_lets_off(i);
            return (t.lost_s += dt) > kBackAgain ? fails(t.prey == kTcNobody ? "nobody to follow" : "they are down") : Step::On;
        }
        t.lost_s = 0.0f;
        const float keep = 3.5f + 0.8f * static_cast<float>(i & 3u);
        if (flat_distance(t.goal_at, at) > keep || std::fabs(t.goal_at.y - at.y) > 1.5f) {
            t.slips_to = UINT32_MAX;
            tc_sends_to(t, i, t.spot, 0.6f * keep, true);
        } else {
            stands();
        }
        return stays(0.0f);
    }
    case WishDo::Look: {
        if (first) t.spot_yaw = anybody ? wrap_angle(army_.aim_yaw[i] + 2.1f) : tc_thinker_yaw_to(t, w.at, at, army_.aim_yaw[i]);
        stands();
        if (anybody && std::fabs(wrap_angle(t.spot_yaw - army_.aim_yaw[i])) < 0.1f) t.spot_yaw = wrap_angle(t.spot_yaw + 2.1f); // once around
        army_.look_yaw[i] = t.spot_yaw;
        t.there_s += dt;
        return t.there_s >= (w.secs > 0.0f ? w.secs : (anybody ? 4.0f : 2.5f)) ? Step::Done : Step::On;
    }
    case WishDo::Fight: {
        if (!anybody && t.goal_who != kTcNobody) t.prey = t.goal_who;
        if (!anybody) { // that one: up to where they were last seen. Who is shot at first the body decides
            const ThinkerSight* const k = tc_thinker_knows(t, t.prey);
            if (t.prey != kTcNobody && (!tc_somebody(t.prey) || !tc_is_up(t.prey))) return Step::Done;
            if (k == nullptr || now - k->when > 12.0f) return fails("lost sight of them");
            if (k->now && flat_distance(k->at, at) < 30.0f) {
                stands();
                return Step::On;
            }
            t.slips_to = UINT32_MAX;
            if (looks || t.spot >= nodes) t.spot = node_at(k->at);
            if (!tc_sends_to(t, i, t.spot, 2.0f, true)) return Step::On;
            return (t.lost_s += dt) > 3.0f ? fails("lost sight of them") : Step::On;
        }
        if (!comes_by()) return Step::On;
        if (t.goal < 0) {
            const ThinkerGoal by = w.by.empty() ? ThinkerGoal{} : tc_thinker_finds(t, w.by);
            t.goal = by.known ? tc_goal_near(by.at, 0u) : tc_goal_near(at, 0u);
        }
        if (t.goal >= 0 && tc_goal_state(t.goal, team) != GoalState::Gone) tc_sends_for(i, TcAim::Fight, t.goal);
        else tc_lets_off(i); // no flags here: where it is loud, like everybody
        t.there_s += dt;
        return t.there_s >= (w.secs > 0.0f ? w.secs : kFightsFor) ? Step::Done : Step::On;
    }
    case WishDo::Throw: {
        const bool smoke = w.what == "SMOKE";
        if (t.laying) return b.task.t >= 0.0f ? Step::On : Step::Done;
        if (smoke ? !tc_has_smoke(i) : army_.grenades_left[i] == 0u) return fails(smoke ? "no smoke left" : "no grenade left");
        if (anybody || here) { // at the closest they have seen a moment ago
            const ThinkerSight* k = nullptr;
            for (const ThinkerSight& o : t.seen) if (o.foe && now - o.when < 6.0f && (k == nullptr || flat_distance(o.at, at) < flat_distance(k->at, at))) k = &o;
            if (k == nullptr) return fails("nobody to throw it at, say where");
            t.goal_at = k->at;
            t.goal_known = true;
            if (looks) t.spot = node_at(k->at);
        }
        if (!t.goal_known) return fails("lost them");
        const float d = flat_distance(t.goal_at, at), near_m = smoke ? kSmokeNear : kThrowsNear, far_m = smoke ? kSmokeFar : kThrowsFar;
        Vec3 goal = t.goal_at;
        if (d < near_m) {
            if (!smoke) return fails("too close for that");
            const float yaw = d > 1.0f ? std::atan2(goal.x - at.x, goal.z - at.z) : army_.aim_yaw[i];
            for (int k = 0; k < 8; ++k) { // past it, wherever there is room: the cloud is big enough to reach back to there
                const float a = yaw + static_cast<float>((k + 1) / 2) * ((k & 1) != 0 ? 0.25f : -0.25f) * kPi;
                goal = { at.x + near_m * std::sin(a), at.y, at.z + near_m * std::cos(a) };
                if (can_see(eye, goal + Vec3{ 0.0f, 0.8f, 0.0f })) break;
            }
        }
        const Vec3 to = goal + Vec3{ 0.0f, smoke ? 0.3f : 0.0f, 0.0f };
        const bool can = d < far_m && (!smoke || can_see(eye, goal + Vec3{ 0.0f, 0.8f, 0.0f }));
        if (can) {
            if (t.slips_to >= nodes) t.lost_s = 0.0f;
            stands();
            army_.look_yaw[i] = std::atan2(to.x - at.x, to.z - at.z);
            if (t.think_s <= 0.0f) {
                t.think_s = 0.25f;
                if (!smoke) army_.grenade_cd[i] = std::min(army_.grenade_cd[i], 0.0f); // they were told to
                t.laying = smoke ? tc_begin_task(i, KitGadgetId::M320Smoke, 0u, to, army_.look_yaw[i]) : tc_throws_at(i, to, rng);
                if (t.laying) return Step::On;
            }
            if ((t.lost_s += dt) < 1.5f) return Step::On;
        }
        // Closer, until it goes. Smoke goes from anywhere near
        t.slips_to = UINT32_MAX;
        if (tc_sends_to(t, i, t.spot, smoke ? 2.0f : near_m + 1.0f, true)) return fails("no way to get it there from here");
        return t.step_s > 60.0f ? fails("no way to get it there") : Step::On;
    }
    case WishDo::Use: { // what the kit is good for
        if (t.laying) return b.task.t >= 0.0f ? Step::On : Step::Done;
        const KitGadgetId g = GadgetCalled(w.what);
        const BotGear& gear = army_.gear[i];
        const size_t slot = gear.gadget1 == static_cast<uint8_t>(g) ? 0u : 1u;
        if (!in_kit(gear, g)) return fails("you carry nothing like that, only " + tc_thinker_carries(i) + ". Another kit comes with your next life");
        if (g == KitGadgetId::MedkitBag || g == KitGadgetId::AmmoBox) { // to somebody, or down where they are
            if (b.gadget_wait > 0.0f && t.step_s > 20.0f) return fails("none left at the moment");
            const bool to_one = !anybody && t.goal_known && t.goal_who != kTcNobody && t.goal_who != i;
            if (to_one && !tc_is_up(t.goal_who)) { // they will be back. Meanwhile with the others, who help whoever lies there
                tc_lets_off(i);
                t.step_s = 0.0f;
                return (t.lost_s += dt) > kBackAgain ? fails("they are down") : Step::On;
            }
            if (to_one && t.lost_s >= 0.0f) { // somebody has asked for it: then it does not matter that they have only just thrown one for somebody else
                t.lost_s = -1.0f;
                b.gadget_wait = std::min(b.gadget_wait, 2.0f);
            }
            if (!anybody && !here && t.goal_known && !tc_sends_to(t, i, t.spot, to_one ? 2.5f : 1.5f, true)) return Step::On;
            const Vec3 to = to_one ? tc_feet_of(t.goal_who) : at;
            stands();
            if (b.gadget_wait > 0.0f || b.task.t >= 0.0f) return Step::On;
            t.laying = tc_begin_task(i, g, 0xFFu, to, flat_distance(to, at) > 0.5f ? std::atan2(to.x - at.x, to.z - at.z) : army_.yaw[i]);
            if (t.laying) b.gadget_wait = 16.0f;
            return t.step_s > 60.0f ? fails("it did not work") : Step::On;
        }
        if (g == KitGadgetId::RepairTorch) return tc_thinker_mends(t, anybody || here ? at : t.goal_at, dt, why, goes);
        if (g == KitGadgetId::AtLauncher) return tc_thinker_hunts(t, !anybody && !here && t.goal_known, dt, why, goes);
        if (b.gadget_left[slot] == 0u) return fails("none left");
        if (!anybody && !here && t.goal_known && t.leg < 2u && !tc_sends_to(t, i, t.spot, 1.5f, true)) return Step::On;
        t.leg = 2u; // there. Where it can lie they turn to
        stands();
        if (b.task.t >= 0.0f || t.think_s > 0.0f) return Step::On;
        t.think_s = 0.3f;
        ShotHit ground;
        const float yaw = army_.yaw[i] + 0.7f * static_cast<float>(t.tries);
        if (tc_ground_ahead(at, 1.5f, yaw, g == KitGadgetId::TugsSensor ? 0.9f : 0.5f, ground) && tc_begin_task(i, g, static_cast<uint8_t>(slot), ground.pos, yaw)) {
            army_.look_yaw[i] = yaw;
            t.laying = true;
            return Step::On;
        }
        return ++t.tries > 9 ? fails("there is no room for it here") : Step::On;
    }
    case WishDo::Revive: {
        if (!in_kit(army_.gear[i], KitGadgetId::Defibrillator)) return fails("no paddles: only the kits assault and medic have them");
        const Vec3 around = !w.by.empty() ? tc_thinker_finds(t, w.by).at : at;
        const auto helps = [&](uint32_t who) { return who != i && tc_somebody(who) && tc_team_of(who) == team && tc_can_be_revived(who); };
        if (t.prey != kTcNobody && tc_somebody(t.prey) && tc_is_up(t.prey)) return Step::Done;
        if (t.prey == kTcNobody || !helps(t.prey)) {
            if (t.prey != kTcNobody && !anybody) return fails("too late");
            t.prey = kTcNobody;
            if (!anybody && t.goal_known && t.goal_who != kTcNobody && helps(t.goal_who)) t.prey = t.goal_who;
            float best = 45.0f;
            for (uint32_t k = 0u; anybody && k <= army_.active_count; ++k) {
                const uint32_t who = tc_nth(k);
                if (!helps(who)) continue;
                const Vec3 p = tc_feet_of(who);
                const uint32_t medic = tc_of(who).medic;
                const float d = flat_distance(p, around) + 4.0f * std::fabs(p.y - around.y) + (medic != kTcNobody && medic != i ? 15.0f : 0.0f) - (tc_same_squad(who, i) ? 15.0f : 0.0f);
                if (d < best) { best = d; t.prey = who; }
            }
            if (t.prey == kTcNobody) return fails(anybody ? "nobody lies around here who could be helped" : "they are not down, or it is too late");
            t.think_s = 0.0f;
        }
        if (b.patient == t.prey) return Step::On; // the body has them
        const Vec3 p = tc_feet_of(t.prey);
        if (flat_distance(p, at) > 5.0f || std::fabs(p.y - at.y) > 2.5f) {
            if (looks || t.slips_to >= nodes) t.slips_to = node_at(p);
            tc_sends_to(t, i, t.slips_to, 3.0f, true);
            return Step::On;
        }
        if (b.patient == kTcNobody && t.think_s <= 0.0f) {
            t.think_s = 4.0f;
            b.patient = t.prey;
            b.rescue_s = b.at_patient = 0.0f;
            tc_of(t.prey).medic = i;
        }
        return t.step_s > 40.0f ? fails("no way to get to them") : Step::On;
    }
    case WishDo::Spot: return Step::Done; // whoever they see gets called out anyway
    case WishDo::Plant: return fails("say \"take\": the charge is part of it");
    default: return fails("that is not for somebody with a gun");
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// The squad
// ---------------------------------------------------------------------------------------------------------------------

// Everybody in the squad of a leader who goes where they say
template <typename Fn>
void WarSimulation::Impl::tc_thinker_men(const Thinker& t, Fn&& each) {
    if (t.who >= bots()) return;
    for (uint32_t i = t.who & ~3u; i < std::min(bots(), (t.who & ~3u) + 4u); ++i) if (i != t.who && !tc_alone(i) && tc_same_squad(i, t.who) && tc_thinker(i) == nullptr && tc_stabber(i) == nullptr) each(i);
}

void WarSimulation::Impl::tc_squad_off(Thinker& t) {
    t.leads_on = false;
    tc_thinker_men(t, [&](uint32_t i) { tc_lets_off(i); });
}

// A leader has told their squad to do something
void WarSimulation::Impl::tc_thinker_leads(Thinker& t, float dt) {
    Wish& w = t.squad;
    const uint8_t team = t.card.team;
    const uint32_t nodes = nav_.num_nodes();
    t.leads_s += dt;
    const auto over = [&](bool worked, const std::string& why) {
        tc_thinker_hears(t, ThinkerWords::kDone, (worked ? "done: " : "FAILED: ") + WishText(w) + (why.empty() ? "" : " (" + why + ")"), "squad");
        if (worked && (w.does == WishDo::Go || w.does == WishDo::Walk)) w.does = WishDo::Hold; // and stay there
        else tc_squad_off(t);
    };
    const bool me = w.at == "ME" || w.at == "LEADER" || (w.does == WishDo::Follow && w.at.empty());
    const ThinkerGoal g = me ? tc_thinker_finds(t, "ME") : (w.at.empty() || w.at == "ANY" ? ThinkerGoal{} : tc_thinker_finds(t, w.at));
    const ThinkerGoal by = w.by.empty() ? ThinkerGoal{} : tc_thinker_finds(t, w.by);
    const bool named = !w.at.empty() && w.at != "ANY" && !me;
    if (named && !g.known) return over(false, "lost them");
    const bool place = w.does == WishDo::Go || w.does == WishDo::Walk || (w.does == WishDo::Hold && (g.who != kTcNobody || g.place >= map_words_.Places().size() || map_words_.Places()[g.place].code != map_words_.Flags()[map_words_.Places()[g.place].flag].code));
    int16_t goal = -1;
    GoalState state = GoalState::Gone;
    if (w.does == WishDo::Take || w.does == WishDo::Fight || (w.does == WishDo::Hold && !place)) {
        if (t.goal_squad < 0) t.goal_squad = named ? tc_goal_at(g.place) : tc_goal_near(by.known ? by.at : tc_feet_of(t.who), w.does == WishDo::Take ? team : uint8_t{ 0u });
        goal = t.goal_squad;
        if (goal < 0) return over(false, named ? "that is no flag" : "there is nothing to take");
        state = tc_goal_state(goal, team);
        if (w.does == WishDo::Take && (IsRushMode(match_config_.mode) ? state == GoalState::Gone : state == GoalState::Ours)) return over(true, {});
        if (state == GoalState::Gone) return over(true, "it is gone");
    }
    if (w.secs > 0.0f && t.leads_s > w.secs) return over(true, {});
    uint32_t up = 0u, there = 0u;
    tc_thinker_men(t, [&](uint32_t i) {
        TcSpy& s = tc_walk_of(t, i);
        const uint8_t bit = static_cast<uint8_t>(1u << (i & 3u));
        if (!tc_is_up(i)) { // back at the beginning when they are in again
            s.who = kTcNobody;
            t.passed &= static_cast<uint8_t>(~bit);
            return;
        }
        ++up;
        tc_held_up(s, dt);
        if (tc_[i].scene >= 0 || tc_[i].helped != 0u || army_.in_vehicle_cabin[i] != 0u) return;
        if (by.known && (t.passed & bit) == 0u) {
            if (tc_sends_to(t, i, by.node, 5.0f, true)) t.passed |= bit;
            return;
        }
        if (goal >= 0) {
            tc_sends_for(i, w.does == WishDo::Fight ? TcAim::Fight : (state == GoalState::Ours ? TcAim::Guard : TcAim::Flag), goal);
            return;
        }
        if (me && !tc_is_up(t.who)) return tc_lets_off(i);
        // Not all on the same spot
        const float a = kTwoPi * 0.25f * static_cast<float>(i & 3u), r = me ? 3.0f : 2.5f;
        if (t.men_at[i & 3u] >= nodes || flat_distance(g.at, s.to) > (me ? 2.5f : 0.5f)) {
            s.to = g.at;
            t.men_at[i & 3u] = nav_.find_nearest_node_3d(g.at.x + r * std::sin(a), g.at.y, g.at.z + r * std::cos(a), true);
        }
        there += tc_sends_to(t, i, t.men_at[i & 3u], 1.8f, w.does != WishDo::Walk) ? 1u : 0u;
    });
    if ((w.does == WishDo::Go || w.does == WishDo::Walk) && up > 0u && there == up) over(true, {});
}

// Who leads the squad has given an order with the key for it. That counts for everybody in it, until their head says something else
void WarSimulation::Impl::tc_thinker_ordered(Thinker& t, const SquadOrderState& order) {
    if (!tc_thinker_has_gun(t.who)) return;
    t.wishes.clear();
    t.at = 0u;
    t.begun = false;
    t.rests_s = 0.0f;
    tc_lets_off(t.who);
    std::string what = "follow me";
    if (order.type != SquadOrderType::FollowMe) {
        const int16_t goal = order.target_cp_idx >= 0 ? static_cast<int16_t>(order.target_cp_idx) : tc_goal_near(order.target_pos, 0u);
        what = (order.type == SquadOrderType::AttackFlag ? "attack " : "defend ") + tc_goal_name(goal);
    }
    tc_thinker_hears(t, ThinkerWords::kChat, tc_name_of(me_) + " orders the squad: " + what + ". Your body does that now, unless you say something else", "order");
}

// Whoever they play with has chosen another squad, or has only just come: after them, as soon as there is a place. That can be in the
// middle of a life: whoever writes to their squad wants an answer now
bool WarSimulation::Impl::tc_thinker_moves_over(Thinker& t) {
    const auto with_people = [&](uint32_t i) { return tc_people_in(i & ~3u) > 0u && !tc_alone(i); };
    if (t.card.job != ThinkerJob::Soldier || t.who >= bots() || with_people(t.who) || !tc_lends_body(t.who)) return false;
    bool room = false;
    for (uint32_t i = 0u; i < bots() && !room; ++i) room = tc_side(i) == t.card.team && with_people(i) && tc_thinker(i) == nullptr && !tc_sits_out(i) && tc_lends_body(i);
    if (!room) return false;
    const uint32_t was = t.who;
    const int32_t score = tc_[was].score;
    const uint16_t kills = army_.kills[was], deaths = army_.deaths[was];
    TcDiary diary;
    if (was < diary_.size()) std::swap(diary, diary_[was]);
    tc_thinker_gives_back(t);
    t.asks_s = 0.0f;
    if (!tc_thinker_seat(t)) return false;
    tc_[t.who].score = score;
    army_.kills[t.who] = kills;
    army_.deaths[t.who] = deaths;
    if (t.who < diary_.size()) diary_[t.who] = std::move(diary);
    return true;
}

// Who is in it, and what an AI player with a gun should know about them
std::string WarSimulation::Impl::tc_thinker_squad(const Thinker& t) const {
    std::array<uint32_t, 4> who{};
    const uint32_t i = t.who, squad = tc_squad_of(i), n = tc_members(squad, who), leader = tc_led_by(squad);
    std::string r;
    for (uint32_t k = 0u; k < n; ++k) {
        const uint32_t e = who[k];
        if (e == i) continue;
        r += (r.empty() ? "squad: \"" : "; \"") + tc_name_of(e) + "\" " + (seat_of(e) != nullptr ? "human" : (tc_thinker(e) != nullptr ? "AI" : "bot"));
        if (e == leader) r += ", leads";
        if (const uint32_t vi = tc_wheel_of(e); vi < wheels_.size()) r += " in the " + tc_wheel_name(wheels_[vi].no) + " " + tc_thinker_where(i, vehicles_[vi].pos) + " at " + map_words_.Code(map_words_.At(nav_, vehicles_[vi].pos));
        else if (tc_is_up(e)) r += " " + tc_thinker_where(i, tc_feet_of(e)) + " at " + map_words_.Code(map_words_.At(nav_, tc_feet_of(e)));
        else if (tc_can_be_revived(e)) r += " DOWN " + tc_thinker_where(i, tc_feet_of(e)) + ", " + whole(tc_of(e).down_left) + "s left to revive them";
        else r += " dead";
    }
    if (!r.empty()) r += "\n";
    if (t.leads_on) r += "doing, the squad: " + WishText(t.squad).substr(t.squad.squads.empty() ? 0u : t.squad.squads.front().size() + 1u) + "\n";
    return r;
}

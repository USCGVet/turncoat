// What the body of an AI player does (tc_thinkers.h): the habits first, then the step they are at. It knows no more than its own
// eyes have seen (Thinker::seen), and it is as quick as anybody's. Member functions of WarSimulation::Impl, included at the end of
// war_simulation.cpp after tc_thinkers.inl.

namespace {

constexpr float kThinkerPatience = 45.0f; // s for a stab, unless they say otherwise
constexpr float kThinkerStays = 10.0f;    // s somewhere when something else comes after it
constexpr uint8_t kThinkerTries = 4u;     // so often they look for another way when they do not get through

} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// Ways
// ---------------------------------------------------------------------------------------------------------------------

// As tc_spy_way, but of the lead in the air they notice only what flies around them
bool WarSimulation::Impl::tc_thinker_way(Thinker& t, TcSpy& s, uint32_t to) {
    const uint8_t theirs = t.card.team == 2u ? 1u : 2u;
    const Vec3 me = tc_feet_of(s.who);
    const float shy = tc_stabber(s.who) != nullptr ? 1.0f : 0.2f; // whoever has a gun walks into some of it
    return tc_find_way(s, to, [&](const Vec3& here, const Vec3& next) {
        if (flat_distance(next, me) > kThinkerHearsFire) return 0.0f;
        return shy * std::max(tc_fire_at(theirs, next), tc_fire_at(theirs, (here + next) * 0.5f));
    });
}

// Out of sight of those they know about, and not too far. For company it has to be a place hardly anybody has come past
uint32_t WarSimulation::Impl::tc_thinker_hideout(Thinker& t, const Vec3& from, bool company) {
    const uint32_t i = t.who, nodes = nav_.num_nodes();
    uint64_t& rng = army_.rng_state[i];
    const float now = match_.time_s;
    using Spot = std::pair<float, Vec3>;
    std::vector<Spot> eyes, ways;
    for (const ThinkerSight& k : t.seen) {
        const float d = flat_distance(k.at, from) + 4.0f * std::fabs(k.at.y - from.y);
        if (k.foe && now - k.when < 12.0f && d < 45.0f) eyes.push_back({ d, k.at });
    }
    if (company) for (const TcTread& c : t.trod) {
        if (c.men <= 0.0f) continue;
        const Vec3 p = c.at * (1.0f / c.men);
        const float men = c.men * std::exp((c.when - now) * (1.0f / kTreadFades));
        if (men > 0.4f && flat_distance(p, from) < 38.0f && std::fabs(p.y - from.y) < 7.0f) ways.push_back({ -men, p });
    }
    const auto less = [](const Spot& a, const Spot& b) { return a.first < b.first; };
    std::sort(eyes.begin(), eyes.end(), less);
    std::sort(ways.begin(), ways.end(), less);
    eyes.resize(std::min<size_t>(eyes.size(), 8u));
    ways.resize(std::min<size_t>(ways.size(), 20u));
    const uint32_t tries = company ? 28u : 14u;
    float best = 1e9f;
    uint32_t pick = UINT32_MAX;
    for (uint32_t k = 0u; k < tries; ++k) {
        const float a = (static_cast<float>(k) + next_f01(rng)) * (kTwoPi * 2.0f / static_cast<float>(tries)), r = 5.0f + (company ? 29.0f : 23.0f) * next_f01(rng);
        const uint32_t node = nav_.find_nearest_node_3d(from.x + std::sin(a) * r, from.y, from.z + std::cos(a) * r, true);
        if (node >= nodes) continue;
        const Vec3 p{ nav_.node_x[node], nav_.node_y[node], nav_.node_z[node] };
        if (std::fabs(p.y - from.y) > 4.0f) continue;
        float cost = (company ? 0.4f : 1.0f) * flat_distance(p, from);
        for (const Spot& e : eyes) {
            if (can_see(e.second + Vec3{ 0.0f, 1.5f, 0.0f }, p + Vec3{ 0.0f, 1.2f, 0.0f })) cost += 14.0f;
            if (flat_distance(e.second, p) < 6.0f) cost += 10.0f;
        }
        for (const Spot& w : ways) {
            if (flat_distance(w.second, p) < 4.0f || can_see(w.second + Vec3{ 0.0f, 1.5f, 0.0f }, p + Vec3{ 0.0f, 1.2f, 0.0f })) cost += 30.0f * std::min(1.0f, -0.5f * w.first);
        }
        if (cost < best) { best = cost; pick = node; }
    }
    return pick;
}

// One tick further on the way to that node. True: they are there, and stand
bool WarSimulation::Impl::tc_thinker_goes(Thinker& t, TcSpy& s, uint32_t to, bool may_run, float close) {
    const uint32_t nodes = nav_.num_nodes();
    const Vec3 at = tc_feet_of(s.who);
    const auto by = [&](uint32_t node, float within) {
        return node >= nodes || (flat_distance(at, { nav_.node_x[node], 0.0f, nav_.node_z[node] }) < within && std::fabs(nav_.node_y[node] - at.y) < 2.0f);
    };
    if (by(to, close)) {
        tc_thinker_stands(s);
        return true;
    }
    s.does = TcSpyDoes::Walks;
    if (s.goal != to || s.road_n == 0u || (s.road_n > 2u && s.plan_s <= 0.0f)) { // the fighting moves about
        if (!tc_thinker_way(t, s, to)) {
            s.road[0] = s.node = s.goal = to;
            s.road_n = 1u;
        }
    }
    if (s.road_n > 1u && by(s.node, 3.5f)) s.node = s.road[--s.road_n - 1u];
    s.runs = may_run && (s.road_n > 1u || !by(s.node, 9.0f));
    return false;
}

void WarSimulation::Impl::tc_thinker_stands(TcSpy& s) {
    s.does = TcSpyDoes::Waits;
    s.node = s.goal = UINT32_MAX;
    s.road_n = 0u;
    s.straight = s.runs = false;
}

// ---------------------------------------------------------------------------------------------------------------------
// One step after the other
// ---------------------------------------------------------------------------------------------------------------------

// This step is over, and the next one follows: "else ..." is only for when it has not worked, and then comes before everything else
void WarSimulation::Impl::tc_thinker_next(Thinker& t, bool worked, const std::string& why) {
    if (t.at >= t.wishes.size()) return;
    const std::string was = WishText(t.wishes[t.at]);
    t.begun = false;
    size_t next = t.at + 1u;
    if (worked) {
        while (next < t.wishes.size() && t.wishes[next].when == 2u) ++next;
    } else {
        size_t k = next;
        while (k < t.wishes.size() && t.wishes[k].when == 1u) ++k;
        if (k < t.wishes.size() && t.wishes[k].when == 2u) next = k;
    }
    t.at = next;
    const bool planned = !worked && next < t.wishes.size() && t.wishes[next].when == 2u; // they have thought of that
    if (next < t.wishes.size() && t.wishes[next].does == WishDo::Repeat) {
        t.at = t.list_s > 2.0f ? 0u : t.wishes.size(); // nothing of it can be done any more
        t.list_s = 0.0f;
    }
    const bool over = t.at >= t.wishes.size();
    if (!worked) {
        const std::string does = was.substr(0u, was.find(' '));
        const std::string at = was.size() > does.size() ? was.substr(does.size() + 1u, was.find(' ', does.size() + 1u) - does.size() - 1u) : std::string{};
        std::erase_if(t.failed, [&](const Thinker::Failed& f) { return f.does == does && f.at == at; });
        t.failed.insert(t.failed.begin(), { does, at, why, match_.time_s });
        if (t.failed.size() > 8u) t.failed.pop_back();
    }
    if (worked && !over) return;
    tc_thinker_hears(t, planned ? 0u : ThinkerWords::kDone, (worked ? "done: " : "FAILED: ") + was + (why.empty() ? "" : " (" + why + ")"));
}

// Is that somebody they could stab, once they are there?
bool WarSimulation::Impl::tc_grabs(uint32_t i, uint32_t v) const {
    return tc_is_up(v) && tc_team_of(v) != army_.team[i] && tc_of(v).scene < 0 && tc_of(v).protect <= 0.0f && (v >= army_.active_count || army_.in_vehicle_cabin[v] == 0u);
}

// Every tick, instead of tc_spy_plays
void WarSimulation::Impl::tc_thinker_plays(Thinker& t, TcSpy& s, float dt) {
    const uint32_t i = s.who, n = army_.active_count, nodes = nav_.num_nodes();
    uint64_t& rng = army_.rng_state[i];
    const Vec3 at = tc_feet_of(i);
    const float reach = rules_->melee.reach_m, front = 0.5f * deg_to_rad(rules_->melee.front_deg);
    const bool leads = tc_spy(i) != nullptr;
    const bool wants_on = s.straight || (s.does != TcSpyDoes::Waits && s.node < nodes);
    s.straight = s.runs = false;
    s.pace = 1.0f;
    s.avoid_s = std::max(0.0f, s.avoid_s - dt);
    s.plan_s -= dt;
    t.think_s = std::max(0.0f, t.think_s - dt);
    if (tc_[i].scene >= 0 || tc_[i].task.t >= 0.0f) { // has somebody by the neck, or a claymore to put down
        s.anchor = at;
        s.held_s = 0.0f;
        return;
    }
    if (!wants_on || flat_distance(at, s.anchor) > 1.2f) {
        s.anchor = at;
        s.held_s = 0.0f;
    } else if ((s.held_s += dt) > 2.5f) { // does not get anywhere: some other way
        s.held_s = 0.0f;
        s.avoid = s.node;
        s.avoid_s = 30.0f;
        s.road_n = 0u;
        ++t.held;
    }
    const auto hides = [&](float secs) {
        t.slips_s = secs;
        t.slips_to = tc_thinker_hideout(t, at, false);
        s.road_n = 0u;
    };
    if (s.struck) { // it is done, and now away from there as if nothing had happened
        s.struck = false;
        if (t.at < t.wishes.size() && t.begun && t.wishes[t.at].does == WishDo::Stab && (t.wishes[t.at].at == "ANY" || t.leg == 2u)) tc_thinker_next(t, true, {});
        if (t.hides_after) hides(9.0f + 5.0f * next_f01(rng));
    }
    const auto up_close = [&](uint32_t v) { return tc_grabs(i, v); };
    const auto aside_of = [&](uint32_t v) { // where they are, seen from that one: 0 in front, + to the right
        const Vec3 p = tc_feet_of(v);
        return wrap_angle(std::atan2(at.x - p.x, at.z - p.z) - (v == me_ ? player_.yaw : army_.yaw[v]));
    };

    if (collider_.HurtAt(at, 1.2f) != nullptr) { // out of the fire, whatever they were at
        const uint32_t out = nav_.find_nearest_node_3d(at.x, at.y, at.z, true);
        if (out < nodes) {
            s.straight = true;
            s.to = { nav_.node_x[out], nav_.node_y[out], nav_.node_z[out] };
            s.does = TcSpyDoes::Walks;
            s.runs = true;
            s.road_n = 0u;
        }
        return;
    }
    if (s.covered) t.pressed = false;
    if (!s.covered && (leads || guests_recover_ || s.unseen_s < 3.0f)) {
        // Everybody knows. Whoever stands in the way gets the knife, even from the front if they are cornered
        for (uint32_t k = 0u; k <= n; ++k) {
            const uint32_t v = tc_nth(k);
            if (!up_close(v)) continue;
            const Vec3 p = tc_feet_of(v);
            const float d = flat_distance(p, at);
            if (d > 0.85f * reach || std::fabs(p.y - at.y) > 1.0f || army_.knife_cd[i] > 0.0f) continue;
            if (std::fabs(aside_of(v)) > front + 0.05f && tc_takedown(i, v)) {
                s.struck = true;
                return;
            }
            if (d > 1.9f || (v < bots() && army_.engaged_enemy[v] != i && s.held_s < 0.8f && t.found_out != FoundOutHabit::Fight)) continue;
            army_.knife_cd[i] = 0.85f;
            army_.melee_age[i] = 0.0f;
            tc_knife_lands(v, i, normalize(Vec3{ p.x - at.x, 0.0f, p.z - at.z }) * 2.0f);
            break;
        }
        if (!t.pressed && t.found_out == FoundOutHabit::Fight) { // at the closest of them
            const ThinkerSight* to = nullptr;
            for (const ThinkerSight& k : t.seen) if (k.foe && k.now && std::fabs(k.at.y - at.y) < 1.5f && flat_distance(k.at, at) < 12.0f && (to == nullptr || flat_distance(k.at, at) < flat_distance(to->at, at))) to = &k;
            if (to != nullptr && up_close(to->who)) {
                s.to = tc_feet_of(to->who);
                s.straight = collider_.HasLineOfSight(at + Vec3{ 0.0f, 0.6f, 0.0f }, s.to + Vec3{ 0.0f, 0.6f, 0.0f });
                s.does = TcSpyDoes::Stalks;
                if (!s.straight) s.node = nav_.find_nearest_node_3d(s.to.x, s.to.y, s.to.z, true);
                s.runs = true;
                return;
            }
        }
        if (!t.pressed && (t.found_out != FoundOutHabit::Run || t.at >= t.wishes.size())) {
            const bool there = t.slips_s > 0.0f && tc_thinker_goes(t, s, t.slips_to, true, 1.5f);
            if (t.slips_s <= 0.0f || (there && s.unseen_s < 0.1f && t.think_s <= 0.0f)) {
                t.think_s = 1.0f;
                hides(6.0f);
            }
            t.slips_s -= dt;
            s.does = TcSpyDoes::Hides;
            return;
        }
    }

    // Somebody comes to see who they are? Round the next corner, if they have noticed
    if (const uint32_t e = tc_[i].checked_by; s.covered && t.corner && e != kTcNobody && s.shuns != e) {
        if (const ThinkerSight* const k = tc_thinker_knows(t, e); k != nullptr && match_.time_s - k->when < 1.0f) {
            s.shuns = e;
            hides(8.0f);
        }
    }
    if (t.slips_s > 0.0f) {
        t.slips_s -= dt;
        const bool there = tc_thinker_goes(t, s, t.slips_to, true, 1.5f);
        s.does = TcSpyDoes::Slips;
        if (there && (sim_tick_ + i) % 60u == 0u) army_.look_yaw[i] = army_.aim_yaw[i] + rand_signed(rng) * 1.8f;
        return;
    }

    // Somebody within reach who shows them their back
    if (t.strikes && t.think_s <= 0.0f && army_.knife_cd[i] <= 0.0f) {
        for (const ThinkerSight& k : t.seen) {
            const uint32_t v = k.who;
            if (!k.foe || v == t.prey || match_.time_s - k.when > 1.0f || !up_close(v)) continue;
            const Vec3 p = tc_feet_of(v);
            if (flat_distance(p, at) > 0.85f * reach || std::fabs(p.y - at.y) > 1.0f || std::fabs(aside_of(v)) < front + 0.1f) continue;
            t.think_s = 0.2f;
            if (!tc_thinker_likes(t, v, t.strike_odds, t.strike_eyes) || !tc_takedown(i, v)) continue;
            s.struck = true;
            return;
        }
    }

    if (t.at >= t.wishes.size()) { // nothing to do
        tc_thinker_stands(s);
        if ((sim_tick_ + i) % 90u == 0u) army_.look_yaw[i] = army_.aim_yaw[i] + rand_signed(rng) * 1.8f;
        return;
    }
    if (!t.begun) {
        t.begun = true;
        t.step_s = t.there_s = t.lost_s = t.think_s = 0.0f;
        t.leg = t.held = 0u;
        t.prey = kTcNobody;
        t.goal = -1;
        t.spot = UINT32_MAX;
        t.laying = false;
        t.ride = {};
        s.road_n = 0u;
    }
    t.step_s += dt;
    t.list_s += dt;
    std::string why;
    const ThinkerStep step = t.held >= kThinkerTries ? ThinkerStep::Failed : tc_thinker_does(t, s, dt, why);
    if (t.held >= kThinkerTries) why = "no way through";
    if (step != ThinkerStep::On) {
        if (s.does != TcSpyDoes::Waits && !s.straight) s.runs = false;
        tc_thinker_next(t, step == ThinkerStep::Done, why);
    }
}

// Would they do it now? By what they can see from there, and with the spy's goggles
bool WarSimulation::Impl::tc_thinker_likes(const Thinker& t, uint32_t v, int odds, int eyes) const {
    if (eyes >= 0 && tc_thinker_witnesses(t, v) > static_cast<uint32_t>(eyes)) return false;
    return odds <= 0 || tc_spy(t.who) == nullptr || 100.0f * tc_odds(t.who, v, rules_->melee.kill_delay_s).unseen >= static_cast<float>(odds);
}

// The lights of a hall out or on: to the closer one of its switch boxes, and there do what a person does with [E]. `goes`: one tick further to that node
WarSimulation::Impl::ThinkerStep WarSimulation::Impl::tc_thinker_switches(Thinker& t, float dt, std::string& why, const std::function<bool(uint32_t)>& goes) {
    using Step = ThinkerStep;
    const Wish& w = t.wishes[t.at];
    const uint32_t i = t.who, nodes = nav_.num_nodes();
    const bool off = w.what != "ON";
    const Vec3 at = tc_feet_of(i);
    const auto fails = [&](std::string text) { why = std::move(text); return Step::Failed; };
    const int32_t hall = tc_thinker_hall(t, w.at);
    if (hall < 0) return fails("there is no switch box for that");
    if (power_[static_cast<size_t>(hall)].off == off) { // somebody was quicker, or it has been like that all along
        why = t.step_s > 2.0f ? "somebody else has done it" : (off ? "it is dark there already" : "they are on");
        return Step::Done;
    }
    if (t.goal < 0) {
        const std::vector<MapWords::Road> roads = map_words_.Roads(map_words_.At(nav_, at));
        float least = 1e9f;
        for (uint32_t k = 0u; k < level_power_.boxes.size(); ++k) {
            const PowerBox& b = level_power_.boxes[k];
            const uint32_t node = b.section == static_cast<uint32_t>(hall) && tc_thinker_may(t, b.front) ? tc_before_box(k) : UINT32_MAX;
            if (node >= nodes) continue;
            const uint32_t place = map_words_.At(nav_, { nav_.node_x[node], nav_.node_y[node], nav_.node_z[node] });
            const float d = flat_distance(b.front, at) + 3.0f * std::fabs(b.front.y - at.y), walk = place < roads.size() ? std::max(roads[place].m, d) : 2.0f * d;
            if (walk < least) { least = walk; t.goal = static_cast<int16_t>(k); t.spot = node; }
        }
        if (t.goal < 0) return fails("your side cannot get at a switch box there");
    }
    const PowerBox& b = level_power_.boxes[static_cast<size_t>(t.goal)];
    const Vec3 to = b.front - at;
    const bool there = goes(t.spot), reach = std::hypot(to.x, to.z) < kBreakerReach && std::fabs(to.y - 0.6f) < 1.0f;
    if (!reach) return there && (t.lost_s += dt) > 3.0f ? fails("the switch box is out of reach") : Step::On;
    army_.look_yaw[i] = std::atan2(to.x, to.z);
    if ((t.there_s += dt) < 0.6f) return Step::On;
    tc_switch_power(static_cast<uint32_t>(hall), off, i, b.front);
    return Step::Done;
}

WarSimulation::Impl::ThinkerStep WarSimulation::Impl::tc_thinker_does(Thinker& t, TcSpy& s, float dt, std::string& why) {
    using Step = ThinkerStep;
    const Wish& w = t.wishes[t.at];
    const auto goes = [&](uint32_t node, float close) { return tc_thinker_goes(t, s, node, w.does != WishDo::Walk, close); };
    if (w.does == WishDo::Lights) return tc_thinker_switches(t, dt, why, [&](uint32_t node) { return goes(node, 1.0f); });
    if (w.does == WishDo::Ride) return tc_thinker_rides(t, w.at, w.what == "UP" ? 1 : (w.what == "DOWN" ? -1 : 0), dt, why, goes);
    const uint32_t i = s.who, nodes = nav_.num_nodes();
    uint64_t& rng = army_.rng_state[i];
    const uint8_t team = army_.team[i];
    const Vec3 at = tc_feet_of(i);
    const float now = match_.time_s, reach = rules_->melee.reach_m, front = 0.5f * deg_to_rad(rules_->melee.front_deg);
    const bool leads = tc_spy(i) != nullptr, last = t.at + 1u >= t.wishes.size();
    const auto fails = [&](std::string text) { why = std::move(text); return Step::Failed; };
    const auto node_at = [&](const Vec3& p) { return nav_.find_nearest_node_3d(p.x, p.y, p.z, true); };
    const auto looks_about = [&](uint32_t every) { if ((sim_tick_ + i) % every == 0u) army_.look_yaw[i] = army_.aim_yaw[i] + rand_signed(rng) * 1.8f; };
    const auto up_close = [&](uint32_t v) { return tc_grabs(i, v); };
    const auto pace_of = [&](uint32_t v) { return v == me_ ? std::hypot(player_.vel.x, player_.vel.z) : std::hypot(army_.vel_x[v], army_.vel_z[v]); };
    const auto yaw_of = [&](uint32_t v) { return v == me_ ? player_.yaw : army_.yaw[v]; };
    const bool looks = t.step_s <= dt * 1.5f || (sim_tick_ + i) % 20u == 0u; // where whoever it is about is now: looked up three times a second
    ThinkerGoal g;
    const bool anybody = w.at.empty() || w.at == "ANY" || w.at == "AROUND";
    if (!anybody && (looks || t.spot >= nodes)) {
        g = tc_thinker_finds(t, w.at);
        if (w.does != WishDo::Mine && w.does != WishDo::Look && w.does != WishDo::Stab) t.spot = g.node;
        if (g.known) { t.goal_at = g.at; t.goal_who = g.who; t.goal_place = g.place; t.goal_known = true; }
        else t.goal_known = false;
    }
    // First to the place they have named
    const auto comes_to = [&](float close, bool may_run) { return anybody || t.spot >= nodes || t.leg > 0u || tc_thinker_goes(t, s, t.spot, may_run, close); };
    const auto stays = [&](float otherwise) { // so long
        t.there_s += dt;
        const float secs = w.secs > 0.0f ? w.secs : (last ? 0.0f : otherwise);
        return secs > 0.0f && t.there_s >= secs ? Step::Done : Step::On;
    };

    switch (w.does) {
    case WishDo::Go:
    case WishDo::Walk: {
        if (anybody || !t.goal_known) return fails("lost them");
        if (t.leg == 0u) { // round that way
            if (!tc_thinker_comes_by(t, w.by, t.goal_at, 5.0f, dt, goes)) return Step::On;
            t.leg = 1u;
        }
        return tc_thinker_goes(t, s, t.spot, w.does == WishDo::Go, t.goal_who != kTcNobody ? 3.0f : 1.5f) ? Step::Done : Step::On;
    }
    case WishDo::Stay:
        if (!comes_to(1.5f, true)) return Step::On;
        t.leg = 1u;
        tc_thinker_stands(s);
        looks_about(90u);
        return stays(kThinkerStays);
    case WishDo::Hide: {
        if (!comes_to(6.0f, true)) return Step::On;
        const bool found = t.leg == 1u && t.there_s > 0.0f && t.think_s <= 0.0f && tc_thinker_witnesses(t, i) > 0u; // somebody has them before their eyes
        if (t.leg == 0u || found) {
            t.leg = 1u;
            t.think_s = 5.0f;
            t.slips_to = tc_thinker_hideout(t, at, false);
        }
        if (!tc_thinker_goes(t, s, t.slips_to, true, 1.5f)) return Step::On;
        looks_about(60u);
        return stays(kThinkerStays);
    }
    case WishDo::Follow: {
        if (!t.goal_known || t.goal_who == kTcNobody) return fails("nobody to follow");
        const ThinkerSight* const k = tc_thinker_knows(t, t.goal_who);
        const bool foe = tc_team_of(t.goal_who) != team;
        if (!tc_is_up(t.goal_who)) return fails("they are down");
        if (foe && (k == nullptr || now - k->when > 8.0f)) return fails("lost sight of them");
        const float keep = foe ? 6.0f : 3.5f;
        const bool on = t.leg == 1u; // still catching up
        if (flat_distance(t.goal_at, at) > (on ? 0.7f * keep : keep) || std::fabs(t.goal_at.y - at.y) > 1.5f) {
            t.leg = 1u;
            if (!tc_thinker_goes(t, s, t.spot, true, 0.6f * keep)) return stays(0.0f);
        }
        t.leg = 0u;
        tc_thinker_stands(s);
        army_.look_yaw[i] = foe ? std::atan2(t.goal_at.x - at.x, t.goal_at.z - at.z) : (t.goal_who == me_ ? player_.yaw : army_.aim_yaw[t.goal_who]);
        return stays(0.0f);
    }
    case WishDo::Mingle: {
        const bool named = !anybody && t.goal_who != kTcNobody;
        if (!named && !comes_to(6.0f, true)) return Step::On;
        t.leg = 1u;
        const ThinkerSight* k = tc_thinker_knows(t, t.prey);
        if (k == nullptr || now - k->when > 3.0f || k->pace > 1.5f || !tc_is_up(t.prey)) { // somebody who stands about
            k = nullptr;
            for (const ThinkerSight& o : t.seen) {
                if (!o.foe || now - o.when > 2.0f || o.still < 1.0f || std::fabs(o.at.y - at.y) > 2.5f || flat_distance(o.at, at) > 25.0f || (named && o.who != t.goal_who)) continue;
                if (k == nullptr || flat_distance(o.at, at) < flat_distance(k->at, at)) k = &o;
            }
            t.prey = k != nullptr ? k->who : kTcNobody;
            t.slips_to = UINT32_MAX;
        }
        if (k == nullptr) {
            tc_thinker_stands(s);
            looks_about(50u);
            t.lost_s += dt;
            return t.lost_s > 20.0f && w.secs <= 0.0f && !last ? fails("nobody stands about there") : stays(20.0f);
        }
        if (t.slips_to >= nodes || t.think_s <= 0.0f) { // next to them, on the side that is closer
            t.think_s = 1.0f;
            const Vec3 right{ std::cos(k->yaw), 0.0f, -std::sin(k->yaw) };
            t.slips_to = node_at(k->at + right * (dot(at - k->at, right) >= 0.0f ? 2.2f : -2.2f));
        }
        if (!tc_thinker_goes(t, s, t.slips_to, true, 1.3f)) return stays(20.0f);
        army_.look_yaw[i] = k->yaw;
        return stays(20.0f);
    }
    case WishDo::Look: {
        if (t.leg == 0u) {
            t.leg = 1u;
            t.spot_yaw = anybody ? wrap_angle(army_.aim_yaw[i] + 2.1f) : tc_thinker_yaw_to(t, w.at, at, army_.aim_yaw[i]);
        }
        tc_thinker_stands(s);
        if (anybody && std::fabs(wrap_angle(t.spot_yaw - army_.aim_yaw[i])) < 0.1f) t.spot_yaw = wrap_angle(t.spot_yaw + 2.1f); // once around
        army_.look_yaw[i] = t.spot_yaw;
        t.there_s += dt;
        return t.there_s >= (w.secs > 0.0f ? w.secs : (anybody ? 4.0f : 1.8f)) ? Step::Done : Step::On;
    }
    case WishDo::Stab: {
        if (t.leg == 0u) { // "stab any at B4"
            const ThinkerGoal by = w.by.empty() ? ThinkerGoal{} : tc_thinker_finds(t, w.by);
            if (by.known && !tc_thinker_goes(t, s, by.node, true, 8.0f)) return Step::On;
            t.leg = 1u;
            t.step_s = 0.0f;
        }
        if (t.step_s > (w.secs > 0.0f ? w.secs : kThinkerPatience)) return fails(t.prey == kTcNobody ? "nobody for it" : "never a good moment");
        const int odds = w.odds >= 0 ? w.odds : (anybody ? t.strike_odds : -1), eyes = w.eyes >= 0 ? w.eyes : (anybody ? t.strike_eyes : -1);
        if (!anybody) {
            if (looks) t.prey = t.goal_known ? t.goal_who : kTcNobody;
            if (t.prey == kTcNobody || !tc_is_up(t.prey)) return fails("they are gone");
        } else if (t.think_s <= 0.0f || t.prey == kTcNobody || !up_close(t.prey)) {
            // Whoever looks best: close, standing, back turned, and the fewer eyes the better
            t.think_s = 0.7f;
            float best = 0.0f;
            uint32_t to = kTcNobody;
            for (const ThinkerSight& k : t.seen) {
                if (w.standing && k.still < 1.5f) continue;
                const float v = tc_thinker_worth(t, k, eyes) * (k.who == t.prey ? 1.5f : 1.0f); // no zigzag
                if (v > best) { best = v; to = k.who; }
            }
            t.prey = to;
        }
        const ThinkerSight* const k = tc_thinker_knows(t, t.prey);
        if (k == nullptr) { // a look around for somebody
            if (!anybody) return fails("lost sight of them");
            tc_thinker_stands(s);
            looks_about(45u);
            return Step::On;
        }
        if (now - k->when > 1.0f) { // round some corner: there, and then have a look
            if (!tc_thinker_goes(t, s, node_at(k->at), true, 2.0f)) return Step::On;
            looks_about(30u);
            if ((t.lost_s += dt) < 5.0f) return Step::On;
            t.lost_s = 0.0f;
            if (!anybody) return fails("lost sight of them");
            t.prey = kTcNobody;
            return Step::On;
        }
        t.lost_s = 0.0f;
        const uint32_t v = t.prey;
        const Vec3 p = tc_feet_of(v);
        const float d = flat_distance(p, at), pace = pace_of(v), faces = yaw_of(v), aside = wrap_angle(std::atan2(at.x - p.x, at.z - p.z) - faces);
        if (d < 0.85f * reach && std::fabs(p.y - at.y) < 1.0f && std::fabs(aside) > front + 0.1f && army_.knife_cd[i] <= 0.0f && t.patience_s <= 0.0f) {
            t.patience_s = 0.2f;
            if (up_close(v) && tc_thinker_likes(t, v, odds, eyes) && tc_takedown(i, v)) {
                s.struck = true;
                t.leg = 2u;
                return Step::On;
            }
        }
        t.patience_s = std::max(0.0f, t.patience_s - dt);
        const Vec3 fwd{ std::sin(faces), 0.0f, std::cos(faces) }, right{ fwd.z, 0.0f, -fwd.x };
        const bool behind = std::fabs(aside) > front + 0.35f;
        s.to = behind || d > 6.0f ? p - fwd * 1.5f : p + right * (aside >= 0.0f ? 2.8f : -2.8f) - fwd * 0.6f; // round them, then up to their back
        const bool straight = d < 9.0f && std::fabs(p.y - at.y) < 1.5f && collider_.HasLineOfSight(at + Vec3{ 0.0f, 0.6f, 0.0f }, s.to + Vec3{ 0.0f, 0.6f, 0.0f });
        if (!straight) {
            if (t.slips_to >= nodes || looks) t.slips_to = node_at(s.to);
            tc_thinker_goes(t, s, t.slips_to, d > 14.0f || pace > 3.0f, 0.7f);
        }
        s.straight = straight;
        s.does = TcSpyDoes::Stalks;
        s.runs = d > 14.0f || (pace > 3.0f && d > 3.0f);
        s.pace = d > 6.0f ? 1.0f : clamp_val((pace + 1.6f) / rules_->movement.speed[0], 0.4f, 1.0f);
        return Step::On;
    }
    case WishDo::Mine: {
        const uint32_t down = tc_things_of(i, KitGadgetId::Claymore);
        if (t.laying) return down > 0u ? Step::Done : fails("it would not stand there");
        if (army_.gear[i].gadget2 != static_cast<uint8_t>(KitGadgetId::Claymore) || tc_[i].gadget_left[1] == 0u) return fails("no claymore left");
        if (const uint32_t most = static_cast<uint32_t>(std::max(1, GetTcGadgetSpec(KitGadgetId::Claymore).max_placed)); down >= most) return fails("no more than " + std::to_string(most) + " at a time");
        if (t.leg == 0u) { // to the place first, and there have a look where they run
            const bool there = anybody || w.at == "HERE";
            if (!there && !t.goal_known) return fails("lost them");
            if (!there && !tc_thinker_goes(t, s, node_at(t.goal_at), true, 9.0f)) return Step::On;
            const Vec3 around = there ? at : t.goal_at;
            uint32_t node = UINT32_MAX;
            float yaw = 0.0f;
            if (w.at == "HERE" || !tc_mine_spot(t.trod, team, around, there ? 26.0f : 14.0f, node, yaw)) {
                node = node_at(around);
                const ThinkerSight* k = nullptr; // where they are, or were
                for (const ThinkerSight& o : t.seen) if (o.foe && (k == nullptr || flat_distance(o.at, around) < flat_distance(k->at, around))) k = &o;
                yaw = k != nullptr && flat_distance(k->at, around) > 1.0f ? std::atan2(k->at.x - around.x, k->at.z - around.z) : army_.aim_yaw[i];
            }
            if (node >= nodes) return fails("no room there");
            if (!w.by.empty()) yaw = tc_thinker_yaw_to(t, w.by, { nav_.node_x[node], nav_.node_y[node], nav_.node_z[node] }, yaw);
            t.slips_to = node;
            t.spot_yaw = yaw;
            t.leg = 1u;
        }
        if (!tc_thinker_goes(t, s, t.slips_to, true, 0.9f)) return Step::On;
        army_.look_yaw[i] = t.spot_yaw;
        if (tc_begin_task(i, KitGadgetId::Claymore, 1u, at, t.spot_yaw)) {
            t.laying = true;
            return Step::On;
        }
        return (t.there_s += dt) > 3.0f ? fails("it cannot be put down there") : Step::On;
    }
    case WishDo::Host: {
        if (!leads) return fails("only the spy does that");
        if (t.leg == 0u) {
            if (!comes_to(5.0f, true)) return Step::On;
            t.leg = 1u;
            t.slips_to = tc_thinker_hideout(t, at, true);
            if (t.slips_to >= nodes) t.slips_to = node_at(at);
        }
        const bool there = tc_thinker_goes(t, s, t.slips_to, true, 1.5f);
        s.does = TcSpyDoes::Hosts;
        const auto with = s.guests.size() - static_cast<size_t>(std::count(s.guests.begin(), s.guests.end(), kTcNobody));
        if (with == s.guests.size()) return Step::Done;
        if (!there) return Step::On;
        looks_about(60u);
        t.there_s += dt;
        if (t.there_s < (w.secs > 0.0f ? w.secs : 40.0f)) return Step::On;
        return with > 0u ? Step::Done : fails("nobody has come");
    }
    case WishDo::Beacon: {
        if (!leads || !spy_beacons_) return fails("only the spy has one");
        if (!s.beacon_left) return fails("it is down already, or gone");
        if (!comes_to(1.5f, true)) return Step::On;
        if (t.leg == 0u) t.spot_yaw = army_.aim_yaw[i];
        t.leg = 1u;
        tc_thinker_stands(s);
        t.there_s += dt;
        army_.look_yaw[i] = t.spot_yaw;
        if (t.there_s < 0.8f || t.think_s > 0.0f) return Step::On;
        t.think_s = 0.7f;
        if (ShotHit ground; tc_ground_ahead(at, kTcEyeAt[0], army_.yaw[i], 0.9f, ground)) {
            tc_put_down(i, KitGadgetId::RadioBeacon, ground.pos + Vec3{ 0.0f, 0.05f, 0.0f }, {}, army_.yaw[i]);
            tc_things_.back().fake = true;
            s.beacon = tc_things_.back().id;
            s.beacon_left = false;
            return Step::Done;
        }
        t.spot_yaw = wrap_angle(t.spot_yaw + 1.3f);
        return t.there_s > 6.0f ? fails("no room for it there") : Step::On;
    }
    case WishDo::Plant: {
        if (!leads || team != 1u || !IsRushMode(match_config_.mode)) return fails("only a spy of the attackers does that, in rush");
        if (t.leg == 0u) { // the station that is closest to the place
            t.leg = 1u;
            float best = 1e9f;
            uint32_t to = UINT32_MAX;
            for (uint32_t m = 0u; m < rush_mcom_count_; ++m) {
                const RushMcomState& c = rush_mcoms_[m].state;
                const float d = distance(c.pos, anybody || !t.goal_known ? at : t.goal_at);
                if (c.sector != rush_sector_ || c.state != 0u || d >= best) continue;
                best = d;
                to = m;
            }
            if (to == UINT32_MAX) return fails("no station to arm");
            s.station = static_cast<uint8_t>(to);
        }
        const RuntimeRushMcom& rm = rush_mcoms_[s.station];
        if (rm.state.state == 1u && rm.armed_by == i) return Step::Done;
        if (rm.state.state != 0u || !tc_base_open()) return fails("it cannot be armed now");
        s.sets = flat_distance(at, rm.state.pos) < 5.0f;
        const bool there = tc_thinker_goes(t, s, rm.nav_node, true, 0.7f);
        s.does = TcSpyDoes::Plants;
        s.node = there ? rm.nav_node : s.node;
        if (there) t.there_s += dt;
        return t.there_s > 15.0f ? fails("somebody else is at it") : Step::On;
    }
    default: return fails("not with nothing but a knife");
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// What they say
// ---------------------------------------------------------------------------------------------------------------------

// Whether their side may be there at all. People who leave their ground have some seconds to come back (tc_watch_edge)
bool WarSimulation::Impl::tc_thinker_may(const Thinker& t, const Vec3& at) const {
    const TcArea* const ground = tc_ground(t.card.team);
    return ground == nullptr || ground->Empty() || ground->Contains(at);
}

// It counts from now on. The answer: what cannot be done
std::string WarSimulation::Impl::tc_thinker_says(Thinker& t, const ThinkerWords& w) {
    std::string wrong;
    const auto no = [&](const std::string& text) { wrong += "! " + text + "\n"; };
    for (const std::string& x : w.wrong) no(x);
    const bool knife = t.card.job == ThinkerJob::Spy || t.card.job == ThinkerJob::Comrade, leader = t.card.job == ThinkerJob::Leader;
    if (w.spots && t.asked.text.empty() && !t.asked.before.empty()) { // the elevator, the stairs, some building: which one, they are asked next
        t.asked.text = std::exchange(t.asked.before, {});
        t.asked.spots = t.woken = true;
    }
    if (!w.note.empty()) t.note = w.note;
    if (!w.lesson.empty()) (void)tc_writes_down(t.card.team, w.lesson, t.card.tag, t.who);
    if (w.kit >= 0) {
        if (t.card.job == ThinkerJob::Soldier || leader) { t.kit = static_cast<uint8_t>(w.kit); t.kit_asked = true; } // from the next life on
        else no(knife ? "whoever goes disguised has the knife, there is no other kit for that" : "a commander has no kit");
    }
    const uint8_t offer = std::exchange(t.spec_offer, uint8_t{ 0u });
    if (w.spec >= 0) {
        if (t.card.job != ThinkerJob::Soldier && !leader) no("only a soldier has a specialization");
        else {
            t.spec_asked = w.spec > 0;
            if (w.spec > 0) t.spec = static_cast<uint8_t>(w.spec);
            else t.spec = offer != 0u ? offer : tc_thinker_spec(t, t.who < bots() ? army_.gear[t.who].specialization & 7u : 0u); // "another one"
        }
    }
    if (w.strike >= 0) t.strikes = w.strike != 0;
    if (w.strike > 0) {
        if (w.strike_odds >= 0 && t.card.job != ThinkerJob::Spy) no("only the spy has goggles that show the odds, say \"strike: eyes 0\"");
        else t.strike_odds = w.strike_odds;
        t.strike_eyes = w.strike_eyes;
    }
    if (w.found_out >= 0) t.found_out = static_cast<FoundOutHabit>(w.found_out);
    if (w.corner >= 0) t.corner = w.corner != 0;
    if (w.after_hides >= 0) t.hides_after = w.after_hides != 0;
    if (w.picky >= 0) t.picky = w.picky != 0;
    if (w.join_behind >= 0) t.join_behind = 0.01f * static_cast<float>(w.join_behind);
    t.picks = w.choices;
    if (w.choices) {
        t.wakes = ThinkerWords::kAlways | ThinkerWords::kDone | (knife ? ThinkerWords::kFoundOut | ThinkerWords::kStab | ThinkerWords::kMine | ThinkerWords::kChecked : ThinkerWords::kFlags);
        t.wake_near = knife ? 10.0f : 0.0f;
    }
    if (w.wakes_said) {
        t.wakes = w.wakes | ThinkerWords::kAlways;
        t.wake_s = w.wake_s;
        t.wake_near = w.wake_near;
    }
    if (w.clear) {
        t.wishes.clear();
        t.at = 0u;
        t.begun = false;
        t.slips_s = t.rests_s = 0.0f;
        if (t.leads_on) tc_squad_off(t);
    }
    if (!w.says.empty() && t.chat_s > 0.0f) no("not said, you have only just written something");
    else for (size_t k = 0u; k < std::min<size_t>(w.says.size(), 3u); ++k) { // one line to all, one to the squad ...
        t.chat_s = 0.0f;
        tc_thinker_chats(t, w.says[k]);
    }
    if (t.card.job == ThinkerJob::Commander) return wrong + tc_commander_says(t, w);
    const auto known = [&](const std::string& name) {
        if (name.empty() || name == "ANY" || name == "AROUND" || name == "HERE" || name == "ME" || name == "SPY") return true;
        const bool clock = name.size() >= 2u && name.size() <= 3u && name.back() == 'H' && std::isdigit(static_cast<unsigned char>(name.front()));
        return clock || tc_thinker_finds(t, name).known;
    };
    if (std::any_of(w.wishes.begin(), w.wishes.end(), [](const Wish& x) { return x.at == "CALLER" || x.by == "CALLER"; })) t.caller = t.asked.by;
    std::vector<Wish> list;
    for (Wish x : w.wishes) {
        if (x.does == WishDo::Lights) {
            const int32_t hall = tc_thinker_hall(t, x.at);
            if (power_.empty()) no("there are no switch boxes for the lights in this match");
            else if (hall < 0) no("which lights? " + tc_switch_boxes().substr(0u, 200u));
            else if (!x.squads.empty()) no("that is for one of you, not for a squad");
            else {
                x.at = level_power_.sections[static_cast<size_t>(hall)].name; // where they are now, not where they will be
                list.push_back(std::move(x));
            }
            continue;
        }
        if (x.does == WishDo::Use && knife) {
            if (x.what != (t.card.job == ThinkerJob::Spy ? "BEACON" : "CLAYMORE")) { no("there is nothing like that in your kit (\"" + WishText(x) + "\" is left out)"); continue; }
            x.does = t.card.job == ThinkerJob::Spy ? WishDo::Beacon : WishDo::Mine;
            x.what.clear();
        } else if (!knife && (x.does == WishDo::Beacon || x.does == WishDo::Mine)) {
            x.what = x.does == WishDo::Beacon ? "BEACON" : "CLAYMORE";
            x.does = WishDo::Use;
            x.by.clear();
        }
        for (std::string* const name : { &x.at, &x.by }) { // of several the one that is closest now, not the one that will be
            const size_t floor = name->size() > 6u && (*name)[name->size() - 2u] == 'F' && std::isdigit(static_cast<unsigned char>(name->back())) != 0 ? name->size() - 2u : name->size();
            if (name->empty() || *name == "ANY" || map_words_.Find(*name) != MapWords::kNowhere) continue;
            if (const MapSpot* const s = tc_thinker_spot(t, name->substr(0u, floor)); s != nullptr) *name = s->name + name->substr(floor);
        }
        if (x.does == WishDo::Ride || x.does == WishDo::Take) {
            const MapSpot* const s = x.does == WishDo::Take && (x.at.empty() || x.at == "ANY") ? nullptr : tc_thinker_spot(t, x.at);
            if (s != nullptr && s->Climbs()) { // "take the elevator"
                if (!x.squads.empty()) { no("that is for one of you, not for a squad. Say \"take B by " + s->name + "\""); continue; }
                x.does = WishDo::Ride;
                x.at = s->name;
                list.push_back(std::move(x));
                continue;
            }
            if (x.does == WishDo::Ride) {
                std::string all;
                for (const MapSpot& o : map_spots_.All()) if (o.Climbs()) all += " " + o.name;
                no("nothing like that leads to another floor here" + (all.empty() ? all : ", only" + all));
                continue;
            }
        }
        if (x.does == WishDo::Stab || x.does == WishDo::Fight) {
            if (x.at.empty()) x.at = "ANY";
            if (x.at != "ANY" && x.by.empty() && map_words_.Find(x.at) != MapWords::kNowhere) { x.by = x.at; x.at = "ANY"; } // "stab at B4"
        }
        if (!known(x.at) || !known(x.by)) {
            no("I don't know " + PlainText(known(x.at) ? x.by : x.at, 24u) + " (\"" + WishText(x) + "\" is left out)");
            continue;
        }
        const uint32_t place = map_words_.Find(x.at);
        const MapSpot::End end = place == MapWords::kNowhere ? tc_thinker_spot_at(t, x.at) : MapSpot::End{};
        if (place != MapWords::kNowhere ? !tc_thinker_may(t, map_words_.Places()[place].at) : (end.Valid() && !tc_thinker_may(t, end.at))) {
            no(x.at + " is outside of the ground your side may be on (\"" + WishText(x) + "\" is left out)");
            continue;
        }
        if (x.does == WishDo::Deploy) {
            const ThinkerGoal g = tc_thinker_finds(t, x.at);
            t.deploy_at = g.known && g.who == kTcNobody ? g.place : MapWords::kNowhere;
            t.deploy_who = g.known ? g.who : kTcNobody;
            if (t.deploy_who != kTcNobody && (t.who == kTcNobody || !tc_same_squad(t.deploy_who, t.who))) {
                no("you can only come in beside somebody of your own squad");
                t.deploy_who = kTcNobody;
            }
            continue;
        }
        if (!x.squads.empty()) {
            if (!leader) { no("only a leader gives orders to others"); continue; }
            if (x.does == WishDo::Stay) { x.does = WishDo::Hold; if (x.at.empty()) x.at = "HERE"; }
            if (x.does != WishDo::Take && x.does != WishDo::Hold && x.does != WishDo::Go && x.does != WishDo::Walk && x.does != WishDo::Follow && x.does != WishDo::Fight) {
                no("a squad can take, hold, go, follow or fight (\"" + WishText(x) + "\" is left out)");
                continue;
            }
            if (x.at == "HERE") { // where that is now, not where they will be
                const uint32_t here = t.who < bots() ? map_words_.At(nav_, tc_feet_of(t.who)) : MapWords::kNowhere;
                if (here == MapWords::kNowhere) { no("you are nowhere yet"); continue; }
                x.at = map_words_.Code(here);
            }
            t.squad = std::move(x);
            t.leads_on = true;
            t.leads_s = 0.0f;
            t.goal_squad = -1;
            t.passed = 0u;
            t.men_at.fill(UINT32_MAX);
            for (Thinker& o : thinkers_) if (o.id != t.id && o.who != kTcNobody && t.who != kTcNobody && tc_same_squad(o.who, t.who)) tc_thinker_hears(o, ThinkerWords::kChat, t.card.tag + " leads and orders: " + WishText(t.squad), "order");
            continue;
        }
        if (knife && (x.does == WishDo::Take || x.does == WishDo::Hold)) {
            no("whoever is disguised takes no flags: it is a walk there now");
            x.does = WishDo::Walk;
        }
        list.push_back(std::move(x));
    }
    const bool told = std::exchange(t.answers, false) && w.choices;
    if (std::exchange(t.answers_spot, false) && !list.empty() && list.front().when != 0u) list.clear(); // it was none of those, so nothing comes after it
    if (w.clear) t.told = false;
    if (list.empty()) return wrong;
    if (list.front().when != 0u && t.at < t.wishes.size()) { // "then ...": after what they are at
        t.wishes.erase(t.wishes.begin(), t.wishes.begin() + static_cast<std::ptrdiff_t>(t.at));
        t.at = 0u;
        for (Wish& x : list) if (t.wishes.size() < 12u) t.wishes.push_back(std::move(x));
        return wrong;
    }
    list.front().when = 0u;
    t.told = told;
    t.wishes = std::move(list);
    t.at = 0u;
    t.list_s = 0.0f;
    t.begun = false;
    t.slips_s = t.rests_s = 0.0f;
    t.held = 0u;
    if (const TcSpy* const s = t.who != kTcNobody ? tc_stabber(t.who) : nullptr) t.pressed = !s->covered;
    return wrong;
}

// Somebody at a keyboard has written something in the chat. channel: 0 to all, 1 their side, 2 their squad
void WarSimulation::Impl::tc_person_says(uint32_t who, uint8_t channel, const std::string& text) {
    const uint8_t team = tc_team_of(who);
    const std::string said = PlainText(text, 95u);
    if (said.empty()) return;
    const std::string means = tc_what_they_mean(who, said), loud = capitals(means);
    const auto calls = [&](const std::string& name, std::vector<CalledAt>* at, bool model = false) { // as a word of its own; "qwen4" is Qwen as well
        const auto letter = [&](size_t k) { return k < loud.size() && TcNameLetter(loud[k]) && loud[k] != '-'; };
        bool any = false;
        for (size_t k = loud.find(name); k != std::string::npos; k = loud.find(name, k + 1u)) {
            size_t end = k + name.size();
            while (model && end < loud.size() && loud[end] >= '0' && loud[end] <= '9') ++end;
            if ((k > 0u && letter(k - 1u)) || letter(end)) continue;
            any = true;
            if (at != nullptr) at->push_back({ k, end, 0u });
        }
        return any;
    };
    const auto reads = [&](const Thinker& t) { return (channel == 0u || t.card.team == team) && (channel != 2u || (t.who != kTcNobody && tc_same_squad(t.who, who))); };
    // Several of a kind have numbers, in the order in which they have sat down: "Qwen 1 go medic, Qwen 2 go sniper", "Qwen 1 and 2 follow me". Each of them, and where it stands
    struct Numbered { uint32_t n; size_t from, to; };
    const auto numbers = [&](const std::string& word) {
        const auto ends = [&](size_t k) { return k >= loud.size() || (!TcNameLetter(loud[k]) && !(loud[k] == '.' && k + 1u < loud.size() && std::isdigit(static_cast<unsigned char>(loud[k + 1u])) != 0)); };
        const auto reads_one = [&](size_t k, size_t& to) {
            static constexpr std::string_view kNumbers[] = { "ONE", "TWO", "THREE", "FOUR" };
            to = k + 1u;
            if (k < loud.size() && loud[k] >= '1' && loud[k] <= '9' && ends(to)) return static_cast<uint32_t>(loud[k] - '0');
            for (uint32_t n = 0u; n < std::size(kNumbers) && k < loud.size(); ++n) {
                to = k + kNumbers[n].size();
                if (loud.compare(k, kNumbers[n].size(), kNumbers[n]) == 0 && ends(to)) return n + 1u;
            }
            return 0u;
        };
        std::vector<Numbered> all;
        for (size_t k = loud.find(word); k != std::string::npos; k = loud.find(word, k + 1u)) {
            size_t at = k + word.size(), to = 0u;
            if ((k > 0u && TcNameLetter(loud[k - 1u])) || at >= loud.size() || loud[at] != ' ') continue;
            const uint32_t one = reads_one(at + 1u, to);
            if (one == 0u) continue;
            all.push_back({ one, k, to });
            size_t sure = all.size(); // "Qwen 1, 2 and 3"; without the "and" it could be about anything
            for (bool more = true; more;) {
                more = false;
                for (const std::string_view between : { ", AND ", " AND ", " & ", " + ", ", " }) {
                    if (loud.compare(at = to, between.size(), between) != 0) continue;
                    size_t next = 0u;
                    if (const uint32_t n = reads_one(at + between.size(), next); n != 0u) {
                        all.push_back({ n, at + between.size(), next });
                        to = next;
                        more = true;
                        if (between != ", ") sure = all.size();
                    }
                    break;
                }
            }
            all.resize(sure);
        }
        return all;
    };
    const auto number = [&](const Thinker& t, std::string& as, std::vector<CalledAt>* at) { // 0: nobody has been told apart like that; -1: somebody else; 1: this one, `as`
        const std::vector<std::string> model = TcAiCalled(t.card.model);
        if (model.empty() || t.card.job == ThinkerJob::Commander) return 0;
        uint32_t all = 0u, place = 1u;
        for (const Thinker& o : thinkers_) {
            if (!reads(o) || o.card.team != t.card.team || o.card.job == ThinkerJob::Commander || TcAiCalled(o.card.model) != model) continue;
            ++all;
            place += o.id < t.id ? 1u : 0u;
        }
        const std::string code = TcAiModel(t.card.model); // "Qwen 4" is what they all are
        const size_t version = code.find_first_of("0123456789");
        for (const std::string& word : model) {
            bool any = false, me = false;
            for (const Numbered& c : numbers(word)) {
                if (c.n > all || (version != std::string::npos && c.n == static_cast<uint32_t>(code[version] - '0'))) continue;
                any = true;
                if (c.n != place) continue;
                me = true;
                if (at != nullptr) at->push_back({ c.from, c.to, 0u });
            }
            if (!any) continue;
            as = word + " " + std::to_string(place);
            return me ? 1 : -1;
        }
        return 0;
    };
    const auto named = [&](const Thinker& t, std::vector<CalledAt>* at = nullptr) { // by what they have chosen, or by what they are: "Qwen, follow me"
        if (calls(capitals(TcAiTag(t.card.tag, t.card.model)), at)) return true;
        std::string as;
        if (const int one = number(t, as, at); one != 0) return one > 0;
        bool is = false;
        for (const std::string& w : TcAiCalled(t.card.model)) is = calls(w, at, true) || is;
        return is || (t.card.job == ThinkerJob::Commander && t.card.team == team && calls("COMMANDER", at));
    };
    const bool to_one = std::any_of(thinkers_.begin(), thinkers_.end(), [&](const Thinker& t) { return named(t); }); // whoever they call by name, and nobody else
    const auto meant = [&](const Thinker& t) { return reads(t) && t.card.team == team && ((!to_one && channel == 2u) || named(t)); };
    std::vector<ForWhom> parts; // each of them may be told something else in the same line
    if (to_one) {
        std::vector<CalledAt> names;
        uint32_t others = 0u;
        for (size_t k = 0u; k < std::min<size_t>(thinkers_.size(), 32u); ++k) {
            const Thinker& t = thinkers_[k];
            if (!reads(t) || t.card.team != team) continue;
            const size_t before = names.size();
            if (!named(t, &names)) others |= t.who != kTcNobody && tc_same_squad(t.who, who) ? 1u << k : 0u;
            for (size_t n = before; n < names.size(); ++n) names[n].who = 1u << k;
        }
        parts = CutAtNames(means, std::move(names), others);
    }
    const auto first = std::find_if(thinkers_.begin(), thinkers_.end(), meant);
    const bool taught = first != thinkers_.end() && tc_person_teaches(who, said, *first); // one of them answers, all of them know it
    struct Order { std::string text; std::vector<Thinker*> men; };
    std::vector<Order> orders; // whoever only picks answers gets a question made of it, if it is meant for them
    std::vector<Thinker*> asked;
    for (size_t k = 0u; k < thinkers_.size(); ++k) {
        Thinker& t = thinkers_[k];
        if (!reads(t)) continue;
        tc_thinker_hears(t, ThinkerWords::kChat, tc_name_of(who) + (channel == 0u ? " to all: \"" : channel == 1u ? " to the team: \"" : " to the squad: \"") + said + "\"");
        if (!t.picks || taught || t.card.team != team) continue;
        std::string is_told = !to_one && channel == 2u ? means : std::string{};
        for (const ForWhom& p : parts) if (k < 32u && (p.who >> k & 1u) != 0u) is_told += (is_told.empty() ? "" : " and ") + p.text;
        if (is_told.empty()) continue;
        auto same = std::find_if(orders.begin(), orders.end(), [&](const Order& o) { return o.text == is_told; });
        if (same == orders.end()) same = orders.insert(orders.end(), { std::move(is_told), {} });
        same->men.push_back(&t);
        asked.push_back(&t);
    }
    for (Order& o : orders) {
        const std::vector<Thinker*> men = o.men;
        tc_who_does_it(who, o.text, to_one, o.men);
        for (Thinker* const t : o.men) {
            if (std::find(men.begin(), men.end(), t) == men.end() && std::find(asked.begin(), asked.end(), t) != asked.end()) continue; // could help out, but is told something else
            t->asked = { o.text, who, false };
            number(*t, t->asked.as, nullptr);
            t->woken = true;
        }
    }
}

// A line of theirs in the chat. Where no person is in the squad, all of their side get to read what they say to it
void WarSimulation::Impl::tc_thinker_chats(Thinker& t, const ThinkerWords::Line& l) {
    if (l.text.empty() || t.chat_s > 0.0f) return;
    t.chat_s = 1.0f;
    const uint8_t squad = l.to == 0u && t.who < bots() ? tc_squad_id(t.who) : uint8_t{ 0u };
    bool read = false;
    if (squad != 0u) for_people([&](const TcSeat& p) { read = read || tc_same_squad(p.who, t.who); });
    if (l.to == 2u) tc_tell_all("[AI] " + t.card.tag + ": " + l.text);
    else if (read) tc_tell_all("[SQUAD] " + t.card.tag + ": " + l.text, t.card.team, squad);
    else tc_tell_all("[TEAM] " + t.card.tag + ": " + l.text, t.card.team);
    for (Thinker& o : thinkers_) {
        if (o.id == t.id || (l.to != 2u && o.card.team != t.card.team) || (read && (o.who == kTcNobody || !tc_same_squad(o.who, t.who)))) continue;
        tc_thinker_hears(o, ThinkerWords::kChat, t.card.tag + ": \"" + l.text + "\"");
    }
}

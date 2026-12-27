// An AI player as the commander of their side (tc_thinkers.h). They have no body: they see the map, hear what their own soldiers report, and
// send squads of four to flags or stations. TC had no commander, so the host has to let one in (AiOptions::commander).
// A squad may have plans of its own, the good ones seldom do. Whoever has no order goes on as before, with the built-in commander or
// without (tc_minds.inl), and so does everybody once nothing has been heard for a while. People are only asked.
// Member functions of WarSimulation::Impl, included at the end of war_simulation.cpp after tc_thinkers_choices.inl.

namespace {

constexpr float kOrderCounts = 240.0f;    // s
constexpr float kAtGoal = 35.0f;          // m around a flag: at it
constexpr float kReported = 15.0f;        // s: somebody was seen there not long ago
constexpr float kReportsEvery = 0.5f;     // s
constexpr float kLooksAtLeast = 20.0f, kPickerLooks = 10.0f; // s between two looks at the map when nothing happens
constexpr float kAsksAgain = 45.0f;       // s until a head that only picks is asked about the same squad again,
constexpr size_t kSquadsAtOnce = 5u;      // and about so many in one go
constexpr int32_t kTakenOnOrder = 100;    // points for a flag that falls to somebody they have sent there

} // namespace

// Why somebody has no place in this match, empty: they have
std::string WarSimulation::Impl::tc_refuses(const ThinkerCard& card) const {
    if (!rules_) return "AI players need TC's rules, and this map has none";
    if (bots() < 2u) return "there is no bot whose place they could take";
    if (thinkers_.size() >= kMostThinkers) return "no more than " + std::to_string(kMostThinkers) + " can play";
    if (card.job != ThinkerJob::Commander) return {};
    if (!lets_command_) return "the host lets no AI command, TC had no commander (the switch is on the page AI PLAYERS, for a server --ai-commander)";
    if (sides() != 2u || IsDeathmatchMode(match_config_.mode)) return "there is nothing to command in this mode";
    if (card.team != 0u ? tc_commander(card.team) != nullptr : tc_commander(1u) != nullptr && tc_commander(2u) != nullptr) return "your side has a commander already";
    return {};
}

const Thinker* WarSimulation::Impl::tc_commander(uint8_t team) const {
    for (const Thinker& t : thinkers_) if (t.card.job == ThinkerJob::Commander && t.card.team == team) return &t;
    return nullptr;
}

// S1 is ALPHA. The four bots of a squad by their number in crews_, or kTcNobody
uint32_t WarSimulation::Impl::tc_crew_no(uint8_t team, uint32_t nth) const {
    if (nth < 1u || nth > tc_bot_squads(team)) return kTcNobody;
    const uint32_t first = tc_group_first(team, nth - 1u);
    return first < bots() && (first >> 2u) < crews_.size() ? first >> 2u : kTcNobody;
}

// Everybody of the side they command, people as well
template <typename Fn>
void WarSimulation::Impl::tc_side_of_theirs(const Thinker& t, Fn&& each) const {
    for (uint32_t k = 0u; k <= army_.active_count; ++k) if (const uint32_t i = tc_nth(k); tc_somebody(i) && (i != kTcMe || tc_home()) && tc_team_of(i) == t.card.team) each(i);
}

// Where they are, and how many. Whoever is alone, or a spy, belongs to nobody's squad
WarSimulation::Impl::CrewNow WarSimulation::Impl::tc_crew_now(uint32_t q) const {
    CrewNow c;
    std::array<uint32_t, 8> who{};
    uint32_t n = 0u;
    Vec3 middle{};
    const auto one = [&](uint32_t i) {
        if (!tc_is_up(i) || n >= who.size()) return;
        who[n++] = i;
        middle = middle + tc_feet_of(i);
    };
    for (uint32_t i = q * 4u; i < std::min(bots(), q * 4u + 4u); ++i) if (!tc_alone(i) && tc_stabber(i) == nullptr) { ++c.bots; one(i); }
    for_people([&](const TcSeat& p) {
        if (p.my_first_ != q * 4u) return;
        c.people += (c.people.empty() ? "\"" : ", \"") + tc_name_of(p.who) + "\"";
        one(p.who);
    });
    c.up = n;
    if (n == 0u) return c;
    middle = middle * (1.0f / static_cast<float>(n));
    float best = 1e9f;
    for (uint32_t k = 0u; k < n; ++k) if (const float d = distance(tc_feet_of(who[k]), middle); d < best) { best = d; c.at = tc_feet_of(who[k]); }
    c.place = map_words_.At(nav_, c.at);
    return c;
}

// What there is to fight about, and who is there. Of the others only those somebody has seen
std::vector<WarSimulation::Impl::GoalNow> WarSimulation::Impl::tc_goals_now(const Thinker& t) const {
    std::vector<GoalNow> all;
    for (uint32_t f = 0u; f < map_words_.Flags().size(); ++f) {
        const MapWords::Flag& flag = map_words_.Flags()[f];
        const int16_t goal = flag.base ? int16_t{ -1 } : tc_goal_at(map_words_.Find(flag.code));
        if (goal >= 0) all.push_back({ goal, f });
    }
    const auto count = [&](const Vec3& at, uint32_t place, bool foe) {
        const uint32_t flag = place < map_words_.Places().size() ? map_words_.Places()[place].flag : UINT32_MAX;
        for (GoalNow& g : all) {
            const Vec3 p = tc_goal_pos(g.goal);
            const bool there = flat_distance(p, at) + 2.0f * std::fabs(p.y - at.y) < kAtGoal;
            if (there) ++(foe ? g.foes_at : g.ours_at);
            else if (g.flag == flag) ++(foe ? g.foes_near : g.ours_near);
        }
    };
    tc_side_of_theirs(t, [&](uint32_t i) { if (tc_is_up(i)) count(tc_feet_of(i), map_words_.At(nav_, tc_feet_of(i)), false); });
    for (const ThinkerSight& s : t.seen) if (match_.time_s - s.when < kReported) count(s.at, s.place, true);
    for (uint32_t s = 1u; s <= tc_bot_squads(t.card.team); ++s) {
        const uint32_t q = tc_crew_no(t.card.team, s);
        if (q != kTcNobody && crews_[q].order >= 0 && crews_[q].obeys) for (GoalNow& g : all) g.sent += g.goal == crews_[q].order ? 1u : 0u;
    }
    return all;
}

// "theirs", "ours, about to fall"
std::string WarSimulation::Impl::tc_goal_is(int16_t goal, uint8_t team) const {
    const size_t g = static_cast<size_t>(std::max<int16_t>(goal, 0));
    if (IsRushMode(match_config_.mode)) return g < rush_mcom_count_ && rush_mcoms_[g].state.state == 1u ? "armed" : (team == 1u ? "theirs" : "ours");
    if (g >= cps_.size() || cps_[g].owner_team == 0) return "free";
    return std::string(cps_[g].owner_team == static_cast<int32_t>(team) ? "ours" : "theirs") + (std::fabs(cps_[g].capture_progress) < 0.95f ? ", falling" : "");
}

// Off with them. goal below 0: they are free again. False: they have other plans
bool WarSimulation::Impl::tc_orders_crew(uint32_t q, int16_t goal) {
    TcCrew& c = crews_[q];
    c.order_s = goal >= 0 ? kOrderCounts : 0.0f;
    if (c.order != goal) {
        c.order = goal;
        c.obeys = goal >= 0 && next_f01(main_rng_) < (c.good || c.listens ? 0.95f : lerp(0.5f, 0.95f, c.skill));
        for (uint32_t i = q * 4u; i < std::min(bots(), q * 4u + 4u); ++i) minds_[i].think = true;
    }
    return goal < 0 || c.obeys;
}

// They have gone, or are not wanted any more
void WarSimulation::Impl::tc_commander_off(const Thinker& t) {
    for (uint32_t s = 1u; s <= tc_bot_squads(t.card.team); ++s) if (const uint32_t q = tc_crew_no(t.card.team, s); q != kTcNobody && crews_[q].order >= 0) (void)tc_orders_crew(q, -1);
}

// A flag is ours now. Whoever they have sent there has done well: " (S3 and S5 were there)"
std::string WarSimulation::Impl::tc_commander_took(Thinker& t, int16_t goal) {
    std::string who;
    for (uint32_t s = 1u; s <= tc_bot_squads(t.card.team); ++s) {
        const uint32_t q = tc_crew_no(t.card.team, s);
        if (q == kTcNobody || crews_[q].order != goal || !crews_[q].obeys) continue;
        bool there = false;
        for (uint32_t i = q * 4u; i < std::min(bots(), q * 4u + 4u); ++i) there = there || (tc_is_up(i) && flat_distance(tc_feet_of(i), tc_goal_pos(goal)) < kAtGoal);
        if (there) who += " S" + std::to_string(s);
    }
    if (who.empty()) return who;
    t.points += kTakenOnOrder;
    ++t.taken;
    return " (on your order:" + who + ")";
}

// Every tick
void WarSimulation::Impl::tc_commands(Thinker& t, float dt) {
    const float now = match_.time_s;
    if (!round_over_) t.commands_s += dt;
    for (uint32_t s = 1u; s <= tc_bot_squads(t.card.team); ++s) {
        const uint32_t q = tc_crew_no(t.card.team, s);
        if (q == kTcNobody || crews_[q].order < 0) continue;
        const int16_t goal = crews_[q].order;
        const bool gone = tc_goal_state(goal, t.card.team) == GoalState::Gone;
        if (gone) tc_thinker_hears(t, ThinkerWords::kFlags, "there is nothing left at " + tc_goal_name(goal), "gone " + std::to_string(goal));
        if (gone || (crews_[q].order_s -= dt) <= 0.0f) (void)tc_orders_crew(q, -1);
    }
    if ((t.reports_s += dt) >= kReportsEvery) { // what the radio brings
        t.reports_s = 0.0f;
        const auto report = [&](uint32_t e) {
            if (e == SpatialGrid::kInvalidId || !tc_somebody(e) || !tc_is_up(e) || tc_team_of(e) == t.card.team || tc_of(e).masked) return;
            ThinkerSight* k = tc_thinker_knows(t, e);
            if (k == nullptr) {
                ThinkerSight fresh;
                fresh.who = e;
                fresh.life = tc_of(e).life_no;
                fresh.foe = true;
                fresh.number = ++t.foes;
                t.seen.push_back(fresh);
                k = &t.seen.back();
            }
            k->when = now;
            k->at = tc_feet_of(e);
            k->place = map_words_.At(nav_, k->at);
        };
        const std::vector<float>& marked = t.card.team == 1u ? army_.spotted_by_t1_timer : army_.spotted_by_t2_timer;
        for (uint32_t i = 0u; i < army_.active_count; ++i) {
            if (army_.alive[i] == 0u) continue;
            if (army_.team[i] == t.card.team) { if (i < bots() && army_.own_sight_age[i] < kReportsEvery) report(army_.react_target_id[i]); }
            else if (marked[i] > 0.0f) report(i);
        }
        std::erase_if(t.seen, [&](const ThinkerSight& k) { return now - k.when > 2.0f * kReported || !tc_somebody(k.who) || k.life != tc_of(k.who).life_no; });
    }
    if (t.slept_s >= (t.picks ? kPickerLooks : (t.wake_s > 0.0f ? t.wake_s : kLooksAtLeast))) t.woken = true;
}

// "S3 S5 take B; S7 hold C; all take A; S4 free". The answer: what cannot be done, and who does not listen
std::string WarSimulation::Impl::tc_commander_says(Thinker& t, const ThinkerWords& w) {
    std::string wrong;
    const auto no = [&](const std::string& text) { wrong += "! " + text + "\n"; };
    const uint32_t n = tc_bot_squads(t.card.team);
    if (w.clear) tc_commander_off(t);
    for (const Wish& x : w.wishes) {
        const std::string said = " (\"" + WishText(x) + "\" is left out)";
        const bool free = x.does == WishDo::Fight, here = x.does == WishDo::Stay || x.at == "HERE";
        if (x.when != 0u) { no("a squad has one order at a time, without then and else" + said); continue; }
        if (x.squads.empty() || x.squads.front() == "SQUAD") { no("say which squads: S3 S5 take B, or all take B" + said); continue; }
        if (!free && !here && x.does != WishDo::Take && x.does != WishDo::Hold && x.does != WishDo::Go && x.does != WishDo::Walk) { no("a squad can take or hold a flag, or be free" + said); continue; }
        int16_t goal = -1;
        if (!free && !here) {
            goal = tc_goal_at(map_words_.Find(x.at));
            if (goal < 0) {
                std::string names;
                for (const GoalNow& g : tc_goals_now(t)) names += (names.empty() ? "" : ", ") + tc_goal_name(g.goal);
                no("where to? There is " + (names.empty() ? "nothing to fight about" : names) + said);
                continue;
            }
        }
        std::vector<uint32_t> squads;
        for (const std::string& s : x.squads) {
            if (s == "ALL") for (uint32_t k = 1u; k <= n; ++k) squads.push_back(k);
            else squads.push_back(static_cast<uint32_t>(std::strtoul(s.c_str() + 1u, nullptr, 10)));
        }
        std::string deaf, missing;
        for (const uint32_t s : squads) {
            const uint32_t q = tc_crew_no(t.card.team, s);
            if (q == kTcNobody) { missing += " S" + std::to_string(s); continue; }
            const int16_t to = here ? tc_goal_near(tc_crew_now(q).at, 0u) : goal;
            const bool news = crews_[q].order != to;
            if (!tc_orders_crew(q, to)) deaf += " S" + std::to_string(s);
            if (news && to >= 0) tc_asks_people(t, q, to);
        }
        if (!missing.empty()) no("there is no" + missing + ", they go from S1 to S" + std::to_string(n));
        if (!deaf.empty()) no("other plans of their own:" + deaf);
    }
    return wrong;
}

// People and AI players of that squad get to read it. What they do is up to them
void WarSimulation::Impl::tc_asks_people(Thinker& t, uint32_t q, int16_t goal) {
    const std::string order = (tc_goal_state(goal, t.card.team) == GoalState::Ours ? "hold " : "take ") + tc_goal_name(goal);
    if (tc_people_in(q * 4u) > 0u) {
        const uint8_t squad = tc_squad_id(q * 4u);
        tc_tell_all("[SQUAD] " + t.card.tag + ": " + TcSquadLabel(squad) + ", " + order + ", please", t.card.team, squad);
    }
    for (Thinker& o : thinkers_) {
        if (o.who >= bots() || (o.who >> 2u) != q || tc_alone(o.who) || tc_stabber(o.who) != nullptr) continue;
        tc_thinker_hears(o, ThinkerWords::kChat, "your commander " + t.card.tag + " wants your squad to " + order, "commander");
        if (!o.picks || o.told) continue; // a comrade has asked for something else
        o.asked = { order, kTcNobody, true };
        o.woken = true;
    }
}

// The whole of it, as short as it can be
std::string WarSimulation::Impl::tc_commander_look(const Thinker& t) const {
    const uint32_t n = tc_bot_squads(t.card.team);
    uint32_t up = 0u, all = 0u;
    tc_side_of_theirs(t, [&](uint32_t i) { ++all; up += tc_is_up(i) ? 1u : 0u; });
    std::string r = std::string("you: commander of the ") + (t.card.team == 1u ? "US" : "RU") + ", " + std::to_string(up) + " of " + std::to_string(all) + " soldiers up\n";
    const auto two = [](uint32_t at, uint32_t near_it) { return std::to_string(at) + (near_it > 0u ? "+" + std::to_string(near_it) : std::string{}); };
    for (const GoalNow& g : tc_goals_now(t)) r += tc_goal_name(g.goal) + " (" + tc_goal_is(g.goal, t.card.team) + "): we " + two(g.ours_at, g.ours_near) + ", they " + two(g.foes_at, g.foes_near) + "\n";
    std::vector<std::string> by_flag(map_words_.Flags().size() + 1u);
    std::string down, people;
    for (uint32_t s = 1u; s <= n; ++s) {
        const uint32_t q = tc_crew_no(t.card.team, s);
        if (q == kTcNobody) continue;
        const CrewNow c = tc_crew_now(q);
        const std::string name = "S" + std::to_string(s), order = crews_[q].order < 0 ? std::string{} : " >" + tc_goal_name(crews_[q].order) + (crews_[q].obeys ? "" : " no");
        if (!c.people.empty()) people += (people.empty() ? "people: " : "; ") + name + " " + c.people;
        if (c.up == 0u) { down += (down.empty() ? "down: " : ", ") + name + order; continue; }
        std::string& line = by_flag[c.place < map_words_.Places().size() ? map_words_.Places()[c.place].flag : map_words_.Flags().size()];
        line += (line.empty() ? "" : ", ") + name + " " + std::to_string(c.up) + order;
    }
    for (size_t f = 0u; f < by_flag.size(); ++f) if (!by_flag[f].empty()) r += (f < map_words_.Flags().size() ? "near " + map_words_.Flags()[f].code : std::string("elsewhere")) + ": " + by_flag[f] + "\n";
    if (!down.empty()) r += down + "\n";
    if (!people.empty()) r += people + "\n";
    return r;
}

// For a head that only picks one of several answers: where to with each of a few squads, those first who have been without an order for the longest time
std::vector<ThinkerQuestion> WarSimulation::Impl::tc_commander_choices(Thinker& t, std::string& state) {
    std::vector<ThinkerQuestion> all;
    state = "There is nothing to decide at the moment.";
    if (round_over_ || tc_nobody_moves()) return all;
    const uint8_t team = t.card.team;
    const bool rush = IsRushMode(match_config_.mode);
    const std::string what = rush ? "station " : "flag ";
    const std::vector<GoalNow> goals = tc_goals_now(t);
    struct Squad { uint32_t s, q; CrewNow now; float left; };
    std::vector<Squad> squads;
    for (uint32_t s = 1u; s <= tc_bot_squads(team); ++s) {
        const uint32_t q = tc_crew_no(team, s);
        if (q == kTcNobody) continue;
        Squad x{ s, q, tc_crew_now(q), crews_[q].order < 0 ? 0.0f : crews_[q].order_s };
        if (x.now.up > 0u && x.now.people.empty() && x.now.place != MapWords::kNowhere) squads.push_back(std::move(x));
    }
    uint32_t held = 0u;
    for (const GoalNow& g : goals) held += tc_goal_state(g.goal, team) == GoalState::Ours ? 1u : 0u;
    state = "You command one of two armies. " + (rush ? std::string(team == 1u ? "Your side wins by blowing up the stations." : "Your side wins as long as the stations stand.")
        : "Your side holds " + std::to_string(held) + " of " + counted(static_cast<uint32_t>(goals.size()), "flag", "flags") + ". The side that holds more flags wins, and a flag falls to the side with more soldiers at it.");
    const auto about = [&](const GoalNow& g) {
        return what + tc_goal_name(g.goal) + " (" + tc_goal_is(g.goal, team) + "): " + counted(g.ours_at, "soldier", "soldiers") + " of yours there, " + counted(g.ours_near, "more", "more") + " nearby, " +
            counted(g.foes_at + g.foes_near, "enemy", "enemies") + " seen there, " + counted(g.sent, "squad", "squads") + " sent there by you";
    };
    const auto verb = [&](const GoalNow& g, bool large) { const bool ours = tc_goal_state(g.goal, team) == GoalState::Ours; return std::string(large ? (ours ? "Hold " : "Take ") : (ours ? "hold " : "take ")); };
    if (!t.asked.text.empty()) { // a soldier has written to them
        ThinkerQuestion q;
        q.name = "chat";
        q.asks = "You are " + t.card.tag + ", the commander. A soldier of your side has just written to you: \"" + t.asked.text + "\". What do they want you to do?";
        for (const GoalNow& g : goals) {
            std::vector<std::pair<float, uint32_t>> close;
            for (const Squad& s : squads) close.push_back({ distance(s.now.at, tc_goal_pos(g.goal)), s.s });
            std::sort(close.begin(), close.end());
            std::string who;
            for (size_t k = 0u; k < std::min<size_t>(close.size(), 3u); ++k) who += "S" + std::to_string(close[k].second) + " ";
            const std::string name = tc_goal_name(g.goal);
            if (!who.empty()) q.options.push_back({ "say team \"Three squads to " + name + ", move\"; " + who + verb(g, false) + name, "Send some squads to " + about(g) });
            q.options.push_back({ "say team \"Everybody to " + name + "\"; all " + verb(g, false) + name, "Send everybody to " + what + name });
        }
        q.options.push_back({ "carry on", "Nothing: they are only talking, joking or asking something, or it is not meant for you" });
        q.options.push_back({ "say team \"Can't do that\"", "Something that is none of these" });
        t.asked.text.clear();
        all.push_back(std::move(q));
        return all;
    }
    std::stable_sort(squads.begin(), squads.end(), [](const Squad& a, const Squad& b) { return a.left < b.left; });
    for (const Squad& s : squads) {
        if (all.size() >= kSquadsAtOnce || s.left > kOrderCounts - kAsksAgain) break;
        const TcCrew& c = crews_[s.q];
        const std::vector<MapWords::Road> roads = map_words_.Roads(s.now.place);
        ThinkerQuestion q;
        q.name = "S" + std::to_string(s.s);
        q.asks = "Squad " + q.name + " has " + counted(s.now.up, "soldier", "soldiers") + " on their feet" + (c.order >= 0 ? " and was sent to " + what + tc_goal_name(c.order) + " by you" : std::string(" and no order")) + ". Where do you send this squad?";
        for (const GoalNow& g : goals) {
            const uint32_t place = map_words_.Find(map_words_.Flags()[g.flag].code);
            q.options.push_back({ q.name + " " + verb(g, false) + tc_goal_name(g.goal), verb(g, true) + about(g) + ". It is " + how_long(place < roads.size() && roads[place].m < 1e6f ? roads[place].m : flat_distance(s.now.at, tc_goal_pos(g.goal))) + " for this squad" });
        }
        q.options.push_back({ q.name + " free", "Nowhere: let this squad decide by itself" });
        all.push_back(std::move(q));
    }
    return all;
}

// What they have done in this round, for the Battlelog
TcDeeds WarSimulation::Impl::tc_commander_deeds(const Thinker& t) const {
    TcDeeds d;
    d.name = t.card.tag;
    d.mind = TcPlayedBy::Ai;
    d.model = t.card.model;
    d.effort = t.card.effort;
    d.team = t.card.team;
    d.score = t.points;
    d.seconds = static_cast<int32_t>(t.commands_s);
    return d;
}

// What an AI player could do right now, for a head that writes nothing and only picks one of several answers (a decision model, see
// ai/ai_table.h). Whoever picks has no memory and has read no rules. So every answer says in plain words what speaks for it and against it, and
// nothing that they could not know. Such models take words literally and are bad with bare numbers: a number stands behind the word that says what
// it means. Member functions of WarSimulation::Impl, included at the end of war_simulation.cpp after tc_thinkers_play.inl.

namespace {

constexpr float kThinkerFar = 25.0f;       // m: nobody is stalked from farther away
constexpr float kThinkerRemembers = 45.0f; // s: where they have been, and what has not worked
constexpr size_t kThinkerPreys = 4u, kThinkerSightings = 4u;

std::string counted(uint32_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1u ? one : many); }
std::string how_far(float m) {
    return std::string(m < 3.5f ? "within reach" : (m < 8.0f ? "a few steps away" : (m < 16.0f ? "close by" : (m < 26.0f ? "some way off" : "far off")))) + " (" + whole(m) + " m)";
}
std::string how_long(float m) { return std::string(m < 15.0f ? "a few steps" : (m < 40.0f ? "a short walk" : (m < 80.0f ? "a walk" : "a long walk"))) + " (" + whole(m) + " m)"; }
std::string how_likely(float unseen) {
    return std::string(unseen >= 0.8f ? "you would most likely stay undiscovered" : (unseen >= 0.6f ? "you would probably stay undiscovered" : (unseen >= 0.4f ? "it is open whether they would find you out" :
        (unseen >= 0.2f ? "they would probably find you out" : "they would almost certainly find you out")))) + " (" + whole(100.0f * unseen) + "% unseen)";
}
std::string how_many(float share) {
    return std::string(share < 0.15f ? "hardly any" : (share < 0.4f ? "about a third" : (share < 0.6f ? "about half" : (share < 0.85f ? "most" : "nearly all")))) + " of the enemies are behind you by now";
}

} // namespace

// How good a stab at that one looks, 0: out of the question. `eyes`: so many witnesses are all right
float WarSimulation::Impl::tc_thinker_worth(const Thinker& t, const ThinkerSight& k, int eyes) const {
    const uint32_t i = t.who;
    if (!k.foe || match_.time_s - k.when > 2.5f || !tc_grabs(i, k.who)) return 0.0f;
    const Vec3 at = tc_feet_of(i);
    const float d = flat_distance(k.at, at), up = std::fabs(k.at.y - at.y);
    if (d > 30.0f || up > 3.0f || k.pace > 2.6f) return 0.0f;
    const float aside = std::fabs(wrap_angle(std::atan2(at.x - k.at.x, at.z - k.at.z) - k.yaw)), front = 0.5f * deg_to_rad(rules_->melee.front_deg);
    const float many = static_cast<float>(tc_thinker_witnesses(t, k.who));
    float v = (k.pace < 0.5f ? 1.5f : 1.0f) * (aside > front ? 1.6f : 1.0f) * std::exp(-0.8f * std::max(0.0f, many - std::max(0.0f, static_cast<float>(eyes)))) / (6.0f + d + 3.0f * up);
    if (d < 16.0f && tc_spy(i) != nullptr) v *= 0.2f + tc_odds(i, k.who, d / 4.2f + rules_->melee.kill_delay_s).unseen;
    return v;
}

std::string WarSimulation::Impl::tc_thinker_side(uint32_t i, const Vec3& q) const {
    const Vec3 p = tc_feet_of(i);
    const float a = wrap_angle(std::atan2(q.x - p.x, q.z - p.z) - army_.aim_yaw[i]);
    return std::fabs(a) < 0.8f ? "ahead" : (std::fabs(a) > 2.35f ? "behind you" : (a > 0.0f ? "to the right" : "to the left"));
}

// An enemy, and what a stab would be like
std::string WarSimulation::Impl::tc_thinker_prey(const Thinker& t, const ThinkerSight& k) const {
    const uint32_t i = t.who;
    const Vec3 at = tc_feet_of(i);
    const float look = std::fabs(wrap_angle(std::atan2(at.x - k.at.x, at.z - k.at.z) - k.yaw)), d = flat_distance(k.at, at);
    std::string r = "T" + std::to_string(k.number) + ", " + how_far(d) + " " + tc_thinker_side(i, k.at) + ", " + (k.pace > 3.0f ? "runs" : (k.pace > 0.5f ? "walks" : "stands still")) +
        (look < 0.6f ? " and looks at you" : (look > 2.0f ? " with the back to you" : " and looks somewhere else"));
    if (look < 0.5f * deg_to_rad(rules_->melee.front_deg)) r += ", so you have to get round to its back first";
    if (k.who < bots() && army_.own_sight_age[k.who] < 1.5f) r += ", busy shooting";
    if (!k.now) r += ", out of your sight for " + whole(std::max(1.0f, match_.time_s - k.when)) + " s";
    const TcSpy* const role = tc_stabber(i);
    if (role == nullptr || !role->covered) return r; // they know anyway
    const uint32_t eyes = tc_thinker_witnesses(t, k.who);
    r += eyes == 0u ? ", nobody else would see the stab" : ", " + counted(eyes, "other enemy", "other enemies") + " would see the stab";
    if (tc_spy(i) != nullptr) r += ", " + how_likely(tc_odds(i, k.who, d / 4.2f + rules_->melee.kill_delay_s).unseen);
    return r;
}

// Is that the flag closest to the base of 'U' or 'R'?
bool WarSimulation::Impl::tc_first_flag(uint32_t flag, char base) const {
    float least = 1e9f, own = 1e9f;
    for (const MapWords::Flag& b : map_words_.Flags()) if (b.base && b.code.starts_with(base)) {
        for (const MapWords::Flag& o : map_words_.Flags()) if (!o.base) least = std::min(least, flat_distance(o.at, b.at));
        own = std::min(own, flat_distance(map_words_.Flags()[flag].at, b.at));
    }
    return !map_words_.Flags()[flag].base && own < 1e8f && own <= least;
}

// "flag C (theirs)", "their base". `where`: and which one that is for people who don't know the letters, "the flag near our base"
std::string WarSimulation::Impl::tc_thinker_flag(const Thinker& t, uint32_t flag, bool where) const {
    const MapWords::Flag& f = map_words_.Flags()[flag];
    if (f.base) return f.code.starts_with(t.card.team == 2u ? 'R' : 'U') ? "our base" : "their base";
    if (IsRushMode(match_config_.mode)) return "station " + f.code;
    for (size_t c = 0u; c < std::min(cps_.size(), cp_words_.size()); ++c) {
        if (cp_words_[c] != f.code) continue;
        std::string r = "flag " + f.code + (cps_[c].owner_team == 0 ? " (free)" : (cps_[c].owner_team == static_cast<int32_t>(t.card.team) ? " (ours)" : " (theirs)"));
        if (where) r += tc_first_flag(flag, t.card.team == 2u ? 'R' : 'U') ? ", the first flag from our base" : (tc_first_flag(flag, t.card.team == 2u ? 'U' : 'R') ? ", the first flag from their base" : "");
        return r;
    }
    return "the middle of the map";
}

std::vector<ThinkerQuestion> WarSimulation::Impl::tc_thinker_choices(Thinker& t, std::string& state) {
    // What has happened since the last question, without what people are called and what they write in the chat: that stays on this computer
    std::string news;
    for (const Thinker::News& n : t.news) if (!n.chat) news += (news.empty() ? "" : "; ") + n.text;
    for (size_t a = news.find('"'); a != std::string::npos; a = news.find('"', a)) {
        const size_t b = news.find('"', a + 1u);
        news.erase(a, b == std::string::npos ? b : b + 1u - a);
        if (a > 0u && a < news.size() && news[a - 1u] == ' ' && news[a] == ' ') news.erase(a, 1u);
        else if (a > 1u && news[a - 1u] == ' ' && news[a - 2u] == ':') news.erase(a - 2u, 2u);
    }
    tc_thinker_has_looked(t);
    std::vector<ThinkerQuestion> all;
    if (t.card.job == ThinkerJob::Commander) {
        all = tc_commander_choices(t, state);
        if (!all.empty() && !news.empty()) state += " Just now: " + news + ".";
        return all;
    }
    const uint32_t i = t.who;
    if (!t.asked.text.empty() && i < bots() && !round_over_) { // somebody has written to them: that first
        const bool spots = t.asked.spots;
        if (spots) all = tc_thinker_asked_spot(t, state);
        else all.push_back(tc_thinker_asked(t, state));
        t.asked.before = spots ? std::string{} : t.asked.text; // they may want to know more about it
        t.asked.text.clear(); // who it was they still have to know
        t.answers = true;
        return all;
    }
    t.answers = false;
    if (t.told && t.at < t.wishes.size() && (tc_thinker_has_gun(i) || t.list_s < 60.0f)) { // somebody counts on it
        state = "There is nothing to decide at the moment.";
        return all;
    }
    if (tc_thinker_has_gun(i)) {
        all = tc_thinker_fight_choices(t, state);
        if (!all.empty() && !news.empty()) state += " Just now: " + news + ".";
        return all;
    }
    const TcSpy* const role = i < bots() ? tc_stabber(i) : nullptr;
    state = "There is nothing to decide at the moment.";
    if (!t.up || round_over_ || role == nullptr || tc_[i].scene >= 0) return all;
    const float now = match_.time_s;
    const Vec3 at = tc_feet_of(i);
    const bool leads = tc_spy(i) != nullptr;
    const Wish* const on = t.at < t.wishes.size() ? &t.wishes[t.at] : nullptr;
    ThinkerQuestion q;
    q.name = "do";
    q.asks = std::string("You are a soldier in a gunfight between two armies: ") + (leads ? "a spy" : "the comrade of a spy") + " behind the enemy's lines, dressed as one of them, with " +
        (leads ? "nothing but a knife" : "a knife and claymore mines, no gun") + ". The aim: " + (leads ? "stab" : "kill") + " as many enemies as you can" + (leads ? ". " : ", with the knife and with the mines. ") +
        "A stab only works from behind or from the side. When other enemies see it, all of them know you and shoot at you, and you are most likely dead within seconds. " +
        "The kill counts all the same, and about a minute later you are back among them. So a stab you can do now is worth more than a better one that may never come. " +
        (leads ? "What works: go to where many of them are, stab one from behind, and go on to the next. " :
                 "What works: put the mines where many of them run, stab one from behind, and go on to the next. ") +
        "Waiting gains nothing. T1, T2 are enemies, B1, B2 are places. Which of these is the best thing to do now?";
    // What has not worked a moment ago is worth knowing
    const auto put = [&](std::string order, std::string about) {
        const std::string verb = order.substr(0u, order.find(' ')), whom = order.size() > verb.size() ? order.substr(verb.size() + 1u, order.find(' ', verb.size() + 1u) - verb.size() - 1u) : std::string{};
        for (const Thinker::Failed& f : t.failed) {
            if (now - f.when > kThinkerRemembers || f.does != verb || f.at != whom) continue;
            about += ". You have tried that " + whole(now - f.when) + " s ago: " + (f.why.empty() ? std::string("it did not work") : f.why);
            break;
        }
        q.options.push_back({ std::move(order), std::move(about) });
    };

    const uint32_t here = map_words_.At(nav_, at);
    const std::vector<MapWords::Road> roads = map_words_.Roads(here);
    const auto the_place = [&](uint32_t place) { // "flag A (theirs)", "the locker room near flag B (ours)"
        const MapWords::Place& p = map_words_.Places()[place];
        const std::string flag = tc_thinker_flag(t, p.flag);
        return p.code == map_words_.Flags()[p.flag].code ? flag : "the " + p.kind + " near " + flag;
    };
    if (t.slips_s > 0.0f) put("carry on", "Keep out of their sight for another " + whole(t.slips_s) + " s");
    else if (on != nullptr) {
        const std::string since = ", for " + whole(t.step_s) + " s now";
        const ThinkerSight* const prey = on->does == WishDo::Stab ? tc_thinker_knows(t, t.prey) : nullptr;
        std::string about = "Go on with what you are at" + since + ": " + WishText(*on);
        if (prey != nullptr) about = "Go on after " + tc_thinker_prey(t, *prey);
        else if (on->does == WishDo::Go && t.goal_known && t.goal_who == kTcNobody && t.goal_place < roads.size()) about = "Go on to " + the_place(t.goal_place) + ", still " + how_long(std::max(flat_distance(t.goal_at, at), roads[t.goal_place].m));
        else if (on->does == WishDo::Follow && t.goal_known) about = "Go on after the spy, " + how_far(flat_distance(t.goal_at, at));
        else if (on->does == WishDo::Stay) about = "Go on standing here and watching" + since;
        else if (on->does == WishDo::Mingle) about = "Go on standing among them" + since;
        else if (on->does == WishDo::Hide) about = "Go on keeping out of their sight" + since;
        else if (on->does == WishDo::Host) about = "Go on waiting for comrades in your corner" + since;
        else if (on->does == WishDo::Mine) about = "Go on putting down your claymore" + since;
        put("carry on", std::move(about));
    }

    // Somebody to stab: the four that look best
    std::vector<std::pair<float, const ThinkerSight*>> preys;
    std::map<uint32_t, std::pair<uint32_t, float>> there; // by place: how many of them, and how long ago that was. 0: they are in view
    uint32_t in_view = 0u, watched = 0u, idle = 0u;
    for (const ThinkerSight& k : t.seen) {
        if (!k.foe) continue;
        if (k.place != MapWords::kNowhere && now - k.when < kThinkerRecalls) {
            auto& p = there.try_emplace(k.place, 0u, 1e6f).first->second;
            ++p.first;
            p.second = std::min(p.second, k.now ? 0.0f : std::max(1.0f, now - k.when));
        }
        if (k.now) {
            ++in_view;
            if (tc_faces(k.who, at, 24.0f, 0.3f)) ++watched;
            if (k.still > 1.0f && flat_distance(k.at, at) < 25.0f && std::fabs(k.at.y - at.y) < 2.5f) ++idle;
        }
        if (const float v = tc_thinker_worth(t, k, t.strike_eyes); v > 0.0f && flat_distance(k.at, at) < kThinkerFar) preys.push_back({ v, &k });
    }
    std::sort(preys.begin(), preys.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    for (size_t k = 0u; k < std::min(preys.size(), kThinkerPreys); ++k) {
        const ThinkerSight& s = *preys[k].second;
        const uint32_t eyes = tc_thinker_witnesses(t, s.who);
        if (on != nullptr && on->does == WishDo::Stab && t.prey == s.who && t.slips_s <= 0.0f && (on->eyes < 0 || static_cast<int>(eyes) <= on->eyes)) continue; // that is what they are at
        // Should it look worse than now once they are there, the body waits, and they are asked again
        put("stab T" + std::to_string(s.number) + " eyes " + std::to_string(role->covered ? std::max(eyes, 1u) : 99u), "Stab " + tc_thinker_prey(t, s));
    }

    const uint32_t left = army_.gear[i].gadget2 == static_cast<uint8_t>(KitGadgetId::Claymore) ? tc_[i].gadget_left[1] : 0u;
    if (left > 0u && (on == nullptr || on->does != WishDo::Mine) && tc_things_of(i, KitGadgetId::Claymore) < static_cast<uint32_t>(std::max(1, GetTcGadgetSpec(KitGadgetId::Claymore).max_placed))) {
        uint32_t node = UINT32_MAX;
        float yaw = 0.0f;
        if (tc_mine_spot(t.trod, army_.team[i], at, 26.0f, node, yaw)) {
            const Vec3 spot{ nav_.node_x[node], nav_.node_y[node], nav_.node_z[node] };
            put("mine", "Put a claymore where you have seen them run, " + how_far(flat_distance(spot, at)) + " " + tc_thinker_side(i, spot) + ": it kills whoever comes past, and nobody knows it was you. You have " + std::to_string(left));
        }
        for (const NotedWay& w : tc_noted_ways(t)) if (const std::string puts = tc_noted_thing(t, w); !puts.empty()) put(puts, "Put a claymore at " + w.about);
    }

    // Where to go: the flags and their base, and wherever they have seen somebody. Whoever forgets everything between two questions would run to
    // and fro between the rooms next door, so all of these are worth the walk, and the body finds the way
    if (here < map_words_.Places().size()) {
        const auto go = [&](uint32_t place, std::string about) {
            const MapWords::Place& p = map_words_.Places()[place];
            if (on != nullptr && on->does == WishDo::Go && on->at == p.code && t.slips_s <= 0.0f) return;
            for (const Thinker::Been& b : t.been) if (b.place == place && now - b.when < kThinkerRemembers) about += ", you were there " + whole(now - b.when) + " s ago";
            put("go " + p.code, std::move(about));
        };
        const auto seen = [](uint32_t men, float ago) { return counted(men, "enemy", "enemies") + (ago <= 0.0f ? " there now" : " there " + whole(ago) + " s ago"); };
        std::vector<std::pair<float, uint32_t>> sightings;
        for (const auto& [place, who] : there) {
            if (place == here || roads[place].first == MapWords::kNowhere || !tc_thinker_may(t, map_words_.Places()[place].at)) continue;
            sightings.push_back({ -static_cast<float>(who.first) / ((1.0f + 0.05f * who.second) * (25.0f + roads[place].m)), place });
        }
        std::sort(sightings.begin(), sightings.end());
        if (sightings.size() > kThinkerSightings) sightings.resize(kThinkerSightings);
        for (const auto& [worth, place] : sightings) go(place, "Go to " + the_place(place) + ", " + how_long(roads[place].m) + ": " + seen(there[place].first, there[place].second));
        for (uint32_t f = 0u; f < map_words_.Flags().size(); ++f) {
            const MapWords::Flag& flag = map_words_.Flags()[f];
            const uint32_t place = map_words_.Find(flag.code);
            if (place == MapWords::kNowhere || place == here || roads[place].first == MapWords::kNowhere || !tc_thinker_may(t, flag.at)) continue;
            if (std::any_of(sightings.begin(), sightings.end(), [&](const auto& s) { return s.second == place; })) continue;
            const std::string name = tc_thinker_flag(t, f);
            if (name == "our base") continue;
            std::pair<uint32_t, float> around{ 0u, 1e6f };
            for (const auto& [p, who] : there) if (map_words_.Places()[p].flag == f) { around.first += who.first; around.second = std::min(around.second, who.second); }
            bool falls = false;
            for (size_t c = 0u; c < std::min(cps_.size(), cp_words_.size()); ++c) falls = falls || (cp_words_[c] == flag.code && !flag.base && cps_[c].owner_team != 0 && std::fabs(cps_[c].capture_progress) < 0.95f);
            go(place, "Go to " + name + ", " + how_long(roads[place].m) + ": " + (flag.base ? "all of them set out from there" : (around.first > 0u ? seen(around.first, around.second) : std::string("you have seen nobody there lately"))) + (falls ? ", it is changing hands right now" : ""));
        }
    }

    if (role->covered) {
        if (idle > 0u && (on == nullptr || on->does != WishDo::Mingle)) put("mingle 8s", "Stand among those who stand about near you, " + std::to_string(idle) + " of them, as if you belonged there, and wait for a chance");
        if (on == nullptr || on->does != WishDo::Stay) put("stay 5s", "Stand still here and watch, " + (in_view > 0u ? std::to_string(in_view) + " of them in view" : std::string("nobody in view")));
    }
    const bool wary = !role->covered || role->open_s > 0.0f || tc_[i].checked_by != kTcNobody; // there is something to hide from
    if (t.slips_s <= 0.0f && (on == nullptr || on->does != WishDo::Hide) && wary && (!role->covered || watched > 0u)) {
        std::string about = "Get out of their sight, " + std::to_string(watched) + " of them can see you here";
        if (!role->covered && (leads || guests_recover_)) about += ". After " + whole(kCoverBack) + " s unseen nobody knows you any more";
        put("hide", std::move(about));
    }
    const uint32_t spy = spies_[t.card.team == 2u ? 1u : 0u].who;
    if (!leads && spy != kTcNobody && tc_is_up(spy) && (on == nullptr || on->does != WishDo::Follow)) {
        if (const float d = flat_distance(tc_feet_of(spy), at); d > 10.0f) put("follow SPY", "Back to the spy you have come with, " + how_far(d) + " " + tc_thinker_side(i, tc_feet_of(spy)));
    }
    if (leads && role->covered) {
        const auto room = static_cast<uint32_t>(std::count(role->guests.begin(), role->guests.end(), kTcNobody));
        const std::string behind = how_many(role->through);
        if (spy_guests_ && room > 0u && (on == nullptr || on->does != WishDo::Host)) put("host", "Wait in a quiet corner, so that comrades can join you unseen: room for " + std::to_string(room) + ", " + behind);
        if (spy_beacons_ && role->beacon_left && (on == nullptr || on->does != WishDo::Beacon)) put("beacon", "Put your only radio beacon down here, comrades can come in there from now on: " + behind);
        if (IsRushMode(match_config_.mode) && t.card.team == 1u) for (uint32_t m = 0u; m < rush_mcom_count_; ++m) {
            const RushMcomState& c = rush_mcoms_[m].state;
            if (c.sector != rush_sector_ || c.state != 0u) continue;
            const std::string code(1u, static_cast<char>('A' + c.index));
            if (on != nullptr && on->does == WishDo::Plant && on->at == code) continue;
            put("plant " + code, "Set the charge at station " + code + ", " + how_far(flat_distance(c.pos, at)) + " " + tc_thinker_side(i, c.pos) + ". That is what your side has to do to win, and it is loud");
        }
    }

    // What they see, no more than matters here
    const uint32_t hp = static_cast<uint32_t>(std::max(0.0f, army_.health[i]));
    state = !role->covered ? "The enemies have found out who you are and shoot at you" + (leads || guests_recover_ ? ". Nobody has seen you for " + whole(role->unseen_s) + " s now" : std::string{}) + "." :
        (role->open_s > 0.0f ? "They take you for one of them, but for another " + whole(role->open_s) + " s they may wonder about you." : "Nobody suspects you: they take you for one of them.");
    state += std::string(" You are ") + (hp >= 80u ? "unhurt" : (hp >= 50u ? "hurt" : (hp >= 25u ? "badly hurt" : "almost dead")));
    if (here < map_words_.Places().size()) state += ", at " + map_words_.Places()[here].code + " (" + map_words_.Places()[here].kind + ")";
    state += dark_ && tc_dark_at(at) ? ", in the dark. " : ". ";
    state += in_view == 0u ? "No enemy is in view." : in_view == 1u ? std::string("One enemy is in view and ") + (watched == 0u ? "does not look at you." : "can see you.") :
        std::to_string(in_view) + " enemies are in view, " + (watched == 0u ? "none of them looks at you." : std::to_string(watched) + " of them can see you.");
    if (!news.empty()) state += " Just now: " + news + ".";
    state += tc_notes_told(t.card.team);
    if (q.options.size() > 1u) all.push_back(std::move(q));
    return all;
}

// ---------------------------------------------------------------------------------------------------------------------
// With people around, and with a gun
// ---------------------------------------------------------------------------------------------------------------------

// Where to, for somebody with a gun. The shooting is the body's business
std::vector<ThinkerQuestion> WarSimulation::Impl::tc_thinker_fight_choices(Thinker& t, std::string& state) {
    std::vector<ThinkerQuestion> all;
    const uint32_t i = t.who;
    state = "There is nothing to decide at the moment.";
    if (!t.up || round_over_ || tc_[i].scene >= 0 || army_.squad_ordered[i] != 0u || army_.own_sight_age[i] < 2.0f) return all;
    const bool rush = IsRushMode(match_config_.mode), leads = t.card.job == ThinkerJob::Leader;
    const uint8_t team = t.card.team;
    const float now = match_.time_s;
    const Vec3 at = tc_feet_of(i);
    const Wish* const on = t.at < t.wishes.size() ? &t.wishes[t.at] : nullptr;
    ThinkerQuestion q;
    q.name = "do";
    q.asks = std::string("You are ") + (leads ? "the leader of a squad of four" : "a soldier") + " in a gunfight between two armies. You shoot, take cover and help others without being told, all there is to decide is where to go. " +
        (!rush ? "The side that holds more flags wins, and a flag falls to the side with more soldiers at it." : team == 1u ? "Your side wins by blowing up the stations." : "Your side wins as long as the stations stand.") + " Which of these is the best thing to do now?";
    if (on != nullptr) q.options.push_back({ "carry on", "Go on with what you are at, for " + whole(t.step_s) + " s now: " + WishText(*on) });
    const uint32_t here = map_words_.At(nav_, at);
    const std::vector<MapWords::Road> roads = map_words_.Roads(here);
    uint32_t held = 0u, flags = 0u;
    for (uint32_t f = 0u; f < map_words_.Flags().size(); ++f) {
        const MapWords::Flag& flag = map_words_.Flags()[f];
        const uint32_t place = map_words_.Find(flag.code);
        const int16_t goal = flag.base ? int16_t{ -1 } : tc_goal_at(place);
        if (goal < 0) continue;
        const bool ours = tc_goal_state(goal, team) == GoalState::Ours;
        ++flags;
        held += ours ? 1u : 0u;
        if (on != nullptr && on->does == (ours ? WishDo::Hold : WishDo::Take) && on->at == flag.code) continue;
        uint32_t men = 0u;
        for (const ThinkerSight& k : t.seen) men += k.foe && now - k.when < kThinkerRecalls && k.place < map_words_.Places().size() && map_words_.Places()[k.place].flag == f ? 1u : 0u;
        std::string about = std::string(ours ? "Hold " : "Take ") + tc_thinker_flag(t, f) + ", " + how_long(place < roads.size() && roads[place].m < 1e6f ? roads[place].m : flat_distance(flag.at, at)) + ": " +
            (men > 0u ? "you have seen " + counted(men, "enemy", "enemies") + " there" : std::string("you have seen nobody there lately"));
        if (!rush && cps_[static_cast<size_t>(goal)].owner_team != 0 && std::fabs(cps_[static_cast<size_t>(goal)].capture_progress) < 0.95f) about += ours ? ", it is about to be lost" : ", it is about to fall";
        const std::string order = (ours ? "hold " : "take ") + flag.code + (ours ? " 60s" : "");
        q.options.push_back({ leads ? "squad " + order + "; " + order : order, std::move(about) });
    }
    if (const ThinkerGoal g = tc_thinker_finds(t, "LEADER"); g.known && (on == nullptr || on->does != WishDo::Follow)) q.options.push_back({ "follow LEADER", "Go with the leader of your squad, " + how_far(flat_distance(g.at, at)) });
    for (const NotedWay& w : tc_noted_ways(t)) { // what they have been taught
        if (!w.thing.empty()) {
            if (const std::string puts = tc_noted_thing(t, w); !puts.empty() && (on == nullptr || on->does != WishDo::Use)) q.options.push_back({ puts, "Put down a " + in_small(w.thing) + " at " + w.about });
            continue;
        }
        if (w.flag == UINT32_MAX) {
            if (on == nullptr || on->at != w.at) q.options.push_back({ "go " + w.at + "; then stay 60s", "Go to " + w.about });
            continue;
        }
        const std::string& code = map_words_.Flags()[w.flag].code;
        if (tc_goal_state(tc_goal_at(map_words_.Find(code)), team) == GoalState::Ours || (on != nullptr && on->at == code && on->by == w.at)) continue;
        const std::string order = "take " + code + " by " + w.at;
        q.options.push_back({ leads ? "squad " + order + "; " + order : order, "Take " + tc_thinker_flag(t, w.flag) + " by " + w.about });
    }
    const uint32_t hp = static_cast<uint32_t>(std::max(0.0f, army_.health[i]));
    state = std::string("You are ") + (hp >= 80u ? "unhurt" : (hp >= 50u ? "hurt" : (hp >= 25u ? "badly hurt" : "almost dead")));
    if (here < map_words_.Places().size()) state += ", at " + map_words_.Places()[here].code + " (" + map_words_.Places()[here].kind + ")";
    state += rush ? "." : ". Your side holds " + std::to_string(held) + " of " + counted(flags, "flag", "flags") + ".";
    if (const std::string wheels = tc_thinker_wheels(i); wheels.find("their ") != std::string::npos) state += " In view, " + wheels.substr(0u, wheels.size() - 1u) + ".";
    state += tc_notes_told(team);
    if (q.options.size() > 1u) all.push_back(std::move(q));
    return all;
}

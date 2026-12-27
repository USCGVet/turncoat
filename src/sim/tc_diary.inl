// What everybody does in a round on a TC map, written down for the Battlelog (core/tc_round_report.h). Member functions of
// WarSimulation::Impl, included at the end of war_simulation.cpp after tc_career.inl. It only looks on: no points, no random
// numbers, nothing a match could notice.

// Somebody has killed somebody of the other side.
void WarSimulation::Impl::tc_note_kill(const TcHarm& h, bool head) {
    if (round_over_ || diary_round_ != round_ || diary_.size() != tc_.size()) return;
    TcDiary& d = diary_[tc_slot(h.by)];
    const auto with = std::find_if(d.kills.begin(), d.kills.end(), [&](const auto& k) { return k.first.kind == h.arm.kind && k.first.id == h.arm.id; });
    if (with != d.kills.end()) ++with->second;
    else d.kills.push_back({ h.arm, 1 });
    if (head) ++d.headshots;
    if (h.arm.kind != TcArmKind::Knife) return;
    ++d.knifed;
    if (h.by == spies_[0].who || h.by == spies_[1].who) ++d.spy_knifed;
    if (tc_of(h.by).scene < 0) return; // only whoever is held down loses their tags
    ++d.tags;
    if (TcSeat* const s = seat_of(h.by); s != nullptr && h.target < s->tc_feud_.size()) ++s->tc_feud_[h.target].tags_you_them;
    if (TcSeat* const s = seat_of(h.target); s != nullptr && h.by < s->tc_feud_.size()) ++s->tc_feud_[h.by].tags_they_you;
}

// Once per tick; it writes once a second.
void WarSimulation::Impl::tc_keep_diary(float dt) {
    if (!config_.keeps_career && guest_first_ == UINT32_MAX) return;
    if (diary_round_ != round_ || diary_.size() != tc_.size()) {
        diary_round_ = round_;
        for_turns([&] { diary_state_ = DiaryState::Nobody; });
        diary_s_ = 0.0f;
        diary_.assign(tc_.size(), TcDiary{});
        diary_gone_.clear();
    }
    for_turns([&] { if (took_part_ && diary_state_ == DiaryState::Nobody) diary_state_ = DiaryState::Open; });
    if (round_over_ || match_.time_s <= 0.0f || (diary_s_ += dt) < 1.0f) return;
    diary_s_ -= 1.0f;
    const auto write = [&](TcDiary& d, bool up, KitId kit) {
        ++d.seconds;
        if (up) ++d.class_s[static_cast<size_t>(KitToTcSoldierClass(kit)) & 3u];
    };
    for (uint32_t i = 0u; i < army_.active_count; ++i) if (tc_somebody(i)) write(diary_[i], army_.alive[i] != 0u, static_cast<KitId>(army_.kit_id[i]));
    if (took_part_) write(diary_[tc_slot(me_)], tc_is_up(me_), player_.kit); // at home, where they are not in the army
    for (const TcSpy& s : spies_) if (s.who != kTcNobody && tc_is_up(s.who)) ++diary_[tc_slot(s.who)].spy_s;
}

// What the player has won in it, by the career on this computer
void WarSimulation::Impl::tc_report_awards(TcRoundReport& r) const {
    const TcAwards& a = rules_->awards;
    int32_t rank = 0;
    for (const TcReward& w : career_.RoundRewards()) {
        if (w.kind == TcRewardKind::Rank) rank = std::max(rank, w.of);
        if (w.kind != TcRewardKind::Award) continue;
        const TcAward& award = a.awards[static_cast<size_t>(w.of)];
        if (award.group == TcAwardGroup::None || award.group == TcAwardGroup::DogTag) continue;
        const auto it = std::find_if(r.awards.begin(), r.awards.end(), [&](const TcGunKills& k) { return k.gun == award.code; });
        if (it != r.awards.end()) ++it->kills;
        else r.awards.push_back({ award.code, 1 });
    }
    if (rank > 0) r.awards.push_back({ "rank" + std::to_string(rank), 1 });
}

// What one of them has done in this round so far
TcDeeds WarSimulation::Impl::tc_deeds_of(uint32_t who, int32_t score, int32_t kills, int32_t deaths) const {
    const TcDiary& d = diary_[tc_slot(who)];
    TcDeeds p;
    p.you = who == me_;
    p.name = tc_name_of(who);
    if (seat_of(who) != nullptr) p.mind = TcPlayedBy::Human;
    if (const Thinker* const t = thinkers_.empty() ? nullptr : tc_thinker(who)) {
        p.mind = TcPlayedBy::Ai;
        p.model = t->card.model;
        p.effort = t->card.effort;
    }
    p.team = tc_team_of(who);
    p.squad = tc_squad_id(who);
    p.cls = static_cast<uint8_t>(KitToTcSoldierClass(p.you ? player_.kit : static_cast<KitId>(army_.kit_id[who])));
    p.score = score;
    p.kills = kills;
    p.deaths = deaths;
    p.headshots = d.headshots;
    p.knifed = d.knifed;
    p.tags = d.tags;
    p.seconds = d.seconds;
    std::copy(std::begin(d.class_s), std::end(d.class_s), std::begin(p.class_s));
    p.spy_s = d.spy_s;
    p.spy_knifed = d.spy_knifed;
    if (!p.you) {
        p.by_you = tc_feud_[who].all_you_them;
        p.of_you = tc_feud_[who].all_they_you;
        p.tags_by_you = tc_feud_[who].tags_you_them;
        p.tags_of_you = tc_feud_[who].tags_they_you;
    }
    for (const auto& [arm, with] : d.kills) {
        const int32_t category = tc_category_of(arm, p.team);
        if (category < 0) continue; // the wreck of a building, a fall
        const std::string& gun = rules_->awards.categories[static_cast<size_t>(category)].code;
        const auto it = std::find_if(p.guns.begin(), p.guns.end(), [&](const TcGunKills& k) { return k.gun == gun; });
        if (it != p.guns.end()) it->kills += with;
        else p.guns.push_back({ gun, with });
    }
    std::stable_sort(p.guns.begin(), p.guns.end(), [](const TcGunKills& x, const TcGunKills& y) { return x.kills > y.kills; });
    return p;
}

// An AI player goes, or changes what they are, and the round is still on: their part of it counts all the same
void WarSimulation::Impl::tc_note_leaving(const Thinker& t) {
    if (t.card.job == ThinkerJob::Commander && t.commands_s >= 5.0f && diary_round_ == round_) diary_gone_.push_back(tc_commander_deeds(t));
    if (t.who >= bots() || diary_round_ != round_ || diary_.size() != tc_.size() || diary_[t.who].seconds < 5) return;
    diary_gone_.push_back(tc_deeds_of(t.who, tc_[t.who].score, army_.kills[t.who], army_.deaths[t.who]));
}

// After the end it waits until the results are up and nobody lies on the floor any more, who counts as fallen only when it is too
// late to help them: then the numbers are those that stay on the score board. For whoever's turn it is, about `most` people.
bool WarSimulation::Impl::tc_hand_out_diary(TcRoundReport& r, bool leaving, size_t most) {
    if (diary_state_ != DiaryState::Open || diary_round_ != round_ || diary_.size() != tc_.size()) return false;
    if (!leaving) {
        if (!round_over_ || match_.over_s < rules_->round_end.shown_at()) return false;
        const bool lying = std::any_of(tc_.begin(), tc_.end(), [](const TcSoldier& s) { return s.life == TcLife::Down; });
        if (lying && match_.over_s < tc_man_down_s() + 5.0f) return false;
    }
    diary_state_ = DiaryState::HandedOut;
    r = TcRoundReport{};
    r.mod = match_config_.mod_name;
    r.map = match_config_.map_name;
    r.mode = match_config_.mode;
    r.over = round_over_;
    r.winner = round_over_ ? static_cast<uint8_t>(winner_team_) : uint8_t{ 0u };
    r.seconds = static_cast<int32_t>(match_.time_s);
    TcRoundEnd end;
    tc_fill_tally(end);
    std::copy(std::begin(end.results), std::end(end.results), std::begin(r.results));
    if (round_over_) r.best_squad = round_end_.best_squad;

    tc_report_awards(r);

    struct Entry { uint32_t who; int32_t score, kills, deaths; };
    std::vector<Entry> all;
    for (uint32_t i = 0u; i < army_.active_count; ++i) if (i != me_ && tc_somebody(i)) all.push_back({ i, tc_[i].score, army_.kills[i], army_.deaths[i] });
    all.push_back({ me_, tc_of(me_).score, std::max(0, player_.kills), std::max(0, player_.deaths) });
    std::sort(all.begin(), all.end(), [](const Entry& x, const Entry& y) { // as tc_update_board does
        if (x.score != y.score) return x.score > y.score;
        if (x.kills != y.kills) return x.kills > y.kills;
        if (x.deaths != y.deaths) return x.deaths < y.deaths;
        return x.who > y.who;
    });
    if (all.size() > most) { // people, whoever has had to do with the reader, and the best of the others
        const auto matters = [&](const Entry& e) {
            if (e.who == me_ || seat_of(e.who) != nullptr || tc_thinker(e.who) != nullptr) return true;
            const TcFeud& f = tc_feud_[e.who];
            return f.all_you_them != 0u || f.all_they_you != 0u;
        };
        size_t room = most - std::min(most, static_cast<size_t>(std::count_if(all.begin(), all.end(), matters)));
        std::vector<Entry> some;
        for (const Entry& e : all) {
            const bool must = matters(e);
            if (!must && room == 0u) continue;
            if (!must) --room;
            if (some.size() < most || e.who == me_) some.push_back(e);
        }
        if (some.size() > most) some.erase(some.end() - 2);
        all.swap(some);
    }
    for (const Entry& e : all) r.people.push_back(tc_deeds_of(e.who, e.score, e.kills, e.deaths));
    // Those who have left, or have been somebody else in between, and whoever commands without a body: one line for each of them
    std::vector<TcDeeds> others = diary_gone_;
    for (const Thinker& t : thinkers_) if (t.card.job == ThinkerJob::Commander && t.commands_s >= 5.0f) others.push_back(tc_commander_deeds(t));
    for (const TcDeeds& gone : others) {
        const auto same = std::find_if(r.people.begin(), r.people.end(), [&](const TcDeeds& p) { return !p.you && p.Key() == gone.Key(); });
        TcDeeds sum = gone;
        const bool home = me_ == kTcMe; // what was between them and somebody has been written down for the player at home only
        if (!home) sum.by_you = sum.of_you = sum.tags_by_you = sum.tags_of_you = 0;
        if (same != r.people.end()) {
            sum = *same;
            for (int32_t TcDeeds::* const n : { &TcDeeds::score, &TcDeeds::kills, &TcDeeds::deaths, &TcDeeds::headshots, &TcDeeds::knifed, &TcDeeds::tags, &TcDeeds::seconds, &TcDeeds::spy_s, &TcDeeds::spy_knifed }) sum.*n += gone.*n;
            if (home) for (int32_t TcDeeds::* const n : { &TcDeeds::by_you, &TcDeeds::of_you, &TcDeeds::tags_by_you, &TcDeeds::tags_of_you }) sum.*n += gone.*n;
            for (size_t c = 0u; c < 4u; ++c) sum.class_s[c] += gone.class_s[c];
            for (const TcGunKills& g : gone.guns) {
                const auto it = std::find_if(sum.guns.begin(), sum.guns.end(), [&](const TcGunKills& k) { return k.gun == g.gun; });
                if (it != sum.guns.end()) it->kills += g.kills;
                else sum.guns.push_back(g);
            }
            std::stable_sort(sum.guns.begin(), sum.guns.end(), [](const TcGunKills& x, const TcGunKills& y) { return x.kills > y.kills; });
            r.people.erase(same);
        } else if (r.people.size() >= most) { // the last of those who matter least makes room
            const auto last = std::find_if(r.people.rbegin(), r.people.rend(), [](const TcDeeds& p) { return !p.you && p.mind == TcPlayedBy::Bot; });
            if (last == r.people.rend()) continue;
            r.people.erase(std::next(last).base());
        }
        r.people.insert(std::find_if(r.people.begin(), r.people.end(), [&](const TcDeeds& p) { return p.score < sum.score; }), sum);
    }
    return true;
}

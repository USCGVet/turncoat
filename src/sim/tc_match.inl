// The match on a TC map: names, points, kills and revives. Member functions of WarSimulation::Impl, included at the end of
// war_simulation.cpp after tc_combat.inl.

namespace {

// Share of the wounded nobody comes for, although somebody could
constexpr float kRescueLuck = 0.35f;

} // namespace

std::string WarSimulation::Impl::tc_name_of(uint32_t who) const {
    if (const TcSeat* const s = seat_of(who)) return s->player_name_;
    if (who >= army_.active_count) return "";
    if (!thinkers_.empty()) if (const Thinker* const t = tc_thinker(who)) return t->card.tag;
    char name[24];
    TcBotName(name, who, name_set_);
    return name;
}

// The rank they have in the Battlelog as well. A server counts for nobody, but it knows the ranks.
uint8_t WarSimulation::Impl::tc_rank_of(uint32_t who) const {
    if (const TcSeat* const s = guest_of(who)) return s->rank_;
    if (who == kTcMe) return static_cast<uint8_t>(std::min(255u, home_.career_.Rank()));
    const std::string name = tc_name_of(who);
    const Thinker* const ai = thinkers_.empty() ? nullptr : tc_thinker(who); // they begin at zero like everybody else
    const auto known = scores_of_.find(ai != nullptr ? TcWhoKey(name, TcPlayedBy::Ai, ai->card.model, ai->card.effort) : name);
    const int32_t before = ai != nullptr ? 0 : TcCareer::PointsBefore(rules_, name);
    return static_cast<uint8_t>(std::min(255u, TcCareer::RankOf(rules_, before + (known != scores_of_.end() ? known->second : 0))));
}

// The clan tag on the score board. Four who really play together wear the same one, and so do the player and their squad.
std::string WarSimulation::Impl::tc_clan_of(uint32_t who) const {
    if (const TcSeat* const s = seat_of(who)) return s->player_clan_;
    if (!thinkers_.empty() && tc_thinker(who) != nullptr) return {}; // who they are is in their name
    if (!player_clan_.empty() && tc_same_squad(who, me_)) return player_clan_;
    if (who >= army_.active_count) return {};
    if (const size_t q = who >> 2u; q < crews_.size() && crews_[q].good) {
        const auto good = [](const TcCrew& c) { return c.good; };
        return TcTeamClan(static_cast<uint32_t>(std::count_if(crews_.begin(), crews_.begin() + static_cast<std::ptrdiff_t>(q), good)), name_set_);
    }
    char name[24];
    TcBotName(name, who, name_set_);
    return TcBotClan(name);
}

uint8_t WarSimulation::Impl::tc_bots_knife(uint32_t who) const {
    if (match_config_.mode == GameMode::GunMaster) return 0u; // everybody has the one of the list
    char name[24];
    TcBotName(name, who, name_set_);
    return static_cast<uint8_t>(TcBotHasPremium(name) ? TcKnife::Acb90 : TcKnife::Combat);
}

uint8_t WarSimulation::Impl::tc_knife_of(uint32_t who) const {
    const TcSeat* const s = seat_of(who);
    if (!s) return who < army_.active_count ? tc_bots_knife(who) : uint8_t{ 0u };
    const uint8_t knife = s->player_.loadout.for_kit(s->player_.kit).knife;
    return knife < kTcKnives && match_config_.mode != GameMode::GunMaster ? knife : uint8_t{ 0u };
}

std::string WarSimulation::Impl::tc_arm_name(const TcArm& arm) const {
    switch (arm.kind) {
    case TcArmKind::Gun: return arm.id < kTcPrimaryCount ? TcPrimary(static_cast<PrimaryWeaponId>(arm.id)).name : "";
    case TcArmKind::Sidearm: return arm.id < kTcSidearmCount ? TcSidearm(arm.id, 1u).name : "";
    case TcArmKind::Gadget: return KitGadgetName(static_cast<KitGadgetId>(arm.id));
    case TcArmKind::Grenade: return "M67 GRENADE";
    case TcArmKind::Knife: return kTcKnifeNames[arm.id < kTcKnives ? arm.id : 0u];
    case TcArmKind::Fall: return "FALL";
    case TcArmKind::OutOfBounds: return "DESERTION";
    case TcArmKind::Wreckage: return "WRECKAGE";
    case TcArmKind::Fire: return "FIRE";
    case TcArmKind::Burst: return "EXPLOSION";
    case TcArmKind::Vehicle: return tc_wheel_name(arm.id);
    default: return "";
    }
}

// Two who agree on it could go on for ever: one falls, the other gets the points
bool WarSimulation::Impl::tc_still_counts(uint32_t by, uint32_t with, TcAgain what) {
    const TcAgainRule& r = rules_->scoring.again[static_cast<size_t>(what)];
    if (r.most <= 0 || by == kTcNobody || with == kTcNobody || by == with) return true;
    if (tc_often_.size() > 4096u) std::erase_if(tc_often_, [&](const auto& o) { return match_.time_s - o.second.since > 300.0f; });
    TcOften& o = tc_often_[(static_cast<uint64_t>(by) << 34u) ^ (static_cast<uint64_t>(with) << 2u) ^ static_cast<uint64_t>(what)];
    if (o.n == 0 || match_.time_s - o.since > r.within_s) o = { match_.time_s, 0 };
    return o.n < r.most && ++o.n > 0;
}

void WarSimulation::Impl::tc_score(uint32_t who, TcScore event, int32_t points) {
    TcTurn turn(*this, who);
    if (round_over_ || who == kTcNobody || who == tc_unpaid_ || (who != me_ && who >= army_.active_count)) return;
    const int32_t p = points >= 0 ? points : rules_->scoring[event].points;
    if (who == me_) tc_earn(event, p);
    if (p <= 0) return;
    tc_of(who).score += p;
    if (who != me_) return;
    const TcScoreInfo& info = kTcScoreInfo[static_cast<size_t>(event)];
    player_.score += p;
    push_tc_score_event(player_, info.text, p, !info.major);
}

void WarSimulation::Impl::tc_credit_kill(const TcHarm& h, bool head) {
    const TcScoringRules& r = rules_->scoring;
    const uint32_t victim = h.target;
    TcSoldier& v = tc_of(victim);
    const uint8_t victims = tc_team_of(victim);
    const bool ours = h.by != kTcNobody && h.by != victim && h.by_team == victims; // one of their own: the list says who, and nobody gets anything for it
    const bool own_fault = h.by == kTcNobody || h.by == victim || ours;

    {
        TcKillRow row;
        std::snprintf(row.killer, sizeof(row.killer), "%s", own_fault && !ours ? "" : tc_name_of(h.by).c_str());
        std::snprintf(row.weapon, sizeof(row.weapon), "%s", tc_arm_name(h.arm).c_str());
        std::snprintf(row.victim, sizeof(row.victim), "%s", tc_name_of(victim).c_str());
        row.killer_team = own_fault ? victims : h.by_team;
        row.victim_team = victims;
        row.headshot = head;
        row.by = ours || !own_fault ? h.by : kTcNobody;
        row.of = victim;
        row.pos = tc_feet_of(victim);
        row.killer_ai = row.killer[0] != '\0' && !thinkers_.empty() && tc_thinker(h.by) != nullptr;
        row.victim_ai = !thinkers_.empty() && tc_thinker(victim) != nullptr;
        tc_kill_rows_.push_back(row);
    }

    if (!own_fault) {
        const uint32_t killer = h.by;
        TcTurn turn(*this, killer);
        TcSoldier& k = tc_of(killer);
        const bool counts = tc_still_counts(killer, victim, TcAgain::Kill);
        tc_unpaid_ = counts ? kTcNobody : killer;
        if (killer == me_) {
            ++player_.kills;
            tc_kill_tick_ = true;
            tc_head_tick_ = tc_head_tick_ || head;
            player_.tc_last_victim = tc_name_of(victim);
            player_.tc_last_weapon = tc_arm_name(h.arm);
            player_.tc_kill_banner_timer = 3.5f;
            player_.tc_kill_was_headshot = head;
        } else {
            ++army_.kills[killer];
        }
        tc_score(killer, TcScore::Kill);
        tc_score_ground(killer, victim);
        if (!thinkers_.empty()) tc_thinker_scores(h);
        if (h.arm.kind == TcArmKind::Vehicle) tc_thank_the_crew(killer);
        if (h.arm.kind == TcArmKind::Knife) tc_heckle(victim, killer, h.tags);
        else if (h.arm.kind == TcArmKind::Gadget && h.arm.id == static_cast<uint8_t>(KitGadgetId::Claymore)) tc_unwrapped(victim, killer);
        else if (h.arm.kind == TcArmKind::Gadget && h.arm.id == static_cast<uint8_t>(KitGadgetId::Defibrillator)) tc_heckle_zap(victim, killer);
        if (IsDeathmatchMode(match_config_.mode) && !round_over_ && h.by_team >= 1u && h.by_team <= sides()) ++match_.kills[h.by_team - 1u];
        if (tc_gun_master() && !round_over_) tc_count_level_kill(killer, victim, h.arm);
        if (head) tc_score(killer, TcScore::Headshot);
        const auto by_value = [&](TcScore e, float value) {
            const TcScoreValue& s = r[e];
            if (value >= static_cast<float>(s.from) && s.from > 0) tc_score(killer, e, static_cast<int32_t>(std::lround(value * s.per_value)));
        };
        if (head && h.arm.kind == TcArmKind::Gun) { // from afar with a sniper rifle, whoever holds it
            const TcWeaponCategory gun = TcPrimary(static_cast<PrimaryWeaponId>(h.arm.id)).cat;
            if (gun == TcWeaponCategory::BoltSniper || gun == TcWeaponCategory::SemiAutoSniper) by_value(TcScore::Marksman, h.distance);
        }
        k.multi_kill = static_cast<uint8_t>(k.since_kill < r.multi_kill_s ? std::min(k.multi_kill + 1, 200) : 1);
        if (k.multi_kill == 2u) tc_score(killer, TcScore::DoubleKill);
        else if (k.multi_kill == 3u) tc_score(killer, TcScore::TripleKill);
        else if (k.multi_kill > 3u) tc_score(killer, TcScore::MultiKill);
        // The victim had just killed, or was about to kill, a team mate of the killer
        if (v.since_kill < r.avenger_s && v.last_victim != kTcNobody && v.last_victim != killer && tc_team_of(v.last_victim) == h.by_team) {
            tc_score(killer, TcScore::Avenger);
        }
        if (v.since_harmed < r.savior_s && v.last_harmed != kTcNobody && v.last_harmed != killer && tc_is_up(v.last_harmed) &&
            tc_team_of(v.last_harmed) == h.by_team) {
            const float hp = v.last_harmed == me_ ? player_.hp / std::max(1.0f, player_.max_hp)
                                                     : army_.health[v.last_harmed] / std::max(1.0f, army_.max_health[v.last_harmed]);
            if (hp <= 1.0f - r.savior_min) tc_score(killer, TcScore::Savior);
        }
        if (h.distance > 4.0f && k.multi_kill <= 1u) tc_say(killer, TcVoice::EnemyDown);
        by_value(TcScore::Comeback, static_cast<float>(k.bad_run));
        k.bad_run = 0u;
        by_value(TcScore::StreakStopped, static_cast<float>(v.streak));
        if (k.streak < 1000u) ++k.streak;
        k.since_kill = 0.0f;
        k.last_victim = victim;
        if (killer == me_ && victim < tc_feud_.size()) {
            TcFeud& f = tc_feud_[victim];
            by_value(TcScore::NemesisPayback, static_cast<float>(f.they_you));
            f.they_you = 0u;
            if (f.all_you_them < 60000u) { ++f.you_them; ++f.all_you_them; }
            by_value(TcScore::NemesisKill, static_cast<float>(f.you_them));
        }
        if (TcSeat* const s = seat_of(victim); s != nullptr && killer < s->tc_feud_.size()) {
            TcFeud& f = s->tc_feud_[killer];
            f.you_them = 0u;
            if (f.all_they_you < 60000u) { ++f.they_you; ++f.all_they_you; }
        }
        // The last of a squad
        std::array<uint32_t, 4> squad{};
        if (const uint32_t mates = tc_members(tc_squad_of(victim), squad); mates > 1u) {
            bool any = false, seen = false;
            for (uint32_t q = 0u; q < mates; ++q) {
                if (squad[q] == victim || !tc_is_up(squad[q])) continue;
                any = true;
                if (seen || squad[q] == me_ || distance_sq(tc_feet_of(squad[q]), tc_feet_of(victim)) > 18.0f * 18.0f) continue;
                tc_say(squad[q], victim == me_ ? TcVoice::LeaderDown : TcVoice::ManDown); // the player leads their squad
                seen = true;
            }
            if (!any) tc_score(killer, TcScore::SquadWipe);
        }
        // Whoever helped
        for (const TcSoldier::Wound& w : v.wounds) {
            if (w.by == kTcNobody || w.by == killer || w.by == victim || w.age > r.assist_s || tc_team_of(w.by) != h.by_team) continue;
            const float share = std::min(1.0f, w.harm / (rules_->soldier.health * rule_share(TcRule::Health)));
            if (share >= r.assist_min) tc_score(w.by, TcScore::KillAssist, static_cast<int32_t>(std::lround(share * r[TcScore::KillAssist].per_value)));
        }
        if (v.suppressor != kTcNobody && v.suppressor != killer && v.suppression >= r.suppression_min && v.since_suppressed < r.suppression_s &&
            tc_team_of(v.suppressor) == h.by_team) {
            tc_score(v.suppressor, TcScore::SuppressionAssist);
        }
        if (const uint64_t marked = victim < army_.active_count ? army_.spotted_by_player[victim] : 0u; marked != 0u) {
            for_people([&](const TcSeat& p) {
                if ((marked & tc_bit_of(p.who)) != 0u && p.who != victim && p.who != killer && h.by_team == tc_team_of(p.who)) tc_score(p.who, TcScore::SpotAssist);
            });
        }
        if (const size_t side = SideIndex(h.by_team); v.sensed[side] > 0.0f && v.sensed_by[side] != killer && v.sensed_by[side] != kTcNobody) {
            tc_score(v.sensed_by[side], TcScore::MotionSpot);
            if (v.sensed_by[side] == me_) tc_count(TcStat::SpotAssistFrom, TcAwards::At(rules_->awards.placed, static_cast<size_t>(v.sensed_with[side])));
        }
        tc_note_kill(h, head);
        if (killer == me_ && counts) tc_count_kill(h, head);
        tc_unpaid_ = kTcNobody;
    }
    for (TcSoldier::Wound& w : v.wounds) w = {};
}

// The cross in the middle of the screen and its sounds, once per tick.
void WarSimulation::Impl::tc_player_marks() {
    if (tc_hit_tick_ || tc_kill_tick_) {
        player_.hitmarker_timer = tc_kill_tick_ ? 0.32f : 0.18f;
        player_.hitmarker_kill = tc_kill_tick_;
        player_.hitmarker_headshot = tc_head_tick_;
        player_.hitmarker_vehicle = false;
        player_.hitmarker_heavy = tc_hit_sum_ >= kHeavyHit;
        frame_audio_.push_back({ tc_head_tick_ ? SoundEventType::HeadshotKill : (tc_kill_tick_ ? SoundEventType::KillConfirm : SoundEventType::Hitmarker),
                                 player_.pos, tc_kill_tick_ ? 0.96f : 1.2f, 1.0f, true });
    }
    tc_hit_tick_ = tc_kill_tick_ = tc_head_tick_ = false;
    tc_hit_sum_ = 0.0f;
}

// Which kills the player reads about. TC lists them all, each until four newer ones are there. Where a thousand people fight that is a third of a
// second, for the player's own ones as well. So whatever is about them or their squad comes in at once, and of the others as many
// as can be read: a few at the same time, then one every now and then, of the last second's the one that was nearest.
void WarSimulation::Impl::tc_list_kills() {
    constexpr float kEvery = 0.6f, kAtOnce = 4.0f, kWaits = 1.0f, kStays = 5.0f, kGoes = 0.4f;
    constexpr size_t kInList = 4u;
    for (std::vector<TcKillRow>* const rows : { &kill_list_, &kills_waiting_ }) for (TcKillRow& r : *rows) r.age_sec += last_dt_;
    const auto show = [&](TcKillRow r) {
        r.age_sec = 0.0f;
        kill_list_.push_back(r);
    };
    for (TcKillRow r : tc_kill_rows_) {
        r.by_you = r.by == me_;
        r.by_squad = r.by_you || (r.by != kTcNobody && tc_same_squad(r.by, me_));
        r.you_died = r.of == me_;
        r.of_squad = !r.you_died && tc_same_squad(r.of, me_);
        if (r.by_squad || r.you_died || r.of_squad) show(r);
        else kills_waiting_.push_back(r);
    }
    kill_room_ = std::min(kAtOnce, kill_room_ + last_dt_ / kEvery);
    for (; kill_room_ >= 1.0f && !kills_waiting_.empty(); kill_room_ -= 1.0f) {
        const auto nearest = std::min_element(kills_waiting_.begin(), kills_waiting_.end(), [&](const TcKillRow& a, const TcKillRow& b) { return distance_sq(a.pos, player_.pos) < distance_sq(b.pos, player_.pos); });
        show(*nearest);
        kills_waiting_.erase(nearest);
    }
    std::erase_if(kills_waiting_, [&](const TcKillRow& r) { return r.age_sec >= kWaits; });
    // What has left the list is gone, but for the player's own ones: they stand in the middle of the screen for their full time
    for (size_t i = 0u; i < kill_list_.size(); ++i) {
        TcKillRow& r = kill_list_[i];
        r.passed = r.passed || r.age_sec >= kStays + kGoes || (i + kInList < kill_list_.size() && kill_list_[i + kInList].age_sec >= kGoes);
    }
    std::erase_if(kill_list_, [&](const TcKillRow& r) { return r.passed && (r.age_sec >= kStays + kGoes || !(r.by_you || r.you_died)); });
    // The oldest make room, but not the player's two latest, however busy their squad is
    while (kill_list_.size() > kMostKillRows) {
        const auto own = [](const TcKillRow& r) { return r.by_you || r.you_died; };
        auto left = std::count_if(kill_list_.begin(), kill_list_.end(), own);
        kill_list_.erase(std::find_if(kill_list_.begin(), kill_list_.end(), [&](const TcKillRow& r) { return !own(r) || left-- > 2; }));
    }
}

// Coming back costs a ticket, unless a medic was quicker.
void WarSimulation::Impl::tc_pay_for(uint32_t who) {
    TcSoldier& s = tc_of(who);
    if (!s.cost_due) return;
    s.cost_due = false;
    tc_die(who);
    if (round_over_ || army_.active_count == 0u || IsDeathmatchMode(match_config_.mode)) return;
    if (tc_team_of(who) == 1u) {
        if (team1_tickets_ > 0) --team1_tickets_;
    } else if (!IsRushMode(match_config_.mode) && team2_tickets_ > 0) {
        --team2_tickets_; // in Rush only the attackers run out
    }
}

void WarSimulation::Impl::tc_player_deploys() {
    tc_pay_for(me_);
    tc_begins(TcDeed::Kind::Life);
    if (!took_part_) tally_.from_s = match_.time_s; // the round may have begun without them
    took_part_ = true;
    TcSoldier& s = tc_of(me_);
    TcSoldier fresh;
    fresh.score = s.score;
    fresh.bad_run = s.bad_run;
    tc_share_bonuses();
    fresh.perks = s.perks;
    fresh.protect = rules_->soldier.spawn_protection_s;
    fresh.protect_ends = true;
    s = fresh;
    kill_card_ = TcKillCard{};
    offer_by_ = kTcNobody;
    gone_s_ = let_go_s_ = 0.0f;
    tc_find_squad();

    const auto modes = player_.tc.modes; // "weapon fire mode is saved between spawns" (June 2012)
    player_.tc = TcPlayerState{};
    player_.tc.modes = modes;
    remote_ = TcRemote{};
    tc_leave_charges(me_);
    player_.tc.move = &rules_->movement;
    player_.tc.soldier = &rules_->soldier;
    player_.tc.busy = 0.6f;
    player_.tc.drift.breath = rules_->soldier.breath_hold_s;
    player_.eye_height = rules_->movement.eye[0];
    player_.tc.perks = s.perks;
    sync_player_kit_gadgets(player_, true);
    player_.max_grenades = 1u + static_cast<uint32_t>(std::max(0, GetTcGadgetSpec(KitGadgetId::None).max_reserve)) + (tc_has_perk(me_, TcSpecialization::Grenades) ? 1u : 0u);
    player_.grenades = player_.max_grenades;
    if (tc_has_perk(me_, TcSpecialization::Ammo)) {
        for (int32_t& left : player_.reserve_ammo) left = left * 3 / 2;
        player_.sidearm_reserve = player_.sidearm_reserve * 3 / 2;
    }
    if (tc_from_above_) { // the beacon stands in the open
        tc_from_above_ = false;
        player_.tc.in_the_air = true;
        player_.tc.busy = 0.0f;
        player_.grounded = false;
    }
}

// Everything whole again, and all accounts at zero.
void WarSimulation::Impl::tc_new_round() {
    ++round_;
    loose_debris_.Clear();
    bursts_.clear();
    destruction_.bursts.clear();
    tags_lost_.assign(tc_.size(), 0u);
    own_kills_.assign(tc_.size(), 0u);
    own_kills_in_all_ = {};
    tags_taken_.assign(tc_.size(), 0u);
    heckled_s_ = 1e3f;
    tc_recall_spies();
    gun_steps_.assign(tc_.size(), {});
    gun_lead_ = gun_won_by_ = kTcNobody;
    tc_clear_things();
    tc_clear_takedowns();
    frame_breaks_.clear();
    tc_often_.clear();
    tc_kill_rows_.clear();
    for_turns([&] {
        kill_list_.clear();
        kills_waiting_.clear();
        kill_room_ = 4.0f;
        tc_begins(TcDeed::Kind::Round);
        rewards_.clear();
        took_part_ = false;
        tally_ = {};
        std::fill(tc_feud_.begin(), tc_feud_.end(), TcFeud{});
        kill_card_ = TcKillCard{};
        offer_by_ = kTcNobody;
        board_.clear();
        squad_board_.clear();
        round_end_ = TcRoundEnd{};
        player_.score = 0;
        player_.kills = player_.deaths = 0;
        squad_order_timer_ = 0.0f;
    });
    for (TcSoldier& s : tc_) {
        s.score = 0;
        s.streak = s.bad_run = 0u;
        s.multi_kill = 0u;
        s.cost_due = false;
        s.zone = 0xFFu;
        s.zone_s = 0.0f;
        s.crate = -1;
        for (TcSoldier::Wound& w : s.wounds) w = {};
    }
}

bool WarSimulation::Impl::tc_can_be_revived(uint32_t who) const {
    const TcSoldier& s = tc_of(who);
    return s.life == TcLife::Down && s.down_left > 0.0f && s.down_harm < rules_->soldier.man_down_health;
}

// Back on their feet: no ticket lost, no death counted. Before phase 3 only, which counts the living.
void WarSimulation::Impl::tc_revive(uint32_t who, uint32_t by) {
    TcTurn turn(*this, who);
    if (!tc_can_be_revived(who)) return;
    TcSoldier& s = tc_of(who);
    TcLying body;
    Vec3 feet = tc_feet_of(who);
    float yaw = who == me_ ? player_.yaw : army_.yaw[who];
    const uint8_t lies = who == me_ ? 0u : tc_lies_how(who, body, feet, yaw);
    tc_forget_act(who);
    tc_take_back(who);
    s.fall = 0u;
    s.drift = {};
    s.life = TcLife::Alive;
    s.cost_due = false;
    s.down_left = 0.0f;
    s.reviver = by;
    s.suppression = 0.0f;
    s.since_hurt = 0.0f;
    s.protect = 1.0f;
    s.protect_ends = false;
    const float hp = rules_->soldier.revive_health * rule_share(TcRule::Health);
    // The body may have slid against a wall. They stand up where there is room, on the same floor.
    Vec3 at = tc_feet_of(who);
    if (lies != 0u) {
        const float low = std::min(at.y, feet.y) - 0.1f;
        feet.y = collider_.SampleSupportHeight(terrain_, feet.x, feet.z, feet.y + 0.15f, 0.45f);
        if (feet.y > low - 1.0f && feet.y < low + 1.0f) at = feet;
    }
    Vec3 room = at;
    collider_.ResolveCircleXZ(room, 0.35f, 1.1f);
    room.y = collider_.SampleSupportHeight(terrain_, room.x, room.z, at.y + 0.15f, 0.45f);
    if (std::hypot(room.x - at.x, room.z - at.z) < 0.8f && std::fabs(room.y - at.y) < 0.6f) at = room;
    if (who == me_) {
        player_.death_pos = at;
        player_.player_alive = true;
        player_.hp = hp;
        player_.death_timer = player_.respawn_delay = 0.0f;
        player_.pos = player_.death_pos;
        player_.vel = {};
        player_.grounded = true;
        player_.waiting_for_medic = false;
        player_.medic_nearest_dist_m = 999.0f;
        player_.medic_revived_banner_timer = 3.0f;
        player_.damage_flash_timer = 0.0f;
        player_.deaths = std::max(0, player_.deaths - 1);
        offer_by_ = kTcNobody;
        release_thrown_body(body_of(me_));
        // Still on the ground, but they can crawl, get up or fire as soon as the gun is up
        TcPlayerState& b = player_.tc;
        b.stance = 2u;
        b.stance_left = 0.0f;
        b.on_the_ground = false;
        b.vault = nullptr;
        b.dive_t = -1.0f;
        b.raise = true;
        player_.prone = true;
        player_.crouched = false;
        player_.eye_height = b.eye_from = rules_->movement.eye[2];
        s.looks.fresh = true;
    } else {
        army_.vault_active[who] = 0u; // who went down on the way over something is not taken back there
        army_.alive[who] = 1u;
        army_.health[who] = hp;
        army_.pos_x[who] = at.x;
        army_.pos_y[who] = at.y;
        army_.pos_z[who] = at.z;
        army_.death_timer[who] = army_.respawn_timer[who] = 0.0f;
        army_.vel_x[who] = army_.vel_y[who] = army_.vel_z[who] = 0.0f;
        army_.ragdoll_vel_x[who] = army_.ragdoll_vel_y[who] = army_.ragdoll_vel_z[who] = 0.0f;
        army_.ragdoll_spin[who] = army_.ragdoll_angle[who] = army_.ragdoll_roll[who] = army_.ragdoll_roll_spin[who] = 0.0f;
        army_.ragdoll_bounced[who] = 0u;
        army_.prone[who] = lies != 0u ? 1u : 0u;
        army_.crouched[who] = lies != 0u ? 0u : 1u;
        army_.stance_hold_timer[who] = lies != 0u ? 0.0f : 1.0f;
        army_.wp_count[who] = army_.wp_index[who] = 0u;
        army_.fire_cooldown[who] = 0.8f;
        army_.active_slot[who] = static_cast<uint8_t>(tc_on_pistol(who) ? KitEquipSlot::Sidearm : TcMainSlot(s.carries));
        army_.yaw[who] = yaw;
        release_thrown_body(static_cast<int32_t>(who));
        tc_rise(who, lies, body);
        const uint32_t node = nav_.find_nearest_node_3d(army_.pos_x[who], army_.pos_y[who], army_.pos_z[who], true);
        if (node < nav_.num_nodes()) army_.nav_node[who] = node;
    }
    if (by != kTcNobody && by != who) {
        if (tc_still_counts(by, who, TcAgain::Revive)) tc_score(by, tc_same_squad(by, who) ? TcScore::ReviveSquad : TcScore::Revive);
        tc_say(by, TcVoice::Reviving);
        tc_say(who, TcVoice::Revived);
    }
    if (by != kTcNobody && by != who && seat_of(by) == nullptr && seat_of(who) == nullptr) tc_gadget_sound("defib_zap", at, KitGadgetId::Defibrillator, 0.95f, by);
    AudioEvent ev;
    ev.type = SoundEventType::MedicRevive;
    ev.pos = at;
    ev.volume = 0.95f;
    ev.team = tc_team_of(who);
    tc_made_by(ev, seat_of(who) != nullptr ? who : by);
    frame_audio_.push_back(ev);
    if (by == who || seat_of(who) == nullptr || seat_of(by) == nullptr) return;
    tc_made_by(ev, by); // both hear it as their own
    frame_audio_.push_back(std::move(ev));
}

// An enemy comes within reach of a medic who has both paddles in their hands: those are quicker than the gun. True if somebody got them.
bool WarSimulation::Impl::tc_medic_zaps(uint32_t i, float dt) {
    const Vec3 at = tc_feet_of(i), eye = at + Vec3{ 0.0f, kTcEyeAt[tc_stance_of(i)], 0.0f };
    const Vec3 ahead{ std::sin(army_.yaw[i]), 0.0f, std::cos(army_.yaw[i]) };
    uint32_t foe = kTcNobody;
    float best = GetTcGadgetSpec(KitGadgetId::Defibrillator).reach_m;
    const auto look = [&](uint32_t k) {
        if (!tc_is_up(k) || tc_team_of(k) == army_.team[i] || tc_disguised(k) || tc_of(k).scene >= 0 || !tc_may_hurt(i, army_.team[i], k)) return;
        const Vec3 there = tc_feet_of(k), to{ there.x - at.x, 0.0f, there.z - at.z };
        const float d = length(to);
        if (d >= best || std::fabs(there.y - at.y) > 1.2f || dot(to, ahead) < 0.25f * d) return; // beside them is still in the corner of an eye
        if (!tc_makes_out(i, k) || !can_see(eye, there + Vec3{ 0.0f, kTcChestAt[tc_stance_of(k)], 0.0f })) return;
        best = d;
        foe = k;
    };
    for (int cz = grid_.cell_z(at.z - best), z1 = grid_.cell_z(at.z + best); cz <= z1; ++cz) for (int cx = grid_.cell_x(at.x - best), x1 = grid_.cell_x(at.x + best); cx <= x1; ++cx) {
        uint32_t k = grid_.cell_head[static_cast<uint32_t>(cz * SpatialGrid::kGridDim + cx)].load(std::memory_order_relaxed);
        for (; k != SpatialGrid::kInvalidId; k = grid_.next_soldier[k]) if (k < army_.active_count && seat_of(k) == nullptr) look(k);
    }
    for_people([&](const TcSeat& p) { look(p.who); });
    TcSoldier& m = tc_[i];
    m.foe_near = foe != kTcNobody ? m.foe_near + dt : 0.0f;
    if (m.foe_near < lerp(0.55f, 0.2f, m.talent.reflex)) return false;
    m.foe_near = 0.0f;
    const Vec3 there = tc_feet_of(foe);
    TcHarm h;
    h.target = foe;
    h.by = i;
    h.by_team = army_.team[i];
    h.damage = 100.0f;
    h.zone = TcBodyZone::Chest;
    h.arm = { TcArmKind::Gadget, static_cast<uint8_t>(KitGadgetId::Defibrillator) };
    h.from = at;
    h.push = normalize({ there.x - at.x, 0.0f, there.z - at.z }, ahead) * 2.0f;
    h.distance = distance(there, at);
    tc_gadget_sound("defib_zap", eye + ahead * 0.6f, KitGadgetId::Defibrillator, 0.95f, i);
    tc_hurt(h);
    return true;
}

// Bots who carry a defibrillator look after comrades who went down close by. Before phase 3 only, like tc_revive.
void WarSimulation::Impl::tc_plan_rescues(float dt) {
    constexpr float kReach = 1.7f, kFar = 24.0f, kCharge = 0.9f, kGiveUp = 11.0f;
    const uint32_t n = bots();
    const auto carries = [&](uint32_t i) {
        constexpr uint8_t kDefib = static_cast<uint8_t>(KitGadgetId::Defibrillator);
        return army_.gear[i].gadget1 == kDefib || army_.gear[i].gadget2 == kDefib;
    };
    // A body that is still on its way down the stairs
    const auto on_the_move = [&](uint32_t who) {
        const Vec3& v = tc_of(who).drift;
        return v.x * v.x + v.z * v.z > 0.7f * 0.7f && tc_of(who).since_down < 8.0f;
    };
    const auto drop = [&](uint32_t medic) {
        TcSoldier& m = tc_[medic];
        if (m.patient == kTcNobody) return;
        TcSoldier& p = tc_of(m.patient);
        if (p.medic == medic) p.medic = kTcNobody;
        m.patient = kTcNobody;
        m.at_patient = m.rescue_s = 0.0f;
    };

    for (uint32_t i = 0u; i < n; ++i) {
        TcSoldier& m = tc_[i];
        if (m.patient == kTcNobody) continue;
        const uint32_t who = m.patient;
        m.rescue_s += dt;
        if (army_.alive[i] == 0u || army_.health[i] < 30.0f * rule_share(TcRule::Health) || m.rescue_s > kGiveUp || !tc_can_be_revived(who) || m.scene >= 0 || m.helped != 0u || tc_of(who).scene >= 0) {
            drop(i);
            continue;
        }
        const Vec3 at = tc_feet_of(who);
        const float dx = at.x - army_.pos_x[i], dy = at.y - army_.pos_y[i], dz = at.z - army_.pos_z[i];
        const float d2 = dx * dx + dz * dz;
        if (std::fabs(dy) > 3.0f || d2 > kFar * kFar * 1.7f) { drop(i); continue; }
        if (d2 > kReach * kReach || std::fabs(dy) > 1.3f || on_the_move(who)) { m.at_patient = 0.0f; continue; }
        m.at_patient += dt;
        army_.crouched[i] = 1u;
        army_.stance_hold_timer[i] = std::max(army_.stance_hold_timer[i], 0.3f);
        army_.fire_cooldown[i] = std::max(army_.fire_cooldown[i], 0.25f); // both hands are taken
        if (tc_medic_zaps(i, dt)) { m.at_patient = 0.15f; continue; }    // the paddles have to charge again
        if (m.at_patient < kCharge) continue;
        drop(i);
        if (TcTurn turn(*this, who); turn.person) tc_offer(i);
        else tc_revive(who, i);
    }

    // Who has nobody yet
    const auto find_medic = [&](uint32_t who, bool only_friends) {
        TcSoldier& p = tc_of(who);
        const uint8_t team = tc_team_of(who);
        const Vec3 at = tc_feet_of(who);
        const float far_m = who >= n ? kFar * 1.4f : kFar;
        float best = 1.0f;
        uint32_t medic = kTcNobody;
        const int x0 = grid_.cell_x(at.x - far_m), x1 = grid_.cell_x(at.x + far_m);
        const int z0 = grid_.cell_z(at.z - far_m), z1 = grid_.cell_z(at.z + far_m);
        for (int cz = z0; cz <= z1; ++cz) for (int cx = x0; cx <= x1; ++cx) {
            uint32_t i = grid_.cell_head[static_cast<uint32_t>(cz * SpatialGrid::kGridDim + cx)].load(std::memory_order_relaxed);
            for (; i != SpatialGrid::kInvalidId; i = grid_.next_soldier[i]) {
                if (i >= n || army_.alive[i] == 0u || army_.team[i] != team || !carries(i)) continue;
                const TcSoldier& m = tc_[i];
                if (m.patient != kTcNobody || army_.health[i] < 45.0f * rule_share(TcRule::Health) || army_.in_vehicle_cabin[i] != 0u || m.scene >= 0 || m.helped != 0u) continue;
                const float dx = at.x - army_.pos_x[i], dz = at.z - army_.pos_z[i];
                const float d = std::sqrt(dx * dx + dz * dz);
                // Most of them see to it when it is on their way. Those who play as a team come for their own from further off
                const bool friends = tc_same_squad(i, who);
                if (only_friends && !(friends && crews_[i >> 2u].good)) continue;
                const float worth = d / std::min(far_m, far_m * lerp(0.45f, 1.1f, minds_[i].team) * (friends ? 1.3f : 1.0f));
                if (std::fabs(at.y - army_.pos_y[i]) > 1.6f || worth > best || (worth == best && i > medic)) continue;
                if (d > 8.0f && army_.own_sight_age[i] < 1.2f) continue; // busy with somebody in front of the gun
                if (d / 5.0f + kCharge > p.down_left) continue;
                if (!can_see({ army_.pos_x[i], army_.pos_y[i] + 1.1f, army_.pos_z[i] }, { at.x, at.y + 0.55f, at.z })) continue;
                best = worth;
                medic = i;
            }
        }
        if (medic == kTcNobody) return;
        p.medic = medic;
        tc_[medic].patient = who;
        tc_[medic].rescue_s = tc_[medic].at_patient = 0.0f;
    };
    for (uint32_t i = static_cast<uint32_t>(sim_tick_ % 12u); i < n; i += 12u) {
        const TcSoldier& p = tc_[i];
        const bool luck = p.hope >= kRescueLuck;
        if (p.medic != kTcNobody || p.since_down < 0.8f || (!luck && !crews_[i >> 2u].good) || !tc_can_be_revived(i) || on_the_move(i)) continue;
        find_medic(i, !luck);
    }
    for_turns([&] {
        const TcSoldier& me = tc_of(me_);
        const bool waiting = !player_.menu_bg_mode && !player_.free_cam && offer_by_ == kTcNobody && tc_can_be_revived(me_);
        if (waiting && me.medic == kTcNobody && me.since_down > 0.8f && sim_tick_ % 6u == 0u && !on_the_move(me_)) find_medic(me_, false);
        player_.waiting_for_medic = waiting;
        player_.medic_nearest_dist_m = 999.0f;
        if (waiting && me.medic != kTcNobody) {
            const Vec3 d = tc_feet_of(me.medic) - player_.death_pos;
            player_.medic_nearest_dist_m = std::sqrt(d.x * d.x + d.z * d.z);
        }
    });
}

// ---------------------------------------------------------------------------------------------------------------------
// Shouts, spotting, the player's part of every tick
// ---------------------------------------------------------------------------------------------------------------------

// A soldier shouts something. The audio engine sees to it that they do not all shout at once.
void WarSimulation::Impl::tc_say(uint32_t who, TcVoice line, bool radio) {
    if (who == kTcNobody || frame_voices_.size() >= 96u) return;
    const Vec3 at = tc_feet_of(who);
    if (seat_of(who) == nullptr && !radio && distance_sq(at, ears_near(at)) > 60.0f * 60.0f) return;
    const uint32_t id = who == kTcMe ? army_.capacity : who; // on a server the program of each person knows which one they are
    TcVoiceEvent e;
    e.line = line;
    e.team = tc_team_of(who);
    e.voice = static_cast<uint8_t>((id * 2654435761u) >> 24);
    e.soldier = static_cast<int32_t>(id);
    e.pos = at;
    e.by_player = who == kTcMe;
    e.radio = radio;
    frame_voices_.push_back(e);
}

// [Q] marks every enemy in view near the cross for the whole team; looking at one for a while does it for a moment, too.
void WarSimulation::Impl::tc_spot(float dt, bool pressed) {
    const TcSoldierRules& r = rules_->soldier;
    const uint8_t team = tc_team_of(me_);
    tc_spot_denied_ = pressed && player_spot_spam_tokens_ < 1.0f;
    if (!pressed && sim_tick_ % 4u != 0u) return;
    Vec3 eye{}, fwd{};
    const float wide = tc_looks_from(eye, fwd);

    using Seen = std::pair<float, uint32_t>; // how far off the cross (radians), who
    static thread_local std::vector<Seen> seen;
    seen.clear();
    const float half = deg_to_rad(wide * 0.5f);
    for (uint32_t i = 0u; i < army_.active_count; ++i) {
        if (army_.alive[i] == 0u || army_.team[i] == team || army_.in_vehicle_cabin[i] != 0u || tc_above_suspicion(i)) continue;
        if (tc_disguised(i) && !pressed) continue; // one has to ask
        // Legs and head count as much as the chest: from their feet up, as high as the cross goes past them
        Vec3 to = Vec3{ army_.pos_x[i], army_.pos_y[i], army_.pos_z[i] } - eye;
        const float level = std::hypot(fwd.x, fwd.z), passes = level > 0.05f ? fwd.y / level * std::hypot(to.x, to.z) : to.y;
        to.y = std::clamp(passes, to.y + 0.15f, to.y + kTcHeadAt[tc_stance_of(i)]);
        const float along = dot(to, fwd);
        if (along < 0.6f || along > r.spot_range) continue;
        const float off = std::atan2(length(to - fwd * along), along) - std::atan2(0.5f, along);
        if (off <= half) seen.push_back({ off, i });
    }
    const size_t n = std::min<size_t>(seen.size(), 16u);
    std::partial_sort(seen.begin(), seen.begin() + static_cast<std::ptrdiff_t>(n), seen.end());
    const auto in_view = [&](uint32_t i) {
        const uint32_t stance = tc_stance_of(i);
        const Vec3 feet = tc_feet_of(i);
        return tc_makes_out(me_, i) && (can_see(eye, feet + Vec3{ 0.0f, kTcHeadAt[stance], 0.0f }) || can_see(eye, feet + Vec3{ 0.0f, kTcChestAt[stance], 0.0f }));
    };
    const auto mark = [&](uint32_t i, float seconds) {
        army_.spot(i, team, seconds);
        army_.spotted_by_player[i] |= tc_bit_of(me_);
    };

    // Whoever is right under the cross
    uint32_t aimed = kTcNobody;
    if (n > 0u && seen[0].first <= deg_to_rad(0.4f) && in_view(seen[0].second)) aimed = seen[0].second;
    if (aimed != tc_aimed_) tc_aimed_s_ = 0.0f;
    else if (aimed != kTcNobody && sim_tick_ % 4u == 0u) tc_aimed_s_ += 4.0f * dt;
    tc_aimed_ = aimed;
    if (aimed != kTcNobody && tc_aimed_s_ >= r.spot_passive_need_s) mark(aimed, r.spot_passive_s);

    // Or a comrade, in front of whoever else is there. Who only looks like one counts just as much, or the cross would tell on them.
    tc_on_friend_ = false;
    float nearest = aimed != kTcNobody ? distance(eye, tc_feet_of(aimed)) : 90.0f;
    for (uint32_t i = 0u; i < army_.active_count; ++i) {
        if (i == me_ || army_.alive[i] == 0u || (army_.team[i] != team && !tc_disguised(i)) || army_.in_vehicle_cabin[i] != 0u) continue;
        const uint32_t stance = tc_stance_of(i);
        const Vec3 chest = Vec3{ army_.pos_x[i], army_.pos_y[i] + kTcChestAt[stance], army_.pos_z[i] }, to = chest - eye;
        const float along = dot(to, fwd);
        if (along < 0.4f || along >= nearest) continue;
        const Vec3 off = to - fwd * along;
        if (off.x * off.x + off.z * off.z > 0.35f * 0.35f || std::fabs(off.y) > (stance == 0u ? 0.75f : (stance == 1u ? 0.5f : 0.3f)) || !tc_makes_out(me_, i) || !can_see(eye, chest)) continue;
        nearest = along;
        tc_on_friend_ = true;
    }

    if (!pressed && !wheels_.empty()) tc_spot_wheels(eye, fwd, half, false);
    if (!pressed || player_spot_spam_tokens_ < 1.0f) return;
    player_spot_spam_tokens_ -= 1.0f;
    const bool wheel = !wheels_.empty() && tc_spot_wheels(eye, fwd, half, true), gear = tc_spot_things(eye, fwd, half);
    uint32_t first = kTcNobody;
    for (size_t k = 0u; k < n; ++k) {
        if (!in_view(seen[k].second)) continue;
        if (tc_disguised(seen[k].second)) tc_blow_cover(seen[k].second, me_, TcBlown::Spotted);
        mark(seen[k].second, r.spot_active_s);
        if (first == kTcNobody) first = seen[k].second;
    }
    if (wheel) tc_say(me_, TcVoice::SpotVehicle);
    else if (first != kTcNobody) tc_say(me_, tc_spot_line(first));
    else if (!gear) tc_ask_or_order(); // TC's soldiers have no words for a mine or a beacon
}

// What somebody shouts when they see this soldier.
TcVoice WarSimulation::Impl::tc_spot_line(uint32_t enemy) const {
    if (enemy == me_) return TcVoice::SpotInfantry;
    switch (KitToTcSoldierClass(static_cast<KitId>(army_.kit_id[enemy]))) {
    case TcSoldierClass::Recon: return TcVoice::SpotSniper;
    case TcSoldierClass::Support: return TcVoice::SpotMachineGun;
    case TcSoldierClass::Engineer: return army_.active_slot[enemy] == static_cast<uint8_t>(KitEquipSlot::Gadget1) ? TcVoice::SpotRocketeer : TcVoice::SpotInfantry;
    default: return TcVoice::SpotInfantry;
    }
}

// Before the player moves.
void WarSimulation::Impl::tc_give_up() {
    TcHarm h;
    h.target = h.by = me_;
    h.by_team = tc_team_of(me_);
    h.damage = 1000.0f;
    h.arm = { TcArmKind::GaveUp, 0u };
    h.from = player_.pos + Vec3{ 0.0f, 1.0f, 0.0f };
    tc_hurt(h);
}

// Whoever played the soldier of a server's match has gone. It leaves the field without costing anything, and the next one begins at zero.
void WarSimulation::Impl::tc_player_leaves() {
    if (const uint32_t vi = tc_wheel_of(me_); vi != kNoWheel && tc_wheel_leave(me_, true)) tc_wheel_next_driver(vi);
    if (tc_is_up(me_)) tc_give_up();
    tc_die(me_);
    TcSoldier& me = tc_of(me_);
    me.cost_due = false;
    me.score = 0;
    me.streak = me.bad_run = 0u;
    player_.score = player_.kills = player_.deaths = 0;
    player_.menu_bg_mode = true;
    offer_by_ = kTcNobody;
    kill_card_ = TcKillCard{};
    rewards_.clear();
    career_.NewRound();
    took_part_ = false;
    tally_ = {};
    tally_.from_s = match_.time_s;
    my_group_ = 0;
}

void WarSimulation::Impl::tc_player_begins(float dt, PlayerInputState& in) {
    TcPlayerState& b = player_.tc;
    b.move = &rules_->movement;
    b.soldier = &rules_->soldier;
    b.perks = tc_of(me_).perks;
    tc_player_wishes(in);
    tc_watch_player(dt, in);
    if (player_.menu_bg_mode || player_.free_cam) return;
    tc_player_down(dt, in);
    if (tc_of(me_).life == TcLife::Down) in.toggle_freecam_f = false; // the key of the knife, too: whoever lies here has a medic to wait for and to answer
    const bool up = tc_is_up(me_) && player_.in_vehicle_idx < 0;
    const bool spot = in.heal_q, waits = tc_nobody_moves();
    in.heal_q = false;
    in.toggle_freecam_f = in.toggle_freecam_f || (up && in.melee); // [F] is the knife here
    if (waits) {
        in.move_forward = in.move_right = 0.0f;
        in.jump = in.sprint = in.fire = in.throw_grenade_g = false;
        in.use_gadget_1 = in.use_gadget_2 = false;
    }
    tc_steer(dt, in);
    if (up && tc_of(me_).protect_ends && (in.move_forward != 0.0f || in.move_right != 0.0f || in.jump || in.fire || in.throw_grenade_g || in.toggle_freecam_f ||
        in.use_gadget_1 || in.use_gadget_2)) {
        tc_of(me_).protect = 0.0f; // whoever does something can be hurt at once
    }
    if (up) {
        Vec3 eye{}, fwd{};
        get_player_aim_ray(eye, fwd);
        b.comrade_ahead = tc_comrade_ahead(me_, eye, fwd);
    }
    if (up && !waits && tc_of(me_).scene < 0) tc_player_grabs(in);
    if (up && tc_of(me_).scene >= 0) {
        // A takedown has them, as the attacker or as the victim: nothing they press counts
        in.move_forward = in.move_right = in.mouse_dx = in.mouse_dy = 0.0f;
        in.jump = in.sprint = in.crouch = in.toggle_prone_z = in.fire = in.alt_fire = in.reload = in.throw_grenade_g = false;
        in.use_gadget_1 = in.use_gadget_2 = in.detonate_c4 = in.toggle_laser = in.toggle_ordnance_v = in.toggle_freecam_f = false;
        in.interact_e = in.interact_held = in.respawn_key = in.tc_give_up = false;
        in.equip_slot = 0;
        in.scroll_slot_delta = 0;
        in.weapon_slot = 0;
    }
    // At an M-COM station: hold [E], or let the robot do it. Whoever does it can do nothing else.
    const int32_t crate = up && (in.interact_held || remote_.working) ? tc_crate_for(me_) : -1;
    if (up && in.interact_e && crate < 0 && player_.in_vehicle_idx < 0 && (wheels_.empty() || tc_wheel_ahead() < 0)) {
        const TcThing* mine = tc_own_thing_ahead();
        if (mine && mine->kind == KitGadgetId::Mortar) tc_take_over(mine->id);
        else if (mine) tc_pick_up();
        else if (const TcKit* kit = tc_kit_ahead()) tc_swap_kit(kit->id);
        else if (const int32_t box = tc_power_box(); box >= 0) {
            const PowerBox& cabinet = level_power_.boxes[static_cast<size_t>(box)];
            tc_switch_power(cabinet.section, !power_[cabinet.section].off, me_, cabinet.front);
        } else if (const int32_t lift = level_moves_.LiftFor(player_.pos); lift >= 0) level_moves_.Send(lift);
    }
    // TC takes a kit with the reload key held down; how long it does not say. [E] does the same at once.
    reload_down_s_ = in.reload_held ? reload_down_s_ + dt : 0.0f;
    if (!in.reload_held) kit_taken_ = false;
    if (up && crate < 0 && reload_down_s_ >= 0.4f && !kit_taken_) {
        if (const TcKit* kit = tc_kit_ahead()) {
            tc_swap_kit(kit->id);
            kit_taken_ = true;
        }
    }
    for (uint32_t m = 0u; m < rush_mcom_count_; ++m) {
        if (static_cast<int32_t>(m) == crate) rush_mcoms_[m].user = me_;
        else if (rush_mcoms_[m].user == me_) rush_mcoms_[m].user = kTcNobody;
    }
    if (crate >= 0) {
        in.move_forward = in.move_right = 0.0f;
        in.jump = in.sprint = in.fire = in.throw_grenade_g = false;
        in.use_gadget_1 = in.use_gadget_2 = in.alt_fire = in.reload = false;
        b.busy = std::max(b.busy, 0.15f);
    }
    if (in.respawn_key || in.tc_give_up) {
        in.respawn_key = false;
        if (up) {
            tc_give_up();
            return;
        }
    }
    if (!up) return;
    ShotHit under;
    if (tc_ray(player_.pos + Vec3{ 0.0f, 0.35f, 0.0f }, player_.pos - Vec3{ 0.0f, 0.45f, 0.0f }, under, UINT32_MAX, true)) {
        b.ground = static_cast<uint8_t>(under.surface);
    }
    b.gun_above = tc_gun_above(me_, SanitizeKitLoadout(player_.kit, player_.loadout.for_kit(player_.kit)).gadget1);
    if (in.tc_call != 0u) tc_call(static_cast<uint8_t>(in.tc_call - 1u));
    tc_spot(dt, spot || in.tc_call == 1u);
    tc_hint_ahead(dt);
}

// After the player has moved.
void WarSimulation::Impl::tc_player_ends(float dt) {
    if (std::exchange(player_.tc.new_bolt, false)) frame_named_sounds_.push_back({ TcName("sound/weapons/handheld/xp4_xbow/xbow_xp4_boltchange"), player_.pos + Vec3{ 0.0f, 1.2f, 0.0f }, 0.7f });
    if (float& hurt = player_.tc.fall_hurt; hurt > 0.0f) {
        TcHarm h;
        h.target = h.by = me_;
        h.by_team = tc_team_of(me_);
        const TcPlace& place = collider_.Place();
        h.damage = place.one_building && player_.pos.y < place.low - 4.0f ? 1000.0f : hurt; // down from the tower: no medic comes there
        h.zone = TcBodyZone::Legs;
        h.arm = { TcArmKind::Fall, 0u };
        h.from = player_.pos;
        hurt = 0.0f;
        tc_hurt(h);
    }
    tc_player_waits(dt);
    tc_seek(dt);
    tc_show_remote();
}

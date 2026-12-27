// AI players (tc_thinkers.h): how they get a body, what they see and remember, and what they are told. What the body does about it
// is in tc_thinkers_play.inl. Member functions of WarSimulation::Impl, included at the end of war_simulation.cpp after tc_spy.inl.

namespace {

constexpr float kThinkerSees = 60.0f, kThinkerSeesFar = 130.0f; // m, with a knife and with a gun
constexpr float kThinkerSeesWheels = 200.0f; // m, vehicles
constexpr float kThinkerCone = 0.5373f;  // as far to the side as on a screen
constexpr float kPickerTense = 2.0f, kPickerCalm = 10.0f; // s between two questions to somebody who only picks, if nothing happens,
constexpr float kPickerStabs = 9.0f;     // and s nobody asks them while they are after somebody: whoever forgets everything between two questions never gets there
constexpr float kPickerSent = 30.0f, kPickerIdle = 4.0f; // s for one with a gun, whose body gets along by itself: on the way somewhere, and without anything to do
constexpr float kThinkerRecalls = 30.0f; // s: for so long they are told where somebody was
constexpr float kThinkerHearsFire = 50.0f; // m: about the lead in the air they know no more than what is around them

std::string whole(float v) { return std::to_string(static_cast<int>(std::lround(v))); }
std::string capitals(std::string s) {
    for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}
bool in_kit(const BotGear& gear, KitGadgetId id) { return gear.gadget1 == static_cast<uint8_t>(id) || gear.gadget2 == static_cast<uint8_t>(id); }
KitGadgetId GadgetCalled(const std::string& what) {
    static constexpr struct { const char* what; KitGadgetId id; } kThings[] = {
        { "MEDKIT", KitGadgetId::MedkitBag }, { "AMMO", KitGadgetId::AmmoBox }, { "SENSOR", KitGadgetId::TugsSensor }, { "BEACON", KitGadgetId::RadioBeacon },
        { "CLAYMORE", KitGadgetId::Claymore }, { "TORCH", KitGadgetId::RepairTorch }, { "ROCKET", KitGadgetId::AtLauncher }, { "SMOKE", KitGadgetId::M320Smoke },
    };
    for (const auto& k : kThings) if (what == k.what) return k.id;
    return KitGadgetId::None;
}

} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// Coming and going
// ---------------------------------------------------------------------------------------------------------------------

// The names of the places, around the flags; where there are none, around the middle of it all
void WarSimulation::Impl::tc_name_places() {
    std::vector<MapWords::Flag> flags;
    const bool rush = IsRushMode(match_config_.mode);
    map_words_base_ = -1;
    cp_words_.assign(cps_.size(), "");
    if (rush) {
        for (uint32_t m = 0u; m < rush_mcom_count_; ++m) { // the stations they fight about now
            const RuntimeRushMcom& rm = rush_mcoms_[m];
            if (rm.state.sector != rush_sector_ || rm.nav_node >= nav_.num_nodes()) continue;
            flags.push_back({ std::string(1u, static_cast<char>('A' + rm.state.index)), rm.state.pos, rm.nav_node, false });
        }
        map_words_base_ = static_cast<int32_t>(rush_sector_);
    }
    uint32_t us = 0u, ru = 0u, letter = 0u;
    for (const RuntimeControlPoint& cp : cps_) {
        if (cp.nav_node >= nav_.num_nodes()) continue;
        std::string code;
        if (cp.def.unable_to_change_team) {
            uint32_t& n = cp.owner_team == 2 ? ru : us;
            code = cp.owner_team == 2 ? "R" : "U";
            if (n++ > 0u) code += std::string(1u, static_cast<char>('A' + n));
        } else if (rush) {
            continue;
        } else {
            code = std::string(1u, static_cast<char>('A' + std::min(letter++, 18u)));
        }
        cp_words_[static_cast<size_t>(&cp - cps_.data())] = code;
        flags.push_back({ code, cp.def.pos, cp.nav_node, cp.def.unable_to_change_team });
    }
    if (flags.empty()) {
        Vec3 mid{};
        float n = 0.0f;
        for (const TcSpawnPlace& pl : tc_places_) for (const TcSpawnSpot& s : pl.spots) { mid = mid + s.pos; n += 1.0f; }
        if (n > 0.0f) mid = mid * (1.0f / n);
        const uint32_t node = nav_.find_nearest_node_3d(mid.x, mid.y, mid.z, true);
        if (node < nav_.num_nodes()) flags.push_back({ "X", { nav_.node_x[node], nav_.node_y[node], nav_.node_z[node] }, node, false });
    }
    map_words_.Build(nav_, goal_fields_, std::move(flags),
        [this](const Vec3& p) {
            const uint32_t a = level_power_.sections.empty() ? UINT32_MAX : static_cast<uint32_t>(level_power_.At(p));
            std::string name = a < level_power_.sections.size() ? level_power_.sections[a].name : std::string{};
            for (char& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return name;
        },
        [this](const Vec3& p) { return collider_.HasLineOfSight(p, p + Vec3{ 0.0f, 60.0f, 0.0f }); });
    map_words_for_ = nav_.num_nodes();
    map_spots_.Build(nav_, map_words_, { level_moves_.Lifts(), level_moves_.Belts(), smoke_banks_, level_hurts_, level_wrecks_, match_.stage_bit },
        [this](const Vec3& a, const Vec3& b) { return collider_.HasLineOfSight(a, b); });
}

// Somebody wants to play. Their number, or 0: no place
uint32_t WarSimulation::Impl::tc_add_thinker(const ThinkerCard& card) {
    if (!tc_refuses(card).empty()) return 0u;
    if (!map_words_.Built()) tc_name_places();
    Thinker t;
    t.id = ++thinker_ids_;
    t.card = card;
    t.card.tag = TcAiName(card.tag, card.model);
    const auto taken = [&](const std::string& tag) {
        bool any = std::any_of(thinkers_.begin(), thinkers_.end(), [&](const Thinker& o) { return o.card.tag == tag; });
        for_people([&](const TcSeat& p) { any = any || p.player_name_ == tag; });
        char bot[24];
        for (uint32_t i = 0u; i < bots() && !any; ++i) {
            TcBotName(bot, i, name_set_);
            any = tag == bot;
        }
        return any;
    };
    const std::string wish = t.card.tag;
    for (uint32_t n = 2u; n < 40u && taken(t.card.tag); ++n) t.card.tag = wish.substr(0u, kTcAiNameMost - (n < 10u ? 1u : 2u)) + std::to_string(n);
    if (t.card.team < 1u || t.card.team > sides()) { // with the people, where most of them are
        std::array<uint32_t, kMaxSides> n{};
        for_people([&](const TcSeat& p) { ++n[SideIndex(tc_team_of(p.who))]; });
        t.card.team = static_cast<uint8_t>(1u + (std::max_element(n.begin(), n.begin() + sides()) - n.begin()));
        if (t.card.job == ThinkerJob::Commander && tc_commander(t.card.team) != nullptr) t.card.team = 3u - t.card.team;
    }
    const bool commands = t.card.job == ThinkerJob::Commander;
    if (t.card.job != ThinkerJob::Spy) t.strike_odds = -1; // only the spy has those goggles
    else t.strike_eyes = -1;
    if (t.card.job == ThinkerJob::Soldier || t.card.job == ThinkerJob::Leader) t.wakes = ThinkerWords::kAlways | ThinkerWords::kDone | ThinkerWords::kChat;
    if (t.card.job == ThinkerJob::Leader) t.wakes |= ThinkerWords::kFlags;
    if (commands) { t.wakes = ThinkerWords::kAlways | ThinkerWords::kFlags | ThinkerWords::kChat; t.up = true; }
    for (const RuntimeControlPoint& cp : cps_) t.flags.push_back(cp.owner_team);
    thinkers_.push_back(std::move(t));
    tc_thinker_seat(thinkers_.back());
    tc_tell_all("[AI] " + thinkers_.back().card.tag + (commands ? std::string(" commands the ") + (thinkers_.back().card.team == 1u ? "US" : "RU") + " now: " : std::string(" is in: ")) + TcModelText(card.model, card.effort));
    return thinkers_.back().id;
}

// A body for them: that of a bot who is dead anyway, from the squad of the people if it can be
bool WarSimulation::Impl::tc_thinker_seat(Thinker& t) {
    if (t.who != kTcNobody) return true;
    if (t.card.job == ThinkerJob::Commander) return false; // needs none
    const bool before = tc_nobody_moves() || match_.time_s < 2.0f; // nobody has fought yet: whoever is there just is not
    if (round_over_) return false;
    const bool leader = t.card.job == ThinkerJob::Leader, gun = leader || t.card.job == ThinkerJob::Soldier;
    uint32_t pick = kTcNobody;
    int best = -1;
    bool with_people = false;
    for (uint32_t i = 0u; i < bots(); ++i) {
        if (tc_side(i) != t.card.team || tc_thinker(i) != nullptr || tc_sits_out(i)) continue;
        const bool alone = tc_alone(i), ours = tc_people_in(i & ~3u) > 0u && !(gun && alone); // where a person has taken the place of a bot, that one is in no squad any more
        with_people = with_people || ours;
        const bool up = army_.alive[i] != 0u, takes_over = gun && !leader && ours && tc_lends_body(i); // next to a person they also go on from where a living one is
        if (up ? !before && !takes_over : tc_[i].life != TcLife::Dead) continue;
        // A leader needs a squad without anybody else who leads it
        const int worth = leader ? (ours || alone || tc_people_in(i & ~3u) > 0u ? 0 : 2) + ((i & 3u) == 0u ? 1 : 0) : (ours ? 4 : 0) + (up ? 0 : 2) + ((i & 3u) == 3u ? 1 : 0);
        if (worth > best) { best = worth; pick = i; }
    }
    if (pick == kTcNobody || (with_people && t.card.job != ThinkerJob::Leader && best < 4 && t.asks_s < 20.0f)) return false; // one of that squad is worth waiting for
    const uint32_t i = pick;
    if (army_.alive[i] != 0u && before) {
        army_.alive[i] = 0u;
        army_.death_timer[i] = 1e6f; // and leaves no body
        tc_[i].life = TcLife::Dead;
    }
    tc_leaves_spy(i);
    tc_forget(i);
    t.who = i;
    t.lent = { tc_[i].talent, tc_[i].score, army_.kills[i], army_.deaths[i], {} };
    if (i < diary_.size()) std::swap(t.lent.diary, diary_[i]);
    tc_[i].talent = TcTalent{};
    tc_[i].score = 0;
    tc_[i].bad_run = 0u;
    army_.kills[i] = army_.deaths[i] = 0u;
    tc_new_face(i);
    if (t.card.job == ThinkerJob::Soldier && !t.kit_asked) t.kit = tc_thinker_kit(t);
    if (gun) army_.gear[i].specialization = (t.spec = tc_thinker_spec(t)) | 8u;
    if (gun && !leader && tc_rules_ && army_.alive[i] != 0u) { // goes on from where that one is, but with their own things: whoever is told that there is a gunner now asks for ammunition
        army_.weapon_type[i] = t.kit == static_cast<uint8_t>(KitId::Medic) ? uint8_t{ 0u } : t.kit;
        army_.ai_role[i] = static_cast<uint8_t>(AssignBotRole(kit_slot(i), army_.weapon_type[i] & 3u));
        army_.active_slot[i] = 0u;
        army_.reload_timer[i] = 0.0f;
        tc_takes_kit(i, army_.team[i]);
        if (rules_) tc_arm_bot(i);
    }
    army_.respawn_timer[i] = std::min(army_.respawn_timer[i], 3.0f);
    t.up = t.covered = false;
    return true;
}

// Whose body could be somebody else's from now on: that of the dead, and of those who have nothing to do right now
bool WarSimulation::Impl::tc_lends_body(uint32_t i) const {
    if (army_.alive[i] == 0u) return tc_[i].life == TcLife::Dead;
    return tc_is_up(i) && !tc_hands_full(i) && tc_stabber(i) == nullptr && tc_company(i) == nullptr && army_.in_vehicle_cabin[i] == 0u;
}

// Somebody else is in there from now on: whatever was between them and the people does not count for them
void WarSimulation::Impl::tc_new_face(uint32_t who) {
    if (who < home_.tc_feud_.size()) home_.tc_feud_[who] = {};
    for (const std::unique_ptr<TcSeat>& g : guests_) if (g && who < g->tc_feud_.size()) g->tc_feud_[who] = {};
}

void WarSimulation::Impl::tc_remove_thinker(uint32_t id) {
    Thinker* const t = tc_thinker_no(id);
    if (t == nullptr) return;
    tc_note_leaving(*t);
    if (t->card.job == ThinkerJob::Commander) tc_commander_off(*t);
    tc_thinker_gives_back(*t);
    tc_tell_all("[AI] " + t->card.tag + " has left");
    std::erase_if(thinkers_, [&](const Thinker& o) { return o.id == id; });
}

// The bot gets its body back
void WarSimulation::Impl::tc_thinker_gives_back(Thinker& t) {
    const uint32_t i = t.who;
    tc_squad_off(t);
    tc_lets_off(i);
    t.walks = {};
    t.ride = {};
    t.who = kTcNobody;
    if (i >= tc_.size() || i >= army_.capacity) return;
    tc_[i].steps = false;
    tc_[i].calls = {};
    tc_forget(i);
    tc_[i].talent = t.lent.talent;
    tc_[i].score = t.lent.score;
    army_.kills[i] = t.lent.kills;
    army_.deaths[i] = t.lent.deaths;
    if (i < diary_.size()) diary_[i] = std::move(t.lent.diary);
    tc_new_face(i);
    if (TcSpy* const s = tc_role(i)) {
        s->does = TcSpyDoes::Walks;
        s->left_s = 0.0f;
        s->road_n = 0u;
        s->node = UINT32_MAX;
    }
}

// Between two ticks: whatever the bot has left behind goes, and nobody may be looking at it just then
void WarSimulation::Impl::tc_thinkers_sit() {
    for (Thinker& t : thinkers_) {
        if (t.who != kTcNobody && t.who >= bots()) tc_thinker_gives_back(t); // the army has shrunk
        if (t.who == kTcNobody) tc_thinker_seat(t);
        else if ((sim_tick_ + t.id) % 30u == 0u) tc_thinker_moves_over(t);
    }
}

bool WarSimulation::Impl::tc_thinker_wants_in(uint8_t team, uint8_t what) const {
    return std::any_of(thinkers_.begin(), thinkers_.end(), [&](const Thinker& t) {
        return t.who < bots() && army_.alive[t.who] == 0u && army_.team[t.who] == team && t.card.job == (what == 2u ? ThinkerJob::Spy : ThinkerJob::Comrade) &&
               tc_[t.who].life == TcLife::Dead;
    });
}

// Theirs is dead and could come back now: does it stay on the deploy screen?
bool WarSimulation::Impl::tc_thinker_waits(uint32_t i) {
    Thinker* const t = tc_thinker(i);
    if (t == nullptr || (t->card.job != ThinkerJob::Comrade && t->card.job != ThinkerJob::Spy)) return false;
    if (!tc_has_spies()) return true;
    const uint8_t team = army_.team[i];
    const TcSpy& s = spies_[team == 2u ? 1u : 0u];
    if (t->card.job == ThinkerJob::Spy) return s.who != kTcNobody || tc_waits_for_spy(team, 2u, true); // people first
    if (s.who == kTcNobody || s.who == i || !tc_is_up(s.who) || !spy_guests_) return true;
    const auto room = std::count(s.guests.begin(), s.guests.end(), kTcNobody);
    if (room <= (tc_waits_for_spy(team, 1u, true) ? 1 : 0)) return true;
    const bool at_once = t->join_behind <= 0.0f;
    if (!at_once && ((!s.quiet && !s.beacon_quiet) || (s.through < t->join_behind && !s.beacon_quiet))) return true;
    uint64_t rng = (sim_tick_ + 1u) * 0x9E3779B97F4A7C15ull ^ i;
    const TcThing* const beacon = tc_spy_beacon(s);
    t->comes_by_beacon = beacon != nullptr && beacon->resting && (s.beacon_quiet || !s.quiet) && tc_step_aside(beacon->pos, rng, t->comes_at, t->comes_node);
    if (t->comes_by_beacon) { t->comes_yaw = beacon->yaw; return false; }
    return !tc_can_join(s.who, false) || !tc_beside(s.who, rng, t->comes_at, t->comes_node, t->comes_yaw);
}

// They come in now. True: there; false: where everybody else does
bool WarSimulation::Impl::tc_thinker_comes_in(Thinker& t, Vec3& out, uint32_t& out_node, float& out_yaw) {
    const uint32_t i = t.who;
    TcSpy& s = spies_[army_.team[i] == 2u ? 1u : 0u];
    if (t.card.job == ThinkerJob::Spy) {
        if (s.who == kTcNobody && tc_has_spies()) tc_dress_up(s, i, army_.rng_state[i]);
        return false;
    }
    if (tc_thinker_has_gun(i)) { // with whoever leads the squad, unless they have said where
        uint64_t& rng = army_.rng_state[i];
        const uint8_t team = army_.team[i];
        const bool named = t.deploy_who != kTcNobody || t.deploy_at < map_words_.Places().size();
        const uint32_t mate = named ? t.deploy_who : tc_led_by(tc_squad_of(i));
        if (mate != kTcNobody && mate != i && match_.time_s > 5.0f && tc_same_squad(mate, i) && tc_can_join(mate, !named) && tc_beside(mate, rng, out, out_node, out_yaw)) {
            tc_score(mate, TcScore::SquadSpawn);
            return true;
        }
        if (t.deploy_at >= map_words_.Places().size()) return false;
        const std::string& flag = map_words_.Flags()[map_words_.Places()[t.deploy_at].flag].code;
        for (TcSpawnPlace& pl : tc_places_) {
            const size_t c = pl.cp < 0 ? SIZE_MAX : static_cast<size_t>(pl.cp);
            if (c >= std::min(cps_.size(), cp_words_.size()) || cp_words_[c] != flag || cps_[c].owner_team != static_cast<int32_t>(team) || (pl.team != 0u && pl.team != team) || pl.spots.empty()) continue;
            const TcSpawnSpot& spot = pl.spots[tc_take_spot(pl, team, rng, i)];
            out = spot.pos;
            out_node = spot.node;
            out_yaw = spot.yaw;
            return true;
        }
        return false; // not theirs any more
    }
    if (t.card.job != ThinkerJob::Comrade || t.comes_node >= nav_.num_nodes()) return false;
    out = t.comes_at;
    out_node = t.comes_node;
    out_yaw = t.comes_yaw;
    t.comes_node = UINT32_MAX;
    tc_comes_in(i, s, t.comes_by_beacon);
    return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// What they see and hear
// ---------------------------------------------------------------------------------------------------------------------

void WarSimulation::Impl::tc_thinker_hears(Thinker& t, uint32_t why, std::string text, std::string about) {
    if (text.empty()) return; // nothing worth telling
    if (!about.empty()) std::erase_if(t.news, [&](const Thinker::News& n) { return n.about == about; });
    if (t.news.size() >= 10u) t.news.erase(t.news.begin());
    t.news.push_back({ std::move(text), std::move(about), (why & ThinkerWords::kChat) != 0u });
    if ((why & (t.wakes | ThinkerWords::kAlways)) != 0u) t.woken = true;
}

// Somebody has gone down, and it was an AI player who did it
void WarSimulation::Impl::tc_thinker_scores(const TcHarm& h) {
    Thinker* const t = tc_thinker(h.by);
    if (t == nullptr) return;
    const bool knife = h.arm.kind == TcArmKind::Knife, mine = h.arm.kind == TcArmKind::Gadget && h.arm.id == static_cast<uint8_t>(KitGadgetId::Claymore);
    std::string text = knife ? "you have stabbed " : (mine ? "your claymore got " : "you have killed ");
    text += tc_thinker_calls(*t, h.target);
    if (seat_of(h.target) != nullptr || tc_thinker(h.target) != nullptr) text += " \"" + tc_name_of(h.target) + "\"";
    if (knife) text += h.tags == TcTagKind::Plain ? ", their dog tags are yours" : ", a SPY: their special dog tags are yours";
    if (knife) ++t->stabs;
    if (mine) ++t->claymores;
    tc_thinker_hears(*t, mine ? ThinkerWords::kMine : ThinkerWords::kStab, std::move(text));
}

bool WarSimulation::Impl::tc_thinker_sees(uint32_t i, uint32_t e) const {
    const Vec3 p = tc_feet_of(i), q = tc_feet_of(e);
    const float dx = q.x - p.x, dz = q.z - p.z, d2 = dx * dx + dz * dz, far_m = tc_[i].carries == TcCarries::Knife ? kThinkerSees : kThinkerSeesFar;
    if (d2 > far_m * far_m) return false;
    if (dark_) if (const float sees = tc_shows(e) * tc_night_eyes(i); d2 > sees * sees) return false;
    const float yaw = army_.aim_yaw[i];
    if (d2 > 1.69f && std::sin(yaw) * dx + std::cos(yaw) * dz < kThinkerCone * std::sqrt(d2)) return false;
    return can_see(p + Vec3{ 0.0f, kTcEyeAt[tc_stance_of(i)], 0.0f }, q + Vec3{ 0.0f, kTcChestAt[tc_stance_of(e)], 0.0f });
}

ThinkerSight* WarSimulation::Impl::tc_thinker_knows(Thinker& t, uint32_t who) {
    if (who == kTcNobody) return nullptr;
    for (ThinkerSight& k : t.seen) if (k.who == who && k.life == tc_of(who).life_no) return &k;
    return nullptr;
}

// T9, M4 "SomePerson", or somebody they have never seen
std::string WarSimulation::Impl::tc_thinker_calls(Thinker& t, uint32_t who) {
    if (who == kTcNobody || !tc_somebody(who)) return "somebody";
    const bool ours = tc_team_of(who) == t.card.team;
    std::string name = ours && (seat_of(who) != nullptr || tc_thinker(who) != nullptr || tc_spy(who) != nullptr) ? " \"" + tc_name_of(who) + "\"" : "";
    if (const ThinkerSight* const k = tc_thinker_knows(t, who)) return (k->foe ? "T" : "M") + std::to_string(k->number) + name;
    if (ours && !name.empty()) return name.substr(1u);
    return ours ? "a comrade" : "somebody you have not seen";
}

// Once in a while their eyes go over everything in front of them
void WarSimulation::Impl::tc_thinker_watches(Thinker& t) {
    const uint32_t i = t.who;
    const float now = match_.time_s;
    if (t.trod.size() != kTreads) t.trod.assign(kTreads, {});
    const float since = clamp_val(now - t.trod_s, 0.02f, 0.5f);
    t.trod_s = now;
    std::vector<uint32_t> in_view;
    for (uint32_t k = 0u; k <= army_.active_count; ++k) {
        const uint32_t e = tc_nth(k);
        if (e == i || !tc_somebody(e) || !tc_is_up(e) || (e < army_.active_count && army_.in_vehicle_cabin[e] != 0u) || !tc_thinker_sees(i, e)) continue;
        in_view.push_back(e);
    }
    for (ThinkerSight& s : t.seen) s.now = false;
    for (const uint32_t e : in_view) {
        const TcSoldier& b = tc_of(e);
        const bool me = e == me_, foe = tc_team_of(e) != t.card.team && !b.masked;
        const Vec3 p = tc_feet_of(e);
        const float vx = me ? player_.vel.x : army_.vel_x[e], vz = me ? player_.vel.z : army_.vel_z[e], pace = std::hypot(vx, vz);
        ThinkerSight* s = tc_thinker_knows(t, e);
        if (s != nullptr && s->foe != foe) { // one of ours? No, one of them. Or the other way round: they have lost sight of who that was
            s->was = s->foe ? uint16_t{ 0u } : s->number;
            s->foe = foe;
            s->number = foe ? ++t.foes : ++t.mates;
        }
        if (s == nullptr) {
            if (t.seen.size() >= 400u) std::erase_if(t.seen, [&](const ThinkerSight& o) { return now - o.when > 60.0f; });
            ThinkerSight fresh;
            fresh.who = e;
            fresh.life = b.life_no;
            fresh.foe = foe;
            fresh.number = foe ? ++t.foes : ++t.mates;
            fresh.stands = p;
            t.seen.push_back(fresh);
            s = &t.seen.back();
            if (foe && (t.wakes & ThinkerWords::kSeen) != 0u) tc_thinker_hears(t, ThinkerWords::kSeen, "T" + std::to_string(s->number) + " in view");
        }
        if (now - s->when > 1.0f) s->since = now;
        const bool moved = pace > 0.5f || flat_distance(p, s->stands) > 1.5f;
        s->still = moved ? 0.0f : s->still + clamp_val(now - s->when, 0.0f, 3.0f);
        if (moved) s->stands = p;
        s->now = true;
        s->when = now;
        s->at = p;
        s->yaw = me ? player_.yaw : army_.aim_yaw[e];
        s->pace = pace;
        s->place = map_words_.At(nav_, p);
        if (foe && pace >= std::max(1.0f, GetTcGadgetSpec(KitGadgetId::Claymore).trigger_min_speed_mps)) tread_down(t.trod, p, vx, vz, pace, now, since);
        if (foe && t.wake_near > 0.0f && t.near_s > 6.0f && !t.busy && flat_distance(p, tc_feet_of(i)) < t.wake_near && std::fabs(p.y - army_.pos_y[i]) < 3.0f) {
            t.near_s = 0.0f;
            tc_thinker_hears(t, ThinkerWords::kAlways, "T" + std::to_string(s->number) + " is close");
        }
    }
    t.tense = !tc_[i].masked || std::any_of(t.seen.begin(), t.seen.end(), [&](const ThinkerSight& k) { return k.foe && k.now && flat_distance(k.at, tc_feet_of(i)) < 25.0f; });
    std::erase_if(t.seen, [&](const ThinkerSight& o) { return !tc_somebody(o.who) || o.life != tc_of(o.who).life_no || now - o.when > 120.0f; });
    if (const uint32_t here = map_words_.At(nav_, tc_feet_of(i)); here != MapWords::kNowhere) {
        if (t.been.empty() || t.been.back().place != here) {
            std::erase_if(t.been, [&](const Thinker::Been& b) { return b.place == here; });
            if (t.been.size() >= 12u) t.been.erase(t.been.begin());
            t.been.push_back({ here, now });
        }
        t.been.back().when = now;
    }
}

// How many of those they know of would see what happens to `who`
uint32_t WarSimulation::Impl::tc_thinker_witnesses(const Thinker& t, uint32_t who) const {
    const Vec3 at = tc_feet_of(who);
    uint32_t n = 0u;
    for (const ThinkerSight& k : t.seen) if (k.foe && k.who != who && match_.time_s - k.when < 2.5f && tc_is_up(k.who) && tc_faces(k.who, at, 24.0f, 0.3f)) ++n;
    return n;
}

// Every tick
void WarSimulation::Impl::tc_thinkers(float dt) {
    if (IsRushMode(match_config_.mode) && map_words_base_ != static_cast<int32_t>(rush_sector_)) { // the fighting has moved on to other stations
        tc_name_places();
        for (Thinker& t : thinkers_) {
            for (ThinkerSight& k : t.seen) k.place = MapWords::kNowhere;
            t.been.clear();
            t.deploy_at = UINT32_MAX;
            tc_thinker_hears(t, ThinkerWords::kFlags, "the fight has moved on: the places have other names now, ask for the card");
        }
    } else if (map_words_for_ != nav_.num_nodes()) {
        map_words_.Refit(nav_);
        map_spots_.Refit(nav_);
        map_words_for_ = nav_.num_nodes();
    }
    for (Thinker& t : thinkers_) {
        t.slept_s += dt;
        t.hit_s += dt;
        t.near_s += dt;
        t.chat_s = std::max(0.0f, t.chat_s - dt);
        const bool gun = t.card.job == ThinkerJob::Soldier || t.card.job == ThinkerJob::Leader, doing = t.at < t.wishes.size();
        if (gun) t.busy = t.picks && t.who < bots() && (army_.own_sight_age[t.who] < 2.0f || army_.squad_ordered[t.who] != 0u || (t.told && doing)); // shoots, or somebody has said what to do
        else t.busy = t.picks && t.begun && doing && t.step_s < kPickerStabs && (t.wishes[t.at].does == WishDo::Mine || (t.wishes[t.at].does == WishDo::Stab && t.prey != kTcNobody));
        if (const float every = !t.picks ? t.wake_s : (gun ? (doing ? kPickerSent : kPickerIdle) : (t.tense ? kPickerTense : kPickerCalm)); every > 0.0f && t.slept_s >= every && t.up && !t.busy) t.woken = true;
        for (size_t c = 0u; c < std::min(cps_.size(), t.flags.size()); ++c) {
            if (t.flags[c] == cps_[c].owner_team) continue;
            t.flags[c] = cps_[c].owner_team;
            if (cps_[c].def.unable_to_change_team || cps_[c].owner_team == 0) continue;
            const bool ours = cps_[c].owner_team == static_cast<int32_t>(t.card.team);
            if (c < cp_words_.size() && !cp_words_[c].empty()) tc_thinker_hears(t, ThinkerWords::kFlags, (ours ? "we have " : "they have ") + cp_words_[c] + " now" + (ours && t.card.job == ThinkerJob::Commander ? tc_commander_took(t, static_cast<int16_t>(c)) : std::string{}), cp_words_[c]);
        }
        if (t.card.job == ThinkerJob::Commander) {
            tc_commands(t, dt);
            continue;
        }
        if (t.who == kTcNobody || t.who >= bots()) {
            t.asks_s += dt;
            continue;
        }
        const uint32_t i = t.who;
        const TcSpy& s = spies_[army_.team[i] == 2u ? 1u : 0u];
        const bool up = tc_is_up(i), fresh = up && !t.up;
        if (up != t.up) {
            t.up = up;
            if (gun && std::none_of(t.wishes.begin(), t.wishes.end(), [](const Wish& w) { return w.does == WishDo::Repeat; })) { // what is done is done, the rest goes on in the next life
                t.wishes.erase(t.wishes.begin(), t.wishes.begin() + static_cast<std::ptrdiff_t>(std::min(t.at, t.wishes.size())));
                if (!t.wishes.empty()) t.wishes.front().when = 0u;
            }
            t.at = 0u;
            t.begun = false;
            t.slips_s = t.rests_s = 0.0f;
            t.covered = up && tc_[i].masked;
            t.checked_by = kTcNobody;
            if (up) {
                t.seen.clear(); // everybody has moved on by now
                t.been.clear();
                t.failed.clear();
                t.trod.assign(kTreads, {});
                const std::string where = map_words_.Code(map_words_.At(nav_, tc_feet_of(i)));
                tc_thinker_hears(t, ThinkerWords::kSpy, t.card.job == ThinkerJob::Comrade && tc_is_guest(i) ? "you have joined " + tc_thinker_calls(t, s.who) + " at " + where
                    : (t.card.job == ThinkerJob::Spy && tc_spy(i) != nullptr ? "you are the spy now, at " + where : "you are in at " + where));
            } else {
                ++t.falls;
                const TcSoldier& b = tc_[i];
                std::string by = b.killer == kTcNobody ? std::string("an accident") : tc_thinker_calls(t, b.killer);
                if (const ThinkerSight* const k = b.killer == kTcNobody ? nullptr : tc_thinker_knows(t, b.killer); k != nullptr && !k->foe && tc_team_of(b.killer) != t.card.team) {
                    by = "one of them who is dressed as one of yours (" + by + ")"; // the card of whoever killed somebody shows their side
                }
                tc_thinker_hears(t, ThinkerWords::kDown, "DOWN: " + by + (b.killer == kTcNobody ? std::string{} : " with " + tc_arm_name(b.arm_of_death)));
            }
        }
        if (t.card.job == ThinkerJob::Comrade && !up && t.spy != s.who) { // somebody to join, or nobody any more
            t.spy = s.who;
            if (s.who != kTcNobody) tc_thinker_hears(t, 0u, "a spy has set out: " + tc_thinker_calls(t, s.who), "spy");
        }
        if (t.leads_on && (sim_tick_ + t.id) % 4u == 0u) tc_thinker_leads(t, 4.0f * dt); // also while they are down themselves
        if (!up) {
            tc_[i].steps = false;
            tc_[i].calls = {};
            t.ride = {};
            continue;
        }
        tc_thinker_gets_out(t);
        const bool covered_now = tc_[i].masked;
        if (covered_now != t.covered) {
            t.covered = covered_now;
            if (covered_now) tc_thinker_hears(t, ThinkerWords::kFoundOut, "nobody is after you any more, they take you for one of them again");
        }
        if (const uint32_t by = tc_[i].checked_by; by != t.checked_by) {
            t.checked_by = by;
            if (by != kTcNobody && covered_now) tc_thinker_hears(t, ThinkerWords::kChecked, tc_thinker_calls(t, by) + " comes to see who you are");
        }
        if (fresh || (sim_tick_ + t.id * 5u) % 12u == 0u) tc_thinker_watches(t);
        if (gun && tc_stabber(i) == nullptr) tc_thinker_fights(t, dt);
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// Names
// ---------------------------------------------------------------------------------------------------------------------

// B7, T9, M4, SPY, HERE, a gamer tag
WarSimulation::Impl::ThinkerGoal WarSimulation::Impl::tc_thinker_finds(Thinker& t, const std::string& name) {
    ThinkerGoal g;
    const auto person = [&](uint32_t who, const Vec3& at) {
        g.known = true;
        g.who = who;
        g.at = at;
        g.node = nav_.find_nearest_node_3d(at.x, at.y, at.z, true);
        g.place = map_words_.At(nav_, at);
    };
    if (name == "HERE" || name == "ME") {
        if (t.who < bots()) person(t.who, tc_feet_of(t.who));
        g.who = kTcNobody;
        return g;
    }
    if (name == "SPY") {
        const uint32_t spy = spies_[t.card.team == 2u ? 1u : 0u].who;
        if (spy != kTcNobody && tc_somebody(spy)) person(spy, tc_feet_of(spy)); // everybody has their comrades on the map
        return g;
    }
    if (name == "LEADER") {
        uint32_t leader = t.who < bots() ? tc_led_by(tc_squad_of(t.who)) : kTcNobody;
        for (const Thinker& o : thinkers_) if (leader == kTcNobody && o.card.job == ThinkerJob::Leader && o.who < bots() && o.who != t.who && tc_same_squad(o.who, t.who)) leader = o.who;
        if (leader != kTcNobody) person(leader, tc_feet_of(leader));
        return g;
    }
    if (name == "CALLER") { // whoever has written to them
        if (const uint32_t by = t.caller; by != kTcNobody && tc_somebody(by) && tc_team_of(by) == t.card.team) person(by, tc_feet_of(by));
        return g;
    }
    if (name == "BASE" || name == "HOME") {
        if (const uint32_t place = map_words_.Find(t.card.team == 2u ? "R" : "U"); place != MapWords::kNowhere) return tc_thinker_finds(t, map_words_.Code(place));
        return g;
    }
    if (name == "BEACON") {
        if (const TcThing* const b = tc_spy_beacon(spies_[t.card.team == 2u ? 1u : 0u])) person(kTcNobody, b->pos);
        return g;
    }
    if (name.size() >= 2u && name.size() <= 5u && (name[0] == 'T' || name[0] == 'M') && std::all_of(name.begin() + 1, name.end(), [](char c) { return c >= '0' && c <= '9'; })) {
        const uint32_t n = static_cast<uint32_t>(std::strtoul(name.c_str() + 1, nullptr, 10));
        for (const ThinkerSight& k : t.seen) if (k.number == n && k.foe == (name[0] == 'T')) person(k.who, k.foe || tc_team_of(k.who) != t.card.team ? k.at : tc_feet_of(k.who));
        if (g.known) return g;
    }
    if (const uint32_t place = map_words_.Find(name); place != MapWords::kNowhere) {
        const MapWords::Place& p = map_words_.Places()[place];
        g.known = true;
        g.place = place;
        g.node = p.node;
        g.at = p.node < nav_.num_nodes() ? Vec3{ nav_.node_x[p.node], nav_.node_y[p.node], nav_.node_z[p.node] } : p.at;
        return g;
    }
    if (const MapSpot::End e = tc_thinker_spot_at(t, name); e.Valid()) { // STAIRS2, HOUSE1F3, TRAIN
        g.known = true;
        g.node = e.node;
        g.at = e.at;
        g.place = map_words_.At(nav_, e.at);
        return g;
    }
    const auto called = [&](uint32_t who) { return !g.known && tc_somebody(who) && tc_team_of(who) == t.card.team && capitals(tc_name_of(who)) == name; };
    for_people([&](const TcSeat& p) { if (called(p.who)) person(p.who, tc_feet_of(p.who)); });
    for (const Thinker& o : thinkers_) if (o.who != kTcNobody && (called(o.who) || (o.card.team == t.card.team && !g.known && capitals(TcAiTag(o.card.tag, o.card.model)) == name))) person(o.who, tc_feet_of(o.who));
    if (!g.known && t.who < bots()) { // the bots of their own squad
        std::array<uint32_t, 4> squad{};
        const uint32_t n = tc_members(tc_squad_of(t.who), squad);
        for (uint32_t k = 0u; k < n; ++k) if (called(squad[k])) person(squad[k], tc_feet_of(squad[k]));
    }
    return g;
}

// Whose lights somebody means: those of the hall with that name ("TICKET HALL", "THE LOCKERS"), of the hall that place or person is in, or of the one they
// are in themselves. Below 0: there is no switch box for them
int32_t WarSimulation::Impl::tc_thinker_hall(Thinker& t, const std::string& name) {
    for (size_t s = 0u; s < power_.size(); ++s) {
        const std::string& hall = level_power_.sections[s].name;
        if (!hall.empty() && name.find(hall.substr(0u, hall.find(' '))) != std::string::npos) return static_cast<int32_t>(s);
    }
    const bool here = name.empty() || name == "ANY" || name == "AROUND";
    const ThinkerGoal g = power_.empty() ? ThinkerGoal{} : tc_thinker_finds(t, here ? "HERE" : name);
    if (!g.known) return -1;
    if (const int32_t s = level_power_.At(g.at + Vec3{ 0.0f, 1.0f, 0.0f }); s >= 0) return s;
    int32_t pick = -1;
    float least = 60.0f; // it is in none of them: the one with the closest box
    for (const PowerBox& b : level_power_.boxes) {
        const float d = flat_distance(b.front, g.at) + 3.0f * std::fabs(b.front.y - g.at.y);
        if (d < least) { least = d; pick = static_cast<int32_t>(b.section); }
    }
    return pick;
}

// "Switch boxes for the lights: TICKET HALL at B4 and B7; ...", for those who cannot see them on the walls
std::string WarSimulation::Impl::tc_switch_boxes() const {
    std::string r;
    for (size_t s = 0u; s < power_.size(); ++s) {
        std::string at;
        for (uint32_t k = 0u; k < level_power_.boxes.size(); ++k) {
            const uint32_t node = level_power_.boxes[k].section == s ? tc_before_box(k) : UINT32_MAX;
            const uint32_t place = node < nav_.num_nodes() ? map_words_.At(nav_, { nav_.node_x[node], nav_.node_y[node], nav_.node_z[node] }) : MapWords::kNowhere;
            if (place != MapWords::kNowhere) at += (at.empty() ? " at " : " and ") + map_words_.Code(place);
        }
        if (!at.empty()) r += (r.empty() ? "" : "; ") + level_power_.sections[s].name + at;
    }
    return r.empty() ? r : "Switch boxes for the lights: " + r + ". \"lights off " + level_power_.sections[0].name + "\", \"lights on B\": your body goes to the closer one and throws the switch.\n";
}

// Which way that is: a place (the way one has to go there), a person, or 3H as on a clock
float WarSimulation::Impl::tc_thinker_yaw_to(Thinker& t, const std::string& name, const Vec3& from, float otherwise) {
    if (name.empty()) return otherwise;
    if (name.size() >= 2u && name.size() <= 3u && name.back() == 'H' && std::all_of(name.begin(), name.end() - 1, [](char c) { return c >= '0' && c <= '9'; })) {
        return wrap_angle(army_.aim_yaw[t.who] + static_cast<float>(std::strtol(name.c_str(), nullptr, 10) % 12) * (kTwoPi / 12.0f));
    }
    const ThinkerGoal g = tc_thinker_finds(t, name);
    if (!g.known) return otherwise;
    Vec3 to = g.at;
    if (g.who == kTcNobody) if (const uint32_t next = map_words_.Next(map_words_.At(nav_, from), g.place); next != MapWords::kNowhere) to = map_words_.Places()[next].at;
    return flat_distance(to, from) < 0.5f ? otherwise : std::atan2(to.x - from.x, to.z - from.z);
}

// ---------------------------------------------------------------------------------------------------------------------
// What they are told
// ---------------------------------------------------------------------------------------------------------------------

// "12m 11h up": 12 h is straight ahead of them
std::string WarSimulation::Impl::tc_thinker_where(uint32_t i, const Vec3& q) const {
    const Vec3 p = tc_feet_of(i);
    int h = static_cast<int>(std::floor(wrap_angle(std::atan2(q.x - p.x, q.z - p.z) - army_.aim_yaw[i]) / kTwoPi * 12.0f + 12.5f)) % 12;
    if (h == 0) h = 12;
    std::string t = whole(flat_distance(p, q)) + "m " + std::to_string(h) + "h";
    if (q.y - p.y > 2.0f) t += " above";
    if (q.y - p.y < -2.0f) t += " below";
    return t;
}

std::string WarSimulation::Impl::tc_thinker_describes(Thinker& t, const ThinkerSight& k) {
    const uint32_t i = t.who, e = k.who;
    const Vec3 me = tc_feet_of(i);
    std::string r = (k.foe ? "T" : "M") + std::to_string(k.number);
    if (k.was != 0u) r += " (was M" + std::to_string(k.was) + ", a spy)";
    const bool person = seat_of(e) != nullptr, thinker = tc_thinker(e) != nullptr;
    if (!k.foe && tc_team_of(e) == t.card.team) {
        if (person || thinker) r += " \"" + tc_name_of(e) + "\"" + (person ? " human" : " AI");
        if (tc_spy(e) != nullptr) r += " spy";
        else if (tc_is_guest(e)) r += " spy's comrade";
    } else if (person && k.foe && flat_distance(me, k.at) < 30.0f) {
        r += " \"" + tc_name_of(e) + "\" human";
    }
    r += " " + tc_thinker_where(i, k.at);
    if (k.place != map_words_.At(nav_, me)) r += " (" + map_words_.Code(k.place) + ")";
    if (k.pace > 0.5f) {
        const float way = e == me_ ? std::atan2(player_.vel.x, player_.vel.z) : std::atan2(army_.vel_x[e], army_.vel_z[e]);
        int h = static_cast<int>(std::floor(wrap_angle(way - army_.aim_yaw[i]) / kTwoPi * 12.0f + 12.5f)) % 12;
        r += (k.pace > 3.0f ? " runs to " : " walks to ") + std::to_string(h == 0 ? 12 : h) + "h";
    } else {
        const uint32_t stance = tc_stance_of(e);
        r += (stance == 2u ? " lies " : (stance == 1u ? " kneels " : " stands ")) + whole(k.still) + "s";
    }
    if (!k.foe) return r;
    const float look = std::fabs(wrap_angle(std::atan2(me.x - k.at.x, me.z - k.at.z) - k.yaw));
    r += look < 0.6f ? ", faces you" : (look > 2.0f ? ", back to you" : ", side on");
    if (e < bots() && army_.own_sight_age[e] < 1.5f) r += ", fighting";
    if (tc_[i].checked_by == e) r += ", COMES TO CHECK YOU";
    const float d = flat_distance(k.at, me);
    if (tc_[i].carries != TcCarries::Knife || d > 22.0f || std::fabs(k.at.y - me.y) > 2.5f) return r;
    if (tc_spy(i) != nullptr) {
        const TcOdds o = tc_odds(i, e, d / 4.2f + rules_->melee.kill_delay_s);
        r += ", odds " + whole(100.0f * o.unseen);
        if (o.coming > 0u) r += " coming " + std::to_string(o.coming);
    }
    return r + ", eyes " + std::to_string(tc_thinker_witnesses(t, e));
}

// Whom they see: those that matter most in a line of their own, the others by place; and where others were a moment ago
std::string WarSimulation::Impl::tc_thinker_people(Thinker& t) {
    const uint32_t i = t.who;
    const Vec3 me = tc_feet_of(i);
    const float now = match_.time_s;
    std::vector<std::pair<float, const ThinkerSight*>> foes, mates;
    std::map<uint32_t, uint32_t> more, map;
    struct Before { uint32_t n = 0u; float when = -1e6f; };
    std::map<uint32_t, Before> before;
    for (const ThinkerSight& k : t.seen) {
        const float d = flat_distance(k.at, me) + 2.0f * std::fabs(k.at.y - me.y);
        const bool friendly = tc_team_of(k.who) == t.card.team;
        if (k.now && k.foe) foes.push_back({ d, &k });
        else if (k.now && (d < 12.0f || (friendly && (seat_of(k.who) != nullptr || tc_thinker(k.who) != nullptr || tc_company(k.who) != nullptr)))) mates.push_back({ d, &k });
        else if (k.foe && !k.now && now - k.when < kThinkerRecalls && k.place != MapWords::kNowhere) {
            Before& b = before[k.place];
            ++b.n;
            b.when = std::max(b.when, k.when);
        }
    }
    const auto closer = [](const auto& a, const auto& b) { return a.first < b.first; };
    std::sort(foes.begin(), foes.end(), closer);
    std::sort(mates.begin(), mates.end(), closer);
    std::string text;
    for (size_t k = 0u; k < foes.size(); ++k) {
        if (k < 6u || foes[k].second->who == t.prey) text += tc_thinker_describes(t, *foes[k].second) + "\n";
        else ++more[foes[k].second->place];
    }
    for (size_t k = 0u; k < std::min<size_t>(mates.size(), 4u); ++k) text += tc_thinker_describes(t, *mates[k].second) + "\n";
    const auto far_off = [&](uint32_t place) { return flat_distance(map_words_.Places()[place].at, me); };
    const auto list = [&](const char* name, const std::map<uint32_t, uint32_t>& of) { // the closest eight places
        std::vector<std::pair<float, uint32_t>> all;
        for (const auto& [place, n] : of) if (place != MapWords::kNowhere) all.push_back({ far_off(place), place });
        if (all.empty()) return;
        std::sort(all.begin(), all.end());
        text += name;
        for (size_t k = 0u; k < std::min<size_t>(all.size(), 8u); ++k) text += " " + std::to_string(of.at(all[k].second)) + " at " + map_words_.Code(all[k].second) + ",";
        text.back() = '\n';
    };
    list("more:", more);
    if (!before.empty()) { // the last six
        std::vector<std::pair<float, uint32_t>> all;
        for (const auto& [place, b] : before) all.push_back({ now - b.when, place });
        std::sort(all.begin(), all.end());
        text += "before:";
        for (size_t k = 0u; k < std::min<size_t>(all.size(), 6u); ++k) text += " " + std::to_string(before[all[k].second].n) + " at " + map_words_.Code(all[k].second) + " " + whole(all[k].first) + "s ago,";
        text.back() = '\n';
    }
    // What everybody has on their map: whom somebody has spotted
    const std::vector<float>& marked = t.card.team == 1u ? army_.spotted_by_t1_timer : army_.spotted_by_t2_timer;
    for (uint32_t e = 0u; e < army_.active_count && sides() == 2u; ++e) {
        if (army_.alive[e] == 0u || army_.team[e] == t.card.team || marked[e] <= 0.0f || tc_disguised(e) || flat_distance(tc_feet_of(e), me) > 100.0f) continue;
        ++map[map_words_.At(nav_, tc_feet_of(e))];
    }
    list("spotted:", map);
    return text + tc_thinker_wheels(i);
}

// Vehicles in view that somebody sits in, the three closest ones: "vehicles: their T-90A 45m 1h at B, our LAV-25 10m 6h at A"
std::string WarSimulation::Impl::tc_thinker_wheels(uint32_t i) const {
    const Vec3 eye = tc_feet_of(i) + Vec3{ 0.0f, kTcEyeAt[tc_stance_of(i)], 0.0f };
    const float yaw = army_.aim_yaw[i], far_m = dark_ ? kThinkerSees : kThinkerSeesWheels;
    std::vector<std::pair<float, uint32_t>> all;
    for (uint32_t vi = 0u; vi < wheels_.size(); ++vi) {
        if (vehicles_[vi].is_wreck || vehicles_[vi].hp <= 0.0f || tc_wheel_crew(vi) == 0u) continue;
        const Vec3 at = wheels_[vi].box.at;
        const float dx = at.x - eye.x, dz = at.z - eye.z, d = std::hypot(dx, dz);
        if (d > far_m || (d > 8.0f && std::sin(yaw) * dx + std::cos(yaw) * dz < kThinkerCone * d) || !can_see(eye, at)) continue;
        all.push_back({ d, vi });
    }
    std::sort(all.begin(), all.end());
    std::string r;
    for (size_t k = 0u; k < std::min<size_t>(all.size(), 3u); ++k) {
        const uint32_t vi = all[k].second;
        r += (r.empty() ? "vehicles: " : ", ") + std::string(tc_wheel_side(vi) == army_.team[i] ? "our " : "their ") + tc_wheel_name(wheels_[vi].no) + " " + tc_thinker_where(i, vehicles_[vi].pos) + " at " +
             map_words_.Code(map_words_.At(nav_, vehicles_[vi].pos));
    }
    return r.empty() ? r : r + "\n";
}

std::string WarSimulation::Impl::tc_thinker_score(bool with_flags) const {
    std::string t = "US " + std::to_string(team1_tickets_) + " RU " + std::to_string(team2_tickets_);
    if (IsDeathmatchMode(match_config_.mode)) t = "US " + std::to_string(match_.kills[0]) + " RU " + std::to_string(match_.kills[1]) + " kills";
    std::string flags;
    for (size_t c = 0u; c < std::min(cps_.size(), cp_words_.size()) && with_flags; ++c) {
        const RuntimeControlPoint& cp = cps_[c];
        if (cp.def.unable_to_change_team || cp_words_[c].empty()) continue;
        flags += (flags.empty() ? "  " : ", ") + cp_words_[c] + (cp.owner_team == 0 ? " free" : (cp.owner_team == 1 ? " US" : " RU"));
        if (cp.owner_team != 0 && std::fabs(cp.capture_progress) < 0.95f) flags += " falling";
    }
    return t + flags;
}

// What a person would know about themselves
// What there is in the kit of somebody besides guns and grenades
std::string WarSimulation::Impl::tc_thinker_carries(uint32_t i) const {
    const auto called = [](uint8_t id) -> std::string {
        switch (static_cast<KitGadgetId>(id)) {
        case KitGadgetId::MedkitBag: return "medkit";
        case KitGadgetId::Defibrillator: return "paddles";
        case KitGadgetId::AmmoBox: return "ammo";
        case KitGadgetId::Claymore: return "claymore";
        case KitGadgetId::AtLauncher: return "rockets";
        case KitGadgetId::RepairTorch: return "repair torch";
        case KitGadgetId::TugsSensor: return "sensor";
        case KitGadgetId::RadioBeacon: return "beacon";
        case KitGadgetId::M320Smoke: return "smoke";
        default: return "a gadget";
        }
    };
    return called(army_.gear[i].gadget1) + ", " + called(army_.gear[i].gadget2);
}

// The specializations the others in their squad have, a bit for each. planned: and those that AI players among them come back with, or have been offered
uint32_t WarSimulation::Impl::tc_squad_specs(uint32_t i, bool planned) const {
    std::array<uint32_t, 4> who{};
    const uint32_t n = i < bots() ? tc_members(tc_squad_of(i), who) : 0u;
    uint32_t bits = 0u;
    for (uint32_t k = 0u; k < n; ++k) {
        if (who[k] == i) continue;
        bits |= 1u << (tc_spec_of(who[k]) & 7u);
        if (const Thinker* const o = planned ? tc_thinker(who[k]) : nullptr) bits |= 1u << o->spec | 1u << o->spec_offer;
    }
    return bits & ~1u;
}

// What they come in with: something nobody else in the squad has, unless they have been asked for a certain one. They always take the squad version. So everybody
// in it has as many different bonuses as there are AI players, and their own on top
uint8_t WarSimulation::Impl::tc_thinker_spec(const Thinker& t, uint32_t other_than) const {
    static constexpr uint8_t kLikes[][7] = { // by KitId, what suits it best comes first
        { 3u, 2u, 6u, 7u, 1u, 5u, 4u }, { 5u, 4u, 3u, 6u, 2u, 1u, 7u }, { 4u, 3u, 1u, 6u, 2u, 7u, 5u }, { 6u, 1u, 2u, 3u, 7u, 5u, 4u }, { 3u, 6u, 2u, 1u, 7u, 5u, 4u },
    };
    uint32_t spec = other_than != 0u || (!t.spec_asked && (tc_squad_specs(t.who, false) >> t.spec & 1u) != 0u) ? 0u : t.spec;
    for (const bool planned : { true, false }) { // there are seven of them, and three others with two each at the most
        const uint32_t had = tc_squad_specs(t.who, planned) | 1u << other_than;
        for (const uint8_t s : kLikes[std::min<size_t>(t.kit, std::size(kLikes) - 1u)]) if (spec == 0u && (had >> s & 1u) == 0u) spec = s;
    }
    return static_cast<uint8_t>(spec);
}

// The kit of a soldier nobody has asked for a certain one: what no other AI player in the squad has. Medkits and paddles come first, then ammunition. So
// somebody has them when a comrade writes that they need some
uint8_t WarSimulation::Impl::tc_thinker_kit(const Thinker& t) const {
    const KitId likes[] = { KitId::Medic, KitId::Support, wheels_.empty() ? KitId::Assault : KitId::AntiTank, KitId::Sniper };
    uint32_t had = 0u;
    for (const Thinker& o : thinkers_) if (o.id != t.id && o.who < bots() && tc_thinker_has_gun(o.who) && tc_same_squad(o.who, t.who)) had |= 1u << o.kit;
    for (const KitId k : likes) if ((had >> static_cast<uint32_t>(k) & 1u) == 0u) return static_cast<uint8_t>(k);
    return static_cast<uint8_t>(KitId::Assault);
}

std::string WarSimulation::Impl::tc_thinker_self(Thinker& t) {
    const std::string side = t.card.team == 1u ? "US" : (t.card.team == 2u ? "RU" : "side " + std::to_string(t.card.team));
    if (t.who == kTcNobody) return "you: no body yet (" + side + "), the next that falls is yours\n";
    const uint32_t i = t.who;
    const TcSoldier& b = tc_[i];
    const TcSpy& s = spies_[army_.team[i] == 2u ? 1u : 0u];
    const auto spy_is = [&] {
        const TcSeat* const p = seat_of(s.who);
        std::string r = "\"" + tc_name_of(s.who) + "\" (" + (p ? "human" : (tc_thinker(s.who) ? "AI" : "bot")) + ") at " + map_words_.Code(map_words_.At(nav_, tc_feet_of(s.who)));
        if (!s.covered) r += ", found out";
        return r + ", " + whole(100.0f * s.through) + "% of them behind, " + std::to_string(std::count(s.guests.begin(), s.guests.end(), kTcNobody)) + " places free";
    };
    std::string next; // what will be different then
    if (const uint8_t has = army_.gear[i].specialization & 7u; tc_thinker_has_gun(i)) {
        if (t.kit != army_.kit_id[i]) next = kThinkerKits[t.kit];
        if (const uint8_t will = tc_thinker_spec(t); will != has) next += (next.empty() ? "spec " : ", spec ") + std::string(kThinkerSpecs[will]);
        if (!next.empty()) next = ", next life " + next;
    }
    if (!t.up) {
        if (b.life == TcLife::Down) return "you: DOWN, a medic could help for another " + whole(b.down_left) + "s" + next + "\n";
        std::string r = "you: on the deploy screen (" + side + "). ";
        if (t.card.job != ThinkerJob::Comrade && t.card.job != ThinkerJob::Spy) {
            r += "Back in " + whole(std::max(0.0f, army_.respawn_timer[i])) + "s with the kit " + kThinkerKits[t.kit] + ", spec " + kThinkerSpecs[tc_thinker_spec(t)];
            if (t.deploy_who != kTcNobody) r += " beside \"" + tc_name_of(t.deploy_who) + "\"";
            else if (t.deploy_at < map_words_.Places().size()) r += " at " + map_words_.Code(t.deploy_at);
            else if (tc_led_by(tc_squad_of(i)) != kTcNobody) r += ", beside your squad leader if that can be (or say: deploy B)";
            return r + "\n";
        }
        if (!tc_has_spies()) return r + "There are no spies in this match (32 soldiers or more, conquest, rush or team deathmatch)\n";
        if (t.card.job == ThinkerJob::Spy) return r + (s.who == kTcNobody ? "You set out in a moment\n" : "Spy now: " + spy_is() + ". You are next when they fall\n");
        if (s.who == kTcNobody) return r + "No spy at the moment, the next one sets out soon\n";
        return r + "Spy: " + spy_is() + ". You join " + (t.join_behind > 0.0f ? "when " + whole(100.0f * t.join_behind) + "% are behind them and nobody looks (\"join: behind 0\" = now)" : "at once") + "\n";
    }
    std::string r = "you: ";
    const TcSpy* const role = tc_stabber(i);
    if (role != nullptr && role->covered) r += "disguised";
    else if (role != nullptr) r += tc_spy(i) == nullptr && !guests_recover_ ? "FOUND OUT, for the rest of this life" : "FOUND OUT, unseen for " + whole(role->unseen_s) + " of " + whole(kCoverBack) + "s";
    else r += army_.crouched[i] ? "crouched" : (army_.prone[i] ? "prone" : "standing");
    if (role != nullptr && role->covered && role->open_s > 0.0f) r += " but they may wonder for " + whole(role->open_s) + "s";
    r += ", " + whole(army_.health[i]) + "hp, ";
    if (b.carries == TcCarries::Knife) r += "knife";
    else r += tc_arm_name({ TcArmKind::Gun, army_.gear[i].gun, 0u }) + " " + whole(army_.ammo_clip[i]) + "+" + std::to_string(b.reserve);
    if (tc_thinker_has_gun(i) && role == nullptr) r += ", grenades " + std::to_string(army_.grenades_left[i]) + ", smoke " + std::to_string(tc_has_smoke(i) ? b.gadget_left[0] : 0u);
    if (tc_thinker_has_gun(i) && role == nullptr) r += std::string(", kit ") + kThinkerKits[std::min<size_t>(army_.kit_id[i], std::size(kThinkerKits) - 1u)] + " (" + tc_thinker_carries(i) + "), spec " + kThinkerSpecs[army_.gear[i].specialization & 7u] + next;
    if (army_.gear[i].gadget2 == static_cast<uint8_t>(KitGadgetId::Claymore)) r += ", claymores: " + std::to_string(b.gadget_left[1]) + " left " + std::to_string(tc_things_of(i, KitGadgetId::Claymore)) + " laid";
    if (tc_spy(i) != nullptr) r += std::string(", beacon ") + (role->beacon != 0u ? "down" : (role->beacon_left ? "ready" : "gone")) + ", " + std::to_string(role->guests.size() - static_cast<size_t>(std::count(role->guests.begin(), role->guests.end(), kTcNobody))) + " with you";
    const uint32_t here = map_words_.At(nav_, tc_feet_of(i));
    r += ", at " + map_words_.Code(here);
    if (here < map_words_.Places().size()) r += " (" + map_words_.Places()[here].kind + ")";
    if (role != nullptr) r += ", " + whole(100.0f * role->through) + "% of them behind you";
    if (dark_ && tc_dark_at(tc_feet_of(i))) r += ", dark";
    r += "\n";
    std::string dark;
    for (size_t k = 0u; k < power_.size(); ++k) if (power_[k].off) dark += (dark.empty() ? "" : ", ") + level_power_.sections[k].name;
    if (!dark.empty()) r += "lights out: " + dark + "\n";
    if (here < map_words_.Places().size()) r += "ways: " + map_words_.Ways(here) + "\n";
    const ThinkerSight* const seen = s.who != kTcNobody ? tc_thinker_knows(t, s.who) : nullptr;
    if (t.card.job == ThinkerJob::Comrade && tc_is_guest(i) && s.who != kTcNobody && (seen == nullptr || !seen->now)) r += "spy " + tc_thinker_calls(t, s.who) + " " + tc_thinker_where(i, tc_feet_of(s.who)) + " at " + map_words_.Code(map_words_.At(nav_, tc_feet_of(s.who))) + (s.covered ? "" : ", found out") + "\n";
    return r;
}

// Everything they need to decide what to do next. What has happened comes first
// `names`: with what people are called and what they write. Not every head has to know that
void WarSimulation::Impl::tc_thinker_has_looked(Thinker& t) {
    t.news.clear();
    t.woken = false;
    t.slept_s = 0.0f;
    ++t.looks;
}

std::string WarSimulation::Impl::tc_thinker_look(Thinker& t, bool everything) {
    const int now = static_cast<int>(match_.time_s);
    char clock[24];
    std::snprintf(clock, sizeof(clock), "#%u %d:%02d", t.looks + 1u, now / 60, now % 60);
    std::string r = clock;
    for (size_t k = 0u; k < t.news.size(); ++k) r += (k == 0u ? " " : "; ") + t.news[k].text;
    tc_thinker_has_looked(t);
    r += "\n" + tc_thinker_score(t.card.job != ThinkerJob::Commander) + "\n";
    if (round_over_) r += "The round is over, " + std::string(winner_team_ == 0 ? "a draw" : (winner_team_ == static_cast<int32_t>(t.card.team) ? "we have won" : "they have won")) + "\n";
    if (t.card.job == ThinkerJob::Commander) {
        r += tc_commander_look(t);
        if (everything && !t.note.empty()) r += "your note: " + t.note + "\n";
        if (everything) r += "in this round: flags taken on your orders: " + std::to_string(t.taken) + "\n";
        return r;
    }
    r += tc_thinker_self(t);
    const bool gun = t.who < bots() && tc_thinker_has_gun(t.who);
    if (gun) r += tc_thinker_squad(t);
    if (t.up) {
        if (gun && army_.squad_ordered[t.who] != 0u) {
            r += "doing: what the leader of your squad has ordered\n";
        } else if (gun && t.at >= t.wishes.size()) {
            r += t.rests_s > 0.0f ? "doing: you stay here for another " + whole(t.rests_s) + "s, tell me what to do\n" : "doing: nothing of your own, you fight along (" + std::string(minds_[t.who].goal >= 0 && !IsDeathmatchMode(match_config_.mode) ? "at " + tc_goal_name(minds_[t.who].goal) : std::string("wherever it is loud")) + ")\n";
        } else if (t.at < t.wishes.size()) {
            r += "doing: " + WishText(t.wishes[t.at]);
            if (t.slips_s > 0.0f) r += " (keeping out of sight first)";
            for (size_t k = t.at + 1u; k < std::min(t.wishes.size(), t.at + 3u); ++k) r += std::string(k == t.at + 1u ? "  next: " : ", ") + (t.wishes[k].when == 2u ? "else " : "") + WishText(t.wishes[k]);
            r += "\n";
        } else {
            r += "doing: nothing, tell me what to do\n";
        }
        r += tc_thinker_people(t);
    } else if (!t.wishes.empty()) {
        r += "when in:";
        for (size_t k = 0u; k < t.wishes.size(); ++k) r += (k == 0u ? " " : (t.wishes[k].when == 2u ? ", else " : ", then ")) + WishText(t.wishes[k]);
        r += "\n";
    }
    if (everything) {
        if (!t.note.empty()) r += "your note: " + t.note + "\n";
        r += "in this round: " + std::to_string(army_.kills[std::min(t.who, army_.capacity - 1u)] * (t.who != kTcNobody ? 1u : 0u)) + " kills";
        if (!gun) r += " (" + std::to_string(t.stabs) + " with the knife, " + std::to_string(t.claymores) + " by claymore)";
        r += ", down " + std::to_string(t.falls) + " times" + (gun ? std::string{} : ", found out " + std::to_string(t.found) + " times") + "\n";
    }
    return r;
}

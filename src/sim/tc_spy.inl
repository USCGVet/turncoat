// The spy. One soldier of each side may go about in the other side's uniform, under a name from over there and with nothing but
// a knife. The others take them for one of theirs, and nobody has a reason to wonder until they use the knife or a comrade turns
// up next to them. For a while after that somebody may notice; then everybody knows, until they have been out of sight long
// enough. TC has nothing like it: every number in here is our own.

namespace {

constexpr float kNoticeFrom = 16.0f; // m: from further away nobody sees that they carry no gun
constexpr float kNoticeRate = 0.06f; // per second: how likely somebody average who looks right at them is to see it
constexpr float kWitness = 32.0f;    // m: a stabbing is seen from as far as that
constexpr float kCoverBack = 10.0f;  // s out of everybody's sight until the disguise works again
constexpr float kNextSpy = 25.0f;    // s until a side sends the next one, or up to 20 more
constexpr float kLookEvery = 0.2f;   // s
constexpr float kHostFrom = 0.5f;    // with such a share of the others behind them a bot looks for a quiet corner and waits for comrades
constexpr float kChecksFrom = 20.0f; // m: from further away nobody sees what somebody has in their hands
constexpr float kChecksFor = 14.0f;  // s somebody runs after them at most
constexpr float kNextCheck = 20.0f;  // s until the next one may go after the same person,
constexpr float kNextOfOurs = 60.0f; // and after one of their own who has passed
constexpr float kTreadFades = 45.0f; // s: for how long it counts that somebody has run past a place

} // namespace

bool WarSimulation::Impl::tc_has_spies() const {
    const GameMode m = match_config_.mode;
    return spies_on_ && tc_match() && tc_size() >= 32u && (IsConquestMode(m) || m == GameMode::Rush || m == GameMode::TeamDeathmatch);
}

// Whether soldier `e` has that spot in front of their eyes: no further than `within`, no further aside than `cone` (a cosine),
// and nothing in between.
bool WarSimulation::Impl::tc_faces(uint32_t e, const Vec3& at, float within, float cone) const {
    const Vec3 p = tc_feet_of(e);
    const float dx = at.x - p.x, dz = at.z - p.z, d2 = dx * dx + dz * dz;
    if (d2 > within * within || std::fabs(at.y - p.y) > 5.0f) return false;
    if (dark_ && tc_dark_at(at)) {
        const float sees = tc_has_lamp_on(e) ? 18.0f : 4.5f * tc_night_eyes(e);
        if (d2 > sees * sees) return false;
    }
    const float yaw = e == me_ ? player_.yaw : army_.aim_yaw[e];
    if (d2 > 0.25f && std::sin(yaw) * dx + std::cos(yaw) * dz < cone * std::sqrt(d2)) return false;
    return can_see(p + Vec3{ 0.0f, kTcEyeAt[tc_stance_of(e)], 0.0f }, at + Vec3{ 0.0f, 1.2f, 0.0f });
}

// How many of that side would see it if something happened to `but` on that spot
float WarSimulation::Impl::tc_eyes_on(const Vec3& at, uint8_t team, uint32_t but) const {
    float eyes = 0.0f;
    for (uint32_t k = 0u; k <= army_.active_count; ++k) {
        const uint32_t e = tc_nth(k);
        if (e == but || !tc_is_up(e) || tc_team_of(e) != team || tc_disguised(e) || (e < army_.active_count && army_.in_vehicle_cabin[e] != 0u)) continue;
        const float d = flat_distance(tc_feet_of(e), at);
        if (d < 24.0f && tc_faces(e, at, 24.0f, 0.3f)) eyes += 1.0f;
        else if (d < 9.0f && tc_faces(e, at, 9.0f, -1.1f)) eyes += 0.35f; // would hear it and turn round
    }
    return eyes;
}

// A new round: nobody is out there any more
void WarSimulation::Impl::tc_recall_spies() {
    spies_ = {};
    gang_ = {};
    for (TcSoldier& s : tc_) {
        s.masked = s.strikes = s.mistaken = false;
        s.heads_for = s.checks = s.checked_by = kTcNobody;
    }
    checkers_.clear();
    mistaken_.clear();
    knows_.clear();
    for (auto& l : lanes_) l.clear();
    for (auto& b : busy_) b.clear();
    for (auto& t : trod_) t.clear();
}

// Soldier i is about to deploy: perhaps as the spy of their side.
void WarSimulation::Impl::tc_send_spy(uint32_t i, uint64_t& rng) {
    const uint8_t team = squads_[i / 8u].team;
    TcSpy& s = spies_[team == 2u ? 1u : 0u];
    if (s.who == i) tc_spy_is_gone(s);
    if (s.who != kTcNobody || s.next_s > 0.0f || !tc_has_spies() || tc_people_in(i & ~3u) > 0u || i >= minds_.size()) return;
    if (tc_waits_for_spy(team, 2u)) return; // somebody waits for that place
    // Somebody who keeps their eyes open and does not mind being alone. With a person waiting to join them the next one will do
    const float wits = tc_[i].talent.wits;
    if (!tc_waits_for_spy(team, 1u) && next_f01(rng) >= wits * wits * (tc_alone(i) ? 1.0f : 0.5f)) return;
    tc_dress_up(s, i, rng);
}

void WarSimulation::Impl::tc_dress_up(TcSpy& s, uint32_t who, uint64_t& rng) {
    s = TcSpy{};
    s.who = who;
    s.covered = true;
    tc_borrow_name(s, rng);
}

// The name of somebody of the other side
void WarSimulation::Impl::tc_borrow_name(TcSpy& s, uint64_t& rng) {
    const uint32_t n = bots();
    const uint8_t team = &s == &spies_[1] ? 2u : 1u;
    s.as = kTcNobody;
    for (uint32_t k = 0u; k < 16u && s.as == kTcNobody && n > 0u; ++k) {
        const uint32_t e = static_cast<uint32_t>(next_u64(rng) % n);
        if (squads_[e / 8u].team != team && tc_people_in(e & ~3u) == 0u) s.as = e;
    }
}

void WarSimulation::Impl::tc_spy_is_gone(TcSpy& s) {
    if (s.beacon != 0u) for (TcThing& t : tc_things_) if (t.id == s.beacon) t.health = 0.0f; // goes with them
    s = TcSpy{};
    s.next_s = kNextSpy + 20.0f * next_f01(main_rng_);
}

// Somebody else gets the place; who had it goes on like one of the comrades
void WarSimulation::Impl::tc_spy_steps_back(TcSpy& s) {
    for (TcSpy& g : gang_) if (g.who == kTcNobody) {
        g = s;
        g.guests = TcSpy{}.guests;
        g.beacon = 0u;
        break;
    }
    tc_spy_is_gone(s);
}

void WarSimulation::Impl::tc_leaves_spy(uint32_t who) {
    for (TcSpy& s : spies_) for (uint32_t& g : s.guests) if (g == who) g = kTcNobody;
    for (TcSpy& g : gang_) if (g.who == who) g = TcSpy{};
}

const TcThing* WarSimulation::Impl::tc_spy_beacon(const TcSpy& s) const {
    if (s.beacon != 0u) for (const TcThing& t : tc_things_) if (t.id == s.beacon && t.health > 0.0f) return &t;
    return nullptr;
}

// Soldier e wonders whose beacon that is. One of their own takes no harm from being shot at, which one sees soon enough
void WarSimulation::Impl::tc_doubt(uint32_t e, const TcThing& t) {
    TcSoldier& b = tc_[e];
    if (b.doubts_s > 0.0f || b.doubted == t.id || b.masked || b.scene >= 0) return;
    b.doubts = t.pos + t.normal * 0.2f;
    b.doubts_s = t.fake ? 3.0f : 1.5f;
    b.doubted = t.id;
    b.pause = std::max(b.pause, b.doubts_s);
}

// The spy's radio beacon looks like one of the others' own, and comrades can drop in there as long as the spy lives. All the others
// can do is try: whoever comes past any beacon may put a few shots into it
void WarSimulation::Impl::tc_spy_beacons(float dt) {
    constexpr float kDoubts = 0.02f; // per s
    for (TcSpy& s : spies_) {
        const TcThing* const t = s.who == kTcNobody ? nullptr : tc_spy_beacon(s);
        s.beacon_quiet = spy_guests_ && t != nullptr && t->resting && tc_eyes_on(t->pos, t->team == 1u ? 2u : 1u, kTcNobody) < (guests_masked_ ? 2.5f : 0.8f);
        if (t == nullptr) s.beacon = 0u;
    }
    if (!spy_beacons_) return;
    for (const TcThing& t : tc_things_) {
        if (t.kind != KitGadgetId::RadioBeacon || !t.resting || t.health <= 0.0f) continue;
        const uint8_t looks = t.fake ? static_cast<uint8_t>(3u - t.team) : t.team; // whose it seems to be
        for (uint32_t e = 0u; e < bots(); ++e) {
            if (army_.alive[e] == 0u || army_.team[e] != looks || e == t.owner || army_.in_vehicle_cabin[e] != 0u || (!t.fake && tc_same_squad(e, t.owner))) continue;
            const Vec3 p = tc_feet_of(e);
            if (flat_distance(p, t.pos) > 11.0f || std::fabs(p.y - t.pos.y) > 3.0f) continue;
            if (tc_[e].doubted == t.id || tc_[e].since_hurt < 4.0f || army_.suppression[e] > 0.1f || army_.own_sight_age[e] < 3.0f) continue;
            if (next_f01(army_.rng_state[e]) < kDoubts * dt * (0.3f + 1.4f * tc_[e].talent.wits) && tc_faces(e, t.pos, 11.0f, 0.4f)) tc_doubt(e, t);
        }
    }
}

// The clothes and what is in the pockets, whenever somebody appears
void WarSimulation::Impl::tc_dress(uint32_t who) {
    TcSoldier& b = tc_of(who);
    const bool spy = tc_spy(who) != nullptr, guest = !spy && tc_is_guest(who);
    b.carries = spy ? TcCarries::Knife : (guest ? guests_carry_ : TcCarries::All);
    b.masked = spy || (guest && guests_masked_);
    b.uniform = b.masked ? static_cast<uint8_t>(3u - tc_team_of(who)) : uint8_t{ 0u };
    b.life_no = ++lives_;
}

// The player has deployed: as the spy of their side, next to one, or like everybody else
void WarSimulation::Impl::tc_player_changes(bool spy) {
    if (spy) {
        TcSpy& s = spies_[tc_team_of(me_) == 2u ? 1u : 0u];
        if (s.who < bots()) tc_spy_steps_back(s);
        tc_dress_up(s, me_, main_rng_);
    }
    tc_dress(me_);
    TcPlayerState& p = player_.tc;
    p.carries = tc_of(me_).carries;
    p.spy = spy;
    if (p.carries == TcCarries::All) return;
    if (!spy && p.carries == TcCarries::Knife && guest_mines_ > 0u) { // of all classes the gunners have claymores
        player_.kit = KitId::Support;
        player_.weapon_idx = static_cast<int>(KitId::Support);
        player_.loadout.for_kit(KitId::Support).gadget2 = KitGadgetId::Claymore;
        sync_player_kit_gadgets(player_, true);
        player_.gadget2_ammo = guest_mines_;
    }
    player_.active_slot = p.carries == TcCarries::Knife ? KitEquipSlot::Knife : KitEquipSlot::Sidearm;
    player_.grenades = player_.max_grenades = 0u;
}

// What the player reads over somebody's head
std::string WarSimulation::Impl::tc_shown_name(uint32_t who) const {
    if (who >= army_.active_count || !tc_passes_for_ours(who)) return tc_name_of(who);
    if (const TcSpy* const s = tc_spy(who); s != nullptr && s->as < army_.active_count) return tc_name_of(s->as);
    for (uint32_t k = 0u; k < 64u; ++k) {
        const uint32_t e = (who * 2654435761u + k * 97u) % std::max(1u, bots());
        if (army_.team[e] != army_.team[who] && (e & ~3u) != my_first_) return tc_name_of(e);
    }
    return tc_name_of(who);
}

// Soldier i is dead, looks at the map, and there is the spy among the others. One can join them there, or come out of their beacon,
// at any time as long as there is a place. A bot has the sense to do so while hardly anybody looks, and when the spy has got somewhere.
// Their own squad comes at once, others change over to them.
bool WarSimulation::Impl::tc_joins_spy(uint32_t i, uint64_t& rng, Vec3& out, uint32_t& out_node, float& out_yaw) {
    const uint8_t team = squads_[i / 8u].team;
    TcSpy& s = spies_[team == 2u ? 1u : 0u];
    if (!spy_guests_ || (!s.quiet && !s.beacon_quiet) || s.who == kTcNobody || s.who == i) return false;
    if (!thinkers_.empty()) if (const Thinker* const t = tc_thinker(s.who); t != nullptr && t->picky && s.does != TcSpyDoes::Hosts && !s.beacon_quiet) return false;
    const TcSeat* const person = seat_of(s.who);
    const bool with_them = person && tc_same_squad(i, s.who);
    if (person ? !with_them && person->my_first_ != kTcNobody : tc_people_in(i & ~3u) > 0u) return false; // a person's squad and theirs only
    const bool own = person ? with_them : (i & ~3u) == (s.who & ~3u);
    const float worth = s.beacon_quiet ? 1.0f : saturate((s.through - 0.1f) * 4.0f); // back home they need not look like the others
    if (next_f01(rng) >= (own ? 0.95f : 0.15f + 0.6f * tc_nerve(i)) * worth) return false;
    const auto room = std::count(s.guests.begin(), s.guests.end(), kTcNobody);
    if (room <= (tc_waits_for_spy(team, 1u) ? 1 : 0)) return false; // the last place is for a person who is waiting for it
    const TcThing* const beacon = s.beacon_quiet ? tc_spy_beacon(s) : nullptr;
    if (beacon != nullptr && tc_step_aside(beacon->pos, rng, out, out_node)) { // does not draw anybody's eyes to the spy
        out_yaw = beacon->yaw;
        tc_comes_in(i, s, true);
        return true;
    }
    if (!s.quiet || !tc_beside(s.who, rng, out, out_node, out_yaw)) return false;
    tc_comes_in(i, s, false);
    return true;
}

// ... and somebody joins them. If anybody saw that, people may wonder from now on
void WarSimulation::Impl::tc_comes_in(uint32_t who, TcSpy& s, bool by_beacon) {
    for (uint32_t& g : s.guests) if (g == kTcNobody) { g = who; break; }
    if (guests_carry_ == TcCarries::Knife) {
        for (TcSpy& g : gang_) if (g.who == kTcNobody) {
            g = TcSpy{};
            g.who = who;
            g.covered = guests_masked_;
            g.through = s.through;
            break;
        }
    }
    if (const TcThing* const t = by_beacon ? tc_spy_beacon(s) : nullptr; t != nullptr) { // somebody has come out of it, just like that
        for (uint32_t e = 0u; e < bots(); ++e) {
            if (army_.alive[e] != 0u && army_.team[e] != t->team && !tc_disguised(e) && next_f01(army_.rng_state[e]) < 0.5f * tc_[e].talent.wits && tc_faces(e, t->pos, 24.0f, 0.3f)) tc_doubt(e, *t);
        }
        s.gather_s = 8.0f;
        tc_score(s.who, TcScore::SquadSpawn);
        if (TcTurn turn(*this, s.who); turn.person) tc_count(TcStat::SquadSpawnOn, TcAwards::At(rules_->awards.placed, static_cast<size_t>(t->kind)));
        return;
    }
    if (tc_eyes_on(tc_feet_of(s.who), tc_team_of(s.who) == 1u ? 2u : 1u, kTcNobody) >= 1.0f) tc_shows_colours(s.who);
    tc_tell(s.who, ThinkerWords::kSpy, [&](Thinker& t) { return tc_thinker_calls(t, who) + " has joined you"; });
    if (s.who < bots() && tc_thinker(s.who) == nullptr && s.does != TcSpyDoes::Hosts && s.through >= kHostFrom) { // aside with them, and wait for the others
        s.does = TcSpyDoes::Hosts;
        s.left_s = 9.0f;
        s.host_in_s = 45.0f;
        s.road_n = 0u;
        s.node = tc_hideout(s, true);
    }
    tc_who_saw_it(s.who, who, TcBlown::Joined);
    tc_score(s.who, TcScore::SquadSpawn);
}

// One of them has noticed, and tells everybody.
void WarSimulation::Impl::tc_blow_cover(uint32_t spy, uint32_t by, TcBlown why) {
    TcSpy* const s = tc_role(spy);
    if (s == nullptr || !s->covered || (s->open_s <= 0.0f && why != TcBlown::Tested)) return;
    s->covered = false;
    tc_of(spy).masked = false;
    s->why = why;
    s->by = by;
    s->unseen_s = 0.0f;
    s->think_s = 0.0f;
    tc_tell(spy, ThinkerWords::kFoundOut, [&](Thinker& t) {
        ++t.found;
        t.pressed = false;
        return "FOUND OUT by " + tc_thinker_calls(t, by) + " (" + kTcBlownText[static_cast<size_t>(why)] + ")";
    });
    const TcTurn turn(*this, spy);
    if (turn.person && why == TcBlown::Tested && by < bots()) tc_jeer(spy, by, true);
    const float shows = rules_->soldier.spot_active_s;
    if (turn.person) player_spotted_timer_ = std::max(player_spotted_timer_, shows);
    if (spy >= army_.active_count) {
        // whoever sits at home has no place in the army
    } else if (army_.team[spy] == 1u) {
        army_.spotted_by_t2_timer[spy] = std::max(army_.spotted_by_t2_timer[spy], shows);
        army_.spotted_age_t2[spy] = 0.0f;
    } else {
        army_.spotted_by_t1_timer[spy] = std::max(army_.spotted_by_t1_timer[spy], shows);
        army_.spotted_age_t1[spy] = 0.0f;
    }
    if (by < bots()) {
        const Vec3 at = tc_feet_of(spy);
        army_.heard_threat_x[by] = at.x;
        army_.heard_threat_z[by] = at.z;
        army_.heard_threat_age[by] = 0.0f;
    }
}

// Every tick, for a spy and for whoever has joined them: do the others still take them for one of theirs?
void WarSimulation::Impl::tc_keeps_cover(TcSpy& s, float dt) {
    const uint32_t i = s.who, n = bots();
    TcSoldier& b = tc_of(i);
    s.on_s += dt;
    s.open_s = std::max(0.0f, s.open_s - dt);
    if (s.covered) {
        if ((s.look_s -= dt) <= 0.0f) {
            s.look_s = kLookEvery;
            if (b.scene < 0) tc_look_twice(s, kLookEvery);
        }
        return;
    }
    bool seen = false;
    for_people([&](const TcSeat& p) { seen = seen || (tc_is_up(p.who) && tc_team_of(p.who) != tc_team_of(i) && tc_faces(p.who, tc_feet_of(i), 80.0f, 0.55f)); });
    for (uint32_t e = 0u; e < n && !seen; ++e) seen = army_.alive[e] != 0u && army_.engaged_enemy[e] == i && army_.own_sight_age[e] < 0.5f;
    s.unseen_s = seen ? 0.0f : s.unseen_s + dt;
    if (s.unseen_s <= kCoverBack || (tc_spy(i) == nullptr && !guests_recover_)) return;
    s.covered = b.masked = true;
    s.open_s = 0.0f;
    s.does = TcSpyDoes::Walks;
    s.left_s = 0.0f;
    if (tc_spy(i) != nullptr) tc_borrow_name(s, main_rng_);
    tc_unspot(i);
}

// `by` has just stabbed `who`, or `who` has just turned up next to them. Was anybody looking?
void WarSimulation::Impl::tc_who_saw_it(uint32_t by, uint32_t who, TcBlown why) {
    if (!tc_disguised(by)) return;
    const Vec3 at = tc_feet_of(by);
    const uint8_t team = tc_team_of(by) == 2u ? 1u : 2u;
    for_people([&](const TcSeat& p) {
        if (p.who != who && tc_disguised(by) && tc_is_up(p.who) && tc_team_of(p.who) == team && tc_faces(p.who, at, 60.0f, 0.55f)) tc_blow_cover(by, p.who, why);
    });
    for (uint32_t e = 0u; e < bots() && tc_disguised(by); ++e) {
        if (e == who || army_.alive[e] == 0u || army_.team[e] != team || army_.in_vehicle_cabin[e] != 0u || e >= minds_.size()) continue;
        const float d = flat_distance(tc_feet_of(e), at);
        if (d > kWitness || !tc_faces(e, at, kWitness, 0.35f)) continue;
        const float busy = army_.own_sight_age[e] < 1.5f ? 0.5f : 1.0f; // there is somebody else to look at
        if (next_f01(army_.rng_state[e]) < busy * (1.0f - 0.4f * d / kWitness) * (1.0f - 0.8f * minds_[e].absorbed * minds_[e].tunnel)) tc_blow_cover(by, e, why);
    }
}

// Does anybody around them wonder, in the next `dt` seconds?
void WarSimulation::Impl::tc_look_twice(const TcSpy& s, float dt) {
    if (s.open_s <= 0.0f) return;
    const uint32_t i = s.who, n = army_.active_count;
    const uint8_t team = tc_team_of(i);
    const Vec3 at = tc_feet_of(i);
    float odd = 1.0f;
    if (tc_stance_of(i) != 0u) odd += 1.5f;                             // creeps about among friends
    if (tc_of(i).sensed[team == 2u ? 0u : 1u] > 0.0f) odd += 3.0f;      // a red dot on the map where a friend stands
    for (uint32_t e = 0u; e < n; ++e) {
        if (army_.alive[e] == 0u || army_.team[e] == team) continue;
        const Vec3 p = tc_feet_of(e);
        const float dx = at.x - p.x, dz = at.z - p.z, d2 = dx * dx + dz * dz;
        if (d2 > 2.6f * 2.6f || std::fabs(p.y - at.y) > 1.2f || std::sin(army_.yaw[e]) * dx + std::cos(army_.yaw[e]) * dz > -0.4f * std::sqrt(d2)) continue;
        odd += 1.5f; // stands right behind somebody
        break;
    }
    for (uint32_t e = 0u; e < bots() && e < minds_.size(); ++e) {
        if (army_.alive[e] == 0u || army_.team[e] == team || army_.in_vehicle_cabin[e] != 0u || tc_[e].scene >= 0) continue;
        const float d = flat_distance(tc_feet_of(e), at);
        if (d > kNoticeFrom || !tc_faces(e, at, kNoticeFrom, 0.5f)) continue;
        const TcMind& m = minds_[e];
        float rate = kNoticeRate * odd * saturate(1.2f - d / kNoticeFrom) * lerp(0.2f, 1.8f, tc_[e].talent.wits) * (1.0f - 0.8f * m.absorbed * m.tunnel);
        if (army_.own_sight_age[e] < 2.0f || army_.suppression[e] > 0.2f) rate *= 0.2f; // has other things to think about
        for (const TcMind::Fell& f : m.fell) if (f.by == i && time_sec_ - f.when < 90.0f) { rate *= 3.0f; break; } // knows that face
        if (next_f01(army_.rng_state[e]) >= 1.0f - std::exp(-rate * dt)) continue;
        tc_blow_cover(i, e, TcBlown::Suspected);
        return;
    }
}

// What are the odds that nobody finds out if `by` knifes `who` in `in_s` seconds? The chances are those of tc_who_saw_it,
// tc_cries_out and tc_look_twice, for where everybody will be by then as they are going now. People turn round, stop and come
// out of doors: the later, the less this is worth.
WarSimulation::Impl::TcOdds WarSimulation::Impl::tc_odds(uint32_t by, uint32_t who, float in_s) const {
    constexpr float kAfter = 10.0f; // s for which it has to stay unnoticed
    TcOdds o;
    const uint8_t team = tc_team_of(who);
    const float ahead = clamp_val(in_s, 0.0f, 4.0f), unsure = saturate(in_s * 0.5f);
    const auto pace = [&](uint32_t e) {
        if (const TcSeat* const p = seat_of(e)) return Vec3{ p->player_.vel.x, 0.0f, p->player_.vel.z };
        return Vec3{ army_.vel_x[e], 0.0f, army_.vel_z[e] };
    };
    const auto later = [&](uint32_t e, const Vec3& v) { // as far as the next wall
        const Vec3 p = tc_feet_of(e);
        if (ahead <= 0.0f || length_sq(v) < 1.0f) return p;
        float t = 1.0f;
        Vec3 n;
        const Vec3 up{ 0.0f, 1.0f, 0.0f }, way = v * ahead;
        return p + way * (collider_.RaycastSegment(p + up, p + way + up, t, n) ? std::max(0.0f, t - 0.05f) : 1.0f);
    };
    const Vec3 at = later(who, pace(who)), now = tc_feet_of(who);
    // What counts is where `by` will be standing then: right next to them, on the side they come from
    const Vec3 mine = tc_feet_of(by), from = tc_of(by).scene >= 0 ? mine : at + normalize(Vec3{ mine.x - at.x, 0.0f, mine.z - at.z }, { 0.0f, 0.0f, 0.0f }) * 0.9f;
    const Vec3 chest = from + Vec3{ 0.0f, 1.2f, 0.0f };
    std::array<float, 6> worst{};
    for (uint32_t k = 0u; k <= army_.active_count; ++k) {
        const uint32_t e = tc_nth(k);
        const TcSeat* const person = seat_of(e);
        const bool me = person != nullptr;
        if (e == who || e == by || !tc_is_up(e) || tc_team_of(e) != team || (!me && (army_.in_vehicle_cabin[e] != 0u || e >= minds_.size())) || tc_of(e).scene >= 0) continue;
        const Vec3 p = tc_feet_of(e), v = pace(e);
        if (flat_distance(p, at) > kWitness + 7.0f * ahead) continue;
        const Vec3 q = later(e, v);
        const float d = flat_distance(q, from);
        if (d > kWitness || std::fabs(q.y - at.y) > 5.0f) continue;
        const bool runs = length_sq(v) > 1.0f;
        if (runs && d < 14.0f && flat_distance(p, now) > 16.0f && o.coming < 255u) ++o.coming;
        if (std::fabs(q.y - at.y) < 3.5f) o.crowd += saturate(1.0f - d * (1.0f / 24.0f));
        if (!can_see(q + Vec3{ 0.0f, kTcEyeAt[tc_stance_of(e)], 0.0f }, chest)) continue;
        const float yaw = runs && ahead > 0.0f ? std::atan2(v.x, v.z) : (me ? person->player_.yaw : army_.aim_yaw[e]);
        const bool faces = d < 0.5f || std::sin(yaw) * (from.x - q.x) + std::cos(yaw) * (from.z - q.z) >= 0.35f * d;
        const float looks = lerp(faces ? 1.0f : 0.0f, runs ? (faces ? 0.75f : 0.15f) : (faces ? 0.65f : 0.30f), unsure); // nobody looks the same way for long
        const float calm = me ? 1.0f : 1.0f - 0.8f * minds_[e].absorbed * minds_[e].tunnel, fight = me ? 99.0f : army_.own_sight_age[e];
        const float sees = std::min(0.98f, looks * (fight < 1.5f ? 0.5f : 1.0f) * (1.0f - 0.4f * d / kWitness) * calm);
        const float hears = d < 11.0f && std::fabs(q.y - at.y) < 3.0f ? 0.5f * (me ? 0.8f : tc_ear(e)) * (1.0f - 0.8f * saturate((d - 6.0f) / 5.0f)) : 0.0f;
        // They wonder about whoever stands there next to a body. Half of the time somebody else is in the way, or they look elsewhere
        float rate = d < kNoticeFrom ? kNoticeRate * saturate(1.2f - d / kNoticeFrom) * lerp(0.2f, 1.8f, tc_of(e).talent.wits) * calm : 0.0f;
        if (fight < 2.0f || (!me && army_.suppression[e] > 0.2f)) rate *= 0.2f;
        const float wonders = rate * kAfter * (faces ? 0.6f : 0.35f);
        o.sees -= std::log(1.0f - sees);
        o.hears -= std::log(1.0f - hears);
        o.wonders += wonders;
        const float finds = 1.0f - (1.0f - sees) * (1.0f - hears) * std::exp(-wonders);
        if (sees > 0.12f) {
            if (o.eyes < 255u) ++o.eyes;
            float f = finds;
            uint32_t w = e;
            for (size_t n = 0u; n < worst.size(); ++n) if (f > worst[n]) {
                std::swap(f, worst[n]);
                std::swap(w, o.watchers[n]);
            }
        } else if (hears > 0.05f && o.ears < 255u) {
            ++o.ears;
        }
    }
    // How much of that comes true, from what became of 1,100 stabs in 40 whole matches (tools/match_recorder.cpp). Even with nobody
    // around one in seven is found out
    o.unseen = std::exp(-(0.156f + 0.70f * std::min(o.sees, 3.0f) + 0.44f * std::min(o.hears, 2.0f) + 0.36f * std::min(o.wonders, 3.0f) + 0.071f * o.crowd + 0.119f * static_cast<float>(o.coming)));
    return o;
}

// Until they have used them in two lives a spy is told what that button does: when they set out, and when they have got near somebody.
void WarSimulation::Impl::tc_hint_goggles(float dt) {
    if (tc_spy(me_) == nullptr || !player_.player_alive) {
        goggles_hints_ = 0u;
        goggles_hint_s_ = 0.0f;
        goggles_used_ = false;
        return;
    }
    if (player_.tc.goggles > 0.5f && !goggles_used_) {
        goggles_used_ = true;
        goggles_known_ = static_cast<uint8_t>(std::min(goggles_known_ + 1, 255));
        if (goggles_tip_ == tooltip_.number) tooltip_.life_sec = std::min(tooltip_.life_sec, tooltip_.age_sec);
    }
    if (goggles_used_ || goggles_known_ >= 2u || goggles_hints_ >= 3u || !tc_is_up(me_) || tc_of(me_).scene >= 0) return;
    goggles_hint_s_ += dt;
    if (goggles_hint_s_ < (goggles_hints_ == 0u ? 3.0f : 15.0f)) return;
    if (goggles_hints_ > 0u) {
        Vec3 eye{}, ahead{};
        tc_looks_from(eye, ahead);
        bool near_one = false;
        for (uint32_t e = 0u; e < army_.active_count && !near_one && tc_disguised(me_); ++e) {
            if (army_.alive[e] == 0u || army_.team[e] == tc_team_of(me_) || army_.in_vehicle_cabin[e] != 0u) continue;
            const Vec3 chest = tc_feet_of(e) + Vec3{ 0.0f, kTcChestAt[tc_stance_of(e)], 0.0f }, to = chest - eye;
            const float d = length(to);
            near_one = d > 2.5f && d < 22.0f && dot(to, ahead) > 0.93f * d && can_see(eye, chest);
        }
        if (!near_one) {
            goggles_hint_s_ -= 0.5f; // look again in a moment
            return;
        }
    }
    goggles_hint_s_ = 0.0f;
    if (goggles_hints_++ == 0u) tc_tip(6.0f, "RMB", "", "GOGGLES: YOUR ODDS WITH THE KNIFE", "4", "", "A BEACON THAT LOOKS LIKE THEIRS");
    else tc_tip(4.0f, "RMB", "", "GOGGLES: WILL YOU GET AWAY WITH IT?");
    goggles_tip_ = tooltip_.number;
}

// The spy looks through their goggles: whoever is nearest to the middle of the picture, and whether they are worth it
void WarSimulation::Impl::tc_use_goggles(float dt) {
    tc_hint_goggles(dt);
    TcGogglesHud& g = goggles_;
    if (player_.tc.goggles < 0.25f || !tc_is_up(me_) || tc_spy(me_) == nullptr || tc_of(me_).scene >= 0) {
        g = TcGogglesHud{};
        goggles_s_ = 0.0f;
        return;
    }
    g.on = true;
    if ((goggles_s_ -= dt) > 0.0f) return;
    goggles_s_ = 0.1f;
    const uint8_t team = tc_team_of(me_);
    Vec3 eye{}, ahead{};
    tc_looks_from(eye, ahead);
    std::array<std::pair<float, uint32_t>, 5> near_cross;
    near_cross.fill({ 1.0f, kTcNobody });
    for (uint32_t e = 0u; e < army_.active_count; ++e) {
        if (army_.alive[e] == 0u || army_.team[e] == team || army_.in_vehicle_cabin[e] != 0u) continue;
        const Vec3 to = tc_feet_of(e) + Vec3{ 0.0f, kTcChestAt[tc_stance_of(e)], 0.0f } - eye;
        const float along = dot(to, ahead);
        if (along < 0.7f || along > 70.0f) continue;
        // On them or just beside them, and not so quickly from one to the next
        float off = length(to - ahead * along) / (0.55f + 0.055f * along) * (static_cast<int32_t>(e) == g.who ? 0.6f : 1.0f);
        uint32_t who = e;
        for (auto& c : near_cross) if (off < c.first) {
            std::swap(off, c.first);
            std::swap(who, c.second);
        }
    }
    uint32_t who = kTcNobody;
    for (const auto& c : near_cross) {
        if (c.second == kTcNobody || !can_see(eye, tc_feet_of(c.second) + Vec3{ 0.0f, kTcChestAt[tc_stance_of(c.second)], 0.0f })) continue;
        who = c.second;
        break;
    }
    const bool same = static_cast<int32_t>(who) == g.who;
    const float before = g.odds01;
    g = TcGogglesHud{};
    g.on = true;
    if (who == kTcNobody) return;
    const Vec3 me = tc_feet_of(me_), at = tc_feet_of(who);
    const float pace = std::hypot(army_.vel_x[who], army_.vel_z[who]), faces = pace > 1.0f ? std::atan2(army_.vel_x[who], army_.vel_z[who]) : army_.aim_yaw[who];
    g.who = static_cast<int32_t>(who);
    std::snprintf(g.name, sizeof(g.name), "%s", tc_name_of(who).c_str());
    g.dist_m = flat_distance(me, at);
    g.runs = pace > 3.0f;
    g.back = std::fabs(wrap_angle(std::atan2(me.x - at.x, me.z - at.z) - faces)) >= 0.5f * deg_to_rad(rules_->melee.front_deg);
    const float in_s = g.dist_m * (1.0f / 4.2f) + rules_->melee.kill_delay_s;
    const TcOdds o = tc_odds(me_, who, in_s);
    g.eyes = o.eyes;
    g.ears = o.ears;
    g.coming = o.coming;
    for (size_t k = 0u; k < g.watchers.size() && k < o.eyes; ++k) g.watchers[k] = static_cast<int32_t>(o.watchers[k]);
    // More than a few seconds ahead nobody can tell: what happens to stabs in general counts for more and more
    const float odds = tc_disguised(me_) ? lerp(o.unseen, 0.5f, 0.6f * saturate((in_s - 3.5f) * (1.0f / 7.0f))) : 0.0f;
    g.odds01 = same ? lerp(before, odds, 0.4f) : odds;
}

bool WarSimulation::Impl::tc_shows_knife(uint32_t who) const {
    if (const TcSeat* const p = seat_of(who)) return p->player_.in_vehicle_idx < 0 && p->player_.active_slot == KitEquipSlot::Knife;
    const TcSoldier& s = tc_[who];
    return s.carries == TcCarries::Knife && (s.task.t < 0.0f || s.task.id == KitGadgetId::None);
}

// One tick of somebody who runs after one of their own to fire a shot at them. False when that is over.
bool WarSimulation::Impl::tc_goes_after(uint32_t e, float dt) {
    TcSoldier& m = tc_[e];
    const uint32_t who = m.checks;
    if (army_.alive[e] == 0u || m.scene >= 0 || !tc_somebody(who) || !tc_is_up(who)) return false;
    const bool ours = tc_team_of(who) == army_.team[e];
    if (!ours && !tc_disguised(who)) return false; // now they know
    if (m.since_hurt < 1.0f || army_.own_sight_age[e] < 0.5f) return false; // there are worse things than spies
    m.checks_s += dt;
    const Vec3 p = tc_feet_of(e), at = tc_feet_of(who), chest = at + Vec3{ 0.0f, kTcChestAt[tc_stance_of(who)], 0.0f };
    const float d = flat_distance(p, at);
    m.lost_s = can_see(p + Vec3{ 0.0f, kTcEyeAt[tc_stance_of(e)], 0.0f }, chest) ? 0.0f : m.lost_s + dt;
    if (m.checks_s > kChecksFor || m.lost_s > 4.0f || d > 40.0f) return false;
    if (m.tries >= 3u && m.aims_s > 0.7f * kCheckAims) return false; // the bullets have got there, and nothing has happened
    if (ours && m.tries > 0u) { // no harm done. They look at each other for a moment
        m.heads_for = kTcNobody;
        m.hold = std::max(m.hold, 0.1f);
        m.doubts_s = 0.0f;
        m.aims_s += dt;
        if (m.tries == 1u && m.aims_s > 0.15f) {
            m.tries = 2u;
            tc_say(who, TcVoice::FriendlyFire);
        }
        if (m.aims_s < 1.4f) return true;
        tc_say(e, TcVoice::Sorry);
        if (TcTurn turn(*this, who); turn.person) tc_jeer(who, e, false);
        return false;
    }
    const float close = 6.0f + 4.0f * static_cast<float>((e * 2654435761u) >> 24u) * (1.0f / 255.0f) + (m.aims_s > 0.0f || m.tries > 0u ? 4.0f : 0.0f);
    if (m.lost_s <= 0.0f && d < close && std::fabs(p.y - at.y) < 3.0f) {
        m.heads_for = kTcNobody;
        m.hold = std::max(m.hold, 0.1f);
        m.doubts = chest;
        m.doubts_s = 0.1f;
        m.aims_s += dt;
    } else {
        m.aims_s = m.doubts_s = 0.0f;
        m.heads_s = 1.0f;
        if (m.heads_for == kTcNobody || std::fmod(m.checks_s, 0.4f) < dt)
            m.heads_for = who >= bots() ? nav_.find_nearest_node_3d(at.x, at.y, at.z, true) : army_.nav_node[who];
    }
    return true;
}

// Somebody among them has a knife in hand and no gun. One in so many of those who see that (house_.knife_check_one_in) wants to know, runs
// after them and fires a shot: one of their own takes no harm from it, a spy bleeds. The same for a spy, for whoever has joined
// one, and for the player among their own people. Only one at a time goes after the same person.
void WarSimulation::Impl::tc_checks(float dt) {
    const uint32_t n = bots();
    for (size_t k = 0u; k < checkers_.size();) {
        const uint32_t e = checkers_[k];
        if (e < n && tc_[e].checks != kTcNobody && tc_goes_after(e, dt)) {
            ++k;
            continue;
        }
        if (TcSoldier& m = tc_[e]; m.checks != kTcNobody) {
            TcSoldier& b = tc_of(m.checks);
            if (b.checked_by == e) {
                b.checked_by = kTcNobody;
                b.checked_s = tc_team_of(m.checks) != army_.team[e] ? kNextCheck : kNextOfOurs;
            }
            m.lets_pass = b.life_no;
            m.checks = m.heads_for = kTcNobody;
            m.doubts_s = 0.0f;
        }
        checkers_[k] = checkers_.back();
        checkers_.pop_back();
    }
    if ((looks_s_ += dt) < kLookEvery) return;
    const uint32_t odds = house_.knife_check_one_in;
    const auto wonder_about = [&](uint32_t who) {
        TcSoldier& b = tc_of(who);
        b.checked_s = std::max(0.0f, b.checked_s - looks_s_);
        if (odds == 0u || b.checked_by != kTcNobody || b.checked_s > 0.0f || !tc_is_up(who) || b.scene >= 0 || (b.uniform != 0u && !b.masked) || !tc_shows_knife(who)) return;
        const uint8_t side = b.masked ? static_cast<uint8_t>(3u - tc_team_of(who)) : tc_team_of(who); // whose they seem to be
        const Vec3 at = tc_feet_of(who);
        uint32_t first = kTcNobody;
        float first_d = kChecksFrom;
        for (uint32_t e = 0u; e < n; ++e) {
            if (army_.alive[e] == 0u || army_.team[e] != side || e == who || army_.in_vehicle_cabin[e] != 0u || army_.prone[e] != 0u) continue;
            uint64_t roll = ((static_cast<uint64_t>(e) << 32u) | b.life_no) * 0x9E3779B97F4A7C15ULL ^ config_.seed; // whoever has let them pass once always does
            next_u64(roll);
            if (next_u64(roll) % odds != 0u) continue;
            const Vec3 p = tc_feet_of(e);
            const float d = flat_distance(p, at);
            if (d >= first_d || std::fabs(p.y - at.y) > 3.0f) continue;
            const TcSoldier& m = tc_[e];
            if (m.uniform != 0u || m.carries != TcCarries::All || m.checks != kTcNobody || m.lets_pass == b.life_no || m.patient != kTcNobody || m.client != kTcNobody ||
                m.crate >= 0 || m.scene >= 0 || m.task.t >= 0.0f || m.helped != 0u || m.since_hurt < 4.0f || army_.own_sight_age[e] < 3.0f || army_.suppression[e] > 0.1f) continue;
            if (side == tc_team_of(who) && tc_same_squad(e, who)) continue; // they know each other
            if (!tc_faces(e, at, kChecksFrom, 0.5f)) continue;
            first = e;
            first_d = d;
        }
        if (first == kTcNobody) return;
        TcSoldier& m = tc_[first];
        m.checks = who;
        m.checks_s = m.lost_s = m.aims_s = 0.0f;
        m.tries = 0u;
        b.checked_by = first;
        checkers_.push_back(first);
    };
    for (const TcSpy& s : spies_) if (s.who < n) wonder_about(s.who);
    for (const TcSpy& g : gang_) if (g.who < n) wonder_about(g.who);
    for_people([&](const TcSeat& p) { wonder_about(p.who); });
    looks_s_ = 0.0f;
}

// Every tick: how the two spies are getting on, and those who have joined them.
void WarSimulation::Impl::tc_spies(float dt) {
    if (!tc_has_spies()) {
        spies_ = {};
        gang_ = {};
        checkers_.clear();
        mistaken_.clear();
        for (TcSpy& s : spies_) s.next_s = kNextSpy;
        return;
    }
    if (tc_nobody_moves()) return;
    const uint32_t n = army_.active_count;
    for (TcSpy& s : spies_) for (uint32_t& g : s.guests) {
        if (g == kTcNobody) continue;
        if (!tc_somebody(g) || tc_of(g).life == TcLife::Dead) tc_leaves_spy(g);
        else if (g < bots() && !tc_is_up(g) && tc_waits_for_spy(tc_team_of(g), 1u)) g = kTcNobody; // somebody has been waiting for this
    }
    for (uint32_t k = 0u; k <= n; ++k) { // a shot, a stab, and that was that
        const uint32_t who = tc_nth(k);
        TcSoldier& b = tc_of(who);
        if (!b.masked || tc_stabber(who) != nullptr) continue;
        const TcSeat* const p = seat_of(who);
        if (p ? p->player_.fire_prev : army_.muzzle_timer[who] > 0.0f || army_.melee_age[who] < 0.5f) b.masked = false;
        else if (!p && !tc_is_guest(who)) b.strikes = true; // nobody left to wait for
    }
    for (TcSpy& g : gang_) {
        if (g.who == kTcNobody) continue;
        if (!tc_somebody(g.who) || tc_of(g.who).life == TcLife::Dead || tc_of(g.who).carries != TcCarries::Knife) {
            g = TcSpy{};
        } else if (!tc_is_up(g.who)) {
            g.covered = tc_of(g.who).masked = false; // the dead lie there as who they are
        } else {
            tc_keeps_cover(g, dt);
            if (Thinker* const t = thinkers_.empty() ? nullptr : tc_thinker(g.who)) tc_thinker_plays(*t, g, dt);
            else if (g.who < bots()) tc_spy_plays(g, dt);
        }
    }
    if ((trod_s_ += dt) >= 0.1f) {
        if (guests_carry_ == TcCarries::Knife && guest_mines_ > 0u) tc_note_treads(trod_s_);
        trod_s_ = 0.0f;
    }
    if ((lanes_s_ += dt) >= 0.25f) { tc_note_lanes(); lanes_s_ = 0.0f; }
    if ((busy_s_ += dt) >= 0.5f) { tc_note_traffic(busy_s_); busy_s_ = 0.0f; }
    if ((beacons_s_ += dt) >= 0.5f) { tc_spy_beacons(beacons_s_); beacons_s_ = 0.0f; }
    tc_checks(dt);
    tc_mistakes(dt);
    for (uint32_t i = 0u; i < bots(); ++i) {
        TcSoldier& b = tc_[i];
        if (b.heads_for == kTcNobody) continue;
        b.heads_s -= dt;
        const bool there = b.heads_for < nav_.num_nodes() && flat_distance(tc_feet_of(i), { nav_.node_x[b.heads_for], 0.0f, nav_.node_z[b.heads_for] }) < 4.0f;
        if (b.heads_s <= 0.0f || there || army_.alive[i] == 0u) b.heads_for = kTcNobody;
    }
    // Which way the others are, from the US to the RU
    if (sim_tick_ % 30u == 0u) {
        Vec3 mid[2]{};
        float num[2] = {};
        for (uint32_t i = 0u; i < n; ++i) {
            if (army_.alive[i] == 0u) continue;
            const size_t side = army_.team[i] == 2u ? 1u : 0u;
            mid[side] = mid[side] + Vec3{ army_.pos_x[i], 0.0f, army_.pos_z[i] };
            num[side] += 1.0f;
        }
        if (num[0] > 0.0f && num[1] > 0.0f) front_ = normalize(mid[1] * (1.0f / num[1]) - mid[0] * (1.0f / num[0]), front_);
        const auto how_far = [&](TcSpy& s) {
            if (s.who == kTcNobody) return;
            const uint8_t team = tc_team_of(s.who);
            const Vec3 ahead = team == 1u ? front_ : -front_;
            const float mine = dot(tc_feet_of(s.who), ahead);
            uint32_t all = 0u, passed = 0u;
            for (uint32_t e = 0u; e < n; ++e) {
                if (army_.alive[e] == 0u || army_.team[e] == team) continue;
                ++all;
                if (army_.pos_x[e] * ahead.x + army_.pos_z[e] * ahead.z < mine) ++passed;
            }
            s.through = all > 0u ? static_cast<float>(passed) / static_cast<float>(all) : 0.0f;
        };
        for (TcSpy& s : spies_) how_far(s);
        for (TcSpy& g : gang_) how_far(g);
    }
    for (TcSpy& s : spies_) {
        if (s.who == kTcNobody || !tc_somebody(s.who)) {
            if (s.who != kTcNobody) tc_spy_is_gone(s);
            s.next_s = std::max(0.0f, s.next_s - dt * (tc_waits_for_spy(&s == &spies_[1] ? 2u : 1u, 1u) ? 8.0f : 1.0f)); // somebody would like to join one
            continue;
        }
        const uint32_t i = s.who;
        const TcSoldier& b = tc_of(i);
        if (b.life == TcLife::Dead) {
            tc_spy_is_gone(s);
            continue;
        }
        if (b.life == TcLife::Down) {
            s.covered = tc_of(i).masked = false; // the dead lie there as who they are
            const uint8_t team = tc_team_of(i);
            if (i < bots() && (tc_waits_for_spy(team, 1u) || tc_waits_for_spy(team, 2u))) tc_spy_steps_back(s); // a person waits for the place, or for the next one to have it
            continue;
        }
        tc_keeps_cover(s, dt);
        s.host_in_s = std::max(0.0f, s.host_in_s - dt);
        if ((sim_tick_ + (&s == &spies_[1] ? 7u : 0u)) % 15u == 0u) { // would a bot think this a good moment to join them?
            const bool calm = b.scene < 0 && b.since_hurt > 2.0f && b.suppression < 0.4f, me = seat_of(i) != nullptr;
            const bool busy = !me && s.does != TcSpyDoes::Hosts && ((s.does != TcSpyDoes::Walks && s.does != TcSpyDoes::Waits) || s.open_s > 0.0f);
            s.quiet = spy_guests_ && s.covered && calm && !busy && tc_can_join(i, false);
            // One more in the same uniform, that happens all the time; one in the wrong uniform had better not be seen. The player
            // cannot tell when it happens, so then nobody may be looking
            const bool told_late = me || (!thinkers_.empty() && tc_thinker(i) != nullptr);
            if (s.quiet) s.quiet = tc_eyes_on(tc_feet_of(i), tc_team_of(i) == 1u ? 2u : 1u, kTcNobody) < (!guests_masked_ ? 0.8f : (told_late ? 1.0f : 2.5f));
        }
        if (Thinker* const t = thinkers_.empty() ? nullptr : tc_thinker(i)) tc_thinker_plays(*t, s, dt);
        else if (i < bots()) tc_spy_plays(s, dt);
        tc_closes_in(s, dt);
    }
}

static int32_t lane_cell(float x, float y, float z) {
    const int32_t ix = static_cast<int32_t>(std::floor(x * 0.5f)), iz = static_cast<int32_t>(std::floor(z * 0.5f)), iy = static_cast<int32_t>(std::floor(y * 0.4f));
    return static_cast<int32_t>(((static_cast<uint32_t>(ix) & 0x7FFu) << 19u) | ((static_cast<uint32_t>(iz) & 0x7FFu) << 8u) | (static_cast<uint32_t>(iy) & 0xFFu));
}

// Where the lead flies: from everybody who has somebody in their sights to that one, and a little further
void WarSimulation::Impl::tc_note_lanes() {
    constexpr float kFades = 12.0f; // s
    for (std::vector<TcLane>& v : lanes_) if (v.size() != kLanes) v.assign(kLanes, {});
    const float now = match_.time_s;
    for (uint32_t e = 0u; e < bots(); ++e) {
        const uint32_t t = army_.engaged_enemy[e];
        if (army_.alive[e] == 0u || army_.own_sight_age[e] > 1.0f || t == SpatialGrid::kInvalidId || !tc_somebody(t)) continue;
        const Vec3 from = tc_feet_of(e), to = tc_feet_of(t);
        const Vec3 way{ to.x - from.x, to.y - from.y, to.z - from.z };
        const float len = std::hypot(way.x, way.z);
        if (len < 2.0f || len > 90.0f) continue;
        const Vec3 dir = way * (1.0f / len), side{ dir.z, 0.0f, -dir.x };
        std::vector<TcLane>& lanes = lanes_[army_.team[e] == 2u ? 1u : 0u];
        for (float d = 1.5f; d < len + 6.0f; d += 1.7f) for (int k = -1; k <= 1; ++k) {
            const Vec3 p = from + dir * d + side * (1.3f * static_cast<float>(k));
            const int32_t cell = lane_cell(p.x, p.y + 0.6f, p.z);
            const uint32_t h = (static_cast<uint32_t>(cell) * 2654435761u) >> 18u;
            TcLane* at = nullptr;
            for (uint32_t probe = 0u; probe < 4u; ++probe) {
                TcLane& l = lanes[(h + probe) & (kLanes - 1u)];
                if (l.cell == cell) { at = &l; break; }
                if (at == nullptr || l.when < at->when) at = &l;
            }
            if (at->cell != cell) *at = { cell, 0.0f, now };
            at->fire = at->fire * std::exp((at->when - now) * (1.0f / kFades)) + (k == 0 ? 0.25f : 0.12f);
            at->when = now;
        }
    }
}

// How much of it: about how many of that side keep firing across this spot
float WarSimulation::Impl::tc_fire_at(uint8_t team, const Vec3& at) const {
    const std::vector<TcLane>& lanes = lanes_[team == 2u ? 1u : 0u];
    if (lanes.size() != kLanes) return 0.0f;
    const int32_t cell = lane_cell(at.x, at.y + 0.6f, at.z);
    const uint32_t h = (static_cast<uint32_t>(cell) * 2654435761u) >> 18u;
    for (uint32_t probe = 0u; probe < 4u; ++probe) {
        const TcLane& l = lanes[(h + probe) & (kLanes - 1u)];
        if (l.cell == cell) return l.fire * std::exp((l.when - match_.time_s) * (1.0f / 12.0f));
    }
    return 0.0f;
}

// The way to that node with the least of what `fire_at(here, next)` says is in the air there, on the coarse graph. False: there is none.
template <typename Fire>
bool WarSimulation::Impl::tc_find_way(TcSpy& s, uint32_t to, Fire&& fire_at) {
    const RuntimeNavGraph& g = nav_.flow_graph();
    const bool coarse = nav_.has_macro_graph();
    const uint32_t nodes = g.num_nodes();
    const Vec3 at = tc_feet_of(s.who);
    uint32_t from = nav_.find_nearest_node_3d(at.x, at.y, at.z, true), end = to;
    s.road_n = 0u;
    s.goal = to;
    s.plan_s = 4.0f;
    if (coarse) {
        from = nav_.to_macro_node(from);
        end = nav_.to_macro_node(to);
    }
    if (from >= nodes || end >= nodes) return false;
    const uint32_t shut = s.avoid_s <= 0.0f ? UINT32_MAX : (coarse ? nav_.to_macro_node(s.avoid) : s.avoid);
    if (road_g_.size() != nodes) {
        road_g_.assign(nodes, 0.0f);
        road_from_.assign(nodes, 0u);
        road_mark_.assign(nodes, 0u);
        road_run_ = 0u;
    }
    road_run_ += 2u; // even: seen, odd: done with
    const Vec3 goal{ g.node_x[end], g.node_y[end], g.node_z[end] };
    const auto place = [&](uint32_t u) { return Vec3{ g.node_x[u], g.node_y[u], g.node_z[u] }; };
    const auto later = [](const std::pair<float, uint32_t>& a, const std::pair<float, uint32_t>& b) { return a.first > b.first; };
    road_heap_.clear();
    road_g_[from] = 0.0f;
    road_from_[from] = from;
    road_mark_[from] = road_run_;
    road_heap_.push_back({ flat_distance(place(from), goal), from });
    bool there = false;
    while (!road_heap_.empty() && !there) {
        std::pop_heap(road_heap_.begin(), road_heap_.end(), later);
        const uint32_t u = road_heap_.back().second;
        road_heap_.pop_back();
        if (road_mark_[u] == road_run_ + 1u) continue;
        road_mark_[u] = road_run_ + 1u;
        there = u == end;
        const Vec3 here = place(u);
        for (uint32_t e = g.adj_offsets[u]; e < g.adj_offsets[u + 1u] && !there; ++e) {
            const uint32_t v = g.adj_neighbors[e];
            if (v >= nodes || v == shut || road_mark_[v] == road_run_ + 1u) continue;
            const uint8_t flags = e < g.adj_flags.size() ? g.adj_flags[e] : uint8_t{ NAV_EDGE_WALK };
            if ((flags & NAV_EDGE_BREACH) != 0u) continue;
            const Vec3 next = place(v);
            const float fire = fire_at(here, next);
            const float cost = road_g_[u] + g.adj_costs[e] * (1.0f + std::min(12.0f, 1.5f * fire)) + ((flags & NAV_EDGE_VAULT) != 0u ? 2.0f : 0.0f);
            if (road_mark_[v] == road_run_ && cost >= road_g_[v]) continue;
            road_mark_[v] = road_run_;
            road_g_[v] = cost;
            road_from_[v] = u;
            road_heap_.push_back({ cost + flat_distance(next, goal), v });
            std::push_heap(road_heap_.begin(), road_heap_.end(), later);
        }
    }
    if (!there) return false;
    // Places about 8 m apart, or farther on a very long way
    float len = 0.0f;
    for (uint32_t u = end; u != from; u = road_from_[u]) len += flat_distance(place(u), place(road_from_[u]));
    const float step = std::max(8.0f, len / static_cast<float>(s.road.size() - 2u));
    s.road[s.road_n++] = to;
    float gone = 0.0f;
    for (uint32_t u = end; u != from && s.road_n < s.road.size(); u = road_from_[u]) {
        if (gone >= step) {
            s.road[s.road_n++] = coarse ? nav_.to_fine_node(u) : u;
            gone = 0.0f;
        }
        gone += flat_distance(place(u), place(road_from_[u]));
    }
    s.node = s.road[s.road_n - 1u];
    return true;
}

// A spy's: that with the least lead.
bool WarSimulation::Impl::tc_spy_way(TcSpy& s, uint32_t to) {
    const uint8_t theirs = tc_team_of(s.who) == 2u ? 1u : 2u;
    return tc_find_way(s, to, [&](const Vec3& here, const Vec3& next) { return std::max(tc_fire_at(theirs, next), tc_fire_at(theirs, (here + next) * 0.5f)); });
}

// Somebody to walk up to: deep among the others rather than at the front, and rather standing about than running
void WarSimulation::Impl::tc_spy_sets_out(TcSpy& s) {
    const uint32_t i = s.who, n = army_.active_count, nodes = nav_.num_nodes();
    uint64_t& rng = army_.rng_state[i];
    const uint8_t team = army_.team[i];
    const Vec3 at = tc_feet_of(i), ahead = team == 1u ? front_ : -front_;
    const bool in_front = s.through < 0.35f;
    float best = 0.0f;
    uint32_t to = kTcNobody;
    for (uint32_t e = 0u; e < n; ++e) {
        if (army_.alive[e] == 0u || army_.team[e] == team || army_.in_vehicle_cabin[e] != 0u || army_.nav_node[e] >= nodes) continue;
        const Vec3 p = tc_feet_of(e);
        const float d = flat_distance(p, at), along = dot(p - at, ahead);
        if (d < 7.0f) continue;
        float w = next_f01(rng) * (0.05f + std::exp(-std::max(0.0f, d - (in_front ? 80.0f : 25.0f)) * (1.0f / 25.0f)));
        w *= in_front ? clamp_val(0.3f + along * 0.04f, 0.05f, 3.0f) : (along > -25.0f ? 1.0f : 0.4f);
        if (std::hypot(army_.vel_x[e], army_.vel_z[e]) < 0.6f) w *= 1.4f;
        if (w > best) { best = w; to = e; }
    }
    s.does = TcSpyDoes::Walks;
    s.prey = kTcNobody;
    s.left_s = 25.0f;
    s.node = UINT32_MAX;
    s.road_n = 0u;
    if (to != kTcNobody && tc_spy_way(s, army_.nav_node[to])) return;
    s.does = TcSpyDoes::Waits;
    s.node = UINT32_MAX;
    s.road_n = 0u;
    s.left_s = 1.0f;
}

// Rush: the spy of the attackers has a charge with them like everybody else on that side. They stand about at a station as if
// they were on guard there, until hardly anybody looks after it, or until their own people come in and the others have their
// hands full. While it ticks they stay: whoever kneels down there gets the knife. Says whether they are on to that.
bool WarSimulation::Impl::tc_plants(TcSpy& s, float dt) {
    const uint32_t i = s.who;
    const bool at_it = s.does == TcSpyDoes::Plants;
    if (!IsRushMode(match_config_.mode) || tc_team_of(i) != 1u || match_.hold || round_over_) return false;
    const float nerve = tc_nerve(i);
    const Vec3 at = tc_feet_of(i);
    const auto quiet = [&](uint32_t m) {
        const RushMcomState& c = rush_mcoms_[m].state;
        return c.sector == rush_sector_ && c.state == 0u && tc_base_open() && (rush_mcoms_[m].user == kTcNobody || rush_mcoms_[m].user == i);
    };
    // Would it tick for long? Their own people close by keep the others busy, by so much
    const auto odds = [&](uint32_t m, float& ours) {
        const Vec3 p = rush_mcoms_[m].state.pos;
        float theirs = 0.0f;
        ours = 0.0f;
        for (uint32_t e = 0u; e < army_.active_count; ++e) {
            if (army_.alive[e] == 0u || e == i || std::fabs(army_.pos_y[e] - p.y) > 3.0f) continue;
            const float d = std::hypot(army_.pos_x[e] - p.x, army_.pos_z[e] - p.z);
            if (army_.team[e] == 2u) theirs += d < 11.0f ? 1.0f : 0.0f;
            else ours += d < 22.0f && !tc_is_guest(e) ? 1.0f : 0.0f;
        }
        return theirs <= 1.0f + nerve + 1.3f * ours;
    };
    float ours = 0.0f;
    if (!at_it) {
        if (s.does == TcSpyDoes::Slips || s.does == TcSpyDoes::Hosts || (s.charge_s -= dt) > 0.0f) return false;
        s.charge_s = 3.0f + 3.0f * next_f01(army_.rng_state[i]);
        float best = 1e9f;
        uint32_t to = UINT32_MAX;
        for (uint32_t m = 0u; m < rush_mcom_count_; ++m) {
            const Vec3 p = rush_mcoms_[m].state.pos;
            const float d = flat_distance(p, at) + 6.0f * std::fabs(p.y - at.y);
            if (d > 75.0f || !quiet(m)) continue;
            const float w = d + (odds(m, ours) ? 0.0f : 40.0f);
            if (w >= best) continue;
            best = w;
            to = m;
        }
        if (to == UINT32_MAX || !tc_spy_way(s, rush_mcoms_[to].nav_node)) return false;
        s.does = TcSpyDoes::Plants;
        s.station = static_cast<uint8_t>(to);
        s.left_s = 45.0f + 15.0f * nerve;
        s.sets = false;
        s.think_s = 0.0f;
    }
    const RuntimeRushMcom& rm = rush_mcoms_[s.station];
    const float away = flat_distance(at, rm.state.pos);
    const bool same_floor = std::fabs(at.y - rm.state.pos.y) <= 1.8f;
    if (rm.state.state == 1u && rm.armed_by == i && rm.state.sector == rush_sector_) {
        const uint32_t v = rm.user;
        s.left_s = 5.0f;
        if (v != kTcNobody && tc_is_up(v) && tc_team_of(v) != 1u && tc_of(v).scene < 0) {
            s.does = TcSpyDoes::Stalks;
            s.prey = v;
            s.think_s = 0.0f;
            s.bold = 99.0f; // now or never
        } else if (s.sets) { // out of the way, but not far
            const Vec3 aside = rm.state.pos + normalize(Vec3{ at.x - rm.state.pos.x, 0.0f, at.z - rm.state.pos.z }) * 3.6f;
            s.node = nav_.find_nearest_node_3d(aside.x, at.y, aside.z, true);
            s.road_n = 0u;
            s.sets = false;
        }
        return true;
    }
    if (!quiet(s.station) || s.left_s <= 0.0f) {
        s.sets = false;
        s.does = TcSpyDoes::Walks;
        s.left_s = 0.0f;
        s.road_n = 0u;
        s.charge_s = 14.0f + 12.0f * next_f01(army_.rng_state[i]);
        return false;
    }
    if (!s.sets && away < 5.0f && same_floor) {
        s.node = UINT32_MAX; // stands there like one of them
        s.road_n = 0u;
    }
    if (!s.sets && s.think_s <= 0.0f && away < 7.0f && same_floor) {
        s.think_s = 0.4f;
        s.sets = odds(s.station, ours) && tc_eyes_on(rm.state.pos, 2u, kTcNobody) <= 1.0f + 2.0f * nerve + std::min(5.0f, 1.5f * ours);
        if (s.sets) s.node = rm.nav_node;
    }
    return true;
}

// Where the others come by, again and again
void WarSimulation::Impl::tc_note_traffic(float dt) {
    constexpr float kFades = 40.0f; // s
    if (!nav_.has_macro_graph()) return;
    const size_t nodes = nav_.macro_graph->num_nodes();
    const float keeps = std::exp(-dt / kFades);
    for (std::vector<float>& v : busy_) {
        if (v.size() != nodes) v.assign(nodes, 0.0f);
        else for (float& f : v) f *= keeps;
    }
    for (uint32_t i = 0u; i < army_.active_count; ++i) {
        if (army_.alive[i] == 0u) continue;
        const uint32_t m = nav_.to_macro_node(army_.nav_node[i]);
        if (m < nodes) busy_[army_.team[i] == 2u ? 1u : 0u][m] += 1.0f - keeps;
    }
}

static void tread_down(std::vector<TcTread>& trod, const Vec3& p, float vx, float vz, float pace, float now, float dt) {
    const int32_t cell = lane_cell(p.x, p.y + 0.6f, p.z);
    const uint32_t h = (static_cast<uint32_t>(cell) * 2654435761u) >> 19u;
    TcTread* at = nullptr;
    for (uint32_t probe = 0u; probe < 4u; ++probe) {
        TcTread& t = trod[(h + probe) & (kTreads - 1u)];
        if (t.cell == cell) { at = &t; break; }
        if (at == nullptr || t.when < at->when) at = &t;
    }
    if (at->cell != cell) *at = { cell, 0.0f, now, 0.0f, 0.0f, {} };
    const float keeps = std::exp((at->when - now) * (1.0f / kTreadFades)), w = 0.5f * pace * dt; // one who runs across counts as one
    at->men = at->men * keeps + w;
    at->x = at->x * keeps + w * vx / pace;
    at->z = at->z * keeps + w * vz / pace;
    at->at = at->at * keeps + p * w;
    at->when = now;
}

// Who runs where, and which way: a claymore belongs there. Whoever walks past one is safe
void WarSimulation::Impl::tc_note_treads(float dt) {
    const float slow = std::max(1.0f, GetTcGadgetSpec(KitGadgetId::Claymore).trigger_min_speed_mps), now = match_.time_s;
    for (std::vector<TcTread>& v : trod_) if (v.size() != kTreads) v.assign(kTreads, {});
    for (uint32_t k = 0u; k <= army_.active_count; ++k) {
        const uint32_t e = tc_nth(k);
        const bool me = e == me_;
        if (!tc_is_up(e) || (me ? player_.in_vehicle_idx >= 0 : army_.in_vehicle_cabin[e] != 0u)) continue;
        const float vx = me ? player_.vel.x : army_.vel_x[e], vz = me ? player_.vel.z : army_.vel_z[e], pace = std::hypot(vx, vz);
        if (pace < slow) continue;
        tread_down(trod_[tc_team_of(e) == 2u ? 1u : 0u], tc_feet_of(e), vx, vz, pace, now, dt);
    }
}

// Where a claymore would soon get somebody: not far from here, where they come running again and again, in the middle of their way
// and with its face to them
bool WarSimulation::Impl::tc_mine_spot(const std::vector<TcTread>& trod, uint8_t team, const Vec3& from, float within, uint32_t& node, float& yaw) const {
    float best = 0.0f;
    for (const TcTread& t : trod) {
        if (t.men <= 0.0f) continue;
        const float men = t.men * std::exp((t.when - match_.time_s) * (1.0f / kTreadFades));
        if (men < 0.7f) continue;
        const Vec3 p = t.at * (1.0f / t.men);
        const float d = flat_distance(p, from), up = std::fabs(p.y - from.y);
        if (d > within || up > 5.0f) continue;
        const float w = men * (0.5f + 0.5f * std::hypot(t.x, t.z) / t.men) / (10.0f + d + 3.0f * up);
        if (w <= best || std::any_of(tc_things_.begin(), tc_things_.end(), [&](const TcThing& o) {
                return o.team == team && (o.kind == KitGadgetId::Claymore || o.kind == KitGadgetId::C4Explosive) && o.health > 0.0f && distance_sq(o.pos, p) < 6.0f * 6.0f;
            })) continue;
        const uint32_t u = nav_.find_nearest_node_3d(p.x, p.y, p.z, true);
        if (u >= nav_.num_nodes() || flat_distance(p, { nav_.node_x[u], 0.0f, nav_.node_z[u] }) > 1.3f || std::fabs(nav_.node_y[u] - p.y) > 1.0f) continue;
        best = w;
        node = u;
        yaw = std::atan2(-t.x, -t.z);
    }
    return best > 0.0f;
}

// Whoever has joined the spy lays their claymores first of all, and then goes hunting. Says whether they are on to that.
bool WarSimulation::Impl::tc_mines(TcSpy& s, float dt) {
    const uint32_t i = s.who;
    const bool at_it = s.does == TcSpyDoes::Mines;
    const auto over = [&](float again) {
        s.does = TcSpyDoes::Walks;
        s.left_s = 0.0f;
        s.node = UINT32_MAX;
        s.road_n = 0u;
        s.mine_s = again;
    };
    if (army_.gear[i].gadget2 != static_cast<uint8_t>(KitGadgetId::Claymore) || tc_[i].gadget_left[1] == 0u ||
        tc_things_of(i, KitGadgetId::Claymore) >= static_cast<uint32_t>(std::max(1, GetTcGadgetSpec(KitGadgetId::Claymore).max_placed))) {
        if (at_it) over(5.0f);
        return false;
    }
    if (!at_it) {
        if ((s.does == TcSpyDoes::Slips && s.left_s > 0.0f) || (s.mine_s -= dt) > 0.0f) return false;
        uint32_t node = UINT32_MAX;
        float yaw = 0.0f;
        if (!tc_mine_spot(trod_[tc_team_of(i) == 2u ? 0u : 1u], tc_team_of(i), tc_feet_of(i), 26.0f, node, yaw) || !tc_spy_way(s, node) || s.road_n > 6u) { // nowhere, or too far round
            over(3.0f + 2.0f * next_f01(army_.rng_state[i]));
            return false;
        }
        s.does = TcSpyDoes::Mines;
        s.left_s = 18.0f;
        s.mine_yaw = yaw;
        s.prey = kTcNobody;
    }
    if (s.left_s <= 0.0f || s.node >= nav_.num_nodes()) {
        over(6.0f);
        return false;
    }
    const Vec3 at = tc_feet_of(i);
    if (s.road_n <= 1u && flat_distance(at, { nav_.node_x[s.node], 0.0f, nav_.node_z[s.node] }) < 0.9f && std::fabs(nav_.node_y[s.node] - at.y) < 1.5f &&
        tc_begin_task(i, KitGadgetId::Claymore, 1u, at, s.mine_yaw)) {
        army_.look_yaw[i] = s.mine_yaw;
        over(0.5f);
    }
    return true;
}

// Out of sight, and not too far. For company it has to be a place hardly any of the others ever comes past
uint32_t WarSimulation::Impl::tc_hideout(const TcSpy& s, bool company) {
    const uint32_t i = s.who, n = army_.active_count, nodes = nav_.num_nodes();
    uint64_t& rng = army_.rng_state[i];
    const uint8_t team = army_.team[i];
    const Vec3 at = tc_feet_of(i);
    // The eight closest of them
    std::array<std::pair<float, uint32_t>, 8> near_by;
    uint32_t have = 0u;
    for (uint32_t e = 0u; e < n; ++e) {
        if (army_.alive[e] == 0u || army_.team[e] == team) continue;
        const Vec3 p = tc_feet_of(e);
        const float d = flat_distance(p, at) + 4.0f * std::fabs(p.y - at.y);
        if (d > 45.0f || (have == near_by.size() && d >= near_by[have - 1u].first)) continue;
        uint32_t k = have < near_by.size() ? have++ : have - 1u;
        for (; k > 0u && near_by[k - 1u].first > d; --k) near_by[k] = near_by[k - 1u];
        near_by[k] = { d, e };
    }
    // And the places they use most
    struct Way { float busy; Vec3 at; };
    std::array<Way, 20> ways;
    uint32_t have_ways = 0u;
    const std::vector<float>& busy = busy_[team == 2u ? 0u : 1u];
    if (company && nav_.has_macro_graph() && busy.size() == nav_.macro_graph->num_nodes()) {
        const RuntimeNavGraph& g = *nav_.macro_graph;
        for (uint32_t u = 0u; u < g.num_nodes(); ++u) {
            const Vec3 p{ g.node_x[u], g.node_y[u], g.node_z[u] };
            if (busy[u] < 0.02f || flat_distance(p, at) > 38.0f || std::fabs(p.y - at.y) > 7.0f) continue;
            if (have_ways == ways.size() && busy[u] <= ways[have_ways - 1u].busy) continue;
            uint32_t k = have_ways < ways.size() ? have_ways++ : have_ways - 1u;
            for (; k > 0u && ways[k - 1u].busy < busy[u]; --k) ways[k] = ways[k - 1u];
            ways[k] = { busy[u], p };
        }
    }
    const uint32_t tries = company ? 28u : 12u;
    float best = 1e9f;
    uint32_t pick = UINT32_MAX;
    for (uint32_t k = 0u; k < tries; ++k) {
        const float a = (static_cast<float>(k) + next_f01(rng)) * (kTwoPi * 2.0f / static_cast<float>(tries)), r = 5.0f + (company ? 29.0f : 23.0f) * next_f01(rng);
        const uint32_t node = nav_.find_nearest_node_3d(at.x + std::sin(a) * r, at.y, at.z + std::cos(a) * r, true);
        if (node >= nodes) continue;
        const Vec3 p{ nav_.node_x[node], nav_.node_y[node], nav_.node_z[node] };
        if (std::fabs(p.y - at.y) > 4.0f) continue;
        if (company && dot(p - at, team == 1u ? front_ : -front_) < -4.0f) continue; // not back to where the fighting is
        float cost = (company ? 0.4f : 1.0f) * flat_distance(p, at);
        if (cost < 2.0f && !company) continue;
        for (uint32_t h = 0u; h < have; ++h) {
            const Vec3 e = tc_feet_of(near_by[h].second);
            if (can_see(e + Vec3{ 0.0f, 1.5f, 0.0f }, p + Vec3{ 0.0f, 1.2f, 0.0f })) cost += 14.0f;
            if (flat_distance(e, p) < 6.0f) cost += 10.0f;
        }
        for (uint32_t w = 0u; w < have_ways; ++w) {
            const float d = flat_distance(ways[w].at, p);
            if (d < 4.0f || can_see(ways[w].at + Vec3{ 0.0f, 1.5f, 0.0f }, p + Vec3{ 0.0f, 1.2f, 0.0f })) cost += 60.0f * std::min(1.0f, ways[w].busy);
        }
        if (cost < best) { best = cost; pick = node; }
    }
    return company && best > 45.0f ? UINT32_MAX : pick; // nowhere safe enough for a crowd
}

// They are all there: at the closest ones who have their backs turned
void WarSimulation::Impl::tc_lets_go(TcSpy& s) {
    const uint32_t i = s.who, n = army_.active_count, nodes = nav_.num_nodes();
    const uint8_t team = tc_team_of(i);
    // From where they stand, not from where the spy is by now
    Vec3 at = tc_feet_of(i);
    for (const uint32_t g : s.guests) if (g < n && army_.alive[g] != 0u) { at = tc_feet_of(g); break; }
    float best = 0.0f;
    uint32_t to = kTcNobody;
    for (uint32_t e = 0u; e < n; ++e) {
        if (army_.alive[e] == 0u || army_.team[e] == team || army_.nav_node[e] >= nodes) continue;
        const Vec3 p = tc_feet_of(e);
        const float dx = at.x - p.x, dz = at.z - p.z, d = std::hypot(dx, dz);
        if (d < 3.0f || d > 45.0f || std::fabs(p.y - at.y) > 3.0f) continue;
        const float turned = -(std::sin(army_.yaw[e]) * dx + std::cos(army_.yaw[e]) * dz) / d; // 1: shows us its back
        float w = (0.4f + std::max(0.0f, turned)) / (14.0f + d);
        if (std::hypot(army_.vel_x[e], army_.vel_z[e]) < 0.8f) w *= 1.6f;
        if (w > best) { best = w; to = e; }
    }
    s.mark = to;
    uint32_t k = 0u;
    for (const uint32_t g : s.guests) {
        if (g >= n || army_.alive[g] == 0u) continue;
        TcSoldier& b = tc_[g];
        b.pause = 0.0f;
        if (to == kTcNobody || b.strikes) continue;
        b.heads_for = army_.nav_node[to];
        b.heads_s = 20.0f;
        if (!b.masked) continue;
        // In that uniform they can walk right up to them: side by side, a few steps behind
        const Vec3 p = tc_feet_of(to), fwd{ std::sin(army_.yaw[to]), 0.0f, std::cos(army_.yaw[to]) };
        const Vec3 spot = p - fwd * 5.0f + Vec3{ fwd.z, 0.0f, -fwd.x } * (2.2f * static_cast<float>(k == 0u ? 0 : (k == 1u ? 1 : -1)));
        const uint32_t node = nav_.find_nearest_node_3d(spot.x, p.y, spot.z, true);
        if (node < nodes && can_see(Vec3{ nav_.node_x[node], nav_.node_y[node] + 1.4f, nav_.node_z[node] }, p + Vec3{ 0.0f, 1.2f, 0.0f })) b.heads_for = node;
        ++k;
    }
}

// Guests in the others' uniform hold their fire until all of them are close behind somebody. Then all at once
void WarSimulation::Impl::tc_closes_in(TcSpy& s, float dt) {
    const uint32_t n = army_.active_count;
    uint32_t hidden = 0u, close = 0u;
    bool now = false;
    for (const uint32_t g : s.guests) {
        if (g >= bots() || army_.alive[g] == 0u) continue;
        const TcSoldier& b = tc_[g];
        if (b.carries == TcCarries::Knife) return; // does it their own way
        if (!b.masked || b.strikes || b.since_hurt < 1.0f) { now = true; continue; }
        ++hidden;
        if (s.mark < n && army_.alive[s.mark] != 0u) {
            const Vec3 at = tc_feet_of(g), p = tc_feet_of(s.mark);
            if (flat_distance(at, p) < 8.0f && std::fabs(at.y - p.y) < 2.0f && can_see(at + Vec3{ 0.0f, 1.5f, 0.0f }, p + Vec3{ 0.0f, 1.2f, 0.0f })) ++close;
        }
    }
    if (hidden == 0u || s.does == TcSpyDoes::Hosts) {
        s.mark_s = 0.0f;
        if (!now) return;
    }
    if (!now && s.gather_s > 0.0f && hidden < s.guests.size()) { // the others may be about to come
        s.gather_s -= dt;
        return;
    }
    s.mark_s += dt;
    if (close == hidden || (close > 0u && s.mark_s > 9.0f) || s.mark_s > 25.0f) now = true;
    if (now) {
        for (const uint32_t g : s.guests) if (g < bots()) tc_[g].strikes = true;
        return;
    }
    // Gone, or walked away: the next one
    const bool lost = s.mark >= n || army_.alive[s.mark] == 0u;
    if ((lost || sim_tick_ % 90u == 0u) && sim_tick_ % 15u == 0u) tc_lets_go(s);
}

// What a bot does as the spy: through their lines like one of them, up to somebody who has their back turned and nobody looking,
// and away from there.
void WarSimulation::Impl::tc_spy_plays(TcSpy& s, float dt) {
    const uint32_t i = s.who, n = army_.active_count, nodes = nav_.num_nodes();
    uint64_t& rng = army_.rng_state[i];
    const uint8_t team = army_.team[i];
    const Vec3 at = tc_feet_of(i);
    const float reach = rules_->melee.reach_m, front = 0.5f * deg_to_rad(rules_->melee.front_deg);
    const bool leads = tc_spy(i) != nullptr; // or somebody who has joined one
    s.straight = s.runs = false;
    s.pace = 1.0f;
    if (tc_[i].scene >= 0 || tc_[i].task.t >= 0.0f) { // has somebody by the neck, or a claymore to put down
        s.anchor = at;
        s.held_s = 0.0f;
        return;
    }
    s.left_s -= dt;
    s.think_s -= dt;
    s.idle_s += dt;
    if (s.struck) { // and now away from there, as if nothing had happened
        s.struck = false;
        s.idle_s = 0.0f;
        s.does = TcSpyDoes::Slips;
        s.left_s = 9.0f + 5.0f * next_f01(rng);
        s.node = tc_hideout(s, false);
        s.road_n = 0u;
    }
    if (s.does == TcSpyDoes::Waits || flat_distance(at, s.anchor) > 1.2f) {
        s.anchor = at;
        s.held_s = 0.0f;
    } else if ((s.held_s += dt) > 2.5f && s.does != TcSpyDoes::Hosts && !(s.does == TcSpyDoes::Plants && (s.sets || s.node >= nodes))) { // does not get anywhere
        s.held_s = 0.0f;
        s.left_s = 0.0f;
        s.avoid = s.node;
        s.avoid_s = 30.0f;
    }
    s.avoid_s = std::max(0.0f, s.avoid_s - dt);
    const auto up_close = [&](uint32_t v) { // somebody they could grab
        if (!tc_is_up(v) || tc_team_of(v) == team || tc_of(v).scene >= 0 || tc_of(v).protect > 0.0f) return false;
        return v == me_ || army_.in_vehicle_cabin[v] == 0u;
    };
    const auto pace_of = [&](uint32_t v) { return v == me_ ? std::hypot(player_.vel.x, player_.vel.z) : std::hypot(army_.vel_x[v], army_.vel_z[v]); };
    const auto yaw_of = [&](uint32_t v) { return v == me_ ? player_.yaw : army_.yaw[v]; };
    const auto aside_of = [&](uint32_t v) { // where the spy is, seen from them: 0 in front, + to the right
        const Vec3 p = tc_feet_of(v);
        return wrap_angle(std::atan2(at.x - p.x, at.z - p.z) - yaw_of(v));
    };
    const auto grabs = [&](uint32_t v) {
        if (army_.knife_cd[i] > 0.0f || !tc_takedown(i, v)) return false;
        s.struck = true;
        s.prey = kTcNobody;
        return true;
    };
    const auto arrived = [&](float close) {
        return s.node >= nodes || (flat_distance(at, { nav_.node_x[s.node], 0.0f, nav_.node_z[s.node] }) < close && std::fabs(nav_.node_y[s.node] - at.y) < 2.0f);
    };

    if (!s.covered && (leads || guests_recover_ || s.unseen_s < 3.0f)) {
        // Everybody knows. Out of here; whoever stands in the way gets the knife, even from the front if they are cornered
        for (uint32_t k = 0u; k <= n; ++k) {
            const uint32_t v = tc_nth(k);
            if (!up_close(v)) continue;
            const Vec3 p = tc_feet_of(v);
            if (flat_distance(p, at) > 0.85f * reach || std::fabs(p.y - at.y) > 1.0f) continue;
            if (std::fabs(aside_of(v)) > front + 0.05f && grabs(v)) return;
            if (army_.knife_cd[i] > 0.0f || flat_distance(p, at) > 1.9f || (v < bots() && army_.engaged_enemy[v] != i && s.held_s < 0.8f)) continue;
            army_.knife_cd[i] = 0.85f;
            army_.melee_age[i] = 0.0f;
            tc_knife_lands(v, i, normalize(Vec3{ p.x - at.x, 0.0f, p.z - at.z }) * 2.0f);
            break;
        }
        if (s.does != TcSpyDoes::Hides || s.left_s <= 0.0f || (arrived(1.5f) && s.unseen_s < 0.1f && s.think_s <= 0.0f)) {
            s.does = TcSpyDoes::Hides;
            s.prey = kTcNobody;
            s.left_s = 6.0f;
            s.think_s = 1.0f;
            s.node = tc_hideout(s, false);
            s.road_n = 0u;
        }
        s.runs = !arrived(1.5f);
        return;
    }

    // Somebody comes running and has eyes for nobody else? Round the next corner, before they get here
    if (const uint32_t e = tc_[i].checked_by; spies_wary_ && e < n && s.shuns != e && s.think_s <= 0.0f) {
        s.think_s = 0.3f;
        if (next_f01(rng) < (tc_faces(i, tc_feet_of(e), kChecksFrom, 0.0f) ? 0.7f : 0.15f) * lerp(0.4f, 1.2f, tc_[i].talent.wits)) {
            s.shuns = e;
            s.does = TcSpyDoes::Slips;
            s.prey = kTcNobody;
            s.left_s = 8.0f;
            s.node = tc_hideout(s, false);
            s.road_n = 0u;
        }
    }
    if (s.does == TcSpyDoes::Slips && s.left_s > 0.0f && s.shuns != kTcNobody && s.shuns == tc_[i].checked_by) {
        s.runs = !arrived(1.5f);
        return;
    }

    if (s.does == TcSpyDoes::Stalks) {
        const uint32_t v = s.prey;
        const Vec3 p = tc_feet_of(v);
        const float d = flat_distance(p, at), pace = up_close(v) ? pace_of(v) : 9.0f;
        if (s.left_s <= 0.0f || d > 22.0f || std::fabs(p.y - at.y) > 1.5f || pace > 3.4f) {
            s.spared = v;
            s.spared_s = 12.0f;
            s.does = TcSpyDoes::Walks;
            s.left_s = 0.0f;
        } else {
            const float faces = yaw_of(v), aside = aside_of(v);
            const Vec3 fwd{ std::sin(faces), 0.0f, std::cos(faces) }, right{ fwd.z, 0.0f, -fwd.x };
            if (d < 0.85f * reach && std::fabs(aside) > front + 0.1f && s.think_s <= 0.0f) {
                s.think_s = 0.25f;
                if (tc_eyes_on(p, tc_team_of(v), v) <= s.bold && grabs(v)) return; // nobody is looking
            }
            const bool behind = std::fabs(aside) > front + 0.35f;
            s.to = behind || d > 6.0f ? p - fwd * 1.5f : p + right * (aside >= 0.0f ? 2.8f : -2.8f) - fwd * 0.6f; // round them, then up to their back
            s.straight = d < 9.0f && collider_.HasLineOfSight(at + Vec3{ 0.0f, 0.6f, 0.0f }, s.to + Vec3{ 0.0f, 0.6f, 0.0f });
            if (!s.straight && (s.node >= nodes || (sim_tick_ + i) % 24u == 0u)) s.node = nav_.find_nearest_node_3d(s.to.x, p.y, s.to.z, true);
            s.runs = d > 14.0f;
            s.pace = d > 6.0f ? 1.0f : clamp_val((pace + 1.6f) / rules_->movement.speed[0], 0.4f, 1.0f);
            return;
        }
    }
    s.spared_s = std::max(0.0f, s.spared_s - dt);

    if (leads ? tc_plants(s, dt) : tc_mines(s, dt)) {
        if (s.road_n > 1u && arrived(3.5f)) s.node = s.road[--s.road_n - 1u];
        s.runs = s.road_n > 1u || !arrived(leads ? 9.0f : 3.0f);
        return;
    }

    // Somebody close by who has nobody at their back? The longer it takes, the more they risk
    if (s.does != TcSpyDoes::Slips && s.does != TcSpyDoes::Hosts && s.think_s <= 0.0f) {
        s.think_s = 0.5f;
        s.bold = (leads ? 0.0f : (s.covered ? guest_bold_ : 2.0f)) + 0.9f * tc_nerve(i) + s.idle_s * (1.0f / 30.0f);
        struct Near { float d; uint32_t who; };
        std::array<Near, 6> list;
        uint32_t have = 0u;
        for (uint32_t k = 0u; k <= n; ++k) {
            const uint32_t v = tc_nth(k);
            if (!up_close(v) || (v == s.spared && s.spared_s > 0.0f) || pace_of(v) > 2.2f) continue;
            const Vec3 p = tc_feet_of(v);
            const float d = flat_distance(p, at);
            if (d > 16.0f || std::fabs(p.y - at.y) > 1.2f || (have == list.size() && d >= list[have - 1u].d)) continue;
            uint32_t j = have < list.size() ? have++ : have - 1u;
            for (; j > 0u && list[j - 1u].d > d; --j) list[j] = list[j - 1u];
            list[j] = { d, v };
        }
        float best = 0.0f;
        for (uint32_t k = 0u; k < have; ++k) {
            const uint32_t v = list[k].who;
            const Vec3 p = tc_feet_of(v);
            const float eyes = tc_eyes_on(p, tc_team_of(v), v);
            if (eyes > s.bold) continue;
            const float w = (pace_of(v) < 0.5f ? 1.5f : 1.0f) * (std::fabs(aside_of(v)) > front ? (leads ? 1.4f : 2.5f) : 1.0f) * std::exp(-0.8f * eyes) / (6.0f + list[k].d);
            if (w > best) { best = w; s.prey = v; }
        }
        if (best > 0.0f) {
            s.does = TcSpyDoes::Stalks;
            s.left_s = 14.0f;
            s.think_s = 0.0f;
            s.node = UINT32_MAX;
            return;
        }
    }
    // At their backs, and nobody suspects anything: a quiet corner, so that others can join them there
    if (s.does == TcSpyDoes::Hosts) {
        uint32_t here = 0u;
        for (const uint32_t g : s.guests) if (g != kTcNobody) ++here;
        if (here == s.guests.size() || (here > 0u && !s.quiet)) s.left_s = std::min(s.left_s, 1.0f); // complete, or somebody is coming
        if (s.left_s <= 0.0f) tc_lets_go(s);
        if (s.left_s > 0.0f) {
            s.runs = !arrived(1.5f);
            if (ShotHit ground; spy_beacons_ && s.beacon_left && !s.runs && s.held_s > 0.8f && s.through >= kHostFrom && s.think_s <= 0.0f) {
                s.think_s = 0.5f;
                if (tc_eyes_on(at, team == 1u ? 2u : 1u, kTcNobody) < 0.8f && tc_ground_ahead(at, kTcEyeAt[0], army_.yaw[i], 0.9f, ground)) {
                    tc_put_down(i, KitGadgetId::RadioBeacon, ground.pos + Vec3{ 0.0f, 0.05f, 0.0f }, {}, army_.yaw[i]);
                    tc_things_.back().fake = true;
                    s.beacon = tc_things_.back().id;
                    s.beacon_left = false;
                }
            }
            if (!s.runs && (sim_tick_ + i) % 60u == 0u) army_.look_yaw[i] = army_.aim_yaw[i] + rand_signed(rng) * 1.8f;
            return;
        }
    } else if (spy_guests_ && leads && s.does != TcSpyDoes::Slips && s.through >= kHostFrom + 0.03f && s.open_s <= 0.0f && s.host_in_s <= 0.0f) {
        s.node = tc_hideout(s, true);
        if (s.node < nodes) {
            s.does = TcSpyDoes::Hosts;
            s.left_s = 18.0f;
            s.host_in_s = 45.0f;
            s.road_n = 0u;
            return;
        }
        s.host_in_s = 5.0f;
    }
    if (s.does == TcSpyDoes::Waits && s.left_s > 0.0f) {
        if ((sim_tick_ + i) % 90u == 0u) army_.look_yaw[i] = army_.aim_yaw[i] + rand_signed(rng) * 1.8f;
        return;
    }
    if (s.road_n > 1u && s.left_s > 0.0f && arrived(3.5f)) {
        s.node = s.road[--s.road_n - 1u];
        s.left_s = 25.0f;
    }
    if (s.road_n > 2u && (s.plan_s -= dt) <= 0.0f && !tc_spy_way(s, s.goal)) s.left_s = 0.0f; // the fighting moves about
    if (s.does == TcSpyDoes::Slips && s.left_s > 0.0f) {
        s.runs = !arrived(1.5f);
        if (!s.runs && (sim_tick_ + i) % 60u == 0u) army_.look_yaw[i] = army_.aim_yaw[i] + rand_signed(rng) * 1.8f;
        return;
    }
    if (s.left_s <= 0.0f || (s.road_n <= 1u && arrived(3.0f))) {
        if (s.does == TcSpyDoes::Walks && s.left_s > 0.0f && s.through > 0.3f && next_f01(rng) < 0.4f) {
            s.does = TcSpyDoes::Waits; // stands about like everybody else, and has a look around
            s.left_s = 2.0f + 4.0f * next_f01(rng);
            army_.look_yaw[i] = army_.aim_yaw[i];
            return;
        }
        tc_spy_sets_out(s);
    }
    s.runs = s.road_n > 1u || !arrived(9.0f);
}

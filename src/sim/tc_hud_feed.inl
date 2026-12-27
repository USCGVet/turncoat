// The player's side of a match on a TC map: their squad, going down and coming back, orders, their career, and everything
// TC's HUD, deploy screen and score board show. Member functions of WarSimulation::Impl, included at the end of
// war_simulation.cpp after tc_modes.inl.

namespace {

constexpr float kOverTheBody = 4.5f;  // s after the final death until the deploy screen opens and the camera goes to the killer
constexpr float kLetGo = 0.7f;        // s [SPACE] has to be held to give up
constexpr float kQuickBack = 3.0f;    // TcHouseRules::quick_respawn: s after the final death
constexpr float kOrderStands = 90.0f; // s
constexpr size_t kBoardRows = 32u;    // of the score board, per side
constexpr uint32_t kSquadsShown = 24u; // on the squad page, besides the player's own
constexpr int32_t kNoSquad = -1, kOwnSquad = -2;

template <size_t N>
void put(char (&out)[N], const std::string& text) { std::snprintf(out, N, "%s", text.c_str()); }

// The ping a bot shows on the board, for the looks. Most have a decent line; those who are called after their bad one do have it.
uint16_t bot_ping(uint32_t i, const std::string& name, uint32_t second) {
    const uint32_t h = ((i + 11u) * 2654435761u) >> 8u;
    const float t = static_cast<float>(h & 1023u) / 1023.0f;
    float ping = 16.0f + 62.0f * t * t + (((h >> 10u) & 15u) != 0u ? 0.0f : 75.0f);
    if (name.find("Lag") != std::string::npos || name.find("Ping") != std::string::npos) ping = 280.0f + 600.0f * t;
    if (name.find("999") != std::string::npos) return 999u;
    const uint32_t shake = ((h ^ (second / 3u)) * 2246822519u) >> 16u;
    return static_cast<uint16_t>(ping * (0.95f + 0.10f * static_cast<float>(shake & 255u) / 255.0f));
}

const char* side_name(uint8_t team) { return team == 2u ? "RU" : "US"; }
const char* squad_side_name(uint8_t side) {
    static constexpr const char* kNames[kMaxSides] = { "ALPHA", "BRAVO", "CHARLIE", "DELTA" };
    return kNames[SideIndex(side)];
}

// TC's tag of a rank, up to the last one that has a picture.
uint16_t rank_tag(uint32_t rank) { return rank == 0u ? uint16_t{ 0u } : static_cast<uint16_t>(40u + std::min(rank, 44u)); }

// The tags of a bot: the left one shows the rank, the right one a medal that goes with the class or with anybody.
TcDogTags bot_tags(uint32_t i, uint8_t cls, uint8_t team, uint8_t rank) {
    static constexpr uint8_t kClass[4][4] = { { 1u, 35u, 43u, 1u }, { 2u, 34u, 9u, 44u }, { 3u, 33u, 39u, 45u }, { 4u, 10u, 36u, 46u } };
    static constexpr uint8_t kAny[] = { 5u, 6u, 7u, 8u, 11u, 12u, 13u, 14u, 15u, 16u, 18u, 19u, 26u, 27u, 31u, 32u };
    const uint32_t h = ((i + 29u) * 2654435761u) >> 12u, kind = h % 10u, pick = (h >> 5u) & 15u;
    TcDogTags t;
    t.left = rank_tag(rank);
    if (kind < 4u) t.right = kClass[cls & 3u][pick & 3u];
    else if (kind < 8u) t.right = kAny[pick];
    else if (kind == 8u) t.right = UniformOf(team) == 2u ? 42u : 41u; // service in that army
    return t;
}

} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// Squads of four. A group of eight in the army is two of them; every third squad has a free place, and the player takes
// the last place of theirs.
// ---------------------------------------------------------------------------------------------------------------------

bool WarSimulation::Impl::tc_alone(uint32_t i) const {
    if (sides() > 2u) return tc_sits_out(i); // whoever has no squad there has no side
    const uint32_t room = std::max(tc_people_in(i & ~3u), (i >> 2) % 3u == 1u ? 1u : 0u);
    return (i & 3u) + std::min(room, 4u) >= 4u;
}

void WarSimulation::Impl::tc_count_people() {
    people_in_.assign((squads_end() + 3u) >> 2u, uint8_t{ 0u });
    for_people([&](const TcSeat& p) { if ((p.my_first_ >> 2u) < people_in_.size()) ++people_in_[p.my_first_ >> 2u]; });
}

// The person who leads this squad: whoever of them was in it first. Nobody where only bots are.
uint32_t WarSimulation::Impl::tc_led_by(uint32_t squad) const {
    if (squad == kTcNobody || (squad < bots() && tc_people_in(squad) == 0u)) return kTcNobody;
    uint32_t who = kTcNobody, since = 0u;
    for_people([&](const TcSeat& p) {
        if ((who != kTcNobody && p.joined_squad_ >= since) || tc_squad_of(p.who) != squad) return;
        who = p.who;
        since = p.joined_squad_;
    });
    return who;
}

// Where somebody begins who has not chosen a squad: with the other people of their side, as long as there is a place
int32_t WarSimulation::Impl::tc_free_group() const {
    for (int32_t nth = 0;; ++nth) {
        const uint32_t first = tc_group_first(tc_team_of(me_), static_cast<uint32_t>(nth));
        if (first == kTcNobody) return 0;
        if (tc_people_in(first) < (first == my_first_ ? 5u : 4u) && (first == my_first_ || !tc_private(first))) return nth;
    }
}

// The first soldier of the squad somebody belongs to, kTcNobody for those without one.
uint32_t WarSimulation::Impl::tc_squad_of(uint32_t who) const {
    if (who == kTcMe && !tc_home()) return kTcNobody;
    if (const TcSpy* const s = tc_company(who)) {
        if (const TcSeat* const p = seat_of(s->who)) return p->my_first_ != kTcNobody ? p->my_first_ : s->who; // a person keeps the squad they are in
        return kSpyCrew + (s == &spies_[1] ? 1u : 0u);
    }
    if (const TcSeat* const p = seat_of(who)) return p->my_group_ == kOwnSquad ? who : p->my_first_;
    if (who >= bots() || tc_alone(who)) return kTcNobody;
    return who & ~3u;
}

bool WarSimulation::Impl::tc_same_squad(uint32_t a, uint32_t b) const {
    const uint32_t s = tc_squad_of(a);
    return s != kTcNobody && s == tc_squad_of(b);
}

// The first bot of a squad leads it; where people are, one of them does. A spy gives nothing away.
bool WarSimulation::Impl::tc_leads(uint32_t i) const {
    if (guest_of(i) != nullptr) return tc_spy(i) == nullptr && tc_led_by(tc_squad_of(i)) == i;
    return (i & 3u) == 0u && tc_spy(i) == nullptr && tc_squad_of(i) == i && tc_led_by(i) == kTcNobody;
}

// What a comrade is so short of that everybody on their side sees it: 1 health, 2 ammunition. Nothing about the spy and their company.
uint8_t WarSimulation::Impl::tc_needs(uint32_t i) const {
    if (tc_[i].carries != TcCarries::All) return 0u;
    if (army_.health[i] < rules_->tags.needs_medic * army_.max_health[i]) return 1u;
    const TcEvaluatedShotBallistics& gun = tc_guns_[i];
    const float left = army_.ammo_clip[i] + static_cast<float>(tc_[i].reserve);
    return left < rules_->tags.needs_ammo * static_cast<float>(gun.mag_size + gun.MaxReserve()) ? 2u : 0u;
}

// Everybody in the squad that begins with this soldier.
uint32_t WarSimulation::Impl::tc_members(uint32_t first, std::array<uint32_t, 4>& out) const {
    uint32_t n = 0u;
    const auto company = [&](const TcSpy& s) { for (const uint32_t g : s.guests) if (g != kTcNobody && n < 4u && std::find(out.begin(), out.begin() + n, g) == out.begin() + n) out[n++] = g; }; // nobody twice
    if (first == kSpyCrew || first == kSpyCrew + 1u) {
        const TcSpy& s = spies_[first - kSpyCrew];
        if (s.who == kTcNobody || seat_of(s.who) != nullptr) return 0u;
        out[n++] = s.who;
        company(s);
        return n;
    }
    if (first == kTcNobody) return 0u;
    if (first < bots()) for (uint32_t i = first; i < std::min(bots(), first + 4u); ++i) if (tc_squad_of(i) == first) out[n++] = i;
    for_people([&](const TcSeat& p) { if (n < 4u && first == tc_squad_of(p.who)) out[n++] = p.who; });
    if (seat_of(first) != nullptr) for (const TcSpy& s : spies_) if (s.who == first) company(s);
    return n;
}

// The first soldier of a side's nth squad, kTcNobody: it has not got so many. First come those of the bots, then the spare ones.
uint32_t WarSimulation::Impl::tc_group_first(uint8_t team, uint32_t nth) const {
    const uint32_t side = static_cast<uint32_t>(SideIndex(team));
    const auto spare = [&](uint32_t k) { return k < spare_squads() ? spare_first() + 4u * (side + sides() * k) : kTcNobody; };
    if (sides() > 2u) {
        const uint32_t first = 4u * (side + kMaxSides * std::min(nth, kMaxSoldiers));
        return first < bots() ? first : spare(nth - tc_bot_squads(team));
    }
    for (uint32_t s = 0u; s * 8u < bots() && s < squads_.size(); ++s) {
        if (squads_[s].team != team) continue;
        if (nth < 2u) {
            const uint32_t first = s * 8u + nth * 4u;
            return first < bots() ? first : kTcNobody;
        }
        nth -= 2u;
    }
    return spare(nth);
}

// How many squads of bots a side has
uint32_t WarSimulation::Impl::tc_bot_squads(uint8_t team) const {
    uint32_t n = 0u;
    if (sides() > 2u) {
        for (uint32_t first = 4u * static_cast<uint32_t>(SideIndex(team)); first < bots(); first += 4u * kMaxSides) ++n;
    } else {
        for (uint32_t s = 0u; s * 8u < bots() && s < squads_.size(); ++s) n += squads_[s].team == team ? 2u : 0u;
    }
    return n;
}

// 1 = ALPHA, 0 = none.
uint8_t WarSimulation::Impl::tc_squad_id(uint32_t who) const {
    const uint32_t first = tc_squad_of(who);
    if (first == kTcNobody) return 0u;
    if (first == kSpyCrew || first == kSpyCrew + 1u) return kTcSpySquad;
    const uint8_t team = tc_team_of(who);
    const bool own = seat_of(first) != nullptr; // somebody has founded it
    uint32_t nth = 0u;
    if (!own && first >= bots()) nth = tc_bot_squads(team) + (first - spare_first()) / (4u * sides());
    else if (sides() > 2u) nth = own ? 0u : (first >> 2u) / kMaxSides;
    else if (own) {
        nth = tc_bot_squads(team) + spare_squads();
        for_people([&](const TcSeat& p) { nth += p.who < first && p.my_group_ == kOwnSquad && p.player_.team == team ? 1u : 0u; });
    } else {
        for (uint32_t s = 0u; s < first / 8u; ++s) if (squads_[s].team == team) nth += 2u;
        nth += (first >> 2) & 1u;
    }
    return static_cast<uint8_t>(std::min(255u, nth + 1u));
}

void WarSimulation::Impl::tc_find_squad() {
    const uint8_t team = tc_team_of(me_);
    const uint32_t before = my_first_;
    my_first_ = my_group_ >= 0 ? tc_group_first(team, static_cast<uint32_t>(my_group_)) : kTcNobody;
    if (my_group_ > 0 && my_first_ == kTcNobody) { // there are fewer squads than before
        my_group_ = tc_free_group();
        my_first_ = tc_group_first(team, static_cast<uint32_t>(my_group_));
    }
    if (my_first_ == before && people_in_.size() == static_cast<size_t>((squads_end() + 3u) >> 2u)) return;
    seat_->joined_squad_ = ++squads_joined_;
    keeps_private_ = false;
    tc_count_people();
}

// The squad screen: 1 join squad `id`, 2 leave, 3 found a new one, 4 whether others may join the one they lead.
void WarSimulation::Impl::tc_squad_op(uint8_t op, uint8_t id) {
    if (sides() > 2u && op != 1u) return; // in Squad Deathmatch everybody is in one
    if (op == 1u && id > 0u) {
        const uint32_t first = tc_group_first(tc_team_of(me_), id - 1u);
        std::array<uint32_t, 4> who{};
        const uint32_t people = tc_people_in(first); // where one of them is a bot goes to let another one in
        if (first == kTcNobody || first == my_first_ || (people > 0u ? people : tc_members(first, who)) >= 4u || tc_private(first)) return;
        my_group_ = static_cast<int32_t>(id) - 1;
    } else if (op == 2u) {
        my_group_ = kNoSquad;
    } else if (op == 3u) {
        my_group_ = kOwnSquad;
    } else {
        if (op == 4u && tc_led_by(tc_squad_of(me_)) == me_) keeps_private_ = id != 0u;
        return;
    }
    squad_order_timer_ = 0.0f; // the old squad's order ends
    tc_find_squad();
}

// ---------------------------------------------------------------------------------------------------------------------
// Going down and coming back
// ---------------------------------------------------------------------------------------------------------------------

// Before the player's tick: the side and the squad they want. Who is on the field keeps their side.
void WarSimulation::Impl::tc_player_wishes(const PlayerInputState& in) {
    const bool away = player_.menu_bg_mode || (!player_.player_alive && tc_of(me_).life == TcLife::Dead);
    deploy_screen_ = away && in.tc_side != 0u;
    if (deploy_screen_ && in.tc_side <= sides() && in.tc_side != tc_team_of(me_)) tc_goes_over(in.tc_side);
    watch_mate_ = deploy_screen_ ? in.tc_watch : -1;
    const bool nobody = spies_[player_.team == 2u ? 1u : 0u].who == kTcNobody; // to wait for the first one takes no place from anybody
    to_spy_ = deploy_screen_ && (house_.overrule_bots || (in.tc_to_spy == 1u && nobody)) ? in.tc_to_spy : uint8_t{ 0u };
    tc_find_squad();
    if (in.tc_squad_op != 0u) tc_squad_op(in.tc_squad_op, in.tc_squad_id);
}

// Who did it, for the card on the screen.
void WarSimulation::Impl::tc_note_killer(const TcHarm& h, bool head) {
    kill_card_ = TcKillCard{};
    killer_gone_ = false;
    gone_s_ = let_go_s_ = 0.0f;
    offer_by_ = kTcNobody;
    if (h.by >= army_.active_count || h.by == me_) { // the own grenade, a fall, the edge of the map
        const bool own = h.by == me_ && (h.arm.kind == TcArmKind::Gadget || h.arm.kind == TcArmKind::Grenade);
        kill_card_.active = true;
        kill_card_.own_fault = own || h.arm.kind == TcArmKind::GaveUp ? TcOwnFault::Suicide : TcOwnFault::BadLuck;
        kill_card_.tags.left = rank_tag(tc_rank_of(me_));
        put(kill_card_.name, tc_name_of(me_));
        return;
    }
    const uint32_t k = h.by;
    kill_card_.active = true;
    put(kill_card_.name, tc_name_of(k));
    if (const Thinker* const t = thinkers_.empty() ? nullptr : tc_thinker(k)) put(kill_card_.model, TcModelText(t->card.model, t->card.effort));
    kill_card_.team = army_.team[k];
    kill_card_.cls = static_cast<uint8_t>(KitToTcSoldierClass(static_cast<KitId>(army_.kit_id[k])));
    kill_card_.rank = tc_rank_of(k);
    if (seat_of(k) != nullptr) kill_card_.tags.left = rank_tag(kill_card_.rank);
    else kill_card_.tags = bot_tags(k, kill_card_.cls, kill_card_.team, kill_card_.rank);
    if (tc_spy(k)) kill_card_.tags.kind = TcTagKind::Spy;
    put(kill_card_.weapon, tc_arm_name(h.arm));
    if (h.arm.kind == TcArmKind::Gun) {
        const KitLoadoutSelection sel = GearSelection(army_.gear[k]);
        kill_card_.primary_weapon_id = static_cast<uint8_t>(h.arm.id);
        put(kill_card_.attachments, FormatAttachmentSummary(sel));
        kill_card_.optic = static_cast<uint8_t>(sel.optic);
        kill_card_.slot2 = static_cast<uint8_t>(sel.underbarrel);
        kill_card_.slot3 = static_cast<uint8_t>(sel.barrel);
    }
    kill_card_.hp = army_.alive[k] != 0u ? 100.0f * saturate(army_.health[k] / std::max(1.0f, army_.max_health[k])) : 0.0f;
    kill_card_.dist_m = distance(tc_feet_of(k), player_.death_pos);
    kill_card_.headshot = head;
}

// A medic has used the defibrillator on the player, who decides whether to get up.
void WarSimulation::Impl::tc_offer(uint32_t by) {
    if (!tc_can_be_revived(me_) || offer_by_ != kTcNobody) return;
    offer_by_ = by;
    offer_s_ = 0.0f;
    tc_say(by, TcVoice::Reviving);
    tc_gadget_sound("defib_zap", player_.death_pos, KitGadgetId::Defibrillator, 0.95f, by);
    AudioEvent ev;
    ev.type = SoundEventType::MedicRevive;
    ev.pos = player_.death_pos;
    ev.volume = 0.95f;
    ev.is_player = true;
    ev.team = tc_team_of(me_);
    frame_audio_.push_back(std::move(ev));
}

// The player's tick on the floor: [SPACE] takes a medic's help, holding [E] lets go, both as in TC. TC says so again and again
// until they have decided. While nobody helps holding [SPACE] lets go as well.
void WarSimulation::Impl::tc_player_down(float dt, const PlayerInputState& in) {
    const bool pressed = !std::exchange(down_jump_, in.jump) && in.jump; // the key has just gone down
    // Neither on the floor nor in the middle of a takedown is there a [Q] to offer
    if ((tc_of(me_).life != TcLife::Alive || tc_of(me_).scene >= 0) && tc_hint_tip_ == tooltip_.number) tooltip_.life_sec = std::min(tooltip_.life_sec, tooltip_.age_sec);
    if (tc_of(me_).life != TcLife::Down) {
        offer_by_ = kTcNobody;
        let_go_s_ = 0.0f;
        return;
    }
    const bool offered = offer_by_ != kTcNobody;
    if (offered && pressed) {
        const uint32_t by = offer_by_;
        offer_by_ = kTcNobody;
        tooltip_.life_sec = std::min(tooltip_.life_sec, tooltip_.age_sec);
        tc_revive(me_, by);
        tc_say(by, TcVoice::Healing);
        player_.tc.jump_before = true; // the key has done its work
        player_.tc.let_go = false;
        return;
    }
    if (offered && (offer_s_ += dt) >= 1.0f) { // there for a second, gone for a second
        offer_s_ -= 2.0f;
        tc_tip(1.0f, "SPACE", "ID_H_MES_SOLDIERS_ACCEPT_REVIVE", "ACCEPT REVIVE", "E", "ID_H_MES_SOLDIERS_HOLD_TO_RESPAWN", "HOLD TO RESPAWN");
    }
    let_go_s_ = (in.interact_held || (in.jump && !offered)) && tc_of(me_).since_down > 0.5f ? let_go_s_ + dt : 0.0f;
    if (let_go_s_ >= kLetGo || in.tc_give_up) tc_die(me_);
}

// What the deploy screen of a mode without cameras shows: the flag chosen there or the base of one's own side, in Rush the stage.
void WarSimulation::Impl::tc_view_of_chosen(std::vector<TcView>& out) const {
    const TcConquestRules& c = rules_->conquest;
    const int side = tc_team_of(me_) == 2u ? 1 : 0;
    if (IsRushMode(match_config_.mode)) {
        const std::vector<TcRushStage>& stages = (match_config_.mode == GameMode::Rush ? rules_->rush : rules_->squad_rush).stages;
        if (!stages.empty()) out.push_back(stages[std::min<size_t>(rush_sector_, stages.size() - 1u)].seen[side]);
        if (!out.empty() && out[0].priority == 0) out.clear();
        return;
    }
    if (match_config_.mode != GameMode::Conquest) return;
    const size_t flag = watch_mate_ <= -2 && !round_over_ ? static_cast<size_t>(-2 - watch_mate_) : c.flags.size();
    const TcView& v = flag < c.flags.size() ? c.flags[flag].seen[side] : c.base_seen[side];
    if (v.priority > 0) out.push_back(v);
}

// TC's view of the ground the mode is about.
bool WarSimulation::Impl::tc_watch_map() {
    const TcViews& v = rules_->views;
    const std::vector<TcView>* views = &v.any;
    size_t pick = match_config_.mode == GameMode::TeamDeathmatch ? 1u : 0u;
    if (match_config_.mode == GameMode::Rush) views = &v.rush;
    else if (match_config_.mode == GameMode::SquadRush) views = &v.squad_rush;
    else if (match_config_.mode == GameMode::Domination) views = v.domination.empty() ? &v.any : &v.domination;
    else if (!IsDeathmatchMode(match_config_.mode)) views = &v.conquest;
    else if (match_config_.mode == GameMode::SquadDeathmatch && !v.squad_deathmatch.empty()) views = &v.squad_deathmatch;
    if (match_config_.mode == GameMode::Rush && rush_sector_ > 0u) {
        for (size_t k = 0u; k < views->size(); ++k) if ((*views)[k].priority > 1) pick = k;
    }
    if (match_config_.mode == GameMode::SquadDeathmatch && pick < views->size() && !v.rush.empty()) {
        const Vec3& at = (*views)[pick].pos;
        float ground = at.y;
        collider_.SampleSupportHeight(terrain_, at.x, at.z, at.y, 0.0f, &ground);
        if (at.y < ground) views = &v.rush; // Metro has none for this mode, and the one for all the others lies under the park. Rush begins in the same park.
    }
    std::vector<TcView> seen; // most maps show the flag or the base one has chosen; Operation Metro has a camera for everything
    if (views->empty() && views != &v.any) tc_view_of_chosen(seen);
    if (!seen.empty()) views = &seen;
    if (views->empty()) views = v.any.empty() ? &lookout_ : &v.any;
    if (views->empty()) return false;
    if (pick >= views->size()) pick = 0u; // Ziba Tower and Donya Fortress have a single one for both deathmatches
    player_.tc.watch = TcPlayerState::Watch::View;
    player_.tc.watch_at = (*views)[pick].pos;
    player_.tc.watch_dir = (*views)[pick].dir;
    return true;
}

// Clocks and the camera of somebody who is not on the field.
void WarSimulation::Impl::tc_player_waits(float dt) {
    const TcSoldier& me = tc_of(me_);
    led_s_ += dt;
    if (const uint32_t squad = tc_squad_of(me_); tc_is_up(me_) && !player_.menu_bg_mode && squad != kTcNobody && led_ != std::pair{ round_, squad } && (tc_home() || tc_leads(me_))) {
        led_ = { round_, squad };
        if (squad == me_ || squad < kSpyCrew) led_s_ = 0.0f; // a spy's company follows the spy
    }
    const float over_the_body = house_.quick_respawn ? kQuickBack : kOverTheBody;
    if (!player_.menu_bg_mode && !player_.player_alive) {
        const bool down = me.life == TcLife::Down;
        gone_s_ = down ? 0.0f : gone_s_ + dt;
        const float over_it = std::max(0.0f, over_the_body - gone_s_);
        // The page for deploying does not open by itself for whoever looks around with the free camera, but their time runs like anybody's
        if (!player_.free_cam) player_.death_timer = down ? std::max(0.05f, me.down_left) : over_it;
        // In TC it is 15 s from going down, however early one gives up
        player_.respawn_delay = std::max(0.0f, tc_respawn_s() - me.since_down);
        if (house_.quick_respawn && !down) player_.respawn_delay = std::min(player_.respawn_delay, over_it);
    }

    TcPlayerState& b = player_.tc;
    b.watch = TcPlayerState::Watch::None;
    if (player_.free_cam) return;
    // Behind the results: once the picture is gone nobody looks through their own eyes any more
    if (round_over_ && !player_.menu_bg_mode && match_.over_s >= rules_->round_end.white_s + rules_->round_end.black_s && tc_watch_map()) return;
    if (player_.player_alive && !player_.menu_bg_mode) return;
    const auto look_at = [&](uint32_t who, TcPlayerState::Watch how) {
        b.watch = how;
        b.watch_at = tc_feet_of(who);
        b.watch_yaw = army_.yaw[who];
        b.watch_eye = rules_->movement.eye[tc_stance_of(who)];
    };
    // The comrade they are about to join
    if (watch_mate_ >= 0 && static_cast<uint32_t>(watch_mate_) < army_.active_count) {
        const uint32_t mate = static_cast<uint32_t>(watch_mate_);
        if (tc_on_the_field(mate) && tc_team_of(mate) == tc_team_of(me_)) return look_at(mate, TcPlayerState::Watch::Comrade);
    }
    // The flag they are about to come in at, on a map that has a view of it
    if (watch_mate_ <= -2 && deploy_screen_ && match_config_.mode == GameMode::Conquest && rules_->views.conquest.empty() && tc_watch_map()) return;
    // Before the first deployment
    if (player_.menu_bg_mode) {
        if (deploy_screen_) tc_watch_map();
        return;
    }
    // Whoever brought them down, as long as they live
    if (gone_s_ < over_the_body || killer_gone_ || !rule(TcRule::KillCam)) return;
    if (me.killer < army_.active_count && tc_on_the_field(me.killer)) look_at(me.killer, TcPlayerState::Watch::Killer);
    else killer_gone_ = true;
}

// ---------------------------------------------------------------------------------------------------------------------
// The wheel of calls, and orders for the squad
// ---------------------------------------------------------------------------------------------------------------------

void WarSimulation::Impl::tc_call(uint8_t call) {
    switch (call) {
    case 1u:
        tc_say(me_, TcVoice::Moving);
        break;
    case 2u:
        tc_say(me_, TcVoice::NeedBackup);
        break;
    case 3u:
        tc_say(me_, TcVoice::Affirmative);
        break;
    case 4u:
        tc_say(me_, TcVoice::Thanks);
        break;
    case 5u:
        tc_say(me_, TcVoice::NeedMedic);
        tc_ask_for(me_, KitGadgetId::MedkitBag);
        break;
    case 6u:
        tc_say(me_, TcVoice::FollowMe);
        break;
    case 7u:
        tc_say(me_, TcVoice::NeedPickup);
        break;
    case 8u:
        tc_say(me_, TcVoice::Negative);
        break;
    case 9u:
        tc_say(me_, TcVoice::Sorry);
        break;
    case 10u:
        tc_say(me_, TcVoice::NeedAmmo);
        tc_ask_for(me_, KitGadgetId::AmmoBox);
        break;
    default: break; // 0 is a spot, 11 an order
    }
}

// The leader points at an objective, and the squad makes it theirs. What to do there follows from who holds it.
void WarSimulation::Impl::tc_give_order(SquadOrderType type) {
    if (type == SquadOrderType::None || !tc_is_up(me_) || my_first_ == kTcNobody || round_over_) return;
    if (const uint32_t leader = tc_led_by(my_first_); leader != kTcNobody && leader != me_) return; // not theirs to say
    const uint8_t team = tc_team_of(me_);
    SquadOrderState order;
    order.type = type;
    uint32_t goal = RuntimeNavGraph::kInvalidNode;
    if (type == SquadOrderType::FollowMe) {
        order.target_pos = player_.pos;
        put(order.target_name, "FOLLOW ME");
        goal = nav_.find_nearest_node_3d(player_.pos.x, player_.pos.y, player_.pos.z, true);
    } else {
        Vec3 from{}, dir{};
        get_player_aim_ray(from, dir);
        float best = 1e30f;
        const auto closer = [&](const Vec3& at) { // to the cross, and to the player if two are
            const Vec3 to = at + Vec3{ 0.0f, 1.5f, 0.0f } - from;
            const float d = length(to), off = std::acos(clamp_val(dot(to, dir) / std::max(0.1f, d), -1.0f, 1.0f));
            const float score = off * 90.0f + d * 0.15f;
            if (score >= best) return false;
            best = score;
            return true;
        };
        if (IsRushMode(match_config_.mode)) {
            for (uint32_t m = 0u; m < rush_mcom_count_; ++m) {
                const RushMcomState& c = rush_mcoms_[m].state;
                if (c.sector != rush_sector_ || c.state == 2u || !tc_base_open() || !closer(c.pos)) continue;
                order.type = team == 1u ? SquadOrderType::AttackFlag : SquadOrderType::DefendFlag;
                order.target_pos = c.pos;
                goal = rush_mcoms_[m].nav_node;
                put(order.target_name, std::string("OBJECTIVE ") + static_cast<char>('A' + c.index));
            }
        } else if (!IsDeathmatchMode(match_config_.mode)) {
            for (size_t c = 0u; c < cps_.size(); ++c) {
                const RuntimeControlPoint& cp = cps_[c];
                if (cp.def.unable_to_change_team || !closer(cp.def.pos)) continue;
                order.type = cp.owner_team == static_cast<int32_t>(team) ? SquadOrderType::DefendFlag : SquadOrderType::AttackFlag;
                order.target_pos = cp.def.pos;
                order.target_cp_idx = static_cast<int32_t>(c);
                goal = cp.nav_node;
                put(order.target_name, cp.def.name);
            }
        }
        if (goal == RuntimeNavGraph::kInvalidNode) return;
        tc_say(me_, order.type == SquadOrderType::AttackFlag ? TcVoice::AttackOrder : TcVoice::DefendOrder);
    }
    order.banner_timer = 5.0f;
    std::array<uint32_t, 4> who{};
    const uint32_t n = tc_members(my_first_, who);
    for (uint32_t k = 0u; k < n; ++k) {
        if (seat_of(who[k]) != nullptr) continue;
        ++order.obeying_count;
        army_.wp_count[who[k]] = army_.wp_index[who[k]] = 0u;
        army_.hold_spot[who[k]] = 0xFFu;
        army_.repath_cooldown[who[k]] = 0u;
        if (Thinker* const t = tc_thinker(who[k])) tc_thinker_ordered(*t, order);
    }
    squad_order_ = order;
    squad_order_timer_ = kOrderStands;
    squad_order_goal_nav_ = goal;
}

// Orders reach whoever comes back into the game, too, and end when there is nothing left to do.
void WarSimulation::Impl::tc_keep_order(float dt) {
    if (squad_order_.type == SquadOrderType::None) return;
    squad_order_.banner_timer = std::max(0.0f, squad_order_.banner_timer - dt);
    squad_order_timer_ -= dt;
    if (tc_home()) std::fill(army_.squad_ordered.begin(), army_.squad_ordered.begin() + army_.active_count, uint8_t{ 0u });
    const uint32_t leader = tc_led_by(my_first_);
    if (squad_order_timer_ <= 0.0f || round_over_ || my_first_ == kTcNobody || player_.menu_bg_mode || (leader != kTcNobody && leader != me_)) {
        squad_order_ = SquadOrderState{};
        squad_order_goal_nav_ = RuntimeNavGraph::kInvalidNode;
        return;
    }
    if (squad_order_.type == SquadOrderType::FollowMe) {
        squad_order_.target_pos = player_.pos;
        if (sim_tick_ % 20u == 0u && tc_on_the_field(me_)) {
            const uint32_t node = squad_order_goal_nav_;
            if (node >= nav_.num_nodes() || distance_sq(player_.pos, { nav_.node_x[node], nav_.node_y[node], nav_.node_z[node] }) > 9.0f) {
                squad_order_goal_nav_ = nav_.find_nearest_node_3d(player_.pos.x, player_.pos.y, player_.pos.z, true);
            }
        }
    } else if (squad_order_.target_cp_idx >= 0) {
        const bool ours = static_cast<size_t>(squad_order_.target_cp_idx) < cps_.size() &&
                          cps_[static_cast<size_t>(squad_order_.target_cp_idx)].owner_team == static_cast<int32_t>(tc_team_of(me_));
        if (ours && squad_order_.type == SquadOrderType::AttackFlag) squad_order_timer_ = 0.0f;   // done
        if (!ours) squad_order_.type = SquadOrderType::AttackFlag;                                // lost: take it back
    } else {
        bool stands = false;
        for (uint32_t m = 0u; m < rush_mcom_count_; ++m) {
            const RuntimeRushMcom& rm = rush_mcoms_[m];
            stands = stands || (rm.nav_node == squad_order_goal_nav_ && rm.state.sector == rush_sector_ && rm.state.state != 2u);
        }
        if (!stands) squad_order_timer_ = 0.0f;
    }
    std::array<uint32_t, 4> who{};
    const uint32_t n = tc_members(my_first_, who);
    const uint8_t mine = tc_home() ? uint8_t{ 1u } : static_cast<uint8_t>(1u + me_ - guest_first_); // see tc_boss
    for (uint32_t k = 0u; k < n; ++k) if (seat_of(who[k]) == nullptr && army_.alive[who[k]] != 0u && !tc_[who[k]].led) army_.squad_ordered[who[k]] = mine;
}

// Somebody did what the leader of their squad has said: at this flag, or (flag below 0) at the station with this place.
void WarSimulation::Impl::tc_order_followed(uint32_t who, bool attack, int32_t flag, uint32_t station) {
    for_people([&](const TcSeat& p) {
        if ((flag >= 0 ? p.squad_order_.target_cp_idx != flag : p.squad_order_goal_nav_ != station) || !tc_same_squad(who, p.who)) return;
        tc_score(who, attack ? TcScore::OrderAttack : TcScore::OrderDefend);
        if (who != p.who) tc_score(p.who, attack ? TcScore::OrderAttackFollowed : TcScore::OrderDefendFollowed);
    });
}

// ---------------------------------------------------------------------------------------------------------------------
// The score board, a few times a second
// ---------------------------------------------------------------------------------------------------------------------

void WarSimulation::Impl::tc_update_board() {
    const uint32_t turn = me_ == kTcMe ? 0u : me_ - guest_first_; // not everybody's at once
    if (!tc_match() || ((sim_tick_ + turn) % 10u != 0u && !(round_over_ && match_.over_s <= 0.0f))) return;
    struct Entry { int32_t score; uint32_t kills, deaths, who; };
    static thread_local std::vector<Entry> all;
    const auto before = [](const Entry& a, const Entry& b) {
        if (a.score != b.score) return a.score > b.score;
        if (a.kills != b.kills) return a.kills > b.kills;
        if (a.deaths != b.deaths) return a.deaths < b.deaths;
        return a.who > b.who; // the player before the bots
    };
    // In Gun Master the list of weapons comes before the points
    const auto counts = [&](uint32_t who) {
        const int32_t score = tc_of(who).score;
        if (!tc_gun_master()) return score;
        const TcGunStep& g = gun_steps_[tc_slot(who)];
        return (static_cast<int32_t>(g.level) * 64 + std::min<int32_t>(g.kills, 63)) * 100000 + std::min(score, 99999);
    };
    const auto row_of = [&](const Entry& e, size_t place) {
        const bool me = e.who == me_;
        const TcSeat* const person = seat_of(e.who);
        TcScoreRow row;
        put(row.name, tc_name_of(e.who));
        put(row.clan, tc_clan_of(e.who));
        row.place = static_cast<uint16_t>(std::min<size_t>(0xFFFFu, place));
        row.team = tc_team_of(e.who);
        row.squad = tc_squad_id(e.who);
        row.cls = static_cast<uint8_t>(KitToTcSoldierClass(me ? player_.kit : static_cast<KitId>(army_.kit_id[e.who])));
        row.rank = tc_rank_of(e.who);
        row.alive = me ? tc_is_up(me_) : army_.alive[e.who] != 0u;
        row.is_you = me;
        row.is_human = person != nullptr;
        row.is_ai = !thinkers_.empty() && tc_thinker(e.who) != nullptr;
        row.in_your_squad = me || tc_same_squad(e.who, me_);
        row.kills = static_cast<uint16_t>(std::min(65535u, e.kills));
        row.deaths = static_cast<uint16_t>(std::min(65535u, e.deaths));
        row.ping = person ? person->ping_ : bot_ping(e.who, row.name, static_cast<uint32_t>(match_.time_s));
        row.score = tc_of(e.who).score;
        if (tc_gun_master()) row.level = static_cast<uint8_t>(gun_steps_[tc_slot(e.who)].level + 1u);
        return row;
    };
    board_.clear();
    std::vector<Entry> aces;
    for (uint8_t team = 1u; team <= sides(); ++team) {
        all.clear();
        for (uint32_t i = 0u; i < army_.active_count; ++i) if (army_.team[i] == team && tc_somebody(i) && (army_.alive[i] != 0u || !tc_sits_out(i))) all.push_back({ counts(i), army_.kills[i], army_.deaths[i], i });
        if (me_ >= army_.active_count && tc_team_of(me_) == team) {
            all.push_back({ counts(me_), static_cast<uint32_t>(std::max(0, player_.kills)), static_cast<uint32_t>(std::max(0, player_.deaths)), me_ });
        }
        const size_t n = std::min(all.size(), sides() > 2u ? kBoardRows / 2u : kBoardRows);
        std::partial_sort(all.begin(), all.begin() + static_cast<std::ptrdiff_t>(n), all.end(), before);
        size_t own_place = 0u;
        for (size_t k = n; k < all.size(); ++k) {
            if (all[k].who != me_ || n == 0u) continue;
            own_place = 1u + static_cast<size_t>(std::count_if(all.begin(), all.end(), [&](const Entry& e) { return before(e, all[k]); }));
            std::swap(all[k], all[n - 1u]); // always on the board
            break;
        }
        for (size_t k = 0u; k < n; ++k) {
            const Entry& e = all[k];
            if (k < 3u) aces.push_back(e);
            board_.push_back(row_of(e, e.who == me_ && own_place != 0u ? own_place : k + 1u));
        }
        if (tc_team_of(me_) != team) continue;
        // Whoever is on the squad page
        squad_board_.clear();
        for (const Entry& e : all) {
            const uint8_t squad = tc_squad_id(e.who);
            if (squad != 0u && (squad <= kSquadsShown || tc_same_squad(e.who, me_) || e.who == me_)) squad_board_.push_back(row_of(e, 0u));
        }
        std::sort(squad_board_.begin(), squad_board_.end(), [](const TcScoreRow& a, const TcScoreRow& b) {
            if (a.in_your_squad != b.in_your_squad) return a.in_your_squad;
            if (a.squad != b.squad) return a.squad < b.squad;
            if (a.score != b.score) return a.score > b.score;
            return std::strcmp(a.name, b.name) < 0;
        });
    }

    std::sort(aces.begin(), aces.end(), before);
    round_end_ = TcRoundEnd{};
    for (size_t k = 0u; k < std::min<size_t>(3u, aces.size()); ++k) {
        put(round_end_.ace_name[k], tc_name_of(aces[k].who));
        round_end_.ace_score[k] = tc_of(aces[k].who).score;
    }
    if (!round_over_) return;
    // The best squad of the winners
    const uint8_t side = winner_team_ >= 1u && winner_team_ <= sides() ? static_cast<uint8_t>(winner_team_) : tc_team_of(me_);
    uint32_t best = kTcNobody;
    const auto count = [&](uint32_t first) {
        std::array<uint32_t, 4> who{};
        const uint32_t n = tc_members(first, who);
        int32_t sum = 0;
        for (uint32_t k = 0u; k < n; ++k) sum += tc_of(who[k]).score;
        if (sum <= round_end_.best_squad_score) return;
        round_end_.best_squad_score = sum;
        best = who[0];
    };
    for (uint32_t first = 0u; first < bots(); first += 4u) if (army_.team[first] == side) count(first);
    for_people([&](const TcSeat& p) { if (p.my_group_ == kOwnSquad && tc_team_of(p.who) == side) count(p.who); });
    if (best != kTcNobody) put(round_end_.best_squad, sides() > 2u ? std::string(squad_side_name(side)) + (tc_squad_id(best) > 1u ? " " + std::to_string(tc_squad_id(best)) : "") : std::string(TcSquadLabel(tc_squad_id(best))));
    int32_t place = -1;
    for (size_t k = 0u; k < std::min<size_t>(3u, aces.size()); ++k) if (aces[k].who == me_) place = static_cast<int32_t>(k);
    tc_count_round(place, best != kTcNobody && (best == me_ || tc_same_squad(best, me_)));
    tc_fill_awards(round_end_);
    tc_fill_tracks(round_end_);
    tc_fill_tally(round_end_);
}

// ---------------------------------------------------------------------------------------------------------------------
// The picture's part
// ---------------------------------------------------------------------------------------------------------------------

// Where the player may deploy.
void WarSimulation::Impl::tc_fill_spawns(TcMatchHud& m) const {
    const uint8_t team = tc_team_of(me_);
    const char* closed = round_over_ ? "ROUND OVER" : (tc_may_deploy(team) ? nullptr : (tc_bombers_come() && team == 2u ? "AIR STRIKE" : "NO TICKETS"));
    const auto add = [&](TcSpawnKind kind, int32_t ref, const std::string& label, const Vec3& at, const char* why_not) {
        TcSpawnOption o;
        o.kind = kind;
        o.ref = ref;
        o.pos = at;
        put(o.label, label);
        if (closed) why_not = closed;
        o.available = why_not == nullptr;
        if (why_not) put(o.reason, why_not);
        m.spawns.push_back(o);
    };
    const std::string base = std::string(side_name(team)) + " BASE";
    const char* const anywhere = assets::TcUiText("ID_H_MP_DM_RANDOMSPAWN", "RANDOM SPAWN POINT");
    if (IsDeathmatchMode(match_config_.mode)) { // TC decides where one appears
        const Vec2 mid = tc_deathmatch().combat.Center();
        add(TcSpawnKind::Base, -1, anywhere, { mid.x, 64.0f, mid.y }, nullptr);
        return;
    }
    if (tc_anywhere()) { // in Domination as well, but one can join a comrade; the base is only a sign on the map
        add(TcSpawnKind::Base, -1, anywhere, tc_base(SideIndex(team)), nullptr);
    } else if (IsRushMode(match_config_.mode)) {
        for (const TcSpawnPlace& pl : tc_places_) {
            if (pl.spots.empty() || (pl.team != 0u && pl.team != team)) continue;
            add(TcSpawnKind::Base, -1, base, pl.spots.front().pos, nullptr);
            break;
        }
    } else {
        for (size_t c = 0u; c < cps_.size(); ++c) {
            const RuntimeControlPoint& cp = cps_[c];
            const bool own = cp.owner_team == static_cast<int32_t>(team);
            if (cp.def.unable_to_change_team) {
                if (own) add(TcSpawnKind::Base, static_cast<int32_t>(c), base, cp.def.pos, nullptr);
            } else {
                add(TcSpawnKind::Flag, static_cast<int32_t>(c), cp.def.name, cp.def.pos, own ? nullptr : (cp.owner_team == 0 ? "NOT HELD" : "ENEMY HOLDS IT"));
            }
        }
    }
    std::array<uint32_t, 4> who{};
    const uint32_t n = tc_members(my_first_, who);
    for (uint32_t k = 0u; k < n; ++k) {
        if (who[k] == me_) continue;
        const TcLife life = tc_[who[k]].life;
        const char* why_not = nullptr;
        if (match_.hold || match_.preround_s > 0.0f) why_not = "ROUND STARTS";
        else if (army_.alive[who[k]] == 0u) why_not = life == TcLife::Down ? "DOWN" : "DEAD";
        else if (rule(TcRule::LeaderSpawn) && !tc_squad_starts_at(who[k])) why_not = "ONLY ON THE LEADER";
        else if (const uint32_t vi = wheels_.empty() ? kNoWheel : tc_wheel_of(who[k]); vi != kNoWheel) { // into a seat next to them
            if (!tc_may_start_in(vi, team)) why_not = "NO FREE SEAT";
        } else if (!tc_can_join(who[k])) {
            why_not = tc_no_squad_spawn(who[k]) ? "TOO FAR OUT" : "CLIMBING";
        }
        add(TcSpawnKind::SquadMate, static_cast<int32_t>(who[k]), tc_name_of(who[k]), tc_feet_of(who[k]), why_not);
    }
    for (const TcThing& t : tc_things_) {
        if (t.kind != KitGadgetId::RadioBeacon || t.fake || !t.resting || t.health <= 0.0f || (t.owner != me_ && !tc_same_squad(t.owner, me_))) continue;
        add(TcSpawnKind::Beacon, static_cast<int32_t>(t.id), "RADIO BEACON", t.pos, nullptr);
    }
    if (!wheels_.empty()) tc_fill_wheel_spawns([&](int32_t ref, const std::string& label, const Vec3& at, const char* why_not) { add(TcSpawnKind::Vehicle, ref, label, at, why_not); });
    // The spy of the side and the beacon they may have left somewhere: open at any time, as long as there is a place with them
    const TcSpy& s = spies_[team == 2u ? 1u : 0u];
    if (!tc_has_spies() || !spy_guests_ || s.who == me_) return;
    if (s.who >= army_.active_count || !tc_is_up(s.who)) { // one can wait for the next one
        add(TcSpawnKind::Spy, -1, "SPY", tc_base(SideIndex(team)), "NOBODY TO JOIN YET");
        m.spawns.back().wait = !closed;
        return;
    }
    const char* const full = std::find(s.guests.begin(), s.guests.end(), kTcNobody) == s.guests.end() ? "SQUAD IS FULL" : nullptr;
    add(TcSpawnKind::Spy, static_cast<int32_t>(s.who), "SPY " + tc_name_of(s.who), tc_feet_of(s.who), full);
    m.spawns.back().wait = full && !closed && house_.overrule_bots;
    if (const TcThing* const t = tc_spy_beacon(s); t != nullptr && t->resting) {
        add(TcSpawnKind::SpyBeacon, static_cast<int32_t>(t->id), "THE SPY'S BEACON", t->pos, full);
        m.spawns.back().wait = full && !closed && house_.overrule_bots;
    }
}

// How the player gets on as a spy, or with one
void WarSimulation::Impl::tc_fill_spy(TcMatchHud& m) const {
    TcSpyHud& h = m.spy;
    h.allowed = tc_has_spies();
    if (!h.allowed) return;
    const TcSpy& s = spies_[tc_team_of(me_) == 2u ? 1u : 0u];
    const TcSoldier& me = tc_of(me_);
    if (s.who < army_.active_count) put(h.who, tc_name_of(s.who));
    h.overrule = house_.overrule_bots;
    h.on = s.who == me_ && tc_is_up(me_);
    h.company = !h.on && me.uniform != 0u && tc_is_up(me_);
    h.covered = me.masked;
    if (me.masked && me.checked_by < army_.active_count && tc_is_up(me_)) {
        const Vec3 p = tc_feet_of(me.checked_by), at = tc_feet_of(me_);
        h.doubter_m = flat_distance(p, at);
        h.doubter_deg = rad_to_deg(wrap_angle(std::atan2(p.x - at.x, p.z - at.z) - player_.yaw));
    }
    if (h.company) if (const TcSpy* const g = tc_stabber(me_)) {
        h.wonder01 = me.masked ? saturate(g->open_s / kSpyOpenS) : 0.0f;
        h.back_sec = me.masked || !guests_recover_ ? 0.0f : std::max(0.0f, kCoverBack - g->unseen_s);
    }
    if (!h.on) return;
    h.beacon = s.beacon != 0u;
    h.beacon_left = s.beacon_left;
    h.guests = static_cast<uint8_t>(s.guests.size() - static_cast<size_t>(std::count(s.guests.begin(), s.guests.end(), kTcNobody)));
    h.wonder01 = s.covered ? saturate(s.open_s / kSpyOpenS) : 0.0f;
    h.back_sec = s.covered ? 0.0f : std::max(0.0f, kCoverBack - s.unseen_s);
    if (s.as != kTcNobody) put(h.as, tc_name_of(s.as));
}

// The flag the player stands at.
void WarSimulation::Impl::tc_fill_capture(TcMatchHud& m) const {
    const uint8_t zone = tc_of(me_).zone;
    if (zone >= cps_.size() || cps_[zone].def.unable_to_change_team || !tc_on_the_field(me_) || IsRushMode(match_config_.mode) || IsDeathmatchMode(match_config_.mode)) return;
    const RuntimeControlPoint& cp = cps_[zone];
    const uint8_t team = tc_team_of(me_);
    const int32_t mates = team == 1u ? cp.team1_count : cp.team2_count, foes = team == 1u ? cp.team2_count : cp.team1_count;
    const float up = team == 1u ? cp.capture_progress : -cp.capture_progress; // from our side: -1 theirs .. 1 ours
    m.capture_cp = static_cast<int8_t>(zone);
    m.capture01 = std::fabs(up);
    m.capture_team = up == 0.0f ? (mates >= foes ? team : static_cast<uint8_t>(3u - team)) : (up > 0.0f ? team : static_cast<uint8_t>(3u - team));
    m.capture_friends = static_cast<uint8_t>(std::min(255, mates));
    m.capture_enemies = static_cast<uint8_t>(std::min(255, foes));
    if (mates == foes) m.capture_state = TcCaptureState::Contested;
    else if (foes > mates) m.capture_state = TcCaptureState::Losing;
    else if (up >= 1.0f && cp.owner_team == static_cast<int32_t>(team)) m.capture_state = TcCaptureState::Held;
    else m.capture_state = up < 0.0f ? TcCaptureState::Neutralizing : TcCaptureState::Capturing;
}

void WarSimulation::Impl::tc_fill_squad(TcMatchHud& m) const {
    m.squad_id = tc_squad_id(me_);
    if (m.squad_id != 0u) put(m.squad_name, TcSquadLabel(m.squad_id));
    if (sides() > 2u) put(m.squad_name, std::string(squad_side_name(tc_team_of(me_))) + (m.squad_id > 1u ? " " + std::to_string(m.squad_id) : ""));
    std::array<uint32_t, 4> who{};
    const uint32_t n = tc_members(tc_squad_of(me_), who), leader = tc_led_by(tc_squad_of(me_));
    if (n == 4u && std::find(who.begin(), who.end(), me_) == who.end()) { // a spy with company: there are more of them than the list has room for
        const auto bot = std::find_if(who.rbegin(), who.rend(), [&](uint32_t w) { return w < bots(); });
        (bot != who.rend() ? *bot : who[3]) = me_;
    }
    std::stable_partition(who.begin(), who.begin() + n, [leader](uint32_t w) { return w == leader; }); // first
    for (uint32_t k = 0u; k < n; ++k) {
        const bool me = who[k] == me_;
        const TcSoldier& s = tc_of(who[k]);
        TcSquadMate q;
        put(q.name, tc_name_of(who[k]));
        q.soldier = me ? -1 : static_cast<int32_t>(who[k]);
        q.cls = static_cast<uint8_t>(KitToTcSoldierClass(me ? player_.kit : static_cast<KitId>(army_.kit_id[who[k]])));
        const uint32_t vi = wheels_.empty() ? kNoWheel : tc_wheel_of(who[k]);
        q.rides = vi == kNoWheel ? uint8_t{ 0u } : vi == tc_wheel_of(me_) ? uint8_t{ 2u } : uint8_t{ 1u };
        q.life = q.rides != 0u || tc_is_up(who[k]) ? TcLifeState::Alive : (s.life == TcLife::Down ? TcLifeState::ManDown : TcLifeState::Dead);
        q.spec = me ? SanitizeKitLoadout(player_.kit, player_.loadout.for_kit(player_.kit), tc_team_of(me_)).specialization : army_.gear[who[k]].specialization;
        q.leader = who[k] == leader;
        q.is_you = me;
        q.spy = tc_spy(who[k]) != nullptr;
        q.in_combat = q.life == TcLifeState::Alive && !me && (s.since_hurt < 4.0f || army_.own_sight_age[who[k]] < 4.0f);
        q.hp01 = me ? saturate(player_.hp / std::max(1.0f, player_.max_hp)) : saturate(army_.health[who[k]] / std::max(1.0f, army_.max_health[who[k]]));
        const TcSeat* const p = seat_of(who[k]);
        q.respawn_sec = p ? p->player_.respawn_delay : army_.respawn_timer[who[k]];
        q.pos = tc_feet_of(who[k]);
        m.squad.push_back(q);
    }
    // The list on the squad screen; with an army of a thousand only the first of them, and the player's
    const uint8_t team = tc_team_of(me_);
    for (uint32_t nth = 0u; nth < kSquadsShown; ++nth) {
        const uint32_t first = tc_group_first(team, nth);
        if (first == kTcNobody) break;
        uint32_t heads = tc_members(first, who);
        if (const uint32_t people = tc_people_in(first); people > 0u && people < 4u && first != my_first_) heads = std::min(heads, 3u); // one more can come
        m.squads.push_back({ static_cast<uint8_t>(nth + 1u), static_cast<uint8_t>(heads), tc_private(first) });
    }
    if (m.squad_id > kSquadsShown || my_group_ == kOwnSquad) m.squads.push_back({ m.squad_id, static_cast<uint8_t>(m.squad.size()), tc_private(tc_squad_of(me_)) });
}

// What is in the player's hands.
void WarSimulation::Impl::tc_fill_weapon(TcMatchHud& m) const {
    const uint8_t team = tc_team_of(me_);
    const KitLoadoutSelection sel = SanitizeKitLoadout(player_.kit, player_.loadout.for_kit(player_.kit), team);
    const bool sidearm = player_.active_slot == KitEquipSlot::Sidearm;
    m.specialization = sel.specialization;
    m.squad_specs = tc_of(me_).perks;
    m.low_health01 = 0.01f * rules_->soldier.low_health;
    m.breath01 = saturate(player_.tc.drift.breath / std::max(0.1f, rules_->soldier.breath_hold_s));
    m.light_on = player_.tc.light && HandHasLight(sel, player_.active_slot);
    m.bipod_ready = player_.tc.resting;
    if (!sidearm && player_.active_slot != KitEquipSlot::Primary) {
        const bool frag = player_.active_slot == KitEquipSlot::Grenade;
        m.fire_mode = TcFireMode::Single;
        m.mags_left = frag ? static_cast<int32_t>(player_.grenades) : 0;
        const size_t k = player_.active_slot == KitEquipSlot::Gadget1 ? 0u : (player_.active_slot == KitEquipSlot::Gadget2 ? 1u : 2u);
        const KitGadgetId held = k == 0u ? sel.gadget1 : (k == 1u ? sel.gadget2 : sel.gadget3);
        if ((k == 2u && player_.active_slot != KitEquipSlot::Gadget3) || !IsTcLauncher(held)) return;
        const int32_t left = k == 0u ? player_.gadget1_ammo : (k == 1u ? player_.gadget2_ammo : player_.gadget3_ammo);
        const int32_t full = std::max(1, GetTcGadgetSpec(held).mag_size), in_it = player_.tc.loaded[k];
        m.tube = std::min(left, in_it < 0 ? full : in_it);
        if (IsCrossbow(held)) {
            m.bolt = player_.tc.BoltOn(sel);
            m.bolts = sel.bolts;
        }
        return;
    }
    const TcWeaponBallisticSpec& spec = sidearm ? SidearmSpecFor(sel, team) : PrimarySpecFor(sel, player_.kit, team);
    const TcEvaluatedShotBallistics gun = EvalTcShotBallistics(spec, sidearm ? KitLoadoutSelection{} : sel);
    const uint8_t modes = gun.handling.fire_modes;
    uint8_t mode = player_.tc.ModeOf(sel, sidearm);
    if (mode > 4u || ((modes >> mode) & 1u) == 0u) mode = gun.handling.default_mode;
    m.fire_mode = static_cast<TcFireMode>(std::min<uint8_t>(mode, 4u));
    m.fire_mode_count = static_cast<uint8_t>(std::max(1, std::popcount(static_cast<unsigned>(modes & 0x1Fu))));
    const int32_t reserve = sidearm ? player_.sidearm_reserve : player_.reserve_ammo[clamp_val(player_.weapon_idx, 0, 4)];
    m.mags_left = gun.mag_size > 0 ? (std::max(0, reserve) + gun.mag_size - 1) / gun.mag_size : 0;
    m.crosshair_spread_deg = player_.weapon_bloom_deg;
    m.low_ammo01 = gun.handling.low_ammo;
}

// Everything that is close by and matters: live grenades, comrades on the floor, what [E] does.
void WarSimulation::Impl::tc_fill_surroundings(TcMatchHud& m) const {
    if (!tc_on_the_field(me_)) return;
    tc_fill_remote(m);
    const Vec3 at = player_.pos;
    for (const ActiveGrenade& g : grenades_) {
        if (g.alive == 0u || g.kind == KitGadgetId::SmokeGrenade || g.kind == KitGadgetId::M320Smoke) continue;
        const float d = distance(g.pos, at);
        if (d <= rules_->tags.alerts.draw_m) m.grenades.push_back({ g.pos, d });
    }
    std::sort(m.grenades.begin(), m.grenades.end(), [](const TcGrenadeWarning& a, const TcGrenadeWarning& b) { return a.dist_m < b.dist_m; });
    if (m.grenades.size() > kMostGrenadeWarnings) m.grenades.resize(kMostGrenadeWarnings);
    const KitLoadoutSelection sel = SanitizeKitLoadout(player_.kit, player_.loadout.for_kit(player_.kit), tc_team_of(me_));
    // Fallen comrades: everybody sees where, and whoever carries a defibrillator how long there is left. How far TC shows them is not known
    m.can_revive = player_.tc.carries == TcCarries::All && (sel.gadget1 == KitGadgetId::Defibrillator || sel.gadget2 == KitGadgetId::Defibrillator);
    std::vector<std::pair<float, uint32_t>> fallen;
    for (uint32_t i = 0u; i < army_.active_count; ++i) {
        if (tc_[i].life != TcLife::Down || army_.team[i] != tc_team_of(me_) || (m.can_revive && !tc_can_be_revived(i))) continue;
        const float d2 = distance_sq(tc_feet_of(i), at);
        if (d2 < 60.0f * 60.0f) fallen.push_back({ d2, i });
    }
    const size_t shown = std::min<size_t>(12u, fallen.size());
    std::partial_sort(fallen.begin(), fallen.begin() + static_cast<ptrdiff_t>(shown), fallen.end());
    for (size_t k = 0u; k < shown; ++k) {
        const uint32_t i = fallen[k].second;
        m.downed.push_back({ tc_feet_of(i), saturate(tc_[i].down_left / std::max(0.1f, tc_man_down_s())), tc_same_squad(i, me_), tc_leads(i) });
    }
    if (const int32_t c = tc_crate_for(me_); c >= 0) {
        const RuntimeRushMcom& rm = rush_mcoms_[static_cast<size_t>(c)];
        const bool arm = rm.state.state == 0u;
        m.interact.kind = arm ? TcInteractKind::ArmMcom : TcInteractKind::DisarmMcom;
        put(m.interact.text, arm ? assets::TcUiText("ID_H_INT_LEVEL_SETUPS_ARM", "ARM") : assets::TcUiText("ID_H_INT_LEVEL_SETUPS_DISARM", "DISARM"));
        m.interact.progress01 = rm.user == me_ ? (arm ? rm.state.arm_progress : rm.state.defuse_progress) : 0.0f;
    } else if (const TcThing* mine = remote_.kind == KitGadgetId::None ? tc_own_thing_ahead() : nullptr) {
        const bool mortar = mine->kind == KitGadgetId::Mortar;
        m.interact.kind = mortar ? TcInteractKind::UseStationary : TcInteractKind::PickUpKit;
        put(m.interact.text, std::string(mortar ? "USE " : "") + thing_name(mine->kind));
    } else if (const TcKit* kit = tc_kit_ahead()) {
        m.interact.kind = TcInteractKind::PickUpKit;
        put(m.interact.text, TcPrimary(static_cast<PrimaryWeaponId>(kit->sel.primary_weapon_id)).name);
        m.interact.there = true;
        m.interact.pos = kit->gun.pos;
        m.interact.cls = static_cast<uint8_t>(KitToTcSoldierClass(kit->kit));
        m.interact.weapon = kit->sel.primary_weapon_id;
    } else if (const int32_t box = tc_power_box(); box >= 0) {
        const uint32_t s = level_power_.boxes[static_cast<size_t>(box)].section;
        m.interact.kind = TcInteractKind::UseStationary;
        put(m.interact.text, (power_[s].off ? "SWITCH ON: " : "CUT THE POWER: ") + level_power_.sections[s].name);
    } else if (const int32_t lift = level_moves_.LiftFor(player_.pos); lift >= 0) {
        const LevelMoves::Lift& l = level_moves_.Lifts()[static_cast<size_t>(lift)];
        m.interact.kind = TcInteractKind::UseStationary;
        put(m.interact.text, std::string(l.Holds(player_.pos, l.y) ? "ELEVATOR " : "SEND ELEVATOR ") + (l.stop == 0 ? "UP" : "DOWN"));
    }
}

// How the player moves just now, as walk() and aim() of tc_player.inl have it.
void WarSimulation::Impl::tc_tell_body(TcOwnBody& o) const {
    const TcPlayerState& b = player_.tc;
    o = TcOwnBody{};
    o.feet = player_.pos;
    o.yaw = player_.yaw;
    o.pitch = player_.pitch;
    if (!b.move) return;
    const TcMovementRules& m = *b.move;
    if (const uint32_t vi = tc_wheel_of(me_); vi != kNoWheel && player_.in_vehicle_idx >= 0) return tc_tell_ride(vi, o);
    o.range = LookRangeOf(player_);
    o.own_eyes = player_.player_alive && !player_.menu_bg_mode && !player_.free_cam && player_.in_vehicle_idx < 0 && b.watch == TcPlayerState::Watch::None &&
                 b.scene_view <= 0.0f && tc_of(me_).act == 0u;
    o.walks = o.own_eyes && player_.grounded && !b.vault && b.dive_t < 0.0f && !b.in_the_air && !b.resting && b.scene == 0u && match_.preround_s <= 0.0f;
    const KitLoadoutSelection sel = SanitizeKitLoadout(player_.kit, player_.loadout.for_kit(player_.kit), tc_team_of(me_));
    const bool sidearm = player_.active_slot == KitEquipSlot::Sidearm, gun = sidearm || player_.active_slot == KitEquipSlot::Primary;
    const TcSightView& sight = SightViewFor(sel, player_.kit, tc_team_of(me_), sidearm);
    o.look = lerp(1.0f, gun ? sight.look_mult : 0.6f, player_.ads_blend);
    const size_t s = b.stance_left > 0.0f && b.on_the_ground ? 2u : std::min<size_t>(b.stance, 2u);
    o.ahead = m.speed[s] * (gun ? lerp(1.0f, sight.move_mult, player_.ads_blend) : 1.0f);
    o.back = o.ahead * m.back[s];
    o.side = o.ahead * m.side[s];
    const bool runs = s == 0u && b.stance_left <= 0.0f && player_.ads_blend < 0.3f && !b.stab && b.throw_in <= 0.0f;
    o.sprint = runs ? m.speed[0] * m.sprint * (((b.perks >> static_cast<uint32_t>(TcSpecialization::Sprint)) & 1u) != 0u ? 1.1f : 1.0f) : 0.0f;
}

void WarSimulation::Impl::tc_fill_hud(RenderFrameData& f) const {
    tc_tell_body(f.own_body);
    tc_tell_hands(f);
    PlayerHudState& hud = f.hud;
    TcMatchHud& m = hud.tc;
    m = TcMatchHud{};
    if (!tc_match()) return;
    const TcSoldier& me = tc_of(me_);
    const uint8_t team = tc_team_of(me_);
    const bool rush = IsRushMode(match_config_.mode), deathmatch = IsDeathmatchMode(match_config_.mode);
    m.active = true;
    m.mode = static_cast<uint8_t>(match_config_.mode);
    m.round_time_sec = match_.time_s;
    m.preround_sec = match_.preround_s;
    if (match_config_.mode == GameMode::SquadDeathmatch) {
        m.side = team;
        for (size_t k = 0u; k < 4u; ++k) m.tickets[k] = match_.kills[k];
    } else {
        m.tickets[1] = team1_tickets_;
        m.tickets[2] = rush ? 0 : team2_tickets_;
    }
    m.tickets_max = match_.tickets_max;
    m.ticket_scale = rush ? static_cast<float>(m.tickets_max) / static_cast<float>(std::max(1, tc_rush().tickets)) : match_.scale;
    m.bleeding_teams = match_.bleeding;
    m.attackers = rush ? 1u : 0u;
    m.out_of_bounds_sec = outside_s_;
    m.leader_sec = led_s_ < 4.0f ? led_s_ : -1.0f;

    hud.near_vehicle_prompt = false;
    hud.interact_prompt.clear();
    hud.player_alive = player_.player_alive && !player_.menu_bg_mode;
    m.life = tc_is_up(me_) || (hud.player_alive && player_.free_cam) ? TcLifeState::Alive
           : (me.life == TcLife::Down && !player_.menu_bg_mode ? (offer_by_ != kTcNobody ? TcLifeState::ReviveOffered : TcLifeState::ManDown) : TcLifeState::Dead);
    m.man_down_sec = me.life == TcLife::Down ? me.down_left : 0.0f;
    m.respawn_sec = hud.player_alive || player_.menu_bg_mode ? 0.0f : player_.respawn_delay;
    if (offer_by_ != kTcNobody) put(m.reviver, tc_name_of(offer_by_));
    m.spawn_protect_sec = hud.player_alive ? me.protect : 0.0f;
    if (IsRushMode(match_config_.mode) && tc_next_base() < tc_rush().stages.size()) { // the large map shows what is fought over now
        bool first = true;
        for (const TcArea& a : tc_rush().stages[tc_next_base()].combat) for (const Vec2& p : a.outline) {
            m.field_min = first ? p : Vec2{ std::min(m.field_min.x, p.x), std::min(m.field_min.y, p.y) };
            m.field_max = first ? p : Vec2{ std::max(m.field_max.x, p.x), std::max(m.field_max.y, p.y) };
            first = false;
        }
    }
    if (tc_anywhere()) { // there are no objectives to say how much of the map to show
        std::vector<Vec2> field = tc_deathmatch().combat.outline;
        for (const TcArea& a : tc_deathmatch().combat.more) field.insert(field.end(), a.outline.begin(), a.outline.end());
        if (!field.empty()) m.field_min = m.field_max = field.front();
        for (const Vec2& p : field) {
            m.field_min = { std::min(m.field_min.x, p.x), std::min(m.field_min.y, p.y) };
            m.field_max = { std::max(m.field_max.x, p.x), std::max(m.field_max.y, p.y) };
        }
    }
    if (!hud.player_alive) {
        tc_fill_spawns(m);
        m.kill_card = kill_card_;
        if (player_.menu_bg_mode || !rule(TcRule::KillCam)) m.kill_card.active = false;
        if (kill_card_.active && me.killer < army_.active_count) {
            m.kill_card.hp = army_.alive[me.killer] != 0u ? 100.0f * saturate(army_.health[me.killer] / std::max(1.0f, army_.max_health[me.killer])) : 0.0f;
            const TcFeud& feud = tc_feud_[me.killer];
            m.kill_card.you_killed_them = feud.all_you_them;
            m.kill_card.they_killed_you = feud.all_they_you;
            m.kill_card.nemesis = static_cast<int32_t>(feud.they_you) >= rules_->scoring[TcScore::NemesisKill].from;
        }
    }
    m.in_scene = player_.tc.scene_view > 0.0f || (!tc_home() && tc_of(me_).scene >= 0); // a server need not know how it looks
    m.on_friend = tc_on_friend_;
    m.launcher_under_gun = tc_gun_above(me_, player_.loadout.for_kit(player_.kit).gadget1) != 0u;
    m.hint = tc_hint_;
    m.tooltip = tooltip_;
    m.objectives = objectives_;
    m.base_opens_sec = rush ? match_.fallback_s : 0.0f;
    m.spot_denied = tc_spot_denied_;
    if (rush) m.fuse_s = std::max(1.0f, tc_rush().fuse_s);
    m.hurt_by_nobody = player_.tc.hurt_by_nobody;
    tc_fill_capture(m);
    tc_fill_squad(m);
    tc_fill_weapon(m);
    tc_fill_surroundings(m);

    tc_fill_career(m);
    if (const std::vector<TcRank>& ranks = rules_->career.ranks; m.rank < ranks.size()) put(m.rank_name, ranks[m.rank].name_id);
    tc_fill_spy(m);
    tc_fill_gun_master(m);
    m.goggles = goggles_;
    m.kill_streak = me.streak;
    m.name_set = name_set_;
    // Who is no bot, and what to call them. A spy of the others passes for one of ours, and for a bot
    const auto called = [&](uint32_t who, TcPlayedBy mind) {
        TcPersonName& p = m.people.emplace_back();
        p.who = who;
        p.mind = who < army_.active_count && tc_passes_for_ours(who) ? TcPlayedBy::Bot : mind;
        put(p.name, tc_shown_name(who));
    };
    for (const std::unique_ptr<TcSeat>& g : guests_) if (g) called(g->who, TcPlayedBy::Human);
    for (const Thinker& t : thinkers_) if (t.who < bots()) called(t.who, TcPlayedBy::Ai);
    m.waits_for_you = match_.hold;
    m.kill_rows = kill_list_;
    m.messages = tc_messages_;
    m.score_rows = board_;
    m.squad_rows = squad_board_;
    m.round_end = round_end_;
    m.round_end.active = round_over_;
    m.round_end.your_score = me.score;
    m.round_end.your_kills = player_.kills;
    m.round_end.your_deaths = player_.deaths;
    if (round_over_) {
        m.round_end.winner_team = static_cast<uint8_t>(winner_team_);
        const uint8_t lost = static_cast<uint8_t>(3u - UniformOf(winner_team_));
        if (rush) put(m.round_end.reason, winner_team_ == 1u ? "ALL M-COM STATIONS DESTROYED" : "ATTACKERS OUT OF REINFORCEMENTS");
        else if (gun_won_by_ != kTcNobody) put(m.round_end.reason, tc_shown_name(gun_won_by_) + " WAS THROUGH ALL WEAPONS FIRST");
        else if (tc_gun_master()) put(m.round_end.reason, std::string(side_name(static_cast<uint8_t>(3u - lost))) + " GOT FURTHER");
        else if (deathmatch) put(m.round_end.reason, std::string(sides() > 2u ? squad_side_name(static_cast<uint8_t>(winner_team_)) : side_name(static_cast<uint8_t>(3u - lost))) + " REACHED THE KILL LIMIT");
        else put(m.round_end.reason, std::string(side_name(lost)) + " OUT OF TICKETS");
        const TcRoundEndRules& e = rules_->round_end;
        m.round_end.next_round_sec = std::max(0.0f, e.next_round_s - match_.over_s);
        m.round_end.board_at = e.board_at;
        m.round_end.progress_at = e.progress_at;
        m.round_end.page_fade_s = e.page_fade_s;
        const float t = match_.over_s, gone = e.white_s + e.black_s;
        m.round_end.display01 = saturate(1.0f - t / std::max(0.01f, e.hud_s));
        m.round_end.white01 = t < gone ? saturate(t / std::max(0.01f, e.white_s)) : 0.0f;
        m.round_end.shown = t >= e.shown_at();
        m.round_end.black01 = m.round_end.shown ? 0.0f : saturate((t - e.white_s) / std::max(0.01f, e.black_s));
    }
    if (rush || deathmatch) f.control_points.clear(); // the squads' goals, nothing to show
    for (WorldIffMarker& mk : f.world_markers) {
        if (mk.soldier >= 0) put(mk.name, tc_shown_name(static_cast<uint32_t>(mk.soldier)));
    }
    hud.player_team = UniformOf(team);
    m.server = match_config_.tc_server;
    m.thrown_out = thrown_out_;
    HideTcMarks(f);
}

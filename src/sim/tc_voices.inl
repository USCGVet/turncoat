// What soldiers call out on their own, by TC's rules for it: who speaks and about what. How often is up to the audio engine,
// which keeps the clocks that everybody near the player shares.

// The closest comrade who can talk. The player's own soldier does not speak up for others.
uint32_t WarSimulation::Impl::tc_friend_near(uint32_t who, float reach) const {
    const Vec3 at = tc_feet_of(who);
    const uint8_t team = tc_team_of(who);
    uint32_t best = kTcNobody;
    float nearest = reach * reach;
    const int x0 = grid_.cell_x(at.x - reach), x1 = grid_.cell_x(at.x + reach), z0 = grid_.cell_z(at.z - reach), z1 = grid_.cell_z(at.z + reach);
    for (int cz = z0; cz <= z1; ++cz) for (int cx = x0; cx <= x1; ++cx) {
        uint32_t s = grid_.cell_head[static_cast<uint32_t>(cz * SpatialGrid::kGridDim + cx)].load(std::memory_order_relaxed);
        for (; s != SpatialGrid::kInvalidId; s = grid_.next_soldier[s]) {
            if (s == who || army_.team[s] != team || !tc_is_up(s)) continue;
            const float d = distance_sq(tc_feet_of(s), at);
            if (d > nearest || (d == nearest && s > best)) continue; // the order in the grid depends on the threads
            nearest = d;
            best = s;
        }
    }
    return best;
}

// Somebody is hit, and the comrade next to them names the danger. TC has such lines for snipers and for the RPG-7, not for the SMAW.
void WarSimulation::Impl::tc_heard_hit(const TcHarm& h) {
    TcVoice line = TcVoice::IncomingRocket;
    if (h.arm.kind == TcArmKind::Gun) {
        const TcWeaponCategory gun = TcPrimary(static_cast<PrimaryWeaponId>(h.arm.id)).cat;
        if (gun != TcWeaponCategory::BoltSniper && gun != TcWeaponCategory::SemiAutoSniper) return;
        line = TcVoice::AlertSniper;
    } else if (h.arm.kind != TcArmKind::Gadget || h.arm.id != static_cast<uint8_t>(KitGadgetId::AtLauncher) || h.by_team != 2u) {
        return;
    }
    if (const Vec3 at = tc_feet_of(h.target); distance_sq(at, ears_near(at)) < 80.0f * 80.0f) tc_say(tc_friend_near(h.target, 30.0f), line);
}

// An explosion: the closest of those who live through it calls out.
void WarSimulation::Impl::tc_heard_blast(const Vec3& pos, const std::vector<uint32_t>& reached) {
    if (distance_sq(pos, ears_near(pos)) > 80.0f * 80.0f) return;
    uint32_t who = kTcNobody;
    float nearest = 1.0e9f;
    for (const uint32_t s : reached) {
        const float d = seat_of(s) != nullptr || !tc_is_up(s) ? 1.0e9f : distance_sq(tc_feet_of(s), pos);
        if (d >= nearest) continue;
        nearest = d;
        who = s;
    }
    tc_say(who, TcVoice::ExplosionClose);
}

// Comrades call out the enemies they have marked: a shout for those around them, the radio for those farther away.
void WarSimulation::Impl::tc_call_spots() {
    constexpr float kShout = 110.0f, kRadio = 350.0f;
    std::array<bool, kMaxSides> sent{};
    for (const auto& b : merged_bot_spots_) {
        if (b.source_idx >= army_.active_count || !tc_is_up(b.source_idx)) continue;
        const Vec3 at = tc_feet_of(b.source_idx);
        float d2 = 1.0e30f; // to the closest person of their side
        for_people([&](const TcSeat& p) { if (tc_team_of(p.who) == b.spotter_team) d2 = std::min(d2, distance_sq(at, camera_of(p.player_))); });
        const bool radio = d2 >= kShout * kShout;
        bool& told = sent[SideIndex(b.spotter_team)];
        if (radio && (told || d2 > kRadio * kRadio)) continue;
        tc_say(b.source_idx, tc_spot_line(b.target_id), radio);
        told = told || radio;
    }
}

// Whoever gets something out of the player's bag says thanks, once for every bag.
void WarSimulation::Impl::tc_thank(uint32_t who, const TcThing& bag) {
    TcSoldier& s = tc_of(who);
    if (seat_of(bag.owner) == nullptr || who == bag.owner || s.thanked == bag.id) return;
    s.thanked = bag.id;
    tc_say(who, TcVoice::Thanks);
}

// The same among four squads. Each has its own first kill, and who leads is worth a word once somebody has a few.
void WarSimulation::Impl::tc_tell_squads() {
    constexpr float kLeadKills = 7.0f, kLeadAgain = 20.0f; // kills in a match of TC's size; s
    const auto others = [&](TcAnnounce line, uint8_t but) { for (uint8_t o = 1u; o <= kMaxSides; ++o) if (o != but) tc_tell(line, o); };
    for (uint8_t t = 1u; t <= kMaxSides; ++t) {
        const int32_t kills = match_.kills[t - 1u], before = std::exchange(match_.told_kills[t - 1u], kills);
        if (kills == before) continue;
        const auto passes = [&](int32_t at) { return at > 0 && before < at && kills >= at; };
        if (passes(1)) tc_tell(TcAnnounce::FirstKill, t);
        if (passes(match_.tickets_max / 2)) tc_tell(TcAnnounce::Halfway, t);
        if (passes(match_.tickets_max - 5)) {
            tc_tell(TcAnnounce::FiveToGo, t);
            others(TcAnnounce::FiveToGoThem, t);
        }
        if (passes(match_.tickets_max - 3)) tc_tell(TcAnnounce::ThreeToGo, t);
        if (passes(match_.tickets_max - 2)) tc_tell(TcAnnounce::TwoToGo, t);
        if (passes(match_.tickets_max - 1)) tc_tell(TcAnnounce::OneToGo, t);
    }
    size_t most = 0u;
    for (size_t s = 1u; s < kMaxSides; ++s) if (match_.kills[s] > match_.kills[most]) most = s;
    bool alone = static_cast<float>(match_.kills[most]) > kLeadKills * match_.scale;
    for (size_t s = 0u; s < kMaxSides; ++s) alone = alone && (s == most || match_.kills[s] < match_.kills[most]);
    const uint8_t ahead = static_cast<uint8_t>(most + 1u);
    if (!alone || ahead == match_.ahead || match_.time_s < match_.lead_told + kLeadAgain) return;
    match_.ahead = ahead;
    match_.lead_told = match_.time_s;
    tc_tell(TcAnnounce::LeadTaken, ahead);
    others(TcAnnounce::LeadLost, ahead);
}

// What the commanders of a deathmatch say about the score.
void WarSimulation::Impl::tc_tell_score() {
    const bool untouched = match_.told_kills[0] + match_.told_kills[1] == 0;
    bool first = false;
    for (uint8_t t = 1u; t <= 2u; ++t) {
        const int32_t kills = match_.kills[t - 1u], before = std::exchange(match_.told_kills[t - 1u], kills);
        if (kills == before) continue;
        const auto passes = [&](int32_t at) { return at > 0 && before < at && kills >= at; };
        if (untouched && !std::exchange(first, true)) tc_tell(TcAnnounce::FirstKill, t);
        if (passes(match_.tickets_max / 2)) tc_tell(TcAnnounce::Halfway, t);
        if (passes(match_.tickets_max - 5)) {
            tc_tell(TcAnnounce::FiveToGo, t);
            tc_tell(TcAnnounce::FiveToGoThem, static_cast<uint8_t>(3u - t));
        }
        if (passes(match_.tickets_max - 3)) tc_tell(TcAnnounce::ThreeToGo, t);
        if (passes(match_.tickets_max - 2)) tc_tell(TcAnnounce::TwoToGo, t);
        if (passes(match_.tickets_max - 1)) tc_tell(TcAnnounce::OneToGo, t);
    }
    if (match_.kills[0] == match_.kills[1]) return;
    const uint8_t ahead = match_.kills[0] > match_.kills[1] ? 1u : 2u, before = std::exchange(match_.ahead, ahead);
    if (before == 0u || before == ahead) return; // the first kill has its own line
    tc_tell(TcAnnounce::LeadTaken, ahead);
    tc_tell(TcAnnounce::LeadLost, before);
}

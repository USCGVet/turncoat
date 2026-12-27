// Included by war_simulation.cpp. Servers of TC that are not set to NORMAL: who may hurt whom, what a shot at one of their own leads
// to, how bots look after their comrades, and what happens to a spy whom nobody knows without a name over the head.

namespace {
constexpr float kFrontToBack = 0.32f;    // m to either side of the line of fire that a body takes up
constexpr float kStraysPerM = 0.02f;     // ... and how much wider the line gets with every metre, before they have the gun up
constexpr float kPastTarget = 12.0f;     // m behind whom they fire at that they still think of
constexpr float kLowersWithin = 2.5f;    // m: so close a comrade makes some guns go down. TC's files only say which guns
constexpr float kStepsIn = 0.3f;         // s: whoever will be in the line by then counts as well
constexpr float kBlastIn = 3.0f;         // s until a grenade goes off: who will have walked up to it by then?
constexpr float kLosesPatience = 1.6f;   // s until somebody with a comrade in front of the gun thinks again whether that matters
constexpr float kWaryFor = 4.0f;         // s they go on looking out for comrades after one was in the way
constexpr float kAsideAfter = 0.45f;     // s in the way until they look for a place beside the line
constexpr float kAsideEvery = 2.6f;      // s from one such step to the next
constexpr float kMistakeFrom = 9.0f;     // m: up close everybody sees the face
constexpr float kMistakeTo = 65.0f;
constexpr float kMistakeOdds = 0.17f;    // of those who see their own spy from afar for the first time, at the most
constexpr float kMistakeFor = 4.6f;      // s they fire at most until they have a proper look
constexpr float kMistakePause = 9.0f;    // s until the next one may be wrong about the same person
constexpr float kSawThemDress = 26.0f;   // m around a spy who sets out: these know
constexpr float kHearsIt = 22.0f;        // m: "friendly fire!"

uint64_t acquainted(uint32_t e, uint32_t life_no) { return (static_cast<uint64_t>(life_no) << 32u) | e; }
} // namespace

// The one place that knows which side is safe from whom. `by_team` 0: what comes down on everybody
bool WarSimulation::Impl::tc_may_hurt(uint32_t by, uint8_t by_team, uint32_t target) const {
    return by == target || by_team == 0u || by_team != tc_team_of(target) || rule(TcRule::FriendlyFire);
}

// Beside whom a squad may start where only its leader counts: a person leads the bots, a spy whoever has joined them, otherwise
// it is the first of the four. (tc_leads says who shows the star, and a spy does not.)
bool WarSimulation::Impl::tc_squad_starts_at(uint32_t who) const {
    if (tc_spy(who) != nullptr) return true;
    const uint32_t first = tc_squad_of(who), leader = tc_led_by(first);
    if (leader != kTcNobody || seat_of(who) != nullptr) return leader == who || first == kTcNobody;
    std::array<uint32_t, 4> squad{};
    return tc_members(first, squad) > 0u && squad[0] == who;
}

// Somebody has shot one of their own. Points neither come nor go (TC has none for that), and the dead man costs a ticket as always.
void WarSimulation::Impl::tc_hits_friend(const TcHarm& h, bool down) {
    TcSoldier& b = tc_of(h.by);
    if (!down) tc_say(h.target, TcVoice::FriendlyFire);
    const bool mixed_up = b.mistaken && b.checks == h.target;
    if (mixed_up && b.tries == 0u) { // they shout, but it takes a moment to let go of the trigger
        b.tries = 1u;
        b.stops_s = lerp(0.55f, 0.2f, b.talent.reflex);
    }
    if (h.by < bots() && !(mixed_up && b.tries < 3u)) {
        b.burst_left = 0;
        army_.fire_cooldown[h.by] = std::max(army_.fire_cooldown[h.by], 0.35f);
    }
    if (h.by < bots() && b.sorry_s <= 0.0f) b.sorry_s = 0.9f;
    // Whoever hears that knows whom they have in front of them
    if (const TcSoldier& v = tc_of(h.target); v.uniform != 0u) {
        const Vec3 at = tc_feet_of(h.target);
        for (uint32_t e = 0u; e < bots() && !down; ++e) {
            if (army_.alive[e] != 0u && army_.team[e] == h.by_team && distance_sq(tc_feet_of(e), at) < kHearsIt * kHearsIt) knows_.insert(acquainted(e, v.life_no));
        }
        knows_.insert(acquainted(h.by, v.life_no));
    }
    if (!down) return;
    if (own_kills_.size() != tc_.size()) own_kills_.assign(tc_.size(), 0u);
    ++own_kills_[tc_slot(h.by)];
    ++own_kills_in_all_[SideIndex(h.by_team)];
    tc_heckle_own(h.target, h.by);
}

// ---------------------------------------------------------------------------------------------------------------------
// Bots and whoever stands in front of their guns
// ---------------------------------------------------------------------------------------------------------------------

// Who of their own, or of those they take for one, the shots from `eye` along `to` might hit, now or in a moment. strays: how far
// they go astray, per metre. For the workers
auto WarSimulation::Impl::tc_in_the_way(uint32_t i, const Vec3& eye, const Vec3& to, uint32_t meant, float strays) const -> TcInTheWay {
    TcInTheWay found;
    const float reach = std::hypot(to.x, to.z);
    if (reach < 0.6f) return found;
    const float dx = to.x / reach, dz = to.z / reach, rise = to.y / reach, end = std::min(reach + kPastTarget, 110.0f);
    const uint8_t team = army_.team[i];
    const auto look = [&](const TcNeighbour& o) {
        if (o.who == i || o.who == meant || (o.team != team && !tc_above_suspicion(o.who))) return;
        const float ox = o.x - eye.x, oz = o.z - eye.z, along = ox * dx + oz * dz;
        if (along < 0.45f || along > end || along >= found.along) return;
        const float now = ox * dz - oz * dx, soon = now + (o.vx * dz - o.vz * dx) * kStepsIn; // to the right of the line
        const float off = now * soon <= 0.0f ? 0.0f : std::min(std::fabs(now), std::fabs(soon));
        const float wide = strays * along;
        if (off > kFrontToBack + wide) return;
        static constexpr float kTall[3] = { 1.85f, 1.3f, 0.45f };
        const float y = eye.y + rise * along;
        if (y < o.y - 0.1f - wide || y > o.y + kTall[std::min<uint32_t>(o.low, 2u)] + wide) return;
        if (along > reach + 0.5f && !collider_.HasLineOfSight(eye + to, { o.x, o.y + 0.7f * kTall[std::min<uint32_t>(o.low, 2u)], o.z })) return; // behind a wall
        found = { o.who, along, now };
    };
    for (float s = 1.0f;; s += kNearCell) {
        const float at = std::min(s, end);
        tc_near(near_, eye.x + dx * at, eye.z + dz * at, 1.3f, look);
        if (s >= end || found.along < s - 2.0f * kNearCell) break; // further on there is nobody closer
    }
    return found;
}

// Whether a comrade stands right in front of their gun, or somebody they take for one. For the workers
bool WarSimulation::Impl::tc_comrade_ahead(uint32_t who, const Vec3& eye, const Vec3& to) const {
    const float flat = std::hypot(to.x, to.z);
    if (flat < 0.3f * length(to)) return false; // they look at the floor or the sky
    const float dx = to.x / flat, dz = to.z / flat, rise = to.y / flat;
    const uint8_t team = tc_team_of(who);
    bool found = false;
    tc_near(near_, eye.x + dx * 0.5f * kLowersWithin, eye.z + dz * 0.5f * kLowersWithin, 0.5f * kLowersWithin + kFrontToBack, [&](const TcNeighbour& o) {
        if (found || o.who == who || (o.team != team && !tc_above_suspicion(o.who))) return;
        const float ox = o.x - eye.x, oz = o.z - eye.z, along = ox * dx + oz * dz;
        if (along < 0.2f || along > kLowersWithin || std::fabs(ox * dz - oz * dx) > kFrontToBack) return;
        static constexpr float kTall[3] = { 1.85f, 1.3f, 0.45f };
        const float y = eye.y + rise * along;
        found = y > o.y - 0.1f && y < o.y + kTall[std::min<uint32_t>(o.low, 2u)] + 0.1f;
    });
    return found;
}

// Nobody of theirs stands before the muzzle of a launcher
bool WarSimulation::Impl::tc_line_is_free(uint32_t i, const Vec3& eye, const Vec3& to) const {
    return !rule(TcRule::FriendlyFire) || tc_in_the_way(i, eye, to, kTcNobody, kStraysPerM).who == kTcNobody;
}

// How likely bot i is to think of the others before it does something: not when it is slow, sees red or has eyes for nothing else.
float WarSimulation::Impl::tc_cares(uint32_t i) const {
    const TcMind& m = minds_[i];
    return clamp_val(0.86f + 0.18f * tc_[i].talent.wits - 0.20f * m.tunnel * m.absorbed - 0.35f * m.heat * std::max(0.0f, m.temper), 0.35f, 0.99f);
}

// With the finger on the trigger, for every shot. True: one of their own is where the barrel points, and it does not fire. A bot
// looks before every burst, and then along the whole line; in the middle of one it takes quick wits to stop in time.
bool WarSimulation::Impl::tc_holds_fire(uint32_t i, const TcBotAim& aim, const Vec3& barrel, float cone_deg, uint64_t& rng) {
    TcSoldier& me = tc_[i];
    const bool in_burst = me.burst_left > 0 && army_.burst_shots_fired[i] > 0u;
    TcInTheWay o = tc_in_the_way(i, aim.eye, barrel, aim.who, std::tan(deg_to_rad(cone_deg)));
    if (o.who == kTcNobody && !in_burst) o = tc_in_the_way(i, aim.eye, aim.to, aim.who, kStraysPerM);
    if (o.who == kTcNobody) {
        me.in_way_s = 0.0f;
        me.reckless = false;
        return false;
    }
    if (me.in_way_s <= 0.0f || me.in_way_s > kLosesPatience || (me.reckless && !in_burst)) {
        const float careless = 1.0f - (in_burst ? 0.55f + 0.4f * me.talent.reflex : tc_cares(i));
        me.reckless = next_f01(rng) < careless * (me.wary_s > 0.0f ? 0.25f : 1.0f);
        me.in_way_s = 0.001f;
    } else if (me.reckless && next_f01(rng) < 0.5f + 0.4f * me.talent.reflex) {
        me.reckless = false; // now they see it
    }
    if (me.reckless) return false;
    me.wary_s = kWaryFor;
    const float again = 0.08f + 0.10f * next_f01(rng);
    me.in_way_s += again;
    me.burst_left = 0;
    army_.burst_shots_fired[i] = 0u;
    army_.fire_cooldown[i] = again;
    me.halt = 0.0f; // no use in standing there
    me.halt_wait = std::max(me.halt_wait, 0.6f);
    if (me.in_way_s >= kAsideAfter) tc_steps_aside(i, aim, o.side, rng);
    return true;
}

// A step to the side from where they can fire past whoever is in the way, `side` of the line of fire
void WarSimulation::Impl::tc_steps_aside(uint32_t i, const TcBotAim& aim, float toward, uint64_t& rng) {
    TcSoldier& me = tc_[i];
    const float speed2 = army_.vel_x[i] * army_.vel_x[i] + army_.vel_z[i] * army_.vel_z[i];
    if (me.aside_wait > 0.0f || !aim.sees || speed2 > 0.8f * 0.8f || army_.prone[i] != 0u || army_.vault_active[i] != 0u) return;
    me.aside_wait = kAsideEvery * (0.7f + 0.6f * next_f01(rng));
    const Vec3 p{ army_.pos_x[i], army_.pos_y[i], army_.pos_z[i] }, line = normalize(Vec3{ aim.to.x, 0.0f, aim.to.z }, { 0.0f, 0.0f, 1.0f });
    const float first = toward > 0.0f ? -1.0f : 1.0f; // away from whoever it is
    for (const float side : { first, -first }) {
        const float step = side * (1.1f + 0.5f * next_f01(rng));
        const Vec3 to{ p.x + line.z * step, p.y, p.z - line.x * step };
        const uint32_t node = nav_.find_nearest_node_3d(to.x, to.y, to.z, true);
        if (node >= nav_.num_nodes()) continue;
        const Vec3 there{ nav_.node_x[node], nav_.node_y[node], nav_.node_z[node] }, eye{ there.x, there.y + (aim.eye.y - p.y), there.z };
        if (std::hypot(there.x - to.x, there.z - to.z) > 0.7f || std::fabs(there.y - p.y) > 0.8f || !NavGoalFields::ClearWalk(collider_, p, there, 0.22f)) continue;
        if (!collider_.HasLineOfSight(eye, aim.eye + aim.to) || tc_in_the_way(i, eye, aim.eye + aim.to - eye, aim.who, kStraysPerM).who != kTcNobody) continue;
        const float way = std::max(0.3f, flat_distance(p, there));
        me.aside_x = (there.x - p.x) / way;
        me.aside_z = (there.z - p.z) / way;
        me.aside_s = std::min(0.7f, way / 2.2f);
        break;
    }
}

// Whether bot i may let something go off there: nobody of theirs is close or about to walk into it, or it does not think of that.
bool WarSimulation::Impl::tc_spares_ours(uint32_t i, const Vec3& at, float radius, uint64_t& rng) const {
    if (!rule(TcRule::FriendlyFire)) return true;
    const uint8_t team = army_.team[i];
    const float r = 0.8f * radius + 0.8f;
    bool near_it = false;
    tc_near(near_, at.x, at.z, r + 5.0f * kBlastIn, [&](const TcNeighbour& o) {
        if (near_it || o.who == i || (o.team != team && !tc_above_suspicion(o.who)) || std::fabs(o.y - at.y) > 3.0f) return;
        const float x = o.x - at.x, z = o.z - at.z, v2 = o.vx * o.vx + o.vz * o.vz;
        const float t = v2 > 0.25f ? clamp_val(-(x * o.vx + z * o.vz) / v2, 0.0f, kBlastIn) : 0.0f, cx = x + o.vx * t, cz = z + o.vz * t;
        near_it = x * x + z * z < r * r || cx * cx + cz * cz < 0.4f * r * r;
    });
    return !near_it || next_f01(rng) > tc_cares(i);
}

// ---------------------------------------------------------------------------------------------------------------------
// The spy, and nobody knows them
// ---------------------------------------------------------------------------------------------------------------------

// One tick of somebody who takes their own spy for one of the others. False: it is over.
bool WarSimulation::Impl::tc_fires_by_mistake(uint32_t e, float dt) {
    TcSoldier& m = tc_[e];
    const uint32_t who = m.checks;
    if (army_.alive[e] == 0u || m.scene >= 0 || !tc_somebody(who) || !tc_is_up(who)) return false;
    m.checks_s += dt;
    if (m.tries == 1u && (m.stops_s -= dt) <= 0.0f) m.tries = 3u;
    if (m.tries >= 3u) { // "friendly fire!"
        m.doubts_s = 0.0f;
        m.hold = std::max(m.hold, 0.1f);
        return (m.lost_s += dt) < 0.8f;
    }
    if (m.since_hurt < 1.0f || army_.own_sight_age[e] < 0.3f || m.checks_s > kMistakeFor) return false; // a real one, or they have had a proper look
    const Vec3 chest = tc_feet_of(who) + Vec3{ 0.0f, kTcChestAt[tc_stance_of(who)], 0.0f };
    m.lost_s = can_see(tc_feet_of(e) + Vec3{ 0.0f, kTcEyeAt[tc_stance_of(e)], 0.0f }, chest) ? 0.0f : m.lost_s + dt;
    if (m.lost_s > 1.4f || flat_distance(tc_feet_of(e), chest) < 0.6f * kMistakeFrom) return false;
    m.hold = std::max(m.hold, 0.1f);
    m.doubts = chest;
    m.doubts_s = m.lost_s <= 0.0f ? 0.1f : 0.0f;
    m.aims_s += dt;
    return true;
}

// HARDCORE shows no names, and a spy wears the wrong uniform. Whoever has not seen them set out may take them for one of the others
// when they come into view, the likelier the further off they are. But only until somebody shouts.
void WarSimulation::Impl::tc_mistakes(float dt) {
    if (rule(TcRule::NameTags) || !rule(TcRule::FriendlyFire)) return;
    const uint32_t n = bots();
    for (size_t k = 0u; k < mistaken_.size();) {
        const uint32_t e = mistaken_[k];
        if (e < n && tc_[e].mistaken && tc_fires_by_mistake(e, dt)) {
            ++k;
            continue;
        }
        if (e < n && tc_[e].mistaken) {
            TcSoldier& m = tc_[e];
            TcSoldier& b = tc_of(m.checks);
            if (m.tries >= 3u && seat_of(m.checks) != nullptr && tc_is_up(m.checks)) {
                TcTurn turn(*this, m.checks);
                tc_jeer(m.checks, e, false);
            }
            knows_.insert(acquainted(e, b.life_no));
            if (b.checked_by == e) b.checked_by = kTcNobody;
            b.mixed_up_s = kMistakePause;
            m.mistaken = false;
            m.checks = m.heads_for = kTcNobody;
            m.doubts_s = 0.0f;
        }
        mistaken_[k] = mistaken_.back();
        mistaken_.pop_back();
    }
    constexpr uint32_t kEvery = 10u; // ticks
    if (sim_tick_ % kEvery != 0u) return;
    const float since = dt * static_cast<float>(kEvery);
    const auto comes_into_view = [&](uint32_t who, bool sets_out) {
        if (who == kTcNobody || !tc_somebody(who) || !tc_is_up(who)) return;
        TcSoldier& b = tc_of(who);
        if (b.uniform == 0u || b.uniform == tc_team_of(who)) return;
        b.mixed_up_s = std::max(0.0f, b.mixed_up_s - since);
        if (b.scene >= 0 || (!sets_out && (b.checked_by != kTcNobody || b.mixed_up_s > 0.0f))) return;
        const uint8_t team = tc_team_of(who);
        const Vec3 at = tc_feet_of(who);
        uint32_t first = kTcNobody;
        float first_d = kMistakeTo;
        for (uint32_t e = 0u; e < n; ++e) {
            if (army_.alive[e] == 0u || army_.team[e] != team || e == who || army_.in_vehicle_cabin[e] != 0u) continue;
            const float d = flat_distance(tc_feet_of(e), at);
            if (sets_out) {
                if (d < kSawThemDress) knows_.insert(acquainted(e, b.life_no));
                continue;
            }
            if (d < kMistakeFrom || d >= first_d) continue;
            const TcSoldier& m = tc_[e];
            uint64_t roll = acquainted(e, b.life_no) * 0x9E3779B97F4A7C15ULL ^ (static_cast<uint64_t>(config_.seed) << 1u); // the same every time they look
            next_u64(roll);
            const float odds = kMistakeOdds * saturate((d - kMistakeFrom) / 40.0f) * (1.35f - 0.7f * m.talent.wits);
            if (next_f01(roll) > odds) continue;
            if (m.uniform != 0u || m.carries != TcCarries::All || m.checks != kTcNobody || m.patient != kTcNobody || m.client != kTcNobody || m.crate >= 0 || m.scene >= 0 ||
                m.task.t >= 0.0f || m.helped != 0u || m.since_hurt < 2.0f || army_.own_sight_age[e] < 1.0f || army_.reload_timer[e] > 0.0f || tc_same_squad(e, who)) continue;
            if (knows_.contains(acquainted(e, b.life_no)) || !tc_faces(e, at, kMistakeTo, 0.5f)) continue;
            first = e;
            first_d = d;
        }
        if (first == kTcNobody) return;
        TcSoldier& m = tc_[first];
        m.mistaken = true;
        m.checks = who;
        m.checks_s = m.lost_s = m.aims_s = 0.0f;
        m.tries = 0u;
        b.checked_by = first;
        mistaken_.push_back(first);
    };
    for (const TcSpy& s : spies_) {
        comes_into_view(s.who, s.on_s < 4.0f);
        for (const uint32_t g : s.guests) comes_into_view(g, false);
    }
    for (const TcSpy& g : gang_) comes_into_view(g.who, g.on_s < 4.0f);
}

// ---------------------------------------------------------------------------------------------------------------------
// Whom the server throws out: for shooting their own, or for doing nothing. Only ever a player, never a bot.
// ---------------------------------------------------------------------------------------------------------------------
void WarSimulation::Impl::tc_watch_player(float dt, const PlayerInputState& in) {
    if (thrown_out_ != TcThrownOut::No) {
        // Their program leaves as soon as it hears of it. On a server the next one starts with a clean sheet
        if ((idle_s_ += dt) < 3.0f && !player_.menu_bg_mode) return;
        thrown_out_ = TcThrownOut::No;
        idle_s_ = 0.0f;
        if (own_kills_.size() == tc_.size()) own_kills_[tc_slot(me_)] = 0u;
    }
    if (player_.menu_bg_mode || player_.free_cam || !tc_is_up(me_) || tc_nobody_moves() || out_touched(in)) idle_s_ = 0.0f;
    else idle_s_ += dt;
    const int kills = match_config_.tc_server.Of(TcRule::KickTeamKills), wait = match_config_.tc_server.Of(TcRule::KickIdle);
    if (kills > 0 && !player_.menu_bg_mode && own_kills_.size() == tc_.size() && own_kills_[tc_slot(me_)] >= kills) thrown_out_ = TcThrownOut::TeamKills;
    else if (wait > 0 && idle_s_ >= static_cast<float>(wait)) thrown_out_ = TcThrownOut::Idle;
    if (thrown_out_ != TcThrownOut::No) idle_s_ = 0.0f;
}

// The electricity of a TC level: cabinets on the walls cut a hall off, and everything in it that needs current stops. Member
// functions of WarSimulation::Impl, included at the end of war_simulation.cpp. TC has nothing of the kind, this is ours; see
// core/tc_power.h and TcHouseRules::power_cuts.
//
// In the dark nobody sees further than a person at the screen would: shows_ says from how far off somebody can be made out, for
// bots, for spies' witnesses and for [Q] alike. A shot, a lamp or an emergency light gives people away. used_ says how far
// somebody's eyes have got used to the dark; the picture goes by the same number (PlayerHudState::night_eyes).

namespace {

constexpr float kAsAlways = 1e4f;    // m: light enough
constexpr float kBreakerReach = 1.6f;
constexpr float kFlashShows = 0.35f; // s that a shot leaves behind in the eyes of the others
constexpr float kLampLights = 25.0f, kLampCone = 0.95f; // how far a lamp under a gun shines, and how wide (a cosine)
constexpr float kRedLight = 4.0f;    // m around an emergency light
// Eyes that come from the light see half as far as later on. A shot takes a third of that away again: kFlashCosts a second,
// as long as a muzzle flash counts (0.085 s)
constexpr float kFreshEyes = 0.5f, kUsedAfter = 10.0f, kUnusedAfter = 1.5f, kFlashCosts = 4.0f, kFlashBlinds = 14.0f;

// %K = whoever did it, %S = which part of the station
constexpr const char* kDarkBy[] = {
    "%K forgot to pay the power bill for the %S.",
    "%K found the fuse box. Everybody else is looking for the floor of the %S.",
    "The %S is closed for romantic lighting. Ask %K.",
    "%K says it hides the bad aim.",
    "%K pulled the plug at the %S. Rats 1, humans 0.",
    "Budget cuts at the %S. %K did the cutting.",
    "%K turned the %S into a very expensive haunted house.",
    "%K is saving energy at the %S. Yours, mostly.",
};
constexpr const char* kDark[] = {
    "Somebody switched off the %S. It was not the janitor.",
    "The %S just went dark. Stay calm and stab responsibly.",
    "Power failure at the %S. Please hold hands with a stranger.",
    "The %S has left the grid.",
    "Lights out at the %S. Trust nobody, least of all your friends.",
    "The %S is now a listening exercise.",
};
constexpr const char* kDarkBlown[] = {
    "%K repaired the fuse box at the %S with explosives. It did not help.",
    "%K has uninstalled the fuse box at the %S.",
    "Warranty void at the %S. %K knows why.",
    "%K shot the lights out at the %S. All of them.",
};
constexpr const char* kDarkMine[] = {
    "You pulled the plug at the %S. Now be quick.",
    "Lights out at the %S. Nobody saw it was you. Nobody sees anything.",
    "You cut the power. Your mother would be proud, if she could see it.",
    "The %S is dark. So are your intentions.",
};
constexpr const char* kBackBy[] = {
    "%K found the light switch at the %S. Everybody blinks.",
    "%K paid the power bill for the %S.",
    "%K is afraid of the dark. The %S has power again.",
    "%K ruined the mood at the %S.",
};
constexpr const char* kBack[] = {
    "The %S has power again. Act natural.",
    "Power is back at the %S. Put the knives away.",
    "Let there be light at the %S. And a body count.",
};

} // namespace

// A new round: everything burns.
void WarSimulation::Impl::tc_reset_power() {
    const bool can = house_.power_cuts > 0u && !level_power_.Empty() && rules_ != nullptr;
    power_.assign(can ? level_power_.sections.size() : 0u, PowerState{});
    power_watch_.assign(power_.size(), TcPowerWatch{});
    power_hit_by_.assign(level_power_.boxes.size(), kTcNobody);
    power_told_s_ = 1e3f;
    power_quiet_s_ = 75.0f;
    dark_ = false;
}

// Before anything moves that needs current
void WarSimulation::Impl::tc_run_power(float dt) {
    if (power_.empty()) return;
    if ((house_.power_cuts == 0u) && !dark_) { // switched off in the middle of a round
        tc_reset_power();
        return;
    }
    power_told_s_ += dt;
    power_quiet_s_ = std::max(0.0f, power_quiet_s_ - dt);
    for (uint32_t s = 0u; s < power_.size(); ++s) {
        PowerState& p = power_[s];
        TcPowerWatch& w = power_watch_[s];
        p.since = std::min(1000.0f, p.since + dt);
        w.steady_s = std::max(0.0f, w.steady_s - dt);
        if (!p.off) continue;
        w.wits -= dt;
        if (w.back_in > 0.0f && (w.back_in -= dt) <= 0.0f) tc_switch_power(s, false, kTcNobody, {});
    }
    tc_plan_power();
    dark_ = std::any_of(power_.begin(), power_.end(), [](const PowerState& p) { return PowerIsOut(p); });
    level_moves_.Power(power_);
}

// `by` = kTcNobody: it comes back by itself. `broken`: it was not the switch, somebody has shot the cabinet or blown it up.
void WarSimulation::Impl::tc_switch_power(uint32_t section, bool off, uint32_t by, const Vec3& at, bool broken) {
    if (section >= power_.size() || power_[section].off == off) return;
    PowerState& p = power_[section];
    TcPowerWatch& w = power_watch_[section];
    p.off = off;
    p.since = 0.0f;
    w.sent = kTcNobody;
    w.by = by;
    w.team = by == kTcNobody ? uint8_t{ 0u } : tc_team_of(by);
    if (off) {
        w.back_in = house_.power_cuts >= TcHouseRules::kForGood ? -1.0f : static_cast<float>(house_.power_cuts);
        w.wits = 9.0f + 11.0f * next_f01(main_rng_);
        power_quiet_s_ = std::max(power_quiet_s_, 100.0f + 90.0f * next_f01(main_rng_));
    } else {
        w.steady_s = 20.0f;
    }
    // The switch where it was thrown, and a click from every cabinet of the section when it was nobody
    static const uint32_t kClick = TcName("sound/levels/power/switch");
    static const uint32_t kSpark = TcName("sound/destruction/electronics/destruction_electrical_spark_short_single");
    if (by != kTcNobody) {
        if (!broken) frame_named_sounds_.push_back({ kClick, at, 1.0f });
        if (off) frame_named_sounds_.push_back({ kSpark, at, 1.0f });
    } else {
        for (const PowerBox& b : level_power_.boxes) if (b.section == section) frame_named_sounds_.push_back({ kClick, b.front, 1.0f });
    }
    tc_tell_power(section, off, by, broken);
}

// The server comments on it. Nobody learns the name of a spy that way, and nobody is told who did it by themselves.
void WarSimulation::Impl::tc_tell_power(uint32_t section, bool off, uint32_t by, bool broken) {
    const bool person = by != kTcNobody && (seat_of(by) != nullptr || tc_thinker(by) != nullptr), hidden = by != kTcNobody && tc_of(by).uniform != 0u;
    if (!person && power_told_s_ < 25.0f) return;
    power_told_s_ = 0.0f;
    uint64_t roll = (static_cast<uint64_t>(config_.seed) << 32) ^ (sim_tick_ * 0x9E3779B97F4A7C15ULL) ^ (section * 0xD6E8FEB86659FD93ULL);
    next_u64(roll);
    const auto say = [&](std::span<const char* const> list) {
        const char* const line = tc_fresh(list, roll);
        heckled_[heckled_at_++ % heckled_.size()] = line;
        std::string text = tc_jest(line, kTcNobody, by, 0u), hall = level_power_.sections[section].name;
        for (char& c : hall) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        for (size_t k = 0u; (k = text.find("%S")) != std::string::npos;) text.replace(k, 2u, hall);
        return text;
    };
    const bool named = by != kTcNobody && !hidden;
    const std::string all = say(off ? (named ? (broken ? std::span<const char* const>(kDarkBlown) : std::span<const char* const>(kDarkBy)) : std::span<const char* const>(kDark))
                                    : (named ? std::span<const char* const>(kBackBy) : std::span<const char* const>(kBack)));
    tc_tell_all("[SERVER] " + all);
    for (Thinker& t : thinkers_) if (t.who != by) tc_thinker_hears(t, 0u, (off ? "the lights are out: " : "the lights are back on: ") + level_power_.sections[section].name, "lights " + std::to_string(section));
    for_turns([&] { tc_yell(me_ == by && off ? say(kDarkMine) : all, TcMessageTone::Neutral); });
}

int32_t WarSimulation::Impl::tc_power_box() const {
    if (power_.empty() || !tc_on_the_field(me_) || player_.in_vehicle_idx >= 0) return -1;
    const Vec2 look{ std::sin(player_.yaw), std::cos(player_.yaw) };
    int32_t best = -1;
    float least = kBreakerReach;
    for (size_t k = 0u; k < level_power_.boxes.size(); ++k) {
        const PowerBox& b = level_power_.boxes[k];
        const Vec3 to = b.front - player_.pos;
        const float d = std::hypot(to.x, to.z);
        if (d > least || std::fabs(to.y - 0.6f) > 1.0f || to.x * b.out.x + to.z * b.out.z > -0.05f) continue; // from the front
        if (d > 0.4f && to.x * look.x + to.z * look.y < 0.6f * d) continue;
        least = d;
        best = static_cast<int32_t>(k);
    }
    return best;
}

// Somebody has hit something that may be one of the cabinets
void WarSimulation::Impl::tc_power_hit(uint32_t placement, uint32_t by) {
    if (power_.empty()) return;
    for (size_t k = 0u; k < level_power_.boxes.size(); ++k) if (level_power_.boxes[k].placement == placement) power_hit_by_[k] = by;
}

// Right after the light has come back a stray shot of a bot does not put it out again. Of a person nobody knows whether they mean it.
bool WarSimulation::Impl::tc_steady(uint32_t section, uint32_t by) const {
    return power_watch_[section].steady_s > 0.0f && (by == kTcNobody || seat_of(by) == nullptr);
}

// Something goes off right beside one
void WarSimulation::Impl::tc_power_shaken(const TcBlast& b) {
    if (power_.empty() || b.damage < 60.0f) return;
    for (size_t k = 0u; k < level_power_.boxes.size(); ++k) {
        const PowerBox& box = level_power_.boxes[k];
        const Vec3 front = box.front + box.out * 0.15f;
        const float d = distance(b.pos, front);
        if (d > b.radius) continue;
        power_hit_by_[k] = b.by;
        if (d > std::min(2.0f, 0.5f * b.radius) || power_[box.section].off || tc_steady(box.section, b.by)) continue;
        ShotHit h;
        if (d > 0.3f && tc_ray(b.pos, front, h, UINT32_MAX, true) && h.placement != box.placement) continue;
        tc_switch_power(box.section, true, b.by, box.front, true);
    }
}

// One loses its doors: that is the end of the light, too
void WarSimulation::Impl::tc_power_broken() {
    if (power_.empty()) return;
    for (const TcBreak& gone : destruction_.breaks) {
        for (size_t k = 0u; k < level_power_.boxes.size(); ++k) {
            const PowerBox& box = level_power_.boxes[k];
            const uint32_t by = power_hit_by_[k];
            if (box.placement != gone.placement || power_[box.section].off || tc_steady(box.section, by)) continue;
            tc_switch_power(box.section, true, by, box.front, true);
        }
    }
}

uint32_t WarSimulation::Impl::tc_before_box(uint32_t box) const {
    const PowerBox& b = level_power_.boxes[box];
    const Vec3 before = b.front + b.out * 0.7f - Vec3{ 0.0f, 0.55f, 0.0f };
    const uint32_t at = nav_.find_nearest_node_3d(before.x, before.y, before.z, true);
    return at < nav_.num_nodes() && distance_sq({ nav_.node_x[at], nav_.node_y[at], nav_.node_z[at] }, before) <= 1.2f * 1.2f ? at : UINT32_MAX;
}

// Bots in the dark: after a while one of them goes and puts the light back on. And once in a while somebody clever, on the way
// round the back, finds that they would rather not be seen.
void WarSimulation::Impl::tc_plan_power() {
    const uint32_t n = bots();
    if (n == 0u || tc_nobody_moves()) return;
    for (uint32_t s = 0u; s < power_.size(); ++s) {
        TcPowerWatch& w = power_watch_[s];
        const bool off = power_[s].off;
        if (w.sent != kTcNobody && !(w.sent < n && tc_is_up(w.sent) && tc_[w.sent].fetches == TcFetch::Breaker)) {
            w.sent = kTcNobody;
            w.wits = std::max(w.wits, 3.0f);
        }
        if (w.sent != kTcNobody || (sim_tick_ + 5u * s) % 20u != 0u || (off ? w.wits > 0.0f : w.steady_s > 0.0f || power_quiet_s_ > 0.0f)) continue;
        const float reach = off ? 15.0f : 7.0f;
        float least = reach;
        uint32_t who = kTcNobody, box = 0u, node = UINT32_MAX;
        for (uint32_t k = 0u; k < level_power_.boxes.size(); ++k) {
            const PowerBox& b = level_power_.boxes[k];
            if (b.section != s) continue;
            const uint32_t at = tc_before_box(k);
            if (at >= nav_.num_nodes()) continue;
            // Whose it is that is fought over here
            int32_t owner = 0;
            float near_flag = 60.0f;
            if (!IsRushMode(match_config_.mode)) for (const RuntimeControlPoint& cp : cps_) {
                const float d = flat_distance(cp.def.pos, b.front) + 3.0f * std::fabs(cp.def.pos.y - b.front.y);
                if (d < near_flag) near_flag = d, owner = cp.owner_team;
            }
            const int x0 = grid_.cell_x(b.front.x - reach), x1 = grid_.cell_x(b.front.x + reach);
            const int z0 = grid_.cell_z(b.front.z - reach), z1 = grid_.cell_z(b.front.z + reach);
            for (int cz = z0; cz <= z1; ++cz) for (int cx = x0; cx <= x1; ++cx) {
                uint32_t i = grid_.cell_head[static_cast<uint32_t>(cz * SpatialGrid::kGridDim + cx)].load(std::memory_order_relaxed);
                for (; i != SpatialGrid::kInvalidId; i = grid_.next_soldier[i]) {
                    if (i >= n || !tc_is_up(i)) continue;
                    const Vec3 feet = tc_feet_of(i);
                    const float d = flat_distance(feet, b.front);
                    if (d > least || (d == least && i > who) || std::fabs(feet.y + 0.55f - b.front.y) > 1.2f) continue;
                    const TcSoldier& me = tc_[i];
                    if (!off && d < 2.2f && tc_disguised(i) && tc_eyes_on(feet, tc_team_of(i) == 1u ? 2u : 1u, kTcNobody) < 0.8f) { // a spy, in passing
                        tc_switch_power(s, true, i, b.front);
                        break;
                    }
                    if (army_.own_sight_age[i] < 1.5f || me.since_hurt < 1.0f || me.carries != TcCarries::All || me.fetches != TcFetch::Nothing || me.errand != UINT32_MAX ||
                        me.patient != kTcNobody || me.client != kTcNobody || me.crate >= 0 || me.scene >= 0 || me.led || tc_spy(i) != nullptr) continue;
                    if (off) {
                        if (w.team == army_.team[i] && power_[s].since < 28.0f) continue; // they wanted it like this
                    } else {
                        const TcMind& m = minds_[i];
                        if (m.aim != TcAim::Sneak && m.party == 0u && !crews_[i >> 2u].good) continue;
                        if (IsRushMode(match_config_.mode) ? army_.team[i] != 1u : owner == static_cast<int32_t>(army_.team[i])) continue;
                        // Each of them thinks of it or does not, for as long as they live
                        if (PowerChance(i * 8u + s, tc_[i].life_no) > 0.35f) continue;
                    }
                    if (!can_see(feet + Vec3{ 0.0f, 1.5f, 0.0f }, b.front + b.out * 0.25f)) continue;
                    least = d;
                    who = i;
                    box = k;
                    node = at;
                }
            }
        }
        if (who == kTcNobody || power_[s].off != off) continue;
        TcSoldier& goes = tc_[who];
        goes.fetches = TcFetch::Breaker;
        goes.fetch = box * 2u + (off ? 0u : 1u);
        goes.errand = node;
        goes.errand_s = 0.0f;
        army_.wp_count[who] = army_.wp_index[who] = 0u;
        w.sent = who;
    }
}

// ---- What can be seen in the dark ----

bool WarSimulation::Impl::tc_dark_at(const Vec3& at) const {
    const int32_t s = level_power_.At(at + Vec3{ 0.0f, 0.9f, 0.0f });
    if (s < 0 || !PowerIsOut(power_[static_cast<size_t>(s)])) return false;
    for (const Vec3& l : level_power_.sections[static_cast<size_t>(s)].lights) if (distance_sq(l, at + Vec3{ 0.0f, 0.9f, 0.0f }) < kRedLight * kRedLight) return false;
    return true;
}

bool WarSimulation::Impl::tc_has_lamp_on(uint32_t who) const {
    if (const TcSeat* s = seat_of(who)) {
        const PlayerState& p = s->player_;
        return p.player_alive && p.tc.light && HandHasLight(p.loadout.for_kit(p.kit), p.active_slot);
    }
    const BotGear& g = army_.gear[who];
    const KitEquipSlot slot = static_cast<KitEquipSlot>(army_.active_slot[who]);
    if (slot == KitEquipSlot::Sidearm) return TcSidearm(g.sidearm, 1u).light;
    return slot == KitEquipSlot::Primary && (static_cast<UnderbarrelAttachment>(g.underbarrel) == UnderbarrelAttachment::TacticalLight ||
                                             static_cast<BarrelAttachment>(g.barrel) == BarrelAttachment::TacticalLight);
}

// How much better or worse than most somebody sees at night: some have an infrared sight, and all need a while to get used to it
float WarSimulation::Impl::tc_night_eyes(uint32_t who) const {
    const float used = used_.size() == tc_.size() ? lerp(kFreshEyes, 1.0f, used_[tc_slot(who)]) : kFreshEyes;
    if (const TcSeat* s = seat_of(who)) {
        const PlayerState& p = s->player_;
        const bool warm = p.active_slot == KitEquipSlot::Primary && p.ads_blend > 0.5f && p.loadout.for_kit(p.kit).optic == OpticAttachment::Irnv;
        return warm ? 12.0f : 1.2f * used;
    }
    if (static_cast<KitEquipSlot>(army_.active_slot[who]) == KitEquipSlot::Primary && static_cast<OpticAttachment>(army_.gear[who].optic) == OpticAttachment::Irnv) return 12.0f;
    return (0.8f + 0.4f * tc_[who].talent.wits) * used;
}

// A blast blinds everybody around who had got used to the dark
void WarSimulation::Impl::tc_dazzled(const TcBlast& b) {
    if (!dark_ || used_.size() != tc_.size()) return;
    for (uint32_t k = 0u; k <= army_.active_count; ++k) {
        const uint32_t who = tc_nth(k);
        float& used = used_[tc_slot(who)];
        if (used > 0.0f && tc_is_up(who)) used = std::min(used, saturate((distance(tc_feet_of(who), b.pos) - 14.0f) / 20.0f));
    }
}

bool WarSimulation::Impl::tc_makes_out(uint32_t who, uint32_t whom) const {
    if (!dark_ || shows_.size() != tc_.size()) return true;
    const float shows = shows_[tc_slot(whom)] * tc_night_eyes(who);
    return distance_sq(tc_feet_of(who), tc_feet_of(whom)) <= shows * shows;
}

// Everybody's shows_ and used_ for this tick. Before phase 3, which only reads them.
void WarSimulation::Impl::tc_look_at_dark(float dt) {
    if (!dark_) {
        used_.clear();
        return;
    }
    if (lit_s_.size() != tc_.size()) lit_s_.assign(tc_.size(), 0.0f);
    if (used_.size() != tc_.size()) used_.assign(tc_.size(), 0.0f);
    shows_.assign(tc_.size(), kAsAlways);
    static thread_local std::vector<uint32_t> hidden, lamps, there, flashes;
    hidden.clear();
    lamps.clear();
    there.clear();
    flashes.clear();
    for (uint32_t k = 0u; k <= army_.active_count; ++k) {
        const uint32_t who = tc_nth(k);
        const size_t at = tc_slot(who);
        if (!tc_is_up(who)) {
            used_[at] = 0.0f;
            continue;
        }
        const bool fires = who == kTcMe ? home_.player_muzzle_timer_ > 0.0f : snap_muzzle_timer_[who] > 0.0f;
        lit_s_[at] = fires ? kFlashShows : std::max(0.0f, lit_s_[at] - dt);
        const bool lamp = tc_has_lamp_on(who), dark = tc_dark_at(tc_feet_of(who));
        if (lamp) lamps.push_back(who);
        if (dark) there.push_back(who);
        if (dark && fires) flashes.push_back(who);
        used_[at] = saturate(used_[at] + (!dark ? -dt / kUnusedAfter : fires ? -dt * kFlashCosts : lamp ? (0.4f - used_[at]) * std::min(1.0f, dt) : dt / kUsedAfter));
        if (lamp || lit_s_[at] > 0.0f || !dark) continue;
        const uint32_t stance = tc_stance_of(who);
        const bool runs = who == kTcMe ? home_.player_.sprinting : (snap_low_[who] & 4u) != 0u;
        shows_[at] = stance == 2u ? 2.4f : (stance == 1u ? 3.4f : (runs ? 7.0f : 5.0f));
        hidden.push_back(who);
    }
    const auto looks = [&](uint32_t who) {
        const TcSeat* const s = seat_of(who);
        const float yaw = s ? s->player_.yaw : army_.aim_yaw[who];
        return Vec3{ std::sin(yaw), 0.0f, std::cos(yaw) };
    };
    // What the flashes and lamps of others do to somebody touches nobody else, so several threads can go through them
    struct Shine { uint32_t who; Vec3 from, dir; };
    static thread_local std::vector<Shine> s_shots, s_lamps;
    std::vector<Shine>& shots = s_shots; // this thread's lists, for the others too
    std::vector<Shine>& shine = s_lamps;
    shots.clear();
    shine.clear();
    for (const uint32_t f : flashes) shots.push_back({ f, tc_feet_of(f), {} });
    if ((sim_tick_ & 3u) == 0u) for (const uint32_t l : lamps) shine.push_back({ l, tc_feet_of(l) + Vec3{ 0.0f, kTcEyeAt[tc_stance_of(l)], 0.0f }, looks(l) });
    if (shots.empty() && shine.empty()) return;
    const std::vector<uint32_t>& those = there;
    for_each_of(those.size(), 8u, [&](size_t k) {
        const uint32_t e = those[k];
        const Vec3 feet = tc_feet_of(e), ahead = looks(e);
        float& used = used_[tc_slot(e)];
        // Somebody else's shots before one's eyes
        for (const Shine& f : shots) {
            const Vec3 to = f.from - feet;
            const float d2 = dot(to, to);
            if (e == f.who || d2 > kFlashBlinds * kFlashBlinds || dot(to, ahead) < 0.4f * std::sqrt(d2)) continue;
            used = std::max(0.0f, used - dt * kFlashCosts * (1.0f - std::sqrt(d2) / kFlashBlinds));
        }
        // Whom the lamps of others fall on: they can be seen, and with the lamp in their face they see nothing themselves
        const Vec3 chest = feet + Vec3{ 0.0f, kTcChestAt[tc_stance_of(e)], 0.0f };
        for (const Shine& l : shine) {
            const bool hides = shows_[tc_slot(e)] < kAsAlways;
            if (!hides && used <= 0.0f) break;
            const Vec3 to = chest - l.from;
            const float d2 = dot(to, to);
            if (e == l.who || d2 > kLampLights * kLampLights || dot(to, l.dir) < kLampCone * std::sqrt(d2)) continue;
            const bool in_the_face = dot(to, ahead) < -0.5f * std::sqrt(d2);
            if ((!hides && !in_the_face) || !can_see(l.from, l.from + to)) continue;
            if (hides) {
                lit_s_[tc_slot(e)] = std::max(lit_s_[tc_slot(e)], 6.0f * dt);
                shows_[tc_slot(e)] = kAsAlways;
            }
            if (in_the_face) used = 0.0f;
        }
    });
}

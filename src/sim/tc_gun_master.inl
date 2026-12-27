// Gun Master, a mode of TC's Close Quarters: everybody gets on through the same list of weapons. Each has the weapon of their level
// and a knife, nothing else. So many kills with it, and the next one is theirs; a knife takes a level off whoever it finds and gives
// one to the hand that holds it. The first with a kill on the last level wins the round for their side. Part of war_simulation.cpp.

// The class whose kit such a gun belongs to: the player's own, if it does
static KitId tc_class_for(uint16_t gun, KitId own) {
    const uint8_t classes = TcPrimary(static_cast<PrimaryWeaponId>(gun)).classes;
    for (const KitId k : { own, KitId::Assault, KitId::AntiTank, KitId::Support, KitId::Sniper }) if ((classes & KitClassBit(k)) != 0u) return k;
    return own;
}

// The list of the level, ready to be handed out. What this game does not know is left out.
void WarSimulation::Impl::tc_read_gun_levels() {
    using U = UnderbarrelAttachment;
    using B = BarrelAttachment;
    using K = assets::TcPartKind;
    gun_levels_.clear();
    gun_steps_.assign(tc_.size(), {});
    gun_lead_ = gun_won_by_ = kTcNobody;
    if (match_config_.mode != GameMode::GunMaster) return;
    for (const TcGunMasterRules::Level& l : rules_->gun_master.levels) {
        const auto is = [&](std::string_view unlock) { return !unlock.empty() && l.weapon.starts_with(unlock) && (l.weapon.size() == unlock.size() || l.weapon.substr(unlock.size()) == "_gm"); };
        TcGunLevel g;
        g.kills = std::max(1, l.kills);
        KitLoadoutSelection& s = g.sel;
        s = KitLoadoutSelection{};
        s.tc_rules = true;
        s.gadget1 = s.gadget2 = s.gadget3 = KitGadgetId::None;
        s.primary_weapon_id = static_cast<uint16_t>(PrimaryWeaponId::P90); // under which nothing can hang
        const auto gun = std::find_if(std::begin(kTcPrimaries) + 1, std::end(kTcPrimaries), [&](const TcPrimaryInfo& p) { return is(p.unlock); });
        const auto pistol = std::find_if(std::begin(kTcSidearms) + 1, std::end(kTcSidearms), [&](const TcSidearmInfo& p) { return is(p.unlock); });
        if (gun != std::end(kTcPrimaries)) {
            g.carries = TcCarries::Gun;
            g.arm = { TcArmKind::Gun, gun->id };
            s.primary_weapon_id = gun->id;
            const TcGunOptions& fits = TcGunOptionsFor(static_cast<PrimaryWeaponId>(gun->id));
            const auto rail = [&](U u) { if (fits.fits(u)) s.underbarrel = u; };
            const auto other = [&](B b, U u) { if (fits.fits(b)) s.barrel = b; else if (u != U::None) rail(u); };
            for (const std::string& with : l.with) {
                const assets::TcPart part = assets::ClassifyTcUnlock(with);
                switch (part.kind) {
                case K::Optic: s.optic = part.optic; break;
                case K::Foregrip: rail(U::Foregrip); break;
                case K::Bipod: rail(U::Bipod); break;
                case K::StraightPull: rail(U::StraightPull); break;
                case K::HeavyBarrel: other(B::HeavyBarrel, U::None); break;
                case K::Suppressor: other(B::Suppressor, U::Suppressor); break;
                case K::FlashSuppressor: other(B::FlashSuppressor, U::FlashSuppressor); break;
                case K::Laser: other(B::LaserSight, U::LaserSight); break;
                case K::Light: other(B::TacticalLight, U::TacticalLight); break;
                case K::ExtendedMag: other(B::ExtendedMag, U::ExtendedMag); break;
                case K::Buckshot: other(B::Buckshot, U::None); break;
                case K::Flechette: other(B::Flechette, U::None); break;
                case K::Frag: other(B::FragShells, U::None); break;
                case K::Slug: other(B::Slug, U::None); break;
                default: break;
                }
            }
        } else if (pistol != std::end(kTcSidearms)) {
            g.carries = TcCarries::Pistol;
            g.arm = { TcArmKind::Sidearm, pistol->id };
            s.sidearm_id = pistol->id;
        } else if (l.weapon.starts_with("u_m320")) {
            const auto has = [&](const char* what) { return l.weapon.find(what) != std::string::npos; };
            s.gadget1 = has("lvg") ? KitGadgetId::M320Lvg : has("buck") ? KitGadgetId::M320Buckshot : KitGadgetId::M320GrenadeLauncher;
            g.carries = TcCarries::Launcher;
            g.arm = { TcArmKind::Gadget, static_cast<uint8_t>(s.gadget1) };
        } else if (l.weapon.find("knife") != std::string::npos) {
            g.carries = TcCarries::Knife;
            g.arm = { TcArmKind::Knife, 0u };
        } else {
            continue;
        }
        gun_levels_.push_back(g);
        if (gun_levels_.size() == kGunLevels) break;
    }
}

const TcGunLevel& WarSimulation::Impl::tc_level_of(uint32_t who) const {
    return gun_levels_[std::min<size_t>(gun_steps_[tc_slot(who)].level, gun_levels_.size() - 1u)];
}

// With more people about than TC had, kills come quicker. All but the last weapon ask for more of them then, so that a round
// lasts as long.
int32_t WarSimulation::Impl::tc_level_kills(size_t level) const {
    if (level >= gun_levels_.size()) return 1;
    if (level + 1u == gun_levels_.size()) return gun_levels_[level].kills;
    return std::max(1, static_cast<int32_t>(std::lround(static_cast<float>(gun_levels_[level].kills) * match_.scale)));
}

// Somebody gets the weapon of their level: when they deploy, and in the middle of a fight when they have moved
void WarSimulation::Impl::tc_take_level(uint32_t who, bool deploys) {
    TcTurn turn(*this, who);
    if (gun_steps_.size() < tc_.size()) gun_steps_.resize(tc_.size()); // the very first ones come before the round begins
    const TcGunLevel& l = tc_level_of(who);
    const uint8_t team = tc_team_of(who);
    TcSoldier& s = tc_of(who);
    s.carries = l.carries;
    s.perks = 0u;
    const KitEquipSlot slot = TcMainSlot(l.carries);
    if (who != me_) {
        army_.gear[who] = GearOf(l.sel);
        const BotGear& gear = army_.gear[who];
        const KitLoadoutSelection sel = GearSelection(gear);
        tc_guns_[who] = EvalTcShotBallistics(bot_gun_spec(who, UniformOf(team) - 1u, std::min<uint32_t>(army_.kit_id[who], 4u)), sel);
        const TcEvaluatedShotBallistics &gun = tc_guns_[who], pistol = EvalTcShotBallistics(SidearmSpecFor(sel, team), sel);
        const bool shoots = l.carries == TcCarries::Gun, sidearm = l.carries == TcCarries::Pistol;
        const TcWeaponCategory cat = TcPrimary(static_cast<PrimaryWeaponId>(gear.gun)).cat;
        army_.weapon_type[who] = shoots && cat == TcWeaponCategory::LightMachineGun ? 1u : shoots && cat == TcWeaponCategory::BoltSniper ? 3u : 0u;
        army_.ammo_clip[who] = shoots ? static_cast<float>(gun.mag_size) : 0.0f;
        s.reserve = static_cast<int16_t>(shoots ? std::clamp(gun.MaxReserve(), 0, 30000) : 0);
        army_.sidearm_ammo[who] = sidearm ? static_cast<float>(pistol.mag_size) : 0.0f;
        s.pistol_reserve = static_cast<int16_t>(sidearm ? std::clamp(pistol.MaxReserve(), 0, 30000) : 0);
        s.launcher_rounds = l.carries == TcCarries::Launcher ? uint8_t{ 1u } : uint8_t{ 0u };
        s.launcher_wait = 0.0f;
        army_.grenades_left[who] = army_.rockets_left[who] = 0u;
        s.gadget_left[0] = s.gadget_left[1] = 0u;
        s.burst_left = 0;
        army_.reload_timer[who] = 0.0f;
        if (s.scene >= 0) return; // the hands are busy, and take it up after that
        army_.active_slot[who] = static_cast<uint8_t>(slot);
        if (!deploys) army_.fire_cooldown[who] = std::max(army_.fire_cooldown[who], 0.35f + (shoots ? gun : pistol).handling.deploy_s);
        return;
    }
    TcPlayerState& b = player_.tc;
    if (b.gear_team == 0u) { // their own things wait for the next mode
        b.wears = player_.kit;
        tc_own_kit_ = player_.kit;
        tc_own_loadout_ = player_.loadout;
    }
    b.gear_team = team;
    b.carries = l.carries;
    b.perks = 0u;
    b.bolt = 0xFFu;
    for (int16_t& tube : b.loaded) tube = -1;
    player_.kit = l.carries == TcCarries::Launcher ? KitId::Assault : tc_class_for(l.sel.primary_weapon_id, b.wears);
    player_.weapon_idx = static_cast<int32_t>(player_.kit);
    KitLoadoutSelection sel = l.sel;
    sel.soldier_camo = tc_own_loadout_.for_kit(tc_own_kit_).soldier_camo;
    player_.loadout.for_kit(player_.kit) = SanitizeKitLoadout(player_.kit, sel, team);
    player_.primary_weapon_id = static_cast<uint8_t>(player_.loadout.for_kit(player_.kit).primary_weapon_id);
    player_.max_grenades = 0u;
    refill_player_ammo(player_);
    player_.grenades = 0u;
    player_.reload_timer = 0.0f;
    if (deploys) player_.active_slot = slot;
    else if (s.scene < 0) raise_tc_gun(player_, frame_audio_, slot);
}

// A line in the middle of the player's screen
void WarSimulation::Impl::tc_gun_line(const char* id, const std::string& text, TcMessageTone tone) {
    if (player_.menu_bg_mode) return;
    TcMessage m;
    std::snprintf(m.id, sizeof(m.id), "%s", id);
    std::snprintf(m.text, sizeof(m.text), "%s", text.c_str());
    m.tone = tone;
    m.life_sec = 3.0f;
    std::erase_if(tc_messages_, [](const TcMessage& o) { return !o.yell; });
    tc_messages_.push_back(m);
}

// Somebody has fallen to somebody else's weapon
void WarSimulation::Impl::tc_count_level_kill(uint32_t killer, uint32_t victim, const TcArm& arm) {
    if (gun_won_by_ != kTcNobody) return;
    const auto moves = [&](uint32_t who, int by) {
        TcGunStep& s = gun_steps_[tc_slot(who)];
        s.level = static_cast<uint8_t>(clamp_val(static_cast<int>(s.level) + by, 0, static_cast<int>(gun_levels_.size()) - 1));
        s.kills = 0u;
        s.moved = static_cast<int8_t>(by);
        s.moved_s = 0.0f;
        s.due = true;
        for_turns([&] {
            if (who == me_) by > 0 ? tc_gun_line("ID_H_AWARD_PROMOTED", "PROMOTED", TcMessageTone::Good) : tc_gun_line("ID_H_DEMOTED", "YOU HAVE BEEN DEMOTED", TcMessageTone::Bad);
            else if (by > 0 && s.level + 1u == gun_levels_.size()) tc_gun_line("", tc_shown_name(who) + " IS AT THE LAST WEAPON", tc_team_of(who) == tc_team_of(me_) ? TcMessageTone::Good : TcMessageTone::Bad);
        });
    };
    TcGunStep& k = gun_steps_[tc_slot(killer)];
    const TcGunLevel& at = tc_level_of(killer);
    const bool last = k.level + 1u >= gun_levels_.size(), knife = arm.kind == TcArmKind::Knife;
    bool up = knife && !last;
    if (arm.kind == at.arm.kind && (knife || arm.id == at.arm.id)) up = ++k.kills >= tc_level_kills(k.level) || up;
    if (up && last) {
        gun_won_by_ = killer;
        return;
    }
    if (up) moves(killer, 1);
    if (knife && gun_steps_[tc_slot(victim)].level > 0u) moves(victim, -1);
}

// Once per tick: new weapons for whoever has moved, who is ahead, and the end
void WarSimulation::Impl::tc_update_gun_master(float dt) {
    const uint32_t n = army_.active_count;
    if (gun_won_by_ != kTcNobody) {
        tc_end_round(tc_team_of(gun_won_by_));
        return;
    }
    const auto ahead = [&](uint32_t a, uint32_t b) { // a of b
        const TcGunStep &x = gun_steps_[tc_slot(a)], &y = gun_steps_[tc_slot(b)];
        return x.level != y.level ? x.level > y.level : x.kills > y.kills;
    };
    if (gun_lead_ != kTcNobody && !tc_somebody(gun_lead_)) gun_lead_ = kTcNobody;
    for (uint32_t i = 0u; i <= n; ++i) {
        const uint32_t who = tc_nth(i);
        const TcSeat* const p = seat_of(who);
        if (!tc_somebody(who) || (p && !p->took_part_)) continue;
        TcGunStep& g = gun_steps_[tc_slot(who)];
        g.moved_s = std::min(99.0f, g.moved_s + dt);
        if (gun_lead_ == kTcNobody ? g.level > 0u || g.kills > 0u : ahead(who, gun_lead_)) gun_lead_ = who;
        const bool up = tc_is_up(who);
        if (!up) g.due = false; // they get it with the next life
        else if (g.due && tc_of(who).scene < 0) {
            g.due = false;
            tc_take_level(who, false);
        }
        if (p || !up) continue;
        // Bots never run dry: whoever lives that long has found some more
        TcSoldier& s = tc_[i];
        if (s.carries == TcCarries::Gun && s.reserve <= 0) s.reserve = static_cast<int16_t>(std::max(1, tc_guns_[i].mag_size));
        else if (s.carries == TcCarries::Pistol && s.pistol_reserve <= 0) s.pistol_reserve = 15;
        else if (s.carries == TcCarries::Launcher) s.launcher_rounds = 1u;
        else if (s.carries == TcCarries::Knife) tc_hunts_with_knife(i, dt);
    }
}

// With nothing but a knife a bot goes where the next enemy is, on the shortest way. Before phase 3 only.
void WarSimulation::Impl::tc_hunts_with_knife(uint32_t i, float dt) {
    constexpr float kSmells = 45.0f; // m
    TcSoldier& s = tc_[i];
    s.heads_s -= dt;
    if (s.heads_for != kTcNobody && s.heads_s > 0.0f) return;
    s.heads_for = kTcNobody;
    s.heads_s = 0.5f;
    const Vec3 p = tc_feet_of(i);
    const uint8_t team = army_.team[i];
    float best = kSmells;
    uint32_t prey = kTcNobody;
    for (uint32_t k = 0u; k <= army_.active_count; ++k) {
        const uint32_t e = tc_nth(k);
        if (tc_team_of(e) == team || !tc_on_the_field(e) || tc_of(e).protect > 0.0f) continue;
        const Vec3 at = tc_feet_of(e);
        const float d = flat_distance(p, at) + 4.0f * std::fabs(p.y - at.y); // another floor is far away
        if (d < best) { best = d; prey = e; }
    }
    if (prey == kTcNobody) return;
    const Vec3 at = tc_feet_of(prey);
    s.heads_for = prey >= bots() ? nav_.find_nearest_node_3d(at.x, at.y, at.z, true) : army_.nav_node[prey];
}

// What the display shows of it
void WarSimulation::Impl::tc_fill_gun_master(TcMatchHud& m) const {
    m.gun.list.clear();
    if (!tc_gun_master()) return;
    TcGunMasterHud& g = m.gun;
    const TcGunStep& me = gun_steps_[tc_slot(me_)];
    for (const TcGunLevel& l : gun_levels_) {
        g.list.push_back({ static_cast<uint8_t>(l.carries == TcCarries::Pistol ? 1u : l.carries == TcCarries::Launcher ? 2u : l.carries == TcCarries::Knife ? 3u : 0u), l.arm.id });
    }
    g.level = me.level;
    g.kills = me.kills;
    g.needed = static_cast<uint16_t>(tc_level_kills(me.level));
    g.moved = me.moved_s < 6.0f ? me.moved : int8_t{ 0 };
    g.moved_s = std::min(6.0f, me.moved_s);
    if (gun_lead_ != kTcNobody) g.best = gun_steps_[tc_slot(gun_lead_)].level;
    g.leads = gun_lead_ == me_;
    g.ours.assign(g.list.size(), 0u);
    g.theirs.assign(g.list.size(), 0u);
    const uint8_t team = tc_team_of(me_);
    for (uint32_t i = 0u; i <= army_.active_count; ++i) {
        const uint32_t who = tc_nth(i);
        const TcSeat* const p = seat_of(who);
        if (!tc_somebody(who) || (p && !p->took_part_)) continue;
        std::vector<uint8_t>& side = tc_team_of(who) == team ? g.ours : g.theirs;
        uint8_t& on = side[std::min<size_t>(gun_steps_[tc_slot(who)].level, side.size() - 1u)];
        if (on < 255u) ++on;
    }
}

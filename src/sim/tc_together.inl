// Several people in one match. Everybody who has joined has a seat (tc_seat.h) and a place in the army: the last places are kept
// for them, no bot ever stands there. Their seat leads as long as they are on their feet, the place in the army follows it, so that
// bots, shots, blasts and the picture find them the way they find any bot. Member functions of WarSimulation::Impl.

// The last places of the army are for people from now on (eight or a multiple of it).
void WarSimulation::Impl::tc_keep_places(uint32_t n) {
    guests_.clear();
    guests_.resize(std::min(n, army_.active_count));
    guest_first_ = army_.active_count - static_cast<uint32_t>(guests_.size());
    for (uint32_t i = guest_first_; i < army_.active_count; ++i) tc_empty_place(i);
}

void WarSimulation::Impl::tc_empty_place(uint32_t i) {
    army_.alive[i] = 0u;
    army_.health[i] = 0.0f;
    army_.death_timer[i] = army_.respawn_timer[i] = 1e6f; // long gone, and they stay away
    army_.unspot(i);
    army_.spotted_by_player[i] = 0u;
    army_.fire_reveal_timer[i] = army_.muzzle_timer[i] = 0.0f;
    army_.engaged_enemy[i] = SpatialGrid::kInvalidId;
    army_.pos_y[i] = -500.0f;
    army_.kills[i] = army_.deaths[i] = 0u;
    tc_[i] = TcSoldier{};
    tc_[i].life = TcLife::Dead;
}

// Where fewer people are
uint8_t WarSimulation::Impl::tc_side_to_join() const {
    std::array<uint32_t, kMaxSides> n{};
    for (const std::unique_ptr<TcSeat>& g : guests_) if (g) ++n[SideIndex(static_cast<uint32_t>(g->player_.team))];
    size_t least = 0u;
    for (size_t s = 1u; s < sides(); ++s) if (n[s] < n[least]) least = s;
    return static_cast<uint8_t>(least + 1u);
}

// Somebody joins: their number, kTcNobody when every place is taken.
uint32_t WarSimulation::Impl::tc_join(uint8_t team, const std::string& name) {
    if (team < 1u || team > sides()) team = tc_side_to_join();
    for (uint32_t k = 0u; k < guests_.size(); ++k) {
        if (guests_[k]) continue;
        guests_[k] = std::make_unique<TcSeat>();
        TcSeat& s = *guests_[k];
        s.who = guest_first_ + k;
        tc_[s.who].life = TcLife::Dead;
        tc_[s.who].dropped = true; // not on the field yet: nothing falls out of their hands
        s.player_ = PlayerState{};
        s.player_.team = team;
        s.player_.player_alive = false;
        s.player_.menu_bg_mode = true;
        s.player_name_ = TcPlayerName(name);
        s.player_clan_ = TcClanOf(name);
        s.tc_feud_.assign(army_.capacity, TcFeud{});
        s.deeds_.push_back({ TcDeed::Kind::Round });
        TcTurn turn(*this, s.who);
        my_group_ = tc_free_group();
        tc_find_squad();
        return s.who;
    }
    return kTcNobody;
}

void WarSimulation::Impl::tc_goes(uint32_t who) {
    if (who == kTcMe || seat_of(who) == nullptr) return;
    {
        TcTurn turn(*this, who);
        tc_player_leaves();
    }
    guests_[who - guest_first_].reset();
    tc_count_people();
    tc_empty_place(who);
    tc_forget(who);
}

// Somebody else may get their number now: what they have laid goes with them, and nothing that is still on its way or remembered
// counts for whoever comes next.
void WarSimulation::Impl::tc_forget(uint32_t who) {
    const auto drop = [&](uint32_t& by) { if (by == who) by = kTcNobody; };
    std::erase_if(tc_things_, [&](const TcThing& t) { return t.owner == who; });
    for (TcThing& t : tc_things_) drop(t.painted_by);
    for (TcWheel& w : wheels_) {
        drop(w.painted_by);
        drop(w.by);
        for (TcWheel::Wound& x : w.wounds) if (x.by == who) x = {};
        for (TcWheelSeatState& s : w.seat) drop(s.target);
    }
    for (TcKit& k : tc_kits_) drop(k.owner);
    for (ActiveProjectile& p : projectiles_) drop(p.owner_soldier_id);
    for (ActiveGrenade& g : grenades_) drop(g.owner);
    for (TcFallingShell& s : tc_shells_) drop(s.by);
    for (TcSoldier& s : tc_) {
        for (uint32_t* n : { &s.suppressor, &s.last_harmed, &s.last_victim, &s.killer, &s.reviver, &s.client }) drop(*n);
        for (TcSoldier::Wound& w : s.wounds) if (w.by == who) w = {};
        for (uint32_t& n : s.sensed_by) drop(n);
    }
    for (RuntimeRushMcom& m : rush_mcoms_) {
        drop(m.user);
        drop(m.armed_by);
    }
    for (TcKillRow& row : tc_kill_rows_) {
        drop(row.by);
        drop(row.of);
    }
    for (TcPowerWatch& w : power_watch_) drop(w.by);
    for (uint32_t& by : power_hit_by_) drop(by);
    for (TcSpy& s : spies_) drop(s.by);
    for (TcSpy& g : gang_) drop(g.by);
    drop(gun_lead_);
    const size_t at = tc_slot(who);
    if (at < tags_lost_.size()) tags_lost_[at] = tags_taken_[at] = 0u;
    if (at < own_kills_.size()) own_kills_[at] = 0u;
    if (at < diary_.size()) diary_[at] = {};
    for (const std::unique_ptr<TcSeat>& g : guests_) {
        if (!g) continue;
        drop(g->tc_aimed_);
        drop(g->offer_by_);
        if (who < g->tc_feud_.size()) g->tc_feud_[who] = {};
    }
}

// Over to another side: into a squad with a place there, and what they have laid goes, or it would serve the side they have left
void WarSimulation::Impl::tc_goes_over(uint8_t side) {
    player_.team = side;
    my_group_ = tc_free_group();
    std::erase_if(tc_things_, [&](const TcThing& t) { return t.owner == me_; });
}

// They have pressed DEPLOY. It has to wait while the round is over or they have not been dead for long enough.
bool WarSimulation::Impl::tc_guest_deploys(uint32_t who, const DeployRequest& req) {
    if (guest_of(who) == nullptr || round_over_) return false;
    TcTurn turn(*this, who);
    if (!player_.menu_bg_mode && (player_.player_alive || tc_[who].life != TcLife::Dead || player_.respawn_delay > 0.0f)) return false;
    if (const uint32_t spy = spies_[req.team == 2u ? 1u : 0u].who; req.spy && tc_has_spies() && spy != who && seat_of(spy) != nullptr) return false; // another person plays them
    player_.menu_bg_mode = false;
    if (req.team >= 1 && req.team <= sides() && req.team != player_.team) tc_goes_over(static_cast<uint8_t>(req.team)); // before they have said so on the screen
    deploy_player(req);
    return true;
}

// Everything on the screen of one of them, `all` being the picture everybody shares
void WarSimulation::Impl::tc_person_frame(uint32_t who, const RenderFrameData& all, RenderFrameData& own) const {
    const TcSeat* const s = seat_of(who);
    if (s == nullptr || !rules_) return;
    struct Eyes { // nothing is done to them here, so this is no TcTurn
        const Impl& war;
        TcSeat* const before;
        ~Eyes() { war.seat_ = before; }
    } eyes{ *this, std::exchange(seat_, const_cast<TcSeat*>(s)) };
    own.time_sec = time_sec_;
    own.dt_sec = last_dt_;
    own.round = all.round;
    compute_camera_matrices(player_, vehicles_, terrain_, battlefront_center_, time_sec_, own, &collider_, move_hands(last_dt_));
    own.soldier_iff_flags.resize(all.soldier_ids.size());
    for (size_t k = 0u; k < all.soldier_ids.size(); ++k) own.soldier_iff_flags[k] = marks_of(all.soldier_ids[k]);
    own.world_markers.clear();
    own.player_uniform = tc_of(me_).uniform;
    own.tc_lamp_on = tc_own_lamp();
    person_hud(own);
    own.combat_intensity = all.combat_intensity;
    own.audio_env_zone = classify_audio_env_zone(own.camera_pos);
}

// What the others see of the person whose turn it is.
void WarSimulation::Impl::tc_mirror() {
    const uint32_t i = me_;
    if (i == kTcMe) return;
    const PlayerState& p = player_;
    const bool up = tc_is_up(i), was = army_.alive[i] != 0u;
    army_.alive[i] = up ? 1u : 0u;
    army_.health[i] = std::max(0.0f, p.hp);
    army_.max_health[i] = p.max_hp;
    army_.team[i] = tc_team_of(i);
    army_.kit_id[i] = static_cast<uint8_t>(p.kit);
    army_.kills[i] = static_cast<uint16_t>(std::max(0, static_cast<int32_t>(p.kills)));
    army_.deaths[i] = static_cast<uint16_t>(std::max(0, static_cast<int32_t>(p.deaths)));
    if (up != was) army_.death_timer[i] = up ? 0.0f : 0.001f;
    army_.respawn_timer[i] = 1e6f;
    if (!up) { // how they went down, and where they lie
        if (p.menu_bg_mode || p.player_alive) return;
        army_.pos_x[i] = p.death_pos.x;
        army_.pos_y[i] = p.death_pos.y;
        army_.pos_z[i] = p.death_pos.z;
        army_.vel_x[i] = army_.vel_y[i] = army_.vel_z[i] = 0.0f;
        army_.yaw[i] = army_.aim_yaw[i] = p.death_yaw;
        army_.death_timer[i] = std::max(0.001f, p.death_fall_timer);
        army_.death_dir_mode[i] = p.death_dir_mode;
        army_.death_side_neg[i] = p.death_side_neg ? 1u : 0u;
        army_.was_prone_death[i] = p.death_was_prone ? 1u : 0u;
        army_.sprinting[i] = 0u;
        return;
    }
    army_.pos_x[i] = p.pos.x;
    army_.pos_y[i] = p.pos.y;
    army_.pos_z[i] = p.pos.z;
    army_.vel_x[i] = p.vel.x;
    army_.vel_y[i] = p.vel.y;
    army_.vel_z[i] = p.vel.z;
    army_.yaw[i] = army_.aim_yaw[i] = p.yaw;
    army_.pitch[i] = p.pitch;
    army_.crouched[i] = p.crouched ? 1u : 0u;
    army_.prone[i] = p.prone ? 1u : 0u;
    army_.swimming[i] = p.swimming ? 1u : 0u;
    army_.sprinting[i] = p.sprinting ? 1u : 0u;
    army_.reload_timer[i] = p.reload_timer;
    army_.active_slot[i] = static_cast<uint8_t>(p.active_slot);
    army_.in_vehicle_cabin[i] = p.in_vehicle_idx >= 0 ? 1u : 0u;
    army_.vault_active[i] = 0u;
    army_.anim_phase[i] = p.outside.steps * kTwoPi;
    if (!was || ((sim_tick_ + i) & 15u) == 0u) army_.nav_node[i] = nav_.find_nearest_node_3d(p.pos.x, p.pos.y, p.pos.z, true);
}

// The part of the tick in which everybody who has joined moves and does what they press, one after the other.
void WarSimulation::Impl::tc_guests_play(float dt) {
    for (const std::unique_ptr<TcSeat>& g : guests_) {
        if (!g) continue;
        TcTurn turn(*this, g->who);
        PlayerInputState in = g->asks;
        pv_proj_reqs_.clear();
        pv_grenade_reqs_.clear();
        pv_part_reqs_.clear();
        pv_flare_reqs_.clear();
        rush_interact_e_ = in.interact_e;
        player_spot_lockout_ = std::max(0.0f, player_spot_lockout_ - dt);
        const TcSoldierRules& r = rules_->soldier;
        player_spot_spam_tokens_ = std::min(static_cast<float>(r.spot_allowed), player_spot_spam_tokens_ + static_cast<float>(r.spot_allowed) / std::max(0.5f, r.spot_window_s) * dt);
        tc_player_begins(dt, in);
        if (in.interact_e && player_at_active_rush_mcom()) in.interact_e = false;
        const bool drives = !wheels_.empty();
        if (drives) tc_wheels_input(in, dt);
        look_around_player(in, dt);
        static thread_local std::vector<VehicleEntity> no_vehicles;
        no_vehicles.clear();
        update_player_and_vehicles(dt, time_sec_, in, terrain_, &collider_, battlefront_center_, player_respawn_pos_, player_respawn_yaw_, main_rng_,
                                   player_, drives ? vehicles_ : no_vehicles, pv_proj_reqs_, pv_grenade_reqs_, pv_part_reqs_, frame_audio_, &pv_flare_reqs_, &ladders_,
                                   drives ? &wrecks_ : nullptr, &around_me_, false);
        tc_player_ends(dt);
        if (drives) tc_wheels_hands(dt);
        for (ProjectileSpawnReq& p : pv_proj_reqs_) p.owner_is_player = true, append_projectile(p);
        for (GrenadeSpawnReq& q : pv_grenade_reqs_) q.owner_is_player = true, append_grenade(q);
        for (const ParticleSpawnReq& q : pv_part_reqs_) append_particle(q);
        if (player_.fired_loud_this_tick && !player_.fired_suppressed_this_tick) army_.muzzle_timer[me_] = 0.085f;
        tc_guest_gear();
    }
}

// On a server: what has sounded as somebody's own since the seats changed last belongs to the one whose turn it has been. Everybody
// around hears it as well, and their computers do not know what that person holds.
void WarSimulation::Impl::tc_whose_sounds() {
    if (tc_home()) return;
    for (; sounds_known_ < frame_audio_.size(); ++sounds_known_) {
        AudioEvent& e = frame_audio_[sounds_known_];
        if (e.owner == kTcNobody && (e.is_player || e.type == SoundEventType::BulletWhiz)) e.owner = me_;
        if (!e.is_player || guest_of(e.owner) == nullptr) continue;
        if (e.team == 0u) e.team = tc_team_of(e.owner);
        if (e.primary_weapon_id == 0u && e.gadget_id == 0u) e.primary_weapon_id = army_.gear[e.owner].gun;
    }
}

Vec3 WarSimulation::Impl::ears_near(const Vec3& at) const {
    Vec3 best = current_camera_pos_approx();
    if (tc_home()) return best;
    float least = 1e30f;
    for_people([&](const TcSeat& p) {
        const Vec3 there = camera_of(p.player_);
        if (const float d2 = distance_sq(there, at); d2 < least) { least = d2; best = there; }
    });
    return best;
}

// What they carry and wear, the way a bot has it
void WarSimulation::Impl::tc_guest_gear() {
    if (player_.menu_bg_mode) return;
    const uint32_t i = me_;
    const PlayerState& p = player_;
    const uint8_t team = tc_team_of(i);
    const int32_t gun = clamp_val(p.weapon_idx, 0, 4);
    const KitLoadoutSelection sel = SanitizeKitLoadout(p.kit, p.loadout.for_kit(p.kit), team);
    if (const BotGear gear = GearOf(sel); std::memcmp(&gear, &army_.gear[i], sizeof(gear)) != 0 || tc_guns_[i].mag_size <= 0) {
        army_.gear[i] = gear;
        tc_guns_[i] = EvalTcShotBallistics(PrimarySpecFor(sel, p.kit, team), sel);
    }
    army_.ammo_clip[i] = static_cast<float>(p.ammo[gun]);
    army_.sidearm_ammo[i] = static_cast<float>(p.sidearm_ammo);
    army_.grenades_left[i] = static_cast<uint8_t>(std::min(255u, static_cast<uint32_t>(p.grenades)));
    army_.aim_blend[i] = p.ads_active ? 1.0f : 0.0f;
    army_.melee_age[i] = p.active_slot == KitEquipSlot::Knife && p.knife_swing_cd > 0.0f ? std::max(0.0f, kKnifeSwingSec - p.knife_swing_cd) : 99.0f;
    army_.soldier_camo_id[i] = p.soldier_camo;
    army_.soldier_variant_sub[i] = TcOutfitOf(p.soldier_camo);
    tc_[i].bolt = p.tc.BoltOn(sel);
    tc_[i].reserve = static_cast<int16_t>(clamp_val<int32_t>(p.reserve_ammo[gun], 0, INT16_MAX));
    tc_[i].pistol_reserve = static_cast<int16_t>(clamp_val<int32_t>(p.sidearm_reserve, 0, INT16_MAX));
}

// Phase 3 counts these for the bots and leaves people out
void WarSimulation::Impl::tc_guest_clocks(float dt) {
    const uint32_t i = me_;
    const auto down = [dt](float& t) { t = std::max(0.0f, t - dt); };
    bullet_whiz_cd_ = std::max(0.0f, bullet_whiz_cd_ - dt);
    spot_banner_timer_ = std::max(0.0f, spot_banner_timer_ - dt);
    if (army_.muzzle_timer[i] > 0.0f) army_.fire_reveal_timer[i] = 2.5f;
    else down(army_.fire_reveal_timer[i]);
    army_.own_sight_age[i] = army_.heard_threat_age[i] = army_.last_seen_age[i] = 99.0f; // they keep that to themselves
    const uint32_t own = tc_team_of(i);
    float shown = 0.0f;
    for (uint32_t s = 1u; s <= sides(); ++s) {
        float& t = army_.spotted_by(s)[i];
        if (t > 0.0f) {
            down(t);
            army_.spotted_age(s)[i] += dt;
            if (t <= 0.0f) army_.spotted_by_player[i] &= ~marks_end_[s];
        }
        player_shown_[s - 1u] = s != own ? t : 0.0f;
        if (s != own) shown = std::max(shown, t);
    }
    player_spotted_timer_ = shown;
}

// What everybody does with their tools and sees of the tick, once all that is common to them has happened.
void WarSimulation::Impl::tc_guests_after(float dt) {
    if (!tc_home()) std::fill(army_.squad_ordered.begin(), army_.squad_ordered.begin() + army_.active_count, uint8_t{ 0u }); // everybody marks their own
    for (const std::unique_ptr<TcSeat>& g : guests_) {
        if (!g) continue;
        TcTurn turn(*this, g->who);
        tc_player_tools(dt);
        tc_use_goggles(dt);
        if (!player_.menu_bg_mode) tc_give_order(g->asks.requested_order);
        tc_keep_order(dt);
        tc_show_scene();
        tc_guest_clocks(dt);
    }
}

// For the tests: does the army show everybody where and how they are?
const char* WarSimulation::Impl::tc_two_truths() {
    for (const std::unique_ptr<TcSeat>& g : guests_) {
        if (!g) continue;
        const uint32_t i = g->who;
        const PlayerState& p = g->player_;
        const bool up = p.player_alive && p.hp > 0.0f && !p.menu_bg_mode && !p.free_cam;
        if ((army_.alive[i] != 0u) != up) return "alive";
        if (army_.health[i] != std::max(0.0f, p.hp)) return "health";
        if (army_.team[i] != p.team) return "team";
        if (up && (army_.pos_x[i] != p.pos.x || army_.pos_y[i] != p.pos.y || army_.pos_z[i] != p.pos.z)) return "place";
        if (up != (tc_[i].life == TcLife::Alive)) return "life";
    }
    return nullptr;
}

void WarSimulation::Impl::tc_behind_their_back(const TcSeat& s, const char* where) {
    const uint32_t i = s.who;
    const PlayerState& p = s.player_;
    const bool up = p.player_alive && p.hp > 0.0f && !p.menu_bg_mode && !p.free_cam;
    const char* what = nullptr;
    if ((army_.alive[i] != 0u) != up) what = "alive";
    else if (up && army_.health[i] != p.hp) what = "health";
    else if (up && (army_.pos_x[i] != p.pos.x || army_.pos_y[i] != p.pos.y || army_.pos_z[i] != p.pos.z)) what = "place";
    else if (up && army_.team[i] != p.team) what = "team";
    if (what == nullptr) return;
    const std::string line = std::string(what) + " was changed before " + where;
    for (auto& b : behind_) if (b.first == line) { ++b.second; return; }
    behind_.emplace_back(line, 1u);
}

// ---- What they see is a moment old ----------------------------------------------------------------------------------------
// TC lets the computer of the one who shoots say whom a bullet has met. Here the server does it, with everybody where they
// stood in the picture that was aimed at. Walls are where they are, so somebody who has just gone behind one can still be hit.

void WarSimulation::Impl::tc_remember_places() {
    Past& p = past_[past_next_++ % past_.size()];
    p.time = time_sec_;
    p.at.resize(army_.active_count);
    for (uint32_t i = 0u; i < army_.active_count; ++i) p.at[i] = { army_.pos_x[i], army_.pos_y[i], army_.pos_z[i] };
    for (const TcWheel& w : wheels_) p.at.push_back(w.box.at);
}

// The vehicles come after the soldiers
Vec3 WarSimulation::Impl::tc_seen_off(uint32_t who, float behind) const {
    const uint32_t n = army_.active_count;
    if (who >= n + wheels_.size()) return {};
    const float when = time_sec_ - behind, far_ = who < n ? 1.0f : 3.0f;
    const Vec3 now = who < n ? Vec3{ army_.pos_x[who], army_.pos_y[who], army_.pos_z[who] } : wheels_[who - n].box.at;
    Vec3 later = now;
    float at = time_sec_;
    for (uint32_t k = 1u; k <= std::min<uint32_t>(past_next_, static_cast<uint32_t>(past_.size())); ++k) {
        const Past& p = past_[(past_next_ - k) % past_.size()];
        if (who >= p.at.size() || p.time > at || distance_sq(p.at[who], later) > far_ * far_) break; // another round, or they came from somewhere else
        if (p.time <= when) {
            later = lerp(p.at[who], later, at > p.time ? saturate((when - p.time) / (at - p.time)) : 0.0f);
            break;
        }
        later = p.at[who];
        at = p.time;
    }
    return later - now;
}

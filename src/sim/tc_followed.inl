// A server's match on the computer of somebody who has joined it. The server says where everybody is, what they hold and
// what they do (core/tc_soldier_look.h). The soldiers here are set by that as if the simulation had moved them, and then
// poses, falling bodies, getting up again and guns on the ground come about just as at home. The simulation's own soldiers
// step aside meanwhile. Part of war_simulation.cpp.

struct WarSimulation::Impl::Followed {
    SoldierArmySoA army;
    std::vector<TcSoldier> people;
    std::vector<TcKit> kits;
    std::vector<ThrownBody> thrown;
    std::vector<int16_t> thrown_of;

    struct One {
        SoldierInstance shown{};     // in the last picture
        float waits = 0.0f;          // s since something has happened to them that their look does not tell yet
        uint64_t picture = 0u;       // the last one they were in
        bool hurt = false;
        bool flew = false;           // an explosion has thrown them,
        bool settled = false;        // the scene they died in is over
        bool remote = false;            // they went down where nobody looks closely, so physics has not had them yet
    };
    std::vector<One> of;             // by their numbers
    std::vector<uint32_t> here, before; // who is in this picture, and in the last one
    uint64_t picture = 0u;
    uint32_t late = 0u;              // of those who lay there already, so many have been laid out in this picture
};

void WarSimulation::Impl::tc_change_places() {
    Followed& f = *followed_;
    std::swap(army_, f.army);
    tc_.swap(f.people);
    tc_kits_.swap(f.kits);
    thrown_.swap(f.thrown);
    thrown_of_.swap(f.thrown_of);
}

bool WarSimulation::Impl::tc_can_follow(const RenderFrameData& f) const {
    return rules_ && shared_ant_ && shared_ant_->valid && !f.soldiers.empty() && f.soldier_looks.size() == f.soldiers.size() && f.soldier_ids.size() == f.soldiers.size();
}

// Nobody can see them any more, or they are somebody new
void WarSimulation::Impl::tc_followed_leaves(uint32_t who) {
    release_thrown_body(static_cast<int32_t>(who));
    army_.alive[who] = 0u;
    army_.death_timer[who] = 1.0e6f;
    tc_[who] = TcSoldier{};
    followed_->of[who] = {};
}

// Down they go: the same way as on the server
void WarSimulation::Impl::tc_followed_falls(uint32_t who, const SoldierInstance& s, const SoldierLook& told, bool seen_alive) {
    Followed::One& one = followed_->of[who];
    TcSoldier& b = tc_[who];
    float heading = 0.0f;
    const bool thrown = unpack_soldier_throw(s.team_and_flags, heading);
    // Long ago: physics gets through all of it at once. A few of them in every picture.
    const bool falls = told.does == SoldierLook::Does::Falls && told.which != 0u && told.which <= shared_ant_->falls.size();
    if (!seen_alive && army_.death_timer[who] > 0.5f && (one.remote || (thrown && !one.flew) || (!thrown && !one.flew && falls && b.fall != told.which))) {
        if (followed_->late >= 2u) return;
        one.flew = thrown;
        b.fall = falls ? told.which : uint8_t{ 0u };
        one.remote = false;
        if (thrown_of_.size() > who && thrown_of_[who] >= 0) return; // there it lies already
        ThrownBody* const body = take_body(static_cast<int32_t>(who));
        one.remote = body == nullptr;
        if (body) {
            ++followed_->late;
            lay_out_body(*body, soldier_pose_state(who, time_sec_, false), s.pos, s.yaw, !told.gone);
            body->slumped = true;
            tc_let_lie(*body, s.pos, army_.death_timer[who]);
        }
        return;
    }
    if (thrown && !one.flew) {
        one.flew = true;
        b.fall = 0u;
        ThrownBody* const body = take_body(static_cast<int32_t>(who));
        if (!body) return;
        const Vec3 at = s.pos, vel = seen_alive ? Vec3{ army_.vel_x[who], 0.0f, army_.vel_z[who] } : Vec3{};
        const bool prone = unpack_soldier_was_prone_death(s.team_and_flags);
        assets::SoldierAntState pose = soldier_pose_state(who, time_sec_, true);
        if (!seen_alive) pose.stance = prone ? 2u : 0u;
        lay_out_body(*body, pose, at, s.yaw, !pose.swimming);
        const Vec3 away{ std::sin(heading), 0.0f, std::cos(heading) };
        uint64_t rng = 0x9E3779B97F4A7C15ull ^ (static_cast<uint64_t>(who) << 32u) ^ static_cast<uint64_t>(std::fabs(at.x * 64.0f) + 1.0f);
        using From = SharedAntCache::ThrownDeath::From;
        fling_body(*body, prone ? From::Prone : (dot(vel, vel) > 4.0f ? From::Moving : From::Standing), vel, away, s.yaw, 0.95f, at - away * 1.5f, rng);
        return;
    }
    if (one.flew || told.does != SoldierLook::Does::Falls || told.which == 0u || told.which > shared_ant_->falls.size() || b.fall == told.which) return;
    b.fall = told.which;
    b.let_go = told.lasts;
    ThrownBody* const body = take_body(static_cast<int32_t>(who));
    if (!body) return;
    const SharedAntCache::Fall& fall = shared_ant_->falls[b.fall - 1u];
    body->before = soldier_pose_state(who, time_sec_, true);
    body->before.hit_reaction_timer = 0.0f;
    body->before.lay = nullptr;
    body->waits = true;
    body->fall = &fall;
    // The run goes on for a moment, see tc_falls.inl
    const Vec3 right{ std::cos(s.yaw), 0.0f, -std::sin(s.yaw) }, ahead{ std::sin(s.yaw), 0.0f, std::cos(s.yaw) };
    const Vec3 first = tc_way(fall, 0.12f, nullptr) * (1.0f / 0.12f);
    b.drift = Vec3{ army_.vel_x[who], 0.0f, army_.vel_z[who] };
    if (b.let_go > 0.0f) b.drift -= right * first.x + ahead * first.z;
    const float fast = std::hypot(b.drift.x, b.drift.z);
    if (fast > 4.5f) b.drift *= 4.5f / fast;
}

// Where they are and what they do. False: what has happened to them is not known yet, they stay the way they were.
bool WarSimulation::Impl::tc_followed_moves(uint32_t who, SoldierInstance& s, const SoldierLook& told, float dt) {
    using Does = SoldierLook::Does;
    Followed::One& one = followed_->of[who];
    TcSoldier& b = tc_[who];
    const uint32_t fl = s.team_and_flags;
    const bool known = one.picture != 0u && one.picture + 1u >= followed_->picture;
    const bool up = (fl & (1u << 6)) == 0u, was_up = known && army_.alive[who] != 0u, was_down = known && !was_up;
    float heading = 0.0f;
    if (known) {
        const bool falls = was_up && !up && told.does != Does::Falls && told.does != Does::Scene && !unpack_soldier_throw(fl, heading);
        const bool rises = was_down && up && told.does != Does::Rises && distance_sq(s.pos, one.shown.pos) < 3.0f * 3.0f;
        if ((falls || rises) && (one.waits += dt) < 0.12f) {
            s = one.shown;
            if (was_down) army_.death_timer[who] += dt;
            return false;
        }
    }
    one.waits = 0.0f;
    const auto place = [&] {
        army_.pos_x[who] = s.pos.x;
        army_.pos_y[who] = s.pos.y;
        army_.pos_z[who] = s.pos.z;
        army_.yaw[who] = s.yaw;
    };

    if (up) {
        const bool rises = was_down && told.does == Does::Rises && told.which >= 1u && told.which <= 2u && shared_ant_->rises[told.which - 1u].clip;
        if (!was_up) {
            TcLying body;
            Vec3 feet;
            float yaw = 0.0f;
            if (rises) tc_lies_how(who, body, feet, yaw);
            release_thrown_body(static_cast<int32_t>(who));
            b = TcSoldier{};
            one = {};
            place();
            army_.alive[who] = 1u;
            army_.death_timer[who] = army_.hit_flash_timer[who] = army_.muzzle_timer[who] = 0.0f;
            army_.death_dir_mode[who] = 0u;
            if (rises) tc_rise(who, told.which, body);
        }
        const float moved = known && was_up ? std::hypot(s.pos.x - one.shown.pos.x, s.pos.z - one.shown.pos.z) : 0.0f;
        if (moved > 6.0f) b.looks.fresh = true; // somewhere else altogether
        place();
        army_.team[who] = (fl & 3u) == 2u ? 2u : 1u;
        army_.kit_id[who] = static_cast<uint8_t>(std::min<uint32_t>(unpack_soldier_kit(fl), static_cast<uint32_t>(KitId::Count) - 1u));
        army_.pitch[who] = told.pitch;
        army_.swimming[who] = unpack_soldier_swimming(fl) ? 1u : 0u;
        army_.prone[who] = unpack_soldier_prone(fl) ? 1u : 0u;
        army_.crouched[who] = (fl & (1u << 7)) != 0u ? 1u : 0u;
        army_.aim_blend[who] = unpack_soldier_aim_blend(fl);
        army_.anim_phase[who] = s.anim_phase;
        const float way = s.yaw + told.way;
        army_.vel_x[who] = std::sin(way) * told.pace;
        army_.vel_z[who] = std::cos(way) * told.pace;
        army_.vel_y[who] = 0.0f;
        army_.vault_active[who] = told.flies || told.does == Does::Climbs ? 1u : 0u;
        const bool hurt = (fl & (1u << 5)) != 0u;
        army_.hit_flash_timer[who] = hurt && !one.hurt ? 0.22f : (hurt ? std::max(0.01f, army_.hit_flash_timer[who] - dt) : 0.0f);
        one.hurt = hurt;
        army_.muzzle_timer[who] = std::max(0.0f, army_.muzzle_timer[who] - dt);
        if ((fl & (1u << 4)) != 0u && army_.muzzle_timer[who] <= 0.0f) army_.muzzle_timer[who] = 0.085f;
        army_.reload_timer[who] = 0.0f;
        army_.active_slot[who] = static_cast<uint8_t>(told.does == Does::Stabs ? KitEquipSlot::Knife : KitEquipSlot::Primary);
        army_.melee_age[who] = told.does == Does::Stabs ? told.since : 99.0f;

        b.life = TcLife::Alive;
        b.at_patient = told.does == Does::Helps ? std::max(told.since, 1.0e-3f) : 0.0f;
        b.act = told.does == Does::Scene ? told.which : uint8_t{ 0u };
        b.act_t = told.does == Does::Scene ? told.since : 0.0f;
        b.act_out = told.does == Does::Scene ? told.lasts : 0.0f;
        b.scene = told.does == Does::Scene && told.lasts <= 0.0f ? int16_t{ 0 } : int16_t{ -1 };
        if (b.helped != 0u) {
            b.helped_t += dt;
            if (b.act != 0u || (told.does != Does::Rises && b.helped_t > 0.5f) || b.helped_t >= shared_ant_->rises[b.helped - 1u].seconds) b.helped = 0u;
            if (b.helped == 0u || b.helped_t > 0.4f) b.lay.reset();
        }
        return true;
    }

    army_.death_timer[who] = told.does == Does::Falls ? told.since : (was_down ? army_.death_timer[who] + dt : (was_up ? 0.0f : 9.0f));
    if (!known) {
        b = TcSoldier{};
        one = {};
        place();
    }
    // The pose they fall out of is the one of the last picture
    tc_followed_falls(who, s, told, was_up);
    place();
    army_.alive[who] = 0u;
    army_.prone[who] = army_.was_prone_death[who] = unpack_soldier_was_prone_death(fl) ? 1u : 0u;
    army_.crouched[who] = army_.swimming[who] = 0u;
    army_.vel_x[who] = army_.vel_y[who] = army_.vel_z[who] = 0.0f;
    army_.hit_flash_timer[who] = army_.muzzle_timer[who] = 0.0f;
    army_.death_dir_mode[who] = static_cast<uint8_t>(unpack_soldier_death_mode(fl));
    b.life = TcLife::Down;
    b.dropped = told.gone;
    b.helped = 0u;
    b.lay.reset();
    b.at_patient = 0.0f;
    b.scene = -1;
    b.act = told.does == Does::Scene ? told.which : uint8_t{ 0u };
    b.act_t = told.does == Does::Scene ? told.since : 0.0f;
    if (b.act != 0u && !one.settled && b.act_t >= tc_part(b.act).seconds) {
        one.settled = true;
        tc_settle(who);
    }
    return true;
}

// All soldiers of a joined match for the next picture, with everything they hold.
void WarSimulation::Impl::tc_follow(RenderFrameData& f, float dt) {
    using Does = SoldierLook::Does;
    if (!followed_) {
        followed_ = std::make_shared<Followed>();
        followed_->army.allocate(army_.capacity);
        followed_->people.assign(tc_.size(), TcSoldier{});
        followed_->of.assign(army_.capacity, {});
    }
    Followed& all = *followed_;
    tc_change_places();
    const float time_was = std::exchange(time_sec_, f.time_sec);
    const size_t said = frame_audio_.size();
    follow_eyes_ = &f.camera_pos;
    dt = clamp_val(dt, 0.0f, 0.1f);
    ++all.picture;
    all.late = 0u;

    all.here.clear();
    std::vector<uint8_t> moves(f.soldiers.size(), 0u);
    uint32_t end = 0u;
    for (size_t k = 0u; k < f.soldiers.size(); ++k) {
        const uint32_t who = f.soldier_ids[k];
        if (who >= army_.capacity) continue;
        end = std::max(end, who + 1u);
        moves[k] = tc_followed_moves(who, f.soldiers[k], f.soldier_looks[k], dt) ? 1u : 0u;
        all.of[who].picture = all.picture;
        all.of[who].shown = f.soldiers[k];
        all.here.push_back(who);
    }
    for (const uint32_t who : all.before) if (all.of[who].picture != all.picture) tc_followed_leaves(who);
    all.before = all.here;
    army_.active_count = end;
    // Shots they are heard and seen to fire, also those without a flash
    for (const TcShotEvent& s : f.shots) {
        if (s.held != kTcShotOfWheel && s.soldier >= 0 && static_cast<uint32_t>(s.soldier) < end && army_.alive[static_cast<size_t>(s.soldier)] != 0u) army_.muzzle_timer[static_cast<size_t>(s.soldier)] = 0.085f;
    }

    const auto run = [&](uint32_t from, uint32_t to) {
        for (uint32_t k = from; k < to; ++k) {
            const uint32_t who = f.soldier_ids[k];
            if (who >= army_.capacity) continue;
            const SoldierLook& told = f.soldier_looks[k];
            TcSoldier& b = tc_[who];
            const bool near_it = distance_sq(f.soldiers[k].pos, f.camera_pos) < 80.0f * 80.0f;
            if (army_.alive[who] == 0u) {
                const bool limp = thrown_of_.size() > who && thrown_of_[who] >= 0 && !thrown_[static_cast<size_t>(thrown_of_[who])].waits;
                if (b.fall != 0u && !limp) {
                    const SharedAntCache::Fall& fall = shared_ant_->falls[b.fall - 1u];
                    const float left = std::exp(-dt / 0.18f);
                    b.drift.x *= left;
                    b.drift.z *= left;
                    tc_lie_along(who, fall.stance == 2u || army_.death_timer[who] > fall.gives_way, near_it, dt);
                }
                continue;
            }
            if (moves[k] == 0u) continue;
            tc_lie_along(who, army_.prone[who] != 0u, near_it && ((who + sim_tick_) & 3u) == 0u, dt);
            if (told.does == Does::Mortar) {
                const DeployedGadgetRenderInstance* at = nullptr;
                float least = 2.6f * 2.6f;
                for (const DeployedGadgetRenderInstance& g : f.deployed_gadgets) {
                    const float d2 = distance_sq(g.pos, f.soldiers[k].pos);
                    if (g.gadget_id == static_cast<uint32_t>(KitGadgetId::Mortar) && d2 < least) { least = d2; at = &g; }
                }
                if (at) {
                    b.looks.post = 1u;
                    b.looks.post_at = at->pos;
                    b.looks.post_yaw = b.looks.post_aim = at->yaw;
                    b.looks.post_work = std::max(0.0f, told.since - dt);
                }
            } else {
                b.looks.post_work = 99.0f;
            }
            tc_look(who, dt, &told);
        }
    };
    const uint32_t n = static_cast<uint32_t>(f.soldiers.size());
    if (pool_ && n >= 128u) pool_->parallel_for(n, 32u, [&](uint32_t, uint32_t b, uint32_t e) { run(b, e); });
    else run(0u, n);

    // Falling and sliding is worked out here once more; in the end everybody lies where the server has them
    update_thrown_bodies(dt);
    for (size_t k = 0u; k < f.soldiers.size() && !thrown_.empty(); ++k) {
        const uint32_t who = f.soldier_ids[k];
        if (who >= thrown_of_.size() || thrown_of_[who] < 0) continue;
        ThrownBody& body = thrown_[static_cast<size_t>(thrown_of_[who])];
        if (body.waits || !body.physics.Active() || body.physics.Asleep()) continue;
        const Vec3 off = rag::mirror(f.soldiers[k].pos) - body.physics.At(0).pos;
        body.physics.Shift(Vec3{ off.x, 0.0f, off.z } * (1.0f - std::exp(-(body.physics.Age() < 1.5f ? 4.0f : 1.5f) * dt)));
    }
    frame_audio_.resize(said); // the server says what is to be heard

    tc_kits_.clear();
    for (const LyingGun& g : f.lying_guns) {
        TcKit& k = tc_kits_.emplace_back();
        k.id = g.id;
        k.looks = g.item;
        k.left_s = g.left;
        k.gun.pos = g.pos;
        k.gun.rot = g.rot;
    }

    tc_leave_out(f);
    populate_soldier_skinning(f, dt, &f.soldier_ids);
    populate_carried(f, &f.soldier_ids);
    for (WorldIffMarker& m : f.world_markers) {
        if (const uint32_t who = static_cast<uint32_t>(m.soldier); m.soldier >= 0 && !m.is_vehicle && who < army_.active_count) {
            m.world_pos.y += tc_tag_at(who) - kTcTagAt[army_.prone[who] != 0u ? 2u : (army_.crouched[who] != 0u ? 1u : 0u)];
        }
    }
    follow_eyes_ = nullptr;
    time_sec_ = time_was;
    tc_change_places();
}

// ---- On the server ------------------------------------------------------------------------------------------------------

// What the others' computers have to know of one of the army
SoldierLook WarSimulation::Impl::tc_look_of(uint32_t who) const {
    using Does = SoldierLook::Does;
    const TcSoldier& s = tc_[who];
    const TcLooks& l = s.looks;
    const bool up = army_.alive[who] != 0u;
    SoldierLook k;
    k.item = l.item;
    k.gone = up ? l.gone : s.dropped;
    k.flies = up && l.air >= 0.0f;
    const auto does = [&k](Does what, uint8_t which, float since, float lasts) {
        k.does = what;
        k.which = which;
        k.since = since;
        k.lasts = lasts;
    };
    if (s.act != 0u) does(Does::Scene, s.act, s.act_t, up && s.scene < 0 ? std::max(s.act_out, 0.04f) : 0.0f);
    else if (!up) does(Does::Falls, s.fall, army_.death_timer[who], s.fall != 0u ? s.let_go : 0.0f);
    else if (s.helped != 0u) does(Does::Rises, s.helped, s.helped_t, 0.0f);
    else if (s.at_patient > 0.0f) does(Does::Helps, 0u, s.at_patient, 0.0f);
    else if (l.climbs && l.climb) {
        does(Does::Climbs, 0u, l.climbed, 0.0f);
        k.climb = l.climb->look;
    } else if (army_.active_slot[who] == static_cast<uint8_t>(KitEquipSlot::Knife) && army_.melee_age[who] < 1.2f) does(Does::Stabs, 0u, army_.melee_age[who], 0.0f);
    else if (l.throws >= 0.0f) does(Does::Throws, 0u, l.throws, 0.0f);
    else if (l.put >= 0.0f) does(Does::PutsDown, 0u, l.put, 0.0f);
    else if (l.reload >= 0.0f) does(Does::Reloads, 0u, l.reload, l.reload_len);
    else if (l.post != 0u && l.at_post > 0.0f && l.post_work < 19.0f) does(Does::Mortar, 0u, l.post_work, 0.0f);
    if (up) {
        k.hit = l.hit;
        k.hit_side = l.hit_side;
        k.hit_row = l.hit_row;
        k.bipod = l.bipod >= 0.0f;
    }
    k.pitch = lerp(army_.pitch[who], kGunDown, l.lowers);
    const float vx = army_.vel_x[who], vz = army_.vel_z[who];
    k.pace = up ? std::hypot(vx, vz) : 0.0f;
    if (k.pace > 0.1f) k.way = wrap_angle(std::atan2(vx, vz) - army_.yaw[who]);
    return k;
}

void WarSimulation::Impl::tc_tell_looks(RenderFrameData& f) const {
    f.soldier_looks.clear();
    f.lying_guns.clear();
    if (!rules_ || guest_first_ == UINT32_MAX) return;
    f.soldier_looks.reserve(f.soldier_ids.size());
    for (const uint32_t who : f.soldier_ids) f.soldier_looks.push_back(tc_look_of(who));
    f.lying_guns.reserve(tc_kits_.size());
    for (const TcKit& k : tc_kits_) f.lying_guns.push_back({ k.id & 0xFFFFu, k.looks, DebrisSystem::World(k.gun, 1.0f).transform_point(Vec3{}), k.gun.rot, k.left_s });
}

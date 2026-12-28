// The kits of the fallen. In TC the gun drops out of their hands and lies there for half a minute; whoever comes by can swap
// their own kit for it and gets everything the other one carried, with the ammunition that was left. Part of war_simulation.cpp.

// All that somebody carries right now.
WarSimulation::Impl::TcKit WarSimulation::Impl::tc_kit_of(uint32_t who) const {
    TcKit k;
    k.owner = who;
    k.team = tc_team_of(who);
    if (who == me_) {
        const int32_t gun = clamp_val(player_.weapon_idx, 0, 4);
        if (player_.tc.gear_team != 0u) k.team = player_.tc.gear_team;
        k.kit = player_.kit;
        k.sel = player_.loadout.for_kit(k.kit);
        k.mag = player_.ammo[gun];
        k.reserve = player_.reserve_ammo[gun];
        k.pistol_mag = player_.sidearm_ammo;
        k.pistol_reserve = player_.sidearm_reserve;
        k.grenades = static_cast<int32_t>(player_.grenades);
        k.gadget = { player_.gadget1_ammo, player_.gadget2_ammo, player_.gadget3_ammo };
    } else {
        const TcSoldier& s = tc_[who];
        k.kit = static_cast<KitId>(std::min<uint32_t>(army_.kit_id[who], 4u));
        k.sel = GearSelection(army_.gear[who]);
        k.mag = std::max(0, static_cast<int32_t>(std::lround(army_.ammo_clip[who])));
        k.reserve = std::max<int32_t>(0, s.reserve);
        k.pistol_mag = std::max(0, static_cast<int32_t>(std::lround(army_.sidearm_ammo[who])));
        k.pistol_reserve = std::max<int32_t>(0, s.pistol_reserve);
        k.grenades = army_.grenades_left[who];
        k.gadget = { tc_fires(k.sel.gadget1) ? s.launcher_rounds : s.gadget_left[0], s.gadget_left[1], 0 };
        if (is_bag(k.sel.gadget1)) k.gadget[0] = 1;
        if (is_bag(k.sel.gadget2)) k.gadget[1] = 1;
    }
    // On the other side "the usual pistol" would be another one
    k.sel = SanitizeKitLoadout(k.kit, k.sel, k.team);
    k.sel.sidearm_id = TcSidearm(k.sel.sidearm_id, k.team).id;
    k.looks = assets::HeldPrimaryKey(k.sel, k.team);
    return k;
}

// Where the main gun of somebody who is going down is at this moment, and how it moves. False: nobody is near enough to see it.
bool WarSimulation::Impl::tc_gun_in_hands(uint32_t who, Mat4& at, Vec3& vel, Vec3& spin) {
    if (!shared_ant_ || !shared_ant_->valid || shared_ant_->bank.wep_root_bone < 0) return false;
    const bool me = who == me_;
    if (const int32_t place = thrown_at(who); place >= 0) {
        ThrownBody& body = thrown_[static_cast<size_t>(place)];
        if (body.who != ThrownBody::kNobody && !body.waits && body.physics.Active() && body.physics.HasWeapon()) {
            const auto& gun = body.physics.At(body.physics.BodyParts());
            at = ConjugateMirrorX(body.physics.BoneMatrix(body.physics.BodyParts()));
            vel = rag::mirror(gun.vel);
            spin = { gun.spin.x, -gun.spin.y, -gun.spin.z };
            body.physics.RemoveWeapon();
            return true;
        }
    }
    const Vec3 feet = tc_feet_of(who);
    if (!me && distance_sq(feet, eyes_near(feet)) > 80.0f * 80.0f) return false;
    const float yaw = me ? player_.death_yaw : army_.yaw[who];
    std::vector<assets::BoneTrs> trs;
    const auto gun_in = [&](const assets::SoldierAntState& st) {
        assets::EvaluateSoldierAntPose(shared_ant_->bank, shared_ant_->skel_3p, st, trs);
        const Mat4 in_pose = assets::ComputeSkeletonBoneModelTransform(shared_ant_->skel_3p, trs, shared_ant_->bank.wep_root_bone);
        return (shared_ant_->skel_3p.name == "tc_mpfb2_54" ? in_pose : ConjugateMirrorX(in_pose)) * // Turncoat's own skeleton is not mirrored
               Mat4::rotation_y(yaw) * Mat4::translation(feet);
    };
    constexpr float kBefore = 1.0f / 30.0f;
    const assets::SoldierAntState now = me ? player_pose_state(false) : soldier_pose_state(who, time_sec_, false);
    at = gun_in(now);
    const Mat4 was = gun_in(tc_pose_before(who, now, kBefore));
    vel = (at.translation_part() - was.translation_part()) / kBefore;
    spin = rag::turn_between(rag::quat_of(was), rag::quat_of(at)) / kBefore;
    // The body as a whole moves as well
    const TcSoldier& s = tc_of(who);
    vel += s.fall != 0u || me ? s.drift : Vec3{ army_.vel_x[who], army_.vel_y[who], army_.vel_z[who] };
    return true;
}

// Puts the gun of a kit there and lets go of it.
void WarSimulation::Impl::tc_let_fall(TcKit& k, const Mat4& at, const Vec3& vel, const Vec3& spin) const {
    AABB box;
    if (const CarriedSet* set = carried_set_.get()) {
        set->ForPieces(k.looks, [&](const CarriedSet::Piece& p) {
            const AABB& b = set->meshes[p.mesh].bounds;
            if (!b.valid()) return;
            for (uint32_t c = 0u; c < 8u; ++c) {
                box.expand(set->places[p.place].transform_point({ (c & 1u) ? b.max_pt.x : b.min_pt.x, (c & 2u) ? b.max_pt.y : b.min_pt.y,
                                                                  (c & 4u) ? b.max_pt.z : b.min_pt.z }));
            }
        });
    }
    if (!box.valid()) {
        box.min_pt = { -0.03f, -0.12f, -0.30f };
        box.max_pt = { 0.03f, 0.10f, 0.55f };
    }
    DebrisSystem::Piece g;
    g.id = k.id;
    g.center = (box.min_pt + box.max_pt) * 0.5f;
    const Vec3 half = (box.max_pt - box.min_pt) * 0.5f;
    // It lies on its receiver: handles and levers at the side stick out a little further
    g.half = { clamp_val(half.x, 0.015f, 0.035f), clamp_val(half.y * 0.85f, 0.04f, 0.20f), clamp_val(half.z, 0.10f, 0.80f) };
    g.pos = at.transform_point(g.center);
    g.rot = rag::quat_of(at);
    g.spin = spin;
    if (const float turn = length(g.spin); turn > 9.0f) g.spin *= 9.0f / turn;
    g.vel = vel + cross(g.spin, g.pos - at.translation_part());
    if (const float fast = length(g.vel); fast > 8.0f) g.vel *= 8.0f / fast;
    g.mass = rules_->soldier.kit_mass;
    g.friction = rules_->soldier.kit_friction;
    g.bounce = rules_->soldier.kit_bounce;
    g.gun = true;
    k.gun = g;
}

// The gun leaves the hands of somebody who has gone down.
void WarSimulation::Impl::tc_drop_kit(uint32_t who) {
    tc_of(who).dropped = true;
    if (round_over_ || tc_of(who).carries != TcCarries::All) return; // a spy has no gun to leave behind
    TcKit k = tc_kit_of(who);
    k.id = ++tc_next_kit_;
    k.left_s = rules_->soldier.kit_lies_s;
    const Vec3 feet = tc_feet_of(who);
    const uint32_t stance = tc_stance_of(who), h = k.id * 2654435761u;
    const auto some = [&](uint32_t shift) { return static_cast<float>((h >> shift) & 255u) / 127.5f - 1.0f; };
    Mat4 at;
    Vec3 vel{}, spin{};
    if (tc_gun_in_hands(who, at, vel, spin)) {
        spin += Vec3{ some(0u), 0.5f * some(8u), some(16u) } * 1.5f; // no two fall alike
    } else {
        const float yaw = who == me_ ? player_.death_yaw : army_.yaw[who];
        at = Mat4::rotation_x(0.5f) * Mat4::rotation_y(yaw + 0.8f * some(0u)) *
             Mat4::translation(feet + Vec3{ 0.3f * std::sin(yaw), kTcChestAt[stance] - 0.1f, 0.3f * std::cos(yaw) });
        spin = { some(8u), 0.5f * some(16u), 3.0f * (some(4u) < 0.0f ? -1.0f : 1.0f) };
    }
    tc_let_fall(k, at, vel, spin);
    // Never on the far side of a wall
    const Vec3 body = feet + Vec3{ 0.0f, 0.6f * kTcChestAt[stance] + 0.1f, 0.0f };
    ShotHit wall;
    if (tc_ray(body, k.gun.pos, wall, UINT32_MAX, false)) k.gun.pos = wall.pos - normalize(k.gun.pos - body, { 0.0f, -1.0f, 0.0f }) * 0.08f;
    tc_kits_.push_back(std::move(k));
}

// Whoever is helped up takes their own things back, if they still lie there.
void WarSimulation::Impl::tc_take_back(uint32_t who) {
    TcSoldier& s = tc_of(who);
    if (!s.dropped) return;
    s.dropped = false;
    for (size_t k = tc_kits_.size(); k-- > 0u;) {
        if (tc_kits_[k].owner != who) continue;
        tc_kits_.erase(tc_kits_.begin() + static_cast<ptrdiff_t>(k));
        return;
    }
}

void WarSimulation::Impl::tc_update_kits(float dt) {
    const float after = rules_->soldier.kit_falls_after_s;
    const auto lets_go = [&](uint32_t who) {
        TcSoldier& s = tc_of(who);
        if (s.life == TcLife::Alive) s.dropped = false;
        else if (!s.dropped && s.scene < 0 && s.since_down >= after) tc_drop_kit(who);
    };
    for (uint32_t i = 0u; i < bots(); ++i) lets_go(i);
    for_turns([&] { lets_go(me_); });
    std::erase_if(tc_kits_, [&](TcKit& k) {
        k.left_s -= dt;
        return k.left_s <= 0.0f || k.gun.pos.y < -200.0f || !std::isfinite(k.gun.pos.x + k.gun.pos.y + k.gun.pos.z);
    });
    if (tc_kits_.empty()) return;
    const auto move = [&](uint32_t, uint32_t b, uint32_t e) {
        for (uint32_t i = b; i < e; ++i) {
            DebrisSystem::Piece& g = tc_kits_[i].gun;
            if (((g.id + sim_tick_) & 31u) == 0u) DebrisSystem::WakeIfNothingBelow(g, shots_, collider_);
            DebrisSystem::Move(g, dt, shots_, collider_);
        }
    };
    if (pool_) pool_->parallel_for(static_cast<uint32_t>(tc_kits_.size()), 16u, move);
    else move(0u, 0u, static_cast<uint32_t>(tc_kits_.size()));
}

// The kit the player would get: within reach, in front of them, and no wall in between.
const WarSimulation::Impl::TcKit* WarSimulation::Impl::tc_kit_ahead() const {
    if (player_.tc.carries != TcCarries::All) return nullptr; // a spy picks up no gun
    const TcPlayerState& b = player_.tc;
    if (tc_kits_.empty() || !tc_is_up(me_) || tc_nobody_moves() || player_.in_vehicle_idx >= 0 || b.in_the_air || b.vault ||
        b.throw_in > 0.0f || b.out_in > 0.0f || tc_of(me_).scene >= 0 || remote_.kind != KitGadgetId::None) return nullptr;
    Vec3 eye{}, fwd{};
    get_player_aim_ray(eye, fwd);
    const float reach = rules_->soldier.kit_radius;
    const Vec3 me = player_.pos + Vec3{ 0.0f, 0.3f, 0.0f };
    std::array<std::pair<float, const TcKit*>, 4> best;
    best.fill({ 1e30f, nullptr });
    for (const TcKit& k : tc_kits_) {
        const float d2 = distance_sq(k.gun.pos, me);
        if (d2 > reach * reach) continue;
        const Vec3 to = k.gun.pos - eye;
        const float off = std::acos(clamp_val(dot(normalize(to, fwd), fwd), -1.0f, 1.0f));
        if (off > deg_to_rad(60.0f) && std::hypot(to.x, to.z) > 0.8f) continue;
        std::pair<float, const TcKit*> one{ off + 0.25f * std::sqrt(d2), &k };
        for (auto& o : best) if (one.first < o.first) std::swap(one, o);
    }
    for (const auto& [score, k] : best) {
        ShotHit wall;
        if (k && !tc_ray(eye, k->gun.pos + Vec3{ 0.0f, 0.08f, 0.0f }, wall, UINT32_MAX, false)) return k;
    }
    return nullptr;
}

// Somebody's own kit falls where the one lay that they pick up. Returns what they take.
WarSimulation::Impl::TcKit WarSimulation::Impl::tc_lay_down(TcKit& there, uint32_t who) {
    const TcKit taken = there;
    TcKit mine = tc_kit_of(who);
    mine.id = ++tc_next_kit_;
    mine.owner = kTcNobody;
    mine.left_s = rules_->soldier.kit_lies_s;
    tc_let_fall(mine, DebrisSystem::World(taken.gun, 1.0f) * Mat4::translation({ 0.0f, 0.12f, 0.0f }), {}, { 0.6f, 0.4f, 0.8f });
    there = mine;
    return taken;
}

// The same for a bot. It keeps its own clothes and what it has learnt, like the player.
void WarSimulation::Impl::tc_bot_takes_kit(uint32_t i, uint32_t id) {
    const auto there = std::find_if(tc_kits_.begin(), tc_kits_.end(), [&](const TcKit& k) { return k.id == id; });
    if (there == tc_kits_.end()) return;
    const TcKit taken = tc_lay_down(*there, i);
    TcSoldier& s = tc_[i];
    const uint8_t learnt = army_.gear[i].specialization;
    if (s.wears == 0xFFu) s.wears = army_.kit_id[i];
    army_.kit_id[i] = static_cast<uint8_t>(taken.kit);
    army_.gear[i] = GearOf(taken.sel);
    army_.gear[i].specialization = learnt;
    const BotGear& gear = army_.gear[i];
    tc_guns_[i] = EvalTcShotBallistics(bot_gun_spec(i, UniformOf(army_.team[i]) - 1u, std::min<uint32_t>(army_.kit_id[i], 4u)), GearSelection(gear));
    const auto rounds = [](int32_t n) { return static_cast<int16_t>(clamp_val(n, 0, 30000)); };
    army_.ammo_clip[i] = static_cast<float>(std::max(0, taken.mag));
    s.reserve = rounds(taken.reserve);
    army_.sidearm_ammo[i] = static_cast<float>(std::max(0, taken.pistol_mag));
    s.pistol_reserve = rounds(taken.pistol_reserve);
    army_.grenades_left[i] = static_cast<uint8_t>(clamp_val(taken.grenades, 0, 20));
    for (size_t k = 0u; k < 2u; ++k) s.gadget_left[k] = static_cast<uint8_t>(clamp_val(taken.gadget[k], 0, 20));
    s.launcher_rounds = tc_fires(static_cast<KitGadgetId>(gear.gadget1)) ? s.gadget_left[0] : uint8_t{ 0u };
    s.burst_left = 0;
    army_.reload_timer[i] = 0.0f;
    army_.active_slot[i] = static_cast<uint8_t>(KitEquipSlot::Primary);
    army_.fire_cooldown[i] = std::max(army_.fire_cooldown[i], 0.4f + tc_guns_[i].handling.deploy_s);
}

// A bot with less than a magazine left looks for more: an ammo bag of its side, or what somebody has dropped. One that is hurt
// looks for a medkit. True: it is on the way, or stands at the bag until it has enough. Before phase 3 only.
bool WarSimulation::Impl::tc_restocks(uint32_t i, float step, bool calm) {
    TcSoldier& s = tc_[i];
    s.fetch_wait = std::max(0.0f, s.fetch_wait - step);
    if (s.carries != TcCarries::All) return false;
    const int32_t mag = std::max(1, tc_guns_[i].mag_size);
    const Vec3 feet = tc_feet_of(i);
    const float reach = rules_->soldier.kit_radius, health = army_.health[i] / std::max(1.0f, army_.max_health[i]);
    const auto set_out = [&](const Vec3& to) {
        const uint32_t node = nav_.find_nearest_node_3d(to.x, to.y, to.z, true);
        if (node >= nav_.num_nodes() || distance_sq({ nav_.node_x[node], nav_.node_y[node], nav_.node_z[node] }, to) > 1.6f * 1.6f) return false;
        if (s.errand != node) army_.wp_count[i] = army_.wp_index[i] = 0u;
        s.errand = node;
        return true;
    };
    if (s.fetches != TcFetch::Nothing) {
        s.errand_s += step;
        bool there = false; // still something to be had
        if (s.fetches == TcFetch::Kit) {
            const auto kit = std::find_if(tc_kits_.begin(), tc_kits_.end(), [&](const TcKit& k) { return k.id == s.fetch; });
            there = kit != tc_kits_.end();
            if (there && calm && s.errand_s < 12.0f) {
                if (distance_sq(kit->gun.pos, feet + Vec3{ 0.0f, 0.3f, 0.0f }) > 0.64f * reach * reach) return true;
                tc_bot_takes_kit(i, s.fetch);
            }
        } else if (s.fetches == TcFetch::Offer) {
            // To the comrade who offers, until their bag lies there
            const KitGadgetId kind = static_cast<KitGadgetId>(s.fetch);
            const Vec3 by = tc_feet_of(me_), off = Vec3{ feet.x - by.x, 0.0f, feet.z - by.z };
            for (const TcThing& t : tc_things_) {
                if (t.kind != kind || t.owner != me_ || t.health <= 0.0f || distance_sq(t.pos, feet) > 7.0f * 7.0f || !set_out(t.pos)) continue;
                s.fetches = kind == KitGadgetId::MedkitBag ? TcFetch::Medkit : TcFetch::Ammo;
                s.fetch = t.id;
                s.errand_s = 0.0f;
                return true;
            }
            there = tc_is_up(me_) && tc_team_of(me_) == army_.team[i] && length(off) < 40.0f;
            s.at_bag = length(off) < 2.2f && std::fabs(feet.y - by.y) < 1.6f;
            if (there && calm && s.errand_s < 9.0f && (s.at_bag || set_out(by + normalize(off, { 1.0f, 0.0f, 0.0f }) * 1.6f))) return true;
        } else if (s.fetches == TcFetch::Breaker) {
            // To a cabinet, two for each: put the current back, or cut it (see tc_plan_power)
            const size_t box = s.fetch >> 1u;
            const bool off = (s.fetch & 1u) != 0u;
            there = box < level_power_.boxes.size() && !power_.empty() && power_[level_power_.boxes[box].section].off != off;
            if (there && calm && s.errand_s < 14.0f) {
                const PowerBox& b = level_power_.boxes[box];
                const Vec3 to = b.front - feet;
                if (to.x * to.x + to.z * to.z > 1.5f * 1.5f) return true;
                army_.look_yaw[i] = std::atan2(to.x, to.z);
                tc_switch_power(b.section, off, i, b.front);
            }
        } else {
            const TcThing* bag = tc_thing(s.fetch);
            there = bag != nullptr && bag->health > 0.0f && (s.fetches == TcFetch::Medkit ? health < 0.97f : s.reserve < 3 * mag);
            s.at_bag = there && distance_sq(bag->pos, feet) < 2.2f * 2.2f;
            if (there && calm && s.errand_s < 12.0f) return true;
        }
        s.fetch_wait = there ? 5.0f : 0.5f;
        s.fetches = TcFetch::Nothing;
        s.at_bag = false;
        s.errand = UINT32_MAX;
        army_.wp_count[i] = army_.wp_index[i] = 0u;
        return false;
    }
    const bool spent = static_cast<int32_t>(army_.ammo_clip[i]) + s.reserve < mag, hurt = health < rules_->soldier.ask_heal_below;
    if ((!spent && !hurt) || !calm || s.fetch_wait > 0.0f || s.errand != UINT32_MAX) return false;
    s.fetch_wait = 0.7f;
    const Vec3 eye = feet + Vec3{ 0.0f, kTcEyeAt[tc_stance_of(i)], 0.0f };
    float least = 1e9f;
    Vec3 to{};
    TcFetch what = TcFetch::Nothing;
    const auto consider = [&](TcFetch kind, uint32_t id, const Vec3& at, float far_m) {
        const float d = distance_sq(at, feet);
        if (d > far_m * far_m || d >= least || std::fabs(at.y - feet.y) > 2.0f) return;
        ShotHit wall;
        if (tc_ray(eye, at + Vec3{ 0.0f, 0.15f, 0.0f }, wall, UINT32_MAX, false)) return; // they have to see it
        least = d;
        to = at;
        what = kind;
        s.fetch = id;
    };
    for (const TcThing& t : tc_things_) {
        if (t.team != army_.team[i] || t.health <= 0.0f) continue;
        if (spent && t.kind == KitGadgetId::AmmoBox) consider(TcFetch::Ammo, t.id, t.pos, 16.0f);
        else if (hurt && t.kind == KitGadgetId::MedkitBag) consider(TcFetch::Medkit, t.id, t.pos, 12.0f);
    }
    const Thinker* const ai = thinkers_.empty() ? nullptr : tc_thinker(i);
    if (spent && (ai == nullptr || ai->kit == static_cast<uint8_t>(KitId::Assault))) // an AI player keeps what it has been asked to take
        for (const TcKit& k : tc_kits_) if (k.mag + k.reserve >= 2 * mag && k.left_s > 6.0f) consider(TcFetch::Kit, k.id, k.gun.pos, 12.0f);
    if (what == TcFetch::Nothing || !set_out(to)) return false;
    s.fetches = what;
    s.errand_s = 0.0f;
    return true;
}

// The player puts down what they have and takes what lies there.
void WarSimulation::Impl::tc_swap_kit(uint32_t id) {
    const auto there = std::find_if(tc_kits_.begin(), tc_kits_.end(), [&](const TcKit& k) { return k.id == id; });
    if (there == tc_kits_.end()) return;
    const KitLoadoutSelection own = player_.loadout.for_kit(player_.kit);
    const TcKit taken = tc_lay_down(*there, me_);

    TcPlayerState& b = player_.tc;
    if (b.gear_team == 0u) { // the next deployment is with their own again
        b.wears = player_.kit;
        tc_own_kit_ = player_.kit;
        tc_own_loadout_ = player_.loadout;
    }
    KitLoadoutSelection sel = taken.sel;
    sel.specialization = own.specialization; // what a soldier has learnt, and the uniform, stay their own
    sel.soldier_camo = own.soldier_camo;
    b.gear_team = taken.team;
    b.bolt = 0xFFu;
    for (int16_t& tube : b.loaded) tube = -1;
    player_.kit = taken.kit;
    player_.weapon_idx = static_cast<int32_t>(taken.kit);
    player_.loadout.for_kit(taken.kit) = SanitizeKitLoadout(taken.kit, sel, tc_team_of(me_));
    player_.primary_weapon_id = static_cast<uint8_t>(player_.loadout.for_kit(taken.kit).primary_weapon_id);
    sync_player_kit_gadgets(player_, true);
    const int32_t gun = clamp_val(player_.weapon_idx, 0, 4);
    player_.ammo[gun] = taken.mag;
    player_.reserve_ammo[gun] = taken.reserve;
    player_.sidearm_ammo = std::min(taken.pistol_mag, player_.sidearm_max_ammo);
    player_.sidearm_reserve = taken.pistol_reserve;
    player_.grenades = static_cast<uint32_t>(clamp_val<int32_t>(taken.grenades, 0, static_cast<int32_t>(player_.max_grenades)));
    player_.gadget1_ammo = clamp_val(taken.gadget[0], 0, player_.gadget1_max_ammo);
    player_.gadget2_ammo = clamp_val(taken.gadget[1], 0, player_.gadget2_max_ammo);
    player_.gadget3_ammo = clamp_val(taken.gadget[2], 0, player_.gadget3_max_ammo);
    raise_tc_gun(player_, frame_audio_);
}

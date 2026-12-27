// How soldiers look from outside: what is in their hands, and since when they shoot, load, throw, get up or turn round. Their
// poses are worked out from this (assets/tc_soldier_pose.inl), for the picture as well as for where bullets hit. Also here:
// what bots need both hands for. Part of war_simulation.cpp.

// Which weapon of TC's animations every gun and gadget is.
void WarSimulation::Impl::tc_learn_hands() {
    hands_ = Hands{};
    if (!tc_rules_ || !shared_ant_ || !shared_ant_->valid) return;
    const assets::TcSoldierAnimBank& bank = shared_ant_->bank;
    const assets::TcArsenalData& all = assets::TcArsenal();
    const auto of = [&](const assets::TcCarriedItem& it, assets::TcHold otherwise) {
        HandsOn h{ bank.weapon_number(it.parts.anim_id), otherwise };
        if (h.weapon < bank.weapons.size()) h.hold = bank.weapons[h.weapon].hold;
        return h;
    };
    for (size_t k = 0u; k < hands_.guns.size(); ++k) hands_.guns[k] = of(all.guns[k], assets::TcHold::Rifle);
    for (size_t k = 0u; k < hands_.sidearms.size(); ++k) hands_.sidearms[k] = of(all.sidearms[k], assets::TcHold::Pistol);
    for (size_t side = 0u; side < 2u; ++side) {
        for (size_t k = 0u; k < hands_.gadgets[side].size(); ++k) hands_.gadgets[side][k] = of(all.gadgets[side][k], assets::TcHold::Hand);
    }
    hands_.known = bank.knows(assets::TcHold::Pistol) && bank.knows(assets::TcHold::Launcher);
}


void WarSimulation::Impl::tc_hands_on(const HeldItemKey& item, assets::SoldierAntState& st) const {
    HandsOn h{ 255u, assets::TcHold::Nothing };
    switch (item.kind) {
    case HeldItemKey::Kind::Primary:
        h = hands_.guns[std::min<size_t>(item.id, hands_.guns.size() - 1u)];
        st.under_barrel = item.launcher != 0u ? static_cast<uint8_t>(1u + item.launcher)
                                              : (item.slot2 == static_cast<uint8_t>(UnderbarrelAttachment::Foregrip) ? uint8_t{ 1u } : uint8_t{ 0u });
        break;
    case HeldItemKey::Kind::Sidearm: h = hands_.sidearms[std::min<size_t>(item.id, hands_.sidearms.size() - 1u)]; break;
    case HeldItemKey::Kind::Gadget: h = hands_.gadgets[item.team == 2u ? 1u : 0u][std::min<size_t>(item.id, hands_.gadgets[0].size() - 1u)]; break;
    default: break;
    }
    st.weapon = h.weapon;
    st.hold = h.hold;
}

// What the player holds. `launcher`: they aim with the one under the barrel. Nothing: none of TC's things.
HeldItemKey WarSimulation::Impl::tc_player_item(const KitLoadoutSelection& sel, bool& launcher) const {
    const uint8_t team = player_.tc.gear_team != 0u ? player_.tc.gear_team : UniformOf(static_cast<uint32_t>(player_.team));
    const KitToolKind tool = KitSpecialTool(sel.gadget1, sel.gadget2, sel.gadget3, sel.underbarrel);
    KitGadgetId gadget = KitGadgetId::None;
    launcher = false;
    switch (player_.active_slot) {
    case KitEquipSlot::Primary: return assets::HeldPrimaryKey(sel, team);
    case KitEquipSlot::Sidearm: return assets::HeldSidearmKey(sel, team);
    case KitEquipSlot::Grenade: return assets::HeldGadgetKey(KitGadgetId::None, team);
    case KitEquipSlot::Gadget1: gadget = sel.gadget1; break;
    case KitEquipSlot::Gadget2: gadget = sel.gadget2; break;
    case KitEquipSlot::Gadget3: gadget = sel.gadget3; break;
    case KitEquipSlot::Knife: gadget = KitGadgetId::Knife; break;
    case KitEquipSlot::TacticalGear: gadget = KitGadgetId::Binoculars; break;
    case KitEquipSlot::SpecialTool:
        if (tool == KitToolKind::LaserSwitch) return assets::HeldPrimaryKey(sel, team);
        gadget = KitToolGadget(tool);
        break;
    default: break;
    }
    if (gadget == KitGadgetId::None) return {};
    if (gadget == KitGadgetId::Knife) return assets::HeldKnifeKey(sel.knife, team);
    if (player_.active_slot == KitEquipSlot::Gadget1) {
        const HeldItemKey gun = assets::HeldPrimaryKey(sel, team);
        launcher = gun.launcher != 0u;
        if (launcher) return gun;
    }
    return assets::HeldGadgetKey(gadget, team);
}

HeldItemKey WarSimulation::Impl::tc_in_hands(uint32_t who) const {
    const auto with_bolt = [&](HeldItemKey k) {
        if (k.kind == HeldItemKey::Kind::Gadget && IsCrossbow(static_cast<KitGadgetId>(k.id))) k.slot2 = tc_bolt_of(who);
        return k;
    };
    if (who == me_) {
        bool launcher = false;
        return with_bolt(tc_player_item(SanitizeKitLoadout(player_.kit, player_.loadout.for_kit(player_.kit)), launcher));
    }
    const TcSoldier& s = tc_[who];
    const uint8_t team = UniformOf(army_.team[who]);
    if (s.at_patient > 0.0f) return assets::HeldGadgetKey(KitGadgetId::Defibrillator, team);
    if (s.carries == TcCarries::Knife && (s.task.t < 0.0f || s.task.id == KitGadgetId::None)) return assets::HeldKnifeKey(tc_knife_of(who), team);
    const KitLoadoutSelection sel = GearSelection(army_.gear[who]);
    if (s.task.t >= 0.0f && s.task.id != KitGadgetId::None) {
        if (IsTcLauncher(s.task.id)) if (const HeldItemKey gun = assets::HeldPrimaryKey(sel, team); gun.launcher != 0u) return gun;
        return assets::HeldGadgetKey(s.task.id, team);
    }
    switch (static_cast<KitEquipSlot>(army_.active_slot[who])) {
    case KitEquipSlot::Sidearm: return assets::HeldSidearmKey(sel, team);
    case KitEquipSlot::Knife:
        if (army_.melee_age[who] < (army_.prone[who] != 0u ? 0.62f : 0.90f)) return assets::HeldKnifeKey(tc_knife_of(who), team);
        break;
    case KitEquipSlot::Gadget1:
        if (const HeldItemKey gun = assets::HeldPrimaryKey(sel, team); gun.launcher != 0u || !bots_fire(sel.gadget1)) return gun;
        return with_bolt(assets::HeldGadgetKey(sel.gadget1, team));
    case KitEquipSlot::Gadget2:
        if (IsCrossbow(sel.gadget2)) return with_bolt(assets::HeldGadgetKey(sel.gadget2, team));
        break;
    default: break;
    }
    if (s.carries == TcCarries::Launcher) return assets::HeldGadgetKey(sel.gadget1, team);
    return tc_on_pistol(who) ? assets::HeldSidearmKey(sel, team) : assets::HeldPrimaryKey(sel, team);
}

namespace {
constexpr float kTcReacts = 1.17f;           // s, all of TC's reactions to a hit
constexpr float kRuns = 2.6f, kSprints = 5.05f; // m/s, from there on a walk is a run and a run a sprint
}

// Coming to a halt, and the gun on its bipod
void WarSimulation::Impl::tc_look_at_halt(uint32_t who, float dt, const SoldierLook* told, bool elsewhere) {
    const bool me = who == me_;
    TcLooks& l = tc_of(who).looks;
    constexpr float kStands = 0.9f;           // m/s; from there on the pose is more one of somebody who stands
    l.went = std::max(l.pace, l.went - 14.0f * dt); // the way out of a sprint takes half a second
    if (l.pace > kStands || elsewhere) l.stopped = -1.0f;
    else if (l.stopped >= 0.0f) l.stopped = std::min(9.0f, l.stopped + dt);
    else if (l.went > 1.3f) {
        l.stopped = 0.0f;
        l.stop_from = l.went > kSprints ? uint8_t{ 3u } : (l.went > kRuns ? uint8_t{ 2u } : uint8_t{ 1u });
        l.went = 0.0f;
    }

    if (l.bipod_up >= 0.0f && (l.bipod_up += dt) > 1.1f) l.bipod_up = -1.0f;
    const bool rests = !elsewhere && (told ? told->bipod : me && (player_.tc.resting || player_.tc.rested_s > 0.0f));
    const float yaw = me ? player_.yaw : army_.yaw[who];
    // Who turns further than the body goes round the gun puts it down once more
    if (rests && l.bipod >= 0.0f && std::fabs(wrap_angle(yaw - l.bipod_yaw)) > (l.stance == 2u ? 0.8f : 0.55f)) l.bipod = -1.0f;
    if (rests && l.bipod < 0.0f) {
        l.bipod = 0.0f;
        l.bipod_up = -1.0f;
        l.bipod_yaw = yaw;
        l.bipod_high = -1.0f;
        if (l.stance < 2u) {
            // What it stands on, as `bipod_rest` found it, and how deep that is
            const Vec3 feet = tc_feet_of(who);
            const float top = l.stance == 0u ? 1.62f : 1.10f;
            const auto high = [&](float ahead) {
                const Vec3 over = feet + Vec3{ ahead * std::sin(yaw), top, ahead * std::cos(yaw) };
                float t = 0.0f;
                Vec3 n{};
                return collider_.RaycastSegment(over, over - Vec3{ 0.0f, 0.95f, 0.0f }, t, n) ? top - 0.95f * t : -1.0f;
            };
            constexpr float kProbe = 0.75f, kStep = 0.05f;
            l.bipod_high = high(kProbe);
            if (shared_ant_ && l.bipod_high > shared_ant_->bank.bipod_most[l.stance]) { // too high for TC's poses: they aim over it as usual
                l.bipod = -1.0f;
                return;
            }
            l.bipod_reach = { kProbe, kProbe };
            const auto same = [&](float ahead) { return std::fabs(high(ahead) - l.bipod_high) < 0.05f; };
            for (float d = kProbe - kStep; d > 0.3f && same(d); d -= kStep) l.bipod_reach.x = d;
            for (float d = kProbe + kStep; d < 1.2f && same(d); d += kStep) l.bipod_reach.y = d;
        }
    } else if (rests) {
        l.bipod += dt;
    } else if (l.bipod >= 0.0f) {
        l.bipod_up = l.bipod > 0.5f ? 0.0f : -1.0f;
        l.bipod = -1.0f;
    }
}

// The body gives way to a hit, and another way when it still does so from the one before: TC has four in a row. Only the body
// as it is seen and hit; aim and steps go on.
void WarSimulation::Impl::tc_struck(const TcHarm& h) {
    if (h.arm.kind == TcArmKind::Fall || h.arm.kind == TcArmKind::OutOfBounds || h.arm.kind == TcArmKind::GaveUp || h.arm.kind == TcArmKind::Fire) return;
    TcLooks& l = tc_of(h.target).looks;
    const bool again = l.hit >= 0.0f;
    l.hit_before = again ? l.hit : -1.0f;
    l.hit_row = again ? static_cast<uint8_t>((l.hit_row + 1u) & 3u) : uint8_t{ 0u };
    l.hit = 0.0f;
    const Vec3 at = tc_feet_of(h.target);
    const float from = wrap_angle(std::atan2(h.from.x - at.x, h.from.z - at.z) - (h.target == me_ ? player_.yaw : army_.yaw[h.target]));
    l.hit_side = std::fabs(from) < 0.25f * kPi ? uint8_t{ 0u } : (std::fabs(from) > 0.75f * kPi ? uint8_t{ 1u } : (from < 0.0f ? uint8_t{ 2u } : uint8_t{ 3u }));
}

// One tick of what others see of them. Looks at nobody else: runs on the workers.
constexpr float kGunDown = -0.9f; // rad: where a gun points that is down because of a comrade

void WarSimulation::Impl::tc_look(uint32_t who, float dt, const SoldierLook* told) {
    const bool me = who == me_;
    if (me ? (!player_.player_alive || player_.hp <= 0.0f) : army_.alive[who] == 0u) return; // who falls stays the way they were
    TcSoldier& s = tc_of(who);
    TcLooks& l = s.looks;
    const auto on = [dt](float& t, float until) { if (t >= 0.0f && (t += dt) > until) t = -1.0f; };
    const uint8_t stance = static_cast<uint8_t>(tc_stance_of(who));
    const float yaw = me ? player_.yaw : army_.yaw[who];
    float vx = me ? player_.vel.x : army_.vel_x[who], vz = me ? player_.vel.z : army_.vel_z[who];
    const bool swims = me ? player_.swimming : army_.swimming[who] != 0u;

    if (!me && !told && s.task.t < 0.0f && s.scene < 0) {
        // Back to the main gun when there is nothing more to do with the other thing. Whoever joins a spy has no more than a pistol.
        uint8_t& slot = army_.active_slot[who];
        const uint8_t pistol = static_cast<uint8_t>(KitEquipSlot::Sidearm);
        const uint8_t main = tc_on_pistol(who) ? pistol : static_cast<uint8_t>(s.carries == TcCarries::Launcher ? KitEquipSlot::Gadget1 : KitEquipSlot::Primary);
        const bool idle = l.shot < 0.0f || l.shot > 1.2f;
        const bool other = slot == static_cast<uint8_t>(KitEquipSlot::Gadget1) || slot == static_cast<uint8_t>(KitEquipSlot::Grenade) ||
                           (slot == pistol && slot != main && army_.own_sight_age[who] > 2.0f);
        if (other && idle && l.drawn < 0.0f && army_.fire_cooldown[who] <= 0.0f) slot = main;
    }
    const HeldItemKey item = told ? told->item : tc_in_hands(who);
    if (l.fresh) {
        l = TcLooks{};
        l.fresh = false;
        l.stance = l.before = stance;
        l.feet = yaw;
        l.item = item;
        l.floor_y = me ? 0.0f : army_.pos_y[who];
        l.at_x = me ? 0.0f : army_.pos_x[who];
        l.at_z = me ? 0.0f : army_.pos_z[who];
    }
    if (!me) {
        // Who runs against a wall or somebody does not get on: then the legs do not either, instead of freezing in mid-stride
        const float went = std::hypot(army_.pos_x[who] - l.at_x, army_.pos_z[who] - l.at_z) / std::max(dt, 1e-4f), wants = std::hypot(vx, vz);
        l.at_x = army_.pos_x[who];
        l.at_z = army_.pos_z[who];
        l.gets_on += clamp_val(std::min(went, 12.0f) - l.gets_on, -20.0f * dt, 40.0f * dt);
        if (wants > l.gets_on + 0.3f) { vx *= (l.gets_on + 0.3f) / wants; vz *= (l.gets_on + 0.3f) / wants; }
        const float up = army_.pos_y[who] - l.floor_y;
        l.floor_y += up;
        if (std::fabs(up) > std::max(0.10f, 6.0f * dt) && std::fabs(up) < 1.5f && !l.climb && !swims && s.scene < 0) l.step = clamp_val(l.step - up, -1.0f, 1.5f);
        l.step_v = l.step > 0.0f ? l.step_v + 9.8f * dt : 0.0f; // down they fall, up they are quick
        l.step = l.step > 0.0f ? std::max(0.0f, l.step - l.step_v * dt) : std::min(0.0f, l.step + 4.0f * dt);
    }

    if (!told) {
        l.lowers = clamp_val(l.lowers + ((me ? player_.tc.lowers : s.lowers_s > 0.0f) ? 5.0f : -3.0f) * dt, 0.0f, 1.0f);
        s.lowers_s = std::max(0.0f, s.lowers_s - dt);
    }
    on(l.changed, 1.6f);
    if (stance != l.stance) {
        l.before = l.stance;
        l.stance = stance;
        l.changed = 0.0f;
        l.turned = -1.0f;
        l.turn = 0u;
        l.dives = stance == 2u && l.went > kSprints;
    }

    on(l.drawn, 1.3f);
    if (me && !told && l.gone && !player_.tc.gone) { // the next one, or something else
        l.put = -1.0f;
        l.drawn = 0.0f;
    }
    if (item != l.item) {
        constexpr uint8_t kKnife = static_cast<uint8_t>(KitGadgetId::Knife);
        const auto knife = [](const HeldItemKey& k) { return k.kind == HeldItemKey::Kind::Gadget && k.id == kKnife; };
        l.drawn = knife(item) || knife(l.item) ? -1.0f : 0.0f; // the blow itself brings it out and puts it away
        l.item = item;
    }

    if (!told || told->hit < 0.0f) {
        on(l.hit, kTcReacts);
    } else {
        if (l.hit < 0.0f || told->hit < l.hit || told->hit_row != l.hit_row) l.hit_before = l.hit;
        l.hit = told->hit < kTcReacts ? told->hit : -1.0f;
        l.hit_side = told->hit_side;
        l.hit_row = told->hit_row;
    }
    on(l.shot, 2.5f);
    const float flash = me ? player_.fp_ant_fire_timer : army_.muzzle_timer[who];
    if (flash > 0.0f && flash >= l.flash) l.shot = 0.0f; // every shot starts it anew
    l.flash = flash;

    const auto does = [told](SoldierLook::Does what) { return told->does == what ? told->since : -1.0f; };
    const float load = me ? player_.reload_timer : army_.reload_timer[who];
    if (told) {
        l.reload = does(SoldierLook::Does::Reloads);
        if (l.reload >= 0.0f) l.reload_len = told->lasts;
    } else if (load <= 0.0f) {
        l.reload = -1.0f;
    } else if (l.reload < 0.0f || load > l.reload_len - l.reload + 0.05f) {
        l.reload_len = load;
        l.reload = 0.0f;
    } else {
        l.reload = l.reload_len - load;
    }

    if (told) {
        l.throws = does(SoldierLook::Does::Throws);
        l.put = does(SoldierLook::Does::PutsDown);
        l.gone = told->gone;
    } else if (me) {
        on(l.throws, 1.3f);
        on(l.put, 2.0f);
        if (player_.tc.throw_in > 0.0f && l.throws < 0.0f) l.throws = 0.0f;
        if (player_.tc.holds) l.throws = std::min(l.throws, GetTcGadgetSpec(KitGadgetId::None).pull_s);
        if (player_.tc.out_in > 0.0f && l.put < 0.0f) l.put = 0.0f;
        l.gone = player_.tc.gone;
    } else {
        const TcTask& k = s.task;
        const bool grenade = k.t >= 0.0f && k.id == KitGadgetId::None, leaves = k.t >= 0.0f && !grenade && !IsTcLauncher(k.id);
        l.throws = grenade ? k.t : -1.0f;
        l.put = leaves && k.t >= k.begins ? k.t - k.begins : -1.0f;
        l.gone = leaves && k.t >= k.out;
    }

    if (!me && l.post != 0u) tc_look_at_post(who, dt);

    tc_look_at_climb(who, dt, told);
    const bool flies = me ? !player_.grounded && !swims && player_.in_vehicle_idx < 0 : army_.vault_active[who] != 0u;
    l.air = flies && !l.climbs ? std::max(0.0f, l.air) + dt : -1.0f;
    l.pace = std::hypot(vx, vz);
    tc_look_at_halt(who, dt, told, flies || swims || s.scene >= 0 || s.helped != 0u);

    // The feet go along with them on the move. On the spot they stay until the look is too far aside, then they step round
    float aside = wrap_angle(yaw - l.feet);
    if (vx * vx + vz * vz > 0.35f * 0.35f || flies || swims || s.scene >= 0 || s.helped != 0u || !shared_ant_ || !shared_ant_->valid) {
        l.turned = -1.0f;
        l.turn = 0u;
        l.feet = wrap_angle(yaw - aside * std::exp(-9.0f * dt));
        return;
    }
    if (l.turned < 0.0f && std::fabs(aside) > deg_to_rad(stance == 2u ? 55.0f : 70.0f)) {
        l.turn = static_cast<uint8_t>((aside < 0.0f ? 1u : 3u) + (stance == 0u && std::fabs(aside) > deg_to_rad(120.0f) ? 1u : 0u));
        l.turned = 0.0f;
        l.turn_from = l.feet;
    }
    if (l.turned >= 0.0f) {
        assets::SoldierAntState held;
        tc_hands_on(l.item, held);
        const auto& all = shared_ant_->bank.turns[static_cast<size_t>(held.hold)][stance];
        if (const float whole = wrap_angle(yaw - l.turn_from); stance == 0u && (l.turn & 1u) != 0u && std::fabs(whole) > deg_to_rad(130.0f) && (whole < 0.0f) == (l.turn == 1u)) {
            // It becomes half a turn: the other animation goes on from where the feet are
            const float done = wrap_angle(l.feet - l.turn_from);
            l.turned = all[l.turn].when(done);
            l.turn_from = wrap_angle(l.feet - all[l.turn].at(l.turned));
            ++l.turn;
        }
        const assets::TcTurnSteps& steps = all[(l.turn - 1u) & 3u];
        float go = dt * (1.0f + clamp_val((std::fabs(aside) - 0.8f) / 1.0f, 0.0f, 1.2f)); // who whirls round takes quicker steps
        while (go > 0.4f * dt && std::fabs(steps.at(l.turned + go) - steps.at(l.turned)) > 9.0f * dt) go *= 0.8f;
        l.turned += go;
        l.feet = wrap_angle(l.turn_from + steps.at(l.turned));
        if (l.turned >= steps.seconds) {
            l.turned = -1.0f;
            l.turn = 0u;
        }
    }
    // Nobody can twist themselves further than this
    constexpr float kMost = 1.75f;
    aside = wrap_angle(yaw - l.feet);
    if (std::fabs(aside) > kMost) {
        const float feet = wrap_angle(yaw - std::copysign(kMost, aside));
        l.turn_from = wrap_angle(l.turn_from + feet - l.feet);
        l.feet = feet;
    }
}

void WarSimulation::Impl::tc_update_looks(float dt) {
    const auto run = [&](uint32_t b, uint32_t e) { for (uint32_t i = b; i < e; ++i) tc_look(i, dt); };
    if (pool_ && army_.active_count >= 128u) pool_->parallel_for(bots(), 64u, [&](uint32_t, uint32_t b, uint32_t e) { run(b, e); });
    else run(0u, bots());
    tc_look(me_, dt);
    for (uint32_t i = bots(); i < army_.active_count; ++i) {
        TcTurn turn(*this, i);
        if (turn.person) tc_look(i, dt);
    }
}

// In a few words, for whoever looks for a certain moment
std::string WarSimulation::Impl::tc_doing(uint32_t i) const {
    const TcSoldier& s = tc_[i];
    const TcLooks& l = s.looks;
    std::string t = army_.alive[i] == 0u ? "down" : (l.stance == 2u ? "prone" : (l.stance == 1u ? "crouched" : "standing"));
    const auto add = [&](bool yes, const char* word) { if (yes) t += std::string(" ") + word; };
    add(l.item.kind == HeldItemKey::Kind::Primary, "gun");
    add(l.item.kind == HeldItemKey::Kind::Sidearm, "pistol");
    if (l.item.kind == HeldItemKey::Kind::Gadget) t += " gadget" + std::to_string(l.item.id);
    add(l.throws >= 0.0f, "throwing");
    add(l.put >= 0.0f, "putting");
    add(l.drawn >= 0.0f, "drawing");
    add(l.reload >= 0.0f, "loading");
    add(l.shot >= 0.0f && l.shot < 0.3f, "shooting");
    add(l.changed >= 0.0f && l.changed < 0.8f, "changing");
    add(l.turned >= 0.0f, "turning");
    add(l.stopped >= 0.0f && l.stopped < 1.0f, "stopping");
    add(l.bipod >= 0.0f, "bipod");
    add(l.hit >= 0.0f, "struck");
    add(s.at_patient > 0.0f, "helping");
    add(s.wears < 5u, "swapped");
    add(s.fetches != TcFetch::Nothing, "fetching");
    add(s.carries == TcCarries::All && tc_on_pistol(i), "spent");
    add(s.scene >= 0, "scene");
    add(l.at_post > 0.9f, "mortar");
    add(s.helped != 0u, "rising");
    add(l.air >= 0.0f, "air");
    if (l.climb) t += l.climb->look.way == ClimbLook::Way::Low ? " hurdling" : l.climb->look.way == ClimbLook::Way::High ? " vaulting" : " climbing";
    add(army_.sprinting[i] != 0u, "running");
    add(army_.aim_blend[i] > 0.9f, "aiming");
    if (carried_set_) carried_set_->ForLights(l.item, [&](const CarriedSet::Light& x) { t += x.kind == GunLight::Kind::Glint ? " scope" : x.kind == GunLight::Kind::Laser ? " laser" : " lamp"; });
    add(army_.hit_flash_timer[i] > 0.0f, "hurt");
    add(army_.health[i] < 0.6f * army_.max_health[i], "wounded");
    static constexpr const char* kKits[] = { " assault", " support", " engineer", " recon", " assault" }; // by KitId
    t += army_.team[i] == 2u ? " ru" : " us";
    if (army_.kit_id[i] < std::size(kKits)) t += kKits[army_.kit_id[i]];
    const bool foe = army_.team[i] != tc_team_of(me_);
    const TcSpy* const spy = tc_spy(i);
    if (spy != nullptr || tc_is_guest(i)) t += std::string(foe ? " their" : " our") + (spy != nullptr ? "spy" : "guest") + (s.masked ? " masked" : " open");
    add(spy != nullptr && spy->through >= 0.5f, "behind");
    add(s.checks != kTcNobody, "doubting");
    add(s.glare > 0.25f, "dazzled");
    add(s.masked && !tc_above_suspicion(i), "suspect");
    static constexpr const char* kAims[] = { " at:order", " at:flag", " at:fight", " at:guard", " at:sneak" }; // by TcAim
    if (i < minds_.size() && static_cast<size_t>(minds_[i].aim) < std::size(kAims)) t += kAims[static_cast<size_t>(minds_[i].aim)];
    return t;
}

// How high above their feet the sign of somebody hovers. It goes down and up as their head does in TC's animations.
float WarSimulation::Impl::tc_tag_at(uint32_t who) const {
    const TcLooks& l = tc_[who].looks;
    const uint8_t now = army_.prone[who] != 0u ? uint8_t{ 2u } : (army_.crouched[who] != 0u ? uint8_t{ 1u } : uint8_t{ 0u });
    if (l.climb) return kTcTagAt[now] + tc_climbs_higher(who);
    if (l.changed < 0.0f || l.stance != now || l.before > 2u) return kTcTagAt[now];
    const bool down = now == 2u, up = l.before == 2u;
    const float t = saturate((l.changed - (down ? 0.10f : (up ? 0.20f : 0.15f))) / (down ? 0.7f : (up ? 1.0f : 0.6f)));
    return lerp(kTcTagAt[l.before], kTcTagAt[now], t * t * (3.0f - 2.0f * t));
}

// All that goes into the pose of a living soldier.
void WarSimulation::Impl::tc_show_looks(uint32_t who, assets::SoldierAntState& st) const {
    const bool me = who == me_;
    const TcSoldier& s = tc_of(who);
    const TcLooks& l = s.looks;
    tc_hands_on(l.item, st);
    st.aiming = me ? player_.ads_active : (army_.aim_blend[who] > 0.45f || (l.shot >= 0.0f && l.shot < 1.0f));
    st.aim_pitch_rad = lerp(st.aim_pitch_rad, kGunDown, l.lowers);
    st.shot_age = l.shot >= 0.0f ? l.shot : 99.0f;
    if (l.item.kind == HeldItemKey::Kind::Primary && l.shot >= 0.0f) {
        const auto& gun = assets::TcGun(static_cast<PrimaryWeaponId>(l.item.id)).spec.handling;
        if ((gun.fire_modes & 24u) != 0u) st.bolt_time = l.shot - gun.bolt_delay_s;
    }
    st.throw_time = l.throws;
    st.put_time = l.put;
    st.hand_empty = l.gone;
    st.draw_time = l.drawn;
    st.paddles_time = !me && s.at_patient > 0.0f ? s.at_patient : -1.0f;
    st.reloading = l.reload >= 0.0f && !st.swimming;
    st.reload_time = std::max(0.0f, l.reload);
    st.reload_length = l.reload_len;
    st.stance_before = l.before;
    st.stance_time = l.changed;
    st.turn = l.turn;
    st.turn_time = l.turned;
    st.air_time = l.air;
    st.airborne = l.air >= 0.0f && !st.swimming && st.stance == 0u;
    st.aim_yaw_offset_rad = wrap_angle((me ? player_.yaw : army_.yaw[who]) - l.feet);
    if (l.hit >= 0.0f) {
        st.hit_age = l.hit;
        st.hit_before = l.hit_before;
        st.hit_row = l.hit_row;
        st.hit_dir_quad = l.hit_side;
    }
    st.stop_from = l.stop_from;
    st.stop_time = l.stopped;
    st.dives = l.dives;
    st.bipod_time = l.bipod;
    st.bipod_up = l.bipod_up;
    st.bipod_high = l.bipod_high;
    st.bipod_reach = l.bipod_reach;
    st.bipod_yaw = wrap_angle((me ? player_.yaw : army_.yaw[who]) - l.bipod_yaw);
    tc_show_climb(who, st);
    // Which way the ground rises is known as seen from the feet
    const float c = std::cos(st.aim_yaw_offset_rad), a = std::sin(st.aim_yaw_offset_rad);
    st.rise_ahead = s.rise[0] * c + s.rise[1] * a;
    st.rise_right = s.rise[1] * c - s.rise[0] * a;
}

// What moves the face of somebody, nullptr if it stays still: they are too far away, or wear a mask
const assets::TcFaceLibrary* WarSimulation::Impl::tc_face_of(const VariantSkinInfo& outfit, const Vec3& pos, const Vec3& eye) const {
    if (outfit.face == 0u) return nullptr;
    const float range = assets::TcArsenal().face_range_m;
    if (distance_sq(pos, eye) > range * range) return nullptr;
    const auto it = shared_ant_->bank.faces.find(outfit.face);
    return it != shared_ant_->bank.faces.end() ? &it->second : nullptr;
}

// For the picture only. Whoever comes into view is not surprised in the middle of anything.
void WarSimulation::Impl::tc_put_face(const assets::TcFaceLibrary& head, uint32_t cache_id, const assets::SoldierAntState& st, float time, float dt,
                                       std::vector<assets::BoneTrs>& pose) const {
    constexpr float kFires = 0.2f; // s; longer than the time between two shots of an automatic gun
    SoldierPrevBoneCacheEntry& own = prev_soldier_bone_cache_[cache_id];
    const bool again = own.face_tick == sim_tick_, goes_on = own.face_tick + 1ull == sim_tick_;
    if (!again && !goes_on) own.face = {};
    own.face.Step(st.shot_age >= 0.0f ? st.shot_age < kFires : st.firing, st.hit_reaction_timer > 0.0f, st.dead,
                  again ? 0.0f : goes_on ? dt : assets::TcFaceNow::kFades);
    own.face_tick = sim_tick_;
    assets::PoseTcFace(shared_ant_->bank, head, own.face, time + static_cast<float>(cache_id % 97u) * 1.31f, st.scene, st.scene_time, pose);
}

// ---------------------------------------------------------------------------------------------------------------------
// What bots need both hands for
// ---------------------------------------------------------------------------------------------------------------------

// Begins it. Touches nobody else: phase 3 calls this for grenades.
bool WarSimulation::Impl::tc_begin_task(uint32_t i, KitGadgetId id, uint8_t slot, const Vec3& to, float yaw, const Vec3& vel) {
    TcTask& k = tc_[i].task;
    if (k.t >= 0.0f || tc_[i].scene >= 0 || tc_[i].helped != 0u || tc_[i].at_patient > 0.0f) return false;
    constexpr float kThrown = 0.65f, kThrowOver = 1.1f; // of TC's animation for a quick throw
    const TcGadgetSpec& spec = GetTcGadgetSpec(id);
    const bool grenade = id == KitGadgetId::None, launcher = IsTcLauncher(id);
    const bool at_hand = launcher && assets::HeldPrimaryKey(GearSelection(army_.gear[i]), army_.team[i]).launcher != 0u;
    k.id = id;
    k.slot = slot;
    k.t = 0.0f;
    k.begins = grenade ? 0.0f : (at_hand ? tc_guns_[i].handling.swap_s : std::max(0.2f, spec.deploy_s));
    k.out = grenade ? kThrown : k.begins + std::max(0.1f, spec.release_s);
    k.over = grenade ? kThrowOver : k.out + (launcher ? 0.6f : 0.35f);
    k.to = to;
    k.vel = vel;
    k.yaw = yaw;
    k.still = !grenade && !is_bag(id);
    if (grenade) {
        army_.grenade_cd[i] = std::max(army_.grenade_cd[i], k.over);
    } else if (k.still && !launcher) {
        army_.crouched[i] = 1u;
        army_.stance_hold_timer[i] = std::max(army_.stance_hold_timer[i], k.over);
    }
    if (!grenade) army_.reload_timer[i] = 0.0f; // the gun goes down, however far that was
    army_.fire_cooldown[i] = std::max(army_.fire_cooldown[i], k.over + (grenade ? 0.0f : tc_guns_[i].handling.deploy_s));
    tc_[i].burst_left = 0;
    return true;
}

// It leaves the hand.
void WarSimulation::Impl::tc_finish_task(uint32_t i, const TcTask& k) {
    TcSoldier& s = tc_[i];
    uint64_t& rng = army_.rng_state[i];
    const Vec3 feet = tc_feet_of(i);
    if (k.id == KitGadgetId::None) {
        if (!tc_spares_ours(i, k.to, GetTcGadgetSpec(k.id).blast_radius_m, rng)) { // somebody has run in there meanwhile
            army_.grenade_cd[i] = 1.0f + 1.5f * next_f01(rng);
            return;
        }
        const float eye = kTcEyeAt[tc_stance_of(i)];
        GrenadeSpawnReq g;
        g.origin = clamp_spawn_origin_los(collider_, feet + Vec3{ 0.0f, 0.6f * eye, 0.0f }, feet + Vec3{ 0.0f, eye, 0.0f });
        const bool clear = army_.grenades_left[i] > 0u && grenades_.size() < 60u;
        if (!clear || !tc_lob(i, g.origin, k.to, rng, g.vel)) {
            g.vel = k.vel; // the way they meant to throw it, unless they stand in front of something by now
            if (!clear || !collider_.HasLineOfSight(g.origin, g.origin + g.vel * 0.3f)) {
                army_.grenade_cd[i] = 1.0f + 1.5f * next_f01(rng);
                return;
            }
        }
        g.team = army_.team[i];
        g.owner_is_player = false;
        g.owner = i;
        append_grenade(g);
        ++total_ai_grenades_thrown_;
        --army_.grenades_left[i];
        army_.grenade_cd[i] = 14.0f + 10.0f * next_f01(rng);
        return;
    }
    const float yaw = army_.yaw[i];
    const Vec3 fwd{ std::sin(yaw), 0.0f, std::cos(yaw) };
    if (k.id == KitGadgetId::M320Smoke) {
        const Vec3 muzzle = feet + Vec3{ 0.0f, kTcEyeAt[tc_stance_of(i)] - 0.1f, 0.0f };
        if (!tc_line_is_free(i, muzzle, k.to - muzzle)) return; // the round stays in
        tc_fire_smoke(i, k.to);
    } else if (is_bag(k.id)) {
        const float d = std::hypot(k.to.x - feet.x, k.to.z - feet.z);
        tc_put_down(i, k.id, feet + Vec3{ 0.0f, 1.2f, 0.0f }, fwd * clamp_val(d * 1.6f, 0.8f, 5.0f) + Vec3{ 0.0f, 0.8f, 0.0f }, yaw);
        bool heard = false;
        for_people([&](const TcSeat& p) { heard = heard || tc_squad_of(i) == p.my_first_ || distance_sq(feet, p.player_.pos) < 15.0f * 15.0f; });
        if (heard) {
            tc_say(i, k.id == KitGadgetId::MedkitBag ? TcVoice::HereIsMedkit : TcVoice::HereIsAmmo);
        }
    } else if (IsTcLauncher(k.id)) {
        tc_hunter_fires(i, k);
        return;
    } else if (k.id == KitGadgetId::RepairTorch) {
        return; // it stays in their hands
    } else if (k.id == KitGadgetId::TugsSensor || k.id == KitGadgetId::RadioBeacon || k.id == KitGadgetId::Mortar) {
        ShotHit ground;
        if (!tc_ground_ahead(feet, 1.5f, k.yaw, k.id == KitGadgetId::RadioBeacon ? 0.5f : 0.9f, ground)) return;
        tc_put_down(i, k.id, ground.pos + Vec3{ 0.0f, 0.05f, 0.0f }, {}, k.yaw);
    } else {
        tc_put_down(i, k.id, feet + Vec3{ 0.0f, 0.7f, 0.0f } + fwd * 0.4f, Vec3{ 0.0f, -2.0f, 0.0f }, k.yaw);
        if (k.id == KitGadgetId::C4Explosive) tc_say(i, TcVoice::PlacingCharge);
    }
    if (k.slot < 2u && s.gadget_left[k.slot] > 0u) --s.gadget_left[k.slot];
}

void WarSimulation::Impl::tc_work_on(uint32_t i, float dt) {
    TcTask& k = tc_[i].task;
    if (k.t < 0.0f) return;
    if (tc_[i].scene >= 0 || army_.in_vehicle_cabin[i] != 0u) {
        k.t = -1.0f;
        return;
    }
    const float before = k.t;
    k.t += dt;
    if (before < k.out && k.t >= k.out) tc_finish_task(i, TcTask(k));
    if (k.t >= k.over) k.t = -1.0f;
}

// ---------------------------------------------------------------------------------------------------------------------
// Getting up after being helped
// ---------------------------------------------------------------------------------------------------------------------

// How somebody lies there: 1 on their back, 2 on their stomach, 0 there is no telling. `feet` and `yaw`: where TC's
// animation has to be played for it to begin right where the body is.
uint8_t WarSimulation::Impl::tc_lies_how(uint32_t who, TcLying& body, Vec3& feet, float& yaw) const {
    const SharedAntCache* ant = shared_ant_.get();
    if (!ant || !ant->valid || !ant->rises[0].clip || !ant->rises[1].clip) return 0u;
    const assets::TcSkeleton& skel = ant->skel_3p;
    const int32_t hips = ant->bank.hips_bone, head = skel.find_bone("Head"), left = skel.find_bone("LeftArm"), right = skel.find_bone("RightArm");
    if (hips < 0 || head < 0 || left < 0 || right < 0) return 0u;

    const bool me = who == me_;
    const int32_t place = thrown_at(who);
    const ThrownBody* limp = place >= 0 ? &thrown_[static_cast<size_t>(place)] : nullptr;
    if (limp && (limp->waits || !limp->physics.Active())) limp = nullptr;
    const Vec3 at = tc_feet_of(who);
    const float turned = me ? player_.death_yaw : army_.yaw[who];
    if (limp) body.pose = limp->pose;
    else assets::EvaluateSoldierAntPose(ant->bank, skel, me ? player_pose_state(false) : soldier_pose_state(who, time_sec_, false), body.pose);

    const size_t n = std::min(body.pose.size(), skel.parent_indices.size());
    const Mat4 to_world = Mat4::rotation_y(-turned) * Mat4::translation({ -at.x, at.y, at.z });
    body.bones.assign(n, Mat4::identity());
    for (size_t b = 0u; b < n; ++b) {
        const int32_t p = skel.parent_indices[b];
        body.bones[b] = rag::matrix_of(body.pose[b].rotation, body.pose[b].translation) * (p >= 0 && static_cast<size_t>(p) < b ? body.bones[static_cast<size_t>(p)] : to_world);
        for (size_t i = 0u; limp && i < ant->ragdoll.parts.size(); ++i) {
            if (ant->ragdoll.parts[i].bone == static_cast<int32_t>(b)) body.bones[b] = limp->physics.BoneMatrix(i);
        }
    }
    if (static_cast<size_t>(std::max({ hips, head, left, right })) >= n) return 0u;
    const auto point = [&](int32_t b) {
        const Mat4& m = body.bones[static_cast<size_t>(b)];
        return Vec3{ m.m[3][0], m.m[3][1], m.m[3][2] };
    };
    const Vec3 spine = point(head) - point(hips);
    const uint8_t how = cross(spine, point(right) - point(left)).y > 0.0f ? 1u : 2u;
    yaw = std::hypot(spine.x, spine.z) > 0.15f ? std::atan2(-spine.x, spine.z) : turned;
    const Vec3& from = ant->rises[how - 1u].hips;
    const float sy = std::sin(yaw), cy = std::cos(yaw);
    feet = rag::mirror(point(hips)) + Vec3{ cy, 0.0f, -sy } * from.x - Vec3{ sy, 0.0f, cy } * from.z;
    return how;
}

// Lets one of the army begin with it, where they are by now
void WarSimulation::Impl::tc_rise(uint32_t who, uint8_t how, const TcLying& body) {
    TcSoldier& s = tc_[who];
    s.looks.fresh = true;
    s.helped = how;
    s.helped_t = 0.0f;
    s.lay.reset();
    if (how == 0u) return;
    tc_lie_along(who, true, true, 1.0f);

    // The pose of the body as the animation would see it. The ground tilts what comes out (EvaluateSoldierAntPose).
    const SharedAntCache& ant = *shared_ant_;
    const Vec3 up = normalize(Vec3{ s.rise[1], 1.0f, -s.rise[0] });
    const Quat tilt = Quat{ up.z, 0.0f, -up.x, 1.0f + up.y }.normalized();
    const Vec3 at = tc_feet_of(who);
    const Mat4 back = (tilt.to_mat4() * Mat4::rotation_y(-army_.yaw[who]) * Mat4::translation({ -at.x, at.y, at.z })).inverse();
    auto lay = std::make_shared<std::vector<assets::BoneTrs>>(ant.rises[how - 1u].start);
    const size_t n = std::min({ lay->size(), body.bones.size(), ant.skel_3p.parent_indices.size() });
    std::vector<Mat4> bones(n);
    std::vector<uint8_t> theirs(n, 0u); // hips and everything on them but the gun
    for (size_t b = 0u; b < n; ++b) {
        const int32_t p = ant.skel_3p.parent_indices[b], self = static_cast<int32_t>(b);
        const bool on = p >= 0 && p < self;
        const Mat4 parent = on ? bones[static_cast<size_t>(p)] : Mat4::identity();
        theirs[b] = self == ant.bank.hips_bone || (on && theirs[static_cast<size_t>(p)] != 0u && self != ant.bank.wep_root_bone) ? 1u : 0u;
        assets::BoneTrs& t = (*lay)[b];
        if (theirs[b] != 0u) {
            const Mat4 local = body.bones[b] * back * parent.inverse();
            t.rotation = rag::quat_of(local);
            t.translation = { local.m[3][0], local.m[3][1], local.m[3][2] };
        }
        bones[b] = rag::matrix_of(t.rotation, t.translation) * parent;
    }
    s.lay = std::move(lay);
}

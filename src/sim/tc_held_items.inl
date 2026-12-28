// The player's own hands on TC maps: which item they hold, which of its animations runs, and how one item gives way
// to the next. Part of war_simulation.cpp; only fills the render frame, nothing here changes the match.

#include "tc_arm_moves.inl"

struct HeldView {
    HeldItemKey wanted;
    std::shared_ptr<const assets::HeldItem> item;   // what is shown
    bool launcher = false;                          // hands on the launcher under the barrel
    bool from_launcher = false;
    float time = 0.0f;
    float waiting = 0.0f;                           // since an item was asked for that is still being loaded
    float raise = -1.0f;                            // seconds since the item came up without the game's own timer
    float loop = 0.0f, loop_end = -1.0f;            // repair tool: trigger held, trigger let go
    float charge = 0.0f, charge_end = -1.0f;        // defibrillator: charging, shock
    float holds = 0.0f;                             // a grenade whose pin is out
    float fire_timer = 0.0f;
    float shot_age = 1.0e9f;
    bool rapid = false;
    uint32_t shots = 0u;
    float push = 0.0f;
    assets::BipodMoves bipod;
    ArmMoves moves;
    GunMoves own;                                   // instead of all this where nobody has recorded any hands
    OwnView own_view;
    float own_shot_left = 0.0f, own_shot_s = 0.0f;  // of the last shot, for the bolt
    int32_t own_left = 0;                           // rounds in the magazine they have on the gun, or take out of it
    bool own_spent = false;                         // a tube they have fired, and not loaded since
    std::vector<Mat4> own_was;                      // its bones in the last picture: those of the gun, both arms
    uint32_t own_was_of = 0u;
    uint64_t own_tick = 0u;
    bool own_shown = false;
    float own_change = 0.0f, own_change_s = 0.0f; // a server tells only what is left of getting down or up
    assets::HeldPose pose;
    bool ready = false, shown = false;              // the pose is that of this picture; there is one
    bool coming = false;                            // what is shown is on its way out
    bool post = false;                              // the hands are at the mortar
    float post_age = 1.0e9f, post_load = 0.0f;      // since the last shell
    Mat4 look_was = Mat4::identity(), look_from = Mat4::identity(); // where the clips have had the eyes
    float eye_up = 1.0f;                            // s since they began to come up from there
    bool knelt = false;                             // with the mortar in their hands
    float zoom = 0.0f;
    float sprint_was = 0.0f, stood = 0.0f;          // s the gun has been down because of a comrade in front of it
    uint8_t bolt = 0xFFu;                           // CrossbowBolt that lies on the crossbow
    uint64_t moved_tick = 0u;
    std::vector<Mat4> arms_was, item_was;           // bones of the last picture, for the motion vectors
    uint64_t serial_was = 0u;
    size_t arm_was = 2u;
    std::vector<Mat4> scene_was[2];                  // the same in a takedown: arms, item
    Mat4 scene_world = Mat4::identity();
    uint64_t scene_tick = 0u;
    std::vector<std::pair<uint32_t, BotGear>> remote; // kits for soldiers of whom only class and side are known
    // A server's match: TcOwnHands::shots of the last picture, -1 = none, and since when they have jumped and landed
    int32_t told_shots = -1;
    float jump_age = 9.0f, land_age = 9.0f;
    // The same with their own body: it is down, this was the how manieth time, a blast has thrown it; and how fast the eyes went
    bool down = false, flew = false;
    uint8_t deaths = 0u;
    Vec3 eyes{}, going{};
};

// What a soldier of a server's match has in their hands: their class and side are known, not their kit.
HeldItemKey WarSimulation::Impl::remote_item(size_t i, uint32_t fl) const {
    if (!held_view_) held_view_ = std::make_shared<HeldView>();
    auto& remote = held_view_->remote;
    if (remote.size() <= i) remote.resize(i + 1u, { UINT32_MAX, BotGear{} });
    const uint8_t team = (fl & 3u) == 2u ? 2u : 1u;
    const uint32_t kit = std::min<uint32_t>(unpack_soldier_kit(fl), static_cast<uint32_t>(KitId::Count) - 1u), who = kit * 4u + team;
    if (remote[i].first != who) remote[i] = { who, PickBotGear(static_cast<KitId>(kit), team, i * 7919ull + 17u) };
    const KitLoadoutSelection sel = GearSelection(remote[i].second);
    switch (unpack_soldier_held_item(fl)) {
    case 0u: return assets::HeldPrimaryKey(sel, team);
    case 1u: return assets::HeldSidearmKey(sel, team);
    case 2u: {
        const bool own = sel.gadget1 == KitGadgetId::AaMissile || sel.gadget1 == KitGadgetId::Javelin;
        return assets::HeldGadgetKey(own ? sel.gadget1 : KitGadgetId::AtLauncher, team);
    }
    default: return assets::HeldKnifeKey(tc_bots_knife(static_cast<uint32_t>(i)), team);
    }
}

bool WarSimulation::Impl::at_mortar() const {
    return remote_.kind == KitGadgetId::Mortar && player_.tc.watch == TcPlayerState::Watch::Remote;
}

// The player's hands are in the picture, as far as the player goes.
bool WarSimulation::Impl::hands_in_view() const {
    return !player_.menu_bg_mode && !player_.free_cam && !player_.outside.on && player_.tc.goggles < 0.5f && player_.player_alive && player_.in_vehicle_idx < 0 && !player_.swimming && !player_.parachuting &&
           (player_.tc.watch != TcPlayerState::Watch::Remote || at_mortar()) && player_.tc.watch != TcPlayerState::Watch::View;
}

KitGadgetId WarSimulation::Impl::gadget_in_hand(const KitLoadoutSelection& sel) const {
    switch (player_.active_slot) {
    case KitEquipSlot::Gadget1:      return sel.gadget1;
    case KitEquipSlot::Gadget2:      return sel.gadget2;
    case KitEquipSlot::Knife:        return KitGadgetId::Knife;
    case KitEquipSlot::Gadget3:      return sel.gadget3;
    case KitEquipSlot::SpecialTool:  return KitToolGadget(KitSpecialTool(sel.gadget1, sel.gadget2, sel.gadget3, sel.underbarrel));
    case KitEquipSlot::TacticalGear: return KitGadgetId::Binoculars;
    default:                         return KitGadgetId::None;
    }
}

// Moves the hands on by one picture. This comes before the camera, for the clips take the eyes along: the turn and the way
// of the eyes, null when nothing is in the hands.
const Mat4* WarSimulation::Impl::move_hands(float dt_sec) const {
    if (!held_view_) held_view_ = std::make_shared<HeldView>();
    HeldView& v = *held_view_;
    v.ready = v.shown = v.post = v.own_shown = false;
    if (!tc_rules_ || !hands_in_view() || !shared_ant_) return nullptr;
    if (!shared_ant_->skel_1p.valid()) return move_own_gun(dt_sec);
    if (!(has_fp_arms_[0] || has_fp_arms_[1])) return nullptr;
    if (rules_ && tc_of(me_).scene >= 0) return nullptr;
    v.ready = true;
    const KitLoadoutSelection sel = SanitizeKitLoadout(player_.kit, player_.loadout.for_kit(player_.kit));
    v.shown = pose_held_item(dt_sec, sel, gadget_in_hand(sel));
    return v.shown ? &v.pose.look : nullptr;
}

// No recordings: the gun and the eyes go by GunMoves
const Mat4* WarSimulation::Impl::move_own_gun(float dt_sec) const {
    HeldView& v = *held_view_;
    if (rules_ && tc_of(me_).scene >= 0) return nullptr;
    const TcPlayerState& b = player_.tc;
    GunMoves::Body body;
    body.stance = b.stance;
    if (b.stance_left > v.own_change + 0.02f) v.own_change_s = b.stance_left;
    v.own_change = b.stance_left;
    body.change_left = b.stance_left;
    body.change_s = b.stance_total > 0.0f ? b.stance_total : v.own_change_s;
    body.dive_left = b.dive_shows;
    body.dive_s = b.move ? b.move->dive.Duration() : 0.9f;
    body.grounded = player_.grounded;
    body.reloads = player_.reload_timer > 0.0f;
    body.sprints = player_.sprinting && !body.reloads;
    body.aims = clamp_val(player_.ads_blend, 0.0f, 1.0f);
    body.speed = std::sqrt(player_.vel.x * player_.vel.x + player_.vel.z * player_.vel.z);
    body.rises = player_.vel.y;
    body.side = b.stick.x;
    body.yaw = player_.yaw;
    body.pitch = player_.pitch;
    body.step_m = b.step_m;
    body.item = static_cast<uint32_t>(player_.kit) << 8u | static_cast<uint32_t>(player_.active_slot);
    if (sim_tick_ > v.own_tick + 12u) v.own.Reset(); // they were away
    v.own_tick = sim_tick_;
    v.own.Step(body, clamp_val(dt_sec, 0.0f, 0.05f));
    v.own_shown = true;
    return &v.own.eyes();
}

// ... and both hands lie on the gun: the main weapon, the pistol or a launcher. For anything else they have nothing yet
void WarSimulation::Impl::push_own_hands(RenderFrameData& out, size_t arm_idx) const {
    using Act = assets::TcFpActionState;
    HeldView* const v = held_view_.get();
    const size_t kit = static_cast<size_t>(clamp_val(static_cast<int32_t>(player_.kit), 0, 4));
    const bool main = player_.active_slot == KitEquipSlot::Primary ||
        (player_.active_slot == KitEquipSlot::SpecialTool && player_tool() == KitToolKind::LaserSwitch);
    const bool pistol = player_.active_slot == KitEquipSlot::Sidearm;
    const bool tube = !main && !pistol && IsTcLauncher(gadget_in_hand(SanitizeKitLoadout(player_.kit, player_.loadout.for_kit(player_.kit))));
    if (!v || !v->own_shown || !(main || pistol || tube)) return;
    const size_t which = main ? kit : pistol ? assets::kOwnPistol : assets::kOwnLauncher;
    const OwnGunFacts& gun = own_guns_[which];
    if (!gun.there) return;

    OwnView::Body b;
    b.gun = which;
    b.sight = gun.sight;
    b.sight_rear_z = gun.sight_rear_z;
    b.aims = clamp_val(player_.ads_blend, 0.0f, 1.0f);
    b.kick = clamp_val(player_.weapon_recoil, 0.0f, 1.5f);
    b.trigger = saturate(player_.fp_ant_fire_timer / 0.10f);
    const Act act = static_cast<Act>(player_.fp_ant_action);
    if ((act == Act::ReloadFull || act == Act::ReloadEmpty) && player_.fp_ant_action_timer > 0.0f && player_.fp_ant_action_dur > 0.0f)
        b.loads = saturate(1.0f - player_.fp_ant_action_timer / player_.fp_ant_action_dur);
    b.was_empty = act == Act::ReloadEmpty;
    b.time = time_sec_;
    b.moves = v->own.gun();
    // The bolt flies back with every shot, and stays there after the last one
    const uint32_t of = static_cast<uint32_t>(which * 2u + arm_idx) + 1u;
    if (v->own_was_of != of || b.loads > 0.5f) v->own_spent = false;
    if (player_.fp_ant_fire_timer > v->own_shot_left + 1.0e-4f) {
        v->own_shot_s = player_.fp_ant_fire_timer;
        v->own_spent = true;
    }
    v->own_shot_left = player_.fp_ant_fire_timer;
    const float since = v->own_shot_s - player_.fp_ant_fire_timer;
    b.bolt = player_.fp_ant_fire_timer <= 0.0f ? 0.0f : since < 0.018f ? since / 0.018f : 1.0f - saturate((since - 0.024f) / 0.040f);
    // The new magazine counts as soon as it is in, long before the hands are done: the old one keeps what it had
    const int32_t tube_holds = player_.tc.loaded[player_.active_slot == KitEquipSlot::Gadget1 ? 0u : player_.active_slot == KitEquipSlot::Gadget2 ? 1u : 2u];
    const int32_t rounds = main ? player_.ammo[kit] : pistol ? player_.sidearm_ammo : tube_holds < 0 ? (v->own_spent ? 0 : 1) : tube_holds;
    if (b.loads < 0.0f || v->own_was_of != of) v->own_left = rounds;
    b.left = v->own_left;
    b.empty = rounds <= 0;
    v->own_view.Pose(b);
    out.own_muzzle = assets::OwnGunOf(which).muzzle;

    const Mat4& root = v->own_view.gun();
    const Mat4 magazine = v->own_view.magazine() * root;
    std::vector<Mat4> now{ root, magazine, v->own_view.round() * magazine, v->own_view.bolt() * root, v->own_view.rest() * magazine };
    static_assert(assets::kOwnGunBones == 5u);
    now.insert(now.end(), v->own_view.arms().begin(), v->own_view.arms().end());
    if (v->own_was_of != of || v->own_was.size() != now.size()) v->own_was = now;
    v->own_was_of = of;

    const uint32_t first = static_cast<uint32_t>(out.skin_palettes.size()), first_was = static_cast<uint32_t>(out.prev_skin_palettes.size());
    out.skin_palettes.insert(out.skin_palettes.end(), now.begin(), now.end());
    out.prev_skin_palettes.insert(out.prev_skin_palettes.end(), v->own_was.begin(), v->own_was.end());
    SkinnedMeshDraw d{};
    d.is_1p_overlay = true;
    d.cast_rt_shadows = false;
    d.slot = main ? SkinnedMeshSlot::FpWeapon : pistol ? SkinnedMeshSlot::FpSidearm : SkinnedMeshSlot::FpGadget;
    d.mesh_id = main ? static_cast<int32_t>(kit) : pistol ? 0 : static_cast<int32_t>(KitGadgetId::AtLauncher);
    d.weapon_root_cam = root;
    d.has_weapon_root_cam = true;
    d.has_skinning = gun.loose;
    if (gun.loose) {
        d.palette_offset = first;
        d.prev_palette_offset = first_was;
        d.bone_count = static_cast<uint32_t>(assets::kOwnGunBones);
    } else {
        d.world = root;
        d.prev_world = v->own_was[0];
    }
    d.roughness = 0.48f;
    d.metallic = 0.22f;
    d.color_tint = { 1.0f, 1.0f, 1.0f, 0.0f };
    out.skinned_draws.push_back(d);

    SkinnedMeshDraw a{};
    a.is_1p_overlay = true;
    a.cast_rt_shadows = false;
    a.slot = arm_idx == 1u ? SkinnedMeshSlot::FpArmsT2 : SkinnedMeshSlot::FpArmsT1;
    a.mesh_id = 0;
    a.has_skinning = true;
    a.palette_offset = first + static_cast<uint32_t>(assets::kOwnGunBones);
    a.prev_palette_offset = first_was + static_cast<uint32_t>(assets::kOwnGunBones);
    a.bone_count = static_cast<uint32_t>(2u * assets::kOwnArmBones);
    a.roughness = 0.80f;
    a.metallic = 0.0f;
    out.skinned_draws.push_back(a);
    v->own_was = std::move(now);
}

// The flash of their own shot sits on the muzzle, whatever the gun does meanwhile
void WarSimulation::Impl::pin_own_flash(RenderFrameData& f) const {
    if (!held_view_ || length_sq(f.own_muzzle) <= 0.0f || player_.muzzle_flash_timer <= 0.0f) return;
    const Vec3 m = held_view_->own_view.gun().transform_point(f.own_muzzle);
    // Both renderers show the hands through a lens of their own
    const float lens = std::tan(deg_to_rad(f.camera_fov_deg) * 0.5f) / std::tan(deg_to_rad(lerp(58.0f, 48.0f, clamp_val(player_.ads_blend, 0.0f, 1.0f))) * 0.5f);
    const Vec3 at = f.camera_pos + (f.camera_right * m.x + f.camera_up * m.y) * lens + f.camera_fwd * m.z;
    for (ParticleInstance& p : f.particles) {
        if (p.type == static_cast<uint32_t>(ParticleType::MuzzleFlash) && length_sq(p.pos - at) < 0.8f * 0.8f) p.pos = at;
    }
}

bool WarSimulation::Impl::pose_held_item(float dt_sec, const KitLoadoutSelection& sel, KitGadgetId gadget) const {
    using Act = assets::TcFpActionState;
    HeldView& v = *held_view_;
    assets::TcHeldItems& items = assets::SharedHeldItems();
    const uint8_t team = player_.tc.gear_team != 0u ? player_.tc.gear_team : UniformOf(static_cast<uint32_t>(player_.team));
    const float dt = clamp_val(dt_sec, 0.0f, 0.05f);
    const Act act = static_cast<Act>(std::min<uint8_t>(player_.fp_ant_action, static_cast<uint8_t>(Act::BoltAction)));
    const bool acting = act != Act::Idle && player_.fp_ant_action_timer > 0.0f;

    // Which item
    HeldItemKey key;
    bool launcher = false;
    if (at_mortar()) key = assets::HeldGadgetKey(KitGadgetId::Mortar, team);
    else if (acting && act == Act::Throw && gadget == KitGadgetId::None) key = assets::HeldGadgetKey(KitGadgetId::None, team);
    else key = tc_player_item(sel, launcher);
    if (key.kind == HeldItemKey::Kind::None) return false;

    // Changing it. While the new one is being loaded the old one goes down, but never out of sight
    v.time += dt;
    const bool raising = acting && act == Act::Deploy;
    if (key != v.wanted) {
        v.wanted = key;
        v.waiting = 0.0f;
    }
    if (!v.item || v.item->key != key) {
        std::shared_ptr<const assets::HeldItem> next = items.Get(key);
        if (next && !next->ok()) {
            v.item.reset();
            return false;
        }
        if (next) {
            const bool own_raise = !raising || v.waiting > 0.03f;
            v.item = std::move(next);
            v.launcher = launcher;
            v.from_launcher = false;
            v.raise = own_raise && !(acting && act == Act::Throw) ? 0.0f : -1.0f;
            v.shot_age = 1.0e9f;
            v.push = v.loop = v.charge = 0.0f;
            v.loop_end = v.charge_end = -1.0f;
            v.waiting = 0.0f;
            v.bipod.Reset();
        } else {
            v.waiting += dt;
        }
    }
    if (!v.item) return false;
    const bool coming = v.item->key != key;
    if (at_mortar()) {
        // Its tube is only empty when a shell was dropped into it
        v.post_age = remote_.load > v.post_load + 2.5f ? 0.0f : v.post_age + dt;
        v.post_load = remote_.load;
        if (coming || !v.item->clips[0].post) return false;
        v.raise = -1.0f;
        assets::EvaluatePostPose(v.item->clips[0], items.skeleton(), v.post_age, std::asin(clamp_val(player_.tc.watch_dir.y, -1.0f, 1.0f)), v.pose);
        v.coming = false;
        v.zoom = 0.0f;
        return v.post = true;
    }
    v.post_age = 1.0e9f;
    if (!coming && launcher != v.launcher) {
        v.from_launcher = v.launcher;
        v.launcher = launcher;
        if (!raising) v.raise = 0.0f;
    }

    // Shots: the game starts this timer anew with every one
    if (player_.fp_ant_fire_timer > v.fire_timer + 1.0e-4f && !coming) {
        v.rapid = v.shot_age < 0.2f;
        v.shot_age = 0.0f;
        ++v.shots;
        v.raise = -1.0f;
    } else {
        v.shot_age += dt;
    }
    v.fire_timer = player_.fp_ant_fire_timer;
    const auto toward = [dt](float& x, float target, float per_second) {
        x += clamp_val(target - x, -per_second * dt, per_second * dt);
    };
    toward(v.push, v.rapid && v.shot_age < 0.15f ? 1.0f : 0.0f, v.rapid && v.shot_age < 0.15f ? 12.0f : 6.0f);
    if (acting && act == Act::FireLoop) {
        v.loop += dt;
        v.loop_end = 0.0f;
    } else if (v.loop_end >= 0.0f) {
        v.loop = 0.0f;
        v.loop_end += dt;
        if (v.loop_end > 1.1f || acting) v.loop_end = -1.0f;
    }
    if (acting && act == Act::FireCharge) {
        v.charge += dt;
        v.charge_end = 0.0f;
    } else if (v.charge_end >= 0.0f) {
        v.charge = 0.0f;
        v.charge_end += dt;
        if (v.charge_end > 1.0f || acting) v.charge_end = -1.0f;
    }

    // Its pose
    const assets::HeldClips& clips = v.item->clips[v.launcher ? 1 : 0];
    assets::HeldPoseInput in;
    in.time = v.time;
    in.zoom = clamp_val(player_.ads_blend, 0.0f, 1.0f);
    in.sprint = clamp_val(player_.fp_ant_sprint_blend, 0.0f, 1.0f);
    if (!player_.sprinting && in.sprint > 0.0f && in.sprint >= v.sprint_was) v.stood += dt; // down, but their arms do not swing
    v.sprint_was = in.sprint;
    in.stood = v.stood;
    in.push = v.push;
    in.shot_age = v.shot_age;
    in.shot_number = v.shots;
    in.from_launcher = v.from_launcher;
    if (v.raise >= 0.0f) {
        const float len = clips.deploy ? std::min(0.55f, assets::ClipSeconds(*clips.deploy)) : 0.0f;
        if (v.raise >= len || (acting && !raising)) v.raise = -1.0f;
        else if (raising && player_.fp_ant_action_timer > len - v.raise) v.raise = -1.0f; // the game's own timer takes over
    }
    // Bolt and pump: the gun's own numbers say when the hand works it after a shot, whatever timer the game runs for it
    float bolt_time = 0.0f, bolt_at = 0.0f;
    if (v.item->key.kind == HeldItemKey::Kind::Primary && !v.launcher) {
        const auto& spec = assets::TcGun(static_cast<PrimaryWeaponId>(v.item->key.id)).spec;
        if ((spec.handling.fire_modes & 24u) != 0u) bolt_time = spec.handling.bolt_time_s;
        bolt_at = v.shot_age - spec.handling.bolt_delay_s;
    }
    if (coming) {
        in.action = Act::Undeploy;
        in.action_time = std::min(v.waiting, clips.undeploy ? 0.6f * assets::ClipSeconds(*clips.undeploy) : 0.0f);
        in.zoom *= clamp_val(1.0f - v.waiting * 8.0f, 0.0f, 1.0f);
    } else if (v.raise >= 0.0f) {
        in.action = Act::Deploy;
        in.action_time = v.raise;
        in.action_dur = 0.55f;
        v.raise += dt;
    } else if (bolt_time > 0.05f && (!acting || act == Act::BoltAction)) {
        if (bolt_at >= 0.0f && bolt_at < bolt_time) {
            in.action = Act::BoltAction;
            in.action_time = bolt_at;
            in.action_dur = bolt_time;
        }
    } else if (acting && act == Act::FireLoop) {
        in.action = act;
        in.action_time = v.loop;
    } else if (acting && act == Act::FireCharge) {
        in.action = act;
        in.action_time = v.charge;
    } else if (acting) {
        in.action = act;
        in.action_time = std::max(0.0f, player_.fp_ant_action_dur - player_.fp_ant_action_timer);
        in.action_dur = player_.fp_ant_action_dur;
        if (act == Act::Throw && v.item->key == assets::HeldGadgetKey(KitGadgetId::None, team)) {
            in.pull_s = GetTcGadgetSpec(KitGadgetId::None).pull_s;
            in.holds = v.holds = player_.tc.holds ? v.holds + dt : in.action_time < 0.5f * in.pull_s ? 0.0f : v.holds;
        }
    } else if (v.loop_end >= 0.0f || v.charge_end >= 0.0f) {
        in.action = v.loop_end >= 0.0f ? Act::FireLoop : Act::FireCharge;
        in.ending = true;
        in.action_time = v.loop_end >= 0.0f ? v.loop_end : v.charge_end;
    }
    if (act != Act::Deploy && v.raise < 0.0f) v.from_launcher = false;
    // The hand takes one bolt off the crossbow before it comes back with the other
    const bool bow = v.item->key.kind == HeldItemKey::Kind::Gadget && IsCrossbow(static_cast<KitGadgetId>(v.item->key.id));
    if (!bow) v.bolt = 0xFFu;
    else if (v.bolt == 0xFFu || in.action != Act::BoltAction || in.action_time > 0.5f) v.bolt = player_.tc.BoltOn(sel);

    // What the body does shows in arms and eyes
    const TcPlayerState& b = player_.tc;
    assets::BipodMoves::Now rest;
    rest.rests = (b.rested_s > 0.0f || b.resting) && !coming && !v.launcher && v.item->key.kind == HeldItemKey::Kind::Primary;
    rest.aims = player_.ads_active;
    rest.busy = coming || v.raise >= 0.0f || (acting && act != Act::BoltAction) || player_.reload_timer > 0.0f;
    rest.moves = std::abs(b.stick.x) + std::abs(b.stick.y) > 0.05f;
    rest.zoom = in.zoom;
    if (v.item->key.kind == HeldItemKey::Kind::Primary) {
        rest.settle_s = assets::TcGun(static_cast<PrimaryWeaponId>(v.item->key.id)).spec.handling.bipod_s[player_.prone ? 1 : 0];
    }
    v.bipod.Step(clips, rest, dt);
    v.bipod.Into(in);
    if (b.move) {
        ArmMoves::Body body;
        body.stance = b.stance;
        body.settled = b.stance_left <= 0.0f;
        body.aims = player_.ads_active;
        body.reloads = player_.reload_timer > 0.0f;
        body.shoots = v.shot_age < 0.2f || (acting && act == Act::FireLoop);
        body.sprints = player_.sprinting && !body.reloads;
        body.holds_breath = b.drift.held;
        body.rests = b.resting;
        body.zoom = in.zoom;
        body.speed = std::sqrt(player_.vel.x * player_.vel.x + player_.vel.z * player_.vel.z);
        body.stick = b.stick;
        body.yaw = player_.yaw;
        body.pitch = player_.pitch;
        body.since_jump = b.since_jump;
        body.since_land = b.since_land;
        body.climbs = !b.vault ? ArmMoves::kNone : b.vault == &b.move->over_low ? assets::TcMove::OverLow : b.vault == &b.move->up_high ? assets::TcMove::UpHigh : assets::TcMove::OverHigh;
        body.dives = b.dive_shows > 0.0f;
        if (sim_tick_ > v.moved_tick + 12u) v.moves.fresh = true; // they were away
        v.moved_tick = sim_tick_;
        v.moves.Step(body, clips, dt);
        v.moves.Into(in, clips, in.zoom, body.rests);
    }
    assets::EvaluateHeldItem(*v.item, items, in, v.launcher, v.pose);
    // Setting up the mortar ends on the knees. TC leaves the player at it, here they get up
    constexpr float kUp = 0.35f;
    if (v.knelt && v.eye_up >= kUp && v.look_was.m[3][1] < -0.3f && v.pose.look.m[3][1] > v.look_was.m[3][1] + 2.0f * dt) {
        v.look_from = v.look_was;
        v.eye_up = 0.0f;
    }
    v.knelt = clips.post != nullptr;
    v.look_was = v.pose.look;
    if (v.eye_up < kUp) {
        v.eye_up += dt;
        const float up = smoothstep(0.0f, kUp, v.eye_up);
        for (int r = 0; r < 4; ++r) for (int c = 0; c < 4; ++c) v.pose.look.m[r][c] = lerp(v.look_from.m[r][c], v.pose.look.m[r][c], up); // a few degrees
    }
    v.coming = coming;
    v.zoom = in.zoom;
    return true;
}

bool WarSimulation::Impl::populate_held_item(RenderFrameData& out, float dt_sec, const KitLoadoutSelection& sel, size_t arm_idx) const {
    if (!held_view_) held_view_ = std::make_shared<HeldView>();
    HeldView& v = *held_view_;
    if (!v.ready) v.shown = pose_held_item(dt_sec, sel, gadget_in_hand(sel));
    v.ready = false;
    if (!v.shown) return false;
    const assets::TcHeldItems& items = assets::SharedHeldItems();
    const uint8_t team = player_.tc.gear_team != 0u ? player_.tc.gear_team : UniformOf(static_cast<uint32_t>(player_.team));
    const bool coming = v.coming;
    const float zoom = v.zoom;
    const HeldModel& model = *v.item->model;
    // The gun has a field of view of its own: the world gets 55 degrees and a few less through a red dot, the gun 15 to 20
    const TcSightView& sight = v.item->key.kind == HeldItemKey::Kind::Primary ? SightViewFor(sel, player_.kit, team)
                              : v.item->key.kind == HeldItemKey::Kind::Sidearm ? SightViewFor(sel, player_.kit, team, true)
                              : GadgetSightView(static_cast<KitGadgetId>(v.item->key.id), team);
    const float aimed_fov = sight.gun_fov_deg > 0.0f ? sight.gun_fov_deg : sight.fov_deg > 0.0f ? sight.fov_deg : 40.0f;
    out.held_model = v.item->model;
    out.held_fov_deg = v.post ? player_.tc.watch_fov : lerp(TcHandsLens(player_.more_view), aimed_fov, zoom); // at the mortar it has to fit the world
    if (model.anchors.valid) out.tactical_beam.laser_emitter_offset = model.anchors.laser_emitter_weapon_pos();

    std::vector<Mat4> pal;
    // Thrown or put down: the hands are empty. Of the C4 only the charge goes, the trigger stays
    const bool away = player_.tc.gone && !v.post && v.item->key.kind == HeldItemKey::Kind::Gadget && !coming;
    const bool charge_only = away && v.item->key.id == static_cast<uint8_t>(KitGadgetId::C4Explosive);
    constexpr size_t kChargeBone = 7u;
    // A shot takes the bolt off the crossbow; the hand brings the next one
    const size_t place = player_.active_slot == KitEquipSlot::Gadget1 ? 0u : player_.active_slot == KitEquipSlot::Gadget2 ? 1u : 2u;
    const bool shot_off = player_.tc.loaded[place] == 0 && player_.reload_timer <= 0.0f;
    const auto push = [&](SkinnedMeshSlot mesh_slot, std::initializer_list<int32_t> meshes, const std::vector<Mat4>& ibp, const std::vector<uint32_t>& bmap,
                          std::vector<Mat4>& was, bool same, float rough, float metal) {
        assets::BuildSkinningPalette(shared_ant_->skel_1p, v.pose.trs, ibp, bmap, pal);
        for (Mat4& m : pal) m = m * v.pose.inv_camera;
        if (away && mesh_slot == SkinnedMeshSlot::HeldItem) {
            for (size_t b = 0u; b < pal.size(); ++b) if (!charge_only || b == kChargeBone) pal[b] = Mat4::scale(0.0f);
        }
        if (v.bolt < kCrossbowBolts && mesh_slot == SkinnedMeshSlot::HeldItem) {
            for (size_t k = 0u; k < assets::kBoltBones.size(); ++k) if ((k != v.bolt || shot_off) && assets::kBoltBones[k] < pal.size()) pal[assets::kBoltBones[k]] = Mat4::scale(0.0f);
        }
        if (!same || was.size() != pal.size()) was = pal;
        SkinnedMeshDraw d{};
        d.slot = mesh_slot;
        d.palette_offset = static_cast<uint32_t>(out.skin_palettes.size());
        d.prev_palette_offset = static_cast<uint32_t>(out.prev_skin_palettes.size());
        out.skin_palettes.insert(out.skin_palettes.end(), pal.begin(), pal.end());
        out.prev_skin_palettes.insert(out.prev_skin_palettes.end(), was.begin(), was.end());
        was = pal;
        d.bone_count = static_cast<uint32_t>(pal.size());
        d.has_skinning = true;
        d.is_1p_overlay = true;
        d.cast_rt_shadows = false;
        d.roughness = rough;
        d.metallic = metal;
        d.clip_name = v.pose.clip;
        if (mesh_slot == SkinnedMeshSlot::HeldItem) {
            d.weapon_root_cam = v.pose.wep_root;
            d.has_weapon_root_cam = true;
        }
        for (const int32_t m : meshes) {
            d.mesh_id = m;
            out.skinned_draws.push_back(d);
        }
    };
    push(arm_idx == 1u ? SkinnedMeshSlot::FpArmsT2 : SkinnedMeshSlot::FpArmsT1, { 0 }, fp_arms_ibp_[arm_idx], fp_arms_bmap_[arm_idx],
         v.arms_was, v.arm_was == arm_idx, 0.72f, 0.05f);
    // The glass of an infrared sight lights up on the last stretch
    const float viewer = model.glass_radius > 0.0f ? saturate((zoom - 0.85f) / 0.13f) : 0.0f;
    const bool aimed = viewer > 0.0f || v.post || zoom >= v.item->hold.zoom_mesh_from - 0.02f;
    push(SkinnedMeshSlot::HeldItem, { HeldModel::Always, aimed ? HeldModel::Aimed : HeldModel::Hip }, model.inv_bind_poses, model.bone_map,
         v.item_was, v.serial_was == model.serial, 0.62f, 0.75f);
    if (viewer > 0.0f && model.sight_bone < pal.size()) {
        const Vec3 g = pal[model.sight_bone].transform_point(model.glass);
        const float k = 1.0f / (std::max(g.z, 0.01f) * std::tan(deg_to_rad(out.held_fov_deg) * 0.5f));
        out.sight_glass = { g.x * k, g.y * k, model.glass_radius * k, viewer };
        out.flir_mode = 3u;
        out.sensor_colors = items.infrared_colors();
    }
    if (aimed && model.has_screen && model.screen_bone < pal.size()) {
        const float k = 1.0f / std::tan(deg_to_rad(out.held_fov_deg) * 0.5f);
        const Mat4 at = ConjugateMirrorX(pal[model.screen_bone]); // as the renderers show it
        out.has_held_screen = true;
        for (size_t i = 0u; i < model.screen.size(); ++i) {
            const Vec3 p = at.transform_point(model.screen[i]);
            out.held_screen[i] = { p.x * k / std::max(p.z, 0.01f), p.y * k / std::max(p.z, 0.01f) };
        }
    }
    v.serial_was = model.serial;
    v.arm_was = arm_idx;
    return true;
}

// What everybody in the picture carries: the thing in their hands with its attachments, as pieces of the level's CarriedSet
void WarSimulation::Impl::populate_carried(RenderFrameData& out, const std::vector<uint32_t>* army) const {
    out.carried.clear();
    out.coats.clear();
    out.gun_lights.clear();
    out.dropped.clear();
    const CarriedSet* set = carried_set_.get();
    if (!set) return;
    if (!held_view_) held_view_ = std::make_shared<HeldView>();
    const auto item = [&](uint32_t who, const HeldItemKey& k) {
        const size_t gun = out.carried.size();
        set->ForPieces(k, [&](const CarriedSet::Piece& p) { out.carried.push_back({ who, p.mesh, p.place }); });
        // Nobody sees the pattern before it has been loaded
        const HeldItemKey paint = assets::HeldCoatKey(k);
        if (const auto coat = assets::SharedHeldItems().Get(paint); coat && coat->model && out.carried.size() > gun) {
            out.coats.push_back(coat->model);
            out.carried[gun].coat = static_cast<uint16_t>(out.coats.size());
        }
        set->ForLights(k, [&](const CarriedSet::Light& l) { add_gun_light(out, who, l); });
    };
    const uint32_t n = static_cast<uint32_t>(out.soldiers.size());
    out.carried.reserve(static_cast<size_t>(n) * 4u);
    for (uint32_t i = 0u; i < n; ++i) {
        if (!army) {
            item(i, remote_item(i < out.soldier_ids.size() ? out.soldier_ids[i] : i, out.soldiers[i].team_and_flags));
        } else if (const TcLooks& l = tc_[(*army)[i]].looks; !l.gone && l.at_post < 0.5f) {
            item(i, l.item);
        }
    }
    // The player's own body, seen when they lie on the ground, hang from the parachute or are looked at from outside
    item(UINT32_MAX, player_.outside.on && rules_ ? tc_of(me_).looks.item : held_view_->wanted);
    // The guns of the fallen
    for (const TcKit& k : tc_kits_) {
        if (distance_sq(k.gun.pos, out.camera_pos) > 120.0f * 120.0f) continue;
        const uint32_t n_gun = static_cast<uint32_t>(out.dropped.size());
        out.dropped.push_back({ k.id, DebrisSystem::World(k.gun, clamp_val(3.0f * k.left_s, 0.02f, 1.0f)) });
        item(CarriedMeshInstance::kDropped | n_gun, k.looks);
    }
}

// ---- In a server's match -------------------------------------------------------------------------------------------------

// What the player's own program has to know to show their hands. The next function reads it.
void WarSimulation::Impl::tc_tell_hands(RenderFrameData& f) const {
    const PlayerState& p = player_;
    const TcPlayerState& b = p.tc;
    const TcSoldier& me = tc_of(me_);
    TcOwnHands& h = f.own_hands;
    h = TcOwnHands{};
    const bool here = !p.menu_bg_mode && !p.free_cam;
    h.kit = p.kit;
    h.wears = b.wears;
    h.sel = SanitizeKitLoadout(p.kit, p.loadout.for_kit(p.kit));
    h.sel.soldier_camo = static_cast<SoldierCamoId>(p.soldier_camo);
    h.sel.bolt = b.BoltOn(h.sel);
    h.team = UniformOf(static_cast<uint32_t>(p.team));
    h.gear_team = b.gear_team;
    h.uniform = me.uniform;
    h.alive = p.player_alive;
    h.arms = hands_in_view();
    h.post = h.arms && at_mortar();
    h.body = here && (!p.player_alive || (b.watch == TcPlayerState::Watch::Remote && b.watch_self));
    h.scene = here ? me.act : uint8_t{ 0u };
    h.in_scene = me.scene >= 0;
    h.scene_s = me.act_t;
    h.scene_out = me.act_out;
    h.lamp = f.tc_lamp_on;
    h.eyes_done = shared_ant_ && shared_ant_->skel_1p.valid() && (has_fp_arms_[0] || has_fp_arms_[1]);

    h.slot = p.active_slot;
    h.gone = b.gone;
    h.act = p.fp_ant_action;
    h.act_left = p.fp_ant_action_timer;
    h.act_s = p.fp_ant_action_dur;
    if (p.fp_ant_fire_timer > told_shot_ + 1.0e-4f) ++told_shots_;
    told_shot_ = p.fp_ant_fire_timer;
    h.shots = told_shots_;
    h.shot_left = p.fp_ant_fire_timer;
    h.flash_left = p.muzzle_flash_timer;
    h.sprint01 = p.fp_ant_sprint_blend;
    h.aim01 = p.ads_blend;
    h.aims = p.ads_active;
    h.sprints = p.sprinting;
    h.reloads = p.reload_timer > 0.0f;
    h.rests = b.resting;
    h.pin_out = b.holds;
    h.could_rest = b.rested_s > 0.0f;
    h.holds_breath = b.drift.held;
    h.stance = b.stance;
    h.stance_left = b.stance_left;
    if (b.vault && b.move) h.climbs = b.vault == &b.move->over_low ? 1u : b.vault == &b.move->up_high ? 3u : 2u;
    h.dive_s = b.dive_shows;
    h.since_jump = b.since_jump;
    h.since_land = b.since_land;
    h.stick = b.stick;
    h.speed = std::sqrt(p.vel.x * p.vel.x + p.vel.z * p.vel.z);
    h.yaw = p.yaw;
    h.pitch = p.pitch;
    if (h.post) {
        h.post_pitch = std::asin(clamp_val(b.watch_dir.y, -1.0f, 1.0f));
        h.post_fov = b.watch_fov;
        h.post_load = remote_.load;
    }

    h.at = h.body && h.scene == 0u ? f.player_downed_pos : tc_feet_of(me_);
    h.turned = p.player_alive ? p.yaw : p.death_yaw;
    h.down_s = p.death_fall_timer;
    h.fall = me.fall;
    h.fell = p.death_dir_mode;
    h.deaths = static_cast<uint8_t>(p.deaths % 3u);
    h.lay = p.death_was_prone;
    h.side_neg = p.death_side_neg;
    h.dropped = me.dropped;
    h.rise = { me.rise[0], me.rise[1] };
    h.let_go = me.fall != 0u ? me.let_go : 0.0f;
    if (const int32_t place = thrown_at(me_); p.death_thrown && place >= 0) {
        const ThrownBody& body = thrown_[static_cast<size_t>(place)];
        h.flung = !body.waits && !body.slumped;
        h.flung_to = body.heading;
    }
}

// What clips do to the eyes, on top of a view that knows nothing of them: `look` as compute_camera_matrices has it, and the
// eyes of whoever is in a takedown.
void WarSimulation::Impl::tc_move_eyes(RenderFrameData& f, const Mat4* look) {
    tc_show_scene();
    const TcPlayerState& b = player_.tc;
    if (!look && b.scene_view <= 0.0f) return;
    Vec3 pos = f.camera_pos, fwd = f.camera_fwd, up = f.camera_up;
    float fov = f.camera_fov_deg;
    if (look) {
        const float yaw = std::atan2(fwd.x, fwd.z);
        const Vec3 ahead = { std::sin(yaw), 0.0f, std::cos(yaw) }, side = { std::cos(yaw), 0.0f, -std::sin(yaw) };
        const auto to_world = [&](const Vec3& v) { return side * v.x + Vec3{ 0.0f, v.y, 0.0f } + ahead * v.z; };
        const auto turned = [&](const Vec3& v) { return to_world(look->transform_dir({ dot(v, side), v.y, dot(v, ahead) })); };
        pos += to_world(look->translation_part());
        fwd = normalize(turned(fwd), fwd);
        up = normalize(turned(up), up);
    }
    if (b.scene_view > 0.0f) {
        fwd = normalize(lerp(fwd, b.scene_dir, b.scene_view), b.scene_dir);
        up = normalize(lerp(up, b.scene_up, b.scene_view), b.scene_up);
        pos = lerp(pos, b.scene_eye, b.scene_view);
        fov = lerp(fov, kTcFovDeg + player_.more_view, b.scene_view);
        f.near_plane = 0.05f;
    }
    f.camera_right = normalize(cross(up, fwd), f.camera_right);
    f.camera_up = cross(fwd, f.camera_right);
    f.camera_fwd = fwd;
    f.camera_pos = pos;
    f.camera_fov_deg = fov;
    const float aspect = f.camera_proj.m[0][0] > 1.0e-4f ? f.camera_proj.m[1][1] / f.camera_proj.m[0][0] : 16.0f / 9.0f;
    f.camera_view = Mat4::look_at_lh(pos, pos + fwd * 10.0f, f.camera_up);
    f.camera_proj = Mat4::perspective_lh(deg_to_rad(fov), aspect, f.near_plane, f.far_plane);
    f.camera_view_proj = f.camera_view * f.camera_proj;
}

// Where players of a server's match see their own body, physics has it here once more, as it has those of the others
// (tc_followed.inl). The server tells how it went down and where it lies.
void WarSimulation::Impl::tc_own_body_falls(const TcOwnHands& h, const Vec3& eyes, float dt) {
    HeldView& v = *held_view_;
    if (!h.body || h.alive || h.scene != 0u) {
        if (std::exchange(v.down, false)) release_thrown_body(ThrownBody::kPlayer);
        if (dt > 1.0e-4f) {
            const Vec3 pace = (eyes - v.eyes) * (1.0f / dt);
            v.going = h.arms && dot(pace, pace) < 12.0f * 12.0f ? lerp(v.going, Vec3{ pace.x, 0.0f, pace.z }, 0.3f) : Vec3{};
        }
        v.eyes = eyes;
        return;
    }
    if (!has_ragdolls()) return;
    TcSoldier& me = tc_of(me_);
    constexpr float kJustNow = 0.5f; // s
    if (!v.down || v.deaths != h.deaths) {
        v.down = true;
        v.flew = false;
        v.deaths = h.deaths;
        release_thrown_body(ThrownBody::kPlayer);
        if (ThrownBody* const body = me.fall != 0u ? take_body(ThrownBody::kPlayer) : nullptr) {
            body->before = player_pose_state(true);
            body->before.hit_reaction_timer = 0.0f;
            body->before.lay = nullptr;
            body->waits = true;
            body->fall = &shared_ant_->falls[me.fall - 1u];
            // The run goes on for a moment, see tc_falls.inl
            if (h.let_go > 0.0f) {
                const Vec3 first = tc_way(*body->fall, 0.12f, nullptr) * (1.0f / 0.12f);
                v.going -= Vec3{ std::cos(h.turned), 0.0f, -std::sin(h.turned) } * first.x + Vec3{ std::sin(h.turned), 0.0f, std::cos(h.turned) } * first.z;
            }
            const float fast = std::hypot(v.going.x, v.going.z);
            if (fast > 4.5f) v.going *= 4.5f / fast;
        }
    }
    if (h.flung && !std::exchange(v.flew, true) && h.down_s < kJustNow) {
        if (ThrownBody* const body = take_body(ThrownBody::kPlayer)) {
            const Vec3 away{ std::sin(h.flung_to), 0.0f, std::cos(h.flung_to) };
            uint64_t rng = 0x9E3779B97F4A7C15ull ^ static_cast<uint64_t>(std::fabs(h.at.x * 64.0f) + 1.0f);
            using From = SharedAntCache::ThrownDeath::From;
            lay_out_body(*body, player_pose_state(true), h.at, h.turned, true);
            fling_body(*body, h.lay ? From::Prone : (dot(v.going, v.going) > 4.0f ? From::Moving : From::Standing), v.going, away, h.turned, 0.95f,
                       h.at - away * 1.5f, rng);
        }
    }
    if (thrown_.empty() || thrown_[0].who != ThrownBody::kPlayer) return;
    ThrownBody& body = thrown_[0];
    me.drift = v.going;
    v.going *= std::exp(-dt / 0.18f);
    if (body.waits) {
        if (h.down_s < h.let_go) return;
        slump_body(body);
        if (h.down_s > h.let_go + kJustNow) tc_let_lie(body, h.at, h.down_s - h.let_go);
    }
    advance_thrown_body(body, clamp_val(dt, 0.0f, 0.1f), thrown_scratch_[0]);
    player_.death_thrown = body.physics.Active();
    if (!body.physics.Active() || body.physics.Asleep()) return;
    const Vec3 off = rag::mirror(h.at) - body.physics.At(0).pos;
    body.physics.Shift(Vec3{ off.x, 0.0f, off.z } * (1.0f - std::exp(-(body.physics.Age() < 1.5f ? 4.0f : 1.5f) * dt)));
}

// For one picture the player of this program is the one the server tells of. Afterwards everything is as it was: here
// nobody plays.
void WarSimulation::Impl::tc_show_own_hands(RenderFrameData& f, float dt) {
    if (!rules_) return;
    TcOwnHands h = f.own_hands;
    if (f.outside.on) h.arms = false; // their body stands among the others
    f.skinned_draws.clear();
    f.held_model.reset();
    f.flir_mode = 0u;
    f.sight_glass = {};
    f.has_held_screen = false;
    f.player_uniform = h.uniform;
    f.player_downed_3p = false;
    f.player_downed_palette_count = 0u;
    f.player_downed_variant = -1;
    f.player_downed_has_weapon = false;
    f.player_ads_muzzle_light = false;
    f.tc_lamp_on = h.lamp && !f.outside.on;
    for (size_t k = 0u; f.outside.on && k < f.soldier_weapon_transforms.size() && k < f.soldiers.size(); ++k) {
        if (!f.IsOwnSoldier(k)) continue;
        f.player_downed_weapon = f.soldier_weapon_transforms[k];
        f.player_downed_has_weapon = f.player_downed_weapon.m[3][3] > 0.5f;
        f.player_ads_muzzle_light = h.flash_left > 0.001f;
        f.player_ads_muzzle_light_pos = f.outside.eye + f.outside.dir * 1.6f;
    }
    if (!held_view_) held_view_ = std::make_shared<HeldView>();
    HeldView& v = *held_view_;
    if (!h.arms) {
        v.moves.fresh = true;
        v.told_shots = -1;
        v.jump_age = v.land_age = 9.0f;
    }
    if (!h.arms && !h.body && h.scene == 0u) {
        if (std::exchange(v.down, false)) release_thrown_body(ThrownBody::kPlayer);
        return;
    }

    TcSoldier& me = tc_of(me_);
    const PlayerState player_was = player_;
    const TcSoldier me_was = me;
    const TcRemote remote_was = remote_;
    const float time_was = time_sec_;
    time_sec_ = f.time_sec;

    PlayerState& p = player_;
    TcPlayerState& b = p.tc;
    p.menu_bg_mode = p.free_cam = p.swimming = p.parachuting = p.death_thrown = false;
    p.in_vehicle_idx = -1;
    p.grounded = true;
    p.player_alive = h.alive;
    p.kit = h.kit;
    p.loadout.SetTcRules(true);
    p.loadout.for_kit(h.kit) = h.sel;
    p.loadout.for_kit(h.kit).tc_rules = true;
    p.soldier_camo = static_cast<uint8_t>(h.sel.soldier_camo);
    p.team = h.team;
    p.active_slot = h.slot;
    if (h.slot == KitEquipSlot::Primary) p.ammo[clamp_val(static_cast<int32_t>(h.kit), 0, 4)] = f.hud.ammo; // as on their screen
    if (h.slot == KitEquipSlot::Sidearm) p.sidearm_ammo = f.hud.ammo;
    p.fp_ant_action = h.act;
    p.fp_ant_action_timer = h.act_left;
    p.fp_ant_action_dur = h.act_s;
    p.fp_ant_anim_time = f.time_sec;
    p.fp_ant_reload_empty = h.act == static_cast<uint8_t>(assets::TcFpActionState::ReloadEmpty);
    // A shot is told by its number, for the time that is left of it may come a little late
    if (h.arms && v.told_shots != h.shots) {
        if (v.told_shots >= 0) v.fire_timer = 0.0f;
        p.fp_ant_fire_timer = v.told_shots >= 0 ? std::max(h.shot_left, 0.01f) : 0.0f;
        v.told_shots = h.shots;
    } else {
        p.fp_ant_fire_timer = std::min(h.shot_left, v.fire_timer);
    }
    p.fp_ant_sprint_blend = h.sprint01;
    p.ads_blend = h.aim01;
    p.weapon_recoil = f.hud.weapon_recoil;
    p.ads_active = h.aims;
    p.sprinting = h.sprints;
    p.reload_timer = h.reloads ? 1.0f : 0.0f;
    p.prone = h.stance == 2u;
    p.crouched = h.stance == 1u;
    p.pos = p.death_pos = h.at;
    p.vel = Vec3{ std::sin(h.yaw), 0.0f, std::cos(h.yaw) } * h.speed;
    p.yaw = h.scene != 0u || h.body ? h.turned : h.yaw;
    p.pitch = h.pitch;
    p.death_yaw = h.turned;
    p.death_fall_timer = h.down_s;
    p.death_dir_mode = h.fell;
    p.death_was_prone = h.lay;
    p.death_side_neg = h.side_neg;
    p.deaths = h.deaths;

    b.move = &rules_->movement;
    b.gear_team = h.gear_team;
    b.wears = h.wears;
    b.gone = h.gone;
    b.resting = h.rests;
    b.holds = h.pin_out;
    b.rested_s = h.could_rest ? 1.0f : 0.0f;
    b.drift.held = h.holds_breath;
    b.stance = h.stance;
    b.stance_left = h.stance_left;
    b.vault = h.climbs == 0u ? nullptr : h.climbs == 1u ? &b.move->over_low : h.climbs == 3u ? &b.move->up_high : &b.move->over_high;
    b.dive_shows = h.dive_s;
    // These ages must not go back a little when a state is taken over, or it would be another jump
    const auto age = [dt](float& mine, float told) {
        mine += dt;
        if (told < std::min(4.0f, mine) - 0.1f) mine = told;
        return mine;
    };
    b.since_jump = age(v.jump_age, h.since_jump);
    b.since_land = age(v.land_age, h.since_land);
    b.stick = h.stick;
    b.watch = h.post ? TcPlayerState::Watch::Remote : h.arms || h.scene != 0u ? TcPlayerState::Watch::None : TcPlayerState::Watch::View;
    b.watch_dir = { 0.0f, std::sin(h.post_pitch), std::cos(h.post_pitch) };
    b.watch_fov = h.post_fov;
    remote_ = TcRemote{};
    remote_.kind = h.post ? KitGadgetId::Mortar : KitGadgetId::None;
    remote_.load = h.post_load;

    me.uniform = h.uniform;
    me.act = h.scene;
    me.act_t = h.scene_s;
    me.act_out = h.scene_out;
    me.scene = h.in_scene ? int16_t{ 0 } : int16_t{ -1 };
    me.helped = 0u;
    me.lay.reset();
    me.fall = shared_ant_ && h.fall <= shared_ant_->falls.size() ? h.fall : uint8_t{ 0u };
    me.dropped = h.dropped;
    me.rise[0] = h.rise.x;
    me.rise[1] = h.rise.y;
    me.looks = TcLooks{};
    bool launcher = false;
    me.looks.item = tc_player_item(SanitizeKitLoadout(p.kit, p.loadout.for_kit(p.kit)), launcher);
    const size_t said = frame_audio_.size();
    tc_own_body_falls(h, f.camera_pos, dt);
    frame_audio_.resize(said); // the server says what is to be heard

    if (h.arms || h.scene != 0u) {
        const Mat4* const look = move_hands(dt);
        if (!h.eyes_done) tc_move_eyes(f, look);
        populate_fp_overlay_skinning(f, dt);
        pin_own_flash(f);
    }
    f.player_ads_muzzle_light = h.arms && h.flash_left > 0.001f;
    if (f.player_ads_muzzle_light) f.player_ads_muzzle_light_pos = f.camera_pos + f.camera_fwd * 2.4f - f.camera_up * 0.12f;
    if (h.body) {
        f.player_downed_3p = true;
        f.player_downed_pos = h.at;
        f.player_downed_yaw = h.turned;
        f.player_downed_fall_prog = saturate(h.down_s / 0.65f);
        f.player_downed_team = h.uniform != 0u ? h.uniform : h.team;
        f.player_downed_kit = static_cast<uint8_t>(h.gear_team != 0u ? h.wears : h.kit);
        f.player_downed_camo = p.soldier_camo;
        f.player_downed_death_mode = h.fell;
        f.player_downed_was_prone = h.lay;
        f.player_downed_side_neg = h.side_neg;
        f.player_downed_ragdoll_pitch = f.player_downed_ragdoll_roll = 0.0f;
        populate_downed_player(f);
    }

    time_sec_ = time_was;
    remote_ = remote_was;
    me = me_was;
    player_ = player_was;
}

// TC's takedown with the knife: whoever gets close to an enemy from behind or from the side grabs them. Both then play a
// scene of TC's own animations. The stab comes a second in; whoever stops the attacker before that saves the victim.
// Afterwards the attacker walks away with the dog tags. Part of war_simulation.cpp.

namespace {

constexpr float kActIn = 0.15f;         // s to blend into the scene ...
constexpr float kActGlide = 0.2f;       // ... and for the attacker to get to where it begins
constexpr float kLastLook = 0.4f;       // s from the eyes of the dead to the camera over their body
constexpr float kActRoom = 0.3f;        // m, radius of a body
constexpr float kActFloors = 0.7f;      // m the two may stand apart in height: a few steps of a staircase

float smooth(float t) { return t * t * (3.0f - 2.0f * t); }

} // namespace

const WarSimulation::Impl::SharedAntCache::ScenePart& WarSimulation::Impl::tc_part(uint8_t act) const {
    static const SharedAntCache::Takedowns plain = SharedAntCache::plain_takedowns();
    const SharedAntCache::Takedowns& all = shared_ant_ && shared_ant_->takedowns_learnt ? shared_ant_->takedowns : plain;
    const uint32_t k = std::min<uint32_t>(act == 0u ? 0u : act - 1u, 23u);
    return all[k >> 3u][(k >> 1u) & 3u].part[k & 1u];
}

// Where somebody is in the scene at that time.
WarSimulation::Impl::SharedAntCache::SceneStep WarSimulation::Impl::tc_step(const SharedAntCache::ScenePart& part, float t) {
    if (part.way.empty()) return {};
    const float f = std::max(0.0f, t) * 30.0f;
    const size_t last = part.way.size() - 1u, k = std::min(last, static_cast<size_t>(f)), next = std::min(last, k + 1u);
    const float w = k == last ? 0.0f : f - static_cast<float>(k);
    const SharedAntCache::SceneStep &a = part.way[k], &b = part.way[next];
    return { lerp(a.x, b.x, w), lerp(a.z, b.z, w), wrap_angle(a.yaw + wrap_angle(b.yaw - a.yaw) * w) };
}

bool WarSimulation::Impl::tc_stands_firm(uint32_t who) const {
    if (who != me_) return army_.swimming[who] == 0u && std::fabs(army_.vel_y[who]) < 1.5f;
    const TcPlayerState& b = player_.tc;
    return player_.grounded && !player_.swimming && player_.in_vehicle_idx < 0 && !b.vault && b.dive_t < 0.0f && !b.in_the_air;
}

// `by` tries to grab `who`. False: they are too far away, have seen it coming, or there is no room for it.
bool WarSimulation::Impl::tc_takedown(uint32_t by, uint32_t who) {
    const TcMeleeRules& rules = rules_->melee;
    if (tc_nobody_moves() || by == who || !tc_is_up(by) || !tc_is_up(who) || tc_team_of(by) == tc_team_of(who)) return false;
    TcSoldier& a = tc_of(by);
    TcSoldier& v = tc_of(who);
    if (a.scene >= 0 || v.scene >= 0 || v.protect > 0.0f || tc_stance_of(by) == 2u || !tc_stands_firm(by) || !tc_stands_firm(who)) return false;
    const Vec3 from = tc_feet_of(by), at = tc_feet_of(who);
    const float dx = from.x - at.x, dz = from.z - at.z;
    if (dx * dx + dz * dz > rules.reach_m * rules.reach_m || std::fabs(from.y - at.y) > rules.height_m) return false;
    const float faces = who == me_ ? player_.yaw : army_.yaw[who];
    const float aside = wrap_angle(std::atan2(dx, dz) - faces); // where the attacker is, seen from the victim: + to the right
    if (std::fabs(aside) < 0.5f * deg_to_rad(rules.front_deg)) return false;
    const uint32_t side = std::fabs(aside) >= 0.75f * kPi ? 0u : (aside < 0.0f ? 2u : 3u);

    // The victim stays where they are, that says where the scene is
    const uint8_t act = static_cast<uint8_t>(1u + 8u * tc_stance_of(who) + 2u * side);
    const SharedAntCache::SceneStep first = tc_step(tc_part(act), 0.0f), theirs = tc_step(tc_part(static_cast<uint8_t>(act + 1u)), 0.0f);
    const float yaw = wrap_angle(faces - theirs.yaw);
    const Vec3 origin = at - Mat4::rotation_y(yaw).transform_dir({ theirs.x, 0.0f, theirs.z });
    const Vec3 start = origin + Mat4::rotation_y(yaw).transform_dir({ first.x, 0.0f, first.z });
    const Vec3 chest{ 0.0f, 0.9f, 0.0f };
    ShotHit wall;
    if (tc_ray(from + chest, start + chest, wall, UINT32_MAX, false) || tc_ray(start + chest, at + chest, wall, UINT32_MAX, false)) return false;
    Vec3 room = start;
    if (collider_.ResolveCircleXZ(room, kActRoom, 1.0f) && flat_distance(room, start) > kActRoom) return false;
    if (std::fabs(collider_.SampleSupportHeight(terrain_, start.x, start.z, at.y, kActFloors) - at.y) > kActFloors) return false;

    size_t slot = 0u;
    while (slot < tc_takedowns_.size() && tc_takedowns_[slot].act != 0u) ++slot;
    if (slot == tc_takedowns_.size()) tc_takedowns_.emplace_back();
    TcTakedown& s = tc_takedowns_[slot];
    s = TcTakedown{};
    s.act = act;
    s.at = origin;
    s.yaw = yaw;
    s.from = from;
    s.from_yaw = by == me_ ? player_.yaw : army_.yaw[by];
    if (tc_spy(who)) s.tags = tc_spy(by) && tc_above_suspicion(by) && tc_above_suspicion(who) ? TcTagKind::SpyBySpy : TcTagKind::Spy;
    for (uint32_t p = 0u; p < 2u; ++p) {
        const uint32_t w = p == 0u ? by : who;
        s.who[p] = w;
        s.in[p] = true;
        TcSoldier& b = tc_of(w);
        b.scene = static_cast<int16_t>(slot);
        b.act = static_cast<uint8_t>(act + p);
        b.act_t = b.act_out = 0.0f;
        b.burst_left = 0;
        if (w == me_) {
            if (remote_.kind != KitGadgetId::None) tc_let_go();
            player_.tc.scene = static_cast<uint8_t>(1u + p);
        } else {
            army_.muzzle_timer[w] = 0.0f;
            army_.vel_x[w] = army_.vel_y[w] = army_.vel_z[w] = 0.0f;
        }
    }
    if (by != me_) {
        army_.crouched[by] = 0u;
        army_.active_slot[by] = static_cast<uint8_t>(KitEquipSlot::Knife);
        army_.melee_age[by] = 0.0f;
    }

    static constexpr const char* kFrom[4] = { "back", "front", "left", "right" };
    static constexpr const char* kStance[3] = { "stand", "crouch", "prone" };
    const std::string sound = std::string("sound/character/specialmoves/melee/melee_from") + kFrom[side] + "_" + kStance[(act - 1u) >> 3u] + "_wave";
    frame_named_sounds_.push_back({ TcName(sound.c_str()), at + Vec3{ 0.0f, 1.2f, 0.0f }, 1.0f });
    return true;
}

// The player strikes with the knife: from behind or from the side it is a takedown.
bool WarSimulation::Impl::tc_player_grabs(const PlayerInputState& in) {
    const TcPlayerState& b = player_.tc;
    const bool strikes = in.toggle_freecam_f || (player_.active_slot == KitEquipSlot::Knife && !b.stab && in.fire && !player_.fire_prev);
    const bool lies = b.stance == 2u || (b.on_the_ground && b.stance_left > 0.0f);
    if (!strikes || lies || b.steers != KitGadgetId::None || b.throw_in > 0.0f || b.out_in > 0.0f || !KnifeIsFree(player_)) return false;
    const Vec3 ahead{ std::sin(player_.yaw), 0.0f, std::cos(player_.yaw) };
    struct Near { float d; uint32_t who; };
    std::vector<Near> near_by;
    for (uint32_t i = 0u; i < army_.active_count; ++i) {
        const Vec3 to{ army_.pos_x[i] - player_.pos.x, 0.0f, army_.pos_z[i] - player_.pos.z };
        const float d2 = length_sq(to), reach = rules_->melee.reach_m;
        if (d2 > reach * reach || army_.team[i] == tc_team_of(me_) || dot(to, ahead) < 0.7f * std::sqrt(d2)) continue;
        near_by.push_back({ d2, i });
    }
    std::sort(near_by.begin(), near_by.end(), [](const Near& x, const Near& y) { return x.d != y.d ? x.d < y.d : x.who < y.who; });
    for (const Near& n : near_by) if (tc_takedown(me_, n.who)) return true;
    return false;
}

// Puts one of the two where the scene has them now, each on their own floor and out of the walls.
void WarSimulation::Impl::tc_play_part(TcTakedown& s, uint32_t part, float dt) {
    const uint32_t who = s.who[part];
    TcTurn turn(*this, who);
    TcSoldier& w = tc_of(who);
    w.act_t = s.t;
    const SharedAntCache::SceneStep k = tc_step(tc_part(w.act), s.t);
    const Vec3 was = tc_feet_of(who);
    Vec3 to = s.at + Mat4::rotation_y(s.yaw).transform_dir({ k.x, 0.0f, k.z });
    float yaw = wrap_angle(s.yaw + k.yaw);
    if (part == 0u && s.t < kActGlide) {
        const float g = smooth(s.t / kActGlide);
        to = lerp(s.from, to, g);
        yaw = wrap_angle(s.from_yaw + wrap_angle(yaw - s.from_yaw) * g);
    }
    to.y = was.y;
    if (flat_distance(to, was) > 1e-4f) {
        const Vec3 knee{ 0.0f, 0.55f, 0.0f };
        ShotHit wall;
        if (tc_ray(was + knee, to + knee, wall, UINT32_MAX, false)) to = was;
        else collider_.ResolveCircleXZ(to, kActRoom, 1.0f);
        const float floor = collider_.SampleSupportHeight(terrain_, to.x, to.z, was.y, 0.5f);
        to.y = std::max(floor, was.y - 4.0f * dt);
    }
    if (who == me_) {
        if (player_.player_alive) {
            player_.pos = to;
            player_.vel = {};
            player_.yaw = yaw;
            player_.pitch *= std::exp(-6.0f * dt);
            player_.grounded = true;
        } else {
            player_.death_pos = to;
            player_.death_yaw = yaw;
            player_.death_ground_y = to.y;
        }
        return;
    }
    army_.pos_x[who] = to.x;
    army_.pos_y[who] = to.y;
    army_.pos_z[who] = to.z;
    army_.vel_x[who] = army_.vel_y[who] = army_.vel_z[who] = 0.0f;
    army_.yaw[who] = yaw;
    army_.pitch[who] = 0.0f;
}

// Free again, or lying where the scene has left them.
void WarSimulation::Impl::tc_let_out(TcTakedown& s, uint32_t part) {
    const uint32_t who = s.who[part];
    TcTurn turn(*this, who);
    s.in[part] = false;
    TcSoldier& w = tc_of(who);
    w.scene = -1;
    w.act_out = 0.0f;
    if (!tc_is_up(who)) tc_settle(who);
    if (who == me_ || !tc_is_up(who)) return;
    army_.active_slot[who] = static_cast<uint8_t>(tc_on_pistol(who) ? KitEquipSlot::Sidearm : TcMainSlot(tc_of(who).carries));
    army_.melee_age[who] = 99.0f;
    army_.knife_cd[who] = std::max(army_.knife_cd[who], 0.85f);
    army_.fire_cooldown[who] = std::max(army_.fire_cooldown[who], 0.4f);
    army_.combat_ready_timer[who] = 2.2f;
}

void WarSimulation::Impl::tc_forget_act(uint32_t who) {
    TcSoldier& w = tc_of(who);
    w.scene = -1;
    w.act = 0u;
}

void WarSimulation::Impl::tc_clear_takedowns() {
    tc_takedowns_.clear();
    for (TcSoldier& s : tc_) {
        s.scene = -1;
        s.act = 0u;
    }
}

void WarSimulation::Impl::tc_update_takedowns(float dt) {
    for (size_t k = 0u; k < tc_takedowns_.size(); ++k) {
        TcTakedown& s = tc_takedowns_[k];
        if (s.act == 0u) continue;
        for (uint32_t p = 0u; p < 2u; ++p) {
            if (s.in[p] && tc_of(s.who[p]).scene != static_cast<int32_t>(k)) s.in[p] = false; // has fallen, or is back from the dead
        }
        s.t += dt;
        const uint32_t by = s.who[0], who = s.who[1];
        if (!s.stabbed && !s.in[0]) {
            // Somebody has stopped the attacker in time
            const TcSoldier& a = tc_of(by);
            if (s.in[1] && a.life != TcLife::Alive && a.killer != kTcNobody && a.killer != by && a.killer != who && tc_team_of(a.killer) == tc_team_of(who)) {
                tc_score(a.killer, TcScore::DogTagSavior);
            }
            if (s.in[1]) tc_let_out(s, 1u);
        } else if (!s.stabbed && !s.in[1]) {
            tc_let_out(s, 0u);
        } else if (!s.stabbed && s.t >= rules_->melee.kill_delay_s) {
            s.stabbed = true;
            TcHarm h;
            h.target = who;
            h.by = by;
            h.by_team = tc_team_of(by);
            h.damage = std::max(rules_->melee.damage, who == me_ ? player_.hp : army_.health[who]);
            h.zone = TcBodyZone::Chest;
            h.arm = { TcArmKind::Knife, tc_knife_of(by) };
            h.tags = s.tags;
            h.from = tc_feet_of(by);
            const Vec3 at = tc_feet_of(who), to_attacker = normalize(Vec3{ h.from.x - at.x, 0.0f, h.from.z - at.z }, { 0.0f, 0.0f, 1.0f });
            h.distance = distance(at, h.from);
            tc_note_impact(at + Vec3{ 0.0f, kTcChestAt[tc_stance_of(who)], 0.0f }, to_attacker, -to_attacker, TcSurface::Flesh, TcImpactKind::Knife, by);
            tc_shows_colours(by);
            tc_hurt(h);
            tc_cries_out(who, by);
            tc_who_saw_it(by, who);
            if (tc_is_up(who)) { // the round is over
                tc_let_out(s, 0u);
                tc_let_out(s, 1u);
            } else if (TcTurn turn(*this, by); by == me_) {
                tc_took_tags(who, s.tags);
            }
        }
        for (uint32_t p = 0u; p < 2u; ++p) {
            if (!s.in[p]) continue;
            tc_play_part(s, p, dt);
            if (s.t >= tc_part(static_cast<uint8_t>(s.act + p)).seconds) tc_let_out(s, p);
        }
        if (!s.in[0] && !s.in[1]) s.act = 0u;
    }
    tc_show_scene();
}

// How far a soldier is in the picture of their scene: 0 what they do otherwise, 1 the scene.
float WarSimulation::Impl::tc_act_weight(uint32_t who) const {
    const TcSoldier& s = tc_of(who);
    if (s.act == 0u) return 0.0f;
    const float in = saturate(s.act_t / kActIn);
    const bool up = who == me_ ? player_.player_alive : army_.alive[who] != 0u;
    return smooth(up && s.scene < 0 ? in * saturate(1.0f - s.act_out / kTcActOut) : in);
}

void WarSimulation::Impl::tc_pose_in_scene(uint32_t who, assets::SoldierAntState& st) const {
    const TcSoldier& s = tc_of(who);
    if (s.act == 0u) {
        if (s.helped == 0u) return;
        constexpr float kIn = 0.3f, kOut = 0.35f;
        const SharedAntCache::Rise& r = shared_ant_->rises[s.helped - 1u];
        st.scene_weight = 1.0f - smooth(saturate((s.helped_t - r.seconds + kOut + 0.05f) / kOut));
        if (st.scene_weight <= 0.0f) return;
        st.scene = r.clip;
        st.scene_time = s.helped_t;
        st.lay = s.lay.get();
        st.lay_weight = st.lay ? 1.0f - smooth(saturate(s.helped_t / kIn)) : 0.0f;
        return;
    }
    const SharedAntCache::ScenePart& part = tc_part(s.act);
    if (!part.body) return;
    st.scene = part.body;
    st.scene_time = s.act_t;
    st.scene_weight = tc_act_weight(who);
}

// ---- What the player sees of their own scene ----------------------------------------------------------------------------

// The pose of their first-person skeleton, the way from it into the scene (both in TC's mirrored world) and from the
// scene into ours.
bool WarSimulation::Impl::tc_scene_eyes(std::vector<assets::BoneTrs>& pose, Mat4& to_scene, Mat4& to_world) const {
    const TcSoldier& me = tc_of(me_);
    if (me.act == 0u || !shared_ant_ || !shared_ant_->skel_1p.valid() || player_.menu_bg_mode || player_.free_cam) return false;
    const SharedAntCache::ScenePart& part = tc_part(me.act);
    if (part.eyes_seconds <= 0.0f || (!player_.player_alive && me.act_t > part.eyes_seconds + kLastLook)) return false;
    const assets::TcSkeleton& skel = shared_ant_->skel_1p;
    assets::EvaluateAntClip(part.eyes, me.act_t, skel, pose);
    // The attacker's clip is laid out like the one others see. The victim's moves along with them and only knows where the
    // point is that the two are connected at, which is the origin of the scene.
    const bool victim = ((me.act - 1u) & 1u) != 0u;
    to_scene = victim ? assets::ComputeSkeletonBoneModelTransform(skel, pose, skel.find_bone("ConnectEnd")).inverse() * Mat4::rotation_y(-0.5f * kPi)
                      : Mat4::identity();
    // The scene as seen from where the player stands, so the picture moves with them if a wall holds them back
    const SharedAntCache::SceneStep k = tc_step(part, me.act_t);
    const float yaw = wrap_angle((player_.player_alive ? player_.yaw : player_.death_yaw) - k.yaw);
    const Mat4 turn = Mat4::rotation_y(yaw);
    to_world = turn * Mat4::translation(tc_feet_of(me_) - turn.transform_dir({ k.x, 0.0f, k.z }));
    return true;
}

void WarSimulation::Impl::tc_show_scene() {
    TcPlayerState& b = player_.tc;
    const TcSoldier& me = tc_of(me_);
    b.scene = me.scene >= 0 && tc_is_up(me_) ? static_cast<uint8_t>(1u + ((me.act - 1u) & 1u)) : 0u;
    b.scene_view = 0.0f;
    std::vector<assets::BoneTrs> pose;
    Mat4 to_scene, to_world;
    if (!tc_scene_eyes(pose, to_scene, to_world)) return;
    const assets::TcSkeleton& skel = shared_ant_->skel_1p;
    const Mat4 cam = assets::ComputeSkeletonBoneModelTransform(skel, pose, skel.find_bone("CameraJoint")) * to_scene;
    b.scene_eye = to_world.transform_point({ -cam.m[3][0], cam.m[3][1], cam.m[3][2] });
    b.scene_dir = normalize(to_world.transform_dir({ -cam.m[2][0], cam.m[2][1], cam.m[2][2] }), { std::sin(player_.yaw), 0.0f, std::cos(player_.yaw) });
    b.scene_up = normalize(to_world.transform_dir({ -cam.m[1][0], cam.m[1][1], cam.m[1][2] }), { 0.0f, 1.0f, 0.0f });
    b.scene_view = player_.player_alive ? tc_act_weight(me_) : smooth(saturate(1.0f - (me.act_t - tc_part(me.act).eyes_seconds) / kLastLook));
}

// Their arms, and the knife with the victim's dog tags or the gun that falls out of the victim's hands.
bool WarSimulation::Impl::populate_scene_hands(RenderFrameData& out) const {
    const TcSoldier& me = tc_of(me_);
    if (player_.player_alive && me.scene < 0) return false;
    std::vector<assets::BoneTrs> pose;
    Mat4 to_scene, to_world;
    if (!tc_scene_eyes(pose, to_scene, to_world)) return false;
    if (!held_view_) held_view_ = std::make_shared<HeldView>();
    HeldView& v = *held_view_;
    const uint8_t team = UniformOf(static_cast<uint32_t>(player_.team));
    size_t arm = (out.player_uniform != 0u ? out.player_uniform : team) == 2u ? 1u : 0u; // a spy wears the enemy's sleeves
    if (!has_fp_arms_[arm]) arm = 1u - arm;
    if (!has_fp_arms_[arm]) return false;
    const assets::TcSkeleton& skel = shared_ant_->skel_1p;

    const bool victim = ((me.act - 1u) & 1u) != 0u;
    std::shared_ptr<const assets::HeldItem> item;
    if (!victim) {
        item = assets::SharedHeldItems().Get(assets::HeldKnifeKey(tc_knife_of(me_), team));
    } else if (v.item && v.item->ok() && (v.item->key.kind == HeldItemKey::Kind::Primary || v.item->key.kind == HeldItemKey::Kind::Sidearm)) {
        item = v.item;
        // The clip only knows where a gun is; how its parts sit on it, the gun itself does
        const int32_t root = skel.find_bone("Wep_Root");
        if (root >= 0 && v.pose.trs.size() == pose.size()) {
            for (size_t b = 0u; b < pose.size(); ++b) {
                int32_t up = skel.parent_indices[b];
                while (up >= 0 && up != root) up = skel.parent_indices[static_cast<size_t>(up)];
                if (up == root) pose[b] = v.pose.trs[b];
            }
        }
    }
    if (item && !item->ok()) item.reset();
    out.held_model = item ? item->model : (v.item && v.item->ok() ? v.item->model : nullptr);
    out.held_fov_deg = TcHandsLens(player_.more_view);

    const bool follows = v.scene_tick + 1ull == sim_tick_ || v.scene_tick == sim_tick_;
    if (!follows) v.scene_was[0].clear();
    if (!follows) v.scene_was[1].clear();
    const Mat4 world_was = follows ? v.scene_world : to_world;
    std::vector<Mat4> pal;
    const auto push = [&](SkinnedMeshSlot slot, std::initializer_list<int32_t> meshes, const std::vector<Mat4>& ibp, const std::vector<uint32_t>& bmap,
                          std::vector<Mat4>& was, float rough, float metal) {
        assets::BuildSkinningPalette(skel, pose, ibp, bmap, pal);
        for (Mat4& m : pal) m = m * to_scene;
        if (was.size() != pal.size()) was = pal;
        SkinnedMeshDraw d{};
        d.slot = slot;
        d.world = to_world;
        d.prev_world = world_was;
        d.palette_offset = static_cast<uint32_t>(out.skin_palettes.size());
        d.prev_palette_offset = static_cast<uint32_t>(out.prev_skin_palettes.size());
        out.skin_palettes.insert(out.skin_palettes.end(), pal.begin(), pal.end());
        out.prev_skin_palettes.insert(out.prev_skin_palettes.end(), was.begin(), was.end());
        was = pal;
        d.bone_count = static_cast<uint32_t>(pal.size());
        d.has_skinning = true;
        d.cast_rt_shadows = false;
        d.roughness = rough;
        d.metallic = metal;
        d.clip_name = "Takedown";
        for (const int32_t m : meshes) {
            d.mesh_id = m;
            out.skinned_draws.push_back(d);
        }
    };
    push(arm == 1u ? SkinnedMeshSlot::FpArmsT2 : SkinnedMeshSlot::FpArmsT1, { 0 }, fp_arms_ibp_[arm], fp_arms_bmap_[arm], v.scene_was[0], 0.72f, 0.05f);
    if (item) {
        // Of the knife the dog tags are the part that only comes out here
        push(SkinnedMeshSlot::HeldItem, { HeldModel::Always, victim ? HeldModel::Hip : HeldModel::Aimed }, item->model->inv_bind_poses, item->model->bone_map,
             v.scene_was[1], 0.62f, 0.75f);
    }
    v.scene_world = to_world;
    v.scene_tick = sim_tick_;
    return true;
}

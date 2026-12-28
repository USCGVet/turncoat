// The player as a TC soldier on foot: moving, vaulting, aiming, and the gun, grenades, knife and gadgets in hand.
// Included in player_and_vehicles.cpp. Runs in place of the TC2 soldier while PlayerState::tc.move is set.

namespace {

struct TcStep {
    float dt;
    float time_sec;
    const PlayerInputState& in;
    const TerrainData& terrain;
    const StaticCollider* collider;
    uint64_t& rng;
    PlayerState& p;
    std::vector<VehicleEntity>& vehicles;
    std::vector<ProjectileSpawnReq>& shots;
    std::vector<GrenadeSpawnReq>& grenades;
    std::vector<ParticleSpawnReq>& particles;
    std::vector<AudioEvent>& sounds;
    const PeopleAround* people;
    float mouse_sens;

    KitLoadoutSelection kit{};
    PrimaryWeaponId gun_id = PrimaryWeaponId::KitDefault;
};

// Clips of the view model (PlayerState::fp_ant_action)
constexpr uint8_t kClipIdle = 0u, kClipDeploy = 1u, kClipReload = 4u, kClipReloadEmpty = 5u, kClipFire = 6u, kClipLoop = 7u,
                  kClipCharge = 8u, kClipThrow = 9u, kClipBolt = 10u;

constexpr float kKnifeClipSec = 0.87f;    // TC's clip of a slash at its own pace; the gun comes back before its end
constexpr float kThrownSec = 0.45f;       // from the grenade leaving the hand until the gun is back

void play_clip(PlayerState& p, uint8_t clip, float seconds) {
    p.fp_ant_action = clip;
    p.fp_ant_action_dur = p.fp_ant_action_timer = seconds;
}

AudioEvent own_sound(const PlayerState& p, const char* clip, float volume) {
    AudioEvent e;
    e.type = SoundEventType::CustomSound;
    e.sound_name = clip;
    e.pos = p.pos;
    e.volume = volume;
    e.is_player = true;
    e.team = static_cast<uint8_t>(p.team);
    return e;
}

// The main gun or the sidearm, with everything screwed onto it.
struct TcHeldGun {
    bool sidearm = false;
    const TcWeaponBallisticSpec* spec = nullptr;
    KitLoadoutSelection sel{};
    TcEvaluatedShotBallistics shot{};
    const TcSightView* sight = nullptr;
    int32_t* loaded = nullptr;
    int32_t* reserve = nullptr;
    uint8_t mode = 0u; // TcFireMode
};

TcHeldGun held_gun(TcStep& c, bool sidearm) {
    PlayerState& p = c.p;
    const uint8_t team = static_cast<uint8_t>(p.team);
    TcHeldGun g;
    g.sidearm = sidearm;
    g.spec = sidearm ? &SidearmSpecFor(c.kit, team) : &PrimarySpecFor(c.kit, p.kit, team);
    g.sel = sidearm ? KitLoadoutSelection{} : c.kit; // attachments belong to the main gun
    g.shot = EvalTcShotBallistics(*g.spec, g.sel);
    g.sight = &SightViewFor(c.kit, p.kit, team, sidearm);
    g.loaded = sidearm ? &p.sidearm_ammo : &p.ammo[p.weapon_idx];
    g.reserve = sidearm ? &p.sidearm_reserve : &p.reserve_ammo[p.weapon_idx];
    if (p.zombie_horde_mode) g.shot.mag_size *= 2;
    uint8_t& mode = p.tc.ModeOf(c.kit, sidearm);
    const uint8_t modes = g.shot.handling.fire_modes;
    if (mode > 4u || ((modes >> mode) & 1u) == 0u) mode = g.shot.handling.default_mode;
    g.mode = mode;
    return g;
}

// Others look at the kick and the spread in PlayerState itself, and set them back there.
GunFeel& feel_of(PlayerState& p) {
    GunFeel& f = p.tc.feel;
    f.want_up = p.recoil_target_pitch;
    f.want_side = p.recoil_target_yaw;
    f.up = p.recoil_cam_pitch;
    f.side = p.recoil_cam_yaw;
    f.cone_deg = p.weapon_bloom_deg;
    f.ready_s = p.weapon_bloom_hold_timer;
    return f;
}

void show_feel(PlayerState& p) {
    const GunFeel& f = p.tc.feel;
    p.recoil_target_pitch = f.want_up;
    p.recoil_target_yaw = f.want_side;
    p.recoil_cam_pitch = f.up;
    p.recoil_cam_yaw = f.side;
    p.weapon_bloom_deg = p.last_shot_spread_deg = f.cone_deg;
    p.weapon_bloom_hold_timer = f.ready_s;
}

KitGadgetId held_gadget(const TcStep& c) {
    switch (c.p.active_slot) {
    case KitEquipSlot::Gadget1: return c.kit.gadget1;
    case KitEquipSlot::Gadget2: return c.kit.gadget2;
    case KitEquipSlot::Gadget3: return c.kit.gadget3;
    default: return KitGadgetId::None;
    }
}

// [V] with a crossbow in the hands: the next kind of bolt that is along. TC has it on the bow at once, the hand is only seen
// changing it, and a shot does not wait for that.
void change_bolt(TcStep& c) {
    PlayerState& p = c.p;
    TcPlayerState& b = p.tc;
    if (!IsCrossbow(held_gadget(c))) return;
    const uint8_t now = b.BoltOn(c.kit), next = NextCrossbowBolt(now, c.kit.bolts);
    if (next == now) return;
    b.bolt = next;
    b.new_bolt = true;
    const size_t k = p.active_slot == KitEquipSlot::Gadget1 ? 0u : p.active_slot == KitEquipSlot::Gadget2 ? 1u : 2u;
    if (b.loaded[k] != 0 && p.reload_timer <= 0.0f && b.busy <= 0.0f) play_clip(p, kClipBolt, 2.0f);
}

bool holds_gun(const PlayerState& p) { return p.active_slot == KitEquipSlot::Primary || p.active_slot == KitEquipSlot::Sidearm; }

void stop_reload(PlayerState& p) {
    p.reload_timer = p.reload_progress = 0.0f;
    p.tc.shell_by_shell = false;
    p.reload_short_cue_sent = p.reload_long_cue_sent = false;
    p.fp_ant_reload_empty = false;
    if (p.fp_ant_action == kClipReload || p.fp_ant_action == kClipReloadEmpty) play_clip(p, kClipIdle, 0.0f);
}

// Whatever the hands were doing is over, they reach for something else.
void hands_to(PlayerState& p, KitEquipSlot slot, float deploy_s) {
    // A magazine that is in counts, even if the hands had not finished
    p.active_slot = slot;
    stop_reload(p);
    p.tc.burst_left = 0u;
    p.tc.since_pull = 9.0f;
    p.tc.bolt_left = 0.0f;
    p.tc.throw_in = p.tc.out_in = p.tc.torch_s = 0.0f;
    p.tc.leave = p.tc.gone = false;
    p.tc.resting = p.tc.aim_again = false;
    p.tc.rested_s = 0.0f;
    p.tc.until_shot = 0.0f;
    p.tc.busy = std::max(p.tc.busy, deploy_s);
    p.tc.draws = p.tc.sight_in = p.tc.busy;
    p.ads_active = false;
    p.weapon_bloom_deg = p.weapon_bloom_hold_timer = 0.0f;
    p.burst_shot_count = 0u;
    p.tc.fresh_pull = true;
    p.recoil_target_pitch = p.recoil_target_yaw = 0.0f;
    p.fp_ant_sprint_blend = 0.0f;
    p.knife_strike_timer = 0.0f;
    p.gadget_status_timer = 0.0f;
    play_clip(p, kClipDeploy, std::max(0.15f, deploy_s));
}

void take_in_hand(TcStep& c, KitEquipSlot slot, float deploy_s, bool quiet = false) {
    PlayerState& p = c.p;
    hands_to(p, slot, deploy_s);
    if (slot == KitEquipSlot::Primary || slot == KitEquipSlot::Sidearm) {
        p.tc.sight_in = std::max(0.0f, p.tc.busy - deploy_s) + std::min(deploy_s, held_gun(c, slot == KitEquipSlot::Sidearm).shot.handling.sight_s);
    }
    if (quiet) return;

    AudioEvent e = own_sound(p, "gadget_deploy", 0.72f);
    if (slot == KitEquipSlot::Primary) {
        e.sound_name = "weapon_deploy";
        e.primary_weapon_id = static_cast<uint16_t>(c.gun_id);
    } else if (slot == KitEquipSlot::Sidearm) {
        e.sound_name = "pistol_deploy";
        e.gadget_id = static_cast<uint16_t>(KitGadgetId::M9Sidearm);
        e.sidearm_id = c.kit.sidearm_id;
    } else if (slot == KitEquipSlot::Knife) {
        e.sound_name = "knife_deploy";
        e.gadget_id = static_cast<uint16_t>(KitGadgetId::Knife);
    } else {
        e.gadget_id = static_cast<uint16_t>(held_gadget(c));
        if (slot == KitEquipSlot::Gadget1) e.primary_weapon_id = p.tc.gun_above;
    }
    c.sounds.push_back(std::move(e));
}

float deploy_seconds(TcStep& c, KitEquipSlot slot) {
    // Between a gun and the launcher under its barrel only one hand moves
    const KitEquipSlot from = c.p.active_slot, tube = KitEquipSlot::Gadget1;
    if (((from == KitEquipSlot::Primary && slot == tube) || (from == tube && slot == KitEquipSlot::Primary)) && assets::LauncherUnderBarrel(c.kit) != 0u) {
        return held_gun(c, false).shot.handling.swap_s;
    }
    if (slot == KitEquipSlot::Primary || slot == KitEquipSlot::Sidearm) return held_gun(c, slot == KitEquipSlot::Sidearm).shot.handling.deploy_s;
    if (slot == KitEquipSlot::Knife) return std::max(0.2f, GetTcGadgetSpec(KitGadgetId::Knife).deploy_s);
    if (slot == KitEquipSlot::Grenade) return std::max(0.2f, GetTcGadgetSpec(KitGadgetId::None).deploy_s);
    const KitGadgetId id = slot == KitEquipSlot::Gadget1 ? c.kit.gadget1 : (slot == KitEquipSlot::Gadget2 ? c.kit.gadget2 : c.kit.gadget3);
    return slot == KitEquipSlot::Gadget1 || slot == KitEquipSlot::Gadget2 || slot == KitEquipSlot::Gadget3 ? std::max(0.35f, GetTcGadgetSpec(id, static_cast<uint8_t>(c.p.team)).deploy_s) : 0.4f;
}

void choose_item(TcStep& c) {
    PlayerState& p = c.p;
    const KitToolKind tool = KitSpecialTool(c.kit.gadget1, c.kit.gadget2, c.kit.gadget3, c.kit.underbarrel, c.kit.barrel);
    const bool all = p.tc.carries == TcCarries::All;
    const auto has = [&](KitEquipSlot s) {
        if (!all) { // a spy, or somebody who has joined one
            if (s == KitEquipSlot::Knife || s == TcMainSlot(p.tc.carries)) return true;
            if (!p.tc.spy && s == KitEquipSlot::Gadget2 && c.kit.gadget2 == KitGadgetId::Claymore && p.tc.carries == TcCarries::Knife) return p.gadget2_ammo > 0;
            return p.tc.spy && ((s == KitEquipSlot::Gadget1 && c.kit.gadget1 == KitGadgetId::RadioBeacon && p.gadget1_ammo > 0) ||
                                 (s == KitEquipSlot::Gadget2 && c.kit.gadget2 == KitGadgetId::RadioBeacon && p.gadget2_ammo > 0));
        }
        switch (s) {
        case KitEquipSlot::Primary:
        case KitEquipSlot::Sidearm:
        case KitEquipSlot::Knife: return true;
        case KitEquipSlot::Grenade: return p.grenades > 0u || p.active_slot == KitEquipSlot::Grenade;
        case KitEquipSlot::Gadget1: return c.kit.gadget1 != KitGadgetId::None;
        case KitEquipSlot::Gadget2: return c.kit.gadget2 != KitGadgetId::None;
        case KitEquipSlot::Gadget3: return c.kit.gadget3 != KitGadgetId::None;
        case KitEquipSlot::SpecialTool: return tool == KitToolKind::C4Detonator && p.c4_planted_count > 0u;
        default: return false;
        }
    };
    KitEquipSlot want = p.active_slot;
    constexpr int kSlots = static_cast<int>(KitEquipSlot::Count);
    if (c.in.equip_slot >= 1 && c.in.equip_slot <= kSlots) {
        const auto s = static_cast<KitEquipSlot>(c.in.equip_slot - 1);
        if (has(s)) want = s;
    } else if (c.in.scroll_slot_delta != 0) {
        const int dir = c.in.scroll_slot_delta > 0 ? 1 : -1;
        int s = static_cast<int>(want);
        for (int notches = std::abs(static_cast<int>(c.in.scroll_slot_delta)), guard = 0; notches > 0 && guard < 200; ++guard) {
            s = (s + dir + kSlots) % kSlots;
            if (has(static_cast<KitEquipSlot>(s))) --notches;
        }
        want = static_cast<KitEquipSlot>(s);
    }
    if (!has(want)) want = TcMainSlot(p.tc.carries);
    if (want == p.active_slot || p.tc.vault || p.tc.throw_in > 0.0f || p.tc.out_in > 0.0f || p.tc.in_the_air) return;
    p.tc.stab = false;
    p.knife_swing_cd = 0.0f;
    take_in_hand(c, want, deploy_seconds(c, want));
    if (want == KitEquipSlot::SpecialTool) {
        p.gadget_status_banner = "C4 DETONATOR";
        p.gadget_status_timer = 2.0f;
    }
}

bool room_to_stand(const TcStep& c, float height) {
    if (!c.collider || c.collider->CeilingEmpty()) return true;
    float y = 0.0f;
    if (c.collider->SampleCeilingAbove(c.p.pos.x, c.p.pos.z, c.p.pos.y + 0.25f, height + 0.6f, y) && c.p.pos.y + height > y - 0.02f) return false;
    // A wall that leans over him is no ceiling, but standing up he would come out on its other side
    float t = 0.0f;
    Vec3 n{};
    return !c.collider->RaycastSegment(c.p.pos + Vec3{ 0.0f, 0.25f, 0.0f }, c.p.pos + Vec3{ 0.0f, height, 0.0f }, t, n);
}

void change_stance(TcStep& c) {
    PlayerState& p = c.p;
    TcPlayerState& b = p.tc;
    const TcMovementRules& m = *b.move;
    uint8_t want = b.stance;
    // They may still hold the keys they ran and jumped with when they throw themselves down: only a new press gets them up
    const bool gets_up = c.in.jump || (c.in.sprint && c.in.move_forward > 0.1f && !p.ads_active);
    b.let_go = b.let_go || !gets_up;
    b.dive_shows = std::max(0.0f, b.dive_shows - c.dt);
    if (c.in.toggle_prone_z) want = b.stance == 2u ? 0u : 2u;
    else if (b.stance == 2u) {
        if (gets_up && b.let_go) want = 0u;
        else if (c.in.crouch && b.stance_left <= 0.0f) want = 1u;
    } else {
        want = c.in.crouch ? 1u : 0u;
    }
    if (b.vault) want = b.stance;
    if (want < b.stance && !room_to_stand(c, want == 0u ? 1.72f : 1.2f)) want = b.stance == 2u && room_to_stand(c, 1.2f) ? 1u : b.stance;
    b.stance_left = std::max(0.0f, b.stance_left - c.dt);
    if (want != b.stance && !(b.on_the_ground && b.stance_left > 0.0f)) {
        const uint8_t from = b.stance;
        const bool out_of_a_sprint = want == 2u && p.sprinting, dive = out_of_a_sprint && p.grounded;
        // How long the eyes take, from and to standing, crouched, lying: the blends of TC's 1P_CameraPositionStateFlow
        static constexpr float kEyes[3][3] = { { 0.0f, 0.25f, 0.25f }, { 0.33f, 0.0f, 0.33f }, { 0.83f, 0.67f, 0.0f } };
        b.eye_from = p.eye_height;
        b.eye_t = 0.0f;
        b.stance_total = b.stance_left = std::max(0.05f, dive ? m.dive.Duration() : m.stance_s[from][want]);
        b.eye_s = kEyes[from][want];
        b.on_the_ground = want == 2u || from == 2u;
        b.stance = want;
        b.resting = false;
        if (holds_gun(p)) ShakeGun(b.feel, held_gun(c, p.active_slot == KitEquipSlot::Sidearm).shot.handling.stance_shake[from][want]);
        if (b.on_the_ground) b.busy = std::max(b.busy, out_of_a_sprint ? m.dive_recover_s : b.stance_total);
        if (dive) b.dive_t = 0.0f;
        if (out_of_a_sprint) b.dive_shows = m.dive.Duration();
        if (want == 2u) b.let_go = !gets_up;
        c.sounds.push_back(own_sound(p, out_of_a_sprint ? "sprint_to_prone" : (want == 2u ? "prone_drop" : "stance_change"), 1.0f));
        if (!p.sprinting && holds_gun(p) && c.kit.underbarrel == UnderbarrelAttachment::Bipod && p.active_slot == KitEquipSlot::Primary && want == 2u) {
            c.sounds.push_back(own_sound(p, "attach_bipod_deploy", 0.7f));
        }
    }
    p.crouched = b.stance == 1u;
    p.prone = b.stance == 2u;
    b.eye_t = std::min(b.eye_t + c.dt, 9.0f);
    const float u = b.eye_t < b.eye_s ? b.eye_t / b.eye_s : 1.0f;
    p.eye_height = lerp(b.eye_from, m.eye[b.stance], u * u * (3.0f - 2.0f * u));
    // Going over something, the head stays below the ceiling
    float ceiling = 0.0f;
    if (b.vault && c.collider && c.collider->SampleCeilingAbove(p.pos.x, p.pos.z, p.pos.y + 0.3f, 2.2f, ceiling)) p.eye_height = clamp_val(ceiling - p.pos.y - 0.15f, 0.6f, p.eye_height);
}

// Something at the height of the gun to rest a bipod on.
bool bipod_rest(const TcStep& c) {
    if (c.p.prone) return true;
    if (!c.collider) return false;
    const Vec3 fwd = forward_xz(c.p.yaw);
    const Vec3 eye = c.p.pos + Vec3{ 0.0f, c.p.eye_height, 0.0f };
    if (!c.collider->HasLineOfSight(eye, eye + fwd * 1.3f)) return false;
    const Vec3 ahead = eye + fwd * 0.75f;
    float t = 0.0f;
    Vec3 n{};
    return c.collider->RaycastSegment(ahead, ahead - Vec3{ 0.0f, 0.42f, 0.0f }, t, n) && n.y > 0.5f;
}

// After a shot the bolt waits for as long as the trigger or the sight is held: one sees where the bullet goes. Pulling the
// trigger once more works it at once.
bool bolt_waits(const TcStep& c, const TcGunHandling& h) {
    const PlayerState& p = c.p;
    if (!p.ads_active) return false;
    if (c.in.fire) return h.bolt_on_release && (p.fire_prev || !h.bolt_on_pull);
    return h.bolt_after_sight && !h.straight_pull && c.in.alt_fire;
}

// The same for an empty gun that would like to be reloaded.
bool reload_waits(const TcStep& c, bool waits) {
    if (!waits || c.in.reload || (c.in.fire && !c.p.fire_prev)) return false;
    return c.in.fire || (c.in.alt_fire && c.p.ads_active);
}

void aim(TcStep& c) {
    PlayerState& p = c.p;
    TcPlayerState& b = p.tc;
    const bool gun = holds_gun(p);
    const KitGadgetId gadget = b.in_hand = held_gadget(c);
    const bool can = gun || gadget == KitGadgetId::Soflam || IsTcLauncher(gadget);
    const TcHeldGun g = held_gun(c, p.active_slot == KitEquipSlot::Sidearm);
    // Working the bolt takes the eye off the sight, except with a straight pull
    const bool bolting = p.active_slot == KitEquipSlot::Primary && (b.bolt_left > 0.0f || (b.bolt_due && !bolt_waits(c, g.shot.handling))) && !g.shot.handling.straight_pull;
    const bool was = p.ads_active;
    if (!c.in.alt_fire) b.aim_again = false;
    if (b.busy <= 0.0f) b.busy_shooting = false;
    const bool busy = b.busy > 0.0f && !b.busy_shooting && !(b.busy <= b.draws + 1.0e-4f && b.sight_in <= 0.0f);
    b.lowers = b.comrade_ahead && (gun ? p.active_slot == KitEquipSlot::Primary && g.shot.handling.lowers : IsTcLauncher(gadget) && GetTcGadgetSpec(gadget).lowers);
    p.ads_active = can && c.in.alt_fire && !b.lowers && !b.aim_again && p.reload_timer <= 0.0f && !bolting && !busy && !b.vault;
    if (p.ads_active && !was && gun) c.sounds.push_back(own_sound(p, "weapon_zoom", 0.38f));
    const TcSightView& through = gun ? *g.sight : GadgetSightView(gadget, static_cast<uint8_t>(p.team));
    const auto moved = [&](float at, float in_s, float out_s) {
        if (!gun && !through.from_game) in_s = out_s = 0.2f;
        return clamp_val(at + (p.ads_active ? c.dt / std::max(0.02f, in_s) : -c.dt / std::max(0.02f, out_s)), 0.0f, 1.0f);
    };
    b.zoom = moved(b.zoom, through.zoom_in_s, through.zoom_out_s);
    b.nears = moved(b.nears, through.view_in_s, through.view_out_s);
    p.ads_blend = b.nears * b.nears * (3.0f - 2.0f * b.nears);

    // The spy's goggles: a knife has no other use for that button
    const bool peers = b.spy && !gun && c.in.alt_fire && !b.vault;
    if (peers && !c.p.alt_fire_prev) c.sounds.push_back(own_sound(p, "weapon_zoom", 0.38f));
    b.goggles = clamp_val(b.goggles + (peers ? c.dt : -c.dt) * (1.0f / 0.18f), 0.0f, 1.0f);

    // A bipod holds the gun as soon as it stands somewhere and nobody walks
    const bool still = std::abs(c.in.move_forward) + std::abs(c.in.move_right) < 0.05f;
    const bool had = b.resting;
    const bool could = p.active_slot == KitEquipSlot::Primary && c.kit.underbarrel == UnderbarrelAttachment::Bipod && still && p.grounded &&
                       b.stance_left <= 0.0f && (p.prone || (p.ads_active && (had || bipod_rest(c))));
    b.rested_s = could ? b.rested_s + c.dt : 0.0f;
    b.resting = could && (had || b.rested_s >= g.shot.handling.bipod_s[p.prone ? 1 : 0]);
    if (b.resting != had && !p.prone) c.sounds.push_back(own_sound(p, b.resting ? "attach_bipod_deploy" : "attach_bipod_undeploy", 0.7f));

    // The sight drifts all the time; [Shift] stops it where it is for as long as the breath lasts, a bipod altogether
    const TcSoldierRules& rules = *b.soldier;
    StepDrift(b.drift, rules, gun && p.ads_active && g.sight->breath_control && c.in.sprint, c.dt);
    b.drift.loose = clamp_val(b.drift.loose + (b.resting ? -4.0f : 4.0f) * c.dt, 0.0f, 1.0f);
    p.breath_hold_energy = clamp_val(b.drift.breath / std::max(0.1f, rules.breath_hold_s), 0.0f, 1.0f);
    const Vec2 off = gun ? DriftOf(b.drift, *g.sight) : Vec2{};
    p.sniper_sway_yaw = off.x * p.ads_blend;
    p.sniper_sway_pitch = off.y * p.ads_blend;

    const float turn = c.mouse_sens * lerp(1.0f, gun ? g.sight->look_mult : 0.6f, p.ads_blend) * lerp(1.0f, 0.6f, b.goggles);
    const float side = TurnAgainst(p.recoil_target_yaw, p.recoil_cam_yaw, c.in.mouse_dx * turn);
    const float lift = TurnAgainst(p.recoil_target_pitch, p.recoil_cam_pitch, -c.in.mouse_dy * turn);
    p.yaw = wrap_angle(p.yaw + side);
    if (b.resting && !had) b.rest_yaw = p.yaw;
    const TcLookRange range = LookRangeOf(p);
    p.yaw = range.Turned(p.yaw);
    p.pitch = clamp_val(clamp_val(p.pitch, range.down, range.up) + lift, range.down, range.up);
}

// ---- Reloading ---------------------------------------------------------------------------------------------------------

void begin_reload(TcStep& c, const TcHeldGun& g) {
    PlayerState& p = c.p;
    TcPlayerState& b = p.tc;
    const TcGunHandling& h = g.shot.handling;
    const bool empty = *g.loaded <= 0;
    b.shell_by_shell = h.reload_one_by_one;
    float s = h.reload_one_by_one ? h.reload_start_s + g.shot.reload_empty_s : (empty ? g.shot.reload_empty_s : g.shot.reload_tactical_s);
    if (p.zombie_horde_mode) s *= 0.65f;
    p.reload_duration = p.reload_timer = std::max(0.1f, s);
    p.reload_progress = 0.01f;
    p.ads_active = false;
    p.fp_ant_reload_empty = empty;
    b.burst_left = 0u;
    b.bolt_due = false; // the bolt goes with it
    b.bolt_left = 0.0f;
    play_clip(p, empty ? kClipReloadEmpty : kClipReload, p.reload_timer);
    AudioEvent e = own_sound(p, "reload", 0.75f);
    e.is_reload_empty = empty;
    if (g.sidearm) {
        e.gadget_id = static_cast<uint16_t>(KitGadgetId::M9Sidearm);
        e.sidearm_id = c.kit.sidearm_id;
    } else {
        e.primary_weapon_id = static_cast<uint16_t>(c.gun_id);
    }
    c.sounds.push_back(std::move(e));
}

void fill_magazine(const TcHeldGun& g, bool was_empty) {
    // An empty gun has no round left in the chamber: the new magazine alone
    const int32_t most = g.shot.mag_size - (g.shot.handling.chambered_round && was_empty ? 1 : 0);
    const int32_t n = std::min(std::max(0, most - *g.loaded), *g.reserve);
    *g.loaded += n;
    *g.reserve -= n;
}

void reload_launcher(TcStep& c);

void reload(TcStep& c) {
    PlayerState& p = c.p;
    TcPlayerState& b = p.tc;
    if (!holds_gun(p)) {
        reload_launcher(c);
        return;
    }
    const TcHeldGun g = held_gun(c, p.active_slot == KitEquipSlot::Sidearm);
    if (p.reload_timer > 0.0f) {
        if (b.shell_by_shell && *g.loaded > 0 && (c.in.fire || c.in.alt_fire)) { stop_reload(p); return; }
        p.reload_timer -= c.dt;
        p.reload_progress = clamp_val(1.0f - p.reload_timer / std::max(0.05f, p.reload_duration), 0.01f, 1.0f);
        if (!b.shell_by_shell && !p.reload_long_cue_sent && p.reload_progress >= g.shot.handling.reload_threshold) {
            p.reload_long_cue_sent = true;
            fill_magazine(g, p.fp_ant_reload_empty); // in: from here on nothing takes it away again
        }
        if (p.reload_timer > 0.0f) return;
        if (b.shell_by_shell) {
            if (*g.reserve > 0 && *g.loaded < g.shot.mag_size) { ++*g.loaded; --*g.reserve; }
            if (*g.reserve > 0 && *g.loaded < g.shot.mag_size) {
                p.reload_duration = p.reload_timer = std::max(0.05f, g.shot.reload_empty_s);
                play_clip(p, kClipReload, p.reload_timer);
                AudioEvent e = own_sound(p, "reload", 0.7f);
                e.primary_weapon_id = static_cast<uint16_t>(c.gun_id);
                c.sounds.push_back(std::move(e));
                return;
            }
        } else if (!p.reload_long_cue_sent) {
            fill_magazine(g, p.fp_ant_reload_empty);
        }
        stop_reload(p);
        p.weapon_bloom_deg = p.weapon_bloom_hold_timer = 0.0f;
        return;
    }
    p.reload_progress = 0.0f;
    if (*g.reserve <= 0 || *g.loaded >= g.shot.mag_size || b.busy > 0.0f || b.vault || b.bolt_left > 0.0f || b.throw_in > 0.0f) return;
    const bool ran_dry = *g.loaded <= 0 && (c.in.fire || p.fire_cd <= 0.0f) && b.until_shot <= 0.0f && !reload_waits(c, g.shot.handling.reload_waits);
    if (c.in.reload || ran_dry) begin_reload(c, g);
}

// ---- Grenades, knife, gadgets ------------------------------------------------------------------------------------------

void throw_grenade(TcStep& c) {
    PlayerState& p = c.p;
    const TcGadgetSpec& m67 = GetTcGadgetSpec(KitGadgetId::None);
    const Vec3 eye = p.pos + Vec3{ 0.0f, p.eye_height, 0.0f };
    const Vec3 fwd = forward_from_yaw_pitch(p.yaw, p.pitch);
    GrenadeSpawnReq g;
    bool hit = false;
    float t = 1.0f;
    Vec3 n{ 0.0f, 1.0f, 0.0f };
    g.origin = pv_clamp_spawn_origin_los(c.collider, eye, eye + fwd * 0.6f + right_xz(p.yaw) * 0.15f, &hit, &t, &n);
    g.vel = fwd * m67.speed_mps + Vec3{ 0.0f, m67.speed_up_mps, 0.0f } + p.vel * m67.inherits;
    if (hit) {
        if (t <= 0.02f) g.origin = eye + n * 0.02f;
        const float into = dot(g.vel, n);
        if (into < 0.0f) g.vel = (g.vel - n * (1.35f * into)) * 0.55f;
    }
    g.team = static_cast<uint8_t>(p.team);
    g.owner_is_player = true;
    c.grenades.push_back(g);
    AudioEvent e = own_sound(p, "", 0.82f);
    e.type = SoundEventType::GrenadeThrow;
    e.pos = g.origin;
    c.sounds.push_back(std::move(e));
}

// A launcher is empty: the next round goes in by itself, or with [R] when some are left in the magazine.
void reload_launcher(TcStep& c) {
    PlayerState& p = c.p;
    TcPlayerState& b = p.tc;
    const KitGadgetId id = held_gadget(c);
    if (!IsTcLauncher(id)) {
        p.reload_timer = p.reload_progress = 0.0f;
        return;
    }
    const TcGadgetSpec& g = GetTcGadgetSpec(id, static_cast<uint8_t>(p.team));
    const size_t k = p.active_slot == KitEquipSlot::Gadget1 ? 0u : (p.active_slot == KitEquipSlot::Gadget2 ? 1u : 2u);
    const int32_t left = k == 0u ? p.gadget1_ammo : (k == 1u ? p.gadget2_ammo : p.gadget3_ammo);
    const int16_t full = static_cast<int16_t>(std::min(std::max(1, g.mag_size), left));
    int16_t& tube = b.loaded[k];
    tube = tube < 0 ? full : std::min(tube, full);
    if (p.reload_timer > 0.0f) {
        p.reload_timer -= c.dt;
        p.reload_progress = clamp_val(1.0f - p.reload_timer / std::max(0.05f, p.reload_duration), 0.01f, 1.0f);
        if (p.reload_timer > 0.0f) return;
        tube = full;
        stop_reload(p);
        return;
    }
    p.reload_progress = 0.0f;
    if (tube >= full || b.busy > 0.0f || b.vault || b.throw_in > 0.0f || (tube > 0 && !c.in.reload) || reload_waits(c, g.reload_waits)) return;
    p.reload_duration = p.reload_timer = std::max(0.3f, g.reload_s);
    p.reload_progress = 0.01f;
    p.ads_active = false;
    p.fp_ant_reload_empty = tube == 0;
    play_clip(p, tube == 0 ? kClipReloadEmpty : kClipReload, p.reload_timer);
    AudioEvent e = own_sound(p, "reload_at", 0.75f);
    e.gadget_id = static_cast<uint16_t>(id);
    if (k == 0u) e.primary_weapon_id = b.gun_above;
    e.is_reload_empty = tube == 0;
    c.sounds.push_back(std::move(e));
}

// Bags, charges, sensors, launchers, the repair tool, the paddles: when the hands are done, tc_gadgets.inl does the rest.
void use_gadget(TcStep& c, bool pressed) {
    PlayerState& p = c.p;
    TcPlayerState& b = p.tc;
    const KitGadgetId id = held_gadget(c);
    const TcGadgetSpec& torch = GetTcGadgetSpec(KitGadgetId::RepairTorch);
    b.torch_heat = std::max(0.0f, b.torch_heat - torch.cool_per_s * c.dt);
    if (b.torch_heat <= std::max(0.01f, torch.cool_enough)) b.torch_hot = false;

    const auto detonate = [&]() {
        p.pending_c4_detonate = true;
        b.busy = std::max(b.busy, 0.3f);
        play_clip(p, kClipFire, 0.4f);
    };
    if (id == KitGadgetId::C4Explosive && c.in.alt_fire && !p.alt_fire_prev) p.pending_c4_detonate = true;
    if (p.active_slot == KitEquipSlot::SpecialTool && pressed && b.busy <= 0.0f) detonate();

    if (b.out_in > 0.0f) {
        b.out_in -= c.dt;
        if (b.out_in <= 0.0f) {
            p.pending_gadget_trigger = true;
            p.pending_gadget_kind = b.out_id;
            p.pending_gadget_slot = b.out_slot;
            const bool stays = b.out_id == KitGadgetId::Defibrillator || b.out_id == KitGadgetId::Mav || b.out_id == KitGadgetId::EodBot || b.out_id == KitGadgetId::Soflam;
            b.gone = !stays; // of those three the tablet is in the hand
        }
        return;
    }
    if (b.leave && b.busy <= 0.0f) { // nothing left in the hand
        const KitEquipSlot next = TcMainSlot(b.carries);
        take_in_hand(c, next, deploy_seconds(c, next));
        return;
    }
    if (id == KitGadgetId::None || b.busy > 0.0f || b.vault || b.leave) {
        b.torch_s = 0.0f;
        return;
    }
    if (b.gone && id == KitGadgetId::AtMine) { // the next one
        take_in_hand(c, p.active_slot, deploy_seconds(c, p.active_slot));
        return;
    }
    const uint8_t slot = p.active_slot == KitEquipSlot::Gadget1 ? 1u : (p.active_slot == KitEquipSlot::Gadget2 ? 2u : 3u);
    if (id == b.steers) { // it is out there: the tablet takes over
        if (!pressed) return;
        p.pending_gadget_trigger = true;
        p.pending_gadget_kind = id;
        p.pending_gadget_slot = slot;
        b.busy = std::max(b.busy, 0.3f);
        return;
    }
    const int32_t left = slot == 1u ? p.gadget1_ammo : (slot == 2u ? p.gadget2_ammo : p.gadget3_ammo);
    const float wait = slot == 1u ? p.gadget1_cooldown : (slot == 2u ? p.gadget2_cooldown : p.gadget3_cooldown);

    if (id == KitGadgetId::RepairTorch) {
        b.torch_s = c.in.fire && !b.torch_hot ? b.torch_s + c.dt : 0.0f;
        if (b.torch_s <= 0.0f) return;
        play_clip(p, kClipLoop, 0.25f);
        p.fp_ant_fire_timer = 0.15f;
        if (b.torch_s < torch.before_s) return;
        p.repair_torch_firing = true;
        b.torch_heat += torch.heat_per_hit * torch.per_second * c.dt;
        if (b.torch_heat >= 1.0f) b.torch_hot = true;
        return;
    }
    if (IsTcLauncher(id)) {
        int16_t& tube = b.loaded[slot - 1u];
        if (pressed && left <= 0) c.sounds.push_back(own_sound(p, "weapon_dry_fire", 0.55f));
        if (!pressed || tube <= 0 || wait > 0.0f || p.reload_timer > 0.0f || b.lowers) return;
        if (GetTcGadgetSpec(id).only_locked && b.lock01 < 1.0f) return;
        --tube;
        p.pending_gadget_trigger = true;
        p.pending_gadget_kind = id;
        p.pending_gadget_slot = slot;
        p.fp_ant_fire_timer = 0.28f;
        b.busy_shooting = b.busy <= 0.0f; // the eye stays at the sight
        b.busy = std::max(b.busy, tube > 0 ? 0.12f : 0.45f);
        play_clip(p, kClipFire, 0.45f);
        return;
    }
    if (id == KitGadgetId::C4Explosive && left <= 0) { // the last charge is out: the trigger is in the hand
        if (pressed) detonate();
        return;
    }
    const bool endless = id == KitGadgetId::Defibrillator || id == KitGadgetId::MedkitBag || id == KitGadgetId::AmmoBox;
    if (wait > 0.0f || (left <= 0 && !endless) || !c.in.fire || (!pressed && id != KitGadgetId::Defibrillator)) return;
    b.out_in = id == KitGadgetId::Defibrillator ? 0.25f : std::max(0.02f, GetTcGadgetSpec(id).release_s);
    b.out_id = id;
    b.out_slot = slot;
    b.gone = false;
    b.busy = std::max(b.busy, b.out_in + 0.35f);
    p.fp_ant_fire_timer = 0.28f;
    const bool thrown = id == KitGadgetId::C4Explosive || id == KitGadgetId::MedkitBag || id == KitGadgetId::AmmoBox;
    play_clip(p, id == KitGadgetId::Defibrillator ? kClipCharge : (thrown ? kClipThrow : kClipFire), b.out_in + 0.4f);
}

void use_hands(TcStep& c) {
    PlayerState& p = c.p;
    TcPlayerState& b = p.tc;
    const bool pressed = c.in.fire && !p.fire_prev;

    // Lamp and laser
    const bool laser = HandHasLaser(c.kit, p.active_slot), lamp = HandHasLight(c.kit, p.active_slot);
    if ((c.in.toggle_commo_t || c.in.toggle_laser) && (laser || lamp)) {
        if (laser) p.laser_sight_enabled = !p.laser_sight_enabled;
        if (lamp) b.light = !b.light;
        c.sounds.push_back(own_sound(p, "attach_light_toggle", 0.6f));
    }

    if (b.raise) {
        b.raise = false;
        take_in_hand(c, p.active_slot, deploy_seconds(c, p.active_slot));
    }

    // A grenade: [G] pulls the pin, whatever is in hand, and throws when the key is let go
    const TcGadgetSpec& m67 = GetTcGadgetSpec(KitGadgetId::None);
    const bool in_hand = p.active_slot == KitEquipSlot::Grenade;
    b.holds = b.throw_in > m67.release_s && b.throw_in - c.dt <= m67.release_s && (c.in.grenade_held || (in_hand && c.in.fire));
    if (b.holds) {
        p.fp_ant_action_timer += c.dt; // all of it waits
        p.grenade_cd += c.dt;
        b.busy += c.dt;
    } else if (b.throw_in > 0.0f) {
        b.throw_in -= c.dt;
        if (b.throw_in <= 0.0f && p.grenades > 0u) {
            --p.grenades;
            b.gone = true;
            throw_grenade(c);
            p.fp_ant_fire_timer = 0.28f;
        }
    } else if ((c.in.throw_grenade_g || (in_hand && pressed)) && p.grenades > 0u && p.grenade_cd <= 0.0f && !b.vault && b.out_in <= 0.0f && !b.in_the_air &&
               !(b.on_the_ground && b.stance_left > 0.0f)) {
        stop_reload(p);
        p.ads_active = false;
        b.throw_in = std::max(0.02f, m67.pull_s + m67.release_s);
        b.gone = false;
        const float all = b.throw_in + kThrownSec;
        b.busy = std::max(b.busy, all);
        p.grenade_cd = all + 0.1f;
        play_clip(p, kClipThrow, all);
    }
    if (in_hand && p.grenades == 0u && b.busy <= 0.0f) take_in_hand(c, KitEquipSlot::Primary, deploy_seconds(c, KitEquipSlot::Primary));

    // The knife: [F] stabs and goes back to the gun. Held down it keeps the knife in hand, and so does slot 6
    const TcGadgetSpec& blade = GetTcGadgetSpec(KitGadgetId::Knife);
    const auto slash = [&]() {
        p.knife_swing_cd = kKnifeSwingSec;
        p.knife_strike_timer = std::max(0.02f, blade.release_s);
        play_clip(p, kClipFire, kKnifeClipSec);
        AudioEvent e = own_sound(p, "knife_slash", 0.85f);
        e.gadget_id = static_cast<uint16_t>(KitGadgetId::Knife);
        e.pos = p.pos + Vec3{ 0.0f, p.eye_height, 0.0f } + forward_from_yaw_pitch(p.yaw, p.pitch) * 0.65f;
        c.sounds.push_back(std::move(e));
    };
    if (c.in.toggle_freecam_f && !b.vault && KnifeIsFree(p) && b.throw_in <= 0.0f && b.out_in <= 0.0f && !b.in_the_air && !(b.on_the_ground && b.stance_left > 0.0f)) {
        if (p.active_slot != KitEquipSlot::Knife) {
            b.stab = true;
            b.before_stab = p.active_slot;
            b.busy = 0.0f;
            take_in_hand(c, KitEquipSlot::Knife, 0.0f, true);
        }
        slash();
        b.busy = std::max(b.busy, kKnifeSwingSec);
    } else if (p.active_slot == KitEquipSlot::Knife && pressed && KnifeIsFree(p) && b.busy <= 0.0f) {
        slash();
    }
    if (b.stab && p.knife_swing_cd <= 0.0f) {
        b.stab = false;
        if (!c.in.melee_held) take_in_hand(c, b.before_stab, 0.6f * deploy_seconds(c, b.before_stab));
    }
    if (p.knife_strike_timer > 0.0f) {
        p.knife_strike_timer = std::max(0.0f, p.knife_strike_timer - c.dt);
        if (p.knife_strike_timer <= 0.0f) {
            p.pending_gadget_trigger = true;
            p.pending_gadget_kind = KitGadgetId::Knife;
            p.pending_gadget_slot = 6u;
        }
    }

    use_gadget(c, pressed);
}

// ---- Shooting ----------------------------------------------------------------------------------------------------------

// A sight helps as soon as it is up, and no longer once it is halfway down
bool sight_counts(const PlayerState& p) { return p.ads_active ? p.tc.zoom >= 1.0f : p.tc.zoom > 0.5f; }

TcEvaluatedSpreadResult spread_now(const TcStep& c, const TcWeaponBallisticSpec& spec, const KitLoadoutSelection& sel) {
    const PlayerState& p = c.p;
    const TcPlayerState& b = p.tc;
    const float pace = std::sqrt(p.vel.x * p.vel.x + p.vel.z * p.vel.z) / std::max(0.1f, b.move->speed[std::min<uint8_t>(b.stance, 2u)]);
    TcEvaluatedSpreadResult s = EvalTcGunSpreadCone(spec, sel, sight_counts(p), p.crouched, p.prone, pace > 0.05f, !p.grounded, p.sprinting,
        p.laser_sight_enabled, b.resting, pace, ShakenShare(p.suppression, *b.soldier), b.vault != nullptr);
    WidenByShake(b.feel, s.cone);
    return s;
}

// Whatever is in hand: the spread gets smaller again and the view comes back from the last kick.
void settle_gun(TcStep& c, const TcWeaponBallisticSpec& spec, const KitLoadoutSelection& sel) {
    SettleGun(feel_of(c.p), spread_now(c, spec, sel), spec.handling, c.dt);
    show_feel(c.p);
    if (c.p.weapon_bloom_hold_timer <= 0.0f) c.p.burst_shot_count = 0u;
}

// interval: s until the next round can follow
void fire_once(TcStep& c, const TcHeldGun& g, float interval) {
    PlayerState& p = c.p;
    TcPlayerState& b = p.tc;
    const TcGunHandling& h = g.shot.handling;
    const TcEvaluatedSpreadResult s = spread_now(c, *g.spec, g.sel);
    const float cone = clamp_val(p.weapon_bloom_deg, s.cone.min_angle_deg, std::max(s.cone.min_angle_deg, s.cone.max_angle_deg));
    --*g.loaded;
    ++p.burst_shot_count;

    const Vec3 eye = p.pos + Vec3{ 0.0f, p.eye_height, 0.0f };
    const float yaw = wrap_angle(p.yaw + p.sniper_sway_yaw + p.recoil_cam_yaw);
    const float pitch = clamp_val(p.pitch + p.sniper_sway_pitch + p.recoil_cam_pitch, -1.5f, 1.5f);
    const Vec3 fwd = forward_from_yaw_pitch(yaw, pitch);
    const Vec3 rgt = right_xz(yaw);
    const Vec3 up = normalize(cross(fwd, rgt));
    const auto within = [&](const Vec3& around, float deg) {
        const float r1 = pv_next_f01(c.rng), r2 = pv_next_f01(c.rng);
        return WithinCone(around, deg, r1, r2);
    };
    const Vec3 dir = within(fwd, cone);

    // Bullets leave from the eye, so they go where the cross points at any distance
    bool hit = false;
    float t = 1.0f;
    Vec3 n{ 0.0f, 1.0f, 0.0f };
    Vec3 from = pv_clamp_spawn_origin_los(c.collider, eye, eye + fwd * 0.6f, &hit, &t, &n);
    if (hit && t <= 0.02f) from = eye + n * 0.02f;
    const PlayerWeaponDef& look = kPlayerWeapons[p.weapon_idx];
    const uint32_t pellets = std::max(1u, g.shot.pellets_per_shot);
    const float pellet_cone = pellets > 1u ? (h.has_pellet_cone ? h.pellet_cone.min_angle_deg : 0.0f) : 0.0f;
    for (uint32_t k = 0u; k < pellets; ++k) {
        ProjectileSpawnReq r;
        r.origin = from;
        r.vel = (pellet_cone > 0.0f ? within(dir, pellet_cone) : dir) * g.shot.muzzle_speed_mps;
        r.color = look.tracer_color;
        r.damage = r.start_damage = g.shot.start_damage;
        r.end_damage = g.shot.end_damage;
        r.falloff_start_m = g.shot.falloff_start_m;
        r.falloff_end_m = g.shot.falloff_end_m;
        r.gravity = g.shot.gravity_mps2;
        r.max_life = g.shot.time_to_live_s;
        r.thickness = g.sidearm ? 0.009f : look.tracer_thickness;
        r.intensity = look.tracer_intensity * (g.shot.is_silenced ? 0.5f : 1.0f);
        r.team = static_cast<uint8_t>(p.team);
        r.weapon_type = g.sidearm ? 0u : (h.default_mode == 3u ? 3u : 0u);
        r.owner_is_player = true;
        r.arm = g.sidearm ? TcArm{ TcArmKind::Sidearm, c.kit.sidearm_id } : TcArm{ TcArmKind::Gun, static_cast<uint8_t>(c.gun_id) };
        r.report = k == 0u ? (g.shot.is_silenced ? 2u : 1u) : 0u;
        c.shots.push_back(r);
    }

    {
        const float r1 = pv_next_f01(c.rng), r2 = pv_next_f01(c.rng);
        KickGun(feel_of(p), s, b.fresh_pull, interval, r1, r2);
        show_feel(p);
        b.fresh_pull = false;
    }
    p.weapon_recoil = std::min(1.0f, p.weapon_recoil + clamp_val(deg_to_rad(s.recoil_pitch_deg) * 12.0f, 0.04f, 0.45f));
    p.fp_ant_fire_timer = 0.2f;
    p.muzzle_flash_timer = g.shot.hides_flash ? 0.02f : 0.05f;
    p.fired_suppressed_this_tick = g.shot.is_silenced;
    p.fired_loud_this_tick = !g.shot.is_silenced;

    if (!(p.ads_blend > 0.3f && g.sight->breath_control)) {
        const float ads = p.ads_blend;
        ParticleSpawnReq mf;
        mf.pos = eye + dir * lerp(0.95f, 1.38f, ads) + rgt * lerp(0.2f, 0.02f, ads) - up * lerp(0.14f, 0.18f, ads);
        mf.vel = dir * 4.5f;
        mf.color = { 1.0f, 0.74f, 0.36f, lerp(0.84f, 0.36f, ads) * (g.shot.hides_flash ? 0.3f : 1.0f) };
        mf.size = lerp(0.36f, 0.12f, ads) * (g.shot.hides_flash ? 0.4f : 1.0f) * (g.sidearm ? 0.6f : 1.0f);
        mf.life = lerp(0.052f, 0.030f, ads);
        mf.type = ParticleType::MuzzleFlash;
        mf.emissive = lerp(2.6f, 1.15f, ads) * (g.shot.hides_flash ? 0.3f : 1.0f);
        c.particles.push_back(mf);
    }

    AudioEvent e = own_sound(p, "", 0.9f);
    e.pos = from;
    e.silenced = g.shot.is_silenced;
    e.barrel = static_cast<uint8_t>(g.sel.barrel);
    if (g.sidearm) {
        e.sound_name = "pistol_m9";
        e.gadget_id = static_cast<uint16_t>(KitGadgetId::M9Sidearm);
        e.sidearm_id = c.kit.sidearm_id;
    } else {
        e.primary_weapon_id = static_cast<uint16_t>(c.gun_id);
        const bool bolt = h.default_mode == 3u;
        if (g.shot.is_silenced) e.sound_name = bolt ? "sniper_suppressed" : "rifle_suppressed";
        else e.type = bolt ? SoundEventType::SniperShot : SoundEventType::RifleShot;
    }
    c.sounds.push_back(std::move(e));

    if (h.default_mode >= 3u && !g.sidearm) b.bolt_due = *g.loaded > 0;
}

void shoot(TcStep& c) {
    PlayerState& p = c.p;
    TcPlayerState& b = p.tc;
    if (!holds_gun(p)) {
        b.burst_left = 0u;
        b.until_shot = 0.0f;
        p.fire_cd = 0.0f;
        if (c.in.toggle_ordnance_v) change_bolt(c);
        settle_gun(c, GadgetGunSpec(held_gadget(c), static_cast<uint8_t>(p.team)), KitLoadoutSelection{});
        return;
    }
    const TcHeldGun g = held_gun(c, p.active_slot == KitEquipSlot::Sidearm);
    const TcGunHandling& h = g.shot.handling;
    settle_gun(c, *g.spec, g.sel);

    // [V]: the next way of firing this gun has
    if (c.in.toggle_ordnance_v && b.burst_left == 0u && p.reload_timer <= 0.0f) {
        for (uint8_t k = 1u; k < 5u; ++k) {
            const uint8_t m = static_cast<uint8_t>((g.mode + k) % 5u);
            if (((h.fire_modes >> m) & 1u) == 0u) continue;
            p.tc.ModeOf(c.kit, g.sidearm) = m;
            c.sounds.push_back(own_sound(p, "attach_light_toggle", 0.55f)); // the selector's click
            break;
        }
    }

    // The bolt or the pump, once the trigger is let go where TC wants that
    if (!g.sidearm && b.bolt_due && b.bolt_left <= 0.0f && b.busy <= 0.0f && p.reload_timer <= 0.0f && !bolt_waits(c, h)) {
        b.bolt_due = false;
        b.aim_again = !h.back_to_sight && !h.straight_pull && c.in.alt_fire;
        b.bolt_left = std::max(0.05f, h.bolt_delay_s + h.bolt_time_s);
        play_clip(p, kClipBolt, b.bolt_left);
        AudioEvent e = own_sound(p, "sniper_bolt", 0.68f);
        e.primary_weapon_id = static_cast<uint16_t>(c.gun_id);
        c.sounds.push_back(std::move(e));
    }
    b.bolt_left = std::max(0.0f, b.bolt_left - c.dt);

    const bool fire = c.in.fire && !b.lowers, pressed = fire && !p.fire_prev;
    b.since_pull = pressed ? 0.0f : std::min(9.0f, b.since_pull + c.dt);
    if (pressed || p.reload_timer > 0.0f) b.fresh_pull = true;
    b.until_shot = std::max(-c.dt, b.until_shot - c.dt);
    const bool ready = b.busy <= 0.0f && p.reload_timer <= 0.0f && !b.vault && !(b.on_the_ground && b.stance_left > 0.0f) && b.bolt_left <= 0.0f && (g.sidearm || !b.bolt_due);
    if (!ready || b.lowers) b.burst_left = 0u;
    if (*g.loaded <= 0) {
        b.burst_left = 0u;
        if (pressed && *g.reserve <= 0 && ready) c.sounds.push_back(own_sound(p, "weapon_dry_fire", 0.55f));
    }
    const float interval = 60.0f / std::max(30.0f, g.mode == 1u && h.burst_rpm > 0.0f ? h.burst_rpm : g.shot.rate_of_fire_rpm);
    for (int k = 0; k < 6 && ready && *g.loaded > 0 && b.until_shot <= 0.0f; ++k) {
        if (g.mode == 0u) {
            if (!fire) break;
        } else if (g.mode == 1u) {
            if (b.burst_left == 0u) {
                if (b.since_pull > 0.12f) break;
                b.burst_left = std::max<uint8_t>(1u, h.burst_rounds);
                b.since_pull = 9.0f;
            }
            --b.burst_left;
        } else {
            if (b.since_pull > 0.12f) break; // a pull just before the gun is ready still counts
            b.since_pull = 9.0f;
        }
        fire_once(c, g, interval);
        // Bursts: a short rest after the last round, as long as in automatic fire
        b.until_shot += g.mode == 1u && b.burst_left == 0u ? std::max(interval, 1.6f * 60.0f / std::max(30.0f, g.shot.rate_of_fire_rpm)) : interval;
        if (g.mode >= 3u) break;
    }
    if (b.until_shot < 0.0f && !fire) b.until_shot = 0.0f;
    p.fire_cd = std::max(0.0f, b.until_shot);
}

// ---- Moving ------------------------------------------------------------------------------------------------------------

// Looks for something in front that a soldier goes over or climbs onto.
bool find_vault(TcStep& c, const Vec3& dir, bool running) {
    PlayerState& p = c.p;
    TcPlayerState& b = p.tc;
    if (!c.collider) return false;
    const StaticCollider& col = *c.collider;
    const TcMovementRules& m = *b.move;
    const Vec3 up{ 0.0f, 1.0f, 0.0f };
    const float reach = running ? std::max(1.2f, m.over_low.distance * 0.95f) : 1.2f;
    float near_m = 1e9f;
    for (const float h : { 0.40f, 0.60f, 0.80f, 1.00f, 1.18f }) {
        float t = 0.0f;
        Vec3 n{};
        if (col.RaycastSegment(p.pos + up * h, p.pos + up * h + dir * reach, t, n) && n.y < 0.6f) near_m = std::min(near_m, t * reach);
    }
    if (near_m > reach) return false;
    // How far there is room for the upper body
    float over = 1.75f;
    float open_m = near_m + 2.6f;
    {
        float t = 0.0f;
        Vec3 n{};
        if (col.RaycastSegment(p.pos + up * 0.3f, p.pos + up * over, t, n)) { // he would go through the roof
            over = 1.3f;
            if (!p.crouched || col.RaycastSegment(p.pos + up * 0.3f, p.pos + up * over, t, n)) return false;
        }
        if (col.RaycastSegment(p.pos + up * over, p.pos + up * over + dir * open_m, t, n)) open_m *= t;
    }
    if (open_m < near_m + 0.5f) return false;

    // Its shape along the way
    const auto height_at = [&](float d) {
        const Vec3 a = p.pos + dir * d + up * over;
        float t = 0.0f;
        Vec3 n{};
        float solid = col.RaycastSegment(a, a - up * (over + 2.2f), t, n) ? over - t * (over + 2.2f) : -9.0f;
        float floor = 0.0f; // also those that only soldiers feel
        if (col.SampleWalkableSurface(a.x, a.z, a.y, 0.0f, floor)) solid = std::max(solid, floor - p.pos.y);
        const float ground = c.terrain.valid() ? sample_terrain_exact(c.terrain, a.x, a.z) - p.pos.y : -9.0f;
        return ground > -2.2f && ground < over ? std::max(solid, ground) : solid; // rocks go on below the ground
    };
    float top = 0.0f, far_m = -1.0f;
    float ledge = 0.0f; // the first half metre of it, which is what he climbs onto: a wall may stand behind
    for (float d = near_m + 0.02f; d < near_m + 1.45f; d += d < near_m + 0.1f ? 0.03f : 0.07f) {
        const float y = height_at(d);
        if (y > 0.34f) top = std::max(top, y);
        else if (top > 0.0f) { far_m = d; break; }
        if (d < near_m + 0.5f) ledge = top;
    }
    if (top < 0.36f) return false;
    const auto free_at = [&](float d, float y, float height) {
        Vec3 at = p.pos + dir * d + up * y;
        const Vec3 was = at;
        if (col.ResolveCircleXZ(at, 0.26f, height) && distance_sq(at, was) > 0.05f * 0.05f) return false;
        float ceiling = 0.0f;
        return !col.SampleCeilingAbove(at.x, at.z, at.y + 0.3f, height + 0.5f, ceiling) || at.y + height + 0.04f < ceiling;
    };
    // Where he cannot stand up afterwards he stays crouched
    bool low_roof = false;
    const auto room_at = [&](float d, float y, float edge) {
        float t = 0.0f;
        Vec3 n{};
        // A thin wall that leans was measured somewhere along its height only
        if (col.RaycastSegment(p.pos + up * (edge + 0.25f), p.pos + dir * d + up * (edge + 0.25f), t, n)) return false;
        for (const float h : { top + 0.25f, top + 1.0f }) {
            if (col.CrossesSoldierWall(p.pos + up * h, p.pos + dir * d + up * h)) return false; // TC's invisible walls
        }
        low_roof = !free_at(d, y, 1.72f);
        return !low_roof || free_at(d, y, 1.25f);
    };

    const TcSpecialMove* move = nullptr;
    float along = 0.0f, end_y = 0.0f;
    if (far_m > 0.0f && far_m - near_m < 1.0f) {
        const bool low = running && top <= m.over_low.height * m.over_low.height_scale[1] + 0.05f;
        if (low || top <= m.over_high.height * m.over_high.height_scale[1] + 0.05f) {
            const TcSpecialMove& way = low ? m.over_low : m.over_high;
            for (const float extra : { low ? 1.1f : 0.7f, 0.45f }) {
                const float land = far_m + extra;
                float y = height_at(land);
                if (y < -1.6f) { // over a balustrade into the deep: his path ends in the air and he falls from there
                    const Vec3 at = p.pos + dir * land;
                    float floor = 0.0f;
                    const float ground = c.terrain.valid() && !c.terrain.is_open_at(at.x, at.z) ? sample_terrain_exact(c.terrain, at.x, at.z) - p.pos.y : -9.0f;
                    if (ground < -4.0f && !(col.SampleWalkableFootprint(at.x, at.z, p.pos.y, 0.0f, 0.24f, floor) && floor > p.pos.y - 8.0f)) continue;
                    y = -0.8f;
                }
                if (land + 0.3f > open_m || y > std::max(0.6f, top - 0.1f) || !room_at(land, y, top)) continue;
                move = &way;
                along = land;
                end_y = y;
                break;
            }
        }
    }
    if (!move && ledge <= m.up_high.height * m.up_high.height_scale[1] + 0.08f) {
        const float land = near_m + 0.38f, y = height_at(land);
        if (land + 0.25f < open_m && y > 0.36f && std::abs(y - ledge) < 0.25f && room_at(land, y, ledge)) {
            move = &m.up_high;
            top = ledge;
            along = land;
            end_y = y;
        }
    }
    if (!move || move->path.size() < 2u) return false;
    for (float d = near_m; d < along; d += 0.15f) { // held from both sides: a slit that his body does not fit through
        Vec3 at = p.pos + dir * d + up * (top + 0.12f);
        if (col.ResolveCircleXZ(at, 0.26f, 0.9f) && col.ResolveCircleXZ(at, 0.24f, 0.9f)) return false;
    }
    float highest = 0.01f, longest = 0.01f;
    for (const TcSpecialMove::Point& q : move->path) {
        highest = std::max(highest, q.at.y);
        longest = std::max(longest, q.at.z);
    }
    b.vault = move;
    b.vault_t = 0.0f;
    b.vault_from = p.pos;
    b.vault_dir = dir;
    b.vault_up = (top + (move == &m.up_high ? 0.04f : 0.18f)) / highest;
    b.vault_along = along / longest;
    b.vault_end_y = end_y;
    b.vaulted = true;
    const uint8_t after = low_roof ? 1u : 0u;
    if (b.stance != after) {
        b.eye_from = p.eye_height;
        b.eye_t = 0.0f;
        b.eye_s = 0.083f;
    }
    b.stance = after;
    b.stance_left = 0.0f;
    p.prone = false;
    p.crouched = low_roof;
    p.ads_active = false;
    p.grounded = false;
    p.peak_fall_speed = 0.0f;
    if (!p.tc.shell_by_shell && p.reload_timer > 0.0f && !p.reload_long_cue_sent) stop_reload(p);
    c.sounds.push_back(own_sound(p, "vault_mantle", 0.8f));
    return true;
}

void vault(TcStep& c) {
    PlayerState& p = c.p;
    TcPlayerState& b = p.tc;
    const float whole = b.vault->Duration();
    const Vec3 before = p.pos;
    b.vault_t += c.dt;
    const float t = std::min(b.vault_t, whole);
    const Vec3 at = b.vault->At(t);
    // The path ends at the height it started from; the ground on the other side may be higher or lower
    const float u = saturate((t - 0.45f * whole) / (0.55f * whole));
    const float path_y = at.y * b.vault_up;
    const float y = b.vault == &b.move->up_high ? path_y : std::max(path_y, 0.0f) * (1.0f - u * u) + b.vault_end_y * u * u;
    p.pos = b.vault_from + b.vault_dir * (at.z * b.vault_along) + Vec3{ 0.0f, y, 0.0f };
    p.vel = c.dt > 1e-5f ? (p.pos - before) * (1.0f / c.dt) : Vec3{};
    b.busy = std::max(b.busy, b.move->sprint_recover_s);
    if (b.vault_t < whole) return;
    p.vel = b.vault_dir * (b.vault == &b.move->over_low ? 4.5f : 2.2f);
    p.pos = b.vault_from + b.vault_dir * (b.vault->path.back().at.z * b.vault_along) + Vec3{ 0.0f, b.vault_end_y + 0.03f, 0.0f };
    b.vault = nullptr;
    p.peak_fall_speed = 0.0f;
}

// From the sky to the ground after deploying at a radio beacon: falling, until [SPACE] opens the parachute.
void descend(TcStep& c) {
    PlayerState& p = c.p;
    TcPlayerState& b = p.tc;
    constexpr float kFreeFall = 55.0f; // m/s, assumed
    const TcMovementRules& m = *b.move;
    const float half_x = c.terrain.valid() ? c.terrain.world_size_x * 0.485f : 500.0f;
    const float half_z = c.terrain.valid() ? c.terrain.world_size_z * 0.485f : 500.0f;
    if (c.in.jump && !b.jump_before && !b.canopy_open && p.vel.y < -1.0f) {
        b.canopy_open = true;
        b.canopy_yaw = p.yaw;
        b.canopy_turn = 0.0f;
        c.sounds.push_back(own_sound(p, "parachute_open", 0.9f));
    }
    b.jump_before = c.in.jump;
    b.canopy = b.canopy_open ? std::min(1.0f, b.canopy + c.dt / m.canopy_opens_s) : 0.0f;
    const float f = clamp_val(c.in.move_forward, -1.0f, 1.0f), r = clamp_val(c.in.move_right, -1.0f, 1.0f);
    if (b.canopy_open) { // the keys turn it, and whoever hangs from it turns along
        b.canopy_turn += (r * deg_to_rad(m.canopy_turns_deg) * b.canopy - b.canopy_turn) * saturate(c.dt * 3.0f);
        b.canopy_yaw = wrap_angle(b.canopy_yaw + b.canopy_turn * c.dt);
        p.yaw = wrap_angle(p.yaw + b.canopy_turn * c.dt);
    }
    const float along = b.canopy_open ? b.canopy_yaw : p.yaw;
    const Vec3 fwd = forward_xz(along), rgt = right_xz(along);
    const float ahead = b.canopy_open ? 2.5f + (f > 0.0f ? 4.5f : 2.5f) * f : 6.0f * std::max(0.0f, f);
    const Vec3 want = fwd * ahead + rgt * (b.canopy_open ? 0.0f : r * 4.0f);
    const float k = saturate(c.dt * 1.6f);
    p.vel.x += (want.x - p.vel.x) * k;
    p.vel.z += (want.z - p.vel.z) * k;
    p.vel.y = std::max(p.vel.y - 9.81f * (1.0f - b.canopy) * c.dt, -kFreeFall);
    if (b.canopy > 0.0f) p.vel.y += (-m.canopy_falls - p.vel.y) * saturate(c.dt * 5.0f * b.canopy);
    p.grounded = p.sprinting = false;
    p.parachuting = b.canopy > 0.05f;
    p.can_deploy_parachute = !b.canopy_open;
    p.peak_fall_speed = b.canopy > 0.6f ? 0.0f : std::max(p.peak_fall_speed, -p.vel.y);
    p.move_speed_norm = 0.0f;
    float speed = 0.0f;
    move_and_land(c.dt, c.in, c.terrain, c.collider, p, c.vehicles, c.rng, c.particles, c.sounds, fwd, rgt, half_x, half_z, speed, nullptr, c.people);
    if (!p.grounded) return;
    b.in_the_air = b.canopy_open = false;
    b.canopy = 0.0f;
    p.parachuting = p.can_deploy_parachute = false;
}

void walk(TcStep& c) {
    PlayerState& p = c.p;
    TcPlayerState& b = p.tc;
    const TcMovementRules& m = *b.move;
    const Vec3 fwd = forward_xz(p.yaw), rgt = right_xz(p.yaw);
    const float half_x = c.terrain.valid() ? c.terrain.world_size_x * 0.485f : 500.0f;
    const float half_z = c.terrain.valid() ? c.terrain.world_size_z * 0.485f : 500.0f;
    p.swimming = p.parachuting = p.can_deploy_parachute = p.airborne_eject = p.on_ladder = false;
    p.active_ladder_idx = -1;
    b.vaulted = false;
    b.since_jump = std::min(9.0f, b.since_jump + c.dt);
    b.since_land = std::min(9.0f, b.since_land + c.dt);
    if (b.in_the_air) {
        descend(c);
        return;
    }

    if (b.vault) {
        vault(c);
        p.sprinting = false;
        p.move_speed_norm = 0.5f;
        return;
    }
    const float below = p.pos.y - sample_player_foot_support_y(c.terrain, c.collider, p.pos.x, p.pos.z, p.pos.y, 1.15f);
    if (below > 0.25f) p.grounded = false;
    const bool jumps = c.in.jump && !b.jump_before;
    b.jump_before = c.in.jump;
    if (!p.grounded && p.vel.y < -4.0f && below > 8.0f) { // off a roof: everybody has a parachute
        p.can_deploy_parachute = true;
        if (jumps) {
            b.jump_before = false;
            b.in_the_air = true;
            descend(c);
            return;
        }
    }

    float f = clamp_val(c.in.move_forward, -1.0f, 1.0f), r = clamp_val(c.in.move_right, -1.0f, 1.0f);
    const bool wants = f * f + r * r > 1e-4f;
    // Aiming, shooting, the knife and turning round all end a sprint
    const bool run = c.in.sprint && f > 0.5f && b.stance == 0u && b.stance_left <= 0.0f && !c.in.alt_fire && !p.ads_active && !(c.in.fire && holds_gun(p) && p.reload_timer <= 0.0f) &&
                     !b.stab && b.throw_in <= 0.0f && p.ads_blend < 0.3f;
    const int s = b.stance_left > 0.0f && b.on_the_ground ? 2 : b.stance;
    const bool aloft = !p.grounded && (b.since_jump < 2.0f || below > 0.5f); // jumping or falling, not only a step down
    Vec3 want{};
    float gain = m.gain[s];
    if (wants) {
        const float len = std::max(1.0f, std::sqrt(f * f + r * r));
        f /= len;
        r /= len;
        if (aloft) {
            const float v = m.air_speed * (run ? m.air_sprint : 1.0f);
            want = fwd * (f * v * (f >= 0.0f ? 1.0f : m.air_back)) + rgt * (r * v * m.air_side);
            gain = m.air_gain;
        } else if (run) {
            const Vec3 dir = normalize(fwd * std::max(f, 0.3f) + rgt * (r * 0.6f), fwd);
            const float boost = ((b.perks >> static_cast<uint32_t>(TcSpecialization::Sprint)) & 1u) != 0u ? 1.1f : 1.0f;
            want = dir * (m.speed[0] * m.sprint * boost);
            gain = m.sprint_gain;
        } else {
            want = fwd * (f * m.speed[s] * (f >= 0.0f ? 1.0f : m.back[s])) + rgt * (r * m.speed[s] * m.side[s]);
            if (p.ads_blend > 0.01f && holds_gun(p)) {
                want = want * lerp(1.0f, SightViewFor(c.kit, p.kit, static_cast<uint8_t>(p.team), p.active_slot == KitEquipSlot::Sidearm).move_mult, p.ads_blend);
            }
        }
    }
    if (b.resting) want = {};

    if (b.dive_t >= 0.0f) {
        const float t0 = b.dive_t, t1 = std::min(m.dive.Duration(), b.dive_t + c.dt);
        const float v = (m.dive.At(t1).z - m.dive.At(t0).z) / std::max(1e-4f, t1 - t0);
        const Vec3 along = normalize(Vec3{ p.vel.x, 0.0f, p.vel.z }, fwd);
        p.vel.x = along.x * v;
        p.vel.z = along.z * v;
        b.dive_t = t1 >= m.dive.Duration() - 1e-4f ? -1.0f : t1;
    } else {
        const float per_tick = p.grounded ? gain : m.air_gain;
        if (wants && !b.resting) {
            const float k = 1.0f - std::pow(1.0f - clamp_val(per_tick, 0.01f, 0.95f), c.dt * 30.0f);
            const float had = std::sqrt(p.vel.x * p.vel.x + p.vel.z * p.vel.z), along = p.vel.x * want.x + p.vel.z * want.z, asked = length(want);
            p.vel.x += (want.x - p.vel.x) * k;
            p.vel.z += (want.z - p.vel.z) * k;
            // Too fast for what the keys ask for, as on the belly after a leap: they brake as if they had let go
            const float has = std::sqrt(p.vel.x * p.vel.x + p.vel.z * p.vel.z), least = std::max(asked, had - m.brake[s] * c.dt);
            if (p.grounded && had > asked && along > 0.7f * had * asked && has < least && has > 0.01f) {
                p.vel.x *= least / has;
                p.vel.z *= least / has;
            }
        } else if (p.grounded) {
            const float v = std::sqrt(p.vel.x * p.vel.x + p.vel.z * p.vel.z);
            const float left = v > 1e-4f ? std::max(0.0f, v - m.brake[s] * c.dt) / v : 0.0f;
            p.vel.x *= left;
            p.vel.z *= left;
        }
    }

    if (c.in.jump && p.grounded && b.stance != 2u && b.stance_left <= 0.0f && b.since_jump > 0.25f) {
        const Vec3 dir = wants && f > 0.1f ? normalize(Vec3{ want.x, 0.0f, want.z }, fwd) : fwd;
        const bool running = p.sprinting || std::sqrt(p.vel.x * p.vel.x + p.vel.z * p.vel.z) > 4.8f;
        if (find_vault(c, dir, running)) return;
        // Hopping about gets lower every time
        const float share = b.since_jump < m.jump_penalty_s ? lerp(m.jump_penalty, 1.0f, b.since_jump / m.jump_penalty_s) : 1.0f;
        p.vel.y = std::sqrt(2.0f * 9.81f * m.jump_height * share);
        p.grounded = false;
        p.peak_fall_speed = 0.0f;
        b.since_jump = 0.0f;
        c.sounds.push_back(own_sound(p, "stance_change", 0.6f));
        c.sounds.push_back(own_sound(p, "jump", 1.0f));
    }
    p.vel.y -= 9.81f * c.dt;
    if (!p.grounded && p.vel.y < 0.0f) p.peak_fall_speed = std::max(p.peak_fall_speed, -p.vel.y);

    const bool was_down = p.grounded;
    const float fell = p.peak_fall_speed;
    float speed = 0.0f;
    b.pushes = { p.vel.x, 0.0f, p.vel.z };
    move_and_land(c.dt, c.in, c.terrain, c.collider, p, c.vehicles, c.rng, c.particles, c.sounds, fwd, rgt, half_x, half_z, speed, nullptr, c.people);
    if (!was_down && p.grounded && (fell > 2.0f || b.since_jump < b.since_land)) b.since_land = 0.0f;
    p.landing_dip = 0.0f; // the arms' clip does that
    p.sprinting = run && speed > m.speed[0] + 0.4f;
    if (p.sprinting) b.busy = std::max(b.busy, m.sprint_recover_s);
    p.move_speed_norm = clamp_val(speed / (m.speed[0] * m.sprint), 0.0f, 1.0f);

    // Bobbing and footsteps
    if (p.grounded && speed > 0.4f) {
        p.weapon_bob_phase = std::fmod(p.weapon_bob_phase + speed * c.dt * 1.35f, 1000.0f);
        p.weapon_bob = std::sin(p.weapon_bob_phase) * clamp_val(speed / 6.5f, 0.0f, 1.0f) * (1.0f - 0.75f * p.ads_blend);
        b.step_m += speed * c.dt;
        const float stride = p.prone ? 0.95f : (p.sprinting ? 1.95f : (p.crouched ? 1.2f : 1.55f));
        if (b.step_m >= stride) {
            b.step_m = std::fmod(b.step_m, stride);
            const uint8_t mat = c.terrain.detect_ground_material(p.pos.x, p.pos.z, p.pos.y, 0.0f);
            AudioEvent e = own_sound(p, p.prone ? "prone_crawl" : ground_material_step_clip(mat, p.sprinting), p.sprinting ? 0.98f : (p.crouched ? 0.6f : 0.84f));
            e.tc_surface = b.ground;
            c.sounds.push_back(std::move(e));
        }
    } else {
        p.weapon_bob *= std::exp(-10.0f * c.dt);
    }
}

// A takedown has them: the scene moves body, hands and eyes. Whoever attacks does it with the knife and takes the old
// item in hand again afterwards.
void in_a_scene(TcStep& c) {
    PlayerState& p = c.p;
    TcPlayerState& b = p.tc;
    if (b.scene == 1u && p.active_slot != KitEquipSlot::Knife) {
        b.stab = true;
        b.before_stab = p.active_slot;
        take_in_hand(c, KitEquipSlot::Knife, 0.0f, true);
    }
    stop_reload(p);
    b.vault = nullptr;
    b.dive_t = -1.0f;
    b.stance = 0u;
    b.stance_left = 0.0f;
    b.on_the_ground = b.resting = b.gone = b.leave = b.holds = false;
    b.throw_in = b.out_in = b.torch_s = 0.0f;
    b.burst_left = 0u;
    b.zoom = b.nears = 0.0f;
    b.busy = 0.0f;
    p.crouched = p.prone = p.sprinting = false;
    p.eye_height = b.move ? b.move->eye[0] : 1.6f;
    p.ads_active = false;
    p.ads_blend = 0.0f;
    p.vel = {};
    p.move_speed_norm = 0.0f;
    p.knife_swing_cd = p.knife_strike_timer = 0.0f;
    p.fp_ant_action_timer = p.fp_ant_fire_timer = p.fp_ant_sprint_blend = 0.0f;
    p.grounded = true;
    p.fire_prev = p.alt_fire_prev = true;
}

// One tick of the player on foot.
void tc_on_foot(TcStep& c) {
    PlayerState& p = c.p;
    TcPlayerState& b = p.tc;
    if (b.scene != 0u) { in_a_scene(c); return; }
    if (c.in.weapon_slot >= 1 && c.in.weapon_slot <= 5 && c.in.weapon_slot - 1 != p.weapon_idx) { // the class switch of test ranges
        p.weapon_idx = c.in.weapon_slot - 1;
        p.kit = static_cast<KitId>(p.weapon_idx);
        sync_player_kit_gadgets(p, true);
        b.bolt = 0xFFu;
        b.bolt_due = false;
        p.active_slot = KitEquipSlot::Primary;
    }
    p.weapon_idx = clamp_val(p.weapon_idx, 0, 4);
    p.kit = static_cast<KitId>(p.weapon_idx);
    c.kit = SanitizeKitLoadout(p.kit, p.loadout.for_kit(p.kit), static_cast<uint8_t>(p.team));
    c.gun_id = ClampPrimaryWeaponId(static_cast<uint32_t>(c.kit.primary_weapon_id));
    p.primary_weapon_id = static_cast<uint8_t>(c.gun_id);

    p.fp_ant_anim_time += c.dt;
    p.fp_ant_fire_timer = std::max(0.0f, p.fp_ant_fire_timer - c.dt);
    p.fp_ant_action_timer = std::max(0.0f, p.fp_ant_action_timer - c.dt);
    if (p.fp_ant_action != kClipIdle && p.fp_ant_action_timer <= 0.0f && p.reload_timer <= 0.0f) {
        play_clip(p, kClipIdle, 0.0f);
        p.fp_ant_reload_empty = false;
    }
    b.busy = std::max(0.0f, b.busy - c.dt);
    b.draws = std::max(0.0f, b.draws - c.dt);
    b.sight_in = std::max(0.0f, b.sight_in - c.dt);
    p.water_depth = 0.0f;

    choose_item(c);
    change_stance(c);
    aim(c);
    reload(c);
    use_hands(c);
    walk(c);
    shoot(c);

    b.stick = { clamp_val(c.in.move_right, -1.0f, 1.0f), clamp_val(c.in.move_forward, -1.0f, 1.0f) };
    const bool lowered = (p.sprinting || b.lowers) && p.reload_timer <= 0.0f && b.throw_in <= 0.0f;
    p.fp_ant_sprint_blend = clamp_val(p.fp_ant_sprint_blend + (lowered ? (b.lowers ? 5.0f : 3.0f) : -3.0f) * c.dt, 0.0f, 1.0f); // 20 ticks either way
    p.combat_ready_timer = 1.0f;
    p.weapon_ready_blend = 1.0f; // TC soldiers keep the gun up
    p.fire_prev = c.in.fire;
    p.alt_fire_prev = c.in.alt_fire;
}

} // namespace

TcLookRange LookRangeOf(const PlayerState& p) {
    TcLookRange can;
    const TcPlayerState& b = p.tc;
    const TcSoldierRules& rules = *b.soldier;
    if (p.prone) can.up = deg_to_rad(rules.prone_deg), can.down = -can.up; // lying down, the neck only goes so far
    if (b.canopy_open && b.move) { // nobody turns round in the straps of a parachute
        can.up = deg_to_rad(b.move->canopy_up_deg);
        can.down = -deg_to_rad(b.move->canopy_down_deg);
        can.middle = b.canopy_yaw;
        can.side = deg_to_rad(b.move->canopy_side_deg);
    } else if (b.resting) { // and a gun on its bipod turns on the spot
        can.middle = b.rest_yaw;
        can.side = deg_to_rad(rules.rest_side_deg);
        can.down = std::max(can.down, std::min(p.pitch, -deg_to_rad(rules.rest_down_deg))); // whoever was looking further may stay there
        can.up = std::min(can.up, std::max(p.pitch, deg_to_rad(rules.rest_up_deg)));
    }
    return can;
}

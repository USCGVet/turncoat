// Combat by TC's rules: bullets that go through thin walls, hit zones on the pose a soldier is really in, one way to be
// hurt for bots and the player, and explosions that break the map. Member functions of WarSimulation::Impl, included at
// the end of war_simulation.cpp. Everything here runs on TC maps only (tc_rules_).

namespace {

constexpr float kTcSkin = 0.01f;        // m: how far behind a surface a bullet goes on
constexpr float kTcExitWithin = 0.5f;   // m: leaving an object this soon after entering it costs nothing more
constexpr float kImpactRange = 80.0f;    // m: farther impacts are not reported
constexpr float kKnock = 2.2f / 25.0f;   // m/s for the push of a hit as TC counts it (a bullet 25) ...
constexpr float kKnockMost = 5.5f;       // ... and never more: twelve pellets at once are 5.3
constexpr size_t kMaxImpacts = 128u;

// How far along a -> b (0..1) a capsule is entered, 2 = missed.
float enter_capsule(const Vec3& a, const Vec3& b, const Vec3& p, const Vec3& q, float r) {
    const Vec3 d = b - a, axis = q - p, from = a - p;
    const float dd = dot(d, d), aa = dot(axis, axis), da = dot(d, axis);
    const float df = dot(d, from), af = dot(axis, from), ff = dot(from, from);
    if (dd < 1e-12f) return 2.0f;
    // Already inside
    const float s0 = aa > 1e-9f ? clamp_val(af / aa, 0.0f, 1.0f) : 0.0f;
    if (length_sq(from - axis * s0) <= r * r) return 0.0f;

    float best = 2.0f;
    const auto sphere = [&](const Vec3& c) {
        const Vec3 o = a - c;
        const float hb = dot(o, d), h = hb * hb - dd * (dot(o, o) - r * r);
        if (h < 0.0f) return;
        const float t = (-hb - std::sqrt(h)) / dd;
        if (t >= 0.0f && t < best) best = t;
    };
    if (aa > 1e-9f) {
        const float k2 = aa * dd - da * da;
        if (k2 > 1e-12f) {
            const float k1 = aa * df - af * da, k0 = aa * ff - af * af - r * r * aa;
            const float h = k1 * k1 - k2 * k0;
            if (h >= 0.0f) {
                const float t = (-k1 - std::sqrt(h)) / k2, y = af + t * da;
                if (t >= 0.0f && y >= 0.0f && y <= aa) best = t;
            }
        }
        sphere(q);
    }
    sphere(p);
    return best <= 1.0f ? best : 2.0f;
}

bool segment_meets_box(const Vec3& a, const Vec3& b, const Vec3& lo, const Vec3& hi) {
    float t0 = 0.0f, t1 = 1.0f;
    const float o[3] = { a.x, a.y, a.z }, d[3] = { b.x - a.x, b.y - a.y, b.z - a.z };
    const float l[3] = { lo.x, lo.y, lo.z }, h[3] = { hi.x, hi.y, hi.z };
    for (int k = 0; k < 3; ++k) {
        if (std::fabs(d[k]) < 1e-9f) {
            if (o[k] < l[k] || o[k] > h[k]) return false;
            continue;
        }
        float n = (l[k] - o[k]) / d[k], f = (h[k] - o[k]) / d[k];
        if (n > f) std::swap(n, f);
        t0 = std::max(t0, n);
        t1 = std::min(t1, f);
        if (t0 > t1) return false;
    }
    return true;
}

TcSurface ground_surface(uint8_t material) {
    switch (material) {
    case 0u: return TcSurface::Sand;
    case 1u: return TcSurface::Dirt;
    case 2u: return TcSurface::Grass;
    case 3u: return TcSurface::Gravel;
    case 5u: return TcSurface::Metal;
    case 6u: return TcSurface::Wood;
    case 7u: return TcSurface::Water;
    default: return TcSurface::Concrete;
    }
}

float bell(uint64_t& rng) { return (next_f01(rng) + next_f01(rng) + next_f01(rng) - 1.5f) * 2.0f; } // spread of about 1

} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// The map and who is on it
// ---------------------------------------------------------------------------------------------------------------------

void WarSimulation::Impl::tc_build(const LoadedLevel& level) {
    shots_.Clear();
    destruction_ = DestructionWorld{};
    level_moves_ = LevelMoves{};
    shot_materials_.clear();
    const std::shared_ptr<const TcRules> before = std::exchange(own_rules_, tc_rules_ ? level.own_rules : nullptr); // the career still looks at them
    rules_ = !tc_rules_ ? nullptr : own_rules_ ? own_rules_.get() : &assets::TcRulesFor(level.map_name);
    career_.Use(config_.keeps_career ? rules_ : nullptr);
    if (!rules_) return;
    shot_materials_ = level.destruction.materials;
    shots_.Build(level);
    leaves_.Build(level);
    destruction_.Build(level, shots_, collider_);
    falling_trees_.Build(level);
    level_moves_.Build(level, shots_, collider_, destruction_);
    level_power_ = level.power;
    rush_wait_ = level.rush_wait;
    squad_rush_wait_ = level.squad_rush_wait;
    power_.clear();
    dark_ = false;
}

// What somebody is good at comes from their name: whoever was dangerous in the last match is in the next one
void WarSimulation::Impl::tc_draw_talents() {
    const float more = (static_cast<float>(house_.bots_iq) - 100.0f) * (1.0f / 15.0f);
    for (uint32_t i = 0u; i < army_.capacity; ++i) {
        char name[24];
        TcBotName(name, i, name_set_);
        uint64_t r = 14695981039346656037ull;
        for (const char* c = name; *c != '\0'; ++c) r = (r ^ static_cast<uint8_t>(*c)) * 1099511628211ull;
        next_u64(r);
        tc_[i].talent = draw_talent(r, more);
    }
}

// The house rules may change in the middle of a match
void WarSimulation::Impl::tc_set_house(const TcHouseRules& rules) {
    const bool others = rules.bots_iq != house_.bots_iq;
    house_ = rules;
    if (!others || tc_.size() != static_cast<size_t>(army_.capacity) + 1u) return;
    tc_draw_talents();
    for (uint32_t i = 0u; i < army_.capacity; ++i) {
        const TcMind m = tc_draw_mind(i);
        minds_[i].heeds = m.heeds;
        minds_[i].tunnel = m.tunnel;
    }
    minds_for_ = 0u; // and who makes up a good crew
}

void WarSimulation::Impl::tc_build_soldiers() {
    thinkers_.clear(); // they join again: another round, other bodies
    said_.clear();
    lessons_[0] = lessons_[1] = {};
    map_words_.Clear();
    map_spots_.Clear();
    tc_.assign(static_cast<size_t>(army_.capacity) + 1u, TcSoldier{});
    tc_guns_.assign(army_.capacity, TcEvaluatedShotBallistics{});
    tc_feud_.assign(army_.capacity, TcFeud{});
    capsule_bones_.clear();
    tc_draw_talents();
    tc_draw_minds();
    if (!tc_rules_ || !shared_ant_ || !shared_ant_->valid) return;
    for (const TcHitCapsule& c : rules_->soldier.capsules) capsule_bones_.push_back(shared_ant_->skel_3p.find_bone(c.bone));
}

bool WarSimulation::Impl::tc_is_up(uint32_t who) const {
    if (who == me_) return player_.player_alive && player_.hp > 0.0f && !player_.free_cam && !player_.menu_bg_mode;
    return who < army_.active_count && army_.alive[who] != 0u && army_.in_vehicle_cabin[who] == 0u;
}

// The same, and in a vehicle too
bool WarSimulation::Impl::tc_lives(uint32_t who) const {
    if (const TcSeat* const s = seat_of(who)) return s->player_.player_alive && s->player_.hp > 0.0f && !s->player_.free_cam && !s->player_.menu_bg_mode;
    return who < army_.active_count && army_.alive[who] != 0u;
}

uint8_t WarSimulation::Impl::tc_team_of(uint32_t who) const {
    if (who == me_) return static_cast<uint8_t>(clamp_val(static_cast<int32_t>(player_.team), 1, static_cast<int32_t>(sides())));
    return who < army_.active_count ? army_.team[who] : 0u;
}

Vec3 WarSimulation::Impl::tc_feet_of(uint32_t who) const {
    if (who == me_) return player_.player_alive ? player_.pos : player_.death_pos;
    return who < army_.active_count ? Vec3{ army_.pos_x[who], army_.pos_y[who], army_.pos_z[who] } : Vec3{};
}

uint32_t WarSimulation::Impl::tc_stance_of(uint32_t who) const {
    if (who == me_) return player_.prone ? 2u : (player_.crouched ? 1u : 0u);
    return army_.prone[who] != 0u ? 2u : (army_.crouched[who] != 0u ? 1u : 0u);
}

bool WarSimulation::Impl::tc_has_perk(uint32_t who, TcSpecialization perk) const {
    if (who == kTcNobody || (who != me_ && who >= army_.capacity)) return false;
    return ((tc_of(who).perks >> (static_cast<uint32_t>(perk) & 7u)) & 1u) != 0u;
}

// Everything a shot can strike except people: the exact triangles of the map, the ground and the M-COM stations.
bool WarSimulation::Impl::tc_ray(const Vec3& a, const Vec3& b, ShotHit& hit, uint32_t ignore, bool through_glass) const {
    bool any = shots_.Raycast(a, b, hit, ignore, through_glass);
    float t = 1.0f;
    Vec3 n{};
    bool station = false;
    if (collider_.RaycastGroundAndStations(a, any ? hit.pos : b, t, n, station)) {
        const Vec3 at = lerp(a, any ? hit.pos : b, t);
        hit.t = any ? hit.t * t : t;
        hit.pos = at;
        hit.normal = dot(n, b - a) > 0.0f ? -n : n;
        hit.placement = UINT32_MAX;
        hit.piece = kNoMeshPiece;
        hit.material = ShotHit::kNoMaterial;
        hit.surface = station ? TcSurface::Metal : ground_surface(terrain_.detect_ground_material(at.x, at.z, at.y, 0.0f));
        hit.glass = false;
        any = true;
    }
    return any;
}

// What somebody or something lies on at `at`, for the sound it makes there: a TcSurface, 0xFF = not known.
uint8_t WarSimulation::Impl::tc_ground_at(const Vec3& at) const {
    ShotHit under;
    if (!rules_ || !tc_ray(at + Vec3{ 0.0f, 0.45f, 0.0f }, at - Vec3{ 0.0f, 0.75f, 0.0f }, under, UINT32_MAX, true)) return 0xFFu;
    return static_cast<uint8_t>(under.surface);
}

bool WarSimulation::Impl::can_see(const Vec3& a, const Vec3& b) const {
    if (!tc_rules_ || shots_.Empty()) return collider_.Empty() || collider_.HasLineOfSight(a, b);
    if (tc_in_smoke(a, b)) return false;
    if (leaves_.Hides(a, b)) return false;
    ShotHit h;
    return !tc_ray(a, b, h, UINT32_MAX, true);
}

// The first part of somebody's body a shot from a to b meets: TC's nine capsules on the bones of the pose they are in.
bool WarSimulation::Impl::tc_ray_body(uint32_t who, const Vec3& a, const Vec3& b, std::vector<assets::BoneTrs>& pose,
                                       float& out_t, TcBodyZone& out_zone, bool as_seen) const {
    const Vec3 at = tc_feet_of(who) + Vec3{ 0.0f, tc_of(who).looks.step, 0.0f }; // where they are drawn
    const uint32_t stance = tc_stance_of(who);
    as_seen = as_seen && tc_of(who).looks.at_post > 0.0f;
    const float side = as_seen ? 3.2f : (stance == 2u ? 1.25f : 0.85f), top = stance == 2u ? 0.80f : (stance == 1u ? 1.60f : 2.05f);
    const float lower = tc_of(who).looks.climb ? 1.9f : 0.30f; // on the way over something the body is far below them (tc_climbs.inl)
    if (!segment_meets_box(a, b, { at.x - side, at.y - lower, at.z - side }, { at.x + side, at.y + top, at.z + side })) return false;

    const float yaw = who == me_ ? player_.yaw : army_.yaw[who];
    const Mat4 to_model = Mat4::translation({ at.x, -at.y, -at.z }) * Mat4::rotation_y(yaw); // of the mirrored world
    const Vec3 from = to_model.transform_point(rag::mirror(a)), to = to_model.transform_point(rag::mirror(b));
    float best = 2.0f;
    const auto part = [&](const Vec3& p, const Vec3& q, float r, TcBodyZone zone) {
        const float t = enter_capsule(from, to, p, q, r);
        if (t < best) { best = t; out_zone = zone; }
    };
    if (!capsule_bones_.empty()) {
        assets::SoldierAntState st = who == me_ ? player_pose_state(true) : soldier_pose_state(who, time_sec_, true);
        st.stance = static_cast<uint8_t>(stance);
        if (as_seen) tc_pose_at_post(who, st);
        assets::EvaluateSoldierAntPose(shared_ant_->bank, shared_ant_->skel_3p, st, pose);
        const std::vector<TcHitCapsule>& capsules = rules_->soldier.capsules;
        for (size_t k = 0u; k < capsules.size(); ++k) {
            if (capsule_bones_[k] < 0) continue;
            const Mat4 bone = assets::ComputeSkeletonBoneModelTransform(shared_ant_->skel_3p, pose, capsule_bones_[k]);
            const TcHitCapsule& c = capsules[k];
            part(bone.transform_point(c.start), bone.transform_point(c.start + Vec3{ c.length, 0.0f, 0.0f }), c.radius, c.zone);
        }
    } else {
        // Without the animations: TC's own stand-in for distant soldiers, four capsules
        const float h = stance == 0u ? 1.0f : 0.65f;
        if (stance == 2u) {
            part({ 0.0f, 0.22f, 0.75f }, { 0.0f, 0.22f, 0.75f }, 0.15f, TcBodyZone::Head);
            part({ 0.0f, 0.2f, -0.1f }, { 0.0f, 0.2f, 0.45f }, 0.25f, TcBodyZone::Chest);
            part({ 0.0f, 0.15f, -0.9f }, { 0.0f, 0.15f, -0.3f }, 0.2f, TcBodyZone::Legs);
        } else {
            part({ 0.0f, 1.55f * h, 0.1f }, { 0.0f, 1.55f * h, 0.1f }, 0.15f, TcBodyZone::Head);
            part({ 0.0f, 1.15f * h, 0.0f }, { 0.0f, 1.25f * h, 0.0f }, 0.28f, TcBodyZone::Chest);
            part({ 0.0f, 0.85f * h, 0.0f }, { 0.0f, 0.95f * h, 0.0f }, 0.27f, TcBodyZone::Body);
            part({ 0.0f, 0.15f, 0.0f }, { 0.0f, 0.65f * h, 0.0f }, 0.24f, TcBodyZone::Legs);
        }
    }
    out_t = best;
    return best <= 1.0f;
}

// ---------------------------------------------------------------------------------------------------------------------
// Bullets, pellets, rockets and shells
// ---------------------------------------------------------------------------------------------------------------------

// Which column of the material grid a bullet belongs to when it strikes an object
static DestructHit bullet_kind(const TcBodyFactors& body, bool pellets) {
    if (pellets) return body.hurt[4] > 0.99f ? DestructHit::Dart : DestructHit::Pellet;
    return body.hurt[0] > 2.2f || body.hurt[1] > 1.02f ? DestructHit::HeavyBullet : DestructHit::Bullet;
}

// Loads a projectile with what it was fired from. `gun` is needed for guns and pistols.
void WarSimulation::Impl::tc_load_round(ActiveProjectile& p, const TcArm& arm, const TcEvaluatedShotBallistics* gun) const {
    TcRound& r = p.tc;
    r = TcRound{};
    r.arm = arm;
    p.drag_coeff = 0.0f;
    p.coriolis_enabled = 0u;
    p.splash_radius = 0.0f;
    if (arm.kind == TcArmKind::Gadget || arm.kind == TcArmKind::Grenade) {
        const KitGadgetId id = arm.kind == TcArmKind::Grenade ? KitGadgetId::None : static_cast<KitGadgetId>(arm.id);
        const TcGadgetSpec& g = TcShotSpec(id, arm.bolt, p.team);
        p.gravity = g.gravity_mps2;
        p.max_life = std::max(0.2f, g.ttl_s);
        r.suppression = g.suppression * 0.01f;
        r.near_miss = g.near_miss;
        r.knock = g.knock;
        if (g.pellets > 0u || g.blast_radius_m <= 0.0f) {
            p.start_damage = p.damage = g.direct_damage;
            p.end_damage = g.end_damage > 0.0f ? g.end_damage : g.direct_damage;
            p.falloff_start_m = g.falloff_start_m;
            p.falloff_end_m = std::max(g.falloff_start_m + 0.1f, g.falloff_end_m);
            r.body = g.body;
            r.direct = bullet_kind(g.body, g.pellets > 1u);
            return;
        }
        const bool rocket = id == KitGadgetId::AtLauncher || id == KitGadgetId::Javelin || id == KitGadgetId::AaMissile;
        r.shell = true;
        r.fragments = id == KitGadgetId::M26Frag;
        r.direct = rocket ? DestructHit::RocketHit : (r.fragments ? DestructHit::FragShell : DestructHit::ShellHit);
        r.burst = r.fragments ? DestructHit::InnerBlast : (id == KitGadgetId::Mortar ? DestructHit::MortarBlast : DestructHit::RocketBlast);
        p.start_damage = p.end_damage = p.damage = g.direct_damage;
        r.body = g.body;
        if (!g.from_game) for (float& z : r.body.hurt) z = r.fragments ? 1.0f : 2.5f; // nobody survives being struck by one
        r.blast_damage = g.blast_damage;
        r.blast_inner = g.blast_inner_m;
        r.blast_radius = g.blast_radius_m;
        r.blast_impulse = g.blast_impulse;
        r.dud_damage = g.blast2_damage;
        r.dud_inner = g.blast2_inner_m;
        r.dud_radius = g.blast2_radius_m;
        r.arm_flight_s = g.arm_flight_s;
        if (rocket) r.push = g.engine[0].push_mps2, r.push_to = g.speed_mps, r.push_from_s = g.engine[0].starts_s;
        return;
    }
    if (!gun) return;
    p.start_damage = p.damage = gun->start_damage;
    p.end_damage = gun->end_damage;
    p.falloff_start_m = gun->falloff_start_m;
    p.falloff_end_m = std::max(gun->falloff_start_m + 0.1f, gun->falloff_end_m);
    p.gravity = gun->gravity_mps2;
    p.max_life = std::max(0.2f, gun->time_to_live_s);
    const TcGunHandling& h = gun->handling;
    r.suppression = h.suppression * 0.01f;
    r.near_miss = h.near_miss;
    r.knock = h.knock;
    r.body = h.body;
    r.direct = bullet_kind(h.body, gun->pellets_per_shot > 1u);
    if (gun->blast_radius_m > 0.0f) {
        r.shell = r.fragments = true;
        r.direct = DestructHit::FragShell;
        r.burst = DestructHit::InnerBlast; // the little charge of a frag round takes only what it strikes
        r.blast_damage = gun->blast_damage;
        r.blast_inner = h.blast_inner_m;
        r.blast_radius = gun->blast_radius_m;
        r.blast_impulse = 300.0f;
    }
}

float WarSimulation::Impl::tc_damage_at(const ActiveProjectile& p, const Vec3& at) const {
    const float d = distance(p.launch_origin, at);
    const float k = saturate((d - p.falloff_start_m) / std::max(0.1f, p.falloff_end_m - p.falloff_start_m));
    return lerp(p.start_damage, p.end_damage, k) * p.tc.power;
}

// One projectile for one tick, on a worker: finds what it goes through, who it passes and what stops it. Nothing is
// changed here but the projectile itself; the rest is carried out afterwards in the order of the projectiles.
void WarSimulation::Impl::tc_fly(uint32_t idx, float dt, WorkerScratch& ws) {
    ActiveProjectile& p = projectiles_[idx];
    TcRound& r = p.tc;
    p.prev_pos = p.pos;
    p.age += dt;
    if (r.target != 0u) tc_follow(p, dt);
    else if (const float v = length(p.vel); r.push > 0.0f && p.age >= r.push_from_s && v < r.push_to) p.vel = p.vel * (std::min(r.push_to, v + r.push * dt) / std::max(1.0f, v));
    const float before = p.vel.y;
    p.vel.y -= p.gravity * dt;
    const Vec3 a = p.pos, full = Vec3{ p.vel.x, 0.5f * (before + p.vel.y), p.vel.z } * dt, end = a + full;
    const float len = length(full);
    if (p.age >= p.max_life || len < 1e-5f || !std::isfinite(len)) {
        p.alive = 0u;
        if (r.shell && p.age >= p.max_life) {
            TcStrike s;
            s.source_idx = idx;
            s.stopped = true;
            s.pos = a;
            ws.strikes.push_back(s);
        }
        return;
    }
    const Vec3 dir = full / len;
    const uint32_t by = p.owner_is_player ? me_ : p.owner_soldier_id;
    p.pos = end;

    // 1. The map: every surface up to the one that stops it
    constexpr uint32_t kMost = 6u;
    TcStrike found[kMost];
    float found_t[kMost];
    float power_after[kMost];
    uint32_t n = 0u;
    float stop = 1.0f;
    bool stopped = false;
    {
        Vec3 from = a;
        float from_t = 0.0f, power = r.power;
        while (n < kMost && !stopped && from_t < 1.0f) {
            ShotHit h;
            if (!tc_ray(from, end, h, UINT32_MAX, false)) break;
            const float t = from_t + h.t * (1.0f - from_t);
            TcStrike& s = found[n];
            s.source_idx = idx;
            s.pos = h.pos;
            s.normal = h.normal;
            s.dir = dir;
            s.placement = h.placement;
            s.piece = h.piece;
            s.material = h.material;
            s.surface = h.surface;
            s.glass = h.glass;
            r.inside_left -= (t - from_t) * len;
            const bool same = r.inside != UINT32_MAX && r.inside == h.placement && r.inside_material == h.material && r.inside_left > 0.0f;
            const float at_full = r.power;
            r.power = power;
            s.damage = tc_damage_at(p, h.pos);
            r.power = at_full;
            if (same) {
                s.exit = true;
                r.inside = UINT32_MAX;
            } else {
                const DestructMaterial* m = h.material < shot_materials_.size() ? &shot_materials_[h.material] : nullptr;
                if (r.shell || !m || !m->penetrable) {
                    stopped = true;
                } else {
                    power *= m->Behind(r.direct);
                    r.inside = h.placement;
                    r.inside_material = h.material;
                    r.inside_left = kTcExitWithin;
                    stopped = power < 0.1f;
                }
            }
            s.stopped = stopped;
            found_t[n] = t;
            power_after[n] = power;
            ++n;
            if (stopped) {
                stop = t;
            } else {
                from_t = t + kTcSkin / len;
                from = a + full * from_t;
            }
        }
        if (n == kMost && !stopped) {
            stopped = found[n - 1u].stopped = true;
            stop = found_t[n - 1u];
        }
    }

    // 2. People up to there, the nearest first. Whoever it only passes keeps their head down.
    struct Met { uint32_t who; float t; TcBodyZone zone; Vec3 off; };
    constexpr uint32_t kMostMet = 8u;
    Met met[kMostMet + 1u];
    uint32_t met_n = 0u;
    struct Passed { uint32_t who; float amount; };
    Passed passed[12];
    uint32_t passed_n = 0u;
    const float near_r = rules_->soldier.suppression_radius;
    const bool person = p.owner_is_player || guest_of(by) != nullptr;
    const bool any_side = person || rule(TcRule::FriendlyFire); // friends stop a person's bullets; bots shoot past theirs, unless that hurts
    const auto test = [&](uint32_t s, bool enemy) {
        if (s == by || s == r.met[0] || s == r.met[1]) return;
        if (!any_side && s != r.meant && tc_above_suspicion(s)) return; // bots shoot past their own, and that is what they take a spy for
        float t = 2.0f;
        TcBodyZone z = TcBodyZone::Body;
        const Vec3 off = r.behind > 0.0f ? tc_seen_off(s, r.behind) : Vec3{};
        if (tc_ray_body(s, a - off, end - off, ws.tc_pose, t, z, person) && t <= stop) {
            uint32_t at = met_n;
            for (; at > 0u && (t < met[at - 1u].t || (t == met[at - 1u].t && s < met[at - 1u].who)); --at) met[at] = met[at - 1u];
            met[at] = { s, t, z, off };
            met_n = std::min(met_n + 1u, kMostMet);
        }
        if (!enemy || r.fragments || passed_n >= 12u) return;
        const Vec3 feet = tc_feet_of(s);
        const uint32_t stance = tc_stance_of(s);
        const Vec3 head{ feet.x, feet.y + 0.5f * (kTcHeadAt[stance] + kTcChestAt[stance]), feet.z };
        float k = dot(head - a, full) / (len * len);
        if (k < 0.0f || (k >= 1.0f && !stopped)) return; // counted in the tick in which it is closest
        k = std::min(k, stop);
        const Vec3 at = a + full * k;
        if (length_sq(head - at) < near_r * near_r) passed[passed_n++] = { s, r.suppression * r.near_miss.At(distance(p.launch_origin, at)) };
    };
    {
        const Vec3 to = a + full * stop;
        const float late = r.behind * 7.0f, pad = near_r + 0.1f + late;
        const int x0 = grid_.cell_x(std::min(a.x, to.x) - pad), x1 = grid_.cell_x(std::max(a.x, to.x) + pad);
        const int z0 = grid_.cell_z(std::min(a.z, to.z) - pad), z1 = grid_.cell_z(std::max(a.z, to.z) + pad);
        const float y0 = std::min(a.y, to.y) - 3.0f, y1 = std::max(a.y, to.y) + 1.6f;
        const int span = x1 - x0 + 1;
        const uint64_t cols = span >= 64 ? ~0ull : (((1ull << span) - 1ull) << x0);
        const Vec3 flat = normalize(Vec3{ full.x, 0.0f, full.z }, { 0.0f, 0.0f, 1.0f });
        for (int cz = z0; cz <= z1; ++cz) {
            uint64_t bits = any_side ? cols : (grid_.foes_in_row(p.team, cz) & cols);
            for (; bits != 0ull; bits &= bits - 1ull) {
                const int cx = std::countr_zero(bits);
                uint32_t s = grid_.cell_head[static_cast<uint32_t>(cz * SpatialGrid::kGridDim + cx)].load(std::memory_order_relaxed);
                for (; s != SpatialGrid::kInvalidId; s = grid_.next_soldier[s]) {
                    const bool enemy = army_.team[s] != p.team;
                    if ((!enemy && !any_side) || army_.pos_y[s] < y0 || army_.pos_y[s] > y1 || !tc_is_up(s)) continue;
                    const float ox = army_.pos_x[s] - a.x, oz = army_.pos_z[s] - a.z;
                    const float along = ox * flat.x + oz * flat.z, off = std::fabs(ox * flat.z - oz * flat.x);
                    if (off > pad || along < -near_r - late || along > len + near_r + late) continue;
                    test(s, enemy);
                }
            }
        }
        if (!p.owner_is_player && tc_is_up(me_) && player_.in_vehicle_idx < 0) {
            if (const bool enemy = tc_team_of(me_) != p.team; enemy || any_side) test(me_, enemy);
        }
    }

    // A crate, a charge, a sensor in the way
    float thing_t = stop;
    const uint32_t thing = tc_things_.empty() ? 0u : tc_ray_things(a, a + full, p.team, p.owner_is_player ? me_ : p.owner_soldier_id, thing_t);
    if (thing == 0u) thing_t = stop;
    Vec3 plate{}; // and a vehicle
    const uint32_t wheel = wheels_.empty() ? kNoWheel : tc_ray_wheels(a, a + full, r.off == 0u ? kNoWheel : r.off - 1u, thing_t, plate, r.behind);

    // 3. Report, in the order of the flight. People take their share of it as walls do.
    constexpr float kSpent = 0.1f;
    float ended = 2.0f, left = 1.0f, walls = r.power;
    for (uint32_t k = 0u, m = 0u; ended > 1.0f;) {
        if (m < met_n && met[m].t <= thing_t && (k >= n || met[m].t <= found_t[k])) {
            const Met& w = met[m++];
            const size_t z = static_cast<size_t>(w.zone);
            TcStrike s;
            s.source_idx = idx;
            s.kind = TcStrike::Kind::Body;
            s.who = w.who;
            s.zone = w.zone;
            s.pos = a + full * w.t - w.off;
            s.normal = -dir;
            s.dir = dir;
            s.surface = TcSurface::Flesh;
            r.power = walls * left;
            s.damage = tc_damage_at(p, s.pos) * r.body.hurt[z];
            left *= r.body.pass[z];
            s.stopped = r.shell || walls * left < kSpent;
            if (s.stopped) ended = w.t;
            ws.strikes.push_back(s);
            r.met[1] = r.met[0];
            r.met[0] = w.who;
        } else if (k < n && found_t[k] <= thing_t) {
            TcStrike& s = found[k];
            s.damage *= left;
            walls = power_after[k];
            if (!s.stopped && walls * left < kSpent) {
                s.stopped = true;
                ended = found_t[k];
            }
            ws.strikes.push_back(s);
            ++k;
        } else {
            break;
        }
    }
    r.power = walls * left;
    if (passed_n > 1u) std::sort(passed, passed + passed_n, [](const Passed& x, const Passed& y) { return x.who < y.who; });
    for (uint32_t k = 0u; k < passed_n; ++k) {
        if (std::any_of(met, met + met_n, [&](const Met& w) { return w.who == passed[k].who; })) continue;
        TcStrike s;
        s.source_idx = idx;
        s.kind = TcStrike::Kind::Near;
        s.who = passed[k].who;
        s.damage = passed[k].amount;
        s.dir = dir;
        ws.strikes.push_back(s);
    }
    if (ended <= 1.0f) {
        p.pos = a + full * ended;
        p.alive = 0u;
    } else if (wheel != kNoWheel) {
        TcStrike s;
        s.source_idx = idx;
        s.kind = TcStrike::Kind::Wheel;
        s.who = wheel;
        s.pos = a + full * thing_t - (r.behind > 0.0f ? tc_seen_off(army_.active_count + wheel, r.behind) : Vec3{});
        s.normal = plate;
        s.dir = dir;
        s.stopped = true;
        s.surface = TcSurface::Metal;
        s.damage = tc_damage_at(p, s.pos);
        ws.strikes.push_back(s);
        p.pos = s.pos;
        p.alive = 0u;
    } else if (thing != 0u) {
        TcStrike s;
        s.source_idx = idx;
        s.kind = TcStrike::Kind::Thing;
        s.who = thing;
        s.pos = a + full * thing_t;
        s.normal = -dir;
        s.dir = dir;
        s.stopped = true;
        s.surface = TcSurface::Metal;
        s.damage = tc_damage_at(p, s.pos);
        ws.strikes.push_back(s);
        p.pos = s.pos;
        p.alive = 0u;
    } else if (stopped) {
        p.pos = a + full * stop;
        p.alive = 0u;
    }
}

// The gun this launcher hangs under (PrimaryWeaponId), 0 = it is carried on its own.
uint8_t WarSimulation::Impl::tc_gun_above(uint32_t who, KitGadgetId launcher) const {
    if (who != me_ && who >= army_.capacity) return 0u;
    const KitLoadoutSelection sel = who == me_ ? SanitizeKitLoadout(player_.kit, player_.loadout.for_kit(player_.kit)) : GearSelection(army_.gear[who]);
    return sel.gadget1 == launcher && assets::LauncherUnderBarrel(sel) != 0u ? static_cast<uint8_t>(sel.primary_weapon_id) : uint8_t{ 0u };
}

// Tells the audio engine about a round that has just left a barrel.
void WarSimulation::Impl::tc_report_shot(const ActiveProjectile& p) {
    if (p.tc.report == 0u) return;
    TcShotEvent e;
    e.pos = p.pos;
    e.speed = length(p.vel);
    e.dir = normalize(p.vel, { 0.0f, 0.0f, 1.0f });
    e.soldier = p.owner_is_player ? static_cast<int32_t>(army_.capacity) : static_cast<int32_t>(p.owner_soldier_id);
    e.team = p.team;
    e.held = p.tc.arm.kind == TcArmKind::Sidearm ? 1u : (p.tc.arm.kind == TcArmKind::Gadget ? 2u : 0u);
    e.weapon = p.tc.arm.id;
    if (e.held == 2u) e.under = tc_gun_above(p.owner_is_player ? me_ : p.owner_soldier_id, static_cast<KitGadgetId>(e.weapon));
    e.silenced = p.tc.report == 2u;
    e.by_player = p.owner_is_player != 0u;
    if (TcTurn turn(*this, p.owner_is_player ? kTcMe : p.owner_soldier_id); turn.person) tc_count(TcStat::ShotsFired, tc_category_of(p.tc.arm));
    frame_shots_.push_back(e);
}

void WarSimulation::Impl::tc_projectile_phase(float dt) {
    const uint32_t n = static_cast<uint32_t>(projectiles_.size());
    if (n == 0u) return;
    pool_->parallel_for(n, 8u, [&](uint32_t wid, uint32_t b, uint32_t e) {
        for (uint32_t i = b; i < e; ++i) if (projectiles_[i].alive) tc_fly(i, dt, workers_[wid]);
    });
    gather_and_sort_by_source(merged_strikes_, &WorkerScratch::strikes);
    // The pellets of a shot arrive together, and whoever falls takes the push of them all
    for (const TcStrike& s : merged_strikes_) if (s.kind == TcStrike::Kind::Body) tc_of(s.who).knock = {};
    for (const TcStrike& s : merged_strikes_) {
        if (s.kind == TcStrike::Kind::Body) tc_of(s.who).knock += s.dir * (kKnock * projectiles_[s.source_idx].tc.knock);
    }
    for (const TcStrike& s : merged_strikes_) tc_strike(s);
    merged_strikes_.clear();
}

void WarSimulation::Impl::tc_note_impact(const Vec3& pos, const Vec3& normal, const Vec3& travel, TcSurface surface, TcImpactKind kind, uint32_t by) {
    const bool own = seat_of(by) != nullptr;
    if (frame_impacts_.size() >= kMaxImpacts && !own) return;
    if (!own && distance_sq(pos, ears_near(pos)) > kImpactRange * kImpactRange) return;
    frame_impacts_.push_back({ pos, normal, travel, surface, kind, by == kTcMe, by });
}

void WarSimulation::Impl::tc_strike(const TcStrike& s) {
    ActiveProjectile& p = projectiles_[s.source_idx];
    TcRound& r = p.tc;
    const uint32_t by = p.owner_is_player ? me_ : p.owner_soldier_id;
    if (s.kind == TcStrike::Kind::Near) {
        tc_suppress(s.who, by, s.damage);
        if (TcTurn turn(*this, s.who); turn.person && bullet_whiz_cd_ <= 0.0f) {
            bullet_whiz_cd_ = 0.065f;
            AudioEvent whiz;
            whiz.type = SoundEventType::BulletWhiz;
            whiz.pos = player_.pos + Vec3{ 0.0f, player_.eye_height, 0.0f } - s.dir * 0.8f;
            whiz.velocity = p.vel;
            whiz.volume = 0.8f;
            whiz.pitch = 0.94f + next_f01(main_rng_) * 0.12f;
            whiz.max_dist = 8.0f;
            frame_audio_.push_back(std::move(whiz));
        }
        return;
    }

    if (s.kind == TcStrike::Kind::Body) {
        TcHarm h;
        h.target = s.who;
        h.by = by;
        h.by_team = p.team;
        h.damage = s.damage;
        h.zone = s.zone;
        h.arm = r.arm;
        h.from = p.launch_origin;
        const Vec3& knock = tc_of(s.who).knock;
        h.push = knock * std::min(1.0f, kKnockMost / std::max(0.1f, length(knock)));
        h.distance = distance(p.launch_origin, s.pos);
        const float faces = s.who == me_ ? player_.yaw : army_.yaw[s.who];
        h.aside = dot(s.pos - tc_feet_of(s.who), Vec3{ std::cos(faces), 0.0f, -std::sin(faces) });
        if (!r.shell) h.damage *= rule_share(TcRule::BulletDamage);
        if (tc_may_hurt(by, h.by_team, s.who)) {
            tc_note_impact(s.pos, s.normal, s.dir, TcSurface::Flesh, r.shell ? TcImpactKind::Fragment : TcImpactKind::Bullet, by);
            if (h.by_team != tc_team_of(s.who)) {
                if (TcTurn turn(*this, by); turn.person && !tc_hit_tick_ && !r.counted) tc_count(TcStat::ShotsHit, tc_category_of(r.arm)); // the pellets of one shot arrive together
                r.counted = true;
            }
            tc_hurt(h);
        }
    } else if (s.kind == TcStrike::Kind::Wheel) {
        tc_wheel_struck(s, p, by);
    } else if (s.kind == TcStrike::Kind::Thing) {
        tc_note_impact(s.pos, s.normal, s.dir, s.surface, r.shell ? TcImpactKind::Fragment : TcImpactKind::Bullet, by);
        for (TcThing& t : tc_things_) if (t.id == s.who) tc_hurt_thing(t, s.damage, by, r.arm);
    } else if (s.placement != UINT32_MAX || s.material != ShotHit::kNoMaterial || s.stopped) {
        if (s.placement != UINT32_MAX && !s.exit) {
            const DestructionWorld::Mark before = destruction_.Now();
            destruction_.Hit(s.placement, s.piece, s.pos, s.dir, s.damage, r.direct, r.shell ? 900.0f : 60.0f + 4.0f * s.damage);
            destruction_.Blame(before, by, p.team, s.normal);
            tc_power_hit(s.placement, by);
        }
        if (!r.shell && length_sq(s.normal) > 0.5f) {
            const TcImpactKind kind = s.exit ? TcImpactKind::Exit
                                     : (r.direct == DestructHit::HeavyBullet ? TcImpactKind::HeavyBullet
                                     : ((r.direct == DestructHit::Pellet || r.direct == DestructHit::Dart) ? TcImpactKind::Pellet : TcImpactKind::Bullet));
            tc_note_impact(s.pos, s.normal, s.dir, s.surface, kind, by);
            const float seen = distance_sq(s.pos, ears_near(s.pos));
            if (!s.glass && seen < (seat_of(by) != nullptr ? 140.0f * 140.0f : 60.0f * 60.0f)) {
                StoredBulletDecal d;
                d.world_pos = s.pos + s.normal * 0.012f;
                d.world_normal = s.normal;
                d.size = kind == TcImpactKind::HeavyBullet ? 0.16f : 0.11f;
                d.max_age = 60.0f;
                d.kind = s.placement == UINT32_MAX && s.surface != TcSurface::Concrete ? 2u : 0u;
                d.seed = next_f01(main_rng_);
                d.placement = s.placement == UINT32_MAX ? -1 : static_cast<int32_t>(s.placement);
                d.piece = static_cast<uint8_t>(s.piece);
                add_bullet_decal(d);
            }
        }
    }

    if ((s.stopped || s.kind == TcStrike::Kind::Body) && !std::exchange(r.scanned, true)) tc_bolt_scans(s, p, by);
    if (r.shell && s.stopped && r.arm.kind == TcArmKind::Gadget && r.arm.id == static_cast<uint8_t>(KitGadgetId::M320Smoke)) {
        tc_burst_smoke(s.pos, s.normal);
        return;
    }
    if (r.shell && s.stopped) {
        TcBlast b;
        b.pos = s.pos + (length_sq(s.normal) > 0.5f ? s.normal * 0.06f : Vec3{});
        b.normal = s.normal;
        const bool live = p.age >= r.arm_flight_s || r.dud_radius <= 0.0f; // it needs half a second to arm itself
        b.damage = live ? r.blast_damage : r.dud_damage;
        b.inner = live ? r.blast_inner : r.dud_inner;
        b.radius = live ? r.blast_radius : r.dud_radius;
        b.impulse = r.blast_impulse;
        b.kind = live ? r.burst : DestructHit::InnerBlast;
        b.by = by;
        b.team = p.team;
        b.arm = r.arm;
        b.fx = tc_blast_fx(r.arm, !live);
        b.deafens = !r.fragments;
        b.material = r.blast_material;
        b.off = r.off;
        tc_blast(b);
        if (r.arm.kind == TcArmKind::Vehicle) tc_wheel_bang(r, b.pos);
        if (r.arm.kind == TcArmKind::Gadget && r.arm.id == static_cast<uint8_t>(KitGadgetId::Mortar)) { // whoever has fired it sees on the map where it struck
            if (TcTurn turn(*this, by); turn.person) {
                if (strikes_.size() >= kMostStrikes) strikes_.erase(strikes_.begin());
                strikes_.push_back({ b.pos, time_sec_ });
            }
        }
    }
}

// The mark of a blast stays for two minutes, so no bullet hole may push it out: where a thousand people shoot, one was gone after a second.
// Of too many blasts the mark that is farthest from everybody goes, and one on top of another takes its place.
bool WarSimulation::Impl::tc_room_for(const StoredBulletDecal& decal) {
    constexpr size_t kMostBlasts = 256u;
    constexpr float kSame = 0.6f; // m
    const auto of_blast = [](const StoredBulletDecal& d) { return d.kind == 3u; };
    if (of_blast(decal)) {
        size_t blasts = 0u, last = 0u;
        float most = -1.0f;
        for (size_t i = 0u; i < bullet_decals_.size(); ++i) {
            StoredBulletDecal& d = bullet_decals_[i];
            if (!of_blast(d)) continue;
            if (distance_sq(d.world_pos, decal.world_pos) < kSame * kSame && dot(d.world_normal, decal.world_normal) > 0.7f) {
                d = decal;
                return false;
            }
            ++blasts;
            if (const float away = distance_sq(d.world_pos, ears_near(d.world_pos)); away > most) { most = away; last = i; }
        }
        if (blasts >= kMostBlasts) {
            bullet_decals_[last] = decal;
            return false;
        }
    }
    if (bullet_decals_.size() < kMaxBulletDecals) return true;
    for (size_t k = 0u; k < bullet_decals_.size() && of_blast(bullet_decals_[bullet_decal_cursor_ % kMaxBulletDecals]); ++k) bullet_decal_cursor_ = (bullet_decal_cursor_ + 1u) % kMaxBulletDecals;
    return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Being shot at, hurt and brought down
// ---------------------------------------------------------------------------------------------------------------------

void WarSimulation::Impl::tc_suppress(uint32_t who, uint32_t by, float amount) {
    if (!tc_is_up(who)) return;
    if (tc_has_perk(by, TcSpecialization::Suppression)) amount *= 1.5f;
    if (tc_has_perk(who, TcSpecialization::SuppressionResist)) amount *= 0.5f;
    TcSoldier& s = tc_of(who);
    s.suppression = std::min(1.0f, s.suppression + amount);
    s.suppress_hold = rules_->soldier.suppression_hold_s;
    s.since_suppressed = 0.0f;
    s.suppressor = by;
    if (who != me_ && by != kTcNobody && (tc_heeds(who, by, 0.2f) || tc_faces(who, tc_feet_of(by), 150.0f, 0.55f))) tc_pricks_up(who, tc_feet_of(by), false);
}

void WarSimulation::Impl::tc_hurt(const TcHarm& h) {
    TcTurn turn(*this, h.target);
    const bool me = h.target == me_;
    if (h.damage <= 0.0f || round_over_ || (!me && h.target >= army_.active_count)) return;
    TcSoldier& v = tc_of(h.target);
    const bool own = h.by == h.target;
    if (!tc_may_hurt(h.by, h.by_team, h.target)) return;
    const bool ours = !own && h.by != kTcNobody && h.by_team == tc_team_of(h.target); // by one of their own
    if (!tc_is_up(h.target)) {
        // Somebody on the floor can be put beyond help
        if (v.life == TcLife::Down) v.down_harm += h.damage;
        return;
    }
    if (v.protect > 0.0f && !own) return;

    float& hp = me ? player_.hp : army_.health[h.target];
    const float taken = std::min(hp, h.damage);
    hp -= h.damage;
    v.since_hurt = 0.0f;
    // Most shots that hit a spy were meant for somebody else, and hardly anybody notices. A person sees the mark in their sights
    if (h.by != kTcNobody && !own && !ours && tc_disguised(h.target) &&
        (h.by == me_ || (h.by < army_.active_count && h.blast_radius <= 0.0f && (tc_[h.by].checks == h.target || next_f01(main_rng_) < 0.25f * tc_[h.by].talent.wits)))) {
        // Whoever fires at one of their own just to find out knows now, however well the spy has behaved. The player knows from the mark
        const bool test = h.blast_radius <= 0.0f && tc_above_suspicion(h.target) && (h.by == me_ || tc_[h.by].checks == h.target);
        tc_blow_cover(h.target, h.by, test ? TcBlown::Tested : TcBlown::Hit);
    }
    if (h.by != kTcNobody && !own && !ours) {
        TcSoldier::Wound* w = nullptr;
        for (TcSoldier::Wound& x : v.wounds) if (x.by == h.by) w = &x;
        if (!w) {
            w = &v.wounds[0];
            for (TcSoldier::Wound& x : v.wounds) if (x.age > w->age) w = &x;
            *w = { h.by, 0.0f, 0.0f };
        }
        w->harm = (w->age < rules_->scoring.assist_s ? w->harm : 0.0f) + taken;
        w->age = 0.0f;
        TcSoldier& b = tc_of(h.by);
        b.last_harmed = h.target;
        b.since_harmed = 0.0f;
        if (TcSeat* const s = seat_of(h.by)) {
            s->tc_hit_tick_ = true;
            s->tc_hit_sum_ += h.damage;
        }
    }
    if (h.target < army_.active_count) army_.hit_flash_timer[h.target] = 0.16f;
    tc_struck(h);
    if (hp > 0.0f) tc_tell(h.target, ThinkerWords::kHit, [&](Thinker& t) {
        if (t.hit_s < 4.0f) return std::string{};
        t.hit_s = 0.0f;
        const std::string from = h.arm.kind == TcArmKind::Fire ? "BURNT by a fire next to you" : (h.by == h.target || h.by == kTcNobody ? "HURT" : "HIT from " + tc_thinker_where(h.target, h.from));
        return from + ", " + std::to_string(static_cast<int>(hp)) + "hp left";
    });
    if (me) {
        tc_feel_hit(h, taken);
    } else {
        army_.heard_threat_x[h.target] = h.from.x;
        army_.heard_threat_z[h.target] = h.from.z;
        army_.heard_threat_age[h.target] = 0.0f;
    }
    if (hp <= 0.0f) {
        tc_say(h.target, TcVoice::Death);
        tc_down(h);
        if (ours) tc_hits_friend(h, true);
    } else if (ours) {
        tc_hits_friend(h, false);
    } else if (taken > 8.0f) {
        tc_say(h.target, TcVoice::Pain);
    }
    tc_heard_hit(h);
}

// Whoever is killed with the pin of a grenade pulled lets go of it: it is live, and what is left of the throw takes it a few metres.
void WarSimulation::Impl::tc_let_fall(uint32_t who) {
    constexpr float kPinOut = 0.35f; // s into TC's clip, whatever the hand does after that
    const TcGadgetSpec& spec = GetTcGadgetSpec(KitGadgetId::None);
    const bool me = who == me_;
    const TcTask* const task = me ? nullptr : &tc_[who].task;
    const float since = !me ? (task->id == KitGadgetId::None && task->t < task->out ? task->t : -1.0f)
                      : player_.tc.throw_in > 0.0f ? spec.pull_s + spec.release_s - player_.tc.throw_in : -1.0f;
    if (spec.falls <= 0.0f || since < std::min(kPinOut, spec.pull_s) || (me ? player_.grenades == 0u : army_.grenades_left[who] == 0u)) return;
    GrenadeSpawnReq g;
    const Vec3 eye = tc_feet_of(who) + Vec3{ 0.0f, me ? player_.eye_height : kTcEyeAt[tc_stance_of(who)], 0.0f };
    if (me) {
        const float level = std::cos(player_.pitch);
        const Vec3 fwd{ std::sin(player_.yaw) * level, std::sin(player_.pitch), std::cos(player_.yaw) * level };
        g.vel = (fwd * spec.speed_mps + Vec3{ 0.0f, spec.speed_up_mps, 0.0f }) * spec.falls;
        player_.tc.throw_in = 0.0f;
        player_.tc.holds = false;
        --player_.grenades;
    } else {
        g.vel = task->vel * spec.falls;
        --army_.grenades_left[who];
    }
    g.origin = clamp_spawn_origin_los(collider_, eye, eye + g.vel * 0.05f);
    g.team = tc_team_of(who);
    g.owner_is_player = me;
    g.owner = who;
    g.dropped = true;
    append_grenade(g);
}

// Health is gone. In TC that puts a soldier on the floor, where a medic can still help for a while.
void WarSimulation::Impl::tc_down(const TcHarm& h) {
    if (h.arm.kind == TcArmKind::Vehicle) ++wheel_book_.kills;
    const bool me = h.target == me_;
    const uint32_t t = h.target;
    TcSoldier& v = tc_of(t);
    float& hp = me ? player_.hp : army_.health[t];
    // Stabbed in a takedown, they fall as the scene has it; anything else ends the scene for them
    if (v.scene < 0 || ((v.act - 1u) & 1u) == 0u || !tc_takedowns_[static_cast<size_t>(v.scene)].stabbed) tc_forget_act(t);
    v.life = TcLife::Down;
    v.masked = false;
    v.down_left = tc_man_down_s();
    v.down_harm = std::max(0.0f, -hp);
    v.since_down = 0.0f;
    v.dropped = false;
    v.medic = kTcNobody;
    v.hope = next_f01(main_rng_);
    v.cost_due = true;
    v.killer = h.by;
    v.arm_of_death = h.arm;
    hp = 0.0f;
    const bool head = h.zone == TcBodyZone::Head && h.blast_radius <= 0.0f;
    tc_let_fall(t);
    while (!fallen_lately_.empty() && time_sec_ - fallen_lately_.front().when > 60.0f) fallen_lately_.pop_front();
    fallen_lately_.push_back({ tc_feet_of(t), time_sec_, tc_team_of(t) });

    if (me) {
        tc_player_falls(h, head);
        tc_bury(tc_team_of(t), tc_feet_of(t), h);
        my_fall_ = tc_feet_of(t);
        my_fall_s_ = time_sec_;
    } else {
        army_.alive[t] = 0u;
        if (army_.team[t] == 1u) --post_phase3_t1_delta_;
        else --post_phase3_t2_delta_;
        if (army_.squad_ordered[t]) --post_phase3_obeying_delta_;
        army_.death_timer[t] = 0.001f;
        army_.respawn_timer[t] = tc_respawn_s();
        if (army_.team[t] == 2u && IsRushMode(match_config_.mode)) {
            army_.respawn_timer[t] *= tc_defenders_wait();
        }
        army_.reload_timer[t] = 0.0f;
        const Vec3 at{ army_.pos_x[t], army_.pos_y[t], army_.pos_z[t] };
        if (h.blast_radius > 0.0f) {
            launch_soldier_ragdoll(t, h.from, std::max(4.0f, h.blast_radius), main_rng_, h.blast_power);
        } else {
            tc_collapse(h);
            const bool prone = army_.prone[t] != 0u;
            bool side = false;
            const uint32_t mode = compute_tc_death_mode(army_.yaw[t], prone, head, false, h.from, at, side);
            army_.death_dir_mode[t] = static_cast<uint8_t>(mode);
            army_.was_prone_death[t] = prone ? 1u : 0u;
            army_.death_side_neg[t] = side ? 1u : 0u;
            army_.vel_x[t] = v.fall != 0u ? 0.0f : h.push.x;
            army_.vel_y[t] = v.fall == 0u && mode == kDeathModeProneFlipBack ? 1.8f : 0.0f;
            army_.vel_z[t] = v.fall != 0u ? 0.0f : h.push.z;
            army_.ragdoll_vel_x[t] = army_.ragdoll_vel_y[t] = army_.ragdoll_vel_z[t] = 0.0f;
            army_.ragdoll_spin[t] = army_.ragdoll_angle[t] = 0.0f;
            army_.ragdoll_roll[t] = army_.ragdoll_roll_spin[t] = 0.0f;
            army_.ragdoll_bounced[t] = 0u;
        }
        const uint32_t node = army_.nav_node[t];
        if (node < nav_.node_danger.size()) nav_.node_danger[node] = std::min(10.0f, nav_.node_danger[node] + 2.0f);
        influence_.DepositCasualty(danger_to(army_.team[t]), at.x, at.z, 0.36f);
        tc_grows_loud(at, army_.team[t]);
        tc_bury(army_.team[t], at, h);
        tc_remember(t, h.by_team == army_.team[t] ? kTcNobody : h.by, at); // nobody holds it against one of their own
        army_.fire_reveal_timer[t] = 0.0f;
        if (army_.team[t] == 1u) ++team1_casualties_;
        else ++team2_casualties_;
    }
    tc_credit_kill(h, head);
    if (t < army_.active_count) {
        army_.unspot(t);
        army_.spotted_by_player[t] = 0u;
    }
    if (v.down_harm >= rules_->soldier.man_down_health) tc_die(t);
}

// Nobody can help any more: the death counts from here on.
void WarSimulation::Impl::tc_die(uint32_t who) {
    TcTurn turn(*this, who);
    TcSoldier& v = tc_of(who);
    if (v.life != TcLife::Down) return;
    v.life = TcLife::Dead;
    v.down_left = 0.0f;
    v.streak = 0u;
    if (v.bad_run < 1000u) ++v.bad_run;
    if (who != me_) army_.deaths[who]++;
    else tc_count(TcStat::Death);
}

// What the player notices of a hit: the red edge towards the shooter, the sounds. The view stays where it is, as in TC.
void WarSimulation::Impl::tc_feel_hit(const TcHarm& h, float taken) {
    if (taken < 0.5f) return;
    const float punch = clamp_val(taken / 35.0f, 0.45f, 1.0f);
    player_.damage_flash_timer = 0.52f;
    player_.damage_punch_intensity = std::max(player_.damage_punch_intensity, punch);
    const bool again = player_.since_damaged_timer < 0.9f;
    player_.since_damaged_timer = 0.0f;
    const bool blames = h.blast_radius > 0.0f && h.by != kTcNobody && h.by != me_ &&
                        (h.arm.kind == TcArmKind::Gun || (h.arm.kind == TcArmKind::Gadget && GetTcGadgetSpec(static_cast<KitGadgetId>(h.arm.id), h.by_team).blames));
    const Vec3 mark = blames ? tc_feet_of(h.by) : h.from;
    const float dx = mark.x - player_.pos.x, dz = mark.z - player_.pos.z;
    player_.tc.hurt_by_nobody = h.arm.kind == TcArmKind::Fire || h.arm.kind == TcArmKind::Fall;
    if (!player_.tc.hurt_by_nobody && dx * dx + dz * dz > 0.01f) player_.hit_dir_angle = wrap_angle(std::atan2(dx, dz) - player_.yaw);
    float side = -std::sin(player_.hit_dir_angle); // only for the controller: TC's view does not flinch in multiplayer
    if (std::fabs(side) < 0.25f) side = (sim_tick_ & 1u) == 0u ? 0.48f : -0.48f;
    player_.onfoot_ffb_jolt_x = clamp_val(side * punch, -1.0f, 1.0f);
    player_.onfoot_ffb_jolt_y = clamp_val(0.65f * punch, -1.0f, 1.0f);
    player_.onfoot_ffb_jolt_timer = 0.18f;

    const auto sound = [&](const char* clip, float volume, float pitch_mult) {
        AudioEvent ev;
        ev.type = SoundEventType::CustomSound;
        ev.pos = player_.pos;
        ev.volume = volume;
        ev.pitch = pitch_mult + next_f01(main_rng_) * 0.08f;
        ev.is_player = true;
        ev.sound_name = clip;
        frame_audio_.push_back(std::move(ev));
    };
    if (h.arm.kind == TcArmKind::Fire) { // no blow, and the flames are loud enough
        const auto quarter = [](float hp) { return static_cast<int>(hp / 25.0f); };
        if (!again || quarter(player_.hp) != quarter(player_.hp + taken)) sound("player_injured", 1.0f, 0.96f);
        return;
    }
    frame_audio_.push_back({ SoundEventType::PlayerHitImpact, player_.pos, 1.35f, 0.96f + next_f01(main_rng_) * 0.08f, true });
    if (h.blast_radius > 0.0f) {
        sound("player_hit_blast", 1.55f, 0.96f);
        sound("player_hit_body", 1.50f, 0.86f);
        sound("player_injured", 1.25f, 0.96f);
    } else if (h.arm.kind == TcArmKind::Fall) {
        sound("player_hit_body", 1.40f, 0.92f);
    } else if (h.zone == TcBodyZone::Head) {
        sound("player_hit_head", 1.55f, 0.96f);
        sound("player_hit_bullet", 1.45f, 1.04f);
    } else {
        const bool limb = h.zone == TcBodyZone::Arms || h.zone == TcBodyZone::Legs;
        sound(taken > 45.0f ? "player_hit_sniper" : "player_hit_bullet", 1.50f, limb ? 1.06f : 0.96f);
        sound("player_hit_body", 1.42f, limb ? 1.08f : 0.90f);
    }
}

void WarSimulation::Impl::tc_player_falls(const TcHarm& h, bool head) {
    const std::string name = tc_name_of(h.by);
    const std::string arm = tc_arm_name(h.arm);
    trigger_player_death(h.by == me_ || h.by == kTcNobody ? SpatialGrid::kInvalidId : h.by, h.blast_radius > 0.0f ? 2u : 0u,
                         h.from, head, name.c_str(), h.blast_radius > 0.0f ? "EXPLOSION" : arm.c_str());
    player_.killer_name = name;
    player_.killer_weapon = arm;
    tc_note_killer(h, head);
    if (h.blast_radius > 0.0f && !player_.death_thrown) {
        throw_body(body_of(me_), h.from, std::max(4.0f, h.blast_radius), h.blast_power, main_rng_);
    }
    if (h.blast_radius <= 0.0f) tc_collapse(h);
    player_.death_timer = player_.respawn_delay = tc_respawn_s();
    for (const char* clip : { "getting_killed", "getting_killed_tail" }) {
        AudioEvent ev;
        ev.type = SoundEventType::CustomSound;
        ev.pos = player_.pos;
        ev.volume = 1.4f;
        ev.is_player = true;
        ev.sound_name = clip;
        frame_audio_.push_back(std::move(ev));
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// Explosions and hand grenades
// ---------------------------------------------------------------------------------------------------------------------

// The effect TC gives the explosion of a weapon, in the document of its projectile. `dud`: it struck before it was armed.
uint32_t WarSimulation::Impl::tc_blast_fx(const TcArm& arm, bool dud) {
    constexpr uint32_t frag = TcName("fx/weapons/grenades/frag/fx_grenade_frag_01");
    if (arm.kind == TcArmKind::Gun) return TcName("fx/weapons/weapon_impacts/12g_frag/fx_impact_12g_frag_01");
    if (arm.kind == TcArmKind::Vehicle) return TcName("fx/weapons/gadgets/c4/fx_c4_01");
    if (arm.kind != TcArmKind::Gadget) return frag;
    switch (static_cast<KitGadgetId>(arm.id)) {
    case KitGadgetId::M320GrenadeLauncher: return TcName("sound/explosions/modularmodel/sfx_explosion_40mm_riflegrenade");
    case KitGadgetId::C4Explosive:
    case KitGadgetId::AtMine: return TcName("fx/weapons/gadgets/c4/fx_c4_02_new");
    case KitGadgetId::Claymore: return TcName("fx/weapons/gadgets/fx_claymore_02new");
    case KitGadgetId::M320Smoke: return TcName("fx/vehicles/misc/fx_40mm_smoke");
    case KitGadgetId::Mortar: return TcName("sound/explosions/modularmodel/sfx_explosion_mortar");
    case KitGadgetId::Crossbow:
    case KitGadgetId::CrossbowScoped: return dud ? frag : TcName("fx/weapons/grenades/frag/fx_hebolt_frag_01");
    case KitGadgetId::Javelin: return TcName("fx/weapons/gadgets/c4/fx_c4_01");
    case KitGadgetId::AaMissile: return TcName("fx/weapons/gadgets/fx_claymore_01");
    default: return frag;
    }
}

// An explosion: full damage up to `inner`, down to nothing at `radius`, for walls and people alike. Cover saves whoever
// is wholly behind it, unless this very blast tears it away.
void WarSimulation::Impl::tc_blast(const TcBlast& b) {
    if (b.radius <= 0.0f) return;
    const DestructionWorld::Mark before = destruction_.Now();
    destruction_.Blast(b.pos, b.inner, b.radius, b.damage, b.kind, b.impulse);
    destruction_.Blame(before, b.by, b.team, b.normal);
    tc_power_shaken(b);
    tc_dazzled(b);

    // Whoever is in reach, in a fixed order (the lists of the grid depend on the threads)
    const float reach = b.radius + 4.0f;
    std::vector<uint32_t>& reached = blast_near_;
    reached.clear();
    const int x0 = grid_.cell_x(b.pos.x - reach), x1 = grid_.cell_x(b.pos.x + reach);
    const int z0 = grid_.cell_z(b.pos.z - reach), z1 = grid_.cell_z(b.pos.z + reach);
    for (int cz = z0; cz <= z1; ++cz) {
        for (int cx = x0; cx <= x1; ++cx) {
            uint32_t s = grid_.cell_head[static_cast<uint32_t>(cz * SpatialGrid::kGridDim + cx)].load(std::memory_order_relaxed);
            for (; s != SpatialGrid::kInvalidId; s = grid_.next_soldier[s]) {
                if (!tc_on_the_field(s) || !tc_may_hurt(b.by, b.team, s)) continue;
                if (distance_sq({ army_.pos_x[s], army_.pos_y[s] + 0.9f, army_.pos_z[s] }, b.pos) < (reach + 1.0f) * (reach + 1.0f)) reached.push_back(s);
            }
        }
    }
    std::sort(reached.begin(), reached.end());
    if (tc_is_up(me_) && player_.in_vehicle_idx < 0 && tc_may_hurt(b.by, b.team, me_)) reached.push_back(me_);

    const float power = clamp_val(std::sqrt(b.impulse / 2000.0f), 0.5f, 1.8f);
    for (const uint32_t s : reached) {
        const Vec3 feet = tc_feet_of(s);
        const uint32_t stance = tc_stance_of(s);
        const float d = std::max(0.0f, blast_distance_to_body(b.pos, feet, kTcHeadAt[stance]) - 0.15f);
        const float share = tc_blast_falloff(d, b.inner, b.radius);
        bool open = b.through || d < 0.2f;
        for (const float at : { kTcChestAt[stance], kTcHeadAt[stance], kTcHipsAt[stance] }) {
            if (open) break;
            ShotHit h;
            open = !tc_ray(b.pos, { feet.x, feet.y + at, feet.z }, h, UINT32_MAX, false);
        }
        if (!open) continue;
        if (s != b.by && b.deafens) tc_suppress(s, tc_team_of(s) == b.team ? kTcNobody : b.by, 0.9f * saturate(1.0f - d / reach));
        if (share <= 0.0f) continue;
        TcHarm h;
        h.target = s;
        h.by = b.by;
        h.by_team = b.team;
        h.damage = b.damage * share * (tc_has_perk(s, TcSpecialization::ExplosiveResist) ? 0.85f : 1.0f);
        h.arm = b.arm;
        h.from = b.pos;
        h.blast_radius = b.radius;
        h.blast_power = power;
        h.distance = b.by != kTcNobody ? distance(tc_feet_of(b.by), feet) : 0.0f;
        tc_hurt(h);
    }
    if (b.deafens) tc_heard_blast(b.pos, reached);

    loose_debris_.Push(b.pos, b.radius, b.impulse);
    for (TcKit& k : tc_kits_) {
        const uint32_t h = (k.id + static_cast<uint32_t>(sim_tick_)) * 2654435761u;
        const auto some = [&](uint32_t shift) { return static_cast<float>((h >> shift) & 255u) / 127.5f - 1.0f; };
        DebrisSystem::Blow(k.gun, b.pos, b.radius, b.impulse, { some(0u), some(8u), some(16u) });
    }
    if (b.deafens) {
        influence_.DepositExplosion(danger_by(b.team), b.pos.x, b.pos.z, std::max(10.0f, b.radius * 2.2f), 0.55f);
        queue_explosion_shockwave(b.pos, std::max(7.0f, b.radius));
    }
    if (!wheels_.empty()) tc_wheels_blast(b, b.off == 0u ? kNoWheel : b.off - 1u);
    // Crates, sensors and charges lying there; the charges go up as well
    for (TcThing& t : tc_things_) {
        if (t.health <= 0.0f || (t.team == b.team && t.owner != b.by && !rule(TcRule::FriendlyFire))) continue;
        const float d = std::max(0.0f, distance(t.pos, b.pos) - 0.2f), share = tc_blast_falloff(d, b.inner, b.radius);
        ShotHit h;
        if (share <= 0.0f || (d > 0.3f && tc_ray(b.pos, t.pos + t.normal * 0.15f, h, UINT32_MAX, false))) continue;
        tc_hurt_thing(t, b.damage * share, b.by, b.arm);
    }

    if (b.fx != 0u) frame_fx_.push_back({ b.fx, b.pos, normalize(b.normal, { 0.0f, 1.0f, 0.0f }), 1.0f });
    const float cam2 = distance_sq(b.pos, ears_near(b.pos));
    if (cam2 < 250.0f * 250.0f && b.deafens) recent_explosion_energy_ = std::min(1.0f, recent_explosion_energy_ + 0.30f);
    if (!tc_own_fx_) {
        const float size = b.deafens ? clamp_val(b.radius, 5.0f, 9.0f) : 2.6f;
        EmitTcExplosion(b.pos, size, b.deafens ? 1.0f : 0.5f, false, main_rng_,
            [&](const ExplosionParticleSpec& spec) { append_explosion_particle(spec); }, [](const ExplosionDebrisSpec&) {});
        frame_audio_.push_back({ SoundEventType::Explosion, b.pos, cam2 < 38.0f * 38.0f ? 1.25f : 1.0f, 0.92f + next_f01(main_rng_) * 0.14f });
        tc_made_by(frame_audio_.back(), b.by);
    }
    if (b.deafens) {
        // What it leaves behind on the surface next to it
        ShotHit h;
        if (tc_ray(b.pos, b.pos - normalize(b.normal, { 0.0f, 1.0f, 0.0f }) * 1.2f, h, UINT32_MAX, true)) {
            StoredBulletDecal d;
            d.world_pos = h.pos + h.normal * 0.02f;
            d.world_normal = h.normal;
            d.size = clamp_val(b.radius * 0.32f, 1.1f, 2.4f);
            d.max_age = 120.0f;
            d.kind = 3u;
            d.seed = next_f01(main_rng_);
            d.placement = h.placement == UINT32_MAX ? -1 : static_cast<int32_t>(h.placement);
            d.piece = static_cast<uint8_t>(h.piece);
            add_bullet_decal(d);
            if (b.fx != 0u) {
                TcFxEvent& shown = frame_fx_.back();
                shown.ground = h.surface;
                shown.ground_pos = d.world_pos;
                shown.ground_dir = h.normal;
            }
        }
    }
}

// Hand grenades and air-burst shells: they fly, bounce, roll and go off when the fuse has burnt down.
void WarSimulation::Impl::tc_update_grenades(float dt) {
    constexpr float kRadius = 0.04f;
    for (ActiveGrenade& g : grenades_) {
        if (!g.alive) continue;
        const TcGadgetSpec& spec = GetTcGadgetSpec(g.kind);
        if (g.serial == 0u) g.serial = ++tc_grenade_serial_;
        g.prev_pos = g.pos;
        g.fuse_timer -= dt;
        float left = g.resting ? 0.0f : dt;
        for (int k = 0; k < 6 && left > 1e-5f; ++k) {
            const float step = std::min(left, 1.0f / 60.0f);
            const Vec3 v0 = g.vel;
            g.vel.y -= spec.gravity_mps2 * step;
            const Vec3 move = (v0 + g.vel) * (0.5f * step);
            const float len = length(move);
            if (len < 1e-6f) { left -= step; continue; }
            const Vec3 dir = move / len;
            ShotHit h;
            if (!tc_ray(g.pos, g.pos + dir * (len + kRadius), h, UINT32_MAX, false)) {
                g.pos += move;
                left -= step;
                continue;
            }
            if (h.glass) {
                destruction_.Hit(h.placement, h.piece, h.pos, dir, 30.0f, DestructHit::Bullet, 80.0f);
                g.pos = h.pos + dir * 0.05f;
                g.vel = g.vel * 0.7f;
                left -= step;
                continue;
            }
            const float reached = std::max(0.0f, distance(g.pos, h.pos) - kRadius);
            g.pos = g.pos + dir * std::min(reached, len) + h.normal * 0.002f;
            const float into = dot(g.vel, h.normal);
            const Vec3 along = g.vel - h.normal * into;
            if (into < 0.0f) {
                g.vel = (along - h.normal * into) * spec.bounce;
                if (into < -1.2f) {
                    AudioEvent ev;
                    ev.type = SoundEventType::CustomSound;
                    ev.sound_name = "grenade_bounce";
                    ev.pos = g.pos;
                    ev.volume = clamp_val(-into * 0.12f, 0.25f, 0.9f);
                    ev.max_dist = 45.0f;
                    ev.tc_surface = static_cast<uint8_t>(h.surface);
                    frame_audio_.push_back(std::move(ev));
                }
            }
            if (h.normal.y > 0.7f && length_sq(g.vel) < spec.rest_mps * spec.rest_mps) {
                g.vel = {};
                g.resting = true;
                break;
            }
            left -= step * clamp_val(reached / len, 0.15f, 1.0f);
        }
        if (g.fuse_timer > 0.0f && std::fabs(g.pos.x) < 2000.0f && g.pos.y > -500.0f) {
            // Somebody next to it has seen it land
            if (!g.called && g.fuse_timer < 2.2f && distance_sq(g.pos, ears_near(g.pos)) < 60.0f * 60.0f) {
                g.called = true;
                const int cx = grid_.cell_x(g.pos.x), cz = grid_.cell_z(g.pos.z);
                uint32_t who = kTcNobody;
                uint32_t s = grid_.cell_head[static_cast<uint32_t>(cz * SpatialGrid::kGridDim + cx)].load(std::memory_order_relaxed);
                for (; s != SpatialGrid::kInvalidId; s = grid_.next_soldier[s]) {
                    if (s < who && tc_is_up(s) && army_.team[s] != g.team && distance_sq(tc_feet_of(s), g.pos) < 7.0f * 7.0f) who = s;
                }
                tc_say(who, TcVoice::IncomingGrenade);
            }
            continue;
        }
        g.alive = 0u;
        if (g.fuse_timer > 0.0f) continue; // fell out of the world
        TcBlast b;
        b.pos = g.pos + Vec3{ 0.0f, 0.08f, 0.0f };
        b.damage = spec.blast_damage;
        b.inner = spec.blast_inner_m;
        b.radius = spec.blast_radius_m;
        b.impulse = spec.blast_impulse;
        b.kind = DestructHit::FragBlast;
        b.by = g.owner_is_player ? me_ : g.owner;
        b.team = g.team;
        b.arm = g.kind == KitGadgetId::None ? TcArm{ TcArmKind::Grenade, 0u } : TcArm{ TcArmKind::Gadget, static_cast<uint8_t>(g.kind) };
        b.fx = tc_blast_fx(b.arm);
        tc_blast(b);
    }
    std::erase_if(grenades_, [](const ActiveGrenade& g) { return g.alive == 0u; });
}

// The launchers bots know how to use
static bool bots_fire(KitGadgetId g) {
    return g == KitGadgetId::AtLauncher || g == KitGadgetId::M320GrenadeLauncher || g == KitGadgetId::M320Lvg || g == KitGadgetId::M26Frag || IsCrossbow(g);
}

bool WarSimulation::Impl::tc_fires(KitGadgetId g) const { return bots_fire(g) && (bots_use_bows_ || !IsCrossbow(g)); }

// ---------------------------------------------------------------------------------------------------------------------
// Bots at the trigger
// ---------------------------------------------------------------------------------------------------------------------

// A soldier picks up what the kit holds, when deploying.
void WarSimulation::Impl::tc_arm_bot(uint32_t i) {
    const BotGear& gear = army_.gear[i];
    const size_t side = UniformOf(army_.team[i]) - 1u;
    tc_guns_[i] = EvalTcShotBallistics(bot_gun_spec(i, side, std::min<uint32_t>(army_.kit_id[i], 4u)), GearSelection(gear));
    const TcEvaluatedShotBallistics& gun = tc_guns_[i];
    TcSoldier& s = tc_[i];
    tc_leave_place(i);
    const TcTalent talent = s.talent;
    const int32_t score = s.score;
    const uint16_t bad_run = s.bad_run;
    const uint8_t perks = s.perks;
    const TcSpecialization own = static_cast<TcSpecialization>(gear.specialization & 7u);
    tc_leave_charges(i);
    s = TcSoldier{};
    s.talent = talent;
    s.pause = 1.4f * next_f01(army_.rng_state[i]); // nobody is off the mark in the same instant
    s.sway.t = 120.0f * next_f01(army_.rng_state[i]);
    s.sway.breath = rules_->soldier.breath_hold_s;
    s.score = score;
    s.bad_run = bad_run;
    s.perks = static_cast<uint8_t>(perks | (1u << static_cast<uint32_t>(own)));
    s.protect = rules_->soldier.spawn_protection_s;
    s.protect_ends = true;
    army_.ammo_clip[i] = static_cast<float>(gun.mag_size);
    s.reserve = static_cast<int16_t>(std::min(30000, static_cast<int32_t>(gun.MaxReserve() * (own == TcSpecialization::Ammo ? 1.5f : 1.0f))));
    const TcEvaluatedShotBallistics pistol = EvalTcShotBallistics(SidearmSpecFor(GearSelection(gear), army_.team[i]), GearSelection(gear));
    army_.sidearm_ammo[i] = static_cast<float>(pistol.mag_size);
    s.pistol_reserve = static_cast<int16_t>(std::clamp(static_cast<int32_t>(pistol.MaxReserve() * (own == TcSpecialization::Ammo ? 1.5f : 1.0f)), 0, 30000));
    army_.grenades_left[i] = static_cast<uint8_t>(1 + GetTcGadgetSpec(KitGadgetId::None).max_reserve + (own == TcSpecialization::Grenades ? 1 : 0));
    army_.rockets_left[i] = 0u;
    const KitGadgetId g1 = static_cast<KitGadgetId>(gear.gadget1);
    if (tc_fires(g1) || (!wheels_.empty() && IsTcLauncher(g1))) {
        s.launcher_rounds = static_cast<uint8_t>(clamp_val(TcGadgetRounds(g1, s.perks), 1, 20));
    }
    s.launcher_wait = 3.0f + 9.0f * next_f01(army_.rng_state[i]);
    for (size_t k = 0u; k < 2u; ++k) {
        const KitGadgetId g = static_cast<KitGadgetId>(k == 0u ? gear.gadget1 : gear.gadget2);
        if (g != KitGadgetId::None) s.gadget_left[k] = static_cast<uint8_t>(clamp_val(TcGadgetRounds(g, s.perks), 1, 20));
    }
    s.gadget_wait = 2.0f + 6.0f * next_f01(army_.rng_state[i]);
    tc_dress(i);
    if (s.carries != TcCarries::All) {
        army_.gear[i].gadget1 = army_.gear[i].gadget2 = static_cast<uint8_t>(KitGadgetId::None);
        army_.active_slot[i] = static_cast<uint8_t>(s.carries == TcCarries::Knife ? KitEquipSlot::Knife : KitEquipSlot::Sidearm);
        army_.grenades_left[i] = s.launcher_rounds = s.gadget_left[0] = s.gadget_left[1] = 0u;
        army_.ammo_clip[i] = 0.0f;
        s.reserve = 0;
        if (s.carries == TcCarries::Knife && tc_is_guest(i) && guest_mines_ > 0u) {
            army_.gear[i].gadget2 = static_cast<uint8_t>(KitGadgetId::Claymore);
            s.gadget_left[1] = guest_mines_;
        }
    }
    if (tc_is_guest(i) && s.carries != TcCarries::Knife) s.pause = 18.0f; // quiet now, until the others are here
    if (tc_gun_master()) tc_take_level(i, true);
}

// How far a gun is of use to a bot, in metres.
static float tc_gun_reach(const TcEvaluatedShotBallistics& gun) {
    if (gun.pellets_per_shot > 1u) return 24.0f;
    if (gun.blast_radius_m > 0.0f) return 35.0f;
    if (gun.time_to_live_s > 2.0f) return 400.0f;                    // sniper rifles
    if (gun.muzzle_speed_mps < 480.0f) return 60.0f;                 // PDWs, pistols
    return 130.0f;
}

// How a bot has to throw a hand grenade for it to come down there. The arm always gives the same push, only the angle counts:
// flat under a ceiling, or high over a wall. False: there is always something in the way.
bool WarSimulation::Impl::tc_lob(uint32_t i, const Vec3& from, const Vec3& to, uint64_t& rng, Vec3& vel) const {
    const TcGadgetSpec& spec = GetTcGadgetSpec(KitGadgetId::None);
    const float v = std::max(8.0f, spec.speed_mps), g = std::max(1.0f, spec.gravity_mps2), v2 = v * v;
    for (int t = 0; t < 4; ++t) {
        const float loose = 0.8f * static_cast<float>(t); // if not right there, then next to it
        const float dx = to.x + rand_signed(rng) * loose - from.x, dz = to.z + rand_signed(rng) * loose - from.z, dy = to.y - from.y;
        const float d = std::sqrt(dx * dx + dz * dz), x = std::max(3.0f, d * (1.0f - spec.bounce * spec.bounce)); // it hops on
        const float root = v2 * v2 - g * (g * x * x + 2.0f * dy * v2);
        if (d < 1.0f || root < 0.0f) continue; // nobody throws that far
        for (const float sign : { -1.0f, 1.0f }) {
            const float tilt = (v2 + sign * std::sqrt(root)) / (g * x), c = 1.0f / std::sqrt(1.0f + tilt * tilt), s = tilt * c;
            const float time = x / (v * c);
            if (time > 2.4f) continue;
            const Vec3 push{ dx / d * v * c, v * s, dz / d * v * c };
            Vec3 a = from;
            bool free = true;
            for (int k = 1; k <= 5 && free; ++k) {
                const float q = time * static_cast<float>(k) * 0.2f;
                const Vec3 b = from + push * q - Vec3{ 0.0f, 0.5f * g * q * q - (k == 5 ? 0.35f : 0.0f), 0.0f };
                free = collider_.HasLineOfSight(a, b);
                a = b;
            }
            if (!free) continue;
            const float off = deg_to_rad(lerp(4.5f, 1.0f, tc_[i].talent.aim)), turn = bell(rng) * off;
            vel = { push.x * std::cos(turn) + push.z * std::sin(turn), push.y * (1.0f + 0.7f * bell(rng) * off), push.z * std::cos(turn) - push.x * std::sin(turn) };
            return true;
        }
    }
    return false;
}

// How wide the shots of the gun in a bot's hands go right now.
TcEvaluatedSpreadResult WarSimulation::Impl::tc_bot_cone(uint32_t i, const TcWeaponBallisticSpec& spec, const KitLoadoutSelection& sel) const {
    const TcSoldier& me = tc_[i];
    const uint32_t stance = tc_stance_of(i);
    const float pace = std::sqrt(army_.vel_x[i] * army_.vel_x[i] + army_.vel_z[i] * army_.vel_z[i]) / std::max(0.1f, rules_->movement.speed[stance]);
    TcEvaluatedSpreadResult s = EvalTcGunSpreadCone(spec, sel, me.aims, stance == 1u, stance == 2u, pace > 0.05f, false, army_.sprinting[i] != 0u, true, stance == 2u,
        pace, ShakenShare(me.suppression, rules_->soldier));
    WidenByShake(me.feel, s.cone);
    return s;
}

// The gun in a bot's hands between two shots, on a worker. It does what the player's does; they work against the kick with a
// hand that is a moment late, steadier with some than with others.
void WarSimulation::Impl::tc_hold_gun(uint32_t i, float dt) {
    TcSoldier& me = tc_[i];
    const uint8_t stance = static_cast<uint8_t>(tc_stance_of(i));
    if (stance != me.gun_stance) {
        ShakeGun(me.feel, tc_guns_[i].handling.stance_shake[me.gun_stance][stance]);
        me.gun_stance = stance;
    }
    if (army_.combat_ready_timer[i] <= 0.0f && army_.fire_cooldown[i] <= 0.0f && me.feel.Quiet()) { // nobody to aim at
        me.feel.cone_deg = 0.0f;
        me.sway.breath = rules_->soldier.breath_hold_s;
        me.aims = false;
        return;
    }
    const KitLoadoutSelection sel = GearSelection(army_.gear[i]);
    const uint8_t team = army_.team[i];
    const bool pistol = army_.active_slot[i] == static_cast<uint8_t>(KitEquipSlot::Sidearm);
    const TcWeaponBallisticSpec& spec = pistol ? SidearmSpecFor(sel, team) : bot_gun_spec(i, UniformOf(team) - 1u, std::min<uint32_t>(army_.kit_id[i], 4u));
    SettleGun(me.feel, tc_bot_cone(i, spec, sel), spec.handling, dt);
    const float sees = 1.0f - std::exp(-dt / lerp(0.42f, 0.13f, me.talent.aim));
    TurnAgainst(me.feel.want_up, me.feel.up, -me.feel.up * sees);
    TurnAgainst(me.feel.want_side, me.feel.side, -me.feel.side * sees);
    army_.recoil_pitch[i] = me.feel.up;
    army_.recoil_yaw[i] = me.feel.side;

    const TcSightView& sight = SightViewFor(sel, static_cast<KitId>(std::min<uint32_t>(army_.kit_id[i], 4u)), team, pistol);
    const bool holds = me.aims && sight.breath_control && army_.fire_cooldown[i] < 0.7f && me.talent.wits > 0.25f; // a few never think of it
    StepDrift(me.sway, rules_->soldier, holds, dt);
    me.sway.loose = clamp_val(me.sway.loose + (stance == 2u && sel.underbarrel == UnderbarrelAttachment::Bipod ? -4.0f : 4.0f) * dt, 0.0f, 1.0f);
}

// A bot pulls the trigger, on a worker: its own gun with TC's cadence, magazine, spread and recoil. It misses because of
// its aim: off the mark when a burst begins, late behind whoever runs across, worse under fire.
void WarSimulation::Impl::tc_bot_fire(uint32_t i, const TcBotAim& aim, uint64_t& rng, WorkerScratch& ws, const Vec3& cam_ref) {
    TcSoldier& me = tc_[i];
    const uint8_t team = army_.team[i];
    const float dist = std::max(0.5f, length(aim.to));
    const uint32_t stance = tc_stance_of(i);
    const float speed2 = army_.vel_x[i] * army_.vel_x[i] + army_.vel_z[i] * army_.vel_z[i];
    const bool moving = speed2 > 0.65f * 0.65f;
    const BotGear& gear = army_.gear[i];
    const Vec3 line = aim.to / dist;

    const auto shoot = [&](const TcArm& arm, const TcEvaluatedShotBallistics* gun, const Vec3& dir, float speed, bool tracer, uint8_t kind, bool first = true) {
        ActiveProjectile p;
        Vec3 from = aim.eye + dir * 0.45f;
        ShotHit h;
        if (tc_ray(aim.eye, from, h, UINT32_MAX, false)) from = aim.eye;
        p.pos = p.prev_pos = p.launch_origin = from;
        p.vel = dir * speed;
        p.color = tracer_color_for(team, kind);
        p.thickness = kBotWeapons[kind].tracer_thickness;
        p.intensity = kBotWeapons[kind].tracer_intensity;
        p.team = team;
        p.weapon_type = kind;
        p.owner_is_player = 0u;
        p.alive = 1u;
        p.owner_soldier_id = i;
        p.draw_tracer = tracer ? 1u : 0u;
        tc_load_round(p, arm, gun);
        p.tc.meant = aim.who;
        p.tc.report = first ? (gun && gun->is_silenced ? 2u : 1u) : 0u;
        ws.new_projectiles.push_back({ i, p });
        return from;
    };
    const float cam_d2 = distance_sq(aim.eye, cam_ref);
    const auto flash = [&](const Vec3& at, const Vec3& dir, bool rocket) {
        if (cam_d2 > 160.0f * 160.0f) return;
        ActiveParticle mf;
        mf.pos = at + dir * 0.35f - Vec3{ 0.0f, 0.12f, 0.0f };
        mf.vel = dir * 3.0f;
        mf.color = rocket ? Vec4{ 1.0f, 0.65f, 0.20f, 1.0f } : Vec4{ 1.0f, 0.88f, 0.45f, 1.0f };
        mf.size = rocket ? 0.56f : 0.24f;
        mf.growth = rocket ? 0.85f : 0.40f;
        mf.age = 0.0f;
        mf.max_life = 0.06f;
        mf.rotation = next_f01(rng) * kTwoPi;
        mf.emissive = 3.4f;
        mf.drag = 2.0f;
        mf.gravity = 0.0f;
        mf.type = static_cast<uint32_t>(ParticleType::MuzzleFlash);
        mf.alive = 1u;
        ws.new_particles.push_back({ i, mf });
    };
    const auto lift = [](float d, float speed, float g) { const float t = d / std::max(20.0f, speed); return 0.5f * g * t * t; };
    const Vec3 right{ line.z, 0.0f, -line.x };

    if (me.carries == TcCarries::Knife && tc_gun_master()) return;
    // A rocket or a 40 mm grenade for a group, or for somebody who will not come out. Whoever has nothing else takes it for everybody
    const bool only = me.carries == TcCarries::Launcher;
    const uint8_t keeps = wheels_.empty() || gear.gadget1 != static_cast<uint8_t>(KitGadgetId::AtLauncher) ? 0u : 3u; // for what drives
    const bool second = IsCrossbow(static_cast<KitGadgetId>(gear.gadget2)) && !tc_fires(static_cast<KitGadgetId>(gear.gadget1)); // a support man has it there
    const KitGadgetId tool = static_cast<KitGadgetId>(second ? gear.gadget2 : gear.gadget1);
    const KitEquipSlot place = second ? KitEquipSlot::Gadget2 : KitEquipSlot::Gadget1;
    uint8_t& stock = second ? me.gadget_left[1] : me.launcher_rounds;
    const bool bow = IsCrossbow(tool);
    const uint8_t bolt = bow && stock > 0u && me.launcher_wait <= 0.0f && !moving ? tc_bolt_for(aim, dist) : kCrossbowBolts;
    if (stock > keeps && me.launcher_wait <= 0.0f && bots_fire(tool) &&
        (bow ? bolt < kCrossbowBolts : only ? dist > 5.0f && dist < 60.0f : stance != 2u && !moving && dist > 12.0f && dist < 75.0f && (aim.crowd || !aim.sees))) {
        const TcGadgetSpec& spec = TcShotSpec(tool, bolt, army_.team[i]);
        const float off = deg_to_rad(bow ? lerp(1.1f, 0.25f, me.talent.aim) : lerp(2.0f, 0.5f, me.talent.aim));
        const float flies = spec.FlightTo(dist);
        Vec3 to = aim.to + Vec3{ 0.0f, 0.5f * spec.gravity_mps2 * flies * flies - (bow ? 0.0f : 0.7f), 0.0f };
        if (bow && aim.sees) to = to + aim.target_vel * (flies * me.talent.wits);
        const Vec3 dir = normalize(normalize(to) + right * (bell(rng) * off) + Vec3{ 0.0f, bell(rng) * off, 0.0f });
        ShotHit h;
        if (!tc_ray(aim.eye, aim.eye + dir * std::min(9.0f, dist * 0.7f), h, UINT32_MAX, true) && tc_line_is_free(i, aim.eye, aim.to) &&
            !(spec.lowers && tc_comrade_ahead(i, aim.eye, dir)) &&
            tc_spares_ours(i, aim.eye + aim.to, spec.blast_radius_m, rng)) {
            if (army_.active_slot[i] != static_cast<uint8_t>(place)) { // it has to be in the hands first
                const bool at_hand = assets::HeldPrimaryKey(GearSelection(gear), team).launcher != 0u;
                army_.active_slot[i] = static_cast<uint8_t>(place);
                army_.fire_cooldown[i] = (at_hand ? tc_guns_[i].handling.swap_s : std::max(0.4f, spec.deploy_s)) + 0.3f * (1.0f - me.talent.reflex);
                if (bow) me.bolt = bolt;
                me.halt = std::max(me.halt, army_.fire_cooldown[i] + 0.5f);
                me.burst_left = 0;
                return;
            }
            --stock;
            me.launcher_wait = only ? std::max(1.0f, spec.reload_s) + 0.6f * next_f01(rng) : 14.0f + 16.0f * next_f01(rng);
            army_.fire_cooldown[i] = 1.3f;
            army_.active_slot[i] = static_cast<uint8_t>(place);
            const bool quiet = bow && GadgetGunSpec(tool, team).handling.silenced;
            army_.muzzle_timer[i] = 0.12f;
            me.hushed = quiet;
            army_.combat_ready_timer[i] = 2.2f;
            if (bow) me.bolt = bolt;
            const Vec3 at = shoot({ TcArmKind::Gadget, static_cast<uint8_t>(tool), bow ? bolt : uint8_t{ 0u } }, nullptr, dir, spec.LeavesWith(), true, bow ? 0u : 2u);
            if (quiet) ws.new_projectiles.back().item.tc.report = 2u;
            if (!bow) flash(at, dir, true);
            if (cam_d2 < 280.0f * 280.0f) {
                AudioEvent ae;
                ae.type = SoundEventType::RocketLaunch;
                ae.pos = at;
                ae.volume = 0.96f;
                ae.pitch = 0.95f + next_f01(rng) * 0.1f;
                ae.team = team;
                ae.max_dist = quiet ? 60.0f : 400.0f;
                ae.gadget_id = static_cast<uint16_t>(tool);
                ae.primary_weapon_id = tc_gun_above(i, tool);
                ws.new_audio.push_back({ i, std::move(ae) });
            }
            return;
        }
    }
    if (aim.lobs) {
        me.launcher_wait = std::max(me.launcher_wait, 1.5f); // not from here
        return;
    }
    if (only) return;

    // The pistol is quicker than a new magazine when they are close
    const TcEvaluatedShotBallistics& rifle = tc_guns_[i];
    const bool dry = army_.ammo_clip[i] < 1.0f, no_rifle = tc_on_pistol(i);
    const bool pistol = dry && (no_rifle || dist < 22.0f) && army_.sidearm_ammo[i] >= 1.0f;
    if (no_rifle && !pistol && me.pistol_reserve <= 0) return; // only the knife is left
    if (dry && !pistol) {
        army_.reload_timer[i] = no_rifle ? EvalTcShotBallistics(SidearmSpecFor(GearSelection(gear), team), GearSelection(gear)).reload_empty_s : rifle.reload_empty_s;
        army_.fire_cooldown[i] = 0.1f;
        return;
    }
    const uint8_t slot = static_cast<uint8_t>(pistol ? KitEquipSlot::Sidearm : KitEquipSlot::Primary);
    if (army_.active_slot[i] != slot) {
        army_.active_slot[i] = slot;
        army_.fire_cooldown[i] = std::max(0.35f, pistol ? SidearmSpecFor(GearSelection(gear), team).handling.deploy_s : rifle.handling.deploy_s);
        me.burst_left = 0;
        return;
    }
    const KitLoadoutSelection sel = GearSelection(gear);
    const TcWeaponBallisticSpec& spec = pistol ? SidearmSpecFor(sel, team) : bot_gun_spec(i, UniformOf(team) - 1u, std::min<uint32_t>(army_.kit_id[i], 4u));
    const TcEvaluatedShotBallistics side_gun = pistol ? EvalTcShotBallistics(spec, sel) : TcEvaluatedShotBallistics{};
    const TcEvaluatedShotBallistics& gun = pistol ? side_gun : rifle;
    if (dist > tc_gun_reach(gun) && !(aim.pins && gun.pellets_per_shot <= 1u && dist < 130.0f)) {
        army_.fire_cooldown[i] = 0.3f; // too far for this gun: get closer
        return;
    }

    if (gun.handling.lowers && tc_comrade_ahead(i, aim.eye, aim.to)) { // it goes down in front of comrades: past them, then
        me.lowers_s = 0.3f;
        me.burst_left = 0;
        army_.burst_shots_fired[i] = 0u;
        army_.fire_cooldown[i] = 0.1f;
        me.halt = 0.0f;
        me.halt_wait = std::max(me.halt_wait, 0.6f);
        tc_steps_aside(i, aim, 0.0f, rng);
        return;
    }

    const bool automatic = (gun.handling.fire_modes & 1u) != 0u && !pistol;
    const bool lmg = army_.weapon_type[i] == 1u && gun.mag_size >= 60;
    me.aims = dist > 6.0f && army_.aim_blend[i] > 0.5f;
    if (me.burst_left <= 0 && dist > 15.0f && std::abs(me.feel.up) + std::abs(me.feel.side) > deg_to_rad(lerp(1.2f, 0.3f, me.talent.aim))) {
        army_.fire_cooldown[i] = 0.04f; // let the gun come down first
        return;
    }
    if (me.burst_left <= 0) {
        // A new burst: how long, and how far off the mark
        int rounds = 1;
        if (automatic) {
            if (aim.pins) rounds = lmg ? 14 : 6;
            else if (dist < 10.0f) rounds = 12;
            else if (dist < 22.0f) rounds = 7;
            else if (dist < 40.0f) rounds = 4;
            else rounds = 3;
            if (lmg) rounds += rounds / 2;
            rounds = std::max(2, static_cast<int>(static_cast<float>(rounds) * (0.7f + 0.6f * next_f01(rng))));
        }
        me.burst_left = static_cast<int16_t>(rounds);
        float off = deg_to_rad(lerp(2.6f, 0.45f, me.talent.aim));
        if (army_.own_sight_age[i] < 0.3f && army_.burst_shots_fired[i] == 0u) off *= lerp(1.6f, 0.9f, me.ready); // a snap shot, or the one they were waiting for
        if (moving) off *= 1.45f;
        if (stance == 1u) off *= 0.85f;
        else if (stance == 2u) off *= 0.7f;
        off *= 1.0f + 1.3f * me.suppression;
        if (!aim.sees) off *= 1.7f;
        if (me.glare > 0.0f) off = std::hypot(off, deg_to_rad(kGlareWidens) * me.glare); // a lamp in their eyes
        // Always a little behind whoever runs across
        const float across = aim.sees ? std::fabs(dot(aim.target_vel, right)) : 0.0f;
        const float late = across * lerp(0.19f, 0.04f, me.talent.reflex) / dist;
        me.aim_x = bell(rng) * std::sqrt(off * off + late * late);
        me.aim_y = bell(rng) * off * 0.75f;
    }

    const TcEvaluatedSpreadResult cone = tc_bot_cone(i, spec, sel);
    // The sight drifts, and they follow it as well as they can: not at all to be done while it races after a held breath
    const Vec2 drift = DriftOf(me.sway, SightViewFor(sel, static_cast<KitId>(std::min<uint32_t>(army_.kit_id[i], 4u)), team, pistol));
    const float behind = me.aims ? std::min(1.0f, lerp(0.6f, 0.15f, me.talent.aim) * me.sway.pace) : 0.0f;
    const float beat = automatic ? 60.0f / std::max(60.0f, gun.rate_of_fire_rpm)
                                 : std::max(gun.fire_interval_s, (gun.handling.fire_modes & 24u) != 0u ? 0.0f : 0.16f + 0.004f * std::min(dist, 60.0f));
    float wait = -me.late;
    int shots = 0;
    do {
        float& clip = pistol ? army_.sidearm_ammo[i] : army_.ammo_clip[i];
        if (clip < 1.0f) break;
        const float lead_t = dist / std::max(50.0f, gun.muzzle_speed_mps);
        const Vec3 lead = aim.sees ? aim.target_vel * (lead_t * lerp(0.5f, 1.05f, me.talent.wits)) : Vec3{};
        const Vec3 at_target = normalize(aim.to + lead + Vec3{ 0.0f, lift(dist, gun.muzzle_speed_mps, gun.gravity_mps2), 0.0f }, line);
        const Vec3 dir = normalize(at_target + right * (me.aim_x + me.feel.side + drift.x * behind) + Vec3{ 0.0f, me.aim_y + me.feel.up + drift.y * behind, 0.0f }, line);
        if (rule(TcRule::FriendlyFire) && tc_holds_fire(i, aim, dir * dist, clamp_val(me.feel.cone_deg, cone.cone.min_angle_deg, cone.cone.max_angle_deg), rng)) break;
        clip -= 1.0f;
        const float pellet_half = gun.handling.has_pellet_cone ? gun.handling.pellet_cone.min_angle_deg : (gun.pellets_per_shot > 1u ? 2.0f : 0.0f);
        const auto scatter = [&](const Vec3& d, float deg) {
            const float r1 = next_f01(rng), r2 = next_f01(rng);
            return WithinCone(d, deg, r1, r2);
        };
        const Vec3 shot = scatter(dir, clamp_val(me.feel.cone_deg, cone.cone.min_angle_deg, cone.cone.max_angle_deg));
        const uint8_t kind = lmg ? 1u : (gun.time_to_live_s > 2.0f ? 3u : 0u);
        const TcArm arm = pistol ? TcArm{ TcArmKind::Sidearm, gear.sidearm } : TcArm{ TcArmKind::Gun, gear.gun };
        const uint32_t seq = static_cast<uint32_t>(std::max(0.0f, clip)) + i;
        Vec3 muzzle = aim.eye;
        for (uint32_t k = 0u; k < std::max(1u, gun.pellets_per_shot); ++k) {
            muzzle = shoot(arm, &gun, pellet_half > 0.0f ? scatter(shot, pellet_half) : shot, gun.muzzle_speed_mps, k == 0u && (seq % 3u) == 0u, kind, k == 0u);
        }

        {
            const float r1 = next_f01(rng), r2 = next_f01(rng);
            KickGun(me.feel, cone, !automatic || army_.burst_shots_fired[i] == 0u, beat, r1, r2);
            // Whoever knows their gun pulls against it before they see it climb
            TurnAgainst(me.feel.want_up, me.feel.up, -0.95f * deg_to_rad(cone.recoil_pitch_deg) * lerp(0.1f, 0.75f, me.talent.aim));
        }
        const float stays = lerp(lerp(0.98f, 0.77f, me.talent.aim), 1.0f, me.glare); // and they correct while they see where it goes
        me.aim_x *= stays;
        me.aim_y *= stays;
        army_.burst_time[i] += beat;
        if (army_.burst_shots_fired[i] < 255u) ++army_.burst_shots_fired[i];
        --me.burst_left;
        ++shots;
        wait += beat;

        if (shots == 1) {
            if (army_.burst_shots_fired[i] == 1u) me.opens_fire = true; // called out by tc_update_soldiers: many bots fire at the same time here
            if (!gun.hides_flash) flash(muzzle, shot, false);
            const float chance = cam_d2 < 45.0f * 45.0f ? 0.9f : (cam_d2 < 130.0f * 130.0f ? 0.3f : 0.08f);
            if (cam_d2 < 280.0f * 280.0f && next_f01(rng) < chance) {
                AudioEvent ae;
                ae.type = pistol ? SoundEventType::CustomSound : (kind == 1u ? SoundEventType::MgShot : (kind == 3u ? SoundEventType::SniperShot : SoundEventType::RifleShot));
                ae.pos = muzzle;
                ae.volume = kind == 3u ? 0.92f : 0.86f;
                ae.pitch = 0.94f + next_f01(rng) * 0.12f;
                ae.team = team;
                ae.max_dist = kind == 3u ? 400.0f : 300.0f;
                if (pistol) {
                    ae.sound_name = "pistol_m9";
                    ae.gadget_id = static_cast<uint8_t>(KitGadgetId::M9Sidearm);
                    ae.sidearm_id = gear.sidearm;
                } else {
                    ae.primary_weapon_id = gear.gun;
                    ae.barrel = gear.barrel;
                    ae.silenced = gun.is_silenced ? 1u : 0u;
                }
                ws.new_audio.push_back({ i, std::move(ae) });
            }
        }
    } while (wait <= 0.0f && me.burst_left > 0 && shots < 4);
    if (shots == 0) return;
    army_.fire_cooldown[i] = std::max(0.0f, wait);
    army_.muzzle_timer[i] = 0.085f;
    me.hushed = gun.is_silenced;
    army_.combat_ready_timer[i] = 2.2f;
    if (me.burst_left <= 0 && automatic) {
        army_.burst_pause_timer[i] = (dist < 10.0f ? 0.08f : (aim.pins ? 0.45f : 0.22f)) + (dist < 10.0f ? 0.1f : 0.3f) * next_f01(rng);
        army_.burst_shots_fired[i] = 0u;
    }
}

// A new magazine, for the pistol as well. Nobody gets a round out of nothing.
void WarSimulation::Impl::tc_bot_reloaded(uint32_t i) {
    TcSoldier& s = tc_[i];
    const KitLoadoutSelection sel = GearSelection(army_.gear[i]);
    const int in = static_cast<int>(army_.sidearm_ammo[i]);
    const int more = std::clamp(EvalTcShotBallistics(SidearmSpecFor(sel, army_.team[i]), sel).mag_size - in, 0, static_cast<int>(s.pistol_reserve));
    s.pistol_reserve = static_cast<int16_t>(s.pistol_reserve - more);
    army_.sidearm_ammo[i] = static_cast<float>(in + more);
    if (s.carries != TcCarries::All && s.carries != TcCarries::Gun) return; // no rifle to load
    const TcEvaluatedShotBallistics& gun = tc_guns_[i];
    const int left = static_cast<int>(army_.ammo_clip[i]);
    const int full = gun.mag_size - (gun.handling.chambered_round && left <= 0 ? 1 : 0); // the extra round is the one in the chamber
    const int take = std::clamp(full - left, 0, static_cast<int>(std::max<int16_t>(0, s.reserve)));
    s.reserve = static_cast<int16_t>(s.reserve - take);
    army_.ammo_clip[i] = static_cast<float>(left + take);
}

// A knife finds somebody. From behind or from the side that is a takedown (the player's has begun before the strike);
// otherwise it costs half of their health.
void WarSimulation::Impl::tc_knife_lands(uint32_t target, uint32_t by, const Vec3& push) {
    const bool ours = tc_team_of(by) == tc_team_of(target);
    if (!tc_is_up(target) || !tc_may_hurt(by, tc_team_of(by), target) || tc_of(by).scene >= 0 || tc_of(target).scene >= 0) return;
    if (by != me_ && !ours && tc_takedown(by, target)) return;
    const Vec3 at = tc_feet_of(target), from = tc_feet_of(by);
    const Vec3 to_attacker = normalize(Vec3{ from.x - at.x, 0.0f, from.z - at.z }, { 0.0f, 0.0f, 1.0f });
    TcHarm h;
    h.target = target;
    h.by = by;
    h.by_team = tc_team_of(by);
    h.damage = 50.0f;
    h.zone = TcBodyZone::Chest;
    h.arm = { TcArmKind::Knife, tc_knife_of(by) };
    h.from = from;
    h.push = push;
    h.distance = distance(at, from);
    tc_note_impact(at + Vec3{ 0.0f, kTcChestAt[tc_stance_of(target)], 0.0f }, to_attacker, -to_attacker, TcSurface::Flesh, TcImpactKind::Knife, by);
    tc_shows_colours(by);
    tc_hurt(h);
    if (ours) return;
    if (tc_is_up(target)) tc_blow_cover(by, target, TcBlown::Seen); // they know who that was
    else tc_who_saw_it(by, target);
}

// ... or a pane, a board, a wall.
void WarSimulation::Impl::tc_knife_scenery(const Vec3& eye, const Vec3& fwd) {
    ShotHit h;
    if (!tc_ray(eye, eye + fwd * 1.9f, h, UINT32_MAX, false)) return;
    tc_note_impact(h.pos, h.normal, fwd, h.surface, TcImpactKind::Knife, me_);
    if (h.placement == UINT32_MAX) return;
    const size_t before = destruction_.bursts.size();
    destruction_.Hit(h.placement, h.piece, h.pos, fwd, 100.0f, DestructHit::Knife, 350.0f);
    destruction_.Blame({ destruction_.loose.size(), before }, me_, tc_team_of(me_), h.normal);
    tc_power_hit(h.placement, me_);
    const int32_t bar = barricade_idx_for_placement(static_cast<int32_t>(h.placement));
    if (bar >= 0) apply_barricade_hit_main(static_cast<uint32_t>(bar), 60.0f, h.pos, h.normal);
}

// The player fires a rocket launcher or whatever hangs under the barrel. False: the gadget is none of these.
bool WarSimulation::Impl::tc_launch(KitGadgetId id, int32_t& ammo, float& cooldown) {
    bool rocket = false, shell = false;
    switch (id) {
    case KitGadgetId::AtLauncher: case KitGadgetId::Javelin: case KitGadgetId::AaMissile: rocket = true; break;
    case KitGadgetId::M320GrenadeLauncher: case KitGadgetId::M320Smoke: case KitGadgetId::M320Lvg: shell = true; break;
    case KitGadgetId::M320Buckshot: case KitGadgetId::M26Buckshot: case KitGadgetId::M26Flechette: case KitGadgetId::M26Frag:
    case KitGadgetId::M26Slug: case KitGadgetId::Crossbow: case KitGadgetId::CrossbowScoped: break;
    default: return false;
    }
    if (ammo <= 0) return true;
    const uint8_t bolt = IsCrossbow(id) ? tc_bolt_of(me_) : uint8_t{ 0u };
    const TcGadgetSpec& g = TcShotSpec(id, bolt, tc_team_of(me_));
    --ammo;
    cooldown = std::max(0.1f, g.again_s); // the hands see to a new round (tc_player.inl)
    const uint8_t team = tc_team_of(me_);
    const Vec3 eye = player_.pos + Vec3{ 0.0f, player_.eye_height, 0.0f };
    const float yaw = player_.yaw + player_.recoil_cam_yaw, pitch = clamp_val(player_.pitch + player_.recoil_cam_pitch, -1.42f, 1.42f);
    const auto within = [&](const Vec3& around, float deg) {
        const float r1 = next_f01(main_rng_), r2 = next_f01(main_rng_);
        return WithinCone(around, deg, r1, r2);
    };
    const TcWeaponBallisticSpec& gun = GadgetGunSpec(id, team);
    const Vec3 fwd = within({ std::sin(yaw) * std::cos(pitch), std::sin(pitch), std::cos(yaw) * std::cos(pitch) }, player_.weapon_bloom_deg);
    Vec3 from = eye + fwd * 0.6f;
    ShotHit h;
    if (tc_ray(eye, from, h, UINT32_MAX, false)) from = eye;
    const Vec3 lift{ 0.0f, g.speed_up_mps, 0.0f }, over{ -std::sin(yaw) * std::sin(pitch), std::cos(pitch), -std::cos(yaw) * std::sin(pitch) };

    if (id == KitGadgetId::M320Lvg) {
        GrenadeSpawnReq gr;
        gr.origin = from;
        gr.vel = fwd * g.speed_mps + lift;
        gr.team = team;
        gr.kind = id;
        append_grenade(gr);
    } else {
        const uint32_t pellets = std::max(1u, g.pellets);
        const float pellet_deg = pellets <= 1u ? 0.0f : (gun.handling.has_pellet_cone ? gun.handling.pellet_cone.min_angle_deg : 2.0f);
        for (uint32_t k = 0u; k < pellets; ++k) {
            ProjectileSpawnReq pr;
            pr.origin = from;
            pr.vel = (pellet_deg > 0.0f ? within(fwd, pellet_deg) : normalize(fwd + over * g.tilt, fwd)) * g.LeavesWith() + lift;
            if (rocket && g.only_locked && lock_.thing != 0u) {
                pr.vel = fwd * std::max(5.0f, g.engine[lock_.seeker].leaves_mps);
                pr.thing = lock_.thing;
                pr.seeker = lock_.seeker;
            }
            pr.color = { 1.0f, 0.62f, 0.2f, 1.0f };
            pr.thickness = rocket ? 0.2f : (shell ? 0.09f : 0.02f);
            pr.intensity = rocket ? 7.0f : 2.0f;
            pr.team = team;
            pr.weapon_type = rocket || shell ? 2u : 0u;
            pr.owner_is_player = true;
            pr.arm = { TcArmKind::Gadget, static_cast<uint8_t>(id), bolt };
            pr.report = k != 0u ? 0u : gun.handling.silenced ? 2u : 1u;
            append_projectile(pr);
        }
    }
    {
        const TcEvaluatedSpreadResult s = EvalTcGunSpreadCone(gun, KitLoadoutSelection{}, player_.ads_active && player_.tc.zoom >= 1.0f, player_.crouched, player_.prone, false, false, false, false,
            false, 0.0f, ShakenShare(player_.suppression, rules_->soldier));
        GunFeel kicked = player_.tc.feel;
        const float r1 = next_f01(main_rng_), r2 = next_f01(main_rng_);
        KickGun(kicked, s, true, 60.0f / std::max(60.0f, gun.rate_of_fire_rpm), r1, r2);
        player_.recoil_target_pitch = kicked.want_up;
        player_.recoil_target_yaw = kicked.want_side;
        player_.weapon_bloom_deg = kicked.cone_deg;
        player_.weapon_bloom_hold_timer = kicked.ready_s;
        player_.tc.feel = kicked;
    }
    player_.weapon_recoil = std::min(1.0f, player_.weapon_recoil + (rocket ? 0.65f : 0.5f));
    player_.fired_loud_this_tick = !gun.handling.silenced;
    AudioEvent ae;
    ae.type = rocket ? SoundEventType::RocketLaunch : SoundEventType::CustomSound;
    if (!rocket) ae.sound_name = "m320_fire";
    ae.pos = from;
    ae.volume = 0.95f;
    ae.is_player = true;
    ae.team = team;
    ae.gadget_id = static_cast<uint16_t>(id);
    ae.primary_weapon_id = tc_gun_above(me_, id);
    frame_audio_.push_back(std::move(ae));
    return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Every tick
// ---------------------------------------------------------------------------------------------------------------------

// A bot changes its magazine: whoever is near hears the gun. TC's own guns fall silent at 20 m.
void WarSimulation::Impl::tc_heard_reloading(uint32_t i) {
    constexpr float kHeard = 20.0f;
    AudioEvent e;
    e.type = SoundEventType::CustomSound;
    e.sound_name = "reload";
    e.pos = tc_feet_of(i) + Vec3{ 0.0f, 1.2f, 0.0f };
    if (distance_sq(e.pos, ears_near(e.pos)) > kHeard * kHeard) return;
    e.volume = 0.6f;
    e.max_dist = kHeard;
    e.team = army_.team[i];
    e.primary_weapon_id = army_.gear[i].gun;
    e.is_reload_empty = army_.ammo_clip[i] < 1.0f ? 1u : 0u;
    frame_audio_.push_back(std::move(e));
}

// Health and suppression come and go, wounds are forgotten, the wounded run out of time.
void WarSimulation::Impl::tc_update_soldiers(float dt) {
    const TcSoldierRules& rules = rules_->soldier;
    const uint32_t n = army_.active_count;
    for (uint32_t k = 0u; k <= n; ++k) {
        const uint32_t who = tc_nth(k);
        TcTurn turn(*this, who);
        TcSoldier& s = tc_of(who);
        s.since_hurt = std::min(99.0f, s.since_hurt + dt);
        s.since_suppressed = std::min(99.0f, s.since_suppressed + dt);
        s.since_kill = std::min(99.0f, s.since_kill + dt);
        s.since_harmed = std::min(99.0f, s.since_harmed + dt);
        s.since_down = std::min(99.0f, s.since_down + dt);
        for (TcSoldier::Wound& w : s.wounds) w.age = std::min(99.0f, w.age + dt);
        for (float& v : s.sensed) v = std::max(0.0f, v - dt);
        for (float& v : s.unserved) v = std::min(9.0f, v + dt);
        const bool up = who == me_ ? (player_.player_alive && player_.hp > 0.0f) : army_.alive[who] != 0u;
        if (up) {
            s.life = TcLife::Alive;
            s.protect = std::max(0.0f, s.protect - dt);
            s.aside_wait = std::max(0.0f, s.aside_wait - dt);
            s.wary_s = std::max(0.0f, s.wary_s - dt);
            if (s.sorry_s > 0.0f && (s.sorry_s -= dt) <= 0.0f) tc_say(who, TcVoice::Sorry);
            // Nobody is safe any more once they walk or shoot
            if (s.protect_ends && who != me_ && (army_.vel_x[who] * army_.vel_x[who] + army_.vel_z[who] * army_.vel_z[who] > 0.3f || army_.muzzle_timer[who] > 0.0f)) s.protect = 0.0f;
            if (s.suppress_hold > 0.0f) s.suppress_hold -= dt;
            else s.suppression = std::max(0.0f, s.suppression - rules.suppression_decay * dt);
            float& hp = who == me_ ? player_.hp : army_.health[who];
            const float most = who == me_ ? player_.max_hp : army_.max_health[who];
            if (hp < most && s.since_hurt > rules.regen_delay_s && s.suppression < rules.suppression_low && rule(TcRule::Regeneration)) hp = std::min(most, hp + rules.regen_per_s * dt);
            // What they call out
            if (std::exchange(s.opens_fire, false)) tc_say(who, TcVoice::Suppressing);
            const bool reloading = who == me_ ? player_.reload_timer > 0.0f : army_.reload_timer[who] > 0.0f;
            if (reloading && !s.reloading) {
                if (who != me_ && army_.ammo_clip[who] < 1.0f) tc_say(who, TcVoice::OutOfAmmo);
                tc_say(who, TcVoice::Reloading);
                if (who != me_) tc_heard_reloading(who);
            }
            s.reloading = reloading;
            const bool weak = hp < 0.45f * most;
            if (weak && !s.below_half && s.since_hurt > 1.2f) tc_say(who, TcVoice::NeedMedic);
            if (!weak || s.since_hurt > 1.2f) s.below_half = weak;
            if (who == me_) {
                if (s.suppression > 0.55f && player_.suppression <= 0.55f) tc_say(tc_friend_near(me_, 30.0f), TcVoice::Cheer);
                player_.suppression = s.suppression;
            } else {
                if (s.suppression > 0.55f && army_.suppression[who] <= 0.55f) tc_say(who, TcVoice::UnderFire);
                army_.suppression[who] = s.suppression;
                s.launcher_wait = std::max(0.0f, s.launcher_wait - dt);
            }
        } else if (s.life == TcLife::Down) {
            if (who != me_ || offer_by_ == kTcNobody) s.down_left -= dt; // a medic's offer stands until it is answered
            if (s.down_left <= 0.0f || s.down_harm >= rules.man_down_health) tc_die(who);
        } else if (s.life == TcLife::Alive) {
            s.life = TcLife::Dead; // taken off the field by something else, with all they had
            s.dropped = true;
        }
        if (!up) s.suppression = 0.0f;
        else tc_lie_along(who, tc_stance_of(who) == 2u, ((who + sim_tick_) & 3u) == 0u, dt);
        if (s.helped != 0u) {
            s.helped_t += dt;
            if (!up || s.act != 0u || s.helped_t >= shared_ant_->rises[s.helped - 1u].seconds) s.helped = 0u;
            if (s.helped == 0u || s.helped_t > 0.4f) s.lay.reset();
        }
        if (!up) s.task.t = -1.0f;
        else if (who != me_) tc_work_on(who, dt);
        if (s.act != 0u && s.scene < 0) { // out of a takedown
            if (!up) s.act_t += dt;
            else if ((s.act_out += dt) >= kTcActOut) s.act = 0u;
        }
    }

    if (sim_tick_ % 15u == 0u) tc_share_bonuses();
}

uint8_t WarSimulation::Impl::tc_spec_of(uint32_t who) const {
    if (const TcSeat* const p = seat_of(who)) return SanitizeKitLoadout(p->player_.kit, p->player_.loadout.for_kit(p->player_.kit)).specialization;
    return army_.gear[who].specialization;
}

// Bonuses: the own one, and those a squad mate shares.
void WarSimulation::Impl::tc_share_bonuses() {
    const uint32_t n = bots();
    const auto bit = [&](uint32_t who) { return static_cast<uint8_t>((1u << (tc_spec_of(who) & 7u)) & ~1u); };
    const auto share = [&](uint32_t first) {
        std::array<uint32_t, 4> who{};
        const uint32_t m = tc_members(first, who);
        uint8_t shared = 0u;
        for (uint32_t q = 0u; q < m; ++q) if (tc_is_up(who[q]) && TcSpecIsSquad(tc_spec_of(who[q]))) shared |= bit(who[q]);
        for (uint32_t q = 0u; q < m; ++q) tc_of(who[q]).perks = static_cast<uint8_t>(shared | bit(who[q]));
    };
    for (uint32_t i = 0u; i < n; ++i) if (tc_alone(i)) tc_[i].perks = bit(i);
    for_people([&](const TcSeat& p) { tc_of(p.who).perks = bit(p.who); });
    for (uint32_t first = 0u; first < n; first += 4u) share(first);
    for (uint32_t side = 0u; side < 2u; ++side) share(kSpyCrew + side);
}

// Somebody runs into a pane of glass or a chair
void WarSimulation::Impl::tc_touch_things() {
    if (destruction_.Empty()) return;
    const std::function<bool(const Vec3&)> goes_on = [&](const Vec3& at) {
        ShotHit h;
        return tc_ray(at + Vec3{ 0.0f, 0.6f, 0.0f }, at - Vec3{ 0.0f, 1.5f, 0.0f }, h, UINT32_MAX, true);
    };
    for (uint32_t i = static_cast<uint32_t>(sim_tick_ & 1u); i < bots(); i += 2u) {
        if (army_.alive[i] == 0u) continue;
        const Vec3 v{ army_.vel_x[i], 0.0f, army_.vel_z[i] };
        if (length_sq(v) < 1.0f) continue;
        destruction_.Touch({ army_.pos_x[i], army_.pos_y[i], army_.pos_z[i] }, 0.42f, 1.7f, v, goes_on);
    }
    for_turns([&] {
        const Vec3 pushes = length_sq(player_.vel) > length_sq(player_.tc.pushes) ? player_.vel : player_.tc.pushes;
        if (tc_is_up(me_) && player_.in_vehicle_idx < 0 && length_sq(pushes) > 0.6f) {
            destruction_.Touch(player_.pos, 0.42f, player_.prone ? 0.5f : 1.7f, pushes, goes_on);
        }
        player_.tc.pushes = {};
    });
    if (!own_rules_) tc_wheels_touch(goes_on);
}

// Gas bottles, tanks and oil barrels go up when they break. Whatever that sets off follows a tick later, and all of it is the doing
// of whoever broke the first one.
void WarSimulation::Impl::tc_things_blow_up(float dt) {
    bursts_.insert(bursts_.end(), destruction_.bursts.begin(), destruction_.bursts.end());
    destruction_.bursts.clear();
    for (DestructionWorld::Burst& u : bursts_) {
        if ((u.wait -= dt) > 0.0f) continue;
        const DestructBlast& how = destruction_.Blasts()[static_cast<size_t>(u.blast)];
        TcBlast b;
        b.pos = u.pos;
        b.normal = u.up;
        b.damage = how.damage;
        b.inner = how.inner;
        b.radius = how.radius;
        b.impulse = how.impulse;
        b.kind = how.kind;
        b.by = u.by;
        b.team = u.team;
        b.arm = { TcArmKind::Burst, 0u };
        b.fx = how.effect;
        b.through = how.through;
        tc_blast(b);
    }
    std::erase_if(bursts_, [](const DestructionWorld::Burst& u) { return u.wait <= 0.0f; });
}

// Follows up on what broke during this tick: holes in the boards bots wanted to go through, bullet marks on pieces that
// are gone, lamps, loose debris.
void WarSimulation::Impl::tc_after_breaking() {
    if (destruction_.Empty()) return;
    for (size_t k = 0u; k < destruction_.changed.size(); ++k) {
        const int32_t bar = barricade_idx_for_placement(static_cast<int32_t>(destruction_.changed[k]));
        if (bar < 0) continue;
        DestructibleBarricade& b = barricades_[static_cast<size_t>(bar)];
        if (b.destroyed) continue;
        const float left = destruction_.StandingShare(b.placement_idx);
        b.hp = b.max_hp * left;
        if (left > 0.4f) continue;
        // A gap this wide brings down the rest
        destruction_.BreakRest(b.placement_idx, b.center + Vec3{ 0.0f, 0.4f, 0.0f });
        b.hp = 0.0f;
        b.destroyed = true;
        surface_dirty_tick_ = sim_tick_;
        nav_.mark_placement_cleared(b.placement_idx);
        flow_field_dirty_ = true;
    }
    if (!destruction_.changed.empty()) {
        std::erase_if(bullet_decals_, [&](const StoredBulletDecal& d) {
            if (d.placement < 0) return false;
            const uint64_t gone = shots_.Hidden(static_cast<uint32_t>(d.placement));
            return gone == kAllPiecesHidden || (d.piece < 64u && ((gone >> d.piece) & 1ull) != 0ull);
        });
        if (bullet_decal_cursor_ >= bullet_decals_.size()) bullet_decal_cursor_ = 0u;
    }
    for (TcFxEvent& e : destruction_.effects) e.broke = true;
    for (TcNamedSound& s : destruction_.sounds) s.broke = true;
    frame_fx_.insert(frame_fx_.end(), destruction_.effects.begin(), destruction_.effects.end());
    frame_named_sounds_.insert(frame_named_sounds_.end(), destruction_.sounds.begin(), destruction_.sounds.end());
    tc_let_fall();
    for (const DestructionWorld::Fall& f : destruction_.falls) leaves_.Tear(f.placement, f.sections);
    frame_breaks_.insert(frame_breaks_.end(), destruction_.breaks.begin(), destruction_.breaks.end());
    tc_power_broken();
    destruction_.ClearEvents();
}

void WarSimulation::Impl::tc_let_fall() {
    for (const DestructionWorld::Loose& l : destruction_.loose) {
        Vec3 street{}; // open sky on one side of the wall only
        if (loose_debris_.IsRubble(l.cluster)) {
            const Vec3 n = normalize(l.world.forward_axis()), at = l.world.transform_point({});
            const auto sky = [&](const Vec3& p) { ShotHit h; return !tc_ray(p, p + Vec3{ 0.0f, 80.0f, 0.0f }, h, UINT32_MAX, true); };
            const bool ahead = sky(at + n * 1.5f), behind = sky(at - n * 1.5f);
            if (ahead != behind) street = ahead ? n : -n;
        }
        loose_debris_.Add(l.cluster, l.world, l.from, l.impulse, l.by, l.team, street);
    }
    for (const DestructionWorld::Fall& f : destruction_.falls) falling_trees_.Add(f, shots_, collider_);
}

// A wall of a building comes down on whoever stands at its foot, friend or foe. Its bricks weigh 10 to 400 kg each: from an
// upper floor any of them kills, and those that come down right beside somebody bring enough with them to hurt. An enemy's
// death is the doing of whoever broke the wall, everybody else had an accident.
void WarSimulation::Impl::tc_rubble_falls() {
    constexpr float kDeadly = 250.0f, kBeside = 0.8f; // J; m
    loose_debris_.EachFallingRubble(3.0f, [&](DebrisSystem::Piece& p) {
        const float high = std::max({ p.half.x, p.half.y, p.half.z }), wide = 0.4f + high, reach = wide + kBeside; // it tumbles as it falls
        const auto share = [&](uint32_t who) { // of the harm it can do: all of it on the head, little when it comes down beside the feet
            if (p.Struck(who)) return 0.0f;
            const Vec3 feet = tc_feet_of(who);
            const float d = std::hypot(feet.x - p.pos.x, feet.z - p.pos.z), up = p.pos.y - feet.y;
            if (d < wide) return up + high > 0.3f && up - high < kTcHeadAt[tc_stance_of(who)] + 0.15f ? 1.0f : 0.0f;
            return d < reach && up > -0.2f && up < 0.9f ? 0.6f * (reach - d) / kBeside : 0.0f;
        };
        std::vector<uint32_t> under;
        const int x0 = grid_.cell_x(p.pos.x - reach), x1 = grid_.cell_x(p.pos.x + reach);
        const int z0 = grid_.cell_z(p.pos.z - reach), z1 = grid_.cell_z(p.pos.z + reach);
        for (int cz = z0; cz <= z1; ++cz) {
            for (int cx = x0; cx <= x1; ++cx) {
                uint32_t s = grid_.cell_head[static_cast<uint32_t>(cz * SpatialGrid::kGridDim + cx)].load(std::memory_order_relaxed);
                for (; s != SpatialGrid::kInvalidId; s = grid_.next_soldier[s]) if (tc_is_up(s) && share(s) > 0.0f) under.push_back(s);
            }
        }
        std::sort(under.begin(), under.end()); // the lists of the grid depend on the threads
        if (tc_is_up(me_) && player_.in_vehicle_idx < 0 && share(me_) > 0.0f) under.push_back(me_);
        for (const uint32_t s : under) {
            TcHarm h;
            h.target = s;
            if (p.by != kTcNobody && p.team != tc_team_of(s)) {
                h.by = p.by;
                h.by_team = p.team;
            }
            h.damage = std::min(150.0f, 100.0f * 0.5f * p.weight * length_sq(p.vel) / kDeadly) * share(s);
            p.Strike(s);
            h.arm = { TcArmKind::Wreckage, 0u };
            h.from = p.pos + Vec3{ 0.0f, 0.5f, 0.0f };
            h.push = p.vel * 0.3f;
            tc_hurt(h);
        }
    });
}

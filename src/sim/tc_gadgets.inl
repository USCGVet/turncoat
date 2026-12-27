// TC maps: what soldiers put down, throw or hold in their hands besides guns. Medic crates and ammo bags, claymores, C4,
// mines, motion sensors, radio beacons, 40 mm smoke, the defibrillator and the repair tool, for the player and for bots.
// The numbers come from the installed game (GetTcGadgetSpec); what it does not say is marked as an assumption.
// Included by war_simulation.cpp inside namespace turncoat::sim.

namespace {

constexpr uint32_t kGadgetSlice = 12u;   // bots think about their gadgets once in so many ticks
constexpr float kSmokeLasts = 15.0f;     // s; a puff lives 20 s in TC but has thinned out before that
constexpr float kThingCell = 4.0f;       // m
constexpr int kThingCells = 256;         // per side: +-512 m
constexpr float kPickUpReach = 2.0f;

bool is_charge(KitGadgetId id) { return id == KitGadgetId::C4Explosive || id == KitGadgetId::AtMine || id == KitGadgetId::Claymore; }
bool is_bag(KitGadgetId id) { return id == KitGadgetId::MedkitBag || id == KitGadgetId::AmmoBox; }

// What a bullet can strike: half the size of the model and its middle, next to the point it stands on
struct ThingBox { Vec3 half{}, mid{}; };
ThingBox thing_box(KitGadgetId id) {
    switch (id) {
    case KitGadgetId::MedkitBag: return { { 0.27f, 0.27f, 0.23f }, { 0.0f, 0.27f, 0.0f } };
    case KitGadgetId::AmmoBox: return { { 0.31f, 0.27f, 0.28f }, { 0.0f, 0.27f, 0.06f } };
    case KitGadgetId::Claymore: return { { 0.16f, 0.14f, 0.10f }, { 0.0f, 0.14f, 0.01f } };
    case KitGadgetId::C4Explosive: return { { 0.14f, 0.045f, 0.12f }, { 0.015f, 0.03f, 0.0f } };
    case KitGadgetId::AtMine: return { { 0.15f, 0.05f, 0.15f }, { 0.0f, 0.05f, 0.0f } };
    case KitGadgetId::TugsSensor: return { { 0.12f, 0.28f, 0.12f }, { 0.0f, 0.28f, 0.0f } };
    case KitGadgetId::Mortar: return { { 0.22f, 0.45f, 0.30f }, { 0.0f, 0.45f, 0.10f } };
    case KitGadgetId::Mav: return { { 0.31f, 0.33f, 0.31f }, { 0.0f, 0.59f, 0.0f } };
    case KitGadgetId::EodBot: return { { 0.24f, 0.36f, 0.32f }, { 0.0f, 0.36f, 0.0f } };
    default: return { { 0.20f, 0.25f, 0.20f }, { 0.0f, 0.25f, 0.0f } };
    }
}

// Where the line a-b enters a box around the origin, 0..1.
bool enters_box(const Vec3& a, const Vec3& b, const Vec3& half, float& out_t) {
    float in = 0.0f, out = 1.0f;
    const float from[3] = { a.x, a.y, a.z }, to[3] = { b.x, b.y, b.z }, h[3] = { half.x, half.y, half.z };
    for (int k = 0; k < 3; ++k) {
        const float d = to[k] - from[k];
        if (std::fabs(d) < 1e-7f) {
            if (std::fabs(from[k]) > h[k]) return false;
            continue;
        }
        const float t0 = (-h[k] - from[k]) / d, t1 = (h[k] - from[k]) / d;
        in = std::max(in, std::min(t0, t1));
        out = std::min(out, std::max(t0, t1));
        if (in > out) return false;
    }
    out_t = in;
    return true;
}

size_t thing_cell(float x, float z) {
    const int cx = std::clamp(static_cast<int>(std::floor(x / kThingCell)) + kThingCells / 2, 0, kThingCells - 1);
    const int cz = std::clamp(static_cast<int>(std::floor(z / kThingCell)) + kThingCells / 2, 0, kThingCells - 1);
    return static_cast<size_t>(cz) * kThingCells + static_cast<size_t>(cx);
}

const char* thing_name(KitGadgetId id) {
    switch (id) {
    case KitGadgetId::MedkitBag: return "MEDIC CRATE";
    case KitGadgetId::AmmoBox: return "AMMO BAG";
    case KitGadgetId::C4Explosive: return "C4";
    case KitGadgetId::AtMine: return "M15 AT MINE";
    case KitGadgetId::Claymore: return "CLAYMORE";
    case KitGadgetId::TugsSensor: return "T-UGS";
    case KitGadgetId::RadioBeacon: return "RADIO BEACON";
    case KitGadgetId::Mortar: return "M224 MORTAR";
    case KitGadgetId::Mav: return "MAV";
    case KitGadgetId::EodBot: return "EOD BOT";
    case KitGadgetId::Soflam: return "SOFLAM";
    default: return "GADGET";
    }
}

bool carries(const BotGear& gear, KitGadgetId id) { return gear.gadget1 == static_cast<uint8_t>(id) || gear.gadget2 == static_cast<uint8_t>(id); }

} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// Things in the world
// ---------------------------------------------------------------------------------------------------------------------

void WarSimulation::Impl::tc_clear_things() {
    tc_things_.clear();
    tc_smoke_.clear();
    tc_shells_.clear();
    tc_kits_.clear();
    lock_ = TcLock{};
    remote_ = TcRemote{};
    for (const auto& g : guests_) if (g) { // nobody goes on aiming at what is gone
        g->lock_ = TcLock{};
        g->remote_ = TcRemote{};
    }
    tc_thing_cells_.assign(static_cast<size_t>(kThingCells) * kThingCells, 0u);
}

uint32_t WarSimulation::Impl::tc_things_of(uint32_t owner, KitGadgetId kind) const {
    uint32_t n = 0u;
    for (const TcThing& t : tc_things_) n += t.owner == owner && t.kind == kind && t.health > 0.0f ? 1u : 0u;
    return n;
}

// Whether the fight has moved on from where they put up their beacon.
bool WarSimulation::Impl::tc_left_behind(uint32_t i) const {
    const uint32_t goal = tc_orders(i).goal_nav_node;
    if (goal >= nav_.num_nodes()) return false;
    const Vec3 at{ nav_.node_x[goal], nav_.node_y[goal], nav_.node_z[goal] };
    return std::none_of(tc_things_.begin(), tc_things_.end(), [&](const TcThing& t) {
        return t.owner == i && t.kind == KitGadgetId::RadioBeacon && t.health > 0.0f && std::hypot(t.pos.x - at.x, t.pos.z - at.z) < 110.0f;
    });
}

// One more of these in the world. The oldest one goes when its owner has too many out.
void WarSimulation::Impl::tc_put_down(uint32_t who, KitGadgetId id, const Vec3& from, const Vec3& vel, float yaw) {
    const TcGadgetSpec& spec = GetTcGadgetSpec(id);
    uint32_t have = tc_things_of(who, id);
    for (TcThing& t : tc_things_) {
        if (have < static_cast<uint32_t>(std::max(1, spec.max_placed))) break;
        if (t.owner != who || t.kind != id || t.health <= 0.0f) continue;
        t.health = 0.0f;
        --have;
    }
    TcThing t;
    t.id = tc_next_thing_++;
    t.kind = id;
    t.team = tc_team_of(who);
    t.owner = who;
    t.pos = from;
    t.vel = vel;
    t.yaw = t.look_yaw = yaw;
    t.health = std::max(1.0f, spec.health);
    if (id == KitGadgetId::RadioBeacon && who < minds_.size()) t.party = minds_[who].party;
    tc_things_.push_back(t);
    if (who == me_) return; // tc_player_uses has the sound
    tc_gadget_sound(is_bag(id) ? "bag_drop" : id == KitGadgetId::C4Explosive ? "c4_plant" : id == KitGadgetId::Claymore ? "claymore_plant"
                     : id == KitGadgetId::AtMine ? "at_mine_plant" : "gadget_plant", from, id, 0.9f, who);
}

// The floor some way ahead, level enough to stand something on it.
bool WarSimulation::Impl::tc_ground_ahead(const Vec3& feet, float eye_h, float yaw, float ahead, ShotHit& ground) const {
    const Vec3 eye = feet + Vec3{ 0.0f, eye_h, 0.0f }, fwd{ std::sin(yaw), 0.0f, std::cos(yaw) };
    ShotHit wall;
    float d = ahead;
    if (tc_ray(eye, eye + fwd * (ahead + 0.25f), wall, UINT32_MAX, false)) d = distance(eye, wall.pos) - 0.30f;
    if (d < 0.15f) return false;
    const Vec3 top = eye + fwd * d;
    return tc_ray(top, top - Vec3{ 0.0f, eye_h + 1.2f, 0.0f }, ground, UINT32_MAX, true) && ground.normal.y > 0.80f;
}

// Thrown or dropped: it falls until it finds something it can lie on or stick to.
void WarSimulation::Impl::tc_move_thing(TcThing& t, float dt) {
    const TcGadgetSpec& spec = GetTcGadgetSpec(t.kind);
    const bool sticks = spec.steepest_deg >= 179.0f;
    const float level = std::cos(deg_to_rad(clamp_val(spec.steepest_deg, 5.0f, 180.0f)));
    float left = dt;
    for (int k = 0; k < 8 && left > 1e-5f; ++k) {
        const float step = std::min(left, 1.0f / 60.0f);
        left -= step;
        const Vec3 v0 = t.vel;
        t.vel.y -= 9.81f * step;
        const Vec3 move = (v0 + t.vel) * (0.5f * step);
        const float len = length(move);
        if (len < 1e-6f) continue;
        const Vec3 dir = move / len;
        ShotHit h;
        if (!tc_ray(t.pos, t.pos + dir * (len + 0.02f), h, UINT32_MAX, false)) {
            t.pos += move;
            continue;
        }
        t.pos = h.pos + h.normal * 0.004f;
        if (sticks || h.normal.y >= level || (t.still > 4.0f && h.normal.y > 0.3f)) {
            t.resting = true;
            t.still = 0.0f;
            t.vel = {};
            t.normal = h.normal;
            t.placement = h.placement;
            t.piece = h.piece;
            return;
        }
        t.vel = (t.vel - h.normal * (1.25f * dot(t.vel, h.normal))) * 0.6f;
        t.pos += h.normal * 0.02f;
    }
    t.still += dt;
    if (t.pos.y < -400.0f || std::fabs(t.pos.x) > 2000.0f || std::fabs(t.pos.z) > 2000.0f || t.still > 30.0f) t.health = 0.0f;
}

void WarSimulation::Impl::tc_update_things(float dt) {
    for (TcSmokeCloud& c : tc_smoke_) c.age += dt;
    std::erase_if(tc_smoke_, [](const TcSmokeCloud& c) { return c.age >= kSmokeLasts; });

    // Nothing in here adds to the list, so references into it stay good
    for (TcThing& t : tc_things_) {
        if (t.smoulders >= 0.0f) tc_thing_smoulders(t, dt);
        if (t.health <= 0.0f) continue;
        const TcGadgetSpec& spec = GetTcGadgetSpec(t.kind);
        t.spotted = std::max(0.0f, t.spotted - dt);
        t.painted = std::max(0.0f, t.painted - dt);
        t.since_hurt += dt;
        t.orphan = tc_is_up(t.owner) ? 0.0f : t.orphan + dt;
        if (t.fuse >= 0.0f) {
            t.fuse -= dt;
            if (t.fuse <= 0.0f) tc_set_off(t);
            continue;
        }
        if (spec.after_death_s > 0.0f && t.orphan > spec.after_death_s) {
            t.health = 0.0f;
            continue;
        }
        if (!t.resting) {
            tc_move_thing(t, dt);
            continue;
        }
        t.still += dt;
        if (t.placement != UINT32_MAX) {
            const uint64_t gone = shots_.Hidden(t.placement);
            if (gone == kAllPiecesHidden || (t.piece < 64u && ((gone >> t.piece) & 1u) != 0u)) { // the wall it was on is no more
                t.resting = false;
                t.still = 0.0f;
                t.placement = UINT32_MAX;
                continue;
            }
        }
        if ((t.kind == KitGadgetId::Mav || t.kind == KitGadgetId::EodBot) && t.since_hurt > kMendAfter) t.health = std::min(spec.health, t.health + kMendPerSec * dt);
        switch (t.kind) {
        case KitGadgetId::MedkitBag:
        case KitGadgetId::AmmoBox: tc_supply(t, spec, dt); break;
        case KitGadgetId::Claymore:
            if (t.still >= spec.arm_s && tc_in_the_wire(t, spec)) t.fuse = 0.15f;
            break;
        case KitGadgetId::AtMine:
            if (!wheels_.empty() && t.still >= spec.arm_s && tc_on_the_mine(t, spec)) t.fuse = 0.05f;
            break;
        case KitGadgetId::Soflam: tc_paint_alone(t, spec, dt); break;
        case KitGadgetId::Mav:
        case KitGadgetId::TugsSensor:
            t.due -= dt;
            if (t.due <= 0.0f) {
                t.due += std::max(0.5f, spec.sweep_every_s);
                tc_sweep(t, spec);
            }
            break;
        default: break;
        }
    }
    std::erase_if(tc_things_, [](const TcThing& t) { return t.health <= 0.0f && t.smoulders < 0.0f; });

    // Where a bullet has to look for them at all
    std::fill(tc_thing_cells_.begin(), tc_thing_cells_.end(), uint8_t{ 0u });
    for (const TcThing& t : tc_things_) {
        for (const float dx : { -1.7f, 1.7f }) for (const float dz : { -1.7f, 1.7f }) tc_thing_cells_[thing_cell(t.pos.x + dx, t.pos.z + dz)] = 1u;
    }
    for_turns([&] { player_.c4_planted_count = static_cast<decltype(player_.c4_planted_count)>(std::min(255u, tc_things_of(me_, KitGadgetId::C4Explosive))); });
}

// Bullets, blasts and the repair tool take it apart. Charges go off (TC's data do not say so, its players know it).
void WarSimulation::Impl::tc_hurt_thing(TcThing& t, float damage, uint32_t by, const TcArm& arm) {
    if (t.health <= 0.0f || t.fuse >= 0.0f || damage <= 0.0f) return;
    if (t.painted > 0.0f && by != kTcNobody && tc_team_of(by) != t.team) {
        tc_thank_the_laser(t.painted_by, by, std::min(t.health, damage) / std::max(1.0f, GetTcGadgetSpec(t.kind).health), TcAwards::At(rules_->awards.placed, static_cast<size_t>(t.kind)));
    }
    t.health -= damage;
    t.since_hurt = 0.0f;
    if (TcSeat* const p = seat_of(by); p && t.owner != by) p->tc_hit_tick_ = true;
    if (t.health > 0.0f) return;
    if (by != kTcNobody && tc_team_of(by) != t.team) tc_credit_thing(t, by, arm);
    if (is_charge(t.kind)) {
        t.health = 1.0f;
        t.fuse = 0.06f;
        return;
    }
    t.health = 0.0f;
    t.smoulders = GetTcGadgetSpec(t.kind).smoulders_s > 0.0f ? GetTcGadgetSpec(t.kind).smoulders_s : -1.0f;
    if (t.smoulders < 0.0f) tc_thing_bursts(t);
    else if (t.kind == KitGadgetId::Mav) t.resting = false;
}

// The robot, the helicopter and the laser smoke before they go; nobody steers or hurts them any more
void WarSimulation::Impl::tc_thing_smoulders(TcThing& t, float dt) {
    if (!t.resting) {
        t.yaw = wrap_angle(t.yaw + 5.0f * dt); // CriticallyDamagedRotationForce
        tc_move_thing(t, dt);
    }
    if ((t.smoulders -= dt) < 0.0f) tc_thing_bursts(t);
}

void WarSimulation::Impl::tc_thing_bursts(const TcThing& t) {
    const Vec3 at = t.pos + t.normal * 0.2f;
    const bool small = t.kind == KitGadgetId::Mav || t.kind == KitGadgetId::EodBot;
    frame_fx_.push_back({ small ? TcName("fx/vehicles/vehiclesdestruction/fx_vdest_smalldestruction") : TcName("fx/impacts/generic/fx_impact_generic_explosive_s"), at, t.normal, 1.0f });
    if (tc_own_fx_) return;
    for (int k = 0; k < 10; ++k) {
        ParticleSpawnReq p;
        p.pos = at;
        p.vel = { rand_signed(main_rng_) * 3.0f, 1.5f + next_f01(main_rng_) * 3.0f, rand_signed(main_rng_) * 3.0f };
        p.color = { 1.0f, 0.7f, 0.3f, 1.0f };
        p.size = 0.05f;
        p.life = 0.5f;
        p.type = ParticleType::SparkBlood;
        p.emissive = 3.0f;
        p.gravity = 9.8f;
        append_particle(p);
    }
}

void WarSimulation::Impl::tc_set_off(TcThing& t) {
    t.health = 0.0f; // first of all: the blast looks at the others lying here
    const TcGadgetSpec& spec = GetTcGadgetSpec(t.kind);
    TcBlast b;
    b.pos = t.pos + t.normal * 0.12f;
    if (const LevelMoves::Belt* const steps = level_moves_.BeltUnder(t.pos, 0.35f)) { // over their edges, or they take it all
        const Vec3 q = steps->to.transform_point(t.pos);
        b.pos.y = std::max(b.pos.y, steps->how.frame.transform_point({ q.x, steps->how.SlopeAt(q.z) + 0.35f, q.z }).y);
    }
    b.normal = t.normal;
    b.damage = spec.blast_damage;
    b.inner = spec.blast_inner_m;
    b.radius = spec.blast_radius_m;
    b.impulse = spec.blast_impulse;
    b.kind = t.kind == KitGadgetId::Claymore ? DestructHit::FragBlast : DestructHit::ChargeBlast;
    b.by = t.owner;
    b.team = t.team;
    b.arm = { TcArmKind::Gadget, static_cast<uint8_t>(t.kind) };
    b.fx = tc_blast_fx(b.arm);
    tc_blast(b);
}

// Whether an enemy runs past a claymore, in front of it. Crouching past is safe.
bool WarSimulation::Impl::tc_in_the_wire(const TcThing& t, const TcGadgetSpec& spec) const {
    const float r = spec.trigger_radius_m > 0.0f ? spec.trigger_radius_m : 1.5f, slow = spec.trigger_min_speed_mps;
    const float fx = std::sin(t.yaw), fz = std::cos(t.yaw);
    const float open = std::cos(deg_to_rad(clamp_val(spec.trigger_angle_deg, 1.0f, 180.0f))); // to either side: an assumption
    const auto trips = [&](const Vec3& feet, float vx, float vz) {
        const float dx = feet.x - t.pos.x, dz = feet.z - t.pos.z, d2 = dx * dx + dz * dz;
        if (d2 > r * r || std::fabs(feet.y - t.pos.y) > 1.2f || vx * vx + vz * vz < slow * slow) return false;
        return d2 < 0.3f * 0.3f || dx * fx + dz * fz >= open * std::sqrt(d2);
    };
    if (tc_is_up(me_) && player_.in_vehicle_idx < 0 && tc_team_of(me_) != t.team && trips(player_.pos, player_.vel.x, player_.vel.z)) return true;
    const int x0 = grid_.cell_x(t.pos.x - r), x1 = grid_.cell_x(t.pos.x + r), z0 = grid_.cell_z(t.pos.z - r), z1 = grid_.cell_z(t.pos.z + r);
    for (int cz = z0; cz <= z1; ++cz) for (int cx = x0; cx <= x1; ++cx) {
        uint32_t s = grid_.cell_head[static_cast<uint32_t>(cz * SpatialGrid::kGridDim + cx)].load(std::memory_order_relaxed);
        for (; s != SpatialGrid::kInvalidId; s = grid_.next_soldier[s]) {
            if (army_.team[s] != t.team && tc_is_up(s) && trips(tc_feet_of(s), army_.vel_x[s], army_.vel_z[s])) return true;
        }
    }
    return false;
}

// Health and ammunition for whoever stands at it, friend or foe: TC's bags do not ask for the side.
void WarSimulation::Impl::tc_supply(const TcThing& t, const TcGadgetSpec& spec, float dt) {
    const bool medic = t.kind == KitGadgetId::MedkitBag;
    const size_t which = medic ? 0u : 1u;
    const float r = spec.supply_radius_m > 0.0f ? spec.supply_radius_m : 3.5f;
    const auto serve = [&](uint32_t who) {
        TcTurn turn(*this, who);
        const Vec3 at = tc_feet_of(who);
        const float dx = at.x - t.pos.x, dz = at.z - t.pos.z;
        if (dx * dx + dz * dz > r * r || std::fabs(at.y - t.pos.y) > 2.0f) return;
        TcSoldier& s = tc_of(who);
        if (s.served_by[which] != t.id && s.unserved[which] < 0.25f) return; // one crate at a time
        if (s.served_by[which] != t.id) {
            s.served_by[which] = t.id;
            if (medic) s.healed = 0.0f; else s.supply_s = 0.0f;
        }
        s.unserved[which] = 0.0f;
        const bool others = who != t.owner && tc_team_of(who) == t.team, squad = others && tc_same_squad(who, t.owner);
        if (medic) {
            const float most = who == me_ ? player_.max_hp : army_.max_health[who];
            float& hp = who == me_ ? player_.hp : army_.health[who];
            if (hp >= most) return;
            const float gain = std::min(most - hp, spec.heal_per_s * dt);
            hp += gain;
            if (!others) return;
            tc_thank(who, t);
            s.healed += gain * 100.0f / std::max(1.0f, most);
            for (const float step = 100.0f * rules_->scoring.heal_step; s.healed >= step - 0.01f; s.healed -= step) if (tc_still_counts(t.owner, who, TcAgain::Heal)) tc_score(t.owner, squad ? TcScore::HealSquad : TcScore::Heal);
            return;
        }
        bool given = false;
        if (who == me_) {
            given = tc_supply_player(dt * std::max(0.1f, spec.ammo_per_s));
        } else {
            const float before = s.supply_s;
            s.supply_s += dt * std::max(0.1f, spec.ammo_per_s);
            const auto every = [&](float seconds) { return std::floor(before / seconds) != std::floor(s.supply_s / seconds); };
            const TcEvaluatedShotBallistics& gun = tc_guns_[who];
            const BotGear& gear = army_.gear[who];
            const TcSpecialization own = static_cast<TcSpecialization>(gear.specialization & 7u);
            const float more = own == TcSpecialization::Ammo ? 1.5f : 1.0f;
            const int32_t most = static_cast<int32_t>(static_cast<float>(gun.MaxReserve()) * more);
            if (every(1.0f) && s.reserve < most) {
                s.reserve = static_cast<int16_t>(std::min(most, s.reserve + std::max(1, gun.mag_size)));
                given = true;
            }
            if (every(1.0f)) {
                const TcEvaluatedShotBallistics pistol = EvalTcShotBallistics(SidearmSpecFor(GearSelection(gear), army_.team[who]), GearSelection(gear));
                const int32_t full = static_cast<int32_t>(static_cast<float>(pistol.MaxReserve()) * more);
                if (s.pistol_reserve < full) {
                    s.pistol_reserve = static_cast<int16_t>(std::min(full, s.pistol_reserve + std::max(1, pistol.mag_size)));
                    given = true;
                }
            }
            if (every(5.0f)) {
                const uint8_t grenades = static_cast<uint8_t>(1 + GetTcGadgetSpec(KitGadgetId::None).max_reserve + (tc_has_perk(who, TcSpecialization::Grenades) ? 1 : 0));
                if (army_.grenades_left[who] < grenades) { ++army_.grenades_left[who]; given = true; }
                for (size_t k = 0u; k < 2u; ++k) {
                    const KitGadgetId g = static_cast<KitGadgetId>(k == 0u ? gear.gadget1 : gear.gadget2);
                    if (s.gadget_left[k] >= TcGadgetRounds(g, s.perks)) continue;
                    if (is_charge(g) || g == KitGadgetId::TugsSensor || g == KitGadgetId::RadioBeacon || g == KitGadgetId::M320Smoke) { ++s.gadget_left[k]; given = true; }
                }
            }
            if (every(2.5f)) {
                const KitGadgetId g = static_cast<KitGadgetId>(gear.gadget1);
                if (tc_fires(g) && s.launcher_rounds < TcGadgetRounds(g, s.perks)) { ++s.launcher_rounds; given = true; }
            }
        }
        if (given && others) {
            if (tc_still_counts(t.owner, who, TcAgain::Resupply)) tc_score(t.owner, squad ? TcScore::ResupplySquad : TcScore::Resupply);
            tc_thank(who, t);
        }
    };
    if (tc_is_up(me_) && player_.in_vehicle_idx < 0) serve(me_);
    const int x0 = grid_.cell_x(t.pos.x - r), x1 = grid_.cell_x(t.pos.x + r), z0 = grid_.cell_z(t.pos.z - r), z1 = grid_.cell_z(t.pos.z + r);
    std::vector<uint32_t>& near_by = blast_near_; // in a fixed order: points depend on it
    near_by.clear();
    for (int cz = z0; cz <= z1; ++cz) for (int cx = x0; cx <= x1; ++cx) {
        uint32_t s = grid_.cell_head[static_cast<uint32_t>(cz * SpatialGrid::kGridDim + cx)].load(std::memory_order_relaxed);
        for (; s != SpatialGrid::kInvalidId; s = grid_.next_soldier[s]) if (tc_is_up(s)) near_by.push_back(s);
    }
    std::sort(near_by.begin(), near_by.end());
    for (const uint32_t s : near_by) serve(s);
}

// The player at an ammo bag: a magazine at a time, every weapon at its own pace. True if there was something to give.
bool WarSimulation::Impl::tc_supply_player(float dt) {
    TcPlayerState& b = player_.tc;
    const uint8_t team = tc_team_of(me_);
    const KitLoadoutSelection sel = SanitizeKitLoadout(player_.kit, player_.loadout.for_kit(player_.kit), team);
    bool given = false;
    const auto due = [&](size_t k, float seconds, bool wanted) {
        b.supply[k] = wanted ? b.supply[k] + dt : 0.0f;
        if (b.supply[k] < seconds) return false;
        b.supply[k] = 0.0f;
        given = true;
        return true;
    };
    const TcEvaluatedShotBallistics gun = EvalTcShotBallistics(PrimarySpecFor(sel, player_.kit, team), sel);
    const float more = tc_has_perk(me_, TcSpecialization::Ammo) ? 1.5f : 1.0f;
    const int32_t most = static_cast<int32_t>(static_cast<float>(gun.MaxReserve()) * more);
    int32_t& reserve = player_.reserve_ammo[clamp_val(player_.weapon_idx, 0, 4)];
    if (due(0u, 1.0f, reserve < most)) reserve = std::min(most, reserve + std::max(1, gun.mag_size));
    const TcEvaluatedShotBallistics side = EvalTcShotBallistics(SidearmSpecFor(sel, team), KitLoadoutSelection{});
    const int32_t spare = static_cast<int32_t>(static_cast<float>(side.MaxReserve()) * more);
    if (due(1u, 1.0f, player_.sidearm_reserve < spare)) player_.sidearm_reserve = std::min(spare, player_.sidearm_reserve + std::max(1, side.mag_size));
    if (due(2u, GetTcGadgetSpec(KitGadgetId::None).bag_delay, player_.grenades < player_.max_grenades)) ++player_.grenades;
    const KitGadgetId id[3] = { sel.gadget1, sel.gadget2, sel.gadget3 };
    int32_t* const left[3] = { &player_.gadget1_ammo, &player_.gadget2_ammo, &player_.gadget3_ammo };
    const int32_t full[3] = { player_.gadget1_max_ammo, player_.gadget2_max_ammo, player_.gadget3_max_ammo };
    for (size_t k = 0u; k < 3u; ++k) {
        const TcGadgetSpec& g = GetTcGadgetSpec(id[k]);
        const bool wanted = id[k] != KitGadgetId::None && !is_bag(id[k]) && *left[k] < full[k];
        if (due(3u + k, std::max(0.5f, g.bag_delay), wanted)) *left[k] = std::min(full[k], *left[k] + std::max(1, g.mag_size));
    }
    return given;
}

// A motion sensor feels who runs about: the side that put it down sees them on the map until the next sweep.
void WarSimulation::Impl::tc_sweep(TcThing& t, const TcGadgetSpec& spec) {
    const float r = spec.sweep_radius_m, slow2 = spec.sweep_min_speed_mps * spec.sweep_min_speed_mps;
    const size_t side = SideIndex(t.team);
    Vec3 found{};
    float closest = 1e30f;
    const auto feel = [&](uint32_t who, float vx, float vz) {
        if (vx * vx + vz * vz < slow2 || tc_above_suspicion(who)) return;
        const Vec3 at = tc_feet_of(who);
        const float d2 = distance_sq(at, t.pos);
        if (d2 > r * r) return;
        TcSoldier& s = tc_of(who);
        s.sensed[side] = spec.sweep_every_s + 0.4f;
        s.sensed_by[side] = t.owner;
        s.sensed_with[side] = t.kind;
        if (d2 < closest) { closest = d2; found = at; }
    };
    if (tc_is_up(me_) && tc_team_of(me_) != t.team) feel(me_, player_.vel.x, player_.vel.z);
    const int x0 = grid_.cell_x(t.pos.x - r), x1 = grid_.cell_x(t.pos.x + r), z0 = grid_.cell_z(t.pos.z - r), z1 = grid_.cell_z(t.pos.z + r);
    for (int cz = z0; cz <= z1; ++cz) for (int cx = x0; cx <= x1; ++cx) {
        uint32_t s = grid_.cell_head[static_cast<uint32_t>(cz * SpatialGrid::kGridDim + cx)].load(std::memory_order_relaxed);
        for (; s != SpatialGrid::kInvalidId; s = grid_.next_soldier[s]) {
            if (army_.team[s] != t.team && tc_is_up(s)) feel(s, army_.vel_x[s], army_.vel_z[s]);
        }
    }
    for (TcThing& o : tc_things_) {
        if (o.team != t.team && is_charge(o.kind) && distance_sq(o.pos, t.pos) < r * r) o.spotted = spec.sweep_every_s + 0.4f;
    }
    if (closest > r * r || t.kind == KitGadgetId::Mav) return;
    AudioEvent ev;
    ev.type = SoundEventType::CustomSound;
    ev.sound_name = "tugs_beep";
    ev.pos = t.pos;
    ev.volume = 0.6f;
    ev.team = t.team;
    ev.max_dist = 30.0f;
    frame_audio_.push_back(std::move(ev));
    // The owner hears it beep and looks that way, and so do squad mates who listen to them
    std::array<uint32_t, 4> squad{};
    const uint32_t n = tc_members(tc_squad_of(t.owner), squad);
    for (uint32_t k = 0u; k < n; ++k) {
        const uint32_t i = squad[k];
        if (i == me_ || army_.alive[i] == 0u || army_.heard_threat_age[i] < 3.0f || distance_sq(tc_feet_of(i), found) > 25.0f * 25.0f) continue;
        if (i != t.owner && minds_[i].team < 0.45f) continue;
        army_.heard_threat_x[i] = found.x;
        army_.heard_threat_z[i] = found.z;
        army_.heard_threat_age[i] = 0.0f;
    }
}

// The first thing a bullet of `by` strikes between a and b, if it comes before `t`; its id, or 0. For the workers.
uint32_t WarSimulation::Impl::tc_ray_things(const Vec3& a, const Vec3& b, uint8_t team, uint32_t by, float& t) const {
    const Vec3 way = b - a;
    const int steps = 1 + static_cast<int>(std::max(std::fabs(way.x), std::fabs(way.z)) * 0.5f);
    bool any = false;
    for (int k = 0; k <= steps && !any; ++k) {
        const float f = static_cast<float>(k) / static_cast<float>(steps);
        any = tc_thing_cells_[thing_cell(a.x + way.x * f, a.z + way.z * f)] != 0u;
    }
    if (!any) return 0u;
    uint32_t found = 0u;
    const float len2 = std::max(1e-6f, length_sq(way));
    for (const TcThing& o : tc_things_) {
        if (o.health <= 0.0f || o.fuse >= 0.0f || (o.team == team && !(is_charge(o.kind) && (o.owner == by || rule(TcRule::FriendlyFire))))) continue;
        const Vec3 mid = o.pos + o.normal * 0.25f;
        if (distance_sq(a + way * saturate(dot(mid - a, way) / len2), mid) > 0.65f * 0.65f) continue;
        const Mat4 at = StandingOn(o.pos, o.normal, o.yaw);
        const ThingBox box = thing_box(o.kind);
        const auto local = [&](const Vec3& p) {
            const Vec3 d = p - o.pos;
            return Vec3{ dot(d, at.right_axis()), dot(d, at.up_axis()), dot(d, at.forward_axis()) } - box.mid;
        };
        float hit = 0.0f;
        if (!enters_box(local(a), local(b), box.half, hit) || hit >= t) continue;
        t = hit;
        found = o.id;
    }
    return found;
}

// A 40 mm smoke round has burst: nobody sees through the cloud for a while.
void WarSimulation::Impl::tc_burst_smoke(const Vec3& pos, const Vec3& normal) {
    const TcGadgetSpec& spec = GetTcGadgetSpec(KitGadgetId::M320Smoke);
    TcSmokeCloud c;
    c.pos = pos + normalize(normal, { 0.0f, 1.0f, 0.0f }) * 1.2f;
    c.radius = spec.blast_radius_m > 1.0f ? spec.blast_radius_m : 7.0f;
    tc_smoke_.push_back(c);
    for (uint32_t n = 0u; spec.unspots_s > 0.0f && n <= army_.active_count; ++n) {
        const uint32_t who = tc_nth(n);
        if (tc_is_up(who) && distance_sq(tc_feet_of(who), pos) < c.radius * c.radius) tc_of(who).unspottable = spec.unspots_s;
    }
    frame_fx_.push_back({ TcName("fx/vehicles/misc/fx_40mm_smoke"), pos + normal * 0.1f, normalize(normal, { 0.0f, 1.0f, 0.0f }), 1.0f });
    if (tc_own_fx_) return;
    for (int k = 0; k < 50; ++k) {
        ParticleSpawnReq p;
        const float a = next_f01(main_rng_) * kTwoPi, out = std::sqrt(next_f01(main_rng_)) * c.radius * 0.6f;
        p.pos = c.pos + Vec3{ std::cos(a) * out, next_f01(main_rng_) * 1.8f - 0.8f, std::sin(a) * out };
        p.vel = { std::cos(a) * 1.0f, 0.2f, std::sin(a) * 1.0f };
        p.color = { 0.80f, 0.82f, 0.84f, 0.75f };
        p.size = 3.0f + 3.0f * next_f01(main_rng_);
        p.growth = 0.25f;
        p.life = 10.0f + 5.0f * next_f01(main_rng_);
        p.type = ParticleType::Smoke;
        p.emissive = 0.0f;
        p.drag = 1.6f;
        p.gravity = 0.0f;
        append_particle(p);
    }
}

// Whether smoke hides b from a. That of a grenade takes a moment to spread, and thins out at the end.
bool WarSimulation::Impl::tc_in_smoke(const Vec3& a, const Vec3& b) const {
    const Vec3 way = b - a;
    const float len2 = std::max(1e-6f, length_sq(way));
    if (len2 < 2.5f * 2.5f) return false; // right in front of them they still see somebody
    for (const TcSmokeCloud& c : tc_smoke_) {
        const float r = 0.8f * c.radius * saturate(c.age / 1.2f) * saturate((kSmokeLasts - c.age) / 2.5f);
        if (r > 0.5f && distance_sq(a + way * saturate(dot(c.pos - a, way) / len2), c.pos) < r * r) return true;
    }
    constexpr float kHides = 1.8f, kCloseBy = 4.5f; // m
    if (len2 < kCloseBy * kCloseBy) return false;
    for (const LevelSmoke& s : smoke_banks_) {
        if (std::max(a.x, b.x) < s.pos.x - s.radius || std::min(a.x, b.x) > s.pos.x + s.radius ||
            std::max(a.z, b.z) < s.pos.z - s.radius || std::min(a.z, b.z) > s.pos.z + s.radius) continue;
        if (!s.Holds(a) && s.Crossing(a, b) > kHides) return true;
    }
    return false;
}

// Does somebody whose feet are at p stand in the smoke of a fire?
bool WarSimulation::Impl::tc_veiled(const Vec3& p) const {
    return std::any_of(smoke_banks_.begin(), smoke_banks_.end(), [&](const LevelSmoke& s) { return s.Holds(p + Vec3{ 0.0f, 1.0f, 0.0f }); });
}

// ---------------------------------------------------------------------------------------------------------------------
// The player
// ---------------------------------------------------------------------------------------------------------------------

// What the hands have finished doing this tick (tc_player.inl decides when).
void WarSimulation::Impl::tc_player_tools(float dt) {
    repair_sfx_cd_ = std::max(0.0f, repair_sfx_cd_ - dt);
    tactical_beam_.repair_torch_active = false;
    tactical_beam_.repair_intensity = 0.0f;
    if (!tc_is_up(me_) || player_.in_vehicle_idx >= 0 || player_.free_cam || player_.menu_bg_mode) {
        player_.pending_gadget_trigger = player_.pending_c4_detonate = false;
        return;
    }
    const uint8_t team = tc_team_of(me_);
    Vec3 eye{}, fwd{};
    get_player_aim_ray(eye, fwd);
    const Vec3 flat = normalize(Vec3{ fwd.x, 0.0f, fwd.z }, { std::sin(player_.yaw), 0.0f, std::cos(player_.yaw) });

    if (player_.pending_gadget_trigger) {
        player_.pending_gadget_trigger = false;
        const KitGadgetId id = player_.pending_gadget_kind;
        if (id == KitGadgetId::Knife) {
            float best = 2.55f;
            uint32_t who = kTcNobody;
            for (uint32_t i = 0u; i < army_.active_count; ++i) {
                if (i == me_ || !tc_may_hurt(me_, team, i) || !tc_is_up(i)) continue;
                const Vec3 to = tc_feet_of(i) + Vec3{ 0.0f, 1.0f, 0.0f } - eye;
                const float d = length(to);
                if (d >= best || dot(to, fwd) < 0.40f * d) continue;
                best = d;
                who = i;
            }
            if (who != kTcNobody) {
                const Vec3 at = tc_feet_of(who) + Vec3{ 0.0f, 1.2f, 0.0f };
                tc_knife_lands(who, me_, flat * 2.0f);
                AudioEvent ev;
                ev.type = SoundEventType::CustomSound;
                ev.sound_name = "knife_hit";
                ev.pos = at;
                ev.volume = 0.92f;
                ev.is_player = true;
                ev.team = team;
                ev.gadget_id = static_cast<uint16_t>(KitGadgetId::Knife);
                frame_audio_.push_back(std::move(ev));
            } else if (!tc_knife_things(eye, fwd)) {
                tc_knife_scenery(eye, fwd);
            }
        } else {
            tc_player_uses(id, player_.pending_gadget_slot);
        }
    }

    if (player_.pending_c4_detonate) {
        player_.pending_c4_detonate = false;
        uint32_t n = 0u;
        for (TcThing& t : tc_things_) {
            if (t.owner == me_ && t.kind == KitGadgetId::C4Explosive && t.health > 0.0f && t.fuse < 0.0f) t.fuse = 0.02f + 0.05f * static_cast<float>(n++);
        }
        if (n > 0u) tc_say(me_, TcVoice::Detonating);
        if (n > 0u || player_.active_slot == KitEquipSlot::SpecialTool) tc_gadget_sound("c4_detonator", eye, KitGadgetId::C4Explosive, 0.9f);
        if (n == 0u && player_.active_slot == KitEquipSlot::SpecialTool) {
            player_.gadget_status_banner = "C4 DETONATOR: NO CHARGES PLANTED";
            player_.gadget_status_timer = 2.0f;
        }
    }

    const KitLoadoutSelection sel = SanitizeKitLoadout(player_.kit, player_.loadout.for_kit(player_.kit), team);
    if (sel.gadget1 == KitGadgetId::Defibrillator || sel.gadget2 == KitGadgetId::Defibrillator) player_.defib_target_in_range = tc_wounded_ahead(eye, flat) != kTcNobody;
    if (player_.repair_torch_firing) tc_player_torch(dt, eye, fwd, KitGadgetId::RepairTorch, GetTcGadgetSpec(KitGadgetId::RepairTorch).direct_damage);
}

void WarSimulation::Impl::tc_gadget_sound(const char* name, const Vec3& pos, KitGadgetId id, float volume, uint32_t who) {
    AudioEvent ev;
    ev.type = SoundEventType::CustomSound;
    ev.sound_name = name;
    ev.pos = pos;
    ev.volume = volume;
    tc_made_by(ev, who);
    ev.team = tc_team_of(who);
    ev.gadget_id = static_cast<uint16_t>(id);
    frame_audio_.push_back(std::move(ev));
}

// The gadget in hand does what it is for. `slot`: 1 to 3.
void WarSimulation::Impl::tc_player_uses(KitGadgetId id, uint8_t slot) {
    int32_t& left = slot <= 1u ? player_.gadget1_ammo : (slot == 2u ? player_.gadget2_ammo : player_.gadget3_ammo);
    float& wait = slot <= 1u ? player_.gadget1_cooldown : (slot == 2u ? player_.gadget2_cooldown : player_.gadget3_cooldown);
    if (tc_launch(id, left, wait)) return;
    if (is_steered(id)) {
        for (const TcThing& t : tc_things_) if (t.owner == me_ && t.kind == id && t.health > 0.0f) return tc_take_over(t.id);
    }
    const TcGadgetSpec& spec = GetTcGadgetSpec(id);
    Vec3 eye{}, fwd{};
    get_player_aim_ray(eye, fwd);
    const float yaw = std::atan2(fwd.x, fwd.z);
    const Vec3 flat{ std::sin(yaw), 0.0f, std::cos(yaw) };

    if (id == KitGadgetId::Defibrillator) {
        wait = 0.75f;
        tc_gadget_sound("defib_zap", eye + fwd * 0.6f, id, 0.95f);
        if (const uint32_t who = tc_wounded_ahead(eye, flat); who != kTcNobody) {
            tc_revive(who, me_);
        } else if (const uint32_t foe = tc_foe_ahead(eye, flat); foe != kTcNobody) {
            // Not what they are made for, but it does stop a heart
            const Vec3 at = tc_feet_of(foe);
            TcHarm h;
            h.target = foe;
            h.by = me_;
            h.by_team = tc_team_of(me_);
            h.damage = 100.0f;
            h.zone = TcBodyZone::Chest;
            h.arm = { TcArmKind::Gadget, static_cast<uint8_t>(id) };
            h.from = player_.pos;
            h.push = flat * 2.0f;
            h.distance = distance(at, player_.pos);
            tc_hurt(h);
            tc_say(me_, TcVoice::ZapEnemy);
        }
        return;
    }
    const bool bag = is_bag(id);
    if (!bag && left <= 0) return;
    switch (id) {
    case KitGadgetId::MedkitBag:
    case KitGadgetId::AmmoBox:
    case KitGadgetId::C4Explosive: {
        Vec3 from = eye + fwd * 0.45f - Vec3{ 0.0f, 0.12f, 0.0f };
        ShotHit h;
        if (tc_ray(eye, from, h, UINT32_MAX, false)) from = eye;
        tc_put_down(me_, id, from, fwd * spec.speed_mps + Vec3{ 0.0f, spec.speed_up_mps, 0.0f } + player_.vel * spec.inherits, yaw);
        tc_gadget_sound(bag ? "bag_drop" : "c4_plant", from, id, 0.9f);
        tc_say(me_, !bag ? TcVoice::PlacingCharge : id == KitGadgetId::MedkitBag ? TcVoice::HereIsMedkit : TcVoice::HereIsAmmo);
        break;
    }
    case KitGadgetId::Claymore:
    case KitGadgetId::AtMine: {
        const Vec3 chest = player_.pos + Vec3{ 0.0f, std::min(0.9f, player_.eye_height), 0.0f };
        Vec3 from = chest + flat * 0.55f;
        ShotHit h;
        if (tc_ray(chest, from + flat * 0.15f, h, UINT32_MAX, false)) from = chest;
        tc_put_down(me_, id, from, flat * spec.speed_mps + Vec3{ 0.0f, spec.speed_up_mps, 0.0f }, yaw);
        tc_gadget_sound(id == KitGadgetId::Claymore ? "claymore_plant" : "at_mine_plant", from, id, 0.9f);
        break;
    }
    case KitGadgetId::Mortar:
    case KitGadgetId::Mav:
    case KitGadgetId::EodBot:
    case KitGadgetId::Soflam:
    case KitGadgetId::TugsSensor:
    case KitGadgetId::RadioBeacon: {
        ShotHit ground;
        TcSpy* const spy = id == KitGadgetId::RadioBeacon && player_.tc.spy ? &spies_[tc_team_of(me_) == 2u ? 1u : 0u] : nullptr;
        const bool room = tc_ground_ahead(player_.pos, player_.eye_height, yaw, std::max(0.4f, spec.ahead_m), ground);
        const bool safe = room && id == KitGadgetId::Mortar && !tc_enemy_may_come(tc_team_of(me_), ground.pos);
        if (!room || safe || (id == KitGadgetId::Mortar && !tc_open_sky(ground.pos))) {
            player_.gadget_status_banner = safe ? std::string("NO MORTAR WHERE THE ENEMY CANNOT GO")
                                         : room ? std::string("THE MORTAR NEEDS OPEN SKY") : std::string("NO ROOM FOR THE ") + thing_name(id);
            player_.gadget_status_timer = 1.5f;
            wait = 0.4f;
            return;
        }
        tc_put_down(me_, id, ground.pos + Vec3{ 0.0f, 0.05f, 0.0f }, {}, yaw);
        tc_gadget_sound("gadget_plant", ground.pos, id, 0.9f);
        if (spy != nullptr) { // to the others it is one of theirs
            tc_things_.back().fake = true;
            spy->beacon = tc_things_.back().id;
            spy->beacon_left = false;
        }
        break;
    }
    default: return;
    }
    if (!bag) --left;
    wait = std::max(0.1f, spec.reload_s) + (bag ? 1.0f : 0.0f); // a new one is in the pocket a second later
    player_.tc.leave = bag || (left <= 0 && id != KitGadgetId::C4Explosive && !is_steered(id));
    if (spec.enters) tc_take_over(tc_things_.back().id);
    else if (is_steered(id)) tc_tip(4.0f, "LMB", "", kTakeControl); // TC leaves that to whoever has put it down
}

// Charges that outlast their owner for a few seconds do not wait for the next life: only whoever is helped up still has them.
void WarSimulation::Impl::tc_leave_charges(uint32_t who) {
    for (TcThing& t : tc_things_) if (t.owner == who && t.orphan > 0.0f && t.fuse < 0.0f && GetTcGadgetSpec(t.kind).after_death_s > 0.0f) t.health = 0.0f;
}

// What the other side has put down can be called out as well: the whole team has it on the map for as long as TC's files say (SpottedTime).
bool WarSimulation::Impl::tc_spot_things(const Vec3& eye, const Vec3& fwd, float half) {
    const uint8_t team = tc_team_of(me_);
    bool any = false;
    for (TcThing& t : tc_things_) {
        const float lasts = GetTcGadgetSpec(t.kind).spotted_s;
        if (t.team == team || t.fake || t.health <= 0.0f || lasts <= 0.0f || is_bag(t.kind)) continue;
        const Vec3 at = t.pos + t.normal * 0.12f, to = at - eye;
        const float along = dot(to, fwd);
        if (along < 0.3f || along > rules_->soldier.spot_range) continue;
        if (std::atan2(length(to - fwd * along), along) - std::atan2(0.3f, along) > half || !can_see(eye, at)) continue;
        if (dark_ && along > 6.0f && !tc_has_lamp_on(me_) && tc_dark_at(t.pos)) continue;
        t.spotted = std::max(t.spotted, lasts);
        any = true;
    }
    return any;
}

// The knife breaks what the enemy has put down. That a charge does not go off then is our reading: nobody could make use of it otherwise.
bool WarSimulation::Impl::tc_knife_things(const Vec3& eye, const Vec3& fwd) {
    float best = 2.3f;
    TcThing* found = nullptr;
    for (TcThing& t : tc_things_) {
        if (t.team == tc_team_of(me_) || t.health <= 0.0f || t.fuse >= 0.0f) continue;
        const ThingBox box = thing_box(t.kind);
        const Vec3 mid = t.pos + t.normal * box.mid.y, to = mid - eye;
        const float d = length(to);
        if (d >= best || dot(to, fwd) < 0.85f * d || !can_see(eye, mid + t.normal * box.half.y)) continue;
        best = d;
        found = &t;
    }
    if (found == nullptr) return false;
    const Vec3 at = found->pos + found->normal * thing_box(found->kind).mid.y;
    tc_note_impact(at, -fwd, fwd, TcSurface::Metal, TcImpactKind::Knife, me_);
    const float strike = 100.0f;
    if (is_charge(found->kind) && found->health <= strike) {
        tc_credit_thing(*found, me_, { TcArmKind::Knife, tc_knife_of(me_) });
        tc_hit_tick_ = true;
        found->health = 0.0f;
    } else {
        tc_hurt_thing(*found, strike, me_, { TcArmKind::Knife, tc_knife_of(me_) });
    }
    return true;
}

// The comrade on the floor the paddles would reach.
uint32_t WarSimulation::Impl::tc_wounded_ahead(const Vec3& eye, const Vec3& flat) const {
    const float reach = GetTcGadgetSpec(KitGadgetId::Defibrillator).reach_m + 0.4f; // a body is long
    float best = reach;
    uint32_t who = kTcNobody;
    for (uint32_t i = 0u; i < army_.active_count; ++i) {
        if (tc_[i].life != TcLife::Down || army_.team[i] != tc_team_of(me_) || !tc_can_be_revived(i)) continue;
        const Vec3 at = tc_feet_of(i);
        const float dx = at.x - player_.pos.x, dz = at.z - player_.pos.z, d = std::sqrt(dx * dx + dz * dz);
        if (d >= best || std::fabs(at.y - player_.pos.y) > 1.3f || (d > 0.8f && dx * flat.x + dz * flat.z < 0.35f * d)) continue;
        ShotHit h;
        if (tc_ray(eye, at + Vec3{ 0.0f, 0.35f, 0.0f }, h, UINT32_MAX, true) && distance(h.pos, at) > 0.8f) continue;
        best = d;
        who = i;
    }
    return who;
}

// The enemy on their feet the paddles would touch.
uint32_t WarSimulation::Impl::tc_foe_ahead(const Vec3& eye, const Vec3& flat) const {
    float best = GetTcGadgetSpec(KitGadgetId::Defibrillator).reach_m;
    uint32_t who = kTcNobody;
    for (uint32_t i = 0u; i < army_.active_count; ++i) {
        if (i == me_ || !tc_is_up(i) || !tc_may_hurt(me_, tc_team_of(me_), i) || army_.in_vehicle_cabin[i] != 0u || tc_[i].scene >= 0) continue;
        const Vec3 at = tc_feet_of(i);
        const float dx = at.x - player_.pos.x, dz = at.z - player_.pos.z, d = std::sqrt(dx * dx + dz * dz);
        if (d >= best || std::fabs(at.y - player_.pos.y) > 1.2f || dx * flat.x + dz * flat.z < 0.75f * d) continue;
        ShotHit h;
        const Vec3 chest = at + Vec3{ 0.0f, kTcChestAt[tc_stance_of(i)], 0.0f };
        if (tc_ray(eye, chest, h, UINT32_MAX, false)) continue;
        best = d;
        who = i;
    }
    return who;
}

// The flame of the repair tool: it hurts people, takes gadgets apart without setting them off, and burns at walls.
void WarSimulation::Impl::tc_player_torch(float dt, const Vec3& eye, const Vec3& fwd, KitGadgetId with, float damage) {
    const TcGadgetSpec& spec = GetTcGadgetSpec(KitGadgetId::RepairTorch);
    const uint8_t team = tc_team_of(me_);
    const float reach = std::max(1.0f, spec.reach_m);
    const Vec3 end = eye + fwd * reach;
    ShotHit wall;
    float t = 1.0f;
    const bool solid = tc_ray(eye, end, wall, UINT32_MAX, false);
    if (solid) t = clamp_val(distance(eye, wall.pos) / reach, 0.0f, 1.0f);
    uint32_t body = kTcNobody;
    for (uint32_t i = 0u; i < army_.active_count; ++i) {
        if (i == me_ || !tc_may_hurt(me_, team, i) || !tc_is_up(i) || distance_sq(tc_feet_of(i) + Vec3{ 0.0f, 1.0f, 0.0f }, eye) > (reach + 1.5f) * (reach + 1.5f)) continue;
        float at = 1.0f;
        TcBodyZone zone = TcBodyZone::Body;
        if (tc_ray_body(i, eye, end, workers_[0].tc_pose, at, zone, true) && at < t) { t = at; body = i; }
    }
    const uint32_t thing = tc_ray_things(eye, end, team, kTcNobody, t);
    Vec3 plate{};
    const uint32_t wheel = wheels_.empty() ? kNoWheel : tc_ray_wheels(eye, end, kNoWheel, t, plate);
    if (wheel != kNoWheel) body = kTcNobody;
    const bool touches = solid || body != kTcNobody || thing != 0u || wheel != kNoWheel;
    const Vec3 at = eye + fwd * (reach * t);
    tactical_beam_.repair_torch_active = true;
    tactical_beam_.repair_torch_damaging_enemy = body != kTcNobody || thing != 0u;
    tactical_beam_.repair_origin = eye + fwd * 0.65f - Vec3{ 0.0f, 0.12f, 0.0f };
    tactical_beam_.repair_hit_pos = at;
    tactical_beam_.repair_touches = touches;
    tactical_beam_.repair_intensity = 1.0f;
    if (repair_sfx_cd_ <= 0.0f) {
        repair_sfx_cd_ = 0.22f;
        const bool cuts = wheel == kNoWheel ? tactical_beam_.repair_torch_damaging_enemy : !tc_wheel_of(wheel, team);
        tc_gadget_sound(cuts ? "repair_torch_cuts" : wheel != kNoWheel ? "repair_torch_mends" : "repair_torch_hiss", at, KitGadgetId::RepairTorch, 0.72f);
    }
    if (!touches) return;
    if (!tc_own_fx_) {
        for (int k = 0; k < 2; ++k) {
            ParticleSpawnReq p;
            p.pos = at;
            p.vel = fwd * -2.0f + Vec3{ rand_signed(main_rng_) * 3.5f, 1.5f + next_f01(main_rng_) * 3.0f, rand_signed(main_rng_) * 3.5f };
            p.color = { 1.0f, 0.62f, 0.22f, 1.0f };
            p.size = 0.05f;
            p.life = 0.22f;
            p.type = ParticleType::SparkBlood;
            p.emissive = 4.2f;
            p.gravity = 9.8f;
            append_particle(p);
        }
    }
    TcPlayerState& b = player_.tc;
    b.torch_due += dt * std::max(1.0f, spec.per_second);
    for (; b.torch_due >= 1.0f; b.torch_due -= 1.0f) {
        if (wheel != kNoWheel) {
            tc_torch_wheel(wheel, with, at, fwd);
        } else if (thing != 0u) {
            for (TcThing& o : tc_things_) {
                if (o.id != thing || o.health <= 0.0f) continue;
                o.health -= damage;
                o.since_hurt = 0.0f;
                tc_hit_tick_ = true;
                if (o.health <= 0.0f) tc_credit_thing(o, me_, { TcArmKind::Gadget, static_cast<uint8_t>(with) }); // no bang
                break;
            }
        } else if (body != kTcNobody) {
            if (!tc_is_up(body)) break;
            TcHarm h;
            h.target = body;
            h.by = me_;
            h.by_team = team;
            h.damage = damage * 2.0f; // TC: twice as much on people
            h.arm = { TcArmKind::Gadget, static_cast<uint8_t>(with) };
            h.from = eye;
            h.push = fwd * 0.5f;
            h.distance = reach * t;
            tc_hurt(h);
        } else if (wall.placement != UINT32_MAX) {
            const size_t before = destruction_.bursts.size();
            destruction_.Hit(wall.placement, wall.piece, wall.pos, fwd, damage, DestructHit::RepairTool, 0.0f);
            destruction_.Blame({ destruction_.loose.size(), before }, me_, team, wall.normal); // whoever works on a car with a torch
        }
    }
}

// What of their own the player could take back: right in front of them.
const TcThing* WarSimulation::Impl::tc_own_thing_ahead() const {
    if (!tc_is_up(me_) || player_.in_vehicle_idx >= 0) return nullptr;
    Vec3 eye{}, fwd{};
    get_player_aim_ray(eye, fwd);
    const TcThing* best = nullptr;
    float score = 1e30f;
    const KitLoadoutSelection sel = SanitizeKitLoadout(player_.kit, player_.loadout.for_kit(player_.kit), tc_team_of(me_));
    for (const TcThing& t : tc_things_) {
        if (t.owner != me_ || !t.resting || t.health <= 0.0f || t.fuse >= 0.0f || is_bag(t.kind)) continue;
        if (t.kind != sel.gadget1 && t.kind != sel.gadget2 && t.kind != sel.gadget3) continue; // of a kit they no longer have
        if (std::any_of(level_moves_.Lifts().begin(), level_moves_.Lifts().end(), [&](const LevelMoves::Lift& l) { return l.Holds(t.pos, l.y) && !l.Holds(player_.pos, l.y); })) continue; // to be sent
        const Vec3 to = t.pos + t.normal * 0.1f - eye;
        const float d = length(to), flat = std::sqrt(to.x * to.x + to.z * to.z);
        if (flat > kPickUpReach || std::fabs(t.pos.y - player_.pos.y) > 2.2f) continue;
        const float off = std::acos(clamp_val(dot(to, fwd) / std::max(0.1f, d), -1.0f, 1.0f));
        if (off > deg_to_rad(35.0f) || off + d * 0.1f >= score) continue;
        score = off + d * 0.1f;
        best = &t;
    }
    return best;
}

void WarSimulation::Impl::tc_pick_up() {
    const TcThing* mine = tc_own_thing_ahead();
    if (!mine) return;
    const uint32_t id = mine->id;
    const KitGadgetId kind = mine->kind;
    const KitLoadoutSelection sel = SanitizeKitLoadout(player_.kit, player_.loadout.for_kit(player_.kit), tc_team_of(me_));
    const KitGadgetId slots[3] = { sel.gadget1, sel.gadget2, sel.gadget3 };
    int32_t* const left[3] = { &player_.gadget1_ammo, &player_.gadget2_ammo, &player_.gadget3_ammo };
    const int32_t full[3] = { player_.gadget1_max_ammo, player_.gadget2_max_ammo, player_.gadget3_max_ammo };
    bool back = false;
    for (size_t k = 0u; k < 3u; ++k) {
        if (slots[k] != kind) continue;
        *left[k] = std::min(full[k], *left[k] + 1);
        back = true;
    }
    if (!back) return; // they carry something else by now
    for (TcThing& t : tc_things_) if (t.id == id) t.health = 0.0f;
    tc_gadget_sound("gadget_plant", player_.pos, kind, 0.7f);
}

// ---------------------------------------------------------------------------------------------------------------------
// Bots
// ---------------------------------------------------------------------------------------------------------------------

// Somebody calls for a medic or for ammunition: the nearest comrade in view who has got some comes over.
void WarSimulation::Impl::tc_ask_for(uint32_t who, KitGadgetId bag, uint32_t whom) {
    const Vec3 at = tc_feet_of(who);
    const uint8_t team = tc_team_of(who);
    float best = 30.0f;
    uint32_t helper = kTcNobody;
    for (uint32_t i = 0u; i < bots(); ++i) {
        if (i == who || army_.team[i] != team || !tc_is_up(i) || !carries(army_.gear[i], bag) || (whom != kTcNobody && i != whom)) continue;
        const TcSoldier& s = tc_[i];
        if (s.client == who) return; // on the way
        if (s.patient != kTcNobody || s.client != kTcNobody || s.crate >= 0 || s.gadget_wait > 6.0f || army_.own_sight_age[i] < 1.0f) continue;
        const Vec3 from = tc_feet_of(i);
        const float d = distance(from, at) * (tc_same_squad(i, who) ? 0.6f : 1.0f);
        if (std::fabs(from.y - at.y) > 1.6f || d >= best || !can_see(from + Vec3{ 0.0f, 1.4f, 0.0f }, at + Vec3{ 0.0f, 1.0f, 0.0f })) continue;
        best = d;
        helper = i;
    }
    if (helper == kTcNobody) return;
    tc_[helper].client = who;
    tc_[helper].client_s = 9.0f;
    tc_say(helper, TcVoice::Affirmative);
}

// The comrade in front of the player with whom [Q] arranges something: one who has got what the player needs, or who needs what
// the player has got.
TcQuickHint WarSimulation::Impl::tc_deal_ahead(uint32_t& whom) const {
    const TcSoldierRules& r = rules_->soldier;
    const uint8_t team = tc_team_of(me_);
    whom = kTcNobody;
    if (!tc_is_up(me_) || round_over_ || player_.in_vehicle_idx >= 0 || tc_of(me_).carries != TcCarries::All) return TcQuickHint::None;
    const KitLoadoutSelection sel = SanitizeKitLoadout(player_.kit, player_.loadout.for_kit(player_.kit), team);
    const TcEvaluatedShotBallistics gun = EvalTcShotBallistics(PrimarySpecFor(sel, player_.kit, team), sel);
    const size_t main = static_cast<size_t>(clamp_val(player_.weapon_idx, 0, 4));
    const auto low = [&](int32_t rounds, const TcEvaluatedShotBallistics& g) { return static_cast<float>(rounds) < r.ask_ammo_below * static_cast<float>(std::max(1, g.mag_size + g.MaxReserve())); };
    const bool hurt = player_.hp < r.ask_heal_below * player_.max_hp, short_of = low(player_.ammo[main] + player_.reserve_ammo[main], gun);
    const BotGear own = GearOf(sel);
    const bool medic = carries(own, KitGadgetId::MedkitBag), feeds = carries(own, KitGadgetId::AmmoBox);
    if (!hurt && !short_of && !medic && !feeds) return TcQuickHint::None;
    Vec3 eye{}, fwd{};
    float best = deg_to_rad(tc_looks_from(eye, fwd) * 0.5f);
    TcQuickHint what = TcQuickHint::None;
    for (uint32_t i = 0u; i < army_.active_count; ++i) {
        if (i == me_ || army_.team[i] != team || !tc_is_up(i) || army_.in_vehicle_cabin[i] != 0u) continue;
        const Vec3 feet = tc_feet_of(i);
        if (distance_sq(feet, eye) > std::max(r.ask_heal_m, r.ask_ammo_m) * std::max(r.ask_heal_m, r.ask_ammo_m)) continue;
        TcQuickHint deal = TcQuickHint::None;
        if (hurt && carries(army_.gear[i], KitGadgetId::MedkitBag)) deal = TcQuickHint::AskMedic;
        else if (short_of && carries(army_.gear[i], KitGadgetId::AmmoBox)) deal = TcQuickHint::AskAmmo;
        else if (tc_[i].carries != TcCarries::All) continue;
        else if (medic && army_.health[i] < r.ask_heal_below * army_.max_health[i]) deal = TcQuickHint::GiveMedic;
        else if (feeds && low(static_cast<int32_t>(army_.ammo_clip[i]) + tc_[i].reserve, tc_guns_[i])) deal = TcQuickHint::GiveAmmo;
        else continue;
        const Vec3 chest = feet + Vec3{ 0.0f, kTcChestAt[tc_stance_of(i)], 0.0f }, to = chest - eye;
        const bool about_health = deal == TcQuickHint::AskMedic || deal == TcQuickHint::GiveMedic;
        const float along = dot(to, fwd);
        if (along < 0.4f || along > (about_health ? r.ask_heal_m : r.ask_ammo_m)) continue;
        const float off = std::atan2(length(to - fwd * along), along) - std::atan2(0.5f, along);
        if (off > best || !can_see(eye, chest)) continue;
        best = off;
        whom = i;
        what = deal;
    }
    return what;
}

// TC tells what [Q] would do when somebody like that comes into view.
void WarSimulation::Impl::tc_hint_ahead(float dt) {
    tc_hint_rest_s_ = std::max(0.0f, tc_hint_rest_s_ - dt);
    if (sim_tick_ % 8u != 3u) return;
    uint32_t whom = kTcNobody;
    const TcQuickHint now = tc_deal_ahead(whom);
    if (now == TcQuickHint::None) {
        if ((tc_hint_gone_s_ += 8.0f * dt) > 0.6f) {
            tc_hint_ = now;
            tc_hint_due_ = false;
        }
        return;
    }
    tc_hint_gone_s_ = 0.0f;
    if (now != tc_hint_) tc_hint_due_ = true;
    tc_hint_ = now;
    if (!tc_hint_due_ || tc_hint_rest_s_ > 0.0f) return;
    tc_hint_due_ = false;
    tc_hint_rest_s_ = rules_->tags.hint_rest_s;
    switch (now) {
    case TcQuickHint::AskAmmo:   tc_tip(2.0f, "Q", "ID_H_MES_ASK_FOR_AMMO", "REQUEST AMMO"); break;
    case TcQuickHint::AskMedic:  tc_tip(2.0f, "Q", "ID_H_MES_ASK_FOR_MEDIC", "REQUEST HEALING"); break;
    case TcQuickHint::GiveAmmo:  tc_tip(2.0f, "Q", "ID_H_MES_OFFER_AMMO", "OFFER AMMO"); break;
    case TcQuickHint::GiveMedic: tc_tip(2.0f, "Q", "ID_H_MES_OFFER_MEDIC", "OFFER HEALING"); break;
    case TcQuickHint::None: return;
    }
    tc_hint_tip_ = tooltip_.number;
}

// [Q] with no enemy in view: at a comrade who has what the player needs it asks them for it, to one who needs what the player
// has it offers that, and at an objective the leader of a squad gives an order.
void WarSimulation::Impl::tc_ask_or_order() {
    const TcSoldierRules& r = rules_->soldier;
    if (!tc_is_up(me_) || round_over_) return;
    uint32_t whom = kTcNobody;
    const TcQuickHint deal = tc_deal_ahead(whom);
    if (deal != TcQuickHint::None && tc_hint_tip_ == tooltip_.number) tooltip_.life_sec = std::min(tooltip_.life_sec, tooltip_.age_sec); // no need to say it any more
    switch (deal) {
    case TcQuickHint::AskMedic:
        tc_say(me_, TcVoice::NeedMedic);
        tc_ask_for(me_, KitGadgetId::MedkitBag, whom);
        return;
    case TcQuickHint::AskAmmo:
        tc_say(me_, TcVoice::NeedAmmo);
        tc_ask_for(me_, KitGadgetId::AmmoBox, whom);
        return;
    case TcQuickHint::GiveMedic:
    case TcQuickHint::GiveAmmo: {
        const bool health = deal == TcQuickHint::GiveMedic;
        tc_say(me_, health ? TcVoice::LetMeHeal : TcVoice::HereIsAmmo);
        // Who is not busy comes over and waits for the bag
        TcSoldier& s = tc_[whom];
        if (army_.own_sight_age[whom] <= 1.5f || s.since_hurt <= 1.0f || s.patient != kTcNobody || s.client != kTcNobody || s.crate >= 0 || s.scene >= 0 ||
            s.errand != UINT32_MAX || s.fetches != TcFetch::Nothing) return;
        s.fetches = TcFetch::Offer;
        s.fetch = static_cast<uint32_t>(health ? KitGadgetId::MedkitBag : KitGadgetId::AmmoBox);
        s.errand_s = 0.0f;
        tc_say(whom, TcVoice::Affirmative);
        return;
    }
    case TcQuickHint::None: break;
    }
    Vec3 eye{}, fwd{};
    tc_looks_from(eye, fwd);

    if (my_first_ == kTcNobody || IsDeathmatchMode(match_config_.mode)) return;
    const float cone = std::cos(deg_to_rad(r.order_fov_deg * 0.5f));
    const auto at_it = [&](const Vec3& place) { return dot(normalize(place + Vec3{ 0.0f, 1.5f, 0.0f } - eye), fwd) >= cone; };
    bool any = false;
    if (IsRushMode(match_config_.mode)) {
        for (uint32_t m = 0u; m < rush_mcom_count_ && !any; ++m) any = tc_station_stands(m) && tc_base_open() && at_it(rush_mcoms_[m].state.pos);
    } else {
        for (size_t c = 0u; c < cps_.size() && !any; ++c) any = !cps_[c].def.unable_to_change_team && at_it(cps_[c].def.pos);
    }
    if (any) tc_give_order(SquadOrderType::AttackFlag); // it finds out what there is to do
}

// Before they go for a place that others hold, a bot puts smoke on the last stretch of the way. True if it fired.
bool WarSimulation::Impl::tc_fog_the_way(uint32_t i, Vec3& at_out) {
    const SquadState sq = tc_orders(i);
    const uint8_t team = army_.team[i];
    const bool rush = IsRushMode(match_config_.mode);
    if (rush && match_.fallback_s > 3.0f) return false; // nobody may go in yet
    // Once the charge is ticking they want to see who comes for it
    if (rush && sq.target_mcom_idx >= 0 && rush_mcoms_[static_cast<size_t>(sq.target_mcom_idx)].state.state == 1u) return false;
    if (rush ? team != 1u : (cps_.empty() || cps_[sq.target_cp_idx % cps_.size()].owner_team == static_cast<int32_t>(team))) return false;
    const auto& plans = tc_guards_[UniformOf(team) == 2u ? 0u : 1u]; // of those who would hold it against them
    const int32_t goal = goal_fields_.Find(sq.goal_nav_node);
    if (goal >= 0 && minds_[i].party != 0u) {
        const TcParty* const p = tc_party_of(i);
        return p != nullptr && p->stage == TcParty::Stage::Ready && tc_fog_the_bend(i, goal, at_out);
    }
    if (goal < 0 || static_cast<size_t>(goal) >= plans.size() || plans[static_cast<size_t>(goal)].ways_in.empty()) return false;
    const std::vector<Vec3>& ways = plans[static_cast<size_t>(goal)].ways_in;
    const Vec3 to{ nav_.node_x[sq.goal_nav_node], nav_.node_y[sq.goal_nav_node], nav_.node_z[sq.goal_nav_node] };
    const Vec3 feet = tc_feet_of(i), eye = feet + Vec3{ 0.0f, 1.5f, 0.0f };
    const float away = flat_distance(feet, to);
    if (away < 16.0f || away > 75.0f) return false;
    const TcGadgetSpec& spec = GetTcGadgetSpec(KitGadgetId::M320Smoke);
    // Best across the way they are about to take, a little nearer to those who hold it than to themselves
    struct Aim { float worth; Vec3 at; };
    Aim aims[12];
    uint32_t n = 0u;
    for (uint32_t k = 0u; k < 12u; ++k) {
        const Vec3 at = ways[static_cast<size_t>(next_u64(main_rng_) % ways.size())] + Vec3{ 0.0f, 0.3f, 0.0f };
        const float d = distance(at, eye), along = ((at.x - feet.x) * (to.x - feet.x) + (at.z - feet.z) * (to.z - feet.z)) / (away * away);
        if (d < 13.0f || d > 55.0f || flat_distance(at, to) > away - 6.0f || tc_in_smoke(eye, at)) continue;
        const float beside = std::hypot(at.x - feet.x - (to.x - feet.x) * along, at.z - feet.z - (to.z - feet.z) * along);
        aims[n++] = { std::fabs(along - 0.6f) * 12.0f + beside, at };
    }
    std::sort(aims, aims + n, [](const Aim& a, const Aim& b) { return a.worth < b.worth; });
    for (uint32_t k = 0u; k < std::min(n, 4u); ++k) {
        const Vec3 at = aims[k].at;
        const float d = distance(at, eye);
        const float t = d / std::max(20.0f, spec.speed_mps);
        const Vec3 top = (at + eye) * 0.5f + Vec3{ 0.0f, 0.125f * spec.gravity_mps2 * t * t, 0.0f };
        ShotHit h;
        if (tc_ray(eye, top, h, UINT32_MAX, true) || (tc_ray(top, at, h, UINT32_MAX, true) && distance(h.pos, at) > 4.0f)) continue;
        at_out = at;
        return true;
    }
    return false;
}

bool WarSimulation::Impl::tc_has_smoke(uint32_t i) const {
    return carries(army_.gear[i], KitGadgetId::M320Smoke) && tc_[i].gadget_left[0] > 0u;
}

// How far soldier i can still go on their road before somebody sees them from where comrades have been shot down around there.
// Smoke in between counts.
WarSimulation::Impl::TcEdge WarSimulation::Impl::tc_edge_of_fire(uint32_t i, int32_t goal, float far_m) const {
    TcEdge edge;
    if (goal < 0) return edge;
    const Vec3 feet = tc_feet_of(i);
    const uint32_t road = army_.route_variant[i];
    uint32_t node = army_.nav_node[i], here = node;
    float close = 1e9f;
    for (uint32_t step = 0u; step < 48u && node < nav_.num_nodes(); ++step) { // they have gone some way since they planned this stretch
        const float d = flat_distance(feet, { nav_.node_x[node], 0.0f, nav_.node_z[node] });
        if (d < close) { close = d; here = node; }
        node = goal_fields_.Next(nav_, goal, road, node);
    }
    if (close > 4.0f) return edge;
    std::array<Vec3, 64> way{};
    uint32_t steps = 0u;
    way[steps++] = feet;
    float gone = 0.0f;
    for (node = here; gone < far_m && steps < way.size(); ) {
        node = goal_fields_.Next(nav_, goal, road, node);
        if (node >= nav_.num_nodes()) break;
        way[steps] = { nav_.node_x[node], nav_.node_y[node], nav_.node_z[node] };
        gone += length(way[steps] - way[steps - 1u]);
        ++steps;
    }
    std::array<Vec3, 4> from{};
    uint32_t n = 0u;
    Vec3 last{ 1e9f, 0.0f, 1e9f };
    for (uint32_t k = 0u; k < steps; ++k) {
        if (k + 1u < steps && flat_distance(way[k], last) < 5.0f) continue;
        last = way[k];
        n = tc_shot_from(army_.team[i], last, from.data(), n, static_cast<uint32_t>(from.size()));
    }
    gone = 0.0f;
    for (uint32_t k = 0u; k < steps && n > 0u; ++k) {
        if (k > 0u) gone += length(way[k] - way[k - 1u]);
        const Vec3 head = way[k] + Vec3{ 0.0f, 1.3f, 0.0f };
        for (uint32_t e = 0u; e < n; ++e) {
            const Vec3 eye = from[e] + Vec3{ 0.0f, 1.5f, 0.0f };
            if (tc_in_smoke(eye, head) || !collider_.HasLineOfSight(eye, head)) continue;
            edge.at = way[k];
            edge.from = from[e];
            edge.away = gone;
            return edge;
        }
    }
    return edge;
}

// On the way around: a cloud between the next place where they would be shot at and whoever shoots there.
bool WarSimulation::Impl::tc_fog_the_bend(uint32_t i, int32_t goal, Vec3& at_out) const {
    constexpr float kHidden = 5.2f; // m: how far from the middle of the cloud a look may pass
    const TcEdge edge = tc_edge_of_fire(i, goal, 30.0f);
    if (edge.away > 30.0f || distance(edge.from, edge.at) < 9.0f) return false; // whoever is that close has to be shot
    const Vec3 eye = tc_feet_of(i) + Vec3{ 0.0f, 1.5f, 0.0f };
    // The road from there on, and who has shot into it lately
    std::array<Vec3, 12> way{};
    std::array<Vec3, 8> from{};
    uint32_t steps = 0u, n = 0u;
    float gone = 0.0f;
    for (uint32_t node = nav_.find_nearest_node_3d(edge.at.x, edge.at.y, edge.at.z, true); node < nav_.num_nodes() && steps < way.size() && gone < 20.0f; ) {
        const Vec3 at{ nav_.node_x[node], nav_.node_y[node], nav_.node_z[node] };
        if (steps == 0u || distance(at, way[steps - 1u]) > 1.6f) {
            if (steps > 0u) gone += distance(at, way[steps - 1u]);
            way[steps++] = at;
            n = tc_shot_from(army_.team[i], at, from.data(), n, static_cast<uint32_t>(from.size()));
        }
        node = goal_fields_.Next(nav_, goal, army_.route_variant[i], node);
    }
    struct Look { Vec3 eye, head; };
    std::array<Look, 96> looks{};
    uint32_t seen = 0u;
    for (uint32_t s = 0u; s < steps; ++s) for (uint32_t e = 0u; e < n; ++e) {
        const Look l{ from[e] + Vec3{ 0.0f, 1.5f, 0.0f }, way[s] + Vec3{ 0.0f, 1.3f, 0.0f } };
        if (!tc_in_smoke(l.eye, l.head) && collider_.HasLineOfSight(l.eye, l.head)) looks[seen++] = l;
    }
    // The cloud goes where it is in the way of most of them
    uint32_t most = 2u;
    for (uint32_t s = 0u; s < steps; ++s) for (uint32_t e = 0u; e < n; ++e) for (const float ahead : { 0.0f, 3.5f }) {
        const float room = distance(from[e], way[s]);
        const Vec3 at = way[s] + (from[e] - way[s]) * (std::min(ahead, 0.5f * room) / std::max(0.1f, room)) + Vec3{ 0.0f, 0.3f, 0.0f };
        if (distance(at, eye) < 4.0f) continue;
        uint32_t hides = 0u;
        for (uint32_t k = 0u; k < seen; ++k) {
            const Vec3 line = looks[k].head - looks[k].eye;
            hides += distance_sq(looks[k].eye + line * saturate(dot(at - looks[k].eye, line) / std::max(1e-3f, length_sq(line))), at) < kHidden * kHidden;
        }
        if (hides <= most) continue;
        ShotHit h;
        if (tc_ray(eye, at, h, UINT32_MAX, true) && distance(h.pos, at) > 1.5f) continue;
        most = hides;
        at_out = at;
    }
    if (most <= 2u) return false;
    for (const TcSmokeCloud& c : tc_smoke_) if (c.age < 1.2f && distance_sq(c.pos, at_out) < 5.0f * 5.0f) return false; // give it a moment
    for (uint32_t k = 0u; k < bots(); ++k) { // somebody is at it already
        const TcTask& t = tc_[k].task;
        if (k != i && army_.team[k] == army_.team[i] && t.t >= 0.0f && t.id == KitGadgetId::M320Smoke && distance_sq(t.to, at_out) < 5.0f * 5.0f) return false;
    }
    return true;
}

void WarSimulation::Impl::tc_fire_smoke(uint32_t i, const Vec3& at) {
    const TcGadgetSpec& spec = GetTcGadgetSpec(KitGadgetId::M320Smoke);
    const Vec3 eye = tc_feet_of(i) + Vec3{ 0.0f, kTcEyeAt[tc_stance_of(i)] - 0.1f, 0.0f };
    const float t = std::max(0.1f, distance(at, eye) / std::max(20.0f, spec.speed_mps));
    const Vec3 vel = (at - eye) * (1.0f / t) + Vec3{ 0.0f, 0.5f * spec.gravity_mps2 * t, 0.0f };
    const Vec3 dir = normalize(vel, { 0.0f, 0.0f, 1.0f });
    ProjectileSpawnReq pr;
    pr.origin = eye + dir * 0.45f;
    pr.vel = vel;
    pr.color = { 1.0f, 0.62f, 0.2f, 1.0f };
    pr.thickness = 0.09f;
    pr.intensity = 2.0f;
    pr.team = army_.team[i];
    pr.weapon_type = 2u;
    pr.owner_soldier_id = i;
    pr.arm = { TcArmKind::Gadget, static_cast<uint8_t>(KitGadgetId::M320Smoke) };
    pr.report = 1u;
    append_projectile(pr);
    army_.look_yaw[i] = std::atan2(dir.x, dir.z);
    army_.muzzle_timer[i] = 0.12f;
    tc_[i].hushed = false;
}

// Bots hand out crates and bags, mine the ways to what they guard, listen, set up beacons and lay smoke. Before phase 3 only.
void WarSimulation::Impl::tc_plan_gadgets(float dt) {
    const uint32_t n = bots();
    if (tc_nobody_moves()) return;
    const float step = dt * static_cast<float>(kGadgetSlice);
    const auto hurt = [&](uint32_t who) {
        return who == me_ ? player_.hp < 0.70f * player_.max_hp : army_.health[who] < 0.70f * army_.max_health[who];
    };
    const auto dry = [&](uint32_t who) {
        if (who != me_) {
            const int32_t most = tc_guns_[who].MaxReserve();
            return static_cast<int32_t>(tc_[who].reserve) * 5 < most * 2;
        }
        const KitLoadoutSelection sel = SanitizeKitLoadout(player_.kit, player_.loadout.for_kit(player_.kit), tc_team_of(me_));
        const int32_t most = EvalTcShotBallistics(PrimarySpecFor(sel, player_.kit, tc_team_of(me_)), sel).MaxReserve();
        return player_.reserve_ammo[clamp_val(player_.weapon_idx, 0, 4)] * 5 < most * 2;
    };
    const auto one_near = [&](KitGadgetId kind, uint8_t team, const Vec3& at, float reach) {
        for (const TcThing& t : tc_things_) {
            if (t.kind == kind && t.team == team && t.health > 0.0f && std::fabs(t.pos.y - at.y) < 2.0f && distance_sq(t.pos, at) < reach * reach) return true;
        }
        return false;
    };
    const auto hands_full = [&](uint32_t i, float seconds, float next) {
        army_.fire_cooldown[i] = std::max(army_.fire_cooldown[i], seconds);
        tc_[i].gadget_wait = next;
    };
    const auto throw_bag = [&](uint32_t i, KitGadgetId bag, const Vec3& to) {
        const Vec3 feet = tc_feet_of(i);
        const float yaw = flat_distance(feet, to) > 0.5f ? std::atan2(to.x - feet.x, to.z - feet.z) : army_.yaw[i];
        if (!tc_begin_task(i, bag, 0xFFu, to, yaw)) return false;
        tc_[i].gadget_wait = 16.0f;
        return true;
    };

    for (uint32_t i = static_cast<uint32_t>(sim_tick_ % kGadgetSlice); i < n; i += kGadgetSlice) {
        TcSoldier& s = tc_[i];
        s.gadget_wait = std::max(0.0f, s.gadget_wait - step);
        s.client_s = std::max(0.0f, s.client_s - step);
        if (s.client != kTcNobody && (s.client_s <= 0.0f || !tc_is_up(s.client) || !tc_is_up(i))) s.client = kTcNobody;
        if (!tc_is_up(i)) {
            s.errand = UINT32_MAX;
            s.fetches = TcFetch::Nothing;
            s.at_bag = false;
            continue;
        }
        if (s.scene >= 0) continue; // busy with a knife, or with somebody else's
        const BotGear& gear = army_.gear[i];
        const uint8_t team = army_.team[i];
        const Vec3 feet = tc_feet_of(i);
        const bool calm = army_.own_sight_age[i] > 1.5f && s.since_hurt > 1.0f && s.patient == kTcNobody && s.crate < 0;
        if (tc_restocks(i, step, calm)) continue;

        // Crates and bags: for whoever has asked, for themselves, for comrades around them
        for (const KitGadgetId bag : { KitGadgetId::MedkitBag, KitGadgetId::AmmoBox }) {
            if (!carries(gear, bag)) continue;
            if (s.client != kTcNobody) {
                const Vec3 at = tc_feet_of(s.client);
                if (distance_sq(at, feet) < 3.6f * 3.6f && throw_bag(i, bag, at)) {
                    if (s.client == me_ && next_f01(main_rng_) < 0.4f) tc_say(i, TcVoice::Affirmative);
                    s.client = kTcNobody;
                }
                continue;
            }
            if (s.gadget_wait > 0.0f || army_.own_sight_age[i] < 0.6f || s.patient != kTcNobody || s.crate >= 0) continue;
            const auto wants = [&](uint32_t who) { return bag == KitGadgetId::MedkitBag ? hurt(who) : dry(who); };
            uint32_t who = wants(i) ? i : kTcNobody;
            if (who == kTcNobody && calm) {
                float best = 7.0f;
                const auto look_at = [&](uint32_t o) {
                    if (o == i || tc_team_of(o) != team || !tc_is_up(o) || !wants(o)) return;
                    const Vec3 at = tc_feet_of(o);
                    const float d = distance(at, feet);
                    if (d > best || (d == best && o > who) || std::fabs(at.y - feet.y) > 1.2f) return;
                    best = d;
                    who = o;
                };
                look_at(me_);
                const int x0 = grid_.cell_x(feet.x - best), x1 = grid_.cell_x(feet.x + best), z0 = grid_.cell_z(feet.z - best), z1 = grid_.cell_z(feet.z + best);
                for (int cz = z0; cz <= z1; ++cz) for (int cx = x0; cx <= x1; ++cx) {
                    uint32_t o = grid_.cell_head[static_cast<uint32_t>(cz * SpatialGrid::kGridDim + cx)].load(std::memory_order_relaxed);
                    for (; o != SpatialGrid::kInvalidId; o = grid_.next_soldier[o]) look_at(o);
                }
            }
            if (who == kTcNobody || one_near(bag, team, tc_feet_of(who), 5.0f)) continue;
            throw_bag(i, bag, tc_feet_of(who));
        }

        const size_t slot = gear.gadget2 == static_cast<uint8_t>(KitGadgetId::C4Explosive) || gear.gadget2 == static_cast<uint8_t>(KitGadgetId::Claymore) ? 1u : 0u;
        const KitGadgetId charge = static_cast<KitGadgetId>(slot == 1u ? gear.gadget2 : gear.gadget1);

        // C4 lies there until somebody comes along
        if (carries(gear, KitGadgetId::C4Explosive)) {
            for (TcThing& t : tc_things_) {
                if (t.owner != i || t.kind != KitGadgetId::C4Explosive || !t.resting || t.fuse >= 0.0f || t.health <= 0.0f) continue;
                const float own2 = distance_sq(t.pos, feet), reach = GetTcGadgetSpec(KitGadgetId::C4Explosive).blast_radius_m;
                if (own2 < (reach + 0.5f) * (reach + 0.5f) || own2 > 45.0f * 45.0f || tc_closest_enemy(team, t.pos, 2.6f) >= 2.6f || !tc_spares_ours(i, t.pos, reach, main_rng_)) continue;
                t.fuse = 0.1f;
                tc_say(i, TcVoice::Detonating);
                tc_gadget_sound("c4_detonator", tc_feet_of(i) + Vec3{ 0.0f, 1.2f, 0.0f }, KitGadgetId::C4Explosive, 0.9f, i);
                hands_full(i, 0.5f, std::max(s.gadget_wait, 2.0f));
            }
        }

        // A charge on one of the ways to what they guard: they walk over, put it down and go back
        if (s.errand != UINT32_MAX) {
            s.errand_s += step;
            const Vec3 at{ nav_.node_x[s.errand], nav_.node_y[s.errand], nav_.node_z[s.errand] };
            const float dx = at.x - feet.x, dz = at.z - feet.z;
            if (!calm || s.errand_s > 14.0f) {
                s.errand = UINT32_MAX;
                s.gadget_wait = 8.0f;
            } else if (dx * dx + dz * dz < 1.0f && std::fabs(at.y - feet.y) < 1.2f) {
                s.errand = UINT32_MAX;
                army_.wp_count[i] = army_.wp_index[i] = 0u;
                if (s.gadget_left[slot] > 0u && is_charge(charge) && tc_begin_task(i, charge, static_cast<uint8_t>(slot), feet, s.errand_yaw)) {
                    army_.look_yaw[i] = s.errand_yaw;
                    s.gadget_wait = 10.0f + 10.0f * next_f01(main_rng_);
                }
            }
        } else if (is_charge(charge) && charge != KitGadgetId::AtMine && s.gadget_left[slot] > 0u && s.gadget_wait <= 0.0f && calm && s.post >= 0 &&
                   army_.heard_threat_age[i] > 4.0f && tc_things_of(i, charge) < static_cast<uint32_t>(std::max(1, GetTcGadgetSpec(charge).max_placed))) {
            const auto& plans = tc_guards_[UniformOf(team) - 1u];
            const std::vector<Vec3>* ways = static_cast<size_t>(s.post) < plans.size() ? &plans[static_cast<size_t>(s.post)].ways_in : nullptr;
            s.gadget_wait = 3.0f;
            for (uint32_t k = 0u; ways && !ways->empty() && k < 5u; ++k) {
                const Vec3& p = (*ways)[static_cast<size_t>(next_u64(main_rng_) % ways->size())];
                const float d = flat_distance(p, feet);
                if (d < (charge == KitGadgetId::C4Explosive ? 7.0f : 4.0f) || d > 19.0f || std::fabs(p.y - feet.y) > 3.0f) continue;
                if (one_near(KitGadgetId::Claymore, team, p, 5.0f) || one_near(KitGadgetId::C4Explosive, team, p, 5.0f)) continue;
                const uint32_t node = nav_.find_nearest_node_3d(p.x, p.y, p.z, true);
                if (node >= nav_.num_nodes()) continue;
                const uint32_t in = goal_fields_.Next(nav_, s.post, 0u, node);
                if (in >= nav_.num_nodes()) continue;
                s.errand = node;
                s.errand_s = 0.0f;
                s.errand_yaw = std::atan2(nav_.node_x[node] - nav_.node_x[in], nav_.node_z[node] - nav_.node_z[in]); // towards those who come
                army_.wp_count[i] = army_.wp_index[i] = 0u;
                break;
            }
        }

        if (tc_has_smoke(i) && s.gadget_wait <= 0.0f && s.patient == kTcNobody && s.crate < 0 && !tc_thinker_has_gun(i) && // an AI player keeps it until it is asked for
            army_.prone[i] == 0u && (crews_[i >> 2u].smoke || army_.own_sight_age[i] < 12.0f || army_.heard_threat_age[i] < 6.0f || minds_[i].party != 0u) && [&] {
                // With the enemy in their face they shoot. From further away a cloud helps more than another miss.
                if (army_.own_sight_age[i] > 0.8f) return true;
                const uint32_t e = army_.engaged_enemy[i];
                return (e == me_ || e < n) && flat_distance(tc_feet_of(e), feet) > 24.0f;
            }()) {
            s.gadget_wait = minds_[i].party != 0u ? 0.3f : 1.5f;
            Vec3 at;
            if (tc_fog_the_way(i, at) && tc_begin_task(i, KitGadgetId::M320Smoke, 0u, at, std::atan2(at.x - feet.x, at.z - feet.z))) {
                s.gadget_wait = minds_[i].party != 0u ? 1.0f : (IsRushMode(match_config_.mode) ? 3.0f : 9.0f) + 6.0f * next_f01(main_rng_);
            }
        }

        if (carries(gear, KitGadgetId::Mortar)) tc_bot_mortar(i, calm, step);

        // A motion sensor where they stand guard, a beacon close to where the squad is wanted
        for (size_t k = 0u; k < 2u && calm && s.gadget_wait <= 0.0f && s.errand == UINT32_MAX; ++k) {
            const KitGadgetId g = static_cast<KitGadgetId>(k == 0u ? gear.gadget1 : gear.gadget2);
            if (s.gadget_left[k] == 0u || (g != KitGadgetId::TugsSensor && g != KitGadgetId::RadioBeacon)) continue;
            if (tc_things_of(i, g) > 0u && (g != KitGadgetId::RadioBeacon || !tc_left_behind(i))) continue;
            const float speed2 = army_.vel_x[i] * army_.vel_x[i] + army_.vel_z[i] * army_.vel_z[i];
            bool here = speed2 < 0.6f * 0.6f || g == KitGadgetId::RadioBeacon;
            if (g == KitGadgetId::TugsSensor) {
                here = here && s.post >= 0 && !one_near(g, team, feet, 18.0f);
            } else {
                const uint32_t goal = tc_orders(i).goal_nav_node;
                const float d = goal < nav_.num_nodes() ? flat_distance(feet, { nav_.node_x[goal], 0.0f, nav_.node_z[goal] }) : 0.0f;
                const bool storms = IsRushMode(match_config_.mode) && team == 1u; // they come back from far away, so it is the first thing they do
                here = here && !IsDeathmatchMode(match_config_.mode) && d > 12.0f && d < (storms ? 80.0f : 60.0f) && match_.time_s > (storms ? 5.0f : 20.0f) &&
                       !one_near(g, team, feet, 12.0f) &&
                       tc_closest_enemy(team, feet, 25.0f) >= 25.0f;
                if (const TcParty* const p = tc_party_of(i)) { // well on their way around: from here the others get there in no time
                    const float left = tc_way_round_left(i);
                    here = left > 25.0f && left < 0.62f * p->way && !one_near(g, team, feet, 30.0f) && tc_closest_enemy(team, feet, 14.0f) >= 14.0f;
                }
            }
            ShotHit ground;
            if (!here || !tc_ground_ahead(feet, 1.5f, army_.yaw[i], g == KitGadgetId::TugsSensor ? 0.9f : 0.5f, ground)) continue;
            if (tc_begin_task(i, g, static_cast<uint8_t>(k), ground.pos, army_.yaw[i])) s.gadget_wait = 12.0f;
        }
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// The picture
// ---------------------------------------------------------------------------------------------------------------------

// ---------------------------------------------------------------------------------------------------------------------
// Guided launchers
// ---------------------------------------------------------------------------------------------------------------------

// What `s` would lock on to from there: TcThing::id or the number of a vehicle, 0 = nothing. `still`: what it is `on` is in the sight.
// TC's small emplacements all have a radar signature, a sensor on the floor as much as a mortar.
uint32_t WarSimulation::Impl::tc_in_the_sight(const TcSeekerSpec& s, const Vec3& eye, const Vec3& dir, uint8_t team, uint32_t steered, uint32_t on, bool& still) const {
    uint32_t best = 0u;
    if (s.by == TcSeekerSpec::By::Nothing) return best;
    float least = 1e30f;
    for (const TcThing& t : tc_things_) {
        if (t.team == team || t.health <= 0.0f || (!s.takes_empty && t.id != steered)) continue;
        const TcGadgetSpec& o = GetTcGadgetSpec(t.kind);
        const bool small_vehicle = o.heat != 0.0f || o.radar != 0.0f;
        const float gives = s.by == TcSeekerSpec::By::Heat ? o.heat : s.by == TcSeekerSpec::By::Radar ? o.radar
                          : s.by == TcSeekerSpec::By::Laser ? (t.painted > 0.0f ? 1.0f : 0.0f) : (small_vehicle ? 1.0f : 0.0f);
        if (gives <= s.least) continue;
        const Vec3 at = t.pos + t.normal * thing_box(t.kind).mid.y, to = at - eye;
        const float d = length(to), aside = rad_to_deg(std::acos(clamp_val(dot(to, dir) / std::max(0.01f, d), -1.0f, 1.0f)));
        if (d > s.range_m || aside > s.cone_deg || (s.needs_sight && !can_see(eye, at))) continue;
        still = still || t.id == on;
        const float bad = s.aside_counts * aside / std::max(0.1f, s.cone_deg) + s.away_counts * d / std::max(1.0f, s.range_m);
        if (bad >= least) continue;
        least = bad;
        best = t.id;
    }
    if (!wheels_.empty()) if (const uint32_t w = tc_seek_wheel(s, eye, dir, team, kNoWheel, on, still, least); w != 0u) best = w;
    return best;
}

// A laser is on it. Whoever marks something new gets TC's TARGET DESIGNATED for it.
void WarSimulation::Impl::tc_paint(uint32_t what, uint32_t by) {
    TcWheel* const w = IsWheelNo(what) ? &wheels_[what & 0xFFFFu] : nullptr;
    TcThing* const t = w ? nullptr : tc_thing(what);
    if (!w && !t) return;
    float& left = w ? w->painted : t->painted;
    if (left <= 0.0f) {
        TcTurn turn(*this, by);
        tc_score(by, TcScore::LaserTarget);
        if (by == me_) tc_count(TcStat::Tagged, t ? TcAwards::At(rules_->awards.placed, static_cast<size_t>(t->kind)) : tc_wheel_category(w->no));
    }
    left = GetTcGadgetSpec(KitGadgetId::Soflam).paints_s;
    (w ? w->painted_by : t->painted_by) = by;
}

// Nobody looks through this designator: it goes on marking what is in front of it (TC's hint MP48).
void WarSimulation::Impl::tc_paint_alone(TcThing& t, const TcGadgetSpec& spec, float dt) {
    const TcSeat* const s = seat_of(t.owner);
    if (s != nullptr && s->remote_.thing == t.id) {
        t.looks_s = 0.0f;
        return;
    }
    bool still = false;
    const Vec3 eye = StandingOn(t.pos, t.normal, t.look_yaw, t.kind).transform_point(remote_eye(t.kind).at);
    const uint32_t best = tc_in_the_sight(spec.seeker[0], eye, looking(t.look_yaw, t.look_pitch), t.team, t.id, t.looks_on, still);
    if (!still) t.looks_on = best, t.looks_s = 0.0f;
    else if ((t.looks_s += dt) >= spec.seeker[0].lock_s) tc_paint(t.looks_on, t.owner);
}

// Somebody hits what a comrade has marked: a share of the harm is theirs as well, TC's DESIGNATED TARGET HIT.
void WarSimulation::Impl::tc_thank_the_laser(uint32_t who, uint32_t by, float share, int32_t what) {
    if (who == kTcNobody || who == by || by == kTcNobody || tc_team_of(who) != tc_team_of(by)) return;
    TcTurn turn(*this, who);
    tc_score(who, TcScore::LaserTargetHit, static_cast<int32_t>(std::lround(share * rules_->scoring[TcScore::LaserTargetHit].per_value)));
    if (who == me_) tc_count(TcStat::TaggedHit, what);
}

// The sight of a Javelin or a Stinger, or the laser designator's camera, looks for something of the enemy to lock on to.
void WarSimulation::Impl::tc_seek(float dt) {
    TcPlayerState& b = player_.tc;
    const bool marks = remote_.kind == KitGadgetId::Soflam;
    const KitGadgetId id = marks ? KitGadgetId::Soflam : (b.in_hand == KitGadgetId::Soflam ? KitGadgetId::None : b.in_hand);
    const TcGadgetSpec& g = GetTcGadgetSpec(id, tc_team_of(me_));
    const bool looks = tc_is_up(me_) && (marks || (remote_.kind == KitGadgetId::None && player_.ads_active && player_.ads_blend > 0.9f));
    if (id == KitGadgetId::None || g.seeker[0].by == TcSeekerSpec::By::Nothing || !tc_is_up(me_)) {
        lock_ = TcLock{};
        b.lock01 = 0.0f;
        return;
    }

    Vec3 eye{}, dir{};
    tc_looks_from(eye, dir);
    const uint8_t team = tc_team_of(me_);
    uint32_t best = 0u;
    uint8_t found_by = 0u;
    bool still = false; // what it is on is in the sight
    for (uint8_t k = 0u; k < 2u && looks && best == 0u; ++k) {
        best = tc_in_the_sight(g.seeker[k], eye, dir, team, remote_.thing, lock_.thing, still);
        if (best != 0u) found_by = k;
    }
    const TcSeekerSpec& on = g.seeker[lock_.seeker];
    lock_.lost = still ? 0.0f : lock_.lost + dt;
    lock_.other = best != 0u && best != lock_.thing ? lock_.other + dt : 0.0f;
    if (lock_.thing != 0u && (lock_.lost > on.keep_s || lock_.other > on.other_s || (!IsWheelNo(lock_.thing) && !tc_thing(lock_.thing)))) lock_.thing = 0u;
    if (lock_.thing == 0u) lock_ = TcLock{ best, found_by };
    else if (still) lock_.on_it += dt;
    b.lock01 = lock_.thing != 0u ? saturate(lock_.on_it / std::max(0.05f, g.seeker[lock_.seeker].lock_s)) : 0.0f;
    if (const TcThing* t = tc_thing(lock_.thing)) b.lock_at = t->pos + t->normal * thing_box(t->kind).mid.y;
    b.lock_by_laser = g.seeker[lock_.seeker].by == TcSeekerSpec::By::Laser;
    if (IsWheelNo(lock_.thing)) {
        TcWheel& w = wheels_[lock_.thing & 0xFFFFu];
        b.lock_at = w.box.at;
        if (!marks) w.locked = std::max(w.locked, 0.3f);
        else if (b.lock01 >= 1.0f) tc_paint(lock_.thing, me_);
        return;
    }
    if (marks && b.lock01 >= 1.0f) tc_paint(lock_.thing, me_);
}

// A guided missile, on a worker: it makes for a point ahead and above until it is guided, then for its target.
void WarSimulation::Impl::tc_follow(ActiveProjectile& p, float dt) const {
    if (IsWheelNo(p.tc.target)) {
        tc_follow_wheel(p, dt);
        return;
    }
    const TcGadgetSpec& g = GetTcGadgetSpec(static_cast<KitGadgetId>(p.tc.arm.id), p.team);
    const TcEngineSpec& e = g.engine[p.tc.seeker];
    float v = std::max(1.0f, length(p.vel));
    const Vec3 dir = p.vel / v, up{ 0.0f, 1.0f, 0.0f };
    if (p.age >= e.starts_s) v = std::min(std::max(v, g.speed_mps), v + e.push_mps2 * dt);
    Vec3 to = dir;
    const float turn = std::max(1.0f, deg_to_rad(e.turn_deg_s)); // rad/s
    if (p.age < e.steers_s) {
        to = p.launch_origin + p.tc.aim * e.first_ahead_m + up * e.first_up_m - p.pos;
    } else {
        for (const TcThing& t : tc_things_) {
            if (t.id != p.tc.target || t.health <= 0.0f) continue;
            to = t.pos + t.normal * thing_box(t.kind).mid.y - p.pos;
            if (length_sq(to) < e.near_m * e.near_m) p.max_life = std::min(p.max_life, p.age + e.near_s);
            const Vec3 flat{ to.x, 0.0f, to.z };
            const float away = length(flat);
            if (away > e.short_m + v / turn) to = to - flat * (e.short_m / away) + up * e.over_m;
        }
    }
    const Vec3 want = normalize(to, dir);
    const float off = std::acos(clamp_val(dot(dir, want), -1.0f, 1.0f)), most = turn * dt;
    p.vel = (off <= most ? want : normalize(dir * std::sin(off - most) + want * std::sin(most), dir)) * v;
}

// Shells have no number of their own, but no two start from the same spot.
uint32_t WarSimulation::Impl::tc_flight_id(const ActiveProjectile& p) {
    uint32_t bits[3];
    std::memcpy(bits, &p.launch_origin, sizeof(bits));
    return (bits[0] * 0x9E3779B1u) ^ (bits[1] * 0x85EBCA77u) ^ (bits[2] * 0xC2B2AE3Du) ^ p.owner_soldier_id;
}

// Of the crossbow: TC shows the bolt itself, it neither glows nor smokes
bool WarSimulation::Impl::tc_is_bolt(const ActiveProjectile& p) {
    if (p.tc.arm.kind != TcArmKind::Gadget) return false;
    const KitGadgetId by = static_cast<KitGadgetId>(p.tc.arm.id);
    return by == KitGadgetId::Crossbow || by == KitGadgetId::CrossbowScoped;
}

// A missile is thrown out of its tube and lights its engine a moment later
bool WarSimulation::Impl::tc_engine_burns(const ActiveProjectile& p) {
    if (p.tc.arm.kind != TcArmKind::Gadget) return true;
    const TcGadgetSpec& g = GetTcGadgetSpec(static_cast<KitGadgetId>(p.tc.arm.id), p.team);
    return p.age >= g.engine[p.tc.seeker].starts_s;
}

void WarSimulation::Impl::tc_draw_things(RenderFrameData& f) const {
    f.things.clear();
    f.deployed_gadgets.clear();
    std::array<uint32_t, 4> squad{};
    const uint32_t mates = tc_members(tc_squad_of(me_), squad);
    std::stable_partition(squad.begin(), squad.begin() + mates, [this](uint32_t who) { return who == me_; }); // as tc_fill_squad lists them
    for (const TcThing& t : tc_things_) {
        if (t.health <= 0.0f && t.smoulders < 0.0f) continue;
        const TcGadgetSpec& spec = GetTcGadgetSpec(t.kind);
        // Nobody sees the thing they look out of; the mortar in front of them comes with their hands
        const bool inside = t.id == remote_.thing && player_.tc.watch == TcPlayerState::Watch::Remote && (is_steered(remote_.kind) || (held_view_ && held_view_->post));
        const uint8_t looks = t.fake ? static_cast<uint8_t>(3u - t.team) : t.team;
        if (!inside) f.things.push_back({ t.id, static_cast<uint8_t>(t.kind), looks, StandingOn(t.pos, t.normal, tc_turned_to(t), t.kind) });
        DeployedGadgetRenderInstance g;
        g.pos = t.pos;
        g.yaw = t.yaw;
        g.normal = t.normal;
        g.pulse_phase = std::fmod(t.still, 2.0f) * 0.5f;
        g.gadget_id = static_cast<decltype(g.gadget_id)>(t.kind);
        g.team = static_cast<decltype(g.team)>(tc_team_of(me_) == t.team ? t.team : looks); // only the spy's own side knows better
        g.health_frac = saturate(t.health / std::max(1.0f, spec.health));
        g.flags = (t.resting && t.still >= spec.arm_s ? 1u : 0u) | (t.owner == me_ ? 4u : 0u) | (t.spotted > 0.0f ? 8u : 0u);
        if (tc_team_of(me_) == t.team && t.owner != kTcNobody) {
            const uint32_t place = static_cast<uint32_t>(std::find(squad.begin(), squad.begin() + mates, t.owner) - squad.begin());
            if (place < mates) g.flags |= (place + 1u) << 5u;
            if (t.owner == me_ ? mates > 1u : tc_leads(t.owner)) g.flags |= 16u;
        }
        f.deployed_gadgets.push_back(g);
    }
    for (size_t k = 0u; k < grenades_.size(); ++k) {
        const ActiveGrenade& g = grenades_[k];
        if (!g.alive) continue;
        f.things.push_back({ 0x40000000u | (g.serial & 0x1FFFFFFFu), static_cast<uint8_t>(g.kind), static_cast<uint8_t>(g.team), TumblingAt(g.pos) });
    }
    for (const ActiveProjectile& p : projectiles_) {
        if (!p.alive || p.tc.arm.kind != TcArmKind::Gadget || !p.tc.shell) continue;
        f.things.push_back({ 0x20000000u | (tc_flight_id(p) & 0x1FFFFFFFu), p.tc.arm.id, static_cast<uint8_t>(p.team), FlyingAlong(p.pos, p.vel) });
    }
}

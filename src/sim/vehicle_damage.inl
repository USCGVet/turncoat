// How vehicles take damage, limp, burn, lose parts and break up. The rules are Turncoat's; the numbers are in
// core/vehicle_damage.h and come from the player's own TC files where TC has the vehicle. Part of war_simulation.cpp.

namespace {

VehicleBuild build_of(VehicleKind k) {
    switch (k) {
        case VehicleKind::Tank: return VehicleBuild::Tank;
        case VehicleKind::MobileAA: return VehicleBuild::Armored;
        case VehicleKind::Boat: return VehicleBuild::Boat;
        case VehicleKind::Heli:
        case VehicleKind::BlackHawk:
        case VehicleKind::StealthHeli: return VehicleBuild::Heli;
        case VehicleKind::Jet:
        case VehicleKind::A10Warthog: return VehicleBuild::Jet;
        default: return VehicleBuild::Light;
    }
}

} // namespace

const VehicleDamageDef& WarSimulation::Impl::damage_of(const VehicleEntity& v) const {
    if (const VehicleDamageDef* d = wrecks_.Find(v.damage_id)) return *d;
    static const std::array<VehicleDamageDef, 6> usual = [] {
        std::array<VehicleDamageDef, 6> all;
        for (size_t i = 0; i < all.size(); ++i) all[i] = DefaultVehicleDamage(static_cast<VehicleBuild>(i));
        return all;
    }();
    return usual[static_cast<size_t>(build_of(v.kind))];
}

VehicleWrecks::Start WarSimulation::Impl::wreck_start(const VehicleEntity& v) {
    VehicleWrecks::Start s;
    s.damage = v.damage_id;
    s.vehicle = v.id;
    s.body = v.compute_transform();
    s.vel = v.vel;
    s.spin = s.body.transform_dir(v.fall_spin);
    s.seed = next_u64(main_rng_);
    s.lost = v.lost_parts;
    return s;
}

// A door, a wheel, a side skirt or the tip of a wing has some health of its own and is gone once that is used up.
// A shot struck at `at` on its way along `way`, or something with that radius blew up at `at`.
void WarSimulation::Impl::wear_vehicle(VehicleEntity& v, const Vec3& at, const Vec3& way, float damage, float radius) {
    v.last_hit = damage / std::max(v.max_hp, 1.0f);
    const VehicleDamageDef* d = wrecks_.Find(v.damage_id);
    if (!d || d->parts.empty() || damage <= 0.0f || v.is_wreck) return;
    if (v.part_wear.size() != d->parts.size()) v.part_wear.assign(d->parts.size(), 0.0f);
    const float worth = damage * d->max_health / std::max(v.max_hp, 1.0f);
    const Mat4 body = v.compute_transform(), back = body.inverse();
    const Vec3 p = back.transform_point(at), u = normalize(back.transform_dir(way), { 0.0f, 0.0f, 1.0f });
    size_t struck = d->parts.size();
    float soonest = 1e30f;
    for (size_t k = 0; k < d->parts.size(); ++k) {
        if ((v.lost_parts >> k) & 1ull) continue;
        const VehicleLosePart& part = d->parts[k];
        const Vec3 to = part.at - p;
        if (radius > 0.0f) {
            const float away = std::max(0.0f, length(to) - part.reach);
            if (away < radius) v.part_wear[k] += worth * (1.0f - away / radius);
        } else {
            const float along = dot(to, u);
            if (along < soonest && length(to - u * along) < part.reach) { soonest = along; struck = k; }
        }
    }
    if (struck < d->parts.size()) v.part_wear[struck] += worth;
    for (size_t k = 0; k < d->parts.size(); ++k) {
        const VehicleLosePart& part = d->parts[k];
        if (((v.lost_parts >> k) & 1ull) || v.part_wear[k] < part.health) continue;
        const Vec3 where = body.transform_point(part.at);
        if (part.piece >= 0) wrecks_.Drop(wreck_start(v), part.piece);
        v.lost_parts |= 1ull << k;
        v.lost_pylons |= part.pylons;
        const Vec3 out = normalize(where - (v.pos + Vec3{ 0.0f, 0.8f, 0.0f }), { 0.0f, 1.0f, 0.0f });
        spawn_debris_burst(where, normalize(out + Vec3{ 0.0f, 0.6f, 0.0f }), 5u, 2.5f, 7.0f, 1u, 0.45f);
    }
}

// Mends itself while it is still in shape, burns down by itself once it is disabled
void WarSimulation::Impl::update_vehicle_health(float dt) {
    for (uint32_t vi = 0; vi < static_cast<uint32_t>(vehicles_.size()); ++vi) {
        VehicleEntity& v = vehicles_[vi];
        if (v.is_wreck) {
            if (!v.broke_up && wrecks_.Find(v.damage_id)) { // placed as a wreck: its pieces have come to rest long ago
                VehicleWrecks::Start s = wreck_start(v);
                s.calm = true;
                v.broke_up = wrecks_.BreakUp(s);
            }
            continue;
        }
        if (v.dying_s > 0.0f) {
            fall_burning(vi, dt);
            continue;
        }
        const VehicleDamageDef& d = damage_of(v);
        const float unit = v.max_hp / d.max_health; // our health points for one of TC's
        v.unhurt_s = v.hp < v.seen_hp - 0.01f ? 0.0f : v.unhurt_s + dt;
        if (v.hp > 0.0f) {
            v.disabled = v.hp <= d.disabled_at * unit;
            const bool being_repaired = v.player_occupied && player_.airfield_resupply_active;
            if (!v.disabled) {
                if (v.hp < v.max_hp && v.unhurt_s > d.regen_delay_s && !sprint30_audit_active_) v.hp = std::min(v.max_hp, v.hp + d.regen_per_s * unit * dt);
            } else if (v.unhurt_s > d.decay_delay_s && !being_repaired && !sprint30_audit_active_) {
                v.hp = std::max(0.0f, v.hp - d.decay_per_s * unit * dt);
                if (v.hp <= 0.0f) v.last_hit = 0.0f;
            }
        }
        if (v.hp <= 0.0f) destroy_vehicle(vi, v.hurt_by_player);
        v.seen_hp = v.hp;
        v.last_hit = 0.0f;
    }
}

// An aircraft without any health left falls out of the sky and then blows up
void WarSimulation::Impl::fall_burning(uint32_t vi, float dt) {
    VehicleEntity& v = vehicles_[vi];
    bool struck = false;
    const Vec3 before = v.pos;
    if (!v.grounded) {
        if (is_fixed_wing_kind(v.kind)) {
            // Rolls over, and the nose follows the way it falls
            v.fall_spin.z = clamp_val(v.fall_spin.z * (1.0f + 0.9f * dt), -3.2f, 3.2f);
            const auto turn = [&](const Vec3& axis, float a) {
                const Quat q = Quat::from_axis_angle(axis, a);
                v.basis_right = rag::rotate(q, v.basis_right);
                v.basis_up = rag::rotate(q, v.basis_up);
                v.basis_fwd = rag::rotate(q, v.basis_fwd);
            };
            turn(v.basis_fwd, v.fall_spin.z * dt);
            const Vec3 path = normalize(v.vel, v.basis_fwd), axis = cross(v.basis_fwd, path);
            if (length_sq(axis) > 1e-6f) turn(normalize(axis), std::asin(std::min(1.0f, length(axis))) * saturate(1.4f * dt));
            v.vel += (v.basis_fwd * 6.0f + Vec3{ 0.0f, -11.0f, 0.0f }) * dt;
        } else {
            // Without its tail rotor the hull spins against the main rotor, faster and faster
            v.use_basis = false;
            v.fall_spin.y = clamp_val(v.fall_spin.y * (1.0f + 1.1f * dt), -5.0f, 5.0f);
            v.yaw = wrap_angle(v.yaw + v.fall_spin.y * dt);
            v.pitch = lerp(v.pitch, -0.32f, saturate(0.7f * dt));
            v.roll = lerp(v.roll, v.fall_spin.y > 0.0f ? 0.42f : -0.42f, saturate(0.8f * dt));
            v.vel.y -= 7.5f * dt;
            v.vel.x *= std::exp(-0.25f * dt);
            v.vel.z *= std::exp(-0.25f * dt);
            v.rotor_rpm = std::max(6.0f, v.rotor_rpm - 5.0f * dt);
        }
        v.pos += v.vel * dt;
        v.airspeed = length(v.vel);
        const float floor = !collider_.WalkableEmpty() ? collider_.SampleSupportHeight(terrain_, v.pos.x, v.pos.z, before.y, 1.0f)
                                                       : (terrain_.valid() ? sample_terrain_exact(terrain_, v.pos.x, v.pos.z) : 0.0f);
        const float low = std::max(floor, terrain_.valid() ? terrain_.water_height : floor) + v.ground_offset_y;
        float t = 0.0f;
        Vec3 n{};
        struck = v.pos.y <= low || (!collider_.Empty() && collider_.RaycastSegment(before, v.pos, t, n));
        if (struck) v.pos.y = std::max(v.pos.y, low);
    } else {
        v.vel = {};
        v.turbo_active = false;
        // Whoever has some sense gets out
        for (uint8_t k = 0; k < v.crew_count && k < 8u; ++k) {
            const uint32_t s = v.soldier_indices[k];
            if (s >= army_.active_count || !army_.alive[s] || !army_.in_vehicle_cabin[s] || v.dying_s > 3.2f - static_cast<float>(k)) continue;
            const Vec3 side{ std::cos(v.yaw), 0.0f, -std::sin(v.yaw) };
            Vec3 at = v.pos + side * ((k & 1u) ? -(v.collision_radius + 1.2f) : v.collision_radius + 1.2f);
            collider_.ResolveCircleXZ(at, 0.35f, 1.7f);
            at.y = terrain_.valid() ? collider_.SampleSupportHeight(terrain_, at.x, at.z, v.pos.y, 1.6f) : v.pos.y;
            if (terrain_.valid() && at.y < terrain_.water_height - 0.8f) continue;
            v.soldier_indices[k] = SpatialGrid::kInvalidId;
            army_.in_vehicle_cabin[s] = 0u;
            army_.pos_x[s] = at.x;
            army_.pos_y[s] = at.y;
            army_.pos_z[s] = at.z;
            army_.vel_x[s] = army_.vel_z[s] = 0.0f;
        }
    }
    v.dying_s -= dt;
    if (v.dying_s <= 0.0f || struck) {
        v.dying_s = 0.0f;
        v.burnt_out = true;
        destroy_vehicle(vi, v.dying_for_player);
    }
}

void WarSimulation::Impl::update_wrecks(float dt) {
    if (wrecks_.pieces().empty()) return;
    movers_.clear();
    mover_of_.clear();
    for (uint32_t vi = 0; vi < static_cast<uint32_t>(vehicles_.size()); ++vi) {
        const VehicleEntity& v = vehicles_[vi];
        if (v.is_wreck || (is_aircraft_kind(v.kind) && !v.grounded) || length_sq(v.vel) < 0.04f) continue;
        VehicleWrecks::Mover m;
        m.box = vehicle_box(v);
        m.vel = v.vel;
        const VehicleBuild b = build_of(v.kind);
        m.mass = b == VehicleBuild::Tank ? 30000.0f : b == VehicleBuild::Armored ? 14000.0f : 3000.0f;
        movers_.push_back(m);
        mover_of_.push_back(vi);
    }
    wrecks_.Step(dt, terrain_, &collider_, movers_);
    for (size_t i = 0; i < movers_.size(); ++i) {
        VehicleEntity& v = vehicles_[mover_of_[i]];
        v.vel.x += movers_[i].slowed.x;
        v.vel.z += movers_[i].slowed.z;
        v.pos.x += movers_[i].slowed.x * dt;
        v.pos.z += movers_[i].slowed.z * dt;
    }
    const Vec3 eye = player_.free_cam ? player_.freecam_pos : player_.pos;
    for (const VehicleWrecks::Piece& p : wrecks_.pieces()) {
        if (p.hit > 4.0f && !p.def->debris && distance_sq(p.pos, eye) < 90.0f * 90.0f) { // comes down hard
            AudioEvent e;
            e.type = SoundEventType::CustomSound;
            e.sound_name = "veh_armor_hit";
            e.pos = p.hit_at;
            e.volume = clamp_val(p.hit / 14.0f, 0.3f, 1.0f);
            e.pitch = clamp_val(1.05f - p.def->mass * 0.00005f, 0.75f, 1.05f);
            e.max_dist = 160.0f;
            frame_audio_.push_back(std::move(e));
            spawn_debris_burst(p.hit_at, { 0.0f, 1.0f, 0.0f }, 3u, 1.5f, 5.0f, 1u, 0.35f);
        }
    }
    for (VehicleEntity& v : vehicles_) {
        if (!v.broke_up) continue;
        if (const VehicleWrecks::Piece* p = wrecks_.Main(v.id)) v.pos = p->pos;
        v.vel = {};
    }
}

namespace {

// How a fire of TC's looks in our own particles: how large, how much flame, how much smoke
struct Blaze { float size = 0.0f, flame = 0.0f, smoke = 0.0f; };
Blaze blaze_of(const std::string& effect) {
    const auto has = [&](const char* w) { return effect.find(w) != std::string::npos; };
    Blaze b;
    b.size = has("_l") ? 1.5f : has("_m") ? 1.0f : has("_s") ? 0.6f : 1.0f;
    if (has("smoke")) b.smoke = 1.0f;
    else if (has("fire") || has("burn")) { b.flame = 1.0f; b.smoke = 0.55f; }
    else if (has("wrecks")) { b.flame = 0.6f; b.smoke = 0.8f; }
    return b;
}

} // namespace

// Robots, small helicopters and laser designators that have had enough: TC's CriticallyDamagedEffect
static void list_smouldering(RenderFrameData& frame) {
    uint64_t n = 0u;
    for (const DeployedGadgetRenderInstance& g : frame.deployed_gadgets) {
        if (g.health_frac > 0.0f || GetTcGadgetSpec(static_cast<KitGadgetId>(g.gadget_id)).smoulders_s <= 0.0f) continue;
        frame.burning.push_back({ 0x7D00000000000000ull | n++, TcName("fx/vehicles/damagestates/dmgsmoke/fx_dmgsmoke_s_critical"), Mat4::translation(g.pos) });
    }
}

// What burns and smokes on the vehicles and their pieces right now, for TC's own effects (render/tc_effects.h)
void WarSimulation::Impl::list_fires(RenderFrameData& frame) const {
    frame.burning.clear();
    destruction_.ListFires(frame.burning, frame.time_sec);
    list_smouldering(frame);
    if (!tc_fire_) return;
    for (const VehicleRenderState& v : frame.vehicles) {
        const float left = v.hp / std::max(v.max_hp, 1.0f);
        if (v.is_wreck || left >= kVehicleHighAt) continue;
        const VehicleDamageDef* d = nullptr;
        for (const VehicleEntity& mine : vehicles_) if (mine.body_mesh_id == v.body_mesh_id) { d = wrecks_.Find(mine.damage_id); break; }
        if (!d) continue;
        const bool on[3] = { true, left <= d->disabled_at / d->max_health, left <= kVehicleCriticalAt };
        const uint64_t id = static_cast<uint64_t>(static_cast<uint32_t>(v.vehicle_id)) << 16u;
        for (size_t s = 0; s < 3u; ++s) {
            for (size_t k = 0; on[s] && k < d->stage[s].size(); ++k) {
                frame.burning.push_back({ id | s << 8u | k, d->stage[s][k].fx, d->stage[s][k].at * v.transform });
            }
        }
        if (v.hp <= 0.0f && !d->dying_effect.empty()) {
            frame.burning.push_back({ id | 3u << 8u, TcName(d->dying_effect), Mat4::translation(d->dying_at) * v.transform });
        }
    }
    wrecks_.ListFires(frame.burning);
}

// Fire and smoke of the pieces that lie around, where TC's own effects cannot be had
void WarSimulation::Impl::update_wreck_fires(float dt) {
    wreck_fire_s_ += dt;
    if (wreck_fire_s_ < 0.07f) return;
    wreck_fire_s_ = 0.0f;
    const Vec3 eye = player_.free_cam ? player_.freecam_pos : player_.pos;
    for (const VehicleWrecks::Piece& p : wrecks_.pieces()) {
        if (p.wet > 0.6f || p.age > p.def->life_s) continue;
        const float d2 = distance_sq(p.pos, eye);
        if (d2 > 600.0f * 600.0f || particles_.size() > kMaxParticles - 1500u) continue;
        const float strong = clamp_val(1.3f - p.age / std::max(p.def->life_s, 1.0f), 0.25f, 1.0f); // it burns down
        const Mat4 world = p.world();
        for (const VehicleFire& f : p.def->fires) {
            if (!(f.when & p.dice)) continue;
            const Blaze b = blaze_of(f.effect);
            const Vec3 at = (f.at * world).translation_part();
            if (b.flame > 0.0f && next_f01(damage_vfx_rng_) < strong) {
                ParticleSpawnReq q;
                q.pos = at + Vec3{ rand_signed(damage_vfx_rng_) * 0.45f * b.size, 0.1f, rand_signed(damage_vfx_rng_) * 0.45f * b.size };
                q.vel = p.vel * 0.3f + Vec3{ rand_signed(damage_vfx_rng_) * 0.5f, 1.8f + next_f01(damage_vfx_rng_) * 1.8f, rand_signed(damage_vfx_rng_) * 0.5f } * std::sqrt(b.size);
                q.color = { 1.0f, 0.42f + next_f01(damage_vfx_rng_) * 0.16f, 0.07f, 0.95f };
                q.size = (0.45f + next_f01(damage_vfx_rng_) * 0.45f) * b.size * (0.6f + 0.4f * strong);
                q.growth = 0.8f * b.size;
                q.life = 0.35f + next_f01(damage_vfx_rng_) * 0.30f;
                q.type = ParticleType::ExplosionFire;
                q.emissive = 5.0f;
                q.drag = 1.4f;
                q.gravity = -2.0f;
                append_particle(q);
            }
            if (b.smoke > 0.0f && next_f01(damage_vfx_rng_) < 0.45f * b.smoke) {
                ParticleSpawnReq q;
                q.pos = at + Vec3{ rand_signed(damage_vfx_rng_) * 0.4f * b.size, 0.7f * b.size, rand_signed(damage_vfx_rng_) * 0.4f * b.size };
                q.vel = Vec3{ 0.5f + rand_signed(damage_vfx_rng_) * 0.5f, 2.6f + next_f01(damage_vfx_rng_) * 1.6f, 0.25f + rand_signed(damage_vfx_rng_) * 0.5f };
                const float grey = 0.05f + 0.05f * next_f01(damage_vfx_rng_);
                q.color = { grey, grey, grey * 1.05f, 0.55f + 0.30f * strong };
                q.size = (0.7f + next_f01(damage_vfx_rng_) * 0.5f) * b.size;
                q.growth = 1.5f * b.size;
                q.life = 3.0f + next_f01(damage_vfx_rng_) * 2.0f;
                q.type = ParticleType::Smoke;
                q.emissive = 0.0f;
                q.drag = 0.7f;
                q.gravity = -0.7f;
                append_particle(q);
            }
        }
    }
}

// A server says what kind of vehicle it is, and the player's own files have the name for it
void WarSimulation::Impl::name_wheel(RenderFrameData& frame, VehicleRenderState& v) const {
    v.name = tc_wheel_name(static_cast<uint8_t>(v.tc_no));
    for (WorldIffMarker& m : frame.world_markers) {
        if (m.is_vehicle && m.world_pos.x == v.pos.x && m.world_pos.z == v.pos.z) std::snprintf(m.tag, sizeof(m.tag), "%s", v.name.c_str());
    }
}

// A machine that only shows what a server sends (or a frame that is put together by hand) breaks the wrecks up by itself
void WarSimulation::Impl::follow_wrecks(RenderFrameData& frame, float dt) {
    if (!tc_rules_) {
        frame.loose_meshes.clear();
        frame.fx_events.clear();
    }
    std::vector<int32_t> known;
    known.swap(followed_wrecks_);
    for (VehicleRenderState& v : frame.vehicles) {
        if (v.tc_no >= 0 && !v.absent) name_wheel(frame, v);
        if (!v.is_wreck || v.absent) continue;
        const bool old = std::find(known.begin(), known.end(), v.vehicle_id) != known.end();
        if (!old) {
            VehicleWrecks::Start s;
            for (const VehicleEntity& mine : vehicles_) if (mine.body_mesh_id == v.body_mesh_id) s.damage = mine.damage_id;
            s.vehicle = v.vehicle_id;
            s.body = v.transform;
            s.vel = normalize(v.transform.forward_axis()) * v.speed;
            s.seed = 0x9E3779B97F4A7C15ull * static_cast<uint64_t>(v.vehicle_id + 1) ^ static_cast<uint64_t>(frame.time_sec * 1000.0f);
            if (!wrecks_.BreakUp(s)) continue;
            const VehicleDamageDef* d = wrecks_.Find(s.damage);
            if (tc_fire_ && d && !d->explosion.empty()) frame.fx_events.push_back({ TcName(d->explosion), v.pos + kBlastAt });
        }
        followed_wrecks_.push_back(v.vehicle_id);
        v.broke_up = true;
    }
    if (!wrecks_.pieces().empty()) {
        movers_.clear();
        wrecks_.Step(std::min(dt, 0.1f), terrain_, &collider_, movers_);
        wrecks_.Append(frame.loose_meshes);
    }
    list_fires(frame);
    if (frame.burning.empty()) return;
    // The server does not know about these effects and sends the plain fire and smoke of the same vehicles as well
    std::erase_if(frame.particles, [&](const ParticleInstance& p) {
        const auto type = static_cast<ParticleType>(p.type);
        if (type != ParticleType::Smoke && type != ParticleType::ExplosionFire) return false;
        for (const BurningFx& b : frame.burning) {
            const Vec3 to = p.pos - b.at.translation_part();
            if (to.y > -2.0f && to.y < 16.0f && to.x * to.x + to.z * to.z < 25.0f + to.y * std::fabs(to.y)) return true;
        }
        return false;
    });
}

bool WarSimulation::Impl::put_up_vehicle_yard(const std::string& given, const LoadedLevel& level) {
    const size_t colon = given.find(':');
    const std::string asked = given.substr(0, colon), wanted = asked.substr(0, asked.find_first_of("+-"));
    const float turned = asked.find('-') != std::string::npos ? kPi : 0.0f;
    for (uint32_t i = 0u; i < static_cast<uint32_t>(std::min(wheels_.size(), vehicles_.size())); ++i) {
        if (vehicles_[i].is_wreck) tc_wheel_as_new(i, 1); // those that wait for their flag
    }
    if (asked.find('+') != std::string::npos) {
        for (const VehicleMeshSet* s : { &level.tank_meshes, &level.opfor_tank_meshes, &level.jeep_meshes, &level.opfor_jeep_meshes, &level.lav_meshes,
                                         &level.opfor_ifv_meshes, &level.btr90_meshes, &level.aav_meshes, &level.mobile_aa_meshes, &level.opfor_mobile_aa_meshes,
                                         &level.dpv_meshes, &level.growler_meshes, &level.vdv_buggy_meshes, &level.attack_heli_meshes, &level.hind_meshes,
                                         &level.blackhawk_meshes, &level.opfor_blackhawk_meshes, &level.scout_heli_meshes, &level.opfor_scout_heli_meshes,
                                         &level.jet_meshes, &level.opfor_jet_meshes, &level.f35b_meshes, &level.a10_meshes, &level.opfor_attack_jet_meshes,
                                         &level.su47_meshes, &level.boat_meshes }) {
            if (vehicles_.empty() || s->body_mesh_id < 0 ||
                std::any_of(vehicles_.begin(), vehicles_.end(), [&](const VehicleEntity& o) { return o.body_mesh_id == s->body_mesh_id; })) continue;
            VehicleEntity v = vehicles_.front();
            v.id = static_cast<int32_t>(vehicles_.size());
            v.kind = VehicleKind::Tank;
            v.name = v.template_name = level.meshes[static_cast<size_t>(s->body_mesh_id)].name;
            v.damage_id = s->damage_id;
            v.body_mesh_id = s->body_mesh_id;
            v.turret_mesh_id = s->turret_mesh_id;
            v.turret_offset = s->turret_offset;
            v.main_rotor_mesh_id = s->main_rotor_mesh_id;
            v.tail_rotor_mesh_id = s->tail_rotor_mesh_id;
            v.main_rotor_offset = s->main_rotor_offset;
            v.tail_rotor_offset = s->tail_rotor_offset;
            v.cockpit_mesh_id = s->cockpit_mesh_id;
            v.interior_mesh_id = s->interior_mesh_id;
            v.mesh_scale = s->scale > 0.01f ? s->scale : 1.0f;
            v.bone_roles = s->bone_roles;
            v.ground_offset_y = clamp_val(s->ground_offset_y, 0.0f, 2.4f);
            v.obb_half_extents = level.meshes[static_cast<size_t>(s->body_mesh_id)].bounds.extents();
            vehicles_.push_back(std::move(v));
        }
    }
    const int32_t chosen = colon == std::string::npos ? -1 : std::atoi(given.c_str() + colon + 1);
    const bool alone = colon != std::string::npos && given.find(':', colon + 1) != std::string::npos; // "state:n:" leaves the others whole
    std::vector<VehicleEntity*> row;
    for (VehicleEntity& v : vehicles_) {
        v.ai_controlled = v.ai_air_assault = false;
        v.ai_reserved_for_player = true;
        const bool known = std::any_of(row.begin(), row.end(), [&](const VehicleEntity* o) { return o->body_mesh_id == v.body_mesh_id; });
        if (!known && v.kind != VehicleKind::Boat && (wanted != "fall" || is_aircraft_kind(v.kind))) row.push_back(&v);
    }
    if (row.empty() || !terrain_.valid()) return false;
    constexpr int kAcross = 5;
    constexpr float kStep = 21.0f;
    const int deep = (static_cast<int>(row.size()) + kAcross - 1) / kAcross;

    // The flattest dry place with nothing on it
    Vec3 best{};
    float least = 1e30f;
    uint64_t rng = 77u;
    for (int n = 0; n < 1500; ++n) {
        const Vec3 at{ rand_signed(rng) * terrain_.world_size_x * 0.40f, 0.0f, rand_signed(rng) * terrain_.world_size_z * 0.40f };
        float low = 1e30f, high = -1e30f, objects = 0.0f;
        for (int x = -6; x <= 6 && objects < 20.0f; ++x) {
            for (int z = -5; z <= 5; ++z) {
                const float px = at.x + static_cast<float>(x) * kStep * 0.45f, pz = at.z + static_cast<float>(z) * kStep * 0.45f;
                const float h = sample_terrain_exact(terrain_, px, pz);
                const float top = collider_.SampleSupportHeight(terrain_, px, pz, h + 30.0f, 1.0f);
                low = std::min(low, h);
                high = std::max(high, h);
                if (top > h + 0.4f) objects += 1.0f;
            }
        }
        const float cost = (high - low) + objects * 2.0f + (low < terrain_.water_height + 1.0f ? 100.0f : 0.0f);
        if (cost < least) { least = cost; best = at; }
    }
    for (size_t i = 0; i < row.size(); ++i) {
        VehicleEntity& v = *row[i];
        const std::string state = alone && static_cast<int32_t>(i) != chosen ? "fresh" : wanted;
        const int col = static_cast<int>(i) % kAcross, line = static_cast<int>(i) / kAcross;
        Vec3 at{ best.x + (static_cast<float>(col) - 0.5f * static_cast<float>(kAcross - 1)) * kStep, 0.0f,
                 best.z + (static_cast<float>(line) - 0.5f * static_cast<float>(deep - 1)) * kStep };
        at.y = sample_terrain_exact(terrain_, at.x, at.z) + v.ground_offset_y + 0.02f;
        v.pos = v.spawn_pos = at;
        v.yaw = v.spawn_yaw = turned;
        v.turret_yaw = 0.0f;
        v.pitch = v.roll = v.turret_pitch = 0.0f;
        v.vel = {};
        v.grounded = true;
        v.use_basis = false;
        v.crew_count = 0u;
        if (is_fixed_wing_kind(v.kind)) v.init_basis_from_yaw_pitch(turned, 0.0f, 0.0f);
        const VehicleDamageDef& d = damage_of(v);
        const float unit = v.max_hp / d.max_health;
        if (state == "hurt") v.hp = v.max_hp * 0.75f;
        if (state == "disabled") v.hp = d.disabled_at * unit * 0.99f;
        if (state == "critical") v.hp = v.max_hp * 0.2f;
        if (state == "parts") {
            v.lost_parts = d.parts.size() >= 64u ? ~0ull : (1ull << d.parts.size()) - 1ull;
            for (const VehicleLosePart& p : d.parts) v.lost_pylons |= p.pylons;
        }
        if (state == "wreck") v.is_wreck = true;
        if (state == "kill" || state == "fall") v.hp = 0.0f;
        if (state == "fall") {
            v.pos.y += 60.0f;
            v.grounded = false;
            v.vel = { 0.0f, 0.0f, is_fixed_wing_kind(v.kind) ? 60.0f : 18.0f };
            v.pos.z -= v.vel.z * 2.0f;
        }
        v.seen_hp = v.hp;
        v.respawn_timer = 1e9f;
        std::printf("[yard] %2d %s at %.1f %.1f %.1f\n", static_cast<int>(i), v.name.c_str(), at.x, at.y, at.z);
    }
    const bool one = chosen >= 0 && static_cast<size_t>(chosen) < row.size();
    const Vec3 to = one ? row[static_cast<size_t>(chosen)]->spawn_pos : Vec3{ best.x, sample_terrain_exact(terrain_, best.x, best.z), best.z };
    const float far_off = one ? std::max(7.0f, row[static_cast<size_t>(chosen)]->obb_half_extents.z * 1.9f) : 40.0f;
    const Vec3 eye = to + Vec3{ far_off * 0.75f, one ? far_off * 0.42f : 24.0f, one ? far_off * 0.85f : -46.0f };
    const Vec3 look = normalize(to + Vec3{ 0.0f, one ? 0.9f : 0.0f, 0.0f } - eye);
    player_.free_cam = true;
    player_.freecam_pos = eye;
    player_.freecam_yaw = std::atan2(look.x, look.z);
    player_.freecam_pitch = std::asin(clamp_val(look.y, -1.0f, 1.0f));
    return true;
}

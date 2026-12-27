// Doors and lifts of a TC level. Member functions of WarSimulation::Impl, included at the end of war_simulation.cpp. TC maps
// only.

// Comes before anybody moves, so that all of them find the doors in the same place
void WarSimulation::Impl::tc_move_doors(float dt) {
    tc_run_power(dt);
    if (level_moves_.Empty()) return;
    const auto stands = [&](uint32_t who, uint32_t seat, bool waits, const Vec2& look) {
        const uint32_t stance = tc_stance_of(who);
        level_moves_.Stands(seat, tc_feet_of(who), stance == 2u ? 0.5f : (stance == 1u ? 1.2f : 1.8f), waits, look);
    };
    for (uint32_t i = 0u; i < bots(); ++i) if (tc_is_up(i)) stands(i, i, army_.wp_index[i] < army_.wp_count[i], tc_[i].calls);
    for_turns([&] {
        if (tc_on_the_field(me_)) stands(me_, me_ < army_.capacity ? me_ : army_.capacity, false, { std::sin(player_.yaw), std::cos(player_.yaw) });
    });
    level_moves_.Step(dt);
    for (const LevelMoves::Lift& l : level_moves_.Lifts()) {
        if (l.y == l.before) continue;
        const Vec3 up{ 0.0f, l.y - l.before, 0.0f };
        tc_carry([&](const Vec3& p, float) { return l.Holds(p, l.before) ? up : Vec3{}; });
        for (TcThing& t : tc_things_) if (t.placement != l.how.cabin && l.Holds(t.pos, l.before)) t.pos += up; // the others go with the cabin, see below
    }
    tc_ride_belts(dt);

    // What sticks to a door goes along
    for (const LevelMoves::Shift& s : level_moves_.Shifts()) {
        for (StoredBulletDecal& d : bullet_decals_) {
            if (d.placement != static_cast<int32_t>(s.placement)) continue;
            d.world_pos = s.by.transform_point(d.world_pos);
            d.world_normal = s.by.transform_dir(d.world_normal);
        }
        for (TcThing& t : tc_things_) {
            if (t.placement != s.placement) continue;
            t.pos = s.by.transform_point(t.pos);
            t.normal = s.by.transform_dir(t.normal);
        }
    }
}

// Everybody and everything on something that moves goes along with it. `by(where, above)`: how far, as long as it is at most that
// high above the floor; {0, 0, 0} for whatever is not on it.
template <typename Fn>
void WarSimulation::Impl::tc_carry(Fn&& by) {
    const auto rides = [&](const Vec3& p, float above, Vec3& shift) {
        shift = by(p, above);
        return shift.x != 0.0f || shift.y != 0.0f || shift.z != 0.0f;
    };
    Vec3 d;
    const auto body = [&](int32_t who) {
        for (ThrownBody& b : thrown_) if (b.who == who && b.physics.Active()) b.physics.Carry(d);
    };
    for (uint32_t i = 0u; i < army_.active_count; ++i) {
        if (!rides({ army_.pos_x[i], army_.pos_y[i], army_.pos_z[i] }, 0.3f, d)) continue;
        army_.pos_x[i] += d.x;
        army_.pos_y[i] += d.y;
        army_.pos_z[i] += d.z;
        if (TcSeat* const s = seat_of(i)) s->player_.pos += d, s->player_.death_pos += d, s->player_.death_ground_y += d.y;
        if (army_.alive[i] == 0u) body(static_cast<int32_t>(i));
    }
    if (player_.in_vehicle_idx < 0 && rides(tc_feet_of(me_), 0.3f, d)) {
        player_.pos += d;
        player_.death_pos += d;
        player_.death_ground_y += d.y;
        body(ThrownBody::kPlayer);
    }
    for (TcKit& k : tc_kits_) if (rides(k.gun.pos, 0.6f, d)) DebrisSystem::Carry(k.gun, d);
    for (ActiveProjectile& p : projectiles_) {
        if (length_sq(p.vel) > 9.0f || !rides(p.pos, 0.6f, d)) continue;
        p.pos += d;
        p.prev_pos += d;
    }
    loose_debris_.Carry([&](const Vec3& p) { return by(p, 0.6f); });
    for_turns([&] { if (remote_.kind != KitGadgetId::None && remote_.kind != KitGadgetId::Mortar && rides(remote_.at, 0.3f, d)) seat_->remote_.at += d; });
}

// What lies on an escalator stays on its step, up to the floor at the end
void WarSimulation::Impl::tc_ride_belts(float dt) {
    if (level_moves_.Belts().empty()) return;
    tc_carry([&](const Vec3& p, float above) {
        const LevelMoves::Belt* b = level_moves_.BeltUnder(p, above);
        return b ? b->Shift(p, dt * level_moves_.Pace(b->how.sequence)) : Vec3{};
    });
    constexpr float kOver = 0.25f; // onto the floor, so that it does not lie right in the gap
    for (TcThing& t : tc_things_) {
        if (!t.resting) continue;
        for (const LevelMoves::Belt& b : level_moves_.Belts()) {
            if (t.normal.y < 0.7f && std::fabs(b.to.transform_dir(t.normal).x) > 0.5f) continue; // sticks to what stands beside the steps
            Vec3 q = b.to.transform_point(t.pos);
            const float end = b.how.Length();
            if (std::fabs(q.x) > b.how.half_width || q.z < -kOver || q.z > end + kOver || std::fabs(q.y - b.how.SlopeAt(q.z)) > 0.4f) continue;
            if (b.how.down ? q.z <= -kOver + 0.01f : q.z >= end + kOver - 0.01f) continue; // there
            q.z += b.how.Speed() * dt * level_moves_.Pace(b.how.sequence);
            q.y = b.how.TopAt(q.z, level_moves_.Times()[b.how.sequence]);
            t.pos = b.how.frame.transform_point(q);
            t.normal = { 0.0f, 1.0f, 0.0f };
            break;
        }
    }
}

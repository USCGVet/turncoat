// The bolts of TC's crossbow: which one is on it, what the scanning one does where it sticks, and which one a bot takes.
// Included by war_simulation.cpp.

// The bolt on the crossbow somebody carries
uint8_t WarSimulation::Impl::tc_bolt_of(uint32_t who) const {
    if (who != me_) return tc_[who].bolt;
    const KitLoadoutSelection sel = SanitizeKitLoadout(player_.kit, player_.loadout.for_kit(player_.kit), tc_team_of(me_));
    return player_.tc.BoltOn(sel);
}

// A scanning bolt has struck: whoever is an enemy, near and in the open from there, is marked for its side, once. Nobody is
// marked whom a motion sensor would pass over.
void WarSimulation::Impl::tc_bolt_scans(const TcStrike& s, const ActiveProjectile& p, uint32_t by) {
    const TcArm& arm = p.tc.arm;
    if (arm.kind != TcArmKind::Gadget || !IsCrossbow(static_cast<KitGadgetId>(arm.id))) return;
    const TcGadgetSpec& g = GetTcBoltSpec(arm.bolt);
    if (g.marks_m <= 0.0f) return;
    const Vec3 at = s.pos + (length_sq(s.normal) > 0.5f ? s.normal : -normalize(p.vel, { 0.0f, 0.0f, 1.0f })) * 0.12f;
    const float r2 = g.marks_m * g.marks_m, seconds = rules_->soldier.spot_active_s;
    frame_named_sounds_.push_back({ TcName("sound/weapons/handheld/xp4_xbow/xbow_xp4_bolt_scan"), at, 1.0f });
    uint64_t seen_by = 0u;
    if (const TcTurn turn(*this, by); turn.person) seen_by = tc_bit_of(me_);
    const auto mark = [&](uint32_t who) {
        if (tc_above_suspicion(who)) return;
        const Vec3 feet = tc_feet_of(who);
        const uint32_t stance = tc_stance_of(who);
        const Vec3 chest = feet + Vec3{ 0.0f, kTcChestAt[stance], 0.0f }, head = feet + Vec3{ 0.0f, kTcHeadAt[stance], 0.0f };
        if (distance_sq(chest, at) > r2 || (!g.marks_through && !can_see(at, chest) && !can_see(at, head))) return;
        if (who == me_) {
            player_spotted_timer_ = std::max(player_spotted_timer_, seconds);
            float& shown = player_shown_[SideIndex(p.team)];
            shown = std::max(shown, seconds);
        } else {
            army_.spot(who, p.team, seconds);
            army_.spotted_by_player[who] |= seen_by;
        }
    };
    if (tc_is_up(me_) && tc_team_of(me_) != p.team) mark(me_);
    const int x0 = grid_.cell_x(at.x - g.marks_m), x1 = grid_.cell_x(at.x + g.marks_m), z0 = grid_.cell_z(at.z - g.marks_m), z1 = grid_.cell_z(at.z + g.marks_m);
    for (int cz = z0; cz <= z1; ++cz) for (int cx = x0; cx <= x1; ++cx) {
        uint32_t i = grid_.cell_head[static_cast<uint32_t>(cz * SpatialGrid::kGridDim + cx)].load(std::memory_order_relaxed);
        for (; i != SpatialGrid::kInvalidId; i = grid_.next_soldier[i]) if (i != me_ && army_.team[i] != p.team && tc_is_up(i)) mark(i);
    }
    for (TcThing& o : tc_things_) {
        if (o.team != p.team && is_charge(o.kind) && distance_sq(o.pos, at) < r2 && (g.marks_through || can_see(at, o.pos + Vec3{ 0.0f, 0.15f, 0.0f }))) o.spotted = std::max(o.spotted, seconds);
    }
    for (uint32_t v = 0u; v < static_cast<uint32_t>(wheels_.size()); ++v) {
        const uint8_t side = tc_wheel_side(v);
        const Vec3 to = wheels_[v].box.at + wheels_[v].box.y * (0.8f * wheels_[v].box.half.y);
        if (side == 0u || side == p.team || vehicles_[v].is_wreck || distance_sq(to, at) > r2 || (!g.marks_through && !can_see(at, to))) continue;
        tc_mark_wheel(v, p.team, seconds);
        if (seen_by != 0u) vehicles_[v].spotted_by_player = true;
    }
}

// Which bolt a bot with a crossbow puts on for this shot, as people do; kCrossbowBolts: the gun is the better choice.
uint8_t WarSimulation::Impl::tc_bolt_for(const TcBotAim& aim, float dist) const {
    const auto pick = [](CrossbowBolt b) { return static_cast<uint8_t>(b); };
    if (!bots_use_bows_) return kCrossbowBolts;
    if (!aim.sees || aim.pins) return dist > 9.0f && dist < 60.0f ? pick(CrossbowBolt::Scan) : kCrossbowBolts; // where did they go?
    if (aim.crowd && dist > 7.0f && dist < 40.0f) return pick(CrossbowBolt::Explosive);
    if (length_sq(aim.target_vel) > 2.5f * 2.5f) return kCrossbowBolts; // a runner is for the gun
    const float deadly = GetTcBoltSpec(pick(CrossbowBolt::Standard)).falloff_start_m;
    if (dist < 5.0f) return kCrossbowBolts;
    if (dist < deadly + 6.0f) return pick(CrossbowBolt::Standard);
    return dist < 90.0f ? pick(CrossbowBolt::Balanced) : kCrossbowBolts;
}

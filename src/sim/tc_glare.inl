// Included by war_simulation.cpp. The lamps and lasers on guns blind whoever looks into them. People at a screen get TC's own
// glare in the picture (render/tc_flares.cpp). This is the same for those who have no picture: from near they see little else
// and shoot wide, from afar the light tells them that somebody is there. How strong it is over the distance and by how much
// the gun points past them follows the size and the strength of TC's glare; what it does to somebody's aim is our own reading.

namespace {
constexpr float kLampTells = 50.0f, kLaserTells = 75.0f; // m: as far as the picture shows them (tc_gun_lights.inl)
constexpr float kLaserHides = 0.25f;                     // red, and one can see through most of it
} // namespace

bool WarSimulation::Impl::tc_has_laser_on(uint32_t who) const {
    if (const TcSeat* s = seat_of(who)) {
        const PlayerState& p = s->player_;
        return p.player_alive && p.laser_sight_enabled && HandHasLaser(p.loadout.for_kit(p.kit), p.active_slot);
    }
    const BotGear& g = army_.gear[who];
    const KitEquipSlot slot = static_cast<KitEquipSlot>(army_.active_slot[who]);
    if (slot == KitEquipSlot::Sidearm) return TcSidearm(g.sidearm, 1u).laser;
    return slot == KitEquipSlot::Primary && (static_cast<UnderbarrelAttachment>(g.underbarrel) == UnderbarrelAttachment::LaserSight ||
                                             static_cast<BarrelAttachment>(g.barrel) == BarrelAttachment::LaserSight);
}

// Who has a light on their gun, and where it points. Before phase 3, which only reads it.
void WarSimulation::Impl::tc_look_at_lamps() {
    if (!rules_) {
        snap_lamps_.clear();
        return;
    }
    snap_lamps_.resize(tc_.size());
    for (uint32_t k = 0u; k <= army_.active_count; ++k) {
        const uint32_t who = tc_nth(k);
        TcLamp& l = snap_lamps_[tc_slot(who)];
        l = {};
        if (!tc_is_up(who)) continue;
        const TcSeat* const s = seat_of(who);
        if (s ? s->player_.sprinting : (snap_low_[who] & 4u) != 0u) continue; // the gun points at the floor
        l.lamp = tc_has_lamp_on(who);
        l.laser = tc_has_laser_on(who);
        if (!l.lamp && !l.laser) continue;
        const float yaw = s ? s->player_.yaw : army_.aim_yaw[who];
        l.x = std::sin(yaw);
        l.z = std::cos(yaw);
    }
}

// How much of somebody's light another gets who is that far from them: 1 = they see nothing else
float WarSimulation::Impl::TcLamp::Blinds(float dx, float dz, float d2) const {
    if (!lamp && !laser) return 0.0f;
    const float d = std::sqrt(std::max(0.25f, d2)), faces = -(x * dx + z * dz) / d;
    float most = 0.0f;
    if (lamp) most = saturate((faces - 0.80f) / 0.18f) * std::exp(-d2 / (8.3f * 8.3f));
    if (laser) most = std::max(most, kLaserHides * saturate((faces - 0.94f) / 0.055f) * std::exp(-d / 22.0f));
    return most;
}

// Does it shine towards them at all, so that they see from afar that somebody is there?
bool WarSimulation::Impl::TcLamp::Tells(float dx, float dz, float d2) const {
    if (!lamp && !laser) return false;
    const float d = std::sqrt(std::max(0.25f, d2)), faces = -(x * dx + z * dz) / d;
    return (lamp && faces > 0.80f && d < kLampTells) || (laser && faces > 0.95f && d < kLaserTells);
}

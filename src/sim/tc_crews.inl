// What moves on vehicles by TC's rules in the picture, and the people in them. Part of war_simulation.cpp.

// `ours`: the vehicles are those of this simulation, otherwise a server's
void WarSimulation::Impl::tc_turn_vehicles(RenderFrameData& f, bool ours) const {
    if (!rules_ || f.vehicles.empty()) return;
    if (ours) {
        for (size_t i = 0u; i < wheels_.size() && i < f.vehicles.size(); ++i) {
            VehicleRenderState& r = f.vehicles[i];
            for (size_t k = 0u; k < r.crew_yaw.size(); ++k) {
                r.crew_yaw[k] = wheels_[i].seat[k].yaw;
                r.crew_pitch[k] = wheels_[i].seat[k].pitch;
            }
            r.recoil = vehicles_[i].barrel_recoil;
        }
    }
    if (cached_skinned_meshes_.empty()) return; // a server shows nothing
    rigs_.Turn(f, assets::TcWheels().specs, [this](const Vec3& at) {
        return collider_.WalkableEmpty() ? (terrain_.valid() ? sample_terrain_exact(terrain_, at.x, at.z) : at.y - 1.0f) : collider_.SampleSupportHeight(terrain_, at.x, at.z, at.y, 0.35f);
    });
    if (!ours) return;
    for (size_t i = 0u; i < wheels_.size() && i < f.vehicles.size(); ++i) { // what it has lost shrinks to a point
        const VehicleRenderState& r = f.vehicles[i];
        const VehicleDamageDef* def = vehicles_[i].lost_parts != 0ull ? wrecks_.Find(vehicles_[i].damage_id) : nullptr;
        if (!def) continue;
        const auto shrink = [&](uint32_t at, uint32_t was, uint32_t bones, bool there) {
            for (uint32_t b = 0u; there && b < bones; ++b) {
                for (size_t k = 0u; k < def->parts.size(); ++k) {
                    if (((vehicles_[i].lost_parts >> k) & 1ull) == 0ull || !def->parts[k].has(b)) continue;
                    f.skin_palettes[at + b] = f.prev_skin_palettes[was + b] = Mat4::scale(0.0f);
                    break;
                }
            }
        };
        shrink(r.palette_offset, r.prev_palette_offset, r.bone_count, r.has_skinning);
        shrink(r.turret_palette_offset, r.turret_prev_palette_offset, r.turret_bone_count, r.turret_has_skinning);
    }
}

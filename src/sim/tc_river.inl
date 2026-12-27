// Included by war_simulation.cpp: a river between the streets. The bots have ways in the water only in modes with somewhere to go there
// (TcNavSource::swims). Otherwise whoever ends up in it all the same, thrown by a blast or gone over the edge of a quay, swims to the
// closest place somebody can climb out at, as the player does.

// The water this spot may be in: a river counts only for who is down at it, not for who stands on a bridge above it
float WarSimulation::Impl::tc_water_at(const Vec3& at) const {
    const float y = terrain_.WaterAt(at.x, at.z);
    return at.y < y + 0.6f ? y : terrain_.water_height;
}

// Nodes at the water, no higher above it than somebody can pull himself up
void WarSimulation::Impl::tc_find_shores() {
    shores_.clear();
    if ((nav_source_.swims & nav_mode_) != 0u) return;
    for (const TerrainData::River& r : terrain_.rivers) {
        for (uint32_t n = 0u; n < nav_.num_nodes(); ++n) {
            const float x = nav_.node_x[n], z = nav_.node_z[n], over = nav_.node_y[n] - r.y;
            if (over > -0.8f && over < 2.0f && x > r.low.x - 2.0f && x < r.high.x + 2.0f && z > r.low.y - 2.0f && z < r.high.y + 2.0f) shores_.push_back(n);
        }
    }
}

// The closest place out of the water
uint32_t WarSimulation::Impl::tc_shore(const Vec3& at) const {
    uint32_t best = RuntimeNavGraph::kInvalidNode;
    float least = 1e9f;
    for (const uint32_t n : shores_) {
        const float dx = nav_.node_x[n] - at.x, dz = nav_.node_z[n] - at.z, d2 = dx * dx + dz * dz;
        if (d2 < least) {
            least = d2;
            best = n;
        }
    }
    return best;
}

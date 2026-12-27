#include "tc_wall_edges.h"

namespace turncoat::render {

void AddWallEdges(RenderFrameData& frame, const LoadedLevel& level) {
    constexpr float kReach = 90.0f;            // the pieces are about a metre long
    constexpr uint32_t kIds = 0xC0000000u;     // above those of the particles: cleared with them, and without shadows
    for (const PieceMaskState& lost : frame.piece_masks) {
        if (lost.placement_idx >= level.static_placements.size() || lost.hidden == kAllPiecesHidden) continue;
        const StaticPlacement& wall = level.static_placements[lost.placement_idx];
        if (wall.destruct_type < 0 || distance_sq(wall.pos, frame.camera_pos) > kReach * kReach) continue;
        const DestructType& type = level.destruction.types[static_cast<size_t>(wall.destruct_type)];
        const auto gone = [&](uint8_t part) {
            const int32_t piece = type.parts[part].states.front().piece;
            return piece >= 0 && piece < 64 && ((lost.hidden >> piece) & 1u) != 0u;
        };
        for (size_t i = 0u; i < type.edges.size(); ++i) {
            const DestructEdge& e = type.edges[i];
            if (gone(e.part) || !gone(e.neighbour)) continue;
            MeshInstance m;
            m.mesh_id = e.mesh_id;
            m.id = kIds | ((lost.placement_idx * 1024u + static_cast<uint32_t>(i)) & 0x3FFFFFFFu);
            m.world = e.local * wall.transform;
            frame.loose_meshes.push_back(m);
        }
    }
}

} // namespace turncoat::render

#pragma once

// A server without 3D spotting, spotting on the minimap or names shows none: they are taken out of the picture before anybody
// draws them, in a match of one's own (war_simulation.cpp) as well as on a server (net_tc_join.cpp).

#include "types.h"

#include <vector>

namespace turncoat {

// Where no names float over the heads one has to look somebody in the face, from as near as TC writes a name out at (uinametagcomp).
constexpr float kTcReadsNameFrom = 15.0f;

inline bool TcLooksAt(const RenderFrameData& f, const Vec3& chest) {
    const Vec3 to = chest - f.camera_pos, look = normalize(f.camera_fwd, { 0.0f, 0.0f, 1.0f });
    const float along = dot(to, look);
    return along > 0.0f && along < kTcReadsNameFrom && length_sq(to - look * along) < 0.7f * 0.7f;
}

inline void HideTcMarks(RenderFrameData& f) {
    const TcServerRules& s = f.hud.tc.server;
    const bool foes = s.On(TcRule::Spotting3d), names = s.On(TcRule::NameTags), map = s.On(TcRule::Minimap) && s.On(TcRule::MinimapSpotting);
    if (!foes || !names) {
        std::erase_if(f.world_markers, [&](const WorldIffMarker& m) {
            if (m.is_lab_banner) return false;
            if (m.is_enemy) return !foes;
            return !names && !m.is_vehicle && !(m.los_visible && TcLooksAt(f, m.world_pos - Vec3{ 0.0f, 0.8f, 0.0f }));
        });
    }
    if (!names || !map) {
        for (size_t i = 0u; i < f.soldier_iff_flags.size(); ++i) {
            uint8_t& marks = f.soldier_iff_flags[i];
            const bool ours = i < f.soldiers.size() && ((f.soldiers[i].team_and_flags & 3u) == f.hud.player_team) != ((marks & 0x10u) != 0u);
            if (!map && !ours) marks &= static_cast<uint8_t>(~0x0Au);                    // has been spotted
            if (!names && (marks & 0x01u) == 0u) marks &= static_cast<uint8_t>(~0x20u); // is our spy: only their squad knows
        }
    }
    if (!names) f.hud.tc.on_friend = false;
}

} // namespace turncoat

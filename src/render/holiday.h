#pragma once

// Everybody and everything dressed up for Christmas, see core/holiday.h. Worked out anew for every picture from what is in it:
// the match knows nothing of it, and each player's own program dresses its own picture.

#include "holiday_shapes.h"
#include "holiday_snow.h"
#include "holiday_tree.h"

#include <cstdint>
#include <unordered_map>
#include <vector>

namespace turncoat::render {

class HolidayDress {
public:
    void SetLevel(LoadedLevel& level); // adds its meshes: before the renderer and the simulation get to see the level
    void Dress(RenderFrameData& f);    // after everything else has been put into the picture

private:
    // The end of a hat hangs from its fold and swings
    struct Tail {
        Vec3 tip{}, was{}, fold{};     // now and in the picture before
        uint32_t seen = 0u;
    };

    HolidayShapes shapes_;
    HolidayTree tree_;
    HolidaySnow snow_;
    std::unordered_map<uint32_t, Tail> tails_;   // by RenderFrameData::soldier_ids
    uint32_t picture_ = 0u;
    float time_ = 0.0f, dt_ = 0.0f, was_dt_ = 0.0f;
    float reach_ = 0.0f;                         // m, hats get smaller towards this distance
    struct Near { float away; uint32_t index; };
    std::vector<Near> near_;

    void Hats(RenderFrameData& f);
    void Ribbons(RenderFrameData& f) const;
    void Hat(RenderFrameData& f, const HatShape& hat, const Mat4& place, uint32_t palette, uint32_t who, bool lying, float size);
};

} // namespace turncoat::render

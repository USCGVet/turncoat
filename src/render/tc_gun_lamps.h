#pragma once
// Lamps and lasers on the guns of others: what the nearest lamps light up, the beams right before the glass and the red dots.
// Where they are and what they shine on comes with the frame (RenderFrameData::gun_lights).

#include "../core/tc_fx_data.h"
#include "../core/types.h"

#include <vector>

namespace turncoat::render {

class TcGunLamps {
public:
    static constexpr size_t kMostLights = 4u; // that light up what is around them, each takes two of the 32 places of the shaders

    void Clear() { lit_.clear(); lights.clear(); quads.clear(); }
    void Update(const RenderFrameData& f, const TcFxData& data, const CarriedSet& set, const Frustum6Planes& frustum, float dt, float now);

    std::vector<TcFxLight> lights;
    std::vector<TcFxQuad> quads;

private:
    struct Lit {
        uint32_t soldier = 0u;    // RenderFrameData::soldier_ids
        float power = 0.0f;       // comes up and goes down within a moment
        float hold = 0.0f;        // seconds it stays although others are nearer or it cannot be seen
        TcFxLight light;
    };
    struct Found { const GunLight* of; uint32_t soldier; float away; };

    std::vector<Lit> lit_;
    std::vector<Found> found_;
};

} // namespace turncoat::render

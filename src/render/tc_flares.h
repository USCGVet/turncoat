#pragma once
// Lens flares on TC levels: of the sun, and of the lights and scopes on the guns of others for whoever looks into them. Finds out
// where the pictures of a flare lie on the screen, how large and how bright they are; how much of a light is covered is
// left to the shaders (see tc_post_hlsl.h).

#include "../core/tc_look_data.h"
#include "../core/types.h"

#include <cstdint>
#include <memory>
#include <vector>

namespace turncoat::render {

// One picture, read by shaders
struct TcFlareGpu {
    float at[2];                // middle on the screen, 0..1
    float half[2];              // half its size, in heights of the screen
    float turn_a, turn_b;
    float light, alpha;         // which light it belongs to
    float tint_a[3], picture;
    float tint_b[3], dirt;
    Vec4 size_covered, alpha_covered;
    float redder, dirt_share, limit, spare;
};
static_assert(sizeof(TcFlareGpu) == 112, "TcFlareGpu is read by shaders");

class TcFlares {
public:
    static constexpr uint32_t kMaxLights = 16u, kMaxPictures = 40u;
    void SetLevel(const LoadedLevel& level);
    // `sun` = how strongly it shines, as a share of TC's daylight
    void Collect(const RenderFrameData& frame, const TcEnvironment& env, float sun, float exposure);

    std::vector<Vec4> lights;   // place on the screen, radius in heights of the screen, metres ahead
    std::vector<TcFlareGpu> pictures;

private:
    void Add(const std::vector<TcFlareElement>& elements, const Vec2& at, float radius, float ahead, float distance, float facing, float strength);

    std::shared_ptr<const TcLookData> data_;
};

} // namespace turncoat::render

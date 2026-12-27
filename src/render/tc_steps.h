#pragma once
// Running boots near the camera: where one comes down at which moment. What they stir up is up to the ground there, see
// TcFxData::steps.

#include "../core/types.h"

#include <vector>

namespace turncoat::render {

class TcSteps {
public:
    struct Step { Vec3 pos{}, dir{ 0.0f, 0.0f, 1.0f }; bool own = false; }; // of the sole on the ground, and which way they run

    void SetLevel(const LoadedLevel& level);
    void Update(const RenderFrameData& f, float dt); // fills `steps`

    std::vector<Step> steps;

private:
    // The soles of a soldier model, each hanging on a bone
    struct Model {
        struct Sole { Vec3 pos{}; uint32_t bone = 0u; bool found = false; };
        Sole soles[2];
        bool mirror = false, moved = false;
        Mat4 post = Mat4::identity(), inv_post = Mat4::identity();
    };
    struct Walker {
        uint32_t id = 0u;
        Vec3 pos{};
        float speed = 0.0f;
        float height[2] = {};      // of the soles above where they stand
    };

    std::vector<Model> models_;    // by RenderFrameData::soldier_variant_indices
    std::vector<Walker> walkers_, before_;
};

} // namespace turncoat::render

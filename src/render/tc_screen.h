#pragma once
// What happens to the player, as the picture shows it on TC levels: hits, blood, faintness, fire from all sides, a night
// sight, the camera of a drone, a spawn. Finds out how strongly each of these applies in this frame; TcLook mixes the
// environments and tc_post draws the rest.

#include "../core/tc_look_data.h"
#include "../core/types.h"

#include <memory>
#include <vector>

namespace turncoat::render {

class TcScreen {
public:
    void SetLevel(const LoadedLevel& level);
    // False for sights and cameras this class has no picture for
    bool Knows(const RenderFrameData& frame) const;
    void Update(const RenderFrameData& frame, float dt);

    struct Layer {
        const TcEnvironment* environment = nullptr;
        float strength = 0.0f;
        bool on_screen = true, on_glass = true;
    };
    std::vector<Layer> layers; // over the look of the place, by ascending priority
    Vec4 glass{};              // of an infrared sight (RenderFrameData::sight_glass): the only place with its picture
    Vec4 blood{};              // harm from ahead, the right, behind, the left, 0..1
    float under_fire = 0.0f;   // how much of the edges is blurred
    float motion_blur = 0.0f;
    float black = 0.0f;        // 1 = nothing to see yet
    float white = 0.0f;        // 1 = nothing left to see: no dark corners either
    bool person = true;        // seen by the player's own eyes

private:
    void Hurt(const RenderFrameData& frame, float health, float dt);

    std::shared_ptr<const TcLookData> data_;
    std::shared_ptr<const TcFxData> fx_;
    float health_ = 1.0f, remote_health_ = 1.0f;
    float hit_age_ = 1e9f, remote_hurt_age_ = 1e9f, spawn_age_ = 1e9f;
    float harm_[4] = {}, harm_age_[4] = {};
    bool faint_ = false, was_alive_ = false, was_down_ = false;
};

} // namespace turncoat::render

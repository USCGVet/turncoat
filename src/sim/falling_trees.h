#pragma once

// Trees that were shot down. TC says where a tree can break, how much each length of wood withstands, which effects go with
// it and how long the fallen part stays; how it falls is worked out here. What breaks off is a stiff pole that tips over in
// one upright plane, away from the blow. Its fibres hold on to the stump at first, its crown catches it like a spring.
// Nobody is hurt or stopped by it, as in TC, but its leaves hide people where it lies (LeafCover).

#include "../core/tc_events.h"
#include "../core/types.h"
#include "destruction.h"
#include "shot_world.h"
#include "static_collider.h"

#include <cstdint>
#include <vector>

namespace turncoat::sim {

class FallingTrees {
public:
    static constexpr size_t kMost = 24u;

    // The leaves of a mesh lie somewhere, or are gone again
    struct Leaves {
        int32_t mesh_id = -1;
        Mat4 world = Mat4::identity();
        bool there = true;
    };

    void Build(const LoadedLevel& level);
    void Clear() { fallen_.clear(); }
    size_t Count() const { return fallen_.size(); }

    void Add(const DestructionWorld::Fall& fall, const ShotWorld& shots, const StaticCollider& ground);
    void Step(float dt, std::vector<TcFxEvent>& effects, std::vector<Leaves>& leaves);
    void Append(std::vector<MeshInstance>& out) const;

private:
    static constexpr int kSlices = 32;     // of the pole, a metre each
    static constexpr int kSpots = 40;      // on the ground, a metre apart, the first ones behind the stump
    static constexpr int kSpotsBehind = 4;

    struct Fallen {
        uint32_t id = 0u;
        int32_t tree = -1;
        uint64_t sections = 0u;
        Mat4 stood = Mat4::identity();     // the whole tree, before
        Vec3 joint{};
        Vec3 dir = {0.0f, 0.0f, 1.0f};     // it falls that way
        int slices = 1;
        float reach[kSlices] = {};         // how far the branches stick out on that side
        float ground[kSpots] = {};         // height of whatever lies there, above the joint
        float wall = 1e9f, wall_top = 0.0f; // something upright in the way
        // The pole: its lower end and how far it has tipped, and their speeds
        float x = 0.0f, y = 0.0f, tip = 0.0f;
        float vx = 0.0f, vy = 0.0f, turn = 0.0f;
        float fastest = 0.0f;
        bool holds_on = true;
        bool touched = false, landed = false, rests = false;
        float roll = 0.0f, roll_to = 0.0f; // about its own length, as branches give way
        float step_left = 0.0f;
        float age = 0.0f, still = 0.0f, left = 0.0f, sunk = 0.0f;
        float touch_x = 0.0f;              // where the crown met something
    };

    std::vector<DestructTree> trees_;
    std::vector<std::vector<std::vector<Vec3>>> outline_; // by tree and section: its outermost twigs, object space
    std::vector<uint8_t> is_tree_;         // by placement
    std::vector<Fallen> fallen_;
    uint32_t next_id_ = 0u;

    bool look(const Vec3& a, const Vec3& b, const ShotWorld& shots, const StaticCollider& ground, Vec3& at, Vec3& normal) const;
    void look_around(Fallen& f, const ShotWorld& shots, const StaticCollider& ground) const;
    void move(Fallen& f, float dt) const;
    static float ground_at(const Fallen& f, float x);
    static Mat4 pose(const Fallen& f);
    static Vec3 along(const Fallen& f);    // which way the pole points
};

} // namespace turncoat::sim

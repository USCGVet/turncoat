#pragma once

// Doors, lifts and other objects of a TC level that move by themselves: when they start, how far they are, and telling
// everything that has to know where they stand: walking, shooting and breaking. Main thread only, between the parallel parts of
// a tick.

#include "../core/types.h"
#include "destruction.h"
#include "shot_world.h"
#include "static_collider.h"

#include <cmath>
#include <cstdint>
#include <vector>

namespace turncoat::sim {

class LevelMoves {
public:
    void Build(const LoadedLevel& level, ShotWorld& shots, StaticCollider& collider, DestructionWorld& destruction);
    // A round begins: everything is back in its place
    void Reset(uint8_t mode_bit);
    bool Empty() const { return sequences_.empty(); }

    // Somebody on their feet, once per tick before Step. TC starts a sequence for those who step into its area and does not
    // notice who comes while it runs. `waits`: they want to go on and would step back to be noticed again.
    // `look`: which way they face (x, z), for whoever wants a lift when they stand in front of one; {0, 0} for all others.
    void Stands(uint32_t who, const Vec3& feet, float height, bool waits, const Vec2& look = {});
    void Step(float dt);
    // The current in each section of LoadedLevel::power, before Step. Without it escalators stand, lifts let themselves down and
    // open, and doors that open by themselves stay open: nobody gets locked in.
    void Power(const std::vector<PowerState>& now);
    // How fast this one runs, 1 = as always
    float Pace(uint32_t sequence) const { return sequence < pace_.size() ? pace_[sequence] : 1.0f; }

    // How far each sequence has got (s), below 0 = its objects are where the level put them
    const std::vector<float>& Times() const { return times_; }
    // What moved in the last Step, and what that does to all that sticks to it
    struct Shift { uint32_t placement = 0u; Mat4 by = Mat4::identity(); };
    const std::vector<Shift>& Shifts() const { return shifts_; }

    // A lift opens for whoever stands in front of it, or comes for them. It leaves a moment after somebody has stepped in, or
    // when somebody sends it, with whatever lies in it.
    struct Lift {
        enum class Does : uint8_t { Rests, Opens, Open, Shuts, Rides };
        LevelLift how;
        Mat4 to = Mat4::identity();     // from the level into its own space
        Does does = Does::Rests;
        int stop = 0;                   // where it stands, or where it is going
        float y = 0.0f, before = 0.0f;  // its floor over the lower stop, and that a tick ago
        float left = 0.0f;              // s until it goes on by itself
        uint32_t inside = 0u;           // how many ride
        bool came = false;              // somebody has stepped in in this tick
        bool goes = false, sent = false, served = false, blocked = false;
        float dark = -1.0f;             // s it has been without current, below 0 = it has some
        bool called[2] = {};
        struct Seen { uint32_t tick = 0u; float since = 0.0f; };
        std::vector<Seen> riders, waiters; // by person

        bool Holds(const Vec3& p, float floor) const { // p in the level
            const Vec3 q = to.transform_point(p);
            return std::fabs(q.x) < how.half_width + 0.08f && q.z < 0.03f && q.z > -how.depth - 0.08f && q.y > floor - 0.3f && q.y < floor + how.height;
        }
    };
    const std::vector<Lift>& Lifts() const { return lifts_; }

    // An escalator takes along whatever is on it
    struct Belt {
        LevelBelt how;
        Mat4 to = Mat4::identity(); // from the level into its own space
        AABB box;

        // Is somebody or something at p (in the level) on it, at most `above` over the slope?
        bool Holds(const Vec3& p, float above) const {
            if (p.x < box.min_pt.x || p.x > box.max_pt.x || p.z < box.min_pt.z || p.z > box.max_pt.z || p.y < box.min_pt.y || p.y > box.max_pt.y + above) return false;
            const Vec3 q = to.transform_point(p);
            const float y = q.y - how.SlopeAt(q.z);
            return std::fabs(q.x) < how.half_width + 0.1f && q.z > 0.0f && q.z < how.Length() && y > -0.35f && y < above;
        }
        // Where it has got to after dt
        Vec3 Shift(const Vec3& p, float dt) const {
            const float z = to.transform_point(p).z, by = how.Speed() * dt;
            return how.frame.transform_dir({ 0.0f, how.SlopeAt(z + by) - how.SlopeAt(z), by });
        }
    };
    const Belt* BeltUnder(const Vec3& p, float above) const {
        if (p.x < belts_box_.min_pt.x || p.x > belts_box_.max_pt.x || p.z < belts_box_.min_pt.z || p.z > belts_box_.max_pt.z) return nullptr;
        for (const Belt& b : belts_) if (b.Holds(p, above)) return &b;
        return nullptr;
    }
    const std::vector<Belt>& Belts() const { return belts_; }
    // The one that somebody at this place can send to the other floor: from inside, or next to its open doors. -1 = none
    int32_t LiftFor(const Vec3& feet) const;
    void Send(int32_t lift) { lifts_[static_cast<size_t>(lift)].sent = true; }

private:
    struct Run {
        bool runs = false;
        bool over = false;            // moved once and will not do it again
        std::vector<uint32_t> seen;   // by person: the last tick in the area
        Vec2 lo, hi;                  // around all its areas
    };
    struct Row {                      // sequences next to each other that lie close together: a row of ticket gates
        size_t from = 0u, to = 0u;
        Vec2 lo, hi;
    };
    std::vector<LevelSequence> sequences_;
    std::vector<Run> runs_;           // like sequences_, and so are the times
    std::vector<Row> rows_;
    std::vector<float> times_;
    LevelMovers movers_;
    std::vector<Shift> shifts_;
    std::vector<int32_t> section_;    // like sequences_: whose current they need, -1 = their own
    std::vector<float> pace_;         // the same
    std::vector<bool> dead_;          // the same: no current
    std::vector<Lift> lifts_;
    std::vector<Belt> belts_;
    AABB belts_box_;
    float clock_ = 0.0f;
    uint32_t tick_ = 2u;
    uint8_t mode_ = kModeBitConquest;
    ShotWorld* shots_ = nullptr;
    StaticCollider* collider_ = nullptr;
    DestructionWorld* destruction_ = nullptr;

    void place();
    void step_lift(Lift& l, float dt);
    void without_current(Lift& l, float dt);
};

} // namespace turncoat::sim

#pragma once
// Where vehicles can drive on a map, and the way from anywhere to a few places on it. The map is cut into square cells with
// up to two floors, the ground and a deck above it (bridges); neighbours are joined where neither a wall, a step nor deep
// water is between them. Built once; reading it is safe on any thread.

#include "../core/math.h"

#include <cstdint>
#include <functional>
#include <vector>

namespace turncoat {
struct TerrainData;
}

namespace turncoat::sim {

class StaticCollider;

class VehicleRoads {
public:
    static constexpr uint32_t kNone = UINT32_MAX;
    static constexpr uint16_t kNoWay = 0xFFFFu;

    using ForEach = std::function<void(uint32_t, const std::function<void(uint32_t)>&)>; // runs a job for 0..n-1, on all threads

    // `afloat`: for boats, which need water of `deep` m below them; everybody else can cross water that deep.
    // `radius`: half the width a vehicle needs
    void Build(const TerrainData& terrain, const StaticCollider& solid, float half_x, float half_z, float radius, float deep, bool afloat, const ForEach& run);
    // On a map of TC the streets are objects, some with others above them: all that can be driven to from `starts`, with cells of
    // `cell` m. `open`: whether vehicles have any business at x, z
    void BuildFrom(const TerrainData& terrain, const StaticCollider& solid, const std::vector<Vec3>& starts, float half, float cell, float radius, float deep,
                   const std::function<bool(float, float)>& open, const ForEach& run);
    void Clear() { *this = VehicleRoads{}; }
    bool Empty() const { return side_x_ == 0u; }

    // The way to a place, from everywhere. The number is for Left and Ahead; -1: nobody can drive anywhere near it
    int32_t AddGoal(const Vec3& to, float reach);
    size_t Goals() const { return ways_.size(); }
    const Vec3& GoalAt(int32_t goal) const { return goals_[static_cast<size_t>(goal)]; }

    uint32_t Find(const Vec3& at, float reach) const;      // the closest cell to drive on, kNone: there is none
    uint32_t Under(const Vec3& at) const;                  // the cell itself, kNone: outside, or far above or below it
    bool Open(const Vec3& at) const { return Under(at) != kNone; }
    Vec3 Middle(uint32_t node) const;
    float Left(int32_t goal, const Vec3& at) const;        // m of way, < 0: no way
    // A point about `ahead` m further along that way that can be reached in a straight line. False: there is no way
    bool Ahead(int32_t goal, const Vec3& at, float ahead, Vec3& out) const;
    bool Straight(const Vec3& a, const Vec3& b) const;     // nothing but open ground between them
    float Cell() const { return cell_; }
    uint32_t Count() const { return count_; }              // cells to drive on

private:
    uint32_t side_x_ = 0u, side_z_ = 0u, count_ = 0u;
    float cell_ = 4.0f, half_x_ = 0.0f, half_z_ = 0.0f;
    std::vector<float> height_;                            // two floors for each cell, kShut where there is no way
    std::vector<uint8_t> joined_;                          // bit n: neighbour n can be reached
    std::vector<uint8_t> tight_;                           // the closer the walls, the longer it seems
    std::vector<std::vector<uint16_t>> ways_;
    std::vector<Vec3> goals_;

    uint32_t Beside(uint32_t node, uint32_t way) const;    // the neighbour, on the floor that fits
    void Join(const StaticCollider& solid, const ForEach& run, const std::function<bool(const Vec3&, const Vec3&)>& passable); // fills joined_
};

} // namespace turncoat::sim

#pragma once

#include "level_moves.h"
#include "map_words.h"
#include "nav_pathfinder.h"
#include "../core/tc_moves.h"
#include "../core/math.h"

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace turncoat::sim {

// What people on a map call by its name: the elevator, the escalators, the stairs at the side, the doors to the outside, the house
// with three floors, the burning train.
struct MapSpot {
    enum class Is : uint8_t { Elevator = 0, Escalator, Stairs, Door, House, Wreck, Fire, Count };
    struct End {
        Vec3 at{};
        uint32_t node = RuntimeNavGraph::kInvalidNode;
        bool Valid() const { return node != RuntimeNavGraph::kInvalidNode; }
    };
    Is is = Is::Fire;
    std::string name;             // ELEVATOR, STAIRS2, TRAIN1: what it is called in an order
    End stand;                    // where somebody is who is "there"
    std::array<End, 2> up, down;  // elevator, escalator, stairs: where the way up begins and ends, and the way down
    std::vector<End> floors;      // a house: on each floor, the lowest first, the spot that sees most of the closest flag
    std::vector<uint32_t> lifts;  // of LevelMoves::Lifts()
    float size = 0.0f;            // m: how wide a door is, how far the smoke of a fire reaches
    Vec2 out{};                   // a door: which way leads out (x, z)
    bool burns = false, biggest = false; // the biggest fire around its flag
    std::string what;             // a wreck: "train", "car"; a fire: what still stands beside it

    bool Climbs() const { return is == Is::Elevator || is == Is::Escalator || is == Is::Stairs; }
};

// A vehicle that is part of the level, close to a fire
struct LevelWreck {
    Vec3 at{};
    std::string what;             // "train", "car", "bus", "truck", "tank", "helicopter", "plane", "wreck"
    bool ruined = false;
};
std::vector<LevelWreck> WrecksOf(const LoadedLevel& level); // told by the names of its objects

// All of it is found in the level itself, so nobody has to write a list for a map
class MapSpots {
public:
    struct Level {
        const std::vector<LevelMoves::Lift>& lifts;
        const std::vector<LevelMoves::Belt>& belts;
        const std::vector<LevelSmoke>& smokes;  // those of this mode
        const std::vector<LevelHurt>& hurts;    // all of them
        const std::vector<LevelWreck>& wrecks;
        uint8_t mode = 0xFFu;
    };
    using Sees = std::function<bool(const Vec3&, const Vec3&)>;

    void Build(const RuntimeNavGraph& nav, const MapWords& words, const Level& level, const Sees& sees);
    void Refit(const RuntimeNavGraph& nav);     // the graph is another one: the spots and their names stay
    void Clear() { all_.clear(); }
    const std::vector<MapSpot>& All() const { return all_; }
    // By its name, in capitals. A name without a number means the one with the shortest way: how far each is, comes from `far`
    const MapSpot* Find(const std::string& name, const std::function<float(const MapSpot&)>& far) const;

private:
    std::vector<MapSpot> all_;
};

} // namespace turncoat::sim

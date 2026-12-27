#pragma once

// What there is to know about a level of TC before it is read: where it lies in TC's world, which of its documents hold
// its objects, and what has been settled by hand. Operation Metro is described by hand. Any other level is worked out from
// its own documents, so that a level nobody has written anything down about can be read as well.

#include "../core/tc_rules.h"
#include "../core/types.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace turncoat::assets {

struct TcLevelInfo {
    std::string map;                        // as TC spells it: "MP_Subway"
    std::string folder;                     // of its documents: "levels/mp_subway/"
    std::string document;                   // the level itself: "levels/mp_subway/mp_subway"

    TcPlace place;                         // what the match needs to know about where it lies; high <= low = to be measured
    Vec3 low{ -1e6f, -1e6f, -1e6f };        // TC's coordinates: what stands outside is left out
    Vec3 high{ 1e6f, 1e6f, 1e6f };
    std::vector<std::string> left_out;      // parts of the names of meshes that are not put up

    // The picture of its map: TC's x and z of the middle, its width (m), and in our world the part worth showing
    float map_x = 0.0f, map_z = 0.0f, map_size = 0.0f;
    float map_x0 = 0.0f, map_x1 = 0.0f, map_z0 = 0.0f, map_z1 = 0.0f;
    std::string satellite, loading;         // pictures: from above, and to look at while it loads
    float map_opacity = 1.0f;               // of the picture from above, under the lines of the plans
    // Buildings with several floors: a plan of the walls of each, drawn for whoever is inside this box (our world)
    struct Storey { Vec3 low, high; bool otherwise = false; std::string plan; }; // `otherwise`: also for those in no box
    std::vector<Storey> storeys;
    float plan_edge = 0.5f;                 // value of the plan where a wall begins, and how much a wall covers
    float plan_opacity = 1.0f;
    std::string loading_music;

    struct Part {
        std::string document;
        uint8_t modes = kModeBitAll;        // kModeBit... its objects stand in
    };
    std::vector<Part> parts;                // the level itself, then what its game modes add
    std::vector<Part> rush_only;            // objects of Rush that stand only before or only after the first stage has fallen
    std::vector<std::string> variations;    // the tables of what each mesh is painted with, the most important one first
    std::vector<std::string> more_layers;   // world layers of the match outside of the level's own document
    std::string views;                      // document with the cameras for modes that have none of their own

    std::string terrain;                    // files of the ground, "" = there is none: everything stands on its own floors
    float sheet = 0.0f;                     // ground that lies this low is a flat sheet under everything that nobody ever sees
    float open_height = -1000.0f;           // TerrainData::open_height
    std::string ground_far, ground_near;    // shaders that paint it: all of it, and the details close to the camera
    std::vector<std::string> ground_detail; // pictures of the ground from close by, the first there is
    std::string growth;                     // picture that says where things grow on it
    std::string plain;                      // picture for things without one
    std::string lakes;                      // document with the shores of the lakes, "" = no lakes
    bool shop_doors = false;                // bots go into a shop through its closed door. Maps before Seine Crossing were judged without
    std::string river;                      // document with a river somebody can fall into, "" = none
    bool raw_leaves = false;                // pictures of leaves hold roots of colours, as their shader wants them, whatever their mark says
    bool one_sided = false;                 // walls TC draws from one side only show nothing from the other. Maps before Seine Crossing were judged with both

    // Where baked light is known: in our world, 0 points = around all boxes that TC has light for
    Vec3 light_min{}, light_step{ 2.5f, 1.6f, 2.5f };
    uint32_t light_points[3] = {};

    // What we have built into it on top of TC
    std::string cabins_from;                // level that lends the cabins of the elevators, "" = no elevators
    bool escalators_run = false;
    // In Rush the defenders' bots come back so many times later than on Metro, where that was measured first: for one, two, four ... times
    // TC's own number of players, as in WarSimulation::Impl::kDefendersWait
    std::array<float, 6> rush_wait{ 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f };
    std::array<float, 6> squad_rush_wait{ 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f }; // the same in Squad Rush, whose own number of players is 8: kSquadDefendersWait
    struct Power {                          // its electricity in sections, in our world
        std::string name;                   // as people read it
        std::vector<PowerArea> areas;
        struct Box { Vec3 at; float yaw = 0.0f; bool given = false; }; // cabinets that cut it; `given`: TC has one there
        std::vector<Box> boxes;
        std::vector<Vec3> lights;           // where an emergency light burns; each cabinet has one above it anyway
    };
    std::vector<Power> power;
    bool halls_by_name = false;             // sound: which of its areas are one wide hall is known by their names. Elsewhere it is measured

    bool Holds(const Vec3& tc) const {
        return tc.x >= low.x && tc.x <= high.x && tc.z >= low.z && tc.z <= high.z && tc.y >= low.y && tc.y <= high.y;
    }
    bool LeavesOut(const std::string& mesh) const {
        for (const std::string& part : left_out) if (mesh.find(part) != std::string::npos) return true;
        return false;
    }
    // Document of a game mode (kModeBit...), "" = TC has none for this level
    const std::string& PartFor(uint8_t mode) const;
};

// Kept once it has been asked for. A map that is not installed gives a description without parts.
const TcLevelInfo& TcLevelInfoFor(const std::string& map_name, const std::string& explicit_tc_root = "");
const TcLevelInfo& TcMetro(); // Operation Metro, installed or not

// The installed file with everything of a level (".../Levels/MP_Subway/MP_Subway.sb"); empty = it is not installed. The one of
// an update comes before the one it replaces.
std::filesystem::path TcLevelFile(const std::string& tc_root, const std::string& map_name);

// The maps of TC that the menus offer besides Operation Metro, installed or not
const std::vector<std::string>& TcMoreMaps();

// Fills in the level's tc_place where its description leaves it open: from where people deploy and what stands around them
void TcMeasurePlace(const TcRules& rules, LoadedLevel& level);

} // namespace turncoat::assets

#pragma once

#include "nav_goal_field.h"
#include "nav_pathfinder.h"
#include "../core/math.h"

#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace turncoat::sim {

// The map in words, for somebody who cannot see it: some dozens of places with short names, and which one leads to which.
// Every place belongs to the flag that is closest on foot. A is that flag itself, A1 the closest place around it, A2 the next, and so on; U and R are
// the bases of the US and the RU, X where nobody can take anything.
class MapWords {
public:
    struct Flag { std::string code; Vec3 at{}; uint32_t node = RuntimeNavGraph::kInvalidNode; bool base = false; };
    struct Place {
        std::string code, kind;                             // "B7", "stairs"
        uint32_t node = 0u;                                 // of the fine graph
        Vec3 at{};
        uint32_t flag = 0u;                                 // which of the flags
        float walk = 0.0f;                                  // m to that
        struct Way { uint32_t to = 0u; float m = 0.0f; bool one_way = false; }; // how far on foot; one_way: a drop, nobody comes back up there
        std::vector<Way> next;                              // where one gets to from here
    };
    static constexpr uint32_t kNowhere = 0xFFFFFFFFu;

    // `area` names the part of the map a spot lies in ("locker room"), or says nothing; `under_sky` whether nothing is above it
    void Build(const RuntimeNavGraph& nav, const NavGoalFields& fields, std::vector<Flag> flags,
               const std::function<std::string(const Vec3&)>& area, const std::function<bool(const Vec3&)>& under_sky);
    void Refit(const RuntimeNavGraph& nav);                         // the graph is another one (a wall has come down): the places and their names stay
    void Clear() { places_.clear(); of_.clear(); flags_.clear(); }
    bool Built() const { return !places_.empty(); }

    const std::vector<Place>& Places() const { return places_; }
    const std::vector<Flag>& Flags() const { return flags_; }
    uint32_t At(const RuntimeNavGraph& nav, const Vec3& p) const;   // which place that spot belongs to, or kNowhere
    uint32_t Find(const std::string& code) const;                   // in capitals; or kNowhere
    const std::string& Code(uint32_t place) const;
    std::string Card() const;                                       // all of it, a line for each place
    std::string Apart() const;                                      // only the flags and how far apart they are: "A: B 201 C 398 U 551"
    std::string Ways(uint32_t place) const;                         // "B3 14 B9 11"
    uint32_t Next(uint32_t from, uint32_t to) const;                // the first place on the way there, `to` itself if there is none
    struct Road { float m = 1e9f; uint32_t first = kNowhere; };     // how far on foot, and the first place on the way
    std::vector<Road> Roads(uint32_t from) const;                   // to every place

    static constexpr float kSize = 25.0f;                           // m from the middle of one to its edge, on foot
    static constexpr size_t kMost = 160u;

private:
    void Reach(const RuntimeNavGraph& g, std::vector<float>& best);
    std::vector<Place> places_;                                     // the flags come first
    std::vector<uint32_t> of_;                                      // by node of the flow graph
    std::vector<Flag> flags_;
};

} // namespace turncoat::sim

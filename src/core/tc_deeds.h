#pragma once

// What a server has seen somebody do. Their career stays on their own computer and is counted there (sim/tc_career.h): the
// server only tells what has happened, it never hears how they stand and cannot take anything away.

#include "tc_match_hud.h"

#include <cstdint>

namespace turncoat {

struct TcDeed {
    enum class Kind : uint8_t { Stat = 0, Points = 1, Life = 2, Round = 3, Tags = 4, Count = 5 };
    Kind kind = Kind::Stat;
    uint8_t cls = 0u;             // TcSoldierClass they had then
    uint8_t stat = 0u;            // Stat: which TcStat,
    int16_t x = -1, y = -1;       // ... the categories of TcAwards it is about, -1 = none,
    int32_t amount = 1;           // ... and how often or how much. Points: so many,
    int8_t vehicle = -1;          // ... earned in this kind of vehicle (kTcVehicleClass), -1 = by their class
    char name[kTcNameRoom] = ""; // Tags: whose they were,
    TcDogTags tags{};            // and which
};

} // namespace turncoat

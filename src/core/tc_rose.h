#pragma once

// TC's wheel of radio calls: where each entry sits around the middle of the screen, in units of
// a 1280x720 screen. The HUD draws it and the menu code reads clicks with the same numbers.

#include "types.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace turncoat {

struct TcRoseEntry {
    float x, y, w, h;          // middle and size
    const char* text_id;
    const char* text;
};

inline constexpr int kTcRoseCount = 12;
inline constexpr int kTcRoseOrder = 11; // only there for whoever leads a squad
inline constexpr TcRoseEntry kTcRose[kTcRoseCount] = {
    {   0.0f,   0.0f, 124.0f, 112.0f, "ID_H_COMMO_SPOTTED",   "SPOTTED" },
    { -159.0f, -75.0f, 281.0f, 22.0f, "ID_H_COMMO_GO",        "GO, GO, GO" },
    { -195.0f, -45.0f, 281.0f, 22.0f, "ID_H_COMMO_BACKUP",    "NEED BACKUP" },
    { -224.0f, -15.0f, 300.0f, 22.0f, "ID_H_COMMO_YES",       "AFFIRMATIVE" },
    { -224.0f,  15.0f, 300.0f, 22.0f, "ID_H_COMMO_THANKS",    "THANK YOU" },
    { -195.0f,  45.0f, 281.0f, 22.0f, "ID_H_COMMO_NEEDMEDIC", "NEED MEDIC" },
    {  159.0f, -75.0f, 281.0f, 22.0f, "ID_H_COMMO_FOLLOWME",  "FOLLOW ME" },
    {  195.0f, -45.0f, 281.0f, 22.0f, "ID_H_COMMO_NEEDRIDE",  "NEED PICKUP" },
    {  224.0f, -15.0f, 300.0f, 22.0f, "ID_H_COMMO_NEGATIVE",  "NEGATIVE" },
    {  224.0f,  15.0f, 300.0f, 22.0f, "ID_H_COMMO_SORRY",     "SORRY" },
    {  195.0f,  45.0f, 281.0f, 22.0f, "ID_H_COMMO_NEEDAMMO",  "NEED AMMO" },
    {   0.0f,  77.0f, 350.0f, 25.0f, "ID_H_COMMO_ORDERGIVE",  "GIVE ORDER" },
};

inline bool TcLeadsSquad(const TcMatchHud& m) {
    return std::any_of(m.squad.begin(), m.squad.end(), [](const TcSquadMate& s) { return s.is_you && s.leader; });
}

// Entry the mouse points at, measured from the middle in the same units. -1 = none.
inline int TcRosePick(float x, float y, bool leads) {
    if (std::fabs(x) < 62.0f && std::fabs(y) < 56.0f) return 0;
    if (y > 62.0f) return leads ? kTcRoseOrder : -1;
    const int row = std::clamp(static_cast<int>(std::floor((y + 90.0f) / 30.0f)), 0, 4);
    return (x < 0.0f ? 1 : 6) + row;
}

} // namespace turncoat

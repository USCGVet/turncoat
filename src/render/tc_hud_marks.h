#pragma once

// TC draws the marks over heads and things, and those on its small map, from a picture of its own, ui/static/hud3diconswin32.
// This is where they lie in it; one pixel of it is one unit of the display. When the install lacks the picture, icons of the
// movies that look alike stand in.

#include "tc_canvas.h"

#include "../core/game_state.h"

#include <iterator>

namespace turncoat::render {

enum class TcMark : uint8_t {
    Man, Assault, Engineer, Support, Recon, Dead, NeedsMedic, NeedsAmmo, Revive, AmmoCrate, MedicBag, Flag, NobodysFlag, Base,
    Claymore, Mav, Ugs, Beacon, Laser, Robot, Mortar, Mine, Arrow, BigArrow, Star, Count
};
enum class TcMarkOf : uint8_t { Us, Squad, Them, Count }; // whose colour it wears

struct TcMarkIcon {
    float w, h;            // without its glow
    TcCut cut[3];
    const char* like[3];   // inside iconsingame/
    float zoom;            // that makes the stand-in as large
};

inline constexpr TcMarkIcon kTcMarks[] = {
    {6.0f, 7.0f, {{115, 914, 134, 934}, {126, 684, 145, 704}, {0, 763, 19, 783}},
     {"mc_iconsingamebig/friendlyplayer", "mc_iconsingamebig/squadmember", "mc_iconsingamebig/enemyplayer"}, 0.45f},
    {9.0f, 9.0f, {{76, 905, 87, 916}, {119, 889, 136, 910}, {76, 905, 87, 916}},
     {"mc_iconsingamesmall/kitassault", "mc_iconsingamesmall/kitassault", "mc_iconsingamesmall/kitassault"}, 0.8f},
    {11.0f, 11.0f, {{234, 805, 246, 817}, {203, 802, 223, 822}, {234, 805, 246, 817}},
     {"mc_iconsingamesmall/kitengineer", "mc_iconsingamesmall/kitengineer", "mc_iconsingamesmall/kitengineer"}, 0.8f},
    {9.0f, 12.0f, {{230, 777, 241, 791}, {197, 770, 223, 798}, {230, 777, 241, 791}},
     {"mc_iconsingamesmall/kitsupport", "mc_iconsingamesmall/kitsupport", "mc_iconsingamesmall/kitsupport"}, 0.8f},
    {13.0f, 13.0f, {{177, 748, 192, 763}, {145, 746, 166, 767}, {177, 748, 192, 763}},
     {"mc_iconsingamesmall/kitrecon", "mc_iconsingamesmall/kitrecon", "mc_iconsingamesmall/kitrecon"}, 0.8f},
    {20.0f, 18.0f, {{164, 380, 186, 400}, {164, 380, 186, 400}, {164, 380, 186, 400}},
     {"mc_iconsingamesmall/dead", "mc_iconsingamesmall/dead", "mc_iconsingamesmall/dead"}, 1.0f},
    {19.0f, 19.0f, {{0, 402, 37, 435}, {0, 402, 37, 435}, {0, 402, 37, 435}},
     {"mc_iconsingamebig/needmedic", "mc_iconsingamebig/needmedic", "mc_iconsingamebig/needmedic"}, 0.5f},
    {19.0f, 19.0f, {{209, 333, 242, 366}, {209, 333, 242, 366}, {209, 333, 242, 366}},
     {"mc_iconsingamebig/needammo", "mc_iconsingamebig/needammo", "mc_iconsingamebig/needammo"}, 0.5f},
    {34.0f, 34.0f, {{110, 54, 162, 106}, {110, 54, 162, 106}, {110, 54, 162, 106}},
     {"mc_iconsingamebig/revive", "mc_iconsingamebig/revive", "mc_iconsingamebig/revive"}, 0.74f},
    {34.0f, 34.0f, {{0, 164, 52, 216}, {0, 164, 52, 216}, {0, 164, 52, 216}},
     {"mc_iconsingamebig/ammocrate", "mc_iconsingamebig/ammocrate", "mc_iconsingamebig/ammocrate"}, 0.74f},
    {34.0f, 34.0f, {{106, 108, 158, 160}, {106, 108, 158, 160}, {106, 108, 158, 160}},
     {"mc_iconsingamebig/medicbag", "mc_iconsingamebig/medicbag", "mc_iconsingamebig/medicbag"}, 0.74f},
    {30.0f, 30.0f, {{210, 52, 256, 98}, {210, 52, 256, 98}, {56, 0, 110, 55}},
     {"mc_iconsingamebig/friendlyflag", "mc_iconsingamebig/friendlyflag", "mc_iconsingamebig/enemyflag"}, 0.74f},
    {38.0f, 38.0f, {{4, 60, 50, 106}, {4, 60, 50, 106}, {4, 60, 50, 106}},
     {"mc_iconsingamebig/neutralflag", "mc_iconsingamebig/neutralflag", "mc_iconsingamebig/neutralflag"}, 0.74f},
    {26.0f, 15.0f, {{194, 372, 237, 403}, {194, 372, 237, 403}, {36, 419, 79, 451}},
     {"mc_iconsingamebig/friendlybase", "mc_iconsingamebig/friendlybase", "mc_iconsingamebig/enemybase"}, 0.74f},
    {20.0f, 14.0f, {{181, 513, 209, 536}, {141, 518, 169, 541}, {105, 518, 133, 541}},
     {"mc_iconsingamebig/claymore", "mc_iconsingamebig/claymore", "mc_iconsingamebig/claymore"}, 0.74f},
    {20.0f, 16.0f, {{161, 448, 191, 473}, {198, 407, 228, 433}, {121, 451, 151, 475}},
     {"mc_iconsingamebig/mav", "mc_iconsingamebig/mav", "mc_iconsingamebig/mav"}, 0.74f},
    {18.0f, 16.0f, {{76, 484, 104, 510}, {4, 475, 32, 501}, {199, 441, 227, 467}},
     {"mc_iconsingamebig/ugs", "mc_iconsingamebig/ugs", "mc_iconsingamebig/ugs"}, 0.74f},
    {15.0f, 17.0f, {{4, 543, 29, 570}, {5, 509, 30, 535}, {217, 475, 242, 501}},
     {"mc_iconsingamebig/radiobeacon", "mc_iconsingamebig/radiobeacon", "mc_iconsingamebig/radiobeacon"}, 0.74f},
    {18.0f, 18.0f, {{4, 439, 32, 467}, {161, 412, 189, 440}, {40, 455, 68, 483}},
     {"mc_iconsingamebig/laserdesignator", "mc_iconsingamebig/laserdesignator", "mc_iconsingamebig/laserdesignator"}, 0.74f},
    {14.0f, 16.0f, {{137, 549, 161, 574}, {70, 556, 94, 581}, {37, 563, 61, 588}},
     {"mc_iconsingamebig/eodbot", "mc_iconsingamebig/eodbot", "mc_iconsingamebig/eodbot"}, 0.74f},
    {9.0f, 16.0f, {{182, 711, 200, 737}, {4, 731, 22, 757}, {156, 711, 174, 737}},
     {"mc_iconsingamebig/mortar", "mc_iconsingamebig/mortar", "mc_iconsingamebig/mortar"}, 0.74f},
    {10.0f, 10.0f, {{203, 746, 223, 766}, {55, 785, 75, 805}, {231, 746, 251, 766}},
     {"mc_iconsingamebig/explosives", "mc_iconsingamebig/explosives", "mc_iconsingamebig/explosives"}, 0.74f},
    {9.0f, 10.0f, {{32, 634, 55, 655}, {7, 636, 24, 655}, {0, 763, 19, 783}},
     {"mc_iconsingamebig/friendlyplayer", "mc_iconsingamebig/squadmember", "mc_iconsingamebig/enemyplayer"}, 0.6f},
    {15.0f, 19.0f, {{70, 518, 101, 547}, {35, 526, 66, 555}, {0, 763, 19, 783}},
     {"mc_iconsingamebig/localplayer", "mc_iconsingamebig/localplayer", "mc_iconsingamebig/enemyplayer"}, 0.8f},
    {13.0f, 14.0f, {{222, 644, 244, 666}, {36, 691, 57, 713}, {69, 686, 90, 708}},
     {"mc_iconsingamesmall/squadleader", "mc_iconsingamesmall/squadleader", "mc_iconsingamesmall/squadleader"}, 0.8f},
};
static_assert(std::size(kTcMarks) == static_cast<size_t>(TcMark::Count));

inline TcMark TcGadgetMark(KitGadgetId id) { // Count = it has none
    switch (id) {
    case KitGadgetId::Claymore:    return TcMark::Claymore;
    case KitGadgetId::C4Explosive:
    case KitGadgetId::AtMine:      return TcMark::Mine;
    case KitGadgetId::TugsSensor:  return TcMark::Ugs;
    case KitGadgetId::RadioBeacon: return TcMark::Beacon;
    case KitGadgetId::Soflam:      return TcMark::Laser;
    case KitGadgetId::Mav:         return TcMark::Mav;
    case KitGadgetId::Mortar:      return TcMark::Mortar;
    case KitGadgetId::EodBot:      return TcMark::Robot;
    case KitGadgetId::MedkitBag:   return TcMark::MedicBag;
    case KitGadgetId::AmmoBox:     return TcMark::AmmoCrate;
    default:                       return TcMark::Count;
    }
}
inline TcMark TcClassMark(uint8_t cls) { return static_cast<TcMark>(static_cast<uint8_t>(TcMark::Assault) + (cls < 4u ? cls : 0u)); }

} // namespace turncoat::render

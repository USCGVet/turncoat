#pragma once

// What a round on a TC map leaves behind for the Battlelog: everybody who was in it, and what they have done. The simulation
// counts it (sim/tc_diary.inl) and hands it out once, sim::TcPeople adds it up over the matches.

#include "tc_names.h"
#include "game_state.h"

#include <cstdint>
#include <string>
#include <vector>

namespace turncoat {

// Kills with one weapon. It goes by TC's own code ("arM16", TcStatCategory), which means the same on every map and in every file.
struct TcGunKills {
    std::string gun;
    int32_t kills = 0;
};

struct TcDeeds {
    std::string name;
    TcPlayedBy mind = TcPlayedBy::Bot;
    std::string model, effort;              // of an AI player, as it says itself: "Claude Opus 5.6", "max"
    bool you = false;
    uint8_t team = 0u;                      // team, squad and class at the end, as on the score board
    uint8_t squad = 0u;
    uint8_t cls = 0u;
    int32_t score = 0, kills = 0, deaths = 0, headshots = 0;
    int32_t knifed = 0, tags = 0;           // kills with the knife, and pairs of dog tags taken
    int32_t seconds = 0;                    // in the round,
    int32_t class_s[4] = {};                // and of these on their feet, by TcSoldierClass
    int32_t spy_s = 0, spy_knifed = 0;      // as the spy of their side
    // Between them and the player
    int32_t by_you = 0, of_you = 0;         // killed by the player; killed the player
    int32_t tags_by_you = 0, tags_of_you = 0;
    std::vector<TcGunKills> guns;          // the most kills first
    std::string Key() const { return TcWhoKey(name, mind, model, effort); }
};

constexpr size_t kPeopleInReport = 128u;    // so many at most in one that a server sends

struct TcRoundReport {
    std::string mod, map;
    GameMode mode = GameMode::Conquest;
    bool over = false;                      // played to its end; otherwise the player has left
    uint8_t winner = 0u;                    // 0 = draw
    int32_t results[4] = {};                // as in TcRoundEnd
    int32_t seconds = 0;                    // of fighting
    std::string best_squad;
    std::vector<TcGunKills> awards;        // what the player has won, by TC's code ("r08", "m01"; "rank12"), and how often
    std::vector<TcDeeds> people;           // in the order of the score board, both sides together
};

} // namespace turncoat

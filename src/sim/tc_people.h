#pragma once

// The memory behind the Battlelog. Every gamer tag is one person whose numbers add up over the matches, and the last rounds are
// kept with their score boards. It is told of a round when that is over or the player leaves it (core/tc_round_report.h);
// nobody has any numbers before the first match. Like the career it knows nothing of the simulation.
//
// Two texts, both of one line for everything (see the .cpp): the people, and the rounds.

#include "../core/tc_round_report.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace turncoat::sim {

class TcPeople {
public:
    static constexpr size_t kBattles = 50u;       // so many rounds are kept

    // What somebody has done in all rounds together, or the player in one mode or on one map
    struct Sum {
        int32_t rounds = 0, won = 0, lost = 0;    // whoever leaves early has neither won nor lost
        int32_t score = 0, kills = 0, deaths = 0, seconds = 0;
    };
    struct Person : Sum {
        std::string name;                         // empty: the player
        TcPlayedBy mind = TcPlayedBy::Bot;
        std::string model, effort;                // of an AI player
        int32_t headshots = 0, knifed = 0, tags = 0;
        int32_t class_s[4] = {};
        int32_t spy_rounds = 0, spy_s = 0, spy_knifed = 0;
        int32_t best_score = 0, best_kills = 0;   // of one round
        // Between them and the player
        int32_t with_you = 0;                     // rounds on the same side
        int32_t by_you = 0, of_you = 0;           // killed by the player; killed the player
        int32_t tags_by_you = 0, tags_of_you = 0;
        int64_t first = 0, last = 0;              // when they were met: 202612241905, local time
        std::string map;                          // where they were met last
        std::vector<TcGunKills> guns;            // the most kills first
        std::string more;                         // what another version has written about them
        std::string Key() const { return TcWhoKey(name, mind, model, effort); }
    };
    struct Tally : Sum { std::string of; };       // GameModeKey() or the name of the map

    struct Row {                                  // of a score board
        std::string name;                         // empty: the player
        int32_t score = 0, kills = 0, deaths = 0;
        uint8_t team = 0u, squad = 0u, cls = 0u;
        bool spy = false;
        TcPlayedBy mind = TcPlayedBy::Bot;
        std::string model, effort;                // of an AI player
        bool you() const { return name.empty(); }
        std::string Key() const { return TcWhoKey(name, mind, model, effort); }
    };
    struct Battle {
        int64_t when = 0;                         // its end
        std::string mod, map;
        GameMode mode = GameMode::Conquest;
        bool over = false;                        // otherwise the player has left
        uint8_t winner = 0u, team = 0u;           // side that has won, 0 = nobody; side of the player
        int32_t results[4] = {};
        int32_t seconds = 0;
        uint32_t place = 0u;                      // of the player, 1 = first
        std::string best_squad;
        std::vector<TcGunKills> awards;          // by code, and how often
        std::vector<Row> rows;                    // the best first
        std::string more, lines;                  // what another version has written about it, in its line and below
        const Row* You() const { return place > 0u && place <= rows.size() ? &rows[place - 1u] : nullptr; }
        bool Won() const { return over && winner != 0u && winner == team; }
    };

    // Lines nobody knows are kept, broken ones skipped.
    void Read(std::string_view people, std::string_view battles);
    std::string PeopleText() const;
    std::string BattlesText() const;

    // A round. False: it was hardly one, the player has left before anything happened to them.
    bool Add(const TcRoundReport& r, int64_t when);
    // The player begins again: nothing of theirs is left, neither between them and the others nor of the rounds.
    void ForgetPlayer();

    const Person& You() const { return you_; }
    const std::vector<Person>& Everybody() const { return people_; }   // without the player
    const Person* Find(std::string_view key) const;                    // of a person; a gamer tag will do
    std::unordered_map<std::string, int32_t> Scores() const;           // of everybody but the player, by the same keys
    const std::vector<Tally>& Modes() const { return modes_; }
    const std::vector<Tally>& Maps() const { return maps_; }
    const std::vector<Battle>& Battles() const { return battles_; }    // the latest first
    uint32_t Revision() const { return revision_; }                    // another one after every change

private:
    Person you_;
    std::vector<Person> people_;
    std::unordered_map<std::string, uint32_t> index_;
    std::vector<Tally> modes_, maps_;
    std::vector<Battle> battles_;
    int32_t people_version_ = 1, battles_version_ = 1;                 // of the texts that were read, if later than this one
    std::string more_people_, more_battles_;                           // lines nobody knows
    uint32_t revision_ = 1u;
};

// Now, as the dates above are written
int64_t TcDateNow();
// Whole days from one such date to another, by the calendar
int32_t TcDaysBetween(int64_t from, int64_t to);

} // namespace turncoat::sim

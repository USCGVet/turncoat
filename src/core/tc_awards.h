#pragma once

// What TC gives for playing: ribbons, medals, service stars, dog tags, assignments and the things a player unlocks.
// assets::ReadTcAwards() fills this from the player's own TC files (persistence/awards, statcategories, gatelist);
// without them there are no awards and nothing is locked. Counted by sim::TcCareer.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace turncoat {

enum class PrimaryWeaponId : uint8_t; // game_state.h

// Everything that is counted, by TC's own numbers (StatEvent). X and Y of an event are categories, see below.
enum class TcStat : uint8_t {
    Kill = 0,
    KillIn = 1,                 // vehicle or emplacement
    KillAs = 2,                 // class
    KillWith = 3,               // weapon, class
    DriverAssist = 10, TeamDriverAssist = 11, SquadDriverAssist = 12, // somebody else in the vehicle they drive has killed
    PassengerAssist = 13, TeamPassengerAssist = 14, SquadPassengerAssist = 15,
    Avenger = 8,
    Savior = 9,
    RoadKill = 16,
    Death = 17,
    DoubleKill = 18,
    TripleKill = 19,
    MultiKill = 20,
    KillStreak = 23,            // TcScoringRules::streak_from kills without dying
    StreakStopped = 24,
    Comeback = 25,
    SquadWipe = 26,
    NemesisKill = 27,
    NemesisKillX = 28,          // the same enemy often enough
    NemesisPayback = 29,
    SecondsAs = 30,             // class
    SecondsWith = 31,           // weapon
    SecondsIn = 32,             // vehicle
    SecondsOn = 33,             // map
    Destroy = 34,               // vehicle or equipment
    DestroyIn = 36,             // vehicle or equipment; from inside a vehicle or emplacement
    DestroyWith = 38,           // vehicle or equipment, weapon
    DestroyExplosives = 39,
    Disabled = 40,              // vehicle
    TaggedHit = 42,             // vehicle or equipment: somebody else has hit what the player had marked with the laser
    Tagged = 43,                // vehicle or equipment
    RoundOver = 48,             // won or lost, mode
    Rounds = 49,
    Headshot = 50,              // -, weapon
    HeadshotDistance = 52,      // weapon; metres
    BestSquad = 54,
    ShotsFired = 55,            // weapon
    ShotsHit = 56,              // weapon
    SpotAssist = 57,
    SpotAssistFrom = 58,        // sensor
    SuppressionAssist = 59,
    Heal = 60, TeamHeal = 61, SquadHeal = 62,
    Revive = 63, TeamRevive = 64, SquadRevive = 65,
    Resupply = 70, TeamResupply = 71, SquadResupply = 72,
    KillAssist = 73,
    Repair = 74, TeamRepair = 75, SquadRepair = 76,
    VehicleDestroyAssist = 77,
    CaptureFlag = 80, CaptureFlagAssist = 81,
    NeutralizeFlag = 82, NeutralizeFlagAssist = 83,
    DefendFlag = 84,
    ArmCrate = 86, DisarmCrate = 87, DestroyCrate = 88, DefendCrate = 89, AttackCrate = 90,
    DefendOrder = 91, AttackOrder = 92, DefendOrderFollowed = 93, AttackOrderFollowed = 94,
    RankUp = 95,
    DogTag = 97,
    DogTagSavior = 98,
    SquadSpawn = 99,
    SquadSpawnOn = 100,         // beacon
    GainAward = 102,            // award
    ScorePlace = 103,           // first, second or third of the score board
    HighestUnlock = 105,        // class or kind of vehicle: how often its last unlock has been passed
    ScorePlaceOn = 110,         // place, mode
    Count = 144
};
constexpr size_t kTcStatCount = static_cast<size_t>(TcStat::Count);

// A kind of weapon, class, vehicle, mode ... by TC's code: "wahA" assault rifles, "arM16" one of them, "as" assault,
// "mwin" won. A category counts for all the wider ones it belongs to.
struct TcStatCategory {
    std::string code;
    int32_t parent = -1;
};

enum class TcSpan : uint8_t {
    Round, Life, Always,        // the sum in a round, between deploying and dying, or ever
    Highest,                    // the best single value ever
    BestLife                    // the best sum of a life
};

struct TcCriterion {
    int32_t stat = -1;                 // TcStat, or one this game never counts
    int32_t x = -1, y = -1;            // categories, -1 = any
    std::vector<int32_t> or_x;         // or one of these in place of x
    int32_t need = 1;
    TcSpan span = TcSpan::Always;
    bool times = false;                // counts how often, whatever the amount
    bool possible = false;             // something this game knows can count for it
    std::string text;                  // text id
};

enum class TcAwardGroup : uint8_t { None = 0, Ribbon = 1, DogTag = 2, Medal = 3, Star = 4, Assignment = 5 };

struct TcAward {
    struct After { int32_t award = -1, times = 1; };
    std::string code;                  // "r01"
    std::string name, text;            // text ids
    std::string image;                 // inside ui/art/persistence/: "award/ribbons/r01"
    TcAwardGroup group = TcAwardGroup::None;
    int32_t points = 0;                // for the career; the score of the round does not get them
    int32_t most = 1;                  // times, in a round if per_round, otherwise ever; 0 = no limit
    bool per_round = false;
    bool from_start = true;            // otherwise nothing counts before `after` is met
    int8_t cls = -1;                   // only counts while playing this TcSoldierClass
    std::vector<TcCriterion> criteria;
    std::vector<After> after;          // other awards that have to be won first, for every time this one is won
    bool possible = false;             // can be won here. Criteria and awards before it that are not possible are not asked for.
};

enum class TcUnlockKind : uint8_t { Other = 0, Gun, Sidearm, Gadget, Part, Spec, Camo, DogTag, GunCamo, Bolt };

// Something that has to be earned.
struct TcUnlock {
    std::string id;                    // TC's name in lower case: "u_m416", "u_m416_acog", "sprintboostl1"
    TcUnlockKind kind = TcUnlockKind::Other;
    uint8_t value = 0u;                // PrimaryWeaponId, SidearmId, KitGadgetId, specialization, camouflage, number of the tag or pattern, CrossbowBolt
    uint8_t side = 0u;                 // only for soldiers of that side; 0 = both
    // Attachments and patterns: category of the gun. What the part is called in each of the gun's three places (0 = never there)
    int32_t weapon = -1;
    uint8_t optic = 0u, slot2 = 0u, slot3 = 0u;
    std::string name, image;           // what only TC's documents know: text id and picture of a dog tag ("dogtag/dta030")
};

// One way to earn it. Things with several ways need only one of them.
struct TcUnlockWay {
    enum class By : uint8_t {
        Rank,                          // of = rank, need = points of the career
        Class,                         // of = TcSoldierClass, need = points scored in that class
        Coop,                          // need = points
        Kills,                         // of = category of the gun, need = kills with it
        Award                          // of = award, need = times
    };
    int32_t unlock = -1;
    By by = By::Rank;
    int32_t of = 0;
    int32_t need = 0;
    int32_t points = 0;                // for the career
};

// Something the player has been given.
enum class TcRewardKind : uint8_t { Award, Rank, Unlock };
struct TcReward {
    TcRewardKind kind = TcRewardKind::Award;
    int32_t of = 0;                    // award, rank or unlock
    int32_t times = 1;                 // how often by now
    int32_t points = 0;                // for the career
    int32_t way = -1;                  // of an unlock: which of TcAwards::ways has led there
};

struct TcAwards {
    std::vector<TcStatCategory> categories;
    std::vector<TcAward> awards;
    std::vector<TcCriterion> statistics;         // what TC keeps about a career besides
    std::vector<TcUnlock> unlocks;
    std::vector<TcUnlockWay> ways;
    // Categories of the things in this game; ask with At()
    std::vector<int32_t> gun, sidearm;            // by PrimaryWeaponId and SidearmId
    std::vector<int32_t> gadget[2];               // US and RU, by KitGadgetId: as a weapon
    std::vector<int32_t> placed;                  // by KitGadgetId: standing or driving about
    std::vector<int32_t> soldier[2];              // US and RU, by TcSoldierClass
    std::vector<int32_t> class_score;             // by TcSoldierClass
    std::vector<std::pair<std::string, int32_t>> vehicle; // by TC's document of it
    std::vector<int32_t> vehicle_class, vehicle_score; // by kTcVehicleClass: the vehicles of that kind, the points earned in them
    std::vector<int32_t> place;                   // on the score board, 0 = first
    std::vector<int32_t> mode;                    // by GameMode
    std::vector<int32_t> award;                   // by award
    int32_t grenade = -1, knife = -1, won = -1, lost = -1;

    static int32_t At(const std::vector<int32_t>& list, size_t i) { return i < list.size() ? list[i] : -1; }
    bool empty() const { return awards.empty(); }
    int32_t Category(std::string_view code) const {
        for (size_t i = 0u; i < categories.size(); ++i) if (categories[i].code == code) return static_cast<int32_t>(i);
        return -1;
    }
    int32_t Vehicle(std::string_view doc) const {
        for (const auto& v : vehicle) if (v.first == doc) return v.second;
        return -1;
    }
    // Which of kTcVehicleClass the points earned in a vehicle belong to, -1 = none of them
    int32_t ClassOfVehicle(int32_t category) const {
        for (size_t i = 0u; i < vehicle_class.size(); ++i) if (vehicle_class[i] >= 0 && Within(category, vehicle_class[i])) return static_cast<int32_t>(i);
        return -1;
    }
    int32_t Award(std::string_view code) const {
        for (size_t i = 0u; i < awards.size(); ++i) if (awards[i].code == code) return static_cast<int32_t>(i);
        return -1;
    }
    // The gun of a category, KitDefault (0) = there is none
    PrimaryWeaponId GunOf(int32_t category) const {
        for (size_t i = 1u; i < gun.size() && category >= 0; ++i) if (gun[i] == category) return static_cast<PrimaryWeaponId>(i);
        return PrimaryWeaponId{};
    }
    bool Within(int32_t category, int32_t wider) const {
        for (; category >= 0 && static_cast<size_t>(category) < categories.size(); category = categories[static_cast<size_t>(category)].parent) if (category == wider) return true;
        return false;
    }
    // Whether an event of this kind counts for the criterion
    bool Fits(const TcCriterion& c, TcStat stat, int32_t x, int32_t y) const {
        if (c.stat != static_cast<int32_t>(stat) || (c.x >= 0 && !Within(x, c.x)) || (c.y >= 0 && !Within(y, c.y))) return false;
        return c.or_x.empty() || std::any_of(c.or_x.begin(), c.or_x.end(), [&](int32_t o) { return Within(x, o); });
    }
};

} // namespace turncoat

#pragma once

// How far the player has got in TC: points, ranks, awards, unlocks and the dog tags they have taken. It is told what happened
// in a match, compares that with TC's awards (core/tc_awards.h) and says what has been won. It knows nothing of the
// simulation and gives nothing back to it, so a match goes the same way with any career.

#include "../core/tc_match_hud.h"
#include "../core/tc_rules.h"

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace turncoat::sim {

class TcCareer {
public:
    struct Weapon { int32_t kills = 0, headshots = 0, fired = 0, hit = 0, seconds = 0; };
    // Somebody's pair of dog tags. Who changes theirs can lose both pairs.
    struct Taken { std::string name; TcDogTags tags{}; int32_t times = 0, last = 0; }; // last: of all takedowns

    // The rules have to outlive the career. Before the first call it only keeps what Read() was given.
    void Use(const TcRules* rules);

    // As text for career.txt: the points, then a line for everything else. Lines nobody knows are kept.
    void Read(const std::string& text);
    std::string Text();

    // --- What happens ---------------------------------------------------------------------------------------------
    void NewRound();
    void NewLife();
    void PlayAs(uint8_t cls) { cls_ = cls; }                                  // TcSoldierClass; some awards belong to one
    void Count(TcStat stat, int32_t x = -1, int32_t y = -1, int32_t amount = 1); // categories of TcAwards
    void Score(int32_t points, int32_t vehicle = -1);                         // points of the round; in what kind of vehicle (kTcVehicleClass)
    void SetPoints(int32_t points);                                           // for tests and demonstrations; gives nothing
    void TakeTags(const std::string& name, const TcDogTags& tags);
    bool FindSilentKnife(int year, bool christmas);                           // false: it has been on the shelf for long

    // What has been won since the last call, in order
    std::vector<TcReward> TakeNews();

    // --- How it stands --------------------------------------------------------------------------------------------
    int32_t Points() const { return points_; }
    uint32_t Rank() const { return RankOf(points_); }
    uint32_t RankOf(int32_t points) const { return RankOf(rules_, points); }
    int32_t PointsBefore(std::string_view name) const { return PointsBefore(rules_, name); }
    static uint32_t RankOf(const TcRules* rules, int32_t points);
    static int32_t PointsBefore(const TcRules* rules, std::string_view name); // what somebody else had already earned when they were met first
    float RankProgress() const;                                               // 0..1 of the way to the next rank
    int32_t ClassPoints(size_t cls) const { return cls < 4u ? class_points_[cls] : 0; }
    int32_t ClassStar(size_t cls) const;                                      // points for every service star of the class
    int32_t VehiclePoints(size_t kind) const { return kind < kTcVehicleClasses ? vehicle_points_[kind] : 0; }
    int32_t VehicleStar(size_t kind) const;
    int32_t Won(size_t award) const { return award < won_.size() ? won_[award] : 0; }
    int32_t WonInRound(size_t award) const { return award < round_won_.size() ? round_won_[award] : 0; }
    int32_t Counted(size_t award, size_t criterion) const;
    int32_t CountedBefore(size_t award, size_t criterion) const;              // Counted() when the round began
    bool MovedOn(size_t award) const;                                         // this round has brought it closer, or won it
    bool Begun(size_t award) const { return rules_ && award < won_.size() && begun(rules_->awards.awards[award]); } // it counts, or has been won
    int32_t Statistic(size_t i) const { return i < statistic_.size() ? statistic_[i] : 0; }
    const Weapon& WeaponRecord(int32_t category) const;
    const std::vector<TcReward>& RoundRewards() const { return round_; }     // everything won in this round, in order
    int32_t RoundFrom() const { return round_from_; }                         // Points() when the round began
    int32_t RoundFromClass(size_t cls) const { return cls < 4u ? round_from_class_[cls] : 0; }
    int32_t RoundFromVehicle(size_t kind) const { return kind < kTcVehicleClasses ? round_from_vehicle_[kind] : 0; }
    const TcRules* Rules() const { return rules_; }
    uint32_t Revision() const { return revision_; }                           // goes up with every change

    // --- Dog tags -------------------------------------------------------------------------------------------------
    const std::vector<Taken>& Tags() const { return tags_; }                  // the latest first
    int32_t TagCount() const { return tag_count_; }                           // all of them, the same ones again too
    int32_t TagCount(TcTagKind kind) const;
    int32_t RoundTags() const { return round_tags_; }                         // those of this round
    // The extra pair SILENT KNIFE, for the first takedown in the days of core/holiday.h; year 0 = not yet
    struct SilentKnife { int32_t year = 0; bool christmas = false; };
    SilentKnife HasSilentKnife() const;

    // --- Unlocks --------------------------------------------------------------------------------------------------
    // Without earning everything is there from the start. The progress is counted either way.
    void SetEarning(bool on) { earning_ = on; }
    bool Earning() const { return earning_; }
    // The way that leads to a thing soonest, nullptr if the player has it or nobody has to earn it.
    const TcUnlockWay* LockOn(TcUnlockKind kind, uint8_t value, uint8_t side) const;
    // The same for an attachment; place 0 = sight, 1 and 2 the others
    const TcUnlockWay* LockOnPart(int32_t weapon, size_t place, uint8_t value) const;
    // ... and for a camouflage pattern on a gun, 0 = none. Where TC gives it for an assignment, that is the way. Its files name none
    // for the others: here it is as many service stars with that gun instead.
    const TcUnlockWay* LockOnCamo(int32_t weapon, uint8_t pattern) const;
    int32_t Reached(const TcUnlockWay& w) const;                             // in the unit of w.need
    bool Has(size_t unlock) const { return unlock < has_.size() && has_[unlock] != 0u; }

private:
    const TcRules* rules_ = nullptr;
    std::map<std::string, std::vector<int32_t>> kept_;    // the text, while no rules say what it means
    int32_t points_ = 0;
    int32_t class_points_[4] = {};
    int32_t vehicle_points_[kTcVehicleClasses] = {};     // these and those of the classes are different points
    int32_t round_from_ = 0, round_from_class_[4] = {}, round_from_vehicle_[kTcVehicleClasses] = {};
    uint8_t cls_ = 0u;
    uint32_t revision_ = 0u;
    std::vector<int32_t> won_, round_won_;                // by award
    std::vector<size_t> first_;                           // of the award's criteria in count_
    std::vector<int32_t> count_, count_before_;           // by criterion; when the round began
    std::vector<int32_t> statistic_, life_statistic_;
    std::vector<Weapon> weapon_;                          // by category
    std::vector<TcUnlockWay> camo_ways_;                 // kTcGunCamos for each of them
    std::vector<uint8_t> has_;                            // by unlock
    std::vector<Taken> tags_;
    int32_t tag_count_ = 0, round_tags_ = 0;
    bool earning_ = false;
    std::vector<TcReward> news_, round_;

    void keep();
    void give(const TcReward& r);
    void earn(int32_t points);
    void check(size_t award);
    bool begun(const TcAward& a) const;
    bool finished(size_t award) const;
    void check_ways(TcUnlockWay::By by, int32_t of);
    void begin_round();
    void find_unlocked();
    void catch_up();
    const TcUnlockWay* soonest(size_t unlock) const;
};

} // namespace turncoat::sim

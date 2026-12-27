#include "tc_career.h"

#include "../core/game_state.h"

#include <algorithm>
#include <climits>
#include <cstdio>
#include <sstream>

namespace turncoat::sim {
namespace {

constexpr const char* kClassNames[4] = { "assault", "engineer", "support", "recon" };
// In the file the first number of a pair is its picture and so many more for the kind and for a human: a version that knows
// neither keeps them that way
constexpr uint32_t kTagKind = 1000u, kTagHuman = 10000u;
constexpr const char* kSilentKnife = "holiday silent_knife"; // a line, not a tag: versions without it keep it that way
// Whether everything before the assignments has been looked through (catch_up), and the patterns a gun has had since then
constexpr const char* kLookedThrough = "xpseen assignments";
constexpr const char* kPatterns = "xpcamo ";

// "stat 48.mwin.mgc.2": what a statistic counts, whatever its place in TC's list
std::string statistic_key(const TcAwards& a, const TcCriterion& c) {
    const auto code = [&](int32_t i) { return i < 0 ? std::string("-") : a.categories[static_cast<size_t>(i)].code; };
    return "stat " + std::to_string(c.stat) + "." + code(c.x) + "." + code(c.y) + "." + std::to_string(static_cast<int>(c.span));
}

} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// Storage
// ---------------------------------------------------------------------------------------------------------------------

void TcCareer::Read(const std::string& text) {
    const TcRules* rules = rules_;
    const bool earning = earning_;
    *this = TcCareer{};
    earning_ = earning;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::istringstream words(line);
        std::string kind, name;
        if (kept_.empty() && points_ == 0 && words >> points_) continue; // the first line is a number
        words.clear();
        words.str(line);
        words.seekg(0);
        if (!(words >> kind)) continue;
        if (kind == "tag") {
            Taken t;
            uint32_t left = 0u;
            if (words >> left >> t.tags.right >> t.times >> t.last && t.times > 0 && left < 2u * kTagHuman && left % kTagHuman < kTagKind * static_cast<uint32_t>(TcTagKind::Count) && std::getline(words >> std::ws, t.name)) {
                t.tags.left = static_cast<uint16_t>(left % kTagKind);
                t.tags.kind = static_cast<TcTagKind>(left % kTagHuman / kTagKind);
                t.tags.human = left >= kTagHuman;
                tags_.push_back(std::move(t));
            }
            continue;
        }
        if (!(words >> name)) continue;
        std::vector<int32_t>& v = kept_[kind + " " + name];
        for (int32_t n = 0; words >> n;) v.push_back(n);
    }
    points_ = std::max(0, points_);
    std::stable_sort(tags_.begin(), tags_.end(), [](const Taken& a, const Taken& b) { return a.last > b.last; });
    for (const Taken& t : tags_) tag_count_ += t.times;
    Use(rules);
}

// Everything the rules give a meaning to, under its name.
void TcCareer::keep() {
    if (!rules_) return;
    const TcAwards& a = rules_->awards;
    const auto put = [&](const std::string& key, std::vector<int32_t> v) {
        if (std::any_of(v.begin(), v.end(), [](int32_t n) { return n != 0; })) kept_[key] = std::move(v);
        else kept_.erase(key);
    };
    for (size_t c = 0u; c < 4u; ++c) put(std::string("class ") + kClassNames[c], { class_points_[c] });
    for (size_t v = 0u; v < kTcVehicleClasses; ++v) put(std::string("vehicle ") + kTcVehicleClass[v].bucket, { vehicle_points_[v] });
    for (size_t i = 0u; i < a.awards.size(); ++i) {
        put("won " + a.awards[i].code, { won_[i] });
        for (size_t k = 0u; k < a.awards[i].criteria.size(); ++k) {
            const TcSpan span = a.awards[i].criteria[k].span;
            if (span == TcSpan::Always || span == TcSpan::Highest) put("count " + a.awards[i].code + "." + std::to_string(k), { count_[first_[i] + k] });
        }
    }
    for (size_t i = 0u; i < a.statistics.size(); ++i) put(statistic_key(a, a.statistics[i]), { statistic_[i] });
    for (size_t i = 0u; i < a.categories.size(); ++i) {
        const Weapon& w = weapon_[i];
        put("weapon " + a.categories[i].code, { w.kills, w.headshots, w.fired, w.hit, w.seconds });
    }
}

std::string TcCareer::Text() {
    keep();
    std::string out = std::to_string(points_) + "\n";
    for (const auto& [key, values] : kept_) {
        out += key;
        for (const int32_t v : values) out += " " + std::to_string(v);
        out += "\n";
    }
    for (const Taken& t : tags_) {
        out += "tag " + std::to_string((t.tags.human ? kTagHuman : 0u) + static_cast<uint32_t>(t.tags.kind) * kTagKind + t.tags.left) + " " + std::to_string(t.tags.right) + " " + std::to_string(t.times) + " " + std::to_string(t.last) + " " + t.name + "\n";
    }
    return out;
}

void TcCareer::Use(const TcRules* rules) {
    keep();
    rules_ = rules;
    ++revision_;
    news_.clear();
    round_.clear();
    const TcAwards none, &a = rules_ ? rules_->awards : none;
    const auto get = [&](const std::string& key, size_t i = 0u) {
        const auto it = kept_.find(key);
        return it != kept_.end() && i < it->second.size() ? std::max(0, it->second[i]) : 0;
    };
    for (size_t c = 0u; c < 4u; ++c) class_points_[c] = get(std::string("class ") + kClassNames[c]);
    for (size_t v = 0u; v < kTcVehicleClasses; ++v) vehicle_points_[v] = get(std::string("vehicle ") + kTcVehicleClass[v].bucket);
    won_.assign(a.awards.size(), 0);
    round_won_.assign(a.awards.size(), 0);
    first_.assign(a.awards.size(), 0u);
    count_.clear();
    for (size_t i = 0u; i < a.awards.size(); ++i) {
        won_[i] = get("won " + a.awards[i].code);
        first_[i] = count_.size();
        for (size_t k = 0u; k < a.awards[i].criteria.size(); ++k) count_.push_back(get("count " + a.awards[i].code + "." + std::to_string(k)));
    }
    statistic_.assign(a.statistics.size(), 0);
    life_statistic_.assign(a.statistics.size(), 0);
    for (size_t i = 0u; i < a.statistics.size(); ++i) statistic_[i] = get(statistic_key(a, a.statistics[i]));
    weapon_.assign(a.categories.size(), {});
    camo_ways_.clear();
    for (size_t i = 0u; i < weapon_.size(); ++i) {
        for (int32_t p = 1; p <= kTcGunCamos; ++p) camo_ways_.push_back({ -1, TcUnlockWay::By::Kills, static_cast<int32_t>(i), 100 * p, 0 });
    }
    for (size_t i = 0u; i < a.categories.size(); ++i) {
        const std::string key = "weapon " + a.categories[i].code;
        weapon_[i] = { get(key, 0u), get(key, 1u), get(key, 2u), get(key, 3u), get(key, 4u) };
    }
    catch_up();
    find_unlocked();
    begin_round();
}

// A career from the time when no assignment gave a pattern and some assignments could not be won. What it has reached by the rules of
// that time it keeps, and what the records of its guns prove counts now. Nobody is told: it happened long ago.
void TcCareer::catch_up() {
    if (!rules_ || rules_->awards.empty() || kept_.count(kLookedThrough) != 0u) return;
    const TcAwards& a = rules_->awards;
    kept_[kLookedThrough] = { 1 };
    for (const TcUnlock& u : a.unlocks) {
        if (u.kind != TcUnlockKind::GunCamo || u.weapon < 0 || WeaponRecord(u.weapon).kills < 100 * u.value) continue;
        std::vector<int32_t>& had = kept_[kPatterns + a.categories[static_cast<size_t>(u.weapon)].code];
        had.resize(1u);
        had[0] |= 1 << u.value;
    }
    find_unlocked();
    // The records do not say in which class: what only counts for one of them starts at nothing
    const auto proven = [&](const TcCriterion& c) {
        const bool head = c.stat == static_cast<int32_t>(TcStat::Headshot);
        if (c.span != TcSpan::Always || (!head && (c.stat != static_cast<int32_t>(TcStat::KillWith) || c.y >= 0))) return 0;
        int32_t n = 0;
        for (size_t i = 0u; i < weapon_.size(); ++i) {
            const int32_t gun = static_cast<int32_t>(i);
            if (a.Fits(c, static_cast<TcStat>(c.stat), head ? -1 : gun, head ? gun : -1)) n += head ? weapon_[i].headshots : weapon_[i].kills;
        }
        return n;
    };
    std::vector<size_t> credited;
    for (size_t i = 0u; i < a.awards.size(); ++i) {
        const TcAward& w = a.awards[i];
        const auto first = count_.begin() + static_cast<std::ptrdiff_t>(first_[i]), last = first + static_cast<std::ptrdiff_t>(w.criteria.size());
        if (w.group != TcAwardGroup::Assignment || !w.possible || w.cls >= 0 || finished(i) || !begun(w) || std::any_of(first, last, [](int32_t n) { return n != 0; })) continue;
        std::transform(w.criteria.begin(), w.criteria.end(), first, proven);
        credited.push_back(i);
    }
    for (const size_t i : credited) check(i);
    std::fill(round_won_.begin(), round_won_.end(), 0);
    news_.clear();
    round_.clear();
}

void TcCareer::begin_round() {
    round_from_ = points_;
    count_before_ = count_;
    std::copy(std::begin(class_points_), std::end(class_points_), std::begin(round_from_class_));
    std::copy(std::begin(vehicle_points_), std::end(vehicle_points_), std::begin(round_from_vehicle_));
}

void TcCareer::SetPoints(int32_t points) {
    points_ = std::max(0, points);
    find_unlocked();
    begin_round();
    ++revision_;
}

// ---------------------------------------------------------------------------------------------------------------------
// What happens
// ---------------------------------------------------------------------------------------------------------------------

void TcCareer::TakeTags(const std::string& name, const TcDogTags& tags) {
    auto it = std::find_if(tags_.begin(), tags_.end(), [&](const Taken& t) { return t.tags.left == tags.left && t.tags.right == tags.right && t.tags.kind == tags.kind && t.tags.human == tags.human && t.name == name; });
    if (it == tags_.end()) it = tags_.insert(tags_.end(), Taken{ name, tags, 0, 0 });
    ++tag_count_;
    ++round_tags_;
    ++it->times;
    it->last = std::max(tag_count_, tags_.front().last + 1);
    std::rotate(tags_.begin(), it, it + 1);
    ++revision_;
}

bool TcCareer::FindSilentKnife(int year, bool christmas) {
    if (HasSilentKnife().year != 0) return false;
    kept_[kSilentKnife] = { year, christmas ? 1 : 0 };
    ++revision_;
    return true;
}

TcCareer::SilentKnife TcCareer::HasSilentKnife() const {
    const auto it = kept_.find(kSilentKnife);
    if (it == kept_.end() || it->second.size() < 2u) return {};
    return { it->second[0], it->second[1] != 0 };
}

int32_t TcCareer::TagCount(TcTagKind kind) const {
    int32_t n = 0;
    for (const Taken& t : tags_) n += t.tags.kind == kind ? t.times : 0;
    return n;
}

void TcCareer::NewRound() {
    round_tags_ = 0;
    if (!rules_) { begin_round(); return; }
    const TcAwards& a = rules_->awards;
    for (size_t i = 0u; i < a.awards.size(); ++i) {
        round_won_[i] = 0;
        for (size_t k = 0u; k < a.awards[i].criteria.size(); ++k) if (a.awards[i].criteria[k].span == TcSpan::Round) count_[first_[i] + k] = 0;
    }
    begin_round();
    round_.clear();
    NewLife();
}

void TcCareer::NewLife() {
    if (!rules_) return;
    const TcAwards& a = rules_->awards;
    for (size_t i = 0u; i < a.awards.size(); ++i) {
        for (size_t k = 0u; k < a.awards[i].criteria.size(); ++k) if (a.awards[i].criteria[k].span == TcSpan::Life) count_[first_[i] + k] = 0;
    }
    std::fill(life_statistic_.begin(), life_statistic_.end(), 0);
    ++revision_;
}

// The awards before it have been won, so that it counts at all.
bool TcCareer::begun(const TcAward& a) const {
    return a.from_start || std::all_of(a.after.begin(), a.after.end(), [&](const TcAward::After& d) { return won_[static_cast<size_t>(d.award)] >= d.times; });
}

bool TcCareer::finished(size_t award) const {
    const TcAward& a = rules_->awards.awards[award];
    return a.most > 0 && (a.per_round ? round_won_[award] : won_[award]) >= a.most;
}

// A server that makes up numbers must not turn an account over
static void more(int32_t& n, int32_t by) { n = static_cast<int32_t>(std::min<int64_t>(int64_t{ n } + by, 1000000000)); }

void TcCareer::Count(TcStat stat, int32_t x, int32_t y, int32_t amount) {
    if (!rules_ || amount <= 0) return;
    const TcAwards& a = rules_->awards;
    ++revision_;
    const auto add = [&](const TcCriterion& c, int32_t& n) {
        if (c.span == TcSpan::Highest) n = std::max(n, amount);
        else more(n, c.times ? 1 : amount);
    };
    for (size_t i = 0u; i < a.statistics.size(); ++i) {
        const TcCriterion& c = a.statistics[i];
        if (!a.Fits(c, stat, x, y)) continue;
        if (c.span != TcSpan::BestLife) { add(c, statistic_[i]); continue; }
        add(c, life_statistic_[i]);
        statistic_[i] = std::max(statistic_[i], life_statistic_[i]);
    }

    const int32_t gun = stat == TcStat::Headshot ? y : x;
    if (gun >= 0 && static_cast<size_t>(gun) < weapon_.size()) {
        Weapon& w = weapon_[static_cast<size_t>(gun)];
        if (stat == TcStat::KillWith) more(w.kills, amount);
        else if (stat == TcStat::Headshot) more(w.headshots, amount);
        else if (stat == TcStat::ShotsFired) more(w.fired, amount);
        else if (stat == TcStat::ShotsHit) more(w.hit, amount);
        else if (stat == TcStat::SecondsWith) more(w.seconds, amount);
        if (stat == TcStat::KillWith) check_ways(TcUnlockWay::By::Kills, gun);
    }

    for (size_t i = 0u; i < a.awards.size(); ++i) {
        const TcAward& w = a.awards[i];
        if (!w.possible || (w.cls >= 0 && w.cls != static_cast<int8_t>(cls_))) continue;
        bool counted = false;
        for (size_t k = 0u; k < w.criteria.size(); ++k) {
            if (!a.Fits(w.criteria[k], stat, x, y) || finished(i) || !begun(w)) continue;
            add(w.criteria[k], count_[first_[i] + k]);
            counted = true;
        }
        if (counted) check(i);
    }
}

// Gives an award as often as its criteria and the awards before it allow.
void TcCareer::check(size_t award) {
    const TcAwards& a = rules_->awards;
    const TcAward& w = a.awards[award];
    while (w.possible && !finished(award)) {
        const int32_t next = (w.per_round ? round_won_[award] : won_[award]) + 1;
        for (size_t k = 0u; k < w.criteria.size(); ++k) {
            if (w.criteria[k].possible && count_[first_[award] + k] / w.criteria[k].need < next) return;
        }
        for (const TcAward::After& d : w.after) if (won_[static_cast<size_t>(d.award)] / d.times < next) return;
        ++won_[award];
        ++round_won_[award];
        give({ TcRewardKind::Award, static_cast<int32_t>(award), won_[award], w.points });
        check_ways(TcUnlockWay::By::Award, static_cast<int32_t>(award));
        for (size_t i = 0u; i < a.awards.size(); ++i) {
            for (const TcAward::After& d : a.awards[i].after) if (d.award == static_cast<int32_t>(award)) { check(i); break; }
        }
        if (const int32_t c = TcAwards::At(a.award, award); c >= 0) Count(TcStat::GainAward, c);
    }
}

void TcCareer::give(const TcReward& r) {
    news_.push_back(r);
    round_.push_back(r);
    if (r.points > 0) earn(r.points);
}

// Points for the career: ranks and what comes with them.
void TcCareer::earn(int32_t points) {
    const uint32_t before = Rank();
    more(points_, points);
    for (uint32_t r = before + 1u; r <= Rank(); ++r) {
        give({ TcRewardKind::Rank, static_cast<int32_t>(r), 1, 0 });
        check_ways(TcUnlockWay::By::Rank, static_cast<int32_t>(r));
    }
    check_ways(TcUnlockWay::By::Coop, 0);
}

void TcCareer::Score(int32_t points, int32_t vehicle) {
    if (!rules_ || points <= 0) return;
    ++revision_;
    if (vehicle >= 0 && vehicle < static_cast<int32_t>(kTcVehicleClasses)) { // TC gives them to the vehicle and not to the class
        const size_t v = static_cast<size_t>(vehicle);
        more(vehicle_points_[v], points);
        earn(points);
        if (const int32_t star = VehicleStar(v); star > 0) Count(TcStat::HighestUnlock, TcAwards::At(rules_->awards.vehicle_score, v), -1, vehicle_points_[v] / star);
        return;
    }
    const size_t c = std::min<size_t>(cls_, 3u);
    more(class_points_[c], points);
    earn(points);
    check_ways(TcUnlockWay::By::Class, static_cast<int32_t>(c));
    // TC gives a service star of the class once its last unlock is reached, and another one each time that score is
    // reached again. The documents only say "highest unlock gained"; that it starts over is an assumption.
    if (const int32_t star = ClassStar(c); star > 0) Count(TcStat::HighestUnlock, TcAwards::At(rules_->awards.class_score, c), -1, class_points_[c] / star);
}

std::vector<TcReward> TcCareer::TakeNews() {
    std::vector<TcReward> out;
    out.swap(news_);
    return out;
}

// ---------------------------------------------------------------------------------------------------------------------
// How it stands
// ---------------------------------------------------------------------------------------------------------------------

uint32_t TcCareer::RankOf(const TcRules* rules, int32_t points) {
    uint32_t rank = 0u;
    if (rules) while (rank + 1u < rules->career.ranks.size() && rules->career.ranks[rank + 1u].points <= points) ++rank;
    return rank;
}

// It comes from the name, so that they have the same past wherever they are met. Most are beginners, and one in ten has been at it for
// far too long.
int32_t TcCareer::PointsBefore(const TcRules* rules, std::string_view name) {
    if (!rules || rules->career.ranks.size() < 2u) return 0;
    const std::vector<TcRank>& r = rules->career.ranks;
    uint32_t h = 2166136261u;
    for (const char c : name) h = (h ^ static_cast<uint8_t>(c)) * 16777619u;
    h = (h ^ (h >> 15u)) * 2246822519u;
    const float how = static_cast<float>(h >> 16u) / 65536.0f, more = static_cast<float>(h & 0xFFFFu) / 65536.0f;
    const float usual = std::min(how / 0.9f, 1.0f), addict = std::max(0.0f, (how - 0.9f) / 0.1f);
    const float rank = 1.0f + 43.0f * usual * usual + 101.0f * addict * addict;
    const size_t at = std::min(static_cast<size_t>(rank), r.size() - 1u);
    const int32_t next = at + 1u < r.size() ? r[at + 1u].points : r[at].points;
    return r[at].points + static_cast<int32_t>(more * static_cast<float>(next - r[at].points));
}

float TcCareer::RankProgress() const {
    if (!rules_ || rules_->career.ranks.empty()) return 0.0f;
    const std::vector<TcRank>& r = rules_->career.ranks;
    const uint32_t rank = Rank();
    if (rank + 1u >= r.size()) return 1.0f;
    return std::clamp(static_cast<float>(points_ - r[rank].points) / static_cast<float>(std::max(1, r[rank + 1u].points - r[rank].points)), 0.0f, 1.0f);
}

int32_t TcCareer::VehicleStar(size_t kind) const {
    int32_t last = 0;
    if (rules_ && kind < kTcVehicleClasses) for (const TcClassUnlock& u : rules_->career.vehicles[kind]) last = std::max(last, u.points);
    return last;
}

int32_t TcCareer::ClassStar(size_t cls) const {
    int32_t last = 0;
    if (rules_ && cls < 4u) for (const TcClassUnlock& u : rules_->career.classes[cls]) last = std::max(last, u.points);
    return last;
}

int32_t TcCareer::Counted(size_t award, size_t criterion) const {
    return award < first_.size() && criterion < rules_->awards.awards[award].criteria.size() ? count_[first_[award] + criterion] : 0;
}

int32_t TcCareer::CountedBefore(size_t award, size_t criterion) const {
    return award < first_.size() && criterion < rules_->awards.awards[award].criteria.size() ? count_before_[first_[award] + criterion] : 0;
}

bool TcCareer::MovedOn(size_t award) const {
    if (award >= first_.size()) return false;
    const std::vector<TcCriterion>& goals = rules_->awards.awards[award].criteria;
    for (size_t k = 0u; k < goals.size(); ++k) if (goals[k].possible && CountedBefore(award, k) < goals[k].need && Counted(award, k) > CountedBefore(award, k)) return true;
    return WonInRound(award) > 0;
}

const TcCareer::Weapon& TcCareer::WeaponRecord(int32_t category) const {
    static const Weapon none;
    return category >= 0 && static_cast<size_t>(category) < weapon_.size() ? weapon_[static_cast<size_t>(category)] : none;
}

// ---------------------------------------------------------------------------------------------------------------------
// Unlocks
// ---------------------------------------------------------------------------------------------------------------------

int32_t TcCareer::Reached(const TcUnlockWay& w) const {
    using By = TcUnlockWay::By;
    switch (w.by) {
    case By::Rank: return points_;
    case By::Class: return ClassPoints(static_cast<size_t>(w.of));
    // There are no co-op missions here. Every match is one with and against computer soldiers, so its points count for them.
    case By::Coop: return points_;
    case By::Kills: return WeaponRecord(w.of).kills;
    case By::Award: return Won(static_cast<size_t>(w.of));
    }
    return 0;
}

void TcCareer::find_unlocked() {
    has_.assign(rules_ ? rules_->awards.unlocks.size() : 0u, 0u);
    if (!rules_) return;
    const TcAwards& a = rules_->awards;
    for (const TcUnlockWay& w : a.ways) if (Reached(w) >= w.need) has_[static_cast<size_t>(w.unlock)] = 1u;
    for (size_t i = 0u; i < a.unlocks.size(); ++i) {
        const TcUnlock& u = a.unlocks[i];
        if (u.kind != TcUnlockKind::GunCamo || u.weapon < 0) continue;
        const auto had = kept_.find(kPatterns + a.categories[static_cast<size_t>(u.weapon)].code);
        if (had != kept_.end() && !had->second.empty() && ((had->second[0] >> u.value) & 1) != 0) has_[i] = 1u;
    }
}

// What has been reached by a rank, class, gun or award that has just moved on.
void TcCareer::check_ways(TcUnlockWay::By by, int32_t of) {
    const std::vector<TcUnlockWay>& ways = rules_->awards.ways;
    for (size_t i = 0u; i < ways.size(); ++i) {
        const TcUnlockWay& w = ways[i];
        if (w.by != by || w.of != of || has_[static_cast<size_t>(w.unlock)] != 0u || Reached(w) < w.need) continue;
        has_[static_cast<size_t>(w.unlock)] = 1u;
        give({ TcRewardKind::Unlock, w.unlock, 1, w.points, static_cast<int32_t>(i) });
    }
}

const TcUnlockWay* TcCareer::soonest(size_t unlock) const {
    const TcUnlockWay* best = nullptr;
    float share = -1.0f;
    if (Has(unlock)) return nullptr;
    for (const TcUnlockWay& w : rules_->awards.ways) {
        if (static_cast<size_t>(w.unlock) != unlock) continue;
        const float s = static_cast<float>(Reached(w)) / static_cast<float>(std::max(1, w.need));
        if (s <= share) continue;
        share = s;
        best = &w;
    }
    return best;
}

const TcUnlockWay* TcCareer::LockOn(TcUnlockKind kind, uint8_t value, uint8_t side) const {
    if (!rules_ || !earning_) return nullptr;
    const std::vector<TcUnlock>& u = rules_->awards.unlocks;
    for (size_t i = 0u; i < u.size(); ++i) {
        if (u[i].kind == kind && u[i].value == value && (u[i].side == 0u || u[i].side == side)) return soonest(i);
    }
    return nullptr;
}

const TcUnlockWay* TcCareer::LockOnPart(int32_t weapon, size_t place, uint8_t value) const {
    if (!rules_ || !earning_ || weapon < 0 || value == 0u) return nullptr;
    const std::vector<TcUnlock>& u = rules_->awards.unlocks;
    for (size_t i = 0u; i < u.size(); ++i) {
        if (u[i].weapon == weapon && value == (place == 0u ? u[i].optic : (place == 1u ? u[i].slot2 : u[i].slot3))) return soonest(i);
    }
    return nullptr;
}

const TcUnlockWay* TcCareer::LockOnCamo(int32_t weapon, uint8_t pattern) const {
    const size_t at = static_cast<size_t>(std::max(0, weapon)) * kTcGunCamos + pattern - 1u;
    if (!rules_ || !earning_ || weapon < 0 || pattern == 0u || pattern > kTcGunCamos || at >= camo_ways_.size()) return nullptr;
    const std::vector<TcUnlock>& u = rules_->awards.unlocks;
    for (size_t i = 0u; i < u.size(); ++i) if (u[i].kind == TcUnlockKind::GunCamo && u[i].weapon == weapon && u[i].value == pattern) return soonest(i);
    return Reached(camo_ways_[at]) < camo_ways_[at].need ? &camo_ways_[at] : nullptr;
}

} // namespace turncoat::sim

#include "tc_battlelog.h"

#include "tc_assignments.h"
#include "tc_battlelog_parts.h"
#include "tc_loading.h"

namespace turncoat::ui {

using namespace battlelog;
using sim::TcCareer;
using sim::TcPeople;

namespace {

const TcPeople* s_people = nullptr;

const char* TagsOf(int32_t n) { return n == 1 ? " PAIR" : " PAIRS"; }

} // namespace

void TcUsePeople(const TcPeople* people) { s_people = people; }
const TcPeople* TcPeopleInUse() { return s_people; }

int TcBattlelog::Shown() const {
    if (trail_.empty()) return 0;
    const View& v = trail_.back();
    if (v.beside) return v.page == Page::Soldiers ? 7 : 5;         // neither STATS nor SOLDIERS is about a single one
    const bool of_one = !v.who.empty() || v.battle >= 0;
    return static_cast<int>(v.page) + (of_one ? 4 : 0);
}

void TcBattlelog::OpenSoldier(const std::string& name) {
    next_.emplace();
    next_->who = name;
    if (const View& v = trail_.back(); v.page == Page::Soldiers && v.beside != name) next_->beside = v.beside;
}

void TcBattlelog::OpenBattle(size_t battle) {
    next_.emplace();
    next_->page = Page::Reports;
    next_->battle = static_cast<int>(battle);
}

void TcBattlelog::OpenChoice(const std::string& beside) {
    next_.emplace();
    next_->page = Page::Soldiers;
    next_->beside = beside;
    find_.clear();
    kind_ = 0u;
}

void TcBattlelog::Build(TcPen& p, const std::string& player, bool& own_keys) {
    static const TcPeople kNobody;
    people_ = s_people ? s_people : &kNobody;
    if (revision_ != people_->Revision()) {            // another round has been played: the reports are others now
        revision_ = people_->Revision();
        trail_.clear();
        ordered_.clear();
    }
    if (trail_.empty()) trail_.emplace_back();
    player_ = player;
    next_.reset();
    const bool wrote = typing_, deep = trail_.size() > 1u;

    View& v = trail_.back();
    switch (v.page) {
    case Page::Stats: Stats(p); break;
    case Page::Reports: v.battle < 0 ? Reports(p, v) : Report(p, v); break;
    case Page::Soldiers: Soldiers(p, v); break;
    default: v.beside ? Compare(p, v) : Profile(p, v); break;
    }

    // After the page: a click on a tab may be what ends the writing in it
    constexpr int kPages = static_cast<int>(Page::Count);
    const int on = static_cast<int>(trail_.front().page);
    int go = p.Tabs(kX, 139.0f, 640.0f, 34.0f, {"PROFILE", "STATS", "BATTLE REPORTS", "SOLDIERS"}, on, 20.0f);
    if (go < 0 && !deep && !wrote && p.in.step_x != 0) go = (on + p.in.step_x + kPages) % kPages;
    const bool back = deep && !wrote && (p.in.escape || p.in.backspace);
    if (go >= 0) {
        trail_.assign(1u, View{static_cast<Page>(go), {}, -1, {}});
        typing_ = false;
    } else if (deep && (p.Button(kRight - 130.0f, 139.0f, 130.0f, 34.0f, "BACK") || back)) {
        trail_.pop_back();
    } else if (next_) {
        typing_ = false;
        // Two others take the place of those before
        if (next_->page == Page::Profile && next_->beside) while (trail_.size() > 1u && trail_.back().beside) trail_.pop_back();
        trail_.push_back(std::move(*next_));
    }
    own_keys = wrote || typing_ || (deep && p.in.escape);
}

// ---------------------------------------------------------------------------------------------------------------------
// PROFILE
// ---------------------------------------------------------------------------------------------------------------------
namespace {

// What everybody can be measured by
struct Sheet {
    std::string name, more;
    uint32_t rank = 0u;
    int32_t points = 0, kills = 0, deaths = 0, score = 0, seconds = 0, won = 0, lost = 0, rounds = 0;
    int32_t headshots = 0, knifed = 0, tags = 0, best = 0, spy = 0;
    TcGunKills gun;                                               // the one with the most kills
    bool ai = false;
    std::string kind;                                              // "BOT", "HUMAN", "CLAUDE OPUS 5.6, MAX"; nothing for the player
};

// The class somebody has played the longest, -1 = none
int FavouriteClass(const int32_t (&of)[4]) {
    const int32_t* const most = std::max_element(std::begin(of), std::end(of));
    return *most > 0 ? static_cast<int>(most - of) : -1;
}

// The player's weapons, the most kills first
std::vector<TcGunKills> OwnGuns(const TcCareer& c) {
    std::vector<TcGunKills> guns;
    for (const bool gadgets : {false, true}) for (const std::string& code : GunCodes(gadgets)) guns.push_back({code, c.WeaponRecord(GunOf(code).category).kills});
    std::stable_sort(guns.begin(), guns.end(), [](const TcGunKills& a, const TcGunKills& b) { return a.kills > b.kills; });
    return guns;
}

// `who` empty: the player, whose career has counted for longer than there is a Battlelog
Sheet SheetOf(const TcPeople& people, const std::string& player, const std::string& who) {
    const TcCareer* const c = TcCareerInUse();
    const TcPeople::Person* const known = who.empty() ? &people.You() : people.Find(who);
    Sheet s;
    s.name = who.empty() ? player : NameOf(who);
    if (!known) return s;
    s.ai = known->mind == TcPlayedBy::Ai;
    if (!who.empty()) s.kind = s.ai ? UpperText(TcModelText(known->model, known->effort)) : known->mind == TcPlayedBy::Human ? "HUMAN" : "BOT";
    s.best = known->best_score;
    s.spy = known->spy_rounds;
    if (!who.empty()) {
        s.score = known->score;
        s.points = PointsOf(c, *known);
        s.rank = c ? c->RankOf(s.points) : 0u;
        s.kills = known->kills;
        s.deaths = known->deaths;
        s.seconds = OnTheField(*known);
        s.won = known->won;
        s.lost = known->lost;
        s.rounds = known->rounds;
        s.headshots = known->headshots;
        s.knifed = known->knifed;
        s.tags = known->tags;
        if (!known->guns.empty()) s.gun = known->guns[0];
        if (const int cls = FavouriteClass(known->class_s); cls >= 0) s.more = ClassName(static_cast<TcSoldierClass>(cls));
    } else if (c) {
        s.rank = c->Rank();
        s.points = c->Points();
        s.kills = Count(c, TcStat::Kill);
        s.deaths = Count(c, TcStat::Death);
        s.score = Score(*c);
        s.seconds = Count(c, TcStat::SecondsAs);
        s.won = Count(c, TcStat::RoundOver, "mwin");
        s.lost = Count(c, TcStat::RoundOver, "mlos");
        s.rounds = std::max(Count(c, TcStat::Rounds), known->rounds);
        s.headshots = Count(c, TcStat::Headshot);
        s.tags = c->TagCount();
        if (c->Rules()) {
            s.knifed = c->WeaponRecord(GunOf("wasK").category).kills;
            if (const std::vector<TcGunKills> guns = OwnGuns(*c); !guns.empty()) s.gun = guns[0];
        }
    }
    return s;
}

std::string RankText(const Sheet& s, const TcRules* rules, bool all = true) {
    std::string is = "RANK " + std::to_string(s.rank);
    for (const std::string& more : {RankTitle(rules, s.rank), all ? s.more : std::string{}}) if (!more.empty()) is += "   " + more;
    return is;
}

int64_t PerMinute(const Sheet& s) { return battlelog::PerMinute(s.score, s.seconds); }

// Beside a name that ends at `x`: who thinks for them, as far as `right`
void Kind(TcPen& p, const Sheet& s, float x, float right, float base, float size) {
    if (s.ai) p.AiMark(x + 15.0f, base - 9.5f, 8.4f);
    p.Bold(right, base, s.kind, size, s.ai ? TcLook::Ai : TcLook::Dim, 2, right - x - (s.ai ? 32.0f : 10.0f));
}

void Top(TcPen& p, const Sheet& s, const TcRules* rules) {
    constexpr float kH = 92.0f, kBarX = kX + 108.0f, kBarW = 430.0f;
    p.Panel(kX, kY, kW, kH);
    if (s.rank > 0u) RankPicture(p, s.rank, kX + 8.0f, kY + 2.0f, 88.0f);
    else p.Bold(kX + 52.0f, kY + 56.0f, "0", 40.0f, TcLook::Dim, 1);
    // The model of an AI player stands below its name, which is long enough
    const float room = kBarW - (s.ai ? 26.0f : 0.0f), high = p.NameSize(s.name, 28.0f, room);
    const std::string name = p.Fit(s.name, high, room);
    const float end = kBarX + p.Width(name, high, TcFace::MenuBold), kind = s.ai ? p.Width(s.kind, 15.0f, TcFace::MenuBold) + 16.0f : 0.0f;
    p.Bold(kBarX, kY + 31.0f, name, high);
    if (s.ai) {
        p.AiMark(end + 15.0f, kY + 20.5f, 8.4f);
        p.Bold(kBarX + kBarW, kY + 53.0f, s.kind, 15.0f, TcLook::Ai, 2);
    } else {
        Kind(p, s, end, kBarX + kBarW, kY + 30.0f, 15.0f);
    }
    std::string rank = RankText(s, rules);
    if (p.Width(rank, 16.0f, TcFace::MenuBold) > kBarW - kind) rank = RankText(s, rules, false);
    p.Bold(kBarX, kY + 53.0f, p.Fit(rank, 16.0f, kBarW - kind), 16.0f, TcLook::Orange);
    const int32_t from = rules && s.rank < rules->career.ranks.size() ? rules->career.ranks[s.rank].points : 0;
    const int32_t to = rules && s.rank + 1u < rules->career.ranks.size() ? rules->career.ranks[s.rank + 1u].points : 0;
    Bar(p, kBarX, kY + 61.0f, kBarW, 7.0f, to > from ? static_cast<float>(s.points - from) / static_cast<float>(to - from) : s.points > 0 ? 1.0f : 0.0f);
    p.Text(kBarX, kY + 84.0f, Num(s.points) + " POINTS", 13.0f, TcLook::Hud);
    if (to > from) p.Text(kBarX + kBarW, kY + 84.0f, Num(to - s.points) + " TO RANK " + std::to_string(s.rank + 1u), 13.0f, TcLook::Dim, 2);

    struct Big { const char* what; std::string n, more; };
    const Big big[4] = {
        {"KILLS / DEATHS", Ratio(s.kills, s.deaths), Num(s.kills) + " / " + Num(s.deaths)},
        {"SCORE PER MINUTE", PerMinute(s) >= 0 ? Num(PerMinute(s)) : "-", Num(s.score) + " IN ROUNDS"},
        {"WINS / LOSSES", Ratio(s.won, s.lost), Num(s.won) + " / " + Num(s.lost)},
        {"TIME PLAYED", TimeText(s.seconds), s.rounds == 1 ? "1 ROUND" : Num(s.rounds) + " ROUNDS"},
    };
    float x = kBarX + kBarW + 20.0f;
    const float w = (kRight - x) / 4.0f;
    for (const Big& b : big) {
        p.Rect(x, kY + 12.0f, 1.0f, kH - 24.0f, Rgb(170, 215, 240, 0.25f));
        const float mid = x + w * 0.5f;
        p.Text(mid, kY + 25.0f, b.what, 12.5f, TcLook::Dim, 1, w - 6.0f);
        const float size = std::min(30.0f, 30.0f * (w - 18.0f) / std::max(1.0f, p.Width(b.n, 30.0f, TcFace::MenuBold)));
        p.Bold(mid, kY + 59.0f, b.n, size, TcLook::Hud, 1);
        p.Text(mid, kY + 80.0f, b.more, 13.0f, TcLook::Dim, 1, w - 8.0f);
        x += w;
    }
}

void TopGuns(TcPen& p, float x, float y, float w, float h, float row, const std::vector<TcGunKills>& guns) {
    y += 26.0f;
    h -= 26.0f;
    if (guns.empty() || guns[0].kills <= 0) {
        Nothing(p, x, y, w, h, "NOTHING YET", "Kills count here, whatever they are made with.");
        return;
    }
    for (size_t i = 0u; i < guns.size() && row * static_cast<float>(i + 1u) <= h && guns[i].kills > 0; ++i, y += row) {
        const Gun& g = GunOf(guns[i].gun);
        const float mid = y + row * 0.5f;
        p.Persistence(g.picture, x + 8.0f, mid - 12.0f, 96.0f, 24.0f, Rgb(220, 239, 249));
        p.Bold(x + 112.0f, mid + 5.0f, p.Fit(g.name, 15.0f, w - 232.0f), 15.0f);
        p.Bold(x + w - 58.0f, mid + 5.5f, Num(guns[i].kills), 17.0f, TcLook::Hud, 2);
        if (g.star <= 0) continue;
        Stars(p, x + w - 10.0f, mid - 9.0f, guns[i].kills / g.star);
        Bar(p, x + 112.0f, y + row - 5.0f, w - 122.0f, 2.0f, static_cast<float>(guns[i].kills % g.star) / static_cast<float>(g.star));
    }
}

void ClassLine(TcPen& p, float x, float y, float w, float row, uint8_t cls, float share, const std::string& number, int32_t stars) {
    const TcSoldierClass c = static_cast<TcSoldierClass>(cls);
    const float mid = y + row * 0.5f;
    p.Picture(ClassPicture(c), x + 8.0f, mid - 15.0f, 30.0f, 30.0f);
    p.Bold(x + 46.0f, mid + 2.0f, ClassName(c), 15.0f);
    p.Bold(x + w - 58.0f, mid + 2.5f, number, 16.0f, TcLook::Hud, 2);
    Stars(p, x + w - 10.0f, mid - 12.0f, stars);
    Bar(p, x + 46.0f, mid + 8.0f, w - 56.0f, 4.0f, share);
}

// ---- What comes next ----

struct Ahead { const TcUnlock* what; const TcUnlockWay* way; int32_t have; float share; };

// What the player is closest to. Not more than two of one kind, or it would only be the sights of a single gun.
std::vector<Ahead> WhatComesNext(const TcCareer& c, size_t n) {
    std::vector<Ahead> all, out;
    const TcAwards& a = c.Rules()->awards;
    for (const TcUnlockWay& w : a.ways) {
        if (w.unlock < 0 || w.need <= 0 || w.by == TcUnlockWay::By::Coop || c.Has(static_cast<size_t>(w.unlock))) continue;
        const TcUnlock& u = a.unlocks[static_cast<size_t>(w.unlock)];
        const int32_t have = c.Reached(w);
        if (u.kind == TcUnlockKind::Camo || u.kind == TcUnlockKind::GunCamo || u.kind == TcUnlockKind::DogTag) continue; // nothing to fight with
        if (have < w.need && assets::TcUnlockUi(a, u, u.side).picture[0]) all.push_back({&u, &w, have, static_cast<float>(have) / static_cast<float>(w.need)});
    }
    // Of a career that has just begun, what points bring comes before the assignments
    const auto kind = [](const Ahead& x) { return x.way->by == TcUnlockWay::By::Class ? 0 : x.way->by == TcUnlockWay::By::Rank ? 1 : x.way->by == TcUnlockWay::By::Kills ? 2 : 3; };
    std::stable_sort(all.begin(), all.end(), [&](const Ahead& x, const Ahead& y) {
        return x.share != y.share ? x.share > y.share : kind(x) != kind(y) ? kind(x) < kind(y) : x.way->need < y.way->need;
    });
    for (const Ahead& one : all) {
        const auto alike = [&](const Ahead& o) { return o.way->by == one.way->by && (one.way->by == TcUnlockWay::By::Rank || o.way->of == one.way->of); };
        if (std::any_of(out.begin(), out.end(), [&](const Ahead& o) { return o.what == one.what; }) || std::count_if(out.begin(), out.end(), alike) >= 2) continue;
        out.push_back(one);
        if (out.size() >= n) break;
    }
    return out;
}

std::string WayText(const TcAwards& a, const TcUnlockWay& w) {
    switch (w.by) {
    case TcUnlockWay::By::Rank:  return "RANK " + std::to_string(w.of);
    case TcUnlockWay::By::Class: return ClassName(static_cast<TcSoldierClass>(w.of & 3));
    case TcUnlockWay::By::Kills: return "KILLS, " + (w.of >= 0 ? GunOf(a.categories[static_cast<size_t>(w.of)].code).name : std::string());
    default:                      return w.of >= 0 && static_cast<size_t>(w.of) < a.awards.size() ? UpperText(Txt(a.awards[static_cast<size_t>(w.of)].name.c_str(), "AWARD")) : "AWARD";
    }
}

// ---- What was won last ----

struct WonLast { std::string code; int64_t when; };                // the code as in TcRoundReport; 0 = before there were reports

std::vector<WonLast> LatestAwards(const TcCareer& c, const TcPeople& people, size_t n) {
    std::vector<WonLast> out;
    const auto add = [&](const std::string& code, int64_t when) {
        const bool rank = code.rfind("rank", 0) == 0;              // only the last promotion
        if (out.size() < n && std::none_of(out.begin(), out.end(), [&](const WonLast& w) { return w.code == code || (rank && w.code.rfind("rank", 0) == 0); })) out.push_back({code, when});
    };
    for (const TcPeople::Battle& b : people.Battles()) for (size_t i = b.awards.size(); i-- > 0u;) add(b.awards[i].gun, b.when);
    const std::vector<TcAward>& awards = c.Rules()->awards.awards;
    for (const TcAwardGroup g : {TcAwardGroup::Medal, TcAwardGroup::Assignment, TcAwardGroup::Star, TcAwardGroup::Ribbon}) {
        for (size_t i = 0u; i < awards.size(); ++i) if (awards[i].group == g && c.Won(i) > 0) add(awards[i].code, 0);
    }
    return out;
}

int32_t TimesWon(const TcCareer& c, const std::string& code) {
    const int32_t i = c.Rules()->awards.Award(code);
    return i >= 0 ? c.Won(static_cast<size_t>(i)) : 0;
}

} // namespace

void TcBattlelog::Profile(TcPen& p, View& v) {
    const TcCareer* c = TcCareerInUse();
    const TcRules* rules = c ? c->Rules() : nullptr;
    Top(p, SheetOf(*people_, player_, v.who), rules);
    constexpr float kBelow = kY + 92.0f + kGap;
    v.who.empty() ? OwnProfile(p, kBelow) : TheirProfile(p, v, kBelow);
    // Beside the place of BACK: the player goes next to whom they look at, and next to somebody they choose
    const bool known = v.who.empty() ? !people_->Everybody().empty() : people_->Find(v.who) != nullptr;
    if (!known || !p.Button(kRight - 266.0f, 139.0f, 130.0f, 34.0f, "COMPARE")) return;
    if (v.who.empty()) {
        OpenChoice(v.who);
    } else {
        OpenSoldier(v.who);
        next_->beside.emplace();
    }
}

// Two people line by line; of what can be better or worse, the better is the brighter one
void TcBattlelog::Compare(TcPen& p, const View& v) {
    constexpr float kHalf = (kW - kGap) * 0.5f, kTop = 78.0f, kMid = kX + kW * 0.5f, kRow = 26.0f;
    const TcCareer* const c = TcCareerInUse();
    const std::string who[2] = {*v.beside, v.who};
    Sheet s[2];
    for (int k = 0; k < 2; ++k) {
        s[k] = SheetOf(*people_, player_, who[k]);
        const float x = kX + (kHalf + kGap) * static_cast<float>(k);
        p.Panel(x, kY, kHalf, kTop);
        if (s[k].rank > 0u) RankPicture(p, s[k].rank, x + 6.0f, kY + 3.0f, 72.0f);
        const float room = kHalf - 98.0f - (s[k].ai ? p.Width(s[k].kind, 13.0f, TcFace::MenuBold) + 34.0f : 0.0f); // their names are long
        if (Link(p, x + 88.0f, kY + 32.0f, s[k].name, 24.0f, room, who[k].empty() ? TcLook::Orange : TcLook::Hud)) OpenSoldier(who[k]);
        Kind(p, s[k], x + 88.0f + std::min(room, p.Width(s[k].name, 24.0f, TcFace::MenuBold)), x + kHalf - 10.0f, kY + 31.0f, 13.0f);
        const TcRules* const rules = c ? c->Rules() : nullptr;
        std::string rank = RankText(s[k], rules);
        if (p.Width(rank, 14.0f, TcFace::MenuBold) > kHalf - 246.0f) rank = RankText(s[k], rules, false); // the button is in the way
        p.Bold(x + 88.0f, kY + 62.0f, p.Fit(rank, 14.0f, kHalf - 246.0f), 14.0f, TcLook::Orange);
        if (p.Button(x + kHalf - 148.0f, kY + kTop - 34.0f, 140.0f, 26.0f, "SOMEBODY ELSE", TcBtn::Normal, 14.0f)) OpenChoice(who[1 - k]);
    }

    struct Fact { const char* what; bool rated; double n[2]; std::string text[2]; };
    std::vector<Fact> facts;
    const auto add = [&](const char* what, bool rated, const auto& of, const auto& text) {
        facts.push_back({what, rated, {static_cast<double>(of(s[0])), static_cast<double>(of(s[1]))}, {text(s[0]), text(s[1])}});
    };
    const auto number = [&](const char* what, bool rated, int32_t Sheet::*of) { add(what, rated, [of](const Sheet& x) { return x.*of; }, [of](const Sheet& x) { return Num(x.*of); }); };
    const auto ratio = [&](const char* what, int32_t Sheet::*of, int32_t Sheet::*to) {
        add(what, true, [=](const Sheet& x) { return static_cast<double>(x.*of) / std::max(1, x.*to); }, [=](const Sheet& x) { return Ratio(x.*of, x.*to); });
    };
    number("SCORE", true, &Sheet::score);
    add("SCORE PER MINUTE", true, [](const Sheet& x) { return std::max<int64_t>(0, PerMinute(x)); }, [](const Sheet& x) { return PerMinute(x) >= 0 ? Num(PerMinute(x)) : "-"; });
    ratio("KILLS / DEATHS", &Sheet::kills, &Sheet::deaths);
    number("KILLS", true, &Sheet::kills);
    number("DEATHS", false, &Sheet::deaths);
    number("HEADSHOTS", true, &Sheet::headshots);
    number("KNIFE KILLS", true, &Sheet::knifed);
    number("DOG TAGS TAKEN", true, &Sheet::tags);
    ratio("WINS / LOSSES", &Sheet::won, &Sheet::lost);
    number("ROUNDS", false, &Sheet::rounds);
    add("TIME PLAYED", false, [](const Sheet& x) { return x.seconds; }, [](const Sheet& x) { return TimeText(x.seconds); });
    number("BEST ROUND", true, &Sheet::best);
    number("ROUNDS AS THE SPY", false, &Sheet::spy);
    add("MOST KILLS WITH", false, [](const Sheet& x) { return x.gun.kills; }, [](const Sheet& x) { return x.gun.kills > 0 ? GunOf(x.gun.gun).name + "   " + Num(x.gun.kills) : "-"; });
    // What two bots have done to each other, nobody counts
    if (const TcPeople::Person* const other = who[0].empty() != who[1].empty() ? people_->Find(who[0].empty() ? who[1] : who[0]) : nullptr) {
        const int32_t by_left = who[0].empty() ? other->by_you : other->of_you, by_right = who[0].empty() ? other->of_you : other->by_you;
        facts.push_back({"KILLED THE OTHER", true, {static_cast<double>(by_left), static_cast<double>(by_right)}, {Num(by_left), Num(by_right)}});
    }

    float y = kY + kTop + kGap;
    for (const Fact& f : facts) {
        p.Row(kX, y, kW, kRow - 2.0f, false, false);
        p.Text(kMid, y + 17.0f, f.what, 13.5f, TcLook::Dim, 1);
        const double most = std::max(f.n[0], f.n[1]);
        for (int k = 0; k < 2; ++k) {
            const bool less = f.rated && f.n[k] < f.n[1 - k];
            const float w = most > 0.0 ? 280.0f * static_cast<float>(f.n[k] / most) : 0.0f;
            p.Bold(k == 0 ? kMid - 90.0f : kMid + 90.0f, y + 17.5f, f.text[k], 16.0f, less ? TcLook::Dim : TcLook::Hud, k == 0 ? 2 : 0, 160.0f);
            p.Rect(k == 0 ? kMid - 256.0f - w : kMid + 256.0f, y + 9.0f, w, 6.0f, less ? Rgb(98, 112, 122, 0.75f) : Rgb(108, 178, 214));
        }
        y += kRow;
    }
}

void TcBattlelog::OwnProfile(TcPen& p, float y) {
    constexpr float kCol = (kW - 2.0f * kGap) / 3.0f, kHead = 26.0f;
    const float h1 = 186.0f, y2 = y + h1 + kGap, h2 = kEnd - y2;
    const float x1 = kX, x2 = kX + kCol + kGap, x3 = x2 + kCol + kGap;
    const TcCareer* c = TcCareerInUse();
    const TcRules* rules = c ? c->Rules() : nullptr;
    const auto to = [&](Page page) { trail_.assign(1u, View{page, {}, -1, {}}); }; // a title leads to the page about it

    const std::vector<TcGunKills> guns = rules ? OwnGuns(*c) : std::vector<TcGunKills>{};
    const bool to_stats = Box(p, x1, y, kCol, h1, "TOP GUNS", {}, true);
    TopGuns(p, x1, y, kCol, h1, 32.0f, guns);

    Box(p, x2, y, kCol, h1, "CLASSES");
    for (uint8_t k = 0u; k < 4u; ++k) {
        const int32_t points = c ? c->ClassPoints(k) : 0, star = c ? c->ClassStar(k) : 0;
        ClassLine(p, x2, y + kHead + 40.0f * static_cast<float>(k), kCol, 40.0f, k, star > 0 ? static_cast<float>(points % star) / static_cast<float>(star) : 0.0f, Num(points), star > 0 ? points / star : 0);
    }

    Box(p, x3, y, kCol, h1, "NEXT UNLOCKS", c && rules && !c->Earning() ? "ALL OPEN ALREADY" : "");
    const TcAssignmentSum missions = rules ? TcSumOfAssignments(*c) : TcAssignmentSum{};
    const size_t lines = missions.all > 0 ? 3u : 4u;                       // the last one is for the assignments
    const std::vector<Ahead> ahead = rules ? WhatComesNext(*c, lines) : std::vector<Ahead>{};
    if (ahead.empty()) Nothing(p, x3, y + kHead, kCol, 40.0f * static_cast<float>(lines), "NOTHING LEFT TO UNLOCK");
    for (size_t i = 0u; i < ahead.size(); ++i) {
        const Ahead& a = ahead[i];
        const TcUiName ui = assets::TcUnlockUi(rules->awards, *a.what, a.what->side);
        const float ty = y + kHead + 40.0f * static_cast<float>(i);
        const std::string need = Num(a.have) + " / " + Num(a.way->need);
        const float nw = p.Width(need, 13.0f);
        p.Persistence(ui.picture, x3 + 8.0f, ty + 8.0f, 96.0f, 24.0f, Rgb(220, 239, 249));
        p.Bold(x3 + 112.0f, ty + 17.0f, p.Fit(NameOfItem(ui), 14.0f, kCol - 122.0f), 14.0f);
        p.Text(x3 + 112.0f, ty + 31.0f, p.Fit(WayText(rules->awards, *a.way), 12.0f, kCol - 130.0f - nw, TcFace::MenuMedium), 12.0f, TcLook::Dim);
        p.Text(x3 + kCol - 10.0f, ty + 31.0f, need, 13.0f, TcLook::Hud, 2);
        Bar(p, x3 + 112.0f, ty + 34.0f, kCol - 122.0f, 3.0f, a.share);
    }
    if (missions.all > 0) {
        const float ty = y + kHead + 120.0f;
        const TcAward* const next = missions.next < rules->awards.awards.size() ? &rules->awards.awards[missions.next] : nullptr;
        const float share = next ? TcAssignmentShare(*c, missions.next) : 1.0f;
        p.Rect(x3, ty, kCol, 40.0f, Rgb(90, 140, 168, 0.18f));
        p.Persistence(next ? next->image.c_str() : "", x3 + 8.0f, ty + 8.0f, 96.0f, 24.0f);
        p.Bold(x3 + 112.0f, ty + 17.0f, p.Fit(Txt("ID_M_ASSIGNMENTS", "ASSIGNMENTS") + std::string("  ") + Num(missions.won) + " OF " + Num(missions.all), 14.0f, kCol - 122.0f), 14.0f);
        p.Text(x3 + 112.0f, ty + 31.0f, p.Fit(next ? "NEXT: " + UpperText(Txt(next->name.c_str(), next->code.c_str())) : std::string("ALL OF THEM WON"), 12.0f, kCol - 162.0f, TcFace::MenuMedium), 12.0f, TcLook::Dim);
        p.Text(x3 + kCol - 10.0f, ty + 31.0f, Percent(share, 1.0), 13.0f, TcLook::Hud, 2);
        Bar(p, x3 + 112.0f, ty + 34.0f, kCol - 122.0f, 3.0f, share);
    }

    int won = 0;
    if (rules) for (size_t i = 0u; i < rules->awards.awards.size(); ++i) {
        const TcAwardGroup g = rules->awards.awards[i].group;
        if (g == TcAwardGroup::Ribbon || g == TcAwardGroup::Medal) won += c->Won(i);
    }
    Box(p, x1, y2, kCol, h2, "LATEST AWARDS", won > 0 ? Num(won) + " IN ALL" : "");
    const std::vector<WonLast> awards = rules ? LatestAwards(*c, *people_, 6u) : std::vector<WonLast>{};
    if (awards.empty()) Nothing(p, x1, y2 + kHead, kCol, h2 - kHead, "NOTHING YET", "Ribbons, medals and service stars are won in every round.");
    const float cell = kCol / 3.0f, high = (h2 - kHead) * 0.5f;
    for (size_t i = 0u; i < awards.size(); ++i) {
        const float ax = x1 + cell * static_cast<float>(i % 3u), ay = y2 + kHead + high * static_cast<float>(i / 3u);
        const std::string name = Award(p, awards[i].code, TimesWon(*c, awards[i].code), ax + 3.0f, ay + 1.0f, cell - 6.0f, high - 18.0f);
        p.Bold(ax + cell * 0.5f, ay + high - 5.0f, name, 11.0f, TcLook::Hud, 1, cell - 6.0f);
    }

    const std::vector<TcCareer::Taken> none;
    const std::vector<TcCareer::Taken>& tags = c ? c->Tags() : none;
    Box(p, x2, y2, kCol, h2, "LATEST DOG TAGS", tags.empty() ? "" : Num(c->TagCount()) + TagsOf(c->TagCount()));
    if (tags.empty()) Nothing(p, x2, y2 + kHead, kCol, h2 - kHead, "NOTHING YET", "Whoever you take down with the knife from behind leaves you their dog tags.");
    const float half = kCol * 0.5f;
    for (size_t i = 0u; i < std::min<size_t>(tags.size(), 4u); ++i) {
        const float tx = x2 + half * static_cast<float>(i % 2u), ty = y2 + kHead + high * static_cast<float>(i / 2u);
        constexpr float kSize = 0.34f;
        p.DogTags(tx + half * 0.5f - 225.0f * kSize, ty + 5.0f, kSize, tags[i].tags, tags[i].name);
        const TcPeople::Person* const owner = people_->Find(tags[i].name);
        const bool ai = owner && owner->mind == TcPlayedBy::Ai;
        const float room = half - (ai ? 34.0f : 16.0f), size = p.NameSize(tags[i].name, 12.5f, room);
        const std::string name = p.Fit(tags[i].name, size, room);
        const float wide = p.Width(name, size, TcFace::MenuBold), nx = tx + (half - wide) * 0.5f;
        if (ai) p.AiMark(nx + wide + 10.0f, ty + high - 8.5f, 5.6f);
        if (Link(p, nx, ty + high - 4.0f, name, size, room, tags[i].tags.kind != TcTagKind::Plain ? TcLook::Spy : TcLook::Hud) && owner) OpenSoldier(owner->Key());
    }

    const std::vector<TcPeople::Battle>& battles = people_->Battles();
    const bool to_reports = Box(p, x3, y2, kCol, h2, "BATTLE REPORTS", {}, true);
    if (battles.empty()) Nothing(p, x3, y2 + kHead, kCol, h2 - kHead, "NOTHING YET", "Every round on a map of Turncoat is reported here.");
    const float row = (h2 - kHead) / 5.0f;
    for (size_t i = 0u; i < std::min<size_t>(battles.size(), 5u); ++i) {
        const TcPeople::Battle& b = battles[i];
        const Result r = ResultFor(b, b.team);
        const float ty = y2 + kHead + row * static_cast<float>(i);
        const bool hot = p.Hot(x3, ty, kCol, row - 1.0f);
        p.Row(x3, ty, kCol, row - 1.0f, false, hot);
        p.Bar(x3, ty, 5.0f, row - 1.0f, r.bar);
        const TcPeople::Row* const me = b.You();
        const std::string did = me ? Num(me->kills) + " / " + Num(me->deaths) : "";
        p.Bold(x3 + 14.0f, ty + row * 0.5f, p.Fit(MapTitle(b.mod, b.map), 14.0f, kCol - 150.0f), 14.0f);
        p.Text(x3 + 14.0f, ty + row * 0.5f + 13.0f, p.Fit(ModeTitle(b.mode, true), 12.0f, kCol - 150.0f, TcFace::MenuMedium), 12.0f, TcLook::Dim);
        p.Bold(x3 + kCol - 10.0f, ty + row * 0.5f, did, 14.0f, TcLook::Hud, 2);
        p.Text(x3 + kCol - 10.0f, ty + row * 0.5f + 13.0f, Ago(b.when), 12.0f, TcLook::Dim, 2);
        if (hot && p.in.lmb_clicked) OpenBattle(i);
    }
    if (to_stats) to(Page::Stats);
    if (to_reports) to(Page::Reports);
}

void TcBattlelog::TheirProfile(TcPen& p, View& v, float y) {
    const TcPeople::Person* const who = people_->Find(v.who);
    if (!who) {
        p.Panel(kX, y, kW, kEnd - y);
        Nothing(p, kX, y, kW, kEnd - y, "NOTHING IS KNOWN ABOUT THEM", "They were in one of the last rounds, but nobody kept count for them.");
        return;
    }

    // You and them
    constexpr float kBand = 84.0f, kHead = 26.0f;
    const TcCareer* c = TcCareerInUse();
    int32_t worst = 0, most = 0;
    for (const TcPeople::Person& o : people_->Everybody()) {
        worst = std::max(worst, o.of_you);
        most = std::max(most, o.by_you);
    }
    const char* const role = who->of_you >= 3 && who->of_you == worst ? "YOUR NEMESIS" : who->by_you >= 3 && who->by_you == most ? "YOUR FAVOURITE PREY" : "";
    Box(p, kX, y, kW, kBand, "YOU AND THEM", role);
    struct Fact { const char* what; std::string n; float w; };
    const Fact facts[] = {
        {"YOU KILLED THEM", Num(who->by_you), 126.0f}, {"THEY KILLED YOU", Num(who->of_you), 126.0f},
        {"THEIR TAGS, TAKEN BY YOU", Num(who->tags_by_you), 172.0f}, {"YOUR TAGS, TAKEN BY THEM", Num(who->tags_of_you), 172.0f},
        {"ROUNDS ON YOUR SIDE", Num(who->with_you) + " OF " + Num(who->rounds), 146.0f}, {"MET FIRST", DayText(who->first), 118.0f}, {"MET LAST", Ago(who->last), 130.0f},
    };
    float x = kX;
    for (const Fact& f : facts) {
        p.Text(x + f.w * 0.5f, y + kHead + 18.0f, f.what, 12.0f, TcLook::Dim, 1, f.w - 6.0f);
        p.Bold(x + f.w * 0.5f, y + kHead + 44.0f, f.n, x + 1.0f < kX + 590.0f ? 24.0f : 17.0f, TcLook::Hud, 1, f.w - 8.0f);
        x += f.w;
    }
    if (c) {                                                       // the pair in the player's collection
        const auto it = std::find_if(c->Tags().begin(), c->Tags().end(), [&](const TcCareer::Taken& t) { return t.name == who->name; });
        if (it != c->Tags().end()) p.DogTags(kRight - 98.0f, y + kHead + 9.0f, 0.2f, it->tags, it->name);
    }

    constexpr float kCol = (kW - 2.0f * kGap) / 3.0f, kH1 = 158.0f;
    const float y1 = y + kBand + kGap, y2 = y1 + kH1 + kGap, h2 = kEnd - y2;
    const float x2 = kX + kCol + kGap, x3 = x2 + kCol + kGap;
    Box(p, kX, y1, kCol, kH1, "TOP GUNS");
    TopGuns(p, kX, y1, kCol, kH1, 33.0f, who->guns);

    Box(p, x2, y1, kCol, kH1, "CLASSES", "TIME");
    const int32_t all = std::max(1, OnTheField(*who));
    for (uint8_t k = 0u; k < 4u; ++k) {
        ClassLine(p, x2, y1 + kHead + 33.0f * static_cast<float>(k), kCol, 33.0f, k, static_cast<float>(who->class_s[k]) / static_cast<float>(all), TimeText(who->class_s[k]), 0);
    }

    Box(p, x3, y1, kCol, kH1, "NUMBERS");
    const std::pair<const char*, std::string> numbers[] = {
        {"HEADSHOTS", Num(who->headshots)}, {"KNIFE KILLS", Num(who->knifed)}, {"DOG TAGS TAKEN", Num(who->tags)},
        {"BEST ROUND", Num(who->best_score) + " POINTS, " + Num(who->best_kills) + " KILLS"},
        {"ROUNDS AS THE SPY", Num(who->spy_rounds)}, {"KNIFED AS THE SPY", Num(who->spy_knifed)},
    };
    float ny = y1 + kHead + 16.0f;
    for (const auto& [what, n] : numbers) {
        p.Text(x3 + 10.0f, ny, what, 13.5f, TcLook::Dim);
        p.Bold(x3 + kCol - 10.0f, ny, n, 14.0f, TcLook::Hud, 2);
        ny += 21.5f;
    }

    // The rounds both were in
    struct Met { size_t battle; uint32_t place; };
    std::vector<Met> met;
    const std::vector<TcPeople::Battle>& battles = people_->Battles();
    for (size_t i = 0u; i < battles.size(); ++i) {
        const auto& rows = battles[i].rows;
        const auto it = std::find_if(rows.begin(), rows.end(), [&](const TcPeople::Row& r) { return !r.you() && r.Key() == who->Key(); });
        if (it != rows.end()) met.push_back({i, static_cast<uint32_t>(it - rows.begin()) + 1u});
    }
    static constexpr Head kHeads[] = {{"ROUNDS YOU BOTH WERE IN", 250.0f, true}, {"MODE", 190.0f, true}, {"WHEN", 150.0f, true}, {"FOR THEM", 110.0f, true},
                                      {"PLACE", 70.0f, false}, {"SCORE", 90.0f, false}, {"KILLS / DEATHS", 114.0f, false}, {"YOURS", 114.0f, false}};
    Heads(p, nullptr, kX, y2, kHeads, std::size(kHeads));
    const int opened = Lines(p, v.list, kX, y2 + kHead, kW, h2 - kHead, 26.0f, static_cast<int>(met.size()), true, [&](int i, float top) {
        const Met& m = met[static_cast<size_t>(i)];
        const TcPeople::Battle& b = battles[m.battle];
        const TcPeople::Row &r = b.rows[m.place - 1u], *me = b.You();
        const Result to = ResultFor(b, r.team);
        const float base = top + 17.5f;
        Cell(p, kHeads, kX, 0u, base, MapTitle(b.mod, b.map));
        Cell(p, kHeads, kX, 1u, base, ModeTitle(b.mode, true), TcLook::Dim);
        Cell(p, kHeads, kX, 2u, base, Ago(b.when), TcLook::Dim);
        Cell(p, kHeads, kX, 3u, base, to.text, to.look);
        Cell(p, kHeads, kX, 4u, base, Num(m.place));
        Cell(p, kHeads, kX, 5u, base, Num(r.score));
        Cell(p, kHeads, kX, 6u, base, Num(r.kills) + " / " + Num(r.deaths));
        if (me) Cell(p, kHeads, kX, 7u, base, Num(me->kills) + " / " + Num(me->deaths), TcLook::Orange);
    });
    if (met.empty()) Nothing(p, kX, y2 + kHead, kW, h2 - kHead, "LONG AGO", "None of the last fifty rounds.");
    if (opened >= 0) OpenBattle(met[static_cast<size_t>(opened)].battle);
}

} // namespace turncoat::ui

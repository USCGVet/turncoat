// The pages of the Battlelog that are made of lists: STATS, BATTLE REPORTS, SOLDIERS

#include "tc_battlelog_parts.h"
#include "tc_loading.h"

#include <functional>
#include <numeric>

namespace turncoat::ui {

using namespace battlelog;
using sim::TcCareer;
using sim::TcPeople;

namespace {

constexpr float kHead = 26.0f;                                     // the titles above a list

// -1, 0 or 1, as sorting by a column wants it
template <class T>
int Order(const T& a, const T& b) { return a < b ? -1 : b < a ? 1 : 0; }
int Order(const std::string& a, const std::string& b) {
    const size_t n = std::min(a.size(), b.size());
    for (size_t i = 0u; i < n; ++i) {
        const int x = std::tolower(static_cast<unsigned char>(a[i])), y = std::tolower(static_cast<unsigned char>(b[i]));
        if (x != y) return x < y ? -1 : 1;
    }
    return a.size() < b.size() ? -1 : a.size() > b.size() ? 1 : 0;
}

double Per(double a, double b) { return b > 0.0 ? a / b : 0.0; }

} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// STATS
// ---------------------------------------------------------------------------------------------------------------------
namespace {

constexpr float kTableX = kX + 178.0f, kTableW = kRight - kTableX;

struct Line { const char* what; std::string n; };

void Overview(TcPen& p, const TcCareer* c) {
    const auto num = [&](TcStat stat, std::string_view x = {}, TcSpan span = TcSpan::Always) { return Num(Count(c, stat, x, {}, span)); };
    const int32_t longest = Count(c, TcStat::HeadshotDistance, {}, {}, TcSpan::Highest);
    const int32_t shots = Count(c, TcStat::ShotsFired), hits = Count(c, TcStat::ShotsHit), won = Count(c, TcStat::RoundOver, "mwin"), lost = Count(c, TcStat::RoundOver, "mlos");
    const Line left[] = {
        {"KILLS", num(TcStat::Kill)}, {"DEATHS", num(TcStat::Death)}, {"KILLS / DEATHS", Ratio(Count(c, TcStat::Kill), Count(c, TcStat::Death))},
        {"KILL ASSISTS", num(TcStat::KillAssist)}, {"HEADSHOTS", num(TcStat::Headshot)},
        {"LONGEST HEADSHOT", longest > 0 ? Num(longest) + " M" : "-"}, {"BEST KILL STREAK", num(TcStat::Kill, {}, TcSpan::BestLife)},
        {"SHOTS FIRED", Num(shots)}, {"SHOTS THAT HIT", Num(hits)}, {"ACCURACY", Percent(hits, shots)},
        {"AVENGER KILLS", num(TcStat::Avenger)}, {"SAVIOR KILLS", num(TcStat::Savior)}, {"SUPPRESSION ASSISTS", num(TcStat::SuppressionAssist)},
        {"DOG TAGS TAKEN", num(TcStat::DogTag)}, {"VEHICLES DESTROYED", num(TcStat::Destroy, "vA")},
    };
    const Line right[] = {
        {"ROUNDS", num(TcStat::Rounds)}, {"WON", Num(won)}, {"LOST", Num(lost)}, {"WINS / LOSSES", Ratio(won, lost)},
        {"TIME ON THE FIELD", TimeText(Count(c, TcStat::SecondsAs))}, {"LONGEST LIFE", TimeText(Count(c, TcStat::SecondsAs, {}, {}, TcSpan::BestLife))},
        {"BEST OF THE ROUND", num(TcStat::ScorePlace, "fip")}, {"IN THE BEST SQUAD", num(TcStat::BestSquad)},
        {"FLAGS TAKEN", num(TcStat::CaptureFlag)}, {"FLAGS DEFENDED", num(TcStat::DefendFlag)},
        {"M-COMS DESTROYED", num(TcStat::DestroyCrate)}, {"M-COMS DEFENDED", num(TcStat::DefendCrate)},
        {"COMRADES REVIVED", num(TcStat::Revive)}, {"COMRADES HEALED", num(TcStat::Heal)}, {"COMRADES RESUPPLIED", num(TcStat::Resupply)},
    };
    const float w = (kTableW - kGap) * 0.5f, row = (kEnd - kY - kHead) / static_cast<float>(std::size(left));
    Box(p, kTableX, kY, w, kEnd - kY, "IN A FIGHT");
    Box(p, kTableX + w + kGap, kY, w, kEnd - kY, "IN A ROUND");
    const auto lines = [&](const Line* of, size_t n, float x) {
        for (size_t i = 0u; i < n; ++i) {
            const float y = kY + kHead + row * static_cast<float>(i);
            if (i % 2u == 1u) p.Rect(x, y, w, row, Rgb(170, 215, 240, 0.05f));
            p.Text(x + 12.0f, y + row * 0.5f + 5.5f, of[i].what, 15.0f, TcLook::Dim);
            p.Bold(x + w - 12.0f, y + row * 0.5f + 6.0f, of[i].n, 17.0f, TcLook::Hud, 2);
        }
    };
    lines(left, std::size(left), kTableX);
    lines(right, std::size(right), kTableX + w + kGap);
}

} // namespace

void TcBattlelog::Stats(TcPen& p) {
    static constexpr const char* kParts[] = {"OVERVIEW", "GUNS", "GADGETS", "VEHICLES", "MODES AND MAPS", "THE SPY"};
    constexpr int kCount = static_cast<int>(std::size(kParts));
    for (int i = 0; i < kCount; ++i) {
        const float y = kY + 38.0f * static_cast<float>(i);
        const bool hot = p.Hot(kX, y, 170.0f, 36.0f);
        p.Row(kX, y, 170.0f, 36.0f, i == part_, hot);
        p.Bold(kX + 12.0f, y + 24.0f, kParts[i], 17.0f, TcLook::Hud, 0, 150.0f);
        if (hot && p.in.lmb_clicked) part_ = i;
    }
    switch (part_) {
    case 1: Guns(p, false); break;
    case 2: Guns(p, true); break;
    case 3: Vehicles(p); break;
    case 4: Modes(p); break;
    case 5: Spy(p); break;
    default: Overview(p, TcCareerInUse()); break;
    }
}

void TcBattlelog::Guns(TcPen& p, bool gadgets) {
    static constexpr Head kGuns[] = {{"GUN", 252.0f, true}, {"KIND", 126.0f, true}, {"KILLS", 74.0f, false}, {"PER MINUTE", 96.0f, false}, {"HEADSHOTS", 92.0f, false},
                                     {"SHOTS", 80.0f, false}, {"ACCURACY", 90.0f, false}, {"TIME", 100.0f, false}};
    static constexpr Head kGadgets[] = {{"GADGET", 330.0f, true}, {"KIND", 200.0f, true}, {"KILLS", 110.0f, false}, {"USED", 130.0f, false}, {"TIME", 140.0f, false}};
    struct Used { const Gun* gun; const TcCareer::Weapon* w; };
    std::vector<Used> used;
    if (const TcCareer* c = TcCareerInUse(); c && c->Rules()) {
        for (const std::string& code : GunCodes(gadgets)) {
            const Gun& g = GunOf(code);
            const TcCareer::Weapon& w = c->WeaponRecord(g.category);
            if (w.kills > 0 || w.fired > 0 || w.seconds > 0) used.push_back({&g, &w});
        }
    }
    List& list = tables_[gadgets ? 1 : 0];
    if (list.sort < 0) list.sort = 2;                              // by kills
    // The column of the one table that stands for the same as a column of the other
    const int by = !gadgets ? list.sort : list.sort == 3 ? 5 : list.sort == 4 ? 7 : list.sort;
    std::stable_sort(used.begin(), used.end(), [&](const Used& a, const Used& b) {
        int d = 0;
        switch (by) {
        case 0: d = Order(a.gun->name, b.gun->name); break;
        case 1: d = Order(std::string(a.gun->kind), std::string(b.gun->kind)); break;
        case 3: d = Order(Per(a.w->kills, a.w->seconds), Per(b.w->kills, b.w->seconds)); break;
        case 4: d = Order(a.w->headshots, b.w->headshots); break;
        case 5: d = Order(a.w->fired, b.w->fired); break;
        case 6: d = Order(Per(a.w->hit, a.w->fired), Per(b.w->hit, b.w->fired)); break;
        case 7: d = Order(a.w->seconds, b.w->seconds); break;
        default: d = Order(a.w->kills, b.w->kills); break;
        }
        return list.up ? d < 0 : d > 0;
    });
    const auto lines = [&](const auto& heads) {
        Heads(p, &list, kTableX, kY, heads, std::size(heads));
        Lines(p, list, kTableX, kY + kHead, kTableW, kEnd - kY - kHead, 34.0f, static_cast<int>(used.size()), false, [&](int i, float top) {
            const Gun& g = *used[static_cast<size_t>(i)].gun;
            const TcCareer::Weapon& w = *used[static_cast<size_t>(i)].w;
            const float base = top + 21.0f;
            p.Persistence(g.picture, kTableX + 6.0f, top + 4.0f, 96.0f, 24.0f, Rgb(220, 239, 249));
            Cell(p, heads, kTableX, 0u, base, g.name, TcLook::Hud, 15.0f, 98.0f);
            Cell(p, heads, kTableX, 1u, base, g.kind, TcLook::Dim);
            Cell(p, heads, kTableX, 2u, base, Num(w.kills));
            if (gadgets) {
                Cell(p, heads, kTableX, 3u, base, w.fired > 0 ? Num(w.fired) : "-");
                Cell(p, heads, kTableX, 4u, base, TimeText(w.seconds));
                return;
            }
            Cell(p, heads, kTableX, 3u, base, Ratio(w.kills, w.seconds / 60.0));
            Cell(p, heads, kTableX, 4u, base, Num(w.headshots));
            Cell(p, heads, kTableX, 5u, base, Num(w.fired));
            Cell(p, heads, kTableX, 6u, base, Percent(w.hit, w.fired));
            Cell(p, heads, kTableX, 7u, base, TimeText(w.seconds));
        });
    };
    if (gadgets) lines(kGadgets);
    else lines(kGuns);
    if (used.empty()) Nothing(p, kTableX, kY + kHead, kTableW, kEnd - kY - kHead, gadgets ? "NOTHING USED YET" : "NOT A SHOT FIRED YET", "What you carry on the maps of Turncoat is counted here.");
}

void TcBattlelog::Vehicles(TcPen& p) {
    const int32_t gone = Count(TcCareerInUse(), TcStat::Destroy, "vA");
    Box(p, kTableX, kY, kTableW, kEnd - kY, "VEHICLES", gone > 0 ? Num(gone) + " DESTROYED" : "");
    Nothing(p, kTableX, kY + kHead, kTableW, kEnd - kY - kHead, "NOTHING DRIVEN YET", "Nobody can drive or fly anything on the maps of Turncoat that are here so far.");
}

void TcBattlelog::Modes(TcPen& p) {
    static constexpr Head kHeads[2][9] = {
        {{"MODE", 236.0f, true}, {"ROUNDS", 80.0f, false}, {"WON", 66.0f, false}, {"LOST", 66.0f, false}, {"W / L", 74.0f, false}, {"SCORE", 104.0f, false}, {"PER MINUTE", 100.0f, false}, {"K / D", 74.0f, false}, {"TIME", 110.0f, false}},
        {{"MAP", 236.0f, true}, {"ROUNDS", 80.0f, false}, {"WON", 66.0f, false}, {"LOST", 66.0f, false}, {"W / L", 74.0f, false}, {"SCORE", 104.0f, false}, {"PER MINUTE", 100.0f, false}, {"K / D", 74.0f, false}, {"TIME", 110.0f, false}}};
    constexpr float kRow = 28.0f;
    // What was played before there was a Battlelog is in the career, but nobody knows where that was
    const int32_t missing = Count(TcCareerInUse(), TcStat::Rounds) - people_->You().rounds;
    const float end = missing > 0 ? kEnd - 24.0f : kEnd, h = (end - kY - kGap) * 0.5f;
    for (int part = 0; part < 2; ++part) {
        const std::vector<TcPeople::Tally>& of = part == 0 ? people_->Modes() : people_->Maps();
        std::vector<const TcPeople::Tally*> rows;
        for (const TcPeople::Tally& t : of) rows.push_back(&t);
        std::stable_sort(rows.begin(), rows.end(), [](const auto* a, const auto* b) { return a->rounds > b->rounds; });
        const float y = kY + (h + kGap) * static_cast<float>(part);
        const Head (&heads)[9] = kHeads[part];
        Heads(p, nullptr, kTableX, y, heads, std::size(heads));
        List still;
        Lines(p, still, kTableX, y + kHead, kTableW, h - kHead, kRow, static_cast<int>(rows.size()), false, [&](int i, float top) {
            const TcPeople::Tally& t = *rows[static_cast<size_t>(i)];
            const float base = top + 18.5f;
            GameMode mode = GameMode::Conquest;
            (void)GameModeFromText(t.of, mode);
            Cell(p, heads, kTableX, 0u, base, part == 0 ? ModeTitle(mode, true) : MapTitle("TC", t.of));
            Cell(p, heads, kTableX, 1u, base, Num(t.rounds));
            Cell(p, heads, kTableX, 2u, base, Num(t.won));
            Cell(p, heads, kTableX, 3u, base, Num(t.lost));
            Cell(p, heads, kTableX, 4u, base, Ratio(t.won, t.lost));
            Cell(p, heads, kTableX, 5u, base, Num(t.score));
            Cell(p, heads, kTableX, 6u, base, t.seconds >= 60 ? Num(static_cast<int64_t>(t.score) * 60 / t.seconds) : "-");
            Cell(p, heads, kTableX, 7u, base, Ratio(t.kills, t.deaths));
            Cell(p, heads, kTableX, 8u, base, TimeText(t.seconds));
        });
        if (rows.empty()) Nothing(p, kTableX, y + kHead, kTableW, h - kHead, "NO ROUND PLAYED YET");
    }
    if (missing > 0) {
        p.Text(kTableX + 9.0f, kEnd - 6.0f, Num(missing) + (missing == 1 ? " round was" : " rounds were") + " played before anybody wrote down where.", 14.0f, TcLook::Dim);
    }
}

void TcBattlelog::Spy(TcPen& p) {
    const TcCareer* c = TcCareerInUse();
    const TcPeople::Person& you = people_->You();
    constexpr float kH = 96.0f;
    const Line big[] = {
        {"ROUNDS AS THE SPY", Num(you.spy_rounds)}, {"TIME AS THE SPY", TimeText(you.spy_s)}, {"KNIFED AS THE SPY", Num(you.spy_knifed)},
        {"SPIES' DOG TAGS", Num(c ? c->TagCount(TcTagKind::Spy) + c->TagCount(TcTagKind::SpyBySpy) : 0)}, {"SPY VERSUS SPY", Num(c ? c->TagCount(TcTagKind::SpyBySpy) : 0)},
    };
    Box(p, kTableX, kY, kTableW, kHead + kH, "BEHIND THEIR LINES");
    const float w = kTableW / static_cast<float>(std::size(big));
    for (size_t i = 0u; i < std::size(big); ++i) {
        const float mid = kTableX + w * (static_cast<float>(i) + 0.5f);
        p.Text(mid, kY + kHead + 28.0f, big[i].what, 14.0f, TcLook::Dim, 1, w - 8.0f);
        p.Bold(mid, kY + kHead + 68.0f, big[i].n, 32.0f, i > 2u ? TcLook::Spy : TcLook::Hud, 1, w - 8.0f);
    }

    // The others who have done it
    std::vector<const TcPeople::Person*> spies;
    for (const TcPeople::Person& o : people_->Everybody()) if (o.spy_rounds > 0) spies.push_back(&o);
    std::stable_sort(spies.begin(), spies.end(), [](const auto* a, const auto* b) { return a->spy_knifed != b->spy_knifed ? a->spy_knifed > b->spy_knifed : a->spy_s > b->spy_s; });
    if (spies.size() > 100u) spies.resize(100u);
    static constexpr Head kHeads[] = {{"OTHER SPIES", 330.0f, true}, {"KNIFED AS THE SPY", 170.0f, false}, {"ROUNDS AS THE SPY", 170.0f, false}, {"TIME AS THE SPY", 240.0f, false}};
    const float y = kY + kHead + kH + kGap;
    Heads(p, nullptr, kTableX, y, kHeads, std::size(kHeads));
    const int opened = Lines(p, trail_.back().list, kTableX, y + kHead, kTableW, kEnd - y - kHead, 26.0f, static_cast<int>(spies.size()), true, [&](int i, float top) {
        const TcPeople::Person& o = *spies[static_cast<size_t>(i)];
        const float base = top + 17.5f;
        Cell(p, kHeads, kTableX, 0u, base, o.name);
        const float mark = kTableX + 9.0f + p.Width(o.name, 15.0f), after = mark + WhoMark(p, o.mind, mark, top + 12.0f) + 5.0f;
        if (o.mind == TcPlayedBy::Ai) p.Text(after, base, UpperText(TcModelText(o.model, o.effort)), 12.0f, TcLook::Ai, 0, kTableX + kHeads[0].w - after);
        Cell(p, kHeads, kTableX, 1u, base, Num(o.spy_knifed));
        Cell(p, kHeads, kTableX, 2u, base, Num(o.spy_rounds));
        Cell(p, kHeads, kTableX, 3u, base, TimeText(o.spy_s));
    });
    if (spies.empty()) Nothing(p, kTableX, y + kHead, kTableW, kEnd - y - kHead, "NOBODY YET", "Each side can send one soldier in the clothes of the other.");
    if (opened >= 0) OpenSoldier(spies[static_cast<size_t>(opened)]->Key());
}

// ---------------------------------------------------------------------------------------------------------------------
// BATTLE REPORTS
// ---------------------------------------------------------------------------------------------------------------------
void TcBattlelog::Reports(TcPen& p, View& v) {
    static constexpr Head kHeads[] = {{"WHEN", 160.0f, true}, {"RESULT", 116.0f, true}, {"MAP", 230.0f, true}, {"MODE", 196.0f, true}, {"LENGTH", 90.0f, false},
                                      {"PLACE", 70.0f, false}, {"SCORE", 96.0f, false}, {"KILLS", 65.0f, false}, {"DEATHS", 65.0f, false}};
    const std::vector<TcPeople::Battle>& battles = people_->Battles();
    static const TcPeople::Row kNone{};
    std::vector<size_t> order(battles.size());
    std::iota(order.begin(), order.end(), size_t{0u});
    if (v.list.sort < 0) v.list.sort = 0;                          // the latest first, as they are kept
    if (v.list.sort != 0 || v.list.up) {
        std::stable_sort(order.begin(), order.end(), [&](size_t i, size_t k) {
            const TcPeople::Battle &a = battles[i], &b = battles[k];
            const TcPeople::Row &x = a.You() ? *a.You() : kNone, &y = b.You() ? *b.You() : kNone;
            int d = 0;
            switch (v.list.sort) {
            case 1: d = Order(ResultFor(a, a.team).worth, ResultFor(b, b.team).worth); break;
            case 2: d = Order(MapTitle(a.mod, a.map), MapTitle(b.mod, b.map)); break;
            case 3: d = Order(ModeTitle(a.mode, true), ModeTitle(b.mode, true)); break;
            case 4: d = Order(a.seconds, b.seconds); break;
            case 5: d = Order(a.place, b.place); break;
            case 6: d = Order(x.score, y.score); break;
            case 7: d = Order(x.kills, y.kills); break;
            case 8: d = Order(x.deaths, y.deaths); break;
            default: d = Order(a.when, b.when); break;
            }
            return v.list.up ? d < 0 : d > 0;
        });
    }
    Heads(p, &v.list, kX, kY, kHeads, std::size(kHeads));
    const int opened = Lines(p, v.list, kX, kY + kHead, kW, kEnd - kY - kHead, 32.0f, static_cast<int>(order.size()), true, [&](int i, float top) {
        const TcPeople::Battle& b = battles[order[static_cast<size_t>(i)]];
        const TcPeople::Row& me = b.You() ? *b.You() : kNone;
        const Result r = ResultFor(b, b.team);
        const float base = top + 20.5f;
        p.Bar(kX, top, 4.0f, 30.0f, r.bar);
        Cell(p, kHeads, kX, 0u, base, Ago(b.when), TcLook::Dim);
        Cell(p, kHeads, kX, 1u, base, r.text, r.look);
        Cell(p, kHeads, kX, 2u, base, MapTitle(b.mod, b.map));
        Cell(p, kHeads, kX, 3u, base, ModeTitle(b.mode, true));
        Cell(p, kHeads, kX, 4u, base, ClockText(static_cast<float>(b.seconds)));
        Cell(p, kHeads, kX, 5u, base, b.place > 0u ? Num(b.place) : "-");
        Cell(p, kHeads, kX, 6u, base, Num(me.score));
        Cell(p, kHeads, kX, 7u, base, Num(me.kills));
        Cell(p, kHeads, kX, 8u, base, Num(me.deaths));
    });
    if (battles.empty()) Nothing(p, kX, kY + kHead, kW, kEnd - kY - kHead, "NO BATTLE YET", "Every round on a map of Turncoat is reported here, the last fifty are kept.");
    if (opened >= 0) OpenBattle(order[static_cast<size_t>(opened)]);
}

void TcBattlelog::Report(TcPen& p, View& v) {
    if (static_cast<size_t>(v.battle) >= people_->Battles().size()) return;
    const TcPeople::Battle& b = people_->Battles()[static_cast<size_t>(v.battle)];
    const Result res = ResultFor(b, b.team);
    constexpr float kTopH = 104.0f, kPicture = 236.0f;
    p.Panel(kX, kY, kW, kTopH);
    p.Rect(kX, kY, kPicture, kTopH, Rgb(28, 38, 45, 0.95f));
    p.Cover(MapPicture(b.mod, b.map, false), kX, kY, kPicture, kTopH);
    p.Bar(kX + kPicture, kY, 5.0f, kTopH, res.bar);
    const float x = kX + kPicture + 18.0f;
    p.Bold(x, kY + 28.0f, p.Fit(MapTitle(b.mod, b.map), 24.0f, 330.0f), 24.0f);
    p.Bold(x, kY + 48.0f, ModeTitle(b.mode, true), 15.0f, TcLook::Dim, 0, 330.0f);
    p.Text(x, kY + 70.0f, DayText(b.when) + ",  " + ClockText(static_cast<float>(b.seconds)) + " LONG", 14.0f, TcLook::Hud, 0, 330.0f);
    if (!b.best_squad.empty()) p.Text(x, kY + 90.0f, "BEST SQUAD: " + b.best_squad, 14.0f, TcLook::Hud, 0, 330.0f);
    p.Bold(kX + 700.0f, kY + 40.0f, res.text, 28.0f, res.look, 1, 200.0f);
    if (const TcPeople::Row* const me = b.You()) {
        p.Text(kX + 700.0f, kY + 64.0f, "PLACE " + Num(b.place) + " OF " + Num(static_cast<int64_t>(b.rows.size())), 14.0f, TcLook::Hud, 1, 200.0f);
        p.Text(kX + 700.0f, kY + 84.0f, Num(me->score) + " POINTS,  " + Num(me->kills) + " / " + Num(me->deaths), 14.0f, TcLook::Orange, 1, 200.0f);
    }
    // What the player has won in it, the last first: as many pictures as there is room for
    constexpr size_t kAcross = 5u;
    const float ax = kX + 806.0f, aw = kRight - ax - 6.0f, across = aw / static_cast<float>(kAcross);
    const size_t shown = std::min(b.awards.size(), 2u * kAcross);
    const float high = shown > kAcross ? 34.0f : 60.0f;
    std::string told;
    for (size_t i = 0u; i < shown; ++i) {
        const TcGunKills& a = b.awards[b.awards.size() - 1u - i];
        const float sx = ax + across * static_cast<float>(i % kAcross), sy = kY + 8.0f + (high + 2.0f) * static_cast<float>(i / kAcross);
        const std::string name = Award(p, a.gun, a.kills, sx, sy, across - 2.0f, high);
        if (told.empty() || p.Over(sx, sy, across, high)) told = name;
    }
    p.Text(ax, kY + 95.0f, p.Fit(shown > 0u ? told : "NOTHING WON", 13.0f, aw, TcFace::MenuMedium), 13.0f, shown > 0u ? TcLook::Hud : TcLook::Dim);

    // The score board: the two sides beside each other, or everybody in one list if there were more
    std::vector<uint8_t> sides;
    for (const TcPeople::Row& r : b.rows) if (std::find(sides.begin(), sides.end(), r.team) == sides.end()) sides.push_back(r.team);
    std::sort(sides.begin(), sides.end(), [&](uint8_t s, uint8_t t) { return (s == b.team) != (t == b.team) ? s == b.team : s < t; }); // the player's own first
    const size_t lists = sides.size() == 2u ? 2u : 1u;
    constexpr float kRow = 21.0f;
    const float y = kY + kTopH + kGap, w = lists == 2u ? (kW - 12.0f - kGap) * 0.5f : kW - 12.0f, top = y + kHead + 18.0f, h = kEnd - top;
    std::vector<size_t> of[2];
    for (size_t i = 0u; i < b.rows.size(); ++i) of[lists == 2u && b.rows[i].team == sides[1] ? 1 : 0].push_back(i);
    const float all = kRow * static_cast<float>(std::max(of[0].size(), of[1].size()));
    p.Rect(kX, y + kHead, kW, kEnd - y - kHead, Rgb(6, 10, 13, 0.55f));
    v.list.scroll += static_cast<float>(p.in.step_y) * kRow * 3.0f;
    Scroll(p, v.list.scroll, kX, top, kW, h, all, kRow * 3.0f);
    const bool inside = p.my >= top && p.my < top + h;
    for (size_t k = 0u; k < lists; ++k) {
        const float lx = kX + (w + kGap) * static_cast<float>(k), right = lx + w;
        const bool two = lists == 2u;
        const uint8_t team = two ? sides[k] : uint8_t{0u};
        p.Bar(lx, y, w, kHead, !two ? TcBar::Teal : team == b.team ? TcBar::Friend : TcBar::Enemy);
        p.Bold(lx + 10.0f, y + 18.5f, two ? std::string(TeamName(team)) + (b.over && b.winner == team ? "   WINNER" : "") : std::string("EVERYBODY"), 16.0f);
        if (two) p.Bold(right - 10.0f, y + 18.5f, b.results[team == 2u ? 1 : 0] > 0 ? Num(b.results[team == 2u ? 1 : 0]) : "", 16.0f, TcLook::Hud, 2);
        const float score_x = right - 116.0f, kills_x = right - 64.0f, deaths_x = right - 12.0f, squad_x = right - 268.0f;
        for (const auto& [at, name, align] : {std::tuple{lx + 58.0f, "SOLDIER", 0}, std::tuple{squad_x, "SQUAD", 0}, std::tuple{score_x, "SCORE", 2}, std::tuple{kills_x, "KILLS", 2}, std::tuple{deaths_x, "DEATHS", 2}}) {
            p.Text(at, y + kHead + 13.5f, name, 12.0f, TcLook::Dim, align);
        }
        p.Clip(lx, top, w, h);
        for (size_t i = static_cast<size_t>(v.list.scroll / kRow); i < of[k].size(); ++i) {
            const float ry = top + kRow * static_cast<float>(i) - v.list.scroll, base = ry + 15.0f;
            if (ry >= top + h) break;
            const TcPeople::Row& r = b.rows[of[k][i]];
            const TcLook look = r.you() ? TcLook::Orange : TcLook::Hud;
            p.Rect(lx, ry, w, kRow - 1.0f, r.you() ? Rgb(251, 146, 43, 0.22f) : i % 2u == 0u ? Rgb(170, 215, 240, 0.09f) : Rgb(170, 215, 240, 0.04f));
            p.Text(lx + 28.0f, base, std::to_string(i + 1u), 13.0f, TcLook::Dim, 2);
            p.IconIn(SmallClassIcon(r.cls), lx + 34.0f, ry + 1.0f, 18.0f, 18.0f);
            const float size = p.NameSize(r.you() ? player_ : r.name, 14.0f, squad_x - lx - 82.0f);
            const std::string name = p.Fit(r.you() ? player_ : r.name, size, squad_x - lx - 82.0f);
            const float end = lx + 58.0f + p.Width(name, size, TcFace::MenuBold);
            const bool hot = inside && p.Hot(lx, ry, w, kRow - 1.0f);
            p.Bold(lx + 58.0f, base, name, size, look);
            if (hot) p.Rect(lx + 58.0f, base + 2.5f, end - lx - 58.0f, 1.0f, Rgb(255, 255, 255, 0.85f));
            if (hot && p.in.lmb_clicked) OpenSoldier(r.Key());
            if (r.spy) p.SpyMark(end + 13.0f, ry + 10.0f, 1.0f);
            WhoMark(p, r.mind, end + (r.spy ? 24.0f : 2.0f), ry + 10.0f);
            p.Text(squad_x, base, SquadLabel(r.squad), 13.0f, TcLook::Dim, 0, 84.0f);
            p.Text(score_x, base, Num(r.score), 14.0f, look, 2);
            p.Text(kills_x, base, Num(r.kills), 14.0f, look, 2);
            p.Text(deaths_x, base, Num(r.deaths), 14.0f, look, 2);
        }
        p.Unclip();
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// SOLDIERS
// ---------------------------------------------------------------------------------------------------------------------
namespace {

constexpr float kBestW = 286.0f, kListW = kW - kBestW - kGap;
enum class By : uint8_t { Name, Model, Rank, Score, PerMinute, Ratio, Knifed, Rounds, Last, KilledYou, YouKilled };
constexpr Head kSoldiers[] = {{"SOLDIER", 212.0f, true}, {"RANK", 58.0f, false}, {"SCORE", 92.0f, false}, {"K / D", 64.0f, false}, {"ROUNDS", 78.0f, false},
                              {"MET LAST", 100.0f, false}, {"KILLED YOU", 92.0f, false}, {"YOU KILLED", 98.0f, false}};
constexpr By kSoldiersBy[] = {By::Name, By::Rank, By::Score, By::Ratio, By::Rounds, By::Last, By::KilledYou, By::YouKilled};
// Only the AI players: which model does how well, and at what effort
constexpr Head kModels[] = {{"AI PLAYER", 218.0f, true}, {"MODEL, EFFORT", 166.0f, true}, {"RANK", 52.0f, false}, {"SCORE", 78.0f, false}, {"A MINUTE", 82.0f, false},
                            {"K / D", 56.0f, false}, {"KNIFED", 68.0f, false}, {"ROUNDS", 74.0f, false}};
constexpr By kModelsBy[] = {By::Name, By::Model, By::Rank, By::Score, By::PerMinute, By::Ratio, By::Knifed, By::Rounds};
static_assert(std::size(kSoldiers) == std::size(kSoldiersBy) && std::size(kModels) == std::size(kModelsBy));

} // namespace

void TcBattlelog::Soldiers(TcPen& p, View& v) {
    const std::vector<TcPeople::Person>& all = people_->Everybody();
    const TcCareer* c = TcCareerInUse();

    // Who is looked for
    constexpr float kBoxW = 300.0f, kLine = 32.0f;
    const bool hot = p.Hot(kX, kY, kBoxW, kLine - 2.0f), searched = typing_ && p.in.enter;
    if (typing_) {
        const char l = p.in.typed_char;
        if (p.in.backspace && !find_.empty()) find_.pop_back();
        if (l > ' ' && l < 127 && find_.size() < 23u) find_.push_back(l);
        if (p.in.escape) {
            find_.clear();
            typing_ = false;
        }
        if (p.in.enter || (p.in.lmb_clicked && !hot)) typing_ = false;
    } else if (hot && p.in.lmb_clicked) {
        typing_ = true;
    }
    p.Row(kX, kY, kBoxW, kLine - 2.0f, typing_, hot);
    const bool line = typing_ && std::fmod(p.ctx.time_sec, 1.0f) < 0.6f;
    if (find_.empty() && !typing_) p.Text(kX + 10.0f, kY + 20.5f, "LOOK FOR A SOLDIER", 15.0f, TcLook::Dim);
    else p.Bold(kX + 10.0f, kY + 21.0f, find_ + (line ? "|" : ""), 17.0f, TcLook::Hud, 0, kBoxW - 20.0f);
    // And of which kind; ALL ends the search as well
    static constexpr std::pair<const char*, float> kKinds[] = {{"ALL", 48.0f}, {"PEOPLE", 72.0f}, {"AI", 42.0f}, {"BOTS", 56.0f}};
    float kx = kX + kBoxW + 6.0f;
    for (uint8_t k = 0u; k < 4u; ++k) {
        const auto& [word, kw] = kKinds[k];
        const bool on = k == kind_ && (k != 0u || find_.empty() || typing_), over = p.Hot(kx, kY, kw, kLine - 2.0f);
        p.Row(kx, kY, kw, kLine - 2.0f, on, over);
        p.Bold(kx + kw * 0.5f, kY + 20.5f, word, 15.0f, on ? TcLook::Hud : k == 2u ? TcLook::Ai : TcLook::Dim, 1);
        if (over && p.in.lmb_clicked) {
            if (k != kind_) v.list = {};
            if (k == 0u) find_.clear();
            kind_ = k;
        }
        kx += kw + 2.0f;
    }
    const bool models = kind_ == 2u;
    const By* const by = models ? kModelsBy : kSoldiersBy;

    if (v.list.sort < 0) v.list.sort = models ? 3 : 2;             // the best first
    const std::string wanted = find_ + "\n" + std::to_string(kind_) + " " + std::to_string(v.list.sort) + (v.list.up ? "u" : "d");
    if (wanted != ordered_) {
        ordered_ = wanted;
        order_.clear();
        const std::string part = UpperText(find_);
        constexpr TcPlayedBy kOnly[] = {TcPlayedBy::Count, TcPlayedBy::Human, TcPlayedBy::Ai, TcPlayedBy::Bot};
        for (uint32_t i = 0u; i < all.size(); ++i) {
            if (kind_ != 0u && all[i].mind != kOnly[kind_]) continue;
            if (part.empty() || UpperText(all[i].name).find(part) != std::string::npos || UpperText(all[i].model).find(part) != std::string::npos) order_.push_back(i);
        }
        const List list = v.list;
        const By key = by[static_cast<size_t>(list.sort)];
        std::stable_sort(order_.begin(), order_.end(), [&](uint32_t i, uint32_t k) {
            const TcPeople::Person &a = all[i], &b = all[k];
            int d = 0;
            switch (key) {
            case By::Name: d = Order(a.name, b.name); break;
            case By::Model: d = Order(TcModelText(a.model, a.effort), TcModelText(b.model, b.effort)); break;
            case By::Rank: d = Order(PointsOf(c, a), PointsOf(c, b)); break;
            case By::PerMinute: d = Order(PerMinute(a.score, OnTheField(a)), PerMinute(b.score, OnTheField(b))); break;
            case By::Ratio: d = Order(Per(a.kills, std::max(1, a.deaths)), Per(b.kills, std::max(1, b.deaths))); break;
            case By::Knifed: d = Order(a.knifed, b.knifed); break;
            case By::Rounds: d = Order(a.rounds, b.rounds); break;
            case By::Last: d = Order(a.last, b.last); break;
            case By::KilledYou: d = Order(a.of_you, b.of_you); break;
            case By::YouKilled: d = Order(a.by_you, b.by_you); break;
            default: d = Order(a.score, b.score); break;
            }
            if (d == 0) d = key == By::Name ? 0 : Order(a.score, b.score);
            return list.up ? d < 0 : d > 0;
        });
        v.list.scroll = 0.0f;
        v.list.at = -1;
    }
    const std::string count = order_.size() == all.size() ? (all.size() == 1u ? "1 SOLDIER MET" : Num(static_cast<int64_t>(all.size())) + " SOLDIERS MET")
                                                          : Num(static_cast<int64_t>(order_.size())) + " OF " + Num(static_cast<int64_t>(all.size()));
    if (v.beside) p.Bold(kX + kListW - 8.0f, kY + 21.0f, "COMPARE " + (v.beside->empty() ? player_ : NameOf(*v.beside)) + " WITH ...", 15.0f, TcLook::Orange, 2, kX + kListW - kx - 16.0f);
    else p.Bold(kX + kListW - 8.0f, kY + 21.0f, count, 15.0f, TcLook::Dim, 2, kX + kListW - kx - 16.0f);

    const float y = kY + kLine + 2.0f, h = kEnd - y - kHead;
    const auto table = [&](const auto& heads) {
        Heads(p, &v.list, kX, y, heads, std::size(heads));
        return Lines(p, v.list, kX, y + kHead, kListW, h, 26.0f, static_cast<int>(order_.size()), true, [&](int i, float top) {
            const TcPeople::Person& o = all[order_[static_cast<size_t>(i)]];
            const float base = top + 17.5f;
            const uint32_t rank = c ? c->RankOf(PointsOf(c, o)) : 0u;
            for (size_t k = 0u; k < std::size(heads); ++k) {
                switch (by[k]) {
                case By::Name: {
                    RankIcon(p, static_cast<uint8_t>(std::min(rank, 255u)), kX + 5.0f, top + 1.0f, 22.0f);
                    const float room = heads[k].w - 36.0f - (!models && o.mind == TcPlayedBy::Ai ? 21.0f : 0.0f), size = p.NameSize(o.name, 15.0f, room, TcFace::MenuMedium);
                    const std::string name = p.Fit(o.name, size, room, TcFace::MenuMedium);
                    p.Text(kX + 31.0f, base, name, size, TcLook::Hud);
                    if (!models) WhoMark(p, o.mind, kX + 31.0f + p.Width(name, size), top + 12.0f);
                    break;
                }
                case By::Model: Cell(p, heads, kX, k, base, UpperText(TcModelText(o.model, o.effort)), TcLook::Ai, 13.0f); break;
                case By::Rank: Cell(p, heads, kX, k, base, std::to_string(rank)); break;
                case By::Score: Cell(p, heads, kX, k, base, Num(o.score)); break;
                case By::PerMinute: Cell(p, heads, kX, k, base, OnTheField(o) >= 60 ? Num(PerMinute(o.score, OnTheField(o))) : "-"); break;
                case By::Ratio: Cell(p, heads, kX, k, base, battlelog::Ratio(o.kills, o.deaths)); break;
                case By::Knifed: Cell(p, heads, kX, k, base, Num(o.knifed)); break;
                case By::Rounds: Cell(p, heads, kX, k, base, Num(o.rounds)); break;
                case By::Last: {
                    const int32_t days = sim::TcDaysBetween(o.last, sim::TcDateNow());
                    Cell(p, heads, kX, k, base, days == 0 ? "TODAY" : days == 1 ? "YESTERDAY" : DayText(o.last), TcLook::Dim, 14.0f);
                    break;
                }
                case By::KilledYou: Cell(p, heads, kX, k, base, o.of_you > 0 ? Num(o.of_you) : "-", o.of_you > 0 ? TcLook::Warning : TcLook::Dim); break;
                case By::YouKilled: Cell(p, heads, kX, k, base, o.by_you > 0 ? Num(o.by_you) : "-", o.by_you > 0 ? TcLook::Friend : TcLook::Dim); break;
                }
            }
        });
    };
    int opened = models ? table(kModels) : table(kSoldiers);
    if (all.empty()) Nothing(p, kX, y + kHead, kListW, h, "NOBODY MET YET", "Whoever is in a round with you on a map of Turncoat is remembered here, and what they do in all their rounds is added up.");
    else if (order_.empty() && !find_.empty()) Nothing(p, kX, y + kHead, kListW, h, "NOBODY HAS THAT NAME");
    else if (order_.empty() && models) Nothing(p, kX, y + kHead, kListW, h, "NO AI HAS PLAYED YET", "A model that plays in one of your rounds gets a line of its own here, and another one for every effort it plays at.");
    else if (order_.empty()) Nothing(p, kX, y + kHead, kListW, h, "NOBODY YET", "People who play with you over the network are remembered here.");
    if (searched && opened < 0 && !find_.empty() && !order_.empty()) opened = 0;   // ENTER in the box: the first of them
    if (opened >= 0) OpenSoldier(all[order_[static_cast<size_t>(opened)]].Key());
    Best(p, kX + kListW + kGap, kY, kBestW, kEnd - kY);
}

// Beside the list: who has given the player the most trouble, whom they have given it, and the best five of all rounds
void TcBattlelog::Best(TcPen& p, float x, float y, float w, float h) {
    const std::vector<TcPeople::Person>& all = people_->Everybody();
    const TcPeople::Person& you = people_->You();
    constexpr float kPairH = 40.0f, kTitle = 22.0f;
    const auto most = [&](const auto& of) {
        const TcPeople::Person* best = nullptr;
        for (const TcPeople::Person& o : all) if (of(o) > 0 && (!best || of(o) > of(*best))) best = &o;
        return best;
    };
    struct Two { const char* what; const TcPeople::Person* who; int32_t n; TcLook look; };
    const TcPeople::Person* const nemesis = most([](const TcPeople::Person& o) { return o.of_you; });
    const TcPeople::Person* const prey = most([](const TcPeople::Person& o) { return o.by_you; });
    const Two two[] = {{"YOUR NEMESIS", nemesis, nemesis ? nemesis->of_you : 0, TcLook::Warning}, {"FAVOURITE PREY", prey, prey ? prey->by_you : 0, TcLook::Friend}};
    for (const Two& t : two) {
        const bool hot = t.who && p.Hot(x, y, w, kPairH);
        p.Panel(x, y, w, kPairH);
        if (hot) p.Rect(x, y, w, kPairH, Rgb(190, 226, 245, 0.16f));
        p.Text(x + 10.0f, y + 15.0f, t.what, 12.0f, TcLook::Dim);
        const float size = t.who ? p.NameSize(t.who->name, 16.0f, w - 74.0f) : 16.0f;
        const std::string name = t.who ? p.Fit(t.who->name, size, w - 74.0f) : "NOBODY YET";
        p.Bold(x + 10.0f, y + 33.0f, name, size, t.who ? TcLook::Hud : TcLook::Dim);
        if (t.who) p.Bold(x + w - 10.0f, y + 31.0f, Num(t.n), 22.0f, t.look, 2);
        if (t.who) WhoMark(p, t.who->mind, x + 12.0f + p.Width(name, size, TcFace::MenuBold), y + 27.5f);
        if (hot && p.in.lmb_clicked) OpenSoldier(t.who->Key());
        y += kPairH + 4.0f;
        h -= kPairH + 4.0f;
    }

    struct Five { const char* what; std::function<int32_t(const TcPeople::Person&)> of; };
    const Five fives[] = {
        {"MOST KILLS", [](const TcPeople::Person& o) { return o.kills; }}, {"MOST KNIFE KILLS", [](const TcPeople::Person& o) { return o.knifed; }},
        {"MOST DOG TAGS", [](const TcPeople::Person& o) { return o.tags; }}, {"HIGHEST SCORE", [](const TcPeople::Person& o) { return o.score; }},
    };
    const float part = h / 4.0f, row = (part - kTitle - 4.0f) / 5.0f;
    std::vector<const TcPeople::Person*> best;
    for (const Five& f : fives) {
        p.Down(x, y, w, kTitle, Rgb(48, 110, 147, 0.92f), Rgb(38, 88, 118, 0.92f));
        p.Bold(x + 10.0f, y + 16.0f, f.what, 14.0f, TcLook::Hud, 0, w - 20.0f);
        p.Panel(x, y + kTitle, w, part - kTitle - 4.0f);
        best.clear();
        for (const TcPeople::Person& o : all) if (f.of(o) > 0) best.push_back(&o);
        if (f.of(you) > 0) best.push_back(&you);
        const size_t n = std::min<size_t>(5u, best.size());
        std::partial_sort(best.begin(), best.begin() + static_cast<std::ptrdiff_t>(n), best.end(), [&](const auto* a, const auto* b) { return f.of(*a) > f.of(*b); });
        for (size_t i = 0u; i < n; ++i) {
            const bool me = best[i] == &you;
            const float base = y + kTitle + row * static_cast<float>(i) + row * 0.5f + 4.5f;
            p.Text(x + 22.0f, base, std::to_string(i + 1u), 12.0f, TcLook::Dim, 2);
            if (Link(p, x + 30.0f, base, me ? player_ : best[i]->name, 13.0f, w - 120.0f, me ? TcLook::Orange : TcLook::Hud)) OpenSoldier(best[i]->Key());
            if (!me) WhoMark(p, best[i]->mind, x + 32.0f + std::min(w - 120.0f, p.Width(best[i]->name, 13.0f, TcFace::MenuBold)), base - 4.5f);
            p.Bold(x + w - 10.0f, base, Num(f.of(*best[i])), 13.0f, me ? TcLook::Orange : TcLook::Hud, 2);
        }
        y += part;
    }
}

} // namespace turncoat::ui

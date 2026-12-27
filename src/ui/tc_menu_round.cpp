#include "tc_menu.h"

#include "tc_assignments.h"
#include "tc_menu_parts.h"
#include "tc_menu_pen.h"

#include "../core/tc_awards.h"

#include <cstring>

// The pages Turncoat shows after a round, in the order of ui/flow/logic/uiendofroundlogic: who has won
// (eorwinningteamscreen), the score board, then through black what the round has brought the player (eorprogressscreen), and
// tabs to look everything up until the next round begins (eordetailstabsscreen). Places, sizes and times are those of TC's
// movies and of the scripts in them, in units of 1280x720 and at 30 pictures a second.
namespace turncoat::ui {
namespace {

using Kind = TcRoundGain;
using By = TcUnlockWay::By;

const Vec4 kBarNow = Rgb(71, 177, 223), kBarBack = Rgb(81, 107, 128);

float Mix(float a, float b, float k) { return a + (b - a) * k; }
float OutExpo(float k) { return k >= 1.0f ? 1.0f : 1.0f - std::pow(2.0f, -10.0f * std::max(0.0f, k)); }
float InOutSine(float k) { return 0.5f - 0.5f * std::cos(3.14159265f * Unit(k)); }

std::string OutOf(int32_t have, int32_t need) { return Num(have) + " / " + Num(need); }
// TC's texts with a number in them: "TIMES TAKEN: {0:d}"
std::string WithNumber(const char* id, const char* fallback, int32_t v) {
    std::string t = Txt(id, fallback);
    if (const size_t at = t.find("{0"); at != std::string::npos) t.replace(at, std::min(t.size(), t.find('}', at) + 1u) - at, Num(v));
    return t;
}

// The names of assignments and of what they give are the only ones that TC's texts have in small letters
std::string NameOf(const TcRoundAward& a) { return UpperText(Txt(a.name, a.name)); }

// Around its middle and in its own size, as TC's image holder puts it there; for whatever moves or grows.
void Loose(TcPen& p, const std::string& name, float x, float y, float zoom, const Vec4& tint, float side = 0.0f) {
    const assets::TcUiAssets* ui = assets::GetTcUiAssets();
    const int id = ui && !name.empty() ? ui->FindImage(name) : -1;
    if (id < 0 || tint.w <= 0.004f) return;
    const assets::TcUiImage& im = ui->images[static_cast<size_t>(id)];
    if (side > 0.0f) zoom *= side / static_cast<float>(std::max<uint32_t>(1u, std::max<uint32_t>(im.w, im.h)));
    const float w = static_cast<float>(im.w) * zoom, h = static_cast<float>(im.h) * zoom;
    p.Box(TcUiCmdType::Stretch, x - w * 0.5f, y - h * 0.5f, w, h, tint).text = name;
}

// mc_distortAnim: a picture comes out of a flash with its colours apart. age: s since it came.
void Arrive(TcPen& p, const std::string& name, float x, float y, float zoom, float age, float alpha) {
    const float f = std::max(0.0f, age) * 30.0f;
    const char* glow = "hudtextures/gradients_glow";
    if (f < 90.0f) {
        const float beat = std::sin(3.14159265f * f / 90.0f);
        p.Icon(glow, x, y, (3.0f + beat) * zoom, WithA(kSky, 0.8f * beat * alpha));
    }
    if (f < 36.0f) p.Icon(glow, x, y, Mix(5.0f, 1.0f, f / 36.0f) * zoom, WithA(kSky, (1.0f - f / 36.0f) * alpha));
    if (f < 17.0f) {
        const float off = 10.0f * (1.0f - f / 17.0f) * zoom, a = 0.5f * (1.0f - f / 17.0f) * alpha;
        Loose(p, name, x + off, y, zoom, {0.25f, 1.6f, 0.25f, a});
        Loose(p, name, x - off, y, zoom, {1.6f, 0.25f, 0.25f, a});
    }
    const float hot = 1.0f - Unit(f / 26.0f);
    Loose(p, name, x, y, zoom, {1.0f + 1.4f * hot, 1.0f + 2.2f * hot, 1.0f + 2.6f * hot, Unit((f + 1.0f) / 5.0f) * alpha});
    if (f < 24.0f) { // larger ones behind two slits that run over it
        for (const float k : {1.2f, 1.1f}) {
            const float at = k > 1.15f ? f / 24.0f : 1.0f - f / 24.0f;
            p.Clip(x - 170.0f * zoom, y + Mix(-128.0f, 104.0f, at) * zoom, 340.0f * zoom, 24.0f * zoom);
            Loose(p, name, x, y, Mix(k, 1.0f, f / 24.0f) * zoom, {0.7f, 1.8f, 2.0f, 0.8f * alpha});
            p.Unclip();
        }
    }
    if (f < 12.0f) p.Icon(glow, x, y, Mix(0.1f, 3.0f, f / 12.0f) * zoom, {2.0f, 2.0f, 2.0f, (1.0f - f / 12.0f) * alpha});
}

// AdvancedBar: blue up to where the points are, white over it as far as they were before the round, and a badge with those gained.
void Progress(TcPen& p, float x, float y, float w, float h, float now, float before, int32_t gained, float badge, bool above, float alpha = 1.0f, bool flash = false) {
    p.Rect(x, y, w, h, WithA(kBarBack, alpha));
    const float end = w * Unit(now), was = w * Unit(std::min(now, before));
    if (end > 0.5f) {
        for (int i = 1; i <= 4; ++i) p.Rect(x - static_cast<float>(i), y - static_cast<float>(i), end + 2.0f * static_cast<float>(i), h + 2.0f * static_cast<float>(i), WithA(kBarNow, 0.10f * alpha));
        p.Rect(x, y, end, h, WithA(flash ? kWhite : kBarNow, alpha));
        if (was > 0.5f) p.Rect(x, y, was, h, WithA(kWhite, alpha));
    }
    if (gained <= 0 || badge <= 0.0f) return;
    const std::string t = Num(gained);
    const float size = badge * 0.8f, bw = p.Width(t, size) + 20.0f, bx = x + std::max(0.0f, end - bw), by = above ? y - badge - 5.0f : y + h + 5.0f;
    p.Rect(bx, by, bw, badge, WithA(kBarNow, alpha));
    p.Ink(bx + bw * 0.5f, by + badge * 0.5f + size * 0.356f, t, size, WithA(kInk, alpha), 1);
}

// Where a track stands with so many points: the last level reached, and how far it is to the next.
struct Standing { const TcRoundLevel* level = nullptr; const TcRoundLevel* next = nullptr; int32_t have = 0, need = 0; float share = 0.0f, before = 0.0f; };
Standing At(const TcRoundTrack& t, float points, size_t level) {
    Standing o;
    if (t.levels.empty()) return o;
    level = std::min(level, t.levels.size() - 1u);
    o.level = &t.levels[level];
    o.next = level + 1u < t.levels.size() ? &t.levels[level + 1u] : nullptr;
    const float start = static_cast<float>(o.level->points);
    o.have = static_cast<int32_t>(points) - o.level->points;
    o.need = o.next ? o.next->points - o.level->points : 0;
    const float whole = static_cast<float>(std::max(1, o.need));
    o.share = o.next ? Unit((points - start) / whole) : 1.0f;
    o.before = o.next ? Unit((static_cast<float>(t.from) - start) / whole) : 1.0f;
    return o;
}
Standing Now(const TcRoundTrack& t) {
    size_t k = 0u;
    while (k + 1u < t.levels.size() && t.levels[k + 1u].points <= t.to) ++k;
    return At(t, static_cast<float>(t.to), k);
}

const char* OwnName(const TcMatchHud& m) {
    for (const TcScoreRow& q : m.score_rows) if (q.is_you) return q.name;
    return "";
}

void Cover(TcPen& p, float alpha) {
    if (alpha <= 0.002f) return;
    TcUiCmd& c = p.Add(TcUiCmdType::Rect);
    c.w = static_cast<float>(p.ctx.screen_w);
    c.h = static_cast<float>(p.ctx.screen_h);
    c.color = {0.0f, 0.0f, 0.0f, std::min(1.0f, alpha)};
}

// A line of TC's statistics
void Field(TcPen& p, float x, float y, const char* label, const std::string& value, bool blue = false, float alpha = 1.0f) {
    if (blue) BlueBox(p, x, y, 350.0f, 34.0f);
    else DarkBox(p, x, y, 350.0f, 34.0f);
    Say(p, x + 12.0f, y, label, 20.0f, 0, kWhite, alpha, std::max(120.0f, 316.0f - p.Width(value, 20.0f, TcFace::MenuBold)));
    Say(p, x + 338.0f, y, value, 20.0f, 2, kSky, alpha, 200.0f);
}

void Heading(TcPen& p, float countdown) {
    Say(p, 92.0f, 34.0f, Txt("ID_M_END_OF_ROUND_DETAILS", "END OF ROUND"), 48.0f);
    if (countdown <= 0.0f) return;
    Say(p, 1149.0f, 42.0f, Txt("ID_M_EOR_NEXT_ROUND_STARTS_IN", "NEXT ROUND STARTS IN:"), 28.0f, 2, kWhite, 1.0f, 0.0f, TcFace::MenuMedium);
    Say(p, 1186.0f, 42.0f, Num(static_cast<int32_t>(std::ceil(countdown))), 28.0f, 2, kWhite, 1.0f, 0.0f, TcFace::MenuMedium);
}

// In Gun Master everybody is on their own: as which of all the player has finished, 0 in other modes
int OwnPlace(const TcMatchHud& m) {
    const auto me = std::find_if(m.score_rows.begin(), m.score_rows.end(), [](const TcScoreRow& q) { return q.is_you; });
    if (m.gun.list.empty() || me == m.score_rows.end()) return 0;
    const int ahead = static_cast<int>(std::count_if(m.score_rows.begin(), m.score_rows.end(), [&](const TcScoreRow& q) { return q.level != me->level ? q.level > me->level : q.score > me->score; }));
    const bool last = m.gun.level + 1u >= m.gun.list.size();
    if (last && m.gun.kills >= m.gun.needed) return 1;
    return last && ahead == 0 ? 2 : ahead + 1; // at the last weapon as well, but somebody was faster
}

std::string PlaceText(int place) {
    switch (place) {
    case 1: return Txt("ID_M_EOR_YOUWON", "YOU WON");
    case 2: return Txt("ID_M_EOR_FINISHEDSECOND", "YOU FINISHED SECOND");
    case 3: return Txt("ID_M_EOR_FINISHEDTHIRD", "YOU FINISHED THIRD");
    case 4:
    case 5: return Txt("ID_M_EOR_FINISHEDTOPFIVE", "YOU FINISHED TOP FIVE");
    default: return WithNumber("ID_M_EOR_FINISHEDAS", "YOU FINISHED AS #{0:d}", place);
    }
}

// EorHeader: the verdict and, once the round is looked into, how long it took and what was left on both sides
void Verdict(TcPen& p, uint8_t own, bool line, float alpha) {
    const RenderFrameData& f = *p.ctx.frame;
    const TcMatchHud& m = f.hud.tc;
    const TcRoundEnd& r = m.round_end;
    const uint8_t winner = r.active ? r.winner_team : f.hud.winner_team;
    const GameMode mode = static_cast<GameMode>(m.mode);
    const bool squads = mode == GameMode::SquadRush || mode == GameMode::SquadDeathmatch;
    const int place = OwnPlace(m);
    const std::string text = place > 0 ? PlaceText(place) : winner == 0u ? "ROUND DRAW"
        : winner == own ? (squads ? Txt("ID_M_EOR_SQUADWON", "YOUR SQUAD WON!") : Txt("ID_M_EOR_TEAMWON", "YOUR TEAM WON!"))
                        : (squads ? Txt("ID_M_EOR_SQUADLOST", "YOUR SQUAD LOST!") : Txt("ID_M_EOR_TEAMLOST", "YOUR TEAM LOST!"));
    Say(p, 640.0f, 114.0f, text, 60.0f, 1, kWhite, alpha, 1100.0f);
    if (!line) {    // TC has nothing here on its first page
        Say(p, 640.0f, 180.0f, r.reason, 30.0f, 1, kWhite, alpha, 1000.0f, TcFace::MenuMedium);
        return;
    }
    struct Part { std::string text; Vec4 color; float gap; };
    std::vector<Part> parts{{Txt("ID_M_EOR_ROUNDDURATION", "ROUND DURATION:"), kWhite, 0.0f}, {ClockText(m.round_time_sec), kWhite, 6.0f}};
    const auto pair = [&](const char* id, const char* fallback, size_t k, bool mine) {
        const Vec4 c = mine ? kSky : TcEnemyTint(Rgb(232, 92, 82)); // TC's is (150, 50, 50), on a bright picture; ours is dark
        parts.push_back({std::string(Txt(id, fallback)) + ":", c, 12.0f});
        parts.push_back({Num(r.results[k]), c, 6.0f});
    };
    if (mode == GameMode::Rush || mode == GameMode::SquadRush) {
        pair("ID_M_EOR_ATTACKERS_TICKETS", "ATTACKERS' TICKETS", 0u, own == 1u);
        pair("ID_M_EOR_MCOMS_REMAINING", "MCOMS REMAINING", 1u, own == 2u);
    } else if (mode == GameMode::SquadDeathmatch) {
        for (uint8_t s = 1u; s <= kMaxSides; ++s) pair(TcSideId(s), TcSquadName(s), s - 1u, own == s);
    } else if (mode == GameMode::TeamDeathmatch || mode == GameMode::GunMaster) {
        pair("ID_M_EOR_US_KILLS", "US KILLS", 0u, own == 1u);
        pair("ID_M_EOR_RU_KILLS", "RU KILLS", 1u, own == 2u);
    } else {
        pair("ID_M_EOR_US_TICKETS", "US TICKETS", 0u, own == 1u);
        pair("ID_M_EOR_RU_TICKETS", "RU TICKETS", 1u, own == 2u);
    }
    float all = 0.0f;
    for (const Part& q : parts) all += q.gap + p.Width(q.text, 30.0f);
    const float k = std::min(1.0f, 1100.0f / all);
    float x = 640.0f - all * k * 0.5f;
    for (const Part& q : parts) {
        x += q.gap * k;
        Say(p, x, 180.0f, q.text, 30.0f, 0, q.color, alpha, 0.0f, TcFace::MenuMedium, k);
        x += p.Width(q.text, 30.0f * k);
    }
}

// ---------------------------------------------------------------------------
// What the round has brought
// ---------------------------------------------------------------------------

// One thing in the queue of the page: the points of a class, something won, or what else there was
struct Gain {
    int track = -1;
    int32_t points = 0;
    bool counts = false;        // says how many points it was
    std::string name, picture;
};

// What happens at a time. EorProgress works its way through the queue with callbacks; here everything is known beforehand, so it is
// a list, and any moment of it can be drawn on its own.
struct Step {
    enum class Do : uint8_t {
        Wait,
        Come,       // the next one moves to the middle
        Add,        // its points run into the bars
        FullOwn,    // its bar is full and blinks
        Unlock,     // what that has unlocked
        Hide,
        FullMain,   // the bar of the career is full and blinks
        Rank,       // the new rank flies to the middle
        RankUnlock, // one of the things it has unlocked
        RankOut     // the rank goes to the left, the bar comes back from the right and starts over
    };
    Do what = Do::Wait;
    float at = 0.0f, len = 0.0f;
    int gain = -1;
    int32_t main_from = 0, main_to = 0, own_from = 0, own_to = 0;
    size_t rank = 0u, level = 0u;   // whose bars are shown, in TcRoundTrack::levels
    int won = -1;                   // in TcRoundEnd::awards
};

} // namespace

enum class RoundPage : uint8_t { Winner, Board, Dark, Progress, Assignments, Tabs };
enum class RoundTab : uint8_t { Board, Best, Assignments, Unlocks, Awards, Vehicles, Kits, Stats };

struct TcRoundShow {
    RoundPage page = RoundPage::Winner;
    float since = 0.0f;             // when it came
    RoundTab tab = RoundTab::Board;
    int first_row = -1;             // of the score board, -1 = not looked for yet
    int unlock = 0, award = 0;      // chosen ones
    float unlock_at = 0.0f, award_at = 0.0f;    // and where the lists have got to
    float shelf = 0.0f;
    TcAssignments assignments;
    bool leaving = false;           // QUIT was pressed: asks first

    TcRoundEnd r;                  // as it was when the page of the progress came up
    std::vector<Gain> gains;
    std::vector<Step> steps;
    float length = 0.0f;
    float slow = 1.0f;
    int heard = -1;

    void Plan(const TcRoundEnd& end, float room_s);
    size_t StepAt(float t) const;
    const TcRoundTrack& Track(int i) const {
        const size_t k = static_cast<size_t>(i);
        return k < r.classes.size() ? r.classes[k] : r.vehicles[k - r.classes.size()];
    }
    bool Told(const TcRoundAward& a, int track, const TcRoundLevel& l) const;
    void Queue(int merged);
    void Lay();
};

// Whether something was unlocked by reaching this rank (track -1) or this level of a class.
bool TcRoundShow::Told(const TcRoundAward& a, int track, const TcRoundLevel& l) const {
    if (a.kind != Kind::Unlock) return false;
    if (track < 0) return a.by == static_cast<uint8_t>(By::Rank) && std::strcmp(a.source, l.name) == 0;
    return a.by == static_cast<uint8_t>(By::Class) && a.of == track && a.need == l.points && std::strcmp(a.name, l.name) == 0;
}

// Classes and vehicles, then what the guns have unlocked, medals, ribbons, dog tags and service stars. merged: so many kinds of
// them are put together, because there are too many to tell them one by one.
void TcRoundShow::Queue(int merged) {
    gains.clear();
    for (int i = 0; i < static_cast<int>(r.classes.size() + r.vehicles.size()); ++i) {
        const TcRoundTrack& t = Track(i);
        if (t.to > t.from) gains.push_back({i, t.to - t.from, false, Txt(t.name, t.name), t.picture});
    }
    static constexpr struct { Kind kind; int merge; const char* id; const char* text; } kOrder[5] = {
        {Kind::Unlock, 4, "ID_EOR_WEAPON_UNLOCKS", "WEAPON ACCESSORY UNLOCKS"}, {Kind::Medal, 9, "", ""},
        {Kind::Ribbon, 1, "ID_EOR_RIBBONS", "RIBBONS"}, {Kind::DogTag, 3, "ID_EOR_DOGTAGS", "DOG TAGS"}, {Kind::Star, 2, "ID_EOR_STARS", "SERVICE STARS"}};
    for (const auto& o : kOrder) {
        Gain all;
        int count = 0;
        for (const TcRoundAward& a : r.awards) {
            if (a.kind != o.kind) continue;
            bool told = false;
            for (int track = -1; track < static_cast<int>(r.classes.size()); ++track) {
                const TcRoundTrack& t = track < 0 ? r.career : Track(track);
                for (size_t k = 1u; k < t.levels.size() && t.levels[k].points <= t.to; ++k) told = told || Told(a, track, t.levels[k]);
            }
            if (told) continue;
            Gain g{-1, a.points, a.points > 0, NameOf(a), LargePicture(a.picture)};
            if (a.times > 1) g.name += " x" + Num(a.times);
            if (merged < o.merge) { gains.push_back(g); continue; }
            if (count == 0) all = g;
            else all.points += g.points;
            count += a.times;
        }
        if (count == 0) continue;
        all.counts = all.points > 0;
        all.name = std::string(Txt(o.id, o.text)) + " (" + Num(count) + ")";
        gains.push_back(all);
    }
    int32_t told = 0;
    for (const Gain& g : gains) told += g.points;
    if (const int32_t rest = r.career.to - r.career.from - told; rest > 0) gains.push_back({-1, rest, true, Txt("ID_EOR_ADDITIONAL_POINTS", "ADDITIONAL POINTS"), {}});
}

void TcRoundShow::Lay() {
    using Do = Step::Do;
    steps.clear();
    Step s;
    s.main_from = s.main_to = r.career.from;
    float at = 0.0f;
    const auto add = [&](Do what, float len, int won = -1) {
        s.what = what;
        s.at = at;
        s.len = len;
        s.won = won;
        steps.push_back(s);
        at += len;
        s.main_from = s.main_to;
        s.own_from = s.own_to;
    };
    const float k = slow;
    add(Do::Wait, 1.2f * k);
    for (size_t i = 0u; i < gains.size(); ++i) {
        const Gain& g = gains[i];
        const TcRoundTrack* t = g.track >= 0 ? &Track(g.track) : nullptr;
        s.gain = static_cast<int>(i);
        s.level = 0u;
        s.own_from = s.own_to = t ? t->from : 0;
        add(Do::Come, 0.5f * k);
        int32_t left = g.points;
        while (left > 0) {
            constexpr int32_t kFar = 0x7FFFFFFF;
            const int32_t rank = s.rank + 1u < r.career.levels.size() ? std::max(0, r.career.levels[s.rank + 1u].points - s.main_to) : kFar;
            const int32_t level = t && s.level + 1u < t->levels.size() ? std::max(0, t->levels[s.level + 1u].points - s.own_to) : kFar;
            const int32_t now = std::min({left, rank, level});
            if (now > 0) {
                s.main_to = std::min(r.career.to, s.main_from + now);
                s.own_to = s.own_from + now;
                left -= now;
                add(Do::Add, 0.25f * k);
            }
            if (now == level) {
                add(Do::FullOwn, 0.5f);
                bool any = false;
                for (size_t a = 0u; a < r.awards.size(); ++a) {
                    if (!Told(r.awards[a], g.track, t->levels[s.level + 1u])) continue;
                    add(Do::Unlock, 2.2f * k, static_cast<int>(a));
                    any = true;
                }
                ++s.level;
                if (any) add(Do::Hide, 0.5f * k, steps.back().won);
            }
            if (now == rank) {
                add(Do::FullMain, 0.5f);
                ++s.rank;
                add(Do::Rank, 1.75f * k);
                for (size_t a = 0u; a < r.awards.size(); ++a) if (Told(r.awards[a], -1, r.career.levels[s.rank])) add(Do::RankUnlock, 2.5f * k, static_cast<int>(a));
                add(Do::RankOut, 1.4f * k);
            }
        }
        if (!t) add(Do::Wait, 0.5f * k);
    }
    add(Do::Wait, 2.0f * k);
    length = at;
}

// TC aims at 40 s: what takes longer is put together, what is over sooner may take its time, but no more than 1.8 times as much.
// With so much to tell that the next round would begin over it, it goes faster here.
void TcRoundShow::Plan(const TcRoundEnd& end, float room_s) {
    r = end;
    slow = 1.0f;
    for (int merged = 0; merged <= 4; ++merged) {
        Queue(merged);
        Lay();
        if (length <= 40.0f) break;
    }
    slow = std::clamp(40.0f / length, 1.0f, 1.8f);
    if (room_s > 0.0f && length * slow > room_s) slow = std::max(0.35f, room_s / length);
    Lay();
    heard = -1;
}

size_t TcRoundShow::StepAt(float t) const {
    size_t k = 0u;
    while (k + 1u < steps.size() && steps[k + 1u].at <= t) ++k;
    return k;
}

namespace {

// What a class or a rank has unlocked, over everything else
void UnlockPanel(TcPen& p, const TcRoundAward& a, float age, float left) {
    const float in = Unit(age / 0.25f), alpha = in * Unit(left / 0.3f), z = Mix(0.8f, 1.0f, OutExpo(in));
    const float x = 640.0f, y = 365.0f, w = 680.0f * z, h = 456.0f * z;
    for (int i = 1; i <= 6; ++i) p.Rect(x - w * 0.5f - 2.0f * static_cast<float>(i), y - h * 0.5f - 2.0f * static_cast<float>(i), w + 4.0f * static_cast<float>(i), h + 4.0f * static_cast<float>(i), WithA(Rgb(71, 150, 200), 0.07f * alpha));
    p.Rect(x - w * 0.5f, y - h * 0.5f, w, h, {0.0f, 0.004f, 0.008f, 0.985f * alpha});
    p.Box(TcUiCmdType::Stretch, x - w * 0.5f, y - h * 0.5f, w, h, Rgb(60, 110, 140, 0.42f * alpha)).text = "hudtextures/gradients_glow";
    Arrive(p, LargePicture(a.picture), x, y - 6.0f * z, z, age, alpha);
    Say(p, x, y - 177.0f * z, NameOf(a), 28.0f * z, 1, kWhite, alpha, 640.0f);
    Say(p, x, y + 114.0f * z, Txt("ID_M_STATS_UNLOCKED", "UNLOCKED"), 42.0f * z, 1, kSky, alpha, 640.0f);
}

void DrawProgress(TcPen& p, const TcRoundShow& s, float t) {
    using Do = Step::Do;
    if (s.steps.empty() || s.r.career.levels.empty()) return;
    const size_t at = s.StepAt(t);
    const Step& now = s.steps[at];
    const float u = std::max(0.0f, t - now.at), v = Unit(u / std::max(0.01f, now.len));
    const float page = Unit(t / 0.35f);

    // While a rank is told everything else is gone: to the left when it begins, and back from the right (frames 4 and 37 of the movie)
    float seen = 1.0f, slide = 0.0f;
    const float out = 21.0f + u * 30.0f;
    if (now.what == Do::Rank || now.what == Do::RankUnlock) {
        const float gone = now.what == Do::Rank ? Unit(u * 6.0f) : 1.0f;
        seen = (1.0f - gone) * (1.0f - gone);
        slide = -506.0f * (1.0f - seen);
    } else if (now.what == Do::RankOut) {
        const float back = Unit((out - 37.0f) / 5.0f);
        seen = back * back;
        slide = 506.0f * (1.0f - seen);
    }
    // While something of a class is told only its own things are gone
    float things = seen;
    if (now.what == Do::Unlock) things = at > 0u && s.steps[at - 1u].what == Do::Unlock ? 0.0f : 1.0f - Unit(u * 6.0f);
    if (now.what == Do::Hide) things = Unit((u - now.len + 0.17f) * 6.0f);

    const auto points = [&](int32_t from, int32_t to) { return Mix(static_cast<float>(from), static_cast<float>(to), now.what == Do::Add ? InOutSine(v) : 1.0f); };
    const auto blinks = [&](Do what) { return now.what == what && static_cast<int>(u / 0.05f) % 2 == 0; };

    // The queue: the one in the middle, three waiting at the right, and the one before fading where it was
    size_t come = at;
    while (come > 0u && s.steps[come].what != Do::Come) --come;
    const float moved = s.steps[come].what == Do::Come ? t - s.steps[come].at : t - s.steps[0].at;
    const float reveal = 0.25f * s.slow;
    p.Clip(0.0f, 0.0f, 1280.0f, 720.0f);
    for (int i = now.gain + 3; i >= std::max(0, now.gain - 1); --i) {
        if (i >= static_cast<int>(s.gains.size())) continue;
        const Gain& g = s.gains[static_cast<size_t>(i)];
        const int pos = i - now.gain;
        const auto place = [&](int q) { return q <= 0 ? 640.0f : 630.0f + 690.0f * static_cast<float>(q + 1) / 5.0f; };
        const auto light = [](int q) { return q <= 0 ? 1.0f : std::max(0.0f, 1.0f - static_cast<float>(q) / 4.0f); };
        const float wait = moved - static_cast<float>(std::max(0, pos)) * 0.15f * s.slow, k = OutExpo(wait / (2.0f * reveal));
        const float x = Mix(place(pos + 1), place(pos), pos < 0 ? 1.0f : k), z = pos > 0 ? 0.5f : pos < 0 ? 1.0f : Mix(0.5f, 1.0f, k), y = 255.0f;
        const float a = page * things * (pos < 0 ? 1.0f - Unit(moved / reveal) : Mix(pos == 3 ? 0.0f : light(pos + 1), light(pos), Unit(wait * 2.0f / reveal)));
        if (a <= 0.004f) continue;
        const float room = pos > 0 ? 134.0f : 900.0f;
        const float age = pos == 0 && moved < 4.6f ? moved : 100.0f;
        if (g.track >= 0) {
            const TcRoundTrack& own = s.Track(g.track);
            const bool here = pos == 0;
            const Standing st = here ? At(own, points(now.own_from, now.own_to), now.level) : pos < 0 ? Now(own) : At(own, static_cast<float>(own.from), 0u);
            const int32_t gained = here ? static_cast<int32_t>(points(now.own_from, now.own_to)) - own.from : pos < 0 ? own.to - own.from : 0;
            Arrive(p, g.picture, x, y, z, age, a);
            Say(p, x, y - 171.0f * z, g.name, 28.0f * z, 1, kWhite, a, room);
            if (st.need > 0) Say(p, x + 126.0f * z, y + 124.0f * z, OutOf(st.have, st.need), 24.0f * z, 2, kWhite, a);
            Progress(p, x - 128.0f * z, y + 158.0f * z, 256.0f * z, 20.0f * z, st.share, st.before, gained, 24.0f, false, a, here && blinks(Do::FullOwn));
        } else {
            const bool plain = g.picture.empty();
            if (!plain) Arrive(p, g.picture, x, y, z, age, a);
            Say(p, x, y - (plain ? 50.0f : 171.0f) * z, g.name, 28.0f * z, 1, kWhite, a, room);
            if (g.counts && pos <= 0) { // counts up, and jumps when it is there
                const int32_t shown = pos < 0 ? g.points : static_cast<int32_t>(points(now.own_from, now.own_to));
                const float jump = pos == 0 && now.what == Do::Wait ? 1.0f + 0.39f * (1.0f - Unit(u / 0.3f)) : 1.0f;
                Say(p, x, y + (plain ? 11.0f : 123.0f) * z, Num(shown), 36.0f * z, 1, kWhite, a, 0.0f, TcFace::MenuBold, jump);
            }
        }
    }
    p.Unclip();

    // The career
    const TcRoundTrack& c = s.r.career;
    const bool before_out = now.what == Do::RankOut && out < 37.0f;
    const Standing st = At(c, points(now.main_from, now.main_to), now.rank);
    const float bar = page * (before_out ? 0.0f : seen);
    if (bar > 0.004f) {
        p.Clip(0.0f, 0.0f, 1280.0f, 720.0f);
        const float x = 244.0f + slide;
        const bool full = now.what == Do::Rank;     // still the old one, on its way out
        const Standing old = full && now.rank > 0u ? At(c, points(now.main_from, now.main_to), now.rank - 1u) : st;
        Progress(p, x, 544.0f, 792.0f, 20.0f, full ? 1.0f : old.share, old.before, static_cast<int32_t>(points(now.main_from, now.main_to)) - c.from, 28.0f, true, bar, blinks(Do::FullMain));
        Say(p, x + 2.0f, 563.0f, OwnName(p.ctx.frame->hud.tc), 24.0f, 0, kWhite, bar, 480.0f);
        Say(p, x + 790.0f, 563.0f, old.next ? OutOf(old.have, old.need) : Num(c.to), 24.0f, 2, kWhite, bar);
        Say(p, x + 2.0f, 590.0f, Txt(old.level->name, old.level->name), 24.0f, 0, kSky, bar, 700.0f);
        Loose(p, std::string("ui/art/persistence/") + old.level->picture, x - 84.0f, 578.0f, 0.5f, WithA(kWhite, now.what == Do::RankOut ? 0.0f : bar), 256.0f);
        if (old.next && !full) Loose(p, std::string("ui/art/persistence/") + old.next->picture, x + 876.0f, 578.0f, 0.5f, WithA(kWhite, 0.5f * bar), 256.0f);
        p.Unclip();
    }

    // The new rank: from its place at the right to the middle, and on to the left
    if (now.what == Do::Rank || now.what == Do::RankUnlock || now.what == Do::RankOut) {
        static constexpr float kFly[11][3] = {{1120, 553, 0.5f}, {996, 548, 0.55f}, {894, 534, 0.6f}, {810, 512, 0.65f}, {744, 482, 0.7f}, {695, 446, 0.75f},
                                              {664, 408, 0.8f}, {648, 372, 0.85f}, {642, 344, 0.9f}, {640, 326, 0.95f}, {640, 320, 1.0f}};
        const float f = now.what == Do::Rank ? std::min(10.0f, u * 30.0f) : now.what == Do::RankUnlock ? 10.0f : std::clamp(42.0f - out, 0.0f, 10.0f);
        const size_t k = std::min<size_t>(9u, static_cast<size_t>(f));
        const float part = f - static_cast<float>(k);
        float x = Mix(kFly[k][0], kFly[k + 1u][0], part);
        if (now.what == Do::RankOut) x = 1280.0f - x;
        const float y = Mix(kFly[k][1], kFly[k + 1u][1], part) + 25.0f, z = Mix(kFly[k][2], kFly[k + 1u][2], part);
        const std::string picture = std::string("ui/art/persistence/") + st.level->picture;
        if (now.what == Do::Rank && f >= 10.0f) Arrive(p, picture, x, y, z, u - 10.0f / 30.0f + 0.15f, 1.0f);
        else Loose(p, picture, x, y, z, WithA(kWhite, now.what == Do::RankOut ? 1.0f : 1.0f - 0.5f * std::pow(1.0f - f / 10.0f, 2.8f)), 256.0f);
        const float told = now.what == Do::Rank ? Unit((u - 0.3f) * 3.0f) : now.what == Do::RankOut ? 1.0f - Unit(u * 3.0f) : 1.0f;
        const float grown = Mix(0.8f, 1.0f, OutExpo(told));
        if (told > 0.0f) {
            Say(p, 640.0f, 174.0f, Txt("ID_EOR_PLAYER_PROMOTED", "YOU HAVE BEEN PROMOTED!"), 28.0f, 1, kWhite, told, 1000.0f, TcFace::MenuBold, grown);
            Say(p, 640.0f, 471.0f, Txt(st.level->name, st.level->name), 28.0f, 1, kWhite, told, 1000.0f, TcFace::MenuBold, grown);
        }
    }
    if (now.won >= 0) {
        const TcRoundAward& a = s.r.awards[static_cast<size_t>(now.won)];
        if (now.what == Do::Hide) UnlockPanel(p, a, 100.0f, 0.3f - u);
        else UnlockPanel(p, a, u, now.what == Do::RankUnlock ? now.len - u : 1.0f);
    }
}

// ---------------------------------------------------------------------------
// The tabs
// ---------------------------------------------------------------------------

// Stepper: tiles in a row, the chosen one in the middle, and an arrow at either end
template <typename Tile>
void Stepper(TcPen& p, int count, int& chosen, float& at, Tile tile) {
    constexpr float kX = 96.0f, kY = 140.0f, kW = 1088.0f, kH = 290.0f, kArrow = 33.0f, kStep = 292.0f;
    int go = p.in.wheel_delta > 0 ? -1 : p.in.wheel_delta < 0 ? 1 : 0;
    for (int side = 0; side < 2; ++side) {
        const float x = side == 0 ? kX : kX + kW - kArrow, mid = x + kArrow * 0.5f, tip = side == 0 ? -6.0f : 6.0f, y = kY + kH * 0.5f;
        const bool can = side == 0 ? chosen > 0 : chosen + 1 < count, hot = can && p.Hot(x, kY, kArrow, kH);
        p.Rect(x, kY, kArrow, kH, hot ? Rgb(90, 120, 140, 0.95f) : Rgb(40, 55, 65, can ? 0.95f : 0.45f));
        p.Tri(mid + tip, y, mid - tip, y - 13.0f, mid - tip, y + 13.0f, WithA(kWhite, can ? 1.0f : 0.25f));
        if (hot && p.in.lmb_clicked) go = side == 0 ? -1 : 1;
    }
    chosen = std::clamp(chosen + go, 0, std::max(0, count - 1));
    at = std::clamp(at + (static_cast<float>(chosen) - at) * (1.0f - std::exp(-23.0f * std::max(0.0f, p.ctx.dt_sec))), 0.0f, static_cast<float>(std::max(0, count - 1)));
    if (std::fabs(at - static_cast<float>(chosen)) < 0.002f) at = static_cast<float>(chosen);
    const float left = kX + kArrow + 2.0f, right = kX + kW - kArrow - 2.0f;
    p.Clip(left, kY, right - left, kH);
    for (int i = 0; i < count; ++i) {
        const float x = 495.0f + (static_cast<float>(i) - at) * kStep, x0 = std::max(x, left), x1 = std::min(x + kH, right);
        if (x1 <= x0 + 1.0f) continue;
        const bool hot = p.Hot(x0, kY, x1 - x0, kH), on = i == chosen;
        if (hot && p.in.lmb_clicked) chosen = i;
        p.Down(x, kY, kH, kH, on ? Rgb(48, 109, 148, 0.90f) : Rgb(0, 0, 0, 0.60f), on ? Rgb(28, 58, 80, 0.80f) : Rgb(0, 0, 0, 0.38f));
        if (hot && !on) p.Rect(x, kY, kH, kH, Rgb(255, 255, 255, 0.07f));
        Corners(p, x + 7.0f, kY + 7.0f, kH - 14.0f, kH - 14.0f);
        tile(i, x, kY);
    }
    p.Unclip();
}

// AwardUnlockInfoBox
void InfoBox(TcPen& p, const TcRoundAward& a, const std::string& beside, const std::string& behind, float width) {
    const std::string name = NameOf(a);
    const float limit = width * 0.62f, wide = std::min(limit, p.Width(name, 30.0f, TcFace::MenuBold));
    Say(p, 98.0f, 436.0f, name, 30.0f, 0, kWhite, 1.0f, limit);
    float x = 98.0f + wide + 12.0f, y = 474.0f;
    if (!beside.empty()) { Say(p, x, 449.0f, beside, 18.0f, 0, kSky); x += p.Width(beside, 18.0f, TcFace::MenuBold) + 8.0f; }
    if (!behind.empty()) Say(p, x, 449.0f, behind, 18.0f, 0, kGrey);
    if (a.kind != Kind::Unlock && a.in_all > 0) {
        Say(p, 98.0f, 472.0f, WithNumber("ID_M_MAIN_TIMES_TAKEN_WITH_NUMBER", "TIMES TAKEN: {0:d}", a.in_all), 16.0f, 0, kGrey);
        y += 20.0f;
    }
    for (const std::string& line : p.Wrap(a.text[0] ? Txt(a.text, "") : "", 16.0f, width - 10.0f, 6u)) {
        Say(p, 98.0f, y, line, 16.0f, 0, kWhite, 0.70f);
        y += 21.0f;
    }
}

void TabUnlocks(TcPen& p, TcRoundShow& s, const TcRoundEnd& r) {
    std::vector<const TcRoundAward*> all;
    for (const TcRoundAward& a : r.awards) if (a.kind == Kind::Unlock) all.push_back(&a);
    if (all.empty()) { NoneInRound(p); return; }
    Stepper(p, static_cast<int>(all.size()), s.unlock, s.unlock_at, [&](int i, float x, float y) {
        const TcRoundAward& a = *all[static_cast<size_t>(i)];
        p.Contain(LargePicture(a.picture), x + 17.0f, y - 17.0f, 256.0f, 256.0f);
        Say(p, x + 145.0f, y + 205.0f, NameOf(a), 16.0f, 1, kWhite, 1.0f, 268.0f);
        Say(p, x + 145.0f, y + 224.0f, Txt(a.category, ""), 16.0f, 1, kSky, 1.0f, 268.0f);
        Say(p, x + 145.0f, y + 243.0f, Txt(a.source, a.source), 16.0f, 1, kGrey, 1.0f, 268.0f);
    });
    const TcRoundAward& a = *all[static_cast<size_t>(s.unlock)];
    const bool gun = a.item == static_cast<uint8_t>(TcUnlockKind::Gun);
    InfoBox(p, a, Txt(a.category, ""), "", gun ? 718.0f : 1088.0f);
    if (!gun) return;
    const TcGunFacts f = TcFactsOf(static_cast<PrimaryWeaponId>(a.value));
    Field(p, 834.0f, 440.0f, Txt("ID_M_EOR_CHARACTERISTICS", "CHARACTERISTICS"), "", true);
    Field(p, 834.0f, 475.0f, Txt("ID_M_CUST_AMMO", "AMMO"), f.caliber);
    Field(p, 834.0f, 510.0f, Txt("ID_M_CUST_ROF", "RATE OF FIRE"), Num(f.rpm));
    Field(p, 834.0f, 545.0f, Txt("ID_M_CUST_RANGE", "RANGE"), Num(f.range_m) + " M");
    Field(p, 834.0f, 580.0f, Txt("ID_M_CUST_FIREMODES", "FIRE MODES"), "");
    TcFireModes(p, f.modes, 1070.0f, 589.0f);
}

void TabAwards(TcPen& p, TcRoundShow& s, const TcRoundEnd& r) {
    std::vector<const TcRoundAward*> all;
    for (const TcRoundAward& a : r.awards) if (a.kind != Kind::Unlock) all.push_back(&a);
    if (all.empty()) { NoneInRound(p); return; }
    const auto why = [](const TcRoundAward& a) { return a.kind == Kind::Promotion ? std::string(Txt("ID_EOR_PLAYER_PROMOTED", "YOU HAVE BEEN PROMOTED!")) : NameOf(a); };
    Stepper(p, static_cast<int>(all.size()), s.award, s.award_at, [&](int i, float x, float y) {
        const TcRoundAward& a = *all[static_cast<size_t>(i)];
        p.Contain(LargePicture(a.picture), x + 29.0f, y + 5.0f, 233.0f, 233.0f);
        if (a.times > 1) Say(p, x + 272.0f, y + 8.0f, "x" + Num(a.times), 24.0f, 2);
        Say(p, x + 145.0f, y + 224.0f, NameOf(a), 16.0f, 1, kWhite, 1.0f, 268.0f);
        if (a.points > 0) Say(p, x + 145.0f, y + 243.0f, "+" + Num(a.points), 16.0f, 1, kSky, 1.0f, 268.0f);
    });
    const TcRoundAward& a = *all[static_cast<size_t>(s.award)];
    InfoBox(p, a, a.kind == Kind::Promotion ? why(a) : a.times > 1 ? "x" + Num(a.times) : "", a.points > 0 ? WithNumber("ID_M_EOR_POINTS", "/ {0:d} pts", a.points) : "", 1088.0f);
}

// A line of the pages about classes, vehicles and the rank
void TrackRow(TcPen& p, float x, float y, const TcRoundTrack& t, const std::string& picture, const char* name) {
    const Standing st = Now(t);
    if (!st.level) return;
    Corners(p, x + 1.0f, y + 10.0f, 50.0f, 50.0f);
    p.Picture(picture, x + 2.0f, y + 11.0f, 48.0f, 48.0f);
    Progress(p, x + 61.0f, y + 33.0f, 650.0f, 10.0f, st.share, st.before, t.to - t.from, 24.0f, true);
    Say(p, x + 61.0f, y + 41.0f, name, 16.0f, 0, kWhite, 1.0f, 420.0f);
    if (!st.next) { Say(p, x + 711.0f, y + 41.0f, Num(t.to), 16.0f, 2); return; }
    const std::string need = "/" + Num(st.need);
    Say(p, x + 711.0f, y + 41.0f, need, 16.0f, 2);
    Say(p, x + 710.0f - p.Width(need, 16.0f, TcFace::MenuBold), y + 41.0f, Num(st.have), 16.0f, 2, Rgb(81, 204, 255));
    DarkBox(p, x + 721.0f, y + 10.0f, 150.0f, 50.0f);
    Corners(p, x + 724.0f, y + 13.0f, 144.0f, 44.0f);
    p.Persistence(st.next->picture, x + 732.0f, y + 17.0f, 128.0f, 36.0f);
    Say(p, x + 878.0f, y + 14.0f, Txt(st.next->category, ""), 16.0f, 0, kSky, 1.0f, 208.0f);
    Say(p, x + 878.0f, y + 31.0f, Txt(st.next->name, st.next->name), 16.0f, 0, kWhite, 1.0f, 208.0f);
}

void TabKits(TcPen& p, const TcRoundEnd& r) {
    Say(p, 98.0f, 129.0f, Txt("ID_M_KIT", "KITS"), 26.0f);
    Say(p, 818.0f, 129.0f, Txt("ID_M_NEXT_ITEM", "NEXT ITEM"), 26.0f);
    float y = 168.0f;
    for (const TcRoundTrack& t : r.classes) { TrackRow(p, 96.0f, y, t, t.picture, Txt(t.name, t.name)); y += 75.0f; }
    Say(p, 97.0f, 504.0f, Txt("ID_M_RANK", "RANK"), 26.0f);
    Say(p, 818.0f, 504.0f, Txt("ID_M_NEXT_ITEM", "NEXT ITEM"), 26.0f);
    if (const Standing st = Now(r.career); st.level) TrackRow(p, 96.0f, 541.0f, r.career, std::string("ui/art/persistence/") + st.level->picture, Txt(st.level->name, st.level->name));
}

void TabVehicles(TcPen& p, TcRoundShow& s, const TcRoundEnd& r) {
    constexpr float kY = 168.0f, kRow = 75.0f, kH = 6.0f * kRow;
    Say(p, 98.0f, 129.0f, Txt("ID_M_VEHICLE_TYPE", "VEHICLE TYPE"), 26.0f);
    Say(p, 818.0f, 129.0f, Txt("ID_M_NEXT_ITEM", "NEXT ITEM"), 26.0f);
    const float all = kRow * static_cast<float>(r.vehicles.size()), most = std::max(0.0f, all - kH);
    if (p.in.wheel_delta != 0) s.shelf -= p.in.wheel_delta > 0 ? kRow : -kRow;
    if (most > 0.5f) {
        const float len = kH * kH / all;
        if (p.in.lmb_down && p.Over(1174.0f, kY, 14.0f, kH)) s.shelf = Unit((p.my - kY - len * 0.5f) / std::max(1.0f, kH - len)) * most;
        s.shelf = std::clamp(s.shelf, 0.0f, most);
        p.Rect(1179.0f, kY, 5.0f, kH, WithA(kSky, 0.12f));
        p.Rect(1179.0f, kY + (kH - len) * s.shelf / most, 5.0f, len, WithA(kSky, 0.70f));
    } else {
        s.shelf = 0.0f;
    }
    p.Clip(90.0f, kY, 1086.0f, kH);
    float y = kY - s.shelf;
    for (const TcRoundTrack& t : r.vehicles) {
        if (y > kY - kRow && y < kY + kH) TrackRow(p, 96.0f, y, t, t.picture, Txt(t.name, t.name));
        y += kRow;
    }
    p.Unclip();
}

void TabStats(TcPen& p, const TcMatchHud& m, const TcRoundEnd& r) {
    if (const Standing st = Now(r.career); st.level) {
        p.Persistence(st.level->picture, 96.0f, 146.0f, 128.0f, 128.0f);
        if (st.next) p.Persistence(st.next->picture, 1056.0f, 146.0f, 128.0f, 128.0f, WithA(kWhite, 0.5f));
        Progress(p, 243.0f, 176.0f, 792.0f, 20.0f, st.share, st.before, r.career.to - r.career.from, 26.0f, true);
        Say(p, 245.0f, 195.0f, OwnName(m), 20.0f, 0, kWhite, 1.0f, 480.0f);
        Say(p, 1033.0f, 195.0f, st.next ? OutOf(st.have, st.need) : Num(r.career.to), 20.0f, 2);
        Say(p, 245.0f, 219.0f, Txt(st.level->name, st.level->name), 16.0f, 0, kSky, 1.0f, 480.0f);
    }
    // The best gun, and the best vehicle, which nobody has here
    const auto best = [&](float x, const char* title, const char* name, const char* picture, int32_t kills) {
        Field(p, x, 275.0f, title, name, true);
        DarkBox(p, x, 309.0f, 350.0f, 88.0f);
        Corners(p, x + 10.0f, 319.0f, 330.0f, 68.0f);
        p.Persistence(picture, x + 47.0f, 321.0f, 256.0f, 64.0f);
        Field(p, x, 397.0f, Txt("ID_M_KILLS", "KILLS"), Num(kills), false, kills > 0 ? 1.0f : 0.35f);
    };
    best(96.0f, Txt("ID_M_BEST_WEAPON", "BEST WEAPON"), Txt(r.best_gun_name, r.best_gun_name), r.best_gun, r.best_gun_kills);
    best(465.0f, Txt("ID_M_BEST_VEHICLE", "BEST VEHICLE"), "", "", 0);
    DarkBox(p, 834.0f, 275.0f, 350.0f, 156.0f);
    Corners(p, 844.0f, 285.0f, 330.0f, 136.0f);
    if (assets::GetTcUiAssets()) {
        TcDogTags mine;
        if (m.rank > 0u) mine.left = static_cast<uint16_t>(40u + std::min<unsigned>(m.rank, 44u));      // the tag of the rank
        p.DogTags(1009.0f - 225.0f * 0.62f, 296.0f, 0.62f, mine, OwnName(m));
    }

    const float minutes = r.played_sec / 60.0f;
    const auto rate = [](float v, int digits) { char t[24]; std::snprintf(t, sizeof(t), "%.*f", digits, static_cast<double>(v)); return std::string(t); };
    const auto each = [&](int32_t v) { return minutes > 0.05f ? static_cast<float>(v) / minutes : 0.0f; };
    const int32_t total = r.your_score + r.award_score;
    const struct { const char* id; const char* text; std::string value; } kFields[12] = {
        {"ID_M_KILLS", "KILLS", Num(r.your_kills)},
        {"ID_M_DEATHS", "DEATHS", Num(r.your_deaths)},
        {"ID_M_KD_RATIO", "K/D RATIO", rate(static_cast<float>(r.your_kills) / static_cast<float>(std::max(1, r.your_deaths)), 2)},
        {"ID_M_KDM", "KILLS PER MINUTE", rate(each(r.your_kills), 2)},
        {"ID_M_HIGHEST_STREAK", "HIGHEST STREAK", Num(r.best_streak)},
        {"ID_M_HIGHEST_NEMESIS_STREAK", "HIGHEST NEMESIS STREAK", Num(r.best_feud)},
        {"ID_M_DOGTAGS_TAKEN", "DOG TAGS TAKEN", Num(r.your_tags)},
        {"ID_M_LONGEST_HEADSHOT", "LONGEST HEADSHOT", r.longest_headshot_m > 0.0f ? rate(r.longest_headshot_m, 1) + " M" : "-"},
        {"ID_M_TOTAL_PLAY_TIME", "TOTAL PLAY TIME", ClockText(r.played_sec)},
        {"ID_M_AWARD_SCORE", "AWARD SCORE", Num(r.award_score)},
        {"ID_M_TOTAL_SCORE", "TOTAL SCORE", Num(total)},
        {"ID_M_SCORE_PER_MINUTE", "SCORE PER MINUTE", rate(each(total), 0)}};
    for (int i = 0; i < 12; ++i) Field(p, 96.0f + 369.0f * static_cast<float>(i / 4), 439.0f + 34.0f * static_cast<float>(i % 4), Txt(kFields[i].id, kFields[i].text), kFields[i].value);
}

// The best soldiers and the best squad. TC has such a list only in Gun Master (eortopplayersscreen).
void TabBest(TcPen& p, const RenderFrameData& f, uint8_t own) {
    const TcMatchHud& m = f.hud.tc;
    const TcRoundEnd& r = m.round_end;
    std::vector<const TcScoreRow*> best;
    for (const TcScoreRow& q : m.score_rows) best.push_back(&q);
    std::stable_sort(best.begin(), best.end(), [](const TcScoreRow* a, const TcScoreRow* b) { return a->score > b->score; });
    constexpr float kY = 140.0f, kW = 540.0f;
    BlueBox(p, 96.0f, kY, kW, 30.0f);
    Say(p, 122.0f, kY - 2.0f, "#", 20.0f, 2);
    Say(p, 180.0f, kY - 2.0f, "TOP PLAYERS", 20.0f);
    Say(p, 96.0f + kW - 10.0f, kY - 2.0f, Txt("ID_M_SCORE", "SCORE"), 20.0f, 2);
    float y = kY + 30.0f;
    int place = 0, mine = 0;
    for (size_t i = 0u; i < best.size(); ++i) if (best[i]->is_you) mine = static_cast<int>(i) + 1;
    const auto look = [&](const TcScoreRow& q) { return q.is_you ? TcLook::Plain : q.in_your_squad ? TcLook::Squad : q.team == own ? TcLook::Friend : TcLook::Enemy; };
    for (const TcScoreRow* q : best) {
        const bool big = place < 3;
        const float h = big ? 46.0f : 25.0f, size = big ? 22.0f : 16.0f, base = y + h * 0.5f + size * 0.356f;
        if (++place > 15) break;
        p.Row(96.0f, y, kW, h - 1.0f, q->is_you, false, big ? 1.0f : 0.75f);
        static constexpr int kMetal[3][3] = {{255, 206, 84}, {214, 224, 232}, {214, 146, 90}};
        const int* c = big ? kMetal[place - 1] : nullptr;
        p.Ink(122.0f, base, Num(place), size, c ? Rgb(c[0], c[1], c[2]) : Rgb(160, 185, 200), 2, 0.0f, TcFace::MenuBold);
        RankIcon(p, q->rank, 134.0f, y + (big ? 5.0f : 1.5f), big ? 35.0f : 21.0f);
        p.Bold(180.0f, base, q->name, size, look(*q), 0, 330.0f);
        p.Bold(96.0f + kW - 10.0f, base, Num(q->score), size, TcLook::Hud, 2);
        y += h;
    }

    BlueBox(p, 644.0f, kY, kW, 30.0f);
    Say(p, 654.0f, kY - 2.0f, "BEST SQUAD", 20.0f);
    if (r.best_squad[0]) {
        Say(p, 1174.0f, kY - 2.0f, r.best_squad, 20.0f, 2);
        uint8_t id = 0u;
        const uint8_t winner = r.active ? r.winner_team : f.hud.winner_team;
        for (int i = 1; i < 256 && id == 0u; ++i) if (SquadLabelOf(f, winner, static_cast<uint8_t>(i)) == r.best_squad) id = static_cast<uint8_t>(i);
        // Of a draw nobody says whose squad it was: the one that has so many points
        uint8_t side = winner;
        for (uint8_t t = 1u; t <= 2u && winner == 0u; ++t) {
            int32_t sum = 0;
            for (const TcScoreRow* q : best) if (q->team == t && q->squad == id) sum += q->score;
            if (sum == r.best_squad_score) side = t;
        }
        y = kY + 30.0f;
        int people = 0;
        for (const TcScoreRow* q : best) {
            if (q->squad != id || q->team != side || people++ >= 4) continue;
            p.Row(644.0f, y, kW, 40.0f, q->is_you, false);
            RankIcon(p, q->rank, 654.0f, y + 5.0f, 30.0f);
            p.Icon(SmallClassIcon(q->cls), 706.0f, y + 20.0f, 1.2f);
            p.Bold(730.0f, y + 27.0f, q->name, 19.0f, look(*q), 0, 320.0f);
            p.Bold(1174.0f, y + 27.0f, Num(q->score), 19.0f, TcLook::Hud, 2);
            y += 41.0f;
        }
        DarkBox(p, 644.0f, y, kW, 40.0f);
        Say(p, 654.0f, y + 3.0f, Txt("ID_M_TOTAL_SCORE", "TOTAL SCORE"), 20.0f);
        Say(p, 1174.0f, y + 3.0f, Num(r.best_squad_score), 20.0f, 2, kSky);
    }
    if (mine > 0) Say(p, 914.0f, 440.0f, mine == 2 ? Txt("ID_M_EOR_FINISHEDSECOND", "YOU FINISHED SECOND") : mine == 3 ? Txt("ID_M_EOR_FINISHEDTHIRD", "YOU FINISHED THIRD")
                                       : WithNumber("ID_M_EOR_FINISHEDAS", "YOU FINISHED AS #{0:d}", mine), 34.0f, 1, kWhite, 1.0f, kW);
}

} // namespace

// The score board between verdict and buttons: TC's lists are 336 units high here, those of squads 112, and they scroll with more
// players than fit.
void TcMenu::RoundBoard(TcPen& p, float alpha) {
    const RenderFrameData& f = *p.ctx.frame;
    const uint8_t own = OwnTeam(f), other = own == 2u ? 1u : 2u;
    Verdict(p, own, true, alpha);
    int count[kMaxSides + 1u] = {}, mine = 0;
    for (const TcScoreRow& q : f.hud.tc.score_rows) {
        if (q.team > kMaxSides) continue;
        ++count[q.team];
        if (q.is_you) mine = count[q.team];
    }
    const GameMode mode = static_cast<GameMode>(f.hud.tc.mode);
    const bool four = f.hud.tc.side != 0u;
    const int most = *std::max_element(count + 1, count + 1 + kMaxSides);
    const bool squads = mode == GameMode::SquadRush && most <= 5;
    const int rows = squads ? 5 : four ? std::clamp(most, 5, 10) : std::clamp(most, 12, 20);
    const float high = squads ? 112.0f : 336.0f, row_h = std::min(22.0f, high / static_cast<float>(rows));
    int& first = round_->first_row;
    if (first < 0) first = mine > rows ? mine - rows / 2 : 0;
    if (p.in.wheel_delta != 0 && round_->page == RoundPage::Tabs) first -= p.in.wheel_delta > 0 ? 3 : -3;
    first = std::clamp(first, 0, std::max(0, most - rows));
    if (four) {
        FourTables(p, 230.0f, 367.0f, 25.0f, 10, first);
    } else {
        TeamTable(p, 103.0f, 230.0f, 536.0f, high + 31.0f, own, rows, row_h, first);
        TeamTable(p, 641.0f, 230.0f, 536.0f, high + 31.0f, other, rows, row_h, first);
    }
    if (most > rows) {
        const float len = high * static_cast<float>(rows) / static_cast<float>(most);
        p.Rect(1179.0f, 261.0f, 5.0f, high, WithA(kSky, 0.12f));
        p.Rect(1179.0f, 261.0f + (high - len) * static_cast<float>(first) / static_cast<float>(most - rows), 5.0f, len, WithA(kSky, 0.70f));
    }
}

MenuAction TcMenu::RoundTabs(TcPen& p) {
    MenuAction act;
    TcRoundShow& s = *round_;
    const TcMatchHud& m = p.ctx.frame->hud.tc;
    const TcRoundEnd& r = m.round_end;
    // Without a career, on a server, only what the round itself says
    const bool career = !r.career.levels.empty();
    p.live = !s.leaving;
    static const struct { RoundTab tab; const char* id; const char* text; bool career; } kTabs[8] = {
        {RoundTab::Board, "ID_M_SCOREBOARD", "SCOREBOARD", false}, {RoundTab::Best, "", "TOP PLAYERS", false},
        {RoundTab::Assignments, "ID_M_ASSIGNMENTS", "ASSIGNMENTS", true},
        {RoundTab::Unlocks, "ID_M_UNLOCKS", "UNLOCKS", true}, {RoundTab::Awards, "ID_M_AWARDS", "AWARDS", true}, {RoundTab::Vehicles, "ID_M_VEHICLES", "VEHICLES", true},
        {RoundTab::Kits, "ID_M_KITS", "KITS", true}, {RoundTab::Stats, "ID_M_STATS", "STATS", false}};

    // TabBar: as wide as its share of TC's seven tabs, and each tab as wide as its word and an equal part of the rest
    struct Tab { RoundTab tab; const char* text; float w; };
    std::vector<Tab> tabs;
    const float size = career ? 24.0f : 27.0f;          // one more than TC has
    float words = 0.0f;
    for (const auto& t : kTabs) {
        if (t.career && !career) continue;
        const char* text = t.id[0] ? Txt(t.id, t.text) : t.text;
        tabs.push_back({t.tab, text, p.Width(text, size, TcFace::MenuBold)});
        words += tabs.back().w;
    }
    const float count = static_cast<float>(tabs.size()), all = 1088.0f * std::clamp(count, 4.0f, 7.0f) / 7.0f, rest = (all - words - 2.0f * (count - 1.0f)) / count;
    float x = 96.0f;
    for (size_t i = 0u; i < tabs.size(); ++i) {
        const Tab& t = tabs[i];
        const float w = std::round(t.w + rest);
        const bool on = t.tab == s.tab, hot = p.Hot(x, 96.0f, w, 34.0f);
        p.Rect(x, 96.0f, w, 34.0f, on ? Rgb(255, 255, 255, 0.90f) : hot ? (p.in.lmb_down ? Rgb(50, 65, 75) : Rgb(90, 120, 140)) : Rgb(40, 55, 65));
        Say(p, x + w * 0.5f, 111.2f - 0.73f * size, t.text, size, 1, on ? kInk : kWhite, 1.0f, w - 4.0f);
        if ((hot && p.in.lmb_clicked) || (p.live && p.in.typed_char == static_cast<char>('1' + static_cast<int>(i)))) s.tab = t.tab;
        x += w + 2.0f;
    }

    switch (s.tab) {
    case RoundTab::Board:    RoundBoard(p, 1.0f); break;
    case RoundTab::Best:     TabBest(p, *p.ctx.frame, OwnTeam(*p.ctx.frame)); break;
    case RoundTab::Assignments: s.assignments.ShowRound(p, 100.0f); break;
    case RoundTab::Unlocks:  TabUnlocks(p, s, r); break;
    case RoundTab::Awards:   TabAwards(p, s, r); break;
    case RoundTab::Vehicles: TabVehicles(p, s, r); break;
    case RoundTab::Kits:     TabKits(p, r); break;
    case RoundTab::Stats:    TabStats(p, m, r); break;
    }

    // TC has only QUIT, the next round comes from its server
    const bool quit = p.Button(95.0f, 630.0f, 100.0f, 35.0f, Txt("ID_M_IGMMP_QUIT", "QUIT"));
    if (!p.ctx.is_multiplayer) {
        if (p.Button(198.0f, 630.0f, 140.0f, 35.0f, "NEXT MAP")) act.type = MenuActionType::NextMap;
        if (p.Button(984.0f, 630.0f, 200.0f, 35.0f, "NEXT ROUND", TcBtn::Main, 20.0f)) act.type = MenuActionType::PlayAgain;
    }
    // It asks first, as TC does: SKIP was at the same place a moment ago
    p.live = true;
    if (s.leaving) {
        Cover(p, 0.55f);
        DarkBox(p, 440.0f, 285.0f, 400.0f, 150.0f);
        Corners(p, 440.0f, 285.0f, 400.0f, 150.0f);
        Say(p, 640.0f, 308.0f, "LEAVE THIS MATCH?", 32.0f, 1, kWhite, 1.0f, 370.0f);
        if (p.Button(460.0f, 380.0f, 170.0f, 35.0f, Txt("ID_M_YES", "YES"))) act.type = MenuActionType::DisconnectToMainMenu;
        if (p.Button(650.0f, 380.0f, 170.0f, 35.0f, Txt("ID_M_NO", "NO")) || p.in.escape) s.leaving = false;
    } else if (quit) {
        s.leaving = true;
    }
    return act;
}

MenuAction TcMenu::RoundEnd(TcPen& p) {
    MenuAction act;
    const RenderFrameData& f = *p.ctx.frame;
    const TcMatchHud& m = f.hud.tc;
    const TcRoundEnd& r = m.round_end;
    if (!round_) {
        round_ = std::make_shared<TcRoundShow>();
        round_->since = p.ctx.time_sec;
    }
    if (r.active && !r.shown) { // first the picture goes
        round_.reset();
        p.dl.show_cursor = false;
        p.dl.draw_ingame_hud = r.display01 > 0.0f;
        return act;
    }

    // The clock may run out in the simulation or here
    if (r.next_round_sec > 0.0f) end_countdown_ = r.next_round_sec;
    else if (end_countdown_ > 0.0f && !p.ctx.is_multiplayer) { end_countdown_ = 0.0f; act.type = MenuActionType::PlayAgain; return act; }

    TcRoundShow& s = *round_;
    const auto turn = [&](RoundPage to) { s.page = to; s.since = p.ctx.time_sec; };
    // After what the round has brought come the assignments it has moved on, if there are any (eorassignmentsscreen)
    constexpr float kAssignments = 4.5f;
    const auto moved = [] { const sim::TcCareer* c = TcCareerInUse(); return c && !TcAssignmentsOfRound(*c).empty(); };
    const auto next = [&] { turn(s.page == RoundPage::Progress && moved() ? RoundPage::Assignments : RoundPage::Tabs); };
    float age = p.ctx.time_sec - s.since;
    const bool go = p.in.enter || (p.in.lmb_clicked && age > 0.3f);
    if (s.page == RoundPage::Winner && (go || age >= r.board_at)) turn(RoundPage::Board);
    else if (s.page == RoundPage::Board && (go || age >= r.progress_at - r.board_at)) turn(RoundPage::Dark);
    else if (s.page == RoundPage::Dark && age >= r.page_fade_s) {
        turn(r.career.levels.empty() ? RoundPage::Tabs : RoundPage::Progress);
        if (s.page == RoundPage::Progress) s.Plan(r, end_countdown_ > 0.0f ? std::max(8.0f, end_countdown_ - 8.0f - (moved() ? kAssignments : 0.0f)) : 0.0f);
    } else if ((s.page == RoundPage::Progress && (p.in.enter || age >= s.length)) || (s.page == RoundPage::Assignments && (p.in.enter || age >= kAssignments))) next();
    age = p.ctx.time_sec - s.since;

    const uint8_t own = OwnTeam(f);
    const float in = Unit(age / 0.35f);
    p.dl.show_cursor = s.page >= RoundPage::Progress;
    if (s.page == RoundPage::Winner) {
        Backdrop(p, 0.35f * in);
        Verdict(p, own, false, in);
        return act;
    }
    if (s.page == RoundPage::Board || s.page == RoundPage::Dark) {
        const GameMode mode = static_cast<GameMode>(m.mode);
        Backdrop(p, 0.50f);
        if (mode == GameMode::SquadRush || mode == GameMode::SquadDeathmatch) RoundBoard(p, 1.0f);
        else Scoreboard(p, true);
        if (s.page == RoundPage::Dark) Cover(p, r.page_fade_s > 0.0f ? age / r.page_fade_s : 1.0f);
        return act;
    }

    Backdrop(p, 0.76f);
    Heading(p, end_countdown_);
    if (s.page == RoundPage::Progress) {
        DrawProgress(p, s, age);
        const int step = static_cast<int>(s.StepAt(age));
        for (int k = s.heard + 1; k <= step; ++k) { // the sounds of the page, as MenuAction has them
            using Do = Step::Do;
            const Do what = s.steps[static_cast<size_t>(k)].what;
            const auto sound = [&](audio::AudioEngine::UiSound q) { act.ui_sound = static_cast<uint8_t>(static_cast<int>(q) + 1); };
            if (what == Do::Come) sound(audio::AudioEngine::UiSound::Item);
            else if (what == Do::Rank) sound(audio::AudioEngine::UiSound::Promotion);
            else if (what == Do::Unlock || what == Do::RankUnlock) sound(audio::AudioEngine::UiSound::Unlock);
        }
        s.heard = std::max(s.heard, step);
        if (p.Button(95.0f, 630.0f, 100.0f, 35.0f, Txt("ID_M_SKIP", "SKIP"))) next();
        Cover(p, 1.0f - in);
        return act;
    }
    if (s.page == RoundPage::Assignments) {
        Say(p, 640.0f, 90.0f, Txt("ID_M_ASSIGNMENTS", "ASSIGNMENTS"), 32.0f, 1);
        // Who wants to read about one of them stays with them
        if (s.assignments.ShowRound(p, age)) {
            s.tab = RoundTab::Assignments;
            next();
        }
        if (age >= 1.0f && s.heard >= 0) {
            act.ui_sound = static_cast<uint8_t>(static_cast<int>(audio::AudioEngine::UiSound::Assignments) + 1);
            s.heard = -1;
        }
        if (p.Button(95.0f, 630.0f, 100.0f, 35.0f, Txt("ID_M_SKIP", "SKIP"))) next();
        return act;
    }
    act = RoundTabs(p);
    if (r.career.levels.empty()) Cover(p, 1.0f - in);   // straight out of the dark
    if (act.type != MenuActionType::None) end_countdown_ = 0.0f;
    return act;
}

} // namespace turncoat::ui

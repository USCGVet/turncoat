#include "tc_battlelog_parts.h"

#include <map>

namespace turncoat::ui::battlelog {

std::string Num(int64_t n) {
    std::string s = std::to_string(std::max<int64_t>(0, n));
    for (size_t at = s.size(); at > 3u; at -= 3u) s.insert(at - 3u, ",");
    return s;
}

std::string Ratio(double a, double b) {
    if (a <= 0.0 && b <= 0.0) return "-";
    char t[32];
    std::snprintf(t, sizeof(t), "%.2f", a / std::max(1.0, b));
    return t;
}

std::string Percent(double part, double all) {
    if (all <= 0.0) return "-";
    char t[32];
    std::snprintf(t, sizeof(t), "%.1f%%", 100.0 * part / all);
    return t;
}

std::string TimeText(int32_t seconds) {
    const int32_t s = seconds;
    if (s <= 0) return "-";
    char t[32];
    if (s >= 3600) std::snprintf(t, sizeof(t), "%dH %02dM", s / 3600, s / 60 % 60);
    else std::snprintf(t, sizeof(t), "%dM %02dS", s / 60, s % 60);
    return t;
}

std::string DayText(int64_t date) {
    static constexpr const char* kMonths[12] = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};
    const int month = static_cast<int>(date / 1000000 % 100);
    if (month < 1 || month > 12) return "-";
    char t[32];
    std::snprintf(t, sizeof(t), "%d %s %d", static_cast<int>(date / 10000 % 100), kMonths[month - 1], static_cast<int>(date / 100000000));
    return t;
}

std::string Ago(int64_t date) {
    if (date <= 0) return "-";
    const int32_t days = sim::TcDaysBetween(date, sim::TcDateNow());
    if (days < 0 || days > 6) return DayText(date);
    if (days > 1) return std::to_string(days) + " DAYS AGO";
    char t[32];
    std::snprintf(t, sizeof(t), "%s %02d:%02d", days == 0 ? "TODAY" : "YESTERDAY", static_cast<int>(date / 100 % 100), static_cast<int>(date % 100));
    return t;
}

namespace {

struct Guns {
    std::map<std::string, Gun> by_code;
    std::vector<std::string> fired, others;
};

const char* KindOf(const TcAwards& a, int32_t category) {
    static constexpr struct { const char* code; const char* kind; } kKinds[] = {
        {"wahA", "ASSAULT RIFLE"}, {"wahC", "CARBINE"}, {"wahM", "LMG"}, {"wahSR", "SNIPER RIFLE"}, {"wahSG", "SHOTGUN"}, {"wahSM", "PDW"},
        {"whP", "PISTOL"}, {"wasXB", "CROSSBOW"}, {"wahU", "UNDER THE BARREL"}, {"wahL", "LAUNCHER"}, {"waE", "EXPLOSIVE"}, {"wasK", "KNIFE"},
    };
    for (; category >= 0; category = a.categories[static_cast<size_t>(category)].parent) {
        for (const auto& k : kKinds) if (a.categories[static_cast<size_t>(category)].code == k.code) return k.kind;
    }
    return "TOOL";
}

// Several things can go by one code: the M9 with and without a lamp, or the M16A3 and the M16A4, whose kills TC counts together.
// The first gives the picture.
const Guns& AllGuns() {
    static Guns guns;
    static const TcAwards* from = nullptr;                        // every map has rules of its own
    static size_t codes = 0u;
    const sim::TcCareer* career = TcCareerInUse();
    const TcAwards* a = career && career->Rules() ? &career->Rules()->awards : nullptr;
    if (!a || (a == from && a->categories.size() == codes)) return guns;
    from = a;
    codes = a->categories.size();
    guns = {};
    const auto put = [&](int32_t category, const TcUiName& ui, bool gadget, bool both_names) {
        if (category < 0) return;
        const std::string& code = a->categories[static_cast<size_t>(category)].code;
        const auto [it, added] = guns.by_code.try_emplace(code);
        Gun& g = it->second;
        const std::string name = NameOfItem(ui);
        if (!added) {
            if (both_names && g.name != name) g.name += " / " + name;
            return;
        }
        g.name = name;
        g.picture = ui.picture;
        g.kind = KindOf(*a, category);
        g.category = category;
        if (const int32_t star = a->Award("ssha" + code); star >= 0 && !a->awards[static_cast<size_t>(star)].criteria.empty()) {
            g.star = a->awards[static_cast<size_t>(star)].criteria[0].need;
        }
        (gadget ? guns.others : guns.fired).push_back(code);
    };
    for (size_t i = 1u; i < a->gun.size(); ++i) put(a->gun[i], TcPrimaryUi(static_cast<PrimaryWeaponId>(i)), false, true);
    for (size_t i = 1u; i < a->sidearm.size(); ++i) put(a->sidearm[i], TcSidearmUi(static_cast<uint8_t>(i), 1u), false, false);
    put(a->knife, TcKnifeUi(0u), true, false);
    put(a->grenade, {"weapons/grenade", "", "", "M67 GRENADE"}, true, false);
    for (uint8_t side = 1u; side <= 2u; ++side) {
        const std::vector<int32_t>& of = a->gadget[side - 1u];
        for (size_t i = 0u; i < of.size(); ++i) put(of[i], TcGadgetUi(static_cast<KitGadgetId>(i), side), true, false);
    }
    return guns;
}

} // namespace

const Gun& GunOf(const std::string& code) {
    const Guns& all = AllGuns();
    if (const auto it = all.by_code.find(code); it != all.by_code.end()) return it->second;
    static std::map<std::string, Gun> strange;                     // of a map or an expansion that is not here
    Gun& g = strange[code];
    if (g.name.empty()) g.name = UpperText(code);
    return g;
}

const std::vector<std::string>& GunCodes(bool gadgets) { return gadgets ? AllGuns().others : AllGuns().fired; }

int32_t Count(const sim::TcCareer* c, TcStat stat, std::string_view x, std::string_view y, TcSpan span) {
    if (!c || !c->Rules()) return 0;
    const TcAwards& a = c->Rules()->awards;
    const auto is = [&](int32_t category, std::string_view code) {
        return category < 0 ? code.empty() : a.categories[static_cast<size_t>(category)].code == code;
    };
    for (size_t i = 0u; i < a.statistics.size(); ++i) {
        const TcCriterion& s = a.statistics[i];
        if (s.stat == static_cast<int32_t>(stat) && s.span == span && is(s.x, x) && is(s.y, y)) return c->Statistic(i);
    }
    return 0;
}

int32_t Score(const sim::TcCareer& c) {
    int64_t all = 0;
    for (size_t k = 0u; k < 4u; ++k) all += c.ClassPoints(k);
    for (size_t v = 0u; v < kTcVehicleClasses; ++v) all += c.VehiclePoints(v);
    return static_cast<int32_t>(std::min<int64_t>(all, 2000000000));
}

std::string RankTitle(const TcRules* rules, uint32_t rank) {
    if (!rules || rank >= rules->career.ranks.size()) return {};
    return UpperText(Txt(rules->career.ranks[rank].name_id.c_str(), ""));
}

// ---- Drawing --------------------------------------------------------------------------------------------------------

void RankPicture(TcPen& p, uint32_t rank, float x, float y, float side) {
    if (rank == 0u) return;
    char name[32];
    std::snprintf(name, sizeof(name), "ranks/rank%03u", std::min(rank, 45u)); // 45 = colonel, the last picture
    p.Persistence(name, x, y, side, side);
}

std::string Award(TcPen& p, const std::string& code, int32_t times, float x, float y, float w, float h) {
    const sim::TcCareer* c = TcCareerInUse();
    const int32_t i = c && c->Rules() ? c->Rules()->awards.Award(code) : -1;
    std::string name = UpperText(code);
    if (i >= 0) {
        const TcAward& a = c->Rules()->awards.awards[static_cast<size_t>(i)];
        const float side = a.group == TcAwardGroup::Ribbon ? std::min(w, h * 1.9f) : a.group == TcAwardGroup::Assignment ? w : std::min(w, h);
        p.Contain("ui/art/persistence/" + a.image, x + (w - side) * 0.5f, y + (h - side) * 0.5f, side, side); // ribbons and assignments are strips
        name = UpperText(Txt(a.name.c_str(), code.c_str()));
    } else if (code.rfind("rank", 0) == 0) {
        const uint32_t rank = static_cast<uint32_t>(std::atoi(code.c_str() + 4));
        RankPicture(p, rank, x + (w - h) * 0.5f, y, h);
        return "RANK " + std::to_string(rank);
    }
    if (times > 1) p.Bold(x + w - 3.0f, y + 13.0f, "x" + Num(times), 13.0f, TcLook::Orange, 2);
    return name;
}

void Bar(TcPen& p, float x, float y, float w, float h, float share) {
    p.Rect(x, y, w, h, Rgb(190, 215, 228, 0.16f));
    p.Rect(x, y, w * std::clamp(share, 0.0f, 1.0f), h, Rgb(104, 180, 220, 0.95f));
}

void Stars(TcPen& p, float right, float y, int32_t n) {
    if (n <= 0) return;
    const std::string many = std::to_string(n);
    p.Bold(right, y + 14.0f, many, 14.0f, TcLook::Orange, 2);
    p.Persistence("award/servicestar", right - p.Width(many, 14.0f, TcFace::MenuBold) - 21.0f, y - 1.0f, 20.0f, 20.0f);
}

bool Box(TcPen& p, float x, float y, float w, float h, std::string_view title, std::string_view right, bool leads) {
    constexpr float kHead = 26.0f;
    const bool hot = leads && p.Hot(x, y, w, kHead);
    p.Down(x, y, w, kHead, hot ? Rgb(70, 128, 166, 0.95f) : Rgb(48, 110, 147, 0.92f), hot ? Rgb(60, 112, 146, 0.95f) : Rgb(38, 88, 118, 0.92f));
    p.Bold(x + 10.0f, y + 18.5f, title, 16.0f, TcLook::Hud, 0, w - 20.0f);
    if (!right.empty()) p.Bold(x + w - (leads ? 24.0f : 10.0f), y + 18.0f, right, 14.0f, TcLook::Hud, 2, w * 0.5f);
    if (leads) p.Tri(x + w - 15.0f, y + 8.0f, x + w - 8.0f, y + 13.0f, x + w - 15.0f, y + 18.0f, Rgb(255, 255, 255, 0.9f));
    p.Panel(x, y + kHead, w, h - kHead);
    return hot && p.in.lmb_clicked;
}

void Nothing(TcPen& p, float x, float y, float w, float h, std::string_view what, std::string_view why) {
    const float mid = x + w * 0.5f, size = w > 500.0f ? 24.0f : 17.0f, small = w > 500.0f ? 16.0f : 13.5f;
    const std::vector<std::string> lines = p.Wrap(why, small, w - 24.0f, 3u);
    float base = y + (h - static_cast<float>(lines.size()) * (small + 4.0f)) * 0.5f + size * 0.3f;
    p.Bold(mid, base, what, size, TcLook::Dim, 1, w - 16.0f);
    for (const std::string& l : lines) p.Text(mid, base += small + 5.0f, l, small, TcLook::Dim, 1);
}

bool Link(TcPen& p, float x, float base, std::string_view name, float size, float w, TcLook look) {
    size = p.NameSize(name, size, w);
    const std::string t = p.Fit(name, size, w);
    const float tw = p.Width(t, size, TcFace::MenuBold);
    const bool hot = p.Hot(x - 2.0f, base - size, tw + 4.0f, size + 5.0f);
    p.Bold(x, base, t, size, look);
    if (hot) p.Rect(x, base + 2.5f, tw, 1.0f, Rgb(255, 255, 255, 0.85f));
    return hot && p.in.lmb_clicked;
}

std::string NameOf(std::string_view key) { return std::string(key.substr(0u, key.find('\n'))); }

float WhoMark(TcPen& p, TcPlayedBy by, float x, float mid) {
    if (by == TcPlayedBy::Bot) return 0.0f;
    if (by == TcPlayedBy::Ai) {
        p.AiMark(x + 11.0f, mid, 6.8f);
        return 21.0f;
    }
    p.Bold(x + 5.0f, mid + 3.6f, "HUMAN", 10.0f, TcLook::Orange);
    return p.Width("HUMAN", 10.0f, TcFace::MenuBold) + 7.0f;
}

int32_t PointsOf(const sim::TcCareer* c, const sim::TcPeople::Person& o) {
    return o.score + (c && o.mind != TcPlayedBy::Ai ? c->PointsBefore(o.name) : 0); // a bot has played before; an AI begins like everybody else
}

Result ResultFor(const sim::TcPeople::Battle& b, uint8_t team) {
    if (!b.over) return {"LEFT EARLY", TcLook::Dim, TcBar::Dark, 0};
    if (b.winner == 0u) return {"DRAW", TcLook::Hud, TcBar::Teal, 2};
    return b.winner == team ? Result{"VICTORY", TcLook::Friend, TcBar::Friend, 3} : Result{"DEFEAT", TcLook::Warning, TcBar::Enemy, 1};
}

void Scroll(TcPen& p, float& at, float x, float y, float w, float h, float all, float step) {
    const float most = std::max(0.0f, all - h);
    if (p.in.wheel_delta != 0 && p.Over(x, y, w, h)) at -= (p.in.wheel_delta > 0 ? 1.0f : -1.0f) * step;
    if (most > 0.5f) {
        constexpr float kBar = 5.0f;
        const float bx = x + w - kBar, len = std::max(24.0f, h * h / all);
        if (p.in.lmb_down && p.Over(bx - 3.0f, y, kBar + 8.0f, h)) at = std::clamp((p.my - y - len * 0.5f) / std::max(1.0f, h - len), 0.0f, 1.0f) * most;
        at = std::clamp(at, 0.0f, most);
        p.Rect(bx, y, kBar, h, Rgb(170, 215, 240, 0.10f));
        p.Rect(bx, y + (h - len) * at / most, kBar, len, Rgb(170, 215, 240, 0.60f));
    }
    at = std::clamp(at, 0.0f, most);
}

void Heads(TcPen& p, TcBattlelog::List* list, float x, float y, const Head* heads, size_t n) {
    constexpr float kH = 26.0f;
    for (size_t i = 0u; i < n; ++i) {
        const Head& h = heads[i];
        const float w = h.w - (i + 1u < n ? 1.0f : 0.0f), bar = i + 1u < n ? 0.0f : kBarRoom;
        const bool hot = list && p.Hot(x, y, w, kH), on = list && static_cast<int>(i) == list->sort;
        p.Down(x, y, w, kH, hot ? Rgb(70, 128, 166, 0.95f) : Rgb(48, 110, 147, 0.92f), hot ? Rgb(60, 112, 146, 0.95f) : Rgb(38, 88, 118, 0.92f));
        const float room = w - (on ? 27.0f : 14.0f);
        if (h.text) p.Bold(x + 9.0f, y + 18.0f, h.name, 14.0f, TcLook::Hud, 0, room);
        else p.Bold(x + h.w - bar - (on ? 21.0f : 9.0f), y + 18.0f, h.name, 14.0f, TcLook::Hud, 2, room - bar);
        if (on) {
            const float mid = x + w - bar - 11.0f, k = list->up ? 4.0f : -4.0f;
            p.Tri(mid, y + 13.0f - k, mid - 5.0f, y + 13.0f + k, mid + 5.0f, y + 13.0f + k, Rgb(255, 255, 255, 0.9f));
        }
        if (hot && p.in.lmb_clicked) {
            *list = {static_cast<int>(i), on ? !list->up : h.text, 0.0f, -1};
        }
        x += h.w;
    }
}

} // namespace turncoat::ui::battlelog

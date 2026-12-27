#pragma once

// What the pages of the Battlelog are put together from: numbers and dates as text, the names behind TC's codes, boxes and lists.

#include "../core/tc_rules.h"
#include "../sim/tc_career.h"
#include "../sim/tc_people.h"
#include "tc_battlelog.h"
#include "tc_menu.h"
#include "tc_menu_pen.h"

namespace turncoat::ui::battlelog {

constexpr float kX = 96.0f, kW = 1088.0f, kRight = kX + kW;        // the menu leaves 96 free on both sides
constexpr float kY = 176.0f, kEnd = 662.0f;                        // below the two lines of tabs, above the hints
constexpr float kGap = 8.0f;

// ---- Text ----
std::string Num(int64_t n);                                        // 1,234,567
std::string Ratio(double a, double b);                             // "1.53"; nothing at all is "-"
std::string Percent(double part, double all);
std::string TimeText(int32_t seconds);                             // "3H 05M", "-"
std::string DayText(int64_t date);                                 // "24 DEC 2026", from 202612241905
std::string Ago(int64_t date);                                     // "TODAY 19:05", later "3 DAYS AGO", and then the day

// ---- TC's codes ----
struct Gun {
    std::string name;
    const char* picture = "";                                      // inside ui/art/persistence/, four times as wide as high
    const char* kind = "";
    int32_t category = -1;
    int32_t star = 0;                                              // kills for every service star
};
const Gun& GunOf(const std::string& code);
// Every weapon there is, once: what is fired, or (`gadgets`) what is thrown, laid and swung
const std::vector<std::string>& GunCodes(bool gadgets);
// One of the numbers TC keeps about a career; x and y are codes of categories
int32_t Count(const sim::TcCareer* c, TcStat stat, std::string_view x = {}, std::string_view y = {}, TcSpan span = TcSpan::Always);
int32_t Score(const sim::TcCareer& c);                            // earned in the rounds, without what awards have brought
std::string RankTitle(const TcRules* rules, uint32_t rank);

// ---- Drawing ----
void RankPicture(TcPen& p, uint32_t rank, float x, float y, float side); // the large one, nothing for a recruit
// Something the player has won, by the code in TcRoundReport, in the middle of that room. Returns what it is called
std::string Award(TcPen& p, const std::string& code, int32_t times, float x, float y, float w, float h);
void Bar(TcPen& p, float x, float y, float w, float h, float share);
void Stars(TcPen& p, float right, float y, int32_t n);            // a star and how many
// A box with a title; returns true if somebody has clicked on that. `leads`: there is something to be opened
bool Box(TcPen& p, float x, float y, float w, float h, std::string_view title, std::string_view right = {}, bool leads = false);
void Nothing(TcPen& p, float x, float y, float w, float h, std::string_view what, std::string_view why = {});
// Somebody's name; true if it was clicked
bool Link(TcPen& p, float x, float base, std::string_view name, float size, float w, TcLook look = TcLook::Hud);
void Scroll(TcPen& p, float& at, float x, float y, float w, float h, float all, float step);

struct Result { const char* text; TcLook look; TcBar bar; int worth; }; // of a round, and how much better one is than another
Result ResultFor(const sim::TcPeople::Battle& b, uint8_t team);

// ---- Who thinks for them ----
std::string NameOf(std::string_view key);                         // the gamer tag in a key of sim/tc_people.h
float WhoMark(TcPen& p, TcPlayedBy by, float x, float mid);        // behind their name: AI, human, nothing for a bot. How wide it is
int32_t PointsOf(const sim::TcCareer* c, const sim::TcPeople::Person& o); // those their rank comes from
inline int32_t OnTheField(const sim::TcPeople::Person& o) { return o.class_s[0] + o.class_s[1] + o.class_s[2] + o.class_s[3]; }
inline int64_t PerMinute(int32_t score, int32_t seconds) { return seconds >= 60 ? static_cast<int64_t>(score) * 60 / seconds : -1; }

// ---- Lists ----
constexpr float kBarRoom = 8.0f;                                   // beside the lines, for the bar that scrolls them
struct Head { const char* name; float w; bool text; };             // text stands left and is sorted from A, numbers right and from the greatest

inline float XOf(const Head* heads, size_t i) {
    float x = 0.0f;
    for (size_t k = 0u; k < i; ++k) x += heads[k].w;
    return x;
}

// The titles above the columns; with a `list` a click on one sorts by it, and another turns the order round
void Heads(TcPen& p, TcBattlelog::List* list, float x, float y, const Head* heads, size_t n);

template <size_t N>
void Cell(TcPen& p, const Head (&heads)[N], float x, size_t i, float base, std::string_view text, TcLook look = TcLook::Hud, float size = 15.0f, float indent = 0.0f) {
    const float w = heads[i].w - (i + 1u < N ? 0.0f : kBarRoom), left = x + XOf(heads, i), room = w - 14.0f - indent;
    if (heads[i].text) size = p.NameSize(text, size, room, TcFace::MenuMedium);
    if (heads[i].text) p.Text(left + 9.0f + indent, base, p.Fit(text, size, room, TcFace::MenuMedium), size, look);
    else p.Text(left + w - 9.0f, base, text, size, look, 2, room);
}

// The lines below the heads: wheel and arrow keys go through them, a click or ENTER opens one if `opens`. Returns it, -1 = none
template <class Line>
int Lines(TcPen& p, TcBattlelog::List& list, float x, float y, float w, float h, float row, int n, bool opens, const Line& line) {
    p.Rect(x, y, w, h, Rgb(6, 10, 13, 0.55f));
    int opened = -1;
    list.at = opens ? std::min(list.at, n - 1) : -1;
    const float all = row * static_cast<float>(n);
    if (p.in.step_y != 0 && n > 0) {
        if (opens) {
            list.at = list.at < 0 ? 0 : std::clamp(list.at + p.in.step_y, 0, n - 1);
            const float top = row * static_cast<float>(list.at);
            if (top < list.scroll) list.scroll = top;
            else if (top + row > list.scroll + h) list.scroll = top + row - h;
        } else {
            list.scroll += row * static_cast<float>(p.in.step_y);
        }
    }
    if (p.in.enter && list.at >= 0) opened = list.at;
    Scroll(p, list.scroll, x, y, w, h, all, row * 3.0f);
    p.Clip(x, y, w, h);
    const bool inside = p.my >= y && p.my < y + h;
    for (int i = static_cast<int>(list.scroll / row); i < n; ++i) {
        const float top = y + row * static_cast<float>(i) - list.scroll;
        if (top >= y + h) break;
        const bool hot = opens && inside && p.Hot(x, top, w - kBarRoom, row - 2.0f);
        p.Row(x, top, w - kBarRoom, row - 2.0f, i == list.at, hot);
        line(i, top);
        if (!hot || !p.in.lmb_clicked) continue;
        list.at = i;
        opened = i;
    }
    p.Unclip();
    return opened;
}

} // namespace turncoat::ui::battlelog

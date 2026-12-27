#include "tc_menu.h"

#include "tc_menu_lines.h"
#include "tc_menu_pen.h"

#include "../sim/tc_career.h"

#include <initializer_list>

namespace turncoat::ui {

// What this game adds to TC's rules, and what has to do with the player
MenuAction TcMenu::OwnRules(TcPen& p, OptionsState& o) {
    MenuAction act;
    constexpr float kW = 1088.0f, kSide = 464.0f;          // where the choices begin
    constexpr float kNoteStep = 16.5f;                     // the page is full
    Lines l{ p, kW, option_row_, naming_ };
    // Several things side by side, and below them what they mean. Returns the chosen one.
    const auto one_of = [&](const char* name, int now, std::initializer_list<const char*> choices, const char* note) {
        l.Line(name, kSide - 20.0f);
        const int n = static_cast<int>(choices.size());
        const float w = (kW - kSide) / static_cast<float>(n);
        if (l.Sideways() != 0) now = (std::max(now, 0) + n + l.Sideways()) % n;
        int i = 0;
        for (const char* c : choices) {
            const float x = kX + kSide + w * static_cast<float>(i);
            const bool hot = p.Hot(x, l.y, w - 2.0f, kRow);
            if (hot && p.in.lmb_clicked) now = i;
            p.Row(x, l.y, w - 2.0f, kRow, i == now, hot);
            p.Bold(x + 0.5f * w - 1.0f, l.y + kBase, c, 16.0f, i == now ? TcLook::Hud : TcLook::Dim, 1, w - 14.0f);
            ++i;
        }
        l.Next();
        l.Note(note, kNoteStep);
        return now;
    };

    l.Heading("THE MATCH");
    o.match_waits = one_of("WHEN A MATCH STARTS", o.match_waits ? 0 : 1, {"IT WAITS UNTIL I DEPLOY", "IT STARTS WITHOUT ME"},
                           "Without you the others begin at once. Look around in the menus and join whenever you like.") == 0;
    o.rules.quick_respawn = one_of("BACK AFTER A DEATH", o.rules.quick_respawn ? 0 : 1, {"QUICK: 3 SECONDS", "AS IN TC: 15 SECONDS"},
                                   "Quick counts from the moment you give up or nobody can save you. TC counts from going down, however early you give up.") == 0;
    o.earn_unlocks = one_of("WEAPONS AND GEAR", o.earn_unlocks ? 1 : 0, {"UNLOCK EVERYTHING", "EARN THEM AS IN TC"},
                            "Points, ribbons, medals and dog tags are counted either way. It takes effect the next time you deploy.") == 1;
    static constexpr uint16_t kDarkFor[] = {0u, 30u, 60u, 120u, TcHouseRules::kForGood};
    int dark = static_cast<int>(std::size(kDarkFor)) - 1;
    while (dark >= 0 && kDarkFor[dark] != o.rules.power_cuts) --dark; // the file may have any other number
    dark = one_of("POWER CUTS", dark, {"NONE", "BACK IN 30 S", "60 S", "2 MINUTES", "ONLY BY HAND"},
                  "The grey cabinets in Operation M\303\251tro cut the power of a hall: its lights, elevators and escalators. TC never had this.");
    if (dark >= 0) o.rules.power_cuts = kDarkFor[dark];
    static constexpr uint16_t kIq[] = {70u, 85u, 100u, 115u, 130u};
    int iq = static_cast<int>(std::size(kIq)) - 1;
    while (iq >= 0 && kIq[iq] != o.rules.bots_iq) --iq;    // the file may have any other number
    iq = one_of("AVERAGE IQ OF THE BOTS", iq, {"70 POTATOES", "85 CASUALS", "100 PEOPLE", "115 REGULARS", "130 TRYHARDS"},
                "How well they aim, how fast they react and what they notice, on both sides. There are still bright and slow ones: two in three are within 15 of it.");
    if (iq >= 0) o.rules.bots_iq = kIq[iq];
    l.y += 4.0f;
    l.Heading("SPIES");
    o.rules.overrule_bots = one_of("A BOT HAS THE PLACE I WANT", o.rules.overrule_bots ? 0 : 1, {"MINE WHEN THE BOT FALLS", "THE BOT KEEPS IT"},
                                   "The spy's place and those in the spy's squad. Yours is kept for you until that bot falls.") == 0;
    static constexpr uint16_t kOneIn[] = {0u, 40u, 20u, 10u};
    int often = static_cast<int>(std::size(kOneIn)) - 1;
    while (often >= 0 && kOneIn[often] != o.rules.knife_check_one_in) --often; // the file may have any other number
    often = one_of("BOTS TEST PEOPLE WITH A KNIFE", often, {"NEVER", "1 IN 40", "1 IN 20", "1 IN 10"},
                   "So many of those who see one of their own with a knife go after them and fire a test shot. It exposes a spy and does no harm to a comrade.");
    if (often >= 0) o.rules.knife_check_one_in = kOneIn[often];
    l.y += 4.0f;
    l.Heading("YOU");
    {
        l.Line("YOUR CLAN TAG AND NAME", kSide - 20.0f);
        const float x = kX + kSide, w = kW - kSide - 2.0f, tag_w = 84.0f;
        const bool hot_tag = p.Hot(x, l.y, tag_w, kRow), hot_name = p.Hot(x + tag_w + 2.0f, l.y, w - tag_w - 2.0f, kRow);
        if (naming_) {
            const bool hot = naming_clan_ ? hot_tag : hot_name;
            const char c = p.in.typed_char;
            if (p.in.backspace && !name_.empty()) name_.pop_back();
            if (naming_clan_ ? !TcClanTag(std::string(1u, c)).empty() && name_.size() < kTcClanMost : TcNameLetter(c) && name_.size() < kTcNameMost) name_.push_back(c);
            if (p.in.escape || p.in.enter || (p.in.lmb_clicked && !hot)) {
                if (!p.in.escape && naming_clan_) o.clan_tag = name_;
                else if (!p.in.escape && !name_.empty()) o.player_name = name_;
                naming_ = false;
            }
        } else if ((hot_tag || hot_name) && p.in.lmb_clicked) {
            naming_ = true;
            naming_clan_ = hot_tag;
            name_ = hot_tag ? o.clan_tag : o.player_name;
        }
        const auto box = [&](float left, float wide, bool clan, bool hot, const std::string& now) {
            const bool on = naming_ && naming_clan_ == clan;
            const bool line_shown = on && std::fmod(p.ctx.time_sec, 1.0f) < 0.6f;
            p.Row(left, l.y, wide, kRow, on, hot);
            p.Bold(left + 0.5f * wide, l.y + kBase, on ? name_ + (line_shown ? "|" : "") : now, 16.0f, on ? TcLook::Hud : clan && o.clan_tag.empty() ? TcLook::Dim : TcLook::Friend, 1, wide - 14.0f);
        };
        box(x, tag_w, true, hot_tag, o.clan_tag.empty() ? "NO CLAN" : "[" + o.clan_tag + "]");
        box(x + tag_w + 2.0f, w - tag_w - 2.0f, false, hot_name, o.player_name);
        l.Next();
        l.Note("Click to change them. The tag has up to 4 letters or digits, and your squad wears it too. The name has up to 16, also - and _", kNoteStep);
    }
    {
        const int rank = TcCareerInUse() ? static_cast<int>(TcCareerInUse()->Rank()) : static_cast<int>(p.ctx.frame ? p.ctx.frame->hud.tc.rank : 0);
        l.Line(("YOUR CAREER: RANK " + std::to_string(rank)).c_str(), kSide - 20.0f);
        const float x = kX + kSide, w = kW - kSide - 2.0f;
        const bool sure = p.ctx.time_sec < sure_until_, hot = p.Hot(x, l.y, w, kRow);
        p.Row(x, l.y, w, kRow, sure, hot);
        p.Bold(x + 0.5f * w, l.y + kBase, sure ? "SURE? CLICK ONCE MORE" : "START OVER AT THE LOWEST RANK", 16.0f, sure ? TcLook::Warning : TcLook::Hud, 1, w - 14.0f);
        if (hot && p.in.lmb_clicked) {
            if (sure) act.type = MenuActionType::RestartCareer;
            sure_until_ = sure ? -1.0f : p.ctx.time_sec + 4.0f;
        }
        l.Next();
        l.Note("Rank, points, awards and dog tags start from nothing. The old ones are kept in a file.", kNoteStep);
    }
    static constexpr uint8_t kSpirits[] = {1u, 2u, 0u};
    const int spirit = one_of("HOLIDAY SPIRIT", o.holiday_spirit == 1u ? 0 : o.holiday_spirit == 2u ? 1 : 2, {"24-26 DEC", "ALWAYS", "OFF"},
                              "Everybody dresses up for Christmas, and so does the server's humour. The match itself stays the same.");
    o.holiday_spirit = kSpirits[spirit];
    option_rows_ = l.count;
    return act;
}

} // namespace turncoat::ui

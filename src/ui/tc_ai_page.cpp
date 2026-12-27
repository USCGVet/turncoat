#include "tc_ai_page.h"

#include "tc_menu_lines.h"
#include "tc_menu_pen.h"

#include <algorithm>
#include <initializer_list>
#include <vector>

namespace turncoat::ui {
namespace {

constexpr float kW = 1088.0f, kSide = 300.0f, kNote = 17.0f;

std::string Loud(const std::string& s) {
    std::string t = s;
    for (char& c : t) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return t;
}

} // namespace

MenuAction TcAiPage::Show(TcPen& p, OptionsState& o, float y) {
    MenuAction act;
    static const AiTableView kNobody;
    const AiTableView& table = p.ctx.ai != nullptr ? *p.ctx.ai : kNobody;
    const OptionsState before = o;
    if (!typing_ && p.in.step_y != 0) row_ = std::clamp(row_ + p.in.step_y, 0, std::max(0, rows_ - 1));
    if (p.in.lmb_clicked) row_ = -1;
    Lines l{ p, kW, row_, typing_, y };

    // Several things side by side. Returns the chosen one
    const auto one_of = [&](const char* name, int now, int n, auto&& word, float room = kW - kSide) {
        l.Line(name, kSide - 20.0f);
        if (l.Sideways() != 0) now = (now + n + l.Sideways()) % n;
        const float w = room / static_cast<float>(n);
        for (int i = 0; i < n; ++i) {
            const float x = kX + kSide + w * static_cast<float>(i);
            const bool hot = p.Hot(x, l.y, w - 2.0f, kRow);
            if (hot && p.in.lmb_clicked) now = i;
            p.Row(x, l.y, w - 2.0f, kRow, i == now, hot);
            p.Bold(x + 0.5f * w - 1.0f, l.y + kBase, word(i), 16.0f, i == now ? TcLook::Hud : TcLook::Dim, 1, w - 12.0f);
        }
        l.Next();
        return now;
    };

    l.Heading("THEIR DOOR");
    if (table.elsewhere) {
        l.Note("This match runs on a server, and whoever runs it decides who may come in. Ask them for the match code if you want to bring an AI of your own.", kNote);
    } else {
        static constexpr const char* kDoors[] = {"CLOSED", "FOR PROGRAMS ON THIS COMPUTER", "FOR THE LOCAL NETWORK AS WELL"};
        o.ai.door = static_cast<AiDoor>(one_of("AI PLAYERS MAY COME IN", static_cast<int>(o.ai.door), 3, [&](int i) { return kDoors[i]; }));
    }
    if (!table.elsewhere && o.ai.door != AiDoor::Closed) {
        static constexpr const char* kMay[] = {"NO, AS IN TC", "YES, ONE FOR EACH SIDE"};
        o.ai.commander = one_of("ONE OF THEM MAY COMMAND", o.ai.commander ? 1 : 0, 2, [&](int i) { return kMay[i]; }) == 1;
    }
    if (table.elsewhere || o.ai.door != AiDoor::Closed) {
        l.Line("THE WAY THERE", kSide - 20.0f);
        const float x = kX + kSide, w = kW - kSide - 2.0f, code_w = 190.0f;
        const bool lan = table.elsewhere || o.ai.door == AiDoor::Lan;
        p.Row(x, l.y, lan ? w - code_w - 2.0f : w, kRow, false, false);
        const std::string way = !table.wrong.empty() ? table.wrong : table.open || table.elsewhere ? table.address : std::string("...");
        p.Bold(x + 10.0f, l.y + kBase, way, 16.0f, table.wrong.empty() ? TcLook::Friend : TcLook::Warning, 0, (lan ? w - code_w : w) - 24.0f);
        if (lan) {
            const float cx = x + w - code_w;
            const bool hot = p.Hot(cx, l.y, code_w, kRow);
            if (typing_) {
                const std::string more = AiCode(std::string(1u, p.in.typed_char));
                if (p.in.backspace && !code_.empty()) code_.pop_back();
                if (code_.size() < kAiCodeMost) code_ += more;
                if (p.in.escape || p.in.enter || (p.in.lmb_clicked && !hot)) {
                    if (!p.in.escape && !code_.empty()) o.ai.code = code_;
                    typing_ = false;
                }
            } else if (hot && p.in.lmb_clicked) {
                typing_ = true;
                code_ = table.elsewhere ? std::string{} : o.ai.code;
            }
            const bool line_shown = typing_ && std::fmod(p.ctx.time_sec, 1.0f) < 0.6f;
            p.Row(cx, l.y, code_w, kRow, typing_, hot);
            p.Text(cx + 8.0f, l.y + kBase, "MATCH CODE", 14.0f, TcLook::Dim, 0, 90.0f);
            p.Bold(cx + code_w - 8.0f, l.y + kBase, typing_ ? code_ + (line_shown ? "|" : "") : o.ai.code.empty() ? std::string("NONE") : o.ai.code, 16.0f, o.ai.code.empty() ? TcLook::Dim : TcLook::Friend, 2, 90.0f);
        }
        l.Next();
        l.Note(lan ? "Programs on this computer just come in. From another one they need the match code: click to change it." : "Any program can play that tells the door in words what its soldier should do. It is told in words what the soldier sees.", kNote);
    } else {
        l.Note("AI players are programs that get told in words what their soldier sees and say in words what it should do. The turquoise mark and the model in their name give them away.", kNote);
    }
    l.y += 4.0f;

    l.Heading("ASK ONE IN");
    static constexpr const char* kKinds[] = {"CLAUDE", "A DECISION MODEL", "A MODEL OF YOUR OWN"};
    const int was = static_cast<int>(AiMindOf(o.ai).kind), kind = one_of("WHO", was, static_cast<int>(std::size(kKinds)), [&](int i) { return kKinds[i]; });
    std::vector<uint8_t> which;                       // all of that kind
    for (uint8_t i = 0u; i < std::size(kAiMinds); ++i) if (static_cast<int>(kAiMinds[i].kind) == kind) which.push_back(i);
    if (kind != was) o.ai.mind = which.front();
    const bool claude = kind == static_cast<int>(AiKind::Claude), own = kind == static_cast<int>(AiKind::Own);
    if (own) {
        l.Line("WHICH ONE", kSide - 20.0f);
        const std::string name = AiNameOf(o.ai);
        p.Row(kX + kSide, l.y, kW - kSide - 2.0f, kRow, false, false);
        p.Bold(kX + kSide + 10.0f, l.y + kBase, name.empty() ? "NOT NAMED YET: ai_own_model= IN turncoat.ini" : Loud(name) + ", AT " + o.ai.own_url, 16.0f, name.empty() ? TcLook::Warning : TcLook::Friend, 0, kW - kSide - 24.0f);
        l.Next();
    } else {
        const int now = static_cast<int>(std::find(which.begin(), which.end(), o.ai.mind) - which.begin());
        o.ai.mind = which[static_cast<size_t>(one_of("WHICH ONE", now, static_cast<int>(which.size()), [&](int i) {
            const std::string name = Loud(kAiMinds[which[static_cast<size_t>(i)]].name);
            return name.starts_with("CLAUDE ") ? name.substr(7u) : name;
        }))];
    }
    if (!claude) {
        l.Line("HOW HARD THEY THINK", kSide - 20.0f);
        p.Text(kX + kSide + 10.0f, l.y + kBase, own && o.ai.own_url.ends_with("/chat/completions") ? "It picks one of the things that can be done, again and again, and answers you in the chat in its own words."
            : "It writes nothing. It picks one of the things that can be done, once or twice a second.", 14.0f, TcLook::Dim);
        l.Next();
    } else {
        static constexpr const char* kEfforts[] = {"LOW", "MEDIUM", "HIGH", "XHIGH", "MAX"};
        o.ai.effort = static_cast<uint8_t>(one_of("HOW HARD THEY THINK", o.ai.effort, static_cast<int>(std::size(kEfforts)), [&](int i) { return kEfforts[i]; }));
    }
    static constexpr const char* kPlays[] = {"SPY'S COMRADE", "SPY", "SOLDIER", "SQUAD LEADER", "COMMANDER"};
    o.ai.job = static_cast<uint8_t>(one_of("THEY PLAY AS", o.ai.job, static_cast<int>(std::size(kPlays)), [&](int i) { return kPlays[i]; }));
    if (own) {
        l.Line("THEY MAY COST AT MOST", kSide - 20.0f);
        p.Text(kX + kSide + 10.0f, l.y + kBase, "Nothing. It is your own.", 14.0f, TcLook::Dim);
        l.Next();
    } else {
        static constexpr uint8_t kSums[] = {1u, 2u, 5u, 10u, 20u};
        int sum = static_cast<int>(std::size(kSums)) - 1;
        while (sum > 0 && kSums[sum] > o.ai.dollars) --sum;
        const int chosen = one_of("THEY MAY COST AT MOST", sum, static_cast<int>(std::size(kSums)), [&](int i) { return "$" + std::to_string(kSums[i]); });
        if (chosen != sum) o.ai.dollars = kSums[chosen];
    }
    {
        const bool open = table.elsewhere || (o.ai.door != AiDoor::Closed && table.open), just = p.ctx.time_sec - asked_ < 1.5f;
        const bool no_commander = !table.elsewhere && !o.ai.commander && AiCommands(o.ai), can = open && !no_commander;
        const bool on = l.count == row_;
        const bool pressed = p.Button(kX + kSide, l.y + 2.0f, 240.0f, 30.0f, just ? "ON THE WAY" : "ASK THEM IN", can && !just ? TcBtn::Main : TcBtn::Off);
        if (on) p.Frame(kX + kSide, l.y + 2.0f, 240.0f, 30.0f, Rgb(255, 146, 43));
        if (can && !just && (pressed || (on && !typing_ && p.in.enter))) {
            act.type = MenuActionType::AskAiIn;
            asked_ = p.ctx.time_sec;
        }
        if (!table.refused.empty()) p.Bold(kX + kSide + 254.0f, l.y + 22.0f, table.refused, 15.0f, TcLook::Warning, 0, kW - kSide - 260.0f);
        else {
            const char* const does = !open ? "Open the door first." : no_commander ? "TC had no commander. Say yes to one above first." : claude ? "Starts Claude Code on this computer, without a window, under your own account." : own ? (o.ai.own_start.empty() ? "Asks the model at that address, for instance one in Ollama or LM Studio." : "Asks the model at that address, and starts it first if it does not run yet.") :
                AiMindOf(o.ai).free ? "Asks OpenRouter with your own key. Costs nothing, but thinks three times as long." : "Asks OpenRouter with your own key, which costs a few cents a match.";
            p.Text(kX + kSide + 254.0f, l.y + 14.0f, does, 14.0f, TcLook::Dim, 0, kW - kSide - 260.0f);
            if (can) p.Text(kX + kSide + 254.0f, l.y + 30.0f, claude ? "It can do nothing there but play, and stops when that much is spent." : "It is told what its soldier sees and what you write to it, without anybody's name.", 14.0f, TcLook::Dim, 0, kW - kSide - 260.0f);
        }
        l.y += 36.0f;
        ++l.count;
    }

    l.y += 4.0f;
    const float bar = l.y;
    l.Heading("AT THE TABLE");
    if (!table.notebook.empty()) p.Text(kX + kW - 9.0f, bar + kBase, "What they know about the maps, yours to edit: " + table.notebook, 14.0f, TcLook::Dark, 2, 700.0f);
    const float room = y + 480.0f - l.y;
    const float all = kStep * static_cast<float>(std::max<size_t>(1u, table.invited.size() + table.guests.size()));
    if (p.in.wheel_delta != 0 && p.Over(kX, l.y, kW, room)) scroll_ -= (p.in.wheel_delta > 0 ? 1.0f : -1.0f) * kStep;
    scroll_ = std::clamp(scroll_, 0.0f, std::max(0.0f, all - room));
    p.Clip(kX, l.y, kW, room);
    float at = l.y - scroll_;
    const auto shown = [&] { return at + kRow <= l.y + room + 1.0f && at >= l.y - 1.0f; };
    const auto button = [&](const char* word) {
        const float x = kX + kW - 122.0f;
        const bool hot = shown() && p.Hot(x, at, 120.0f, kRow);
        p.Row(x, at, 120.0f, kRow, false, hot);
        p.Bold(x + 60.0f, at + kBase, word, 15.0f, hot ? TcLook::Hud : TcLook::Dim, 1, 112.0f);
        return hot && p.in.lmb_clicked;
    };
    if (table.guests.empty() && table.invited.empty()) p.Text(kX + 10.0f, at + kBase, table.elsewhere ? "The score board shows who plays there." : "Nobody yet.", 14.0f, TcLook::Dim);
    for (const AiGuest& g : table.guests) {
        p.Row(kX, at, kW, kRow, false, false);
        p.AiMark(kX + 16.0f, at + 0.5f * kRow, 7.4f, g.in ? 1.0f : 0.45f);
        p.Bold(kX + 32.0f, at + kBase, g.tag, 16.0f, TcLook::Ai, 0, 230.0f);
        p.Text(kX + 272.0f, at + kBase, TcModelText(g.model, g.effort), 15.0f, TcLook::Hud, 0, 200.0f);
        p.Text(kX + 482.0f, at + kBase, Loud(g.job), 14.0f, TcLook::Dim, 0, 100.0f);
        char does[96];
        std::snprintf(does, sizeof(does), g.calls > 1u ? "%s, %.1f S A THOUGHT, %u CALLS" : "%s", !g.in ? (g.why.empty() ? "NOT IN THE MATCH" : g.why.c_str()) : g.thinks ? "THINKS" : "PLAYS", static_cast<double>(g.thought_s), g.calls);
        p.Text(kX + 592.0f, at + kBase, g.from.empty() ? std::string(does) : std::string(does) + ", FROM " + g.from, 14.0f, TcLook::Dim, 0, 366.0f);
        if (button("SEND HOME")) { act.type = MenuActionType::SendAiOff; act.ai_tag = g.tag; }
        at += kStep;
    }
    for (const AiInvited& i : table.invited) {
        p.Row(kX, at, kW, kRow, false, false);
        p.Text(kX + 32.0f, at + kBase, i.who, 15.0f, i.runs ? TcLook::Hud : TcLook::Dim, 0, 220.0f);
        p.Text(kX + 262.0f, at + kBase, (i.runs ? "ITS PROGRAM RUNS " : "") + i.says, 14.0f, TcLook::Dim, 0, 690.0f);
        if (i.runs && button("END IT")) { act.type = MenuActionType::EndAi; act.ai_number = i.number; }
        at += kStep;
    }
    p.Unclip();
    rows_ = l.count;

    if (act.type == MenuActionType::None && !(before == o)) act.type = MenuActionType::ApplyOptions;
    if (act.type != MenuActionType::None) act.options = o;
    return act;
}

} // namespace turncoat::ui

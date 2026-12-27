// TC's page KEY BINDINGS: the actions of a group with the key and the second key of each. A click on one waits for the new key.

#include "tc_menu.h"

#include "tc_menu_lines.h"
#include "tc_menu_pen.h"

#include <array>

namespace turncoat::ui {
namespace {

using namespace input;

constexpr float kWide = 1088.0f, kGroupsY = 135.0f, kHeadY = 167.0f, kListY = 192.0f;
constexpr int kShown = 15;                                 // lines at a time
constexpr float kCell = 306.0f, kCells[2] = {kX + 460.0f, kX + 770.0f};
constexpr KeyGroup kOrder[] = {KeyGroup::Foot, KeyGroup::Land, KeyGroup::Jet, KeyGroup::Heli, KeyGroup::Common, KeyGroup::Extra};

std::string Words(const KeyName& n) { return *n.id ? std::string(Txt(n.id, n.text.c_str())) : n.text; }
std::string Words(const KeyRow& r) { return UpperText(Txt(r.id, r.text)); }

} // namespace

void TcMenu::KeyLines(TcPen& p, KeyBindings& keys, std::string& about) {
    const auto table = KeyTable();
    // Before a match both kinds of maps have their keys here, in one only its own
    const uint8_t maps = in_front_ || !p.ctx.frame ? kOnBoth : (p.ctx.frame->hud.tc.active ? kOnTc : kOnTc2);
    std::vector<size_t> rows;
    const auto collect = [&] {
        rows.clear();
        for (size_t k = 0u; k < kKeyRows; ++k) if (table[k].listed && table[k].group == kOrder[key_group_] && (table[k].maps & maps) != 0u) rows.push_back(k);
    };
    collect();
    TcKeyWait& wait = key_wait_;
    const bool waited = wait.Waits();

    // The new key: the first thing pressed or turned, whatever it is
    if (wait.Listens()) {
        const size_t row = static_cast<size_t>(wait.row), column = static_cast<size_t>(wait.column);
        KeyCode key = p.in.key;
        if (key == kNoKey && p.in.wheel_delta != 0) key = p.in.wheel_delta > 0 ? kWheelUp : kWheelDown;
        if (key == kKeyEscape) {
            wait = {};
        } else if (key == kKeyDelete) {
            keys.Set(row, column, kNoKey);
            wait = {};
        } else if (key != kNoKey && Bindable(key)) {
            bool asks = false;
            for (const size_t other : keys.Taken(row, key)) asks = asks || table[other].listed;
            if (asks) {
                wait.key = key;
                wait.answer = 0;
            } else {
                keys.Give(row, column, key, false);
                wait = {};
            }
        }
    }

    // The groups
    {
        const std::vector<std::string> names = {Txt("ID_M_OPTIONS_ON_FOOT", "ON FOOT"), Txt("ID_M_OPTIONS_IN_VEHICLE", "IN VEHICLE"), Txt("ID_M_OPTIONS_IN_JET", "IN JET"),
                                                Txt("ID_M_OPTIONS_IN_HELI", "IN HELICOPTER"), Txt("ID_M_OPTIONS_ALL", "ALL"), "EXTRAS"};
        const int n = static_cast<int>(names.size());
        int go = p.Tabs(kX, kGroupsY, 880.0f, 28.0f, names, key_group_, 17.0f);
        if (option_row_ == 0) {
            p.Frame(kX, kGroupsY, 880.0f, 28.0f, Rgb(255, 146, 43));
            if (!waited && p.in.step_x != 0) go = (key_group_ + n + p.in.step_x) % n;
            about = "What each key and mouse button does.";
        }
        if (go >= 0 && go != key_group_) {
            key_group_ = go;
            key_first_ = 0;
            wait = {};
            collect();
        }
    }
    option_rows_ = 1 + static_cast<int>(rows.size());

    // What the arrow keys and the wheel move
    const int most = std::max(0, static_cast<int>(rows.size()) - kShown);
    const int on = option_row_ >= 1 && option_row_ < option_rows_ ? option_row_ - 1 : -1;
    if (on >= 0 && !waited) {
        if (p.in.step_x != 0) key_column_ = 1 - key_column_;
        if (p.in.step_y != 0) key_first_ = std::clamp(key_first_, on - kShown + 1, on);
        if (p.in.enter) wait = {static_cast<int>(rows[static_cast<size_t>(on)]), key_column_};
    }
    if (!waited && p.in.wheel_delta != 0 && p.Over(kX, kListY, kWide, kStep * kShown)) key_first_ += p.in.wheel_delta > 0 ? -3 : 3;
    key_first_ = std::clamp(key_first_, 0, most);

    p.Bar(kX, kHeadY, kWide, kRow, TcBar::Teal);
    p.Bold(kX + 10.0f, kHeadY + kBase, Txt("ID_M_NAME", "NAME"), 16.0f, TcLook::Hud);
    p.Bold(kCells[0] + kCell * 0.5f, kHeadY + kBase, "KEY", 16.0f, TcLook::Hud, 1);
    p.Bold(kCells[1] + kCell * 0.5f, kHeadY + kBase, Txt("ID_M_OPTIONS_ALTERNATE", "ALTERNATE"), 16.0f, TcLook::Hud, 1);

    for (int i = 0; i < kShown && key_first_ + i < static_cast<int>(rows.size()); ++i) {
        const int at = key_first_ + i;
        const size_t row = rows[static_cast<size_t>(at)];
        const float y = kListY + kStep * static_cast<float>(i);
        if (wait.key != kNoKey && wait.row == static_cast<int>(row)) {
            KeyQuestion(p, keys, y);
            continue;
        }
        p.Row(kX, y, kWide - 14.0f, kRow, false, at == on);
        if (at == on) p.Rect(kX, y, 3.0f, kRow, Rgb(255, 146, 43));
        p.Bold(kX + 10.0f, y + kBase, Words(table[row]), 16.0f, TcLook::Hud, 0, kCells[0] - kX - 24.0f);
        for (int c = 0; c < 2; ++c) {
            const KeyCode key = keys.Key(row, static_cast<size_t>(c));
            const bool listens = wait.Listens() && wait.row == static_cast<int>(row) && wait.column == c;
            const bool hot = !wait.Waits() && p.Hot(kCells[c], y, kCell, kRow);
            if (listens) p.Bar(kCells[c], y, kCell, kRow, TcBar::Orange);
            else if (hot || (at == on && c == key_column_)) p.Row(kCells[c], y, kCell, kRow, true, hot);
            if (!listens) {
                // An action that has lost its keys is one the player cannot do
                const bool none = c == 0 && key == kNoKey && keys.Key(row, 1u) == kNoKey && table[row].keys[0] != kNoKey;
                p.Bold(kCells[c] + kCell * 0.5f, y + kBase, key == kNoKey ? "-" : Words(NameOf(key)), 16.0f, none ? TcLook::Warning : (key == kNoKey ? TcLook::Dim : TcLook::Friend), 1, kCell - 12.0f);
            } else if (std::fmod(p.ctx.time_sec, 1.0f) < 0.7f) {
                p.Bold(kCells[c] + kCell * 0.5f, y + kBase, "PRESS A KEY", 16.0f, TcLook::Dark, 1);
            }
            if (hot) about = "Click, then press the new key, a mouse button or turn the wheel. ESC leaves it as it was, DELETE clears it.";
            if (hot && !waited && p.in.lmb_clicked) wait = {static_cast<int>(row), c};
        }
    }
    if (on >= 0 && about.empty()) about = "ENTER, then press the new key, a mouse button or turn the wheel. ESC leaves it as it was, DELETE clears it.";
    if (wait.Listens()) about = "Press the new key, a mouse button or turn the wheel. ESC leaves it as it was, DELETE clears it.";
    if (most > 0) {
        const float h = kStep * kShown - 1.5f, part = h * static_cast<float>(kShown) / static_cast<float>(rows.size());
        p.Rect(kX + kWide - 9.0f, kListY, 9.0f, h, Rgb(0, 0, 0, 0.55f));
        p.Rect(kX + kWide - 8.0f, kListY + (h - part) * static_cast<float>(key_first_) / static_cast<float>(most), 7.0f, part, Rgb(150, 200, 225, 0.85f));
        // A click on the bar goes there
        if (p.in.lmb_down && !waited && p.Over(kX + kWide - 12.0f, kListY, 14.0f, h)) {
            key_first_ = std::clamp(static_cast<int>(std::lround((p.my - kListY - part * 0.5f) / std::max(1.0f, h - part) * static_cast<float>(most))), 0, most);
        }
    }
}

// The key belongs to something else already: what now? Stands in the place of the line.
void TcMenu::KeyQuestion(TcPen& p, KeyBindings& keys, float y) {
    TcKeyWait& wait = key_wait_;
    const size_t row = static_cast<size_t>(wait.row), column = static_cast<size_t>(wait.column);
    std::string whose;
    int others = -1;
    for (const size_t k : keys.Taken(row, wait.key)) {
        if (!KeyTable()[k].listed) continue;
        if (whose.empty()) whose = Words(KeyTable()[k]);
        ++others;
    }
    if (others > 0) whose += " AND " + std::to_string(others) + " MORE";
    p.Bar(kX, y, kWide - 14.0f, kRow, TcBar::Orange);
    p.Bold(kX + 10.0f, y + kBase, Words(NameOf(wait.key)) + " IS TAKEN BY " + whose, 16.0f, TcLook::Dark, 0, kWide - 14.0f - 3.0f * 164.0f);

    enum Answer { Take, Swap, Leave };
    std::vector<std::pair<Answer, const char*>> answers = {{Take, "TAKE IT"}};
    if (keys.CanSwap(row, column, wait.key)) answers.push_back({Swap, "SWAP"});
    answers.push_back({Leave, "LEAVE IT"});
    const int n = static_cast<int>(answers.size());
    wait.answer = (wait.answer + n + p.in.step_x) % n;
    int given = p.in.enter ? wait.answer : -1;
    if (p.in.escape) given = n - 1;
    float x = kX + kWide - 14.0f - 160.0f * static_cast<float>(n);
    for (int i = 0; i < n; ++i, x += 160.0f) {
        if (p.Button(x, y + 1.0f, 156.0f, kRow - 2.0f, answers[static_cast<size_t>(i)].second)) given = i;
        if (i == wait.answer) p.Frame(x, y + 1.0f, 156.0f, kRow - 2.0f, Rgb(255, 255, 255));
    }
    if (given < 0) return;
    const Answer a = answers[static_cast<size_t>(given)].first;
    if (a != Leave) keys.Give(row, column, wait.key, a == Swap);
    wait = {};
}

} // namespace turncoat::ui

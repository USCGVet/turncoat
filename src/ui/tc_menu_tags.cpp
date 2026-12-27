#include "tc_menu.h"

#include "tc_menu_pen.h"
#include "tc_menu_silent_knife.h"

#include "../assets/tc_turncoat_loader.h"
#include "../sim/tc_career.h"

#include <algorithm>

namespace turncoat::ui {

// Everybody whose dog tags the player has taken, on shelves: what a spy has taken from another at the top, then other spies', then
// the rest, each the latest first.
void TcMenu::DogTags(TcPen& p) {
    constexpr float kX = 96.0f, kY = 134.0f, kW = 1088.0f, kH = 446.0f, kBar = 8.0f;
    constexpr int kColumns = 5;
    constexpr float kCell = (kW - kBar) / static_cast<float>(kColumns), kRow = kH / 3.0f, kSize = 0.44f;
    static const std::vector<sim::TcCareer::Taken> kNone;
    const sim::TcCareer* career = TcCareerInUse();
    const std::vector<sim::TcCareer::Taken>& all_tags = career ? career->Tags() : kNone;
    std::vector<const sim::TcCareer::Taken*> tags(all_tags.size());
    std::transform(all_tags.begin(), all_tags.end(), tags.begin(), [](const sim::TcCareer::Taken& t) { return &t; });
    std::stable_sort(tags.begin(), tags.end(), [](const auto* a, const auto* b) { return a->tags.kind != b->tags.kind ? a->tags.kind > b->tags.kind : a->tags.human && !b->tags.human; });

    Backdrop(p, 0.62f);
    Title(p, "MY SOLDIER /", assets::TcUiText("ID_M_DOGTAGS", "DOG TAGS"));
    p.Bar(kX, 97.0f, kW, 34.0f, TcBar::Orange);
    p.Bold(105.0f, 121.0f, assets::TcUiText("ID_M_DOGTAGS_TAKEN", "DOG TAGS TAKEN"), 20.0f, TcLook::Dark);
    p.Bold(1175.0f, 123.0f, std::to_string(career ? career->TagCount() : 0), 27.0f, TcLook::Dark, 2);
    const int32_t spies = career ? career->TagCount(TcTagKind::Spy) : 0, super = career ? career->TagCount(TcTagKind::SpyBySpy) : 0;
    if (spies + super > 0) p.Bold(640.0f, 121.0f, "SPIES: " + std::to_string(spies + super) + (super > 0 ? "     SPY VERSUS SPY: " + std::to_string(super) : ""), 20.0f, TcLook::Dark, 1);
    p.Panel(kX, kY, kW, kH);

    if (tags.empty()) {
        p.DogTags(640.0f - 225.0f * 0.7f, 250.0f, 0.7f, {}, "", {0.30f, 0.37f, 0.42f, 0.90f});
        p.Bold(640.0f, 440.0f, "THIS SHELF IS WAITING FOR ITS FIRST PAIR", 24.0f, TcLook::Hud, 1);
        p.Text(640.0f, 468.0f, "Sneak up behind an enemy and use your knife: whoever you take down that way leaves you their dog tags.", 16.0f, TcLook::Dim, 1);
        p.Text(640.0f, 490.0f, "They stay here for good, with the name of their owner on them.", 16.0f, TcLook::Dim, 1);
    }

    const sim::TcCareer::SilentKnife knife = career ? career->HasSilentKnife() : sim::TcCareer::SilentKnife{};
    const int extra = knife.year != 0 ? 1 : 0, pairs = extra + static_cast<int>(tags.size()); // it has the first place

    const int rows = (pairs + kColumns - 1) / kColumns;
    const float all = static_cast<float>(rows) * kRow, most = std::max(0.0f, all - kH);
    if (p.in.wheel_delta != 0) shelf_scroll_ -= (p.in.wheel_delta > 0 ? 1.0f : -1.0f) * kRow;
    shelf_scroll_ = std::clamp(shelf_scroll_, 0.0f, most);
    p.Clip(kX, kY, kW, kH);
    for (int row = static_cast<int>(shelf_scroll_ / kRow); row < rows; ++row) {
        const float y = kY + static_cast<float>(row) * kRow - shelf_scroll_;
        if (y >= kY + kH) break;
        p.Down(kX, y, kW - kBar, kRow - 6.0f, Rgb(70, 110, 134, 0.02f), Rgb(90, 140, 168, 0.20f));
        p.Down(kX, y + kRow - 6.0f, kW - kBar, 4.0f, Rgb(176, 206, 222, 0.75f), Rgb(74, 96, 108, 0.90f)); // the board
        p.Rect(kX, y + kRow - 2.0f, kW - kBar, 2.0f, Rgb(0, 0, 0, 0.55f));
        for (int i = row * kColumns; i < std::min((row + 1) * kColumns, pairs); ++i) {
            const float x = kX + static_cast<float>(i % kColumns) * kCell, mid = x + 0.5f * kCell;
            if (i < extra) {
                SilentKnifeTags(p, mid, y + 60.0f);
                p.Bold(mid, y + 119.0f, "SILENT KNIFE", 15.0f, TcLook::Orange, 1);
                p.Text(mid, y + 133.0f, "THE FIRST TAKEDOWN, " + std::string(knife.christmas ? "CHRISTMAS " : "HOLIDAYS ") + std::to_string(knife.year), 11.0f, TcLook::Dim, 1);
                continue;
            }
            const sim::TcCareer::Taken& t = *tags[static_cast<size_t>(i - extra)];
            const bool super_one = t.tags.kind == TcTagKind::SpyBySpy;
            p.DogTags(mid - 225.0f * kSize, y + 27.0f, kSize, t.tags, t.name);
            p.Bold(mid, y + 119.0f, t.name, 15.0f, t.tags.kind != TcTagKind::Plain ? TcLook::Spy : TcLook::Hud, 1, kCell - 16.0f);
            p.Text(mid, y + 133.0f, std::string(super_one ? "SPY VERSUS SPY, " : t.tags.kind != TcTagKind::Spy ? "" : t.tags.human ? "A HUMAN SPY, " : "A SPY, ") + (t.times > 1 ? "TAKEN " + std::to_string(t.times) + " TIMES, LAST AS NO. " : "TAKEN AS NO. ") + std::to_string(t.last), 11.5f, TcLook::Dim, 1, kCell - 16.0f);
            if (t.times > 1) p.Bold(x + kCell - 12.0f, y + 26.0f, "x" + std::to_string(t.times), 21.0f, TcLook::Orange, 2);
        }
    }
    p.Unclip();
    if (most > 0.5f) {
        const float bx = kX + kW - kBar + 2.0f, len = std::max(24.0f, kH * kH / all);
        p.Rect(bx, kY, kBar - 3.0f, kH, Rgb(170, 215, 240, 0.10f));
        p.Rect(bx, kY + (kH - len) * shelf_scroll_ / most, kBar - 3.0f, len, Rgb(170, 215, 240, 0.60f));
        if (p.in.lmb_down && p.Over(bx - 5.0f, kY, kBar + 8.0f, kH)) shelf_scroll_ = std::clamp((p.my - kY - len * 0.5f) / std::max(1.0f, kH - len), 0.0f, 1.0f) * most;
    }

    if (in_front_) return;
    if (p.Button(96.0f, 592.0f, 160.0f, 34.0f, "BACK") || p.in.escape || p.in.backspace) {
        page_ = TcPage::Deploy;
        shelf_scroll_ = 0.0f;
    }
}

} // namespace turncoat::ui

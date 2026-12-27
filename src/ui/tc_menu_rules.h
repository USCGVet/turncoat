#pragma once

// The settings of a TC server as a page: behind PLAY, where they are chosen, and on the servers page and in the game menu, where
// they are only told.

#include "../core/tc_server_rules.h"

#include <string>

namespace turncoat::ui {

struct TcPen;

std::string TcPresetName(TcPreset preset);

struct TcRulePage {
    static constexpr float kHeight = 490.0f;
    int row = -1;                                     // the line the arrow keys are on, -1 = none

    // What the player has made up is kept while they look at the other presets.
    void Keep(const TcServerRules& now);
    void Choose(TcServerRules& s, TcPreset preset) const;
    void Step(TcServerRules& s, int go) const;       // to the next preset

    // Preset and settings from `y` on, and at `foot` what the one under the mouse is about. may_change: otherwise it is for reading
    void Show(TcPen& p, float y, float foot, TcServerRules& s, bool may_change);

private:
    TcServerRules own_;
    bool has_own_ = false;
};

} // namespace turncoat::ui

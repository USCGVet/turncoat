#pragma once

// The page AI PLAYERS of the menu before a match and of the game menu: who may come in through their door, whom to ask in, and who
// is there (core/ai_players.h). An addition of our own, in the look of TC's option pages.

#include "../core/engine_interfaces.h"

#include <string>

namespace turncoat::ui {

struct TcPen;

class TcAiPage {
public:
    // From `y` on, 480 high
    MenuAction Show(TcPen& p, OptionsState& o, float y);
    bool Typing() const { return typing_; }
    void Leave() { typing_ = false; row_ = -1; }      // another page has come

private:
    int row_ = -1;                                    // the line the arrow keys are on, -1 = none
    int rows_ = 0;
    bool typing_ = false;                             // the match code
    std::string code_;
    float scroll_ = 0.0f;
    float asked_ = -10.0f;                            // when somebody was asked in last
};

} // namespace turncoat::ui

#pragma once

// --hud-demo <scene>: fills TC's HUD fields with believable made-up data, so that every screen can
// be looked at and tested without playing up to that point. Nothing here is used in a normal game.

#include "../core/types.h"

#include <string>
#include <vector>

namespace turncoat::app {

enum class TcDemoScene : uint8_t {
    None = 0, Play, Capture, Rush, Down, Revive, KillCard, Deploy, Customize, Squad, Scoreboard, RoundEnd, PreRound,
    OutOfBounds, Ribbons, Rose, Map, Vehicle, Hits, Pause, Options, Calls, Chat, Count
};

// False for a name it does not know. "roundend:lost,rush" says more about the scene (FillRoundEnd).
bool ParseTcDemoScene(const std::string& name, TcDemoScene& out);
const char* TcDemoSceneNames();

// Screen the scene belongs to.
AppScreen TcDemoScreen(TcDemoScene scene);

// "x,y x,y ...": mouse positions in TC's 1280x720 units, one every 10 frames from frame 40 on, each
// with a click unless an 'h' follows. A step can also be a key: M, 4, F11, ESC, ENTER, TAB, SPACE; "T+" holds
// it down and "T-" lets go. Lets a picture show a screen that is a few clicks away.
struct TcDemoClicks {
    struct Step { float x = -1.0f, y = -1.0f; bool click = true; int key = 0; bool down = true, up = true; };
    std::vector<Step> steps;
    void Parse(const std::string& text);
    void Apply(uint32_t frame, uint32_t w, uint32_t h, UiMouseInput& mouse) const;
    const Step* KeyAt(uint32_t frame) const;    // null when no key is due
};

// Scenes that only make sense while they move, also in pictures taken of them.
inline bool TcDemoMoves(TcDemoScene scene) {
    return scene == TcDemoScene::Hits || scene == TcDemoScene::Ribbons || scene == TcDemoScene::Rush || scene == TcDemoScene::Calls;
}

// Changes the frame the simulation has just built. `time_sec` runs from the start of the program.
void FillTcHudDemo(TcDemoScene scene, float time_sec, RenderFrameData& frame);

} // namespace turncoat::app

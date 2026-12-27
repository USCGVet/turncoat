#pragma once

#include "../core/types.h"

#include <array>

namespace turncoat::audio {

// What the menus of TC let you hear, as recordings: something under the mouse, something chosen, another page. For maps that do not
// play TC's sounds. Reads the installed game, so not on the game's own thread; empty where there is nothing to read.
std::array<WavSoundData, 3> RenderTcMenuSounds();

} // namespace turncoat::audio

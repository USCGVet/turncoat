#pragma once

#include "../config/config_ini.h"

#include <string>

namespace turncoat::app {

// Finds Turncoat and Turncoat before anything else opens; the game does not start without both. When one is missing, a
// window says which, why it is needed and where it was looked for, and the player chooses its folder or quits.
//   tc2_root, tc_root  in: from the command line, or empty. Out: the folders the loaders read.
//   ini                 the folders named in turncoat.ini; one the player chooses in the window is put there
//   chosen              set when there is something new in ini, even if the other game is still missing in the end.
//                       Null: nobody sits in front of this run, so there is no window, only the text on stderr.
// False: the program ends with assets::kGameMissingExitCode.
//
// For tests: TURNCOAT_WINDOW_SECONDS=5 closes the window by itself after that time, as if the player quits.
bool RequireOwnGames(std::string& tc2_root, std::string& tc_root, PathsConfig& ini, bool* chosen);

} // namespace turncoat::app

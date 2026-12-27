#pragma once

// The screen shown while a map loads or a server is joined. The layout is ours; the picture, the names and the words come from the
// player's own installs while the game runs.

#include "../core/engine_interfaces.h"

#include <string>

namespace turncoat::ui {

// False when TC's user interface could not be read: then the plain panel is shown.
bool DrawTcLoading(const MenuContext& ctx, const MatchConfig& match, UiDrawList& dl);

// How a map and a mode are called and which picture of assets::TcUiAssets shows the map, "" = none. The large one is that of the
// loading screen, the small one of TC2's maps is in colour. `in_list`: with the game's name where TC2 and TC have a map of the same name.
std::string MapTitle(const std::string& mod, const std::string& map, bool in_list = true);
std::string MapPicture(const std::string& mod, const std::string& map, bool large);
std::string ModeTitle(GameMode mode, bool tc_map);

} // namespace turncoat::ui

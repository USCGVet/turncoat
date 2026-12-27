#pragma once

#include "../core/tc_rules.h"

#include <string>

namespace turncoat::assets {

// TC's rules for one of its maps ("MP_Subway"), read once from the player's installation and kept.
// Without the files every mode is invalid and the soldier and scoring values are the built-in ones.
const TcRules& TcRulesFor(const std::string& map_name, const std::string& explicit_tc_root = "");

} // namespace turncoat::assets

#pragma once

#include "../core/game_state.h"

#include <string>
#include <string_view>

namespace turncoat {

// The lines of PictureOptions and HandlingOptions in the section [Options]
std::string PlayerOptionsToIni(const OptionsState& options);
// False when the name is none of them. A value that cannot be read leaves things as they are.
bool PlayerOptionFromIni(OptionsState& options, std::string_view name, std::string_view value);

} // namespace turncoat

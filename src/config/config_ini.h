#pragma once

#include "../core/game_state.h"

#include <filesystem>
#include <string>

namespace turncoat {

// [Paths]: where the player's own game installs live, as UTF-8. Empty = looked for, see assets/game_folders.h.
struct PathsConfig {
    std::string tc2_root; // Turncoat install folder (contains mods\tc2)
    std::string tc_root; // Turncoat install folder (contains Data\cas.cat)
};

// Serializes OptionsState, MatchConfig, optional PlayerLoadoutConfig ([Loadouts]) and optional
// PathsConfig ([Paths]) to a clean human-readable .ini file. Returns true on success.
bool save_config_ini(
    const std::string& path,
    const OptionsState& opts,
    const MatchConfig& match,
    const PlayerLoadoutConfig* loadouts = nullptr,
    const PathsConfig* paths = nullptr);

// Loads OptionsState, MatchConfig, optional PlayerLoadoutConfig ([Loadouts]) and optional
// PathsConfig ([Paths]) from a .ini file.
// Missing, out-of-range, or malformed lines are safely ignored/clamped without corrupting defaults.
// Returns true if the file existed and was opened for reading.
bool load_config_ini(
    const std::string& path,
    OptionsState& opts,
    MatchConfig& match,
    PlayerLoadoutConfig* loadouts = nullptr,
    PathsConfig* paths = nullptr);

// Sets one entry of a kit as [Loadouts] and [LoadoutsTC] write it: field is "primary", "optic", "barrel",
// "underbarrel", "gadget1", "gadget2", "gadget3", "camo" and on TC maps "sidearm", "specialization", "guncamo", "bolt" and "knife".
// False when the name is not known or not allowed; the entry then stays as it is.
bool set_loadout_field(KitId kit, bool tc, const std::string& field, const std::string& value, KitLoadoutSelection& sel);

// A text file as a whole. False when it is there but cannot be read; none at all is an empty one.
bool ReadTextFile(const std::filesystem::path& path, std::string& text);
// Written beside the old one, which it then replaces: whatever goes wrong, one of them is complete.
bool ReplaceTextFile(const std::filesystem::path& path, const std::string& text);

} // namespace turncoat

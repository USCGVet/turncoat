#pragma once

#include "../core/tc_rules.h"
#include "../core/game_state.h"
#include "../core/types.h"
#include "tc2_level_loader.h"
#include "tc_turncoat_loader.h"
#include "tc_level_info.h"

#include <filesystem>
#include <string>
#include <vector>

namespace turncoat::assets {

// Discovers all open-format maps under assets/maps/<name>/level.json
std::vector<MapCatalogEntry> ScanOpenMaps(const std::string& assets_root = "");

// Loads a binary glTF 2.0 (.glb) file into LoadedMesh (+ optional RGBA8 textures)
bool LoadGlbMesh(const std::filesystem::path& glb_path,
                 LoadedMesh& out_mesh,
                 std::vector<TextureData>& io_textures,
                 bool load_textures = true,
                 std::string* out_error = nullptr);

// Loads an open-format Turncoat level from assets/maps/<map_name>/level.json
bool LoadOpenLevel(const LoadLevelOptions& opts, LoadedLevel& out_level, std::string* out_error = nullptr);

// Loads Conquest rules & level info from assets/maps/<map_name>/level.json (cached)
const TcRules& OpenRulesFor(const std::string& map_name, const std::string& assets_root = "");
const TcLevelInfo& OpenLevelInfoFor(const std::string& map_name, const std::string& assets_root = "");

// Recursively loads all .wav files under assets/audio/ into TcAudioPack
bool LoadOpenAudioPack(TcAudioPack& out_pack, const std::string& assets_root = "");

} // namespace turncoat::assets

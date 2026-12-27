#pragma once

// Turncoat's own user interface, taken from the player's install at load time: the icons and
// panel pieces of its Scaleform movies, its fonts as outlines, the English text table, the
// pictures of weapons, attachments, gadgets, specializations, camouflages, ranks and awards, and
// the layers of the level's minimap.
//
// The converted copy lives in the user's cache folder (UserCacheDir("tc_ui")). Without an
// install, or when a file is missing, nothing is loaded and the game keeps its own font and icons.

#include "../core/tc_awards.h"
#include "../core/tc_ui_names.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace turncoat::assets {

enum class TcUiImageFormat : uint8_t { BC1 = 0, BC2 = 1, BC3 = 2, RGBA8 = 3, L8 = 4, File = 5 };

// A texture of the install, kept in its own format and decoded when it is needed.
struct TcUiImage {
    std::string name;      // asset name, lower case: "ui/art/persistence/weapons/m416"
    uint16_t w = 0u, h = 0u;
    TcUiImageFormat format = TcUiImageFormat::BC3;
    uint32_t offset = 0u, size = 0u;       // File: offset = which of TcUiAssets::files
};

// One piece of an icon: a rectangle of texels put through a matrix, or a plain color.
struct TcUiQuad {
    int32_t image = -1;                    // -1 = plain color
    // Texel at (s,t) in 0..1 is (u + s*us + t*ut, v + s*vs + t*vt); some pieces lie on their side.
    float u = 0.0f, v = 0.0f, us = 0.0f, vs = 0.0f, ut = 0.0f, vt = 0.0f;
    float m[6] = {1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f};      // (s,t) -> icon space
    float mul[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    float add[4] = {0.0f, 0.0f, 0.0f, 0.0f};
};

// A symbol of a movie at one of its labelled frames, in 1280x720 units around its own origin.
struct TcUiSprite {
    uint32_t first = 0u, count = 0u;
    float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;
};

struct TcUiGlyph {
    uint16_t code = 0u;
    float advance = 0.0f;                  // for a font 1 unit high
    float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;
    uint32_t first_loop = 0u, loop_count = 0u;
};

struct TcUiFont {
    std::string name;
    float ascent = 0.0f, descent = 0.0f;
    std::vector<TcUiGlyph> glyphs;        // sorted by code
    std::vector<uint32_t> loop_ends;       // end of each closed outline in `points` (in points)
    std::vector<int16_t> points;           // x,y in 1/20480 of the font height
    std::vector<std::pair<uint32_t, float>> kerning; // (left << 16 | right), sorted
    std::array<int16_t, 256> latin{};      // code -> glyph for the first 256 codes, -1 = none

    int Find(uint32_t code) const;
    float Kerning(uint32_t left, uint32_t right) const;
};

enum class TcUiFontId : uint8_t { HudMedium = 0, HudBold = 1, MenuMedium = 2, MenuBold = 3, Count = 4 };

class TcUiAssets {
public:
    bool valid() const { return !images.empty() && fonts[2].glyphs.size() > 60u; }

    // -1 when the install does not have it. Names are lower case.
    int FindImage(std::string_view name) const;
    // "iconsingame/mc_iconsingamesmall/friendlyflag", "textures/bkggradient", "ammo/#12"
    int FindSprite(std::string_view name) const;

    // Text of TC's own table by its id ("ID_P_WNAME_M416"). Null when there is none.
    const char* Text(std::string_view id) const;
    const char* TextOr(std::string_view id, const char* fallback) const;

    // Straight RGBA8, w*h*4 bytes. L8 becomes white with the level in all channels.
    bool DecodeImage(int image, std::vector<uint8_t>& rgba) const;

    std::vector<TcUiImage> images;
    std::vector<uint8_t> blob;
    // The maps of Turncoat and its mods (map_pictures.h), by "maps/<mod>/<map>": pictures ("/tile", "/loading") and words.
    // Never stored.
    std::vector<std::filesystem::path> files;
    std::unordered_map<std::string, std::string> map_names, map_stories;
    std::vector<TcUiSprite> sprites;
    std::vector<TcUiQuad> quads;
    std::array<TcUiFont, static_cast<size_t>(TcUiFontId::Count)> fonts{};
    std::string tc_root;
    bool from_cache = false;

    std::unordered_map<std::string, int> image_index;
    std::unordered_map<std::string, int> sprite_index;
    std::vector<std::pair<uint32_t, uint32_t>> text_index; // (hash, offset into text_blob), sorted
    std::string text_blob;                                  // UTF-8, zero terminated
};

// Reads the cache or converts the install. Slow the first time (about a second).
bool LoadTcUiAssets(TcUiAssets& out, const std::string& explicit_tc_root = "", std::string* out_error = nullptr);

// The copy shared by the HUD and the menus. Start... begins loading on a worker thread and
// returns at once; Get... returns null until it is there (or for good when there is no install);
// Wait... blocks until the worker is done. With a folder of Turncoat its maps are there too.
void StartLoadingTcUiAssets(const std::string& explicit_tc_root = "", const std::string& tc2_root = "");
const TcUiAssets* GetTcUiAssets();
const TcUiAssets* WaitForTcUiAssets();

// Shorthand for the menus: TC's text when the install is there, else the given English text.
const char* TcUiText(const char* id, const char* fallback);

// One of the patterns of a gun, 0 = none of them; what it points to lasts
TcUiName TcGunCamoUi(PrimaryWeaponId gun, uint8_t camo);
// Something that has to be earned, for a soldier of that side; no picture = TC has none
TcUiName TcUnlockUi(const TcAwards& a, const TcUnlock& u, uint8_t team);

} // namespace turncoat::assets

#pragma once

// What TC's option pages hold about the picture and the handling, as far as it does something here. Every default is the game as
// it looks and plays without them.

#include <cstdint>

namespace turncoat {

enum class Quality : uint8_t { Low, Medium, High, Ultra };

struct PictureOptions {
    uint8_t field_of_view = 70;              // degrees from the lower to the upper edge, on foot and without a sight. TC2 maps: what is above 70 comes on top of theirs
    float brightness = 0.5f;                 // 0 .. 1
    float motion_blur = 0.5f;                // 0 .. 1, 0.5 = as TC's levels have it
    bool vertical_sync = false;
    uint16_t width = 0u, height = 0u;        // 0 = as large as the window or the screen is
    bool colorblind = false;
    float map_opacity = 1.0f;                // the small map
    float net_smoothing = 1.0f;              // of a joined match: how softly the others move from one message of the server to the next
    bool key_hints = true, reload_hint = true;
    bool hud_shake = true;                   // it hangs a little loose: TcHudJolt
    Quality shadows = Quality::Ultra;        // OptionsState::shadows_enabled says whether there are any
    Quality effects = Quality::Ultra;
    Quality decoration = Quality::Ultra;     // grass, leaves and litter
    Quality meshes = Quality::Ultra;
    uint8_t anisotropic = 16u;               // 1, 2, 4, 8, 16
    bool ambient_occlusion = true;
    friend bool operator==(const PictureOptions&, const PictureOptions&) = default;
};

struct HandlingOptions {
    bool zoom_toggles = false, breath_toggles = false; // a press begins and ends it, otherwise it lasts as long as the key is held
    bool look_inverted = false, flight_inverted = false;
    float vehicle_sensitivity = 1.0f;        // of the mouse, against the one on foot
    bool c4_as_in_tc = true;                // the key for aiming throws a charge, the one for firing sets them off
    friend bool operator==(const HandlingOptions&, const HandlingOptions&) = default;
};

inline constexpr uint8_t kFovLeast = 60u, kFovMost = 90u, kFovUsual = 70u; // TC's

} // namespace turncoat

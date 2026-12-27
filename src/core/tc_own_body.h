#pragma once

// TC maps: how the player stands, walks and turns. The program of a player who has joined a server draws them from this
// and does not wait for the server when they move or look around.

#include "math.h"

namespace turncoat {

// How far they can turn and look up and down just now, in rad: not all around when they lie down, hang from a parachute or have
// their gun on a bipod
struct TcLookRange {
    float down = -1.2217f, up = 1.4835f;
    float middle = 0.0f, side = 0.0f; // so far to either side of there, 0 = all around
    float Turned(float yaw) const { return side > 0.0f ? wrap_angle(middle + clamp_val(wrap_angle(yaw - middle), -side, side)) : yaw; }
};

struct TcOwnBody {
    TcLookRange range;
    Vec3 feet{};
    float yaw = 0.0f, pitch = 0.0f;   // where they aim, without what kick, breath and blows do to the view
    bool own_eyes = false;            // on their feet or in the air, and the view is that of their own eyes
    bool walks = false;               // the keys move them: nothing else has hold of them
    float ahead = 0.0f, back = 0.0f, side = 0.0f, sprint = 0.0f; // m/s the keys give; sprint 0 = they cannot run now
    float look = 1.0f;                // share of the mouse's movement that turns them, less through a sight

    // In a vehicle: `feet` is where it stands, and the eyes are their own as long as they do not look along with a pilot's nose
    enum class Turret : uint8_t { Stays = 0, Goes = 1, Follows = 2 }; // with their eyes at once, or after them as fast as it turns
    bool rides = false;
    bool sight = false;               // they look through the sight of the turret that follows them
    bool cockpit = false;             // and there is a cockpit around them
    Vec3 eyes_in{};                   // where the eyes are in it
    Turret turret = Turret::Stays;
    float turret_yaw = 0.0f, turret_pitch = 0.0f;
    float turret_turn = 0.0f, turret_tilt = 0.0f, turret_down = 0.0f, turret_up = 0.0f; // rad/s, and how far down and up it goes
    float tilt = 1.0f;                // share of their looking up and down that the view goes along with
    bool swings = false;              // looking around moves the eyes as well ...
    Vec3 pivot{};                     // ... around this point, from `feet`
};

} // namespace turncoat

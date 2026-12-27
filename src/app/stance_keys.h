#pragma once

#include "../core/types.h"

namespace turncoat::app {

// The crouch key: pressed once they go down, pressed again they get up, and nobody has to hold it. In a vehicle, in the air and
// under water the same key still means "down" for as long as it is held.
struct CrouchToggle {
    bool down = false;

    struct Person {
        bool on_foot = true;    // their stance is their own business
        bool steers = false;    // a drone or a robot, from a safe place: the key belongs to it, the body stays as it is
        bool aims = false;      // [Shift] holds the breath then
        bool holds = false;     // the other key, which only counts for as long as it is held
    };

    void Step(PlayerInputState& in, const Person& who) {
        if (!who.on_foot) down = false;
        if (!who.on_foot || who.steers) return;
        if (in.crouch_key) down = !down;
        if (in.jump || in.toggle_prone_z || (in.sprint && in.move_forward > 0.1f && !who.aims)) down = false;
        in.crouch = down || who.holds;
    }
};

} // namespace turncoat::app

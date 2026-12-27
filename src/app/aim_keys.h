#pragma once

#include "../core/player_options.h"
#include "../core/types.h"
#include "../sim/player_and_vehicles.h"

#include <utility>

namespace turncoat::app {

// WEAPON ZOOM and STEADY SCOPE of the options. HOLD: as long as the key is down. TOGGLE: one press begins it, the next one ends it.
struct AimToggle {
    struct Person {
        bool on_foot = true;       // to everybody else these keys mean something different
        bool aims = false;         // looks through the sight
        bool can_steady = false;   // ... of a kind that shakes with every breath
    };
    bool zoomed = false, steady = false;

    void Step(PlayerInputState& in, const Person& who, const HandlingOptions& o, float dt) {
        const bool zoom = in.alt_fire && !zoom_was_, breath = in.sprint && !breath_was_;
        zoom_was_ = in.alt_fire;
        breath_was_ = in.sprint;
        if (!who.on_foot || !o.zoom_toggles) zoomed = false;
        if (!who.on_foot || !o.breath_toggles || !who.aims || !who.can_steady) steady = false;
        if (!who.on_foot) return;
        if (o.zoom_toggles) {
            if (zoom) {
                zoomed = !zoomed;
                aimed_ = false;
                since_ = 0.0f;
            }
            since_ += dt;
            aimed_ = aimed_ || who.aims;
            // While they load the gun the aiming only rests; something else in their hands or a sprint ends it
            const bool runs = breath && in.move_forward > 0.1f && !who.can_steady;
            if (runs || in.equip_slot > 0 || in.scroll_slot_delta != 0 || in.throw_grenade_g || in.melee) zoomed = false;
            if (!aimed_ && since_ > 0.6f) zoomed = false; // there is nothing to aim with
            in.alt_fire = zoomed;
        }
        if (o.breath_toggles && who.aims && who.can_steady) {
            if (breath) steady = !steady;
            in.sprint = steady;
        }
    }

private:
    bool zoom_was_ = false, breath_was_ = false, aimed_ = false;
    float since_ = 0.0f;
};

// With C4 in the hands TC throws with the key for aiming and sets off with the one for firing. The match has it the other way
// round, so they change places here. Whoever takes the C4 out with a key still down does nothing with it before they let go of it.
struct C4Keys {
    void Step(PlayerInputState& in, bool has_c4, const HandlingOptions& o) {
        fire_waits_ = in.fire && (has_c4 ? fire_waits_ : true);
        zoom_waits_ = in.alt_fire && (has_c4 ? zoom_waits_ : true);
        if (!has_c4) return;
        in.fire = in.fire && !fire_waits_;
        in.alt_fire = in.alt_fire && !zoom_waits_;
        if (o.c4_as_in_tc) std::swap(in.fire, in.alt_fire);
    }

private:
    bool fire_waits_ = false, zoom_waits_ = false;
};

// VEHICLE MOUSE SENSITIVITY, VERTICAL LOOK and VERTICAL FLIGHT of the options
inline void TurnMouse(PlayerInputState& in, const PlayerHudState& hud, const HandlingOptions& o) {
    const bool rides = hud.player_alive && hud.in_vehicle_idx >= 0 && !hud.free_cam;
    const bool flies = rides && hud.vehicle_seat == 0 && sim::is_aircraft_kind(hud.in_vehicle_kind);
    if (rides && o.vehicle_sensitivity != 1.0f) {
        in.mouse_dx *= o.vehicle_sensitivity;
        in.mouse_dy *= o.vehicle_sensitivity;
    }
    if (flies ? o.flight_inverted : o.look_inverted) in.mouse_dy = -in.mouse_dy;
}

} // namespace turncoat::app

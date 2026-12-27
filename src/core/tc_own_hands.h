#pragma once

// TC maps: what the player holds and does, and where they lie when they are down. The program of a player who has joined
// a server poses arms, gun and sight from this, or their own body where they see it from outside.

#include "game_state.h"

#include <algorithm>
#include <array>

namespace turncoat {

struct TcOwnHands {
    // Whose arms and which things
    KitId kit = KitId::Assault, wears = KitId::Assault;
    KitLoadoutSelection sel;
    uint8_t team = 1u, gear_team = 0u; // as in TcPlayerState
    uint8_t uniform = 0u;              // RenderFrameData::player_uniform

    // What is in the picture
    bool arms = false;                 // arms with what they hold
    bool post = false;                 // these at a mortar
    bool body = false;                 // the whole soldier, seen from outside
    uint8_t scene = 0u;                // a takedown: TcSoldier::act ...
    bool in_scene = false;             // ... still going on
    float scene_s = 0.0f, scene_out = 0.0f; // since it began, and since it let go of them
    bool eyes_done = false;            // the view already has in it what clips do to the eyes. A server without them cannot know

    // What they do
    KitEquipSlot slot = KitEquipSlot::Primary;
    bool gone = false;                 // it has left the hand
    uint8_t act = 0u;                  // assets::TcFpActionState
    float act_left = 0.0f, act_s = 0.0f;
    uint8_t shots = 0u;                // counts on with every one
    float shot_left = 0.0f;            // PlayerState::fp_ant_fire_timer
    float flash_left = 0.0f;           // the muzzle lights up what is around
    float sprint01 = 0.0f, aim01 = 0.0f;
    bool lamp = false;                 // the one under the barrel is on
    bool aims = false, sprints = false, reloads = false, rests = false, could_rest = false, holds_breath = false;
    bool pin_out = false;              // TcPlayerState::holds
    uint8_t stance = 0u;               // as in TcPlayerState
    float stance_left = 0.0f;
    uint8_t climbs = 0u;               // 1 over something low, 2 over something high, 3 onto it
    float dive_s = 0.0f;
    float since_jump = 9.0f, since_land = 9.0f;
    Vec2 stick{};
    float speed = 0.0f;                // m/s
    float yaw = 0.0f, pitch = 0.0f;
    float post_pitch = 0.0f, post_fov = 55.0f, post_load = 0.0f;

    // The body
    bool alive = false;                // it stands there with a tablet
    Vec3 at{};
    float turned = 0.0f;               // yaw
    float down_s = 0.0f;
    uint8_t fall = 0u, fell = 0u;      // TcSoldier::fall, PlayerState::death_dir_mode
    uint8_t deaths = 0u;
    bool lay = false, side_neg = false, dropped = false;
    Vec2 rise{};                       // TcSoldier::rise
    float let_go = 0.0f;               // TcSoldier::let_go: from then on physics has it
    bool flung = false;                // a blast has thrown it ...
    float flung_to = 0.0f;             // ... that way

    // The same a moment later, with nothing new
    void RunOn(float s) {
        for (float* t : { &act_left, &shot_left, &flash_left, &stance_left, &dive_s, &post_load }) *t = std::max(0.0f, *t - s);
        for (float* t : { &scene_s, &since_jump, &since_land, &down_s }) *t += s;
        if (scene != 0u && !in_scene) scene_out += s;
    }
};

} // namespace turncoat

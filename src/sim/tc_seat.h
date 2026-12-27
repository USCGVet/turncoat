#pragma once

// Everything the simulation keeps for one person who plays: their body and hands, what they see, their squad, their career.
// The one on this computer has a seat of their own (Impl::home_); on a server there is one for everybody who has joined.

#include "tc_career.h"
#include "tc_wheels_state.h"
#include "war_simulation.h"

#include "../core/tc_deeds.h"
#include "../core/tc_friend_marks.h"

#include <array>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace turncoat::sim {

struct HeldView; // their hands, see tc_held_items.inl

enum class TcDiaryState : uint8_t { Nobody, Open, HandedOut }; // they have not been on the field yet, have been there, it is done with

struct TcSeat {
    uint32_t who = kTcMe;   // their number: kTcMe at home, a place in the army on a server
    PlayerInputState asks{}; // what they press in this tick

    uint32_t player_rescue_medic_id_ = SpatialGrid::kInvalidId;
    float player_spot_spam_tokens_ = 4.0f;
    float player_spot_lockout_ = 0.0f;
    float player_spotted_timer_ = 0.0f;
    std::array<float, kMaxSides> player_shown_{};       // Squad Deathmatch: the same for each side that has called the player out
    float player_muzzle_timer_ = 0.0f; // s for which the player's last loud shot still rings, as army_.muzzle_timer
    float spot_banner_timer_ = 0.0f;
    std::string spot_banner_text_;
    SquadOrderState squad_order_{};
    float squad_order_timer_ = 0.0f;
    uint32_t squad_order_goal_nav_ = RuntimeNavGraph::kInvalidNode;
    bool commo_rose_open_ = false;
    std::vector<ProjectileSpawnReq> pv_proj_reqs_;
    std::vector<GrenadeSpawnReq> pv_grenade_reqs_;
    std::vector<ParticleSpawnReq> pv_part_reqs_;
    std::vector<FlareSpawnReq> pv_flare_reqs_;
    PlayerState player_;
    Vec3 player_respawn_pos_{};
    float player_respawn_yaw_ = 0.0f;
    bool rush_interact_e_ = false;
    float bullet_whiz_cd_ = 0.0f;
    float player_reveal_s_ = 0.0f;                      // s the player's last loud shot still shows on the others' map
    std::vector<TcFeud> tc_feud_;                     // by soldier: the player and them
    bool tc_hit_tick_ = false;                         // the player struck an enemy during this tick
    float tc_hit_sum_ = 0.0f;                          // ... and what it cost them
    float reload_down_s_ = 0.0f;                        // how long the player has held the reload key
    bool kit_taken_ = false;                            // ... and got a kit for it
    bool tc_kill_tick_ = false;
    bool tc_head_tick_ = false;
    uint32_t tc_aimed_ = kTcNobody;                   // enemy under the player's cross, and for how long
    float tc_aimed_s_ = 0.0f;
    bool tc_on_friend_ = false;                        // or somebody who seems to be one of theirs
    bool tc_spot_denied_ = false;                      // [Q] too often
    TcQuickHint tc_hint_ = TcQuickHint::None;        // what [Q] would arrange, and how long it is no longer so
    float tc_hint_gone_s_ = 0.0f;
    float tc_hint_rest_s_ = 0.0f;                      // TC does not say so all the time
    bool tc_hint_due_ = false;
    uint32_t tc_hint_tip_ = 0u;                        // the line that tells it
    PeopleAround around_me_;                            // the ones close to the player
    TcFriendMarks friend_marks_;                       // which friends they see
    Vec3 my_way_{};                                     // where the player wants to go, nothing: nowhere
    std::vector<TcMessage> tc_messages_;              // large lines on the player's screen
    std::vector<TcKillRow> kill_list_, kills_waiting_; // the kills they read about, and those of the last second they do not
    float kill_room_ = 4.0f;                            // how many lines about strangers the list has room for
    TcObjectiveList objectives_;                       // TC's list in its upper left corner
    TcTooltip tooltip_;                                // ... and the line at its right edge
    int32_t my_group_ = 0;                              // which squad of their side, below 0: none, or one of their own
    uint32_t my_first_ = kTcNobody;                    // its first bot
    uint32_t joined_squad_ = 0u;                        // counts up with everybody who joins one: of all people in a squad the first one leads
    std::pair<uint32_t, uint32_t> led_{ 0u, kTcNobody }; // the round and the squad the player has been told they lead, and since when
    float led_s_ = 1e3f;
    uint32_t offer_by_ = kTcNobody;                    // the medic who holds out a hand
    float gone_s_ = 0.0f;                               // since nobody can help any more
    float offer_s_ = 0.0f;                              // the prompt for it comes and goes
    float let_go_s_ = 0.0f;                             // [E] has been held, or [SPACE] while nobody helps
    bool down_jump_ = false;                            // [SPACE] was down already
    bool killer_gone_ = false;                          // the camera on the killer has lost them
    bool deploy_screen_ = false;
    int32_t watch_mate_ = -1;                           // chosen on the deploy screen
    uint8_t to_spy_ = 0u;                               // waits there for a place: 1 = with the spy, 2 = as the spy
    bool keeps_private_ = false;                        // the squad they lead takes in nobody else
    TcKillCard kill_card_;
    TcRoundEnd round_end_;                             // what they read when it is over
    float outside_s_ = -1.0f;                           // >= 0: they have this long to come back to the combat area
    uint16_t ping_ = 5u;                                // ms, on the board
    std::vector<TcScoreRow> board_, squad_board_;
    TcCareer career_;                                  // what they have done and won in all their rounds
    std::string player_name_ = TcPlayerName({});       // of the player ...
    std::string player_clan_;
    bool took_part_ = false;                            // they have been on the field in this round
    float up_s_ = 0.0f;                                 // since the last full second there
    struct RoundTally {
        std::vector<std::pair<TcArm, int32_t>> kills;  // by weapon
        int32_t streak = 0, feud = 0;                   // most kills in a row, of all and of the same enemy
        float headshot_m = 0.0f, from_s = 0.0f;         // the farthest one; since when they have been in the round
    } tally_;
    std::vector<TcRewardMessage> rewards_;             // to be told; the first one is on the screen once it has a number
    uint32_t rewards_told_ = 0u;
    TcDiaryState diary_state_ = TcDiaryState::Nobody; // of this round, for their Battlelog
    // Somebody who has joined keeps their career at home:
    std::vector<TcDeed> deeds_;                        // what they have done and it has not been told yet,
    uint8_t rank_ = 0u;                                 // and how far they have got there
    bool outside_allowed_ = false, outside_rests_ = false, outside_wanted_ = false; // the camera over the player's shoulder, see outside_view.inl
    KitId tc_own_kit_ = KitId::Assault;                // what the player deployed with, once they have swapped it
    PlayerLoadoutConfig tc_own_loadout_{};
    bool tc_from_above_ = false;                       // this deployment begins in the sky over a radio beacon
    TcRemote remote_{};
    TcLock lock_{};                                    // of the player
    float mortar_range_ = 120.0f;                       // as it was left
    std::vector<std::pair<Vec3, float>> strikes_;       // where their own shells have come down, and when
    bool mortar_smoke_ = false;
    TacticalBeamRenderState tactical_beam_{};
    float repair_score_accum_ = 0.0f;
    float repair_sfx_cd_ = 0.0f;
    std::shared_ptr<HeldView> held_view_;
    float told_shot_ = 0.0f;                // PlayerState::fp_ant_fire_timer when it was last told
    uint8_t told_shots_ = 0u;
    float idle_s_ = 0.0f;                               // since the player touched anything
    TcThrownOut thrown_out_ = TcThrownOut::No;
    TcGogglesHud goggles_{};
    float goggles_s_ = 0.0f;
    uint8_t goggles_known_ = 0u;                        // lives as a spy in which they have looked through them
    uint8_t goggles_hints_ = 0u;                        // how often they have been told of them in this life,
    float goggles_hint_s_ = 0.0f;                       // since when,
    uint32_t goggles_tip_ = 0u;                         // and in which line
    bool goggles_used_ = false;
    Vec3 my_fall_{};                                    // where the player went down last,
    float my_fall_s_ = -1e3f;                           // and when (time_sec_)
    TcWheelHands wheel_hands_{};                       // in a vehicle
    uint32_t start_in_ = kNoWheel;                      // they deploy into that one
};

} // namespace turncoat::sim

#pragma once

// How the player's hands and the thing in them move on TC maps. An item finds its clips once, when it is built;
// EvaluateHeldPose layers them: idle and aimed pose, walking, sprinting, an action such as a reload, shots on top.

#include "tc_ant_decoder.h"

#include <array>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace turncoat::assets {

// Shots of an automatic weapon one after the other in a single additive clip.
struct HeldBurst {
    const AntClip* clip = nullptr;
    std::vector<float> peaks;               // seconds: when a shot has pushed the weapon furthest back
};

// Clips of one item, null = it has none. They live in the item's bank or in the shared motions.
struct HeldClips {
    const AntClip* idle = nullptr;
    const AntClip* zoom = nullptr;
    const AntClip* zoom_in = nullptr;       // the way from idle to zoom
    const AntClip* sprint = nullptr;
    const AntClip* hand = nullptr;          // additive: the left hand on a foregrip or launcher
    const AntClip* grip_place = nullptr;    // only bones of the gun: where the foregrip hangs
    const AntClip* deploy = nullptr;
    const AntClip* undeploy = nullptr;
    const AntClip* reload_full = nullptr;   // with a round in the chamber
    const AntClip* reload_empty = nullptr;
    const AntClip* bolt = nullptr;
    const AntClip* zoom_bolt = nullptr;
    const AntClip* fire = nullptr;
    const AntClip* zoom_fire = nullptr;
    const AntClip* bipod = nullptr;         // the gun resting on it
    const AntClip* bipod_zoom = nullptr;
    const AntClip* bipod_down = nullptr;    // the hand folds it out and sets the gun down
    const AntClip* bipod_up = nullptr;
    const AntClip* bipod_bolt = nullptr;    // additive, over the gun resting on it
    const AntClip* bipod_fire = nullptr;
    const AntClip* post = nullptr;          // the hands at the thing once it stands: the mortar
    const AntClip* post_work = nullptr;     // dropping a shell into it
    const AntClip* from_launcher = nullptr; // back to the gun from the launcher under its barrel
    const AntClip* loop_in = nullptr;       // repair tool: trigger down, working, trigger up
    const AntClip* loop = nullptr;
    const AntClip* loop_out = nullptr;
    const AntClip* charge_in = nullptr;     // defibrillator
    const AntClip* charge = nullptr;
    const AntClip* toss = nullptr;
    const AntClip* pull = nullptr;          // hand grenade: the pin comes out ...
    const AntClip* ready = nullptr;         // ... and it is held until the key is let go
    HeldBurst burst, zoom_burst;
    float slide_share = 1.0f;               // of the slide's way in the shared bursts
    std::vector<std::pair<const AntClip*, float>> ends; // seconds until the last movement of the actions
    std::vector<const AntClip*> low_eye;    // made for eyes 10 cm further down than the others
    std::array<const AntClip*, static_cast<size_t>(TcMove::Count)> moves{};
    float run_from = 0.0f, run_to = 0.0f;   // seconds of TcMove::Run that repeat
    TcGunLag lag[2][2][3];                 // as in TcArmMoves
    bool valid() const { return idle != nullptr; }
    const AntClip* move(TcMove m) const { return m < TcMove::Count ? moves[static_cast<size_t>(m)] : nullptr; }
};

// Motions all items share (from TC's big bank of soldier animations).
struct HeldMotions {
    const std::vector<AntClip>* clips = nullptr;
    HeldBurst burst[2], zoom_burst[2];      // [1] = with the bolt going back and forth
    const AntClip* push = nullptr;          // held back into the shoulder while firing
    const AntClip* zoom_push = nullptr;
};
const HeldMotions& SharedHeldMotions(const TcSkeleton& arms, const std::string& explicit_tc_root = "");

struct HeldClipOptions {
    bool foregrip = false;
    uint8_t launcher = 0u;                  // under the barrel: 1 = M320, 2 = M26
    bool gadget = false;
    bool bolt_follows_shots = false;        // the part on Wep_Slide goes back with every shot
    TcShotClips shots;
    TcArmMoves moves;
};
// [0] = the item itself, [1] = its hands on the launcher under the barrel (invalid without one).
std::array<HeldClips, 2> FindHeldClips(const TcFpAnimBank& bank, const TcSkeleton& arms, const HeldMotions& shared, const HeldClipOptions& opt);

// One of the movements laid over the pose
struct HeldLayer {
    TcMove move = TcMove::Count;
    float seconds = 0.0f;                   // in its clip
    float weight = 0.0f;
};

struct HeldPoseInput {
    TcFpActionState action = TcFpActionState::Idle;
    float time = 0.0f;                      // runs on for ever
    float stood = 0.0f;                     // of which the gun was down without them running
    float action_time = 0.0f;
    float action_dur = 0.0f;                // time the game gives the action; longer clips play faster
    bool ending = false;                    // FireLoop: the trigger was let go; FireCharge: the shock
    bool from_launcher = false;             // Deploy: the hands come from the launcher under the barrel
    float pull_s = 0.0f, holds = 0.0f;      // Throw: the arm goes forward at this action_time; how long the grenade has been held
    float zoom = 0.0f;                      // 0..1
    float sprint = 0.0f;
    float bipod = 0.0f;                     // 0..1: how far the bipod has the gun, whatever happens there
    float bipod_down = 0.0f, bipod_down_at = 0.0f; // 0..1: of that, the clip that sets it down, at this second
    float bipod_up = 0.0f, bipod_up_at = 0.0f;     // the same for lifting it off
    float shot_age = 1.0e9f;                // seconds since the last shot
    uint32_t shot_number = 0u;
    float push = 0.0f;                      // 0..1: in the middle of a burst
    float aimed_kick = 1.0f;                // share of a shot's kick that is left when aiming
    Vec3 lag{};                             // how far the gun trails behind the view: up, right, leaning right (radians)
    std::array<HeldLayer, 32> layers{};
    uint32_t layer_count = 0u;

    void Add(TcMove move, float seconds, float weight) {
        if (weight > 0.001f && move < TcMove::Count && layer_count < layers.size()) layers[layer_count++] = { move, seconds, weight };
    }
};

// When which of the bipod's clips runs: the nodes IntoSupportedShooting, SupportedShooting and OutSupportedShooting of TC's
// state flow 1P_ActionsStateFlow.
class BipodMoves {
public:
    struct Now {
        bool rests = false;                 // it has something to stand on
        bool aims = false;                  // the sight is wanted
        bool busy = false;                  // the hands reload or draw the gun
        bool moves = false;                 // the player walks or crawls away
        float zoom = 0.0f;                  // how far the sight is at the eye
        float settle_s = 0.3f;              // so long until the gun counts as resting
    };
    void Step(const HeldClips& c, const Now& now, float dt);
    void Into(HeldPoseInput& in) const;
    void Reset() { *this = BipodMoves{}; }

private:
    enum class At : uint8_t { Off, Down, On, Up } at_ = At::Off;
    float down_at_ = 0.0f, up_at_ = 0.0f;
    float weight_ = 0.0f, down_ = 0.0f, up_ = 0.0f;
    float rate_ = 1.0f;
};

struct HeldPose {
    std::vector<BoneTrs> trs;               // bones of the arms' skeleton
    Mat4 inv_camera = Mat4::identity();     // right-handed, as the bones
    Mat4 wep_root = Mat4::identity();       // left-handed camera space
    Mat4 look = Mat4::identity();           // the clips turn and move the eyes as well; left-handed camera space
    const char* clip = "";
};
// `shift` moves arms and item together, in camera space (x right, y up, z forward).
void EvaluateHeldPose(const HeldClips& c, const HeldMotions& shared, const TcSkeleton& arms, const HeldPoseInput& in, const Vec3& shift, HeldPose& out);

// The hands at a mortar that stands. Arms, shell and tube keep their places in the mortar's own space, the eyes look up or down
// by `pitch` in there. `age`: seconds since the last shell was taken. `out.look` is what the clip does to the head.
void EvaluatePostPose(const HeldClips& c, const TcSkeleton& arms, float age, float pitch, HeldPose& out);

float ClipSeconds(const AntClip& c);

} // namespace turncoat::assets

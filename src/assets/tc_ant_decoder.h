#pragma once

#include "tc_turncoat_loader.h"
#include "../core/tc_ant_types.h"
#include "../core/types.h"

#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace turncoat::assets {

// ============================================================================
// M1a F3a: Turncoat SkeletonAsset Parser (zero D3D/render headers)
// ============================================================================
struct TcSkeleton {
    std::string name;
    std::vector<std::string> bone_names;
    std::vector<int32_t> parent_indices; // -1 for root bones
    std::vector<Mat4> local_bind_poses;
    std::vector<Mat4> model_bind_poses;
    std::vector<Mat4> inv_bind_poses;
    // Worked out once by Prepare(); a skeleton without them works too, only slower
    std::vector<BoneTrs> local_bind_trs;
    bool parents_first = false;          // no bone comes before the one it hangs on

    void Prepare();

    bool valid() const {
        const size_t n = bone_names.size();
        return n > 0u &&
               parent_indices.size() == n &&
               local_bind_poses.size() == n &&
               model_bind_poses.size() == n &&
               inv_bind_poses.size() == n;
    }

    int32_t find_bone(const std::string& bone_name) const;
};

// Decodes a SkeletonAsset instance from a parsed Turncoat binary EBX (0x0FB2D1CE).
bool ParseSkeletonAssetFromEbx(const Fb2EbxDocument& doc, TcSkeleton& out_skel);

// Convenience loader: reads a named SkeletonAsset EBX from the local TC install and parses TcSkeleton.
bool LoadTcSkeleton(
    const std::string& skeleton_ebx_name,
    TcSkeleton& out_skel,
    bool include_xp1 = true,
    bool include_xp2 = true,
    const std::string& explicit_tc_root = "");

// Populates LoadedMesh::inv_bind_poses and skeleton_name from a TcSkeleton via mesh_bone_to_skeleton.
// Preserves existing inv_bind_poses[j] when mesh_bone_to_skeleton[j] == UINT32_MAX, and returns false
// if mesh is unskinned, mapped_count == 0, or any mapped bone index is out of range of skel.
bool PopulateMeshSkinningFromSkeleton(LoadedMesh& mesh, const TcSkeleton& skel);

// ============================================================================
// M1b F2: ANT AssetBank (0x51A3C853) & Streaming Chunk Decoders + Evaluators
// (BoneTrs, AntCodecType, AntDofKind, AntClip defined in ../core/tc_ant_types.h)
// ============================================================================

struct AntBank {
    std::string name;
    std::vector<AntClip> clips;
    uint32_t dct_count = 0u;
    uint32_t raw_count = 0u;
    uint32_t frame_count = 0u;
    uint32_t curve_count = 0u;
    uint32_t vbr_count = 0u;
    uint32_t layout_hierarchy_count = 0u;
    uint32_t channel_to_dof_count = 0u;
    uint32_t clip_controller_count = 0u;

    bool empty() const noexcept { return clips.empty(); }
    const AntClip* find_clip(const std::string& clip_name) const;
};

// Parses a raw 0x51A3C853 ANT AssetBank or AntPackageAsset streaming chunk (GD.STRMl -> GD.REFLl + GD.DATAl).
// If target_skel is provided, maps each clip's channel_to_bone against target_skel; otherwise resolves
// DOF names via shared s_basicassets/b_basicassetsmp layouts (and maps channel_to_bone if auto-detected).
bool ParseAntBank(
    const std::vector<uint8_t>& raw_bytes,
    const std::string& bank_name,
    AntBank& out_bank,
    const TcSkeleton* target_skel = nullptr,
    const std::string& explicit_tc_root = "");

// Loads and parses a named 0x51A3C853 ANT AssetBank from the local TC install (MP, XP1, XP2, SP/COOP).
bool LoadTcAntBank(
    const std::string& bank_res_name,
    AntBank& out_bank,
    const TcSkeleton* target_skel = nullptr,
    bool include_xp1 = true,
    bool include_xp2 = true,
    bool include_sp_coop = true,
    const std::string& explicit_tc_root = "");

// Loads an AntPackageAsset EBX, resolves its StreamingGuid chunk, and decodes all contained clips.
bool LoadAntPackageClips(
    const std::string& ant_package_ebx_name,
    std::vector<AntClip>& out_clips,
    const TcSkeleton* target_skel = nullptr,
    bool include_xp1 = true,
    bool include_xp2 = true,
    const std::string& explicit_tc_root = "");

// Maps clip.channel_dof_names -> clip.channel_to_bone against skel (UINT16_MAX for unmapped/helper DOFs).
void BindAntClipToSkeleton(AntClip& clip, const TcSkeleton& skel);
void BindAntBankToSkeleton(AntBank& bank, const TcSkeleton& skel);

// Evaluates an AntClip at time_sec into local bone TRS transforms initialized from skel.local_bind_poses.
// All output quaternions are normalized (||q| - 1| <= 0.001). Empty AntClip{} yields exact bind pose.
void EvaluateAntClip(
    const AntClip& clip,
    float time_sec,
    const TcSkeleton& skel,
    std::vector<BoneTrs>& out_local_trs);

// Computes D3D row-vector skinning matrices: out_palette[j] = mesh_inv_bind_poses[j] * global_pose[bone_map[j]].
// Unmapped slots (UINT32_MAX) yield Mat4::identity(). Bind-pose local_trs yields Mat4::identity() across palette.
// `placed` pins bones where something else (the ragdoll) has put them, in the space of the skeleton; the others hang on
// these as usual.
void BuildSkinningPalette(
    const TcSkeleton& skel,
    const std::vector<BoneTrs>& local_trs,
    const std::vector<Mat4>& mesh_inv_bind_poses,
    const std::vector<uint32_t>& bone_map,
    std::vector<Mat4>& out_palette,
    const std::vector<std::pair<int32_t, Mat4>>* placed = nullptr);

// Transforms a raw skinning palette (from BuildSkinningPalette) into mesh vertex space
// by applying ConjugateMirrorX (if mesh.needs_palette_mirror_x()) and A^-1 * M * A (if mesh.has_skin_post_transform).
void TransformSkinningPaletteToMeshSpace(
    const LoadedMesh& mesh,
    std::vector<Mat4>& in_out_palette);

// Computes raw skinning palette via BuildSkinningPalette and transforms it into mesh vertex space.
void BuildMeshSkinningPalette(
    const TcSkeleton& skel,
    const std::vector<BoneTrs>& local_trs,
    const LoadedMesh& mesh,
    std::vector<Mat4>& out_palette);

// ============================================================================
// M1b F3b: animtrackdata (0xD070EED1) Cubic Hermite Keyframe Decoder
// (AnimTrackSample, AnimTrackChannel, AnimTrackClip, AnimTrackEvalResult defined in ../core/tc_ant_types.h)
// ============================================================================

// Parses a headerless 24-byte-per-keyframe 0xD070EED1 animtrackdata buffer (optionally slicing KeyStartIndex..KeyCount).
bool ParseAnimTrackData(
    const std::vector<uint8_t>& raw_bytes,
    const std::string& track_name,
    AnimTrackClip& out_clip,
    uint32_t key_start_index = 0u,
    uint32_t key_count = UINT32_MAX,
    int32_t transform_part = -1);

// Loads and parses a named 0xD070EED1 animtrackdata resource from the local TC install.
bool LoadTcAnimTrack(
    const std::string& res_name,
    AnimTrackClip& out_clip,
    bool include_xp1 = true,
    bool include_xp2 = true,
    const std::string& explicit_tc_root = "");

// Parses TransformPartPropertyTrackData entries in a VehicleBlueprint/SequenceEntityData EBX and binds 0xD070EED1 slices.
bool LoadTcAnimTrackSequence(
    const std::string& blueprint_ebx_name,
    std::vector<AnimTrackClip>& out_clips,
    bool include_xp1 = true,
    bool include_xp2 = true,
    const std::string& explicit_tc_root = "");

// Evaluates a single- or multi-channel AnimTrackClip at time_sec using cubic Hermite tangents (slope = dy / max(dx, 1e-6f)).
AnimTrackEvalResult EvaluateAnimTrack(const AnimTrackClip& track, float time_sec);

// ============================================================================
// M1b F4b: Authentic TC Asset Coverage & Missing Asset Audit Report
// (TcAssetCoverageEntry & TcAssetCoverageReport defined in ../core/tc_ant_types.h)
// ============================================================================

// Audits the local TC install and builds a live, gap-focused TcAssetCoverageReport.
TcAssetCoverageReport BuildTcAssetCoverageReport(const std::string& explicit_tc_root = "");

// ============================================================================
// M3 F7: Authentic TC 3P Soldier ANT Animator (b_basicassetsmp + s_basicassets)
// ============================================================================
// How somebody holds what is in their hands, in the order of TC's files. The first six have animations of their own; with a
// machine gun, a sniper rifle or a shotgun people move as with a rifle, but fire and load in another way.
enum class TcHold : uint8_t { Rifle = 0, Hand, Bags, MachineGun, Launcher, Pistol, SniperRifle, Shotgun, Nothing, Count };

enum class TcSoldierAnimClipId : uint8_t {
    StandIdle = 0,
    WalkFwd,
    WalkBwd,
    WalkLeft,
    WalkRight,
    RunFwd,
    RunBwd,
    RunLeft,
    RunRight,
    Sprint,
    CrouchIdle,
    SneakFwd,
    SneakBwd,
    SneakLeft,
    SneakRight,
    ProneIdle,
    CrawlFwd,
    CrawlBwd,
    CrawlLeft,
    CrawlRight,
    SwimIdle,
    SwimFwd,
    SwimBwd,
    SwimLeft,
    SwimRight,
    SwimSprint,
    JumpStill,
    JumpInAir,
    SprintJump,
    DropLand,
    StandAimUp,
    StandAimDwn,
    StandAimLeft,
    StandAimRight,
    CrouchAimUp,
    CrouchAimDwn,
    ProneAimUp,
    ProneAimDwn,
    StandFire,
    CrouchFire,
    ProneFire,
    ReloadStand,
    ReloadCrouch,
    ReloadProne,
    HitStandFront,
    HitStandBack,
    HitStandLeft,
    HitStandRight,
    HitCrouch,
    HitProne,
    MeleeStand,
    MeleeCrouch,
    MeleeProne,
    DeathStand0,
    DeathStand1,
    DeathStand2,
    DeathCrouch,
    DeathProne,
    DeathRun,
    DeathExplosionStand,
    DeathExplosionMoving,
    DeathExplosionProne,
    SwimDeath,
    StandAimed,             // looking over the sights
    WalkLeftBack,           // the same step for those who also go back: the hips face the other way
    WalkRightBack,
    RunLeftBack,
    RunRightBack,
    SneakLeftBack,
    SneakRightBack,
    CrouchAimLeft,
    CrouchAimRight,
    ProneAimLeft,
    ProneAimRight,
    RunAimUp,               // aiming on the move
    RunAimDwn,
    RunBackAimUp,
    RunBackAimDwn,
    SneakAimUp,
    SneakAimDwn,
    SneakBackAimUp,
    SneakBackAimDwn,
    StandToCrouch,
    CrouchToStand,
    StandToProne,
    ProneToStand,
    CrouchToProne,
    ProneToCrouch,
    ThrowStand,             // a grenade, with something else in the other hand
    ThrowCrouch,
    ThrowProne,
    DrawStand,
    DrawCrouch,
    DrawProne,
    StowStand,
    StowCrouch,
    StowProne,
    VaultLow,
    VaultHigh,
    VaultUp,
    FallFar,
    TurnLeft90,
    TurnLeft180,
    TurnRight90,
    TurnRight180,
    CrouchTurnLeft90,
    CrouchTurnRight90,
    ProneTurnLeft90,
    ProneTurnRight90,
    PaddlesAhead,   // a defibrillator in both hands
    PaddlesDown,
    MortarFire,     // kneeling at a mortar and dropping a shell into it; begins and ends at rest, around the mortar's own middle
    JumpBwd,        // JumpInAir is the one ahead
    JumpLeft,
    JumpRight,
    SprintLeft,     // 45 degrees to the side
    SprintRight,
    StopWalk,       // the feet come to rest on the spot
    StopRun,
    StopSprint,
    StopSneak,
    SprintToProne,
    Count
};

// One of TC's weapons and gadgets: how the hands lie on it and how it is loaded.
struct TcWeaponMoves {
    using Clip = int32_t;                               // see TcSoldierAnimBank::clip
    uint32_t id = 0u;                                   // its file calls it that; 0 = there is no such weapon
    TcHold hold = TcHold::Rifle;
    // Added to how such a thing is held: [standing, lying, crawling, sprinting][nothing under the barrel, foregrip, M320, M26]
    std::array<std::array<Clip, 4>, 4> hands{};
    std::array<std::array<Clip, 3>, 3> reload{};        // [standing, crouching, lying][the weapon, its M320, its M26]
    std::array<Clip, 3> bolt{};                         // the bolt or pump after a shot
    std::array<Clip, 3> put{};                          // throwing or putting down what lies in the hands
    std::array<std::array<Clip, 3>, 3> bipod{};         // [standing, crouching, lying][the gun rests on it, it is folded out, folded in]
    float bipod_legs = 0.17f;                           // m from its joint down to the ground
};

// Stepping round on the spot: how far the feet have come at each moment
struct TcTurnSteps {
    float seconds = 0.0f;                               // 0 = there is no such animation
    std::array<float, 25> way{};                        // radians to the right, in even steps from beginning to end
    float at(float t) const {
        const float k = clamp_val(t / std::max(0.01f, seconds), 0.0f, 1.0f) * static_cast<float>(way.size() - 1u);
        const size_t i = std::min(static_cast<size_t>(k), way.size() - 2u);
        return lerp(way[i], way[i + 1u], k - static_cast<float>(i));
    }
    // When they have come that far
    float when(float radians) const {
        size_t i = 0u;
        while (i + 1u < way.size() && std::fabs(way[i + 1u]) < std::fabs(radians)) ++i;
        return seconds * static_cast<float>(i) / static_cast<float>(way.size() - 1u);
    }
};

// One of TC's ways over cover, measured from its clip in even steps, as seen from where it begins: x to the left, y up,
// z ahead. That is what has to be fitted to the thing that stands there (sim/tc_climbs.inl).
struct TcClimbWay {
    static constexpr size_t kSteps = 42u;
    struct Foot { float sole = 0.0f, heel = 0.0f, tip = 0.0f; };    // how high its lowest place is; where it begins and ends
    struct Step { Vec3 root{}, palm{}; float hips = 0.0f; std::array<Foot, 2> feet{}; }; // palm: of the left hand, the other one has the gun
    const AntClip* clip = nullptr;
    float seconds = 0.0f;                               // 0 = there is no such animation
    float rests = -1.0f, leaves = -1.0f;                // s: meanwhile the hand lies on the edge
    float edge = 0.0f, surface = 0.0f;                  // where it lies there
    float lands = 0.0f;                                 // s: a foot is down again
    std::array<Step, kSteps + 1u> steps{};
    Step at(float t) const {
        const float k = clamp_val(t / std::max(0.01f, seconds), 0.0f, 1.0f) * static_cast<float>(kSteps);
        const size_t i = std::min(static_cast<size_t>(k), kSteps - 1u);
        const float part = k - static_cast<float>(i);
        const Step &a = steps[i], &b = steps[i + 1u];
        Step s{ lerp(a.root, b.root, part), lerp(a.palm, b.palm, part), lerp(a.hips, b.hips, part), {} };
        for (size_t f = 0u; f < 2u; ++f) {
            s.feet[f] = { lerp(a.feet[f].sole, b.feet[f].sole, part), lerp(a.feet[f].heel, b.feet[f].heel, part), lerp(a.feet[f].tip, b.feet[f].tip, part) };
        }
        return s;
    }
};

// TC's faces. A head has about ninety pulls ("LLidClose_13"), and each moves and turns some of its bones. Animations say how
// hard each of them pulls: 0 to 100, and nothing at all below 0, for the other way has a pull of its own.
struct TcFaceLibrary {
    static constexpr size_t kPulls = 91u;
    struct Part { uint16_t pull = 0u, bone = 0u; bool turns = false; Quat by{}; }; // moves by x, y, z
    std::vector<Part> parts;
};
struct TcFaceTrack {   // what a clip has for faces
    std::vector<std::pair<uint16_t, uint16_t>> pulls;   // which of its floats is for which pull
    std::array<int32_t, 2> eyes{ -1, -1 };              // which of its turns is for the left and the right eye
};
enum class TcFaceClip : uint8_t { Idle, IdleOther, Fire, Hit, Dead, Count };

struct TcSoldierAnimBank {
    static constexpr size_t kClips = static_cast<size_t>(TcSoldierAnimClipId::Count), kHolds = static_cast<size_t>(TcHold::Count);
    AntBank bank_mp;
    AntBank bank_sp;
    // A clip is named by a number: from 0 on it is one of bank_mp, from -2 down one of bank_sp (-2 is the first), -1 = none
    std::array<std::array<int32_t, kClips>, kHolds> moves{};
    std::vector<TcWeaponMoves> weapons;                // by TC's own number
    // Measured from the clips: how far a loop of the legs is behind the one for running ahead (share of the loop), and by how
    // much a whole aiming clip turns the gun (radians, up or to the right)
    std::array<std::array<float, kClips>, kHolds> phase{}, reach{};
    // [hold][standing, crouching, lying][left by 90 degrees, left by 180, right by 90, right by 180]
    std::array<std::array<std::array<TcTurnSteps, 4>, 3>, kHolds> turns{};
    std::array<std::array<TcClimbWay, 3>, kHolds> climbs{}; // [hold][over something low, over something high, up onto it]
    std::array<int32_t, 4> left_arm{ -1, -1, -1, -1 };       // upper arm, forearm, hand, middle finger
    std::array<std::array<int32_t, 3>, 2> legs{ std::array<int32_t, 3>{ -1, -1, -1 }, std::array<int32_t, 3>{ -1, -1, -1 } }; // left, right: thigh, shin, foot
    // Added to a gun on its bipod, [standing, crouching, lying]: aiming up, down, left, right with how far that turns the gun, and
    // for something higher or lower to lie on with how much higher that brings the gun
    struct Swing { int32_t clip = -1; float reach = 0.0f; };
    std::array<std::array<Swing, 4>, 3> bipod_aim{};
    std::array<std::array<Swing, 2>, 3> bipod_high{};
    static constexpr float kBipodStretch = 1.6f;        // so many times as far as TC raises it
    std::array<float, 2> bipod_most{ 1.36f, 1.1f };     // [standing, crouching] m, the highest thing the gun can stand on with them
    std::array<int32_t, 3> bipod_fire{ -1, -1, -1 };
    int32_t bipod_bone = -1;                                 // where its legs hang on the gun
    // Struck by a bullet: [standing, crouching, running][from ahead, from behind, from the left, from the right][the first to the
    // fourth hit in a row]. Who lies has one for all (HitProne).
    std::array<std::array<std::array<int32_t, 4>, 4>, 3> struck{};
    // How much of an animation of the hands the rest of the body takes over while the legs are busy (0 = hips, legs, root)
    std::vector<float> upper_body_mask;
    int32_t right_hand_bone = -1;
    int32_t wep_root_bone = -1; // Where TC hangs the gun, knife or launcher (x right, y up, z along the barrel)
    int32_t aitraj_bone = -1;
    int32_t traj_bone = -1;
    int32_t hips_bone = -1;
    uint32_t resolved_clip_count = 0u;
    std::unordered_map<uint32_t, TcFaceLibrary> faces;             // by TC's number, see TcArsenal().FaceOf
    std::unordered_map<uint32_t, TcFaceTrack> face_tracks;         // clips of bank_sp that move faces, by their place in it
    std::array<int32_t, static_cast<size_t>(TcFaceClip::Count)> face_clips{ -1, -1, -1, -1, -1 };
    std::array<int32_t, 2> face_eyes{ -1, -1 };                     // bones
    bool valid() const { return get_clip(TcSoldierAnimClipId::StandIdle) != nullptr; }
    const AntClip* clip(int32_t number) const {
        const AntBank& of = number >= 0 ? bank_mp : bank_sp;
        const size_t i = static_cast<size_t>(number >= 0 ? number : -2 - number);
        return number != -1 && i < of.clips.size() ? &of.clips[i] : nullptr;
    }
    const AntClip* get_clip(TcSoldierAnimClipId id, TcHold hold = TcHold::Rifle) const {
        const size_t i = static_cast<size_t>(id), h = static_cast<size_t>(hold);
        if (i >= kClips) return nullptr;
        if (h < kHolds) if (const AntClip* c = clip(moves[h][i])) return c;
        return clip(moves[0][i]);
    }
    // Whether it is held the way TC does it, or everything like a rifle for want of better
    bool knows(TcHold hold) const {
        const size_t h = static_cast<size_t>(hold);
        return h < kHolds && moves[h][0] != -1 && !weapons.empty();
    }
    // Number of the weapon its file calls `id`, 255 = none
    uint8_t weapon_number(uint32_t id) const {
        for (size_t i = 0u; i < weapons.size() && i < 255u; ++i) if (id != 0u && weapons[i].id == id) return static_cast<uint8_t>(i);
        return 255u;
    }
};

struct SoldierAntState {
    uint8_t stance = 0u;        // 0 = stand, 1 = crouch, 2 = prone
    bool moving = false;
    float move_speed = 0.0f;    // m/s
    float forward_dot = 1.0f;   // dot(vel_dir, facing_fwd)
    float right_dot = 0.0f;     // dot(vel_dir, facing_right)
    bool sprinting = false;
    bool airborne = false;
    bool swimming = false;
    bool reloading = false;
    float reload_time = 0.0f;
    bool firing = false;
    float fire_time = 0.0f;
    bool melee = false;         // knife slash in progress
    float melee_time = 0.0f;    // seconds since the slash started
    float hit_reaction_timer = 0.0f; // a glimpse of the reaction, for who does not know hit_age
    uint8_t hit_dir_quad = 0u;  // 0=front, 1=back, 2=left, 3=right
    float hit_age = -1.0f;      // since the last hit: the whole reaction, a good second of it
    uint8_t hit_row = 0u;       // hits before it that came while they still reacted to the one before
    float hit_before = -1.0f;   // how old the hit before it was when it came, below 0 = nothing was left of that one
    bool dead = false;
    float death_time = 0.0f;
    uint8_t death_variant = 0u;
    bool explosive_death = false;
    float aim_pitch_rad = 0.0f; // [-1.2, +1.2]
    float aim_yaw_offset_rad = 0.0f; // how far to the right of their feet they look
    float anim_time = 0.0f;
    float gait_cycles = -1.0f;  // >= 0: walk cycles completed; drives the moving clips so feet match ground speed

    // What is in their hands
    TcHold hold = TcHold::Rifle;
    uint8_t weapon = 255u;      // number of the weapon, 255 = not known
    uint8_t gun = 255u;         // what one sees in their hands: the gun of this kit (KitId), 254 a knife or nothing, 255 = not known
    uint8_t under_barrel = 0u;  // 1 foregrip, 2 M320, 3 M26
    bool aiming = false;        // they look over the sights
    // How long it has been going on (s), below 0 = it does not
    float shot_age = -1.0f;     // since the last shot; without it `firing` and `fire_time` count
    float bolt_time = -1.0f;
    float throw_time = -1.0f;   // of a grenade out of the free hand
    float put_time = -1.0f;     // of what is in the hands
    bool hand_empty = false;    // and it has left them
    float draw_time = -1.0f;    // since they took this into their hands
    float reload_length = 0.0f; // the whole of this reload, 0 = as long as the animation
    // Getting up or down: they were in `stance_before` that long ago
    uint8_t stance_before = 0u;
    float stance_time = -1.0f;
    uint8_t turn = 0u;          // steps round on the spot: 1 left by 90 degrees, 2 left by 180, 3 right by 90, 4 right by 180
    float turn_time = -1.0f;
    float air_time = -1.0f;     // since they left the ground
    float paddles_time = -1.0f; // since they hold a defibrillator over somebody

    // A scene two soldiers play together (a takedown with the knife). Such a clip also walks them about; the pose leaves
    // that out, so whoever draws the soldier puts them where the scene has them at that time.
    const AntClip* scene = nullptr;
    float scene_time = 0.0f;
    float scene_weight = 1.0f;  // < 1: mixed with what they do otherwise
    Vec3 scene_at{};            // where it plays as seen from their feet (x to the left, y up, z ahead) ...
    float scene_turn = 0.0f;    // ... and how far to the right it is turned (radians)
    const std::vector<BoneTrs>* lay = nullptr; // the scene begins from this pose of theirs ...
    float lay_weight = 0.0f;    // ... and how much of it is still to be seen

    // One of TC's deaths by bullets (Tc bank, any clip). It carries the body along; the pose leaves that out and keeps the
    // hips at `fall_hips` (x and z, in the skeleton's own mirrored space), so whoever draws the soldier moves them.
    const AntClip* fall = nullptr;
    Vec3 fall_hips{};
    const SoldierAntState* before = nullptr; // what they were doing when it happened ...
    float before_weight = 0.0f;              // ... and how much of that is still to be seen

    // Comes to a halt: went at a walk, a run, a sprint before (1, 2, 3), and s since then, below 0: it was long ago
    uint8_t stop_from = 0u;
    float stop_time = -1.0f;
    bool dives = false;         // down onto the belly out of a sprint

    // The gun on its bipod: s since the hand began to fold it out, or since it was lifted again; below 0 it is not
    float bipod_time = -1.0f, bipod_up = -1.0f;
    float bipod_high = -1.0f;   // what it stands on is that high above the feet (m), below 0: as TC's pose has it,
    Vec2 bipod_reach{};         // and begins and ends that far ahead
    float bipod_yaw = 0.0f;     // they have turned that far to the right since then (rad)

    // On the way over something (sim/tc_climbs.inl): one of TC's clips for that, or for now still their own steps. Everything
    // the body does on the way it does up here, `climb_at` is how far it is from where they are drawn (x to the left, y up, z ahead).
    bool climbs = false;
    const AntClip* climb = nullptr;
    float climb_time = 0.0f;    // s of the clip
    float climb_weight = 0.0f;  // the rest: what they do otherwise
    float climb_turn = 0.0f;    // the way goes that far to the right of where they look (rad)
    float climb_lift = 0.0f;    // how much higher than their own steps the clip has to be
    Vec3 climb_at{};
    float climb_hold = 0.0f;    // 0..1: the left hand lies on the edge, which is
    Vec2 climb_edge{};          // from there to there on the way,
    float climb_high = 0.0f;    // that high,
    float climb_aside = 0.0f;   // and at most that far to the left, all from where they are drawn

    // Who lies on a slope lies along it: how much the ground rises per metre ahead and to the right
    float rise_ahead = 0.0f;
    float rise_right = 0.0f;
};

// What a face shows, as in TC's MP_AI_FaceStateFlow. Step() goes on by dt with what is happening.
struct TcFaceNow {
    static constexpr float kFades = 0.25f;                          // s, from one to another
    float fire = 0.0f, hit = 0.0f;                                  // s since it began
    float fire_share = 0.0f, hit_share = 0.0f, dead_share = 0.0f;   // how much of it is to be seen
    void Step(bool firing, bool is_hit, bool dead, float dt);
};
// Puts a face onto a pose. idle_time: s, begins somewhere else for everybody; scene: a clip with a face of its own (a takedown).
void PoseTcFace(const TcSoldierAnimBank& bank, const TcFaceLibrary& head, const TcFaceNow& now, float idle_time,
                 const AntClip* scene, float scene_time, std::vector<BoneTrs>& in_out_local_trs);

// Loads b_basicassetsmp & s_basicassets bound to veniceantske01 and validates all F7 clip slots.
bool LoadTcSoldierAnimBank(
    TcSoldierAnimBank& out_bank,
    const TcSkeleton& skel_3p,
    bool include_xp1 = true,
    bool include_xp2 = true,
    const std::string& explicit_tc_root = "");

// Blends an additive ANT clip (weight in [0..1]) onto in_out_local_trs without disturbing unmapped channels.
void ApplyAdditiveAntClip(
    const AntClip& clip,
    float time_sec,
    const TcSkeleton& skel,
    float weight,
    std::vector<BoneTrs>& in_out_local_trs);

// Layers a full/partial non-additive ANT clip onto in_out_local_trs; bone_mask: how much of it each bone takes (empty = all),
// `all` = how far that goes up to everything for every bone.
void LayerAntClip(
    const AntClip& clip,
    float time_sec,
    const TcSkeleton& skel,
    const std::vector<float>& bone_mask,
    float weight,
    std::vector<BoneTrs>& in_out_local_trs,
    float all = 0.0f);

// Evaluates complete layered 3P TC soldier pose (locomotion + hands + reload, throw, fire, hit + aim, or a death). `out_kind`
// changes whenever the body goes over to something else from one moment to the next, so whoever draws it can blend.
void EvaluateSoldierAntPose(
    const TcSoldierAnimBank& bank,
    const TcSkeleton& skel_3p,
    const SoldierAntState& state,
    std::vector<BoneTrs>& out_local_trs,
    const char** out_primary_clip_name = nullptr,
    uint32_t* out_kind = nullptr);

// Lets one movement go over into the next: what is left of the difference to the last picture fades away.
struct TcPoseBlend {
    uint32_t kind = 0u;                                 // what the body was doing in the last picture (`out_kind` above)
    float age = 0.0f, length = 0.0f;
    std::vector<BoneTrs> shown, off;                    // the pose of the last picture; how far that was from the new one
    uint32_t item = 0u;                                 // what was in the hands in the last picture
    bool new_item = false;                              // they have changed it during this
    float stop_time = -1.0f, feet_age = -1.0f;          // of the last picture; s since the feet began to settle, below 0: they do not
    std::array<Vec3, 2> feet{};                         // where they were then,
    size_t first_foot = 0u;                             // and which of them goes first
    // Turncoat's own movements (tc_soldier_moves.h): how much each hand is on the gun, now and before this; where it was on it
    std::array<float, 2> on{}, on_was{};
    std::array<BoneTrs, 2> hand_was{};
    float landed = -1.0f;                               // s since they came down from a jump
};
// Something new in the hands was nowhere before: it goes along with the right one
void CarryPoseOver(TcPoseBlend& blend, const TcSoldierAnimBank& bank, const TcSkeleton& skel_3p, const SoldierAntState& state, std::vector<BoneTrs>& pose, uint32_t kind, float dt);

// Walks parent chain of target_bone to compute its RH skeleton model-space transform in O(depth) steps.
Mat4 ComputeSkeletonBoneModelTransform(
    const TcSkeleton& skel,
    const std::vector<BoneTrs>& local_trs,
    int32_t target_bone);

// ============================================================================
// Ragdoll of the multiplayer soldier (animations/settings/ragdolls/ragdoll01)
// ============================================================================
// Reads a Havok 2010.2 packfile holding hkpRigidBody / hkpConstraintInstance objects. False when it is anything else.
bool ParseHavokRagdoll(const uint8_t* data, size_t size, RagdollDef& out_def);

// Loads TC's soldier ragdoll from the local install and ties every part to its bone of `skel`.
bool LoadTcSoldierRagdoll(
    const TcSkeleton& skel,
    RagdollDef& out_def,
    const std::string& explicit_tc_root = "");

// ============================================================================
// M4 F8/F9/F10: 1P Weapon/Gadget Remapping & Per-Weapon/Gadget ANT Evaluator
// ============================================================================
// Remaps weapon/gadget MeshSet local bones (weaponske01 [0..24]) by bone name onto venice1pske01
// ([153..176] Wep_*) while retaining weaponske01 inv_bind_poses to preserve true Wep_* un-binding.
bool RemapWeaponMeshSkinningTo1pSkeleton(
    LoadedMesh& mesh,
    const TcSkeleton& skel_wep,
    const TcSkeleton& skel_1p);

enum class TcFpClipKind : uint8_t {
    Idle = 0,
    ZoomIdle,
    Sprint,
    Deploy,
    Undeploy,
    ReloadFull,
    ReloadEmpty,
    ZoomIn,
    ZoomOut,
    Fire,
    ZoomFire,
    BoltAction,
    ZoomBoltAction,
    BipodIdle,
    BipodZoomIdle,
    BipodDeploy,
    BipodUndeploy,
    FireIn,
    FireLoop,
    FireEnd,
    FireChargeIn,
    FireCharge,
    FireChargeOut,
    ThrowExpl,
    FireStart,
    FireRelease,
    Count
};

struct TcFpAnimBank {
    std::string source_name;
    AntBank bank;
    std::array<int32_t, static_cast<size_t>(TcFpClipKind::Count)> clip_indices{};
    int32_t camera_joint_bone = -1;
    int32_t wep_root_bone = -1;
    uint32_t resolved_clip_count = 0u;
    std::vector<float> clip_motion_sec; // per bank clip: when its last visible movement ends (0 = not measured)

    TcFpAnimBank() { clip_indices.fill(-1); }

    float motion_sec(const AntClip* clip) const {
        if (!clip || bank.clips.empty() || clip < bank.clips.data()) return 0.0f;
        const size_t ci = static_cast<size_t>(clip - bank.clips.data());
        return (ci < clip_motion_sec.size()) ? clip_motion_sec[ci] : 0.0f;
    }

    bool valid() const {
        return !bank.clips.empty() &&
               clip_indices[static_cast<size_t>(TcFpClipKind::Idle)] >= 0;
    }

    const AntClip* get_clip(TcFpClipKind kind) const {
        const size_t idx = static_cast<size_t>(kind);
        if (idx >= clip_indices.size()) return nullptr;
        const int32_t ci = clip_indices[idx];
        return (ci >= 0 && static_cast<size_t>(ci) < bank.clips.size())
            ? &bank.clips[static_cast<size_t>(ci)] : nullptr;
    }
};

enum class TcFpActionState : uint8_t {
    Idle = 0,
    Deploy,
    Undeploy,
    Sprint,
    ReloadFull,
    ReloadEmpty,
    Fire,
    FireLoop,
    FireCharge,
    Throw,
    BoltAction
};

struct TcFpAnimState {
    TcFpActionState action = TcFpActionState::Idle;
    float anim_time = 0.0f;
    float action_time = 0.0f;
    float action_dur = 0.0f;   // > 0: time the game gives this action; longer clips play faster so the move completes
    float zoom_blend = 0.0f;   // 0 = hipfire (IdlePose), 1 = ADS (ZoomPose)
    float sprint_blend = 0.0f; // 0..1
    bool bipod_deployed = false;
    bool firing = false;
    float fire_time = 0.0f;
    bool reloading_empty = false;
};

// Maps kit default weapon, PrimaryWeaponId, or KitGadgetId to its authentic TC AntPackageAsset EBX path.
const char* TcKitDefaultWeaponAntPackageEbx(KitId kit, uint8_t team = 1u);
const char* TcPrimaryWeaponAntPackageEbx(PrimaryWeaponId id, KitId fallback_kit, uint8_t team = 1u);
const char* TcGadgetAntPackageEbx(KitGadgetId gadget);

// Loads an AntPackageAsset EBX bound to venice1pske01 and resolves all TcFpClipKind slots via exact non-additive priority.
bool LoadTcFpAnimBank(
    TcFpAnimBank& out_bank,
    const std::string& ant_package_ebx_name,
    const TcSkeleton& skel_1p,
    const std::string& explicit_tc_root = "");

// Loads M67 (and SmokeGrenade fallback) 1P grenade clips from s_basicassets bound to venice1pske01.
bool LoadTcM67FpAnimBank(
    TcFpAnimBank& out_bank,
    const TcSkeleton& skel_1p,
    const std::string& explicit_tc_root = "");

// Loads the combat knife's 1P clips (idle, draw, holster, sprint and the Melee2 slash as Fire) from s_basicassets.
bool LoadTcKnifeFpAnimBank(
    TcFpAnimBank& out_bank,
    const TcSkeleton& skel_1p,
    const std::string& explicit_tc_root = "");

// How far the "hold the weapon further up, left, ..." animations move it, in metres: [0] = right, up, forward,
// [1] = left, down, back; from the hip and aimed. Zeros when they are not there.
void TcHoldAnimationRange(
    const TcSkeleton& skel_1p,
    const std::string& explicit_tc_root,
    Vec3 (&hip)[2],
    Vec3 (&aimed)[2]);

// Additive motions every weapon shares (bursts, breathing, steps), from s_basicassets; they stay loaded.
const std::vector<AntClip>& TcSharedMotionClips(const TcSkeleton& skel_1p, const std::string& explicit_tc_root = "");

// What TC plays for the shots of a weapon (TcGunParts::anim_id) in the player's hands: AntClip::guid of a clip of the
// weapon's own bank or of the shared ones, zeros = its lists name none.
struct TcShotClips {
    using Id = std::array<uint8_t, 16>;
    bool bursts = false;    // rifles and machine guns shake in a loop while they fire, the others play a clip for each shot
    Id hip{}, aimed{};
    // On a bipod: setting the gun down, how it rests, the same aimed, lifting it off; working the bolt and a shot without
    // aiming, both to be laid over the way it rests
    Id sets_down{}, rests{}, rests_aimed{}, lifts{}, rests_bolt{}, rests_shot{};
};
TcShotClips TcShotClipsFor(uint32_t weapon, const std::string& explicit_tc_root = "");

// What TC lets the player's arms and eyes do on the move, whatever is in the hands. Each is a clip laid over the pose.
enum class TcMove : uint8_t {
    Idle, IdleOther, AimedIdle, Run, RunNoise, Sneak, AimedWalk, Sprint, StartSprint,
    ToCrouch, ToCrouchAimed, FromCrouch, FromCrouchAimed, ToProne, ToProneAimed, FromProne, FromProneAimed, Jump, Land, ProneTurn,
    OverLow, OverHigh, UpHigh, Dive, CrawlAhead, CrawlBack, CrawlLeft, CrawlRight,
    LeanLeft, LeanRight, LeanAhead, LeanBack, LookDown, LookUp, AimedLeanLeft, AimedLeanRight, LyingLeanLeft, LyingLeanRight, Count
};
// How the gun trails behind when the view turns, about one axis: the share of the way it catches up at once, how fast what
// is left builds up, the part of the turn it feels, and the furthest it goes.
struct TcGunLag { float pull = 0.0f, gather = 0.0f, share = 0.0f, most_deg = 0.0f; };
struct TcArmMoves {
    using Id = std::array<uint8_t, 16>;
    std::array<Id, static_cast<size_t>(TcMove::Count)> clip{};    // as in TcShotClips
    TcGunLag lag[2][2][3];                                         // [aimed][rests on something][pitch, yaw, roll]
};
// `otherwise`: how things are held that are not in TC's list of weapons.
TcArmMoves TcArmMovesFor(uint32_t weapon, TcHold otherwise, const std::string& explicit_tc_root = "");

// Seconds until the last visible movement of a clip ends; most hold their last pose for a while.
float TcClipMotionEnd(const AntClip& clip);

// Evaluates 1P arms + weapon/gadget pose in venice1pske01 space, outputting CameraJoint^-1 (RH) and Wep_Root (LH Cam).
void EvaluateFpWeaponAndArmsAntPose(
    const TcFpAnimBank& bank,
    const TcSkeleton& skel_1p,
    const TcFpAnimState& state,
    std::vector<BoneTrs>& out_local_trs,
    Mat4* out_inv_camera_joint_rh = nullptr,
    Mat4* out_wep_root_cam_lh = nullptr,
    const char** out_clip_name = nullptr);

// ============================================================================
// M5a F11: 22 b_vehicle_* Occupant ANT Banks (veniceantske01), 9 Vehicle
//          animtrackdata (0xD070EED1) Sequences & F12 8 MP Building Destruction
// ============================================================================

struct TcVehicleOccupantBanks {
    std::array<AntBank, static_cast<size_t>(TcVehicleBankKey::Count)> banks{};
    uint32_t loaded_count = 0u;

    static const char* BankResName(TcVehicleBankKey key);

    bool Load(const TcSkeleton& skel_3p, const std::string& explicit_tc_root = "");
    bool valid() const { return loaded_count > 0u; }
    uint32_t loaded_bank_count() const { return loaded_count; }
    bool has_bank(TcVehicleBankKey key) const {
        const size_t idx = static_cast<size_t>(key);
        return idx < banks.size() && !banks[idx].clips.empty();
    }

    // Evaluates seated driver / pilot / open-gunner / door-gunner / passenger pose onto skel_3p.
    // Note: Hips translation in b_vehicle_* clips already stores RH vehicle-space seat coordinates.
    bool EvaluateOccupantPose(
        TcVehicleBankKey key,
        uint8_t seat_index,
        float anim_time,
        float turret_pitch_rad,
        float turret_yaw_rad,
        bool is_firing,
        const TcSkeleton& skel_3p,
        std::vector<BoneTrs>& out_local_trs,
        std::string* out_clip_name = nullptr) const;
};

struct TcVehicleAnimTracks {
    std::array<std::vector<AnimTrackClip>, static_cast<size_t>(TcVehicleAnimTrackKey::Count)> sequences{};
    uint32_t loaded_count = 0u;

    static const char* BlueprintEbxName(TcVehicleAnimTrackKey key);

    bool Load(const std::string& explicit_tc_root = "");
    bool valid() const { return loaded_count > 0u; }
    uint32_t loaded_sequence_count() const { return loaded_count; }
    const std::vector<AnimTrackClip>& clips(TcVehicleAnimTrackKey key) const {
        const size_t idx = static_cast<size_t>(key);
        return (idx < sequences.size()) ? sequences[idx] : sequences[0];
    }
    const AnimTrackClip* find_clip_ci(TcVehicleAnimTrackKey key, const char* substr) const;
};

struct TcDestructionAnimSlot {
    TcSkeleton skel;
    AntBank bank;
    int32_t collapse_clip_idx = -1;
    std::vector<AnimTrackClip> anim_tracks;
    bool bank_loaded = false;
    bool playable = false;
};

struct TcDestructionAnimBanks {
    // Indices 1..7 = playable SkinnedMeshAsset MP collapse animations; index 8 = low03_d2_ruin_animationset (static fallback)
    static constexpr size_t kSlotCount = 9u;
    std::array<TcDestructionAnimSlot, kSlotCount> slots{};
    TcSkeleton bigradiotower_wires_skel;
    AntBank bigradiotower_wires_bank;
    int32_t bigradiotower_wires_clip_idx = -1;
    uint32_t loaded_banks = 0u;
    uint32_t playable_slots = 0u;

    bool Load(const std::string& explicit_tc_root = "");
    bool valid() const { return playable_slots > 0u; }
    uint32_t loaded_bank_count() const { return loaded_banks; }
    uint32_t playable_collapse_count() const { return playable_slots; }

    bool EvaluateCollapsePalette(
        uint8_t kind,
        float collapse_01,
        const LoadedMesh& collapse_mesh,
        std::vector<Mat4>& out_palette,
        float* out_duration_sec = nullptr) const;

    bool EvaluateBigRadioTowerWiresPalette(
        float collapse_01,
        const LoadedMesh& wires_mesh,
        std::vector<Mat4>& out_palette) const;
};

} // namespace turncoat::assets

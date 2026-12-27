#pragma once

#include "math.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace turncoat::assets {

// ============================================================================
// Server-Safe TC ANT Clip, AnimTrackData & Coverage POD/STL Types
// (strictly zero D3D/render headers so SERVER_SOURCES stays isolated)
// ============================================================================

struct BoneTrs {
    Vec3 translation{ 0.0f, 0.0f, 0.0f };
    Quat rotation = Quat::identity();
    Vec3 scale{ 1.0f, 1.0f, 1.0f };
};

enum class AntCodecType : uint8_t {
    Unknown = 0,
    Dct     = 1, // ' TCD' (DctAnimationAsset)
    Raw     = 2, // ' WAR' (RawAnimationAsset)
    Frame   = 3, // 'MARF' (FrameAnimationAsset)
    Curve   = 4, // 'VRUC' (CurveAnimationAsset)
    Vbr     = 5  // ' RBV' (VbrAnimationAsset)
};

enum class AntDofKind : uint8_t {
    Unknown   = 0,
    Quat      = 1, // .q (dof_type_hash == 14)
    Vec3Trans = 2, // .t (dof_type_hash == 2049856663)
    Vec3Scale = 3, // .s (dof_type_hash == 2049856454)
    Float     = 4  // scalar float (dof_type_hash == 10)
};

struct AntClip {
    std::string name;
    AntCodecType codec = AntCodecType::Unknown;
    uint32_t anim_id = 0u;
    uint32_t frame_count = 0u;
    float fps = 30.0f;
    float trim_offset = 0.0f;
    bool looping = false;
    bool additive = false;
    bool has_static_only = false; // a VbrAnimationAsset in which nothing moves
    std::array<uint8_t, 16> guid{};
    std::array<uint8_t, 16> channel_to_dof_guid{};

    uint32_t quat_count = 0u;
    uint32_t vec3_count = 0u;
    uint32_t float_count = 0u;
    uint32_t key_count = 0u;

    // Frame/tick timestamps per keyframe (empty => dense 0 .. key_count-1)
    std::vector<float> key_times;
    // Keyframe-major decoded channels: [k * count + ch]
    std::vector<Quat> quats;
    std::vector<Vec3> vec3s;
    std::vector<float> floats;

    // Channel-to-DOF and Skeleton Bone binding (length = quat_count + vec3_count + float_count)
    std::vector<std::string> channel_dof_names;
    std::vector<AntDofKind> channel_dof_kinds;
    std::vector<uint16_t> channel_to_bone; // UINT16_MAX if unmapped/helper/float
    std::string bound_skeleton_name;

    bool valid() const noexcept {
        return frame_count > 0u && fps > 0.0f &&
               quats.size() == static_cast<size_t>(key_count) * quat_count &&
               vec3s.size() == static_cast<size_t>(key_count) * vec3_count &&
               floats.size() == static_cast<size_t>(key_count) * float_count;
    }
};

// ============================================================================
// Ragdoll: what a dead TC soldier is made of once physics takes over
// ============================================================================
// One rigid part of the body. Everything is measured in the frame of the skeleton bone it carries (x runs along the
// limb). The shape is a capsule from cap_a to cap_b; a ball where both are the same point.
struct RagdollPartDef {
    std::string bone_name;
    int32_t bone = -1;      // index into the skeleton
    Vec3 center{};          // centre of mass
    float inv_mass = 0.0f;
    float inv_inertia = 0.0f;
    Vec3 cap_a{};
    Vec3 cap_b{};
    float radius = 0.0f;
};

// A joint hangs the child's bone on a point of the parent and says how far it may turn (radians): the child's limb stays
// within `cone` of the parent's twist axis, within plane_min..plane_max of the plane across `parent_plane`, and rolls
// about itself by twist_min..twist_max.
struct RagdollJointDef {
    int32_t child = -1;
    int32_t parent = -1;
    Vec3 pivot{};           // in the parent's bone frame; the child turns about its own bone origin
    Vec3 child_twist{ 1.0f, 0.0f, 0.0f };
    Vec3 child_plane{ 0.0f, 1.0f, 0.0f };
    Vec3 parent_twist{ 1.0f, 0.0f, 0.0f };
    Vec3 parent_plane{ 0.0f, 1.0f, 0.0f };
    float cone = 0.0f;
    float plane_min = -1.5707963f;
    float plane_max = 1.5707963f;
    float twist_min = 0.0f;
    float twist_max = 0.0f;
};

struct RagdollDef {
    std::vector<RagdollPartDef> parts;   // parts[0] is the hips; a parent always comes before its children
    std::vector<RagdollJointDef> joints; // joints[i] holds parts[i + 1]
    bool valid() const noexcept { return parts.size() >= 2u && joints.size() + 1u == parts.size(); }
};

struct AnimTrackSample {
    float time = 0.0f;
    float value = 0.0f;
    float in_dx = 1.0f;
    float in_dy = 0.0f;
    float out_dx = 1.0f;
    float out_dy = 0.0f;
};

struct AnimTrackChannel {
    int32_t transform_part = -1; // 0..2 = PosX/Y/Z (meters), 3..5 = RotX/Y/Z (degrees), -1 = scalar
    float evaluator_fps = 1.0f;
    std::vector<AnimTrackSample> samples;
};

struct AnimTrackClip {
    std::string name;
    int32_t transform_part = -1;
    std::vector<AnimTrackSample> samples;
    std::vector<AnimTrackChannel> channels;

    bool valid() const noexcept {
        if (!samples.empty()) return true;
        for (const auto& ch : channels) {
            if (!ch.samples.empty()) return true;
        }
        return false;
    }
};

struct AnimTrackEvalResult {
    bool valid = false;
    Vec3 pos{};      // PosX, PosY, PosZ (meters)
    Vec3 rot_deg{};  // RotX, RotY, RotZ (degrees)
    Vec3 rot_rad{};  // RotX, RotY, RotZ (radians)
    float value = 0.0f;
    std::vector<float> values;
};

struct TcAssetCoverageEntry {
    std::string item_name;
    std::string category_name;
    std::string detail;
    bool has_authentic_mesh = false;
    bool has_authentic_ant = false;
};

struct TcAssetCoverageReport {
    std::string tc_root;
    uint32_t authentic_mesh_count = 0u;
    uint32_t authentic_ant_bank_count = 0u;
    uint32_t authentic_weapon_ant_count = 0u;
    uint32_t authentic_animtrack_count = 0u;
    std::vector<TcAssetCoverageEntry> entries;

    std::string FormatMarkdown() const;
};

} // namespace turncoat::assets

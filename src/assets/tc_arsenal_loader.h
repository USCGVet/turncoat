#pragma once

// Everything TC's files say about the things a soldier carries: numbers, what fits on which gun, what a
// sight shows, and which meshes hang where. Read from the player's own TC installation (see
// tc_turncoat_loader.h for the ownership rule) and kept in one small file of the user cache.
//
//   TcArsenal()          the data for the installed game; fallback numbers when there is none
//   PublishTcArsenal()   copies gun options and gadget numbers into the tables the rest of the game asks

#include "../core/game_state.h"
#include "../core/math.h"
#include "../sim/kit_loadout.h"

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace turncoat::assets {

// One mesh hung on a gun: a sight, its reticle, a rail, a suppressor, folded iron sights ...
// Names are mesh sets of the game ("weapons/accessories/acog/acog_scope_1p_mesh"), "" = none.
struct TcSocketMesh {
    std::string mesh_1p;
    std::string mesh_1p_zoom;       // in place of mesh_1p while aiming
    std::string mesh_3p;
    std::string light_3p;           // no mesh: the prefab of a lamp, a laser or a flashing scope, for others to see
    std::string bone;               // bone of the gun it hangs on
    Mat4 at{};                      // relative to that bone, first person
    Mat4 at_3p{};
    bool skinned = false;           // no place of its own: follows the gun's bones (bipods, launchers)
    bool beam = false;              // light or laser beam, only there while switched on
    bool hides_aimed = false;       // gone while the sight's own model for aiming is there: what sits at the muzzle or the side
};

// How a gun is held in front of the eyes. Its animations are made for its own iron sights; the documents move it
// for every other sight, in shares (-1..1) of the game's "move the gun up/left/..." animations.
struct TcHoldOffsets {
    bool valid = false;
    Vec3 hip{};
    Vec3 aimed{};
    float aim_in_speed = 1.0f;      // of the animations
    float aim_out_speed = 1.0f;
    float deploy_speed = 1.0f;
    float stow_speed = 1.0f;
    float aimed_kick = 1.0f;        // share of the firing animation left while aiming
    float zoom_mesh_from = 1.0f;    // of the way into the aim: from here on mesh_1p_zoom is shown
};

constexpr size_t kTcWeaponBones = 25;  // skeleton "weaponske01"

// The meshes of one gun. A list is indexed by the attachment's enum value.
struct TcGunParts {
    std::string mesh_1p;
    std::string mesh_1p_zoom;
    std::string mesh_3p;
    std::string ant_package;        // "animations/antanimations/m16"
    uint32_t anim_id = 0u;          // what the animations of all soldiers call it (TcWeaponMoves::id), 0 = nothing
    std::vector<TcSocketMesh> always;
    std::array<std::vector<TcSocketMesh>, kOpticSlots> optic{};
    std::array<std::vector<TcSocketMesh>, kUnderbarrelSlots> slot2{};
    std::array<std::vector<TcSocketMesh>, kBarrelSlots> slot3{};
    std::vector<TcSocketMesh> with_m320;  // M320 or M26 carried under the barrel
    std::vector<TcSocketMesh> with_m26;
    TcHoldOffsets hold;
    std::array<TcHoldOffsets, kOpticSlots> hold_optic{};
    // The meshes are not modelled in one piece. Third person: matrix per weapon bone that puts its vertices in place
    // (right-handed); TcSocketMesh::at_3p is already the place on the finished gun.
    bool has_tp_bones = false;
    std::array<Mat4, kTcWeaponBones> tp_bones{};
    // Sound of a shot, as named by the game; "" where an attachment does not change it.
    std::string sound;
    std::array<std::string, kUnderbarrelSlots> sound_slot2{};
    std::array<std::string, kBarrelSlots> sound_slot3{};
};

// How one material of a mesh looks; same order as SubMesh::material_id.
struct TcMeshMaterial {
    std::string shader;             // last part of its name: "weaponpresetfp", "glass_base", "aimingdots" ...
    std::string diffuse;            // textures, "" = none
    std::string normal;
    std::string specular;
    bool has_color = false;
    Vec4 color{ 1.0f, 1.0f, 1.0f, 1.0f };
    float opacity = 1.0f;
    // What the shaders of the guns are given, with the values they have when nobody says otherwise
    Vec3 dark{ 1.0f, 1.0f, 1.0f };  // the diffuse texture is multiplied by it
    std::string camo;               // the pattern a gun comes with
    Vec3 camo_dark{ 1.0f, 1.0f, 1.0f };
    Vec2 camo_tiles{ 4.0f, 4.0f }, scratch_tiles{ 6.0f, 6.0f }, normal_tiles{ 10.0f, 10.0f };
    float wear = 40.0f, wear_power = 5.0f;
    float smooth_worn = 0.55f;
    float smooth = -1.0f;           // -1 = not said, the shaders differ
    float smooth_masked = 0.3f;
    float grey = 0.0f;              // cartridges: how much of its colour the picture loses
};

struct TcCarriedItem {
    bool from_game = false;
    std::string ebx;                // "weapons/m16a4/m16a4"
    TcWeaponBallisticSpec spec{};
    TcGunOptions options{};
    TcGunParts parts{};
};

struct TcArsenalData {
    bool from_game = false;
    std::array<TcCarriedItem, kTcPrimaryCount> guns{};
    std::array<TcCarriedItem, kTcSidearmCount> sidearms{};
    // Gadgets by KitGadgetId, [0] US and [1] RU (they differ for the launchers only).
    std::array<std::array<TcCarriedItem, static_cast<size_t>(KitGadgetId::Count)>, 2> gadgets{};
    std::array<std::array<sim::TcGadgetSpec, static_cast<size_t>(KitGadgetId::Count)>, 2> gadget_specs{}; // likewise; [None] = M67 grenade
    std::array<sim::TcGadgetSpec, kCrossbowBolts> bolts{}; // what the crossbow shoots, by CrossbowBolt
    TcCarriedItem acb90{};         // the second knife; the first one is among the gadgets
    std::map<std::string, std::vector<TcMeshMaterial>> materials; // of every mesh named above, by mesh set; InCamo() of it for a painted gun
    std::map<std::string, std::vector<Mat4>> part_places; // meshes of things that stand somewhere: where each of their parts goes
    std::map<std::string, std::string> belt_of;           // the mesh of the belts such a thing runs on: its places are those of the belts

    std::map<std::string, uint32_t> faces;                // meshes of heads, or of caps with a face: which TcFaceLibrary moves them
    float face_range_m = 10.0f;                           // from farther away faces stay still

    static std::string InCamo(const std::string& mesh, uint8_t camo) { return mesh + '#' + static_cast<char>('0' + camo); }
    // `camo` as in HeldItemKey. What a pattern does not change, an attachment for one, looks as always.
    const std::vector<TcMeshMaterial>* MaterialsOf(const std::string& mesh, uint8_t camo = 0u) const {
        auto it = camo != 0u ? materials.find(InCamo(mesh, camo)) : materials.end();
        if (it == materials.end()) it = materials.find(mesh);
        return it == materials.end() ? nullptr : &it->second;
    }
    // Of somebody who wears these two, 0 = none
    uint32_t FaceOf(const std::string& head, const std::string& cap) const {
        for (const std::string* m : { &head, &cap }) if (const auto it = faces.find(*m); it != faces.end()) return it->second;
        return 0u;
    }
    const std::vector<Mat4>* PartPlacesOf(const std::string& mesh) const {
        const auto it = part_places.find(mesh);
        return it == part_places.end() ? nullptr : &it->second;
    }
};

// Mesh of a gadget lying in the world or in flight, "" if it has none.
std::string TcPlacedMesh(KitGadgetId id, uint8_t team);

const TcArsenalData& TcArsenal(const std::string& explicit_tc_root = "");
void PublishTcArsenal(const std::string& explicit_tc_root = "");

// Shorthands into TcArsenal().
const TcCarriedItem& TcGun(PrimaryWeaponId id);
const TcCarriedItem& TcSidearmItem(SidearmId id, uint8_t team);
const TcCarriedItem& TcGadgetItem(KitGadgetId id, uint8_t team);
const TcCarriedItem& TcKnifeItem(uint8_t knife); // TcKnife
const TcWeaponBallisticSpec& GetTcSidearmBallisticSpec(SidearmId id, uint8_t team);

// What an unlock ("u_m416_silencer") is, whatever the slot. Exposed for the tests.
enum class TcPartKind : uint8_t {
    Unknown = 0, Nothing, IronSights, Suppressor, FlashSuppressor, HeavyBarrel, Laser, Light, Foregrip, Bipod,
    StraightPull, ExtendedMag, Buckshot, Flechette, Frag, Slug, M320, M26, Camo,
    Optic // OpticAttachment in TcPart::optic
};
struct TcPart {
    TcPartKind kind = TcPartKind::Unknown;
    OpticAttachment optic = OpticAttachment::IronSights;
};
TcPart ClassifyTcUnlock(std::string_view unlock_name);

} // namespace turncoat::assets

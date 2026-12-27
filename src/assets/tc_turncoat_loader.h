#pragma once

#include "../core/engine_interfaces.h"
#include "../core/game_state.h"
#include "../core/types.h"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace turncoat::assets {

// ============================================================================
// Turncoat asset loader interface (stubs in turncoat_asset_stubs.cpp).
// Proprietary archive readers and decryption routines are intentionally
// excluded from this repository. New content loads via open formats under assets/.
// ============================================================================
struct TcAudioPack {
    std::unordered_map<std::string, WavSoundData> clips;
    std::string tc_root;
    uint32_t from_cache_count = 0;
    uint32_t from_cas_count = 0;

    bool empty() const { return clips.empty(); }
};

struct TcWeaponMeshEntry {
    LoadedMesh mesh;
    TextureData diffuse_tex;
    TextureData spec_tex;       // Sprint 59: Real Turncoat *_s (R=Specular/EdgeWear, G=Cavity, B=Gloss)
    TextureData normal_tex;     // M1B F06: Real Turncoat *_n (BC5 0x11 or BC1 0x12)
    std::string mesh_name;
    std::string tex_name;
    std::string spec_tex_name;
    std::string normal_tex_name;
    bool valid() const { return mesh.valid() && diffuse_tex.valid(); }
};

struct TcWeaponMeshPack {
    // 1P hand weapons (per KitId: Assault=M4A1, Support=M249, AT=G36C, Sniper=M40A5, Medic=M416)
    std::array<TcWeaponMeshEntry, static_cast<size_t>(KitId::Count)> fp_weapons{};
    // 3P US hand weapons (Assault=M4A1, Support=M249, AT=G36C, Sniper=M40A5, Medic=M416)
    std::array<TcWeaponMeshEntry, static_cast<size_t>(KitId::Count)> tp_weapons_t1{};
    // 3P OPFOR hand weapons (Assault=AK-74M, Support=PKP Pecheneg, AT=AKS-74u, Sniper=SV-98, Medic=AK-74M)
    std::array<TcWeaponMeshEntry, static_cast<size_t>(KitId::Count)> tp_weapons_t2{};
    // Mounted heavy weapon: TC .50 cal M2 Browning HMG (for Jeeps/HMMWVs, Patrol Boats, Black Hawk doors)
    TcWeaponMeshEntry mounted_hmg{};
    // Sprint 58+59: Real TC 1P Weapon Optics mounted flush on Picatinny rails at true 1:1 scale!
    TcWeaponMeshEntry optic_eotech{};      // EOTech 552 Holographic (Assault M4A1)
    TcWeaponMeshEntry optic_m145{};        // M145 Elcan 3.4x LMG Optic (Support M249 SAW)
    TcWeaponMeshEntry optic_acog{};        // Trijicon ACOG 4x TA31 (Medic M416)
    TcWeaponMeshEntry optic_rx01{};        // RX01 Reflex Red Dot
    TcWeaponMeshEntry optic_kobra{};       // Kobra Open Reflex
    TcWeaponMeshEntry optic_rifle_scope{}; // 8x Rifle Scope (Sniper M40A5)

    // Sprint 64+: Real TC Sidearm (M9), Barrel/Rail Attachments & Class Gadgets (1P + _d/_s textures!)
    TcWeaponMeshEntry fp_sidearm_m9{};          // weapons/m9/m9_1p_mesh + m9_d + m9_s
    TcWeaponMeshEntry tp_sidearm_m9{};          // weapons/m9/m9_3p_mesh + m9_d + m9_s
    TcWeaponMeshEntry attach_suppressor{};      // weapons/accessories/silencer/rifle_silencer_1p_mesh
    TcWeaponMeshEntry attach_flash_suppressor{};// weapons/accessories/flashsuppressor/flashsuppressor_1p_mesh
    TcWeaponMeshEntry attach_foregrip{};        // weapons/accessories/foregrip/foregrip_1p_mesh
    TcWeaponMeshEntry attach_flashlight{};      // weapons/accessories/flashlight/tactical_light_1p_mesh
    TcWeaponMeshEntry attach_laser{};           // weapons/accessories/targetpointer/target_pointer_1p_mesh
    TcWeaponMeshEntry attach_bipod{};           // weapons/accessories/bipod/bipod_1p_mesh
    TcWeaponMeshEntry gadget_m320{};            // weapons/gadgets/m320/m320_1p_mesh
    TcWeaponMeshEntry gadget_m320_underslung{}; // weapons/gadgets/m320/m320_underslung_1p_mesh
    TcWeaponMeshEntry gadget_c4{};              // weapons/gadgets/c4/c4_1p_mesh
    TcWeaponMeshEntry gadget_medkit{};          // weapons/gadgets/medicbag/medicbag_1p_mesh
    TcWeaponMeshEntry gadget_ammobox{};         // weapons/gadgets/ammobag/ammobag_1p_mesh
    TcWeaponMeshEntry gadget_repair_tool{};     // weapons/gadgets/repairtool/repairtool_1p_mesh
    TcWeaponMeshEntry gadget_defib{};           // weapons/gadgets/defibrillator/defibrillator_1p_mesh
    TcWeaponMeshEntry gadget_claymore{};        // weapons/gadgets/claymore/claymore_1p_mesh
    TcWeaponMeshEntry gadget_at_mine{};         // weapons/gadgets/m15/m15_1p_mesh
    TcWeaponMeshEntry gadget_tugs{};            // weapons/gadgets/t-ugs/t-ugs_1p_mesh
    TcWeaponMeshEntry gadget_repair_tool_ant{}; // M4 F10: raw unrotated repairtool_1p_mesh for ANT skinning
    TcWeaponMeshEntry grenade_m67_1p{};         // M4 F10: weapons/m67/m67_1p_mesh (1P M67 & SmokeGrenade fallback)
    // Wave A R5: Separated Engineer AT launchers, Combat Knife & SOFLAM PDA
    TcWeaponMeshEntry gadget_smaw_1p{};         // weapons/smaw/smaw_1p_mesh
    TcWeaponMeshEntry gadget_smaw_3p{};         // weapons/smaw/smaw_3p_mesh
    TcWeaponMeshEntry gadget_rpg7_3p{};         // weapons/rpg7/rpg7_3p_mesh
    TcWeaponMeshEntry gadget_knife_1p{};        // weapons/knife/knife_1p_mesh
    TcWeaponMeshEntry gadget_knife_3p{};        // weapons/knife/knife_3p_mesh
    TcWeaponMeshEntry gadget_soflam{};          // weapons/gadgets/soflam/soflam_pda_1p_mesh

    TextureData shared_detail_normal_tex{};      // weapons/textures/weaponsdetail_n
    std::string shared_detail_normal_tex_name;

    // R1.1 + R5: B2K (xp1_*), Close Quarters (xp2_*) & Engineer Carbine/PDW 1P/3P weapons
    std::unordered_map<std::string, TcWeaponMeshEntry> extra_weapons;

    std::string tc_root;
    uint32_t from_cache_count = 0;
    uint32_t from_cas_count = 0;

    bool empty() const {
        for (const auto& w : fp_weapons) if (w.valid()) return false;
        for (const auto& w : tp_weapons_t1) if (w.valid()) return false;
        for (const auto& w : tp_weapons_t2) if (w.valid()) return false;
        if (mounted_hmg.valid() || fp_sidearm_m9.valid() || tp_sidearm_m9.valid() ||
            gadget_smaw_1p.valid() || gadget_knife_1p.valid()) return false;
        for (const auto& kv : extra_weapons) if (kv.second.valid()) return false;
        return true;
    }
};

// Sets the player's own Turncoat install root (--tc-root / turncoat.ini [Paths] tc_root).
// Call once at startup, before any level load. Empty string clears the override.
void SetTurncoatRootOverride(const std::string& tc_root);

// Controls whether DetectTurncoatRoot() falls back to env/registry/default paths when
// SetTurncoatRootOverride() is empty or points to a missing directory (default: true).
void SetTurncoatAllowAutoDetect(bool allow);

// Locates the local Turncoat install root (empty string if not installed): SetTurncoatRootOverride(), else
// the search of game_folders.h.
std::string DetectTurncoatRoot();

// In all loaders below, an empty cache_dir means the per-user cache
// (%LOCALAPPDATA%\Turncoat\cache\<pack>), and an empty explicit_tc_root means DetectTurncoatRoot().

// Loads all curated TC Turncoat audio upgrades:
//   - Multi-variation hitbox/caliber player-hit impacts (bullet, body, head/helmet, sniper, blast, vehicle hull/armor)
//   - Hand weapons (M4A1/M16, M249, M40A5 sniper, RPG-7, reloads, grenades)
//   - Mounted & vehicle weapons (M2HB .50 cal, AH-6/M134 minigun, 30mm Bushmaster, 120mm Abrams, A-10 GAU-8, rockets/SAM)
//   - TC UI hit/kill/headshot confirmation chimes + surface footsteps, prone, crawl, vault, explosions, collapses
// Always safe: returns false cleanly if TC is not installed or unreadable (a warm cache alone is not enough).
bool LoadTurncoatAudioPack(
    TcAudioPack& out_pack,
    const std::string& cache_dir = "",
    const std::string& explicit_tc_root = "");

// Loads real Turncoat 1P/3P hand weapon MeshSets + mounted M2 Browning HMG + 2048x2048 BC1 textures.
// Always safe: returns false cleanly if TC is not installed or unreadable.
bool LoadTurncoatWeaponPack(
    TcWeaponMeshPack& out_pack,
    const std::string& cache_dir = "",
    const std::string& explicit_tc_root = "");

struct TcSoldierPartEntry {
    LoadedMesh mesh;
    TextureData diffuse_tex;
    TextureData normal_tex;     // M1B F06: Real Turncoat *_n (BC5 0x11 / BC1 0x12)
    TextureData spec_tex;       // M1B F06: Real Turncoat *_s
    TextureData mask_tex;       // M3 F6: Real Turncoat *_m* BC3 camo mask (Mask.a = primary camo mask)
    std::string mesh_name;
    std::string tex_name;
    std::string normal_tex_name;
    std::string spec_tex_name;
    std::string mask_tex_name;
    // M3 F6: Per-submesh bound textures from MVDB ([0]=Diffuse, [1]=Normal, [2]=Specular, [3]=Mask)
    std::unordered_map<std::string, TextureData> extra_textures;
    std::vector<std::array<std::string, 4>> submesh_tex_names;
    std::vector<float> submesh_camo_tile_factors;
    uint8_t part_role = 0; // 0=upperbody, 1=lowerbody, 2=head, 3=helmet
    bool valid() const { return mesh.valid() && diffuse_tex.valid(); }
};

struct TcSoldierPack {
    // Modular Turncoat characters snapped to veniceantske01 (213 bones, RH Y-up, facing +Z):
    //   [0]=UpperBody, [1]=LowerBody, [2]=Head, [3]=Helmet/Headgear
    std::array<TcSoldierPartEntry, 4> us_parts{};
    std::array<TcSoldierPartEntry, 4> ru_parts{};

    // M3 F6: Full 4-class US & RU MP outfits (0=Assault, 1=Engineer, 2=Support, 3=Recon)
    std::array<std::array<TcSoldierPartEntry, 4>, 4> us_class_parts{};
    std::array<std::array<TcSoldierPartEntry, 4>, 4> ru_class_parts{};
    std::array<std::array<TcSoldierPartEntry, 4>, 4> us_class_outfits{};
    std::array<std::array<TcSoldierPartEntry, 4>, 4> ru_class_outfits{};
    // US Support camo lowerbody swap (us_lowerbody04_mesh for the 17 non-default camos)
    TcSoldierPartEntry us_support_lower_camo{};
    // Extra authentic MP heads/headgear/uppers for cross-variant soldier diversity
    std::vector<TcSoldierPartEntry> extra_heads;
    std::vector<TcSoldierPartEntry> extra_headgear;
    std::vector<TcSoldierPartEntry> extra_uppers;
    // M3 F6: 18 authentic Base+XP1+XP2 TC camos per faction ([team_idx][SoldierCamoId], 0=AutoDefault->Desert)
    std::array<std::array<TextureData, 19>, 2> camo_textures{};
    std::array<std::array<std::string, 19>, 2> camo_texture_names{};
    // M4 F8: 1P Gloved Arms (US bareglove03 & RU rus_mesh -> venice1pske01)
    TcSoldierPartEntry fp_arms_us{};
    TcSoldierPartEntry fp_arms_ru{};
    uint32_t mvdb_resolved_materials = 0;
    uint32_t camo_variation_count = 0;

    std::string tc_root;
    uint32_t from_cache_count = 0;
    uint32_t from_cas_count = 0;

    bool has_us() const { return us_parts[0].valid() && us_parts[1].valid(); }
    bool has_ru() const { return ru_parts[0].valid() && ru_parts[1].valid(); }
    bool empty() const { return !has_us() && !has_ru(); }
    const std::array<TcSoldierPartEntry, 4>& class_parts(uint8_t team, TcSoldierClass cls) const {
        const size_t c = std::min<size_t>(static_cast<size_t>(cls), 3u);
        return (team == 2) ? ru_class_parts[c] : us_class_parts[c];
    }
};

// Loads real Turncoat modular US Marine & RU Spetsnaz 3P characters + 2048x2048 BC1 textures.
// Always safe: returns false cleanly if TC is not installed or unreadable.
bool LoadTurncoatSoldierPack(
    TcSoldierPack& out_pack,
    const std::string& cache_dir = "",
    const std::string& explicit_tc_root = "");

// M1B F05 & F07: Multi-Material Turncoat Asset Entry, Vehicles (15) & Foliage/Props (7 + 11)
struct TcMultiMeshEntry {
    LoadedMesh mesh;
    std::unordered_map<std::string, TextureData> textures; // keyed by canonical FB2 resource name
    // Parallel to mesh.submeshes: [0]=diffuse, [1]=normal, [2]=spec/rgb (empty if unbound)
    std::vector<std::array<std::string, 3>> submesh_tex_names;
    std::string mesh_name;
    bool valid() const { return mesh.valid() && !textures.empty(); }
};

// Sprint 63+64: Real Turncoat (MP_007/MP_001/MP_012/MP_017) Destructible Architecture & Micro-Destructible Cover Props
struct TcArchPack {
    // Sprint 63 core entries (kept 100% backwards-compatible)
    TcWeaponMeshEntry house_intact{}; // architecture/me_house01/me_house01_large_destruction_mesh + plaster_01_d
    TcWeaponMeshEntry house_ruin{};   // architecture/me_house01/me_house01_large_destruction_ruin_mesh + concretebrokenside_d
    TcWeaponMeshEntry prop_sandbag{}; // objects/sandbags/sandbags_wall_straight_mesh + sandbags_d
    TcWeaponMeshEntry prop_barrier{}; // props/militaryprops/concretebarrier_01/concretebarrier_01_mesh + concretebarrier_01_desert_d
    TcWeaponMeshEntry prop_hesco{};   // objects/hescomil08_01/hescomil08_01_mesh + hesco_01_d
    TextureData concrete_tex{};        // architecture/texturesshared/concretesmooth01_d (for Bay 2/3 interior slabs)

    // Sprint 64+: Additional real TC destructible buildings & ruin pairs (grounded min_y = 0.0f)
    TcWeaponMeshEntry house_medium_intact{};   // architecture/me_house01/me_house01_medium_destruction_mesh + plaster_01_d / plaster_01_n
    TcWeaponMeshEntry house_medium_ruin{};     // architecture/me_house01/me_house01_medium_destruction_ruin_mesh + concretebrokenside_d / _n
    TcWeaponMeshEntry house_garage_intact{};   // architecture/me_house01/me_house01_garage_destruction_mesh + concretewall01_d / _n
    TcWeaponMeshEntry office_intact{};         // architecture/officebuilding_02/officebuilding_02_destruction_mesh + officebuilding_02_d / concretesmooth01_n
    TcWeaponMeshEntry office_ruin{};           // architecture/officebuilding_02/officebuilding_02_destruction_ruin_mesh + concretebrokenside_d / _n
    TcWeaponMeshEntry service_bldg_intact{};   // architecture/ind_servicebuilding_01/ind_servicebuilding_01_destruction_mesh + ind_servicebuilding_01_d / _n2
    TcWeaponMeshEntry service_bldg_02_intact{};// architecture/ind_servicebuilding_02/ind_servicebuilding_02_destruction_mesh + ind_servicebuilding_01_d / _n2
    TcWeaponMeshEntry office_annex_intact{};   // architecture/officeannex_01/officeannex_01_destruction_mesh + officeannex_01_d / concretesmooth01_n
    TcWeaponMeshEntry office_annex_ruin{};     // architecture/officeannex_01/officeannex_01_destruction_ruin_mesh + concretebrokenside_d / _n

    // Sprint 64+: Additional micro-destructible cover props (grounded min_y = 0.0f)
    TcWeaponMeshEntry prop_concrete_wall{};      // objects/concretewall_01/concretewall_01_destructable_mesh + concretewall_01_d / _n
    TcWeaponMeshEntry prop_concrete_wall_ruin{}; // objects/concretewall_01/concretewall_01ruin01_mesh + concretewall_01_d / _n
    TcWeaponMeshEntry prop_jersey_barrier{};     // props/highwayprops/jerseybarrier_02/jerseybarrier_mesh + jerseybarrier_02_d
    TcWeaponMeshEntry prop_wood_crate{};         // objects/crate_01/crate_01_mesh + crate_01_d
    TcWeaponMeshEntry prop_oil_drum{};           // props/streetprops/oildrumbarrel_01/oildrumbarrel_01_mesh + oildrumbarrel_01_d / _n

    // Shared crisp TC wall diffuse & BC1 normal maps (populated from loaded entries)
    TextureData plaster_normal_tex{};       // architecture/texturesshared/plaster_01_n
    TextureData concrete_normal_tex{};      // architecture/texturesshared/concretesmooth01_n
    TextureData concrete_wall_tex{};        // architecture/texturesshared/concretewall01_d
    TextureData concrete_wall_normal_tex{}; // architecture/texturesshared/concretewall01_n
    TextureData ruin_normal_tex{};          // architecture/texturesshared/concretebrokenside_n

    // R1.1 + M5a F12: Expanded ME/B2K (XP1), Close Quarters (XP2) & 7 MP Skinned Collapse Building Meshes + Static Fallbacks
    std::unordered_map<std::string, TcMultiMeshEntry> extra_arch;

    const TcMultiMeshEntry* find_extra(const char* key) const {
        if (!key) return nullptr;
        auto it = extra_arch.find(key);
        return (it != extra_arch.end() && it->second.valid()) ? &it->second : nullptr;
    }

    std::string tc_root;
    uint32_t from_cache_count = 0;
    uint32_t from_cas_count = 0;

    bool has_house() const {
        return house_intact.valid() || house_medium_intact.valid() ||
               house_garage_intact.valid() || office_intact.valid() ||
               service_bldg_intact.valid() || office_annex_intact.valid();
    }
    bool has_props() const {
        return prop_sandbag.valid() || prop_barrier.valid() || prop_hesco.valid() ||
               prop_concrete_wall.valid() || prop_jersey_barrier.valid() ||
               prop_wood_crate.valid() || prop_oil_drum.valid();
    }
    bool has_collapse_meshes() const {
        return find_extra("collapse_mehouse01large") != nullptr ||
               find_extra("collapse_mehouse01medium") != nullptr ||
               find_extra("collapse_officebuilding02") != nullptr ||
               find_extra("collapse_officeannex01") != nullptr;
    }
    bool empty() const { return !has_house() && !has_props() && extra_arch.empty(); }
};

// Loads real TC MP_007 destructible 2-story house, ruin swap mesh, and sandbag/barrier/HESCO cover props.
// Always safe: returns false cleanly if TC is not installed or unreadable.
bool LoadTurncoatArchPack(
    TcArchPack& out_pack,
    const std::string& cache_dir = "",
    const std::string& explicit_tc_root = "");

struct TcHardpointSpec {
    Vec3 local_pos{};
    Vec3 local_rot_deg{};
    std::string missile_key; // matches key in TcVehiclePack::missiles
    uint8_t weapon_slot = 0u;
    uint8_t pylon_index = 0u;
};

struct TcVehicleEntry {
    std::string doc;                  // the vehicle's document in TC
    TcMultiMeshEntry body;           // Hull (+ tracks attached for M1A2/T-90/BMP-2; or full chassis)
    LoadedMesh        turret_mesh;    // Turret / CROWS (pivot at local 0,0,0)
    std::vector<std::array<std::string, 3>> turret_submesh_tex_names;
    LoadedMesh        barrel_mesh;    // Separated main cannon barrel (pivot at local 0,0,0 rel to barrel_offset)
    std::vector<std::array<std::string, 3>> barrel_submesh_tex_names;
    LoadedMesh        main_rotor_mesh;// Main rotor blades + blurred disc (pivot at local 0,0,0)
    std::vector<std::array<std::string, 3>> main_rotor_submesh_tex_names;
    LoadedMesh        tail_rotor_mesh;// Tail rotor blades + blurred disc (pivot at local 0,0,0)
    std::vector<std::array<std::string, 3>> tail_rotor_submesh_tex_names;
    TcMultiMeshEntry cockpit;        // 1P cockpit/interior mesh (jets & helis, plus HMMWV interior)
    TcMultiMeshEntry interior;       // F-R3d: Cleaned 3P-attachable interior (exterior hull & ordnance stripped, aligned to ground_offset_y)
    std::vector<TcHardpointSpec> hardpoints; // F-R4: Pylon/bay hardpoints (body-local coords aligned to ground_offset_y)
    Vec3  turret_offset{};
    Vec3  barrel_offset{};
    Vec3  main_rotor_offset{};
    Vec3  tail_rotor_offset{};
    Vec3  cockpit_cam_offset{};
    float ground_offset_y = 0.0f;
    float mesh_scale      = 1.0f;
    bool  is_boat         = false;
    TcVehicleBoneRoles bone_roles; // M5a F11: Bone roles, AnimTrack sequence key & occupant seats
    bool valid() const { return body.valid(); }
};

struct TcVehiclePack {
    TcVehicleEntry us_tank;        // M1A2 Abrams + m1a2_tracks_mesh
    TcVehicleEntry ru_tank;        // T-90 + t90_tracks_mesh
    TcVehicleEntry us_jeep;        // HMMWV (armored + interior + CROWS turret)
    TcVehicleEntry us_ifv;         // LAV-25
    TcVehicleEntry ru_ifv;         // BMP-2 + bmp2_track_mesh
    TcVehicleEntry us_attack_heli; // AH-1Z Viper + ah1z-cockpit_mesh
    TcVehicleEntry ru_attack_heli; // Mi-28 Havoc + mi28_cockpit_mesh
    TcVehicleEntry us_jet;         // F/A-18F + f18_cockpit_mesh
    TcVehicleEntry ru_jet;         // Su-35BM + su-35bm-e_cockpit1p_mesh
    TcVehicleEntry us_trans_heli;  // UH-1Y Venom + venominterior_mesh
    TcVehicleEntry ru_trans_heli;  // Ka-60 Kasatka + ka-60_kasatkainterior_mesh
    TcVehicleEntry rhib_boat;      // RHIB Boat
    // R1.1: Back to Karkand (XP1) vehicles
    TcVehicleEntry f35b;           // F-35B Lightning II
    TcVehicleEntry btr90;          // BTR-90 IFV
    TcVehicleEntry dpv;            // DPV / FAAV Fast Attack Vehicle
    // M5a F11 ("MOAR TC!!!"): 10 Additional Authentic TC Vehicles
    TcVehicleEntry a10_thunderbolt;// A-10 Thunderbolt II + a-10_thunderbolt_cockpit_mesh
    TcVehicleEntry su25tm;         // Su-25TM Frogfoot + su-25tm_cockpit_mesh
    TcVehicleEntry tunguska;       // 9K22 Tunguska-M + tunguska_track_mesh
    TcVehicleEntry lav_ad;         // LAV-AD Mobile AA
    TcVehicleEntry ah6_littlebird; // AH-6J Little Bird + ah6_littlebird_cockpit_mesh
    TcVehicleEntry z11w;           // Z-11W Scout Helicopter + z11w_cockpit_mesh
    TcVehicleEntry vodnik;         // GAZ-3937 Vodnik + gaz-3937_vodnikinterior_mesh
    TcVehicleEntry growler;        // Growler ITV + growleritv_interior_mesh
    TcVehicleEntry vdv_buggy;      // VDV Buggy
    TcVehicleEntry aav7a1;         // AAV-7A1 + aav-7a1_trackleft/right_mesh
    TcVehicleEntry tow, kornet;    // the launchers on tripods
    // F-R4: Standalone TC missile & ordnance meshes (centered at local {0,0,0}, +Z forward)
    std::unordered_map<std::string, TcMultiMeshEntry> missiles;
    std::string tc_root;
    uint32_t from_cache_count = 0;
    uint32_t from_cas_count   = 0;

    bool empty() const {
        return !us_tank.valid() && !ru_tank.valid() && !us_jeep.valid() &&
               !us_ifv.valid() && !ru_ifv.valid() &&
               !us_attack_heli.valid() && !ru_attack_heli.valid() &&
               !us_jet.valid() && !ru_jet.valid() &&
               !us_trans_heli.valid() && !ru_trans_heli.valid() && !rhib_boat.valid() &&
               !f35b.valid() && !btr90.valid() && !dpv.valid() &&
               !a10_thunderbolt.valid() && !su25tm.valid() && !tunguska.valid() &&
               !lav_ad.valid() && !ah6_littlebird.valid() && !z11w.valid() &&
               !vodnik.valid() && !growler.valid() && !vdv_buggy.valid() && !aav7a1.valid();
    }
};

struct TcFoliagePropPack {
    // 7 Foliage / Trees / Bushes
    TcMultiMeshEntry tree_palm;      // treepalm_l_01_mesh
    TcMultiMeshEntry bush_palm;      // palmbush_01_mesh
    TcMultiMeshEntry tree_aspen;     // treeaspen_l_01_mesh
    TcMultiMeshEntry tree_beech;     // treebeech_l_01_mesh
    TcMultiMeshEntry tree_linden;    // treelinden_l_01_mesh
    TcMultiMeshEntry bush_azalea;    // bushazalea_m_01_mesh
    TcMultiMeshEntry bush_desert;    // bushdesert_m_01_static_mesh
    // 11 Tactical / Military / Urban Props
    TcMultiMeshEntry prop_ammo_pallet;   // ammopallet_01_mesh
    TcMultiMeshEntry prop_command_post;  // commandpost_01_open_mesh
    TcMultiMeshEntry prop_supply_case;   // supplycase_01_mesh
    TcMultiMeshEntry prop_supply_pallet; // supplypallet_01_mesh
    TcMultiMeshEntry prop_guard_tower;   // guardtower_01_mesh
    TcMultiMeshEntry prop_razorwire;     // razorwire_01_mesh
    TcMultiMeshEntry prop_sand_barrel;   // crashguardsandbarrel_01_mesh
    TcMultiMeshEntry prop_dumpster;      // dumpster_02_mesh
    TcMultiMeshEntry prop_cable_drum;    // cabledrumfibre_01_mesh
    TcMultiMeshEntry prop_military_desk; // militarydesk_01_mesh
    TcMultiMeshEntry prop_firebox;       // firebox_01_mesh
    std::string tc_root;
    uint32_t from_cache_count = 0;
    uint32_t from_cas_count   = 0;

    bool empty() const {
        return !tree_palm.valid() && !bush_palm.valid() && !tree_aspen.valid() &&
               !tree_beech.valid() && !tree_linden.valid() && !bush_azalea.valid() &&
               !bush_desert.valid() && !prop_ammo_pallet.valid() && !prop_command_post.valid() &&
               !prop_supply_case.valid() && !prop_supply_pallet.valid() && !prop_guard_tower.valid() &&
               !prop_razorwire.valid() && !prop_sand_barrel.valid() && !prop_dumpster.valid() &&
               !prop_cable_drum.valid() && !prop_military_desk.valid() && !prop_firebox.valid();
    }
};

bool LoadTurncoatVehiclePack(
    TcVehiclePack& out_pack,
    const std::string& cache_dir = "",
    const std::string& explicit_tc_root = "");

bool LoadTurncoatFoliagePropPack(
    TcFoliagePropPack& out_pack,
    const std::string& cache_dir = "",
    const std::string& explicit_tc_root = "");

// Test/verification helpers: decode named Turncoat ITextures (0x5C4954A6) or SoundWaveAssets
// read-only from the local TC install without duplicating Turncoat parsing logic.
bool LoadTurncoatITextureForTest(
    const std::string& res_name,
    TextureData& out_tex,
    uint32_t* out_pix_fmt = nullptr,
    const std::string& explicit_tc_root = "");

bool LoadTurncoatITexturesForTest(
    const std::vector<std::string>& res_names,
    std::unordered_map<std::string, TextureData>& out_texs,
    std::unordered_map<std::string, uint32_t>* out_pix_fmts = nullptr,
    const std::string& explicit_tc_root = "");

bool ExtractTcSoundWaveForTest(
    const std::string& ebx_name,
    WavSoundData& out_wav,
    uint32_t stream_index = 0u,
    const std::string& explicit_tc_root = "");

std::vector<std::string> GetTcAudioPackExpectedKeys();

// ============================================================================
// M1a F1: Turncoat Binary EBX (0x0FB2D1CE) Structured Reflection Parser
// ============================================================================
struct Fb2EbxImport {
    std::array<uint8_t, 16> file_guid{};
    std::array<uint8_t, 16> instance_guid{};
};

struct Fb2EbxFieldDesc {
    uint32_t name_hash = 0;
    uint16_t type_flags = 0;
    uint16_t ref_type = 0;
    uint32_t offset = 0;
    uint32_t secondary_offset = 0;
    uint8_t type_code() const noexcept { return static_cast<uint8_t>((type_flags >> 4) & 0x1Fu); }
};

struct Fb2EbxTypeDesc {
    uint32_t name_hash = 0;
    uint32_t field_start = 0;
    uint8_t  field_count = 0;
    uint8_t  alignment = 0;
    uint16_t type_flags = 0;
    uint16_t size = 0;
    uint16_t secondary_size = 0;
    uint8_t type_code() const noexcept { return static_cast<uint8_t>((type_flags >> 4) & 0x1Fu); }
};

struct Fb2EbxInstanceMeta {
    uint32_t type_desc_idx = 0;
    uint32_t payload_offset = 0; // Absolute byte offset inside raw (points after 16B instance_guid)
    uint32_t payload_size = 0;   // types[type_desc_idx].size
    std::array<uint8_t, 16> instance_guid{};
};

struct Fb2EbxArrayMeta {
    uint32_t data_offset = 0; // Relative to array_data_base
    uint32_t count = 0;
    uint32_t type_desc_idx = 0;
};

struct Fb2EbxObjectRef {
    bool is_null = true;
    bool is_external = false;
    uint32_t index = 0; // 1-based internal instance index when !is_external, else import index
    std::array<uint8_t, 16> ext_file_guid{};
    std::array<uint8_t, 16> ext_instance_guid{};
};

struct Fb2EbxFieldRef {
    uint32_t type_desc_idx = 0;
    uint32_t field_idx = 0;
    uint32_t abs_offset = 0;
    uint8_t  type_code = 0;
    uint16_t ref_type = 0;
};

struct Fb2EbxArrayView {
    uint32_t count = 0;
    uint8_t  elem_type_code = 0;
    uint16_t elem_ref_type = 0;
    uint32_t elem_abs_offset = 0;
    uint32_t elem_stride = 0;
};

struct Fb2EbxDocument {
    std::vector<uint8_t> raw;
    std::array<uint8_t, 16> file_guid{};
    std::array<uint8_t, 16> primary_instance_guid{};
    uint32_t strings_offset = 0;
    uint32_t string_table_size = 0;
    uint32_t payload_length = 0;
    uint32_t array_data_base = 0;

    std::vector<Fb2EbxImport> imports;
    std::unordered_map<uint32_t, std::string> type_names_by_hash;
    std::vector<Fb2EbxFieldDesc> fields;
    std::vector<Fb2EbxTypeDesc> types;
    std::vector<Fb2EbxInstanceMeta> instances;
    std::vector<Fb2EbxArrayMeta> arrays;

    bool valid() const noexcept {
        return !raw.empty() && !types.empty() && !instances.empty();
    }

    const char* HashName(uint32_t hash) const;
    const char* TypeName(uint32_t type_desc_idx) const;
    const char* FieldName(uint32_t field_idx) const;
    int32_t FindInstanceByType(const char* type_name) const;
    bool FindField(uint32_t type_desc_idx, uint32_t base_abs_offset, const char* field_name, Fb2EbxFieldRef& out) const;

    bool ReadStringAt(uint32_t abs_off, std::string& out) const;
    bool ReadBoolAt(uint32_t abs_off, bool& out) const;
    bool ReadInt32At(uint32_t abs_off, int32_t& out) const;
    bool ReadUInt32At(uint32_t abs_off, uint32_t& out) const;
    bool ReadFloatAt(uint32_t abs_off, float& out) const;
    bool ReadGuidAt(uint32_t abs_off, std::array<uint8_t, 16>& out) const;
    bool ReadSha1At(uint32_t abs_off, std::array<uint8_t, 20>& out) const;
    bool ReadResourceRefAt(uint32_t abs_off, uint64_t& out) const;
    bool ReadObjectRefAt(uint32_t abs_off, Fb2EbxObjectRef& out) const;
    bool ReadVec3At(uint32_t type_desc_idx, uint32_t abs_off, Vec3& out) const;
    bool ReadLinearTransformAt(uint32_t type_desc_idx, uint32_t abs_off, Mat4& out) const;
    bool ReadArrayAt(uint32_t abs_off, Fb2EbxArrayView& out) const;

    bool ReadFieldString(uint32_t type_desc_idx, uint32_t base_abs_offset, const char* field_name, std::string& out) const;
    bool ReadFieldBool(uint32_t type_desc_idx, uint32_t base_abs_offset, const char* field_name, bool& out) const;
    bool ReadFieldInt32(uint32_t type_desc_idx, uint32_t base_abs_offset, const char* field_name, int32_t& out) const;
    bool ReadFieldUInt32(uint32_t type_desc_idx, uint32_t base_abs_offset, const char* field_name, uint32_t& out) const;
    bool ReadFieldFloat(uint32_t type_desc_idx, uint32_t base_abs_offset, const char* field_name, float& out) const;
    bool ReadFieldGuid(uint32_t type_desc_idx, uint32_t base_abs_offset, const char* field_name, std::array<uint8_t, 16>& out) const;
    bool ReadFieldObjectRef(uint32_t type_desc_idx, uint32_t base_abs_offset, const char* field_name, Fb2EbxObjectRef& out) const;
    bool ReadFieldResourceRef(uint32_t type_desc_idx, uint32_t base_abs_offset, const char* field_name, uint64_t& out) const;
    bool ReadFieldVec3(uint32_t type_desc_idx, uint32_t base_abs_offset, const char* field_name, Vec3& out) const;
    bool ReadFieldLinearTransform(uint32_t type_desc_idx, uint32_t base_abs_offset, const char* field_name, Mat4& out) const;
    bool ReadFieldArray(uint32_t type_desc_idx, uint32_t base_abs_offset, const char* field_name, Fb2EbxArrayView& out) const;
};

uint32_t Fb2Djb2XorHash(const char* s);
bool ParseFb2Ebx(std::vector<uint8_t> raw_bytes, Fb2EbxDocument& out_doc);
bool ParseFb2Ebx(const uint8_t* data, size_t size, Fb2EbxDocument& out_doc);

bool LoadTcEbxRaw(
    const std::string& ebx_name,
    std::vector<uint8_t>& out_raw,
    bool include_xp1 = true,
    bool include_xp2 = true,
    const std::string& explicit_tc_root = "");

bool LoadTcEbxDocument(
    const std::string& ebx_name,
    Fb2EbxDocument& out_doc,
    bool include_xp1 = true,
    bool include_xp2 = true,
    const std::string& explicit_tc_root = "");

bool LoadTcChunkByGuid(
    const std::array<uint8_t, 16>& chunk_guid,
    std::vector<uint8_t>& out_bytes,
    bool include_xp1 = true,
    bool include_xp2 = true,
    const std::string& explicit_tc_root = "");

bool LoadTcMeshSetForTest(
    const std::string& mesh_res_name,
    LoadedMesh& out_mesh,
    bool mirror_x_rh_to_lh = false,
    bool apply_bone_bind_pose = false,
    bool include_xp1 = true,
    bool include_xp2 = true,
    const std::string& explicit_tc_root = "");

// ============================================================================
// M1b: Generic Turncoat Resource (0x51A3C853, 0xD070EED1, etc.) & EBX Helpers
// ============================================================================
struct TcResEntryInfo {
    std::string name;
    uint32_t res_type = 0u;
    uint64_t res_rid = 0u;
    std::array<uint8_t, 16> res_meta{};
    uint32_t byte_size = 0u;
};

std::vector<TcResEntryInfo> EnumerateTcResByType(
    const std::string& explicit_tc_root,
    uint32_t res_type,
    bool include_xp1 = true,
    bool include_xp2 = true,
    bool include_sp_coop = false);

bool LoadTcResPayload(
    const std::string& explicit_tc_root,
    uint32_t res_type,
    const std::string& res_name,
    std::vector<uint8_t>& out_payload,
    bool include_xp1 = true,
    bool include_xp2 = true,
    bool include_sp_coop = true);

std::unordered_map<std::string, std::vector<uint8_t>> LoadTcResPayloads(
    const std::string& explicit_tc_root,
    uint32_t res_type,
    const std::vector<std::string>& res_names_filter = {},
    bool include_xp1 = true,
    bool include_xp2 = true,
    bool include_sp_coop = false);

std::vector<std::string> EnumerateTcEbxNames(
    const std::string& explicit_tc_root,
    const std::string& prefix = "",
    bool include_xp1 = true,
    bool include_xp2 = true,
    bool include_sp_coop = false);

// ============================================================================
// M5b: Authentic TC EBX Weapon & Vehicle Ballistics Extraction + Fallbacks
// ============================================================================

bool ExtractTcWeaponBallisticSpecFromEbx(
    const std::string& weapon_ebx_name,
    TcWeaponBallisticSpec& out_spec,
    const std::string& explicit_tc_root = "");

bool ExtractTcVehicleWeaponSpecFromEbx(
    const std::string& firing_ebx_name,
    TcVehicleWeaponRole role,
    TcVehicleWeaponSpec& out_spec,
    const std::string& explicit_tc_root = "");

TcWeaponBallisticSpec GetTcFallbackWeaponSpec(PrimaryWeaponId wid);
TcWeaponBallisticSpec GetTcFallbackKitDefaultSpec(KitId kit, uint8_t team = 1u);
TcWeaponBallisticSpec GetTcFallbackSidearmSpec();
TcVehicleWeaponSpec GetTcFallbackVehicleWeaponSpec(TcVehicleWeaponRole role);

const TcWeaponBallisticSpec& GetTcWeaponBallisticSpec(
    PrimaryWeaponId wid,
    const std::string& explicit_tc_root = "");

const TcWeaponBallisticSpec& GetTcWeaponBallisticSpecByEbx(
    const std::string& weapon_ebx_name,
    const std::string& explicit_tc_root = "");

const TcWeaponBallisticSpec& GetTcKitDefaultBallisticSpec(
    KitId kit,
    uint8_t team = 1u,
    const std::string& explicit_tc_root = "");

const TcWeaponBallisticSpec& GetTcSidearmBallisticSpec(
    const std::string& explicit_tc_root = "");

const TcVehicleWeaponSpec& GetTcVehicleWeaponSpec(
    TcVehicleWeaponRole role,
    const std::string& explicit_tc_root = "");

// Counts up whenever the player's TC folder may have changed (settings, tests).
uint64_t TcRootGeneration();
// The TC folder every loader reads from, "" when there is none.
std::string ResolveTcRoot(const std::string& explicit_tc_root = "");

// Reads TC's weapon documents for other loaders (tc_arsenal_loader.cpp). The index of documents is
// shared with the functions above and stays locked while the object lives: keep it short and on the stack.
class TcWeaponDocs {
public:
    using DocPtr = std::shared_ptr<const Fb2EbxDocument>;
    explicit TcWeaponDocs(const std::string& explicit_tc_root = "");
    ~TcWeaponDocs();
    TcWeaponDocs(const TcWeaponDocs&) = delete;
    TcWeaponDocs& operator=(const TcWeaponDocs&) = delete;

    bool ok() const;
    DocPtr Load(const std::string& name);
    // Follows a reference inside or out of a document; out_name = name of the document it leads to.
    bool Follow(const DocPtr& from, const Fb2EbxObjectRef& ref, DocPtr& out_doc, uint32_t& out_inst,
                std::string* out_name = nullptr);
    std::string NameOf(const Fb2EbxObjectRef& ref) const;       // of another document, "" if unknown
    std::string FindByEnding(const std::string& ending) const;  // first name ending in "/<ending>"
    bool Exists(const std::string& name) const;
    std::vector<std::string> NamesUnder(const std::string& folder) const; // sorted
    // Only references into weapons/ and vehicles/ can be followed at first. This adds documents by name.
    void AlsoIndex(const std::function<bool(const std::string&)>& wanted);
    void DropDocuments(); // forget what has been parsed (the index stays)

private:
    struct Impl;
    std::unique_ptr<Impl> p_;
};

// ============================================================================
// Wave B (M2B): Native TC Level Loader (MP_Subway Operation Metro)
// ============================================================================
bool LoadTurncoatLevel(
    const LoadLevelOptions& opts,
    LoadedLevel& out_level,
    std::string* out_error = nullptr);

// ============================================================================
// Wave B.2 (R1.4): Authentic TC ITexture UI Asset Atlas & Extraction Report
// ============================================================================
struct TcUiSpriteAtlasRect {
    float u0 = 0.0f, v0 = 0.0f, u1 = 0.0f, v1 = 0.0f;
    uint32_t width = 0u, height = 0u;
    std::string res_name;
    uint32_t pix_fmt = 0u;
    std::string source_sb;
    bool loaded = false;
};

struct TcUiAssetPack {
    TextureData atlas_rgba8; // Packed 1024x1024 RGBA8 texture with generated mipmaps
    std::array<TcUiSpriteAtlasRect, static_cast<size_t>(TcUiSpriteId::Count)> sprites{};
    std::string tc_root;
    std::string font_strategy_note;
    uint32_t extracted_count = 0u;
    bool valid() const { return atlas_rgba8.valid() && extracted_count > 0u; }
};

bool LoadTurncoatUiAssets(
    TcUiAssetPack& out_pack,
    const std::string& explicit_tc_root = "");

bool WriteTcUiAssetsReport(
    const TcUiAssetPack& pack,
    const std::string& output_md_path);

// Raw user interface resources (movies, fonts, textures) for tc_ui_assets.cpp.
struct TcRawUiResource {
    std::string name;             // lower case
    uint32_t res_type = 0u;
    std::vector<uint8_t> payload;
    std::vector<uint8_t> pixels;  // textures only: the texel chunk, largest mip first
};

// Reads every resource of the UI and multiplayer level archives that `want` asks for, once each.
bool ReadTcUiResources(
    const std::string& explicit_tc_root,
    const std::function<bool(uint32_t res_type, const std::string& lower_name)>& want,
    std::vector<TcRawUiResource>& out);

// The same from the file of one level that brings its own ("XP2_Skybar").
bool ReadTcLevelResources(
    const std::string& explicit_tc_root,
    const std::string& map_name,
    const std::function<bool(uint32_t res_type, const std::string& lower_name)>& want,
    std::vector<TcRawUiResource>& out);

// A chunk of the English language archive (Data/Win32/Loc/en), decompressed.
bool ReadTcLocChunk(
    const std::string& explicit_tc_root,
    const std::array<uint8_t, 16>& guid,
    std::vector<uint8_t>& out);

} // namespace turncoat::assets

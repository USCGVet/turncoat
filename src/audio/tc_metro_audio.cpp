#include "tc_metro_audio.h"

#include "../assets/tc_arsenal_loader.h"
#include "../assets/tc_turncoat_loader.h"
#include "../assets/tc_rules_loader.h"
#include "../assets/tc_wheels_loader.h"
#include "../core/user_paths.h"
#include "../sim/kit_loadout.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string_view>

namespace turncoat::audio {

using namespace assets;

namespace {

// Events and parameters of TC's patches. Where only the number is known, the comment says what it does.
constexpr uint32_t kStartFire = 2088671869u;
constexpr uint32_t kStopFire = 1920007028u;
constexpr uint32_t kShot = 1968287961u;
constexpr uint32_t kHolster = 1864262363u;          // ends a reload when the weapon is put away
constexpr uint32_t kReloadStop = 3520090073u;
constexpr uint32_t kHandling = 2484178491u;
constexpr uint32_t kStepping = 4198762218u;         // every shot is raised by itself
constexpr uint32_t kFireMode = 1365968171u;
constexpr uint32_t kSecondTrigger = 636551541u;     // the C4 patch: 0 throws a charge, 1 presses the detonator
constexpr uint32_t kLockOn = TcFieldHash("LockOn");
constexpr uint32_t kLockProgress = 1911182178u;     // 0..1, 1 = locked
constexpr uint32_t kFallBegin = TcFieldHash("FreefallBegin"), kFallEnd = TcFieldHash("FreefallEnd");
constexpr uint32_t kChuteBegin = TcFieldHash("ParachuteBegin"), kChuteEnd = TcFieldHash("ParachuteEnd");
constexpr uint32_t kBolt = TcFieldHash("Bolt");
constexpr uint32_t kReload = TcFieldHash("Reload");
constexpr uint32_t kMelee = TcFieldHash("Melee");
constexpr uint32_t kFirstPerson = TcFieldHash("IsFirstPerson");
constexpr uint32_t kShortReload = TcFieldHash("IsShortReload");
constexpr uint32_t kActionType = TcFieldHash("ActionType");
constexpr uint32_t kStart = TcFieldHash("Start");
constexpr uint32_t kStop = TcFieldHash("Stop");
constexpr uint32_t kLeft = TcFieldHash("FootPlantLeft");
constexpr uint32_t kRight = TcFieldHash("FootPlantRight");
constexpr uint32_t kLand = TcFieldHash("OnLand");
constexpr uint32_t kScuff = TcFieldHash("OnStop");
constexpr uint32_t kLadderA = 2300644978u, kLadderB = 2937376969u;
constexpr uint32_t kFootSpeed = 258270452u;
constexpr uint32_t kSurface = 3580227872u;
constexpr uint32_t kPose = TcFieldHash("Pose");
constexpr uint32_t kSpeed = TcFieldHash("Speed");
constexpr uint32_t kVault = TcFieldHash("Vault");
constexpr uint32_t kJump = TcFieldHash("Jump");
constexpr uint32_t kSlide = TcFieldHash("Slide");
constexpr uint32_t kPoseChange = 2305298127u, kNewPose = 2353787627u;
constexpr uint32_t kAmplitude = TcFieldHash("Amplitude");
// Motors are silent until they are told how fast they go; the MAV also needs to know that it is switched on and who listens.
constexpr uint32_t kVelocity = TcFieldHash("Velocity"), kThrottle = TcFieldHash("Throttle"), kLoad = TcFieldHash("Load");
constexpr uint32_t kMotorOn = 2508201232u, kInside = 2045231802u;
constexpr uint32_t kBreatheIn = TcFieldHash("BreatheIn"), kBreatheOut = TcFieldHash("BreatheOut");
constexpr uint32_t kOnDamage = TcFieldHash("OnDamage"), kOnFullHealth = TcFieldHash("OnFullHealth");
constexpr uint32_t kHealthOn = 2962369729u;
constexpr uint32_t kDisarmed = TcFieldHash("Disarmed");
constexpr uint32_t kCapRate = 370859926u, kCapOn = 2032937612u, kCapProgress = 3513149364u;
constexpr uint32_t kMusicMore = 3527245429u;        // second layer of the end of round music
constexpr uint32_t kMusicClimax = TcFieldHash("Start_Climax"), kMusicStop = TcFieldHash("Stop_All");
constexpr uint32_t kMusicEnd = TcFieldHash("EndMusic");
constexpr uint32_t kMusicLess[] = { 139079632u, 1888958546u }; // back to the first layer when a charge is disarmed
constexpr uint32_t kMusicWon = TcFieldHash("EndWonMusic"), kMusicLost = TcFieldHash("EndLostMusic");

constexpr uint32_t kWorldTag = TcName("tag/world");
constexpr uint32_t kUiTag = TcName("tag/ui");
constexpr uint32_t kMusicTag = TcName("tag/music");

constexpr float kSound = 340.0f;
constexpr float kNearGuns = 60.0f;                  // metres; guns beyond it are chosen at random
constexpr float kWalkers = 24.0f;
constexpr float kPassing = 15.0f;                   // TC's FlyBySoundRadius: bullets that pass closer are heard

struct GunRow {
    PrimaryWeaponId id;
    const char* patch;      // below sound/weapons/handheld/
};
constexpr GunRow kGuns[] = {
    {PrimaryWeaponId::Xp1Famas, "xp1_famas/weapon_assaultrifle_famas_02"},
    {PrimaryWeaponId::Xp1L85A2, "xp1_l85a2/weapon_assaultrifle_l85a2_02"},
    {PrimaryWeaponId::Xp1Hk53, "xp1_hk53/weapon_carbine_hk53_02"},
    {PrimaryWeaponId::Xp1Pp19, "xp1_pp19/weapon_smg_pp19_bizon_02"},
    {PrimaryWeaponId::Xp1Jackhammer, "xp1_jackhammer/weapon_shotgun_jackhammer_02"},
    {PrimaryWeaponId::Xp1Qbb95, "xp1_qbb95/weapon_lmg_qbb95_02"},
    {PrimaryWeaponId::Xp1Mg36, "xp1_mg36/weapon_lmg_mg36_02"},
    {PrimaryWeaponId::Xp1Qbz95b, "xp1_qbz95b/weapon_assaultrifle_qbz95b_02"},
    {PrimaryWeaponId::Xp1Qbu88, "xp1_qbu88/weapon_sniper_qbu88_02"},
    {PrimaryWeaponId::Xp1L96, "xp1_l96/weapon_sniper_l96_02"},
    {PrimaryWeaponId::Xp2Acr, "xp2_acr/weapon_assaultrifle_acr"},
    {PrimaryWeaponId::Xp2SteyrAug, "xp2_steyraug/weapon_assaultrifle_steyraug"},
    {PrimaryWeaponId::Xp2ScarL, "xp2_scar_l/weapon_carbine_scar_l"},
    {PrimaryWeaponId::Xp2Mtar, "xp2_mtar/weapon_assaultrifle_mtar"},
    {PrimaryWeaponId::Xp2L86, "xp2_l86/weapon_lmg_l86"},
    {PrimaryWeaponId::Xp2Lsat, "xp2_lsat/weapon_lmg_lsat"},
    {PrimaryWeaponId::Xp2Hk417, "xp2_hk417/weapon_sniper_hk417"},
    {PrimaryWeaponId::Xp2Mp5k, "xp2_mp5k/weapon_smg_mp5k"},
    {PrimaryWeaponId::Xp2Jng90, "xp2_jng90/weapon_sniper_jng90"},
    {PrimaryWeaponId::Xp2Spas12, "xp2_spas12/weapon_shotgun_spas12"},
    {PrimaryWeaponId::G36C, "g36c/weapon_carbine_g36c_02"},
    {PrimaryWeaponId::Aks74u, "aks74u/weapon_carbine_aks74u_02"},
    {PrimaryWeaponId::Sg553, "sg553/weapon_carbine_sg553_02"},
    {PrimaryWeaponId::A91, "a91/weapon_assaultrifle_a91"},
    {PrimaryWeaponId::Mp7, "mp7/weapon_smg_mp7_02"},
    {PrimaryWeaponId::P90, "p90/weapon_smg_p90_02"},
    {PrimaryWeaponId::M16A3, "m16a3/weapon_assaultrifle_m16a4_02"},
    {PrimaryWeaponId::M416, "m416/weapon_assaultrifle_m416_02"},
    {PrimaryWeaponId::Aek971, "aek971/weapon_assaultrifle_aek971_02"},
    {PrimaryWeaponId::M16A4, "m16a3/weapon_assaultrifle_m16a4_02"},
    {PrimaryWeaponId::F2000, "f2000/weapon_assaultrifle_f2000_02"},
    {PrimaryWeaponId::An94, "an94/weapon_assaultrifle_an94_02"},
    {PrimaryWeaponId::G3A3, "g3/weapon_assaultrifle_g3_02"},
    {PrimaryWeaponId::Kh2002, "kh2002/weapon_assaultrifle_kh2002_02"},
    {PrimaryWeaponId::Ak74m, "ak74/weapon_assaultrifle_ak74_02"},
    {PrimaryWeaponId::M4A1, "m4a1/weapon_carbine_m4a1"},
    {PrimaryWeaponId::ScarH, "scar-h/weapon_carbine__scar_h_02"},
    {PrimaryWeaponId::M4, "m4a1/weapon_carbine_m4a1"},
    {PrimaryWeaponId::M27Iar, "m27iar/weapon_lmg_m27iar_02"},
    {PrimaryWeaponId::M249, "m249/weapon_lmg_m249_02"},
    {PrimaryWeaponId::Pecheneg, "pecheneg/weapon_lmg_pecheneg_02"},
    {PrimaryWeaponId::M240B, "m240/weapon_lmg_m240"},
    {PrimaryWeaponId::M60E4, "m60/weapon_lmg_m60_02"},
    {PrimaryWeaponId::Type88, "type88/weapon_lmg_type88_02"},
    {PrimaryWeaponId::Rpk74m, "rpk/weapon_lmg_rpk_02"},
    {PrimaryWeaponId::Mk11, "mk11/weapon_sniper_mk11"},
    {PrimaryWeaponId::Sv98, "sv98/weapon_sniper_sv98_02"},
    {PrimaryWeaponId::Sks, "sks/weapon_battlerifle_sks_02"},
    {PrimaryWeaponId::M40A5, "m40a5/weapon_sniper_m40a5"},
    {PrimaryWeaponId::M98B, "m98_b/weapon_sniper_m98_b_02"},
    {PrimaryWeaponId::M39Emr, "m39ebr/weapon_battlerifle_m39ebr_02"},
    {PrimaryWeaponId::Svd, "svd/weapon_sniper_svd_dragunov_02"},
    {PrimaryWeaponId::R870, "remington870/weapon_shotgun_remington870"},
    {PrimaryWeaponId::M1014, "benelli_m1014/weapon_shotgun_benelli_m1014"},
    {PrimaryWeaponId::Saiga12k, "saiga20k/weapon_shotgun_saiga20k"},
    {PrimaryWeaponId::Dao12, "dao12/weapon_shotgun_dao12"},
    {PrimaryWeaponId::Usas12, "usas12/weapon_shotgun_usas12"},
    {PrimaryWeaponId::Pp2000, "pp2000/weapon_smg_pp2000_02"},
    {PrimaryWeaponId::Ump45, "ump/weapon_smg_ump45_02"},
    {PrimaryWeaponId::PdwR, "magpulpdr/weapon_smg_magpulpdr_02"},
    {PrimaryWeaponId::AsVal, "asval/weapon_assaultrifle_asval_02"},
};

// Behind the primary weapons in guns_of_: the sidearms by SidearmId...
constexpr const char* kPistols[kTcSidearmCount] = {
    "m9/weapon_pistol_m9_02", "m9/weapon_pistol_m9_02", "m9/weapon_pistol_m9_02", "m9/weapon_pistol_m9_silenced_02",
    "glock17/weapon_pistol_glock17_02", "glock17/weapon_pistol_glock17_silenced_02",
    "mp443grach/weapon_pistol_mp443_02", "mp443grach/weapon_pistol_mp443_02", "mp443grach/weapon_pistol_mp443_silenced_02",
    "glock18/weapon_pistol_glock18_02", "glock18/weapon_pistol_glock18_silenced_02",
    "taurus44/weapon_pistol_taurus44_02", "taurus44/weapon_pistol_taurus44_02", "m93r/weapon_pistol_m93r_02",
    "mp412rex/weapon_pistol_mp412rex_02", "m1911/weapon_pistol_m1911", "m1911/weapon_pistol_m1911",
    "m1911/weapon_pistol_m1911_silenced", "m1911/weapon_pistol_m1911_silenced"};
// ... and the gadgets that fire something. What hangs under a rifle sounds different, on the Russian ones it is another launcher.
enum Extra : size_t { LauncherUs, LauncherRu, Grenade, GrenadeHung, GrenadeGp30, Darts, DartsGp30, AirUs, AirRu, Guided, Bow, Mass, MassHung, ExtraCount };
constexpr const char* kExtra[ExtraCount] = {
    "smaw/weapon_at_smaw", "rpg-7/weapon_at_rpg7", "m320/weapon_gl_m320", "m320/weapon_gl_m320_underslung", "gp30/weapon_gl_gp30",
    "m320/weapon_shotgun_m320_shg", "gp30/weapon_gl_gp30_shg", "fim92_stinger/weapon_aa_fim92", "9k34_igla/weapon_aa_9k34_igla",
    "fgm148/weapon_at_fgm148", "xp4_xbow/weapon_xp4_xbow", "m26mass/weapon_shotgun_m26mass", "m26mass/weapon_shotgun_m26mass_mounted"};
constexpr size_t kPrimaries = static_cast<size_t>(PrimaryWeaponId::Count);
constexpr size_t kExtras = kPrimaries + kTcSidearmCount;

// Index in kExtra, ExtraCount when the gadget does not fire. No gadget at all stands for the side's rocket launcher.
// `under`: PrimaryWeaponId of the gun it hangs under, 0 = none.
size_t firing_gadget(KitGadgetId g, uint8_t team, uint8_t under = 0u) {
    const PrimaryWeaponId gun = static_cast<PrimaryWeaponId>(under);
    const bool gp30 = gun == PrimaryWeaponId::Ak74m || gun == PrimaryWeaponId::Aek971 || gun == PrimaryWeaponId::An94;
    switch (g) {
        case KitGadgetId::None:
        case KitGadgetId::AtLauncher: return team == 2u ? LauncherRu : LauncherUs;
        case KitGadgetId::M320GrenadeLauncher:
        case KitGadgetId::M320Smoke:
        case KitGadgetId::M320Lvg: return gp30 ? GrenadeGp30 : under != 0u ? GrenadeHung : Grenade;
        case KitGadgetId::M320Buckshot: return gp30 ? DartsGp30 : Darts;
        case KitGadgetId::M26Buckshot:
        case KitGadgetId::M26Flechette:
        case KitGadgetId::M26Frag:
        case KitGadgetId::M26Slug: return under != 0u ? MassHung : Mass;
        case KitGadgetId::AaMissile: return team == 2u ? AirRu : AirUs;
        case KitGadgetId::Javelin: return Guided;
        case KitGadgetId::Crossbow:
        case KitGadgetId::CrossbowScoped: return Bow;
        default: return ExtraCount;
    }
}

bool flies_with_a_motor(uint8_t gadget) {
    const KitGadgetId g = static_cast<KitGadgetId>(gadget);
    return g == KitGadgetId::None || g == KitGadgetId::AtLauncher || g == KitGadgetId::AaMissile || g == KitGadgetId::Javelin;
}

// The HUD only has the name of the player's sidearm.
uint8_t sidearm_of(const PlayerHudState& h) {
    for (size_t i = 1; i < kTcSidearmCount; ++i) {
        if (std::strncmp(kTcSidearms[i].name, h.sidearm_name, sizeof(h.sidearm_name) - 1u) == 0) return static_cast<uint8_t>(i);
    }
    return 0u;
}
uint8_t sidearm_of(const AudioEvent& e, const PlayerHudState& h) {
    return e.sidearm_id != 0u || !e.is_player ? e.sidearm_id : sidearm_of(h);
}

// The knife attacks on somebody who does not see it coming (or does) are one patch with an event for each of them.
constexpr const char* kMeleePatch = "sound/character/specialmoves/melee/melee_player";
struct Takedown { const char* wave; uint32_t event; };
constexpr Takedown kTakedowns[] = {
    {"sound/character/specialmoves/melee/melee_fromfront_stand_wave", 1759541946u},
    {"sound/character/specialmoves/melee/melee_fromfront_crouch_wave", 2821258678u},
    {"sound/character/specialmoves/melee/melee_fromfront_prone_wave", 1758374896u},
    {"sound/character/specialmoves/melee/melee_fromback_stand_wave", 1418434864u},
    {"sound/character/specialmoves/melee/melee_fromback_crouch_wave", 149227644u},
    {"sound/character/specialmoves/melee/melee_fromback_prone_wave", 1412638970u},
    {"sound/character/specialmoves/melee/melee_fromleft_stand_wave", 721343168u},
    {"sound/character/specialmoves/melee/melee_fromleft_crouch_wave", 1748015564u},
    {"sound/character/specialmoves/melee/melee_fromleft_prone_wave", 725025674u},
    {"sound/character/specialmoves/melee/melee_fromright_stand_wave", 2621295131u},
    {"sound/character/specialmoves/melee/melee_fromright_crouch_wave", 1194344951u},
    {"sound/character/specialmoves/melee/melee_fromright_prone_wave", 2627091281u}};

// Effects that are silent in TC because something else beside them makes the sound; and one that belongs to an object, where the
// index of the sounds does not look for effects.
struct Alias { const char* effect; const char* sound; };
constexpr Alias kAliases[] = {
    {"fx/weapons/weapon_impacts/12g_frag/fx_impact_12g_frag_01", "sound/explosions/modularmodel/explosion_12gfrag"},
    {"objects/fireextinguisher_01/fx_fireextinguisher_01_powder", "sound/levels/shared/props/fireextinguisher/shared_ambients_objects_fireextinguisher_01"}};

// The game mode's part of the level that a sound can belong to
uint32_t part_of_the_level(const TcLevelInfo& level, const PlayerHudState& h) {
    switch (static_cast<GameMode>(h.tc.mode)) {
        case GameMode::SquadRush: return TcName(level.PartFor(kModeBitSquadRush));
        case GameMode::TeamDeathmatch: return TcName(level.PartFor(kModeBitTeamDeathmatch));
        case GameMode::SquadDeathmatch: return TcName(level.PartFor(kModeBitSquadDeathmatch));
        case GameMode::Domination: return TcName(level.PartFor(kModeBitDomination));
        case GameMode::GunMaster: return TcName(level.PartFor(kModeBitGunMaster));
        default: return TcName(level.PartFor(h.rush_active ? kModeBitRush : kModeBitConquest));
    }
}

const std::string kHand = "sound/weapons/handheld/";

const char* gadget_patch(KitGadgetId g, uint8_t team) {
    switch (g) {
        case KitGadgetId::AmmoBox:
        case KitGadgetId::MedkitBag: return "medic_ammo_bags/medic_ammo_bag";
        case KitGadgetId::C4Explosive: return "c4/weapon_gadget_c4_detonator";
        case KitGadgetId::RepairTorch: return "repairtool/repairtool";
        case KitGadgetId::AtMine: return "at_mine/at_mine";
        case KitGadgetId::Claymore: return "claymore/claymore_fire_1p";
        case KitGadgetId::TugsSensor: return "tugs/tugs_fire_1p";
        case KitGadgetId::Defibrillator: return "defibrillator/defibrillator_fire";
        case KitGadgetId::Soflam:
        case KitGadgetId::Mav:
        case KitGadgetId::EodBot: return "soflam/gadget_soflam_targeting";
        case KitGadgetId::Knife: return "knife/knife";
        case KitGadgetId::RadioBeacon: return "radio_beacon/radio_beacon_fire_1p";
        case KitGadgetId::Mortar: return "mortar/weapon_mortar_deployable";
        case KitGadgetId::SmokeGrenade: return "m67/m67";
        default: {
            const size_t fires = g == KitGadgetId::None ? ExtraCount : firing_gadget(g, team);
            return fires < ExtraCount ? kExtra[fires] : nullptr;
        }
    }
}

Vec3 sub(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
float dot3(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
float len(const Vec3& a) { return std::sqrt(dot3(a, a)); }
float to_db(float a) { return a > 1.0e-4f ? 20.0f * std::log10(a) : -80.0f; }
bool starts(std::string_view s, std::string_view with) { return s.substr(0, with.size()) == with; }

uint8_t pose_of(uint32_t flags) { return (flags & (1u << 16)) != 0u ? 2u : (flags & (1u << 7)) != 0u ? 1u : 0u; }

} // namespace

// ---- Set-up ----

std::unique_ptr<TcMetroAudio> TcMetroAudio::Create(const std::string& level, bool with_thread, const std::string& tc_root) {
    const TcLevelInfo& info = TcLevelInfoFor(level, tc_root);
    if (info.parts.empty()) return nullptr;
    auto lib = std::make_unique<TcSoundLibrary>();
    if (!lib->Load(info.map, "", tc_root) || lib->patches.empty()) return nullptr;
    auto tunes = std::make_unique<TcElevatorMusic>(*lib, ElevatorTunes(), with_thread);
    std::unique_ptr<TcMetroAudio> a(new TcMetroAudio(info, std::move(lib)));
    a->tunes_ = std::move(tunes);
    if (!assets::TcRulesFor(info.map).AllVehicles().empty()) a->build_wheels();
    a->Prepare();
    if (with_thread) a->store_.StartThread();
    return a;
}

std::unique_ptr<TcMetroAudio> TcMetroAudio::CreateOutdoors(const std::string& level, const std::string& air_from, bool in_town, bool with_thread,
                                                             const std::string& tc_root) {
    static std::map<std::string, TcLevelInfo> kept; // what is made here keeps looking at its description. One thread changes levels
    auto lib = std::make_unique<TcSoundLibrary>();
    const bool there = !TcLevelFile(ResolveTcRoot(tc_root), air_from).empty() && lib->Load(air_from, "", tc_root) && !lib->patches.empty();
    if (!there) {
        lib = std::make_unique<TcSoundLibrary>();
        if (!lib->Load("MP_Subway", "", tc_root) || lib->patches.empty()) return nullptr;
    }
    // One of its areas lies around everything, all the others and what hums or burns at a place of that level are nowhere
    size_t air = lib->areas.size();
    static constexpr const char* kTown[] = { "_town_", "_city_", "_buildings_", "_street_" };
    static constexpr const char* kCountry[] = { "_field_", "_park_field_" };
    const auto look = [&](const char* word) {
        for (size_t i = 0u; i < lib->areas.size() && air == lib->areas.size(); ++i) {
            const TcAreaNode& a = lib->areas[i];
            if (a.kind == TcAreaNode::Area && a.ref >= 0 && std::string_view(lib->AssetName(a.ref)).find(word) != std::string_view::npos) air = i;
        }
    };
    if (in_town) for (const char* w : kTown) look(w);
    for (const char* w : kCountry) look(w);
    TcAreaVolume all;
    all.box = 1u;
    all.half = { 1e5f, 1e5f, 1e5f };
    all.axis[0] = { 1.0f, 0.0f, 0.0f };
    all.axis[1] = { 0.0f, 1.0f, 0.0f };
    all.axis[2] = { 0.0f, 0.0f, 1.0f };
    lib->volumes.push_back(all);
    for (size_t i = 0u; i < lib->areas.size(); ++i) {
        lib->areas[i].volumes.clear();
        if (i == air) lib->areas[i].volumes.push_back(static_cast<uint32_t>(lib->volumes.size() - 1u));
    }
    lib->spots.clear();
    TcLevelInfo& info = kept[level];
    if (info.map.empty()) {
        info = TcMetro();
        info.map = level;
        info.halls_by_name = false;
    }
    std::unique_ptr<TcMetroAudio> a(new TcMetroAudio(info, std::move(lib)));
    a->build_wheels();
    a->Prepare();
    if (with_thread) a->store_.StartThread();
    return a;
}

TcMetroAudio::TcMetroAudio(const TcLevelInfo& level, std::unique_ptr<TcSoundLibrary> lib)
    : level_(level), owned_(std::move(lib)), lib_(*owned_), store_(lib_), rt_(lib_, store_, 20111025u) {
    own_areas_ = lib_.areas.size();
    own_volumes_ = lib_.volumes.size();
    ambience_ = std::make_unique<TcAmbience>(lib_, store_, rt_, 7u);
    voices_ = std::make_unique<TcVoices>(lib_, store_, rt_, 11u);
    for (const auto& [name, asset] : lib_.carriers) carriers_.emplace(name, asset);
    for (const Alias& a : kAliases) if (find(a.sound) >= 0) carriers_.emplace(TcName(a.effect), find(a.sound));
    if (find(kMeleePatch) >= 0) for (const Takedown& t : kTakedowns) takedowns_.emplace(TcName(t.wave), t.event);
    states_.assign(lib_.states.size(), false);
    build_guns();
    // The rooms' echoes are read once, here, not in the middle of the match.
    std::vector<TcRoomSend> rooms;
    for (size_t i = 0; i < lib_.rooms.size(); ++i) rooms.push_back({static_cast<int32_t>(i), -60.0f, 0.001f});
    rt_.SetRooms(rooms);
    rt_.SetRooms({});
}

TcMetroAudio::~TcMetroAudio() = default;

void TcMetroAudio::build_guns() {
    guns_of_.resize(kExtras + ExtraCount);
    // Where the silenced version is called something else, it is still the only one in the gun's folder.
    std::unordered_map<std::string, int32_t> silenced;
    for (size_t i = 0; i < lib_.assets.size(); ++i) {
        if (lib_.assets[i].kind == TcSoundAsset::Wave) continue;
        const std::string n = lib_.AssetName(static_cast<int32_t>(i));
        if (starts(n, kHand) && n.find("silenced") != std::string::npos) silenced.emplace(n.substr(0, n.rfind('/')), static_cast<int32_t>(i));
    }
    const auto make = [&](size_t slot, const char* patch, float rpm) {
        GunSound& g = guns_of_[slot];
        const std::string name = kHand + patch;
        g.asset[0] = lib_.Find(name);
        const auto s = silenced.find(name.substr(0, name.rfind('/')));
        if (s != silenced.end()) g.asset[1] = s->second;
        for (int q = 0; q < 2; ++q) {
            if (g.asset[q] >= 0) g.on_shot[q] = rt_.Reacts(g.asset[q], kStartFire, 4.0f, {{kStepping, 1.0f}}) == 0;
        }
        g.bolt = g.asset[0] >= 0 && rt_.Reacts(g.asset[0], kBolt, 1.0f, {{kFirstPerson, 1.0f}}) > 0;
        g.period = 60.0f / std::clamp(rpm, 30.0f, 1400.0f);
    };
    for (const GunRow& r : kGuns) {
        const size_t slot = static_cast<size_t>(r.id);
        make(slot, r.patch, GetTcWeaponBallisticSpec(r.id).rate_of_fire_rpm);
        const TcWeaponCategory c = TcPrimary(r.id).cat;
        guns_of_[slot].caliber = r.id == PrimaryWeaponId::Sks || r.id == PrimaryWeaponId::G3A3 || r.id == PrimaryWeaponId::ScarH ||
              r.id == PrimaryWeaponId::Pecheneg || r.id == PrimaryWeaponId::M240B || r.id == PrimaryWeaponId::M60E4 ? 1u
            : c == TcWeaponCategory::BoltSniper || c == TcWeaponCategory::SemiAutoSniper ? 2u : 0u;
    }
    for (size_t i = 0; i < kTcSidearmCount; ++i) {
        make(kPrimaries + i, kPistols[i], GetTcSidearmBallisticSpec(static_cast<SidearmId>(i), 1u).rate_of_fire_rpm);
        if (std::strstr(kPistols[i], "mp412rex")) guns_of_[kPrimaries + i].caliber = 1u; // the only one with rounds that pass like a rifle's
    }
    for (size_t i = 0; i < ExtraCount; ++i) {
        make(kExtras + i, kExtra[i], 40.0f);
        guns_of_[kExtras + i].caliber = i == Bow ? 4u : i == Mass || i == MassHung || i == Darts || i == DartsGp30 ? 0u : 3u;
    }
}

const TcMetroAudio::GunSound* TcMetroAudio::gun_sound(uint8_t weapon, uint8_t held, uint8_t team, uint8_t under) const {
    size_t slot = weapon;
    if (held == 1u) slot = kPrimaries + TcSidearm(weapon, team).id;
    else if (held == 2u) slot = kExtras + std::min<size_t>(firing_gadget(static_cast<KitGadgetId>(weapon), team, under), ExtraCount - 1u);
    else if (weapon == 0u || weapon >= kPrimaries) slot = static_cast<size_t>(TcDefaultPrimary(KitId::Assault, team));
    const GunSound& g = guns_of_[slot];
    return g.asset[0] >= 0 ? &g : nullptr;
}

void TcMetroAudio::prepare_gun(const GunSound* g, bool silenced, bool pin) {
    if (!g) return;
    const int32_t a = g->asset[silenced && g->asset[1] >= 0 ? 1 : 0];
    if (a < 0 || prepared_guns_.count(a)) return;
    prepared_guns_[a] = now_;
    store_.Prepare(a, pin);
}

void TcMetroAudio::Prepare() {
    if (prepared_) return;
    prepared_ = true;
    static constexpr const char* kFirst[] = {
        "sound/bullet_craft/bullet_impacts/bullet_impact_concrete", "sound/bullet_craft/bullet_impacts/bullet_impact_1pplayer",
        "sound/bullet_craft/bullet_impacts/generic/bullet_impact_generic", "sound/bullet_craft/bullet_impacts/generic/bullet_impact_glass",
        "sound/bullet_craft/bullet_impacts/generic/bullet_impact_sand_dirt", "sound/bullet_craft/bullet_impacts/generic/bullet_impact_soldier",
        "sound/bullet_craft/bullet_impacts/metal/bullet_impact_metal", "sound/maoism/bullet_impacts/bullet_impact_water",
        "sound/bullet_craft/bullet_flybys/bullet_flyby_556", "sound/bullet_craft/bullet_flybys/bullet_flyby_762",
        "sound/bullet_craft/bullet_flybys/bullet_flyby_sniper",
        "sound/character/soldier_movement_footsteps", "sound/character/soldier_movement_sounds_mp",
        "sound/character/death_screams/us/death_screams_us", "sound/character/fx/impairedhearing_state", "sound/character/fx/low_health_state",
        "sound/character/fx/man_down_state", "sound/character/fx/revived_1p", "sound/character/fx/breathcontrol",
        "sound/explosions/modularmodel/explosion_handgrenade", "sound/explosions/modularmodel/explosion_40mm_riflegrenade",
        "sound/explosions/modularmodel/explosion_c4", "sound/fx/fx_falling_sand_dust_rocks_oneshots",
        "sound/maoism/special_objects/soldier_body/soldier_ragdoll_and_weapon_drop_mp",
        "sound/maoism/special_objects/hand_grenade/handgrenade_bounce_tarmac", "sound/maoism/special_objects/hand_grenade/handgrenade_bounce_grass",
        "sound/maoism/special_objects/hand_grenade/handgrenade_bounce_metal", "sound/maoism/special_objects/hand_grenade/handgrenade_bounce_dirt",
        "sound/maoism/melee_impacts/melee_impact_body", "sound/maoism/melee_impacts/melee_impact_hard",
        "sound/maoism/melee_impacts/melee_impact_soft", "sound/maoism/melee_impacts/melee_impact_wood",
        "sound/maoism/melee_impacts/melee_impact_metal", kMeleePatch, "sound/character/equipment/parachute_and_freefall",
        "sound/explosions/modularmodel/explosion_12gfrag", "sound/explosions/modularmodel/explosion_mortar",
        "sound/weapons/handheld/mortar/mortar_projectile_mp", "sound/weapons/handheld/mortar/weapon_mp_m224_mortar",
        "sound/weapons/handheld/knife/knife", "sound/weapons/handheld/m67/m67", "sound/weapons/projectiles/rocket_projectile",
        "sound/ui/hud/ui_hud_killmessage", "sound/ui/hud/ui_hud_killmessage_headshot", "sound/ui/hud/ui_hud_objectives_show",
        "sound/ui/hud/ui_hud_pickupammo", "sound/ui/hud/ui_hud_pickupweapon", "sound/ui/hud/ui_hud_player_full_health",
        "sound/ui/gameplay/hud_capping_flag", "sound/ui/outside_boundaries_01", "sound/ui/spawnmenu_soundstate_bypasssound",
        "sound/ui/awards/ui_award_basic", "sound/ui/awards/ui_award_advanced", "sound/ui/awards/ui_award_rankup", "sound/ui/awards/ui_award_unlock",
        "sound/ui/awards/ui_award_takelead", "sound/ui/awards/ui_award_looselead",
        "sound/ui/frontend/ui_frontend_navigate_highlight", "sound/ui/frontend/ui_frontend_navigate_select",
        "sound/ui/frontend/ui_frontend_navigate_page_swap", "sound/ui/awards/ui_award_promotion", "sound/ui/awards/ui_award_moving_item",
        "sound/ui/awards/ui_award_assignments"};
    for (const char* n : kFirst) store_.Prepare(find(n), true);
    // What the level's breakable things sound like when they break.
    for (const auto& [name, asset] : lib_.carriers) store_.Prepare(asset, true);
    for (const uint8_t team : {uint8_t(1), uint8_t(2)}) {
        for (const KitId k : {KitId::Assault, KitId::AntiTank, KitId::Support, KitId::Sniper}) {
            prepare_gun(gun_sound(static_cast<uint8_t>(TcDefaultPrimary(k, team)), 0u, team), false, true);
        }
        prepare_gun(gun_sound(0u, 1u, team), false, true);
        prepare_gun(gun_sound(0u, 2u, team), false, true);
    }
}

void TcMetroAudio::SetVolume(float master, float music, float speech) {
    rt_.SetVolume(master, music, speech);
    music_volume_ = music;
}
void TcMetroAudio::SetSpeakers(int setting, bool around_the_head) {
    rt_.SetMaster(setting);
    rt_.SetHeadphones(around_the_head);
}

void TcMetroAudio::Reset() {
    rt_.StopTagged(kWorldTag);
    for (auto& [id, g] : guns_) rt_.Kill(g.handle, 0.1f);
    for (Gun& g : own_) { rt_.Kill(g.handle, 0.1f); g = Gun{}; }
    rt_.Kill(own_tool_, 0.1f);
    own_tool_ = 0u;
    for (Walker& w : walkers_) { rt_.Finish(w.steps); rt_.Finish(w.cloth); }
    for (Rocket& r : rockets_) rt_.Kill(r.handle, 0.1f);
    for (auto& [k, r] : flights_) rt_.Kill(r.handle, 0.1f);
    for (auto& [k, l] : loops_) rt_.Stop(l.handle);
    for (auto& [k, r] : riders_) rt_.Kill(r.handle, 0.1f);
    for (uint32_t* h : {&own_steps_, &own_cloth_, &health_, &capping_, &bounds_, &air_}) { rt_.Kill(*h, 0.1f); *h = 0u; }
    leave_wheels();
    for (uint32_t& h : mcom_loops_) { rt_.Kill(h, 0.2f); h = 0u; }
    guns_.clear();
    walkers_.clear();
    rockets_.clear();
    flights_.clear();
    machines_.clear();
    scenes_.clear();
    rang_ = -100.0;
    thrown_.clear();
    loops_.clear();
    riders_.clear();
    mcom_state_.clear();
    rattles_.clear();
    voices_->Reset();
    was_over_ = false;
    music_level_ = 0;
    air_state_ = 0;
}

// ---- Small helpers ----

float TcMetroAudio::uniform(float a, float b) { return a + (b - a) * static_cast<float>(rng_() >> 8) * (1.0f / 16777216.0f); }
float TcMetroAudio::distance(const Vec3& p) const { return len(sub(p, ears_)); }

float TcMetroAudio::blocked(const Vec3& p) {
    if (!open_ || !*open_) return 0.0f;
    const float d = distance(p);
    if (d < 1.5f) return 0.0f;
    const auto cell = [](float v) { return static_cast<uint64_t>(static_cast<int64_t>(std::floor(v / 1.5f)) & 0x1FFFFF); };
    Sight& s = sights_[(cell(p.x) << 42) | (cell(p.y) << 21) | cell(p.z)];
    const bool fresh = now_ - s.at < 0.7 && len(sub(s.from, ears_)) < 1.0f + 0.03f * d;
    if (!fresh && rays_left_ > 0) {
        --rays_left_;
        s.open = std::clamp((*open_)(ears_, p), 0.0f, 1.0f);
        s.from = ears_;
        s.at = now_;
        s.most = -1.0f;
    } else if (s.at < 0.0) {
        // Not looked at yet: above and below the ground do not see each other.
        const bool a = TcAmbience::Underground(ambience_->Here()), b = TcAmbience::Underground(ambience_->PlaceAt(p));
        return a != b ? 0.85f : d > 40.0f ? 0.6f : 0.3f;
    }
    if (s.open >= 0.7f) return 1.0f - s.open;
    // Sound bends around a pillar or a counter: in the same hall it only loses its edge.
    if (s.most < 0.0f && level_.halls_by_name) {
        const TcPlace here = ambience_->Here();
        const bool wide = here == TcPlace::Field || here == TcPlace::Street || here == TcPlace::Station || here == TcPlace::Platform || here == TcPlace::Tunnel;
        s.most = wide && std::fabs(p.y - ears_.y) < 3.5f && ambience_->PlaceAt(p) == here ? 0.3f : 1.0f;
    } else if (s.most < 0.0f) {
        // Where nobody knows the halls by name, what counts is how much farther it is through the doors.
        constexpr float kSame = 3.0f, kOther = 18.0f, kFar = 60.0f; // beyond that, out in the open, it is another place in any case
        if (d > kFar && !wheel_guns_.empty()) s.most = 0.8f;
        else s.most = way_round_ ? 0.3f + 0.5f * std::clamp((way_round_(ears_, p) - kSame) / (kOther - kSame), 0.0f, 1.0f) : 1.0f;
    }
    return std::min(s.most, 1.0f - s.open);
}

uint32_t TcMetroAudio::play(int32_t asset, const Vec3& pos, float gain_db, float pitch, float delay, uint32_t event,
                             std::vector<std::pair<uint32_t, float>> params) {
    if (asset < 0) return 0u;
    const float d = distance(pos);
    if (d > rt_.Range(asset)) return 0u;
    TcPlay p;
    p.asset = asset;
    p.pos = pos;
    p.gain_db = gain_db;
    p.pitch = pitch;
    p.delay = delay + d / kSound;
    p.event = event;
    p.occlusion = blocked(pos);
    p.tag = kWorldTag;
    p.params = std::move(params);
    played_now_.emplace_back(asset, pos);
    return rt_.Start(p);
}

uint32_t TcMetroAudio::play_own(int32_t asset, float gain_db, float pitch, uint32_t event,
                                 std::vector<std::pair<uint32_t, float>> params, float delay) {
    if (asset < 0) return 0u;
    TcPlay p;
    p.asset = asset;
    p.at_ears = true;
    p.gain_db = gain_db;
    p.pitch = pitch;
    p.event = event;
    p.delay = delay;
    p.tag = kWorldTag;
    p.params = std::move(params);
    p.params.emplace_back(kFirstPerson, 1.0f);
    return rt_.Start(p);
}

uint32_t TcMetroAudio::loop(uint32_t key, int32_t asset, const Vec3& pos, bool own, float seconds, uint32_t event, uint32_t stop_event) {
    if (asset < 0) return 0u;
    Loop& l = loops_[key];
    l.until = now_ + seconds;
    l.stop = stop_event;
    l.asset = asset;
    l.pos = pos;
    if (l.handle != 0u && rt_.Playing(l.handle)) {
        if (!own) rt_.Move(l.handle, pos, {});
        return l.handle;
    }
    l.handle = own ? play_own(asset, 0.0f, 1.0f, event) : play(asset, pos, 0.0f, 1.0f, 0.0f, event);
    return l.handle;
}

// Which of the torches that burn this one is. Another computer does not say whose it is: then the one that burned right there.
uint32_t TcMetroAudio::torch_of(const AudioEvent& e) const {
    if (e.owner != UINT32_MAX) return e.owner + 1u;
    constexpr uint32_t kFirst = 0x40000000u, kMost = 12u;
    uint32_t unused = kFirst;
    for (uint32_t k = kFirst + kMost; k > kFirst; --k) {
        const auto it = loops_.find(TcName("loop/torch") ^ k);
        if (it == loops_.end()) unused = k;
        else if (len(sub(it->second.pos, e.pos)) < 2.5f) return k;
    }
    return unused;
}

bool TcMetroAudio::loops(int32_t asset) const {
    const TcSoundAsset& a = lib_.assets[static_cast<size_t>(asset)];
    if (a.kind == TcSoundAsset::Wave) return false;
    const int32_t patch = a.kind == TcSoundAsset::Config ? lib_.configs[static_cast<size_t>(a.index)].patch : a.index;
    return patch >= 0 && lib_.patches[static_cast<size_t>(patch)].looping != 0u;
}

float TcMetroAudio::footstep_surface(uint8_t surface, const Vec3& pos) const {
    if (surface >= static_cast<uint8_t>(TcSurface::Count) && ground_) surface = ground_(pos);
    const TcSurface s = surface < static_cast<uint8_t>(TcSurface::Count) ? static_cast<TcSurface>(surface)
                                                                          : TcAmbience::GroundAt(ambience_->PlaceAt(pos));
    if (level_.map != "MP_Subway") { // the numbers of TC's table of materials (MaterialSoundId); Metro has its own, picked by ear
        switch (s) {
            case TcSurface::Metal:
            case TcSurface::MetalThin:
            case TcSurface::SteamPipe: return 5.0f;
            case TcSurface::Foliage: return 2.0f;
            case TcSurface::Plastic:
            case TcSurface::Glass: return 1.0f;
            case TcSurface::Cloth:
            case TcSurface::Paper:
            case TcSurface::Stuffing: return 12.0f;        // a carpet
            default: break;
        }
    }
    switch (s) {
        case TcSurface::Dirt:
        case TcSurface::Flesh: return 0.0f;
        case TcSurface::Grass: return 2.0f;
        case TcSurface::Foliage: return 3.0f;
        case TcSurface::Gravel: return 4.0f;
        case TcSurface::MetalGrate: return 5.0f;
        case TcSurface::Metal:
        case TcSurface::SteamPipe:
        case TcSurface::MetalThin: return 6.0f;
        case TcSurface::Sand: return 7.0f;
        case TcSurface::Water: return 8.0f;
        case TcSurface::Wood:
        case TcSurface::Plastic: return 9.0f;
        case TcSurface::Glass: return 15.0f;
        default: return 1.0f;
    }
}

// ---- Guns ----

// The patch of a gun, silent until something happens to it. What sounded there before ends by itself.
bool TcMetroAudio::hold(Gun& g, const GunSound& s, int silenced, bool own, const Vec3& pos, float occlusion, bool heavy) {
    if (g.handle != 0u && g.asset == s.asset[silenced] && rt_.Playing(g.handle)) {
        if (!own) {
            rt_.Move(g.handle, pos, {});
            rt_.SetOcclusion(g.handle, occlusion);
        }
        return true;
    }
    rt_.Finish(g.handle);
    TcPlay p;
    p.asset = s.asset[silenced];
    p.pos = pos;
    p.at_ears = own;
    p.occlusion = occlusion;
    p.keep = true;
    p.event = TcPlay::kNoEvent;
    p.period = s.period;
    p.tag = kWorldTag;
    if (heavy && silenced == 0) { p.pitch = 0.93f; p.bass_db = 3.5f; }
    p.params = {{kFirstPerson, own ? 1.0f : 0.0f}, {kStepping, s.on_shot[silenced] ? 0.0f : 1.0f}};
    g.handle = rt_.Start(p);
    g.asset = p.asset;
    g.burst = false;
    return g.handle != 0u;
}

void TcMetroAudio::fire(Gun& g, const GunSound& s, bool silenced, bool own, const Vec3& pos, float occlusion, float delay, bool heavy) {
    const int q = silenced && s.asset[1] >= 0 ? 1 : 0;
    // A round that is still on its way must not be overtaken by the next one.
    if (!hold(g, s, q, own, pos, occlusion, heavy)) return;
    if (s.on_shot[q]) {
        rt_.Raise(g.handle, kShot, delay);
        if (s.bolt && !own) rt_.Raise(g.handle, kBolt, delay + 0.45f);
    } else if (!g.burst) {
        rt_.Raise(g.handle, kStartFire, delay);
        g.burst = true;
    } else {
        rt_.Raise(g.handle, kShot, delay);
    }
    g.last = now_;
    g.stop_at = now_ + s.period * 1.25 + 0.02;
    g.delay = delay;
    g.pos = pos;
    ++counts_.guns;
}

void TcMetroAudio::quiet_guns() {
    const auto let_go = [&](Gun& g) {
        if (g.burst && now_ > g.stop_at) {
            rt_.Raise(g.handle, kStopFire, g.delay);
            g.burst = false;
        }
    };
    for (Gun& g : own_) let_go(g);
    for (auto* const all : {&guns_, &wheel_shots_}) {
        for (auto it = all->begin(); it != all->end();) {
            let_go(it->second);
            if (now_ - it->second.last > 3.0 && now_ > it->second.loads_until) {
                rt_.Finish(it->second.handle);
                it = all->erase(it);
            } else {
                ++it;
            }
        }
    }
}

// Who holds the gun that is heard here: a number of guns_, a fresh one where nobody is known.
int32_t TcMetroAudio::gun_at(const Vec3& pos, const RenderFrameData& f) {
    int32_t who = -2 - static_cast<int32_t>(rng_() & 0xFFFFFu);
    float best = 1.0f;
    for (size_t i = 0; i < f.soldiers.size() && i < f.soldier_ids.size(); ++i) {
        const Vec3 d = sub(pos, f.soldiers[i].pos);
        const float away = d.x * d.x + d.z * d.z;
        if (away < best && d.y > -0.5f && d.y < 2.5f) { best = away; who = static_cast<int32_t>(f.soldier_ids[i]); }
    }
    if (who < 0) for (const auto& [k, g] : guns_) if (len(sub(g.pos, pos)) < 1.5f) who = k;
    return who;
}

// The patch of the gun knows how far its magazine is heard and what it sounds like from outside.
void TcMetroAudio::other_reload(const AudioEvent& e, uint8_t team, const RenderFrameData& f) {
    const bool pistol = e.gadget_id == static_cast<uint8_t>(KitGadgetId::M9Sidearm);
    const GunSound* s = gun_sound(pistol ? e.sidearm_id : e.primary_weapon_id, pistol ? 1u : 0u, team);
    if (!s || distance(e.pos) > 25.0f) return;
    prepare_gun(s, false, false);
    Gun& g = guns_[gun_at(e.pos, f)];
    const int silenced = s->asset[1] >= 0 && g.asset == s->asset[1] ? 1 : 0;
    if (!hold(g, *s, silenced, false, e.pos, blocked(e.pos))) return;
    rt_.Set(g.handle, kShortReload, e.is_reload_empty ? 0.0f : 1.0f);
    rt_.Raise(g.handle, kReload);
    g.pos = e.pos;
    g.loads_until = now_ + 7.0;
}

void TcMetroAudio::put_away() {
    if (own_held_ < 3) rt_.Raise(own_[own_held_].handle, kHolster);
    rt_.Raise(own_tool_, kReloadStop);
    rt_.Finish(own_tool_);
    own_tool_ = 0u;
}

TcMetroAudio::Gun& TcMetroAudio::hold_own(uint8_t weapon, int held, uint8_t team, bool silenced, uint8_t under) {
    Gun& g = own_[held];
    const GunSound* s = gun_sound(weapon, static_cast<uint8_t>(held), team, under);
    if (!s) return g;
    hold(g, *s, silenced && s->asset[1] >= 0 ? 1 : 0, true, {}, 0.0f);
    return g;
}

// 0 taken in hand, 1 sights, 2 trigger without a round, 3 bipod out, 4 bipod in, 5 light, 6 fire mode
void TcMetroAudio::handle_own(const PlayerHudState& hud, int action) {
    if (own_held_ > 2) return;
    // Told by an event and by the state on the HUD: once is enough.
    if (now_ - handled_[action] < 0.12) return;
    handled_[action] = now_;
    const uint8_t what = own_held_ == 0 ? hud.primary_weapon_id : own_held_ == 1 ? own_sidearm_ : own_gadget_;
    Gun& g = hold_own(what, own_held_, hud.player_team, hud.weapon_suppressed && own_held_ == 0, own_held_ == 2 ? own_under_ : uint8_t{0});
    rt_.Set(g.handle, kActionType, static_cast<float>(action));
    rt_.Raise(g.handle, kHandling);
}

// All places are taken, and somebody fires who is this near: the farthest of the near guns makes room if it is clearly farther away
bool TcMetroAudio::give_way(float d) {
    auto last = guns_.end();
    for (auto it = guns_.begin(); it != guns_.end(); ++it) {
        const Gun& g = it->second;
        if (!g.far_away && now_ - g.last < 0.6 && g.distance > d * 1.4f + 3.0f && (last == guns_.end() || g.distance > last->second.distance)) last = it;
    }
    if (last == guns_.end()) return false;
    if (last->second.burst) rt_.Raise(last->second.handle, kStopFire, last->second.delay);
    rt_.Finish(last->second.handle);
    guns_.erase(last);
    return true;
}

void TcMetroAudio::shots(const RenderFrameData& f) {
    if (f.shots.empty()) return;
    last_shots_ = now_;
    struct Cand { const TcShotEvent* s; float d; };
    std::vector<Cand> fresh;
    int near_guns = 0, far_guns = 0;
    for (const auto& [id, g] : guns_) (g.far_away ? far_guns : near_guns) += now_ - g.last < 0.6 ? 1 : 0;
    struct Pass { float off2; const TcShotEvent* s; uint8_t caliber; };
    static thread_local std::vector<Pass> passing;
    passing.clear();
    for (const TcShotEvent& s : f.shots) {
        ++counts_.shots;
        if (s.held == kTcShotOfWheel) { wheel_shot(f, s); continue; }
        if (s.by_player) continue;
        const float d = distance(s.pos);
        const GunSound* g = gun_sound(s.weapon, s.held, s.team, s.under);
        if (!g) continue;
        if (s.held == 2u && flies_with_a_motor(s.weapon)) {
            if (!flights_known_) rockets_.push_back({s.pos, {s.dir.x * s.speed, s.dir.y * s.speed, s.dir.z * s.speed}, 0u, now_ + 4.0});
        } else if (s.held != 2u || g->caliber != 3u) {
            const Vec3 to = sub(ears_, s.pos);
            const float along = dot3(to, s.dir), off2 = dot3(to, to) - along * along;
            if (along > 3.0f && off2 < kPassing * kPassing) passing.push_back({off2, &s, g->caliber});
        }
        const auto known = guns_.find(s.soldier);
        if (known != guns_.end() && s.soldier >= 0) {
            known->second.distance = d;
            known->second.far_away = d > kNearGuns;
            fire(known->second, *g, s.silenced, false, s.pos, blocked(s.pos), d / kSound, false);
        } else if (d < 420.0f) {
            fresh.push_back({&s, d});
        }
    }
    std::sort(passing.begin(), passing.end(), [](const Pass& a, const Pass& b) { return a.off2 < b.off2; });
    for (size_t i = 0; i < std::min<size_t>(passing.size(), 5u); ++i) flyby(*passing[i].s, passing[i].caliber);
    // The nearest ones are heard one by one. Of the distant battle a few are enough, wherever they are.
    std::sort(fresh.begin(), fresh.end(), [](const Cand& a, const Cand& b) { return a.d < b.d; });
    size_t split = 0;
    while (split < fresh.size() && fresh[split].d <= kNearGuns) ++split;
    std::shuffle(fresh.begin() + static_cast<std::ptrdiff_t>(split), fresh.end(), rng_);
    for (size_t i = 0; i < fresh.size(); ++i) {
        const TcShotEvent& s = *fresh[i].s;
        const bool far_away = i >= split;
        int& count = far_away ? far_guns : near_guns;
        if (count >= (far_away ? 7 : 18)) {
            if (far_away) break;
            if (!give_way(fresh[i].d)) continue;
            --count;
        }
        const GunSound* g = gun_sound(s.weapon, s.held, s.team, s.under);
        prepare_gun(g, s.silenced, false);
        Gun n;
        n.distance = fresh[i].d;
        n.far_away = far_away;
        fire(n, *g, s.silenced, false, s.pos, blocked(s.pos), n.distance / kSound, false);
        if (n.handle == 0u) continue;
        ++count;
        guns_[s.soldier >= 0 ? s.soldier : -2 - static_cast<int32_t>(rng_() & 0xFFFFFu)] = n;
    }
}

void TcMetroAudio::flyby(const TcShotEvent& s, uint8_t caliber, int32_t asset) {
    if (now_ < next_flyby_) return;
    const float along = dot3(sub(ears_, s.pos), s.dir);
    const Vec3 at{s.pos.x + s.dir.x * along, s.pos.y + s.dir.y * along, s.pos.z + s.dir.z * along};
    if (open_ && *open_) {
        // It has to come this far, and pass where we can hear it.
        if (rays_left_ < 2) return;
        rays_left_ -= 2;
        if ((*open_)(s.pos, at) < 0.99f || (*open_)(ears_, at) < 0.9f) return;
    }
    static constexpr const char* kPass[] = {"sound/bullet_craft/bullet_flybys/bullet_flyby_556", "sound/bullet_craft/bullet_flybys/bullet_flyby_762",
                                            "sound/bullet_craft/bullet_flybys/bullet_flyby_sniper", "sound/bullet_craft/bullet_flybys/bullet_flyby_40mmgrenade",
                                            "sound/bullet_craft/bullet_flybys/bullet_flyby_xbow_bolt_xp4"};
    const int32_t a = asset >= 0 ? asset : find(kPass[std::min<uint8_t>(caliber, 4u)]);
    if (a < 0) return;
    TcPlay p;
    p.asset = a;
    p.pos = at;
    p.velocity = {s.dir.x * 60.0f, s.dir.y * 60.0f, s.dir.z * 60.0f};
    p.delay = along / std::max(120.0f, s.speed);
    p.tag = kWorldTag;
    p.pitch = uniform(0.96f, 1.05f);
    if (rt_.Start(p) == 0u) return;
    next_flyby_ = now_ + 0.045;
    ++counts_.flybys;
}

void TcMetroAudio::fly_rockets(float dt) {
    for (size_t i = 0; i < rockets_.size();) {
        Rocket& r = rockets_[i];
        r.vel.y -= 2.0f * dt;
        r.pos = {r.pos.x + r.vel.x * dt, r.pos.y + r.vel.y * dt, r.pos.z + r.vel.z * dt};
        if (r.handle == 0u) {
            TcPlay p;
            p.asset = find("sound/weapons/projectiles/rocket_projectile");
            p.pos = r.pos;
            p.velocity = r.vel;
            p.occlusion = blocked(r.pos);
            p.tag = kWorldTag;
            r.handle = rt_.Start(p);
            if (r.handle == 0u && now_ > r.until - 3.0) r.until = 0.0;
        } else {
            rt_.Move(r.handle, r.pos, r.vel);
            rt_.SetOcclusion(r.handle, blocked(r.pos));
        }
        if (now_ > r.until) {
            rt_.Kill(r.handle, 0.08f);
            r = rockets_.back();
            rockets_.pop_back();
        } else {
            ++i;
        }
    }
}

// Rockets roar along, a 40 mm shell is heard once when it goes by.
void TcMetroAudio::flights(const RenderFrameData& f, float dt) {
    for (auto& [id, r] : flights_) r.seen = false;
    for (const TcFlight& a : f.flights) {
        flights_known_ = true;
        const bool thrown = a.kind == TcFlight::HandGrenade;
        if ((thrown && wheel_guns_.empty()) || a.kind == TcFlight::Bolt) continue;
        const float d = distance(a.pos);
        const auto [it, fresh] = flights_.try_emplace(a.id);
        Flight& r = it->second;
        const float speed = fresh || dt < 0.0005f ? 60.0f : std::min(400.0f, len(sub(a.pos, r.pos)) / dt);
        const Vec3 vel{a.dir.x * speed, a.dir.y * speed, a.dir.z * speed};
        r.seen = true;
        const bool shell = thrown && (r.handle != 0u || (!fresh && speed > 120.0f)); // only the guns of vehicles throw that fast
        if (a.has_engine() && !a.burns) {
            // It is still falling out of its tube
        } else if (a.has_engine() || shell) {
            if (r.handle == 0u || !rt_.Playing(r.handle)) {
                TcPlay p;
                p.asset = find(shell ? "sound/weapons/projectiles/projectile_big" : "sound/weapons/projectiles/rocket_projectile");
                p.pos = a.pos;
                p.velocity = vel;
                p.occlusion = blocked(a.pos);
                p.tag = kWorldTag;
                if (p.asset >= 0 && d < rt_.Range(p.asset)) r.handle = rt_.Start(p);
            } else {
                rt_.Move(r.handle, a.pos, vel);
                rt_.SetOcclusion(r.handle, blocked(a.pos));
            }
        } else if (!thrown && !r.passed && !fresh && d > r.nearest && r.nearest < kPassing) {
            r.passed = true;
            TcPlay p;
            p.asset = find("sound/bullet_craft/bullet_flybys/bullet_flyby_40mmgrenade");
            p.pos = r.pos;
            p.velocity = vel;
            p.occlusion = blocked(r.pos);
            p.tag = kWorldTag;
            if (rt_.Start(p) != 0u) ++counts_.flybys;
        }
        r.nearest = std::min(r.nearest, d);
        r.pos = a.pos;
    }
    for (auto it = flights_.begin(); it != flights_.end();) {
        if (it->second.seen) { ++it; continue; }
        rt_.Kill(it->second.handle, 0.08f);
        it = flights_.erase(it);
    }
}

// ---- Impacts, explosions and breaking things ----

void TcMetroAudio::impact(const TcImpactEvent& e, float dist) {
    static constexpr const char* kSolid = "sound/bullet_craft/bullet_impacts/bullet_impact_concrete";
    static constexpr const char* kMetal = "sound/bullet_craft/bullet_impacts/metal/bullet_impact_metal";
    static constexpr const char* kPlain = "sound/bullet_craft/bullet_impacts/generic/bullet_impact_generic";
    static constexpr const char* kSoft = "sound/bullet_craft/bullet_impacts/generic/bullet_impact_sand_dirt";
    static constexpr const char* kPane = "sound/bullet_craft/bullet_impacts/generic/bullet_impact_glass";
    static constexpr const char* kBody = "sound/bullet_craft/bullet_impacts/generic/bullet_impact_soldier";
    static constexpr const char* kWet = "sound/maoism/bullet_impacts/bullet_impact_water";
    static constexpr const char* kOf[static_cast<size_t>(TcSurface::Count)] = {
        kSolid, kSolid, kSolid, kSolid, kSolid, kSolid, kMetal, kMetal, kMetal, kPlain, kPane, kPlain, kPlain,
        kSoft, kSoft, kSoft, kSoft, kSoft, kSoft, kWet, kSoft, kBody, kMetal, kPlain};
    const size_t s = std::min(static_cast<size_t>(e.surface), static_cast<size_t>(TcSurface::Count) - 1u);
    Vec3 at = e.pos;
    float gain = 0.0f, pitch = uniform(0.97f, 1.03f);
    const char* what = kOf[s];
    switch (e.kind) {
        case TcImpactKind::HeavyBullet: gain = 2.0f; pitch *= 0.93f; break;
        case TcImpactKind::Pellet: gain = -5.0f; pitch *= 1.06f; break;
        case TcImpactKind::Fragment: gain = -5.0f; pitch *= 1.1f; break;
        case TcImpactKind::Ricochet: gain = -4.0f; pitch *= 1.08f; break;
        case TcImpactKind::Exit: gain = -4.0f; pitch *= 0.95f; break;
        case TcImpactKind::Knife:
            knife_at_ = now_;
            what = e.surface == TcSurface::Flesh ? "sound/maoism/melee_impacts/melee_impact_body"
                : what == kMetal ? "sound/maoism/melee_impacts/melee_impact_metal"
                : what == kPlain ? "sound/maoism/melee_impacts/melee_impact_wood"
                : what == kSoft ? "sound/maoism/melee_impacts/melee_impact_soft" : "sound/maoism/melee_impacts/melee_impact_hard";
            break;
        default: break;
    }
    if (e.surface == TcSurface::Flesh && e.kind != TcImpactKind::Knife) {
        if (!e.by_player && dist > 20.0f) return;
        if (e.by_player) {
            // Your own hits are heard however far away they are.
            flesh_at_ = now_;
            if (dist > 10.0f) {
                const float k = 10.0f / dist;
                at = {ears_.x + (at.x - ears_.x) * k, ears_.y + (at.y - ears_.y) * k, ears_.z + (at.z - ears_.z) * k};
            }
        }
    }
    if (play(find(what), at, gain, pitch)) ++counts_.impacts;
    if (const int32_t steam = find("sound/levels/sp03/sfx/sp03_sfx_steampipe"); steam >= 0 && e.surface == TcSurface::SteamPipe && e.kind != TcImpactKind::Knife) {
        burn(TcName("fx/impacts/metal/fx_impact_metalsteampipe_s"), steam, e.pos);
    }
}

void TcMetroAudio::impacts(const RenderFrameData& f) {
    if (f.impacts.empty()) return;
    last_impacts_ = now_;
    // What hits the player is heard from inside (PlayerHitImpact), not like a hit on somebody else.
    const bool struck = std::any_of(f.audio_events.begin(), f.audio_events.end(), [](const AudioEvent& a) { return a.type == SoundEventType::PlayerHitImpact; });
    const auto in_me = [&](const TcImpactEvent& e, float d) {
        if (e.surface != TcSurface::Flesh || e.by_player || e.kind == TcImpactKind::Knife || !was_alive_) return false;
        const float x = e.pos.x - ears_.x, z = e.pos.z - ears_.z, y = e.pos.y - ears_.y;
        return (struck && d < 2.0f) || (x * x + z * z < 0.3f && y < 0.35f && y > -1.9f);
    };
    std::vector<std::pair<float, const TcImpactEvent*>> near_ones;
    for (const TcImpactEvent& e : f.impacts) {
        const float d = distance(e.pos);
        if (in_me(e, d)) continue;
        if (d < (e.by_player ? 90.0f : 45.0f) || (e.by_player && e.surface == TcSurface::Flesh)) near_ones.emplace_back(e.by_player ? d * 0.4f : d, &e);
    }
    std::sort(near_ones.begin(), near_ones.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    size_t played = 0;
    for (size_t i = 0; i < near_ones.size() && played < 10u; ++i) {
        const TcImpactEvent& e = *near_ones[i].second;
        // A load of buckshot on one wall is one sound.
        bool same = false;
        for (size_t k = 0; k < i && !same; ++k) {
            const TcImpactEvent& o = *near_ones[k].second;
            same = o.surface == e.surface && len(sub(o.pos, e.pos)) < 0.7f && (e.kind == TcImpactKind::Pellet || e.kind == TcImpactKind::Fragment);
        }
        if (same || (e.kind == TcImpactKind::Knife && e.surface == TcSurface::Flesh && in_scene(e.pos, &Scene::stab))) continue;
        impact(e, distance(e.pos));
        ++played;
    }
}

bool TcMetroAudio::is_blast(int32_t asset) const {
    const char* n = lib_.AssetName(asset);
    return std::strstr(n, "/explosions/modularmodel/") && !std::strstr(n, "smoke");
}

void TcMetroAudio::explosion(const Vec3& pos, const char* what, bool collapse, bool own) {
    for (const auto& [a, p] : played_now_) if (len(sub(p, pos)) < 3.5f && is_blast(a)) return;
    ++counts_.explosions;
    play(find(what), pos, own ? 1.0f : 0.0f);
    if (collapse) play(find("sound/destruction/concrete/concrete_destruction_l"), pos);
    after_blast(pos);
}

// Not again right after the last time: with a thousand soldiers and their grenades one would hear nothing else.
void TcMetroAudio::ring_ears() {
    if (now_ - rang_ < 8.0) return;
    rang_ = now_;
    rt_.SetState(lib_.FindState("ImpairedHearing"), true);
}

// A close blast leaves the ears ringing, and dust comes down.
void TcMetroAudio::after_blast(const Vec3& pos) {
    const float d = distance(pos);
    for (Rocket& r : rockets_) if (len(sub(r.pos, pos)) < 9.0f) r.until = 0.0;
    if (d < 7.5f && blocked({pos.x, pos.y + 0.5f, pos.z}) < 0.5f) ring_ears();
    // Under the ground it shakes the dust from the ceiling.
    if (d < 28.0f && TcAmbience::Underground(ambience_->Here())) {
        const int32_t dust = find("sound/fx/fx_falling_sand_dust_rocks_oneshots");
        for (int i = 0; i < (d < 14.0f ? 3 : 2); ++i) {
            play(dust, {pos.x * 0.4f + ears_.x * 0.6f + uniform(-6.0f, 6.0f), ears_.y + 2.5f, pos.z * 0.4f + ears_.z * 0.6f + uniform(-6.0f, 6.0f)},
                 -2.0f, uniform(0.94f, 1.06f), uniform(0.2f, 0.9f));
        }
    }
}

// Effects that burn, spark or smoke: nobody reports their end, so they are heard for a while.
void TcMetroAudio::burn(uint32_t name, int32_t asset, const Vec3& pos) {
    const auto cell = [](float v) { return static_cast<uint32_t>(static_cast<int32_t>(std::floor(v * 0.5f))); };
    loop(name ^ (cell(pos.x) * 73856093u) ^ (cell(pos.y) * 19349663u) ^ (cell(pos.z) * 83492791u), asset, pos, false, 7.0f);
    ++counts_.named;
}

void TcMetroAudio::named(const RenderFrameData& f) {
    struct Item { float rank; int32_t asset; uint32_t name, event; Vec3 pos; float gain_db; bool blast; };
    std::vector<Item> list;
    const auto add = [&](uint32_t name, const Vec3& pos, float gain_db, bool effect, uint32_t event) {
        int32_t a = lib_.FindHash(name);
        const bool told = event != 0u; // the big ones: they carry as far as they do in TC
        if (const auto t = takedowns_.find(name); t != takedowns_.end()) {
            a = find(kMeleePatch);
            event = t->second;
        } else if (a < 0) {
            const auto c = carriers_.find(name);
            if (c != carriers_.end()) a = c->second;
        }
        if (a < 0) {
            if (!effect) ++counts_.unknown;                 // many effects have no sound in TC either
            return;
        }
        if (effect && now_ - last_impacts_ < 5.0 && std::strstr(lib_.AssetName(a), "bullet_impact")) return;
        const float d = distance(pos);
        const bool blast = is_blast(a);
        // Shells and rockets of vehicles say themselves what they go off with; the effect that is shown for it has another sound
        if (effect && blast && now_ - last_wheels_ < 30.0) for (const Item& i : list) if (i.blast && len(sub(i.pos, pos)) < 3.0f) return;
        if (d > (blast || told ? rt_.Range(a) : std::min(90.0f, rt_.Range(a)))) return;
        // The simulation names the effect and its sound for the same thing.
        for (const Item& i : list) if (i.asset == a && i.event == event && len(sub(i.pos, pos)) < (effect ? 2.0f : 0.3f)) return;
        // Blasts come first, however far away; a thunder in the distance says more than one more shard of glass.
        list.push_back({blast || told ? d * 0.01f - 100.0f : d, a, name, event, pos, gain_db, blast});
    };
    for (const TcNamedSound& n : f.named_sounds) add(n.sound, n.pos, to_db(n.volume), false, n.event);
    for (const TcFxSound& s : f.fx.sounds) if (s.key == 0u) add(s.name, s.pos, 0.0f, false, 0u);
    for (const TcFxEvent& e : f.fx_events) {
        add(e.fx, e.pos, 0.0f, true, 0u);
        // What a blast has thrown up comes down again
        const uint32_t blast = TcBlastOf(e.fx, e.scale);
        if (blast < TcFxData::ProjectileCount && e.ground < TcSurface::Count) {
            if (const uint32_t falls = falls_[blast][static_cast<size_t>(e.ground)]; falls != 0u) add(falls, e.ground_pos, 0.0f, false, 0u);
        }
    }
    // What burns on is heard for as long as it is there
    for (const TcFxSound& s : f.fx.lasting) {
        const auto c = carriers_.find(s.name);
        if (c != carriers_.end() && loops(c->second) && distance(s.pos) < std::min(90.0f, rt_.Range(c->second))) burn(s.name, c->second, s.pos);
    }
    std::sort(list.begin(), list.end(), [](const Item& a, const Item& b) { return a.rank < b.rank; });
    if (list.size() > 32u) list.resize(32u);
    for (const Item& i : list) {
        if (loops(i.asset)) { burn(i.name, i.asset, i.pos); continue; }
        if (play(i.asset, i.pos, i.gain_db, 1.0f, 0.0f, i.event)) {
            ++(i.blast ? counts_.explosions : counts_.named);
            if (takedowns_.count(i.name) != 0u) scenes_.push_back({i.pos, now_ + 4.5});
        }
        if (i.blast) after_blast(i.pos);
    }
}

// The planes and missiles over the park: their sounds go along with them, and what goes on and on ends with the flight.
void TcMetroAudio::ride(const RenderFrameData& f) {
    for (auto& [key, r] : riders_) r.told = false;
    for (const TcFxSound& s : f.fx.sounds) {
        if (s.key == 0u) continue;
        const auto [it, first] = riders_.try_emplace(s.key);
        Rider& r = it->second;
        r.told = true;
        if (first) {
            r.asset = lib_.FindHash(s.name);
            if (const auto c = carriers_.find(s.name); r.asset < 0 && c != carriers_.end()) r.asset = c->second;
            if (r.asset < 0) ++counts_.unknown;
        }
        if (r.handle == 0u && r.asset >= 0 && (first || loops(r.asset))) {
            r.handle = play(r.asset, s.pos);                // a plane may come near enough only later
            if (r.handle != 0u) ++counts_.named;
        }
        rt_.Move(r.handle, s.pos, s.velocity);
    }
    std::erase_if(riders_, [&](const auto& kv) {
        if (kv.second.told) return false;
        if (kv.second.asset >= 0 && loops(kv.second.asset)) rt_.Stop(kv.second.handle);
        return true;
    });
}

bool TcMetroAudio::in_scene(const Vec3& pos, bool Scene::*what) {
    std::erase_if(scenes_, [&](const Scene& s) { return now_ > s.until; });
    for (Scene& s : scenes_) {
        if (s.*what || len(sub(s.pos, pos)) > 3.0f) continue;
        s.*what = true;
        return true;
    }
    return false;
}

// ---- Soldiers ----

void TcMetroAudio::own_step(const AudioEvent& e, const PlayerHudState& hud) {
    if (own_steps_ == 0u || !rt_.Playing(own_steps_)) {
        TcPlay p;
        p.asset = find("sound/character/soldier_movement_footsteps");
        p.at_ears = true;
        p.keep = true;
        p.event = TcPlay::kNoEvent;
        p.tag = kWorldTag;
        p.params = {{kFirstPerson, 1.0f}};
        own_steps_ = rt_.Start(p);
    }
    const float speed = std::min(std::sqrt(ears_vel_.x * ears_vel_.x + ears_vel_.z * ears_vel_.z), hud.sprinting ? 7.0f : 4.5f);
    rt_.Set(own_steps_, kFootSpeed, speed);
    rt_.Move(own_steps_, ears_, {speed, 0.0f, 0.0f});         // the Close Quarters maps have a later version of the patch: it goes by this
    rt_.Set(own_steps_, kSurface, footstep_surface(e.tc_surface, e.pos));
    rt_.Set(own_steps_, kPose, hud.prone ? 2.0f : hud.crouched ? 1.0f : 0.0f);
    own_left_ = !own_left_;
    rt_.Raise(own_steps_, own_left_ ? kLeft : kRight);
    ++counts_.steps;
}

void TcMetroAudio::soldiers(const RenderFrameData& f, float dt) {
    std::swap(walkers_, walkers_before_);
    walkers_.clear();
    for (size_t i = 0; i < f.soldiers.size(); ++i) {
        const SoldierInstance& s = f.soldiers[i];
        const Vec3 d = sub(s.pos, ears_);
        if (dot3(d, d) > 45.0f * 45.0f || f.IsOwnSoldier(i)) continue; // their own steps are heard anyway
        Walker w;
        if (i < f.soldier_ids.size()) w.id = f.soldier_ids[i];
        w.pos = s.pos;
        w.distance = len(d);
        w.phase = s.anim_phase;
        w.flags = s.team_and_flags;
        w.dead = (s.team_and_flags & (1u << 6)) != 0u;
        w.over = i < f.soldier_iff_flags.size() && (f.soldier_iff_flags[i] & 0x40u) != 0u;
        w.pose = pose_of(s.team_and_flags);
        walkers_.push_back(w);
    }
    const int32_t steps = find("sound/character/soldier_movement_footsteps"), cloth = find("sound/character/soldier_movement_sounds_mp");
    std::sort(walkers_.begin(), walkers_.end(), [](const Walker& a, const Walker& b) { return a.distance < b.distance; });
    int loud = 0, dressed = 0, walking = 0;
    for (Walker& w : walkers_) {
        Walker* was = nullptr;
        float best = 1.0f;
        for (Walker& b : walkers_before_) {
            if (b.seen || (b.flags & 3u) != (w.flags & 3u) || b.id != w.id) continue;
            const float d = len(sub(b.pos, w.pos));
            if (d < best) { best = d; was = &b; }
        }
        if (!was) continue;
        was->seen = true;
        w.steps = was->steps;
        w.cloth = was->cloth;
        w.left = was->left;
        const float moved = dt > 0.0005f ? std::sqrt((w.pos.x - was->pos.x) * (w.pos.x - was->pos.x) + (w.pos.z - was->pos.z) * (w.pos.z - was->pos.z)) / dt : was->speed;
        w.speed = was->speed + (std::min(moved, 9.0f) - was->speed) * std::min(1.0f, dt * 8.0f);
        // A magazine that is being changed goes along with who does it, and falls silent with them.
        if (const auto g = guns_.find(static_cast<int32_t>(w.id)); g != guns_.end() && g->second.loads_until > now_) {
            if (w.dead) rt_.Raise(g->second.handle, kReloadStop);
            else rt_.Move(g->second.handle, {w.pos.x, w.pos.y + 1.2f, w.pos.z}, {});
            if (w.dead) g->second.loads_until = now_;
        }
        if (w.dead) {
            if (!was->dead) {
                // Nobody reports the deaths far away; who has joined a match may see somebody die before the cry arrives.
                if (now_ - last_voices_ > 20.0 && !f.hud.is_multiplayer && !in_scene(w.pos, &Scene::cry)) {
                    TcVoiceEvent v;
                    v.line = TcVoice::Death;
                    v.team = static_cast<uint8_t>(w.flags & 3u);
                    v.voice = static_cast<uint8_t>(rng_() & 7u);
                    v.pos = w.pos;
                    voices_->Say(v, w.distance, blocked({w.pos.x, w.pos.y + 1.3f, w.pos.z}));
                }
                if (w.distance < 22.0f && now_ - last_thud_ > 20.0 && !in_scene(w.pos, &Scene::fall)) {
                    play(find("sound/maoism/special_objects/soldier_body/soldier_ragdoll_and_weapon_drop_mp"), w.pos, 0.0f, uniform(0.95f, 1.05f),
                         uniform(0.45f, 0.65f), 0u, {{kSurface, footstep_surface(0xFFu, w.pos)}});
                }
            }
            rt_.Finish(w.steps);
            rt_.Finish(w.cloth);
            w.steps = w.cloth = 0u;
            continue;
        }
        if (w.distance > kWalkers || w.distance < 0.4f) continue;
        // In a crowd only the nearest are told apart.
        const bool counts = w.speed > 0.7f && ++walking <= 14;
        const bool stepped = counts && std::floor(w.phase / 3.14159265f) != std::floor(was->phase / 3.14159265f) && w.speed > 0.7f;
        if (stepped && loud < 8) {
            ++loud;
            const float hidden = blocked({w.pos.x, w.pos.y + 0.4f, w.pos.z});
            if (w.steps == 0u || !rt_.Playing(w.steps)) {
                TcPlay p;
                p.asset = steps;
                p.pos = w.pos;
                p.occlusion = hidden;
                p.keep = true;
                p.event = TcPlay::kNoEvent;
                p.tag = kWorldTag;
                p.pitch = uniform(0.96f, 1.04f);
                w.steps = rt_.Start(p);
            } else {
                rt_.SetOcclusion(w.steps, hidden);
            }
            rt_.Move(w.steps, w.pos, {w.speed, 0.0f, 0.0f});  // see own_step
            w.left = !w.left;
            rt_.Set(w.steps, kFootSpeed, w.speed);
            rt_.Set(w.steps, kSurface, footstep_surface(0xFFu, w.pos));
            rt_.Set(w.steps, kPose, static_cast<float>(w.pose));
            rt_.Raise(w.steps, w.left ? kLeft : kRight);
            ++counts_.steps;
        }
        // Over a wall, and down on the other side
        if (was->over && !w.over && w.steps != 0u && rt_.Playing(w.steps)) {
            rt_.Move(w.steps, w.pos, {});
            rt_.Set(w.steps, kSurface, footstep_surface(0xFFu, w.pos));
            rt_.Raise(w.steps, kLand);
        }
        // Cloth and gear of those right next to you.
        if (w.distance < 12.0f && dressed < 4) {
            ++dressed;
            if (w.cloth == 0u || !rt_.Playing(w.cloth)) {
                TcPlay p;
                p.asset = cloth;
                p.pos = {w.pos.x, w.pos.y + 1.0f, w.pos.z};
                p.occlusion = blocked(p.pos);
                p.tag = kWorldTag;
                w.cloth = rt_.Start(p);
            }
            rt_.Move(w.cloth, {w.pos.x, w.pos.y + 1.0f, w.pos.z}, {});
            rt_.Set(w.cloth, kSpeed, w.speed);
            if (w.over && !was->over) rt_.Raise(w.cloth, kVault);
            if (w.pose != was->pose) {
                rt_.Set(w.cloth, kNewPose, static_cast<float>(w.pose));
                if (w.pose == 2u && w.speed > 4.0f) rt_.Raise(w.cloth, kSlide);
                else rt_.Raise(w.cloth, kPoseChange);
            }
        } else if (w.cloth != 0u) {
            rt_.Kill(w.cloth, 0.2f);
            w.cloth = 0u;
        }
    }
    for (Walker& b : walkers_before_) {
        if (b.seen) continue;
        rt_.Finish(b.steps);
        rt_.Kill(b.cloth, 0.2f);
    }
}

void TcMetroAudio::bounce(const Vec3& pos, uint8_t surface, float speed) {
    if (distance(pos) > 35.0f) return;
    const float s = footstep_surface(surface, pos);
    const char* on = s == 1.0f || s == 15.0f ? "handgrenade_bounce_tarmac" : s == 5.0f || s == 6.0f ? "handgrenade_bounce_metal"
        : s == 2.0f || s == 3.0f ? "handgrenade_bounce_grass" : s == 8.0f ? "hand_grenade_water"
        : s == 9.0f ? "hand_grenade_wood" : "handgrenade_bounce_dirt";
    play(lib_.Find(std::string("sound/maoism/special_objects/hand_grenade/") + on), pos, 0.0f, uniform(0.95f, 1.05f), 0.0f, 0u,
         {{kAmplitude, std::clamp(speed / 9.0f, 0.15f, 1.0f)}});
}

// Tiles, planks and tins that come down, tumble and scrape along: TC has a recording of the hit and one of the scraping
// for every pair of materials, mixed by how fast the piece is.
void TcMetroAudio::rattle(const RenderFrameData& f) {
    constexpr size_t kMost = 12u;
    constexpr float kLeast = 0.8f;                          // m/s, below that it only settles
    const auto told_of_hits = [&](int32_t asset) {          // the others play their hit once, at the start
        const TcSoundAsset& a = lib_.assets[static_cast<size_t>(asset)];
        const int32_t patch = a.kind == TcSoundAsset::Config ? lib_.configs[static_cast<size_t>(a.index)].patch : a.kind == TcSoundAsset::Patch ? a.index : -1;
        if (patch < 0) return false;
        const auto& in = lib_.patches[static_cast<size_t>(patch)].graph.inputs;
        return std::any_of(in.begin(), in.end(), [](const auto& i) { return i.kind == 0u && i.name == kSpeed; });
    };
    std::vector<std::pair<float, const TcLooseTouch*>> touches;
    for (const TcLooseTouch& t : f.loose_touches) touches.emplace_back(distance(t.pos), &t);
    std::sort(touches.begin(), touches.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (auto& [id, r] : rattles_) r.slides = false;
    for (const auto& [d, t] : touches) {
        auto it = rattles_.find(t->id);
        if (it != rattles_.end() && it->second.once && t->hit > 2.0f * kLeast && now_ - it->second.born > 0.3) {
            rt_.Kill(it->second.handle, 0.1f);
            rattles_.erase(it);
            it = rattles_.end();
        }
        const bool begins = it == rattles_.end();
        if (begins) {
            const int32_t asset = lib_.FindHash(t->sound);
            if (asset < 0 || rattles_.size() >= kMost || t->hit < kLeast) continue;
            const uint32_t h = play(asset, t->pos, 0.0f, uniform(0.94f, 1.06f), 0.0f, 0u, {{kSpeed, 0.0f}});
            if (h == 0u) continue;
            it = rattles_.emplace(t->id, Rattle{h, now_}).first;
            it->second.once = !told_of_hits(asset);
        }
        Rattle& r = it->second;
        r.until = now_ + 0.4;
        r.pos = t->pos;
        r.hit = std::max(r.hit, t->hit);
        r.slides = true;
        rt_.Move(r.handle, r.pos, {begins ? std::max(t->hit, t->slide) : t->slide, 0.0f, 0.0f});
    }
    for (auto it = rattles_.begin(); it != rattles_.end();) {
        Rattle& r = it->second;
        if (now_ > r.until) {
            rt_.Kill(r.handle, 0.15f);
            it = rattles_.erase(it);
            continue;
        }
        if (!r.slides) rt_.Move(r.handle, r.pos, {});       // in the air
        // The patch plays the hit when its speed changes, so it has to have run for a moment before
        if (r.hit >= kLeast && now_ - r.born > 0.025) {
            rt_.Set(r.handle, kSpeed, std::min(r.hit, 6.0f) * uniform(0.95f, 1.05f));
            r.hit = 0.0f;
        }
        ++it;
    }
}

void TcMetroAudio::grenades(const RenderFrameData& f, float dt) {
    if (now_ - last_bounce_ < 60.0) return;                 // the simulation reports how they bounce
    for (Thrown& t : thrown_) t.seen = false;
    std::vector<Thrown> next;
    for (const Vec3& p : f.active_grenades) {
        Thrown n;
        n.pos = p;
        Thrown* was = nullptr;
        float best = 1.2f;
        for (Thrown& t : thrown_) {
            if (t.seen) continue;
            const float d = len(sub({t.pos.x + t.vel.x * dt, t.pos.y + t.vel.y * dt, t.pos.z + t.vel.z * dt}, p));
            if (d < best) { best = d; was = &t; }
        }
        if (was && dt > 0.0005f) {
            was->seen = true;
            n.vel = {(p.x - was->pos.x) / dt, (p.y - was->pos.y) / dt, (p.z - was->pos.z) / dt};
            n.quiet_until = was->quiet_until;
            const float kick = len(sub(n.vel, was->vel));
            // Gravity alone changes the speed by a fraction of this.
            if (len(was->vel) > 0.5f && kick > 2.2f && now_ > n.quiet_until && distance(p) < 35.0f) {
                n.quiet_until = now_ + 0.09;
                bounce(p, 0xFFu, kick);
            }
        }
        next.push_back(n);
    }
    thrown_ = std::move(next);
}

void TcMetroAudio::talk(const RenderFrameData& f) {
    const PlayerHudState& hud = f.hud;
    if (!f.voices.empty()) last_voices_ = now_;
    if (!f.announcements.empty()) last_announce_ = now_;
    // The nearest first, so that they get the free voices.
    std::vector<std::pair<float, const TcVoiceEvent*>> list;
    for (const TcVoiceEvent& v : f.voices) list.emplace_back(v.by_player || v.radio ? 0.0f : distance(v.pos), &v);
    std::sort(list.begin(), list.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (const auto& [d, v] : list) {
        if (d > 90.0f) break;
        if (v->line == TcVoice::Death && in_scene(v->pos, &Scene::cry)) continue;
        if (voices_->Say(*v, d, v->by_player || v->radio ? 0.0f : blocked({v->pos.x, v->pos.y + 1.5f, v->pos.z}))) ++counts_.voices;
    }
    for (TcAnnounceEvent a : f.announcements) {
        if (hud.tc.side != 0u) { // one of four sides: the commander of its army speaks for it
            if (a.team != hud.tc.side) continue;
            a.team = hud.player_team;
        }
        voices_->Announce(a, hud.player_team, hud.rush_active);
        ++counts_.announcements;
    }
}

// ---- What the older parts of the simulation report ----

bool TcMetroAudio::event(const AudioEvent& e, const RenderFrameData& f) {
    const PlayerHudState& hud = f.hud;
    const uint8_t team = e.team != 0u ? e.team : hud.player_team;
    const std::string_view name = e.sound_name;
    const bool heavy = e.barrel == static_cast<uint8_t>(BarrelAttachment::HeavyBarrel);
    const auto own_shot = [&](uint8_t weapon, int held, bool silenced) {
        const GunSound* s = gun_sound(weapon, static_cast<uint8_t>(held), team, e.primary_weapon_id);
        if (!s) return false;
        Gun& g = own_[held];
        fire(g, *s, silenced, true, ears_, 0.0f, 0.0f, heavy);
        return true;
    };
    // Shots of others that arrive this way: one gun per place.
    const auto other_shot = [&](uint8_t weapon, uint8_t held, bool silenced) {
        if (now_ - last_shots_ < 5.0) return true;
        const float d = distance(e.pos);
        const GunSound* s = gun_sound(weapon, held, team, e.primary_weapon_id);
        if (!s || d > 420.0f) return true;
        prepare_gun(s, silenced, false);
        Gun& g = guns_[gun_at(e.pos, f)];
        g.distance = d;
        g.far_away = d > kNearGuns;
        fire(g, *s, silenced, false, e.pos, blocked(e.pos), d / kSound, false);
        return true;
    };

    switch (e.type) {
        case SoundEventType::RifleShot:
        case SoundEventType::MgShot:
        case SoundEventType::SniperShot: {
            if (!name.empty() && name != "rifle" && name != "mg" && name != "sniper") break;
            if (e.is_player && hud.tc.wheel.on) return true; // wheel_shot() has it
            uint8_t w = e.primary_weapon_id;
            if (w == 0u) {
                const KitId k = e.is_player ? hud.kit : e.type == SoundEventType::MgShot ? KitId::Support
                    : e.type == SoundEventType::SniperShot ? KitId::Sniper : KitId::Assault;
                w = static_cast<uint8_t>(TcDefaultPrimary(k, team));
            }
            return e.is_player ? own_shot(w, 0, e.silenced != 0u) : other_shot(w, 0u, e.silenced != 0u);
        }
        case SoundEventType::StealthHeliCannon:
            if (now_ - last_wheels_ < 5.0) return true;
            break;
        case SoundEventType::InterceptorTurbo: // part of the motor
            if (hud.tc.wheel.on) return true;
            break;
        case SoundEventType::RocketLaunch: {
            if (name == "sam_launch") return false;
            if (name == "tank_cannon" || (e.is_player && hud.tc.wheel.on)) return now_ - last_wheels_ < 5.0;
            if (!e.is_player) return other_shot(static_cast<uint8_t>(e.gadget_id), 2u, false);
            own_shot(static_cast<uint8_t>(e.gadget_id), 2, false);
            if (!flights_known_) {
                rockets_.push_back({f.camera_pos, {f.camera_fwd.x * 90.0f, f.camera_fwd.y * 90.0f, f.camera_fwd.z * 90.0f}, 0u, now_ + 4.0});
            }
            return true;
        }
        case SoundEventType::Explosion:
            explosion(e.pos, "sound/explosions/modularmodel/explosion_handgrenade", e.pitch <= 0.72f, e.is_player);
            return true;
        case SoundEventType::Hitmarker:
            // TC has no click for a hit; you hear the bullet hit the body.
            if (now_ - last_impacts_ > 5.0 && now_ - flesh_at_ > 0.05 && e.volume > 0.9f) {
                flesh_at_ = now_;
                play_own(find("sound/bullet_craft/bullet_impacts/generic/bullet_impact_soldier"), -8.0f, uniform(0.96f, 1.04f));
            }
            return true;
        case SoundEventType::KillConfirm:
        case SoundEventType::HeadshotKill:
            play_own(find(e.type == SoundEventType::HeadshotKill ? "sound/ui/hud/ui_hud_killmessage_headshot" : "sound/ui/hud/ui_hud_killmessage"));
            ++counts_.ui;
            return true;
        case SoundEventType::GrenadeThrow: {
            if (!e.is_player && distance(e.pos) > 12.0f) return true;
            const int32_t a = find("sound/weapons/handheld/m67/m67");
            const uint32_t h = e.is_player ? play_own(a, 0.0f, 1.0f, kStartFire) : play(a, e.pos, 0.0f, 1.0f, 0.0f, kStartFire);
            rt_.Raise(h, kStopFire, 0.2f);
            return true;
        }
        case SoundEventType::RadioCallout: {
            if (now_ - last_announce_ < 60.0 || now_ - last_voices_ < 30.0) return true;
            Radio(e.sound_name, hud);
            return true;
        }
        case SoundEventType::PlayerHitImpact:
            play_own(find("sound/bullet_craft/bullet_impacts/bullet_impact_1pplayer"), 0.0f, uniform(0.97f, 1.03f));
            return true;
        case SoundEventType::BulletWhiz:
            if (now_ - last_shots_ > 2.0 && now_ >= next_flyby_) {
                next_flyby_ = now_ + 0.05;
                play(find("sound/bullet_craft/bullet_flybys/bullet_flyby_556"), e.pos);
                ++counts_.flybys;
            }
            return true;
        case SoundEventType::BodyFallThud:
            last_thud_ = now_;
            if (in_scene(e.pos, &Scene::fall)) return true;
            play(find("sound/maoism/special_objects/soldier_body/soldier_ragdoll_and_weapon_drop_mp"), e.pos, 0.0f, uniform(0.95f, 1.05f), 0.0f, 0u,
                 {{kSurface, footstep_surface(e.tc_surface, e.pos)}});
            return true;
        case SoundEventType::MedicRevive:
            if (e.is_player && distance(e.pos) < 4.0f) play_own(find("sound/character/fx/revived_1p"));
            return true;
        case SoundEventType::CustomSound: break;
        default: return false;
    }

    // By name.
    if (starts(name, "step_") || starts(name, "scuff_")) {
        if (!e.is_player) return true;                      // soldiers() hears them all
        if (name == "step_ladder") {
            own_left_ = !own_left_;
            if (own_steps_) rt_.Raise(own_steps_, own_left_ ? kLadderA : kLadderB);
            return true;
        }
        if (starts(name, "scuff_")) {
            if (own_steps_) rt_.Raise(own_steps_, kScuff);
        } else if (fall_speed_ > 3.0f && own_steps_) {
            rt_.Set(own_steps_, kSurface, footstep_surface(e.tc_surface, e.pos));
            rt_.Raise(own_steps_, kLand);
            fall_speed_ = 0.0f;
        } else {
            own_step(e, hud);
        }
        return true;
    }
    if (name == "stance_change" || name == "prone_drop" || name == "sprint_to_prone" || name == "vault_mantle" || name == "jump") {
        if (!e.is_player || own_cloth_ == 0u) return true;
        if (name == "vault_mantle") {
            rt_.Raise(own_cloth_, kVault);
        } else if (name == "sprint_to_prone") {
            rt_.Raise(own_cloth_, kSlide);
        } else if (name == "jump") {
            rt_.Raise(own_cloth_, kJump);
        } else {
            rt_.Set(own_cloth_, kNewPose, name == "prone_drop" ? 2.0f : hud.crouched ? 1.0f : 0.0f);
            rt_.Raise(own_cloth_, kPoseChange);
        }
        return true;
    }
    if (name == "prone_crawl") { if (e.is_player) own_step(e, hud); return true; }
    if (name == "prone_cloth" || name == "gear_run" || name == "gear_sprint" || name == "reload_short" || name == "reload_long") return true;
    if (starts(name, "reload")) {
        if (!e.is_player) { other_reload(e, team, f); return true; }
        const int held = e.gadget_id == static_cast<uint8_t>(KitGadgetId::M9Sidearm) ? 1 : name == "reload_at" ? 2 : 0;
        const uint8_t what = held == 0 ? e.primary_weapon_id : held == 1 ? sidearm_of(e, hud) : e.gadget_id;
        Gun& g = hold_own(what, held, team, hud.weapon_suppressed && held == 0, e.primary_weapon_id);
        rt_.Set(g.handle, kShortReload, e.is_reload_empty ? 0.0f : 1.0f);
        rt_.Raise(g.handle, kReload);
        return true;
    }
    if (name == "weapon_deploy" || name == "pistol_deploy" || name == "knife_deploy" || name == "gadget_deploy") {
        if (!e.is_player) return true;
        put_away();
        const KitGadgetId id = name == "knife_deploy" ? KitGadgetId::Knife : static_cast<KitGadgetId>(e.gadget_id);
        const bool fires = name == "gadget_deploy" && id != KitGadgetId::None && firing_gadget(id, team) != ExtraCount;
        if (name == "weapon_deploy" || name == "pistol_deploy" || fires) {
            own_held_ = name == "pistol_deploy" ? 1 : fires ? 2 : 0;
            if (own_held_ == 1) own_sidearm_ = sidearm_of(e, hud);
            if (fires) {
                own_gadget_ = static_cast<uint8_t>(id);
                own_under_ = e.primary_weapon_id;
            }
            handled_[0] = -10.0;
            handle_own(hud, 0);
            return true;
        }
        const char* g = gadget_patch(id, team);
        if (!g && e.gadget_id == 0u) g = "m67/m67";
        own_held_ = 3;
        if (g) own_tool_ = play_own(lib_.Find(kHand + g), 0.0f, 1.0f, kHandling, {{kActionType, 0.0f}});
        return true;
    }
    if (name == "sniper_bolt") {
        rt_.Raise(own_[0].handle, kBolt);
        return true;
    }
    if (name == "trigger_click" || name == "weapon_dry_fire") { if (e.is_player) handle_own(hud, 2); return true; }
    if (name == "weapon_zoom") { if (e.is_player) handle_own(hud, 1); return true; }
    if (name == "attach_bipod_deploy" || name == "attach_bipod_undeploy") {
        if (e.is_player) handle_own(hud, name == "attach_bipod_deploy" ? 3 : 4);
        return true;
    }
    if (name == "attach_light_toggle") {
        // Lamp, laser and fire selector send the same name; player() sees on the HUD which of them it was.
        if (e.gadget_id == static_cast<uint8_t>(KitGadgetId::Mortar)) {
            play_own(find("sound/weapons/handheld/mortar/weapon_mortar_deployable"), -3.0f, 1.0f, kHandling);
        }
        return true;
    }
    if (name == "parachute_open") return true;              // in_the_air() sees it on the HUD
    if (name == "grenade_bounce") {
        last_bounce_ = now_;
        bounce(e.pos, e.tc_surface, e.volume / 0.12f);     // the simulation sends 0.12 for each metre per second
        return true;
    }
    if (name == "pistol_m9") {
        const uint8_t which = sidearm_of(e, hud);
        return e.is_player ? own_shot(which, 1, e.silenced != 0u) : other_shot(which, 1u, e.silenced != 0u);
    }
    if (name == "rifle_suppressed" || name == "sniper_suppressed") {
        const uint8_t w = e.primary_weapon_id ? e.primary_weapon_id : static_cast<uint8_t>(TcDefaultPrimary(hud.kit, team));
        return e.is_player ? own_shot(w, 0, true) : other_shot(w, 0u, true);
    }
    if (name == "m320_fire") {
        KitGadgetId g = static_cast<KitGadgetId>(e.gadget_id);
        if (g == KitGadgetId::None || firing_gadget(g, team) == ExtraCount) g = KitGadgetId::M320GrenadeLauncher;
        return e.is_player ? own_shot(static_cast<uint8_t>(g), 2, false) : other_shot(static_cast<uint8_t>(g), 2u, false);
    }
    if (name == "knife_slash") {
        const int32_t a = find("sound/weapons/handheld/knife/knife");
        if (e.is_player) play_own(a, 0.0f, uniform(0.96f, 1.04f), kMelee);
        else if (distance(e.pos) < 15.0f) play(a, e.pos, 0.0f, uniform(0.96f, 1.04f), 0.0f, kMelee);
        return true;
    }
    if (name == "knife_hit") {
        if (now_ - knife_at_ > 0.15) {                      // else it came as an impact as well
            TcImpactEvent hit;
            hit.pos = e.pos;
            hit.surface = e.tc_surface < static_cast<uint8_t>(TcSurface::Count) ? static_cast<TcSurface>(e.tc_surface) : TcSurface::Flesh;
            hit.kind = TcImpactKind::Knife;
            hit.by_player = e.is_player;
            impact(hit, distance(e.pos));
        }
        return true;
    }
    if (name == "explosion" || name == "explosion_heavy") {
        explosion(e.pos, "sound/explosions/modularmodel/explosion_40mm_riflegrenade", false, e.is_player);
        return true;
    }
    if (name == "explosion_c4" || name == "mcom_destroy") {
        explosion(e.pos, "sound/explosions/modularmodel/explosion_c4", name == "mcom_destroy", e.is_player);
        return true;
    }
    if (name == "concrete_collapse") {
        const bool had = std::any_of(played_now_.begin(), played_now_.end(), [&](const auto& p) { return len(sub(p.second, e.pos)) < 4.0f; });
        if (!had) play(find(e.volume > 0.8f ? "sound/destruction/concrete/concrete_destruction_l" : "sound/destruction/concrete/concrete_destruction_m"), e.pos);
        return true;
    }
    if (name == "wood_break") {
        const bool had = std::any_of(played_now_.begin(), played_now_.end(), [&](const auto& p) { return len(sub(p.second, e.pos)) < 3.0f; });
        if (!had) play(find("sound/explosions/particle_tails_2/wood/wood_particle_tail_l"), e.pos);
        return true;
    }
    if (starts(name, "mcom_") || starts(name, "player_hit_") || name == "player_injured" || starts(name, "getting_killed")) {
        if (name == "player_hit_blast") ring_ears();
        return true;                                        // rush() and player() follow the state itself
    }
    if (name == "defib_zap") {
        const int32_t a = find("sound/weapons/handheld/defibrillator/defibrillator_fire");
        // Among a thousand soldiers there is always a medic at work. The one who helps the player is heard in any case.
        const float d = distance(e.pos);
        if (!e.is_player && d > 2.5f && d < 12.0f && blocked(e.pos) < 0.5f) {
            if (now_ - shocked_ < 3.0) return true;
            shocked_ = now_;
        }
        if (e.is_player) play_own(a, 0.0f, 1.0f, kMelee); else play(a, e.pos, 0.0f, 1.0f, 0.0f, kMelee);
        return true;
    }
    if (starts(name, "repair_torch_")) {
        // The flame burns as long as the trigger is held. What it works on sounds along: a machine that is mended, or whatever
        // of the other side comes apart.
        const uint32_t who = e.is_player ? 0u : torch_of(e);
        loop(TcName("loop/torch") ^ who, find("sound/weapons/handheld/repairtool/repairtool"), e.pos, e.is_player, 0.3f, kStartFire, kStopFire);
        const bool cuts = name == "repair_torch_cuts" || (e.is_player && f.tactical_beam.repair_torch_damaging_enemy);
        if (cuts) loop(TcName("loop/sabotage") ^ who, find("sound/weapons/handheld/repairtool/repairtool_sabotage"), e.pos, false, 0.3f);
        else if (name == "repair_torch_mends") loop(TcName("loop/mending") ^ who, find("sound/weapons/handheld/repairtool/repairtool_repair"), e.pos, false, 0.3f);
        return true;
    }
    if (name == "mortar_fire") {
        // The shell slides down the tube before the charge goes off (the Shot's SpawnDelay in TC's m224_deployed).
        const int32_t a = find("sound/weapons/handheld/mortar/weapon_mp_m224_mortar");
        const uint32_t h = e.is_player ? play_own(a, 0.0f, 1.0f, kStartFire) : play(a, e.pos, 0.0f, 1.0f, 0.0f, kStartFire);
        rt_.Raise(h, kShot, std::max(0.05f, sim::GetTcGadgetSpec(KitGadgetId::Mortar).slides_s));
        return true;
    }
    if (name == "tugs_beep") {
        // The box itself beeps as long as it lies there (machines()).
        for (const auto& [k, l] : loops_) if (l.asset == find("sound/weapons/handheld/tugs/tugs_object") && len(sub(l.pos, e.pos)) < 2.0f) return true;
        loop(TcName("loop/tugs_beep"), find("sound/weapons/handheld/tugs/tugs_object"), e.pos, false, 2.4f);
        return true;
    }
    if (name == "soflam_lock") {
        const int32_t a = find("sound/weapons/handheld/soflam/gadget_soflam_targeting");
        if (e.is_player) play_own(a, 0.0f, 1.0f, kLockOn); else play(a, e.pos, 0.0f, 1.0f, 0.0f, kLockOn);
        return true;
    }
    if (name == "gadget_plant") {
        const char* g = gadget_patch(static_cast<KitGadgetId>(e.gadget_id), team);
        const int32_t a = g ? lib_.Find(kHand + g) : -1;
        if (e.is_player) play_own(a, 0.0f, 1.0f, kStartFire); else play(a, e.pos, 0.0f, 1.0f, 0.0f, kStartFire);
        return true;
    }
    if (name == "c4_plant" || name == "at_mine_plant" || name == "claymore_plant" || name == "bag_drop" || name == "c4_detonator") {
        const KitGadgetId g = name == "at_mine_plant" ? KitGadgetId::AtMine : name == "claymore_plant" ? KitGadgetId::Claymore
            : name == "bag_drop" ? KitGadgetId::MedkitBag : KitGadgetId::C4Explosive;
        const int32_t a = lib_.Find(kHand + gadget_patch(g, team));
        std::vector<std::pair<uint32_t, float>> params;
        if (name == "c4_detonator") params.emplace_back(kSecondTrigger, 1.0f);
        if (e.is_player) play_own(a, 0.0f, 1.0f, kStartFire, params); else play(a, e.pos, 0.0f, 1.0f, 0.0f, kStartFire, params);
        if (name == "bag_drop") play(find("sound/maoism/special_objects/ammo_medic_bag/ammo_medic_bag_collision"), e.pos, 0.0f, 1.0f, 0.55f);
        return true;
    }
    return false;
}

void TcMetroAudio::Radio(const std::string& name, const PlayerHudState& hud) {
    const bool attack = hud.tc.attackers == 0u ? hud.player_team == 1u : hud.tc.attackers == hud.player_team;
    TcAnnounceEvent a;
    a.team = hud.player_team;
    if (name == "radio_flag_captured") a.line = TcAnnounce::FlagCaptured;
    else if (name == "radio_flag_lost") a.line = TcAnnounce::FlagLost;
    else if (name == "radio_victory") a.line = TcAnnounce::Victory;
    else if (name == "radio_defeat") a.line = TcAnnounce::Defeat;
    else if (name == "radio_mcom_armed") a.line = attack ? TcAnnounce::McomArmedByUs : TcAnnounce::McomArmedByThem;
    else if (name == "radio_mcom_defused") a.line = attack ? TcAnnounce::McomDisarmedByThem : TcAnnounce::McomDisarmedByUs;
    else if (name == "radio_mcom_destroyed") a.line = attack ? TcAnnounce::McomDestroyedByUs : TcAnnounce::McomDestroyedByThem;
    else if (name == "radio_mcom_sector") a.line = attack ? TcAnnounce::AdvanceToNextBase : TcAnnounce::FallBackToNextBase;
    else {
        TcVoiceEvent v;
        v.team = hud.player_team;
        v.by_player = true;
        v.pos = ears_;
        v.line = name == "radio_frag_out" ? TcVoice::ThrowGrenade : TcVoice::SpotInfantry;
        if (voices_->Say(v, 0.0f, 0.0f)) ++counts_.voices;
        return;
    }
    voices_->Announce(a, hud.player_team, hud.rush_active);
    ++counts_.announcements;
}

// ---- The player, the match and the interface ----

void TcMetroAudio::set_state(int32_t state, bool on) {
    if (state < 0 || states_[static_cast<size_t>(state)] == on) return;
    states_[static_cast<size_t>(state)] = on;
    rt_.SetState(state, on);
}

void TcMetroAudio::sound_states(const RenderFrameData& f, AppScreen screen) {
    const PlayerHudState& h = f.hud;
    const bool playing = screen == AppScreen::Playing || screen == AppScreen::PauseMenu;
    const bool over = screen == AppScreen::RoundEnd || h.round_over;
    const bool down = h.tc.active ? h.tc.life == TcLifeState::ManDown || h.tc.life == TcLifeState::ReviveOffered : h.waiting_for_medic && !h.player_alive;
    const bool alive = h.player_alive && !h.free_cam;
    const float hp = h.max_hp > 0.0f ? h.hp / h.max_hp : 1.0f;
    set_state(lib_.FindState("Menu"), screen == AppScreen::DeployScreen && !over);
    set_state(lib_.FindState("EOR"), over);
    set_state(lib_.FindState("ManDown"), down && !over && screen != AppScreen::DeployScreen);
    set_state(lib_.FindState("Dead"), !down && !over && !h.player_alive && (screen == AppScreen::DeathCam || playing));
    const int32_t low = lib_.FindState("LowHealth"), sup = lib_.FindState("Supression");
    const auto was = [&](int32_t s) { return s >= 0 && states_[static_cast<size_t>(s)]; };
    set_state(low, alive && playing && hp < h.tc.low_health01);
    set_state(sup, alive && playing && h.suppression > (was(sup) ? 0.15f : 0.4f));
    set_state(lib_.FindState("Leaving_Area"), alive && playing && h.tc.out_of_bounds_sec >= 0.0f);
}

void TcMetroAudio::player(const RenderFrameData& f, AppScreen screen) {
    const PlayerHudState& h = f.hud;
    const bool alive = h.player_alive && !h.free_cam && screen != AppScreen::DeployScreen && screen != AppScreen::RoundEnd;
    fall_speed_ = std::max(fall_speed_ * 0.9f, -ears_vel_.y);
    if (!alive && was_alive_) put_away();
    if (alive && !was_alive_) {
        alive_since_ = now_;
        hp_ = h.hp;
        ammo_total_ = h.primary_ammo + h.primary_reserve;
        primary_ = h.primary_weapon_id;
    }
    if (h.primary_weapon_id != 0u) prepare_gun(gun_sound(h.primary_weapon_id, 0u, h.player_team), h.weapon_suppressed, false);
    prepare_gun(gun_sound(sidearm_of(h), 1u, h.player_team), false, false);
    for (const KitGadgetId g : {h.gadget1_id, h.gadget2_id, h.gadget3_id}) {
        if (g == KitGadgetId::None || firing_gadget(g, h.player_team) == ExtraCount) continue;
        for (const uint8_t under : {uint8_t(0), static_cast<uint8_t>(h.primary_weapon_id)}) prepare_gun(gun_sound(static_cast<uint8_t>(g), 2u, h.player_team, under), false, false);
    }
    in_the_air(h, alive);

    // The cloth and gear of your own movement.
    if (alive) {
        if (own_cloth_ == 0u || !rt_.Playing(own_cloth_)) {
            TcPlay p;
            p.asset = find("sound/character/soldier_movement_sounds_mp");
            p.at_ears = true;
            p.tag = kWorldTag;
            p.params = {{kFirstPerson, 1.0f}};
            own_cloth_ = rt_.Start(p);
        }
        rt_.Set(own_cloth_, kSpeed, std::min(9.0f, std::sqrt(ears_vel_.x * ears_vel_.x + ears_vel_.z * ears_vel_.z)));
    } else if (own_cloth_ != 0u) {
        rt_.Kill(own_cloth_, 0.2f);
        own_cloth_ = 0u;
    }

    if (alive && now_ - alive_since_ > 0.4) {
        if (h.ads_active != was_ads_ && h.reload_progress <= 0.0f) handle_own(h, 1);
        if (h.bipod_deployed != was_bipod_) handle_own(h, h.bipod_deployed ? 3 : 4);
        if ((h.laser_sight_on || h.tc.light_on) != was_light_ && h.active_slot == slot_) handle_own(h, 5); // not by changing guns
        if (static_cast<uint8_t>(h.tc.fire_mode) != fire_mode_ && h.primary_weapon_id == primary_ && h.active_slot == slot_) handle_own(h, 6);
        // A reload that was broken off.
        if (was_reloading_ && h.reload_progress <= 0.0f && reload_01_ < 0.85f && own_held_ < 3) rt_.Raise(own_[own_held_].handle, kReloadStop);
        // The seeker of a guided rocket hums while it locks on.
        const bool seeks = own_held_ == 2 && h.tc.lock01 > 0.0f;
        if (seeks || lock_ > 0.0f) {
            Gun& g = own_[2];
            if (seeks && lock_ <= 0.0f) rt_.Raise(g.handle, kLockOn);
            rt_.Set(g.handle, kLockProgress, seeks ? h.tc.lock01 : 0.0f);
            lock_ = seeks ? h.tc.lock01 : 0.0f;
        }

        // Health: a tick when it drops, a chime when it is back.
        if (health_ == 0u || !rt_.Playing(health_)) {
            TcPlay p;
            p.asset = find("sound/ui/hud/ui_hud_player_full_health");
            p.at_ears = true;
            p.keep = true;
            p.event = TcPlay::kNoEvent;
            p.tag = kUiTag;
            p.params = {{kHealthOn, 1.0f}};
            health_ = rt_.Start(p);
        }
        if (h.hp < hp_ - 0.5f) {
            hurt_ = true;
            rt_.Raise(health_, kOnDamage);
        } else if (hurt_ && h.hp >= h.max_hp - 0.5f) {
            hurt_ = false;
            rt_.Raise(health_, kOnFullHealth);
        }

        // Holding the breath behind a scope.
        const float breath = h.tc.breath01;
        const bool holding = h.ads_active && breath < breath_ - 0.0005f;
        if (holding != breathing_in_ && (holding || breath > breath_ + 0.0005f || !h.ads_active)) {
            breathing_in_ = holding;
            play_own(find("sound/character/fx/breathcontrol"), 0.0f, 1.0f, holding ? kBreatheIn : kBreatheOut);
        }

        // Ammunition and kits picked up.
        const int32_t total = h.primary_ammo + h.primary_reserve;
        if (h.primary_weapon_id != primary_ && now_ - alive_since_ > 1.5) {
            play_own(find("sound/ui/hud/ui_hud_pickupweapon"));
        } else if (total > ammo_total_ && h.primary_weapon_id == primary_ && h.reload_progress <= 0.0f && !was_reloading_) {
            play_own(find("sound/ui/hud/ui_hud_pickupammo"));
        }
        ammo_total_ = total;
        primary_ = h.primary_weapon_id;
    }
    hp_ = h.hp;
    breath_ = h.tc.breath01;
    was_alive_ = alive;
    was_ads_ = h.ads_active;
    was_bipod_ = h.bipod_deployed;
    was_light_ = h.laser_sight_on || h.tc.light_on;
    fire_mode_ = static_cast<uint8_t>(h.tc.fire_mode);
    slot_ = h.active_slot;
    was_reloading_ = h.reload_progress > 0.0f;
    if (was_reloading_) reload_01_ = h.reload_progress;
    // Marked too often: a burst of static instead of the word
    if (h.tc.spot_denied && now_ > squelch_until_) {
        squelch_until_ = now_ + 0.45;
        squelch_ = play_own(find("sound/ui/gameplay/hud_spotoverheat_squelch"));
    } else if (squelch_ != 0u && now_ > squelch_until_) {
        rt_.Kill(squelch_, 0.05f);
        squelch_ = 0u;
    }

    const bool outside = alive && h.tc.out_of_bounds_sec >= 0.0f;
    if (outside && bounds_ == 0u) bounds_ = play_own(find("sound/ui/outside_boundaries_01"));
    else if (!outside && bounds_ != 0u) { rt_.Stop(bounds_); bounds_ = 0u; }
}

// From the sky or off a roof: the wind of the free fall, the canopy that opens, the flutter under it.
void TcMetroAudio::in_the_air(const PlayerHudState& h, bool alive) {
    const int state = !alive ? 0 : h.parachuting ? 2 : h.can_deploy_parachute ? 1 : 0;
    if (state != 0 && (air_ == 0u || !rt_.Playing(air_))) {
        TcPlay p;
        p.asset = find("sound/character/equipment/parachute_and_freefall");
        p.at_ears = true;
        p.keep = true;
        p.event = TcPlay::kNoEvent;
        p.tag = kWorldTag;
        air_ = rt_.Start(p);
        air_state_ = 0;
    }
    if (air_ == 0u) return;
    if (state != air_state_) {
        if (state != 0) rt_.Raise(air_, state == 1 ? kFallBegin : kChuteBegin);
        else rt_.Raise(air_, air_state_ == 2 ? kChuteEnd : kFallEnd);
        air_state_ = state;
        air_ended_ = now_;
    }
    rt_.Move(air_, ears_, ears_vel_);                       // the wind grows with the speed
    if (state == 0 && now_ - air_ended_ > 4.0) { rt_.Finish(air_); air_ = 0u; }
}

// Gadgets with a motor or a voice of their own, and shells that fall out of the sky.
void TcMetroAudio::machines(const RenderFrameData& f) {
    const TcRemoteView view = f.hud.tc.remote;
    const auto engine = [&](bool flies, uint32_t id, const Vec3& at, bool own, float speed) {
        const uint32_t key = TcName(flies ? "loop/mav" : "loop/robot") ^ id;
        const uint32_t h = loop(key, find(flies ? "sound/vehicles/air/mav/mav" : "sound/vehicles/land/eod_bot/eod_bot"), at, own, 0.25f);
        if (h == 0u) return;
        loops_[key].rolls = !flies;
        loops_[key].fades = flies;
        rt_.Set(h, kVelocity, speed);
        rt_.Set(h, kThrottle, std::min(1.0f, speed));
        rt_.Set(h, kLoad, std::min(1.0f, speed));
        if (!flies) return;
        rt_.Set(h, kMotorOn, 1.0f);
        rt_.Set(h, kInside, own ? 1.0f : 0.0f);
    };
    const float own_speed = std::min(30.0f, len(ears_vel_));
    // The MAV carries the sensor of a T-UGS, and that one beeps in flight as well.
    const auto beeps = [&](uint32_t id, const Vec3& at) { loop(TcName("loop/tugs") ^ id, find("sound/weapons/handheld/tugs/tugs_object"), at, false, 0.5f); };
    if (view == TcRemoteView::Mav) { engine(true, 0u, f.camera_pos, true, own_speed); beeps(0u, f.camera_pos); } // the one somebody looks out of is not in the list
    if (view == TcRemoteView::EodBot && len(sub(f.camera_pos, last_ears_)) > 0.004f) engine(false, 0u, f.camera_pos, true, own_speed);
    if (view == TcRemoteView::Soflam && f.hud.tc.lock01 > 0.0f) {
        const uint32_t h = loop(TcName("loop/laser"), find("sound/weapons/vehicles/laserdesignator/weapon_vehicle_laserdesignator"), f.camera_pos, true, 0.2f, kLockOn);
        rt_.Set(h, kLockProgress, f.hud.tc.lock01);
    }
    last_ears_ = f.camera_pos;
    for (const LooseThing& t : f.things) {
        const Vec3 at{t.world.m[3][0], t.world.m[3][1], t.world.m[3][2]};
        const float d = distance(at);
        switch (static_cast<KitGadgetId>(t.gadget)) {
        case KitGadgetId::Mortar:
            if ((t.id & 0x60000000u) == 0x20000000u && d < 230.0f) {
                // It falls nearly as fast as its whistle travels: the sound starts at once, or it would arrive after the shell.
                const uint32_t key = TcName("loop/shell") ^ t.id;
                const int32_t whistle = find("sound/weapons/handheld/mortar/mortar_projectile_mp");
                if (loops_[key].handle == 0u) loops_[key].handle = play(whistle, at, 0.0f, 1.0f, -d / kSound);
                loop(key, whistle, at, false, 0.15f);
            }
            break;
        case KitGadgetId::TugsSensor:
            if (d < 30.0f) beeps(t.id, at);
            break;
        case KitGadgetId::RadioBeacon:
            if (d < 25.0f) loop(TcName("loop/beacon") ^ t.id, find("sound/weapons/handheld/radiobeacon/radiobeacon_object"), at, false, 0.5f);
            break;
        case KitGadgetId::Mav:
        case KitGadgetId::EodBot: {
            const bool flies = static_cast<KitGadgetId>(t.gadget) == KitGadgetId::Mav;
            Machine& m = machines_[t.id];
            if (m.seen == 0.0) m.first = m.last = at;
            const float since = static_cast<float>(now_ - m.seen);
            if (m.seen > 0.0 && since > 0.001f) m.speed += (std::min(30.0f, len(sub(at, m.last)) / since) - m.speed) * std::min(1.0f, since * 8.0f);
            m.seen = now_;
            if (len(sub(at, m.last)) > 0.004f) m.moved = now_;
            m.last = at;
            // In the air the motors never stop, on its tracks the robot is only heard when it drives
            const bool runs = flies ? len(sub(at, m.first)) > 0.3f : now_ - m.moved < 0.25;
            if (runs && d < 90.0f) engine(flies, t.id, at, false, m.speed);
            if (flies && d < 30.0f) beeps(t.id, at);
            break;
        }
        default: break;
        }
    }
    std::erase_if(machines_, [&](const auto& m) { return now_ - m.second.seen > 2.0; });
}

void TcMetroAudio::rush(const RenderFrameData& f) {
    const PlayerHudState& h = f.hud;
    const size_t n = h.rush_active ? h.rush_mcom_count : 0u;
    if (mcom_loops_.size() < n * 4u) { mcom_loops_.resize(n * 4u, 0u); mcom_state_.resize(n, 0u); }
    for (size_t i = 0; i < mcom_loops_.size() / 4u; ++i) {
        uint32_t* l = &mcom_loops_[i * 4u];
        const bool here = i < n;
        const RushMcomState m = here ? h.rush_mcoms[i] : RushMcomState{};
        const auto run = [&](uint32_t& handle, bool on, const char* asset, float height) {
            if (on && (handle == 0u || !rt_.Playing(handle))) handle = play(find(asset), {m.pos.x, m.pos.y + height, m.pos.z});
            else if (!on && handle != 0u) { rt_.Stop(handle); handle = 0u; }
        };
        const bool open_sector = here && m.sector == h.rush_sector && !h.round_over && h.tc.base_opens_sec <= 0.0f;
        if (here && i < mcom_state_.size() && m.state != mcom_state_[i]) {
            // Whoever has armed it hears the keys to their last tone, whoever has disarmed it the one that says so.
            if (m.state == 1u) l[1] = 0u;
            if (m.state == 0u) { rt_.Raise(l[2], kDisarmed); l[2] = 0u; }
        }
        run(l[0], here && m.state == 1u, "sound/gamesounds/gamemode/rush_alarm_01", 1.0f);
        run(l[1], open_sector && m.state == 0u && m.arm_progress > 0.01f, "sound/gamesounds/gamemode/rush_charge_plant_modular_01", 0.8f);
        run(l[2], here && m.state == 1u && m.defuse_progress > 0.01f, "sound/gamesounds/gamemode/rush_charge_disarm_01", 0.8f);
        run(l[3], open_sector && m.state != 2u, "sound/levels/shared/objects/shared_ambients_object_machine_objective_01", 0.8f);
        if (here && i < mcom_state_.size()) {
            if (m.state == 2u && mcom_state_[i] == 1u) explosion(m.pos, "sound/explosions/modularmodel/explosion_c4", true, false);
            mcom_state_[i] = m.state;
        }
    }
}

// ---- Doors, lifts and escalators ----

// Escalators and the cabins of lifts hum as they do in the co-op mission that TC plays in Metro's station.
void TcMetroAudio::SetLevel(const LoadedLevel& level) {
    for (size_t p = 0u; p < std::size(falls_); ++p) {
        for (size_t s = 0u; s < std::size(falls_[p]); ++s) falls_[p][s] = level.tc_fx ? level.tc_fx->impacts[p][s].sound : 0u;
    }
    ambience_->Silence();
    power_ = level.power;
    look_for_tubes(level);
    TcSoundLibrary& lib = *owned_;
    lib.areas.resize(own_areas_);
    lib.volumes.resize(own_volumes_);
    const auto box = [&](const Vec3& centre, const Vec3& half, const Vec3& right, const Vec3& up, const Vec3& ahead) {
        TcAreaVolume v;
        v.box = 1u;
        v.centre = centre;
        v.half = half;
        v.axis[0] = right;
        v.axis[1] = up;
        v.axis[2] = ahead;
        lib.volumes.push_back(std::move(v));
        return static_cast<uint32_t>(lib.volumes.size() - 1u);
    };
    const auto area = [&](const char* sound, float fade, std::vector<uint32_t> volumes) {
        if (find(sound) < 0 || volumes.empty()) return;
        TcAreaNode a;
        a.kind = TcAreaNode::Area;
        a.ref = find(sound);
        a.fade_width = fade;
        a.volumes = std::move(volumes);
        lib.areas.push_back(std::move(a));
    };

    std::vector<uint32_t> belts;
    for (const LevelBelt& b : level.belts) {
        const Vec3 foot = b.frame.transform_point({ 0.0f, b.low, 0.0f }), head = b.frame.transform_point({ 0.0f, b.high, b.Length() });
        const Vec3 along = normalize(head - foot), right = b.frame.right_axis(), up = cross(along, right);
        belts.push_back(box((foot + head) * 0.5f + up, { b.half_width, 1.1f, 0.5f * length(head - foot) }, right, up, along));
    }
    area("sound/levels/coop_10_subway/ambients/coop_10_subway_ambients_area_subway_escalator_01", 4.0f, std::move(belts));
    for (const Lift& l : lifts_) rt_.Kill(l.music, 0.1f);
    lifts_.clear();
    for (const LevelLift& h : level.lifts) {
        Lift l;
        l.how = h;
        l.section = level.power.At(h.frame.transform_point({ 0.0f, h.rise + 1.0f, h.stops[1].out + 0.5f })); // as LevelMoves has it
        for (const LevelMove& m : level.sequences[h.sequence].moves) if (m.placement == h.cabin) l.height = m.parts[1];
        const uint32_t cabin = box({}, { h.half_width, 0.5f * h.height, 0.5f * h.depth }, h.frame.right_axis(), h.frame.up_axis(), h.frame.forward_axis());
        l.volume = cabin;
        l.area = lib.areas.size();
        area("sound/levels/coop_10_subway/ambients/coop_10_subway_ambients_area_subway_elevator_01", 3.0f, { cabin });
        lifts_.push_back(std::move(l));
    }

    doors_.clear();
    for (uint32_t i = 0u; i < level.sequences.size(); ++i) {
        const LevelSequence& s = level.sequences[i];
        if (!s.returns || s.moves.empty() || std::any_of(level.lifts.begin(), level.lifts.end(), [&](const LevelLift& l) { return l.sequence == i; })) continue;
        Door d;
        d.sequence = i;
        AABB all;
        for (const LevelMove& m : s.moves) {
            const StaticPlacement& p = level.static_placements[m.placement];
            all.expand(p.transform.transform_point(p.mesh_id >= 0 ? level.meshes[static_cast<size_t>(p.mesh_id)].bounds.center() : Vec3{}));
        }
        d.pos = all.center();
        // They start to move twice: to open and to shut
        int starts = 0;
        bool before = false;
        constexpr float kLook = 0.02f;
        for (float t = 0.0f; t < s.length; t += kLook) {
            const bool now = std::any_of(s.moves.begin(), s.moves.end(), [&](const LevelMove& m) {
                return length_sq(m.At(t + kLook).translation_part() - m.At(t).translation_part()) > 1.0e-8f;
            });
            if (now && !before && ++starts <= 2) (starts == 1 ? d.opens : d.shuts) = t;
            before = now;
        }
        if (starts == 2) doors_.push_back(d);
    }
    ambience_ = std::make_unique<TcAmbience>(lib_, store_, rt_, 7u);
    ambience_->SetMode(mode_);
    carried_.clear();
    masks_seen_ = UINT32_MAX;
    const std::vector<uint64_t> whole = InitialPieceMasks(level);
    for (uint32_t i = 0; i < static_cast<uint32_t>(level.static_placements.size()); ++i) {
        const StaticPlacement& p = level.static_placements[i];
        if (p.destruct_type < 0 || p.start_hidden || !level.destruction.types[static_cast<size_t>(p.destruct_type)].breakable) continue;
        for (uint32_t s = 0; s < static_cast<uint32_t>(lib.spots.size()); ++s) {
            if (length_sq(lib.spots[s].home - p.transform.translation_part()) < 0.04f) carried_.push_back({ s, i, whole[i] });
        }
    }
}

void TcMetroAudio::moving_parts(const RenderFrameData& f, float dt) {
    static constexpr const char* kSlides = "sound/levels/xp2_office/ambients/xp2_ambient_office_slidingdoor_open_01";
    static constexpr const char* kShuts = "sound/levels/xp2_office/ambients/xp2_ambient_office_slidingdoor_close_01"; // they meet after a second
    const auto time = [&](uint32_t sequence) { return sequence < f.sequence_times.size() ? f.sequence_times[sequence] : -1.0f; };
    for (Door& d : doors_) {
        const float was = std::exchange(d.was, time(d.sequence));
        if (was < 0.0f && d.was >= 0.0f && d.was < d.shuts) play(find(kSlides), d.pos, 0.0f, 1.0f, std::max(0.0f, d.opens - d.was));
        if (was >= 0.0f && was < d.shuts && d.was >= d.shuts) play(find(kShuts), d.pos);
    }
    for (Lift& l : lifts_) {
        using Does = Lift::Does;
        const LevelLift& h = l.how;
        const float t = time(h.sequence);
        if (t < 0.0f) continue;
        owned_->volumes[l.volume].centre = h.frame.transform_point({ 0.0f, l.height.At(t) + 0.5f * h.height, -0.5f * h.depth });
        const int stop = t < h.ArrivesAt(1) ? 0 : 1;
        const float since = t - h.ArrivesAt(stop);
        constexpr float kStill = 0.002f;
        const Does does = since < kStill || std::fabs(since - 2.0f * h.open_s) < kStill ? Does::Shut : since < h.open_s - kStill ? Does::Opens
            : since < h.open_s + kStill ? Does::Open : since < 2.0f * h.open_s ? Does::Shuts : Does::Rides;
        const Does before = std::exchange(l.does, does);
        if (l.area < lib_.areas.size()) { // louder while it rides
            float& hum = owned_->areas[l.area].multiplier;
            hum += std::clamp((does == Does::Rides ? 2.0f : 1.0f) - hum, -2.0f * dt, 2.0f * dt);
        }
        if (!std::exchange(l.known, true) || before == does) continue;
        const Vec3 doors = h.frame.transform_point({ 0.5f * (h.stops[stop].left + h.stops[stop].right), (stop == 0 ? 0.0f : h.rise) + 1.2f, 0.1f });
        if (before == Does::Rides) play(find(kTcLiftChime), { doors.x, doors.y + 1.2f, doors.z });
        if (does == Does::Opens) play(find("sound/levels/sp_paris/sfx/sp_paris_sfx_elevator_doors"), doors, -6.0f);
        else if (does == Does::Shuts) play(find(kShuts), doors, 0.0f, 1.0f, 0.2f);
    }
}

void TcMetroAudio::interface_sounds(const RenderFrameData& f) {
    const PlayerHudState& h = f.hud;
    // The flag you stand at: ticks that get faster with more soldiers and higher as it goes up.
    const TcCaptureState c = h.tc.capture_state;
    const bool taking = h.player_alive && (c == TcCaptureState::Capturing || c == TcCaptureState::Neutralizing);
    if (taking) {
        if (capping_ == 0u || !rt_.Playing(capping_)) {
            TcPlay p;
            p.asset = find("sound/ui/gameplay/hud_capping_flag");
            p.at_ears = true;
            p.keep = true;
            p.tag = kUiTag;
            capping_ = rt_.Start(p);
        }
        const int more = std::max(1, static_cast<int>(h.tc.capture_friends) - static_cast<int>(h.tc.capture_enemies));
        rt_.Set(capping_, kCapRate, std::min(1.0f, 0.2f + 0.2f * static_cast<float>(more)));
        rt_.Set(capping_, kCapOn, 1.0f);
        rt_.Set(capping_, kCapProgress, std::clamp(h.tc.capture01, 0.001f, 1.0f));
    } else if (capping_ != 0u) {
        if (c == TcCaptureState::Held && h.player_alive) rt_.Set(capping_, kCapProgress, 1.0f);
        rt_.Set(capping_, kCapRate, 0.0f);
        rt_.Raise(capping_, kStop, 0.1f);
        rt_.Finish(capping_);
        capping_ = 0u;
    }

    if (const TcObjectiveList& o = h.tc.objectives; o.number != list_ && o.age_sec >= 0.1f) {
        list_ = o.number;
        if (!o.lines.empty() && o.age_sec < 1.0f && h.player_alive) {
            play_own(find("sound/ui/hud/ui_hud_objectives_show"));
            ++counts_.ui;
        }
    }
    if (const TcGunMasterHud& g = h.tc.gun; !g.list.empty()) { // as in TC's logic of the mode
        if (g.moved > 0 && g.level != gun_level_) play_own(find("sound/ui/awards/ui_award_unlock"));
        gun_level_ = g.level;
        if (g.leads != gun_leads_) play_own(find(g.leads ? "sound/ui/awards/ui_award_takelead" : "sound/ui/awards/ui_award_looselead"));
        gun_leads_ = g.leads;
    }
    if (const TcRewardMessage& r = h.tc.reward; r.number != reward_) {
        reward_ = r.number;
        if (reward_ != 0u && r.age_sec < 1.0f && (r.look != TcRewardLook::DogTags || r.tags.kind != TcTagKind::Plain)) { // dog tags have none of their own; a spy's borrow one
            play_own(find(r.look == TcRewardLook::Advanced || (r.look == TcRewardLook::DogTags && r.tags.kind == TcTagKind::SpyBySpy) ? "sound/ui/awards/ui_award_advanced"
                : r.look == TcRewardLook::RankUp ? "sound/ui/awards/ui_award_rankup" : "sound/ui/awards/ui_award_basic"));
            ++counts_.ui;
        }
    }
}

void TcMetroAudio::Interface(Ui what) {
    // The last ones as TC's pages after a round have them (ui/flow/screen/eorprogressscreen, eorassignmentsscreen)
    static constexpr const char* kNames[7] = {
        "sound/ui/frontend/ui_frontend_navigate_highlight", "sound/ui/frontend/ui_frontend_navigate_select",
        "sound/ui/frontend/ui_frontend_navigate_page_swap", "sound/ui/awards/ui_award_promotion",
        "sound/ui/awards/ui_award_unlock", "sound/ui/awards/ui_award_moving_item", "sound/ui/awards/ui_award_assignments"};
    TcPlay p;
    p.asset = find(kNames[std::min<size_t>(static_cast<size_t>(what), 6u)]);
    p.at_ears = true;
    p.tag = kUiTag;
    rt_.Start(p);
    ++counts_.ui;
}

// ---- Music ----

bool TcMetroAudio::PlayMusic(const std::string& name, float) {
    int32_t a = -1;
    if (name.find("loading") != std::string::npos) a = find(level_.loading_music.c_str());
    if (a < 0) {
        StopMusic();
        return false;
    }
    if (music_ != 0u && music_asset_ == a && rt_.Playing(music_)) return true;
    rt_.Kill(music_, 0.8f);
    TcPlay p;
    p.asset = a;
    p.at_ears = true;
    p.tag = kMusicTag;
    music_ = rt_.Start(p);
    music_asset_ = a;
    music_match_ = false;
    music_name_ = name;
    return music_ != 0u;
}

void TcMetroAudio::StopMusic() {
    if (music_ == 0u || music_match_) return;
    rt_.Kill(music_, 1.5f);
    music_ = 0u;
}

TcEndMusic TcEndMusicFor(const PlayerHudState& h, double armed_s) {
    using Music = TcEndMusic;
    const TcMatchHud& m = h.tc;
    if (!m.active || (m.tickets_max <= 0 && m.gun.list.empty())) return {};
    const uint8_t mine = h.player_team == 2u ? 2u : 1u, theirs = mine == 2u ? 1u : 2u;
    const float unit = std::max(1.0f, m.ticket_scale); // larger armies lose tickets faster
    const auto level = [&](int32_t left) {
        const float n = static_cast<float>(left) / unit;
        return n <= 1.0f ? 3 : n <= 5.0f ? 2 : n <= 8.0f ? 1 : 0;
    };
    if (h.rush_active) {
        const bool attacks = mine == (m.attackers == 0u ? 1u : m.attackers);
        if (const int l = level(m.tickets[attacks ? mine : theirs]); l > 0) return { attacks ? Music::Losing : Music::Winning, l };
        // The last base: from the first station that falls on
        int gone = 0, left = 0;
        bool armed = false;
        for (uint32_t i = 0u; i < std::min<uint32_t>(h.rush_mcom_count, 8u); ++i) {
            if (h.rush_mcoms[i].sector != h.rush_sector) continue;
            (h.rush_mcoms[i].state == 2u ? gone : left) += 1;
            armed = armed || h.rush_mcoms[i].state == 1u;
        }
        const bool alone = gone + left == 1; // Squad Rush has one station per base: from the moment it is armed
        if (h.rush_sector + 1u < h.rush_total_sectors || left != 1 || (alone ? !armed : gone == 0)) return {};
        return { attacks ? Music::Winning : Music::Losing, armed ? (armed_s >= 25.0 ? 3 : 2) : 1 };
    }
    if (static_cast<GameMode>(m.mode) == GameMode::GunMaster) { // by how many weapons whoever is ahead still needs
        const int n = static_cast<int>(m.gun.list.size()) - 1 - m.gun.best;
        return { n < 3 ? Music::Ending : Music::None, n < 1 ? 3 : n < 2 ? 2 : n < 3 ? 1 : 0 };
    }
    if (IsDeathmatchMode(static_cast<GameMode>(m.mode))) {
        const float n = static_cast<float>(m.tickets_max - *std::max_element(std::begin(m.tickets), std::end(m.tickets))) / unit;
        return { n < 10.0f ? Music::Ending : Music::None, n < 1.0f ? 3 : n < 5.0f ? 2 : n < 10.0f ? 1 : 0 };
    }
    if (m.tickets[1] <= 0 && m.tickets[2] <= 0) return {};
    // Whoever runs out themselves hears that, whatever the others have left.
    if (const int l = level(m.tickets[mine]); l > 0) return { Music::Losing, l };
    if (const int l = level(m.tickets[theirs]); l > 0) return { Music::Winning, l };
    return {};
}

void TcMetroAudio::match_music(const RenderFrameData& f, AppScreen screen) {
    const PlayerHudState& h = f.hud;
    const bool over = h.round_over || screen == AppScreen::RoundEnd || h.tc.round_end.active;
    const int32_t win = find("sound/music/mp_music/mp_music_winning_patch_01"), lose = find("sound/music/mp_music/mp_music_losing_patch_01"),
                  end = find("sound/music/mp_music/mp_music_ending_patch_01");
    const auto start = [&](int32_t asset, uint32_t event) {
        if (music_ != 0u) {
            if (music_match_) rt_.Raise(music_, kMusicStop);
            rt_.Kill(music_, 1.2f);
        }
        TcPlay p;
        p.asset = asset;
        p.at_ears = true;
        p.tag = kMusicTag;
        p.event = event;
        music_ = rt_.Start(p);
        music_asset_ = asset;
        music_match_ = true;
    };
    if (over) {
        if (was_over_) return;
        was_over_ = true;
        const uint8_t winner = h.tc.round_end.active ? h.tc.round_end.winner_team : h.winner_team;
        const bool won = winner == TcOwnSide(h.tc, h.player_team);
        TcAnnounceEvent last;
        last.line = won ? TcAnnounce::Victory : TcAnnounce::Defeat;
        last.team = h.player_team;
        voices_->Announce(last, h.player_team, h.rush_active);  // said once, also when the simulation reports it too
        if (music_match_ && music_ != 0u && (music_asset_ == (won ? win : lose) || music_asset_ == end)) {
            rt_.Raise(music_, music_asset_ != end ? kMusicEnd : won ? kMusicWon : kMusicLost);
            rt_.Finish(music_);
        } else {
            start(end, won ? kMusicWon : kMusicLost);
            rt_.Finish(music_);
        }
        return;
    }
    if (was_over_) {
        was_over_ = false;
        music_level_ = 0;
        rt_.Kill(music_, 1.0f);
        music_ = 0u;
        music_match_ = false;
    }
    bool armed = false;
    for (uint32_t i = 0u; h.rush_active && i < std::min<uint32_t>(h.rush_mcom_count, 8u); ++i) armed = armed || h.rush_mcoms[i].state == 1u;
    if (!armed) unarmed_ = now_;
    const TcEndMusic music = TcEndMusicFor(h, now_ - unarmed_);
    if (music.piece == TcEndMusic::None) {
        if (music_match_ && music_ != 0u) {
            rt_.Raise(music_, kMusicStop);
            music_ = 0u;
            music_match_ = false;
            music_level_ = 0;
        }
        return;
    }
    const int32_t want = music.piece == TcEndMusic::Winning ? win : music.piece == TcEndMusic::Losing ? lose : end;
    if (!music_match_ || music_ == 0u || music_asset_ != want) {
        start(want, 0u);
        music_level_ = 1;
    }
    if (music.level >= 2 && music_level_ < 2) { rt_.Raise(music_, kMusicMore); music_level_ = 2; }
    if (music.level >= 3 && music_level_ < 3) { rt_.Raise(music_, kMusicClimax); music_level_ = 3; }
    if (music.level == 1 && music_level_ > 1) {
        for (const uint32_t less : kMusicLess) rt_.Raise(music_, less);
        music_level_ = 1;
    }
}

// ---- Every frame ----

void TcMetroAudio::Frame(const RenderFrameData& frame, AppScreen screen, const Vec3& ears_velocity, float dt, const OpenFn& open,
                          std::vector<AudioEvent>* rest) {
    dt = std::clamp(std::isfinite(dt) ? dt : 0.016f, 0.0f, 0.25f);
    now_ += dt;
    ears_ = frame.camera_pos;
    ears_vel_ = ears_velocity;
    TcEars e;
    e.pos = frame.camera_pos;
    e.forward = frame.camera_fwd;
    e.up = frame.camera_up;
    e.velocity = ears_velocity;
    rt_.SetEars(e);
    voices_->Update(dt);
    const bool world = screen == AppScreen::Playing || screen == AppScreen::DeathCam || screen == AppScreen::PauseMenu ||
                       screen == AppScreen::DeployScreen || screen == AppScreen::RoundEnd;
    if (!world) {
        LeaveMatch();
        return;
    }
    if (!world_on_) {
        world_on_ = true;
        mode_ = 0u;
    }
    if (const uint32_t part = part_of_the_level(level_, frame.hud); part != mode_) {
        mode_ = part;
        ambience_->SetMode(part);
    }
    if (!carried_.empty() && frame.piece_mask_version != masks_seen_) {
        masks_seen_ = frame.piece_mask_version;
        for (const Carried& c : carried_) ambience_->SetBroken(c.spot, false);
        for (const PieceMaskState& m : frame.piece_masks) {
            for (const Carried& c : carried_) if (c.placement == m.placement_idx && (m.hidden & ~c.whole) != 0u) ambience_->SetBroken(c.spot, true);
        }
    }
    open_ = &open;
    rays_left_ = 16;
    played_now_.clear();
    if (sights_.size() > 6000u) {
        for (auto it = sights_.begin(); it != sights_.end();) it = now_ - it->second.at > 3.0 ? sights_.erase(it) : std::next(it);
    }
    ambience_->Update(ears_, dt, frame.combat_intensity, [this](const Vec3& p) { return blocked(p); },
                      frame.power.empty() ? TcAmbience::Current{} : [&](const Vec3& p) { return current(frame, p); });
    sound_states(frame, screen);
    player(frame, screen);
    shots(frame);
    impacts(frame);
    named(frame);
    ride(frame);
    for (const AudioEvent& a : frame.audio_events) {
        if (!event(a, frame) && rest) rest->push_back(a);
    }
    talk(frame);
    soldiers(frame, dt);
    grenades(frame, dt);
    rattle(frame);
    fly_rockets(dt);
    flights(frame, dt);
    machines(frame);
    wheels(frame, dt);
    rush(frame);
    moving_parts(frame, dt);
    lift_music(frame, dt);
    tubes(frame);
    interface_sounds(frame);
    match_music(frame, screen);
    quiet_guns();
    for (auto it = loops_.begin(); it != loops_.end();) {
        if (now_ <= it->second.until) { ++it; continue; }
        const Loop& l = it->second;
        if (l.fades) rt_.Kill(l.handle, 0.3f);
        else if (l.rolls) {
            // Comes to a halt first: TC has a recording for that.
            for (const uint32_t p : {kVelocity, kThrottle, kLoad}) rt_.Set(l.handle, p, 0.0f);
            rt_.Raise(l.handle, kStop, 1.2f);
            rt_.Finish(l.handle);
        } else if (l.stop != 0u) { rt_.Raise(l.handle, l.stop); rt_.Finish(l.handle); }
        else rt_.Stop(l.handle);
        it = loops_.erase(it);
    }
    open_ = nullptr;
}

void TcMetroAudio::LeaveMatch() {
    if (!world_on_) return;
    world_on_ = false;
    Reset();
    ambience_->Silence();
    for (size_t i = 0; i < states_.size(); ++i) set_state(static_cast<int32_t>(i), false);
    if (music_match_) { rt_.Kill(music_, 1.0f); music_ = 0u; music_match_ = false; }
}

void TcMetroAudio::Render(float* stereo, int frames, int rate) {
    if (rate == TcSoundRuntime::kRate) {
        rt_.Render(stereo, frames);
        return;
    }
    const double step = static_cast<double>(TcSoundRuntime::kRate) / static_cast<double>(std::max(8000, rate));
    for (int i = 0; i < frames; ++i) {
        const size_t k = static_cast<size_t>(out_pos_);
        while ((k + 4u) * 2u > block_.size()) {
            const size_t old = block_.size();
            block_.resize(old + 2u * TcSoundRuntime::kBlock);
            rt_.Render(block_.data() + old, TcSoundRuntime::kBlock);
        }
        const float t = static_cast<float>(out_pos_ - static_cast<double>(k));
        for (size_t c = 0; c < 2u; ++c) {
            const float a = block_[2u * k + c], b = block_[2u * k + 2u + c], d = block_[2u * k + 4u + c], g = block_[2u * k + 6u + c];
            stereo[2 * i + static_cast<int>(c)] = b + 0.5f * t * (d - a + t * (2.0f * a - 5.0f * b + 4.0f * d - g + t * (3.0f * (b - d) + g - a)));
        }
        out_pos_ += step;
    }
    const size_t used = std::min(static_cast<size_t>(out_pos_), block_.size() / 2u);
    block_.erase(block_.begin(), block_.begin() + static_cast<std::ptrdiff_t>(used * 2u));
    out_pos_ -= static_cast<double>(used);
}

#include "tc_wheel_sounds.inl"

} // namespace turncoat::audio

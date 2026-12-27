#pragma once

// Which guns, sidearms, gadgets and specializations each Turncoat class can carry, and the
// names of the files in the player's own TC installation that describe them. Damage, recoil,
// magazines, unlock scores and so on are not listed here: they are read from that installation when a
// level loads.

#include <cstddef>
#include <cstdint>

namespace turncoat {

inline constexpr uint8_t kClsAssault = 1u, kClsEngineer = 2u, kClsSupport = 4u, kClsRecon = 8u, kClsAll = 15u;
inline constexpr uint8_t kSideUs = 1u, kSideRu = 2u, kSideBoth = 3u;

enum class TcWeaponCategory : uint8_t {
    AssaultRifle = 0, Carbine = 1, LightMachineGun = 2, BoltSniper = 3, SemiAutoSniper = 4, Shotgun = 5, Pdw = 6
};

inline const char* TcWeaponCategoryName(TcWeaponCategory c) {
    switch (c) {
    case TcWeaponCategory::AssaultRifle:    return "ASSAULT RIFLES";
    case TcWeaponCategory::Carbine:         return "CARBINES";
    case TcWeaponCategory::LightMachineGun: return "LIGHT MACHINE GUNS";
    case TcWeaponCategory::BoltSniper:
    case TcWeaponCategory::SemiAutoSniper:  return "SNIPER RIFLES";
    case TcWeaponCategory::Shotgun:         return "SHOTGUNS";
    default:                                 return "PDW";
    }
}

struct TcPrimaryInfo {
    uint8_t id;            // PrimaryWeaponId
    const char* ini;       // key in the ini file
    const char* name;      // shown in menus and on the HUD
    const char* ebx;       // weapon description inside the TC installation
    const char* unlock;    // unlock asset: tells auto and burst versions of one gun apart
    TcWeaponCategory cat;
    uint8_t classes;       // kCls* bits
};

// Index 0 is a placeholder: "kit default" means TcDefaultPrimary() for the class and side.
inline constexpr TcPrimaryInfo kTcPrimaries[] = {
    { 0, "default",        "KIT DEFAULT",  "", "", TcWeaponCategory::AssaultRifle, kClsAll },
    { 1, "xp1_famas",      "FAMAS",        "weapons/xp1_famas/famas",           "u_famas",          TcWeaponCategory::AssaultRifle,    kClsAssault },
    { 2, "xp1_l85a2",      "L85A2",        "weapons/xp1_l85a2/l85a2",           "u_l85a2",          TcWeaponCategory::AssaultRifle,    kClsAssault },
    { 3, "xp1_hk53",       "G53",          "weapons/xp1_hk53/hk53",             "u_hk53",           TcWeaponCategory::Carbine,         kClsEngineer },
    { 4, "xp1_pp19",       "PP-19",        "weapons/xp1_pp-19/pp-19",           "u_pp-19",          TcWeaponCategory::Pdw,             kClsAll },
    { 5, "xp1_jackhammer", "MK3A1",        "weapons/xp1_jackhammer/jackhammer", "u_jackhammer",     TcWeaponCategory::Shotgun,         kClsAll },
    { 6, "xp1_qbb95",      "QBB-95",       "weapons/xp1_qbb-95/qbb-95",         "u_qbb-95",         TcWeaponCategory::LightMachineGun, kClsSupport },
    { 7, "xp1_mg36",       "MG36",         "weapons/xp1_mg36/mg36",             "u_mg36",           TcWeaponCategory::LightMachineGun, kClsSupport },
    { 8, "xp1_qbz95b",     "QBZ-95B",      "weapons/xp1_qbz-95b/qbz-95b",       "u_qbz-95b",        TcWeaponCategory::Carbine,         kClsEngineer },
    { 9, "xp1_qbu88",      "QBU-88",       "weapons/xp1_qbu-88/qbu-88",         "u_qbu-88_sniper",  TcWeaponCategory::SemiAutoSniper,  kClsRecon },
    { 10, "xp1_l96",       "L96",          "weapons/xp1_l96/l96",               "u_l96",            TcWeaponCategory::BoltSniper,      kClsRecon },
    { 11, "xp2_acr",       "ACW-R",        "weapons/xp2_acr/acr",               "u_acr",            TcWeaponCategory::Carbine,         kClsEngineer },
    { 12, "xp2_steyraug",  "AUG A3",       "weapons/xp2_steyraug/steyraug",     "u_steyraug",       TcWeaponCategory::AssaultRifle,    kClsAssault },
    { 13, "xp2_scarl",     "SCAR-L",       "weapons/xp2_scar-l/scar-l",         "u_scar-l",         TcWeaponCategory::AssaultRifle,    kClsAssault },
    { 14, "xp2_mtar",      "MTAR-21",      "weapons/xp2_mtar/mtar",             "u_mtar",           TcWeaponCategory::Carbine,         kClsEngineer },
    { 15, "xp2_l86",       "L86A2",        "weapons/xp2_l86/l86",               "u_l86",            TcWeaponCategory::LightMachineGun, kClsSupport },
    { 16, "xp2_lsat",      "LSAT",         "weapons/xp2_lsat/lsat",             "u_lsat",           TcWeaponCategory::LightMachineGun, kClsSupport },
    { 17, "xp2_hk417",     "M417",         "weapons/xp2_hk417/hk417",           "u_hk417",          TcWeaponCategory::SemiAutoSniper,  kClsRecon },
    { 18, "xp2_mp5k",      "M5K",          "weapons/xp2_mp5k/mp5k",             "u_mp5k",           TcWeaponCategory::Pdw,             kClsAll },
    { 19, "xp2_jng90",     "JNG-90",       "weapons/xp2_jng90/jng90",           "u_jng90",          TcWeaponCategory::BoltSniper,      kClsRecon },
    { 20, "xp2_spas12",    "SPAS-12",      "weapons/xp2_spas12/spas12",         "u_spas12",         TcWeaponCategory::Shotgun,         kClsAll },
    { 21, "g36c",          "G36C",         "weapons/g36c/g36c",                 "u_g36c",           TcWeaponCategory::Carbine,         kClsEngineer },
    { 22, "aks74u",        "AKS-74u",      "weapons/aks74u/aks74u",             "u_aks74u",         TcWeaponCategory::Carbine,         kClsEngineer },
    { 23, "sg553",         "SG553",        "weapons/sg553lb/sg553lb",           "u_sg553lb",        TcWeaponCategory::Carbine,         kClsEngineer },
    { 24, "a91",           "A-91",         "weapons/a91/a91",                   "u_a91",            TcWeaponCategory::Carbine,         kClsEngineer },
    { 25, "mp7",           "MP7",          "weapons/mp7/mp7",                   "u_mp7",            TcWeaponCategory::Pdw,             kClsAll },
    { 26, "p90",           "P90",          "weapons/p90/p90",                   "u_p90",            TcWeaponCategory::Pdw,             kClsAll },
    { 27, "m16a3",         "M16A3",        "weapons/m16a4/m16a4",               "u_m16a4",          TcWeaponCategory::AssaultRifle,    kClsAssault },
    { 28, "m416",          "M416",         "weapons/m416/m416",                 "u_m416",           TcWeaponCategory::AssaultRifle,    kClsAssault },
    { 29, "aek971",        "AEK-971",      "weapons/aek971/aek971",             "u_aek971",         TcWeaponCategory::AssaultRifle,    kClsAssault },
    { 30, "m16a4",         "M16A4",        "weapons/m16a4/m16a4",               "u_m16_burst",      TcWeaponCategory::AssaultRifle,    kClsAssault },
    { 31, "f2000",         "F2000",        "weapons/f2000/f2000",               "u_f2000",          TcWeaponCategory::AssaultRifle,    kClsAssault },
    { 32, "an94",          "AN-94",        "weapons/an94/an94",                 "u_an94",           TcWeaponCategory::AssaultRifle,    kClsAssault },
    { 33, "g3a3",          "G3A3",         "weapons/g3a3/g3a3",                 "u_g3a3",           TcWeaponCategory::AssaultRifle,    kClsAssault },
    { 34, "kh2002",        "KH2002",       "weapons/kh2002/kh2002",             "u_kh2002",         TcWeaponCategory::AssaultRifle,    kClsAssault },
    { 35, "ak74m",         "AK-74M",       "weapons/ak74m/ak74",                "u_ak74m",          TcWeaponCategory::AssaultRifle,    kClsAssault },
    { 36, "m4a1",          "M4A1",         "weapons/m4a1/m4a1",                 "u_m4a1",           TcWeaponCategory::Carbine,         kClsEngineer },
    { 37, "scarh",         "SCAR-H",       "weapons/scar-h/scar-h",             "u_scar-h",         TcWeaponCategory::Carbine,         kClsEngineer },
    { 38, "m4",            "M4",           "weapons/m4a1/m4a1",                 "u_m4",             TcWeaponCategory::Carbine,         kClsEngineer },
    { 39, "m27iar",        "M27 IAR",      "weapons/m27iar/m27iar",             "u_m27iar",         TcWeaponCategory::LightMachineGun, kClsSupport },
    { 40, "m249",          "M249",         "weapons/m249/m249",                 "u_m249",           TcWeaponCategory::LightMachineGun, kClsSupport },
    { 41, "pecheneg",      "PKP PECHENEG", "weapons/pecheneg/pecheneg",         "u_pecheneg",       TcWeaponCategory::LightMachineGun, kClsSupport },
    { 42, "m240",          "M240B",        "weapons/m240/m240",                 "u_m240",           TcWeaponCategory::LightMachineGun, kClsSupport },
    { 43, "m60",           "M60E4",        "weapons/m60/m60",                   "u_m60",            TcWeaponCategory::LightMachineGun, kClsSupport },
    { 44, "type88",        "TYPE 88 LMG",  "weapons/type88/type88",             "u_type88",         TcWeaponCategory::LightMachineGun, kClsSupport },
    { 45, "rpk74m",        "RPK-74M",      "weapons/rpk/rpk",                   "u_rpk-74m",        TcWeaponCategory::LightMachineGun, kClsSupport },
    { 46, "mk11",          "MK11 MOD 0",   "weapons/mk11/mk11",                 "u_mk11",           TcWeaponCategory::SemiAutoSniper,  kClsRecon },
    { 47, "sv98",          "SV98",         "weapons/sv98/sv98",                 "u_sv98",           TcWeaponCategory::BoltSniper,      kClsRecon },
    { 48, "sks",           "SKS",          "weapons/sks/sks",                   "u_sks",            TcWeaponCategory::SemiAutoSniper,  kClsRecon },
    { 49, "m40a5",         "M40A5",        "weapons/m40a5/m40a5",               "u_m40a5",          TcWeaponCategory::BoltSniper,      kClsRecon },
    { 50, "m98b",          "M98B",         "weapons/model98b/model_98b",        "u_m98b",           TcWeaponCategory::BoltSniper,      kClsRecon },
    { 51, "m39ebr",        "M39 EMR",      "weapons/m39ebr/m39ebr",             "u_m39ebr",         TcWeaponCategory::SemiAutoSniper,  kClsRecon },
    { 52, "svd",           "SVD",          "weapons/svd/svd",                   "u_svd",            TcWeaponCategory::SemiAutoSniper,  kClsRecon },
    { 53, "r870",          "870MCS",       "weapons/remington870/remington870mcs", "u_870",         TcWeaponCategory::Shotgun,         kClsAll },
    { 54, "m1014",         "M1014",        "weapons/m1014/m1014",               "u_m1014",          TcWeaponCategory::Shotgun,         kClsAll },
    { 55, "saiga12k",      "SAIGA 12K",    "weapons/saiga20k/saiga_20k",        "u_saiga_20k",      TcWeaponCategory::Shotgun,         kClsAll },
    { 56, "dao12",         "DAO-12",       "weapons/dao-12/dao-12",             "u_dao-12",         TcWeaponCategory::Shotgun,         kClsAll },
    { 57, "usas12",        "USAS-12",      "weapons/usas-12/usas-12",           "u_usas-12",        TcWeaponCategory::Shotgun,         kClsAll },
    { 58, "pp2000",        "PP-2000",      "weapons/pp2000/pp2000",             "u_pp2000",         TcWeaponCategory::Pdw,             kClsAll },
    { 59, "ump45",         "UMP-45",       "weapons/ump45/ump45",               "u_ump45",          TcWeaponCategory::Pdw,             kClsAll },
    { 60, "pdwr",          "PDW-R",        "weapons/magpulpdr/magpulpdr",       "u_magpulpdr",      TcWeaponCategory::Pdw,             kClsAll },
    { 61, "asval",         "AS VAL",       "weapons/asval/asval",               "u_asval",          TcWeaponCategory::Pdw,             kClsAll },
};
inline constexpr size_t kTcPrimaryCount = sizeof(kTcPrimaries) / sizeof(kTcPrimaries[0]);

// Sidearms. The first entry is the side's own service pistol: M9 for the US, MP443 for Russia.
struct TcSidearmInfo {
    uint8_t id;            // SidearmId
    const char* ini;
    const char* name;
    const char* ebx;
    const char* unlock;
    bool suppressed;
    bool light;
    bool scoped;
    bool laser = false;
};

inline constexpr TcSidearmInfo kTcSidearms[] = {
    { 0,  "default",        "M9 / MP443",       "",                          "",                     false, false, false },
    { 1,  "m9",             "M9",               "weapons/m9/m9",             "u_m9",                 false, false, false },
    { 2,  "m9_light",       "M9 TACT.",         "weapons/m9/m9",             "u_m9_tacticallight",   false, true,  false },
    { 3,  "m9_supp",        "M9 SUPP.",         "weapons/m9/m9",             "u_m9_silenced",        true,  false, false },
    { 4,  "g17c",           "G17C",             "weapons/glock18/glock18",   "u_glock17",            false, false, false, true },
    { 5,  "g17c_supp",      "G17C SUPP.",       "weapons/glock18/glock18",   "u_glock17_silenced",   true,  false, false, true },
    { 6,  "mp443",          "MP443",            "weapons/mp443/mp443",       "u_mp443",              false, false, false },
    { 7,  "mp443_light",    "MP443 TACT.",      "weapons/mp443/mp443",       "u_mp443_tacticallight",false, true,  false },
    { 8,  "mp443_supp",     "MP443 SUPP.",      "weapons/mp443/mp443",       "u_mp443_silenced",     true,  false, false },
    { 9,  "g18",            "G18",              "weapons/glock18/glock18",   "u_glock18",            false, false, false },
    { 10, "g18_supp",       "G18 SUPP.",        "weapons/glock18/glock18",   "u_glock18_silenced",   true,  false, false },
    { 11, "magnum44",       ".44 MAGNUM",       "weapons/taurus44/taurus44", "u_taurus44",           false, false, false },
    { 12, "magnum44_scope", ".44 SCOPED",       "weapons/taurus44/taurus44", "u_taurus44_scoped",    false, false, true },
    { 13, "m93r",           "93R",              "weapons/m93r/m93r",         "u_m93r",               false, false, false },
    { 14, "mp412rex",       "MP412 REX",        "weapons/mp412rex/mp412rex", "u_mp412rex",           false, false, false },
    { 15, "m1911",          "M1911",            "weapons/m1911/m1911",       "u_m1911",              false, false, false },
    { 16, "m1911_light",    "M1911 TACT.",      "weapons/m1911/m1911",       "u_m1911_lit",          false, true,  false },
    { 17, "m1911_supp",     "M1911 SUPP.",      "weapons/m1911/m1911",       "u_m1911_silenced",     true,  false, false },
    { 18, "m1911_s_tac",    "M1911 S-TAC",      "weapons/m1911/m1911",       "u_m1911_tactical",     true,  true,  false },
};
inline constexpr size_t kTcSidearmCount = sizeof(kTcSidearms) / sizeof(kTcSidearms[0]);

enum class SidearmId : uint8_t { SideDefault = 0, M9 = 1, Mp443 = 6, Count = 19 };
static_assert(kTcSidearmCount == static_cast<size_t>(SidearmId::Count));

inline const TcSidearmInfo& TcSidearm(uint8_t id, uint8_t team) {
    if (id == 0u || id >= kTcSidearmCount) id = static_cast<uint8_t>(team != 0u && (team & 1u) == 0u ? SidearmId::Mp443 : SidearmId::M9);
    return kTcSidearms[id];
}

// One specialization per soldier. Its squad version gives the same bonus to the whole squad.
enum class TcSpecialization : uint8_t {
    None = 0, Sprint = 1, Ammo = 2, ExplosiveResist = 3, Explosives = 4, Suppression = 5, SuppressionResist = 6, Grenades = 7,
    SquadSprint = 9, SquadAmmo = 10, SquadExplosiveResist = 11, SquadExplosives = 12, SquadSuppression = 13,
    SquadSuppressionResist = 14, SquadGrenades = 15, Count = 16
};

struct TcSpecializationInfo {
    const char* tag;       // four or five letters, as on TC's deploy screen
    const char* name;
    const char* text;
    const char* asset;     // file with the bonus in the TC installation (without the l1/l2 ending)
};

// Indexed by the low three bits; bit 3 marks the squad version.
inline constexpr TcSpecializationInfo kTcSpecializations[8] = {
    { "NONE",  "NO SPECIALIZATION",      "No specialization",                    "" },
    { "SPRNT", "SPRINT",                 "Sprint faster",                        "sprintboost" },
    { "AMMO",  "AMMO",                   "Carry more ammunition",                "ammoboost" },
    { "FLAK",  "FLAK JACKET",            "Take less damage from explosions",     "explosiveresist" },
    { "EXPL",  "EXPLOSIVES",             "Carry more rockets, C4 and mines",     "explosiveboost" },
    { "SUPR",  "SUPPRESSION",            "Your fire suppresses more",            "suppressionboost" },
    { "COVR",  "SUPPRESSION RESISTANCE", "Enemy fire suppresses you less",       "suppressionresist" },
    { "FRAG",  "GRENADES",               "Carry more hand and 40 mm grenades",   "grenadeboost" },
};

inline bool TcSpecIsSquad(uint8_t s) { return (s & 8u) != 0u && (s & 7u) != 0u && s < 16u; }
inline const TcSpecializationInfo& TcSpecInfo(uint8_t s) { return kTcSpecializations[s & 7u]; }

} // namespace turncoat

#pragma once

// Where TC's own UI keeps the picture, the name and the description of everything a soldier can
// carry. Only file names and text ids; the pictures and texts come from the player's install.

#include "tc_arsenal.h"
#include "game_state.h"

#include <array>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <string_view>

namespace turncoat {

struct TcUiName {
    const char* picture = "";   // inside ui/art/persistence/
    const char* name_id = "";   // text database
    const char* desc_id = "";
    const char* name = "";      // shown when the text database is missing
};

inline TcUiName TcPrimaryUi(PrimaryWeaponId id) {
    struct Row { const char* picture; const char* desc; };
    static constexpr Row kRows[kTcPrimaryCount] = {
        {"weaponaccessory/noselection", ""},
        {"weapons/xp1_famas", "ID_P_XP1_WDESC_FAMAS"}, {"weapons/xp1_l85a2", "ID_P_XP1_WDESC_L85A2"},
        {"weapons/xp1_hk53", "ID_P_XP1_WDESC_HK53"}, {"weapons/xp1_pp19", "ID_P_XP1_WDESC_PP19"},
        {"weapons/xp1_jackhammer", "ID_P_XP1_WDESC_JACKHAMMER"}, {"weapons/xp1_qbb95", "ID_P_XP1_WDESC_QBB95"},
        {"weapons/xp1_mg36", "ID_P_XP1_WDESC_MG36"}, {"weapons/xp1_qbz95b", "ID_P_XP1_WDESC_QBZ95B"},
        {"weapons/xp1_qbu88", "ID_P_XP1_WDESC_QBU88"}, {"weapons/xp1_l96", "ID_P_XP1_WDESC_L96"},
        {"weapons/xp2_acr", "ID_P_XP2_WDESC_ACR"}, {"weapons/xp2_steyraug", "ID_P_XP2_WDESC_STEYRAUG"},
        {"weapons/xp2_scarl", "ID_P_XP2_WDESC_SCARL"}, {"weapons/xp2_mtar", "ID_P_XP2_WDESC_MTAR21"},
        {"weapons/xp2_l86", "ID_P_XP2_WDESC_L86A1"}, {"weapons/xp2_lsat", "ID_P_XP2_WDESC_LSAT"},
        {"weapons/xp2_hk417", "ID_P_XP2_WDESC_HK417"}, {"weapons/xp2_mp5k", "ID_P_XP2_WDESC_MP5K"},
        {"weapons/xp2_jng90", "ID_P_XP2_WDESC_JNG90"}, {"weapons/xp2_spas12", "ID_P_XP2_WDESC_SPAS12"},
        {"weapons/g36c", "ID_P_WDESC_G36C"}, {"weapons/aks74u", "ID_P_WDESC_AKS74u"},
        {"weapons/sg553", "ID_P_WDESC_553"}, {"weapons/a91", "ID_P_WDESC_A91"},
        {"weapons/mp7", "ID_P_WDESC_MP7"}, {"weapons/p90", "ID_P_WDESC_P90"},
        {"weapons/m16a4", "ID_P_WDESC_M16A4"}, {"weapons/m416", "ID_P_WDESC_M416"},
        {"weapons/aek97", "ID_P_WDESC_AEK971"}, {"weapons/m16a4", "ID_P_WDESC_M16"},
        {"weapons/f2000", "ID_P_WDESC_F2000"}, {"weapons/an94", "ID_P_WDESC_AN94"},
        {"weapons/g3", "ID_P_WDESC_G3"}, {"weapons/kh2002", "ID_P_WDESC_KH2002"},
        {"weapons/ak74m", "ID_P_WDESC_AK74M"}, {"weapons/m4a1", "ID_P_WDESC_M4A1"},
        {"weapons/scarh", "ID_P_WDESC_SCARH"}, {"weapons/m4a1", "ID_P_WDESC_M4"},
        {"weapons/m27", "ID_P_WDESC_M27"}, {"weapons/m249", "ID_P_WDESC_M249"},
        {"weapons/pecheneg", "ID_P_WDESC_Pecheng"}, {"weapons/m240", "ID_P_WDESC_M240"},
        {"weapons/m60", "ID_P_WDESC_M60"}, {"weapons/type88", "ID_P_WDESC_Type88"},
        {"weapons/rpk", "ID_P_WDESC_RPK"}, {"weapons/mk11", "ID_P_WDESC_Mk11"},
        {"weapons/sv98", "ID_P_WDESC_SV98"}, {"weapons/sks", "ID_P_WDESC_SKS"},
        {"weapons/m40a5", "ID_P_WDESC_M40A5"}, {"weapons/m98", "ID_P_WDESC_M98B"},
        {"weapons/m39ebr", "ID_P_WDESC_M39"}, {"weapons/svd", "ID_P_WDESC_SVD"},
        {"weapons/remington", "ID_P_WDESC_870"}, {"weapons/m1014", "ID_P_WDESC_M1014"},
        {"weapons/saiga12", "ID_P_WDESC_Saiga12"}, {"weapons/dao12", "ID_P_WDESC_DAO12"},
        {"weapons/usas12", "ID_P_WDESC_USAS12"}, {"weapons/pp2000", "ID_P_WDESC_PP2000"},
        {"weapons/ump", "ID_P_WDESC_UMP45"}, {"weapons/pdr", "ID_P_WDESC_PDR"}, {"weapons/asval", "ID_P_WDESC_ASVal"},
    };
    const size_t i = static_cast<size_t>(id) < kTcPrimaryCount ? static_cast<size_t>(id) : 0u;
    return {kRows[i].picture, "", kRows[i].desc, kTcPrimaries[i].name};
}

inline TcUiName TcSidearmUi(uint8_t id, uint8_t team) {
    struct Row { const char* picture; const char* desc; };
    static constexpr Row kRows[kTcSidearmCount] = {
        {"weapons/m9", "ID_P_WDESC_M9"},
        {"weapons/m9", "ID_P_WDESC_M9"}, {"weapons/m9flashlight", "ID_P_WDESC_M9LIT"}, {"weapons/m9silenced", "ID_P_WDESC_M9SILENCED"},
        {"weapons/glock17", "ID_P_WDESC_Glock17"}, {"weapons/glock17silenced", "ID_P_WDESC_GLOCK17SILENCED"},
        {"weapons/mp443", "ID_P_WDESC_MP443"}, {"weapons/mp443flashlight", "ID_P_WDESC_MP443LIT"}, {"weapons/mp443silenced", "ID_P_WDESC_MP443SILENCED"},
        {"weapons/glock18", "ID_P_WDESC_Glock18"}, {"weapons/glock18silenced", "ID_P_WDESC_GLOCK18SILENCED"},
        {"weapons/taurus44", "ID_P_WDESC_Taurus44"}, {"weapons/taurus44scoped", "ID_P_WDESC_Taurus44SCOPED"},
        {"weapons/m93r", "ID_P_WDESC_M93R"}, {"weapons/rex", "ID_P_WDESC_M412Rex"},
        {"weapons/m1911", "ID_P_WDESC_M1911"}, {"weapons/m1911flashlight", "ID_P_WDESC_M1911LIT"},
        {"weapons/m1911silenced", "ID_P_WDESC_M1911SILENCED"}, {"weapons/m1911tactical", "ID_P_WDESC_M1911TACTICAL"},
    };
    const TcSidearmInfo& s = TcSidearm(id, team);
    return {kRows[s.id].picture, "", kRows[s.id].desc, s.name};
}

inline TcUiName TcGadgetUi(KitGadgetId g, uint8_t team) {
    const bool ru = team != 0u && (team & 1u) == 0u; // sides 2 and 4 of Squad Deathmatch
    using G = KitGadgetId;
    switch (g) {
    case G::AmmoBox:       return {"kititem/ammobag", "ID_P_INAME_AMMO", "ID_P_IDESC_AMMO", "AMMO BOX"};
    case G::C4Explosive:   return {"kititem/c4", "ID_P_INAME_C4", "ID_P_IDESC_C4", "C4 EXPLOSIVES"};
    case G::RepairTorch:   return {"kititem/repairtool", "ID_P_INAME_REPAIR", "ID_P_IDESC_REPAIR", "REPAIR TOOL"};
    case G::AtMine:        return {"kititem/mine", "ID_P_INAME_MINE", "ID_P_IDESC_MINE", "M15 AT MINE"};
    case G::Claymore:      return {"kititem/claymore", "ID_P_INAME_CLAYMORE", "ID_P_IDESC_CLAYMORE", "M18 CLAYMORE"};
    case G::TugsSensor:    return {"kititem/tugs", "ID_P_INAME_UGS", "ID_P_IDESC_UGS", "T-UGS"};
    case G::Defibrillator: return {"kititem/defib", "ID_P_INAME_DEFIB", "ID_P_IDESC_DEFIB", "DEFIBRILLATOR"};
    case G::MedkitBag:     return {"kititem/medkit", "ID_P_INAME_MEDKIT", "ID_P_IDESC_MEDKIT", "MEDIC KIT"};
    case G::Soflam:        return {"kititem/soflam", "ID_P_INAME_SOFLAM", "ID_P_IDESC_SOFLAM", "SOFLAM"};
    case G::EodBot:        return {"kititem/oedbot", "ID_P_INAME_EOD", "ID_P_IDESC_EOD", "EOD BOT"};
    case G::Mortar:        return {"kititem/mortar", "ID_P_INAME_MORTAR", "ID_P_IDESC_MORTAR", "M224 MORTAR"};
    case G::Mav:           return {"kititem/mav", "ID_P_INAME_MAV", "ID_P_IDESC_MAV", "MAV"};
    case G::RadioBeacon:   return {"kititem/radiobeacon", "ID_P_INAME_BEACON", "ID_P_IDESC_BEACON", "RADIO BEACON"};
    case G::AtLauncher:    return ru ? TcUiName{"weapons/rpg7", "ID_P_WNAME_RPG7", "ID_P_WDESC_RPG7", "RPG-7V2"}
                                     : TcUiName{"weapons/smaw", "ID_P_WNAME_SMAW", "ID_P_WDESC_SMAW", "SMAW"};
    case G::AaMissile:     return ru ? TcUiName{"weapons/igla", "ID_P_WNAME_IGLA", "ID_P_WDESC_IGLA", "SA-18 IGLA"}
                                     : TcUiName{"weapons/stinger", "ID_P_WNAME_Stinger", "ID_P_WDESC_Stinger", "FIM-92 STINGER"};
    case G::Javelin:       return {"weapons/javelin", "ID_P_WNAME_Javelin", "ID_P_WDESC_Javelin", "FGM-148 JAVELIN"};
    case G::M320GrenadeLauncher: return {"weapons/m320", ru ? "ID_P_WNAME_GP30" : "ID_P_WNAME_40MM", "ID_P_WDESC_40MM", ru ? "GP-30" : "M320"};
    case G::M320Smoke:     return {"weapons/m320_smk", ru ? "ID_P_WNAME_GP30_SMK" : "ID_P_WNAME_40MM_SMK", "ID_P_WDESC_40MM_SMK", ru ? "GP-30 SMOKE" : "M320 SMOKE"};
    case G::M320Buckshot:  return {"weapons/m320_sg", ru ? "ID_P_WNAME_GP30_SHG" : "ID_P_WNAME_40MM_SHG", "ID_P_WDESC_40MM_SHG", ru ? "GP-30 DART" : "M320 BUCK"};
    case G::M320Lvg:       return {"weapons/m320_lvg", ru ? "ID_P_WNAME_GP30_LVG" : "ID_P_WNAME_40MM_LVG", "ID_P_WDESC_40MM_LVG", ru ? "GP-30 LVG" : "M320 LVG"};
    case G::M26Buckshot:   return {"weapons/m26mass", "ID_P_WNAME_M26Mass", "ID_P_WDESC_M26Mass", "M26 MASS"};
    case G::M26Flechette:  return {"weapons/m26mass_flechette", "ID_P_WNAME_M26Mass_Flechette", "ID_P_WDESC_M26Mass_Flechette", "M26 DART"};
    case G::M26Frag:       return {"weapons/m26mass_frag", "ID_P_WNAME_M26Mass_Frag", "ID_P_WDESC_M26Mass_Frag", "M26 FRAG"};
    case G::M26Slug:       return {"weapons/m26mass_slug", "ID_P_WNAME_M26Mass_Slug", "ID_P_WDESC_M26Mass_Slug", "M26 SLUG"};
    case G::Crossbow:      return {"weapons/xp4_crossbowkobra", "ID_P_XP4_WNAME_CROSSBOW_KOBRA", "ID_P_XP4_WDESC_CROSSBOW", "XBOW"};
    case G::CrossbowScoped: return {"weapons/xp4_crossbowriflescope", "ID_P_XP4_WNAME_CROSSBOW_RIFLESCOPE", "ID_P_XP4_WDESC_CROSSBOW", "XBOW SCOPED"};
    case G::SmokeGrenade:
    case G::M9Sidearm:
    case G::Knife:
    case G::Binoculars:    return {"", "", "", KitGadgetName(g)};
    default:               return {"weaponaccessory/noselection", "ID_P_INAME_NOGADGET1", "ID_P_IDESC_NOGADGET1", "NO GADGET"};
    }
}

inline TcUiName TcKnifeUi(uint8_t knife) {
    if (knife == static_cast<uint8_t>(TcKnife::Acb90)) return {"weapons/combatknife", "ID_P_XP2_PREMIUM_WNAME_KNIFE_RAZOR", "ID_P_XP2_PREMIUM_WDESC_KNIFE_RAZOR", kTcKnifeNames[1]};
    return {"weapons/knife", "ID_P_WNAME_knife", "ID_P_WDESC_knife", kTcKnifeNames[0]};
}

// For two seconds TC tells about a gadget that is taken into the hands: below its name the keys that use it (by the names they
// have to begin with) and what it is for, or what a launcher shoots
struct TcHeldLine {
    const char* key = "";
    const char* id = "";       // "" = there is no such line
    const char* words = "";
};

// `c4_as_in_tc`: HandlingOptions
inline std::array<TcHeldLine, 2> TcHeldLines(KitGadgetId g, uint8_t team, bool c4_as_in_tc = true) {
    const bool ru = team != 0u && (team & 1u) == 0u;
    const auto deploy = [](const char* id = "", const char* words = "") {
        return std::array<TcHeldLine, 2>{ { { "LMB", "ID_H_MES_FLOW_DEPLOY_ITEM", "DEPLOY ITEM" }, { "", id, words } } };
    };
    const auto shoots = [](const char* id, const char* words) { return std::array<TcHeldLine, 2>{ { { "", id, words }, {} } }; };
    using G = KitGadgetId;
    switch (g) {
    case G::AmmoBox: case G::MedkitBag: case G::Mortar: return deploy();
    case G::EodBot:        return deploy("ID_H_MES_FLOW_REMOTE_REPAIRS", "REMOTE REPAIRS");
    case G::Mav:           return deploy("ID_H_MES_FLOW_AERIAL_RECON", "AERIAL RECON");
    case G::Soflam:        return deploy("ID_H_MES_FLOW_LASER_DESIGNATOR", "LASER DESIGNATOR");
    case G::RadioBeacon:   return deploy("ID_H_MES_FLOW_MOBILE_SPAWN", "MOBILE SPAWN");
    case G::TugsSensor:    return deploy("ID_H_MES_FLOW_MOTION_SENSOR", "MOTION SENSOR");
    case G::Claymore:      return deploy("ID_H_MES_FLOW_INFANTRY_MINE", "INFANTRY MINE");
    case G::AtMine:        return deploy("ID_H_MES_FLOW_VEHICLE_MINE", "VEHICLE MINE");
    case G::C4Explosive:   return { { { c4_as_in_tc ? "RMB" : "LMB", "ID_H_MES_FLOW_THROW", "THROW" }, { c4_as_in_tc ? "LMB" : "RMB", "ID_H_MES_FLOW_DETONATE", "DETONATE" } } };
    case G::Defibrillator: return { { { "LMB", "ID_H_MES_FLOW_REVIVE", "REVIVE" }, {} } };
    case G::RepairTorch:   return { { { "LMB", "ID_H_MES_FLOW_REPAIR", "REPAIR" }, {} } };
    case G::AtLauncher:    return ru ? shoots("ID_P_WCAL_85MMPG7VL", "85MM PG-7VL") : shoots("ID_P_WCAL_83MMHEDP", "83MM HEDP");
    case G::AaMissile:     return ru ? shoots("ID_P_WCAL_IGLA", "72MM HE") : shoots("ID_P_WCAL_STINGER", "70MM HE");
    case G::Javelin:       return shoots("ID_P_WCAL_127MMHEAT", "127MM HEAT");
    case G::M320GrenadeLauncher: return shoots("ID_P_WCAL_40MMFRAG", "40MM FRAG");
    case G::M320Smoke:     return shoots("ID_P_WCAL_40MMSMOKE", "40MM SMOKE");
    case G::M320Buckshot:  return shoots("ID_P_WCAL_40MMFLECHETTE", "40MM FLECHETTE");
    case G::M26Buckshot: case G::M26Flechette: case G::M26Frag: case G::M26Slug: return shoots("ID_P_WCAL_12G", "12 GAUGE");
    case G::Crossbow: case G::CrossbowScoped: return shoots("ID_P_AMMO_BOLTS", "BOLTS");
    default: return {};
    }
}

// A weapon of Gun Master's list: TcGunMasterHud::Weapon
inline TcUiName TcListedUi(uint8_t held, uint8_t id, uint8_t team) {
    switch (held) {
    case 0u: return TcPrimaryUi(static_cast<PrimaryWeaponId>(id));
    case 1u: return TcSidearmUi(id, team);
    case 2u: return TcGadgetUi(static_cast<KitGadgetId>(id), team);
    default: return TcKnifeUi(0u);
    }
}

inline TcUiName TcOpticUi(OpticAttachment o) {
    using O = OpticAttachment;
    switch (o) {
    case O::EOTech552:    return {"weaponaccessory/eotech", "ID_P_ANAME_EOTECH", "ID_P_ADESC_EOTECH", "Holographic (HOLO)"};
    case O::Rx01Reflex:   return {"weaponaccessory/rx01", "ID_P_ANAME_RX01", "ID_P_ADESC_RX01", "Reflex (RDS)"};
    case O::Kobra:        return {"weaponaccessory/kobra", "ID_P_ANAME_KOBRA", "ID_P_ADESC_KOBRA", "KOBRA (RDS)"};
    case O::M145_34x:     return {"weaponaccessory/m145", "ID_P_ANAME_M145", "ID_P_ADESC_M145", "M145 (3.4x)"};
    case O::Acog4x:       return {"weaponaccessory/acog", "ID_P_ANAME_ACOG", "ID_P_ADESC_ACOG", "ACOG (4x)"};
    case O::RifleScope8x: return {"weaponaccessory/riflescope", "ID_P_ANAME_SNIPERRIFLE", "ID_P_ADESC_SNIPERRIFLE", "Rifle Scope (8x)"};
    case O::PkAs:         return {"weaponaccessory/pkas", "ID_P_ANAME_PKAS", "ID_P_ADESC_PKAS", "PKA-S (HOLO)"};
    case O::PkA:          return {"weaponaccessory/pka", "ID_P_ANAME_PKA", "ID_P_ADESC_PKA", "PK-A (3.4x)"};
    case O::Pso1:         return {"weaponaccessory/pso", "ID_P_ANAME_PSO", "ID_P_ADESC_PSO", "PSO-1 (4x)"};
    case O::Irnv:         return {"weaponaccessory/envgscope", "ID_P_ANAME_IRNV", "ID_P_ADESC_IRNV", "IRNV (IR 1x)"};
    case O::Pks07:        return {"weaponaccessory/pks07", "ID_P_ANAME_PKS", "ID_P_ADESC_PKS", "PKS-07 (7x)"};
    case O::Ballistic12x: return {"weaponaccessory/ballistic", "ID_P_ANAME_BALL", "ID_P_ADESC_BALL", "Ballistic (12x)"};
    case O::RifleScope6x: return {"weaponaccessory/riflescope", "ID_P_ANAME_RIFLE", "ID_P_ADESC_RIFLE", "Rifle Scope (6x)"};
    case O::Ballistic20x: return {"weaponaccessory/ballistic", "", "ID_P_ADESC_BALL", "Ballistic (20x)"};
    default:              return {"weaponaccessory/noselection", "ID_P_ANAME_NOOPTIC", "ID_P_ADESC_NOOPTIC", "Iron Sights"};
    }
}

inline TcUiName TcSlot2Ui(UnderbarrelAttachment u) {
    using U = UnderbarrelAttachment;
    switch (u) {
    case U::Foregrip:        return {"weaponaccessory/foregrip", "ID_P_ANAME_FOREGRIP", "ID_P_ADESC_FOREGRIP", "Foregrip"};
    case U::LaserSight:      return {"weaponaccessory/targetpointer", "ID_P_ANAME_LASER", "ID_P_ADESC_LASER", "Laser Sight"};
    case U::Bipod:           return {"weaponaccessory/bipod", "ID_P_ANAME_BIPOD", "ID_P_ADESC_BIPOD", "Bipod"};
    case U::StraightPull:    return {"weaponaccessory/straightbolt", "ID_P_ANAME_BOLT", "ID_P_ADESC_BOLT", "Straight Pull Bolt"};
    case U::TacticalLight:   return {"weaponaccessory/flashlight", "ID_P_ANAME_LIGHT", "ID_P_ADESC_LIGHT", "Tactical Light"};
    case U::ExtendedMag:     return {"weaponaccessory/extendedmag", "ID_P_ANAME_MAG", "ID_P_ADESC_MAG", "Extended Mag"};
    case U::FlashSuppressor: return {"weaponaccessory/flashsupressor", "ID_P_ANAME_SUPPRESS", "ID_P_ADESC_SUPPRESS", "Flash Supp."};
    case U::Suppressor:      return {"weaponaccessory/soundsupressor", "ID_P_ANAME_SILENCER", "ID_P_ADESC_SILENCER", "Suppressor"};
    default:                 return {"weaponaccessory/noselection", "ID_P_ANAME_NOPRIMARY", "ID_P_ADESC_NOPRIMARY", "No Primary"};
    }
}

inline TcUiName TcSlot3Ui(BarrelAttachment b) {
    using B = BarrelAttachment;
    switch (b) {
    case B::Suppressor:      return {"weaponaccessory/soundsupressor", "ID_P_ANAME_SILENCER", "ID_P_ADESC_SILENCER", "Suppressor"};
    case B::HeavyBarrel:     return {"weaponaccessory/barrel", "ID_P_ANAME_BARREL", "ID_P_ADESC_BARREL", "Heavy Barrel"};
    case B::FlashSuppressor: return {"weaponaccessory/flashsupressor", "ID_P_ANAME_SUPPRESS", "ID_P_ADESC_SUPPRESS", "Flash Supp."};
    case B::LaserSight:      return {"weaponaccessory/targetpointer", "ID_P_ANAME_LASER", "ID_P_ADESC_LASER", "Laser Sight"};
    case B::TacticalLight:   return {"weaponaccessory/flashlight", "ID_P_ANAME_LIGHT", "ID_P_ADESC_LIGHT", "Tactical Light"};
    case B::ExtendedMag:     return {"weaponaccessory/extendedmag", "ID_P_ANAME_MAG", "ID_P_ADESC_MAG", "Extended Mag"};
    case B::Buckshot:        return {"weaponaccessory/buck", "ID_P_ANAME_BUCK", "ID_P_ADESC_BUCK", "12G Buckshot"};
    case B::Flechette:       return {"weaponaccessory/flechette", "ID_P_ANAME_FLECHETTE", "ID_P_ADESC_FLECHETTE", "12G Flechette"};
    case B::FragShells:      return {"weaponaccessory/frag", "ID_P_ANAME_FRAG", "ID_P_ADESC_FRAG", "12G Frag"};
    case B::Slug:            return {"weaponaccessory/slug", "ID_P_ANAME_SLUG", "ID_P_ADESC_SLUG", "12G Slug"};
    default:                 return {"weaponaccessory/noselection", "ID_P_ANAME_NOSECONDARY", "ID_P_ADESC_NOSECONDARY", "No Secondary"};
    }
}

// A bolt of the crossbow. On the display TC shows those that are along in a column, instead of the fire modes
inline TcUiName TcBoltUi(uint8_t bolt) {
    switch (static_cast<CrossbowBolt>(bolt)) {
    case CrossbowBolt::Scan:      return {"weaponaccessory/crossbowbolt_scan", "ID_P_ANAME_BOLT_SCAN", "ID_P_ADESC_BOLT_SCAN", "Scan Bolt"};
    case CrossbowBolt::Explosive: return {"weaponaccessory/crossbowbolt_he", "ID_P_ANAME_BOLT_HE", "ID_P_ADESC_BOLT_HE", "HE Bolt"};
    case CrossbowBolt::Balanced:  return {"weaponaccessory/crossbowbolt_ba", "ID_P_ANAME_BOLT_BA", "ID_P_ADESC_BOLT_BA", "BA Bolt"};
    default:                      return {"weaponaccessory/crossbowbolt_arrow", "ID_P_ANAME_BOLT_STANDARD", "ID_P_ADESC_BOLT_STANDARD", "Bolt"};
    }
}
inline constexpr const char* kTcBoltMarks[kCrossbowBolts] = { "ui/art/hud/bolt_normal", "ui/art/hud/bolt_scan", "ui/art/hud/bolt_explosive", "ui/art/hud/bolt_balanced" };

inline TcUiName TcSpecUi(uint8_t spec) {
    static constexpr TcUiName kOwn[8] = {
        {"weaponaccessory/noselection", "ID_P_SNAME_NoSpec", "ID_P_SDESC_NoSpec", "NONE"},
        {"specializations/sprint", "ID_P_SNAME_Sprint", "ID_P_SDESC_Sprint", "SPRNT"},
        {"specializations/clips", "ID_P_SNAME_Clips", "ID_P_SDESC_Clips", "AMMO"},
        {"specializations/explosiveresist", "ID_P_SNAME_ExplRes", "ID_P_SDESC_ExplRes", "FLAK"},
        {"specializations/explosives", "ID_P_SNAME_Expl", "ID_P_SDESC_Expl", "EXPL"},
        {"specializations/supprboost", "ID_P_SNAME_Suppr", "ID_P_SDESC_Suppr", "SUPR"},
        {"specializations/supprresist", "ID_P_SNAME_SuppRes", "ID_P_SDESC_SuppRes", "COVR"},
        {"specializations/grenade", "ID_P_SNAME_Gren", "ID_P_SDESC_Gren", "FRAG"},
    };
    static constexpr TcUiName kSquad[8] = {
        kOwn[0],
        {"specializations/sprint2", "ID_P_SNAME_Sprint2", "ID_P_SDESC_Sprint2", "SQD SPRNT"},
        {"specializations/clips2", "ID_P_SNAME_Clips2", "ID_P_SDESC_Clips2", "SQD AMMO"},
        {"specializations/explosiveresist2", "ID_P_SNAME_ExplRes2", "ID_P_SDESC_ExplRes2", "SQD FLAK"},
        {"specializations/explosives2", "ID_P_SNAME_Expl2", "ID_P_SDESC_Expl2", "SQD EXPL"},
        {"specializations/supprboost2", "ID_P_SNAME_Suppr2", "ID_P_SDESC_Suppr2", "SQD SUPR"},
        {"specializations/supprresist2", "ID_P_SNAME_SuppRes2", "ID_P_SDESC_SuppRes2", "SQD COVR"},
        {"specializations/grenade2", "ID_P_SNAME_Gren2", "ID_P_SDESC_Gren2", "SQD FRAG"},
    };
    return TcSpecIsSquad(spec) ? kSquad[spec & 7u] : kOwn[spec < 8u ? spec : 0u];
}

inline TcUiName TcCamoUi(SoldierCamoId camo, uint8_t team) {
    const bool ru = team != 0u && (team & 1u) == 0u; // sides 2 and 4 of Squad Deathmatch
    using C = SoldierCamoId;
    switch (camo) {
    case C::Desert:   return {"camo/default", "", "ID_P_CAMO_DESC_CAMO_DEFAULT", "DESERT PATTERN"};
    case C::Desert02: return {"camo/camo8", "ID_P_CAMO_NAME_CAMO8", "ID_P_CAMO_DESC_CAMO8", "DESERT KHAKI"};
    case C::DrPepper: return {"camo/camo_pepper", "ID_P_CAMO_NAME_PEPPER", "ID_P_CAMO_DESC_PEPPER", "DR PEPPER"};
    case C::ExpForce: return {"camo/camo4", "ID_P_CAMO_NAME_CAMO4", "ID_P_CAMO_DESC_CAMO4", "EXPEDITIONARY FORCE"};
    case C::Green:    return {"camo/camo3", "ID_P_CAMO_NAME_CAMO3", "ID_P_CAMO_DESC_CAMO3", "ARMY GREEN"};
    case C::Jungle:   return {"camo/camo7", "ID_P_CAMO_NAME_CAMO7", "ID_P_CAMO_DESC_CAMO7", "JUNGLE PATTERN"};
    case C::Navy:     return {"camo/camo6", "ID_P_CAMO_NAME_CAMO6", "ID_P_CAMO_DESC_CAMO6", "NAVY BLUE"};
    case C::SpecOps:  return {"camo/camo11", "ID_P_CAMO_NAME_CAMO11", "ID_P_CAMO_DESC_CAMO11", "SPEC OPS BLACK"};
    case C::Para:     return {"camo/camo5", "ID_P_CAMO_NAME_CAMO5", "ID_P_CAMO_DESC_CAMO5", "PARATROOPER"};
    case C::Ranger:   return {"camo/camo2", "ID_P_CAMO_NAME_CAMO2", "ID_P_CAMO_DESC_CAMO2", "RANGER CAMO"};
    case C::SpecAct:  return {"camo/camo_specact", "ID_P_CAMO_NAME_CAMO_SPECACT", "ID_P_CAMO_DESC_CAMO_SPECACT", "SPECACT"};
    case C::Urban:    return {"camo/camo9", "ID_P_CAMO_NAME_CAMO9", "ID_P_CAMO_DESC_CAMO9", "URBAN PATTERN"};
    case C::Veteran:  return {"camo/camo10", "ID_P_CAMO_NAME_CAMO10", "ID_P_CAMO_DESC_CAMO10", "VETERAN KIT"};
    case C::Wood01:   return {"camo/camo1", "ID_P_CAMO_NAME_CAMO1", "ID_P_CAMO_DESC_CAMO1", "WOODLAND PATTERN"};
    case C::Xp2Abu:   return ru ? TcUiName{"specializations/camo/premiumcamo_berkut", "ID_P_CAMO_NAME_PREMIUM3", "ID_P_CAMO_DESC_CAMO_PREMIUM3", "BERKUT CAMO"}
                                : TcUiName{"specializations/camo/premiumcamo_abu", "", "", "AIRMAN CAMO"};
    case C::Xp2Atacs: return ru ? TcUiName{"specializations/camo/premiumcamo_digiflora", "ID_P_CAMO_NAME_PREMIUM4", "ID_P_CAMO_DESC_CAMO_PREMIUM4", "DIGITAL WOODLAND CAMO"}
                                : TcUiName{"specializations/camo/premiumcamo_atacs", "", "", "TACTICAL CAMO"};
    case C::Xp2DsrtTiger: return ru ? TcUiName{"specializations/camo/premiumcamo_kamysh", "ID_P_CAMO_NAME_PREMIUM6", "ID_P_CAMO_DESC_CAMO_PREMIUM6", "WOODLAND STRIPE PATTERN"}
                                    : TcUiName{"specializations/camo/premiumcamo_deserttiger", "", "", "DESERT STRIPE CAMO"};
    case C::Xp2Nwu:   return ru ? TcUiName{"specializations/camo/premiumcamo_partizan", "ID_P_CAMO_NAME_PREMIUM8", "ID_P_CAMO_DESC_CAMO_PREMIUM8", "WOODLAND OAK"}
                                : TcUiName{"specializations/camo/premiumcamo_nwu", "", "", "NAVY BLUE DIGITAL CAMO"};
    default:          return {"camo/default", "ID_P_CAMO_NAME_CAMO_DEFAULT", "ID_P_CAMO_DESC_CAMO_DEFAULT", "DEFAULT CAMO"};
    }
}

// Pictures of a weapon known only by the name shown on the kill card. Empty when there is none.
inline const char* TcPictureOfWeapon(std::string_view name, uint8_t team) {
    auto same = [&](const char* b) {
        const size_t n = std::strlen(b);
        if (n != name.size()) return false;
        for (size_t i = 0u; i < n; ++i) {
            if (std::toupper(static_cast<unsigned char>(name[i])) != std::toupper(static_cast<unsigned char>(b[i]))) return false;
        }
        return true;
    };
    for (size_t i = 1u; i < kTcPrimaryCount; ++i) if (same(kTcPrimaries[i].name)) return TcPrimaryUi(static_cast<PrimaryWeaponId>(i)).picture;
    for (size_t i = 1u; i < kTcSidearmCount; ++i) if (same(kTcSidearms[i].name)) return TcSidearmUi(static_cast<uint8_t>(i), team).picture;
    for (uint8_t side : {static_cast<uint8_t>(1u), static_cast<uint8_t>(2u)}) {
        for (uint32_t g = 1u; g < static_cast<uint32_t>(KitGadgetId::Count); ++g) {
            const TcUiName n = TcGadgetUi(static_cast<KitGadgetId>(g), side);
            if (n.picture[0] && same(n.name)) return n.picture;
        }
    }
    if (same(kTcKnifeNames[1])) return TcKnifeUi(1u).picture;
    if (same("KNIFE") || same("COMBAT KNIFE") || same("TAKEDOWN")) return TcKnifeUi(0u).picture;
    if (same("M67 GRENADE") || same("M67") || same("GRENADE") || same("FRAG GRENADE")) return "weapons/grenade";
    return "";
}

} // namespace turncoat

#pragma once

#include "ai_players.h"
#include "tc_arsenal.h"
#include "tc_names.h"
#include "tc_server_rules.h"
#include "tc_ui_draw.h"
#include "branding.h"
#include "math.h"
#include "player_options.h"
#include "../input/key_bindings.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace turncoat {

// Table of indices, one per enum value, that starts out as "none" (-1) however long it is.
template <size_t N>
struct IndexTable {
    int32_t v[N];
    constexpr IndexTable() : v{} { for (int32_t& x : v) x = -1; }
    constexpr int32_t& operator[](size_t i) { return v[i]; }
    constexpr const int32_t& operator[](size_t i) const { return v[i]; }
    static constexpr size_t size() { return N; }
    constexpr void fill(int32_t x) { for (int32_t& e : v) e = x; }
    constexpr int32_t* begin() { return v; }
    constexpr int32_t* end() { return v + N; }
    constexpr const int32_t* begin() const { return v; }
    constexpr const int32_t* end() const { return v + N; }
};

// ============================================================================
// App Flow, Game Modes & Kits (TC2 Next v2)
// ============================================================================

enum class AppScreen : uint8_t {
    MainMenu = 0,
    SingleplayerSetup = 1,
    ServerBrowser = 2,
    Options = 3,
    Loading = 4,
    DeployScreen = 5,
    Playing = 6,
    PauseMenu = 7,
    DeathCam = 8,
    RoundEnd = 9
};

enum class GameMode : uint8_t {
    Conquest = 0,
    Coop = 1,
    ZombieHorde = 2,
    Rush = 3,
    SquadRush = 4,
    TeamDeathmatch = 5,
    SquadDeathmatch = 6,
    Domination = 7,
    GunMaster = 8,
    Count = 9
};

// Rush and Squad Rush share their M-COM rules.
inline bool IsRushMode(GameMode m) { return m == GameMode::Rush || m == GameMode::SquadRush; }
// Gun Master is a deathmatch as far as the ground goes; what counts there is who gets through the list of weapons first.
inline bool IsDeathmatchMode(GameMode m) { return m == GameMode::TeamDeathmatch || m == GameMode::SquadDeathmatch || m == GameMode::GunMaster; }
// Domination is Conquest without bases, in the buildings of Close Quarters: nobody deploys at the flags, everybody somewhere safe.
inline bool IsConquestMode(GameMode m) { return m == GameMode::Conquest || m == GameMode::Domination; }

// Squad Deathmatch is fought by four sides, every other mode by two. Sides are numbered from 1.
constexpr uint32_t kMaxSides = 4u;
inline uint32_t SidesOf(GameMode m) { return m == GameMode::SquadDeathmatch ? kMaxSides : 2u; }
inline size_t SideIndex(uint32_t side) { return side >= 1u && side <= kMaxSides ? side - 1u : 0u; }
// Sides 1 and 3 wear the uniform of the US and carry its things (1), sides 2 and 4 those of the RU (2)
inline uint8_t UniformOf(uint32_t side) { return side != 0u && (side & 1u) == 0u ? 2u : 1u; }
// Whose turn it is after this side, of so many
inline uint8_t NextSide(uint32_t side, uint32_t sides) { return static_cast<uint8_t>(1u + (SideIndex(side) + 1u) % sides); }

enum class KitId : uint8_t {
    Assault = 0,
    Support = 1,
    AntiTank = 2,
    Sniper = 3,
    Medic = 4,
    Count = 5
};

enum class TcSoldierClass : uint8_t {
    Assault = 0,
    Engineer = 1,
    Support = 2,
    Recon = 3,
    Count = 4
};

inline const char* TcSoldierClassName(TcSoldierClass cls) {
    switch (cls) {
    case TcSoldierClass::Assault: return "ASSAULT";
    case TcSoldierClass::Engineer: return "ENGINEER";
    case TcSoldierClass::Support: return "SUPPORT";
    case TcSoldierClass::Recon: return "RECON";
    default: return "ASSAULT";
    }
}

inline TcSoldierClass KitToTcSoldierClass(KitId kit) {
    switch (kit) {
    case KitId::Assault:
    case KitId::Medic:
        return TcSoldierClass::Assault;
    case KitId::AntiTank:
        return TcSoldierClass::Engineer;
    case KitId::Support:
        return TcSoldierClass::Support;
    case KitId::Sniper:
        return TcSoldierClass::Recon;
    default:
        return TcSoldierClass::Assault;
    }
}

enum class SoldierCamoId : uint8_t {
    AutoDefault = 0,
    Desert = 1,      // _desert (US: MARPAT Desert, RU: Surpat)
    Desert02 = 2,    // _desert02 (sand06 / sand07)
    DrPepper = 3,    // _drpepper (US: UCP, RU: Izom)
    ExpForce = 4,    // _expforce (US: Desert01, RU: Camo01)
    Green = 5,       // _green (green09 / green10)
    Jungle = 6,      // _jungle (US: Woodland, RU: Woodland01)
    Navy = 7,        // _navy (greenblue02 / greenblue03)
    SpecOps = 8,     // _ninja (black04)
    Para = 9,        // _para (US: Multicam, RU: Rastr)
    Ranger = 10,     // _ranger (US: ACUPAT, RU: Izlom)
    SpecAct = 11,    // _specact (Woodland / Tiger)
    Urban = 12,      // _urban (urban01)
    Veteran = 13,    // _veteran (US: Mitchell, RU: Digital)
    Wood01 = 14,     // _wood01 (US: MARPAT Wood, RU: Partizan01)
    Xp2Abu = 15,     // _xp2_abu (US) / _xp2_berkut (RU)
    Xp2Atacs = 16,   // _xp2_atacs (US) / _xp2_digiflora (RU)
    Xp2DsrtTiger = 17, // _xp2_dsrttiger (US) / _xp2_kamysh (RU)
    Xp2Nwu = 18,     // _xp2_nwu (US) / _xp2_partizan (RU)
    Count = 19
};

inline SoldierCamoId ClampSoldierCamo(uint8_t raw) {
    return (raw < static_cast<uint8_t>(SoldierCamoId::Count))
        ? static_cast<SoldierCamoId>(raw)
        : SoldierCamoId::AutoDefault;
}

inline const char* SoldierCamoSuffix(SoldierCamoId camo, uint8_t team = 1) {
    switch (camo) {
    case SoldierCamoId::AutoDefault:
    case SoldierCamoId::Desert:       return "_desert";
    case SoldierCamoId::Desert02:     return "_desert02";
    case SoldierCamoId::DrPepper:     return "_drpepper";
    case SoldierCamoId::ExpForce:     return "_expforce";
    case SoldierCamoId::Green:        return "_green";
    case SoldierCamoId::Jungle:       return "_jungle";
    case SoldierCamoId::Navy:         return "_navy";
    case SoldierCamoId::SpecOps:      return "_ninja";
    case SoldierCamoId::Para:         return "_para";
    case SoldierCamoId::Ranger:       return "_ranger";
    case SoldierCamoId::SpecAct:      return "_specact";
    case SoldierCamoId::Urban:        return "_urban";
    case SoldierCamoId::Veteran:      return "_veteran";
    case SoldierCamoId::Wood01:       return "_wood01";
    case SoldierCamoId::Xp2Abu:       return (team == 2) ? "_xp2_berkut" : "_xp2_abu";
    case SoldierCamoId::Xp2Atacs:     return (team == 2) ? "_xp2_digiflora" : "_xp2_atacs";
    case SoldierCamoId::Xp2DsrtTiger: return (team == 2) ? "_xp2_kamysh" : "_xp2_dsrttiger";
    case SoldierCamoId::Xp2Nwu:       return (team == 2) ? "_xp2_partizan" : "_xp2_nwu";
    default:                          return "_desert";
    }
}

inline const char* SoldierCamoName(SoldierCamoId camo, uint8_t team = 1) {
    switch (camo) {
    case SoldierCamoId::AutoDefault:  return "DEFAULT";
    case SoldierCamoId::Desert:       return (team == 2) ? "SURPAT" : "MARPAT DESERT";
    case SoldierCamoId::Desert02:     return "DESERT TAN";
    case SoldierCamoId::DrPepper:     return (team == 2) ? "IZOM" : "UCP DIGITAL";
    case SoldierCamoId::ExpForce:     return "EXPEDITIONARY";
    case SoldierCamoId::Green:        return "OLIVE DRAB";
    case SoldierCamoId::Jungle:       return "JUNGLE WOODLAND";
    case SoldierCamoId::Navy:         return "NAVY BLUE";
    case SoldierCamoId::SpecOps:      return "SPEC OPS BLACK";
    case SoldierCamoId::Para:         return (team == 2) ? "RASTR" : "MULTICAM";
    case SoldierCamoId::Ranger:       return (team == 2) ? "IZLOM" : "RANGER ACU";
    case SoldierCamoId::SpecAct:      return "SPECACT";
    case SoldierCamoId::Urban:        return "URBAN STRIPE";
    case SoldierCamoId::Veteran:      return (team == 2) ? "DIGITAL FLORA" : "MITCHELL";
    case SoldierCamoId::Wood01:       return (team == 2) ? "PARTIZAN" : "MARPAT WOOD";
    case SoldierCamoId::Xp2Abu:       return (team == 2) ? "BERKUT" : "ABU TIGER";
    case SoldierCamoId::Xp2Atacs:     return (team == 2) ? "DIGI FLORA" : "A-TACS";
    case SoldierCamoId::Xp2DsrtTiger: return (team == 2) ? "KAMYSH" : "DESERT TIGER";
    case SoldierCamoId::Xp2Nwu:       return (team == 2) ? "XP2 PARTIZAN" : "NAVY NWU";
    default:                          return "DEFAULT";
    }
}

inline const char* SoldierCamoIniKey(SoldierCamoId camo) {
    switch (camo) {
    case SoldierCamoId::AutoDefault:  return "default";
    case SoldierCamoId::Desert:       return "desert";
    case SoldierCamoId::Desert02:     return "desert02";
    case SoldierCamoId::DrPepper:     return "drpepper";
    case SoldierCamoId::ExpForce:     return "expforce";
    case SoldierCamoId::Green:        return "green";
    case SoldierCamoId::Jungle:       return "jungle";
    case SoldierCamoId::Navy:         return "navy";
    case SoldierCamoId::SpecOps:      return "specops";
    case SoldierCamoId::Para:         return "para";
    case SoldierCamoId::Ranger:       return "ranger";
    case SoldierCamoId::SpecAct:      return "specact";
    case SoldierCamoId::Urban:        return "urban";
    case SoldierCamoId::Veteran:      return "veteran";
    case SoldierCamoId::Wood01:       return "wood01";
    case SoldierCamoId::Xp2Abu:       return "xp2_abu";
    case SoldierCamoId::Xp2Atacs:     return "xp2_atacs";
    case SoldierCamoId::Xp2DsrtTiger: return "xp2_dsrttiger";
    case SoldierCamoId::Xp2Nwu:       return "xp2_nwu";
    default:                          return "default";
    }
}

enum class PrimaryWeaponId : uint8_t {
    KitDefault = 0,
    Xp1Famas = 1,
    Xp1L85A2 = 2,
    Xp1Hk53 = 3,
    Xp1Pp19 = 4,
    Xp1Jackhammer = 5,
    Xp1Qbb95 = 6,
    Xp1Mg36 = 7,
    Xp1Qbz95b = 8,
    Xp1Qbu88 = 9,
    Xp1L96 = 10,
    Xp2Acr = 11,
    Xp2SteyrAug = 12,
    Xp2ScarL = 13,
    Xp2Mtar = 14,
    Xp2L86 = 15,
    Xp2Lsat = 16,
    Xp2Hk417 = 17,
    Xp2Mp5k = 18,
    Xp2Jng90 = 19,
    Xp2Spas12 = 20,
    // Wave A R5: Engineer Carbine / PDW Primaries (21..26)
    G36C = 21,
    Aks74u = 22,
    Sg553 = 23,
    A91 = 24,
    Mp7 = 25,
    P90 = 26,
    // The rest of TC's guns (details in tc_arsenal.h)
    M16A3 = 27, M416 = 28, Aek971 = 29, M16A4 = 30, F2000 = 31, An94 = 32, G3A3 = 33, Kh2002 = 34, Ak74m = 35,
    M4A1 = 36, ScarH = 37, M4 = 38,
    M27Iar = 39, M249 = 40, Pecheneg = 41, M240B = 42, M60E4 = 43, Type88 = 44, Rpk74m = 45,
    Mk11 = 46, Sv98 = 47, Sks = 48, M40A5 = 49, M98B = 50, M39Emr = 51, Svd = 52,
    R870 = 53, M1014 = 54, Saiga12k = 55, Dao12 = 56, Usas12 = 57,
    Pp2000 = 58, Ump45 = 59, PdwR = 60, AsVal = 61,
    Count = 62
};
static_assert(kTcPrimaryCount == static_cast<size_t>(PrimaryWeaponId::Count));

inline const TcPrimaryInfo& TcPrimary(PrimaryWeaponId id) {
    const size_t i = static_cast<size_t>(id);
    return kTcPrimaries[i < kTcPrimaryCount ? i : 0u];
}

inline uint8_t KitClassBit(KitId kit) {
    switch (KitToTcSoldierClass(kit)) {
    case TcSoldierClass::Engineer: return kClsEngineer;
    case TcSoldierClass::Support:  return kClsSupport;
    case TcSoldierClass::Recon:    return kClsRecon;
    default:                        return kClsAssault;
    }
}

// What a class carries on a TC map before the player picks something else.
inline PrimaryWeaponId TcDefaultPrimary(KitId kit, uint8_t team) {
    const bool ru = UniformOf(team) == 2u;
    switch (KitToTcSoldierClass(kit)) {
    case TcSoldierClass::Engineer: return ru ? PrimaryWeaponId::Aks74u : PrimaryWeaponId::M4A1;
    case TcSoldierClass::Support:  return ru ? PrimaryWeaponId::Rpk74m : PrimaryWeaponId::M27Iar;
    case TcSoldierClass::Recon:    return ru ? PrimaryWeaponId::Svd : PrimaryWeaponId::Mk11;
    default:                        return ru ? PrimaryWeaponId::Ak74m : PrimaryWeaponId::M16A3;
    }
}

inline PrimaryWeaponId ClampPrimaryWeaponId(uint32_t raw) {
    return (raw < static_cast<uint32_t>(PrimaryWeaponId::Count))
        ? static_cast<PrimaryWeaponId>(raw)
        : PrimaryWeaponId::KitDefault;
}

inline bool IsPrimaryWeaponValidForKit(KitId kit, PrimaryWeaponId id) {
    if (id > PrimaryWeaponId::P90 && id < PrimaryWeaponId::Count) {
        return (TcPrimary(id).classes & KitClassBit(kit)) != 0u;
    }
    switch (id) {
    case PrimaryWeaponId::KitDefault:
    case PrimaryWeaponId::Mp7:
    case PrimaryWeaponId::P90:
    case PrimaryWeaponId::Xp1Pp19:
    case PrimaryWeaponId::Xp1Jackhammer:
    case PrimaryWeaponId::Xp2Mp5k:
    case PrimaryWeaponId::Xp2Spas12:
        return true;
    case PrimaryWeaponId::Xp1Famas:
    case PrimaryWeaponId::Xp1L85A2:
    case PrimaryWeaponId::Xp2SteyrAug:
    case PrimaryWeaponId::Xp2ScarL:
        return kit == KitId::Assault || kit == KitId::Medic;
    case PrimaryWeaponId::Xp1Hk53:
    case PrimaryWeaponId::Xp1Qbz95b:
    case PrimaryWeaponId::Xp2Acr:
    case PrimaryWeaponId::Xp2Mtar:
    case PrimaryWeaponId::G36C:
    case PrimaryWeaponId::Aks74u:
    case PrimaryWeaponId::Sg553:
    case PrimaryWeaponId::A91:
        return kit == KitId::AntiTank;
    case PrimaryWeaponId::Xp1Qbb95:
    case PrimaryWeaponId::Xp1Mg36:
    case PrimaryWeaponId::Xp2L86:
    case PrimaryWeaponId::Xp2Lsat:
        return kit == KitId::Support;
    case PrimaryWeaponId::Xp1Qbu88:
    case PrimaryWeaponId::Xp1L96:
    case PrimaryWeaponId::Xp2Hk417:
    case PrimaryWeaponId::Xp2Jng90:
        return kit == KitId::Sniper;
    default:
        return false;
    }
}

inline const char* PrimaryWeaponIdName(PrimaryWeaponId id, KitId kit = KitId::Assault) {
    switch (id) {
    case PrimaryWeaponId::KitDefault:
        switch (kit) {
        case KitId::Assault:  return "M4A1";
        case KitId::Support:  return "M249 SAW";
        case KitId::AntiTank: return "G36C / AKS-74u";
        case KitId::Sniper:   return "M40A5";
        case KitId::Medic:    return "M416";
        default:              return "KIT DEFAULT";
        }
    case PrimaryWeaponId::Xp1Famas:      return "FAMAS";
    case PrimaryWeaponId::Xp1L85A2:      return "L85A2";
    case PrimaryWeaponId::Xp1Hk53:       return "HK53";
    case PrimaryWeaponId::Xp1Pp19:       return "PP-19";
    case PrimaryWeaponId::Xp1Jackhammer: return "MK3A1";
    case PrimaryWeaponId::Xp1Qbb95:      return "QBB-95";
    case PrimaryWeaponId::Xp1Mg36:       return "MG36";
    case PrimaryWeaponId::Xp1Qbz95b:     return "QBZ-95B";
    case PrimaryWeaponId::Xp1Qbu88:      return "QBU-88";
    case PrimaryWeaponId::Xp1L96:        return "L96";
    case PrimaryWeaponId::Xp2Acr:        return "ACW-R";
    case PrimaryWeaponId::Xp2SteyrAug:   return "AUG A3";
    case PrimaryWeaponId::Xp2ScarL:      return "SCAR-L";
    case PrimaryWeaponId::Xp2Mtar:       return "MTAR-21";
    case PrimaryWeaponId::Xp2L86:        return "L86A2";
    case PrimaryWeaponId::Xp2Lsat:       return "LSAT";
    case PrimaryWeaponId::Xp2Hk417:      return "M417";
    case PrimaryWeaponId::Xp2Mp5k:       return "M5K";
    case PrimaryWeaponId::Xp2Jng90:      return "JNG-90";
    case PrimaryWeaponId::Xp2Spas12:     return "SPAS-12";
    case PrimaryWeaponId::G36C:          return "G36C";
    case PrimaryWeaponId::Aks74u:        return "AKS-74u";
    case PrimaryWeaponId::Sg553:         return "SG553";
    case PrimaryWeaponId::A91:           return "A-91";
    case PrimaryWeaponId::Mp7:           return "MP7";
    case PrimaryWeaponId::P90:           return "P90";
    default:                             return TcPrimary(id).name;
    }
}

inline const char* PrimaryWeaponIdName(uint16_t id, KitId kit = KitId::Assault) {
    return PrimaryWeaponIdName(ClampPrimaryWeaponId(static_cast<uint32_t>(id)), kit);
}

inline const char* PrimaryWeaponIdIniKey(PrimaryWeaponId id) {
    switch (id) {
    case PrimaryWeaponId::KitDefault:    return "default";
    case PrimaryWeaponId::Xp1Famas:      return "xp1_famas";
    case PrimaryWeaponId::Xp1L85A2:      return "xp1_l85a2";
    case PrimaryWeaponId::Xp1Hk53:       return "xp1_hk53";
    case PrimaryWeaponId::Xp1Pp19:       return "xp1_pp19";
    case PrimaryWeaponId::Xp1Jackhammer: return "xp1_jackhammer";
    case PrimaryWeaponId::Xp1Qbb95:      return "xp1_qbb95";
    case PrimaryWeaponId::Xp1Mg36:       return "xp1_mg36";
    case PrimaryWeaponId::Xp1Qbz95b:     return "xp1_qbz95b";
    case PrimaryWeaponId::Xp1Qbu88:      return "xp1_qbu88";
    case PrimaryWeaponId::Xp1L96:        return "xp1_l96";
    case PrimaryWeaponId::Xp2Acr:        return "xp2_acr";
    case PrimaryWeaponId::Xp2SteyrAug:   return "xp2_steyraug";
    case PrimaryWeaponId::Xp2ScarL:      return "xp2_scarl";
    case PrimaryWeaponId::Xp2Mtar:       return "xp2_mtar";
    case PrimaryWeaponId::Xp2L86:        return "xp2_l86";
    case PrimaryWeaponId::Xp2Lsat:       return "xp2_lsat";
    case PrimaryWeaponId::Xp2Hk417:      return "xp2_hk417";
    case PrimaryWeaponId::Xp2Mp5k:       return "xp2_mp5k";
    case PrimaryWeaponId::Xp2Jng90:      return "xp2_jng90";
    case PrimaryWeaponId::Xp2Spas12:     return "xp2_spas12";
    case PrimaryWeaponId::G36C:          return "g36c";
    case PrimaryWeaponId::Aks74u:        return "aks74u";
    case PrimaryWeaponId::Sg553:         return "sg553";
    case PrimaryWeaponId::A91:           return "a91";
    case PrimaryWeaponId::Mp7:           return "mp7";
    case PrimaryWeaponId::P90:           return "p90";
    default:                             return TcPrimary(id).ini;
    }
}

inline const char* PrimaryWeaponIdCachePrefix(PrimaryWeaponId id) {
    switch (id) {
    case PrimaryWeaponId::Xp1Famas:      return "xp1_famas";
    case PrimaryWeaponId::Xp1L85A2:      return "xp1_l85a2";
    case PrimaryWeaponId::Xp1Hk53:       return "xp1_hk53";
    case PrimaryWeaponId::Xp1Pp19:       return "xp1_pp-19";
    case PrimaryWeaponId::Xp1Jackhammer: return "xp1_jackhammer";
    case PrimaryWeaponId::Xp1Qbb95:      return "xp1_qbb-95";
    case PrimaryWeaponId::Xp1Mg36:       return "xp1_mg36";
    case PrimaryWeaponId::Xp1Qbz95b:     return "xp1_qbz-95b";
    case PrimaryWeaponId::Xp1Qbu88:      return "xp1_qbu-88";
    case PrimaryWeaponId::Xp1L96:        return "xp1_l96";
    case PrimaryWeaponId::Xp2Acr:        return "xp2_acr";
    case PrimaryWeaponId::Xp2SteyrAug:   return "xp2_steyraug";
    case PrimaryWeaponId::Xp2ScarL:      return "xp2_scar-l";
    case PrimaryWeaponId::Xp2Mtar:       return "xp2_mtar";
    case PrimaryWeaponId::Xp2L86:        return "xp2_l86";
    case PrimaryWeaponId::Xp2Lsat:       return "xp2_lsat";
    case PrimaryWeaponId::Xp2Hk417:      return "xp2_hk417";
    case PrimaryWeaponId::Xp2Mp5k:       return "xp2_mp5k";
    case PrimaryWeaponId::Xp2Jng90:      return "xp2_jng90";
    case PrimaryWeaponId::Xp2Spas12:     return "xp2_spas12";
    case PrimaryWeaponId::G36C:          return "g36c";
    case PrimaryWeaponId::Aks74u:        return "aks74u";
    case PrimaryWeaponId::Sg553:         return "sg553lb";
    case PrimaryWeaponId::A91:           return "a91";
    case PrimaryWeaponId::Mp7:           return "mp7";
    case PrimaryWeaponId::P90:           return "p90";
    default:                             return nullptr;
    }
}

inline PrimaryWeaponId ParsePrimaryWeaponIdIni(const std::string& val) {
    std::string low = val;
    for (char& ch : low) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    if (low == "xp1_famas" || low == "famas") return PrimaryWeaponId::Xp1Famas;
    if (low == "xp1_l85a2" || low == "l85a2") return PrimaryWeaponId::Xp1L85A2;
    if (low == "xp1_hk53" || low == "hk53") return PrimaryWeaponId::Xp1Hk53;
    if (low == "xp1_pp19" || low == "xp1_pp-19" || low == "pp19" || low == "pp-19") return PrimaryWeaponId::Xp1Pp19;
    if (low == "xp1_jackhammer" || low == "jackhammer" || low == "mk3a1") return PrimaryWeaponId::Xp1Jackhammer;
    if (low == "xp1_qbb95" || low == "xp1_qbb-95" || low == "qbb95" || low == "qbb-95") return PrimaryWeaponId::Xp1Qbb95;
    if (low == "xp1_mg36" || low == "mg36") return PrimaryWeaponId::Xp1Mg36;
    if (low == "xp1_qbz95b" || low == "xp1_qbz-95b" || low == "qbz95b" || low == "qbz-95b") return PrimaryWeaponId::Xp1Qbz95b;
    if (low == "xp1_qbu88" || low == "xp1_qbu-88" || low == "qbu88" || low == "qbu-88") return PrimaryWeaponId::Xp1Qbu88;
    if (low == "xp1_l96" || low == "l96") return PrimaryWeaponId::Xp1L96;
    if (low == "xp2_acr" || low == "acr" || low == "acwr" || low == "acw-r") return PrimaryWeaponId::Xp2Acr;
    if (low == "xp2_steyraug" || low == "steyraug" || low == "aug" || low == "auga3") return PrimaryWeaponId::Xp2SteyrAug;
    if (low == "xp2_scarl" || low == "xp2_scar-l" || low == "scarl" || low == "scar-l") return PrimaryWeaponId::Xp2ScarL;
    if (low == "xp2_mtar" || low == "mtar" || low == "mtar21" || low == "mtar-21") return PrimaryWeaponId::Xp2Mtar;
    if (low == "xp2_l86" || low == "l86" || low == "l86a2") return PrimaryWeaponId::Xp2L86;
    if (low == "xp2_lsat" || low == "lsat") return PrimaryWeaponId::Xp2Lsat;
    if (low == "xp2_hk417" || low == "hk417" || low == "m417") return PrimaryWeaponId::Xp2Hk417;
    if (low == "xp2_mp5k" || low == "mp5k" || low == "m5k") return PrimaryWeaponId::Xp2Mp5k;
    if (low == "xp2_jng90" || low == "jng90" || low == "jng-90") return PrimaryWeaponId::Xp2Jng90;
    if (low == "xp2_spas12" || low == "spas12" || low == "spas-12") return PrimaryWeaponId::Xp2Spas12;
    if (low == "g36c") return PrimaryWeaponId::G36C;
    if (low == "aks74u" || low == "aks-74u") return PrimaryWeaponId::Aks74u;
    if (low == "sg553" || low == "sg553lb" || low == "sg-553") return PrimaryWeaponId::Sg553;
    if (low == "a91" || low == "a-91") return PrimaryWeaponId::A91;
    if (low == "mp7") return PrimaryWeaponId::Mp7;
    if (low == "p90") return PrimaryWeaponId::P90;
    for (const TcPrimaryInfo& w : kTcPrimaries) {
        if (low == w.ini) return static_cast<PrimaryWeaponId>(w.id);
    }
    return PrimaryWeaponId::KitDefault;
}

inline SoldierCamoId ParseSoldierCamoIni(const std::string& val) {
    std::string low = val;
    for (char& ch : low) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    if (low == "desert" || low == "marpat_desert" || low == "surpat") return SoldierCamoId::Desert;
    if (low == "desert02" || low == "desert_tan") return SoldierCamoId::Desert02;
    if (low == "drpepper" || low == "ucp" || low == "izom") return SoldierCamoId::DrPepper;
    if (low == "expforce" || low == "expeditionary") return SoldierCamoId::ExpForce;
    if (low == "green" || low == "olive") return SoldierCamoId::Green;
    if (low == "jungle" || low == "woodland") return SoldierCamoId::Jungle;
    if (low == "navy" || low == "navy_blue") return SoldierCamoId::Navy;
    if (low == "specops" || low == "ninja" || low == "black") return SoldierCamoId::SpecOps;
    if (low == "para" || low == "multicam" || low == "rastr") return SoldierCamoId::Para;
    if (low == "ranger" || low == "acupat" || low == "izlom") return SoldierCamoId::Ranger;
    if (low == "specact") return SoldierCamoId::SpecAct;
    if (low == "urban") return SoldierCamoId::Urban;
    if (low == "veteran" || low == "mitchell") return SoldierCamoId::Veteran;
    if (low == "wood01" || low == "marpat_wood") return SoldierCamoId::Wood01;
    if (low == "xp2_abu" || low == "abu" || low == "xp2_berkut" || low == "berkut") return SoldierCamoId::Xp2Abu;
    if (low == "xp2_atacs" || low == "atacs" || low == "xp2_digiflora" || low == "digiflora") return SoldierCamoId::Xp2Atacs;
    if (low == "xp2_dsrttiger" || low == "dsrttiger" || low == "xp2_kamysh" || low == "kamysh") return SoldierCamoId::Xp2DsrtTiger;
    if (low == "xp2_nwu" || low == "nwu" || low == "xp2_partizan" || low == "partizan") return SoldierCamoId::Xp2Nwu;
    return SoldierCamoId::AutoDefault;
}

inline const char* SoldierCamoTextureName(SoldierCamoId camo, uint8_t team = 1) {
    if (team == 2) {
        switch (camo) {
        case SoldierCamoId::AutoDefault:
        case SoldierCamoId::Desert:       return "characters/shared/clothcamo/ru_surpat";
        case SoldierCamoId::Desert02:     return "characters/shared/colorswatches/sand07";
        case SoldierCamoId::DrPepper:     return "characters/shared/clothcamo/ru_izom";
        case SoldierCamoId::ExpForce:     return "characters/shared/clothcamo/ru_camo_01";
        case SoldierCamoId::Green:        return "characters/shared/colorswatches/green10";
        case SoldierCamoId::Jungle:       return "characters/shared/clothcamo/ru_woodland01";
        case SoldierCamoId::Navy:         return "characters/shared/colorswatches/greenblue03";
        case SoldierCamoId::SpecOps:      return "characters/shared/colorswatches/black04";
        case SoldierCamoId::Para:         return "characters/shared/clothcamo/ru_rastr_01";
        case SoldierCamoId::Ranger:       return "characters/shared/clothcamo/ru_izlom";
        case SoldierCamoId::SpecAct:      return "characters/shared/clothcamo/ru_tiger01";
        case SoldierCamoId::Urban:        return "characters/shared/clothcamo/ru_urban01";
        case SoldierCamoId::Veteran:      return "characters/shared/clothcamo/ru_digital_01";
        case SoldierCamoId::Wood01:       return "characters/shared/clothcamo/ru_partizan_01";
        case SoldierCamoId::Xp2Abu:       return "characters/shared/xp2_clothcamo/berkut";
        case SoldierCamoId::Xp2Atacs:     return "characters/shared/xp2_clothcamo/digiflora";
        case SoldierCamoId::Xp2DsrtTiger: return "characters/shared/xp2_clothcamo/kamysh";
        case SoldierCamoId::Xp2Nwu:       return "characters/shared/xp2_clothcamo/partizan";
        default:                          return "characters/shared/clothcamo/ru_surpat";
        }
    }
    switch (camo) {
    case SoldierCamoId::AutoDefault:
    case SoldierCamoId::Desert:       return "characters/shared/clothcamo/us_marpat_desert2";
    case SoldierCamoId::Desert02:     return "characters/shared/colorswatches/sand06";
    case SoldierCamoId::DrPepper:     return "characters/shared/clothcamo/us_ucp";
    case SoldierCamoId::ExpForce:     return "characters/shared/clothcamo/us_desert_01";
    case SoldierCamoId::Green:        return "characters/shared/colorswatches/green09";
    case SoldierCamoId::Jungle:       return "characters/shared/clothcamo/us_woodland";
    case SoldierCamoId::Navy:         return "characters/shared/colorswatches/greenblue02";
    case SoldierCamoId::SpecOps:      return "characters/shared/colorswatches/black04";
    case SoldierCamoId::Para:         return "characters/shared/clothcamo/us_multicam3";
    case SoldierCamoId::Ranger:       return "characters/shared/clothcamo/us_acupat";
    case SoldierCamoId::SpecAct:      return "characters/shared/clothcamo/us_woodland";
    case SoldierCamoId::Urban:        return "characters/shared/clothcamo/us_urban01";
    case SoldierCamoId::Veteran:      return "characters/shared/clothcamo/us_mitchell";
    case SoldierCamoId::Wood01:       return "characters/shared/clothcamo/us_marpat_wood";
    case SoldierCamoId::Xp2Abu:       return "characters/shared/xp2_clothcamo/abu";
    case SoldierCamoId::Xp2Atacs:     return "characters/shared/xp2_clothcamo/atacs";
    case SoldierCamoId::Xp2DsrtTiger: return "characters/shared/xp2_clothcamo/dsrttiger";
    case SoldierCamoId::Xp2Nwu:       return "characters/shared/xp2_clothcamo/nwu";
    default:                          return "characters/shared/clothcamo/us_marpat_desert2";
    }
}

inline void SoldierCamoTintRgb(SoldierCamoId camo, uint8_t team, float out_rgb[3]) {
    auto set = [&](float r, float g, float b) { out_rgb[0] = r; out_rgb[1] = g; out_rgb[2] = b; };
    switch (camo) {
    case SoldierCamoId::AutoDefault:
    case SoldierCamoId::Desert:       if (team == 2) set(0.42f, 0.40f, 0.31f); else set(0.68f, 0.62f, 0.49f); return;
    case SoldierCamoId::Desert02:     set(0.76f, 0.69f, 0.54f); return;
    case SoldierCamoId::DrPepper:     if (team == 2) set(0.45f, 0.46f, 0.40f); else set(0.55f, 0.57f, 0.51f); return;
    case SoldierCamoId::ExpForce:     if (team == 2) set(0.46f, 0.43f, 0.35f); else set(0.62f, 0.55f, 0.44f); return;
    case SoldierCamoId::Green:        set(0.32f, 0.39f, 0.25f); return;
    case SoldierCamoId::Jungle:       set(0.28f, 0.36f, 0.22f); return;
    case SoldierCamoId::Navy:         set(0.22f, 0.30f, 0.38f); return;
    case SoldierCamoId::SpecOps:      set(0.14f, 0.14f, 0.16f); return;
    case SoldierCamoId::Para:         set(0.54f, 0.50f, 0.37f); return;
    case SoldierCamoId::Ranger:       set(0.49f, 0.52f, 0.45f); return;
    case SoldierCamoId::SpecAct:      set(0.36f, 0.42f, 0.28f); return;
    case SoldierCamoId::Urban:        set(0.48f, 0.50f, 0.52f); return;
    case SoldierCamoId::Veteran:      set(0.47f, 0.44f, 0.31f); return;
    case SoldierCamoId::Wood01:       set(0.31f, 0.38f, 0.23f); return;
    case SoldierCamoId::Xp2Abu:       if (team == 2) set(0.44f, 0.45f, 0.40f); else set(0.54f, 0.56f, 0.52f); return;
    case SoldierCamoId::Xp2Atacs:     if (team == 2) set(0.34f, 0.41f, 0.26f); else set(0.58f, 0.55f, 0.44f); return;
    case SoldierCamoId::Xp2DsrtTiger: if (team == 2) set(0.42f, 0.45f, 0.32f); else set(0.65f, 0.57f, 0.42f); return;
    case SoldierCamoId::Xp2Nwu:       if (team == 2) set(0.38f, 0.42f, 0.28f); else set(0.24f, 0.32f, 0.42f); return;
    default:                          set(0.50f, 0.50f, 0.50f); return;
    }
}

// ============================================================================
// Sprint 64: TC Kit Loadout, Weapon Attachments & Class Gadgets
// ============================================================================

enum class OpticAttachment : uint8_t {
    IronSights = 0,
    EOTech552 = 1,
    Rx01Reflex = 2,
    Kobra = 3,
    M145_34x = 4,
    Acog4x = 5,
    RifleScope8x = 6,
    // The rest of TC's sights
    PkAs = 7,          // Russian holographic sight, 1x
    PkA = 8,           // 3.4x
    Pso1 = 9,          // 4x
    Irnv = 10,         // infrared, 1x
    Pks07 = 11,        // 7x
    Ballistic12x = 12, // 12x
    RifleScope6x = 13, // 6x (L96)
    Ballistic20x = 14, // 20x (L96)
    Count = 15
};

enum class BarrelAttachment : uint8_t {
    Standard = 0,
    Suppressor = 1,
    HeavyBarrel = 2,
    // On TC maps this field is the gun's third slot, which holds more than barrels
    FlashSuppressor = 3,
    LaserSight = 4,
    TacticalLight = 5,
    ExtendedMag = 6,
    Buckshot = 7,
    Flechette = 8,
    FragShells = 9,
    Slug = 10,
    Count = 11
};

enum class UnderbarrelAttachment : uint8_t {
    None = 0,
    Foregrip = 1,
    LaserSight = 2,
    Bipod = 3,
    // On TC maps this field is the gun's second slot
    StraightPull = 4,
    TacticalLight = 5,
    ExtendedMag = 6,
    FlashSuppressor = 7,
    Suppressor = 8,
    Count = 9
};

enum class KitGadgetId : uint8_t {
    None = 0,
    M9Sidearm = 1,
    M320GrenadeLauncher = 2,
    SmokeGrenade = 3,
    AmmoBox = 4,
    C4Explosive = 5,
    RepairTorch = 6,
    AtMine = 7,
    Claymore = 8,
    TugsSensor = 9,
    Defibrillator = 10,
    MedkitBag = 11,
    AtLauncher = 12,
    Knife = 13,
    Soflam = 14,
    Binoculars = 15, // Always in slot 9, never a selectable gadget
    // TC only
    M320Smoke = 16,
    M320Buckshot = 17,
    M320Lvg = 18,
    M26Buckshot = 19,
    M26Flechette = 20,
    M26Frag = 21,
    M26Slug = 22,
    AaMissile = 23,    // FIM-92 Stinger / SA-18 Igla
    Javelin = 24,
    EodBot = 25,
    Mortar = 26,
    Mav = 27,
    RadioBeacon = 28,
    Crossbow = 29,
    CrossbowScoped = 30,
    Count = 31
};

enum class KitEquipSlot : uint8_t {
    Primary = 0,
    Sidearm = 1,
    Gadget1 = 2,
    Gadget2 = 3,
    Grenade = 4,
    Knife = 5,
    Gadget3 = 6,
    SpecialTool = 7,
    TacticalGear = 8,
    Count = 9
};

inline const char* OpticAttachmentName(OpticAttachment optic) {
    switch (optic) {
    case OpticAttachment::IronSights:   return "IRON SIGHTS";
    case OpticAttachment::EOTech552:    return "EOTECH 552";
    case OpticAttachment::Rx01Reflex:   return "RX01 REFLEX";
    case OpticAttachment::Kobra:        return "KOBRA RDS";
    case OpticAttachment::M145_34x:     return "M145 3.4X";
    case OpticAttachment::Acog4x:       return "ACOG 4X";
    case OpticAttachment::RifleScope8x: return "8X RIFLE SCOPE";
    case OpticAttachment::PkAs:         return "PK-AS HOLO";
    case OpticAttachment::PkA:          return "PK-A 3.4X";
    case OpticAttachment::Pso1:         return "PSO-1 4X";
    case OpticAttachment::Irnv:         return "IRNV IR 1X";
    case OpticAttachment::Pks07:        return "PKS-07 7X";
    case OpticAttachment::Ballistic12x: return "BALLISTIC 12X";
    case OpticAttachment::RifleScope6x: return "6X RIFLE SCOPE";
    case OpticAttachment::Ballistic20x: return "BALLISTIC 20X";
    default:                            return "IRON SIGHTS";
    }
}

inline const char* OpticAttachmentShortName(OpticAttachment optic) {
    switch (optic) {
    case OpticAttachment::IronSights:   return "IRON";
    case OpticAttachment::EOTech552:    return "EOTECH";
    case OpticAttachment::Rx01Reflex:   return "REFLEX";
    case OpticAttachment::Kobra:        return "KOBRA";
    case OpticAttachment::M145_34x:     return "M145 3.4X";
    case OpticAttachment::Acog4x:       return "ACOG 4X";
    case OpticAttachment::RifleScope8x: return "8X SCOPE";
    case OpticAttachment::PkAs:         return "PK-AS";
    case OpticAttachment::PkA:          return "PK-A";
    case OpticAttachment::Pso1:         return "PSO-1";
    case OpticAttachment::Irnv:         return "IRNV";
    case OpticAttachment::Pks07:        return "PKS-07";
    case OpticAttachment::Ballistic12x: return "12X SCOPE";
    case OpticAttachment::RifleScope6x: return "6X SCOPE";
    case OpticAttachment::Ballistic20x: return "20X SCOPE";
    default:                            return "IRON";
    }
}

inline const char* OpticAttachmentDesc(OpticAttachment optic) {
    switch (optic) {
    case OpticAttachment::IronSights:   return "Standard aperture sights; fastest ADS transition";
    case OpticAttachment::EOTech552:    return "1.15x holographic ring sight for close-mid CQB";
    case OpticAttachment::Rx01Reflex:   return "1.15x open red-dot reflex with crisp sight picture";
    case OpticAttachment::Kobra:        return "1.15x Russian T-bar reflex for rapid target tracking";
    case OpticAttachment::M145_34x:     return "3.4x medium-range tactical optic for squad fire";
    case OpticAttachment::Acog4x:       return "4.0x chevron combat scope for precision mid-range";
    case OpticAttachment::RifleScope8x: return "8.0x long-range ballistic scope for extreme distance";
    case OpticAttachment::PkAs:         return "Russian 1x holographic sight for close range";
    case OpticAttachment::PkA:          return "Russian 3.4x sight for medium range";
    case OpticAttachment::Pso1:         return "Russian 4x scope for medium range";
    case OpticAttachment::Irnv:         return "1x infrared sight: warm bodies stand out in the dark";
    case OpticAttachment::Pks07:        return "Russian 7x scope for long range";
    case OpticAttachment::Ballistic12x: return "12x scope for extreme range";
    case OpticAttachment::RifleScope6x: return "6x scope for long range";
    case OpticAttachment::Ballistic20x: return "20x scope for extreme range";
    default:                            return "Standard aperture sights";
    }
}

inline float OpticZoomMultiplier(OpticAttachment optic) {
    switch (optic) {
    case OpticAttachment::IronSights:   return 1.0f;
    case OpticAttachment::EOTech552:    return 1.15f;
    case OpticAttachment::Rx01Reflex:   return 1.15f;
    case OpticAttachment::Kobra:        return 1.15f;
    case OpticAttachment::M145_34x:     return 3.4f;
    case OpticAttachment::Acog4x:       return 4.0f;
    case OpticAttachment::RifleScope8x: return 8.0f;
    case OpticAttachment::PkAs:         return 1.15f;
    case OpticAttachment::PkA:          return 3.4f;
    case OpticAttachment::Pso1:         return 4.0f;
    case OpticAttachment::Irnv:         return 1.15f;
    case OpticAttachment::Pks07:        return 7.0f;
    case OpticAttachment::Ballistic12x: return 12.0f;
    case OpticAttachment::RifleScope6x: return 6.0f;
    case OpticAttachment::Ballistic20x: return 20.0f;
    default:                            return 1.0f;
    }
}

inline float OpticAdsFovDeg(OpticAttachment optic, float base_ads_fov_deg = 52.0f) {
    switch (optic) {
    case OpticAttachment::IronSights:   return base_ads_fov_deg;
    case OpticAttachment::EOTech552:    return 48.0f;
    case OpticAttachment::Rx01Reflex:   return 48.0f;
    case OpticAttachment::Kobra:        return 48.0f;
    case OpticAttachment::M145_34x:     return 24.0f;
    case OpticAttachment::Acog4x:       return 20.0f;
    case OpticAttachment::RifleScope8x: return 12.0f;
    case OpticAttachment::PkAs:         return 48.0f;
    case OpticAttachment::PkA:          return 24.0f;
    case OpticAttachment::Pso1:         return 20.0f;
    case OpticAttachment::Irnv:         return 48.0f;
    case OpticAttachment::Pks07:        return 13.7f;
    case OpticAttachment::Ballistic12x: return 8.0f;
    case OpticAttachment::RifleScope6x: return 16.0f;
    case OpticAttachment::Ballistic20x: return 4.8f;
    default:                            return base_ads_fov_deg;
    }
}

inline constexpr size_t kOpticSlots = static_cast<size_t>(OpticAttachment::Count);
inline constexpr size_t kBarrelSlots = static_cast<size_t>(BarrelAttachment::Count);
inline constexpr size_t kUnderbarrelSlots = static_cast<size_t>(UnderbarrelAttachment::Count);

inline bool IsOpticValidForKit(KitId kit, OpticAttachment optic) {
    if (optic > OpticAttachment::RifleScope8x) return false; // TC-only sights are checked per gun
    switch (kit) {
    case KitId::Assault:
    case KitId::Support:
    case KitId::Medic:
        return optic != OpticAttachment::RifleScope8x;
    case KitId::AntiTank:
        return optic == OpticAttachment::IronSights ||
               optic == OpticAttachment::EOTech552 ||
               optic == OpticAttachment::Rx01Reflex ||
               optic == OpticAttachment::Kobra;
    case KitId::Sniper:
        return true; // Recon/Sniper supports all optics including 8x Rifle Scope
    default:
        return optic == OpticAttachment::IronSights;
    }
}

inline const char* BarrelAttachmentName(BarrelAttachment barrel) {
    switch (barrel) {
    case BarrelAttachment::Standard:    return "STANDARD";
    case BarrelAttachment::Suppressor:  return "SUPPRESSOR";
    case BarrelAttachment::HeavyBarrel: return "HEAVY BARREL";
    case BarrelAttachment::FlashSuppressor: return "FLASH SUPPRESSOR";
    case BarrelAttachment::LaserSight:  return "LASER SIGHT";
    case BarrelAttachment::TacticalLight: return "TACTICAL LIGHT";
    case BarrelAttachment::ExtendedMag: return "EXTENDED MAG";
    case BarrelAttachment::Buckshot:    return "12G BUCKSHOT";
    case BarrelAttachment::Flechette:   return "12G FLECHETTE";
    case BarrelAttachment::FragShells:  return "12G FRAG";
    case BarrelAttachment::Slug:        return "12G SLUG";
    default:                            return "STANDARD";
    }
}

inline const char* BarrelAttachmentShortName(BarrelAttachment barrel) {
    switch (barrel) {
    case BarrelAttachment::Standard:    return "STD";
    case BarrelAttachment::Suppressor:  return "SUPP";
    case BarrelAttachment::HeavyBarrel: return "HBAR";
    case BarrelAttachment::FlashSuppressor: return "FLASH";
    case BarrelAttachment::LaserSight:  return "LASER";
    case BarrelAttachment::TacticalLight: return "LIGHT";
    case BarrelAttachment::ExtendedMag: return "EXT MAG";
    case BarrelAttachment::Buckshot:    return "BUCK";
    case BarrelAttachment::Flechette:   return "FLECH";
    case BarrelAttachment::FragShells:  return "FRAG";
    case BarrelAttachment::Slug:        return "SLUG";
    default:                            return "STD";
    }
}

inline const char* BarrelAttachmentDesc(BarrelAttachment barrel) {
    switch (barrel) {
    case BarrelAttachment::Standard:    return "Factory flash hider; balanced handling & velocity";
    case BarrelAttachment::Suppressor:  return "Hides firing minimap ping & reduces flash/audio";
    case BarrelAttachment::HeavyBarrel: return "Tighter ADS spread & +25% bullet speed; +recoil";
    case BarrelAttachment::FlashSuppressor: return "Hides the muzzle flash";
    case BarrelAttachment::LaserSight:  return "Tighter hip fire; dazzles whoever looks into it";
    case BarrelAttachment::TacticalLight: return "Lights up dark places and blinds enemies";
    case BarrelAttachment::ExtendedMag: return "More rounds per magazine";
    case BarrelAttachment::Buckshot:    return "Many pellets, deadly up close";
    case BarrelAttachment::Flechette:   return "Darts that keep their force over distance";
    case BarrelAttachment::FragShells:  return "Small explosive shells";
    case BarrelAttachment::Slug:        return "One heavy bullet, accurate at range";
    default:                            return "Factory flash hider";
    }
}

// TC2 maps. On TC maps the gun itself says what fits (TcGunOptionsFor).
inline bool IsBarrelValidForKit(KitId /*kit*/, BarrelAttachment barrel) {
    return barrel <= BarrelAttachment::HeavyBarrel;
}

inline const char* UnderbarrelAttachmentName(UnderbarrelAttachment ub) {
    switch (ub) {
    case UnderbarrelAttachment::None:       return "NONE";
    case UnderbarrelAttachment::Foregrip:   return "FOREGRIP";
    case UnderbarrelAttachment::LaserSight: return "LASER SIGHT";
    case UnderbarrelAttachment::Bipod:      return "BIPOD";
    case UnderbarrelAttachment::StraightPull: return "STRAIGHT PULL BOLT";
    case UnderbarrelAttachment::TacticalLight: return "TACTICAL LIGHT";
    case UnderbarrelAttachment::ExtendedMag: return "EXTENDED MAG";
    case UnderbarrelAttachment::FlashSuppressor: return "FLASH SUPPRESSOR";
    case UnderbarrelAttachment::Suppressor: return "SUPPRESSOR";
    default:                                return "NONE";
    }
}

inline const char* UnderbarrelAttachmentShortName(UnderbarrelAttachment ub) {
    switch (ub) {
    case UnderbarrelAttachment::None:       return "NONE";
    case UnderbarrelAttachment::Foregrip:   return "GRIP";
    case UnderbarrelAttachment::LaserSight: return "LASER";
    case UnderbarrelAttachment::Bipod:      return "BIPOD";
    case UnderbarrelAttachment::StraightPull: return "BOLT";
    case UnderbarrelAttachment::TacticalLight: return "LIGHT";
    case UnderbarrelAttachment::ExtendedMag: return "EXT MAG";
    case UnderbarrelAttachment::FlashSuppressor: return "FLASH";
    case UnderbarrelAttachment::Suppressor: return "SUPP";
    default:                                return "NONE";
    }
}

inline const char* UnderbarrelAttachmentDesc(UnderbarrelAttachment ub) {
    switch (ub) {
    case UnderbarrelAttachment::None:       return "Clean rail with balanced ADS accuracy";
    case UnderbarrelAttachment::Foregrip:   return "-28% recoil kick for sustained automatic fire";
    case UnderbarrelAttachment::LaserSight: return "-38% hip-fire spread + visible tactical laser beam";
    case UnderbarrelAttachment::Bipod:      return "-68% recoil & sway when crouched or prone";
    case UnderbarrelAttachment::StraightPull: return "Stay in the scope while working the bolt";
    case UnderbarrelAttachment::TacticalLight: return "Lights up dark places and blinds enemies";
    case UnderbarrelAttachment::ExtendedMag: return "More rounds per magazine";
    case UnderbarrelAttachment::FlashSuppressor: return "Hides the muzzle flash";
    case UnderbarrelAttachment::Suppressor: return "Quiet, no flash; bullets lose power sooner";
    default:                                return "Clean rail";
    }
}

inline bool IsUnderbarrelValidForKit(KitId /*kit*/, UnderbarrelAttachment ub) {
    return ub <= UnderbarrelAttachment::Bipod;
}

inline const char* KitGadgetName(KitGadgetId gadget) {
    switch (gadget) {
    case KitGadgetId::None:                return "NONE";
    case KitGadgetId::M9Sidearm:           return "M9 PISTOL";
    case KitGadgetId::M320GrenadeLauncher: return "M320 HE";
    case KitGadgetId::SmokeGrenade:        return "SMOKE GRENADE";
    case KitGadgetId::AmmoBox:             return "AMMO BOX";
    case KitGadgetId::C4Explosive:         return "C4 EXPLOSIVE";
    case KitGadgetId::RepairTorch:         return "REPAIR TORCH";
    case KitGadgetId::AtMine:              return "M15 AT MINE";
    case KitGadgetId::Claymore:            return "M18 CLAYMORE";
    case KitGadgetId::TugsSensor:          return "T-UGS SENSOR";
    case KitGadgetId::Defibrillator:       return "DEFIBRILLATOR";
    case KitGadgetId::MedkitBag:           return "MEDKIT BAG";
    case KitGadgetId::AtLauncher:          return "SMAW / RPG-7";
    case KitGadgetId::Knife:               return "COMBAT KNIFE";
    case KitGadgetId::Soflam:              return "SOFLAM";
    case KitGadgetId::Binoculars:          return "FIELD BINOCS";
    case KitGadgetId::M320Smoke:           return "M320 SMOKE";
    case KitGadgetId::M320Buckshot:        return "M320 BUCKSHOT";
    case KitGadgetId::M320Lvg:             return "M320 LVG";
    case KitGadgetId::M26Buckshot:         return "M26 MASS";
    case KitGadgetId::M26Flechette:        return "M26 FLECHETTE";
    case KitGadgetId::M26Frag:             return "M26 FRAG";
    case KitGadgetId::M26Slug:             return "M26 SLUG";
    case KitGadgetId::AaMissile:           return "FIM-92 STINGER / SA-18 IGLA";
    case KitGadgetId::Javelin:             return "FGM-148 JAVELIN";
    case KitGadgetId::EodBot:              return "EOD BOT";
    case KitGadgetId::Mortar:              return "M224 MORTAR";
    case KitGadgetId::Mav:                 return "MAV";
    case KitGadgetId::RadioBeacon:         return "RADIO BEACON";
    case KitGadgetId::Crossbow:            return "XBOW";
    case KitGadgetId::CrossbowScoped:      return "XBOW SCOPED";
    default:                               return "NONE";
    }
}

inline const char* KitGadgetShortName(KitGadgetId gadget) {
    switch (gadget) {
    case KitGadgetId::None:                return "NONE";
    case KitGadgetId::M9Sidearm:           return "M9";
    case KitGadgetId::M320GrenadeLauncher: return "M320";
    case KitGadgetId::SmokeGrenade:        return "SMOKE";
    case KitGadgetId::AmmoBox:             return "AMMO BOX";
    case KitGadgetId::C4Explosive:         return "C4";
    case KitGadgetId::RepairTorch:         return "TORCH";
    case KitGadgetId::AtMine:              return "AT MINE";
    case KitGadgetId::Claymore:            return "CLAYMORE";
    case KitGadgetId::TugsSensor:          return "T-UGS";
    case KitGadgetId::Defibrillator:       return "DEFIB";
    case KitGadgetId::MedkitBag:           return "MEDKIT";
    case KitGadgetId::AtLauncher:          return "AT ROCKET";
    case KitGadgetId::Knife:               return "KNIFE";
    case KitGadgetId::Soflam:              return "SOFLAM";
    case KitGadgetId::Binoculars:          return "BINOCS";
    case KitGadgetId::M320Smoke:           return "M320 SMK";
    case KitGadgetId::M320Buckshot:        return "M320 BUCK";
    case KitGadgetId::M320Lvg:             return "M320 LVG";
    case KitGadgetId::M26Buckshot:         return "M26";
    case KitGadgetId::M26Flechette:        return "M26 FLECH";
    case KitGadgetId::M26Frag:             return "M26 FRAG";
    case KitGadgetId::M26Slug:             return "M26 SLUG";
    case KitGadgetId::AaMissile:           return "AA MISSILE";
    case KitGadgetId::Javelin:             return "JAVELIN";
    case KitGadgetId::EodBot:              return "EOD BOT";
    case KitGadgetId::Mortar:              return "MORTAR";
    case KitGadgetId::Mav:                 return "MAV";
    case KitGadgetId::RadioBeacon:         return "BEACON";
    case KitGadgetId::Crossbow:            return "XBOW";
    case KitGadgetId::CrossbowScoped:      return "XBOW";
    default:                               return "NONE";
    }
}

inline const char* KitGadgetDescription(KitGadgetId gadget) {
    switch (gadget) {
    case KitGadgetId::None:                return "No gadget equipped";
    case KitGadgetId::M9Sidearm:           return "9mm tactical sidearm (15-rd mag) for fast backup";
    case KitGadgetId::M320GrenadeLauncher: return "40mm HE grenade launcher; breaches cover & infantry";
    case KitGadgetId::SmokeGrenade:        return "Deploys billowing smoke screen to conceal pushes";
    case KitGadgetId::AmmoBox:             return "Deployable 3D crate resupplying nearby allies";
    case KitGadgetId::C4Explosive:         return "Sticky C4 charges + remote detonator vs armor/walls";
    case KitGadgetId::RepairTorch:         return "Repairs friendly vehicles or cuts enemy armor";
    case KitGadgetId::AtMine:              return "Anti-vehicle pressure mine; heavy blast on contact";
    case KitGadgetId::Claymore:            return "Directional trip-mine guarding flanks vs infantry";
    case KitGadgetId::TugsSensor:          return "Motion radar spotting enemies within 32m on minimap";
    case KitGadgetId::Defibrillator:       return "Revives downed friendly soldiers back into combat";
    case KitGadgetId::MedkitBag:           return "Deployable 3D medic bag healing nearby teammates";
    case KitGadgetId::AtLauncher:          return "Shoulder-fired SMAW/RPG-7 anti-armor rocket launcher";
    case KitGadgetId::Knife:               return "Close-quarters combat blade for fast melee takedowns";
    case KitGadgetId::Soflam:              return "Laser target designator for squad & air-to-ground locks";
    case KitGadgetId::Binoculars:          return "6x field glasses: aim to look closer, fire to spot";
    case KitGadgetId::M320Smoke:           return "40mm smoke shell";
    case KitGadgetId::M320Buckshot:        return "40mm shell full of darts";
    case KitGadgetId::M320Lvg:             return "Low velocity 40mm grenade that bounces, then explodes";
    case KitGadgetId::M26Buckshot:         return "Shotgun under the barrel, buckshot";
    case KitGadgetId::M26Flechette:        return "Shotgun under the barrel, darts";
    case KitGadgetId::M26Frag:             return "Shotgun under the barrel, explosive shells";
    case KitGadgetId::M26Slug:             return "Shotgun under the barrel, slugs";
    case KitGadgetId::AaMissile:           return "Homing missile against aircraft";
    case KitGadgetId::Javelin:             return "Homing missile against vehicles";
    case KitGadgetId::EodBot:              return "Remote controlled robot: repairs, disarms, arms M-COMs";
    case KitGadgetId::Mortar:              return "Portable mortar, aimed on a map";
    case KitGadgetId::Mav:                 return "Remote controlled scout drone";
    case KitGadgetId::RadioBeacon:         return "Your squad can spawn at it";
    case KitGadgetId::Crossbow:            return "Crossbow with a red dot sight";
    case KitGadgetId::CrossbowScoped:      return "Crossbow with a scope";
    default:                               return "Tactical class equipment";
    }
}

inline int32_t KitGadgetDefaultAmmo(KitGadgetId gadget) {
    switch (gadget) {
    case KitGadgetId::M9Sidearm:           return 15;
    case KitGadgetId::M320GrenadeLauncher: return 4;
    case KitGadgetId::SmokeGrenade:        return 3;
    case KitGadgetId::AmmoBox:             return 1;
    case KitGadgetId::C4Explosive:         return 3;
    case KitGadgetId::RepairTorch:         return 100;
    case KitGadgetId::AtMine:              return 3;
    case KitGadgetId::Claymore:            return 2;
    case KitGadgetId::TugsSensor:          return 1;
    case KitGadgetId::Defibrillator:       return 100;
    case KitGadgetId::MedkitBag:           return 1;
    case KitGadgetId::AtLauncher:          return 5;
    case KitGadgetId::Knife:               return 1;
    case KitGadgetId::Soflam:              return 1;
    case KitGadgetId::Binoculars:          return 1;
    case KitGadgetId::M320Smoke:
    case KitGadgetId::M320Buckshot:
    case KitGadgetId::M320Lvg:             return 4;
    case KitGadgetId::M26Buckshot:
    case KitGadgetId::M26Flechette:
    case KitGadgetId::M26Frag:
    case KitGadgetId::M26Slug:             return 5;
    case KitGadgetId::AaMissile:
    case KitGadgetId::Javelin:             return 3;
    case KitGadgetId::Mortar:              return 6;
    case KitGadgetId::EodBot:
    case KitGadgetId::Mav:
    case KitGadgetId::RadioBeacon:         return 1;
    case KitGadgetId::Crossbow:
    case KitGadgetId::CrossbowScoped:      return 6;
    default:                               return 0;
    }
}

inline bool IsGadgetValidForKit(KitId kit, KitGadgetId gadget) {
    if (gadget == KitGadgetId::M9Sidearm) return true;
    switch (kit) {
    case KitId::Assault:
        return gadget == KitGadgetId::M320GrenadeLauncher ||
               gadget == KitGadgetId::SmokeGrenade ||
               gadget == KitGadgetId::MedkitBag;
    case KitId::Support:
        return gadget == KitGadgetId::AmmoBox ||
               gadget == KitGadgetId::C4Explosive ||
               gadget == KitGadgetId::Claymore;
    case KitId::AntiTank:
        return gadget == KitGadgetId::AtLauncher ||
               gadget == KitGadgetId::RepairTorch ||
               gadget == KitGadgetId::AtMine;
    case KitId::Sniper:
        return gadget == KitGadgetId::Claymore ||
               gadget == KitGadgetId::TugsSensor ||
               gadget == KitGadgetId::Soflam;
    case KitId::Medic:
        return gadget == KitGadgetId::Defibrillator ||
               gadget == KitGadgetId::MedkitBag ||
               gadget == KitGadgetId::SmokeGrenade;
    default:
        return false;
    }
}

inline constexpr uint8_t kTcGunCamos = 2u; // the most patterns TC has for one gun

// Which attachments fit a gun: bit n of a mask = enum value n (bit 0, "nothing", is always set).
// TC has three slots per gun: sight, second slot (UnderbarrelAttachment), third slot (BarrelAttachment).
struct TcGunOptions {
    uint32_t optics = 1u;
    uint32_t slot2 = 1u;
    uint32_t slot3 = 1u;
    bool from_game = false;  // read from the player's TC installation
    char camos[kTcGunCamos][16] = {}; // patterns it can be painted with, as TC calls their cloth ("kamysh"); "" = none
    bool fits_camo(uint8_t camo) const { return camo == 0u || (camo <= kTcGunCamos && camos[camo - 1u][0] != '\0'); }
    bool fits(OpticAttachment o) const { return ((optics >> static_cast<uint32_t>(o)) & 1u) != 0u; }
    bool fits(UnderbarrelAttachment u) const { return ((slot2 >> static_cast<uint32_t>(u)) & 1u) != 0u; }
    bool fits(BarrelAttachment b) const { return ((slot3 >> static_cast<uint32_t>(b)) & 1u) != 0u; }
};

inline constexpr uint32_t OptBit(OpticAttachment o) { return 1u << static_cast<uint32_t>(o); }
inline constexpr uint32_t OptBit(UnderbarrelAttachment u) { return 1u << static_cast<uint32_t>(u); }
inline constexpr uint32_t OptBit(BarrelAttachment b) { return 1u << static_cast<uint32_t>(b); }

// What a gun of this kind usually takes; used until the real list has been read.
inline TcGunOptions TcFallbackGunOptions(PrimaryWeaponId id) {
    using O = OpticAttachment; using U = UnderbarrelAttachment; using B = BarrelAttachment;
    const uint32_t close = 1u | OptBit(O::EOTech552) | OptBit(O::Rx01Reflex) | OptBit(O::Kobra) | OptBit(O::PkAs) | OptBit(O::Irnv);
    const uint32_t mid = OptBit(O::M145_34x) | OptBit(O::Acog4x) | OptBit(O::PkA) | OptBit(O::Pso1);
    const uint32_t scopes = OptBit(O::RifleScope8x) | OptBit(O::Pks07) | OptBit(O::Ballistic12x);
    TcGunOptions o;
    switch (TcPrimary(id).cat) {
    case TcWeaponCategory::LightMachineGun:
        o.optics = close | mid;
        o.slot2 = 1u | OptBit(U::Foregrip) | OptBit(U::Bipod);
        o.slot3 = 1u | OptBit(B::Suppressor) | OptBit(B::FlashSuppressor) | OptBit(B::LaserSight) | OptBit(B::TacticalLight) | OptBit(B::ExtendedMag);
        break;
    case TcWeaponCategory::BoltSniper:
        o.optics = close | mid | scopes;
        o.slot2 = 1u | OptBit(U::Bipod) | OptBit(U::StraightPull);
        o.slot3 = 1u | OptBit(B::Suppressor) | OptBit(B::FlashSuppressor) | OptBit(B::LaserSight) | OptBit(B::TacticalLight);
        break;
    case TcWeaponCategory::SemiAutoSniper:
        o.optics = close | mid | scopes;
        o.slot2 = 1u | OptBit(U::Foregrip) | OptBit(U::Bipod);
        o.slot3 = 1u | OptBit(B::Suppressor) | OptBit(B::FlashSuppressor) | OptBit(B::LaserSight) | OptBit(B::TacticalLight);
        break;
    case TcWeaponCategory::Shotgun:
        o.optics = close | mid;
        o.slot2 = 1u | OptBit(U::ExtendedMag) | OptBit(U::TacticalLight) | OptBit(U::LaserSight) | OptBit(U::FlashSuppressor) | OptBit(U::Suppressor);
        o.slot3 = OptBit(B::Buckshot) | OptBit(B::Flechette) | OptBit(B::FragShells) | OptBit(B::Slug) | 1u;
        break;
    case TcWeaponCategory::Pdw:
        o.optics = close | OptBit(O::M145_34x) | OptBit(O::Acog4x) | OptBit(O::PkA);
        o.slot2 = 1u | OptBit(U::LaserSight) | OptBit(U::TacticalLight);
        o.slot3 = 1u | OptBit(B::Suppressor) | OptBit(B::ExtendedMag) | OptBit(B::FlashSuppressor);
        break;
    default:
        o.optics = close | mid;
        o.slot2 = 1u | OptBit(U::Foregrip) | OptBit(U::Bipod);
        o.slot3 = 1u | OptBit(B::HeavyBarrel) | OptBit(B::Suppressor) | OptBit(B::FlashSuppressor) | OptBit(B::LaserSight) | OptBit(B::TacticalLight);
        break;
    }
    return o;
}

// The table every part of the game asks. The TC loader overwrites entries with the real lists.
inline TcGunOptions& TcGunOptionsFor(PrimaryWeaponId id) {
    struct Table {
        TcGunOptions v[static_cast<size_t>(PrimaryWeaponId::Count)];
        Table() { for (size_t i = 0; i < static_cast<size_t>(PrimaryWeaponId::Count); ++i) v[i] = TcFallbackGunOptions(static_cast<PrimaryWeaponId>(i)); }
    };
    static Table t;
    const size_t i = static_cast<size_t>(id);
    return t.v[i < static_cast<size_t>(PrimaryWeaponId::Count) ? i : 0u];
}

// TC classes carry two gadgets, one from each of these lists (KitGadgetId::None = "no gadget").
inline bool IsTcGadgetValid(TcSoldierClass cls, int slot, KitGadgetId g) {
    const bool crossbow = g == KitGadgetId::Crossbow || g == KitGadgetId::CrossbowScoped;
    switch (cls) {
    case TcSoldierClass::Assault:
        if (slot == 1) {
            return crossbow || g == KitGadgetId::MedkitBag || g == KitGadgetId::M320GrenadeLauncher ||
                   (g >= KitGadgetId::M320Smoke && g <= KitGadgetId::M26Slug);
        }
        return g == KitGadgetId::Defibrillator || g == KitGadgetId::None;
    case TcSoldierClass::Engineer:
        if (slot == 1) {
            return crossbow || g == KitGadgetId::AtLauncher || g == KitGadgetId::AaMissile || g == KitGadgetId::Javelin;
        }
        return g == KitGadgetId::RepairTorch || g == KitGadgetId::AtMine || g == KitGadgetId::EodBot;
    case TcSoldierClass::Support:
        if (slot == 1) return g == KitGadgetId::AmmoBox;
        return crossbow || g == KitGadgetId::C4Explosive || g == KitGadgetId::Claymore ||
               g == KitGadgetId::Mortar || g == KitGadgetId::None;
    case TcSoldierClass::Recon:
        if (slot == 1) {
            return crossbow || g == KitGadgetId::TugsSensor || g == KitGadgetId::Soflam ||
                   g == KitGadgetId::Mav || g == KitGadgetId::None;
        }
        return g == KitGadgetId::RadioBeacon;
    default:
        return false;
    }
}

inline KitGadgetId TcDefaultGadget(TcSoldierClass cls, int slot) {
    switch (cls) {
    case TcSoldierClass::Engineer: return slot == 1 ? KitGadgetId::AtLauncher : KitGadgetId::RepairTorch;
    case TcSoldierClass::Support:  return slot == 1 ? KitGadgetId::AmmoBox : KitGadgetId::C4Explosive;
    case TcSoldierClass::Recon:    return slot == 1 ? KitGadgetId::TugsSensor : KitGadgetId::RadioBeacon;
    default:                        return slot == 1 ? KitGadgetId::MedkitBag : KitGadgetId::Defibrillator;
    }
}

// What slot 8 puts in the player's hands. C4 brings its detonator and a laser sight its switch;
// everyone else carries the squad PDA.
enum class KitToolKind : uint8_t {
    SquadPda = 0,
    C4Detonator = 1,
    LaserSwitch = 2
};

inline KitToolKind KitSpecialTool(KitGadgetId g1, KitGadgetId g2, KitGadgetId g3, UnderbarrelAttachment underbarrel) {
    if (g1 == KitGadgetId::C4Explosive || g2 == KitGadgetId::C4Explosive || g3 == KitGadgetId::C4Explosive) {
        return KitToolKind::C4Detonator;
    }
    return (underbarrel == UnderbarrelAttachment::LaserSight) ? KitToolKind::LaserSwitch : KitToolKind::SquadPda;
}

// A laser can sit in either slot of a TC gun.
inline KitToolKind KitSpecialTool(KitGadgetId g1, KitGadgetId g2, KitGadgetId g3, UnderbarrelAttachment underbarrel, BarrelAttachment barrel) {
    return KitSpecialTool(g1, g2, g3, barrel == BarrelAttachment::LaserSight ? UnderbarrelAttachment::LaserSight : underbarrel);
}

inline const char* KitToolName(KitToolKind tool) {
    switch (tool) {
    case KitToolKind::C4Detonator: return "C4 DETONATOR";
    case KitToolKind::LaserSwitch: return "TAC LASER";
    default:                       return "SQUAD PDA";
    }
}

// Gadget whose model and animation the tool borrows (the laser switch sits on the rifle itself).
inline KitGadgetId KitToolGadget(KitToolKind tool) {
    switch (tool) {
    case KitToolKind::C4Detonator: return KitGadgetId::C4Explosive;
    case KitToolKind::SquadPda:    return KitGadgetId::Soflam;
    default:                       return KitGadgetId::None;
    }
}

inline constexpr float kBinocularZoom = 6.0f;
inline constexpr float kBinocularFovDeg = 14.3f; // 6x of the 74 degree on-foot view

// What a crossbow shoots, in the order TC goes through them (xp4_CrossbowProjectiles). A soldier has all of them along that
// they have earned, out of one stock.
enum class CrossbowBolt : uint8_t { Standard = 0, Scan, Explosive, Balanced, Count };
inline constexpr uint8_t kCrossbowBolts = static_cast<uint8_t>(CrossbowBolt::Count);
inline constexpr uint8_t kAllCrossbowBolts = 0x0Fu; // bit n = CrossbowBolt n
// Which knife one has: they cut alike, TC gave the second one to whoever had Premium
enum class TcKnife : uint8_t { Combat = 0, Acb90, Count };
inline constexpr uint8_t kTcKnives = static_cast<uint8_t>(TcKnife::Count);
inline constexpr const char* kTcKnifeIni[kTcKnives] = { "knife", "acb90" };
inline constexpr const char* kTcKnifeNames[kTcKnives] = { "KNIFE", "ACB-90" };
inline constexpr bool IsCrossbow(KitGadgetId g) { return g == KitGadgetId::Crossbow || g == KitGadgetId::CrossbowScoped; }

struct KitLoadoutSelection {
    OpticAttachment optic = OpticAttachment::IronSights;
    BarrelAttachment barrel = BarrelAttachment::Standard;
    UnderbarrelAttachment underbarrel = UnderbarrelAttachment::None;
    KitGadgetId gadget1 = KitGadgetId::M320GrenadeLauncher;
    KitGadgetId gadget2 = KitGadgetId::SmokeGrenade;
    KitGadgetId sidearm = KitGadgetId::M9Sidearm;
    SoldierCamoId soldier_camo = SoldierCamoId::AutoDefault;
    uint16_t primary_weapon_id = 0u;
    KitGadgetId gadget3 = KitGadgetId::None;
    uint8_t sidearm_id = 0u;      // SidearmId (0 = the side's service pistol)
    uint8_t specialization = 0u;  // TcSpecialization
    // The one flag for "TC's rules apply": true for the loadouts of TC maps (PlayerLoadoutConfig::tc_kits).
    // It decides which guns, attachments and gadgets SanitizeKitLoadout lets through.
    bool tc_rules = false;
    uint8_t gun_camo = 0u;        // which of TcGunOptions::camos the main gun is painted with, 0 = as it left the factory
    uint8_t bolt = 0u;            // CrossbowBolt that is on the crossbow at first ...
    uint8_t bolts = kAllCrossbowBolts; // ... and those that are along (bit n = CrossbowBolt n); the standard one always is
    uint8_t knife = 0u;           // TcKnife
};

// The bolt after this one, of those that are along
inline constexpr const char* kCrossbowBoltIni[kCrossbowBolts] = { "standard", "scan", "he", "balanced" };
inline uint8_t NextCrossbowBolt(uint8_t bolt, uint8_t bolts) {
    bolts |= 1u;
    for (uint8_t k = 1u; k <= kCrossbowBolts; ++k) {
        const uint8_t b = static_cast<uint8_t>((bolt + k) % kCrossbowBolts);
        if ((bolts >> b) & 1u) return b;
    }
    return 0u;
}

inline bool SelHasLaser(const KitLoadoutSelection& s) {
    return s.underbarrel == UnderbarrelAttachment::LaserSight || s.barrel == BarrelAttachment::LaserSight;
}
inline bool SelHasLight(const KitLoadoutSelection& s) {
    return s.underbarrel == UnderbarrelAttachment::TacticalLight || s.barrel == BarrelAttachment::TacticalLight;
}
// The same for what is in hand: TC's pistols bring their own lamp or laser along
inline bool HandHasLaser(const KitLoadoutSelection& s, KitEquipSlot slot) {
    return slot == KitEquipSlot::Sidearm ? s.tc_rules && TcSidearm(s.sidearm_id, 1u).laser : slot == KitEquipSlot::Primary && SelHasLaser(s);
}
inline bool HandHasLight(const KitLoadoutSelection& s, KitEquipSlot slot) {
    return slot == KitEquipSlot::Sidearm ? s.tc_rules && TcSidearm(s.sidearm_id, 1u).light : slot == KitEquipSlot::Primary && SelHasLight(s);
}
inline bool SelHasSuppressor(const KitLoadoutSelection& s) {
    return s.barrel == BarrelAttachment::Suppressor || s.underbarrel == UnderbarrelAttachment::Suppressor;
}
inline bool SelHasFlashSuppressor(const KitLoadoutSelection& s) {
    return s.barrel == BarrelAttachment::FlashSuppressor || s.underbarrel == UnderbarrelAttachment::FlashSuppressor;
}
inline bool SelHasExtendedMag(const KitLoadoutSelection& s) {
    return s.barrel == BarrelAttachment::ExtendedMag || s.underbarrel == UnderbarrelAttachment::ExtendedMag;
}

inline KitLoadoutSelection DefaultKitLoadout(KitId kit) {
    switch (kit) {
    case KitId::Assault:
        return { OpticAttachment::IronSights, BarrelAttachment::Standard, UnderbarrelAttachment::None,
                 KitGadgetId::M320GrenadeLauncher, KitGadgetId::SmokeGrenade, KitGadgetId::M9Sidearm,
                 SoldierCamoId::AutoDefault, 0u, KitGadgetId::MedkitBag };
    case KitId::Support:
        return { OpticAttachment::IronSights, BarrelAttachment::Standard, UnderbarrelAttachment::None,
                 KitGadgetId::AmmoBox, KitGadgetId::C4Explosive, KitGadgetId::M9Sidearm,
                 SoldierCamoId::AutoDefault, 0u, KitGadgetId::Claymore };
    case KitId::AntiTank:
        return { OpticAttachment::IronSights, BarrelAttachment::Standard, UnderbarrelAttachment::None,
                 KitGadgetId::AtLauncher, KitGadgetId::RepairTorch, KitGadgetId::M9Sidearm,
                 SoldierCamoId::AutoDefault, 0u, KitGadgetId::AtMine };
    case KitId::Sniper:
        return { OpticAttachment::RifleScope8x, BarrelAttachment::Standard, UnderbarrelAttachment::None,
                 KitGadgetId::Claymore, KitGadgetId::TugsSensor, KitGadgetId::M9Sidearm,
                 SoldierCamoId::AutoDefault, 0u, KitGadgetId::Soflam };
    case KitId::Medic:
        return { OpticAttachment::IronSights, BarrelAttachment::Standard, UnderbarrelAttachment::None,
                 KitGadgetId::Defibrillator, KitGadgetId::MedkitBag, KitGadgetId::M9Sidearm,
                 SoldierCamoId::AutoDefault, 0u, KitGadgetId::SmokeGrenade };
    default:
        return { OpticAttachment::IronSights, BarrelAttachment::Standard, UnderbarrelAttachment::None,
                 KitGadgetId::M320GrenadeLauncher, KitGadgetId::SmokeGrenade, KitGadgetId::M9Sidearm,
                 SoldierCamoId::AutoDefault, 0u, KitGadgetId::MedkitBag };
    }
}

// TC maps: every gun keeps the attachments and the paint it was last given.
struct TcGunSetup {
    OpticAttachment optic = OpticAttachment::IronSights;
    UnderbarrelAttachment slot2 = UnderbarrelAttachment::None;
    BarrelAttachment slot3 = BarrelAttachment::Standard;
    uint8_t camo = 0u;  // KitLoadoutSelection::gun_camo
    bool operator==(const TcGunSetup&) const = default;
};

inline TcGunSetup TcDefaultGunSetup(PrimaryWeaponId gun) {
    const TcWeaponCategory cat = TcPrimary(gun).cat;
    const bool rifle = cat == TcWeaponCategory::BoltSniper || cat == TcWeaponCategory::SemiAutoSniper;
    TcGunSetup g;
    if (rifle) g.optic = OpticAttachment::RifleScope8x;
    if (rifle || cat == TcWeaponCategory::LightMachineGun) g.slot2 = UnderbarrelAttachment::Bipod;
    return g;
}

// The kit that stands for a class on TC maps.
inline KitId TcClassKit(TcSoldierClass cls) {
    switch (cls) {
    case TcSoldierClass::Engineer: return KitId::AntiTank;
    case TcSoldierClass::Support:  return KitId::Support;
    case TcSoldierClass::Recon:    return KitId::Sniper;
    default:                        return KitId::Assault;
    }
}

// TC maps: the side's own gun with what TC hangs on it for a beginner.
inline KitLoadoutSelection DefaultTcLoadout(KitId kit) {
    const TcSoldierClass cls = KitToTcSoldierClass(kit);
    KitLoadoutSelection s;
    if (cls == TcSoldierClass::Recon) s.optic = OpticAttachment::RifleScope8x;
    if (cls == TcSoldierClass::Recon || cls == TcSoldierClass::Support) s.underbarrel = UnderbarrelAttachment::Bipod;
    s.gadget1 = TcDefaultGadget(cls, 1);
    s.gadget2 = TcDefaultGadget(cls, 2);
    s.gadget3 = KitGadgetId::None;
    s.tc_rules = true;
    return s;
}

// The player's choices for every kit, kept apart for TC2 and TC maps because each has its own guns,
// attachments and gadgets. for_kit() gives the set of the map being played (SetTcRules).
struct PlayerLoadoutConfig {
    // TC maps: what hung on every gun when it was put away. What hangs on the gun in use is in tc_kits.
    TcGunSetup tc_guns[static_cast<size_t>(PrimaryWeaponId::Count)];

    PlayerLoadoutConfig() {
        for (size_t i = 0; i < static_cast<size_t>(PrimaryWeaponId::Count); ++i) tc_guns[i] = TcDefaultGunSetup(static_cast<PrimaryWeaponId>(i));
    }

    KitLoadoutSelection kits[static_cast<size_t>(KitId::Count)] = {
        { OpticAttachment::IronSights, BarrelAttachment::Standard, UnderbarrelAttachment::None,
          KitGadgetId::M320GrenadeLauncher, KitGadgetId::SmokeGrenade, KitGadgetId::M9Sidearm,
          SoldierCamoId::AutoDefault, 0u, KitGadgetId::MedkitBag },
        { OpticAttachment::IronSights, BarrelAttachment::Standard, UnderbarrelAttachment::None,
          KitGadgetId::AmmoBox, KitGadgetId::C4Explosive, KitGadgetId::M9Sidearm,
          SoldierCamoId::AutoDefault, 0u, KitGadgetId::Claymore },
        { OpticAttachment::IronSights, BarrelAttachment::Standard, UnderbarrelAttachment::None,
          KitGadgetId::AtLauncher, KitGadgetId::RepairTorch, KitGadgetId::M9Sidearm,
          SoldierCamoId::AutoDefault, 0u, KitGadgetId::AtMine },
        { OpticAttachment::RifleScope8x, BarrelAttachment::Standard, UnderbarrelAttachment::None,
          KitGadgetId::Claymore, KitGadgetId::TugsSensor, KitGadgetId::M9Sidearm,
          SoldierCamoId::AutoDefault, 0u, KitGadgetId::Soflam },
        { OpticAttachment::IronSights, BarrelAttachment::Standard, UnderbarrelAttachment::None,
          KitGadgetId::Defibrillator, KitGadgetId::MedkitBag, KitGadgetId::M9Sidearm,
          SoldierCamoId::AutoDefault, 0u, KitGadgetId::SmokeGrenade }
    };

    KitLoadoutSelection tc_kits[static_cast<size_t>(KitId::Count)] = {
        DefaultTcLoadout(KitId::Assault), DefaultTcLoadout(KitId::Support), DefaultTcLoadout(KitId::AntiTank),
        DefaultTcLoadout(KitId::Sniper), DefaultTcLoadout(KitId::Medic)
    };
    bool tc_rules = false;

    KitLoadoutSelection& for_kit(KitId kit) {
        const size_t idx = (static_cast<size_t>(kit) < static_cast<size_t>(KitId::Count))
            ? static_cast<size_t>(kit) : 0u;
        return tc_rules ? tc_kits[idx] : kits[idx];
    }
    const KitLoadoutSelection& for_kit(KitId kit) const {
        const size_t idx = (static_cast<size_t>(kit) < static_cast<size_t>(KitId::Count))
            ? static_cast<size_t>(kit) : 0u;
        return tc_rules ? tc_kits[idx] : kits[idx];
    }
    void SetTcRules(bool on) { tc_rules = on; }
};

// The sight that comes closest to the wanted one on a gun it does not fit: the US and the Russian sights
// have a counterpart each.
inline OpticAttachment TcClosestOptic(const TcGunOptions& gun, OpticAttachment wanted) {
    using O = OpticAttachment;
    if (gun.fits(wanted)) return wanted;
    constexpr O kClose[] = { O::Rx01Reflex, O::Kobra, O::EOTech552, O::PkAs };
    constexpr O kHolo[] = { O::EOTech552, O::PkAs, O::Rx01Reflex, O::Kobra };
    constexpr O kMid[] = { O::Acog4x, O::Pso1, O::M145_34x, O::PkA };
    constexpr O kLight[] = { O::M145_34x, O::PkA, O::Acog4x, O::Pso1 };
    constexpr O kFar[] = { O::RifleScope8x, O::Pks07, O::RifleScope6x, O::Ballistic12x };
    constexpr O kVeryFar[] = { O::Ballistic12x, O::Ballistic20x, O::RifleScope8x, O::Pks07 };
    const O* list = nullptr;
    switch (wanted) {
    case O::Rx01Reflex: case O::Kobra: case O::Irnv:                  list = kClose; break;
    case O::EOTech552: case O::PkAs:                                  list = kHolo; break;
    case O::Acog4x: case O::Pso1:                                     list = kMid; break;
    case O::M145_34x: case O::PkA:                                    list = kLight; break;
    case O::RifleScope8x: case O::RifleScope6x: case O::Pks07:        list = kFar; break;
    case O::Ballistic12x: case O::Ballistic20x:                       list = kVeryFar; break;
    default: return O::IronSights;
    }
    for (int i = 0; i < 4; ++i) if (gun.fits(list[i])) return list[i];
    return O::IronSights;
}

// TC's rules: guns by class, attachments by gun, two gadgets, any sidearm and specialization. With a
// side (1 or 2) "kit default" becomes that side's gun; without one it stays as it is, for menus and files.
inline KitLoadoutSelection SanitizeTcLoadout(KitId kit, const KitLoadoutSelection& raw, uint8_t team = 0u) {
    KitLoadoutSelection s = raw;
    s.tc_rules = true;
    PrimaryWeaponId gun = ClampPrimaryWeaponId(static_cast<uint32_t>(s.primary_weapon_id));
    if ((TcPrimary(gun).classes & KitClassBit(kit)) == 0u) gun = PrimaryWeaponId::KitDefault;
    const PrimaryWeaponId carried = gun != PrimaryWeaponId::KitDefault ? gun : TcDefaultPrimary(kit, team);
    if (team != 0u) gun = carried;
    s.primary_weapon_id = static_cast<uint16_t>(gun);

    const TcGunOptions& fits = TcGunOptionsFor(carried);
    s.optic = TcClosestOptic(fits, s.optic);
    if (!fits.fits(s.underbarrel)) s.underbarrel = UnderbarrelAttachment::None;
    if (!fits.fits(s.barrel)) s.barrel = BarrelAttachment::Standard;
    if (s.barrel == BarrelAttachment::Standard && fits.fits(BarrelAttachment::Buckshot)) s.barrel = BarrelAttachment::Buckshot;
    if (!fits.fits_camo(s.gun_camo)) s.gun_camo = 0u;
    s.bolts = static_cast<uint8_t>((s.bolts & kAllCrossbowBolts) | 1u);
    if (s.bolt >= kCrossbowBolts || ((s.bolts >> s.bolt) & 1u) == 0u) s.bolt = 0u;
    if (s.knife >= kTcKnives) s.knife = 0u;

    const TcSoldierClass cls = KitToTcSoldierClass(kit);
    if (!IsTcGadgetValid(cls, 1, s.gadget1)) s.gadget1 = TcDefaultGadget(cls, 1);
    if (!IsTcGadgetValid(cls, 2, s.gadget2)) s.gadget2 = TcDefaultGadget(cls, 2);
    s.gadget3 = KitGadgetId::None;
    s.sidearm = KitGadgetId::M9Sidearm;
    if (s.sidearm_id >= kTcSidearmCount) s.sidearm_id = 0u;
    if (s.specialization >= static_cast<uint8_t>(TcSpecialization::Count) || (s.specialization & 7u) == 0u) s.specialization = 0u;
    s.soldier_camo = ClampSoldierCamo(static_cast<uint8_t>(s.soldier_camo));
    return s;
}

struct WeaponStatModifiers {
    float recoil_mult = 1.0f;         // Standing/moving recoil multiplier (<1 = better)
    float crouch_recoil_mult = 1.0f;  // Crouch/prone recoil multiplier (Bipod drops this sharply)
    float hip_spread_mult = 1.0f;     // Hip-fire spread multiplier (LaserSight tightens this)
    float ads_spread_mult = 1.0f;     // ADS spread multiplier (HeavyBarrel tightens this)
    float ads_fov_deg = 52.0f;        // Computed ADS vertical FOV (degrees)
    float zoom_mult = 1.0f;           // Optical magnification factor (1.0x .. 8.0x)
    float muzzle_vel_mult = 1.0f;     // Bullet velocity multiplier (HeavyBarrel +, Suppressor -)
    float sound_range_mult = 1.0f;    // Spatial audio range multiplier (Suppressor 0.32x)
    float muzzle_flash_mult = 1.0f;   // Muzzle flash intensity multiplier (Suppressor 0.12x)
    bool suppressed = false;          // Suppresses firing minimap ping + sound/flash
    bool laser_active = false;        // Visible laser beam + hip-fire bonus
    bool bipod_equipped = false;      // Ultra-stable prone/crouch recoil & sway damping
};

struct WeaponUiPerfBars {
    float accuracy = 0.5f;        // [0..1] ADS & hip accuracy rating
    float recoil_control = 0.5f;  // [0..1] Controllability rating
    float range_zoom = 0.35f;     // [0..1] Effective range & optic zoom rating
    float stealth = 0.35f;        // [0..1] Acoustic/radar signature stealth rating
};

inline WeaponStatModifiers ComputeAttachmentModifiers(KitId kit, const KitLoadoutSelection& sel) {
    WeaponStatModifiers m;
    float base_fov = 52.0f;
    switch (kit) {
    case KitId::Assault:  base_fov = 52.0f; break;
    case KitId::Support:  base_fov = 54.0f; break;
    case KitId::AntiTank: base_fov = 48.0f; break;
    case KitId::Sniper:   base_fov = 46.0f; break;
    case KitId::Medic:    base_fov = 52.0f; break;
    default:              base_fov = 52.0f; break;
    }

    const OpticAttachment optic = (sel.tc_rules || IsOpticValidForKit(kit, sel.optic))
        ? sel.optic : DefaultKitLoadout(kit).optic;
    m.zoom_mult = OpticZoomMultiplier(optic);
    m.ads_fov_deg = OpticAdsFovDeg(optic, base_fov);
    switch (optic) {
    case OpticAttachment::EOTech552:
    case OpticAttachment::Rx01Reflex:
    case OpticAttachment::Kobra:
        m.ads_spread_mult *= 0.92f;
        break;
    case OpticAttachment::M145_34x:
        m.ads_spread_mult *= 0.85f;
        break;
    case OpticAttachment::Acog4x:
        m.ads_spread_mult *= 0.80f;
        break;
    case OpticAttachment::RifleScope8x:
        m.ads_spread_mult *= 0.70f;
        break;
    default:
        break;
    }

    // Suppressors, lasers and flash suppressors sit in either slot on TC's guns.
    if (SelHasSuppressor(sel)) {
        m.suppressed = true;
        m.muzzle_vel_mult *= 0.84f;
        m.recoil_mult *= 0.92f;
        m.crouch_recoil_mult *= 0.92f;
        m.hip_spread_mult *= 0.95f;
        m.sound_range_mult = 0.32f;
        m.muzzle_flash_mult = 0.12f;
    } else if (SelHasFlashSuppressor(sel)) {
        m.muzzle_flash_mult = 0.12f;
    }
    if (sel.barrel == BarrelAttachment::HeavyBarrel) {
        m.ads_spread_mult *= 0.65f;
        m.muzzle_vel_mult *= 1.25f;
        m.recoil_mult *= 1.12f;
        m.crouch_recoil_mult *= 1.08f;
        m.hip_spread_mult *= 1.08f;
    }
    if (SelHasLaser(sel)) {
        m.laser_active = true;
        m.hip_spread_mult *= 0.62f;
    }

    switch (sel.underbarrel) {
    case UnderbarrelAttachment::Foregrip:
        m.recoil_mult *= 0.72f;
        m.crouch_recoil_mult *= 0.80f;
        m.ads_spread_mult *= 1.06f;
        break;
    case UnderbarrelAttachment::Bipod:
        m.bipod_equipped = true;
        m.crouch_recoil_mult *= 0.32f;
        m.ads_spread_mult *= 0.88f;
        break;
    default:
        break;
    }

    return m;
}

inline WeaponUiPerfBars ComputeWeaponUiPerfBars(KitId kit, const KitLoadoutSelection& sel) {
    const WeaponStatModifiers m = ComputeAttachmentModifiers(kit, sel);
    WeaponUiPerfBars b;
    switch (kit) {
    case KitId::Assault:  b = { 0.62f, 0.64f, 0.50f, 0.40f }; break;
    case KitId::Support:  b = { 0.48f, 0.42f, 0.52f, 0.25f }; break;
    case KitId::AntiTank: b = { 0.56f, 0.52f, 0.58f, 0.22f }; break;
    case KitId::Sniper:   b = { 0.82f, 0.55f, 0.72f, 0.42f }; break;
    case KitId::Medic:    b = { 0.64f, 0.66f, 0.48f, 0.40f }; break;
    default:              b = { 0.60f, 0.60f, 0.50f, 0.35f }; break;
    }

    // Accuracy improves with lower ADS spread and lower hip spread
    b.accuracy += (1.0f - m.ads_spread_mult) * 0.45f + (1.0f - m.hip_spread_mult) * 0.22f;
    // Recoil control improves with lower standing and crouch/bipod recoil
    b.recoil_control += (1.0f - m.recoil_mult) * 0.62f + (1.0f - m.crouch_recoil_mult) * 0.30f;
    // Range/Zoom improves with magnification and muzzle velocity
    const float zoom_bonus = clamp_val((m.zoom_mult - 1.0f) / 7.0f, 0.0f, 1.0f) * 0.38f;
    const float vel_bonus = (m.muzzle_vel_mult - 1.0f) * 0.45f;
    b.range_zoom += zoom_bonus + vel_bonus;
    // Stealth jumps dramatically with Suppressor; visible laser slightly lowers stealth
    if (m.suppressed)   b.stealth += 0.52f;
    if (m.laser_active) b.stealth -= 0.10f;
    if (sel.barrel == BarrelAttachment::HeavyBarrel) b.stealth -= 0.06f;

    b.accuracy       = clamp_val(b.accuracy, 0.08f, 1.0f);
    b.recoil_control = clamp_val(b.recoil_control, 0.08f, 1.0f);
    b.range_zoom     = clamp_val(b.range_zoom, 0.08f, 1.0f);
    b.stealth        = clamp_val(b.stealth, 0.08f, 1.0f);
    return b;
}

inline std::string FormatAttachmentSummary(const KitLoadoutSelection& sel) {
    std::string out;
    auto append = [&](const char* tok) {
        if (!tok || tok[0] == '\0') return;
        if (!out.empty()) out += " + ";
        out += tok;
    };
    if (sel.optic != OpticAttachment::IronSights) {
        append(OpticAttachmentShortName(sel.optic));
    }
    if (sel.barrel != BarrelAttachment::Standard) {
        append(BarrelAttachmentShortName(sel.barrel));
    }
    if (sel.underbarrel != UnderbarrelAttachment::None) {
        append(UnderbarrelAttachmentShortName(sel.underbarrel));
    }
    if (out.empty()) return "IRON";
    return out;
}

enum class WeatherPreset : uint8_t {
    TropicalNoon = 0,
    GoldenSunset = 1,
    OvercastStorm = 2,
    NightNvgOps = 3,
    Count = 4
};

inline const char* WeatherPresetName(WeatherPreset w) {
    switch (w) {
    case WeatherPreset::TropicalNoon:  return "TROPICAL NOON";
    case WeatherPreset::GoldenSunset:  return "GOLDEN SUNSET";
    case WeatherPreset::OvercastStorm: return "OVERCAST STORM";
    case WeatherPreset::NightNvgOps:   return "NIGHT NVG OPS";
    default:                           return "TROPICAL NOON";
    }
}

inline const char* GameModeName(GameMode mode) {
    switch (mode) {
    case GameMode::Conquest:    return "CONQUEST";
    case GameMode::Coop:        return "CO-OP";
    case GameMode::ZombieHorde: return "ZOMBIE HORDE";
    case GameMode::Rush:        return "RUSH";
    case GameMode::SquadRush:   return "SQUAD RUSH";
    case GameMode::TeamDeathmatch:  return "TEAM DEATHMATCH";
    case GameMode::SquadDeathmatch: return "SQUAD DEATHMATCH";
    case GameMode::Domination:  return "DOMINATION";
    case GameMode::GunMaster:   return "GUN MASTER";
    default:                    return "CONQUEST";
    }
}

// The same as one word, for the settings file and the command line
inline const char* GameModeKey(GameMode mode) {
    switch (mode) {
    case GameMode::Coop:            return "coop";
    case GameMode::ZombieHorde:     return "horde";
    case GameMode::Rush:            return "rush";
    case GameMode::SquadRush:       return "squadrush";
    case GameMode::TeamDeathmatch:  return "tdm";
    case GameMode::SquadDeathmatch: return "sdm";
    case GameMode::Domination:      return "domination";
    case GameMode::GunMaster:       return "gunmaster";
    default:                        return "conquest";
    }
}
inline bool GameModeFromText(const std::string& text, GameMode& out) {
    std::string t;
    for (const char c : text) {
        if (c == ' ' || c == '\t' || c == '_' || c == '-') continue;
        t += (c >= 'A' && c <= 'Z') ? static_cast<char>(c + 32) : c;
    }
    if (t == "zombie" || t == "zombiehorde") t = "horde";
    else if (t == "teamdeathmatch") t = "tdm";
    else if (t == "squaddeathmatch" || t == "sqdm") t = "sdm";
    else if (t == "dom" || t == "conquestdomination") t = "domination";
    else if (t == "gm") t = "gunmaster";
    for (uint8_t i = 0u; i < static_cast<uint8_t>(GameMode::Count); ++i) {
        const GameMode m = static_cast<GameMode>(i);
        if (t != GameModeKey(m) && !(t.size() == 1u && t[0] == static_cast<char>('0' + i))) continue;
        out = m;
        return true;
    }
    return false;
}
// What came over the network
inline GameMode GameModeFromByte(uint8_t b) {
    return b < static_cast<uint8_t>(GameMode::Count) ? static_cast<GameMode>(b) : GameMode::Conquest;
}

inline const char* KitName(KitId kit) {
    switch (kit) {
    case KitId::Assault:  return "ASSAULT";
    case KitId::Support:  return "SUPPORT";
    case KitId::AntiTank: return "ANTI-TANK";
    case KitId::Sniper:   return "SNIPER";
    case KitId::Medic:    return "MEDIC";
    default:              return "ASSAULT";
    }
}

inline const char* KitPrimaryWeaponName(KitId kit) {
    switch (kit) {
    case KitId::Assault:  return "M4A1 / M16A2";
    case KitId::Support:  return "M249 SAW";
    case KitId::AntiTank: return "G36C / AKS-74u";
    case KitId::Sniper:   return "M40A5 / SV-98";
    case KitId::Medic:    return "M416 / AK-74M";
    default:              return "M4A1";
    }
}

inline const char* AppScreenName(AppScreen screen) {
    switch (screen) {
    case AppScreen::MainMenu:          return "MainMenu";
    case AppScreen::SingleplayerSetup: return "SingleplayerSetup";
    case AppScreen::ServerBrowser:     return "ServerBrowser";
    case AppScreen::Options:           return "Options";
    case AppScreen::Loading:           return "Loading";
    case AppScreen::DeployScreen:      return "DeployScreen";
    case AppScreen::Playing:           return "Playing";
    case AppScreen::PauseMenu:         return "PauseMenu";
    case AppScreen::DeathCam:          return "DeathCam";
    case AppScreen::RoundEnd:          return "RoundEnd";
    default:                           return "Unknown";
    }
}

// ============================================================================
// Map Catalog, Server Browser, Match Config & Session State
// ============================================================================

struct MapCatalogEntry {
    std::string mod_name;
    std::string map_name;
    bool has_qtr = false;
    int max_coop_size = 64;
    bool is_tc = false;
    bool supports_rush = false;
};

struct ServerListing {
    std::string host_ip;
    uint16_t port = 17567;
    std::string server_name;
    std::string mod_name;
    std::string map_name;
    GameMode mode = GameMode::Conquest;
    uint32_t bot_count = 4000;
    uint16_t human_count = 0;
    uint16_t max_humans = 64;
    int32_t t1_tickets = 2000;
    int32_t t2_tickets = 2000;
    float ping_ms = 0.0f;
    TcServerRules tc_server;
};

struct MatchConfig {
    std::string mod_name = "AIX2";
    std::string map_name = "aix_wake_island_2007";
    GameMode mode = GameMode::Conquest;
    uint32_t bot_count = 4000;
    uint32_t threads = 32;
    uint32_t team1_ratio_pct = 50;
    std::string server_name = TURNCOAT_PRODUCT_NAME " 4000-Bot War";
    uint16_t port = 17567;
    WeatherPreset weather = WeatherPreset::TropicalNoon;
    bool weather_chosen = false; // picked in this session (never saved); until then a TC level keeps its own light
    TcServerRules tc_server;   // NORMAL, HARDCORE ... on TC maps
    bool tc_rules = false;      // on maps of TC2 and AIX2 the soldiers fight by TC's rules as well, and with its guns
};

// Which expansion a map of TC came with: "XP2_Skybar" is of the second one. 0 = none.
inline int TcPackOf(const std::string& map_name) {
    const bool named = map_name.size() > 4u && (map_name[0] == 'X' || map_name[0] == 'x') && (map_name[1] == 'P' || map_name[1] == 'p') && map_name[3] == '_';
    return named && map_name[2] >= '1' && map_name[2] <= '5' ? map_name[2] - '0' : 0;
}

// The maps TC came with have numbers: "MP_001" is Grand Bazaar. Only Operation Metro has a name.
inline bool IsTcNumber(const std::string& map_name) {
    const auto digit = [&](size_t i) { return map_name[i] >= '0' && map_name[i] <= '9'; };
    return map_name.size() == 6u && (map_name[0] == 'M' || map_name[0] == 'm') && (map_name[1] == 'P' || map_name[1] == 'p') && map_name[2] == '_' &&
           digit(3u) && digit(4u) && digit(5u);
}

// Turncoat maps play by TC's rules and with TC's guns.
inline bool IsTcMap(const std::string& mod_name, const std::string& map_name) {
    const auto same = [](const std::string& a, const char* b) {
        size_t i = 0u;
        for (; i < a.size() && b[i]; ++i) {
            const char x = (a[i] >= 'A' && a[i] <= 'Z') ? static_cast<char>(a[i] + 32) : a[i];
            if (x != b[i]) return false;
        }
        return i == a.size() && b[i] == '\0';
    };
    return same(mod_name, "tc") || same(map_name, "mp_subway") || TcPackOf(map_name) > 0 || IsTcNumber(map_name);
}
inline bool IsTcMap(const MatchConfig& m) { return IsTcMap(m.mod_name, m.map_name); }
// Whose rules count is another question than whose map it is
inline bool PlaysTcRules(const MatchConfig& m) { return m.tc_rules || IsTcMap(m); }

// The buildings of Close Quarters are too small for the bases and stations of the big modes; their own Conquest is Domination. No other
// map has that, nor Gun Master.
inline GameMode ModeOnMap(const std::string& map_name, GameMode mode) {
    if (TcPackOf(map_name) != 2) return mode == GameMode::Domination ? GameMode::Conquest : mode == GameMode::GunMaster ? GameMode::TeamDeathmatch : mode;
    if (IsConquestMode(mode)) return GameMode::Domination;
    return IsDeathmatchMode(mode) ? mode : GameMode::TeamDeathmatch;
}

// TC's rules on a map of TC2 have flags only: nothing there says where M-COMs or the grounds of the small modes would be
inline GameMode ModeOnMap(const MatchConfig& m) {
    return PlaysTcRules(m) && !IsTcMap(m) ? GameMode::Conquest : ModeOnMap(m.map_name, m.mode);
}

inline bool HasOwnLight(const MatchConfig& m) {
    return m.mod_name == "TC" || m.mod_name == "tc";
}

// The next weather of the round (F6 and the menu); the light a TC level was made with is one of its stops
inline void CycleWeather(MatchConfig& m) {
    const uint32_t next = static_cast<uint32_t>(m.weather) + 1u;
    const bool own_light = HasOwnLight(m);
    if (own_light && !m.weather_chosen) {
        m.weather = WeatherPreset::TropicalNoon;
        m.weather_chosen = true;
    } else if (next < static_cast<uint32_t>(WeatherPreset::Count)) {
        m.weather = static_cast<WeatherPreset>(next);
        m.weather_chosen = true;
    } else {
        m.weather = WeatherPreset::TropicalNoon;
        m.weather_chosen = !own_light;
    }
}

inline const char* MatchWeatherName(const MatchConfig& m) {
    return HasOwnLight(m) && !m.weather_chosen ? "AS ON THE MAP" : WeatherPresetName(m.weather);
}

// Sprint 40: Proportional starting ticket pool scaled linearly with bot count & team force ratio.
//   Conquest / TDM: 10 tickets per soldier on each team (e.g., 64 bots -> 320/320, 4,000 -> 20,000/20,000, 10,000 -> 50,000/50,000).
//   Zombie Horde:   Defenders = max(500, t1_bots * 5), Horde = max(2500, t2_bots * 3).
inline void ComputeProportionalTickets(
    uint32_t bot_count,
    GameMode mode,
    uint32_t team1_ratio_pct,
    int32_t& out_t1_tickets,
    int32_t& out_t2_tickets)
{
    if (bot_count == 0u) {
        out_t1_tickets = 999;
        out_t2_tickets = 999;
        return;
    }
    const uint32_t clamped_ratio = (team1_ratio_pct < 10u) ? 10u : ((team1_ratio_pct > 90u) ? 90u : team1_ratio_pct);
    const uint32_t eff_bots = bot_count;
    const uint32_t t1_bots = (eff_bots * clamped_ratio) / 100u;
    const uint32_t t2_bots = (eff_bots > t1_bots) ? (eff_bots - t1_bots) : 1u;

    if (mode == GameMode::ZombieHorde) {
        const int32_t d_tix = static_cast<int32_t>(t1_bots) * 5;
        const int32_t h_tix = static_cast<int32_t>(t2_bots) * 3;
        out_t1_tickets = (d_tix < 500) ? 500 : d_tix;
        out_t2_tickets = (h_tix < 2500) ? 2500 : h_tix;
    } else {
        const int32_t t1_tix = static_cast<int32_t>(t1_bots) * 10;
        const int32_t t2_tix = static_cast<int32_t>(t2_bots) * 10;
        out_t1_tickets = (t1_tix < 250) ? 250 : t1_tix;
        out_t2_tickets = (t2_tix < 250) ? 250 : t2_tix;
    }
}

struct DeployRequest {
    uint8_t team = 1;
    KitId kit = KitId::Assault;
    int32_t cp_index = 0;
    PlayerLoadoutConfig loadout{};
    uint8_t soldier_camo = 0u; // SoldierCamoId (0 = AutoDefault)
    uint8_t primary_weapon_id = 0u; // M4 F9: PrimaryWeaponId (0 = KitDefault, 1..20 = B2K+CQ)
    // TC maps: where to appear. cp_index stays the fallback for bases and flags.
    uint8_t spawn_kind = 0u;        // TcSpawnKind
    int32_t spawn_ref = -1;         // TcSpawnOption::ref
    bool spy = false;               // as the spy of their side: a knife, a radio beacon and the others' uniform, whatever the kit says
};

struct ScoreboardEntry {
    char name[32] = {};
    uint8_t team = 1;
    uint8_t is_human = 0;
    uint16_t kills = 0;
    uint16_t deaths = 0;
    int32_t score = 0;
};

struct UiMouseInput {
    float x = 0.0f;
    float y = 0.0f;
    bool lmb_down = false;
    bool lmb_clicked = false;
    bool rmb_clicked = false;
    int wheel_delta = 0;
    char typed_char = 0;
    bool backspace = false;
    bool enter = false;
    bool escape = false;
    int step_x = 0, step_y = 0;  // arrow keys: right and down count up
    int tab = 0;                 // the TAB key: 1, with SHIFT -1
    uint16_t key = 0;            // the key or button just pressed, see input::KeyCode
};

// What this game adds to TC's rules, as the player or the server wants it. Only on TC maps.
struct TcHouseRules {
    bool quick_respawn = true;        // the player is back 3 s after giving up; TC counts 15 from going down, however early that is
    bool overrule_bots = true;        // the spy's place and those in the spy's squad: the player gets a bot's as soon as it falls
    uint16_t knife_check_one_in = 20; // one in so many who see one of their own with a knife goes after them and fires to find out; 0 = nobody
    uint16_t power_cuts = 60;         // the electricity of a hall can be cut (core/tc_power.h) and is back after so many seconds; 0 = it cannot
    static constexpr uint16_t kForGood = 9999; // or not before somebody throws the switch again
    uint16_t bots_iq = 100;           // how good the bots of both sides are on average: aim, reactions, and what they notice. People have 100,
                                      // and two out of three are within 15 of it
    friend bool operator==(const TcHouseRules&, const TcHouseRules&) = default;
};

struct OptionsState {
    float mouse_sens = 0.0022f;
    float master_volume = 0.8f;
    // On TC maps, as in TC's own menu
    float music_volume = 0.7f;
    float dialog_volume = 0.7f;       // announcer, radio and shouting
    uint8_t speakers = 2;             // 0 war tapes, 1 TV, 2 hi-fi, 3 home cinema, 4 headphones
    bool enhanced_stereo = false;     // sounds all around the head when wearing headphones
    bool elevator_music = true;       // tunes in the lifts, an addition of our own
    float view_distance = 2200.0f;
    bool fullscreen = false;
    bool shadows_enabled = true;

    // Sprint 7: Flight Stick & Hardware Force Feedback (Microsoft SideWinder FF2)
    bool joystick_enabled = true;
    float ffb_strength = 0.85f;       // 0.0 .. 1.0
    float joy_deadzone = 0.08f;       // 0.0 .. 0.25
    bool joy_invert_pitch = false;    // false = pull back nose UP (standard flight stick)
    std::string detected_stick_name;  // runtime display name (e.g. "SideWinder Force Feedback 2")
    bool detected_stick_ffb = false;

    // Wave B R1: User UI Scale multiplier ([0.75f, 2.00f], 1.0f = Auto / 100%)
    float ui_scale = 1.0f;

    bool show_fps = false;            // frames per second on TC maps, which have no telemetry box ([F11])
    bool earn_unlocks = false;        // TC maps: guns, attachments and gear have to be earned first, as in TC
    bool match_waits = true;          // TC maps: the match begins when the player deploys, otherwise at once
    uint8_t holiday_spirit = 1;       // HolidaySpirit: the game dresses up never, on 24 to 26 December or always
    std::string player_name = TURNCOAT_MY_NAME; // the player's gamer tag, see TcPlayerName
    std::string clan_tag;                      // ... and that of their clan, see TcClanTag
    TcHouseRules rules;
    input::KeyBindings keys;
    PictureOptions picture;
    HandlingOptions handling;
    AiOptions ai;                     // AI players, whose head is a program outside of the game
    friend bool operator==(const OptionsState&, const OptionsState&) = default;
};

// ============================================================================
// Pure-C++ 2D UI Draw List (built by ui::MenuSystem, rendered by HudRenderer)
// ============================================================================

enum class TcUiSpriteId : uint8_t {
    None = 0,
    KitAssault,       // ui/art/menu/icons/menukitassaultxl
    KitEngineer,      // ui/art/menu/icons/menukitengineerxl
    KitSupport,       // ui/art/menu/icons/menukitsupportxl
    KitRecon,         // ui/art/menu/icons/menukitreconxl
    VehMbt,           // ui/art/menu/icons/menuvehiclembtxl
    VehIfv,           // ui/art/menu/icons/menuvehicleifvxl
    VehJet,           // ui/art/menu/icons/menuvehiclejetsxl
    VehAttackHeli,    // ui/art/menu/icons/menuvehicleattackhelixl
    VehScoutHeli,     // ui/art/menu/icons/menuvehiclescouthelixl
    VehMobileAa,      // ui/art/menu/icons/menuvehiclemobileaaxl
    ModeConquest,     // ui/art/gamemode/gm_cq
    ModeRush,         // ui/art/gamemode/gm_rush
    LevelThumbMetro,  // ui/art/menu/levelthumbs/mp15_thumb
    HudBgContainer,   // ui/art/hud/bgcontainer
    HudBgContainerBox,// ui/art/hud/bgcontainerbox
    WeaponM4A1,       // ui/art/persistence/weapons/... (m4a1 / m16a3 fallback match)
    WeaponM249,       // ui/art/persistence/weapons/... (m249 / pkp)
    WeaponSmaw,       // ui/art/persistence/weapons/... or persistence/kititem/... (rpg/smaw)
    WeaponSniper,     // ui/art/persistence/weapons/... (m40a5 / m98b)
    GadgetMedkit,     // ui/art/persistence/kititem/... (medkit)
    FactionUs,        // ui/art/menu/icons/*us* or faction emblem lookup in UI.sb (vector fallback if absent)
    FactionRu,        // ui/art/menu/icons/*ru* or faction emblem lookup in UI.sb (vector fallback if absent)
    ObjectiveFlag,    // ui/art/hud/*flag* / conquest icon lookup in UI.sb (vector fallback if absent)
    ObjectiveMcom,    // ui/art/hud/*mcom* / rush crate icon lookup in UI.sb (vector fallback if absent)
    Count
};

enum class UiDrawCmdType : uint8_t {
    Rect = 0,
    RectOutline = 1,
    Line = 2,
    Triangle = 3,
    Text = 4,
    TacticalMap = 5,
    Cursor = 6,
    Sprite = 7
};

struct UiDrawCmd {
    UiDrawCmdType type = UiDrawCmdType::Rect;
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;        // or x1 for Line / Triangle
    float h = 0.0f;        // or y1 for Line / Triangle
    float p0 = 0.0f;       // thickness / scale / x2
    float p1 = 0.0f;       // y2 / extra param
    Vec4 color = {1.0f, 1.0f, 1.0f, 1.0f};
    std::string text;
    bool flag0 = true;     // Text: shadow; TacticalMap: show_soldiers
    bool flag1 = true;     // TacticalMap: show_control_points
    int32_t int_param = -1; // TacticalMap: selected_cp_index; Cursor: style
    uint8_t team_filter = 1; // TacticalMap: friendly team for highlight
    TcUiSpriteId sprite_id = TcUiSpriteId::None;
    uint8_t fallback_shape = 0u;
};

struct UiDrawList {
    std::vector<UiDrawCmd> commands;
    std::vector<TcUiCmd> tc; // TC's own menu look, drawn after `commands`
    bool show_cursor = false;
    float cursor_x = 0.0f;
    float cursor_y = 0.0f;
    bool draw_ingame_hud = true;

    void clear() {
        commands.clear();
        tc.clear();
        show_cursor = false;
        draw_ingame_hud = true;
    }

    void add_rect(float x, float y, float w, float h, const Vec4& col) {
        UiDrawCmd c;
        c.type = UiDrawCmdType::Rect;
        c.x = x; c.y = y; c.w = w; c.h = h;
        c.color = col;
        commands.push_back(std::move(c));
    }

    void add_rect_outline(float x, float y, float w, float h, float thick, const Vec4& col) {
        UiDrawCmd c;
        c.type = UiDrawCmdType::RectOutline;
        c.x = x; c.y = y; c.w = w; c.h = h;
        c.p0 = thick;
        c.color = col;
        commands.push_back(std::move(c));
    }

    void add_line(float x0, float y0, float x1, float y1, float thick, const Vec4& col) {
        UiDrawCmd c;
        c.type = UiDrawCmdType::Line;
        c.x = x0; c.y = y0; c.w = x1; c.h = y1;
        c.p0 = thick;
        c.color = col;
        commands.push_back(std::move(c));
    }

    void add_triangle(float x0, float y0, float x1, float y1, float x2, float y2, const Vec4& col) {
        UiDrawCmd c;
        c.type = UiDrawCmdType::Triangle;
        c.x = x0; c.y = y0; c.w = x1; c.h = y1;
        c.p0 = x2; c.p1 = y2;
        c.color = col;
        commands.push_back(std::move(c));
    }

    void add_text(float x, float y, float scale, const std::string& txt, const Vec4& col, bool shadow = true) {
        UiDrawCmd c;
        c.type = UiDrawCmdType::Text;
        c.x = x; c.y = y; c.p0 = scale;
        c.color = col;
        c.text = txt;
        c.flag0 = shadow;
        commands.push_back(std::move(c));
    }

    void add_tactical_map(float x, float y, float w, float h, int32_t selected_cp, uint8_t friendly_team, bool show_soldiers = true, bool show_cps = true) {
        UiDrawCmd c;
        c.type = UiDrawCmdType::TacticalMap;
        c.x = x; c.y = y; c.w = w; c.h = h;
        c.int_param = selected_cp;
        c.team_filter = friendly_team;
        c.flag0 = show_soldiers;
        c.flag1 = show_cps;
        commands.push_back(std::move(c));
    }

    void add_sprite(float x, float y, float w, float h, TcUiSpriteId sprite, const Vec4& tint = {1.0f, 1.0f, 1.0f, 1.0f}, uint8_t fallback_shape = 0u) {
        UiDrawCmd c;
        c.type = UiDrawCmdType::Sprite;
        c.x = x; c.y = y; c.w = w; c.h = h;
        c.color = tint;
        c.sprite_id = sprite;
        c.fallback_shape = fallback_shape;
        commands.push_back(std::move(c));
    }
};

// ============================================================================
// M5b: Authentic TC EBX Weapon & Vehicle Ballistics Specification Structs
// ============================================================================

struct TcDispersionCone {
    float min_angle_deg = 0.5f;
    float max_angle_deg = 2.0f;
    float inc_per_shot_deg = 0.25f;
    float dec_per_sec_deg = 12.0f;
};

struct TcGunSwayStance {
    TcDispersionCone base_idle{};
    TcDispersionCone moving{};
    TcDispersionCone jumping{};
    TcDispersionCone sprinting{};
    TcDispersionCone vaulting{ 2.5f, 7.0f, 0.1f, 15.0f }; // going over something
    float recoil_pitch_deg = 0.35f;        // RecoilAmplitudeIncPerShot
    float recoil_pitch_max_deg = 10.0f;    // RecoilAmplitudeMax
    float recoil_yaw_min_deg = -0.20f;     // HorizontalRecoilAmplitudeIncPerShotMin (signed)
    float recoil_yaw_max_deg = 0.20f;      // HorizontalRecoilAmplitudeIncPerShotMax (signed)
    float recoil_yaw_abs_deg = 0.20f;      // Legacy max(|min|, |max|) kept for backward compat
    float recoil_yaw_cap_deg = 10.0f;      // HorizontalRecoilAmplitudeMax
    float recoil_decrease_factor = 18.0f;  // RecoilAmplitudeDecreaseFactor
};

struct TcDispersionMod {
    float min_angle_mult = 1.0f;
    float max_angle_mult = 1.0f;
    float inc_per_shot_mult = 1.0f;
    float dec_per_sec_mult = 1.0f;
    float recoil_pitch_mult = 1.0f;
    float recoil_yaw_mult = 1.0f;
    bool requires_supported = false;
};

// What it costs to have rounds flying past. All of it is added in full under full suppression.
struct TcShakenGun {
    float min_add_deg = 1.5f;         // to the spread
    float inc_add_deg = 0.1f;         // to what each shot adds to it
    float dec_add_deg = 1.0f;         // to how fast it gets smaller
    float up_add = 1.0f;              // to the factors on the kick, 1 = twice as much
    float side_add = 1.5f;
};

// Another stance throws the aim: the spread is at least this wide and comes down over so many seconds.
struct TcStanceShake {
    float deg = 0.0f;
    float seconds = 0.0f;
};

// What becomes of a soldier a projectile strikes, and of the projectile, per part of the body (TcBodyZone: head, chest,
// body, arms, legs). TC's material grid has it for every kind of projectile.
struct TcBodyFactors {
    float hurt[5] = { 2.0f, 1.0f, 1.0f, 1.0f, 0.91f }; // times its damage
    float pass[5] = { 1.0f, 0.8f, 0.8f, 0.8f, 0.8f };  // share of it left for whoever stands behind, 0 = it ends there
    bool operator==(const TcBodyFactors&) const = default;
};

// Pellets and heavy pistol rounds shake those they miss less when they come from close by: this share of it up to from_m, all
// of it from to_m on.
struct TcNearMiss {
    float least = 1.0f, from_m = 0.0f, to_m = 0.0f;
    float At(float m) const { return m >= to_m || to_m <= from_m ? 1.0f : least + (1.0f - least) * std::max(0.0f, m - from_m) / (to_m - from_m); }
    bool operator==(const TcNearMiss&) const = default;
};

// How a gun handles, beyond the flight of its bullets. Read from the weapon's own files.
struct TcGunHandling {
    uint8_t fire_modes = 1u;          // bit n = TcFireMode n: 1 auto, 2 burst, 4 single, 8 bolt, 16 pump
    uint8_t default_mode = 0u;        // TcFireMode the gun comes with
    uint8_t burst_rounds = 3u;
    float burst_rpm = 0.0f;           // > 0 when bursts are fired faster than automatic fire
    float deploy_s = 0.5f;            // from the holster to the first shot
    float sight_s = 0.25f;            // from the holster to the sight
    float swap_s = 0.5f;              // from the gun to the launcher under its barrel, and back
    float bipod_s[2] = { 0.3f, 0.3f }; // until the bipod holds the gun: standing or crouched, lying
    float low_ammo = 0.3f;            // share of a magazine from which on the display warns
    float reload_threshold = 0.85f;   // share of the reload after which the new magazine counts
    bool reload_one_by_one = false;   // tube magazines: shell by shell, a shot interrupts it
    float suppression = 7.0f;         // what a near miss adds
    TcNearMiss near_miss{};
    float knock = 25.0f;              // the push of a hit: a bullet 25, a slug 50, every pellet 5
    TcBodyFactors body{};
    float blast_inner_m = 0.0f;       // explosive shells: full damage within this
    bool chambered_round = false;     // mag_size counts the round in the chamber (30 + 1)
    bool straight_pull = false;       // the bolt (or pump) is worked without leaving the sight
    bool bolt_on_release = false;     // the bolt waits until the trigger is let go ...
    bool bolt_after_sight = false;    // ... and the sight ...
    bool bolt_on_pull = false;        // ... or until the trigger is pulled once more
    bool back_to_sight = true;        // then the eye goes back to the sight by itself
    bool reload_waits = false;        // the empty gun is reloaded only then, too
    bool lowers = false;              // it goes down while a comrade stands right in front of it (LowerOnOwnTeam)
    float bolt_delay_s = 0.0f;        // bolt and pump guns: pause after the shot, then the movement itself
    float bolt_time_s = 0.0f;
    bool has_pellet_cone = false;     // shotguns: the pellets fill a cone of their own around the aim
    TcDispersionCone pellet_cone{};
    float recoil_return_firing = 0.1f; // share of the recoil recovery that works while shooting
    float kick_spring = 250.0f;       // the view follows the kick like a mass on this spring
    float kick_damping = 0.35f;
    TcShakenGun shaken[2]{};         // from the hip, through the sight
    TcStanceShake stance_shake[3][3] = { { {}, {}, { 7.0f, 1.0f } }, { {}, {}, { 7.0f, 1.0f } }, { {}, {}, {} } }; // from, to: stand, crouch, prone
    uint16_t ammo_bag_rounds = 0u;    // what an ammo bag hands out at a time (0 = one magazine)
    float ammo_bag_delay_mult = 1.0f;
    float reload_start_s = 0.0f;      // shell by shell: before the first one goes in
    bool silenced = false;            // quiet by itself (AS VAL, silenced pistols)
};

// Looking down a gun's sight. Every gun has its own entry per sight: the same scope is 6x on one gun
// and 8x on another.
struct TcSightView {
    bool from_game = false;
    float fov_deg = 40.0f;            // vertical field of view
    float gun_fov_deg = 0.0f;         // the same for drawing the gun in hand, which TC brings much closer to the eye; 0 = as the world
    float look_mult = 0.5f;           // turning speed
    float move_mult = 0.5f;           // walking speed
    float zoom_in_s = 0.15f;          // until the shots go where it looks, and until they no longer do
    float zoom_out_s = 0.15f;
    float view_in_s = 0.15f;          // until the view is as near as it gets, and as far as before
    float view_out_s = 0.15f;
    float sway_pitch = 0.0f;          // how far the sight drifts, and at rest on a bipod or a wall
    float sway_yaw = 0.0f;
    float sway_pitch_supported = 0.0f;
    float sway_yaw_supported = 0.0f;
    float sway_pitch_rate = 1.5f;     // rad/s along its path
    float sway_yaw_rate = 0.5f;
    bool breath_control = false;      // the soldier can hold their breath
    float exposure_area = 1.0f;       // the exposure is measured on this share of the picture around its middle
    // Magnification over the view from the hip (55 degrees in TC).
    float Zoom() const { return std::tan(55.0f * 0.5f * 0.01745329252f) / std::tan(std::max(1.0f, fov_deg) * 0.5f * 0.01745329252f); }
};

struct TcAttachmentBallisticOverride {
    bool valid = false;
    float muzzle_speed_mps = 0.0f; // >0 overrides Shot.InitialSpeed.z
    float start_damage = 0.0f;     // >0 overrides BulletEntityData.StartDamage
    float end_damage = 0.0f;       // >0 overrides BulletEntityData.EndDamage
    float falloff_start_m = 0.0f;
    float falloff_end_m = 0.0f;
    float gravity_mps2 = 0.0f;
    bool is_silenced = false;
    // The rest follows the same rule: 0 = as without the attachment.
    float time_to_live_s = 0.0f;
    float suppression = 0.0f;
    float knock = 0.0f;
    TcNearMiss near_miss{};
    bool has_near_miss = false;
    float blast_damage = 0.0f;     // explosive shells
    float blast_radius_m = 0.0f;
    float blast_inner_m = 0.0f;
    bool has_body = false;
    TcBodyFactors body{};
    uint32_t pellets_per_shot = 0u;
    float rate_of_fire_rpm = 0.0f;
    float effective_rpm = 0.0f;
    float bolt_delay_s = 0.0f;
    float bolt_time_s = 0.0f;
    int32_t mag_size = 0;
    int32_t num_mags = 0;
    float reload_empty_s = 0.0f;
    float reload_tactical_s = 0.0f;
    bool has_pellet_cone = false;
    TcDispersionCone pellet_cone{};
    bool straight_pull = false;
    TcDispersionMod stand_no_zoom{};
    TcDispersionMod stand_zoom{};
    TcDispersionMod crouch_no_zoom{};
    TcDispersionMod crouch_zoom{};
    TcDispersionMod prone_no_zoom{};
    TcDispersionMod prone_zoom{};
};

struct TcWeaponBallisticSpec {
    bool loaded_from_ebx = false;
    float rate_of_fire_rpm = 650.0f;
    float effective_rpm = 650.0f; // Incorporates BoltActionDelay + BoltActionTime for bolt/pump rifles & shotguns
    float muzzle_speed_mps = 600.0f;
    float gravity_mps2 = 9.81f;
    float drag_coeff = 0.00055f;
    float start_damage = 25.0f;
    float end_damage = 18.4f;
    float falloff_start_m = 8.0f;
    float falloff_end_m = 50.0f;
    float time_to_live_s = 1.5f;
    float blast_damage = 0.0f;
    float blast_radius_m = 0.0f;
    uint32_t pellets_per_shot = 1u;
    int32_t mag_size = 30;
    int32_t num_mags = 6;
    float reload_empty_s = 2.5f;
    float reload_tactical_s = 1.9f;
    float first_shot_recoil_mult = 2.0f;
    TcGunHandling handling{};

    TcGunSwayStance stand_no_zoom{};
    TcGunSwayStance stand_zoom{};
    TcGunSwayStance crouch_no_zoom{};
    TcGunSwayStance crouch_zoom{};
    TcGunSwayStance prone_no_zoom{};
    TcGunSwayStance prone_zoom{};

    // Attachment modifiers indexed cleanly by underbarrel/muzzle/tactical roles
    TcAttachmentBallisticOverride mod_heavy_barrel{};
    TcAttachmentBallisticOverride mod_silencer{};
    TcAttachmentBallisticOverride mod_flash_supp{};
    TcAttachmentBallisticOverride mod_foregrip{};
    TcAttachmentBallisticOverride mod_bipod{};
    TcAttachmentBallisticOverride mod_laser_sight{};
    TcAttachmentBallisticOverride mod_tactical_light{};
    TcAttachmentBallisticOverride mod_straight_pull{};
    TcAttachmentBallisticOverride mod_extended_mag{};
    TcAttachmentBallisticOverride mod_buckshot{};
    TcAttachmentBallisticOverride mod_flechette{};
    TcAttachmentBallisticOverride mod_frag{};
    TcAttachmentBallisticOverride mod_slug{};

    TcSightView sights[kOpticSlots]{}; // by OpticAttachment
};

enum class TcVehicleWeaponRole : uint8_t {
    MbtCannon = 0,
    CoaxLmg = 1,
    CoaxHmg = 2,
    MountedM2hb = 3,
    MountedMinigun = 4,
    IfvAutocannon = 5,
    VulcanAa = 6,
    JetCannon = 7,
    Gau8Cannon = 8,
    HeliAutocannon = 9,
    HeliGunnerCannon = 10,
    Count = 11
};

struct TcVehicleWeaponSpec {
    bool loaded_from_ebx = false;
    TcVehicleWeaponRole role = TcVehicleWeaponRole::CoaxLmg;
    float rate_of_fire_rpm = 600.0f;
    float muzzle_speed_mps = 800.0f;
    float gravity_mps2 = 9.81f;
    float drag_coeff = 0.00035f;
    float start_damage = 25.0f;
    float end_damage = 18.0f;
    float falloff_start_m = 10.0f;
    float falloff_end_m = 100.0f;
    float blast_damage = 0.0f;
    float blast_radius_m = 0.0f;
    float disp_min_deg = 0.1f;
    float disp_max_deg = 1.2f;
    float disp_inc_deg = 0.08f;
    float disp_dec_deg = 2.0f;
    float heat_per_bullet = 0.05f;
    float heat_drop_per_sec = 0.25f;
    // Wave A R2: Authentic TC vehicle/air weapon recoil & camera impulse
    float recoil_pitch_deg = 0.12f;
    float recoil_yaw_abs_deg = 0.05f;
    float recoil_decrease_factor = 12.0f;
    float camera_impulse = 0.12f;
};

inline void ApplyDefaultVehicleWeaponRecoil(TcVehicleWeaponSpec& s) {
    switch (s.role) {
    case TcVehicleWeaponRole::MbtCannon:
        s.recoil_pitch_deg = 1.80f;
        s.recoil_yaw_abs_deg = 0.25f;
        s.recoil_decrease_factor = 6.0f;
        s.camera_impulse = 1.00f;
        break;
    case TcVehicleWeaponRole::CoaxLmg:
        s.recoil_pitch_deg = 0.10f;
        s.recoil_yaw_abs_deg = 0.06f;
        s.recoil_decrease_factor = 14.0f;
        s.camera_impulse = 0.08f;
        break;
    case TcVehicleWeaponRole::CoaxHmg:
        s.recoil_pitch_deg = 0.22f;
        s.recoil_yaw_abs_deg = 0.10f;
        s.recoil_decrease_factor = 10.0f;
        s.camera_impulse = 0.18f;
        break;
    case TcVehicleWeaponRole::MountedM2hb:
        s.recoil_pitch_deg = 0.35f;
        s.recoil_yaw_abs_deg = 0.16f;
        s.recoil_decrease_factor = 12.0f;
        s.camera_impulse = 0.25f;
        break;
    case TcVehicleWeaponRole::MountedMinigun:
        s.recoil_pitch_deg = 0.06f;
        s.recoil_yaw_abs_deg = 0.04f;
        s.recoil_decrease_factor = 18.0f;
        s.camera_impulse = 0.08f;
        break;
    case TcVehicleWeaponRole::IfvAutocannon:
        s.recoil_pitch_deg = 0.28f;
        s.recoil_yaw_abs_deg = 0.12f;
        s.recoil_decrease_factor = 10.0f;
        s.camera_impulse = 0.35f;
        break;
    case TcVehicleWeaponRole::VulcanAa:
        s.recoil_pitch_deg = 0.09f;
        s.recoil_yaw_abs_deg = 0.05f;
        s.recoil_decrease_factor = 16.0f;
        s.camera_impulse = 0.12f;
        break;
    case TcVehicleWeaponRole::JetCannon:
        s.recoil_pitch_deg = 0.08f;
        s.recoil_yaw_abs_deg = 0.04f;
        s.recoil_decrease_factor = 18.0f;
        s.camera_impulse = 0.12f;
        break;
    case TcVehicleWeaponRole::Gau8Cannon:
        s.recoil_pitch_deg = 0.14f;
        s.recoil_yaw_abs_deg = 0.07f;
        s.recoil_decrease_factor = 14.0f;
        s.camera_impulse = 0.30f;
        break;
    case TcVehicleWeaponRole::HeliAutocannon:
        s.recoil_pitch_deg = 0.18f;
        s.recoil_yaw_abs_deg = 0.08f;
        s.recoil_decrease_factor = 14.0f;
        s.camera_impulse = 0.20f;
        break;
    case TcVehicleWeaponRole::HeliGunnerCannon:
    default:
        s.recoil_pitch_deg = 0.22f;
        s.recoil_yaw_abs_deg = 0.10f;
        s.recoil_decrease_factor = 12.0f;
        s.camera_impulse = 0.24f;
        break;
    }
}

} // namespace turncoat

#include "config_ini.h"
#include "player_options_ini.h"


#include "../core/tc_ui_theme.h"
#include "../core/types.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>

namespace turncoat {
namespace {

std::string trim_copy(const std::string& s) {
    size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) {
        ++start;
    }
    size_t end = s.size();
    while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) {
        --end;
    }
    return s.substr(start, end - start);
}

std::string to_lower_copy(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

std::string sanitize_ini_value(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        if (c != '\r' && c != '\n' && c != '\0') {
            out.push_back(c);
        }
    }
    return trim_copy(out);
}

bool parse_float_safe(const std::string& val, float& out) {
    if (val.empty()) return false;
    char* end_ptr = nullptr;
    float parsed = std::strtof(val.c_str(), &end_ptr);
    if (end_ptr == val.c_str() || !std::isfinite(parsed)) {
        return false;
    }
    while (*end_ptr != '\0' && std::isspace(static_cast<unsigned char>(*end_ptr))) {
        ++end_ptr;
    }
    if (*end_ptr != '\0') return false;
    out = parsed;
    return true;
}

bool parse_u32_safe(const std::string& val, uint32_t& out) {
    if (val.empty() || val[0] == '-') return false;
    char* end_ptr = nullptr;
    unsigned long parsed = std::strtoul(val.c_str(), &end_ptr, 10);
    if (end_ptr == val.c_str()) return false;
    while (*end_ptr != '\0' && std::isspace(static_cast<unsigned char>(*end_ptr))) {
        ++end_ptr;
    }
    if (*end_ptr != '\0') return false;
    out = static_cast<uint32_t>(parsed);
    return true;
}

bool parse_bool_safe(const std::string& val, bool& out) {
    std::string low = to_lower_copy(trim_copy(val));
    if (low == "1" || low == "true" || low == "yes" || low == "on") {
        out = true;
        return true;
    }
    if (low == "0" || low == "false" || low == "no" || low == "off") {
        out = false;
        return true;
    }
    return false;
}

bool parse_weather_safe(const std::string& val, WeatherPreset& out) {
    uint32_t u = 0;
    if (parse_u32_safe(val, u)) {
        const uint32_t max_idx = static_cast<uint32_t>(WeatherPreset::Count) - 1u;
        out = static_cast<WeatherPreset>(clamp_val<uint32_t>(u, 0u, max_idx));
        return true;
    }
    std::string low = to_lower_copy(trim_copy(val));
    if (low == "noon" || low == "tropical" || low == "tropical_noon" || low == "tropical noon") {
        out = WeatherPreset::TropicalNoon;
        return true;
    }
    if (low == "sunset" || low == "golden" || low == "golden_sunset" || low == "golden sunset") {
        out = WeatherPreset::GoldenSunset;
        return true;
    }
    if (low == "storm" || low == "overcast" || low == "overcast_storm" || low == "overcast storm") {
        out = WeatherPreset::OvercastStorm;
        return true;
    }
    if (low == "night" || low == "nvg" || low == "night_nvg" || low == "night_nvg_ops" || low == "night nvg ops") {
        out = WeatherPreset::NightNvgOps;
        return true;
    }
    return false;
}

const char* kit_key_prefix(KitId kit) {
    switch (kit) {
    case KitId::Assault:  return "assault";
    case KitId::Support:  return "support";
    case KitId::AntiTank: return "antitank";
    case KitId::Sniper:   return "sniper";
    case KitId::Medic:    return "medic";
    default:              return "assault";
    }
}

const char* optic_to_ini(OpticAttachment o) {
    switch (o) {
    case OpticAttachment::IronSights:   return "iron";
    case OpticAttachment::EOTech552:    return "eotech";
    case OpticAttachment::Rx01Reflex:   return "reflex";
    case OpticAttachment::Kobra:        return "kobra";
    case OpticAttachment::M145_34x:     return "m145";
    case OpticAttachment::Acog4x:       return "acog";
    case OpticAttachment::RifleScope8x: return "8x";
    case OpticAttachment::PkAs:         return "pkas";
    case OpticAttachment::PkA:          return "pka";
    case OpticAttachment::Pso1:         return "pso1";
    case OpticAttachment::Irnv:         return "irnv";
    case OpticAttachment::Pks07:        return "pks07";
    case OpticAttachment::Ballistic12x: return "12x";
    case OpticAttachment::RifleScope6x: return "6x";
    case OpticAttachment::Ballistic20x: return "20x";
    default:                            return "iron";
    }
}

bool parse_optic_safe(const std::string& val, OpticAttachment& out) {
    uint32_t u = 0;
    if (parse_u32_safe(val, u)) {
        if (u < static_cast<uint32_t>(OpticAttachment::Count)) {
            out = static_cast<OpticAttachment>(u);
            return true;
        }
        return false;
    }
    const std::string low = to_lower_copy(trim_copy(val));
    if (low == "iron" || low == "iron_sights" || low == "ironsights") { out = OpticAttachment::IronSights; return true; }
    if (low == "eotech" || low == "eotech552" || low == "holo")       { out = OpticAttachment::EOTech552; return true; }
    if (low == "reflex" || low == "rx01" || low == "rx01reflex")      { out = OpticAttachment::Rx01Reflex; return true; }
    if (low == "kobra" || low == "kobra_rds")                         { out = OpticAttachment::Kobra; return true; }
    if (low == "m145" || low == "m145_34x" || low == "3.4x")          { out = OpticAttachment::M145_34x; return true; }
    if (low == "acog" || low == "acog4x" || low == "4x")              { out = OpticAttachment::Acog4x; return true; }
    if (low == "8x" || low == "scope8x" || low == "riflescope8x" || low == "8x_scope") { out = OpticAttachment::RifleScope8x; return true; }
    for (uint32_t i = static_cast<uint32_t>(OpticAttachment::RifleScope8x) + 1u; i < static_cast<uint32_t>(OpticAttachment::Count); ++i) {
        if (low == optic_to_ini(static_cast<OpticAttachment>(i))) { out = static_cast<OpticAttachment>(i); return true; }
    }
    return false;
}

const char* barrel_to_ini(BarrelAttachment b) {
    switch (b) {
    case BarrelAttachment::Standard:    return "standard";
    case BarrelAttachment::Suppressor:  return "suppressor";
    case BarrelAttachment::HeavyBarrel: return "heavy_barrel";
    case BarrelAttachment::FlashSuppressor: return "flash_suppressor";
    case BarrelAttachment::LaserSight:  return "laser";
    case BarrelAttachment::TacticalLight: return "light";
    case BarrelAttachment::ExtendedMag: return "extended_mag";
    case BarrelAttachment::Buckshot:    return "buckshot";
    case BarrelAttachment::Flechette:   return "flechette";
    case BarrelAttachment::FragShells:  return "frag";
    case BarrelAttachment::Slug:        return "slug";
    default:                            return "standard";
    }
}

bool parse_barrel_safe(const std::string& val, BarrelAttachment& out) {
    uint32_t u = 0;
    if (parse_u32_safe(val, u)) {
        if (u < static_cast<uint32_t>(BarrelAttachment::Count)) {
            out = static_cast<BarrelAttachment>(u);
            return true;
        }
        return false;
    }
    const std::string low = to_lower_copy(trim_copy(val));
    if (low == "standard" || low == "std" || low == "none")           { out = BarrelAttachment::Standard; return true; }
    if (low == "suppressor" || low == "supp" || low == "silencer")    { out = BarrelAttachment::Suppressor; return true; }
    if (low == "heavy_barrel" || low == "heavybarrel" || low == "hbar") { out = BarrelAttachment::HeavyBarrel; return true; }
    for (uint32_t i = static_cast<uint32_t>(BarrelAttachment::HeavyBarrel) + 1u; i < static_cast<uint32_t>(BarrelAttachment::Count); ++i) {
        if (low == barrel_to_ini(static_cast<BarrelAttachment>(i))) { out = static_cast<BarrelAttachment>(i); return true; }
    }
    return false;
}

const char* underbarrel_to_ini(UnderbarrelAttachment ub) {
    switch (ub) {
    case UnderbarrelAttachment::None:       return "none";
    case UnderbarrelAttachment::Foregrip:   return "foregrip";
    case UnderbarrelAttachment::LaserSight: return "laser";
    case UnderbarrelAttachment::Bipod:      return "bipod";
    case UnderbarrelAttachment::StraightPull:    return "straight_pull";
    case UnderbarrelAttachment::TacticalLight:   return "light";
    case UnderbarrelAttachment::ExtendedMag:     return "extended_mag";
    case UnderbarrelAttachment::FlashSuppressor: return "flash_suppressor";
    case UnderbarrelAttachment::Suppressor:      return "suppressor";
    default:                                return "none";
    }
}

bool parse_underbarrel_safe(const std::string& val, UnderbarrelAttachment& out) {
    uint32_t u = 0;
    if (parse_u32_safe(val, u)) {
        if (u < static_cast<uint32_t>(UnderbarrelAttachment::Count)) {
            out = static_cast<UnderbarrelAttachment>(u);
            return true;
        }
        return false;
    }
    const std::string low = to_lower_copy(trim_copy(val));
    if (low == "none" || low == "standard")                           { out = UnderbarrelAttachment::None; return true; }
    if (low == "foregrip" || low == "grip")                           { out = UnderbarrelAttachment::Foregrip; return true; }
    if (low == "laser" || low == "laser_sight" || low == "lasersight") { out = UnderbarrelAttachment::LaserSight; return true; }
    if (low == "bipod")                                               { out = UnderbarrelAttachment::Bipod; return true; }
    for (uint32_t i = static_cast<uint32_t>(UnderbarrelAttachment::Bipod) + 1u; i < static_cast<uint32_t>(UnderbarrelAttachment::Count); ++i) {
        if (low == underbarrel_to_ini(static_cast<UnderbarrelAttachment>(i))) { out = static_cast<UnderbarrelAttachment>(i); return true; }
    }
    return false;
}

const char* gadget_to_ini(KitGadgetId g) {
    switch (g) {
    case KitGadgetId::None:                return "none";
    case KitGadgetId::M9Sidearm:           return "m9";
    case KitGadgetId::M320GrenadeLauncher: return "m320";
    case KitGadgetId::SmokeGrenade:        return "smoke";
    case KitGadgetId::AmmoBox:             return "ammo_box";
    case KitGadgetId::C4Explosive:         return "c4";
    case KitGadgetId::RepairTorch:         return "repair_torch";
    case KitGadgetId::AtMine:              return "at_mine";
    case KitGadgetId::Claymore:            return "claymore";
    case KitGadgetId::TugsSensor:          return "tugs";
    case KitGadgetId::Defibrillator:       return "defib";
    case KitGadgetId::MedkitBag:           return "medkit";
    case KitGadgetId::AtLauncher:          return "at_launcher";
    case KitGadgetId::Knife:               return "knife";
    case KitGadgetId::Soflam:              return "soflam";
    case KitGadgetId::M320Smoke:           return "m320_smoke";
    case KitGadgetId::M320Buckshot:        return "m320_buckshot";
    case KitGadgetId::M320Lvg:             return "m320_lvg";
    case KitGadgetId::M26Buckshot:         return "m26_buckshot";
    case KitGadgetId::M26Flechette:        return "m26_flechette";
    case KitGadgetId::M26Frag:             return "m26_frag";
    case KitGadgetId::M26Slug:             return "m26_slug";
    case KitGadgetId::AaMissile:           return "aa_missile";
    case KitGadgetId::Javelin:             return "javelin";
    case KitGadgetId::EodBot:              return "eod_bot";
    case KitGadgetId::Mortar:              return "mortar";
    case KitGadgetId::Mav:                 return "mav";
    case KitGadgetId::RadioBeacon:         return "radio_beacon";
    case KitGadgetId::Crossbow:            return "crossbow";
    case KitGadgetId::CrossbowScoped:      return "crossbow_scoped";
    default:                               return "none";
    }
}

bool parse_gadget_safe(const std::string& val, KitGadgetId& out) {
    uint32_t u = 0;
    if (parse_u32_safe(val, u)) {
        if (u < static_cast<uint32_t>(KitGadgetId::Count)) {
            out = static_cast<KitGadgetId>(u);
            return true;
        }
        return false;
    }
    const std::string low = to_lower_copy(trim_copy(val));
    if (low == "m320" || low == "m320_he" || low == "m320grenadelauncher") { out = KitGadgetId::M320GrenadeLauncher; return true; }
    if (low == "smoke" || low == "smoke_grenade" || low == "smokegrenade") { out = KitGadgetId::SmokeGrenade; return true; }
    if (low == "ammo_box" || low == "ammobox" || low == "ammo")            { out = KitGadgetId::AmmoBox; return true; }
    if (low == "c4" || low == "c4_explosive" || low == "c4explosive")      { out = KitGadgetId::C4Explosive; return true; }
    if (low == "repair_torch" || low == "repairtorch" || low == "torch")   { out = KitGadgetId::RepairTorch; return true; }
    if (low == "at_mine" || low == "atmine" || low == "mine")              { out = KitGadgetId::AtMine; return true; }
    if (low == "claymore" || low == "m18_claymore")                        { out = KitGadgetId::Claymore; return true; }
    if (low == "tugs" || low == "t-ugs" || low == "tugs_sensor" || low == "tugssensor") { out = KitGadgetId::TugsSensor; return true; }
    if (low == "defib" || low == "defibrillator")                          { out = KitGadgetId::Defibrillator; return true; }
    if (low == "medkit" || low == "medkit_bag" || low == "medkitbag")      { out = KitGadgetId::MedkitBag; return true; }
    if (low == "m9" || low == "m9_sidearm" || low == "m9sidearm")          { out = KitGadgetId::M9Sidearm; return true; }
    if (low == "at_launcher" || low == "atlauncher" || low == "smaw" ||
        low == "rpg7" || low == "rpg-7" || low == "at_rocket")             { out = KitGadgetId::AtLauncher; return true; }
    if (low == "knife" || low == "combat_knife" || low == "combatknife")   { out = KitGadgetId::Knife; return true; }
    if (low == "soflam")                                                   { out = KitGadgetId::Soflam; return true; }
    if (low == "none")                                                     { out = KitGadgetId::None; return true; }
    for (uint32_t i = static_cast<uint32_t>(KitGadgetId::Soflam) + 1u; i < static_cast<uint32_t>(KitGadgetId::Count); ++i) {
        const char* name = gadget_to_ini(static_cast<KitGadgetId>(i));
        if (low == name && low != "none") { out = static_cast<KitGadgetId>(i); return true; }
    }
    return false;
}

// Loadouts for TC maps. What fits on a gun is only known once the player's TC files have been read, so
// this checks the rest; the attachments are checked again when the player deploys.
void sanitize_tc_loadout_ini(KitId kit, KitLoadoutSelection& sel) {
    const TcSoldierClass cls = KitToTcSoldierClass(kit);
    const PrimaryWeaponId gun = ClampPrimaryWeaponId(static_cast<uint32_t>(sel.primary_weapon_id));
    sel.primary_weapon_id = (TcPrimary(gun).classes & KitClassBit(kit)) != 0u ? static_cast<uint16_t>(gun) : 0u;
    if (!IsTcGadgetValid(cls, 1, sel.gadget1)) sel.gadget1 = TcDefaultGadget(cls, 1);
    if (!IsTcGadgetValid(cls, 2, sel.gadget2)) sel.gadget2 = TcDefaultGadget(cls, 2);
    sel.gadget3 = KitGadgetId::None;
    sel.sidearm = KitGadgetId::M9Sidearm;
    if (sel.sidearm_id >= kTcSidearmCount) sel.sidearm_id = 0u;
    if (sel.specialization >= static_cast<uint8_t>(TcSpecialization::Count) || (sel.specialization & 7u) == 0u) sel.specialization = 0u;
    sel.soldier_camo = ClampSoldierCamo(static_cast<uint8_t>(sel.soldier_camo));
    if (sel.gun_camo > kTcGunCamos) sel.gun_camo = 0u;
    if (sel.bolt >= kCrossbowBolts) sel.bolt = 0u;
    if (sel.knife >= kTcKnives) sel.knife = 0u;
    sel.tc_rules = true;
}

bool parse_sidearm_safe(const std::string& val, uint8_t& out) {
    uint32_t u = 0;
    if (parse_u32_safe(val, u)) {
        if (u >= kTcSidearmCount) return false;
        out = static_cast<uint8_t>(u);
        return true;
    }
    const std::string low = to_lower_copy(trim_copy(val));
    for (const auto& s : kTcSidearms) if (low == s.ini) { out = s.id; return true; }
    return false;
}

// "sprnt" or "squad_sprnt"
std::string specialization_to_ini(uint8_t s) {
    const std::string tag = to_lower_copy(TcSpecInfo(s).tag);
    return TcSpecIsSquad(s) ? "squad_" + tag : tag;
}

bool parse_specialization_safe(const std::string& val, uint8_t& out) {
    const std::string low = to_lower_copy(trim_copy(val));
    for (uint8_t s = 0u; s < static_cast<uint8_t>(TcSpecialization::Count); ++s) {
        if (s != 8u && low == specialization_to_ini(s)) { out = s; return true; }
    }
    return false;
}

void sanitize_kit_loadout_ini(KitId kit, KitLoadoutSelection& sel) {
    const KitLoadoutSelection def = DefaultKitLoadout(kit);
    sel.tc_rules = false;
    if (!IsOpticValidForKit(kit, sel.optic)) {
        sel.optic = def.optic;
    }
    if (!IsBarrelValidForKit(kit, sel.barrel)) {
        sel.barrel = def.barrel;
    }
    if (!IsUnderbarrelValidForKit(kit, sel.underbarrel)) {
        sel.underbarrel = def.underbarrel;
    }
    if (!IsGadgetValidForKit(kit, sel.gadget1) || sel.gadget1 == KitGadgetId::M9Sidearm) {
        sel.gadget1 = def.gadget1;
    }
    if (!IsGadgetValidForKit(kit, sel.gadget2) || sel.gadget2 == KitGadgetId::M9Sidearm) {
        sel.gadget2 = def.gadget2;
    }
    if (sel.gadget1 == sel.gadget2) {
        sel.gadget2 = (sel.gadget1 == def.gadget1) ? def.gadget2 : def.gadget1;
    }
    if (!IsGadgetValidForKit(kit, sel.gadget3) || sel.gadget3 == KitGadgetId::M9Sidearm) {
        sel.gadget3 = def.gadget3;
    }
    if (sel.gadget3 == sel.gadget1 || sel.gadget3 == sel.gadget2) {
        const KitGadgetId candidates[3] = { def.gadget3, def.gadget2, def.gadget1 };
        for (KitGadgetId cand : candidates) {
            if (cand != sel.gadget1 && cand != sel.gadget2 &&
                IsGadgetValidForKit(kit, cand) && cand != KitGadgetId::M9Sidearm) {
                sel.gadget3 = cand;
                break;
            }
        }
    }
    sel.sidearm = KitGadgetId::M9Sidearm;
    sel.soldier_camo = ClampSoldierCamo(static_cast<uint8_t>(sel.soldier_camo));
    const PrimaryWeaponId clamped_pw = ClampPrimaryWeaponId(static_cast<uint32_t>(sel.primary_weapon_id));
    if (clamped_pw > PrimaryWeaponId::P90 ||
        (static_cast<uint8_t>(clamped_pw) >= 21u && !IsPrimaryWeaponValidForKit(kit, clamped_pw))) {
        sel.primary_weapon_id = 0u;
    } else {
        sel.primary_weapon_id = static_cast<uint16_t>(clamped_pw);
    }
}

bool parse_camo_safe(const std::string& val, SoldierCamoId& out) {
    uint32_t u = 0;
    if (parse_u32_safe(val, u)) {
        out = (u < static_cast<uint32_t>(SoldierCamoId::Count))
            ? static_cast<SoldierCamoId>(u)
            : SoldierCamoId::AutoDefault;
        return true;
    }
    const std::string low = to_lower_copy(trim_copy(val));
    if (low == "default" || low == "auto" || low == "autodefault") {
        out = SoldierCamoId::AutoDefault;
        return true;
    }
    const SoldierCamoId parsed = ParseSoldierCamoIni(low);
    out = parsed;
    return true;
}

// TC maps: every gun keeps the attachments it was put away with. A line for each that is not in its
// plain state: m416=acog,foregrip,suppressor and, on a painted gun, the number of its pattern behind that
void save_gun_setups(std::ostream& ofs, const PlayerLoadoutConfig& l) {
    bool heading = false;
    for (uint32_t i = 1u; i < static_cast<uint32_t>(PrimaryWeaponId::Count); ++i) {
        const PrimaryWeaponId gun = static_cast<PrimaryWeaponId>(i);
        const TcGunSetup& g = l.tc_guns[i];
        if (g == TcDefaultGunSetup(gun)) continue;
        if (!heading) ofs << "\n[AttachmentsTC]\n";
        heading = true;
        ofs << PrimaryWeaponIdIniKey(gun) << "=" << optic_to_ini(g.optic) << "," << underbarrel_to_ini(g.slot2) << "," << barrel_to_ini(g.slot3);
        if (g.camo != 0u) ofs << "," << static_cast<int>(g.camo);
        ofs << "\n";
    }
}

bool parse_gun_camo_safe(const std::string& val, uint8_t& out) {
    uint32_t u = 0;
    if (!parse_u32_safe(trim_copy(val), u) || u > kTcGunCamos) return false;
    out = static_cast<uint8_t>(u);
    return true;
}

bool parse_bolt_safe(const std::string& val, uint8_t& out) {
    for (uint8_t k = 0u; k < kCrossbowBolts; ++k) if (trim_copy(val) == kCrossbowBoltIni[k]) { out = k; return true; }
    return false;
}

void load_gun_setup(const std::string& name, const std::string& val, PlayerLoadoutConfig& l) {
    const PrimaryWeaponId gun = ParsePrimaryWeaponIdIni(name);
    const size_t a = val.find(','), b = a == std::string::npos ? a : val.find(',', a + 1u);
    if (gun == PrimaryWeaponId::KitDefault || b == std::string::npos) return;
    const size_t c = val.find(',', b + 1u);
    TcGunSetup& g = l.tc_guns[static_cast<size_t>(gun)];
    OpticAttachment optic = g.optic;
    UnderbarrelAttachment slot2 = g.slot2;
    BarrelAttachment slot3 = g.slot3;
    if (parse_optic_safe(trim_copy(val.substr(0u, a)), optic)) g.optic = optic;
    if (parse_underbarrel_safe(trim_copy(val.substr(a + 1u, b - a - 1u)), slot2)) g.slot2 = slot2;
    if (parse_barrel_safe(trim_copy(val.substr(b + 1u, c == std::string::npos ? c : c - b - 1u)), slot3)) g.slot3 = slot3;
    if (c != std::string::npos) parse_gun_camo_safe(val.substr(c + 1u), g.camo);
}

} // namespace

bool set_loadout_field(KitId kid, bool tc, const std::string& field, const std::string& val, KitLoadoutSelection& sel) {
    const auto gadget = [&](int slot, KitGadgetId& to) {
        KitGadgetId g = to;
        if (!parse_gadget_safe(val, g)) return false;
        const bool ok = tc ? slot != 3 && IsTcGadgetValid(KitToTcSoldierClass(kid), slot, g)
                            : g != KitGadgetId::None && g != KitGadgetId::M9Sidearm && IsGadgetValidForKit(kid, g);
        if (ok) to = g;
        return ok;
    };
    if (field == "optic") {
        OpticAttachment o = sel.optic;
        if (!parse_optic_safe(val, o) || !(tc || IsOpticValidForKit(kid, o))) return false;
        sel.optic = o;
    } else if (field == "barrel") {
        BarrelAttachment b = sel.barrel;
        if (!parse_barrel_safe(val, b) || !(tc || IsBarrelValidForKit(kid, b))) return false;
        sel.barrel = b;
    } else if (field == "underbarrel") {
        UnderbarrelAttachment ub = sel.underbarrel;
        if (!parse_underbarrel_safe(val, ub) || !(tc || IsUnderbarrelValidForKit(kid, ub))) return false;
        sel.underbarrel = ub;
    } else if (field == "gadget1") {
        return gadget(1, sel.gadget1);
    } else if (field == "gadget2") {
        return gadget(2, sel.gadget2);
    } else if (field == "gadget3") {
        return gadget(3, sel.gadget3);
    } else if (field == "sidearm" && tc) {
        return parse_sidearm_safe(val, sel.sidearm_id);
    } else if (field == "specialization" && tc) {
        return parse_specialization_safe(val, sel.specialization);
    } else if (field == "guncamo" && tc) {
        return parse_gun_camo_safe(val, sel.gun_camo);
    } else if (field == "bolt" && tc) {
        return parse_bolt_safe(val, sel.bolt);
    } else if (field == "knife" && tc) {
        for (uint8_t k = 0u; k < kTcKnives; ++k) if (trim_copy(val) == kTcKnifeIni[k]) { sel.knife = k; return true; }
        return false;
    } else if (field == "camo") {
        SoldierCamoId c = sel.soldier_camo;
        if (!parse_camo_safe(val, c)) return false;
        sel.soldier_camo = ClampSoldierCamo(static_cast<uint8_t>(c));
    } else if (field == "primary" || field == "primary_weapon_id") {
        uint32_t u = 0;
        const bool number = parse_u32_safe(val, u);
        const PrimaryWeaponId gun = number ? ClampPrimaryWeaponId(u) : ParsePrimaryWeaponIdIni(trim_copy(val));
        sel.primary_weapon_id = static_cast<uint16_t>(gun);
        return gun != PrimaryWeaponId::KitDefault || number || to_lower_copy(trim_copy(val)) == PrimaryWeaponIdIniKey(gun);
    } else {
        return false;
    }
    return true;
}

bool ReadTextFile(const std::filesystem::path& path, std::string& text) {
    text.clear();
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) return !ec;
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    text.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return !in.bad();
}

bool ReplaceTextFile(const std::filesystem::path& path, const std::string& text) {
    std::error_code ec;
    if (path.has_parent_path()) std::filesystem::create_directories(path.parent_path(), ec);
    std::filesystem::path beside = path;
    beside += ".tmp";
    {
        std::ofstream out(beside, std::ios::binary | std::ios::trunc);
        out << text;
        out.close();
        if (!out) return false;
    }
    std::filesystem::rename(beside, path, ec);
    return !ec;
}

bool save_config_ini(
    const std::string& path,
    const OptionsState& opts,
    const MatchConfig& match,
    const PlayerLoadoutConfig* loadouts,
    const PathsConfig* paths)
{
    if (path.empty()) return false;

    std::ofstream ofs(path, std::ios::out | std::ios::trunc);
    if (!ofs.is_open()) return false;

    char num_buf[64];

    ofs << "# " TURNCOAT_PRODUCT_NAME " Configuration (auto-saved)\n\n";
    ofs << "[Options]\n";

    std::snprintf(num_buf, sizeof(num_buf), "%.6f", clamp_val(opts.mouse_sens, 0.0002f, 0.02f));
    ofs << "mouse_sens=" << num_buf << "\n";

    std::snprintf(num_buf, sizeof(num_buf), "%.4f", clamp_val(opts.master_volume, 0.0f, 1.0f));
    ofs << "master_volume=" << num_buf << "\n";

    std::snprintf(num_buf, sizeof(num_buf), "%.4f", clamp_val(opts.music_volume, 0.0f, 1.0f));
    ofs << "music_volume=" << num_buf << "\n";
    std::snprintf(num_buf, sizeof(num_buf), "%.4f", clamp_val(opts.dialog_volume, 0.0f, 1.0f));
    ofs << "dialog_volume=" << num_buf << "\n";
    ofs << "speakers=" << static_cast<int>(std::min<uint8_t>(opts.speakers, 4u)) << "\n";
    ofs << "enhanced_stereo=" << (opts.enhanced_stereo ? 1 : 0) << "\n";
    ofs << "elevator_music=" << (opts.elevator_music ? 1 : 0) << "\n";

    std::snprintf(num_buf, sizeof(num_buf), "%.1f", clamp_val(opts.view_distance, 500.0f, 5000.0f));
    ofs << "view_distance=" << num_buf << "\n";

    ofs << "fullscreen=" << (opts.fullscreen ? 1 : 0) << "\n";
    ofs << "shadows_enabled=" << (opts.shadows_enabled ? 1 : 0) << "\n";
    ofs << "joystick_enabled=" << (opts.joystick_enabled ? 1 : 0) << "\n";

    std::snprintf(num_buf, sizeof(num_buf), "%.4f", clamp_val(opts.ffb_strength, 0.0f, 1.0f));
    ofs << "ffb_strength=" << num_buf << "\n";

    std::snprintf(num_buf, sizeof(num_buf), "%.4f", clamp_val(opts.joy_deadzone, 0.0f, 0.25f));
    ofs << "joy_deadzone=" << num_buf << "\n";

    ofs << "joy_invert_pitch=" << (opts.joy_invert_pitch ? 1 : 0) << "\n";

    std::snprintf(num_buf, sizeof(num_buf), "%.4f", ClampUserUiScale(opts.ui_scale));
    ofs << "ui_scale=" << num_buf << "\n";
    ofs << "show_fps=" << (opts.show_fps ? 1 : 0) << "\n";
    ofs << "earn_unlocks=" << (opts.earn_unlocks ? 1 : 0) << "\n";
    ofs << "match_waits=" << (opts.match_waits ? 1 : 0) << "\n";
    ofs << "holiday_spirit=" << static_cast<uint32_t>(std::min<uint8_t>(opts.holiday_spirit, 2u)) << "\n";
    ofs << "quick_respawn=" << (opts.rules.quick_respawn ? 1 : 0) << "\n";
    ofs << "overrule_bots=" << (opts.rules.overrule_bots ? 1 : 0) << "\n";
    ofs << "knife_check_one_in=" << opts.rules.knife_check_one_in << "\n";
    ofs << "power_cuts=" << opts.rules.power_cuts << "\n";
    ofs << "bots_iq=" << opts.rules.bots_iq << "\n";
    ofs << PlayerOptionsToIni(opts);
    ofs << "player_name=" << TcPlayerName(opts.player_name) << "\n";
    ofs << "clan_tag=" << TcClanTag(opts.clan_tag) << "\n";
    ofs << "ai_code=" << AiCode(opts.ai.code) << "\n";
    ofs << "ai_key_file=" << sanitize_ini_value(opts.ai.key_file) << "\n";
    ofs << "ai_own_model=" << sanitize_ini_value(opts.ai.own_model) << "\n";
    ofs << "ai_own_url=" << sanitize_ini_value(opts.ai.own_url) << "\n";
    ofs << "ai_own_start=" << sanitize_ini_value(opts.ai.own_start) << "\n";
    ofs << "\n";
    if (const std::string keys = input::KeysToIni(opts.keys); !keys.empty()) ofs << "[Keys]\n" << keys << "\n";

    ofs << "[Match]\n";
    ofs << "mod_name=" << sanitize_ini_value(match.mod_name) << "\n";
    ofs << "map_name=" << sanitize_ini_value(match.map_name) << "\n";
    ofs << "mode=" << GameModeKey(match.mode) << "\n";
    ofs << "bot_count=" << clamp_val<uint32_t>(match.bot_count, 0u, kMaxSoldiers) << "\n";
    ofs << "team1_ratio_pct=" << clamp_val<uint32_t>(match.team1_ratio_pct, 5u, 95u) << "\n";
    ofs << "server_name=" << sanitize_ini_value(match.server_name) << "\n";
    ofs << "port=" << (match.port == 0 ? 17567u : static_cast<uint32_t>(match.port)) << "\n";
    const uint32_t weather_idx = clamp_val<uint32_t>(
        static_cast<uint32_t>(match.weather),
        0u,
        static_cast<uint32_t>(WeatherPreset::Count) - 1u);
    ofs << "weather=" << weather_idx << "\n";
    if (match.tc_rules) ofs << "tc_rules=1\n"; // on the maps of TC2 and AIX2

    // The preset stands for all it sets; only CUSTOM has to say each of them
    const TcPreset preset = PresetOf(match.tc_server);
    ofs << "\n[TCServer]\n";
    ofs << "preset=" << PresetKey(preset) << "\n";
    for (size_t i = 0; i < kTcRules; ++i) {
        if (preset == TcPreset::Custom || !kTcRuleInfo[i].counts) ofs << kTcRuleInfo[i].var << "=" << match.tc_server.v[i] << "\n";
    }

    if (loadouts) {
        ofs << "\n[Loadouts]\n";
        for (uint8_t k = 0; k < static_cast<uint8_t>(KitId::Count); ++k) {
            const KitId kid = static_cast<KitId>(k);
            KitLoadoutSelection sel = loadouts->kits[k];
            sanitize_kit_loadout_ini(kid, sel);
            const char* pfx = kit_key_prefix(kid);
            ofs << pfx << "_optic=" << optic_to_ini(sel.optic) << "\n";
            ofs << pfx << "_barrel=" << barrel_to_ini(sel.barrel) << "\n";
            ofs << pfx << "_underbarrel=" << underbarrel_to_ini(sel.underbarrel) << "\n";
            ofs << pfx << "_gadget1=" << gadget_to_ini(sel.gadget1) << "\n";
            ofs << pfx << "_gadget2=" << gadget_to_ini(sel.gadget2) << "\n";
            ofs << pfx << "_gadget3=" << gadget_to_ini(sel.gadget3) << "\n";
            ofs << pfx << "_camo=" << SoldierCamoIniKey(sel.soldier_camo) << "\n";
            ofs << pfx << "_primary=" << PrimaryWeaponIdIniKey(ClampPrimaryWeaponId(static_cast<uint32_t>(sel.primary_weapon_id))) << "\n";
        }
        ofs << "\n[LoadoutsTC]\n";
        for (uint8_t k = 0; k < static_cast<uint8_t>(KitId::Count); ++k) {
            const KitId kid = static_cast<KitId>(k);
            KitLoadoutSelection sel = loadouts->tc_kits[k];
            sanitize_tc_loadout_ini(kid, sel);
            const char* pfx = kit_key_prefix(kid);
            ofs << pfx << "_primary=" << PrimaryWeaponIdIniKey(static_cast<PrimaryWeaponId>(sel.primary_weapon_id)) << "\n";
            ofs << pfx << "_optic=" << optic_to_ini(sel.optic) << "\n";
            ofs << pfx << "_barrel=" << barrel_to_ini(sel.barrel) << "\n";
            ofs << pfx << "_underbarrel=" << underbarrel_to_ini(sel.underbarrel) << "\n";
            ofs << pfx << "_sidearm=" << kTcSidearms[sel.sidearm_id].ini << "\n";
            ofs << pfx << "_gadget1=" << gadget_to_ini(sel.gadget1) << "\n";
            ofs << pfx << "_gadget2=" << gadget_to_ini(sel.gadget2) << "\n";
            ofs << pfx << "_specialization=" << specialization_to_ini(sel.specialization) << "\n";
            ofs << pfx << "_camo=" << SoldierCamoIniKey(sel.soldier_camo) << "\n";
            if (sel.gun_camo != 0u) ofs << pfx << "_guncamo=" << static_cast<int>(sel.gun_camo) << "\n";
            if (sel.bolt != 0u) ofs << pfx << "_bolt=" << kCrossbowBoltIni[sel.bolt] << "\n";
            if (sel.knife != 0u) ofs << pfx << "_knife=" << kTcKnifeIni[sel.knife] << "\n";
        }
        save_gun_setups(ofs, *loadouts);
    }

    if (paths) {
        ofs << "\n[Paths]\n";
        ofs << "# Folders of YOUR OWN installed games; both are required. Leave empty to have them looked for.\n";
        ofs << "# tc2_root = Turncoat folder (contains mods\\tc2); tc_root = Turncoat folder (contains Data\\cas.cat)\n";
        ofs << "tc2_root=" << sanitize_ini_value(paths->tc2_root) << "\n";
        ofs << "tc_root=" << sanitize_ini_value(paths->tc_root) << "\n";
    }

    ofs.flush();
    return ofs.good();
}

bool load_config_ini(
    const std::string& path,
    OptionsState& opts,
    MatchConfig& match,
    PlayerLoadoutConfig* loadouts,
    PathsConfig* paths)
{
    if (path.empty()) return false;

    std::ifstream ifs(path, std::ios::in);
    if (!ifs.is_open()) return false;

    std::string section;
    std::string raw_line;
    bool tc_section_seen = false;
    while (std::getline(ifs, raw_line)) {
        // Strip UTF-8 BOM on first line if present
        if (raw_line.size() >= 3 &&
            static_cast<unsigned char>(raw_line[0]) == 0xEF &&
            static_cast<unsigned char>(raw_line[1]) == 0xBB &&
            static_cast<unsigned char>(raw_line[2]) == 0xBF) {
            raw_line.erase(0, 3);
        }

        std::string line = trim_copy(raw_line);
        if (line.empty() || line[0] == '#' || line[0] == ';') {
            continue;
        }

        if (line.front() == '[' && line.back() == ']' && line.size() >= 2) {
            section = to_lower_copy(trim_copy(line.substr(1, line.size() - 2)));
            continue;
        }

        size_t eq = line.find('=');
        if (eq == std::string::npos) {
            continue;
        }

        std::string key = to_lower_copy(trim_copy(line.substr(0, eq)));
        std::string val = trim_copy(line.substr(eq + 1));
        if (key.empty()) continue;

        // The lines for AI players that tools/ai_players/README.md tells people to write land at the end of the file, below another section
        if (section == "options" || key.starts_with("ai_")) {
            if (PlayerOptionFromIni(opts, key, val)) continue;
            if (key == "mouse_sens") {
                float v = opts.mouse_sens;
                if (parse_float_safe(val, v)) {
                    opts.mouse_sens = clamp_val(v, 0.0002f, 0.02f);
                }
            } else if (key == "master_volume") {
                float v = opts.master_volume;
                if (parse_float_safe(val, v)) {
                    opts.master_volume = clamp_val(v, 0.0f, 1.0f);
                }
            } else if (key == "music_volume" || key == "dialog_volume") {
                float& to = key == "music_volume" ? opts.music_volume : opts.dialog_volume;
                float v = to;
                if (parse_float_safe(val, v)) to = clamp_val(v, 0.0f, 1.0f);
            } else if (key == "speakers") {
                float v = static_cast<float>(opts.speakers);
                if (parse_float_safe(val, v)) opts.speakers = static_cast<uint8_t>(clamp_val(v, 0.0f, 4.0f));
            } else if (key == "elevator_music") {
                bool b = opts.elevator_music;
                if (parse_bool_safe(val, b)) opts.elevator_music = b;
            } else if (key == "enhanced_stereo") {
                bool b = opts.enhanced_stereo;
                if (parse_bool_safe(val, b)) opts.enhanced_stereo = b;
            } else if (key == "view_distance") {
                float v = opts.view_distance;
                if (parse_float_safe(val, v)) {
                    opts.view_distance = clamp_val(v, 500.0f, 5000.0f);
                }
            } else if (key == "fullscreen") {
                bool b = opts.fullscreen;
                if (parse_bool_safe(val, b)) {
                    opts.fullscreen = b;
                }
            } else if (key == "shadows_enabled") {
                bool b = opts.shadows_enabled;
                if (parse_bool_safe(val, b)) {
                    opts.shadows_enabled = b;
                }
            } else if (key == "joystick_enabled") {
                bool b = opts.joystick_enabled;
                if (parse_bool_safe(val, b)) {
                    opts.joystick_enabled = b;
                }
            } else if (key == "ffb_strength") {
                float v = opts.ffb_strength;
                if (parse_float_safe(val, v)) {
                    opts.ffb_strength = clamp_val(v, 0.0f, 1.0f);
                }
            } else if (key == "joy_deadzone") {
                float v = opts.joy_deadzone;
                if (parse_float_safe(val, v)) {
                    opts.joy_deadzone = clamp_val(v, 0.0f, 0.25f);
                }
            } else if (key == "joy_invert_pitch") {
                bool b = opts.joy_invert_pitch;
                if (parse_bool_safe(val, b)) {
                    opts.joy_invert_pitch = b;
                }
            } else if (key == "show_fps") {
                bool b = opts.show_fps;
                if (parse_bool_safe(val, b)) opts.show_fps = b;
            } else if (key == "earn_unlocks") {
                bool b = opts.earn_unlocks;
                if (parse_bool_safe(val, b)) opts.earn_unlocks = b;
            } else if (key == "match_waits") {
                bool b = opts.match_waits;
                if (parse_bool_safe(val, b)) opts.match_waits = b;
            } else if (key == "holiday_spirit") {
                uint32_t n = opts.holiday_spirit;
                if (parse_u32_safe(val, n) && n <= 2u) opts.holiday_spirit = static_cast<uint8_t>(n);
            } else if (key == "quick_respawn") {
                bool b = opts.rules.quick_respawn;
                if (parse_bool_safe(val, b)) opts.rules.quick_respawn = b;
            } else if (key == "overrule_bots") {
                bool b = opts.rules.overrule_bots;
                if (parse_bool_safe(val, b)) opts.rules.overrule_bots = b;
            } else if (key == "knife_check_one_in") {
                uint32_t n = opts.rules.knife_check_one_in;
                if (parse_u32_safe(val, n)) opts.rules.knife_check_one_in = static_cast<uint16_t>(std::min(n, 10000u));
            } else if (key == "power_cuts") {
                uint32_t n = opts.rules.power_cuts;
                if (parse_u32_safe(val, n)) opts.rules.power_cuts = static_cast<uint16_t>(std::min(n, 10000u));
            } else if (key == "bots_iq") {
                uint32_t n = opts.rules.bots_iq;
                if (parse_u32_safe(val, n)) opts.rules.bots_iq = static_cast<uint16_t>(std::clamp(n, 55u, 145u));
            } else if (key == "player_name" && !val.empty()) {
                opts.player_name = TcPlayerName(val);
            } else if (key == "clan_tag") {
                opts.clan_tag = TcClanTag(val);
            } else if (key == "ai_code") {
                opts.ai.code = AiCode(val);
            } else if (key == "ai_key_file") {
                opts.ai.key_file = sanitize_ini_value(val);
            } else if (key == "ai_own_model") {
                opts.ai.own_model = sanitize_ini_value(val);
            } else if (key == "ai_own_url" && !val.empty()) {
                opts.ai.own_url = sanitize_ini_value(val);
            } else if (key == "ai_own_start") {
                opts.ai.own_start = sanitize_ini_value(val);
            } else if (key == "ui_scale") {
                const std::string low = to_lower_copy(trim_copy(val));
                if (low == "auto") {
                    opts.ui_scale = 1.0f;
                } else {
                    float v = opts.ui_scale;
                    if (parse_float_safe(val, v)) {
                        opts.ui_scale = ClampUserUiScale(v);
                    }
                }
            }
        } else if (section == "match") {
            if (key == "mod_name" && !val.empty()) {
                match.mod_name = sanitize_ini_value(val);
            } else if (key == "map_name" && !val.empty()) {
                match.map_name = sanitize_ini_value(val);
            } else if (key == "mode") {
                GameMode m = match.mode;
                if (GameModeFromText(val, m)) {
                    match.mode = m;
                }
            } else if (key == "bot_count") {
                uint32_t u = match.bot_count;
                if (parse_u32_safe(val, u)) {
                    match.bot_count = clamp_val<uint32_t>(u, 0u, kMaxSoldiers);
                }
            } else if (key == "team1_ratio_pct") {
                uint32_t u = match.team1_ratio_pct;
                if (parse_u32_safe(val, u)) {
                    match.team1_ratio_pct = clamp_val<uint32_t>(u, 5u, 95u);
                }
            } else if (key == "server_name" && !val.empty()) {
                match.server_name = sanitize_ini_value(val);
                if (constexpr std::string_view former = TURNCOAT_FORMER_NAME; match.server_name.starts_with(former))
                    match.server_name.replace(0u, former.size(), TURNCOAT_PRODUCT_NAME);
            } else if (key == "port") {
                uint32_t u = match.port;
                if (parse_u32_safe(val, u) && u >= 1u && u <= 65535u) {
                    match.port = static_cast<uint16_t>(u);
                }
            } else if (key == "weather") {
                WeatherPreset w = match.weather;
                if (parse_weather_safe(val, w)) {
                    match.weather = w;
                }
            } else if (key == "tc_rules") {
                match.tc_rules = val == "1";
            }
        } else if (section == "tcserver") {
            TcPreset preset{};
            if (key != "preset") SetTcRule(match.tc_server, key, val);
            else if (PresetFromText(val, preset)) match.tc_server.Take(preset);
        } else if (section == "keys") {
            input::KeyFromIni(opts.keys, key, val);
        } else if (section == "paths" && paths) {
            // Accept values wrapped in quotes (common when pasting Windows paths)
            std::string p = sanitize_ini_value(val);
            if (p.size() >= 2 && p.front() == '"' && p.back() == '"') {
                p = trim_copy(p.substr(1, p.size() - 2));
            }
            if (key == "tc2_root") {
                paths->tc2_root = p;
            } else if (key == "tc_root") {
                paths->tc_root = p;
            }
        } else if (section == "attachmentstc" && loadouts) {
            load_gun_setup(key, val, *loadouts);
        } else if ((section == "loadouts" || section == "loadoutstc") && loadouts) {
            const bool tc = section == "loadoutstc";
            tc_section_seen = tc_section_seen || tc;
            const size_t sep = key.find('_');
            if (sep != std::string::npos && sep > 0 && sep + 1 < key.size()) {
                const std::string kit_tok = key.substr(0, sep);
                const std::string field_tok = key.substr(sep + 1);
                int kit_idx = -1;
                if (kit_tok == "assault") kit_idx = static_cast<int>(KitId::Assault);
                else if (kit_tok == "support") kit_idx = static_cast<int>(KitId::Support);
                else if (kit_tok == "antitank" || kit_tok == "engineer") kit_idx = static_cast<int>(KitId::AntiTank);
                else if (kit_tok == "sniper" || kit_tok == "recon") kit_idx = static_cast<int>(KitId::Sniper);
                else if (kit_tok == "medic") kit_idx = static_cast<int>(KitId::Medic);

                if (kit_idx >= 0) {
                    const KitId kid = static_cast<KitId>(kit_idx);
                    KitLoadoutSelection& sel = tc ? loadouts->tc_kits[kit_idx] : loadouts->kits[kit_idx];
                    set_loadout_field(kid, tc, field_tok, val, sel);
                }
            }
        }
    }

    if (loadouts) {
        for (uint8_t k = 0; k < static_cast<uint8_t>(KitId::Count); ++k) {
            const KitId kid = static_cast<KitId>(k);
            sanitize_kit_loadout_ini(kid, loadouts->kits[k]);
            if (!tc_section_seen) { // written before TC maps had their own section: take over what still fits
                KitLoadoutSelection& sel = loadouts->tc_kits[k];
                const KitLoadoutSelection& old = loadouts->kits[k];
                sel.primary_weapon_id = old.primary_weapon_id;
                if (old.primary_weapon_id != 0u || old.optic != DefaultKitLoadout(kid).optic) sel.optic = old.optic;
                if (old.underbarrel != UnderbarrelAttachment::None) sel.underbarrel = old.underbarrel;
                sel.barrel = old.barrel;
                sel.soldier_camo = old.soldier_camo;
            }
            sanitize_tc_loadout_ini(kid, loadouts->tc_kits[k]);
        }
    }

    return true;
}

} // namespace turncoat

#include "audio_engine.h"
#include "ogg_decoder.h"
#include "tc_audio_output.h"
#include "tc_menu_sounds.h"
#include "tc_metro_audio.h"
#include "tc_sound_demo.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#include <xaudio2.h>
#include <xaudio2fx.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <future>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <utility>
#include <vector>

#ifdef _MSC_VER
#pragma comment(lib, "xaudio2.lib")
#pragma comment(lib, "ole32.lib")
#endif

namespace turncoat::audio {

namespace {
// Strict leaf lock: never acquire any other mutex, invoke callbacks, or call AudioEngine/XAudio2 methods inside with_telemetry().
class TelemetryStore {
public:
    AcousticDebugTelemetry snapshot() {
        std::lock_guard<std::mutex> lock(mtx_);
        return data_;
    }

    void reset() {
        std::lock_guard<std::mutex> lock(mtx_);
        data_ = AcousticDebugTelemetry{};
    }

    template <typename Fn>
    auto with_lock(Fn&& fn) -> decltype(fn(std::declval<AcousticDebugTelemetry&>())) {
        std::lock_guard<std::mutex> lock(mtx_);
        return fn(data_);
    }

private:
    std::mutex mtx_;
    AcousticDebugTelemetry data_{};
};

TelemetryStore& telemetry_store() {
    static TelemetryStore store;
    return store;
}

template <typename Fn>
auto with_telemetry(Fn&& fn) -> decltype(telemetry_store().with_lock(std::forward<Fn>(fn))) {
    return telemetry_store().with_lock(std::forward<Fn>(fn));
}

inline float sanitize_float(float v, float fallback) {
    return std::isfinite(v) ? v : fallback;
}

inline float sanitize_clamp(float v, float lo, float hi, float fallback) {
    if (!std::isfinite(v)) return fallback;
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

inline bool is_vec3_finite(const Vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

inline Vec3 sanitize_vec3(const Vec3& v, const Vec3& fallback = { 0.0f, 0.0f, 0.0f }) {
    return is_vec3_finite(v) ? v : fallback;
}

inline Vec3 sanitize_dir(const Vec3& v, const Vec3& fallback) {
    if (!is_vec3_finite(v)) return fallback;
    const Vec3 n = normalize(v, fallback);
    return is_vec3_finite(n) ? n : fallback;
}

bool icontains(const std::string& hay, const char* needle) {
    if (!needle || !*needle) return false;
    const size_t nlen = std::strlen(needle);
    if (hay.size() < nlen) return false;
    for (size_t i = 0; i + nlen <= hay.size(); ++i) {
        bool match = true;
        for (size_t j = 0; j < nlen; ++j) {
            const char a = static_cast<char>(std::toupper(static_cast<unsigned char>(hay[i + j])));
            const char b = static_cast<char>(std::toupper(static_cast<unsigned char>(needle[j])));
            if (a != b) {
                match = false;
                break;
            }
        }
        if (match) return true;
    }
    return false;
}
} // namespace

AcousticDebugTelemetry GetAcousticDebugTelemetry() {
    return telemetry_store().snapshot();
}

void ResetAcousticDebugTelemetry() {
    telemetry_store().reset();
}

const char* GetGroundVehicleEngineClipKey(VehicleKind kind, uint8_t team, const std::string& veh_name) {
    if (kind == VehicleKind::Boat || icontains(veh_name, "RHIB") || icontains(veh_name, "BOAT")) {
        return "rhib_engine";
    }
    if (icontains(veh_name, "LAV") || icontains(veh_name, "LINEBACKER") || icontains(veh_name, "BRADLEY")) {
        return "lav_engine";
    }
    if (icontains(veh_name, "BMP")) {
        return "bmp2_engine";
    }
    if (icontains(veh_name, "T-90") || icontains(veh_name, "T90") || icontains(veh_name, "TUNGUSKA")) {
        return "t90_engine";
    }
    if (icontains(veh_name, "M1A2") || icontains(veh_name, "ABRAMS")) {
        return "m1a2_engine";
    }
    if (icontains(veh_name, "DPV") || icontains(veh_name, "FAAV") ||
        icontains(veh_name, "GROWLER") || icontains(veh_name, "BUGGY")) {
        return "dpv_engine";
    }
    if (icontains(veh_name, "BTR")) {
        return "bmp2_engine";
    }
    if (icontains(veh_name, "HUMVEE") || icontains(veh_name, "HMMWV") || icontains(veh_name, "VODNIK")) {
        return "hmmwv_engine";
    }
    if (kind == VehicleKind::Tank) {
        return (team == 2u) ? "t90_engine" : "m1a2_engine";
    }
    if (kind == VehicleKind::MobileAA) {
        return (team == 2u) ? "bmp2_engine" : "lav_engine";
    }
    if (kind == VehicleKind::Jeep || kind == VehicleKind::Interceptor || kind == VehicleKind::ATeamVan) {
        return "hmmwv_engine";
    }
    return "hmmwv_engine";
}

VehicleAudioKeys GetVehicleAudioKeys(VehicleKind kind, int32_t team, const std::string& veh_name) {
    VehicleAudioKeys out{};
    const uint8_t t = (team == 2) ? 2u : 1u;
    if (kind == VehicleKind::StealthHeli) {
        out.rotor = "stealth_heli_rotor";
        return out;
    }
    if (kind == VehicleKind::Heli) {
        const bool is_ru = (t == 2u) || icontains(veh_name, "MI-28") || icontains(veh_name, "MI28") ||
                           icontains(veh_name, "MI-24") || icontains(veh_name, "HIND") || icontains(veh_name, "HAVOC");
        if (is_ru) {
            out.rotor = "mi28_rotor";
            out.engine = "mi28_engine";
            out.cockpit = "mi28_cockpit";
        } else {
            out.rotor = "ah1z_rotor";
            out.engine = "ah1z_engine";
            out.cockpit = "ah1z_cockpit";
        }
        return out;
    }
    if (kind == VehicleKind::BlackHawk) {
        out.rotor = "uh1y_rotor";
        out.engine = (t == 2u) ? "mi28_engine" : "ah1z_engine";
        return out;
    }
    if (kind == VehicleKind::Jet || kind == VehicleKind::A10Warthog) {
        out.engine = "jet_ext_exhaust";
        out.interior = "jet_int_afterburner";
        out.cockpit = "jet_int_cockpit";
        return out;
    }
    out.engine = GetGroundVehicleEngineClipKey(kind, t, veh_name);
    if (std::strcmp(out.engine, "m1a2_engine") == 0) {
        out.interior = "m1a2_interior";
    } else if (std::strcmp(out.engine, "t90_engine") == 0) {
        out.interior = "t90_interior";
    }
    return out;
}

namespace {

struct WeaponAudioKeySpec {
    const char* id;
    const char* display_name;
    const char* fire;
    const char* fire_alt;
    const char* suppressed;
    const char* suppressed_alt;
    const char* heavy;
    const char* distant;
    const char* distant_alt;
    const char* reload_short;
    const char* reload_short_alt;
    const char* reload_long;
    const char* reload_long_alt;
    const char* reload_bolt;
    const char* reload_bolt_alt;
    const char* equip;
    const char* equip_alt;
    const char* legacy_reload;
    const char* fallback_fire;
    const char* fallback_suppressed;
    const char* fallback_distant;
    bool has_suppressor;
    bool has_bolt;
};

#define WEP_SPEC_RIFLE(id_, disp_, leg_rel_) \
    { id_, disp_, \
      "wep_" id_ "_fire", "", \
      "wep_" id_ "_suppressed", "", \
      "wep_" id_ "_heavy", \
      "wep_" id_ "_distant", "", \
      "reload_" id_ "_short", "", \
      "reload_" id_ "_long", "", \
      "", "", \
      "equip_" id_, "", \
      leg_rel_, "rifle", "rifle_suppressed", "wep_distant_oneshot", true, false }

#define WEP_SPEC_RIFLE_ALT(id_, alt_, disp_, leg_rel_) \
    { id_, disp_, \
      "wep_" id_ "_fire", "wep_" alt_ "_fire", \
      "wep_" id_ "_suppressed", "wep_" alt_ "_suppressed", \
      "wep_" id_ "_heavy", \
      "wep_" id_ "_distant", "wep_" alt_ "_distant", \
      "reload_" id_ "_short", "reload_" alt_ "_short", \
      "reload_" id_ "_long", "reload_" alt_ "_long", \
      "", "", \
      "equip_" id_, "equip_" alt_, \
      leg_rel_, "rifle", "rifle_suppressed", "wep_distant_oneshot", true, false }

#define WEP_SPEC_LMG(id_, disp_, leg_rel_) \
    { id_, disp_, \
      "wep_" id_ "_fire", "", \
      "wep_" id_ "_suppressed", "", \
      "wep_" id_ "_heavy", \
      "wep_" id_ "_distant", "", \
      "reload_" id_ "_short", "", \
      "reload_" id_ "_long", "", \
      "", "", \
      "equip_" id_, "", \
      leg_rel_, "mg", "rifle_suppressed", "wep_distant_lmg", true, false }

#define WEP_SPEC_LMG_ALT(id_, alt_, disp_, leg_rel_) \
    { id_, disp_, \
      "wep_" id_ "_fire", "wep_" alt_ "_fire", \
      "wep_" id_ "_suppressed", "wep_" alt_ "_suppressed", \
      "wep_" id_ "_heavy", \
      "wep_" id_ "_distant", "wep_" alt_ "_distant", \
      "reload_" id_ "_short", "reload_" alt_ "_short", \
      "reload_" id_ "_long", "reload_" alt_ "_long", \
      "", "", \
      "equip_" id_, "equip_" alt_, \
      leg_rel_, "mg", "rifle_suppressed", "wep_distant_lmg", true, false }

#define WEP_SPEC_SNIPER(id_, disp_, leg_rel_, leg_bolt_) \
    { id_, disp_, \
      "wep_" id_ "_fire", "", \
      "wep_" id_ "_suppressed", "", \
      "wep_" id_ "_heavy", \
      "wep_" id_ "_distant", "", \
      "reload_" id_ "_short", "", \
      "reload_" id_ "_long", "", \
      "reload_" id_ "_bolt", leg_bolt_, \
      "equip_" id_, "", \
      leg_rel_, "sniper", "sniper_suppressed", "wep_distant_oneshot", true, true }

#define WEP_SPEC_DMR(id_, alt_, disp_, leg_rel_) \
    { id_, disp_, \
      "wep_" id_ "_fire", "wep_" alt_ "_fire", \
      "wep_" id_ "_suppressed", "wep_" alt_ "_suppressed", \
      "wep_" id_ "_heavy", \
      "wep_" id_ "_distant", "wep_" alt_ "_distant", \
      "reload_" id_ "_short", "reload_" alt_ "_short", \
      "reload_" id_ "_long", "reload_" alt_ "_long", \
      "", "", \
      "equip_" id_, "equip_" alt_, \
      leg_rel_, "sniper", "sniper_suppressed", "wep_distant_oneshot", true, false }

#define WEP_SPEC_SHOTGUN(id_, disp_, leg_rel_, has_bolt_) \
    { id_, disp_, \
      "wep_" id_ "_fire", "", \
      "wep_" id_ "_suppressed", "", \
      "wep_" id_ "_heavy", \
      "wep_" id_ "_distant", "", \
      "reload_" id_ "_short", "", \
      "reload_" id_ "_long", "", \
      has_bolt_ ? "reload_" id_ "_bolt" : "", "", \
      "equip_" id_, "", \
      leg_rel_, "rifle", "rifle_suppressed", "wep_distant_oneshot", true, has_bolt_ }

// Indices 0..36:
//  0..9   Core (M4A1, AK-74M, M416, M249, PKP, M40A5, SV-98, M9, SMAW, RPG-7)
//  10..15 Engineer Carbines/PDWs (G36C, AKS-74u, SG553, A-91, MP7, P90)
//  16     Knife
//  17..26 B2K xp1_* (FAMAS..L96)
//  27..36 CQ  xp2_* (ACW-R..SPAS-12)
static constexpr WeaponAudioKeySpec kWeaponAudioSpecs[] = {
    // 0..9: Core Weapons
    WEP_SPEC_RIFLE_ALT("m4a1", "m4", "M4A1 (US Assault)", "reload_m4"),
    WEP_SPEC_RIFLE_ALT("ak74m", "ak74", "AK-74M (RU Assault/Medic)", "reload_ak74"),
    WEP_SPEC_RIFLE("m416", "M416 (US Medic)", "reload_m416"),
    WEP_SPEC_LMG("m249", "M249 SAW (US Support)", "reload_m249"),
    WEP_SPEC_LMG_ALT("pecheneg", "pkp", "PKP Pecheneg (RU Support)", "reload_pkp"),
    WEP_SPEC_SNIPER("m40a5", "M40A5 (US Recon)", "reload_m40a5", ""),
    WEP_SPEC_SNIPER("sv98", "SV-98 (RU Recon)", "reload_sv98", ""),
    { "m9", "M9 Pistol (Sidearm)",
      "wep_m9_fire", "pistol_m9",
      "wep_m9_suppressed", "rifle_suppressed",
      "",
      "wep_m9_distant", "wep_distant_oneshot",
      "reload_m9_short", "reload_m9",
      "reload_m9_long", "reload_m9",
      "", "",
      "equip_m9", "pistol_deploy",
      "reload_m9", "pistol_m9", "rifle_suppressed", "wep_distant_oneshot", true, false },
    { "smaw", "SMAW (US AT Launcher)",
      "wep_smaw_fire", "gadget_smaw_fire",
      "", "",
      "",
      "wep_smaw_distant", "wep_tail_at",
      "reload_smaw_short", "gadget_smaw_reload",
      "reload_smaw_long", "reload_smaw",
      "", "",
      "equip_smaw", "pistol_deploy",
      "reload_smaw", "rocket", "", "wep_tail_at", false, false },
    { "rpg7", "RPG-7 (RU AT Launcher)",
      "wep_rpg7_fire", "gadget_rpg7_fire",
      "", "",
      "",
      "wep_rpg7_distant", "wep_tail_at",
      "reload_rpg7_short", "gadget_rpg7_reload",
      "reload_rpg7_long", "reload_rpg7",
      "", "",
      "equip_rpg7", "pistol_deploy",
      "reload_rpg7", "rocket", "", "wep_tail_at", false, false },

    // 10..15: Engineer Carbines & PDWs (PrimaryWeaponId 21..26)
    WEP_SPEC_RIFLE("g36c", "G36C (Engineer US Default)", "reload_m4"),
    WEP_SPEC_RIFLE_ALT("aks74u", "aks-74u", "AKS-74u (Engineer RU Default)", "reload_ak74"),
    WEP_SPEC_RIFLE_ALT("sg553", "sg553lb", "SG553 (Engineer Carbine)", "reload_m4"),
    WEP_SPEC_RIFLE_ALT("a91", "a-91", "A-91 (Engineer Carbine)", "reload_ak74"),
    WEP_SPEC_RIFLE("mp7", "MP7 (Engineer PDW)", "reload_m9"),
    WEP_SPEC_RIFLE("p90", "P90 (Engineer PDW)", "reload_m4"),

    // 16: Combat Knife
    { "knife", "Combat Knife",
      "knife_stab", "gadget_knife_stab",
      "knife_stab", "gadget_knife_stab",
      "",
      "", "",
      "", "",
      "", "",
      "", "",
      "knife_deploy", "equip_knife",
      "", "grenade_throw", "", "", false, false },

    // 17..26: B2K (PrimaryWeaponId 1..10)
    WEP_SPEC_RIFLE_ALT("xp1_famas", "famas", "FAMAS (xp1_famas)", "reload_famas"),
    WEP_SPEC_RIFLE_ALT("xp1_l85a2", "l85a2", "L85A2 (xp1_l85a2)", "reload_l85a2"),
    WEP_SPEC_RIFLE_ALT("xp1_hk53", "hk53", "HK53 (xp1_hk53)", "reload_m4"),
    WEP_SPEC_RIFLE_ALT("xp1_pp19", "xp1_pp-19", "PP-19 (xp1_pp19)", "reload_ak74"),
    WEP_SPEC_SHOTGUN("xp1_jackhammer", "MK3A1 Jackhammer (xp1_jackhammer)", "reload_m4", false),
    WEP_SPEC_LMG_ALT("xp1_qbb95", "xp1_qbb-95", "QBB-95 (xp1_qbb95)", "reload_m249"),
    WEP_SPEC_LMG_ALT("xp1_mg36", "mg36", "MG36 (xp1_mg36)", "reload_m249"),
    WEP_SPEC_RIFLE_ALT("xp1_qbz95b", "xp1_qbz-95b", "QBZ-95B (xp1_qbz95b)", "reload_qbz95b"),
    WEP_SPEC_DMR("xp1_qbu88", "xp1_qbu-88", "QBU-88 (xp1_qbu88)", "reload_m40a5"),
    WEP_SPEC_SNIPER("xp1_l96", "L96 (xp1_l96)", "reload_l96", "l96_bolt"),

    // 27..36: Close Quarters (PrimaryWeaponId 11..20)
    WEP_SPEC_RIFLE_ALT("xp2_acr", "acr", "ACW-R (xp2_acr)", "reload_m4"),
    WEP_SPEC_RIFLE_ALT("xp2_steyraug", "aug", "AUG A3 (xp2_steyraug)", "reload_aug"),
    WEP_SPEC_RIFLE_ALT("xp2_scarl", "xp2_scar-l", "SCAR-L (xp2_scarl)", "reload_m4"),
    WEP_SPEC_RIFLE_ALT("xp2_mtar", "mtar", "MTAR-21 (xp2_mtar)", "reload_mtar"),
    WEP_SPEC_LMG_ALT("xp2_l86", "l86", "L86A2 (xp2_l86)", "reload_m249"),
    WEP_SPEC_LMG_ALT("xp2_lsat", "lsat", "LSAT (xp2_lsat)", "reload_m249"),
    WEP_SPEC_DMR("xp2_hk417", "hk417", "M417 (xp2_hk417)", "reload_m40a5"),
    WEP_SPEC_RIFLE_ALT("xp2_mp5k", "mp5k", "M5K (xp2_mp5k)", "reload_m9"),
    WEP_SPEC_SNIPER("xp2_jng90", "JNG-90 (xp2_jng90)", "reload_sv98", "reload_sv98"),
    WEP_SPEC_SHOTGUN("xp2_spas12", "SPAS-12 (xp2_spas12)", "reload_m4", true),
};

#undef WEP_SPEC_RIFLE
#undef WEP_SPEC_RIFLE_ALT
#undef WEP_SPEC_LMG
#undef WEP_SPEC_LMG_ALT
#undef WEP_SPEC_SNIPER
#undef WEP_SPEC_DMR
#undef WEP_SPEC_SHOTGUN

enum WeaponTableIdx : size_t {
    kWepM4a1 = 0,
    kWepAk74m = 1,
    kWepM416 = 2,
    kWepM249 = 3,
    kWepPkp = 4,
    kWepM40a5 = 5,
    kWepSv98 = 6,
    kWepM9 = 7,
    kWepSmaw = 8,
    kWepRpg7 = 9,
    kWepG36c = 10,
    kWepAks74u = 11,
    kWepSg553 = 12,
    kWepA91 = 13,
    kWepMp7 = 14,
    kWepP90 = 15,
    kWepKnife = 16,
    kWepXp1Start = 17,
    kWepXp2Start = 27
};

const WeaponAudioKeySpec& resolve_weapon_spec(PrimaryWeaponId pwid, KitId kit, uint8_t team) {
    const uint8_t raw = static_cast<uint8_t>(pwid);
    if (raw >= 1u && raw <= 20u) {
        return kWeaponAudioSpecs[kWepXp1Start + static_cast<size_t>(raw - 1u)];
    }
    if (raw >= 21u && raw <= 26u) {
        return kWeaponAudioSpecs[kWepG36c + static_cast<size_t>(raw - 21u)];
    }
    const bool is_ru = (team == 2u);
    switch (kit) {
        case KitId::Assault:  return kWeaponAudioSpecs[is_ru ? kWepAk74m : kWepM4a1];
        case KitId::Support:  return kWeaponAudioSpecs[is_ru ? kWepPkp : kWepM249];
        case KitId::AntiTank: return kWeaponAudioSpecs[is_ru ? kWepAks74u : kWepG36c];
        case KitId::Sniper:   return kWeaponAudioSpecs[is_ru ? kWepSv98 : kWepM40a5];
        case KitId::Medic:    return kWeaponAudioSpecs[is_ru ? kWepAk74m : kWepM416];
        default:              return kWeaponAudioSpecs[is_ru ? kWepAk74m : kWepM4a1];
    }
}

const WeaponAudioKeySpec* resolve_weapon_spec_by_name(const std::string& raw_name) {
    if (raw_name.empty()) return nullptr;
    if (icontains(raw_name, "famas")) return &kWeaponAudioSpecs[kWepXp1Start + 0u];
    if (icontains(raw_name, "l85a2")) return &kWeaponAudioSpecs[kWepXp1Start + 1u];
    if (icontains(raw_name, "hk53")) return &kWeaponAudioSpecs[kWepXp1Start + 2u];
    if (icontains(raw_name, "pp19") || icontains(raw_name, "pp-19")) return &kWeaponAudioSpecs[kWepXp1Start + 3u];
    if (icontains(raw_name, "jackhammer") || icontains(raw_name, "mk3a1")) return &kWeaponAudioSpecs[kWepXp1Start + 4u];
    if (icontains(raw_name, "qbb95") || icontains(raw_name, "qbb-95") || icontains(raw_name, "qbb")) return &kWeaponAudioSpecs[kWepXp1Start + 5u];
    if (icontains(raw_name, "mg36")) return &kWeaponAudioSpecs[kWepXp1Start + 6u];
    if (icontains(raw_name, "qbz95b") || icontains(raw_name, "qbz-95b") || icontains(raw_name, "qbz")) return &kWeaponAudioSpecs[kWepXp1Start + 7u];
    if (icontains(raw_name, "qbu88") || icontains(raw_name, "qbu-88") || icontains(raw_name, "qbu")) return &kWeaponAudioSpecs[kWepXp1Start + 8u];
    if (icontains(raw_name, "l96")) return &kWeaponAudioSpecs[kWepXp1Start + 9u];
    if (icontains(raw_name, "xp2_acr") || icontains(raw_name, "acw-r") || icontains(raw_name, "acwr") || icontains(raw_name, "acr")) return &kWeaponAudioSpecs[kWepXp2Start + 0u];
    if (icontains(raw_name, "steyraug") || icontains(raw_name, "aug")) return &kWeaponAudioSpecs[kWepXp2Start + 1u];
    if (icontains(raw_name, "scarl") || icontains(raw_name, "scar-l")) return &kWeaponAudioSpecs[kWepXp2Start + 2u];
    if (icontains(raw_name, "mtar")) return &kWeaponAudioSpecs[kWepXp2Start + 3u];
    if (icontains(raw_name, "l86")) return &kWeaponAudioSpecs[kWepXp2Start + 4u];
    if (icontains(raw_name, "lsat")) return &kWeaponAudioSpecs[kWepXp2Start + 5u];
    if (icontains(raw_name, "hk417") || icontains(raw_name, "m417")) return &kWeaponAudioSpecs[kWepXp2Start + 6u];
    if (icontains(raw_name, "mp5k") || icontains(raw_name, "m5k")) return &kWeaponAudioSpecs[kWepXp2Start + 7u];
    if (icontains(raw_name, "jng90") || icontains(raw_name, "jng-90") || icontains(raw_name, "jng")) return &kWeaponAudioSpecs[kWepXp2Start + 8u];
    if (icontains(raw_name, "spas12") || icontains(raw_name, "spas-12") || icontains(raw_name, "spas")) return &kWeaponAudioSpecs[kWepXp2Start + 9u];
    if (icontains(raw_name, "g36c")) return &kWeaponAudioSpecs[kWepG36c];
    if (icontains(raw_name, "aks74u") || icontains(raw_name, "aks-74u")) return &kWeaponAudioSpecs[kWepAks74u];
    if (icontains(raw_name, "sg553")) return &kWeaponAudioSpecs[kWepSg553];
    if (icontains(raw_name, "a91") || icontains(raw_name, "a-91")) return &kWeaponAudioSpecs[kWepA91];
    if (icontains(raw_name, "mp7")) return &kWeaponAudioSpecs[kWepMp7];
    if (icontains(raw_name, "p90")) return &kWeaponAudioSpecs[kWepP90];
    if (icontains(raw_name, "knife")) return &kWeaponAudioSpecs[kWepKnife];
    if (icontains(raw_name, "m416")) return &kWeaponAudioSpecs[kWepM416];
    if (icontains(raw_name, "m4a1") || icontains(raw_name, "m4_")) return &kWeaponAudioSpecs[kWepM4a1];
    if (icontains(raw_name, "ak74") || icontains(raw_name, "ak-74")) return &kWeaponAudioSpecs[kWepAk74m];
    if (icontains(raw_name, "m249")) return &kWeaponAudioSpecs[kWepM249];
    if (icontains(raw_name, "pecheneg") || icontains(raw_name, "pkp")) return &kWeaponAudioSpecs[kWepPkp];
    if (icontains(raw_name, "m40a5")) return &kWeaponAudioSpecs[kWepM40a5];
    if (icontains(raw_name, "sv98") || icontains(raw_name, "sv-98")) return &kWeaponAudioSpecs[kWepSv98];
    if (icontains(raw_name, "smaw")) return &kWeaponAudioSpecs[kWepSmaw];
    if (icontains(raw_name, "rpg7") || icontains(raw_name, "rpg-7")) return &kWeaponAudioSpecs[kWepRpg7];
    if (icontains(raw_name, "m9")) return &kWeaponAudioSpecs[kWepM9];
    return nullptr;
}

const WeaponAudioKeySpec* find_weapon_spec_for_clip_key(const std::string& clip_key) {
    if (clip_key.empty()) return nullptr;
    for (const auto& sp : kWeaponAudioSpecs) {
        if (clip_key == sp.fire || clip_key == sp.fire_alt ||
            clip_key == sp.suppressed || clip_key == sp.suppressed_alt ||
            clip_key == sp.heavy ||
            clip_key == sp.distant || clip_key == sp.distant_alt ||
            clip_key == sp.reload_short || clip_key == sp.reload_short_alt ||
            clip_key == sp.reload_long || clip_key == sp.reload_long_alt ||
            clip_key == sp.reload_bolt || clip_key == sp.reload_bolt_alt ||
            clip_key == sp.equip || clip_key == sp.equip_alt ||
            clip_key == sp.legacy_reload) {
            return &sp;
        }
    }
    return resolve_weapon_spec_by_name(clip_key);
}

KitGadgetId resolve_default_slot_gadget(KitEquipSlot slot, KitId kit, KitGadgetId explicit_gadget) {
    if (explicit_gadget != KitGadgetId::None) return explicit_gadget;
    const KitLoadoutSelection def = DefaultKitLoadout(kit);
    switch (slot) {
        case KitEquipSlot::Sidearm:      return def.sidearm;
        case KitEquipSlot::Gadget1:      return def.gadget1;
        case KitEquipSlot::Gadget2:      return def.gadget2;
        case KitEquipSlot::Knife:        return KitGadgetId::Knife;
        case KitEquipSlot::SpecialTool:
            return KitToolGadget(KitSpecialTool(def.gadget1, def.gadget2, def.gadget3, def.underbarrel));
        case KitEquipSlot::Gadget3:      return def.gadget3;
        case KitEquipSlot::TacticalGear: return KitGadgetId::Binoculars;
        default:                         return KitGadgetId::None;
    }
}

} // namespace

const char* GetPlayerReloadClipKey(KitId kit, uint8_t team, uint8_t active_slot, const std::string& raw_name) {
    if (active_slot == 1u) {
        return "reload_m9";
    }
    if (icontains(raw_name, "famas")) return "reload_famas";
    if (icontains(raw_name, "l85a2")) return "reload_l85a2";
    if (icontains(raw_name, "l96"))   return "reload_l96";
    if (icontains(raw_name, "qbz95b") || icontains(raw_name, "qbz")) return "reload_qbz95b";
    if (icontains(raw_name, "mtar"))  return "reload_mtar";
    if (icontains(raw_name, "aug"))   return "reload_aug";
    if (icontains(raw_name, "m320"))  return "gadget_m320_reload";
    const bool is_ru = (team == 2u);
    if (raw_name == "reload_mg" || (raw_name == "reload" && kit == KitId::Support)) {
        return is_ru ? "reload_pkp" : "reload_m249";
    }
    if (raw_name == "reload_at" || (active_slot == 2u && kit == KitId::AntiTank)) {
        return is_ru ? "reload_rpg7" : "reload_smaw";
    }
    if (raw_name == "reload_sniper" || (raw_name == "reload" && kit == KitId::Sniper)) {
        return is_ru ? "reload_sv98" : "reload_m40a5";
    }
    if (const WeaponAudioKeySpec* ws = resolve_weapon_spec_by_name(raw_name)) {
        if (ws->legacy_reload && *ws->legacy_reload) {
            return ws->legacy_reload;
        }
        return ws->reload_long;
    }
    if (kit == KitId::Medic) {
        return is_ru ? "reload_ak74" : "reload_m416";
    }
    if (kit == KitId::Support) {
        return is_ru ? "reload_pkp" : "reload_m249";
    }
    if (kit == KitId::AntiTank) {
        return is_ru ? "reload_aks74u_long" : "reload_g36c_long";
    }
    if (kit == KitId::Sniper) {
        return is_ru ? "reload_sv98" : "reload_m40a5";
    }
    return is_ru ? "reload_ak74" : "reload_m4";
}

const char* GetPlayerReloadClipKey(
    PrimaryWeaponId pwid,
    KitId kit,
    uint8_t team,
    uint8_t active_slot,
    KitGadgetId gadget,
    bool is_empty,
    bool is_bolt)
{
    if (active_slot == static_cast<uint8_t>(KitEquipSlot::Sidearm) || gadget == KitGadgetId::M9Sidearm) {
        return is_empty ? "reload_m9_long" : "reload_m9_short";
    }
    if (gadget == KitGadgetId::AtLauncher ||
        (active_slot == static_cast<uint8_t>(KitEquipSlot::Gadget1) && kit == KitId::AntiTank)) {
        if (team == 2u) {
            return is_empty ? "reload_rpg7_long" : "reload_rpg7_short";
        }
        return is_empty ? "reload_smaw_long" : "reload_smaw_short";
    }
    if (gadget == KitGadgetId::M320GrenadeLauncher) {
        return "gadget_m320_reload";
    }
    const WeaponAudioKeySpec& ws = resolve_weapon_spec(pwid, kit, team);
    if (is_bolt && ws.has_bolt && ws.reload_bolt && *ws.reload_bolt) {
        return ws.reload_bolt;
    }
    return is_empty ? ws.reload_long : ws.reload_short;
}

const char* GetWeaponFireClipKey(
    PrimaryWeaponId pwid,
    KitId kit,
    uint8_t team,
    bool silenced,
    bool distant_3p,
    bool heavy_barrel)
{
    const WeaponAudioKeySpec& ws = resolve_weapon_spec(pwid, kit, team);
    if (distant_3p) {
        return (ws.distant && *ws.distant) ? ws.distant : ws.fallback_distant;
    }
    if (silenced && ws.has_suppressor && ws.suppressed && *ws.suppressed) {
        return ws.suppressed;
    }
    if (heavy_barrel && *ws.heavy) {
        return ws.heavy;
    }
    return ws.fire;
}

const char* GetWeaponEquipClipKey(
    KitEquipSlot slot,
    PrimaryWeaponId pwid,
    KitId kit,
    uint8_t team,
    KitGadgetId gadget)
{
    switch (slot) {
        case KitEquipSlot::Primary: {
            const WeaponAudioKeySpec& ws = resolve_weapon_spec(pwid, kit, team);
            return ws.equip;
        }
        case KitEquipSlot::Sidearm:
            return "equip_m9";
        case KitEquipSlot::Knife:
            return "knife_deploy";
        case KitEquipSlot::Grenade:
            return "equip_m67";
        case KitEquipSlot::Gadget1:
        case KitEquipSlot::Gadget2:
        case KitEquipSlot::Gadget3:
        case KitEquipSlot::SpecialTool:
        case KitEquipSlot::TacticalGear: {
            const KitGadgetId eff = resolve_default_slot_gadget(slot, kit, gadget);
            return GetGadgetClipKey(eff, team, 0u);
        }
        default:
            return resolve_weapon_spec(pwid, kit, team).equip;
    }
}

const char* GetGadgetClipKey(KitGadgetId gadget, uint8_t team, uint8_t stage) {
    const bool is_ru = (team == 2u);
    switch (gadget) {
        case KitGadgetId::M9Sidearm:
            if (stage == 0u) return "equip_m9";
            if (stage == 1u) return "wep_m9_fire";
            return "wep_m9_distant";
        case KitGadgetId::M320GrenadeLauncher:
            if (stage == 0u) return "gadget_m320_deploy";
            if (stage == 1u) return "gadget_m320_fire";
            return "gadget_m320_reload";
        case KitGadgetId::SmokeGrenade:
            if (stage == 0u) return "gadget_smoke_deploy";
            if (stage == 1u) return "gadget_smoke_throw";
            return "gadget_smoke_detonate";
        case KitGadgetId::AmmoBox:
            if (stage == 0u) return "gadget_ammobag_deploy";
            if (stage == 1u) return "gadget_ammobag_throw";
            return "ammo_pickup";
        case KitGadgetId::C4Explosive:
            if (stage == 0u) return "gadget_c4_deploy";
            if (stage == 1u) return "gadget_c4_throw";
            return "gadget_c4_fire";
        case KitGadgetId::RepairTorch:
            if (stage == 0u) return "gadget_repairtool_activate";
            if (stage == 1u) return "gadget_repairtool_repair";
            return "gadget_repairtool_idle";
        case KitGadgetId::AtMine:
            if (stage == 0u) return "gadget_at_mine_deploy";
            if (stage == 1u) return "gadget_at_mine_plant";
            return "gadget_at_mine_detonate";
        case KitGadgetId::Claymore:
            if (stage == 0u) return "gadget_claymore_deploy";
            if (stage == 1u) return "gadget_claymore_plant";
            return "gadget_claymore_detonate";
        case KitGadgetId::TugsSensor:
            if (stage == 0u) return "gadget_tugs_deploy";
            if (stage == 1u) return "gadget_tugs_activate";
            return "gadget_tugs_beep";
        case KitGadgetId::Defibrillator:
            if (stage == 0u) return "gadget_defibrillator_deploy";
            if (stage == 1u) return "gadget_defibrillator_fire";
            return "gadget_defibrillator_rub";
        case KitGadgetId::MedkitBag:
            if (stage == 0u) return "gadget_medicbag_deploy";
            if (stage == 1u) return "gadget_medicbag_throw";
            return "bag_drop";
        case KitGadgetId::AtLauncher:
            if (stage == 0u) return is_ru ? "equip_rpg7" : "equip_smaw";
            if (stage == 1u) return is_ru ? "gadget_rpg7_fire" : "gadget_smaw_fire";
            return is_ru ? "gadget_rpg7_reload" : "gadget_smaw_reload";
        case KitGadgetId::Knife:
            if (stage == 0u) return "knife_deploy";
            if (stage == 1u) return "knife_stab";
            return "gadget_knife_impact";
        case KitGadgetId::Binoculars: // spots like the SOFLAM and shares its sounds
        case KitGadgetId::Soflam:
            if (stage == 0u) return "gadget_soflam_deploy";
            if (stage == 1u) return "gadget_soflam_tracking";
            return "gadget_soflam_locked";
        default:
            return "";
    }
}

const char* ResolveTeamVoClipKey(const std::string& raw_key, uint8_t player_team, bool* out_rejected) {
    if (out_rejected) *out_rejected = false;
    const bool is_ru = (player_team == 2u);

    if (raw_key.rfind("vo_us_", 0) == 0) {
        if (is_ru) {
            if (out_rejected) *out_rejected = true;
            return "";
        }
        return raw_key.c_str();
    }
    if (raw_key.rfind("vo_ru_", 0) == 0) {
        if (!is_ru) {
            if (out_rejected) *out_rejected = true;
            return "";
        }
        return raw_key.c_str();
    }

    if (raw_key == "radio_enemy_spotted") return is_ru ? "vo_ru_spot_infantry" : "vo_us_spot_infantry";
    if (raw_key == "radio_sniper_spotted") return is_ru ? "vo_ru_spot_sniper" : "vo_us_spot_sniper";
    if (raw_key == "radio_tank_spotted")  return is_ru ? "vo_ru_spot_tank"     : "vo_us_spot_tank";
    if (raw_key == "radio_heli_spotted")  return is_ru ? "vo_ru_spot_heli"     : "vo_us_spot_heli";
    if (raw_key == "radio_jet_spotted")   return is_ru ? "vo_ru_spot_jet"      : "vo_us_spot_jet";
    if (raw_key == "radio_flag_captured")  return is_ru ? "vo_ru_obj_taken"     : "vo_us_obj_taken";
    if (raw_key == "radio_flag_lost")      return is_ru ? "vo_ru_obj_lost"      : "vo_us_obj_lost";
    if (raw_key == "radio_mcom_armed")     return is_ru ? "vo_ru_obj_lost"      : "vo_us_obj_taken";
    if (raw_key == "radio_mcom_defused")   return is_ru ? "vo_ru_obj_taken"     : "vo_us_obj_lost";
    if (raw_key == "radio_mcom_destroyed") return is_ru ? "vo_ru_obj_lost"      : "vo_us_obj_taken";
    if (raw_key == "radio_mcom_sector")    return is_ru ? "vo_ru_obj_lost"      : "vo_us_obj_taken";
    if (raw_key == "radio_victory")       return is_ru ? "vo_ru_winning"       : "vo_us_winning";
    if (raw_key == "radio_defeat")        return is_ru ? "vo_ru_losing"        : "vo_us_losing";
    if (raw_key == "radio_frag_out")      return is_ru ? "vo_ru_alert_grenade" : "vo_us_alert_grenade";
    if (raw_key == "radio_artillery")     return is_ru ? "vo_ru_alert_rpg"     : "vo_us_alert_rpg";
    if (raw_key == "radio_reloading")     return is_ru ? "vo_ru_reloading"     : "vo_us_reloading";

    return raw_key.c_str();
}

Vec3 GetWeatherWindVelocity(WeatherPreset weather) {
    // Prevailing sea-breeze axis (~30 deg ENE -> WSW) scaled by weather preset
    switch (weather) {
        case WeatherPreset::OvercastStorm: return { 15.588f, 0.0f, 9.000f }; // ~18.0 m/s gale
        case WeatherPreset::TropicalNoon:  return {  7.794f, 0.0f, 4.500f }; // ~9.0 m/s trade wind
        case WeatherPreset::GoldenSunset:  return {  7.794f, 0.0f, 4.500f }; // ~9.0 m/s evening breeze
        case WeatherPreset::NightNvgOps:   return {  4.330f, 0.0f, 2.500f }; // ~5.0 m/s night breeze
        default:                           return {  7.794f, 0.0f, 4.500f };
    }
}

SpatialParams ComputeSpatialAudio(
    const Vec3& listener_pos,
    const Vec3& listener_fwd,
    const Vec3& listener_right,
    const Vec3& listener_vel,
    const Vec3& source_pos,
    const Vec3& source_vel,
    float max_dist,
    float ref_dist,
    const Vec3& wind_vel)
{
    SpatialParams out{};
    auto vec_finite = [](const Vec3& v) -> bool {
        return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
    };
    if (!std::isfinite(max_dist) || max_dist <= 0.1f || !std::isfinite(ref_dist) ||
        !vec_finite(listener_pos) || !vec_finite(listener_fwd) ||
        !vec_finite(listener_right) || !vec_finite(listener_vel) ||
        !vec_finite(source_pos) || !vec_finite(source_vel) || !vec_finite(wind_vel)) {
        return out;
    }

    const Vec3 delta = source_pos - listener_pos;
    const float dist = length(delta);
    if (!std::isfinite(dist) || dist >= max_dist) {
        out.distance = std::isfinite(dist) ? dist : 0.0f;
        out.audible = false;
        out.gain = 0.0f;
        out.delay_sec = 0.0f;
        out.lpf_cutoff_hz = 20000.0f;
        out.wind_gain = 1.0f;
        return out;
    }
    out.distance = dist;

    constexpr float kSpeedOfSound = 343.0f;
    float v_wind_along = 0.0f;
    float pan = 0.0f;
    float doppler = 1.0f;
    float wind_gain = 1.0f;
    float wind_lpf_scale = 1.0f;

    if (dist > 0.25f) {
        const Vec3 dir = delta / dist;         // listener -> source
        const Vec3 prop_dir = dir * -1.0f;     // source -> listener (direction sound wave travels)
        v_wind_along = dot(wind_vel, prop_dir);

        // Downwind sound travels WITH wind (brighter & carries farther);
        // Upwind sound fights AGAINST wind into an atmospheric acoustic shadow zone.
        const float wind_dist_blend = saturate((dist - 4.0f) / 36.0f);
        if (v_wind_along > 0.0f) {
            const float w = saturate(v_wind_along / 15.0f) * wind_dist_blend;
            wind_gain = 1.0f + 0.25f * w;
            wind_lpf_scale = 1.0f + 0.25f * w;
        } else if (v_wind_along < 0.0f) {
            const float w = saturate(-v_wind_along / 15.0f) * wind_dist_blend;
            wind_gain = 1.0f - 0.52f * w;
            wind_lpf_scale = 1.0f - 0.35f * w;
        }

        const float near_blend = saturate(dist / 2.5f);
        pan = clamp_val(dot(dir, listener_right), -1.0f, 1.0f) * near_blend;

        // Classical Doppler shift: f' / f = (c_eff + v_listener_toward) / (c_eff + v_source_away)
        const float c_eff_doppler = clamp_val(kSpeedOfSound + v_wind_along, 310.0f, 380.0f);
        const float v_l = clamp_val(dot(listener_vel, dir), -120.0f, 120.0f);
        const float v_s = clamp_val(dot(source_vel, dir), -180.0f, 180.0f);
        const float denom = std::max(100.0f, c_eff_doppler + v_s);
        doppler = clamp_val((c_eff_doppler + v_l) / denom, 0.65f, 1.55f);
    }

    const float c_eff = clamp_val(kSpeedOfSound + v_wind_along, 310.0f, 380.0f);
    out.delay_sec = (dist > 6.0f) ? (dist / c_eff) : 0.0f;

    // Physical logarithmic acoustic pressure rolloff: 1 / (1 + (d / ref)^1.45)
    const float safe_ref = std::max(1.0f, ref_dist);
    const float ratio = dist / safe_ref;
    const float atten = 1.0f / (1.0f + std::pow(ratio, 1.45f));
    const float norm_max = clamp_val(dist / max_dist, 0.0f, 1.0f);
    const float cutoff_window = 1.0f - (norm_max * norm_max);
    float gain = atten * cutoff_window * wind_gain;

    if (dist > 0.25f) {
        const Vec3 dir = delta / dist;
        // Subtle front/rear presence cue (slight attenuation directly behind listener)
        const float front_dot = dot(dir, listener_fwd);
        if (front_dot < 0.0f) {
            gain *= lerp(1.0f, 0.88f, -front_dot);
        }
    }

    // Atmospheric high-frequency air absorption low-pass cutoff (Hz)
    const float lpf_cutoff = clamp_val(
        18000.0f * std::exp(-dist / (220.0f * wind_lpf_scale)),
        420.0f, 20000.0f);

    out.gain = clamp_val(gain, 0.0f, 1.0f);
    out.pan = clamp_val(pan, -1.0f, 1.0f);
    out.doppler = doppler;
    out.lpf_cutoff_hz = lpf_cutoff;
    out.wind_gain = wind_gain;
    out.audible = (out.gain > 0.0035f);
    return out;
}

namespace {

struct SoundClip {
    WAVEFORMATEX wfx{};
    std::vector<uint8_t> pcm;
    std::shared_ptr<const std::vector<uint8_t>> shared_pcm;
    uint64_t source_hash = 0;
    bool is_procedural = false;
};

enum class VoicePriority : uint8_t {
    DistantWorld = 0, // >110m distant AI gunfire
    MidWorld     = 1, // 32..110m mid-range AI gunfire
    HighImpact   = 2, // Local threats (<32m footsteps/gunfire), close explosions, rockets, artillery whistle
    Critical1P   = 3, // Player 1P weapons, footsteps/foley, reload, flares, grenade throw, close-ear bullet whiz
    PlayerVital  = 4  // Player taking damage (foot/vehicle hull), getting killed, hitmarker, armor hit, kill/headshot, RWR (ABSOLUTE TOP!)
};

struct EnvReverbPreset {
    AudioEnvZone zone = AudioEnvZone::Open;
    float world_wet_send = 0.12f;
    float fp_wet_send = 0.05f;
    float decay_time_sec = 0.50f;
    uint32_t reflections_delay_ms = 18u;
    uint8_t reverb_delay_ms = 28u;
    float reflections_gain_db = -15.0f;
    float reverb_gain_db = -17.0f;
    float room_filter_freq_hz = 3600.0f;
    float room_filter_hf_db = -8.0f;
    float room_size_ft = 95.0f;
    uint8_t early_diffusion = 7u;
    uint8_t late_diffusion = 7u;
    float density = 60.0f;
    uint8_t high_eq_gain = 3u;
    float dsp_er_gain = 0.14f;
    float dsp_late_gain = 0.16f;
    float dsp_hf_damping = 0.48f;
};

EnvReverbPreset get_env_reverb_preset(AudioEnvZone zone) {
    switch (zone) {
        case AudioEnvZone::UrbanCanyon: {
            EnvReverbPreset p{};
            p.zone = AudioEnvZone::UrbanCanyon;
            p.world_wet_send = 0.34f;
            p.fp_wet_send = 0.20f;
            p.decay_time_sec = 0.96f;
            p.reflections_delay_ms = 26u;
            p.reverb_delay_ms = 42u;
            p.reflections_gain_db = -3.5f;
            p.reverb_gain_db = -4.5f;
            p.room_filter_freq_hz = 4800.0f;
            p.room_filter_hf_db = -4.5f;
            p.room_size_ft = 85.0f;
            p.early_diffusion = 12u;
            p.late_diffusion = 12u;
            p.density = 85.0f;
            p.high_eq_gain = 5u;
            p.dsp_er_gain = 0.36f;
            p.dsp_late_gain = 0.42f;
            p.dsp_hf_damping = 0.34f;
            return p;
        }
        case AudioEnvZone::Interior: {
            EnvReverbPreset p{};
            p.zone = AudioEnvZone::Interior;
            p.world_wet_send = 0.42f;
            p.fp_wet_send = 0.28f;
            p.decay_time_sec = 0.88f;
            p.reflections_delay_ms = 8u;
            p.reverb_delay_ms = 16u;
            p.reflections_gain_db = -1.5f;
            p.reverb_gain_db = -2.0f;
            p.room_filter_freq_hz = 3900.0f;
            p.room_filter_hf_db = -6.0f;
            p.room_size_ft = 32.0f;
            p.early_diffusion = 14u;
            p.late_diffusion = 14u;
            p.density = 95.0f;
            p.high_eq_gain = 4u;
            p.dsp_er_gain = 0.45f;
            p.dsp_late_gain = 0.50f;
            p.dsp_hf_damping = 0.40f;
            return p;
        }
        case AudioEnvZone::Coast: {
            EnvReverbPreset p{};
            p.zone = AudioEnvZone::Coast;
            p.world_wet_send = 0.20f;
            p.fp_wet_send = 0.10f;
            p.decay_time_sec = 0.85f;
            p.reflections_delay_ms = 28u;
            p.reverb_delay_ms = 44u;
            p.reflections_gain_db = -10.0f;
            p.reverb_gain_db = -10.5f;
            p.room_filter_freq_hz = 5600.0f;
            p.room_filter_hf_db = -3.5f;
            p.room_size_ft = 100.0f;
            p.early_diffusion = 9u;
            p.late_diffusion = 10u;
            p.density = 70.0f;
            p.high_eq_gain = 6u;
            p.dsp_er_gain = 0.22f;
            p.dsp_late_gain = 0.28f;
            p.dsp_hf_damping = 0.28f;
            return p;
        }
        case AudioEnvZone::Open:
        default: {
            EnvReverbPreset p{};
            p.zone = AudioEnvZone::Open;
            return p;
        }
    }
}

struct ActiveVoice {
    IXAudio2SourceVoice* voice = nullptr;
    uint32_t format_key = 0;
    bool in_use = false;
    bool has_reverb_send = false;
    uint8_t priority = 0;
    float effective_vol = 0.0f;
    float start_sim_time = 0.0f;
    uint64_t seq_id = 0;
    std::string clip_name;
};

struct QueuedRadio {
    std::string name;
    float volume = 0.75f;
};

struct DelayedAcousticEvent {
    std::string sound_name;
    std::string secondary_sound_name;
    Vec3 source_pos{};
    float volume = 1.0f;
    float secondary_volume = 0.0f;
    float wet_volume = 0.0f;
    float pitch = 1.0f;
    float lpf_cutoff_hz = 20000.0f;
    float play_time_sec = 0.0f;
    bool is_explosion = false;
    uint8_t priority = 1;
};

uint32_t make_format_key(const WAVEFORMATEX& wfx) {
    return (static_cast<uint32_t>(wfx.wFormatTag) << 28) ^
           (static_cast<uint32_t>(wfx.nChannels) << 24) ^
           (static_cast<uint32_t>(wfx.wBitsPerSample) << 18) ^
           wfx.nSamplesPerSec;
}

uint64_t hash_bytes(const uint8_t* data, size_t len) {
    uint64_t h = 14695981039346656037ULL;
    const size_t step = (len > 4096u) ? (len / 2048u) : 1u;
    for (size_t i = 0; i < len; i += step) {
        h ^= static_cast<uint64_t>(data[i]);
        h *= 1099511628211ULL;
    }
    h ^= static_cast<uint64_t>(len);
    h *= 1099511628211ULL;
    return h;
}

// Deterministic pseudo-random for procedural fallback synthesis
uint32_t xorshift32(uint32_t& s) {
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return s;
}

float rand_signed(uint32_t& s) {
    return (static_cast<float>(xorshift32(s) & 0xFFFFu) / 32767.5f) - 1.0f;
}

WavSoundData make_pcm16_mono(const std::string& name, uint32_t sr, const std::vector<float>& samples) {
    WavSoundData w;
    w.name = name;
    w.format_tag = 1;
    w.channels = 1;
    w.sample_rate = sr;
    w.bits_per_sample = 16;
    w.pcm_data.resize(samples.size() * 2);
    for (size_t i = 0; i < samples.size(); ++i) {
        float clamped = sanitize_clamp(samples[i], -1.0f, 1.0f, 0.0f);
        int16_t s16 = static_cast<int16_t>(clamped * 32767.0f);
        w.pcm_data[i * 2 + 0] = static_cast<uint8_t>(s16 & 0xFF);
        w.pcm_data[i * 2 + 1] = static_cast<uint8_t>((s16 >> 8) & 0xFF);
    }
    return w;
}

WavSoundData make_pcm16_stereo(const std::string& name, uint32_t sr,
                               const std::vector<float>& left, const std::vector<float>& right) {
    const size_t n = std::min(left.size(), right.size());
    WavSoundData w;
    w.name = name;
    w.format_tag = 1;
    w.channels = 2;
    w.sample_rate = sr;
    w.bits_per_sample = 16;
    w.pcm_data.resize(n * 4);
    for (size_t i = 0; i < n; ++i) {
        int16_t l16 = static_cast<int16_t>(sanitize_clamp(left[i], -1.0f, 1.0f, 0.0f) * 32767.0f);
        int16_t r16 = static_cast<int16_t>(sanitize_clamp(right[i], -1.0f, 1.0f, 0.0f) * 32767.0f);
        w.pcm_data[i * 4 + 0] = static_cast<uint8_t>(l16 & 0xFF);
        w.pcm_data[i * 4 + 1] = static_cast<uint8_t>((l16 >> 8) & 0xFF);
        w.pcm_data[i * 4 + 2] = static_cast<uint8_t>(r16 & 0xFF);
        w.pcm_data[i * 4 + 3] = static_cast<uint8_t>((r16 >> 8) & 0xFF);
    }
    return w;
}

WavSoundData synth_gunshot(const std::string& name, float dur, float punch_hz, float decay, uint32_t seed) {
    const uint32_t sr = 22050;
    const size_t n = static_cast<size_t>(sr * dur);
    std::vector<float> buf(n, 0.0f);
    uint32_t rng = seed;
    float lp = 0.0f;
    for (size_t i = 0; i < n; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(sr);
        float env = std::exp(-t * decay);
        float noise = rand_signed(rng);
        lp = lp * 0.72f + noise * 0.28f;
        float thump = std::sin(kTwoPi * (punch_hz * std::exp(-t * 14.0f)) * t) * std::exp(-t * (decay * 0.8f));
        float crack = (t < 0.008f) ? (noise * 0.9f) : (lp * 0.65f);
        buf[i] = (crack * env + thump * 0.55f) * 0.85f;
    }
    return make_pcm16_mono(name, sr, buf);
}

WavSoundData synth_explosion() {
    const uint32_t sr = 22050;
    const size_t n = static_cast<size_t>(sr * 1.15f);
    std::vector<float> buf(n, 0.0f);
    uint32_t rng = 0x51A7BEEFu;
    float lp1 = 0.0f, lp2 = 0.0f;
    for (size_t i = 0; i < n; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(sr);
        float env = std::exp(-t * 3.2f);
        float noise = rand_signed(rng);
        lp1 = lp1 * 0.88f + noise * 0.12f;
        lp2 = lp2 * 0.96f + lp1 * 0.04f;
        float sub = std::sin(kTwoPi * (55.0f * std::exp(-t * 2.5f) + 28.0f) * t) * std::exp(-t * 3.8f);
        float blast = (t < 0.03f) ? (noise * 0.85f) : (lp1 * 0.7f + lp2 * 1.4f);
        buf[i] = clamp_val((blast * env + sub * 0.8f) * 0.9f, -1.0f, 1.0f);
    }
    return make_pcm16_mono("explosion", sr, buf);
}

WavSoundData synth_hitmarker(bool kill) {
    const uint32_t sr = 22050;
    const size_t n = static_cast<size_t>(sr * (kill ? 0.09f : 0.045f));
    std::vector<float> buf(n, 0.0f);
    for (size_t i = 0; i < n; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(sr);
        float env = std::exp(-t * (kill ? 38.0f : 75.0f));
        float f1 = kill ? 2600.0f : 3400.0f;
        float f2 = kill ? 1300.0f : 2100.0f;
        buf[i] = (std::sin(kTwoPi * f1 * t) * 0.6f + std::sin(kTwoPi * f2 * t) * 0.4f) * env * 0.5f;
    }
    return make_pcm16_mono(kill ? "kill_confirm" : "hitmarker", sr, buf);
}

// Sprint 53: Distinct TC metallic armor-hit confirmation ping (shooting enemy tank/jeep/jet/chopper!)
WavSoundData synth_veh_hit_confirm() {
    const uint32_t sr = 22050;
    const size_t n = static_cast<size_t>(sr * 0.075f);
    std::vector<float> buf(n, 0.0f);
    uint32_t rng = 0x53A91122u;
    for (size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(sr);
        const float click = (t < 0.008f) ? (rand_signed(rng) * (1.0f - t / 0.008f) * 0.55f) : 0.0f;
        const float ring = (std::sin(kTwoPi * 1680.0f * t) * 0.45f +
                            std::sin(kTwoPi * 2940.0f * t) * 0.35f +
                            std::sin(kTwoPi * 820.0f * t) * 0.30f) * std::exp(-t * 48.0f);
        buf[i] = clamp_val((click + ring) * 0.72f, -0.95f, 0.95f);
    }
    return make_pcm16_mono("veh_hit_confirm", sr, buf);
}

// Sprint 53: Visceral armored hull impact clang + bass thud when YOUR tank/jeep/jet/chopper gets hit!
WavSoundData synth_veh_hull_hit() {
    const uint32_t sr = 22050;
    const size_t n = static_cast<size_t>(sr * 0.22f);
    std::vector<float> buf(n, 0.0f);
    uint32_t rng = 0x53CC7711u;
    float lp = 0.0f;
    for (size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(sr);
        const float noise = rand_signed(rng);
        lp = lp * 0.78f + noise * 0.22f;
        const float thump = std::sin(kTwoPi * (115.0f * std::exp(-t * 14.0f) + 42.0f) * t) * std::exp(-t * 16.0f);
        const float clang = (std::sin(kTwoPi * 540.0f * t) * 0.38f +
                             std::sin(kTwoPi * 1190.0f * t) * 0.24f +
                             std::sin(kTwoPi * 1840.0f * t) * 0.14f) * std::exp(-t * 26.0f);
        const float crunch = lp * std::exp(-t * 32.0f) * 0.55f;
        buf[i] = clamp_val((thump * 0.72f + clang * 0.55f + crunch) * 0.88f, -0.96f, 0.96f);
    }
    return make_pcm16_mono("veh_hull_hit", sr, buf);
}

WavSoundData synth_grenade_throw() {
    const uint32_t sr = 22050;
    const size_t n = static_cast<size_t>(sr * 0.24f);
    std::vector<float> buf(n, 0.0f);
    uint32_t rng = 0x77112233u;
    float lp = 0.0f;
    for (size_t i = 0; i < n; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(sr);
        float pin_click = (t < 0.03f) ? (std::sin(kTwoPi * 3100.0f * t) * std::exp(-t * 140.0f) * 0.45f) : 0.0f;
        float whoosh_env = std::sin(clamp_val((t - 0.04f) / 0.18f, 0.0f, 1.0f) * kPi);
        float noise = rand_signed(rng);
        lp = lp * 0.82f + noise * 0.18f;
        buf[i] = pin_click + lp * whoosh_env * 0.55f;
    }
    return make_pcm16_mono("grenade_throw", sr, buf);
}

WavSoundData synth_stealth_heli_rotor_loop() {
    // Seamless 1.0s turbine whine + iconic StealthHeli dual-blade chop loop
    const uint32_t sr = 22050;
    const size_t n = sr; // 1.0 second exact cycle
    std::vector<float> buf(n, 0.0f);
    uint32_t rng = 0xA1B2C3D4u;
    float lp = 0.0f;
    for (size_t i = 0; i < n; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(sr);
        float blade = 0.5f + 0.5f * std::sin(kTwoPi * 11.0f * t); // 11 Hz rotor chop
        float blade_sharp = blade * blade * blade;
        float turbine = std::sin(kTwoPi * 440.0f * t) * 0.14f +
                        std::sin(kTwoPi * 880.0f * t) * 0.08f +
                        std::sin(kTwoPi * 1320.0f * t) * 0.04f;
        float noise = rand_signed(rng);
        lp = lp * 0.86f + noise * 0.14f;
        float chop = lp * (0.25f + 0.75f * blade_sharp) * 0.65f;
        float bass = std::sin(kTwoPi * 55.0f * t) * blade_sharp * 0.35f;
        buf[i] = (chop + turbine + bass) * 0.65f;
    }
    return make_pcm16_mono("stealth_heli_rotor", sr, buf);
}

// Sprint 29: Authentic procedural fallback rotor loops (used ONLY if a map lacks real TC2/AIX2 WAVs).
// Deep twin/four/five-blade rotor whop-whop-whop with ZERO StealthHeli high-pitched howling turbine!
WavSoundData synth_apache_rotor_loop() {
    const uint32_t sr = 22050;
    const size_t n = sr; // 1.0s seamless loop
    std::vector<float> buf(n, 0.0f);
    uint32_t rng = 0xA9AC4E64u;
    float lp1 = 0.0f, lp2 = 0.0f;
    for (size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(sr);
        // 19 Hz 4-blade AH-64/AH-1Z rapid aggressive blade slap + twin-shaft gearbox thrum
        const float b = 0.5f + 0.5f * std::sin(kTwoPi * 19.0f * t);
        const float slap = b * b * b * b;
        const float noise = rand_signed(rng);
        lp1 = lp1 * 0.84f + noise * 0.16f;
        lp2 = lp2 * 0.95f + lp1 * 0.05f;
        const float blade_air = (lp1 * 0.45f + lp2 * 1.15f) * (0.22f + 0.78f * slap);
        const float thump = std::sin(kTwoPi * 57.0f * t) * slap * 0.36f +
                            std::sin(kTwoPi * 114.0f * t) * (0.35f + 0.65f * b) * 0.14f;
        buf[i] = clamp_val((blade_air + thump) * 0.70f, -0.92f, 0.92f);
    }
    const size_t xfade = 512u;
    for (size_t i = 0; i < xfade; ++i) {
        const float a = static_cast<float>(i) / static_cast<float>(xfade);
        buf[i] = lerp(buf[n - xfade + i], buf[i], a);
    }
    return make_pcm16_mono("apache_rotor", sr, buf);
}

WavSoundData synth_blackhawk_rotor_loop() {
    const uint32_t sr = 22050;
    const size_t n = sr; // 1.0s seamless loop
    std::vector<float> buf(n, 0.0f);
    uint32_t rng = 0xB1AC4060u;
    float lp1 = 0.0f, lp2 = 0.0f;
    for (size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(sr);
        // 17 Hz heavy UH-60 Black Hawk utility rotor whop-whop + deep cabin wash
        const float b = 0.5f + 0.5f * std::sin(kTwoPi * 17.0f * t);
        const float whop = b * b * b;
        const float tail = 0.5f + 0.5f * std::sin(kTwoPi * 68.0f * t);
        const float noise = rand_signed(rng);
        lp1 = lp1 * 0.88f + noise * 0.12f;
        lp2 = lp2 * 0.965f + lp1 * 0.035f;
        const float wash = (lp1 * 0.38f + lp2 * 1.45f) * (0.28f + 0.72f * whop);
        const float cabin = std::sin(kTwoPi * 51.0f * t) * whop * 0.42f +
                            std::sin(kTwoPi * 85.0f * t) * tail * 0.11f;
        buf[i] = clamp_val((wash + cabin) * 0.72f, -0.92f, 0.92f);
    }
    const size_t xfade = 512u;
    for (size_t i = 0; i < xfade; ++i) {
        const float a = static_cast<float>(i) / static_cast<float>(xfade);
        buf[i] = lerp(buf[n - xfade + i], buf[i], a);
    }
    return make_pcm16_mono("blackhawk_rotor", sr, buf);
}

WavSoundData synth_hind_rotor_loop() {
    const uint32_t sr = 22050;
    const size_t n = sr; // 1.0s seamless loop
    std::vector<float> buf(n, 0.0f);
    uint32_t rng = 0x41AD2428u;
    float lp1 = 0.0f, lp2 = 0.0f;
    for (size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(sr);
        // 14 Hz thunderous heavy Russian Mi-24 Hind / Mi-28 Havoc 5-blade low-frequency chop
        const float b = 0.5f + 0.5f * std::sin(kTwoPi * 14.0f * t);
        const float chop = b * b * b * b;
        const float noise = rand_signed(rng);
        lp1 = lp1 * 0.86f + noise * 0.14f;
        lp2 = lp2 * 0.972f + lp1 * 0.028f;
        const float roar = (lp1 * 0.35f + lp2 * 1.70f) * (0.20f + 0.80f * chop);
        const float sub = std::sin(kTwoPi * 42.0f * t) * chop * 0.48f +
                          std::sin(kTwoPi * 70.0f * t) * (0.30f + 0.70f * b) * 0.16f;
        buf[i] = clamp_val((roar + sub) * 0.74f, -0.92f, 0.92f);
    }
    const size_t xfade = 512u;
    for (size_t i = 0; i < xfade; ++i) {
        const float a = static_cast<float>(i) / static_cast<float>(xfade);
        buf[i] = lerp(buf[n - xfade + i], buf[i], a);
    }
    return make_pcm16_mono("hind_rotor", sr, buf);
}

WavSoundData synth_ambient_war_roar_loop() {
    // Seamless 4.0s stereo rolling distant battle thunder, artillery booms, and muffled rifle chatter
    const uint32_t sr = 22050;
    const size_t n = sr * 4u;
    std::vector<float> left(n, 0.0f);
    std::vector<float> right(n, 0.0f);

    uint32_t rng_l = 0xB4771E01u;
    uint32_t rng_r = 0xB4771E99u;
    float lp1_l = 0.0f, lp2_l = 0.0f, mid_l = 0.0f;
    float lp1_r = 0.0f, lp2_r = 0.0f, mid_r = 0.0f;

    // Periodic muffled distant artillery thumps wrapped cleanly around 4.0s
    const float boom_times[5] = { 0.35f, 1.15f, 2.05f, 2.75f, 3.45f };
    const float boom_pan[5] = { -0.55f, 0.60f, -0.25f, 0.45f, -0.40f };

    for (size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(sr);
        // Continuous low-frequency rolling rumble bed (integer cycles for seamless loop)
        const float swell_l = 0.65f + 0.35f * std::sin(kTwoPi * 0.50f * t + 0.4f);
        const float swell_r = 0.65f + 0.35f * std::sin(kTwoPi * 0.50f * t + 2.1f);
        const float sub = std::sin(kTwoPi * 36.0f * t) * 0.14f + std::sin(kTwoPi * 54.0f * t) * 0.08f;

        const float nl = rand_signed(rng_l);
        const float nr = rand_signed(rng_r);
        lp1_l = lp1_l * 0.92f + nl * 0.08f;
        lp2_l = lp2_l * 0.975f + lp1_l * 0.025f;
        mid_l = mid_l * 0.78f + nl * 0.22f;

        lp1_r = lp1_r * 0.92f + nr * 0.08f;
        lp2_r = lp2_r * 0.975f + lp1_r * 0.025f;
        mid_r = mid_r * 0.78f + nr * 0.22f;

        // Distant intermittent rifle bursts (softly amplitude-modulated noise)
        const float burst_l = std::max(0.0f, std::sin(kTwoPi * 3.25f * t) * std::sin(kTwoPi * 11.0f * t));
        const float burst_r = std::max(0.0f, std::sin(kTwoPi * 2.75f * t + 1.3f) * std::sin(kTwoPi * 9.5f * t));

        float sl = lp2_l * 1.9f * swell_l + sub * swell_l + mid_l * burst_l * 0.22f;
        float sr_s = lp2_r * 1.9f * swell_r + sub * swell_r + mid_r * burst_r * 0.22f;

        for (int b = 0; b < 5; ++b) {
            float dt_b = t - boom_times[b];
            if (dt_b < 0.0f) dt_b += 4.0f;
            if (dt_b < 0.85f) {
                const float env = std::exp(-dt_b * 4.5f);
                const float thump = std::sin(kTwoPi * (48.0f * std::exp(-dt_b * 2.2f) + 26.0f) * dt_b) * env * 0.42f;
                const float p = boom_pan[b];
                sl += thump * (0.65f - 0.35f * p);
                sr_s += thump * (0.65f + 0.35f * p);
            }
        }

        left[i] = clamp_val(sl * 0.72f, -0.95f, 0.95f);
        right[i] = clamp_val(sr_s * 0.72f, -0.95f, 0.95f);
    }

    // Short crossfade at loop seam (first/last 1024 samples) for guaranteed zero click
    const size_t xfade = 1024u;
    for (size_t i = 0; i < xfade; ++i) {
        const float a = static_cast<float>(i) / static_cast<float>(xfade);
        left[i] = lerp(left[n - xfade + i], left[i], a);
        right[i] = lerp(right[n - xfade + i], right[i], a);
    }

    return make_pcm16_stereo("ambient_war_roar", sr, left, right);
}

WavSoundData synth_radio_squelch(const std::string& name, float f1, float f2) {
    const uint32_t sr = 22050;
    const size_t n = static_cast<size_t>(sr * 0.36f);
    std::vector<float> buf(n, 0.0f);
    uint32_t rng = 0xC011A0u;
    for (size_t i = 0; i < n; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(sr);
        float squelch = (t < 0.045f || t > 0.30f) ? (rand_signed(rng) * 0.14f) : 0.0f;
        float tone = 0.0f;
        if (t >= 0.05f && t < 0.16f) {
            tone = std::sin(kTwoPi * f1 * t) * 0.30f;
        } else if (t >= 0.17f && t < 0.29f) {
            tone = std::sin(kTwoPi * f2 * t) * 0.30f;
        }
        buf[i] = squelch + tone;
    }
    return make_pcm16_mono(name, sr, buf);
}

// Sprint 11: Seamless 2.0s Fighter Jet Turbofan / Afterburner Fallback Loop
WavSoundData synth_jet_turbine_loop() {
    const uint32_t sr = 22050;
    const size_t n = sr * 2u; // 2.0s exact cycle
    std::vector<float> buf(n, 0.0f);
    uint32_t rng = 0xF18A7E01u;
    float lp_sub = 0.0f;
    float lp_rumble = 0.0f;
    float lp_rush = 0.0f;
    float lp_hiss = 0.0f;

    for (size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(sr);
        const float noise = rand_signed(rng);

        // Multi-band turbofan roar: deep nozzle rumble + mid jet wash + intake air rush
        lp_sub    = lp_sub    * 0.965f + noise * 0.035f;
        lp_rumble = lp_rumble * 0.890f + noise * 0.110f;
        lp_rush   = lp_rush   * 0.720f + noise * 0.280f;
        lp_hiss   = lp_hiss   * 0.480f + noise * 0.520f;
        const float band_mid = lp_rush - lp_rumble;
        const float band_air = lp_hiss - lp_rush;

        // Subtle organic 2 Hz jet efflux swirl (integer cycles over 2.0s -> seamless)
        const float swirl = 0.90f + 0.10f * std::sin(kTwoPi * 2.0f * t);

        // Axial compressor turbine harmonics (integer Hz for exact seamless loop)
        const float whine = std::sin(kTwoPi * 960.0f * t) * 0.085f +
                            std::sin(kTwoPi * 1920.0f * t) * 0.045f +
                            std::sin(kTwoPi * 2880.0f * t) * 0.020f;
        const float bass = std::sin(kTwoPi * 72.0f * t) * 0.14f +
                           std::sin(kTwoPi * 108.0f * t) * 0.09f;

        const float sample = (lp_sub * 2.10f + lp_rumble * 0.85f + band_mid * 0.62f + band_air * 0.28f) * swirl +
                             whine + bass;
        buf[i] = clamp_val(sample * 0.68f, -0.95f, 0.95f);
    }

    const size_t xfade = 1024u;
    for (size_t i = 0; i < xfade; ++i) {
        const float a = static_cast<float>(i) / static_cast<float>(xfade);
        buf[i] = lerp(buf[n - xfade + i], buf[i], a);
    }
    return make_pcm16_mono("jet_engine", sr, buf);
}

// Sprint 11: Crisp TC2 Radar Missile Lock-On Tone (920 Hz clean harmonic pulse)
WavSoundData synth_missile_lock() {
    const uint32_t sr = 22050;
    const float dur = 0.135f;
    const size_t n = static_cast<size_t>(sr * dur);
    std::vector<float> buf(n, 0.0f);
    for (size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(sr);
        const float attack = saturate(t / 0.005f);
        const float release = saturate((dur - t) / 0.014f);
        const float env = attack * release;
        const float tone = std::sin(kTwoPi * 920.0f * t) * 0.74f +
                           std::sin(kTwoPi * 1840.0f * t) * 0.18f +
                           std::sin(kTwoPi * 2760.0f * t) * 0.06f;
        buf[i] = clamp_val(tone * env * 0.52f, -0.95f, 0.95f);
    }
    return make_pcm16_mono("missile_lock", sr, buf);
}

// Sprint 11: Urgent Cockpit Stall Warning Double-Chirp (1280 Hz / 960 Hz)
WavSoundData synth_stall_klaxon() {
    const uint32_t sr = 22050;
    const float dur = 0.275f;
    const size_t n = static_cast<size_t>(sr * dur);
    std::vector<float> buf(n, 0.0f);
    for (size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(sr);
        float sample = 0.0f;
        if (t < 0.110f) {
            const float env = saturate(t / 0.004f) * saturate((0.110f - t) / 0.010f);
            sample = (std::sin(kTwoPi * 1280.0f * t) * 0.76f +
                      std::sin(kTwoPi * 2560.0f * t) * 0.22f) * env;
        } else if (t >= 0.140f && t < 0.265f) {
            const float lt = t - 0.140f;
            const float env = saturate(lt / 0.004f) * saturate((0.125f - lt) / 0.012f);
            sample = (std::sin(kTwoPi * 960.0f * lt) * 0.76f +
                      std::sin(kTwoPi * 1920.0f * lt) * 0.22f) * env;
        }
        buf[i] = clamp_val(sample * 0.56f, -0.95f, 0.95f);
    }
    return make_pcm16_mono("stall_klaxon", sr, buf);
}

// Sprint 11: Crisp Fabric Parachute Canopy Snap / Whoosh
WavSoundData synth_parachute_open() {
    const uint32_t sr = 22050;
    const float dur = 0.48f;
    const size_t n = static_cast<size_t>(sr * dur);
    std::vector<float> buf(n, 0.0f);
    uint32_t rng = 0xC407E001u;
    float lp1 = 0.0f;
    float lp2 = 0.0f;
    for (size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(sr);
        const float noise = rand_signed(rng);
        lp1 = lp1 * 0.78f + noise * 0.22f;
        lp2 = lp2 * 0.93f + lp1 * 0.07f;
        const float band = lp1 - lp2;

        // Rising canopy billow whoosh
        const float whoosh_env = std::sin(saturate(t / 0.34f) * kPi) * std::exp(-t * 2.2f);
        // Sharp fabric snap pop at ~0.11s as risers tension and canopy inflates
        float snap = 0.0f;
        if (t >= 0.095f) {
            const float st = t - 0.095f;
            const float thump_f = 55.0f + 115.0f * std::exp(-st * 28.0f);
            const float thump = std::sin(kTwoPi * thump_f * st) * std::exp(-st * 24.0f) * 0.65f;
            const float nylon = (noise * 0.55f + band * 0.85f) * std::exp(-st * 20.0f) * 0.75f;
            snap = thump + nylon;
        }
        const float out = band * whoosh_env * 0.95f + lp2 * whoosh_env * 0.65f + snap;
        buf[i] = clamp_val(out * 0.82f, -0.95f, 0.95f);
    }
    return make_pcm16_mono("parachute_open", sr, buf);
}

// Sprint 11: Soft Airy Stereo Parachute Wind Rush Loop (2.0s seamless)
WavSoundData synth_parachute_wind_loop() {
    const uint32_t sr = 22050;
    const size_t n = sr * 2u;
    std::vector<float> left(n, 0.0f);
    std::vector<float> right(n, 0.0f);
    uint32_t rng_l = 0x5714D001u;
    uint32_t rng_r = 0x5714D099u;
    float lp1_l = 0.0f, lp2_l = 0.0f;
    float lp1_r = 0.0f, lp2_r = 0.0f;

    for (size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(sr);
        const float nl = rand_signed(rng_l);
        const float nr = rand_signed(rng_r);

        lp1_l = lp1_l * 0.82f + nl * 0.18f;
        lp2_l = lp2_l * 0.96f + lp1_l * 0.04f;
        lp1_r = lp1_r * 0.82f + nr * 0.18f;
        lp2_r = lp2_r * 0.96f + lp1_r * 0.04f;

        const float airy_l = (lp1_l - lp2_l) * 1.15f + lp2_l * 0.45f;
        const float airy_r = (lp1_r - lp2_r) * 1.15f + lp2_r * 0.45f;

        // Gentle 0.5 Hz / 1.0 Hz canopy breeze modulation (integer cycles over 2.0s)
        const float swell_l = 0.78f + 0.22f * std::sin(kTwoPi * 0.5f * t + 0.3f);
        const float swell_r = 0.78f + 0.22f * std::sin(kTwoPi * 0.5f * t + 1.9f);
        left[i] = clamp_val(airy_l * swell_l * 0.62f, -0.90f, 0.90f);
        right[i] = clamp_val(airy_r * swell_r * 0.62f, -0.90f, 0.90f);
    }

    const size_t xfade = 1024u;
    for (size_t i = 0; i < xfade; ++i) {
        const float a = static_cast<float>(i) / static_cast<float>(xfade);
        left[i] = lerp(left[n - xfade + i], left[i], a);
        right[i] = lerp(right[n - xfade + i], right[i], a);
    }
    return make_pcm16_stereo("parachute_wind", sr, left, right);
}

// Sprint 11: Subtle TC2 Airfield Mechanical Wrench / Rearm Chime
WavSoundData synth_airfield_repair() {
    const uint32_t sr = 22050;
    const float dur = 0.26f;
    const size_t n = static_cast<size_t>(sr * dur);
    std::vector<float> buf(n, 0.0f);
    uint32_t rng = 0x2E9A1201u;
    float lp = 0.0f;
    for (size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(sr);
        const float noise = rand_signed(rng);
        lp = lp * 0.60f + noise * 0.40f;

        // Crisp wrench ratchet click (0.00..0.06s)
        float ratchet = 0.0f;
        if (t < 0.06f) {
            const float r_env = std::exp(-t * 58.0f);
            ratchet = (std::sin(kTwoPi * 1950.0f * t) * 0.35f + lp * 0.45f) * r_env;
        }
        // Subtle metallic rearm chime (0.065..0.26s)
        float chime = 0.0f;
        if (t >= 0.065f) {
            const float ct = t - 0.065f;
            const float c_env = saturate(ct / 0.004f) * std::exp(-ct * 16.0f);
            chime = (std::sin(kTwoPi * 1174.66f * ct) * 0.55f +
                     std::sin(kTwoPi * 1760.0f * ct) * 0.35f +
                     std::sin(kTwoPi * 2349.32f * ct) * 0.12f) * c_env;
        }
        buf[i] = clamp_val((ratchet + chime) * 0.52f, -0.95f, 0.95f);
    }
    return make_pcm16_mono("airfield_repair", sr, buf);
}

// Sprint 11: Classic Falling Artillery Shell Descending Whistle (900 Hz -> 260 Hz glide)
WavSoundData synth_arty_whistle() {
    const uint32_t sr = 22050;
    const float dur = 1.15f;
    const size_t n = static_cast<size_t>(sr * dur);
    std::vector<float> buf(n, 0.0f);
    uint32_t rng = 0xA2771150u;
    float lp = 0.0f;
    double phase = 0.0;

    for (size_t i = 0; i < n; ++i) {
        const float u = static_cast<float>(i) / static_cast<float>(n);
        // Smooth accelerating descent from 900 Hz down to 260 Hz
        const float freq = 900.0f * std::pow(260.0f / 900.0f, std::pow(u, 1.15f));
        phase += static_cast<double>(kTwoPi) * static_cast<double>(freq) / static_cast<double>(sr);

        const float noise = rand_signed(rng);
        lp = lp * 0.80f + noise * 0.20f;

        const float attack = saturate(u / 0.14f);
        const float release = saturate((1.0f - u) / 0.08f);
        const float swell = 0.35f + 0.65f * (u * u);
        const float env = attack * release * swell;

        const float whistle = static_cast<float>(std::sin(phase)) * 0.68f +
                              static_cast<float>(std::sin(phase * 2.0)) * 0.16f +
                              lp * 0.24f;
        buf[i] = clamp_val(whistle * env * 0.68f, -0.95f, 0.95f);
    }
    return make_pcm16_mono("arty_whistle", sr, buf);
}

// Sprint 11: Countermeasure Flare Metallic Pop + Magnesium Hiss Fallback
WavSoundData synth_flare_pop() {
    const uint32_t sr = 22050;
    const float dur = 0.36f;
    const size_t n = static_cast<size_t>(sr * dur);
    std::vector<float> buf(n, 0.0f);
    uint32_t rng = 0xF1A2E555u;
    float lp = 0.0f;
    for (size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(sr);
        const float noise = rand_signed(rng);
        lp = lp * 0.68f + noise * 0.32f;
        const float hp = noise - lp;

        // Pyrotechnic ejector cartridge metallic pop
        const float pop_f = 130.0f + 340.0f * std::exp(-t * 55.0f);
        const float pop = (std::sin(kTwoPi * pop_f * t) * 0.70f +
                           std::sin(kTwoPi * 2450.0f * t) * 0.25f) * std::exp(-t * 48.0f);
        // Sizzling magnesium flare hiss tail
        const float hiss_env = saturate(t / 0.012f) * std::exp(-t * 7.2f);
        const float hiss = (hp * 0.65f + lp * 0.35f) * hiss_env * 0.58f;
        buf[i] = clamp_val((pop + hiss) * 0.80f, -0.95f, 0.95f);
    }
    return make_pcm16_mono("flare", sr, buf);
}

// Sprint 12: Urgent TC2 RWR Radar-Lock Warning Chirp (1100 Hz military cockpit pulse)
WavSoundData synth_rwr_lock() {
    const uint32_t sr = 22050;
    const float dur = 0.155f;
    const size_t n = static_cast<size_t>(sr * dur);
    std::vector<float> buf(n, 0.0f);
    for (size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(sr);
        const float attack = saturate(t / 0.004f);
        const float release = saturate((dur - t) / 0.014f);
        const float env = attack * release;
        // Authentic crisp 1100 Hz military RWR lock chirp with subtle harmonic edge
        const float warble = 1.0f + 0.015f * std::sin(kTwoPi * 38.0f * t);
        const float f = 1100.0f * warble;
        const float tone = std::sin(kTwoPi * f * t) * 0.72f +
                           std::sin(kTwoPi * (f * 2.0f) * t) * 0.20f +
                           std::sin(kTwoPi * (f * 3.0f) * t) * 0.08f;
        buf[i] = clamp_val(tone * env * 0.56f, -0.95f, 0.95f);
    }
    return make_pcm16_mono("rwr_lock", sr, buf);
}

// Sprint 12: Frantic Rapid Cockpit MISSILE INBOUND Alarm (1480 Hz / 1020 Hz alternating beep)
WavSoundData synth_rwr_missile() {
    const uint32_t sr = 22050;
    const float dur = 0.104f;
    const size_t n = static_cast<size_t>(sr * dur);
    std::vector<float> buf(n, 0.0f);
    for (size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(sr);
        float sample = 0.0f;
        if (t < 0.050f) {
            const float env = saturate(t / 0.003f) * saturate((0.050f - t) / 0.005f);
            sample = (std::sin(kTwoPi * 1480.0f * t) * 0.74f +
                      std::sin(kTwoPi * 2960.0f * t) * 0.22f +
                      std::sin(kTwoPi * 4440.0f * t) * 0.08f) * env;
        } else if (t >= 0.052f && t < 0.102f) {
            const float lt = t - 0.052f;
            const float env = saturate(lt / 0.003f) * saturate((0.050f - lt) / 0.005f);
            sample = (std::sin(kTwoPi * 1020.0f * lt) * 0.74f +
                      std::sin(kTwoPi * 2040.0f * lt) * 0.22f +
                      std::sin(kTwoPi * 3060.0f * lt) * 0.08f) * env;
        }
        buf[i] = clamp_val(sample * 0.64f, -0.95f, 0.95f);
    }
    return make_pcm16_mono("rwr_missile", sr, buf);
}

// Sprint 12: Legendary A-10 GAU-8/A 30mm Avenger BRRRT (~68 Hz sawtooth-bass burst + mechanical crackle)
WavSoundData synth_gau8_brrrt() {
    const uint32_t sr = 22050;
    const float dur = 0.24f;
    const size_t n = static_cast<size_t>(sr * dur);
    std::vector<float> buf(n, 0.0f);
    uint32_t rng = 0xA1084887u;
    float lp = 0.0f;
    float sub_lp = 0.0f;
    for (size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(sr);
        const float attack = saturate(t / 0.008f);
        const float body_env = (t < 0.19f) ? 1.0f : std::exp(-(t - 0.19f) * 32.0f);
        const float env = attack * body_env;

        // 68 Hz rotary barrel firing rate (~4,080 RPM) sawtooth fundamental + brassy overtones
        const float cyc = std::fmod(t * 68.0f, 1.0f);
        const float saw = (cyc * 2.0f - 1.0f);
        const float sub = std::sin(kTwoPi * 68.0f * t) * 0.58f +
                          std::sin(kTwoPi * 136.0f * t) * 0.34f +
                          std::sin(kTwoPi * 204.0f * t) * 0.20f;

        // Sharp ballistic pulse impulse per 30mm round + high mechanical rotary crackle
        const float pulse = std::exp(-cyc * 5.2f);
        const float noise = rand_signed(rng);
        lp = lp * 0.62f + noise * 0.38f;
        sub_lp = sub_lp * 0.91f + noise * 0.09f;
        const float crackle = (noise - lp) * (0.35f + 0.65f * pulse) * 0.55f;

        // Soft-clipped raspy chainsaw/BRRRT blend
        const float raw = (saw * 0.52f + sub * 0.65f + sub_lp * 0.45f) * (0.55f + 0.45f * pulse) + crackle;
        const float clipped = std::tanh(raw * 1.45f);
        buf[i] = clamp_val(clipped * env * 0.88f, -0.96f, 0.96f);
    }
    return make_pcm16_mono("gau8", sr, buf);
}

// Sprint 12: Crisp Cockpit Relief Chime when Flares Spoof an Incoming Missile
WavSoundData synth_flare_spoof_chime() {
    const uint32_t sr = 22050;
    const float dur = 0.26f;
    const size_t n = static_cast<size_t>(sr * dur);
    std::vector<float> buf(n, 0.0f);
    for (size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(sr);
        float sample = 0.0f;
        // Two-stage bright ascending harmonic chime (880 Hz -> 1318.5 Hz + 1760 Hz shimmer)
        if (t < 0.095f) {
            const float env = saturate(t / 0.004f) * std::exp(-t * 16.0f);
            sample += (std::sin(kTwoPi * 880.0f * t) * 0.65f +
                       std::sin(kTwoPi * 1760.0f * t) * 0.25f) * env;
        }
        if (t >= 0.075f) {
            const float lt = t - 0.075f;
            const float env = saturate(lt / 0.004f) * std::exp(-lt * 13.5f);
            sample += (std::sin(kTwoPi * 1318.51f * lt) * 0.62f +
                       std::sin(kTwoPi * 1760.0f * lt) * 0.34f +
                       std::sin(kTwoPi * 2637.02f * lt) * 0.14f) * env;
        }
        buf[i] = clamp_val(sample * 0.56f, -0.95f, 0.95f);
    }
    return make_pcm16_mono("flare_spoof", sr, buf);
}

// Sprint 26: Studio-grade TC/BF1-inspired unmistakable kill confirmation chime
WavSoundData synth_tc_kill_confirm() {
    const uint32_t sr = 44100;
    const float dur = 0.22f;
    const size_t n = static_cast<size_t>(sr * dur);
    std::vector<float> buf(n, 0.0f);
    uint32_t rng = 0xBF3C04F1u;
    double snap_phase = 0.0;
    float lp = 0.0f;
    for (size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(sr);
        // 1. Tight 10ms mechanical body-snap (260 Hz -> 130 Hz) + subtle crisp attack transient
        float body_snap = 0.0f;
        if (t < 0.022f) {
            const float f_snap = 130.0f + 130.0f * std::exp(-t * 140.0f);
            snap_phase += static_cast<double>(kTwoPi) * static_cast<double>(f_snap) / static_cast<double>(sr);
            const float s_env = saturate(t / 0.0012f) * std::exp(-t * 185.0f);
            const float n_raw = rand_signed(rng);
            lp = lp * 0.55f + n_raw * 0.45f;
            const float click = (t < 0.006f) ? (lp * std::exp(-t * 360.0f) * 0.34f) : 0.0f;
            body_snap = (static_cast<float>(std::sin(snap_phase)) * 0.68f + click) * s_env;
        }
        // 2. Clean bright resonant TC two-tone harmonic chime (1480 Hz + 2960 Hz + subtle 4440 Hz shimmer)
        const float chime_env = saturate(t / 0.0025f) * std::exp(-t * 16.5f) * saturate((dur - t) / 0.015f);
        const float shimmer_env = saturate(t / 0.0020f) * std::exp(-t * 24.0f);
        const float chime = std::sin(kTwoPi * 1480.0f * t) * 0.54f * chime_env +
                            std::sin(kTwoPi * 2960.0f * t) * 0.32f * chime_env +
                            std::sin(kTwoPi * 4440.0f * t) * 0.14f * shimmer_env;
        buf[i] = clamp_val((body_snap * 0.72f + chime * 0.85f) * 0.84f, -0.94f, 0.94f);
    }
    return make_pcm16_mono("kill_confirm", sr, buf);
}

// Sprint 26: Crisp steel helmet dink (3350 Hz + 5200 Hz metallic ping) layered into TC kill confirm chime
WavSoundData synth_headshot_kill() {
    const uint32_t sr = 44100;
    const float dur = 0.26f;
    const size_t n = static_cast<size_t>(sr * dur);
    std::vector<float> buf(n, 0.0f);
    uint32_t rng = 0x4EAD5407u;
    double snap_phase = 0.0;
    for (size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(sr);
        // 1. Sharp 7ms steel helmet dink transient (3350 Hz + 5200 Hz + metallic overtone)
        const float dink_atk = saturate(t / 0.0008f);
        const float dink_env = dink_atk * std::exp(-t * 26.0f);
        const float ping_trans = (t < 0.0075f)
            ? (rand_signed(rng) * std::exp(-t * 320.0f) * 0.30f)
            : 0.0f;
        const float helmet_dink = (std::sin(kTwoPi * 3350.0f * t) * 0.56f +
                                   std::sin(kTwoPi * 5200.0f * t) * 0.36f +
                                   std::sin(kTwoPi * 6950.0f * t) * 0.14f * std::exp(-t * 48.0f)) * dink_env
                                  + ping_trans;

        // 2. Seamlessly layered TC kill confirm chime (starting at t = 0.012s)
        float confirm = 0.0f;
        if (t >= 0.012f) {
            const float ct = t - 0.012f;
            if (ct < 0.020f) {
                const float f_snap = 135.0f + 125.0f * std::exp(-ct * 140.0f);
                snap_phase += static_cast<double>(kTwoPi) * static_cast<double>(f_snap) / static_cast<double>(sr);
                confirm += static_cast<float>(std::sin(snap_phase)) * saturate(ct / 0.0012f) * std::exp(-ct * 185.0f) * 0.42f;
            }
            const float c_env = saturate(ct / 0.0025f) * std::exp(-ct * 14.0f) * saturate((dur - t) / 0.018f);
            const float s_env = saturate(ct / 0.0020f) * std::exp(-ct * 22.0f);
            confirm += (std::sin(kTwoPi * 1480.0f * ct) * 0.52f * c_env +
                        std::sin(kTwoPi * 2960.0f * ct) * 0.30f * c_env +
                        std::sin(kTwoPi * 4440.0f * ct) * 0.14f * s_env) * 0.80f;
        }

        buf[i] = clamp_val((helmet_dink * 0.68f + confirm * 0.78f) * 0.86f, -0.94f, 0.94f);
    }
    return make_pcm16_mono("headshot_kill", sr, buf);
}

// Sprint 26: Visceral close-mic kevlar/flesh chest impact thud (115 Hz -> 48 Hz sub-bass + muted 24ms armor slap)
WavSoundData synth_player_hit_impact() {
    const uint32_t sr = 44100;
    const float dur = 0.17f;
    const size_t n = static_cast<size_t>(sr * dur);
    std::vector<float> buf(n, 0.0f);
    uint32_t rng = 0x7E01A211u;
    double sub_phase = 0.0;
    float lp1 = 0.0f;
    float lp2 = 0.0f;
    for (size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(sr);
        // Punchy 115 Hz -> 48 Hz sub-bass chest thud
        const float f_sub = 48.0f + 67.0f * std::exp(-t * 28.0f);
        sub_phase += static_cast<double>(kTwoPi) * static_cast<double>(f_sub) / static_cast<double>(sr);
        const float sub_env = saturate(t / 0.0025f) * std::exp(-t * 20.5f) * saturate((dur - t) / 0.015f);
        const float sub_thud = (static_cast<float>(std::sin(sub_phase)) * 0.84f +
                                static_cast<float>(std::sin(sub_phase * 2.0)) * 0.18f * std::exp(-t * 36.0f)) * sub_env;

        // Muted 24ms low-passed cloth/kevlar armor slap
        const float n_raw = rand_signed(rng);
        lp1 = lp1 * 0.84f + n_raw * 0.16f;
        lp2 = lp2 * 0.92f + lp1 * 0.08f;
        const float slap_env = saturate(t / 0.0015f) * std::exp(-t * 72.0f);
        const float kevlar_slap = (lp1 * 0.45f + lp2 * 1.15f) * slap_env;

        buf[i] = clamp_val((sub_thud * 0.88f + kevlar_slap * 0.65f) * 0.88f, -0.94f, 0.94f);
    }
    return make_pcm16_mono("player_hit", sr, buf);
}

// Sprint 26: Authentic low-frequency close-head bullet whiz / air-rip (240 Hz -> 68 Hz Doppler + 150-650 Hz turbulent air whoosh + 4ms faint crack)
WavSoundData synth_bullet_whiz() {
    const uint32_t sr = 44100;
    const float dur = 0.135f;
    const size_t n = static_cast<size_t>(sr * dur);
    std::vector<float> buf(n, 0.0f);
    uint32_t rng = 0xB011E701u;
    double wave_phase = 0.0;
    // Two 1-pole LPF stages to shape tight 150..650 Hz band-passed turbulent air whoosh at 44100 Hz
    const float a_hi = 1.0f - std::exp(-kTwoPi * 650.0f / static_cast<float>(sr));
    const float a_lo = 1.0f - std::exp(-kTwoPi * 150.0f / static_cast<float>(sr));
    float lp_hi = 0.0f;
    float lp_lo = 0.0f;
    float crack_lp = 0.0f;

    for (size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(sr);
        const float u = t / dur;

        // 1. Fast sub-bass / low-mid aerodynamic pressure-wave fwooom-zip (240 Hz -> 68 Hz rapid Doppler drop)
        const float f_doppler = 68.0f + 172.0f * std::exp(-t * 24.0f);
        wave_phase += static_cast<double>(kTwoPi) * static_cast<double>(f_doppler) / static_cast<double>(sr);
        const float bell_env = std::sin(saturate(u) * kPi) * std::exp(-t * 9.0f);
        const float pressure_wave = (static_cast<float>(std::sin(wave_phase)) * 0.78f +
                                     static_cast<float>(std::sin(wave_phase * 2.0)) * 0.22f) * bell_env;

        // 2. Tight 150-650 Hz band-passed turbulent air whoosh
        const float n_raw = rand_signed(rng);
        lp_hi += a_hi * (n_raw - lp_hi);
        lp_lo += a_lo * (lp_hi - lp_lo);
        const float air_band = (lp_hi - lp_lo) * 2.6f;
        const float whoosh_env = saturate(t / 0.018f) * std::exp(-t * 18.0f) * saturate((dur - t) / 0.016f);

        // 3. Faint 4ms supersonic crack peak right near closest-approach apex (t ~ 0.022s)
        float crack = 0.0f;
        crack_lp = crack_lp * 0.50f + n_raw * 0.50f;
        if (t >= 0.020f && t < 0.026f) {
            const float ct = t - 0.020f;
            const float c_env = saturate(ct / 0.0006f) * std::exp(-ct * 620.0f);
            crack = (n_raw - crack_lp) * c_env * 0.32f;
        }

        const float raw = pressure_wave * 0.72f + air_band * whoosh_env * 0.74f + crack;
        buf[i] = clamp_val(raw * 0.88f, -0.94f, 0.94f);
    }
    return make_pcm16_mono("bullet_whiz", sr, buf);
}

// M3: Crisp multi-splinter wood barricade fracture & falling plank scatter (44.1 kHz PCM16)
WavSoundData synth_wood_break() {
    const uint32_t sr = 44100;
    const float dur = 0.38f;
    const size_t n = static_cast<size_t>(sr * dur);
    std::vector<float> buf(n, 0.0f);
    uint32_t rng = 0x900DB4E4u;
    const float a_bp_hi = 1.0f - std::exp(-kTwoPi * 3200.0f / static_cast<float>(sr));
    const float a_bp_lo = 1.0f - std::exp(-kTwoPi * 280.0f / static_cast<float>(sr));
    float lp_hi = 0.0f;
    float lp_lo = 0.0f;
    double body_ph1 = 0.0;
    double body_ph2 = 0.0;

    for (size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(sr);
        const float n_raw = rand_signed(rng);
        lp_hi += a_bp_hi * (n_raw - lp_hi);
        lp_lo += a_bp_lo * (lp_hi - lp_lo);
        const float crack_band = (lp_hi - lp_lo) * 2.2f;

        // Primary snap + secondary splinter bursts at t=0.055s, 0.125s, 0.21s
        float burst_env = saturate(t / 0.0012f) * std::exp(-t * 36.0f);
        if (t >= 0.055f) {
            const float dt2 = t - 0.055f;
            burst_env += 0.65f * saturate(dt2 / 0.0012f) * std::exp(-dt2 * 44.0f);
        }
        if (t >= 0.125f) {
            const float dt3 = t - 0.125f;
            burst_env += 0.42f * saturate(dt3 / 0.0015f) * std::exp(-dt3 * 50.0f);
        }
        if (t >= 0.210f) {
            const float dt4 = t - 0.210f;
            burst_env += 0.24f * saturate(dt4 / 0.0020f) * std::exp(-dt4 * 42.0f);
        }

        // Hollow wooden plank resonance (195 Hz + 410 Hz damped knock)
        body_ph1 += static_cast<double>(kTwoPi) * 195.0 / static_cast<double>(sr);
        body_ph2 += static_cast<double>(kTwoPi) * 410.0 / static_cast<double>(sr);
        const float wood_res = (static_cast<float>(std::sin(body_ph1)) * 0.65f +
                                static_cast<float>(std::sin(body_ph2)) * 0.35f) *
                               saturate(t / 0.0015f) * std::exp(-t * 28.0f);

        const float tail = saturate((dur - t) / 0.025f);
        buf[i] = clamp_val((crack_band * burst_env * 0.72f + wood_res * 0.55f) * tail, -0.94f, 0.94f);
    }
    return make_pcm16_mono("wood_break", sr, buf);
}

// M3: Rush M-COM tactical arming sequence (rising keypad/detonator confirmation)
WavSoundData synth_mcom_arm() {
    const uint32_t sr = 44100;
    const float dur = 0.45f;
    const size_t n = static_cast<size_t>(sr * dur);
    std::vector<float> buf(n, 0.0f);
    double ph = 0.0;

    for (size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(sr);
        float freq = 1120.0f;
        float pulse_env = 0.0f;
        if (t < 0.09f) {
            freq = 980.0f;
            pulse_env = saturate(t / 0.004f) * saturate((0.085f - t) / 0.012f);
        } else if (t >= 0.11f && t < 0.20f) {
            freq = 1320.0f;
            pulse_env = saturate((t - 0.11f) / 0.004f) * saturate((0.195f - t) / 0.012f);
        } else if (t >= 0.23f) {
            freq = 1760.0f;
            pulse_env = saturate((t - 0.23f) / 0.005f) * std::exp(-(t - 0.23f) * 9.0f) * saturate((dur - t) / 0.020f);
        }
        ph += static_cast<double>(kTwoPi) * static_cast<double>(freq) / static_cast<double>(sr);
        const float tone = static_cast<float>(std::sin(ph)) * 0.78f +
                           static_cast<float>(std::sin(ph * 2.0)) * 0.22f;
        buf[i] = clamp_val(tone * pulse_env * 0.85f, -0.94f, 0.94f);
    }
    return make_pcm16_mono("mcom_arm", sr, buf);
}

// M3: Rush M-COM urgent armed beacon siren pulse
WavSoundData synth_mcom_alarm() {
    const uint32_t sr = 44100;
    const float dur = 0.42f;
    const size_t n = static_cast<size_t>(sr * dur);
    std::vector<float> buf(n, 0.0f);
    double ph = 0.0;

    for (size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(sr);
        const float u = t / dur;
        const float freq = (u < 0.50f) ? lerp(1180.0f, 1680.0f, u * 2.0f)
                                       : lerp(1680.0f, 1180.0f, (u - 0.50f) * 2.0f);
        ph += static_cast<double>(kTwoPi) * static_cast<double>(freq) / static_cast<double>(sr);
        const float env = saturate(t / 0.012f) * saturate((dur - t) / 0.025f);
        const float wave = static_cast<float>(std::sin(ph)) * 0.74f +
                           static_cast<float>(std::sin(ph * 2.0)) * 0.18f +
                           static_cast<float>(std::sin(ph * 3.0)) * 0.08f;
        buf[i] = clamp_val(wave * env * 0.82f, -0.94f, 0.94f);
    }
    return make_pcm16_mono("mcom_alarm", sr, buf);
}

// M3: Rush M-COM defuse stand-down / latch disarm chirp
WavSoundData synth_mcom_defuse() {
    const uint32_t sr = 44100;
    const float dur = 0.40f;
    const size_t n = static_cast<size_t>(sr * dur);
    std::vector<float> buf(n, 0.0f);
    double ph = 0.0;

    for (size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(sr);
        const float freq = lerp(1420.0f, 640.0f, saturate(t / dur));
        ph += static_cast<double>(kTwoPi) * static_cast<double>(freq) / static_cast<double>(sr);
        const float gate = (t < 0.14f) ? 1.0f : ((t >= 0.18f) ? std::exp(-(t - 0.18f) * 8.5f) : 0.0f);
        const float env = saturate(t / 0.006f) * saturate((dur - t) / 0.020f) * gate;
        const float tone = static_cast<float>(std::sin(ph)) * 0.80f +
                           static_cast<float>(std::sin(ph * 1.5)) * 0.20f;
        buf[i] = clamp_val(tone * env * 0.84f, -0.94f, 0.94f);
    }
    return make_pcm16_mono("mcom_defuse", sr, buf);
}

// M3: Rush M-COM structural detonation boom + metallic rack crunch
WavSoundData synth_mcom_destroy() {
    const uint32_t sr = 44100;
    const float dur = 0.65f;
    const size_t n = static_cast<size_t>(sr * dur);
    std::vector<float> buf(n, 0.0f);
    uint32_t rng = 0x3C07B105u;
    double sub_ph = 0.0;
    float lp = 0.0f;

    for (size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(sr);
        const float f_sub = 42.0f + 95.0f * std::exp(-t * 14.0f);
        sub_ph += static_cast<double>(kTwoPi) * static_cast<double>(f_sub) / static_cast<double>(sr);
        const float boom = static_cast<float>(std::sin(sub_ph)) * saturate(t / 0.003f) * std::exp(-t * 5.2f);
        const float n_raw = rand_signed(rng);
        lp = lp * 0.78f + n_raw * 0.22f;
        const float crunch = (n_raw - lp * 0.45f) * saturate(t / 0.002f) * std::exp(-t * 7.5f);
        const float tail = saturate((dur - t) / 0.045f);
        buf[i] = clamp_val((boom * 0.85f + crunch * 0.65f) * tail, -0.94f, 0.94f);
    }
    return make_pcm16_mono("mcom_destroy", sr, buf);
}

// Sprint 27: Studio-grade seamless 1.0s TC deep echoing lub-dub cardiac heartbeat loop (44.1 kHz PCM16)
WavSoundData synth_tc_heartbeat_loop() {
    const uint32_t sr = 44100;
    const size_t n = sr; // Exact 1.00s seamless cycle (clean silence from 0.48s..1.00s -> zero loop click)
    std::vector<float> buf(n, 0.0f);
    uint32_t rng = 0xBF34EA27u;
    double lub_phase = 0.0;
    double dub_phase = 0.0;
    const float a_art = 1.0f - std::exp(-kTwoPi * 165.0f / static_cast<float>(sr));
    float lp_art = 0.0f;

    for (size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(sr);
        const float n_raw = rand_signed(rng);
        lp_art += a_art * (n_raw - lp_art);

        float sample = 0.0f;

        // 1. Primary systolic LUB centered at t = 0.06s (58 Hz -> 34 Hz warm muffled sub-bass thump + soft arterial pulse)
        if (t >= 0.048f && t < 0.255f) {
            const float lt = t - 0.048f;
            const float f_lub = 34.0f + 24.0f * std::exp(-lt * 16.0f);
            lub_phase += static_cast<double>(kTwoPi) * static_cast<double>(f_lub) / static_cast<double>(sr);
            const float atk = saturate(lt / 0.012f); // peaks right at t = 0.060s!
            const float rel = saturate((0.255f - t) / 0.022f);
            const float env = atk * std::exp(-lt * 14.5f) * rel;
            const float thump = static_cast<float>(std::sin(lub_phase)) * 0.86f +
                                static_cast<float>(std::sin(lub_phase * 2.0)) * 0.22f * std::exp(-lt * 22.0f);
            const float arterial = lp_art * 1.45f * std::exp(-lt * 17.0f) * 0.28f;
            sample += (thump + arterial) * env * 0.94f;
        }

        // 2. Crisp diastolic DUB centered at t = 0.28s (48 Hz -> 30 Hz tighter, slightly quieter thump)
        if (t >= 0.268f && t < 0.460f) {
            const float dt2 = t - 0.268f;
            const float f_dub = 30.0f + 18.0f * std::exp(-dt2 * 22.0f);
            dub_phase += static_cast<double>(kTwoPi) * static_cast<double>(f_dub) / static_cast<double>(sr);
            const float atk = saturate(dt2 / 0.010f); // peaks right at t = 0.278s (~0.28s)!
            const float rel = saturate((0.460f - t) / 0.020f);
            const float env = atk * std::exp(-dt2 * 19.5f) * rel;
            const float thump = static_cast<float>(std::sin(dub_phase)) * 0.84f +
                                static_cast<float>(std::sin(dub_phase * 2.0)) * 0.18f * std::exp(-dt2 * 28.0f);
            const float arterial = lp_art * 1.25f * std::exp(-dt2 * 22.0f) * 0.20f;
            sample += (thump + arterial) * env * 0.68f;
        }

        buf[i] = clamp_val(sample * 0.92f, -0.94f, 0.94f);
    }
    return make_pcm16_mono("heartbeat_loop", sr, buf);
}

// Sprint 27: Realistic muffled heavy gear/body collapsing onto dirt/tarmac (85 Hz -> 32 Hz dull thud + low-passed cloth/kit rattle over 0.26s)
WavSoundData synth_body_fall_thud() {
    const uint32_t sr = 44100;
    const float dur = 0.26f;
    const size_t n = static_cast<size_t>(sr * dur);
    std::vector<float> buf(n, 0.0f);
    uint32_t rng = 0xFA11740Du;
    double thud_phase = 0.0;
    double settle_phase = 0.0;
    const float a_cloth = 1.0f - std::exp(-kTwoPi * 480.0f / static_cast<float>(sr));
    const float a_dirt  = 1.0f - std::exp(-kTwoPi * 210.0f / static_cast<float>(sr));
    float lp_cloth = 0.0f;
    float lp_dirt = 0.0f;

    for (size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(sr);
        const float tail_fade = saturate((dur - t) / 0.022f);

        // 1. Heavy primary body/ground impact thud (85 Hz -> 32 Hz)
        const float f_thud = 32.0f + 53.0f * std::exp(-t * 21.0f);
        thud_phase += static_cast<double>(kTwoPi) * static_cast<double>(f_thud) / static_cast<double>(sr);
        const float thud_env = saturate(t / 0.0035f) * std::exp(-t * 14.5f) * tail_fade;
        const float thud = (static_cast<float>(std::sin(thud_phase)) * 0.86f +
                            static_cast<float>(std::sin(thud_phase * 2.0)) * 0.20f * std::exp(-t * 30.0f)) * thud_env;

        // 2. Brief low-passed tactical cloth/kit rattle + dirt scuff over 0.26s
        const float n_raw = rand_signed(rng);
        lp_cloth += a_cloth * (n_raw - lp_cloth);
        lp_dirt  += a_dirt  * (lp_cloth - lp_dirt);
        const float rattle_env = saturate(t / 0.005f) * std::exp(-t * 11.5f) * tail_fade;
        const float kit_rattle = ((lp_cloth - lp_dirt) * 1.45f + lp_dirt * 1.35f) * rattle_env * 0.62f;

        // 3. Subtle secondary gear/weapon settle bump at t = 0.085s
        float settle = 0.0f;
        if (t >= 0.085f) {
            const float st = t - 0.085f;
            const float f_set = 44.0f + 36.0f * std::exp(-st * 28.0f);
            settle_phase += static_cast<double>(kTwoPi) * static_cast<double>(f_set) / static_cast<double>(sr);
            const float s_env = saturate(st / 0.004f) * std::exp(-st * 22.0f) * tail_fade;
            settle = (static_cast<float>(std::sin(settle_phase)) * 0.45f + lp_cloth * 0.55f) * s_env * 0.36f;
        }

        buf[i] = clamp_val((thud * 0.90f + kit_rattle + settle) * 0.90f, -0.94f, 0.94f);
    }
    return make_pcm16_mono("body_fall_thud", sr, buf);
}

// Sprint 29: Crisp TC2/TC Medic Defibrillator Charge-Up + Shock-Pop + Ascending Revive Confirmation Tone
WavSoundData synth_medic_revive() {
    const uint32_t sr = 44100;
    const float dur = 0.48f;
    const size_t n = static_cast<size_t>(sr * dur);
    std::vector<float> buf(n, 0.0f);
    uint32_t rng = 0xDEF1B429u;
    double charge_phase = 0.0;
    double pop_phase = 0.0;
    float hp_prev = 0.0f;

    for (size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(sr);
        const float tail_fade = saturate((dur - t) / 0.025f);
        float sample = 0.0f;

        // 1. Defibrillator capacitor charge whine (0.00s .. 0.165s: 680 Hz -> 2350 Hz ascending sweep)
        if (t < 0.168f) {
            const float u = t / 0.168f;
            const float freq = 680.0f + 1670.0f * u * u;
            charge_phase += static_cast<double>(kTwoPi) * static_cast<double>(freq) / static_cast<double>(sr);
            const float env = saturate(t / 0.012f) * saturate((0.168f - t) / 0.010f) * (0.28f + 0.72f * u);
            const float tone = static_cast<float>(std::sin(charge_phase)) * 0.72f +
                               static_cast<float>(std::sin(charge_phase * 2.0)) * 0.22f;
            sample += tone * env * 0.36f;
        }

        // 2. Crisp electric paddle discharge pop + chest impulse (0.162s .. 0.245s)
        if (t >= 0.162f && t < 0.250f) {
            const float dt = t - 0.162f;
            const float f_pop = 62.0f + 150.0f * std::exp(-dt * 42.0f);
            pop_phase += static_cast<double>(kTwoPi) * static_cast<double>(f_pop) / static_cast<double>(sr);
            const float thump = static_cast<float>(std::sin(pop_phase)) * saturate(dt / 0.002f) * std::exp(-dt * 34.0f);
            const float n_raw = rand_signed(rng);
            const float spark = (n_raw - hp_prev) * 0.55f;
            hp_prev = n_raw * 0.65f;
            const float snap = spark * std::exp(-dt * 68.0f);
            sample += (thump * 0.78f + snap * 0.85f) * 0.88f;
        }

        // 3. Clean warm ascending TC revive confirmation dual-chime (0.215s .. 0.480s: A5 880Hz -> E6 1318.5Hz)
        if (t >= 0.215f) {
            const float rt = t - 0.215f;
            const float e1 = saturate(rt / 0.006f) * std::exp(-rt * 11.5f);
            sample += (std::sin(kTwoPi * 880.0f * rt) * 0.75f + std::sin(kTwoPi * 1760.0f * rt) * 0.16f) * e1 * 0.34f;
            if (rt >= 0.068f) {
                const float rt2 = rt - 0.068f;
                const float e2 = saturate(rt2 / 0.006f) * std::exp(-rt2 * 8.5f);
                sample += (std::sin(kTwoPi * 1318.5f * rt2) * 0.78f + std::sin(kTwoPi * 2637.0f * rt2) * 0.14f) * e2 * 0.38f;
            }
        }

        buf[i] = clamp_val(sample * tail_fade * 0.92f, -0.94f, 0.94f);
    }
    return make_pcm16_mono("medic_revive", sr, buf);
}

// Sprint 30: Authentic TC2/TC Ground-Vehicle Critical Alarm Buzzer (44.1 kHz PCM16, 0.36s seamless pulse loop, 780 Hz + 1170 Hz)
WavSoundData synth_veh_critical_alarm() {
    const uint32_t sr = 44100;
    const float dur = 0.36f; // Exact 0.36s military armored-vehicle warning pulse cadence (distinct from RWR!)
    const size_t n = static_cast<size_t>(sr * dur);
    std::vector<float> buf(n, 0.0f);
    for (size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(sr);
        float sample = 0.0f;
        if (t >= 0.004f && t < 0.165f) {
            const float lt = t - 0.004f;
            const float atk = saturate(lt / 0.004f);
            const float rel = saturate((0.165f - t) / 0.012f);
            const float env = atk * rel;
            // Urgent armored-vehicle warning buzzer: 780 Hz fundamental + 1170 Hz fifth + subtle 1560 Hz piezo edge
            const float raw = std::sin(kTwoPi * 780.0f * lt) * 0.62f +
                              std::sin(kTwoPi * 1170.0f * lt) * 0.44f +
                              std::sin(kTwoPi * 1560.0f * lt) * 0.14f;
            sample = std::tanh(raw * 1.25f) * env * 0.72f;
        }
        buf[i] = clamp_val(sample, -0.94f, 0.94f);
    }
    return make_pcm16_mono("veh_critical_alarm", sr, buf);
}

// Sprint 30: Authentic Fighter-Jet / Chopper Master Caution / Engine Fire Dual-Tone Klaxon (44.1 kHz PCM16, 980 Hz -> 680 Hz)
WavSoundData synth_aircraft_master_caution() {
    const uint32_t sr = 44100;
    const float dur = 0.50f; // Crisp urgent alternating 980 Hz -> 680 Hz cockpit warning chime loop
    const size_t n = static_cast<size_t>(sr * dur);
    std::vector<float> buf(n, 0.0f);
    for (size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(sr);
        float sample = 0.0f;
        if (t >= 0.004f && t < 0.212f) {
            const float lt = t - 0.004f;
            const float env = saturate(lt / 0.004f) * saturate((0.212f - t) / 0.010f);
            const float tone = std::sin(kTwoPi * 980.0f * lt) * 0.74f +
                               std::sin(kTwoPi * 1960.0f * lt) * 0.18f +
                               std::sin(kTwoPi * 2940.0f * lt) * 0.06f;
            sample = tone * env * 0.72f;
        } else if (t >= 0.222f && t < 0.432f) {
            const float lt = t - 0.222f;
            const float env = saturate(lt / 0.004f) * saturate((0.432f - t) / 0.010f);
            const float tone = std::sin(kTwoPi * 680.0f * lt) * 0.76f +
                               std::sin(kTwoPi * 1360.0f * lt) * 0.18f +
                               std::sin(kTwoPi * 2040.0f * lt) * 0.06f;
            sample = tone * env * 0.72f;
        }
        buf[i] = clamp_val(sample, -0.94f, 0.94f);
    }
    return make_pcm16_mono("aircraft_master_caution", sr, buf);
}

// Sprint 30: Warm Roaring Flame Whoosh + Crackling Embers Loop (44.1 kHz PCM16, 1.5s seamless)
WavSoundData synth_fire_crackle_loop() {
    const uint32_t sr = 44100;
    const float dur = 1.50f;
    const size_t n = static_cast<size_t>(sr * dur); // 66150 samples
    std::vector<float> buf(n, 0.0f);
    uint32_t rng = 0xF12EC4ACu;

    const float a_sub = 1.0f - std::exp(-kTwoPi * 240.0f / static_cast<float>(sr));
    const float a_mid = 1.0f - std::exp(-kTwoPi * 1150.0f / static_cast<float>(sr));
    float lp_sub = 0.0f;
    float lp_mid = 0.0f;

    // 18 deterministic ember snap/pop crackles distributed cleanly around the 1.5s loop
    constexpr int kCrackles = 18;
    float cr_time[kCrackles];
    float cr_amp[kCrackles];
    float cr_decay[kCrackles];
    uint32_t c_rng = 0xC4AC41E5u;
    for (int c = 0; c < kCrackles; ++c) {
        const float u = (static_cast<float>(c) + 0.15f + 0.70f * (static_cast<float>(xorshift32(c_rng) & 0xFFFFu) / 65535.0f)) /
                        static_cast<float>(kCrackles);
        cr_time[c] = u * dur;
        cr_amp[c] = 0.32f + 0.42f * (static_cast<float>(xorshift32(c_rng) & 0xFFFFu) / 65535.0f);
        cr_decay[c] = 360.0f + 420.0f * (static_cast<float>(xorshift32(c_rng) & 0xFFFFu) / 65535.0f);
    }

    for (size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(sr);
        const float n_raw = rand_signed(rng);
        lp_sub += a_sub * (n_raw - lp_sub);
        lp_mid += a_mid * (n_raw - lp_mid);
        const float whoosh_band = lp_mid - lp_sub;
        const float hi_snap = n_raw - lp_mid;

        // Organic flame-tongue flutter (integer cycles over 1.5s: 2.0 Hz = 3 cycles, 3.333 Hz = 5 cycles)
        const float flutter = 0.72f + 0.18f * std::sin(kTwoPi * 2.0f * t) +
                              0.10f * std::sin(kTwoPi * (5.0f / 1.5f) * t + 0.9f);
        const float roar = (lp_sub * 2.85f + whoosh_band * 1.15f) * flutter;

        // Sharp ember snaps & oil crackles
        float crackle = 0.0f;
        for (int c = 0; c < kCrackles; ++c) {
            float dt_c = t - cr_time[c];
            if (dt_c < 0.0f) dt_c += dur;
            if (dt_c < 0.014f) {
                const float env = saturate(dt_c / 0.0005f) * std::exp(-dt_c * cr_decay[c]);
                crackle += (hi_snap * 0.72f + std::sin(kTwoPi * 2850.0f * dt_c) * 0.28f) * env * cr_amp[c];
            }
        }

        buf[i] = clamp_val((roar * 0.70f + crackle * 0.85f) * 0.88f, -0.94f, 0.94f);
    }

    // 2048-sample crossfade at loop seam for 100% zero-click seamless looping
    const size_t xfade = 2048u;
    for (size_t i = 0; i < xfade; ++i) {
        const float a = static_cast<float>(i) / static_cast<float>(xfade);
        buf[i] = lerp(buf[n - xfade + i], buf[i], a);
    }
    return make_pcm16_mono("fire_crackle", sr, buf);
}

// Sprint 50: TC Surface-Aware Infantry Footstep Foley & Low-Wall Vault/Mantle Hoist (44.1 kHz PCM16)
WavSoundData synth_footstep_surface(const char* name, int surface_kind) {
    // surface_kind: 0 = sand/dirt crunch, 1 = concrete/road boot slap, 2 = carrier steel deck clang, 3 = shallow water wade
    const uint32_t sr = 44100;
    const float dur = (surface_kind == 3) ? 0.24f : 0.145f;
    const size_t n = static_cast<size_t>(sr * dur);
    std::vector<float> buf(n, 0.0f);
    uint32_t rng = 0x57E90001u + static_cast<uint32_t>(surface_kind) * 0x1337u;
    float lp1 = 0.0f, lp2 = 0.0f, bp = 0.0f;
    double ph = 0.0;
    for (size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(sr);
        const float nr = rand_signed(rng);
        lp1 = lp1 * 0.86f + nr * 0.14f;
        lp2 = lp2 * 0.95f + lp1 * 0.05f;
        bp = lp1 - lp2;
        const float tail = saturate((dur - t) / 0.020f);
        float s = 0.0f;
        if (surface_kind == 0) {
            // Sand / dirt: soft heel thump (85->48 Hz) + granular crunch
            const float f = 48.0f + 37.0f * std::exp(-t * 42.0f);
            ph += static_cast<double>(kTwoPi) * f / sr;
            const float thump = static_cast<float>(std::sin(ph)) * saturate(t / 0.004f) * std::exp(-t * 36.0f) * 0.55f;
            const float crunch = (nr - lp1) * saturate(t / 0.008f) * std::exp(-t * 24.0f) * 0.42f +
                                 bp * std::exp(-t * 20.0f) * 0.65f;
            s = (thump + crunch) * 0.78f;
        } else if (surface_kind == 1) {
            // Concrete / asphalt: crisp tactical rubber boot heel slap + stone transient
            const float f = 64.0f + 56.0f * std::exp(-t * 60.0f);
            ph += static_cast<double>(kTwoPi) * f / sr;
            const float heel = static_cast<float>(std::sin(ph)) * saturate(t / 0.0018f) * std::exp(-t * 48.0f) * 0.62f;
            const float slap = (bp * 1.45f + (nr - lp1) * 0.35f) * saturate(t / 0.0012f) * std::exp(-t * 68.0f);
            s = (heel + slap) * 0.82f;
        } else if (surface_kind == 2) {
            // USS Essex carrier steel deck: hollow plate thud + damped industrial metallic ring (480 Hz + 1140 Hz)
            const float f = 72.0f + 42.0f * std::exp(-t * 35.0f);
            ph += static_cast<double>(kTwoPi) * f / sr;
            const float thud = static_cast<float>(std::sin(ph)) * saturate(t / 0.002f) * std::exp(-t * 28.0f) * 0.58f;
            const float ring = (std::sin(kTwoPi * 485.0f * t) * 0.24f + std::sin(kTwoPi * 1140.0f * t) * 0.14f) *
                               std::exp(-t * 32.0f);
            const float boot = bp * saturate(t / 0.0015f) * std::exp(-t * 58.0f) * 0.90f;
            s = (thud + ring + boot) * 0.80f;
        } else {
            // Shallow water wade splash: liquid sweep + bubbly high-freq droplets
            const float sw_env = saturate(t / 0.012f) * std::exp(-t * 12.5f);
            const float splash = (bp * 1.35f + (nr - lp1) * 0.48f) * sw_env;
            const float plop = std::sin(kTwoPi * (260.0f + 420.0f * saturate(t * 7.0f)) * t) *
                               std::exp(-t * 26.0f) * 0.22f;
            s = (splash + plop) * 0.78f;
        }
        buf[i] = clamp_val(s * tail, -0.92f, 0.92f);
    }
    return make_pcm16_mono(name, sr, buf);
}

WavSoundData synth_vault_mantle() {
    const uint32_t sr = 44100;
    const float dur = 0.26f;
    const size_t n = static_cast<size_t>(sr * dur);
    std::vector<float> buf(n, 0.0f);
    uint32_t rng = 0xFA017999u;
    float lp1 = 0.0f, lp2 = 0.0f;
    for (size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(sr);
        const float nr = rand_signed(rng);
        lp1 = lp1 * 0.84f + nr * 0.16f;
        lp2 = lp2 * 0.94f + lp1 * 0.06f;
        const float bp = lp1 - lp2;
        // Hand plant on wall (t=0.01s) + tactical vest/cloth hoist sweep (t=0.04..0.22s)
        const float hand = std::sin(kTwoPi * 92.0f * t) * saturate(t / 0.003f) * std::exp(-t * 42.0f) * 0.45f;
        const float cloth = bp * saturate(t / 0.035f) * std::exp(-t * 10.5f) * 1.15f;
        const float gear = (nr - lp1) * saturate((t - 0.06f) / 0.01f) * std::exp(-std::max(0.0f, t - 0.06f) * 28.0f) * 0.24f;
        buf[i] = clamp_val((hand + cloth + gear) * 0.80f * saturate((dur - t) / 0.02f), -0.92f, 0.92f);
    }
    return make_pcm16_mono("vault_mantle", sr, buf);
}

const char* event_type_to_sound_name(SoundEventType t) {
    switch (t) {
        case SoundEventType::RifleShot:       return "rifle";
        case SoundEventType::MgShot:          return "mg";
        case SoundEventType::RocketLaunch:    return "rocket";
        case SoundEventType::SniperShot:      return "sniper";
        case SoundEventType::Explosion:       return "explosion";
        case SoundEventType::Hitmarker:       return "hitmarker";
        case SoundEventType::KillConfirm:     return "kill_confirm";
        case SoundEventType::StealthHeliCannon:   return "stealth_heli_cannon";
        case SoundEventType::InterceptorTurbo:       return "interceptor_turbo";
        case SoundEventType::GrenadeThrow:    return "grenade_throw";
        case SoundEventType::RadioCallout:    return "radio_flag_captured";
        case SoundEventType::PlayerHitImpact: return "player_hit";
        case SoundEventType::BulletWhiz:      return "bullet_whiz";
        case SoundEventType::HeadshotKill:    return "headshot_kill";
        case SoundEventType::BodyFallThud:    return "body_fall_thud";
        case SoundEventType::MedicRevive:     return "medic_revive";
        default:                              return "rifle";
    }
}

// M4 (F16): Procedural Fallback Synths for Vehicle Engines, Interiors, Turrets, Jets, Reloads & Ambient
WavSoundData synth_vehicle_engine_loop(const std::string& name, float base_hz, float grit, float turbine_mix, uint32_t seed) {
    const uint32_t sr = 22050;
    const size_t n = sr; // 1.0s exact seamless cycle
    std::vector<float> buf(n, 0.0f);
    uint32_t rng = seed;
    float lp1 = 0.0f;
    float lp2 = 0.0f;
    for (size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(sr);
        const float noise = rand_signed(rng);
        lp1 = lp1 * 0.86f + noise * 0.14f;
        lp2 = lp2 * 0.96f + lp1 * 0.04f;
        const float fundamental = std::sin(kTwoPi * base_hz * t) * 0.45f +
                                  std::sin(kTwoPi * (base_hz * 2.0f) * t) * 0.25f +
                                  std::sin(kTwoPi * (base_hz * 3.0f) * t) * (0.14f * grit);
        const float chug = 0.72f + 0.28f * std::sin(kTwoPi * 8.0f * t);
        const float turbine = std::sin(kTwoPi * 360.0f * t) * (0.14f * turbine_mix) +
                              std::sin(kTwoPi * 720.0f * t) * (0.06f * turbine_mix);
        const float rumble = (lp2 * 1.45f + lp1 * 0.45f * grit) * chug;
        buf[i] = clamp_val((fundamental * chug + rumble + turbine) * 0.70f, -0.92f, 0.92f);
    }
    const size_t xfade = 512u;
    for (size_t i = 0; i < xfade; ++i) {
        const float a = static_cast<float>(i) / static_cast<float>(xfade);
        buf[i] = lerp(buf[n - xfade + i], buf[i], a);
    }
    return make_pcm16_mono(name, sr, buf);
}

WavSoundData synth_interior_rumble_loop(const std::string& name, float base_hz, uint32_t seed) {
    const uint32_t sr = 22050;
    const size_t n = sr;
    std::vector<float> buf(n, 0.0f);
    uint32_t rng = seed;
    float lp = 0.0f;
    for (size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(sr);
        lp = lp * 0.94f + rand_signed(rng) * 0.06f;
        const float hull = std::sin(kTwoPi * base_hz * t) * 0.35f +
                           std::sin(kTwoPi * 110.0f * t) * 0.10f + lp * 1.15f;
        buf[i] = clamp_val(hull * 0.65f, -0.90f, 0.90f);
    }
    const size_t xfade = 512u;
    for (size_t i = 0; i < xfade; ++i) {
        const float a = static_cast<float>(i) / static_cast<float>(xfade);
        buf[i] = lerp(buf[n - xfade + i], buf[i], a);
    }
    return make_pcm16_mono(name, sr, buf);
}

WavSoundData synth_turret_traverse_loop() {
    const uint32_t sr = 22050;
    const size_t n = sr;
    std::vector<float> buf(n, 0.0f);
    uint32_t rng = 0x7022E701u;
    float lp = 0.0f;
    for (size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(sr);
        lp = lp * 0.78f + rand_signed(rng) * 0.22f;
        const float servo = std::sin(kTwoPi * 185.0f * t) * 0.30f +
                            std::sin(kTwoPi * 370.0f * t) * 0.18f +
                            std::sin(kTwoPi * 555.0f * t) * 0.10f;
        const float gear = lp * (0.65f + 0.35f * std::sin(kTwoPi * 24.0f * t)) * 0.45f;
        buf[i] = clamp_val((servo + gear) * 0.72f, -0.92f, 0.92f);
    }
    const size_t xfade = 512u;
    for (size_t i = 0; i < xfade; ++i) {
        const float a = static_cast<float>(i) / static_cast<float>(xfade);
        buf[i] = lerp(buf[n - xfade + i], buf[i], a);
    }
    return make_pcm16_mono("turret_traverse", sr, buf);
}

WavSoundData synth_jet_startup_one_shot() {
    const uint32_t sr = 22050;
    const size_t n = static_cast<size_t>(sr * 1.15f);
    std::vector<float> buf(n, 0.0f);
    uint32_t rng = 0x1E757A27u;
    double phase = 0.0;
    float lp = 0.0f;
    for (size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(sr);
        const float u = saturate(t / 1.15f);
        const float freq = 180.0f + 780.0f * u * u;
        phase += static_cast<double>(kTwoPi) * static_cast<double>(freq) / static_cast<double>(sr);
        lp = lp * 0.85f + rand_signed(rng) * 0.15f;
        const float env = saturate(t / 0.04f) * saturate((1.15f - t) / 0.15f);
        const float light_off = (t > 0.42f && t < 0.72f) ? (lp * 1.4f * std::exp(-(t - 0.42f) * 8.0f)) : 0.0f;
        buf[i] = clamp_val((static_cast<float>(std::sin(phase)) * 0.38f + lp * 0.45f + light_off) * env * 0.78f, -0.92f, 0.92f);
    }
    return make_pcm16_mono("jet_int_startup", sr, buf);
}

WavSoundData synth_reload_foley(const std::string& name, float pitch_scale, uint32_t seed) {
    const uint32_t sr = 22050;
    const float dur = 0.42f;
    const size_t n = static_cast<size_t>(sr * dur);
    std::vector<float> buf(n, 0.0f);
    uint32_t rng = seed;
    for (size_t i = 0; i < n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(sr);
        const float nr = rand_signed(rng);
        float s = 0.0f;
        if (t < 0.07f) {
            s += (std::sin(kTwoPi * 1650.0f * pitch_scale * t) * 0.45f + nr * 0.40f) * std::exp(-t * 55.0f);
        }
        if (t >= 0.14f && t < 0.24f) {
            const float lt = t - 0.14f;
            s += (std::sin(kTwoPi * 920.0f * pitch_scale * lt) * 0.50f + nr * 0.35f) * std::exp(-lt * 45.0f);
        }
        if (t >= 0.28f) {
            const float lt = t - 0.28f;
            s += (std::sin(kTwoPi * 2250.0f * pitch_scale * lt) * 0.48f + nr * 0.45f) * std::exp(-lt * 40.0f);
        }
        buf[i] = clamp_val(s * 0.78f, -0.92f, 0.92f);
    }
    return make_pcm16_mono(name, sr, buf);
}

struct LoopVoiceChannel {
    IXAudio2SourceVoice* voice = nullptr;
    std::string clip_key;
    bool playing = false;
    bool has_reverb_send = false;
    float current_vol = 0.0f;
    float current_wet_vol = 0.0f;
    float current_pitch = 1.0f;
    float current_pan = 0.0f;
    float current_lpf_hz = 20000.0f;
};

struct CaptureOneShot {
    std::shared_ptr<const std::vector<uint8_t>> pcm;
    uint32_t sample_rate = 44100;
    uint16_t channels = 1;
    double src_pos = 0.0;
    float gain = 1.0f;
    float wet_gain = 0.0f;
    float pitch = 1.0f;
    float pan = 0.0f;
    float lpf_hz = 20000.0f;
    float lpf_l = 0.0f;
    float lpf_r = 0.0f;
};

struct CaptureLoopChannel {
    std::shared_ptr<const std::vector<uint8_t>> pcm;
    uint32_t sample_rate = 44100;
    uint16_t channels = 1;
    uint64_t clip_hash = 0;
    double src_pos = 0.0;
    float cur_gain = 0.0f;
    float tgt_gain = 0.0f;
    float cur_wet_gain = 0.0f;
    float tgt_wet_gain = 0.0f;
    float cur_pitch = 1.0f;
    float tgt_pitch = 1.0f;
    float cur_pan = 0.0f;
    float tgt_pan = 0.0f;
    float cur_lpf_hz = 20000.0f;
    float tgt_lpf_hz = 20000.0f;
    float lpf_l = 0.0f;
    float lpf_r = 0.0f;
    bool active = false;
    bool looping = true;
};

// R1.5: Deterministic Moorer-Schroeder stereo environmental reverb DSP for headless CaptureMixer parity
struct CaptureReverbDsp {
    struct CombDelay {
        std::vector<float> buf;
        size_t idx = 0u;
        float lp = 0.0f;
        float gain = 0.7f;
    };
    struct AllpassDelay {
        std::vector<float> buf;
        size_t idx = 0u;
    };

    uint32_t sample_rate = 44100u;
    EnvReverbPreset preset{};
    std::vector<float> er_buf_l;
    std::vector<float> er_buf_r;
    size_t er_idx = 0u;
    std::array<size_t, 4> er_taps_l{};
    std::array<size_t, 4> er_taps_r{};
    std::vector<float> pre_buf_l;
    std::vector<float> pre_buf_r;
    size_t pre_idx = 0u;
    size_t pre_delay_samples = 1u;
    std::array<CombDelay, 4> combs_l{};
    std::array<CombDelay, 4> combs_r{};
    std::array<AllpassDelay, 2> ap_l{};
    std::array<AllpassDelay, 2> ap_r{};
    float out_lp_l = 0.0f;
    float out_lp_r = 0.0f;
    float out_lp_alpha = 0.5f;

    void configure_preset(const EnvReverbPreset& p) {
        preset = p;
        const float sr = static_cast<float>(sample_rate);
        const float t0 = static_cast<float>(std::max<uint32_t>(4u, preset.reflections_delay_ms)) * 0.001f;
        const float tap_sec_l[4] = { t0, t0 * 1.43f + 0.004f, t0 * 1.97f + 0.009f, t0 * 2.61f + 0.013f };
        const float tap_sec_r[4] = { t0 + 0.0025f, t0 * 1.43f + 0.0081f, t0 * 1.97f + 0.0127f, t0 * 2.61f + 0.0183f };
        const size_t er_max = er_buf_l.empty() ? 1u : er_buf_l.size();
        for (size_t k = 0; k < 4u; ++k) {
            er_taps_l[k] = std::min<size_t>(er_max - 1u, static_cast<size_t>(std::max(1.0f, std::round(tap_sec_l[k] * sr))));
            er_taps_r[k] = std::min<size_t>(er_max - 1u, static_cast<size_t>(std::max(1.0f, std::round(tap_sec_r[k] * sr))));
        }

        const float pre_sec = static_cast<float>(std::max<uint8_t>(1u, preset.reverb_delay_ms)) * 0.001f;
        const size_t pre_max = pre_buf_l.empty() ? 1u : pre_buf_l.size();
        pre_delay_samples = std::min<size_t>(pre_max - 1u, static_cast<size_t>(std::max(1.0f, std::round(pre_sec * sr))));

        const float rt60 = std::max(0.15f, preset.decay_time_sec);
        for (size_t k = 0; k < 4u; ++k) {
            const float dl_sec = static_cast<float>(std::max<size_t>(1u, combs_l[k].buf.size())) / sr;
            const float dr_sec = static_cast<float>(std::max<size_t>(1u, combs_r[k].buf.size())) / sr;
            combs_l[k].gain = clamp_val(std::pow(10.0f, -3.0f * dl_sec / rt60), 0.0f, 0.93f);
            combs_r[k].gain = clamp_val(std::pow(10.0f, -3.0f * dr_sec / rt60), 0.0f, 0.93f);
        }
        const float cutoff = clamp_val(preset.room_filter_freq_hz, 200.0f, sr * 0.45f);
        out_lp_alpha = 1.0f - std::exp(-kTwoPi * cutoff / sr);
    }

    void reset(uint32_t sr, const EnvReverbPreset& p) {
        sample_rate = std::max<uint32_t>(8000u, sr);
        const double scale = static_cast<double>(sample_rate) / 44100.0;
        const size_t er_cap = std::max<size_t>(64u, static_cast<size_t>(0.18 * static_cast<double>(sample_rate)));
        er_buf_l.assign(er_cap, 0.0f);
        er_buf_r.assign(er_cap, 0.0f);
        er_idx = 0u;

        const size_t pre_cap = std::max<size_t>(32u, static_cast<size_t>(0.10 * static_cast<double>(sample_rate)));
        pre_buf_l.assign(pre_cap, 0.0f);
        pre_buf_r.assign(pre_cap, 0.0f);
        pre_idx = 0u;

        static constexpr size_t kCombLensL[4] = { 1117u, 1301u, 1483u, 1657u };
        static constexpr size_t kCombLensR[4] = { 1151u, 1327u, 1511u, 1693u };
        for (size_t k = 0; k < 4u; ++k) {
            const size_t ll = std::max<size_t>(32u, static_cast<size_t>(std::round(static_cast<double>(kCombLensL[k]) * scale)) | 1u);
            const size_t lr = std::max<size_t>(32u, static_cast<size_t>(std::round(static_cast<double>(kCombLensR[k]) * scale)) | 1u);
            combs_l[k].buf.assign(ll, 0.0f);
            combs_l[k].idx = 0u;
            combs_l[k].lp = 0.0f;
            combs_r[k].buf.assign(lr, 0.0f);
            combs_r[k].idx = 0u;
            combs_r[k].lp = 0.0f;
        }

        static constexpr size_t kApLensL[2] = { 225u, 341u };
        static constexpr size_t kApLensR[2] = { 241u, 359u };
        for (size_t k = 0; k < 2u; ++k) {
            const size_t ll = std::max<size_t>(16u, static_cast<size_t>(std::round(static_cast<double>(kApLensL[k]) * scale)) | 1u);
            const size_t lr = std::max<size_t>(16u, static_cast<size_t>(std::round(static_cast<double>(kApLensR[k]) * scale)) | 1u);
            ap_l[k].buf.assign(ll, 0.0f);
            ap_l[k].idx = 0u;
            ap_r[k].buf.assign(lr, 0.0f);
            ap_r[k].idx = 0u;
        }

        out_lp_l = 0.0f;
        out_lp_r = 0.0f;
        configure_preset(p);
    }

    void process_block(const float* wet_in_l, const float* wet_in_r, float* out_l, float* out_r, size_t n_frames) {
        if (er_buf_l.empty() || pre_buf_l.empty() || n_frames == 0u) return;
        const size_t er_sz = er_buf_l.size();
        const size_t pre_sz = pre_buf_l.size();
        const float damp = clamp_val(preset.dsp_hf_damping, 0.05f, 0.85f);
        const float one_minus_damp = 1.0f - damp;
        constexpr float kTapWeights[4] = { 0.45f, -0.32f, 0.24f, -0.17f };
        constexpr float kApG = 0.50f;
        const float er_gain = preset.dsp_er_gain;
        const float late_gain = preset.dsp_late_gain * 0.25f;

        for (size_t f = 0; f < n_frames; ++f) {
            const float in_l = std::isfinite(wet_in_l[f]) ? wet_in_l[f] : 0.0f;
            const float in_r = std::isfinite(wet_in_r[f]) ? wet_in_r[f] : 0.0f;
            // Subtle stereo cross-feed into diffuse tank for realistic spatial envelopment
            const float tank_in_l = in_l * 0.85f + in_r * 0.15f;
            const float tank_in_r = in_r * 0.85f + in_l * 0.15f;

            // 1. Early reflections (4 stereo taps)
            er_buf_l[er_idx] = in_l;
            er_buf_r[er_idx] = in_r;
            float er_l = 0.0f;
            float er_r = 0.0f;
            for (size_t k = 0; k < 4u; ++k) {
                const size_t rl = (er_idx + er_sz - er_taps_l[k]) % er_sz;
                const size_t rr = (er_idx + er_sz - er_taps_r[k]) % er_sz;
                er_l += er_buf_l[rl] * kTapWeights[k];
                er_r += er_buf_r[rr] * kTapWeights[k];
            }
            er_l *= er_gain;
            er_r *= er_gain;
            er_idx = (er_idx + 1u) % er_sz;

            // 2. Late pre-delay
            pre_buf_l[pre_idx] = tank_in_l;
            pre_buf_r[pre_idx] = tank_in_r;
            const size_t pre_r_idx = (pre_idx + pre_sz - pre_delay_samples) % pre_sz;
            const float late_in_l = std::isfinite(pre_buf_l[pre_r_idx]) ? pre_buf_l[pre_r_idx] : 0.0f;
            const float late_in_r = std::isfinite(pre_buf_r[pre_r_idx]) ? pre_buf_r[pre_r_idx] : 0.0f;
            pre_idx = (pre_idx + 1u) % pre_sz;

            // 3. 4 parallel LP-damped comb filters per channel
            float sum_l = 0.0f;
            float sum_r = 0.0f;
            for (size_t k = 0; k < 4u; ++k) {
                CombDelay& cl = combs_l[k];
                const float yl = std::isfinite(cl.buf[cl.idx]) ? cl.buf[cl.idx] : 0.0f;
                sum_l += yl;
                cl.lp = yl * one_minus_damp + cl.lp * damp;
                if (!std::isfinite(cl.lp) || std::fabs(cl.lp) < 1e-18f) cl.lp = 0.0f;
                const float nl = late_in_l + cl.lp * cl.gain;
                cl.buf[cl.idx] = (!std::isfinite(nl) || std::fabs(nl) < 1e-18f) ? 0.0f : nl;
                cl.idx = (cl.idx + 1u) % cl.buf.size();

                CombDelay& cr = combs_r[k];
                const float yr = std::isfinite(cr.buf[cr.idx]) ? cr.buf[cr.idx] : 0.0f;
                sum_r += yr;
                cr.lp = yr * one_minus_damp + cr.lp * damp;
                if (!std::isfinite(cr.lp) || std::fabs(cr.lp) < 1e-18f) cr.lp = 0.0f;
                const float nr = late_in_r + cr.lp * cr.gain;
                cr.buf[cr.idx] = (!std::isfinite(nr) || std::fabs(nr) < 1e-18f) ? 0.0f : nr;
                cr.idx = (cr.idx + 1u) % cr.buf.size();
            }

            // 4. 2 series Schroeder unity-magnitude allpass diffusers per channel
            float diff_l = sum_l * late_gain;
            float diff_r = sum_r * late_gain;
            for (size_t k = 0; k < 2u; ++k) {
                AllpassDelay& al = ap_l[k];
                const float bl = std::isfinite(al.buf[al.idx]) ? al.buf[al.idx] : 0.0f;
                const float wl = diff_l + kApG * bl;
                diff_l = bl - kApG * wl;
                al.buf[al.idx] = (!std::isfinite(wl) || std::fabs(wl) < 1e-18f) ? 0.0f : wl;
                al.idx = (al.idx + 1u) % al.buf.size();

                AllpassDelay& ar = ap_r[k];
                const float br = std::isfinite(ar.buf[ar.idx]) ? ar.buf[ar.idx] : 0.0f;
                const float wr = diff_r + kApG * br;
                diff_r = br - kApG * wr;
                ar.buf[ar.idx] = (!std::isfinite(wr) || std::fabs(wr) < 1e-18f) ? 0.0f : wr;
                ar.idx = (ar.idx + 1u) % ar.buf.size();
            }

            // 5. Room HF output LPF & sum into stereo mix
            const float raw_wet_l = er_l + diff_l;
            const float raw_wet_r = er_r + diff_r;
            out_lp_l += out_lp_alpha * (raw_wet_l - out_lp_l);
            out_lp_r += out_lp_alpha * (raw_wet_r - out_lp_r);
            if (!std::isfinite(out_lp_l) || std::fabs(out_lp_l) < 1e-18f) out_lp_l = 0.0f;
            if (!std::isfinite(out_lp_r) || std::fabs(out_lp_r) < 1e-18f) out_lp_r = 0.0f;
            const float base_l = std::isfinite(out_l[f]) ? out_l[f] : 0.0f;
            const float base_r = std::isfinite(out_r[f]) ? out_r[f] : 0.0f;
            out_l[f] = base_l + out_lp_l;
            out_r[f] = base_r + out_lp_r;
        }
    }
};

struct CaptureMixer {
    bool active = false;
    uint32_t sample_rate = 44100;
    std::vector<float> mix_l;
    std::vector<float> mix_r;
    std::vector<float> wet_in_l;
    std::vector<float> wet_in_r;
    CaptureReverbDsp reverb_dsp{};
    EnvReverbPreset active_preset{};
    std::vector<CaptureOneShot> oneshots;
    std::unordered_map<std::string, CaptureLoopChannel> loops;
    uint32_t active_voice_mix_events = 0;

    void reset(uint32_t sr, const EnvReverbPreset& preset) {
        active = true;
        sample_rate = std::max<uint32_t>(8000u, sr);
        active_preset = preset;
        mix_l.clear();
        mix_r.clear();
        wet_in_l.clear();
        wet_in_r.clear();
        oneshots.clear();
        loops.clear();
        active_voice_mix_events = 0;
        reverb_dsp.reset(sample_rate, preset);
    }

    void set_env_preset(const EnvReverbPreset& preset) {
        active_preset = preset;
        if (active) {
            reverb_dsp.configure_preset(preset);
        }
    }

    void push_oneshot(const SoundClip& clip, float gain, float pitch, float pan, float lpf_hz, float wet_gain = 0.0f) {
        const float sg = sanitize_clamp(gain, 0.0f, 4.0f, 0.0f);
        const float sw = sanitize_clamp(wet_gain, 0.0f, 4.0f, 0.0f);
        if (!active || !clip.shared_pcm || clip.shared_pcm->empty() || (sg <= 0.0005f && sw <= 0.0005f)) return;
        if (clip.wfx.wBitsPerSample != 16 || (clip.wfx.nChannels != 1 && clip.wfx.nChannels != 2)) return;
        if (oneshots.size() >= 192u) {
            // Evict quietest one-shot to remain strictly bounded
            size_t worst = 0u;
            for (size_t i = 1u; i < oneshots.size(); ++i) {
                if (oneshots[i].gain < oneshots[worst].gain) worst = i;
            }
            if (oneshots[worst].gain < sg) {
                oneshots[worst] = oneshots.back();
                oneshots.pop_back();
            } else {
                return;
            }
        }
        CaptureOneShot os{};
        os.pcm = clip.shared_pcm;
        os.sample_rate = clip.wfx.nSamplesPerSec;
        os.channels = clip.wfx.nChannels;
        os.gain = sg;
        os.wet_gain = sw;
        os.pitch = sanitize_clamp(pitch, 0.25f, 3.5f, 1.0f);
        os.pan = sanitize_clamp(pan, -1.0f, 1.0f, 0.0f);
        os.lpf_hz = sanitize_clamp(lpf_hz, 120.0f, 20000.0f, 20000.0f);
        oneshots.push_back(std::move(os));
        ++active_voice_mix_events;
    }

    void update_loop(const char* channel_id, const SoundClip* clip, bool is_on,
                     float gain, float pitch, float pan, float lpf_hz, bool looping = true, float wet_gain = 0.0f) {
        if (!active || !channel_id) return;
        const float sg = sanitize_clamp(gain, 0.0f, 4.0f, 0.0f);
        const float sw = sanitize_clamp(wet_gain, 0.0f, 4.0f, 0.0f);
        const float sp_v = sanitize_clamp(pitch, 0.25f, 3.5f, 1.0f);
        const float span = sanitize_clamp(pan, -1.0f, 1.0f, 0.0f);
        const float slpf = sanitize_clamp(lpf_hz, 120.0f, 20000.0f, 20000.0f);
        CaptureLoopChannel& ch = loops[channel_id];
        if (is_on && clip && clip->shared_pcm && !clip->shared_pcm->empty() &&
            clip->wfx.wBitsPerSample == 16 && (clip->wfx.nChannels == 1 || clip->wfx.nChannels == 2)) {
            const uint64_t h = reinterpret_cast<uintptr_t>(clip->shared_pcm.get());
            if (ch.clip_hash != h || !ch.active) {
                ch.pcm = clip->shared_pcm;
                ch.sample_rate = clip->wfx.nSamplesPerSec;
                ch.channels = clip->wfx.nChannels;
                ch.clip_hash = h;
                ch.src_pos = 0.0;
                if (!ch.active) {
                    ch.cur_gain = sg;
                    ch.cur_wet_gain = sw;
                    ch.cur_pitch = sp_v;
                    ch.cur_pan = span;
                    ch.cur_lpf_hz = slpf;
                    ++active_voice_mix_events;
                }
            }
            ch.active = true;
            ch.looping = looping;
            ch.tgt_gain = sg;
            ch.tgt_wet_gain = sw;
            ch.tgt_pitch = sp_v;
            ch.tgt_pan = span;
            ch.tgt_lpf_hz = slpf;
        } else {
            ch.tgt_gain = 0.0f;
            ch.tgt_wet_gain = 0.0f;
            if (ch.cur_gain < 0.002f) {
                ch.active = false;
                ch.cur_gain = 0.0f;
                ch.cur_wet_gain = 0.0f;
            }
        }
    }

    bool is_loop_still_active(const char* channel_id) const {
        if (!active || !channel_id) return false;
        auto it = loops.find(channel_id);
        return (it != loops.end()) && it->second.active;
    }

    void advance(float dt_sec, bool muted) {
        if (!active || !std::isfinite(dt_sec) || dt_sec <= 0.0f) return;
        const float clamped_dt = sanitize_clamp(dt_sec, 0.0005f, 2.0f, 0.016f);
        const size_t n_frames = static_cast<size_t>(std::max(1.0f, std::round(clamped_dt * static_cast<float>(sample_rate))));
        const size_t start_idx = mix_l.size();
        mix_l.resize(start_idx + n_frames, 0.0f);
        mix_r.resize(start_idx + n_frames, 0.0f);
        if (muted) return;

        wet_in_l.assign(n_frames, 0.0f);
        wet_in_r.assign(n_frames, 0.0f);

        const float out_sr = static_cast<float>(sample_rate);
        const float inv_n = 1.0f / static_cast<float>(n_frames);

        // Mix all one-shots
        for (size_t oi = 0; oi < oneshots.size(); ) {
            CaptureOneShot& os = oneshots[oi];
            const size_t bytes_per_frame = static_cast<size_t>(os.channels) * 2u;
            const size_t total_frames = (os.pcm && bytes_per_frame > 0u) ? (os.pcm->size() / bytes_per_frame) : 0u;
            if (total_frames == 0u) {
                os = std::move(oneshots.back());
                oneshots.pop_back();
                continue;
            }
            const int16_t* s16 = reinterpret_cast<const int16_t*>(os.pcm->data());
            const double step = static_cast<double>(os.pitch) * static_cast<double>(os.sample_rate) / static_cast<double>(out_sr);
            const float pl = std::cos((os.pan + 1.0f) * 0.25f * kPi);
            const float pr = std::sin((os.pan + 1.0f) * 0.25f * kPi);
            const float w_pan = os.pan * 0.65f;
            const float wpl = std::cos((w_pan + 1.0f) * 0.25f * kPi);
            const float wpr = std::sin((w_pan + 1.0f) * 0.25f * kPi);
            const bool use_lpf = (os.lpf_hz < 19000.0f);
            const float alpha = use_lpf ? (1.0f - std::exp(-kTwoPi * clamp_val(os.lpf_hz, 120.0f, out_sr * 0.45f) / out_sr)) : 1.0f;

            bool finished = false;
            for (size_t f = 0; f < n_frames; ++f) {
                if (os.src_pos >= static_cast<double>(total_frames)) {
                    finished = true;
                    break;
                }
                const size_t i0 = static_cast<size_t>(os.src_pos);
                const size_t i1 = std::min(i0 + 1u, total_frames - 1u);
                const float frac = static_cast<float>(os.src_pos - static_cast<double>(i0));
                float raw_l = 0.0f, raw_r = 0.0f;
                if (os.channels == 1u) {
                    const float a = static_cast<float>(s16[i0]) / 32768.0f;
                    const float b = static_cast<float>(s16[i1]) / 32768.0f;
                    raw_l = raw_r = lerp(a, b, frac);
                } else {
                    const float al = static_cast<float>(s16[i0 * 2u]) / 32768.0f;
                    const float bl = static_cast<float>(s16[i1 * 2u]) / 32768.0f;
                    const float ar = static_cast<float>(s16[i0 * 2u + 1u]) / 32768.0f;
                    const float br = static_cast<float>(s16[i1 * 2u + 1u]) / 32768.0f;
                    raw_l = lerp(al, bl, frac);
                    raw_r = lerp(ar, br, frac);
                }
                float sl = raw_l, sr_v = raw_r;
                if (use_lpf) {
                    os.lpf_l += alpha * (sl - os.lpf_l);
                    os.lpf_r += alpha * (sr_v - os.lpf_r);
                    sl = os.lpf_l;
                    sr_v = os.lpf_r;
                }
                mix_l[start_idx + f] += sl * pl * os.gain;
                mix_r[start_idx + f] += sr_v * pr * os.gain;
                if (os.wet_gain > 0.0005f) {
                    // Diffuse wet path keeps softer room HF response than direct wall-occluded path
                    const float wl = lerp(raw_l, sl, 0.45f);
                    const float wr = lerp(raw_r, sr_v, 0.45f);
                    wet_in_l[f] += wl * wpl * os.wet_gain;
                    wet_in_r[f] += wr * wpr * os.wet_gain;
                }
                os.src_pos += step;
            }
            if (finished || os.src_pos >= static_cast<double>(total_frames)) {
                os = std::move(oneshots.back());
                oneshots.pop_back();
            } else {
                ++oi;
            }
        }

        // Mix all persistent & non-looping dedicated channels
        for (auto& kv : loops) {
            CaptureLoopChannel& ch = kv.second;
            if (!ch.active || !ch.pcm) continue;
            const size_t bytes_per_frame = static_cast<size_t>(ch.channels) * 2u;
            const size_t total_frames = (bytes_per_frame > 0u) ? (ch.pcm->size() / bytes_per_frame) : 0u;
            if (total_frames == 0u) {
                ch.active = false;
                continue;
            }
            const int16_t* s16 = reinterpret_cast<const int16_t*>(ch.pcm->data());
            const float g0 = ch.cur_gain;
            const float g1 = ch.tgt_gain;
            const float wg0 = ch.cur_wet_gain;
            const float wg1 = ch.tgt_wet_gain;
            const float p0 = ch.cur_pitch;
            const float p1 = ch.tgt_pitch;
            const float pan0 = ch.cur_pan;
            const float pan1 = ch.tgt_pan;
            const float lpf0 = ch.cur_lpf_hz;
            const float lpf1 = ch.tgt_lpf_hz;

            for (size_t f = 0; f < n_frames; ++f) {
                const float u = static_cast<float>(f + 1u) * inv_n;
                const float g = lerp(g0, g1, u);
                const float wg = lerp(wg0, wg1, u);
                const float p = lerp(p0, p1, u);
                const float pan = lerp(pan0, pan1, u);
                const float lpf_hz = lerp(lpf0, lpf1, u);
                if (!ch.looping && ch.src_pos >= static_cast<double>(total_frames)) {
                    ch.active = false;
                    break;
                }
                const size_t i0 = static_cast<size_t>(ch.src_pos) % total_frames;
                const size_t i1 = ch.looping ? ((i0 + 1u) % total_frames) : std::min(i0 + 1u, total_frames - 1u);
                const float frac = static_cast<float>(ch.src_pos - std::floor(ch.src_pos));
                float raw_l = 0.0f, raw_r = 0.0f;
                if (ch.channels == 1u) {
                    const float a = static_cast<float>(s16[i0]) / 32768.0f;
                    const float b = static_cast<float>(s16[i1]) / 32768.0f;
                    raw_l = raw_r = lerp(a, b, frac);
                } else {
                    const float al = static_cast<float>(s16[i0 * 2u]) / 32768.0f;
                    const float bl = static_cast<float>(s16[i1 * 2u]) / 32768.0f;
                    const float ar = static_cast<float>(s16[i0 * 2u + 1u]) / 32768.0f;
                    const float br = static_cast<float>(s16[i1 * 2u + 1u]) / 32768.0f;
                    raw_l = lerp(al, bl, frac);
                    raw_r = lerp(ar, br, frac);
                }
                float sl = raw_l, sr_v = raw_r;
                if (lpf_hz < 19000.0f) {
                    const float alpha = 1.0f - std::exp(-kTwoPi * clamp_val(lpf_hz, 120.0f, out_sr * 0.45f) / out_sr);
                    ch.lpf_l += alpha * (sl - ch.lpf_l);
                    ch.lpf_r += alpha * (sr_v - ch.lpf_r);
                    sl = ch.lpf_l;
                    sr_v = ch.lpf_r;
                }
                if (g > 0.0005f || wg > 0.0005f) {
                    const float pl = std::cos((pan + 1.0f) * 0.25f * kPi);
                    const float pr = std::sin((pan + 1.0f) * 0.25f * kPi);
                    mix_l[start_idx + f] += sl * pl * g;
                    mix_r[start_idx + f] += sr_v * pr * g;
                    if (wg > 0.0005f) {
                        const float wl = lerp(raw_l, sl, 0.45f);
                        const float wr = lerp(raw_r, sr_v, 0.45f);
                        wet_in_l[f] += wl * pl * wg;
                        wet_in_r[f] += wr * pr * wg;
                    }
                }
                const double step = static_cast<double>(p) * static_cast<double>(ch.sample_rate) / static_cast<double>(out_sr);
                ch.src_pos += step;
                if (ch.looping) {
                    const double tf = static_cast<double>(total_frames);
                    if (ch.src_pos >= tf) ch.src_pos = std::fmod(ch.src_pos, tf);
                }
            }
            ch.cur_gain = g1;
            ch.cur_wet_gain = wg1;
            ch.cur_pitch = p1;
            ch.cur_pan = pan1;
            ch.cur_lpf_hz = lpf1;
            if (ch.tgt_gain <= 0.0005f && ch.cur_gain <= 0.002f) {
                ch.active = false;
                ch.cur_gain = 0.0f;
                ch.cur_wet_gain = 0.0f;
            }
        }

        // R1.5: Environmental stereo reverb bus summed pre-limiter (preserves decay tail across silent frames)
        reverb_dsp.process_block(wet_in_l.data(), wet_in_r.data(),
                                 mix_l.data() + start_idx, mix_r.data() + start_idx, n_frames);

        // Turncoat HDR soft-knee headroom limiter on mixed output block (zero hard clipping!)
        auto hdr_limit = [](float x) -> float {
            if (!std::isfinite(x)) return 0.0f;
            const float ax = std::fabs(x);
            if (ax <= 0.80f) return x;
            const float excess = ax - 0.80f;
            const float comp = 0.80f + 0.17f * std::tanh(excess / 0.35f);
            return (x >= 0.0f) ? comp : -comp;
        };
        for (size_t f = 0; f < n_frames; ++f) {
            mix_l[start_idx + f] = hdr_limit(mix_l[start_idx + f]);
            mix_r[start_idx + f] = hdr_limit(mix_r[start_idx + f]);
        }
    }
};

struct CaptureRegistryEntry {
    CaptureMixer* capture = nullptr;
    std::mutex* capture_mtx = nullptr;
    void* impl_opaque = nullptr;
    void (*start_fn)(void*, uint32_t) = nullptr;
    void (*advance_fn)(void*, float) = nullptr;
    bool (*has_clip_fn)(void*, const char*, bool) = nullptr;
    bool (*write_report_fn)(void*, const char*) = nullptr;
};

std::mutex& engine_registry_mutex() {
    static std::mutex m;
    return m;
}

std::unordered_map<const AudioEngine*, CaptureRegistryEntry>& engine_registry() {
    static std::unordered_map<const AudioEngine*, CaptureRegistryEntry> reg;
    return reg;
}

} // namespace

struct AudioEngine::Impl {
    static void start_capture_cb(void* ctx, uint32_t sample_rate) {
        auto* self = static_cast<Impl*>(ctx);
        if (!self) return;
        std::lock_guard<std::mutex> lk(self->state_mtx);
        self->tc_out.Stop();
        if (self->tc && self->master) self->master->SetVolume(0.0f); // what is written to the file is not played as well
        self->reset_for_capture(sample_rate);
    }

    static void advance_capture_cb(void* ctx, float dt_sec) {
        auto* self = static_cast<Impl*>(ctx);
        if (!self) return;
        std::lock_guard<std::mutex> lk(self->state_mtx);
        self->last_step_dt = sanitize_clamp(dt_sec, 0.001f, 0.25f, 0.016f);
        self->tick_channels();
        {
            std::lock_guard<std::mutex> cap_lk(self->capture_mtx);
            const size_t from = self->capture.mix_l.size();
            self->capture.advance(dt_sec, self->master_volume <= 0.0001f);
            self->capture_tc(from);
        }
    }

    static bool has_clip_cb(void* ctx, const char* key, bool require_non_proc) {
        auto* self = static_cast<Impl*>(ctx);
        if (!self || !key || !*key) return false;
        std::lock_guard<std::mutex> lk(self->state_mtx);
        return self->has_clip_entry(key, require_non_proc);
    }

    static bool write_report_cb(void* ctx, const char* out_md_path) {
        auto* self = static_cast<Impl*>(ctx);
        if (!self || !out_md_path || !*out_md_path) return false;
        std::lock_guard<std::mutex> lk(self->state_mtx);
        return self->write_coverage_report_locked(out_md_path);
    }
    mutable std::mutex state_mtx;
    mutable std::mutex capture_mtx;

    // Operation Metro with TC's own sounds; null on every other level.
    std::unique_ptr<TcMetroAudio> tc;
    AudioEngine::GroundQueryFn ground_query;
    AudioEngine::WayRoundQueryFn way_round_query;
    TcAudioOutput tc_out;
    std::unique_ptr<TcSoundDemo> tc_demo;
    std::ofstream tc_log;
    std::string tc_part;
    std::vector<AudioEvent> tc_rest;       // events TC has no sound for
    double tc_ms = 0.0, tc_ms_most = 0.0; // what choosing the sounds costs the game's own thread
    uint32_t tc_frames = 0u;
    std::vector<float> tc_mix;
    struct { float music = 0.7f, speech = 0.7f; int speakers = 2; bool around = false, lifts = true; } tc_options;
    std::future<std::array<WavSoundData, 3>> menu_sounds;
    bool menu_sounds_read = false;

    // TC's menu on a map that does not play TC's sounds. The first one asked for has them read, and is not heard itself.
    void play_menu_sound(size_t which) {
        static constexpr const char* kClips[] = {"tc_menu_highlight", "tc_menu_select", "tc_menu_page"};
        if (!initialized && !capture.active) return;
        if (!menu_sounds_read) {
            if (!menu_sounds.valid()) menu_sounds = std::async(std::launch::async, RenderTcMenuSounds);
            if (menu_sounds.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
            const std::array<WavSoundData, 3> read = menu_sounds.get();
            for (size_t i = 0u; i < read.size(); ++i) load_clip(kClips[i], read[i], 0u, true);
            menu_sounds_read = true;
        }
        play_one_shot_filtered(kClips[which], 0.7f, 1.0f, 0.0f, 20000.0f, VoicePriority::Critical1P); // as loud as on the maps of TC
    }

    void leave_tc() {
        tc_out.Stop();
        tc_demo.reset();
        tc.reset();
    }

    // With the state lock held. False when the map has no sounds of TC or there is no TC.
    bool enter_tc(const std::string& map_name, const LoadedLevel* level = nullptr) {
        const bool borrowed = level && level->tc_rules; // a level of TC2
        if (!borrowed && !IsTcMap("", map_name)) return false;
        if (tc && _stricmp(map_name.c_str(), tc->Map().c_str()) != 0) leave_tc(); // another of its maps
        if (!tc) {
            if (menu_sounds.valid()) menu_sounds.wait();        // both may have to write the same index
            tc = borrowed ? TcMetroAudio::CreateOutdoors(map_name, level->air_from, level->in_town, true) : TcMetroAudio::Create(map_name, true);
            if (tc) tc->Runtime().EnableTrace(tc_log.is_open());
        }
        apply_tc_options();
        return tc != nullptr;
    }
    void apply_tc_options() {
        if (!tc) return;
        tc->SetVolume(1.0f, tc_options.music, tc_options.speech);
        tc->SetSpeakers(tc_options.speakers, tc_options.around);
        tc->SetLiftMusic(tc_options.lifts);
    }

    // Mixes what the recording to a file has just grown by. Both locks are held.
    void capture_tc(size_t from) {
        if (!tc || !capture.active || master_volume <= 0.0001f || capture.mix_l.size() <= from) return;
        const size_t n = capture.mix_l.size() - from;
        tc_mix.assign(n * 2u, 0.0f);
        tc->Flush();
        tc->Render(tc_mix.data(), static_cast<int>(n), static_cast<int>(capture.sample_rate));
        // Changing the rate can overshoot a little.
        const auto fit = [](float v) { const float a = std::fabs(v); return a <= 0.9f ? v : std::copysign(0.9f + 0.09f * std::tanh((a - 0.9f) / 0.09f), v); };
        for (size_t i = 0; i < n; ++i) {
            capture.mix_l[from + i] = fit(capture.mix_l[from + i] + tc_mix[2u * i]);
            capture.mix_r[from + i] = fit(capture.mix_r[from + i] + tc_mix[2u * i + 1u]);
        }
    }

    bool initialized = false;
    bool com_initialized = false;
    IXAudio2* xaudio = nullptr;
    IXAudio2MasteringVoice* master = nullptr;
    IXAudio2SubmixVoice* reverb_submix = nullptr;
    uint32_t master_channels = 2;
    uint32_t reverb_channels = 2;
    uint32_t reverb_sample_rate = 44100u;
    float master_volume = 0.80f;
    AudioEnvZone env_zone = AudioEnvZone::Open;
    AudioEnvZone last_frame_env_zone = AudioEnvZone::Open;

    // R1.5: Thread-safe Geometry Acoustic Occlusion Hook & Spatial Cache
    struct OcclusionCacheEntry {
        int32_t lx = 0, ly = 0, lz = 0;
        int32_t sx = 0, sy = 0, sz = 0;
        uint32_t epoch = 0u;
        float timestamp_sec = -100.0f;
        float value = 1.0f;
        bool valid = false;
    };
    OcclusionQueryFn occlusion_query;
    mutable std::mutex occlusion_mtx;
    mutable std::mutex occlusion_cache_mtx;
    uint32_t occlusion_cache_epoch = 1u;
    std::vector<OcclusionCacheEntry> occlusion_cache;
    size_t occlusion_cache_cursor = 0u;
    static constexpr size_t kOcclusionCacheSize = 128u;
    static constexpr uint32_t kMaxOcclusionRaysPerFrame = 16u;
    static constexpr double kMaxOcclusionBudgetMs = 0.85;

    // 3D Spatial Listener state
    Vec3 listener_pos{ 0.0f, 0.0f, 0.0f };
    Vec3 listener_fwd{ 0.0f, 0.0f, 1.0f };
    Vec3 listener_right{ 1.0f, 0.0f, 0.0f };
    Vec3 listener_vel{ 0.0f, 0.0f, 0.0f };
    Vec3 wind_vel{ 7.794f, 0.0f, 4.500f }; // Sprint 23: Prevailing wind velocity (m/s)
    float current_time_sec = 0.0f;
    std::vector<DelayedAcousticEvent> delayed_queue;
    static constexpr size_t kMaxDelayedEvents = 128;

    std::unordered_map<std::string, SoundClip> clips;
    std::vector<ActiveVoice> voice_pool;
    static constexpr size_t kMaxVoices = 96;
    static constexpr size_t kMaxWorldVoices = 76; // Reserves 20 voices exclusively for Critical1P + PlayerVital (NEVER starved!)
    uint64_t next_voice_seq = 1u;
    float hdr_duck_until_sec = -1.0f; // Sprint 53: Turncoat HDR Focus Ducking on PlayerVital hit/kill impacts!

    // Dedicated Helicopter Rotor Channel (cockpit OR 3D Doppler flyby!)
    IXAudio2SourceVoice* heli_voice = nullptr;
    std::string heli_clip_key; // Sprint 29: Active per-chopper rotor clip key ("stealth_heli_rotor" / "apache_rotor" / "blackhawk_rotor" / "hind_rotor")
    bool heli_playing = false;
    float heli_current_vol = 0.0f;
    float heli_current_pan = 0.0f;
    float heli_current_pitch = 1.0f;
    std::unordered_map<int32_t, Vec3> prev_heli_pos;

    // Sprint 11: Dedicated Fighter Jet Turbine / Afterburner Channel (cockpit OR 3D Doppler flyby!)
    IXAudio2SourceVoice* jet_voice = nullptr;
    std::string jet_clip_key;
    bool jet_playing = false;
    float jet_current_vol = 0.0f;
    float jet_current_pan = 0.0f;
    float jet_current_pitch = 0.78f;
    float jet_current_lpf_hz = 20000.0f;
    std::unordered_map<int32_t, Vec3> prev_jet_pos;
    bool jet_engine_explicit_override = false;
    bool prev_in_jet = false;
    float jet_startup_cd = 0.0f;

    // M4 (F16): Dedicated TC Multi-Layer Vehicle, Cockpit, Turret & Boat Channels
    LoopVoiceChannel heli_engine_ch{};
    LoopVoiceChannel heli_cockpit_ch{};
    LoopVoiceChannel jet_turbine_ch{};
    LoopVoiceChannel jet_cockpit_ch{};
    LoopVoiceChannel jet_ab_ch{};
    LoopVoiceChannel ground_ext_ch{};
    LoopVoiceChannel ground_int_ch{};
    LoopVoiceChannel ground_3p_ch{};
    LoopVoiceChannel boat_ch{};
    LoopVoiceChannel turret_ch{};
    LoopVoiceChannel env_bed_ch{};
    LoopVoiceChannel dpv_loaded_ch{};
    LoopVoiceChannel veh_wheels_ch{};
    std::unordered_map<int32_t, std::pair<float, float>> prev_turret_angles;
    std::unordered_map<int32_t, Vec3> prev_ground_pos;
    float turret_omega_smooth = 0.0f;
    std::vector<float> pending_tank_reload_timers;

    struct PendingCasingTimer {
        float delay_sec = 0.0f;
        std::string clip_key;
        float vol = 0.22f;
        float pan = 0.25f;
        bool is_casing = true;
    };
    std::vector<PendingCasingTimer> pending_casing_timers;
    float casing_cd = 0.0f;
    float amb_wind_cd = 3.5f;
    float dpv_passby_cd = 0.0f;
    float wep_tail_1p_cd = 0.0f;
    float loop_occ_jet = 1.0f;
    float loop_occ_heli = 1.0f;
    float loop_occ_ground = 1.0f;
    float loop_occ_boat = 1.0f;
    float loop_occ_fire = 1.0f;
    bool jet_has_reverb_send = false;
    bool heli_has_reverb_send = false;
    bool fire_has_reverb_send = false;

    // M4 (F16.2 + F16.3): Reload Edge, Ambient Explosion, Tactical VO & Capture State
    float prev_reload_progress = 0.0f;
    float last_manual_reload_time = -10.0f;
    float amb_exp_cd = 1.2f;
    uint32_t amb_exp_rng = 0xA3B1024u;
    uint8_t last_player_team = 1u;
    float prev_spot_banner_timer = 0.0f;
    std::vector<int32_t> prev_cp_owners;
    float vo_spot_cd = 0.0f;
    float vo_obj_cd = 0.0f;
    float vo_grenade_cd = 0.0f;
    float vo_medic_cd = 0.0f;
    float vo_ammo_cd = 0.0f;
    float vo_reload_cd = 0.0f;
    float vo_ticket_cd = 0.0f;
    float last_step_dt = 0.016f;
    CaptureMixer capture{};

    // Sprint 11: Dedicated Parachute Canopy Wind Rush Channel
    IXAudio2SourceVoice* chute_voice = nullptr;
    bool chute_playing = false;
    float chute_current_vol = 0.0f;
    float chute_current_pitch = 1.0f;

    // Dedicated Looping Music Channel (smooth fade in/out)
    IXAudio2SourceVoice* music_voice = nullptr;
    std::string music_track_name;
    bool music_playing = false;
    bool music_stopping = false;
    float music_current_vol = 0.0f;
    float music_target_vol = 0.0f;

    // Dedicated Non-Overlapping Radio Callout Channel + FIFO Queue
    IXAudio2SourceVoice* radio_voice = nullptr;
    bool radio_playing = false;
    std::string radio_active_name;
    std::deque<QueuedRadio> radio_queue;

    // Dedicated Dynamic 4,000-Soldier Ambient War Roar Channel
    IXAudio2SourceVoice* roar_voice = nullptr;
    bool roar_playing = false;
    float roar_current_vol = 0.0f;
    float roar_target_vol = 0.0f;

    // Sprint 27: Dedicated TC Low-Health Cardiac Heartbeat Loop Channel
    IXAudio2SourceVoice* heartbeat_voice = nullptr;
    bool heartbeat_playing = false;

    // Sprint 55: Round-robin variation selector for multi-variation TC impact/weapon banks
    // (player_hit_bullet_0..5, player_hit_body_0..5, player_hit_head_0..2, player_hit_sniper_0..2,
    //  player_hit_blast_0..2, veh_hull_hit_0..3, veh_armor_hit_0..2, hitmarker_0..2)
    std::unordered_map<std::string, uint32_t> variation_rr;

    // World voices playing now, each counted less the longer it has been fading out. Shots last up to a second
    // but are loud only at the start; counting tails in full would turn a nearby enemy down in a big fight.
    float world_crowd = 0.0f;

    bool has_non_procedural_clip(const std::string& name) const {
        auto it = clips.find(name);
        return it != clips.end() && !it->second.is_procedural && !it->second.pcm.empty();
    }

    bool has_clip_entry(const std::string& name, bool require_non_procedural) const {
        if (name.empty()) return false;
        auto check_one = [&](const std::string& k) -> bool {
            auto it = clips.find(k);
            if (it == clips.end() || it->second.pcm.empty()) return false;
            return !require_non_procedural || !it->second.is_procedural;
        };
        if (check_one(name)) return true;
        if (check_one(name + "_0")) return true;
        return false;
    }

    // Checks candidates in priority order: first pass requires non-procedural TC/real PCM,
    // second pass accepts any loaded clip (including procedural fallback).
    std::string pick_first_loaded_clip(std::initializer_list<const char*> candidates, bool* out_non_procedural = nullptr) const {
        for (const char* cand : candidates) {
            if (cand && *cand && has_clip_entry(cand, true)) {
                if (out_non_procedural) *out_non_procedural = true;
                return cand;
            }
        }
        for (const char* cand : candidates) {
            if (cand && *cand && has_clip_entry(cand, false)) {
                if (out_non_procedural) *out_non_procedural = false;
                return cand;
            }
        }
        if (out_non_procedural) *out_non_procedural = false;
        return {};
    }

    // The clip for one shot. A barrel attachment has a clip of its own for every gun, and so do the player's
    // own shots under a roof: TC plays the noise of the room along with the gun.
    std::string pick_weapon_fire_clip(const WeaponAudioKeySpec& ws, bool silenced, bool heavy_barrel, bool indoors,
                                      bool* out_exact) const {
        const char* key = silenced ? ws.suppressed : ((heavy_barrel && *ws.heavy) ? ws.heavy : ws.fire);
        if (indoors && *key) {
            const std::string indoor_key = std::string(key) + "_in";
            if (has_clip_entry(indoor_key, true)) {
                if (out_exact) *out_exact = true;
                return indoor_key;
            }
        }
        if (silenced) {
            return pick_first_loaded_clip({ ws.suppressed, ws.suppressed_alt, ws.fallback_suppressed, ws.fallback_fire }, out_exact);
        }
        return pick_first_loaded_clip({ key, ws.fire, ws.fire_alt, ws.fallback_fire }, out_exact);
    }

    struct ClipMetric {
        bool found = false;
        bool non_procedural = false;
        std::string resolved_key;
        uint64_t samples = 0u;
        double duration_sec = 0.0;
    };

    ClipMetric inspect_clip_candidates(std::initializer_list<const char*> candidates) const {
        ClipMetric m{};
        for (int pass = 0; pass < 2; ++pass) {
            const bool req_np = (pass == 0);
            for (const char* cand : candidates) {
                if (!cand || !*cand) continue;
                auto eval_key = [&](const std::string& k) -> bool {
                    auto it = clips.find(k);
                    if (it == clips.end() || it->second.pcm.empty()) return false;
                    if (req_np && it->second.is_procedural) return false;
                    const SoundClip& c = it->second;
                    const uint32_t block = (c.wfx.nBlockAlign > 0u)
                        ? static_cast<uint32_t>(c.wfx.nBlockAlign)
                        : std::max<uint32_t>(1u, (static_cast<uint32_t>(c.wfx.nChannels) * c.wfx.wBitsPerSample) / 8u);
                    const uint64_t frames = static_cast<uint64_t>(c.pcm.size()) / std::max<uint32_t>(1u, block);
                    const double dur = (c.wfx.nSamplesPerSec > 0u)
                        ? (static_cast<double>(frames) / static_cast<double>(c.wfx.nSamplesPerSec))
                        : 0.0;
                    m.found = true;
                    m.non_procedural = !c.is_procedural;
                    m.resolved_key = k;
                    m.samples = frames;
                    m.duration_sec = dur;
                    return true;
                };
                if (eval_key(cand)) return m;
                if (eval_key(std::string(cand) + "_0")) return m;
            }
        }
        return m;
    }

    bool write_coverage_report_locked(const char* out_md_path) const {
        if (!out_md_path || !*out_md_path) return false;
        std::error_code ec;
        const std::filesystem::path p(out_md_path);
        if (p.has_parent_path()) {
            std::filesystem::create_directories(p.parent_path(), ec);
        }

        enum class CoverageStatus : uint8_t {
            Fallback = 0u,
            Partial1To1 = 1u,
            Exact1To1 = 2u
        };
        struct AuditRow {
            std::string item;
            std::string col_fire;
            std::string col_supp;
            std::string col_heavy;
            std::string col_dist;
            std::string col_reload;
            std::string col_equip;
            std::string col_samples;
            CoverageStatus status = CoverageStatus::Fallback;
        };

        auto status_label = [](CoverageStatus s) -> const char* {
            switch (s) {
                case CoverageStatus::Exact1To1:   return "EXACT_1TO1";
                case CoverageStatus::Partial1To1: return "PARTIAL_1TO1";
                default:                          return "FALLBACK";
            }
        };

        const bool has_shared_tc_deploy =
            has_clip_entry("equip_m4a1", true) || has_clip_entry("equip_ak74m", true);

        auto fmt_cell = [](const ClipMetric& m, const char* fallback_label) -> std::string {
            if (m.found && m.non_procedural) {
                return "`" + m.resolved_key + "`";
            }
            if (fallback_label && *fallback_label) {
                return std::string("FALLBACK (`") + fallback_label + "`)";
            }
            return "N/A";
        };

        auto accum_unique = [](const ClipMetric& m, std::unordered_map<std::string, std::pair<uint64_t, double>>& seen) {
            if (m.found && m.non_procedural && !m.resolved_key.empty()) {
                seen.try_emplace(m.resolved_key, std::make_pair(m.samples, m.duration_sec));
            }
        };

        std::vector<AuditRow> rows;
        rows.reserve(64u);

        // 1. All Weapons: 10 Core + 6 Engineer Carbines/PDWs + Knife + 20 B2K/CQ
        for (const auto& ws : kWeaponAudioSpecs) {
            std::unordered_map<std::string, std::pair<uint64_t, double>> uniq;
            const ClipMetric m_fire = inspect_clip_candidates({ ws.fire, ws.fire_alt });
            const ClipMetric m_supp = ws.has_suppressor
                ? inspect_clip_candidates({ ws.suppressed, ws.suppressed_alt })
                : ClipMetric{};
            const ClipMetric m_heavy = *ws.heavy ? inspect_clip_candidates({ ws.heavy }) : ClipMetric{};
            const ClipMetric m_dist = (ws.distant && *ws.distant)
                ? inspect_clip_candidates({ ws.distant, ws.distant_alt })
                : ClipMetric{};
            const ClipMetric m_rshort = (ws.reload_short && *ws.reload_short)
                ? inspect_clip_candidates({ ws.reload_short, ws.reload_short_alt, ws.legacy_reload })
                : ClipMetric{};
            const ClipMetric m_rlong = (ws.reload_long && *ws.reload_long)
                ? inspect_clip_candidates({ ws.reload_long, ws.reload_long_alt, ws.legacy_reload })
                : ClipMetric{};
            const ClipMetric m_rbolt = (ws.has_bolt && ws.reload_bolt && *ws.reload_bolt)
                ? inspect_clip_candidates({ ws.reload_bolt, ws.reload_bolt_alt })
                : ClipMetric{};
            const ClipMetric m_equip = inspect_clip_candidates({ ws.equip, ws.equip_alt });

            accum_unique(m_fire, uniq);
            accum_unique(m_supp, uniq);
            accum_unique(m_heavy, uniq);
            accum_unique(m_dist, uniq);
            accum_unique(m_rshort, uniq);
            accum_unique(m_rlong, uniq);
            accum_unique(m_rbolt, uniq);
            accum_unique(m_equip, uniq);

            uint64_t tot_samples = 0u;
            double tot_dur = 0.0;
            for (const auto& kv : uniq) {
                tot_samples += kv.second.first;
                tot_dur += kv.second.second;
            }

            AuditRow row{};
            row.item = ws.display_name;
            row.col_fire = fmt_cell(m_fire, ws.fallback_fire);
            if (!ws.has_suppressor) {
                row.col_supp = "N/A (Unsuppressed)";
            } else {
                row.col_supp = fmt_cell(m_supp, ws.fallback_suppressed);
            }
            row.col_heavy = *ws.heavy ? fmt_cell(m_heavy, ws.fallback_fire) : "N/A (No Barrel Slot)";
            if (!(ws.distant && *ws.distant)) {
                row.col_dist = "N/A (Melee)";
            } else {
                row.col_dist = fmt_cell(m_dist, ws.fallback_distant);
            }

            const bool is_knife = (std::strcmp(ws.id, "knife") == 0);
            const bool is_b2k_cq = (std::strncmp(ws.id, "xp1_", 4) == 0 || std::strncmp(ws.id, "xp2_", 4) == 0);
            const bool fire_ok = (m_fire.found && m_fire.non_procedural);
            const bool supp_ok = !ws.has_suppressor || (m_supp.found && m_supp.non_procedural);
            const bool heavy_ok = !*ws.heavy || (m_heavy.found && m_heavy.non_procedural);
            const bool dist_ok = !(ws.distant && *ws.distant) || (m_dist.found && m_dist.non_procedural);
            const bool equip_dedicated_ok = (m_equip.found && m_equip.non_procedural);
            const bool equip_ok = equip_dedicated_ok || (is_b2k_cq && has_shared_tc_deploy);

            if (equip_dedicated_ok) {
                row.col_equip = "`" + m_equip.resolved_key + "`";
            } else if (is_b2k_cq && has_shared_tc_deploy) {
                row.col_equip = "N/A (Shared TC generic_deploy_wave)";
            } else {
                row.col_equip = fmt_cell(m_equip, "pistol_deploy");
            }

            if (is_knife) {
                row.col_reload = "N/A (Melee)";
                if (fire_ok && equip_ok) {
                    row.status = CoverageStatus::Exact1To1;
                } else if (fire_ok || equip_dedicated_ok) {
                    row.status = CoverageStatus::Partial1To1;
                } else {
                    row.status = CoverageStatus::Fallback;
                }
            } else {
                const std::string s_short = fmt_cell(m_rshort, "reload");
                const std::string s_long  = fmt_cell(m_rlong, "reload");
                row.col_reload = (s_short == s_long) ? s_long : (s_short + " / " + s_long);
                if (ws.has_bolt) {
                    row.col_reload += " / " + fmt_cell(m_rbolt, "reload_sniper");
                }
                const bool rel_short_ok = (m_rshort.found && m_rshort.non_procedural);
                const bool rel_long_ok  = (m_rlong.found && m_rlong.non_procedural);
                const bool bolt_ok      = !ws.has_bolt || (m_rbolt.found && m_rbolt.non_procedural);
                const bool all_ok = fire_ok && supp_ok && heavy_ok && dist_ok && rel_short_ok && rel_long_ok && bolt_ok && equip_ok;
                const bool any_ok = fire_ok ||
                                    (ws.has_suppressor && m_supp.found && m_supp.non_procedural) ||
                                    ((ws.distant && *ws.distant) && m_dist.found && m_dist.non_procedural) ||
                                    rel_short_ok || rel_long_ok ||
                                    (ws.has_bolt && m_rbolt.found && m_rbolt.non_procedural) ||
                                    equip_dedicated_ok;
                if (all_ok) {
                    row.status = CoverageStatus::Exact1To1;
                } else if (any_ok) {
                    row.status = CoverageStatus::Partial1To1;
                } else {
                    row.status = CoverageStatus::Fallback;
                }
            }

            char sbuf[96]{};
            std::snprintf(sbuf, sizeof(sbuf), "%llu samples (%.2fs)",
                          static_cast<unsigned long long>(tot_samples), tot_dur);
            row.col_samples = sbuf;
            rows.push_back(std::move(row));
        }

        // 2. All Kit Gadgets + Frag Grenade
        struct GadgetAuditDef {
            const char* name;
            std::initializer_list<const char*> deploy_keys;
            std::initializer_list<const char*> action_keys;
            std::initializer_list<const char*> aux_keys;
            const char* fallback_label;
        };
        const GadgetAuditDef kGadgetAudits[] = {
            { "AtLauncher (SMAW / RPG-7)",
              { "equip_smaw", "equip_rpg7", "gadget_at_launcher_deploy" },
              { "gadget_smaw_fire", "gadget_rpg7_fire", "wep_smaw_fire", "wep_rpg7_fire", "rocket" },
              { "gadget_smaw_reload", "gadget_rpg7_reload", "reload_smaw_long", "reload_rpg7_long" },
              "rocket / reload_at" },
            { "RepairTorch",
              { "gadget_repairtool_activate", "repair_torch_hiss", "gadget_repairtool_deploy" },
              { "gadget_repairtool_repair", "gadget_repairtool_sabotage", "gadget_repairtool_activate", "repair_torch_hiss" },
              { "gadget_repairtool_idle", "repair_torch_idle" },
              "airfield_repair" },
            { "AtMine (M15 AT Mine)",
              { "gadget_at_mine_deploy", "at_mine_plant" },
              { "gadget_at_mine_deploy", "gadget_at_mine_plant", "at_mine_plant" },
              { "gadget_at_mine_detonate", "explosion_vehicle" },
              "grenade_throw" },
            { "C4 (C4 Explosive)",
              { "gadget_c4_deploy", "c4_detonator_deploy" },
              { "gadget_c4_throw", "c4_plant" },
              { "gadget_c4_fire", "gadget_c4_detonate", "c4_detonator", "explosion_c4" },
              "grenade_throw" },
            { "Claymore (M18 Claymore)",
              { "gadget_claymore_deploy", "claymore_deploy" },
              { "gadget_claymore_deploy", "gadget_claymore_plant", "claymore_plant" },
              { "gadget_claymore_detonate", "explosion_heavy" },
              "grenade_throw" },
            { "Defibrillator",
              { "gadget_defibrillator_deploy", "gadget_defib_deploy", "defib_charge" },
              { "gadget_defibrillator_fire", "gadget_defib_fire", "defib_zap", "medic_revive" },
              { "gadget_defibrillator_rub", "gadget_defib_rub" },
              "medic_revive" },
            { "Medkit (Medkit Bag)",
              { "gadget_medicbag_deploy", "gadget_medkit_deploy", "bag_throw" },
              { "gadget_medicbag_throw", "gadget_medkit_throw", "bag_throw" },
              { "bag_drop", "gadget_medkit_heal" },
              "grenade_throw" },
            { "AmmoBox",
              { "gadget_ammobag_deploy", "gadget_ammobox_deploy", "bag_throw" },
              { "gadget_ammobag_throw", "gadget_ammobox_throw", "bag_throw" },
              { "ammo_pickup", "gadget_ammobox_resupply", "bag_drop" },
              "hitmarker" },
            { "M320 (M320 HE Launcher)",
              { "gadget_m320_underslung_reload", "gadget_m320_deploy", "equip_m320" },
              { "gadget_m320_fire", "m320_fire" },
              { "gadget_m320_reload", "gadget_m320_underslung_reload", "reload_m320" },
              "rocket" },
            { "SmokeGrenade",
              { "gadget_smoke_deploy" },
              { "gadget_smoke_throw" },
              { "gadget_smoke_detonate", "grenade_bounce" },
              "grenade_throw" },
            { "Tugs (T-UGS Sensor)",
              { "gadget_tugs_deploy", "c4_beep" },
              { "gadget_tugs_activate", "tugs_beep" },
              { "gadget_tugs_beep", "gadget_tugs_pulse", "tugs_beep" },
              "hitmarker" },
            { "Soflam",
              { "gadget_soflam_deploy" },
              { "gadget_soflam_tracking", "gadget_soflam_activate", "tugs_beep" },
              { "gadget_soflam_locked", "gadget_soflam_lock", "missile_lock" },
              "hitmarker" },
            { "Frag (M67 Frag Grenade)",
              { "equip_m67" },
              { "wep_m67_fire", "grenade_throw" },
              { "grenade_bounce", "explosion_heavy" },
              "grenade_throw" },
        };

        for (const auto& ga : kGadgetAudits) {
            std::unordered_map<std::string, std::pair<uint64_t, double>> uniq;
            const ClipMetric m_dep = inspect_clip_candidates(ga.deploy_keys);
            const ClipMetric m_act = inspect_clip_candidates(ga.action_keys);
            const ClipMetric m_aux = inspect_clip_candidates(ga.aux_keys);
            accum_unique(m_dep, uniq);
            accum_unique(m_act, uniq);
            accum_unique(m_aux, uniq);

            uint64_t tot_samples = 0u;
            double tot_dur = 0.0;
            for (const auto& kv : uniq) {
                tot_samples += kv.second.first;
                tot_dur += kv.second.second;
            }

            AuditRow row{};
            row.item = ga.name;
            row.col_fire = fmt_cell(m_act, ga.fallback_label);
            row.col_supp = "N/A (Gadget)";
            row.col_heavy = "N/A (Gadget)";
            row.col_dist = "N/A (Gadget)";
            row.col_reload = (m_aux.found && m_aux.non_procedural) ? ("`" + m_aux.resolved_key + "`") : "N/A";
            row.col_equip = fmt_cell(m_dep, ga.fallback_label);
            char sbuf[96]{};
            std::snprintf(sbuf, sizeof(sbuf), "%llu samples (%.2fs)",
                          static_cast<unsigned long long>(tot_samples), tot_dur);
            row.col_samples = sbuf;
            const bool act_ok = (m_act.found && m_act.non_procedural);
            const bool dep_ok = (m_dep.found && m_dep.non_procedural);
            const bool aux_ok = (m_aux.found && m_aux.non_procedural);
            if (act_ok && dep_ok && aux_ok) {
                row.status = CoverageStatus::Exact1To1;
            } else if (act_ok || dep_ok || aux_ok) {
                row.status = CoverageStatus::Partial1To1;
            } else {
                row.status = CoverageStatus::Fallback;
            }
            rows.push_back(std::move(row));
        }

        uint32_t exact_cnt = 0u;
        uint32_t partial_cnt = 0u;
        uint32_t fallback_cnt = 0u;
        for (const auto& r : rows) {
            if (r.status == CoverageStatus::Exact1To1) ++exact_cnt;
            else if (r.status == CoverageStatus::Partial1To1) ++partial_cnt;
            else ++fallback_cnt;
        }
        uint32_t non_proc_clips = 0u;
        for (const auto& kv : clips) {
            if (!kv.second.is_procedural && !kv.second.pcm.empty()) ++non_proc_clips;
        }

        std::ofstream ofs(out_md_path, std::ios::binary | std::ios::trunc);
        if (!ofs.is_open()) return false;

        ofs << "# TC2-Next Wave A — 1:1 TC Audio Coverage Report\n\n";
        ofs << "- **Items Audited**: " << rows.size() << "\n";
        ofs << "- **EXACT_1TO1**: " << exact_cnt << "\n";
        ofs << "- **PARTIAL_1TO1**: " << partial_cnt << "\n";
        ofs << "- **FALLBACK**: " << fallback_cnt << "\n";
        ofs << "- **Loaded Non-Procedural Clips in AudioEngine**: " << non_proc_clips
            << " (Total clips incl. procedural fallbacks: " << clips.size() << ")\n\n";
        ofs << "| Item | Unsuppressed Fire | Suppressed Fire | Heavy Barrel Fire | Distant 3P | Tactical/Empty Reload | Equip/Deploy / Gadget Action | Decoded Samples & Duration | Status (EXACT_1TO1 / PARTIAL_1TO1 / FALLBACK) |\n";
        ofs << "| --- | --- | --- | --- | --- | --- | --- | --- | --- |\n";
        for (const auto& r : rows) {
            ofs << "| " << r.item
                << " | " << r.col_fire
                << " | " << r.col_supp
                << " | " << r.col_heavy
                << " | " << r.col_dist
                << " | " << r.col_reload
                << " | " << r.col_equip
                << " | " << r.col_samples
                << " | " << status_label(r.status) << " |\n";
        }
        return ofs.good();
    }

    static float dt_smooth(float dt, float rate) {
        return 1.0f - std::exp(-std::max(0.1f, rate) * clamp_val(dt, 0.001f, 0.25f));
    }

    std::string resolve_clip_key(const std::string& name) {
        // 1. Variation banks: base_0 .. base_7, or the plain key followed by base_1 .. base_7 (guns)
        const bool zero_based = clips.find(name + "_0") != clips.end();
        const bool has_plain = clips.find(name) != clips.end();
        if (zero_based || (has_plain && clips.find(name + "_1") != clips.end())) {
            uint32_t count = 1u;
            while (count < 8u && clips.find(name + "_" + std::to_string(count)) != clips.end()) {
                ++count;
            }
            uint32_t& rr = variation_rr[name];
            const uint32_t pick = rr % count;
            ++rr;
            return (pick == 0u && !zero_based) ? name : (name + "_" + std::to_string(pick));
        }
        if (has_plain) return name;
        // 2. Clean fallbacks if TC is not installed
        if (name == "mounted_hmg") return "mg";
        if (name == "mounted_minigun") return (clips.find("gau8") != clips.end()) ? "gau8" : "mg";
        if (name == "tank_cannon" || name == "heli_rocket" || name == "m320_fire") return "rocket";
        if (name == "veh_armor_hit" || name == "veh_interior_armor") return "veh_hull_hit";
        if (name.rfind("player_hit_", 0) == 0) return "player_hit";
        if (name == "rifle_suppressed" || name == "pistol_m9") return "rifle";
        if (name == "sniper_suppressed") return "sniper";
        if (name == "pistol_deploy" || name == "c4_plant" || name == "c4_detonator" ||
            name == "claymore_plant" || name == "at_mine_plant" || name == "bag_throw" || name == "bag_drop") return "grenade_throw";
        if (name == "c4_beep" || name == "tugs_beep" || name == "ammo_pickup") return "hitmarker";
        if (name == "repair_torch_hiss" || name == "repair_torch_idle") return "airfield_repair";
        if (name == "defib_charge" || name == "defib_zap") return "medic_revive";
        if (name == "explosion_heavy" || name == "explosion_vehicle" || name == "explosion_c4" ||
            name == "explosion_debris" || name == "explosion_distant" ||
            name == "amb_explosion_close" || name == "amb_explosion_distant" || name == "amb_explosion_far") return "explosion";
        if (name == "wep_distant_lmg") return "mg";
        if (name == "wep_distant_oneshot" || name == "wep_noise_distant") return "rifle";
        if (name == "dpv_engine" || name == "dpv_loaded" || name == "dpv_passby") return "hmmwv_engine";
        if (name == "l96_bolt") return (clips.find("reload_sv98") != clips.end()) ? "reload_sv98" : "reload";
        if (name == "step_indoor") return "step_concrete";
        if (name == "step_indoor_sprint") return "step_concrete_sprint";
        if (name == "step_watertarmac") return "step_water";
        if (name == "step_watertarmac_sprint") return "step_water_sprint";
        if (name == "step_forest") return "step_sand";
        if (name == "step_forest_sprint") return "step_sand_sprint";
        if (name == "step_vehicle_metal") return "step_metal";
        if (name == "casing_drop_indoor" || name == "casing_50cal" || name == "casing_shotgun") {
            return (clips.find("casing_drop_0") != clips.end()) ? "casing_drop_0" : "casing_drop";
        }
        // 3. Wave A R4: Clean 1:1 weapon / equip / gadget alias + class fallback when TC clip isn't loaded
        if (const WeaponAudioKeySpec* ws = find_weapon_spec_for_clip_key(name)) {
            if (name == ws->fire || name == ws->fire_alt) {
                const std::string p = pick_first_loaded_clip({ ws->fire, ws->fire_alt, ws->fallback_fire });
                if (!p.empty()) return p;
            }
            if (name == ws->suppressed || name == ws->suppressed_alt) {
                const std::string p = pick_first_loaded_clip({ ws->suppressed, ws->suppressed_alt, ws->fallback_suppressed, ws->fallback_fire });
                if (!p.empty()) return p;
            }
            if (name == ws->heavy) {
                const std::string p = pick_first_loaded_clip({ ws->fire, ws->fire_alt, ws->fallback_fire });
                if (!p.empty()) return p;
            }
            if (name == ws->distant || name == ws->distant_alt) {
                const std::string p = pick_first_loaded_clip({ ws->distant, ws->distant_alt, ws->fallback_distant, ws->fallback_fire });
                if (!p.empty()) return p;
            }
            if (name == ws->reload_short || name == ws->reload_short_alt) {
                const std::string p = pick_first_loaded_clip({ ws->reload_short, ws->reload_short_alt, ws->reload_long, ws->legacy_reload, "reload" });
                if (!p.empty()) return p;
            }
            if (name == ws->reload_long || name == ws->reload_long_alt) {
                const std::string p = pick_first_loaded_clip({ ws->reload_long, ws->reload_long_alt, ws->legacy_reload, "reload" });
                if (!p.empty()) return p;
            }
            if (name == ws->reload_bolt || name == ws->reload_bolt_alt) {
                const std::string p = pick_first_loaded_clip({ ws->reload_bolt, ws->reload_bolt_alt, ws->legacy_reload, "reload_sniper", "reload" });
                if (!p.empty()) return p;
            }
            if (name == ws->equip || name == ws->equip_alt) {
                const std::string p = pick_first_loaded_clip({ ws->equip, ws->equip_alt, "pistol_deploy", "grenade_throw" });
                if (!p.empty()) return p;
            }
        }
        if (name.rfind("wep_", 0) == 0) {
            if (name.find("_suppressed") != std::string::npos) {
                const std::string p = pick_first_loaded_clip({ "rifle_suppressed", "rifle" });
                if (!p.empty()) return p;
            }
            if (name.find("_distant") != std::string::npos) {
                const std::string p = pick_first_loaded_clip({ "wep_distant_oneshot", "rifle" });
                if (!p.empty()) return p;
            }
            return "rifle";
        }
        if (name.rfind("equip_", 0) == 0 || name == "knife_deploy" || name == "weapon_deploy") {
            const std::string p = pick_first_loaded_clip({ "knife_deploy", "pistol_deploy", "grenade_throw" });
            if (!p.empty() && name == "equip_knife") return p;
            const std::string p2 = pick_first_loaded_clip({ "equip_m4a1", "pistol_deploy", "grenade_throw" });
            if (!p2.empty()) return p2;
        }
        if (name == "sniper_bolt" || name == "reload_bolt" || name == "bolt_action") {
            const std::string p = pick_first_loaded_clip({ "reload_m40a5_bolt", "l96_bolt", "reload_sniper", "reload" });
            if (!p.empty()) return p;
        }
        if (name == "gadget_m320_fire" || name == "gadget_smaw_fire" || name == "gadget_rpg7_fire") {
            if (name == "gadget_smaw_fire") {
                const std::string p = pick_first_loaded_clip({ "wep_smaw_fire", "rocket" });
                if (!p.empty()) return p;
            }
            if (name == "gadget_rpg7_fire") {
                const std::string p = pick_first_loaded_clip({ "wep_rpg7_fire", "rocket" });
                if (!p.empty()) return p;
            }
            const std::string p = pick_first_loaded_clip({ "m320_fire", "rocket" });
            if (!p.empty()) return p;
        }
        if (name == "gadget_m320_reload" || name == "gadget_m320_underslung_reload" || name == "reload_m320") {
            const std::string p = pick_first_loaded_clip({ "gadget_m320_reload", "gadget_m320_underslung_reload", "reload_m320", "reload" });
            if (!p.empty()) return p;
        }
        if (name == "gadget_smaw_reload") {
            const std::string p = pick_first_loaded_clip({ "reload_smaw_long", "reload_smaw", "reload_at", "reload" });
            if (!p.empty()) return p;
        }
        if (name == "gadget_rpg7_reload") {
            const std::string p = pick_first_loaded_clip({ "reload_rpg7_long", "reload_rpg7", "reload_at", "reload" });
            if (!p.empty()) return p;
        }
        if (name == "gadget_c4_throw") return (clips.find("c4_plant") != clips.end()) ? "c4_plant" : "grenade_throw";
        if (name == "gadget_c4_fire" || name == "gadget_c4_detonate") return (clips.find("c4_detonator") != clips.end()) ? "c4_detonator" : "grenade_throw";
        if (name == "gadget_c4_deploy") {
            const std::string p = pick_first_loaded_clip({ "c4_detonator_deploy", "pistol_deploy", "grenade_throw" });
            if (!p.empty()) return p;
        }
        if (name == "gadget_repairtool_activate" || name == "gadget_repairtool_repair" || name == "gadget_repairtool_sabotage") {
            const std::string p = pick_first_loaded_clip({ "gadget_repairtool_activate", "repair_torch_hiss", "airfield_repair" });
            if (!p.empty()) return p;
        }
        if (name == "gadget_repairtool_loop" || name == "gadget_repairtool_idle") {
            return (clips.find("repair_torch_idle") != clips.end()) ? "repair_torch_idle" : "airfield_repair";
        }
        if (name == "gadget_defibrillator_deploy" || name == "gadget_defib_deploy") {
            return (clips.find("defib_charge") != clips.end()) ? "defib_charge" : "medic_revive";
        }
        if (name == "gadget_defibrillator_rub" || name == "gadget_defib_rub") {
            const std::string p = pick_first_loaded_clip({ "defib_charge", "medic_revive" });
            if (!p.empty()) return p;
        }
        if (name == "gadget_defibrillator_fire" || name == "gadget_defib_fire") {
            return (clips.find("defib_zap") != clips.end()) ? "defib_zap" : "medic_revive";
        }
        if (name == "gadget_at_mine_deploy" || name == "gadget_at_mine_plant") {
            const std::string p = pick_first_loaded_clip({ "gadget_at_mine_deploy", "at_mine_plant", "grenade_throw" });
            if (!p.empty()) return p;
        }
        if (name == "gadget_at_mine_detonate") return (clips.find("explosion_vehicle") != clips.end()) ? "explosion_vehicle" : "explosion";
        if (name == "gadget_claymore_deploy" || name == "gadget_claymore_plant") {
            const std::string p = pick_first_loaded_clip({ "gadget_claymore_deploy", "claymore_plant", "grenade_throw" });
            if (!p.empty()) return p;
        }
        if (name == "gadget_claymore_detonate") return (clips.find("explosion_heavy") != clips.end()) ? "explosion_heavy" : "explosion";
        if (name == "gadget_tugs_deploy" || name == "gadget_tugs_activate" || name == "gadget_tugs_beep" || name == "gadget_tugs_pulse") {
            const std::string p = pick_first_loaded_clip({ "gadget_tugs_beep", "tugs_beep", "hitmarker" });
            if (!p.empty()) return p;
        }
        if (name == "gadget_medicbag_deploy" || name == "gadget_medicbag_throw" ||
            name == "gadget_medkit_deploy" || name == "gadget_medkit_throw" ||
            name == "gadget_ammobag_deploy" || name == "gadget_ammobag_throw" ||
            name == "gadget_ammobox_deploy" || name == "gadget_ammobox_throw") {
            return (clips.find("bag_throw") != clips.end()) ? "bag_throw" : "grenade_throw";
        }
        if (name == "gadget_medkit_heal") return (clips.find("bag_drop") != clips.end()) ? "bag_drop" : "ammo_pickup";
        if (name == "gadget_ammobox_resupply") return (clips.find("ammo_pickup") != clips.end()) ? "ammo_pickup" : "hitmarker";
        if (name == "gadget_smoke_throw") return "grenade_throw";
        if (name == "gadget_smoke_detonate") return (clips.find("grenade_bounce") != clips.end()) ? "grenade_bounce" : "grenade_throw";
        if (name == "gadget_knife_stab" || name == "knife_stab" || name == "knife_slash" || name == "knife_hit" || name == "gadget_knife_impact") {
            const std::string p = pick_first_loaded_clip({ "knife_stab", "player_hit_body", "grenade_throw" });
            if (!p.empty()) return p;
        }
        if (name == "gadget_soflam_tracking") {
            const std::string p = pick_first_loaded_clip({ "gadget_soflam_locked", "tugs_beep", "hitmarker" });
            if (!p.empty()) return p;
        }
        if (name == "gadget_soflam_locked" || name == "gadget_soflam_lock" || name == "soflam_lock") {
            const std::string p = pick_first_loaded_clip({ "gadget_soflam_locked", "missile_lock", "hitmarker" });
            if (!p.empty()) return p;
        }
        if (name == "gadget_use" || name == "gadget_deploy") {
            const std::string p = pick_first_loaded_clip({ "gadget_c4_throw", "bag_throw", "grenade_throw", "pistol_deploy" });
            if (!p.empty()) return p;
        }
        if (name.rfind("gadget_", 0) == 0) {
            const std::string p = pick_first_loaded_clip({ "pistol_deploy", "tugs_beep", "grenade_throw" });
            if (!p.empty()) return p;
        }
        if (name.rfind("reload_", 0) == 0) return "reload";
        return name;
    }

    float query_occlusion_budgeted(const Vec3& lis_pos, float cur_time, const Vec3& src_pos,
                                   const OcclusionQueryFn& fn_copy, uint32_t cur_epoch,
                                   uint32_t& queries_used, uint32_t& cache_hits, double& elapsed_ms, bool allow_query) {
        if (!fn_copy || !is_vec3_finite(lis_pos) || !is_vec3_finite(src_pos) || !std::isfinite(cur_time)) return 1.0f;
        const int32_t lx = static_cast<int32_t>(std::floor(sanitize_clamp(lis_pos.x, -1e6f, 1e6f, 0.0f)));
        const int32_t ly = static_cast<int32_t>(std::floor(sanitize_clamp(lis_pos.y, -1e6f, 1e6f, 0.0f)));
        const int32_t lz = static_cast<int32_t>(std::floor(sanitize_clamp(lis_pos.z, -1e6f, 1e6f, 0.0f)));
        const int32_t sx = static_cast<int32_t>(std::floor(sanitize_clamp(src_pos.x * 0.5f, -1e6f, 1e6f, 0.0f)));
        const int32_t sy = static_cast<int32_t>(std::floor(sanitize_clamp(src_pos.y * 0.5f, -1e6f, 1e6f, 0.0f)));
        const int32_t sz = static_cast<int32_t>(std::floor(sanitize_clamp(src_pos.z * 0.5f, -1e6f, 1e6f, 0.0f)));

        {
            std::lock_guard<std::mutex> clock(occlusion_cache_mtx);
            for (const auto& e : occlusion_cache) {
                if (e.valid && e.epoch == cur_epoch &&
                    e.lx == lx && e.ly == ly && e.lz == lz &&
                    e.sx == sx && e.sy == sy && e.sz == sz &&
                    std::fabs(cur_time - e.timestamp_sec) < 0.10f) {
                    ++cache_hits;
                    return e.value;
                }
            }
        }

        if (!allow_query || queries_used >= kMaxOcclusionRaysPerFrame || elapsed_ms >= kMaxOcclusionBudgetMs) {
            return 1.0f;
        }

        const auto t0 = std::chrono::steady_clock::now();
        const float raw = fn_copy(lis_pos, src_pos);
        const auto t1 = std::chrono::steady_clock::now();
        elapsed_ms += std::chrono::duration<double, std::milli>(t1 - t0).count();
        ++queries_used;

        const float occ = sanitize_clamp(raw, 0.0f, 1.0f, 1.0f);
        {
            std::lock_guard<std::mutex> clock(occlusion_cache_mtx);
            if (occlusion_cache.size() < kOcclusionCacheSize) {
                occlusion_cache.push_back(OcclusionCacheEntry{ lx, ly, lz, sx, sy, sz, cur_epoch, cur_time, occ, true });
            } else {
                occlusion_cache[occlusion_cache_cursor % kOcclusionCacheSize] =
                    OcclusionCacheEntry{ lx, ly, lz, sx, sy, sz, cur_epoch, cur_time, occ, true };
                ++occlusion_cache_cursor;
            }
        }
        return occ;
    }

    void apply_environment_zone(AudioEnvZone zone) {
        env_zone = zone;
        const EnvReverbPreset preset = get_env_reverb_preset(zone);
        with_telemetry([zone, wet = preset.world_wet_send](AcousticDebugTelemetry& t) {
            t.active_env_zone = static_cast<uint8_t>(zone);
            t.active_reverb_wet_mix = wet;
        });
        {
            std::lock_guard<std::mutex> cap_lk(capture_mtx);
            capture.set_env_preset(preset);
        }

        if (initialized && reverb_submix) {
            XAUDIO2FX_REVERB_PARAMETERS p{};
            p.WetDryMix = 100.0f;
            p.ReflectionsDelay = preset.reflections_delay_ms;
            p.ReverbDelay = preset.reverb_delay_ms;
            p.RearDelay = 5u;
#if (_WIN32_WINNT >= _WIN32_WINNT_WIN10)
            p.SideDelay = 5u;
#endif
            p.PositionLeft = 6u;
            p.PositionRight = 6u;
            p.PositionMatrixLeft = 27u;
            p.PositionMatrixRight = 27u;
            p.EarlyDiffusion = preset.early_diffusion;
            p.LateDiffusion = preset.late_diffusion;
            p.LowEQGain = 8u;
            p.LowEQCutoff = 4u;
            p.HighEQGain = preset.high_eq_gain;
            p.HighEQCutoff = 6u;
            p.RoomFilterFreq = preset.room_filter_freq_hz;
            p.RoomFilterMain = -2.0f;
            p.RoomFilterHF = preset.room_filter_hf_db;
            p.ReflectionsGain = preset.reflections_gain_db;
            p.ReverbGain = preset.reverb_gain_db;
            p.DecayTime = preset.decay_time_sec;
            p.Density = preset.density;
            p.RoomSize = preset.room_size_ft;
            p.DisableLateField = FALSE;
            reverb_submix->SetEffectParameters(0u, &p, static_cast<UINT32>(sizeof(p)));
        }
    }

    bool is_capture_active() const {
        std::lock_guard<std::mutex> cap_lk(capture_mtx);
        return capture.active;
    }

    void capture_push_oneshot(const SoundClip& clip, float gain, float pitch, float pan, float lpf_hz, float wet_gain = 0.0f) {
        std::lock_guard<std::mutex> cap_lk(capture_mtx);
        capture.push_oneshot(clip, gain, pitch, pan, lpf_hz, wet_gain);
    }

    void capture_update_loop(const char* channel_id, const SoundClip* clip, bool is_on,
                             float gain, float pitch, float pan, float lpf_hz, bool looping = true, float wet_gain = 0.0f) {
        std::lock_guard<std::mutex> cap_lk(capture_mtx);
        capture.update_loop(channel_id, clip, is_on, gain, pitch, pan, lpf_hz, looping, wet_gain);
    }

    bool capture_is_loop_active(const char* channel_id) const {
        std::lock_guard<std::mutex> cap_lk(capture_mtx);
        return capture.is_loop_still_active(channel_id);
    }

    HRESULT create_routed_source_voice(IXAudio2SourceVoice** out_voice, const WAVEFORMATEX& wfx,
                                       UINT32 flags, float max_freq_ratio, bool send_to_reverb,
                                       bool* out_has_reverb_send = nullptr) {
        if (out_has_reverb_send) *out_has_reverb_send = false;
        if (!xaudio || !out_voice) return E_FAIL;
        if (send_to_reverb && reverb_submix && master) {
            XAUDIO2_SEND_DESCRIPTOR sends[2] = {
                { XAUDIO2_SEND_USEFILTER, master },
                { XAUDIO2_SEND_USEFILTER, reverb_submix }
            };
            XAUDIO2_VOICE_SENDS vs{ 2u, sends };
            const HRESULT hr = xaudio->CreateSourceVoice(out_voice, &wfx, flags, max_freq_ratio, nullptr, &vs, nullptr);
            if (SUCCEEDED(hr) && *out_voice) {
                if (out_has_reverb_send) *out_has_reverb_send = true;
                return hr;
            }
        }
        return xaudio->CreateSourceVoice(out_voice, &wfx, flags, max_freq_ratio);
    }
    uint32_t pitch_jitter_seq = 0u;
    float heartbeat_current_vol = 0.0f;
    float heartbeat_current_pitch = 0.88f;
    float heartbeat_death_elapsed = 0.0f;
    bool prev_player_alive_hb = true;

    // Sprint 30: Dedicated Looping Vehicle Critical Damage Alarm & Fire Crackle Channels
    IXAudio2SourceVoice* veh_alarm_voice = nullptr;
    std::string veh_alarm_clip_key;
    bool veh_alarm_playing = false;
    float veh_alarm_current_vol = 0.0f;
    float veh_caution_cd = 0.0f;

    IXAudio2SourceVoice* fire_loop_voice = nullptr;
    bool fire_loop_playing = false;
    float fire_loop_current_vol = 0.0f;
    float fire_loop_current_pan = 0.0f;

    // Sprint 11: Cockpit Warning, Parachute, Airfield Resupply & Artillery Trigger State
    float missile_lock_cd = 0.0f;
    float stall_klaxon_cd = 0.0f;
    float airfield_repair_cd = 0.0f;
    float arty_whistle_cd = 0.0f;
    uint32_t arty_whistle_seq = 0u;
    bool prev_parachuting = false;
    uint32_t listener_ticks_without_frame = 0u;

    // Sprint 12: RWR Lock / Missile-Inbound Alarm & Flare Spoof Rising-Edge State
    float rwr_lock_cd = 0.0f;
    float rwr_missile_cd = 0.0f;
    float prev_flare_spoof_timer = 0.0f;

    // Rate-limiting & wall-clock delta for channel fades
    float last_ai_gun_time = -1.0f;
    float last_ai_exp_time = -1.0f;
    std::chrono::steady_clock::time_point last_tick_tp = std::chrono::steady_clock::now();

    void register_fallback_sounds() {
        auto add_if_missing = [&](const std::string& key, const WavSoundData& wav) {
            if (clips.find(key) == clips.end()) {
                load_clip(key, wav, 0u, true);
            }
        };
        add_if_missing("rifle",               synth_gunshot("rifle", 0.14f, 180.0f, 34.0f, 0x1111u));
        add_if_missing("mg",                  synth_gunshot("mg", 0.12f, 150.0f, 38.0f, 0x2222u));
        add_if_missing("stealth_heli_cannon",      synth_gunshot("stealth_heli_cannon", 0.18f, 110.0f, 24.0f, 0x3333u));
        add_if_missing("sniper",              synth_gunshot("sniper", 0.30f, 220.0f, 18.0f, 0x4444u));
        add_if_missing("rocket",              synth_gunshot("rocket", 0.45f, 95.0f, 8.5f, 0x5555u));
        add_if_missing("interceptor_turbo",          synth_gunshot("interceptor_turbo", 0.38f, 320.0f, 9.0f, 0x6666u));
        add_if_missing("grenade_throw",       synth_grenade_throw());
        add_if_missing("reload",              synth_hitmarker(false));
        add_if_missing("explosion",           synth_explosion());
        add_if_missing("hitmarker",           synth_hitmarker(false));
        add_if_missing("veh_hit_confirm",     synth_veh_hit_confirm());
        add_if_missing("kill_confirm",        synth_tc_kill_confirm());
        add_if_missing("headshot_kill",       synth_headshot_kill());
        add_if_missing("player_hit",          synth_player_hit_impact());
        add_if_missing("veh_hull_hit",        synth_veh_hull_hit());
        add_if_missing("bullet_whiz",         synth_bullet_whiz());
        add_if_missing("stealth_heli_rotor",       synth_stealth_heli_rotor_loop());
        add_if_missing("ambient_war_roar",    synth_ambient_war_roar_loop());
        add_if_missing("radio_flag_captured", synth_radio_squelch("radio_flag_captured", 880.0f, 1175.0f));
        add_if_missing("radio_flag_lost",     synth_radio_squelch("radio_flag_lost", 740.0f, 520.0f));
        add_if_missing("radio_enemy_spotted", synth_radio_squelch("radio_enemy_spotted", 1046.0f, 1046.0f));
        add_if_missing("radio_tank_spotted",  synth_radio_squelch("radio_tank_spotted", 988.0f, 784.0f));
        add_if_missing("radio_heli_spotted",  synth_radio_squelch("radio_heli_spotted", 1175.0f, 988.0f));
        add_if_missing("radio_frag_out",      synth_radio_squelch("radio_frag_out", 1318.0f, 880.0f));
        add_if_missing("radio_artillery",     synth_radio_squelch("radio_artillery", 659.0f, 988.0f));
        add_if_missing("radio_victory",       synth_radio_squelch("radio_victory", 784.0f, 1568.0f));
        add_if_missing("radio_defeat",        synth_radio_squelch("radio_defeat", 494.0f, 370.0f));
        // Sprint 11: Full Aviation Soundscape & Cockpit Warning PCM Buffers
        add_if_missing("jet_engine",          synth_jet_turbine_loop());
        add_if_missing("missile_lock",        synth_missile_lock());
        add_if_missing("stall_klaxon",        synth_stall_klaxon());
        add_if_missing("parachute_open",      synth_parachute_open());
        add_if_missing("parachute_wind",      synth_parachute_wind_loop());
        add_if_missing("airfield_repair",     synth_airfield_repair());
        add_if_missing("arty_whistle",        synth_arty_whistle());
        add_if_missing("flare",               synth_flare_pop());
        // Sprint 12: RWR Threat Alarms, Flare Spoof Relief Chime & A-10 GAU-8 30mm BRRRT
        add_if_missing("rwr_lock",            synth_rwr_lock());
        add_if_missing("rwr_missile",         synth_rwr_missile());
        add_if_missing("gau8",                synth_gau8_brrrt());
        add_if_missing("flare_spoof",         synth_flare_spoof_chime());
        // Sprint 27: TC Low-Health Cardiac Heartbeat Loop & Body-Fall Impact Thud
        add_if_missing("heartbeat_loop",      synth_tc_heartbeat_loop());
        add_if_missing("body_fall_thud",      synth_body_fall_thud());
        // Sprint 29: Distinct Non-StealthHeli Fallback Chopper Rotor Loops & Medic Defibrillator Revive
        add_if_missing("apache_rotor",        synth_apache_rotor_loop());
        add_if_missing("blackhawk_rotor",     synth_blackhawk_rotor_loop());
        add_if_missing("hind_rotor",          synth_hind_rotor_loop());
        add_if_missing("medic_revive",        synth_medic_revive());
        // Sprint 30: Vehicle Critical Warning Alarms & Fire Crackle Loop (44.1 kHz PCM16)
        add_if_missing("veh_critical_alarm",      synth_veh_critical_alarm());
        add_if_missing("aircraft_master_caution", synth_aircraft_master_caution());
        add_if_missing("fire_crackle",            synth_fire_crackle_loop());
        // Sprint 50+51: TC Surface-Aware Infantry Footsteps, Prone, Crawl, Stance, Ladder & Vault Foley fallbacks
        add_if_missing("step_sand",               synth_footstep_surface("step_sand", 0));
        add_if_missing("step_sand_sprint",        synth_footstep_surface("step_sand_sprint", 0));
        add_if_missing("step_concrete",           synth_footstep_surface("step_concrete", 1));
        add_if_missing("step_concrete_sprint",    synth_footstep_surface("step_concrete_sprint", 1));
        add_if_missing("step_metal",              synth_footstep_surface("step_metal", 2));
        add_if_missing("step_metal_sprint",       synth_footstep_surface("step_metal_sprint", 2));
        add_if_missing("step_water",              synth_footstep_surface("step_water", 3));
        add_if_missing("step_water_sprint",       synth_footstep_surface("step_water_sprint", 3));
        add_if_missing("step_ladder",             synth_footstep_surface("step_ladder", 2));
        add_if_missing("vault_mantle",            synth_vault_mantle());
        add_if_missing("prone_drop",              synth_vault_mantle());
        add_if_missing("sprint_to_prone",         synth_vault_mantle());
        add_if_missing("stance_change",           synth_vault_mantle());
        add_if_missing("prone_crawl",             synth_footstep_surface("prone_crawl", 0));
        add_if_missing("getting_killed",          synth_player_hit_impact());
        add_if_missing("concrete_collapse",       synth_explosion());
        add_if_missing("wood_break",              synth_wood_break());
        add_if_missing("mcom_arm",                synth_mcom_arm());
        add_if_missing("mcom_alarm",              synth_mcom_alarm());
        add_if_missing("mcom_defuse",             synth_mcom_defuse());
        add_if_missing("mcom_destroy",            synth_mcom_destroy());
        add_if_missing("radio_mcom_armed",        synth_radio_squelch("radio_mcom_armed", 1046.0f, 1396.0f));
        add_if_missing("radio_mcom_defused",      synth_radio_squelch("radio_mcom_defused", 784.0f, 587.0f));
        add_if_missing("radio_mcom_destroyed",    synth_radio_squelch("radio_mcom_destroyed", 880.0f, 1318.0f));
        add_if_missing("radio_mcom_sector",       synth_radio_squelch("radio_mcom_sector", 988.0f, 1568.0f));
        // M4 (F16): Procedural fallbacks for all TC v6 vehicle, reload, distant & VO clips
        // (automatically upgraded to real TC Turncoat studio audio when TC is installed)
        add_if_missing("m1a2_engine",         synth_vehicle_engine_loop("m1a2_engine", 62.0f, 0.45f, 0.85f, 0x1A2001u));
        add_if_missing("m1a2_interior",       synth_interior_rumble_loop("m1a2_interior", 52.0f, 0x1A2002u));
        add_if_missing("t90_engine",          synth_vehicle_engine_loop("t90_engine", 46.0f, 0.90f, 0.20f, 0x790001u));
        add_if_missing("t90_interior",        synth_interior_rumble_loop("t90_interior", 44.0f, 0x790002u));
        add_if_missing("hmmwv_engine",        synth_vehicle_engine_loop("hmmwv_engine", 58.0f, 0.65f, 0.08f, 0x433001u));
        add_if_missing("lav_engine",          synth_vehicle_engine_loop("lav_engine", 54.0f, 0.72f, 0.30f, 0x1A4001u));
        add_if_missing("bmp2_engine",         synth_vehicle_engine_loop("bmp2_engine", 50.0f, 0.85f, 0.18f, 0xB39201u));
        add_if_missing("rhib_engine",         synth_vehicle_engine_loop("rhib_engine", 68.0f, 0.55f, 0.12f, 0x241B01u));
        add_if_missing("turret_traverse",     synth_turret_traverse_loop());
        add_if_missing("tank_reload",         synth_reload_foley("tank_reload", 0.52f, 0x120AE1u));
        add_if_missing("ah1z_rotor",          synth_apache_rotor_loop());
        add_if_missing("ah1z_engine",         synth_vehicle_engine_loop("ah1z_engine", 76.0f, 0.25f, 0.95f, 0xA41201u));
        add_if_missing("ah1z_cockpit",        synth_interior_rumble_loop("ah1z_cockpit", 64.0f, 0xA41202u));
        add_if_missing("mi28_rotor",          synth_hind_rotor_loop());
        add_if_missing("mi28_engine",         synth_vehicle_engine_loop("mi28_engine", 68.0f, 0.35f, 0.80f, 0x312801u));
        add_if_missing("mi28_cockpit",        synth_interior_rumble_loop("mi28_cockpit", 58.0f, 0x312802u));
        add_if_missing("uh1y_rotor",          synth_blackhawk_rotor_loop());
        add_if_missing("jet_ext_exhaust",     synth_jet_turbine_loop());
        add_if_missing("jet_ext_turbine",     synth_vehicle_engine_loop("jet_ext_turbine", 92.0f, 0.20f, 1.35f, 0x1E7701u));
        add_if_missing("jet_int_cockpit",     synth_interior_rumble_loop("jet_int_cockpit", 74.0f, 0x1E7C01u));
        add_if_missing("jet_int_afterburner", synth_vehicle_engine_loop("jet_int_afterburner", 48.0f, 1.15f, 0.55f, 0x1E7AB1u));
        add_if_missing("jet_int_startup",     synth_jet_startup_one_shot());
        add_if_missing("reload_m4",           synth_reload_foley("reload_m4", 1.00f, 0x2E101u));
        add_if_missing("reload_m249",         synth_reload_foley("reload_m249", 0.78f, 0x2E102u));
        add_if_missing("reload_smaw",         synth_reload_foley("reload_smaw", 0.65f, 0x2E103u));
        add_if_missing("reload_m40a5",        synth_reload_foley("reload_m40a5", 0.90f, 0x2E104u));
        add_if_missing("reload_m416",         synth_reload_foley("reload_m416", 1.04f, 0x2E105u));
        add_if_missing("reload_ak74",         synth_reload_foley("reload_ak74", 0.95f, 0x2E106u));
        add_if_missing("reload_pkp",          synth_reload_foley("reload_pkp", 0.75f, 0x2E107u));
        add_if_missing("reload_rpg7",         synth_reload_foley("reload_rpg7", 0.62f, 0x2E108u));
        add_if_missing("reload_sv98",         synth_reload_foley("reload_sv98", 0.88f, 0x2E109u));
        add_if_missing("reload_m9",           synth_reload_foley("reload_m9", 1.25f, 0x2E10Au));
        add_if_missing("wep_distant_lmg",     synth_gunshot("wep_distant_lmg", 0.24f, 110.0f, 14.0f, 0xD15701u));
        add_if_missing("wep_distant_oneshot", synth_gunshot("wep_distant_oneshot", 0.28f, 130.0f, 12.0f, 0xD15702u));
        add_if_missing("wep_noise_distant",   synth_gunshot("wep_noise_distant", 0.45f, 80.0f, 7.5f, 0xD15703u));
        add_if_missing("amb_explosion_close", synth_explosion());
        add_if_missing("amb_explosion_distant", synth_explosion());
        add_if_missing("amb_explosion_far",   synth_explosion());
        static constexpr const char* kVoFallbackKeys[] = {
            "vo_us_spot_tank", "vo_us_spot_heli", "vo_us_spot_jet", "vo_us_spot_infantry", "vo_us_spot_sniper",
            "vo_us_obj_taken", "vo_us_obj_lost", "vo_us_winning", "vo_us_losing",
            "vo_us_alert_grenade", "vo_us_alert_rpg", "vo_us_alert_sniper",
            "vo_us_mandown", "vo_us_reloading", "vo_us_req_medic", "vo_us_req_ammo",
            "vo_ru_spot_tank", "vo_ru_spot_heli", "vo_ru_spot_jet", "vo_ru_spot_infantry", "vo_ru_spot_sniper",
            "vo_ru_obj_taken", "vo_ru_obj_lost", "vo_ru_winning", "vo_ru_losing",
            "vo_ru_alert_grenade", "vo_ru_alert_rpg", "vo_ru_alert_sniper",
            "vo_ru_mandown", "vo_ru_reloading", "vo_ru_req_medic", "vo_ru_req_ammo"
        };
        for (size_t i = 0; i < std::size(kVoFallbackKeys); ++i) {
            const float f1 = (i < 16u) ? 920.0f : 740.0f;
            const float f2 = f1 + 120.0f + static_cast<float>((i % 8u) * 55u);
            add_if_missing(kVoFallbackKeys[i], synth_radio_squelch(kVoFallbackKeys[i], f1, f2));
        }
    }

    void destroy_loop_channel(LoopVoiceChannel& ch) {
        if (ch.voice) {
            ch.voice->Stop(0);
            ch.voice->FlushSourceBuffers();
            ch.voice->DestroyVoice();
            ch.voice = nullptr;
        }
        ch.playing = false;
        ch.has_reverb_send = false;
        ch.current_vol = 0.0f;
        ch.current_wet_vol = 0.0f;
        ch.current_pitch = 1.0f;
        ch.current_pan = 0.0f;
        ch.current_lpf_hz = 20000.0f;
        ch.clip_key.clear();
    }

    void update_loop_channel(LoopVoiceChannel& ch, const char* capture_id, bool active,
                             const std::string& clip_key, float target_vol, float target_pitch,
                             float target_pan, float target_lpf_hz, float step_dt,
                             bool duck_by_hdr, bool duck_by_radio, float max_vol = 1.25f,
                             bool send_to_reverb = false, float wet_scale = 0.0f) {
        const float safe_vol = sanitize_clamp(target_vol, 0.0f, max_vol, 0.0f);
        const float safe_pitch = sanitize_clamp(target_pitch, 0.40f, 2.50f, 1.0f);
        const float safe_pan = sanitize_clamp(target_pan, -1.0f, 1.0f, 0.0f);
        const float safe_lpf = sanitize_clamp(target_lpf_hz, 250.0f, 20000.0f, 20000.0f);
        const float safe_dt = sanitize_clamp(step_dt, 0.001f, 0.25f, 0.016f);
        const float safe_wet = std::max(0.0f, sanitize_float(wet_scale, 0.0f));
        if (active && safe_vol > 0.008f && !clip_key.empty()) {
            auto it = clips.find(clip_key);
            if (it == clips.end() || it->second.pcm.empty()) {
                if (ch.playing || ch.current_vol > 0.0f) {
                    ch.current_vol = 0.0f;
                    ch.current_wet_vol = 0.0f;
                    ch.playing = false;
                    if (ch.voice) ch.voice->Stop(0);
                }
                capture_update_loop(capture_id, nullptr, false, 0.0f, 1.0f, 0.0f, 20000.0f, true, 0.0f);
                return;
            }
            const SoundClip& clip = it->second;

            float eff_target = safe_vol;
            if (duck_by_hdr && current_time_sec < hdr_duck_until_sec) {
                const float rem = clamp_val((hdr_duck_until_sec - current_time_sec) / 0.32f, 0.0f, 1.0f);
                eff_target *= lerp(1.0f, 0.55f, rem);
            }
            if (duck_by_radio && radio_playing) {
                eff_target *= 0.68f;
            }
            const float eff_wet_target = send_to_reverb ? (eff_target * safe_wet) : 0.0f;

            const float alpha_vol = dt_smooth(safe_dt, 11.0f);
            const float alpha_ctl = dt_smooth(safe_dt, 12.0f);
            if (!ch.playing && ch.current_vol <= 0.001f) {
                ch.current_vol = eff_target * 0.35f;
                ch.current_wet_vol = eff_wet_target * 0.35f;
                ch.current_pitch = safe_pitch;
                ch.current_pan = safe_pan;
                ch.current_lpf_hz = safe_lpf;
            } else {
                ch.current_vol = lerp(ch.current_vol, eff_target, alpha_vol);
                ch.current_wet_vol = lerp(ch.current_wet_vol, eff_wet_target, alpha_vol);
                ch.current_pitch = lerp(ch.current_pitch, safe_pitch, alpha_ctl);
                ch.current_pan = lerp(ch.current_pan, safe_pan, alpha_ctl);
                ch.current_lpf_hz = lerp(ch.current_lpf_hz, safe_lpf, alpha_ctl);
            }
            ch.playing = true;

            capture_update_loop(capture_id, &clip, true, ch.current_vol, ch.current_pitch,
                                ch.current_pan, ch.current_lpf_hz, true, ch.current_wet_vol);

            if (!initialized || !xaudio) return;

            if (ch.voice && (ch.clip_key != clip_key || (send_to_reverb && reverb_submix && !ch.has_reverb_send))) {
                const float saved_v = ch.current_vol;
                const float saved_wv = ch.current_wet_vol;
                const float saved_p = ch.current_pitch;
                const float saved_pan = ch.current_pan;
                const float saved_lpf = ch.current_lpf_hz;
                destroy_loop_channel(ch);
                ch.current_vol = saved_v * 0.5f;
                ch.current_wet_vol = saved_wv * 0.5f;
                ch.current_pitch = saved_p;
                ch.current_pan = saved_pan;
                ch.current_lpf_hz = saved_lpf;
                ch.playing = true;
            }
            if (!ch.voice) {
                if (FAILED(create_routed_source_voice(&ch.voice, clip.wfx, XAUDIO2_VOICE_USEFILTER, 4.0f,
                                                      send_to_reverb, &ch.has_reverb_send)) || !ch.voice) {
                    return;
                }
                XAUDIO2_BUFFER buf{};
                buf.AudioBytes = static_cast<UINT32>(clip.pcm.size());
                buf.pAudioData = clip.pcm.data();
                buf.LoopCount = XAUDIO2_LOOP_INFINITE;
                if (FAILED(ch.voice->SubmitSourceBuffer(&buf))) {
                    ch.voice->DestroyVoice();
                    ch.voice = nullptr;
                    ch.has_reverb_send = false;
                    return;
                }
                ch.clip_key = clip_key;
                ch.voice->Start(0);
            } else {
                ch.voice->Start(0);
            }
            ch.voice->SetVolume(1.0f);
            ch.voice->SetFrequencyRatio(ch.current_pitch);
            apply_spatial_sends(ch.voice, clip.wfx.nChannels, ch.current_pan,
                                ch.current_vol, ch.current_wet_vol, ch.has_reverb_send);
            apply_send_lpf(ch.voice, clip.wfx.nSamplesPerSec, ch.current_lpf_hz,
                           std::max(ch.current_lpf_hz, 2400.0f), ch.has_reverb_send);
        } else {
            const float fade = std::exp(-12.0f * safe_dt);
            ch.current_vol *= fade;
            ch.current_wet_vol *= fade;
            if (ch.current_vol < 0.006f && ch.current_wet_vol < 0.003f) {
                ch.current_vol = 0.0f;
                ch.current_wet_vol = 0.0f;
                ch.playing = false;
                capture_update_loop(capture_id, nullptr, false, 0.0f, 1.0f, 0.0f, 20000.0f, true, 0.0f);
                if (ch.voice) {
                    ch.voice->Stop(0);
                }
            } else {
                auto it = clips.find(ch.clip_key);
                const SoundClip* cp = (it != clips.end()) ? &it->second : nullptr;
                capture_update_loop(capture_id, cp, true, ch.current_vol, ch.current_pitch,
                                    ch.current_pan, ch.current_lpf_hz, true, ch.current_wet_vol);
                if (initialized && xaudio && ch.voice && cp) {
                    apply_spatial_sends(ch.voice, cp->wfx.nChannels, ch.current_pan,
                                        ch.current_vol, ch.current_wet_vol, ch.has_reverb_send);
                }
            }
        }
    }

    void destroy_heli_voice() {
        if (heli_voice) {
            heli_voice->Stop(0);
            heli_voice->FlushSourceBuffers();
            heli_voice->DestroyVoice();
            heli_voice = nullptr;
        }
        heli_playing = false;
        heli_current_vol = 0.0f;
        heli_current_pan = 0.0f;
        heli_current_pitch = 1.0f;
        heli_clip_key.clear();
    }

    void destroy_jet_voice() {
        if (jet_voice) {
            jet_voice->Stop(0);
            jet_voice->FlushSourceBuffers();
            jet_voice->DestroyVoice();
            jet_voice = nullptr;
        }
        jet_playing = false;
        jet_current_vol = 0.0f;
        jet_current_pan = 0.0f;
        jet_current_pitch = 0.78f;
        jet_current_lpf_hz = 20000.0f;
        jet_clip_key.clear();
    }

    void destroy_chute_voice() {
        if (chute_voice) {
            chute_voice->Stop(0);
            chute_voice->FlushSourceBuffers();
            chute_voice->DestroyVoice();
            chute_voice = nullptr;
        }
        chute_playing = false;
        chute_current_vol = 0.0f;
        chute_current_pitch = 1.0f;
    }

    void destroy_music_voice() {
        if (music_voice) {
            music_voice->Stop(0);
            music_voice->FlushSourceBuffers();
            music_voice->DestroyVoice();
            music_voice = nullptr;
        }
        music_playing = false;
        music_stopping = false;
        music_current_vol = 0.0f;
        music_track_name.clear();
    }

    void destroy_radio_voice() {
        if (radio_voice) {
            radio_voice->Stop(0);
            radio_voice->FlushSourceBuffers();
            radio_voice->DestroyVoice();
            radio_voice = nullptr;
        }
        radio_playing = false;
        radio_active_name.clear();
    }

    void destroy_roar_voice() {
        if (roar_voice) {
            roar_voice->Stop(0);
            roar_voice->FlushSourceBuffers();
            roar_voice->DestroyVoice();
            roar_voice = nullptr;
        }
        roar_playing = false;
        roar_current_vol = 0.0f;
    }

    void destroy_heartbeat_voice() {
        if (heartbeat_voice) {
            heartbeat_voice->Stop(0);
            heartbeat_voice->FlushSourceBuffers();
            heartbeat_voice->DestroyVoice();
            heartbeat_voice = nullptr;
        }
        heartbeat_playing = false;
        heartbeat_current_vol = 0.0f;
        heartbeat_current_pitch = 0.88f;
        with_telemetry([](AcousticDebugTelemetry& t) {
            t.heartbeat_active = false;
            t.heartbeat_volume = 0.0f;
            t.heartbeat_pitch = 0.88f;
        });
    }

    void destroy_veh_alarm_voice() {
        if (veh_alarm_voice) {
            veh_alarm_voice->Stop(0);
            veh_alarm_voice->FlushSourceBuffers();
            veh_alarm_voice->DestroyVoice();
            veh_alarm_voice = nullptr;
        }
        veh_alarm_playing = false;
        veh_alarm_current_vol = 0.0f;
        veh_alarm_clip_key.clear();
        with_telemetry([](AcousticDebugTelemetry& t) {
            t.active_veh_alarm_clip[0] = '\0';
            t.active_veh_alarm_tier = 0u;
            t.veh_alarm_volume = 0.0f;
        });
    }

    void destroy_fire_loop_voice() {
        if (fire_loop_voice) {
            fire_loop_voice->Stop(0);
            fire_loop_voice->FlushSourceBuffers();
            fire_loop_voice->DestroyVoice();
            fire_loop_voice = nullptr;
        }
        fire_loop_playing = false;
        fire_loop_current_vol = 0.0f;
        fire_loop_current_pan = 0.0f;
        with_telemetry([](AcousticDebugTelemetry& t) {
            t.fire_crackle_active = false;
            t.fire_crackle_volume = 0.0f;
            t.fire_crackle_pan = 0.0f;
        });
    }

    bool load_clip(const std::string& name, const WavSoundData& wav, uint64_t src_hash = 0u, bool procedural = false) {
        if (!wav.valid()) return false;

        if (!procedural) {
            if (name == "jet_engine") {
                jet_engine_explicit_override = true;
            } else if (name == "jet_ext_exhaust" || name == "jet_ext_turbine" ||
                       name == "jet_int_cockpit" || name == "jet_int_afterburner") {
                jet_engine_explicit_override = false;
            }
        }

        // Avoid replacing an active buffer in-place while dedicated voices read its memory
        if (heli_voice &&
            (name == heli_clip_key || name == "stealth_heli_rotor" || name == "apache_rotor" ||
             name == "blackhawk_rotor" || name == "hind_rotor" ||
             name == "ah1z_rotor" || name == "mi28_rotor" || name == "uh1y_rotor")) {
            destroy_heli_voice();
        }
        if (jet_voice && (name == jet_clip_key || name == "jet_engine" || name == "jet_ext_exhaust")) {
            destroy_jet_voice();
        }
        if (name == heli_engine_ch.clip_key) destroy_loop_channel(heli_engine_ch);
        if (name == heli_cockpit_ch.clip_key) destroy_loop_channel(heli_cockpit_ch);
        if (name == jet_turbine_ch.clip_key) destroy_loop_channel(jet_turbine_ch);
        if (name == jet_cockpit_ch.clip_key) destroy_loop_channel(jet_cockpit_ch);
        if (name == jet_ab_ch.clip_key) destroy_loop_channel(jet_ab_ch);
        if (name == ground_ext_ch.clip_key) destroy_loop_channel(ground_ext_ch);
        if (name == ground_int_ch.clip_key) destroy_loop_channel(ground_int_ch);
        if (name == ground_3p_ch.clip_key) destroy_loop_channel(ground_3p_ch);
        if (name == boat_ch.clip_key) destroy_loop_channel(boat_ch);
        if (name == turret_ch.clip_key) destroy_loop_channel(turret_ch);
        if (name == env_bed_ch.clip_key) destroy_loop_channel(env_bed_ch);
        if (name == dpv_loaded_ch.clip_key) destroy_loop_channel(dpv_loaded_ch);
        if (name == veh_wheels_ch.clip_key) destroy_loop_channel(veh_wheels_ch);
        if (name == "parachute_wind" && chute_voice) {
            destroy_chute_voice();
        }
        if (name == music_track_name && music_voice) {
            destroy_music_voice();
        }
        if (name == radio_active_name && radio_voice) {
            destroy_radio_voice();
        }
        if (name == "ambient_war_roar" && roar_voice) {
            destroy_roar_voice();
        }
        if (name == "heartbeat_loop" && heartbeat_voice) {
            destroy_heartbeat_voice();
        }
        if (veh_alarm_voice &&
            (name == veh_alarm_clip_key || name == "veh_critical_alarm" || name == "aircraft_master_caution")) {
            destroy_veh_alarm_voice();
        }
        if (name == "fire_crackle" && fire_loop_voice) {
            destroy_fire_loop_voice();
        }

        // Flush any pooled voice that might still be reading an overwritten clip
        auto existing = clips.find(name);
        if (existing != clips.end() && initialized) {
            for (auto& av : voice_pool) {
                if (av.voice && av.in_use) {
                    av.voice->Stop(0);
                    av.voice->FlushSourceBuffers();
                    av.in_use = false;
                }
            }
        }

        SoundClip clip;
        clip.wfx.wFormatTag = wav.format_tag;
        clip.wfx.nChannels = wav.channels;
        clip.wfx.nSamplesPerSec = wav.sample_rate;
        clip.wfx.wBitsPerSample = wav.bits_per_sample;
        clip.wfx.nBlockAlign = static_cast<WORD>((wav.channels * wav.bits_per_sample) / 8);
        clip.wfx.nAvgBytesPerSec = wav.sample_rate * clip.wfx.nBlockAlign;
        clip.wfx.cbSize = 0;
        clip.pcm = wav.pcm_data;
        clip.shared_pcm = std::make_shared<const std::vector<uint8_t>>(clip.pcm);
        clip.source_hash = src_hash;
        clip.is_procedural = procedural;
        clips[name] = std::move(clip);
        return true;
    }

    static size_t clip_concurrency_cap(const std::string& name, bool is_1p) {
        if (is_1p) {
            // Keep player full-auto crisp & punchy without stacking 20 overlapping 1.4s-3.7s gun tails
            // (which would clip the master bus & trip Windows WASAPI peak-limiter ducking!).
            if (name == "gau8" || name == "stealth_heli_cannon" || name == "rocket" ||
                name == "tank_cannon" || name == "mounted_minigun" || name == "heli_rocket" ||
                name == "wep_smaw_fire" || name == "wep_rpg7_fire" || name == "wep_rpg-7_fire") return 3u;
            if (name == "rifle" || name == "mg" || name == "sniper" || name == "mounted_hmg" ||
                (name.rfind("wep_", 0) == 0 && name.rfind("wep_distant_", 0) != 0 && name.rfind("wep_tail_", 0) != 0)) return 4u;
            if (name.rfind("hitmarker", 0) == 0 || name == "veh_hit_confirm" || name == "kill_confirm" ||
                name == "headshot_kill" || name == "bullet_whiz" ||
                name.rfind("player_hit", 0) == 0 || name == "player_injured" ||
                name.rfind("veh_hull_hit", 0) == 0 || name.rfind("veh_armor_hit", 0) == 0 ||
                name == "veh_interior_armor" || name == "veh_damage_warn" ||
                name.rfind("getting_killed", 0) == 0) return 6u;
            if (name.rfind("step_", 0) == 0 || name.rfind("scuff_", 0) == 0 ||
                name.rfind("gear_", 0) == 0 || name.rfind("prone_", 0) == 0 ||
                name == "sprint_to_prone" || name == "stance_change" || name == "vault_mantle") return 6u;
            return 3u;
        }
        if (name.rfind("step_", 0) == 0 || name.rfind("scuff_", 0) == 0 || name == "prone_crawl") return 6u;
        if (name == "rifle" || name == "mg" || name == "sniper" || name == "mounted_hmg" ||
            (name.rfind("wep_", 0) == 0 && name.rfind("wep_distant_", 0) != 0 &&
             name.rfind("wep_tail_", 0) != 0 && name.rfind("wep_noise_", 0) != 0)) return 14u;
        if (name == "wep_distant_lmg" || name == "wep_distant_oneshot" || name == "wep_noise_distant") return 8u;
        if (name.rfind("amb_explosion_", 0) == 0) return 4u;
        if (name == "explosion" || name == "c4_explosion" || name == "grenade_explosion" ||
            name == "artillery_impact" || name == "air_explosion" || name == "concrete_collapse") return 10u;
        if (name == "gau8" || name == "stealth_heli_cannon" || name == "rocket" || name == "sam_launch" ||
            name == "mounted_minigun" || name == "tank_cannon" || name == "heli_rocket") return 6u;
        return 12u;
    }

    float voice_importance_score(const ActiveVoice& av) const {
        const float elapsed = std::max(0.0f, current_time_sec - av.start_sim_time);
        // Real TC2 WAV tails are 1.3s-3.7s long with most punch in the first 0.25s;
        // exponential age decay lets fresh nearby shots/explosions cleanly steal fading reverb tails!
        const float decay_rate = (av.priority >= static_cast<uint8_t>(VoicePriority::HighImpact)) ? 1.8f : 3.6f;
        const float tail_factor = std::exp(-elapsed * decay_rate);
        return static_cast<float>(av.priority) * 1.35f + av.effective_vol * tail_factor;
    }

    void reap_finished_voices(uint32_t* out_active_total = nullptr, uint32_t* out_active_world = nullptr) {
        uint32_t active_tot = 0u;
        uint32_t active_wld = 0u;
        float crowd = 0.0f;
        for (auto& av : voice_pool) {
            if (!av.voice || !av.in_use) continue;
            XAUDIO2_VOICE_STATE st{};
            av.voice->GetState(&st);
            if (st.BuffersQueued == 0) {
                av.in_use = false;
                av.clip_name.clear();
                av.priority = 0u;
                av.effective_vol = 0.0f;
            } else {
                ++active_tot;
                if (av.priority < static_cast<uint8_t>(VoicePriority::Critical1P)) {
                    ++active_wld;
                    crowd += std::exp(-3.6f * std::max(0.0f, current_time_sec - av.start_sim_time));
                }
            }
        }
        world_crowd = crowd;
        with_telemetry([active_tot](AcousticDebugTelemetry& t) {
            t.active_voices = active_tot;
            if (active_tot > t.peak_active_voices) {
                t.peak_active_voices = active_tot;
            }
        });
        if (out_active_total) *out_active_total = active_tot;
        if (out_active_world) *out_active_world = active_wld;
    }

    ActiveVoice* acquire_voice(const WAVEFORMATEX& wfx, const std::string& clip_name,
                               VoicePriority prio, float volume, uint32_t& out_active_world) {
        uint32_t active_total = 0u;
        reap_finished_voices(&active_total, &out_active_world);
        const uint32_t key = make_format_key(wfx);
        const uint8_t pval = static_cast<uint8_t>(prio);
        const bool is_1p = (prio >= VoicePriority::Critical1P);
        const bool is_vital = (prio == VoicePriority::PlayerVital);
        const float incoming_score = static_cast<float>(pval) * 1.55f + clamp_val(volume, 0.0f, 1.5f);

        auto claim_slot = [&](ActiveVoice& av) -> ActiveVoice* {
            av.in_use = true;
            av.priority = pval;
            av.effective_vol = volume;
            av.start_sim_time = current_time_sec;
            av.seq_id = next_voice_seq++;
            av.clip_name = clip_name;
            return &av;
        };

        auto steal_slot = [&](ActiveVoice& av) -> ActiveVoice* {
            with_telemetry([](AcousticDebugTelemetry& t) {
                ++t.voices_stolen_total;
            });
            if (av.format_key == key && av.voice) {
                return claim_slot(av);
            }
            if (av.voice) {
                av.voice->Stop(0);
                av.voice->FlushSourceBuffers();
                av.voice->DestroyVoice();
                av.voice = nullptr;
            }
            IXAudio2SourceVoice* v = nullptr;
            bool has_rev = false;
            if (SUCCEEDED(create_routed_source_voice(&v, wfx, XAUDIO2_VOICE_USEFILTER, 4.0f, true, &has_rev)) && v) {
                av.voice = v;
                av.format_key = key;
                av.has_reverb_send = has_rev;
                return claim_slot(av);
            }
            av.in_use = false;
            av.has_reverb_send = false;
            av.clip_name.clear();
            return nullptr;
        };

        // 1. Per-clip concurrency cap (both 1P full-auto tail control AND AI/world crowd control).
        //    Prevents 20-40 overlapping 1.4s-3.7s tails of the same WAV from jamming the mixer or
        //    clipping into Windows WASAPI limiter ducking. When at cap, cleanly steals the oldest/quietest
        //    playing tail of THAT SAME clip (zero format rebuild, 0% 1P drops!).
        {
            const size_t cap = clip_concurrency_cap(clip_name, is_1p);
            size_t same_count = 0u;
            ActiveVoice* worst_same = nullptr;
            float worst_same_score = 1e9f;
            for (auto& av : voice_pool) {
                if (!av.in_use || !av.voice) continue;
                const bool av_is_1p = (av.priority >= static_cast<uint8_t>(VoicePriority::Critical1P));
                if (av_is_1p != is_1p) continue;
                if (av.clip_name == clip_name) {
                    ++same_count;
                    const float sc = voice_importance_score(av);
                    if (!worst_same || sc < worst_same_score - 1e-4f ||
                        (std::fabs(sc - worst_same_score) <= 1e-4f && av.seq_id < worst_same->seq_id)) {
                        worst_same = &av;
                        worst_same_score = sc;
                    }
                }
            }
            if (same_count >= cap && worst_same) {
                if (is_1p || incoming_score + 0.05f >= worst_same_score) {
                    return steal_slot(*worst_same);
                }
                with_telemetry([](AcousticDebugTelemetry& t) {
                    ++t.voices_dropped_total;
                });
                return nullptr;
            }
        }

        // 2. Free idle voice with identical WAVEFORMATEX (zero allocation / zero rebuild!)
        const bool world_has_headroom = is_1p || (out_active_world < kMaxWorldVoices);
        if (world_has_headroom) {
            for (auto& av : voice_pool) {
                if (!av.in_use && av.voice && av.format_key == key) {
                    return claim_slot(av);
                }
            }

            // 3. Grow pool up to kMaxVoices (96 total: 80 world + 16 reserved Critical1P)
            if (voice_pool.size() < kMaxVoices) {
                IXAudio2SourceVoice* v = nullptr;
                bool has_rev = false;
                if (SUCCEEDED(create_routed_source_voice(&v, wfx, XAUDIO2_VOICE_USEFILTER, 4.0f, true, &has_rev)) && v) {
                    ActiveVoice nav{};
                    nav.voice = v;
                    nav.format_key = key;
                    nav.has_reverb_send = has_rev;
                    voice_pool.push_back(std::move(nav));
                    return claim_slot(voice_pool.back());
                }
                with_telemetry([is_1p](AcousticDebugTelemetry& t) {
                    if (is_1p) ++t.player_1p_dropped_total;
                    ++t.voices_dropped_total;
                });
                return nullptr;
            }

            // 4. Reuse any idle voice of another format by recreating it
            for (auto& av : voice_pool) {
                if (!av.in_use && av.voice) {
                    av.voice->DestroyVoice();
                    av.voice = nullptr;
                    av.has_reverb_send = false;
                    IXAudio2SourceVoice* v = nullptr;
                    bool has_rev = false;
                    if (SUCCEEDED(create_routed_source_voice(&v, wfx, XAUDIO2_VOICE_USEFILTER, 4.0f, true, &has_rev)) && v) {
                        av.voice = v;
                        av.format_key = key;
                        av.has_reverb_send = has_rev;
                        return claim_slot(av);
                    }
                    with_telemetry([is_1p](AcousticDebugTelemetry& t) {
                        if (is_1p) ++t.player_1p_dropped_total;
                        ++t.voices_dropped_total;
                    });
                    return nullptr;
                }
            }
        }

        // 5. Pool saturated (or world tier at 80/80 cap): Age-Decayed Priority Voice Stealing!
        //    - World sounds NEVER steal a Critical1P voice.
        //    - Prefer a matching-format victim within +0.20 score to avoid voice recreation overhead.
        //    - Critical1P sounds ALWAYS steal the lowest-score voice (never starved!).
        ActiveVoice* best_any = nullptr;
        float best_any_score = 1e9f;
        ActiveVoice* best_same_fmt = nullptr;
        float best_same_fmt_score = 1e9f;

        for (auto& av : voice_pool) {
            if (!av.in_use || !av.voice) continue;
            if (!is_1p && av.priority >= static_cast<uint8_t>(VoicePriority::Critical1P)) {
                continue; // Never steal reserved 1P/player feedback voices for world AI!
            }
            if (!is_vital && av.priority >= static_cast<uint8_t>(VoicePriority::PlayerVital)) {
                continue; // Never steal PlayerVital (getting hit / kill confirm / RWR) for non-vital 1P sounds!
            }
            const float sc = voice_importance_score(av);
            if (!best_any || sc < best_any_score - 1e-4f ||
                (std::fabs(sc - best_any_score) <= 1e-4f && av.seq_id < best_any->seq_id)) {
                best_any = &av;
                best_any_score = sc;
            }
            if (av.format_key == key) {
                if (!best_same_fmt || sc < best_same_fmt_score - 1e-4f ||
                    (std::fabs(sc - best_same_fmt_score) <= 1e-4f && av.seq_id < best_same_fmt->seq_id)) {
                    best_same_fmt = &av;
                    best_same_fmt_score = sc;
                }
            }
        }

        ActiveVoice* victim = best_any;
        float victim_score = best_any_score;
        if (best_same_fmt && best_same_fmt_score <= best_any_score + 0.20f) {
            victim = best_same_fmt;
            victim_score = best_same_fmt_score;
        }

        if (victim && (is_1p || incoming_score >= victim_score - 0.05f)) {
            return steal_slot(*victim);
        }

        with_telemetry([is_1p](AcousticDebugTelemetry& t) {
            if (is_1p) ++t.player_1p_dropped_total;
            ++t.voices_dropped_total;
        });
        return nullptr;
    }

    void apply_lpf(IXAudio2SourceVoice* voice, uint32_t sample_rate, float cutoff_hz) {
        if (!voice || sample_rate == 0u) return;
        const float safe_cutoff = sanitize_clamp(cutoff_hz, 120.0f, 20000.0f, 20000.0f);
        XAUDIO2_FILTER_PARAMETERS fp{};
        fp.Type = LowPassFilter;
        fp.OneOverQ = 1.0f;
        const float sr = static_cast<float>(sample_rate);
        if (safe_cutoff >= 19500.0f || safe_cutoff >= sr * 0.45f) {
            fp.Frequency = 1.0f; // Wide-open bypass for crisp 1P & close-range sounds
        } else {
            const float ratio = clamp_val(safe_cutoff / sr, 0.002f, 0.45f);
            fp.Frequency = clamp_val(2.0f * std::sin(kPi * ratio), 0.01f, 1.0f);
        }
        voice->SetFilterParameters(&fp);
    }

    void apply_send_lpf(IXAudio2SourceVoice* voice, uint32_t sample_rate,
                        float dry_cutoff_hz, float wet_cutoff_hz, bool has_reverb_send) {
        if (!voice || sample_rate == 0u) return;
        auto make_fp = [&](float cutoff_hz) -> XAUDIO2_FILTER_PARAMETERS {
            const float safe_cutoff = sanitize_clamp(cutoff_hz, 120.0f, 20000.0f, 20000.0f);
            XAUDIO2_FILTER_PARAMETERS fp{};
            fp.Type = LowPassFilter;
            fp.OneOverQ = 1.0f;
            const float sr = static_cast<float>(sample_rate);
            if (safe_cutoff >= 19500.0f || safe_cutoff >= sr * 0.45f) {
                fp.Frequency = 1.0f;
            } else {
                const float ratio = clamp_val(safe_cutoff / sr, 0.002f, 0.45f);
                fp.Frequency = clamp_val(2.0f * std::sin(kPi * ratio), 0.01f, 1.0f);
            }
            return fp;
        };
        if (has_reverb_send && master && reverb_submix) {
            const XAUDIO2_FILTER_PARAMETERS dry_fp = make_fp(dry_cutoff_hz);
            const XAUDIO2_FILTER_PARAMETERS wet_fp = make_fp(wet_cutoff_hz);
            voice->SetOutputFilterParameters(master, &dry_fp);
            voice->SetOutputFilterParameters(reverb_submix, &wet_fp);
        } else {
            const XAUDIO2_FILTER_PARAMETERS fp = make_fp(dry_cutoff_hz);
            voice->SetFilterParameters(&fp);
        }
    }

    void play_one_shot_filtered(const std::string& raw_name, float volume, float pitch, float pan,
                                float lpf_cutoff_hz, VoicePriority prio = VoicePriority::MidWorld,
                                float wet_volume = 0.0f) {
        const float safe_vol = sanitize_clamp(volume, 0.0f, 2.0f, 0.0f);
        const float safe_wet = sanitize_clamp(wet_volume, 0.0f, 2.0f, 0.0f);
        if (safe_vol <= 0.0005f && safe_wet <= 0.0005f) return;
        const float safe_pitch = sanitize_clamp(pitch, 0.25f, 3.5f, 1.0f);
        const float safe_pan = sanitize_clamp(pan, -1.0f, 1.0f, 0.0f);
        const float safe_lpf = sanitize_clamp(lpf_cutoff_hz, 120.0f, 20000.0f, 20000.0f);

        const std::string name = resolve_clip_key(raw_name);
        auto it = clips.find(name);
        if (it == clips.end()) return;

        const SoundClip& clip = it->second;
        if (clip.pcm.empty()) return;
        if (prio >= VoicePriority::Critical1P && name.rfind("wep_tail_", 0) != 0) {
            with_telemetry([&name](AcousticDebugTelemetry& t) {
                std::snprintf(t.last_player_clip, sizeof(t.last_player_clip), "%s", name.c_str());
            });
        }

        uint32_t active_world = 0u;
        ActiveVoice* slot = nullptr;
        if (initialized && xaudio) {
            slot = acquire_voice(clip.wfx, name, prio, safe_vol, active_world);
            if (!slot || !slot->voice) return;
        }

        // Sprint 49+53+55: Turncoat HDR-style dynamic world headroom scaling + Visceral Focus Ducking!
        //   - PlayerVital gets up to 1.75x headroom AND ducks distant/mid world voices down to 0.34x for 0.32s.
        //   - Tier 3+ (Critical1P & PlayerVital) ALWAYS play at full un-ducked clarity!
        float final_vol = safe_vol;
        float final_wet = safe_wet;
        if (prio == VoicePriority::PlayerVital) {
            const bool is_pain_hit =
                (raw_name.rfind("player_hit", 0) == 0) ||
                (raw_name.rfind("veh_hull_hit", 0) == 0) ||
                (raw_name.rfind("veh_armor_hit", 0) == 0) ||
                (raw_name == "veh_interior_armor") ||
                (raw_name.rfind("getting_killed", 0) == 0);
            if (is_pain_hit) {
                hdr_duck_until_sec = std::max(hdr_duck_until_sec, current_time_sec + 0.32f);
                final_vol *= 1.28f;
            } else if (raw_name == "kill_confirm" || raw_name == "headshot_kill" ||
                       raw_name.rfind("hitmarker", 0) == 0 || raw_name == "veh_hit_confirm") {
                hdr_duck_until_sec = std::max(hdr_duck_until_sec, current_time_sec + 0.22f);
                final_vol *= 1.18f;
            }
        } else if (prio < VoicePriority::Critical1P) {
            const float crowd_scale = 1.0f / std::sqrt(1.0f + 0.09f * world_crowd);
            final_vol *= crowd_scale;
            final_wet *= crowd_scale;
            if (current_time_sec < hdr_duck_until_sec) {
                const float rem = clamp_val((hdr_duck_until_sec - current_time_sec) / 0.32f, 0.0f, 1.0f);
                const float duck_floor = (prio == VoicePriority::HighImpact) ? 0.58f : 0.34f;
                const float duck_mul = lerp(1.0f, duck_floor, rem);
                final_vol *= duck_mul;
                final_wet *= duck_mul;
            }
            if (radio_playing) {
                const float radio_mul = (prio == VoicePriority::HighImpact) ? 0.85f : 0.72f;
                final_vol *= radio_mul;
                final_wet *= radio_mul;
            }
        }
        const float max_gain = (prio == VoicePriority::PlayerVital) ? 1.75f : 1.25f;
        const float clamped_vol = sanitize_clamp(final_vol, 0.0f, max_gain, 0.0f);
        const float clamped_wet = sanitize_clamp(final_wet, 0.0f, 1.25f, 0.0f);

        capture_push_oneshot(clip, clamped_vol, safe_pitch, safe_pan, safe_lpf, clamped_wet);

        if (!initialized || !xaudio || !slot || !slot->voice) return;

        IXAudio2SourceVoice* voice = slot->voice;
        voice->Stop(0);
        voice->FlushSourceBuffers();
        voice->SetVolume(1.0f);
        voice->SetFrequencyRatio(safe_pitch);
        apply_spatial_sends(voice, clip.wfx.nChannels, safe_pan, clamped_vol, clamped_wet, slot->has_reverb_send);
        apply_send_lpf(voice, clip.wfx.nSamplesPerSec, safe_lpf,
                       std::max(safe_lpf, 2400.0f), slot->has_reverb_send);

        XAUDIO2_BUFFER buf{};
        buf.AudioBytes = static_cast<UINT32>(clip.pcm.size());
        buf.pAudioData = clip.pcm.data();
        buf.Flags = XAUDIO2_END_OF_STREAM;

        if (SUCCEEDED(voice->SubmitSourceBuffer(&buf))) {
            voice->Start(0);
        } else {
            slot->in_use = false;
            slot->clip_name.clear();
            with_telemetry([prio](AcousticDebugTelemetry& t) {
                if (prio >= VoicePriority::Critical1P) ++t.player_1p_dropped_total;
                ++t.voices_dropped_total;
            });
        }
    }

    void schedule_delayed_event(DelayedAcousticEvent ev) {
        if (!std::isfinite(ev.volume) || !std::isfinite(ev.wet_volume) || !std::isfinite(ev.play_time_sec)) return;
        ev.volume = sanitize_clamp(ev.volume, 0.0f, 2.0f, 0.0f);
        ev.secondary_volume = sanitize_clamp(ev.secondary_volume, 0.0f, 2.0f, 0.0f);
        ev.wet_volume = sanitize_clamp(ev.wet_volume, 0.0f, 2.0f, 0.0f);
        ev.pitch = sanitize_clamp(ev.pitch, 0.25f, 3.5f, 1.0f);
        ev.lpf_cutoff_hz = sanitize_clamp(ev.lpf_cutoff_hz, 120.0f, 20000.0f, 20000.0f);
        if (delayed_queue.size() >= kMaxDelayedEvents) {
            // Evict quietest lower-priority event if incoming event is more significant
            size_t victim = delayed_queue.size();
            float worst_score = static_cast<float>(ev.priority) * 0.75f + ev.volume + (ev.is_explosion ? 0.5f : 0.0f);
            for (size_t i = 0; i < delayed_queue.size(); ++i) {
                const float sc = static_cast<float>(delayed_queue[i].priority) * 0.75f +
                                 delayed_queue[i].volume + (delayed_queue[i].is_explosion ? 0.5f : 0.0f);
                if (sc < worst_score) {
                    worst_score = sc;
                    victim = i;
                }
            }
            if (victim < delayed_queue.size()) {
                delayed_queue[victim] = ev;
            }
        } else {
            delayed_queue.push_back(ev);
        }
        const uint32_t qsz = static_cast<uint32_t>(delayed_queue.size());
        with_telemetry([qsz](AcousticDebugTelemetry& t) {
            t.pending_delayed_events = qsz;
            ++t.scheduled_delayed_total;
        });
    }

    void pump_delayed_events() {
        if (delayed_queue.empty()) {
            with_telemetry([](AcousticDebugTelemetry& t) {
                t.pending_delayed_events = 0u;
            });
            return;
        }
        std::vector<DelayedAcousticEvent> ready;
        ready.reserve(16u);
        size_t write_idx = 0;
        for (size_t i = 0; i < delayed_queue.size(); ++i) {
            DelayedAcousticEvent& ev = delayed_queue[i];
            if (current_time_sec + 1e-4f >= ev.play_time_sec) {
                // Drop stale backlog (>0.50s past due, e.g. after alt-tab/hitch) so bursts never dump all at once
                if (current_time_sec - ev.play_time_sec <= 0.50f) {
                    ready.push_back(std::move(ev));
                }
            } else {
                if (write_idx != i) {
                    delayed_queue[write_idx] = std::move(delayed_queue[i]);
                }
                ++write_idx;
            }
        }
        delayed_queue.resize(write_idx);

        // Sort ready arrivals highest-priority / loudest first and cap per-frame burst to 10 voices
        // so simultaneous distant sound waves never starve close combat or clip the master bus!
        if (ready.size() > 1u) {
            std::stable_sort(ready.begin(), ready.end(),
                             [](const DelayedAcousticEvent& a, const DelayedAcousticEvent& b) {
                                 const float sa = static_cast<float>(a.priority) * 0.75f + a.volume + (a.is_explosion ? 0.5f : 0.0f);
                                 const float sb = static_cast<float>(b.priority) * 0.75f + b.volume + (b.is_explosion ? 0.5f : 0.0f);
                                 return sa > sb;
                             });
        }
        const size_t dispatch_n = std::min<size_t>(10u, ready.size());
        uint32_t dispatched_inc = 0u;
        uint32_t distant_layers_inc = 0u;
        uint32_t wep_tails_inc = 0u;
        const std::string* last_distant_wep = nullptr;
        for (size_t i = 0; i < dispatch_n; ++i) {
            const DelayedAcousticEvent& ev = ready[i];
            // Recompute stereo pan against CURRENT listener orientation at arrival time
            const Vec3 delta = ev.source_pos - listener_pos;
            const float dist = length(delta);
            float pan = 0.0f;
            if (dist > 0.25f) {
                const Vec3 dir = delta / dist;
                const float near_blend = saturate(dist / 2.5f);
                pan = clamp_val(dot(dir, listener_right), -1.0f, 1.0f) * near_blend;
            }
            play_one_shot_filtered(ev.sound_name, ev.volume, ev.pitch, pan, ev.lpf_cutoff_hz,
                                   static_cast<VoicePriority>(ev.priority), ev.wet_volume);
            if (!ev.secondary_sound_name.empty() && ev.secondary_volume > 0.004f) {
                play_one_shot_filtered(ev.secondary_sound_name, ev.secondary_volume, ev.pitch, pan,
                                       ev.lpf_cutoff_hz, static_cast<VoicePriority>(ev.priority),
                                       ev.wet_volume * 0.28f);
                ++distant_layers_inc;
                if (ev.secondary_sound_name.rfind("wep_tail_", 0) == 0) {
                    ++wep_tails_inc;
                }
                const bool primary_is_wep_dist =
                    (ev.sound_name.rfind("wep_", 0) == 0 &&
                     ev.sound_name.find("_distant") != std::string::npos);
                last_distant_wep = (primary_is_wep_dist && ev.secondary_sound_name == "wep_noise_distant")
                    ? &ev.sound_name
                    : &ev.secondary_sound_name;
            }
            ++dispatched_inc;
        }
        const uint32_t remaining_q = static_cast<uint32_t>(delayed_queue.size());
        with_telemetry([remaining_q, dispatched_inc, distant_layers_inc, wep_tails_inc, last_distant_wep](AcousticDebugTelemetry& t) {
            t.distant_weapon_layers_total += distant_layers_inc;
            t.wep_tails_total += wep_tails_inc;
            if (last_distant_wep) {
                std::snprintf(t.last_distant_wep_clip, sizeof(t.last_distant_wep_clip), "%s", last_distant_wep->c_str());
            }
            t.dispatched_delayed_total += dispatched_inc;
            t.pending_delayed_events = remaining_q;
        });
    }

    void apply_spatial_sends(IXAudio2SourceVoice* voice, uint32_t src_channels, float pan,
                             float dry_gain, float wet_gain, bool has_reverb_send) {
        if (!voice || !master || src_channels == 0u) return;
        const float p = sanitize_clamp(pan, -1.0f, 1.0f, 0.0f);
        const float dg = std::max(0.0f, sanitize_float(dry_gain, 0.0f));
        auto set_matrix = [&](IXAudio2Voice* dst, uint32_t dst_ch, float left_g, float right_g, float mono_g) {
            const size_t total = static_cast<size_t>(src_channels) * static_cast<size_t>(dst_ch);
            float stack_mat[16]{};
            std::vector<float> heap_mat;
            float* mat = stack_mat;
            if (total > 16u) {
                heap_mat.assign(total, 0.0f);
                mat = heap_mat.data();
            }
            if (dst_ch == 1u) {
                const float g = (src_channels == 1u) ? mono_g : (mono_g * 0.5f);
                for (uint32_t c = 0; c < src_channels; ++c) mat[c] = g;
            } else {
                if (src_channels == 1u) {
                    mat[0] = left_g;
                    mat[1] = right_g;
                } else {
                    mat[0] = left_g;
                    mat[dst_ch + 1u] = right_g;
                }
            }
            voice->SetOutputMatrix(dst, src_channels, dst_ch, mat);
        };

        if (master_channels == 1u) {
            set_matrix(master, 1u, dg, dg, dg);
        } else {
            const float left = std::cos((p + 1.0f) * 0.25f * kPi) * dg;
            const float right = std::sin((p + 1.0f) * 0.25f * kPi) * dg;
            set_matrix(master, master_channels, left, right, dg);
        }

        if (has_reverb_send && reverb_submix) {
            const float wg = std::max(0.0f, sanitize_float(wet_gain, 0.0f));
            const float wp = p * 0.65f;
            if (reverb_channels == 1u) {
                set_matrix(reverb_submix, 1u, wg, wg, wg);
            } else {
                const float wl = std::cos((wp + 1.0f) * 0.25f * kPi) * wg;
                const float wr = std::sin((wp + 1.0f) * 0.25f * kPi) * wg;
                set_matrix(reverb_submix, reverb_channels, wl, wr, wg);
            }
        }
    }

    void apply_pan(IXAudio2SourceVoice* voice, uint32_t src_channels, float pan) {
        apply_spatial_sends(voice, src_channels, pan, 1.0f, 0.0f, false);
    }

    // Flush leftover real-time radio/delayed state when starting a fresh capture session
    void reset_for_capture(uint32_t sample_rate) {
        destroy_radio_voice();
        radio_queue.clear();
        delayed_queue.clear();
        pending_tank_reload_timers.clear();
        pending_casing_timers.clear();
        amb_wind_cd = 3.5f;
        casing_cd = 0.0f;
        dpv_passby_cd = 0.0f;
        wep_tail_1p_cd = 0.0f;
        with_telemetry([](AcousticDebugTelemetry& t) {
            t.pending_delayed_events = 0u;
        });
        {
            std::lock_guard<std::mutex> cap_lk(capture_mtx);
            capture.reset(sample_rate, get_env_reverb_preset(env_zone));
        }
    }

    void start_next_radio_if_ready() {
        const bool cap_active = is_capture_active();
        if (!initialized && !cap_active) return;

        if (radio_playing) {
            bool still_playing = false;
            if (cap_active) {
                still_playing = capture_is_loop_active("radio");
            } else if (initialized && radio_voice) {
                XAUDIO2_VOICE_STATE st{};
                radio_voice->GetState(&st);
                still_playing = (st.BuffersQueued > 0);
            }
            if (still_playing) {
                return; // Current radio callout still speaking — never overlap!
            }
            destroy_radio_voice();
        }

        while (!radio_queue.empty()) {
            QueuedRadio next = std::move(radio_queue.front());
            radio_queue.pop_front();

            auto it = clips.find(next.name);
            if (it == clips.end() || it->second.pcm.empty()) continue;
            const SoundClip& clip = it->second;
            const float vol = sanitize_clamp(next.volume, 0.0f, 1.5f, 0.0f);

            if (!initialized || !xaudio) {
                radio_playing = true;
                radio_active_name = next.name;
                capture_update_loop("radio", &clip, true, vol, 1.0f, 0.0f, 4200.0f, false);
                with_telemetry([&next](AcousticDebugTelemetry& t) {
                    std::snprintf(t.last_radio_clip, sizeof(t.last_radio_clip), "%s", next.name.c_str());
                    if (next.name.rfind("vo_", 0) == 0) {
                        ++t.vo_dispatched_total;
                    }
                });
                break;
            }

            IXAudio2SourceVoice* v = nullptr;
            if (FAILED(xaudio->CreateSourceVoice(&v, &clip.wfx, XAUDIO2_VOICE_USEFILTER, 2.0f)) || !v) {
                continue;
            }

            v->SetVolume(vol);
            apply_pan(v, clip.wfx.nChannels, 0.0f);
            apply_lpf(v, clip.wfx.nSamplesPerSec, 4200.0f);

            XAUDIO2_BUFFER buf{};
            buf.AudioBytes = static_cast<UINT32>(clip.pcm.size());
            buf.pAudioData = clip.pcm.data();
            buf.Flags = XAUDIO2_END_OF_STREAM;

            if (SUCCEEDED(v->SubmitSourceBuffer(&buf)) && SUCCEEDED(v->Start(0))) {
                radio_voice = v;
                radio_playing = true;
                radio_active_name = next.name;
                capture_update_loop("radio", &clip, true, vol, 1.0f, 0.0f, 4200.0f, false);
                with_telemetry([&next](AcousticDebugTelemetry& t) {
                    std::snprintf(t.last_radio_clip, sizeof(t.last_radio_clip), "%s", next.name.c_str());
                    if (next.name.rfind("vo_", 0) == 0) {
                        ++t.vo_dispatched_total;
                    }
                });
                break;
            }
            v->DestroyVoice();
        }
    }

    void tick_channels() {
        const bool cap_active = is_capture_active();
        if (!initialized && !cap_active) return;

        const auto now = std::chrono::steady_clock::now();
        const float wall_dt = clamp_val(
            std::chrono::duration<float>(now - last_tick_tp).count(),
            0.001f, 0.05f);
        last_tick_tp = now;
        const float dt = (cap_active && !initialized) ? sanitize_clamp(last_step_dt, 0.001f, 0.10f, 0.016f) : wall_dt;

        // 1. Radio queue pump
        start_next_radio_if_ready();

        // 2. Music smooth fade in / fade out (plus gentle radio ducking)
        if (music_playing) {
            const float duck = radio_playing ? 0.55f : 1.0f;
            const float goal = music_stopping ? 0.0f : (music_target_vol * duck);
            const float rate = music_stopping ? 3.5f : 2.5f;
            music_current_vol = lerp(music_current_vol, goal, saturate(dt * rate));
            if (music_stopping && music_current_vol < 0.004f) {
                destroy_music_voice();
                capture_update_loop("music", nullptr, false, 0.0f, 1.0f, 0.0f, 20000.0f, true);
            } else {
                const float mv = clamp_val(music_current_vol, 0.0f, 1.5f);
                if (music_voice) music_voice->SetVolume(mv);
                auto mit = clips.find(music_track_name);
                if (mit != clips.end()) {
                    capture_update_loop("music", &mit->second, true, mv, 1.0f, 0.0f, 20000.0f, true);
                }
            }
        }

        // 3. Dynamic 4,000-Soldier Ambient War Roar smooth volume scaling (+ radio & HDR ducking)
        if (roar_target_vol > 0.01f) {
            auto rit = clips.find("ambient_war_roar");
            const float radio_duck = radio_playing ? 0.68f : 1.0f;
            const float hdr_duck = (current_time_sec < hdr_duck_until_sec) ? 0.60f : 1.0f;
            const float eff_roar_target = roar_target_vol * radio_duck * hdr_duck;
            if (initialized && xaudio && !roar_voice && rit != clips.end() && !rit->second.pcm.empty()) {
                const SoundClip& clip = rit->second;
                if (SUCCEEDED(xaudio->CreateSourceVoice(&roar_voice, &clip.wfx, XAUDIO2_VOICE_USEFILTER, 2.0f)) && roar_voice) {
                    XAUDIO2_BUFFER buf{};
                    buf.AudioBytes = static_cast<UINT32>(clip.pcm.size());
                    buf.pAudioData = clip.pcm.data();
                    buf.LoopCount = XAUDIO2_LOOP_INFINITE;
                    if (SUCCEEDED(roar_voice->SubmitSourceBuffer(&buf))) {
                        roar_voice->SetVolume(0.0f);
                        roar_voice->Start(0);
                        roar_playing = true;
                    } else {
                        roar_voice->DestroyVoice();
                        roar_voice = nullptr;
                    }
                }
            }
            const float blend = (eff_roar_target > roar_current_vol) ? dt_smooth(dt, 2.4f) : dt_smooth(dt, 1.8f);
            roar_current_vol = lerp(roar_current_vol, eff_roar_target, blend);
            roar_playing = true;
            if (roar_voice) {
                roar_voice->Start(0);
                roar_voice->SetVolume(clamp_val(roar_current_vol, 0.0f, 1.0f));
            }
            if (rit != clips.end()) {
                capture_update_loop("roar", &rit->second, true, clamp_val(roar_current_vol, 0.0f, 1.0f),
                                    1.0f, 0.0f, 20000.0f, true);
            }
        } else if (roar_playing) {
            roar_current_vol = lerp(roar_current_vol, 0.0f, dt_smooth(dt, 3.0f));
            if (roar_current_vol < 0.004f) {
                if (roar_voice) roar_voice->Stop(0);
                roar_playing = false;
                roar_current_vol = 0.0f;
                capture_update_loop("roar", nullptr, false, 0.0f, 1.0f, 0.0f, 20000.0f, true);
            } else {
                if (roar_voice) roar_voice->SetVolume(roar_current_vol);
                auto rit = clips.find("ambient_war_roar");
                if (rit != clips.end()) {
                    capture_update_loop("roar", &rit->second, true, roar_current_vol, 1.0f, 0.0f, 20000.0f, true);
                }
            }
        }

        // 4. Sprint 11+27+29+30+M4: Smoothly fade all cockpit, ground, naval, turret, rotor, heartbeat, alarm & fire loops when paused / in menu
        if (listener_ticks_without_frame >= 2u) {
            update_jet_loop(false, 0.0f, 0.78f, 0.0f);
            update_spatial_heli_loop(false, heli_clip_key, 0.0f, 1.0f, 0.0f);
            update_loop_channel(heli_engine_ch, "heli_engine", false, "", 0.0f, 1.0f, 0.0f, 20000.0f, dt, true, true);
            update_loop_channel(heli_cockpit_ch, "heli_cockpit", false, "", 0.0f, 1.0f, 0.0f, 20000.0f, dt, false, true);
            update_loop_channel(jet_turbine_ch, "jet_turbine", false, "", 0.0f, 1.0f, 0.0f, 20000.0f, dt, true, true);
            update_loop_channel(jet_cockpit_ch, "jet_cockpit", false, "", 0.0f, 1.0f, 0.0f, 20000.0f, dt, false, true);
            update_loop_channel(jet_ab_ch, "jet_ab", false, "", 0.0f, 1.0f, 0.0f, 20000.0f, dt, true, true);
            update_loop_channel(ground_ext_ch, "ground_ext", false, "", 0.0f, 1.0f, 0.0f, 20000.0f, dt, true, true);
            update_loop_channel(ground_int_ch, "ground_int", false, "", 0.0f, 1.0f, 0.0f, 20000.0f, dt, false, true);
            update_loop_channel(ground_3p_ch, "ground_3p", false, "", 0.0f, 1.0f, 0.0f, 20000.0f, dt, true, true);
            update_loop_channel(boat_ch, "boat", false, "", 0.0f, 1.0f, 0.0f, 20000.0f, dt, true, true);
            update_loop_channel(turret_ch, "turret", false, "", 0.0f, 1.0f, 0.0f, 20000.0f, dt, true, true);
            update_loop_channel(env_bed_ch, "env_bed", false, "", 0.0f, 1.0f, 0.0f, 20000.0f, dt, false, true);
            update_loop_channel(dpv_loaded_ch, "dpv_loaded", false, "", 0.0f, 1.0f, 0.0f, 20000.0f, dt, true, true);
            update_loop_channel(veh_wheels_ch, "veh_wheels", false, "", 0.0f, 1.0f, 0.0f, 20000.0f, dt, true, true);
            update_chute_loop(false, 0.0f, 1.0f);
            update_heartbeat_loop(false, 0.0f, 0.88f);
            update_veh_alarm_loop(false, veh_alarm_clip_key, 0.0f);
            update_fire_crackle_loop(false, 0.0f, 0.0f);
        }
    }

    // Sprint 27: Dedicated TC Low-Health Cardiac Heartbeat Loop
    void update_heartbeat_loop(bool active, float target_vol, float target_pitch) {
        const float a_vol = dt_smooth(last_step_dt, 9.0f);
        const float a_pitch = dt_smooth(last_step_dt, 8.0f);
        auto it = clips.find("heartbeat_loop");
        const SoundClip* clip_ptr = (it != clips.end() && !it->second.pcm.empty()) ? &it->second : nullptr;

        if (active && target_vol > 0.008f) {
            heartbeat_current_vol = lerp(heartbeat_current_vol, sanitize_clamp(target_vol, 0.0f, 0.92f, 0.0f), a_vol);
            heartbeat_current_pitch = lerp(heartbeat_current_pitch, sanitize_clamp(target_pitch, 0.65f, 1.50f, 0.88f), a_pitch);
            with_telemetry([vol = heartbeat_current_vol, pitch = heartbeat_current_pitch](AcousticDebugTelemetry& t) {
                t.heartbeat_active = true;
                t.heartbeat_volume = vol;
                t.heartbeat_pitch = pitch;
            });

            capture_update_loop("heartbeat", clip_ptr, true, heartbeat_current_vol, heartbeat_current_pitch,
                                0.0f, 20000.0f, true);

            if (!initialized || !xaudio || !clip_ptr) return;
            const SoundClip& clip = *clip_ptr;

            if (!heartbeat_voice) {
                if (FAILED(xaudio->CreateSourceVoice(&heartbeat_voice, &clip.wfx, 0, 2.5f))) {
                    return;
                }
                XAUDIO2_BUFFER buf{};
                buf.AudioBytes = static_cast<UINT32>(clip.pcm.size());
                buf.pAudioData = clip.pcm.data();
                buf.LoopCount = XAUDIO2_LOOP_INFINITE;
                if (FAILED(heartbeat_voice->SubmitSourceBuffer(&buf))) {
                    heartbeat_voice->DestroyVoice();
                    heartbeat_voice = nullptr;
                    return;
                }
            }
            if (!heartbeat_playing) {
                heartbeat_voice->Start(0);
                heartbeat_playing = true;
            }
            heartbeat_voice->SetVolume(heartbeat_current_vol);
            heartbeat_voice->SetFrequencyRatio(heartbeat_current_pitch);
            apply_pan(heartbeat_voice, clip.wfx.nChannels, 0.0f);
        } else {
            heartbeat_current_vol *= std::exp(-11.0f * clamp_val(last_step_dt, 0.001f, 0.25f));
            heartbeat_current_pitch = lerp(heartbeat_current_pitch, sanitize_clamp(target_pitch, 0.65f, 1.50f, 0.88f), a_pitch);
            if (heartbeat_current_vol < 0.005f) {
                heartbeat_current_vol = 0.0f;
                with_telemetry([pitch = heartbeat_current_pitch](AcousticDebugTelemetry& t) {
                    t.heartbeat_active = false;
                    t.heartbeat_volume = 0.0f;
                    t.heartbeat_pitch = pitch;
                });
                capture_update_loop("heartbeat", nullptr, false, 0.0f, 1.0f, 0.0f, 20000.0f, true);
                if (heartbeat_voice && heartbeat_playing) {
                    heartbeat_voice->Stop(0);
                    heartbeat_playing = false;
                }
            } else {
                with_telemetry([vol = heartbeat_current_vol, pitch = heartbeat_current_pitch](AcousticDebugTelemetry& t) {
                    t.heartbeat_active = true;
                    t.heartbeat_volume = vol;
                    t.heartbeat_pitch = pitch;
                });
                capture_update_loop("heartbeat", clip_ptr, true, heartbeat_current_vol, heartbeat_current_pitch,
                                    0.0f, 20000.0f, true);
                if (heartbeat_voice && heartbeat_playing) {
                    heartbeat_voice->SetVolume(heartbeat_current_vol);
                    heartbeat_voice->SetFrequencyRatio(heartbeat_current_pitch);
                }
            }
        }
    }

    void update_jet_loop(bool active, float target_vol, float target_pitch, float target_pan,
                         const std::string& clip_key = "jet_engine", float target_lpf_hz = 20000.0f,
                         float wet_scale = 0.0f) {
        const std::string desired_key = clip_key.empty() ? std::string("jet_engine") : clip_key;
        auto it = clips.find(desired_key);
        if (it == clips.end() || it->second.pcm.empty()) {
            it = clips.find("jet_engine");
        }
        const SoundClip* clip_ptr = (it != clips.end() && !it->second.pcm.empty()) ? &it->second : nullptr;
        const std::string resolved_key = clip_ptr ? it->first : std::string();
        const float safe_wet = std::max(0.0f, sanitize_float(wet_scale, 0.0f));

        if (active && target_vol > 0.01f && clip_ptr) {
            float eff_vol = sanitize_clamp(target_vol, 0.0f, 1.25f, 0.0f);
            if (current_time_sec < hdr_duck_until_sec) {
                const float rem = clamp_val((hdr_duck_until_sec - current_time_sec) / 0.32f, 0.0f, 1.0f);
                eff_vol *= lerp(1.0f, 0.55f, rem);
            }
            if (radio_playing) eff_vol *= 0.72f;

            const float a_ctl = dt_smooth(last_step_dt, 10.0f);
            jet_current_vol = lerp(jet_current_vol, eff_vol, a_ctl);
            jet_current_pitch = lerp(jet_current_pitch, sanitize_clamp(target_pitch, 0.50f, 2.20f, 1.0f), a_ctl);
            jet_current_pan = lerp(jet_current_pan, sanitize_clamp(target_pan, -1.0f, 1.0f, 0.0f), dt_smooth(last_step_dt, 12.0f));
            jet_current_lpf_hz = lerp(jet_current_lpf_hz, sanitize_clamp(target_lpf_hz, 240.0f, 20000.0f, 20000.0f), a_ctl);
            with_telemetry([&resolved_key, lpf = jet_current_lpf_hz](AcousticDebugTelemetry& t) {
                std::snprintf(t.active_jet_clip, sizeof(t.active_jet_clip), "%s", resolved_key.c_str());
                t.active_jet_lpf_hz = lpf;
            });
            const float jet_wet = jet_current_vol * safe_wet;
            capture_update_loop("jet_ext", clip_ptr, true, jet_current_vol, jet_current_pitch,
                                jet_current_pan, jet_current_lpf_hz, true, jet_wet);
        } else {
            jet_current_vol *= std::exp(-10.0f * clamp_val(last_step_dt, 0.001f, 0.25f));
            jet_current_pitch = lerp(jet_current_pitch, 0.78f, dt_smooth(last_step_dt, 8.0f));
            if (jet_current_vol < 0.006f) {
                jet_current_vol = 0.0f;
                with_telemetry([](AcousticDebugTelemetry& t) {
                    t.active_jet_clip[0] = '\0';
                });
                capture_update_loop("jet_ext", nullptr, false, 0.0f, 0.78f, 0.0f, 20000.0f, true, 0.0f);
            } else {
                const float jet_wet = jet_current_vol * safe_wet;
                capture_update_loop("jet_ext", clip_ptr, true, jet_current_vol, jet_current_pitch,
                                    jet_current_pan, jet_current_lpf_hz, true, jet_wet);
            }
        }

        if (!initialized || !xaudio || !clip_ptr) return;
        const SoundClip& clip = *clip_ptr;

        if (active && target_vol > 0.01f) {
            if (jet_voice && jet_clip_key != resolved_key) {
                const float prev_v = jet_current_vol;
                destroy_jet_voice();
                jet_current_vol = prev_v * 0.5f;
            }
            if (!jet_voice) {
                jet_has_reverb_send = false;
                if (FAILED(create_routed_source_voice(&jet_voice, clip.wfx, XAUDIO2_VOICE_USEFILTER, 4.0f,
                                                      true, &jet_has_reverb_send))) {
                    return;
                }
                XAUDIO2_BUFFER buf{};
                buf.AudioBytes = static_cast<UINT32>(clip.pcm.size());
                buf.pAudioData = clip.pcm.data();
                buf.LoopCount = XAUDIO2_LOOP_INFINITE;
                if (FAILED(jet_voice->SubmitSourceBuffer(&buf))) {
                    jet_voice->DestroyVoice();
                    jet_voice = nullptr;
                    jet_has_reverb_send = false;
                    return;
                }
                jet_clip_key = resolved_key;
            }
            if (!jet_playing) {
                jet_voice->Start(0);
                jet_playing = true;
            }
            const float jet_wet = jet_current_vol * safe_wet;
            jet_voice->SetVolume(1.0f);
            jet_voice->SetFrequencyRatio(jet_current_pitch);
            apply_spatial_sends(jet_voice, clip.wfx.nChannels, jet_current_pan,
                                jet_current_vol, jet_wet, jet_has_reverb_send);
            apply_send_lpf(jet_voice, clip.wfx.nSamplesPerSec, jet_current_lpf_hz,
                           std::max(jet_current_lpf_hz, 2400.0f), jet_has_reverb_send);
        } else if (jet_voice && jet_playing) {
            if (jet_current_vol < 0.006f) {
                jet_voice->Stop(0);
                jet_playing = false;
                jet_current_vol = 0.0f;
            } else {
                const float jet_wet = jet_current_vol * safe_wet;
                jet_voice->SetVolume(1.0f);
                jet_voice->SetFrequencyRatio(jet_current_pitch);
                apply_spatial_sends(jet_voice, clip.wfx.nChannels, jet_current_pan,
                                    jet_current_vol, jet_wet, jet_has_reverb_send);
            }
        }
    }

    void update_chute_loop(bool active, float target_vol, float target_pitch) {
        auto it = clips.find("parachute_wind");
        const SoundClip* clip_ptr = (it != clips.end() && !it->second.pcm.empty()) ? &it->second : nullptr;
        const float a_ctl = dt_smooth(last_step_dt, 9.0f);

        if (active && target_vol > 0.01f && clip_ptr) {
            chute_current_vol = lerp(chute_current_vol, sanitize_clamp(target_vol, 0.0f, 1.0f, 0.0f), a_ctl);
            chute_current_pitch = lerp(chute_current_pitch, sanitize_clamp(target_pitch, 0.75f, 1.35f, 1.0f), a_ctl);
            capture_update_loop("chute", clip_ptr, true, chute_current_vol, chute_current_pitch, 0.0f, 20000.0f, true);
        } else {
            chute_current_vol *= std::exp(-11.0f * clamp_val(last_step_dt, 0.001f, 0.25f));
            if (chute_current_vol < 0.005f) {
                chute_current_vol = 0.0f;
                capture_update_loop("chute", nullptr, false, 0.0f, 1.0f, 0.0f, 20000.0f, true);
            } else {
                capture_update_loop("chute", clip_ptr, true, chute_current_vol, chute_current_pitch, 0.0f, 20000.0f, true);
            }
        }

        if (!initialized || !xaudio || !clip_ptr) return;
        const SoundClip& clip = *clip_ptr;

        if (active && target_vol > 0.01f) {
            if (!chute_voice) {
                if (FAILED(xaudio->CreateSourceVoice(&chute_voice, &clip.wfx, 0, 2.0f))) {
                    return;
                }
                XAUDIO2_BUFFER buf{};
                buf.AudioBytes = static_cast<UINT32>(clip.pcm.size());
                buf.pAudioData = clip.pcm.data();
                buf.LoopCount = XAUDIO2_LOOP_INFINITE;
                if (FAILED(chute_voice->SubmitSourceBuffer(&buf))) {
                    chute_voice->DestroyVoice();
                    chute_voice = nullptr;
                    return;
                }
            }
            if (!chute_playing) {
                chute_voice->Start(0);
                chute_playing = true;
            }
            chute_voice->SetVolume(chute_current_vol);
            chute_voice->SetFrequencyRatio(chute_current_pitch);
            apply_pan(chute_voice, clip.wfx.nChannels, 0.0f);
        } else if (chute_voice && chute_playing) {
            if (chute_current_vol < 0.005f) {
                chute_voice->Stop(0);
                chute_playing = false;
                chute_current_vol = 0.0f;
            } else {
                chute_voice->SetVolume(chute_current_vol);
            }
        }
    }

    void update_spatial_heli_loop(bool active, const std::string& clip_key, float target_vol, float target_pitch,
                                  float target_pan, float target_lpf_hz = 20000.0f,
                                  const std::string& tc_override_key = "", float wet_scale = 0.0f) {
        const std::string desired_key = clip_key.empty() ? std::string("apache_rotor") : clip_key;
        std::string physical_key = desired_key;
        if (!tc_override_key.empty() && has_non_procedural_clip(tc_override_key)) {
            physical_key = tc_override_key;
        } else if (desired_key == "apache_rotor" && has_non_procedural_clip("ah1z_rotor")) {
            physical_key = "ah1z_rotor";
        } else if (desired_key == "hind_rotor" && has_non_procedural_clip("mi28_rotor")) {
            physical_key = "mi28_rotor";
        } else if (desired_key == "blackhawk_rotor" && has_non_procedural_clip("uh1y_rotor")) {
            physical_key = "uh1y_rotor";
        }

        auto it = clips.find(physical_key);
        if ((it == clips.end() || it->second.pcm.empty()) && desired_key != physical_key) {
            it = clips.find(desired_key);
        }
        if ((it == clips.end() || it->second.pcm.empty()) && desired_key != "stealth_heli_rotor") {
            it = clips.find("apache_rotor");
        }
        const SoundClip* clip_ptr = (it != clips.end() && !it->second.pcm.empty()) ? &it->second : nullptr;
        const std::string resolved_key = clip_ptr ? it->first : std::string();
        const float safe_wet = std::max(0.0f, sanitize_float(wet_scale, 0.0f));
        const float safe_lpf = sanitize_clamp(target_lpf_hz, 240.0f, 20000.0f, 20000.0f);

        if (active && target_vol > 0.01f && clip_ptr) {
            with_telemetry([&desired_key, &resolved_key, safe_lpf](AcousticDebugTelemetry& t) {
                std::snprintf(t.active_heli_clip, sizeof(t.active_heli_clip), "%s", desired_key.c_str());
                std::snprintf(t.active_heli_tc_clip, sizeof(t.active_heli_tc_clip), "%s", resolved_key.c_str());
                t.active_heli_lpf_hz = safe_lpf;
            });

            float eff_vol = sanitize_clamp(target_vol, 0.0f, 1.2f, 0.0f);
            if (current_time_sec < hdr_duck_until_sec) {
                const float rem = clamp_val((hdr_duck_until_sec - current_time_sec) / 0.32f, 0.0f, 1.0f);
                eff_vol *= lerp(1.0f, 0.55f, rem);
            }
            if (radio_playing) eff_vol *= 0.72f;

            const float a_ctl = dt_smooth(last_step_dt, 10.0f);
            heli_current_vol = lerp(heli_current_vol, eff_vol, a_ctl);
            heli_current_pitch = lerp(heli_current_pitch, sanitize_clamp(target_pitch, 0.55f, 2.2f, 1.0f), a_ctl);
            heli_current_pan = lerp(heli_current_pan, sanitize_clamp(target_pan, -1.0f, 1.0f, 0.0f), dt_smooth(last_step_dt, 12.0f));
            const float heli_wet = heli_current_vol * safe_wet;
            capture_update_loop("heli_rotor", clip_ptr, true, heli_current_vol, heli_current_pitch,
                                heli_current_pan, safe_lpf, true, heli_wet);
        } else {
            heli_current_vol *= std::exp(-9.5f * clamp_val(last_step_dt, 0.001f, 0.25f));
            if (heli_current_vol < 0.008f) {
                heli_current_vol = 0.0f;
                with_telemetry([](AcousticDebugTelemetry& t) {
                    t.active_heli_clip[0] = '\0';
                    t.active_heli_tc_clip[0] = '\0';
                });
                capture_update_loop("heli_rotor", nullptr, false, 0.0f, 1.0f, 0.0f, 20000.0f, true, 0.0f);
            } else {
                const float heli_wet = heli_current_vol * safe_wet;
                capture_update_loop("heli_rotor", clip_ptr, true, heli_current_vol, heli_current_pitch,
                                    heli_current_pan, safe_lpf, true, heli_wet);
            }
        }

        if (!initialized || !xaudio || !clip_ptr) return;
        const SoundClip& clip = *clip_ptr;

        if (active && target_vol > 0.01f) {
            // Sprint 29: Cleanly recreate heli_voice whenever switching chopper rotor clips
            if (heli_voice && heli_clip_key != resolved_key) {
                const float prev_vol = heli_current_vol;
                destroy_heli_voice();
                heli_current_vol = prev_vol * 0.5f;
            }

            if (!heli_voice) {
                heli_has_reverb_send = false;
                if (FAILED(create_routed_source_voice(&heli_voice, clip.wfx, XAUDIO2_VOICE_USEFILTER, 4.0f,
                                                      true, &heli_has_reverb_send))) {
                    return;
                }
                XAUDIO2_BUFFER buf{};
                buf.AudioBytes = static_cast<UINT32>(clip.pcm.size());
                buf.pAudioData = clip.pcm.data();
                buf.LoopCount = XAUDIO2_LOOP_INFINITE;
                if (FAILED(heli_voice->SubmitSourceBuffer(&buf))) {
                    heli_voice->DestroyVoice();
                    heli_voice = nullptr;
                    heli_has_reverb_send = false;
                    return;
                }
                heli_clip_key = resolved_key;
            }
            if (!heli_playing) {
                heli_voice->Start(0);
                heli_playing = true;
            }
            const float heli_wet = heli_current_vol * safe_wet;
            heli_voice->SetVolume(1.0f);
            heli_voice->SetFrequencyRatio(heli_current_pitch);
            apply_spatial_sends(heli_voice, clip.wfx.nChannels, heli_current_pan,
                                heli_current_vol, heli_wet, heli_has_reverb_send);
            apply_send_lpf(heli_voice, clip.wfx.nSamplesPerSec, target_lpf_hz,
                           std::max(target_lpf_hz, 2400.0f), heli_has_reverb_send);
        } else if (heli_voice && heli_playing) {
            if (heli_current_vol < 0.008f) {
                heli_voice->Stop(0);
                heli_playing = false;
                heli_current_vol = 0.0f;
                with_telemetry([](AcousticDebugTelemetry& t) {
                    t.active_heli_clip[0] = '\0';
                    t.active_heli_tc_clip[0] = '\0';
                });
            } else {
                const float heli_wet = heli_current_vol * safe_wet;
                heli_voice->SetVolume(1.0f);
                apply_spatial_sends(heli_voice, clip.wfx.nChannels, heli_current_pan,
                                    heli_current_vol, heli_wet, heli_has_reverb_send);
            }
        }
    }

    // Sprint 30: Dedicated Looping Vehicle Critical Damage Alarm (veh_critical_alarm / aircraft_master_caution)
    void update_veh_alarm_loop(bool active, const std::string& clip_key, float target_vol) {
        const std::string desired_key = clip_key.empty() ? std::string("veh_critical_alarm") : clip_key;
        auto it = clips.find(desired_key);
        const SoundClip* clip_ptr = (it != clips.end() && !it->second.pcm.empty()) ? &it->second : nullptr;

        if (active && target_vol > 0.008f) {
            veh_alarm_current_vol = lerp(veh_alarm_current_vol, sanitize_clamp(target_vol, 0.0f, 1.0f, 0.0f), dt_smooth(last_step_dt, 14.0f));
            with_telemetry([&desired_key, vol = veh_alarm_current_vol](AcousticDebugTelemetry& t) {
                std::snprintf(t.active_veh_alarm_clip, sizeof(t.active_veh_alarm_clip), "%s", desired_key.c_str());
                t.active_veh_alarm_tier = 2u;
                t.veh_alarm_volume = vol;
            });
            capture_update_loop("veh_alarm", clip_ptr, true, veh_alarm_current_vol, 1.0f, 0.0f, 20000.0f, true);

            if (!initialized || !xaudio || !clip_ptr) return;
            const SoundClip& clip = *clip_ptr;

            if (veh_alarm_voice && veh_alarm_clip_key != desired_key) {
                const float prev_vol = veh_alarm_current_vol;
                destroy_veh_alarm_voice();
                veh_alarm_current_vol = prev_vol * 0.5f;
                with_telemetry([&desired_key, vol = veh_alarm_current_vol](AcousticDebugTelemetry& t) {
                    std::snprintf(t.active_veh_alarm_clip, sizeof(t.active_veh_alarm_clip), "%s", desired_key.c_str());
                    t.active_veh_alarm_tier = 2u;
                    t.veh_alarm_volume = vol;
                });
            }

            if (!veh_alarm_voice) {
                if (FAILED(xaudio->CreateSourceVoice(&veh_alarm_voice, &clip.wfx, 0, 2.0f))) {
                    return;
                }
                XAUDIO2_BUFFER buf{};
                buf.AudioBytes = static_cast<UINT32>(clip.pcm.size());
                buf.pAudioData = clip.pcm.data();
                buf.LoopCount = XAUDIO2_LOOP_INFINITE;
                if (FAILED(veh_alarm_voice->SubmitSourceBuffer(&buf))) {
                    veh_alarm_voice->DestroyVoice();
                    veh_alarm_voice = nullptr;
                    return;
                }
                veh_alarm_clip_key = desired_key;
            }
            if (!veh_alarm_playing) {
                veh_alarm_voice->Start(0);
                veh_alarm_playing = true;
            }
            veh_alarm_voice->SetVolume(veh_alarm_current_vol);
            veh_alarm_voice->SetFrequencyRatio(1.0f);
            apply_pan(veh_alarm_voice, clip.wfx.nChannels, 0.0f);
        } else {
            veh_alarm_current_vol *= std::exp(-14.0f * clamp_val(last_step_dt, 0.001f, 0.25f));
            if (veh_alarm_current_vol < 0.005f) {
                veh_alarm_current_vol = 0.0f;
                capture_update_loop("veh_alarm", nullptr, false, 0.0f, 1.0f, 0.0f, 20000.0f, true);
                if (veh_alarm_voice && veh_alarm_playing) {
                    veh_alarm_voice->Stop(0);
                    veh_alarm_playing = false;
                }
            } else {
                capture_update_loop("veh_alarm", clip_ptr, true, veh_alarm_current_vol, 1.0f, 0.0f, 20000.0f, true);
                if (veh_alarm_voice && veh_alarm_playing) {
                    veh_alarm_voice->SetVolume(veh_alarm_current_vol);
                }
            }
        }
    }

    // Sprint 30: Dedicated Looping Roaring Engine Fire / Burning Wreck Crackle Channel (Cockpit OR 3D 45m)
    void update_fire_crackle_loop(bool active, float target_vol, float target_pan, float wet_scale = 0.0f) {
        auto it = clips.find("fire_crackle");
        const SoundClip* clip_ptr = (it != clips.end() && !it->second.pcm.empty()) ? &it->second : nullptr;
        const float safe_wet = std::max(0.0f, sanitize_float(wet_scale, 0.0f));

        if (active && target_vol > 0.008f) {
            fire_loop_current_vol = lerp(fire_loop_current_vol, sanitize_clamp(target_vol, 0.0f, 1.0f, 0.0f), dt_smooth(last_step_dt, 11.0f));
            fire_loop_current_pan = lerp(fire_loop_current_pan, sanitize_clamp(target_pan, -1.0f, 1.0f, 0.0f), dt_smooth(last_step_dt, 12.0f));
            with_telemetry([vol = fire_loop_current_vol, pan = fire_loop_current_pan](AcousticDebugTelemetry& t) {
                t.fire_crackle_active = true;
                t.fire_crackle_volume = vol;
                t.fire_crackle_pan = pan;
            });
            const float fire_wet = fire_loop_current_vol * safe_wet;
            capture_update_loop("fire", clip_ptr, true, fire_loop_current_vol, 1.0f, fire_loop_current_pan, 20000.0f, true, fire_wet);

            if (!initialized || !xaudio || !clip_ptr) return;
            const SoundClip& clip = *clip_ptr;

            if (!fire_loop_voice) {
                fire_has_reverb_send = false;
                if (FAILED(create_routed_source_voice(&fire_loop_voice, clip.wfx, XAUDIO2_VOICE_USEFILTER, 2.0f,
                                                      true, &fire_has_reverb_send))) {
                    return;
                }
                XAUDIO2_BUFFER buf{};
                buf.AudioBytes = static_cast<UINT32>(clip.pcm.size());
                buf.pAudioData = clip.pcm.data();
                buf.LoopCount = XAUDIO2_LOOP_INFINITE;
                if (FAILED(fire_loop_voice->SubmitSourceBuffer(&buf))) {
                    fire_loop_voice->DestroyVoice();
                    fire_loop_voice = nullptr;
                    fire_has_reverb_send = false;
                    return;
                }
            }
            if (!fire_loop_playing) {
                fire_loop_voice->Start(0);
                fire_loop_playing = true;
            }
            fire_loop_voice->SetVolume(1.0f);
            fire_loop_voice->SetFrequencyRatio(1.0f);
            apply_spatial_sends(fire_loop_voice, clip.wfx.nChannels, fire_loop_current_pan,
                                fire_loop_current_vol, fire_wet, fire_has_reverb_send);
        } else {
            fire_loop_current_vol *= std::exp(-11.0f * clamp_val(last_step_dt, 0.001f, 0.25f));
            if (fire_loop_current_vol < 0.005f) {
                fire_loop_current_vol = 0.0f;
                fire_loop_current_pan = 0.0f;
                with_telemetry([](AcousticDebugTelemetry& t) {
                    t.fire_crackle_active = false;
                    t.fire_crackle_volume = 0.0f;
                    t.fire_crackle_pan = 0.0f;
                });
                capture_update_loop("fire", nullptr, false, 0.0f, 1.0f, 0.0f, 20000.0f, true, 0.0f);
                if (fire_loop_voice && fire_loop_playing) {
                    fire_loop_voice->Stop(0);
                    fire_loop_playing = false;
                }
            } else {
                const float fire_wet = fire_loop_current_vol * safe_wet;
                with_telemetry([vol = fire_loop_current_vol, pan = fire_loop_current_pan](AcousticDebugTelemetry& t) {
                    t.fire_crackle_active = true;
                    t.fire_crackle_volume = vol;
                    t.fire_crackle_pan = pan;
                });
                capture_update_loop("fire", clip_ptr, true, fire_loop_current_vol, 1.0f, fire_loop_current_pan, 20000.0f, true, fire_wet);
                if (fire_loop_voice && fire_loop_playing && clip_ptr) {
                    fire_loop_voice->SetVolume(1.0f);
                    apply_spatial_sends(fire_loop_voice, clip_ptr->wfx.nChannels, fire_loop_current_pan,
                                        fire_loop_current_vol, fire_wet, fire_has_reverb_send);
                }
            }
        }
    }
    bool load_ogg_sound_locked(const std::string& name, const std::vector<uint8_t>& ogg_bytes) {
        if (name.empty() || ogg_bytes.empty()) return false;

        const uint64_t h = hash_bytes(ogg_bytes.data(), ogg_bytes.size());
        auto it = clips.find(name);
        if (it != clips.end() && !it->second.is_procedural && it->second.source_hash == h) {
            return true; // Already decoded & loaded with identical content
        }

        WavSoundData wav;
        OggDecodeInfo info;
        std::string err;
        if (!DecodeOggToWav(ogg_bytes.data(), ogg_bytes.size(), name, wav, OggDecodeOptions{}, &info, &err)) {
            std::fprintf(stderr, "[Audio] OGG decode failed for '%s': %s\n", name.c_str(), err.c_str());
            return false;
        }

        return load_clip(name, wav, h, false);
    }

    void play_radio_locked(const std::string& name, float volume) {
        if ((!initialized && !is_capture_active()) || name.empty()) return;
        const float safe_vol = sanitize_clamp(volume, 0.0f, 1.5f, 0.0f);
        if (safe_vol <= 0.0005f) return;

        bool rejected = false;
        const char* mapped = ResolveTeamVoClipKey(name, last_player_team, &rejected);
        if (rejected) {
            with_telemetry([](AcousticDebugTelemetry& t) {
                ++t.radio_team_filtered_total;
            });
            return;
        }

        std::string chosen;
        if (mapped && *mapped && has_non_procedural_clip(mapped)) {
            chosen = mapped;
        } else if (clips.find(name) != clips.end()) {
            chosen = name;
        } else if (mapped && *mapped && clips.find(mapped) != clips.end()) {
            chosen = mapped;
        } else {
            return;
        }

        // Avoid duplicating the currently speaking or last queued identical callout
        if (radio_playing && radio_active_name == chosen && radio_queue.empty()) {
            return;
        }
        if (!radio_queue.empty() && radio_queue.back().name == chosen) {
            return;
        }
        if (radio_queue.size() >= 4u) {
            radio_queue.pop_front();
        }

        radio_queue.push_back({ chosen, safe_vol });
        start_next_radio_if_ready();
    }
};

AudioEngine::AudioEngine() : impl_(std::make_unique<Impl>()) {
    {
        std::lock_guard<std::mutex> lock(engine_registry_mutex());
        engine_registry()[this] = CaptureRegistryEntry{
            &impl_->capture, &impl_->capture_mtx, impl_.get(),
            &Impl::start_capture_cb, &Impl::advance_capture_cb,
            &Impl::has_clip_cb, &Impl::write_report_cb
        };
    }
    impl_->register_fallback_sounds();
}

AudioEngine::~AudioEngine() {
    Shutdown();
    std::lock_guard<std::mutex> lock(engine_registry_mutex());
    engine_registry().erase(this);
}

bool AudioEngine::Init(std::string* out_error) {
    std::lock_guard<std::mutex> lk(impl_->state_mtx);
    impl_->register_fallback_sounds();
    if (impl_->initialized) return true;

    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (SUCCEEDED(hr)) {
        impl_->com_initialized = true;
    } else if (hr != RPC_E_CHANGED_MODE) {
        if (out_error) *out_error = "CoInitializeEx failed";
        return false;
    }

    hr = XAudio2Create(&impl_->xaudio, 0, XAUDIO2_DEFAULT_PROCESSOR);
    if (FAILED(hr) || !impl_->xaudio) {
        if (out_error) *out_error = "XAudio2Create failed (running silent fallback)";
        return false;
    }

    hr = impl_->xaudio->CreateMasteringVoice(&impl_->master);
    if (FAILED(hr) || !impl_->master) {
        impl_->xaudio->Release();
        impl_->xaudio = nullptr;
        if (out_error) *out_error = "No audio output device available (running silent fallback)";
        return false;
    }

    XAUDIO2_VOICE_DETAILS details{};
    impl_->master->GetVoiceDetails(&details);
    impl_->master_channels = std::max<uint32_t>(1, details.InputChannels);
    impl_->master->SetVolume(impl_->master_volume);

    // R1.5: Environmental Reverb Submix (Mono/Stereo, [20000..48000] Hz, Stage 1 after stage-0 source voices)
    impl_->reverb_channels = (impl_->master_channels == 1u) ? 1u : 2u;
    impl_->reverb_sample_rate = clamp_val(
        details.InputSampleRate,
        static_cast<UINT32>(XAUDIO2FX_REVERB_MIN_FRAMERATE),
        static_cast<UINT32>(XAUDIO2FX_REVERB_MAX_FRAMERATE));
    IUnknown* reverb_apo = nullptr;
    if (SUCCEEDED(XAudio2CreateReverb(&reverb_apo, 0u)) && reverb_apo) {
        XAUDIO2_EFFECT_DESCRIPTOR eff_desc{};
        eff_desc.pEffect = reverb_apo;
        eff_desc.InitialState = TRUE;
        eff_desc.OutputChannels = impl_->reverb_channels;
        XAUDIO2_EFFECT_CHAIN eff_chain{};
        eff_chain.EffectCount = 1u;
        eff_chain.pEffectDescriptors = &eff_desc;

        XAUDIO2_SEND_DESCRIPTOR submix_send{ 0u, impl_->master };
        XAUDIO2_VOICE_SENDS submix_sends{ 1u, &submix_send };
        if (FAILED(impl_->xaudio->CreateSubmixVoice(&impl_->reverb_submix,
                                                    impl_->reverb_channels,
                                                    impl_->reverb_sample_rate,
                                                    0u, 1u, &submix_sends, &eff_chain))) {
            impl_->reverb_submix = nullptr;
        }
        reverb_apo->Release();
    }

    impl_->initialized = true;
    impl_->last_tick_tp = std::chrono::steady_clock::now();
    impl_->apply_environment_zone(impl_->env_zone);
    impl_->register_fallback_sounds();
    return true;
}

void AudioEngine::LoadLevelSounds(const LoadedLevel& level) {
    std::lock_guard<std::mutex> lk(impl_->state_mtx);
    if (impl_->enter_tc(level.map_name, &level)) {
        impl_->tc->Reset();
        impl_->tc->SetLevel(level);
    } else {
        impl_->leave_tc();
    }
    for (const auto& kv : level.wav_sounds) {
        if (kv.second.valid()) {
            impl_->load_clip(kv.first, kv.second, 0u, false);
        }
    }
    for (const auto& kv : level.ogg_sounds) {
        if (!kv.second.empty()) {
            impl_->load_ogg_sound_locked(kv.first, kv.second);
        }
    }
    impl_->register_fallback_sounds();
}

bool AudioEngine::LoadSound(const std::string& name, const WavSoundData& wav) {
    std::lock_guard<std::mutex> lk(impl_->state_mtx);
    return impl_->load_clip(name, wav, 0u, false);
}

bool AudioEngine::LoadOggSound(const std::string& name, const std::vector<uint8_t>& ogg_bytes) {
    std::lock_guard<std::mutex> lk(impl_->state_mtx);
    return impl_->load_ogg_sound_locked(name, ogg_bytes);
}

void AudioEngine::SetListener(Vec3 pos, Vec3 forward, Vec3 right, Vec3 velocity) {
    std::lock_guard<std::mutex> lk(impl_->state_mtx);
    impl_->listener_pos = sanitize_vec3(pos, impl_->listener_pos);
    impl_->listener_fwd = sanitize_dir(forward, { 0.0f, 0.0f, 1.0f });
    impl_->listener_right = sanitize_dir(right, { 1.0f, 0.0f, 0.0f });
    impl_->listener_vel = sanitize_vec3(velocity, { 0.0f, 0.0f, 0.0f });
    if (impl_->listener_ticks_without_frame < 10u) {
        ++impl_->listener_ticks_without_frame;
    }
    impl_->tick_channels();
}

void AudioEngine::SetOcclusionQuery(OcclusionQueryFn fn) {
    std::lock_guard<std::mutex> lock(impl_->occlusion_mtx);
    impl_->occlusion_query = std::move(fn);
    ++impl_->occlusion_cache_epoch;
}

void AudioEngine::SetGroundQuery(GroundQueryFn fn) {
    std::lock_guard<std::mutex> lk(impl_->state_mtx);
    impl_->ground_query = std::move(fn);
}

void AudioEngine::SetWayRoundQuery(WayRoundQueryFn fn) {
    std::lock_guard<std::mutex> lk(impl_->state_mtx);
    impl_->way_round_query = std::move(fn);
}

void AudioEngine::SetEnvironmentZone(AudioEnvZone zone) {
    std::lock_guard<std::mutex> lk(impl_->state_mtx);
    impl_->apply_environment_zone(zone);
}

void AudioEngine::PlaySpatial(const std::string& name, Vec3 world_pos, float volume, float pitch, float max_dist) {
    if (!is_vec3_finite(world_pos) || !std::isfinite(max_dist) || max_dist <= 0.1f) return;
    const float safe_vol = sanitize_clamp(volume, 0.0f, 2.0f, 0.0f);
    if (safe_vol <= 0.004f) return;
    const float safe_pitch = sanitize_clamp(pitch, 0.25f, 3.5f, 1.0f);

    float ref_dist = 9.5f;
    float eff_max = max_dist;
    const bool is_exp = (name == "explosion");
    if (is_exp) {
        ref_dist = 14.0f;
        eff_max = std::max(max_dist, 950.0f);
    } else if (name == "arty_whistle") {
        ref_dist = 85.0f;
    } else if (name == "rifle" || name == "mg" || name == "sniper" ||
               name == "rocket" || name == "stealth_heli_cannon" || name == "gau8") {
        // Sprint 36: Realistic outdoor firearm presence (24m ref_dist, >=320m max_dist)
        ref_dist = 24.0f;
        eff_max = std::max(max_dist, 320.0f);
    }

    Vec3 lis_pos{}, lis_fwd{ 0.0f, 0.0f, 1.0f }, lis_right{ 1.0f, 0.0f, 0.0f }, lis_vel{}, wind_v{};
    float cur_time = 0.0f;
    AudioEnvZone cur_zone = AudioEnvZone::Open;
    {
        std::lock_guard<std::mutex> lk(impl_->state_mtx);
        lis_pos = impl_->listener_pos;
        lis_fwd = impl_->listener_fwd;
        lis_right = impl_->listener_right;
        lis_vel = impl_->listener_vel;
        wind_v = impl_->wind_vel;
        cur_time = impl_->current_time_sec;
        cur_zone = impl_->env_zone;
    }

    SpatialParams sp = ComputeSpatialAudio(
        lis_pos, lis_fwd, lis_right, lis_vel,
        world_pos, { 0.0f, 0.0f, 0.0f }, eff_max, ref_dist, wind_v);
    if (!sp.audible) return;

    const float pre_occ_vol = safe_vol * sp.gain;
    if (pre_occ_vol <= 0.004f) return;

    const EnvReverbPreset zone_preset = get_env_reverb_preset(cur_zone);
    float occ = 1.0f;
    {
        OcclusionQueryFn fn_copy;
        uint32_t cur_epoch = 1u;
        {
            std::lock_guard<std::mutex> lock(impl_->occlusion_mtx);
            fn_copy = impl_->occlusion_query;
            cur_epoch = impl_->occlusion_cache_epoch;
        }
        if (fn_copy && sp.distance >= 1.5f) {
            uint32_t q = 0u, h = 0u;
            double ms = 0.0;
            occ = impl_->query_occlusion_budgeted(lis_pos, cur_time, world_pos, fn_copy, cur_epoch, q, h, ms, true);
        }
    }
    const float direct_occ_gain = (occ < 0.999f) ? lerp(0.14f, 1.0f, std::pow(occ, 0.90f)) : 1.0f;
    if (occ < 0.999f) {
        const float occ_lpf = clamp_val(260.0f * std::pow(18000.0f / 260.0f, occ), 240.0f, 20000.0f);
        sp.lpf_cutoff_hz = clamp_val(std::min(sp.lpf_cutoff_hz, occ_lpf), 240.0f, 20000.0f);
        sp.gain *= direct_occ_gain;
    }
    const float final_vol = pre_occ_vol * direct_occ_gain;
    const float wet_vol = pre_occ_vol * zone_preset.world_wet_send * ((occ < 0.999f) ? lerp(0.32f, 1.0f, occ) : 1.0f);
    if (final_vol <= 0.004f && wet_vol <= 0.004f) return;

    const VoicePriority prio =
        (is_exp || name == "arty_whistle" || name == "gau8" || name == "rocket" ||
         name == "sam_launch" || sp.distance < 35.0f)
            ? VoicePriority::HighImpact
            : ((sp.distance < 110.0f) ? VoicePriority::MidWorld : VoicePriority::DistantWorld);

    std::lock_guard<std::mutex> lk(impl_->state_mtx);
    if (sp.delay_sec > 0.015f) {
        DelayedAcousticEvent dev{};
        dev.sound_name = name;
        dev.source_pos = world_pos;
        dev.volume = final_vol;
        dev.wet_volume = wet_vol;
        dev.pitch = sanitize_clamp(safe_pitch * sp.doppler, 0.25f, 3.5f, 1.0f);
        dev.lpf_cutoff_hz = sp.lpf_cutoff_hz;
        dev.play_time_sec = impl_->current_time_sec + sp.delay_sec;
        dev.is_explosion = is_exp;
        dev.priority = static_cast<uint8_t>(prio);
        with_telemetry([occ, &sp](AcousticDebugTelemetry& t) {
            if (occ < 0.99f) ++t.occluded_events_total;
            t.last_scheduled_delay_sec = sp.delay_sec;
            t.last_scheduled_gain = sp.gain;
            t.last_scheduled_lpf_hz = sp.lpf_cutoff_hz;
        });
        impl_->schedule_delayed_event(dev);
        return;
    }

    if (occ < 0.99f) {
        with_telemetry([](AcousticDebugTelemetry& t) {
            ++t.occluded_events_total;
        });
    }
    impl_->play_one_shot_filtered(name, final_vol, safe_pitch * sp.doppler, sp.pan, sp.lpf_cutoff_hz, prio, wet_vol);
}

void AudioEngine::PlayOneShot(const std::string& name, float volume, float pitch, float pan) {
    const float safe_vol = sanitize_clamp(volume, 0.0f, 1.75f, 0.0f);
    if (safe_vol <= 0.0005f) return;
    const float safe_pitch = sanitize_clamp(pitch, 0.25f, 3.5f, 1.0f);
    const float safe_pan = sanitize_clamp(pan, -1.0f, 1.0f, 0.0f);
    std::lock_guard<std::mutex> lk(impl_->state_mtx);
    impl_->play_one_shot_filtered(name, safe_vol, safe_pitch, safe_pan, 20000.0f, VoicePriority::Critical1P);
}

void AudioEngine::PlayMusic(const std::string& name, float volume, bool loop) {
    std::lock_guard<std::mutex> lk(impl_->state_mtx);
    if (impl_->tc && impl_->tc->PlayMusic(name, volume)) {
        impl_->music_stopping = true;
        impl_->music_target_vol = 0.0f;
        return;
    }
    if (!impl_->initialized && !impl_->is_capture_active()) return;

    const float clamped_vol = sanitize_clamp(volume, 0.0f, 1.2f, 0.0f);
    if (impl_->music_playing && impl_->music_track_name == name) {
        impl_->music_stopping = false;
        impl_->music_target_vol = clamped_vol;
        return;
    }

    auto it = impl_->clips.find(name);
    if (it == impl_->clips.end() || it->second.pcm.empty()) {
        return;
    }

    impl_->destroy_music_voice();

    const SoundClip& clip = it->second;
    if (!impl_->initialized || !impl_->xaudio) {
        impl_->music_track_name = name;
        impl_->music_playing = true;
        impl_->music_stopping = false;
        impl_->music_current_vol = 0.01f;
        impl_->music_target_vol = clamped_vol;
        impl_->capture_update_loop("music", &clip, true, 0.01f, 1.0f, 0.0f, 20000.0f, loop);
        return;
    }

    IXAudio2SourceVoice* v = nullptr;
    if (FAILED(impl_->xaudio->CreateSourceVoice(&v, &clip.wfx, 0, 2.0f)) || !v) {
        return;
    }

    XAUDIO2_BUFFER buf{};
    buf.AudioBytes = static_cast<UINT32>(clip.pcm.size());
    buf.pAudioData = clip.pcm.data();
    buf.LoopCount = loop ? XAUDIO2_LOOP_INFINITE : 0u;
    if (!loop) buf.Flags = XAUDIO2_END_OF_STREAM;

    if (SUCCEEDED(v->SubmitSourceBuffer(&buf))) {
        v->SetVolume(0.01f); // Smooth fade-in via tick_channels()
        impl_->apply_pan(v, clip.wfx.nChannels, 0.0f);
        if (SUCCEEDED(v->Start(0))) {
            impl_->music_voice = v;
            impl_->music_track_name = name;
            impl_->music_playing = true;
            impl_->music_stopping = false;
            impl_->music_current_vol = 0.01f;
            impl_->music_target_vol = clamped_vol;
            impl_->capture_update_loop("music", &clip, true, 0.01f, 1.0f, 0.0f, 20000.0f, loop);
            return;
        }
    }
    v->DestroyVoice();
}

void AudioEngine::StopMusic() {
    std::lock_guard<std::mutex> lk(impl_->state_mtx);
    if (impl_->tc) impl_->tc->StopMusic();
    if (!impl_->music_playing) return;
    impl_->music_stopping = true;
    impl_->music_target_vol = 0.0f;
}

void AudioEngine::PlayRadio(const std::string& name, float volume) {
    std::lock_guard<std::mutex> lk(impl_->state_mtx);
    impl_->play_radio_locked(name, volume);
}

void AudioEngine::SetAmbientWarRoar(float intensity_0_to_1) {
    std::lock_guard<std::mutex> lk(impl_->state_mtx);
    const float clamped = sanitize_clamp(intensity_0_to_1, 0.0f, 1.0f, 0.0f);
    // Curve so quiet skirmishes stay subtle and 1,000-soldier clashes roll with thunder
    impl_->roar_target_vol = (clamped > 0.02f) ? (0.04f + 0.34f * std::pow(clamped, 0.85f)) : 0.0f;
}

void AudioEngine::SetMasterVolume(float vol) {
    std::lock_guard<std::mutex> lk(impl_->state_mtx);
    impl_->master_volume = sanitize_clamp(vol, 0.0f, 1.5f, impl_->master_volume);
    if (impl_->initialized && impl_->master) {
        impl_->master->SetVolume(impl_->master_volume);
    }
}

bool AudioEngine::ProcessTcAudio(const RenderFrameData& frame, AppScreen screen, Vec3 listener_velocity, float dt) {
    Impl& im = *impl_;
    {
        std::lock_guard<std::mutex> lk(im.state_mtx);
        if (!im.tc) return false;
        if (im.is_capture_active()) im.tc_out.Stop();
        else if (!im.tc_out.Running() && !im.tc_out.Start(im.xaudio, *im.tc)) return false;
        OcclusionQueryFn open;
        {
            std::lock_guard<std::mutex> lock(im.occlusion_mtx);
            open = im.occlusion_query;
        }
        im.tc->SetGround(im.ground_query);
        im.tc->SetWayRound(im.way_round_query);
        im.roar_target_vol = 0.0f;
        im.tc_rest.clear();
        const Vec3 velocity = sanitize_vec3(listener_velocity, {});
        const auto begin = std::chrono::steady_clock::now();
        if (im.tc_demo) {
            RenderFrameData f;
            f.camera_pos = frame.camera_pos;
            f.camera_fwd = frame.camera_fwd;
            f.camera_right = frame.camera_right;
            f.camera_up = frame.camera_up;
            f.hud = frame.hud;
            im.tc_demo->Step(dt, f);
            if (im.tc_demo->Part() != im.tc_part) {
                im.tc_part = im.tc_demo->Part();
                if (!im.tc_part.empty()) {
                    std::printf("[TC sound] demo: %s\n", im.tc_part.c_str());
                    if (im.tc_log.is_open()) im.tc_log << "== " << im.tc_part << "\n";
                }
            }
            im.tc->Frame(f, AppScreen::Playing, velocity, dt, {}, &im.tc_rest);
        } else {
            im.tc->Frame(frame, screen, velocity, dt, open, &im.tc_rest);
        }
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count();
        im.tc_ms += ms;
        im.tc_ms_most = std::max(im.tc_ms_most, ms);
        ++im.tc_frames;
        if (im.tc_log.is_open()) {
            char line[320];
            if (!im.tc_demo) LogTcReports(im.tc_log, im.tc->Now(), im.tc->Library(), frame);
            for (const AudioEvent& e : im.tc_rest) {
                std::snprintf(line, sizeof(line), "%9.3f > older sound engine: %u '%s'\n", im.tc->Now(), static_cast<uint32_t>(e.type), e.sound_name.c_str());
                im.tc_log << line;
            }
            if (static_cast<int>(im.tc->Now()) != static_cast<int>(im.tc->Now() - dt)) {
                const TcRuntimeStats s = im.tc->Runtime().Stats();
                std::snprintf(line, sizeof(line), "%9.3f = window %.1f dB held by %s, %d playing, low-pass %.0f Hz, screen %d, health %.0f, life %d\n", im.tc->Now(),
                              s.window_top, im.tc->Library().AssetName(s.loudest), s.instances, s.lowpass, static_cast<int>(screen), frame.hud.hp,
                              static_cast<int>(frame.hud.tc.life));
                im.tc_log << line;
            }
            for (const auto& t : im.tc->Runtime().TakeTrace()) {
                std::snprintf(line, sizeof(line), "%9.3f %-90s %s v%d at %.0f m, walls %.2f, %.1f\n", t.time, t.asset.c_str(), t.wave.c_str(), t.variation, t.distance,
                              t.occlusion, t.gain_db);
                im.tc_log << line;
            }
        }
    }
    for (const AudioEvent& e : im.tc_rest) {
        const std::string name = !e.sound_name.empty() ? e.sound_name : e.type == SoundEventType::StealthHeliCannon ? "stealth_heli_cannon" : "";
        if (name.empty()) continue;
        if (e.is_player) PlayOneShot(name, e.volume, e.pitch);
        else PlaySpatial(name, e.pos, e.volume, e.pitch, e.max_dist);
    }
    return true;
}

void AudioEngine::PlayUiSound(UiSound what) {
    std::lock_guard<std::mutex> lk(impl_->state_mtx);
    if (!impl_->tc) {
        impl_->play_menu_sound(what == UiSound::Highlight ? 0u : what == UiSound::Select ? 1u : 2u);
        return;
    }
    static_assert(static_cast<int>(UiSound::Assignments) == static_cast<int>(TcMetroAudio::Ui::Assignments));
    impl_->tc->Interface(static_cast<TcMetroAudio::Ui>(what));
}

void AudioEngine::SetMixOptions(float music, float speech, int speakers, bool enhanced_stereo, bool elevator_music) {
    std::lock_guard<std::mutex> lk(impl_->state_mtx);
    impl_->tc_options = {sanitize_clamp(music, 0.0f, 1.0f, 0.7f), sanitize_clamp(speech, 0.0f, 1.0f, 0.7f), clamp_val(speakers, 0, 4), enhanced_stereo, elevator_music};
    impl_->apply_tc_options();
}

void AudioEngine::BeginLevel(const std::string& map_name, bool music) {
    std::lock_guard<std::mutex> lk(impl_->state_mtx);
    Impl& im = *impl_;
    if (im.tc) im.tc->LeaveMatch();
    if (!music || !im.initialized || im.is_capture_active() || !im.enter_tc(map_name)) return;
    if (!im.tc_out.Running() && !im.tc_out.Start(im.xaudio, *im.tc)) return;
    im.tc->PlayMusic("music_loading", 1.0f);
}

bool AudioEngine::UsesTcSounds() const {
    std::lock_guard<std::mutex> lk(impl_->state_mtx);
    return impl_->tc != nullptr;
}

Vec3 AudioEngine::CameraShake() const {
    const std::unique_lock<std::mutex> lk(impl_->state_mtx, std::try_to_lock);
    return lk.owns_lock() && impl_->tc ? impl_->tc->Runtime().Shake() : Vec3{};
}

bool AudioEngine::StartTcSoundDemo(const std::string& part) {
    std::lock_guard<std::mutex> lk(impl_->state_mtx);
    if (!impl_->tc) return false;
    impl_->tc_demo = std::make_unique<TcSoundDemo>(impl_->tc->Library(), part);
    return !impl_->tc_demo->Done();
}

bool AudioEngine::StartTcSoundLog(const std::string& path) {
    std::lock_guard<std::mutex> lk(impl_->state_mtx);
    impl_->tc_log.open(path, std::ios::trunc);
    if (impl_->tc) impl_->tc->Runtime().EnableTrace(impl_->tc_log.is_open());
    return impl_->tc_log.is_open();
}

std::string AudioEngine::TcSoundReport() const {
    std::lock_guard<std::mutex> lk(impl_->state_mtx);
    if (!impl_->tc) return {};
    const TcAudioCounts& c = impl_->tc->Counts();
    const TcRuntimeStats s = impl_->tc->Runtime().Stats();
    char t[640];
    std::snprintf(t, sizeof(t),
                  "shots %u (played %u) impacts %u flybys %u steps %u voices %u announcements %u explosions %u named %u interface %u unknown %u | "
                  "started %d held back %d late %d playing %d | %.2f%% of a core, slowest block %.2f ms, gaps %u, peak %.2f (%.2f before the limiter, %.2f%% bent), %.0f MB | "
                  "%.3f ms a frame, slowest %.2f ms",
                  c.shots, c.guns, c.impacts, c.flybys, c.steps, c.voices, c.announcements, c.explosions, c.named, c.ui, c.unknown,
                  s.started, s.dropped, s.late, s.instances, 100.0f * s.cpu, impl_->tc_out.SlowestBlock(), impl_->tc_out.Gaps(), s.peak, s.raw_peak, 100.0f * s.limited,
                  static_cast<double>(impl_->tc->Store().BytesInMemory()) / 1.0e6, impl_->tc_ms / std::max(1u, impl_->tc_frames), impl_->tc_ms_most);
    return t;
}

void AudioEngine::ProcessFrameAudio(const RenderFrameData& frame) {
    std::unique_lock<std::mutex> lk(impl_->state_mtx);

    // Keep listener vectors, wind & acoustic simulation clock fresh (works even in silent fallback)
    impl_->listener_pos = sanitize_vec3(frame.camera_pos, impl_->listener_pos);
    impl_->listener_fwd = sanitize_dir(frame.camera_fwd, { 0.0f, 0.0f, 1.0f });
    impl_->listener_right = sanitize_dir(frame.camera_right, { 1.0f, 0.0f, 0.0f });
    impl_->wind_vel = GetWeatherWindVelocity(frame.weather);
    impl_->listener_ticks_without_frame = 0u;

    if (frame.audio_env_zone != impl_->last_frame_env_zone) {
        impl_->last_frame_env_zone = frame.audio_env_zone;
        impl_->apply_environment_zone(frame.audio_env_zone);
    }
    EnvReverbPreset zone_preset = get_env_reverb_preset(impl_->env_zone);
    with_telemetry([zone = impl_->env_zone, wet = zone_preset.world_wet_send](AcousticDebugTelemetry& t) {
        t.active_env_zone = static_cast<uint8_t>(zone);
        t.active_reverb_wet_mix = wet;
    });

    OcclusionQueryFn occ_fn_copy;
    uint32_t occ_epoch = 1u;
    {
        std::lock_guard<std::mutex> lock(impl_->occlusion_mtx);
        occ_fn_copy = impl_->occlusion_query;
        occ_epoch = impl_->occlusion_cache_epoch;
    }
    uint32_t occ_queries_this_frame = 0u;
    uint32_t occ_cache_hits = 0u;
    double occ_elapsed_ms = 0.0;

    const float step_dt = sanitize_clamp(frame.dt_sec, 0.001f, 0.25f, 0.016f);
    impl_->last_step_dt = step_dt;
    const float inv_dt = 1.0f / std::max(0.004f, step_dt);
    const float frame_time_sec = std::isfinite(frame.time_sec) ? frame.time_sec : impl_->current_time_sec;
    const float combat_intensity = sanitize_clamp(frame.combat_intensity, 0.0f, 1.0f, 0.0f);
    const uint8_t player_team = (frame.hud.player_team == 2u) ? 2u : 1u;
    impl_->last_player_team = player_team;

    if (frame_time_sec + 0.5f < impl_->current_time_sec) {
        impl_->delayed_queue.clear();
        impl_->pending_tank_reload_timers.clear();
        impl_->pending_casing_timers.clear();
        impl_->prev_turret_angles.clear();
        impl_->prev_ground_pos.clear();
        impl_->prev_heli_pos.clear();
        impl_->prev_jet_pos.clear();
        impl_->prev_cp_owners.clear();
        impl_->last_ai_gun_time = -1.0f;
        impl_->last_ai_exp_time = -1.0f;
        impl_->last_manual_reload_time = -10.0f;
        impl_->amb_exp_cd = 0.8f;
        impl_->amb_wind_cd = 3.5f;
        impl_->casing_cd = 0.0f;
        impl_->dpv_passby_cd = 0.0f;
        impl_->wep_tail_1p_cd = 0.0f;
        impl_->loop_occ_jet = 1.0f;
        impl_->loop_occ_heli = 1.0f;
        impl_->loop_occ_ground = 1.0f;
        impl_->loop_occ_boat = 1.0f;
        impl_->loop_occ_fire = 1.0f;
        impl_->vo_spot_cd = 0.0f;
        impl_->vo_obj_cd = 0.0f;
        impl_->vo_grenade_cd = 0.0f;
        impl_->vo_medic_cd = 0.0f;
        impl_->vo_ammo_cd = 0.0f;
        impl_->vo_reload_cd = 0.0f;
        impl_->vo_ticket_cd = 0.0f;
        impl_->prev_in_jet = false;
        impl_->prev_reload_progress = 0.0f;
        impl_->prev_spot_banner_timer = 0.0f;
        impl_->hdr_duck_until_sec = -1.0f;
        with_telemetry([](AcousticDebugTelemetry& t) {
            t.pending_delayed_events = 0u;
        });
    }
    impl_->current_time_sec = frame_time_sec;
    impl_->pump_delayed_events();

    impl_->casing_cd = std::max(0.0f, impl_->casing_cd - step_dt);
    impl_->dpv_passby_cd = std::max(0.0f, impl_->dpv_passby_cd - step_dt);
    impl_->wep_tail_1p_cd = std::max(0.0f, impl_->wep_tail_1p_cd - step_dt);
    impl_->amb_wind_cd = std::max(0.0f, impl_->amb_wind_cd - step_dt);

    // M4 (F16.1): Delayed 120mm tank breech reload clack after player tank_cannon shot
    for (size_t i = 0; i < impl_->pending_tank_reload_timers.size(); ) {
        impl_->pending_tank_reload_timers[i] -= step_dt;
        if (impl_->pending_tank_reload_timers[i] <= 0.0f) {
            impl_->play_one_shot_filtered("tank_reload", 0.78f, 1.0f, 0.0f, 20000.0f, VoicePriority::Critical1P);
            impl_->pending_tank_reload_timers[i] = impl_->pending_tank_reload_timers.back();
            impl_->pending_tank_reload_timers.pop_back();
        } else {
            ++i;
        }
    }

    // R1.5 (Section 12c/e): Delayed shell casing foley & L96 bolt action (separate from delayed_queue)
    for (size_t i = 0; i < impl_->pending_casing_timers.size(); ) {
        impl_->pending_casing_timers[i].delay_sec -= step_dt;
        if (impl_->pending_casing_timers[i].delay_sec <= 0.0f) {
            const auto& ct = impl_->pending_casing_timers[i];
            const float wet = ct.vol * zone_preset.fp_wet_send;
            impl_->play_one_shot_filtered(ct.clip_key, ct.vol, 1.0f, ct.pan, 20000.0f,
                                          VoicePriority::Critical1P, wet);
            if (ct.is_casing) {
                with_telemetry([](AcousticDebugTelemetry& t) {
                    ++t.shell_casings_total;
                });
            }
            impl_->pending_casing_timers[i] = impl_->pending_casing_timers.back();
            impl_->pending_casing_timers.pop_back();
        } else {
            ++i;
        }
    }

    const bool gameplay_active = (frame.screen == AppScreen::Playing || frame.screen == AppScreen::DeathCam);
    const bool is_1p_cockpit = (!frame.hud.vehicle_third_person && frame.hud.vehicle_cam_mode <= 1u) ||
                               (frame.active_cockpit_mesh_id >= 0);

    // R1.5 (Section 12a): Biome-aware subtle ambient beds & wind gusts
    if (gameplay_active) {
        const char* bed_candidates[2] = { nullptr, nullptr };
        switch (impl_->env_zone) {
            case AudioEnvZone::UrbanCanyon:
                bed_candidates[0] = "amb_urban_bed";
                bed_candidates[1] = "amb_office_courtyard";
                break;
            case AudioEnvZone::Interior:
                bed_candidates[0] = "amb_factory_hall";
                bed_candidates[1] = "amb_industry_bed";
                break;
            case AudioEnvZone::Coast:
                bed_candidates[0] = "amb_coast_bed";
                bed_candidates[1] = "amb_sea_open";
                break;
            case AudioEnvZone::Open:
            default:
                bed_candidates[0] = "amb_desert_bed";
                bed_candidates[1] = "amb_canals_bed";
                break;
        }
        std::string chosen_bed;
        for (const char* bk : bed_candidates) {
            if (bk && impl_->has_non_procedural_clip(bk)) {
                chosen_bed = bk;
                break;
            }
        }
        if (!chosen_bed.empty()) {
            const float bed_vol = (combat_intensity > 0.02f || frame.hud.in_vehicle_idx >= 0) ? 0.026f : 0.012f;
            impl_->update_loop_channel(impl_->env_bed_ch, "env_bed", true, chosen_bed,
                                       bed_vol, 1.0f, 0.0f, 20000.0f, step_dt, false, true, 0.08f, false, 0.0f);
            with_telemetry([&chosen_bed](AcousticDebugTelemetry& t) {
                std::snprintf(t.active_ambient_bed_clip, sizeof(t.active_ambient_bed_clip), "%s", chosen_bed.c_str());
            });
        } else {
            impl_->update_loop_channel(impl_->env_bed_ch, "env_bed", false, "", 0.0f, 1.0f, 0.0f, 20000.0f, step_dt, false, true);
            with_telemetry([](AcousticDebugTelemetry& t) {
                t.active_ambient_bed_clip[0] = '\0';
            });
        }

        if (impl_->amb_wind_cd <= 0.0f) {
            const char* wind_base = (impl_->env_zone == AudioEnvZone::UrbanCanyon || impl_->env_zone == AudioEnvZone::Interior)
                ? "amb_wind_city"
                : "amb_wind_sand";
            if (impl_->has_non_procedural_clip(std::string(wind_base) + "_0") ||
                impl_->has_non_procedural_clip(wind_base)) {
                const float wind_spd = length(impl_->wind_vel);
                const float wind_vol = 0.035f + 0.045f * saturate(wind_spd / 18.0f);
                impl_->play_one_shot_filtered(wind_base, wind_vol, 1.0f, 0.0f, 20000.0f,
                                              VoicePriority::DistantWorld, wind_vol * zone_preset.world_wet_send);
            }
            impl_->amb_wind_cd = 8.5f;
        }
    } else {
        impl_->update_loop_channel(impl_->env_bed_ch, "env_bed", false, "", 0.0f, 1.0f, 0.0f, 20000.0f, step_dt, false, true);
        with_telemetry([](AcousticDebugTelemetry& t) {
            t.active_ambient_bed_clip[0] = '\0';
        });
    }

    if (impl_->initialized || impl_->is_capture_active()) {
        impl_->tick_channels();
    }

    // Helper to look up player's occupied vehicle entry when present
    const VehicleRenderState* player_veh = nullptr;
    if (frame.hud.in_vehicle_idx >= 0) {
        for (const auto& v : frame.vehicles) {
            if (v.player_occupied || v.vehicle_id == frame.hud.in_vehicle_idx) {
                player_veh = &v;
                break;
            }
        }
    }

    // 1a. Sprint 11+12+M4(F16.1): Fighter Jet / A-10 Turbine, Cockpit, Afterburner & Front/Rear Aspect Flyby
    impl_->jet_startup_cd = std::max(0.0f, impl_->jet_startup_cd - step_dt);
    const bool in_jet = gameplay_active &&
                        ((frame.hud.flight.active && (frame.hud.flight.is_jet || frame.hud.flight.is_a10)) ||
                         (!frame.hud.flight.active && frame.hud.in_vehicle_idx >= 0 &&
                          (frame.hud.in_vehicle_kind == VehicleKind::Jet ||
                           frame.hud.in_vehicle_kind == VehicleKind::A10Warthog)));
    const bool use_tc_jet = !impl_->jet_engine_explicit_override &&
                             (impl_->clips.find("jet_ext_exhaust") != impl_->clips.end()) &&
                             (impl_->clips.find("jet_ext_turbine") != impl_->clips.end());

    if (in_jet && !impl_->prev_in_jet && !impl_->jet_engine_explicit_override && impl_->jet_startup_cd <= 0.0f) {
        if (impl_->clips.find("jet_int_startup") != impl_->clips.end()) {
            impl_->play_one_shot_filtered("jet_int_startup", 0.58f, 1.0f, 0.0f, 20000.0f, VoicePriority::Critical1P);
            with_telemetry([](AcousticDebugTelemetry& t) {
                ++t.jet_startup_total;
            });
            impl_->jet_startup_cd = 2.0f;
        }
    }
    impl_->prev_in_jet = in_jet;

    if (in_jet) {
        const float throttle = sanitize_clamp(frame.hud.flight.throttle_pct / 100.0f, 0.0f, 1.0f, 0.0f);
        const float hud_vspd = std::max(0.0f, sanitize_float(frame.hud.vehicle_speed, 0.0f));
        const float air_kts = std::max(0.0f, sanitize_float(frame.hud.flight.airspeed_kts, 0.0f));
        const float speed_mps = std::max(hud_vspd, air_kts * 0.514444f);
        const float speed_norm = saturate(speed_mps / 140.0f);
        const float drive = std::max(throttle, speed_norm * 0.65f);
        const float target_pitch = frame.hud.turbo_active
            ? lerp(1.26f, 1.44f, std::max(drive, 0.60f))
            : lerp(0.80f, 1.18f, drive);
        const float target_vol = 0.26f + 0.36f * drive + (frame.hud.turbo_active ? 0.24f : 0.0f);

        if (use_tc_jet) {
            const float canopy_lpf = is_1p_cockpit ? 2200.0f : 18000.0f;
            const float ext_vol = is_1p_cockpit ? (0.20f + 0.22f * drive) : target_vol;
            const bool ab_on = frame.hud.turbo_active || (throttle > 0.80f);
            impl_->update_jet_loop(true, ext_vol, target_pitch, 0.0f, "jet_ext_exhaust", canopy_lpf);
            impl_->update_loop_channel(impl_->jet_cockpit_ch, "jet_cockpit", true, "jet_int_cockpit",
                                       is_1p_cockpit ? (0.44f + 0.16f * drive) : 0.08f,
                                       lerp(0.92f, 1.08f, drive), 0.0f, 20000.0f, step_dt, false, true);
            impl_->update_loop_channel(impl_->jet_ab_ch, "jet_ab", ab_on, "jet_int_afterburner",
                                       is_1p_cockpit ? 0.54f : 0.72f,
                                       lerp(0.96f, 1.18f, drive), 0.0f,
                                       is_1p_cockpit ? 6500.0f : 19000.0f, step_dt, true, true);
            impl_->update_loop_channel(impl_->jet_turbine_ch, "jet_turbine", !is_1p_cockpit, "jet_ext_turbine",
                                       is_1p_cockpit ? 0.0f : (0.14f + 0.14f * drive),
                                       target_pitch, 0.0f, canopy_lpf, step_dt, true, true);
            with_telemetry([ab_on](AcousticDebugTelemetry& t) {
                std::snprintf(t.active_jet_cockpit_clip, sizeof(t.active_jet_cockpit_clip), "%s", "jet_int_cockpit");
                t.jet_afterburner_active = ab_on;
                if (ab_on) {
                    std::snprintf(t.active_jet_afterburner_clip, sizeof(t.active_jet_afterburner_clip), "%s", "jet_int_afterburner");
                } else {
                    t.active_jet_afterburner_clip[0] = '\0';
                }
            });
        } else {
            impl_->update_jet_loop(true, target_vol, target_pitch, 0.0f, "jet_engine", 20000.0f);
            impl_->update_loop_channel(impl_->jet_cockpit_ch, "jet_cockpit", false, "", 0.0f, 1.0f, 0.0f, 20000.0f, step_dt, false, true);
            impl_->update_loop_channel(impl_->jet_ab_ch, "jet_ab", false, "", 0.0f, 1.0f, 0.0f, 20000.0f, step_dt, true, true);
            impl_->update_loop_channel(impl_->jet_turbine_ch, "jet_turbine", false, "", 0.0f, 1.0f, 0.0f, 20000.0f, step_dt, true, true);
            with_telemetry([](AcousticDebugTelemetry& t) {
                t.active_jet_cockpit_clip[0] = '\0';
                t.active_jet_afterburner_clip[0] = '\0';
                t.jet_afterburner_active = false;
            });
        }
    } else if (gameplay_active) {
        // Check for nearest fast-flying Jet / A-10 nearby for 3D Doppler + aspect-angle flyby!
        float best_jet_gain = 0.0f;
        float best_jet_pan = 0.0f;
        float best_jet_pitch = 1.0f;
        float best_jet_lpf = 20000.0f;
        float best_aspect = 0.0f;
        bool best_turbo = false;
        Vec3 best_jet_pos{};
        for (const auto& v : frame.vehicles) {
            if (v.is_wreck || (v.kind != VehicleKind::Jet && v.kind != VehicleKind::A10Warthog)) continue;
            if (!is_vec3_finite(v.pos) || !std::isfinite(v.speed) || !std::isfinite(v.yaw)) continue;
            if (v.speed < 8.0f) {
                impl_->prev_jet_pos[v.vehicle_id] = v.pos;
                continue;
            }

            Vec3 est_vel{ std::sin(v.yaw) * v.speed, 0.0f, std::cos(v.yaw) * v.speed };
            auto pit = impl_->prev_jet_pos.find(v.vehicle_id);
            if (pit != impl_->prev_jet_pos.end()) {
                const Vec3 dp = v.pos - pit->second;
                if (length_sq(dp) < 1600.0f) {
                    est_vel = dp * inv_dt;
                }
            }
            impl_->prev_jet_pos[v.vehicle_id] = v.pos;

            const SpatialParams sp = ComputeSpatialAudio(
                impl_->listener_pos, impl_->listener_fwd, impl_->listener_right, impl_->listener_vel,
                v.pos, est_vel, 420.0f, 40.0f, impl_->wind_vel);
            if (sp.audible && sp.gain > best_jet_gain) {
                best_jet_gain = sp.gain;
                best_jet_pan = sp.pan;
                const float spd_pitch = lerp(0.85f, 1.25f, saturate(v.speed / 130.0f)) + (v.turbo_active ? 0.18f : 0.0f);
                best_jet_pitch = spd_pitch * sp.doppler;
                best_jet_lpf = sp.lpf_cutoff_hz;
                const Vec3 jet_fwd = sanitize_dir({ std::sin(v.yaw), 0.0f, std::cos(v.yaw) }, { 0.0f, 0.0f, 1.0f });
                const Vec3 to_listener = sanitize_dir(impl_->listener_pos - v.pos, { 0.0f, 0.0f, 1.0f });
                best_aspect = dot(jet_fwd, to_listener);
                best_turbo = v.turbo_active;
                best_jet_pos = v.pos;
            }
        }
        impl_->update_loop_channel(impl_->jet_cockpit_ch, "jet_cockpit", false, "", 0.0f, 1.0f, 0.0f, 20000.0f, step_dt, false, true);
        with_telemetry([](AcousticDebugTelemetry& t) {
            t.active_jet_cockpit_clip[0] = '\0';
        });

        if (best_jet_gain > 0.03f) {
            const Vec3 lis_snap = impl_->listener_pos;
            const float time_snap = impl_->current_time_sec;
            lk.unlock();
            const float target_jet_occ = impl_->query_occlusion_budgeted(
                lis_snap, time_snap, best_jet_pos, occ_fn_copy, occ_epoch, occ_queries_this_frame, occ_cache_hits, occ_elapsed_ms, true);
            lk.lock();
            zone_preset = get_env_reverb_preset(impl_->env_zone);
            impl_->loop_occ_jet = lerp(impl_->loop_occ_jet, target_jet_occ, Impl::dt_smooth(step_dt, 10.0f));
            const float jet_occ_gain = (impl_->loop_occ_jet < 0.999f) ? lerp(0.22f, 1.0f, impl_->loop_occ_jet) : 1.0f;
            if (impl_->loop_occ_jet < 0.999f) {
                const float occ_lpf = clamp_val(380.0f * std::pow(18000.0f / 380.0f, impl_->loop_occ_jet), 260.0f, 20000.0f);
                best_jet_lpf = std::min(best_jet_lpf, occ_lpf);
            }
            const float eff_jet_gain = best_jet_gain * jet_occ_gain;
            const float jet_wet_scale = zone_preset.world_wet_send;
            if (use_tc_jet) {
                const float front_w = saturate((best_aspect + 0.35f) / 1.35f);
                const float rear_w = saturate((0.45f - best_aspect) / 1.45f);
                const float rear_boost = best_turbo ? 1.32f : 1.0f;
                impl_->update_jet_loop(true, eff_jet_gain * 0.68f * rear_w * rear_boost,
                                       best_jet_pitch, best_jet_pan, "jet_ext_exhaust", best_jet_lpf, jet_wet_scale);
                impl_->update_loop_channel(impl_->jet_turbine_ch, "jet_turbine", front_w > 0.05f, "jet_ext_turbine",
                                           eff_jet_gain * 0.60f * front_w, best_jet_pitch, best_jet_pan, best_jet_lpf,
                                           step_dt, true, true, 1.25f, true, jet_wet_scale);
                impl_->update_loop_channel(impl_->jet_ab_ch, "jet_ab", best_turbo && rear_w > 0.15f, "jet_int_afterburner",
                                           eff_jet_gain * 0.45f * rear_w, best_jet_pitch, best_jet_pan, best_jet_lpf,
                                           step_dt, true, true, 1.25f, true, jet_wet_scale);
                with_telemetry([front_w, rear_w, best_turbo](AcousticDebugTelemetry& t) {
                    if (front_w > rear_w) {
                        std::snprintf(t.active_jet_clip, sizeof(t.active_jet_clip), "%s", "jet_ext_turbine");
                    }
                    t.jet_afterburner_active = best_turbo;
                    if (best_turbo) {
                        std::snprintf(t.active_jet_afterburner_clip, sizeof(t.active_jet_afterburner_clip), "%s", "jet_int_afterburner");
                    } else {
                        t.active_jet_afterburner_clip[0] = '\0';
                    }
                });
            } else {
                impl_->update_jet_loop(true, best_jet_gain * 0.65f, best_jet_pitch, best_jet_pan, "jet_engine", best_jet_lpf);
                impl_->update_loop_channel(impl_->jet_turbine_ch, "jet_turbine", false, "", 0.0f, 1.0f, 0.0f, 20000.0f, step_dt, true, true);
                impl_->update_loop_channel(impl_->jet_ab_ch, "jet_ab", false, "", 0.0f, 1.0f, 0.0f, 20000.0f, step_dt, true, true);
                with_telemetry([](AcousticDebugTelemetry& t) {
                    t.jet_afterburner_active = false;
                    t.active_jet_afterburner_clip[0] = '\0';
                });
            }
        } else {
            impl_->update_jet_loop(false, 0.0f, 0.78f, 0.0f, use_tc_jet ? "jet_ext_exhaust" : "jet_engine", 20000.0f);
            impl_->update_loop_channel(impl_->jet_turbine_ch, "jet_turbine", false, "", 0.0f, 1.0f, 0.0f, 20000.0f, step_dt, true, true);
            impl_->update_loop_channel(impl_->jet_ab_ch, "jet_ab", false, "", 0.0f, 1.0f, 0.0f, 20000.0f, step_dt, true, true);
            with_telemetry([](AcousticDebugTelemetry& t) {
                t.jet_afterburner_active = false;
                t.active_jet_afterburner_clip[0] = '\0';
            });
        }
    } else {
        impl_->update_jet_loop(false, 0.0f, 0.78f, 0.0f);
        impl_->update_loop_channel(impl_->jet_cockpit_ch, "jet_cockpit", false, "", 0.0f, 1.0f, 0.0f, 20000.0f, step_dt, false, true);
        impl_->update_loop_channel(impl_->jet_turbine_ch, "jet_turbine", false, "", 0.0f, 1.0f, 0.0f, 20000.0f, step_dt, true, true);
        impl_->update_loop_channel(impl_->jet_ab_ch, "jet_ab", false, "", 0.0f, 1.0f, 0.0f, 20000.0f, step_dt, true, true);
        with_telemetry([](AcousticDebugTelemetry& t) {
            t.active_jet_cockpit_clip[0] = '\0';
            t.active_jet_afterburner_clip[0] = '\0';
            t.jet_afterburner_active = false;
        });
    }

    // 1b. Sprint 29+M4(F16.1): Strict Per-Chopper Rotor + TC Engine & Cockpit LPF Layers
    const bool in_heli = gameplay_active &&
                         ((frame.hud.flight.active && !frame.hud.flight.is_jet && !frame.hud.flight.is_a10) ||
                          (!frame.hud.flight.active && frame.hud.in_vehicle_idx >= 0 &&
                           (frame.hud.in_vehicle_kind == VehicleKind::StealthHeli ||
                            frame.hud.in_vehicle_kind == VehicleKind::Heli ||
                            frame.hud.in_vehicle_kind == VehicleKind::BlackHawk)));
    if (in_heli) {
        uint8_t player_heli_team = player_team;
        VehicleKind player_heli_kind = frame.hud.in_vehicle_kind;
        std::string player_heli_name = frame.hud.vehicle_name;
        if (player_veh) {
            player_heli_kind = player_veh->kind;
            if (player_veh->team > 0) player_heli_team = static_cast<uint8_t>(player_veh->team);
            if (!player_veh->name.empty()) player_heli_name = player_veh->name;
        }
        const char* clip_key = GetHelicopterRotorClipKey(player_heli_kind, player_heli_team);
        const VehicleAudioKeys hkeys = GetVehicleAudioKeys(player_heli_kind, player_heli_team, player_heli_name);
        const float speed_norm = sanitize_clamp(frame.hud.vehicle_speed / 85.0f, 0.0f, 1.0f, 0.0f);
        const float coll_norm = frame.hud.flight.active
            ? sanitize_clamp(frame.hud.flight.throttle_pct / 100.0f, 0.0f, 1.0f, 0.0f)
            : saturate(speed_norm + 0.25f);
        const float throttle = saturate(0.20f + 0.45f * coll_norm + 0.35f * speed_norm);
        const float turbo = (frame.hud.turbo_active && player_heli_kind == VehicleKind::StealthHeli) ? 1.0f : 0.0f;
        const float target_vol = 0.40f + 0.30f * throttle + 0.25f * turbo;
        const float pitch = 0.85f + 0.45f * throttle + 0.45f * turbo;
        const float heli_lpf = is_1p_cockpit ? 3200.0f : 18500.0f;

        impl_->update_spatial_heli_loop(true, clip_key, target_vol, pitch, 0.0f, heli_lpf, hkeys.rotor);

        const bool has_heli_eng = (hkeys.engine[0] != '\0') && (impl_->clips.find(hkeys.engine) != impl_->clips.end());
        const bool has_heli_cockpit = is_1p_cockpit && (hkeys.cockpit[0] != '\0') &&
                                      (impl_->clips.find(hkeys.cockpit) != impl_->clips.end());
        impl_->update_loop_channel(impl_->heli_engine_ch, "heli_engine", has_heli_eng, hkeys.engine,
                                   target_vol * 0.50f, lerp(0.88f, 1.22f, throttle), 0.0f, heli_lpf,
                                   step_dt, true, true);
        impl_->update_loop_channel(impl_->heli_cockpit_ch, "heli_cockpit", has_heli_cockpit, hkeys.cockpit,
                                   0.42f + 0.14f * throttle, lerp(0.95f, 1.08f, throttle), 0.0f, 20000.0f,
                                   step_dt, false, true);
        with_telemetry([has_heli_eng, has_heli_cockpit, &hkeys](AcousticDebugTelemetry& t) {
            if (has_heli_eng) {
                std::snprintf(t.active_heli_engine_clip, sizeof(t.active_heli_engine_clip), "%s", hkeys.engine);
            } else {
                t.active_heli_engine_clip[0] = '\0';
            }
            if (has_heli_cockpit) {
                std::snprintf(t.active_heli_cockpit_clip, sizeof(t.active_heli_cockpit_clip), "%s", hkeys.cockpit);
            } else {
                t.active_heli_cockpit_clip[0] = '\0';
            }
        });
    } else if (gameplay_active) {
        // Check for nearest active StealthHeli/Heli/BlackHawk flying nearby for 3D Doppler rotor pass-by!
        float best_gain = 0.0f;
        float best_pan = 0.0f;
        float best_pitch = 1.0f;
        float best_lpf = 20000.0f;
        const char* best_clip_key = "apache_rotor";
        VehicleAudioKeys best_hkeys{};
        Vec3 best_heli_pos{};
        for (const auto& v : frame.vehicles) {
            if (v.is_wreck) continue;
            if (v.kind != VehicleKind::StealthHeli && v.kind != VehicleKind::Heli &&
                v.kind != VehicleKind::BlackHawk) continue;
            if (!is_vec3_finite(v.pos) || !std::isfinite(v.speed) || !std::isfinite(v.yaw)) continue;

            Vec3 est_vel{ std::sin(v.yaw) * v.speed, 0.0f, std::cos(v.yaw) * v.speed };
            auto pit = impl_->prev_heli_pos.find(v.vehicle_id);
            if (pit != impl_->prev_heli_pos.end()) {
                const Vec3 dp = v.pos - pit->second;
                if (length_sq(dp) < 400.0f) {
                    est_vel = dp * inv_dt;
                }
            }
            impl_->prev_heli_pos[v.vehicle_id] = v.pos;

            const SpatialParams sp = ComputeSpatialAudio(
                impl_->listener_pos, impl_->listener_fwd, impl_->listener_right, impl_->listener_vel,
                v.pos, est_vel, 260.0f, 26.0f, impl_->wind_vel);
            if (sp.audible && sp.gain > best_gain) {
                best_gain = sp.gain;
                best_pan = sp.pan;
                const float speed_pitch = 0.90f + saturate(v.speed / 70.0f) * 0.35f;
                best_pitch = speed_pitch * sp.doppler;
                best_lpf = sp.lpf_cutoff_hz;
                best_clip_key = GetHelicopterRotorClipKey(v.kind, static_cast<uint8_t>(std::max(0, v.team)));
                best_hkeys = GetVehicleAudioKeys(v.kind, v.team, v.name);
                best_heli_pos = v.pos;
            }
        }
        impl_->update_loop_channel(impl_->heli_cockpit_ch, "heli_cockpit", false, "", 0.0f, 1.0f, 0.0f, 20000.0f, step_dt, false, true);
        with_telemetry([](AcousticDebugTelemetry& t) {
            t.active_heli_cockpit_clip[0] = '\0';
        });

        if (best_gain > 0.025f) {
            const Vec3 lis_snap = impl_->listener_pos;
            const float time_snap = impl_->current_time_sec;
            lk.unlock();
            const float target_heli_occ = impl_->query_occlusion_budgeted(
                lis_snap, time_snap, best_heli_pos, occ_fn_copy, occ_epoch, occ_queries_this_frame, occ_cache_hits, occ_elapsed_ms, true);
            lk.lock();
            zone_preset = get_env_reverb_preset(impl_->env_zone);
            impl_->loop_occ_heli = lerp(impl_->loop_occ_heli, target_heli_occ, Impl::dt_smooth(step_dt, 10.0f));
            const float heli_occ_gain = (impl_->loop_occ_heli < 0.999f) ? lerp(0.22f, 1.0f, impl_->loop_occ_heli) : 1.0f;
            if (impl_->loop_occ_heli < 0.999f) {
                const float occ_lpf = clamp_val(380.0f * std::pow(18000.0f / 380.0f, impl_->loop_occ_heli), 260.0f, 20000.0f);
                best_lpf = std::min(best_lpf, occ_lpf);
            }
            const float eff_heli_gain = best_gain * heli_occ_gain;
            const float heli_wet_scale = zone_preset.world_wet_send;
            impl_->update_spatial_heli_loop(true, best_clip_key, eff_heli_gain * 0.62f, best_pitch, best_pan, best_lpf, best_hkeys.rotor, heli_wet_scale);
            const bool has_eng = (best_hkeys.engine[0] != '\0') && (impl_->clips.find(best_hkeys.engine) != impl_->clips.end());
            impl_->update_loop_channel(impl_->heli_engine_ch, "heli_engine", has_eng, best_hkeys.engine,
                                       eff_heli_gain * 0.42f, best_pitch, best_pan, best_lpf, step_dt, true, true, 1.25f, true, heli_wet_scale);
            with_telemetry([has_eng, &best_hkeys](AcousticDebugTelemetry& t) {
                if (has_eng) {
                    std::snprintf(t.active_heli_engine_clip, sizeof(t.active_heli_engine_clip), "%s", best_hkeys.engine);
                } else {
                    t.active_heli_engine_clip[0] = '\0';
                }
            });
        } else {
            impl_->update_spatial_heli_loop(false, impl_->heli_clip_key, 0.0f, 1.0f, 0.0f);
            impl_->update_loop_channel(impl_->heli_engine_ch, "heli_engine", false, "", 0.0f, 1.0f, 0.0f, 20000.0f, step_dt, true, true);
            with_telemetry([](AcousticDebugTelemetry& t) {
                t.active_heli_engine_clip[0] = '\0';
            });
        }
    } else {
        impl_->update_spatial_heli_loop(false, impl_->heli_clip_key, 0.0f, 1.0f, 0.0f);
        impl_->update_loop_channel(impl_->heli_engine_ch, "heli_engine", false, "", 0.0f, 1.0f, 0.0f, 20000.0f, step_dt, true, true);
        impl_->update_loop_channel(impl_->heli_cockpit_ch, "heli_cockpit", false, "", 0.0f, 1.0f, 0.0f, 20000.0f, step_dt, false, true);
        with_telemetry([](AcousticDebugTelemetry& t) {
            t.active_heli_engine_clip[0] = '\0';
            t.active_heli_cockpit_clip[0] = '\0';
        });
    }

    // 1c. M4 (F16.1): Ground & Naval Vehicle Engines, 1P Interiors, 3D Spatial & Turret Traverse
    const bool in_ground = gameplay_active && !frame.hud.free_cam && frame.hud.in_vehicle_idx >= 0 &&
                           (frame.hud.in_vehicle_kind == VehicleKind::Tank ||
                            frame.hud.in_vehicle_kind == VehicleKind::MobileAA ||
                            frame.hud.in_vehicle_kind == VehicleKind::Jeep ||
                            frame.hud.in_vehicle_kind == VehicleKind::Interceptor ||
                            frame.hud.in_vehicle_kind == VehicleKind::ATeamVan);
    const bool in_boat = gameplay_active && !frame.hud.free_cam && frame.hud.in_vehicle_idx >= 0 &&
                         frame.hud.in_vehicle_kind == VehicleKind::Boat;

    if (in_ground) {
        const uint8_t vteam = (player_veh && player_veh->team > 0) ? static_cast<uint8_t>(player_veh->team) : player_team;
        const std::string vname = (player_veh && !player_veh->name.empty()) ? player_veh->name : frame.hud.vehicle_name;
        const VehicleKind vkind = player_veh ? player_veh->kind : frame.hud.in_vehicle_kind;
        const float hud_vspd = std::max(0.0f, sanitize_float(frame.hud.vehicle_speed, 0.0f));
        const float pv_spd = (player_veh && std::isfinite(player_veh->speed)) ? std::max(0.0f, player_veh->speed) : 0.0f;
        const float vspeed = player_veh ? std::max(hud_vspd, pv_spd) : hud_vspd;
        const VehicleAudioKeys gkeys = GetVehicleAudioKeys(vkind, vteam, vname);
        const float max_spd = (vkind == VehicleKind::Tank || vkind == VehicleKind::MobileAA) ? 22.0f : 34.0f;
        const float spd_norm = saturate(vspeed / max_spd);
        const float pitch = lerp(0.84f, 1.36f, spd_norm) + (frame.hud.turbo_active ? 0.10f : 0.0f);
        const float ext_lpf = is_1p_cockpit ? 2100.0f : 16500.0f;
        const float ext_vol = is_1p_cockpit ? (0.24f + 0.18f * spd_norm) : (0.36f + 0.26f * spd_norm);
        const bool has_int = (gkeys.interior[0] != '\0') && (impl_->clips.find(gkeys.interior) != impl_->clips.end());
        const float int_vol = has_int ? (is_1p_cockpit ? (0.44f + 0.14f * spd_norm) : 0.06f) : 0.0f;

        impl_->update_loop_channel(impl_->ground_ext_ch, "ground_ext", true, gkeys.engine,
                                   ext_vol, pitch, 0.0f, ext_lpf, step_dt, true, true, 1.25f, !is_1p_cockpit, is_1p_cockpit ? 0.0f : zone_preset.fp_wet_send);
        impl_->update_loop_channel(impl_->ground_int_ch, "ground_int", has_int && int_vol > 0.01f, gkeys.interior,
                                   int_vol, lerp(0.90f, 1.18f, spd_norm), 0.0f, 20000.0f, step_dt, false, true);
        const bool is_dpv = (std::strcmp(gkeys.engine, "dpv_engine") == 0);
        const bool has_dpv_loaded = is_dpv && (spd_norm > 0.25f) && impl_->has_non_procedural_clip("dpv_loaded");
        impl_->update_loop_channel(impl_->dpv_loaded_ch, "dpv_loaded", has_dpv_loaded, "dpv_loaded",
                                   ext_vol * (0.45f + 0.55f * spd_norm), pitch, 0.0f, ext_lpf, step_dt, true, true);
        const bool is_wheeled = (vkind == VehicleKind::Jeep || vkind == VehicleKind::Interceptor || vkind == VehicleKind::ATeamVan ||
                                 icontains(vname, "LAV") || icontains(vname, "BTR") || is_dpv);
        const bool has_wheels_roll = is_wheeled && (vspeed > 6.0f) && impl_->has_non_procedural_clip("veh_wheels_roll");
        impl_->update_loop_channel(impl_->veh_wheels_ch, "veh_wheels", has_wheels_roll, "veh_wheels_roll",
                                   saturate((vspeed - 6.0f) / 22.0f) * (is_1p_cockpit ? 0.20f : 0.34f),
                                   lerp(0.88f, 1.24f, spd_norm), 0.0f, ext_lpf, step_dt, true, true);
        with_telemetry([&gkeys, ext_lpf, has_int, is_1p_cockpit](AcousticDebugTelemetry& t) {
            std::snprintf(t.active_ground_clip, sizeof(t.active_ground_clip), "%s", gkeys.engine);
            t.active_ground_lpf_hz = ext_lpf;
            if (has_int && is_1p_cockpit) {
                std::snprintf(t.active_ground_int_clip, sizeof(t.active_ground_int_clip), "%s", gkeys.interior);
            } else {
                t.active_ground_int_clip[0] = '\0';
            }
        });
    } else {
        impl_->update_loop_channel(impl_->ground_ext_ch, "ground_ext", false, "", 0.0f, 1.0f, 0.0f, 20000.0f, step_dt, true, true);
        impl_->update_loop_channel(impl_->ground_int_ch, "ground_int", false, "", 0.0f, 1.0f, 0.0f, 20000.0f, step_dt, false, true);
        impl_->update_loop_channel(impl_->dpv_loaded_ch, "dpv_loaded", false, "", 0.0f, 1.0f, 0.0f, 20000.0f, step_dt, true, true);
        impl_->update_loop_channel(impl_->veh_wheels_ch, "veh_wheels", false, "", 0.0f, 1.0f, 0.0f, 20000.0f, step_dt, true, true);
        with_telemetry([](AcousticDebugTelemetry& t) {
            t.active_ground_clip[0] = '\0';
            t.active_ground_int_clip[0] = '\0';
            t.active_ground_lpf_hz = 20000.0f;
        });
    }

    // Nearest 3D spatialized AI Ground vehicle + Naval Boat + Turret Traverse angular velocity tracking
    float best_g3p_gain = 0.0f;
    float best_g3p_pan = 0.0f;
    float best_g3p_pitch = 1.0f;
    float best_g3p_lpf = 20000.0f;
    std::string best_g3p_clip;
    Vec3 best_g3p_pos{};

    float best_boat3p_gain = 0.0f;
    float best_boat3p_pan = 0.0f;
    float best_boat3p_pitch = 1.0f;
    float best_boat3p_lpf = 20000.0f;
    Vec3 best_boat3p_pos{};

    float player_turret_omega = 0.0f;
    float best_ai_turret_gain = 0.0f;
    float best_ai_turret_pan = 0.0f;
    float best_ai_turret_pitch = 1.0f;
    float best_ai_turret_lpf = 20000.0f;
    float best_ai_turret_omega = 0.0f;

    if (gameplay_active) {
        for (const auto& v : frame.vehicles) {
            const bool is_ground_v = (v.kind == VehicleKind::Tank || v.kind == VehicleKind::MobileAA ||
                                      v.kind == VehicleKind::Jeep || v.kind == VehicleKind::Interceptor ||
                                      v.kind == VehicleKind::ATeamVan);
            const bool is_boat_v = (v.kind == VehicleKind::Boat);
            if (!is_ground_v && !is_boat_v) continue;

            if (v.is_wreck || !is_vec3_finite(v.pos) || !std::isfinite(v.speed) || !std::isfinite(v.yaw)) {
                impl_->prev_turret_angles.erase(v.vehicle_id);
                impl_->prev_ground_pos.erase(v.vehicle_id);
                continue;
            }

            // Compute wrapped turret angular velocity (rad/s)
            float omega = 0.0f;
            if (std::isfinite(v.turret_yaw) && std::isfinite(v.turret_pitch)) {
                auto tit = impl_->prev_turret_angles.find(v.vehicle_id);
                if (tit != impl_->prev_turret_angles.end()) {
                    const float dyaw = std::atan2(std::sin(v.turret_yaw - tit->second.first),
                                                  std::cos(v.turret_yaw - tit->second.first));
                    const float dpitch = v.turret_pitch - tit->second.second;
                    const float raw_omega = std::hypot(dyaw, dpitch) / step_dt;
                    if (std::isfinite(raw_omega) && raw_omega <= 12.0f) { // Skip spawn/teleport angle snaps
                        omega = raw_omega;
                    }
                }
                impl_->prev_turret_angles[v.vehicle_id] = { v.turret_yaw, v.turret_pitch };
            }

            const bool is_this_player_v = (player_veh && v.vehicle_id == player_veh->vehicle_id) ||
                                          (frame.hud.in_vehicle_idx >= 0 && v.vehicle_id == frame.hud.in_vehicle_idx);
            if (is_this_player_v) {
                player_turret_omega = std::max(player_turret_omega, omega);
                impl_->prev_ground_pos[v.vehicle_id] = v.pos;
                continue;
            }

            Vec3 est_vel{ std::sin(v.yaw) * v.speed, 0.0f, std::cos(v.yaw) * v.speed };
            auto pit = impl_->prev_ground_pos.find(v.vehicle_id);
            if (pit != impl_->prev_ground_pos.end()) {
                const Vec3 dp = v.pos - pit->second;
                if (length_sq(dp) < 400.0f) {
                    est_vel = dp * inv_dt;
                }
            }
            impl_->prev_ground_pos[v.vehicle_id] = v.pos;

            if (omega > 0.12f) {
                const SpatialParams tsp = ComputeSpatialAudio(
                    impl_->listener_pos, impl_->listener_fwd, impl_->listener_right, impl_->listener_vel,
                    v.pos, est_vel, 55.0f, 10.0f, impl_->wind_vel);
                if (tsp.audible && tsp.gain > best_ai_turret_gain) {
                    best_ai_turret_gain = tsp.gain;
                    best_ai_turret_pan = tsp.pan;
                    best_ai_turret_pitch = clamp_val(0.88f + omega * 0.10f, 0.85f, 1.18f) * tsp.doppler;
                    best_ai_turret_lpf = tsp.lpf_cutoff_hz;
                    best_ai_turret_omega = omega;
                }
            }

            if (v.speed >= 0.35f) {
                const float max_d = is_boat_v ? 200.0f : 180.0f;
                const SpatialParams sp = ComputeSpatialAudio(
                    impl_->listener_pos, impl_->listener_fwd, impl_->listener_right, impl_->listener_vel,
                    v.pos, est_vel, max_d, 16.0f, impl_->wind_vel);
                if (sp.audible) {
                    if (is_boat_v && !in_boat && sp.gain > best_boat3p_gain) {
                        best_boat3p_gain = sp.gain;
                        best_boat3p_pan = sp.pan;
                        best_boat3p_pitch = lerp(0.84f, 1.32f, saturate(v.speed / 24.0f)) * sp.doppler;
                        best_boat3p_lpf = sp.lpf_cutoff_hz;
                        best_boat3p_pos = v.pos;
                    } else if (is_ground_v && sp.gain > best_g3p_gain) {
                        best_g3p_gain = sp.gain;
                        best_g3p_pan = sp.pan;
                        const float max_spd = (v.kind == VehicleKind::Tank || v.kind == VehicleKind::MobileAA) ? 22.0f : 34.0f;
                        best_g3p_pitch = lerp(0.84f, 1.32f, saturate(v.speed / max_spd)) * sp.doppler;
                        best_g3p_lpf = sp.lpf_cutoff_hz;
                        best_g3p_clip = GetGroundVehicleEngineClipKey(v.kind, static_cast<uint8_t>(std::max(0, v.team)), v.name);
                        best_g3p_pos = v.pos;
                    }
                }
            }
        }
    }

    if (best_g3p_gain > 0.015f && !best_g3p_clip.empty()) {
        const Vec3 lis_snap = impl_->listener_pos;
        const float time_snap = impl_->current_time_sec;
        lk.unlock();
        const float target_g_occ = impl_->query_occlusion_budgeted(
            lis_snap, time_snap, best_g3p_pos, occ_fn_copy, occ_epoch, occ_queries_this_frame, occ_cache_hits, occ_elapsed_ms, true);
        lk.lock();
        zone_preset = get_env_reverb_preset(impl_->env_zone);
        impl_->loop_occ_ground = lerp(impl_->loop_occ_ground, target_g_occ, Impl::dt_smooth(step_dt, 10.0f));
        const float g_occ_gain = (impl_->loop_occ_ground < 0.999f) ? lerp(0.18f, 1.0f, impl_->loop_occ_ground) : 1.0f;
        if (impl_->loop_occ_ground < 0.999f) {
            const float occ_lpf = clamp_val(340.0f * std::pow(18000.0f / 340.0f, impl_->loop_occ_ground), 240.0f, 20000.0f);
            best_g3p_lpf = std::min(best_g3p_lpf, occ_lpf);
        }
        const float eff_g_gain = best_g3p_gain * g_occ_gain;
        impl_->update_loop_channel(impl_->ground_3p_ch, "ground_3p", true, best_g3p_clip,
                                   eff_g_gain * 0.56f, best_g3p_pitch, best_g3p_pan, best_g3p_lpf,
                                   step_dt, true, true, 1.25f, true, zone_preset.world_wet_send);
        if (best_g3p_clip == "dpv_engine" && best_g3p_gain > 0.25f &&
            impl_->dpv_passby_cd <= 0.0f && impl_->has_non_procedural_clip("dpv_passby")) {
            const float pv = eff_g_gain * 0.48f;
            impl_->play_one_shot_filtered("dpv_passby", pv, best_g3p_pitch, best_g3p_pan, best_g3p_lpf,
                                          VoicePriority::MidWorld, pv * zone_preset.world_wet_send);
            impl_->dpv_passby_cd = 3.5f;
        }
        with_telemetry([&best_g3p_clip](AcousticDebugTelemetry& t) {
            std::snprintf(t.active_ground_3p_clip, sizeof(t.active_ground_3p_clip), "%s", best_g3p_clip.c_str());
        });
    } else {
        impl_->update_loop_channel(impl_->ground_3p_ch, "ground_3p", false, "", 0.0f, 1.0f, 0.0f, 20000.0f,
                                   step_dt, true, true);
        with_telemetry([](AcousticDebugTelemetry& t) {
            t.active_ground_3p_clip[0] = '\0';
        });
    }

    if (in_boat) {
        const float hud_vspd = std::max(0.0f, sanitize_float(frame.hud.vehicle_speed, 0.0f));
        const float pv_spd = (player_veh && std::isfinite(player_veh->speed)) ? std::max(0.0f, player_veh->speed) : 0.0f;
        const float vspeed = player_veh ? std::max(hud_vspd, pv_spd) : hud_vspd;
        const float spd_norm = saturate(vspeed / 24.0f);
        const float b_pitch = lerp(0.84f, 1.36f, spd_norm) + (frame.hud.turbo_active ? 0.12f : 0.0f);
        const float b_vol = 0.34f + 0.32f * spd_norm + (frame.hud.turbo_active ? 0.12f : 0.0f);
        const float b_lpf = is_1p_cockpit ? 4200.0f : 18500.0f;
        impl_->update_loop_channel(impl_->boat_ch, "boat", true, "rhib_engine",
                                   b_vol, b_pitch, 0.0f, b_lpf, step_dt, true, true);
        with_telemetry([](AcousticDebugTelemetry& t) {
            std::snprintf(t.active_boat_clip, sizeof(t.active_boat_clip), "%s", "rhib_engine");
        });
    } else if (best_boat3p_gain > 0.015f) {
        const Vec3 lis_snap = impl_->listener_pos;
        const float time_snap = impl_->current_time_sec;
        lk.unlock();
        const float target_b_occ = impl_->query_occlusion_budgeted(
            lis_snap, time_snap, best_boat3p_pos, occ_fn_copy, occ_epoch, occ_queries_this_frame, occ_cache_hits, occ_elapsed_ms, true);
        lk.lock();
        zone_preset = get_env_reverb_preset(impl_->env_zone);
        impl_->loop_occ_boat = lerp(impl_->loop_occ_boat, target_b_occ, Impl::dt_smooth(step_dt, 10.0f));
        const float b_occ_gain = (impl_->loop_occ_boat < 0.999f) ? lerp(0.20f, 1.0f, impl_->loop_occ_boat) : 1.0f;
        if (impl_->loop_occ_boat < 0.999f) {
            const float occ_lpf = clamp_val(340.0f * std::pow(18000.0f / 340.0f, impl_->loop_occ_boat), 240.0f, 20000.0f);
            best_boat3p_lpf = std::min(best_boat3p_lpf, occ_lpf);
        }
        impl_->update_loop_channel(impl_->boat_ch, "boat", true, "rhib_engine",
                                   best_boat3p_gain * b_occ_gain * 0.56f, best_boat3p_pitch, best_boat3p_pan, best_boat3p_lpf,
                                   step_dt, true, true, 1.25f, true, zone_preset.world_wet_send);
        with_telemetry([](AcousticDebugTelemetry& t) {
            std::snprintf(t.active_boat_clip, sizeof(t.active_boat_clip), "%s", "rhib_engine");
        });
    } else {
        impl_->update_loop_channel(impl_->boat_ch, "boat", false, "", 0.0f, 1.0f, 0.0f, 20000.0f,
                                   step_dt, true, true);
        with_telemetry([](AcousticDebugTelemetry& t) {
            t.active_boat_clip[0] = '\0';
        });
    }

    // Turret traverse drive (1P player turret priority, else nearest 3D AI turret < 55m)
    const bool player_turret_on = (in_ground || in_boat) && (player_turret_omega > 0.08f);
    if (player_turret_on) {
        impl_->turret_omega_smooth = lerp(impl_->turret_omega_smooth, player_turret_omega, Impl::dt_smooth(step_dt, 14.0f));
        const float t_vol = clamp_val(impl_->turret_omega_smooth / 2.2f, 0.12f, 0.55f);
        const float t_pitch = clamp_val(0.86f + impl_->turret_omega_smooth * 0.11f, 0.85f, 1.22f);
        const float t_lpf = is_1p_cockpit ? 4200.0f : 18000.0f;
        impl_->update_loop_channel(impl_->turret_ch, "turret", true, "turret_traverse",
                                   t_vol, t_pitch, 0.0f, t_lpf, step_dt, true, true);
        with_telemetry([omega = impl_->turret_omega_smooth](AcousticDebugTelemetry& t) {
            t.turret_traverse_active = true;
            t.active_turret_omega = omega;
            std::snprintf(t.active_turret_clip, sizeof(t.active_turret_clip), "%s", "turret_traverse");
        });
    } else if (best_ai_turret_gain > 0.02f) {
        impl_->turret_omega_smooth = lerp(impl_->turret_omega_smooth, best_ai_turret_omega, Impl::dt_smooth(step_dt, 14.0f));
        const float t_vol = best_ai_turret_gain * clamp_val(best_ai_turret_omega / 2.2f, 0.25f, 1.0f) * 0.52f;
        impl_->update_loop_channel(impl_->turret_ch, "turret", true, "turret_traverse",
                                   t_vol, best_ai_turret_pitch, best_ai_turret_pan, best_ai_turret_lpf,
                                   step_dt, true, true);
        with_telemetry([omega = impl_->turret_omega_smooth](AcousticDebugTelemetry& t) {
            t.turret_traverse_active = true;
            t.active_turret_omega = omega;
            std::snprintf(t.active_turret_clip, sizeof(t.active_turret_clip), "%s", "turret_traverse");
        });
    } else {
        impl_->turret_omega_smooth = 0.0f;
        impl_->update_loop_channel(impl_->turret_ch, "turret", false, "", 0.0f, 1.0f, 0.0f, 20000.0f,
                                   step_dt, true, true);
        with_telemetry([](AcousticDebugTelemetry& t) {
            t.turret_traverse_active = false;
            t.active_turret_omega = 0.0f;
            t.active_turret_clip[0] = '\0';
        });
    }

    // 2. Sprint 11+12: Classic TC2 Cockpit Warnings, RWR Alarms, Parachute, Airfield Resupply & Artillery Whistle
    impl_->missile_lock_cd = std::max(0.0f, impl_->missile_lock_cd - step_dt);
    impl_->stall_klaxon_cd = std::max(0.0f, impl_->stall_klaxon_cd - step_dt);
    impl_->airfield_repair_cd = std::max(0.0f, impl_->airfield_repair_cd - step_dt);
    impl_->arty_whistle_cd = std::max(0.0f, impl_->arty_whistle_cd - step_dt);
    impl_->rwr_lock_cd = std::max(0.0f, impl_->rwr_lock_cd - step_dt);
    impl_->rwr_missile_cd = std::max(0.0f, impl_->rwr_missile_cd - step_dt);

    const bool flight_warnings = frame.hud.flight.active || frame.hud.flight.warnings_only;

    // 2a. Missile Lock-On Radar Tone (pulsed every 0.28s)
    if (gameplay_active && flight_warnings && frame.hud.flight.missile_locked) {
        if (impl_->missile_lock_cd <= 0.0f) {
            impl_->play_one_shot_filtered("missile_lock", 0.52f, 1.0f, 0.0f, 20000.0f, VoicePriority::Critical1P);
            impl_->missile_lock_cd = 0.28f;
        }
    }

    // 2a-ii. Sprint 12: Urgent RWR Threat Warning (Missile Inbound rapid alarm > Radar Lock chirp)
    if (gameplay_active && flight_warnings && frame.hud.flight.rwr_missile_inbound) {
        if (impl_->rwr_missile_cd <= 0.0f) {
            float interval = 0.13f;
            float urgency_pitch = 1.0f;
            const float mdist = sanitize_float(frame.hud.flight.rwr_missile_dist_m, 0.0f);
            if (mdist > 0.1f && mdist < 180.0f) {
                const float prox = 1.0f - saturate(mdist / 180.0f);
                interval = lerp(0.13f, 0.082f, prox);
                urgency_pitch = lerp(1.00f, 1.12f, prox);
            }
            impl_->play_one_shot_filtered("rwr_missile", 0.72f, urgency_pitch, 0.0f, 20000.0f, VoicePriority::PlayerVital);
            impl_->rwr_missile_cd = interval;
        }
    } else if (gameplay_active && flight_warnings &&
               frame.hud.flight.rwr_lock_warning && !frame.hud.flight.rwr_missile_inbound) {
        if (impl_->rwr_lock_cd <= 0.0f) {
            impl_->play_one_shot_filtered("rwr_lock", 0.58f, 1.0f, 0.0f, 20000.0f, VoicePriority::PlayerVital);
            impl_->rwr_lock_cd = 0.42f;
        }
    }

    // 2a-iii. Sprint 12: Crisp Relief Chime when Flares Spoof an Incoming Missile (rising edge!)
    {
        const float cur_spoof = (gameplay_active && flight_warnings)
            ? sanitize_float(frame.hud.flight.flare_spoof_banner_timer, 0.0f)
            : 0.0f;
        if (cur_spoof > 0.05f &&
            (impl_->prev_flare_spoof_timer <= 0.05f || cur_spoof > impl_->prev_flare_spoof_timer + 0.35f)) {
            impl_->play_one_shot_filtered("flare_spoof", 0.68f, 1.0f, 0.0f, 20000.0f, VoicePriority::Critical1P);
        }
        impl_->prev_flare_spoof_timer = cur_spoof;
    }

    // 2b. Stall Warning Double-Chirp Klaxon (pulsed every 0.55s)
    if (gameplay_active && flight_warnings && frame.hud.flight.stall_warning) {
        if (impl_->stall_klaxon_cd <= 0.0f) {
            impl_->play_one_shot_filtered("stall_klaxon", 0.58f, 1.0f, 0.0f, 20000.0f, VoicePriority::Critical1P);
            impl_->stall_klaxon_cd = 0.55f;
        }
    }

    // 2c. Parachute Canopy Snap (rising edge) + Airy Parachute Wind Loop
    const bool cur_parachuting = gameplay_active && frame.hud.parachuting;
    bool fired_chute_open_this_frame = false;
    if (cur_parachuting && !impl_->prev_parachuting) {
        impl_->play_one_shot_filtered("parachute_open", 0.78f, 1.0f, 0.0f, 20000.0f, VoicePriority::Critical1P);
        fired_chute_open_this_frame = true;
    }
    impl_->prev_parachuting = cur_parachuting;

    if (cur_parachuting) {
        const float wind_pitch = 0.94f + 0.14f * sanitize_clamp(frame.hud.parachute_alt_m / 180.0f, 0.0f, 1.0f, 0.0f);
        impl_->update_chute_loop(true, 0.38f, wind_pitch);
    } else {
        impl_->update_chute_loop(false, 0.0f, 1.0f);
    }

    // 2d. Airfield Flyover Repair / Rearm Wrench Chime (every 0.65s)
    if (gameplay_active && frame.hud.airfield_resupply_active) {
        if (impl_->airfield_repair_cd <= 0.0f) {
            impl_->play_one_shot_filtered("airfield_repair", 0.48f, 1.0f, 0.0f, 20000.0f, VoicePriority::Critical1P);
            impl_->airfield_repair_cd = 0.65f;
        }
    }

    // 2e. Falling Artillery Shell Descending Whistle during Commander Artillery Window
    if (gameplay_active && frame.hud.commander.arty_active && is_vec3_finite(frame.hud.commander.arty_target)) {
        if (impl_->arty_whistle_cd <= 0.0f) {
            const float pitch_var = 0.94f + 0.04f * static_cast<float>(impl_->arty_whistle_seq % 4u);
            ++impl_->arty_whistle_seq;
            const Vec3 whistle_pos = frame.hud.commander.arty_target + Vec3{ 0.0f, 40.0f, 0.0f };
            impl_->arty_whistle_cd = 1.35f;
            lk.unlock();
            PlaySpatial("arty_whistle", whistle_pos, 0.74f, pitch_var, 750.0f);
            lk.lock();
            zone_preset = get_env_reverb_preset(impl_->env_zone);
        }
    }

    // 2f. Sprint 27: Authentic TC Low-Health Cardiac Heartbeat Loop (alive <58 HP OR slow DeathCam fade)
    if (gameplay_active && !frame.hud.free_cam) {
        const float safe_hp = sanitize_float(frame.hud.hp, 100.0f);
        const float safe_max_hp = std::max(1.0f, sanitize_float(frame.hud.max_hp, 100.0f));
        const float hp_frac = sanitize_clamp(safe_hp / safe_max_hp, 0.0f, 1.0f, 1.0f);
        if (frame.hud.player_alive) {
            impl_->heartbeat_death_elapsed = 0.0f;
            impl_->prev_player_alive_hb = true;
            if (hp_frac < 0.58f) {
                const float severity = saturate((0.58f - hp_frac) / (0.58f - 0.10f));
                const float hb_vol = 0.88f * severity;
                const float hb_pitch = lerp(0.88f, 1.42f, severity);
                impl_->update_heartbeat_loop(true, hb_vol, hb_pitch);
            } else {
                impl_->update_heartbeat_loop(false, 0.0f, 0.88f);
            }
        } else {
            if (impl_->prev_player_alive_hb) {
                impl_->heartbeat_death_elapsed = 0.0f;
                impl_->prev_player_alive_hb = false;
                impl_->heartbeat_current_vol = std::max(impl_->heartbeat_current_vol, 0.72f);
            }
            impl_->heartbeat_death_elapsed += step_dt;
            if (impl_->heartbeat_death_elapsed < 2.2f) {
                const float fade = saturate(1.0f - (impl_->heartbeat_death_elapsed / 2.2f));
                impl_->update_heartbeat_loop(true, 0.72f * fade * fade, 0.72f);
            } else {
                impl_->update_heartbeat_loop(false, 0.0f, 0.72f);
            }
        }
    } else {
        impl_->heartbeat_death_elapsed = 0.0f;
        impl_->prev_player_alive_hb = true;
        impl_->update_heartbeat_loop(false, 0.0f, 0.88f);
    }

    // 2g. Sprint 30: Progressive Vehicle Critical Damage Alarms (Tier 1/2) & Cockpit/3D Fire Crackle Loop
    impl_->veh_caution_cd = std::max(0.0f, impl_->veh_caution_cd - step_dt);
    bool fire_active_this_frame = false;
    float fire_target_vol = 0.0f;
    float fire_target_pan = 0.0f;

    if (gameplay_active && !frame.hud.free_cam && frame.hud.player_alive && frame.hud.in_vehicle_idx >= 0) {
        const VehicleKind vk = frame.hud.in_vehicle_kind;
        const bool in_aircraft =
            frame.hud.flight.active ||
            vk == VehicleKind::Jet || vk == VehicleKind::A10Warthog ||
            vk == VehicleKind::Heli || vk == VehicleKind::BlackHawk || vk == VehicleKind::StealthHeli;
        const char* alarm_key = in_aircraft ? "aircraft_master_caution" : "veh_critical_alarm";
        const uint8_t tier = frame.hud.vehicle_damage_tier;

        if (tier >= 2u) {
            impl_->veh_caution_cd = 0.0f;
            impl_->update_veh_alarm_loop(true, alarm_key, 0.58f);
            fire_active_this_frame = true;
            fire_target_vol = 0.62f;
            fire_target_pan = 0.0f;
        } else if (tier == 1u) {
            impl_->update_veh_alarm_loop(false, alarm_key, 0.0f);
            bool caution_fired = false;
            if (impl_->veh_caution_cd <= 0.0f) {
                impl_->play_one_shot_filtered(alarm_key, 0.28f, 0.92f, 0.0f, 20000.0f, VoicePriority::Critical1P);
                caution_fired = true;
                impl_->veh_caution_cd = 1.80f;
            }
            with_telemetry([alarm_key, caution_fired](AcousticDebugTelemetry& t) {
                std::snprintf(t.active_veh_alarm_clip, sizeof(t.active_veh_alarm_clip), "%s", alarm_key);
                t.active_veh_alarm_tier = 1u;
                t.veh_alarm_volume = 0.28f;
                if (caution_fired) ++t.veh_caution_pulse_total;
            });
        } else {
            impl_->veh_caution_cd = 0.0f;
            impl_->update_veh_alarm_loop(false, impl_->veh_alarm_clip_key, 0.0f);
            with_telemetry([](AcousticDebugTelemetry& t) {
                t.active_veh_alarm_clip[0] = '\0';
                t.active_veh_alarm_tier = 0u;
                t.veh_alarm_volume = 0.0f;
            });
        }
    } else {
        impl_->veh_caution_cd = 0.0f;
        impl_->update_veh_alarm_loop(false, impl_->veh_alarm_clip_key, 0.0f);
        with_telemetry([](AcousticDebugTelemetry& t) {
            t.active_veh_alarm_clip[0] = '\0';
            t.active_veh_alarm_tier = 0u;
            t.veh_alarm_volume = 0.0f;
        });
    }

    if (gameplay_active && !fire_active_this_frame) {
        float best_fire_gain = 0.0f;
        float best_fire_pan = 0.0f;
        Vec3 best_fire_pos{};
        for (const auto& v : frame.vehicles) {
            if ((!v.on_fire && !v.is_wreck) || !is_vec3_finite(v.pos)) continue;
            const SpatialParams sp = ComputeSpatialAudio(
                impl_->listener_pos, impl_->listener_fwd, impl_->listener_right, impl_->listener_vel,
                v.pos, { 0.0f, 0.0f, 0.0f }, 45.0f, 7.5f, impl_->wind_vel);
            if (sp.audible && sp.gain > best_fire_gain) {
                best_fire_gain = sp.gain;
                best_fire_pan = sp.pan;
                best_fire_pos = v.pos;
            }
        }
        if (best_fire_gain > 0.01f) {
            const Vec3 lis_snap = impl_->listener_pos;
            const float time_snap = impl_->current_time_sec;
            lk.unlock();
            const float target_f_occ = impl_->query_occlusion_budgeted(
                lis_snap, time_snap, best_fire_pos, occ_fn_copy, occ_epoch, occ_queries_this_frame, occ_cache_hits, occ_elapsed_ms, true);
            lk.lock();
            zone_preset = get_env_reverb_preset(impl_->env_zone);
            impl_->loop_occ_fire = lerp(impl_->loop_occ_fire, target_f_occ, Impl::dt_smooth(step_dt, 10.0f));
            const float f_occ_gain = (impl_->loop_occ_fire < 0.999f) ? lerp(0.18f, 1.0f, impl_->loop_occ_fire) : 1.0f;
            fire_active_this_frame = true;
            fire_target_vol = best_fire_gain * f_occ_gain * 0.68f;
            fire_target_pan = best_fire_pan;
        }
    }
    impl_->update_fire_crackle_loop(fire_active_this_frame, fire_target_vol, fire_target_pan, zone_preset.world_wet_send);

    // 2h. M4 (F16.3): Ambient Battle Explosions + Cooldown-Gated US/RU Tactical VO Triggers
    impl_->amb_exp_cd = std::max(0.0f, impl_->amb_exp_cd - step_dt);
    if (gameplay_active && combat_intensity > 0.08f) {
        if (impl_->amb_exp_cd <= 0.0f) {
            const uint32_t r0 = xorshift32(impl_->amb_exp_rng);
            const uint32_t r1 = xorshift32(impl_->amb_exp_rng);
            const float pan = (static_cast<float>(r0 & 0xFFFFu) / 32767.5f - 1.0f) * 0.85f;
            const float pitch = 0.92f + (static_cast<float>(r1 & 0xFFFFu) / 65535.0f) * 0.16f;
            const uint32_t pick = (r0 >> 16) % 3u;
            const char* exp_key = "amb_explosion_far";
            float lpf_hz = 2600.0f;
            float base_vol = 0.24f;
            if (combat_intensity > 0.60f && pick == 0u) {
                exp_key = "amb_explosion_close";
                lpf_hz = 12000.0f;
                base_vol = 0.34f;
            } else if (pick <= 1u) {
                exp_key = "amb_explosion_distant";
                lpf_hz = 5800.0f;
                base_vol = 0.28f;
            }
            if (impl_->clips.find(exp_key) != impl_->clips.end()) {
                const float exp_vol = base_vol * clamp_val(combat_intensity, 0.20f, 1.0f);
                impl_->play_one_shot_filtered(exp_key, exp_vol, pitch, pan, lpf_hz, VoicePriority::DistantWorld);
                with_telemetry([exp_key](AcousticDebugTelemetry& t) {
                    ++t.ambient_explosions_total;
                    std::snprintf(t.last_amb_exp_clip, sizeof(t.last_amb_exp_clip), "%s", exp_key);
                });
            }
            impl_->amb_exp_cd = lerp(6.2f, 1.8f, combat_intensity);
        }
    }

    impl_->vo_spot_cd = std::max(0.0f, impl_->vo_spot_cd - step_dt);
    impl_->vo_obj_cd = std::max(0.0f, impl_->vo_obj_cd - step_dt);
    impl_->vo_grenade_cd = std::max(0.0f, impl_->vo_grenade_cd - step_dt);
    impl_->vo_medic_cd = std::max(0.0f, impl_->vo_medic_cd - step_dt);
    impl_->vo_ammo_cd = std::max(0.0f, impl_->vo_ammo_cd - step_dt);
    impl_->vo_reload_cd = std::max(0.0f, impl_->vo_reload_cd - step_dt);
    impl_->vo_ticket_cd = std::max(0.0f, impl_->vo_ticket_cd - step_dt);

    // 3. Process spatial, radio & player one-shot events (Sprint 36: closest/loudest-first prioritization!)
    struct SpatialCandidate {
        std::string name;
        std::string secondary_sound_name;
        Vec3 pos{};
        float vol = 0.0f;
        float secondary_volume = 0.0f;
        float wet_vol = 0.0f;
        float pitch = 1.0f;
        float priority = 0.0f;
        SpatialParams sp{};
        bool is_exp = false;
    };

    uint32_t occ_events_inc = 0u;
    auto apply_candidate_occlusion = [&](SpatialCandidate& c, const Vec3& lis_snap, float time_snap, const EnvReverbPreset& zp) {
        const float pre_occ_vol = c.vol;
        float occ = 1.0f;
        if (occ_fn_copy && c.sp.distance >= 1.5f) {
            occ = impl_->query_occlusion_budgeted(
                lis_snap, time_snap, c.pos, occ_fn_copy, occ_epoch, occ_queries_this_frame, occ_cache_hits, occ_elapsed_ms, true);
        }
        if (occ < 0.999f) {
            const float direct_occ_gain = lerp(0.14f, 1.0f, std::pow(occ, 0.90f));
            const float occ_lpf_hz = clamp_val(260.0f * std::pow(18000.0f / 260.0f, occ), 240.0f, 20000.0f);
            c.sp.lpf_cutoff_hz = clamp_val(std::min(c.sp.lpf_cutoff_hz, occ_lpf_hz), 240.0f, 20000.0f);
            c.sp.gain *= direct_occ_gain;
            c.vol *= direct_occ_gain;
            c.secondary_volume *= direct_occ_gain;
            const float wet_occ_gain = lerp(0.32f, 1.0f, occ);
            c.wet_vol = pre_occ_vol * zp.world_wet_send * wet_occ_gain;
            if (occ < 0.99f) {
                ++occ_events_inc;
            }
        } else {
            c.wet_vol = pre_occ_vol * zp.world_wet_send;
        }
    };

    auto select_wep_tail_key = [&](SoundEventType ev_type, const std::string& wname) -> const char* {
        if (ev_type == SoundEventType::RocketLaunch || wname == "m320_fire" || wname == "tank_cannon") {
            return "wep_tail_at";
        }
        if (ev_type == SoundEventType::SniperShot) {
            return "wep_tail_sniper";
        }
        if (impl_->env_zone == AudioEnvZone::Interior) return "wep_tail_indoor";
        if (impl_->env_zone == AudioEnvZone::UrbanCanyon) return "wep_tail_urban";
        if (impl_->env_zone == AudioEnvZone::Coast) return "wep_tail_desert";
        return ((impl_->pitch_jitter_seq & 1u) != 0u &&
                (impl_->has_non_procedural_clip("wep_tail_forest_0") || impl_->has_non_procedural_clip("wep_tail_forest")))
            ? "wep_tail_forest"
            : "wep_tail_desert";
    };

    auto dispatch_spatial = [&](const SpatialCandidate& c) {
        if (c.vol <= 0.004f && c.wet_vol <= 0.004f) return;
        if (c.is_exp) {
            with_telemetry([&c](AcousticDebugTelemetry& t) {
                std::snprintf(t.last_explosion_clip, sizeof(t.last_explosion_clip), "%s", c.name.c_str());
            });
        }
        const VoicePriority prio =
            (c.is_exp || c.name == "arty_whistle" || c.name == "gau8" || c.name == "rocket" ||
             c.name == "sam_launch" || c.name == "m320_fire" || c.name == "wood_break" ||
             c.name.rfind("mcom_", 0) == 0 || c.sp.distance < 35.0f)
                ? VoicePriority::HighImpact
                : ((c.sp.distance < 110.0f) ? VoicePriority::MidWorld : VoicePriority::DistantWorld);
        if (c.sp.delay_sec > 0.015f) {
            DelayedAcousticEvent dev{};
            dev.sound_name = c.name;
            dev.secondary_sound_name = c.secondary_sound_name;
            dev.source_pos = c.pos;
            dev.volume = c.vol;
            dev.secondary_volume = c.secondary_volume;
            dev.wet_volume = c.wet_vol;
            dev.pitch = c.pitch * c.sp.doppler;
            dev.lpf_cutoff_hz = c.sp.lpf_cutoff_hz;
            dev.play_time_sec = impl_->current_time_sec + c.sp.delay_sec;
            dev.is_explosion = c.is_exp;
            dev.priority = static_cast<uint8_t>(prio);
            with_telemetry([&c](AcousticDebugTelemetry& t) {
                t.last_scheduled_delay_sec = c.sp.delay_sec;
                t.last_scheduled_gain = c.sp.gain;
                t.last_scheduled_lpf_hz = c.sp.lpf_cutoff_hz;
            });
            impl_->schedule_delayed_event(dev);
        } else {
            impl_->play_one_shot_filtered(c.name, c.vol, c.pitch * c.sp.doppler, c.sp.pan,
                                          c.sp.lpf_cutoff_hz, prio, c.wet_vol);
            if (!c.secondary_sound_name.empty() && c.secondary_volume > 0.004f) {
                impl_->play_one_shot_filtered(c.secondary_sound_name, c.secondary_volume,
                                              c.pitch * c.sp.doppler, c.sp.pan, c.sp.lpf_cutoff_hz, prio,
                                              c.wet_vol * 0.28f);
                with_telemetry([&c](AcousticDebugTelemetry& t) {
                    ++t.distant_weapon_layers_total;
                    if (c.secondary_sound_name.rfind("wep_tail_", 0) == 0) {
                        ++t.wep_tails_total;
                    }
                    const bool primary_is_wep_dist =
                        (c.name.rfind("wep_", 0) == 0 &&
                         c.name.find("_distant") != std::string::npos);
                    const std::string& rep_dist = (primary_is_wep_dist && c.secondary_sound_name == "wep_noise_distant")
                        ? c.name
                        : c.secondary_sound_name;
                    std::snprintf(t.last_distant_wep_clip, sizeof(t.last_distant_wep_clip),
                                  "%s", rep_dist.c_str());
                });
            }
        }
    };

    std::vector<SpatialCandidate> player_spatial_candidates;
    std::vector<SpatialCandidate> local_threat_candidates;
    std::vector<SpatialCandidate> ai_gun_candidates;
    std::vector<SpatialCandidate> ai_exp_candidates;
    player_spatial_candidates.reserve(8u);
    local_threat_candidates.reserve(16u);
    ai_gun_candidates.reserve(frame.audio_events.size());

    bool manual_reload_fired_this_frame = false;

    for (const auto& ev : frame.audio_events) {
        const float ev_volume = sanitize_clamp(ev.volume, 0.0f, 2.0f, 0.0f);
        if (ev_volume <= 0.0005f) continue;
        const float ev_pitch = sanitize_clamp(ev.pitch, 0.25f, 3.5f, 1.0f);
        const float ev_max_dist = sanitize_float(ev.max_dist, 0.0f);
        const Vec3 ev_velocity = sanitize_vec3(ev.velocity, { 0.0f, 0.0f, 0.0f });

        // Dedicated non-overlapping radio callout channel (with US/RU VO team mapping & filtering)
        if (ev.is_radio || ev.type == SoundEventType::RadioCallout) {
            std::string key = !ev.sound_name.empty() ? ev.sound_name : event_type_to_sound_name(ev.type);
            if (key == "radio_heli_spotted" && frame.hud.spot_banner_timer > 0.0f &&
                icontains(frame.hud.spot_banner_text, "JET")) {
                key = "radio_jet_spotted";
            } else if (key == "radio_enemy_spotted" && frame.hud.spot_banner_timer > 0.0f &&
                       icontains(frame.hud.spot_banner_text, "SNIPER")) {
                key = "radio_sniper_spotted";
            }
            impl_->play_radio_locked(key, ev_volume);
            continue;
        }

        if (ev.type == SoundEventType::CustomSound && ev.sound_name.empty()) {
            continue;
        }

        std::string name = !ev.sound_name.empty() ? ev.sound_name : event_type_to_sound_name(ev.type);
        if (name == "repair_torch_mends" || name == "repair_torch_cuts") name = "repair_torch_hiss";
        if (name == "parachute") {
            if (fired_chute_open_this_frame) {
                continue; // Already fired canopy snap on rising edge of frame.hud.parachuting
            }
            if (impl_->clips.find("parachute") == impl_->clips.end()) {
                name = "parachute_open";
            }
        }

        const PrimaryWeaponId ev_pwid = (ev.primary_weapon_id < static_cast<uint8_t>(PrimaryWeaponId::Count))
            ? static_cast<PrimaryWeaponId>(ev.primary_weapon_id)
            : PrimaryWeaponId::KitDefault;
        const KitGadgetId ev_gid = (ev.gadget_id < static_cast<uint8_t>(KitGadgetId::Count))
            ? static_cast<KitGadgetId>(ev.gadget_id)
            : KitGadgetId::None;
        const PrimaryWeaponId eff_pwid = (ev_pwid != PrimaryWeaponId::KitDefault)
            ? ev_pwid
            : (ev.is_player ? ClampPrimaryWeaponId(frame.hud.primary_weapon_id) : PrimaryWeaponId::KitDefault);
        const uint8_t ev_team = (ev.team != 0u) ? ev.team : player_team;
        // A rocket without a launcher id left a rail or pylon of the player's vehicle. It keeps its own sound
        // instead of taking that of the rifle the player carries.
        const bool is_vehicle_rocket =
            ev.is_player && ev.type == SoundEventType::RocketLaunch && ev.sound_name.empty() &&
            ev_gid == KitGadgetId::None && ev.primary_weapon_id == 0u;

        auto resolve_event_weapon_spec = [&]() -> const WeaponAudioKeySpec* {
            if (eff_pwid != PrimaryWeaponId::KitDefault) {
                return &resolve_weapon_spec(eff_pwid, frame.hud.kit, ev_team);
            }
            if (ev.is_player && !frame.hud.weapon_name.empty()) {
                const bool is_default_assault_str =
                    (frame.hud.weapon_name == "M4A1 CARBINE" && frame.hud.kit != KitId::Assault);
                if (!is_default_assault_str) {
                    if (const WeaponAudioKeySpec* by_name = resolve_weapon_spec_by_name(frame.hud.weapon_name)) {
                        return by_name;
                    }
                }
            }
            if (ev.is_player) {
                return &resolve_weapon_spec(PrimaryWeaponId::KitDefault, frame.hud.kit, ev_team);
            }
            const bool is_ev_ru = (ev_team == 2u);
            if (ev.type == SoundEventType::MgShot) return &kWeaponAudioSpecs[is_ev_ru ? kWepPkp : kWepM249];
            if (ev.type == SoundEventType::SniperShot) return &kWeaponAudioSpecs[is_ev_ru ? kWepSv98 : kWepM40a5];
            if (ev.type == SoundEventType::RocketLaunch) return &kWeaponAudioSpecs[is_ev_ru ? kWepRpg7 : kWepSmaw];
            return &kWeaponAudioSpecs[(ev.team != 0u && is_ev_ru) ? kWepAk74m : kWepM4a1];
        };
        const WeaponAudioKeySpec* ev_wspec = resolve_event_weapon_spec();

        // M4 (F16.2) + Wave A R4: Per-weapon 1:1 reload clip remapping (tactical short vs empty long vs bolt)
        const bool is_reload_ev =
            (name == "reload" || name == "reload_mg" || name == "reload_at" || name == "reload_sniper" ||
             name == "reload_short" || name == "reload_tactical" || name == "reload_long" ||
             name == "reload_empty" || name == "reload_bolt" || name == "bolt_action" || name == "sniper_bolt");
        if (ev.is_player && is_reload_ev) {
            const bool has_r4_reload_meta =
                (ev.primary_weapon_id != 0u) || (ev.gadget_id != 0u) || (ev.is_reload_empty != 0u) ||
                (frame.hud.primary_weapon_id != 0u) ||
                (name == "reload_short" || name == "reload_tactical" || name == "reload_long" ||
                 name == "reload_empty" || name == "reload_bolt" || name == "bolt_action" || name == "sniper_bolt") ||
                (frame.hud.kit == KitId::AntiTank && name == "reload" && frame.hud.active_slot == 0u);
            bool exact_rel = false;
            if (has_r4_reload_meta) {
                const bool is_bolt = (name == "reload_bolt" || name == "bolt_action" || name == "sniper_bolt");
                const bool is_empty = (ev.is_reload_empty != 0u) || (name == "reload_long" || name == "reload_empty");
                std::string picked;
                if (ev_gid == KitGadgetId::AtLauncher ||
                    (frame.hud.active_slot == static_cast<uint8_t>(KitEquipSlot::Gadget1) && frame.hud.kit == KitId::AntiTank)) {
                    picked = impl_->pick_first_loaded_clip(
                        (ev_team == 2u)
                            ? (is_empty
                                ? std::initializer_list<const char*>{ "reload_rpg7_long", "reload_rpg7", "gadget_rpg7_reload", "reload_rpg-7", "reload" }
                                : std::initializer_list<const char*>{ "reload_rpg7_short", "gadget_rpg7_reload", "reload_rpg7", "reload_rpg-7", "reload" })
                            : (is_empty
                                ? std::initializer_list<const char*>{ "reload_smaw_long", "reload_smaw", "gadget_smaw_reload", "reload" }
                                : std::initializer_list<const char*>{ "reload_smaw_short", "gadget_smaw_reload", "reload_smaw", "reload" }),
                        &exact_rel);
                } else if (ev_gid == KitGadgetId::M320GrenadeLauncher) {
                    picked = impl_->pick_first_loaded_clip(
                        { "gadget_m320_reload", "gadget_m320_underslung_reload", "reload_m320", "reload" }, &exact_rel);
                } else if (frame.hud.active_slot == static_cast<uint8_t>(KitEquipSlot::Sidearm) ||
                           ev_gid == KitGadgetId::M9Sidearm) {
                    picked = impl_->pick_first_loaded_clip(
                        is_empty
                            ? std::initializer_list<const char*>{ "reload_m9_long", "reload_m9", "reload" }
                            : std::initializer_list<const char*>{ "reload_m9_short", "reload_m9_long", "reload_m9", "reload" },
                        &exact_rel);
                } else if (ev_wspec) {
                    if (is_bolt && ((ev_wspec->has_bolt && ev_wspec->reload_bolt && *ev_wspec->reload_bolt) ||
                                    name == "sniper_bolt")) {
                        const WeaponAudioKeySpec& bolt_ws = (ev_wspec->has_bolt && ev_wspec->reload_bolt && *ev_wspec->reload_bolt)
                            ? *ev_wspec
                            : resolve_weapon_spec(PrimaryWeaponId::KitDefault, KitId::Sniper, ev_team);
                        picked = impl_->pick_first_loaded_clip(
                            { bolt_ws.reload_bolt, bolt_ws.reload_bolt_alt, bolt_ws.legacy_reload, "reload_sniper", "reload" },
                            &exact_rel);
                    } else if (is_empty) {
                        picked = impl_->pick_first_loaded_clip(
                            { ev_wspec->reload_long, ev_wspec->reload_long_alt, ev_wspec->legacy_reload, "reload" },
                            &exact_rel);
                    } else {
                        picked = impl_->pick_first_loaded_clip(
                            { ev_wspec->reload_short, ev_wspec->reload_short_alt, ev_wspec->reload_long, ev_wspec->legacy_reload, "reload" },
                            &exact_rel);
                    }
                }
                if (!picked.empty()) {
                    name = picked;
                }
            } else {
                const std::string& reload_hint = (name == "reload" && !frame.hud.weapon_name.empty()) ? frame.hud.weapon_name : name;
                const char* mapped_reload = GetPlayerReloadClipKey(frame.hud.kit, player_team, frame.hud.active_slot, reload_hint);
                if (mapped_reload && *mapped_reload && impl_->clips.find(mapped_reload) != impl_->clips.end()) {
                    name = mapped_reload;
                    exact_rel = impl_->has_non_procedural_clip(mapped_reload);
                }
            }
            with_telemetry([&name, exact_rel](AcousticDebugTelemetry& t) {
                std::snprintf(t.last_reload_clip, sizeof(t.last_reload_clip), "%s", name.c_str());
                if (exact_rel) ++t.exact_1to1_routed_total;
            });
            impl_->last_manual_reload_time = frame_time_sec;
            manual_reload_fired_this_frame = true;
        } else if (ev.is_player && name == "tank_cannon") {
            impl_->pending_tank_reload_timers.push_back(0.25f);
        }

        // Wave A R4: Equip / Deploy 1:1 routing
        const bool is_equip_ev =
            (name == "equip" || name == "deploy" || name == "weapon_deploy" ||
             name == "pistol_deploy" || name == "knife_deploy" || name.rfind("equip_", 0) == 0);
        if (is_equip_ev) {
            bool exact_eq = false;
            std::string eq_picked;
            if (name == "pistol_deploy" && ev_gid == KitGadgetId::None && ev.primary_weapon_id == 0u) {
                eq_picked = impl_->pick_first_loaded_clip({ "equip_m9", "pistol_deploy" }, &exact_eq);
            } else if ((name.rfind("equip_", 0) == 0 || name == "knife_deploy") && impl_->has_clip_entry(name, true)) {
                eq_picked = name;
                exact_eq = true;
            } else {
                const KitEquipSlot eq_slot = (ev.is_player && frame.hud.active_slot < static_cast<uint8_t>(KitEquipSlot::Count))
                    ? static_cast<KitEquipSlot>(frame.hud.active_slot)
                    : KitEquipSlot::Primary;
                const char* canon_eq = GetWeaponEquipClipKey(eq_slot, eff_pwid, frame.hud.kit, ev_team, ev_gid);
                const char* alt_eq = (ev_wspec && eq_slot == KitEquipSlot::Primary) ? ev_wspec->equip_alt : "";
                eq_picked = impl_->pick_first_loaded_clip({ canon_eq, alt_eq, "equip_m4a1", "equip_ak74m", "pistol_deploy", "grenade_throw" }, &exact_eq);
            }
            if (!eq_picked.empty()) {
                name = eq_picked;
            }
            with_telemetry([&name, exact_eq](AcousticDebugTelemetry& t) {
                std::snprintf(t.last_weapon_equip_clip, sizeof(t.last_weapon_equip_clip), "%s", name.c_str());
                if (exact_eq) ++t.exact_1to1_routed_total;
            });
        }

        const bool is_ballistic_type =
            (ev.type == SoundEventType::RifleShot) ||
            (ev.type == SoundEventType::MgShot) ||
            (ev.type == SoundEventType::SniperShot) ||
            (ev.type == SoundEventType::RocketLaunch);
        const bool is_ballistic_gadget =
            (ev_gid == KitGadgetId::AtLauncher) ||
            (ev_gid == KitGadgetId::M320GrenadeLauncher) ||
            (ev_gid == KitGadgetId::M9Sidearm);

        // Wave A R4: Gadget activation / deploy / detonation routing
        const bool is_knife_cue = (name == "knife_stab" || name == "knife_slash" || name == "knife_hit");
        const bool is_soflam_cue = (name == "soflam_lock");
        const bool is_generic_gadget_cue =
            (name == "gadget" || name == "gadget_use" || name == "gadget_deploy" ||
             name == "gadget_activate" || name == "gadget_detonate");
        const bool is_explicit_gadget_ev =
            (!is_reload_ev && !is_equip_ev &&
             (is_knife_cue || is_soflam_cue || is_generic_gadget_cue ||
              (ev_gid != KitGadgetId::None && ev.sound_name.empty() && !(is_ballistic_type && is_ballistic_gadget))));
        if (is_explicit_gadget_ev) {
            KitGadgetId eff_gid = ev_gid;
            const KitEquipSlot act_slot = (ev.is_player && frame.hud.active_slot < static_cast<uint8_t>(KitEquipSlot::Count))
                ? static_cast<KitEquipSlot>(frame.hud.active_slot)
                : KitEquipSlot::Gadget1;
            const bool is_frag_slot = (ev_gid == KitGadgetId::None && ev.is_player &&
                                       act_slot == KitEquipSlot::Grenade && !is_knife_cue && !is_soflam_cue);
            if (eff_gid == KitGadgetId::None && !is_frag_slot) {
                if (is_knife_cue) {
                    eff_gid = KitGadgetId::Knife;
                } else if (is_soflam_cue) {
                    eff_gid = KitGadgetId::Soflam;
                } else if (ev.is_player) {
                    eff_gid = resolve_default_slot_gadget(act_slot, frame.hud.kit, KitGadgetId::None);
                    if (eff_gid == KitGadgetId::None) {
                        eff_gid = DefaultKitLoadout(frame.hud.kit).gadget1;
                    }
                } else {
                    eff_gid = DefaultKitLoadout(frame.hud.kit).gadget1;
                }
            }
            const uint8_t stage = (name == "gadget_deploy")
                ? 0u
                : ((name == "gadget_detonate" || is_soflam_cue || name == "knife_hit") ? 2u : 1u);
            bool exact_g = false;
            std::string resolved_g;
            const char* gkey = nullptr;
            if (is_frag_slot) {
                gkey = (stage == 0u) ? "equip_m67" : ((stage == 2u) ? "grenade_bounce" : "grenade_throw");
                resolved_g = (stage == 0u)
                    ? impl_->pick_first_loaded_clip({ "equip_m67", "grenade_throw" }, &exact_g)
                    : ((stage == 2u)
                        ? impl_->pick_first_loaded_clip({ "grenade_bounce", "grenade_throw" }, &exact_g)
                        : impl_->pick_first_loaded_clip({ "wep_m67_fire", "grenade_throw" }, &exact_g));
            } else {
                gkey = GetGadgetClipKey(eff_gid, ev_team, stage);
                if (gkey && *gkey) {
                    if (eff_gid == KitGadgetId::Knife && stage == 2u) {
                        resolved_g = impl_->pick_first_loaded_clip(
                            { "player_hit_body", "knife_stab", "gadget_knife_impact", "grenade_throw" }, &exact_g);
                    } else if (eff_gid == KitGadgetId::Knife && stage == 1u) {
                        resolved_g = impl_->pick_first_loaded_clip(
                            { "knife_stab", "gadget_knife_stab", "grenade_throw" }, &exact_g);
                    } else if (eff_gid == KitGadgetId::Soflam && stage == 2u) {
                        resolved_g = impl_->pick_first_loaded_clip(
                            { "gadget_soflam_locked", "gadget_soflam_tracking", "missile_lock" }, &exact_g);
                    } else if (eff_gid == KitGadgetId::AtMine && stage == 1u) {
                        resolved_g = impl_->pick_first_loaded_clip(
                            { "gadget_at_mine_plant", "gadget_at_mine_deploy", "at_mine_plant" }, &exact_g);
                    } else if (eff_gid == KitGadgetId::Claymore && stage == 1u) {
                        resolved_g = impl_->pick_first_loaded_clip(
                            { "gadget_claymore_plant", "gadget_claymore_deploy", "claymore_plant" }, &exact_g);
                    } else {
                        resolved_g = impl_->pick_first_loaded_clip({ gkey }, &exact_g);
                    }
                }
            }
            if (gkey && *gkey) {
                name = !resolved_g.empty() ? resolved_g : impl_->resolve_clip_key(gkey);
                with_telemetry([&name, exact_g](AcousticDebugTelemetry& t) {
                    std::snprintf(t.last_gadget_clip, sizeof(t.last_gadget_clip), "%s", name.c_str());
                    if (exact_g) ++t.exact_1to1_routed_total;
                });
            }
        }

        // Wave A R4: 1:1 Weapon Fire routing (1P & 3P, Unsuppressed & Suppressed)
        const bool is_generic_shot_name =
            ev.sound_name.empty() ||
            (name == "rifle") || (name == "mg") || (name == "sniper") || (name == "rocket") ||
            (name == "rifle_suppressed") || (name == "sniper_suppressed") || (name == "pistol_m9");
        const bool is_custom_shot_event =
            (ev.type == SoundEventType::CustomSound) &&
            ((name == "rifle") || (name == "mg") || (name == "sniper") || (name == "rocket") ||
             (name == "rifle_suppressed") || (name == "sniper_suppressed") || (name == "pistol_m9"));
        const bool ev_silenced =
            (ev.silenced != 0u) ||
            (name == "rifle_suppressed") || (name == "sniper_suppressed") ||
            (ev.is_player && ev.sound_name.empty() && !is_vehicle_rocket &&
             frame.hud.active_slot == static_cast<uint8_t>(KitEquipSlot::Primary) &&
             frame.hud.weapon_suppressed && is_ballistic_type);
        const bool shot_indoors = ev.is_player && impl_->env_zone == AudioEnvZone::Interior;
        if (!is_reload_ev && !is_equip_ev && !is_explicit_gadget_ev && !is_vehicle_rocket &&
            (((is_ballistic_type || is_custom_shot_event) && is_generic_shot_name) ||
             name == "pistol_m9" || name == "rifle_suppressed" || name == "sniper_suppressed")) {
            bool exact_wep = false;
            std::string wep_picked;
            if (ev_gid == KitGadgetId::AtLauncher) {
                wep_picked = impl_->pick_weapon_fire_clip(
                    kWeaponAudioSpecs[(ev_team == 2u) ? kWepRpg7 : kWepSmaw], false, false, shot_indoors, &exact_wep);
            } else if (ev_gid == KitGadgetId::M320GrenadeLauncher) {
                wep_picked = impl_->pick_first_loaded_clip(
                    { shot_indoors ? "wep_m320_fire_in" : "", "wep_m320_fire", "gadget_m320_fire", "m320_fire", "rocket" }, &exact_wep);
            } else if (ev_gid == KitGadgetId::M9Sidearm || name == "pistol_m9" ||
                       (ev.is_player && frame.hud.active_slot == static_cast<uint8_t>(KitEquipSlot::Sidearm) && ev.sound_name.empty())) {
                wep_picked = impl_->pick_weapon_fire_clip(kWeaponAudioSpecs[kWepM9], ev_silenced, false, shot_indoors, &exact_wep);
                if (wep_picked.empty()) wep_picked = "rifle";
            } else if (ev_gid == KitGadgetId::Knife) {
                wep_picked = impl_->pick_first_loaded_clip({ "knife_stab", "gadget_knife_stab", "grenade_throw" }, &exact_wep);
            } else if (ev_wspec) {
                wep_picked = impl_->pick_weapon_fire_clip(
                    *ev_wspec, ev_silenced, ev.barrel == static_cast<uint8_t>(BarrelAttachment::HeavyBarrel),
                    shot_indoors, &exact_wep);
            }
            if (!wep_picked.empty()) {
                name = wep_picked;
            }
            with_telemetry([&name, exact_wep](AcousticDebugTelemetry& t) {
                std::snprintf(t.last_weapon_fire_clip, sizeof(t.last_weapon_fire_clip), "%s", name.c_str());
                if (exact_wep) ++t.exact_1to1_routed_total;
            });
        }

        // R1.5 (Section 12b): Zone/weather-aware expanded surface footsteps
        if (name.rfind("step_", 0) == 0) {
            const bool is_sprint = (name.size() > 7u && name.rfind("_sprint") == name.size() - 7u);
            if (impl_->env_zone == AudioEnvZone::Interior &&
                (name.rfind("step_concrete", 0) == 0 || name.rfind("step_wood", 0) == 0 || name.rfind("step_dirt", 0) == 0)) {
                const char* cand_step = is_sprint ? "step_indoor_sprint" : "step_indoor";
                if (impl_->has_non_procedural_clip(std::string(cand_step) + "_0") ||
                    impl_->has_non_procedural_clip(cand_step)) {
                    name = cand_step;
                }
            } else if (frame.weather == WeatherPreset::OvercastStorm && name.rfind("step_concrete", 0) == 0) {
                const char* cand_step = is_sprint ? "step_watertarmac_sprint" : "step_watertarmac";
                if (impl_->has_non_procedural_clip(std::string(cand_step) + "_0") ||
                    impl_->has_non_procedural_clip(cand_step)) {
                    name = cand_step;
                }
            } else if (impl_->env_zone == AudioEnvZone::Open && name.rfind("step_grass", 0) == 0 &&
                       ((impl_->pitch_jitter_seq & 1u) != 0u)) {
                const char* cand_step = is_sprint ? "step_forest_sprint" : "step_forest";
                if (impl_->has_non_procedural_clip(std::string(cand_step) + "_0") ||
                    impl_->has_non_procedural_clip(cand_step)) {
                    name = cand_step;
                }
            } else if (name == "step_metal" && frame.hud.in_vehicle_idx >= 0 &&
                       (impl_->has_non_procedural_clip("step_vehicle_metal_0") ||
                        impl_->has_non_procedural_clip("step_vehicle_metal"))) {
                name = "step_vehicle_metal";
            }
        }

        const bool is_exp =
            (ev.type == SoundEventType::Explosion) ||
            (name == "explosion") || (name == "explosion_heavy") ||
            (name == "explosion_vehicle") || (name == "explosion_c4") ||
            (name == "explosion_debris") || (name == "explosion_distant");
        const bool is_distant_world_sound = is_exp || (name == "arty_whistle");
        const bool is_medic_revive = (ev.type == SoundEventType::MedicRevive) || (name == "medic_revive");
        const bool is_suppressed_shot =
            ev_silenced ||
            (name == "rifle_suppressed") || (name == "sniper_suppressed") ||
            (name.find("_suppressed") != std::string::npos);
        const bool is_gadget_or_sidearm =
            is_suppressed_shot || is_equip_ev || is_explicit_gadget_ev ||
            (ev_gid != KitGadgetId::None) ||
            (name.rfind("gadget_", 0) == 0) ||
            (name.rfind("equip_", 0) == 0) ||
            (name.rfind("wep_m9_", 0) == 0) || (name.rfind("attach_", 0) == 0) ||
            (name == "weapon_zoom") || (name == "weapon_dry_fire") ||
            (name == "knife_deploy") || (name == "knife_stab") ||
            (name == "knife_slash") || (name == "knife_hit") || (name == "soflam_lock") ||
            (name == "pistol_m9") || (name == "pistol_deploy") || (name == "m320_fire") ||
            (name == "c4_plant") || (name == "c4_detonator") || (name == "c4_beep") || (name == "tugs_beep") ||
            (name == "repair_torch_hiss") || (name == "repair_torch_idle") ||
            (name == "bag_throw") || (name == "bag_drop") || (name == "ammo_pickup") ||
            (name == "defib_charge") || (name == "defib_zap") ||
            (name == "claymore_plant") || (name == "at_mine_plant");
        if (is_medic_revive || is_gadget_or_sidearm) {
            with_telemetry([is_medic_revive, is_gadget_or_sidearm, is_explicit_gadget_ev, &name](AcousticDebugTelemetry& t) {
                if (is_medic_revive) ++t.medic_revive_total;
                if (is_gadget_or_sidearm) ++t.gadget_events_total;
                if (!is_explicit_gadget_ev &&
                    (name.rfind("gadget_", 0) == 0 || name == "m320_fire" || name == "c4_plant" ||
                     name == "c4_detonator" || name == "defib_charge" || name == "defib_zap" ||
                     name == "repair_torch_hiss" || name == "repair_torch_idle" || name == "at_mine_plant" ||
                     name == "claymore_plant" || name == "tugs_beep" || name == "bag_throw" || name == "bag_drop")) {
                    std::snprintf(t.last_gadget_clip, sizeof(t.last_gadget_clip), "%s", name.c_str());
                }
            });
        }
        auto apply_subtle_pitch_var = [&](float base_pitch, float range) -> float {
            if (std::abs(base_pitch - 1.0f) > 0.008f) return base_pitch;
            const uint32_t seq = ++impl_->pitch_jitter_seq;
            static constexpr float kOffsets[8] = { 0.0f, -0.65f, 0.45f, -0.30f, 0.85f, -0.80f, 0.30f, 0.60f };
            return sanitize_clamp(base_pitch + kOffsets[seq & 7u] * range, 0.70f, 1.40f, 1.0f);
        };
        const bool is_player_vital =
            (ev.type == SoundEventType::PlayerHitImpact) ||
            (ev.type == SoundEventType::HeadshotKill) ||
            (ev.type == SoundEventType::KillConfirm) ||
            (ev.type == SoundEventType::Hitmarker) ||
            (name.rfind("player_hit", 0) == 0) ||
            (name == "player_injured") ||
            (name.rfind("veh_hull_hit", 0) == 0) ||
            (name.rfind("veh_armor_hit", 0) == 0) ||
            (name == "veh_interior_armor") ||
            (name == "veh_damage_warn") ||
            (name == "veh_hit_confirm") ||
            (name.rfind("getting_killed", 0) == 0) ||
            is_medic_revive;
        const bool is_instant_combat_1p =
            is_player_vital ||
            (ev.type == SoundEventType::BodyFallThud);

        // Sprint 26: Close-head BulletWhiz (<0.45m from ear) plays instantaneously (delay=0.0f)
        if (ev.type == SoundEventType::BulletWhiz || name == "bullet_whiz") {
            if (!is_vec3_finite(ev.pos)) continue;
            const Vec3 delta = ev.pos - impl_->listener_pos;
            const float dist = length(delta);
            float whiz_pan = 0.0f;
            if (dist > 0.005f) {
                const Vec3 dir = delta / dist;
                whiz_pan = sanitize_clamp(dot(dir, impl_->listener_right) * 1.4f, -0.95f, 0.95f, 0.0f);
            }
            with_telemetry([whiz_pan](AcousticDebugTelemetry& t) {
                t.last_whiz_pan = whiz_pan;
                t.last_whiz_delay_sec = 0.0f;
                ++t.whiz_total;
            });
            impl_->play_one_shot_filtered(name, clamp_val(ev_volume, 0.0f, 1.35f), ev_pitch, whiz_pan,
                                          20000.0f, VoicePriority::Critical1P);
            continue;
        }

        // Sprint 23+26+53: PlayerVital & Critical1P 1P routing
        if ((ev.is_player || is_instant_combat_1p) && !is_distant_world_sound) {
            const float p1_pitch = is_gadget_or_sidearm ? apply_subtle_pitch_var(ev_pitch, 0.035f) : ev_pitch;
            bool fired_1p_wep_tail = false;
            if (is_player_vital) {
                impl_->play_one_shot_filtered(name, clamp_val(ev_volume, 0.0f, 1.65f), p1_pitch, 0.0f,
                                              20000.0f, VoicePriority::PlayerVital, 0.0f);
            } else {
                const bool is_wep_prefix =
                    (name.rfind("wep_", 0) == 0 && name.rfind("wep_distant_", 0) != 0 &&
                     name.rfind("wep_tail_", 0) != 0 && name.rfind("wep_noise_", 0) != 0);
                const bool is_1p_weapon =
                    (ev.type == SoundEventType::RifleShot) || (ev.type == SoundEventType::MgShot) ||
                    (ev.type == SoundEventType::SniperShot) || (ev.type == SoundEventType::RocketLaunch) ||
                    (ev.type == SoundEventType::StealthHeliCannon) ||
                    (name == "gau8") || (name == "m320_fire") || (name == "gadget_m320_fire") ||
                    (name == "pistol_m9") || (name == "mounted_hmg") || is_wep_prefix || is_suppressed_shot;
                // Indoor clips already carry the sound of the room, so they need less reverb on top.
                const bool has_room_sound = name.size() > 3u && name.compare(name.size() - 3u, 3u, "_in") == 0;
                const float wet_1p = is_1p_weapon
                    ? (clamp_val(ev_volume, 0.0f, 1.25f) * zone_preset.fp_wet_send * (has_room_sound ? 0.5f : 1.0f))
                    : 0.0f;
                impl_->play_one_shot_filtered(name, ev_volume, p1_pitch, 0.0f, 20000.0f,
                                              VoicePriority::Critical1P, wet_1p);
                if (is_1p_weapon && impl_->casing_cd <= 0.0f) {
                    const char* ck = (name == "mounted_hmg" || name == "stealth_heli_cannon" || name == "gau8")
                        ? "casing_50cal"
                        : ((name == "m320_fire" || name == "gadget_m320_fire" ||
                            name.find("spas12") != std::string::npos || name.find("jackhammer") != std::string::npos)
                            ? "casing_shotgun"
                            : ((impl_->env_zone == AudioEnvZone::Interior) ? "casing_drop_indoor" : "casing_drop"));
                    if (impl_->has_non_procedural_clip(std::string(ck) + "_0") ||
                        impl_->has_non_procedural_clip(ck)) {
                        impl_->pending_casing_timers.push_back(Impl::PendingCasingTimer{ 0.24f, ck, 0.20f, 0.28f, true });
                        impl_->casing_cd = 0.09f;
                    }
                }
                if (!is_reload_ev && !is_equip_ev && !is_explicit_gadget_ev &&
                    ev_wspec && ev_wspec->has_bolt &&
                    (ev.type == SoundEventType::SniperShot ||
                     name == "sniper_suppressed" ||
                     is_wep_prefix ||
                     std::strcmp(ev_wspec->id, "xp2_spas12") == 0)) {
                    bool exact_bolt = false;
                    const std::string bolt_key = impl_->pick_first_loaded_clip(
                        { ev_wspec->reload_bolt, ev_wspec->reload_bolt_alt }, &exact_bolt);
                    if (exact_bolt && !bolt_key.empty()) {
                        impl_->pending_casing_timers.push_back(Impl::PendingCasingTimer{ 0.38f, bolt_key, 0.42f, 0.10f, false });
                    }
                }
                if (is_1p_weapon && impl_->wep_tail_1p_cd <= 0.0f) {
                    const char* tk = select_wep_tail_key(ev.type, name);
                    if (impl_->has_non_procedural_clip(std::string(tk) + "_0") ||
                        impl_->has_non_procedural_clip(tk)) {
                        // The echo of a suppressed shot is still there, but TC plays it about 10 dB lower.
                        const float tv = clamp_val(ev_volume, 0.0f, 1.0f) * (is_suppressed_shot ? 0.09f : 0.28f);
                        impl_->play_one_shot_filtered(tk, tv, 1.0f, 0.0f, 12000.0f,
                                                      VoicePriority::HighImpact, tv * zone_preset.world_wet_send);
                        fired_1p_wep_tail = true;
                        impl_->wep_tail_1p_cd = 0.18f;
                    }
                }
            }
            with_telemetry([fired_1p_wep_tail](AcousticDebugTelemetry& t) {
                if (fired_1p_wep_tail) ++t.wep_tails_total;
                ++t.instant_1p_total;
            });
            continue;
        }

        if (!is_vec3_finite(ev.pos)) continue;

        // Sprint 36+64+M4(F16.2): Outdoor firearm, suppressed, gadget & 3P distant layering
        const bool is_wep_prefix_3p =
            (name.rfind("wep_", 0) == 0 && name.rfind("wep_distant_", 0) != 0 &&
             name.rfind("wep_tail_", 0) != 0 && name.rfind("wep_noise_", 0) != 0);
        const bool is_combat_weapon =
            (ev.type == SoundEventType::RifleShot) ||
            (ev.type == SoundEventType::MgShot) ||
            (ev.type == SoundEventType::SniperShot) ||
            (ev.type == SoundEventType::RocketLaunch) ||
            (ev.type == SoundEventType::StealthHeliCannon) ||
            (name == "gau8") || (name == "m320_fire") || (name == "gadget_m320_fire") ||
            (name == "pistol_m9") || is_wep_prefix_3p;
        const bool is_nearby_step =
            (name.rfind("step_", 0) == 0) || (name == "prone_crawl");
        const bool is_tactical_gadget_fx = is_gadget_or_sidearm && !is_combat_weapon && !is_suppressed_shot;

        const float max_dist = is_exp
            ? std::max(ev_max_dist, 950.0f)
            : (is_suppressed_shot
                ? ((ev_max_dist > 1.0f) ? ev_max_dist : 110.0f)
                : (is_tactical_gadget_fx
                    ? ((ev_max_dist > 1.0f) ? ev_max_dist : 52.0f)
                    : (is_combat_weapon
                        ? std::max(ev_max_dist, (name == "pistol_m9" || name == "wep_m9_fire") ? 220.0f : 320.0f)
                        : ((ev_max_dist > 1.0f) ? ev_max_dist : 320.0f))));
        const float ref_dist = is_exp
            ? 14.0f
            : (is_suppressed_shot
                ? 10.0f
                : (is_tactical_gadget_fx
                    ? 8.0f
                    : (is_combat_weapon ? 24.0f : ((name == "arty_whistle") ? 85.0f : 9.5f))));

        const SpatialParams sp = ComputeSpatialAudio(
            impl_->listener_pos, impl_->listener_fwd, impl_->listener_right, impl_->listener_vel,
            ev.pos, ev_velocity, max_dist, ref_dist, impl_->wind_vel);
        if (!sp.audible) continue;

        // Sprint 64: Turncoat dynamic explosion tiering
        if (is_exp && name == "explosion") {
            if (sp.distance > 160.0f && impl_->clips.find("explosion_distant") != impl_->clips.end()) {
                name = "explosion_distant";
            } else if ((ev_max_dist >= 500.0f || ev_volume >= 0.92f) &&
                       impl_->clips.find("explosion_heavy") != impl_->clips.end()) {
                name = "explosion_heavy";
            }
        }

        const float close_exp_boost = (is_exp && sp.distance < 26.0f) ? 1.25f : 1.0f;
        float vol = ev_volume * sp.gain * (is_exp ? 0.95f : 0.86f) * close_exp_boost;
        if (!std::isfinite(vol) || vol <= 0.004f) continue;

        std::string sec_name;
        float sec_vol = 0.0f;
        const bool is_3p_ballistic_gun =
            !ev.is_player &&
            (ev.type == SoundEventType::RifleShot ||
             ev.type == SoundEventType::MgShot ||
             ev.type == SoundEventType::SniperShot) &&
            !is_suppressed_shot &&
            (name != "pistol_m9") && (name != "wep_m9_fire");
        const bool is_3p_launcher =
            !ev.is_player && ev.type == SoundEventType::RocketLaunch && ev_gid == KitGadgetId::AtLauncher;
        if ((is_3p_ballistic_gun || is_3p_launcher) && sp.distance >= 35.0f) {
            bool exact_dist = false;
            std::string dist_key;
            if (ev_wspec && ev_wspec->distant && *ev_wspec->distant) {
                dist_key = impl_->pick_first_loaded_clip({ ev_wspec->distant, ev_wspec->distant_alt }, &exact_dist);
            }
            if (!exact_dist || dist_key.empty()) {
                dist_key = (ev.type == SoundEventType::MgShot) ? "wep_distant_lmg" : "wep_distant_oneshot";
            }
            if (impl_->clips.find(dist_key) != impl_->clips.end()) {
                const float blend = saturate((sp.distance - 35.0f) / 75.0f);
                if (sp.distance < 110.0f) {
                    sec_name = dist_key;
                    sec_vol = vol * clamp_val(0.35f + 0.65f * blend, 0.0f, 1.0f);
                    vol *= lerp(1.0f, 0.30f, blend);
                } else {
                    name = dist_key;
                    if (impl_->clips.find("wep_noise_distant") != impl_->clips.end()) {
                        sec_name = "wep_noise_distant";
                        sec_vol = vol * 0.55f;
                    }
                }
            }
        }
        if (sec_name.empty() && !ev.is_player && !is_suppressed_shot &&
            (is_3p_ballistic_gun || ev.type == SoundEventType::RocketLaunch) &&
            sp.distance >= 18.0f) {
            const char* tk = select_wep_tail_key(ev.type, name);
            if (impl_->has_non_procedural_clip(std::string(tk) + "_0") ||
                impl_->has_non_procedural_clip(tk)) {
                sec_name = tk;
                sec_vol = vol * 0.28f;
            }
        }

        SpatialCandidate cand{};
        cand.name = std::move(name);
        cand.secondary_sound_name = std::move(sec_name);
        cand.pos = ev.pos;
        cand.vol = vol;
        cand.secondary_volume = sec_vol;
        cand.wet_vol = vol * zone_preset.world_wet_send;
        cand.pitch = (is_exp || is_gadget_or_sidearm)
            ? apply_subtle_pitch_var(ev_pitch, is_exp ? 0.05f : 0.035f)
            : ev_pitch;
        const float prox_boost = 1.0f + 28.0f / (8.0f + sp.distance);
        cand.priority = sanitize_float(
            sp.gain * ev_volume * prox_boost + (is_nearby_step ? 1.8f : 0.0f) + ((is_exp && sp.distance < 42.0f) ? 4.5f : 0.0f),
            0.0f);
        cand.sp = sp;
        cand.is_exp = is_exp;

        const bool is_wood_or_mcom = (name == "wood_break") || (name.rfind("mcom_", 0) == 0);
        if (ev.is_player) {
            player_spatial_candidates.push_back(std::move(cand));
        } else if ((is_exp && sp.distance < 42.0f) || is_wood_or_mcom) {
            local_threat_candidates.push_back(std::move(cand));
        } else if (!is_exp && is_nearby_step) {
            local_threat_candidates.push_back(std::move(cand));
        } else if (is_exp) {
            ai_exp_candidates.push_back(std::move(cand));
        } else {
            ai_gun_candidates.push_back(std::move(cand));
        }
    }

    // M4 (F16.2) + Wave A R4: Auto-reload rising-edge detection on frame.hud.reload_progress (deduped against manual reload)
    if (gameplay_active && !frame.hud.free_cam && frame.hud.player_alive && frame.hud.in_vehicle_idx < 0) {
        const float cur_rp = sanitize_float(frame.hud.reload_progress, 0.0f);
        if (impl_->prev_reload_progress <= 0.001f && cur_rp > 0.001f &&
            !manual_reload_fired_this_frame &&
            (frame_time_sec - impl_->last_manual_reload_time) > 0.15f) {
            std::string rel_key;
            if (frame.hud.primary_weapon_id != 0u ||
                (frame.hud.kit == KitId::AntiTank && frame.hud.active_slot == 0u)) {
                const PrimaryWeaponId hud_pwid = ClampPrimaryWeaponId(frame.hud.primary_weapon_id);
                const WeaponAudioKeySpec& ws = resolve_weapon_spec(hud_pwid, frame.hud.kit, player_team);
                const bool empty_rel = (frame.hud.ammo <= 0);
                if (frame.hud.active_slot == static_cast<uint8_t>(KitEquipSlot::Sidearm)) {
                    rel_key = impl_->pick_first_loaded_clip(
                        empty_rel
                            ? std::initializer_list<const char*>{ "reload_m9_long", "reload_m9", "reload" }
                            : std::initializer_list<const char*>{ "reload_m9_short", "reload_m9_long", "reload_m9", "reload" });
                } else {
                    rel_key = impl_->pick_first_loaded_clip(
                        empty_rel
                            ? std::initializer_list<const char*>{ ws.reload_long, ws.reload_long_alt, ws.legacy_reload, "reload" }
                            : std::initializer_list<const char*>{ ws.reload_short, ws.reload_short_alt, ws.reload_long, ws.legacy_reload, "reload" });
                }
            } else {
                const std::string& auto_hint = !frame.hud.weapon_name.empty() ? frame.hud.weapon_name : std::string("reload");
                const char* auto_rel = GetPlayerReloadClipKey(frame.hud.kit, player_team, frame.hud.active_slot, auto_hint);
                rel_key = (auto_rel && *auto_rel && impl_->clips.find(auto_rel) != impl_->clips.end())
                    ? std::string(auto_rel)
                    : std::string("reload");
            }
            if (rel_key.empty()) rel_key = "reload";
            impl_->play_one_shot_filtered(rel_key, 0.85f, 1.0f, 0.0f, 20000.0f, VoicePriority::Critical1P);
            with_telemetry([&rel_key](AcousticDebugTelemetry& t) {
                std::snprintf(t.last_reload_clip, sizeof(t.last_reload_clip), "%s", rel_key.c_str());
            });
            if (impl_->vo_reload_cd <= 0.0f) {
                impl_->play_radio_locked("radio_reloading", 0.65f);
                impl_->vo_reload_cd = 14.0f;
            }
        }
        impl_->prev_reload_progress = cur_rp;
    } else {
        impl_->prev_reload_progress = 0.0f;
    }

    // M4 (F16.3): Cooldown-gated tactical US/RU VO triggers from live turncoat state
    if (gameplay_active && !frame.hud.free_cam && frame.hud.player_alive) {
        // 1. Spotting banner rising edge
        const float cur_spot = sanitize_float(frame.hud.spot_banner_timer, 0.0f);
        if (cur_spot > 0.05f && impl_->prev_spot_banner_timer <= 0.05f && impl_->vo_spot_cd <= 0.0f) {
            const std::string stxt(frame.hud.spot_banner_text);
            if (icontains(stxt, "JET")) {
                impl_->play_radio_locked("radio_jet_spotted", 0.72f);
            } else if (icontains(stxt, "CHOPPER") || icontains(stxt, "HELI")) {
                impl_->play_radio_locked("radio_heli_spotted", 0.72f);
            } else if (icontains(stxt, "ARMOR") || icontains(stxt, "TANK")) {
                impl_->play_radio_locked("radio_tank_spotted", 0.72f);
            } else if (icontains(stxt, "SNIPER")) {
                impl_->play_radio_locked("radio_sniper_spotted", 0.72f);
            } else if (!stxt.empty()) {
                impl_->play_radio_locked("radio_enemy_spotted", 0.72f);
            }
            impl_->vo_spot_cd = 6.0f;
        }
        impl_->prev_spot_banner_timer = cur_spot;

        // 2. Control point capture/loss transitions
        if (impl_->prev_cp_owners.size() != frame.control_points.size()) {
            impl_->prev_cp_owners.resize(frame.control_points.size());
            for (size_t i = 0; i < frame.control_points.size(); ++i) {
                impl_->prev_cp_owners[i] = frame.control_points[i].owner_team;
            }
        } else if (impl_->vo_obj_cd <= 0.0f) {
            for (size_t i = 0; i < frame.control_points.size(); ++i) {
                const int32_t prev_own = impl_->prev_cp_owners[i];
                const int32_t cur_own = frame.control_points[i].owner_team;
                if (prev_own != cur_own) {
                    if (cur_own == static_cast<int32_t>(player_team)) {
                        impl_->play_radio_locked("radio_flag_captured", 0.74f);
                        impl_->vo_obj_cd = 6.0f;
                        break;
                    } else if (prev_own == static_cast<int32_t>(player_team)) {
                        impl_->play_radio_locked("radio_flag_lost", 0.74f);
                        impl_->vo_obj_cd = 6.0f;
                        break;
                    }
                }
            }
            for (size_t i = 0; i < frame.control_points.size(); ++i) {
                impl_->prev_cp_owners[i] = frame.control_points[i].owner_team;
            }
        }

        // 3. Nearby active grenade warning
        if (impl_->vo_grenade_cd <= 0.0f) {
            for (const auto& gpos : frame.active_grenades) {
                if (is_vec3_finite(gpos) && length(gpos - impl_->listener_pos) < 12.0f) {
                    impl_->play_radio_locked("radio_frag_out", 0.76f);
                    impl_->vo_grenade_cd = 10.0f;
                    break;
                }
            }
        }

        // 4. Low HP medic request / empty ammo request
        const float safe_hp_vo = sanitize_float(frame.hud.hp, 100.0f);
        const float safe_max_hp_vo = std::max(1.0f, sanitize_float(frame.hud.max_hp, 100.0f));
        const float hp_frac = safe_hp_vo / safe_max_hp_vo;
        if (hp_frac < 0.38f && impl_->vo_medic_cd <= 0.0f) {
            impl_->play_radio_locked((player_team == 2u) ? "vo_ru_req_medic" : "vo_us_req_medic", 0.68f);
            impl_->vo_medic_cd = 18.0f;
        } else if (frame.hud.in_vehicle_idx < 0 && frame.hud.ammo == 0 && frame.hud.reserve_ammo == 0 &&
                   impl_->vo_ammo_cd <= 0.0f) {
            impl_->play_radio_locked((player_team == 2u) ? "vo_ru_req_ammo" : "vo_us_req_ammo", 0.68f);
            impl_->vo_ammo_cd = 18.0f;
        }

        // 5. Endgame ticket lead/loss callout
        if (impl_->vo_ticket_cd <= 0.0f) {
            const int32_t my_t = (player_team == 2u) ? frame.stats.team2_tickets : frame.stats.team1_tickets;
            const int32_t en_t = (player_team == 2u) ? frame.stats.team1_tickets : frame.stats.team2_tickets;
            if (my_t > 0 && en_t > 0 && std::min(my_t, en_t) < 300 && std::abs(my_t - en_t) >= 50) {
                impl_->play_radio_locked((my_t > en_t) ? "radio_victory" : "radio_defeat", 0.74f);
                impl_->vo_ticket_cd = 45.0f;
            }
        }
    } else {
        impl_->prev_spot_banner_timer = 0.0f;
    }

    // Prioritize spatial candidate queues (with strictly finite priorities) and trim to per-frame budgets
    if (!local_threat_candidates.empty()) {
        std::stable_sort(local_threat_candidates.begin(), local_threat_candidates.end(),
                         [](const SpatialCandidate& a, const SpatialCandidate& b) {
                             return a.priority > b.priority;
                         });
        if (local_threat_candidates.size() > 8u) local_threat_candidates.resize(8u);
    }

    bool dispatch_ai_exp = false;
    if (!ai_exp_candidates.empty()) {
        const bool exp_cd_ready =
            (impl_->last_ai_exp_time < 0.0f) ||
            (frame_time_sec < impl_->last_ai_exp_time) ||
            ((frame_time_sec == impl_->last_ai_exp_time) && ai_exp_candidates.size() <= 2u) ||
            ((frame_time_sec - impl_->last_ai_exp_time) >= 0.0449f);
        if (exp_cd_ready) {
            std::stable_sort(ai_exp_candidates.begin(), ai_exp_candidates.end(),
                             [](const SpatialCandidate& a, const SpatialCandidate& b) {
                                 return a.priority > b.priority;
                             });
            if (ai_exp_candidates.size() > 3u) ai_exp_candidates.resize(3u);
            dispatch_ai_exp = true;
            impl_->last_ai_exp_time = frame_time_sec;
        }
    }

    bool dispatch_ai_gun = false;
    if (!ai_gun_candidates.empty()) {
        const bool gun_cd_ready =
            (impl_->last_ai_gun_time < 0.0f) ||
            (frame_time_sec < impl_->last_ai_gun_time) ||
            ((frame_time_sec == impl_->last_ai_gun_time) && ai_gun_candidates.size() <= 4u) ||
            ((frame_time_sec - impl_->last_ai_gun_time) >= 0.0159f);
        if (gun_cd_ready) {
            std::stable_sort(ai_gun_candidates.begin(), ai_gun_candidates.end(),
                             [](const SpatialCandidate& a, const SpatialCandidate& b) {
                                 return a.priority > b.priority;
                             });
            if (ai_gun_candidates.size() > 6u) ai_gun_candidates.resize(6u);
            dispatch_ai_gun = true;
            impl_->last_ai_gun_time = frame_time_sec;
        }
    }

    // Evaluate occlusion callbacks with ZERO engine mutexes held
    {
        const Vec3 lis_snap = impl_->listener_pos;
        const float time_snap = impl_->current_time_sec;
        const EnvReverbPreset zp_snap = zone_preset;
        lk.unlock();
        for (auto& c : player_spatial_candidates) {
            apply_candidate_occlusion(c, lis_snap, time_snap, zp_snap);
        }
        for (auto& c : local_threat_candidates) {
            apply_candidate_occlusion(c, lis_snap, time_snap, zp_snap);
        }
        if (dispatch_ai_exp) {
            for (auto& c : ai_exp_candidates) {
                apply_candidate_occlusion(c, lis_snap, time_snap, zp_snap);
            }
        }
        if (dispatch_ai_gun) {
            for (auto& c : ai_gun_candidates) {
                apply_candidate_occlusion(c, lis_snap, time_snap, zp_snap);
            }
        }
        lk.lock();
    }

    if (occ_events_inc > 0u) {
        with_telemetry([occ_events_inc](AcousticDebugTelemetry& t) {
            t.occluded_events_total += occ_events_inc;
        });
    }

    for (const auto& c : player_spatial_candidates) {
        dispatch_spatial(c);
    }
    for (const auto& c : local_threat_candidates) {
        dispatch_spatial(c);
    }
    if (dispatch_ai_exp) {
        for (const auto& c : ai_exp_candidates) {
            dispatch_spatial(c);
        }
    }
    if (dispatch_ai_gun) {
        for (const auto& c : ai_gun_candidates) {
            dispatch_spatial(c);
        }
    }

    with_telemetry([occ_queries_this_frame, occ_cache_hits, occ_elapsed_ms](AcousticDebugTelemetry& t) {
        t.occlusion_queries_this_frame = occ_queries_this_frame;
        t.occlusion_cache_hits = occ_cache_hits;
        t.last_occlusion_ms = occ_elapsed_ms;
    });

    impl_->pump_delayed_events();
}

const char* GetHelicopterRotorClipKey(VehicleKind kind, uint8_t team) {
    if (kind == VehicleKind::StealthHeli) {
        return "stealth_heli_rotor";
    }
    if (kind == VehicleKind::BlackHawk) {
        return "blackhawk_rotor";
    }
    if (kind == VehicleKind::Heli) {
        return (team == 2u) ? "hind_rotor" : "apache_rotor";
    }
    return "apache_rotor";
}

void AudioEngine::SetHelicopterLoop(bool active, float throttle_0_to_1, float turbo_0_to_1) {
    std::lock_guard<std::mutex> lk(impl_->state_mtx);
    if (!impl_->initialized && !impl_->is_capture_active()) return;
    const std::string key = impl_->heli_clip_key.empty() ? std::string("stealth_heli_rotor") : impl_->heli_clip_key;
    if (active) {
        const float thr = sanitize_clamp(throttle_0_to_1, 0.0f, 1.0f, 0.0f);
        const float trb = sanitize_clamp(turbo_0_to_1, 0.0f, 1.0f, 0.0f);
        const float target_vol = 0.40f + 0.30f * thr + 0.25f * trb;
        const float pitch = 0.85f + 0.45f * thr + 0.45f * trb;
        impl_->update_spatial_heli_loop(true, key, target_vol, pitch, 0.0f);
    } else {
        impl_->update_spatial_heli_loop(false, key, 0.0f, 1.0f, 0.0f);
    }
}

void AudioEngine::Shutdown() {
    if (!impl_) return;
    std::lock_guard<std::mutex> lk(impl_->state_mtx);

    impl_->tc_out.Stop();
    impl_->tc_demo.reset();
    impl_->tc.reset();
    impl_->tc_log.close();
    impl_->destroy_music_voice();
    impl_->destroy_radio_voice();
    impl_->destroy_roar_voice();
    impl_->destroy_jet_voice();
    impl_->destroy_loop_channel(impl_->heli_engine_ch);
    impl_->destroy_loop_channel(impl_->heli_cockpit_ch);
    impl_->destroy_loop_channel(impl_->jet_turbine_ch);
    impl_->destroy_loop_channel(impl_->jet_cockpit_ch);
    impl_->destroy_loop_channel(impl_->jet_ab_ch);
    impl_->destroy_loop_channel(impl_->ground_ext_ch);
    impl_->destroy_loop_channel(impl_->ground_int_ch);
    impl_->destroy_loop_channel(impl_->ground_3p_ch);
    impl_->destroy_loop_channel(impl_->boat_ch);
    impl_->destroy_loop_channel(impl_->turret_ch);
    impl_->destroy_loop_channel(impl_->env_bed_ch);
    impl_->destroy_loop_channel(impl_->dpv_loaded_ch);
    impl_->destroy_loop_channel(impl_->veh_wheels_ch);
    impl_->destroy_chute_voice();
    impl_->destroy_heartbeat_voice();
    impl_->destroy_veh_alarm_voice();
    impl_->destroy_fire_loop_voice();
    impl_->destroy_heli_voice();
    impl_->veh_caution_cd = 0.0f;
    impl_->heartbeat_death_elapsed = 0.0f;
    impl_->prev_player_alive_hb = true;
    impl_->radio_queue.clear();
    impl_->delayed_queue.clear();
    impl_->pending_tank_reload_timers.clear();
    impl_->pending_casing_timers.clear();
    {
        std::lock_guard<std::mutex> clock(impl_->occlusion_cache_mtx);
        impl_->occlusion_cache.clear();
        impl_->occlusion_cache_cursor = 0u;
    }
    impl_->env_zone = AudioEnvZone::Open;
    impl_->last_frame_env_zone = AudioEnvZone::Open;
    impl_->current_time_sec = 0.0f;
    with_telemetry([](AcousticDebugTelemetry& t) {
        t.active_heli_clip[0] = '\0';
        t.active_heli_tc_clip[0] = '\0';
        t.active_ambient_bed_clip[0] = '\0';
        t.pending_delayed_events = 0u;
    });
    impl_->prev_heli_pos.clear();
    impl_->prev_jet_pos.clear();
    impl_->prev_ground_pos.clear();
    impl_->prev_turret_angles.clear();
    impl_->prev_cp_owners.clear();
    impl_->prev_parachuting = false;
    impl_->prev_in_jet = false;
    impl_->prev_reload_progress = 0.0f;
    impl_->prev_spot_banner_timer = 0.0f;
    impl_->missile_lock_cd = 0.0f;
    impl_->stall_klaxon_cd = 0.0f;
    impl_->airfield_repair_cd = 0.0f;
    impl_->arty_whistle_cd = 0.0f;
    impl_->arty_whistle_seq = 0u;
    impl_->listener_ticks_without_frame = 0u;
    impl_->rwr_lock_cd = 0.0f;
    impl_->rwr_missile_cd = 0.0f;
    impl_->prev_flare_spoof_timer = 0.0f;
    {
        std::lock_guard<std::mutex> cap_lk(impl_->capture_mtx);
        impl_->capture.active = false;
        impl_->capture.oneshots.clear();
        impl_->capture.loops.clear();
        impl_->capture.mix_l.clear();
        impl_->capture.mix_r.clear();
    }

    for (auto& av : impl_->voice_pool) {
        if (av.voice) {
            av.voice->Stop(0);
            av.voice->FlushSourceBuffers();
            av.voice->DestroyVoice();
        }
    }
    impl_->voice_pool.clear();

    if (impl_->reverb_submix) {
        impl_->reverb_submix->DestroyVoice();
        impl_->reverb_submix = nullptr;
    }
    if (impl_->master) {
        impl_->master->DestroyVoice();
        impl_->master = nullptr;
    }
    if (impl_->xaudio) {
        impl_->xaudio->Release();
        impl_->xaudio = nullptr;
    }
    if (impl_->com_initialized) {
        CoUninitialize();
        impl_->com_initialized = false;
    }
    impl_->initialized = false;
}

bool WritePcm16WavFile(const std::string& path, const WavSoundData& wav) {
    if (path.empty() || !wav.valid() || wav.bits_per_sample != 16) return false;
    std::error_code ec;
    const std::filesystem::path p(path);
    if (p.has_parent_path()) {
        std::filesystem::create_directories(p.parent_path(), ec);
    }
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) return false;

    const uint32_t data_bytes = static_cast<uint32_t>(wav.pcm_data.size());
    const uint32_t riff_size = 36u + data_bytes;
    const uint16_t audio_fmt = wav.format_tag;
    const uint16_t ch = wav.channels;
    const uint32_t sr = wav.sample_rate;
    const uint16_t bits = wav.bits_per_sample;
    const uint16_t block_align = static_cast<uint16_t>((ch * bits) / 8u);
    const uint32_t byte_rate = sr * block_align;
    const uint32_t fmt_size = 16u;

    auto write_u16 = [&](uint16_t v) {
        const uint8_t b[2] = { static_cast<uint8_t>(v & 0xFFu), static_cast<uint8_t>((v >> 8) & 0xFFu) };
        ofs.write(reinterpret_cast<const char*>(b), 2);
    };
    auto write_u32 = [&](uint32_t v) {
        const uint8_t b[4] = {
            static_cast<uint8_t>(v & 0xFFu),
            static_cast<uint8_t>((v >> 8) & 0xFFu),
            static_cast<uint8_t>((v >> 16) & 0xFFu),
            static_cast<uint8_t>((v >> 24) & 0xFFu)
        };
        ofs.write(reinterpret_cast<const char*>(b), 4);
    };

    ofs.write("RIFF", 4);
    write_u32(riff_size);
    ofs.write("WAVE", 4);
    ofs.write("fmt ", 4);
    write_u32(fmt_size);
    write_u16(audio_fmt);
    write_u16(ch);
    write_u32(sr);
    write_u32(byte_rate);
    write_u16(block_align);
    write_u16(bits);
    ofs.write("data", 4);
    write_u32(data_bytes);
    if (data_bytes > 0u) {
        ofs.write(reinterpret_cast<const char*>(wav.pcm_data.data()), static_cast<std::streamsize>(data_bytes));
    }
    return ofs.good();
}

bool StartAudioWavCapture(AudioEngine& engine, uint32_t sample_rate) {
    std::lock_guard<std::mutex> lock(engine_registry_mutex());
    auto it = engine_registry().find(&engine);
    if (it == engine_registry().end() || !it->second.impl_opaque || !it->second.start_fn) return false;
    it->second.start_fn(it->second.impl_opaque, sample_rate);
    return true;
}

void AdvanceAudioWavCapture(AudioEngine& engine, float dt_sec) {
    std::lock_guard<std::mutex> lock(engine_registry_mutex());
    auto it = engine_registry().find(&engine);
    if (it == engine_registry().end() || !it->second.impl_opaque || !it->second.advance_fn) return;
    it->second.advance_fn(it->second.impl_opaque, dt_sec);
}

bool FinishAudioWavCaptureToMemory(AudioEngine& engine, WavSoundData& out_wav, WavCaptureStats* out_stats) {
    std::lock_guard<std::mutex> lock(engine_registry_mutex());
    auto it = engine_registry().find(&engine);
    if (it == engine_registry().end() || !it->second.capture || !it->second.capture_mtx) return false;
    std::lock_guard<std::mutex> cap_lk(*it->second.capture_mtx);
    CaptureMixer& cap = *it->second.capture;
    if (!cap.active) return false;

    out_wav = make_pcm16_stereo("wav_capture", cap.sample_rate, cap.mix_l, cap.mix_r);
    const uint64_t frames = static_cast<uint64_t>(std::min(cap.mix_l.size(), cap.mix_r.size()));
    double sum_sq = 0.0;
    double peak = 0.0;
    bool clipped = false;
    uint32_t nan_count = 0u;
    for (size_t i = 0; i < frames; ++i) {
        const double l = static_cast<double>(cap.mix_l[i]);
        const double r = static_cast<double>(cap.mix_r[i]);
        if (!std::isfinite(l) || !std::isfinite(r)) {
            ++nan_count;
            continue;
        }
        sum_sq += 0.5 * (l * l + r * r);
        const double mx = std::max(std::fabs(l), std::fabs(r));
        if (mx > peak) peak = mx;
        if (mx >= 0.995) clipped = true;
    }

    if (out_stats) {
        out_stats->sample_rate = cap.sample_rate;
        out_stats->channels = 2u;
        out_stats->frames = frames;
        out_stats->duration_sec = (cap.sample_rate > 0u) ? (static_cast<double>(frames) / static_cast<double>(cap.sample_rate)) : 0.0;
        out_stats->rms = (frames > 0u) ? std::sqrt(sum_sq / static_cast<double>(frames)) : 0.0;
        out_stats->peak = peak;
        out_stats->clipped = clipped;
        out_stats->active_voice_mix_events = cap.active_voice_mix_events;
        out_stats->nan_count = nan_count;
    }

    cap.active = false;
    cap.oneshots.clear();
    cap.loops.clear();
    cap.mix_l.clear();
    cap.mix_r.clear();
    return out_wav.valid();
}

bool FinishAudioWavCapture(AudioEngine& engine, const std::string& out_wav_path, WavCaptureStats* out_stats) {
    WavSoundData wav;
    if (!FinishAudioWavCaptureToMemory(engine, wav, out_stats)) return false;
    if (out_wav_path.empty()) return true;
    return WritePcm16WavFile(out_wav_path, wav);
}

bool SynthesizeCombatClipForTest(const std::string& name, WavSoundData& out_wav) {
    if (name == "kill_confirm") {
        out_wav = synth_tc_kill_confirm();
        return out_wav.valid();
    }
    if (name == "headshot_kill") {
        out_wav = synth_headshot_kill();
        return out_wav.valid();
    }
    if (name == "player_hit") {
        out_wav = synth_player_hit_impact();
        return out_wav.valid();
    }
    if (name == "bullet_whiz") {
        out_wav = synth_bullet_whiz();
        return out_wav.valid();
    }
    if (name == "heartbeat_loop") {
        out_wav = synth_tc_heartbeat_loop();
        return out_wav.valid();
    }
    if (name == "body_fall_thud") {
        out_wav = synth_body_fall_thud();
        return out_wav.valid();
    }
    if (name == "medic_revive") {
        out_wav = synth_medic_revive();
        return out_wav.valid();
    }
    if (name == "apache_rotor") {
        out_wav = synth_apache_rotor_loop();
        return out_wav.valid();
    }
    if (name == "blackhawk_rotor") {
        out_wav = synth_blackhawk_rotor_loop();
        return out_wav.valid();
    }
    if (name == "hind_rotor") {
        out_wav = synth_hind_rotor_loop();
        return out_wav.valid();
    }
    if (name == "stealth_heli_rotor") {
        out_wav = synth_stealth_heli_rotor_loop();
        return out_wav.valid();
    }
    if (name == "veh_critical_alarm") {
        out_wav = synth_veh_critical_alarm();
        return out_wav.valid();
    }
    if (name == "aircraft_master_caution") {
        out_wav = synth_aircraft_master_caution();
        return out_wav.valid();
    }
    if (name == "fire_crackle") {
        out_wav = synth_fire_crackle_loop();
        return out_wav.valid();
    }
    if (name == "wood_break") {
        out_wav = synth_wood_break();
        return out_wav.valid();
    }
    if (name == "mcom_arm") {
        out_wav = synth_mcom_arm();
        return out_wav.valid();
    }
    if (name == "mcom_alarm") {
        out_wav = synth_mcom_alarm();
        return out_wav.valid();
    }
    if (name == "mcom_defuse") {
        out_wav = synth_mcom_defuse();
        return out_wav.valid();
    }
    if (name == "mcom_destroy") {
        out_wav = synth_mcom_destroy();
        return out_wav.valid();
    }
    return false;
}

bool HasLoadedClip(const AudioEngine& engine, const char* clip_key, bool require_non_procedural) {
    if (!clip_key || !*clip_key) return false;
    std::lock_guard<std::mutex> lock(engine_registry_mutex());
    auto it = engine_registry().find(&engine);
    if (it == engine_registry().end() || !it->second.impl_opaque || !it->second.has_clip_fn) return false;
    return it->second.has_clip_fn(it->second.impl_opaque, clip_key, require_non_procedural);
}

bool WriteAudioCoverageReport(const AudioEngine& engine, const char* out_md_path) {
    if (!out_md_path || !*out_md_path) return false;
    std::lock_guard<std::mutex> lock(engine_registry_mutex());
    auto it = engine_registry().find(&engine);
    if (it == engine_registry().end() || !it->second.impl_opaque || !it->second.write_report_fn) return false;
    return it->second.write_report_fn(it->second.impl_opaque, out_md_path);
}

} // namespace turncoat::audio

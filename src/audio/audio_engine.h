#pragma once

#include "../core/engine_interfaces.h"

namespace turncoat::audio {

using OcclusionQueryFn = AudioEngine::OcclusionQueryFn;

// Pure 3D spatial audio calculation result (used by AudioEngine and unit-tested directly).
struct SpatialParams {
    float gain = 0.0f;              // [0..1] physical distance + wind attenuation
    float pan = 0.0f;               // [-1..+1] stereo left/right pan
    float doppler = 1.0f;           // frequency ratio multiplier [0.65..1.55]
    float distance = 0.0f;          // meters
    bool audible = false;
    float delay_sec = 0.0f;         // Sprint 23: True acoustic travel time d / c_eff (seconds)
    float lpf_cutoff_hz = 20000.0f; // Sprint 23: Atmospheric high-frequency air absorption cutoff (Hz)
    float wind_gain = 1.0f;         // Sprint 23: Downwind vs. upwind propagation factor
};

// Sprint 23: Prevailing turncoat wind velocity (m/s) for each weather preset.
Vec3 GetWeatherWindVelocity(WeatherPreset weather);

// Computes physical distance rolloff, wind advection & acoustic shadowing,
// speed-of-sound arrival delay (343 m/s + wind), atmospheric LPF cutoff,
// stereo panning, and classical Doppler pitch shift.
SpatialParams ComputeSpatialAudio(
    const Vec3& listener_pos,
    const Vec3& listener_fwd,
    const Vec3& listener_right,
    const Vec3& listener_vel,
    const Vec3& source_pos,
    const Vec3& source_vel,
    float max_dist,
    float ref_dist = 16.0f,
    const Vec3& wind_vel = {0.0f, 0.0f, 0.0f});

// Sprint 23+26: Read-only acoustic telemetry for unit testing delayed propagation, 1P routing & stereo bullet whiz.
struct AcousticDebugTelemetry {
    uint32_t pending_delayed_events = 0;
    uint32_t scheduled_delayed_total = 0;
    uint32_t dispatched_delayed_total = 0;
    uint32_t instant_1p_total = 0;
    float last_scheduled_delay_sec = 0.0f;
    float last_scheduled_gain = 0.0f;
    float last_scheduled_lpf_hz = 20000.0f;
    // Sprint 26: Close-head bullet whiz telemetry
    uint32_t whiz_total = 0;
    float last_whiz_pan = 0.0f;
    float last_whiz_delay_sec = 0.0f;
    // Sprint 27: TC cardiac heartbeat loop telemetry
    bool heartbeat_active = false;
    float heartbeat_volume = 0.0f;
    float heartbeat_pitch = 0.88f;
    // Sprint 29: Active per-chopper rotor clip & Medic revive telemetry
    char active_heli_clip[32] = {};
    uint32_t medic_revive_total = 0;
    // Sprint 30: Vehicle Critical Damage Alarm & Fire Crackle telemetry
    char active_veh_alarm_clip[32] = {};
    uint8_t active_veh_alarm_tier = 0; // 0 = off, 1 = damaged caution pulse, 2 = critical alarm loop
    float veh_alarm_volume = 0.0f;
    uint32_t veh_caution_pulse_total = 0;
    bool fire_crackle_active = false;
    float fire_crackle_volume = 0.0f;
    float fire_crackle_pan = 0.0f;
    // Sprint 49: XAudio2 Voice Pool Priority Stealing & Starvation Guard Telemetry
    uint32_t active_voices = 0;
    uint32_t peak_active_voices = 0;
    uint32_t voices_stolen_total = 0;
    uint32_t voices_dropped_total = 0;
    uint32_t player_1p_dropped_total = 0;
    // Sprint 64: TC v5 Gadget, Suppressed & Layered Explosion Routing Telemetry
    char last_explosion_clip[32] = {};
    uint32_t gadget_events_total = 0;
    // M4 (F16): TC Vehicle, Weapon Reload/Distant, Ambient & VO Soundscape Telemetry
    char active_heli_tc_clip[32] = {};
    char active_heli_engine_clip[32] = {};
    char active_heli_cockpit_clip[32] = {};
    char active_ground_clip[32] = {};
    char active_ground_int_clip[32] = {};
    char active_ground_3p_clip[32] = {};
    char active_boat_clip[32] = {};
    char active_turret_clip[32] = {};
    char active_jet_clip[32] = {};
    char active_jet_cockpit_clip[32] = {};
    char active_jet_afterburner_clip[32] = {};
    bool jet_afterburner_active = false;
    uint32_t jet_startup_total = 0;
    bool turret_traverse_active = false;
    float active_turret_omega = 0.0f;
    float active_ground_lpf_hz = 20000.0f;
    float active_jet_lpf_hz = 20000.0f;
    float active_heli_lpf_hz = 20000.0f;
    char last_reload_clip[32] = {};
    char last_distant_wep_clip[32] = {};
    uint32_t distant_weapon_layers_total = 0;
    uint32_t ambient_explosions_total = 0;
    char last_amb_exp_clip[32] = {};
    char last_radio_clip[32] = {};
    uint32_t radio_team_filtered_total = 0;
    uint32_t vo_dispatched_total = 0;
    // R1.5: Environmental Reverb Submix, Budgeted Geometry Occlusion & 380-Clip Telemetry
    uint32_t occluded_events_total = 0;
    uint32_t occlusion_queries_this_frame = 0;
    uint32_t occlusion_cache_hits = 0;
    uint8_t active_env_zone = 0;
    float active_reverb_wet_mix = 0.0f;
    double last_occlusion_ms = 0.0;
    char active_ambient_bed_clip[32] = {};
    uint32_t shell_casings_total = 0;
    uint32_t wep_tails_total = 0;
    // Wave A R4: 1:1 Weapon Fire, Equip & Gadget Routing Telemetry
    char last_weapon_fire_clip[48] = {};
    char last_weapon_equip_clip[48] = {};
    char last_gadget_clip[48] = {};
    uint32_t exact_1to1_routed_total = 0;
    char last_player_clip[48] = {};      // The very recording last played for the player, tails aside
};

AcousticDebugTelemetry GetAcousticDebugTelemetry();
void ResetAcousticDebugTelemetry();

// Sprint 29: Strict per-chopper rotor clip routing — StealthHeli's howling rotor
// ("stealth_heli_rotor") is ONLY returned for VehicleKind::StealthHeli; all other choppers
// map to their authentic TC2/AIX2 clips ("apache_rotor", "blackhawk_rotor", "hind_rotor").
const char* GetHelicopterRotorClipKey(VehicleKind kind, uint8_t team);

// M4 (F16.1): TC Ground/Naval/Air vehicle audio clip mapping
struct VehicleAudioKeys {
    const char* engine = "";
    const char* interior = "";
    const char* rotor = "";
    const char* cockpit = "";
};

const char* GetGroundVehicleEngineClipKey(VehicleKind kind, uint8_t team, const std::string& veh_name);
VehicleAudioKeys GetVehicleAudioKeys(VehicleKind kind, int32_t team, const std::string& veh_name);

// M4 (F16.2): Per-kit / per-team / per-slot TC weapon reload clip mapping (legacy 4-arg preserved)
const char* GetPlayerReloadClipKey(KitId kit, uint8_t team, uint8_t active_slot, const std::string& raw_name);

// Wave A R4: Full 1:1 TC weapon/gadget/tactical-vs-empty/bolt reload, fire, equip & gadget routing helpers
const char* GetPlayerReloadClipKey(
    PrimaryWeaponId pwid,
    KitId kit,
    uint8_t team,
    uint8_t active_slot,
    KitGadgetId gadget,
    bool is_empty,
    bool is_bolt = false);

const char* GetWeaponFireClipKey(
    PrimaryWeaponId pwid,
    KitId kit,
    uint8_t team,
    bool silenced,
    bool distant_3p,
    bool heavy_barrel = false);

const char* GetWeaponEquipClipKey(
    KitEquipSlot slot,
    PrimaryWeaponId pwid,
    KitId kit,
    uint8_t team,
    KitGadgetId gadget);

// stage: 0 = deploy/equip, 1 = activate/fire/throw, 2 = detonate/impact/loop
const char* GetGadgetClipKey(KitGadgetId gadget, uint8_t team, uint8_t stage);

// Wave A R4: Inspect actually loaded clips in AudioEngine & write 1:1 TC audio coverage audit report
bool HasLoadedClip(const AudioEngine& engine, const char* clip_key, bool require_non_procedural = true);
bool WriteAudioCoverageReport(const AudioEngine& engine, const char* out_md_path = "artifacts_e2e_wave_a/audio_coverage_report.md");

// M4 (F16.3): Team-filtered US/RU Radio & VO clip mapping
const char* ResolveTeamVoClipKey(const std::string& raw_key, uint8_t player_team, bool* out_rejected = nullptr);

// M4 (F16.4): Headless-safe Software PCM16 Stereo WAV Capture & Verification API
struct WavCaptureStats {
    uint32_t sample_rate = 44100;
    uint32_t channels = 2;
    uint64_t frames = 0;
    double duration_sec = 0.0;
    double rms = 0.0;
    double peak = 0.0;
    bool clipped = false;
    uint32_t active_voice_mix_events = 0;
    uint32_t nan_count = 0;
};

bool StartAudioWavCapture(AudioEngine& engine, uint32_t sample_rate = 44100);
void AdvanceAudioWavCapture(AudioEngine& engine, float dt_sec);
bool FinishAudioWavCapture(AudioEngine& engine, const std::string& out_wav_path, WavCaptureStats* out_stats = nullptr);
bool FinishAudioWavCaptureToMemory(AudioEngine& engine, WavSoundData& out_wav, WavCaptureStats* out_stats = nullptr);
bool WritePcm16WavFile(const std::string& path, const WavSoundData& wav);

// Sprint 26+27+29+30: Synthesizes a procedural combat/rotor/damage-alarm clip ("kill_confirm",
// "headshot_kill", "player_hit", "bullet_whiz", "heartbeat_loop", "body_fall_thud", "medic_revive",
// "apache_rotor", "blackhawk_rotor", "hind_rotor", "stealth_heli_rotor", "veh_critical_alarm",
// "aircraft_master_caution", "fire_crackle") for verification.
bool SynthesizeCombatClipForTest(const std::string& name, WavSoundData& out_wav);

} // namespace turncoat::audio

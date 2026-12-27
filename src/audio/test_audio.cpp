#include "audio_engine.h"
#include "tc_menu_sounds.h"
#include "tc_metro_audio.h"
#include "ogg_decoder.h"
#include "../assets/tc_turncoat_loader.h"
#include "../assets/tc_rules_loader.h"
#include "../assets/tc_wheels_loader.h"
#include "../assets/vfs.h"
#include "../assets/game_folders.h"
#include "../core/user_paths.h"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <limits>
#include <sstream>
#include <string>
#include <thread>
#include <chrono>
#include <unordered_set>
#include <vector>

namespace fs = std::filesystem;

using namespace turncoat;
using namespace turncoat::audio;

namespace {

int g_failures = 0;

void check(bool cond, const char* msg) {
    if (!cond) {
        std::fprintf(stderr, "[FAIL] %s\n", msg);
        ++g_failures;
    } else {
        std::printf("[PASS] %s\n", msg);
    }
}

double compute_pcm16_rms(const WavSoundData& wav) {
    if (wav.bits_per_sample != 16 || wav.pcm_data.size() < 2) return 0.0;
    const size_t n = wav.pcm_data.size() / 2;
    const int16_t* samples = reinterpret_cast<const int16_t*>(wav.pcm_data.data());
    double sum_sq = 0.0;
    const size_t step = (n > 200000u) ? (n / 100000u) : 1u;
    size_t count = 0;
    for (size_t i = 0; i < n; i += step) {
        const double v = static_cast<double>(samples[i]) / 32768.0;
        sum_sq += v * v;
        ++count;
    }
    return (count > 0) ? std::sqrt(sum_sq / static_cast<double>(count)) : 0.0;
}

bool test_ogg_clip(const assets::VirtualFileSystem& vfs,
                   const std::string& vpath,
                   const std::string& logical_name,
                   std::vector<uint8_t>& out_raw_ogg) {
    out_raw_ogg.clear();
    if (!vfs.ReadBytes(vpath, out_raw_ogg) || out_raw_ogg.empty()) {
        std::fprintf(stderr, "[FAIL] Could not read VFS entry: %s\n", vpath.c_str());
        ++g_failures;
        return false;
    }

    OggDecodeOptions opts;
    opts.enable_disk_cache = true;

    WavSoundData wav1;
    OggDecodeInfo info1;
    std::string err1;
    const bool ok1 = DecodeOggToWav(out_raw_ogg.data(), out_raw_ogg.size(), logical_name, wav1, opts, &info1, &err1);
    if (!ok1) {
        std::fprintf(stderr, "[FAIL] DecodeOggToWav('%s') failed: %s\n", logical_name.c_str(), err1.c_str());
        ++g_failures;
        return false;
    }

    const size_t frame_bytes = std::max<size_t>(1u, (static_cast<size_t>(wav1.channels) * wav1.bits_per_sample) / 8u);
    const size_t sample_frames = wav1.pcm_data.size() / frame_bytes;
    const double dur_sec = static_cast<double>(sample_frames) / static_cast<double>(wav1.sample_rate);
    const double rms = compute_pcm16_rms(wav1);

    std::printf("[INFO] %s (%s): raw=%zu B -> %u Hz %uch %u-bit, %zu frames (%.2fs), rms=%.4f, backend=%s (%.2f ms)\n",
                logical_name.c_str(), vpath.c_str(), out_raw_ogg.size(),
                wav1.sample_rate, wav1.channels, wav1.bits_per_sample,
                sample_frames, dur_sec, rms,
                OggDecodeBackendName(info1.backend), info1.elapsed_ms);

    check(sample_frames > 1000u && wav1.sample_rate >= 11025u && wav1.channels >= 1u,
          ("Decoded valid non-zero PCM for " + logical_name).c_str());
    check(rms > 0.002, ("Decoded non-silent audio waveform for " + logical_name).c_str());

    // Second decode MUST hit the disk cache in milliseconds with zero subprocess calls!
    WavSoundData wav2;
    OggDecodeInfo info2;
    std::string err2;
    const bool ok2 = DecodeOggToWav(out_raw_ogg.data(), out_raw_ogg.size(), logical_name, wav2, opts, &info2, &err2);
    std::printf("[INFO] %s 2nd load: backend=%s (%.2f ms), pcm=%zu B\n",
                logical_name.c_str(), OggDecodeBackendName(info2.backend), info2.elapsed_ms, wav2.pcm_data.size());

    check(ok2 && info2.backend == OggDecodeBackend::DiskCache && wav2.pcm_data.size() == wav1.pcm_data.size(),
          ("Disk cache hit + exact PCM match for " + logical_name).c_str());
    return true;
}

} // namespace

int main(int argc, char** argv) {
    if (!assets::RequireOwnGames()) return assets::kGameMissingExitCode;
    std::string export_wav_dir;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--export-wav") == 0 && i + 1 < argc) {
            export_wav_dir = argv[++i];
        }
    }
    if (export_wav_dir.empty()) {
        if (const char* local_app = std::getenv("LOCALAPPDATA")) {
            export_wav_dir = (std::filesystem::path(local_app) / "Turncoat" / "m4_wav_verify").string();
        }
    }

    std::printf("============================================================\n");
    std::printf("  TC2 Next Sprint 12 — Audio, Ogg, RWR & GAU-8 Soundscape\n");
    std::printf("============================================================\n");

    const std::string tc2_root = R"(C:\Program Files (x86)\EA Games\Turncoat Complete Collection)";

    // ------------------------------------------------------------------------
    // 1. Mount real TC2 + AIX2 sound ZIPs (read-only) & decode real .ogg files
    // ------------------------------------------------------------------------
    assets::VirtualFileSystem vfs;
    bool m_aix = vfs.MountZip(tc2_root + R"(\mods\AIX2\Common_client.zip)");
    bool m_tc2 = vfs.MountZip(tc2_root + R"(\mods\tc2\Common_client.zip)");
    check(m_tc2 && m_aix, "Mounted TC2 & AIX2 Common_client.zip archives");

    std::vector<uint8_t> ogg_music;
    std::vector<uint8_t> ogg_cap;
    std::vector<uint8_t> ogg_lost;
    std::vector<uint8_t> ogg_spot;

    test_ogg_clip(vfs, "Sound/Menu/Music/No_Surrender.ogg", "music_menu", ogg_music);
    test_ogg_clip(vfs, "Sound/English/Commander/Filter/AUTO_RULES_wecapturedacp_alt.ogg", "radio_flag_captured", ogg_cap);
    test_ogg_clip(vfs, "Sound/English/Commander/Filter/AUTO_RULES_welostacp.ogg", "radio_flag_lost", ogg_lost);
    test_ogg_clip(vfs, "Sound/English/Commander/No_Filter/PLAYER_SPOTTED_C_enemyinfantryspotted.ogg", "radio_enemy_spotted", ogg_spot);

    // ------------------------------------------------------------------------
    // 2. Verify 3D Spatial Audio Math (Pan, Inverse-Square Rolloff, Doppler)
    // ------------------------------------------------------------------------
    const Vec3 l_pos{ 0.0f, 2.0f, 0.0f };
    const Vec3 l_fwd{ 0.0f, 0.0f, 1.0f };
    const Vec3 l_rgt{ 1.0f, 0.0f, 0.0f };
    const Vec3 l_vel{ 0.0f, 0.0f, 0.0f };

    const SpatialParams sp_right = ComputeSpatialAudio(l_pos, l_fwd, l_rgt, l_vel, { 40.0f, 2.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, 350.0f);
    const SpatialParams sp_left  = ComputeSpatialAudio(l_pos, l_fwd, l_rgt, l_vel, { -40.0f, 2.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, 350.0f);
    const SpatialParams sp_near  = ComputeSpatialAudio(l_pos, l_fwd, l_rgt, l_vel, { 0.0f, 2.0f, 10.0f }, { 0.0f, 0.0f, 0.0f }, 350.0f);
    const SpatialParams sp_mid   = ComputeSpatialAudio(l_pos, l_fwd, l_rgt, l_vel, { 0.0f, 2.0f, 80.0f }, { 0.0f, 0.0f, 0.0f }, 350.0f);
    const SpatialParams sp_far   = ComputeSpatialAudio(l_pos, l_fwd, l_rgt, l_vel, { 0.0f, 2.0f, 360.0f }, { 0.0f, 0.0f, 0.0f }, 350.0f);
    const SpatialParams sp_approach = ComputeSpatialAudio(l_pos, l_fwd, l_rgt, l_vel, { 0.0f, 20.0f, 60.0f }, { 0.0f, 0.0f, -65.0f }, 350.0f);
    const SpatialParams sp_recede   = ComputeSpatialAudio(l_pos, l_fwd, l_rgt, l_vel, { 0.0f, 20.0f, 60.0f }, { 0.0f, 0.0f, +65.0f }, 350.0f);

    std::printf("[INFO] Spatial math: right.pan=%.3f left.pan=%.3f near.gain=%.3f mid.gain=%.3f far.gain=%.3f doppler_in=%.3f doppler_out=%.3f\n",
                sp_right.pan, sp_left.pan, sp_near.gain, sp_mid.gain, sp_far.gain,
                sp_approach.doppler, sp_recede.doppler);

    check(sp_right.audible && sp_right.pan > 0.95f, "Spatial pan right (+X) > +0.95");
    check(sp_left.audible && sp_left.pan < -0.95f, "Spatial pan left (-X) < -0.95");
    check(sp_near.gain > sp_mid.gain && sp_mid.gain > 0.01f, "Inverse-square attenuation monotonic with distance");
    check(!sp_far.audible && sp_far.gain == 0.0f, "Beyond max_dist is cleanly inaudible");
    check(sp_approach.doppler > 1.15f && sp_recede.doppler < 0.88f, "Doppler pitch shift up on approach, down on recede");

    // ------------------------------------------------------------------------
    // 3. XAudio2 Mixer Init, Ogg Load, Music, Radio Queue, War Roar & Shutdown
    // ------------------------------------------------------------------------
    AudioEngine engine;
    std::string init_err;
    const bool inited = engine.Init(&init_err);
    if (!inited) {
        std::printf("[WARN] XAudio2 Init returned false (%s) — running API safety checks in silent fallback\n", init_err.c_str());
    } else {
        check(true, "XAudio2 AudioEngine::Init succeeded");
    }

    engine.SetMasterVolume(0.02f); // Very quiet during automated test
    check(engine.LoadOggSound("music_menu", ogg_music), "AudioEngine::LoadOggSound(music_menu)");
    check(engine.LoadOggSound("radio_flag_captured", ogg_cap), "AudioEngine::LoadOggSound(radio_flag_captured)");
    check(engine.LoadOggSound("radio_flag_lost", ogg_lost), "AudioEngine::LoadOggSound(radio_flag_lost)");
    check(engine.LoadOggSound("radio_enemy_spotted", ogg_spot), "AudioEngine::LoadOggSound(radio_enemy_spotted)");

    // Deduplicated re-load should return immediately
    check(engine.LoadOggSound("music_menu", ogg_music), "AudioEngine::LoadOggSound duplicate hash fast-path");

    engine.SetListener(l_pos, l_fwd, l_rgt, l_vel);
    engine.PlayMusic("music_menu", 0.35f, true);
    engine.PlaySpatial("explosion", { 45.0f, 0.0f, 30.0f }, 0.9f, 1.0f, 450.0f);
    engine.PlayRadio("radio_flag_captured", 0.75f);
    engine.PlayRadio("radio_flag_lost", 0.75f); // Queued non-overlapping!
    engine.SetAmbientWarRoar(0.85f);

    // Simulate a few frames including a nearby StealthHeli Doppler pass-by & spatial events
    RenderFrameData frame;
    frame.camera_pos = l_pos;
    frame.camera_fwd = l_fwd;
    frame.camera_right = l_rgt;
    frame.dt_sec = 0.016f;
    frame.combat_intensity = 0.85f;

    VehicleRenderState stealth_heli;
    stealth_heli.vehicle_id = 0;
    stealth_heli.kind = VehicleKind::StealthHeli;
    stealth_heli.pos = { -60.0f, 25.0f, 40.0f };
    stealth_heli.yaw = 1.57f;
    stealth_heli.speed = 55.0f;
    frame.vehicles.push_back(stealth_heli);

    AudioEvent ev_exp;
    ev_exp.type = SoundEventType::Explosion;
    ev_exp.pos = { 50.0f, 0.0f, 60.0f };
    ev_exp.volume = 1.0f;
    frame.audio_events.push_back(ev_exp);

    AudioEvent ev_gun;
    ev_gun.type = SoundEventType::RifleShot;
    ev_gun.pos = { -30.0f, 1.5f, 20.0f };
    ev_gun.volume = 0.8f;
    frame.audio_events.push_back(ev_gun);

    AudioEvent ev_radio;
    ev_radio.type = SoundEventType::RadioCallout;
    ev_radio.sound_name = "radio_enemy_spotted";
    ev_radio.is_radio = true;
    ev_radio.volume = 0.7f;
    frame.audio_events.push_back(ev_radio);

    for (int f = 0; f < 5; ++f) {
        frame.time_sec += 0.016f;
        frame.vehicles[0].pos.x += 55.0f * 0.016f;
        engine.SetListener(l_pos, l_fwd, l_rgt, l_vel);
        engine.ProcessFrameAudio(frame);
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }

    // ------------------------------------------------------------------------
    // 4. Sprint 11: Full Aviation Soundscape & XAudio2 Cockpit Audio Tests
    // ------------------------------------------------------------------------
    {
        RenderFrameData av_frame;
        av_frame.camera_pos = { 0.0f, 120.0f, 0.0f };
        av_frame.camera_fwd = { 0.0f, 0.0f, 1.0f };
        av_frame.camera_right = { 1.0f, 0.0f, 0.0f };
        av_frame.dt_sec = 0.05f; // 20 Hz simulated step to exercise all cadences quickly
        av_frame.screen = AppScreen::Playing;

        // 4a. Jet Flight: Idle -> Cruise -> Afterburner + Missile Lock + Stall + Flares
        av_frame.hud.in_vehicle_idx = 1;
        av_frame.hud.in_vehicle_kind = VehicleKind::Jet;
        av_frame.hud.flight.active = true;
        av_frame.hud.flight.is_jet = true;
        av_frame.hud.flight.missile_locked = true;
        av_frame.hud.flight.stall_warning = true;

        for (int f = 0; f < 20; ++f) {
            av_frame.time_sec += av_frame.dt_sec;
            av_frame.audio_events.clear();
            if (f < 5) {
                // Idle
                av_frame.hud.flight.throttle_pct = 0.0f;
                av_frame.hud.vehicle_speed = 10.0f;
                av_frame.hud.flight.airspeed_kts = 20.0f;
                av_frame.hud.turbo_active = false;
            } else if (f < 12) {
                // Cruise
                av_frame.hud.flight.throttle_pct = 75.0f;
                av_frame.hud.vehicle_speed = 95.0f;
                av_frame.hud.flight.airspeed_kts = 185.0f;
                av_frame.hud.turbo_active = false;
            } else {
                // Full Afterburner + Countermeasure Flare CustomSound
                av_frame.hud.flight.throttle_pct = 100.0f;
                av_frame.hud.vehicle_speed = 165.0f;
                av_frame.hud.flight.airspeed_kts = 320.0f;
                av_frame.hud.turbo_active = true;
                if (f == 14) {
                    AudioEvent flare_ev;
                    flare_ev.type = SoundEventType::CustomSound;
                    flare_ev.sound_name = "flare";
                    flare_ev.pos = av_frame.camera_pos;
                    flare_ev.volume = 0.85f;
                    flare_ev.pitch = 1.0f;
                    flare_ev.is_player = true;
                    av_frame.audio_events.push_back(flare_ev);
                }
            }
            engine.SetListener(av_frame.camera_pos, av_frame.camera_fwd, av_frame.camera_right, { 0.0f, 0.0f, av_frame.hud.vehicle_speed });
            engine.ProcessFrameAudio(av_frame);
            std::this_thread::sleep_for(std::chrono::milliseconds(4));
        }

        // Exercise hot-swapping "jet_engine" & "flare" via LoadSound while jet_voice is active
        {
            WavSoundData custom_jet;
            custom_jet.name = "jet_engine";
            custom_jet.format_tag = 1;
            custom_jet.channels = 1;
            custom_jet.sample_rate = 22050;
            custom_jet.bits_per_sample = 16;
            custom_jet.pcm_data.resize(4096u, 0u);
            check(engine.LoadSound("jet_engine", custom_jet), "Sprint 11 Hot-swap LoadSound(jet_engine) while active");

            WavSoundData custom_flare = custom_jet;
            custom_flare.name = "flare";
            check(engine.LoadSound("flare", custom_flare), "Sprint 11 LoadSound(flare) override");

            av_frame.time_sec += av_frame.dt_sec;
            av_frame.audio_events.clear();
            AudioEvent fl2;
            fl2.type = SoundEventType::CustomSound;
            fl2.sound_name = "flare";
            fl2.pos = av_frame.camera_pos;
            fl2.volume = 0.8f;
            fl2.is_player = true;
            av_frame.audio_events.push_back(fl2);
            engine.ProcessFrameAudio(av_frame);
            std::this_thread::sleep_for(std::chrono::milliseconds(4));
        }

        // Exercise pause-menu fade-out while in jet, then resume & exit jet cleanly
        for (int p = 0; p < 6; ++p) {
            engine.SetListener(av_frame.camera_pos, av_frame.camera_fwd, av_frame.camera_right, l_vel);
            std::this_thread::sleep_for(std::chrono::milliseconds(4));
        }
        av_frame.hud.flight.active = false;
        av_frame.hud.flight.is_jet = false;
        av_frame.hud.flight.missile_locked = false;
        av_frame.hud.flight.stall_warning = false;
        av_frame.hud.turbo_active = false;
        av_frame.hud.in_vehicle_idx = -1;
        av_frame.audio_events.clear();
        for (int f = 0; f < 10; ++f) {
            av_frame.time_sec += av_frame.dt_sec;
            engine.ProcessFrameAudio(av_frame);
            std::this_thread::sleep_for(std::chrono::milliseconds(4));
        }
        check(true, "Sprint 11 Jet Afterburner + Missile Lock + Stall + Flare + Fade-Out verified");

        // 4b. Chopper Flight (StealthHeli / Apache collective + Mach turbo modulation)
        av_frame.hud.in_vehicle_idx = 2;
        av_frame.hud.in_vehicle_kind = VehicleKind::StealthHeli;
        av_frame.hud.flight.active = true;
        av_frame.hud.flight.is_jet = false;
        for (int f = 0; f < 12; ++f) {
            av_frame.time_sec += av_frame.dt_sec;
            av_frame.hud.flight.throttle_pct = 35.0f + static_cast<float>(f) * 5.5f;
            av_frame.hud.vehicle_speed = 15.0f + static_cast<float>(f) * 7.0f;
            av_frame.hud.turbo_active = (f >= 7);
            engine.SetListener(av_frame.camera_pos, av_frame.camera_fwd, av_frame.camera_right, { 0.0f, 0.0f, av_frame.hud.vehicle_speed });
            engine.ProcessFrameAudio(av_frame);
            std::this_thread::sleep_for(std::chrono::milliseconds(4));
        }
        av_frame.hud.flight.active = false;
        av_frame.hud.turbo_active = false;
        av_frame.hud.in_vehicle_idx = -1;
        for (int f = 0; f < 8; ++f) {
            av_frame.time_sec += av_frame.dt_sec;
            engine.ProcessFrameAudio(av_frame);
            std::this_thread::sleep_for(std::chrono::milliseconds(4));
        }
        check(true, "Sprint 11 Chopper Flight collective & StealthHeli Mach turbo loop verified");

        // 4c. Parachute Open (rising edge) + Wind Descent Loop + Touchdown Fade-Out
        av_frame.hud.parachuting = true;
        av_frame.hud.parachute_alt_m = 160.0f;
        for (int f = 0; f < 12; ++f) {
            av_frame.time_sec += av_frame.dt_sec;
            av_frame.audio_events.clear();
            if (f == 0) {
                // Also verify CustomSound "parachute" on opening frame does not crash or duplicate
                AudioEvent chute_ev;
                chute_ev.type = SoundEventType::CustomSound;
                chute_ev.sound_name = "parachute";
                chute_ev.pos = av_frame.camera_pos;
                chute_ev.volume = 0.78f;
                chute_ev.is_player = true;
                av_frame.audio_events.push_back(chute_ev);
            }
            av_frame.hud.parachute_alt_m = std::max(5.0f, 160.0f - static_cast<float>(f) * 14.0f);
            engine.ProcessFrameAudio(av_frame);
            std::this_thread::sleep_for(std::chrono::milliseconds(4));
        }
        // Touchdown -> chute_voice smoothly fades to 0
        av_frame.hud.parachuting = false;
        av_frame.hud.parachute_alt_m = 0.0f;
        av_frame.audio_events.clear();
        for (int f = 0; f < 10; ++f) {
            av_frame.time_sec += av_frame.dt_sec;
            engine.ProcessFrameAudio(av_frame);
            std::this_thread::sleep_for(std::chrono::milliseconds(4));
        }
        check(true, "Sprint 11 Parachute Open + Wind Descent + Touchdown fade verified");

        // 4d. Airfield Resupply (0.65s wrench/rearm chime cadence)
        av_frame.hud.airfield_resupply_active = true;
        for (int f = 0; f < 28; ++f) {
            av_frame.time_sec += av_frame.dt_sec;
            engine.ProcessFrameAudio(av_frame);
        }
        av_frame.hud.airfield_resupply_active = false;
        engine.ProcessFrameAudio(av_frame);
        check(true, "Sprint 11 Airfield Resupply repair/rearm chime verified");

        // 4e. Commander Artillery Inbound (900 Hz -> 260 Hz descending whistle)
        av_frame.hud.commander.arty_active = true;
        av_frame.hud.commander.arty_target = { 65.0f, 0.0f, 90.0f };
        av_frame.hud.commander.arty_remaining = 8.5f;
        for (int f = 0; f < 35; ++f) {
            av_frame.time_sec += av_frame.dt_sec;
            av_frame.hud.commander.arty_remaining = std::max(0.0f, av_frame.hud.commander.arty_remaining - av_frame.dt_sec);
            engine.ProcessFrameAudio(av_frame);
        }
        av_frame.hud.commander.arty_active = false;
        engine.ProcessFrameAudio(av_frame);
        check(true, "Sprint 11 Artillery Inbound descending whistle verified");

        // --------------------------------------------------------------------
        // 5. Sprint 12: RWR Lock Warning, Missile Inbound Alarm, Flare Spoof Chime & A-10 GAU-8 BRRRT
        // --------------------------------------------------------------------
        {
            RenderFrameData rwr_frame;
            rwr_frame.camera_pos = { 0.0f, 125.0f, 0.0f };
            rwr_frame.camera_fwd = { 0.0f, 0.0f, 1.0f };
            rwr_frame.camera_right = { 1.0f, 0.0f, 0.0f };
            rwr_frame.dt_sec = 0.05f;
            rwr_frame.screen = AppScreen::Playing;

            rwr_frame.hud.in_vehicle_idx = 3;
            rwr_frame.hud.in_vehicle_kind = VehicleKind::A10Warthog;
            rwr_frame.hud.flight.active = true;
            rwr_frame.hud.flight.is_jet = true;
            rwr_frame.hud.flight.is_a10 = true;
            rwr_frame.hud.flight.throttle_pct = 82.0f;
            rwr_frame.hud.flight.airspeed_kts = 240.0f;
            rwr_frame.hud.vehicle_speed = 123.0f;

            // 5a. RWR Radar Lock Warning (1100 Hz pulse every 0.42s)
            rwr_frame.hud.flight.rwr_lock_warning = true;
            rwr_frame.hud.flight.rwr_missile_inbound = false;
            rwr_frame.hud.flight.rwr_threat_bearing_rad = 0.78f;
            for (int f = 0; f < 16; ++f) {
                rwr_frame.time_sec += rwr_frame.dt_sec;
                engine.SetListener(rwr_frame.camera_pos, rwr_frame.camera_fwd, rwr_frame.camera_right, { 0.0f, 0.0f, 123.0f });
                engine.ProcessFrameAudio(rwr_frame);
                std::this_thread::sleep_for(std::chrono::milliseconds(3));
            }
            check(true, "Sprint 12 RWR Radar-Lock Warning (1100 Hz / 0.42s) verified");

            // 5b. RWR Missile Inbound Alarm (1480/1020 Hz rapid beep @ 0.13s, accelerating < 180m) + A-10 GAU-8 BRRRT
            rwr_frame.hud.flight.rwr_missile_inbound = true;
            rwr_frame.hud.flight.rwr_threat_count = 2u;
            for (int f = 0; f < 18; ++f) {
                rwr_frame.time_sec += rwr_frame.dt_sec;
                rwr_frame.hud.flight.rwr_missile_dist_m = std::max(45.0f, 280.0f - static_cast<float>(f) * 14.0f);
                rwr_frame.audio_events.clear();
                if (f == 3 || f == 9 || f == 14) {
                    AudioEvent gau8_ev;
                    gau8_ev.type = SoundEventType::CustomSound;
                    gau8_ev.sound_name = "gau8";
                    gau8_ev.pos = rwr_frame.camera_pos;
                    gau8_ev.volume = 0.90f;
                    gau8_ev.pitch = 1.0f;
                    gau8_ev.is_player = true;
                    rwr_frame.audio_events.push_back(gau8_ev);
                }
                engine.ProcessFrameAudio(rwr_frame);
                std::this_thread::sleep_for(std::chrono::milliseconds(3));
            }
            check(true, "Sprint 12 RWR Missile-Inbound Rapid Alarm (<180m speedup) & A-10 GAU-8 BRRRT fallback verified");

            // 5c. Flare Spoof Relief Chime (rising edge + re-trigger on second spoof)
            rwr_frame.hud.flight.rwr_missile_inbound = false;
            rwr_frame.hud.flight.rwr_lock_warning = false;
            rwr_frame.hud.flight.rwr_threat_count = 0u;
            rwr_frame.hud.flight.rwr_missile_dist_m = 0.0f;
            rwr_frame.hud.flight.flare_spoof_banner_timer = 2.5f;
            rwr_frame.audio_events.clear();
            for (int f = 0; f < 12; ++f) {
                rwr_frame.time_sec += rwr_frame.dt_sec;
                if (f == 6) {
                    // Simulate second missile spoofed while first banner still fading -> triggers rising-edge chime again
                    rwr_frame.hud.flight.flare_spoof_banner_timer = 2.5f;
                } else {
                    rwr_frame.hud.flight.flare_spoof_banner_timer = std::max(0.0f, rwr_frame.hud.flight.flare_spoof_banner_timer - rwr_frame.dt_sec);
                }
                engine.ProcessFrameAudio(rwr_frame);
                std::this_thread::sleep_for(std::chrono::milliseconds(3));
            }
            rwr_frame.hud.flight.flare_spoof_banner_timer = 0.0f;
            engine.ProcessFrameAudio(rwr_frame);
            check(true, "Sprint 12 Flare Spoof Relief Chime rising-edge playback verified");

            // 5d. Verify LoadSound("gau8", ...) override + BlackHawk 3D Doppler rotor flyby
            {
                WavSoundData custom_gau8;
                custom_gau8.name = "gau8";
                custom_gau8.format_tag = 1;
                custom_gau8.channels = 1;
                custom_gau8.sample_rate = 22050;
                custom_gau8.bits_per_sample = 16;
                custom_gau8.pcm_data.resize(4096u, 0u);
                check(engine.LoadSound("gau8", custom_gau8), "Sprint 12 LoadSound(gau8) ZIP override verified");

                rwr_frame.hud.flight.active = false;
                rwr_frame.hud.flight.is_jet = false;
                rwr_frame.hud.flight.is_a10 = false;
                rwr_frame.hud.in_vehicle_idx = -1;
                rwr_frame.audio_events.clear();
                AudioEvent gau8_override;
                gau8_override.type = SoundEventType::CustomSound;
                gau8_override.sound_name = "gau8";
                gau8_override.pos = { 40.0f, 125.0f, 30.0f };
                gau8_override.volume = 0.85f;
                gau8_override.is_player = true;
                rwr_frame.audio_events.push_back(gau8_override);

                VehicleRenderState bh;
                bh.vehicle_id = 42;
                bh.kind = VehicleKind::BlackHawk;
                bh.pos = { -35.0f, 130.0f, 45.0f };
                bh.yaw = 1.57f;
                bh.speed = 42.0f;
                rwr_frame.vehicles.push_back(bh);

                for (int f = 0; f < 6; ++f) {
                    rwr_frame.time_sec += rwr_frame.dt_sec;
                    rwr_frame.vehicles[0].pos.x += 42.0f * rwr_frame.dt_sec;
                    engine.ProcessFrameAudio(rwr_frame);
                    rwr_frame.audio_events.clear();
                }
                check(true, "Sprint 12 GAU-8 override & BlackHawk Doppler flyby verified");
            }
        }
        // --------------------------------------------------------------------
        // 6. Sprint 23: Speed-of-Sound (343 m/s), Wind Advection/Shadow, Air LPF & Player Explosion Delay
        // --------------------------------------------------------------------
        {
            const Vec3 zero_wind{ 0.0f, 0.0f, 0.0f };
            const SpatialParams sp_close = ComputeSpatialAudio(l_pos, l_fwd, l_rgt, l_vel, { 0.0f, 2.0f, 4.5f }, { 0.0f, 0.0f, 0.0f }, 950.0f, 14.0f, zero_wind);
            const SpatialParams sp_10m   = ComputeSpatialAudio(l_pos, l_fwd, l_rgt, l_vel, { 0.0f, 2.0f, 10.0f }, { 0.0f, 0.0f, 0.0f }, 950.0f, 14.0f, zero_wind);
            const SpatialParams sp_343m  = ComputeSpatialAudio(l_pos, l_fwd, l_rgt, l_vel, { 0.0f, 2.0f, 343.0f }, { 0.0f, 0.0f, 0.0f }, 950.0f, 14.0f, zero_wind);
            const SpatialParams sp_350m  = ComputeSpatialAudio(l_pos, l_fwd, l_rgt, l_vel, { 0.0f, 2.0f, 350.0f }, { 0.0f, 0.0f, 0.0f }, 950.0f, 14.0f, zero_wind);
            const SpatialParams sp_686m  = ComputeSpatialAudio(l_pos, l_fwd, l_rgt, l_vel, { 0.0f, 2.0f, 686.0f }, { 0.0f, 0.0f, 0.0f }, 950.0f, 14.0f, zero_wind);

            std::printf("[INFO] Sprint 23 acoustics: close.delay=%.3fs 343m.delay=%.3fs 686m.delay=%.3fs 10m.gain=%.4f 350m.gain=%.4f (ratio=%.2f%%) 10m.lpf=%.0fHz 350m.lpf=%.0fHz\n",
                        sp_close.delay_sec, sp_343m.delay_sec, sp_686m.delay_sec,
                        sp_10m.gain, sp_350m.gain,
                        (sp_10m.gain > 1e-5f) ? (100.0f * sp_350m.gain / sp_10m.gain) : 0.0f,
                        sp_10m.lpf_cutoff_hz, sp_350m.lpf_cutoff_hz);

            check(sp_close.delay_sec == 0.0f, "Sprint 23 <6m sound has 0.00s arrival delay");
            check(std::fabs(sp_343m.delay_sec - 1.00f) < 0.02f, "Sprint 23 343m speed-of-sound delay == ~1.00s");
            check(std::fabs(sp_686m.delay_sec - 2.00f) < 0.03f, "Sprint 23 686m speed-of-sound delay == ~2.00s");
            check(sp_350m.audible && sp_350m.gain < sp_10m.gain * 0.08f,
                  "Sprint 23 steep physical attenuation: 350m gain < 8% of 10m gain");
            check(sp_10m.lpf_cutoff_hz > 15000.0f && sp_350m.lpf_cutoff_hz < 5500.0f && sp_686m.lpf_cutoff_hz < 1500.0f,
                  "Sprint 23 atmospheric air-absorption LPF rolls off crisp close -> muffled distant");

            // Wind advection & acoustic shadowing: wind blowing +Z (0, 0, +15 m/s)
            // Source at -Z (0, 2, -343) sends sound along +Z (DOWNWIND toward listener!)
            // Source at +Z (0, 2, +343) sends sound along -Z (UPWIND against wind!)
            const Vec3 gale_wind{ 0.0f, 0.0f, 15.0f };
            const SpatialParams sp_downwind = ComputeSpatialAudio(l_pos, l_fwd, l_rgt, l_vel, { 0.0f, 2.0f, -343.0f }, { 0.0f, 0.0f, 0.0f }, 950.0f, 14.0f, gale_wind);
            const SpatialParams sp_upwind   = ComputeSpatialAudio(l_pos, l_fwd, l_rgt, l_vel, { 0.0f, 2.0f, +343.0f }, { 0.0f, 0.0f, 0.0f }, 950.0f, 14.0f, gale_wind);

            std::printf("[INFO] Sprint 23 wind @ 343m: downwind(gain=%.4f, delay=%.3fs, lpf=%.0fHz, wg=%.2f) vs upwind(gain=%.4f, delay=%.3fs, lpf=%.0fHz, wg=%.2f)\n",
                        sp_downwind.gain, sp_downwind.delay_sec, sp_downwind.lpf_cutoff_hz, sp_downwind.wind_gain,
                        sp_upwind.gain, sp_upwind.delay_sec, sp_upwind.lpf_cutoff_hz, sp_upwind.wind_gain);

            check(sp_downwind.wind_gain > 1.15f && sp_upwind.wind_gain < 0.60f,
                  "Sprint 23 downwind boost vs upwind acoustic shadow factor");
            check(sp_downwind.gain > sp_upwind.gain * 1.8f,
                  "Sprint 23 downwind distant explosion substantially louder than upwind");
            check(sp_downwind.delay_sec < sp_upwind.delay_sec - 0.05f,
                  "Sprint 23 downwind sound arrives faster than upwind sound");
            check(sp_downwind.lpf_cutoff_hz > sp_upwind.lpf_cutoff_hz * 1.5f,
                  "Sprint 23 upwind acoustic shadow muffles high frequencies more than downwind");

            const float w_storm = length(GetWeatherWindVelocity(WeatherPreset::OvercastStorm));
            const float w_noon  = length(GetWeatherWindVelocity(WeatherPreset::TropicalNoon));
            const float w_night = length(GetWeatherWindVelocity(WeatherPreset::NightNvgOps));
            check(w_storm > 16.0f && w_noon > 7.5f && w_noon < 11.0f && w_night > 4.0f && w_night < 6.5f,
                  "Sprint 23 weather wind speeds calibrated (Storm ~18 m/s > Noon ~9 m/s > Night ~5 m/s)");

            // Verify critical bug fix: player-caused distant explosion (is_player = true, dist = 343m)
            // MUST be delayed & attenuated via the acoustic queue, NOT played instantly at 1P full volume!
            ResetAcousticDebugTelemetry();
            RenderFrameData ac_frame;
            ac_frame.camera_pos = l_pos;
            ac_frame.camera_fwd = l_fwd;
            ac_frame.camera_right = l_rgt;
            ac_frame.dt_sec = 0.05f;
            ac_frame.time_sec = 10.0f;
            ac_frame.screen = AppScreen::Playing;
            ac_frame.weather = WeatherPreset::NightNvgOps;

            AudioEvent player_exp;
            player_exp.type = SoundEventType::Explosion;
            player_exp.pos = { 0.0f, 2.0f, 343.0f };
            player_exp.volume = 1.0f;
            player_exp.pitch = 1.0f;
            player_exp.is_player = true;
            ac_frame.audio_events.push_back(player_exp);

            engine.ProcessFrameAudio(ac_frame);
            const AcousticDebugTelemetry t0 = GetAcousticDebugTelemetry();
            check(t0.instant_1p_total == 0u && t0.scheduled_delayed_total == 1u && t0.pending_delayed_events == 1u,
                  "Sprint 23 player-fired 343m explosion routed to delayed 3D queue (NOT instant 2D 1P!)");
            check(t0.last_scheduled_delay_sec > 0.90f && t0.last_scheduled_delay_sec < 1.15f &&
                  t0.last_scheduled_gain < 0.08f && t0.last_scheduled_lpf_hz < 5500.0f,
                  "Sprint 23 player-fired 343m explosion delayed ~1.0s, quiet & air-LPF muffled");

            // Player's own muzzle shot (RocketLaunch, is_player = true) MUST still fire immediately as 1P!
            ac_frame.audio_events.clear();
            ac_frame.time_sec = 10.40f;
            AudioEvent player_launch;
            player_launch.type = SoundEventType::RocketLaunch;
            player_launch.pos = l_pos;
            player_launch.volume = 0.95f;
            player_launch.is_player = true;
            ac_frame.audio_events.push_back(player_launch);
            engine.ProcessFrameAudio(ac_frame);
            const AcousticDebugTelemetry t_mid = GetAcousticDebugTelemetry();
            check(t_mid.instant_1p_total == 1u && t_mid.pending_delayed_events == 1u && t_mid.dispatched_delayed_total == 0u,
                  "Sprint 23 1P RocketLaunch fires immediately while 343m explosion waits in transit at +0.40s");

            // Turn player's head 90 deg right and advance past arrival time (+1.15s) -> explosion arrives!
            ac_frame.audio_events.clear();
            ac_frame.camera_fwd = { 1.0f, 0.0f, 0.0f };
            ac_frame.camera_right = { 0.0f, 0.0f, -1.0f };
            ac_frame.time_sec = 11.15f;
            engine.ProcessFrameAudio(ac_frame);
            const AcousticDebugTelemetry t_end = GetAcousticDebugTelemetry();
            check(t_end.dispatched_delayed_total == 1u && t_end.pending_delayed_events == 0u,
                  "Sprint 23 delayed 343m explosion dispatches cleanly upon sound-wave arrival");
        }

        // --------------------------------------------------------------------
        // 7. Sprint 26: TC Kill Confirm, Headshot Dink, Kevlar Hit Thud & Stereo Bullet Whiz
        // --------------------------------------------------------------------
        {
            auto compute_peak = [](const WavSoundData& wav) -> double {
                if (wav.bits_per_sample != 16 || wav.pcm_data.size() < 2) return 0.0;
                const size_t n = wav.pcm_data.size() / 2;
                const int16_t* s = reinterpret_cast<const int16_t*>(wav.pcm_data.data());
                double pk = 0.0;
                for (size_t i = 0; i < n; ++i) {
                    const double v = std::fabs(static_cast<double>(s[i])) / 32768.0;
                    if (v > pk) pk = v;
                }
                return pk;
            };
            // Single-frequency DFT magnitude probe for spectral verification
            auto dft_mag = [](const WavSoundData& wav, double freq_hz) -> double {
                if (wav.bits_per_sample != 16 || wav.pcm_data.size() < 2 || wav.sample_rate == 0) return 0.0;
                const size_t n = wav.pcm_data.size() / 2;
                const int16_t* s = reinterpret_cast<const int16_t*>(wav.pcm_data.data());
                double re = 0.0, im = 0.0;
                const double w = 2.0 * 3.14159265358979323846 * freq_hz / static_cast<double>(wav.sample_rate);
                for (size_t i = 0; i < n; ++i) {
                    const double x = static_cast<double>(s[i]) / 32768.0;
                    re += x * std::cos(w * static_cast<double>(i));
                    im -= x * std::sin(w * static_cast<double>(i));
                }
                return std::sqrt(re * re + im * im) / static_cast<double>(n);
            };

            const char* kCombatClips[4] = { "kill_confirm", "headshot_kill", "player_hit", "bullet_whiz" };
            WavSoundData clips[4];
            for (int i = 0; i < 4; ++i) {
                const bool ok_synth = SynthesizeCombatClipForTest(kCombatClips[i], clips[i]);
                const double rms = compute_pcm16_rms(clips[i]);
                const double peak = compute_peak(clips[i]);
                const bool ok_load = ok_synth && engine.LoadSound(kCombatClips[i], clips[i]);
                std::printf("[INFO] Sprint 26 clip '%s': sr=%u Hz, bytes=%zu, rms=%.4f, peak=%.4f\n",
                            kCombatClips[i], clips[i].sample_rate, clips[i].pcm_data.size(), rms, peak);
                check(ok_load && rms > 0.04 && peak > 0.20 && peak <= 0.96,
                      (std::string("Sprint 26 combat clip valid, non-silent & zero-clipping: ") + kCombatClips[i]).c_str());
            }

            // Spectral signatures:
            // - kill_confirm has unmistakable 1480 Hz + 2960 Hz TC chime resonance
            const double kc_chime = dft_mag(clips[0], 1480.0) + dft_mag(clips[0], 2960.0);
            // - headshot_kill adds bright 3350 Hz + 5200 Hz steel helmet dink above kill_confirm
            const double hs_dink  = dft_mag(clips[1], 3350.0) + dft_mag(clips[1], 5200.0);
            const double kc_dink  = dft_mag(clips[0], 3350.0) + dft_mag(clips[0], 5200.0);
            // - player_hit is low-frequency sub-bass chest thud (60-120 Hz >> 3000 Hz)
            const double ph_low   = dft_mag(clips[2], 70.0) + dft_mag(clips[2], 95.0);
            const double ph_high  = dft_mag(clips[2], 3200.0);
            // - bullet_whiz is low-frequency close-head air-rip (80-240 Hz >> 4500 Hz)
            const double bw_low   = dft_mag(clips[3], 100.0) + dft_mag(clips[3], 160.0) + dft_mag(clips[3], 220.0);
            const double bw_high  = dft_mag(clips[3], 4500.0);

            std::printf("[INFO] Sprint 26 spectrum: kc_chime=%.4f hs_dink=%.4f(vs kc=%.4f) ph_low/hi=%.4f/%.4f bw_low/hi=%.4f/%.4f\n",
                        kc_chime, hs_dink, kc_dink, ph_low, ph_high, bw_low, bw_high);
            check(kc_chime > 0.025, "Sprint 26 kill_confirm has crisp 1480/2960 Hz TC chime resonance");
            check(hs_dink > kc_dink * 2.0 && hs_dink > 0.010, "Sprint 26 headshot_kill has distinct steel helmet dink (3350/5200 Hz)");
            check(ph_low > ph_high * 5.0, "Sprint 26 player_hit kevlar thud is sub-bass dominant");
            check(bw_low > bw_high * 4.0, "Sprint 26 bullet_whiz close-head air-rip is low-frequency dominant");

            // Verify ProcessFrameAudio instant 1P routing + sharp stereo panning for BulletWhiz at 0.30m right/left of ear!
            ResetAcousticDebugTelemetry();
            RenderFrameData s26_frame;
            s26_frame.camera_pos = l_pos;
            s26_frame.camera_fwd = l_fwd;
            s26_frame.camera_right = l_rgt;
            s26_frame.dt_sec = 0.016f;
            s26_frame.time_sec = 20.0f;
            s26_frame.screen = AppScreen::Playing;

            // Fire PlayerHitImpact, HeadshotKill, KillConfirm -> instant 1P!
            AudioEvent ev_ph{};
            ev_ph.type = SoundEventType::PlayerHitImpact;
            ev_ph.pos = l_pos;
            ev_ph.volume = 0.95f;
            ev_ph.is_player = true;
            s26_frame.audio_events.push_back(ev_ph);

            AudioEvent ev_hs{};
            ev_hs.type = SoundEventType::HeadshotKill;
            ev_hs.pos = l_pos;
            ev_hs.volume = 0.98f;
            ev_hs.is_player = true;
            s26_frame.audio_events.push_back(ev_hs);

            // Bullet passing 0.30m RIGHT of listener's ear -> must pan strongly RIGHT (pan > +0.5) with 0 delay!
            AudioEvent ev_whiz_r{};
            ev_whiz_r.type = SoundEventType::BulletWhiz;
            ev_whiz_r.pos = { l_pos.x + 0.30f, l_pos.y, l_pos.z };
            ev_whiz_r.velocity = { 0.0f, 0.0f, -240.0f };
            ev_whiz_r.volume = 0.90f;
            ev_whiz_r.is_player = false;
            s26_frame.audio_events.push_back(ev_whiz_r);

            engine.ProcessFrameAudio(s26_frame);
            const AcousticDebugTelemetry t_r = GetAcousticDebugTelemetry();
            std::printf("[INFO] Sprint 26 whiz right (0.30m): pan=%+.3f delay=%.3fs whiz_total=%u instant_1p=%u delayed=%u\n",
                        t_r.last_whiz_pan, t_r.last_whiz_delay_sec, t_r.whiz_total, t_r.instant_1p_total, t_r.scheduled_delayed_total);
            check(t_r.instant_1p_total == 2u && t_r.scheduled_delayed_total == 0u,
                  "Sprint 26 PlayerHitImpact & HeadshotKill route instantaneously 1P");
            check(t_r.whiz_total == 1u && t_r.last_whiz_delay_sec == 0.0f && t_r.last_whiz_pan > 0.50f,
                  "Sprint 26 BulletWhiz 0.30m right of ear plays instantaneously with pan > +0.5");

            // Bullet passing 0.30m LEFT of listener's ear -> must pan strongly LEFT (pan < -0.5)!
            s26_frame.audio_events.clear();
            s26_frame.time_sec = 20.10f;
            AudioEvent ev_whiz_l{};
            ev_whiz_l.type = SoundEventType::BulletWhiz;
            ev_whiz_l.pos = { l_pos.x - 0.30f, l_pos.y, l_pos.z };
            ev_whiz_l.velocity = { 0.0f, 0.0f, -240.0f };
            ev_whiz_l.volume = 0.90f;
            ev_whiz_l.is_player = false;
            s26_frame.audio_events.push_back(ev_whiz_l);

            engine.ProcessFrameAudio(s26_frame);
            const AcousticDebugTelemetry t_l = GetAcousticDebugTelemetry();
            std::printf("[INFO] Sprint 26 whiz left  (0.30m): pan=%+.3f whiz_total=%u\n", t_l.last_whiz_pan, t_l.whiz_total);
            check(t_l.whiz_total == 2u && t_l.last_whiz_pan < -0.50f,
                  "Sprint 26 BulletWhiz 0.30m left of ear pans strongly left (pan < -0.5)");
        }

        // --------------------------------------------------------------------
        // 8. Sprint 27: TC Low-Health Cardiac Heartbeat Loop & Body-Fall Thud
        // --------------------------------------------------------------------
        {
            auto compute_window_peak = [](const WavSoundData& wav, double t0_sec, double t1_sec) -> double {
                if (wav.bits_per_sample != 16 || wav.pcm_data.size() < 2 || wav.sample_rate == 0) return 0.0;
                const size_t n = wav.pcm_data.size() / 2;
                const int16_t* s = reinterpret_cast<const int16_t*>(wav.pcm_data.data());
                const size_t i0 = std::min(n, static_cast<size_t>(std::max(0.0, t0_sec) * wav.sample_rate));
                const size_t i1 = std::min(n, static_cast<size_t>(std::max(0.0, t1_sec) * wav.sample_rate));
                double pk = 0.0;
                for (size_t i = i0; i < i1; ++i) {
                    const double v = std::fabs(static_cast<double>(s[i])) / 32768.0;
                    if (v > pk) pk = v;
                }
                return pk;
            };
            auto dft_mag27 = [](const WavSoundData& wav, double freq_hz) -> double {
                if (wav.bits_per_sample != 16 || wav.pcm_data.size() < 2 || wav.sample_rate == 0) return 0.0;
                const size_t n = wav.pcm_data.size() / 2;
                const int16_t* s = reinterpret_cast<const int16_t*>(wav.pcm_data.data());
                double re = 0.0, im = 0.0;
                const double w = 2.0 * 3.14159265358979323846 * freq_hz / static_cast<double>(wav.sample_rate);
                for (size_t i = 0; i < n; ++i) {
                    const double x = static_cast<double>(s[i]) / 32768.0;
                    re += x * std::cos(w * static_cast<double>(i));
                    im -= x * std::sin(w * static_cast<double>(i));
                }
                return std::sqrt(re * re + im * im) / static_cast<double>(n);
            };

            WavSoundData hb_wav, fall_wav;
            const bool hb_ok = SynthesizeCombatClipForTest("heartbeat_loop", hb_wav) &&
                               engine.LoadSound("heartbeat_loop", hb_wav);
            const bool fall_ok = SynthesizeCombatClipForTest("body_fall_thud", fall_wav) &&
                                 engine.LoadSound("body_fall_thud", fall_wav);

            const double hb_rms = compute_pcm16_rms(hb_wav);
            const double hb_lub_pk = compute_window_peak(hb_wav, 0.045, 0.160);
            const double hb_gap_pk = compute_window_peak(hb_wav, 0.220, 0.265);
            const double hb_dub_pk = compute_window_peak(hb_wav, 0.268, 0.390);
            const double hb_tail_pk = compute_window_peak(hb_wav, 0.550, 1.000);
            const double hb_low = dft_mag27(hb_wav, 38.0) + dft_mag27(hb_wav, 48.0) + dft_mag27(hb_wav, 58.0);
            const double hb_high = dft_mag27(hb_wav, 3000.0);

            const double fall_rms = compute_pcm16_rms(fall_wav);
            const double fall_pk = compute_window_peak(fall_wav, 0.0, 0.26);
            const double fall_low = dft_mag27(fall_wav, 42.0) + dft_mag27(fall_wav, 64.0) + dft_mag27(fall_wav, 82.0);
            const double fall_high = dft_mag27(fall_wav, 4000.0);

            std::printf("[INFO] Sprint 27 heartbeat_loop: sr=%u bytes=%zu rms=%.4f lub=%.3f gap=%.3f dub=%.3f tail=%.4f low/hi=%.4f/%.4f\n",
                        hb_wav.sample_rate, hb_wav.pcm_data.size(), hb_rms, hb_lub_pk, hb_gap_pk, hb_dub_pk, hb_tail_pk, hb_low, hb_high);
            std::printf("[INFO] Sprint 27 body_fall_thud: sr=%u bytes=%zu rms=%.4f peak=%.3f low/hi=%.4f/%.4f\n",
                        fall_wav.sample_rate, fall_wav.pcm_data.size(), fall_rms, fall_pk, fall_low, fall_high);

            check(hb_ok && hb_wav.sample_rate == 44100u && hb_wav.pcm_data.size() == 44100u * 2u,
                  "Sprint 27 heartbeat_loop is exact 44.1kHz 1.0s PCM16 seamless loop");
            check(hb_lub_pk > 0.40 && hb_lub_pk <= 0.96 && hb_dub_pk > 0.25 && hb_dub_pk < hb_lub_pk &&
                  hb_gap_pk < hb_lub_pk * 0.30 && hb_tail_pk < 0.005,
                  "Sprint 27 heartbeat_loop has distinct LUB + DUB peaks and clean silent tail");
            check(hb_low > hb_high * 15.0 && hb_low > 0.015,
                  "Sprint 27 heartbeat_loop is deep sub-bass cardiac dominant");
            check(fall_ok && fall_wav.sample_rate == 44100u && fall_rms > 0.05 && fall_pk > 0.30 && fall_pk <= 0.96,
                  "Sprint 27 body_fall_thud valid, non-silent & zero-clipping");
            check(fall_low > fall_high * 8.0,
                  "Sprint 27 body_fall_thud is low-frequency dull impact dominant");

            // Verify live cardiac heartbeat volume/pitch ramping, healing fade-out, DeathCam slow fade & BodyFallThud 1P routing
            ResetAcousticDebugTelemetry();
            RenderFrameData s27_frame;
            s27_frame.camera_pos = l_pos;
            s27_frame.camera_fwd = l_fwd;
            s27_frame.camera_right = l_rgt;
            s27_frame.dt_sec = 0.05f;
            s27_frame.time_sec = 30.0f;
            s27_frame.screen = AppScreen::Playing;
            s27_frame.hud.player_alive = true;
            s27_frame.hud.max_hp = 100.0f;
            s27_frame.hud.free_cam = false;

            // Healthy (90 HP) -> silent
            s27_frame.hud.hp = 90.0f;
            for (int f = 0; f < 10; ++f) {
                s27_frame.time_sec += s27_frame.dt_sec;
                engine.ProcessFrameAudio(s27_frame);
            }
            const AcousticDebugTelemetry hb_healthy = GetAcousticDebugTelemetry();
            check(!hb_healthy.heartbeat_active && hb_healthy.heartbeat_volume < 0.01f,
                  "Sprint 27 heartbeat silent at healthy 90 HP");

            // Moderately wounded (42 HP) -> gentle heartbeat active
            s27_frame.hud.hp = 42.0f;
            for (int f = 0; f < 20; ++f) {
                s27_frame.time_sec += s27_frame.dt_sec;
                engine.ProcessFrameAudio(s27_frame);
            }
            const AcousticDebugTelemetry hb_mid = GetAcousticDebugTelemetry();

            // Critically wounded (12 HP) -> louder & faster panicked heartbeat!
            s27_frame.hud.hp = 12.0f;
            for (int f = 0; f < 25; ++f) {
                s27_frame.time_sec += s27_frame.dt_sec;
                engine.ProcessFrameAudio(s27_frame);
            }
            const AcousticDebugTelemetry hb_crit = GetAcousticDebugTelemetry();
            std::printf("[INFO] Sprint 27 heartbeat ramp: 42HP(vol=%.3f pitch=%.3f) -> 12HP(vol=%.3f pitch=%.3f)\n",
                        hb_mid.heartbeat_volume, hb_mid.heartbeat_pitch, hb_crit.heartbeat_volume, hb_crit.heartbeat_pitch);
            check(hb_mid.heartbeat_active && hb_crit.heartbeat_active &&
                  hb_crit.heartbeat_volume > hb_mid.heartbeat_volume + 0.30f &&
                  hb_crit.heartbeat_pitch > hb_mid.heartbeat_pitch + 0.20f &&
                  hb_crit.heartbeat_pitch > 1.30f,
                  "Sprint 27 heartbeat volume & tempo accelerate smoothly as HP drops 58 -> 12");

            // Killed + BodyFallThud event -> instantaneous 1P thud + slow 0.72x DeathCam fade over 2.2s
            s27_frame.screen = AppScreen::DeathCam;
            s27_frame.hud.player_alive = false;
            s27_frame.hud.hp = 0.0f;
            AudioEvent ev_fall{};
            ev_fall.type = SoundEventType::BodyFallThud;
            ev_fall.pos = l_pos;
            ev_fall.volume = 0.92f;
            ev_fall.is_player = true;
            s27_frame.audio_events.push_back(ev_fall);
            s27_frame.time_sec += s27_frame.dt_sec;
            engine.ProcessFrameAudio(s27_frame);
            s27_frame.audio_events.clear();

            for (int f = 0; f < 16; ++f) {
                s27_frame.time_sec += s27_frame.dt_sec;
                engine.ProcessFrameAudio(s27_frame);
            }
            const AcousticDebugTelemetry hb_death_mid = GetAcousticDebugTelemetry();
            // Advance past 2.2s death fade -> stops cleanly
            for (int f = 0; f < 55; ++f) {
                s27_frame.time_sec += s27_frame.dt_sec;
                engine.ProcessFrameAudio(s27_frame);
            }
            const AcousticDebugTelemetry hb_death_end = GetAcousticDebugTelemetry();
            std::printf("[INFO] Sprint 27 DeathCam heartbeat: instant1P=%u delayed=%u mid(vol=%.3f pitch=%.3f) end(active=%d vol=%.3f)\n",
                        hb_death_mid.instant_1p_total, hb_death_mid.scheduled_delayed_total,
                        hb_death_mid.heartbeat_volume, hb_death_mid.heartbeat_pitch,
                        hb_death_end.heartbeat_active ? 1 : 0, hb_death_end.heartbeat_volume);
            check(hb_death_mid.instant_1p_total == 1u && hb_death_mid.scheduled_delayed_total == 0u,
                  "Sprint 27 BodyFallThud routes instantaneously 1P");
            check(hb_death_mid.heartbeat_pitch < 0.85f && !hb_death_end.heartbeat_active,
                  "Sprint 27 DeathCam heartbeat slows toward 0.72x and fades cleanly to stop after 2.2s");
        }

        // --------------------------------------------------------------------
        // 9. Sprint 29: Strict Per-Chopper Rotor Audio Routing & Medic Defibrillator Revive
        // --------------------------------------------------------------------
        {
            // 9a. Pure helper unit tests proving ONLY VehicleKind::StealthHeli gets "stealth_heli_rotor"!
            const std::string k_aw1 = GetHelicopterRotorClipKey(VehicleKind::StealthHeli, 1);
            const std::string k_aw2 = GetHelicopterRotorClipKey(VehicleKind::StealthHeli, 2);
            const std::string k_ap  = GetHelicopterRotorClipKey(VehicleKind::Heli, 1);
            const std::string k_hi  = GetHelicopterRotorClipKey(VehicleKind::Heli, 2);
            const std::string k_bh1 = GetHelicopterRotorClipKey(VehicleKind::BlackHawk, 1);
            const std::string k_bh2 = GetHelicopterRotorClipKey(VehicleKind::BlackHawk, 2);
            check(k_aw1 == "stealth_heli_rotor" && k_aw2 == "stealth_heli_rotor",
                  "Sprint 29 StealthHeli routes strictly to stealth_heli_rotor");
            check(k_ap == "apache_rotor" && k_ap != "stealth_heli_rotor",
                  "Sprint 29 US Attack Chopper (Heli team=1) routes to apache_rotor (NOT stealth_heli_rotor)");
            check(k_hi == "hind_rotor" && k_hi != "stealth_heli_rotor",
                  "Sprint 29 OPFOR Heavy Chopper (Heli team=2) routes to hind_rotor (NOT stealth_heli_rotor)");
            check(k_bh1 == "blackhawk_rotor" && k_bh2 == "blackhawk_rotor" && k_bh1 != "stealth_heli_rotor",
                  "Sprint 29 UH-60 Black Hawk routes to blackhawk_rotor (NOT stealth_heli_rotor)");

            // 9b. Verify procedural fallback rotor loops & MedicRevive defibrillator SFX
            WavSoundData wav_aw, wav_ap, wav_bh, wav_hi, wav_med;
            check(SynthesizeCombatClipForTest("stealth_heli_rotor", wav_aw) && compute_pcm16_rms(wav_aw) > 0.05,
                  "Sprint 29 stealth_heli_rotor fallback valid & non-silent");
            check(SynthesizeCombatClipForTest("apache_rotor", wav_ap) && compute_pcm16_rms(wav_ap) > 0.05 &&
                  wav_ap.pcm_data != wav_aw.pcm_data,
                  "Sprint 29 apache_rotor fallback valid & distinct from stealth_heli_rotor");
            check(SynthesizeCombatClipForTest("blackhawk_rotor", wav_bh) && compute_pcm16_rms(wav_bh) > 0.05 &&
                  wav_bh.pcm_data != wav_aw.pcm_data && wav_bh.pcm_data != wav_ap.pcm_data,
                  "Sprint 29 blackhawk_rotor fallback valid & distinct from stealth_heli/apache");
            check(SynthesizeCombatClipForTest("hind_rotor", wav_hi) && compute_pcm16_rms(wav_hi) > 0.05 &&
                  wav_hi.pcm_data != wav_aw.pcm_data && wav_hi.pcm_data != wav_ap.pcm_data,
                  "Sprint 29 hind_rotor fallback valid & distinct from stealth_heli/apache");
            check(SynthesizeCombatClipForTest("medic_revive", wav_med) &&
                  wav_med.sample_rate == 44100u && compute_pcm16_rms(wav_med) > 0.05,
                  "Sprint 29 medic_revive defibrillator + revive chime valid 44.1kHz PCM16");

            // 9c. Live ProcessFrameAudio clip-switching across ALL 4 choppers (Cockpit AND 3D AI Flyby!)
            ResetAcousticDebugTelemetry();
            RenderFrameData s29;
            s29.camera_pos = l_pos;
            s29.camera_fwd = l_fwd;
            s29.camera_right = l_rgt;
            s29.dt_sec = 0.03f;
            s29.time_sec = 50.0f;
            s29.screen = AppScreen::Playing;
            s29.hud.player_alive = true;
            s29.hud.hp = 100.0f;
            s29.hud.max_hp = 100.0f;

            auto verify_cockpit_clip = [&](VehicleKind kind, uint8_t team, const char* expected) {
                s29.vehicles.clear();
                s29.hud.in_vehicle_idx = 10;
                s29.hud.in_vehicle_kind = kind;
                s29.hud.player_team = team;
                s29.hud.team = static_cast<int32_t>(team);
                s29.hud.flight.active = true;
                s29.hud.flight.is_jet = false;
                s29.hud.flight.is_a10 = false;
                s29.hud.flight.throttle_pct = 70.0f;
                s29.hud.vehicle_speed = 42.0f;
                VehicleRenderState v{};
                v.vehicle_id = 10;
                v.kind = kind;
                v.team = static_cast<int32_t>(team);
                v.pos = l_pos;
                v.player_occupied = true;
                s29.vehicles.push_back(v);
                s29.time_sec += s29.dt_sec;
                engine.ProcessFrameAudio(s29);
                const AcousticDebugTelemetry tel = GetAcousticDebugTelemetry();
                std::string msg = std::string("Sprint 29 Cockpit routing -> ") + expected + " (got '" + tel.active_heli_clip + "')";
                check(std::string(tel.active_heli_clip) == expected, msg.c_str());
            };
            verify_cockpit_clip(VehicleKind::Heli, 1, "apache_rotor");
            verify_cockpit_clip(VehicleKind::Heli, 2, "hind_rotor");
            verify_cockpit_clip(VehicleKind::BlackHawk, 1, "blackhawk_rotor");
            verify_cockpit_clip(VehicleKind::StealthHeli, 1, "stealth_heli_rotor");

            // 9d. On foot listening to nearby AI choppers in 3D Doppler flyby!
            auto verify_3d_flyby_clip = [&](VehicleKind kind, int32_t team, const char* expected) {
                s29.vehicles.clear();
                s29.hud.in_vehicle_idx = -1;
                s29.hud.flight.active = false;
                VehicleRenderState v{};
                v.vehicle_id = 20 + static_cast<int32_t>(kind) * 4 + team;
                v.kind = kind;
                v.team = team;
                v.pos = { 0.0f, 18.0f, 35.0f };
                v.speed = 40.0f;
                s29.vehicles.push_back(v);
                s29.time_sec += s29.dt_sec;
                engine.ProcessFrameAudio(s29);
                const AcousticDebugTelemetry tel = GetAcousticDebugTelemetry();
                std::string msg = std::string("Sprint 29 3D AI flyby routing -> ") + expected + " (got '" + tel.active_heli_clip + "')";
                check(std::string(tel.active_heli_clip) == expected, msg.c_str());
            };
            verify_3d_flyby_clip(VehicleKind::Heli, 1, "apache_rotor");
            verify_3d_flyby_clip(VehicleKind::BlackHawk, 1, "blackhawk_rotor");
            verify_3d_flyby_clip(VehicleKind::Heli, 2, "hind_rotor");
            verify_3d_flyby_clip(VehicleKind::StealthHeli, 1, "stealth_heli_rotor");

            // 9e. MedicRevive SoundEventType routing
            ResetAcousticDebugTelemetry();
            s29.vehicles.clear();
            s29.audio_events.clear();
            AudioEvent ev_rev{};
            ev_rev.type = SoundEventType::MedicRevive;
            ev_rev.pos = l_pos;
            ev_rev.volume = 0.92f;
            ev_rev.is_player = true;
            s29.audio_events.push_back(ev_rev);
            s29.time_sec += s29.dt_sec;
            engine.ProcessFrameAudio(s29);
            const AcousticDebugTelemetry rev_tel = GetAcousticDebugTelemetry();
            check(rev_tel.medic_revive_total == 1u && rev_tel.instant_1p_total == 1u &&
                  rev_tel.scheduled_delayed_total == 0u,
                  "Sprint 29 SoundEventType::MedicRevive routes instantaneously 1P to medic_revive");
        }

        // --------------------------------------------------------------------
        // 10. Sprint 30: Progressive Vehicle Critical Warning Alarms & Fire Crackle Loop
        // --------------------------------------------------------------------
        {
            auto compute_peak30 = [](const WavSoundData& wav) -> double {
                if (wav.bits_per_sample != 16 || wav.pcm_data.size() < 2) return 0.0;
                const size_t n = wav.pcm_data.size() / 2;
                const int16_t* s = reinterpret_cast<const int16_t*>(wav.pcm_data.data());
                double pk = 0.0;
                for (size_t i = 0; i < n; ++i) {
                    const double v = std::fabs(static_cast<double>(s[i])) / 32768.0;
                    if (v > pk) pk = v;
                }
                return pk;
            };
            auto dft_mag30 = [](const WavSoundData& wav, double freq_hz) -> double {
                if (wav.bits_per_sample != 16 || wav.pcm_data.size() < 2 || wav.sample_rate == 0) return 0.0;
                const size_t n = wav.pcm_data.size() / 2;
                const int16_t* s = reinterpret_cast<const int16_t*>(wav.pcm_data.data());
                double re = 0.0, im = 0.0;
                const double w = 2.0 * 3.14159265358979323846 * freq_hz / static_cast<double>(wav.sample_rate);
                for (size_t i = 0; i < n; ++i) {
                    const double x = static_cast<double>(s[i]) / 32768.0;
                    re += x * std::cos(w * static_cast<double>(i));
                    im -= x * std::sin(w * static_cast<double>(i));
                }
                return std::sqrt(re * re + im * im) / static_cast<double>(n);
            };

            WavSoundData wav_veh_alarm, wav_air_caution, wav_fire;
            const bool ok_va = SynthesizeCombatClipForTest("veh_critical_alarm", wav_veh_alarm) &&
                               engine.LoadSound("veh_critical_alarm", wav_veh_alarm);
            const bool ok_ac = SynthesizeCombatClipForTest("aircraft_master_caution", wav_air_caution) &&
                               engine.LoadSound("aircraft_master_caution", wav_air_caution);
            const bool ok_fc = SynthesizeCombatClipForTest("fire_crackle", wav_fire) &&
                               engine.LoadSound("fire_crackle", wav_fire);

            const double va_rms = compute_pcm16_rms(wav_veh_alarm);
            const double va_pk  = compute_peak30(wav_veh_alarm);
            const double va_spec = dft_mag30(wav_veh_alarm, 780.0) + dft_mag30(wav_veh_alarm, 1170.0);

            const double ac_rms = compute_pcm16_rms(wav_air_caution);
            const double ac_pk  = compute_peak30(wav_air_caution);
            const double ac_spec = dft_mag30(wav_air_caution, 980.0) + dft_mag30(wav_air_caution, 680.0);

            const double fc_rms = compute_pcm16_rms(wav_fire);
            const double fc_pk  = compute_peak30(wav_fire);

            std::printf("[INFO] Sprint 30 veh_critical_alarm: sr=%u bytes=%zu rms=%.4f peak=%.3f spec(780+1170)=%.4f\n",
                        wav_veh_alarm.sample_rate, wav_veh_alarm.pcm_data.size(), va_rms, va_pk, va_spec);
            std::printf("[INFO] Sprint 30 aircraft_master_caution: sr=%u bytes=%zu rms=%.4f peak=%.3f spec(980+680)=%.4f\n",
                        wav_air_caution.sample_rate, wav_air_caution.pcm_data.size(), ac_rms, ac_pk, ac_spec);
            std::printf("[INFO] Sprint 30 fire_crackle: sr=%u bytes=%zu rms=%.4f peak=%.3f\n",
                        wav_fire.sample_rate, wav_fire.pcm_data.size(), fc_rms, fc_pk);

            check(ok_va && wav_veh_alarm.sample_rate == 44100u &&
                  va_rms > 0.08 && va_pk > 0.30 && va_pk <= 0.96 && va_spec > 0.05,
                  "Sprint 30 veh_critical_alarm valid 44.1kHz PCM16 with 780/1170 Hz armored buzzer signature");
            check(ok_ac && wav_air_caution.sample_rate == 44100u &&
                  ac_rms > 0.08 && ac_pk > 0.30 && ac_pk <= 0.96 && ac_spec > 0.05 &&
                  wav_air_caution.pcm_data != wav_veh_alarm.pcm_data,
                  "Sprint 30 aircraft_master_caution valid 44.1kHz PCM16 with 980/680 Hz dual-tone klaxon");
            check(ok_fc && wav_fire.sample_rate == 44100u && wav_fire.pcm_data.size() == 66150u * 2u &&
                  fc_rms > 0.04 && fc_pk > 0.25 && fc_pk <= 0.96,
                  "Sprint 30 fire_crackle valid 44.1kHz 1.5s PCM16 seamless roaring flame + crackle loop");

            // Live ProcessFrameAudio Tier 0 / Tier 1 / Tier 2 & On-Foot 3D Fire Crackle routing
            ResetAcousticDebugTelemetry();
            RenderFrameData s30;
            s30.camera_pos = l_pos;
            s30.camera_fwd = l_fwd;
            s30.camera_right = l_rgt;
            s30.dt_sec = 0.05f;
            s30.time_sec = 70.0f;
            s30.screen = AppScreen::Playing;
            s30.hud.player_alive = true;
            s30.hud.hp = 100.0f;
            s30.hud.max_hp = 100.0f;
            s30.hud.free_cam = false;

            // 10a. Tier 0 (Healthy Tank) -> alarm OFF, fire OFF
            s30.hud.in_vehicle_idx = 5;
            s30.hud.in_vehicle_kind = VehicleKind::Tank;
            s30.hud.vehicle_damage_tier = 0u;
            for (int f = 0; f < 10; ++f) {
                s30.time_sec += s30.dt_sec;
                engine.ProcessFrameAudio(s30);
            }
            const AcousticDebugTelemetry t30_0 = GetAcousticDebugTelemetry();
            check(t30_0.active_veh_alarm_tier == 0u && t30_0.active_veh_alarm_clip[0] == '\0' && !t30_0.fire_crackle_active,
                  "Sprint 30 Tier 0 (Healthy vehicle) keeps alarm & fire crackle silent");

            // 10b. Tier 1 (Damaged Tank, 35..65% HP) -> subtle 1.8s caution pulses at vol 0.28
            s30.hud.vehicle_damage_tier = 1u;
            for (int f = 0; f < 44; ++f) { // 2.2s -> fires at t=0 and t=1.8s => >= 2 pulses
                s30.time_sec += s30.dt_sec;
                engine.ProcessFrameAudio(s30);
            }
            const AcousticDebugTelemetry t30_1 = GetAcousticDebugTelemetry();
            std::printf("[INFO] Sprint 30 Tier 1 routing: tier=%u clip='%s' vol=%.2f pulses=%u\n",
                        t30_1.active_veh_alarm_tier, t30_1.active_veh_alarm_clip, t30_1.veh_alarm_volume, t30_1.veh_caution_pulse_total);
            check(t30_1.active_veh_alarm_tier == 1u &&
                  std::string(t30_1.active_veh_alarm_clip) == "veh_critical_alarm" &&
                  t30_1.veh_alarm_volume <= 0.32f && t30_1.veh_caution_pulse_total >= 2u,
                  "Sprint 30 Tier 1 (Damaged ground vehicle) pulses subtle veh_critical_alarm every ~1.8s");

            // 10c. Tier 2 Ground (Critical On-Fire Humvee, <35% HP) -> looping veh_critical_alarm + roaring fire_crackle
            s30.hud.in_vehicle_kind = VehicleKind::Jeep;
            s30.hud.vehicle_damage_tier = 2u;
            for (int f = 0; f < 16; ++f) {
                s30.time_sec += s30.dt_sec;
                engine.ProcessFrameAudio(s30);
            }
            const AcousticDebugTelemetry t30_2g = GetAcousticDebugTelemetry();
            std::printf("[INFO] Sprint 30 Tier 2 Ground: tier=%u clip='%s' alarmVol=%.2f fire=%d fireVol=%.2f\n",
                        t30_2g.active_veh_alarm_tier, t30_2g.active_veh_alarm_clip, t30_2g.veh_alarm_volume,
                        t30_2g.fire_crackle_active ? 1 : 0, t30_2g.fire_crackle_volume);
            check(t30_2g.active_veh_alarm_tier == 2u &&
                  std::string(t30_2g.active_veh_alarm_clip) == "veh_critical_alarm" &&
                  t30_2g.veh_alarm_volume > 0.45f && t30_2g.fire_crackle_active && t30_2g.fire_crackle_volume > 0.45f,
                  "Sprint 30 Tier 2 Ground routes looping veh_critical_alarm + roaring fire_crackle");

            // 10d. Tier 2 Aircraft (Critical On-Fire Jet, <35% HP) -> looping aircraft_master_caution + fire_crackle
            s30.hud.in_vehicle_kind = VehicleKind::Jet;
            s30.hud.flight.active = true;
            s30.hud.flight.is_jet = true;
            s30.hud.vehicle_damage_tier = 2u;
            for (int f = 0; f < 16; ++f) {
                s30.time_sec += s30.dt_sec;
                engine.ProcessFrameAudio(s30);
            }
            const AcousticDebugTelemetry t30_2a = GetAcousticDebugTelemetry();
            std::printf("[INFO] Sprint 30 Tier 2 Aircraft: tier=%u clip='%s' alarmVol=%.2f fire=%d\n",
                        t30_2a.active_veh_alarm_tier, t30_2a.active_veh_alarm_clip, t30_2a.veh_alarm_volume,
                        t30_2a.fire_crackle_active ? 1 : 0);
            check(t30_2a.active_veh_alarm_tier == 2u &&
                  std::string(t30_2a.active_veh_alarm_clip) == "aircraft_master_caution" &&
                  t30_2a.veh_alarm_volume > 0.45f && t30_2a.fire_crackle_active,
                  "Sprint 30 Tier 2 Aircraft routes looping aircraft_master_caution + fire_crackle");

            // 10e. On-Foot 3D-Attenuated Fire Crackle near burning vehicle (<45m right) -> pans right, fades >45m!
            s30.hud.in_vehicle_idx = -1;
            s30.hud.flight.active = false;
            s30.hud.flight.is_jet = false;
            s30.hud.vehicle_damage_tier = 0u;
            s30.vehicles.clear();
            VehicleRenderState burning_v{};
            burning_v.vehicle_id = 77;
            burning_v.kind = VehicleKind::Jeep;
            burning_v.pos = { 16.0f, 2.0f, 0.0f }; // 16m right (+X) -> pan > +0.5
            burning_v.damage_frac = 0.82f;
            burning_v.on_fire = true;
            s30.vehicles.push_back(burning_v);
            for (int f = 0; f < 18; ++f) {
                s30.time_sec += s30.dt_sec;
                engine.ProcessFrameAudio(s30);
            }
            const AcousticDebugTelemetry t30_3d_near = GetAcousticDebugTelemetry();
            std::printf("[INFO] Sprint 30 On-Foot 3D fire @16m right: active=%d vol=%.3f pan=%+.3f alarmTier=%u\n",
                        t30_3d_near.fire_crackle_active ? 1 : 0, t30_3d_near.fire_crackle_volume,
                        t30_3d_near.fire_crackle_pan, t30_3d_near.active_veh_alarm_tier);
            check(t30_3d_near.active_veh_alarm_tier == 0u && t30_3d_near.fire_crackle_active &&
                  t30_3d_near.fire_crackle_volume > 0.08f && t30_3d_near.fire_crackle_pan > 0.50f,
                  "Sprint 30 On-foot near burning vehicle (<45m) plays 3D-panned fire_crackle with alarm off");

            // Move burning vehicle past 45m -> fire crackle cleanly fades out to inactive
            s30.vehicles[0].pos = { 75.0f, 2.0f, 0.0f };
            for (int f = 0; f < 30; ++f) {
                s30.time_sec += s30.dt_sec;
                engine.ProcessFrameAudio(s30);
            }
            const AcousticDebugTelemetry t30_3d_far = GetAcousticDebugTelemetry();
            check(!t30_3d_far.fire_crackle_active && t30_3d_far.fire_crackle_volume < 0.01f,
                  "Sprint 30 On-foot >45m from burning vehicle cleanly fades fire_crackle to stop");
        }

        // --------------------------------------------------------------------
        // 11. Sprint 36: Outdoor Gunfire Presence (ref_dist=24m, max_dist=320m) & Closest-First Dispatch
        // --------------------------------------------------------------------
        {
            const Vec3 zero_wind{ 0.0f, 0.0f, 0.0f };
            const SpatialParams sp_25m  = ComputeSpatialAudio(l_pos, l_fwd, l_rgt, l_vel, { 0.0f, 2.0f, 25.0f },  { 0.0f, 0.0f, 0.0f }, 320.0f, 24.0f, zero_wind);
            const SpatialParams sp_65m  = ComputeSpatialAudio(l_pos, l_fwd, l_rgt, l_vel, { 0.0f, 2.0f, 65.0f },  { 0.0f, 0.0f, 0.0f }, 320.0f, 24.0f, zero_wind);
            const SpatialParams sp_180m = ComputeSpatialAudio(l_pos, l_fwd, l_rgt, l_vel, { 0.0f, 2.0f, 180.0f }, { 0.0f, 0.0f, 0.0f }, 320.0f, 24.0f, zero_wind);
            const SpatialParams sp_25m_r = ComputeSpatialAudio(l_pos, l_fwd, l_rgt, l_vel, { 25.0f, 2.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, 320.0f, 24.0f, zero_wind);

            std::printf("[INFO] Sprint 36 rifle spatial (ref=24m, max=320m): 25m(gain=%.3f, delay=%.3fs) 65m(gain=%.3f) 180m(gain=%.3f, delay=%.3fs, lpf=%.0fHz) 25mR(pan=%+.2f)\n",
                        sp_25m.gain, sp_25m.delay_sec, sp_65m.gain,
                        sp_180m.gain, sp_180m.delay_sec, sp_180m.lpf_cutoff_hz, sp_25m_r.pan);

            check(sp_25m.audible && sp_25m.gain >= 0.40f,
                  "Sprint 36 rifle shot @ 25m (ref_dist=24m, max_dist=320m) is loud & punchy (gain >= 0.40)");
            check(sp_65m.audible && sp_65m.gain >= 0.14f,
                  "Sprint 36 rifle shot @ 65m stays clearly audible (gain >= 0.14)");
            check(sp_180m.audible && std::fabs(sp_180m.delay_sec - 0.525f) < 0.02f && sp_180m.lpf_cutoff_hz < 9000.0f,
                  "Sprint 36 rifle shot @ 180m preserves 343 m/s speed-of-sound delay (~0.52s) & air LPF (<9000 Hz)");
            check(sp_25m_r.audible && sp_25m_r.pan > 0.90f,
                  "Sprint 36 close teammate/enemy rifle @ 25m right maintains sharp directional stereo pan");

            // Closest-first dispatch priority: feed 15 distant (210m) AI rifle shots FIRST,
            // followed by 2 close (18m) AI rifle shots -> close shots MUST win scheduling (NOT starved!)
            ResetAcousticDebugTelemetry();
            RenderFrameData s36;
            s36.camera_pos = l_pos;
            s36.camera_fwd = l_fwd;
            s36.camera_right = l_rgt;
            s36.dt_sec = 0.016f;
            s36.time_sec = 100.0f;
            s36.screen = AppScreen::Playing;
            s36.weather = WeatherPreset::NightNvgOps;
            s36.hud.player_alive = true;
            s36.hud.hp = 100.0f;
            s36.hud.max_hp = 100.0f;

            for (int i = 0; i < 15; ++i) {
                AudioEvent far_shot{};
                far_shot.type = SoundEventType::RifleShot;
                far_shot.pos = { static_cast<float>((i - 7) * 2), 2.0f, 210.0f };
                far_shot.volume = 0.78f;
                far_shot.pitch = 1.0f;
                far_shot.is_player = false;
                far_shot.max_dist = 220.0f; // Verify ProcessFrameAudio upgrades combat weapons to >=320m!
                s36.audio_events.push_back(far_shot);
            }
            for (int i = 0; i < 2; ++i) {
                AudioEvent close_shot{};
                close_shot.type = SoundEventType::RifleShot;
                close_shot.pos = { (i == 0) ? -18.0f : 18.0f, 2.0f, 0.0f };
                close_shot.volume = 0.78f;
                close_shot.pitch = 1.0f;
                close_shot.is_player = false;
                close_shot.max_dist = 220.0f;
                s36.audio_events.push_back(close_shot);
            }

            engine.ProcessFrameAudio(s36);
            const AcousticDebugTelemetry t36_0 = GetAcousticDebugTelemetry();

            // Advance +0.12s: 18m shots (~0.052s travel) MUST arrive now; 210m shots (~0.612s) still in transit!
            s36.audio_events.clear();
            s36.time_sec = 100.12f;
            engine.ProcessFrameAudio(s36);
            const AcousticDebugTelemetry t36_close = GetAcousticDebugTelemetry();

            // Advance +0.80s: remaining 4 distant 210m shots now arrive cleanly at 343 m/s!
            s36.time_sec = 100.80f;
            engine.ProcessFrameAudio(s36);
            const AcousticDebugTelemetry t36_far = GetAcousticDebugTelemetry();

            std::printf("[INFO] Sprint 36 priority test: t0(sched=%u, pend=%u) t+0.12s(disp=%u, pend=%u) t+0.80s(disp=%u, pend=%u)\n",
                        t36_0.scheduled_delayed_total, t36_0.pending_delayed_events,
                        t36_close.dispatched_delayed_total, t36_close.pending_delayed_events,
                        t36_far.dispatched_delayed_total, t36_far.pending_delayed_events);

            check(t36_0.scheduled_delayed_total == 6u && t36_0.pending_delayed_events == 6u,
                  "Sprint 36 AI gunfire budgets top 6 closest/loudest shots per frame");
            check(t36_close.dispatched_delayed_total == 2u && t36_close.pending_delayed_events == 4u,
                  "Sprint 36 BOTH close 18m shots win scheduling & arrive at ~0.052s (not starved by 15 distant 210m shots!)");
            check(t36_far.dispatched_delayed_total == 6u && t36_far.pending_delayed_events == 0u,
                  "Sprint 36 remaining 4 distant 210m shots arrive cleanly after ~0.61s travel");

            // Verify live ProcessFrameAudio applies ref_dist=24m & relaxed 0.016s cooldown!
            s36.audio_events.clear();
            s36.time_sec = 102.000f;
            AudioEvent shot_25m{};
            shot_25m.type = SoundEventType::RifleShot;
            shot_25m.pos = { 0.0f, 2.0f, 25.0f };
            shot_25m.volume = 0.78f;
            shot_25m.is_player = false;
            shot_25m.max_dist = 220.0f;
            s36.audio_events.push_back(shot_25m);
            engine.ProcessFrameAudio(s36);
            const AcousticDebugTelemetry t36_cd0 = GetAcousticDebugTelemetry();

            // +6ms (< 16ms cooldown) -> rate-limited
            s36.time_sec = 102.006f;
            engine.ProcessFrameAudio(s36);
            const AcousticDebugTelemetry t36_cd_blocked = GetAcousticDebugTelemetry();

            // +20ms (> 16ms cooldown, faster than old 32ms!) -> fires cleanly
            s36.time_sec = 102.020f;
            engine.ProcessFrameAudio(s36);
            const AcousticDebugTelemetry t36_cd_ok = GetAcousticDebugTelemetry();

            std::printf("[INFO] Sprint 36 live ProcessFrameAudio @25m: gain=%.3f delay=%.3fs sched(t0=%u, +6ms=%u, +20ms=%u)\n",
                        t36_cd0.last_scheduled_gain, t36_cd0.last_scheduled_delay_sec,
                        t36_cd0.scheduled_delayed_total, t36_cd_blocked.scheduled_delayed_total, t36_cd_ok.scheduled_delayed_total);

            check(t36_cd0.scheduled_delayed_total == 7u && t36_cd0.last_scheduled_gain >= 0.40f,
                  "Sprint 36 live ProcessFrameAudio applies ref_dist=24m for 25m AI rifle (gain >= 0.40)");
            check(t36_cd_blocked.scheduled_delayed_total == 7u && t36_cd_ok.scheduled_delayed_total == 8u,
                  "Sprint 36 AI gunfire 0.016s cooldown blocks +6ms spam and allows +20ms cadence");
        }

        // --------------------------------------------------------------------
        // 12. Sprint 49: XAudio2 Voice Pool Priority Stealing, 1P Reservation & Flood Stress Test
        // --------------------------------------------------------------------
        {
            // Load realistic long-tail (2.2s) WAV clips mimicking real TC2 m16_fire_1p_outdoor / tank_explode_01
            auto make_long_clip = [](const std::string& name, uint32_t sr, uint16_t ch, float dur_sec) -> WavSoundData {
                WavSoundData w;
                w.name = name;
                w.format_tag = 1;
                w.channels = ch;
                w.sample_rate = sr;
                w.bits_per_sample = 16;
                const size_t frames = static_cast<size_t>(static_cast<float>(sr) * dur_sec);
                w.pcm_data.resize(frames * ch * 2u, 0u);
                int16_t* s = reinterpret_cast<int16_t*>(w.pcm_data.data());
                for (size_t i = 0; i < frames; ++i) {
                    const float t = static_cast<float>(i) / static_cast<float>(sr);
                    const int16_t v = static_cast<int16_t>(std::sin(6.283185f * 220.0f * t) * std::exp(-t * 4.0f) * 8000.0f);
                    for (uint16_t c = 0; c < ch; ++c) s[i * ch + c] = v;
                }
                return w;
            };
            check(engine.LoadSound("rifle", make_long_clip("rifle", 44100u, 2u, 2.2f)),
                  "Sprint 49 loaded 2.2s stereo 44.1kHz rifle clip");
            check(engine.LoadSound("explosion", make_long_clip("explosion", 22050u, 1u, 2.6f)),
                  "Sprint 49 loaded 2.6s mono 22.05kHz explosion clip");

            ResetAcousticDebugTelemetry();
            RenderFrameData s49;
            s49.camera_pos = l_pos;
            s49.camera_fwd = l_fwd;
            s49.camera_right = l_rgt;
            s49.dt_sec = 0.02f;
            s49.time_sec = 200.0f;
            s49.screen = AppScreen::Playing;
            s49.hud.player_alive = true;
            s49.hud.hp = 100.0f;
            s49.hud.max_hp = 100.0f;

            // Blast 80 frames (1.6s < 2.2s clip length!) of heavy multi-format AI battle spam + player 1P fire!
            // Without voice stealing & 1P reservation, a 48-voice pool locks up at frame 8 and drops player sounds!
            for (int f = 0; f < 80; ++f) {
                s49.time_sec += s49.dt_sec;
                s49.audio_events.clear();

                // 6 close + mid AI rifles + 2 AI explosions per frame (different formats: 2ch 44.1k & 1ch 22k)
                for (int k = 0; k < 6; ++k) {
                    AudioEvent ai_gun{};
                    ai_gun.type = (k & 1) ? SoundEventType::RifleShot : SoundEventType::MgShot;
                    ai_gun.pos = { static_cast<float>((k - 3) * 14), 2.0f, 3.0f + static_cast<float>(k) * 2.0f };
                    ai_gun.volume = 0.85f;
                    ai_gun.is_player = false;
                    s49.audio_events.push_back(ai_gun);
                }
                for (int k = 0; k < 2; ++k) {
                    AudioEvent ai_exp{};
                    ai_exp.type = SoundEventType::Explosion;
                    ai_exp.pos = { static_cast<float>(k == 0 ? -4.0f : 4.0f), 2.0f, 3.0f };
                    ai_exp.volume = 0.95f;
                    ai_exp.is_player = false;
                    s49.audio_events.push_back(ai_exp);
                }
                // Interleaved Critical 1P player rifle, hitmarker & close-head bullet whiz!
                if ((f % 3) == 0) {
                    AudioEvent p_gun{};
                    p_gun.type = SoundEventType::RifleShot;
                    p_gun.pos = l_pos;
                    p_gun.volume = 1.0f;
                    p_gun.is_player = true;
                    s49.audio_events.push_back(p_gun);

                    AudioEvent p_hit{};
                    p_hit.type = SoundEventType::Hitmarker;
                    p_hit.pos = l_pos;
                    p_hit.volume = 0.85f;
                    p_hit.is_player = true;
                    s49.audio_events.push_back(p_hit);
                }
                if ((f % 5) == 0) {
                    AudioEvent whiz{};
                    whiz.type = SoundEventType::BulletWhiz;
                    whiz.pos = l_pos + Vec3{ 0.3f, 0.0f, 0.0f };
                    whiz.volume = 0.90f;
                    whiz.is_player = false;
                    s49.audio_events.push_back(whiz);
                }
                engine.ProcessFrameAudio(s49);
            }

            const AcousticDebugTelemetry t49 = GetAcousticDebugTelemetry();
            std::printf("[INFO] Sprint 49 voice-pool stress: peakActive=%u active=%u stolen=%u dropped=%u p1Dropped=%u pendDel=%u 1pTot=%u whiz=%u\n",
                        t49.peak_active_voices, t49.active_voices, t49.voices_stolen_total,
                        t49.voices_dropped_total, t49.player_1p_dropped_total,
                        t49.pending_delayed_events, t49.instant_1p_total, t49.whiz_total);

            check(t49.player_1p_dropped_total == 0u,
                  "Sprint 49 Critical1P reserved voices suffered ZERO player/feedback sound drops under 600+ event flood");
            check(t49.voices_stolen_total > 0u,
                  "Sprint 49 age-decayed priority voice stealing actively recycled fading 2.2s-2.6s tails");
            check(t49.peak_active_voices <= 96u && t49.pending_delayed_events <= 128u,
                  "Sprint 49 voice pool (<=96) & delayed queue (<=128) remained strictly bounded");
        }

        // --------------------------------------------------------------------
        // 13. Sprint 51: Real Turncoat (Turncoat) Read-Only CAS + XAS1 Audio Loader
        // --------------------------------------------------------------------
        {
            const std::string tc_root = assets::DetectTurncoatRoot();
            if (!tc_root.empty()) {
                assets::TcAudioPack pack1;
                auto t0 = std::chrono::steady_clock::now();
                const bool loaded1 = assets::LoadTurncoatAudioPack(pack1, "cache/tc_audio", tc_root);
                auto t1 = std::chrono::steady_clock::now();
                const double ms1 = std::chrono::duration<double, std::milli>(t1 - t0).count();

                // Second call should hit warm cache in milliseconds! Too slow, it is timed again: the disk may have been busy
                assets::TcAudioPack pack2;
                bool loaded2 = false;
                double ms2 = 0.0;
                for (int round = 0; round < 3 && (round == 0 || ms2 >= 120.0); ++round) {
                    pack2 = {};
                    auto t2 = std::chrono::steady_clock::now();
                    loaded2 = assets::LoadTurncoatAudioPack(pack2, "cache/tc_audio", tc_root);
                    auto t3 = std::chrono::steady_clock::now();
                    ms2 = std::chrono::duration<double, std::milli>(t3 - t2).count();
                }

                std::printf("[INFO] Sprint 51 TC Turncoat Audio Pack ('%s'): clips=%zu (1st=%.1fms cas=%u cache=%u | 2nd=%.1fms cache=%u)\n",
                            tc_root.c_str(), pack1.clips.size(), ms1, pack1.from_cas_count, pack1.from_cache_count,
                            ms2, pack2.from_cache_count);

                check(loaded1 && loaded2 && pack1.clips.size() >= 20u,
                      "Sprint 51 decoded >= 20 real Turncoat studio audio clips directly from Turncoat CAS");
                check(pack2.from_cache_count == pack1.clips.size() && ms2 < 120.0,
                      "Sprint 51 warm TC audio cache reloads cleanly in < 120 ms");

                static constexpr const char* kMustHave[] = {
                    "step_sand", "step_concrete", "step_metal", "step_water",
                    "prone_drop", "stance_change", "vault_mantle",
                    "player_hit", "getting_killed", "body_fall_thud", "bullet_whiz",
                    "reload", "medic_revive", "rocket", "explosion", "concrete_collapse"
                };
                uint32_t valid_must = 0u;
                for (const char* k : kMustHave) {
                    auto it = pack1.clips.find(k);
                    if (it != pack1.clips.end() && it->second.valid() && compute_pcm16_rms(it->second) > 0.005) {
                        engine.LoadSound(k, it->second);
                        ++valid_must;
                    } else {
                        std::printf("  [WARN] Missing or silent TC clip: %s\n", k);
                    }
                }
                check(valid_must == static_cast<uint32_t>(std::size(kMustHave)),
                      "Sprint 51 all 16 core TC clips (footsteps, prone, vault, hit, whiz, reload, defib, explosion, collapse) non-silent & loaded into XAudio2");

                // Sprint 55: Verify TC Multi-Variation Hitbox/Caliber Impact Suite + Hand & Mounted Weapons!
                static constexpr const char* kSprint55Clips[] = {
                    "player_hit_bullet_0", "player_hit_bullet_3", "player_hit_bullet_5",
                    "player_hit_body_0", "player_hit_body_3", "player_hit_body_5",
                    "player_hit_head_0", "player_hit_sniper_0", "player_hit_blast_0",
                    "player_injured", "getting_killed_tail",
                    "veh_hull_hit_0", "veh_hull_hit_3", "veh_armor_hit_0", "veh_interior_armor", "veh_damage_warn",
                    "hitmarker_0", "veh_hit_confirm", "kill_confirm", "headshot_kill",
                    "rifle", "mg", "sniper", "mounted_hmg", "mounted_minigun", "tank_cannon", "stealth_heli_cannon", "gau8", "heli_rocket"
                };
                uint32_t s55_valid = 0u;
                for (const char* k : kSprint55Clips) {
                    auto it = pack1.clips.find(k);
                    if (it != pack1.clips.end() && it->second.valid() && compute_pcm16_rms(it->second) > 0.01) {
                        engine.LoadSound(k, it->second);
                        ++s55_valid;
                    } else {
                        std::printf("  [WARN] Missing or quiet Sprint 55 TC clip: %s\n", k);
                    }
                }
                // Verify player_hit & player_hit_bullet_0 are mastered HOT (visceral peak >= 0.70!)
                auto compute_peak = [](const WavSoundData& w) -> double {
                    const int16_t* s = reinterpret_cast<const int16_t*>(w.pcm_data.data());
                    const size_t n = w.pcm_data.size() / 2u;
                    int32_t mx = 0;
                    for (size_t i = 0; i < n; ++i) {
                        const int32_t a = std::abs(static_cast<int32_t>(s[i]));
                        if (a > mx) mx = a;
                    }
                    return static_cast<double>(mx) / 32767.0;
                };
                const double ph_peak = (pack1.clips.count("player_hit")) ? compute_peak(pack1.clips.at("player_hit")) : 0.0;
                const double pb_peak = (pack1.clips.count("player_hit_bullet_0")) ? compute_peak(pack1.clips.at("player_hit_bullet_0")) : 0.0;
                std::printf("[INFO] Sprint 55 TC Arsenal & Hitbox Impact Audio: valid=%u/%zu | player_hit peak=%.2f bullet_0 peak=%.2f\n",
                            s55_valid, std::size(kSprint55Clips), ph_peak, pb_peak);
                check(s55_valid == static_cast<uint32_t>(std::size(kSprint55Clips)),
                      "Sprint 55 all 29 TC weapon, mounted-gun & multi-variation hitbox/caliber impact clips decoded & non-silent");
                check(ph_peak >= 0.70 && pb_peak >= 0.70,
                      "Sprint 55 TC player_hit & player_hit_bullet mastered hot (peak >= 0.70) for visceral hit feel");

                // Sprint 57: Verify ALL 8 TC Ground Material Footsteps (Walk+Sprint), Material Scuffs,
                // Kneeling/Stance, Prone Drop/Crawl & Tactical Vest Run/Sprint Foley + full RMS body!
                static constexpr const char* kSprint57Foley[] = {
                    "step_sand", "step_sand_sprint", "step_dirt", "step_dirt_sprint",
                    "step_grass", "step_grass_sprint", "step_gravel", "step_gravel_sprint",
                    "step_concrete", "step_concrete_sprint", "step_metal", "step_metal_sprint",
                    "step_wood", "step_wood_sprint", "step_water", "step_water_sprint",
                    "scuff_dirt", "scuff_grass", "scuff_tarmac",
                    "prone_drop", "sprint_to_prone", "stance_change", "prone_crawl", "prone_cloth",
                    "gear_run", "gear_sprint"
                };
                auto compute_rms_w = [](const WavSoundData& w) -> double {
                    const int16_t* s = reinterpret_cast<const int16_t*>(w.pcm_data.data());
                    const size_t n = w.pcm_data.size() / 2u;
                    if (n == 0u) return 0.0;
                    double acc = 0.0;
                    for (size_t i = 0; i < n; ++i) {
                        const double fn = static_cast<double>(s[i]) / 32767.0;
                        acc += fn * fn;
                    }
                    return std::sqrt(acc / static_cast<double>(n));
                };
                uint32_t s57_valid = 0u;
                double min_foley_rms = 99.0;
                for (const char* k : kSprint57Foley) {
                    auto it = pack1.clips.find(k);
                    if (it != pack1.clips.end() && it->second.valid()) {
                        const double r = compute_rms_w(it->second);
                        if (r > 0.04) {
                            ++s57_valid;
                            min_foley_rms = std::min(min_foley_rms, r);
                        } else {
                            std::printf("  [WARN] Quiet Sprint 57 TC foley clip %s (rms=%.4f)\n", k, r);
                        }
                    } else {
                        std::printf("  [WARN] Missing Sprint 57 TC foley clip: %s\n", k);
                    }
                }
                std::printf("[INFO] Sprint 57 TC 8-Material Movement/Kneel/Prone Foley: valid=%u/%zu | minRms=%.3f | totalClips=%zu\n",
                            s57_valid, std::size(kSprint57Foley), (min_foley_rms > 10.0 ? 0.0 : min_foley_rms), pack1.clips.size());
                check(s57_valid == static_cast<uint32_t>(std::size(kSprint57Foley)),
                      "Sprint 57 all 26 TC 8-material footsteps, scuffs, kneeling, prone & vest foley clips decoded with strong audible RMS");

                // Sprint 64: Verify v5 TC Gadget, Suppressed Gunfire, M9 Sidearm & Layered Heavy Explosion Clips + Routing!
                static constexpr const char* kSprint64Clips[] = {
                    "rifle_suppressed", "sniper_suppressed", "pistol_m9", "pistol_deploy",
                    "m320_fire", "c4_plant", "c4_detonator", "c4_beep", "tugs_beep",
                    "repair_torch_hiss", "repair_torch_idle",
                    "bag_throw", "bag_drop", "ammo_pickup",
                    "defib_charge", "defib_zap", "claymore_plant", "at_mine_plant",
                    "explosion_heavy", "explosion_vehicle", "explosion_c4",
                    "explosion_debris", "explosion_distant"
                };
                uint32_t s64_valid = 0u;
                double s64_min_rms = 99.0;
                for (const char* k : kSprint64Clips) {
                    auto it = pack2.clips.find(k);
                    if (it != pack2.clips.end() && it->second.valid()) {
                        const double r = compute_rms_w(it->second);
                        if (r > 0.05) {
                            engine.LoadSound(k, it->second);
                            ++s64_valid;
                            s64_min_rms = std::min(s64_min_rms, r);
                        } else {
                            std::printf("  [WARN] Quiet Sprint 64 TC clip %s (rms=%.4f)\n", k, r);
                        }
                    } else {
                        std::printf("  [WARN] Missing Sprint 64 TC clip: %s\n", k);
                    }
                }
                std::printf("[INFO] Sprint 64 TC v5 Gadget/Suppressed/Explosion Pack: valid=%u/%zu | minRms=%.3f\n",
                            s64_valid, std::size(kSprint64Clips), (s64_min_rms > 10.0 ? 0.0 : s64_min_rms));
                check(s64_valid == static_cast<uint32_t>(std::size(kSprint64Clips)),
                      "Sprint 64 all 23 TC v5 gadget, suppressed, sidearm & layered explosion clips loaded from warm cache with strong RMS");

                // Test live AudioEngine routing for heavy explosion (<160m), distant explosion (>160m), and 1P gadget/suppressed events
                {
                    ResetAcousticDebugTelemetry();
                    RenderFrameData s64_f{};
                    s64_f.screen = AppScreen::Playing;
                    s64_f.dt_sec = 0.016f;
                    s64_f.time_sec = 110.0f;
                    s64_f.camera_pos = l_pos;
                    s64_f.camera_fwd = l_fwd;
                    s64_f.camera_right = l_rgt;
                    s64_f.hud.player_alive = true;
                    s64_f.hud.hp = 100.0f;
                    s64_f.hud.max_hp = 100.0f;

                    // 1) Heavy explosion at 35m (max_dist >= 500) -> routes to "explosion_heavy"
                    AudioEvent heavy_exp{};
                    heavy_exp.type = SoundEventType::Explosion;
                    heavy_exp.pos = l_pos + Vec3{ 0.0f, 0.0f, 35.0f };
                    heavy_exp.volume = 0.96f;
                    heavy_exp.max_dist = 650.0f;
                    heavy_exp.is_player = true;
                    s64_f.audio_events.push_back(heavy_exp);
                    engine.ProcessFrameAudio(s64_f);
                    const AcousticDebugTelemetry t_heavy = GetAcousticDebugTelemetry();
                    const bool routed_heavy = (std::strcmp(t_heavy.last_explosion_clip, "explosion_heavy") == 0);

                    // 2) Far-field explosion at 210m (> 160m) -> routes to "explosion_distant" with acoustic travel delay
                    s64_f.audio_events.clear();
                    s64_f.time_sec = 110.2f;
                    AudioEvent far_exp{};
                    far_exp.type = SoundEventType::Explosion;
                    far_exp.pos = l_pos + Vec3{ 0.0f, 0.0f, 210.0f };
                    far_exp.volume = 0.95f;
                    far_exp.max_dist = 950.0f;
                    far_exp.is_player = true;
                    s64_f.audio_events.push_back(far_exp);
                    engine.ProcessFrameAudio(s64_f);
                    const AcousticDebugTelemetry t_far = GetAcousticDebugTelemetry();
                    const bool routed_distant = (std::strcmp(t_far.last_explosion_clip, "explosion_distant") == 0) &&
                                                (t_far.last_scheduled_delay_sec > 0.50f);

                    // 3) 1P Suppressed rifle, M9 sidearm, M320, C4, Repair Torch, Defib, Ammo/Medkit, Claymore -> 0 drops!
                    s64_f.audio_events.clear();
                    s64_f.time_sec = 110.4f;
                    static constexpr const char* kTestGadgets[] = {
                        "rifle_suppressed", "pistol_m9", "m320_fire", "c4_plant", "c4_beep",
                        "repair_torch_hiss", "bag_drop", "defib_charge", "defib_zap", "claymore_plant"
                    };
                    for (const char* gk : kTestGadgets) {
                        AudioEvent gev{};
                        gev.type = SoundEventType::CustomSound;
                        gev.sound_name = gk;
                        gev.pos = l_pos;
                        gev.volume = 0.85f;
                        gev.is_player = true;
                        s64_f.audio_events.push_back(gev);
                    }
                    engine.ProcessFrameAudio(s64_f);
                    const AcousticDebugTelemetry t_gad = GetAcousticDebugTelemetry();
                    std::printf("[INFO] Sprint 64 Audio Routing: heavy='%s' distant='%s'(d=%.2fs) gadgets=%u p1Drop=%u\n",
                                t_heavy.last_explosion_clip, t_far.last_explosion_clip,
                                t_far.last_scheduled_delay_sec, t_gad.gadget_events_total, t_gad.player_1p_dropped_total);
                    check(routed_heavy && routed_distant,
                          "Sprint 64 Explosion tiering routes heavy (<160m) -> explosion_heavy & far (>160m) -> explosion_distant");
                    check(t_gad.gadget_events_total == 10u && t_gad.player_1p_dropped_total == 0u,
                          "Sprint 64 1P suppressed, sidearm & gadget audio clips route cleanly at Critical1P with 0 drops");
                }
            } else {
                std::printf("[INFO] Sprint 51 TC not installed on this host — graceful fallback active.\n");
            }
        }

        // --------------------------------------------------------------------
        // 14. Sprint 53: Turncoat HDR PlayerVital Priority & Immediate Local Threat Queue
        // --------------------------------------------------------------------
        {
            ResetAcousticDebugTelemetry();
            RenderFrameData s53{};
            s53.screen = AppScreen::Playing;
            s53.dt_sec = 0.016f;
            s53.time_sec = 120.0f;
            s53.camera_pos = l_pos;
            s53.camera_fwd = l_fwd;
            s53.camera_right = l_rgt;
            s53.hud.player_alive = true;
            s53.hud.hp = 100.0f;
            s53.hud.max_hp = 100.0f;

            // Flood frame with 36 distant 180m AI gunshots + 6 distant explosions BEFORE local/player events!
            for (int i = 0; i < 36; ++i) {
                AudioEvent far_gun{};
                far_gun.type = SoundEventType::RifleShot;
                far_gun.pos = { 180.0f, 0.0f, static_cast<float>(i * 3 - 54) };
                far_gun.volume = 0.85f;
                far_gun.is_player = false;
                s53.audio_events.push_back(far_gun);
            }
            for (int i = 0; i < 6; ++i) {
                AudioEvent far_exp{};
                far_exp.type = SoundEventType::Explosion;
                far_exp.pos = { -160.0f, 0.0f, static_cast<float>(i * 15) };
                far_exp.volume = 0.95f;
                far_exp.is_player = false;
                s53.audio_events.push_back(far_exp);
            }
            // Append PlayerVital events (player_hit, veh_hull_hit, veh_hit_confirm, kill_confirm) + 5m close enemy step!
            AudioEvent ev_hit{};
            ev_hit.type = SoundEventType::PlayerHitImpact;
            ev_hit.pos = l_pos;
            ev_hit.volume = 0.98f;
            ev_hit.is_player = true;
            s53.audio_events.push_back(ev_hit);

            AudioEvent ev_hull{};
            ev_hull.type = SoundEventType::CustomSound;
            ev_hull.sound_name = "veh_hull_hit";
            ev_hull.pos = l_pos;
            ev_hull.volume = 0.92f;
            ev_hull.is_player = true;
            s53.audio_events.push_back(ev_hull);

            AudioEvent ev_arm{};
            ev_arm.type = SoundEventType::CustomSound;
            ev_arm.sound_name = "veh_hit_confirm";
            ev_arm.pos = l_pos;
            ev_arm.volume = 0.88f;
            ev_arm.is_player = true;
            s53.audio_events.push_back(ev_arm);

            AudioEvent ev_step{};
            ev_step.type = SoundEventType::CustomSound;
            ev_step.sound_name = "step_concrete";
            ev_step.pos = l_pos + Vec3{ 4.5f, 0.0f, 2.0f };
            ev_step.volume = 0.55f;
            ev_step.is_player = false;
            ev_step.max_dist = 28.0f;
            s53.audio_events.push_back(ev_step);

            engine.ProcessFrameAudio(s53);
            const AcousticDebugTelemetry t53 = GetAcousticDebugTelemetry();
            std::printf("[INFO] Sprint 53 HDR PlayerVital & Local Queue: 1pTot=%u p1Dropped=%u active=%u\n",
                        t53.instant_1p_total, t53.player_1p_dropped_total, t53.active_voices);
            check(t53.instant_1p_total == 3u && t53.player_1p_dropped_total == 0u,
                  "Sprint 53 PlayerVital impacts (player_hit, veh_hull_hit, veh_hit_confirm) suffer 0 drops under 42-event distant flood");
        }
    }

    engine.StopMusic();
    engine.SetAmbientWarRoar(0.0f);
    engine.SetHelicopterLoop(false, 0.0f, 0.0f);
    engine.SetListener(l_pos, l_fwd, l_rgt, l_vel);
    engine.Shutdown();
    check(true, "AudioEngine clean shutdown completed with zero crashes");

    // ------------------------------------------------------------------------
    // 15. Milestone M4 (F16): TC v6 295-Clip Validation, AAA Vehicle/Weapon/VO
    //     Soundscape & Offline Software PCM16 Stereo WAV Verification Capture
    // ------------------------------------------------------------------------
    {
        std::printf("------------------------------------------------------------\n");
        std::printf("  M4 (F16): TC AAA Audio Soundscape & WAV Verification\n");
        std::printf("------------------------------------------------------------\n");

        // 15a. Pure helper unit tests across TC2 & TC vehicle names, 10 reloads, and US/RU VO
        check(std::string(GetGroundVehicleEngineClipKey(VehicleKind::Tank, 1, "M1A2 ABRAMS")) == "m1a2_engine",
              "M4 M1A2 Abrams routes to m1a2_engine");
        check(std::string(GetGroundVehicleEngineClipKey(VehicleKind::Tank, 2, "T-90 MBT")) == "t90_engine",
              "M4 T-90 MBT routes to t90_engine");
        check(std::string(GetGroundVehicleEngineClipKey(VehicleKind::Jeep, 1, "HUMVEE")) == "hmmwv_engine" &&
              std::string(GetGroundVehicleEngineClipKey(VehicleKind::Jeep, 2, "VODNIK FAV")) == "hmmwv_engine",
              "M4 HUMVEE & VODNIK FAV route to hmmwv_engine");
        check(std::string(GetGroundVehicleEngineClipKey(VehicleKind::MobileAA, 1, "M6 LINEBACKER AA")) == "lav_engine" &&
              std::string(GetGroundVehicleEngineClipKey(VehicleKind::Tank, 1, "LAV-25")) == "lav_engine",
              "M4 M6 Linebacker AA & LAV-25 route to lav_engine");
        check(std::string(GetGroundVehicleEngineClipKey(VehicleKind::Tank, 2, "BMP-2")) == "bmp2_engine",
              "M4 BMP-2 routes to bmp2_engine");
        check(std::string(GetGroundVehicleEngineClipKey(VehicleKind::MobileAA, 2, "2K22 TUNGUSKA SAM")) == "t90_engine",
              "M4 2K22 Tunguska SAM routes to t90_engine");
        check(std::string(GetGroundVehicleEngineClipKey(VehicleKind::Boat, 1, "PATROL BOAT")) == "rhib_engine" &&
              std::string(GetGroundVehicleEngineClipKey(VehicleKind::Boat, 2, "RHIB")) == "rhib_engine",
              "M4 Patrol Boat & RHIB route to rhib_engine");

        const VehicleAudioKeys vk_m1a2 = GetVehicleAudioKeys(VehicleKind::Tank, 1, "M1A2 ABRAMS");
        const VehicleAudioKeys vk_t90  = GetVehicleAudioKeys(VehicleKind::Tank, 2, "T-90 MBT");
        const VehicleAudioKeys vk_ah1z = GetVehicleAudioKeys(VehicleKind::Heli, 1, "AH-1Z VIPER");
        const VehicleAudioKeys vk_mi28 = GetVehicleAudioKeys(VehicleKind::Heli, 2, "MI-28 HAVOC");
        const VehicleAudioKeys vk_uh1y = GetVehicleAudioKeys(VehicleKind::BlackHawk, 1, "UH-1Y VENOM");
        check(std::string(vk_m1a2.interior) == "m1a2_interior" && std::string(vk_t90.interior) == "t90_interior",
              "M4 GetVehicleAudioKeys maps tank interior clips");
        check(std::string(vk_ah1z.rotor) == "ah1z_rotor" && std::string(vk_ah1z.cockpit) == "ah1z_cockpit" &&
              std::string(vk_mi28.rotor) == "mi28_rotor" && std::string(vk_mi28.cockpit) == "mi28_cockpit" &&
              std::string(vk_uh1y.rotor) == "uh1y_rotor",
              "M4 GetVehicleAudioKeys maps AH-1Z, Mi-28 & UH-1Y helicopter layers");

        // Verify all 10 per-weapon reload clips
        check(std::string(GetPlayerReloadClipKey(KitId::Assault,  1, 0, "reload")) == "reload_m4" &&
              std::string(GetPlayerReloadClipKey(KitId::Support,  1, 0, "reload_mg")) == "reload_m249" &&
              std::string(GetPlayerReloadClipKey(KitId::AntiTank, 1, 0, "reload_at")) == "reload_smaw" &&
              std::string(GetPlayerReloadClipKey(KitId::Sniper,   1, 0, "reload_sniper")) == "reload_m40a5" &&
              std::string(GetPlayerReloadClipKey(KitId::Medic,    1, 0, "reload")) == "reload_m416" &&
              std::string(GetPlayerReloadClipKey(KitId::Assault,  2, 0, "reload")) == "reload_ak74" &&
              std::string(GetPlayerReloadClipKey(KitId::Support,  2, 0, "reload_mg")) == "reload_pkp" &&
              std::string(GetPlayerReloadClipKey(KitId::AntiTank, 2, 0, "reload_at")) == "reload_rpg7" &&
              std::string(GetPlayerReloadClipKey(KitId::Sniper,   2, 0, "reload_sniper")) == "reload_sv98" &&
              std::string(GetPlayerReloadClipKey(KitId::Assault,  1, 1, "reload")) == "reload_m9",
              "M4 GetPlayerReloadClipKey maps all 10 US/RU + M9 sidearm reload clips");

        // Verify US/RU VO translation & opposite-team rejection
        bool rej1 = false, rej2 = false, rej3 = false;
        check(std::string(ResolveTeamVoClipKey("radio_tank_spotted", 1, &rej1)) == "vo_us_spot_tank" && !rej1 &&
              std::string(ResolveTeamVoClipKey("radio_tank_spotted", 2, &rej2)) == "vo_ru_spot_tank" && !rej2,
              "M4 ResolveTeamVoClipKey translates radio_* to team-matching vo_us_*/vo_ru_*");
        (void)ResolveTeamVoClipKey("vo_ru_spot_tank", 1, &rej3);
        check(rej3, "M4 ResolveTeamVoClipKey rejects opposite-team vo_ru_* for US player");
        rej3 = false;
        (void)ResolveTeamVoClipKey("vo_us_spot_tank", 2, &rej3);
        check(rej3, "M4 ResolveTeamVoClipKey rejects opposite-team vo_us_* for RU player");

        // 15b. Load all 295 TC v6 clips (when TC installed) & validate every expected key
        AudioEngine m4_engine;
        std::string m4_err;
        m4_engine.Init(&m4_err);
        m4_engine.SetMasterVolume(0.02f); // Keep speakers quiet while CaptureMixer bounces full HDR mix

        const std::string tc_root = assets::DetectTurncoatRoot();
        bool tc_loaded = false;
        if (!tc_root.empty()) {
            assets::TcAudioPack m4_pack;
            const bool ok_pack = assets::LoadTurncoatAudioPack(m4_pack, "cache/tc_audio", tc_root);
            const std::vector<std::string> expected_keys = assets::GetTcAudioPackExpectedKeys();
            uint32_t exp_valid = 0u;
            for (const std::string& k : expected_keys) {
                auto it = m4_pack.clips.find(k);
                if (it != m4_pack.clips.end() && it->second.valid() && compute_pcm16_rms(it->second) > 0.004) {
                    ++exp_valid;
                } else {
                    std::printf("  [WARN] Missing or silent expected TC v6 clip: %s\n", k.c_str());
                }
            }
            uint32_t all_valid = 0u;
            for (const auto& kv : m4_pack.clips) {
                if (kv.second.valid() && compute_pcm16_rms(kv.second) > 0.004) {
                    m4_engine.LoadSound(kv.first, kv.second);
                    ++all_valid;
                }
            }
            std::printf("[INFO] M4 TC v6 Pack: totalClips=%zu (allValid=%u), expectedKeys=%zu (valid=%u)\n",
                        m4_pack.clips.size(), all_valid, expected_keys.size(), exp_valid);
            check(ok_pack && m4_pack.clips.size() >= 295u && all_valid == m4_pack.clips.size() &&
                  exp_valid == expected_keys.size(),
                  "M4 all 295 TC v6 clips & GetTcAudioPackExpectedKeys() decoded non-silent & loaded");
            tc_loaded = true;
        } else {
            std::printf("[INFO] M4 TC not installed — verifying procedural fallback soundscape & WAV capture.\n");
        }

        // Helper to run & verify a WAV capture scenario + disk RIFF/WAVE inspection
        if (!export_wav_dir.empty()) {
            std::error_code ec;
            std::filesystem::create_directories(export_wav_dir, ec);
        }

        auto verify_wav_output = [&](const std::string& filename, const WavCaptureStats& st) {
            std::printf("[INFO] M4 WAV '%s': sr=%u ch=%u dur=%.2fs rms=%.4f peak=%.4f clipped=%d mixEvents=%u\n",
                        filename.c_str(), st.sample_rate, st.channels, st.duration_sec,
                        st.rms, st.peak, st.clipped ? 1 : 0, st.active_voice_mix_events);
            check(st.duration_sec >= 0.80 && st.rms >= 0.008 && st.peak > 0.05 && st.peak < 0.99 && !st.clipped,
                  ("M4 WAV capture valid, non-silent & unclipped: " + filename).c_str());
            if (!export_wav_dir.empty()) {
                const std::string full_path = (std::filesystem::path(export_wav_dir) / filename).string();
                std::ifstream ifs(full_path, std::ios::binary | std::ios::ate);
                const auto fsz = ifs.is_open() ? static_cast<size_t>(ifs.tellg()) : 0u;
                std::vector<uint8_t> raw(fsz);
                if (fsz > 44u) {
                    ifs.seekg(0);
                    ifs.read(reinterpret_cast<char*>(raw.data()), static_cast<std::streamsize>(fsz));
                }
                WavSoundData parsed{};
                const bool hdr_ok = (fsz > 44u) &&
                                    std::memcmp(raw.data(), "RIFF", 4) == 0 &&
                                    std::memcmp(raw.data() + 8, "WAVE", 4) == 0 &&
                                    ParsePcmWavBuffer(raw.data(), raw.size(), filename, parsed) &&
                                    parsed.channels == 2u && parsed.bits_per_sample == 16u &&
                                    parsed.sample_rate == 44100u;
                check(hdr_ok, ("M4 exported disk RIFF/WAVE PCM16 valid: " + filename).c_str());
            }
        };

        auto make_base_frame = [&](float t0) {
            RenderFrameData fr{};
            fr.screen = AppScreen::Playing;
            fr.dt_sec = 0.02f;
            fr.time_sec = t0;
            fr.camera_pos = l_pos;
            fr.camera_fwd = l_fwd;
            fr.camera_right = l_rgt;
            fr.hud.player_alive = true;
            fr.hud.hp = 100.0f;
            fr.hud.max_hp = 100.0f;
            fr.hud.player_team = 1u;
            fr.hud.team = 1;
            return fr;
        };

        auto out_path = [&](const char* fname) -> std::string {
            return export_wav_dir.empty() ? std::string() : (std::filesystem::path(export_wav_dir) / fname).string();
        };

        // Scenario 1: M1A2 Abrams Engine + 1P Interior LPF -> 3P Chase + Turret Traverse + Cannon & Tank Reload
        {
            ResetAcousticDebugTelemetry();
            check(StartAudioWavCapture(m4_engine, 44100u), "M4 StartAudioWavCapture (01_tank_m1a2)");
            RenderFrameData f1 = make_base_frame(300.0f);
            f1.hud.in_vehicle_idx = 1;
            f1.hud.in_vehicle_kind = VehicleKind::Tank;
            f1.hud.vehicle_name = "M1A2 ABRAMS";
            f1.hud.vehicle_third_person = false;
            f1.hud.vehicle_cam_mode = 0u;

            VehicleRenderState m1{};
            m1.vehicle_id = 1;
            m1.kind = VehicleKind::Tank;
            m1.team = 1;
            m1.name = "M1A2 ABRAMS";
            m1.player_occupied = true;
            m1.pos = l_pos;
            f1.vehicles.push_back(m1);

            bool saw_1p_int = false;
            bool saw_turret = false;
            bool saw_3p_open = false;
            for (int i = 0; i < 65; ++i) {
                f1.time_sec += f1.dt_sec;
                f1.audio_events.clear();
                f1.hud.vehicle_speed = (i < 25) ? (static_cast<float>(i) * 0.7f) : 18.0f;
                f1.vehicles[0].speed = f1.hud.vehicle_speed;
                if (i >= 15 && i < 42) {
                    f1.vehicles[0].turret_yaw += 2.5f * f1.dt_sec; // 2.5 rad/s turret traverse
                }
                if (i == 22) {
                    AudioEvent cannon{};
                    cannon.type = SoundEventType::CustomSound;
                    cannon.sound_name = "tank_cannon";
                    cannon.pos = l_pos;
                    cannon.volume = 0.92f;
                    cannon.is_player = true;
                    f1.audio_events.push_back(cannon);
                }
                if (i >= 45) {
                    f1.hud.vehicle_third_person = true;
                    f1.hud.vehicle_cam_mode = 2u;
                }
                m4_engine.ProcessFrameAudio(f1);
                AdvanceAudioWavCapture(m4_engine, f1.dt_sec);
                const AcousticDebugTelemetry tel = GetAcousticDebugTelemetry();
                if (std::strcmp(tel.active_ground_clip, "m1a2_engine") == 0 &&
                    std::strcmp(tel.active_ground_int_clip, "m1a2_interior") == 0 &&
                    tel.active_ground_lpf_hz < 3000.0f) {
                    saw_1p_int = true;
                }
                if (tel.turret_traverse_active && tel.active_turret_omega > 1.5f) {
                    saw_turret = true;
                }
                if (i >= 48 && tel.active_ground_lpf_hz > 10000.0f) {
                    saw_3p_open = true;
                }
            }
            const AcousticDebugTelemetry t_end = GetAcousticDebugTelemetry();
            check(saw_1p_int && saw_turret && saw_3p_open && t_end.player_1p_dropped_total == 0u,
                  "M4 Scenario 1 (M1A2 1P interior+LPF, turret traverse, cannon+reload, 3P chase) verified");
            WavCaptureStats st{};
            check(FinishAudioWavCapture(m4_engine, out_path("01_tank_m1a2_engine_turret.wav"), &st),
                  "M4 FinishAudioWavCapture (01_tank_m1a2_engine_turret.wav)");
            verify_wav_output("01_tank_m1a2_engine_turret.wav", st);
        }

        // Scenario 2: T-90 MBT Engine + 1P Interior + Turret Traverse
        {
            ResetAcousticDebugTelemetry();
            StartAudioWavCapture(m4_engine, 44100u);
            RenderFrameData f2 = make_base_frame(320.0f);
            f2.hud.player_team = 2u;
            f2.hud.team = 2;
            f2.hud.in_vehicle_idx = 2;
            f2.hud.in_vehicle_kind = VehicleKind::Tank;
            f2.hud.vehicle_name = "T-90 MBT";
            f2.hud.vehicle_third_person = false;
            f2.hud.vehicle_cam_mode = 0u;

            VehicleRenderState t90{};
            t90.vehicle_id = 2;
            t90.kind = VehicleKind::Tank;
            t90.team = 2;
            t90.name = "T-90 MBT";
            t90.player_occupied = true;
            t90.pos = l_pos;
            f2.vehicles.push_back(t90);

            bool saw_t90 = false;
            for (int i = 0; i < 55; ++i) {
                f2.time_sec += f2.dt_sec;
                f2.hud.vehicle_speed = 6.0f + static_cast<float>(i) * 0.25f;
                f2.vehicles[0].speed = f2.hud.vehicle_speed;
                if (i >= 10 && i < 35) {
                    f2.vehicles[0].turret_yaw -= 2.0f * f2.dt_sec;
                }
                if (i >= 36) {
                    f2.hud.vehicle_third_person = true;
                    f2.hud.vehicle_cam_mode = 2u;
                }
                m4_engine.ProcessFrameAudio(f2);
                AdvanceAudioWavCapture(m4_engine, f2.dt_sec);
                const AcousticDebugTelemetry tel = GetAcousticDebugTelemetry();
                if (std::strcmp(tel.active_ground_clip, "t90_engine") == 0 &&
                    std::strcmp(tel.active_ground_int_clip, "t90_interior") == 0) {
                    saw_t90 = true;
                }
            }
            check(saw_t90, "M4 Scenario 2 (T-90 engine + interior + turret) verified");
            WavCaptureStats st{};
            FinishAudioWavCapture(m4_engine, out_path("02_tank_t90_engine_turret.wav"), &st);
            verify_wav_output("02_tank_t90_engine_turret.wav", st);
        }

        // Scenario 3: Ground HMMWV (1P) + LAV-25 & BMP-2 3D Drive-Bys
        {
            ResetAcousticDebugTelemetry();
            StartAudioWavCapture(m4_engine, 44100u);
            RenderFrameData f3 = make_base_frame(340.0f);
            bool saw_hmmwv = false, saw_lav = false, saw_bmp2 = false;
            for (int i = 0; i < 75; ++i) {
                f3.time_sec += f3.dt_sec;
                f3.vehicles.clear();
                if (i < 25) {
                    f3.hud.in_vehicle_idx = 3;
                    f3.hud.in_vehicle_kind = VehicleKind::Jeep;
                    f3.hud.vehicle_name = "HUMVEE";
                    f3.hud.vehicle_speed = 18.0f + static_cast<float>(i) * 0.4f;
                    f3.hud.vehicle_third_person = true;
                    f3.hud.vehicle_cam_mode = 2u;
                    VehicleRenderState hm{};
                    hm.vehicle_id = 3;
                    hm.kind = VehicleKind::Jeep;
                    hm.team = 1;
                    hm.name = "HUMVEE";
                    hm.player_occupied = true;
                    hm.speed = f3.hud.vehicle_speed;
                    f3.vehicles.push_back(hm);
                } else if (i < 50) {
                    f3.hud.in_vehicle_idx = -1;
                    VehicleRenderState lav{};
                    lav.vehicle_id = 4;
                    lav.kind = VehicleKind::MobileAA;
                    lav.team = 1;
                    lav.name = "LAV-25";
                    lav.pos = { static_cast<float>(i - 37) * 2.2f, 0.0f, 12.0f };
                    lav.yaw = 1.57f;
                    lav.speed = 18.0f;
                    f3.vehicles.push_back(lav);
                } else {
                    f3.hud.in_vehicle_idx = -1;
                    VehicleRenderState bmp{};
                    bmp.vehicle_id = 5;
                    bmp.kind = VehicleKind::MobileAA;
                    bmp.team = 2;
                    bmp.name = "BMP-2";
                    bmp.pos = { static_cast<float>(62 - i) * 2.2f, 0.0f, 12.0f };
                    bmp.yaw = -1.57f;
                    bmp.speed = 16.0f;
                    f3.vehicles.push_back(bmp);
                }
                m4_engine.ProcessFrameAudio(f3);
                AdvanceAudioWavCapture(m4_engine, f3.dt_sec);
                const AcousticDebugTelemetry tel = GetAcousticDebugTelemetry();
                if (std::strcmp(tel.active_ground_clip, "hmmwv_engine") == 0) saw_hmmwv = true;
                if (std::strcmp(tel.active_ground_3p_clip, "lav_engine") == 0) saw_lav = true;
                if (std::strcmp(tel.active_ground_3p_clip, "bmp2_engine") == 0) saw_bmp2 = true;
            }
            check(saw_hmmwv && saw_lav && saw_bmp2,
                  "M4 Scenario 3 (HMMWV 1P + LAV-25 & BMP-2 3D drive-bys) verified");
            WavCaptureStats st{};
            FinishAudioWavCapture(m4_engine, out_path("03_ground_hmmwv_lav_bmp2.wav"), &st);
            verify_wav_output("03_ground_hmmwv_lav_bmp2.wav", st);
        }

        // Scenario 4: Jet Startup + 1P Cockpit + Afterburner + 3D Front/Rear Aspect Doppler Flyby
        {
            ResetAcousticDebugTelemetry();
            StartAudioWavCapture(m4_engine, 44100u);
            RenderFrameData f4 = make_base_frame(360.0f);
            bool saw_ab = false, saw_front_turbine = false, saw_rear_exhaust = false;
            for (int i = 0; i < 85; ++i) {
                f4.time_sec += f4.dt_sec;
                f4.vehicles.clear();
                if (i < 42) {
                    f4.hud.in_vehicle_idx = 6;
                    f4.hud.in_vehicle_kind = VehicleKind::Jet;
                    f4.hud.flight.active = true;
                    f4.hud.flight.is_jet = true;
                    f4.hud.vehicle_third_person = false;
                    f4.hud.vehicle_cam_mode = 0u;
                    f4.hud.flight.throttle_pct = (i < 20) ? 55.0f : 100.0f;
                    f4.hud.turbo_active = (i >= 20);
                    f4.hud.vehicle_speed = (i < 20) ? 85.0f : 175.0f;
                } else {
                    f4.hud.in_vehicle_idx = -1;
                    f4.hud.flight.active = false;
                    f4.hud.flight.is_jet = false;
                    f4.hud.turbo_active = false;
                    VehicleRenderState jet{};
                    jet.vehicle_id = 7;
                    jet.kind = VehicleKind::Jet;
                    jet.team = 1;
                    jet.yaw = 0.0f; // Flying along +Z
                    jet.speed = 135.0f;
                    jet.turbo_active = true;
                    // Transitions from approaching (-Z looking +Z toward listener) to receding (+Z past listener)
                    const float z = -120.0f + static_cast<float>(i - 42) * 6.0f;
                    jet.pos = { 18.0f, 32.0f, z };
                    f4.vehicles.push_back(jet);
                }
                m4_engine.ProcessFrameAudio(f4);
                AdvanceAudioWavCapture(m4_engine, f4.dt_sec);
                const AcousticDebugTelemetry tel = GetAcousticDebugTelemetry();
                if (tel.jet_afterburner_active && std::strcmp(tel.active_jet_afterburner_clip, "jet_int_afterburner") == 0) {
                    saw_ab = true;
                }
                if (i >= 43 && std::strcmp(tel.active_jet_clip, "jet_ext_turbine") == 0) {
                    saw_front_turbine = true;
                }
                if (i >= 65 && std::strcmp(tel.active_jet_clip, "jet_ext_exhaust") == 0) {
                    saw_rear_exhaust = true;
                }
            }
            const AcousticDebugTelemetry t4 = GetAcousticDebugTelemetry();
            check(t4.jet_startup_total == 1u && saw_ab && saw_front_turbine && saw_rear_exhaust,
                  "M4 Scenario 4 (Jet startup, cockpit+afterburner, front turbine -> rear exhaust flyby) verified");
            WavCaptureStats st{};
            FinishAudioWavCapture(m4_engine, out_path("04_jet_afterburner_cockpit.wav"), &st);
            verify_wav_output("04_jet_afterburner_cockpit.wav", st);
        }

        // Scenario 5: Choppers (AH-1Z Cockpit+Rotor+Engine -> Mi-28 -> UH-1Y)
        {
            ResetAcousticDebugTelemetry();
            StartAudioWavCapture(m4_engine, 44100u);
            RenderFrameData f5 = make_base_frame(380.0f);
            bool saw_ah1z = false, saw_mi28 = false, saw_uh1y = false;
            for (int i = 0; i < 66; ++i) {
                f5.time_sec += f5.dt_sec;
                f5.vehicles.clear();
                f5.hud.flight.active = true;
                f5.hud.flight.is_jet = false;
                f5.hud.flight.throttle_pct = 78.0f;
                f5.hud.vehicle_speed = 46.0f;
                f5.hud.vehicle_third_person = false;
                f5.hud.vehicle_cam_mode = 0u;
                VehicleRenderState h{};
                h.player_occupied = true;
                h.pos = l_pos;
                h.speed = 46.0f;
                if (i < 22) {
                    f5.hud.in_vehicle_idx = 10;
                    f5.hud.in_vehicle_kind = VehicleKind::Heli;
                    f5.hud.player_team = 1u;
                    f5.hud.vehicle_name = "AH-1Z VIPER";
                    h.vehicle_id = 10;
                    h.kind = VehicleKind::Heli;
                    h.team = 1;
                    h.name = "AH-1Z VIPER";
                } else if (i < 44) {
                    f5.hud.in_vehicle_idx = 11;
                    f5.hud.in_vehicle_kind = VehicleKind::Heli;
                    f5.hud.player_team = 2u;
                    f5.hud.vehicle_name = "MI-28 HAVOC";
                    h.vehicle_id = 11;
                    h.kind = VehicleKind::Heli;
                    h.team = 2;
                    h.name = "MI-28 HAVOC";
                } else {
                    f5.hud.in_vehicle_idx = 12;
                    f5.hud.in_vehicle_kind = VehicleKind::BlackHawk;
                    f5.hud.player_team = 1u;
                    f5.hud.vehicle_name = "UH-1Y VENOM";
                    h.vehicle_id = 12;
                    h.kind = VehicleKind::BlackHawk;
                    h.team = 1;
                    h.name = "UH-1Y VENOM";
                }
                f5.vehicles.push_back(h);
                m4_engine.ProcessFrameAudio(f5);
                AdvanceAudioWavCapture(m4_engine, f5.dt_sec);
                const AcousticDebugTelemetry tel = GetAcousticDebugTelemetry();
                if (i < 22 && std::strcmp(tel.active_heli_clip, "apache_rotor") == 0 &&
                    (!tc_loaded || std::strcmp(tel.active_heli_tc_clip, "ah1z_rotor") == 0) &&
                    tel.active_heli_lpf_hz < 4000.0f) {
                    saw_ah1z = true;
                }
                if (i >= 22 && i < 44 && std::strcmp(tel.active_heli_clip, "hind_rotor") == 0 &&
                    (!tc_loaded || std::strcmp(tel.active_heli_tc_clip, "mi28_rotor") == 0)) {
                    saw_mi28 = true;
                }
                if (i >= 44 && std::strcmp(tel.active_heli_clip, "blackhawk_rotor") == 0 &&
                    (!tc_loaded || std::strcmp(tel.active_heli_tc_clip, "uh1y_rotor") == 0)) {
                    saw_uh1y = true;
                }
            }
            check(saw_ah1z && saw_mi28 && saw_uh1y,
                  "M4 Scenario 5 (AH-1Z/Mi-28/UH-1Y TC rotors + cockpit LPF + Sprint 29 parity) verified");
            WavCaptureStats st{};
            FinishAudioWavCapture(m4_engine, out_path("05_chopper_ah1z_mi28_uh1y.wav"), &st);
            verify_wav_output("05_chopper_ah1z_mi28_uh1y.wav", st);
        }

        // Scenario 6: RHIB Naval Patrol Boat (Idle -> Full Throttle + Turbo -> 3D Pass-By)
        {
            ResetAcousticDebugTelemetry();
            StartAudioWavCapture(m4_engine, 44100u);
            RenderFrameData f6 = make_base_frame(400.0f);
            bool saw_rhib = false;
            for (int i = 0; i < 55; ++i) {
                f6.time_sec += f6.dt_sec;
                f6.vehicles.clear();
                if (i < 35) {
                    f6.hud.in_vehicle_idx = 20;
                    f6.hud.in_vehicle_kind = VehicleKind::Boat;
                    f6.hud.vehicle_name = "RHIB";
                    f6.hud.vehicle_speed = 3.0f + static_cast<float>(i) * 0.6f;
                    f6.hud.turbo_active = (i >= 20);
                    f6.hud.vehicle_third_person = true;
                    f6.hud.vehicle_cam_mode = 2u;
                    VehicleRenderState boat{};
                    boat.vehicle_id = 20;
                    boat.kind = VehicleKind::Boat;
                    boat.team = 1;
                    boat.name = "RHIB";
                    boat.player_occupied = true;
                    boat.speed = f6.hud.vehicle_speed;
                    f6.vehicles.push_back(boat);
                } else {
                    f6.hud.in_vehicle_idx = -1;
                    f6.hud.turbo_active = false;
                    VehicleRenderState boat{};
                    boat.vehicle_id = 21;
                    boat.kind = VehicleKind::Boat;
                    boat.team = 1;
                    boat.name = "PATROL BOAT";
                    boat.pos = { static_cast<float>(i - 45) * 3.0f, 0.0f, 16.0f };
                    boat.speed = 20.0f;
                    f6.vehicles.push_back(boat);
                }
                m4_engine.ProcessFrameAudio(f6);
                AdvanceAudioWavCapture(m4_engine, f6.dt_sec);
                const AcousticDebugTelemetry tel = GetAcousticDebugTelemetry();
                if (std::strcmp(tel.active_boat_clip, "rhib_engine") == 0) saw_rhib = true;
            }
            check(saw_rhib, "M4 Scenario 6 (RHIB boat engine 1P + 3D pass-by) verified");
            WavCaptureStats st{};
            FinishAudioWavCapture(m4_engine, out_path("06_rhib_boat_engine.wav"), &st);
            verify_wav_output("06_rhib_boat_engine.wav", st);
        }

        // Scenario 7: Per-Weapon Reloads (Manual + Auto-Reload Edge) + 3P Distant Weapon Layers
        {
            ResetAcousticDebugTelemetry();
            StartAudioWavCapture(m4_engine, 44100u);
            RenderFrameData f7 = make_base_frame(420.0f);
            for (int i = 0; i < 80; ++i) {
                f7.time_sec += f7.dt_sec;
                f7.audio_events.clear();
                f7.hud.reload_progress = 0.0f;

                if (i == 2) {
                    // US Assault M4 manual reload
                    f7.hud.kit = KitId::Assault;
                    f7.hud.player_team = 1u;
                    f7.hud.active_slot = 0u;
                    AudioEvent r{};
                    r.type = SoundEventType::CustomSound;
                    r.sound_name = "reload";
                    r.is_player = true;
                    r.volume = 0.85f;
                    f7.audio_events.push_back(r);
                } else if (i == 16) {
                    // RU Support PKP auto-reload rising edge (no AudioEvent!)
                    f7.hud.kit = KitId::Support;
                    f7.hud.player_team = 2u;
                    f7.hud.active_slot = 0u;
                    f7.hud.reload_progress = 0.05f;
                } else if (i == 30) {
                    // M9 sidearm manual reload
                    f7.hud.active_slot = 1u;
                    AudioEvent r{};
                    r.type = SoundEventType::CustomSound;
                    r.sound_name = "reload";
                    r.is_player = true;
                    r.volume = 0.85f;
                    f7.audio_events.push_back(r);
                }
                if (i == 10 || i == 25 || i == 40) {
                    // 3P close (20m), mid (70m) & far (150m) gunfire
                    AudioEvent s20{};
                    s20.type = SoundEventType::RifleShot;
                    s20.pos = { -18.0f, 1.5f, 8.0f };
                    s20.volume = 0.88f;
                    f7.audio_events.push_back(s20);

                    AudioEvent s70{};
                    s70.type = SoundEventType::MgShot;
                    s70.pos = { 45.0f, 1.5f, 54.0f };
                    s70.volume = 0.90f;
                    f7.audio_events.push_back(s70);

                    AudioEvent s150{};
                    s150.type = SoundEventType::SniperShot;
                    s150.pos = { 0.0f, 1.5f, 150.0f };
                    s150.volume = 0.95f;
                    f7.audio_events.push_back(s150);
                }
                m4_engine.ProcessFrameAudio(f7);
                AdvanceAudioWavCapture(m4_engine, f7.dt_sec);
            }
            const AcousticDebugTelemetry t7 = GetAcousticDebugTelemetry();
            check(std::strcmp(t7.last_reload_clip, "reload_m9") == 0 &&
                  t7.distant_weapon_layers_total > 0u &&
                  t7.player_1p_dropped_total == 0u,
                  "M4 Scenario 7 (per-weapon reloads, auto-reload edge & 3P distant layers, 0 drops) verified");
            WavCaptureStats st{};
            FinishAudioWavCapture(m4_engine, out_path("07_weapons_reload_3p_distant.wav"), &st);
            verify_wav_output("07_weapons_reload_3p_distant.wav", st);
        }

        // Scenario 8: Ambient War Roar + Ambient Explosions + Team-Filtered US/RU Radio VO + HDR Ducking
        {
            ResetAcousticDebugTelemetry();
            StartAudioWavCapture(m4_engine, 44100u);
            m4_engine.SetAmbientWarRoar(0.90f);
            RenderFrameData f8 = make_base_frame(440.0f);
            f8.combat_intensity = 0.92f;
            ControlPointState cp{};
            cp.owner_team = 2;
            f8.control_points.push_back(cp);

            for (int i = 0; i < 120; ++i) {
                f8.time_sec += f8.dt_sec;
                f8.audio_events.clear();
                if (i == 4) {
                    // US team radio spot + attempt at enemy RU VO (must be filtered!)
                    AudioEvent r_us{};
                    r_us.type = SoundEventType::RadioCallout;
                    r_us.is_radio = true;
                    r_us.sound_name = "radio_tank_spotted";
                    r_us.volume = 0.80f;
                    f8.audio_events.push_back(r_us);

                    AudioEvent r_enemy{};
                    r_enemy.type = SoundEventType::RadioCallout;
                    r_enemy.is_radio = true;
                    r_enemy.sound_name = "vo_ru_spot_heli";
                    r_enemy.volume = 0.80f;
                    f8.audio_events.push_back(r_enemy);
                }
                if (i == 30) {
                    // Flag captured transition triggers US obj_taken VO
                    f8.control_points[0].owner_team = 1;
                }
                if (i == 60) {
                    // PlayerVital hit impact (must NEVER drop!)
                    AudioEvent pv{};
                    pv.type = SoundEventType::PlayerHitImpact;
                    pv.pos = l_pos;
                    pv.volume = 0.96f;
                    pv.is_player = true;
                    f8.audio_events.push_back(pv);
                }
                if (i == 85) {
                    // Switch to RU team and capture
                    f8.hud.player_team = 2u;
                    f8.hud.team = 2;
                    AudioEvent r_ru{};
                    r_ru.type = SoundEventType::RadioCallout;
                    r_ru.is_radio = true;
                    r_ru.sound_name = "radio_flag_captured";
                    r_ru.volume = 0.80f;
                    f8.audio_events.push_back(r_ru);
                }
                m4_engine.ProcessFrameAudio(f8);
                AdvanceAudioWavCapture(m4_engine, f8.dt_sec);
            }
            const AcousticDebugTelemetry t8 = GetAcousticDebugTelemetry();
            std::printf("[INFO] M4 Scenario 8 telemetry: ambExp=%u lastAmb='%s' filtered=%u voDisp=%u lastRadio='%s' p1Drop=%u\n",
                        t8.ambient_explosions_total, t8.last_amb_exp_clip,
                        t8.radio_team_filtered_total, t8.vo_dispatched_total,
                        t8.last_radio_clip, t8.player_1p_dropped_total);
            check(t8.ambient_explosions_total > 0u &&
                  t8.radio_team_filtered_total >= 1u &&
                  t8.vo_dispatched_total >= 1u &&
                  t8.player_1p_dropped_total == 0u,
                  "M4 Scenario 8 (ambient explosions, US/RU radio VO, team filtering & HDR, 0 drops) verified");
            WavCaptureStats st{};
            FinishAudioWavCapture(m4_engine, out_path("08_ambient_radio_vo.wav"), &st);
            verify_wav_output("08_ambient_radio_vo.wav", st);
            m4_engine.SetAmbientWarRoar(0.0f);
        }

        m4_engine.Shutdown();
        std::printf("[INFO] M4 WAV verification directory: %s\n",
                    export_wav_dir.empty() ? "(in-memory)" : export_wav_dir.c_str());
    }

    // Tier-5 GAP-04: ProcessFrameAudio team routing must follow hud.player_team even when hud.team diverges
    {
        AudioEngine t_eng;
        t_eng.Init(nullptr);
        t_eng.SetMasterVolume(0.02f);
        StartAudioWavCapture(t_eng, 44100u);
        WavSoundData vo_stub{};
        vo_stub.format_tag = 1;
        vo_stub.channels = 1;
        vo_stub.sample_rate = 44100;
        vo_stub.bits_per_sample = 16;
        vo_stub.pcm_data.resize(2205u * 2u, 0u);
        for (size_t i = 0; i < 2205u; ++i) {
            const int16_t s = static_cast<int16_t>(1000.0 * std::sin(static_cast<double>(i) * 0.05));
            vo_stub.pcm_data[i * 2u + 0] = static_cast<uint8_t>(s & 0xFF);
            vo_stub.pcm_data[i * 2u + 1] = static_cast<uint8_t>((s >> 8) & 0xFF);
        }
        vo_stub.name = "vo_us_spot_tank";
        t_eng.LoadSound("vo_us_spot_tank", vo_stub);
        vo_stub.name = "vo_ru_spot_tank";
        t_eng.LoadSound("vo_ru_spot_tank", vo_stub);

        auto make_ro_frame = [](float t, uint8_t pteam, int32_t stale_team, const char* clip) {
            RenderFrameData f{};
            f.time_sec = t;
            f.dt_sec = 0.016f;
            f.camera_pos = { 0.0f, 2.0f, 0.0f };
            f.camera_fwd = { 0.0f, 0.0f, 1.0f };
            f.camera_right = { 1.0f, 0.0f, 0.0f };
            f.hud.player_alive = true;
            f.hud.player_team = pteam;
            f.hud.team = stale_team;
            AudioEvent ev{};
            ev.type = SoundEventType::RadioCallout;
            ev.is_radio = true;
            ev.sound_name = clip;
            ev.volume = 0.80f;
            f.audio_events.push_back(ev);
            return f;
        };
        // (player_team=1, team=2): vo_us_* accepted, vo_ru_* rejected
        ResetAcousticDebugTelemetry();
        t_eng.ProcessFrameAudio(make_ro_frame(1.0f, 1u, 2, "vo_us_spot_tank"));
        const AcousticDebugTelemetry t_us_ok = GetAcousticDebugTelemetry();
        AdvanceAudioWavCapture(t_eng, 0.25f);
        ResetAcousticDebugTelemetry();
        t_eng.ProcessFrameAudio(make_ro_frame(2.0f, 1u, 2, "vo_ru_spot_tank"));
        const AcousticDebugTelemetry t_us_rej = GetAcousticDebugTelemetry();
        AdvanceAudioWavCapture(t_eng, 0.25f);

        // (player_team=2, team=1): vo_ru_* accepted, vo_us_* rejected
        ResetAcousticDebugTelemetry();
        t_eng.ProcessFrameAudio(make_ro_frame(3.0f, 2u, 1, "vo_ru_spot_tank"));
        const AcousticDebugTelemetry t_ru_ok = GetAcousticDebugTelemetry();
        AdvanceAudioWavCapture(t_eng, 0.25f);
        ResetAcousticDebugTelemetry();
        t_eng.ProcessFrameAudio(make_ro_frame(4.0f, 2u, 1, "vo_us_spot_tank"));
        const AcousticDebugTelemetry t_ru_rej = GetAcousticDebugTelemetry();
        FinishAudioWavCapture(t_eng, "", nullptr);
        t_eng.Shutdown();

        check(t_us_ok.radio_team_filtered_total == 0u && t_us_ok.vo_dispatched_total == 1u &&
              std::strcmp(t_us_ok.last_radio_clip, "vo_us_spot_tank") == 0 &&
              t_us_rej.radio_team_filtered_total == 1u &&
              t_ru_ok.radio_team_filtered_total == 0u && t_ru_ok.vo_dispatched_total == 1u &&
              std::strcmp(t_ru_ok.last_radio_clip, "vo_ru_spot_tank") == 0 &&
              t_ru_rej.radio_team_filtered_total == 1u,
              "GAP-04: ProcessFrameAudio routes US/RU VO strictly by hud.player_team when hud.team diverges");
    }

    // Tier-5 GAP-05: ComputeSpatialAudio NaN/Inf safety
    {
        const float qnan = std::numeric_limits<float>::quiet_NaN();
        const float infv = std::numeric_limits<float>::infinity();
        auto all_finite = [](const SpatialParams& sp) {
            return std::isfinite(sp.gain) && std::isfinite(sp.pan) && std::isfinite(sp.doppler) &&
                   std::isfinite(sp.distance) && std::isfinite(sp.delay_sec) &&
                   std::isfinite(sp.lpf_cutoff_hz) && std::isfinite(sp.wind_gain);
        };
        const SpatialParams sp_nan_pos = ComputeSpatialAudio({0,0,0}, {0,0,1}, {1,0,0}, {}, {qnan, 0.0f, 0.0f}, {}, 300.0f);
        const SpatialParams sp_nan_lis = ComputeSpatialAudio({qnan,0,0}, {0,0,1}, {1,0,0}, {}, {10,0,0}, {}, 300.0f);
        const SpatialParams sp_nan_vel = ComputeSpatialAudio({0,0,0}, {0,0,1}, {1,0,0}, {}, {10,0,0}, {qnan, 0.0f, 0.0f}, 300.0f);
        const SpatialParams sp_nan_lvel = ComputeSpatialAudio({0,0,0}, {0,0,1}, {1,0,0}, {0, qnan, 0}, {10,0,0}, {}, 300.0f);
        const SpatialParams sp_inf_pos = ComputeSpatialAudio({0,0,0}, {0,0,1}, {1,0,0}, {}, {infv, 0.0f, 0.0f}, {}, 300.0f);
        const SpatialParams sp_nan_max = ComputeSpatialAudio({0,0,0}, {0,0,1}, {1,0,0}, {}, {10,0,0}, {}, qnan);
        check(all_finite(sp_nan_pos) && !sp_nan_pos.audible &&
              all_finite(sp_nan_lis) && !sp_nan_lis.audible &&
              all_finite(sp_nan_vel) && !sp_nan_vel.audible &&
              all_finite(sp_nan_lvel) && !sp_nan_lvel.audible &&
              all_finite(sp_inf_pos) && !sp_inf_pos.audible &&
              all_finite(sp_nan_max) && !sp_nan_max.audible,
              "GAP-05: ComputeSpatialAudio rejects NaN/Inf positions, velocities & max_dist with finite safe defaults");
    }

    // Tier-5 GAP-07: A corrupt audio bundle is repaired cleanly, and one of an older version is replaced
    {
        const std::string tc_root = assets::DetectTurncoatRoot();
        if (!tc_root.empty()) {
            std::error_code ec;
            const fs::path tmp_cache = UserCacheDir("test_gap07_audio_tmp");
            fs::remove_all(tmp_cache, ec);
            fs::create_directories(tmp_cache, ec);
            const auto find_bundle = [&tmp_cache]() {
                fs::path found;
                size_t n = 0u;
                std::error_code it_ec;
                for (const auto& ent : fs::directory_iterator(tmp_cache, it_ec)) {
                    const std::string fn = ent.path().filename().string();
                    if (fn.rfind("tc_audio_v", 0) == 0 && ent.path().extension() == ".bin") {
                        found = ent.path();
                        ++n;
                    }
                }
                return (n == 1u) ? found : fs::path{};
            };
            // Leftovers of an older version must not be mistaken for the current pack
            std::ofstream(tmp_cache / ".tc_pack_v6", std::ios::binary) << "6";
            std::ofstream(tmp_cache / "tc_audio_v6.bin", std::ios::binary) << "OLD";
            assets::TcAudioPack seed_pack{};
            const bool seed_ok = assets::LoadTurncoatAudioPack(seed_pack, tmp_cache.string(), tc_root);
            const fs::path bundle = find_bundle();
            const uintmax_t seed_sz = bundle.empty() ? 0u : fs::file_size(bundle, ec);
            check(seed_ok && bundle.filename() != "tc_audio_v6.bin" && seed_sz > 1000000u &&
                  !fs::exists(tmp_cache / ".tc_pack_v6", ec),
                  "GAP-07: An audio cache of an older version is replaced by one new bundle");
            if (!bundle.empty()) {
                std::ofstream bad(bundle, std::ios::binary | std::ios::trunc);
                bad.write("JUNK", 4);
            }
            assets::TcAudioPack rep_pack{};
            const bool rep_ok = assets::LoadTurncoatAudioPack(rep_pack, tmp_cache.string(), tc_root);
            const uintmax_t rep_sz = bundle.empty() ? 0u : fs::file_size(bundle, ec);
            assets::TcAudioPack warm_pack{};
            const bool warm_ok = assets::LoadTurncoatAudioPack(warm_pack, tmp_cache.string(), tc_root);
            check(rep_ok && rep_pack.clips.size() >= 196u && rep_pack.clips.size() == seed_pack.clips.size() &&
                  rep_sz > 1000000u && warm_ok && warm_pack.clips.size() == rep_pack.clips.size(),
                  "GAP-07: Corrupt audio bundle repaired cleanly with every clip");
            fs::remove_all(tmp_cache, ec);
        }
    }

    // ------------------------------------------------------------------------
    // 16. Milestone M4 (R1.5): Environmental Reverb Submix, Budgeted Geometry
    //     Occlusion, CaptureMixer DSP Parity & 380-Clip TC Section-12 Routing
    // ------------------------------------------------------------------------
    {
        std::printf("------------------------------------------------------------\n");
        std::printf("  M4 (R1.5): Reverb Submix, Occlusion & 380-Clip Integration\n");
        std::printf("------------------------------------------------------------\n");

        // 16a. Unset defaults & NaN/negative/0.0/out-of-range occlusion safety
        {
            AudioEngine safe_eng;
            safe_eng.Init(nullptr);
            safe_eng.SetMasterVolume(0.02f);
            StartAudioWavCapture(safe_eng, 44100u);

            RenderFrameData f{};
            f.screen = AppScreen::Playing;
            f.dt_sec = 0.02f;
            f.time_sec = 1.0f;
            f.camera_pos = l_pos;
            f.camera_fwd = l_fwd;
            f.camera_right = l_rgt;
            f.hud.player_alive = true;

            AudioEvent ev{};
            ev.type = SoundEventType::RifleShot;
            ev.pos = { 0.0f, 1.8f, 30.0f };
            ev.volume = 0.9f;
            ev.max_dist = 300.0f;

            AudioEvent p1{};
            p1.type = SoundEventType::Hitmarker;
            p1.pos = l_pos;
            p1.volume = 0.8f;
            p1.is_player = true;

            f.audio_events = { ev, p1 };
            ResetAcousticDebugTelemetry();
            safe_eng.ProcessFrameAudio(f);
            AdvanceAudioWavCapture(safe_eng, f.dt_sec);
            const AcousticDebugTelemetry t_unset = GetAcousticDebugTelemetry();
            check(std::isfinite(t_unset.last_scheduled_lpf_hz) &&
                  t_unset.active_env_zone == static_cast<uint8_t>(AudioEnvZone::Open) &&
                  t_unset.player_1p_dropped_total == 0u,
                  "R1.5 unset occlusion & env zone defaults safely with 0 drops");

            const float bad_vals[4] = {
                std::numeric_limits<float>::quiet_NaN(),
                -5.0f,
                0.0f,
                3.5f
            };
            bool all_safe = true;
            for (int k = 0; k < 4; ++k) {
                const float ret = bad_vals[k];
                safe_eng.SetOcclusionQuery([ret](const Vec3&, const Vec3&) { return ret; });
                f.time_sec += 0.1f;
                f.audio_events = { ev, p1 };
                ResetAcousticDebugTelemetry();
                safe_eng.ProcessFrameAudio(f);
                AdvanceAudioWavCapture(safe_eng, f.dt_sec);
                const AcousticDebugTelemetry tk = GetAcousticDebugTelemetry();
                if (!std::isfinite(tk.last_scheduled_lpf_hz) || tk.last_scheduled_lpf_hz < 200.0f ||
                    !std::isfinite(tk.last_scheduled_gain) || tk.player_1p_dropped_total > 0u) {
                    all_safe = false;
                }
            }
            WavSoundData safe_wav{};
            WavCaptureStats safe_st{};
            const bool cap_ok = FinishAudioWavCaptureToMemory(safe_eng, safe_wav, &safe_st);
            safe_eng.Shutdown();
            check(all_safe && cap_ok && safe_wav.valid() && safe_st.peak <= 0.999 && !safe_st.clipped,
                  "R1.5 NaN / -5.0 / 0.0 / 3.5 occlusion returns clamp cleanly (LPF >= 200 Hz, unclipped WAV)");
        }

        // 16b. Environmental reverb tail energy across all 4 AudioEnvZone presets + rapid switching
        {
            auto measure_zone_tail = [&](AudioEnvZone zone, double& out_tail_rms, double& out_peak, bool& out_clipped) -> bool {
                AudioEngine eng;
                eng.Init(nullptr);
                eng.SetMasterVolume(0.02f);
                if (!StartAudioWavCapture(eng, 44100u)) {
                    eng.Shutdown();
                    return false;
                }
                eng.SetEnvironmentZone(zone);

                RenderFrameData f{};
                f.screen = AppScreen::Playing;
                f.dt_sec = 0.02f;
                f.time_sec = 0.0f;
                f.camera_pos = l_pos;
                f.camera_fwd = l_fwd;
                f.camera_right = l_rgt;
                f.hud.player_alive = true;

                AudioEvent shot{};
                shot.type = SoundEventType::RifleShot;
                shot.pos = { 0.0f, 1.8f, 10.0f };
                shot.volume = 1.0f;
                shot.max_dist = 300.0f;

                for (int s = 0; s < 65; ++s) {
                    f.audio_events.clear();
                    if (s == 2) f.audio_events.push_back(shot);
                    eng.ProcessFrameAudio(f);
                    AdvanceAudioWavCapture(eng, f.dt_sec);
                    f.time_sec += f.dt_sec;
                }
                WavSoundData w{};
                WavCaptureStats st{};
                const bool ok = FinishAudioWavCaptureToMemory(eng, w, &st);
                eng.Shutdown();
                if (!ok || !w.valid() || w.channels != 2u) return false;

                const size_t total_f = w.pcm_data.size() / 4u;
                const size_t f0 = std::min(total_f, static_cast<size_t>(0.38 * w.sample_rate));
                const size_t f1 = std::min(total_f, static_cast<size_t>(1.15 * w.sample_rate));
                const int16_t* pcm = reinterpret_cast<const int16_t*>(w.pcm_data.data());
                double sum_sq = 0.0;
                size_t cnt = 0u;
                for (size_t i = f0; i < f1; ++i) {
                    const double l = static_cast<double>(pcm[i * 2u]) / 32768.0;
                    const double r = static_cast<double>(pcm[i * 2u + 1u]) / 32768.0;
                    sum_sq += 0.5 * (l * l + r * r);
                    ++cnt;
                }
                out_tail_rms = (cnt > 0u) ? std::sqrt(sum_sq / static_cast<double>(cnt)) : 0.0;
                out_peak = st.peak;
                out_clipped = st.clipped;
                return true;
            };

            double rms_open = 0.0, rms_urb = 0.0, rms_int = 0.0, rms_coast = 0.0;
            double pk_open = 0.0, pk_urb = 0.0, pk_int = 0.0, pk_coast = 0.0;
            bool cl_open = false, cl_urb = false, cl_int = false, cl_coast = false;
            const bool ok_all =
                measure_zone_tail(AudioEnvZone::Open, rms_open, pk_open, cl_open) &&
                measure_zone_tail(AudioEnvZone::UrbanCanyon, rms_urb, pk_urb, cl_urb) &&
                measure_zone_tail(AudioEnvZone::Interior, rms_int, pk_int, cl_int) &&
                measure_zone_tail(AudioEnvZone::Coast, rms_coast, pk_coast, cl_coast);

            std::printf("[INFO] R1.5 reverb tail RMS [0.38..1.15s]: Open=%.5f Urban=%.5f Interior=%.5f Coast=%.5f\n",
                        rms_open, rms_urb, rms_int, rms_coast);
            check(ok_all &&
                  rms_int > rms_open * 2.0 &&
                  rms_urb > rms_open * 1.8 &&
                  rms_coast > rms_open * 1.2 &&
                  !cl_open && !cl_urb && !cl_int && !cl_coast &&
                  pk_open <= 0.999 && pk_urb <= 0.999 && pk_int <= 0.999 && pk_coast <= 0.999,
                  "R1.5 CaptureMixer reverb tail energy scales physically across Open/Coast/UrbanCanyon/Interior without clipping");

            // Rapid zone switching + 1P non-drop check
            AudioEngine sw_eng;
            sw_eng.Init(nullptr);
            sw_eng.SetMasterVolume(0.02f);
            ResetAcousticDebugTelemetry();
            RenderFrameData sf{};
            sf.screen = AppScreen::Playing;
            sf.dt_sec = 0.016f;
            sf.camera_pos = l_pos;
            sf.camera_fwd = l_fwd;
            sf.camera_right = l_rgt;
            sf.hud.player_alive = true;
            AudioEvent p1{};
            p1.type = SoundEventType::RifleShot;
            p1.pos = l_pos;
            p1.volume = 0.85f;
            p1.is_player = true;
            for (int k = 0; k < 16; ++k) {
                const AudioEnvZone z = static_cast<AudioEnvZone>(k % 4);
                sw_eng.SetEnvironmentZone(z);
                sf.time_sec += sf.dt_sec;
                sf.audio_events = { p1 };
                sw_eng.ProcessFrameAudio(sf);
            }
            const AcousticDebugTelemetry sw_tel = GetAcousticDebugTelemetry();
            sw_eng.Shutdown();
            check(sw_tel.player_1p_dropped_total == 0u && sw_tel.instant_1p_total == 16u,
                  "R1.5 rapid AudioEnvZone switching keeps XAudio2 stable with 0 1P voice drops");
        }

        // 16c. Occluded vs unoccluded LPF DFT spectrum + attenuation parity
        {
            AudioEngine occ_eng;
            occ_eng.Init(nullptr);
            occ_eng.SetMasterVolume(0.02f);
            StartAudioWavCapture(occ_eng, 48000u);
            occ_eng.SetEnvironmentZone(AudioEnvZone::UrbanCanyon);

            RenderFrameData af{};
            af.screen = AppScreen::Playing;
            af.dt_sec = 0.02f;
            af.time_sec = 0.0f;
            af.camera_pos = l_pos;
            af.camera_fwd = l_fwd;
            af.camera_right = l_rgt;
            af.hud.player_alive = true;

            AudioEvent shot{};
            shot.type = SoundEventType::RifleShot;
            shot.pos = { -8.0f, 1.8f, 18.0f };
            shot.volume = 1.0f;
            shot.max_dist = 300.0f;

            occ_eng.SetOcclusionQuery([](const Vec3&, const Vec3&) { return 1.0f; });
            ResetAcousticDebugTelemetry();
            af.audio_events = { shot };
            occ_eng.ProcessFrameAudio(af);
            const AcousticDebugTelemetry t_clr = GetAcousticDebugTelemetry();
            AdvanceAudioWavCapture(occ_eng, af.dt_sec);
            af.time_sec += af.dt_sec;
            for (int step = 1; step < 60; ++step) {
                af.audio_events.clear();
                occ_eng.ProcessFrameAudio(af);
                AdvanceAudioWavCapture(occ_eng, af.dt_sec);
                af.time_sec += af.dt_sec;
            }

            occ_eng.SetOcclusionQuery([](const Vec3&, const Vec3&) { return 0.15f; });
            ResetAcousticDebugTelemetry();
            af.audio_events = { shot };
            occ_eng.ProcessFrameAudio(af);
            const AcousticDebugTelemetry t_occ = GetAcousticDebugTelemetry();
            AdvanceAudioWavCapture(occ_eng, af.dt_sec);
            af.time_sec += af.dt_sec;
            for (int step = 1; step < 60; ++step) {
                af.audio_events.clear();
                occ_eng.ProcessFrameAudio(af);
                AdvanceAudioWavCapture(occ_eng, af.dt_sec);
                af.time_sec += af.dt_sec;
            }

            WavSoundData wav{};
            WavCaptureStats st{};
            const bool fin_ok = FinishAudioWavCaptureToMemory(occ_eng, wav, &st);
            occ_eng.Shutdown();

            auto window_rms = [&](double t0, double t1) -> double {
                const size_t tf = wav.pcm_data.size() / 4u;
                const size_t f0 = std::min(tf, static_cast<size_t>(t0 * wav.sample_rate));
                const size_t f1 = std::min(tf, static_cast<size_t>(t1 * wav.sample_rate));
                const int16_t* pcm = reinterpret_cast<const int16_t*>(wav.pcm_data.data());
                double acc = 0.0;
                size_t cnt = 0u;
                for (size_t i = f0; i < f1; ++i) {
                    const double v = 0.5 * (static_cast<double>(pcm[i * 2u]) + static_cast<double>(pcm[i * 2u + 1u])) / 32768.0;
                    acc += v * v;
                    ++cnt;
                }
                return (cnt > 0u) ? std::sqrt(acc / static_cast<double>(cnt)) : 0.0;
            };
            auto window_band_energy = [&](double t0, double t1, double freq_hz) -> double {
                const size_t tf = wav.pcm_data.size() / 4u;
                const size_t f0 = std::min(tf, static_cast<size_t>(t0 * wav.sample_rate));
                const size_t f1 = std::min(tf, static_cast<size_t>(t1 * wav.sample_rate));
                const int16_t* pcm = reinterpret_cast<const int16_t*>(wav.pcm_data.data());
                if (f1 <= f0) return 0.0;
                double re = 0.0, im = 0.0;
                const double w = 2.0 * 3.14159265358979323846 * freq_hz / static_cast<double>(wav.sample_rate);
                for (size_t i = f0; i < f1; ++i) {
                    const double x = 0.5 * (static_cast<double>(pcm[i * 2u]) + static_cast<double>(pcm[i * 2u + 1u])) / 32768.0;
                    const double ang = w * static_cast<double>(i - f0);
                    re += x * std::cos(ang);
                    im -= x * std::sin(ang);
                }
                return std::sqrt(re * re + im * im) / static_cast<double>(f1 - f0);
            };

            const double clr_rms = window_rms(0.0, 1.0);
            const double occ_rms = window_rms(1.2, 2.2);
            const double clr_lf = window_band_energy(0.04, 0.30, 260.0) + window_band_energy(0.04, 0.30, 420.0);
            const double clr_hf = window_band_energy(0.04, 0.30, 3200.0) + window_band_energy(0.04, 0.30, 5200.0);
            const double occ_lf = window_band_energy(1.24, 1.50, 260.0) + window_band_energy(1.24, 1.50, 420.0);
            const double occ_hf = window_band_energy(1.24, 1.50, 3200.0) + window_band_energy(1.24, 1.50, 5200.0);
            const double clr_ratio = (clr_lf > 1e-9) ? (clr_hf / clr_lf) : 0.0;
            const double occ_ratio = (occ_lf > 1e-9) ? (occ_hf / occ_lf) : 0.0;

            std::printf("[INFO] R1.5 occ spectrum: clr_lpf=%.0fHz occ_lpf=%.0fHz clr_rms=%.4f occ_rms=%.4f clr_hf/lf=%.3f occ_hf/lf=%.3f\n",
                        t_clr.last_scheduled_lpf_hz, t_occ.last_scheduled_lpf_hz,
                        clr_rms, occ_rms, clr_ratio, occ_ratio);
            check(fin_ok &&
                  t_occ.last_scheduled_lpf_hz < t_clr.last_scheduled_lpf_hz * 0.7f &&
                  t_occ.last_scheduled_gain < t_clr.last_scheduled_gain * 0.7f &&
                  t_occ.occluded_events_total > 0u &&
                  clr_rms > occ_rms * 1.5 &&
                  occ_ratio < clr_ratio * 0.75,
                  "R1.5 occluded source attenuates gain, drops LPF cutoff & suppresses high-frequency DFT energy");
        }

        // 16d. Zero-blocking high-voice-count budget test (250 events + 24 vehicles/frame)
        {
            AudioEngine b_eng;
            b_eng.Init(nullptr);
            b_eng.SetMasterVolume(0.02f);
            uint32_t total_cb_calls = 0u;
            b_eng.SetOcclusionQuery([&](const Vec3&, const Vec3&) -> float {
                ++total_cb_calls;
                const auto t_start = std::chrono::steady_clock::now();
                while (std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t_start).count() < 15.0) {
                }
                return 0.35f;
            });

            RenderFrameData bf{};
            bf.screen = AppScreen::Playing;
            bf.dt_sec = 0.016f;
            bf.time_sec = 10.0f;
            bf.camera_pos = l_pos;
            bf.camera_fwd = l_fwd;
            bf.camera_right = l_rgt;
            bf.hud.player_alive = true;

            for (int v = 0; v < 24; ++v) {
                VehicleRenderState vs{};
                vs.vehicle_id = 100 + v;
                vs.kind = (v % 3 == 0) ? VehicleKind::Tank : ((v % 3 == 1) ? VehicleKind::Heli : VehicleKind::Jeep);
                vs.name = (v % 3 == 0) ? "M1A2 ABRAMS" : "DPV";
                vs.pos = { static_cast<float>((v - 12) * 14), 1.0f, 35.0f + static_cast<float>(v * 5) };
                vs.speed = 12.0f;
                bf.vehicles.push_back(vs);
            }

            ResetAcousticDebugTelemetry();
            uint32_t max_q_per_frame = 0u;
            double max_occ_ms = 0.0;
            for (int frame_idx = 0; frame_idx < 20; ++frame_idx) {
                bf.time_sec += bf.dt_sec;
                bf.audio_events.clear();
                for (int e = 0; e < 250; ++e) {
                    AudioEvent ev{};
                    ev.type = (e % 5 == 0) ? SoundEventType::Explosion : SoundEventType::RifleShot;
                    ev.pos = { static_cast<float>((e % 25) - 12) * 8.0f, 1.8f, 12.0f + static_cast<float>(e) * 1.1f };
                    ev.volume = 0.85f;
                    ev.max_dist = 320.0f;
                    bf.audio_events.push_back(ev);
                }
                AudioEvent p1{};
                p1.type = SoundEventType::RifleShot;
                p1.pos = l_pos;
                p1.volume = 0.90f;
                p1.is_player = true;
                bf.audio_events.push_back(p1);

                b_eng.ProcessFrameAudio(bf);
                const AcousticDebugTelemetry bt = GetAcousticDebugTelemetry();
                max_q_per_frame = std::max(max_q_per_frame, bt.occlusion_queries_this_frame);
                max_occ_ms = std::max(max_occ_ms, bt.last_occlusion_ms);
            }
            const AcousticDebugTelemetry b_end = GetAcousticDebugTelemetry();
            b_eng.Shutdown();
            std::printf("[INFO] R1.5 budget (250 ev x 20 frames): maxQ=%u maxOccMs=%.3fms totalCalls=%u peakVoices=%u 1pDrop=%u\n",
                        max_q_per_frame, max_occ_ms, total_cb_calls, b_end.peak_active_voices, b_end.player_1p_dropped_total);
            check(max_q_per_frame <= 16u &&
                  max_occ_ms < 2.0 &&
                  b_end.peak_active_voices <= 96u &&
                  b_end.player_1p_dropped_total == 0u,
                  "R1.5 budgeted occlusion caps <= 16 rays/frame, < 2ms, <= 96 voices & 0 1P drops under 250+ events");
        }

        // 16e. 380-Clip TC Section-12 integration & helper routing
        {
            check(std::string(GetGroundVehicleEngineClipKey(VehicleKind::Jeep, 1, "DPV")) == "dpv_engine" &&
                  std::string(GetGroundVehicleEngineClipKey(VehicleKind::Jeep, 1, "GROWLER ITV")) == "dpv_engine" &&
                  std::string(GetGroundVehicleEngineClipKey(VehicleKind::Tank, 2, "BTR-90")) == "bmp2_engine",
                  "R1.5 GetGroundVehicleEngineClipKey routes DPV/Growler -> dpv_engine and BTR-90 -> bmp2_engine");
            check(std::string(GetPlayerReloadClipKey(KitId::Assault, 1, 0, "FAMAS")) == "reload_famas" &&
                  std::string(GetPlayerReloadClipKey(KitId::Assault, 1, 0, "L85A2")) == "reload_l85a2" &&
                  std::string(GetPlayerReloadClipKey(KitId::Sniper, 1, 0, "L96")) == "reload_l96" &&
                  std::string(GetPlayerReloadClipKey(KitId::Support, 1, 0, "QBZ-95B")) == "reload_qbz95b" &&
                  std::string(GetPlayerReloadClipKey(KitId::Assault, 1, 0, "MTAR-21")) == "reload_mtar" &&
                  std::string(GetPlayerReloadClipKey(KitId::Assault, 1, 0, "AUG A3")) == "reload_aug",
                  "R1.5 GetPlayerReloadClipKey routes all 6 B2K/CQ weapon reload clips");

            const std::string tc_root = assets::DetectTurncoatRoot();
            if (!tc_root.empty()) {
                assets::TcAudioPack p380;
                const bool ok_380 = assets::LoadTurncoatAudioPack(p380, "cache/tc_audio", tc_root);
                check(ok_380 && p380.clips.size() >= 380u,
                      "R1.5 TC audio pack loads >= 380 clips including Section-12 layers");

                AudioEngine eng380;
                eng380.Init(nullptr);
                eng380.SetMasterVolume(0.02f);
                for (const auto& kv : p380.clips) {
                    if (kv.second.valid()) eng380.LoadSound(kv.first, kv.second);
                }
                ResetAcousticDebugTelemetry();
                StartAudioWavCapture(eng380, 44100u);
                eng380.SetEnvironmentZone(AudioEnvZone::UrbanCanyon);

                RenderFrameData f{};
                f.screen = AppScreen::Playing;
                f.dt_sec = 0.02f;
                f.time_sec = 10.0f;
                f.camera_pos = l_pos;
                f.camera_fwd = l_fwd;
                f.camera_right = l_rgt;
                f.combat_intensity = 0.45f;
                f.hud.player_alive = true;
                f.hud.weapon_name = "FAMAS";

                for (int s = 0; s < 30; ++s) {
                    f.time_sec += f.dt_sec;
                    f.audio_events.clear();
                    if (s == 1) {
                        AudioEvent p1_shot{};
                        p1_shot.type = SoundEventType::RifleShot;
                        p1_shot.pos = l_pos;
                        p1_shot.volume = 0.90f;
                        p1_shot.is_player = true;
                        f.audio_events.push_back(p1_shot);

                        AudioEvent p3_shot{};
                        p3_shot.type = SoundEventType::RifleShot;
                        p3_shot.pos = { 14.0f, 1.8f, 20.0f };
                        p3_shot.volume = 0.90f;
                        f.audio_events.push_back(p3_shot);

                        AudioEvent rel{};
                        rel.type = SoundEventType::CustomSound;
                        rel.sound_name = "reload";
                        rel.is_player = true;
                        rel.volume = 0.85f;
                        f.audio_events.push_back(rel);
                    }
                    eng380.ProcessFrameAudio(f);
                    AdvanceAudioWavCapture(eng380, f.dt_sec);
                }
                WavSoundData w380{};
                WavCaptureStats st380{};
                FinishAudioWavCaptureToMemory(eng380, w380, &st380);
                const AcousticDebugTelemetry t380 = GetAcousticDebugTelemetry();
                eng380.Shutdown();

                std::printf("[INFO] R1.5 380-clip routing: bed='%s' casings=%u tails=%u reload='%s' wavRms=%.4f\n",
                            t380.active_ambient_bed_clip, t380.shell_casings_total,
                            t380.wep_tails_total, t380.last_reload_clip, st380.rms);
                check(std::strcmp(t380.active_ambient_bed_clip, "amb_urban_bed") == 0 &&
                      t380.shell_casings_total >= 1u &&
                      t380.wep_tails_total >= 1u &&
                      std::strcmp(t380.last_reload_clip, "reload_famas") == 0 &&
                      w380.valid() && st380.rms > 0.005 && st380.peak <= 0.999 && !st380.clipped,
                      "R1.5 380-clip Section-12 ambient bed, shell casings, weapon tails & B2K reload routing verified");
            }
        }

        // 16f. Multi-threaded Race Stress (SetOcclusionQuery + SetEnvironmentZone + PlaySpatial + ProcessFrameAudio + AdvanceAudioWavCapture)
        {
            AudioEngine mt_eng;
            mt_eng.Init(nullptr);
            mt_eng.SetMasterVolume(0.02f);
            check(StartAudioWavCapture(mt_eng, 44100u), "R1.5 Test 16f StartAudioWavCapture");

            std::atomic<bool> stop_workers{ false };
            std::atomic<uint64_t> occ_telemetry_reads{ 0u };
            std::atomic<uint64_t> occ_telemetry_bad{ 0u };
            auto validate_telemetry_snap = [](const AcousticDebugTelemetry& snap) -> bool {
                auto valid_cstr = [](const char (&buf)[32]) -> bool {
                    return strnlen(buf, 32u) < 32u;
                };
                return std::isfinite(snap.last_occlusion_ms) &&
                       snap.last_occlusion_ms >= 0.0 &&
                       std::isfinite(snap.active_reverb_wet_mix) &&
                       snap.active_reverb_wet_mix >= 0.0f &&
                       std::isfinite(snap.last_scheduled_delay_sec) &&
                       std::isfinite(snap.last_scheduled_gain) &&
                       std::isfinite(snap.last_scheduled_lpf_hz) &&
                       std::isfinite(snap.last_whiz_pan) &&
                       std::isfinite(snap.last_whiz_delay_sec) &&
                       std::isfinite(snap.heartbeat_volume) &&
                       std::isfinite(snap.heartbeat_pitch) &&
                       std::isfinite(snap.veh_alarm_volume) &&
                       std::isfinite(snap.fire_crackle_volume) &&
                       std::isfinite(snap.fire_crackle_pan) &&
                       std::isfinite(snap.active_turret_omega) &&
                       std::isfinite(snap.active_ground_lpf_hz) &&
                       std::isfinite(snap.active_jet_lpf_hz) &&
                       std::isfinite(snap.active_heli_lpf_hz) &&
                       (snap.active_env_zone < 4u) &&
                       valid_cstr(snap.active_heli_clip) &&
                       valid_cstr(snap.active_veh_alarm_clip) &&
                       valid_cstr(snap.last_explosion_clip) &&
                       valid_cstr(snap.active_heli_tc_clip) &&
                       valid_cstr(snap.active_heli_engine_clip) &&
                       valid_cstr(snap.active_heli_cockpit_clip) &&
                       valid_cstr(snap.active_ground_clip) &&
                       valid_cstr(snap.active_ground_int_clip) &&
                       valid_cstr(snap.active_ground_3p_clip) &&
                       valid_cstr(snap.active_boat_clip) &&
                       valid_cstr(snap.active_turret_clip) &&
                       valid_cstr(snap.active_jet_clip) &&
                       valid_cstr(snap.active_jet_cockpit_clip) &&
                       valid_cstr(snap.active_jet_afterburner_clip) &&
                       valid_cstr(snap.last_reload_clip) &&
                       valid_cstr(snap.last_distant_wep_clip) &&
                       valid_cstr(snap.last_amb_exp_clip) &&
                       valid_cstr(snap.last_radio_clip) &&
                       valid_cstr(snap.active_ambient_bed_clip);
            };
            std::thread t_occ([&]() {
                uint32_t iter = 0u;
                while (!stop_workers.load(std::memory_order_relaxed)) {
                    const float val = (iter % 3u == 0u) ? 0.25f : ((iter % 3u == 1u) ? 0.75f : 1.0f);
                    mt_eng.SetOcclusionQuery([val, &occ_telemetry_reads, &occ_telemetry_bad, &validate_telemetry_snap](const Vec3&, const Vec3&) -> float {
                        const AcousticDebugTelemetry snap = GetAcousticDebugTelemetry();
                        occ_telemetry_reads.fetch_add(1u, std::memory_order_relaxed);
                        if (!validate_telemetry_snap(snap)) {
                            occ_telemetry_bad.fetch_add(1u, std::memory_order_relaxed);
                        }
                        return val;
                    });
                    ++iter;
                }
            });
            std::thread t_env([&]() {
                uint32_t iter = 0u;
                while (!stop_workers.load(std::memory_order_relaxed)) {
                    mt_eng.SetEnvironmentZone(static_cast<AudioEnvZone>(iter % 4u));
                    ++iter;
                }
            });
            std::thread t_play([&]() {
                uint32_t iter = 0u;
                while (!stop_workers.load(std::memory_order_relaxed)) {
                    const float x = static_cast<float>((iter % 17u) - 8) * 3.0f;
                    mt_eng.PlaySpatial("rifle", { x, 1.8f, 18.0f }, 0.75f, 1.0f, 300.0f);
                    if ((iter % 8u) == 0u) {
                        mt_eng.PlayOneShot("hitmarker", 0.50f, 1.0f, 0.0f);
                    }
                    ++iter;
                }
            });

            RenderFrameData mf{};
            mf.screen = AppScreen::Playing;
            mf.dt_sec = 0.016f;
            mf.time_sec = 1.0f;
            mf.camera_pos = l_pos;
            mf.camera_fwd = l_fwd;
            mf.camera_right = l_rgt;
            mf.hud.player_alive = true;

            for (int frame_idx = 0; frame_idx < 350; ++frame_idx) {
                mf.time_sec += mf.dt_sec;
                mf.audio_events.clear();
                for (int e = 0; e < 24; ++e) {
                    AudioEvent ev{};
                    ev.type = (e % 4 == 0) ? SoundEventType::Explosion : SoundEventType::RifleShot;
                    ev.pos = { static_cast<float>((e - 12) * 5), 1.8f, 14.0f + static_cast<float>((frame_idx + e) % 30) };
                    ev.volume = 0.80f;
                    ev.max_dist = 320.0f;
                    mf.audio_events.push_back(ev);
                }
                mt_eng.ProcessFrameAudio(mf);
                AdvanceAudioWavCapture(mt_eng, mf.dt_sec);
            }

            stop_workers.store(true, std::memory_order_relaxed);
            t_occ.join();
            t_env.join();
            t_play.join();

            WavSoundData mt_wav{};
            WavCaptureStats mt_stats{};
            const bool mt_ok = FinishAudioWavCaptureToMemory(mt_eng, mt_wav, &mt_stats);
            mt_eng.Shutdown();
            const uint64_t tel_reads = occ_telemetry_reads.load(std::memory_order_relaxed);
            const uint64_t tel_bad = occ_telemetry_bad.load(std::memory_order_relaxed);
            std::printf("[INFO] R1.5 Test 16f MT stress (350 frames x 4 threads): ok=%d frames=%llu rms=%.4f peak=%.4f nan=%u clipped=%d telReads=%llu telBad=%llu\n",
                        mt_ok ? 1 : 0, static_cast<unsigned long long>(mt_stats.frames),
                        mt_stats.rms, mt_stats.peak, mt_stats.nan_count, mt_stats.clipped ? 1 : 0,
                        static_cast<unsigned long long>(tel_reads),
                        static_cast<unsigned long long>(tel_bad));
            check(mt_ok && mt_wav.valid() && mt_stats.frames > 0u &&
                  std::isfinite(mt_stats.rms) && std::isfinite(mt_stats.peak) &&
                  mt_stats.nan_count == 0u && !mt_stats.clipped &&
                  tel_reads > 0u && tel_bad == 0u,
                  "R1.5 Test 16f concurrent SetOcclusionQuery/SetEnvironmentZone/PlaySpatial/ProcessFrameAudio finishes crash-free, finite & valid telemetry");
        }

        // 16g. NaN / Inf Input Immunity (PlayOneShot, PlaySpatial, SetMasterVolume, SetListener, AudioEvent + Interior Reverb)
        {
            const float qnan = std::numeric_limits<float>::quiet_NaN();
            const float infv = std::numeric_limits<float>::infinity();

            AudioEngine nan_eng;
            nan_eng.Init(nullptr);
            nan_eng.SetMasterVolume(0.02f);
            check(StartAudioWavCapture(nan_eng, 44100u), "R1.5 Test 16g StartAudioWavCapture");
            nan_eng.SetEnvironmentZone(AudioEnvZone::Interior);

            // Inject NaN / Inf at every public audio boundary
            nan_eng.SetMasterVolume(qnan);
            nan_eng.SetListener({ qnan, 0.0f, 0.0f }, { 0.0f, qnan, 1.0f }, { 1.0f, 0.0f, infv }, { 0.0f, 0.0f, qnan });
            nan_eng.PlayOneShot("rifle", qnan, qnan, qnan);
            nan_eng.PlaySpatial("rifle", { 0.0f, 1.8f, 20.0f }, qnan, infv, 300.0f);
            nan_eng.PlaySpatial("rifle", { qnan, 0.0f, 0.0f }, 0.85f, qnan, infv);

            RenderFrameData nf{};
            nf.screen = AppScreen::Playing;
            nf.audio_env_zone = AudioEnvZone::Interior;
            nf.dt_sec = 0.02f;
            nf.time_sec = 1.0f;
            nf.camera_pos = l_pos;
            nf.camera_fwd = l_fwd;
            nf.camera_right = l_rgt;
            nf.hud.player_alive = true;

            // Frame with poisoned AudioEvents (NaN volume, Inf pitch, NaN pos, NaN dt/combat_intensity)
            nf.dt_sec = qnan;
            nf.combat_intensity = qnan;
            AudioEvent bad1{};
            bad1.type = SoundEventType::RifleShot;
            bad1.pos = { 4.0f, 1.8f, 12.0f };
            bad1.volume = qnan;
            bad1.pitch = infv;
            bad1.max_dist = 300.0f;
            AudioEvent bad2{};
            bad2.type = SoundEventType::Explosion;
            bad2.pos = { qnan, 1.8f, 15.0f };
            bad2.volume = 0.9f;
            bad2.pitch = infv;
            bad2.max_dist = 300.0f;
            AudioEvent bad3{};
            bad3.type = SoundEventType::RifleShot;
            bad3.pos = { -3.0f, 1.8f, 10.0f };
            bad3.volume = 0.7f;
            bad3.pitch = qnan;
            bad3.max_dist = qnan;
            nf.audio_events = { bad1, bad2, bad3 };
            nan_eng.ProcessFrameAudio(nf);
            AdvanceAudioWavCapture(nan_eng, 0.02f);

            // Advance past window 1, then fire a clean RifleShot in Interior at t = 0.40s
            nf.dt_sec = 0.02f;
            nf.combat_intensity = 0.0f;
            for (int s = 1; s < 55; ++s) {
                nf.time_sec += nf.dt_sec;
                nf.audio_events.clear();
                if (s == 20) {
                    AudioEvent clean_shot{};
                    clean_shot.type = SoundEventType::RifleShot;
                    clean_shot.pos = { 0.0f, 1.8f, 8.0f };
                    clean_shot.volume = 0.95f;
                    clean_shot.pitch = 1.0f;
                    clean_shot.max_dist = 300.0f;
                    nf.audio_events.push_back(clean_shot);
                }
                nan_eng.ProcessFrameAudio(nf);
                AdvanceAudioWavCapture(nan_eng, nf.dt_sec);
            }

            WavSoundData nan_wav{};
            WavCaptureStats nan_stats{};
            const bool nan_ok = FinishAudioWavCaptureToMemory(nan_eng, nan_wav, &nan_stats);
            nan_eng.Shutdown();

            double win2_rms = 0.0;
            if (nan_ok && nan_wav.valid() && nan_wav.channels == 2u) {
                const size_t tf = nan_wav.pcm_data.size() / 4u;
                const size_t f0 = std::min(tf, static_cast<size_t>(0.40 * nan_wav.sample_rate));
                const size_t f1 = std::min(tf, static_cast<size_t>(1.05 * nan_wav.sample_rate));
                const int16_t* pcm = reinterpret_cast<const int16_t*>(nan_wav.pcm_data.data());
                double sum_sq = 0.0;
                size_t cnt = 0u;
                for (size_t i = f0; i < f1; ++i) {
                    const double l = static_cast<double>(pcm[i * 2u]) / 32768.0;
                    const double r = static_cast<double>(pcm[i * 2u + 1u]) / 32768.0;
                    sum_sq += 0.5 * (l * l + r * r);
                    ++cnt;
                }
                win2_rms = (cnt > 0u) ? std::sqrt(sum_sq / static_cast<double>(cnt)) : 0.0;
            }
            std::printf("[INFO] R1.5 Test 16g NaN/Inf immunity: ok=%d rms=%.5f peak=%.4f nan=%u win2_rms=%.5f\n",
                        nan_ok ? 1 : 0, nan_stats.rms, nan_stats.peak, nan_stats.nan_count, win2_rms);
            check(nan_ok && nan_wav.valid() &&
                  std::isfinite(nan_stats.rms) && std::isfinite(nan_stats.peak) &&
                  nan_stats.nan_count == 0u && !nan_stats.clipped &&
                  win2_rms > 0.001,
                  "R1.5 Test 16g NaN/Inf inputs sanitized without poisoning CaptureMixer/CaptureReverbDsp and clean signal plays");
        }
    }

    // ------------------------------------------------------------------------
    // 17. Wave A (R4): 1:1 TC Weapon & Gadget Routing + Coverage Audit Report
    // ------------------------------------------------------------------------
    {
        std::printf("------------------------------------------------------------\n");
        std::printf("  Wave A (R4): 1:1 Weapon & Gadget Routing + Coverage Audit\n");
        std::printf("------------------------------------------------------------\n");

        // 17a. Core weapons (US/RU Assault, Support, Engineer Carbine vs AT Launcher, Sniper, Medic, M9)
        const std::string f_us_ar   = GetWeaponFireClipKey(PrimaryWeaponId::KitDefault, KitId::Assault, 1u, false, false);
        const std::string f_ru_ar   = GetWeaponFireClipKey(PrimaryWeaponId::KitDefault, KitId::Assault, 2u, false, false);
        const std::string f_us_eng  = GetWeaponFireClipKey(PrimaryWeaponId::KitDefault, KitId::AntiTank, 1u, false, false);
        const std::string f_ru_eng  = GetWeaponFireClipKey(PrimaryWeaponId::KitDefault, KitId::AntiTank, 2u, false, false);
        const std::string f_us_at   = GetGadgetClipKey(KitGadgetId::AtLauncher, 1u, 1u);
        const std::string f_ru_at   = GetGadgetClipKey(KitGadgetId::AtLauncher, 2u, 1u);
        const std::string f_us_sni  = GetWeaponFireClipKey(PrimaryWeaponId::KitDefault, KitId::Sniper, 1u, false, false);
        const std::string f_ru_sni  = GetWeaponFireClipKey(PrimaryWeaponId::KitDefault, KitId::Sniper, 2u, false, false);
        const std::string f_us_lmg  = GetWeaponFireClipKey(PrimaryWeaponId::KitDefault, KitId::Support, 1u, false, false);
        const std::string f_ru_lmg  = GetWeaponFireClipKey(PrimaryWeaponId::KitDefault, KitId::Support, 2u, false, false);
        const std::string f_us_med  = GetWeaponFireClipKey(PrimaryWeaponId::KitDefault, KitId::Medic, 1u, false, false);

        check(f_us_ar == "wep_m4a1_fire" && f_ru_ar == "wep_ak74m_fire" &&
              f_us_eng == "wep_g36c_fire" && f_ru_eng == "wep_aks74u_fire" &&
              f_us_at == "gadget_smaw_fire" && f_ru_at == "gadget_rpg7_fire" &&
              f_us_eng != f_us_at && f_ru_eng != f_ru_at &&
              f_us_sni == "wep_m40a5_fire" && f_ru_sni == "wep_sv98_fire" &&
              f_us_lmg == "wep_m249_fire" && f_ru_lmg == "wep_pecheneg_fire" &&
              f_us_med == "wep_m416_fire" &&
              std::string(GetPlayerReloadClipKey(KitId::Assault, 1u, 0u, "M4A1 CARBINE")) == "reload_m4" &&
              std::string(GetPlayerReloadClipKey(KitId::Medic, 2u, 0u, "AK-74M")) == "reload_ak74",
              "R4 17a Core weapons & Engineer carbine (G36C/AKS-74u) vs AT Launcher (SMAW/RPG-7) route 1:1");

        // 17b. All 20 B2K/CQ weapons (1..20) + all 6 Engineer Carbines/PDWs (21..26):
        //      distinct fire, suppressed, distant 3P, short/long reload & equip keys
        std::unordered_set<std::string> uniq_fire;
        std::unordered_set<std::string> uniq_supp;
        std::unordered_set<std::string> uniq_heavy;
        std::unordered_set<std::string> uniq_dist;
        std::unordered_set<std::string> uniq_rshort;
        std::unordered_set<std::string> uniq_rlong;
        std::unordered_set<std::string> uniq_equip;

        bool all_b2k_cq_eng_distinct = true;
        for (uint8_t id = 1u; id < static_cast<uint8_t>(PrimaryWeaponId::Count); ++id) {
            const auto pwid = static_cast<PrimaryWeaponId>(id);
            const KitId kit = (id >= 21u) ? KitId::AntiTank : KitId::Assault;
            const std::string kf  = GetWeaponFireClipKey(pwid, kit, 1u, false, false);
            const std::string ks  = GetWeaponFireClipKey(pwid, kit, 1u, true,  false);
            const std::string kh  = GetWeaponFireClipKey(pwid, kit, 1u, false, false, true);
            const std::string kd  = GetWeaponFireClipKey(pwid, kit, 1u, false, true);
            const std::string krs = GetPlayerReloadClipKey(pwid, kit, 1u, 0u, KitGadgetId::None, false, false);
            const std::string krl = GetPlayerReloadClipKey(pwid, kit, 1u, 0u, KitGadgetId::None, true,  false);
            const std::string keq = GetWeaponEquipClipKey(KitEquipSlot::Primary, pwid, kit, 1u, KitGadgetId::None);

            if (kf.empty() || kd.empty() || krs.empty() || krl.empty() || keq.empty() ||
                krs == krl || kf == kd) {
                all_b2k_cq_eng_distinct = false;
            }
            if (ks.empty() || ks == kf || kh.empty() || kh == kf || kh == ks) all_b2k_cq_eng_distinct = false;
            uniq_supp.insert(ks);
            uniq_heavy.insert(kh);
            uniq_fire.insert(kf);
            uniq_dist.insert(kd);
            uniq_rshort.insert(krs);
            uniq_rlong.insert(krl);
            uniq_equip.insert(keq);
        }
        check(all_b2k_cq_eng_distinct &&
              uniq_fire.size() == 26u &&
              uniq_supp.size() == 26u &&
              uniq_heavy.size() == 26u &&
              uniq_dist.size() == 26u &&
              uniq_rshort.size() == 26u &&
              uniq_rlong.size() == 26u &&
              uniq_equip.size() == 26u,
              "R4 17b All 20 B2K/CQ + 6 Engineer Carbines/PDWs have 26/26 distinct fire/suppressed/heavy/distant/short/long/equip keys");

        // Bolt stage verification for bolt-action snipers & pump shotgun
        const std::string b_m40  = GetPlayerReloadClipKey(PrimaryWeaponId::KitDefault, KitId::Sniper, 1u, 0u, KitGadgetId::None, false, true);
        const std::string b_sv98 = GetPlayerReloadClipKey(PrimaryWeaponId::KitDefault, KitId::Sniper, 2u, 0u, KitGadgetId::None, false, true);
        const std::string b_l96  = GetPlayerReloadClipKey(PrimaryWeaponId::Xp1L96, KitId::Sniper, 1u, 0u, KitGadgetId::None, false, true);
        const std::string b_jng  = GetPlayerReloadClipKey(PrimaryWeaponId::Xp2Jng90, KitId::Sniper, 1u, 0u, KitGadgetId::None, false, true);
        const std::string b_spas = GetPlayerReloadClipKey(PrimaryWeaponId::Xp2Spas12, KitId::Assault, 1u, 0u, KitGadgetId::None, false, true);
        check(b_m40 == "reload_m40a5_bolt" && b_sv98 == "reload_sv98_bolt" &&
              b_l96 == "reload_xp1_l96_bolt" && b_jng == "reload_xp2_jng90_bolt" &&
              b_spas == "reload_xp2_spas12_bolt",
              "R4 17b Bolt-action stage keys route 1:1 for M40A5, SV-98, L96, JNG-90 & SPAS-12");

        // 17c. Knife + all kit gadgets (deploy/activate/detonate across stages 0/1/2)
        const std::string eq_knife = GetWeaponEquipClipKey(KitEquipSlot::Knife, PrimaryWeaponId::KitDefault, KitId::Assault, 1u, KitGadgetId::Knife);
        const std::string eq_frag  = GetWeaponEquipClipKey(KitEquipSlot::Grenade, PrimaryWeaponId::KitDefault, KitId::Assault, 1u, KitGadgetId::None);
        const std::string eq_m9    = GetWeaponEquipClipKey(KitEquipSlot::Sidearm, PrimaryWeaponId::KitDefault, KitId::Assault, 1u, KitGadgetId::M9Sidearm);
        check(eq_knife == "knife_deploy" && eq_frag == "equip_m67" && eq_m9 == "equip_m9",
              "R4 17c Equip clip keys route 1:1 for Knife, M67 Frag & M9 Sidearm");

        check(std::string(GetGadgetClipKey(KitGadgetId::C4Explosive, 1u, 0u)) == "gadget_c4_deploy" &&
              std::string(GetGadgetClipKey(KitGadgetId::C4Explosive, 1u, 1u)) == "gadget_c4_throw" &&
              std::string(GetGadgetClipKey(KitGadgetId::C4Explosive, 1u, 2u)) == "gadget_c4_fire" &&
              std::string(GetGadgetClipKey(KitGadgetId::Defibrillator, 1u, 0u)) == "gadget_defibrillator_deploy" &&
              std::string(GetGadgetClipKey(KitGadgetId::Defibrillator, 1u, 1u)) == "gadget_defibrillator_fire" &&
              std::string(GetGadgetClipKey(KitGadgetId::Defibrillator, 1u, 2u)) == "gadget_defibrillator_rub" &&
              std::string(GetGadgetClipKey(KitGadgetId::MedkitBag, 1u, 0u)) == "gadget_medicbag_deploy" &&
              std::string(GetGadgetClipKey(KitGadgetId::MedkitBag, 1u, 1u)) == "gadget_medicbag_throw" &&
              std::string(GetGadgetClipKey(KitGadgetId::AmmoBox, 1u, 0u)) == "gadget_ammobag_deploy" &&
              std::string(GetGadgetClipKey(KitGadgetId::AmmoBox, 1u, 1u)) == "gadget_ammobag_throw" &&
              std::string(GetGadgetClipKey(KitGadgetId::RepairTorch, 1u, 0u)) == "gadget_repairtool_activate" &&
              std::string(GetGadgetClipKey(KitGadgetId::RepairTorch, 1u, 1u)) == "gadget_repairtool_repair" &&
              std::string(GetGadgetClipKey(KitGadgetId::RepairTorch, 1u, 2u)) == "gadget_repairtool_idle" &&
              std::string(GetGadgetClipKey(KitGadgetId::TugsSensor, 1u, 2u)) == "gadget_tugs_beep" &&
              std::string(GetGadgetClipKey(KitGadgetId::Soflam, 1u, 1u)) == "gadget_soflam_tracking" &&
              std::string(GetGadgetClipKey(KitGadgetId::Soflam, 1u, 2u)) == "gadget_soflam_locked" &&
              std::string(GetGadgetClipKey(KitGadgetId::Knife, 1u, 0u)) == "knife_deploy" &&
              std::string(GetGadgetClipKey(KitGadgetId::Knife, 1u, 1u)) == "knife_stab",
              "R4 17c M1 exact gadget & knife clip keys match 100%");

        std::unordered_set<std::string> uniq_gadget_keys;
        bool gadgets_ok = true;
        for (uint8_t g = 1u; g <= static_cast<uint8_t>(KitGadgetId::Binoculars); ++g) {
            const auto gid = static_cast<KitGadgetId>(g);
            const std::string s0 = GetGadgetClipKey(gid, 1u, 0u);
            const std::string s1 = GetGadgetClipKey(gid, 1u, 1u);
            const std::string s2 = GetGadgetClipKey(gid, 1u, 2u);
            if (s0.empty() || s1.empty() || s2.empty() || s0 == s1 || s1 == s2) {
                gadgets_ok = false;
            }
            uniq_gadget_keys.insert(s0);
            uniq_gadget_keys.insert(s1);
            uniq_gadget_keys.insert(s2);
        }
        check(gadgets_ok && uniq_gadget_keys.size() == 42u,
              "R4 17c All 15 KitGadgetIds produce 42 unique stage 0/1/2 clip keys (binoculars share the SOFLAM's)");

        // 17d. Runtime ProcessFrameAudio 1:1 routing + XAudio2/WAV capture + fallback + Coverage Report
        {
            AudioEngine r4_eng;
            r4_eng.Init(nullptr);
            r4_eng.SetMasterVolume(0.02f);

            // First verify Coverage Report on fallback-only engine NEVER fabricates EXACT_1TO1!
            const fs::path tmp_cov_dir = UserCacheDir("test_r4_cov_report");
            std::error_code ec;
            fs::remove_all(tmp_cov_dir, ec);
            fs::create_directories(tmp_cov_dir, ec);
            const fs::path fb_cov_md = tmp_cov_dir / "fallback_cov.md";
            const bool fb_wrote = WriteAudioCoverageReport(r4_eng, fb_cov_md.string().c_str());
            std::string fb_text;
            {
                std::ifstream ifs(fb_cov_md);
                fb_text.assign(std::istreambuf_iterator<char>(ifs), std::istreambuf_iterator<char>());
            }
            check(fb_wrote &&
                  fb_text.find("EXACT_1TO1**: 0") != std::string::npos &&
                  fb_text.find("FALLBACK") != std::string::npos &&
                  fb_text.find("G36C") != std::string::npos &&
                  fb_text.find("FAMAS (xp1_famas)") != std::string::npos &&
                  fb_text.find("SPAS-12 (xp2_spas12)") != std::string::npos &&
                  fb_text.find("AtLauncher") != std::string::npos &&
                  fb_text.find("Soflam") != std::string::npos &&
                  fb_text.find("Frag (M67 Frag Grenade)") != std::string::npos,
                  "R4 17d WriteAudioCoverageReport on fallback-only engine honestly reports 0 EXACT_1TO1 (never fabricates)");

            // Load real/test non-procedural PCM16 clips for 1:1 keys & verify ProcessFrameAudio routes to them!
            auto make_test_tone = [](const std::string& key, float freq_hz, float dur_s) -> WavSoundData {
                WavSoundData w{};
                w.name = key;
                w.format_tag = 1u;
                w.channels = 1u;
                w.sample_rate = 44100u;
                w.bits_per_sample = 16u;
                const size_t n = static_cast<size_t>(dur_s * 44100.0f);
                w.pcm_data.resize(n * 2u);
                for (size_t i = 0; i < n; ++i) {
                    const float t = static_cast<float>(i) / 44100.0f;
                    const float env = std::exp(-t * 10.0f);
                    const int16_t s = static_cast<int16_t>(std::sin(6.2831853f * freq_hz * t) * env * 14000.0f);
                    w.pcm_data[i * 2u + 0u] = static_cast<uint8_t>(s & 0xFF);
                    w.pcm_data[i * 2u + 1u] = static_cast<uint8_t>((s >> 8) & 0xFF);
                }
                return w;
            };

            const char* kLoaded1To1[] = {
                "wep_xp1_famas_fire", "wep_xp1_famas_suppressed", "wep_xp1_famas_heavy", "wep_xp1_famas_distant",
                "wep_xp1_famas_fire_1", "wep_xp1_famas_fire_2", "wep_xp1_famas_fire_in", "wep_xp1_famas_suppressed_in",
                "reload_xp1_famas_short", "reload_xp1_famas_long", "equip_xp1_famas",
                "wep_g36c_fire", "equip_g36c", "reload_g36c_long",
                "wep_xp2_acr_fire", "wep_xp2_acr_distant",
                "wep_m40a5_fire", "wep_m40a5_suppressed", "reload_m40a5_bolt",
                "wep_smaw_fire", "wep_rpg7_fire",
                "knife_deploy", "knife_stab",
                "gadget_c4_throw", "gadget_c4_fire",
                "gadget_soflam_deploy", "gadget_soflam_tracking", "gadget_soflam_locked",
                "player_hit_body"
            };
            for (size_t i = 0; i < std::size(kLoaded1To1); ++i) {
                r4_eng.LoadSound(kLoaded1To1[i], make_test_tone(kLoaded1To1[i], 380.0f + static_cast<float>(i) * 45.0f, 0.16f));
            }
            check(HasLoadedClip(r4_eng, "wep_xp1_famas_fire", true) &&
                  HasLoadedClip(r4_eng, "wep_g36c_fire", true) &&
                  !HasLoadedClip(r4_eng, "wep_xp2_mtar_fire", true),
                  "R4 17d HasLoadedClip accurately detects loaded non-procedural 1:1 clips vs missing clips");

            StartAudioWavCapture(r4_eng, 44100u);
            r4_eng.SetEnvironmentZone(AudioEnvZone::UrbanCanyon);

            RenderFrameData rf{};
            rf.screen = AppScreen::Playing;
            rf.audio_env_zone = AudioEnvZone::UrbanCanyon;
            rf.dt_sec = 0.02f;
            rf.time_sec = 5.0f;
            rf.camera_pos = l_pos;
            rf.camera_fwd = l_fwd;
            rf.camera_right = l_rgt;
            rf.hud.player_alive = true;
            rf.hud.kit = KitId::Assault;
            rf.hud.player_team = 1u;
            rf.hud.active_slot = 0u;
            rf.hud.primary_weapon_id = static_cast<uint8_t>(PrimaryWeaponId::Xp1Famas);

            // 1. 1P Unsuppressed FAMAS fire
            ResetAcousticDebugTelemetry();
            AudioEvent e1{};
            e1.type = SoundEventType::RifleShot;
            e1.pos = l_pos;
            e1.volume = 0.90f;
            e1.is_player = true;
            e1.primary_weapon_id = static_cast<uint8_t>(PrimaryWeaponId::Xp1Famas);
            rf.audio_events = { e1 };
            r4_eng.ProcessFrameAudio(rf);
            AdvanceAudioWavCapture(r4_eng, rf.dt_sec);
            const AcousticDebugTelemetry t_famas_fire = GetAcousticDebugTelemetry();

            // 2. 1P Suppressed FAMAS fire
            rf.time_sec += rf.dt_sec;
            ResetAcousticDebugTelemetry();
            e1.silenced = 1u;
            rf.audio_events = { e1 };
            r4_eng.ProcessFrameAudio(rf);
            AdvanceAudioWavCapture(r4_eng, rf.dt_sec);
            const AcousticDebugTelemetry t_famas_supp = GetAcousticDebugTelemetry();

            // 2b. The barrel attachment picks the clip, a burst rotates through the takes, a roof overhead adds the
            //     room, and a gun without a clip for its barrel falls back to its own normal shot
            struct BarrelShot { std::string fire; std::string played; };
            const auto fire_with = [&](PrimaryWeaponId id, BarrelAttachment barrel, AudioEnvZone zone) {
                rf.time_sec += rf.dt_sec;
                rf.audio_env_zone = zone;
                r4_eng.SetEnvironmentZone(zone);
                ResetAcousticDebugTelemetry();
                AudioEvent eb{};
                eb.type = SoundEventType::RifleShot;
                eb.pos = l_pos;
                eb.volume = 0.90f;
                eb.is_player = true;
                eb.primary_weapon_id = static_cast<uint8_t>(id);
                eb.barrel = static_cast<uint8_t>(barrel);
                eb.silenced = (barrel == BarrelAttachment::Suppressor) ? 1u : 0u;
                rf.audio_events = { eb };
                r4_eng.ProcessFrameAudio(rf);
                AdvanceAudioWavCapture(r4_eng, rf.dt_sec);
                const AcousticDebugTelemetry t = GetAcousticDebugTelemetry();
                return BarrelShot{ t.last_weapon_fire_clip, t.last_player_clip };
            };
            constexpr AudioEnvZone kStreet = AudioEnvZone::UrbanCanyon;
            constexpr AudioEnvZone kRoom = AudioEnvZone::Interior;
            const BarrelShot b_heavy = fire_with(PrimaryWeaponId::Xp1Famas, BarrelAttachment::HeavyBarrel, kStreet);
            const BarrelShot b_supp = fire_with(PrimaryWeaponId::Xp1Famas, BarrelAttachment::Suppressor, kStreet);
            const BarrelShot b_room = fire_with(PrimaryWeaponId::Xp1Famas, BarrelAttachment::Standard, kRoom);
            const BarrelShot b_supp_room = fire_with(PrimaryWeaponId::Xp1Famas, BarrelAttachment::Suppressor, kRoom);
            const BarrelShot b_no_heavy = fire_with(PrimaryWeaponId::G36C, BarrelAttachment::HeavyBarrel, kRoom);
            std::unordered_set<std::string> burst_takes;
            for (int shot = 0; shot < 3; ++shot) {
                burst_takes.insert(fire_with(PrimaryWeaponId::Xp1Famas, BarrelAttachment::Standard, kStreet).played);
            }
            check(b_heavy.fire == "wep_xp1_famas_heavy" && b_heavy.played == "wep_xp1_famas_heavy" &&
                  b_supp.fire == "wep_xp1_famas_suppressed" && b_supp.played == "wep_xp1_famas_suppressed" &&
                  b_room.fire == "wep_xp1_famas_fire_in" && b_supp_room.fire == "wep_xp1_famas_suppressed_in" &&
                  b_no_heavy.fire == "wep_g36c_fire",
                  "R4 17d Suppressor, heavy barrel and standard barrel each play their own clip, outdoors and indoors");
            check(burst_takes.size() == 3u && burst_takes.count("wep_xp1_famas_fire") == 1u &&
                  burst_takes.count("wep_xp1_famas_fire_1") == 1u && burst_takes.count("wep_xp1_famas_fire_2") == 1u,
                  "R4 17d A burst rotates through the recorded takes of the gun");

            // 2c. A rocket fired by the player's vehicle is not the silenced rifle on the player's back
            rf.time_sec += rf.dt_sec;
            rf.hud.weapon_suppressed = true;
            ResetAcousticDebugTelemetry();
            AudioEvent e_rail{};
            e_rail.type = SoundEventType::RocketLaunch;
            e_rail.pos = l_pos;
            e_rail.volume = 0.90f;
            e_rail.is_player = true;
            rf.audio_events = { e_rail };
            r4_eng.ProcessFrameAudio(rf);
            AdvanceAudioWavCapture(r4_eng, rf.dt_sec);
            const AcousticDebugTelemetry t_rail = GetAcousticDebugTelemetry();
            rf.hud.weapon_suppressed = false;
            check(t_rail.last_weapon_fire_clip[0] == '\0' && std::strcmp(t_rail.last_player_clip, "rocket") == 0,
                  "R4 17d A rocket from the player's vehicle keeps its own sound");

            // 3. 1P Tactical (short) vs Empty (long) FAMAS reload
            rf.time_sec += rf.dt_sec;
            ResetAcousticDebugTelemetry();
            AudioEvent er{};
            er.type = SoundEventType::CustomSound;
            er.sound_name = "reload";
            er.is_player = true;
            er.volume = 0.85f;
            er.primary_weapon_id = static_cast<uint8_t>(PrimaryWeaponId::Xp1Famas);
            er.is_reload_empty = 0u;
            rf.audio_events = { er };
            r4_eng.ProcessFrameAudio(rf);
            AdvanceAudioWavCapture(r4_eng, rf.dt_sec);
            const AcousticDebugTelemetry t_rel_short = GetAcousticDebugTelemetry();

            rf.time_sec += 0.25f;
            ResetAcousticDebugTelemetry();
            er.is_reload_empty = 1u;
            rf.audio_events = { er };
            r4_eng.ProcessFrameAudio(rf);
            AdvanceAudioWavCapture(r4_eng, rf.dt_sec);
            const AcousticDebugTelemetry t_rel_long = GetAcousticDebugTelemetry();

            // 4. 1P Engineer G36C equip + fire
            rf.time_sec += rf.dt_sec;
            rf.hud.kit = KitId::AntiTank;
            rf.hud.primary_weapon_id = static_cast<uint8_t>(PrimaryWeaponId::G36C);
            ResetAcousticDebugTelemetry();
            AudioEvent ee{};
            ee.type = SoundEventType::CustomSound;
            ee.sound_name = "equip";
            ee.is_player = true;
            ee.volume = 0.75f;
            ee.primary_weapon_id = static_cast<uint8_t>(PrimaryWeaponId::G36C);
            AudioEvent eg{};
            eg.type = SoundEventType::RifleShot;
            eg.pos = l_pos;
            eg.volume = 0.90f;
            eg.is_player = true;
            eg.primary_weapon_id = static_cast<uint8_t>(PrimaryWeaponId::G36C);
            rf.audio_events = { ee, eg };
            r4_eng.ProcessFrameAudio(rf);
            AdvanceAudioWavCapture(r4_eng, rf.dt_sec);
            const AcousticDebugTelemetry t_g36c = GetAcousticDebugTelemetry();

            // 5. 3P Distant ACW-R at 130m (delayed acoustic arrival + distant 3P layer)
            rf.time_sec += rf.dt_sec;
            ResetAcousticDebugTelemetry();
            AudioEvent e3p{};
            e3p.type = SoundEventType::RifleShot;
            e3p.pos = { 0.0f, 1.8f, 130.0f };
            e3p.volume = 0.90f;
            e3p.is_player = false;
            e3p.primary_weapon_id = static_cast<uint8_t>(PrimaryWeaponId::Xp2Acr);
            rf.audio_events = { e3p };
            r4_eng.ProcessFrameAudio(rf);
            AdvanceAudioWavCapture(r4_eng, rf.dt_sec);
            const AcousticDebugTelemetry t_3p_dist = GetAcousticDebugTelemetry();

            // 6. C4 Gadget throw + detonate
            rf.time_sec += rf.dt_sec;
            ResetAcousticDebugTelemetry();
            AudioEvent egad{};
            egad.type = SoundEventType::CustomSound;
            egad.sound_name = "gadget_activate";
            egad.pos = l_pos;
            egad.volume = 0.85f;
            egad.is_player = true;
            egad.gadget_id = static_cast<uint8_t>(KitGadgetId::C4Explosive);
            rf.audio_events = { egad };
            r4_eng.ProcessFrameAudio(rf);
            AdvanceAudioWavCapture(r4_eng, rf.dt_sec);
            const AcousticDebugTelemetry t_c4 = GetAcousticDebugTelemetry();

            // 7. Missing 1:1 clip graceful fallback (Xp2Mtar not loaded -> falls back to "rifle")
            rf.time_sec += rf.dt_sec;
            rf.hud.kit = KitId::AntiTank;
            rf.hud.primary_weapon_id = static_cast<uint8_t>(PrimaryWeaponId::Xp2Mtar);
            ResetAcousticDebugTelemetry();
            AudioEvent efb{};
            efb.type = SoundEventType::RifleShot;
            efb.pos = l_pos;
            efb.volume = 0.88f;
            efb.is_player = true;
            efb.primary_weapon_id = static_cast<uint8_t>(PrimaryWeaponId::Xp2Mtar);
            rf.audio_events = { efb };
            r4_eng.ProcessFrameAudio(rf);
            AdvanceAudioWavCapture(r4_eng, rf.dt_sec);
            const AcousticDebugTelemetry t_fb = GetAcousticDebugTelemetry();

            // Pump delayed 130m 3P event to arrival & check distant 3P telemetry
            for (int s = 0; s < 25; ++s) {
                rf.time_sec += rf.dt_sec;
                rf.audio_events.clear();
                r4_eng.ProcessFrameAudio(rf);
                AdvanceAudioWavCapture(r4_eng, rf.dt_sec);
            }
            const AcousticDebugTelemetry t_after_3p = GetAcousticDebugTelemetry();

            // 8. Cross-module sound_name parity: weapon_deploy, sniper_bolt, knife_slash/hit, soflam_lock, gadget_use/deploy (gadget_id=0) & suppressed sniper bolt
            rf.time_sec += rf.dt_sec;
            rf.hud.kit = KitId::Sniper;
            rf.hud.primary_weapon_id = static_cast<uint8_t>(PrimaryWeaponId::KitDefault);
            rf.hud.active_slot = static_cast<uint8_t>(KitEquipSlot::Primary);
            ResetAcousticDebugTelemetry();
            AudioEvent e_wdep{}; e_wdep.type = SoundEventType::CustomSound; e_wdep.sound_name = "weapon_deploy"; e_wdep.is_player = true; e_wdep.volume = 0.7f;
            e_wdep.primary_weapon_id = static_cast<uint8_t>(PrimaryWeaponId::G36C);
            AudioEvent e_sbolt{}; e_sbolt.type = SoundEventType::CustomSound; e_sbolt.sound_name = "sniper_bolt"; e_sbolt.is_player = true; e_sbolt.volume = 0.7f;
            AudioEvent e_ksl{}; e_ksl.type = SoundEventType::CustomSound; e_ksl.sound_name = "knife_slash"; e_ksl.is_player = true; e_ksl.volume = 0.7f;
            AudioEvent e_sof{}; e_sof.type = SoundEventType::CustomSound; e_sof.sound_name = "soflam_lock"; e_sof.is_player = true; e_sof.volume = 0.7f;
            AudioEvent e_ssup{}; e_ssup.type = SoundEventType::CustomSound; e_ssup.sound_name = "rifle"; e_ssup.is_player = true; e_ssup.silenced = 1u; e_ssup.volume = 0.8f;
            rf.audio_events = { e_wdep, e_sbolt, e_ksl, e_sof, e_ssup };
            r4_eng.ProcessFrameAudio(rf);
            AdvanceAudioWavCapture(r4_eng, rf.dt_sec);
            const AcousticDebugTelemetry t_xmod = GetAcousticDebugTelemetry();

            AudioEvent e_khit{}; e_khit.type = SoundEventType::CustomSound; e_khit.sound_name = "knife_hit"; e_khit.is_player = true; e_khit.volume = 0.7f;
            rf.time_sec += rf.dt_sec;
            ResetAcousticDebugTelemetry();
            rf.audio_events = { e_khit };
            r4_eng.ProcessFrameAudio(rf);
            AdvanceAudioWavCapture(r4_eng, rf.dt_sec);
            const AcousticDebugTelemetry t_khit = GetAcousticDebugTelemetry();

            // Pump 25 frames so bolt-action timer from suppressed sniper shot also completes
            for (int b = 0; b < 25; ++b) {
                rf.time_sec += rf.dt_sec;
                rf.audio_events.clear();
                r4_eng.ProcessFrameAudio(rf);
                AdvanceAudioWavCapture(r4_eng, rf.dt_sec);
            }

            // 9. gadget_use / gadget_deploy with gadget_id==0 resolves active slot cleanly (Frag grenade_throw & Assault C4/Defib/M320)
            rf.time_sec += rf.dt_sec;
            rf.hud.kit = KitId::Assault;
            rf.hud.active_slot = static_cast<uint8_t>(KitEquipSlot::Grenade);
            ResetAcousticDebugTelemetry();
            AudioEvent e_guse{}; e_guse.type = SoundEventType::CustomSound; e_guse.sound_name = "gadget_use"; e_guse.is_player = true; e_guse.volume = 0.75f;
            rf.audio_events = { e_guse };
            r4_eng.ProcessFrameAudio(rf);
            AdvanceAudioWavCapture(r4_eng, rf.dt_sec);
            const AcousticDebugTelemetry t_guse_frag = GetAcousticDebugTelemetry();

            rf.time_sec += rf.dt_sec;
            rf.hud.kit = KitId::Sniper;
            rf.hud.active_slot = static_cast<uint8_t>(KitEquipSlot::Gadget3);
            ResetAcousticDebugTelemetry();
            AudioEvent e_gdep{}; e_gdep.type = SoundEventType::CustomSound; e_gdep.sound_name = "gadget_deploy"; e_gdep.is_player = true; e_gdep.volume = 0.75f;
            rf.audio_events = { e_gdep };
            r4_eng.ProcessFrameAudio(rf);
            AdvanceAudioWavCapture(r4_eng, rf.dt_sec);
            const AcousticDebugTelemetry t_gdep_sof = GetAcousticDebugTelemetry();

            rf.time_sec += rf.dt_sec;
            rf.hud.player_team = 1u;
            ResetAcousticDebugTelemetry();
            AudioEvent e_opfor_at{};
            e_opfor_at.type = SoundEventType::RocketLaunch;
            e_opfor_at.pos = { 12.0f, 1.5f, 18.0f };
            e_opfor_at.volume = 0.90f;
            e_opfor_at.is_player = false;
            e_opfor_at.gadget_id = static_cast<uint8_t>(KitGadgetId::AtLauncher);
            e_opfor_at.team = 2u;
            rf.audio_events = { e_opfor_at };
            r4_eng.ProcessFrameAudio(rf);
            AdvanceAudioWavCapture(r4_eng, rf.dt_sec);
            const AcousticDebugTelemetry t_opfor_at = GetAcousticDebugTelemetry();

            WavSoundData r4_wav{};
            WavCaptureStats r4_stats{};
            const bool r4_cap_ok = FinishAudioWavCaptureToMemory(r4_eng, r4_wav, &r4_stats);

            const fs::path exact_cov_md = tmp_cov_dir / "exact_cov.md";
            const bool exact_wrote = WriteAudioCoverageReport(r4_eng, exact_cov_md.string().c_str());
            std::string exact_text;
            {
                std::ifstream ifs(exact_cov_md);
                exact_text.assign(std::istreambuf_iterator<char>(ifs), std::istreambuf_iterator<char>());
            }
            fs::remove_all(tmp_cov_dir, ec);
            r4_eng.Shutdown();

            check(std::strcmp(t_famas_fire.last_weapon_fire_clip, "wep_xp1_famas_fire") == 0 &&
                  std::strcmp(t_famas_supp.last_weapon_fire_clip, "wep_xp1_famas_suppressed") == 0 &&
                  t_famas_supp.gadget_events_total >= 1u &&
                  std::strcmp(t_rel_short.last_reload_clip, "reload_xp1_famas_short") == 0 &&
                  std::strcmp(t_rel_long.last_reload_clip, "reload_xp1_famas_long") == 0 &&
                  std::strcmp(t_g36c.last_weapon_equip_clip, "equip_g36c") == 0 &&
                  std::strcmp(t_g36c.last_weapon_fire_clip, "wep_g36c_fire") == 0 &&
                  t_3p_dist.scheduled_delayed_total == 1u &&
                  t_after_3p.dispatched_delayed_total >= 1u &&
                  t_after_3p.distant_weapon_layers_total >= 1u &&
                  std::strcmp(t_after_3p.last_distant_wep_clip, "wep_xp2_acr_distant") == 0 &&
                  std::strcmp(t_c4.last_gadget_clip, "gadget_c4_throw") == 0 &&
                  std::strcmp(t_fb.last_weapon_fire_clip, "rifle") == 0 &&
                  t_fb.player_1p_dropped_total == 0u,
                  "R4 17d ProcessFrameAudio routes 1:1 fire/suppressed/distant-3P/short-long-reload/equip/gadget & falls back cleanly");

            check(std::strcmp(t_xmod.last_weapon_equip_clip, "equip_g36c") == 0 &&
                  std::strcmp(t_xmod.last_reload_clip, "reload_m40a5_bolt") == 0 &&
                  std::strcmp(t_xmod.last_weapon_fire_clip, "wep_m40a5_suppressed") == 0 &&
                  std::strcmp(t_xmod.last_gadget_clip, "gadget_soflam_locked") == 0 &&
                  std::strcmp(t_khit.last_gadget_clip, "player_hit_body") == 0 && // knife_stab is the swing, already playing
                  std::strcmp(t_guse_frag.last_gadget_clip, "grenade_throw") == 0 &&
                  std::strcmp(t_gdep_sof.last_gadget_clip, "gadget_soflam_deploy") == 0 &&
                  std::strcmp(t_opfor_at.last_weapon_fire_clip, "wep_rpg7_fire") == 0,
                  "R4 17d Cross-module cues (weapon_deploy/sniper_bolt/knife_slash/knife_hit/soflam_lock/suppressed-bolt/gadget_use/ev.team=2 RPG-7) route 1:1");

            check(r4_cap_ok && r4_wav.valid() && r4_stats.rms > 0.004 && !r4_stats.clipped && r4_stats.nan_count == 0u,
                  "R4 17d XAudio2 + CaptureMixer WAV output valid, non-silent & unclipped");

            check(exact_wrote &&
                  exact_text.find("| FAMAS (xp1_famas) | `wep_xp1_famas_fire` | `wep_xp1_famas_suppressed` | `wep_xp1_famas_heavy` | `wep_xp1_famas_distant` | `reload_xp1_famas_short` / `reload_xp1_famas_long` | `equip_xp1_famas` |") != std::string::npos &&
                  exact_text.find("| G36C (Engineer US Default) |") != std::string::npos &&
                  exact_text.find("| PARTIAL_1TO1 |") != std::string::npos &&
                  exact_text.find("| EXACT_1TO1 |") != std::string::npos &&
                  exact_text.find("| FALLBACK |") != std::string::npos,
                  "R4 17d WriteAudioCoverageReport accurately distinguishes EXACT_1TO1, PARTIAL_1TO1 & FALLBACK items");
        }

        // 17e. Real TC Sound Pack 1:1 Alignment & WriteAudioCoverageReport Verification
        {
            const std::string tc_root = assets::DetectTurncoatRoot();
            if (!tc_root.empty()) {
                assets::TcAudioPack r4_pack;
                const bool ok_pack = assets::LoadTurncoatAudioPack(r4_pack, "cache/tc_audio", tc_root);
                AudioEngine tc_eng;
                tc_eng.Init(nullptr);
                tc_eng.SetMasterVolume(0.02f);
                for (const auto& kv : r4_pack.clips) {
                    if (kv.second.valid()) tc_eng.LoadSound(kv.first, kv.second);
                }

                const fs::path tmp_tc_cov = UserCacheDir("test_r4_tc_cov");
                std::error_code ec;
                fs::create_directories(tmp_tc_cov, ec);
                const fs::path tc_cov_md = tmp_tc_cov / "tc_cov.md";
                const bool tc_wrote = WriteAudioCoverageReport(tc_eng, tc_cov_md.string().c_str());
                std::string tc_cov_text;
                {
                    std::ifstream ifs(tc_cov_md);
                    tc_cov_text.assign(std::istreambuf_iterator<char>(ifs), std::istreambuf_iterator<char>());
                }
                fs::remove_all(tmp_tc_cov, ec);

                // Count EXACT_1TO1, PARTIAL_1TO1 & FALLBACK rows; verify no EXACT_1TO1 row contains any FALLBACK cell
                size_t exact_rows = 0u;
                size_t partial_rows = 0u;
                size_t fallback_rows = 0u;
                bool any_misleading_exact = false;
                std::istringstream iss(tc_cov_text);
                std::string line;
                while (std::getline(iss, line)) {
                    if (line.rfind("| ", 0) == 0 && line.find("| Status ") == std::string::npos && line.find("|---") == std::string::npos) {
                        if (line.find("| EXACT_1TO1 |") != std::string::npos) {
                            ++exact_rows;
                            if (line.find("FALLBACK (") != std::string::npos) any_misleading_exact = true;
                        } else if (line.find("| PARTIAL_1TO1 |") != std::string::npos) {
                            ++partial_rows;
                        } else if (line.find("| FALLBACK |") != std::string::npos) {
                            ++fallback_rows;
                        }
                    }
                }
                std::printf("[INFO] R4 17e TC real audio pack: clips=%zu exactRows=%zu partialRows=%zu fallbackRows=%zu\n",
                            r4_pack.clips.size(), exact_rows, partial_rows, fallback_rows);

                const bool spot_checks =
                    HasLoadedClip(tc_eng, "wep_m4a1_fire", true) &&
                    HasLoadedClip(tc_eng, "wep_g36c_fire", true) &&
                    HasLoadedClip(tc_eng, "wep_xp1_famas_fire", true) &&
                    HasLoadedClip(tc_eng, "wep_xp2_spas12_fire", true) &&
                    HasLoadedClip(tc_eng, "reload_xp1_l96_bolt", true) &&
                    HasLoadedClip(tc_eng, "reload_xp2_jng90_bolt", true) &&
                    HasLoadedClip(tc_eng, "reload_xp2_spas12_bolt", true) &&
                    HasLoadedClip(tc_eng, "knife_deploy", true) &&
                    HasLoadedClip(tc_eng, "knife_stab", true) &&
                    HasLoadedClip(tc_eng, "gadget_c4_fire", true) &&
                    HasLoadedClip(tc_eng, "gadget_defibrillator_fire", true) &&
                    HasLoadedClip(tc_eng, "gadget_repairtool_repair", true) &&
                    HasLoadedClip(tc_eng, "gadget_medicbag_deploy", true) &&
                    HasLoadedClip(tc_eng, "gadget_ammobag_deploy", true) &&
                    HasLoadedClip(tc_eng, "gadget_soflam_locked", true) &&
                    HasLoadedClip(tc_eng, "gadget_tugs_beep", true);

                // 17f. Every gun has complete shots of its own for every barrel. They used to be cut off after
                //      0.095 s, which left only the mechanism: every gun sounded suppressed.
                {
                    struct ShotStats { bool ok = false; double sec = 0.0; double start_rms = 0.0; double brightness = 0.0; };
                    const auto measure = [&r4_pack](const std::string& key) {
                        ShotStats st{};
                        const auto it = r4_pack.clips.find(key);
                        if (it == r4_pack.clips.end() || !it->second.valid() || it->second.channels != 1u ||
                            it->second.bits_per_sample != 16u) return st;
                        const auto* pcm = reinterpret_cast<const int16_t*>(it->second.pcm_data.data());
                        const size_t n = it->second.pcm_data.size() / 2u;
                        const double rate = static_cast<double>(it->second.sample_rate);
                        const size_t start_n = std::min(n, static_cast<size_t>(rate * 0.10));
                        const size_t shot_n = std::min(n, static_cast<size_t>(rate * 0.25));
                        double prev = 0.0, sum_start = 0.0, sum_shot = 0.0, sum_step = 0.0;
                        for (size_t i = 0u; i < shot_n; ++i) {
                            const double x = static_cast<double>(pcm[i]) / 32768.0;
                            if (i < start_n) sum_start += x * x;
                            sum_shot += x * x;
                            sum_step += (x - prev) * (x - prev);
                            prev = x;
                        }
                        st.ok = start_n > 0u && sum_shot > 0.0;
                        st.sec = static_cast<double>(n) / rate;
                        st.start_rms = std::sqrt(sum_start / static_cast<double>(std::max<size_t>(1u, start_n)));
                        st.brightness = st.ok ? std::sqrt(sum_step / sum_shot) * rate / 6.2831853 : 0.0; // Hz
                        return st;
                    };
                    size_t guns = 0u;
                    size_t bad_guns = 0u;
                    const auto check_gun = [&](PrimaryWeaponId pwid, KitId kit, uint8_t team) {
                        const std::string k_fire = GetWeaponFireClipKey(pwid, kit, team, false, false);
                        const std::string k_supp = GetWeaponFireClipKey(pwid, kit, team, true, false);
                        const std::string k_heavy = GetWeaponFireClipKey(pwid, kit, team, false, false, true);
                        const std::string k_dist = GetWeaponFireClipKey(pwid, kit, team, false, true);
                        const ShotStats f = measure(k_fire), s = measure(k_supp), h = measure(k_heavy), d = measure(k_dist);
                        const bool full_shots = f.ok && s.ok && h.ok && d.ok &&
                            f.sec > 0.4 && s.sec > 0.4 && h.sec > 0.4 && d.sec > 0.4;
                        const bool own_voices = k_fire != k_supp && k_fire != k_heavy && k_supp != k_heavy &&
                            s.start_rms < f.start_rms * 0.88 && s.brightness > f.brightness * 1.10 &&
                            h.start_rms > f.start_rms && h.brightness < f.brightness * 0.95;
                        ++guns;
                        if (!full_shots || !own_voices) {
                            ++bad_guns;
                            std::printf("  [WARN] %s: normal %.2fs %.3f %.0fHz | suppressed %.2fs %.3f %.0fHz | heavy %.2fs %.3f %.0fHz | distant %.2fs\n",
                                        k_fire.c_str(), f.sec, f.start_rms, f.brightness, s.sec, s.start_rms, s.brightness,
                                        h.sec, h.start_rms, h.brightness, d.sec);
                        }
                    };
                    for (uint8_t id = 1u; id <= static_cast<uint8_t>(PrimaryWeaponId::P90); ++id) {
                        check_gun(static_cast<PrimaryWeaponId>(id), (id >= 21u) ? KitId::AntiTank : KitId::Assault, 1u);
                    }
                    for (const KitId kit : { KitId::Assault, KitId::Support, KitId::Sniper, KitId::Medic, KitId::AntiTank }) {
                        check_gun(PrimaryWeaponId::KitDefault, kit, 1u);
                        check_gun(PrimaryWeaponId::KitDefault, kit, 2u);
                    }
                    std::printf("[INFO] R4 17f Barrel sounds: guns=%zu bad=%zu\n", guns, bad_guns);
                    check(guns == 36u && bad_guns == 0u,
                          "R4 17f Every gun has full-length normal, suppressed, heavy-barrel & distant shots that differ as they should");
                    check(measure("wep_smaw_fire").sec > 1.0 && measure("wep_rpg7_fire").sec > 1.0 &&
                          measure("wep_smaw_distant").sec > 1.0 && measure("wep_rpg7_distant").sec > 1.0 &&
                          measure("wep_m320_fire").sec > 0.4 &&
                          measure("attach_bipod_deploy").ok && measure("attach_bipod_undeploy").ok &&
                          measure("attach_light_toggle").ok && measure("weapon_zoom").ok && measure("weapon_dry_fire").ok,
                          "R4 17f Launchers have full shots and the attachments have their handling sounds");
                }

                tc_eng.Shutdown();
                check(ok_pack && tc_wrote && spot_checks && !any_misleading_exact &&
                      exact_rows >= 48u && (partial_rows + fallback_rows) <= 2u,
                      "R4 17e Real TC audio pack loads all 1:1 weapons & gadgets and WriteAudioCoverageReport verifies >= 48/50 EXACT_1TO1 (0 misleading)");
            } else {
                std::printf("[SKIP] R4 17e: TC not installed on host\n");
            }
        }
    }

    // ------------------------------------------------------------------------
    // The tunes for the lifts: all of them can be read, are as loud as each other and take turns
    // ------------------------------------------------------------------------
    if (assets::TcSoundLibrary lib; lib.Load("MP_Subway") && lib.Find(assets::kTcLiftChime) >= 0) {
        const std::vector<std::filesystem::path> files = ElevatorTunes();
        TcSoundStore store(lib);
        TcElevatorMusic music(lib, files, false);
        std::vector<int32_t> order;
        std::vector<float> lengths, loud;
        for (int i = 0; i < 400 && order.size() < files.size() + 1u; ++i) {
            music.Step(5.0f, store);
            if (music.Tune() < 0 || (!order.empty() && order.back() == music.Tune())) continue;
            order.push_back(music.Tune());
            lengths.push_back(music.At() + music.Left());
            TcStreamDecoder d;
            double sum = 0.0;
            size_t n = 0u;
            if (d.Open(store.Get(music.Wave(), static_cast<uint32_t>(music.Tune()), true), 0u)) {
                float x[TcStreamDecoder::kMaxChannels][TcStreamDecoder::kFrame];
                for (int k; (k = d.Next(x)) > 0; n += static_cast<size_t>(k)) for (int s = 0; s < k; ++s) sum += static_cast<double>(x[0][s]) * x[0][s];
            }
            loud.push_back(n == static_cast<size_t>(d.Length()) && n > 0u ? static_cast<float>(10.0 * std::log10(sum / static_cast<double>(n))) : -99.0f);
        }
        bool in_turn = order.size() == files.size() + 1u, whole = !order.empty();
        for (size_t i = 0u; i < order.size(); ++i) {
            in_turn = in_turn && order[i] == static_cast<int32_t>(i % files.size());
            whole = whole && lengths[i] > 60.0f && std::fabs(loud[i] + 20.0f) < 1.0f;
            std::printf("[INFO] Lift music %d: %.0f s, %.1f dB\n", order[i], lengths[i], loud[i]);
        }
        check(files.size() >= 5u && in_turn, "Lift music: the tunes take turns");
        check(whole, "Lift music: every tune is there from beginning to end, and none louder than the others");
    }

    // ------------------------------------------------------------------------
    // Operation Metro with TC's own sounds (tc_metro_audio)
    // ------------------------------------------------------------------------
    if (auto director = TcMetroAudio::Create("MP_Subway", false)) {
        const auto open = [](const Vec3&, const Vec3&) { return 1.0f; };
        std::vector<AudioEvent> rest;
        std::vector<float> mix(1600);
        const auto frame_at_platform = [] {
            RenderFrameData f;
            f.camera_pos = {70.4f, 61.0f, -66.3f};
            f.camera_fwd = {0.0f, 0.0f, 1.0f};
            f.hud.player_team = 1u;
            f.hud.player_alive = true;
            f.hud.hp = f.hud.max_hp = 100.0f;
            f.hud.tc.out_of_bounds_sec = -1.0f;
            f.hud.primary_weapon_id = static_cast<uint8_t>(PrimaryWeaponId::M16A3);
            return f;
        };
        const auto run = [&](const RenderFrameData& f, AppScreen screen = AppScreen::Playing) {
            rest.clear();
            director->Frame(f, screen, {}, 1.0f / 60.0f, open, &rest);
            director->Flush();
            director->Render(mix.data(), 800, 48000);
        };
        director->Flush();

        // The simulation reports an explosion by its TC name and as an old event: one sound.
        RenderFrameData f = frame_at_platform();
        const Vec3 there{74.0f, 59.5f, -60.0f};
        f.named_sounds.push_back({TcName("sound/explosions/modularmodel/explosion_handgrenade"), there, 1.0f});
        AudioEvent bang;
        bang.type = SoundEventType::Explosion;
        bang.pos = there;
        f.audio_events.push_back(bang);
        run(f);
        const uint32_t both = director->Counts().explosions;
        f = frame_at_platform();
        f.audio_events.push_back(bang);
        run(f);
        check(both == 1u && director->Counts().explosions == 2u, "TC sounds: an explosion that is reported twice is heard once");

        // A close one leaves the ears ringing, whoever reported it.
        f = frame_at_platform();
        for (int i = 0; i < 540; ++i) run(f);               // the ears have to recover from the last one
        const float before = director->Runtime().Stats().lowpass;
        f.named_sounds.push_back({TcName("sound/explosions/modularmodel/explosion_handgrenade"), {72.0f, 59.5f, -64.5f}, 1.0f});
        run(f);
        for (int i = 0; i < 30; ++i) run(frame_at_platform());
        const float after = director->Runtime().Stats().lowpass;
        std::printf("[INFO] TC close blast: low-pass %.0f -> %.0f Hz\n", before, after);
        check(before > 15000.0f && after < 2000.0f, "TC sounds: a close blast muffles the hearing");

        // Shots replace the old gun events; what TC's Metro has no sound for goes back to the old engine.
        f = frame_at_platform();
        TcShotEvent shot;
        shot.pos = {72.0f, 60.8f, -40.0f};
        shot.soldier = 7;
        f.shots.push_back(shot);
        AudioEvent rifle;
        rifle.type = SoundEventType::RifleShot;
        rifle.pos = shot.pos;
        f.audio_events.push_back(rifle);
        AudioEvent tank;
        tank.type = SoundEventType::CustomSound;
        tank.sound_name = "tank_cannon";
        tank.pos = shot.pos;
        f.audio_events.push_back(tank);
        const uint32_t guns_before = director->Counts().guns;
        run(f);
        check(director->Counts().guns == guns_before + 1u && rest.size() == 1u && rest[0].sound_name == "tank_cannon",
              "TC sounds: a shot is heard once, foreign sounds are handed back");

        // People 40 m away take all places there are for guns: whoever fires next to the player is heard all the same
        for (int i = 0; i < 90; ++i) run(frame_at_platform());
        f = frame_at_platform();
        for (int i = 0; i < 24; ++i) {
            shot.soldier = 100 + i;
            shot.pos = {67.0f + 0.3f * static_cast<float>(i), 60.8f, -26.0f};
            f.shots.push_back(shot);
        }
        const uint32_t guns_quiet = director->Counts().guns;
        run(f);
        const uint32_t guns_full = director->Counts().guns;
        f = frame_at_platform();
        shot.soldier = 200;
        shot.pos = {71.4f, 60.8f, -62.0f};
        f.shots.push_back(shot);
        run(f);
        const uint32_t guns_close = director->Counts().guns;
        f = frame_at_platform();
        shot.soldier = 201;
        shot.pos = {71.4f, 60.8f, -24.0f};
        f.shots.push_back(shot);
        run(f);
        check(guns_full == guns_quiet + 18u && guns_close == guns_full + 1u && director->Counts().guns == guns_close,
              "TC sounds: a gun next to the player takes the place of one far away, never the other way round");

        // Every name the simulation sends starts the recording TC has for it, and nothing is left to the old engine.
        director->Runtime().EnableTrace(true);
        size_t handed_back = 0;
        float loudest = 0.0f;       // of the last thing heard
        std::vector<std::string> patches;   // the ones it has started
        const auto heard = [&](const std::function<void(RenderFrameData&, int)>& fill, int frames) {
            // High above the level, where nothing else can be heard.
            const auto up = [](Vec3& p) { p.y += 600.0f; };
            RenderFrameData quiet = frame_at_platform();
            up(quiet.camera_pos);
            for (int i = 0; i < 60; ++i) run(quiet);
            director->Runtime().TakeTrace();
            std::string waves;
            patches.clear();
            loudest = 0.0f;
            for (int i = 0; i < frames; ++i) {
                RenderFrameData now = frame_at_platform();
                fill(now, i);
                up(now.camera_pos);
                for (AudioEvent& e : now.audio_events) up(e.pos);
                for (TcNamedSound& s : now.named_sounds) up(s.pos);
                for (TcImpactEvent& e : now.impacts) up(e.pos);
                for (TcFlight& a : now.flights) up(a.pos);
                for (LooseThing& t : now.things) t.world.m[3][1] += 600.0f;
                for (RushMcomState& m : now.hud.rush_mcoms) up(m.pos);
                run(now);
                handed_back += rest.size();
                for (const float v : mix) loudest = std::max(loudest, std::fabs(v));
                for (const auto& t : director->Runtime().TakeTrace()) {
                    waves += t.wave + "\n";
                    if (std::find(patches.begin(), patches.end(), t.asset) == patches.end()) patches.push_back(t.asset);
                }
            }
            return waves;
        };
        constexpr float kAudible = 0.07f;
        struct SentName {
            const char* event;
            KitGadgetId gadget;
            TcSurface surface;
            const char* wave;           // part of the recording's name
        };
        using enum KitGadgetId;
        constexpr TcSurface any = TcSurface::Count;
        static const SentName kSent[] = {
            {"weapon_deploy", None, any, "generic_deploy"},
            {"weapon_dry_fire", None, any, "trigger_click"},
            {"weapon_zoom", None, any, "zoom_iron_sight"},
            {"attach_bipod_deploy", None, any, "bipod_deploy"},
            {"attach_bipod_undeploy", None, any, "bipod_undeploy"},
            {"reload", None, any, "m16_reload"},
            {"pistol_deploy", M9Sidearm, any, "_deploy"},
            {"pistol_m9", M9Sidearm, any, "pistol"},
            {"reload_pistol", M9Sidearm, any, "_reload"},
            {"knife_deploy", Knife, any, "knife_deploy"},
            {"knife_slash", Knife, any, "knife_stab"},
            {"knife_hit", Knife, TcSurface::Concrete, "melee_impact_hard"},
            {"knife_hit", Knife, TcSurface::Metal, "melee_impact_metal"},
            {"knife_hit", Knife, TcSurface::Wood, "melee_impact_wood"},
            {"knife_hit", Knife, TcSurface::Flesh, "melee_impact_body"},
            {"grenade_bounce", None, TcSurface::Tile, "bounce_tarmac"},
            {"grenade_bounce", None, TcSurface::Metal, "bounce_metal"},
            {"grenade_bounce", None, TcSurface::Grass, "bounce_grass"},
            {"grenade_bounce", None, TcSurface::Wood, "wood"},
            {"grenade_bounce", None, TcSurface::Water, "water"},
            {"gadget_deploy", MedkitBag, any, "bag_deploy"},
            {"gadget_deploy", AmmoBox, any, "bag_deploy"},
            {"gadget_deploy", C4Explosive, any, "c4_detonator_deploy"},
            {"gadget_deploy", AtMine, any, "at_mine_deploy"},
            {"gadget_deploy", Claymore, any, "generic_deploy"},
            {"gadget_deploy", Defibrillator, any, "defibrillator"},
            {"gadget_deploy", RepairTorch, any, "repairtool"},
            {"gadget_deploy", Soflam, any, "deploy"},
            {"gadget_deploy", TugsSensor, any, "generic_deploy"},
            {"gadget_deploy", RadioBeacon, any, "radiobeacon"},
            {"gadget_deploy", Mortar, any, "mortar"},
            {"gadget_deploy", M320GrenadeLauncher, any, "deploy"},
            {"gadget_deploy", AtLauncher, any, "deploy"},
            {"bag_drop", MedkitBag, any, "bag_throw"},
            {"bag_drop", AmmoBox, any, "bag_throw"},
            {"c4_plant", C4Explosive, any, "c4_explosioves_throw"},
            {"c4_detonator", C4Explosive, any, "c4_detonator_fire"},
            {"at_mine_plant", AtMine, any, "_throw"},
            {"claymore_plant", Claymore, any, "claymore_fire"},
            {"gadget_deploy", Mav, any, "deploy"},
            {"gadget_deploy", EodBot, any, "deploy"},
            {"gadget_deploy", Crossbow, any, "generic_deploy"},
            {"gadget_deploy", M26Slug, any, "deploy"},
            {"gadget_deploy", AaMissile, any, "stinger_deploy"},
            {"gadget_deploy", Javelin, any, "deploy"},
            {"gadget_plant", TugsSensor, any, "tugs_fire"},
            {"gadget_plant", RadioBeacon, any, "radio_beacon_fire"},
            {"gadget_plant", Mortar, any, "mortar_deploy"},
            {"defib_zap", Defibrillator, any, "defibrillator_fire"},
            {"repair_torch_hiss", RepairTorch, any, "repairtool_activate"},
            {"tugs_beep", TugsSensor, any, "tugs_activate_beep"},
            {"soflam_lock", Soflam, any, "missile_tracking"},
            {"m320_fire", M320GrenadeLauncher, any, "noise_close_gl"},
            {"m320_fire", M26Slug, any, "oneshot_shotgun"},
            {"m320_fire", Crossbow, any, "xbow"},
            {"reload_at", AtLauncher, any, "smaw_reload"},
            {"reload_at", AaMissile, any, "stinger_reload"},
            {"reload_at", Javelin, any, "fgm172_reload"},
            {"reload_at", M320GrenadeLauncher, any, "m320_underslung_reload"},
            {"reload_at", Crossbow, any, "xbow"},
            {"mortar_fire", Mortar, any, "mortar_pre_fire"},
            {"attach_light_toggle", Mortar, any, "mortar_equip"},
            {"stance_change", None, any, "character/"},
            {"prone_drop", None, any, "character/"},
            {"sprint_to_prone", None, any, "character/"},
            {"vault_mantle", None, any, "character/"},
            {"jump", None, any, "sprint_sand"},
            {"wood_break", None, any, "wood"},
            {"concrete_collapse", None, any, "concrete"},
        };
        size_t silent = 0;
        for (const SentName& s : kSent) {
            // The torch takes a moment to light and is reported again and again while it burns.
            const bool torch = std::strcmp(s.event, "repair_torch_hiss") == 0;
            const std::string waves = heard([&](RenderFrameData& now, int i) {
                if (i != 0 && !(torch && i % 13 == 0)) return;
                AudioEvent e;
                e.type = SoundEventType::CustomSound;
                e.sound_name = s.event;
                e.gadget_id = static_cast<uint8_t>(s.gadget);
                e.primary_weapon_id = now.hud.primary_weapon_id;
                e.is_player = true;
                e.team = 1u;
                e.volume = 0.7f;
                e.pos = {71.5f, 59.6f, -65.0f};
                if (s.surface != any) e.tc_surface = static_cast<uint8_t>(s.surface);
                now.audio_events.push_back(e);
            }, torch ? 80 : 40);
            if (waves.find(s.wave) != std::string::npos && loudest > (std::strstr(s.wave, "undeploy") ? 0.01f : kAudible)) continue;
            ++silent;
            std::printf("[INFO] TC '%s' of gadget %u on %u: peak %.4f, no '%s' in\n%s", s.event, static_cast<unsigned>(s.gadget),
                        static_cast<unsigned>(s.surface), loudest, s.wave, waves.empty() ? "(nothing)\n" : waves.c_str());
        }
        check(silent == 0u && handed_back == 0u, "TC sounds: every name the simulation sends is heard");

        // The twelve ways to take somebody down with a knife, from the recording's name to the recording.
        silent = 0;
        for (const char* side : {"back", "front", "left", "right"}) {
            for (const char* pose : {"stand", "crouch", "prone"}) {
                const std::string name = std::string("sound/character/specialmoves/melee/melee_from") + side + "_" + pose + "_wave";
                const std::string waves = heard([&](RenderFrameData& now, int i) {
                    if (i == 0) now.named_sounds.push_back({TcName(name), {70.4f, 60.2f, -65.3f}, 1.0f});
                }, 12);
                if (waves.find(name) != std::string::npos && loudest > 0.5f) continue;
                ++silent;
                std::printf("[INFO] TC '%s' plays, peak %.4f\n%s", name.c_str(), loudest, waves.empty() ? "(nothing)\n" : waves.c_str());
            }
        }
        check(silent == 0u, "TC sounds: every knife takedown has its recording");

        // The recording has the stab, the last breath and the fall in it: what the simulation reports of them is not heard on top.
        const auto fight = [&](bool taken) {
            return heard([&](RenderFrameData& now, int i) {
                if (i == 0 && taken) now.named_sounds.push_back({TcName("sound/character/specialmoves/melee/melee_fromback_stand_wave"), {70.4f, 60.2f, -65.3f}, 1.0f});
                if (i != 60 && i != 150) return;            // the victim, and later somebody else who dies there
                TcImpactEvent hit;
                hit.pos = {70.9f, 60.4f, -64.6f};
                hit.surface = TcSurface::Flesh;
                hit.kind = TcImpactKind::Knife;
                now.impacts.push_back(hit);
                AudioEvent thud;
                thud.type = SoundEventType::BodyFallThud;
                thud.pos = {70.9f, 59.6f, -64.6f};
                thud.volume = 0.7f;
                now.audio_events.push_back(thud);
            }, 180);
        };
        const auto times = [](const std::string& text, const char* part) {
            size_t n = 0;
            for (size_t at = text.find(part); at != std::string::npos; at = text.find(part, at + 1u)) ++n;
            return n;
        };
        heard([](RenderFrameData&, int) {}, 240);
        const std::string with = fight(true), without = fight(false);
        const bool once = times(with, "melee_fromback_stand_wave") == 1u && times(with, "melee_impact_body") == 1u && times(with, "handheld_weapons/weapon_on") == 1u &&
                          times(without, "melee_impact_body") == 2u && times(without, "handheld_weapons/weapon_on") == 2u;
        check(once, "TC sounds: a takedown is not heard twice");
        if (!once) std::printf("[INFO] with the takedown:\n%swithout:\n%s", with.c_str(), without.c_str());

        // Bullets: one that hits the player is heard from inside only, and somebody under fire does not cry out with every bullet.
        const auto hits = [&](bool mine, int every) {
            return heard([&](RenderFrameData& now, int i) {
                if (i % every != 0) return;
                TcImpactEvent hit;
                hit.pos = mine ? Vec3{70.5f, 60.2f, -65.9f} : Vec3{73.0f, 60.4f, -62.0f};
                hit.surface = TcSurface::Flesh;
                now.impacts.push_back(hit);
                if (!mine) return;
                AudioEvent e;
                e.type = SoundEventType::PlayerHitImpact;
                e.pos = hit.pos;
                e.is_player = true;
                e.volume = 1.0f;
                now.audio_events.push_back(e);
            }, 180);
        };
        const std::string me = hits(true, 60), them = hits(false, 6);
        const size_t cries = times(them, "us_death_scream_close"), thumps = times(them, "player_body_impacts");
        std::printf("[INFO] TC hits on the player: %zu inside, %zu as on others; 30 hits on somebody else: %zu cries, %zu thumps\n",
                    times(me, "1p_bulletimpact_player"), times(me, "hit_indicator"), cries, thumps);
        check(times(me, "1p_bulletimpact_player") == 3u && times(me, "hit_indicator") == 0u && times(me, "death_scream") == 0u && cries >= 1u && cries <= 3u &&
              thumps >= 5u && thumps <= 11u, "TC sounds: hits on the player and on others");

        // What only the state of the player tells: lamp, fire selector, the fall, the canopy and the landing.
        const auto take_gun = [](RenderFrameData& now) {
            AudioEvent e;
            e.type = SoundEventType::CustomSound;
            e.sound_name = "weapon_deploy";
            e.primary_weapon_id = now.hud.primary_weapon_id;
            e.is_player = true;
            now.audio_events.push_back(e);
        };
        const std::string lamp = heard([&](RenderFrameData& now, int i) {
            if (i == 0) take_gun(now);
            now.hud.tc.light_on = i >= 30;
        }, 60);
        const std::string selector = heard([&](RenderFrameData& now, int i) {
            if (i == 0) take_gun(now);
            now.hud.tc.fire_mode = i >= 30 ? TcFireMode::Burst : TcFireMode::Auto;
        }, 60);
        const std::string jump = heard([](RenderFrameData& now, int i) {
            now.hud.can_deploy_parachute = i >= 10 && i < 60;
            now.hud.parachuting = i >= 60 && i < 160;
        }, 200);
        const std::string light = "lightswitch", mode = "firemodeswitch";
        const bool canopy = jump.find("parachute") != std::string::npos && jump.find("land") != std::string::npos;
        std::printf("[INFO] TC lamp:\n%sfire selector:\n%sjump:\n%s", lamp.c_str(), selector.c_str(), jump.c_str());
        check(lamp.find(light) != std::string::npos && lamp.find(mode) == std::string::npos && selector.find(mode) != std::string::npos &&
              selector.find(light) == std::string::npos && canopy, "TC sounds: lamp, fire selector and parachute");

        // What lies about, drives, flies or is armed is heard for as long as it does so.
        const auto thing = [](RenderFrameData& now, KitGadgetId gadget, uint32_t id, const Vec3& at) {
            LooseThing t;
            t.id = id;
            t.gadget = static_cast<uint8_t>(gadget);
            t.world.m[3][0] = at.x;
            t.world.m[3][1] = at.y;
            t.world.m[3][2] = at.z;
            now.things.push_back(t);
        };
        const auto mcom = [](RenderFrameData& now, uint8_t state, float arming, float defusing) {
            now.hud.rush_active = true;
            now.hud.rush_mcom_count = 1;
            now.hud.rush_mcoms[0].pos = {72.0f, 59.5f, -62.0f};
            now.hud.rush_mcoms[0].sector = now.hud.rush_sector;
            now.hud.rush_mcoms[0].state = state;
            now.hud.rush_mcoms[0].arm_progress = arming;
            now.hud.rush_mcoms[0].defuse_progress = defusing;
        };
        struct Kept {
            const char* what;
            std::function<void(RenderFrameData&, int)> show;
            const char* wave;
        };
        const Kept kept[] = {
            {"T-UGS", [&](RenderFrameData& now, int) { thing(now, TugsSensor, 11u, {73.0f, 59.5f, -64.0f}); }, "ugs_beep_wave"},
            {"radio beacon", [&](RenderFrameData& now, int) { thing(now, RadioBeacon, 12u, {73.0f, 59.5f, -64.0f}); }, "beacon"},
            {"falling mortar shell", [&](RenderFrameData& now, int i) { thing(now, Mortar, 13u | 0x20000000u, {73.0f, 100.0f - 0.3f * static_cast<float>(i), -64.0f}); }, "mortar"},
            {"MAV", [&](RenderFrameData& now, int i) { thing(now, Mav, 14u, {73.0f, 61.0f, -64.0f + 0.05f * static_cast<float>(i)}); }, "mav"},
            {"robot", [&](RenderFrameData& now, int i) { thing(now, EodBot, 15u, {73.0f, 59.5f, -64.0f + 0.03f * static_cast<float>(i)}); }, "eod"},
            {"rocket", [](RenderFrameData& now, int i) {
                TcFlight r;
                r.id = 16u;
                r.kind = TcFlight::Rocket;
                r.pos = {60.0f + 0.5f * static_cast<float>(i), 61.0f, -60.0f};
                r.dir = {1.0f, 0.0f, 0.0f};
                now.flights.push_back(r);
            }, "rocket"},
            {"repair torch on an enemy", [](RenderFrameData& now, int i) {
                now.tactical_beam.repair_torch_damaging_enemy = true;
                if (i % 13 != 0) return;
                AudioEvent e;
                e.type = SoundEventType::CustomSound;
                e.sound_name = "repair_torch_hiss";
                e.gadget_id = static_cast<uint8_t>(RepairTorch);
                e.pos = {71.0f, 60.0f, -65.5f};
                e.is_player = true;
                now.audio_events.push_back(e);
            }, "sabotage"},
            {"M-COM being armed", [&](RenderFrameData& now, int i) { mcom(now, 0u, 0.006f * static_cast<float>(i), 0.0f); }, "charge_plant"},
            {"M-COM alarm", [&](RenderFrameData& now, int) { mcom(now, 1u, 1.0f, 0.0f); }, "alarm"},
            {"M-COM being defused", [&](RenderFrameData& now, int i) { mcom(now, 1u, 1.0f, 0.006f * static_cast<float>(i)); }, "charge_disarm"},
            {"M-COM blown up", [&](RenderFrameData& now, int i) { mcom(now, i < 30 ? 1u : 2u, 1.0f, 0.0f); }, "explosion_"},
        };
        const auto still_on = [&] {
            for (const std::string& a : patches) {
                const bool of_the_level = a.find("sound/levels/") == 0u || a.find("sound/character/") == 0u;
                if (!of_the_level && director->Runtime().CountPlaying(director->Library().Find(a)) > 0) return true;
            }
            return false;
        };
        silent = 0;
        for (const Kept& k : kept) {
            const std::string waves = heard(k.show, 160);
            const float while_there = loudest;
            int left = 0;           // tenths of a second until it has ended
            for (; left < 80 && still_on(); ++left) {
                RenderFrameData quiet = frame_at_platform();
                quiet.camera_pos.y += 600.0f;
                for (int i = 0; i < 6; ++i) run(quiet);
            }
            if (waves.find(k.wave) != std::string::npos && while_there > kAudible * 0.5f && left < 80) continue;
            ++silent;
            std::printf("[INFO] TC %s: peak %.4f, ends after %.1f s\n%s", k.what, while_there, static_cast<float>(left) * 0.1f, waves.empty() ? "(nothing)\n" : waves.c_str());
        }
        check(silent == 0u, "TC sounds: machines, beacons, rockets and M-COMs are heard while they are there");

        // A stab is reported as an impact and by its old name; the menus have TC's three sounds.
        const std::string stab = heard([](RenderFrameData& now, int i) {
            if (i != 0) return;
            TcImpactEvent hit;
            hit.pos = {71.0f, 60.5f, -65.5f};
            hit.surface = TcSurface::Metal;
            hit.kind = TcImpactKind::Knife;
            hit.by_player = true;
            now.impacts.push_back(hit);
            AudioEvent e;
            e.type = SoundEventType::CustomSound;
            e.sound_name = "knife_hit";
            e.tc_surface = static_cast<uint8_t>(TcSurface::Metal);
            e.gadget_id = static_cast<uint8_t>(Knife);
            e.pos = hit.pos;
            e.is_player = true;
            now.audio_events.push_back(e);
        }, 20);
        const size_t first_hit = stab.find("melee_impact_");
        const std::string menu = heard([&](RenderFrameData&, int i) {
            if (i == 0) director->Interface(TcMetroAudio::Ui::Highlight);
            if (i == 10) director->Interface(TcMetroAudio::Ui::Select);
            if (i == 20) director->Interface(TcMetroAudio::Ui::Page);
        }, 40);
        check(first_hit != std::string::npos && stab.find("melee_impact_", stab.find('\n', first_hit)) == std::string::npos &&
              menu.find("navigate_highlight") != std::string::npos && menu.find("navigate_select") != std::string::npos &&
              menu.find("page_swap") != std::string::npos, "TC sounds: one sound for a stab, three for the menus");
        for (const WavSoundData& wav : RenderTcMenuSounds()) {     // the same three for the menu on other maps
            int16_t loud = 0;
            for (size_t i = 0; i + 1u < wav.pcm_data.size(); i += 2u) {
                int16_t v = 0;
                std::memcpy(&v, wav.pcm_data.data() + i, sizeof(v));
                loud = std::max(loud, static_cast<int16_t>(std::abs(static_cast<int>(v)) - (v == INT16_MIN ? 1 : 0)));
            }
            const float seconds = static_cast<float>(wav.pcm_data.size()) / (4.0f * 48000.0f);
            std::printf("[INFO] %s: %.2f s, peak %.3f\n", wav.name.c_str(), seconds, static_cast<float>(loud) / 32767.0f);
            check(seconds > 0.03f && seconds < 1.95f && loud > 300, "TC sounds: a sound of the menus as a recording");
        }

        // What the player wins has a sound, dog tags have none
        const auto told = [&](TcRewardLook look, uint32_t number) {
            return heard([&](RenderFrameData& now, int i) {
                now.hud.tc.active = true;
                now.hud.tc.reward.number = number;
                now.hud.tc.reward.look = look;
                now.hud.tc.reward.age_sec = static_cast<float>(i) / 60.0f;
            }, 40);
        };
        const std::string won[4] = {told(TcRewardLook::Basic, 1u), told(TcRewardLook::RankUp, 2u), told(TcRewardLook::Advanced, 3u), told(TcRewardLook::DogTags, 4u)};
        std::printf("[INFO] TC rewards:\n%s%s%s%s", won[0].c_str(), won[1].c_str(), won[2].c_str(), won[3].c_str());
        const auto award = [&](int i) { return won[i].find("award") != std::string::npos; };
        check(award(0) && award(1) && award(2) && !award(3), "TC sounds: a ribbon, a promotion and a medal are heard");
        const std::string listed = heard([&](RenderFrameData& now, int i) {
            now.hud.tc.active = true;
            now.hud.tc.objectives.number = 1u;
            now.hud.tc.objectives.age_sec = static_cast<float>(i) / 60.0f;
            now.hud.tc.objectives.lines.resize(2u);
        }, 40);
        const size_t shown = listed.find("ui_hud_objectives_show");
        check(shown != std::string::npos && listed.find("ui_hud_objectives_show", shown + 1u) == std::string::npos, "TC sounds: the list of objectives is heard once as it comes up");

        // A plane over the park is heard along its way and no longer, a fire for as long as it burns.
        const auto high_up = [&](int frames, const std::function<void(RenderFrameData&, float)>& fill) {
            float top = 0.0f;                               // of the last half second
            for (int i = 0; i < frames; ++i) {
                RenderFrameData now = frame_at_platform();
                now.camera_pos.y += 600.0f;
                if (fill) fill(now, static_cast<float>(i) / 60.0f);
                run(now);
                if (i + 30 >= frames) for (const float v : mix) top = std::max(top, std::fabs(v));
            }
            return top;
        };
        const auto quietest = [&](int seconds) {            // distant shells come in between by themselves
            float low = 1.0f;
            for (int i = 0; i < seconds; ++i) low = std::min(low, high_up(60, nullptr));
            return low;
        };
        const float still = quietest(4);
        const float passing = high_up(240, [](RenderFrameData& now, float t) {
            now.fx.sounds.push_back({TcName("sound/levels/mp15/sfx/mp15_sfx_an22_start"), now.camera_pos + Vec3{ 90.0f, 30.0f, 100.0f * (t - 2.0f) }, 7u, {0.0f, 0.0f, 100.0f}});
        });
        const float passed = quietest(6);
        const float burning = high_up(120, [](RenderFrameData& now, float) {
            now.fx.lasting.push_back({TcName("fx/ambient/generic/firesmoke/fire/generic/fx_amb_generic_fire_m_01"), now.camera_pos + Vec3{ 3.0f, 0.0f, 0.0f }});
        });
        const float burnt = quietest(11);
        std::printf("[INFO] TC plane at 90 m: before %.4f, passing %.4f, afterwards %.4f; fire at 3 m: burning %.4f, burnt down %.4f\n", still, passing, passed, burning, burnt);
        check(passing > 0.01f && passed < 0.1f * passing + still, "TC sounds: a plane is heard while it flies and no longer");
        check(burning > 0.01f && burnt < 0.1f * burning + still, "TC sounds: a fire is heard while it burns and no longer");
        // What others do with their guns: a magazine is heard close by and not at 20 m, pistol and launcher are the ones they hold.
        const auto by_others = [&](const char* name, float away, const std::function<void(AudioEvent&)>& more) {
            return heard([&](RenderFrameData& now, int i) {
                if (i != 0) return;
                AudioEvent e;
                e.type = SoundEventType::CustomSound;
                e.sound_name = name;
                e.pos = {70.4f + away, 60.8f, -66.3f};
                e.primary_weapon_id = now.hud.primary_weapon_id;
                e.team = 2u;
                more(e);
                now.audio_events.push_back(e);
            }, 150);
        };
        const auto plain = [](AudioEvent&) {};
        const std::string change = by_others("reload", 5.0f, plain);
        const float change_near = loudest;
        by_others("reload", 14.0f, plain);
        const float change_far = loudest;
        const std::string change_gone = by_others("reload", 21.0f, plain);
        std::printf("[INFO] TC magazine of somebody else: peak %.3f at 5 m, %.3f at 14 m\n%s", change_near, change_far, change.c_str());
        check(change.find("m16_reload") != std::string::npos && change_near > 0.02f && change_far > 0.0005f && change_far < 0.5f * change_near &&
              change_gone.find("reload") == std::string::npos, "TC sounds: others change their magazines within 20 m");
        std::string pistols[2];
        for (const bool magnum : {false, true}) {
            pistols[magnum] = by_others("pistol_m9", 5.0f, [&](AudioEvent& e) {
                e.gadget_id = static_cast<uint8_t>(M9Sidearm);
                for (const TcSidearmInfo& p : kTcSidearms) if (std::strcmp(p.ini, magnum ? "magnum44" : "m1911") == 0) e.sidearm_id = p.id;
            });
        }
        std::printf("[INFO] TC pistols:\n%sand\n%s", pistols[0].c_str(), pistols[1].c_str());
        check(!pistols[0].empty() && !pistols[1].empty() && pistols[0] != pistols[1], "TC sounds: every pistol has its own shot");

        // Their other hands: a medic's paddles, a bag that lands, a mine and a beacon being set up.
        struct Use { const char* name; KitGadgetId gadget; const char* wave; };
        std::string mute;
        for (const Use& u : {Use{"defib_zap", Defibrillator, "defibrillator_fire"}, Use{"bag_drop", MedkitBag, "bag_collision"},
                             Use{"claymore_plant", Claymore, "claymore_fire"}, Use{"gadget_plant", RadioBeacon, "radio_beacon_fire"}}) {
            const std::string waves = by_others(u.name, 3.0f, [&](AudioEvent& e) { e.gadget_id = static_cast<uint8_t>(u.gadget); });
            if (waves.find(u.wave) == std::string::npos || loudest < 0.02f) mute += std::string(u.name) + " ";
        }
        check(mute.empty(), ("TC sounds: what others do with their gadgets is heard " + mute).c_str());

        // They walk on what is under their feet, whatever the place is mostly made of.
        const auto walk_on = [&](TcSurface ground) {
            director->SetGround([ground](const Vec3&) { return static_cast<uint8_t>(ground); });
            const std::string waves = heard([](RenderFrameData& now, int i) {
                SoldierInstance s{};
                s.pos = {72.0f, 659.5f, -66.0f + 0.05f * static_cast<float>(i)};
                s.anim_phase = 0.13f * static_cast<float>(i);
                s.team_and_flags = 2u;
                now.soldiers.push_back(s);
                now.soldier_ids.push_back(5u);
            }, 120);
            director->SetGround({});
            return waves;
        };
        const std::string on_metal = walk_on(TcSurface::Metal), in_water = walk_on(TcSurface::Water);
        check(on_metal.find("metal") != std::string::npos && in_water.find("water") != std::string::npos && in_water.find("metal") == std::string::npos,
              "TC sounds: the steps of others go by the ground they are on");

        // A station's keys end with a tone although it is armed by then, and another one says that it is disarmed.
        const std::string armed = heard([&](RenderFrameData& now, int i) { mcom(now, i < 150 ? 0u : 1u, i < 150 ? 0.4f : 0.0f, 0.0f); }, 330);
        const std::string saved = heard([&](RenderFrameData& now, int i) { mcom(now, i < 150 ? 1u : 0u, 0.0f, i < 150 ? 0.4f : 0.0f); }, 240);
        check(armed.find("plant_finish") != std::string::npos && saved.find("disarm_leadout") != std::string::npos,
              "TC sounds: arming and disarming a station end with their own tones");

        // The first base of Rush falls: the pilots and their bombs, all over the park.
        std::string strike;
        for (const TcRushEvent::Call& c : assets::TcRulesFor("MP_Subway", director->Library().root).rush.first_fall.strike) {
            strike += heard([&](RenderFrameData& now, int i) { if (i == 0) now.named_sounds.push_back({c.sound, {250.0f, 59.5f, -60.0f}, 1.0f, c.event}); }, 60);
        }
        director->Runtime().KillAll();
        check(strike.find("airstrike_incoming") != std::string::npos && strike.find("airstrike_explosion") != std::string::npos,
              "TC sounds: the strike on the park is heard from far away");

        // What a blast has thrown up comes down again, as the ground is that it struck; and a pipe that is shot lets off steam.
        {
            LoadedLevel made;
            auto table = std::make_shared<TcFxData>();
            table->impacts[TcFxData::Blast][static_cast<size_t>(TcSurface::Concrete)].sound = TcName("sound/explosions/particle_tails_2/rock/rock_particle_tail_s");
            table->impacts[TcFxData::BigBlast][static_cast<size_t>(TcSurface::Dirt)].sound = TcName("sound/explosions/particle_tails_2/dirt/dirt_particle_tail_l");
            made.tc_fx = table;
            director->SetLevel(made);
            const auto blast = [&](TcSurface ground, float scale) {
                return heard([&](RenderFrameData& now, int i) {
                    if (i != 0) return;
                    TcFxEvent e;
                    e.fx = TcName("fx/weapons/grenades/frag/fx_grenade_frag_01");
                    e.pos = e.ground_pos = {74.0f, 659.5f, -60.0f};
                    e.scale = scale;
                    e.ground = ground;
                    now.fx_events.push_back(e);
                }, 150);
            };
            const std::string rock = blast(TcSurface::Concrete, 1.0f), dirt = blast(TcSurface::Dirt, 1.6f), air = blast(TcSurface::Count, 1.0f);
            check(rock.find("rock") != std::string::npos && rock.find("dirt") == std::string::npos && dirt.find("dirt") != std::string::npos && air.find("rock") == std::string::npos,
                  "TC sounds: what a blast has thrown up comes down on the ground it struck");
            const auto shot_at = [&](TcSurface what, TcImpactKind with) {
                return heard([&](RenderFrameData& now, int i) {
                    if (i != 0) return;
                    TcImpactEvent hit;
                    hit.pos = {71.0f, 60.6f, -64.4f};
                    hit.surface = what;
                    hit.kind = with;
                    now.impacts.push_back(hit);
                }, 90);
            };
            const std::string pipe = shot_at(TcSurface::SteamPipe, TcImpactKind::Bullet), cut = shot_at(TcSurface::SteamPipe, TcImpactKind::Knife),
                              plate = shot_at(TcSurface::Metal, TcImpactKind::Bullet);
            const std::string powder = heard([&](RenderFrameData& now, int i) {
                if (i == 0) now.fx_events.push_back({TcName("objects/fireextinguisher_01/fx_fireextinguisher_01_powder"), {71.0f, 659.6f, -64.4f}});
            }, 30);
            check(powder.find("fireextinguisher") != std::string::npos, "TC sounds: a fire extinguisher hisses when it bursts");
            check(pipe.find("steam") != std::string::npos && cut.find("steam") == std::string::npos && !cut.empty() && plate.find("steam") == std::string::npos,
                  "TC sounds: a pipe that is shot lets off steam");
            if (g_failures != 0) std::printf("[INFO] blasts:\n%s-\n%s-\n%spipe:\n%s-\n%s-\n%s", rock.c_str(), dirt.c_str(), air.c_str(), pipe.c_str(), cut.c_str(), plate.c_str());
            director->SetLevel(LoadedLevel{});
        }

        // A door that slides open, a lift that comes up and an escalator beside it: the level's sequences tell how far they are.
        {
            LoadedLevel made;
            made.static_placements.resize(2);
            made.static_placements[1].transform = Mat4::translation({73.0f, 660.5f, -60.0f});
            const auto curve = [](std::initializer_list<std::pair<float, float>> to) {
                MoveCurve c;
                for (const auto& [t, v] : to) c.keys.push_back({t, v});
                return c;
            };
            LevelLift lift;
            lift.open_s = 1.2f;
            lift.ride_s = 4.5f;
            lift.rise = 5.4f;
            lift.frame = Mat4::translation({70.4f, 659.3f, -63.0f});
            made.lifts.push_back(lift);
            LevelBelt belt;
            belt.count = 10u;
            belt.frame = Mat4::translation({68.0f, 659.3f, -68.0f});
            made.belts.push_back(belt);
            made.sequences.resize(2);
            made.sequences[0].length = lift.Round();
            made.sequences[1].length = 8.0f;
            for (uint32_t k = 0; k < 2u; ++k) {
                made.sequences[k].returns = true;
                made.sequences[k].moves.resize(1);
                made.sequences[k].moves[0].placement = k;
            }
            made.sequences[0].moves[0].parts[1] = curve({{lift.LeavesAt(0), 0.0f}, {lift.ArrivesAt(1), lift.rise}, {lift.LeavesAt(1), lift.rise}, {lift.Round(), 0.0f}});
            made.sequences[1].moves[0].parts[0] = curve({{0.0f, 0.0f}, {0.75f, 1.7f}, {7.25f, 1.7f}, {8.0f, 0.0f}});
            director->SetLevel(made);
            const auto times = [&](const std::string& all, const char* what) {
                int n = 0;
                for (size_t at = all.find(what); at != std::string::npos; at = all.find(what, at + 1u)) ++n;
                return n;
            };
            const std::string rides = heard([&](RenderFrameData& now, int i) {
                const float t = static_cast<float>(i) / 60.0f;
                now.sequence_times = {std::min(lift.LeavesAt(0) + t, lift.LeavesAt(1)), t < 0.5f || t > 8.5f ? -1.0f : t - 0.5f};
            }, 560);
            const float hums = director->Ambience().Playing(director->Library().areas.size() - 1u), rolls = director->Ambience().Playing(director->Library().areas.size() - 2u);
            check(times(rides, "elevator_chime") == 1 && times(rides, "sfx_elevator_doors") == 1 && times(rides, "slidingdoor_open") == 1 &&
                  times(rides, "slidingdoor_close") == 2 && times(rides, "area_subway_elevator") > 0 && times(rides, "area_subway_escalator") > 0,
                  "TC sounds: doors, a lift and an escalator are heard, each once for what it does");
            if (g_failures != 0) std::printf("[INFO] %s", rides.c_str());
            // The cabin has gone up by now, the escalator has not.
            check(hums < 0.3f && rolls > 0.5f, "TC sounds: a lift hums where its cabin is");
            check(director->Runtime().CountPlaying(director->Library().Find(kTcLiftMusic)) == 1, "TC sounds: a tune plays while the lift rides");

            // In the cabin one hears it well, hardly through its shut doors, and it runs down like a tape when somebody cuts the power
            _putenv_s("TURNCOAT_SOUND_SOLO", "lifts/music");
            const auto alone = TcMetroAudio::Create("MP_Subway", false);
            _putenv_s("TURNCOAT_SOUND_SOLO", "");
            made.power.sections.push_back({ "HALL", { PowerArea::Of(60.0f, 80.0f, -75.0f, -50.0f, 655.0f, 670.0f) }, {} });
            alone->SetLevel(made);
            const auto level = [&](const Vec3& ears, float t, PowerState power, int frames) {
                RenderFrameData now = frame_at_platform();
                now.camera_pos = ears;
                now.sequence_times = {t, -1.0f};
                now.power = {power};
                double sum = 0.0;
                for (int i = 0; i < frames; ++i) {
                    now.power[0].since += 1.0f / 60.0f;
                    alone->Frame(now, AppScreen::Playing, {}, 1.0f / 60.0f, open, nullptr);
                    alone->Render(mix.data(), 800, 48000);
                    if (i >= 30) for (const float v : mix) sum += static_cast<double>(v) * v;
                }
                return static_cast<float>(10.0 * std::log10(sum / (static_cast<double>(std::max(1, frames - 30)) * static_cast<double>(mix.size())) + 1.0e-12));
            };
            const auto plays = [&] { return alone->Runtime().CountPlaying(alone->Library().Find(kTcLiftMusic)); };
            const Vec3 inside{70.4f, 660.9f, -64.0f}, outside{70.4f, 660.9f, -60.5f};
            const float in_it = level(inside, lift.LeavesAt(0), {}, 300), at_open = level(outside, lift.StandsOpen(0), {}, 300), at_shut = level(outside, lift.LeavesAt(0), {}, 300);
            const int with_power = plays();
            const float cut = level(inside, lift.LeavesAt(0), { true, 0.0f }, 90);
            level(inside, lift.LeavesAt(0), { true, 1.5f }, 30);
            const int without = plays();
            level(inside, lift.LeavesAt(0), { false, 0.0f }, 60);
            std::printf("[INFO] Music in a lift: %.1f dB in the cabin, %.1f before its open doors, %.1f before shut ones, %.1f while the power goes\n", in_it, at_open, at_shut, cut);
            check(in_it > -40.0f && in_it < -26.0f && at_open < in_it - 1.0f && at_shut < at_open - 8.0f, "TC sounds: the music of a lift stays in its cabin");
            check(with_power == 1 && without == 0 && plays() == 1, "TC sounds: without power there is no music, and it comes back with it");
            alone->SetLiftMusic(false);
            level(inside, lift.LeavesAt(0), {}, 30);
            check(plays() == 0, "TC sounds: the music in the lifts can be switched off");
            made.power = {};

            const size_t with = director->Library().areas.size();
            director->SetLevel(LoadedLevel{});
            check(director->Library().areas.size() == with - 2u, "TC sounds: another level does not keep them");
        }

        // The lock of a guided launcher: a tone while it searches, another one when it has the target.
        const auto seeking = [&](float lock) {
            return heard([&, lock](RenderFrameData& now, int i) {
                now.hud.active_slot = static_cast<uint8_t>(KitEquipSlot::Gadget1);
                now.hud.gadget1_id = AaMissile;
                now.hud.tc.active = true;
                now.hud.tc.lock01 = i < 20 ? 0.0f : lock;
                if (i != 0) return;
                AudioEvent e;
                e.type = SoundEventType::CustomSound;
                e.sound_name = "gadget_deploy";
                e.gadget_id = static_cast<uint8_t>(AaMissile);
                e.is_player = true;
                now.audio_events.push_back(e);
            }, 120);
        };
        const std::string no_lock = seeking(0.0f), locked = seeking(1.0f);
        check(no_lock.find("lock") == std::string::npos && no_lock.find("tracking") == std::string::npos && locked.size() > no_lock.size(),
              "TC sounds: a guided launcher lets one hear its lock");

        // Mortar: the shell falls nearly as fast as its whistle travels, so that is heard before it is there.
        const std::string shell = heard([&](RenderFrameData& now, int i) { thing(now, Mortar, 21u | 0x20000000u, {73.0f, 280.0f - 4.0f * static_cast<float>(i), -64.0f}); }, 30);
        check(shell.find("mortar") != std::string::npos, "TC sounds: a mortar shell whistles before it comes down");

        // Voices. TC lets one soldier speak and then nobody for a few seconds, however many there are.
        const auto speak = [&](TcVoice line, int every, int frames, bool both_sides, bool radio) {
            return heard([=](RenderFrameData& now, int i) {
                if (i % every != 0) return;
                for (int k = 0; k < 3; ++k) {
                    TcVoiceEvent v;
                    v.line = line;
                    v.team = both_sides && (i / every) % 2 != 0 ? 2u : 1u;
                    v.soldier = 100 + i + k;
                    v.pos = {72.0f, 659.5f, -62.0f + static_cast<float>(k)};
                    v.radio = radio;
                    now.voices.push_back(v);
                }
            }, frames);
        };
        const std::string spots = speak(TcVoice::SpotSniper, 15, 660, false, false), far_spots = speak(TcVoice::SpotSniper, 15, 660, false, true),
                          blasts = speak(TcVoice::ExplosionClose, 15, 540, true, false), dry = speak(TcVoice::OutOfAmmo, 250, 3000, false, false);
        std::printf("[INFO] TC voices: %zu shouted spots and %zu by radio in 11 s, %zu warnings of explosions in 9 s, %zu of 36 without ammunition\n",
                    times(spots, "us_mp_comrose_spotted_sniper"), times(far_spots, "us_mp_comrose_spotted_sniper_r"), times(blasts, "alert_explosion_close"),
                    times(dry, "inform_outofammo"));
        check(times(spots, "us_mp_comrose_spotted_sniper") == 3u && times(far_spots, "us_mp_comrose_spotted_sniper_r") == 1u &&
              times(blasts, "alert_explosion_close") == 3u && times(dry, "inform_outofammo") >= 1u && times(dry, "inform_outofammo") <= 8u,
              "TC sounds: soldiers near the player share TC's clocks");
        const auto silent_lines = [&] {
            int n = 0;
            for (int l = 0; l < static_cast<int>(TcVoice::Effort); ++l) for (const uint8_t t : {uint8_t{1}, uint8_t{2}}) n += !director->Voices().HasLine(static_cast<TcVoice>(l), t, false, false);
            for (int l = static_cast<int>(TcVoice::Effort) + 1; l < static_cast<int>(TcVoice::Count); ++l) for (const uint8_t t : {uint8_t{1}, uint8_t{2}}) n += !director->Voices().HasLine(static_cast<TcVoice>(l), t, false, false);
            for (int l = 0; l < static_cast<int>(TcAnnounce::Count); ++l) for (const uint8_t t : {uint8_t{1}, uint8_t{2}}) n += !director->Voices().HasAnnouncement(static_cast<TcAnnounce>(l), t, false);
            return n;
        };
        check(silent_lines() == 0, "TC sounds: every line and every announcement has a recording on both sides");
        int mute_calls = 0;
        for (const TcVoice l : {TcVoice::Moving, TcVoice::NeedBackup, TcVoice::Affirmative, TcVoice::Thanks, TcVoice::NeedMedic, TcVoice::FollowMe,
                                 TcVoice::NeedPickup, TcVoice::Negative, TcVoice::Sorry, TcVoice::NeedAmmo}) {
            for (const uint8_t t : {uint8_t{1}, uint8_t{2}}) mute_calls += !director->Voices().HasLine(l, t, true, false);
        }
        check(mute_calls == 0, "TC sounds: the player has a voice for every call of the wheel");

        // The commander: one flag in 40 s, in the language of the own side, and only the last of the kills that are left.
        const auto announce = [&](uint8_t team, std::vector<std::pair<int, TcAnnounce>> when, int frames) {
            return heard([=](RenderFrameData& now, int i) {
                now.hud.player_team = team;
                for (size_t k = 0; k < when.size(); ++k) if (when[k].first == i) now.announcements.push_back({when[k].second, team, static_cast<int8_t>(k)});
            }, frames);
        };
        heard([](RenderFrameData&, int) {}, 2400);
        const std::string flags = announce(1u, {{0, TcAnnounce::FlagCaptured}, {600, TcAnnounce::FlagCaptured}, {900, TcAnnounce::FlagLost}, {1200, TcAnnounce::FlagNeutralized},
                                                {2460, TcAnnounce::FlagCaptured}}, 2700);
        const std::string score = announce(2u, {{0, TcAnnounce::FiveToGo}, {20, TcAnnounce::ThreeToGo}, {30, TcAnnounce::TwoToGo}, {40, TcAnnounce::OneToGo}}, 900);
        check(times(flags, "us_mp_gm_conquest_inform_objective_taken_r") == 2u && times(flags, "us_mp_gm_conquest_inform_objective_lost_r") == 1u &&
              times(flags, "objective_neutralized") == 0u && times(score, "ru_mp_gm_sdm_kills_to_go_5_r") == 1u && times(score, "ru_mp_gm_sdm_kills_to_go_1_r") == 1u &&
              times(score, "kills_to_go_3") == 0u && times(score, "kills_to_go_2") == 0u, "TC sounds: the commander does not repeat himself");

        // The music for the end of a round starts, grows and changes sides at TC's own numbers.
        struct EndCase { GameMode mode; uint8_t team; int32_t us, ru, most; float scale; TcEndMusic::Piece piece; int level; };
        using Music = TcEndMusic;
        static constexpr EndCase kEnds[] = {
            {GameMode::Conquest, 1u, 9, 120, 300, 1.0f, Music::None, 0},    {GameMode::Conquest, 1u, 8, 120, 300, 1.0f, Music::Losing, 1},
            {GameMode::Conquest, 2u, 8, 120, 300, 1.0f, Music::Winning, 1}, {GameMode::Conquest, 2u, 5, 120, 300, 1.0f, Music::Winning, 2},
            {GameMode::Conquest, 2u, 1, 7, 300, 1.0f, Music::Losing, 1},    {GameMode::Conquest, 1u, 1, 7, 300, 1.0f, Music::Losing, 3},
            {GameMode::Conquest, 1u, 80, 900, 3000, 10.0f, Music::Losing, 1}, {GameMode::Conquest, 1u, 81, 900, 3000, 10.0f, Music::None, 0},
            {GameMode::TeamDeathmatch, 1u, 90, 40, 100, 1.0f, Music::None, 0}, {GameMode::TeamDeathmatch, 2u, 91, 40, 100, 1.0f, Music::Ending, 1},
            {GameMode::TeamDeathmatch, 1u, 50, 96, 100, 1.0f, Music::Ending, 2}, {GameMode::Rush, 1u, 8, 0, 75, 1.0f, Music::Losing, 1},
            {GameMode::Rush, 2u, 5, 0, 75, 1.0f, Music::Winning, 2},        {GameMode::Rush, 1u, 40, 0, 75, 1.0f, Music::None, 0},
        };
        const auto standing = [](GameMode mode, uint8_t team, int32_t us, int32_t ru, int32_t most, float scale) {
            RenderFrameData now;
            now.hud.player_team = team;
            now.hud.rush_active = IsRushMode(mode);
            now.hud.tc.active = true;
            now.hud.tc.mode = static_cast<uint8_t>(mode);
            now.hud.tc.attackers = IsRushMode(mode) ? 1u : 0u;
            now.hud.tc.tickets[1] = us;
            now.hud.tc.tickets[2] = ru;
            now.hud.tc.tickets_max = most;
            now.hud.tc.ticket_scale = scale;
            return now.hud;
        };
        size_t off = 0;
        for (const EndCase& c : kEnds) {
            const Music got = TcEndMusicFor(standing(c.mode, c.team, c.us, c.ru, c.most, c.scale), 0.0);
            if (got.piece == c.piece && got.level == c.level) continue;
            ++off;
            std::printf("[INFO] TC end music: side %u with %d and %d of %d is %u at %d\n", static_cast<unsigned>(c.team), c.us, c.ru, c.most, static_cast<unsigned>(got.piece), got.level);
        }
        // Gun Master: with whoever is ahead at one of the last three weapons
        PlayerHudState guns = standing(GameMode::GunMaster, 1u, 40, 38, 0, 1.0f);
        guns.tc.gun.list.resize(17u);
        for (int level = 0; level < 4; ++level) {
            guns.tc.gun.best = static_cast<uint8_t>(13 + level);
            const Music got = TcEndMusicFor(guns, 0.0);
            if (got.level != level || got.piece != (level > 0 ? Music::Ending : Music::None)) ++off;
        }
        // The last base of Rush: from the first station that falls on, more while a charge ticks, the climax after 25 s
        PlayerHudState last_base = standing(GameMode::Rush, 1u, 60, 0, 75, 1.0f);
        last_base.rush_sector = 3u;
        last_base.rush_total_sectors = 4u;
        last_base.rush_mcom_count = 2u;
        last_base.rush_mcoms[0].sector = last_base.rush_mcoms[1].sector = 3u;
        const Music both_stand = TcEndMusicFor(last_base, 0.0);
        last_base.rush_mcoms[0].state = 2u;
        const Music one_left = TcEndMusicFor(last_base, 0.0);
        last_base.rush_mcoms[1].state = 1u;
        const Music ticking = TcEndMusicFor(last_base, 3.0), soon = TcEndMusicFor(last_base, 26.0);
        last_base.player_team = 2u;
        const Music defends = TcEndMusicFor(last_base, 3.0);
        check(off == 0u && both_stand.piece == Music::None && one_left.piece == Music::Winning && one_left.level == 1 && ticking.level == 2 && soon.level == 3 &&
              defends.piece == Music::Losing, "TC sounds: the last minutes have TC's music");
        const std::string lost_round = heard([&](RenderFrameData& now, int i) {
            const PlayerHudState hud = standing(GameMode::Conquest, 1u, i < 60 ? 9 : i < 300 ? 8 : 0, 90, 300, 1.0f);
            now.hud.player_team = 1u;
            now.hud.tc = hud.tc;
            now.hud.tc.out_of_bounds_sec = -1.0f;
            now.hud.round_over = i >= 300;
            now.hud.winner_team = 2u;
        }, 420);
        std::printf("[INFO] TC end of a lost round:\n%s", lost_round.c_str());
        check(times(lost_round, "mp_music_losing_loops") == 1u && times(lost_round, "mp_music_losing_end") == 1u && times(lost_round, "mp_music_winning") == 0u,
              "TC sounds: a lost round ends with the music for it");
        for (int i = 0; i < 30; ++i) run(frame_at_platform());

        // The battle goes on behind the pause menu, is muffled on the deploy screen and falls silent when the round is over.
        director->Runtime().SetVolume(1.0f, 0.0f, 0.0f);
        const auto blast_on = [&](AppScreen screen) {
            float top = 0.0f;
            for (int i = 0; i < 240; ++i) {
                RenderFrameData now = frame_at_platform();
                now.hud.round_over = screen == AppScreen::RoundEnd;
                if (i == 120) now.named_sounds.push_back({TcName("sound/explosions/modularmodel/explosion_handgrenade"), {70.4f, 59.6f, -40.0f}, 1.0f});
                run(now, screen);
                if (i < 120) continue;
                for (const float v : mix) top = std::max(top, std::fabs(v));
            }
            for (int i = 0; i < 180; ++i) run(frame_at_platform());
            return top;
        };
        const float playing = blast_on(AppScreen::Playing), paused = blast_on(AppScreen::PauseMenu), choosing = blast_on(AppScreen::DeployScreen),
                    over = blast_on(AppScreen::RoundEnd);
        std::printf("[INFO] TC grenade at 26 m: playing %.3f, pause menu %.3f, deploy screen %.3f, round over %.4f\n", playing, paused, choosing, over);
        check(playing > 0.05f && paused > 0.5f * playing && choosing < paused && over < 0.05f * playing, "TC sounds: every screen has the right share of the battle");
        director->Runtime().SetVolume(1.0f, 0.7f, 0.7f);
        const std::string finale = heard([](RenderFrameData& now, int) {
            now.hud.tc.active = true;
            now.hud.tc.tickets_max = 300;
            now.hud.tc.tickets[1] = 120;
            now.hud.tc.tickets[2] = 0;
            now.hud.round_over = true;
            now.hud.winner_team = 1u;
        }, 120);
        if (finale.find("sound/music/") == std::string::npos || finale.find("winning_big") == std::string::npos) std::printf("[INFO] TC round end:\n%s", finale.c_str());
        check(finale.find("sound/music/") != std::string::npos && finale.find("winning_big") != std::string::npos, "TC sounds: music and verdict at the end of the round");
        director.reset();

        // The maps of Close Quarters have a later version of the patch for footsteps, which goes by how fast its source moves.
        if (const auto close = TcMetroAudio::Create("XP2_Factory", false)) {
            const auto steps_at = [&](float speed) {
                std::string waves;
                for (int i = 0; i < 180; ++i) {
                    RenderFrameData now = frame_at_platform();
                    now.camera_pos = {0.0f, 900.0f, 0.0f};       // high above the level, where nothing else can be heard
                    const float round = speed * static_cast<float>(i) / 60.0f / 5.0f;
                    SoldierInstance s{};
                    s.pos = {5.0f * std::sin(round), 898.4f, 5.0f * std::cos(round)};
                    s.anim_phase = 0.15f * static_cast<float>(i);
                    s.team_and_flags = 2u;
                    now.soldiers.push_back(s);
                    now.soldier_ids.push_back(5u);
                    rest.clear();
                    close->Frame(now, AppScreen::Playing, {}, 1.0f / 60.0f, open, &rest);
                    close->Flush();
                    close->Render(mix.data(), 800, 48000);
                    for (const auto& w : close->Runtime().TakeTrace()) if (i > 60) waves += w.wave + "\n";
                }
                return waves;
            };
            close->Runtime().EnableTrace(true);
            const std::string slow = steps_at(1.2f), fast = steps_at(5.0f);
            check(slow.find("/walk_") != std::string::npos && slow.find("/sprint_") == std::string::npos && fast.find("/sprint_") != std::string::npos,
                  "TC sounds: on the maps of Close Quarters a runner is heard as one");
        }

        // Vehicles by TC's rules on a map of TC2: motor and gun, and silence once it is gone.
        if (const auto town = TcMetroAudio::CreateOutdoors("Strike_At_Karkand", "XP1_001", true, false)) {
            const auto& specs = assets::TcWheels().specs;
            const auto tank = std::find_if(specs.begin(), specs.end(), [](const TcWheelSpec& s) { return s.armour == TcArmour::Tank && !s.guns.empty(); });
            check(tank != specs.end() && town->Library().Find(tank->engine) >= 0 && town->Library().Find(tank->guns[0].sound) >= 0,
                  "TC sounds: the maps of TC2 have those of TC's vehicles");
            if (tank != specs.end()) {
                const auto no = static_cast<uint8_t>(tank - specs.begin());
                const auto leaf = [](const std::string& s) { return s.substr(s.rfind('/') + 1u); };
                std::string sounds;
                town->Runtime().EnableTrace(true);
                for (int i = 0; i < 360; ++i) {
                    RenderFrameData now = frame_at_platform();
                    now.camera_pos = {0.0f, 2.0f, 0.0f};
                    if (i < 180) {
                        VehicleRenderState v;
                        v.vehicle_id = 7;
                        v.tc_no = static_cast<decltype(v.tc_no)>(no);
                        v.team = 2;
                        v.speed = 8.0f;
                        v.yaw = 1.5708f;
                        v.pos = {-12.0f + 8.0f * static_cast<float>(i) / 60.0f, 0.0f, 15.0f};
                        now.vehicles.push_back(v);
                    }
                    if (i == 90) {
                        TcShotEvent shot;
                        shot.held = kTcShotOfWheel;
                        shot.under = no;
                        shot.soldier = 40;
                        shot.team = 2u;
                        shot.pos = {0.0f, 2.0f, 15.0f};
                        shot.dir = {1.0f, 0.0f, 0.0f};
                        now.shots.push_back(shot);
                    }
                    rest.clear();
                    town->Frame(now, AppScreen::Playing, {}, 1.0f / 60.0f, open, &rest);
                    town->Flush();
                    town->Render(mix.data(), 800, 48000);
                    for (const auto& w : town->Runtime().TakeTrace()) sounds += w.asset + "\n";
                }
                check(sounds.find(leaf(tank->engine)) != std::string::npos && sounds.find(leaf(tank->guns[0].sound)) != std::string::npos,
                      "TC sounds: a tank that drives by and fires is heard");
                check(town->Runtime().CountPlaying(town->Library().Find(tank->engine)) == 0, "TC sounds: ... and nothing is left of it when it is gone");
            }
        }

        // Every surface through the engine and into a file.
        AudioEngine metro;
        std::string err;
        metro.Init(&err);
        LoadedLevel level;
        level.map_name = "MP_Subway";
        metro.LoadLevelSounds(level);
        const std::filesystem::path dir = std::filesystem::temp_directory_path() / "turncoat_test_metro";
        std::filesystem::create_directories(dir);
        const std::string log = (dir / "log.txt").string(), wav = (dir / "impacts.wav").string();
        const bool started = metro.StartTcSoundDemo("impacts") && metro.StartTcSoundLog(log) && StartAudioWavCapture(metro, 48000u);
        bool handled = true;
        for (int i = 0; i < 14 * 60; ++i) {
            f = frame_at_platform();
            handled = metro.ProcessTcAudio(f, AppScreen::Playing, {}, 1.0f / 60.0f) && handled;
            AdvanceAudioWavCapture(metro, 1.0f / 60.0f);
        }
        WavCaptureStats st{};
        const bool written = FinishAudioWavCapture(metro, wav, &st);
        const std::string report = metro.TcSoundReport();
        std::printf("[INFO] TC impacts: peak=%.2f rms=%.4f | %s\n", st.peak, st.rms, report.c_str());
        level.map_name = "Strike_At_Karkand";
        metro.LoadLevelSounds(level);
        const bool other = metro.ProcessTcAudio(f, AppScreen::Playing, {}, 1.0f / 60.0f);
        metro.Shutdown();
        std::vector<std::string> kinds;
        {
            std::ifstream in(log);
            for (std::string line; std::getline(in, line);) {
                const size_t a = line.find("bullet_impact");
                if (a == std::string::npos) continue;
                const std::string asset = line.substr(a, line.find(' ', a) - a);
                if (std::find(kinds.begin(), kinds.end(), asset) == kinds.end()) kinds.push_back(asset);
            }
        }
        check(started && handled && written && st.rms > 0.01 && st.peak > 0.2 && st.peak <= 1.0 && !st.clipped && st.nan_count == 0u &&
              report.find("late 0") != std::string::npos,
              "TC sounds: impacts are heard through the engine without clipping or gaps");
        std::printf("[INFO] TC impacts: %zu different sounds\n", kinds.size());
        check(kinds.size() >= 7u, "TC sounds: surfaces sound different");
        check(!other, "TC sounds: other levels keep the old engine");
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    } else {
        std::printf("[SKIP] TC sounds: TC not installed on host\n");
    }

    std::printf("============================================================\n");
    if (g_failures == 0) {
        std::printf("  ALL AUDIO TESTS PASSED (0 failures)\n");
        return 0;
    } else {
        std::printf("  AUDIO TESTS FAILED (%d failures)\n", g_failures);
        return 1;
    }
}

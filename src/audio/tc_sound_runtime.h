#pragma once

#include "tc_sound_store.h"

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

// Plays TC's sound patches: evaluates their node graphs, mixes the recordings and applies the parts of TC's
// mix that make it sound like TC - the loudness window that lets loud sounds push quiet ones aside, voice limits,
// distance and occlusion filters, muffled hearing, mix groups and the convolution reverb of the rooms.
//
// All methods except Render may be called from the game thread at any time; Render belongs to one mixing thread.
namespace turncoat::audio {

struct TcEars {
    Vec3 pos{};
    Vec3 forward{0, 0, 1};
    Vec3 up{0, 1, 0};
    Vec3 velocity{};
};

struct TcPlay {
    static constexpr uint32_t kNoEvent = 0xFFFFFFFFu;
    int32_t asset = -1;             // index in the library
    Vec3 pos{};
    Vec3 velocity{};
    bool at_ears = false;           // the player's own sounds, interface, music
    float gain_db = 0.0f;
    float occlusion = 0.0f;         // 0 open .. 1 behind walls
    int32_t wave = -1;              // recording for patches that are given one (speech)
    int32_t variation = -1;         // -1 = the patch's own choice
    float delay = 0.0f;             // seconds
    float from_s = 0.0f;            // begins so far into the recording, where TC allows that
    float pitch = 1.0f;
    float bass_db = 0.0f;           // more or less below 200 Hz
    float period = 0.0f;            // automatic guns: seconds between two shots; keeps the shots evenly spaced
    uint32_t event = 0;             // 0 = the patch's start event, kNoEvent = wait for Raise
    uint32_t tag = 0;               // for StopTagged and queries
    bool keep = false;              // stays while it is silent, for the next Raise; ended by Finish, Stop or Kill
    float loudness_db = 0.0f;       // replaces the asset's loudness when not 0
    std::vector<std::pair<uint32_t, float>> params;
};

struct TcRoomSend {
    int32_t room = -1;              // index in the library
    float gain_db = -60.0f;
    float volume = 0.0f;            // 0..1
};

struct TcRuntimeStats {
    int instances = 0;
    int streams = 0;                // recordings being decoded
    int started = 0, dropped = 0;   // since the start; dropped = held back by a voice limit
    int late = 0;                   // recordings that were not loaded in time
    float window_top = 0.0f;        // dB
    int32_t loudest = -1;           // the asset that holds it up most
    float cpu = 0.0f;               // share of one core
    float peak = 0.0f;              // highest output sample so far
    float raw_peak = 0.0f;          // the same before the limiter
    float limited = 0.0f;           // share of samples the limiter bent
    float lowpass = 24000.0f;
};

class TcSoundRuntime {
public:
    static constexpr int kRate = 48000;
    static constexpr int kBlock = 512;      // samples per control step, 10.7 ms

    TcSoundRuntime(const assets::TcSoundLibrary& lib, TcSoundStore& store, uint32_t seed = 1u);
    ~TcSoundRuntime();

    uint32_t Start(const TcPlay& play);                    // 0 when the asset is unknown
    void Raise(uint32_t handle, uint32_t event, float delay = 0.0f);
    void Set(uint32_t handle, uint32_t param, float value);
    void Move(uint32_t handle, const Vec3& pos, const Vec3& velocity);
    void SetGain(uint32_t handle, float gain_db);
    void SetPitch(uint32_t handle, float pitch);
    void SetOcclusion(uint32_t handle, float amount);
    void Stop(uint32_t handle);                             // the patch's stop event
    void Finish(uint32_t handle);                           // ends as soon as it is silent; no event
    void Kill(uint32_t handle, float fade_seconds = 0.05f);
    void StopTagged(uint32_t tag);
    void KillAll();
    bool Playing(uint32_t handle) const;
    int CountPlaying(int32_t asset) const;
    int CountTagged(uint32_t tag) const;

    void SetEars(const TcEars& ears);
    void SetRooms(const std::vector<TcRoomSend>& rooms);
    void SetMixer(int32_t mixer, bool active);
    void SetMixerInput(int32_t mixer, uint32_t param, float value);
    float MixerValue(int32_t mixer, uint32_t output) const; // as of the last block
    void SetState(int32_t state, bool active);              // sound state: muffled hearing, menu...
    void SetMaster(int32_t setting);
    void SetHeadphones(bool on);                            // sounds around the head instead of between two speakers
    // How many recordings an event would start in a patch heard from this distance. Only before the first Render.
    int Reacts(int32_t asset, uint32_t event, float distance, const std::vector<std::pair<uint32_t, float>>& params = {});
    void SetVolume(float master, float music, float speech);
    void SetPaused(bool paused);
    // A loud sound played outside of this mixer; it takes part in the loudness window.
    void NoteLoud(float loudness_db, float seconds);
    // How much the window currently pushes a sound of this loudness down, in dB (0 or less).
    float WindowGain(float loudness_db) const;
    // Distance at which an asset has faded to silence.
    float Range(int32_t asset) const;
    float Loudness(int32_t asset) const;
    // What the explosions do to the view, in degrees: pitch, yaw, roll. As of the last block.
    Vec3 Shake() const;

    void Render(float* stereo, int frames);                 // any number of frames, 48 kHz, interleaved
    TcRuntimeStats Stats() const;

    struct Trace {
        uint32_t handle = 0;
        std::string asset, wave;
        int variation = 0;
        double time = 0.0;
        float gain_db = 0.0f, distance = 0.0f, occlusion = 0.0f;
    };
    void EnableTrace(bool on);
    std::vector<Trace> TakeTrace();                         // recordings started since the last call

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace turncoat::audio

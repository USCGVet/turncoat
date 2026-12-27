#pragma once

#include "tc_sound_runtime.h"

#include "../core/tc_events.h"

#include <array>
#include <deque>
#include <random>
#include <unordered_map>
#include <vector>

// What soldiers shout and what the commander says over the radio, with TC's recordings.
namespace turncoat::audio {

class TcVoices {
public:
    TcVoices(const assets::TcSoundLibrary& lib, TcSoundStore& store, TcSoundRuntime& runtime, uint32_t seed);

    // A soldier says something. `distance` to the listener in metres, `occlusion` 0 open .. 1 behind walls.
    // False when the soldier stays silent: no recording, already talking, said it a moment ago, too many voices.
    bool Say(const TcVoiceEvent& e, float distance, float occlusion);
    // The commander of `own_team` speaks; lines wait for each other.
    void Announce(const TcAnnounceEvent& e, uint8_t own_team, bool rush);
    void Move(int32_t soldier, const Vec3& pos);
    void Update(float dt);
    void Reset();

    bool HasLine(TcVoice line, uint8_t team, bool by_player, bool radio) const;
    bool HasAnnouncement(TcAnnounce line, uint8_t team, bool rush) const;
    bool Talking(int32_t soldier) const;
    int Active() const { return static_cast<int>(talking_.size()); }
    size_t Queued() const { return queue_.size(); }

private:
    struct Talk {
        uint32_t handle = 0;
        double until = 0.0;
        int rank = 0;
        float distance = 0.0f;
        bool near_line = false;
    };
    struct Radio {
        int32_t wave = -1;
        int rank = 0;
        double expires = 0.0;
        uint32_t key = 0;
    };
    using Waves = std::vector<int32_t>;
    static constexpr size_t kLines = static_cast<size_t>(TcVoice::Count);
    static constexpr size_t kOrders = static_cast<size_t>(TcAnnounce::Count);
    static constexpr size_t kClocks = 6u, kOrderClocks = 3u;

    const assets::TcSoundLibrary& lib_;
    TcSoundStore& store_;
    TcSoundRuntime& rt_;
    std::mt19937 rng_;
    double now_ = 0.0;
    int32_t talk_ = -1, talk_self_ = -1, radio_ = -1, radio_self_ = -1, scream_ = -1;

    std::array<std::array<Waves, 2>, kLines> shout_, over_radio_, self_;
    std::array<std::array<Waves, 2>, kOrders> orders_, orders_rush_;

    std::unordered_map<int32_t, Talk> talking_;
    std::unordered_map<uint64_t, double> said_;             // soldier and line -> time
    std::array<std::array<double, 2>, kLines> heard_{};     // last time anybody near said it
    std::array<double, kClocks> clocks_{};                  // last line of a kind, by either side
    std::array<double, kOrderClocks> order_clocks_{};
    std::unordered_map<int32_t, std::vector<uint8_t>> used_; // wave -> how often every variation was heard
    std::deque<Radio> queue_;
    std::unordered_map<uint32_t, double> announced_;
    double radio_free_ = 0.0;

    int32_t choose(const Waves& w);
    int32_t variation(int32_t wave);
    float seconds(int32_t wave, int32_t variation) const;
    uint32_t transmit(int32_t patch, int32_t wave, int32_t variation, float pitch, float* length);
};

} // namespace turncoat::audio

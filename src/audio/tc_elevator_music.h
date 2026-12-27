#pragma once

#include "tc_sound_store.h"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <future>
#include <vector>

// Music for the lifts, an invention of our own: the tunes in music/elevator, and those the player puts into a folder of their own,
// out of the small loudspeaker in the ceiling of a cabin. TC's mixer plays them like any other sound of the level.
namespace turncoat::audio {

inline constexpr const char* kTcLiftMusic = "sound/levels/lifts/music";

// The files in the order they are played: the game's own, then the player's (%LOCALAPPDATA%\Turncoat\elevator_music)
std::vector<std::filesystem::path> ElevatorTunes();

// A tune the way it comes out of that loudspeaker, as a recording of the kind TC has. No bytes: it cannot be read
struct ElevatorTune {
    std::vector<uint8_t> bytes;
    float seconds = 0.0f;
};
ElevatorTune ReadElevatorTune(const std::filesystem::path& file, const std::atomic<bool>& enough);

// What is on: one programme for the whole building, which goes round and round whether somebody listens or not
class TcElevatorMusic {
public:
    // Makes room for the tunes in the library: before anything of it plays. `threaded`: they are read in the background, and the
    // programme begins with any of them.
    TcElevatorMusic(assets::TcSoundLibrary& lib, std::vector<std::filesystem::path> files, bool threaded);
    ~TcElevatorMusic() { enough_ = true; }

    void Step(float dt, TcSoundStore& store);
    void Wait() const { if (reads_.valid()) reads_.wait(); }

    int32_t Asset() const { return asset_; }        // -1 = there is no music
    int32_t Wave() const { return wave_; }
    int32_t Tune() const { return tune_; }          // the variation of Wave() that is on, -1 = none yet
    float At() const { return at_; }                // s into it
    float Left() const { return tune_ < 0 ? 0.0f : tunes_[static_cast<size_t>(tune_)].seconds - at_; }

private:
    struct Place {
        std::filesystem::path file;
        float seconds = 0.0f;
        bool here = false, bad = false;
    };
    std::vector<Place> tunes_;
    int32_t asset_ = -1, wave_ = -1;
    int32_t tune_ = -1, first_ = 0, reading_ = -1;
    float at_ = 0.0f;
    bool threaded_ = false;
    std::atomic<bool> enough_{ false };
    std::future<ElevatorTune> reads_;               // the last one here: it waits for its thread

    int32_t after(int32_t tune) const;
};

} // namespace turncoat::audio

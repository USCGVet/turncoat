#pragma once

#include "../assets/tc_sound_library.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <fstream>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>

// The recordings behind the sound patches: read from the TC install by a background thread, kept in memory in their
// compressed form and decoded while they play.
namespace turncoat::audio {

struct TcClip {
    std::vector<uint8_t> bytes;
    uint32_t base = 0;              // offset of bytes[0] inside its chunk
    std::atomic<int> state{0};      // 0 waiting, 1 ready, 2 failed
    uint64_t used = 0;
    bool pinned = false;
};

class TcSoundStore {
public:
    explicit TcSoundStore(const assets::TcSoundLibrary& lib) : lib_(lib) {}
    ~TcSoundStore();

    void StartThread();
    void SetBudget(size_t bytes) { budget_ = bytes; }

    // The data of one variation, requested if it is not there yet. Safe from any thread.
    std::shared_ptr<TcClip> Get(int32_t wave, uint32_t variation, bool urgent, bool pin = false);
    // Every recording a patch or configuration can play.
    void Prepare(int32_t asset, bool pin);
    void PrepareWave(int32_t wave, bool pin);
    // A recording that is not in the install, and away with it again; what plays goes on
    void Put(int32_t wave, uint32_t variation, std::vector<uint8_t> bytes);
    void Drop(int32_t wave, uint32_t variation);

    // Reads one chunk at once on the calling thread.
    bool ReadNow(const assets::TcChunkPlace& place, std::vector<uint8_t>& out);

    // Loads everything that is waiting on the calling thread (offline rendering, tests).
    void Flush();

    size_t BytesInMemory() const { return in_memory_.load(); }
    size_t Waiting() const;

private:
    struct Job {
        std::shared_ptr<TcClip> clip;
        assets::TcChunkPlace place;
        uint32_t begin = 0, end = 0;
    };
    const assets::TcSoundLibrary& lib_;
    mutable std::mutex mutex_;
    std::condition_variable wake_;
    std::unordered_map<uint64_t, std::shared_ptr<TcClip>> clips_;
    std::vector<Job> urgent_, later_;
    std::vector<std::ifstream> files_;
    std::mutex read_mutex_;
    std::thread thread_;
    bool quit_ = false;
    bool busy_ = false;
    std::atomic<size_t> in_memory_{0};
    size_t budget_ = 64u * 1024u * 1024u;       // for recordings that are not pinned
    std::atomic<size_t> pinned_{0};
    uint64_t clock_ = 0;

    bool next(Job& out);
    bool read(const assets::TcChunkPlace& place, uint32_t begin, uint32_t end, std::vector<uint8_t>& out);
    void load(const Job& job);
    void trim();
};

// Decodes one recording (EA's XAS or 16 bit PCM blocks) from front to back.
class TcStreamDecoder {
public:
    static constexpr int kFrame = 128;
    static constexpr int kMaxChannels = 8;

    // begin: first byte of the stream inside the clip's data.
    bool Open(const std::shared_ptr<TcClip>& clip, uint32_t begin);
    void Close() { clip_.reset(); }
    bool IsOpen() const { return clip_ != nullptr; }
    // Decodes the next samples of every channel into out[channel][...]; 0 at the end.
    int Next(float out[kMaxChannels][kFrame]);
    void Skip(uint32_t samples);

    int Channels() const { return channels_; }
    int Rate() const { return rate_; }
    uint32_t Length() const { return length_; }     // in samples

private:
    std::shared_ptr<TcClip> clip_;
    const uint8_t* pos_ = nullptr;
    const uint8_t* end_ = nullptr;
    const uint8_t* block_end_ = nullptr;
    int codec_ = 0, channels_ = 0, rate_ = 48000;
    uint32_t length_ = 0;
    uint32_t block_left_ = 0;

    bool block();
};

} // namespace turncoat::audio

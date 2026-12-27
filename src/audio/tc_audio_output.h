#pragma once

#include <atomic>
#include <memory>
#include <thread>

struct IXAudio2;

namespace turncoat::audio {

class TcMetroAudio;

// Hands what TcMetroAudio mixes to the sound card, from a thread of its own.
class TcAudioOutput {
public:
    TcAudioOutput();
    ~TcAudioOutput();
    TcAudioOutput(const TcAudioOutput&) = delete;
    TcAudioOutput& operator=(const TcAudioOutput&) = delete;

    // Needs an engine that already has its mastering voice.
    bool Start(IXAudio2* xaudio, TcMetroAudio& source);
    void Stop();
    bool Running() const { return thread_.joinable(); }
    uint32_t Gaps() const { return gaps_.load(); }      // how often the card ran dry
    float SlowestBlock() const { return slowest_ms_.load(); }

private:
    struct Voice;
    std::unique_ptr<Voice> voice_;
    std::thread thread_;
    std::atomic<bool> quit_{false};
    std::atomic<uint32_t> gaps_{0};
    std::atomic<float> slowest_ms_{0.0f};

    void run(TcMetroAudio& source);
};

} // namespace turncoat::audio

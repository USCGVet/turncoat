#include "tc_audio_output.h"

#include "tc_metro_audio.h"

#include <windows.h>
#include <xaudio2.h>

#include <chrono>
#include <cstdlib>
#include <fstream>

namespace turncoat::audio {

namespace {
constexpr int kFrames = TcSoundRuntime::kBlock;
constexpr uint32_t kBuffers = 8;
constexpr uint32_t kFewest = 3;     // waiting for the card: 32 ms
} // namespace

struct TcAudioOutput::Voice : IXAudio2VoiceCallback {
    IXAudio2SourceVoice* voice = nullptr;
    HANDLE wake = CreateEventA(nullptr, FALSE, FALSE, nullptr);
    float data[kBuffers][kFrames * 2]{};

    virtual ~Voice() {
        if (voice) voice->DestroyVoice();
        CloseHandle(wake);
    }
    void STDMETHODCALLTYPE OnBufferEnd(void*) noexcept override { SetEvent(wake); }
    void STDMETHODCALLTYPE OnBufferStart(void*) noexcept override {}
    void STDMETHODCALLTYPE OnLoopEnd(void*) noexcept override {}
    void STDMETHODCALLTYPE OnStreamEnd() noexcept override {}
    void STDMETHODCALLTYPE OnVoiceError(void*, HRESULT) noexcept override {}
    void STDMETHODCALLTYPE OnVoiceProcessingPassStart(UINT32) noexcept override {}
    void STDMETHODCALLTYPE OnVoiceProcessingPassEnd() noexcept override {}
};

TcAudioOutput::TcAudioOutput() = default;
TcAudioOutput::~TcAudioOutput() { Stop(); }

bool TcAudioOutput::Start(IXAudio2* xaudio, TcMetroAudio& source) {
    Stop();
    if (!xaudio) return false;
    auto v = std::make_unique<Voice>();
    WAVEFORMATEX f{};
    f.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
    f.nChannels = 2;
    f.nSamplesPerSec = TcSoundRuntime::kRate;
    f.wBitsPerSample = 32;
    f.nBlockAlign = 8;
    f.nAvgBytesPerSec = f.nSamplesPerSec * f.nBlockAlign;
    if (FAILED(xaudio->CreateSourceVoice(&v->voice, &f, XAUDIO2_VOICE_NOPITCH, 1.0f, v.get())) || !v->voice) return false;
    voice_ = std::move(v);
    quit_ = false;
    thread_ = std::thread([this, &source] { run(source); });
    return true;
}

void TcAudioOutput::Stop() {
    if (thread_.joinable()) {
        quit_ = true;
        SetEvent(voice_->wake);
        thread_.join();
    }
    voice_.reset();
}

void TcAudioOutput::run(TcMetroAudio& source) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    uint32_t next = 0, want = kFewest;
    bool started = false;
    std::ofstream tap; // what goes to the card, as it is: 32-bit floats, left and right
    if (const char* const file = std::getenv("TURNCOAT_SOUND_TAP")) tap.open(file, std::ios::binary | std::ios::app);
    while (!quit_) {
        XAUDIO2_VOICE_STATE s{};
        voice_->voice->GetState(&s, XAUDIO2_VOICE_NOSAMPLESPLAYED);
        if (started && s.BuffersQueued == 0) {
            ++gaps_;
            if (want < kBuffers - 1u) ++want;
        }
        for (uint32_t n = s.BuffersQueued; n < want && !quit_; ++n) {
            const auto t = std::chrono::steady_clock::now();
            source.Render(voice_->data[next], kFrames, TcSoundRuntime::kRate);
            const float ms = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t).count();
            if (ms > slowest_ms_.load()) slowest_ms_ = ms;
            if (tap) tap.write(reinterpret_cast<const char*>(voice_->data[next]), sizeof(voice_->data[next]));
            XAUDIO2_BUFFER b{};
            b.AudioBytes = sizeof(voice_->data[next]);
            b.pAudioData = reinterpret_cast<const BYTE*>(voice_->data[next]);
            voice_->voice->SubmitSourceBuffer(&b);
            next = (next + 1u) % kBuffers;
        }
        if (!started) started = SUCCEEDED(voice_->voice->Start(0));
        WaitForSingleObject(voice_->wake, 100);
    }
    voice_->voice->Stop(0);
}

} // namespace turncoat::audio

#include "tc_elevator_music.h"

#include "../core/user_paths.h"

#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cwctype>
#include <random>

namespace turncoat::audio {

namespace {

namespace fs = std::filesystem;
using Microsoft::WRL::ComPtr;

// Robert Bristow-Johnson's filters
struct Filter {
    double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0, x1 = 0.0, x2 = 0.0, y1 = 0.0, y2 = 0.0;

    float Run(float x) {
        const double y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
        x2 = x1, x1 = x, y2 = y1, y1 = y;
        return static_cast<float>(y);
    }
    enum Kind { Low, High, Peak };
    static Filter Make(Kind kind, double hz, double rate, double q, double gain_db = 0.0) {
        const double w = 6.283185307179586 * std::min(hz, rate * 0.45) / rate, c = std::cos(w), alpha = std::sin(w) / (2.0 * q), a = std::pow(10.0, gain_db / 40.0);
        Filter f;
        double a0 = 1.0 + alpha;
        f.a1 = -2.0 * c;
        f.a2 = 1.0 - alpha;
        if (kind == Low) f.b1 = 1.0 - c, f.b0 = f.b2 = 0.5 * f.b1;
        else if (kind == High) f.b1 = -(1.0 + c), f.b0 = f.b2 = -0.5 * f.b1;
        else f.b0 = 1.0 + alpha * a, f.b1 = f.a1, f.b2 = 1.0 - alpha * a, a0 = 1.0 + alpha / a, f.a2 = 1.0 - alpha / a;
        for (double* v : { &f.b0, &f.b1, &f.b2, &f.a1, &f.a2 }) *v /= a0;
        return f;
    }
};

// All channels in one, by Windows' own decoders
bool decode(const fs::path& file, const std::atomic<bool>& enough, std::vector<float>& mono, uint32_t& rate) {
    ComPtr<IMFSourceReader> reader;
    if (FAILED(MFCreateSourceReaderFromURL(file.wstring().c_str(), nullptr, &reader))) return false;
    constexpr DWORD kFirst = static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM);
    reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS), FALSE);
    ComPtr<IMFMediaType> want, have;
    if (FAILED(reader->SetStreamSelection(kFirst, TRUE)) || FAILED(MFCreateMediaType(&want)) || FAILED(want->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio)) ||
        FAILED(want->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM)) || FAILED(want->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16u)) ||
        FAILED(reader->SetCurrentMediaType(kFirst, nullptr, want.Get())) || FAILED(reader->GetCurrentMediaType(kFirst, &have))) return false;
    UINT32 channels = 0u, hz = 0u, bits = 0u;
    have->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &channels);
    have->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &hz);
    have->GetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, &bits);
    if (channels == 0u || channels > 8u || hz < 8000u || hz > 200000u || bits != 16u) return false;
    rate = hz;
    const size_t most = static_cast<size_t>(hz) * 60u * 12u; // nobody rides longer than that
    while (!enough && mono.size() < most) {
        DWORD flags = 0u;
        ComPtr<IMFSample> sample;
        if (FAILED(reader->ReadSample(kFirst, 0u, nullptr, &flags, nullptr, &sample)) || (flags & (MF_SOURCE_READERF_ENDOFSTREAM | MF_SOURCE_READERF_ERROR)) != 0u) break;
        ComPtr<IMFMediaBuffer> buffer;
        BYTE* bytes = nullptr;
        DWORD size = 0u;
        if (!sample || FAILED(sample->ConvertToContiguousBuffer(&buffer)) || FAILED(buffer->Lock(&bytes, nullptr, &size))) continue;
        const int16_t* s = reinterpret_cast<const int16_t*>(bytes);
        const float scale = 1.0f / (32768.0f * static_cast<float>(channels));
        for (size_t n = size / (2u * channels); n > 0u; --n) {
            int32_t sum = 0;
            for (UINT32 c = 0u; c < channels; ++c) sum += *s++;
            mono.push_back(static_cast<float>(sum) * scale);
        }
        buffer->Unlock();
    }
    return !enough && mono.size() > hz;
}

// Small and tinny: no bass, no top, and something that rings in between
void through_the_loudspeaker(std::vector<float>& x, uint32_t& rate) {
    Filter chain[] = { Filter::Make(Filter::High, 260.0, rate, 0.8), Filter::Make(Filter::High, 180.0, rate, 0.7), Filter::Make(Filter::Peak, 1350.0, rate, 1.1, 4.0),
                       Filter::Make(Filter::Low, 5200.0, rate, 0.6), Filter::Make(Filter::Low, 6500.0, rate, 0.7) };
    double power = 0.0;
    for (float& v : x) {
        for (Filter& f : chain) v = f.Run(v);
        power += static_cast<double>(v) * v;
    }
    // Every tune as loud as the others
    const float gain = 0.1f / static_cast<float>(std::sqrt(power / static_cast<double>(x.size())) + 1.0e-6);
    for (float& v : x) {
        v *= gain;
        if (const float a = std::fabs(v); a > 0.7f) v = std::copysign(0.7f + 0.28f * std::tanh((a - 0.7f) / 0.28f), v);
    }
    // What is left of it needs no more than every second sample
    if (rate >= 32000u) {
        for (size_t i = 0u; i < x.size() / 2u; ++i) x[i] = x[2u * i];
        x.resize(x.size() / 2u);
        rate /= 2u;
    }
    // Nobody waits for the silence at both ends
    const auto loud = [](float v) { return std::fabs(v) > 0.004f; };
    x.erase(std::find_if(x.rbegin(), x.rend(), loud).base(), x.end());
    x.erase(x.begin(), std::find_if(x.begin(), x.end(), loud));
    const size_t soft = std::min<size_t>(x.size() / 4u, rate / 50u);
    for (size_t i = 0u; i < soft; ++i) {
        const float k = static_cast<float>(i) / static_cast<float>(soft);
        x[i] *= k;
        x[x.size() - 1u - i] *= k;
    }
}

// As TcStreamDecoder reads it: a header, then blocks of samples of 16 bits, everything with the high byte first
std::vector<uint8_t> as_recording(const std::vector<float>& x, uint32_t rate) {
    constexpr size_t kBlock = 4096u; // whole frames of the decoder
    std::vector<uint8_t> out;
    out.reserve(x.size() * 2u + (x.size() / kBlock + 2u) * 8u + 16u);
    const auto number = [&](uint32_t v, int bytes) { while (bytes-- > 0) out.push_back(static_cast<uint8_t>(v >> (8 * bytes))); };
    const uint32_t samples = static_cast<uint32_t>(std::min<size_t>(x.size(), 0x0FFFFFFFu));
    number(0x48u, 1);
    number(12u, 3);
    number(0x11u, 1);                   // 16 bit PCM
    number(rate >> 16u, 1);             // one channel
    number(rate & 0xFFFFu, 2);
    number(samples, 4);
    for (size_t at = 0u; at < samples; at += kBlock) {
        const size_t n = std::min<size_t>(kBlock, samples - at);
        number(at + n >= samples ? 0x45u : 0x44u, 1);
        number(static_cast<uint32_t>(8u + 2u * n), 3);
        number(static_cast<uint32_t>(n), 4);
        for (size_t i = 0u; i < n; ++i) number(static_cast<uint16_t>(static_cast<int16_t>(std::lround(std::clamp(x[at + i], -1.0f, 1.0f) * 32767.0f))), 2);
    }
    return out;
}

} // namespace

std::vector<fs::path> ElevatorTunes() {
    std::vector<fs::path> list;
    const auto add = [&](const fs::path& folder) {
        std::vector<fs::path> here;
        std::error_code ec;
        for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
            std::wstring kind = it->path().extension().wstring();
            for (wchar_t& c : kind) c = static_cast<wchar_t>(towlower(c));
            if (kind == L".mp3" || kind == L".wav" || kind == L".m4a" || kind == L".wma" || kind == L".flac") here.push_back(it->path());
        }
        std::sort(here.begin(), here.end());
        list.insert(list.end(), here.begin(), here.end());
        return !here.empty();
    };
    wchar_t exe[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    const fs::path home = fs::path(exe).parent_path();
    for (const fs::path& p : { home / "music" / "elevator", home.parent_path() / "music" / "elevator", fs::path("music") / "elevator" }) if (add(p)) break;
    add(UserDataRoot() / "elevator_music");
    return list;
}

ElevatorTune ReadElevatorTune(const fs::path& file, const std::atomic<bool>& enough) {
    ElevatorTune tune;
    const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    if (SUCCEEDED(MFStartup(MF_VERSION, MFSTARTUP_LITE))) {
        std::vector<float> x;
        uint32_t rate = 0u;
        if (decode(file, enough, x, rate)) {
            through_the_loudspeaker(x, rate);
            tune.seconds = static_cast<float>(x.size()) / static_cast<float>(rate);
            if (tune.seconds > 1.0f) tune.bytes = as_recording(x, rate);
        }
        MFShutdown();
    }
    if (com) CoUninitialize();
    return tune;
}

TcElevatorMusic::TcElevatorMusic(assets::TcSoundLibrary& lib, std::vector<fs::path> files, bool threaded) : threaded_(threaded) {
    const int32_t doors = lib.Find("sound/levels/sp_paris/sfx/sp_paris_sfx_elevator_doors");
    if (files.empty() || doors < 0 || lib.assets[static_cast<size_t>(doors)].kind != assets::TcSoundAsset::Patch) return;
    assets::TcSoundWave wave;
    wave.name = std::string(kTcLiftMusic) + "_wave";
    wave.random = false;
    wave.seekable = true;
    for (fs::path& f : files) {
        assets::TcSoundVariation v;
        v.chunk = static_cast<uint16_t>(wave.chunks.size());
        v.segment = static_cast<uint32_t>(wave.segments.size());
        v.segment_count = 1u;
        wave.chunks.push_back({});
        wave.segments.push_back({});
        wave.variations.push_back(v);
        tunes_.push_back({ std::move(f) });
    }
    wave_ = static_cast<int32_t>(lib.waves.size());
    lib.waves.push_back(std::move(wave));
    // It comes from its place as the noise of the doors does, a little louder than steps and quieter than anything of the war
    assets::TcSoundPatch p = lib.patches[static_cast<size_t>(lib.assets[static_cast<size_t>(doors)].index)];
    p.name = kTcLiftMusic;
    p.loudness = 76.0f;
    p.stop_event = 0u;
    std::fill(p.graph.waves.begin(), p.graph.waves.end(), wave_);
    asset_ = lib.Add(std::move(p));
    if (threaded_) first_ = static_cast<int32_t>(std::random_device{}() % static_cast<uint32_t>(tunes_.size()));
}

int32_t TcElevatorMusic::after(int32_t tune) const {
    const int32_t n = static_cast<int32_t>(tunes_.size());
    for (int32_t k = 1; k <= n; ++k) if (const int32_t i = (tune + k) % n; !tunes_[static_cast<size_t>(i)].bad) return i;
    return -1;
}

void TcElevatorMusic::Step(float dt, TcSoundStore& store) {
    if (asset_ < 0) return;
    constexpr float kPause = 1.5f, kAhead = 20.0f;
    at_ += tune_ >= 0 ? dt : 0.0f;
    if (tune_ >= 0 && Left() < -kPause) {
        if (const int32_t next = after(tune_); next >= 0 && tunes_[static_cast<size_t>(next)].here) {
            if (next != tune_) {
                store.Drop(wave_, static_cast<uint32_t>(tune_));
                tunes_[static_cast<size_t>(tune_)].here = false;
            }
            tune_ = next;
            at_ = 0.0f;
        }
    }
    const int32_t want = tune_ < 0 ? after(first_ - 1 + static_cast<int32_t>(tunes_.size())) : Left() < kAhead ? after(tune_) : -1;
    if (want >= 0 && !tunes_[static_cast<size_t>(want)].here && !reads_.valid()) {
        reading_ = want;
        reads_ = std::async(threaded_ ? std::launch::async : std::launch::deferred,
                            [this, file = tunes_[static_cast<size_t>(want)].file] { return ReadElevatorTune(file, enough_); });
    }
    if (reads_.valid() && (!threaded_ || reads_.wait_for(std::chrono::seconds(0)) == std::future_status::ready)) {
        ElevatorTune t = reads_.get();
        Place& p = tunes_[static_cast<size_t>(reading_)];
        p.seconds = t.seconds;
        p.bad = t.bytes.empty();
        p.here = !p.bad;
        if (p.here) store.Put(wave_, static_cast<uint32_t>(reading_), std::move(t.bytes));
        if (p.here && tune_ < 0) tune_ = reading_, at_ = 0.0f;
    }
}

} // namespace turncoat::audio

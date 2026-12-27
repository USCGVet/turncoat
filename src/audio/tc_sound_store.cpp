#include "tc_sound_store.h"
#include "../core/tc_opened.h"

#include <algorithm>
#include <cmath>
#include <chrono>
#include <cstring>
#include <filesystem>

#include <immintrin.h>

namespace turncoat::audio {

using assets::TcSoundAsset;
using assets::TcSoundVariation;
using assets::TcSoundWave;

namespace {

uint32_t be24(const uint8_t* p) { return (uint32_t(p[0]) << 16) | (uint32_t(p[1]) << 8) | p[2]; }
uint32_t be32(const uint8_t* p) { return (uint32_t(p[0]) << 24) | be24(p + 1); }

constexpr int kXas = 0x14;
constexpr int kPcm16 = 0x11;
constexpr int kXasFrameBytes = 76;

// One channel's frame: four interleaved groups of 32 samples, 4 bits each, with their own predictor and scale.
// The four groups are worked on side by side.
void decode_xas(const uint8_t* in, float* out) {
    static constexpr int kPredict[4] = {0, 240, 460 | (-208 * 65536), 392 | (-220 * 65536)};     // newest sample, the one before
    alignas(16) int32_t predict[4], shift[4], first[4], second[4];
    for (int g = 0; g < 4; ++g) {
        const uint8_t* h = in + g * 4;
        predict[g] = kPredict[h[0] & 3];
        shift[g] = (h[2] & 0x0F) + 8;
        first[g] = static_cast<int16_t>((h[0] & 0xF0) | (h[1] << 8));
        second[g] = static_cast<int16_t>((h[2] & 0xF0) | (h[3] << 8));
    }
    const __m128i ab = _mm_load_si128(reinterpret_cast<const __m128i*>(predict)), sh = _mm_load_si128(reinterpret_cast<const __m128i*>(shift));
    const __m128i half = _mm_set1_epi32(128), low = _mm_set1_epi32(-32768), high = _mm_set1_epi32(32767);
    __m128i row[32];
    row[0] = _mm_load_si128(reinterpret_cast<const __m128i*>(first));
    row[1] = _mm_load_si128(reinterpret_cast<const __m128i*>(second));
    __m128i past = _mm_blend_epi16(row[1], _mm_slli_epi32(row[0], 16), 0xAA);
    const auto next = [&](__m128i nibble_at_top) {
        const __m128i sum = _mm_add_epi32(_mm_add_epi32(_mm_srav_epi32(nibble_at_top, sh), half), _mm_madd_epi16(past, ab));
        const __m128i s = _mm_max_epi32(_mm_min_epi32(_mm_srai_epi32(sum, 8), high), low);
        past = _mm_blend_epi16(s, _mm_slli_epi32(past, 16), 0xAA);
        return s;
    };
    const __m128i top = _mm_set1_epi32(static_cast<int>(0xF0000000u));
    for (int r = 0; r < 15; ++r) {
        int32_t bytes;
        std::memcpy(&bytes, in + 16 + r * 4, 4);
        const __m128i v = _mm_cvtepu8_epi32(_mm_cvtsi32_si128(bytes));
        row[2 + r * 2] = next(_mm_and_si128(_mm_slli_epi32(v, 24), top));
        row[3 + r * 2] = next(_mm_slli_epi32(v, 28));
    }
    const __m128 scale = _mm_set1_ps(1.0f / 32768.0f);
    for (int i = 0; i < 32; i += 4) {
        __m128 a = _mm_mul_ps(_mm_cvtepi32_ps(row[i]), scale), b = _mm_mul_ps(_mm_cvtepi32_ps(row[i + 1]), scale);
        __m128 c = _mm_mul_ps(_mm_cvtepi32_ps(row[i + 2]), scale), d = _mm_mul_ps(_mm_cvtepi32_ps(row[i + 3]), scale);
        _MM_TRANSPOSE4_PS(a, b, c, d);
        _mm_storeu_ps(out + i, a);
        _mm_storeu_ps(out + 32 + i, b);
        _mm_storeu_ps(out + 64 + i, c);
        _mm_storeu_ps(out + 96 + i, d);
    }
}

} // namespace

TcSoundStore::~TcSoundStore() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        quit_ = true;
    }
    wake_.notify_all();
    if (thread_.joinable()) thread_.join();
}

void TcSoundStore::StartThread() {
    if (thread_.joinable()) return;
    thread_ = std::thread([this] {
        for (;;) {
            Job job;
            {
                std::unique_lock<std::mutex> lock(mutex_);
                wake_.wait(lock, [&] { return quit_ || !urgent_.empty() || !later_.empty(); });
                if (quit_) return;
            }
            while (next(job)) load(job);
        }
    });
}

size_t TcSoundStore::Waiting() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return urgent_.size() + later_.size() + (busy_ ? 1u : 0u);
}

bool TcSoundStore::next(Job& out) {
    std::lock_guard<std::mutex> lock(mutex_);
    busy_ = false;
    if (quit_) return false;
    std::vector<Job>& from = urgent_.empty() ? later_ : urgent_;
    if (from.empty()) return false;
    out = std::move(from.front());
    from.erase(from.begin());
    busy_ = true;
    return true;
}

// Part of a chunk; packed chunks are always read and unpacked as a whole.
bool TcSoundStore::read(const assets::TcChunkPlace& place, uint32_t begin, uint32_t end, std::vector<uint8_t>& out) {
    std::vector<uint8_t> raw;
    {
        std::lock_guard<std::mutex> lock(read_mutex_);
        if (files_.size() < lib_.files.size()) files_.resize(lib_.files.size());
        if (place.file >= files_.size() || place.size == 0u) return false;
        if (TcOpenedList* const list = TcOpenedList::Get()) list->Note('C', lib_.files[place.file] + ' ' + std::to_string(place.offset + (place.packed ? 0u : begin)));
        std::ifstream& f = files_[place.file];
        if (!f.is_open()) f.open(std::filesystem::path(lib_.root) / lib_.files[place.file], std::ios::binary);
        const uint32_t from = place.packed ? 0u : begin;
        const uint32_t to = place.packed ? place.size : std::min(end, place.size);
        if (!f.is_open() || to <= from) return false;
        raw.resize(to - from);
        f.clear();
        f.seekg(static_cast<std::streamoff>(place.offset + from));
        if (!f.read(reinterpret_cast<char*>(raw.data()), static_cast<std::streamsize>(raw.size()))) return false;
    }
    if (place.packed) return assets::TcUnpackChunk(raw, out);
    out = std::move(raw);
    return true;
}

bool TcSoundStore::ReadNow(const assets::TcChunkPlace& place, std::vector<uint8_t>& out) {
    return read(place, 0u, place.size, out);
}

void TcSoundStore::load(const Job& job) {
    if (job.clip->state.load() != 0) return;
    const bool ok = read(job.place, job.begin, job.end, job.clip->bytes);
    job.clip->base = job.place.packed ? 0u : job.begin;
    if (ok) in_memory_ += job.clip->bytes.size();
    job.clip->state.store(ok ? 1 : 2, std::memory_order_release);
    trim();
}

void TcSoundStore::trim() {
    if (in_memory_.load() <= budget_ + pinned_.load()) return;
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<std::pair<uint64_t, uint64_t>> old;
    size_t pinned = 0;
    for (const auto& [key, c] : clips_) {
        if (c->pinned && c->state.load() == 1) pinned += c->bytes.size();
        if (!c->pinned && c->state.load() == 1 && c.use_count() == 1) old.emplace_back(c->used, key);
    }
    pinned_ = pinned;
    std::sort(old.begin(), old.end());
    for (const auto& [used, key] : old) {
        if (in_memory_.load() <= pinned + budget_ * 9u / 10u) break;
        in_memory_ -= clips_[key]->bytes.size();
        clips_.erase(key);
    }
}

std::shared_ptr<TcClip> TcSoundStore::Get(int32_t wave, uint32_t variation, bool urgent, bool pin) {
    if (wave < 0 || static_cast<size_t>(wave) >= lib_.waves.size()) return nullptr;
    const TcSoundWave& w = lib_.waves[static_cast<size_t>(wave)];
    if (variation >= w.variations.size()) return nullptr;
    const TcSoundVariation& v = w.variations[variation];
    const assets::TcChunkPlace& place = w.chunks[v.chunk];
    // Voice recordings lie unpacked in one big file: only the line itself is read. Others come as whole chunks.
    const bool whole = place.packed != 0u;
    const uint64_t key = (static_cast<uint64_t>(wave) << 24) | (whole ? 0x800000u | v.chunk : variation);
    bool added = false;
    std::shared_ptr<TcClip> clip;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        std::shared_ptr<TcClip>& slot = clips_[key];
        if (!slot) {
            slot = std::make_shared<TcClip>();
            Job job;
            job.clip = slot;
            job.place = place;
            if (!whole) {
                job.begin = w.segments[v.segment].offset;
                job.end = v.end > job.begin ? v.end : place.size;
            }
            (urgent ? urgent_ : later_).push_back(std::move(job));
            added = true;
        } else if (urgent && slot->state.load() == 0) {
            for (size_t i = 0; i < later_.size(); ++i) {
                if (later_[i].clip != slot) continue;
                urgent_.push_back(std::move(later_[i]));
                later_.erase(later_.begin() + static_cast<std::ptrdiff_t>(i));
                break;
            }
        }
        slot->used = ++clock_;
        slot->pinned = slot->pinned || pin;
        clip = slot;
    }
    if (added) wake_.notify_one();
    return clip;
}

void TcSoundStore::Put(int32_t wave, uint32_t variation, std::vector<uint8_t> bytes) {
    Drop(wave, variation);
    auto clip = std::make_shared<TcClip>();
    clip->bytes = std::move(bytes);
    clip->pinned = true;
    clip->state.store(1);
    std::lock_guard<std::mutex> lock(mutex_);
    in_memory_ += clip->bytes.size();
    pinned_ += clip->bytes.size();
    clips_[(static_cast<uint64_t>(wave) << 24) | variation] = std::move(clip);
}

void TcSoundStore::Drop(int32_t wave, uint32_t variation) {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = clips_.find((static_cast<uint64_t>(wave) << 24) | variation);
    if (it == clips_.end()) return;
    if (it->second->state.load() == 1) {
        in_memory_ -= it->second->bytes.size();
        pinned_ -= std::min<size_t>(pinned_.load(), it->second->bytes.size());
    }
    clips_.erase(it);
}

void TcSoundStore::PrepareWave(int32_t wave, bool pin) {
    if (wave < 0 || static_cast<size_t>(wave) >= lib_.waves.size()) return;
    const TcSoundWave& w = lib_.waves[static_cast<size_t>(wave)];
    uint32_t last = UINT32_MAX;
    for (uint32_t i = 0; i < w.variations.size(); ++i) {
        const bool whole = w.chunks[w.variations[i].chunk].packed != 0u;
        if (whole && w.variations[i].chunk == last) continue;
        last = w.variations[i].chunk;
        Get(wave, i, false, pin);
    }
}

void TcSoundStore::Prepare(int32_t asset, bool pin) {
    if (asset < 0 || static_cast<size_t>(asset) >= lib_.assets.size()) return;
    const TcSoundAsset& a = lib_.assets[static_cast<size_t>(asset)];
    if (a.kind == TcSoundAsset::Wave) {
        PrepareWave(a.index, pin);
        return;
    }
    int32_t patch = a.index;
    if (a.kind == TcSoundAsset::Config) {
        const assets::TcSoundConfig& c = lib_.configs[static_cast<size_t>(a.index)];
        for (const auto& [name, wave] : c.waves) PrepareWave(wave, pin);
        patch = c.patch;
    }
    for (const int32_t w : lib_.patches[static_cast<size_t>(patch)].graph.waves) PrepareWave(w, pin);
}

void TcSoundStore::Flush() {
    Job job;
    while (next(job)) load(job);
    // The background thread may still be at work on one.
    while (Waiting() > 0u) std::this_thread::sleep_for(std::chrono::milliseconds(1));
}

bool TcStreamDecoder::Open(const std::shared_ptr<TcClip>& clip, uint32_t begin) {
    clip_.reset();
    if (!clip || clip->state.load(std::memory_order_acquire) != 1 || begin < clip->base) return false;
    const size_t off = begin - clip->base;
    if (off + 16u > clip->bytes.size() || clip->bytes[off] != 0x48) return false;
    const uint8_t* p = clip->bytes.data() + off;
    const uint32_t header = be24(p + 1);
    codec_ = p[4];
    channels_ = (p[5] >> 2) + 1;
    rate_ = static_cast<int>(((p[5] & 3u) << 16) | (uint32_t(p[6]) << 8) | p[7]);
    length_ = be32(p + 8) & 0x0FFFFFFFu;
    if (header < 12u || off + header > clip->bytes.size() || rate_ < 4000 || channels_ > kMaxChannels ||
        (codec_ != kXas && codec_ != kPcm16)) return false;
    pos_ = p + header;
    end_ = clip->bytes.data() + clip->bytes.size();
    block_left_ = 0u;
    clip_ = clip;
    return true;
}

bool TcStreamDecoder::block() {
    while (pos_ && pos_ + 8 <= end_) {
        const uint8_t id = pos_[0];
        const uint32_t size = be24(pos_ + 1);
        if ((id != 0x44 && id != 0x45) || size < 8u || pos_ + size > end_) break;
        block_left_ = be32(pos_ + 4);
        block_end_ = pos_ + size;
        pos_ += 8;
        if (id == 0x45) end_ = block_end_;      // the last one
        if (block_left_ > 0u) return true;
        pos_ = block_end_;
    }
    clip_.reset();
    return false;
}

int TcStreamDecoder::Next(float out[kMaxChannels][kFrame]) {
    if (!clip_) return 0;
    if (block_left_ == 0u && !block()) return 0;
    const int n = static_cast<int>(std::min<uint32_t>(block_left_, kFrame));
    if (codec_ == kXas) {
        const size_t bytes = static_cast<size_t>(kXasFrameBytes) * static_cast<size_t>(channels_);
        if (pos_ + bytes > block_end_) { clip_.reset(); return 0; }
        for (int c = 0; c < channels_; ++c) decode_xas(pos_ + c * kXasFrameBytes, out[c]);
        pos_ += bytes;
    } else {
        if (pos_ + n * channels_ * 2 > block_end_) { clip_.reset(); return 0; }
        for (int i = 0; i < n; ++i) {
            for (int c = 0; c < channels_; ++c, pos_ += 2) {
                out[c][i] = static_cast<float>(static_cast<int16_t>((pos_[0] << 8) | pos_[1])) * (1.0f / 32768.0f);
            }
        }
    }
    block_left_ -= static_cast<uint32_t>(n);
    if (block_left_ == 0u) pos_ = block_end_;
    return n;
}

void TcStreamDecoder::Skip(uint32_t samples) {
    while (clip_ && samples >= static_cast<uint32_t>(kFrame)) {
        if (block_left_ == 0u && !block()) return;
        // Whole blocks and frames can be passed without decoding: no frame depends on the one before.
        if (samples >= block_left_) {
            samples -= block_left_;
            block_left_ = 0u;
            pos_ = block_end_;
            continue;
        }
        const uint32_t frames = samples / static_cast<uint32_t>(kFrame);
        const uint32_t bytes = codec_ == kXas ? static_cast<uint32_t>(kXasFrameBytes * channels_) : static_cast<uint32_t>(kFrame * 2 * channels_);
        pos_ += static_cast<size_t>(frames) * bytes;
        block_left_ -= frames * static_cast<uint32_t>(kFrame);
        samples -= frames * static_cast<uint32_t>(kFrame);
    }
}

} // namespace turncoat::audio

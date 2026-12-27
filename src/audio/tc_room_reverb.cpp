#include "tc_room_reverb.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace turncoat::audio {

namespace {

constexpr int kN = TcRoomReverb::kSize;

struct Tables {
    std::array<std::complex<float>, kN / 2> w;
    std::array<uint16_t, kN> rev;
    Tables() {
        for (int i = 0; i < kN / 2; ++i) {
            const double a = -2.0 * 3.14159265358979323846 * i / kN;
            w[static_cast<size_t>(i)] = {static_cast<float>(std::cos(a)), static_cast<float>(std::sin(a))};
        }
        for (int i = 0; i < kN; ++i) {
            int r = 0;
            for (int b = 0; b < 10; ++b) r |= ((i >> b) & 1) << (9 - b);
            rev[static_cast<size_t>(i)] = static_cast<uint16_t>(r);
        }
    }
};

const Tables& tables() {
    static const Tables t;
    return t;
}

uint32_t be32(const uint8_t* p) { return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3]; }
int16_t be16(const uint8_t* p) { return static_cast<int16_t>((p[0] << 8) | p[1]); }

} // namespace

void Fft1024(std::complex<float>* x, bool inverse) {
    const Tables& t = tables();
    for (int i = 0; i < kN; ++i) {
        const int r = t.rev[static_cast<size_t>(i)];
        if (r > i) std::swap(x[i], x[r]);
    }
    float* f = reinterpret_cast<float*>(x);
    const float sign = inverse ? -1.0f : 1.0f;
    for (int len = 2; len <= kN; len <<= 1) {
        const int half = len / 2, step = kN / len;
        for (int i = 0; i < kN; i += len) {
            for (int k = 0; k < half; ++k) {
                const std::complex<float>& w = t.w[static_cast<size_t>(k * step)];
                const float wr = w.real(), wi = w.imag() * sign;
                float* a = f + 2 * (i + k);
                float* b = f + 2 * (i + k + half);
                const float br = b[0] * wr - b[1] * wi, bi = b[0] * wi + b[1] * wr;
                b[0] = a[0] - br;
                b[1] = a[1] - bi;
                a[0] += br;
                a[1] += bi;
            }
        }
    }
}

bool TcRoomReverb::Load(const std::vector<uint8_t>& data) {
    parts_.clear();
    past_.clear();
    if (data.size() < 48u || std::memcmp(data.data(), "irf1", 4) != 0) return false;
    const uint32_t channels = be32(data.data() + 8), size = be32(data.data() + 20), values = be32(data.data() + 28);
    if (channels != 2u || size != static_cast<uint32_t>(kSize) || values == 0u || values > 1024u) return false;
    // Each partition: its scale, padding to 16 bytes, then real and imaginary parts in turn.
    const size_t stride = 16u + values * 2u;
    const size_t count = (data.size() - 48u) / stride & ~size_t{1};
    if (count < 2u) return false;
    bins_ = static_cast<int>(values / 2u);
    for (size_t p = 0; p < count; ++p) {
        const uint8_t* q = data.data() + 48u + p * stride;
        const float scale = 1.0f / std::max(1.0f, static_cast<float>(be16(q)));
        std::vector<Bin> h(static_cast<size_t>(bins_));
        for (int i = 0; i < bins_; ++i) h[static_cast<size_t>(i)] = {be16(q + 16 + i * 4) * scale, be16(q + 18 + i * 4) * scale};
        parts_.push_back(std::move(h));
    }
    past_.assign(parts_.size(), std::vector<Bin>(static_cast<size_t>(bins_)));
    tail_left_.assign(kHop, 0.0f);
    tail_right_.assign(kHop, 0.0f);
    at_ = 0;
    return true;
}

void TcRoomReverb::Clear() {
    for (auto& p : past_) std::fill(p.begin(), p.end(), Bin{});
    std::fill(tail_left_.begin(), tail_left_.end(), 0.0f);
    std::fill(tail_right_.begin(), tail_right_.end(), 0.0f);
}

void TcRoomReverb::Process(const float* left, const float* right, float* out_left, float* out_right) {
    if (parts_.empty()) {
        std::fill(out_left, out_left + kHop, 0.0f);
        std::fill(out_right, out_right + kHop, 0.0f);
        return;
    }
    // Both channels go through one complex transform: left is the real part, right the imaginary one.
    std::array<Bin, kSize> x{};
    for (int i = 0; i < kHop; ++i) x[static_cast<size_t>(i)] = {left[i], right[i]};
    Fft1024(x.data(), false);
    const size_t rows = parts_.size() / 2u;
    at_ = (at_ + rows - 1u) % rows;
    std::vector<Bin>& xl = past_[at_ * 2u];
    std::vector<Bin>& xr = past_[at_ * 2u + 1u];
    for (int k = 0; k < bins_; ++k) {
        const Bin a = x[static_cast<size_t>(k)], b = std::conj(x[static_cast<size_t>((kSize - k) % kSize)]);
        const Bin d = a - b;
        xl[static_cast<size_t>(k)] = 0.5f * (a + b);
        xr[static_cast<size_t>(k)] = {0.5f * d.imag(), -0.5f * d.real()};
    }
    std::vector<float> acc[2];
    for (int c = 0; c < 2; ++c) {
        acc[c].assign(static_cast<size_t>(bins_) * 2u, 0.0f);
        float* y = acc[c].data();
        for (size_t p = 0; p < rows; ++p) {
            const float* h = reinterpret_cast<const float*>(parts_[p * 2u + static_cast<size_t>(c)].data());
            const float* s = reinterpret_cast<const float*>(past_[((at_ + p) % rows) * 2u + static_cast<size_t>(c)].data());
            for (int k = 0; k < bins_; ++k) {
                y[2 * k] += h[2 * k] * s[2 * k] - h[2 * k + 1] * s[2 * k + 1];
                y[2 * k + 1] += h[2 * k] * s[2 * k + 1] + h[2 * k + 1] * s[2 * k];
            }
        }
    }
    std::array<Bin, kSize> z{};
    for (int k = 0; k < bins_; ++k) {
        const Bin l{acc[0][static_cast<size_t>(2 * k)], k ? acc[0][static_cast<size_t>(2 * k + 1)] : 0.0f};
        const Bin r{acc[1][static_cast<size_t>(2 * k)], k ? acc[1][static_cast<size_t>(2 * k + 1)] : 0.0f};
        z[static_cast<size_t>(k)] = {l.real() - r.imag(), l.imag() + r.real()};
        if (k) z[static_cast<size_t>(kSize - k)] = {l.real() + r.imag(), -l.imag() + r.real()};
    }
    Fft1024(z.data(), true);
    constexpr float kScale = 1.0f / static_cast<float>(kSize);
    for (int i = 0; i < kHop; ++i) {
        out_left[i] = z[static_cast<size_t>(i)].real() * kScale + tail_left_[static_cast<size_t>(i)];
        out_right[i] = z[static_cast<size_t>(i)].imag() * kScale + tail_right_[static_cast<size_t>(i)];
        tail_left_[static_cast<size_t>(i)] = z[static_cast<size_t>(i + kHop)].real() * kScale;
        tail_right_[static_cast<size_t>(i)] = z[static_cast<size_t>(i + kHop)].imag() * kScale;
    }
}

} // namespace turncoat::audio

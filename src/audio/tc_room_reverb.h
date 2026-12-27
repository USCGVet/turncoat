#pragma once

#include <complex>
#include <cstdint>
#include <vector>

// Convolution with one of TC's room responses. The game stores them cut into 512-sample partitions that are
// already transformed (1024-point spectra, the lowest 448 bins), so they can be used as they are.
namespace turncoat::audio {

class TcRoomReverb {
public:
    static constexpr int kHop = 512;
    static constexpr int kSize = 1024;

    // Reads the data of an ImpulseResponseAsset; false when the format is unknown.
    bool Load(const std::vector<uint8_t>& data);
    void Clear();
    bool Loaded() const { return !parts_.empty(); }
    float Seconds() const { return static_cast<float>(parts_.size() / 2u * kHop) / 48000.0f; }

    // kHop samples per channel in, the same number out.
    void Process(const float* left, const float* right, float* out_left, float* out_right);

private:
    using Bin = std::complex<float>;
    int bins_ = 0;
    size_t at_ = 0;
    std::vector<std::vector<Bin>> parts_;       // partition * 2 + channel
    std::vector<std::vector<Bin>> past_;        // spectra of the input, the same layout
    std::vector<float> tail_left_, tail_right_;
};

// In place, 1024 points. inverse: not scaled.
void Fft1024(std::complex<float>* x, bool inverse);

} // namespace turncoat::audio

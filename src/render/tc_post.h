#pragma once
// The picture chain of TC levels after the scene is drawn: exposure measurement, bloom, camera effects, colour grading.
// The order of the passes lives here once; each renderer only knows how to run one compute pass.

#include "tc_look.h"

#include <cstdint>
#include <initializer_list>

namespace turncoat::render {

enum TcPostShader : uint32_t {
    kPostBloomDown = 0u,
    kPostBloomUp,
    kPostMean,
    kPostBlur,
    kPostFlareSeen,
    kPostFlares,
    kPostFinal,
    kPostShaderCount
};
inline constexpr const char* kTcPostEntry[kPostShaderCount] = { "B3BloomDownCS", "B3BloomUpCS", "B3MeanCS", "B3BlurCS", "B3FlareSeenCS", "B3FlaresCS", "B3FinalCS" };

class TcPostDevice {
public:
    // Pictures the renderer brings along, and from kOwn on the ones this chain makes
    enum : int { kScene = 0, kDepth, kNearDepth, kVelocity, kOutput, kOwn = 8, kOwnMax = 40 };
    virtual ~TcPostDevice() = default;
    virtual bool Target(int id, uint32_t w, uint32_t h, uint32_t dxgi_format) = 0;
    // Runs a shader over w x h pixels in groups of 8 x 8
    virtual void Run(TcPostShader shader, std::initializer_list<int> in, std::initializer_list<int> out, const float (&k)[8], uint32_t w, uint32_t h) = 0;
    // Asks for a 1 x 1 picture back; it arrives a few frames later through TcLook::SetMeasuredLuminance
    virtual void ReadBack(int id) = 0;
};

void RunTcPost(TcPostDevice& dev, const TcLook& look, uint32_t width, uint32_t height);

} // namespace turncoat::render

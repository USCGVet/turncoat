#include "tc_post.h"

#include <algorithm>

namespace turncoat::render {

namespace {
constexpr uint32_t kHalf4 = 10u;  // DXGI_FORMAT_R16G16B16A16_FLOAT
constexpr uint32_t kFloat4 = 2u;  // DXGI_FORMAT_R32G32B32A32_FLOAT
constexpr int kBloom = TcPostDevice::kOwn;          // six levels, half the size each
constexpr int kBloomUp = TcPostDevice::kOwn + 6;    // the way back up, five levels
constexpr int kMean = TcPostDevice::kOwn + 11;
constexpr int kBlurred = TcPostDevice::kOwn + 12;
constexpr int kFlareSeen = TcPostDevice::kOwn + 13;
constexpr int kFlares = TcPostDevice::kOwn + 14;
constexpr int kLevels = 6;
} // namespace

void RunTcPost(TcPostDevice& dev, const TcLook& look, uint32_t width, uint32_t height) {
    using D = TcPostDevice;
    uint32_t w[kLevels], h[kLevels];
    for (int i = 0; i < kLevels; ++i) {
        w[i] = std::max(1u, (i ? w[i - 1] : width) / 2u);
        h[i] = std::max(1u, (i ? h[i - 1] : height) / 2u);
        if (!dev.Target(kBloom + i, w[i], h[i], kHalf4)) return;
        if (i < kLevels - 1 && !dev.Target(kBloomUp + i, w[i], h[i], kHalf4)) return;
    }
    if (!dev.Target(kMean, 1u, 1u, kFloat4)) return;

    for (int i = 0; i < kLevels; ++i) {
        const float sw = static_cast<float>(i ? w[i - 1] : width), sh = static_cast<float>(i ? h[i - 1] : height);
        dev.Run(kPostBloomDown, { i ? kBloom + i - 1 : static_cast<int>(D::kScene) }, { kBloom + i },
                { 1.0f / sw, 1.0f / sh, i == 0 ? 1.0f : 0.0f, 0.0f, 1.0f / static_cast<float>(w[i]), 1.0f / static_cast<float>(h[i]), 0.0f, 0.0f }, w[i], h[i]);
    }
    dev.Run(kPostMean, { kBloom + 2 }, { kMean }, { look.MeterArea(), 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f }, 1u, 1u);
    dev.ReadBack(kMean);
    for (int i = kLevels - 2; i >= 0; --i) {
        const int below = i == kLevels - 2 ? kBloom + kLevels - 1 : kBloomUp + i + 1;
        dev.Run(kPostBloomUp, { kBloom + i, below }, { kBloomUp + i },
                { 1.0f / static_cast<float>(w[i + 1]), 1.0f / static_cast<float>(h[i + 1]), 0.0f, 0.0f,
                  1.0f / static_cast<float>(w[i]), 1.0f / static_cast<float>(h[i]), 0.0f, 0.0f }, w[i], h[i]);
    }

    // Only when there is something to blur
    const TcLookConstants& c = look.constants;
    int scene = D::kScene;
    if ((c.edges.x > 0.01f || look.ViewMoves()) && dev.Target(kBlurred, width, height, kHalf4)) {
        dev.Run(kPostBlur, { D::kScene, D::kDepth, D::kNearDepth }, { kBlurred }, { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f }, width, height);
        scene = kBlurred;
    }
    const bool flares = c.flare_count.y > 0.5f && dev.Target(kFlareSeen, TcFlares::kMaxLights, 1u, kHalf4) && dev.Target(kFlares, w[0], h[0], kHalf4);
    if (flares) {
        dev.Run(kPostFlareSeen, { D::kDepth, D::kNearDepth }, { kFlareSeen }, { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f }, TcFlares::kMaxLights, 1u);
        dev.Run(kPostFlares, { kFlareSeen }, { kFlares }, { 0.0f, 0.0f, 0.0f, 0.0f, 1.0f / static_cast<float>(w[0]), 1.0f / static_cast<float>(h[0]), 0.0f, 0.0f },
                w[0], h[0]);
    }
    dev.Run(kPostFinal, { scene, kBloomUp, flares ? kFlares : kBloomUp }, { D::kOutput },
            { flares ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f }, width, height);
}

} // namespace turncoat::render

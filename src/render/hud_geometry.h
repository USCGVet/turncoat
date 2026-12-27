#pragma once

// Vertices, batches and CPU side textures shared by the HUD code and both render backends.

#include <algorithm>
#include <cstdint>
#include <vector>

namespace turncoat::render {

enum class HudTextureKind : uint8_t {
    Font = 0,
    Minimap = 1,
    UiAtlas = 2,
    TcAtlas = 3,   // glyphs, icons and pictures of TC's UI, filled while the game runs
    TcMap = 4      // TC's map of the level
};

struct HudVertex {
    float x, y;
    float u, v;
    float r, g, b, a;
};

struct HudDrawBatch {
    HudTextureKind texture = HudTextureKind::Font;
    uint32_t first_vertex = 0;
    uint32_t vertex_count = 0;
};

struct HudFrameGeometry {
    std::vector<HudVertex> vertices;
    std::vector<HudDrawBatch> batches;
};

// A texture that changes while the game runs. The backends copy the touched boxes and
// make a new GPU texture when `generation` changes.
struct HudDynamicTexture {
    struct Box { uint32_t x0 = 0u, y0 = 0u, x1 = 0u, y1 = 0u; };
    uint32_t w = 0u, h = 0u;
    uint32_t generation = 0u;
    std::vector<uint8_t> rgba;
    std::vector<Box> touched;

    void Resize(uint32_t nw, uint32_t nh) {
        w = nw;
        h = nh;
        rgba.assign(static_cast<size_t>(w) * h * 4u, 0u);
        ++generation;
        touched.assign(1u, { 0u, 0u, w, h });
    }
    // New signs get their places all over the texture: a single box around them would be most of it
    void Touch(uint32_t ax0, uint32_t ay0, uint32_t ax1, uint32_t ay1) {
        constexpr size_t kBoxes = 96u;
        for (const Box& b : touched) if (ax0 >= b.x0 && ay0 >= b.y0 && ax1 <= b.x1 && ay1 <= b.y1) return;
        if (touched.size() < kBoxes) { touched.push_back({ ax0, ay0, ax1, ay1 }); return; }
        Box all{ ax0, ay0, ax1, ay1 };
        for (const Box& b : touched) all = { std::min(all.x0, b.x0), std::min(all.y0, b.y0), std::max(all.x1, b.x1), std::max(all.y1, b.y1) };
        touched.assign(1u, all);
    }
    bool dirty() const { return !touched.empty(); }
    void Clean() { touched.clear(); }
};

} // namespace turncoat::render

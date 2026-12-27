#pragma once

// Snow outside on the days of core/holiday.h: a few light flakes round the camera, and none below a roof.

#include "../core/engine_interfaces.h"
#include "../core/types.h"

#include <vector>

namespace turncoat::render {

// How high the topmost thing stands at every place of a level. Above it there is nothing but the sky
class RoofMap {
public:
    void Build(const LoadedLevel& level);
    bool ready() const { return !top_.empty(); }
    float Top(float x, float z) const;                                              // m, far above everything outside of the map
    float Lowest(float x0, float z0, float x1, float z1) const;                     // a lower bound for all places in between

private:
    static constexpr float kCell = 0.5f;                                            // m
    static constexpr int kBlock = 16;                                               // cells
    void Place(const LoadedLevel& level, size_t first, size_t of);
    void Triangle(const Vec3& a, const Vec3& b, const Vec3& c);
    void Raise(int x, int z, float y) { float& t = top_[static_cast<size_t>(z) * static_cast<size_t>(w_) + static_cast<size_t>(x)]; if (y > t) t = y; }

    float x0_ = 0.0f, z0_ = 0.0f;
    int w_ = 0, h_ = 0, blocks_w_ = 0, blocks_h_ = 0;
    std::vector<float> top_, lowest_;                                               // by cell, by block
};

class HolidaySnow {
public:
    void SetLevel(const LoadedLevel& level) { level_ = &level; roofs_ = {}; }
    void Fall(RenderFrameData& f);                                                  // adds to the sprites of the picture, which lie far to near
    const RoofMap& roofs() const { return roofs_; }

private:
    const LoadedLevel* level_ = nullptr;
    RoofMap roofs_;
    struct Seed { Vec3 at; float size, phase; };
    struct Order { float depth; uint32_t flake; };
    std::vector<Seed> seeds_;
    std::vector<TcFxQuad> flakes_;
    std::vector<Order> order_;
};

} // namespace turncoat::render

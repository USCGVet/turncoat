#pragma once
// Strews grass, flowers, leaves and litter over the painted ground of a TC level, in squares around the camera. The same
// place always gets the same things. Both renderers draw what Collect returns, many copies at once.

#include "../core/tc_scatter_data.h"

#include <memory>
#include <unordered_map>
#include <vector>

namespace turncoat { struct TcGraphData; }

namespace turncoat::render {

// One copy, as the vertex shader reads it
struct TcScatterInstance {
    Vec3 foot;
    float turn = 0.0f;                  // around itself, in radians
    float width = 0.0f, height = 0.0f;
    float lean_x = 0.0f, lean_z = 0.0f; // of the direction in which it grows
};
static_assert(sizeof(TcScatterInstance) == 32, "two float4 for each copy");

class TcScatter {
public:
    struct Batch { uint32_t kind = 0u, first = 0u, count = 0u; };

    // `north_first`: the first row of the renderer's ground mesh lies in the north and its squares are cut the other way
    void SetLevel(std::shared_ptr<const TcGraphData> data, const TerrainData& terrain, bool north_first);
    bool Active() const { return data_ != nullptr; }
    // Only this share of the things, 1 = all
    void SetShare(float share) { share_ = share; }
    // After the ground has changed there
    void Forget(const Vec3& at, float radius);
    // What the camera may see, sorted by kind, the near squares first. Empty below ground. `ground` = the vertices of the mesh
    const std::vector<TcScatterInstance>& Collect(const Vec3& eye, const Mat4& view_proj, const TcGroundVertex* ground);
    const std::vector<Batch>& Batches() const { return batches_; }

private:
    struct Square {
        std::vector<TcScatterInstance> things;
        std::vector<uint32_t> first; // of each kind, and the end
        float low = 0.0f, high = 0.0f;
    };
    void Grow(uint32_t cx, uint32_t cz, const TcGroundVertex* ground, Square& out) const;
    float Painted(uint32_t layer, float x, float z) const;
    float Growth(uint32_t patches, float x, float z) const;

    std::shared_ptr<const TcGraphData> data_;
    float share_ = 1.0f;
    std::vector<uint8_t> open_; // squares of the ground mesh without ground
    std::unordered_map<uint32_t, Square> squares_;
    std::vector<TcScatterInstance> seen_;
    std::vector<Batch> batches_;
    float half_ = 512.0f;
    uint32_t side_ = 0u;
    bool north_first_ = false;
};

} // namespace turncoat::render

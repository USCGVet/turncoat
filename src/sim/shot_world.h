#pragma once

// What bullets, blasts and loose debris meet: the exact triangles of every object of a map, each with the piece it belongs
// to and its material. Soldiers walk on the simpler StaticCollider; a bullet has to know whether it struck the tile, the
// concrete behind it or the glass next to it. Reading is safe from every thread; pieces are hidden between ticks only.

#include "../core/types.h"

#include <algorithm>
#include <cstdint>
#include <vector>

namespace turncoat::sim {

struct ShotHit {
    float t = 1.0f;                    // 0..1 along the segment
    Vec3 pos{};
    Vec3 normal = {0.0f, 1.0f, 0.0f};  // towards where the shot came from
    uint32_t placement = UINT32_MAX;   // UINT32_MAX = terrain
    uint32_t piece = kNoMeshPiece;
    uint16_t material = kNoMaterial;   // index into DestructionData::materials
    TcSurface surface = TcSurface::Concrete;
    bool glass = false;                // one can see through it

    static constexpr uint16_t kNoMaterial = 0xFFFFu;
};

class ShotWorld {
public:
    void Clear();
    void Build(const LoadedLevel& level);
    bool Empty() const { return instances_.empty(); }

    void SetHidden(uint32_t placement, uint64_t mask) { if (placement < hidden_.size()) hidden_[placement] = mask; }
    uint64_t Hidden(uint32_t placement) const { return placement < hidden_.size() ? hidden_[placement] : 0ull; }
    // Puts an object that LoadedLevel::sequences moves somewhere else; between ticks only
    void MovePlacement(uint32_t placement, const Mat4& world);

    // Closest thing between a and b. `ignore` is left out (what a bullet has just gone through).
    bool Raycast(const Vec3& a, const Vec3& b, ShotHit& hit, uint32_t ignore = UINT32_MAX, bool through_glass = false) const;

    // Calls fn(placement) for every object whose box reaches into the sphere
    template <typename Fn>
    void EachNear(const Vec3& center, float radius, Fn&& fn) const {
        if (top_.empty()) return;
        uint32_t stack[64];
        int sp = 0;
        stack[sp++] = 0u;
        while (sp > 0) {
            const Node& n = top_[stack[--sp]];
            if (BoxDistanceSq(n.lo, n.hi, center) > radius * radius) continue;
            if (n.count == 0u) {
                if (sp <= 62) { stack[sp++] = n.first; stack[sp++] = n.first + 1u; }
                continue;
            }
            for (uint32_t i = n.first; i < n.first + n.count; ++i) {
                const Instance& in = instances_[order_[i]];
                if (BoxDistanceSq(in.lo, in.hi, center) <= radius * radius) fn(in.placement);
            }
        }
    }

    bool Has(uint32_t placement) const { return placement < instance_of_.size() && instance_of_[placement] >= 0; }
    Vec3 ToObject(uint32_t placement, const Vec3& world) const;

    size_t TriangleCount() const;

private:
    struct Node { // two children at `first`, or `count` items from `first` on
        Vec3 lo;
        uint32_t first = 0u;
        Vec3 hi;
        uint32_t count = 0u;
    };
    struct Tri {
        Vec3 v0, e1, e2;
        uint16_t material = ShotHit::kNoMaterial;
        uint8_t piece = kNoMeshPiece;
        uint8_t surface = 0u; // TcSurface, top bit: glass
    };
    struct Shape {
        std::vector<Node> nodes;
        std::vector<Tri> tris;
    };
    struct Instance {
        float inv[4][3] = {}; // world -> object, row vectors
        uint32_t shape = 0u;
        uint32_t placement = 0u;
        Vec3 lo, hi;          // world
        void Stand(const Mat4& world, const Vec3& box_lo, const Vec3& box_hi); // the box is that of the object
    };

    std::vector<Shape> shapes_;
    std::vector<Instance> instances_;
    std::vector<int32_t> instance_of_; // by placement
    std::vector<uint32_t> order_;      // instances in the order of the tree's leaves
    std::vector<Node> top_;
    std::vector<uint64_t> hidden_;     // by placement: pieces that are gone

    static float BoxDistanceSq(const Vec3& lo, const Vec3& hi, const Vec3& p) {
        const float dx = std::max({lo.x - p.x, 0.0f, p.x - hi.x});
        const float dy = std::max({lo.y - p.y, 0.0f, p.y - hi.y});
        const float dz = std::max({lo.z - p.z, 0.0f, p.z - hi.z});
        return dx * dx + dy * dy + dz * dz;
    }

    template <typename Box>
    static void BuildTree(std::vector<Node>& nodes, std::vector<uint32_t>& order, const std::vector<Box>& boxes, uint32_t leaf_size);
};

} // namespace turncoat::sim

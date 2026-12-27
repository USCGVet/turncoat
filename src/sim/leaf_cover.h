#pragma once

// Leaves. A bullet goes through a hedge and so does a soldier, but nobody can see through it, the bots no more than the player.
// Kept as cells of one metre with the area of all the leaves in them.

#include "../core/types.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace turncoat::sim {

class LeafCover {
public:
    bool Empty() const { return cells_.empty(); }

    void Build(const LoadedLevel& level) {
        *this = LeafCover{};
        dots_.resize(level.meshes.size());
        for (size_t m = 0u; m < dots_.size(); ++m) spread(level.meshes[m], dots_[m]);
        const auto grows = [&](const StaticPlacement& p) {
            return p.mesh_id >= 0 && static_cast<size_t>(p.mesh_id) < dots_.size() && !dots_[static_cast<size_t>(p.mesh_id)].empty() && !p.start_hidden &&
                !p.collider_only && p.modes == kModeBitAll;
        };
        Vec3 lo{ 1e9f, 1e9f, 1e9f }, hi{ -1e9f, -1e9f, -1e9f };
        for (const StaticPlacement& p : level.static_placements) {
            if (!grows(p)) continue;
            const AABB& b = level.meshes[static_cast<size_t>(p.mesh_id)].bounds;
            for (uint32_t c = 0u; c < 8u; ++c) {
                const Vec3 q = p.transform.transform_point({ (c & 1u) ? b.max_pt.x : b.min_pt.x, (c & 2u) ? b.max_pt.y : b.min_pt.y, (c & 4u) ? b.max_pt.z : b.min_pt.z });
                lo = { std::min(lo.x, q.x), std::min(lo.y, q.y), std::min(lo.z, q.z) };
                hi = { std::max(hi.x, q.x), std::max(hi.y, q.y), std::max(hi.z, q.z) };
            }
        }
        if (lo.x > hi.x) return;
        at_ = { std::floor(lo.x), std::floor(lo.y), std::floor(lo.z) };
        nx_ = static_cast<int32_t>(hi.x - at_.x) + 1;
        ny_ = static_cast<int32_t>(hi.y - at_.y) + 1;
        nz_ = static_cast<int32_t>(hi.z - at_.z) + 1;
        const size_t all = static_cast<size_t>(nx_) * static_cast<size_t>(ny_) * static_cast<size_t>(nz_);
        if (all > 48u * 1024u * 1024u) return;
        cells_.assign(all, 0u);
        plants_.assign(level.static_placements.size(), Plant{});
        for (size_t i = 0u; i < plants_.size(); ++i) {
            const StaticPlacement& p = level.static_placements[i];
            if (!grows(p)) continue;
            plants_[i] = { p.mesh_id, p.transform };
            change({ p.mesh_id, p.transform, ~0ull, true });
        }
    }

    // Leaves come and go: a bush is torn apart, a tree falls over. `pieces` of the mesh, a bit each.
    void Tear(uint32_t placement, uint64_t pieces) {
        if (placement < plants_.size() && plants_[placement].mesh_id >= 0) note({ plants_[placement].mesh_id, plants_[placement].world, pieces, false });
    }
    void Lay(int32_t mesh_id, const Mat4& world, bool there) {
        if (!cells_.empty() && mesh_id >= 0 && static_cast<size_t>(mesh_id) < dots_.size()) note({ mesh_id, world, ~0ull, there });
    }
    // As the level grew
    void Reset() {
        for (Change c : changes_) { c.there = !c.there; change(c); }
        changes_.clear();
    }

    // Whether what is at b disappears behind leaves for somebody at a: less than a sixth of it can be seen
    bool Hides(const Vec3& a, const Vec3& b) const {
        if (cells_.empty()) return false;
        const Vec3 way = b - a;
        // The part of the way that lies in the box
        float t0 = 0.0f, t1 = 1.0f;
        const float o[3] = { a.x - at_.x, a.y - at_.y, a.z - at_.z }, d[3] = { way.x, way.y, way.z };
        const float n[3] = { static_cast<float>(nx_), static_cast<float>(ny_), static_cast<float>(nz_) };
        for (int k = 0; k < 3; ++k) {
            if (std::fabs(d[k]) < 1e-6f) {
                if (o[k] < 0.0f || o[k] >= n[k]) return false;
                continue;
            }
            const float x = -o[k] / d[k], y = (n[k] - o[k]) / d[k];
            t0 = std::max(t0, std::min(x, y));
            t1 = std::min(t1, std::max(x, y));
        }
        const float len = length(way) * (t1 - t0);
        if (len <= 0.0f) return false;
        const int steps = std::clamp(static_cast<int>(len * (1.0f / 0.7f)) + 1, 1, 400);
        const float ds = (t1 - t0) / static_cast<float>(steps);
        const uint32_t limit = static_cast<uint32_t>(kHidden * kUnits * static_cast<float>(steps) / std::max(0.1f, len));
        uint32_t sum = 0u;
        for (int k = 0; k < steps; ++k) {
            const int64_t c = Cell(a + way * (t0 + (static_cast<float>(k) + 0.5f) * ds));
            if (c >= 0) sum += cells_[static_cast<size_t>(c)];
            if (sum > limit) return true;
        }
        return false;
    }

private:
    static constexpr float kLeaf = 0.5f * 0.55f; // a square metre of leaf cards, seen from any side, and with the holes between the leaves
    static constexpr float kUnits = 256.0f;      // of 1 / m
    static constexpr float kHidden = 1.8f;

    int64_t Cell(const Vec3& p) const {
        const int32_t x = static_cast<int32_t>(std::floor(p.x - at_.x)), y = static_cast<int32_t>(std::floor(p.y - at_.y)), z = static_cast<int32_t>(std::floor(p.z - at_.z));
        if (x < 0 || y < 0 || z < 0 || x >= nx_ || y >= ny_ || z >= nz_) return -1;
        return (static_cast<int64_t>(z) * nx_ + x) * ny_ + y;
    }

    // The leaves of a mesh as dots, each with its share of their area
    struct Dot { Vec3 at; float area; uint32_t piece; };
    struct Plant { int32_t mesh_id = -1; Mat4 world = Mat4::identity(); };
    struct Change { int32_t mesh_id; Mat4 world; uint64_t pieces; bool there; };

    static void spread(const LoadedMesh& mesh, std::vector<Dot>& dots) {
        for (const SubMesh& s : mesh.submeshes) {
            if (!s.leaves) continue;
            for (uint32_t t = s.index_offset; t + 2u < s.index_offset + s.index_count && t + 2u < mesh.indices.size(); t += 3u) {
                const Vec3 a = mesh.vertices[mesh.indices[t]].pos;
                const Vec3 u = mesh.vertices[mesh.indices[t + 1u]].pos - a, v = mesh.vertices[mesh.indices[t + 2u]].pos - a;
                const float size = 0.5f * length(cross(u, v));
                const int n = std::clamp(static_cast<int>(std::ceil(std::sqrt(size) * 1.6f)), 1, 12); // n * n pieces
                const uint32_t piece = std::min(DecodePieceTag(mesh.vertices[mesh.indices[t]].tangent.w), kNoMeshPiece);
                for (int i = 0; i < n; ++i) {
                    for (int j = 0; j < 2 * (n - i) - 1; ++j) {
                        const float fu = (static_cast<float>(i) + ((j & 1) ? 2.0f : 1.0f) / 3.0f) / static_cast<float>(n);
                        const float fv = (static_cast<float>(j / 2) + ((j & 1) ? 2.0f : 1.0f) / 3.0f) / static_cast<float>(n);
                        dots.push_back({ a + u * fu + v * fv, size / static_cast<float>(n * n), piece });
                    }
                }
            }
        }
    }

    void change(const Change& c) {
        const float scale = length(c.world.up_axis());
        for (const Dot& d : dots_[static_cast<size_t>(c.mesh_id)]) {
            if (((c.pieces >> d.piece) & 1ull) == 0ull) continue;
            const int64_t cell = Cell(c.world.transform_point(d.at));
            if (cell < 0) continue;
            const uint32_t much = static_cast<uint32_t>(d.area * scale * scale * kLeaf * kUnits + 0.5f);
            uint16_t& now = cells_[static_cast<size_t>(cell)];
            now = static_cast<uint16_t>(c.there ? std::min(65535u, now + much) : now - std::min<uint32_t>(now, much));
        }
    }
    void note(const Change& c) {
        change(c);
        changes_.push_back(c);
    }

    Vec3 at_{};
    int32_t nx_ = 0, ny_ = 0, nz_ = 0;
    std::vector<uint16_t> cells_;
    std::vector<std::vector<Dot>> dots_; // by mesh
    std::vector<Plant> plants_;          // by placement
    std::vector<Change> changes_;        // since the level was built
};

} // namespace turncoat::sim

#pragma once

#include "../core/math.h"
#include "../core/types.h"
#include "static_collider.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

namespace turncoat::sim {

enum NavEdgeFlags : uint8_t {
    NAV_EDGE_WALK   = 0x01u,
    NAV_EDGE_STAIRS = 0x02u,
    NAV_EDGE_VAULT  = 0x04u,
    NAV_EDGE_BREACH = 0x08u
};

// Payload of a NAV_EDGE_VAULT that leads up onto something, with nothing on top to clear (else: height of the obstacle in mm, 400 and up)
inline constexpr uint32_t kLedgeRise = 50u;
inline constexpr uint32_t kOutOfWater = 51u; // the same for somebody who swims
inline constexpr uint8_t kNavSwims = 0x80u;  // node_flags: in a river too deep to stand in; the node lies where a swimmer's feet are

struct NavBarricadeDesc {
    uint32_t placement_idx = 0u;
    Vec3 center{};
    Vec3 aabb_min{};
    Vec3 aabb_max{};
};

// What the navigation of a TC map is built from, besides its collision shapes in the state of one game mode
struct TcNavSource {
    std::string map;
    uint64_t content = 0u;       // hash of everything that stands in the level
    uint32_t placements = 0u;
    bool server = false;         // loaded without what is only drawn
    TcPlace lies;
    std::vector<PlayArea> areas;
    std::vector<Vec3> places;    // flags and bases
    struct Loose {               // a door, a pane of glass: what bullets take away
        uint32_t placement = 0u;
        uint8_t modes = kModeBitAll;
        uint64_t whole = 0u, broken = 0u; // its hidden pieces, before and after
        uint64_t glass = 0u;     // panes the ways lead through: whoever jumps through a window breaks them (LoadedLevel::shop_doors)
        AABB box;                // around the pieces that go
    };
    std::vector<Loose> loose;
    struct Door {                // one that opens by itself for whoever comes: the way leads through it
        uint32_t placement = 0u;
        uint8_t modes = kModeBitAll;
        Mat4 open = Mat4::identity(); // LevelMove::At while it is open
    };
    std::vector<Door> doors;
    uint8_t swims = 0u;          // modes with somewhere to go down in a river: their ways lead through the water as well
    TcNavSource() = default;
    TcNavSource(const LoadedLevel& level);
};

// Runtime navigation graph & spatial lookup built from LoadedLevel::navmesh
// (with automatic dry-land procedural grid fallback if a map has no QTR navmesh).
struct RuntimeNavGraph {
    static constexpr uint32_t kInvalidNode = 0xFFFFFFFFu;

    std::vector<float> node_x;
    std::vector<float> node_y;
    std::vector<float> node_z;
    std::vector<uint8_t> node_flags;
    std::vector<float> node_clearance_m;

    std::vector<uint32_t> adj_offsets;
    std::vector<uint32_t> adj_neighbors;
    std::vector<float> adj_costs;
    std::vector<uint8_t> adj_flags;
    std::vector<uint32_t> adj_payload;
    std::vector<uint8_t> placement_cleared;

    // 1: a small room, a corridor or a stairwell, where one is seen only from a few metres away. TC maps; not kept on disk
    std::vector<uint8_t> node_shut_in;

    std::vector<uint32_t> component_id;
    uint32_t main_component_id = 0;
    uint32_t main_component_size = 0;

    // Dynamic per-node danger heat (updated on casualties, read lock-free by A*)
    std::vector<float> node_danger;

    // Wave B.3 R5: Hierarchical macro graph (~2.5-3.5m regions, <= 4,000 nodes) for <0.25ms flow-field refresh
    bool is_subway_multilayer = false;
    std::shared_ptr<RuntimeNavGraph> macro_graph;
    std::vector<uint32_t> fine_to_macro;
    std::vector<uint32_t> macro_to_fine;

    float min_x = -512.0f, max_x = 512.0f;
    float min_z = -512.0f, max_z = 512.0f;

    // 2D uniform bucket grid for O(1) nearest-node queries
    int grid_dim = 64;
    float cell_w = 16.0f;
    float cell_d = 16.0f;
    std::vector<uint32_t> grid_offset;
    std::vector<uint32_t> grid_nodes;

    uint32_t num_nodes() const { return static_cast<uint32_t>(node_x.size()); }
    bool valid() const { return !node_x.empty() && !adj_neighbors.empty(); }

    bool has_macro_graph() const { return macro_graph && macro_graph->valid(); }
    const RuntimeNavGraph& flow_graph() const { return has_macro_graph() ? *macro_graph : *this; }

    uint32_t to_macro_node(uint32_t fine_node) const {
        return (fine_node < fine_to_macro.size()) ? fine_to_macro[fine_node] : kInvalidNode;
    }

    uint32_t to_fine_node(uint32_t macro_node) const {
        return (macro_node < macro_to_fine.size()) ? macro_to_fine[macro_node] : kInvalidNode;
    }

    bool is_placement_cleared(uint32_t placement_idx) const {
        return placement_idx < placement_cleared.size() && placement_cleared[placement_idx] != 0u;
    }

    void mark_placement_cleared(uint32_t placement_idx) {
        if (placement_idx >= placement_cleared.size()) {
            placement_cleared.resize(static_cast<size_t>(placement_idx) + 1u, 0u);
        }
        placement_cleared[placement_idx] = 1u;
        if (macro_graph) {
            macro_graph->mark_placement_cleared(placement_idx);
        }
    }

    void reset_cleared_placements() {
        std::fill(placement_cleared.begin(), placement_cleared.end(), uint8_t{ 0u });
        if (macro_graph) {
            macro_graph->reset_cleared_placements();
        }
    }

    // For the collider's game mode; kept on disk for the next start
    bool BuildSubwayMultiLayer(
        const TcNavSource& source,
        const TerrainData& terrain,
        const StaticCollider& collider,
        const std::vector<NavBarricadeDesc>& barricades,
        const char* nav_cache_override = nullptr);

    void FindSmallRooms(const StaticCollider& walls);

    // How much (m) of a route, given by a node every kSampleStep metres, leads through such places
    float ThroughSmallRooms(const std::vector<uint32_t>& route, float step) const {
        uint32_t some = 0u;
        for (const uint32_t u : route) some += u < node_shut_in.size() ? node_shut_in[u] : 0u;
        return static_cast<float>(some) * step;
    }

    void build_from_level(const NavMeshData& nav, const TerrainData& terrain, const StaticCollider* collider = nullptr) {
        node_x.clear();
        node_y.clear();
        node_z.clear();
        node_flags.clear();
        node_clearance_m.clear();
        adj_offsets.clear();
        adj_neighbors.clear();
        adj_costs.clear();
        adj_flags.clear();
        adj_payload.clear();
        placement_cleared.clear();
        is_subway_multilayer = false;
        macro_graph.reset();
        fine_to_macro.clear();
        macro_to_fine.clear();

        const bool has_walk = (collider != nullptr) && !collider->WalkableEmpty();
        if (nav.valid() && !nav.adj_neighbors.empty()) {
            const uint32_t n = nav.num_polys;
            node_x.resize(n);
            node_y.resize(n);
            node_z.resize(n);
            node_flags.assign(n, 0u);
            for (uint32_t i = 0; i < n; ++i) {
                node_x[i] = nav.centroids[i].x;
                node_y[i] = nav.centroids[i].y;
                node_z[i] = nav.centroids[i].z;
                uint8_t flg = (i < nav.poly_flags.size()) ? nav.poly_flags[i] : 0u;
                // M5b: If an external bridge/pier static deck sits above terrain/water at this node, elevate it
                if (has_walk && terrain.valid() && ((flg & 1u) != 0u || terrain.sample_height(node_x[i], node_z[i]) < terrain.water_height - 0.35f)) {
                    float deck_y = node_y[i];
                    if (collider->SampleHighestDeck(node_x[i], node_z[i], deck_y) &&
                        deck_y >= terrain.water_height - 0.35f &&
                        deck_y > terrain.sample_height(node_x[i], node_z[i]) + 0.85f) {
                        node_y[i] = deck_y;
                        flg = static_cast<uint8_t>((flg & ~1u) | 2u);
                    }
                }
                // Sprint 54: Mark QTR polygons over deep water ONLY when the polygon itself is submerged
                // (never flag elevated dry bridges/piers over water as water polygons!)
                if (terrain.valid() &&
                    terrain.sample_height(node_x[i], node_z[i]) < terrain.water_height - 0.65f &&
                    node_y[i] < terrain.water_height + 0.35f) {
                    flg |= 1u;
                }
                node_flags[i] = flg;
            }
            adj_offsets = nav.adj_offsets;
            adj_neighbors = nav.adj_neighbors;
            adj_costs = nav.adj_costs;
            if (adj_costs.size() != adj_neighbors.size()) {
                adj_costs.resize(adj_neighbors.size());
                for (uint32_t u = 0; u < n; ++u) {
                    const uint32_t e0 = adj_offsets[u];
                    const uint32_t e1 = adj_offsets[u + 1];
                    for (uint32_t e = e0; e < e1; ++e) {
                        const uint32_t v = adj_neighbors[e];
                        if (v < n) {
                            const float dx = node_x[v] - node_x[u];
                            const float dy = node_y[v] - node_y[u];
                            const float dz = node_z[v] - node_z[u];
                            adj_costs[e] = std::sqrt(dx * dx + dy * dy + dz * dz);
                        } else {
                            adj_costs[e] = 1e6f;
                        }
                    }
                }
            }
        } else {
            build_procedural_fallback(terrain, collider);
        }

        build_spatial_index_and_components();
    }

    uint32_t find_nearest_node(float wx, float wz, bool prefer_main_component = true) const {
        const uint32_t n = num_nodes();
        if (n == 0) return kInvalidNode;

        const int cx0 = clamp_val(static_cast<int>((wx - min_x) / cell_w), 0, grid_dim - 1);
        const int cz0 = clamp_val(static_cast<int>((wz - min_z) / cell_d), 0, grid_dim - 1);

        uint32_t best = kInvalidNode;
        float best_d2 = 1e30f;

        const int max_rad = std::max(12, grid_dim / 6);
        for (int rad = 0; rad <= max_rad; ++rad) {
            const int x_lo = std::max(0, cx0 - rad);
            const int x_hi = std::min(grid_dim - 1, cx0 + rad);
            const int z_lo = std::max(0, cz0 - rad);
            const int z_hi = std::min(grid_dim - 1, cz0 + rad);

            for (int cz = z_lo; cz <= z_hi; ++cz) {
                for (int cx = x_lo; cx <= x_hi; ++cx) {
                    if (rad > 0 && cx > x_lo && cx < x_hi && cz > z_lo && cz < z_hi) continue;
                    const uint32_t cell = static_cast<uint32_t>(cz * grid_dim + cx);
                    const uint32_t b = grid_offset[cell];
                    const uint32_t e = grid_offset[cell + 1];
                    for (uint32_t idx = b; idx < e; ++idx) {
                        const uint32_t nid = grid_nodes[idx];
                        if (prefer_main_component && (component_id[nid] != main_component_id || (node_flags[nid] & 1u))) continue;
                        const float dx = node_x[nid] - wx;
                        const float dz = node_z[nid] - wz;
                        const float d2 = dx * dx + dz * dz;
                        if (d2 < best_d2) {
                            best_d2 = d2;
                            best = nid;
                        }
                    }
                }
            }
            if (best != kInvalidNode && rad >= 1) break;
        }

        if (best != kInvalidNode) return best;

        for (uint32_t i = 0; i < n; ++i) {
            if (prefer_main_component && (component_id[i] != main_component_id || (node_flags[i] & 1u))) continue;
            const float dx = node_x[i] - wx;
            const float dz = node_z[i] - wz;
            const float d2 = dx * dx + dz * dz;
            if (d2 < best_d2) {
                best_d2 = d2;
                best = i;
            }
        }
        if (best == kInvalidNode && prefer_main_component) {
            return find_nearest_node(wx, wz, false);
        }
        return best;
    }

    uint32_t find_nearest_node_3d(
        float wx, float wy, float wz,
        bool prefer_main_component = true,
        float y_weight = 4.0f) const
    {
        const uint32_t n = num_nodes();
        if (n == 0) return kInvalidNode;

        const int cx0 = clamp_val(static_cast<int>((wx - min_x) / cell_w), 0, grid_dim - 1);
        const int cz0 = clamp_val(static_cast<int>((wz - min_z) / cell_d), 0, grid_dim - 1);
        const float min_cell_span = std::min(cell_w, cell_d);

        uint32_t best = kInvalidNode;
        float best_d2 = 1e30f;

        const int max_rad = std::max(12, grid_dim / 6);
        for (int rad = 0; rad <= max_rad; ++rad) {
            const int x_lo = std::max(0, cx0 - rad);
            const int x_hi = std::min(grid_dim - 1, cx0 + rad);
            const int z_lo = std::max(0, cz0 - rad);
            const int z_hi = std::min(grid_dim - 1, cz0 + rad);

            for (int cz = z_lo; cz <= z_hi; ++cz) {
                for (int cx = x_lo; cx <= x_hi; ++cx) {
                    if (rad > 0 && cx > x_lo && cx < x_hi && cz > z_lo && cz < z_hi) continue;
                    const uint32_t cell = static_cast<uint32_t>(cz * grid_dim + cx);
                    const uint32_t b = grid_offset[cell];
                    const uint32_t e = grid_offset[cell + 1];
                    for (uint32_t idx = b; idx < e; ++idx) {
                        const uint32_t nid = grid_nodes[idx];
                        if (prefer_main_component && (component_id[nid] != main_component_id || (node_flags[nid] & 1u))) continue;
                        const float dx = node_x[nid] - wx;
                        const float dy = node_y[nid] - wy;
                        const float dz = node_z[nid] - wz;
                        const float d2 = dx * dx + y_weight * dy * dy + dz * dz;
                        if (d2 < best_d2) {
                            best_d2 = d2;
                            best = nid;
                        }
                    }
                }
            }
            if (best != kInvalidNode && rad >= 1) {
                const float min_ring_dist = static_cast<float>(rad) * min_cell_span;
                if (min_ring_dist * min_ring_dist >= best_d2) {
                    break;
                }
            }
        }

        if (best != kInvalidNode) return best;

        for (uint32_t i = 0; i < n; ++i) {
            if (prefer_main_component && (component_id[i] != main_component_id || (node_flags[i] & 1u))) continue;
            const float dx = node_x[i] - wx;
            const float dy = node_y[i] - wy;
            const float dz = node_z[i] - wz;
            const float d2 = dx * dx + y_weight * dy * dy + dz * dz;
            if (d2 < best_d2) {
                best_d2 = d2;
                best = i;
            }
        }
        if (best == kInvalidNode && prefer_main_component) {
            return find_nearest_node_3d(wx, wy, wz, false, y_weight);
        }
        return best;
    }

    // O(degree) local graph tracker: avoids 2D grid scan when bot moves < ~1.5m/tick on 0.45m Metro lattice
    uint32_t track_nearest_node_3d(
        uint32_t hint, float wx, float wy, float wz,
        float max_hint_dist = 1.6f,
        float y_weight = 4.0f) const
    {
        const uint32_t n = num_nodes();
        if (n == 0u) return kInvalidNode;
        if (hint < n) {
            float best_d2 = (node_x[hint] - wx) * (node_x[hint] - wx) +
                            y_weight * (node_y[hint] - wy) * (node_y[hint] - wy) +
                            (node_z[hint] - wz) * (node_z[hint] - wz);
            if (best_d2 <= max_hint_dist * max_hint_dist) {
                uint32_t best = hint;
                for (int step = 0; step < 2; ++step) {
                    const uint32_t cur = best;
                    const uint32_t e0 = adj_offsets[cur];
                    const uint32_t e1 = adj_offsets[cur + 1u];
                    for (uint32_t e = e0; e < e1; ++e) {
                        const uint32_t v = adj_neighbors[e];
                        if (v >= n) continue;
                        const float dx = node_x[v] - wx;
                        const float dy = node_y[v] - wy;
                        const float dz = node_z[v] - wz;
                        const float d2 = dx * dx + y_weight * dy * dy + dz * dz;
                        if (d2 < best_d2) {
                            best_d2 = d2;
                            best = v;
                        }
                    }
                    if (best == cur) break;
                }
                if (best_d2 <= 1.25f * 1.25f) {
                    return best;
                }
            }
        }
        return find_nearest_node_3d(wx, wy, wz, true, y_weight);
    }

private:
    void build_procedural_fallback(const TerrainData& terrain, const StaticCollider* collider = nullptr) {
        const float half_x = terrain.world_size_x * 0.48f;
        const float half_z = terrain.world_size_z * 0.48f;
        const int dim = 96;
        const float step_x = (2.0f * half_x) / static_cast<float>(dim - 1);
        const float step_z = (2.0f * half_z) / static_cast<float>(dim - 1);
        const float water_cutoff = terrain.water_height - 0.35f;
        const bool has_walk = (collider != nullptr) && !collider->WalkableEmpty();

        std::vector<uint32_t> grid_to_node(static_cast<size_t>(dim) * dim, kInvalidNode);
        for (int gz = 0; gz < dim; ++gz) {
            for (int gx = 0; gx < dim; ++gx) {
                const float cx = -half_x + static_cast<float>(gx) * step_x;
                const float cz = -half_z + static_cast<float>(gz) * step_z;
                float best_wx = cx;
                float best_wz = cz;
                float best_wy = terrain.valid() ? terrain.sample_height(cx, cz) : 0.0f;
                uint8_t flg = 0u;
                bool has_bridge = false;

                if (has_walk && terrain.valid()) {
                    float best_d2 = 1e9f;
                    for (int sy = -2; sy <= 2; ++sy) {
                        for (int sx = -2; sx <= 2; ++sx) {
                            const float px = cx + static_cast<float>(sx) * (step_x * 0.22f);
                            const float pz = cz + static_cast<float>(sy) * (step_z * 0.22f);
                            float deck_y = 0.0f;
                            if (!collider->SampleHighestDeck(px, pz, deck_y)) continue;
                            const float ter_p = terrain.sample_height(px, pz);
                            if (deck_y > ter_p + 0.85f && deck_y >= water_cutoff) {
                                const float d2 = (px - cx) * (px - cx) + (pz - cz) * (pz - cz);
                                if (!has_bridge || d2 < best_d2 - 1.0f || (std::abs(d2 - best_d2) <= 1.0f && deck_y > best_wy)) {
                                    best_d2 = d2;
                                    best_wy = deck_y;
                                    best_wx = px;
                                    best_wz = pz;
                                    has_bridge = true;
                                }
                            }
                        }
                    }
                    if (has_bridge) flg = 2u;
                }

                if (!has_bridge && terrain.valid() && best_wy < water_cutoff) continue;
                const uint32_t nid = static_cast<uint32_t>(node_x.size());
                grid_to_node[static_cast<size_t>(gz) * dim + gx] = nid;
                node_x.push_back(best_wx);
                node_y.push_back(best_wy);
                node_z.push_back(best_wz);
                node_flags.push_back(flg);
            }
        }

        // If entire map was below water_cutoff, fall back to full grid
        if (node_x.size() < 16) {
            node_x.clear(); node_y.clear(); node_z.clear(); node_flags.clear();
            grid_to_node.assign(static_cast<size_t>(dim) * dim, kInvalidNode);
            for (int gz = 0; gz < dim; ++gz) {
                for (int gx = 0; gx < dim; ++gx) {
                    const float wx = -half_x + static_cast<float>(gx) * step_x;
                    const float wz = -half_z + static_cast<float>(gz) * step_z;
                    const float wy = terrain.valid() ? std::max(terrain.sample_height(wx, wz), terrain.water_height) : 0.0f;
                    const uint32_t nid = static_cast<uint32_t>(node_x.size());
                    grid_to_node[static_cast<size_t>(gz) * dim + gx] = nid;
                    node_x.push_back(wx);
                    node_y.push_back(wy);
                    node_z.push_back(wz);
                    node_flags.push_back(0u);
                }
            }
        }

        const uint32_t n = num_nodes();
        adj_offsets.resize(static_cast<size_t>(n) + 1u, 0u);
        adj_neighbors.reserve(static_cast<size_t>(n) * 8u);
        adj_costs.reserve(static_cast<size_t>(n) * 8u);

        static constexpr int kDx[8] = { -1, 1, 0, 0, -1, 1, -1, 1 };
        static constexpr int kDz[8] = { 0, 0, -1, 1, -1, -1, 1, 1 };

        for (int gz = 0; gz < dim; ++gz) {
            for (int gx = 0; gx < dim; ++gx) {
                const uint32_t u = grid_to_node[static_cast<size_t>(gz) * dim + gx];
                if (u == kInvalidNode) continue;
                adj_offsets[u] = static_cast<uint32_t>(adj_neighbors.size());
                for (int d = 0; d < 8; ++d) {
                    const int nx = gx + kDx[d];
                    const int nz = gz + kDz[d];
                    if (nx < 0 || nx >= dim || nz < 0 || nz >= dim) continue;
                    const uint32_t v = grid_to_node[static_cast<size_t>(nz) * dim + nx];
                    if (v == kInvalidNode) continue;
                    const float dx = node_x[v] - node_x[u];
                    const float dy = node_y[v] - node_y[u];
                    const float dz = node_z[v] - node_z[u];
                    if (std::abs(dy) > 3.5f) continue;
                    if (has_walk && terrain.valid() && (node_flags[u] == 2u || node_flags[v] == 2u)) {
                        const float mx = 0.5f * (node_x[u] + node_x[v]);
                        const float mz = 0.5f * (node_z[u] + node_z[v]);
                        const float my = 0.5f * (node_y[u] + node_y[v]);
                        const float msup = collider->SampleSupportHeight(terrain, mx, mz, my, 3.5f);
                        if (msup < terrain.water_height - 0.45f) continue;
                    }
                    const float cost = std::sqrt(dx * dx + dz * dz) + std::abs(dy) * 1.5f;
                    adj_neighbors.push_back(v);
                    adj_costs.push_back(cost);
                }
            }
        }
        adj_offsets[n] = static_cast<uint32_t>(adj_neighbors.size());
    }

public:
    void build_spatial_index_and_components() {
        const uint32_t n = num_nodes();
        if (n == 0) return;

        node_danger.assign(n, 0.0f);

        min_x = node_x[0]; max_x = node_x[0];
        min_z = node_z[0]; max_z = node_z[0];
        for (uint32_t i = 1; i < n; ++i) {
            if (node_x[i] < min_x) min_x = node_x[i];
            if (node_x[i] > max_x) max_x = node_x[i];
            if (node_z[i] < min_z) min_z = node_z[i];
            if (node_z[i] > max_z) max_z = node_z[i];
        }

        // Connected components via BFS
        component_id.assign(n, kInvalidNode);
        std::vector<uint32_t> queue;
        queue.reserve(n);
        uint32_t next_comp = 0;
        main_component_id = 0;
        main_component_size = 0;

        for (uint32_t i = 0; i < n; ++i) {
            if (component_id[i] != kInvalidNode) continue;
            queue.clear();
            queue.push_back(i);
            component_id[i] = next_comp;
            size_t head = 0;
            while (head < queue.size()) {
                const uint32_t u = queue[head++];
                const uint32_t e0 = adj_offsets[u];
                const uint32_t e1 = adj_offsets[u + 1];
                for (uint32_t e = e0; e < e1; ++e) {
                    const uint32_t v = adj_neighbors[e];
                    if (v < n && component_id[v] == kInvalidNode) {
                        component_id[v] = next_comp;
                        queue.push_back(v);
                    }
                }
            }
            if (queue.size() > main_component_size) {
                main_component_size = static_cast<uint32_t>(queue.size());
                main_component_id = next_comp;
            }
            ++next_comp;
        }

        // 2D uniform bucket grid
        grid_dim = (n > 200000u) ? 256 : ((n > 40000u) ? 128 : 64);
        const float span_x = std::max(1.0f, (max_x - min_x) + 1.0f);
        const float span_z = std::max(1.0f, (max_z - min_z) + 1.0f);
        cell_w = span_x / static_cast<float>(grid_dim);
        cell_d = span_z / static_cast<float>(grid_dim);

        const uint32_t num_cells = static_cast<uint32_t>(grid_dim * grid_dim);
        std::vector<uint32_t> counts(num_cells, 0u);
        auto cell_of = [&](float x, float z) -> uint32_t {
            const int cx = clamp_val(static_cast<int>((x - min_x) / cell_w), 0, grid_dim - 1);
            const int cz = clamp_val(static_cast<int>((z - min_z) / cell_d), 0, grid_dim - 1);
            return static_cast<uint32_t>(cz * grid_dim + cx);
        };

        for (uint32_t i = 0; i < n; ++i) {
            counts[cell_of(node_x[i], node_z[i])]++;
        }

        grid_offset.resize(static_cast<size_t>(num_cells) + 1u);
        uint32_t sum = 0;
        for (uint32_t c = 0; c < num_cells; ++c) {
            grid_offset[c] = sum;
            sum += counts[c];
            counts[c] = grid_offset[c];
        }
        grid_offset[num_cells] = sum;

        grid_nodes.resize(n);
        for (uint32_t i = 0; i < n; ++i) {
            const uint32_t c = cell_of(node_x[i], node_z[i]);
            grid_nodes[counts[c]++] = i;
        }
    }
};

// Reusable per-worker A* scratchpad (zero heap allocations per path query)
struct NavAStarWorkspace {
    struct HeapItem {
        float f;
        uint32_t node;
    };

    std::vector<float> g_score;
    std::vector<float> wet_dist;
    std::vector<uint32_t> parent;
    std::vector<uint32_t> parent_edge;
    std::vector<uint32_t> visited_gen;
    std::vector<uint32_t> closed_gen;
    std::vector<HeapItem> open_heap;
    std::vector<uint32_t> raw_path;
    std::vector<uint32_t> pulled_path;
    std::vector<uint8_t> pulled_flags;
    std::vector<uint32_t> pulled_payload;
    uint32_t generation = 1;

    void init(uint32_t num_nodes) {
        g_score.assign(num_nodes, 0.0f);
        wet_dist.assign(num_nodes, 0.0f);
        parent.assign(num_nodes, RuntimeNavGraph::kInvalidNode);
        parent_edge.assign(num_nodes, RuntimeNavGraph::kInvalidNode);
        visited_gen.assign(num_nodes, 0u);
        closed_gen.assign(num_nodes, 0u);
        open_heap.clear();
        open_heap.reserve(1024);
        raw_path.clear();
        raw_path.reserve(512);
        pulled_path.clear();
        pulled_path.reserve(256);
        pulled_flags.clear();
        pulled_flags.reserve(256);
        pulled_payload.clear();
        pulled_payload.reserve(256);
        generation = 1;
    }
};

struct NavPathResult {
    static constexpr uint32_t kMaxWaypoints = 64u;
    bool found = false;
    uint32_t waypoint_count = 0;
    Vec3 waypoints[kMaxWaypoints]{};
    uint8_t edge_flags[kMaxWaypoints]{};
    uint32_t edge_payload[kMaxWaypoints]{};
};

inline bool find_nav_path(const RuntimeNavGraph& graph,
                          NavAStarWorkspace& ws,
                          uint32_t start_node,
                          uint32_t goal_node,
                          NavPathResult& out,
                          uint32_t max_expansions = 8192u,
                          float heuristic_weight = 1.30f,
                          float danger_weight = 0.6f,
                          const std::vector<uint8_t>* cleared_barricades = nullptr,
                          const StaticCollider* los_collider = nullptr,
                          bool only_whole = false) { // true: a way that ends before the goal is of no use, so none is made of what was found
    out.found = false;
    out.waypoint_count = 0;

    const uint32_t n = graph.num_nodes();
    if (n == 0 || start_node >= n || goal_node >= n) return false;

    if (start_node == goal_node) {
        out.found = true;
        out.waypoint_count = 1;
        out.waypoints[0] = { graph.node_x[goal_node], graph.node_y[goal_node], graph.node_z[goal_node] };
        out.edge_flags[0] = NAV_EDGE_WALK;
        out.edge_payload[0] = 0u;
        return true;
    }

    if (ws.visited_gen.size() < n) {
        ws.init(n);
    }
    if (ws.parent_edge.size() < n) {
        ws.parent_edge.assign(n, RuntimeNavGraph::kInvalidNode);
    }

    ++ws.generation;
    if (ws.generation == 0u) {
        std::fill(ws.visited_gen.begin(), ws.visited_gen.end(), 0u);
        std::fill(ws.closed_gen.begin(), ws.closed_gen.end(), 0u);
        ws.generation = 1u;
    }
    const uint32_t gen = ws.generation;
    ws.open_heap.clear();

    const float gx = graph.node_x[goal_node];
    const float gz = graph.node_z[goal_node];

    auto heuristic = [&](uint32_t u) -> float {
        const float dx = graph.node_x[u] - gx;
        const float dz = graph.node_z[u] - gz;
        return std::sqrt(dx * dx + dz * dz) * heuristic_weight;
    };

    auto heap_push = [&](float f, uint32_t node) {
        ws.open_heap.push_back({ f, node });
        size_t i = ws.open_heap.size() - 1;
        while (i > 0) {
            const size_t p = (i - 1) >> 1;
            if (ws.open_heap[p].f <= ws.open_heap[i].f) break;
            std::swap(ws.open_heap[p], ws.open_heap[i]);
            i = p;
        }
    };

    auto heap_pop = [&]() -> NavAStarWorkspace::HeapItem {
        const auto top = ws.open_heap[0];
        ws.open_heap[0] = ws.open_heap.back();
        ws.open_heap.pop_back();
        const size_t sz = ws.open_heap.size();
        size_t i = 0;
        for (;;) {
            const size_t l = (i << 1) + 1;
            const size_t r = l + 1;
            size_t smallest = i;
            if (l < sz && ws.open_heap[l].f < ws.open_heap[smallest].f) smallest = l;
            if (r < sz && ws.open_heap[r].f < ws.open_heap[smallest].f) smallest = r;
            if (smallest == i) break;
            std::swap(ws.open_heap[i], ws.open_heap[smallest]);
            i = smallest;
        }
        return top;
    };

    ws.visited_gen[start_node] = gen;
    ws.g_score[start_node] = 0.0f;
    if (ws.wet_dist.size() != n) ws.wet_dist.assign(n, 0.0f);
    ws.wet_dist[start_node] = 0.0f;
    ws.parent[start_node] = RuntimeNavGraph::kInvalidNode;
    ws.parent_edge[start_node] = RuntimeNavGraph::kInvalidNode;
    const float start_h = heuristic(start_node);
    heap_push(start_h, start_node);

    uint32_t best_node = start_node;
    float best_h = start_h;
    bool reached = false;
    uint32_t expanded = 0;

    const float* danger = (danger_weight > 0.0f && graph.node_danger.size() == n)
                              ? graph.node_danger.data()
                              : nullptr;

    while (!ws.open_heap.empty() && expanded < max_expansions) {
        const auto cur = heap_pop();
        const uint32_t u = cur.node;
        if (ws.closed_gen[u] == gen) continue;
        ws.closed_gen[u] = gen;
        ++expanded;

        if (u == goal_node) {
            best_node = u;
            reached = true;
            break;
        }

        const float uh = heuristic(u);
        if (uh < best_h) {
            best_h = uh;
            best_node = u;
        }

        const float gu = ws.g_score[u];
        const uint32_t e0 = graph.adj_offsets[u];
        const uint32_t e1 = graph.adj_offsets[u + 1];
        for (uint32_t e = e0; e < e1; ++e) {
            const uint32_t v = graph.adj_neighbors[e];
            if (v >= n || ws.closed_gen[v] == gen) continue;

            const float raw_len = graph.adj_costs[e];
            float cost = raw_len;
            const uint8_t ef = (e < graph.adj_flags.size()) ? graph.adj_flags[e] : uint8_t{ NAV_EDGE_WALK };
            const uint32_t epay = (e < graph.adj_payload.size()) ? graph.adj_payload[e] : 0u;
            if ((ef & NAV_EDGE_VAULT) != 0u) {
                cost += 1.25f;
            }
            if ((ef & NAV_EDGE_BREACH) != 0u) {
                const bool cleared = graph.is_placement_cleared(epay) ||
                    (cleared_barricades != nullptr && epay < cleared_barricades->size() && (*cleared_barricades)[epay] != 0u);
                if (!cleared) {
                    cost = cost * 2.5f + 16.0f;
                }
            }
            const bool u_wet = (u < graph.node_flags.size() && (graph.node_flags[u] & 1u) != 0u);
            const bool v_wet = (v < graph.node_flags.size() && (graph.node_flags[v] & 1u) != 0u);
            if (ws.wet_dist.size() != n) ws.wet_dist.assign(n, 0.0f);
            const float u_wet_m = (u == start_node && ws.visited_gen[u] == gen && ws.parent[u] == RuntimeNavGraph::kInvalidNode)
                ? 0.0f
                : ws.wet_dist[u];
            const float next_wet = v_wet ? ((u_wet ? u_wet_m : 0.0f) + raw_len) : 0.0f;
            if (u_wet || v_wet) {
                const float streak_m = v_wet ? next_wet : (u_wet_m + raw_len);
                if (streak_m <= 80.0f) {
                    cost = cost * 8.0f + (!u_wet ? 80.0f : 0.0f);
                } else {
                    cost = cost * 45.0f + (u_wet_m <= 80.0f ? 1200.0f : 0.0f);
                }
            }
            if (danger) {
                cost += danger[v] * danger_weight;
            }
            const float ng = gu + cost;
            if (ws.visited_gen[v] != gen || ng < ws.g_score[v]) {
                ws.visited_gen[v] = gen;
                ws.g_score[v] = ng;
                ws.wet_dist[v] = next_wet;
                ws.parent[v] = u;
                ws.parent_edge[v] = e;
                heap_push(ng + heuristic(v), v);
            }
        }
    }

    if (!reached && (best_node == start_node || only_whole)) return false;

    ws.raw_path.clear();
    uint32_t cur = best_node;
    uint32_t guard = 0;
    while (cur != RuntimeNavGraph::kInvalidNode && guard < 16384u) {
        ws.raw_path.push_back(cur);
        if (cur == start_node) break;
        cur = ws.parent[cur];
        ++guard;
    }
    std::reverse(ws.raw_path.begin(), ws.raw_path.end());

    const uint32_t raw_n = static_cast<uint32_t>(ws.raw_path.size());
    if (raw_n == 0u) return false;

    const bool has_edge_meta = (graph.adj_flags.size() == graph.adj_neighbors.size());
    auto incoming_flag = [&](uint32_t idx) -> uint8_t {
        if (idx == 0u || !has_edge_meta) return NAV_EDGE_WALK;
        const uint32_t e = ws.parent_edge[ws.raw_path[idx]];
        return (e < graph.adj_flags.size()) ? graph.adj_flags[e] : uint8_t{ NAV_EDGE_WALK };
    };
    auto incoming_payload = [&](uint32_t idx) -> uint32_t {
        if (idx == 0u || graph.adj_payload.size() != graph.adj_neighbors.size()) return 0u;
        const uint32_t e = ws.parent_edge[ws.raw_path[idx]];
        return (e < graph.adj_payload.size()) ? graph.adj_payload[e] : 0u;
    };

    // Fast collinearity + optional LOS string-pulling that strictly preserves intermediate NAV_EDGE_VAULT & NAV_EDGE_BREACH nodes
    ws.pulled_path.clear();
    ws.pulled_flags.clear();
    ws.pulled_payload.clear();

    auto is_special_idx = [&](uint32_t idx) -> bool {
        if (idx == 0u || idx + 1u >= raw_n) return true;
        const uint8_t f_in = incoming_flag(idx);
        const uint8_t f_out = incoming_flag(idx + 1u);
        return ((f_in | f_out) & (NAV_EDGE_VAULT | NAV_EDGE_BREACH)) != 0u;
    };

    const bool use_los = (los_collider != nullptr && !los_collider->Empty() && raw_n >= 3u);
    uint32_t anchor_i = 0u;
    ws.pulled_path.push_back(ws.raw_path[0]);
    ws.pulled_flags.push_back(NAV_EDGE_WALK);
    ws.pulled_payload.push_back(0u);

    while (anchor_i + 1u < raw_n) {
        uint32_t next_i = anchor_i + 1u;
        // Never string-pull across an outgoing NAV_EDGE_VAULT or NAV_EDGE_BREACH edge
        const uint8_t out_f = incoming_flag(next_i);
        if ((out_f & (NAV_EDGE_VAULT | NAV_EDGE_BREACH)) == 0u) {
            const uint32_t u = ws.raw_path[anchor_i];
            const Vec3 pa{ graph.node_x[u], graph.node_y[u], graph.node_z[u] };

            // 1. Optional 3D LOS greedy shortcut up to next special node (keeps gentle slope <= 0.35m and clears low obstacles)
            if (use_los) {
                uint32_t max_k = anchor_i + 1u;
                while (max_k + 1u < raw_n && !is_special_idx(max_k)) {
                    ++max_k;
                }
                const uint32_t scan_limit = std::min(max_k, anchor_i + 24u);
                for (uint32_t k = scan_limit; k > anchor_i + 1u; --k) {
                    const uint32_t vk = ws.raw_path[k];
                    const Vec3 pk{ graph.node_x[vk], graph.node_y[vk], graph.node_z[vk] };
                    const float dy = std::abs(pk.y - pa.y);
                    const float dx = pk.x - pa.x;
                    const float dz = pk.z - pa.z;
                    const float d2_xz = dx * dx + dz * dz;
                    if (dy > 0.35f || d2_xz > 16.0f * 16.0f) continue;
                    const Vec3 a_lo{ pa.x, pa.y + 0.45f, pa.z };
                    const Vec3 b_lo{ pk.x, pk.y + 0.45f, pk.z };
                    const Vec3 a_md{ pa.x, pa.y + 0.95f, pa.z };
                    const Vec3 b_md{ pk.x, pk.y + 0.95f, pk.z };
                    const Vec3 a_hi{ pa.x, pa.y + 1.55f, pa.z };
                    const Vec3 b_hi{ pk.x, pk.y + 1.55f, pk.z };
                    if (los_collider->HasLineOfSight(a_lo, b_lo) &&
                        los_collider->HasLineOfSight(a_md, b_md) &&
                        los_collider->HasLineOfSight(a_hi, b_hi)) {
                        bool shoulder_clear = true;
                        if (graph.is_subway_multilayer && d2_xz > 0.25f) {
                            const float inv_d = 1.0f / std::sqrt(d2_xz);
                            const float rx = -dz * inv_d * 0.34f;
                            const float rz =  dx * inv_d * 0.34f;
                            shoulder_clear =
                                los_collider->HasLineOfSight({ pa.x + rx, pa.y + 0.85f, pa.z + rz }, { pk.x + rx, pk.y + 0.85f, pk.z + rz }) &&
                                los_collider->HasLineOfSight({ pa.x - rx, pa.y + 0.85f, pa.z - rz }, { pk.x - rx, pk.y + 0.85f, pk.z - rz });
                        }
                        if (shoulder_clear) {
                            next_i = k;
                            break;
                        }
                    }
                }
            }

            // 2. Fast geometric collinearity check if LOS didn't already jump
            if (next_i == anchor_i + 1u) {
                while (next_i + 1u < raw_n && !is_special_idx(next_i)) {
                    const uint32_t v1 = ws.raw_path[next_i];
                    const uint32_t v2 = ws.raw_path[next_i + 1u];
                    const Vec3 p1{ graph.node_x[v1], graph.node_y[v1], graph.node_z[v1] };
                    const Vec3 p2{ graph.node_x[v2], graph.node_y[v2], graph.node_z[v2] };
                    const Vec3 seg = p2 - pa;
                    const float seg_l2 = seg.x * seg.x + seg.y * seg.y + seg.z * seg.z;
                    if (seg_l2 < 1e-6f || seg_l2 > 20.0f * 20.0f) break;
                    const Vec3 rel = p1 - pa;
                    const float t = clamp_val((rel.x * seg.x + rel.y * seg.y + rel.z * seg.z) / seg_l2, 0.0f, 1.0f);
                    const Vec3 proj{ pa.x + seg.x * t, pa.y + seg.y * t, pa.z + seg.z * t };
                    const float err2 = (p1.x - proj.x) * (p1.x - proj.x) +
                                       (p1.y - proj.y) * (p1.y - proj.y) +
                                       (p1.z - proj.z) * (p1.z - proj.z);
                    if (err2 > 0.06f * 0.06f) break;
                    ++next_i;
                }
            }
        }

        ws.pulled_path.push_back(ws.raw_path[next_i]);
        ws.pulled_flags.push_back(incoming_flag(next_i));
        ws.pulled_payload.push_back(incoming_payload(next_i));
        anchor_i = next_i;
    }

    const uint32_t pulled_n = static_cast<uint32_t>(ws.pulled_path.size());
    out.found = reached;

    if (pulled_n <= NavPathResult::kMaxWaypoints) {
        out.waypoint_count = pulled_n;
        for (uint32_t i = 0u; i < pulled_n; ++i) {
            const uint32_t nid = ws.pulled_path[i];
            out.waypoints[i] = { graph.node_x[nid], graph.node_y[nid], graph.node_z[nid] };
            out.edge_flags[i] = ws.pulled_flags[i];
            out.edge_payload[i] = ws.pulled_payload[i];
        }
    } else {
        std::vector<uint32_t> keep_idx;
        keep_idx.reserve(NavPathResult::kMaxWaypoints);
        keep_idx.push_back(0u);
        for (uint32_t i = 1u; i + 1u < pulled_n; ++i) {
            const bool special = ((ws.pulled_flags[i] | ws.pulled_flags[i + 1u]) & (NAV_EDGE_VAULT | NAV_EDGE_BREACH)) != 0u;
            if (special && keep_idx.size() + 1u < NavPathResult::kMaxWaypoints) {
                keep_idx.push_back(i);
            }
        }
        const uint32_t rem = NavPathResult::kMaxWaypoints - static_cast<uint32_t>(keep_idx.size()) - 1u;
        for (uint32_t s = 1u; s <= rem; ++s) {
            const uint32_t cand = (s * (pulled_n - 1u)) / (rem + 1u);
            keep_idx.push_back(cand);
        }
        keep_idx.push_back(pulled_n - 1u);
        std::sort(keep_idx.begin(), keep_idx.end());
        keep_idx.erase(std::unique(keep_idx.begin(), keep_idx.end()), keep_idx.end());
        const uint32_t out_n = std::min<uint32_t>(static_cast<uint32_t>(keep_idx.size()), NavPathResult::kMaxWaypoints);
        out.waypoint_count = out_n;
        for (uint32_t i = 0u; i < out_n; ++i) {
            const uint32_t p_i = keep_idx[i];
            const uint32_t nid = ws.pulled_path[p_i];
            out.waypoints[i] = { graph.node_x[nid], graph.node_y[nid], graph.node_z[nid] };
            out.edge_flags[i] = ws.pulled_flags[p_i];
            out.edge_payload[i] = ws.pulled_payload[p_i];
        }
    }
    return out.waypoint_count > 0u;
}

} // namespace turncoat::sim

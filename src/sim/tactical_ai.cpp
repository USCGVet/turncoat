#include "tactical_ai.h"
#include "../core/load_clock.h"
#include "../core/user_paths.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <utility>

namespace turncoat::sim {

namespace {

std::mutex g_telemetry_mtx;
TacticalAiTelemetry g_last_telemetry{};

inline uint64_t tac_next_u64(uint64_t& state) {
    uint64_t x = state;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    state = x;
    return x * 2685821657736338717ULL;
}

inline float tac_next_f01(uint64_t& state) {
    return static_cast<float>((tac_next_u64(state) >> 40) & 0xFFFFFFu) * (1.0f / 16777216.0f);
}

inline uint32_t hash_u32(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7FEB352Du;
    x ^= x >> 15;
    x *= 0x846CA68Bu;
    x ^= x >> 16;
    return x;
}

inline void rotate_xz(float dx, float dz, float cos_a, float sin_a, float& out_x, float& out_z) {
    out_x = dx * cos_a - dz * sin_a;
    out_z = dx * sin_a + dz * cos_a;
}

} // namespace

void PublishTacticalAiTelemetry(const TacticalAiTelemetry& t) {
    std::lock_guard<std::mutex> lock(g_telemetry_mtx);
    g_last_telemetry = t;
}

TacticalAiTelemetry GetLastTacticalAiTelemetry() {
    std::lock_guard<std::mutex> lock(g_telemetry_mtx);
    return g_last_telemetry;
}

// ============================================================================
// Sprint 19: Continuous Neural Utility Policy (12 -> 16 ReLU -> 8 Actions)
// ============================================================================

NeuralUtilityNet::NeuralUtilityNet() {
    // Zero-initialize all matrices first
    for (int i = 0; i < kNumInputs; ++i)
        for (int h = 0; h < kNumHidden; ++h)
            w1_t_[i][h] = 0.0f;
    for (int h = 0; h < kNumHidden; ++h) {
        b1_[h] = 0.0f;
        for (int a = 0; a < kNumActions; ++a)
            w2_t_[h][a] = 0.0f;
    }
    for (int a = 0; a < kNumActions; ++a)
        b2_[a] = 0.0f;

    // Input indices:
    //  0: hp_frac            1: suppression       2: ammo_frac         3: courage
    //  4: local_force_ratio  5: cell_danger       6: armor_threat      7: cover_available
    //  8: enemy_dist_norm    9: enemy_in_los     10: has_frag         11: wounded_buddy_near
    auto set_h = [&](int h, float bias, std::initializer_list<std::pair<int, float>> weights) {
        b1_[h] = bias;
        for (const auto& kv : weights) {
            w1_t_[kv.first][h] = kv.second;
        }
    };

    // 16 Hand-Calibrated Emergent Tactical Concept Neurons (Layer 1: 12 -> 16 ReLU)
    // H0: PinnedInOpen (high suppression, low hp, high danger, armor threat)
    set_h(0, -0.35f, { {0, -0.85f}, {1, 1.35f}, {5, 0.90f}, {6, 0.55f}, {7, -0.25f} });
    // H1: NeedReloadInCover (low ammo while under threat/suppression)
    set_h(1, -0.10f, { {2, -1.20f}, {1, 0.55f}, {5, 0.45f}, {8, -0.25f} });
    // H2: SafeInCoverReady (requires actual cover + good ammo + healthy + enemy visible + low suppression)
    set_h(2, -1.55f, { {7, 1.45f}, {2, 0.35f}, {0, 0.35f}, {9, 0.50f}, {1, -0.90f} });
    // H3: CoverSuppressHold (cover available, suppressed or enemy behind cover/close)
    set_h(3, -0.35f, { {7, 1.10f}, {1, 0.65f}, {2, 0.40f}, {8, -0.35f}, {9, -0.20f} });
    // H4: FlankOpportunity (high courage, active danger, enemy nearby but blocked/partial LOS, not pinned)
    set_h(4, -0.50f, { {3, 1.05f}, {5, 0.65f}, {8, -0.45f}, {1, -0.55f}, {9, -0.45f}, {0, 0.35f} });
    // H5: OverwhelmingPush (strong friendly ratio, healthy, bold courage, manageable danger)
    set_h(5, -0.95f, { {4, 0.90f}, {0, 0.65f}, {3, 0.75f}, {5, -0.50f}, {1, -0.65f} });
    // H6: ArmorAmbush (heavy enemy tank/heli/A-10 threat without cover)
    set_h(6, -0.25f, { {6, 1.30f}, {5, 0.40f}, {7, -0.40f} });
    // H7: FragCoverClear (frag ready + close enemy ducking behind cover + courage)
    set_h(7, -0.55f, { {10, 1.50f}, {9, -0.55f}, {8, -0.65f}, {3, 0.55f}, {0, 0.30f} });
    // H8: BuddyDownUrgent (wounded buddy near + medic healthy enough to reach them)
    set_h(8, -0.30f, { {11, 2.20f}, {0, 0.45f}, {1, -0.35f} });
    // H9: BreachPointman (very high courage, healthy, friendly superiority, close enemy, low suppression)
    set_h(9, -1.05f, { {3, 0.95f}, {0, 0.65f}, {4, 0.75f}, {8, -0.60f}, {1, -0.75f} });
    // H10: CleanShotWindow (enemy in clean LOS, ammo ready, calm, mid-close range)
    set_h(10, -0.50f, { {9, 1.10f}, {2, 0.55f}, {1, -0.75f}, {8, -0.45f} });
    // H11: ClearRoadAdvance (low danger, calm, far/no enemy, healthy, no armor threat)
    set_h(11, -0.45f, { {5, -0.80f}, {1, -0.70f}, {8, 1.05f}, {0, 0.65f}, {6, -0.60f} });
    // H12: WoundedRetreat (low HP in dangerous or armor-threatened area)
    set_h(12, -0.15f, { {0, -1.30f}, {5, 0.75f}, {6, 0.55f}, {1, 0.40f} });
    // H13: KillzoneAvoidFlank (high danger + armor threat + courage + healthy -> route laterally!)
    set_h(13, -0.55f, { {5, 0.80f}, {6, 0.85f}, {3, 0.75f}, {0, 0.25f}, {1, -0.50f} });
    // H14: FragClusterOpportunity (frag ready + close enemy + healthy + friendly push)
    set_h(14, -0.65f, { {10, 1.35f}, {8, -0.50f}, {0, 0.45f}, {1, -0.50f}, {4, 0.35f} });
    // H15: HoldLineOverwatch (cover available, enemy contact, moderate suppression, ammo ready)
    set_h(15, -0.45f, { {7, 0.85f}, {9, 0.45f}, {1, 0.45f}, {2, 0.40f} });

    // Action indices:
    //  0: AdvanceObjective   1: SeekCover         2: HoldCoverSuppress  3: PeekAimedBurst
    //  4: WideFlankMove      5: RiskBreachDash    6: ThrowFragAtCover   7: MedicRescue
    auto set_a = [&](int a, float bias, std::initializer_list<std::pair<int, float>> weights) {
        b2_[a] = bias;
        for (const auto& kv : weights) {
            w2_t_[kv.first][a] = kv.second;
        }
    };

    // Layer 2: 16 Hidden Concepts -> 8 Continuous Action Utilities
    set_a(0, 0.15f,  { {11, 1.35f}, {5, 0.45f}, {0, -0.45f}, {12, -0.55f} });               // AdvanceObjective
    set_a(1, 0.05f,  { {0, 1.25f}, {1, 0.85f}, {6, 0.75f}, {12, 1.15f}, {11, -0.35f} });    // SeekCover
    set_a(2, 0.00f,  { {3, 1.10f}, {15, 0.75f}, {1, 0.25f}, {11, -0.35f} });                // HoldCoverSuppress
    set_a(3, 0.02f,  { {2, 1.15f}, {10, 1.10f}, {15, 0.35f}, {0, -0.45f}, {12, -0.40f} });  // PeekAimedBurst
    set_a(4, 0.00f,  { {4, 1.20f}, {13, 1.05f}, {6, 0.30f}, {12, -0.30f} });                // WideFlankMove
    set_a(5, -0.05f, { {5, 1.15f}, {9, 1.40f}, {0, -0.60f}, {12, -0.70f}, {6, -0.35f} });   // RiskBreachDash
    set_a(6, -0.10f, { {7, 1.15f}, {14, 0.95f}, {0, -0.35f} });                             // ThrowFragAtCover
    set_a(7, -0.15f, { {8, 1.65f}, {12, -0.35f} });                                         // MedicRescue
}

const NeuralUtilityNet& NeuralUtilityNet::Default() {
    static const NeuralUtilityNet instance{};
    return instance;
}

NeuralEvalResult NeuralUtilityNet::Evaluate(
    const NeuralSensoryInput& in,
    TacticalAction current_action,
    AiRole role,
    uint32_t soldier_salt) const
{
    alignas(32) float x[kNumInputs] = {
        clamp_val(in.hp_frac, 0.0f, 1.0f),
        clamp_val(in.suppression, 0.0f, 1.0f),
        clamp_val(in.ammo_frac, 0.0f, 1.0f),
        clamp_val(in.courage, 0.0f, 1.0f),
        clamp_val(in.local_force_ratio, 0.0f, 1.0f),
        clamp_val(in.cell_danger, 0.0f, 1.0f),
        clamp_val(in.armor_threat, 0.0f, 1.0f),
        clamp_val(in.cover_available, 0.0f, 1.0f),
        clamp_val(in.enemy_dist_norm, 0.0f, 1.0f),
        clamp_val(in.enemy_in_los, 0.0f, 1.0f),
        clamp_val(in.has_frag, 0.0f, 1.0f),
        clamp_val(in.wounded_buddy_near, 0.0f, 1.0f)
    };

    // Layer 1: 12 -> 16 ReLU (auto-vectorizes cleanly to 2x AVX2 8-wide FMAs per input!)
    alignas(32) float h[kNumHidden];
    for (int j = 0; j < kNumHidden; ++j) {
        h[j] = b1_[j];
    }
    for (int i = 0; i < kNumInputs; ++i) {
        const float xi = x[i];
        const float* wi = w1_t_[i];
        for (int j = 0; j < kNumHidden; ++j) {
            h[j] += xi * wi[j];
        }
    }
    for (int j = 0; j < kNumHidden; ++j) {
        h[j] = (h[j] > 0.0f) ? h[j] : 0.0f;
    }

    // Layer 2: 16 -> 8 continuous action utilities (1x AVX2 8-wide FMA per hidden unit!)
    alignas(32) float y[kNumActions];
    for (int a = 0; a < kNumActions; ++a) {
        y[a] = b2_[a];
    }
    for (int j = 0; j < kNumHidden; ++j) {
        const float hj = h[j];
        if (hj <= 0.0f) continue;
        const float* wj = w2_t_[j];
        for (int a = 0; a < kNumActions; ++a) {
            y[a] += hj * wj[a];
        }
    }

    // Smooth momentum bonus (+0.14) to current action prevents jittery action thrashing
    const uint8_t cur_idx = static_cast<uint8_t>(current_action);
    if (cur_idx < kNumActions) {
        y[cur_idx] += kMomentumBonus;
    }

    // Individual role personality bias
    switch (role) {
        case AiRole::AssaultBreacher:
            y[static_cast<int>(TacticalAction::RiskBreachDash)] += 0.14f;
            y[static_cast<int>(TacticalAction::ThrowFragAtCover)] += 0.12f;
            y[static_cast<int>(TacticalAction::WideFlankMove)] += 0.08f;
            break;
        case AiRole::Support:
            y[static_cast<int>(TacticalAction::HoldCoverSuppress)] += 0.16f;
            y[static_cast<int>(TacticalAction::PeekAimedBurst)] += 0.08f;
            break;
        case AiRole::Medic:
            y[static_cast<int>(TacticalAction::MedicRescue)] += 0.30f;
            y[static_cast<int>(TacticalAction::SeekCover)] += 0.06f;
            break;
        case AiRole::Rifleman:
        default:
            y[static_cast<int>(TacticalAction::PeekAimedBurst)] += 0.06f;
            y[static_cast<int>(TacticalAction::AdvanceObjective)] += 0.05f;
            break;
    }

    // Tiny deterministic per-soldier personality jitter (+/-0.04) so squads fan naturally across roles
    if (soldier_salt != 0u) {
        const uint32_t hsalt = hash_u32(soldier_salt);
        for (int a = 0; a < kNumActions; ++a) {
            const float u = static_cast<float>((hsalt >> ((a & 3) * 8)) & 0xFFu) * (1.0f / 255.0f) - 0.5f;
            y[a] += u * 0.06f;
        }
    }

    // Strict physical feasibility gating for consumable/conditional actions
    if (x[10] < 0.5f) {
        y[static_cast<int>(TacticalAction::ThrowFragAtCover)] = -3.0f;
    }
    if (x[11] < 0.5f) {
        y[static_cast<int>(TacticalAction::MedicRescue)] = -3.0f;
    }

    NeuralEvalResult res{};
    int best_a = 0;
    float best_u = y[0];
    res.utilities[0] = y[0];
    for (int a = 1; a < kNumActions; ++a) {
        res.utilities[a] = y[a];
        if (y[a] > best_u) {
            best_u = y[a];
            best_a = a;
        }
    }
    res.best_action = static_cast<TacticalAction>(best_a);
    res.best_utility = best_u;
    return res;
}

// ============================================================================
// NavFlowField — Team-Specific Danger-Weighted Dynamic Dijkstra Flow Fields
// ============================================================================

void NavFlowField::Clear() {
    num_cps_ = 0u;
    num_nodes_ = 0u;
    refresh_cursor_ = 0u;
    total_refreshes_ = 0u;
    influence_bound_ = false;
    cp_nav_nodes_.clear();
    rev_offsets_.clear();
    rev_neighbors_.clear();
    rev_costs_.clear();
    rev_flags_.clear();
    rev_payload_.clear();
    rev_mid_cell_.clear();
    team1_next_poly_.clear();
    team2_next_poly_.clear();
    dist_scratch_.clear();
    wet_dist_scratch_.clear();
    heap_scratch_.clear();
    row_scratch_.clear();
}

void NavFlowField::RunReverseDijkstra(
    const RuntimeNavGraph& nav,
    uint32_t seed,
    const float* cell_cost_mult,
    uint32_t* out_row)
{
    const uint32_t n = num_nodes_;
    if (seed >= n || n == 0u) return;

    std::fill(dist_scratch_.begin(), dist_scratch_.end(), std::numeric_limits<float>::infinity());
    if (wet_dist_scratch_.size() != n) wet_dist_scratch_.assign(n, 0.0f);
    else std::fill(wet_dist_scratch_.begin(), wet_dist_scratch_.end(), 0.0f);
    std::fill(out_row, out_row + n, kInvalidPoly);
    heap_scratch_.clear();

    // 4-ary min-heap for faster cache locality and fewer swaps than binary heap
    auto heap_push = [&](float d, uint32_t node) {
        size_t i = heap_scratch_.size();
        heap_scratch_.push_back({ d, node });
        HeapItem* h = heap_scratch_.data();
        while (i > 0u) {
            const size_t p = (i - 1u) >> 2;
            if (h[p].dist <= d) break;
            h[i] = h[p];
            i = p;
        }
        h[i] = { d, node };
    };

    auto heap_pop = [&]() -> HeapItem {
        HeapItem* h = heap_scratch_.data();
        const HeapItem top = h[0];
        const HeapItem last = heap_scratch_.back();
        heap_scratch_.pop_back();
        const size_t sz = heap_scratch_.size();
        if (sz > 0u) {
            size_t i = 0u;
            for (;;) {
                const size_t c0 = (i << 2) + 1u;
                if (c0 >= sz) break;
                size_t best = c0;
                float best_d = h[c0].dist;
                const size_t c_end = std::min(sz, c0 + 4u);
                for (size_t c = c0 + 1u; c < c_end; ++c) {
                    if (h[c].dist < best_d) {
                        best_d = h[c].dist;
                        best = c;
                    }
                }
                if (last.dist <= best_d) break;
                h[i] = h[best];
                i = best;
            }
            h[i] = last;
        }
        return top;
    };

    const bool has_flags = (nav.node_flags.size() == n);
    const bool has_edge_meta = (rev_flags_.size() == rev_neighbors_.size() && rev_payload_.size() == rev_neighbors_.size());
    const bool use_mult = (cell_cost_mult != nullptr) && (rev_mid_cell_.size() == rev_neighbors_.size());
    const uint8_t* flags_ptr = has_flags ? nav.node_flags.data() : nullptr;
    const uint32_t* rev_off = rev_offsets_.data();
    const uint32_t* rev_nbr = rev_neighbors_.data();
    const float* rev_cst = rev_costs_.data();
    const uint8_t* rev_ef = has_edge_meta ? rev_flags_.data() : nullptr;
    const uint32_t* rev_ep = has_edge_meta ? rev_payload_.data() : nullptr;
    const uint16_t* rev_cel = use_mult ? rev_mid_cell_.data() : nullptr;
    float* dist = dist_scratch_.data();
    float* wet_dist = wet_dist_scratch_.data();

    dist[seed] = 0.0f;
    wet_dist[seed] = 0.0f;
    out_row[seed] = seed;
    heap_push(0.0f, seed);

    while (!heap_scratch_.empty()) {
        const HeapItem cur = heap_pop();
        const uint32_t u = cur.node;
        if (cur.dist > dist[u] + 1e-4f) continue;

        const bool u_wet = (flags_ptr != nullptr) && ((flags_ptr[u] & 1u) != 0u);
        const float u_wet_m = wet_dist[u];
        const uint32_t e0 = rev_off[u];
        const uint32_t e1 = rev_off[u + 1u];
        for (uint32_t e = e0; e < e1; ++e) {
            const uint32_t prev = rev_nbr[e];
            const float raw_len = rev_cst[e];
            float edge_w = raw_len;
            if (use_mult) {
                edge_w *= cell_cost_mult[rev_cel[e]];
            }
            if (has_edge_meta) {
                const uint8_t ef = rev_ef[e];
                if ((ef & NAV_EDGE_VAULT) != 0u) {
                    edge_w += 1.25f;
                }
                if ((ef & NAV_EDGE_BREACH) != 0u && !nav.is_placement_cleared(rev_ep[e])) {
                    edge_w = edge_w * 2.5f + 16.0f;
                }
            }
            const bool p_wet = (flags_ptr != nullptr) && ((flags_ptr[prev] & 1u) != 0u);
            const float next_wet = p_wet ? ((u_wet ? u_wet_m : 0.0f) + raw_len) : 0.0f;
            if (p_wet || u_wet) {
                // M5b: Track consecutive wet distance so short <=80m swims stay viable when needed,
                // while long open-water swims (>80m / >105m) pay severe detour penalties in favor of bridges/land!
                const float streak_m = p_wet ? next_wet : (u_wet_m + raw_len);
                if (streak_m <= 80.0f) {
                    edge_w = edge_w * 8.0f + (!u_wet ? 80.0f : 0.0f);
                } else {
                    edge_w = edge_w * 45.0f + (u_wet_m <= 80.0f ? 1200.0f : 0.0f);
                }
            }
            const float nd = cur.dist + edge_w;
            if (nd < dist[prev]) {
                dist[prev] = nd;
                wet_dist[prev] = next_wet;
                out_row[prev] = u;
                heap_push(nd, prev);
            }
        }
    }
}

void NavFlowField::Build(const RuntimeNavGraph& nav, const std::vector<uint32_t>& cp_nav_nodes) {
    Clear();
    const uint32_t n = nav.num_nodes();
    const uint32_t num_cps = static_cast<uint32_t>(cp_nav_nodes.size());
    if (n == 0u || num_cps == 0u || nav.adj_offsets.size() < static_cast<size_t>(n) + 1u) {
        return;
    }

    num_cps_ = num_cps;
    num_nodes_ = n;
    cp_nav_nodes_ = cp_nav_nodes;

    const size_t table_sz = static_cast<size_t>(num_cps) * static_cast<size_t>(n);
    team1_next_poly_.assign(table_sz, kInvalidPoly);
    team2_next_poly_.assign(table_sz, kInvalidPoly);

    // Build and cache reverse CSR adjacency once in O(V + E) so dynamic refreshes do zero graph rebuilding!
    std::vector<uint32_t> rev_counts(n, 0u);
    for (uint32_t u = 0; u < n; ++u) {
        const uint32_t e0 = nav.adj_offsets[u];
        const uint32_t e1 = nav.adj_offsets[u + 1u];
        for (uint32_t e = e0; e < e1; ++e) {
            const uint32_t v = nav.adj_neighbors[e];
            if (v < n) {
                rev_counts[v]++;
            }
        }
    }

    rev_offsets_.assign(static_cast<size_t>(n) + 1u, 0u);
    uint32_t total_edges = 0u;
    for (uint32_t v = 0; v < n; ++v) {
        rev_offsets_[v] = total_edges;
        total_edges += rev_counts[v];
        rev_counts[v] = rev_offsets_[v];
    }
    rev_offsets_[n] = total_edges;

    rev_neighbors_.assign(total_edges, kInvalidPoly);
    rev_costs_.assign(total_edges, 1.0f);
    rev_flags_.assign(total_edges, NAV_EDGE_WALK);
    rev_payload_.assign(total_edges, 0u);
    for (uint32_t u = 0; u < n; ++u) {
        const uint32_t e0 = nav.adj_offsets[u];
        const uint32_t e1 = nav.adj_offsets[u + 1u];
        for (uint32_t e = e0; e < e1; ++e) {
            const uint32_t v = nav.adj_neighbors[e];
            if (v < n) {
                const uint32_t dst = rev_counts[v]++;
                rev_neighbors_[dst] = u;
                rev_costs_[dst] = (e < nav.adj_costs.size()) ? std::max(0.05f, nav.adj_costs[e]) : 1.0f;
                rev_flags_[dst] = (e < nav.adj_flags.size()) ? nav.adj_flags[e] : uint8_t{ NAV_EDGE_WALK };
                rev_payload_[dst] = (e < nav.adj_payload.size()) ? nav.adj_payload[e] : 0u;
            }
        }
    }

    dist_scratch_.resize(n, std::numeric_limits<float>::infinity());
    wet_dist_scratch_.resize(n, 0.0f);
    row_scratch_.resize(n, kInvalidPoly);
    heap_scratch_.reserve(std::min<size_t>(n, 8192u));

    for (uint32_t cp_idx = 0; cp_idx < num_cps; ++cp_idx) {
        const uint32_t seed = cp_nav_nodes_[cp_idx];
        if (seed >= n) continue;
        uint32_t* row1 = &team1_next_poly_[static_cast<size_t>(cp_idx) * static_cast<size_t>(n)];
        RunReverseDijkstra(nav, seed, nullptr, row1);
    }

    // Initially symmetric for both teams until combat heat diverges team danger fields!
    team2_next_poly_ = team1_next_poly_;
}

void NavFlowField::BindInfluenceGrid(const RuntimeNavGraph& nav, const TacticalInfluenceMap& influence) {
    if (!Valid() || !influence.Valid()) return;
    const uint32_t n = num_nodes_;
    const size_t total_edges = rev_neighbors_.size();
    rev_mid_cell_.resize(total_edges);

    for (uint32_t u = 0; u < n; ++u) {
        const float ux = nav.node_x[u];
        const float uz = nav.node_z[u];
        const uint32_t e0 = rev_offsets_[u];
        const uint32_t e1 = rev_offsets_[u + 1u];
        for (uint32_t e = e0; e < e1; ++e) {
            const uint32_t prev = rev_neighbors_[e];
            const float mx = 0.5f * (ux + nav.node_x[prev]);
            const float mz = 0.5f * (uz + nav.node_z[prev]);
            rev_mid_cell_[e] = static_cast<uint16_t>(influence.CellIndex(mx, mz));
        }
    }
    influence_bound_ = true;
}

void NavFlowField::RefreshCpForTeam(
    const RuntimeNavGraph& nav,
    const TacticalInfluenceMap& influence,
    uint32_t cp_idx,
    uint8_t team)
{
    if (!Valid() || !influence.Valid() || cp_idx >= num_cps_) return;
    if (!influence_bound_ || rev_mid_cell_.size() != rev_neighbors_.size()) {
        BindInfluenceGrid(nav, influence);
    }

    const uint32_t seed = cp_nav_nodes_[cp_idx];
    if (seed >= num_nodes_) return;

    // Pre-bake 4,096 cell traversal cost multipliers in ~1 microsecond:
    //   Open maps: cost_mult = 1.0 + 5.5 * danger + 2.5 * armor_threat - 0.25 * cover_quality
    //   Subway multi-layer: keep danger multiplier moderate (<= ~1.8x) so bots pick safer side hallways/escalators
    //   without ever turning backwards 600m over the exterior roof to detour around Ticket Hall combat!
    const float* danger = influence.DangerData(team);
    const float* armor = influence.ArmorThreatData(team);
    const float* cover = influence.CoverQualityData();
    const float danger_w = nav.is_subway_multilayer ? 0.65f : 5.5f;
    const float armor_w  = nav.is_subway_multilayer ? 0.40f : 2.5f;
    const float cover_w  = nav.is_subway_multilayer ? 0.15f : 0.25f;
    for (uint32_t c = 0; c < TacticalInfluenceMap::kNumCells; ++c) {
        cell_mult_scratch_[c] = std::max(0.55f, 1.0f + danger_w * danger[c] + armor_w * armor[c] - cover_w * cover[c]);
    }

    RunReverseDijkstra(nav, seed, cell_mult_scratch_.data(), row_scratch_.data());

    std::vector<uint32_t>& dst_table = (team == 1u) ? team1_next_poly_ : team2_next_poly_;
    uint32_t* dst_row = &dst_table[static_cast<size_t>(cp_idx) * static_cast<size_t>(num_nodes_)];
    std::memcpy(dst_row, row_scratch_.data(), static_cast<size_t>(num_nodes_) * sizeof(uint32_t));
    ++total_refreshes_;
}

void NavFlowField::RefreshIncremental(
    const RuntimeNavGraph& nav,
    const TacticalInfluenceMap& influence,
    uint32_t budget_pairs)
{
    if (!Valid() || !influence.Valid() || budget_pairs == 0u) return;
    const uint32_t total_pairs = num_cps_ * 2u;
    if (total_pairs == 0u) return;

    const uint32_t n_do = std::min(budget_pairs, total_pairs);
    for (uint32_t k = 0; k < n_do; ++k) {
        const uint32_t pair = refresh_cursor_ % total_pairs;
        refresh_cursor_ = (refresh_cursor_ + 1u) % total_pairs;
        const uint32_t cp_idx = pair >> 1;
        const uint8_t team = ((pair & 1u) == 0u) ? 1u : 2u;
        RefreshCpForTeam(nav, influence, cp_idx, team);
    }
}

bool NavFlowField::SampleWaypoint(
    const RuntimeNavGraph& nav,
    uint32_t cp_idx,
    uint32_t cur_poly,
    const Vec3& cur_pos,
    float lookahead_m,
    Vec3& out_wp,
    uint32_t* out_next_poly,
    uint8_t team) const
{
    if (!Valid() || cp_idx >= num_cps_ || cur_poly >= num_nodes_) {
        return false;
    }

    const std::vector<uint32_t>& tbl = (team == 1u) ? team1_next_poly_ : team2_next_poly_;
    const uint32_t* row = &tbl[static_cast<size_t>(cp_idx) * static_cast<size_t>(num_nodes_)];
    uint32_t p = row[cur_poly];
    if (p >= num_nodes_) {
        return false;
    }
    if (out_next_poly) {
        *out_next_poly = p;
    }

    const float look2 = lookahead_m * lookahead_m;
    const bool has_ef = (nav.adj_flags.size() == nav.adj_neighbors.size());
    const int max_hops = nav.is_subway_multilayer ? 48 : 8;
    uint32_t chosen = p;
    for (int hop = 0; hop < max_hops; ++hop) {
        const float dx = nav.node_x[chosen] - cur_pos.x;
        const float dz = nav.node_z[chosen] - cur_pos.z;
        if (dx * dx + dz * dz >= look2) {
            break;
        }
        const uint32_t nxt = row[chosen];
        if (nxt >= num_nodes_ || nxt == chosen) {
            break;
        }
        if (has_ef) {
            uint8_t step_flag = NAV_EDGE_WALK;
            const uint32_t e0 = nav.adj_offsets[chosen];
            const uint32_t e1 = nav.adj_offsets[chosen + 1u];
            for (uint32_t e = e0; e < e1; ++e) {
                if (nav.adj_neighbors[e] == nxt) {
                    step_flag = nav.adj_flags[e];
                    break;
                }
            }
            if (chosen != p && (step_flag & (NAV_EDGE_VAULT | NAV_EDGE_BREACH)) != 0u) {
                break;
            }
        }
        chosen = nxt;
    }

    out_wp = { nav.node_x[chosen], nav.node_y[chosen], nav.node_z[chosen] };
    return true;
}

bool NavFlowField::SampleWaypointWithFineRefinement(
    const RuntimeNavGraph& fine_nav,
    NavAStarWorkspace& astar_ws,
    uint32_t cp_idx,
    uint32_t cur_fine_node,
    const Vec3& cur_pos,
    float lookahead_m,
    Vec3& out_wp,
    uint8_t& out_edge_flags,
    uint32_t& out_edge_payload,
    uint32_t* out_next_fine,
    uint8_t team,
    const StaticCollider* los_collider,
    NavPathResult* out_full_path) const
{
    out_edge_flags = NAV_EDGE_WALK;
    out_edge_payload = 0u;
    if (out_full_path) {
        out_full_path->found = false;
        out_full_path->waypoint_count = 0u;
    }
    if (!fine_nav.has_macro_graph()) {
        return SampleWaypoint(fine_nav, cp_idx, cur_fine_node, cur_pos, lookahead_m, out_wp, out_next_fine, team);
    }

    const RuntimeNavGraph& macro_nav = fine_nav.flow_graph();
    if (!Valid() || cp_idx >= num_cps_ || macro_nav.num_nodes() != num_nodes_) {
        return false;
    }

    uint32_t start_fine = cur_fine_node;
    if (start_fine >= fine_nav.num_nodes()) {
        start_fine = fine_nav.find_nearest_node_3d(cur_pos.x, cur_pos.y, cur_pos.z, true);
    }
    uint32_t cur_macro = fine_nav.to_macro_node(start_fine);
    if (cur_macro >= num_nodes_) {
        cur_macro = macro_nav.find_nearest_node_3d(cur_pos.x, cur_pos.y, cur_pos.z, true);
    }
    if (cur_macro >= num_nodes_) return false;

    const std::vector<uint32_t>& tbl = (team == 1u) ? team1_next_poly_ : team2_next_poly_;
    const uint32_t* row = &tbl[static_cast<size_t>(cp_idx) * static_cast<size_t>(num_nodes_)];
    uint32_t p = row[cur_macro];
    if (p >= num_nodes_) return false;

    const float look2 = lookahead_m * lookahead_m;
    const bool has_ef = (macro_nav.adj_flags.size() == macro_nav.adj_neighbors.size());
    uint32_t chosen_macro = p;
    bool has_special_on_route = false;
    for (int hop = 0; hop < 48; ++hop) {
        const float dx = macro_nav.node_x[chosen_macro] - cur_pos.x;
        const float dz = macro_nav.node_z[chosen_macro] - cur_pos.z;
        if (dx * dx + dz * dz >= look2) {
            break;
        }
        const uint32_t nxt = row[chosen_macro];
        if (nxt >= num_nodes_ || nxt == chosen_macro) {
            break;
        }
        if (has_ef) {
            const uint32_t e0 = macro_nav.adj_offsets[chosen_macro];
            const uint32_t e1 = macro_nav.adj_offsets[chosen_macro + 1u];
            for (uint32_t e = e0; e < e1; ++e) {
                if (macro_nav.adj_neighbors[e] == nxt &&
                    (macro_nav.adj_flags[e] & (NAV_EDGE_VAULT | NAV_EDGE_BREACH)) != 0u) {
                    has_special_on_route = true;
                    break;
                }
            }
            if (has_special_on_route && chosen_macro != p) {
                chosen_macro = nxt;
                break;
            }
        }
        chosen_macro = nxt;
    }

    const Vec3 macro_wp{ macro_nav.node_x[chosen_macro], macro_nav.node_y[chosen_macro], macro_nav.node_z[chosen_macro] };
    if (out_next_fine) {
        *out_next_fine = fine_nav.to_fine_node(p);
    }

    // Fast path: if straight 3-band + shoulder-clearance LOS is clear and slope is gentle with no vault/breach on the macro segment
    if (!has_special_on_route && los_collider != nullptr && !los_collider->Empty() &&
        std::abs(macro_wp.y - cur_pos.y) <= 0.35f &&
        los_collider->HasLineOfSight({ cur_pos.x, cur_pos.y + 0.45f, cur_pos.z }, { macro_wp.x, macro_wp.y + 0.45f, macro_wp.z }) &&
        los_collider->HasLineOfSight({ cur_pos.x, cur_pos.y + 0.95f, cur_pos.z }, { macro_wp.x, macro_wp.y + 0.95f, macro_wp.z }) &&
        los_collider->HasLineOfSight({ cur_pos.x, cur_pos.y + 1.55f, cur_pos.z }, { macro_wp.x, macro_wp.y + 1.55f, macro_wp.z })) {
        const float dx_m = macro_wp.x - cur_pos.x;
        const float dz_m = macro_wp.z - cur_pos.z;
        const float d2_m = dx_m * dx_m + dz_m * dz_m;
        bool shoulder_ok = true;
        if (d2_m > 0.25f) {
            const float inv_d = 1.0f / std::sqrt(d2_m);
            const float rx = -dz_m * inv_d * 0.34f;
            const float rz =  dx_m * inv_d * 0.34f;
            shoulder_ok =
                los_collider->HasLineOfSight({ cur_pos.x + rx, cur_pos.y + 0.85f, cur_pos.z + rz }, { macro_wp.x + rx, macro_wp.y + 0.85f, macro_wp.z + rz }) &&
                los_collider->HasLineOfSight({ cur_pos.x - rx, cur_pos.y + 0.85f, cur_pos.z - rz }, { macro_wp.x - rx, macro_wp.y + 0.85f, macro_wp.z - rz });
        }
        if (shoulder_ok) {
            out_wp = macro_wp;
            return true;
        }
    }

    // Local 0.45m fine A* refinement through doors, stairs, vaults, and breaches
    const uint32_t target_fine = fine_nav.to_fine_node(chosen_macro);
    if (start_fine < fine_nav.num_nodes() && target_fine < fine_nav.num_nodes() && start_fine != target_fine) {
        NavPathResult fine_path{};
        if (find_nav_path(fine_nav, astar_ws, start_fine, target_fine, fine_path, 2048u, 1.35f, 0.4f, nullptr, los_collider) &&
            fine_path.waypoint_count >= 2u) {
            uint32_t pick = 1u;
            for (uint32_t k = 1u; k < fine_path.waypoint_count; ++k) {
                pick = k;
                if ((fine_path.edge_flags[k] & (NAV_EDGE_VAULT | NAV_EDGE_BREACH)) != 0u) {
                    break;
                }
                const float dx = fine_path.waypoints[k].x - cur_pos.x;
                const float dz = fine_path.waypoints[k].z - cur_pos.z;
                if (dx * dx + dz * dz >= 0.55f * 0.55f) {
                    break;
                }
            }
            out_wp = fine_path.waypoints[pick];
            out_edge_flags = fine_path.edge_flags[pick];
            out_edge_payload = fine_path.edge_payload[pick];
            if (out_full_path) {
                *out_full_path = fine_path;
            }
            return true;
        }
    }

    // Fallback to immediate next macro node `p` (~3m away) rather than skipping through walls to `chosen_macro`
    out_wp = { macro_nav.node_x[p], macro_nav.node_y[p], macro_nav.node_z[p] };
    return true;
}

bool NavFlowField::TracePath(
    const RuntimeNavGraph& nav,
    uint32_t cp_idx,
    uint32_t start_poly,
    uint8_t team,
    std::vector<uint32_t>& out_polys,
    uint32_t max_hops) const
{
    out_polys.clear();
    if (!Valid() || cp_idx >= num_cps_ || start_poly >= num_nodes_ || nav.num_nodes() != num_nodes_) {
        return false;
    }
    const std::vector<uint32_t>& tbl = (team == 1u) ? team1_next_poly_ : team2_next_poly_;
    const uint32_t* row = &tbl[static_cast<size_t>(cp_idx) * static_cast<size_t>(num_nodes_)];
    const uint32_t goal = cp_nav_nodes_[cp_idx];

    uint32_t cur = start_poly;
    out_polys.push_back(cur);
    for (uint32_t h = 0; h < max_hops && cur != goal; ++h) {
        const uint32_t nxt = row[cur];
        if (nxt >= num_nodes_ || nxt == cur) break;
        cur = nxt;
        out_polys.push_back(cur);
    }
    return cur == goal;
}

// ============================================================================
// 5-Ray Local Obstacle Feeler Steering (0, +/-30, +/-65 deg) + Wall-Sliding
// ============================================================================

FeelerSteerResult ComputeFeelerSteering(
    const StaticCollider& collider,
    const Vec3& feet_pos,
    float desired_x,
    float desired_z,
    float probe_dist,
    float prefer_sign,
    bool force_all_rays)
{
    FeelerSteerResult res{};
    const float len2 = desired_x * desired_x + desired_z * desired_z;
    if (len2 < 1e-6f) {
        return res;
    }
    const float inv_l = 1.0f / std::sqrt(len2);
    const float fx = desired_x * inv_l;
    const float fz = desired_z * inv_l;
    res.dir_x = fx;
    res.dir_z = fz;

    if (collider.Empty()) {
        return res;
    }

    const Vec3 origin = { feet_pos.x, feet_pos.y + 1.05f, feet_pos.z };
    const Vec3 front_end = { origin.x + fx * probe_dist, origin.y, origin.z + fz * probe_dist };
    const bool front_clear = collider.HasLineOfSight(origin, front_end);

    if (front_clear && !force_all_rays) {
        return res;
    }

    res.blocked_front = !front_clear;

    // 4 flanking feeler angles: +/-30 deg, +/-65 deg, plus +/-95 deg wall-slide emergency rays
    static constexpr float kCos30 = 0.8660254f;
    static constexpr float kSin30 = 0.5000000f;
    static constexpr float kCos65 = 0.4226183f;
    static constexpr float kSin65 = 0.9063078f;
    static constexpr float kCos95 = -0.0871557f;
    static constexpr float kSin95 = 0.9961947f;

    const float sgn = (prefer_sign < 0.0f) ? -1.0f : 1.0f;

    struct RaySpec {
        float cos_a;
        float sin_a;
        float side;
    };
    const RaySpec specs[6] = {
        { kCos30,  sgn * kSin30,  sgn },
        { kCos30, -sgn * kSin30, -sgn },
        { kCos65,  sgn * kSin65,  sgn },
        { kCos65, -sgn * kSin65, -sgn },
        { kCos95,  sgn * kSin95,  sgn },
        { kCos95, -sgn * kSin95, -sgn }
    };

    const int max_rays = force_all_rays ? 6 : 4;
    for (int r = 0; r < max_rays; ++r) {
        float rx = 0.0f, rz = 0.0f;
        rotate_xz(fx, fz, specs[r].cos_a, specs[r].sin_a, rx, rz);
        const Vec3 ray_end = { origin.x + rx * probe_dist, origin.y, origin.z + rz * probe_dist };
        if (collider.HasLineOfSight(origin, ray_end)) {
            res.dir_x = rx;
            res.dir_z = rz;
            res.evade_sign = specs[r].side;
            return res;
        }
    }

    // All forward/flanking rays blocked: step laterally perpendicular to wall so we slide into an open alley/doorway!
    float lx = 0.0f, lz = 0.0f;
    rotate_xz(fx, fz, 0.0f, sgn, lx, lz);
    res.dir_x = lx;
    res.dir_z = lz;
    res.evade_sign = sgn;
    return res;
}

// ============================================================================
// Wide-Flank Waypoint Planner (+/- 70..130m perpendicular off direct axis)
// ============================================================================

Vec3 ComputeWideFlankWaypoint(
    const Vec3& squad_pos,
    const Vec3& target_cp_pos,
    float flank_side,
    float flank_offset_m,
    const TerrainData& terrain,
    const RuntimeNavGraph& nav,
    float* out_chosen_side)
{
    const float dx = target_cp_pos.x - squad_pos.x;
    const float dz = target_cp_pos.z - squad_pos.z;
    const float dist = std::sqrt(dx * dx + dz * dz);
    float fwd_x = 0.0f;
    float fwd_z = 1.0f;
    if (dist > 1.0f) {
        fwd_x = dx / dist;
        fwd_z = dz / dist;
    }

    // Perpendicular vector in XZ
    const float perp_x = -fwd_z;
    const float perp_z = fwd_x;

    const float half_x = terrain.valid() ? terrain.world_size_x * 0.45f : 440.0f;
    const float half_z = terrain.valid() ? terrain.world_size_z * 0.45f : 440.0f;

    // Anchor ~55% along the direct axis, then sweep +/-70..130m sideways
    const float mid_x = squad_pos.x + dx * 0.55f;
    const float mid_z = squad_pos.z + dz * 0.55f;
    const float eff_offset = clamp_val(flank_offset_m, 70.0f, 130.0f);

    float chosen_side = (flank_side < 0.0f) ? -1.0f : 1.0f;
    Vec3 best_wp = target_cp_pos;
    bool found_dry = false;

    for (int attempt = 0; attempt < 2; ++attempt) {
        const float side = (attempt == 0) ? chosen_side : -chosen_side;
        const float wx = clamp_val(mid_x + perp_x * side * eff_offset, -half_x, half_x);
        const float wz = clamp_val(mid_z + perp_z * side * eff_offset, -half_z, half_z);
        const bool is_dry = !terrain.valid() || (terrain.sample_height(wx, wz) >= terrain.water_height - 0.15f);
        if (is_dry) {
            chosen_side = side;
            best_wp = { wx, terrain.valid() ? terrain.sample_height(wx, wz) : target_cp_pos.y, wz };
            found_dry = true;
            break;
        }
    }

    if (!found_dry) {
        const float wx = clamp_val(mid_x + perp_x * chosen_side * (eff_offset * 0.65f), -half_x, half_x);
        const float wz = clamp_val(mid_z + perp_z * chosen_side * (eff_offset * 0.65f), -half_z, half_z);
        best_wp = { wx, terrain.valid() ? std::max(terrain.sample_height(wx, wz), terrain.water_height) : target_cp_pos.y, wz };
    }

    // Snap onto nearest dry NavMesh polygon so the flank waypoint is guaranteed reachable!
    if (nav.valid()) {
        const uint32_t nn = nav.find_nearest_node(best_wp.x, best_wp.z, true);
        if (nn != RuntimeNavGraph::kInvalidNode) {
            best_wp = { nav.node_x[nn], nav.node_y[nn], nav.node_z[nn] };
        }
    }

    if (out_chosen_side) {
        *out_chosen_side = chosen_side;
    }
    return best_wp;
}

// ============================================================================
// Sprint 22: Online Reinforcement-Learning (UCB1 / EMA Bandit) Theater General
// ============================================================================

void OnlineRlGeneral::Reset() {
    for (int a = 0; a < kNumArms; ++a) {
        ema_reward[a] = 0.0f;
        pulls[a] = 1u;
    }
    total_pulls = static_cast<uint32_t>(kNumArms);
    active_arm = RlStrategyArm::DirectAssault;
    w_direct = 1.0f;
    w_flank = 1.0f;
    w_breach = 1.0f;
    w_air = 1.0f;
    w_aa = 1.0f;
    adaptations_count = 0u;
    prev_team_kills = 0u;
    prev_team_deaths = 0u;
    prev_cps_owned = 0u;
    prev_avg_capture = 0.0f;
    enemy_air_threat_score = 0.0f;
    eval_timer = 0.0f;
    trigger_cooldown = 0.0f;
    initialized = false;
    std::snprintf(active_strategy_label, sizeof(active_strategy_label), "%s", "BALANCED FRONT");
}

void OnlineRlGeneral::RefreshStrategyLabel() {
    static const char* kArmShortNames[kNumArms] = {
        "ASSAULT",
        "FLANK",
        "BREACH",
        "AIR ASSAULT",
        "COUNTER-AIR"
    };
    const float w[kNumArms] = { w_direct, w_flank, w_breach, w_air, w_aa };

    int top0 = 0;
    int top1 = 1;
    if (w[top1] > w[top0]) std::swap(top0, top1);
    for (int a = 2; a < kNumArms; ++a) {
        if (w[a] > w[top0]) {
            top1 = top0;
            top0 = a;
        } else if (w[a] > w[top1]) {
            top1 = a;
        }
    }

    if (adaptations_count == 0u && w[top0] < 1.12f) {
        std::snprintf(active_strategy_label, sizeof(active_strategy_label), "%s", "BALANCED FRONT");
        return;
    }
    std::snprintf(active_strategy_label, sizeof(active_strategy_label), "%s + %s",
                  kArmShortNames[top0], kArmShortNames[top1]);
}

RlAdaptationResult OnlineRlGeneral::Step(float dt_sec, const RlTurncoatObs& obs, bool force_eval) {
    RlAdaptationResult res{};
    res.chosen_arm = active_arm;

    const float dt = std::max(0.0f, dt_sec);
    if (!initialized) {
        prev_team_kills = obs.team_kills;
        prev_team_deaths = obs.team_deaths;
        prev_cps_owned = obs.cps_owned;
        prev_avg_capture = obs.avg_capture_progress;
        enemy_air_threat_score = clamp_val(obs.enemy_air_threat, 0.0f, 2.0f);
        initialized = true;
        if (!force_eval) {
            return res;
        }
    }

    eval_timer += dt;
    trigger_cooldown = std::max(0.0f, trigger_cooldown - dt);

    const uint32_t dkills = (obs.team_kills >= prev_team_kills) ? (obs.team_kills - prev_team_kills) : 0u;
    const uint32_t ddeaths = (obs.team_deaths >= prev_team_deaths) ? (obs.team_deaths - prev_team_deaths) : 0u;
    const int32_t dcp = static_cast<int32_t>(obs.cps_owned) - static_cast<int32_t>(prev_cps_owned);
    const float dcap = obs.avg_capture_progress - prev_avg_capture;

    const float air_alpha = force_eval ? 1.0f : clamp_val(dt * 1.8f, 0.05f, 0.65f);
    enemy_air_threat_score = lerp(enemy_air_threat_score, clamp_val(obs.enemy_air_threat, 0.0f, 2.0f), air_alpha);

    const bool meat_grinder_spike =
        (ddeaths >= 12u) &&
        (static_cast<float>(ddeaths) >= static_cast<float>(dkills) * 1.20f + 5.0f || obs.center_danger > 0.55f);
    const bool air_dominance_surge =
        obs.player_air_dominance ||
        (obs.enemy_air_threat >= 0.72f) ||
        (enemy_air_threat_score >= 0.78f);
    const bool major_flip = obs.major_flag_flip || (dcp != 0);

    const bool immediate_trigger =
        (trigger_cooldown <= 0.0f) &&
        (meat_grinder_spike || air_dominance_surge || major_flip);

    if (!force_eval && eval_timer < 6.0f && !immediate_trigger) {
        return res;
    }

    // Commit observation window & reset evaluation timers
    eval_timer = 0.0f;
    trigger_cooldown = force_eval ? 1.5f : 3.0f;
    prev_team_kills = obs.team_kills;
    prev_team_deaths = obs.team_deaths;
    prev_cps_owned = obs.cps_owned;
    prev_avg_capture = obs.avg_capture_progress;

    // 1. Compute live turncoat reward from actual match outcomes
    const float total_cas = std::max(8.0f, static_cast<float>(dkills + ddeaths));
    const float kd_signal = (static_cast<float>(dkills) - static_cast<float>(ddeaths)) / total_cas;
    const float cp_signal = clamp_val(static_cast<float>(dcp) * 0.65f + dcap * 1.25f, -1.0f, 1.0f);

    const bool meat_grinder =
        meat_grinder_spike ||
        (ddeaths >= 8u && (static_cast<float>(ddeaths) > static_cast<float>(dkills) * 1.15f + 4.0f || obs.center_danger > 0.52f)) ||
        (obs.center_danger > 0.70f && ddeaths >= 4u);

    float meat_penalty = 0.0f;
    if (meat_grinder) {
        meat_penalty = -clamp_val(static_cast<float>(ddeaths) / 26.0f + obs.center_danger * 0.48f, 0.28f, 1.15f);
    }

    const float reward = clamp_val(
        0.55f * cp_signal + 0.50f * kd_signal +
        ((active_arm == RlStrategyArm::DirectAssault) ? meat_penalty : 0.0f),
        -1.25f, 1.25f);
    res.reward_signal = reward;

    // 2. EMA reward update for currently active arm
    const int cur_idx = clamp_val(static_cast<int>(active_arm), 0, kNumArms - 1);
    constexpr float kEmaAlpha = 0.38f;
    ema_reward[cur_idx] = clamp_val((1.0f - kEmaAlpha) * ema_reward[cur_idx] + kEmaAlpha * reward, -1.4f, 1.4f);
    ++pulls[cur_idx];
    ++total_pulls;

    // 3. Contextual credit shaping from live turncoat deltas:
    //    - Heavy center-lane casualties punish DirectAssault and shift mass to WideFlank, BreachAndClear & AirAssaultDrops!
    //    - Hostile aircraft / player air-dominance spikes CounterAirHunterKiller so Su-47/MiG-29 & Mobile AA prioritize air!
    if (meat_grinder) {
        ema_reward[static_cast<int>(RlStrategyArm::DirectAssault)] =
            clamp_val(ema_reward[static_cast<int>(RlStrategyArm::DirectAssault)] - 0.42f, -1.4f, 1.4f);
        ema_reward[static_cast<int>(RlStrategyArm::WideFlank)] =
            clamp_val(ema_reward[static_cast<int>(RlStrategyArm::WideFlank)] + 0.38f, -1.4f, 1.4f);
        ema_reward[static_cast<int>(RlStrategyArm::BreachAndClear)] =
            clamp_val(ema_reward[static_cast<int>(RlStrategyArm::BreachAndClear)] + 0.34f, -1.4f, 1.4f);
        ema_reward[static_cast<int>(RlStrategyArm::AirAssaultDrops)] =
            clamp_val(ema_reward[static_cast<int>(RlStrategyArm::AirAssaultDrops)] + 0.28f, -1.4f, 1.4f);
    }

    if (air_dominance_surge) {
        const float air_boost = clamp_val(
            0.38f + enemy_air_threat_score * 0.35f + (obs.player_air_dominance ? 0.34f : 0.0f),
            0.40f, 1.05f);
        ema_reward[static_cast<int>(RlStrategyArm::CounterAirHunterKiller)] =
            clamp_val(ema_reward[static_cast<int>(RlStrategyArm::CounterAirHunterKiller)] + air_boost, -1.4f, 1.4f);
    } else if (obs.enemy_air_threat < 0.25f) {
        ema_reward[static_cast<int>(RlStrategyArm::CounterAirHunterKiller)] *= 0.84f;
    }

    if (dcp < 0 && !meat_grinder) {
        ema_reward[static_cast<int>(RlStrategyArm::BreachAndClear)] =
            clamp_val(ema_reward[static_cast<int>(RlStrategyArm::BreachAndClear)] + 0.22f, -1.4f, 1.4f);
        ema_reward[static_cast<int>(RlStrategyArm::AirAssaultDrops)] =
            clamp_val(ema_reward[static_cast<int>(RlStrategyArm::AirAssaultDrops)] + 0.20f, -1.4f, 1.4f);
    } else if (dcp > 0) {
        ema_reward[cur_idx] = clamp_val(ema_reward[cur_idx] + 0.20f, -1.4f, 1.4f);
    }

    // 4. UCB1 arm selection: argmax_a (ema_reward[a] + c * sqrt(ln(total_pulls) / pulls[a]))
    const float log_n = std::log(static_cast<float>(total_pulls) + 1.0f);
    int best_arm_i = 0;
    float best_ucb = -1e9f;
    for (int a = 0; a < kNumArms; ++a) {
        const float explore = 0.26f * std::sqrt(log_n / static_cast<float>(pulls[a] + 1u));
        const float ucb = ema_reward[a] + explore;
        if (ucb > best_ucb) {
            best_ucb = ucb;
            best_arm_i = a;
        }
    }
    const RlStrategyArm best_arm = static_cast<RlStrategyArm>(best_arm_i);

    // 5. Convert arm EMA rewards into smooth normalized policy weights in [0.25 .. 2.00]
    float raw_w[kNumArms]{};
    float raw_sum = 0.0f;
    for (int a = 0; a < kNumArms; ++a) {
        raw_w[a] = std::exp(clamp_val(ema_reward[a] * 1.15f, -1.4f, 1.4f));
        raw_sum += raw_w[a];
    }
    const float mean_raw = std::max(0.01f, raw_sum / static_cast<float>(kNumArms));
    float norm_w[kNumArms]{};
    for (int a = 0; a < kNumArms; ++a) {
        norm_w[a] = clamp_val(raw_w[a] / mean_raw, 0.25f, 2.00f);
    }

    w_direct = norm_w[static_cast<int>(RlStrategyArm::DirectAssault)];
    w_flank  = norm_w[static_cast<int>(RlStrategyArm::WideFlank)];
    w_breach = norm_w[static_cast<int>(RlStrategyArm::BreachAndClear)];
    w_air    = norm_w[static_cast<int>(RlStrategyArm::AirAssaultDrops)];
    w_aa     = norm_w[static_cast<int>(RlStrategyArm::CounterAirHunterKiller)];

    const bool arm_changed = (best_arm != active_arm);
    const bool significant = arm_changed || meat_grinder || air_dominance_surge || (dcp != 0) || force_eval;

    active_arm = best_arm;
    if (significant) {
        ++adaptations_count;
        res.adapted = true;
        if (air_dominance_surge || best_arm == RlStrategyArm::CounterAirHunterKiller) {
            res.reason = RlAdaptationReason::CounterAirSurge;
        } else if (meat_grinder) {
            res.reason = RlAdaptationReason::MeatGrinderFlankShift;
        } else if (best_arm == RlStrategyArm::AirAssaultDrops) {
            res.reason = RlAdaptationReason::AirAssaultPush;
        } else if (best_arm == RlStrategyArm::BreachAndClear) {
            res.reason = RlAdaptationReason::BreachAndClearPush;
        } else {
            res.reason = RlAdaptationReason::FlagMomentumPress;
        }
    }
    res.chosen_arm = active_arm;
    RefreshStrategyLabel();
    return res;
}

// ============================================================================
// Strategic Theater Commander AI (runs every ~2.0s per team)
// ============================================================================

void EvaluateTheaterCommander(
    uint8_t team,
    int32_t friendly_tickets,
    int32_t enemy_tickets,
    bool is_zombie_horde,
    const Vec3& player_pos,
    bool player_alive,
    const std::vector<CommanderCpInfo>& cps,
    const TerrainData& terrain,
    const RuntimeNavGraph& nav,
    uint64_t& rng,
    std::vector<SquadCommanderSlot>& io_squads,
    const TacticalInfluenceMap* influence,
    const OnlineRlGeneral* rl_general)
{
    if (cps.empty() || io_squads.empty()) return;

    const uint32_t n_cp = static_cast<uint32_t>(cps.size());
    const int32_t my_team_i = static_cast<int32_t>(team);

    // Special case: Zombie Horde Team 2 chargers swarm Team 1 CPs relentlessly
    if (is_zombie_horde && team == 2u) {
        bool has_capturable = false;
        for (uint32_t c = 0; c < n_cp; ++c) {
            if (!cps[c].unable_to_change_team) {
                has_capturable = true;
                break;
            }
        }
        for (auto& sq : io_squads) {
            if (sq.team != team) continue;
            uint32_t best_cp = sq.target_cp_idx % n_cp;
            float best_score = -1e9f;
            for (uint32_t c = 0; c < n_cp; ++c) {
                const auto& cp = cps[c];
                if (has_capturable && cp.unable_to_change_team && cp.owner_team != my_team_i && cp.owner_team != 0) {
                    continue;
                }
                float pri = (cp.owner_team == 1) ? 240.0f : ((cp.owner_team == 0) ? 140.0f : 20.0f);
                if (!cp.is_dry_main) pri *= 0.12f;
                if (player_alive) {
                    const float pd = std::sqrt(distance_sq(cp.pos, player_pos)) + 20.0f;
                    pri += 160.0f / (pd * 0.01f + 1.0f);
                }
                const float d = std::sqrt(distance_sq(sq.centroid, cp.pos)) + 25.0f;
                const float jitter = static_cast<float>(((sq.squad_id * 2654435761u ^ (c * 40503u)) & 0xFFu)) * 0.14f;
                const float score = (pri / (d * 0.01f + 1.0f)) + jitter;
                if (score > best_score) {
                    best_score = score;
                    best_cp = c;
                }
            }
            sq.mission = SquadMission::AssaultFlag;
            sq.target_cp_idx = best_cp;
            sq.goal_nav_node = cps[best_cp].nav_node;
            sq.flank_reached = true;
            sq.local_superiority = 1u;
        }
        return;
    }

    const bool is_subway = nav.is_subway_multilayer;
    const bool has_influence = (influence != nullptr && influence->Valid());
    bool has_any_capturable_cp = false;
    for (const auto& cp : cps) has_any_capturable_cp = has_any_capturable_cp || !cp.unable_to_change_team;

    // What each flag is worth to this side right now, and what stands against it
    struct Front {
        bool valid = false;
        bool ours = false;
        float value = 0.0f;
        float need = 1.0f; // strength it takes for even odds there
        float sent = 0.0f; // strength there or on its way
    };
    std::vector<Front> front(n_cp);
    uint32_t n_takeable = 0u;
    uint32_t n_ours = 0u;
    for (uint32_t c = 0; c < n_cp; ++c) {
        const auto& cp = cps[c];
        Front& f = front[c];
        f.ours = (cp.owner_team == my_team_i);
        // Bases nobody can take need neither attackers nor defenders (their own side only goes there with nothing else to do)
        f.valid = !cp.unable_to_change_team || (!has_any_capturable_cp && (f.ours || cp.owner_team == 0));
        if (!f.valid || cp.unable_to_change_team) continue;
        ++n_takeable;
        n_ours += f.ours ? 1u : 0u;
    }

    // Of the flags we hold, the one nearest to something we do not hold is the one they come for first
    uint32_t border = n_cp;
    float border_gap = 1e30f;
    for (uint32_t c = 0; c < n_cp; ++c) {
        if (!front[c].valid || !front[c].ours) continue;
        for (uint32_t o = 0; o < n_cp; ++o) {
            if (cps[o].owner_team == my_team_i) continue;
            const float gap = distance_sq(cps[c].pos, cps[o].pos);
            if (gap < border_gap) {
                border_gap = gap;
                border = c;
            }
        }
    }

    const uint32_t majority = n_takeable / 2u + 1u;
    const bool all_ours = (n_takeable > 0u && n_ours == n_takeable);
    const bool behind = (friendly_tickets + 150 < enemy_tickets);
    for (uint32_t c = 0; c < n_cp; ++c) {
        const auto& cp = cps[c];
        Front& f = front[c];
        if (!f.valid) continue;
        const int32_t mates = (team == 1u) ? cp.team1_count : cp.team2_count;
        const int32_t foes = (team == 1u) ? cp.team2_count : cp.team1_count;
        const float near_foes = (team == 1u) ? cp.team2_near : cp.team1_near;
        const float held = (team == 1u) ? cp.capture_progress : -cp.capture_progress; // +1: firmly ours, -1: firmly theirs
        const float against = std::max(near_foes, static_cast<float>(foes));
        if (f.ours) {
            const bool attacked = foes > 0 || held < 0.95f;
            if (attacked) f.value = 1.05f + 0.35f * clamp_val(1.0f - held, 0.0f, 1.0f);
            else if (against >= 2.0f) f.value = 0.50f;
            else f.value = all_ours ? ((c == border) ? 0.60f : 0.30f) : ((c == border) ? 0.13f : 0.02f);
            if (n_ours == majority && (attacked || against >= 2.0f)) f.value *= 1.2f; // losing it loses the lead
            f.need = against + 1.0f;
        } else {
            f.value = (cp.owner_team == 0) ? 1.15f : 1.0f;
            if (mates > 0 && held > -0.95f) f.value += 0.30f; // already falling: finish it
            if (n_ours + 1u == majority) f.value *= 1.2f;
            if (behind) f.value *= 1.15f;
            f.need = against + 2.5f;
        }
        f.value *= cp.urgency * (cp.is_dry_main ? 1.0f : 0.10f);
    }

    auto between = [&](uint32_t from, uint32_t to) {
        if (from < cps[to].route_from.size() && cps[to].route_from[from] > 0.0f) return cps[to].route_from[from];
        const float dx = cps[to].pos.x - cps[from].pos.x, dz = cps[to].pos.z - cps[from].pos.z;
        return 1.15f * std::sqrt(dx * dx + dz * dz);
    };
    auto route_of = [&](const SquadCommanderSlot& sq, uint32_t c) {
        if (c < SquadCommanderSlot::kMaxRoutes && sq.route_m[c] > 0.0f) return sq.route_m[c];
        const float dx = cps[c].pos.x - sq.centroid.x, dz = cps[c].pos.z - sq.centroid.z;
        return 1.15f * std::sqrt(dx * dx + dz * dz);
    };
    // Each further squad helps less than the one before: only so many fit through a door
    auto odds = [](const Front& f, float s) { return s / (s + f.need); };
    // Strength a squad brings to a flag: the longer the walk, the less it helps
    auto strength = [&](const SquadCommanderSlot& sq, uint32_t c) {
        const float men = (sq.alive_count > 0u) ? static_cast<float>(sq.alive_count) : 4.0f; // wiped out: they will be back
        return men * std::exp(route_of(sq, c) * (-1.0f / 260.0f));
    };
    // Chances to get there at all: where the way leads across another flag that is not ours, they have to get past those there
    // first. (That is no reason to send more of them, but one to take the other flag first.)
    auto way_through = [&](const SquadCommanderSlot& sq, uint32_t c) {
        const float men = (sq.alive_count > 0u) ? static_cast<float>(sq.alive_count) : 4.0f;
        const float walk = route_of(sq, c);
        float p = 1.0f;
        for (uint32_t o = 0u; o < n_cp; ++o) {
            if (o == c || !front[o].valid || front[o].ours) continue;
            const float to_it = route_of(sq, o);
            if (to_it < 25.0f || to_it + between(o, c) > walk * 1.04f + 15.0f) continue;
            p *= 0.5f * odds(front[o], front[o].sent + men);
        }
        return p;
    };

    uint32_t n_mine = 0u;
    for (auto& sq : io_squads) {
        if (sq.team != team) continue;
        ++n_mine;
        sq.target_cp_idx %= n_cp;
        front[sq.target_cp_idx].sent += strength(sq, sq.target_cp_idx);
    }

    // Everybody sits down for a moment and asks: would this squad be of more use elsewhere? Only a clear yes moves it, and
    // only some squads move at a time, so the front does not slosh back and forth.
    float all_value = 0.0f;
    for (const Front& f : front) all_value += f.valid ? f.value : 0.0f;
    const float bother = 0.15f * all_value / static_cast<float>(std::max(1u, n_mine)); // a squad is not sent off for next to nothing
    uint32_t moves_left = std::max(2u, n_mine / 3u);
    for (auto& sq : io_squads) {
        if (sq.team != team) continue;
        const uint32_t was = sq.target_cp_idx;
        const float there = strength(sq, was);
        front[was].sent = std::max(0.0f, front[was].sent - there);
        auto use_at = [&](uint32_t c) {
            const float s = strength(sq, c);
            // A mild taste of its own per squad breaks ties between squads in the same spot
            const uint32_t taste = (sq.squad_id * 2654435761u ^ (c + 1u) * 40503u * 65537u) >> 24u;
            return front[c].value * way_through(sq, c) * (odds(front[c], front[c].sent + s) - odds(front[c], front[c].sent)) *
                (0.94f + 0.12f * static_cast<float>(taste) * (1.0f / 255.0f));
        };
        const bool first_order = sq.order_age > 1e8f;
        const bool useless = !front[was].valid;
        uint32_t best = was;
        if (useless || first_order || moves_left > 0u || sq.alive_count == 0u) {
            float best_use = -1.0f;
            if (!useless) {
                const bool in_the_fight = route_of(sq, was) < 45.0f && front[was].need > 3.0f;
                const float keep = 1.25f + (sq.order_age < 10.0f ? 0.6f : 0.0f) + (in_the_fight ? 0.6f : 0.0f);
                best_use = first_order ? use_at(was) : use_at(was) * keep + bother;
            }
            for (uint32_t c = 0; c < n_cp; ++c) {
                if (c == was || !front[c].valid) continue;
                const float use = use_at(c);
                if (use > best_use) {
                    best_use = use;
                    best = c;
                }
            }
            if (best != was && !useless && !first_order && sq.alive_count > 0u) --moves_left;
        }
        front[best].sent += strength(sq, best);

        const auto& cp = cps[best];
        const bool defend = front[best].ours;
        const int32_t f_cnt = (team == 1u) ? cp.team1_count : cp.team2_count;
        const int32_t e_cnt = (team == 1u) ? cp.team2_count : cp.team1_count;
        sq.local_superiority = (f_cnt + static_cast<int32_t>(sq.alive_count) >= e_cnt + 4) ? 1u : 0u;
        sq.target_cp_idx = best;
        sq.goal_nav_node = cp.nav_node;

        // Same job as before, and it is not getting nowhere: carry on as you are
        const bool same_job = best == was && !first_order && defend == (sq.mission == SquadMission::DefendFlag);
        const bool stalled = !defend && sq.order_age > 75.0f && route_of(sq, best) > 45.0f;
        if (same_job && !stalled) continue;
        sq.order_age = 0.0f;
        sq.flank_reached = true;
        if (defend) {
            sq.mission = SquadMission::DefendFlag;
            continue;
        }
        if (is_subway) { // which ways around there are is a matter of halls and stairs: WarSimulation rolls for that
            sq.mission = SquadMission::AssaultFlag;
            continue;
        }
        const float w_flank = (rl_general && rl_general->adaptations_count > 0u) ? rl_general->w_flank : 1.0f;
        const float w_bound = (rl_general && rl_general->adaptations_count > 0u) ? rl_general->w_breach : 1.0f;
        const float roll = tac_next_f01(rng);
        const float around = clamp_val(0.5f * w_flank, 0.35f, 0.70f);
        if (roll >= around) {
            const float by_bounds = clamp_val(0.30f * (0.55f + 0.45f * w_bound), 0.15f, 0.45f);
            sq.mission = (roll < around + (1.0f - around) * by_bounds) ? SquadMission::BoundingOverwatch
                                                                       : SquadMission::AssaultFlag;
            continue;
        }
        sq.mission = SquadMission::WideFlank;
        float side = (tac_next_f01(rng) < 0.5f) ? 1.0f : -1.0f;
        if (has_influence && tac_next_f01(rng) < 0.5f) { // half of them scout for the quiet side first
            sq.flank_waypoint = influence->FindSafestFlankWaypoint(team, sq.centroid, cp.pos, &terrain, &nav, &side);
        } else {
            const float offset_m = 70.0f + tac_next_f01(rng) * 60.0f;
            sq.flank_waypoint = ComputeWideFlankWaypoint(sq.centroid, cp.pos, side, offset_m, terrain, nav, &side);
        }
        sq.flank_side = side;
        sq.flank_reached = distance_sq(sq.centroid, cp.pos) < 55.0f * 55.0f;
    }
}

// ============================================================================
// Sprint 20: Fast 2D ORCA / RVO2 Reciprocal Velocity-Obstacle Crowd Avoidance
// ============================================================================

namespace {

struct Vec2XZ {
    float x = 0.0f;
    float z = 0.0f;
};

inline Vec2XZ operator+(Vec2XZ a, Vec2XZ b) { return { a.x + b.x, a.z + b.z }; }
inline Vec2XZ operator-(Vec2XZ a, Vec2XZ b) { return { a.x - b.x, a.z - b.z }; }
inline Vec2XZ operator*(Vec2XZ a, float s) { return { a.x * s, a.z * s }; }
inline float dot2(Vec2XZ a, Vec2XZ b) { return a.x * b.x + a.z * b.z; }
inline float det2(Vec2XZ a, Vec2XZ b) { return a.x * b.z - a.z * b.x; }
inline float len2_sq(Vec2XZ a) { return a.x * a.x + a.z * a.z; }

struct OrcaLine {
    Vec2XZ point;
    Vec2XZ dir; // Unit direction; feasible half-plane is det2(dir, v - point) >= 0
};

bool orca_lp1(
    const OrcaLine* lines,
    int line_no,
    float radius,
    Vec2XZ opt_vel,
    bool dir_opt,
    Vec2XZ& out_res)
{
    const OrcaLine& cur = lines[line_no];
    const float dot_p = dot2(cur.point, cur.dir);
    const float disc = dot_p * dot_p + radius * radius - len2_sq(cur.point);
    if (disc < 0.0f) {
        return false;
    }

    const float sqrt_disc = std::sqrt(disc);
    float t_left = -dot_p - sqrt_disc;
    float t_right = -dot_p + sqrt_disc;

    for (int i = 0; i < line_no; ++i) {
        const float a = det2(lines[i].dir, cur.point - lines[i].point);
        const float b = det2(lines[i].dir, cur.dir);
        if (std::abs(b) <= 1e-5f) {
            if (a < -1e-5f) {
                return false;
            }
            continue;
        }
        const float t = -a / b;
        if (b > 0.0f) {
            t_left = std::max(t_left, t);
        } else {
            t_right = std::min(t_right, t);
        }
        if (t_left > t_right) {
            return false;
        }
    }

    float t = 0.0f;
    if (dir_opt) {
        t = (dot2(opt_vel, cur.dir) > 0.0f) ? t_right : t_left;
    } else {
        t = clamp_val(dot2(cur.dir, opt_vel - cur.point), t_left, t_right);
    }
    out_res = cur.point + cur.dir * t;
    return true;
}

int orca_lp2(
    const OrcaLine* lines,
    int count,
    float radius,
    Vec2XZ opt_vel,
    bool dir_opt,
    Vec2XZ& out_res)
{
    if (dir_opt) {
        out_res = opt_vel * radius;
    } else {
        const float ol2 = len2_sq(opt_vel);
        if (ol2 > radius * radius) {
            const float inv_l = radius / std::sqrt(ol2);
            out_res = opt_vel * inv_l;
        } else {
            out_res = opt_vel;
        }
    }

    for (int i = 0; i < count; ++i) {
        if (det2(lines[i].dir, out_res - lines[i].point) < 0.0f) {
            const Vec2XZ prev = out_res;
            if (!orca_lp1(lines, i, radius, opt_vel, dir_opt, out_res)) {
                out_res = prev;
                return i;
            }
        }
    }
    return count;
}

void orca_lp3(
    const OrcaLine* lines,
    int count,
    int begin_line,
    float radius,
    Vec2XZ& io_res)
{
    float max_viol = 0.0f;
    OrcaLine proj_lines[8];

    for (int i = begin_line; i < count; ++i) {
        const float viol = -det2(lines[i].dir, io_res - lines[i].point);
        if (viol > max_viol) {
            int proj_n = 0;
            for (int j = 0; j < i; ++j) {
                OrcaLine pl{};
                const float det_ij = det2(lines[i].dir, lines[j].dir);
                if (std::abs(det_ij) <= 1e-5f) {
                    if (dot2(lines[i].dir, lines[j].dir) > 0.0f) {
                        continue;
                    }
                    pl.point = (lines[i].point + lines[j].point) * 0.5f;
                } else {
                    const float s = det2(lines[j].dir, lines[i].point - lines[j].point) / det_ij;
                    pl.point = lines[i].point + lines[i].dir * s;
                }
                const Vec2XZ diff_dir = lines[j].dir - lines[i].dir;
                const float dl2 = len2_sq(diff_dir);
                if (dl2 < 1e-8f) continue;
                pl.dir = diff_dir * (1.0f / std::sqrt(dl2));
                proj_lines[proj_n++] = pl;
            }

            const Vec2XZ prev = io_res;
            const Vec2XZ safe_normal = { -lines[i].dir.z, lines[i].dir.x };
            if (orca_lp2(proj_lines, proj_n, radius, safe_normal, true, io_res) < proj_n) {
                io_res = prev;
            }
            max_viol = -det2(lines[i].dir, io_res - lines[i].point);
        }
    }
}

} // namespace

Vec3 ComputeOrcaVelocity(
    const Vec3& pos,
    const Vec3& pref_vel,
    float max_spd,
    const Vec3* neighbor_positions,
    const Vec3* neighbor_vels,
    int count,
    float agent_radius,
    float time_horizon,
    const Vec3* current_vel)
{
    if (max_spd <= 1e-4f) {
        return { 0.0f, 0.0f, 0.0f };
    }
    const Vec2XZ pref = { pref_vel.x, pref_vel.z };
    if (count <= 0 || !neighbor_positions || !neighbor_vels) {
        const float pl2 = len2_sq(pref);
        if (pl2 > max_spd * max_spd) {
            const float inv = max_spd / std::sqrt(pl2);
            return { pref.x * inv, 0.0f, pref.z * inv };
        }
        return { pref.x, 0.0f, pref.z };
    }

    const int n_nbr = std::min(count, 6);
    const Vec2XZ pA = { pos.x, pos.z };
    const Vec2XZ vA = current_vel ? Vec2XZ{ current_vel->x, current_vel->z } : pref;
    const float phys_r = std::max(0.15f, 2.0f * agent_radius);
    const float comb_r = phys_r + 0.03f; // 3cm safety cushion prevents doorway body overlap while preserving 1.3m doorway pass-through!
    const float comb_r2 = comb_r * comb_r;
    const float inv_tau = 1.0f / std::max(0.15f, time_horizon);
    constexpr float kInvPenetrationStep = 1.0f / 0.08f;

    // Sort neighbor indices by distance ascending so immediate collision constraints get highest priority in LP2/LP3!
    int order[6] = { 0, 1, 2, 3, 4, 5 };
    float dist2_arr[6]{};
    for (int j = 0; j < n_nbr; ++j) {
        const float dx = neighbor_positions[j].x - pA.x;
        const float dz = neighbor_positions[j].z - pA.z;
        dist2_arr[j] = dx * dx + dz * dz;
    }
    for (int a = 1; a < n_nbr; ++a) {
        const int key = order[a];
        const float kd = dist2_arr[key];
        int b = a - 1;
        while (b >= 0 && dist2_arr[order[b]] > kd) {
            order[b + 1] = order[b];
            --b;
        }
        order[b + 1] = key;
    }

    OrcaLine lines[6];
    int num_lines = 0;

    for (int oi = 0; oi < n_nbr; ++oi) {
        const int j = order[oi];
        const Vec2XZ rel_p = { neighbor_positions[j].x - pA.x, neighbor_positions[j].z - pA.z };
        const Vec2XZ rel_v = { vA.x - neighbor_vels[j].x, vA.z - neighbor_vels[j].z };
        const float dist_sq = dist2_arr[j];

        OrcaLine line{};
        Vec2XZ u{};
        float responsibility = 0.5f;

        if (dist_sq > comb_r2) {
            // Non-overlapping: project onto velocity obstacle cone (cutoff circle or legs)
            const Vec2XZ w = rel_v - rel_p * inv_tau;
            const float w_len_sq = len2_sq(w);
            const float dot_p = dot2(w, rel_p);

            if (dot_p < 0.0f && (dot_p * dot_p > comb_r2 * w_len_sq)) {
                const float w_len = std::sqrt(w_len_sq);
                const Vec2XZ unit_w = (w_len > 1e-6f)
                    ? (w * (1.0f / w_len))
                    : Vec2XZ{ -rel_p.x / std::sqrt(dist_sq), -rel_p.z / std::sqrt(dist_sq) };
                line.dir = { unit_w.z, -unit_w.x };
                u = unit_w * (comb_r * inv_tau - w_len);
            } else {
                const float leg = std::sqrt(std::max(0.0f, dist_sq - comb_r2));
                const float inv_d2 = 1.0f / dist_sq;
                // Consistent right-hand rule tie-break when det2(rel_p, w) == 0 eliminates head-on deadlock!
                if (det2(rel_p, w) >= -1e-4f) {
                    line.dir = {
                        (rel_p.x * leg - rel_p.z * comb_r) * inv_d2,
                        (rel_p.x * comb_r + rel_p.z * leg) * inv_d2
                    };
                } else {
                    line.dir = {
                        -(rel_p.x * leg + rel_p.z * comb_r) * inv_d2,
                        -(-rel_p.x * comb_r + rel_p.z * leg) * inv_d2
                    };
                }
                const float proj = dot2(rel_v, line.dir);
                u = line.dir * proj - rel_v;
            }
        } else {
            // Overlapping or inside cushion: crisp reciprocal separation!
            responsibility = 0.65f;
            Vec2XZ eff_rel_p = rel_p;
            if (dist_sq < 1e-6f) {
                eff_rel_p = { 0.01f, 0.0f };
            }
            const Vec2XZ w = rel_v - eff_rel_p * kInvPenetrationStep;
            const float w_len = std::sqrt(len2_sq(w));
            Vec2XZ unit_w{};
            if (w_len > 1e-6f) {
                unit_w = w * (1.0f / w_len);
            } else {
                const float inv_d = 1.0f / std::sqrt(len2_sq(eff_rel_p));
                unit_w = { -eff_rel_p.x * inv_d, -eff_rel_p.z * inv_d };
            }
            line.dir = { unit_w.z, -unit_w.x };
            u = unit_w * (comb_r * kInvPenetrationStep - w_len);
        }

        line.point = vA + u * responsibility;
        lines[num_lines++] = line;
    }

    Vec2XZ result = pref;
    const int fail_line = orca_lp2(lines, num_lines, max_spd, pref, false, result);
    if (fail_line < num_lines) {
        orca_lp3(lines, num_lines, fail_line, max_spd, result);
    }

    // Hard physical-contact guard: never drive directly into a touching neighbor even in dense doorway crushes!
    for (int oi = 0; oi < n_nbr; ++oi) {
        const int j = order[oi];
        if (dist2_arr[j] >= comb_r2) break; // Sorted ascending!
        const float d = std::sqrt(std::max(1e-6f, dist2_arr[j]));
        const Vec2XZ dir_to_nbr = {
            (neighbor_positions[j].x - pA.x) / d,
            (neighbor_positions[j].z - pA.z) / d
        };
        const float closing = dot2(result, dir_to_nbr);
        const float pen = comb_r - d;
        const float min_push_out = -clamp_val(pen * 11.0f, 0.0f, max_spd * 0.70f);
        if (closing > min_push_out) {
            result = result - dir_to_nbr * (closing - min_push_out);
        }
    }
    const float rl2 = len2_sq(result);
    if (rl2 > max_spd * max_spd) {
        result = result * (max_spd / std::sqrt(rl2));
    }

    return { result.x, 0.0f, result.z };
}

// ============================================================================
// Deterministic Individual Bot Traits & Ballistic AI Frag Helper
// ============================================================================

AiRole AssignBotRole(uint32_t soldier_id, uint8_t weapon_type) {
    const uint32_t slot = soldier_id & 7u;
    if (slot == 5u) {
        return AiRole::Medic;
    }
    if (slot == 0u || slot == 3u || slot == 4u) {
        return AiRole::AssaultBreacher;
    }
    if (weapon_type == 1u || slot == 2u || slot == 7u) {
        return AiRole::Support;
    }
    return AiRole::Rifleman;
}

float ComputeBotCourage(uint32_t soldier_id, uint32_t seed, AiRole role) {
    const uint32_t h = hash_u32(soldier_id * 0x9E3779B9u ^ (seed * 0x85EBCA6Bu + 0xC2B2AE35u));
    const float u01 = static_cast<float>(h & 0xFFFFu) * (1.0f / 65535.0f);
    float c = 0.25f + 0.75f * u01; // 0.25 .. 1.0
    if (role == AiRole::AssaultBreacher) {
        c = clamp_val(c + 0.16f, 0.45f, 1.0f);
    } else if (role == AiRole::Medic) {
        c = clamp_val(c - 0.08f, 0.25f, 0.85f);
    }
    return c;
}

Vec3 ComputeGrenadeThrowVelocity(const Vec3& thrower_pos, const Vec3& target_pos, float gravity) {
    const Vec3 start = thrower_pos + Vec3{ 0.0f, 1.45f, 0.0f };
    const Vec3 delta = target_pos - start;
    const float h_dist = std::sqrt(delta.x * delta.x + delta.z * delta.z);
    const float clamped_dist = clamp_val(h_dist, 6.0f, 36.0f);
    const float flight_t = clamp_val(clamped_dist / 15.5f, 0.65f, 2.05f);

    float vx = 0.0f;
    float vz = 0.0f;
    if (h_dist > 0.1f) {
        vx = (delta.x / h_dist) * (clamped_dist / flight_t);
        vz = (delta.z / h_dist) * (clamped_dist / flight_t);
    }
    const float vy = clamp_val((delta.y + 0.5f * gravity * flight_t * flight_t) / flight_t, 5.5f, 17.5f);
    return { vx, vy, vz };
}

float MoveTowardAngle(float current_rad, float target_rad, float max_step_rad) {
    const float diff = wrap_angle(target_rad - current_rad);
    const float step = clamp_val(diff, -std::max(0.0f, max_step_rad), std::max(0.0f, max_step_rad));
    return wrap_angle(current_rad + step);
}

bool IsTargetInBotVisionCone(float bot_yaw_rad, float bot_x, float bot_z, float tgt_x, float tgt_z, float min_dot) {
    const float dx = tgt_x - bot_x;
    const float dz = tgt_z - bot_z;
    const float d2 = dx * dx + dz * dz;
    if (d2 < 1e-4f) return true;
    const float inv_d = 1.0f / std::sqrt(d2);
    const float fwd_x = std::sin(bot_yaw_rad);
    const float fwd_z = std::cos(bot_yaw_rad);
    const float d = (dx * inv_d) * fwd_x + (dz * inv_d) * fwd_z;
    return d >= min_dot;
}

} // namespace turncoat::sim

#include "subway_nav_builder.inl"

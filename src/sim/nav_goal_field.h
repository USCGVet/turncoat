#pragma once

#include "nav_pathfinder.h"
#include "static_collider.h"

#include "../core/load_clock.h"
#include "../core/on_all_cores.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <future>
#include <limits>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include <immintrin.h>

namespace turncoat::sim {

// Complete, exact routes from EVERY fine nav node to EVERY objective on dense multi-layer maps (Metro).
//
// The macro flow field + short local A* it replaces planned ~13 m ahead and, whenever that local search ran out of
// budget, walked bots to the "closest" node it had seen: usually a dead end against a wall or rubble pile, from which it
// then planned exactly the same thing again. Descending a finished distance field can never do that: every step is
// strictly closer to the goal along walkable edges.
//
// Built once per objective list (static geometry), then read lock-free by all AI workers.
class NavGoalFields {
public:
    // Variant 0 is the shortest comfortable route. The others weigh parts of the map differently, so squads heading for the
    // same flag use different halls, stairs and tracks instead of one conga line.
    static constexpr uint32_t kVariants = 5u;
    // Variants from kVariants on are flanks: ways around that keep off the roads everybody else takes, through a side hall, up a
    // stairwell, along the track bed. Each stays clear of the ones before it wherever the map allows. The last ones are the back
    // doors: in from where the others come from, at the backs of whoever watches the usual ways.
    static constexpr uint32_t kUsualFlanks = 5u;
    static constexpr uint32_t kBackDoors = 5u;
    static constexpr uint32_t kMaxFlanks = kUsualFlanks + kBackDoors;
    // How much longer than the direct route a way around may be
    static constexpr float DetourLimit(float direct_m, bool back_door = false) { return back_door ? 90.0f + 1.5f * direct_m : 45.0f + 0.9f * direct_m; }
    static constexpr uint8_t kNoNext = 0xFFu;
    static constexpr uint16_t kUnreachable = 0xFFFFu;
    static constexpr uint32_t kMaxHoldSpots = 240u; // an index has to fit into a byte, 0xFF = none
    static constexpr uint32_t kMaxWaitSpots = 900u;
    static constexpr uint32_t kMaxSidePosts = 60u;

    void Clear() {
        goals_.clear();
        fields_.clear();
        flanks_.clear();
        back_doors_.clear();
        hold_spots_.clear();
        near_holds_.clear();
        wait_spots_.clear();
        near_waits_.clear();
        ring_.clear();
        num_nodes_ = 0u;
    }

    bool Valid() const { return num_nodes_ != 0u && !fields_.empty(); }
    const std::vector<uint32_t>& Goals() const { return goals_; }

    int32_t Find(uint32_t goal_node) const {
        if (goal_node == RuntimeNavGraph::kInvalidNode) return -1;
        for (size_t g = 0; g < goals_.size(); ++g) {
            if (goals_[g] == goal_node) return static_cast<int32_t>(g);
        }
        return -1;
    }

    // Remaining route length in metres (weighted by comfort costs); huge when unreachable.
    float Dist(int32_t goal, uint32_t variant, uint32_t node) const {
        if (goal < 0 || node >= num_nodes_) return 1e9f;
        const uint16_t d = field(goal, variant).dist[node];
        return (d == kUnreachable) ? 1e9f : static_cast<float>(d) * kDistUnit;
    }

    uint32_t Next(const RuntimeNavGraph& nav, int32_t goal, uint32_t variant, uint32_t node, uint32_t* out_edge = nullptr) const {
        const uint8_t slot = field(goal, variant).next[node];
        if (slot == kNoNext) return RuntimeNavGraph::kInvalidNode;
        const uint32_t e = nav.adj_offsets[node] + slot;
        if (out_edge) *out_edge = e;
        return nav.adj_neighbors[e];
    }

    // Flanks into an objective: route variants kVariants .. kVariants + Flanks(goal) - 1
    uint32_t Flanks(int32_t goal) const { return flanks_[static_cast<size_t>(goal)]; }
    // Whether this variant is one that comes in from behind
    bool IsBackDoor(int32_t goal, uint32_t variant) const {
        return goal >= 0 && variant >= back_doors_[static_cast<size_t>(goal)] && variant < kVariants + flanks_[static_cast<size_t>(goal)];
    }

    // A node every few steps along the whole route from `from`
    static constexpr float kSampleStep = 3.0f; // m
    std::vector<uint32_t> Route(const RuntimeNavGraph& nav, int32_t goal, uint32_t variant, uint32_t from) const {
        return Sample(nav, field(goal, variant), from);
    }

    // How much of a route (0..1) runs somewhere else than the other one: around a corner or on another floor
    static float ShareApart(const RuntimeNavGraph& nav, const std::vector<uint32_t>& route, const std::vector<uint32_t>& other) {
        uint32_t apart = 0u;
        for (const uint32_t p : route) {
            bool close = false;
            for (const uint32_t q : other) {
                const float dx = nav.node_x[p] - nav.node_x[q], dz = nav.node_z[p] - nav.node_z[q];
                if (dx * dx + dz * dz < 9.0f * 9.0f && std::abs(nav.node_y[p] - nav.node_y[q]) < 2.2f) {
                    close = true;
                    break;
                }
            }
            apart += close ? 0u : 1u;
        }
        return route.empty() ? 0.0f : static_cast<float>(apart) / static_cast<float>(route.size());
    }

    // Places to stand and fight inside an objective's capture area, spread out and preferring spots beside cover.
    // Behind the first NearHoldSpots come posts on the quiet ways to it: in side rooms, corridors and stairwells further out.
    const std::vector<uint32_t>& HoldSpots(int32_t goal) const { return hold_spots_[static_cast<size_t>(goal)]; }
    size_t NearHoldSpots(int32_t goal) const { return near_holds_[static_cast<size_t>(goal)]; }

    // Places all around, a last run away from the objective, for those who wait for the others before they go in: off the stairs
    // and out of the doorways.
    const std::vector<uint32_t>& WaitSpots(int32_t goal) const { return wait_spots_[static_cast<size_t>(goal)]; }
    // How many of them are near it. Further ones, for those who meet the attackers far out, come behind them (AddFarSpots).
    size_t NearWaitSpots(int32_t goal) const {
        const size_t g = static_cast<size_t>(goal);
        return g < near_waits_.size() ? near_waits_[g] : wait_spots_[g].size();
    }

    // Places up to `most_m` from the objectives, one to every three metres and beside something solid where there is something
    void AddFarSpots(const RuntimeNavGraph& nav, float most_m, size_t most) {
        if (!near_waits_.empty() || num_nodes_ != nav.num_nodes()) return;
        for (size_t g = 0u; g < goals_.size(); ++g) {
            near_waits_.push_back(wait_spots_[g].size());
            const std::vector<uint16_t>& dist = fields_[g * kFieldsPerGoal].dist;
            std::unordered_map<uint64_t, uint32_t> best; // the first of the best ones in each square
            for (uint32_t u = 0u; u < num_nodes_; ++u) {
                if (ring_[u] == 1u || dist[u] <= static_cast<uint16_t>(62.0f / kDistUnit) || dist[u] > static_cast<uint16_t>(most_m / kDistUnit)) continue;
                const auto square = [](float v, float wide) { return static_cast<uint64_t>(static_cast<int64_t>(std::floor(v / wide)) + 4096) & 0x1FFFu; };
                const uint64_t key = (square(nav.node_x[u], 3.0f) << 26u) | (square(nav.node_z[u], 3.0f) << 13u) | square(nav.node_y[u], 2.5f);
                const auto it = best.find(key);
                if (it != best.end() && (ring_[it->second] == 2u || ring_[u] != 2u)) continue;
                if (IsAPlaceToStand(nav, u)) best[key] = u;
            }
            std::vector<std::pair<uint32_t, uint32_t>> order;
            for (const auto& [key, u] : best) order.push_back({ (u * 2654435761u) ^ (u >> 7u), u });
            std::sort(order.begin(), order.end());
            for (size_t k = 0u; k < std::min(most, order.size()); ++k) wait_spots_[g].push_back(order[k].second);
        }
    }

    // On a flight of stairs, an escalator, a ramp
    static bool OnStairs(const RuntimeNavGraph& nav, uint32_t u) {
        uint32_t steep = 0u;
        for (uint32_t e = nav.adj_offsets[u]; e < nav.adj_offsets[u + 1u]; ++e) {
            if (Plain(nav, e) && std::abs(nav.node_y[nav.adj_neighbors[e]] - nav.node_y[u]) > 0.12f) ++steep;
        }
        return steep >= 2u;
    }

    // 1 = right beside something solid, 2 = one step from it, 0 = open floor
    uint8_t Ring(uint32_t node) const { return node < ring_.size() ? ring_[node] : 0u; }

    // `sources`: where people set out from (flags, bases); the flanks are laid out for them. `with_flanks` (one per goal, may be
    // empty = all): whether anybody will ever attack this objective. `reach` (one per goal, may be empty): how far from its middle
    // an objective is held. `walls` (may be null): what one cannot see through; the back doors lead around out of sight then.
    void Build(const RuntimeNavGraph& nav, const std::vector<uint32_t>& goals, uint32_t max_threads,
               const std::vector<uint32_t>& sources = {}, const std::vector<uint8_t>& with_flanks = {},
               const std::vector<float>& reach = {}, const StaticCollider* walls = nullptr) {
        Clear();
        const uint32_t n = nav.num_nodes();
        if (n == 0u || goals.empty() || nav.adj_offsets.size() < static_cast<size_t>(n) + 1u) return;
        goals_ = goals;
        num_nodes_ = n;
        fields_.resize(goals.size() * kFieldsPerGoal);
        flanks_.assign(goals.size(), 0u);
        back_doors_.assign(goals.size(), kVariants + kMaxFlanks);
        hold_spots_.resize(goals.size());
        near_holds_.assign(goals.size(), 0u);
        wait_spots_.resize(goals.size());

        auto is_plain = [&](uint32_t e) {
            return e >= nav.adj_flags.size() || (nav.adj_flags[e] & (NAV_EDGE_VAULT | NAV_EDGE_BREACH)) == 0u;
        };

        // Keep shoulders off walls and rubble: nodes beside an obstacle cost more, their neighbours slightly more.
        ring_.assign(n, 0u);
        std::vector<uint8_t>& ring = ring_;
        for (uint32_t u = 0; u < n; ++u) {
            uint32_t walk_deg = 0u;
            for (uint32_t e = nav.adj_offsets[u]; e < nav.adj_offsets[u + 1u]; ++e) {
                if (is_plain(e)) ++walk_deg;
            }
            if (walk_deg < 8u) ring[u] = 1u;
        }
        for (uint32_t u = 0; u < n; ++u) {
            if (ring[u] != 0u) continue;
            for (uint32_t e = nav.adj_offsets[u]; e < nav.adj_offsets[u + 1u]; ++e) {
                const uint32_t v = nav.adj_neighbors[e];
                if (v < n && ring[v] == 1u) {
                    ring[u] = 2u;
                    break;
                }
            }
        }

        auto run = [&](uint32_t jobs, auto&& job) {
            std::atomic<uint32_t> next_job{ 0u };
            auto worker = [&]() {
                Scratch scratch;
                for (;;) {
                    const uint32_t j = next_job.fetch_add(1u, std::memory_order_relaxed);
                    if (j >= jobs) break;
                    job(j, scratch);
                }
            };
            const uint32_t nt = std::max(1u, std::min(jobs, max_threads));
            std::vector<std::thread> pool;
            for (uint32_t t = 1u; t < nt; ++t) pool.emplace_back(worker);
            worker();
            for (auto& t : pool) t.join();
        };
        LoadClock::Steps steps;
        steps.Next("roads: the floor");
        const Floor floor = LayFloor(nav, ring, max_threads >= 8u);
        steps.Next("roads: straight there");
        const uint32_t n_goals = static_cast<uint32_t>(goals_.size());
        run(n_goals * kVariants, [&](uint32_t j, Scratch& scratch) {
            const uint32_t g = j / kVariants;
            BuildOne(floor, goals_[g], j % kVariants, {}, scratch, fields_[g * kFieldsPerGoal + j % kVariants]);
            if ((j % kVariants) == 0u) {
                CollectHoldSpots(nav, ring, goals_[g], g < reach.size() ? reach[g] : 17.0f, hold_spots_[g]);
                CollectWaitSpots(nav, ring, goals_[g], fields_[g * kFieldsPerGoal].dist, wait_spots_[g]);
            }
        });
        steps.Next("roads: around");
        run(n_goals, [&](uint32_t g, Scratch& scratch) {
            near_holds_[g] = hold_spots_[g].size();
            if (g < with_flanks.size() && with_flanks[g] == 0u) return;
            const std::vector<uint32_t>& from = sources.empty() ? goals_ : sources;
            BuildFlanks(nav, floor, g, from, walls, scratch, max_threads >= 8u);
            CollectSidePosts(nav, ring, g, from);
        });
    }

    // True when a soldier can walk the straight line a->b: knee, chest and head clear, both shoulders clear.
    static bool ClearWalk(const StaticCollider& col, const Vec3& a, const Vec3& b, float shoulder_m) {
        if (col.Empty()) return true;
        if (col.WalksIntoHurt(a, b)) return false;
        auto ray = [&](float ox, float oz, float h) {
            return col.HasLineOfSight({ a.x + ox, a.y + h, a.z + oz }, { b.x + ox, b.y + h, b.z + oz });
        };
        if (!ray(0.0f, 0.0f, 0.50f) || !ray(0.0f, 0.0f, 1.55f)) return false;
        const float dx = b.x - a.x;
        const float dz = b.z - a.z;
        const float d = std::sqrt(dx * dx + dz * dz);
        if (d < 0.05f) return true;
        const float rx = -dz / d * shoulder_m;
        const float rz = dx / d * shoulder_m;
        return ray(rx, rz, 0.50f) && ray(-rx, -rz, 0.50f) && ray(rx, rz, 1.10f) && ray(-rx, -rz, 1.10f);
    }

    // Nearest node a bot at `pos` can actually step onto (never one on the far side of a wall or rubble pile).
    uint32_t PickStart(const RuntimeNavGraph& nav, const StaticCollider& col, int32_t goal, uint32_t variant, const Vec3& pos) const {
        const uint32_t near_n = nav.find_nearest_node_3d(pos.x, pos.y, pos.z, true);
        if (near_n >= num_nodes_) return RuntimeNavGraph::kInvalidNode;
        const std::vector<uint16_t>& dist = field(goal, variant).dist;

        uint32_t seen[96];
        uint32_t cnt = 0u;
        seen[cnt++] = near_n;
        uint32_t ring_end = 1u;
        uint32_t head = 0u;
        for (int depth = 0; depth < 2; ++depth) {
            for (; head < ring_end; ++head) {
                for (uint32_t e = nav.adj_offsets[seen[head]]; e < nav.adj_offsets[seen[head] + 1u] && cnt < 96u; ++e) {
                    const uint32_t v = nav.adj_neighbors[e];
                    if (v >= num_nodes_ || std::find(seen, seen + cnt, v) != seen + cnt) continue;
                    seen[cnt++] = v;
                }
            }
            ring_end = cnt;
        }

        uint32_t best = RuntimeNavGraph::kInvalidNode;
        float best_score = 1e30f;
        for (uint32_t k = 0u; k < cnt; ++k) {
            const uint32_t c = seen[k];
            if (dist[c] == kUnreachable) continue;
            const float dx = nav.node_x[c] - pos.x;
            const float dy = nav.node_y[c] - pos.y;
            const float dz = nav.node_z[c] - pos.z;
            const float score = dx * dx + dz * dz + 4.0f * dy * dy;
            if (score >= best_score) continue;
            const Vec3 cp{ nav.node_x[c], nav.node_y[c], nav.node_z[c] };
            if (!col.Empty() &&
                (!col.HasLineOfSight({ pos.x, pos.y + 0.50f, pos.z }, { cp.x, cp.y + 0.50f, cp.z }) ||
                 !col.HasLineOfSight({ pos.x, pos.y + 1.10f, pos.z }, { cp.x, cp.y + 1.10f, cp.z }))) {
                continue;
            }
            best_score = score;
            best = c;
        }
        return (best != RuntimeNavGraph::kInvalidNode) ? best : ((dist[near_n] != kUnreachable) ? near_n : best);
    }

    // Walk the field from `start` for up to `max_len` metres and pull it tight into at most `max_waypoints` corners.
    bool Trace(const RuntimeNavGraph& nav, const StaticCollider& col, int32_t goal, uint32_t variant,
               uint32_t start, const Vec3& pos, float max_len, uint32_t max_waypoints, NavPathResult& out) const {
        out.found = false;
        out.waypoint_count = 0u;
        if (goal < 0 || start >= num_nodes_) return false;

        constexpr uint32_t kMaxRaw = 80u;
        Vec3 raw[kMaxRaw + 1u];
        uint8_t flags[kMaxRaw + 1u];
        uint32_t payload[kMaxRaw + 1u];
        uint32_t cnt = 0u;
        auto push = [&](const Vec3& p, uint8_t f, uint32_t pl) {
            raw[cnt] = p;
            flags[cnt] = f;
            payload[cnt] = pl;
            ++cnt;
        };
        push(pos, NAV_EDGE_WALK, 0u);
        push({ nav.node_x[start], nav.node_y[start], nav.node_z[start] }, NAV_EDGE_WALK, 0u);
        float len = 0.0f;
        uint32_t cur = start;
        while (cnt <= kMaxRaw && len < max_len) {
            uint32_t e = 0u;
            const uint32_t nx = Next(nav, goal, variant, cur, &e);
            if (nx >= num_nodes_) break;
            const Vec3 np{ nav.node_x[nx], nav.node_y[nx], nav.node_z[nx] };
            len += distance(raw[cnt - 1u], np);
            const uint32_t pl = (e < nav.adj_payload.size()) ? nav.adj_payload[e] : 0u;
            uint8_t ef = (e < nav.adj_flags.size()) ? nav.adj_flags[e] : uint8_t{ NAV_EDGE_WALK };
            if ((ef & NAV_EDGE_BREACH) != 0u && nav.is_placement_cleared(pl)) ef = NAV_EDGE_WALK; // already smashed
            push(np, ef, pl);
            cur = nx;
        }
        out.found = true;

        auto emit = [&](uint32_t k) {
            out.waypoints[out.waypoint_count] = raw[k];
            out.edge_flags[out.waypoint_count] = flags[k];
            out.edge_payload[out.waypoint_count] = payload[k];
            ++out.waypoint_count;
        };
        emit(0u);
        uint32_t a = 0u;
        while (a + 1u < cnt && out.waypoint_count < max_waypoints) {
            uint32_t pick = a + 1u;
            if ((flags[a + 1u] & (NAV_EDGE_VAULT | NAV_EDGE_BREACH)) == 0u) {
                // The straight stretch may not cross a hop or barricade, nor cut across a drop or kerb
                uint32_t lim = a + 1u;
                while (lim + 1u < cnt && lim - a < 36u &&
                       (flags[lim + 1u] & (NAV_EDGE_VAULT | NAV_EDGE_BREACH)) == 0u) {
                    ++lim;
                }
                static constexpr uint32_t kTry[7] = { 36u, 24u, 16u, 10u, 6u, 4u, 2u };
                for (const uint32_t step : kTry) {
                    const uint32_t k = std::min(lim, a + step);
                    if (k <= a + 1u) break;
                    if (step > 2u && a + step > lim && k != lim) continue;
                    if (FollowsGround(raw, a, k) && ClearWalk(col, raw[a], raw[k], 0.40f)) {
                        pick = k;
                        break;
                    }
                }
            }
            emit(pick);
            a = pick;
        }
        return out.waypoint_count >= 2u;
    }

    // The same way, but along a line of their own: about `aside` metres to the right (below 0: left) of the one everybody else
    // takes, wherever the floor is wide enough. `bend` (0..1) says where on the way they turn. Every point of it is closer to the
    // goal than the one before, so whoever follows it gets there.
    bool TraceOwn(const RuntimeNavGraph& nav, const StaticCollider& col, int32_t goal, uint32_t variant, uint32_t start, const Vec3& pos,
                  float aside, float bend, float max_len, uint32_t max_waypoints, NavPathResult& out) const {
        out.found = false;
        out.waypoint_count = 0u;
        if (goal < 0 || start >= num_nodes_) return false;
        const std::vector<uint16_t>& dist = field(goal, variant).dist;
        if (dist[start] == kUnreachable) return false;
        const auto put = [&](const Vec3& p, uint8_t flags, uint32_t payload) {
            out.waypoints[out.waypoint_count] = p;
            out.edge_flags[out.waypoint_count] = flags;
            out.edge_payload[out.waypoint_count] = payload;
            ++out.waypoint_count;
        };
        put(pos, NAV_EDGE_WALK, 0u);
        Vec3 at = pos;
        uint32_t u = start;
        float gone = 0.0f;
        for (uint32_t leg = 0u; out.waypoint_count < max_waypoints && gone < max_len; ++leg) {
            // A few metres of the way
            uint32_t chain[24];
            uint32_t n = 0u, hop = 0u, v = u;
            bool special = false, end = false;
            const float stretch = leg == 0u ? 2.5f + 3.5f * bend : 5.0f + 1.5f * bend;
            for (float d = 0.0f; d < stretch && n < 24u;) {
                uint32_t e = 0u;
                const uint32_t next = Next(nav, goal, variant, v, &e);
                if (next >= num_nodes_) {
                    end = true;
                    break;
                }
                if (!Plain(nav, e)) {
                    special = true;
                    hop = e;
                    break;
                }
                d += distance(At(nav, v), At(nav, next));
                chain[n++] = v = next;
            }
            if (n == 0u) {
                if (!special) break; // there
                if (distance_sq(at, At(nav, u)) > 0.3f * 0.3f) {
                    put(At(nav, u), NAV_EDGE_WALK, 0u);
                    if (out.waypoint_count >= max_waypoints) break;
                }
                u = nav.adj_neighbors[hop];
                put(At(nav, u), nav.adj_flags[hop], hop < nav.adj_payload.size() ? nav.adj_payload[hop] : 0u);
                gone += distance(at, At(nav, u));
                at = At(nav, u);
                continue;
            }

            uint32_t to = RuntimeNavGraph::kInvalidNode;
            // Later on only a little further out: the field pulls everybody back together at the next door, as it should
            const float want = std::abs(aside) * (leg == 0u ? 1.0f : 0.30f);
            if (!special && !end && want > 0.3f) {
                const Vec3 p = At(nav, chain[n - 1u]), q = At(nav, n > 6u ? chain[n - 7u] : u);
                const float fx = p.x - q.x, fz = p.z - q.z, fl = std::sqrt(fx * fx + fz * fz);
                if (fl > 0.4f) {
                    const float s = aside > 0.0f ? 1.0f / fl : -1.0f / fl;
                    uint32_t row[20];
                    const uint32_t m = Sideways(nav, chain[n - 1u], fz * s, -fx * s, std::min(want, 8.0f), row, 20u);
                    if (m > 0u) {
                        const Vec3 last = At(nav, row[m - 1u]);
                        const float room = std::sqrt((last.x - p.x) * (last.x - p.x) + (last.z - p.z) * (last.z - p.z));
                        const float go = room + 0.4f >= want ? want : room * want / (want + 0.5f * room); // not all along the wall
                        for (const float share : { 1.0f, 0.5f }) {
                            int k = static_cast<int>(static_cast<float>(m) * std::min(1.0f, go * share / std::max(room, 0.1f)) + 0.5f) - 1;
                            while (k >= 0 && ring_[row[k]] == 1u) --k;
                            if (k < 0) break;
                            const uint32_t c = row[k];
                            if (dist[c] == kUnreachable || dist[c] + 6u >= dist[u]) continue;
                            if (StraightFloor(nav, u, c) && ClearWalk(col, at, At(nav, c), 0.30f)) {
                                to = c;
                                break;
                            }
                        }
                    }
                }
            }
            if (to == RuntimeNavGraph::kInvalidNode) {
                // Straight on, as far as walls and floor allow
                for (const uint32_t step : { 24u, 16u, 10u, 6u, 4u, 2u }) {
                    if (step > n && step > 2u && (step / 2u) >= n) continue;
                    const uint32_t c = chain[std::min(n, step) - 1u];
                    if (StraightFloor(nav, u, c) && ClearWalk(col, at, At(nav, c), 0.40f)) {
                        to = c;
                        break;
                    }
                }
                if (to == RuntimeNavGraph::kInvalidNode) to = chain[0];
            }
            put(At(nav, to), static_cast<uint8_t>(NAV_EDGE_WALK | (ring_[to] == 0u ? kRoomToTurn : 0u)), 0u);
            gone += distance(at, At(nav, to));
            at = At(nav, to);
            u = to;
        }
        out.found = true;
        return out.waypoint_count >= 2u;
    }

    static constexpr uint8_t kRoomToTurn = 0x10u; // on a waypoint of TraceOwn: open floor around it, no need to hit it exactly

private:
    static constexpr float kDistUnit = 0.1f;
    static constexpr uint32_t kFieldsPerGoal = kVariants + kMaxFlanks;
    static constexpr uint8_t kClosed = 3u; // in a road map: no way through,
    static constexpr uint8_t kInSight = 4u; // seen from the objective: not for somebody who wants to get around it

    struct Field {
        std::vector<uint8_t> next;  // adjacency slot of the next node toward the goal
        std::vector<uint16_t> dist; // remaining cost, kDistUnit steps
    };
    struct Scratch {
        struct Way {
            float length; // of the same way without the road penalty
            uint32_t parent;
        };
        std::vector<float> cost; // these three by place on the Floor
        std::vector<Way> way;
        std::vector<uint8_t> road;
        std::vector<std::vector<std::pair<float, uint32_t>>> buckets;
    };

    // The graph as BuildOne reads it: what it asks of a node and of its edges lies together, and what is close to each other on the map is
    // close to each other in memory. The edges of a node keep their order, so the roads are the same whatever the places are.
    struct Floor {
        static constexpr uint32_t kVault = 1u << 30u, kBreach = 1u << 31u, kPlace = kVault - 1u;
        struct Spot { uint32_t first, block; uint8_t ring; };
        struct Step { uint32_t to; float cost; };
        std::vector<Spot> spots; // by place, and one more
        std::vector<Step> steps;
        std::vector<uint32_t> node;  // [place]
        std::vector<uint32_t> place; // [node]
    };

    static Floor LayFloor(const RuntimeNavGraph& nav, const std::vector<uint8_t>& ring, bool all_cores) {
        constexpr float kTile = 6.0f; // m, some hundred nodes
        const uint32_t n = nav.num_nodes();
        Floor out;
        const auto [x0, x1] = std::minmax_element(nav.node_x.begin(), nav.node_x.begin() + n);
        const auto [z0, z1] = std::minmax_element(nav.node_z.begin(), nav.node_z.begin() + n);
        const float low_x = *x0, low_z = *z0;
        const uint32_t wide = static_cast<uint32_t>((*x1 - low_x) / kTile) + 1u, deep = static_cast<uint32_t>((*z1 - low_z) / kTile) + 1u;
        const auto tile = [&](uint32_t u) { return static_cast<size_t>((nav.node_z[u] - low_z) / kTile) * wide + static_cast<size_t>((nav.node_x[u] - low_x) / kTile); };
        std::vector<uint32_t> next(static_cast<size_t>(wide) * deep + 1u, 0u);
        for (uint32_t u = 0u; u < n; ++u) ++next[tile(u) + 1u];
        for (size_t t = 1u; t < next.size(); ++t) next[t] += next[t - 1u];
        out.node.resize(n);
        out.place.resize(n);
        for (uint32_t u = 0u; u < n; ++u) {
            const uint32_t at = next[tile(u)]++;
            out.node[at] = u;
            out.place[u] = at;
        }
        out.spots.resize(static_cast<size_t>(n) + 1u);
        uint32_t first = 0u;
        for (uint32_t i = 0u; i < n; ++i) {
            const uint32_t u = out.node[i];
            out.spots[i] = { first, Block(nav, u), ring[u] };
            first += nav.adj_offsets[u + 1u] - nav.adj_offsets[u];
        }
        out.spots[n] = { first, 0u, 0u };
        out.steps.resize(first);
        constexpr uint32_t kAtOnce = 65536u;
        OnAllCores((n + kAtOnce - 1u) / kAtOnce, [&](size_t part) {
            for (uint32_t i = static_cast<uint32_t>(part) * kAtOnce; i < std::min(n, (static_cast<uint32_t>(part) + 1u) * kAtOnce); ++i) {
                Floor::Step* step = out.steps.data() + out.spots[i].first;
                for (uint32_t e = nav.adj_offsets[out.node[i]]; e < nav.adj_offsets[out.node[i] + 1u]; ++e) {
                    const uint32_t v = nav.adj_neighbors[e];
                    const uint8_t ef = (e < nav.adj_flags.size()) ? nav.adj_flags[e] : uint8_t{ NAV_EDGE_WALK };
                    const uint32_t how = ((ef & NAV_EDGE_VAULT) != 0u ? Floor::kVault : 0u) | ((ef & NAV_EDGE_BREACH) != 0u ? Floor::kBreach : 0u);
                    *step++ = { (v < n ? out.place[v] : Floor::kPlace) | how, nav.adj_costs[e] };
                }
            }
        }, all_cores);
        return out;
    }

    static Vec3 At(const RuntimeNavGraph& nav, uint32_t u) { return { nav.node_x[u], nav.node_y[u], nav.node_z[u] }; }

    static bool Plain(const RuntimeNavGraph& nav, uint32_t e) {
        if (e >= nav.adj_flags.size() || (nav.adj_flags[e] & (NAV_EDGE_VAULT | NAV_EDGE_BREACH)) == 0u) return true;
        return (nav.adj_flags[e] & NAV_EDGE_BREACH) != 0u && e < nav.adj_payload.size() && nav.is_placement_cleared(nav.adj_payload[e]);
    }

    // Is there floor all along the straight line between two nodes? Feels its way along the nodes beside it.
    static bool StraightFloor(const RuntimeNavGraph& nav, uint32_t from, uint32_t to) {
        const Vec3 a = At(nav, from), b = At(nav, to);
        const float dx = b.x - a.x, dz = b.z - a.z, len = std::sqrt(dx * dx + dz * dz);
        if (from == to) return true;
        if (len < 0.1f) return false;
        const float ux = dx / len, uz = dz / len;
        uint32_t u = from;
        float gone = 0.0f;
        for (uint32_t guard = 0u; guard < 96u; ++guard) {
            uint32_t best = RuntimeNavGraph::kInvalidNode;
            float best_off = 0.36f, best_gone = gone;
            for (uint32_t e = nav.adj_offsets[u]; e < nav.adj_offsets[u + 1u]; ++e) {
                const uint32_t v = nav.adj_neighbors[e];
                if (v == to && len - gone < 0.75f && Plain(nav, e)) return true;
                const float vx = nav.node_x[v] - a.x, vz = nav.node_z[v] - a.z;
                const float along = vx * ux + vz * uz, off = std::abs(vx * uz - vz * ux);
                if (along < gone + 0.15f || along > len + 0.3f || off >= best_off || !Plain(nav, e)) continue;
                if (std::abs(nav.node_y[v] - (a.y + (b.y - a.y) * std::min(1.0f, along / len))) > 0.30f) continue;
                best = v;
                best_off = off;
                best_gone = along;
            }
            if (best == RuntimeNavGraph::kInvalidNode) return false;
            u = best;
            gone = best_gone;
            if (u == to) return true;
            if (gone > len - 0.3f) return distance_sq(At(nav, u), b) < 0.5f * 0.5f;
        }
        return false;
    }

    // The nodes to one side, nearest first, as far as the floor goes on level.
    static uint32_t Sideways(const RuntimeNavGraph& nav, uint32_t from, float sx, float sz, float reach, uint32_t* out, uint32_t most) {
        const Vec3 a = At(nav, from);
        uint32_t u = from, n = 0u;
        float gone = 0.0f;
        while (n < most && gone < reach) {
            uint32_t best = RuntimeNavGraph::kInvalidNode;
            float best_off = 0.36f, best_gone = gone;
            for (uint32_t e = nav.adj_offsets[u]; e < nav.adj_offsets[u + 1u]; ++e) {
                const uint32_t v = nav.adj_neighbors[e];
                const float vx = nav.node_x[v] - a.x, vz = nav.node_z[v] - a.z;
                const float along = vx * sx + vz * sz, off = std::abs(vx * sz - vz * sx);
                if (along < gone + 0.15f || off >= best_off || std::abs(nav.node_y[v] - nav.node_y[u]) > 0.16f ||
                    std::abs(nav.node_y[v] - a.y) > 0.6f || !Plain(nav, e)) continue;
                best = v;
                best_off = off;
                best_gone = along;
            }
            if (best == RuntimeNavGraph::kInvalidNode) break;
            u = best;
            gone = best_gone;
            out[n++] = u;
        }
        return n;
    }

    const Field& field(int32_t goal, uint32_t variant) const {
        const size_t g = static_cast<size_t>(goal);
        return fields_[g * kFieldsPerGoal + ((variant < kVariants + flanks_[g]) ? variant : variant % kVariants)];
    }

    static std::vector<uint32_t> Sample(const RuntimeNavGraph& nav, const Field& f, uint32_t from) {
        std::vector<uint32_t> out;
        uint32_t u = from;
        float gone = 1e9f;
        for (uint32_t guard = 0u; guard < 20000u && u < f.next.size(); ++guard) {
            if (gone >= kSampleStep) {
                out.push_back(u);
                gone = 0.0f;
            }
            if (f.next[u] == kNoNext) break;
            const uint32_t v = nav.adj_neighbors[nav.adj_offsets[u] + f.next[u]];
            gone += distance({ nav.node_x[u], nav.node_y[u], nav.node_z[u] }, { nav.node_x[v], nav.node_y[v], nav.node_z[v] });
            u = v;
        }
        return out;
    }

    // Everything within a few steps of the route from `from` has one more road on it now, except right where it starts and ends
    static void MarkRoad(const RuntimeNavGraph& nav, const Field& f, uint32_t from, uint32_t goal, std::vector<uint8_t>& road,
                         std::vector<float>& reach, std::vector<uint32_t>& area) {
        constexpr float kHalfWidth = 5.0f;
        constexpr float kEnds = 11.0f;
        area.clear();
        const Vec3 a{ nav.node_x[from], nav.node_y[from], nav.node_z[from] };
        const Vec3 b{ nav.node_x[goal], nav.node_y[goal], nav.node_z[goal] };
        uint32_t u = from;
        for (uint32_t guard = 0u; guard < 20000u && u < f.next.size(); ++guard) {
            const Vec3 p{ nav.node_x[u], nav.node_y[u], nav.node_z[u] };
            if (distance_sq(p, a) > kEnds * kEnds && distance_sq(p, b) > kEnds * kEnds && reach[u] < 0.0f) {
                reach[u] = 0.0f;
                area.push_back(u);
            }
            if (f.next[u] == kNoNext) break;
            u = nav.adj_neighbors[nav.adj_offsets[u] + f.next[u]];
        }
        for (size_t h = 0u; h < area.size(); ++h) {
            const uint32_t w = area[h];
            for (uint32_t e = nav.adj_offsets[w]; e < nav.adj_offsets[w + 1u]; ++e) {
                const uint32_t v = nav.adj_neighbors[e];
                if (v >= reach.size() || reach[v] >= 0.0f || reach[w] + nav.adj_costs[e] > kHalfWidth) continue;
                reach[v] = reach[w] + nav.adj_costs[e];
                area.push_back(v);
            }
        }
        for (const uint32_t w : area) {
            reach[w] = -1.0f;
            if (road[w] < 2u) ++road[w];
        }
    }

    // The separate openings in the line kAround route metres out from an objective (a hall, a stairwell, a tunnel): per node just
    // outside that line the number of its opening, from 1. The band is deep enough to see around a pillar or a kiosk, and close
    // enough to the objective that the side rooms and corridors around it lie outside.
    static std::vector<uint8_t> FindOpenings(const RuntimeNavGraph& nav, const std::vector<uint16_t>& straight) {
        constexpr float kAround = 24.0f;
        constexpr float kBand = 6.0f;
        constexpr uint32_t kMinNodes = 60u; // narrower than a door
        const uint32_t n = nav.num_nodes();
        const auto in_band = [&](uint32_t u) {
            return straight[u] >= static_cast<uint16_t>(kAround / kDistUnit) && straight[u] < static_cast<uint16_t>((kAround + kBand) / kDistUnit);
        };
        std::vector<uint8_t> opening(n, 0u);
        std::vector<uint32_t> area;
        uint8_t count = 0u;
        for (uint32_t s = 0u; s < n && count < 200u; ++s) {
            if (opening[s] != 0u || !in_band(s)) continue;
            ++count;
            area.assign(1u, s);
            opening[s] = count;
            for (size_t h = 0u; h < area.size(); ++h) {
                const uint32_t u = area[h];
                for (uint32_t e = nav.adj_offsets[u]; e < nav.adj_offsets[u + 1u]; ++e) {
                    const uint32_t v = nav.adj_neighbors[e];
                    if (v >= n || opening[v] != 0u || !in_band(v) ||
                        (e < nav.adj_flags.size() && (nav.adj_flags[e] & (NAV_EDGE_VAULT | NAV_EDGE_BREACH)) != 0u)) continue;
                    opening[v] = count;
                    area.push_back(v);
                }
            }
            if (area.size() < kMinNodes) {
                for (const uint32_t u : area) opening[u] = 0xFFu;
                --count;
            }
        }
        return opening;
    }

    // Lay one road after the other; each new one avoids those already there, and counts if it takes somebody around for real.
    // Then the back doors: for whoever comes from either side, ways in through the openings their usual road does not use.
    void BuildFlanks(const RuntimeNavGraph& nav, const Floor& floor, uint32_t g, const std::vector<uint32_t>& sources,
                     const StaticCollider* walls, Scratch& scratch, bool all_cores) {
        Field* fields = &fields_[static_cast<size_t>(g) * kFieldsPerGoal];
        const uint32_t goal = goals_[g];
        const std::vector<uint16_t>& straight = fields[0].dist;
        std::vector<uint8_t> road(num_nodes_, 0u);
        std::vector<float> reach(num_nodes_, -1.0f);
        std::vector<uint32_t> area;
        struct Source {
            uint32_t node;
            float direct;
            std::vector<std::vector<uint32_t>> routes; // the ones it has so far
        };
        std::vector<Source> from;
        for (const uint32_t node : sources) {
            if (node >= num_nodes_ || node == goal || straight[node] == kUnreachable) continue;
            from.push_back({ node, static_cast<float>(straight[node]) * kDistUnit, {} });
        }
        std::stable_sort(from.begin(), from.end(), [](const Source& a, const Source& b) { return a.direct < b.direct; });

        auto lay = [&](const Field& f) {
            for (const Source& src : from) {
                if (f.dist[src.node] != kUnreachable) MarkRoad(nav, f, src.node, goal, road, reach, area);
            }
        };
        auto remember = [&](const Field& f) {
            for (Source& src : from) {
                if (f.dist[src.node] != kUnreachable) src.routes.push_back(Sample(nav, f, src.node));
            }
        };
        auto leads_around = [&](const Field& f, const Source& src) {
            if (f.dist[src.node] == kUnreachable || src.direct < 45.0f ||
                static_cast<float>(f.dist[src.node]) * kDistUnit - src.direct > DetourLimit(src.direct)) return false;
            const std::vector<uint32_t> route = Sample(nav, f, src.node);
            for (const auto& other : src.routes) {
                if (ShareApart(nav, route, other) < 0.35f) return false;
            }
            return true;
        };
        auto keep = [&](Field&& f) {
            remember(f);
            fields[kVariants + flanks_[g]++] = std::move(f);
        };

        lay(fields[0]);
        remember(fields[0]);
        for (uint32_t tries = 0u; tries < kUsualFlanks + 3u && flanks_[g] < kUsualFlanks; ++tries) {
            Field f;
            BuildOne(floor, goal, 0u, road, scratch, f);
            lay(f);
            if (std::any_of(from.begin(), from.end(), [&](const Source& src) { return leads_around(f, src); })) keep(std::move(f));
        }

        back_doors_[g] = kVariants + flanks_[g];
        const std::vector<uint8_t> opening = FindOpenings(nav, straight);
        const auto door_of = [&](const std::vector<uint32_t>& route) {
            for (const uint32_t u : route) {
                if (opening[u] != 0u && opening[u] != 0xFFu) return opening[u];
            }
            return uint8_t{ 0u };
        };
        struct Side {
            const Source* src;
            uint8_t door;                               // the one they usually come by
            std::vector<std::vector<uint32_t>> routes;  // and all their usual ways
        };
        std::vector<Side> sides;
        for (const Source& src : from) {
            const uint8_t door = door_of(src.routes[0]);
            if (sides.size() == 2u || src.direct < 45.0f || door == 0u || (!sides.empty() && sides[0].door == door)) continue;
            sides.push_back({ &src, door, src.routes });
        }
        struct Way {
            uint32_t side;
            uint8_t door;
            float around; // m
        };
        std::vector<Way> ways;
        // Whoever goes around keeps away from the road of the others, and out of sight of the objective until they are behind it
        std::array<std::vector<uint8_t>, 2> quiet;
        const std::vector<uint8_t> seen = InSight(nav, g, straight, walls);
        for (uint32_t s = 0u; s < sides.size(); ++s) {
            quiet[s].assign(num_nodes_, 0u);
            for (uint32_t twice = 0u; twice < 2u && sides.size() == 2u; ++twice) MarkRoad(nav, fields[0], sides[1u - s].src->node, goal, quiet[s], reach, area);
            for (uint32_t u = 0u; u < num_nodes_; ++u) {
                if (seen[u] != 0u) quiet[s][u] = kInSight;
            }
        }
        // With all of them shut, how far is it from there to the outside of each?
        const auto from_side = [&](uint32_t s, Scratch& own) {
            std::vector<uint8_t> shut(num_nodes_);
            for (uint32_t u = 0u; u < num_nodes_; ++u) shut[u] = opening[u] != 0u ? kClosed : quiet[s][u];
            Field out;
            BuildOne(floor, sides[s].src->node, 0u, shut, own, out);
            return out;
        };
        std::future<Field> second;
        if (all_cores && sides.size() == 2u) second = std::async(std::launch::async, [&] { Scratch own; return from_side(1u, own); });
        for (uint32_t s = 0u; s < sides.size(); ++s) {
            const Field out = second.valid() && s == 1u ? second.get() : from_side(s, scratch);
            std::array<float, 256> to{};
            to.fill(1e9f);
            for (uint32_t u = 0u; u < num_nodes_; ++u) {
                if (opening[u] == 0u || opening[u] == 0xFFu) continue;
                for (uint32_t e = nav.adj_offsets[u]; e < nav.adj_offsets[u + 1u]; ++e) {
                    const uint32_t v = nav.adj_neighbors[e];
                    if (v >= num_nodes_ || opening[v] != 0u || out.dist[v] == kUnreachable || straight[v] == kUnreachable || straight[v] < straight[u]) continue;
                    to[opening[u]] = std::min(to[opening[u]], (static_cast<float>(out.dist[v]) + static_cast<float>(straight[v])) * kDistUnit);
                }
            }
            for (uint32_t d = 1u; d < 0xFFu; ++d) {
                if (d == sides[s].door || to[d] - sides[s].src->direct > DetourLimit(sides[s].src->direct, true)) continue;
                ways.push_back({ s, static_cast<uint8_t>(d), to[d] - sides[s].src->direct });
            }
        }
        // The one the others come by leads up behind them: that first, then the shortest
        const auto behind = [&](const Way& w) { return sides.size() == 2u && w.door == sides[1u - w.side].door; };
        std::stable_sort(ways.begin(), ways.end(), [&](const Way& a, const Way& b) {
            return behind(a) != behind(b) ? behind(a) : a.around < b.around;
        });
        // Before a match, on cores of their own beforehand, as many as there are places for; the choice stays one after the other
        const auto lay_way = [&](const Way& w, Scratch& own) {
            std::vector<uint8_t> shut(num_nodes_);
            for (uint32_t u = 0u; u < num_nodes_; ++u) shut[u] = opening[u] != 0u && opening[u] != w.door ? kClosed : quiet[w.side][u];
            Field f;
            BuildOne(floor, goal, 0u, shut, own, f);
            return f;
        };
        std::vector<std::future<Field>> laid;
        for (size_t k = 0u; all_cores && k < std::min<size_t>(ways.size(), kMaxFlanks - flanks_[g]); ++k) {
            laid.push_back(std::async(std::launch::async, [&, k] { Scratch own; return lay_way(ways[k], own); }));
        }
        std::array<bool, 256> done{};
        for (size_t at = 0u; at < ways.size(); ++at) {
            const Way& w = ways[at];
            if (flanks_[g] >= kMaxFlanks) break;
            if (done[w.door]) continue;
            Field f = at < laid.size() ? laid[at].get() : lay_way(w, scratch);
            const Side& side = sides[w.side];
            if (f.dist[side.src->node] == kUnreachable ||
                static_cast<float>(f.dist[side.src->node]) * kDistUnit - side.src->direct > DetourLimit(side.src->direct, true)) continue;
            const std::vector<uint32_t> route = Sample(nav, f, side.src->node);
            if (door_of(route) != w.door) continue; // over a barricade somewhere
            bool other_way = ShareApart(nav, route, side.routes[0]) >= 0.35f;
            for (size_t k = 1u; k < side.routes.size() && other_way; ++k) {
                other_way = door_of(side.routes[k]) != w.door || ShareApart(nav, route, side.routes[k]) >= 0.35f;
            }
            if (!other_way) continue;
            done[w.door] = true;
            keep(std::move(f));
        }
    }

    // What those who hold an objective see from there (without walls to ask: everything a run away from it), per node
    std::vector<uint8_t> InSight(const RuntimeNavGraph& nav, uint32_t g, const std::vector<uint16_t>& straight, const StaticCollider* walls) const {
        constexpr float kSees = 90.0f, kBlind = 50.0f; // m of route
        constexpr uint32_t kEyes = 14u;
        std::vector<uint8_t> seen(num_nodes_, 0u);
        const std::vector<uint32_t>& spots = hold_spots_[g];
        if (walls == nullptr || spots.empty()) {
            for (uint32_t u = 0u; u < num_nodes_; ++u) seen[u] = static_cast<float>(straight[u]) * kDistUnit < kBlind ? 1u : 0u;
            return seen;
        }
        std::vector<Vec3> eyes{ At(nav, goals_[g]) };
        for (uint32_t k = 1u; k < kEyes; ++k) eyes.push_back(At(nav, spots[(static_cast<size_t>(k) * spots.size()) / kEyes]));
        for (Vec3& e : eyes) e.y += 1.6f;
        std::unordered_map<uint64_t, uint8_t> cells; // a look every step and a half will do
        for (uint32_t u = 0u; u < num_nodes_; ++u) {
            if (static_cast<float>(straight[u]) * kDistUnit > kSees) continue;
            const Vec3 p = At(nav, u);
            const uint64_t key = (static_cast<uint64_t>(static_cast<int64_t>(std::floor(p.x * (1.0f / 1.5f))) + 4096) << 32u) ^
                                 (static_cast<uint64_t>(static_cast<int64_t>(std::floor(p.z * (1.0f / 1.5f))) + 4096) << 12u) ^
                                 static_cast<uint64_t>(static_cast<int64_t>(std::floor(p.y * 0.5f)) + 1024);
            const auto [cell, fresh] = cells.try_emplace(key, uint8_t{ 0u });
            if (fresh) {
                uint32_t n = 0u;
                for (const Vec3& e : eyes) {
                    if (n < 2u && distance_sq(e, p) < 70.0f * 70.0f && walls->HasLineOfSight(e, { p.x, p.y + 1.3f, p.z })) ++n;
                }
                cell->second = n >= 2u ? 1u : 0u;
            }
            seen[u] = cell->second;
        }
        return seen;
    }

    static bool FollowsGround(const Vec3* raw, uint32_t a, uint32_t b) {
        const float inv = 1.0f / static_cast<float>(b - a);
        for (uint32_t k = a + 1u; k < b; ++k) {
            const float t = static_cast<float>(k - a) * inv;
            if (std::abs(raw[k].y - (raw[a].y + (raw[b].y - raw[a].y) * t)) > 0.28f) return false;
        }
        return true;
    }

    static uint32_t Block(const RuntimeNavGraph& nav, uint32_t node) {
        const int32_t bx = static_cast<int32_t>(std::floor(nav.node_x[node] * (1.0f / 9.0f)));
        const int32_t by = static_cast<int32_t>(std::floor(nav.node_y[node] * (1.0f / 3.5f)));
        const int32_t bz = static_cast<int32_t>(std::floor(nav.node_z[node] * (1.0f / 9.0f)));
        return static_cast<uint32_t>(bx) * 73856093u ^ static_cast<uint32_t>(by) * 19349663u ^ static_cast<uint32_t>(bz) * 83492791u;
    }

    static float VariantMult(uint32_t block, uint32_t variant) {
        if (variant == 0u) return 1.0f;
        uint32_t h = block ^ variant * 2654435761u;
        h ^= h >> 15u;
        h *= 2246822519u;
        h ^= h >> 13u;
        return 0.80f + 1.30f * static_cast<float>(h & 0xFFFFu) * (1.0f / 65535.0f);
    }

    // `road` (per node, may be empty): how many roads run through here already (the more, the less this one wants to), or kClosed
    static void BuildOne(const Floor& floor, uint32_t goal, uint32_t variant, const std::vector<uint8_t>& road, Scratch& scratch, Field& out) {
        const uint32_t n = static_cast<uint32_t>(floor.node.size());
        out.next.assign(n, kNoNext);
        out.dist.assign(n, kUnreachable);
        if (goal >= n) return;
        static constexpr float kRingMult[3] = { 1.0f, 1.75f, 1.22f };
        static constexpr float kRoadMult[5] = { 1.0f, 2.5f, 4.0f, 1.0f, 9.0f };
        std::vector<uint8_t>& lane = scratch.road;
        lane.resize(road.size());
        for (size_t i = 0u; i < lane.size(); ++i) lane[i] = road[floor.node[i]];

        // Dijkstra with a ring of buckets instead of a heap; whoever is improved after its turn simply gets another one
        constexpr float kPerBucket = 0.25f;
        constexpr size_t kBuckets = 512u; // longer than any edge
        std::vector<float>& cost = scratch.cost;
        std::vector<Scratch::Way>& way = scratch.way;
        cost.assign(n, std::numeric_limits<float>::infinity());
        way.assign(n, { 0.0f, RuntimeNavGraph::kInvalidNode });
        scratch.buckets.resize(kBuckets);
        cost[floor.place[goal]] = 0.0f;
        scratch.buckets[0].push_back({ 0.0f, floor.place[goal] });
        size_t waiting = 1u;
        // Edges are symmetric, so expanding outward from the goal gives the cost toward it
        for (size_t turn = 0u; waiting > 0u; ++turn) {
            auto& bucket = scratch.buckets[turn % kBuckets];
            for (size_t k = 0u; k < bucket.size(); ++k) {
                if (k + 8u < bucket.size()) { // the floor of a big map is many times the size of the caches
                    const uint32_t later = bucket[k + 8u].second;
                    _mm_prefetch(reinterpret_cast<const char*>(&cost[later]), _MM_HINT_T0);
                    _mm_prefetch(reinterpret_cast<const char*>(&floor.spots[later]), _MM_HINT_T0);
                    _mm_prefetch(reinterpret_cast<const char*>(floor.steps.data() + floor.spots[bucket[k + 4u].second].first), _MM_HINT_T0);
                }
                const auto [cu, u] = bucket[k];
                --waiting;
                if (cu > cost[u]) continue;
                const float lu = way[u].length;
                const Floor::Spot& spot = floor.spots[u];
                const float mu = kRingMult[spot.ring] * VariantMult(spot.block, variant);
                const float mr = lane.empty() ? 1.0f : kRoadMult[lane[u]];
                for (uint32_t e = spot.first; e < floor.spots[u + 1u].first; ++e) {
                    const Floor::Step& step = floor.steps[e];
                    const uint32_t v = step.to & Floor::kPlace;
                    if (v >= n || (!lane.empty() && lane[v] == kClosed)) continue;
                    float c = step.cost * mu;
                    if ((step.to & Floor::kVault) != 0u) c += 1.75f;
                    if ((step.to & Floor::kBreach) != 0u) c = c * 2.5f + 16.0f;
                    const float cv = cu + c * mr;
                    if (cv >= cost[v]) continue;
                    cost[v] = cv;
                    way[v] = { lu + c, u };
                    scratch.buckets[static_cast<size_t>(cv / kPerBucket) % kBuckets].push_back({ cv, v });
                    ++waiting;
                }
            }
            bucket.clear();
        }
        out.dist[goal] = 0u;
        for (uint32_t i = 0u; i < n; ++i) {
            const Scratch::Way& at = way[i];
            if (at.parent == RuntimeNavGraph::kInvalidNode) continue;
            const uint32_t b = floor.spots[i].first;
            const uint32_t deg = std::min<uint32_t>(floor.spots[i + 1u].first - b, kNoNext);
            for (uint32_t k = 0u; k < deg; ++k) {
                if ((floor.steps[b + k].to & Floor::kPlace) == at.parent) {
                    out.next[floor.node[i]] = static_cast<uint8_t>(k);
                    out.dist[floor.node[i]] = static_cast<uint16_t>(std::min(65000.0f, at.length * (1.0f / kDistUnit)));
                    break;
                }
            }
        }
    }

    // Room enough that nobody blocks the way there, and level: neither a doorway nor a flight of stairs
    static bool IsAPlaceToStand(const RuntimeNavGraph& nav, uint32_t node) {
        if (node < nav.node_flags.size() && (nav.node_flags[node] & kNavSwims) != 0u) return false; // a small graph made by hand has none
        uint32_t about[32];
        uint32_t n = 0u, ring_end = 1u, head = 0u;
        about[n++] = node;
        float lo = nav.node_y[node], hi = lo;
        for (int depth = 0; depth < 2; ++depth) {
            for (; head < ring_end; ++head) {
                for (uint32_t e = nav.adj_offsets[about[head]]; e < nav.adj_offsets[about[head] + 1u] && n < 32u; ++e) {
                    const uint32_t v = nav.adj_neighbors[e];
                    if (!Plain(nav, e) || std::find(about, about + n, v) != about + n) continue;
                    about[n++] = v;
                    lo = std::min(lo, nav.node_y[v]);
                    hi = std::max(hi, nav.node_y[v]);
                }
            }
            ring_end = n;
        }
        return n >= 17u && hi - lo < 0.30f; // 25 on open floor
    }

    // Spread out over an area, in a fixed shuffled order: first places beside something solid, then open floor to fill the gaps
    static void SpreadOut(const RuntimeNavGraph& nav, const std::vector<uint8_t>& ring, const std::vector<uint32_t>& area, float apart,
                          uint32_t most, std::vector<uint32_t>& out) {
        std::vector<std::pair<uint32_t, uint32_t>> order;
        order.reserve(area.size());
        for (uint32_t u : area) order.push_back({ (u * 2654435761u) ^ (u >> 7u), u });
        std::sort(order.begin(), order.end());
        for (int pass = 0; pass < 2 && out.size() < most; ++pass) {
            const size_t limit = (pass == 0) ? (most * 2u) / 3u : most;
            for (const auto& [hash, u] : order) {
                if (out.size() >= limit) break;
                if (ring[u] == 1u || (pass == 0) != (ring[u] == 2u)) continue;
                const bool ok = std::none_of(out.begin(), out.end(), [&](uint32_t o) {
                    const float dx = nav.node_x[u] - nav.node_x[o], dz = nav.node_z[u] - nav.node_z[o];
                    return dx * dx + dz * dz < apart * apart && std::abs(nav.node_y[u] - nav.node_y[o]) < 1.8f;
                });
                if (ok && IsAPlaceToStand(nav, u)) out.push_back(u);
            }
        }
    }

    static void CollectWaitSpots(const RuntimeNavGraph& nav, const std::vector<uint8_t>& ring, uint32_t goal, const std::vector<uint16_t>& dist,
                                 std::vector<uint32_t>& out) {
        out.clear();
        if (goal >= nav.num_nodes()) return;
        std::vector<uint32_t> area;
        for (uint32_t u = 0u; u < nav.num_nodes(); ++u) {
            if (dist[u] >= static_cast<uint16_t>(27.0f / kDistUnit) && dist[u] <= static_cast<uint16_t>(62.0f / kDistUnit)) area.push_back(u);
        }
        SpreadOut(nav, ring, area, 2.4f, kMaxWaitSpots, out);
    }

    static void CollectHoldSpots(const RuntimeNavGraph& nav, const std::vector<uint8_t>& ring, uint32_t goal, float reach, std::vector<uint32_t>& out) {
        out.clear();
        const uint32_t n = nav.num_nodes();
        if (goal >= n) return;
        const float gx = nav.node_x[goal], gy = nav.node_y[goal], gz = nav.node_z[goal];
        std::vector<uint32_t> area{ goal };
        std::vector<uint8_t> seen(n, 0u);
        seen[goal] = 1u;
        for (size_t h = 0; h < area.size() && area.size() < 24000u; ++h) {
            const uint32_t u = area[h];
            for (uint32_t e = nav.adj_offsets[u]; e < nav.adj_offsets[u + 1u]; ++e) {
                const uint32_t v = nav.adj_neighbors[e];
                if (v >= n || seen[v] || (e < nav.adj_flags.size() && (nav.adj_flags[e] & (NAV_EDGE_VAULT | NAV_EDGE_BREACH)) != 0u)) continue;
                const float dx = nav.node_x[v] - gx, dz = nav.node_z[v] - gz;
                if (dx * dx + dz * dz > reach * reach || std::abs(nav.node_y[v] - gy) > 3.0f) continue;
                seen[v] = 1u;
                area.push_back(v);
            }
        }
        SpreadOut(nav, ring, area, 2.3f, kMaxHoldSpots, out);
    }

    // Beside the ways around, where they lead through small rooms and corridors a short walk from the objective
    void CollectSidePosts(const RuntimeNavGraph& nav, const std::vector<uint8_t>& ring, uint32_t g, const std::vector<uint32_t>& sources) {
        constexpr float kLeast = 14.0f, kMost = 62.0f, kBeside = 5.0f, kApart = 3.5f; // m
        if (nav.node_shut_in.size() != nav.num_nodes()) return;
        std::vector<Vec3> way;
        for (const uint32_t from : sources) {
            if (from == goals_[g] || from >= nav.num_nodes()) continue;
            for (uint32_t v = kVariants; v < kVariants + flanks_[g]; ++v) {
                if (field(static_cast<int32_t>(g), v).dist[from] == kUnreachable) continue;
                for (const uint32_t u : Route(nav, static_cast<int32_t>(g), v, from)) {
                    if (nav.node_shut_in[u] != 0u) way.push_back({ nav.node_x[u], nav.node_y[u], nav.node_z[u] });
                }
            }
        }
        const std::vector<uint16_t>& dist = fields_[g * kFieldsPerGoal].dist;
        std::vector<uint32_t> area;
        for (uint32_t u = 0u; u < nav.num_nodes() && !way.empty(); ++u) {
            if (nav.node_shut_in[u] == 0u || dist[u] < static_cast<uint16_t>(kLeast / kDistUnit) || dist[u] > static_cast<uint16_t>(kMost / kDistUnit)) continue;
            const Vec3 at{ nav.node_x[u], nav.node_y[u], nav.node_z[u] };
            const auto beside = [&](const Vec3& p) { return std::fabs(p.y - at.y) < 1.8f && (p.x - at.x) * (p.x - at.x) + (p.z - at.z) * (p.z - at.z) < kBeside * kBeside; };
            if (std::any_of(way.begin(), way.end(), beside)) area.push_back(u);
        }
        std::vector<uint32_t> posts;
        SpreadOut(nav, ring, area, kApart, kMaxSidePosts, posts);
        std::vector<uint32_t>& all = hold_spots_[g];
        for (const uint32_t u : posts) if (std::find(all.begin(), all.end(), u) == all.end()) all.push_back(u);
    }

    std::vector<uint32_t> goals_;
    std::vector<Field> fields_; // kFieldsPerGoal each; unused flanks stay empty
    std::vector<uint32_t> flanks_;
    std::vector<uint32_t> back_doors_; // the first variant that comes in from behind
    std::vector<std::vector<uint32_t>> hold_spots_;
    std::vector<size_t> near_holds_;
    std::vector<std::vector<uint32_t>> wait_spots_;
    std::vector<size_t> near_waits_; // empty: all of them
    std::vector<uint8_t> ring_;
    uint32_t num_nodes_ = 0u;
};

} // namespace turncoat::sim

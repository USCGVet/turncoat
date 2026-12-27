#include "vehicle_roads.h"

#include "../core/types.h"
#include "player_and_vehicles.h"
#include "static_collider.h"

#include <algorithm>
#include <cmath>

namespace turncoat::sim {

namespace {

constexpr float kShut = -1e6f;
constexpr float kSteep = 0.62f;        // rise over run that still can be climbed
constexpr float kDeckAbove = 1.6f;     // m: anything lower belongs to the ground
constexpr float kKerb = 0.34f;         // m: the highest step a wheel rolls over
constexpr float kRamp = 0.42f;         // rise over run in a street: what is steeper was made for people
constexpr int kDx[8] = { 1, 1, 0, -1, -1, -1, 0, 1 };
constexpr int kDz[8] = { 0, 1, 1, 1, 0, -1, -1, -1 };

// How close a wall is: 0 none, 1..2 one has to be careful, 255 no room
uint8_t room_at(const StaticCollider& solid, float x, float y, float z, float radius) {
    if (solid.Empty()) return 0u;
    Vec3 p{ x, y + 0.75f, z };
    if (!solid.ResolveCircleXZ(p, radius + 1.6f, 1.6f)) return 0u;
    p = { x, y + 0.75f, z };
    if (!solid.ResolveCircleXZ(p, radius + 0.5f, 1.6f)) return 1u;
    p = { x, y + 0.75f, z };
    if (!solid.ResolveCircleXZ(p, radius, 1.6f)) return 2u;
    return std::hypot(p.x - x, p.z - z) < 0.6f ? 3u : 255u;
}

// In a street what lies at the height of the wheels counts as well, benches and barriers, and so do the edges of steps and docks
uint8_t street_room_at(const TerrainData& terrain, const StaticCollider& solid, float x, float y, float z, float radius) {
    const uint8_t walls = room_at(solid, x, y, z, radius);
    if (solid.Empty() || walls == 255u) return walls;
    const float side = radius * 0.8f;
    for (uint32_t way = 0u; way < 8u && !solid.WalkableEmpty(); way += 2u) {
        const float px = x + side * static_cast<float>(kDx[way]), pz = z + side * static_cast<float>(kDz[way]);
        if (std::fabs(solid.SampleSupportHeight(terrain, px, pz, y, 1.3f) - y) > kSteep * side + 0.15f) return 255u;
    }
    Vec3 p{ x, y + 0.02f, z };
    if (!solid.ResolveCircleXZ(p, radius * 0.85f, 2.2f)) return walls;
    return std::hypot(p.x - x, p.z - z) < 0.35f ? 3u : 255u;
}

} // namespace

void VehicleRoads::Build(const TerrainData& terrain, const StaticCollider& solid, float half_x, float half_z, float radius, float deep, bool afloat,
                         const ForEach& run) {
    Clear();
    if (!terrain.valid() || half_x < 20.0f || half_z < 20.0f) return;
    cell_ = std::max(4.0f, std::max(half_x, half_z) / 256.0f);
    half_x_ = half_x;
    half_z_ = half_z;
    side_x_ = static_cast<uint32_t>(2.0f * half_x / cell_);
    side_z_ = static_cast<uint32_t>(2.0f * half_z / cell_);
    const uint32_t nodes = side_x_ * side_z_ * 2u;
    height_.assign(nodes, kShut);
    joined_.assign(nodes, 0u);
    tight_.assign(nodes, 0u);
    const float water = terrain.water_height;

    const auto room = [&](float x, float y, float z) { return room_at(solid, x, y, z, radius); };
    run(side_z_, [&](uint32_t cz) {
        for (uint32_t cx = 0u; cx < side_x_; ++cx) {
            const uint32_t cell = (cz * side_x_ + cx) * 2u;
            const float x = -half_x_ + (static_cast<float>(cx) + 0.5f) * cell_, z = -half_z_ + (static_cast<float>(cz) + 0.5f) * cell_;
            const float ground = sample_terrain_exact(terrain, x, z);
            if (afloat) {
                if (ground < water - deep) {
                    const uint8_t t = room(x, water, z);
                    if (t != 255u) { height_[cell] = water; tight_[cell] = t; }
                }
                continue;
            }
            const bool decks = !solid.WalkableEmpty();
            const float low = decks ? solid.SampleSupportHeight(terrain, x, z, ground + 0.3f, 1.0f) : ground; // paving, kerbs, ramps
            if (low > water - deep) {
                const uint8_t t = room(x, low, z);
                if (t != 255u) { height_[cell] = low; tight_[cell] = static_cast<uint8_t>(t + (low < water - 0.2f ? 2u : 0u)); }
            }
            if (!decks) continue;
            float deck = 0.0f;
            // A deck is looked for from above: the highest first one can stand on, at most 30 m over the ground
            for (float from = std::max(ground, water) + 30.0f; from > std::max(low, water - deep) + kDeckAbove; from -= 3.0f) {
                if (!solid.SampleWalkableSurface(x, z, from, 0.1f, deck)) continue;
                if (deck < std::max(low, water - deep) + kDeckAbove || deck < from - 3.1f) continue;
                const uint8_t t = room(x, deck, z);
                if (t == 255u) continue;
                height_[cell + 1u] = deck;
                tight_[cell + 1u] = t;
                if (low < water - deep) break; // over water it is the bridge that counts
            }
        }
    });
    Join(solid, run, {});
}

void VehicleRoads::BuildFrom(const TerrainData& terrain, const StaticCollider& solid, const std::vector<Vec3>& starts, float half, float cell, float radius,
                             float deep, const std::function<bool(float, float)>& open, const ForEach& run) {
    Clear();
    if (!terrain.valid() || half < 20.0f || starts.empty()) return;
    cell_ = std::max(cell, half / 256.0f);
    half_x_ = half_z_ = half;
    side_x_ = side_z_ = static_cast<uint32_t>(2.0f * half / cell_);
    const uint32_t nodes = side_x_ * side_z_ * 2u;
    height_.assign(nodes, kShut);
    joined_.assign(nodes, 0u);
    tight_.assign(nodes, 0u);
    // From cell to cell, always on the floor that goes on from the last one
    std::vector<uint32_t> ring;
    const auto put = [&](uint32_t at, float from) {
        const float x = -half_x_ + (static_cast<float>(at % side_x_) + 0.5f) * cell_, z = -half_z_ + (static_cast<float>(at / side_x_) + 0.5f) * cell_;
        const float y = solid.WalkableEmpty() ? sample_terrain_exact(terrain, x, z) : solid.SampleSupportHeight(terrain, x, z, from + 0.2f, 1.0f);
        if (std::fabs(y - from) > kSteep * cell_ * 1.4142f || y < terrain.water_height - deep || !open(x, z)) return;
        uint32_t node = at * 2u;
        for (uint32_t k = 0u; k < 2u; ++k) if (height_[at * 2u + k] > kShut && std::fabs(height_[at * 2u + k] - y) < kDeckAbove) return;
        if (height_[node] > kShut && height_[++node] > kShut) return;
        const uint8_t t = street_room_at(terrain, solid, x, y, z, radius);
        if (t == 255u) return;
        height_[node] = y;
        tight_[node] = t;
        ring.push_back(node);
    };
    for (const Vec3& s : starts) {
        const int x = static_cast<int>(std::floor((s.x + half_x_) / cell_)), z = static_cast<int>(std::floor((s.z + half_z_) / cell_));
        for (int k = 0; k < 9; ++k) {
            const int cx = x + k % 3 - 1, cz = z + k / 3 - 1;
            if (cx >= 0 && cz >= 0 && cx < static_cast<int>(side_x_) && cz < static_cast<int>(side_z_)) put(static_cast<uint32_t>(cz) * side_x_ + static_cast<uint32_t>(cx), s.y);
        }
    }
    for (size_t i = 0u; i < ring.size(); ++i) {
        const uint32_t cell_no = ring[i] / 2u;
        for (uint32_t way = 0u; way < 8u; way += 2u) {
            const int cx = static_cast<int>(cell_no % side_x_) + kDx[way], cz = static_cast<int>(cell_no / side_x_) + kDz[way];
            if (cx >= 0 && cz >= 0 && cx < static_cast<int>(side_x_) && cz < static_cast<int>(side_z_)) put(static_cast<uint32_t>(cz) * side_x_ + static_cast<uint32_t>(cx), height_[ring[i]]);
        }
    }
    // Between two cells: no kerb, low wall or gap that wheels do not get over, and as wide as the cells themselves
    const auto passable = [&](const Vec3& a, const Vec3& b) {
        if (std::fabs(b.y - a.y) > kRamp * std::hypot(b.x - a.x, b.z - a.z)) return false;
        const int steps = 2 * std::max(1, static_cast<int>(std::ceil(distance(a, b) / 0.5f)));
        float was = a.y;
        for (int k = 1; k <= steps; ++k) {
            const float t = static_cast<float>(k) / static_cast<float>(steps), x = lerp(a.x, b.x, t), z = lerp(a.z, b.z, t);
            const float y = solid.WalkableEmpty() ? sample_terrain_exact(terrain, x, z) : solid.SampleSupportHeight(terrain, x, z, was, 1.3f);
            if (std::fabs(y - was) > kKerb) return false;
            if (k * 2 == steps && street_room_at(terrain, solid, x, y, z, radius) == 255u) return false;
            was = y;
        }
        return std::fabs(was - b.y) <= kKerb;
    };
    Join(solid, run, passable);
}

void VehicleRoads::Join(const StaticCollider& solid, const ForEach& run, const std::function<bool(const Vec3&, const Vec3&)>& passable) {
    const uint32_t nodes = side_x_ * side_z_ * 2u;
    // Neighbours, from the lower number to the higher and back
    std::vector<uint8_t> half(nodes, 0u);
    run(side_z_, [&](uint32_t cz) {
        for (uint32_t cx = 0u; cx < side_x_; ++cx) {
            for (uint32_t k = 0u; k < 2u; ++k) {
                const uint32_t node = (cz * side_x_ + cx) * 2u + k;
                if (height_[node] <= kShut) continue;
                for (uint32_t way = 0u; way < 4u; ++way) {
                    const uint32_t o = Beside(node, way);
                    if (o == kNone) continue;
                    if (!solid.Empty()) {
                        const Vec3 a = Middle(node) + Vec3{ 0.0f, 0.95f, 0.0f }, b = Middle(o) + Vec3{ 0.0f, 0.95f, 0.0f };
                        float t = 0.0f;
                        Vec3 n{};
                        if (solid.RaycastSegment(a, b, t, n)) continue;
                    }
                    if (passable && !passable(Middle(node), Middle(o))) continue;
                    half[node] = static_cast<uint8_t>(half[node] | (1u << way));
                }
            }
        }
    });
    for (uint32_t node = 0u; node < nodes; ++node) {
        if (height_[node] > kShut) ++count_;
        for (uint32_t way = 0u; way < 4u; ++way) {
            if (((half[node] >> way) & 1u) == 0u) continue;
            const uint32_t o = Beside(node, way);
            if (Beside(o, way + 4u) != node) continue; // from there one gets onto another floor
            joined_[node] = static_cast<uint8_t>(joined_[node] | (1u << way));
            joined_[o] = static_cast<uint8_t>(joined_[o] | (1u << (way + 4u)));
        }
    }
}

uint32_t VehicleRoads::Beside(uint32_t node, uint32_t way) const {
    const uint32_t cell = node / 2u;
    const int x = static_cast<int>(cell % side_x_) + kDx[way], z = static_cast<int>(cell / side_x_) + kDz[way];
    if (x < 0 || z < 0 || x >= static_cast<int>(side_x_) || z >= static_cast<int>(side_z_)) return kNone;
    const uint32_t there = (static_cast<uint32_t>(z) * side_x_ + static_cast<uint32_t>(x)) * 2u;
    const float h = height_[node], run = cell_ * ((way & 1u) != 0u ? 1.4142f : 1.0f);
    const float d0 = std::fabs(height_[there] - h), d1 = std::fabs(height_[there + 1u] - h);
    const uint32_t best = d1 < d0 ? there + 1u : there;
    return std::min(d0, d1) <= kSteep * run ? best : kNone;
}

Vec3 VehicleRoads::Middle(uint32_t node) const {
    const uint32_t cell = node / 2u;
    return { -half_x_ + (static_cast<float>(cell % side_x_) + 0.5f) * cell_, height_[node], -half_z_ + (static_cast<float>(cell / side_x_) + 0.5f) * cell_ };
}

uint32_t VehicleRoads::Under(const Vec3& at) const {
    const int x = static_cast<int>(std::floor((at.x + half_x_) / cell_)), z = static_cast<int>(std::floor((at.z + half_z_) / cell_));
    if (x < 0 || z < 0 || x >= static_cast<int>(side_x_) || z >= static_cast<int>(side_z_)) return kNone;
    const uint32_t cell = (static_cast<uint32_t>(z) * side_x_ + static_cast<uint32_t>(x)) * 2u;
    const float d0 = std::fabs(height_[cell] - at.y), d1 = std::fabs(height_[cell + 1u] - at.y);
    if (std::min(d0, d1) > 4.5f) return kNone;
    return d1 < d0 ? cell + 1u : cell;
}

uint32_t VehicleRoads::Find(const Vec3& at, float reach) const {
    if (Empty()) return kNone;
    uint32_t best = Under(at);
    if (best != kNone && joined_[best] != 0u) return best;
    best = kNone;
    float least = reach * reach;
    const int n = static_cast<int>(std::ceil(reach / cell_));
    const int cx = static_cast<int>(std::floor((at.x + half_x_) / cell_)), cz = static_cast<int>(std::floor((at.z + half_z_) / cell_));
    for (int z = std::max(0, cz - n); z <= std::min(static_cast<int>(side_z_) - 1, cz + n); ++z) {
        for (int x = std::max(0, cx - n); x <= std::min(static_cast<int>(side_x_) - 1, cx + n); ++x) {
            for (uint32_t k = 0u; k < 2u; ++k) {
                const uint32_t node = (static_cast<uint32_t>(z) * side_x_ + static_cast<uint32_t>(x)) * 2u + k;
                if (height_[node] <= kShut || joined_[node] == 0u) continue;
                const Vec3 d = Middle(node) - at;
                const float far2 = d.x * d.x + d.z * d.z + 4.0f * d.y * d.y;
                if (far2 < least) { least = far2; best = node; }
            }
        }
    }
    return best;
}

int32_t VehicleRoads::AddGoal(const Vec3& to, float reach) {
    if (Empty() || ways_.size() >= 32u) return -1;
    // Not into a corner that nothing leads to: of the cells within reach the closest one that belongs to much ground
    std::vector<uint16_t> way(height_.size(), kNoWay);
    std::vector<uint32_t> ring[16]; // by cost, round and round
    std::vector<uint8_t> tried(height_.size(), 0u);
    for (int attempt = 0; attempt < 24; ++attempt) {
        uint32_t start = kNone;
        float least = reach * reach;
        const int n = static_cast<int>(std::ceil(reach / cell_));
        const int cx = static_cast<int>(std::floor((to.x + half_x_) / cell_)), cz = static_cast<int>(std::floor((to.z + half_z_) / cell_));
        for (int z = std::max(0, cz - n); z <= std::min(static_cast<int>(side_z_) - 1, cz + n); ++z) {
            for (int x = std::max(0, cx - n); x <= std::min(static_cast<int>(side_x_) - 1, cx + n); ++x) {
                for (uint32_t k = 0u; k < 2u; ++k) {
                    const uint32_t node = (static_cast<uint32_t>(z) * side_x_ + static_cast<uint32_t>(x)) * 2u + k;
                    if (height_[node] <= kShut || joined_[node] == 0u || tried[node] != 0u) continue;
                    const Vec3 d = Middle(node) - to;
                    const float far2 = d.x * d.x + d.z * d.z + 4.0f * d.y * d.y;
                    if (far2 < least) { least = far2; start = node; }
                }
            }
        }
        if (start == kNone) return -1;
        std::fill(way.begin(), way.end(), kNoWay);
        for (std::vector<uint32_t>& r : ring) r.clear();
        way[start] = 0u;
        ring[0].push_back(start);
        uint32_t cost = 0u, waiting = 1u, reached = 0u;
        while (waiting > 0u) {
            std::vector<uint32_t>& now = ring[cost & 15u];
            for (size_t i = 0u; i < now.size(); ++i) {
                const uint32_t node = now[i];
                --waiting;
                if (way[node] != cost) continue;
                ++reached;
                tried[node] = 1u;
                for (uint32_t d = 0u; d < 8u; ++d) {
                    if (((joined_[node] >> d) & 1u) == 0u) continue;
                    const uint32_t o = Beside(node, d);
                    const uint32_t c = cost + ((d & 1u) != 0u ? 3u : 2u) + std::min<uint32_t>(tight_[o], 5u) * 2u;
                    if (c >= way[o] || c >= kNoWay) continue;
                    way[o] = static_cast<uint16_t>(c);
                    ring[c & 15u].push_back(o);
                    ++waiting;
                }
            }
            now.clear();
            ++cost;
        }
        if (reached * 5u < count_) continue; // an island of a few cells
        ways_.push_back(way);
        goals_.push_back(Middle(start));
        return static_cast<int32_t>(ways_.size()) - 1;
    }
    return -1;
}

float VehicleRoads::Left(int32_t goal, const Vec3& at) const {
    if (goal < 0 || static_cast<size_t>(goal) >= ways_.size()) return -1.0f;
    const uint32_t node = Find(at, 14.0f);
    if (node == kNone || ways_[static_cast<size_t>(goal)][node] == kNoWay) return -1.0f;
    return static_cast<float>(ways_[static_cast<size_t>(goal)][node]) * 0.5f * cell_;
}

bool VehicleRoads::Straight(const Vec3& a, const Vec3& b) const {
    uint32_t node = Under(a);
    if (node == kNone) return false;
    const float dx = b.x - a.x, dz = b.z - a.z, d = std::hypot(dx, dz);
    const int steps = std::max(1, static_cast<int>(d / (0.45f * cell_)));
    for (int s = 1; s <= steps; ++s) {
        const float t = static_cast<float>(s) / static_cast<float>(steps);
        const Vec3 p{ a.x + dx * t, height_[node], a.z + dz * t };
        const uint32_t next = Under(p);
        if (next == node) continue;
        if (next == kNone) return false;
        bool beside = false;
        for (uint32_t way = 0u; way < 8u && !beside; ++way) beside = ((joined_[node] >> way) & 1u) != 0u && Beside(node, way) == next;
        if (!beside || (tight_[next] >= 3u && next / 2u != Under(b) / 2u)) return false;
        node = next;
    }
    return true;
}

bool VehicleRoads::Ahead(int32_t goal, const Vec3& at, float ahead, Vec3& out) const {
    if (goal < 0 || static_cast<size_t>(goal) >= ways_.size()) return false;
    const std::vector<uint16_t>& way = ways_[static_cast<size_t>(goal)];
    uint32_t node = Find(at, 14.0f);
    if (node == kNone || way[node] == kNoWay) return false;
    out = Middle(node);
    const bool inside = Under(at) == node;
    float gone = 0.0f;
    for (int k = 0; k < 24 && gone < ahead; ++k) {
        uint32_t best = kNone, least = way[node];
        for (uint32_t d = 0u; d < 8u; ++d) {
            if (((joined_[node] >> d) & 1u) == 0u) continue;
            const uint32_t o = Beside(node, d);
            if (way[o] < least) { least = way[o]; best = o; }
        }
        if (best == kNone) break;
        const Vec3 p = Middle(best);
        if (inside && k > 0 && !Straight(at, p)) break;
        gone += distance(Middle(node), p);
        node = best;
        out = p;
        if (!inside) break; // back onto the road first
    }
    return true;
}

} // namespace turncoat::sim

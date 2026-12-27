#include "tc_ground_shade.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <thread>

namespace turncoat::render {

namespace {

constexpr float kReach = 2.1f; // metres, as far as the rays of DX12 go on Operation Metro
constexpr uint32_t kAtlasWidth = 2048u;

bool Solid(const SubMesh& s) {
    return !s.leaves && !s.alpha_test && !s.alpha_blend && !s.is_decal_overlay && !s.is_optic_glass && !s.is_collision_proxy;
}

// What stands over each square of the ground: its lowest and highest point
struct Columns {
    int w = 0, h = 0;
    std::vector<float> low, high;
    void Add(int x, int z, float y) {
        if (x < 0 || z < 0 || x >= w || z >= h) return;
        const size_t i = static_cast<size_t>(z) * static_cast<size_t>(w) + static_cast<size_t>(x);
        low[i] = std::min(low[i], y);
        high[i] = std::max(high[i], y);
    }
};

void AddTriangle(Columns& c, const Vec3& a, const Vec3& b, const Vec3& d, float cell) {
    const float longest = std::max({ length(b - a), length(d - a), length(d - b) });
    const int steps = std::clamp(static_cast<int>(std::ceil(longest / (cell * 0.6f))), 1, 400);
    const float part = 1.0f / static_cast<float>(steps);
    for (int i = 0; i <= steps; ++i) {
        for (int k = 0; k <= steps - i; ++k) {
            const Vec3 p = a + (b - a) * (static_cast<float>(i) * part) + (d - a) * (static_cast<float>(k) * part);
            c.Add(static_cast<int>(std::floor(p.x / cell)), static_cast<int>(std::floor(p.z / cell)), std::max(p.y, 0.0f));
        }
    }
}

constexpr int kWays = 16, kSlopes = 16;

struct Ray {
    float x, z;
};

// How much of the light from above does not reach the middle of a square. The slopes are spread so that each brings the
// same light to level ground; what is d away counts 1 - (d / reach)^2
float ShutAt(const Columns& c, int x, int z, float cell, const std::array<Ray, kWays>& ways, const std::array<float, kSlopes>& rise) {
    float shut = 0.0f;
    for (const Ray& way : ways) {
        uint32_t open = (1u << kSlopes) - 1u;
        for (int s = 0; open != 0u && static_cast<float>(s) * cell < kReach; ++s) {
            const int cx = x + static_cast<int>(std::lround(way.x * static_cast<float>(s))), cz = z + static_cast<int>(std::lround(way.z * static_cast<float>(s)));
            if (cx < 0 || cz < 0 || cx >= c.w || cz >= c.h) break;
            const size_t i = static_cast<size_t>(cz) * static_cast<size_t>(c.w) + static_cast<size_t>(cx);
            const float low = c.low[i], high = c.high[i];
            if (low > high) continue;
            const float r = static_cast<float>(s) * cell;
            for (int k = 0; k < kSlopes; ++k) {
                const float slope = rise[static_cast<size_t>(k)];
                if ((open >> k & 1u) == 0u || (r + 0.5f * cell) * slope < low || (r - 0.5f * cell) * slope > high) continue;
                open &= ~(1u << k);
                const float y = std::clamp(r * slope, low, high);
                shut += std::max(0.0f, 1.0f - (r * r + y * y) / (kReach * kReach));
            }
        }
    }
    return shut / static_cast<float>(kWays * kSlopes);
}

} // namespace

bool BakeGroundShade(const LoadedMesh& mesh, GroundShadeMap& map, std::vector<uint8_t>& texels) {
    AABB box;
    for (const SubMesh& s : mesh.submeshes) {
        if (!Solid(s)) continue;
        for (size_t i = s.index_offset; i < static_cast<size_t>(s.index_offset) + s.index_count && i < mesh.indices.size(); ++i) {
            if (mesh.indices[i] < mesh.vertices.size()) box.expand(mesh.vertices[mesh.indices[i]].pos);
        }
    }
    if (!box.valid()) return false;
    const Vec3 size = box.max_pt - box.min_pt;
    const float longest = std::max(size.x, size.z);
    if (longest < 0.35f || longest > 16.0f || std::min(size.x, size.z) < 0.1f || size.y < 0.35f || box.min_pt.y > 1.2f) return false;

    // Things are modelled standing on height 0, some with feet that go into the ground; a few hang around their middle
    map.ground = box.min_pt.y < -0.25f * size.y ? box.min_pt.y : 0.0f;
    map.size = longest;
    const float margin = std::clamp((box.max_pt.y - map.ground) * 1.2f, 0.3f, 1.2f);
    map.cell = std::max(0.1f, (longest + 2.0f * margin) / 100.0f);
    map.min_x = box.min_pt.x - margin;
    map.min_z = box.min_pt.z - margin;
    Columns c;
    c.w = static_cast<int>(std::ceil((size.x + 2.0f * margin) / map.cell));
    c.h = static_cast<int>(std::ceil((size.z + 2.0f * margin) / map.cell));
    const size_t count = static_cast<size_t>(c.w) * static_cast<size_t>(c.h);
    c.low.assign(count, 1e9f);
    c.high.assign(count, -1e9f);
    const Vec3 corner{ map.min_x, map.ground, map.min_z };
    for (const SubMesh& s : mesh.submeshes) {
        if (!Solid(s)) continue;
        for (size_t i = s.index_offset; i + 2u < static_cast<size_t>(s.index_offset) + s.index_count + 0u && i + 2u < mesh.indices.size(); i += 3u) {
            const uint32_t a = mesh.indices[i], b = mesh.indices[i + 1u], d = mesh.indices[i + 2u];
            if (std::max({ a, b, d }) >= mesh.vertices.size()) continue;
            AddTriangle(c, mesh.vertices[a].pos - corner, mesh.vertices[b].pos - corner, mesh.vertices[d].pos - corner, map.cell);
        }
    }

    std::array<Ray, kWays> ways{};
    for (int k = 0; k < kWays; ++k) {
        const float turn = (static_cast<float>(k) + 0.5f) * 6.2831853f / static_cast<float>(kWays);
        ways[static_cast<size_t>(k)] = { std::cos(turn), std::sin(turn) };
    }
    std::array<float, kSlopes> rise{};
    for (int k = 0; k < kSlopes; ++k) {
        const float u = (static_cast<float>(k) + 0.5f) / static_cast<float>(kSlopes);
        rise[static_cast<size_t>(k)] = std::sqrt(u / (1.0f - u));
    }
    std::vector<float> shut(count, -1.0f); // below 0 = the thing itself stands there
    float most = 0.0f;
    for (int z = 0; z < c.h; ++z) {
        for (int x = 0; x < c.w; ++x) {
            const size_t i = static_cast<size_t>(z) * static_cast<size_t>(c.w) + static_cast<size_t>(x);
            if (c.low[i] < 0.06f) continue;
            shut[i] = ShutAt(c, x, z, map.cell, ways, rise);
            most = std::max(most, shut[i]);
        }
    }
    if (most < 0.12f) return false;

    // Where the thing stands the shade of the ground next to it goes on
    for (bool left = true; left;) {
        left = false;
        bool grew = false;
        std::vector<float> next = shut;
        for (int z = 0; z < c.h; ++z) {
            for (int x = 0; x < c.w; ++x) {
                const size_t i = static_cast<size_t>(z) * static_cast<size_t>(c.w) + static_cast<size_t>(x);
                if (shut[i] >= 0.0f) continue;
                float around = -1.0f;
                for (int dz = -1; dz <= 1; ++dz) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        if (x + dx < 0 || z + dz < 0 || x + dx >= c.w || z + dz >= c.h) continue;
                        around = std::max(around, shut[static_cast<size_t>(z + dz) * static_cast<size_t>(c.w) + static_cast<size_t>(x + dx)]);
                    }
                }
                next[i] = around;
                if (around < 0.0f) left = true; else grew = true;
            }
        }
        shut.swap(next);
        if (!grew) break;
    }

    texels.resize(count * 2u);
    for (int z = 0; z < c.h; ++z) {
        for (int x = 0; x < c.w; ++x) {
            float sum = 0.0f, weight = 0.0f;
            for (int dz = -1; dz <= 1; ++dz) {
                for (int dx = -1; dx <= 1; ++dx) {
                    if (x + dx < 0 || z + dz < 0 || x + dx >= c.w || z + dz >= c.h) continue;
                    const float w = (dx == 0 ? 2.0f : 1.0f) * (dz == 0 ? 2.0f : 1.0f);
                    sum += w * std::max(0.0f, shut[static_cast<size_t>(z + dz) * static_cast<size_t>(c.w) + static_cast<size_t>(x + dx)]);
                    weight += w;
                }
            }
            // Runs out before the map ends
            const float edge = static_cast<float>(std::min({ x, z, c.w - 1 - x, c.h - 1 - z })) * map.cell / (0.6f * margin);
            const float t = std::clamp(edge, 0.0f, 1.0f);
            const size_t i = static_cast<size_t>(z) * static_cast<size_t>(c.w) + static_cast<size_t>(x);
            texels[2u * i] = static_cast<uint8_t>(std::lround(255.0f * std::clamp(sum / weight, 0.0f, 1.0f) * t * t * (3.0f - 2.0f * t)));
            texels[2u * i + 1u] = static_cast<uint8_t>(std::lround(255.0f * std::clamp(c.low[i] / GroundShade::kHighest, 0.0f, 1.0f)));
        }
    }
    map.w = static_cast<uint32_t>(c.w);
    map.h = static_cast<uint32_t>(c.h);
    return true;
}

GroundShade BakeGroundShade(const LoadedLevel& level) {
    GroundShade out;
    out.map_of_mesh.assign(level.meshes.size(), -1);
    std::vector<uint32_t> placed;
    for (const StaticPlacement& p : level.static_placements) {
        const int32_t mesh = p.ShownMesh();
        if (p.collider_only || mesh < 0 || static_cast<size_t>(mesh) >= level.meshes.size() || out.map_of_mesh[static_cast<size_t>(mesh)] >= 0) continue;
        out.map_of_mesh[static_cast<size_t>(mesh)] = 0;
        placed.push_back(static_cast<uint32_t>(mesh));
    }
    std::fill(out.map_of_mesh.begin(), out.map_of_mesh.end(), -1);

    struct Made {
        GroundShadeMap map;
        std::vector<uint8_t> texels;
        bool good = false;
    };
    std::vector<Made> made(placed.size());
    std::atomic<size_t> next{ 0u };
    const auto work = [&] {
        for (size_t i = next++; i < placed.size(); i = next++) made[i].good = BakeGroundShade(level.meshes[placed[i]], made[i].map, made[i].texels);
    };
    std::vector<std::thread> helpers;
    for (uint32_t t = 1u; t < std::clamp(std::thread::hardware_concurrency(), 2u, 16u); ++t) helpers.emplace_back(work);
    work();
    for (std::thread& t : helpers) t.join();

    // Rows of maps of about the same height
    std::vector<size_t> order;
    for (size_t i = 0; i < made.size(); ++i) if (made[i].good) order.push_back(i);
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return made[a].map.h > made[b].map.h; });
    uint32_t x = 0u, y = 0u, row = 0u;
    for (const size_t i : order) {
        GroundShadeMap& m = made[i].map;
        if (x + m.w > kAtlasWidth) {
            x = 0u;
            y += row;
            row = 0u;
        }
        m.x = x;
        m.y = y;
        x += m.w;
        row = std::max(row, m.h);
    }
    if (order.empty()) return out;
    out.width = kAtlasWidth;
    out.height = y + row;
    out.texels.assign(static_cast<size_t>(out.width) * out.height * 2u, uint8_t{ 0 });
    for (const size_t i : order) {
        const Made& m = made[i];
        for (uint32_t r = 0u; r < m.map.h; ++r) {
            std::copy_n(m.texels.begin() + static_cast<ptrdiff_t>(r) * m.map.w * 2, m.map.w * 2u, out.texels.begin() + (static_cast<ptrdiff_t>(m.map.y + r) * out.width + m.map.x) * 2);
        }
        out.map_of_mesh[placed[i]] = static_cast<int32_t>(out.maps.size());
        out.maps.push_back(m.map);
    }
    return out;
}

} // namespace turncoat::render

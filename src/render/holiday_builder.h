#pragma once

// Tools for the things of holiday_shapes.cpp and holiday_tree.cpp: small pictures and meshes made in code, nothing from files.

#include "../core/types.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace turncoat::render::holiday {

inline float Hash01(int x, int y) {
    uint32_t h = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(y) * 668265263u;
    h = (h ^ (h >> 13u)) * 1274126177u;
    return static_cast<float>((h ^ (h >> 16u)) & 0xFFFFu) / 65535.0f;
}

// Smooth noise that goes on seamlessly after `cells` cells each way; u and v from 0 to 1
inline float Noise(float u, float v, int cells_u, int cells_v, int seed) {
    const float x = u * static_cast<float>(cells_u), y = v * static_cast<float>(cells_v);
    const int x0 = static_cast<int>(std::floor(x)), y0 = static_cast<int>(std::floor(y));
    const float fx = smoothstep(0.0f, 1.0f, x - static_cast<float>(x0)), fy = smoothstep(0.0f, 1.0f, y - static_cast<float>(y0));
    const auto at = [&](int i, int j) { return Hash01((i % cells_u + cells_u) % cells_u + seed * 131, (j % cells_v + cells_v) % cells_v + seed * 71); };
    return lerp(lerp(at(x0, y0), at(x0 + 1, y0), fx), lerp(at(x0, y0 + 1), at(x0 + 1, y0 + 1), fx), fy);
}

inline uint8_t Byte(float v) { return static_cast<uint8_t>(clamp_val(v, 0.0f, 1.0f) * 255.0f + 0.5f); }

// A square picture with its smaller copies
inline int32_t AddPicture(LoadedLevel& level, const char* name, uint32_t size, const std::function<Vec4(float, float)>& paint) {
    TextureData t;
    t.width = t.height = size;
    t.format = TextureFormat::RGBA8;
    t.name = name;
    std::vector<Vec4> now(static_cast<size_t>(size) * size);
    for (uint32_t y = 0u; y < size; ++y) {
        for (uint32_t x = 0u; x < size; ++x) {
            now[static_cast<size_t>(y) * size + x] = paint((static_cast<float>(x) + 0.5f) / static_cast<float>(size), (static_cast<float>(y) + 0.5f) / static_cast<float>(size));
        }
    }
    for (uint32_t s = size;; s /= 2u) {
        TextureMip m;
        m.width = m.height = s;
        m.row_pitch = s * 4u;
        m.slice_pitch = m.data_size = s * s * 4u;
        m.data_offset = static_cast<uint32_t>(t.data.size());
        t.mips.push_back(m);
        for (const Vec4& c : now) for (const float v : { c.x, c.y, c.z, c.w }) t.data.push_back(Byte(v));
        if (s == 1u) break;
        std::vector<Vec4> half(static_cast<size_t>(s / 2u) * (s / 2u));
        for (uint32_t y = 0u; y < s / 2u; ++y) {
            for (uint32_t x = 0u; x < s / 2u; ++x) {
                const size_t a = static_cast<size_t>(y) * 2u * s + x * 2u;
                half[static_cast<size_t>(y) * (s / 2u) + x] = (now[a] + now[a + 1u] + now[a + s] + now[a + s + 1u]) * 0.25f;
            }
        }
        now = std::move(half);
    }
    t.mip_count = static_cast<uint32_t>(t.mips.size());
    level.textures.push_back(std::move(t));
    return static_cast<int32_t>(level.textures.size()) - 1;
}

// The bumps of a surface as a picture of its normals; `height` in shares of the picture's width
inline int32_t AddBumps(LoadedLevel& level, const char* name, uint32_t size, const std::function<float(float, float)>& height) {
    const float d = 1.0f / static_cast<float>(size);
    return AddPicture(level, name, size, [&](float u, float v) {
        const Vec3 n = normalize({ (height(u - d, v) - height(u + d, v)) / (2.0f * d), (height(u, v - d) - height(u, v + d)) / (2.0f * d), 1.0f });
        return Vec4{ n.x * 0.5f + 0.5f, n.y * 0.5f + 0.5f, n.z * 0.5f + 0.5f, 1.0f };
    });
}

struct Cloth {
    const char* name;
    Vec4 color;
    int32_t picture, bumps;
    float rough;
    bool both_sides = false;
    float glow = 0.0f;
    MaterialClass kind = MaterialClass::CarcMatte;
    bool holes = false; // the picture says where there is nothing
};

// Builds one level of detail out of parts; the corners of a part that share a place share a normal
class Builder {
public:
    MeshLodLevel out;

    void Begin(const Cloth& c) {
        End();
        SubMesh s;
        s.index_offset = static_cast<uint32_t>(out.indices.size());
        s.material_id = static_cast<uint32_t>(out.submeshes.size());
        s.material_name = c.name;
        s.diffuse_tex_id = c.picture;
        s.normal_tex_id = c.bumps;
        s.base_color = c.color;
        s.roughness_scale = c.rough;
        s.glow = c.glow;
        s.material_class = c.kind;
        s.double_sided = c.both_sides;
        s.alpha_test = c.holes;
        s.skip_collision = true;
        out.submeshes.push_back(s);
        first_ = static_cast<uint32_t>(out.vertices.size());
    }
    uint32_t Corner(const Vec3& p, float u, float v) {
        out.vertices.push_back({ p, {}, { u, v } });
        return static_cast<uint32_t>(out.vertices.size()) - 1u;
    }
    // Seen from where a, b, c go round clockwise
    void Face(uint32_t a, uint32_t b, uint32_t c) {
        const Vec3 &pa = out.vertices[a].pos, &pb = out.vertices[b].pos, &pc = out.vertices[c].pos;
        if (length_sq(cross(pb - pa, pc - pa)) < 1e-14f) return;
        for (const uint32_t i : { a, b, c }) out.indices.push_back(i);
    }
    // Rings of corners, going round clockwise when seen from where the way along them leads; outside is outside
    using Ring = std::vector<Vec3>;
    void Skin(const std::vector<Ring>& rings, float tiles_around, float tiles_along) {
        std::vector<uint32_t> before, now;
        for (size_t k = 0u; k < rings.size(); ++k) {
            now.clear();
            const size_t n = rings[k].size();
            for (size_t i = 0u; i <= n; ++i) {
                now.push_back(Corner(rings[k][i % n], tiles_around * static_cast<float>(i) / static_cast<float>(n), tiles_along * static_cast<float>(k) / static_cast<float>(rings.size() - 1u)));
            }
            for (size_t i = 0u; k > 0u && i < n; ++i) {
                Face(before[i], now[i + 1u], now[i]);
                Face(before[i], before[i + 1u], now[i + 1u]);
            }
            before = now;
        }
    }
    // What has been built since Begin gets its normals; a part ends here for them
    void Smooth() {
        std::map<std::tuple<int, int, int>, Vec3> sum;
        const auto key = [](const Vec3& p) { return std::make_tuple(static_cast<int>(std::lround(p.x * 5000.0f)), static_cast<int>(std::lround(p.y * 5000.0f)), static_cast<int>(std::lround(p.z * 5000.0f))); };
        for (size_t t = smoothed_; t + 2u < out.indices.size(); t += 3u) {
            const Vec3 &a = out.vertices[out.indices[t]].pos, &b = out.vertices[out.indices[t + 1u]].pos, &c = out.vertices[out.indices[t + 2u]].pos;
            const Vec3 n = cross(b - a, c - a);
            for (const Vec3* p : { &a, &b, &c }) sum[key(*p)] += n;
        }
        for (size_t i = first_; i < out.vertices.size(); ++i) {
            const auto it = sum.find(key(out.vertices[i].pos));
            if (it != sum.end()) out.vertices[i].normal = normalize(it->second);
        }
        first_ = static_cast<uint32_t>(out.vertices.size());
        smoothed_ = out.indices.size();
    }
    MeshLodLevel Take() {
        End();
        first_ = 0u;
        smoothed_ = 0u;
        return std::move(out);
    }

private:
    uint32_t first_ = 0u;
    size_t smoothed_ = 0u;

    void End() {
        Smooth();
        if (!out.submeshes.empty()) out.submeshes.back().index_count = static_cast<uint32_t>(out.indices.size()) - out.submeshes.back().index_offset;
    }
};

inline int32_t AddMesh(LoadedLevel& level, const std::string& name, std::vector<MeshLodLevel> levels) {
    if (levels.empty() || !levels[0].valid()) return -1;
    LoadedMesh m;
    m.name = name;
    m.vertices = std::move(levels[0].vertices);
    m.indices = std::move(levels[0].indices);
    m.submeshes = std::move(levels[0].submeshes);
    for (size_t i = 1u; i < levels.size(); ++i) m.extra_lods.push_back(std::move(levels[i]));
    for (const MeshVertex& v : m.vertices) m.bounds.expand(v.pos);
    level.meshes.push_back(std::move(m));
    return static_cast<int32_t>(level.meshes.size()) - 1;
}

// A ball of wool, its lumps a little bigger than a ball
inline void Bobble(Builder& b, const Vec3& at, float radius, int around, float lumps) {
    std::vector<Builder::Ring> rings;
    const int up = std::max(3, around / 2);
    for (int k = 0; k <= up; ++k) {
        const float lat = kPi * (static_cast<float>(k) / static_cast<float>(up) - 0.5f);
        Builder::Ring r;
        for (int i = 0; i < around; ++i) {
            const float a = 2.0f * kPi * static_cast<float>(i) / static_cast<float>(around);
            const float bump = k == 0 || k == up ? 1.0f : 1.0f + lumps * (Hash01(i * 7 + k * 13, k + 5) - 0.5f);
            r.push_back(at + Vec3{ std::cos(lat) * std::sin(a), std::sin(lat), std::cos(lat) * std::cos(a) } * (radius * bump));
        }
        rings.push_back(std::move(r));
    }
    b.Skin(rings, 2.0f, 1.0f);
    b.Smooth();
}

} // namespace turncoat::render::holiday

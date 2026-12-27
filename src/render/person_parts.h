#pragma once

// A soldier's outfit cut into rigid parts for the ray-traced scene. Skinning everybody and fitting his shape anew in every picture would cost far more
// than a shadow is worth: this way the shapes are built once, and a picture only says where the parts are.

#include "../core/types.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

namespace turncoat::render {

struct PersonPart {
    uint32_t bone = 0u;             // of the mesh: what moves the part
    std::vector<uint32_t> indices;  // its triangles
    std::vector<uint32_t> from;     // which triangle of the mesh each of them is
};

// One part for every bone that moves a good piece of the mesh; triangles at a joint belong to both sides of it, so that a bent arm shows no gap.
inline std::vector<PersonPart> CutIntoParts(const std::vector<MeshVertex>& vertices, const std::vector<uint32_t>& indices,
                                            const std::vector<SkinVertexData>& skin, size_t most_parts = 18u, float least_share = 0.012f) {
    std::vector<PersonPart> parts;
    const size_t triangles = indices.size() / 3u;
    if (triangles == 0u || skin.size() != vertices.size()) return parts;

    struct Pull { uint8_t bone = 0u; float weight = 0.0f; };
    struct Triangle { std::array<Pull, 6> pulls{}; Vec3 middle; float area = 0.0f; };
    std::vector<Triangle> all(triangles);
    std::array<float, 256> area{};
    float whole = 0.0f;
    for (size_t t = 0u; t < triangles; ++t) {
        Triangle& tri = all[t];
        std::array<Pull, 12> sum{};
        size_t used = 0u;
        for (size_t k = 0u; k < 3u; ++k) {
            const uint32_t v = indices[t * 3u + k];
            if (v >= vertices.size()) return {};
            for (size_t w = 0u; w < 4u; ++w) {
                if (skin[v].bone_weights[w] == 0u) continue;
                const uint8_t bone = skin[v].bone_indices[w];
                size_t at = 0u;
                while (at < used && sum[at].bone != bone) ++at;
                if (at == used) sum[used++].bone = bone;
                sum[at].weight += static_cast<float>(skin[v].bone_weights[w]) / 765.0f;
            }
        }
        std::sort(sum.begin(), sum.begin() + static_cast<std::ptrdiff_t>(used), [](const Pull& a, const Pull& b) { return a.weight > b.weight || (a.weight == b.weight && a.bone < b.bone); });
        for (size_t k = 0u; k < tri.pulls.size() && k < used; ++k) tri.pulls[k] = sum[k];
        const Vec3 &a = vertices[indices[t * 3u]].pos, &b = vertices[indices[t * 3u + 1u]].pos, &c = vertices[indices[t * 3u + 2u]].pos;
        tri.middle = (a + b + c) * (1.0f / 3.0f);
        tri.area = 0.5f * length(cross(b - a, c - a));
        whole += tri.area;
    }

    // Bones that move little hand their triangles on to the next best one
    std::array<bool, 256> kept{};
    std::array<Vec3, 256> centre{};
    std::vector<uint8_t> owner(triangles);
    kept.fill(true);
    const auto best_of = [&](const Triangle& tri) -> int {
        for (const Pull& p : tri.pulls) {
            if (p.weight > 0.0f && kept[p.bone]) return p.bone;
        }
        return -1;
    };
    for (;;) {
        area.fill(0.0f);
        centre.fill({});
        for (const Triangle& tri : all) {
            if (const int b = best_of(tri); b >= 0) {
                area[static_cast<size_t>(b)] += tri.area;
                centre[static_cast<size_t>(b)] += tri.middle * tri.area;
            }
        }
        size_t count = 0u, smallest = 256u;
        for (size_t b = 0u; b < 256u; ++b) {
            if (area[b] <= 0.0f) { kept[b] = false; continue; }
            ++count;
            centre[b] = centre[b] * (1.0f / area[b]);
            if (smallest == 256u || area[b] < area[smallest]) smallest = b;
        }
        if (count <= 1u || (count <= most_parts && area[smallest] >= least_share * whole)) break;
        kept[smallest] = false;
    }

    std::array<int, 256> part_of{};
    part_of.fill(-1);
    for (size_t b = 0u; b < 256u; ++b) {
        if (!kept[b]) continue;
        part_of[b] = static_cast<int>(parts.size());
        parts.push_back({ static_cast<uint32_t>(b), {}, {} });
    }
    if (parts.empty()) return parts;
    const auto add = [&](int bone, size_t t) {
        PersonPart& p = parts[static_cast<size_t>(part_of[static_cast<size_t>(bone)])];
        for (size_t k = 0u; k < 3u; ++k) p.indices.push_back(indices[t * 3u + k]);
        p.from.push_back(static_cast<uint32_t>(t));
    };
    for (size_t t = 0u; t < triangles; ++t) {
        const Triangle& tri = all[t];
        int first = -1;
        for (const Pull& p : tri.pulls) {
            if (p.weight <= 0.0f || !kept[p.bone]) continue;
            if (first < 0) {
                first = p.bone;
                add(first, t);
            } else {
                if (p.weight >= 0.35f) add(p.bone, t);
                break;
            }
        }
        if (first >= 0) continue;
        float nearest = 1.0e9f; // moved only by bones that own no part: fingers beyond the knuckles
        for (const PersonPart& p : parts) {
            const float d2 = distance_sq(centre[p.bone], tri.middle);
            if (d2 < nearest) { nearest = d2; first = static_cast<int>(p.bone); }
        }
        if (first >= 0) add(first, t);
    }
    return parts;
}

} // namespace turncoat::render

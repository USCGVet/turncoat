#include "shot_world.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <thread>

namespace turncoat::sim {

namespace {

struct Box {
    Vec3 lo = {1e30f, 1e30f, 1e30f};
    Vec3 hi = {-1e30f, -1e30f, -1e30f};

    void add(const Vec3& p) {
        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
        hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
    }
    template <typename B>
    void merge(const B& b) { add(b.lo); add(b.hi); }
    float area() const {
        const Vec3 d = hi - lo;
        return (d.x < 0.0f) ? 0.0f : d.x * d.y + d.y * d.z + d.z * d.x;
    }
};

float axis(const Vec3& v, int a) { return a == 0 ? v.x : (a == 1 ? v.y : v.z); }

bool has_word(const std::string& name, const char* word) {
    return std::search(name.begin(), name.end(), word, word + std::char_traits<char>::length(word), [](char a, char b) {
        return (a >= 'A' && a <= 'Z' ? static_cast<char>(a + 32) : a) == b;
    }) != name.end();
}

// What a surface is made of, judged by the name of its texture; false when the name does not tell
bool surface_of_texture(const std::string& name, TcSurface& out) {
    struct Token { const char* text; TcSurface surface; };
    static constexpr Token kTokens[] = {
        {"glass", TcSurface::Glass}, {"window", TcSurface::Glass}, {"tile", TcSurface::Tile}, {"brick", TcSurface::Brick},
        {"plank", TcSurface::Wood}, {"wood", TcSurface::Wood}, {"metal", TcSurface::Metal}, {"steel", TcSurface::Metal},
        {"rust", TcSurface::Metal}, {"iron", TcSurface::Metal}, {"grate", TcSurface::MetalGrate}, {"vent", TcSurface::MetalThin},
        {"plaster", TcSurface::Plaster}, {"concrete", TcSurface::Concrete}, {"asphalt", TcSurface::Asphalt}, {"road", TcSurface::Asphalt},
        {"cobble", TcSurface::Stone}, {"marble", TcSurface::Stone}, {"stone", TcSurface::Stone}, {"statue", TcSurface::Stone},
        {"cardboard", TcSurface::Paper}, {"paper", TcSurface::Paper}, {"poster", TcSurface::Paper}, {"cloth", TcSurface::Cloth},
        {"fabric", TcSurface::Cloth}, {"rubber", TcSurface::Rubber}, {"plastic", TcSurface::Plastic}, {"gravel", TcSurface::Gravel},
        {"sand", TcSurface::Sand}, {"grass", TcSurface::Grass}, {"dirt", TcSurface::Dirt}, {"mud", TcSurface::Dirt},
        {"ground", TcSurface::Dirt}, {"bark", TcSurface::Wood}, {"tree", TcSurface::Wood}
    };
    const size_t slash = name.find_last_of('/');
    const std::string last = slash == std::string::npos ? name : name.substr(slash + 1u);
    for (const Token& t : kTokens) {
        if (!has_word(last, t.text)) continue;
        out = t.surface;
        return true;
    }
    return false;
}

bool is_plant(const std::string& name) {
    static constexpr const char* kWords[] = {"tree", "bush", "vine", "leaf", "leaves", "foliage", "grass", "waterlily", "hedge", "ivy", "plant_", "flower"};
    for (const char* w : kWords) if (has_word(name, w)) return true;
    return false;
}

// 1/x that never divides by zero
float safe_inv(float d) { return 1.0f / (std::fabs(d) > 1e-12f ? d : (d < 0.0f ? -1e-12f : 1e-12f)); }

// Entry of the ray into a box, or a value above `max_t` when it misses
float enter_box(const Vec3& lo, const Vec3& hi, const Vec3& o, const Vec3& inv, float max_t) {
    const float x0 = (lo.x - o.x) * inv.x, x1 = (hi.x - o.x) * inv.x;
    const float y0 = (lo.y - o.y) * inv.y, y1 = (hi.y - o.y) * inv.y;
    const float z0 = (lo.z - o.z) * inv.z, z1 = (hi.z - o.z) * inv.z;
    const float in = std::max({std::min(x0, x1), std::min(y0, y1), std::min(z0, z1), 0.0f});
    const float out = std::min({std::max(x0, x1), std::max(y0, y1), std::max(z0, z1), max_t});
    return in <= out ? in : 1e30f;
}

} // namespace

template <typename B>
void ShotWorld::BuildTree(std::vector<Node>& nodes, std::vector<uint32_t>& order, const std::vector<B>& boxes, uint32_t leaf_size) {
    nodes.clear();
    order.resize(boxes.size());
    for (uint32_t i = 0u; i < order.size(); ++i) order[i] = i;
    if (boxes.empty()) return;
    nodes.reserve(boxes.size() * 2u / leaf_size + 2u);
    nodes.push_back({});
    struct Job { uint32_t node, first, count; };
    std::vector<Job> jobs{{0u, 0u, static_cast<uint32_t>(boxes.size())}};
    while (!jobs.empty()) {
        const Job j = jobs.back();
        jobs.pop_back();
        Box all, centers;
        for (uint32_t i = j.first; i < j.first + j.count; ++i) {
            all.merge(boxes[order[i]]);
            centers.add((boxes[order[i]].lo + boxes[order[i]].hi) * 0.5f);
        }
        nodes[j.node].lo = all.lo;
        nodes[j.node].hi = all.hi;

        // Split where the two halves have the smallest surface (16 candidate planes per axis)
        constexpr int kBins = 16;
        int best_axis = -1, best_bin = 0;
        float best_cost = 1e30f;
        if (j.count > leaf_size) {
            for (int a = 0; a < 3; ++a) {
                const float lo = axis(centers.lo, a), span = axis(centers.hi, a) - lo;
                if (span < 1e-6f) continue;
                Box bin_box[kBins];
                uint32_t bin_n[kBins] = {};
                for (uint32_t i = j.first; i < j.first + j.count; ++i) {
                    const B& b = boxes[order[i]];
                    const int k = std::min(kBins - 1, static_cast<int>((axis((b.lo + b.hi) * 0.5f, a) - lo) / span * kBins));
                    bin_box[k].merge(b);
                    ++bin_n[k];
                }
                float right_area[kBins];
                uint32_t right_n[kBins];
                Box acc;
                uint32_t n = 0u;
                for (int k = kBins - 1; k > 0; --k) {
                    if (bin_n[k]) acc.merge(bin_box[k]);
                    n += bin_n[k];
                    right_area[k] = acc.area();
                    right_n[k] = n;
                }
                acc = Box{};
                n = 0u;
                for (int k = 0; k + 1 < kBins; ++k) {
                    if (bin_n[k]) acc.merge(bin_box[k]);
                    n += bin_n[k];
                    if (n == 0u || right_n[k + 1] == 0u) continue;
                    const float cost = acc.area() * static_cast<float>(n) + right_area[k + 1] * static_cast<float>(right_n[k + 1]);
                    if (cost < best_cost) { best_cost = cost; best_axis = a; best_bin = k; }
                }
            }
        }
        uint32_t mid = j.first;
        if (best_axis >= 0) {
            const float lo = axis(centers.lo, best_axis), span = axis(centers.hi, best_axis) - lo;
            mid = static_cast<uint32_t>(std::partition(order.begin() + j.first, order.begin() + j.first + j.count, [&](uint32_t i) {
                const B& b = boxes[i];
                return std::min(kBins - 1, static_cast<int>((axis((b.lo + b.hi) * 0.5f, best_axis) - lo) / span * kBins)) <= best_bin;
            }) - order.begin());
        }
        if (mid == j.first || mid == j.first + j.count) {
            if (j.count > leaf_size * 4u) mid = j.first + j.count / 2u; // everything in one spot
            else {
                nodes[j.node].first = j.first;
                nodes[j.node].count = j.count;
                continue;
            }
        }
        const uint32_t child = static_cast<uint32_t>(nodes.size());
        nodes[j.node].first = child;
        nodes[j.node].count = 0u;
        nodes.push_back({});
        nodes.push_back({});
        jobs.push_back({child, j.first, mid - j.first});
        jobs.push_back({child + 1u, mid, j.first + j.count - mid});
    }
}

void ShotWorld::Instance::Stand(const Mat4& world, const Vec3& box_lo, const Vec3& box_hi) {
    const Mat4 back = world.inverse();
    for (int r = 0; r < 4; ++r) for (int c = 0; c < 3; ++c) inv[r][c] = back.m[r][c];
    Box b;
    for (int k = 0; k < 8; ++k) {
        b.add(world.transform_point({(k & 1) ? box_hi.x : box_lo.x, (k & 2) ? box_hi.y : box_lo.y, (k & 4) ? box_hi.z : box_lo.z}));
    }
    lo = b.lo;
    hi = b.hi;
}

void ShotWorld::Clear() {
    shapes_.clear();
    instances_.clear();
    instance_of_.clear();
    order_.clear();
    top_.clear();
    hidden_.clear();
}

void ShotWorld::Build(const LoadedLevel& level) {
    Clear();
    hidden_ = InitialPieceMasks(level);
    instance_of_.assign(level.static_placements.size(), -1);

    // One shape per mesh and kind of object
    std::map<std::pair<int32_t, int32_t>, uint32_t> shape_ids;
    std::vector<std::pair<int32_t, int32_t>> sources;
    for (uint32_t pi = 0u; pi < level.static_placements.size(); ++pi) {
        const StaticPlacement& sp = level.static_placements[pi];
        if (sp.mesh_id < 0 || static_cast<size_t>(sp.mesh_id) >= level.meshes.size()) continue;
        const LoadedMesh& m = level.meshes[static_cast<size_t>(sp.mesh_id)];
        if (!m.valid() || !m.bounds.valid() || has_word(m.name, "water") ) continue;
        const Vec3 rx = sp.transform.right_axis(), ry = sp.transform.up_axis(), rz = sp.transform.forward_axis();
        if (std::fabs(dot(cross(rx, ry), rz)) < 1e-9f) continue;
        const auto [it, fresh] = shape_ids.try_emplace({sp.mesh_id, sp.destruct_type}, static_cast<uint32_t>(sources.size()));
        if (fresh) sources.push_back(it->first);
        Instance in;
        in.Stand(sp.transform, m.bounds.min_pt, m.bounds.max_pt);
        in.shape = it->second;
        in.placement = pi;
        instance_of_[pi] = static_cast<int32_t>(instances_.size());
        instances_.push_back(in);
    }

    shapes_.resize(sources.size());
    const auto build_shape = [&](size_t si) {
        const LoadedMesh& m = level.meshes[static_cast<size_t>(sources[si].first)];
        const DestructType* type = sources[si].second >= 0 ? &level.destruction.types[static_cast<size_t>(sources[si].second)] : nullptr;
        const bool plant = is_plant(m.name);
        Shape& s = shapes_[si];
        std::vector<Tri> tris;
        std::vector<Box> boxes;
        for (size_t smi = 0u; smi < m.submeshes.size(); ++smi) {
            const SubMesh& sm = m.submeshes[smi];
            if (sm.is_decal_overlay || sm.skip_collision || sm.is_collision_proxy || (sm.alpha_test && plant)) continue;
            TcSurface looks = TcSurface::Concrete;
            const bool known = (sm.diffuse_tex_id >= 0 && static_cast<size_t>(sm.diffuse_tex_id) < level.textures.size() &&
                                surface_of_texture(level.textures[static_cast<size_t>(sm.diffuse_tex_id)].name, looks)) ||
                               surface_of_texture(sm.material_name, looks) || surface_of_texture(m.name, looks);
            const size_t end = std::min<size_t>(static_cast<size_t>(sm.index_offset) + sm.index_count, m.indices.size());
            for (size_t i = sm.index_offset; i + 2u < end; i += 3u) {
                const MeshVertex& a = m.vertices[m.indices[i]];
                const MeshVertex& b = m.vertices[m.indices[i + 1u]];
                const MeshVertex& c = m.vertices[m.indices[i + 2u]];
                Tri t;
                t.v0 = a.pos;
                t.e1 = b.pos - a.pos;
                t.e2 = c.pos - a.pos;
                if (length_sq(cross(t.e1, t.e2)) < 1e-12f) continue;
                t.piece = static_cast<uint8_t>(DecodePieceTag(a.tangent.w));
                bool glass = sm.alpha_blend || (sm.alpha_test && !plant);
                TcSurface surface = glass && !known ? TcSurface::Glass : looks;
                if (type) {
                    const uint8_t part = type->piece_part[t.piece];
                    const DestructPart& p = type->parts[part == 0xFFu ? 0u : part];
                    t.material = p.states[part == 0xFFu ? 0u : type->piece_state[t.piece]].material;
                    const DestructMaterial& dm = level.destruction.materials[t.material];
                    glass = glass || dm.see_through;
                    // The physics material knows better than a name, unless it is plain concrete under tiles or doors
                    if (dm.surface != TcSurface::Concrete || !known) surface = dm.surface;
                }
                t.surface = static_cast<uint8_t>(surface) | (glass ? 0x80u : 0u);
                Box bx;
                bx.add(a.pos);
                bx.add(b.pos);
                bx.add(c.pos);
                tris.push_back(t);
                boxes.push_back(bx);
            }
        }
        std::vector<uint32_t> order;
        BuildTree(s.nodes, order, boxes, 4u);
        s.tris.reserve(tris.size());
        for (uint32_t i : order) s.tris.push_back(tris[i]);
    };
    const size_t threads = std::clamp<size_t>(std::thread::hardware_concurrency(), 1u, 16u);
    std::vector<std::thread> workers;
    for (size_t w = 0u; w < threads; ++w) {
        workers.emplace_back([&, w] { for (size_t si = w; si < sources.size(); si += threads) build_shape(si); });
    }
    for (std::thread& t : workers) t.join();

    // The tree makes room for objects that move wherever they may get to
    std::vector<std::pair<size_t, Instance>> at_first;
    for (const LevelSequence& s : level.sequences) {
        if (s.scenery) continue;
        for (const LevelMove& m : s.moves) {
            if (!Has(m.placement)) continue;
            Instance& in = instances_[static_cast<size_t>(instance_of_[m.placement])];
            at_first.push_back({static_cast<size_t>(instance_of_[m.placement]), in});
            const StaticPlacement& sp = level.static_placements[m.placement];
            const AABB& bounds = level.meshes[static_cast<size_t>(sp.mesh_id)].bounds;
            Box all;
            s.EachMoment([&](float t) {
                in.Stand(sp.transform * m.At(t), bounds.min_pt, bounds.max_pt);
                all.merge(in);
            });
            in.lo = all.lo - Vec3{0.05f, 0.05f, 0.05f};
            in.hi = all.hi + Vec3{0.05f, 0.05f, 0.05f};
        }
    }
    BuildTree(top_, order_, instances_, 4u);
    for (auto it = at_first.rbegin(); it != at_first.rend(); ++it) instances_[it->first] = it->second;
}

void ShotWorld::MovePlacement(uint32_t placement, const Mat4& world) {
    if (!Has(placement)) return;
    Instance& in = instances_[static_cast<size_t>(instance_of_[placement])];
    const Shape& s = shapes_[in.shape];
    if (!s.nodes.empty()) in.Stand(world, s.nodes[0].lo, s.nodes[0].hi);
}

size_t ShotWorld::TriangleCount() const {
    size_t n = 0u;
    for (const Shape& s : shapes_) n += s.tris.size();
    return n;
}

Vec3 ShotWorld::ToObject(uint32_t placement, const Vec3& p) const {
    if (!Has(placement)) return p;
    const auto& m = instances_[static_cast<size_t>(instance_of_[placement])].inv;
    return {p.x * m[0][0] + p.y * m[1][0] + p.z * m[2][0] + m[3][0], p.x * m[0][1] + p.y * m[1][1] + p.z * m[2][1] + m[3][1],
            p.x * m[0][2] + p.y * m[1][2] + p.z * m[2][2] + m[3][2]};
}

bool ShotWorld::Raycast(const Vec3& a, const Vec3& b, ShotHit& hit, uint32_t ignore, bool through_glass) const {
    if (top_.empty()) return false;
    const Vec3 dir = b - a;
    const Vec3 inv = {safe_inv(dir.x), safe_inv(dir.y), safe_inv(dir.z)};
    float best = 1.0f;
    const Tri* best_tri = nullptr;
    const Instance* best_inst = nullptr;

    uint32_t stack[64];
    int sp = 0;
    stack[sp++] = 0u;
    while (sp > 0) {
        const Node& n = top_[stack[--sp]];
        if (enter_box(n.lo, n.hi, a, inv, best) > best) continue;
        if (n.count == 0u) {
            const float d0 = enter_box(top_[n.first].lo, top_[n.first].hi, a, inv, best);
            const float d1 = enter_box(top_[n.first + 1u].lo, top_[n.first + 1u].hi, a, inv, best);
            if (sp <= 62) {
                const bool swap = d1 < d0;
                stack[sp++] = n.first + (swap ? 0u : 1u);
                stack[sp++] = n.first + (swap ? 1u : 0u);
            }
            continue;
        }
        for (uint32_t i = n.first; i < n.first + n.count; ++i) {
            const Instance& in = instances_[order_[i]];
            const uint64_t gone = hidden_[in.placement];
            if (gone == kAllPiecesHidden || in.placement == ignore || enter_box(in.lo, in.hi, a, inv, best) > best) continue;
            const Shape& s = shapes_[in.shape];
            if (s.nodes.empty()) continue;
            const auto& m = in.inv;
            const Vec3 o = {a.x * m[0][0] + a.y * m[1][0] + a.z * m[2][0] + m[3][0], a.x * m[0][1] + a.y * m[1][1] + a.z * m[2][1] + m[3][1],
                            a.x * m[0][2] + a.y * m[1][2] + a.z * m[2][2] + m[3][2]};
            const Vec3 d = {dir.x * m[0][0] + dir.y * m[1][0] + dir.z * m[2][0], dir.x * m[0][1] + dir.y * m[1][1] + dir.z * m[2][1],
                            dir.x * m[0][2] + dir.y * m[1][2] + dir.z * m[2][2]};
            const Vec3 di = {safe_inv(d.x), safe_inv(d.y), safe_inv(d.z)};
            uint32_t st[64];
            int sq = 0;
            st[sq++] = 0u;
            while (sq > 0) {
                const Node& q = s.nodes[st[--sq]];
                if (enter_box(q.lo, q.hi, o, di, best) > best) continue;
                if (q.count == 0u) {
                    const float d0 = enter_box(s.nodes[q.first].lo, s.nodes[q.first].hi, o, di, best);
                    const float d1 = enter_box(s.nodes[q.first + 1u].lo, s.nodes[q.first + 1u].hi, o, di, best);
                    if (sq <= 62) {
                        const bool swap = d1 < d0;
                        st[sq++] = q.first + (swap ? 0u : 1u);
                        st[sq++] = q.first + (swap ? 1u : 0u);
                    }
                    continue;
                }
                for (uint32_t k = q.first; k < q.first + q.count; ++k) {
                    const Tri& t = s.tris[k];
                    if (((gone >> t.piece) & 1ull) != 0ull || (through_glass && (t.surface & 0x80u) != 0u)) continue;
                    const Vec3 pv = cross(d, t.e2);
                    const float det = dot(t.e1, pv);
                    if (std::fabs(det) < 1e-14f) continue;
                    const float id = 1.0f / det;
                    const Vec3 tv = o - t.v0;
                    const float u = dot(tv, pv) * id;
                    if (u < -1e-5f || u > 1.00001f) continue;
                    const Vec3 qv = cross(tv, t.e1);
                    const float v = dot(d, qv) * id;
                    if (v < -1e-5f || u + v > 1.00001f) continue;
                    const float tt = dot(t.e2, qv) * id;
                    if (tt < 0.0f || tt >= best) continue;
                    best = tt;
                    best_tri = &t;
                    best_inst = &in;
                }
            }
        }
    }
    if (!best_tri) return false;
    hit.t = best;
    hit.pos = a + dir * best;
    hit.placement = best_inst->placement;
    hit.piece = best_tri->piece;
    hit.material = best_tri->material;
    hit.surface = static_cast<TcSurface>(best_tri->surface & 0x7Fu);
    hit.glass = (best_tri->surface & 0x80u) != 0u;
    // Normals turn with the transposed inverse
    const Vec3 on = cross(best_tri->e1, best_tri->e2);
    const auto& m = best_inst->inv;
    const Vec3 wn = {on.x * m[0][0] + on.y * m[0][1] + on.z * m[0][2], on.x * m[1][0] + on.y * m[1][1] + on.z * m[1][2],
                     on.x * m[2][0] + on.y * m[2][1] + on.z * m[2][2]};
    hit.normal = normalize(wn, {0.0f, 1.0f, 0.0f});
    if (dot(hit.normal, dir) > 0.0f) hit.normal = hit.normal * -1.0f;
    return true;
}

} // namespace turncoat::sim

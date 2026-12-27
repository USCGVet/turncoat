#include "tc_scatter.h"

#include "../core/tc_graph_data.h"

#include <algorithm>
#include <cmath>

namespace turncoat::render {

namespace {

constexpr float kSquare = 8.0f;
constexpr size_t kMostSeen = 24576u;

struct Dice {
    uint32_t s;
    Dice(uint32_t a, uint32_t b, uint32_t c) : s(a * 73856093u ^ b * 19349663u ^ (c + 1u) * 83492791u) { for (int i = 0; i < 3; ++i) Next(); }
    uint32_t Next() {
        s = s * 747796405u + 2891336453u;
        const uint32_t w = ((s >> ((s >> 28u) + 4u)) ^ s) * 277803737u;
        return (w >> 22u) ^ w;
    }
    float operator()() { return static_cast<float>(Next() >> 8u) * (1.0f / 16777216.0f); }
};

} // namespace

void TcScatter::SetLevel(std::shared_ptr<const TcGraphData> data, const TerrainData& terrain, bool north_first) {
    squares_.clear();
    seen_.clear();
    batches_.clear();
    data_ = data && !data->scatter.kinds.empty() && terrain.valid() && terrain.width == terrain.height ? std::move(data) : nullptr;
    if (!data_) return;
    half_ = terrain.world_size_x * 0.5f;
    side_ = terrain.width;
    north_first_ = north_first;
    open_.assign(static_cast<size_t>(side_ - 1u) * (side_ - 1u), 0u);
    for (uint32_t z = 0u; z + 1u < side_; ++z) {
        for (uint32_t x = 0u; x + 1u < side_; ++x) {
            const float* h = &terrain.heights[static_cast<size_t>(z) * side_ + x];
            open_[static_cast<size_t>(z) * (side_ - 1u) + x] = terrain.is_open(h[0], h[1], h[side_], h[side_ + 1u]) ? 1u : 0u;
        }
    }
}

void TcScatter::Forget(const Vec3& at, float radius) {
    if (!data_) return;
    const float r = radius + 1.5f; // the slope changes a little further out
    std::erase_if(squares_, [&](const auto& s) {
        const float x = static_cast<float>(s.first & 0xFFFFu) * kSquare - half_, z = static_cast<float>(s.first >> 16u) * kSquare - half_;
        return at.x + r > x && at.x - r < x + kSquare && at.z + r > z && at.z - r < z + kSquare;
    });
}

// What is seen of a layer at a place in TC's world: tracks cover rock, rock covers paths, paths cover everything else
float TcScatter::Painted(uint32_t layer, float x, float z) const {
    const TcScatterData& s = data_->scatter;
    const int px = static_cast<int>(std::floor((x + s.half) * s.fine)), pz = static_cast<int>(std::floor((z + s.half) * s.fine));
    if (px < 0 || pz < 0 || px >= static_cast<int>(s.kSide) || pz >= static_cast<int>(s.kSide)) return 0.0f;
    const size_t i = static_cast<size_t>(pz) * s.kSide + static_cast<size_t>(px);
    const auto of = [&](uint32_t l) { return s.layer[l].empty() ? 0.0f : static_cast<float>(s.layer[l][i]) / 255.0f; };
    if (s.in_order) {
        float seen = layer == 0u ? 1.0f : of(layer);
        for (uint32_t l = layer + 1u; l < s.kLayers; ++l) seen *= 1.0f - of(l);
        return seen;
    }
    float left = 1.0f - of(8u);
    if (layer == 6u) return left * of(6u);
    left *= 1.0f - of(6u);
    if (layer == 5u) return left * of(5u);
    left *= 1.0f - of(5u);
    return left * (layer == 0u ? 1.0f - of(1u) : of(layer));
}

// How well things grow at a place in TC's world
float TcScatter::Growth(uint32_t patches, float x, float z) const {
    const TcScatterData& s = data_->scatter;
    if (patches == 0u || s.bare_side == 0u) return 1.0f;
    const auto at = [&](uint32_t channel, float u, float v) {
        const float n = static_cast<float>(s.bare_side);
        const float fx = (u - std::floor(u)) * n - 0.5f, fz = (v - std::floor(v)) * n - 0.5f;
        const int x0 = static_cast<int>(std::floor(fx)), z0 = static_cast<int>(std::floor(fz));
        const float a = fx - static_cast<float>(x0), b = fz - static_cast<float>(z0);
        const auto texel = [&](int tx, int tz) {
            const uint32_t m = s.bare_side - 1u; // a power of two
            return static_cast<float>(s.bare[2u * (static_cast<size_t>(static_cast<uint32_t>(tz) & m) * s.bare_side + (static_cast<uint32_t>(tx) & m)) + channel]) / 255.0f;
        };
        return lerp(lerp(texel(x0, z0), texel(x0 + 1, z0), a), lerp(texel(x0, z0 + 1), texel(x0 + 1, z0 + 1), a), b);
    };
    if (patches == 2u) return 1.0f - at(0u, x * 0.1f, z * 0.1f);
    return 1.0f - at(0u, x * 0.025f, z * 0.025f) * at(1u, x / 512.0f + 0.5f, z / 512.0f + 0.5f);
}

void TcScatter::Grow(uint32_t cx, uint32_t cz, const TcGroundVertex* ground, Square& out) const {
    const TcScatterData& s = data_->scatter;
    const auto at = [&](uint32_t x, uint32_t z) -> const TcGroundVertex& { return ground[static_cast<size_t>(north_first_ ? side_ - 1u - z : z) * side_ + x]; };
    out.low = 1e9f;
    out.high = -1e9f;
    for (uint32_t k = 0u; k < s.kinds.size(); ++k) {
        const TcScatterKind& kind = s.kinds[k];
        out.first.push_back(static_cast<uint32_t>(out.things.size()));
        Dice dice(cx, cz, k);
        const uint32_t tries = static_cast<uint32_t>(kind.density * kSquare * kSquare + dice());
        for (uint32_t i = 0u; i < tries; ++i) {
            const float x = (static_cast<float>(cx) + dice()) * kSquare - half_, z = (static_cast<float>(cz) + dice()) * kSquare - half_;
            const float luck = dice(), size = dice(), turn = dice();
            const float bx = data_->middle_x - x, bz = z + data_->middle_z; // TC's world is ours, mirrored in x and moved
            const float painted = Painted(kind.layer, bx, bz);
            if (luck >= painted) continue;
            float growth = Growth(kind.patches, bx, bz);
            if (luck >= painted * growth) continue;
            const uint32_t ix = std::min(static_cast<uint32_t>(std::max(x + half_, 0.0f)), side_ - 2u), iz = std::min(static_cast<uint32_t>(std::max(z + half_, 0.0f)), side_ - 2u);
            if (open_[static_cast<size_t>(iz) * (side_ - 1u) + ix]) continue;
            TcGroundVertex v{ { x, 0.0f, z }, { 0.0f, 1.0f, 0.0f }, {} };
            TcLayOnGround(&v, 1u, half_, side_, north_first_, at);
            const float len = std::max(length(v.normal), 1e-4f);
            const float whole = 1.0f - clamp_val((len - 1.0f) / TcScatterData::kMostBurnt, 0.0f, 1.0f);
            if (luck >= painted * growth * whole) continue;
            growth = kind.patches != 0u ? growth * whole : 1.0f;
            const Vec3 up = normalize(v.normal * ((1.0f - kind.upright) / len) + Vec3{ 0.0f, kind.upright, 0.0f }, { 0.0f, 1.0f, 0.0f });
            TcScatterInstance t;
            t.foot = v.pos;
            t.turn = turn * 6.2831853f;
            t.width = lerp(kind.smallest.x, kind.largest.x, size) * growth;
            t.height = lerp(kind.smallest.y, kind.largest.y, size) * growth;
            t.lean_x = up.x;
            t.lean_z = up.z;
            out.low = std::min(out.low, t.foot.y - 0.5f);
            out.high = std::max(out.high, t.foot.y + 2.0f);
            out.things.push_back(t);
        }
    }
    out.first.push_back(static_cast<uint32_t>(out.things.size()));
}

const std::vector<TcScatterInstance>& TcScatter::Collect(const Vec3& eye, const Mat4& view_proj, const TcGroundVertex* ground) {
    seen_.clear();
    batches_.clear();
    if (!data_ || !ground) return seen_;
    const TcScatterData& s = data_->scatter;
    const float ex = eye.x + half_, ez = eye.z + half_, size = static_cast<float>(side_ - 1u);
    if (ex < -s.reach || ez < -s.reach || ex > size + s.reach || ez > size + s.reach) return seen_;
    {
        const uint32_t ix = std::min(static_cast<uint32_t>(std::max(ex, 0.0f)), side_ - 2u), iz = std::min(static_cast<uint32_t>(std::max(ez, 0.0f)), side_ - 2u);
        const float above = eye.y - ground[static_cast<size_t>(north_first_ ? side_ - 1u - iz : iz) * side_ + ix].pos.y;
        if (above > s.reach || (above < -1.5f && !open_[static_cast<size_t>(iz) * (side_ - 1u) + ix])) return seen_;
    }

    struct Near { uint32_t cx, cz; float distance; const Square* square; };
    std::vector<Near> near;
    const int most = static_cast<int>(size / kSquare);
    const int x0 = std::max(0, static_cast<int>(std::floor((ex - s.reach) / kSquare))), x1 = std::min(most - 1, static_cast<int>(std::floor((ex + s.reach) / kSquare)));
    const int z0 = std::max(0, static_cast<int>(std::floor((ez - s.reach) / kSquare))), z1 = std::min(most - 1, static_cast<int>(std::floor((ez + s.reach) / kSquare)));
    for (int cz = z0; cz <= z1; ++cz) {
        for (int cx = x0; cx <= x1; ++cx) {
            const float lx = static_cast<float>(cx) * kSquare, lz = static_cast<float>(cz) * kSquare;
            const float dx = ex - clamp_val(ex, lx, lx + kSquare), dz = ez - clamp_val(ez, lz, lz + kSquare);
            const float d = std::sqrt(dx * dx + dz * dz);
            if (d < s.reach) near.push_back({ static_cast<uint32_t>(cx), static_cast<uint32_t>(cz), d, nullptr });
        }
    }
    std::sort(near.begin(), near.end(), [](const Near& a, const Near& b) { return a.distance < b.distance; });

    // New squares: those around the camera at once, the others a few in each frame
    if (squares_.size() > 400u) {
        std::erase_if(squares_, [&](const auto& q) {
            const float dx = static_cast<float>(q.first & 0xFFFFu) * kSquare - ex, dz = static_cast<float>(q.first >> 16u) * kSquare - ez;
            return dx * dx + dz * dz > 64.0f * 64.0f;
        });
    }
    uint32_t grown = 0u;
    for (Near& n : near) {
        const uint32_t key = n.cz << 16u | n.cx;
        auto it = squares_.find(key);
        if (it == squares_.end()) {
            if (n.distance > 10.0f && grown >= 6u) continue;
            ++grown;
            it = squares_.try_emplace(key).first;
            Grow(n.cx, n.cz, ground, it->second);
        }
        const Square& q = it->second;
        if (q.things.empty()) continue;
        // All corners beyond the same side of the picture
        const float ax = static_cast<float>(n.cx) * kSquare - half_, az = static_cast<float>(n.cz) * kSquare - half_;
        uint32_t out = 31u;
        for (uint32_t c = 0u; c < 8u && out != 0u; ++c) {
            const Vec3 p{ ax + (c & 1u ? kSquare + 0.75f : -0.75f), c & 2u ? q.high : q.low, az + (c & 4u ? kSquare + 0.75f : -0.75f) };
            const float x = p.x * view_proj.m[0][0] + p.y * view_proj.m[1][0] + p.z * view_proj.m[2][0] + view_proj.m[3][0];
            const float y = p.x * view_proj.m[0][1] + p.y * view_proj.m[1][1] + p.z * view_proj.m[2][1] + view_proj.m[3][1];
            const float w = p.x * view_proj.m[0][3] + p.y * view_proj.m[1][3] + p.z * view_proj.m[2][3] + view_proj.m[3][3];
            out &= (x < -w ? 1u : 0u) | (x > w ? 2u : 0u) | (y < -w ? 4u : 0u) | (y > w ? 8u : 0u) | (w < 0.0f ? 16u : 0u);
        }
        if (out == 0u) n.square = &q;
    }
    for (uint32_t k = 0u; k < s.kinds.size(); ++k) {
        const uint32_t first = static_cast<uint32_t>(seen_.size());
        for (const Near& n : near) {
            if (!n.square) continue;
            const auto from = n.square->things.begin();
            const uint32_t begin = n.square->first[k], all = n.square->first[k + 1u] - begin;
            const uint32_t some = share_ < 1.0f ? static_cast<uint32_t>(static_cast<float>(all) * share_ + 0.5f) : all; // they lie in no order
            seen_.insert(seen_.end(), from + begin, from + begin + some);
        }
        const uint32_t count = static_cast<uint32_t>(std::min(seen_.size(), kMostSeen)) - std::min<uint32_t>(first, kMostSeen);
        if (count != 0u) batches_.push_back({ k, first, count });
    }
    if (seen_.size() > kMostSeen) seen_.resize(kMostSeen);
    return seen_;
}

} // namespace turncoat::render

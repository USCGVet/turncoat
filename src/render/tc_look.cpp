#include "tc_look.h"
#include "picture_quality.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace turncoat::render {

namespace {

constexpr float kCell = 4.0f; // metres of a lamp grid cell
constexpr uint32_t kSettleFrames = 20u; // so long the eye adapts at once after a jump of the camera
constexpr float kGlassKey = 0.37f; // how much darker than TC's middle grey our curve needs the picture of an infrared sight

float half_to_float(uint16_t h) {
    const uint32_t e = (h >> 10u) & 31u, m = h & 1023u;
    const float v = e == 0u ? std::ldexp(static_cast<float>(m), -24) : std::ldexp(1.0f + static_cast<float>(m) / 1024.0f, static_cast<int>(e) - 15);
    return (h & 0x8000u) ? -v : v;
}

float luma(const Vec3& c) { return c.x * 0.2126f + c.y * 0.7152f + c.z * 0.0722f; }

float distance_to_segment(const Vec2& p, const Vec2& a, const Vec2& b) {
    const float dx = b.x - a.x, dy = b.y - a.y;
    const float len2 = dx * dx + dy * dy;
    const float t = len2 > 1e-6f ? clamp_val(((p.x - a.x) * dx + (p.y - a.y) * dy) / len2, 0.0f, 1.0f) : 0.0f;
    const float ex = p.x - a.x - dx * t, ey = p.y - a.y - dy * t;
    return std::sqrt(ex * ex + ey * ey);
}

// 1 inside the area, fading to 0 over its margin
float area_strength(const TcEnvironmentArea& a, const Vec3& p) {
    if (a.outline.size() < 3u) return 0.0f;
    const Vec2 q{ p.x, p.z };
    bool inside = false;
    float edge = 1e9f;
    for (size_t i = 0u, j = a.outline.size() - 1u; i < a.outline.size(); j = i++) {
        const Vec2 &u = a.outline[i], &v = a.outline[j];
        if (((u.y > q.y) != (v.y > q.y)) && (q.x < (v.x - u.x) * (q.y - u.y) / (v.y - u.y) + u.x)) inside = !inside;
        edge = std::min(edge, distance_to_segment(q, u, v));
    }
    const float side = inside ? 0.0f : edge;
    const float up = std::max({ 0.0f, a.y_min - p.y, p.y - a.y_max });
    const float d = std::sqrt(side * side + up * up);
    return clamp_val(1.0f - d / std::max(a.proximity, 0.01f), 0.0f, 1.0f);
}

void mix(float& a, float b, float t) { a += (b - a) * t; }
void mix(Vec2& a, const Vec2& b, float t) { mix(a.x, b.x, t); mix(a.y, b.y, t); }
void mix(Vec3& a, const Vec3& b, float t) { mix(a.x, b.x, t); mix(a.y, b.y, t); mix(a.z, b.z, t); }
void mix(TcCurve& a, const TcCurve& b, float t) { mix(a.x, b.x, t); mix(a.y, b.y, t); mix(a.z, b.z, t); mix(a.w, b.w, t); }

// Shares of the pictures of several environments, reduced to the two strongest
struct Shares {
    std::vector<std::pair<int32_t, float>> v;
    void Lay(int32_t id, float t) {
        for (auto& e : v) e.second *= 1.0f - t;
        for (auto& e : v) if (e.first == id) { e.second += t; return; }
        v.push_back({ id, t });
    }
    void Two(int32_t out[2], float& share) {
        std::sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.second != b.second ? a.second > b.second : a.first < b.first; });
        out[0] = v.empty() ? -1 : v[0].first;
        out[1] = v.size() < 2u || v[1].second < 0.004f ? out[0] : v[1].first;
        share = v.size() < 2u || out[1] == out[0] ? 0.0f : v[1].second / std::max(1e-4f, v[0].second + v[1].second);
        // A steady order keeps the renderers from swapping their bindings back and forth
        if (out[0] > out[1]) { std::swap(out[0], out[1]); share = 1.0f - share; }
    }
    // Takes a share out and returns it
    float Drop(int32_t id) {
        for (size_t i = 0u; i < v.size(); ++i) {
            if (v[i].first != id) continue;
            const float t = v[i].second;
            v.erase(v.begin() + static_cast<std::ptrdiff_t>(i));
            return t;
        }
        return 0.0f;
    }
};

// All that does not change while a lamp burns
void place_lamp(const TcLamp& s, TcLampGpu& g) {
    g.pos[0] = s.pos.x; g.pos[1] = s.pos.y; g.pos[2] = s.pos.z;
    g.inv_radius_term = 1.0f / (s.radius * s.radius + s.falloff_offset);
    g.falloff = s.falloff_offset;
    g.axis[0] = s.axis.x; g.axis[1] = s.axis.y; g.axis[2] = s.axis.z;
    g.half_width = s.cone_outer_deg > 0.0f ? 0.0f : s.width * 0.5f;
    g.cone_cos = -2.0f;
    g.cone_scale = 1.0f;
    if (s.cone_outer_deg > 0.0f) {
        g.cone_cos = std::cos(deg_to_rad(s.cone_outer_deg * 0.5f));
        g.cone_scale = 1.0f / std::max(0.01f, std::cos(deg_to_rad(std::min(s.cone_inner_deg, s.cone_outer_deg * 0.98f) * 0.5f)) - g.cone_cos);
    }
    g.glow = 1.0f;
    g.flags = s.specular ? 1u : 0u;
    if (s.picture >= 0) {
        // B3LampLight turns the same two directions back
        const Vec3 u = normalize(cross(s.axis, std::fabs(s.axis.y) < 0.9f ? Vec3{ 0.0f, 1.0f, 0.0f } : Vec3{ 1.0f, 0.0f, 0.0f })), v = cross(u, s.axis);
        g.half_width = std::atan2(dot(s.right, v), dot(s.right, u));
        g.cone_cos = s.half_x;
        g.cone_scale = s.half_y;
        g.flags |= (static_cast<uint32_t>(s.picture) + 1u) << 8u;
    }
}

} // namespace

struct TcLook::Mix {
    Shares outside, colors;
    float inside_scale = 0.0f;
};

void TcLook::SetLevel(const LoadedLevel& level) {
    data_ = level.tc_look;
    screen_.SetLevel(level);
    flares_.SetLevel(level);
    // From up here one sees where the land ends, with some sky under the horizon behind it
    below_horizon_ = level.tc_place.sight > TcPlace{}.sight ? 0.035f : 0.0f;
    lamps.clear();
    sections_ = level.power.sections;
    section_left_.clear();
    gone_ = night_ = 0.0f;
    lamp_owners_.clear();
    lamp_cells.clear();
    lamp_indices.clear();
    instances.clear();
    walls_.clear();
    walls.clear();
    ++walls_version;
    instance_of_.clear();
    cube_mean_.clear();
    constants = TcLookConstants{};
    fresh_ = true;
    measured_ = 0.0f;
    if (!data_) return;

    const std::vector<uint64_t> whole = InitialPieceMasks(level);
    for (const LampLink& l : level.lamp_links) {
        if (l.placement < whole.size() && l.light < data_->lamps.size()) lamp_owners_.push_back({ l.placement, l.light, whole[l.placement], l.share });
    }
    masks_seen_ = UINT32_MAX;

    instances = data_->baked.instances;
    instance_of_.assign(level.static_placements.size(), 0u);
    for (size_t i = 0u; i < data_->baked.placement.size() && i < instance_of_.size(); ++i) {
        if (data_->baked.placement[i] >= 0) instance_of_[i] = static_cast<uint32_t>(data_->baked.placement[i]) + 1u;
    }
    // Lamp objects know their lamp, so that they glow and go dark together
    const auto mark = [&](size_t p, uint32_t as) {
        if (instance_of_[p] == 0u) {
            TcBakedLight::Instance none{};
            none.slice = 0xFFFFu;
            instances.push_back(none);
            instance_of_[p] = static_cast<uint32_t>(instances.size());
        }
        uint32_t& own = instances[instance_of_[p] - 1u].pad;
        if (own != 0u) return false;
        own = as;
        return true;
    };
    for (size_t l = 0u; l < data_->lamps.size(); ++l) {
        const int32_t p = data_->lamps[l].owner;
        if (p >= 0 && static_cast<size_t>(p) < instance_of_.size()) mark(static_cast<size_t>(p), static_cast<uint32_t>(l) + 1u);
    }
    // Breakable walls know theirs, so that bricks show round their holes
    for (size_t p = 0u; p < level.static_placements.size(); ++p) {
        const StaticPlacement& s = level.static_placements[p];
        if (s.destruct_type < 0) continue;
        const DestructType& type = level.destruction.types[static_cast<size_t>(s.destruct_type)];
        Wall w;
        w.placement = static_cast<uint32_t>(p);
        w.per_metre = 0.5f / type.mask_pixel_m;
        for (const DestructPart& part : type.parts) {
            const int32_t piece = part.states.empty() ? -1 : part.states.front().piece;
            if (piece < 0 || piece >= 64) continue;
            for (const Vec4& h : part.breach) w.holes.push_back({ static_cast<uint32_t>(piece), Vec4{ s.transform.transform_point({ h.x, h.y, h.z }), h.w } });
        }
        if (w.holes.empty() || !mark(p, TcBakedLight::kWall + static_cast<uint32_t>(walls_.size()))) continue;
        // TC's world and its objects are ours mirrored in x
        const Vec3 x = s.transform.right_axis(), y = s.transform.up_axis(), z = s.transform.forward_axis();
        w.axes[0] = { x.x, -x.y, -x.z, 0.0f };
        w.axes[1] = { -y.x, y.y, y.z, 0.0f };
        w.axes[2] = { -z.x, z.y, z.z, 0.0f };
        walls_.push_back(std::move(w));
    }
    OpenWalls({});
    if (instances.empty()) instances.push_back({});

    for (const TcCubeTexture& c : data_->cubes) {
        // The smallest mip of each face is one block: its first colour stands for the whole face
        float sum = 0.0f;
        const size_t face = c.data.size() / 6u;
        for (uint32_t f = 0u; f < 6u && face >= 16u; ++f) {
            const uint8_t* b = c.data.data() + face * (f + 1u) - 16u + (c.format == TextureFormat::BC3 ? 8u : 0u);
            const uint16_t c0 = static_cast<uint16_t>(b[0] | (b[1] << 8));
            const Vec3 rgb{ static_cast<float>(c0 >> 11) / 31.0f, static_cast<float>((c0 >> 5) & 63) / 63.0f, static_cast<float>(c0 & 31) / 31.0f };
            sum += luma({ rgb.x * rgb.x, rgb.y * rgb.y, rgb.z * rgb.z });
        }
        cube_mean_.push_back(std::max(0.01f, sum / 6.0f));
    }

    lamps.resize(data_->lamps.size());
    lamp_now_.clear();
    for (size_t i = 0u; i < lamps.size(); ++i) {
        place_lamp(data_->lamps[i], lamps[i]);
        lamp_now_.push_back(&data_->lamps[i]);
    }
    BuildLampGrid();

    const TcBakedLight& b = data_->baked;
    if (b.valid()) {
        constants.field_min = { b.field_min.x, b.field_min.y, b.field_min.z, 0.0f };
        const Vec3 d{ static_cast<float>(b.field_dim[0]), static_cast<float>(b.field_dim[1]), static_cast<float>(b.field_dim[2]) };
        constants.field_scale = { 1.0f / (b.field_step.x * d.x), 1.0f / (b.field_step.y * d.y), 1.0f / (b.field_step.z * d.z), 0.0f };
        float halls = -1e9f; // they all lie below this
        for (const PowerSection& p : level.power.sections) for (const PowerArea& area : p.areas) halls = std::max(halls, area.high);
        constants.field_texel = { 0.5f / d.x, 0.5f / d.y, 0.5f / d.z, halls };
        const bool ground = b.ground_w * b.ground_h > 0u && b.ground_w * b.ground_h <= 64u && b.ground_tiles.size() == b.ground_w * b.ground_h;
        constants.ground = { b.ground_min.x, b.ground_min.y, 1.0f / b.ground_tile, ground ? static_cast<float>(b.ground_w) : 0.0f };
        constants.cloud.w = ground ? static_cast<float>(b.ground_h) : 0.0f;
        for (int i = 0; i < 64; ++i) constants.ground_tiles[i] = ground && static_cast<size_t>(i) < b.ground_tiles.size() ? b.ground_tiles[i] : -1;
    }
}

std::vector<TcLookTexture> TcLook::Textures() const {
    std::vector<TcLookTexture> r;
    if (!data_) return r;
    using T = TcLookTexture;
    static const uint8_t kGrey[64] = { 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128 };
    auto one = [&](T::Kind kind, uint32_t w, uint32_t h, uint32_t d, uint32_t format, uint32_t row, uint32_t rows, const uint8_t* data) {
        T t;
        t.kind = kind; t.w = w; t.h = h; t.d = d; t.dxgi_format = format;
        const uint32_t n = kind == T::Array ? d : 1u;
        for (uint32_t s = 0u; s < n; ++s) t.parts.push_back({ data + static_cast<size_t>(s) * row * rows, row, rows });
        r.push_back(std::move(t));
    };
    const TcBakedLight& b = data_->baked;
    constexpr uint32_t kHalf4 = 10u, kBc3 = 77u, kRgba8 = 28u, kR8 = 61u;
    if (b.valid()) {
        one(T::Array, b.width, b.height, b.slices, kHalf4, b.width * 8u, b.height, reinterpret_cast<const uint8_t*>(b.irradiance.data()));
        one(T::Array, b.width, b.height, b.slices, b.direction_plain ? kRgba8 : kBc3, b.width * 4u, b.direction_plain ? b.height : b.height / 4u, b.direction.data());
        for (const auto& f : b.field) one(T::Volume, b.field_dim[0], b.field_dim[1], b.field_dim[2], kHalf4, b.field_dim[0] * 8u, b.field_dim[1], reinterpret_cast<const uint8_t*>(f.data()));
    } else {
        for (int i = 0; i < 2; ++i) one(T::Array, 1u, 1u, 1u, kRgba8, 4u, 1u, kGrey);
        for (int i = 0; i < 4; ++i) one(T::Volume, 1u, 1u, 1u, kRgba8, 4u, 1u, kGrey);
    }
    static const uint8_t kWhite[4] = { 255, 255, 255, 255 };
    const auto flat = [&](const TextureData& t, const uint8_t* without = kGrey) {
        const uint32_t f = static_cast<uint32_t>(t.format);
        const bool bc = t.format == TextureFormat::BC1 || t.format == TextureFormat::BC3 || t.format == TextureFormat::BC4;
        const uint32_t unit = t.format == TextureFormat::BC3 ? 16u : 8u;
        const uint32_t row = bc ? (t.width + 3u) / 4u * unit : t.width * 4u, rows = bc ? (t.height + 3u) / 4u : t.height;
        if (t.valid() && t.data.size() >= static_cast<size_t>(row) * rows) one(T::Flat, t.width, t.height, 1u, f, row, rows, t.data.data());
        else one(T::Flat, 1u, 1u, 1u, kRgba8, 4u, 1u, without);
    };
    flat(data_->sky_panorama);
    flat(data_->sky_gradient, kWhite);
    flat(data_->cloud_shadow);
    const TcScreenLook& s = data_->screen;
    flat(s.blood);
    flat(s.blood_rim);
    if (s.noise_size > 0u) one(T::Flat, s.noise_size, s.noise_size, 1u, kR8, s.noise_size, s.noise_size, s.noise.data());
    else one(T::Flat, 1u, 1u, 1u, kRgba8, 4u, 1u, kGrey);
    if (data_->flare_picture_count > 0u) {
        one(T::Array, TcLookData::kFlareSize, TcLookData::kFlareSize, data_->flare_picture_count, kRgba8, TcLookData::kFlareSize * 4u, TcLookData::kFlareSize,
            data_->flare_pictures.data());
    } else one(T::Array, 1u, 1u, 1u, kRgba8, 4u, 1u, kGrey);
    constexpr uint32_t kLampW = TcLookData::kLampPictureW, kLampH = TcLookData::kLampPictureH;
    if (const uint32_t n = static_cast<uint32_t>(data_->lamp_pictures.size() / (static_cast<size_t>(kLampW) * kLampH * 4u)); n > 0u) {
        one(T::Array, kLampW, kLampH, n, kRgba8, kLampW * 4u, kLampH, data_->lamp_pictures.data());
    } else one(T::Array, 1u, 1u, 1u, kRgba8, 4u, 1u, kGrey);
    flat(data_->sky_mask, kWhite);
    // These were fifteen; TextureOf counts on it
    for (const TcCubeTexture& c : data_->cubes) {
        T t;
        t.kind = T::Cube; t.w = t.h = c.size; t.d = 6u; t.mips = c.mips; t.dxgi_format = static_cast<uint32_t>(c.format);
        const uint32_t unit = c.format == TextureFormat::BC1 ? 8u : 16u;
        size_t at = 0u;
        for (uint32_t f = 0u; f < 6u; ++f) for (uint32_t m = 0u; m < c.mips; ++m) {
            const uint32_t n = (std::max(1u, c.size >> m) + 3u) / 4u;
            t.parts.push_back({ c.data.data() + at, n * unit, n });
            at += static_cast<size_t>(n) * n * unit;
        }
        if (at > c.data.size()) t.parts.clear();
        r.push_back(std::move(t));
    }
    for (const auto& c : data_->color_cubes) one(T::Volume, 32u, 32u, 32u, kRgba8, 32u * 4u, 32u, c.data());
    return r;
}

int32_t TcLook::TextureOf(TcLookSlot slot) const {
    constexpr int32_t kFixed = 15;
    const int32_t cubes = data_ ? static_cast<int32_t>(data_->cubes.size()) : 0;
    auto cube = [&](int32_t c) { return c >= 0 && c < cubes ? kFixed + c : cubes > 0 ? kFixed : -1; };
    auto color = [&](int32_t c) { return c >= 0 ? kFixed + cubes + c : -1; };
    switch (slot) {
    case kLookIrradiance: return 0;
    case kLookDirection: return 1;
    case kLookField0: case kLookField1: case kLookField2: case kLookField3: return 2 + static_cast<int32_t>(slot - kLookField0);
    case kLookSkyPanorama: return 6;
    case kLookSkyGradient: return 7;
    case kLookCloudShadow: return 8;
    case kLookBlood: return 9;
    case kLookBloodRim: return 10;
    case kLookNoise: return 11;
    case kLookFlarePictures: return 12;
    case kLookLampPictures: return 13;
    case kLookSkyMask: return 14;
    case kLookCubeOutsideA: return cube(outside_cubes[0]);
    case kLookCubeOutsideB: return cube(outside_cubes[1]);
    case kLookCubeInside: return cube(inside_cube);
    case kLookColorCubeA: return color(color_cubes[0]);
    case kLookColorCubeB: return color(color_cubes[1]);
    case kLookColorCubeGlass: return color(screen_.glass.z > 0.0f ? glass_cube_ : -1);
    default: return -1;
    }
}

bool TcLook::Active(const RenderFrameData& frame) const {
    return data_ != nullptr && !frame.hud.horde.active && screen_.Knows(frame);
}

void TcLook::OpenWalls(const std::vector<PieceMaskState>& masks) {
    std::vector<Vec4> now(walls_.size());
    for (const PieceMaskState& m : masks) {
        const auto w = std::lower_bound(walls_.begin(), walls_.end(), m.placement_idx, [](const Wall& a, uint32_t p) { return a.placement < p; });
        if (w == walls_.end() || w->placement != m.placement_idx || m.hidden == kAllPiecesHidden) continue;
        const size_t first = now.size();
        now.insert(now.end(), std::begin(w->axes), std::end(w->axes));
        for (const auto& [piece, sphere] : w->holes) if ((m.hidden >> piece) & 1u) now.push_back(sphere);
        if (now.size() == first + 3u) { now.resize(first); continue; }
        now[static_cast<size_t>(w - walls_.begin())] = { static_cast<float>(first), static_cast<float>(now.size() - first - 3u), w->per_metre, 0.0f };
    }
    const bool same = now.size() == walls.size() && (now.empty() || std::memcmp(now.data(), walls.data(), now.size() * sizeof(Vec4)) == 0);
    if (same) return;
    walls = std::move(now);
    ++walls_version;
}

void TcLook::BuildLampGrid() {
    Vec3 lo{ 1e9f, 1e9f, 1e9f }, hi{ -1e9f, -1e9f, -1e9f };
    const auto each = [&](const auto& what) { // as it is and as it will be once it is damaged
        for (size_t i = 0u; i < data_->lamps.size(); ++i) {
            what(i, data_->lamps[i]);
            for (const TcLamp& l : data_->lamps[i].after) what(i, l);
        }
    };
    each([&](size_t, const TcLamp& l) {
        const float r = std::min(l.radius + l.width * 0.5f, 60.0f);
        lo = { std::min(lo.x, l.pos.x - r), std::min(lo.y, l.pos.y - r), std::min(lo.z, l.pos.z - r) };
        hi = { std::max(hi.x, l.pos.x + r), std::max(hi.y, l.pos.y + r), std::max(hi.z, l.pos.z + r) };
    });
    if (data_->lamps.empty()) lo = hi = {};
    const uint32_t dim[3] = {
        std::clamp(static_cast<uint32_t>(std::ceil((hi.x - lo.x) / kCell)), 1u, 128u),
        std::clamp(static_cast<uint32_t>(std::ceil((hi.y - lo.y) / kCell)), 1u, 32u),
        std::clamp(static_cast<uint32_t>(std::ceil((hi.z - lo.z) / kCell)), 1u, 256u) };
    std::vector<std::vector<uint32_t>> cells(static_cast<size_t>(dim[0]) * dim[1] * dim[2]);
    each([&](size_t i, const TcLamp& l) {
        const float r = l.radius + l.width * 0.5f;
        int from[3], to[3];
        const float p[3] = { l.pos.x - lo.x, l.pos.y - lo.y, l.pos.z - lo.z };
        for (int a = 0; a < 3; ++a) {
            from[a] = std::max(0, static_cast<int>(std::floor((p[a] - r) / kCell)));
            to[a] = std::min(static_cast<int>(dim[a]) - 1, static_cast<int>(std::floor((p[a] + r) / kCell)));
        }
        for (int z = from[2]; z <= to[2]; ++z) for (int y = from[1]; y <= to[1]; ++y) for (int x = from[0]; x <= to[0]; ++x) {
            const float c[3] = { static_cast<float>(x), static_cast<float>(y), static_cast<float>(z) };
            float d2 = 0.0f;
            for (int a = 0; a < 3; ++a) {
                const float e = std::max({ 0.0f, c[a] * kCell - p[a], p[a] - (c[a] + 1.0f) * kCell });
                d2 += e * e;
            }
            std::vector<uint32_t>& cell = cells[x + dim[0] * (y + static_cast<size_t>(dim[1]) * z)];
            if (d2 < r * r && (cell.empty() || cell.back() != i)) cell.push_back(static_cast<uint32_t>(i));
        }
    });
    lamp_cells.assign(cells.size(), 0u);
    for (size_t c = 0u; c < cells.size(); ++c) {
        if (cells[c].size() > 255u) cells[c].resize(255u);
        lamp_cells[c] = static_cast<uint32_t>(lamp_indices.size()) | (static_cast<uint32_t>(cells[c].size()) << 24u);
        lamp_indices.insert(lamp_indices.end(), cells[c].begin(), cells[c].end());
    }
    if (lamp_indices.empty()) lamp_indices.push_back(0u);
    constants.grid_min = { lo.x, lo.y, lo.z, 1.0f / kCell };
    constants.grid_dim = { static_cast<float>(dim[0]), static_cast<float>(dim[1]), static_cast<float>(dim[2]), static_cast<float>(data_->lamps.size()) };
}

// Mixes one environment over the ones before it. `over` = something that happens to the player: it counts by its strength
// even where nothing below has that part, and it does not move the sun.
void TcLook::Lay(TcEnvironment& d, Mix& mix_, const TcEnvironment& s, float t, bool over) {
    using E = TcEnvironment;
    const auto take = [&](uint32_t part) { return (s.parts & part) != 0u ? (over || (d.parts & part) != 0u ? t : 1.0f) : 0.0f; };
    if (const float w = take(E::Camera); w > 0.0f) {
        if (s.view_distance > 0.0f) mix(d.view_distance, s.view_distance, w);
        if (s.sun_shadow_distance > 0.0f) mix(d.sun_shadow_distance, s.sun_shadow_distance, w);
    }
    if (const float w = take(E::Sun); w > 0.0f) {
        if (!over) mix(d.sun_dir, s.sun_dir, w);
        mix(d.sun_color, s.sun_color, w);
        mix(d.sky_light, s.sky_light, w);
        mix(d.ground_light, s.ground_light, w);
        mix(d.sun_specular, s.sun_specular, w);
        mix(d.cloud_shadow_coverage, s.cloud_shadow_coverage, w);
        if (s.cloud_shadow_coverage > 0.0f) {
            d.cloud_shadow_exponent = s.cloud_shadow_exponent;
            d.cloud_shadow_size = s.cloud_shadow_size;
            d.cloud_shadow_speed = s.cloud_shadow_speed;
        }
    }
    if (const float w = take(E::Fog); w > 0.0f) {
        // An environment without a gradient fog has an empty range: it fades the fog out instead of moving it
        if (s.fog_end > s.fog_start) { mix(d.fog_start, s.fog_start, w); mix(d.fog_end, s.fog_end, w); mix(d.fog_curve, s.fog_curve, w); }
        else mix(d.fog_curve, TcCurve{}, w);
        mix(d.fog_color, s.fog_color, w);
        mix(d.fog_color_start, s.fog_color_start, w);
        mix(d.fog_color_end, s.fog_color_end, w);
        mix(d.fog_color_curve, s.fog_color_curve, w);
    }
    if (const float w = take(E::Sky); w > 0.0f) {
        mix(d.sky_brightness, s.sky_brightness, w);
        mix(d.sun_disc_size, s.sun_disc_size, w);
        mix(d.sun_disc_scale, s.sun_disc_scale, w);
        if (w > 0.5f) { d.sky_rotation = s.sky_rotation; d.sky_tiles = s.sky_tiles; d.sky_range = s.sky_range; }
        mix(d.static_env_scale, s.static_env_scale, w);
        mix(mix_.inside_scale, s.custom_env_scale, w);
        if (s.static_env >= 0) mix_.outside.Lay(s.static_env, w);
        if (s.custom_env >= 0) d.custom_env = s.custom_env;
    }
    if (const float w = take(E::Tone); w > 0.0f) {
        mix(d.middle_gray, s.middle_gray, w);
        mix(d.min_exposure, s.min_exposure, w);
        mix(d.max_exposure, s.max_exposure, w);
        mix(d.exposure_time, s.exposure_time, w);
        mix(d.bloom_scale, s.bloom_scale, w);
    }
    if (const float w = take(E::Grade); w > 0.0f) {
        mix(d.brightness, s.brightness, w);
        mix(d.contrast, s.contrast, w);
        mix(d.saturation, s.saturation, w);
        // One without a colour cube of its own takes the picture out of the cubes of the place
        if (s.color_cube >= 0 || over) mix_.colors.Lay(s.color_cube, w);
    }
    if (const float w = take(E::Vignette); w > 0.0f) {
        mix(d.vignette_scale, s.vignette_scale, w);
        mix(d.vignette_exponent, s.vignette_exponent, w);
        mix(d.vignette_opacity, s.vignette_opacity, w);
        mix(d.vignette_color, s.vignette_color, w);
    }
    if (const float w = take(E::Ao); w > 0.0f) { mix(d.ao_radius, s.ao_radius, w); mix(d.ao_contrast, s.ao_contrast, w); mix(d.ao_exponent, s.ao_exponent, w); }
    if (const float w = take(E::Character); w > 0.0f) {
        mix(d.character_top, s.character_top, w);
        mix(d.character_bottom, s.character_bottom, w);
        mix(d.character_tilt_deg, s.character_tilt_deg, w);
        mix(d.character_alone, s.character_alone, w);
    }
    if ((s.parts & E::Flare) != 0u && t > 0.5f) { d.flares = s.flares; d.sun_occluder = s.sun_occluder; }
    if (const float w = take(E::Motion); w > 0.0f) mix(d.motion_blur, s.motion_blur, w);
    if (const float w = take(E::Grain); w > 0.0f) { mix(d.grain, s.grain, w); d.grain_scale = s.grain_scale; }
    if (const float w = take(E::Heat); w > 0.0f) mix(d.heat, s.heat, w);
    if (const float w = take(E::Wind); w > 0.0f) { mix(d.wind_dir_deg, s.wind_dir_deg, w); mix(d.wind_strength, s.wind_strength, w); }
    d.parts |= s.parts;
}

void TcLook::Blend(const Vec3& cam) {
    env_ = TcEnvironment{};
    Mix m;
    for (size_t i = 0u; i < data_->environments.size(); ++i) {
        float t = -1.0f;
        for (const TcEnvironmentArea& a : data_->areas) {
            if (a.environment == static_cast<int32_t>(i)) t = std::max(t, area_strength(a, cam));
        }
        if (t < 0.0f) t = 1.0f;
        if (t > 0.0f) Lay(env_, m, data_->environments[i], t, false);
    }
    if (screen_.glass.z > 0.0f) {
        glass_env_ = env_;
        Mix g = m;
        for (const TcScreen::Layer& l : screen_.layers) if (l.on_glass) Lay(glass_env_, g, *l.environment, l.strength, true);
        int32_t cubes[2];
        float share = 0.0f;
        glass_cube_total_ = 1.0f - g.colors.Drop(-1);
        g.colors.Two(cubes, share);
        glass_cube_ = cubes[share > 0.5f ? 1 : 0];
    }
    for (const TcScreen::Layer& l : screen_.layers) if (l.on_screen) Lay(env_, m, *l.environment, l.strength, true);
    env_.sun_dir = normalize(env_.sun_dir, { 0.0f, 1.0f, 0.0f });
    env_.custom_env_scale = m.inside_scale;
    m.outside.Two(outside_cubes, cube_share_);
    color_total_ = 1.0f - m.colors.Drop(-1);
    m.colors.Two(color_cubes, color_share_);
    inside_cube = env_.custom_env;
}

// Where every point of the picture was a frame ago, for the motion blur: worked out relative to the camera, because a
// product of the whole matrices is too coarse for it
void TcLook::Reproject(const RenderFrameData& f, float dt) {
    const Mat4 &v = f.camera_view, &p = f.camera_proj;
    const auto axis = [](const Mat4& m, int c) { return Vec3{ m.m[0][c], m.m[1][c], m.m[2][c] }; };
    const Vec3 to = f.camera_pos - last_cam_, was[3] = { axis(last_view_, 0), axis(last_view_, 1), axis(last_view_, 2) };
    const auto row = [&](const Vec3& d) { return Vec3{ dot(d, was[0]) * last_proj_.m[0][0], dot(d, was[1]) * last_proj_.m[1][1], dot(d, was[2]) }; };
    const Vec3 a = row(axis(v, 0) * (1.0f / std::max(1e-4f, p.m[0][0]))), b = row(axis(v, 1) * (1.0f / std::max(1e-4f, p.m[1][1])));
    const Vec3 c = row(axis(v, 2)), d = row(to);
    const float near_term = p.m[3][2], far_term = p.m[2][2];
    const float inv = std::fabs(near_term) > 1e-6f ? 1.0f / near_term : 0.0f; // 1 / distance = (depth - far_term) * inv
    constants.reproject[0] = { a, 0.0f };
    constants.reproject[1] = { b, 0.0f };
    constants.reproject[2] = { d * inv, inv };
    constants.reproject[3] = { c - d * (far_term * inv), -far_term * inv };
    // The shutter is open as long as at sixty pictures a second, however many there are
    const bool cut = fresh_ || dt <= 0.0f || length_sq(to) > 16.0f || dot(axis(v, 2), was[2]) < 0.85f;
    constants.edges.z = cut ? 0.0f : std::min(1.5f, screen_.motion_blur * (options_.motion_blur * 2.0f) * (1.0f / 60.0f) / dt); // half is TC's own amount
    // Turning moves everything alike, walking moves what is near: two metres are taken for that
    const float turned = 2.0f - dot(axis(v, 2), was[2]) - dot(axis(v, 0), was[0]);
    moved_ = constants.edges.z * (std::sqrt(std::max(0.0f, turned)) + length(to) * 0.5f + std::fabs(1.0f - last_proj_.m[1][1] / std::max(1e-4f, p.m[1][1]))) *
             p.m[1][1] * 540.0f;
    last_view_ = v;
    last_proj_ = p;
}

size_t TcLook::FieldCell(const Vec3& p) const {
    const TcBakedLight& b = data_->baked;
    const float q[3] = { (p.x - b.field_min.x) / b.field_step.x, (p.y - b.field_min.y) / b.field_step.y, (p.z - b.field_min.z) / b.field_step.z };
    size_t id = 0u, stride = 1u;
    for (int a = 0; a < 3; ++a) {
        id += stride * static_cast<size_t>(clamp_val(q[a], 0.0f, static_cast<float>(b.field_dim[a] - 1u)));
        stride *= b.field_dim[a];
    }
    return id * 4u + 3u;
}

// Which halls somebody has cut the current of (core/tc_power.h): all that the shaders have to know, for B3Power
void TcLook::Power(const RenderFrameData& frame, float dt) {
    constexpr float kNight = 0.05f, kPeople = 0.12f; // what is left of the light: some always comes from somewhere
    uint32_t n = 0u;
    gone_ = 0.0f;
    section_left_.assign(sections_.size(), 1.0f);
    for (size_t s = 0u; s < std::min(sections_.size(), frame.power.size()); ++s) {
        const float burns = PowerMean(frame.power[s]);
        if (burns > 0.999f) continue;
        section_left_[s] = lerp(kNight, 1.0f, burns);
        gone_ = std::max(gone_, (1.0f - burns) * sections_[s].Share(frame.camera_pos));
        for (const PowerArea& a : sections_[s].areas) {
            if (n >= kMaxPowerAreas) break;
            Vec4* const to = &constants.power[3u * n++];
            to[0] = { a.x, a.z, a.half_x, a.half_z };
            to[1] = { a.low, a.high, a.sin_a, a.cos_a };
            to[2] = { 1.0f / std::max(0.01f, a.soft), section_left_[s], burns, lerp(kPeople, 1.0f, burns) };
        }
    }
    // What one can make out at all looks the same everywhere, however wide the eyes are open: twice as much once they are used to it
    constexpr float kFaint = 0.05f, kFar = 0.10f, kFades = 5.0f;
    night_ += (frame.hud.night_eyes - night_) * (1.0f - std::exp(-dt * 9.0f));
    constants.power_on = { static_cast<float>(n), kFar, 1.0f / kFades, kFaint * lerp(0.5f, 1.0f, night_) / std::max(0.05f, exposure_) };
}

Vec3 TcLook::FieldLight(const Vec3& p) const {
    float left = 1.0f;
    for (size_t s = 0u; s < section_left_.size(); ++s) if (section_left_[s] < 1.0f) left = std::min(left, lerp(1.0f, section_left_[s], sections_[s].Share(p)));
    const TcBakedLight& b = data_->baked;
    if (!b.valid()) return { 0.2f, 0.2f, 0.2f };
    const size_t i = FieldCell(p);
    return Vec3{ half_to_float(b.field[0][i]), half_to_float(b.field[1][i]), half_to_float(b.field[2][i]) } * (0.866f * left);
}

float TcLook::OpenSky(const Vec3& p) const {
    const TcBakedLight& b = data_->baked;
    return b.valid() ? half_to_float(b.field[3][FieldCell(p)]) * 0.866f : 1.0f;
}

void TcLook::Update(const RenderFrameData& frame, uint32_t width, uint32_t height) {
    if (!data_) return;
    // The time of the game, so that a scripted run opens the eye alike on every computer and renderer
    const auto now = std::chrono::steady_clock::now();
    const float dt = fresh_ ? 0.0f : std::min(0.25f, frame.dt_sec > 0.0f ? frame.dt_sec : std::chrono::duration<float>(now - last_time_).count());
    last_time_ = now;
    meter_area_ = clamp_val(frame.exposure_area, 0.1f, 1.0f);
    screen_.Update(frame, dt);
    Blend(frame.camera_pos);
    Power(frame, dt);
    TcLookConstants& c = constants;
    const float t = frame.time_sec;

    // A weather the player asked for changes the daylight; what the lamps light stays as it is
    Vec3 sun = env_.sun_color, day{ 1.0f, 1.0f, 1.0f };
    float sky = env_.sky_brightness, haze = 0.0f, storm = 0.0f;
    Vec4 tint{};
    if (frame.weather_chosen) {
        switch (frame.weather) {
        case WeatherPreset::TropicalNoon:
            env_.sun_dir = normalize({ env_.sun_dir.x, 1.15f, env_.sun_dir.z });
            sun = sun * 1.25f; day = { 1.1f, 1.1f, 1.1f };
            break;
        case WeatherPreset::GoldenSunset:
            env_.sun_dir = normalize({ env_.sun_dir.x, 0.16f, env_.sun_dir.z });
            sun = { sun.x * 0.95f, sun.y * 0.55f, sun.z * 0.25f }; day = { 0.75f, 0.48f, 0.32f }; sky *= 0.6f; haze = 0.25f;
            tint = { 1.35f, 0.97f, 0.62f, 0.8f };
            break;
        case WeatherPreset::OvercastStorm:
            sun = {}; day = { 0.26f, 0.30f, 0.36f }; sky *= 0.28f; haze = 0.45f; storm = 1.0f;
            tint = { 1.05f, 1.0f, 0.95f, 1.0f };
            break;
        case WeatherPreset::NightNvgOps:
            sun = Vec3{ 0.35f, 0.55f, 1.0f } * (luma(sun) * 0.012f); day = { 0.008f, 0.012f, 0.022f }; sky *= 0.012f; haze = 0.10f;
            break;
        default: break;
        }
    }

    // Exposure: aims at the environment's middle grey for the picture's mean brightness, within its limits
    // The measured brightness is a few frames old, so after a jump of the camera a guess has to do until it arrives
    if (fresh_ || distance_sq(frame.camera_pos, last_cam_) > 16.0f) settle_ = kSettleFrames;
    if (measured_ > 0.0f || settle_ > 0u) {
        const bool guess = settle_ > kSettleFrames - 5u || measured_ <= 0.0f;
        const float mean = guess ? std::max(0.004f, luma(FieldLight(frame.camera_pos)) * 0.3f * luma(day) + luma(sun) * 0.02f) : measured_;
        const float aim = clamp_val(env_.middle_gray / std::max(mean, 1e-4f), env_.min_exposure, env_.max_exposure);
        if (settle_ > 0u) { exposure_ = aim; --settle_; }
        // In steps of brightness, so that the way from dark to bright takes as long as the way back
        else exposure_ *= std::pow(aim / std::max(exposure_, 1e-4f), 1.0f - std::exp(-dt * 2.3f / std::max(0.05f, env_.exposure_time)));
    }
    if (screen_.glass.z > 0.0f) {
        // The sight has an eye of its own. TC opens it no further than 5, which leaves the tunnels darker than without it;
        // here it opens as far as it takes. The picture has to stay in the lower half of the range before TC raises its
        // contrast and doubles its brightness, or everything ends up in the same green
        constexpr float kMost = 240.0f;
        const float mean = glass_measured_ > 0.0f ? glass_measured_ : measured_ > 0.0f ? measured_ : 0.05f;
        const float aim = clamp_val(kGlassKey * glass_env_.middle_gray / std::max(mean, 1e-5f), glass_env_.min_exposure * kGlassKey, std::max(kMost, glass_env_.max_exposure));
        if (glass_frames_ < 8u || settle_ > 0u) glass_exposure_ = aim;
        else glass_exposure_ *= std::pow(aim / std::max(glass_exposure_, 1e-4f), 1.0f - std::exp(-dt * 2.3f / std::max(0.05f, glass_env_.exposure_time)));
        ++glass_frames_;
    } else {
        glass_frames_ = 0u;
        glass_measured_ = 0.0f;
    }
    Reproject(frame, dt);
    last_cam_ = frame.camera_pos;

    c.on = { 1.0f, t, exposure_, 1.0f / std::max(exposure_, 1e-4f) };
    c.cam = { frame.camera_pos, static_cast<float>(frame_ & 1023u) };
    c.sun_dir = { env_.sun_dir, env_.sun_specular };
    c.sun_color = { sun, luma(sun) > 1e-4f ? 1.0f : 0.0f };
    c.sky_light = { Vec3{ env_.sky_light.x * day.x, env_.sky_light.y * day.y, env_.sky_light.z * day.z }, env_.static_env_scale };
    c.ground_light = { Vec3{ env_.ground_light.x * day.x, env_.ground_light.y * day.y, env_.ground_light.z * day.z }, env_.custom_env_scale };
    c.fog = { env_.fog_start, 1.0f / std::max(1.0f, env_.fog_end - env_.fog_start),
              env_.fog_color_start, 1.0f / std::max(1.0f, env_.fog_color_end - env_.fog_color_start) };
    c.fog_curve = { env_.fog_curve.x, env_.fog_curve.y, env_.fog_curve.z, env_.fog_curve.w };
    c.fog_color = { Vec3{ env_.fog_color.x * day.x, env_.fog_color.y * day.y, env_.fog_color.z * day.z }, 1.0f };
    c.fog_color_curve = { env_.fog_color_curve.x, env_.fog_color_curve.y, env_.fog_color_curve.z, env_.fog_color_curve.w };
    c.sky = { sky, env_.sky_rotation, 1.0f - clamp_val(env_.sun_disc_size, 0.001f, 0.5f), env_.sun_disc_scale };
    c.sky_tint = tint;
    const Vec4& covers = env_.sky_range;
    c.sky_range = { covers.x, 1.0f / std::max(1e-3f, covers.y - covers.x), covers.z, 1.0f / std::max(1e-3f, covers.w - covers.z) };
    c.daylight = { day, haze * clamp_val(OpenSky(frame.camera_pos) * 4.0f, 0.0f, 1.0f) }; // no weather below ground
    const float tilt = deg_to_rad(env_.character_tilt_deg);
    const Vec3 up = normalize(frame.camera_up * std::cos(tilt) - frame.camera_fwd * std::sin(tilt), { 0.0f, 1.0f, 0.0f });
    // In the dark, with a wide open eye, the light on people would make them shine: it only has to set them off
    const float person = lerp(std::min(1.0f, 0.35f / std::max(1e-4f, exposure_ * luma(env_.character_bottom))), 1.0f, env_.character_alone);
    c.character_top = { Vec3{ env_.character_top.x * day.x, env_.character_top.y * day.y, env_.character_top.z * day.z } * person, env_.character_alone };
    c.character_bottom = { Vec3{ env_.character_bottom.x * day.x, env_.character_bottom.y * day.y, env_.character_bottom.z * day.z } * person,
                           env_.heat * 0.2f / std::max(1e-3f, exposure_) }; // as bright in every light, with some room left for shapes
    c.character_up = { up, below_horizon_ };
    c.cloud = { env_.cloud_shadow_coverage, env_.cloud_shadow_exponent, 1.0f / std::max(1.0f, env_.cloud_shadow_size), c.cloud.w };
    c.cloud_move = { std::fmod(t * env_.cloud_shadow_speed.x / std::max(1.0f, env_.cloud_shadow_size), 1.0f),
                     std::fmod(t * env_.cloud_shadow_speed.y / std::max(1.0f, env_.cloud_shadow_size), 1.0f), env_.sky_tiles, storm };
    auto mean_of = [&](int32_t cube) { return cube >= 0 && static_cast<size_t>(cube) < cube_mean_.size() ? cube_mean_[cube] : 1.0f; };
    c.cube_mean = { mean_of(outside_cubes[0]), mean_of(outside_cubes[1]), mean_of(inside_cube), cube_share_ };
    c.tone = { env_.middle_gray, env_.bloom_scale.x, env_.bloom_scale.y, env_.bloom_scale.z };
    c.brightness = { env_.brightness, color_share_ };
    c.contrast = { env_.contrast, color_cubes[0] >= 0 ? color_total_ : 0.0f };
    c.saturation = { env_.saturation, BrightnessExponent(options_.brightness) };
    c.vignette = { env_.vignette_scale.x, env_.vignette_scale.y, env_.vignette_exponent, env_.vignette_opacity * (1.0f - screen_.white) };
    c.vignette_color = { env_.vignette_color, static_cast<float>(width) / static_cast<float>(std::max(1u, height)) };
    c.ao = { env_.ao_radius, env_.ao_contrast, env_.ao_exponent, options_.ambient_occlusion ? 0.0f : 1.0f };
    const TcScreenLook& s = data_->screen;
    const float aspect = c.vignette_color.w;
    if (s.noise_size > 0u) {
        // Its scale is texels of the noise per pixel of a screen of 1080 lines
        const float fit = 1080.0f / static_cast<float>(s.noise_size);
        const auto jump = [&](uint32_t k) { return static_cast<float>(((frame_ + 1u) * k) & 1023u) / 1024.0f; };
        c.grain = { env_.grain, s.noise_mean };
        c.grain_at = { env_.grain_scale.x * fit * aspect, env_.grain_scale.y * fit, jump(389u), jump(631u) };
    }
    c.blood = screen_.blood;
    c.blood_frame = { s.blood_width, s.blood_outer, s.blood_inner, std::max({ c.blood.x, c.blood.y, c.blood.z, c.blood.w }) > 0.002f ? 1.0f : 0.0f };
    c.edges.x = screen_.under_fire;
    c.edges.y = s.blur_size;
    c.edges.w = screen_.black;
    flares_.Collect(frame, env_, luma(sun) > 1e-4f ? clamp_val(luma(sun) / std::max(1e-4f, luma(env_.sun_color)), 0.05f, 1.0f) : 0.0f, exposure_);
    c.flare_count = { static_cast<float>(flares_.lights.size()), static_cast<float>(flares_.pictures.size()), 0.0f, 0.0f };
    std::copy(flares_.lights.begin(), flares_.lights.end(), c.flare_lights);
    std::copy(flares_.pictures.begin(), flares_.pictures.end(), c.flares);
    c.screen = { static_cast<float>(width), static_cast<float>(height), 1.0f / static_cast<float>(std::max(1u, width)), 1.0f / static_cast<float>(std::max(1u, height)) };
    c.glass_ahead = {};
    if (const Vec4& at = screen_.glass; at.z > 0.0f) {
        const TcEnvironment& g = glass_env_;
        const auto by_day = [&](const Vec3& v) { return Vec3{ v.x * day.x, v.y * day.y, v.z * day.z }; };
        const float to_edge = frame.camera_proj.m[1][1] / at.z;
        c.glass_right = { frame.camera_right * to_edge, at.x / at.z };
        c.glass_up = { frame.camera_up * to_edge, at.y / at.z };
        c.glass_ahead = { frame.camera_fwd, 1.0f };
        c.glass_on = { glass_exposure_, at.w, 0.0f, at.z };
        const float sun_left = luma(sun) / std::max(1e-3f, luma(env_.sun_color));
        c.glass_sun = { g.sun_color * std::min(1.0f, sun_left), 0.0f };
        c.glass_sky = { by_day(g.sky_light), 0.0f };
        c.glass_ground = { by_day(g.ground_light), 0.0f };
        // Its green veil and the light on people are meant for an eye no wider open than TC's
        const float tame = std::min(1.0f, g.max_exposure / std::max(glass_exposure_ / kGlassKey, 1e-3f));
        c.glass_fog = { g.fog_start, 1.0f / std::max(1.0f, g.fog_end - g.fog_start), g.fog_color_start, 1.0f / std::max(1.0f, g.fog_color_end - g.fog_color_start) };
        c.glass_fog_curve = { g.fog_curve.x, g.fog_curve.y, g.fog_curve.z, g.fog_curve.w };
        c.glass_fog_color = { g.fog_color * tame, 1.0f };
        c.glass_fog_color_curve = { g.fog_color_curve.x, g.fog_color_curve.y, g.fog_color_curve.z, g.fog_color_curve.w };
        c.glass_top = { g.character_top * tame, saturate(g.heat) };
        c.glass_bottom = { g.character_bottom * tame, 0.0f };
        c.glass_tone = { g.bloom_scale, 0.0f };
        c.glass_brightness = { g.brightness, 0.0f };
        c.glass_contrast = { g.contrast, glass_cube_ >= 0 ? glass_cube_total_ : 0.0f };
        c.glass_saturation = { g.saturation, 0.0f };
        c.glass_vignette = { g.vignette_scale.x, g.vignette_scale.y, g.vignette_exponent, g.vignette_opacity };
        c.glass_vignette_color = { g.vignette_color, 0.0f };
        c.glass_grain = {};
        if (s.noise_size > 0u) {
            const float fit = 1080.0f / static_cast<float>(s.noise_size);
            c.glass_grain = { g.grain * 0.55f, s.noise_mean }; // in a small bright glass TC's own strength looks like bad reception
            c.glass_grain_at = { g.grain_scale.x * fit * aspect, g.grain_scale.y * fit, c.grain_at.z, c.grain_at.w };
        }
    }

    // Lamps: flicker and what has been shot out
    if (frame.piece_mask_version != masks_seen_ || lamp_left_.size() != lamps.size()) {
        masks_seen_ = frame.piece_mask_version;
        OpenWalls(frame.piece_masks);
        lamp_left_.assign(lamps.size(), 1.0f);
        std::vector<const TcLamp*> shown;
        shown.reserve(lamps.size());
        for (const TcLamp& l : data_->lamps) shown.push_back(&l);
        for (const PieceMaskState& m : frame.piece_masks) {
            auto o = std::lower_bound(lamp_owners_.begin(), lamp_owners_.end(), m.placement_idx, [](const LampOwner& a, uint32_t p) { return a.placement < p; });
            for (; o != lamp_owners_.end() && o->placement == m.placement_idx; ++o) {
                const TcLamp& l = data_->lamps[o->lamp];
                const auto shines = [&](const TcLamp& s) { return (m.hidden & s.gone) == s.gone && (m.hidden & s.seen) == 0ull; };
                if ((l.gone | l.seen) != 0ull ? shines(l) : m.hidden == o->whole) continue;
                const auto next = std::find_if(l.after.begin(), l.after.end(), shines);
                if (next != l.after.end()) shown[o->lamp] = &*next;
                else lamp_left_[o->lamp] = std::max(0.0f, lamp_left_[o->lamp] - o->share);
            }
        }
        for (size_t i = 0u; i < shown.size(); ++i) if (shown[i] != lamp_now_[i]) place_lamp(*shown[i], lamps[i]);
        lamp_now_ = std::move(shown);
    }
    for (size_t i = 0u; i < lamps.size(); ++i) {
        const TcLamp& lamp = *lamp_now_[i];
        float k = 1.0f;
        const TcLamp& first = data_->lamps[i];
        const PowerState* const mains = first.section >= 0 && static_cast<size_t>(first.section) < frame.power.size() ? &frame.power[static_cast<size_t>(first.section)] : nullptr;
        lamps[i].flags &= ~2u;
        const auto shine = [&](const Vec3& color, float strength) { // in a colour of its own
            lamps[i].glow = strength;
            lamps[i].color[0] = color.x * strength;
            lamps[i].color[1] = color.y * strength;
            lamps[i].color[2] = color.z * strength;
            lamps[i].flags |= 2u;
        };
        if (first.duty == TcLamp::Duty::Beacon) {
            // Green; and while the current is off it blinks red, twice and a pause
            const float at = std::fmod(t, 1.6f), r = mains != nullptr && mains->off ? 5.0f : 1.6f;
            lamps[i].inv_radius_term = 1.0f / (r * r + first.falloff_offset);
            if (mains != nullptr && mains->off) shine({ 2.6f, 0.10f, 0.05f }, at < 0.14f || (at > 0.32f && at < 0.46f) ? 1.0f : 0.03f);
            else shine(first.color, 0.5f * (mains != nullptr ? PowerLamp(*mains, static_cast<uint32_t>(i)) : 1.0f));
            continue;
        }
        if (first.duty == TcLamp::Duty::Emergency && mains != nullptr && mains->off && mains->since > 1.4f && lamp_left_[i] > 0.01f) {
            // The emergency light in its place: a slow red pulse, and one in four is a tube that does not get going
            const float comes = saturate((mains->since - 1.4f) * 1.5f), a = PowerChance(static_cast<uint32_t>(i), 5u);
            if (a < 0.25f) {
                const uint32_t w = static_cast<uint32_t>(t * 13.0f);
                const bool tries = PowerChance(static_cast<uint32_t>(i) * 7u + 1u, static_cast<uint32_t>(t * 0.8f)) < 0.45f;
                shine({ 2.2f, 2.5f, 2.8f }, comes * (tries && PowerChance(static_cast<uint32_t>(i) * 7u + 2u, w) < 0.5f ? 1.0f : 0.03f));
            } else {
                const float wave = 0.5f + 0.5f * std::sin(t * 3.0f + a * 20.0f);
                shine({ 3.4f, 0.16f, 0.07f }, comes * (0.14f + 0.86f * wave * wave));
            }
            lamps[i].inv_radius_term = 1.0f / (lamp.radius * lamp.radius + lamp.falloff_offset);
            continue;
        }
        if (lamp.flicker >= 0 && static_cast<size_t>(lamp.flicker) < data_->flickers.size()) {
            const TcFlicker& f = data_->flickers[lamp.flicker];
            const float at = std::fmod(t + lamp.flicker_phase, std::max(0.05f, f.length));
            float v = f.keys.empty() ? lamp.base_intensity : f.keys[0].y;
            for (const Vec2& key : f.keys) { if (key.x > at) break; v = key.y; }
            k = lamp.base_intensity > 1e-4f ? v / lamp.base_intensity : 0.0f;
        }
        k *= lamp_left_[i] < 0.01f ? 0.0f : lamp_left_[i];
        if (mains != nullptr) k *= PowerLamp(*mains, static_cast<uint32_t>(i));
        const float whole = data_->lamps[i].base_intensity;
        lamps[i].glow = clamp_val(&lamp == &data_->lamps[i] || whole <= 0.0f ? k : k * lamp.base_intensity / whole, 0.0f, 4.0f);
        lamps[i].color[0] = lamp.color.x * k;
        lamps[i].color[1] = lamp.color.y * k;
        lamps[i].color[2] = lamp.color.z * k;
        lamps[i].inv_radius_term = 1.0f / (lamp.radius * lamp.radius + lamp.falloff_offset);
    }
    // Those the level's own machines play with. One that shines less far looks weaker everywhere.
    for (const TcFxLamp& l : frame.fx.lamps) {
        if (l.lamp < 0 || static_cast<size_t>(l.lamp) >= lamps.size() || lamp_left_[static_cast<size_t>(l.lamp)] < 0.01f) continue;
        const TcLamp& lamp = data_->lamps[static_cast<size_t>(l.lamp)];
        if (lamp_now_[static_cast<size_t>(l.lamp)] != &lamp) continue;
        TcLampGpu& g = lamps[static_cast<size_t>(l.lamp)];
        if ((g.flags & 2u) != 0u) continue; // an emergency light by now
        if (l.intensity >= 0.0f) {
            float k = lamp.base_intensity > 1e-4f ? lamp_left_[static_cast<size_t>(l.lamp)] * l.intensity / lamp.base_intensity : 0.0f;
            if (lamp.section >= 0 && static_cast<size_t>(lamp.section) < frame.power.size()) k *= PowerLamp(frame.power[static_cast<size_t>(lamp.section)], static_cast<uint32_t>(l.lamp));
            g.glow = clamp_val(k, 0.0f, 4.0f);
            g.color[0] = lamp.color.x * k;
            g.color[1] = lamp.color.y * k;
            g.color[2] = lamp.color.z * k;
        }
        if (l.radius >= 0.0f) {
            const float r = std::min(l.radius, lamp.radius);
            g.inv_radius_term = 1.0f / std::max(1e-4f, r * r + lamp.falloff_offset);
        }
    }
    fresh_ = false;
    ++frame_;
}

} // namespace turncoat::render

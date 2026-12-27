#include "tc_flares.h"

#include <algorithm>
#include <cmath>

namespace turncoat::render {

namespace {

constexpr float kSunMetres = 10000.0f; // how far away the disc is thought to be whose size the environments give

float value(const TcCurve& c, float t) { return std::max(0.0f, ((c.x * t + c.y) * t + c.z) * t + c.w); }

} // namespace

void TcFlares::SetLevel(const LoadedLevel& level) {
    data_ = level.tc_look;
    lights.clear();
    pictures.clear();
}

void TcFlares::Add(const std::vector<TcFlareElement>& elements, const Vec2& at, float radius, float ahead, float distance, float facing, float strength) {
    if (elements.empty() || lights.size() >= kMaxLights || pictures.size() + elements.size() > kMaxPictures) return;
    const float light = static_cast<float>(lights.size());
    const float aside = std::min(1.0f, std::sqrt((at.x - 0.5f) * (at.x - 0.5f) + (at.y - 0.5f) * (at.y - 0.5f)) * 2.0f);
    const size_t before = pictures.size();
    for (const TcFlareElement& e : elements) {
        const TcFlareLook& l = data_->flare_looks[static_cast<size_t>(e.look)];
        const float far_size = std::min(1.0f, distance / e.size_distance_max), far_alpha = std::min(1.0f, distance / e.alpha_distance_max);
        const float size = value(e.size_screen, aside) * value(e.size_angle, facing) * value(e.size_distance, far_size);
        const float alpha = std::min(1.0f, value(e.alpha_screen, aside)) * std::min(1.0f, value(e.alpha_angle, facing)) *
                            std::min(1.0f, value(e.alpha_distance, far_alpha));
        if (size < 1e-3f || alpha < 5e-4f) continue;
        TcFlareGpu g{};
        g.at[0] = lerp(at.x, 0.5f, e.ray_distance);
        g.at[1] = lerp(at.y, 0.5f, e.ray_distance);
        g.half[0] = e.size.x * size * 0.5f;
        g.half[1] = e.size.y * size * 0.5f;
        g.turn_a = l.turn_a * aside;
        g.turn_b = l.turn_b * aside;
        g.light = light;
        g.alpha = alpha;
        const Vec3 a = l.tint_a * strength, b = l.tint_b * strength;
        g.tint_a[0] = a.x; g.tint_a[1] = a.y; g.tint_a[2] = a.z;
        g.tint_b[0] = b.x; g.tint_b[1] = b.y; g.tint_b[2] = b.z;
        g.picture = static_cast<float>(l.picture);
        g.dirt = static_cast<float>(l.dirt);
        g.size_covered = { e.size_occluder.x, e.size_occluder.y, e.size_occluder.z, e.size_occluder.w };
        g.alpha_covered = { e.alpha_occluder.x, e.alpha_occluder.y, e.alpha_occluder.z, e.alpha_occluder.w };
        g.redder = l.redder;
        g.dirt_share = l.dirt_share;
        g.limit = l.limit;
        pictures.push_back(g);
    }
    if (pictures.size() > before) lights.push_back({ at.x, at.y, radius, ahead });
}

void TcFlares::Collect(const RenderFrameData& f, const TcEnvironment& env, float sun, float exposure) {
    lights.clear();
    pictures.clear();
    if (!data_ || data_->flare_picture_count == 0u) return;
    const float lens = std::abs(f.camera_proj.m[1][1]) * 0.5f; // heights of the screen per metre one metre away
    const auto place = [&](const Vec3& p, Vec2& at) {
        const Mat4& m = f.camera_view_proj;
        const float w = p.x * m.m[0][3] + p.y * m.m[1][3] + p.z * m.m[2][3] + m.m[3][3];
        if (w < 0.05f) return false;
        at = { (p.x * m.m[0][0] + p.y * m.m[1][0] + p.z * m.m[2][0] + m.m[3][0]) / w * 0.5f + 0.5f,
               0.5f - (p.x * m.m[0][1] + p.y * m.m[1][1] + p.z * m.m[2][1] + m.m[3][1]) / w * 0.5f };
        return at.x > -0.1f && at.x < 1.1f && at.y > -0.1f && at.y < 1.1f;
    };

    Vec2 at{};
    if (sun > 0.0f && !env.flares.empty() && place(f.camera_pos + env.sun_dir * kSunMetres, at)) {
        Add(env.flares, at, env.sun_occluder * 0.5f / kSunMetres * lens, 0.8f * f.far_plane, 0.0f, 1.0f, sun);
    }

    if (f.gun_lights.empty()) return;
    struct Found {
        float distance, ahead, facing;
        Vec2 at;
        const GunLight* of;
        // A scope far away is still worth a place before one more lamp
        float Turn() const { return of->kind == GunLight::Kind::Glint ? distance * 0.5f : distance; }
    };
    std::vector<Found> found;
    for (const GunLight& l : f.gun_lights) {
        const Vec3 to = f.camera_pos - l.pos;
        const float away = length(to);
        const float facing = dot(l.dir, to) / std::max(away, 0.05f);
        if (facing < 0.2f || !place(l.pos, at)) continue;
        found.push_back({ away, dot(l.pos - f.camera_pos, f.camera_fwd), facing, at, &l });
    }
    // Those behind walls come last, there may be more than fit
    std::sort(found.begin(), found.end(), [](const Found& a, const Found& b) { return a.of->seen != b.of->seen ? a.of->seen : a.Turn() < b.Turn(); });
    // A wide open eye is blinded more, though not in step: the picture would only be white
    const float dark = std::pow(std::max(1e-3f, exposure), 0.3f);
    // The first one blinds most; a whole crowd is not a hundred times as bright
    float share = dark;
    for (const Found& l : found) {
        const bool glint = l.of->kind == GunLight::Kind::Glint;
        const TcFlare& flare = glint ? data_->glint : l.of->kind == GunLight::Kind::Lamp ? data_->torch : data_->laser;
        const size_t before = lights.size();
        Add(flare.elements, l.at, flare.occluder_size * 0.5f / std::max(0.3f, l.distance) * lens, l.ahead, std::max(0.01f, l.distance), l.facing, glint ? dark : share);
        if (lights.size() > before && !glint) share *= 0.7f;
    }
}

} // namespace turncoat::render

#pragma once

#include "../core/math.h"
#include "../core/types.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace turncoat::sim {

// ============================================================================
// Turncoat / Turncoat Layered Explosion VFX Choreography
//
// Reusable, thread-safe, zero-allocation emitter shared by grenades, M320,
// SMAW/RPG rockets, tank shells, C4, AT mines, claymores, artillery, and
// vehicle detonations.
//
// Six synchronized physical layers:
//   1. Brief blinding white-hot plasma flash core (0.08..0.16s, tight radius)
//   2. 4..8 turbulent curling fireball plumes rising & expanding (staggered ages)
//   3. Dense billowing dark charcoal-black smoke mushroom / column (2.2..4.5s)
//   4. High-velocity upward dirt/earth/sand geyser cone (or tall water plume!)
//   5. 14..28 blazing incandescent shrapnel spark streaks with gravity
//   6. Fast low-lying horizontal shockwave dust / mist skirt along the ground
//   + Physical 3D tumbling rubble & glowing metal shrapnel debris burst
// ============================================================================

struct ExplosionParticleSpec {
    Vec3 pos{};
    Vec3 vel{};
    Vec4 color{ 1.0f, 0.6f, 0.2f, 1.0f };
    float size = 1.0f;
    float growth = 1.0f;
    float life = 0.6f;
    float initial_age = 0.0f;
    float rotation = 0.0f;
    float emissive = 1.0f;
    float drag = 2.0f;
    float gravity = 0.0f; // >0 downward gravity, <0 buoyant upward lift
    ParticleType type = ParticleType::ExplosionFire;
};

struct ExplosionDebrisSpec {
    Vec3 origin{};
    Vec3 normal_hint{ 0.0f, 1.0f, 0.0f };
    uint32_t count = 16u;
    float speed_min = 6.0f;
    float speed_max = 18.0f;
    uint32_t kind_mode = 2u; // 0=Concrete+Brick, 1=ScorchedMetal+Ember, 2=MixedCollapse
    float scale_mult = 1.0f;
};

namespace explosion_fx_detail {

inline uint64_t next_u64(uint64_t& state) {
    uint64_t x = state;
    if (x == 0u) x = 0x9E3779B97F4A7C15ULL;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    state = x;
    return x * 0x2545F4914F6CDD1DULL;
}

inline float next_f01(uint64_t& state) {
    return static_cast<float>((next_u64(state) >> 40) & 0xFFFFFFu) * (1.0f / 16777216.0f);
}

inline float rand_signed(uint64_t& state) {
    return next_f01(state) * 2.0f - 1.0f;
}

inline float rand_range(uint64_t& state, float lo, float hi) {
    return lo + (hi - lo) * next_f01(state);
}

} // namespace explosion_fx_detail

template <typename EmitParticleFn, typename EmitDebrisFn>
inline void EmitTcExplosion(
    const Vec3& pos,
    float radius,
    float intensity,
    bool is_water,
    uint64_t& rng,
    EmitParticleFn&& emit_particle_fn,
    EmitDebrisFn&& emit_debris_fn,
    const Vec3& surface_normal = { 0.0f, 1.0f, 0.0f })
{
    using namespace explosion_fx_detail;

    const float eff_radius = clamp_val(radius, 2.5f, 34.0f);
    const float eff_int    = clamp_val(intensity, 0.35f, 2.25f);
    // Normalized blast size factor: ~0.55 grenade (5m), ~1.0 rocket/C4 (10m), ~1.8 heavy tank/bomb (20m+)
    const float scale      = clamp_val((eff_radius / 10.0f) * (0.65f + 0.35f * eff_int), 0.42f, 2.35f);

    const Vec3 up_n   = normalize(surface_normal, { 0.0f, 1.0f, 0.0f });
    const Vec3 ref_ax = (std::abs(up_n.y) < 0.90f) ? Vec3{ 0.0f, 1.0f, 0.0f } : Vec3{ 1.0f, 0.0f, 0.0f };
    const Vec3 tan1   = normalize(cross(ref_ax, up_n), { 1.0f, 0.0f, 0.0f });
    const Vec3 tan2   = normalize(cross(up_n, tan1),   { 0.0f, 0.0f, 1.0f });

    auto emit_p = [&](const ExplosionParticleSpec& spec) {
        emit_particle_fn(spec);
    };

    // ------------------------------------------------------------------------
    // Layer 1: Brief Blinding White-Hot Plasma Flash Core (0.08..0.16s)
    // ------------------------------------------------------------------------
    {
        const int flash_n = (scale >= 1.25f) ? 2 : 1;
        for (int i = 0; i < flash_n; ++i) {
            ExplosionParticleSpec fl{};
            fl.pos         = pos + up_n * (0.28f + 0.25f * static_cast<float>(i)) * scale
                                 + (tan1 * rand_signed(rng) + tan2 * rand_signed(rng)) * (0.18f * scale);
            fl.vel         = up_n * (1.2f * scale);
            fl.color       = is_water ? Vec4{ 0.96f, 0.95f, 0.88f, 0.88f }
                                      : Vec4{ 1.00f, 0.96f, 0.84f, 0.98f };
            fl.size        = rand_range(rng, 1.15f, 1.75f) * scale;
            fl.growth      = 6.8f * scale;
            fl.life        = rand_range(rng, 0.08f, 0.16f);
            fl.initial_age = 0.0f;
            fl.rotation    = next_f01(rng) * kTwoPi;
            fl.emissive    = is_water ? (5.2f * eff_int) : (8.5f * eff_int);
            fl.drag        = 3.5f;
            fl.gravity     = -1.5f;
            fl.type        = ParticleType::ExplosionFire;
            emit_p(fl);
        }
    }

    // ------------------------------------------------------------------------
    // Layer 2: 4..8 Turbulent Curling Fireball Plumes (staggered rotations/ages)
    // ------------------------------------------------------------------------
    {
        const int base_fire = is_water ? 3 : static_cast<int>(std::lround(lerp(4.0f, 8.0f, saturate((scale - 0.45f) / 1.45f))));
        const int fire_n    = clamp_val(base_fire, is_water ? 2 : 4, 8);
        for (int i = 0; i < fire_n; ++i) {
            const float fi  = static_cast<float>(i) / static_cast<float>(std::max(1, fire_n));
            const float az  = fi * kTwoPi + rand_signed(rng) * 0.42f;
            const float rad = rand_range(rng, 0.18f, 0.85f) * scale;
            const Vec3  lat = tan1 * std::cos(az) + tan2 * std::sin(az);

            ExplosionParticleSpec fp{};
            fp.pos         = pos + lat * rad + up_n * (rand_range(rng, 0.25f, 1.15f) * scale);
            fp.vel         = lat * (rand_range(rng, 2.2f, 6.2f) * scale)
                           + up_n * (rand_range(rng, 3.8f, 10.8f) * scale);
            // Vary tint subtly between bright golden core lobes and deeper soot-edged amber lobes
            const bool hot_lobe = (i < 2);
            fp.color       = hot_lobe ? Vec4{ 1.00f, 0.78f, 0.26f, 0.96f }
                                      : Vec4{ 0.98f, 0.44f, 0.10f, 0.94f };
            fp.size        = rand_range(rng, 1.55f, 2.75f) * scale;
            fp.growth      = rand_range(rng, 3.2f, 5.8f) * scale;
            fp.life        = is_water ? rand_range(rng, 0.30f, 0.55f)
                                      : rand_range(rng, 0.58f, 1.18f) * (0.82f + 0.22f * scale);
            // Stagger initial age slightly so adjacent plumes span plasma -> flame -> dark soot shell!
            fp.initial_age = hot_lobe ? 0.0f : (next_f01(rng) * 0.14f * fp.life);
            fp.rotation    = next_f01(rng) * kTwoPi;
            fp.emissive    = (hot_lobe ? 6.6f : 4.8f) * clamp_val(eff_int, 0.75f, 1.45f);
            fp.drag        = rand_range(rng, 1.85f, 2.65f);
            fp.gravity     = -rand_range(rng, 3.2f, 5.0f); // Buoyant thermal updraft
            fp.type        = ParticleType::ExplosionFire;
            emit_p(fp);
        }
    }

    // ------------------------------------------------------------------------
    // Layer 3: Dense Billowing Dark Charcoal-Black Smoke Mushroom / Column (2.2..4.5s)
    // ------------------------------------------------------------------------
    {
        const int smoke_n = clamp_val(static_cast<int>(std::lround(lerp(6.0f, 12.0f, saturate((scale - 0.45f) / 1.55f)))), 6, 12);
        for (int i = 0; i < smoke_n; ++i) {
            const bool  is_cap = (i >= smoke_n / 2);
            const float az     = next_f01(rng) * kTwoPi;
            const float rad    = (is_cap ? rand_range(rng, 0.40f, 1.45f) : rand_range(rng, 0.15f, 0.75f)) * scale;
            const Vec3  lat    = tan1 * std::cos(az) + tan2 * std::sin(az);

            ExplosionParticleSpec sm{};
            sm.pos         = pos + lat * rad + up_n * ((is_cap ? rand_range(rng, 1.1f, 2.5f) : rand_range(rng, 0.35f, 1.2f)) * scale);
            sm.vel         = lat * (rand_range(rng, is_cap ? 1.6f : 0.7f, is_cap ? 4.4f : 2.2f) * scale)
                           + up_n * (rand_range(rng, is_cap ? 3.2f : 2.0f, is_cap ? 6.8f : 4.2f) * scale);
            if (is_water) {
                const float v = rand_range(rng, 0.76f, 0.90f);
                sm.color = Vec4{ v * 0.94f, v * 0.98f, v, rand_range(rng, 0.62f, 0.78f) };
            } else {
                // Deep oily charcoal soot in the stem & rising mushroom cap (sRGB -> converted to linear in shader!)
                const float base = is_cap ? rand_range(rng, 0.085f, 0.155f) : rand_range(rng, 0.045f, 0.105f);
                sm.color = Vec4{ base * 1.04f, base * 0.98f, base * 0.92f, rand_range(rng, 0.82f, 0.94f) };
            }
            sm.size        = rand_range(rng, is_cap ? 2.1f : 1.5f, is_cap ? 3.4f : 2.5f) * scale;
            sm.growth      = rand_range(rng, 2.2f, 4.2f) * scale;
            sm.life        = rand_range(rng, 2.2f, 4.5f);
            sm.initial_age = next_f01(rng) * 0.18f;
            sm.rotation    = next_f01(rng) * kTwoPi;
            sm.emissive    = 0.0f;
            sm.drag        = rand_range(rng, 1.05f, 1.55f);
            sm.gravity     = -rand_range(rng, 1.0f, 1.85f); // Slow buoyant mushroom rise
            sm.type        = ParticleType::Smoke;
            emit_p(sm);
        }
    }

    // ------------------------------------------------------------------------
    // Layer 4: High-Velocity Upward Dirt/Earth/Sand Geyser Cone (or Water Plume!)
    // ------------------------------------------------------------------------
    {
        const int geyser_n = is_water
            ? clamp_val(static_cast<int>(std::lround(lerp(10.0f, 18.0f, saturate((scale - 0.45f) / 1.45f)))), 10, 18)
            : clamp_val(static_cast<int>(std::lround(lerp(6.0f, 12.0f, saturate((scale - 0.45f) / 1.45f)))), 6, 12);

        for (int i = 0; i < geyser_n; ++i) {
            const float az     = next_f01(rng) * kTwoPi;
            const float cone_r = rand_range(rng, 0.08f, is_water ? 0.34f : 0.44f);
            const Vec3  lat    = tan1 * std::cos(az) + tan2 * std::sin(az);
            const Vec3  dir    = normalize(up_n + lat * cone_r, up_n);

            ExplosionParticleSpec gp{};
            gp.pos         = pos + lat * (rand_range(rng, 0.12f, 0.65f) * scale) + up_n * (0.20f * scale);
            const float spd = is_water
                ? rand_range(rng, 11.5f, 26.0f) * (0.72f + 0.35f * scale)
                : rand_range(rng,  8.5f, 21.0f) * (0.72f + 0.35f * scale);
            gp.vel         = dir * spd;

            if (is_water) {
                gp.color    = Vec4{ rand_range(rng, 0.80f, 0.92f),
                                    rand_range(rng, 0.90f, 0.97f),
                                    rand_range(rng, 0.94f, 1.00f),
                                    rand_range(rng, 0.78f, 0.92f) };
                gp.size     = rand_range(rng, 1.15f, 2.25f) * scale;
                gp.growth   = rand_range(rng, 2.6f, 4.8f) * scale;
                gp.life     = rand_range(rng, 1.25f, 2.45f);
                gp.drag     = rand_range(rng, 0.95f, 1.45f);
                gp.gravity  = rand_range(rng, 15.5f, 19.5f);
                gp.type     = ParticleType::WaterSplash;
            } else {
                // Rich dark kicked-up soil / sand / crushed concrete geyser column
                const bool dark_soil = (i & 1) == 0;
                gp.color    = dark_soil
                    ? Vec4{ rand_range(rng, 0.18f, 0.27f), rand_range(rng, 0.15f, 0.22f), rand_range(rng, 0.11f, 0.16f), rand_range(rng, 0.84f, 0.94f) }
                    : Vec4{ rand_range(rng, 0.34f, 0.46f), rand_range(rng, 0.29f, 0.39f), rand_range(rng, 0.21f, 0.29f), rand_range(rng, 0.78f, 0.88f) };
                gp.size     = rand_range(rng, 1.05f, 1.95f) * scale;
                gp.growth   = rand_range(rng, 1.8f, 3.4f) * scale;
                gp.life     = rand_range(rng, 1.05f, 2.15f);
                gp.drag     = rand_range(rng, 1.15f, 1.75f);
                gp.gravity  = rand_range(rng, 13.5f, 17.8f);
                gp.type     = ParticleType::DirtPuff;
            }
            gp.initial_age = 0.0f;
            gp.rotation    = next_f01(rng) * kTwoPi;
            gp.emissive    = 0.0f;
            emit_p(gp);
        }
    }

    // ------------------------------------------------------------------------
    // Layer 5: 14..28 Blazing Incandescent Shrapnel Spark Streaks with Gravity
    // ------------------------------------------------------------------------
    {
        const int spark_n = is_water
            ? clamp_val(static_cast<int>(std::lround(lerp(4.0f, 8.0f, saturate((scale - 0.45f) / 1.45f)))), 4, 8)
            : clamp_val(static_cast<int>(std::lround(lerp(14.0f, 28.0f, saturate((scale - 0.45f) / 1.45f)))), 14, 28);

        for (int i = 0; i < spark_n; ++i) {
            const float az   = next_f01(rng) * kTwoPi;
            const float elev = rand_range(rng, 0.18f, 1.25f);
            const Vec3  lat  = tan1 * std::cos(az) + tan2 * std::sin(az);
            const Vec3  dir  = normalize(lat * std::cos(elev) + up_n * std::sin(elev), up_n);
            const float spd  = rand_range(rng, 13.5f, 36.0f) * (0.72f + 0.34f * scale);

            ExplosionParticleSpec sp{};
            sp.pos         = pos + dir * (rand_range(rng, 0.15f, 0.70f) * scale) + up_n * 0.25f;
            sp.vel         = dir * spd;
            const bool white_hot = (i % 3) == 0;
            sp.color       = white_hot ? Vec4{ 1.00f, 0.88f, 0.48f, 0.98f }
                                       : Vec4{ 1.00f, 0.58f, 0.16f, 0.96f };
            // Strictly cap spark billboard size <= 0.36m so every shrapnel streak stays razor-thin (NEVER a round fireball!)
            sp.size        = clamp_val(rand_range(rng, 0.16f, 0.32f) * clamp_val(scale, 0.75f, 1.15f), 0.15f, 0.36f);
            sp.growth      = -0.14f;
            sp.life        = is_water ? rand_range(rng, 0.22f, 0.48f)
                                      : rand_range(rng, 0.45f, 1.22f);
            sp.initial_age = 0.0f;
            sp.rotation    = std::atan2(dir.y, std::sqrt(dir.x * dir.x + dir.z * dir.z)) + az * 0.25f;
            sp.emissive    = (white_hot ? 8.2f : 6.0f) * clamp_val(eff_int, 0.8f, 1.4f);
            sp.drag        = rand_range(rng, 0.80f, 1.35f);
            sp.gravity     = rand_range(rng, 15.0f, 22.0f);
            sp.type        = ParticleType::SparkBlood;
            emit_p(sp);
        }
    }

    // ------------------------------------------------------------------------
    // Layer 6: Chaotic Low-Lying Horizontal Shockwave Dust / Mist Skirt Along Ground
    // ------------------------------------------------------------------------
    {
        const int skirt_n = clamp_val(static_cast<int>(std::lround(lerp(8.0f, 14.0f, saturate((scale - 0.45f) / 1.45f)))), 8, 14);
        for (int i = 0; i < skirt_n; ++i) {
            // Heavy azimuth jitter + speed spread breaks up any geometric ring look into organic dust gusts!
            const float az  = (static_cast<float>(i) / static_cast<float>(skirt_n)) * kTwoPi + rand_signed(rng) * 0.48f;
            const Vec3  lat = tan1 * std::cos(az) + tan2 * std::sin(az);

            ExplosionParticleSpec sk{};
            sk.pos         = pos + lat * (rand_range(rng, 0.30f, 1.75f) * scale) + up_n * (rand_range(rng, 0.18f, 0.72f) * scale);
            sk.vel         = lat * (rand_range(rng, 5.5f, 21.5f) * (0.72f + 0.34f * scale))
                           + up_n * (rand_range(rng, 0.25f, 1.85f) * scale);
            if (is_water) {
                sk.color   = Vec4{ 0.84f, 0.93f, 0.98f, rand_range(rng, 0.52f, 0.70f) };
                sk.type    = ParticleType::WaterSplash;
            } else {
                sk.color   = Vec4{ rand_range(rng, 0.38f, 0.52f),
                                   rand_range(rng, 0.33f, 0.45f),
                                   rand_range(rng, 0.25f, 0.35f),
                                   rand_range(rng, 0.44f, 0.62f) };
                sk.type    = ParticleType::DirtPuff;
            }
            sk.size        = rand_range(rng, 0.95f, 2.35f) * scale;
            sk.growth      = rand_range(rng, 2.2f, 4.4f) * scale;
            sk.life        = rand_range(rng, 0.72f, 1.55f);
            sk.initial_age = next_f01(rng) * 0.22f;
            sk.rotation    = next_f01(rng) * kTwoPi;
            sk.emissive    = 0.0f;
            sk.drag        = rand_range(rng, 2.25f, 3.45f); // Rapid blast-front deceleration along ground
            sk.gravity     = 0.35f;
            emit_p(sk);
        }
    }

    // ------------------------------------------------------------------------
    // Physical 3D Tumbling Rubble & Flaming Shrapnel Chunks Callback
    // ------------------------------------------------------------------------
    if (!is_water) {
        ExplosionDebrisSpec db{};
        db.origin      = pos + up_n * 0.25f;
        db.normal_hint = up_n;
        db.count       = static_cast<uint32_t>(clamp_val(static_cast<int>(std::lround(lerp(14.0f, 40.0f, saturate((scale - 0.45f) / 1.45f)))), 14, 40));
        db.speed_min   = 5.5f + 2.5f * scale;
        db.speed_max   = 15.0f + 7.5f * scale;
        db.kind_mode   = (eff_int >= 1.25f || eff_radius >= 14.0f) ? 1u : 2u;
        db.scale_mult  = clamp_val(0.78f + 0.28f * scale, 0.72f, 1.35f);
        emit_debris_fn(db);
    }
}

} // namespace turncoat::sim

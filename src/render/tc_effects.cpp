#include "tc_effects.h"

#include "../core/stage_clock.h"
#include "helpers.h"
#include "../core/tc_arsenal.h"
#include "../core/tc_held_model.h"
#include "../core/tc_opened.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>

namespace turncoat::render {
namespace {

constexpr uint32_t kMaxParticles = 6000u;
constexpr uint32_t kMaxSources = 1600u;
constexpr size_t kMaxMarks = 2048u;
constexpr uint32_t kMaxMeshes = 260u;
constexpr float kThinInside = 0.25f;  // of the smoke of a bank is left for somebody who looks out of it
constexpr float kGlowOfFire = 0.35f;  // light on the smoke right at the flames
constexpr float kAirReach = 320.0f;        // m: there is room for everything
constexpr float kSameBlast = 0.2f;         // m: a mark of the match and the blast that left it
constexpr float kLingers = 3.0f;           // s: still there when somebody turns round
constexpr float kFlash = 0.25f;            // particles times seconds: so little hardly fills the air
constexpr size_t kMaxLeft = 400u;          // emitters that burn on where something was blown up
constexpr size_t kMaxHeard = 64u;          // of the places they are at
constexpr float kForever = 1e5f;           // seconds: it has been there since the level began
constexpr size_t kMaxLights = 20u;
constexpr uint32_t kMeshIds = 0x40000000u; // MeshInstance::id of everything from here on belongs to particles
constexpr uint32_t kFlyingIds = 0x80000000u; // ... and from here on to planes and missiles
constexpr uint32_t kThingIds = 0x3F2A0000u; // what stands in the level and is shown and hidden by its machines; casts shadows

// TC says of every part of an effect for which computers it is meant, so LOW and MEDIUM show what its artists made for slow ones.
// Below ULTRA effects also begin nearer to the camera.
struct EffectsLevel {
    uint8_t computer;
    float reach;                          // share of the usual one
    size_t lights;
    uint32_t meshes;
};
const EffectsLevel& LevelOf(Quality q) {
    static constexpr EffectsLevel kLevels[4] = {
        { TcFxEffect::kLowEndPc, 0.45f, 8u, 80u },
        { TcFxEffect::kMediumPc, 0.6f, 12u, 140u },
        { TcFxEffect::kHighEndPc, 0.75f, 16u, 200u },
        { TcFxEffect::kHighEndPc, 1.0f, kMaxLights, kMaxMeshes },
    };
    return kLevels[static_cast<size_t>(q)];
}

bool IsOurs(const MeshInstance& m) { return m.id >= kMeshIds || (m.id & 0xFFFF0000u) == kThingIds; }

// The same number for the same particle every time, 0..1
float Hash01(uint32_t seed, uint32_t slot) {
    uint32_t h = seed ^ (slot * 0x9E3779B1u);
    h ^= h >> 16; h *= 0x7FEB352Du;
    h ^= h >> 15; h *= 0x846CA68Bu;
    h ^= h >> 16;
    return static_cast<float>(h >> 8) * (1.0f / 16777216.0f);
}

Mat4 FromAxes(const Vec3& x, const Vec3& y, const Vec3& z, const Vec3& pos) {
    Mat4 m;
    m.m[0][0] = x.x; m.m[0][1] = x.y; m.m[0][2] = x.z;
    m.m[1][0] = y.x; m.m[1][1] = y.y; m.m[1][2] = y.z;
    m.m[2][0] = z.x; m.m[2][1] = z.y; m.m[2][2] = z.z;
    m.m[3][0] = pos.x; m.m[3][1] = pos.y; m.m[3][2] = pos.z;
    return m;
}
Vec3 Row(const Mat4& m, int r) { return { m.m[r][0], m.m[r][1], m.m[r][2] }; }

void Across(const Vec3& dir, Vec3& x, Vec3& z) {
    const Vec3 ref = std::fabs(dir.y) < 0.95f ? Vec3{ 0.0f, 1.0f, 0.0f } : Vec3{ 1.0f, 0.0f, 0.0f };
    x = normalize(cross(ref, dir), { 1.0f, 0.0f, 0.0f });
    z = cross(x, dir);
}

// Local up along dir, turned around it by an angle
Mat4 Upright(const Vec3& pos, const Vec3& dir, float turn) {
    const Vec3 y = normalize(dir);
    Vec3 x0, z0;
    Across(y, x0, z0);
    const Vec3 x = x0 * std::cos(turn) + z0 * std::sin(turn);
    return FromAxes(x, y, cross(x, y), pos);
}

float Largest(const TcFxTrack& t) {
    float r = std::fabs(t.v[0]);
    if (t.clock != TcFxClock::Fixed) for (float v : t.v) r = std::max(r, std::fabs(v));
    return r * std::max(std::fabs(t.lo), std::fabs(t.hi));
}
bool IsZero(const TcFxTrack& t) { return Largest(t) < 1e-6f; }

// Without a lifetime of its own it works for as long as what it belongs to is there
bool GoesOn(const TcFxEmitter& e) { return e.loop || e.lifetime <= 0.0f; }

// What is brighter than a picture without an adapting eye can bear keeps its colour, and only the brightest turns paler
Vec3 Glow(const Vec3& c) {
    constexpr float kMost = 12.0f;
    const float over = std::max(c.x, std::max(c.y, c.z)) / kMost;
    if (over <= 1.0f) return c;
    return lerp(c / over, Vec3{ kMost, kMost, kMost }, 0.22f * (1.0f - 1.0f / over));
}

constexpr uint32_t kGrenadeTrail = TcName("fx/weapons/grenades/trail/fx_grenade_trail");
constexpr uint32_t kShellTrail = TcName("fx/weapons/trails/fx_trail_thinsmoke_mortar");
constexpr uint32_t kRocketTrail = TcName("fx/weapons/trails/fx_trail_thinsmoke");
constexpr uint32_t kBolt = TcName("fx/dlc/xp4/weapons/tracers/crossbow/fx_dlc_xp4_crossbow_bolt_tracer_basic"); // the bolt itself
constexpr uint32_t kExplosiveBolt = TcName("fx/dlc/xp4/weapons/tracers/crossbow/fx_dlc_xp4_crossbow_bolt_tracer_he");
constexpr uint32_t kRocketEngine = TcName("fx/weapons/trailengine/fx_trailengine_smallmissile");
constexpr uint32_t kMissileTrail = TcName("fx/weapons/trails/fx_trail_thinsmoke_longlived");           // TrailEffect of fim92_projectile,
constexpr uint32_t kHeavyMissileTrail = TcName("fx/weapons/trails/fx_trail_thicksmoke_longlived");     // of fgm148_projectile,
constexpr uint32_t kMissileEngine = TcName("fx/weapons/trailengine/fx_trailengine_generic");           // EngineEffect of both
constexpr uint32_t kSmoke = TcName("fx/vehicles/misc/fx_40mm_smoke");
constexpr uint32_t kTorch = TcName("fx/weapons/gadgets/repairtool/fx_repairtool_torch");
constexpr uint32_t kTorchHit = TcName("fx/weapons/gadgets/repairtool/fx_repairtool_damageeffect");
constexpr uint32_t kFragBlast = TcName("fx/weapons/grenades/frag/fx_grenade_frag_01");

// Blasts the match knows by the name of their sound
uint32_t PictureOf(uint32_t fx) {
    switch (fx) {
        case TcName("sound/explosions/modularmodel/sfx_explosion_40mm_riflegrenade"): return kFragBlast;
        case TcName("sound/explosions/modularmodel/sfx_explosion_mortar"): return TcName("fx/dlc/xp2/impact/generic/fx_dlc_generic_mediumexplosion");
        default: return fx;
    }
}

} // namespace

// ------------------------------------------------------------------------------------------------------------- set-up

float TcEffects::Random() {
    random_ ^= random_ << 13;
    random_ ^= random_ >> 17;
    random_ ^= random_ << 5;
    return static_cast<float>(random_ >> 8) * (1.0f / 16777216.0f);
}

void TcEffects::SetLevel(const LoadedLevel& level, uint32_t chances) {
    if (TcOpenedList* const list = TcOpenedList::Get(); list && level.tc_fx) for (const TcFxEffect& e : level.tc_fx->effects) list->Note('e', e.name);
    GroundFn ground = std::move(ground_);
    const Quality quality = quality_;
    *this = TcEffects{};
    ground_ = std::move(ground);
    quality_ = quality;
    level_ = &level;
    if (!level.tc_fx) {
        if (level.tc_rules) BuildShapes();
        return;
    }
    data_ = level.tc_fx;
    guest_ = !level.tc_look;
    if (!guest_) look_.SetLevel(level);
    if (!guest_) steps_.SetLevel(level);
    const TcFxData& d = *data_;
    smoke_ = d.Find(kSmoke);
    traits_.resize(d.emitters.size());
    for (size_t i = 0u; i < d.emitters.size(); ++i) {
        const TcFxEmitter& e = d.emitters[i];
        Traits& t = traits_[i];
        t.life = std::max(0.01f, Largest(e.life));
        t.size = Largest(e.start_size) * Largest(e.size) * std::max(Largest(e.size_x), Largest(e.size_y));
        if (e.scale_length > 0.0f && (e.start_size.param == 6u || e.size.param == 6u)) t.size *= std::max(e.near_scale, e.far_scale);
        if (e.draw == TcFxEmitter::Mesh && e.mesh_id >= 0) {
            const AABB& b = level.meshes[static_cast<size_t>(e.mesh_id)].bounds;
            if (b.valid()) t.size *= std::max(0.01f, length(b.max_pt - b.min_pt));
        }
        t.reach = clamp_val(t.size * (e.emissive ? 320.0f : 220.0f), 18.0f, 1500.0f);
        if (e.place.kind == TcFxPlace::Camera) t.reach = 1e9f; // goes with whoever looks
        if (e.max_spawn_distance > 0.0f) t.reach = std::min(t.reach, e.max_spawn_distance);
        if (e.light) t.reach = std::max(t.reach, 90.0f);
        t.still = IsZero(e.gravity) && IsZero(e.drag) && IsZero(e.force) && IsZero(e.turbulence);
        const float all = GoesOn(e) ? 1e9f : Largest(e.rate) * std::max(e.lifetime, 1.0f / 30.0f);
        t.load = std::min(static_cast<float>(e.max_count), e.at_once ? std::max(1.0f, all) : all) * t.life;
    }
    for (size_t i = 0u; i < d.emitters.size(); ++i) {
        Traits& t = traits_[i];
        const float all = t.load / t.life;
        for (int32_t c : d.emitters[i].children) {
            t.reach = std::max(t.reach, traits_[static_cast<size_t>(c)].reach);
            t.load += all * traits_[static_cast<size_t>(c)].load;
        }
    }
    for (Traits& t : traits_) {
        t.usual_reach = t.reach;
        t.reach *= LevelOf(quality_).reach;
    }
    sources_.resize(kMaxSources);
    for (uint32_t i = kMaxSources; i > 0u; --i) free_sources_.push_back(i - 1u);
    particles_.resize(kMaxParticles);
    for (uint32_t i = kMaxParticles; i > 0u; --i) free_particles_.push_back(i - 1u);
    live_.reserve(kMaxParticles);
    logic_.SetLevel(level.tc_logic, chances);
    for (const TcFxData::Placed& p : d.placed) {
        for (const TcFxEffect::Screen& s : d.effects[static_cast<size_t>(p.effect)].screens) {
            if (s.lifetime < 0.0f) standing_screens_.push_back({ &s, Row(p.transform, 3), 0.0f, -1.0f, p.logic });
        }
    }
    StandLevel();
    hand_anchor_ = NewAnchor();
    if (!guest_) BuildShapes();
}

// The effects that belong to the level
void TcEffects::StandLevel() {
    for (const TcFxData::Placed& p : data_->placed) {
        for (const TcFxEffect::Part& part : data_->effects[static_cast<size_t>(p.effect)].parts) {
            if (Shows(part)) Stand(p.effect, part, p.transform, 1.0f, p.logic, -kForever * 10.0f);
        }
    }
    level_standing_ = standing_.size();
}

bool TcEffects::Shows(const TcFxEffect::Part& part) const { return (part.computers & LevelOf(quality_).computer) != 0u; }

// What burns since a blast stays as it began, new effects and those of the level follow at once
void TcEffects::SetQuality(Quality quality) {
    if (quality == quality_) return;
    quality_ = quality;
    if (!data_) return;
    for (Traits& t : traits_) t.reach = t.usual_reach * LevelOf(quality_).reach;
    const std::vector<Standing> left(standing_.begin() + static_cast<std::ptrdiff_t>(level_standing_), standing_.end());
    for (size_t i = 0u; i < level_standing_; ++i) End(standing_[i]);
    standing_.clear();
    StandLevel();
    standing_.insert(standing_.end(), left.begin(), left.end());
}

bool TcEffects::Play(uint32_t fx, const Vec3& pos, const Vec3& dir, float scale) {
    if (!data_) return false;
    for (size_t i = 0u; i < data_->decals.size(); ++i) {
        if (TcName(data_->decals[i].name) != fx) continue;
        AddMark(static_cast<int32_t>(i), pos, dir, data_->decals[i].size * scale, 0.5f, 0.0f);
        return true;
    }
    return TakeEvent({ fx, pos, dir, scale, TcSurface::Concrete, pos, dir }, true);
}

// ------------------------------------------------------------------------------------------------ starting and ending

int32_t TcEffects::NewAnchor() {
    for (size_t i = 0u; i < anchors_.size(); ++i) {
        if (!anchors_[i].used) {
            anchors_[i] = Anchor{};
            anchors_[i].used = true;
            return static_cast<int32_t>(i);
        }
    }
    anchors_.push_back({});
    anchors_.back().used = true;
    return static_cast<int32_t>(anchors_.size() - 1u);
}

// What hangs on it lives on where it is, but nothing new comes out
void TcEffects::DropAnchor(int32_t anchor) {
    if (anchor < 0) return;
    for (Source& s : sources_) {
        if (s.emitter >= 0 && s.anchor == anchor) {
            s.anchor = -1;
            s.ended = true;
        }
    }
    anchors_[static_cast<size_t>(anchor)].used = false;
}

int32_t TcEffects::StartEmitter(int32_t emitter, const Mat4& local, const Mat4& world, float delay, float scale) {
    if (free_sources_.empty() || emitter < 0) return -1;
    const uint32_t i = free_sources_.back();
    free_sources_.pop_back();
    Source& s = sources_[i];
    s = Source{};
    s.emitter = emitter;
    s.local = local;
    s.world = local * world;
    s.last_pos = Row(s.world, 3);
    s.age = -delay * data_->emitters[static_cast<size_t>(emitter)].time_scale;
    s.scale = scale;
    s.born = ++births_;
    s.seed = births_ * 2654435761u;
    const TcFxEmitter& e = data_->emitters[static_cast<size_t>(emitter)];
    s.power = lerp(e.light_lo, e.light_hi, Random());
    return static_cast<int32_t>(i);
}

int32_t TcEffects::Start(int32_t effect, const Mat4& world, float scale, int32_t anchor, float farthest, bool in_hand, bool passing_only, bool sure) {
    if (effect < 0) return 0;
    sure = sure || effect == smoke_;
    const TcFxEffect& fx = data_->effects[static_cast<size_t>(effect)];
    if (TcOpenedList* const list = TcOpenedList::Get()) list->Note('E', fx.name);
    const float away = distance(Row(world, 3), cam_);
    if (away > farthest || (fx.cull_distance > 0.0f && away > fx.cull_distance)) return 0;
    for (const TcFxEffect::Screen& s : fx.screens) {
        if (away > s.reach + 10.0f) continue; // nobody gets there while it lasts
        if (screens_.size() < 64u) screens_.push_back({ &s, Row(world, 3), -s.delay });
    }
    int32_t started = 0;
    const bool squeezed = !sure && !in_hand && anchor < 0 && air_reach_ < kAirReach;
    const bool behind = away > 5.0f && dot(Row(world, 3) - cam_, fwd_) < 0.0f;
    for (const TcFxEffect::Part& part : fx.parts) {
        if (!Shows(part) || (passing_only && GoesOn(data_->emitters[static_cast<size_t>(part.emitter)]))) continue;
        if (part.probability < 1.0f && Random() >= part.probability) continue;
        const Traits& t = traits_[static_cast<size_t>(part.emitter)];
        if (away > t.reach * std::max(1.0f, scale)) continue;
        const float counts = t.load < kFlash ? away * 0.2f : away; // where somebody fires is seen from far away
        if (squeezed && !data_->emitters[static_cast<size_t>(part.emitter)].light && (t.life >= kLingers ? counts * 0.6f : behind ? counts * 2.5f : counts) > air_reach_) continue;
        const int32_t s = StartEmitter(part.emitter, part.local, world, part.delay, scale);
        if (s < 0) break;
        Source& src = sources_[static_cast<size_t>(s)];
        src.in_hand = in_hand;
        src.sure = sure || in_hand;
        if (anchor >= 0) {
            src.anchor = anchor;
            src.velocity = anchors_[static_cast<size_t>(anchor)].velocity;
        }
        ++started;
    }
    return started;
}

// Where a thousand people fight, the air is full: what begins far away or behind the player then has to do without, so that there
// is always room for what happens in front of them
void TcEffects::MakeRoom(float dt) {
    constexpr float kFull = 0.85f;
    const float full = std::max(static_cast<float>(live_.size()) / kMaxParticles, static_cast<float>(kMaxSources - free_sources_.size()) / kMaxSources);
    const float over = (full - kFull) / (1.0f - kFull); // 1 = nothing else goes in
    air_reach_ = clamp_val(air_reach_ * (1.0f - dt * (over > 0.0f ? 8.0f * over : 0.6f * std::max(over, -1.0f))), 12.0f, kAirReach);
}

void TcEffects::StartAt(int32_t effect, const Vec3& pos, const Vec3& dir, float scale, float farthest, bool sure) {
    Start(effect, Upright(pos, dir, Random(0.0f, kTwoPi)), scale, -1, farthest, false, false, sure);
}

// What of it burns on and on is there for those who come by later as well, until the round ends
void TcEffects::StartToStay(int32_t effect, const Mat4& world, float scale, float farthest) {
    Start(effect, world, scale, -1, farthest, false, true);
    if (effect < 0) return;
    for (const TcFxEffect::Part& part : data_->effects[static_cast<size_t>(effect)].parts) {
        if (!Shows(part) || !GoesOn(data_->emitters[static_cast<size_t>(part.emitter)]) || (part.probability < 1.0f && Random() >= part.probability)) continue;
        if (standing_.size() >= level_standing_ + kMaxLeft) {
            End(standing_[level_standing_]);
            standing_.erase(standing_.begin() + static_cast<std::ptrdiff_t>(level_standing_));
        }
        Stand(effect, part, world, scale, -1, now_);
    }
}

void TcEffects::Stand(int32_t effect, const TcFxEffect::Part& part, const Mat4& world, float scale, int32_t logic, float since) {
    const float farthest = data_->effects[static_cast<size_t>(effect)].cull_distance;
    if (TcOpenedList* const list = TcOpenedList::Get()) list->Note('E', data_->effects[static_cast<size_t>(effect)].name);
    Standing s;
    s.emitter = part.emitter;
    s.logic = logic;
    s.local = part.local;
    s.effect = world;
    s.pos = Row(part.local * world, 3);
    s.reach = traits_[static_cast<size_t>(part.emitter)].reach * std::max(1.0f, scale);
    if (farthest > 0.0f) s.reach = std::min(s.reach, farthest);
    s.delay = part.delay;
    s.scale = scale;
    s.since = since;
    if (const int32_t mover = logic >= 0 ? level_->tc_logic->nodes[static_cast<size_t>(logic)].mover : -1; mover >= 0) {
        s.mover = mover;
        s.local = part.local * world;
        s.effect = Mat4::identity();
    }
    standing_.push_back(s);
}

// ----------------------------------------------------------------------------------------------------------- particles

float TcEffects::Value(const TcFxTrack& t, const Particle& p, float emitter_age, uint32_t slot, float far_scale) const {
    float v = t.At(p.age, emitter_age);
    v *= t.lo == t.hi ? t.lo : lerp(t.lo, t.hi, Hash01(p.seed, slot));
    if (t.param == 5u) v *= p.scale;
    else if (t.param == 6u) v *= far_scale;
    return v;
}

float TcEffects::DistanceScale(const TcFxEmitter& e, const Vec3& at) const {
    return e.scale_length > 0.0f ? lerp(e.near_scale, e.far_scale, saturate(distance(at, cam_) / e.scale_length)) : e.near_scale;
}

float TcEffects::EmitterAge(const Source& s, const TcFxEmitter& e) const {
    if (e.lifetime <= 0.0f) return 0.0f;
    const float t = std::max(0.0f, s.age) / e.lifetime;
    return e.loop ? t - std::floor(t) : std::min(t, 1.0f);
}

int32_t TcEffects::Emit(int32_t source, float late) {
    if (free_particles_.empty()) return -1;
    Source& s = sources_[static_cast<size_t>(source)];
    // The last ones are for what is next to the player: fires that burn on and on do without them first, then everything else but flashes
    if (free_particles_.size() < kMaxParticles / (s.lasting ? 4u : traits_[static_cast<size_t>(s.emitter)].load < kFlash ? 16u : 8u) && !s.sure) {
        const Vec3 to = Row(s.world, 3) - cam_;
        if (length_sq(to) > (dot(to, fwd_) > 0.0f ? 20.0f * 20.0f : 8.0f * 8.0f)) return -1;
    }
    const TcFxEmitter& e = data_->emitters[static_cast<size_t>(s.emitter)];
    const uint32_t index = free_particles_.back();
    Particle p;
    p.emitter = s.emitter;
    p.source = source;
    p.source_born = s.born;
    p.born = ++births_;
    p.seed = p.born * 2246822519u ^ s.seed;
    p.scale = s.scale;
    p.in_hand = s.in_hand;
    const float ea = EmitterAge(s, e);
    const TcFxPlace& pl = e.place;
    if (pl.kind == TcFxPlace::Camera) {
        const Vec3 r{ Random(-1.0f, 1.0f), Random(-1.0f, 1.0f), Random(-1.0f, 1.0f) };
        p.pos = cam_ + Vec3{ fwd_.x, 0.0f, fwd_.z } * pl.ahead + pl.pivot + r * pl.size;
        if (e.only_outside && look_.OpenSky(p.pos) < 0.35f) return -1;
    }
    const float fs = DistanceScale(e, pl.kind == TcFxPlace::Camera ? p.pos : Row(s.world, 3));
    p.life = std::max(0.01f, Value(e.life, p, ea, 0u, fs));
    p.size = Value(e.start_size, p, ea, 1u, fs);
    p.turn = Value(e.start_turn, p, ea, 2u, fs);
    p.turn_speed = Value(e.turn_speed, p, ea, 3u, fs);
    p.frame = Value(e.start_frame, p, ea, 4u, fs);
    p.frame_speed = Value(e.frame_speed, p, ea, 5u, fs);
    p.attached = e.local_space || e.follow || (s.in_hand && p.life < 0.2f);

    Vec3 at{};
    const float ps = pl.param == 5u ? s.scale : (pl.param == 6u ? fs : 1.0f);
    if (pl.kind == TcFxPlace::Box) {
        at = Vec3{ Random() - 0.5f + pl.pivot.x, Random() - 0.5f + pl.pivot.y, Random() - 0.5f + pl.pivot.z } * pl.size * ps;
    } else if (pl.kind == TcFxPlace::Sphere) {
        const float h = Random(-1.0f, 1.0f), a = Random(0.0f, kTwoPi), r = std::cbrt(Random()) * pl.radius;
        const float ring = std::sqrt(std::max(0.0f, 1.0f - h * h));
        at = (Vec3{ std::cos(a) * ring, h, std::sin(a) * ring } * r + pl.pivot) * pl.size * ps;
    }

    Vec3 d = e.direction.a;
    if (e.direction.kind == TcFxDirection::Cone) {
        const float half = deg_to_rad(e.direction.angle_deg) * 0.5f;
        if (e.direction.flat) {
            const float a = Random(-half, half);
            d = Vec3{ std::cos(a) * d.x - std::sin(a) * d.y, std::sin(a) * d.x + std::cos(a) * d.y, d.z };
        } else {
            const float c = lerp(std::cos(half), 1.0f, Random()), a = Random(0.0f, kTwoPi), r = std::sqrt(std::max(0.0f, 1.0f - c * c));
            Vec3 x, z;
            Across(d, x, z);
            d = d * c + (x * std::cos(a) + z * std::sin(a)) * r;
        }
    } else if (e.direction.kind == TcFxDirection::Axes) {
        d = normalize({ Random(e.direction.a.x, e.direction.b.x), Random(e.direction.a.y, e.direction.b.y), Random(e.direction.a.z, e.direction.b.z) });
    }
    if (e.direction.outwards > 0.0f) d = normalize(lerp(d, normalize(at, d), e.direction.outwards), d);
    const float speed = Value(e.speed, p, ea, 6u, fs);

    if (pl.kind == TcFxPlace::Camera) {
        p.attached = false;
        p.out = normalize(s.world.transform_dir(d));
        p.vel = p.out * speed;
    } else if (p.attached) {
        p.pos = at;
        p.out = d;
        p.vel = d * speed;
    } else {
        p.pos = s.world.transform_point(at) - s.velocity * late;
        p.out = normalize(s.world.transform_dir(d));
        p.vel = p.out * speed;
        if (e.direction.inherit) p.vel += s.velocity;
    }
    p.push = p.attached ? e.force_dir : s.world.transform_dir(e.force_dir);

    free_particles_.pop_back();
    particles_[index] = p;
    live_.push_back(index);
    ++s.live;
    if (late > 0.0f) Step(particles_[index], e, traits_[static_cast<size_t>(p.emitter)], ea, fs, late * e.time_scale);
    for (int32_t child : e.children) {
        const int32_t c = StartEmitter(child, Mat4::identity(), Upright(p.attached ? s.world.transform_point(p.pos) : p.pos, p.out, 0.0f), 0.0f, s.scale);
        if (c < 0) break;
        Source& cs = sources_[static_cast<size_t>(c)];
        cs.parent = static_cast<int32_t>(index);
        cs.parent_born = p.born;
        cs.velocity = p.vel;
        cs.lasting = sources_[static_cast<size_t>(source)].lasting;
        cs.sure = sources_[static_cast<size_t>(source)].sure;
    }
    return static_cast<int32_t>(index);
}

void TcEffects::Step(Particle& p, const TcFxEmitter& e, const Traits& t, float emitter_age, float far_scale, float dt) const {
    const Vec3 before = p.vel;
    if (!t.still) {
        p.vel.y -= Value(e.gravity, p, emitter_age, 10u, far_scale) * dt;
        const float push = Value(e.force, p, emitter_age, 11u, far_scale);
        if (push != 0.0f) p.vel += p.push * (push * dt);
        const float wild = Value(e.turbulence, p, emitter_age, 12u, far_scale);
        if (wild != 0.0f) {
            const float a = static_cast<float>(p.seed & 1023u) * 0.0061f + now_ * 1.7f;
            p.vel += Vec3{ std::sin(p.pos.y * 1.9f + a) + std::sin(p.pos.z * 3.1f - a * 1.3f), std::sin(p.pos.z * 2.3f + a * 1.1f) + std::sin(p.pos.x * 2.9f + a),
                           std::sin(p.pos.x * 2.1f - a) + std::sin(p.pos.y * 3.3f + a * 0.9f) } * (wild * 2.0f * dt);
        }
        const float drag = Value(e.drag, p, emitter_age, 13u, far_scale);
        if (drag > 0.0f) p.vel *= std::exp(-drag * dt);
    }
    p.pos += (before + p.vel) * (0.5f * dt); // the same way with long steps as with short ones
    if (p.turn_speed != 0.0f) p.turn += p.turn_speed * Value(e.turn, p, emitter_age, 14u, far_scale) * dt;
    if (p.frame_speed != 0.0f) p.frame += p.frame_speed * Value(e.play_speed, p, emitter_age, 15u, far_scale) * dt;
    p.age += dt / p.life;
}

// Something that has been burning for a while must not start from nothing when somebody comes near
void TcEffects::Warm(int32_t source, float seconds) {
    const Source& s = sources_[static_cast<size_t>(source)];
    const TcFxEmitter& e = data_->emitters[static_cast<size_t>(s.emitter)];
    const Traits& t = traits_[static_cast<size_t>(s.emitter)];
    if (e.per_metre || e.at_once) return;
    const float rate = std::max(0.0f, e.rate.At(0.0f, 0.5f) * (e.rate.lo + e.rate.hi) * 0.5f);
    const float share = std::min(1.0f, seconds * e.time_scale / t.life); // of a life that the oldest can have behind them
    const uint32_t n = std::min(e.max_count, static_cast<uint32_t>(rate * t.life * share));
    // They came one after the other, the oldest first: with ages at random a pillar of smoke would have holes
    const float beat = Random();
    for (uint32_t i = 0u; i < n; ++i) {
        const int32_t k = Emit(source, 0.0f);
        if (k < 0) break;
        Particle& p = particles_[static_cast<size_t>(k)];
        const float until = share * (1.0f - (static_cast<float>(i) + beat) / static_cast<float>(n));
        const float step = std::max(0.02f, until * p.life / 16.0f);
        for (int g = 0; g < 16 && p.age < until; ++g) Step(p, e, t, 0.5f, 1.0f, step);
    }
}

// A new round finds the level as the first one did
void TcEffects::NewRound() {
    for (const uint32_t i : live_) {
        particles_[i].emitter = -1;
        free_particles_.push_back(i);
    }
    live_.clear();
    for (uint32_t i = 0u; i < sources_.size(); ++i) {
        if (sources_[i].emitter < 0) continue;
        sources_[i].emitter = -1;
        free_sources_.push_back(i);
    }
    standing_.resize(level_standing_);
    lasting_.clear();
    for (const Blaze& fire : fires_) DropAnchor(fire.anchor);
    fires_.clear();
    for (int32_t& a : mover_anchors_) {
        DropAnchor(a);
        a = -1;
    }
    for (Standing& st : standing_) {
        st.source = -1;
        st.starts = 0u;
        st.on = st.played = false;
    }
    screens_.clear();
    marks_.clear();
    next_mark_ = 0u;
    blast_marks_.clear();
    logic_.Restart();
    flats_.clear();
    watched_ = false;
}

// Parked cars sink towards the wheels that have lost their air
void TcEffects::SinkCars(RenderFrameData& f) {
    f.sunken.clear();
    for (const PieceMaskState& p : f.piece_masks) {
        if (p.placement_idx >= level_->static_placements.size()) continue; // comes from a server
        const StaticPlacement& sp = level_->static_placements[p.placement_idx];
        if (sp.destruct_type < 0) continue;
        const DestructType& type = level_->destruction.types[static_cast<size_t>(sp.destruct_type)];
        Mat4 sunk = Mat4::identity();
        bool any = false;
        for (uint32_t k = 0u; k < static_cast<uint32_t>(type.sinks.size()); ++k) {
            const uint64_t whole = type.Whole(type.sinks[k].part);
            if ((p.hidden & whole) == 0u) continue;
            const float since = flats_.try_emplace(p.placement_idx * 64u + k, watched_ ? now_ : -1000.0f).first->second;
            sunk = sunk * MovedBy(type.sinks[k].way, now_ - since);
            any = true;
        }
        if (any) f.sunken.push_back({ p.placement_idx, sunk * sp.transform });
    }
    watched_ = true;
}

// The level's own machines: who comes near something, what goes off by itself every now and then
void TcEffects::RunLogic(RenderFrameData& f, float dt) {
    if (dt > 0.0f) {
        const Vec3 middle{ 0.0f, 1.0f, 0.0f }; // some areas begin a little above the street they are meant for
        people_.clear();
        if (logic_.WatchesOthers()) {
            for (size_t i = 0u; i < f.soldiers.size() && i < f.soldier_ids.size(); ++i) {
                if ((f.soldiers[i].team_and_flags & (1u << 6)) == 0u) people_.push_back({ f.soldier_ids[i], f.soldiers[i].pos + middle }); // alive
            }
        }
        const Vec3 here = f.hud.free_cam ? f.camera_pos : f.hud.pos + middle;
        logic_.SeeDamage(f.piece_masks);
        logic_.Step(dt, f.piece_mode_bit, cam_, f.hud.free_cam || f.hud.player_alive ? &here : nullptr, people_);
        for (const TcLevelLogic::Sound& s : logic_.Sounds()) f.fx.sounds.push_back({ s.name, s.pos, s.key, s.velocity });
        const std::vector<TcLevelLogic::Flight>& flights = logic_.Flights();
        mover_anchors_.resize(flights.size(), -1);
        for (size_t i = 0u; i < flights.size(); ++i) {
            int32_t& anchor = mover_anchors_[i];
            if (!flights[i].on) {
                DropAnchor(anchor);
                anchor = -1;
                continue;
            }
            if (anchor < 0) anchor = NewAnchor();
            anchors_[static_cast<size_t>(anchor)].world = flights[i].world;
            anchors_[static_cast<size_t>(anchor)].velocity = flights[i].velocity;
        }
    }
    for (const TcLevelLogic::Lamp& l : logic_.Lamps()) f.fx.lamps.push_back({ l.lamp, l.intensity, l.radius });
    for (const TcLevelLogic::Thing& t : logic_.Things()) f.loose_meshes.push_back({ t.mesh, (t.flies ? kFlyingIds : kThingIds) | t.node, t.world });
}

// What is in the air stays there, but nothing new comes out
void TcEffects::End(Standing& st) {
    if (st.source >= 0 && sources_[static_cast<size_t>(st.source)].born == st.born) sources_[static_cast<size_t>(st.source)].ended = true;
    st.source = -1;
}

void TcEffects::UpdatePlaced() {
    for (Standing& st : standing_) {
        const bool lasts = GoesOn(data_->emitters[static_cast<size_t>(st.emitter)]);
        const int32_t anchor = st.mover >= 0 && static_cast<size_t>(st.mover) < mover_anchors_.size() ? mover_anchors_[static_cast<size_t>(st.mover)] : -1;
        if (anchor >= 0) st.pos = Row(st.local * anchors_[static_cast<size_t>(anchor)].world, 3);
        bool wanted = distance(st.pos, cam_) < st.reach * (st.on ? 1.12f : 1.0f);
        if (st.logic >= 0) {
            const bool told = logic_.Starts(st.logic) != st.starts, runs = logic_.Runs(st.logic);
            st.starts = logic_.Starts(st.logic);
            st.since = now_ - logic_.RunsFor(st.logic);
            wanted = wanted && runs;
            if (!lasts) { // plays whenever it is started, for those who are near enough then
                st.played = !(told && wanted);
                st.on = st.on && runs && !told;
            }
        }
        if (wanted == st.on) continue;
        st.on = wanted;
        if (!wanted) {
            End(st);
            continue;
        }
        if (!lasts && st.played) continue;
        const float age = now_ - st.since;
        const bool always = age > kForever;
        const float delay = !lasts ? st.delay : (always ? -Random(0.0f, 20.0f) : st.delay - age);
        st.source = StartEmitter(st.emitter, st.local, anchor >= 0 ? anchors_[static_cast<size_t>(anchor)].world : st.effect, delay, st.scale);
        if (st.source < 0) { st.on = false; continue; }
        st.played = true;
        Source& s = sources_[static_cast<size_t>(st.source)];
        st.born = s.born;
        s.placed = true;
        if (anchor >= 0) {
            s.anchor = anchor;
            s.velocity = anchors_[static_cast<size_t>(anchor)].velocity;
        }
        if (always) s.carry = Random();
        if (lasts && age > st.delay && anchor < 0) Warm(st.source, age - st.delay);
    }
}

// Each emitter of a fire works as long as the fire burns and somebody is near enough to see it
void TcEffects::UpdateFires(const RenderFrameData& f, float dt) {
    for (Blaze& fire : fires_) fire.seen = false;
    for (const BurningFx& b : f.burning) {
        Blaze* fire = nullptr;
        for (Blaze& o : fires_) if (o.key == b.key && o.fx == b.fx) { fire = &o; break; }
        if (!fire) {
            const int32_t effect = data_->Find(b.fx);
            if (effect < 0) continue;
            fires_.push_back({});
            fire = &fires_.back();
            fire->key = b.key;
            fire->fx = b.fx;
            fire->effect = effect;
            fire->anchor = NewAnchor();
            anchors_[static_cast<size_t>(fire->anchor)].world = b.at;
            const auto& parts = data_->effects[static_cast<size_t>(effect)].parts;
            fire->parts.resize(parts.size());
            for (size_t i = 0u; i < parts.size(); ++i) fire->parts[i].never = !Shows(parts[i]) || (parts[i].probability < 1.0f && Random() >= parts[i].probability);
        }
        fire->seen = true;
        fire->since += dt;
        Anchor& a = anchors_[static_cast<size_t>(fire->anchor)];
        const Vec3 way = Row(b.at, 3) - Row(a.world, 3);
        a.velocity = dt > 1e-4f && length_sq(way) < 400.0f ? way / dt : Vec3{};
        a.world = b.at;
        const TcFxEffect& fx = data_->effects[static_cast<size_t>(fire->effect)];
        const float away = distance(Row(b.at, 3), cam_);
        for (size_t i = 0u; i < fire->parts.size(); ++i) {
            Blaze::Part& p = fire->parts[i];
            if (p.never) continue;
            const TcFxEffect::Part& part = fx.parts[i];
            const TcFxEmitter& e = data_->emitters[static_cast<size_t>(part.emitter)];
            const Traits& t = traits_[static_cast<size_t>(part.emitter)];
            const bool wanted = away < std::min(t.reach, 25.0f + t.size * 110.0f) * (p.on ? 1.12f : 1.0f);
            if (wanted == p.on) continue;
            p.on = wanted;
            if (!wanted) {
                if (p.source >= 0 && sources_[static_cast<size_t>(p.source)].born == p.born) sources_[static_cast<size_t>(p.source)].ended = true;
                p.source = -1;
                continue;
            }
            const bool goes_on = GoesOn(e);
            if (!goes_on && p.played) continue;
            const bool late = fire->since > 1.0f; // has been burning for a while when somebody comes near
            if (late && !goes_on) { p.played = true; continue; }
            p.source = StartEmitter(part.emitter, part.local, a.world, late ? 0.0f : part.delay, 1.0f);
            if (p.source < 0) { p.on = false; continue; }
            p.played = true;
            Source& s = sources_[static_cast<size_t>(p.source)];
            p.born = s.born;
            s.anchor = fire->anchor;
            s.lasting = true;
            if (late) Warm(p.source, fire->since);
        }
    }
    std::erase_if(fires_, [&](const Blaze& fire) {
        if (!fire.seen) DropAnchor(fire.anchor);
        return !fire.seen;
    });
}

void TcEffects::RunSources(float dt) {
    for (size_t i = 0u; i < sources_.size(); ++i) {
        Source& s = sources_[i];
        if (s.emitter < 0) continue;
        const TcFxEmitter& e = data_->emitters[static_cast<size_t>(s.emitter)];
        s.last_pos = Row(s.world, 3);
        if (s.parent >= 0) {
            const Particle& p = particles_[static_cast<size_t>(s.parent)];
            if (p.emitter < 0 || p.born != s.parent_born) {
                s.ended = true;
                s.parent = -1;
            } else {
                Vec3 at = p.pos;
                if (p.attached && p.source >= 0) at = sources_[static_cast<size_t>(p.source)].world.transform_point(at);
                s.world.m[3][0] = at.x; s.world.m[3][1] = at.y; s.world.m[3][2] = at.z;
                s.velocity = p.vel;
            }
        } else if (s.anchor >= 0) {
            const Anchor& a = anchors_[static_cast<size_t>(s.anchor)];
            s.world = s.local * a.world;
            s.velocity = a.velocity;
        }
        const bool first = s.age <= 0.0f;
        s.age += dt * e.time_scale;
        if (s.age < 0.0f) continue;
        const bool endless = e.loop || (e.lifetime <= 0.0f && (s.placed || s.anchor >= 0 || s.parent >= 0));
        if (!s.ended && !endless && !first && s.age > e.lifetime) s.ended = true;
        if (s.ended) {
            if (s.live == 0u || e.ends_with_emitter) {
                s.emitter = -1;
                free_sources_.push_back(static_cast<uint32_t>(i));
            }
            continue;
        }
        const uint32_t room = e.max_count > s.live ? e.max_count - s.live : 0u;
        const float ea = EmitterAge(s, e);
        float rate = e.rate.At(0.0f, ea) * lerp(e.rate.lo, e.rate.hi, e.rate.lo == e.rate.hi ? 0.0f : Random());
        if (e.rate.param == 5u) rate *= s.scale;
        else if (e.rate.param == 6u) rate *= DistanceScale(e, Row(s.world, 3));
        uint32_t n = 0u;
        if (e.at_once && !e.per_metre) {
            const uint32_t round = e.loop && e.lifetime > 0.0f ? static_cast<uint32_t>(s.age / e.lifetime) + 1u : 1u;
            if (round == s.round) continue;
            s.round = round;
            n = std::max(1u, static_cast<uint32_t>(rate * std::max(e.lifetime, 1.0f / 30.0f) + 0.5f));
        } else {
            s.carry += rate * (e.per_metre ? distance(Row(s.world, 3), s.last_pos) : dt * e.time_scale);
            n = static_cast<uint32_t>(std::max(0.0f, s.carry));
            s.carry -= static_cast<float>(n);
        }
        n = std::min(n, room);
        for (uint32_t k = 0u; k < n; ++k) {
            if (Emit(static_cast<int32_t>(i), e.at_once || first ? 0.0f : dt * (static_cast<float>(k) + 0.5f) / static_cast<float>(n)) < 0 && free_particles_.empty()) break;
        }
    }
}

void TcEffects::RunParticles(float dt) {
    const auto source_of = [&](const Particle& p) -> Source* {
        return p.source >= 0 && sources_[static_cast<size_t>(p.source)].born == p.source_born && sources_[static_cast<size_t>(p.source)].emitter >= 0
            ? &sources_[static_cast<size_t>(p.source)] : nullptr;
    };
    gone_.resize(live_.size());
    const auto step = [&](uint32_t k) {
        Particle& p = particles_[live_[k]];
        const TcFxEmitter& e = data_->emitters[static_cast<size_t>(p.emitter)];
        const Source* s = source_of(p);
        const float ea = s ? EmitterAge(*s, e) : 1.0f;
        // Newborns have already come as far as they could in this frame
        if (p.fresh) p.fresh = false;
        else Step(p, e, traits_[static_cast<size_t>(p.emitter)], ea, 1.0f, dt * e.time_scale); // it lives by the clock of its emitter
        bool gone = p.age >= 1.0f || (!s && (e.ends_with_emitter || p.attached));
        if (!gone && e.place.kind == TcFxPlace::Camera) {
            const Vec3 box = cam_ + Vec3{ fwd_.x, 0.0f, fwd_.z } * e.place.ahead + e.place.pivot, half = e.place.size;
            if (e.place.holds) {
                const auto turn_back = [](float& at, float middle, float reach) { at -= 2.0f * reach * std::round((at - middle) / std::max(2.0f * reach, 0.01f)); };
                turn_back(p.pos.x, box.x, half.x);
                turn_back(p.pos.y, box.y, half.y);
                turn_back(p.pos.z, box.z, half.z);
            } else {
                const Vec3 off = p.pos - box;
                gone = std::fabs(off.x) > half.x + 1.0f || std::fabs(off.y) > half.y + 1.0f || std::fabs(off.z) > half.z + 1.0f;
            }
        }
        gone_[k] = gone ? 1u : 0u;
    };
    Helpers().parallel_for(static_cast<uint32_t>(live_.size()), 128u, [&](uint32_t, uint32_t first, uint32_t last) {
        for (uint32_t k = first; k < last; ++k) step(k);
    });
    size_t kept = 0u;
    for (size_t k = 0u; k < live_.size(); ++k) {
        const uint32_t i = live_[k];
        if (gone_[k] != 0u) {
            Particle& p = particles_[i];
            if (Source* const s = source_of(p); s && s->live > 0u) --s->live;
            p.emitter = -1;
            free_particles_.push_back(i);
        } else {
            live_[kept++] = i;
        }
    }
    live_.resize(kept);
}

// ------------------------------------------------------------------------------------------------ what the match reports

bool TcEffects::TakeEvent(const TcFxEvent& e, bool own_mark) {
    const int32_t fx = data_->Find(PictureOf(e.fx));
    if (fx >= 0) {
        StartToStay(fx, Upright(e.pos, e.dir, Random(0.0f, kTwoPi)), e.scale, 320.0f);
        const std::vector<TcFxEffect::Part>& parts = data_->effects[static_cast<size_t>(fx)].parts;
        const auto burns_on = [&](const TcFxEffect::Part& p) { // the same on every level: it is also heard
            return (p.computers & TcFxEffect::kHighEndPc) != 0u && GoesOn(data_->emitters[static_cast<size_t>(p.emitter)]);
        };
        if (std::any_of(parts.begin(), parts.end(), burns_on)) {
            if (lasting_.size() >= kMaxHeard) lasting_.erase(lasting_.begin());
            lasting_.push_back({ e.fx, e.pos });
        }
    }
    const uint32_t blast = TcBlastOf(e.fx, e.scale);
    if (blast < TcFxData::ProjectileCount && e.ground < TcSurface::Count) {
        const TcFxImpact& im = data_->impacts[blast][static_cast<size_t>(e.ground)];
        StartAt(im.effect, e.ground_pos, e.ground_dir, 1.0f, 320.0f);
        if (own_mark && im.decal >= 0) {
            const TcFxDecal& d = data_->decals[static_cast<size_t>(im.decal)];
            AddMark(im.decal, e.ground_pos, e.ground_dir, d.size + Random(-0.5f, 0.5f) * d.random_size, 0.45f, 0.0f);
        } else {
            if (im.decal >= 0) RememberBlast(e.ground_pos, im.decal);
        }
    }
    return fx >= 0;
}

void TcEffects::TakeEvents(const RenderFrameData& f) {
    // The match keeps the marks of its blasts, except for the one of an M-COM; who has joined one gets none of them
    for (const TcFxEvent& e : f.fx_events) TakeEvent(e, e.scale > 1.25f || f.hud.is_multiplayer);
    // Smoke grenades smoke once they have gone off
    for (Smoker& s : smokers_) s.seen = false;
    for (const DeployedGadgetRenderInstance& g : f.deployed_gadgets) {
        if (g.gadget_id != static_cast<uint32_t>(KitGadgetId::SmokeGrenade) || (g.flags & 1u) == 0u) continue;
        Smoker* known = nullptr;
        for (Smoker& s : smokers_) if (distance_sq(s.pos, g.pos) < 16.0f) known = &s;
        if (!known) {
            smokers_.push_back({});
            known = &smokers_.back();
            StartAt(smoke_, g.pos + Vec3{ 0.0f, 0.3f, 0.0f }, { 0.0f, 1.0f, 0.0f }, 1.0f);
        }
        known->pos = g.pos;
        known->seen = true;
    }
    std::erase_if(smokers_, [](const Smoker& s) { return !s.seen; });
}

void TcEffects::TakeImpacts(const RenderFrameData& f) {
    for (const TcImpactEvent& i : f.impacts) {
        const uint32_t with = i.kind == TcImpactKind::Knife ? TcFxData::Blade : (i.kind == TcImpactKind::Fragment ? TcFxData::Fragment : TcFxData::Bullet);
        const TcFxImpact& im = data_->impacts[with][std::min(static_cast<size_t>(i.surface), static_cast<size_t>(TcSurface::Count) - 1u)];
        const Vec3 n = normalize(i.normal);
        const Vec3 to = i.pos - cam_;
        const float away = length(to);
        // Leans from the normal towards where the bullet bounces off to
        Vec3 dir = n;
        if (i.kind != TcImpactKind::Exit && i.surface != TcSurface::Flesh) {
            const Vec3 off = normalize(i.travel - n * (2.0f * dot(i.travel, n)), n);
            const float turn = std::acos(clamp_val(dot(off, n), -1.0f, 1.0f)), most = deg_to_rad(im.spread_deg) * 0.5f;
            dir = turn > most ? normalize(lerp(n, off, most / std::max(turn, 1e-3f)), n) : off;
        }
        const bool behind = dot(to, fwd_) < 0.0f && away > 9.0f;
        if (!behind || i.by_player) StartAt(im.effect, i.pos + n * 0.01f, dir, 1.0f, i.by_player ? 220.0f : 110.0f, i.by_player);
        if (i.surface == TcSurface::Flesh) {
            if (away < 60.0f && data_->blood >= 0) AddSpray(data_->blood, i.pos, normalize(i.travel, -n), Random(0.55f, 0.95f), 2.4f);
        } else if (im.decal >= 0 && i.kind != TcImpactKind::Knife && away < 90.0f) {
            const TcFxDecal& d = data_->decals[static_cast<size_t>(im.decal)];
            float size = d.size + Random(-0.5f, 0.5f) * d.random_size;
            if (i.kind == TcImpactKind::HeavyBullet) size *= 1.25f;
            else if (i.kind == TcImpactKind::Pellet || i.kind == TcImpactKind::Fragment) size *= 0.7f;
            AddMark(im.decal, i.pos, n, size, 0.12f, 0.0f, i.by_player);
        }
    }
}

// ------------------------------------------------------------------------------------------------------------- weapons

namespace {
const char* FlashOf(const TcShotEvent& s) {
    if (s.held == 1u) return s.silenced ? "fx_muzz_generic_silencer_singleshot" : "fx_muzz_generic_handgun";
    TcWeaponCategory c = TcWeaponCategory::AssaultRifle;
    for (const TcPrimaryInfo& p : kTcPrimaries) if (p.id == s.weapon) c = p.cat;
    if (s.silenced) return c == TcWeaponCategory::BoltSniper ? "fx_muzz_generic_silencer_singleshot" : "fx_muzz_generic_silencer";
    switch (c) {
        case TcWeaponCategory::LightMachineGun: return "fx_muzz_generic_lmg";
        case TcWeaponCategory::BoltSniper: return "fx_muzz_generic_sniper_boltaction";
        case TcWeaponCategory::SemiAutoSniper: return "fx_muzz_generic_sniper";
        case TcWeaponCategory::Shotgun: return "fx_muzz_generic_shotgun";
        case TcWeaponCategory::Pdw: return "fx_muzz_generic_smg";
        default: return "fx_muzz_generic_rifle";
    }
}
} // namespace

namespace {
// What the player has in their hands, if it is to be seen
const SkinnedMeshDraw* InHand(const RenderFrameData& f) {
    const SkinnedMeshDraw* gun = nullptr;
    for (const SkinnedMeshDraw& d : f.skinned_draws) if (d.is_1p_overlay && d.has_weapon_root_cam) gun = &d;
    return f.hud.player_alive && !f.hud.free_cam ? gun : nullptr;
}

// It is drawn with a narrower lens than the world: things beside the middle of the picture have to be moved to where the
// player sees them.
struct ThroughItsLens {
    const RenderFrameData& f;
    float size;
    ThroughItsLens(const RenderFrameData& frame, bool held) : f(frame) {
        const float lens = held ? f.held_fov_deg : lerp(58.0f, 48.0f, saturate(f.tactical_beam.viewmodel_ads_blend));
        size = std::tan(deg_to_rad(f.camera_fov_deg) * 0.5f) / std::tan(deg_to_rad(lens) * 0.5f);
    }
    Vec3 operator()(const Vec3& v) const { return f.camera_right * (v.x * size) + f.camera_up * (v.y * size) + f.camera_fwd * v.z; }
};

// A place in the own space of the weapon in the player's hands
bool OnOwnWeapon(const RenderFrameData& f, const Mat4& local, Mat4& out, float& size) {
    const SkinnedMeshDraw* gun = InHand(f);
    if (!gun || gun->slot != SkinnedMeshSlot::HeldItem) return false;
    const ThroughItsLens to_world(f, true);
    size = to_world.size;
    const Vec3 at = gun->weapon_root_cam.transform_point(Row(local, 3));
    const Vec3 y = normalize(to_world(gun->weapon_root_cam.transform_dir(Row(local, 1))), f.camera_fwd);
    const Vec3 x = normalize(cross(y, to_world(gun->weapon_root_cam.transform_dir(Row(local, 2)))), f.camera_right);
    out = FromAxes(x, y, cross(x, y), f.camera_pos + to_world(at));
    return at.z > 0.05f;
}
} // namespace

// The muzzle of the gun in the player's hands
bool TcEffects::InHandMuzzle(const RenderFrameData& f, Mat4& out, float& size) const {
    const SkinnedMeshDraw* gun = InHand(f);
    if (!gun) return false;
    Vec3 tip{ 0.0f, 0.05f, 0.5f };
    const HeldModel* held = gun->slot == SkinnedMeshSlot::HeldItem ? f.held_model.get() : nullptr;
    const size_t id = static_cast<size_t>(std::max(0, gun->mesh_id));
    const auto front = [&](const LoadedMesh& m) {
        if (m.bounds.valid()) tip = { (m.bounds.min_pt.x + m.bounds.max_pt.x) * 0.5f, lerp(m.bounds.min_pt.y, m.bounds.max_pt.y, 0.78f), m.bounds.max_pt.z };
    };
    if (length_sq(f.own_muzzle) > 0.0f) {
        tip = f.own_muzzle;
    } else if (held) {
        if (held->anchors.valid) tip = held->anchors.barrel_muzzle_offset; // with what is screwed on in front
    } else if (gun->slot == SkinnedMeshSlot::ExtraWeapon) {
        const uint8_t w = static_cast<uint8_t>(ClampPrimaryWeaponId(f.hud.primary_weapon_id));
        if (level_->extra_weapon_ant_anchors[w].valid) tip = level_->extra_weapon_ant_anchors[w].barrel_muzzle_offset;
    } else if (gun->slot == SkinnedMeshSlot::FpWeapon) {
        if (id < static_cast<size_t>(KitId::Count) && level_->fp_ant_mount_anchors[id].valid) tip = level_->fp_ant_mount_anchors[id].barrel_muzzle_offset;
    } else if (gun->slot == SkinnedMeshSlot::FpSidearm) {
        front(level_->fp_sidearm_ant_mesh);
    } else if (gun->slot == SkinnedMeshSlot::FpGadget && id < static_cast<size_t>(KitGadgetId::Count)) {
        front(level_->fp_gadget_ant_meshes[id]);
    }
    if (!held && static_cast<size_t>(f.hud.active_barrel) == 1u && HudHoldsPrimary(f.hud)) tip.z += 0.14f;
    const ThroughItsLens to_world(f, held != nullptr);
    size = to_world.size;
    const Vec3 at = gun->weapon_root_cam.transform_point(tip);
    const Vec3 along = normalize(gun->weapon_root_cam.transform_dir({ 0.0f, 0.0f, 1.0f }), { 0.0f, 0.0f, 1.0f });
    const Vec3 y = normalize(to_world(along), f.camera_fwd);
    Vec3 x, z;
    Across(y, x, z);
    out = FromAxes(x, y, cross(x, y), f.camera_pos + to_world(at));
    return at.z > 0.05f;
}

// The middle of the foremost two centimetres of a carried piece
Vec3 TcEffects::TipOf(uint16_t mesh) {
    const CarriedSet& set = *level_->tc_carried;
    if (tips_.size() != set.meshes.size()) tips_.assign(set.meshes.size(), {});
    if (mesh >= tips_.size()) return {};
    Vec4& tip = tips_[mesh];
    if (tip.w == 0.0f) {
        tip.w = 1.0f;
        const LoadedMesh& all = set.all->parts[HeldModel::Always];
        const CarriedSet::Level lod = mesh < set.shapes.size() ? set.shapes[mesh].level[0] : CarriedSet::Level{};
        float front = -1e9f;
        const auto each = [&](auto&& take) {
            for (uint32_t k = lod.first_sub; k < lod.first_sub + lod.subs && k < all.submeshes.size(); ++k) {
                const SubMesh& sm = all.submeshes[k];
                for (uint32_t i = sm.index_offset; i < sm.index_offset + sm.index_count && i < all.indices.size(); ++i) {
                    if (all.indices[i] < all.vertices.size()) take(all.vertices[all.indices[i]].pos);
                }
            }
        };
        each([&](const Vec3& p) { front = std::max(front, p.z); });
        Vec3 sum{};
        float n = 0.0f;
        each([&](const Vec3& p) { if (p.z > front - 0.02f) { sum += p; n += 1.0f; } });
        if (n > 0.0f) tip = { sum.x / n, sum.y / n, front, 1.0f };
    }
    return { tip.x, tip.y, tip.z };
}

// From the own space of the weapon it was fired with into the world, and who carries it: their place among the soldiers drawn.
// Null when they are gone, or so far away that nobody sees where exactly they hold it.
const Mat4* TcEffects::WeaponOf(const RenderFrameData& f, const TcShotEvent& s, size_t& who) const {
    if (distance_sq(s.pos, cam_) > 45.0f * 45.0f) return nullptr;
    if (s.by_player && f.outside.on) { // the player, seen from outside
        who = UINT32_MAX;
        return f.player_downed_has_weapon ? &f.player_downed_weapon : nullptr;
    }
    size_t best = SIZE_MAX;
    float nearest = 1.6f * 1.6f;
    if (s.soldier >= 0 && f.soldier_ids.size() == f.soldiers.size()) {
        const size_t i = static_cast<size_t>(std::find(f.soldier_ids.begin(), f.soldier_ids.end(), static_cast<uint32_t>(s.soldier)) - f.soldier_ids.begin());
        if (i < f.soldier_weapon_transforms.size() && i < f.soldiers.size() && distance_sq(Row(f.soldier_weapon_transforms[i], 3), s.pos) < 9.0f) {
            best = i;
            nearest = 0.0f;
        }
    }
    for (size_t i = 0u; nearest > 0.0f && i < f.soldiers.size() && i < f.soldier_weapon_transforms.size(); ++i) {
        if ((f.soldiers[i].team_and_flags & (1u << 6)) != 0u) continue;
        const float d = distance_sq(Row(f.soldier_weapon_transforms[i], 3), s.pos);
        if (d < nearest) { nearest = d; best = i; }
    }
    who = best;
    return best == SIZE_MAX ? nullptr : &f.soldier_weapon_transforms[best];
}

Vec3 TcEffects::MuzzleOf(const RenderFrameData& f, const TcShotEvent& s) {
    size_t who = 0u;
    const Mat4* const weapon = WeaponOf(f, s, who);
    if (!weapon) return s.pos;
    // What reaches farthest forward ends at the muzzle
    Vec3 tip{ 0.0f, 0.05f, s.held == 1u ? 0.2f : 0.52f };
    float front = -1e9f;
    if (level_->tc_carried && level_->tc_carried->all) {
        for (const CarriedMeshInstance& c : f.carried) {
            if (c.soldier != who || c.place >= level_->tc_carried->places.size()) continue;
            const Vec3 p = level_->tc_carried->places[c.place].transform_point(TipOf(c.mesh));
            if (p.z > front) { front = p.z; tip = p; }
        }
    }
    return weapon->transform_point(tip);
}

// One shot: what the gun's own description lists, seen from the muzzle (x to the right, y along the barrel, z down)
void TcEffects::Fire(const RenderFrameData& f, const TcShotEvent& s, const Mat4& muzzle, bool in_hand) {
    static const std::vector<TcFxGun::Part> kNone;
    const std::vector<TcFxGun>& list = s.held == 1u ? data_->sidearms : s.held == 2u ? data_->gadgets[s.team == 2u ? 1u : 0u] : data_->guns;
    const size_t id = s.held == 1u ? static_cast<size_t>(TcSidearm(s.weapon, s.team).id) : s.weapon;
    const std::vector<TcFxGun::Part>& parts = id < list.size() ? (in_hand ? list[id].first : list[id].third) : kNone;
    if (s.held < 2u && (parts.empty() || s.silenced)) { // a gadget without a list has no flash: the crossbow
        const std::string name = std::string("fx/weapons/muzzleflashes/generic/") + FlashOf(s) + (in_hand ? "_1p" : "_3p");
        Start(data_->Find(TcName(name)), muzzle, 1.0f, in_hand ? hand_anchor_ : -1, 1e9f, in_hand);
    }
    const float lens = in_hand ? anchors_[static_cast<size_t>(hand_anchor_)].size : 1.0f;
    for (const TcFxGun::Part& p : parts) {
        if (p.flash && s.silenced) continue;
        if (p.placed) {
            Mat4 at = muzzle;
            float size = 1.0f;
            size_t who = 0u;
            if (in_hand) {
                OnOwnWeapon(f, p.local, at, size);
            } else if (const Mat4* weapon = WeaponOf(f, s, who)) {
                at = p.local * *weapon;
            } else {
                Vec3 x, down;
                Across(s.dir, x, down);
                at = p.local * FromAxes(x, down * -1.0f, s.dir, s.pos - s.dir * 0.9f);
            }
            Start(p.effect, at, 1.0f, -1, 1e9f, in_hand);
            continue;
        }
        const Mat4 at = Mat4::translation({ p.from_muzzle.x * lens, p.from_muzzle.z, -p.from_muzzle.y * lens }) * muzzle;
        Start(p.effect, at, 1.0f, in_hand && p.follows ? hand_anchor_ : -1, 1e9f, in_hand);
    }
}

void TcEffects::TakeShots(const RenderFrameData& f) {
    Anchor& hand = anchors_[static_cast<size_t>(hand_anchor_)];
    Mat4 muzzle;
    float size = 1.0f;
    const bool in_hand = InHandMuzzle(f, muzzle, size);
    if (in_hand) {
        hand.world = muzzle;
        hand.size = size;
        hand.velocity = {};
    }
    for (const TcShotEvent& s : f.shots) {
        if (s.held == kTcShotOfWheel) continue; // for the ears only
        if (s.by_player && in_hand) {
            Fire(f, s, hand.world, true);
            continue;
        }
        const Vec3 to = s.pos - cam_;
        const float away = length_sq(to);
        if ((dot(to, fwd_) < 0.0f && away > 100.0f) || away > 130.0f * 130.0f) continue;
        Fire(f, s, Upright(MuzzleOf(f, s), s.dir, 0.0f), false);
    }
    // The lamp under the barrel shines from beside the player's eyes, that of a pistol from its tip: the hands would be in its way
    if (f.tc_lamp_on && data_->lamp.radius > 0.0f && !f.hud.free_cam) {
        const TcFxData::Lamp& d = data_->lamp;
        TcFxLight l;
        l.lamp = true;
        l.pos = in_hand && f.hud.active_slot == static_cast<uint8_t>(KitEquipSlot::Sidearm) ? Row(muzzle, 3)
              : f.camera_pos + f.camera_right * 0.16f - f.camera_up * 0.14f + f.camera_fwd * 0.25f;
        l.axis = normalize(in_hand ? lerp(f.camera_fwd, Row(muzzle, 1), 0.5f) : f.camera_fwd, f.camera_fwd);
        l.radius = d.radius;
        l.color = d.color;
        l.half_m2 = d.half_m2;
        l.cos_outer = d.cos_outer;
        l.cos_inner = d.cos_inner;
        lamps_.push_back(l);
    }
}

// The repair tool: its flame at the nozzle and sparks where it touches
void TcEffects::TakeTorch(RenderFrameData& f) {
    TacticalBeamRenderState& b = f.tactical_beam;
    const int32_t flame = data_->Find(kTorch);
    if (flame < 0) return;
    if (!b.repair_torch_active) {
        if (torch_anchor_ >= 0) DropAnchor(torch_anchor_);
        torch_anchor_ = -1;
        return;
    }
    b.repair_torch_active = false; // so that the renderers leave out their own arc
    const Vec3 dir = normalize(b.repair_hit_pos - b.repair_origin, f.camera_fwd);
    Mat4 at = Upright(b.repair_origin, dir, 0.0f);
    float size = 1.0f;
    const std::vector<TcFxGun>& tools = data_->gadgets[0];
    constexpr size_t kTool = static_cast<size_t>(KitGadgetId::RepairTorch);
    const Mat4* const nozzle = kTool < tools.size() && !tools[kTool].first.empty() ? &tools[kTool].first.front().local : nullptr;
    bool in_hand = nozzle && OnOwnWeapon(f, *nozzle, at, size);
    if (!in_hand && nozzle && f.outside.on && f.player_downed_has_weapon) at = *nozzle * f.player_downed_weapon;
    else if (!in_hand) in_hand = InHandMuzzle(f, at, size);
    if (torch_anchor_ < 0) {
        torch_anchor_ = NewAnchor();
        anchors_[static_cast<size_t>(torch_anchor_)].world = at;
        Start(flame, at, 1.0f, torch_anchor_, 1e9f, in_hand);
    }
    Anchor& a = anchors_[static_cast<size_t>(torch_anchor_)];
    a.world = at;
    a.size = size;
    if (b.repair_touches && now_ - torch_hit_ > 0.11f) {
        torch_hit_ = now_;
        StartAt(data_->Find(kTorchHit), b.repair_hit_pos - dir * 0.02f, -dir, 1.0f);
    }
}

void TcEffects::TakeFlights(const RenderFrameData& f) {
    for (Trail& t : trails_) t.seen = false;
    for (const TcFlight& fl : f.flights) {
        Trail* t = nullptr;
        for (Trail& k : trails_) if (k.id == fl.id) t = &k;
        // What belongs to something that flies looks forward along z, while effects on surfaces stand up along y. So does the bolt:
        // its point is at the upper end of its mesh, the vanes at the lower one.
        const Vec3 side = normalize(cross(Vec3{ 0.0f, 1.0f, 0.0f }, fl.dir), { 1.0f, 0.0f, 0.0f });
        const Mat4 at = fl.kind == TcFlight::Bolt ? Upright(fl.pos, fl.dir, 0.0f) : FromAxes(side, cross(fl.dir, side), fl.dir, fl.pos);
        if (!t) {
            if (distance_sq(fl.pos, cam_) > 260.0f * 260.0f) continue;
            trails_.push_back({});
            t = &trails_.back();
            t->id = fl.id;
            t->anchor = NewAnchor();
            anchors_[static_cast<size_t>(t->anchor)].world = at;
            const uint32_t trail = fl.kind == TcFlight::Rocket ? kRocketTrail : fl.kind == TcFlight::Missile ? kMissileTrail : fl.kind == TcFlight::HeavyMissile ? kHeavyMissileTrail
                                 : fl.kind == TcFlight::Bolt ? (fl.charged ? kExplosiveBolt : kBolt) : fl.kind == TcFlight::Shell ? kShellTrail : kGrenadeTrail;
            Start(data_->Find(trail), at, 1.0f, t->anchor, 1e9f);
        }
        if (fl.has_engine() && fl.burns && !t->burns) {
            t->burns = true;
            Start(data_->Find(fl.kind == TcFlight::Rocket ? kRocketEngine : kMissileEngine), at, 1.0f, t->anchor, 1e9f);
        }
        Anchor& a = anchors_[static_cast<size_t>(t->anchor)];
        const float dt = std::max(f.dt_sec, 1e-3f);
        a.velocity = (fl.pos - Row(a.world, 3)) / dt;
        a.world = at;
        t->seen = true;
    }
    for (const Trail& t : trails_) if (!t.seen) DropAnchor(t.anchor);
    std::erase_if(trails_, [](const Trail& t) { return !t.seen; });
}

// ---------------------------------------------------------------------------------------------------------------- marks

TcFxDecalBox TcEffects::BoxOf(const TcDecalLook& look) const {
    TcFxDecalBox b;
    b.kind = static_cast<float>(look.kind);
    b.clip = std::cos(deg_to_rad(look.clip_angle_deg));
    std::memcpy(b.uv, look.uv, sizeof(b.uv));
    b.strength = look.strength;
    b.channel = static_cast<float>(look.channel);
    b.black = look.black ? 1.0f : 0.0f;
    b.repeat_v = look.repeat_v;
    b.texture = look.texture;
    b.normals = look.normals;
    b.extra = look.extra;
    b.tint = look.tint;
    return b;
}

void TcEffects::AddMark(int32_t decal, const Vec3& pos, const Vec3& normal, float size, float depth, float grows, bool own) {
    if (decal < 0) return;
    const TcFxDecal& d = data_->decals[static_cast<size_t>(decal)];
    Mark m;
    m.box = BoxOf(d.look);
    Vec3 x, y;
    Across(normal, x, y);
    const float a = deg_to_rad(d.turn_deg + Random(-d.random_turn_deg, d.random_turn_deg));
    m.box.x = (x * std::cos(a) + y * std::sin(a)) * (size * 0.5f);
    m.box.y = (y * std::cos(a) - x * std::sin(a)) * (size * 0.5f);
    m.box.z = normal * -depth;
    m.box.pos = pos;
    m.born = now_;
    m.grows = grows;
    m.reach = size * 260.0f;
    m.own = own;
    if (marks_.size() < kMaxMarks) {
        marks_.push_back(m);
        return;
    }
    // In a big battle hundreds are made every second. The one that matters least makes room: out of sight, else far away and old
    const auto spare = [&](const Mark& k) {
        const float far_off = distance_sq(k.box.pos, cam_) / std::max(1.0f, k.reach * k.reach), wait = k.own ? 0.25f : 1.0f;
        return far_off > 1.0f ? 1.0e6f + far_off : (now_ - k.born) * (0.1f + far_off) * wait;
    };
    constexpr size_t kLooks = 128u; // of them at a time, the next ones the next time
    size_t least = next_mark_ % marks_.size();
    float most = -1.0f;
    for (size_t k = 0u; k < kLooks; ++k) {
        const size_t at = (next_mark_ + k) % marks_.size();
        if (const float s = spare(marks_[at]); s > most) { most = s; least = at; }
    }
    next_mark_ = (next_mark_ + kLooks) % marks_.size();
    if (spare(m) <= most) marks_[least] = m;
}

// Blood thrown onto what is behind somebody
void TcEffects::AddSpray(int32_t decal, const Vec3& pos, const Vec3& along, float size, float length) {
    AddMark(decal, pos + along * (length * 0.5f + 0.15f), -along, size, length * 0.5f, 0.0f);
}

// Which mark a blast has left, for as many as the match keeps: sorted by x, and of too many the farthest is forgotten
void TcEffects::RememberBlast(const Vec3& pos, int32_t decal) {
    std::erase_if(blast_marks_, [&](const BlastMark& m) { return distance_sq(m.pos, pos) < kSameBlast * kSameBlast; });
    if (blast_marks_.size() >= 256u) blast_marks_.erase(std::max_element(blast_marks_.begin(), blast_marks_.end(), [&](const BlastMark& a, const BlastMark& b) { return distance_sq(a.pos, cam_) < distance_sq(b.pos, cam_); }));
    blast_marks_.insert(FirstBlast(pos.x), { pos, decal });
}

std::vector<TcEffects::BlastMark>::const_iterator TcEffects::FirstBlast(float x) const {
    return std::lower_bound(blast_marks_.begin(), blast_marks_.end(), x, [](const BlastMark& m, float v) { return m.pos.x < v; });
}

void TcEffects::BuildDecals(RenderFrameData& f) {
    const auto add = [&](const TcFxDecalBox& b, float reach) {
        const float r = length(b.x) + length(b.y) + length(b.z);
        const float away = distance(b.pos, cam_);
        if (away > reach + r || !TestSphereInFrustum(frustum_, b.pos, r)) return;
        f.fx.decals.push_back(b);
        f.fx.decals.back().alpha *= saturate((reach + r - away) / (reach * 0.25f));
    };
    for (const TcPlacedDecal& d : data_->placed_decals) {
        TcFxDecalBox b = BoxOf(d.look);
        b.x = Row(d.transform, 0) * 0.5f;
        b.y = Row(d.transform, 1) * 0.5f;
        b.z = Row(d.transform, 2) * 0.5f;
        b.pos = Row(d.transform, 3);
        add(b, std::max(length(b.x), length(b.y)) * 420.0f);
    }
    // Blasts: the match keeps those, so that they go with the piece they are on
    if (data_->scorch >= 0) {
        for (const BulletDecalInstance& s : f.bullet_decals) {
            if (s.kind != 3u) continue;
            int32_t left = data_->scorch;
            for (auto m = FirstBlast(s.pos.x - kSameBlast); m != blast_marks_.end() && m->pos.x < s.pos.x + kSameBlast; ++m) {
                if (distance_sq(m->pos, s.pos) < kSameBlast * kSameBlast) left = m->decal;
            }
            const TcFxDecal& d = data_->decals[static_cast<size_t>(left)];
            TcFxDecalBox b = BoxOf(d.look);
            Vec3 x, y;
            Across(normalize(s.normal), x, y);
            const float a = s.seed * kTwoPi, size = (d.size + (s.seed - 0.5f) * d.random_size) * 0.5f;
            b.x = (x * std::cos(a) + y * std::sin(a)) * size;
            b.y = (y * std::cos(a) - x * std::sin(a)) * size;
            b.z = normalize(s.normal) * -0.45f;
            b.pos = s.pos;
            b.alpha = saturate((1.0f - s.age_frac) * 8.0f);
            add(b, 150.0f);
        }
    }
    const size_t from = f.fx.decals.size();
    for (const Mark& m : marks_) {
        TcFxDecalBox b = m.box;
        b.age = now_ - m.born;
        if (m.grows > 0.0f) {
            const float k = 0.35f + 0.65f * std::sqrt(saturate(b.age / m.grows));
            b.x *= k;
            b.y *= k;
        }
        add(b, m.reach);
    }
    std::stable_sort(f.fx.decals.begin() + static_cast<std::ptrdiff_t>(from), f.fx.decals.end(),
                     [](const TcFxDecalBox& a, const TcFxDecalBox& b) { return a.texture < b.texture; });
}

// -------------------------------------------------------------------------------------------------------- into the frame

void TcEffects::SetPicture(TcFxQuad& q, const TcFxEmitter& e, float frame) const {
    const TcFxPicture& pic = data_->pictures[static_cast<size_t>(e.picture)];
    const uint32_t rows = (e.frames + e.columns - 1u) / e.columns;
    const float w = pic.uv[2] - pic.uv[0], h = pic.uv[3] - pic.uv[1];
    q.uv_w = w / static_cast<float>(e.columns);
    q.uv_h = h / static_cast<float>(rows);
    uint32_t a = 0u, b = 0u;
    if (e.frames > 1u) {
        const float t = std::max(0.0f, frame);
        a = static_cast<uint32_t>(t) % e.frames;
        b = (a + 1u) % e.frames;
        q.blend = t - std::floor(t);
    }
    q.uv[0] = pic.uv[0] + static_cast<float>(a % e.columns) * q.uv_w;
    q.uv[1] = pic.uv[1] + static_cast<float>(a / e.columns) * q.uv_h;
    q.uv[2] = pic.uv[0] + static_cast<float>(b % e.columns) * q.uv_w;
    q.uv[3] = pic.uv[1] + static_cast<float>(b / e.columns) * q.uv_h;
    if (e.normals >= 0) {
        const TcFxPicture& n = data_->pictures[static_cast<size_t>(e.normals)];
        q.normal_uv[0] = (n.uv[2] - n.uv[0]) / std::max(w, 1e-6f);
        q.normal_uv[1] = (n.uv[3] - n.uv[1]) / std::max(h, 1e-6f);
        q.normal_uv[2] = n.uv[0] - pic.uv[0] * q.normal_uv[0];
        q.normal_uv[3] = n.uv[1] - pic.uv[1] * q.normal_uv[1];
    }
}

void TcEffects::BuildQuads(RenderFrameData& f) {
    // -> whether it is one to be seen. Bits of meshes go to `pieces` instead
    const auto build = [&](const Particle& p, std::vector<Piece>& pieces, TcFxQuad& q) {
        const TcFxEmitter& e = data_->emitters[static_cast<size_t>(p.emitter)];
        if (e.draw == TcFxEmitter::Nothing) return false;
        const Source* s = sources_[static_cast<size_t>(p.source)].born == p.source_born && sources_[static_cast<size_t>(p.source)].emitter >= 0
            ? &sources_[static_cast<size_t>(p.source)] : nullptr;
        Vec3 pos = p.pos, vel = p.vel, out = p.out;
        float lens = 1.0f;
        if (p.attached && s) {
            pos = s->world.transform_point(pos);
            vel = s->world.transform_dir(vel);
            out = s->world.transform_dir(out);
        }
        if (p.in_hand) lens = anchors_[static_cast<size_t>(hand_anchor_)].size;
        const float ea = s ? EmitterAge(*s, e) : 1.0f;
        const float fs = DistanceScale(e, pos);
        const float base = p.size * Value(e.size, p, ea, 20u, fs) * lens;
        const float w = std::fabs(base * Value(e.size_x, p, ea, 21u, fs)), h = std::fabs(base * Value(e.size_y, p, ea, 22u, fs));
        const float big = std::max(w, h);
        if (big < 1e-4f) return false;
        const float reach = 0.5f * (w + h) * (1.0f + std::fabs(e.pivot.x) + std::fabs(e.pivot.y)) + 0.01f;
        if (!TestSphereInFrustum(frustum_, pos, reach)) return false;
        if (e.draw == TcFxEmitter::Mesh) {
            const float off = distance_sq(pos, cam_);
            if (e.mesh_distance > 0.0f && off > e.mesh_distance * e.mesh_distance) return false;
            const float turn = p.turn * kTwoPi + (e.tumbles ? Hash01(p.seed, 30u) * kTwoPi : 0.0f);
            const Vec3 axis = normalize({ Hash01(p.seed, 31u) - 0.5f, Hash01(p.seed, 32u) - 0.5f, Hash01(p.seed, 33u) - 0.5f });
            Vec3 x, z;
            Across(axis, x, z);
            const Vec3 u = x * std::cos(turn) + z * std::sin(turn), v = cross(u, axis);
            MeshInstance m;
            m.mesh_id = e.mesh_id;
            m.id = kMeshIds | (p.born & 0x3FFFFFFFu);
            m.world = FromAxes(u * w, axis * h, v * w, pos);
            if (e.upright) {
                const Mat4 at = s ? s->world : Upright(pos, out, 0.0f);
                m.world = FromAxes(Row(at, 0) * w, Row(at, 1) * h, Row(at, 2) * w, pos);
            }
            pieces.push_back({ off, m });
            return false;
        }
        float alpha = Value(e.transparency, p, ea, 23u, fs);
        const float away = distance(pos, cam_);
        if (e.bank > 0.0f && s) { // see LevelSmoke
            const Vec3 from = cam_ - Row(s->world, 3);
            if (std::fabs(from.y) < 4.0f) alpha *= lerp(kThinInside, 1.0f, saturate((std::hypot(from.x, from.z) - e.bank + 1.4f) / 2.2f));
        }
        const float px = big / std::max(0.2f, away) * 900.0f;
        alpha *= saturate((px - 1.2f) / 2.0f);
        if (alpha < 0.003f) return false;
        q = {};
        q.pos = pos;
        q.turn = p.turn * kTwoPi;
        q.half_w = w * 0.5f;
        q.half_h = h * 0.5f;
        q.pivot_x = e.pivot.x;
        q.pivot_y = e.pivot.y;
        q.color = e.color.At(p.age, ea) * (e.color.lo == e.color.hi ? e.color.lo : lerp(e.color.lo, e.color.hi, Hash01(p.seed, 24u)));
        q.alpha = std::min(1.0f, alpha);
        q.kind = e.draw == TcFxEmitter::Along ? 1.0f : (e.draw == TcFxEmitter::Flat ? 2.0f : 0.0f);
        q.dir = e.draw == TcFxEmitter::Along ? normalize(length_sq(vel) > 1e-4f ? vel : out, out) : normalize(s ? Row(s->world, 1) : Vec3{ 0.0f, 1.0f, 0.0f });
        q.soft = e.soft * big;
        q.level_min = Value(e.alpha_min, p, ea, 25u, fs);
        q.level_max = Value(e.alpha_max, p, ea, 26u, fs);
        q.level_power = Value(e.alpha_power, p, ea, 27u, fs);
        q.light = e.emissive ? 0.0f : (e.light_multiplier > 0.0f ? e.light_multiplier : -1.0f);
        q.normal_blend = e.normal_blend;
        q.in_hand = p.in_hand ? 1.0f : 0.0f;
        q.wrap = e.light_wrap;
        if (guest_) {
            q.soft = std::max(q.soft, q.kind == 1.0f ? 0.0f : std::min(0.14f * big, 0.9f));
            if (e.emissive) q.color = Glow(q.color * glow_);
        } else if (!e.emissive && !p.in_hand && q.kind != 1.0f && big > 0.5f) {
            q.soft = std::max(q.soft, std::min(0.07f * big, 0.25f)); // where TC names no soft end, smoke would stop at a step or a floor with a hard line
        }
        if (e.bank > 0.0f && s) {
            const Vec3 to = Row(s->world, 3) + Vec3{ 0.0f, -1.2f, 0.0f } - pos;
            const float flicker = 0.8f + 0.2f * std::sin(now_ * 9.0f + s->world.m[3][0]) * std::sin(now_ * 5.3f + s->world.m[3][2]);
            q.dir = normalize(to);
            q.glow = kGlowOfFire * flicker / (1.0f + length_sq(to) / 1.6f);
        }
        SetPicture(q, e, p.frame);
        return true;
    };
    // Shared out in portions, each with room for its quads; collected in the order of the particles
    constexpr uint32_t kPortion = 64u;
    const uint32_t many = static_cast<uint32_t>(live_.size());
    portions_.resize(std::max<size_t>(portions_.size(), many / kPortion + 1u));
    if (unsorted_.size() < many) unsorted_.resize(many);
    Helpers().parallel_for(many, kPortion, [&](uint32_t, uint32_t first, uint32_t last) {
        for (uint32_t from = first; from < last; from += kPortion) {
            Portion& mine = portions_[from / kPortion];
            mine.pieces.clear();
            mine.quads = from;
            for (uint32_t k = from; k < std::min(from + kPortion, last); ++k) {
                if (build(particles_[live_[k]], mine.pieces, unsorted_[mine.quads])) ++mine.quads;
            }
        }
    });
    order_.clear();
    pieces_.clear();
    for (uint32_t from = 0u; from < many; from += kPortion) {
        const Portion& portion = portions_[from / kPortion];
        for (uint32_t q = from; q < portion.quads; ++q) order_.push_back({ dot(unsorted_[q].pos - cam_, fwd_), q });
        pieces_.insert(pieces_.end(), portion.pieces.begin(), portion.pieces.end());
    }
    unsorted_.resize(many);
    // Shell cases, splinters and chips: of too many the nearest
    if (const size_t most = LevelOf(quality_).meshes; pieces_.size() > most) {
        std::nth_element(pieces_.begin(), pieces_.begin() + static_cast<std::ptrdiff_t>(most), pieces_.end(), [](const Piece& a, const Piece& b) { return a.off < b.off; });
        pieces_.resize(most);
    }
    for (const Piece& p : pieces_) f.loose_meshes.push_back(p.mesh);
    if (!guest_ || level_->tc_rules) BuildTracers(f);
    for (const TcFxQuad& q : gun_lamps_.quads) {
        order_.push_back({ dot(q.pos - cam_, fwd_), static_cast<uint32_t>(unsorted_.size()) });
        unsorted_.push_back(q);
    }
    std::sort(order_.begin(), order_.end(), [](const Order& a, const Order& b) { return a.depth > b.depth; });
    f.fx.quads.reserve(order_.size());
    for (const Order& o : order_) f.fx.quads.push_back(unsorted_[o.index]);
}

// Tracers are streaks along the way a bullet makes while the shutter is open
void TcEffects::BuildTracers(RenderFrameData& f) {
    if (data_->tracer < 0) return;
    const TcFxPicture& pic = data_->pictures[static_cast<size_t>(data_->tracer)];
    for (const TracerInstance& t : f.tracers) {
        const Vec3 way = t.end - t.start;
        const float len = length(way);
        if (len < 0.05f) continue;
        const Vec3 mid = (t.start + t.end) * 0.5f;
        if (!TestSphereInFrustum(frustum_, mid, len * 0.5f)) continue;
        TcFxQuad q;
        q.pos = mid;
        q.dir = way / len;
        q.kind = 1.0f;
        q.half_w = len * 0.5f;
        q.half_h = std::max(0.028f, distance(mid, cam_) * 0.0011f);
        q.color = Vec3{ t.color.x, t.color.y, t.color.z } * (t.intensity * 6.0f);
        q.alpha = 1.0f;
        q.light = 0.0f;
        // Two streaks, one above the other
        q.uv[0] = pic.uv[0];
        q.uv[1] = pic.uv[1];
        q.uv_w = pic.uv[2] - pic.uv[0];
        q.uv_h = (pic.uv[3] - pic.uv[1]) * 0.5f;
        order_.push_back({ dot(mid - cam_, fwd_), static_cast<uint32_t>(unsorted_.size()) });
        unsorted_.push_back(q);
    }
}

void TcEffects::BuildLights(RenderFrameData& f) {
    struct Candidate { TcFxLight light; float worth; };
    std::vector<Candidate> all;
    // Where the current is cut the eyes are wide open, and a flash lights up the whole hall
    constexpr float kFlashReach = 17.0f;
    const auto dark_at = [&](const Vec3& p) {
        float dark = 0.0f;
        if (level_) for (size_t s = 0u; s < std::min(f.power.size(), level_->power.sections.size()); ++s) {
            if (const float gone = 1.0f - PowerMean(f.power[s]); gone > dark) dark = std::max(dark, gone * level_->power.sections[s].Share(p));
        }
        return dark;
    };
    for (const Source& s : sources_) {
        if (s.emitter < 0 || s.age < 0.0f || s.ended) continue;
        const TcFxEmitter& e = data_->emitters[static_cast<size_t>(s.emitter)];
        if (!e.light) continue;
        const float power = e.light_power.At(0.0f, EmitterAge(s, e)) * s.power;
        if (power <= 0.0f) continue;
        Candidate c;
        c.light.pos = s.world.transform_point(e.light_pivot);
        c.light.radius = std::max(0.1f, e.light_radius);
        c.light.color = e.light_color * power;
        // (TC has a second, glaring one of some centimetres in each muzzle, which only shines on the gun itself)
        if (!f.power.empty() && c.light.radius > 1.5f && dark_at(c.light.pos) > 0.5f) c.light.reach = std::max(kFlashReach, c.light.radius);
        const float d2 = distance_sq(c.light.pos, cam_);
        if (d2 > 100.0f * 100.0f || !TestSphereInFrustum(frustum_, c.light.pos, std::max(c.light.radius, c.light.reach))) continue;
        c.worth = (c.light.color.x + c.light.color.y + c.light.color.z) * std::min(c.light.radius, 12.0f) / (d2 + 4.0f);
        all.push_back(c);
    }
    std::sort(all.begin(), all.end(), [](const Candidate& a, const Candidate& b) { return a.worth > b.worth; });
    if (const size_t most = LevelOf(quality_).lights; all.size() > most) all.resize(most);
    f.fx.lights = lamps_;
    f.fx.lights.insert(f.fx.lights.end(), gun_lamps_.lights.begin(), gun_lamps_.lights.end());
    // The lamp in the ceiling of each lift. No wall stops its light, so it shines only where somebody could see it: from inside
    // or through open doors.
    if (level_) {
        for (const LevelLift& h : level_->lifts) {
            const std::vector<LevelMove>& moves = level_->sequences[h.sequence].moves;
            const float t = h.sequence < f.sequence_times.size() ? std::max(0.0f, f.sequence_times[h.sequence]) : 0.0f;
            const float up = moves[0].parts[1].At(t);
            const Vec3 eye = h.frame.inverse().transform_point(cam_);
            float seen = std::fabs(eye.x) < h.half_width + 0.1f && eye.z < 0.1f && eye.z > -h.depth && eye.y > up && eye.y < up + h.height ? 1.0f : 0.0f;
            for (size_t k = 1u; k < moves.size(); ++k) seen = std::max(seen, saturate(std::fabs(moves[k].parts[0].At(t)) * 2.0f));
            TcFxLight l;
            l.pos = h.frame.transform_point({ 0.0f, up + h.height - 0.1f, -0.5f * h.depth });
            l.radius = h.height + 0.15f;
            if (const int32_t s = level_->power.At(l.pos); s >= 0 && static_cast<size_t>(s) < f.power.size()) seen *= PowerLamp(f.power[static_cast<size_t>(s)], h.sequence);
            l.color = Vec3{ 1.0f, 0.93f, 0.80f } * (2.2f * seen);
            if (seen > 0.0f && distance_sq(l.pos, cam_) < 60.0f * 60.0f && TestSphereInFrustum(frustum_, l.pos, l.radius)) f.fx.lights.push_back(l);
        }
    }
    for (const Candidate& c : all) f.fx.lights.push_back(c.light);
}

// Blasts and fires that change the picture: by how old they are, how far away, and how squarely the player looks at them
void TcEffects::BuildScreens(RenderFrameData& f, float dt) {
    if (screens_.empty() && standing_screens_.empty()) return;
    const auto at = [](const TcCurve& c, float t) { return saturate(((c.x * t + c.y) * t + c.z) * t + c.w); };
    const auto seen = [&](const Screen& s) {
        const Vec3 to = s.pos - cam_;
        const float away = length(to);
        if (away >= s.what->reach) return 0.0f;
        const float angle = std::acos(clamp_val(dot(to, fwd_) / std::max(away, 0.01f), -1.0f, 1.0f)) / 3.14159265f;
        return at(s.what->over_angle, angle) * at(s.what->over_distance, away / s.what->reach);
    };
    const auto add = [&](const Screen& s, float strength) {
        if (strength < 0.004f) return;
        for (TcFxScreen& o : f.fx.screens) {
            if (o.environment != s.what->environment) continue;
            o.strength = std::max(o.strength, strength);
            return;
        }
        f.fx.screens.push_back({ s.what->environment, strength });
    };
    for (const Screen& s : standing_screens_) {
        if (distance_sq(s.pos, cam_) < s.what->reach * s.what->reach && (s.logic < 0 || logic_.Runs(s.logic))) add(s, seen(s) * at(s.what->over_life, 0.0f));
    }
    for (Screen& s : screens_) {
        s.age += dt;
        if (s.age < 0.0f) continue;
        if (s.what->once && s.kept < 0.0f) s.kept = seen(s);
        // One without an end belongs to an effect that burns on: it stays as long as such fires usually do
        const float life = s.what->lifetime > 0.0f ? s.what->lifetime : 20.0f;
        if (s.age >= life) { s.what = nullptr; continue; }
        add(s, (s.kept >= 0.0f ? s.kept : seen(s)) * at(s.what->over_life, s.what->lifetime > 0.0f ? s.age / life : 0.0f));
    }
    std::erase_if(screens_, [](const Screen& s) { return s.what == nullptr; });
}

void TcEffects::Update(RenderFrameData& f) {
    f.fx.Clear();
    if (!f.render_3d_world) return;
    if (!data_) {
        if (shapes_.empty()) return;
        f.fx.people_only = true;
        cam_ = f.camera_pos;
        frustum_ = Frustum6Planes::FromViewProj(f.camera_view_proj);
        return BuildPeople(f);
    }
    if (guest_) return UpdateAsGuest(f);
    std::erase_if(f.loose_meshes, IsOurs);
    f.fx.active = true;
    cam_ = f.camera_pos;
    fwd_ = f.camera_fwd;
    frustum_ = Frustum6Planes::FromViewProj(f.camera_view_proj);
    const float dt = clamp_val(f.dt_sec, 0.0f, 0.1f);
    now_ += dt;
    f.debris_chunks.clear(); // TC's effects throw their own splinters
    if (f.round != round_) {
        round_ = f.round;
        NewRound();
    }
    RunLogic(f, dt);
    SinkCars(f);
    UpdatePlaced();
    if (dt > 0.0f) {
        lamps_.clear();
        MakeRoom(dt);
        TakeEvents(f);
        TakeImpacts(f);
        TakeShots(f);
        TakeFlights(f);
        TakeTorch(f);
        TakeSteps(f, dt);
        UpdateFires(f, dt);
        StageClock::Mark("effects: what happened");
        RunSources(dt);
        RunParticles(dt);
        StageClock::Mark("effects: particles");
    }
    for (const TcFxSound& s : lasting_) if (distance_sq(s.pos, cam_) < 100.0f * 100.0f) f.fx.lasting.push_back(s);
    for (const BurningFx& b : f.burning) if (distance_sq(Row(b.at, 3), cam_) < 100.0f * 100.0f) f.fx.lasting.push_back({ b.fx, Row(b.at, 3) });
    if (level_->tc_carried) gun_lamps_.Update(f, *data_, *level_->tc_carried, frustum_, dt, now_);
    StageClock::Mark("effects: lamps on guns");
    BuildQuads(f);
    StageClock::Mark("effects: quads");
    BuildLights(f);
    StageClock::Mark("effects: lights");
    BuildPeople(f);
    StageClock::Mark("effects: people");
    BuildDecals(f);
    StageClock::Mark("effects: marks");
    BuildScreens(f, dt);
    // The sprites and marks of other maps stay away
    f.particles.clear();
    f.tracers.clear();
    f.bullet_decals.clear();
    f.scorch_decals.clear();
    f.blast_waves.clear();
}

// Maps of other games keep their own light, marks and sprites. Their eye does not adapt, so what glows gets a brightness
// that suits their weather, and explosions light up what is around them, which TC leaves to its adapted picture.
void TcEffects::UpdateAsGuest(RenderFrameData& f) {
    std::erase_if(f.loose_meshes, IsOurs);
    f.fx.guest = true;
    cam_ = f.camera_pos;
    fwd_ = f.camera_fwd;
    frustum_ = Frustum6Planes::FromViewProj(f.camera_view_proj);
    const float dt = clamp_val(f.dt_sec, 0.0f, 0.1f);
    now_ += dt;
    glow_ = f.weather == WeatherPreset::NightNvgOps ? 0.10f : f.weather == WeatherPreset::TropicalNoon ? 0.16f : 0.13f;
    const bool fights = level_->tc_rules; // a level of TC2 where people fight as on TC's
    if (dt > 0.0f) {
        for (const TcFxEvent& e : f.fx_events) {
            const int32_t fx = data_->Find(e.fx);
            if (fx < 0) continue;
            StartAt(fx, e.pos, e.dir, e.scale, 1500.0f);
            const std::vector<TcFxEffect::Part>& parts = data_->effects[static_cast<size_t>(fx)].parts;
            const bool flashes = !fights || std::any_of(parts.begin(), parts.end(), [&](const TcFxEffect::Part& p) {
                return p.emitter >= 0 && data_->emitters[static_cast<size_t>(p.emitter)].light;
            });
            if (flashes && glares_.size() < 16u) glares_.push_back({ e.pos, 0.0f });
        }
        if (fights) {
            TakeImpacts(f);
            TakeShots(f);
            TakeFlights(f);
            TakeTorch(f);
        }
        UpdateFires(f, dt);
        RunSources(dt);
        RunParticles(dt);
    }
    BuildQuads(f);
    if (fights) {
        f.particles.clear();
        f.tracers.clear();
        f.blast_waves.clear();
    }
    BuildLights(f);
    const float dark = f.weather == WeatherPreset::NightNvgOps ? 1.0f : f.weather == WeatherPreset::GoldenSunset ? 0.6f : 0.3f;
    for (TcFxLight& l : f.fx.lights) {
        const float much = std::max(l.color.x, std::max(l.color.y, l.color.z)), way = l.pos.x * 1.7f + l.pos.z * 2.3f;
        const float flicker = 0.84f + 0.11f * std::sin(now_ * 17.0f + way) + 0.05f * std::sin(now_ * 37.3f + way * 2.1f);
        l.color *= std::min(0.5f * dark * much, 1.8f) / std::max(much, 1e-3f) * flicker;
    }
    for (Glare& g : glares_) {
        g.age += dt;
        const float left = saturate(1.0f - g.age / 0.7f);
        TcFxLight l;
        l.pos = g.pos + Vec3{ 0.0f, 1.5f + 5.0f * g.age, 0.0f };
        l.radius = 40.0f;
        l.color = Vec3{ 1.0f, 0.50f + 0.12f * left, 0.16f + 0.14f * left } * (3.2f * left * left);
        if (distance_sq(l.pos, cam_) < 420.0f * 420.0f) f.fx.lights.insert(f.fx.lights.begin(), l);
    }
    std::erase_if(glares_, [](const Glare& g) { return g.age >= 0.7f; });
}

// --------------------------------------------------------------------------------------------------------------- people

// Splits each soldier model into a few round groups of vertices
void TcEffects::BuildShapes() {
    constexpr size_t kBalls = 14u;
    shapes_.resize(level_->soldier_variant_meshes.size());
    for (size_t v = 0u; v < shapes_.size(); ++v) {
        const LoadedMesh& m = level_->soldier_variant_meshes[v];
        SoldierShape& s = shapes_[v];
        if (!m.valid() || !m.skinning_valid()) continue;
        s.mirror = m.needs_palette_mirror_x();
        s.moved = m.has_skin_post_transform;
        if (s.moved) {
            s.post = m.skin_post_transform;
            s.inv_post = s.post.inverse();
        }
        struct Point { Vec3 pos; uint32_t bone; };
        std::vector<Point> points;
        const size_t step = std::max<size_t>(1u, m.vertices.size() / 2500u);
        for (size_t i = 0u; i < m.vertices.size(); i += step) {
            const SkinVertexData& w = m.skin_vertices[i];
            int best = 0;
            for (int k = 1; k < 4; ++k) if (w.bone_weights[k] > w.bone_weights[best]) best = k;
            points.push_back({ m.vertices[i].pos, w.bone_indices[best] });
        }
        if (points.size() < kBalls * 4u) continue;
        std::vector<Vec3> mid{ points[0].pos };
        while (mid.size() < kBalls) {
            size_t far_one = 0u;
            float most = -1.0f;
            for (size_t i = 0u; i < points.size(); ++i) {
                float d = 1e9f;
                for (const Vec3& c : mid) d = std::min(d, distance_sq(c, points[i].pos));
                if (d > most) { most = d; far_one = i; }
            }
            mid.push_back(points[far_one].pos);
        }
        std::vector<uint32_t> group(points.size(), 0u);
        for (int round = 0; round < 12; ++round) {
            std::vector<Vec3> sum(kBalls);
            std::vector<float> n(kBalls, 0.0f);
            for (size_t i = 0u; i < points.size(); ++i) {
                float d = 1e9f;
                for (uint32_t k = 0u; k < kBalls; ++k) {
                    if (const float e = distance_sq(mid[k], points[i].pos); e < d) { d = e; group[i] = k; }
                }
                sum[group[i]] += points[i].pos;
                n[group[i]] += 1.0f;
            }
            for (size_t k = 0u; k < kBalls; ++k) if (n[k] > 0.0f) mid[k] = sum[k] / n[k];
        }
        float chest = 1e9f;
        for (uint32_t k = 0u; k < kBalls; ++k) {
            std::unordered_map<uint32_t, uint32_t> votes;
            float spread = 0.0f, n = 0.0f;
            for (size_t i = 0u; i < points.size(); ++i) {
                if (group[i] != k) continue;
                ++votes[points[i].bone];
                spread += distance_sq(mid[k], points[i].pos);
                n += 1.0f;
            }
            if (n < 3.0f) continue;
            SoldierShape::Ball b{ mid[k], clamp_val(std::sqrt(spread / n) * 1.05f, 0.05f, 0.24f), 0u };
            uint32_t most = 0u;
            for (const auto& [bone, count] : votes) if (count > most || (count == most && bone < b.bone)) { most = count; b.bone = bone; }
            // Somewhere between hips and shoulders
            const float off = std::fabs(b.center.y - lerp(m.bounds.min_pt.y, m.bounds.max_pt.y, 0.66f)) + std::fabs(b.center.x);
            if (off < chest) { chest = off; s.chest = s.balls.size(); }
            s.balls.push_back(b);
        }
    }
}

// Blood spreads under somebody who has been lying still for a while
void TcEffects::WatchDead(const Vec3& chest) {
    Dead* known = nullptr;
    for (Dead& d : dead_) if (!d.seen && distance_sq(d.pos, chest) < 0.6f * 0.6f) { known = &d; break; }
    if (!known) {
        dead_.push_back({ chest, now_, false, false });
        known = &dead_.back();
    }
    if (distance_sq(known->pos, chest) > 0.03f * 0.03f) known->since = now_;
    known->pos = chest;
    known->seen = true;
    if (!known->done && now_ - known->since > 1.2f && data_->blood_pool >= 0) {
        known->done = true;
        const TcFxDecal& d = data_->decals[static_cast<size_t>(data_->blood_pool)];
        AddMark(data_->blood_pool, chest - Vec3{ 0.0f, 0.35f, 0.0f }, { 0.0f, 1.0f, 0.0f }, d.size + Random(-d.random_size, d.random_size), 0.55f, 0.0f);
    }
}

void TcEffects::BuildPeople(RenderFrameData& f) {
    last_bodies_.swap(bodies_);
    bodies_.clear();
    for (Dead& d : dead_) d.seen = false;
    struct Near { float away; uint32_t index; };
    std::vector<Near> near_ones;
    const size_t count = std::min({ f.soldiers.size(), f.soldier_palette_offsets.size(), f.soldier_palette_counts.size(), f.soldier_variant_indices.size() });
    for (uint32_t i = 0u; i < count; ++i) {
        const float away = distance_sq(f.soldiers[i].pos, cam_);
        if (away < 60.0f * 60.0f) near_ones.push_back({ away, i });
    }
    std::sort(near_ones.begin(), near_ones.end(), [](const Near& a, const Near& b) { return a.away < b.away || (a.away == b.away && a.index < b.index); });
    for (const Near& near_one : near_ones) {
        const SoldierInstance& s = f.soldiers[near_one.index];
        const uint32_t model = f.soldier_variant_indices[near_one.index];
        const uint32_t first = f.soldier_palette_offsets[near_one.index], bones = f.soldier_palette_counts[near_one.index];
        if (model >= shapes_.size() || shapes_[model].balls.empty() || first == UINT32_MAX || static_cast<size_t>(first) + bones > f.skin_palettes.size()) continue;
        const bool dead = (s.team_and_flags & (1u << 6)) != 0u;
        const bool seen = TestSphereInFrustum(frustum_, s.pos + Vec3{ 0.0f, 0.9f, 0.0f }, 2.2f);
        if (!dead && !seen) continue;
        if (f.fx.people.size() >= 48u) break;
        const SoldierShape& shape = shapes_[model];
        const Mat4 place = Mat4::rotation_y(s.yaw) * Mat4::translation(s.pos);
        Body body;
        body.pos = s.pos;
        body.model = model;
        const size_t n = std::min<size_t>(shape.balls.size(), body.balls.size());
        for (size_t k = 0u; k < n; ++k) {
            const SoldierShape::Ball& b = shape.balls[k];
            if (b.bone >= bones) { body.balls[k] = s.pos; continue; }
            const Mat4& raw = f.skin_palettes[first + b.bone];
            Vec3 c = b.center;
            if (shape.moved) c = shape.inv_post.transform_point(c);
            c = (shape.mirror ? ConjugateMirrorX(raw) : raw).transform_point(c);
            if (shape.moved) c = shape.post.transform_point(c);
            body.balls[k] = place.transform_point(c);
        }
        if (dead && data_) WatchDead(body.balls[std::min(shape.chest, n - 1u)]);
        if (!seen) continue;

        const Body* before = nullptr;
        float nearest = 0.7f * 0.7f;
        for (const Body& l : last_bodies_) {
            if (l.model != model) continue;
            if (const float d = distance_sq(l.pos, s.pos); d < nearest) { nearest = d; before = &l; }
        }
        TcFxPerson p;
        for (size_t k = 0u; k < n; ++k) p.middle += body.balls[k] / static_cast<float>(n);
        p.first = static_cast<float>(f.fx.balls.size());
        p.count = static_cast<float>(n);
        p.radius = 0.0f;
        for (size_t k = 0u; k < n; ++k) {
            TcFxBall ball;
            ball.pos = body.balls[k];
            ball.radius = shape.balls[k].radius;
            if (before) ball.moved = body.balls[k] - before->balls[k];
            p.radius = std::max(p.radius, distance(p.middle, ball.pos) + ball.radius);
            f.fx.balls.push_back(ball);
        }
        p.radius = std::min(p.radius, 1.6f) + 0.55f;
        // Outside most of the light comes from above and is blocked for real by the shadow maps or rays
        p.shade = lerp(0.95f, 0.55f, data_ ? saturate(look_.OpenSky(p.middle)) : 1.0f) * saturate((60.0f - std::sqrt(near_one.away)) / 12.0f);
        f.fx.people.push_back(p);
        bodies_.push_back(body);
    }
    std::erase_if(dead_, [](const Dead& d) { return !d.seen; });
}

} // namespace turncoat::render

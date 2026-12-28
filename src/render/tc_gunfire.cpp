#include "tc_gunfire.h"

#include "../assets/tc_own_hands.h"
#include "../assets/tc_turns.h"
#include "../core/game_state.h"
#include "holiday_builder.h"

#include <algorithm>
#include <cmath>

namespace turncoat::render {

namespace {

constexpr uint32_t kIds = 0xD0000000u;           // MeshInstance::id of ours; the renderers give no shadow to what is above 0x40000000
bool IsOurs(const MeshInstance& m) { return (m.id & 0xF0000000u) == kIds; }

constexpr float kSeen = 22.0f;                   // m, further away a case is smaller than a dot
constexpr size_t kMost = 160u, kMostFlying = 56u;
constexpr float kOwnStay = 25.0f, kOthersStay = 9.0f, kGoes = 0.4f; // seconds

constexpr float kFlashes = 110.0f, kFlashOff = 1.7f, kOwnFlashOff = 1.0f; // m: how far away they are put right, and how far off they may have been

// One case, turned like on a lathe. All in millimetres: radius of the rim, of the groove before it, of the body at its rear
// and front end, of the neck; and how far from the rear end the body, the shoulder and the whole case reach.
struct Shape { float rim, groove, rear, front, neck, wall, body, shoulder, length; };
constexpr Shape kShapes[3] = {
    { 4.80f, 4.20f, 4.78f, 4.50f, 3.21f, 0.30f, 36.5f, 39.5f, 44.7f },
    { 6.01f, 5.20f, 5.97f, 5.77f, 4.36f, 0.35f, 39.6f, 43.6f, 51.2f },
    { 4.98f, 4.45f, 4.96f, 4.83f, 4.83f, 0.28f, 18.0f, 18.4f, 19.1f },
};

// m from where the picture of the world begins. The first 4 % of the depth belong to the hands (dx12_renderer.cpp), what lies in there covers them
constexpr float kHands = 0.011f, kClear = 0.014f;

float HalfOf(uint8_t kind) { return 0.0005f * kShapes[kind].length; } // m, of its length

struct Point { float r, z, v; bool edge; };      // edge: a sharp one, the light breaks there

void Turn(holiday::Builder& b, const std::vector<Point>& line, int sides) {
    std::vector<uint32_t> before, now;
    for (size_t k = 0u; k < line.size(); ++k) {
        const auto ring = [&] {
            now.clear();
            for (int i = 0; i <= sides; ++i) {
                const float a = 2.0f * kPi * static_cast<float>(i % sides) / static_cast<float>(sides);
                now.push_back(b.Corner({ -line[k].r * std::sin(a), line[k].r * std::cos(a), line[k].z }, static_cast<float>(i) / static_cast<float>(sides), line[k].v));
            }
        };
        ring();
        for (size_t i = 0u; k > 0u && i < static_cast<size_t>(sides); ++i) {
            b.Face(before[i], now[i + 1u], now[i]);
            b.Face(before[i], before[i + 1u], now[i + 1u]);
        }
        if (line[k].edge) {
            b.Smooth();
            ring();
        }
        before = now;
    }
}

MeshLodLevel Build(const Shape& s, int32_t picture, int sides, bool fine) {
    constexpr float mm = 0.001f;
    const float back = -0.5f * s.length;
    const auto at = [&](float r, float z, float v, bool edge = true) { return Point{ r * mm, (back + z) * mm, v, edge }; };
    // v runs over the picture: 0..0.2 the rear face from its middle, 0.2..0.8 along the outside, 0.8..1 the inside
    const auto out = [&](float z) { return 0.2f + 0.6f * z / s.length; };
    std::vector<Point> line{ at(0.0f, 0.0f, 0.0f, false), at(s.rim, 0.0f, 0.2f) };
    if (fine) {
        for (const auto& [r, z] : { std::pair{ s.rim, 1.1f }, std::pair{ s.groove, 1.5f }, std::pair{ s.groove, 2.5f }, std::pair{ s.rear, 3.2f } }) line.push_back(at(r, z, out(z)));
    }
    line.push_back(at(s.front, s.body, out(s.body), false));
    if (s.neck < s.front - 0.1f) line.push_back(at(s.neck, s.shoulder, out(s.shoulder), false));
    line.push_back(at(s.neck, s.length, 0.8f));
    line.push_back(at(s.neck - s.wall, s.length, 0.82f));
    if (fine) line.push_back(at(s.neck - s.wall, s.length * 0.55f, 1.0f));
    line.push_back(at(0.0f, s.length * (fine ? 0.55f : 0.93f), 1.0f, false));
    holiday::Builder b;
    b.Begin({ "brass_case", { 1.0f, 1.0f, 1.0f, 1.0f }, picture, -1, 0.80f, false, 0.0f, MaterialClass::BareMetal });
    b.out.submeshes.back().metallic_scale = 0.90f;
    Turn(b, line, sides);
    return b.Take();
}

// Which of our own guns somebody has in their hands: `held` as in SoldierInstance and TcShotEvent
const assets::OwnGun& GunOf(uint32_t kit, uint32_t held) {
    return assets::OwnGunOf(held == 1u ? assets::kOwnPistol : held == 2u ? assets::kOwnLauncher : std::min<size_t>(kit, 4u));
}
uint32_t HeldBy(const PlayerHudState& h) {
    return h.active_slot == static_cast<uint8_t>(KitEquipSlot::Sidearm) ? 1u : HudHoldsPrimary(h) ? 0u : 2u;
}

// The gun in the player's hands as they see it, null = they see none
const SkinnedMeshDraw* InHand(const RenderFrameData& f) {
    const SkinnedMeshDraw* gun = nullptr;
    for (const SkinnedMeshDraw& d : f.skinned_draws) if (d.is_1p_overlay && d.has_weapon_root_cam) gun = &d;
    return f.hud.player_alive && !f.hud.free_cam && !f.outside.on && !f.through_scope ? gun : nullptr;
}

// The way from the lens the hands are drawn with to that of the world: things beside the middle of the picture move
float LensOf(const RenderFrameData& f) {
    const float hands = lerp(58.0f, 48.0f, saturate(f.tactical_beam.viewmodel_ads_blend));
    return std::tan(deg_to_rad(f.camera_fov_deg) * 0.5f) / std::tan(deg_to_rad(hands) * 0.5f);
}

// Where something is to be seen that lies there in the space of the gun in the player's hands
Vec3 SeenAt(const RenderFrameData& f, const Mat4& gun, const Vec3& local) {
    const Vec3 v = gun.transform_point(local);
    return f.camera_pos + (f.camera_right * v.x + f.camera_up * v.y) * LensOf(f) + f.camera_fwd * v.z;
}

Quat TurnOf(const Mat4& m) {
    const auto row = [&](int i) { return normalize(Vec3{ m.m[i][0], m.m[i][1], m.m[i][2] }); };
    const Vec3 z = row(2), x = normalize(cross(row(1), z), { 1.0f, 0.0f, 0.0f });
    return assets::turns::of_axes(x, cross(z, x), z);
}

// The flash of each gun. Pistols puff. Rifles throw a flame along their barrel, about half as long as that, now and then a longer or
// a shorter one or none. The gun of a support man makes a starfish of thick flames, and a blast as long as its barrel.
constexpr TcGunfire::GunFlash kPistolFlash{ FlashLook::Pistol, 1.0f, 0.30f, 0.03f, 0.09f, 0.035f, 0.050f, 0.30f };
constexpr TcGunfire::GunFlash kRifleFlash{ FlashLook::Rifle, 1.0f, 0.84f, 0.13f, 0.40f, 0.060f, 0.105f, 0.60f };
constexpr TcGunfire::GunFlash kMarksmanFlash{ FlashLook::Rifle, 1.1f, 0.90f, 0.16f, 0.50f, 0.065f, 0.120f, 0.65f };
constexpr TcGunfire::GunFlash kGunnerFlash{ FlashLook::Heavy, 1.35f, 1.0f, 0.42f, 0.66f, 0.170f, 0.230f, 1.0f };
constexpr TcGunfire::GunFlash kTubeFlash{ FlashLook::Pistol, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f };
const TcGunfire::GunFlash* FlashOf(uint32_t kit, uint32_t held) {
    if (held != 0u) return held == 1u ? &kPistolFlash : &kTubeFlash;
    return kit == 1u ? &kGunnerFlash : kit == 3u ? &kMarksmanFlash : &kRifleFlash;
}

// 0 .. 1, always the same for the same shot and k: FlashDie of the shaders
float Die(float shot, float k) {
    const auto rest = [](float x) { return x - std::floor(x); };
    Vec3 p{ rest(shot * 0.6180340f + k * 0.1031f), rest(k * 0.7548777f + shot * 0.0973f), rest((shot + k) * 0.5698403f + 0.31f) };
    const float d = p.x * (p.y + 33.33f) + p.y * (p.z + 33.33f) + p.z * (p.x + 33.33f);
    return rest((p.x + p.y + 2.0f * d) * (p.z + d));
}

} // namespace

void TcGunfire::SetLevel(LoadedLevel& level) {
    cases_.clear();
    time_ = -1.0f;
    const int32_t picture = holiday::AddPicture(level, "brass_case", 64u, [](float u, float v) {
        const float grain = 0.94f + 0.06f * holiday::Noise(u, v, 32, 16, 11), cloudy = 0.90f + 0.10f * holiday::Noise(u, v, 4, 6, 12);
        Vec3 c{ 0.96f, 0.75f, 0.42f };
        if (v < 0.2f) {                                                  // the rear face: a silver primer with the mark of the firing pin
            const float r = v / 0.2f;
            if (r < 0.45f) c = { 0.80f, 0.79f, 0.76f };
            c = c * (r < 0.13f ? 0.45f : r > 0.41f && r < 0.49f ? 0.40f : 1.0f);
        } else if (v < 0.8f) {                                           // the outside: heat has stained it towards the mouth
            const float hot = smoothstep(0.62f, 0.78f, v + 0.03f * holiday::Noise(u, v, 6, 4, 13));
            c = lerp(c, Vec3{ 0.66f, 0.49f, 0.36f }, hot);
        } else if (v > 0.83f) {
            c = Vec3{ 0.30f, 0.24f, 0.17f } * (1.0f - 0.8f * smoothstep(0.83f, 0.95f, v)); // burnt inside
        }
        c = c * (grain * cloudy);
        return Vec4{ c.x, c.y, c.z, 1.0f };
    });
    static constexpr const char* kNames[3] = { "brass_case_rifle", "brass_case_marksman", "brass_case_pistol" };
    for (size_t k = 0u; k < meshes_.size(); ++k) {
        std::vector<MeshLodLevel> levels;
        levels.push_back(Build(kShapes[k], picture, 20, true));
        levels.push_back(Build(kShapes[k], picture, 8, false));
        meshes_[k] = holiday::AddMesh(level, kNames[k], std::move(levels));
    }
}

float TcGunfire::Roll(float low, float high) {
    dice_ ^= dice_ << 13u;
    dice_ ^= dice_ >> 17u;
    dice_ ^= dice_ << 5u;
    return low + (high - low) * static_cast<float>(dice_ & 0xFFFFFFu) / 16777215.0f;
}

// The match puts a flash about where the gun would be. Here it goes to the opening of the barrel that is nearest to it, takes the
// looks of that gun, and gets its flames
void TcGunfire::Blaze(RenderFrameData& f) const {
    if (std::none_of(f.particles.begin(), f.particles.end(), [](const ParticleInstance& p) { return FlashShapeOf(p) != 0u; })) return;
    muzzles_.clear();
    const auto add = [&](const Mat4& gun, uint32_t kit, uint32_t held) {
        if (gun.m[3][3] < 0.5f || distance_sq({ gun.m[3][0], gun.m[3][1], gun.m[3][2] }, f.camera_pos) > kFlashes * kFlashes) return;
        const auto way = [&](const Vec3& v) { return normalize(gun.transform_dir(v)); };
        muzzles_.push_back({ gun.transform_point(GunOf(kit, held).muzzle), way({ 1.0f, 0.0f, 0.0f }), way({ 0.0f, 1.0f, 0.0f }), way({ 0.0f, 0.0f, 1.0f }), FlashOf(kit, held) });
    };
    for (size_t i = 0u; i < f.soldiers.size() && i < f.soldier_weapon_transforms.size(); ++i) {
        const uint32_t s = f.soldiers[i].team_and_flags;
        if ((s & (1u << 6)) == 0u) add(f.soldier_weapon_transforms[i], unpack_soldier_kit(s), unpack_soldier_held_item(s));
    }
    if (f.outside.on && f.player_downed_has_weapon) add(f.player_downed_weapon, static_cast<uint32_t>(f.hud.kit), HeldBy(f.hud));
    Muzzle own;
    const SkinnedMeshDraw* const mine = InHand(f);
    const float aims = mine ? saturate(f.tactical_beam.viewmodel_ads_blend) : 0.0f;
    if (mine) {
        own.pos = SeenAt(f, mine->weapon_root_cam, f.own_muzzle);
        const auto way = [&](const Vec3& v) { return SeenAt(f, mine->weapon_root_cam, f.own_muzzle + v) - own.pos; }; // stretched by the lens, like the gun
        own.right = way({ 1.0f, 0.0f, 0.0f });
        own.up = way({ 0.0f, 1.0f, 0.0f });
        own.ahead = way({ 0.0f, 0.0f, 1.0f });
        own.flash = FlashOf(static_cast<uint32_t>(f.hud.kit), HeldBy(f.hud));
    }
    const size_t many = f.particles.size();
    for (size_t i = 0u; i < many; ++i) {
        ParticleInstance p = f.particles[i];
        if (FlashShapeOf(p) == 0u) continue;
        const Muzzle* best = nullptr;
        float nearest = kFlashOff * kFlashOff;
        for (const Muzzle& m : muzzles_) {
            if (const float d = distance_sq(m.pos, p.pos); d < nearest) { nearest = d; best = &m; }
        }
        // Their own: in this very program the match has put it right already, one that a server tells of is only somewhere near
        const bool by_me = mine && distance_sq(p.pos, own.pos) < std::min(nearest, kOwnFlashOff * kOwnFlashOff);
        if (by_me) best = &own;
        if (!best) continue;
        const GunFlash& g = *best->flash;
        SetFlashLook(p, g.look);
        const uint32_t shape = FlashShapeOf(p);
        const bool heavy = g.look == FlashLook::Heavy;
        p.size *= heavy ? lerp(g.size, 2.0f * g.size, aims) : g.size;
        // Seen from the side it blows forward, seen from the front it surrounds the opening
        p.pos = best->pos;
        if (!by_me) p.pos += best->ahead * (0.015f + 0.30f * p.size * FlashSizeOf(shape) * length(cross(best->ahead, normalize(f.camera_pos - best->pos))));
        f.particles[i] = p;

        // The flames. Something that hides the flash has made it faint, then there are none
        const float left = 1.0f - std::min(p.age_frac, 0.95f);
        if (p.color.w < 0.30f * left || f.particles.size() + 8u > kMaxParticles) continue;
        const auto die = [&](float k) { return Die(static_cast<float>(shape), k); };
        const float lens = by_me ? length(own.right) : 1.0f, much = std::min(1.0f, p.color.w / left * 1.2f) * left;
        uint32_t n = 0u;
        const auto flame = [&](const Vec3& way, float reach, float wide, float heat, float through_sights) {
            ParticleInstance q;
            q.pos = best->pos;
            q.size = wide * lens;
            const Vec3 to = (best->right * way.x + best->up * way.y + best->ahead * way.z) * reach;
            q.color = { to.x, to.y, to.z, much * lerp(1.0f, through_sights, aims) };
            q.age_frac = p.age_frac;
            q.type = static_cast<uint32_t>(ParticleType::GunFlame);
            q.rotation = static_cast<float>(1u + (shape * 13u + ++n * 101u) % 997u); // each has a shape of its own
            q.emissive = heat;
            f.particles.push_back(q);
        };
        if (die(80.0f) < g.often) {
            flame({ 0.06f * (die(83.0f) - 0.5f), 0.06f * (die(84.0f) - 0.5f), 1.0f }, lerp(g.shortest, g.longest, die(81.0f)), lerp(g.thin, g.thick, die(82.0f)), g.heat, heavy ? 0.22f : 0.35f); // right behind the target
        }
        if (!heavy) continue;
        const uint32_t arms = 5u + static_cast<uint32_t>(die(85.0f) * 2.99f); // of the starfish: outward and a little forward
        const float close = by_me ? 0.8f : 1.0f;                              // right before their eyes, where it would cover what they shoot at
        for (uint32_t k = 0u; k < arms; ++k) {
            const float from = 90.0f + 5.0f * static_cast<float>(k);
            const float round = die(86.0f) * kTwoPi + kTwoPi * (static_cast<float>(k) + 0.6f * (die(from) - 0.5f)) / static_cast<float>(arms);
            const float out = deg_to_rad(lerp(50.0f, 80.0f, die(from + 1.0f)));
            flame({ std::cos(round) * std::sin(out), std::sin(round) * std::sin(out), std::cos(out) }, close * lerp(0.20f, 0.40f, std::pow(die(from + 2.0f), 0.8f)), close * lerp(0.10f, 0.155f, die(from + 3.0f)), 0.9f, 0.60f);
        }
    }
}

void TcGunfire::Throw(const RenderFrameData& f, const TcShotEvent& s, const Vec3& walks) {
    if (s.held > 1u) return; // launchers and the guns of vehicles keep theirs
    const bool pistol = s.held == 1u;
    Case c;
    c.kind = pistol ? 2u : 0u;
    for (const TcPrimaryInfo& p : kTcPrimaries) {
        if (!pistol && p.id == s.weapon && (p.cat == TcWeaponCategory::SemiAutoSniper || p.cat == TcWeaponCategory::BoltSniper)) c.kind = 1u;
        if (!pistol && p.id == s.weapon && p.cat == TcWeaponCategory::Shotgun) return;
    }
    // Where the gun is
    uint32_t kit = static_cast<uint32_t>(f.hud.kit);
    Mat4 gun;
    if (s.by_player && !f.outside.on) {
        const SkinnedMeshDraw* const held = InHand(f);
        if (!held) return;
        c.lens = LensOf(f);
        const auto out = [&](const Vec3& v) { return f.camera_right * v.x + f.camera_up * v.y + f.camera_fwd * v.z; };
        const Mat4& in = held->weapon_root_cam;
        for (int i = 0; i < 3; ++i) {
            const Vec3 a = out({ in.m[i][0], in.m[i][1], in.m[i][2] });
            gun.m[i][0] = a.x; gun.m[i][1] = a.y; gun.m[i][2] = a.z;
        }
        c.pos = SeenAt(f, in, GunOf(kit, s.held).port);
        c.stays = kOwnStay;
        // With the gun at the eye the case comes out nearer than the picture of the world begins, and would be cut open there. Further away and as
        // much larger it looks the same
        const float near_end = dot(c.pos - f.camera_pos, f.camera_fwd) - HalfOf(c.kind) * c.lens;
        if (near_end > 0.03f && near_end < f.near_plane + kClear) {
            const float further = (f.near_plane + kClear) / near_end;
            c.pos = f.camera_pos + (c.pos - f.camera_pos) * further;
            c.lens *= further;
        }
    } else {
        if (distance_sq(s.pos, f.camera_pos) > kSeen * kSeen) return;
        const Mat4* there = nullptr;
        if (s.by_player) {
            if (f.player_downed_has_weapon) there = &f.player_downed_weapon;
        } else if (s.soldier >= 0 && f.soldier_ids.size() == f.soldiers.size()) {
            const size_t i = static_cast<size_t>(std::find(f.soldier_ids.begin(), f.soldier_ids.end(), static_cast<uint32_t>(s.soldier)) - f.soldier_ids.begin());
            if (i < f.soldier_weapon_transforms.size()) {
                there = &f.soldier_weapon_transforms[i];
                kit = unpack_soldier_kit(f.soldiers[i].team_and_flags);
            }
        }
        if (!there || there->m[3][3] < 0.5f) return;
        gun = *there;
        c.pos = gun.transform_point(GunOf(kit, s.held).port);
        if (distance_sq(c.pos, s.pos) > 9.0f) return;
        c.stays = s.by_player ? kOwnStay : kOthersStay;
    }
    if (static_cast<size_t>(std::count_if(cases_.begin(), cases_.end(), [](const Case& o) { return o.lies < 0.0f; })) >= kMostFlying) return;
    if (cases_.size() >= kMost) { // the one that has been lying there the longest goes
        const auto oldest = std::max_element(cases_.begin(), cases_.end(), [](const Case& a, const Case& b) { return a.lies < b.lies; });
        *oldest = cases_.back();
        cases_.pop_back();
    }
    // To the right and up, a pistol's over the shoulder; each a little different. It turns over the way the claw flings it.
    const Vec3 way = pistol ? Vec3{ Roll(1.2f, 2.0f), Roll(1.5f, 2.3f), Roll(-0.9f, -0.1f) } : Vec3{ Roll(1.9f, 3.0f), Roll(0.8f, 1.7f), Roll(-0.2f, 1.1f) };
    c.vel = gun.transform_dir(way) + (s.by_player ? walks : Vec3{});
    c.spin = gun.transform_dir({ Roll(-7.0f, 7.0f), Roll(14.0f, 34.0f), Roll(-7.0f, 7.0f) });
    c.turn = TurnOf(gun);
    c.id = kIds | (++next_ & 0x0FFFFFFFu);
    cases_.push_back(c);
}

void TcGunfire::Move(Case& c, float dt) {
    c.age += dt;
    if (c.lies >= 0.0f) {
        c.lies += dt;
        return;
    }
    const float thick = kShapes[c.kind].rear * 0.001f;
    c.vel.y -= 9.81f * dt;
    c.vel *= 1.0f - 0.25f * dt;
    const Vec3 way = c.vel * dt;
    const float far_out = length(way);
    Vec3 at, n;
    if (far_out > 1e-6f && touch_ && touch_(c.pos, c.pos + way * ((far_out + thick) / far_out), at, n)) {
        c.pos = at + n * (thick + 0.0005f);
        const float into = std::min(dot(c.vel, n), 0.0f);
        c.vel = (c.vel - n * into) * Roll(0.45f, 0.75f) - n * (into * Roll(0.25f, 0.45f));
        // Whichever end hits first throws it round: a new axis, the slower it gets the slower it turns
        const float fast = saturate(length(c.vel) / 2.0f);
        c.spin = Vec3{ Roll(-1.0f, 1.0f), Roll(-1.0f, 1.0f), Roll(-1.0f, 1.0f) } * (30.0f * fast);
        if (n.y > 0.7f && length_sq(c.vel) < 0.45f * 0.45f) {
            const Vec3 z = assets::turns::turned(c.turn, { 0.0f, 0.0f, 1.0f });
            const Vec3 along = normalize(z - n * dot(z, n), normalize(cross(n, { 0.31f, 0.0f, 0.95f })));
            c.flat = assets::turns::of_axes(normalize(cross(n, along)), n, along);
            c.lies = 0.0f;
            return;
        }
    } else {
        c.pos += way;
    }
    const float turns = length(c.spin);
    if (turns > 1e-3f) c.turn = (Quat::from_axis_angle(c.spin, turns * dt) * c.turn).normalized();
}

void TcGunfire::Update(RenderFrameData& f) {
    Blaze(f);
    std::erase_if(f.loose_meshes, IsOurs);
    if (meshes_[0] < 0) return;
    const float dt = time_ < 0.0f ? 0.0f : f.time_sec - time_;
    if (dt < -0.5f) cases_.clear(); // a new round
    const float step = clamp_val(dt, 0.0f, 0.05f);
    const Vec3 went = step > 1e-4f ? (f.camera_pos - eye_) * (1.0f / step) : Vec3{};
    time_ = f.time_sec;
    eye_ = f.camera_pos;
    for (Case& c : cases_) Move(c, step);
    for (const TcShotEvent& s : f.shots) Throw(f, s, length_sq(went) < 12.0f * 12.0f ? went : Vec3{});
    std::erase_if(cases_, [](const Case& c) { return c.lies > c.stays || (c.lies < 0.0f && c.age > 4.0f); });
    for (const Case& c : cases_) {
        const Quat turn = c.lies < 0.0f ? c.turn : assets::turns::mixed(c.turn, c.flat, saturate(c.lies / 0.09f));
        const float size = lerp(c.lens, 1.0f, saturate(c.age / 0.35f)) * (c.lies > c.stays - kGoes ? std::max(0.02f, (c.stays - c.lies) / kGoes) : 1.0f);
        const Vec3 to = c.pos - f.camera_pos;
        if (length_sq(to) < 1.0f && dot(to, f.camera_fwd) < f.near_plane + kHands + HalfOf(c.kind) * size) continue; // cut open: rather none
        f.loose_meshes.push_back({ meshes_[c.kind], c.id, Mat4::scale(size) * turn.to_mat4() * Mat4::translation(c.pos) });
    }
}

} // namespace turncoat::render

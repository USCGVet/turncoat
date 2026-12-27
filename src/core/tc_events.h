#pragma once

// What happens in a TC match and has to be seen and heard: effects and sounds by their TC name,
// bullet impacts by surface, soldiers' voices and the announcer. The simulation reports these in
// RenderFrameData; the renderers and the audio engine decide how they look and sound.

#include "math.h"

#include <cstdint>
#include <string_view>

namespace turncoat {

// Short id of a TC asset name (FNV-1a over the lower-case name).
constexpr uint32_t TcName(std::string_view s) {
    uint32_t h = 2166136261u;
    for (char c : s) {
        const char l = (c >= 'A' && c <= 'Z') ? static_cast<char>(c + 32) : (c == '\\' ? '/' : c);
        h = (h ^ static_cast<uint8_t>(l)) * 16777619u;
    }
    return h;
}

// What a bullet, a boot or a falling body meets.
enum class TcSurface : uint8_t {
    Concrete = 0, Asphalt = 1, Brick = 2, Plaster = 3, Stone = 4, Tile = 5,
    Metal = 6, MetalThin = 7, MetalGrate = 8, Wood = 9, Glass = 10, Plastic = 11, Rubber = 12,
    Cloth = 13, Paper = 14, Dirt = 15, Grass = 16, Gravel = 17, Sand = 18, Water = 19,
    Foliage = 20, Flesh = 21,
    SteamPipe = 22, // thin metal that lets off steam when it is shot
    Stuffing = 23,  // cloth with something soft in it: mattresses, seats
    Count = 24
};

// One part of an object of the level went into another state, or loose furniture was knocked over. Enough to repeat it on
// another machine.
struct TcBreak {
    uint32_t placement = 0u;
    uint8_t part = 0u;
    uint8_t state = 0u;           // 0xFF: the whole object was set loose
    Vec3 from{};                  // where the force came from
    float impulse = 0.0f;
};

struct TcFxEvent {
    uint32_t fx = 0u;             // TcName("fx/destruction/generic/props/tile/fx_proptile_01_m")
    Vec3 pos{};
    Vec3 dir = {0.0f, 1.0f, 0.0f};
    float scale = 1.0f;
    // Blasts tear up what they go off on; Count = nothing near enough
    TcSurface ground = TcSurface::Count;
    Vec3 ground_pos{};
    Vec3 ground_dir = {0.0f, 1.0f, 0.0f};
    bool broke = false;           // comes of something that breaks: a computer that repeats the break has it already
};

struct TcNamedSound {
    uint32_t sound = 0u;          // TcName("sound/explosions/particle_tails_2/ceramic/ceramic_particle_tail_s")
    Vec3 pos{};
    float volume = 1.0f;
    uint32_t event = 0u;          // for a sound that does several things: which of them. 0 = it just starts
    bool broke = false;           // as in TcFxEvent
};

// A loose piece of something broken that touches the ground or a wall right now
struct TcLooseTouch {
    uint32_t id = 0u;             // of the piece, as in RenderFrameData::loose_meshes
    uint32_t sound = 0u;          // TcName, see DebrisClusterDef::sounds
    Vec3 pos{};
    float hit = 0.0f;             // m/s it came in with, 0 = it was lying there already
    float slide = 0.0f;           // m/s along the surface
};

enum class TcImpactKind : uint8_t { Bullet = 0, HeavyBullet = 1, Pellet = 2, Fragment = 3, Knife = 4, Ricochet = 5, Exit = 6 };

struct TcImpactEvent {
    Vec3 pos{};
    Vec3 normal = {0.0f, 1.0f, 0.0f};
    Vec3 travel = {0.0f, 0.0f, 1.0f}; // direction of flight
    TcSurface surface = TcSurface::Concrete;
    TcImpactKind kind = TcImpactKind::Bullet;
    bool by_player = false;
    uint32_t by = 0xFFFFFFFFu;    // whose shot or knife that was, in the simulation only
};

// Lines soldiers shout. The audio engine picks the recording for the side and the voice.
enum class TcVoice : uint8_t {
    Pain = 0, Death = 1, Reloading = 2, ThrowGrenade = 3, IncomingGrenade = 4, IncomingRocket = 5,
    SpotInfantry = 6, SpotSniper = 7, SpotMachineGun = 8, SpotRocketeer = 9, SpotVehicle = 10,
    NeedMedic = 11, NeedAmmo = 12, HereIsMedkit = 13, HereIsAmmo = 14, Reviving = 15, Revived = 16,
    EnemyDown = 17, ManDown = 18, UnderFire = 19, Suppressing = 20, Moving = 21,
    FollowMe = 22, AttackOrder = 23, DefendOrder = 24, Affirmative = 25, Negative = 26, Thanks = 27, Sorry = 28,
    TakingFlag = 29, HoldingFlag = 30, ArmingMcom = 31, DisarmingMcom = 32, Cheer = 33, Effort = 34,
    ExplosionClose = 35, AlertSniper = 36, OutOfAmmo = 37, LeaderDown = 38, Healing = 39, PlacingCharge = 40, Detonating = 41, ZapEnemy = 42,
    LetMeHeal = 43, FriendlyFire = 44, NeedBackup = 45, NeedPickup = 46, Count = 47
};

struct TcVoiceEvent {
    TcVoice line = TcVoice::Pain;
    uint8_t team = 1u;            // 1 = US, 2 = RU
    uint8_t voice = 0u;           // which of the side's voices this soldier has
    int32_t soldier = -1;
    Vec3 pos{};
    bool by_player = false;
    bool radio = false;           // heard over the squad radio instead of from pos
};

// Lines of the commander's voice.
enum class TcAnnounce : uint8_t {
    ConquestStart = 0, AttackStart = 1, DefendStart = 2, DeathmatchStart = 3,
    FlagCaptured = 4, FlagLost = 5, FlagNeutralized = 6, FlagContested = 7, WeHoldAll = 8, TheyHoldAll = 9,
    WeBleed = 10, TheyBleed = 11, Winning = 12, Losing = 13, OurTicketsLow = 14, TheirTicketsLow = 15,
    McomArmedByUs = 16, McomArmedByThem = 17, McomDisarmedByUs = 18, McomDisarmedByThem = 19,
    McomDestroyedByUs = 20, McomDestroyedByThem = 21, AdvanceToNextBase = 22, FallBackToNextBase = 23, MoveUp = 24,
    OutOfBounds = 25, Victory = 26, Defeat = 27, TimeRunningOut = 28, Overtime = 29,
    // The score of a deathmatch
    FirstKill = 30, Halfway = 31, FiveToGo = 32, FiveToGoThem = 33, ThreeToGo = 34, TwoToGo = 35, OneToGo = 36, LeadTaken = 37, LeadLost = 38,
    FallBack = 39, Count = 40
};

// One round leaving a barrel. Every shot is reported, near and far; the audio engine picks what is heard.
struct TcShotEvent {
    Vec3 pos{};                   // muzzle
    Vec3 dir = {0.0f, 0.0f, 1.0f};
    float speed = 600.0f;         // metres per second
    int32_t soldier = -1;
    uint8_t team = 1u;
    uint8_t weapon = 0u;          // PrimaryWeaponId, SidearmId for pistols, KitGadgetId for launchers
    uint8_t held = 0u;            // 0 the gun above, 1 pistol, 2 launcher, 3 a vehicle's: see kTcShotOfWheel
    uint8_t under = 0u;           // PrimaryWeaponId of the gun this launcher hangs under, 0 = it is carried on its own
    bool silenced = false;
    bool by_player = false;
};

// `held` of a shot from a vehicle by TC's rules: `under` is its number in TcWheelData::specs, `weapon` that of the gun in there
inline constexpr uint8_t kTcShotOfWheel = 3u;

// Something that leaves a trail while it flies. Reported every frame.
struct TcFlight {
    uint32_t id = 0u;             // stays the same as long as it flies
    Vec3 pos{};
    Vec3 dir = {0.0f, 0.0f, 1.0f};
    enum Kind : uint8_t { HandGrenade = 0, Shell = 1, Rocket = 2, Bolt = 3, Missile = 4, HeavyMissile = 5 } kind = HandGrenade;
    bool burns = true;            // its engine has been lit
    bool charged = false;         // a bolt with an explosive head
    bool has_engine() const { return kind == Rocket || kind == Missile || kind == HeavyMissile; }
};

struct TcAnnounceEvent {
    TcAnnounce line = TcAnnounce::ConquestStart;
    uint8_t team = 1u;            // whose commander speaks
    int8_t arg = -1;              // flag 0..2 (A, B, C) or M-COM 0..1 (A, B)
    uint32_t to = 0xFFFFFFFFu;    // only to this person, kTcNobody: to the whole side
};

} // namespace turncoat

#pragma once

// Destructible world of a TC map. Everything that breaks is an object made of parts: a pillar and its 20 wall tiles, a
// bench and its slats, a facade and its wall sections. Each part goes through health states; a state shows one piece of
// the object's mesh (or none) and may let debris, effects, sounds or a ruin appear when it is entered. What damages a
// part is decided by its material: TC keeps one factor per material and projectile.
// All of it is read from the player's own TC installation when the map loads (tc_destruction_loader.inl).

#include "tc_events.h"
#include "tc_moves.h"
#include "math.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace turncoat {

// An object's mesh has at most 63 pieces that can come and go. Bit 63 of a mask stands for geometry that belongs to no
// piece, so a mask of all ones hides the whole object.
inline constexpr uint32_t kNoMeshPiece = 63u;
inline constexpr uint64_t kAllPiecesHidden = ~0ull;

// Vertices of such a mesh carry the number of their piece in tangent.w (TC meshes do not use it otherwise): -(piece + 2).
inline float EncodePieceTag(uint32_t piece) { return -(static_cast<float>(piece) + 2.0f); }
inline uint32_t DecodePieceTag(float w) { return (w < -1.5f) ? static_cast<uint32_t>(-w - 1.5f) : kNoMeshPiece; }

// What hits an object. One column of TC's material grid each.
enum class DestructHit : uint8_t {
    Bullet = 0,      // rifles, carbines, machine guns, pistols
    HeavyBullet = 1, // marksman and sniper rifles, slugs, magnums
    Pellet = 2,      // buckshot
    Dart = 3,        // flechettes
    FragShell = 4,   // 12 gauge frag round, where it strikes
    RocketHit = 5,   // RPG-7, SMAW
    ShellHit = 6,    // 40 mm grenade
    FragBlast = 7,   // hand grenade, claymore, 40 mm air burst
    RocketBlast = 8, // rocket and 40 mm grenade
    InnerBlast = 9,  // their second, weaker blast that opens cover
    ChargeBlast = 10, // C4, mines
    MortarBlast = 11,
    RepairTool = 12,
    Knife = 13,
    BottleBlast = 14, // gas bottles and canisters
    Count = 15
};
inline constexpr size_t kDestructHitCount = static_cast<size_t>(DestructHit::Count);
inline constexpr size_t kFlyingHits = 5; // the first of them can fly on behind a thin layer

struct DestructMaterial {
    float factor[kDestructHitCount] = {}; // damage factor per projectile, 0 = cannot be hurt by it
    float threshold[kDestructHitCount] = {}; // what is less than this, the factor included, leaves no mark on it
    float penetration[kFlyingHits] = { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f }; // share of the damage left behind it
    TcSurface surface = TcSurface::Concrete;
    bool penetrable = false;              // bullets go through
    bool see_through = false;             // glass, wire

    bool breaks() const {
        for (float f : factor) if (f > 0.0f) return true;
        return false;
    }
    float Behind(DestructHit kind) const {
        const size_t k = static_cast<size_t>(kind);
        return k < kFlyingHits ? penetration[k] : 1.0f;
    }
    // What such a blow takes from the health of a part
    float Takes(DestructHit kind, float damage) const {
        const size_t k = static_cast<size_t>(kind);
        const float d = damage * factor[k];
        return d >= threshold[k] ? d : 0.0f;
    }
};

enum class DestructSpawnKind : uint8_t {
    Debris = 0, // cluster of loose pieces: index into DestructionData::clusters
    Effect = 1, // name of the effect
    Sound = 2,  // name of the sound
    Ruin = 3,   // a fixed remainder; it stands ready as a hidden placement (DestructionData::ruins)
    Blast = 4   // it blows up: index into DestructionData::blasts
};

struct DestructSpawn {
    DestructSpawnKind kind = DestructSpawnKind::Effect;
    uint32_t name = 0u;            // TcName() of an effect or sound
    int32_t ref = -1;              // Debris: cluster index; Blast: blast index
    Mat4 local = Mat4::identity(); // where, in the object's space
    float seconds = 0.0f;          // Effect: it ends after so long, 0 = by itself or with the state
    bool lasts = false;            // Effect: smoke and flames that go on; DestructionWorld::Build finds out
};

struct DestructState {
    float health = 0.0f;      // of the part, when it gets here: of a pane with 100, 99 and 0 the first scratch cracks it and the rest makes a hole
    int32_t piece = -1;       // piece of the mesh to be seen, -1 = nothing left
    uint16_t material = 0u;   // index into DestructionData::materials
    bool supports = true;     // still carries the parts linked to it
    float next = 0.0f;        // chance that it goes on to the state after it at once: a tube that flickers or goes out
    uint64_t hides = 0ull;    // pieces of other parts that are not seen meanwhile: the wreck of a van has its own wheels
    std::vector<DestructSpawn> spawns; // what appears when this state is entered
};

struct DestructPart {
    AABB bounds;              // of the intact piece, object space
    bool rooted = false;      // stands on its own; what is joined to nothing rooted any more falls apart
    bool fragile = false;     // gives way to a vehicle that drives into it: lamp posts, sandbags, thin pillars
    bool fixed = false;       // never breaks
    bool clears = false;      // whatever hangs on it is gone with it
    uint64_t links = 0u;      // parts it is joined to (bit per part index)
    std::vector<DestructState> states;
    std::vector<Vec4> breach; // building walls: the hole it leaves in the faces round it, spheres in object space (w = radius)

    bool breakable() const { return states.size() > 1u && !fixed; }
};

// What stops soldiers and grenades, from TC's physics files; object space.
struct SolidBox {
    Vec3 center{};
    Vec3 axis_x = {1.0f, 0.0f, 0.0f};
    Vec3 axis_y = {0.0f, 1.0f, 0.0f};
    Vec3 axis_z = {0.0f, 0.0f, 1.0f};
    Vec3 half = {0.1f, 0.1f, 0.1f};
    uint8_t piece = 0u;       // piece of the mesh it belongs to, kNoMeshPiece = the whole object
    bool soldiers_only = false; // bullets and grenades pass
};
struct SolidTri {
    Vec3 v[3];                // cross(v1 - v0, v2 - v0) points outwards
    uint8_t piece = 0u;
    bool soldiers_only = false;
};

// TC's invisible walls: they keep soldiers inside the map, some only in certain game modes.
struct InvisibleWall {
    int32_t type = -1;        // index into DestructionData::types
    Mat4 transform = Mat4::identity();
    uint8_t modes = 0xFFu;    // bit per game mode, see kModeBit...
};
constexpr uint8_t kModeBitConquest = 1u, kModeBitRush = 2u, kModeBitTeamDeathmatch = 4u, kModeBitSquadRush = 8u, kModeBitSquadDeathmatch = 16u;
constexpr uint8_t kModeBitRushLater = 32u; // Rush once its first stage is lost: the park's metro entrance has come down
constexpr uint8_t kModeBitDomination = 64u, kModeBitGunMaster = 128u;
constexpr uint8_t kModeBitFlags = kModeBitConquest | kModeBitDomination; // modes with flags to take
constexpr uint8_t kModeBitAll = 0xFFu;

// A tree. Its parts are the lengths of wood between the joints at which it can break, from the ground upwards; part and
// section have the same number. When one breaks, everything that stands on it comes down with it.
struct DestructTree {
    struct Section {
        int32_t below = -1;   // the section it stands on, always a smaller number; -1 = the ground
        Vec3 joint{};         // where it breaks off, object space
        int32_t mesh_id = -1; // its wood and leaves alone, in the space of the whole tree
    };
    std::vector<Section> sections;
    uint32_t falls = 0u;      // TcName() of the effects: the wood breaks ...
    uint32_t splash = 0u;     // ... the crown meets something ...
    uint32_t lands = 0u;      // ... and lies on the ground
    float lies_s = 0.0f;      // what fell is gone after this time; bushes simply vanish
};

// Two objects that break together: with this part of the one the whole of the other goes, like a metal door with the section
// of the wall it hangs in.
struct DestructTie {
    static constexpr uint8_t kAllParts = 0xFFu; // only when nothing of it stands any more
    uint32_t placement = 0u;  // index into LoadedLevel::static_placements
    uint8_t part = 0u;
    uint32_t takes = 0u;      // the other one, as a whole
    bool vanishes = false;    // ... which is simply gone, without breaking
};

// Torn plaster on the face between two sections of a wall: seen while its own section stands and the one beside it is gone.
struct DestructEdge {
    int32_t mesh_id = -1;
    uint8_t part = 0u, neighbour = 0u;
    Mat4 local = Mat4::identity(); // object space
};

struct DestructType {
    std::string name;
    uint64_t hidden = 0u;     // pieces of the mesh that belong to later states
    uint8_t piece_part[64];   // part that shows a piece, 0xFF = none
    uint8_t piece_state[64];
    bool wall = false;        // building wall made of sections
    bool breakable = false;   // any part can break
    bool linked = false;      // some part depends on another one
    float falls_below = 0.0f; // with less than this share of its rooted parts all of it comes down; 0 = whatever is still joined stays
    bool solid = false;       // TC has a physics body for it: nobody walks through
    float mask_pixel_m = 2.0f; // walls: metres per pixel of the volume in which TC keeps the distance to the holes
    std::vector<SolidBox> solid_boxes;
    std::vector<SolidTri> solid_tris;
    int32_t body = -1;        // loose furniture: its body (index into DestructionData::clusters) once something pushes it
    int32_t tree = -1;        // index into DestructionData::trees
    std::vector<DestructPart> parts;
    std::vector<DestructEdge> edges;
    // A parked car sinks towards a wheel that has lost its air, each wheel for itself (MovedBy). Only to be looked at.
    struct Sinks {
        uint8_t part = 0u;                // the wheel
        std::array<MoveCurve, 6> way;     // from the moment it bursts (s)
    };
    std::vector<Sinks> sinks;
    // Pieces of a part as long as it is whole
    uint64_t Whole(uint8_t part) const {
        uint64_t m = 0u;
        for (uint32_t i = 0u; i < 64u; ++i) if (piece_part[i] == part && piece_state[i] == 0u) m |= 1ull << i;
        return m;
    }

    DestructType() {
        for (uint8_t& p : piece_part) p = 0xFFu;
        for (uint8_t& s : piece_state) s = 0u;
    }
};

// Loose piece of a debris cluster. Its mesh is modelled in the space of the unbroken object, around `center`.
struct DebrisPieceDef {
    int32_t mesh_id = -1;
    Vec3 center{};
    Vec3 half = {0.1f, 0.1f, 0.1f};
    Vec3 velocity{};          // object space; direction it flies off, zero = away from the hit
};

struct DebrisClusterDef {
    std::string name;
    std::vector<DebrisPieceDef> pieces;
    TcSurface surface = TcSurface::Concrete;
    float mass = 5.0f;
    float friction = 0.5f;
    float restitution = 0.4f;
    float lifetime = 0.0f;    // seconds, 0 = until the space is needed
    Vec3 push = {1.0f, 1.0f, 1.0f};        // how strongly the pieces fly apart
    Vec3 push_random = {0.0f, 0.0f, 0.0f};
    Vec3 turn_random = {0.0f, 0.0f, 0.0f}; // radians
    bool collides = true;
    bool rubble = false;      // what a building's wall is made of: it kills whoever it falls on
    // What a piece does that strikes something this fast (m/s, negative = nothing): shards ring and are gone, the first
    // piece of a house front that lands goes off like a grenade and hides everything in dust
    float bursts_at = -1.0f;
    bool gone = false;        // nothing is left of the piece
    uint32_t burst_fx = 0u;   // TcName()
    int32_t burst = -1;       // index into DestructionData::blasts
    bool burst_once = true;   // only the first piece of the cluster
    std::array<uint32_t, static_cast<size_t>(TcSurface::Count)> sounds{}; // TcName of how it hits and scrapes each kind of ground, 0 = silent
};

struct DestructRuin {
    uint32_t parent = 0u;     // placement that breaks
    uint8_t part = 0u;
    uint8_t state = 0u;
    uint32_t placement = 0u;  // the hidden remainder that takes its place
};

// What happens when a thing with fuel or gas in it breaks
struct DestructBlast {
    float damage = 112.0f, inner = 3.0f, radius = 7.0f, impulse = 5000.0f;
    float delay = 0.0f;       // seconds after it broke
    DestructHit kind = DestructHit::FragBlast;
    bool through = false;     // nothing is cover from it
    uint32_t effect = 0u;     // TcName(), 0 = the thing brings its own
    bool operator==(const DestructBlast&) const = default;
};

// Whatever reaches into such a place is broken before a round begins.
struct BrokenPlace {
    Vec3 pos{};
    float radius = 1.0f;
    uint8_t modes = kModeBitAll;
};

struct DestructionData {
    std::vector<DestructMaterial> materials;
    std::vector<DestructType> types;
    std::vector<DebrisClusterDef> clusters;
    std::vector<DestructBlast> blasts;
    std::vector<DestructRuin> ruins;
    std::vector<DestructTree> trees;
    std::vector<InvisibleWall> invisible_walls;
    std::vector<BrokenPlace> broken;
    std::vector<DestructTie> ties;
    bool hangs = false; // what hangs on a wall goes with it, see DestructionWorld::find_what_hangs

    bool empty() const { return types.empty(); }
};

// Pieces of a placement that cannot be seen or touched (only placements that differ from their original state).
struct PieceMaskState {
    uint32_t placement_idx = 0u;
    uint64_t hidden = 0u;
    // A part whose state does not show in its pieces: a van that smokes still has them all. State 0 = there is none.
    uint8_t part = 0u, state = 0u;
};

// Which pieces of every placement are gone, as a renderer or the collision code keeps it.
struct PieceMaskTable {
    std::vector<uint64_t> base;    // when the map starts
    std::vector<uint64_t> now;
    std::vector<uint32_t> changed; // placements in the last list
    uint32_t version = 0u;

    void Reset(std::vector<uint64_t> initial) {
        base = std::move(initial);
        now = base;
        changed.clear();
        version = 0u;
    }

    // Takes over a new list. `fn(placement)` is called for every placement whose mask is different afterwards.
    template <typename Fn>
    void Apply(const std::vector<PieceMaskState>& list, uint32_t new_version, Fn&& fn) {
        if (new_version == version) return;
        version = new_version;
        std::vector<uint32_t> touched = std::move(changed);
        changed.clear();
        std::vector<uint64_t> before;
        for (const PieceMaskState& s : list) if (s.placement_idx < now.size()) changed.push_back(s.placement_idx);
        touched.insert(touched.end(), changed.begin(), changed.end());
        std::sort(touched.begin(), touched.end());
        touched.erase(std::unique(touched.begin(), touched.end()), touched.end());
        for (uint32_t p : touched) { before.push_back(now[p]); now[p] = base[p]; }
        for (const PieceMaskState& s : list) if (s.placement_idx < now.size()) now[s.placement_idx] = s.hidden;
        for (size_t i = 0u; i < touched.size(); ++i) if (now[touched[i]] != before[i]) fn(touched[i]);
    }
};

// A loose piece to draw this frame.
struct MeshInstance {
    int32_t mesh_id = -1;     // index into LoadedLevel::meshes
    uint32_t id = 0u;         // stays the same while the piece exists
    Mat4 world = Mat4::identity();
};

} // namespace turncoat

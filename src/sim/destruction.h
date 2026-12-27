#pragma once

// The breakable world of a TC map while it is being played: how much every part of every object still withstands, which
// pieces are gone, and what appears when something gives way. The simulation reports hits, blasts and people running into
// things; it gets back effects, sounds, loose debris and the new shape of the world. Main thread only.

#include "../core/tc_events.h"
#include "../core/types.h"
#include "shot_world.h"
#include "static_collider.h"

#include <cstdint>
#include <functional>
#include <vector>

namespace turncoat::sim {

class DestructionWorld {
public:
    static constexpr uint8_t kPushedOver = 0xFFu;

    using Break = TcBreak;   // state kPushedOver: the whole object was set loose

    // Debris set free
    struct Loose {
        int32_t cluster = -1;
        Mat4 world = Mat4::identity(); // space of the unbroken object
        Vec3 from{};
        float impulse = 0.0f;
        uint32_t by = UINT32_MAX;      // who broke it, as the simulation counts its soldiers, and their side
        uint8_t team = 0u;
    };

    // Something with fuel or gas in it blows up
    struct Burst {
        int32_t blast = -1;            // how: index into Blasts()
        Vec3 pos{};
        Vec3 up = { 0.0f, 1.0f, 0.0f };
        float wait = 0.0f;             // s
        uint32_t by = UINT32_MAX;      // as for Loose
        uint8_t team = 0u;
    };

    // Part of a tree comes down
    struct Fall {
        uint32_t placement = 0u;
        int32_t tree = -1;             // how: index into Trees()
        uint32_t section = 0u;         // where it broke off
        uint64_t sections = 0u;        // everything that comes down with it, a bit each
        Mat4 world = Mat4::identity(); // where the tree stands
        Vec3 from{};
        float impulse = 0.0f;
    };

    void Build(const LoadedLevel& level, ShotWorld& shots, StaticCollider& collider);
    void Reset(); // everything whole again
    // Objects of other game modes (kModeBit...) disappear, those of this one appear whole; the rest stays as it is
    void SetGameMode(uint8_t mode_bit);
    bool Empty() const { return health_.empty(); }

    // A projectile or a blow against one piece of an object
    void Hit(uint32_t placement, uint32_t piece, const Vec3& pos, const Vec3& dir, float damage, DestructHit kind, float impulse);
    // Blast of TC: full damage up to `inner`, falling to nothing at `radius`. The grid says how much of it a material
    // needs before it takes any at all, and so how far a charge reaches into a wall
    void Blast(const Vec3& pos, float inner, float radius, float damage, DestructHit kind, float impulse);
    // Somebody pushes through at this spot: glass shatters, chairs fall over. `goes_on`: whether one can stand at a spot,
    // at about the height it is given
    void Touch(const Vec3& feet, float radius, float height, const Vec3& velocity, const std::function<bool(const Vec3&)>& goes_on);
    // The same thing happened on the server
    void Repeat(const Break& b);
    // The server's list says something else about an object than this computer thinks: from now on this one, too, without
    // anything flying about
    bool Agrees(const PieceMaskState& told) const;
    void Follow(const PieceMaskState& told);

    // What happened since the last ClearEvents()
    std::vector<Break> breaks;
    std::vector<Loose> loose;
    std::vector<Burst> bursts;     // for whoever sets them off: not one of the events that ClearEvents() forgets
    std::vector<Fall> falls;
    std::vector<TcFxEvent> effects;
    std::vector<TcNamedSound> sounds;
    std::vector<uint32_t> changed; // placements that look different now
    // What has come loose or caught fire since then is this one's doing. A charge on the face of a wall drives the
    // bricks away from that face: how thick the wall is at that place its section does not tell
    struct Mark { size_t loose = 0u, bursts = 0u; };
    Mark Now() const { return { loose.size(), bursts.size() }; }
    void Blame(Mark then, uint32_t by, uint8_t team, const Vec3& face) {
        for (; then.bursts < bursts.size(); ++then.bursts) {
            bursts[then.bursts].by = by;
            bursts[then.bursts].team = team;
        }
        for (; then.loose < loose.size(); ++then.loose) {
            Loose& l = loose[then.loose];
            l.by = by;
            l.team = team;
            if (l.cluster >= 0 && data_.clusters[static_cast<size_t>(l.cluster)].rubble) l.from += face * 0.6f;
        }
    }
    void ClearEvents() { breaks.clear(); loose.clear(); falls.clear(); effects.clear(); sounds.clear(); changed.clear(); }

    // Smoke and flames of damaged things: each belongs to the state its part is in and ends with it
    void ListFires(std::vector<BurningFx>& out, float now) const;

    // Placements that differ from their original state; the version goes up with every change and is never 0
    const std::vector<PieceMaskState>& Masks() const { return masks_; }
    uint32_t Version() const { return version_; }
    const std::vector<Break>& History() const { return history_; } // since the round began, for players who join

    const std::vector<DebrisClusterDef>& Clusters() const { return data_.clusters; }
    const std::vector<DestructBlast>& Blasts() const { return data_.blasts; }
    void SetQuiet(bool quiet) { quiet_ = quiet; } // breaking without debris, effects and sounds, to catch up with a match

    bool IsWhole(uint32_t placement) const { return placement >= mask_slot_.size() || mask_slot_[placement] < 0; }
    AABB PartBounds(uint32_t placement, uint8_t part) const; // world, of the unbroken part
    uint32_t BreakablePartCount() const { return breakable_parts_; }
    // Share of an object's breakable parts that is still standing, 0..1
    float StandingShare(uint32_t placement) const;
    // Brings down what is left of it
    void BreakRest(uint32_t placement, const Vec3& from);
    // A missing section of a wall: its middle, at the foot of the wall, and the direction that leads through
    struct Gap { Vec3 at{}, through{}; };
    std::vector<Gap> Gaps(uint32_t placement) const;
    // Pictures, screens and shelves, each with the section of the wall it hangs on
    const std::vector<DestructTie>& WhatHangs() const { return hangs_; }
    bool IsThinWall(uint32_t placement, float most_health) const; // no section of it takes more than this
    bool HasThinWalls(float most_health) const;
    // The object of this kind at this place, -1 if there is none
    int32_t Standing(const std::string& blueprint, const Vec3& at) const;
    // An object that comes and goes by the rules of the game; `without`: pieces of it that stay unseen
    void Show(uint32_t placement, bool visible, uint64_t without = 0ull);
    // An object that LoadedLevel::sequences moves stands somewhere else
    void MovePlacement(uint32_t placement, const Mat4& world);

private:
    struct Object {
        Mat4 world = Mat4::identity();
        int32_t type = -1;            // index into data_.types
        AABB box;                     // of its mesh, object space
    };
    std::vector<Object> objects_;     // by placement
    DestructionData data_;
    ShotWorld* shots_ = nullptr;
    StaticCollider* collider_ = nullptr;

    std::vector<uint32_t> first_;     // by placement: its first part in the arrays below
    std::vector<float> health_;
    std::vector<uint8_t> state_;
    std::vector<uint64_t> base_mask_; // by placement
    struct ModeOnly { uint32_t placement; uint8_t modes; };
    std::vector<ModeOnly> mode_only_; // objects that do not stand in every game mode
    uint8_t mode_ = kModeBitConquest;
    std::vector<int32_t> mask_slot_;  // by placement: entry in masks_, -1 = as in the beginning
    std::vector<PieceMaskState> masks_;
    std::vector<uint32_t> ruin_first_; // by placement, into ruins_
    std::vector<DestructRuin> ruins_;
    std::vector<Break> history_;
    uint32_t version_ = 1u;
    uint32_t breakable_parts_ = 0u;
    bool quiet_ = false;               // no events while catching up
    bool opening_ = false;             // breaking what a round begins without
    struct Fire { uint32_t placement; uint8_t part, state, spawn; mutable float since = -1.0f; };
    std::vector<Fire> fires_;

    // Parts that give way when touched, in a coarse grid
    struct Fragile { uint32_t placement; uint8_t part; AABB box; bool slides = false; }; // slides: a door that opens by itself
    std::vector<Fragile> fragile_;
    std::vector<DestructTie> hangs_;
    std::vector<uint32_t> cell_first_;
    std::vector<uint32_t> cell_items_;
    float grid_x_ = 0.0f, grid_z_ = 0.0f;
    int grid_w_ = 0, grid_d_ = 0;
    static constexpr float kCell = 4.0f;

    const DestructType* type_of(uint32_t placement) const;
    uint64_t mask_of(uint32_t placement) const { return mask_slot_[placement] >= 0 ? masks_[static_cast<size_t>(mask_slot_[placement])].hidden : base_mask_[placement]; }
    void set_mask(uint32_t placement, uint64_t mask);
    void change_fires(uint32_t placement, uint32_t part, uint32_t state, bool long_ago = false);
    void tell_state(uint32_t placement, uint32_t part, uint32_t state);
    void make_whole(uint32_t placement);
    void break_places();
    static float off_part(const DestructType& t, uint32_t part, const Vec3& at);
    void damage_part(uint32_t placement, uint32_t part, float damage, const Vec3& from, float impulse);
    void enter_state(uint32_t placement, uint32_t part, uint32_t state, const Vec3& from, float impulse);
    void fell(uint32_t placement, uint32_t section, const Vec3& from, float impulse);
    void drop_unsupported(uint32_t placement, uint32_t gave_way, const Vec3& from);
    void push_over(uint32_t placement, const Vec3& from, float impulse);
    void take_neighbours(uint32_t placement, uint32_t part);
    void find_what_hangs();
    void let_go(uint32_t placement, const Vec3& from);
    void note(const Break& b);
};

} // namespace turncoat::sim

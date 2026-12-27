#pragma once

// Loose pieces of broken things: tiles, planks, shards of glass, chairs that were knocked over. They fall, bounce, tumble
// and come to rest. They are only looked at, except the rubble of a building's wall: it kills whoever stands below. A joined
// player's machine works them out for itself. The guns of the fallen (TcKit) move the same way, but each is looked after by its kit.

#include "../core/tc_destruction.h"
#include "../core/tc_events.h"
#include "shot_world.h"
#include "static_collider.h"
#include "thread_pool.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

namespace turncoat::sim {

class DebrisSystem {
public:
    static constexpr size_t kMost = 1800u;
    std::vector<Vec3> eyes;          // of the people who look: what is far from them makes room first

    struct Plane {
        Vec3 at{};
        Vec3 n = {0.0f, 1.0f, 0.0f};
        bool valid = false;
        TcSurface made_of = TcSurface::Concrete;
        uint32_t placement = UINT32_MAX, piece = 0u; // the object that is, and the piece of it: it may break
        bool uneven = false;         // below a gun there are steps, a kerb or an edge ...
        float y[7] = {};             // ... then: how high it is at seven places from its butt to the muzzle
        Vec3 along{};                // which way the gun lay when that was measured
    };
    struct Piece {
        int32_t mesh_id = -1;
        uint32_t id = 0u;
        Vec3 center{};               // in the mesh
        Vec3 half{};                 // scaled
        float scale = 1.0f;
        Vec3 pos{}, vel{}, spin{};
        Quat rot{};
        Plane floor;
        Vec3 floor_seen{};           // where the floor was last looked for
        float friction = 0.5f, bounce = 0.3f;
        float mass = 5.0f;
        float age = 0.0f, life = 0.0f; // 0 = until the space is needed
        float awake = 0.0f;          // s since something last set it going
        float still = 0.0f;
        Vec3 still_at{}, still_along{};  // guns: where it lay when that began
        bool asleep = false;
        float away = 0.0f;           // m^2 to the nearest eye, when room was last needed
        bool collides = true;
        uint16_t cluster = 0u;
        uint32_t by = UINT32_MAX;    // who broke what it belonged to, and their side
        std::array<uint32_t, 4> struck{ UINT32_MAX, UINT32_MAX, UINT32_MAX, UINT32_MAX }; // whom it fell on, the last ones
        bool Struck(uint32_t who) const { return std::find(struck.begin(), struck.end(), who) != struck.end(); }
        void Strike(uint32_t who) { std::rotate(struck.begin(), struck.begin() + 3, struck.end()); struck[0] = who; }
        uint8_t team = 0u;
        float weight = 0.0f;         // kg, its share of the cluster
        float hit = 0.0f, slide = 0.0f; // m/s into and along what it touched in this step
        TcSurface on = TcSurface::Count; // ... and what that is, Count = it is in the air
        Vec3 on_n = {0.0f, 1.0f, 0.0f};
        uint32_t group = 0u;         // the first piece of those that came loose together
        bool burst = false;          // has done what its kind does when it strikes something ...
        bool group_burst = false;    // ... and one of its group has gone off
        bool gun = false;            // long along z and narrow along x: falls over on its side and bridges the steps of stairs
    };
    static void Move(Piece& p, float dt, const ShotWorld& shots, const StaticCollider& ground);
    // An explosion nearby; `turn`: three numbers of -1..1
    static void Blow(Piece& p, const Vec3& pos, float radius, float impulse, const Vec3& turn);
    // Whatever it lay on may have been shot away
    static void WakeIfNothingBelow(Piece& p, const ShotWorld& shots, const StaticCollider& ground);
    static Mat4 World(const Piece& p, float scale);
    // What it lies on takes it along
    static void Carry(Piece& p, const Vec3& by) {
        for (Vec3* v : { &p.pos, &p.floor.at, &p.floor_seen, &p.still_at }) *v += by;
        for (float& y : p.floor.y) y += by.y;
    }
    template <typename Fn>
    void Carry(Fn&& by) { // by(where): how far
        for (Piece& p : pieces_) if (const Vec3 d = by(p.pos); d.x != 0.0f || d.y != 0.0f || d.z != 0.0f) Carry(p, d);
    }

    void SetClusters(std::vector<DebrisClusterDef> clusters) { clusters_ = std::move(clusters); Clear(); rng_ = kDice; }
    void Clear() { pieces_.clear(); burst_effects_.clear(); burst_blasts_.clear(); }
    size_t Count() const { return pieces_.size(); }

    // The pieces of a cluster come loose. `world` is where the unbroken object stands, `from` where the force came from.
    // street: for the rubble of a wall, the way out of the building
    void Add(int32_t cluster, const Mat4& world, const Vec3& from, float impulse, uint32_t by = UINT32_MAX, uint8_t team = 0u, const Vec3& street = {});
    bool IsRubble(int32_t cluster) const { return cluster >= 0 && static_cast<size_t>(cluster) < clusters_.size() && clusters_[static_cast<size_t>(cluster)].rubble; }
    // fn(piece) for the rubble of walls that comes down at least this fast, always in the same order
    template <typename Fn>
    void EachFallingRubble(float mps, Fn&& fn) {
        for (Piece& p : pieces_) if (!p.asleep && p.vel.y < -mps && clusters_[p.cluster].rubble) fn(p);
    }
    // An explosion sends whatever lies around flying
    void Push(const Vec3& pos, float radius, float impulse);
    void Step(float dt, const ShotWorld& shots, const StaticCollider& ground, ThreadPool* pool);
    // What the pieces that struck something in the last step do there. burst(which of DestructionData::blasts, piece)
    template <typename Fn>
    void TakeBursts(std::vector<TcFxEvent>& effects, Fn&& burst) {
        effects.insert(effects.end(), burst_effects_.begin(), burst_effects_.end());
        for (const Piece& p : burst_blasts_) burst(clusters_[p.cluster].burst, p);
        burst_effects_.clear();
        burst_blasts_.clear();
    }
    void Append(std::vector<MeshInstance>& out) const;
    // The pieces that hit or scrape something since the last step, no farther from the ears than that
    void Touches(const Vec3& ears, float reach, std::vector<TcLooseTouch>& out) const;

private:
    std::vector<DebrisClusterDef> clusters_;
    std::vector<Piece> pieces_;
    std::vector<TcFxEvent> burst_effects_; // since the last TakeBursts()
    std::vector<Piece> burst_blasts_;
    uint32_t next_id_ = 1u;
    static constexpr uint32_t kDice = 0x9E3779B9u;
    uint32_t rng_ = kDice;

    float roll() { rng_ ^= rng_ << 13; rng_ ^= rng_ >> 17; rng_ ^= rng_ << 5; return static_cast<float>(rng_ >> 8) * (2.0f / 16777216.0f) - 1.0f; }
    void burst_pieces();
    static void step_piece(Piece& p, float dt, const ShotWorld& shots, const StaticCollider& ground);
    static bool against(Piece& p, const Plane& plane);
    static bool on_steps(Piece& p);
    static void push_out(Piece& p, const Vec3& r, const Vec3& n, float deepest);
    static void strike(Piece& p, const Vec3* r, int count, const Vec3& n, float deepest);
    static Plane floor_under(const Piece& p, float drop, const ShotWorld& shots, const StaticCollider& ground);
};

} // namespace turncoat::sim

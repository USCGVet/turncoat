#pragma once
// What is left of destroyed vehicles: the pieces they break into. They are thrown apart, tumble, come to rest, burn for a
// while and disappear. Soldiers walk into them and stand on them. Everything is worked out from the seed they start with,
// so a joined player's machine gets by without being told where every piece flies.

#include "../core/types.h"
#include "../core/vehicle_damage.h"
#include "static_collider.h"

#include <cstdint>
#include <vector>

namespace turncoat::sim {

struct SolidBox { // a turned box; x, y and z are its axes
    Vec3 at{}, x{ 1.0f, 0.0f, 0.0f }, y{ 0.0f, 1.0f, 0.0f }, z{ 0.0f, 0.0f, 1.0f }, half{};
};

class VehicleWrecks {
public:
    static constexpr size_t kMostPieces = 48u;  // large ones; the oldest make room
    static constexpr size_t kMostDebris = 260u;

    struct Piece {
        const VehicleWreckPiece* def = nullptr; // of the list that this object keeps
        int32_t shape = -1;                     // what soldiers walk into, index into shapes_
        uint32_t id = 0u;                       // the renderers know it by that
        int32_t vehicle = -1;                   // id of the vehicle it belonged to
        Vec3 pos{}, vel{}, spin{};              // of the centre of mass
        Quat rot{};
        Vec3 centre{};                          // of mass, in the mesh
        Vec3 heavy{};                           // moments of inertia about the mesh's axes
        float scale = 1.0f, radius = 1.0f;
        float age = 0.0f, still = 0.0f;
        float wet = 0.0f;                       // how much of it is under water, 0..1
        float hit = 0.0f;                       // how hard it struck something in the last step, m/s
        Vec3 hit_at{};
        uint16_t dice = 1u;                     // one bit: which of its fires burn (VehicleFire::when)
        bool touching = false, asleep = false;
        Mat4 world() const;                     // of the mesh
    };
    struct Start {
        int32_t damage = -1;                    // index into the list of vehicles
        int32_t vehicle = -1;
        Mat4 body = Mat4::identity();           // where the body mesh was
        Vec3 vel{}, spin{};
        uint64_t seed = 1u;
        uint64_t lost = 0ull;                   // bits of VehicleDamageDef::parts that were gone already
        bool calm = false;                      // it happened long ago: nothing flies
    };
    struct Mover {                              // a vehicle that drives into them
        SolidBox box;
        Vec3 vel{};
        float mass = 2500.0f;
        Vec3 slowed{};                          // what it loses of its speed
    };

    // `meshes`: of the level, for the shapes. Everything that lay around is gone afterwards.
    void SetVehicles(const std::vector<VehicleDamageDef>& vehicles, const std::vector<LoadedMesh>& meshes);
    // TC's fires of everything that lies around, each upright however its piece has come to rest
    void ListFires(std::vector<BurningFx>& out) const;
    const VehicleDamageDef* Find(int32_t damage) const {
        return damage >= 0 && static_cast<size_t>(damage) < defs_.size() ? &defs_[static_cast<size_t>(damage)] : nullptr;
    }
    void Clear() { pieces_.clear(); }
    void Clear(const Vec3& at, float radius);   // a new vehicle needs the room
    void Forget(int32_t vehicle) { for (Piece& p : pieces_) if (p.vehicle == vehicle) p.vehicle = -1; }

    // The vehicle blows up. False if nothing is known about its wreck.
    bool BreakUp(const Start& s);
    // Only one piece comes off, a wing tip that was shot away
    void Drop(const Start& s, int32_t piece);
    // An explosion sends what lies around flying, but not what has just come off `except`
    void Push(const Vec3& pos, float radius, float impulse, int32_t except = -1);
    void Step(float dt, const TerrainData& terrain, const StaticCollider* solid, std::vector<Mover>& movers);

    const std::vector<Piece>& pieces() const { return pieces_; }
    // The heaviest piece of a vehicle as long as it lies around
    const Piece* Main(int32_t vehicle) const;
    void Append(std::vector<MeshInstance>& out) const;

    // Like StaticCollider::ResolveCircleXZ: pushes a soldier (feet at pos) out sideways
    bool ResolveCircle(Vec3& pos, float radius, float height) const;
    // The highest place of a wreck at (x, z) that is not above ref_y + step_up, -1e30 if there is none
    float SupportBelow(float x, float z, float ref_y, float step_up) const;
    bool Raycast(const Vec3& a, const Vec3& b, float& out_t, Vec3& out_normal) const;

private:
    struct Shape { // which cells of a grid around the mesh are filled
        Vec3 low{};
        int32_t nx = 0, ny = 0, nz = 0;
        std::vector<uint64_t> bits;
        bool at(int32_t x, int32_t y, int32_t z) const {
            if (x < 0 || y < 0 || z < 0 || x >= nx || y >= ny || z >= nz) return false;
            const size_t i = static_cast<size_t>((z * ny + y) * nx + x);
            return (bits[i >> 6u] >> (i & 63u)) & 1ull;
        }
        void set(int32_t x, int32_t y, int32_t z) {
            const size_t i = static_cast<size_t>((z * ny + y) * nx + x);
            bits[i >> 6u] |= 1ull << (i & 63u);
        }
    };
    static constexpr float kCell = 0.25f;

    std::vector<VehicleDamageDef> defs_;
    std::vector<std::vector<int32_t>> shape_of_; // vehicle -> piece -> shape
    std::vector<Shape> shapes_;
    std::vector<Piece> pieces_;
    uint32_t next_id_ = 1u;

    static Shape fill(const LoadedMesh& mesh);
    void add(const Start& s, const VehicleDamageDef& def, size_t piece, uint64_t& rng);
    void make_room();
    static void move(Piece& p, float dt, const TerrainData& terrain, const StaticCollider* solid);
    static void meet(Piece& p, Mover& m);
};

} // namespace turncoat::sim

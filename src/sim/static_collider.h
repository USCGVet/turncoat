#pragma once

#include "../core/math.h"
#include "../core/types.h"

#include <cstdint>
#include <functional>
#include <vector>

namespace turncoat::sim {

struct StaticOBB {
    Vec3 center;
    Vec3 axis_x = {1.0f, 0.0f, 0.0f};
    Vec3 axis_y = {0.0f, 1.0f, 0.0f};
    Vec3 axis_z = {0.0f, 0.0f, 1.0f};
    Vec3 half_extents = {1.0f, 1.0f, 1.0f};
    Vec3 aabb_min;
    Vec3 aabb_max;
    uint32_t placement_idx = 0;
    uint32_t piece = kNoMeshPiece; // piece of a breakable object it belongs to
    bool soldiers_only = false;    // bullets, grenades and looks pass
};

struct WalkableTri {
    Vec3 v0;
    Vec3 v1;
    Vec3 v2;
    float min_x = 0.0f;
    float max_x = 0.0f;
    float min_z = 0.0f;
    float max_z = 0.0f;
    float min_y = 0.0f;
    float max_y = 0.0f;
    uint32_t placement_idx : 24 = 0;
    uint32_t piece : 6 = kNoMeshPiece;
    uint32_t soldiers_only : 1 = 0u;
};

// Sprint 28: Exact triangle-level carrier interior bulkhead, stairwell railing & hull wall geometry.
struct CarrierWallTri {
    Vec3 v0;
    Vec3 v1;
    Vec3 v2;
    Vec3 normal; // unit 3D face normal
    float min_x = 0.0f;
    float max_x = 0.0f;
    float min_z = 0.0f;
    float max_z = 0.0f;
    float min_y = 0.0f;
    float max_y = 0.0f;
    uint32_t placement_idx : 24 = 0;
    uint32_t piece : 6 = kNoMeshPiece;
    uint32_t soldiers_only : 1 = 0u;
};

// Wave B.2: Exact downward-facing tunnel/station ceiling triangles for underground containment.
struct CeilingTri {
    Vec3 v0;
    Vec3 v1;
    Vec3 v2;
    float min_x = 0.0f;
    float max_x = 0.0f;
    float min_y = 0.0f;
    float max_y = 0.0f;
    float min_z = 0.0f;
    float max_z = 0.0f;
    Vec3 normal = {0.0f, -1.0f, 0.0f};
    uint32_t placement_idx : 24 = 0u;
    uint32_t piece : 6 = kNoMeshPiece;
    uint32_t soldiers_only : 1 = 0u;
};

struct CoverNode {
    Vec3 pos{};
    Vec3 wall_normal{};       // unit horizontal vector pointing INTO the solid cover wall
    uint32_t placement_idx = 0;
    uint8_t piece = kNoMeshPiece;
    uint8_t low_cover = 0;    // 1 = waist-high cover (~0.8..1.6m), 0 = full wall/corner cover
};

// Sprint 29: Registered blast crater void so ground-level building aprons/thresholds
// over a deformed terrain crater never leave players floating above the crater bowl!
struct CraterVoid {
    float cx = 0.0f;
    float cz = 0.0f;
    float radius_sq = 0.0f;
    float floor_y = 0.0f;
};

enum class VictimStance : uint8_t { Standing = 0, Crouched = 1, Prone = 2 };

struct SupportLayerHit {
    float y = 0.0f;
    bool is_terrain = false;
    uint32_t placement_idx = UINT32_MAX;
};

// Everything solid that touches a box, for things that collide with more than a cylinder (ragdolls)
struct NearbySolids {
    struct Tri {
        Vec3 v0, v1, v2;
        Vec3 normal;           // unit
        bool one_sided = true; // floors and ceilings only hold what is in front of them; walls hold both sides
    };
    std::vector<Tri> tris;
    std::vector<StaticOBB> boxes;
    std::vector<uint32_t> seen; // scratch
    void clear() { tris.clear(); boxes.clear(); }
};

// Lock-free read-only 2D Spatial Grid of Oriented Bounding Boxes (OBBs) and
// walkable 3D static surface triangles built from LoadedLevel::static_placements
// + LoadedLevel::meshes. Safe to query concurrently from all 32 worker threads
// after Build() completes.
class StaticCollider {
public:
    void Clear();
    void Build(const LoadedLevel& level);
    void SetTerrain(const TerrainData* terrain);
    bool OnTcMap() const { return tc_map_; }
    const TcPlace& Place() const { return place_; }

    // Sprint 16 + Sprint 63: O(1) lock-free dynamic placement disabling/enabling for collapsed buildings & ruin swaps!
    void DisablePlacement(uint32_t placement_idx);
    void EnablePlacement(uint32_t placement_idx);
    bool IsPlacementDisabled(uint32_t placement_idx) const;
    // Pieces of a breakable object that are gone (one bit per piece, all ones = the whole object)
    void SetHidden(uint32_t placement_idx, uint64_t pieces);
    const std::vector<uint64_t>& HiddenPieces() const { return hidden_; }
    // Objects and invisible walls that belong to other game modes (kModeBit...) go, those of this one come back whole
    void SetGameMode(uint8_t mode_bit);
    uint8_t GameModeBit() const { return mode_; }
    // Puts an object that LoadedLevel::sequences moves where LevelMove::At says; between ticks only
    void MovePlacement(uint32_t placement_idx, const Mat4& by);
    // The fire of this game mode that somebody `height` tall stands in, if any
    const LevelHurt* HurtAt(const Vec3& feet, float height = 1.2f) const;
    // Does the straight way from a to b lead into a fire? The way out of one is fine.
    bool WalksIntoHurt(const Vec3& a, const Vec3& b) const;

    // Sprint 29: Register a carved terrain blast crater so ground-level building apron/porch
    // WalkableTris sitting over the crater are skipped and players walk cleanly to the crater floor!
    void RegisterCrater(float cx, float cz, float radius, float pre_ground_y);
    uint32_t CraterVoidCount() const { return static_cast<uint32_t>(crater_voids_.size()); }
    bool IsPointInCraterVoid(float wx, float wz, float y) const;

    // Main-thread-only dynamic Rush M-COM OBBs (mutated strictly between parallel worker ticks)
    void SetDynamicMcomBoxes(const std::vector<StaticOBB>& boxes);
    void ClearDynamicMcomBoxes();
    uint32_t DynamicMcomBoxCount() const { return static_cast<uint32_t>(dynamic_mcom_obbs_.size()); }
    const std::vector<StaticOBB>& DynamicMcomBoxes() const { return dynamic_mcom_obbs_; }

    uint32_t ObbCount() const { return static_cast<uint32_t>(obbs_.size()); }
    bool Empty() const { return obbs_.empty() && carrier_wall_tris_.empty() && ceiling_tris_.empty() && dynamic_mcom_obbs_.empty(); }

    uint32_t WalkableTriCount() const { return static_cast<uint32_t>(walkable_tris_.size()); }
    bool WalkableEmpty() const { return walkable_tris_.empty() || walk_cell_offsets_.empty(); }

    uint32_t CarrierWallTriCount() const { return static_cast<uint32_t>(carrier_wall_tris_.size()); }
    bool CarrierWallEmpty() const { return carrier_wall_tris_.empty() || carrier_wall_cell_offsets_.empty(); }

    uint32_t CeilingTriCount() const { return static_cast<uint32_t>(ceiling_tris_.size()); }
    bool CeilingEmpty() const { return ceiling_tris_.empty() || ceiling_cell_offsets_.empty(); }
    const std::vector<CeilingTri>& CeilingTris() const { return ceiling_tris_; }

    // Returns true and sets out_ceiling_y to the lowest downward-facing ceiling surface >= ref_y
    // within [ref_y, ref_y + max_probe_h] at (wx, wz).
    bool SampleCeilingAbove(float wx, float wz, float ref_y, float max_probe_h, float& out_ceiling_y) const;
    bool HasOverheadCeiling(float wx, float wz, float ref_y, float max_probe_h = 14.0f, float* out_ceiling_y = nullptr) const;
    bool IsUndergroundPoint(const TerrainData& terrain, float wx, float wz, float ref_y) const;

    // Lock-free O(1) cell-indexed 3D walkable surface query.
    // Returns true and sets out_y to the highest walkable triangle height <= ref_y + step_up
    // containing (wx, wz). Returns false in O(1) on empty terrain cells.
    bool SampleWalkableSurface(float wx, float wz, float ref_y, float step_up, float& out_y) const;

    // Sprint 28: 5-point boot footprint walkable surface query (center + 4 probes at foot_radius)
    // so boots never fall through narrow seams between stair treads or carrier floor panels!
    bool SampleWalkableFootprint(float wx, float wz, float ref_y, float step_up, float foot_radius, float& out_y) const;

    // Returns the highest walkable surface at (wx, wz) regardless of ref_y.
    bool SampleHighestDeck(float wx, float wz, float& out_y) const;

    // Returns max(exact_terrain_height, walkable_y) when a walkable surface exists
    // at or below ref_y + step_up, otherwise exact_terrain_height.
    // Optionally writes the sampled terrain height to *out_terr_y if non-null.
    float SampleSupportHeight(const TerrainData& terrain, float wx, float wz, float ref_y, float step_up = 1.6f, float* out_terr_y = nullptr) const;

    // Sprint 28: 5-point boot footprint variant for on-foot player walking/climbing stairs & decks.
    float SampleSupportHeightFootprint(
        const TerrainData& terrain,
        float wx, float wz,
        float ref_y,
        float step_up = 1.15f,
        float foot_radius = 0.24f) const;

    // Finds the most prominent elevated walkable deck (e.g. USS Essex aircraft carrier
    // flight deck or elevated Wake Island bridge) with a clear spawn point & runway yaw.
    bool FindProminentElevatedDeck(const TerrainData& terrain, Vec3& out_pos, float& out_yaw) const;

    // Smoothly pushes a vertical cylinder (feet at pos.y, height entity_height, radius)
    // horizontally out of any overlapping static OBBs and exact carrier bulkhead triangles.
    // Returns true if pos was adjusted.
    bool ResolveCircleXZ(Vec3& pos, float radius, float entity_height) const;

    // Collects floors, walls, ceilings and boxes that reach into [lo, hi]. Boxes whose top is below `walk_over_y` are left
    // out: soldiers walk straight over those too, on the floor drawn underneath. Terrain is not part of it.
    void GatherSolids(const Vec3& lo, const Vec3& hi, float walk_over_y, NearbySolids& out) const;

    // Tests the 3D segment [a, b] against all static OBBs, carrier wall tris & walkable decks
    // using 2D DDA grid traversal. Returns true on hit with out_t in [0, 1] and outward out_normal.
    bool RaycastSegment(const Vec3& a, const Vec3& b, float& out_t, Vec3& out_normal) const;

    // F-R6: Overload also returning the hit primitive's placement index (or -1 on miss / empty collider).
    bool RaycastSegment(const Vec3& a, const Vec3& b, float& out_t, Vec3& out_normal, int32_t* out_placement_idx) const;

    // Convenience overload returning exact world-space hit position and outward surface normal.
    bool RaycastSegment(const Vec3& a, const Vec3& b, Vec3& out_hit_pos, Vec3& out_normal) const;

    // Fast early-out visibility test between 3D points a and b.
    // Returns true if unobstructed by static OBBs, false if blocked.
    bool HasLineOfSight(const Vec3& a, const Vec3& b) const;

    // Is there something in between that only stops soldiers (invisible walls)? For short distances.
    bool CrossesSoldierWall(const Vec3& a, const Vec3& b) const;

    // Only the ground and the M-COM stations: what the exact triangles of ShotWorld do not hold.
    bool RaycastGroundAndStations(const Vec3& a, const Vec3& b, float& out_t, Vec3& out_normal, bool& out_station) const;

    // Tests obbs_ + carrier_wall_tris_ + ceiling_tris_ + walkable_tris_ + terrain_
    // (respecting disabled_placements_).
    bool RaycastStaticAndTerrain(const Vec3& a, const Vec3& b,
                                 float& out_t, Vec3& out_normal,
                                 int32_t* out_placement_idx = nullptr,
                                 bool include_walkable = true,
                                 bool include_terrain = true) const;

    // Multi-probe explosive occlusion factor in [0.0f, 1.0f]:
    // Returns 0.0f when ALL stance-scaled probes are occluded by walls, slabs, ceilings, or terrain.
    float ComputeExplosiveVisibility(const Vec3& blast_pos, const Vec3& victim_foot_pos,
                                     VictimStance stance = VictimStance::Standing) const;

    // Can soldiers walk on the ground here?
    bool GroundWalkable(float x, float z) const;

    // Sorted top-down support surfaces at (x, z) for multi-layer navgraph extraction.
    void SampleAllSupportLayers(float x, float z, std::vector<SupportLayerHit>& out_hits) const;

    // Sprint 18: Lock-free tactical cover node queries (128x128 CSR spatial grid).
    uint32_t CoverNodeCount() const { return static_cast<uint32_t>(cover_nodes_.size()); }
    const std::vector<CoverNode>& CoverNodes() const { return cover_nodes_; }
    bool FindBestCover(
        const Vec3& pos,
        const Vec3& threat_pos,
        float search_radius,
        Vec3& out_cover_pos,
        Vec3& out_wall_normal,
        bool& out_low_cover,
        uint32_t seed_salt = 0,
        const std::function<float(const Vec3&)>* crowded = nullptr) const;

    const std::vector<StaticOBB>& Obbs() const { return obbs_; }
    const std::vector<WalkableTri>& WalkableTris() const { return walkable_tris_; }
    const std::vector<CarrierWallTri>& CarrierWallTris() const { return carrier_wall_tris_; }

private:
    struct PlacementDeckInfo {
        uint32_t tri_begin = 0;
        uint32_t tri_end = 0;
        Vec3 axis_x = {1.0f, 0.0f, 0.0f};
        Vec3 axis_z = {0.0f, 0.0f, 1.0f};
        float total_area = 0.0f;
        bool is_carrier_hint = false;
        bool is_bridge_hint = false;
    };

    int grid_dim_ = 128;            // cells along each side of the grid
    uint32_t num_cells_ = 128u * 128u;
    float min_x_ = -512.0f;
    float min_z_ = -512.0f;
    float cell_w_ = 8.0f;
    float cell_d_ = 8.0f;
    float inv_cell_w_ = 1.0f / 8.0f;
    float inv_cell_d_ = 1.0f / 8.0f;

    std::vector<StaticOBB> obbs_;
    std::vector<StaticOBB> dynamic_mcom_obbs_;
    std::vector<uint32_t> cell_offsets_; // size num_cells_ + 1
    std::vector<uint32_t> cell_obbs_;    // flattened OBB indices per cell

    std::vector<WalkableTri> walkable_tris_;
    std::vector<uint32_t> walk_cell_offsets_; // size num_cells_ + 1
    std::vector<uint32_t> walk_cell_tris_;    // flattened WalkableTri indices per cell
    std::vector<PlacementDeckInfo> deck_infos_;
    std::vector<uint64_t> hidden_; // by placement: pieces that are not there; the invisible walls follow
    struct ModeOnly {
        uint32_t index = 0u; // into hidden_
        uint8_t modes = 0u;
        uint64_t start = 0u; // pieces hidden from the beginning
    };
    std::vector<ModeOnly> mode_only_;
    uint8_t mode_ = kModeBitConquest;
    struct Hurt { LevelHurt what; Vec2 lo, hi; };
    std::vector<Hurt> hurts_;
    bool soldier_walls_ = false; // is there anything that only stops soldiers?
    struct Mover { // an object that moves, with its shapes as they are before it does
        template <typename Solid> using List = std::vector<std::pair<uint32_t, Solid>>; // index and shape
        uint32_t placement = 0u;
        List<StaticOBB> boxes;
        List<WalkableTri> floors;
        List<CarrierWallTri> walls;
        List<CeilingTri> ceilings;
    };
    std::vector<Mover> movers_;
    void prepare_movers(const LoadedLevel& level);
    bool is_mover(uint32_t placement_idx) const {
        for (const Mover& m : movers_) if (m.placement == placement_idx) return true;
        return false;
    }

    // Sprint 28: Lock-free 128x128 CSR spatial grid of exact carrier interior bulkhead & hull wall triangles
    std::vector<CarrierWallTri> carrier_wall_tris_;
    std::vector<uint32_t> carrier_wall_cell_offsets_; // size num_cells_ + 1
    std::vector<uint32_t> carrier_wall_cell_tris_;    // flattened CarrierWallTri indices per cell

    // Wave B.2: Lock-free 128x128 CSR spatial grid of downward-facing ceiling triangles
    std::vector<CeilingTri> ceiling_tris_;
    std::vector<uint32_t> ceiling_cell_offsets_; // size num_cells_ + 1
    std::vector<uint32_t> ceiling_cell_tris_;    // flattened CeilingTri indices per cell
    std::vector<uint8_t> stair_placement_flags_; // size == level.static_placements.size(), 1 = stair/escalator

    // Sprint 18: Lock-free 128x128 CSR spatial grid of tactical cover nodes
    // Adds what TC's physics file says about an object
    void add_tc_shape(const Mat4& tm, const DestructType& kind, uint32_t pi, std::vector<StaticOBB>& cover_boxes);
    // Ground too steep to walk on stops soldiers like a wall
    static constexpr float kFlatEnough = 0.643f; // 50 degrees, TC's limit
    void add_steep_ground(const TerrainData& ground, uint32_t pi);
    void look_at_town(const LoadedLevel& level);
    float town_at(float wx, float wz) const;
    bool close_hollow_rocks(const LoadedLevel& level);
    void add_soldier_face(Vec3 a, Vec3 b, Vec3 c, uint32_t placement);
    // Where TerrainData::lowest_floor is set
    float support_over_lowest_floor(float wx, float wz, float ref_y, float step_up, float foot_radius, float ground_y) const;

    std::vector<CoverNode> cover_nodes_;
    std::vector<uint32_t> cover_cell_offsets_; // size num_cells_ + 1
    std::vector<uint32_t> cover_cell_nodes_;   // flattened CoverNode indices per cell

    // Sprint 29: Active shell-crater voids (written serially on main thread, read lock-free)
    static constexpr size_t kMaxCraterVoids = 256;
    std::vector<CraterVoid> crater_voids_;
    size_t crater_void_cursor_ = 0;

    const TerrainData* terrain_ = nullptr;
    bool tc_map_ = false;
    TcPlace place_;
    // Under a building that is the whole map: how high the town's streets and roofs are, in squares. Only for those who fall.
    std::vector<float> town_;
    uint32_t town_w_ = 0u, town_h_ = 0u;
    float town_x_ = 0.0f, town_z_ = 0.0f;       // its corner

    bool RaycastTerrainSegment(const Vec3& a, const Vec3& b, float max_t, float& out_t, Vec3& out_normal) const;
    bool AnyHitTerrainSegment(const Vec3& a, const Vec3& b) const;
    bool AnyHitStaticAndTerrain(const Vec3& a, const Vec3& b) const;

    template <typename Solid>
    inline bool is_gone(const Solid& s) const {
        return s.placement_idx < hidden_.size() && ((hidden_[s.placement_idx] >> s.piece) & 1ull) != 0ull;
    }

    template <typename Solid>
    inline bool lets_pass(const Solid& s) const { // for everything that flies
        return s.soldiers_only || is_gone(s);
    }

    inline bool is_in_crater_void_fast(float wx, float wz, float hit_y) const {
        for (const auto& cv : crater_voids_) {
            if (hit_y <= cv.floor_y + 0.85f) {
                const float dx = wx - cv.cx;
                const float dz = wz - cv.cz;
                if (dx * dx + dz * dz <= cv.radius_sq) {
                    return true;
                }
            }
        }
        return false;
    }

    inline int cell_x(float x) const {
        const int cx = static_cast<int>(std::floor((x - min_x_) * inv_cell_w_));
        return clamp_val(cx, 0, grid_dim_ - 1);
    }

    inline int cell_z(float z) const {
        const int cz = static_cast<int>(std::floor((z - min_z_) * inv_cell_d_));
        return clamp_val(cz, 0, grid_dim_ - 1);
    }

    static bool RayIntersectOBB(
        const StaticOBB& obb,
        const Vec3& orig,
        const Vec3& seg,
        float max_t,
        float& out_t,
        Vec3& out_normal);

    static bool RayIntersectsOBBBool(
        const StaticOBB& obb,
        const Vec3& orig,
        const Vec3& seg,
        float min_t,
        float max_t);

    static bool RayIntersectTri(
        const Vec3& v0,
        const Vec3& v1,
        const Vec3& v2,
        const Vec3& orig,
        const Vec3& seg,
        float max_t,
        float& out_t,
        Vec3& out_normal);
};

} // namespace turncoat::sim

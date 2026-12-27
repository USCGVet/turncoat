// Included at the end of tactical_ai.cpp inside turncoat::sim namespace or global scope.
namespace turncoat::sim {

namespace {

constexpr uint32_t kSubwayNavCacheMagic = 0x42334E56u; // "B3NV"
constexpr uint32_t kSubwayNavCacheVersion = 33u; // 24: only floors one can really stand on; 25: ledges have to be climbed
constexpr float kSubwayNavStep = 0.45f;
constexpr float kDeep = 1.15f, kFeetInWater = 1.20f; // m: whoever cannot stand swims, his feet this far below the surface
constexpr float kSubwayNavBody = 0.35f; // m: the radius of TC's soldier, so that whoever follows the graph fits through

struct SubwayNavCacheHeader {
    uint32_t magic = 0u;
    uint32_t version = 0u;
    uint64_t geom_hash = 0ULL;
    uint32_t fine_nodes = 0u;
    uint32_t fine_edges = 0u;
    uint32_t fine_grid_dim = 0u;
    uint32_t fine_main_comp = 0u;
    uint32_t fine_main_size = 0u;
    uint32_t macro_nodes = 0u;
    uint32_t macro_edges = 0u;
    uint32_t macro_grid_dim = 0u;
    uint32_t macro_main_comp = 0u;
    uint32_t macro_main_size = 0u;
    float fine_min_x = 0.0f;
    float fine_max_x = 0.0f;
    float fine_min_z = 0.0f;
    float fine_max_z = 0.0f;
    float fine_cell_w = 1.0f;
    float fine_cell_d = 1.0f;
    float macro_min_x = 0.0f;
    float macro_max_x = 0.0f;
    float macro_min_z = 0.0f;
    float macro_max_z = 0.0f;
    float macro_cell_w = 1.0f;
    float macro_cell_d = 1.0f;
};

inline uint64_t fnv1a_mix(uint64_t h, const void* data, size_t bytes) noexcept {
    const uint8_t* p = static_cast<const uint8_t*>(data);
    for (size_t i = 0u; i < bytes; ++i) {
        h ^= static_cast<uint64_t>(p[i]);
        h *= 1099511628211ULL;
    }
    return h;
}

template <typename T>
inline uint64_t fnv1a_val(uint64_t h, const T& v) noexcept {
    return fnv1a_mix(h, &v, sizeof(T));
}

// Eight bytes at a time, for the large arrays
inline uint64_t hash_words(uint64_t h, const void* data, size_t bytes) noexcept {
    const uint8_t* p = static_cast<const uint8_t*>(data);
    for (; bytes >= 8u; p += 8, bytes -= 8u) {
        uint64_t w = 0u;
        std::memcpy(&w, p, 8u);
        h = (h ^ w) * 0x9E3779B97F4A7C15ULL;
        h ^= h >> 32u;
    }
    return fnv1a_mix(h, p, bytes);
}

uint64_t compute_subway_geom_hash(
    const TcNavSource& source,
    const TerrainData& terrain,
    const StaticCollider& collider,
    const std::vector<NavBarricadeDesc>& barricades)
{
    uint64_t h = fnv1a_mix(14695981039346656037ULL, source.map.data(), source.map.size());
    h = fnv1a_val(h, source.content);
    h = fnv1a_val(h, collider.GameModeBit());
    h = fnv1a_val(h, collider.WalkableTriCount());
    h = fnv1a_val(h, collider.CarrierWallTriCount());
    h = fnv1a_val(h, collider.CeilingTriCount());
    h = fnv1a_val(h, collider.ObbCount());
    h = hash_words(h, collider.HiddenPieces().data(), collider.HiddenPieces().size() * sizeof(uint64_t)); // what is broken from the start
    h = fnv1a_val(h, terrain.width);
    h = fnv1a_val(h, terrain.height);
    h = fnv1a_val(h, terrain.world_size_x);
    h = fnv1a_val(h, terrain.world_size_z);
    for (const auto& b : barricades) {
        h = fnv1a_val(h, b.placement_idx);
        h = fnv1a_val(h, b.center);
        h = fnv1a_val(h, b.aabb_min);
        h = fnv1a_val(h, b.aabb_max);
    }
    for (const PlayArea& a : source.areas) {
        h = fnv1a_val(h, a.modes);
        h = fnv1a_mix(h, a.outline.data(), a.outline.size() * sizeof(Vec2));
    }
    for (const TerrainData::River& r : terrain.rivers) h = fnv1a_mix(fnv1a_val(fnv1a_val(h, r.y), source.swims), r.outline.data(), r.outline.size() * sizeof(Vec2));
    // Every sample counts: a sparse subset missed local ground edits and kept a stale graph
    return hash_words(h, terrain.heights.data(), terrain.heights.size() * sizeof(float));
}

template <typename T>
bool write_vec_fp(FILE* fp, const std::vector<T>& v) {
    if (v.empty()) return true;
    return std::fwrite(v.data(), sizeof(T), v.size(), fp) == v.size();
}

template <typename T>
bool read_vec_fp(FILE* fp, std::vector<T>& v, size_t count) {
    v.resize(count);
    if (count == 0u) return true;
    return std::fread(v.data(), sizeof(T), count, fp) == count;
}

// More than any map has; a file that says otherwise is damaged. TC2's biggest maps have several times the 4,000 big places of Operation Metro.
constexpr uint32_t kMaxFineNodes = 16000000u;
constexpr uint32_t kMaxFineEdges = 256000000u;
constexpr uint32_t kMaxMacroNodes = 200000u;
constexpr uint32_t kMaxMacroEdges = 8000000u;

bool try_load_subway_nav_cache(
    const std::filesystem::path& cache_path,
    uint64_t expected_hash,
    size_t placement_count,
    RuntimeNavGraph& out_graph)
{
    std::error_code ec;
    if (!std::filesystem::exists(cache_path, ec) || !std::filesystem::is_regular_file(cache_path, ec)) {
        return false;
    }

    const uintmax_t actual_file_size = std::filesystem::file_size(cache_path, ec);
    if (ec || actual_file_size < sizeof(SubwayNavCacheHeader)) {
        return false;
    }

    FILE* fp = nullptr;
    if (fopen_s(&fp, cache_path.string().c_str(), "rb") != 0 || fp == nullptr) {
        return false;
    }

    SubwayNavCacheHeader hdr{};
    const bool hdr_ok = (std::fread(&hdr, sizeof(hdr), 1u, fp) == 1u);
    if (!hdr_ok ||
        hdr.magic != kSubwayNavCacheMagic ||
        hdr.version != kSubwayNavCacheVersion ||
        hdr.geom_hash != expected_hash ||
        hdr.fine_nodes == 0u || hdr.fine_nodes > kMaxFineNodes ||
        hdr.fine_edges == 0u || hdr.fine_edges > kMaxFineEdges ||
        hdr.macro_nodes == 0u || hdr.macro_nodes > kMaxMacroNodes ||
        hdr.macro_edges == 0u || hdr.macro_edges > kMaxMacroEdges ||
        hdr.fine_main_size > hdr.fine_nodes ||
        hdr.macro_main_size > hdr.macro_nodes ||
        hdr.fine_grid_dim == 0u || hdr.fine_grid_dim > 512u ||
        hdr.macro_grid_dim == 0u || hdr.macro_grid_dim > 512u ||
        !std::isfinite(hdr.fine_min_x) || !std::isfinite(hdr.fine_max_x) || hdr.fine_max_x <= hdr.fine_min_x ||
        !std::isfinite(hdr.fine_min_z) || !std::isfinite(hdr.fine_max_z) || hdr.fine_max_z <= hdr.fine_min_z ||
        !std::isfinite(hdr.fine_cell_w) || hdr.fine_cell_w <= 0.0f ||
        !std::isfinite(hdr.fine_cell_d) || hdr.fine_cell_d <= 0.0f ||
        !std::isfinite(hdr.macro_min_x) || !std::isfinite(hdr.macro_max_x) || hdr.macro_max_x <= hdr.macro_min_x ||
        !std::isfinite(hdr.macro_min_z) || !std::isfinite(hdr.macro_max_z) || hdr.macro_max_z <= hdr.macro_min_z ||
        !std::isfinite(hdr.macro_cell_w) || hdr.macro_cell_w <= 0.0f ||
        !std::isfinite(hdr.macro_cell_d) || hdr.macro_cell_d <= 0.0f) {
        std::fclose(fp);
        return false;
    }

    const uint64_t fn64 = static_cast<uint64_t>(hdr.fine_nodes);
    const uint64_t fe64 = static_cast<uint64_t>(hdr.fine_edges);
    const uint64_t fg64 = static_cast<uint64_t>(hdr.fine_grid_dim) * static_cast<uint64_t>(hdr.fine_grid_dim);
    const uint64_t mn64 = static_cast<uint64_t>(hdr.macro_nodes);
    const uint64_t me64 = static_cast<uint64_t>(hdr.macro_edges);
    const uint64_t mg64 = static_cast<uint64_t>(hdr.macro_grid_dim) * static_cast<uint64_t>(hdr.macro_grid_dim);

    const uint64_t fine_node_stride =
        sizeof(float) * 4ULL + sizeof(uint8_t) + sizeof(uint32_t) * 3ULL; // node_x,y,z,clearance,flags,comp,f2m,grid_nodes
    const uint64_t fine_edge_stride =
        sizeof(uint32_t) * 2ULL + sizeof(float) + sizeof(uint8_t);        // adj_neighbors,payload,costs,flags
    const uint64_t macro_node_stride =
        sizeof(float) * 4ULL + sizeof(uint8_t) + sizeof(uint32_t) * 3ULL; // node_x,y,z,clearance,flags,comp,m2f,grid_nodes
    const uint64_t macro_edge_stride =
        sizeof(uint32_t) * 2ULL + sizeof(float) + sizeof(uint8_t);        // adj_neighbors,payload,costs,flags

    const uint64_t expected_bytes =
        static_cast<uint64_t>(sizeof(SubwayNavCacheHeader)) +
        fn64 * fine_node_stride +
        (fn64 + 1ULL) * sizeof(uint32_t) +
        fe64 * fine_edge_stride +
        (fg64 + 1ULL) * sizeof(uint32_t) +
        mn64 * macro_node_stride +
        (mn64 + 1ULL) * sizeof(uint32_t) +
        me64 * macro_edge_stride +
        (mg64 + 1ULL) * sizeof(uint32_t);

    if (static_cast<uint64_t>(actual_file_size) != expected_bytes) {
        std::fclose(fp);
        return false;
    }

    const size_t fn = hdr.fine_nodes;
    const size_t fe = hdr.fine_edges;
    const size_t fg_cells = static_cast<size_t>(fg64);
    const size_t mn = hdr.macro_nodes;
    const size_t me = hdr.macro_edges;
    const size_t mg_cells = static_cast<size_t>(mg64);

    RuntimeNavGraph g;
    g.is_subway_multilayer = true;
    g.min_x = hdr.fine_min_x;
    g.max_x = hdr.fine_max_x;
    g.min_z = hdr.fine_min_z;
    g.max_z = hdr.fine_max_z;
    g.grid_dim = static_cast<int>(hdr.fine_grid_dim);
    g.cell_w = hdr.fine_cell_w;
    g.cell_d = hdr.fine_cell_d;
    g.main_component_id = hdr.fine_main_comp;
    g.main_component_size = hdr.fine_main_size;

    const bool fine_ok =
        read_vec_fp(fp, g.node_x, fn) &&
        read_vec_fp(fp, g.node_y, fn) &&
        read_vec_fp(fp, g.node_z, fn) &&
        read_vec_fp(fp, g.node_flags, fn) &&
        read_vec_fp(fp, g.node_clearance_m, fn) &&
        read_vec_fp(fp, g.component_id, fn) &&
        read_vec_fp(fp, g.fine_to_macro, fn) &&
        read_vec_fp(fp, g.adj_offsets, fn + 1u) &&
        read_vec_fp(fp, g.adj_neighbors, fe) &&
        read_vec_fp(fp, g.adj_costs, fe) &&
        read_vec_fp(fp, g.adj_flags, fe) &&
        read_vec_fp(fp, g.adj_payload, fe) &&
        read_vec_fp(fp, g.grid_offset, fg_cells + 1u) &&
        read_vec_fp(fp, g.grid_nodes, fn);

    auto mg = std::make_shared<RuntimeNavGraph>();
    mg->is_subway_multilayer = true;
    mg->min_x = hdr.macro_min_x;
    mg->max_x = hdr.macro_max_x;
    mg->min_z = hdr.macro_min_z;
    mg->max_z = hdr.macro_max_z;
    mg->grid_dim = static_cast<int>(hdr.macro_grid_dim);
    mg->cell_w = hdr.macro_cell_w;
    mg->cell_d = hdr.macro_cell_d;
    mg->main_component_id = hdr.macro_main_comp;
    mg->main_component_size = hdr.macro_main_size;

    const bool macro_ok = fine_ok &&
        read_vec_fp(fp, mg->node_x, mn) &&
        read_vec_fp(fp, mg->node_y, mn) &&
        read_vec_fp(fp, mg->node_z, mn) &&
        read_vec_fp(fp, mg->node_flags, mn) &&
        read_vec_fp(fp, mg->node_clearance_m, mn) &&
        read_vec_fp(fp, mg->component_id, mn) &&
        read_vec_fp(fp, g.macro_to_fine, mn) &&
        read_vec_fp(fp, mg->adj_offsets, mn + 1u) &&
        read_vec_fp(fp, mg->adj_neighbors, me) &&
        read_vec_fp(fp, mg->adj_costs, me) &&
        read_vec_fp(fp, mg->adj_flags, me) &&
        read_vec_fp(fp, mg->adj_payload, me) &&
        read_vec_fp(fp, mg->grid_offset, mg_cells + 1u) &&
        read_vec_fp(fp, mg->grid_nodes, mn);

    std::fclose(fp);
    if (!macro_ok) return false;

    auto validate_graph_invariants = [](
        const RuntimeNavGraph& gr,
        uint32_t exp_nodes,
        uint32_t exp_edges,
        size_t exp_grid_cells) -> bool
    {
        if (gr.node_x.size() != exp_nodes || gr.node_y.size() != exp_nodes ||
            gr.node_z.size() != exp_nodes || gr.node_flags.size() != exp_nodes ||
            gr.node_clearance_m.size() != exp_nodes || gr.component_id.size() != exp_nodes ||
            gr.adj_offsets.size() != static_cast<size_t>(exp_nodes) + 1u ||
            gr.adj_neighbors.size() != exp_edges || gr.adj_costs.size() != exp_edges ||
            gr.adj_flags.size() != exp_edges || gr.adj_payload.size() != exp_edges ||
            gr.grid_offset.size() != exp_grid_cells + 1u ||
            gr.grid_nodes.size() != exp_nodes) {
            return false;
        }
        if (gr.adj_offsets[0] != 0u || gr.adj_offsets.back() != exp_edges) {
            return false;
        }
        for (uint32_t u = 0u; u < exp_nodes; ++u) {
            if (gr.adj_offsets[u] > gr.adj_offsets[u + 1u]) return false;
            if (!std::isfinite(gr.node_x[u]) || !std::isfinite(gr.node_y[u]) ||
                !std::isfinite(gr.node_z[u]) || !std::isfinite(gr.node_clearance_m[u])) {
                return false;
            }
        }
        for (uint32_t e = 0u; e < exp_edges; ++e) {
            if (gr.adj_neighbors[e] >= exp_nodes) return false;
            if (!std::isfinite(gr.adj_costs[e]) || gr.adj_costs[e] < 0.0f) return false;
        }
        if (gr.grid_offset[0] != 0u || gr.grid_offset.back() != exp_nodes) {
            return false;
        }
        for (size_t c = 0u; c < exp_grid_cells; ++c) {
            if (gr.grid_offset[c] > gr.grid_offset[c + 1u]) return false;
        }
        for (uint32_t k = 0u; k < exp_nodes; ++k) {
            if (gr.grid_nodes[k] >= exp_nodes) return false;
        }
        return true;
    };

    if (!validate_graph_invariants(g, hdr.fine_nodes, hdr.fine_edges, fg_cells) ||
        !validate_graph_invariants(*mg, hdr.macro_nodes, hdr.macro_edges, mg_cells)) {
        return false;
    }

    if (g.fine_to_macro.size() != fn || g.macro_to_fine.size() != mn) {
        return false;
    }
    for (size_t u = 0u; u < fn; ++u) {
        const uint32_t m = g.fine_to_macro[u];
        if (m >= hdr.macro_nodes && m != RuntimeNavGraph::kInvalidNode) {
            return false;
        }
    }
    for (size_t m = 0u; m < mn; ++m) {
        if (g.macro_to_fine[m] >= hdr.fine_nodes) {
            return false;
        }
    }

    g.node_danger.assign(fn, 0.0f);
    mg->node_danger.assign(mn, 0.0f);
    g.placement_cleared.assign(placement_count, 0u);
    mg->placement_cleared.assign(placement_count, 0u);
    g.macro_graph = std::move(mg);

    out_graph = std::move(g);
    return true;
}

bool save_subway_nav_cache(
    const std::filesystem::path& cache_path,
    uint64_t geom_hash,
    const RuntimeNavGraph& g)
{
    if (!g.valid() || !g.has_macro_graph()) return false;
    if (g.num_nodes() > kMaxFineNodes || g.adj_neighbors.size() > kMaxFineEdges ||
        g.macro_graph->num_nodes() > kMaxMacroNodes || g.macro_graph->adj_neighbors.size() > kMaxMacroEdges) return false;
    std::error_code ec;
    if (cache_path.has_parent_path()) {
        std::filesystem::create_directories(cache_path.parent_path(), ec);
    }

    const std::filesystem::path tmp_path = cache_path.string() + ".tmp";
    FILE* fp = nullptr;
    if (fopen_s(&fp, tmp_path.string().c_str(), "wb") != 0 || fp == nullptr) {
        return false;
    }

    const RuntimeNavGraph& mg = *g.macro_graph;
    SubwayNavCacheHeader hdr{};
    hdr.magic = kSubwayNavCacheMagic;
    hdr.version = kSubwayNavCacheVersion;
    hdr.geom_hash = geom_hash;
    hdr.fine_nodes = g.num_nodes();
    hdr.fine_edges = static_cast<uint32_t>(g.adj_neighbors.size());
    hdr.fine_grid_dim = static_cast<uint32_t>(g.grid_dim);
    hdr.fine_main_comp = g.main_component_id;
    hdr.fine_main_size = g.main_component_size;
    hdr.macro_nodes = mg.num_nodes();
    hdr.macro_edges = static_cast<uint32_t>(mg.adj_neighbors.size());
    hdr.macro_grid_dim = static_cast<uint32_t>(mg.grid_dim);
    hdr.macro_main_comp = mg.main_component_id;
    hdr.macro_main_size = mg.main_component_size;
    hdr.fine_min_x = g.min_x;
    hdr.fine_max_x = g.max_x;
    hdr.fine_min_z = g.min_z;
    hdr.fine_max_z = g.max_z;
    hdr.fine_cell_w = g.cell_w;
    hdr.fine_cell_d = g.cell_d;
    hdr.macro_min_x = mg.min_x;
    hdr.macro_max_x = mg.max_x;
    hdr.macro_min_z = mg.min_z;
    hdr.macro_max_z = mg.max_z;
    hdr.macro_cell_w = mg.cell_w;
    hdr.macro_cell_d = mg.cell_d;

    const bool ok =
        (std::fwrite(&hdr, sizeof(hdr), 1u, fp) == 1u) &&
        write_vec_fp(fp, g.node_x) &&
        write_vec_fp(fp, g.node_y) &&
        write_vec_fp(fp, g.node_z) &&
        write_vec_fp(fp, g.node_flags) &&
        write_vec_fp(fp, g.node_clearance_m) &&
        write_vec_fp(fp, g.component_id) &&
        write_vec_fp(fp, g.fine_to_macro) &&
        write_vec_fp(fp, g.adj_offsets) &&
        write_vec_fp(fp, g.adj_neighbors) &&
        write_vec_fp(fp, g.adj_costs) &&
        write_vec_fp(fp, g.adj_flags) &&
        write_vec_fp(fp, g.adj_payload) &&
        write_vec_fp(fp, g.grid_offset) &&
        write_vec_fp(fp, g.grid_nodes) &&
        write_vec_fp(fp, mg.node_x) &&
        write_vec_fp(fp, mg.node_y) &&
        write_vec_fp(fp, mg.node_z) &&
        write_vec_fp(fp, mg.node_flags) &&
        write_vec_fp(fp, mg.node_clearance_m) &&
        write_vec_fp(fp, mg.component_id) &&
        write_vec_fp(fp, g.macro_to_fine) &&
        write_vec_fp(fp, mg.adj_offsets) &&
        write_vec_fp(fp, mg.adj_neighbors) &&
        write_vec_fp(fp, mg.adj_costs) &&
        write_vec_fp(fp, mg.adj_flags) &&
        write_vec_fp(fp, mg.adj_payload) &&
        write_vec_fp(fp, mg.grid_offset) &&
        write_vec_fp(fp, mg.grid_nodes);

    std::fclose(fp);
    if (!ok) {
        std::filesystem::remove(tmp_path, ec);
        return false;
    }
    std::filesystem::rename(tmp_path, cache_path, ec);
    if (ec) {
        std::filesystem::remove(cache_path, ec);
        std::filesystem::rename(tmp_path, cache_path, ec);
    }
    return !ec;
}

struct TempEdge {
    uint32_t u = 0u;
    uint32_t v = 0u;
    float cost = 0.0f;
    uint8_t flags = NAV_EDGE_WALK;
    uint32_t payload = 0u;
};

} // namespace

TcNavSource::TcNavSource(const LoadedLevel& level)
    : map(level.tc_rules ? level.mod_name + "_" + level.map_name : level.map_name), placements(static_cast<uint32_t>(level.static_placements.size())), server(level.textures.empty()),
      lies(level.tc_place), areas(level.play_areas) {
    for (const ControlPointDef& cp : level.control_points) places.push_back(cp.pos);
    uint64_t h = placements;
    if (TcPackOf(map) > 0 || IsTcNumber(map) || level.tc_rules) { // only Operation Metro's is written down
        const float measured[] = { lies.middle_x, lies.middle_z, lies.low, lies.high, lies.close_x0, lies.close_x1, lies.close_z0, lies.close_z1, lies.close_below };
        h = hash_words(h, measured, sizeof(measured));
    }
    if (level.tc_rules) h = hash_words(h, places.data(), places.size() * sizeof(Vec3));
    for (const McomObjects& o : level.mcoms) {
        if (o.station < 0 || level.terrain.rivers.empty()) continue;
        const StaticPlacement& s = level.static_placements[static_cast<size_t>(o.station)];
        if (s.pos.y < level.terrain.WaterAt(s.pos.x, s.pos.z) + 2.0f) swims |= o.stage == 0u ? s.modes : s.modes & static_cast<uint8_t>(~kModeBitRush);
    }
    for (const StaticPlacement& sp : level.static_placements) {
        h = hash_words(h, sp.transform.m, sizeof(sp.transform.m));
        h = fnv1a_val(h, sp.destruct_type);
        h = fnv1a_val(h, sp.modes);
    }
    for (const DestructType& t : level.destruction.types) {
        for (const SolidBox& b : t.solid_boxes) h = hash_words(h, &b.center, 5u * sizeof(Vec3));
        for (const SolidTri& tri : t.solid_tris) h = hash_words(h, tri.v, sizeof(tri.v));
    }
    for (const InvisibleWall& w : level.destruction.invisible_walls) {
        h = hash_words(h, w.transform.m, sizeof(w.transform.m));
        h = fnv1a_val(h, w.modes);
    }
    for (const LevelSequence& s : level.sequences) {
        if (s.starts.empty() || !s.returns) continue;
        for (const LevelMove& m : s.moves) {
            doors.push_back({ m.placement, s.modes, m.At(s.OpenAt()) });
            h = fnv1a_val(h, m.placement);
            h = fnv1a_val(h, s.modes);
            h = hash_words(h, doors.back().open.m, sizeof(doors.back().open.m));
        }
    }
    for (const LevelHurt& f : level.hurts) {
        h = hash_words(h, f.area.outline.data(), f.area.outline.size() * sizeof(Vec2));
        h = fnv1a_val(h, f.area.y0);
        h = fnv1a_val(h, f.area.y1);
        h = fnv1a_val(h, f.modes);
    }
    for (const BrokenPlace& b : level.destruction.broken) {
        h = fnv1a_val(h, b.pos);
        h = fnv1a_val(h, b.radius);
        h = fnv1a_val(h, b.modes);
    }
    content = h;

    for (uint32_t pi = 0u; pi < placements; ++pi) {
        const StaticPlacement& sp = level.static_placements[pi];
        if (sp.destruct_type < 0 || sp.start_hidden) continue;
        const DestructType& t = level.destruction.types[static_cast<size_t>(sp.destruct_type)];
        Loose l{ pi, sp.modes, t.hidden, t.hidden, {} };
        for (const DestructPart& p : t.parts) {
            if (!p.breakable() || p.states.front().piece < 0 || p.states.back().piece >= 0) continue;
            if (level.destruction.materials[p.states.front().material].factor[static_cast<size_t>(DestructHit::Bullet)] <= 0.0f) continue;
            const uint32_t piece = static_cast<uint32_t>(p.states.front().piece);
            l.broken |= piece == kNoMeshPiece ? kAllPiecesHidden : 1ull << piece;
            if (level.shop_doors && level.destruction.materials[p.states.front().material].surface == TcSurface::Glass) l.glass |= piece == kNoMeshPiece ? kAllPiecesHidden : 1ull << piece;
            for (uint32_t c = 0u; c < 8u; ++c) {
                l.box.expand(sp.transform.transform_point({ (c & 1u) ? p.bounds.max_pt.x : p.bounds.min_pt.x, (c & 2u) ? p.bounds.max_pt.y : p.bounds.min_pt.y,
                                                            (c & 4u) ? p.bounds.max_pt.z : p.bounds.min_pt.z }));
            }
        }
        if (l.glass != 0u) content = fnv1a_val(content, l.glass);
        if (l.broken != l.whole) loose.push_back(l);
    }
}

bool RuntimeNavGraph::BuildSubwayMultiLayer(
    const TcNavSource& source,
    const TerrainData& terrain,
    const StaticCollider& at_first,
    const std::vector<NavBarricadeDesc>& barricades,
    const char* nav_cache_override)
{
    const uint8_t mode = at_first.GameModeBit();
    std::filesystem::path cache_path;
    if (nav_cache_override != nullptr && nav_cache_override[0] != '\0') {
        cache_path = nav_cache_override;
    } else {
        // The dedicated server loads the level without what is only drawn, so its graphs differ: with separate files the
        // game and the server do not rebuild over each other every time
        std::string name = source.map + "_nav_b3";
        for (char& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (mode != kModeBitConquest) name += "_" + std::to_string(static_cast<unsigned>(mode));
        cache_path = turncoat::UserCacheRoot() / (name + (source.server ? "_server.bin" : ".bin"));
    }

    const uint64_t geom_hash = compute_subway_geom_hash(source, terrain, at_first, barricades);
    LoadClock::Part reading("ways of the bots, from the file", 20.0);
    if (try_load_subway_nav_cache(cache_path, geom_hash, source.placements, *this)) return true;
    reading.Done();
    LoadClock::Part making("ways of the bots, made anew");
    StaticCollider collider = at_first;
    for (const TcNavSource::Door& d : source.doors) if ((d.modes & mode) != 0u) collider.MovePlacement(d.placement, d.open);
    for (const TcNavSource::Loose& l : source.loose) if (l.glass != 0u && (l.modes & mode) != 0u) collider.SetHidden(l.placement, collider.HiddenPieces()[l.placement] | l.glass);

    // Clear all state for fresh 0.45m multi-layer extraction
    node_x.clear();
    node_y.clear();
    node_z.clear();
    node_flags.clear();
    node_clearance_m.clear();
    adj_offsets.clear();
    adj_neighbors.clear();
    adj_costs.clear();
    adj_flags.clear();
    adj_payload.clear();
    placement_cleared.assign(source.placements, 0u);
    component_id.clear();
    node_danger.clear();
    grid_offset.clear();
    grid_nodes.clear();
    macro_graph.reset();
    fine_to_macro.clear();
    macro_to_fine.clear();
    is_subway_multilayer = true;

    std::vector<uint8_t> is_barricade_pidx(source.placements, 0u);
    for (const auto& b : barricades) {
        if (b.placement_idx < is_barricade_pidx.size()) {
            is_barricade_pidx[b.placement_idx] = 1u;
        }
    }

    // Only where this mode is played: inside its outlines, in Conquest around its flags and bases as well
    constexpr float kAroundPlaces = 24.0f;
    std::vector<const PlayArea*> areas;
    for (const PlayArea& a : source.areas) if ((a.modes & mode) != 0u && a.outline.size() >= 3u) areas.push_back(&a);
    Vec3 lh_bmin = { 1e9f, source.lies.low, 1e9f };
    Vec3 lh_bmax = { -1e9f, source.lies.high, -1e9f };
    auto grow = [&](float x, float z, float by) {
        lh_bmin.x = std::min(lh_bmin.x, x - by);
        lh_bmax.x = std::max(lh_bmax.x, x + by);
        lh_bmin.z = std::min(lh_bmin.z, z - by);
        lh_bmax.z = std::max(lh_bmax.z, z + by);
    };
    for (const PlayArea* a : areas) for (const Vec2& p : a->outline) grow(p.x, p.y, 1.0f);
    const std::vector<Vec3> places = mode == kModeBitConquest || areas.empty() ? source.places : std::vector<Vec3>{};
    for (const Vec3& p : places) grow(p.x, p.z, kAroundPlaces);
    const float hx = terrain.valid() ? terrain.world_size_x * 0.485f : 500.0f;
    const float hz = terrain.valid() ? terrain.world_size_z * 0.485f : 500.0f;
    if (areas.empty()) {
        grow(-hx, -hz, 0.0f);
        grow(hx, hz, 0.0f);
    }
    lh_bmin.x = std::max(lh_bmin.x, -hx);
    lh_bmax.x = std::min(lh_bmax.x, hx);
    lh_bmin.z = std::max(lh_bmin.z, -hz);
    lh_bmax.z = std::min(lh_bmax.z, hz);

    const bool swims = (source.swims & mode) != 0u && !terrain.rivers.empty();
    const auto in_water = [&](uint32_t n) { return terrain.WaterAt(node_x[n], node_z[n]) - node_y[n] > kDeep; };
    const int grid_w = std::max(1, static_cast<int>(std::ceil((lh_bmax.x - lh_bmin.x) / kSubwayNavStep)) + 1);
    const int grid_h = std::max(1, static_cast<int>(std::ceil((lh_bmax.z - lh_bmin.z) / kSubwayNavStep)) + 1);

    std::vector<uint8_t> cell_active(static_cast<size_t>(grid_w) * grid_h, areas.empty() ? 1u : 0u);
    std::vector<float> cuts;
    for (int gz = 0; gz < grid_h; ++gz) {
        const float wz = lh_bmin.z + static_cast<float>(gz) * kSubwayNavStep;
        uint8_t* row = &cell_active[static_cast<size_t>(gz) * grid_w];
        auto fill = [&](float x0, float x1) {
            const int g0 = std::max(0, static_cast<int>(std::ceil((x0 - lh_bmin.x) / kSubwayNavStep)));
            const int g1 = std::min(grid_w - 1, static_cast<int>(std::floor((x1 - lh_bmin.x) / kSubwayNavStep)));
            for (int gx = g0; gx <= g1; ++gx) row[gx] = 1u;
        };
        for (const PlayArea* a : areas) {
            cuts.clear();
            for (size_t i = 0u, j = a->outline.size() - 1u; i < a->outline.size(); j = i++) {
                const Vec2 &p = a->outline[i], &q = a->outline[j];
                if ((p.y > wz) != (q.y > wz)) cuts.push_back(p.x + (q.x - p.x) * (wz - p.y) / (q.y - p.y));
            }
            std::sort(cuts.begin(), cuts.end());
            for (size_t i = 0u; i + 1u < cuts.size(); i += 2u) fill(cuts[i], cuts[i + 1u]);
        }
        for (const Vec3& p : places) {
            const float w2 = kAroundPlaces * kAroundPlaces - (wz - p.z) * (wz - p.z);
            if (w2 > 0.0f) fill(p.x - std::sqrt(w2), p.x + std::sqrt(w2));
        }
    }

    // Step 1: Parallel row-by-row multi-layer column sampling at 0.45m step
    struct RawSampleNode {
        float x = 0.0f;
        float y = 0.0f;
        float z = 0.0f;
        float clearance_m = 2.0f;
        uint8_t flags = 0u;
        int32_t gx = 0;
        int32_t gz = 0;
    };

    const unsigned int hw_threads = std::max(1u, std::min(32u, std::thread::hardware_concurrency()));
    std::vector<std::vector<RawSampleNode>> row_samples(static_cast<size_t>(grid_h));
    std::atomic<int> next_gz{ 0 };

    // Some floors have no underside that would count as a ceiling: the paving of the whole park entrance
    const auto floor_above = [&](const std::vector<SupportLayerHit>& layers, float y, float from) {
        for (const SupportLayerHit& h : layers) {
            const bool bar = h.placement_idx < is_barricade_pidx.size() && is_barricade_pidx[h.placement_idx] != 0u;
            if (h.y > y + from && h.y < y + 1.85f && !bar) return true;
        }
        return false;
    };

    auto sample_worker = [&]() {
        std::vector<SupportLayerHit> hits;
        std::vector<SupportLayerHit> nudged_hits;
        hits.reserve(16);
        nudged_hits.reserve(16);

        auto check_headroom = [&](float x, float y, float z, float& out_clr, bool& out_has_ceil_16m) -> bool {
            float ceil_y = 0.0f;
            out_has_ceil_16m = collider.HasOverheadCeiling(x, z, y + 0.25f, 16.0f, &ceil_y);
            if (out_has_ceil_16m && ceil_y - y < 1.85f) {
                return false;
            }
            // TC cut its ground open over every floor below it: what lies deeper is the inside of a rock
            if (terrain.valid() && terrain.lowest_floor && !terrain.is_open_at(x, z) && terrain.sample_height(x, z) > y + 0.45f) return false;
            float up_t = 0.0f;
            Vec3 up_n{};
            int32_t up_pidx = -1;
            const bool hit_up = collider.RaycastStaticAndTerrain(
                { x, y + 0.25f, z }, { x, y + 4.25f, z },
                up_t, up_n, &up_pidx, true, true);
            if (hit_up) {
                const bool hit_bar = (up_pidx >= 0 && static_cast<size_t>(up_pidx) < is_barricade_pidx.size() &&
                                      is_barricade_pidx[static_cast<size_t>(up_pidx)] != 0u);
                if (!hit_bar) {
                    const float clr = 0.25f + up_t * 4.0f;
                    if (clr < 1.85f) return false;
                    out_clr = clr;
                } else {
                    out_clr = 3.0f;
                }
            } else {
                out_clr = 4.25f;
            }
            if (out_has_ceil_16m && ceil_y > y + 0.5f) {
                out_clr = std::min(out_clr, ceil_y - y);
            }
            return out_clr >= 1.85f;
        };

        for (;;) {
            const int gz = next_gz.fetch_add(1, std::memory_order_relaxed);
            if (gz >= grid_h) break;
            auto& out = row_samples[static_cast<size_t>(gz)];
            const float wz0 = lh_bmin.z + static_cast<float>(gz) * kSubwayNavStep;
            const size_t row_off = static_cast<size_t>(gz) * grid_w;
            for (int gx = 0; gx < grid_w; ++gx) {
                if (cell_active[row_off + gx] == 0u) continue;
                const float wx0 = lh_bmin.x + static_cast<float>(gx) * kSubwayNavStep;

                collider.SampleAllSupportLayers(wx0, wz0, hits);
                if (hits.empty()) continue;

                for (const SupportLayerHit& sh : hits) {
                    if ((sh.y < lh_bmin.y && !(swims && sh.y < terrain.WaterAt(wx0, wz0))) || sh.y > lh_bmax.y ||
                        (sh.is_terrain && !collider.GroundWalkable(wx0, wz0))) continue;

                    float nx = wx0;
                    float ny = sh.y;
                    float nz = wz0;
                    float clr_m = 2.0f;
                    bool has_ceil_16m = false;

                    const float water = terrain.rivers.empty() ? -1e9f : terrain.WaterAt(nx, nz);
                    if (water - ny > 0.8f) { // nobody walks on the bed of a river
                        const bool deep = water - ny > kDeep;
                        const auto covers = [&](const SupportLayerHit& h) { return h.y > ny + 0.01f && water - h.y > kDeep; }; // the upper of two floors down there
                        if (!swims || (deep && std::any_of(hits.begin(), hits.end(), covers))) continue;
                        if (deep) ny = water - kFeetInWater;
                    }
                    if (floor_above(hits, ny, 0.45f) || !check_headroom(nx, ny, nz, clr_m, has_ceil_16m)) continue;
                    if (collider.HurtAt({ nx, ny, nz }) != nullptr) continue; // nobody walks through a fire

                    // Horizontal capsule clearance, exactly the capsule that moves soldiers: anything taller than 0.45m blocks
                    bool was_nudged = false;
                    Vec3 probe{ nx, ny, nz };
                    if (collider.ResolveCircleXZ(probe, kSubwayNavBody, 1.72f)) {
                        was_nudged = true;
                        const float pdx = probe.x - nx;
                        const float pdz = probe.z - nz;
                        const float pdist2 = pdx * pdx + pdz * pdz;
                        // Allow small doorway-centerline nudge (<= 0.28m) so narrow 0.82m gates/train doors pass!
                        if (pdist2 > 0.28f * 0.28f) continue;

                        Vec3 probe2 = probe;
                        if (collider.ResolveCircleXZ(probe2, kSubwayNavBody - 0.01f, 1.72f)) continue;

                        collider.SampleAllSupportLayers(probe.x, probe.z, nudged_hits);
                        bool found_sup = false;
                        float best_dy = 0.36f;
                        float best_ny = ny;
                        for (const auto& nh : nudged_hits) {
                            const float d = std::abs(nh.y - ny);
                            if (d < best_dy) {
                                best_dy = d;
                                best_ny = nh.y;
                                found_sup = true;
                            }
                        }
                        if (!found_sup) continue;
                        if (floor_above(nudged_hits, best_ny, 0.45f) || !check_headroom(probe.x, best_ny, probe.z, clr_m, has_ceil_16m)) continue;
                        nx = probe.x;
                        ny = best_ny;
                        nz = probe.z;
                    }

                    const bool is_ug = has_ceil_16m || (terrain.valid() && terrain.sample_height(nx, nz) > ny + 0.45f);
                    RawSampleNode rn{};
                    rn.x = nx;
                    rn.y = ny;
                    rn.z = nz;
                    rn.clearance_m = clr_m;
                    rn.flags = static_cast<uint8_t>((is_ug ? 2u : 0u) | (was_nudged ? 0x80u : 0u));
                    rn.gx = gx;
                    rn.gz = gz;
                    out.push_back(rn);
                }
            }
        }
    };

    if (hw_threads <= 1u) {
        sample_worker();
    } else {
        std::vector<std::thread> workers;
        workers.reserve(hw_threads);
        for (unsigned int t = 0u; t < hw_threads; ++t) {
            workers.emplace_back(sample_worker);
        }
        for (auto& w : workers) w.join();
    }

    size_t total_nodes_sz = 0u;
    for (const auto& v : row_samples) total_nodes_sz += v.size();
    if (total_nodes_sz == 0u) {
        return false;
    }

    const uint32_t fine_n = static_cast<uint32_t>(total_nodes_sz);
    node_x.resize(fine_n);
    node_y.resize(fine_n);
    node_z.resize(fine_n);
    node_flags.resize(fine_n);
    node_clearance_m.resize(fine_n);

    const size_t num_grid_cells = static_cast<size_t>(grid_w) * grid_h;
    std::vector<uint32_t> cell_first(num_grid_cells + 1u, 0u);
    std::vector<uint8_t> cell_count(num_grid_cells, 0u);
    std::vector<int32_t> node_gx(fine_n);
    std::vector<int32_t> node_gz(fine_n);

    uint32_t cursor = 0u;
    for (const auto& vec : row_samples) {
        // Because rows are ordered sequentially gz = 0..grid_h-1 and within each row gx = 0..grid_w-1:
        for (const auto& rn : vec) {
            node_x[cursor] = rn.x;
            node_y[cursor] = rn.y;
            node_z[cursor] = rn.z;
            node_flags[cursor] = rn.flags;
            node_clearance_m[cursor] = rn.clearance_m;
            node_gx[cursor] = rn.gx;
            node_gz[cursor] = rn.gz;
            const size_t c = static_cast<size_t>(rn.gz) * grid_w + static_cast<size_t>(rn.gx);
            if (cell_count[c] == 0u) {
                cell_first[c] = cursor;
            }
            if (cell_count[c] < 255u) {
                ++cell_count[c];
            }
            ++cursor;
        }
    }

    // Whether he gets up there on his feet, found with the moves of a soldier: a hand's breadth at a time, held back by all that
    // stands higher than his knee
    auto walks_over = [&](uint32_t a, uint32_t b) {
        Vec3 p{ node_x[a], node_y[a], node_z[a] };
        const Vec3 q{ node_x[b], node_y[b], node_z[b] };
        for (int k = 0; k < 40; ++k) {
            const float dx = q.x - p.x, dz = q.z - p.z, d = std::sqrt(dx * dx + dz * dz);
            if (d < 0.16f) return std::abs(p.y - q.y) < 0.45f;
            const float st = std::min(0.05f, d) / d;
            p.x += dx * st;
            p.z += dz * st;
            collider.ResolveCircleXZ(p, kSubwayNavBody, 1.72f);
            p.y = collider.SampleSupportHeight(terrain, p.x, p.z, p.y, 1.4f);
        }
        return false;
    };
    // Whether he gets there with his hands: over what stands between, or up the ledge, with room for his body on the way
    auto climbs_over = [&](uint32_t low, uint32_t high) {
        const float rise = node_y[high] - node_y[low];
        const auto free_at = [&](float y) { return collider.HasLineOfSight({ node_x[low], y, node_z[low] }, { node_x[high], y, node_z[high] }); };
        float feet = node_y[high] + 0.05f;
        if (rise < 0.28f) {
            for (float h = 0.4f; h < 1.3f; h += 0.1f) {
                if (free_at(node_y[low] + h)) continue;
                if (h > 1.21f) return false; // as high as TC's soldiers vault
                feet = std::max(feet, node_y[low] + h + 0.1f);
            }
        }
        for (const float t : { 0.5f, 0.3f, 0.7f }) {
            const float x = node_x[low] + (node_x[high] - node_x[low]) * t, z = node_z[low] + (node_z[high] - node_z[low]) * t;
            Vec3 at{ x, feet, z };
            if (collider.ResolveCircleXZ(at, 0.26f, 1.3f) && (at.x - x) * (at.x - x) + (at.z - z) * (at.z - z) > 0.05f * 0.05f) return false;
        }
        for (float y = feet + 0.4f; y < std::max(node_y[high] + 1.55f, node_y[low] + 1.8f); y += 0.13f) {
            if (!free_at(y)) return false;
        }
        return true;
    };

    // Step 2: Parallel 8-neighbor WALK/STAIRS/BREACH + VAULT edge extraction per deterministic chunk
    const auto passes_floor = [&](uint32_t u, uint32_t v, std::vector<SupportLayerHit>& layers) { // higher than what somebody climbs over
        for (const float t : { 0.2f, 0.4f, 0.6f, 0.8f }) {
            collider.SampleAllSupportLayers(node_x[u] + (node_x[v] - node_x[u]) * t, node_z[u] + (node_z[v] - node_z[u]) * t, layers);
            if (floor_above(layers, node_y[u] + (node_y[v] - node_y[u]) * t, 1.30f)) return true;
        }
        return false;
    };
    constexpr uint32_t kEdgeChunkSize = 512u;
    const uint32_t num_edge_chunks = (fine_n + kEdgeChunkSize - 1u) / kEdgeChunkSize;
    std::vector<std::vector<TempEdge>> chunk_edges(num_edge_chunks);
    std::atomic<uint32_t> next_edge_chunk{ 0u };
    auto build_edges_worker = [&]() {
        std::vector<SupportLayerHit> layers;
        static constexpr int kDx[8] = { -1, 1, 0, 0, -1, 1, -1, 1 };
        static constexpr int kDz[8] = { 0, 0, -1, 1, -1, -1, 1, 1 };
        static constexpr float kVaultProbeH[7] = { 0.40f, 0.55f, 0.70f, 0.85f, 1.00f, 1.15f, 1.25f };

        for (;;) {
            const uint32_t cidx = next_edge_chunk.fetch_add(1u, std::memory_order_relaxed);
            if (cidx >= num_edge_chunks) break;
            const uint32_t u_beg = cidx * kEdgeChunkSize;
            const uint32_t u_end = std::min(fine_n, u_beg + kEdgeChunkSize);
            auto& out_e = chunk_edges[cidx];
            out_e.reserve(static_cast<size_t>(u_end - u_beg) * 8u);

            for (uint32_t u = u_beg; u < u_end; ++u) {
            const float ux = node_x[u];
            const float uy = node_y[u];
            const float uz = node_z[u];
            const int gx = node_gx[u];
            const int gz = node_gz[u];

            bool near_barricade = false;
            for (const auto& b : barricades) {
                if (ux >= b.aabb_min.x - 1.6f && ux <= b.aabb_max.x + 1.6f &&
                    uz >= b.aabb_min.z - 1.6f && uz <= b.aabb_max.z + 1.6f &&
                    std::abs(uy - b.aabb_min.y) <= 1.8f) {
                    near_barricade = true;
                    break;
                }
            }

            uint8_t dir_connected_mask = 0u;
            for (int d = 0; d < 8; ++d) {
                const int nx_g = gx + kDx[d];
                const int nz_g = gz + kDz[d];
                if (nx_g < 0 || nx_g >= grid_w || nz_g < 0 || nz_g >= grid_h) continue;
                const size_t nc = static_cast<size_t>(nz_g) * grid_w + static_cast<size_t>(nx_g);
                const uint32_t vb = cell_first[nc];
                const uint32_t vc = cell_count[nc];
                if (vc == 0u) continue;

                const float max_dy = (d >= 4) ? 0.78f : 0.62f;
                for (uint32_t k = 0u; k < vc; ++k) {
                    const uint32_t v = vb + k;
                    const float vx = node_x[v];
                    const float vy = node_y[v];
                    const float vz = node_z[v];
                    const float abs_dy = std::abs(vy - uy);
                    if (abs_dy > max_dy) continue;

                    if (collider.CrossesSoldierWall({ ux, uy + 0.95f, uz }, { vx, vy + 0.95f, vz })) continue;
                    const bool los_lo = collider.HasLineOfSight({ ux, uy + 0.45f, uz }, { vx, vy + 0.45f, vz });
                    const bool los_md = los_lo && collider.HasLineOfSight({ ux, uy + 0.95f, uz }, { vx, vy + 0.95f, vz });
                    const bool los_hi = los_md && collider.HasLineOfSight({ ux, uy + 1.55f, uz }, { vx, vy + 1.55f, vz });

                    const float dx_m = vx - ux;
                    const float dy_m = vy - uy;
                    const float dz_m = vz - uz;
                    const float dist3 = std::sqrt(dx_m * dx_m + dy_m * dy_m + dz_m * dz_m);

                    if (los_hi) {
                        const uint8_t eflag = (abs_dy > 0.12f) ? NAV_EDGE_STAIRS : NAV_EDGE_WALK;
                        const float ecost = dist3 + ((eflag == NAV_EDGE_STAIRS) ? (abs_dy * 0.45f) : 0.0f);
                        out_e.push_back({ u, v, ecost, eflag, 0u });
                        dir_connected_mask |= static_cast<uint8_t>(1u << d);
                    } else if (near_barricade) {
                        float ht = 0.0f;
                        Vec3 hn{};
                        int32_t p_lo = -1, p_md = -1, p_hi = -1;
                        if (!los_lo) {
                            collider.RaycastStaticAndTerrain({ ux, uy + 0.45f, uz }, { vx, vy + 0.45f, vz }, ht, hn, &p_lo, false, false);
                        }
                        if (los_lo && !los_md) {
                            collider.RaycastStaticAndTerrain({ ux, uy + 0.95f, uz }, { vx, vy + 0.95f, vz }, ht, hn, &p_md, false, false);
                        }
                        const int32_t bar_pidx = (p_md >= 0) ? p_md : p_lo;
                        const bool hit_is_bar = (bar_pidx >= 0 &&
                                                 static_cast<size_t>(bar_pidx) < is_barricade_pidx.size() &&
                                                 is_barricade_pidx[static_cast<size_t>(bar_pidx)] != 0u);
                        if (hit_is_bar) {
                            const bool blk_hi = collider.RaycastStaticAndTerrain(
                                { ux, uy + 1.55f, uz }, { vx, vy + 1.55f, vz }, ht, hn, &p_hi, false, false);
                            if (!blk_hi || p_hi == bar_pidx) {
                                out_e.push_back({ u, v, dist3 + 0.5f, NAV_EDGE_BREACH, static_cast<uint32_t>(bar_pidx) });
                                dir_connected_mask |= static_cast<uint8_t>(1u << d);
                            }
                        }
                    }
                }
            }

            // Probe NAV_EDGE_VAULT (0.40m..1.25m low cover) ONLY in directions blocked at k=1!
            for (int d = 0; d < 8; ++d) {
                if ((dir_connected_mask & static_cast<uint8_t>(1u << d)) != 0u) continue;
                bool emitted_vault_dir = false;
                for (int step = 2; step <= 4 && !emitted_vault_dir; ++step) {
                    const int nx_g = gx + kDx[d] * step;
                    const int nz_g = gz + kDz[d] * step;
                    if (nx_g < 0 || nx_g >= grid_w || nz_g < 0 || nz_g >= grid_h) break;
                    const size_t nc = static_cast<size_t>(nz_g) * grid_w + static_cast<size_t>(nx_g);
                    const uint32_t vb = cell_first[nc];
                    const uint32_t vc = cell_count[nc];
                    if (vc == 0u) continue;

                    for (uint32_t k = 0u; k < vc; ++k) {
                        const uint32_t v = vb + k;
                        const float vx = node_x[v];
                        const float vy = node_y[v];
                        const float vz = node_z[v];
                        if (std::abs(vy - uy) > 0.45f) continue;
                        if (collider.CrossesSoldierWall({ ux, uy + 0.95f, uz }, { vx, vy + 0.95f, vz })) continue;

                        const float base_y = std::min(uy, vy);
                        float highest_hit_h = 0.0f;
                        int32_t hit_pidx = -1;
                        for (float ph : kVaultProbeH) {
                            float ht = 0.0f;
                            Vec3 hn{};
                            int32_t pidx = -1;
                            if (collider.RaycastStaticAndTerrain(
                                    { ux, base_y + ph, uz }, { vx, base_y + ph, vz },
                                    ht, hn, &pidx, true, false)) {
                                highest_hit_h = ph;
                                hit_pidx = pidx;
                            }
                        }
                        if (highest_hit_h < 0.40f || highest_hit_h > 1.25f) continue;
                        if (hit_pidx >= 0 && static_cast<size_t>(hit_pidx) < is_barricade_pidx.size() &&
                            is_barricade_pidx[static_cast<size_t>(hit_pidx)] != 0u) {
                            continue;
                        }

                        // Verify clear airspace over obstacle top (+0.25m & +1.10m) and ceiling headroom
                        float ht = 0.0f;
                        Vec3 hn{};
                        if (collider.RaycastStaticAndTerrain(
                                { ux, base_y + highest_hit_h + 0.25f, uz },
                                { vx, base_y + highest_hit_h + 0.25f, vz },
                                ht, hn, nullptr, true, true)) {
                            continue;
                        }
                        if (collider.RaycastStaticAndTerrain(
                                { ux, base_y + highest_hit_h + 1.10f, uz },
                                { vx, base_y + highest_hit_h + 1.10f, vz },
                                ht, hn, nullptr, true, true)) {
                            continue;
                        }
                        const float mx = 0.5f * (ux + vx);
                        const float mz = 0.5f * (uz + vz);
                        if (collider.HasOverheadCeiling(mx, mz, base_y + 0.30f, highest_hit_h + 1.12f)) {
                            continue;
                        }

                        const float dx_m = vx - ux;
                        const float dy_m = vy - uy;
                        const float dz_m = vz - uz;
                        const float dist3 = std::sqrt(dx_m * dx_m + dy_m * dy_m + dz_m * dz_m);
                        if (passes_floor(u, v, layers) || !(uy < vy ? climbs_over(u, v) : climbs_over(v, u))) continue;
                        const uint32_t obs_mm = static_cast<uint32_t>(std::lround(highest_hit_h * 1000.0f));
                        out_e.push_back({ u, v, dist3 + 0.75f, NAV_EDGE_VAULT, obs_mm });
                        emitted_vault_dir = true;
                        break;
                    }
                }
            }
            }
        }
    };

    if (hw_threads <= 1u) {
        build_edges_worker();
    } else {
        std::vector<std::thread> workers;
        workers.reserve(hw_threads);
        for (unsigned int t = 0u; t < hw_threads; ++t) {
            workers.emplace_back(build_edges_worker);
        }
        for (auto& w : workers) w.join();
    }

    // Gather per-node adjacency lists and enforce symmetry
    struct OutArc {
        uint32_t v = 0u;
        float cost = 0.0f;
        uint8_t flags = NAV_EDGE_WALK;
        uint32_t payload = 0u;
    };
    std::vector<std::vector<OutArc>> adj_list(fine_n);

    auto add_sym_edge = [&](uint32_t u, uint32_t v, float cost, uint8_t flags, uint32_t payload) {
        if (u >= fine_n || v >= fine_n || u == v) return;
        auto push_one = [&](uint32_t a, uint32_t b) {
            for (auto& ex : adj_list[a]) {
                if (ex.v == b) {
                    if (cost < ex.cost) {
                        ex.cost = cost;
                        ex.flags = flags;
                        ex.payload = payload;
                    }
                    return;
                }
            }
            adj_list[a].push_back({ b, cost, flags, payload });
        };
        push_one(u, v);
        push_one(v, u);
    };

    for (const auto& te_vec : chunk_edges) {
        for (const auto& te : te_vec) {
            add_sym_edge(te.u, te.v, te.cost, te.flags, te.payload);
        }
    }

    // Step 2a: Links above come from thin sight lines, but a soldier is 0.7m wide and 1.8m tall. Drop every walking link on which
    // the movement capsule would be pushed aside (gaps between crates, rubble edges, wall corners) or its head held back.
    auto body_fits_between = [&](uint32_t a, uint32_t b) {
        for (const float t : { 0.5f, 0.25f, 0.75f }) {
            const float x = node_x[a] + (node_x[b] - node_x[a]) * t;
            const float y = std::max(node_y[a], node_y[b]) + (std::min(node_y[a], node_y[b]) - std::max(node_y[a], node_y[b])) * 0.5f;
            const float z = node_z[a] + (node_z[b] - node_z[a]) * t;
            Vec3 q{ x, y, z };
            if (collider.ResolveCircleXZ(q, kSubwayNavBody, 1.72f)) {
                const float ox = q.x - x, oz = q.z - z;
                if (ox * ox + oz * oz > 0.10f * 0.10f) return false;
                if (collider.ResolveCircleXZ(q, kSubwayNavBody - 0.01f, 1.72f)) return false; // held from both sides
            }
        }
        if (std::min(node_clearance_m[a], node_clearance_m[b]) > 2.6f) return true;
        for (const float t : { 0.5f, 0.17f, 0.33f, 0.67f, 0.83f }) {
            const float x = node_x[a] + (node_x[b] - node_x[a]) * t, z = node_z[a] + (node_z[b] - node_z[a]) * t;
            const float y = collider.SampleSupportHeight(terrain, x, z, node_y[a] + (node_y[b] - node_y[a]) * t, 0.4f);
            if (collider.HasOverheadCeiling(x, z, y + 0.25f, 1.55f)) return false;
        }
        return true;
    };
    {
        std::vector<std::vector<uint32_t>> drop(fine_n);
        std::atomic<uint32_t> next_u{ 0u };
        auto tight_worker = [&]() {
            for (;;) {
                const uint32_t u0 = next_u.fetch_add(2048u, std::memory_order_relaxed);
                if (u0 >= fine_n) break;
                for (uint32_t u = u0; u < std::min(fine_n, u0 + 2048u); ++u) {
                    for (const auto& ed : adj_list[u]) {
                        if (ed.v < u || (ed.flags & (NAV_EDGE_VAULT | NAV_EDGE_BREACH)) != 0u) continue;
                        if (!body_fits_between(u, ed.v)) drop[u].push_back(ed.v);
                    }
                }
            }
        };
        std::vector<std::thread> tight_pool;
        for (unsigned int t = 1u; t < hw_threads; ++t) tight_pool.emplace_back(tight_worker);
        tight_worker();
        for (auto& w : tight_pool) w.join();
        for (uint32_t u = 0u; u < fine_n; ++u) {
            for (const uint32_t v : drop[u]) {
                std::erase_if(adj_list[u], [&](const OutArc& ex) { return ex.v == v; });
                std::erase_if(adj_list[v], [&](const OutArc& ex) { return ex.v == u; });
            }
        }
    }

    // Step 2a2: What is too high to step onto (a kerb, a planter, the edge of a slab) has to be climbed. Down he simply steps off it.
    {
        struct Ledge { uint32_t low = 0u, high = 0u; bool climb = false; };
        std::vector<std::vector<Ledge>> found(hw_threads + 1u);
        std::atomic<uint32_t> next_u{ 0u };
        auto ledge_worker = [&](size_t me) {
            for (;;) {
                const uint32_t u0 = next_u.fetch_add(2048u, std::memory_order_relaxed);
                if (u0 >= fine_n) break;
                for (uint32_t u = u0; u < std::min(fine_n, u0 + 2048u); ++u) {
                    for (const auto& ed : adj_list[u]) {
                        const float rise = node_y[ed.v] - node_y[u];
                        if (rise < 0.24f || (ed.flags & (NAV_EDGE_VAULT | NAV_EDGE_BREACH)) != 0u || walks_over(u, ed.v)) continue;
                        Vec3 top{ node_x[ed.v], node_y[ed.v], node_z[ed.v] };
                        const bool room = !collider.ResolveCircleXZ(top, 0.24f, 1.72f);
                        found[me].push_back({ u, ed.v, rise >= 0.28f && room && climbs_over(u, ed.v) });
                    }
                }
            }
        };
        std::vector<std::thread> pool;
        for (unsigned int t = 1u; t < hw_threads; ++t) pool.emplace_back(ledge_worker, static_cast<size_t>(t));
        ledge_worker(0u);
        for (auto& w : pool) w.join();
        for (const auto& list : found) {
            for (const Ledge& l : list) {
                if (!l.climb) {
                    std::erase_if(adj_list[l.low], [&](const OutArc& ex) { return ex.v == l.high; });
                    std::erase_if(adj_list[l.high], [&](const OutArc& ex) { return ex.v == l.low; });
                    continue;
                }
                for (OutArc& ex : adj_list[l.low]) {
                    if (ex.v == l.high) { ex.flags = NAV_EDGE_VAULT; ex.payload = kLedgeRise; ex.cost += 1.75f; }
                }
                for (OutArc& ex : adj_list[l.high]) {
                    if (ex.v == l.low) ex.cost += 1.75f;
                }
            }
        }
    }

    // Into a river, and out of it where a swimmer can pull himself up
    for (uint32_t u = 0u; swims && u < fine_n; ++u) {
        if (!in_water(u)) continue;
        uint32_t top = kInvalidNode;
        float least = 1.5f;
        for (int k = 0; k < 49; ++k) {
            const int gx = node_gx[u] + k % 7 - 3, gz = node_gz[u] + k / 7 - 3;
            if (gx < 0 || gx >= grid_w || gz < 0 || gz >= grid_h) continue;
            const size_t c = static_cast<size_t>(gz) * grid_w + static_cast<size_t>(gx);
            for (uint32_t v = cell_first[c]; v < cell_first[c] + cell_count[c]; ++v) {
                const float rise = node_y[v] - node_y[u], d = std::hypot(node_x[v] - node_x[u], node_z[v] - node_z[u]);
                if (rise < 0.65f || rise > kFeetInWater + 2.0f || d >= least || !climbs_over(u, v)) continue;
                least = d;
                top = v;
            }
        }
        for (OutArc& a : adj_list[u]) if (in_water(a.v)) a.cost *= 2.5f; // slower, and he cannot shoot
        if (top == kInvalidNode) continue;
        adj_list[u].push_back({ top, least + 4.0f, NAV_EDGE_VAULT, kOutOfWater });
        adj_list[top].push_back({ u, least + 1.0f, NAV_EDGE_WALK, 0u });
    }

    // Step 2b: Explicit NAV_EDGE_BREACH links across every DestructibleBarricade (handles wide/angled planks)
    StaticCollider smashed = collider; // what is left standing once a barricade is gone
    for (const auto& bar : barricades) {
        smashed.DisablePlacement(bar.placement_idx);
        std::vector<const TcNavSource::Loose*> behind; // the door or the panes right behind the planks go as well
        for (const TcNavSource::Loose& l : source.loose) {
            const Vec3 &a = l.box.min_pt, &b = l.box.max_pt;
            if ((l.modes & mode) == 0u || l.placement == bar.placement_idx || a.x > bar.aabb_max.x + 0.5f || b.x < bar.aabb_min.x - 0.5f ||
                a.y > bar.aabb_max.y || b.y < bar.aabb_min.y || a.z > bar.aabb_max.z + 0.5f || b.z < bar.aabb_min.z - 0.5f) continue;
            smashed.SetHidden(l.placement, l.broken);
            behind.push_back(&l);
        }
        const int gx0 = std::max(0, static_cast<int>(std::floor((bar.aabb_min.x - 2.2f - lh_bmin.x) / kSubwayNavStep)));
        const int gx1 = std::min(grid_w - 1, static_cast<int>(std::ceil((bar.aabb_max.x + 2.2f - lh_bmin.x) / kSubwayNavStep)));
        const int gz0 = std::max(0, static_cast<int>(std::floor((bar.aabb_min.z - 2.2f - lh_bmin.z) / kSubwayNavStep)));
        const int gz1 = std::min(grid_h - 1, static_cast<int>(std::ceil((bar.aabb_max.z + 2.2f - lh_bmin.z) / kSubwayNavStep)));
        std::vector<uint32_t> local_nodes;
        for (int gz = gz0; gz <= gz1; ++gz) {
            for (int gx = gx0; gx <= gx1; ++gx) {
                const size_t c = static_cast<size_t>(gz) * grid_w + static_cast<size_t>(gx);
                const uint32_t vb = cell_first[c];
                const uint32_t vc = cell_count[c];
                for (uint32_t k = 0u; k < vc; ++k) {
                    const uint32_t nid = vb + k;
                    if (std::abs(node_y[nid] - bar.aabb_min.y) <= 1.35f) {
                        local_nodes.push_back(nid);
                    }
                }
            }
        }
        struct BreachCand { uint32_t u, v; float dist; };
        std::vector<BreachCand> cands;
        for (size_t a = 0u; a < local_nodes.size(); ++a) {
            const uint32_t u = local_nodes[a];
            for (size_t b = a + 1u; b < local_nodes.size(); ++b) {
                const uint32_t v = local_nodes[b];
                if (std::abs(node_y[u] - node_y[v]) > 0.65f) continue;
                const float dx = node_x[v] - node_x[u];
                const float dz = node_z[v] - node_z[u];
                const float d2 = dx * dx + dz * dz;
                if (d2 < 0.25f || d2 > 2.8f * 2.8f) continue;

                // Ensure segment midpoint is close to the barricade AABB
                const float mx = 0.5f * (node_x[u] + node_x[v]);
                const float mz = 0.5f * (node_z[u] + node_z[v]);
                if (mx < bar.aabb_min.x - 0.65f || mx > bar.aabb_max.x + 0.65f ||
                    mz < bar.aabb_min.z - 0.65f || mz > bar.aabb_max.z + 0.65f) {
                    continue;
                }

                const float probe_y = std::max(node_y[u], node_y[v]) + 0.90f;
                const auto planks_first = [&](uint32_t from, uint32_t to) {
                    float ht = 0.0f;
                    Vec3 hn{};
                    for (const bool high : { false, true }) {
                        const float y = probe_y + (high ? 0.65f : 0.0f);
                        int32_t pidx = -1;
                        const bool hit = collider.RaycastStaticAndTerrain({ node_x[from], y, node_z[from] }, { node_x[to], y, node_z[to] }, ht, hn, &pidx, !high, false);
                        if (hit ? pidx != static_cast<int32_t>(bar.placement_idx) : !high) return false;
                    }
                    return true;
                };
                if (planks_first(u, v) || planks_first(v, u)) { // from inside, the door comes first
                    // Smashing the planks only opens a way if the frame around them leaves room for a body
                    const float len = std::sqrt(d2);
                    bool room = true;
                    for (float at = 0.0f; at <= len + 0.01f && room; at += 0.18f) {
                        const float t = std::min(1.0f, at / len);
                        Vec3 q{ node_x[u] + dx * t, node_y[u] + (node_y[v] - node_y[u]) * t, node_z[u] + dz * t };
                        const float wx = q.x, wz = q.z;
                        if (smashed.ResolveCircleXZ(q, kSubwayNavBody, 1.72f)) {
                            room = (q.x - wx) * (q.x - wx) + (q.z - wz) * (q.z - wz) <= 0.10f * 0.10f;
                        }
                    }
                    if (room) cands.push_back({ u, v, std::sqrt(d2) });
                }
            }
        }
        smashed.EnablePlacement(bar.placement_idx);
        for (const TcNavSource::Loose* l : behind) smashed.SetHidden(l->placement, l->whole | l->glass);
        std::sort(cands.begin(), cands.end(), [](const BreachCand& a, const BreachCand& b) {
            return a.dist < b.dist;
        });
        const size_t max_emit = std::min<size_t>(cands.size(), 10u);
        for (size_t ci = 0u; ci < max_emit; ++ci) {
            add_sym_edge(cands[ci].u, cands[ci].v, cands[ci].dist + 0.5f, NAV_EDGE_BREACH, bar.placement_idx);
        }
    }

    // Step 3: Bridge minor stair/curb seams (<= 1.65m XZ, <= 0.85m Y, clear head LOS) into one connected component
    {
        std::vector<uint32_t> uf(fine_n);
        for (uint32_t i = 0u; i < fine_n; ++i) uf[i] = i;
        auto uf_find = [&](uint32_t x) -> uint32_t {
            while (uf[x] != x) {
                uf[x] = uf[uf[x]];
                x = uf[x];
            }
            return x;
        };
        for (uint32_t u = 0u; u < fine_n; ++u) {
            for (const auto& ed : adj_list[u]) {
                const uint32_t ru = uf_find(u);
                const uint32_t rv = uf_find(ed.v);
                if (ru != rv) uf[rv] = ru;
            }
        }
        std::vector<uint32_t> comp_sz(fine_n, 0u);
        uint32_t largest_comp = 0u;
        for (uint32_t u = 0u; u < fine_n; ++u) {
            const uint32_t r = uf_find(u);
            ++comp_sz[r];
            if (comp_sz[r] > largest_comp) largest_comp = comp_sz[r];
        }
        // First pass joins areas a soldier can walk between; the second joins what is left with a hop over the low obstacle
        std::vector<SupportLayerHit> layers;
        for (int bridge_pass = 0; bridge_pass < 2; ++bridge_pass)
        for (uint32_t u = 0u; u < fine_n; ++u) {
            // Only bridge boundary nodes (degree < 8) or nodes in secondary components
            if (adj_list[u].size() >= 8u && comp_sz[uf_find(u)] == largest_comp) continue;
            const int gx = node_gx[u];
            const int gz = node_gz[u];
            for (int dz = -3; dz <= 3; ++dz) {
                const int nz_g = gz + dz;
                if (nz_g < 0 || nz_g >= grid_h) continue;
                for (int dx = -3; dx <= 3; ++dx) {
                    const int nx_g = gx + dx;
                    if (nx_g < 0 || nx_g >= grid_w) continue;
                    const size_t c = static_cast<size_t>(nz_g) * grid_w + static_cast<size_t>(nx_g);
                    const uint32_t vb = cell_first[c];
                    const uint32_t vc = cell_count[c];
                    for (uint32_t k = 0u; k < vc; ++k) {
                        const uint32_t v = vb + k;
                        const uint32_t ru = uf_find(u);
                        const uint32_t rv = uf_find(v);
                        if (ru == rv) continue;
                        const float abs_dy = std::abs(node_y[v] - node_y[u]);
                        if (abs_dy > 0.85f) continue;
                        const float dx_m = node_x[v] - node_x[u];
                        const float dz_m = node_z[v] - node_z[u];
                        const float d2_xz = dx_m * dx_m + dz_m * dz_m;
                        if (d2_xz > 1.65f * 1.65f) continue;
                        if (collider.CrossesSoldierWall({ node_x[u], node_y[u] + 0.95f, node_z[u] }, { node_x[v], node_y[v] + 0.95f, node_z[v] })) continue;
                        if (collider.HasLineOfSight({ node_x[u], node_y[u] + 1.15f, node_z[u] },
                                                    { node_x[v], node_y[v] + 1.15f, node_z[v] })) {
                            const uint32_t low = node_y[u] < node_y[v] ? u : v, high = low == u ? v : u;
                            const bool walkable = body_fits_between(u, v) && (abs_dy < 0.24f || walks_over(low, high));
                            if (!walkable && (bridge_pass == 0 || !climbs_over(low, high))) continue;
                            if (passes_floor(u, v, layers)) continue;
                            uf[rv] = ru;
                            const float cost = std::sqrt(d2_xz + abs_dy * abs_dy);
                            if (walkable) {
                                const uint8_t fl = (abs_dy > 0.14f) ? NAV_EDGE_STAIRS : NAV_EDGE_WALK;
                                add_sym_edge(u, v, cost, fl, 0u);
                            } else {
                                add_sym_edge(u, v, cost + 0.75f, NAV_EDGE_VAULT, 950u);
                            }
                        }
                    }
                }
            }
        }
    }

    // Flatten fine graph CSR
    adj_offsets.assign(static_cast<size_t>(fine_n) + 1u, 0u);
    size_t total_fine_edges = 0u;
    for (uint32_t u = 0u; u < fine_n; ++u) {
        adj_offsets[u] = static_cast<uint32_t>(total_fine_edges);
        total_fine_edges += adj_list[u].size();
    }
    adj_offsets[fine_n] = static_cast<uint32_t>(total_fine_edges);
    adj_neighbors.resize(total_fine_edges);
    adj_costs.resize(total_fine_edges);
    adj_flags.resize(total_fine_edges);
    adj_payload.resize(total_fine_edges);

    for (uint32_t u = 0u; u < fine_n; ++u) {
        uint32_t dst = adj_offsets[u];
        for (const auto& ed : adj_list[u]) {
            adj_neighbors[dst] = ed.v;
            adj_costs[dst] = ed.cost;
            adj_flags[dst] = ed.flags;
            adj_payload[dst] = ed.payload;
            ++dst;
        }
    }

    build_spatial_index_and_components();

    // Prune tiny unreachable rooftop/rock islands (< 48 nodes and not main_component_id)
    // so both fine graph and macro graph stay lean, connected, and fast (< 100ms cache load)!
    {
        std::vector<uint32_t> remap(fine_n, kInvalidNode);
        uint32_t kept_n = 0u;
        for (uint32_t u = 0u; u < fine_n; ++u) {
            if (component_id[u] == main_component_id) {
                remap[u] = kept_n++;
            }
        }
        if (kept_n > 0u && kept_n < fine_n) {
            std::vector<float> nx(kept_n), ny(kept_n), nz(kept_n), nclr(kept_n);
            std::vector<uint8_t> nfl(kept_n);
            std::vector<int32_t> ngx(kept_n), ngz(kept_n);
            std::vector<uint32_t> noff(kept_n + 1u, 0u);
            std::vector<uint32_t> nnbr;
            std::vector<float> ncst;
            std::vector<uint8_t> nflg;
            std::vector<uint32_t> npay;
            nnbr.reserve(total_fine_edges);
            ncst.reserve(total_fine_edges);
            nflg.reserve(total_fine_edges);
            npay.reserve(total_fine_edges);
            for (uint32_t u = 0u; u < fine_n; ++u) {
                const uint32_t nu = remap[u];
                if (nu == kInvalidNode) continue;
                nx[nu] = node_x[u];
                ny[nu] = node_y[u];
                nz[nu] = node_z[u];
                nfl[nu] = node_flags[u];
                nclr[nu] = node_clearance_m[u];
                ngx[nu] = node_gx[u];
                ngz[nu] = node_gz[u];
                noff[nu] = static_cast<uint32_t>(nnbr.size());
                for (uint32_t e = adj_offsets[u]; e < adj_offsets[u + 1u]; ++e) {
                    const uint32_t nv = remap[adj_neighbors[e]];
                    if (nv == kInvalidNode) continue;
                    nnbr.push_back(nv);
                    ncst.push_back(adj_costs[e]);
                    nflg.push_back(adj_flags[e]);
                    npay.push_back(adj_payload[e]);
                }
            }
            noff[kept_n] = static_cast<uint32_t>(nnbr.size());
            node_x.swap(nx);
            node_y.swap(ny);
            node_z.swap(nz);
            node_flags.swap(nfl);
            node_clearance_m.swap(nclr);
            node_gx.swap(ngx);
            node_gz.swap(ngz);
            adj_offsets.swap(noff);
            adj_neighbors.swap(nnbr);
            adj_costs.swap(ncst);
            adj_flags.swap(nflg);
            adj_payload.swap(npay);
            build_spatial_index_and_components();
        }
    }
    const uint32_t kept_fine_n = num_nodes();

    // Step 3.5: Compute exact geometric wall-free interior flags (0x04 = 3x3 clear, 0x08 = 5x5 clear)
    // and strip the temporary 0x80 nudged bit. Nodes within 2.5m of destructible barricades stay 0.
    {
        auto oct_of = [](int ox, int oz) -> int {
            if (ox == -1 && oz == -1) return 0;
            if (ox ==  0 && oz == -1) return 1;
            if (ox ==  1 && oz == -1) return 2;
            if (ox == -1 && oz ==  0) return 3;
            if (ox ==  1 && oz ==  0) return 4;
            if (ox == -1 && oz ==  1) return 5;
            if (ox ==  0 && oz ==  1) return 6;
            if (ox ==  1 && oz ==  1) return 7;
            return -1;
        };
        auto has_flat_walk_edge = [&](uint32_t a, uint32_t b) -> bool {
            const uint32_t e0 = adj_offsets[a];
            const uint32_t e1 = adj_offsets[a + 1u];
            for (uint32_t e = e0; e < e1; ++e) {
                if (adj_neighbors[e] == b &&
                    (adj_flags[e] & (NAV_EDGE_VAULT | NAV_EDGE_BREACH)) == 0u &&
                    std::abs(node_y[b] - node_y[a]) <= 0.25f) {
                    return true;
                }
            }
            return false;
        };

        std::vector<uint8_t> inner_3x3(kept_fine_n, 0u);
        std::vector<uint8_t> nudged_arr(kept_fine_n, 0u);
        std::vector<uint8_t> near_bar_arr(kept_fine_n, 0u);
        std::vector<uint32_t> oct_nbrs(static_cast<size_t>(kept_fine_n) * 8u, kInvalidNode);
        for (uint32_t u = 0u; u < kept_fine_n; ++u) {
            const bool nudged = (node_flags[u] & 0x80u) != 0u;
            node_flags[u] &= static_cast<uint8_t>(~0x80u);
            if (nudged) nudged_arr[u] = 1u;

            bool near_bar = false;
            for (const auto& bar : barricades) {
                const float bdx = node_x[u] - bar.center.x;
                const float bdz = node_z[u] - bar.center.z;
                if (bdx * bdx + bdz * bdz <= 2.6f * 2.6f && std::abs(node_y[u] - bar.center.y) <= 2.6f) {
                    near_bar = true;
                    break;
                }
            }
            if (near_bar) {
                near_bar_arr[u] = 1u;
                continue;
            }
            if (nudged) continue;

            uint8_t mask = 0u;
            uint32_t* onbr = &oct_nbrs[static_cast<size_t>(u) * 8u];
            const uint32_t e0 = adj_offsets[u];
            const uint32_t e1 = adj_offsets[u + 1u];
            for (uint32_t e = e0; e < e1; ++e) {
                if ((adj_flags[e] & (NAV_EDGE_VAULT | NAV_EDGE_BREACH)) != 0u) continue;
                const uint32_t v = adj_neighbors[e];
                if (v >= kept_fine_n) continue;
                if (std::abs(node_y[v] - node_y[u]) > 0.25f) continue;
                const int ox = node_gx[v] - node_gx[u];
                const int oz = node_gz[v] - node_gz[u];
                const int oct = oct_of(ox, oz);
                if (oct >= 0) {
                    mask |= static_cast<uint8_t>(1u << oct);
                    onbr[oct] = v;
                }
            }
            if (mask == 0xFFu) {
                // Verify all 4 corner squares around u are closed NAV_EDGE_WALK quads (prevents tiny gap pillars)
                if (has_flat_walk_edge(onbr[1], onbr[0]) && has_flat_walk_edge(onbr[1], onbr[2]) &&
                    has_flat_walk_edge(onbr[3], onbr[0]) && has_flat_walk_edge(onbr[3], onbr[5]) &&
                    has_flat_walk_edge(onbr[4], onbr[2]) && has_flat_walk_edge(onbr[4], onbr[7]) &&
                    has_flat_walk_edge(onbr[6], onbr[5]) && has_flat_walk_edge(onbr[6], onbr[7])) {
                    inner_3x3[u] = 1u;
                }
            }
        }
        for (uint32_t u = 0u; u < kept_fine_n; ++u) {
            if (!inner_3x3[u]) continue;
            node_flags[u] |= 0x04u;
            const uint32_t* onbr = &oct_nbrs[static_cast<size_t>(u) * 8u];
            bool all_5x5 = true;
            for (int k = 0; k < 8; ++k) {
                const uint32_t v = onbr[k];
                if (v >= kept_fine_n || !inner_3x3[v] || std::abs(node_y[v] - node_y[u]) > 0.25f) {
                    all_5x5 = false;
                    break;
                }
            }
            if (all_5x5) {
                node_flags[u] |= 0x08u;
            }
        }
        // Parallel fallback: remaining nodes get 0x04u (0.62m), 0x20u (0.54m), 0x10u (0.46m), or 0x40u (0.40m)
        // (intact barricades are already active in collider_, so only destroyed barricades relax clearance)
        std::atomic<uint32_t> next_clr_u{ 0u };
        auto fallback_clear_worker = [&]() {
            constexpr uint32_t kClrChunk = 256u;
            for (;;) {
                const uint32_t ub = next_clr_u.fetch_add(kClrChunk, std::memory_order_relaxed);
                if (ub >= kept_fine_n) break;
                const uint32_t ue = std::min(kept_fine_n, ub + kClrChunk);
                for (uint32_t u = ub; u < ue; ++u) {
                    if ((node_flags[u] & 0x04u) != 0u || nudged_arr[u] != 0u) continue;
                    const float ux = node_x[u];
                    const float uy = node_y[u];
                    const float uz = node_z[u];
                    Vec3 p46{ ux, uy, uz };
                    if (!collider.ResolveCircleXZ(p46, 0.46f, 1.72f)) {
                        Vec3 p62{ ux, uy, uz };
                        if (!collider.ResolveCircleXZ(p62, 0.62f, 1.72f)) {
                            node_flags[u] |= 0x04u;
                        } else {
                            Vec3 p54{ ux, uy, uz };
                            if (!collider.ResolveCircleXZ(p54, 0.54f, 1.72f)) {
                                node_flags[u] |= 0x20u;
                            } else {
                                node_flags[u] |= 0x10u;
                            }
                        }
                    } else {
                        Vec3 p40{ ux, uy, uz };
                        if (!collider.ResolveCircleXZ(p40, 0.40f, 1.72f)) {
                            node_flags[u] |= 0x40u;
                        }
                    }
                }
            }
        };
        if (hw_threads <= 1u) {
            fallback_clear_worker();
        } else {
            std::vector<std::thread> cw;
            cw.reserve(hw_threads);
            for (unsigned int t = 0u; t < hw_threads; ++t) {
                cw.emplace_back(fallback_clear_worker);
            }
            for (auto& w : cw) w.join();
        }
    }

    for (uint32_t u = 0u; swims && u < kept_fine_n; ++u) if (in_water(u)) node_flags[u] |= kNavSwims;

    // Step 4: Build connected hierarchical macro graph (~2.7-3.6m in core Metro, coarser in outer park/street, <= 4,000 nodes)
    std::shared_ptr<RuntimeNavGraph> mg;
    std::vector<uint32_t> f2m(kept_fine_n, kInvalidNode);
    std::vector<uint32_t> m2f;

    for (int iter = 0; iter < 16; ++iter) {
        const int core_group = 6 + iter;         // 2.70m -> 3.15m -> ... inside underground/interior Metro
        const int outer_group = 18 + iter * 4;   // 8.10m -> 9.90m -> ... on open outdoor Park/Street
        std::fill(f2m.begin(), f2m.end(), kInvalidNode);
        m2f.clear();

        auto tile_coords = [&](uint32_t u, int& out_mgx, int& out_mgz, int& out_tier) {
            const TcPlace& l = source.lies;
            const float fb_x = -node_x[u] + l.middle_x;
            const float fb_z = node_z[u] + l.middle_z;
            const bool fine = ((node_flags[u] & 2u) != 0u) ||
                (fb_x >= l.close_x0 && fb_x <= l.close_x1 && fb_z >= l.close_z0 && fb_z <= l.close_z1 && node_y[u] < l.close_below);
            out_tier = fine ? 0 : 1;
            const int g = fine ? core_group : outer_group;
            out_mgx = node_gx[u] / g;
            out_mgz = node_gz[u] / g;
        };

        std::unordered_map<uint64_t, std::vector<uint32_t>> tile_buckets;
        tile_buckets.reserve(4096u);
        for (uint32_t u = 0u; u < kept_fine_n; ++u) {
            int mgx = 0, mgz = 0, tier = 0;
            tile_coords(u, mgx, mgz, tier);
            const uint64_t tkey = (static_cast<uint64_t>(tier) << 60) |
                                  (static_cast<uint64_t>(static_cast<uint32_t>(mgz)) << 30) |
                                  static_cast<uint32_t>(mgx);
            tile_buckets[tkey].push_back(u);
        }

        std::vector<uint32_t> local_q;
        local_q.reserve(128);
        uint32_t macro_count = 0u;

        std::vector<uint64_t> sorted_keys;
        sorted_keys.reserve(tile_buckets.size());
        for (const auto& kv : tile_buckets) sorted_keys.push_back(kv.first);
        std::sort(sorted_keys.begin(), sorted_keys.end());

        for (uint64_t tkey : sorted_keys) {
            const auto& nodes_in_tile = tile_buckets[tkey];
            const int tier0 = static_cast<int>(tkey >> 60);
            const int mgz0 = static_cast<int>((tkey >> 30) & 0x3FFFFFFFULL);
            const int mgx0 = static_cast<int>(tkey & 0x3FFFFFFFULL);

            for (uint32_t seed : nodes_in_tile) {
                if (f2m[seed] != kInvalidNode) continue;
                const uint32_t m_id = macro_count++;
                f2m[seed] = m_id;
                local_q.clear();
                local_q.push_back(seed);
                size_t qh = 0u;
                while (qh < local_q.size()) {
                    const uint32_t u = local_q[qh++];
                    const uint32_t e0 = adj_offsets[u];
                    const uint32_t e1 = adj_offsets[u + 1u];
                    for (uint32_t e = e0; e < e1; ++e) {
                        const uint32_t v = adj_neighbors[e];
                        if (v >= kept_fine_n || f2m[v] != kInvalidNode) continue;
                        int vgx = 0, vgz = 0, vtier = 0;
                        tile_coords(v, vgx, vgz, vtier);
                        if (vtier != tier0 || vgx != mgx0 || vgz != mgz0) continue;
                        if (std::abs(node_y[v] - node_y[seed]) > 1.85f) continue;
                        f2m[v] = m_id;
                        local_q.push_back(v);
                    }
                }
                double sx = 0.0, sy = 0.0, sz = 0.0;
                for (uint32_t u : local_q) {
                    sx += node_x[u];
                    sy += node_y[u];
                    sz += node_z[u];
                }
                const float cx = static_cast<float>(sx / static_cast<double>(local_q.size()));
                const float cy = static_cast<float>(sy / static_cast<double>(local_q.size()));
                const float cz = static_cast<float>(sz / static_cast<double>(local_q.size()));
                uint32_t rep = local_q[0];
                float best_d2 = 1e30f;
                for (uint32_t u : local_q) {
                    const float dx = node_x[u] - cx;
                    const float dy = node_y[u] - cy;
                    const float dz = node_z[u] - cz;
                    const float d2 = dx * dx + 2.0f * dy * dy + dz * dz;
                    if (d2 < best_d2) {
                        best_d2 = d2;
                        rep = u;
                    }
                }
                m2f.push_back(rep);
            }
        }

        if (macro_count <= 4000u || iter == 15) {
            mg = std::make_shared<RuntimeNavGraph>();
            mg->is_subway_multilayer = true;
            mg->node_x.resize(macro_count);
            mg->node_y.resize(macro_count);
            mg->node_z.resize(macro_count);
            mg->node_flags.resize(macro_count);
            mg->node_clearance_m.resize(macro_count);
            for (uint32_t m = 0u; m < macro_count; ++m) {
                const uint32_t fn = m2f[m];
                mg->node_x[m] = node_x[fn];
                mg->node_y[m] = node_y[fn];
                mg->node_z[m] = node_z[fn];
                mg->node_flags[m] = node_flags[fn];
                mg->node_clearance_m[m] = node_clearance_m[fn];
            }

            struct MacroArc {
                uint32_t v = 0u;
                float cost = 0.0f;
                uint8_t flags = NAV_EDGE_WALK;
                uint32_t payload = 0u;
            };
            std::vector<std::vector<MacroArc>> m_adj(macro_count);
            auto edge_priority = [](uint8_t f) -> int {
                if ((f & (NAV_EDGE_WALK | NAV_EDGE_STAIRS)) != 0u) return 0;
                if ((f & NAV_EDGE_VAULT) != 0u) return 1;
                return 2;
            };

            for (uint32_t u = 0u; u < kept_fine_n; ++u) {
                const uint32_t mu = f2m[u];
                if (mu >= macro_count) continue;
                const uint32_t e0 = adj_offsets[u];
                const uint32_t e1 = adj_offsets[u + 1u];
                for (uint32_t e = e0; e < e1; ++e) {
                    const uint32_t v = adj_neighbors[e];
                    if (v >= kept_fine_n) continue;
                    const uint32_t mv = f2m[v];
                    if (mv >= macro_count || mu == mv) continue;

                    const uint8_t ef = adj_flags[e];
                    const uint32_t ep = adj_payload[e];
                    const float dx = mg->node_x[mv] - mg->node_x[mu];
                    const float dy = mg->node_y[mv] - mg->node_y[mu];
                    const float dz = mg->node_z[mv] - mg->node_z[mu];
                    const float mcost = std::max(0.25f, std::sqrt(dx * dx + dy * dy + dz * dz));

                    bool found = false;
                    for (auto& ex : m_adj[mu]) {
                        if (ex.v == mv) {
                            found = true;
                            const int p_new = edge_priority(ef);
                            const int p_old = edge_priority(ex.flags);
                            if (p_new < p_old || (p_new == p_old && adj_costs[e] < ex.cost)) {
                                ex.flags = ef;
                                ex.payload = ep;
                                ex.cost = mcost;
                            }
                            break;
                        }
                    }
                    if (!found) {
                        m_adj[mu].push_back({ mv, mcost, ef, ep });
                    }
                }
            }

            mg->adj_offsets.assign(static_cast<size_t>(macro_count) + 1u, 0u);
            size_t m_total_e = 0u;
            for (uint32_t m = 0u; m < macro_count; ++m) {
                mg->adj_offsets[m] = static_cast<uint32_t>(m_total_e);
                m_total_e += m_adj[m].size();
            }
            mg->adj_offsets[macro_count] = static_cast<uint32_t>(m_total_e);
            mg->adj_neighbors.resize(m_total_e);
            mg->adj_costs.resize(m_total_e);
            mg->adj_flags.resize(m_total_e);
            mg->adj_payload.resize(m_total_e);
            for (uint32_t m = 0u; m < macro_count; ++m) {
                uint32_t dst = mg->adj_offsets[m];
                for (const auto& ed : m_adj[m]) {
                    mg->adj_neighbors[dst] = ed.v;
                    mg->adj_costs[dst] = ed.cost;
                    mg->adj_flags[dst] = ed.flags;
                    mg->adj_payload[dst] = ed.payload;
                    ++dst;
                }
            }
            mg->placement_cleared.assign(source.placements, 0u);
            mg->build_spatial_index_and_components();
            break;
        }
    }

    fine_to_macro = std::move(f2m);
    macro_to_fine = std::move(m2f);
    macro_graph = std::move(mg);

    save_subway_nav_cache(cache_path, geom_hash, *this);
    return valid() && has_macro_graph();
}

// How far one sees on average, looking around in a circle, decides. One look for all the nodes of a step and a half.
void RuntimeNavGraph::FindSmallRooms(const StaticCollider& walls) {
    LoadClock::Part clock("small rooms", 20.0);
    constexpr float kCell = 1.35f, kStorey = 1.5f, kEye = 1.4f, kFar = 40.0f, kSmall = 9.0f;
    constexpr uint32_t kLooks = 16u;
    const uint32_t n = num_nodes();
    std::unordered_map<uint64_t, uint32_t> cells;
    std::vector<uint32_t> cell_of(n), first;
    cells.reserve(n / 6u + 1u);
    const auto part = [](float v, float size) { return static_cast<uint64_t>(static_cast<int64_t>(std::floor(v / size)) + 65536) & 0x1FFFFFull; };
    for (uint32_t u = 0u; u < n; ++u) {
        const auto [it, fresh] = cells.try_emplace(part(node_x[u], kCell) << 42u | part(node_y[u], kStorey) << 21u | part(node_z[u], kCell), static_cast<uint32_t>(first.size()));
        if (fresh) first.push_back(u);
        cell_of[u] = it->second;
    }
    std::vector<uint8_t> small(first.size(), 0u);
    std::atomic<size_t> next{ 0u };
    const auto work = [&]() {
        constexpr size_t kBatch = 256u;
        for (size_t from = next.fetch_add(kBatch); from < first.size(); from = next.fetch_add(kBatch)) {
            for (size_t c = from; c < std::min(first.size(), from + kBatch); ++c) {
                const Vec3 eye{ node_x[first[c]], node_y[first[c]] + kEye, node_z[first[c]] };
                float sum = 0.0f;
                for (uint32_t k = 0u; k < kLooks && sum < kSmall * static_cast<float>(kLooks); ++k) {
                    const float a = (static_cast<float>(k) + 0.5f) * (2.0f * kPi / static_cast<float>(kLooks));
                    float t = 1.0f;
                    Vec3 normal{};
                    if (!walls.RaycastSegment(eye, eye + Vec3{ std::sin(a), 0.0f, std::cos(a) } * kFar, t, normal)) t = 1.0f;
                    sum += t * kFar;
                }
                small[c] = sum < kSmall * static_cast<float>(kLooks) ? 1u : 0u;
            }
        }
    };
    std::vector<std::thread> pool;
    for (uint32_t t = 1u; t < std::clamp(std::thread::hardware_concurrency(), 1u, 16u); ++t) pool.emplace_back(work);
    work();
    for (std::thread& t : pool) t.join();
    node_shut_in.resize(n);
    for (uint32_t u = 0u; u < n; ++u) node_shut_in[u] = small[cell_of[u]];
}

} // namespace turncoat::sim

// Part of static_collider.cpp.
// TC's rocks are hollow, and their bodies are many small pieces with gaps between them where the drawn stone is closed. Somebody
// who gets in through one sees out and nobody sees him. For soldiers alone the drawn faces fill these gaps. Returns whether there
// were any.
bool StaticCollider::close_hollow_rocks(const LoadedLevel& level) {
    const TerrainData& ground = level.terrain;
    if (!ground.valid() || !ground.lowest_floor) return false;
    constexpr float kCell = 0.2f, kNear = 0.4f; // m: a body this near to the drawn face closes it
    struct Column { // over the middle of a cell
        float ground = 0.0f, face = 1e9f; // the first drawn face above the ground
        uint32_t rock = 0u, first_index = 0u;
        bool from_inside = false;         // it faces upwards: whoever is below it sees its back
    };
    std::unordered_map<uint64_t, Column> columns;
    const auto key = [](int x, int z) { return (static_cast<uint64_t>(static_cast<uint32_t>(x)) << 32) | static_cast<uint32_t>(z); };
    const auto middle = [](int i) { return (static_cast<float>(i) + 0.5f) * kCell; };
    const auto corner = [&](uint32_t rock, uint32_t index) {
        const StaticPlacement& s = level.static_placements[rock];
        const LoadedMesh& mesh = level.meshes[static_cast<size_t>(s.mesh_id)];
        return s.transform.transform_point(mesh.vertices[mesh.indices[index]].pos);
    };
    for (uint32_t pi = 0u; pi < level.static_placements.size(); ++pi) {
        const StaticPlacement& s = level.static_placements[pi];
        if (s.collider_only || s.passable || s.mesh_id < 0 || static_cast<size_t>(s.mesh_id) >= level.meshes.size()) continue;
        if (to_lower_ascii(s.template_name + s.mesh_path).find("rock_") == std::string::npos) continue;
        const LoadedMesh& mesh = level.meshes[static_cast<size_t>(s.mesh_id)];
        for (const SubMesh& part : mesh.submeshes) {
            if (part.alpha_test || part.alpha_blend || part.leaves || part.is_decal_overlay || part.is_collision_proxy) continue;
            const size_t end = std::min<size_t>(mesh.indices.size(), static_cast<size_t>(part.index_offset) + part.index_count);
            for (uint32_t k = part.index_offset; k + 2u < end; k += 3u) {
                const Vec3 a = corner(pi, k), b = corner(pi, k + 1u), c = corner(pi, k + 2u);
                const float area = (b.x - a.x) * (c.z - a.z) - (b.z - a.z) * (c.x - a.x);
                if (std::abs(area) < 1e-5f) continue;
                const Vec3 normal = mesh.vertices[mesh.indices[k]].normal + mesh.vertices[mesh.indices[k + 1u]].normal + mesh.vertices[mesh.indices[k + 2u]].normal;
                const bool up = s.transform.transform_dir(normal).y > 0.0f;
                const auto from = [](float p, float q, float r) { return static_cast<int>(std::ceil(std::min({ p, q, r }) / kCell - 0.5f)); };
                const auto to = [](float p, float q, float r) { return static_cast<int>(std::floor(std::max({ p, q, r }) / kCell - 0.5f)); };
                for (int z = from(a.z, b.z, c.z); z <= to(a.z, b.z, c.z); ++z) {
                    for (int x = from(a.x, b.x, c.x); x <= to(a.x, b.x, c.x); ++x) {
                        const float px = middle(x) - a.x, pz = middle(z) - a.z;
                        const float u = (px * (c.z - a.z) - pz * (c.x - a.x)) / area, v = ((b.x - a.x) * pz - (b.z - a.z) * px) / area;
                        if (u < 0.0f || v < 0.0f || u + v > 1.0f) continue;
                        const auto [it, fresh] = columns.try_emplace(key(x, z));
                        Column& at = it->second;
                        if (fresh) at.ground = ground.is_open_at(middle(x), middle(z)) ? 1e8f : sample_terrain_exact_local(ground, middle(x), middle(z));
                        const float y = a.y + (b.y - a.y) * u + (c.y - a.y) * v;
                        if (y > at.ground + 0.05f && y < at.face) at = { at.ground, y, pi, k, up };
                    }
                }
            }
        }
    }
    // Looked at on all cores; what is found gets sorted, so the order does not matter
    std::vector<const std::pair<const uint64_t, Column>*> all;
    all.reserve(columns.size());
    for (const auto& one : columns) if (one.second.from_inside && one.second.face <= one.second.ground + 40.0f) all.push_back(&one);
    constexpr size_t kAtOnce = 512u;
    std::mutex adding;
    const auto look = [&](auto& found, auto&& at_column) {
        OnAllCores((all.size() + kAtOnce - 1u) / kAtOnce, [&](size_t part) {
            std::remove_reference_t<decltype(found)> own;
            for (size_t i = part * kAtOnce; i < std::min(all.size(), (part + 1u) * kAtOnce); ++i) at_column(all[i]->first, all[i]->second, own);
            const std::lock_guard<std::mutex> lock(adding);
            found.insert(found.end(), own.begin(), own.end());
        });
    };
    std::vector<std::pair<uint32_t, uint32_t>> open; // rock, its triangle
    look(open, [&](uint64_t k, const Column& at, auto& found) {
        const float x = middle(static_cast<int32_t>(static_cast<uint32_t>(k >> 32))), z = middle(static_cast<int32_t>(static_cast<uint32_t>(k)));
        float t = 0.0f;
        Vec3 n{};
        if (!RaycastSegment({ x, at.face + kNear, z }, { x, at.face - kNear, z }, t, n)) found.push_back({ at.rock, at.first_index });
    });
    // Where the drawn stone ends above the ground, an upright face from the ground up to its rim
    struct Rim { uint64_t at; Vec3 p, q; float low, high; uint32_t rock; };
    std::vector<Rim> rims;
    look(rims, [&](uint64_t k, const Column& at, auto& found) {
        if (at.face - at.ground < 0.45f) return;
        const int x = static_cast<int32_t>(static_cast<uint32_t>(k >> 32)), z = static_cast<int32_t>(static_cast<uint32_t>(k));
        for (const auto& [dx, dz] : { std::pair{ 1, 0 }, std::pair{ -1, 0 }, std::pair{ 0, 1 }, std::pair{ 0, -1 } }) {
            const auto beside = columns.find(key(x + dx, z + dz));
            if (beside != columns.end() && beside->second.from_inside) continue;
            const Vec3 out{ static_cast<float>(dx), 0.0f, static_cast<float>(dz) }, along{ out.z, 0.0f, -out.x };
            const Vec3 mid{ middle(x), 0.0f, middle(z) }, edge = mid + out * (0.5f * kCell), far_out = mid + out * 0.4f;
            const float high = std::min(at.face, at.ground + 2.0f);
            bool shut = true;
            for (float y = at.ground + 0.15f; y < high && shut; y += 0.2f) {
                float t = 0.0f;
                Vec3 n{};
                shut = RaycastSegment({ far_out.x, y, far_out.z }, { mid.x - out.x * 0.3f, y, mid.z - out.z * 0.3f }, t, n);
            }
            if (!shut) found.push_back({ k, edge - along * (0.5f * kCell), edge + along * (0.5f * kCell), at.ground - 0.3f, high, at.rock });
        }
    });
    std::sort(rims.begin(), rims.end(), [](const Rim& l, const Rim& r) { return std::tie(l.at, l.p.x, l.p.z, l.q.x, l.q.z) < std::tie(r.at, r.p.x, r.p.z, r.q.x, r.q.z); });
    std::sort(open.begin(), open.end());
    open.erase(std::unique(open.begin(), open.end()), open.end());
    for (const auto& [rock, index] : open) add_soldier_face(corner(rock, index), corner(rock, index + 1u), corner(rock, index + 2u), rock);
    for (const Rim& r : rims) {
        const Vec3 a{ r.p.x, r.low, r.p.z }, b{ r.q.x, r.low, r.q.z }, c{ r.q.x, r.high, r.q.z }, d{ r.p.x, r.high, r.p.z };
        add_soldier_face(a, b, c, r.rock);
        add_soldier_face(a, c, d, r.rock);
    }
    return !open.empty() || !rims.empty();
}

// One face of a thing that holds soldiers and lets everything else pass; its upper side counts, however it is wound
void StaticCollider::add_soldier_face(Vec3 a, Vec3 b, Vec3 c, uint32_t placement) {
    Vec3 n = cross(b - a, c - a);
    const float area2 = length(n);
    if (area2 < 2e-4f) return;
    n = n * (1.0f / area2);
    if (n.y < 0.0f) {
        std::swap(b, c);
        n = n * -1.0f;
    }
    const auto fill = [&](auto t) {
        t.v0 = a;
        t.v1 = b;
        t.v2 = c;
        t.min_x = std::min({ a.x, b.x, c.x });
        t.max_x = std::max({ a.x, b.x, c.x });
        t.min_y = std::min({ a.y, b.y, c.y });
        t.max_y = std::max({ a.y, b.y, c.y });
        t.min_z = std::min({ a.z, b.z, c.z });
        t.max_z = std::max({ a.z, b.z, c.z });
        t.placement_idx = placement;
        t.piece = kNoMeshPiece;
        t.soldiers_only = 1u;
        return t;
    };
    if (n.y >= 0.48f) {
        walkable_tris_.push_back(fill(WalkableTri{}));
    } else {
        CarrierWallTri t = fill(CarrierWallTri{});
        t.normal = n;
        carrier_wall_tris_.push_back(t);
    }
}

    // People in the ray-traced scene: their shadows, the dark patch under their feet, their mirror images on wet floors. See person_parts.h
    struct PersonShape {
        struct Part { uint32_t bone, blas, lut; };
        std::vector<Part> parts;
    };
    static constexpr uint8_t kRayPeople = 0x10u;     // instance mask, see B3ShadowsAoCS
    ShadowLevel shadow_level = ShadowsAt(Quality::Ultra);
    std::vector<PersonShape> person_shapes;          // by soldier variant
    struct NearPerson { float d2; const Mat4* bones; uint32_t bone_count; Vec3 pos; float yaw; int32_t variant; };
    std::vector<NearPerson> near_people;

    void LoadPersonShapes(ID3D12GraphicsCommandList4* cmd, std::vector<ComPtr<ID3D12Resource>>& staging, const LoadedLevel& level) {
        person_shapes.assign(soldier_variant_meshes.size(), {});
        if (!ctx.Caps().supports_dxr11) return;
        constexpr size_t kEnough = 5000u * 3u;       // indices: nobody counts the pouches of a shadow
        for (size_t v = 0u; v < person_shapes.size() && v < level.soldier_variant_meshes.size(); ++v) {
            const LoadedMesh& m = level.soldier_variant_meshes[v];
            const GpuMesh& g = soldier_variant_meshes[v];
            if (!m.valid() || !g.valid() || !m.skinning_valid()) continue;
            const std::vector<MeshVertex>* vertices = &m.vertices;
            const std::vector<uint32_t>* indices = &m.indices;
            const std::vector<SkinVertexData>* skin = &m.skin_vertices;
            const std::vector<SubMesh>* subs = &m.submeshes;
            const Dx12Buffer* vb = &g.vb;
            for (size_t l = 0u; l < m.extra_lods.size() && l < 3u && indices->size() > kEnough; ++l) {
                const MeshLodLevel& lod = m.extra_lods[l];
                if (!lod.valid() || !lod.skinning_valid() || !g.extra_lods[l].valid()) continue;
                vertices = &lod.vertices;
                indices = &lod.indices;
                skin = &lod.skin_vertices;
                subs = &lod.submeshes;
                vb = &g.extra_lods[l].vb;
            }
            // Only what is solid: no goggles, no muzzle flash
            std::vector<uint32_t> solid;
            std::vector<Vec3> colors;
            solid.reserve(indices->size());
            for (const SubMesh& s : *subs) {
                if (s.is_collision_proxy || s.alpha_blend || s.is_optic_glass || s.is_decal_overlay) continue;
                Vec3 c = v * 2u < person_shapes.size() ? Vec3{ 0.22f, 0.20f, 0.15f } : Vec3{ 0.13f, 0.14f, 0.09f };
                if (s.mean_color.x >= 0.0f) c = s.mean_color;
                else if (const size_t t = static_cast<size_t>(std::max(s.diffuse_tex_id, 0)); s.diffuse_tex_id >= 0 && t < level_tex_avg_valid.size() && level_tex_avg_valid[t]) c = level_tex_avg_linear[t];
                for (uint32_t k = s.index_offset; k + 2u < s.index_offset + s.index_count && k + 2u < indices->size(); k += 3u) {
                    if ((*vertices)[(*indices)[k]].tangent.w > 6.5f) continue; // the muzzle flash, see SoldierVS
                    solid.insert(solid.end(), { (*indices)[k], (*indices)[k + 1u], (*indices)[k + 2u] });
                    colors.push_back(c);
                }
            }
            const std::vector<PersonPart> parts = CutIntoParts(*vertices, solid, *skin);
            std::vector<uint32_t> together;
            for (const PersonPart& p : parts) together.insert(together.end(), p.indices.begin(), p.indices.end());
            Dx12Buffer ib;
            if (together.empty() ||
                !CreateDefaultBufferWithData(ctx.Device(), cmd, staging, together.data(), together.size() * sizeof(uint32_t),
                                             D3D12_RESOURCE_STATE_INDEX_BUFFER | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, ib)) continue;
            uint32_t first = 0u;
            for (const PersonPart& p : parts) {
                RtMeshSource src{};
                src.vb_va = vb->gpu_va;
                src.vertex_count = vb->count;
                src.vertex_stride = sizeof(MeshVertex);
                src.ib_va = ib.gpu_va;
                src.index_count = static_cast<uint32_t>(together.size());
                RtGeometryRange range{};
                range.index_offset = first;
                range.index_count = static_cast<uint32_t>(p.indices.size());
                range.opaque = true;
                src.geometries.push_back(range);
                first += range.index_count;
                Vec3 mean{};
                for (const uint32_t t : p.from) mean += colors[t];
                mean = mean * (1.0f / static_cast<float>(std::max<size_t>(p.from.size(), 1u)));
                const uint32_t lut = static_cast<uint32_t>(rt_mat_lut_cpu.size());
                const uint32_t blas = rt_scene.BuildBlas(ctx.Device(), cmd, staging, src);
                if (blas == UINT32_MAX) continue;
                RtMaterialLutEntry e{};
                e.albedo_rough = { clamp_val(mean.x, 0.02f, 0.9f), clamp_val(mean.y, 0.02f, 0.9f), clamp_val(mean.z, 0.02f, 0.9f), 0.85f };
                rt_mat_lut_cpu.push_back(e);
                person_shapes[v].parts.push_back({ p.bone, blas, lut });
            }
            staging.push_back(ib.resource); // read once, by the building of the shapes
        }
    }

    // `to_sun` = zero when the sun shines nowhere
    void PlacePeople(const RenderFrameData& f, const Frustum6Planes& frustum, const Vec3& to_sun, Refilled<RtInstanceDesc>& out) {
        near_people.clear();
        const size_t bones = f.skin_palettes.size();
        const auto variant_ok = [&](int32_t v) { return v >= 0 && static_cast<size_t>(v) < person_shapes.size() && !person_shapes[static_cast<size_t>(v)].parts.empty(); };
        // the shadow of a man on level ground
        const float falls = to_sun.y > 0.05f ? std::min(1.8f / to_sun.y, 8.0f) : 0.0f;
        const auto look_at = [&](const Vec3& pos, float yaw, int32_t v, uint32_t at, uint32_t n) {
            if (!variant_ok(v) || at == UINT32_MAX || n == 0u || static_cast<size_t>(at) + n > bones) return;
            const Vec3 middle = pos + Vec3{ 0.0f, 0.9f, 0.0f };
            const float d2 = distance_sq(middle, f.camera_pos);
            if (d2 > shadow_level.people_range * shadow_level.people_range) return;
            if (d2 > 12.0f * 12.0f && !TestSphereInFrustum(frustum, middle, 1.35f) &&
                (falls <= 0.0f || !TestSphereInFrustum(frustum, middle - to_sun * (falls * 0.5f), 1.0f + falls * 0.5f))) return;
            near_people.push_back({ d2, f.skin_palettes.data() + at, n, pos, yaw, v });
        };
        const size_t count = std::min({ f.soldiers.size(), f.soldier_variant_indices.size(), f.soldier_palette_offsets.size(), f.soldier_palette_counts.size() });
        for (size_t i = 0u; i < count; ++i) {
            look_at(f.soldiers[i].pos, f.soldiers[i].yaw, static_cast<int32_t>(f.soldier_variant_indices[i]), f.soldier_palette_offsets[i], f.soldier_palette_counts[i]);
        }
        if (f.player_downed_3p) look_at(f.player_downed_pos, f.player_downed_yaw, f.player_downed_variant, f.player_downed_palette_offset, f.player_downed_palette_count);
        if (const size_t most = shadow_level.people_most; near_people.size() > most) {
            std::nth_element(near_people.begin(), near_people.begin() + static_cast<std::ptrdiff_t>(most), near_people.end(), [](const NearPerson& a, const NearPerson& b) { return a.d2 < b.d2; });
            near_people.resize(most);
        }
        for (const NearPerson& p : near_people) {
            const GpuMesh& mesh = soldier_variant_meshes[static_cast<size_t>(p.variant)];
            const Mat4 stands = Mat4::rotation_y(p.yaw) * Mat4::translation(p.pos);
            const Mat4 after = mesh.has_skin_post_xform ? mesh.skin_post_xform * stands : stands;
            for (const PersonShape::Part& part : person_shapes[static_cast<size_t>(p.variant)].parts) {
                if (part.bone >= p.bone_count) continue;
                Mat4 m = mesh.needs_palette_mirror_x ? ConjugateMirrorX(p.bones[part.bone]) : p.bones[part.bone];
                if (mesh.has_skin_post_xform) m = mesh.skin_inv_post_xform * m;
                RtInstanceDesc& r = out.emplace_back();
                r.blas_index = part.blas;
                r.instance_id = part.lut;
                r.mask = kRayPeople;
                r.world = m * after;
            }
        }
    }

    // What the soldiers carry on TC maps, see carried_draws.h: one mesh for all of it, plus acceleration structures of
    // the first two levels of detail for the things of soldiers close by.
    struct CarriedRt { uint32_t blas = UINT32_MAX, lut = 0u; };
    std::shared_ptr<const CarriedSet> carried_set;
    std::shared_ptr<HeldGpu> carried_gpu;
    std::vector<std::shared_ptr<HeldGpu>> coat_gpu;      // of RenderFrameData::coats
    std::vector<std::array<CarriedRt, 2>> carried_rt;    // by mesh
    CarriedDraws carried;

    void LoadCarried(ID3D12GraphicsCommandList4* cmd, std::vector<ComPtr<ID3D12Resource>>& staging, const LoadedLevel& level) {
        carried_set = level.tc_carried;
        carried_gpu = carried_set ? HeldOnGpu(carried_set->all) : nullptr;
        carried_rt.clear();
        if (!carried_gpu) return;
        GpuMesh& mesh = carried_gpu->parts[HeldModel::Always];
        for (GpuSubMesh& s : mesh.submeshes) {
            if (s.material_class == MaterialClass::Clearcoat) continue; // lenses
            // Painted, not bare: with the class of bare metal the traced reflections make mirrors of them
            if (s.material_class == MaterialClass::BareMetal) {
                s.material_class = MaterialClass::CarcMatte;
                s.roughness_scale = 0.85f;
                s.metallic_scale = 0.18f;
            }
            s.roughness = 0.54f;
            s.metallic = 0.20f;
        }
        if (!ctx.Caps().supports_dxr11) return;
        carried_rt.resize(carried_set->shapes.size());
        for (size_t i = 0u; i < carried_rt.size(); ++i) {
            const CarriedSet::Shape& shape = carried_set->shapes[i];
            if (shape.radius < CarriedDraws::kBigRadius) continue;
            for (size_t l = 0u; l < 2u; ++l) {
                const CarriedSet::Level& lv = shape.level[l];
                if (l == 1u && lv.first_sub == shape.level[0].first_sub) { carried_rt[i][1] = carried_rt[i][0]; continue; }
                RtMeshSource src{};
                src.vb_va = mesh.vb.gpu_va;
                src.vertex_count = mesh.vb.count;
                src.vertex_stride = sizeof(MeshVertex);
                src.ib_va = mesh.ib.gpu_va;
                src.index_count = mesh.ib.count;
                src.opaque = true;
                const uint32_t lut = static_cast<uint32_t>(rt_mat_lut_cpu.size());
                for (uint32_t s = lv.first_sub; s < lv.first_sub + lv.subs && s < mesh.submeshes.size(); ++s) {
                    RtGeometryRange g{};
                    g.index_offset = mesh.submeshes[s].index_offset;
                    g.index_count = mesh.submeshes[s].index_count;
                    g.opaque = true;
                    src.geometries.push_back(g);
                    RtMaterialLutEntry e{};
                    e.albedo_rough = { 0.07f, 0.07f, 0.075f, 0.54f };
                    e.emissive_flags = { 0.0f, 0.0f, 0.0f, 0.20f };
                    rt_mat_lut_cpu.push_back(e);
                }
                if (!src.geometries.empty()) carried_rt[i][l] = { rt_scene.BuildBlas(ctx.Device(), cmd, staging, src), lut };
            }
        }
    }

    // False = nobody carries any of it, the soldiers get the guns of the old kits.
    bool BuildCarried(const RenderFrameData& frame, const Frustum6Planes& frustum, const SoldierInstance* own, float fov_y_rad, float viewport_h) {
        carried.seen.clear();
        carried.near_by.clear();
        if (!carried_gpu || (frame.carried.empty() && frame.things.empty())) return false;
        coat_gpu.clear();
        for (const auto& c : frame.coats) coat_gpu.push_back(HeldOnGpu(c));
        carried.Build(frame, *carried_set, frustum, own, fov_y_rad, viewport_h, false, !carried_rt.empty() && shadows_enabled);
        return !frame.carried.empty();
    }

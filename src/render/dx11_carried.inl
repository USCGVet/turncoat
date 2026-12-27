    // What the soldiers carry on TC maps, see carried_draws.h. All of it is one mesh with one set of textures; a draw
    // call picks a part of it, so the state changes only with the material.
    std::shared_ptr<const CarriedSet> carried_set;
    std::shared_ptr<HeldGpu> carried_gpu;
    std::vector<std::shared_ptr<HeldGpu>> coat_gpu;     // of RenderFrameData::coats
    CarriedDraws carried;
    std::vector<StaticInstanceGPU> carried_instances;
    ComPtr<ID3D11Buffer> carried_inst_vb;
    uint32_t carried_inst_cap = 0u;

    void LoadCarried(const LoadedLevel& level) {
        carried_set = level.tc_carried;
        carried_gpu = carried_set ? HeldOnGpu(carried_set->all) : nullptr;
    }

    // False = nobody carries any of it, the soldiers get the guns of the old kits.
    bool BuildCarried(const RenderFrameData& frame, const Frustum6Planes& frustum, const SoldierInstance* own, float fov_y_rad, float viewport_h) {
        carried.seen.clear();
        carried.shadow.clear();
        if (!carried_gpu || (frame.carried.empty() && frame.things.empty())) return false;
        const bool armed = !frame.carried.empty();
        coat_gpu.clear();
        for (const auto& c : frame.coats) coat_gpu.push_back(HeldOnGpu(c));
        carried.Build(frame, *carried_set, frustum, own, fov_y_rad, viewport_h, true, false);
        const uint32_t n = static_cast<uint32_t>(carried.instances.size());
        if (n == 0u) return armed;
        if (n > carried_inst_cap) {
            D3D11_BUFFER_DESC bd{};
            bd.ByteWidth = (n + n / 2u + 256u) * static_cast<UINT>(sizeof(StaticInstanceGPU));
            bd.Usage = D3D11_USAGE_DYNAMIC;
            bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
            bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
            carried_inst_vb.Reset();
            carried_inst_cap = 0u;
            if (FAILED(device->CreateBuffer(&bd, nullptr, &carried_inst_vb))) { carried.seen.clear(); carried.shadow.clear(); return armed; }
            carried_inst_cap = n + n / 2u + 256u;
        }
        D3D11_MAPPED_SUBRESOURCE m{};
        if (FAILED(ctx->Map(carried_inst_vb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) return armed;
        auto* dst = static_cast<StaticInstanceGPU*>(m.pData);
        for (uint32_t i = 0u; i < n; ++i) dst[i] = MakeStaticInstance(carried.instances[i].world, { 1.0f + carried.instances[i].warm, 1.0f, 1.0f, -1.0f }); // see TcGunPS
        ctx->Unmap(carried_inst_vb.Get(), 0);
        return armed;
    }

    void DrawCarried(bool shadow) {
        const auto& batches = shadow ? carried.shadow : carried.seen;
        if (batches.empty() || !carried_gpu || !carried_inst_vb) return;
        const GpuMesh& mesh = carried_gpu->parts[HeldModel::Always];
        if (!mesh.valid()) return;
        ctx->IASetInputLayout(static_layout.Get());
        ctx->VSSetShader(shadow ? static_shadow_vs.Get() : static_vs.Get(), nullptr, 0);
        ctx->PSSetShader(shadow ? static_shadow_ps.Get() : static_ps.Get(), nullptr, 0);
        ID3D11Buffer* vbs[3] = { mesh.vb.Get(), carried_inst_vb.Get(), dummy_skin_vb.Get() };
        const UINT strides[3] = { sizeof(MeshVertex), sizeof(StaticInstanceGPU), 0u };
        const UINT offsets[3] = { 0u, 0u, 0u };
        ctx->IASetVertexBuffers(0, 3, vbs, strides, offsets);
        ctx->IASetIndexBuffer(mesh.ib.Get(), DXGI_FORMAT_R32_UINT, 0);
        UseTexturesOf(carried_gpu.get());
        struct Material { Vec4 tint, extra, flags, extra2; } last{};
        bool have = false, two_sided = false;
        int32_t tex[3] = { INT32_MIN, INT32_MIN, INT32_MIN };
        const HeldPaint* painted = nullptr;
        if (shadow) {
            UpdateObjectCB(Mat4::identity(), { 1.0f, 1.0f, 1.0f, 1.0f }, 0.30f, 0.68f, 0.0f, 7.0f);
            ID3D11ShaderResourceView* white = white_srv.Get();
            ctx->PSSetShaderResources(0, 1, &white);
        }
        for (const CarriedDraws::Batch& b : batches) {
            for (uint32_t i = b.first_sub; i < b.first_sub + b.subs && i < mesh.submeshes.size(); ++i) {
                const GpuSubMesh& sm = mesh.submeshes[i];
                const HeldPaint* paint = shadow ? nullptr : PaintOf(sm);
                if (const HeldGpu* coat = paint && b.coat >= 0 ? coat_gpu[static_cast<size_t>(b.coat)].get() : nullptr) {
                    if (const int32_t own = CarriedDraws::CoatPaint(*carried_set, coat->model.lock().get(), i); own >= 0) paint = &coat->paints[static_cast<size_t>(own)];
                }
                if (paint) {
                    if (!painted) UpdateObjectCB(Mat4::identity(), { 1.0f, 1.0f, 1.0f, 1.0f }, 0.30f, 0.68f, 0.0f, 6.0f);
                    if (paint != painted) BindPaint(*paint);
                    painted = paint;
                    have = false;
                    ctx->RSSetState(sm.double_sided ? rs_no_cull.Get() : rs_cull_back.Get());
                } else if (!shadow) {
                    if (painted) {
                        ctx->PSSetShader(static_ps.Get(), nullptr, 0);
                        for (int32_t& t : tex) t = INT32_MIN;
                    }
                    painted = nullptr;
                    Material m{};
                    m.tint = sm.base_color;
                    BuildSubMeshPbrParams(sm, m.extra, m.flags, &m.extra2);
                    m.extra2.x = m.extra2.y = 0.0f;
                    if (!have || std::memcmp(&m, &last, sizeof(m)) != 0) {
                        UpdateObjectCB(Mat4::identity(), m.tint, 0.30f, 0.68f, 0.0f, 7.0f, m.extra, m.flags, m.extra2);
                        last = m;
                    }
                    if (tex[0] != sm.diffuse_tex_id || tex[1] != sm.normal_tex_id) {
                        ID3D11ShaderResourceView* srv[2] = { GetTexOrWhite(sm.diffuse_tex_id), sm.normal_tex_id >= 0 ? GetTexOrWhite(sm.normal_tex_id) : flat_normal_srv.Get() };
                        ctx->PSSetShaderResources(0, 2, srv);
                    }
                    if (tex[2] != sm.specular_tex_id) {
                        ID3D11ShaderResourceView* srv[2] = { neutral_detail_srv.Get(), GetTexOrNeutralSpec(sm.specular_tex_id) };
                        ctx->PSSetShaderResources(3, 2, srv);
                    }
                    tex[0] = sm.diffuse_tex_id;
                    tex[1] = sm.normal_tex_id;
                    tex[2] = sm.specular_tex_id;
                    if (!have || two_sided != sm.double_sided) ctx->RSSetState(sm.double_sided ? rs_no_cull.Get() : rs_cull_back.Get());
                    two_sided = sm.double_sided;
                    have = true;
                }
                ctx->DrawIndexedInstanced(sm.index_count, b.count, sm.index_offset, 0, b.first);
            }
        }
        if (painted) ctx->PSSetShader(static_ps.Get(), nullptr, 0);
        UseTexturesOf(nullptr);
    }

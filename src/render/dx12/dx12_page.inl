    void BuildHud(const RenderFrameData& frame) { hud_cpu.BuildFrameGeometry(width, height, frame, hud_geom); }
    // The HUD and the menus, once they are built, over the finished picture, whose back buffer is a render target
    void DrawHud(ID3D12GraphicsCommandList4* cmd, FrameContext& fc, uint32_t bb_idx) {
        const D3D12_VIEWPORT vp{ 0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height), 0.0f, 1.0f };
        const D3D12_RECT sc{ 0, 0, static_cast<LONG>(width), static_cast<LONG>(height) };
        hud_tc_atlas.Sync(ctx.Device(), cmd, descs, fc, hud_cpu.TcAtlas());
        hud_tc_map.Sync(ctx.Device(), cmd, descs, fc, hud_cpu.TcMap());
        if (!hud_geom.vertices.empty() && !hud_geom.batches.empty()) {
            UploadAllocation hva = fc.AllocUpload(hud_geom.vertices.size() * sizeof(HudVertex), 16u);
            if (hva.cpu_ptr) {
                std::memcpy(hva.cpu_ptr, hud_geom.vertices.data(), hud_geom.vertices.size() * sizeof(HudVertex));
                D3D12_CPU_DESCRIPTOR_HANDLE bb_rtv = ctx.BackBufferRtv(bb_idx);
                cmd->OMSetRenderTargets(1, &bb_rtv, FALSE, nullptr);
                cmd->RSSetViewports(1, &vp);
                cmd->RSSetScissorRects(1, &sc);
                cmd->SetPipelineState(pso_hud.Get());
                cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                D3D12_VERTEX_BUFFER_VIEW vbv{ hva.gpu_va, static_cast<UINT>(hva.size), sizeof(HudVertex) };
                cmd->IASetVertexBuffers(0, 1, &vbv);

                for (const auto& batch : hud_geom.batches) {
                    DrawPushData hpush{};
                    if (batch.texture == HudTextureKind::Minimap) {
                        if (!hud_minimap_tex.valid()) continue;
                        hpush.p0 = hud_minimap_tex.srv_index;
                    } else if (batch.texture == HudTextureKind::UiAtlas && hud_ui_atlas_tex.valid()) {
                        hpush.p0 = hud_ui_atlas_tex.srv_index;
                    } else if (batch.texture == HudTextureKind::TcAtlas || batch.texture == HudTextureKind::TcMap) {
                        const Dx12HudTexture& t = batch.texture == HudTextureKind::TcAtlas ? hud_tc_atlas : hud_tc_map;
                        if (!t.valid()) continue;
                        hpush.p0 = t.tex.srv_index;
                    } else {
                        if (!hud_font_tex.valid()) continue;
                        hpush.p0 = hud_font_tex.srv_index;
                    }
                    hpush.p1 = static_cast<uint32_t>(SamplerSlot::LinearClamp);
                    hpush.f0 = { 1.0f / static_cast<float>(width), 1.0f / static_cast<float>(height), 0.0f, 0.0f };
                    cmd->SetGraphicsRoot32BitConstants(2, 16, &hpush, 0);
                    cmd->DrawInstanced(batch.vertex_count, 1, batch.first_vertex, 0);
                }
            }
        }
    }

    // A picture without a world: the loading screen, which goes on while the level behind it is exchanged. Touches nothing of the level.
    void DrawPage(const RenderFrameData& frame) {
        uint32_t bb_idx = 0;
        FrameContext& fc = ctx.BeginFrame(bb_idx);
        for (uint32_t d : fc.retired_bindless_descriptors) {
            if (d != kInvalidDescriptor) descs.FreeBindless(d);
        }
        fc.retired_bindless_descriptors.clear();
        auto* cmd = ctx.FrameCmdList();
        last_presented_bb = bb_idx;
        taa_reset_pending = true;

        D3D12_RESOURCE_BARRIER b{};
        b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition = { ctx.BackBuffer(bb_idx), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET };
        cmd->ResourceBarrier(1, &b);
        const float ground[4] = { 0.035f, 0.055f, 0.085f, 1.0f };
        cmd->ClearRenderTargetView(ctx.BackBufferRtv(bb_idx), ground, 0, nullptr);
        descs.BindHeaps(cmd);
        cmd->SetGraphicsRootSignature(root_sig.Get());
        BuildHud(frame);
        DrawHud(cmd, fc, bb_idx);
        std::swap(b.Transition.StateBefore, b.Transition.StateAfter);
        cmd->ResourceBarrier(1, &b);
        ctx.ExecuteAndPresent(cmd, vsync);
    }

    // The thing in the player's hands on TC maps (core/tc_held_model.h). It brings its own textures instead of the
    // level's and is copied to the graphics card on the thread that loaded it, so picking up another gun costs no frame.
    struct HeldPaint {
        ComPtr<ID3D11Buffer> numbers;                               // GunPaintGpu; null = this piece has no paint of TC
        std::array<ID3D11ShaderResourceView*, 5> pictures{};        // colour, bumps, pattern, specular, scratches
    };
    struct HeldGpu {
        uint64_t serial = 0u;
        std::weak_ptr<const HeldModel> model;
        std::array<GpuMesh, HeldModel::PartCount> parts;
        std::vector<ComPtr<ID3D11ShaderResourceView>> textures;
        std::vector<TextureFormat> formats;
        std::vector<HeldPaint> paints;                              // GpuSubMesh::paint
    };
    const HeldGpu* draw_held = nullptr;                             // see UseTexturesOf
    std::mutex held_mtx;
    std::vector<std::shared_ptr<HeldGpu>> held_gpu;
    std::shared_ptr<HeldGpu> held_now;                  // of the picture being drawn

    std::shared_ptr<HeldGpu> HeldOnGpu(const std::shared_ptr<const HeldModel>& m) {
        if (!m) return nullptr;
        {
            std::lock_guard<std::mutex> lk(held_mtx);
            for (const auto& h : held_gpu) if (h->serial == m->serial) return h;
        }
        auto g = std::make_shared<HeldGpu>();
        g->serial = m->serial;
        g->model = m;
        std::vector<uint8_t> alpha;
        for (const TextureData& t : m->textures) {
            g->textures.push_back(UploadTextureData(t));
            g->formats.push_back(t.format);
            alpha.push_back(ProbeTextureHasAlpha(t) ? 1u : 0u);
        }
        for (const GunPaint& p : m->paints) {
            HeldPaint& h = g->paints.emplace_back();
            if (p.kind == GunPaint::None) continue;
            const GunPaintGpu numbers = PackGunPaint(p);
            const D3D11_BUFFER_DESC bd{ sizeof(numbers), D3D11_USAGE_IMMUTABLE, D3D11_BIND_CONSTANT_BUFFER, 0u, 0u, 0u };
            const D3D11_SUBRESOURCE_DATA init{ &numbers, 0u, 0u };
            device->CreateBuffer(&bd, &init, &h.numbers);
            const int32_t ids[5] = { p.diffuse, p.normal, p.camo, p.specular, p.scratches };
            for (size_t i = 0; i < h.pictures.size(); ++i) h.pictures[i] = ids[i] >= 0 ? g->textures[static_cast<size_t>(ids[i])].Get() : white_srv.Get();
        }
        mesh_upload_alpha = &alpha;
        for (size_t p = 0; p < g->parts.size(); ++p) {
            if (m->parts[p].valid()) g->parts[p] = UploadLoadedMesh(m->parts[p]);
            // Colours of materials without a texture are linear in TC, this renderer multiplies them in before it linearizes
            for (GpuSubMesh& s : g->parts[p].submeshes) {
                if (s.paint >= 0 && !g->paints[static_cast<size_t>(s.paint)].numbers) s.paint = -1;
                if (s.paint >= 0 || s.material_class == MaterialClass::SightMark || s.is_optic_glass) continue;
                for (float* c : { &s.base_color.x, &s.base_color.y, &s.base_color.z }) *c = std::pow(clamp_val(*c, 0.0f, 1.0f), 1.0f / 2.2f);
            }
        }
        mesh_upload_alpha = nullptr;
        std::lock_guard<std::mutex> lk(held_mtx);
        std::erase_if(held_gpu, [](const auto& h) { return h->model.expired(); });
        held_gpu.push_back(g);
        return g;
    }

    // Submeshes drawn from here on take their textures from this item; null = from the level again.
    void UseTexturesOf(const HeldGpu* h) {
        draw_textures = h ? &h->textures : &level_textures;
        draw_formats = h ? &h->formats : &level_tex_formats;
        draw_held = h;
    }

    // Null = drawn with the general shader
    const HeldPaint* PaintOf(const GpuSubMesh& s) const {
        return draw_held && s.paint >= 0 && tc.Active() ? &draw_held->paints[static_cast<size_t>(s.paint)] : nullptr;
    }

    void BindPaint(const HeldPaint& p) {
        ctx->PSSetShader(tc_gun_ps.Get(), nullptr, 0);
        ctx->PSSetConstantBuffers(7, 1, p.numbers.GetAddressOf());
        ctx->PSSetShaderResources(0, 2, &p.pictures[0]);
        ctx->PSSetShaderResources(3, 2, &p.pictures[2]);
        ctx->PSSetShaderResources(89, 1, &p.pictures[4]);
    }

    void ComputeHeldItemPose(const RenderFrameData& frame, float aspect) {
        const float rate = clamp_val(frame.dt_sec * 14.0f, 0.0f, 1.0f);
        const float target = frame.hud.ads_active ? 1.0f : 0.0f;
        ads_blend = frame.dt_sec > 0.0f ? lerp(ads_blend, target, rate) : target;
        fp_pose.fp_active_anchors = frame.held_model->anchors;
        fp_pose.vm_proj = Mat4::perspective_lh(deg_to_rad(frame.held_fov_deg), aspect, 0.015f, 20.0f);
        fp_pose.vm_vp = frame.camera_view * fp_pose.vm_proj;
        fp_pose.active = true;
    }

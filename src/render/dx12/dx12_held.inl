    // The thing in the player's hands on TC maps (core/tc_held_model.h). It brings its own textures instead of the
    // level's and is copied to the graphics card on the thread that loaded it, so picking up another gun costs no frame.
    struct HeldGpu {
        uint64_t serial = 0u;
        std::weak_ptr<const HeldModel> model;
        std::array<GpuMesh, HeldModel::PartCount> parts;
        std::vector<Dx12Texture> textures;
        Dx12Buffer paints;                              // GunPaintGpu
        uint32_t frames_unused = 0u;
    };
    // While a mesh of such an item is copied, its texture numbers refer to these.
    struct MeshTextureSet {
        const std::vector<Dx12Texture>* textures = nullptr;
        std::vector<TextureFormat> formats;
        std::vector<bool> has_alpha;
    };
    static inline thread_local const MeshTextureSet* mesh_upload_set = nullptr;
    std::mutex held_mtx;
    std::vector<std::shared_ptr<HeldGpu>> held_gpu;
    std::shared_ptr<HeldGpu> held_now;                  // of the picture being drawn

    std::shared_ptr<HeldGpu> HeldOnGpu(const std::shared_ptr<const HeldModel>& m) {
        if (!m) return nullptr;
        {
            std::lock_guard<std::mutex> lk(held_mtx);
            for (const auto& h : held_gpu) if (h->serial == m->serial) return h;
        }
        const Dx12LevelUpload::Apart apart;     // it may stay longer than the level
        ComPtr<ID3D12CommandAllocator> alloc;
        ComPtr<ID3D12GraphicsCommandList4> list;
        ComPtr<ID3D12Fence> fence;
        if (FAILED(ctx.Device()->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&alloc))) ||
            FAILED(ctx.Device()->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc.Get(), nullptr, IID_PPV_ARGS(&list))) ||
            FAILED(ctx.Device()->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)))) return nullptr;
        std::vector<ComPtr<ID3D12Resource>> staging;
        auto g = std::make_shared<HeldGpu>();
        g->serial = m->serial;
        g->model = m;
        g->textures.resize(m->textures.size());
        MeshTextureSet set;
        set.textures = &g->textures;
        for (size_t i = 0; i < m->textures.size(); ++i) {
            const TextureData& t = m->textures[i];
            set.formats.push_back(t.format);
            bool alpha = false, avg_ok = false;
            Vec3 avg{};
            if (t.valid()) {
                ProbeTextureAlphaAndAvgColor(t, alpha, avg, avg_ok);
                CreateTexture2DFromTextureData(ctx.Device(), list.Get(), descs, staging, t, g->textures[i]);
            }
            set.has_alpha.push_back(alpha);
        }
        mesh_upload_set = &set;
        for (size_t p = 0; p < g->parts.size(); ++p) {
            if (m->parts[p].valid()) UploadGpuMesh(list.Get(), staging, m->parts[p], false, 2u, g->parts[p]);
        }
        mesh_upload_set = nullptr;
        std::vector<GunPaintGpu> rows;
        for (const GunPaint& p : m->paints) {
            GunPaintGpu& r = rows.emplace_back(PackGunPaint(p));
            const auto srv = [&](int32_t id) { // a shader may only name textures that exist
                const int32_t t = id >= 0 ? id : p.diffuse;
                return t >= 0 && g->textures[static_cast<size_t>(t)].valid() ? g->textures[static_cast<size_t>(t)].srv_index : 0u;
            };
            r.diffuse = srv(p.diffuse);
            r.specular = srv(p.specular);
            r.camo = srv(p.camo);
            r.scratches = srv(p.scratches);
            r.normal = srv(p.normal);
        }
        const bool painted = !rows.empty() && CreateStructuredBufferWithData(ctx.Device(), list.Get(), descs, staging, rows.data(),
                                                                             static_cast<uint32_t>(rows.size()), sizeof(GunPaintGpu), g->paints);
        for (GpuMesh& part : g->parts) {
            for (GpuSubMesh& s : part.submeshes) {
                if (!painted || s.paint < 0 || rows[static_cast<size_t>(s.paint)].kind == GunPaint::None) s.paint = -1;
                s.paint_table = g->paints.srv_index;
            }
        }
        list->Close();
        ID3D12CommandList* lists[] = { list.Get() };
        ctx.DirectQueue()->ExecuteCommandLists(1, lists);
        ctx.DirectQueue()->Signal(fence.Get(), 1u);
        if (fence->GetCompletedValue() < 1u) fence->SetEventOnCompletion(1u, nullptr); // returns when the copies are done
        std::lock_guard<std::mutex> lk(held_mtx);
        held_gpu.push_back(g);
        return g;
    }

    // Once per picture: things nobody holds any more go when the graphics card has finished the pictures that show them.
    void DropUnusedHeldItems(bool all = false) {
        std::lock_guard<std::mutex> lk(held_mtx);
        std::erase_if(held_gpu, [&](const std::shared_ptr<HeldGpu>& h) {
            h->frames_unused = h->model.expired() ? h->frames_unused + 1u : 0u;
            if (!all && h->frames_unused <= kFrameCount + 1u) return false;
            for (GpuMesh& p : h->parts) p.Release(descs);
            for (Dx12Texture& t : h->textures) t.Release(descs);
            h->paints.Release(descs);
            return true;
        });
    }

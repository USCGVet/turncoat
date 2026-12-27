    // How people are painted on TC maps, see render/tc_people_hlsl.h and LoadedLevel::people_paints
    struct WornPaint {
        PeoplePaint::Kind kind = PeoplePaint::None;
        float cover = 1.0f;                                                     // goggles: how much they hide of what is behind
        ComPtr<ID3D11Buffer> rows;                                              // WearGpu by uniform
        std::array<ID3D11ShaderResourceView*, PeoplePaint::PictureCount> pictures{};
    };
    std::vector<WornPaint> worn;
    std::array<ComPtr<ID3D11ShaderResourceView>, 2> worn_stacks;                // patterns and masks: soldiers in all uniforms are drawn at once
    int32_t worn_arms[2][4] = {};                                               // LoadedLevel::fp_arms_paints
    ComPtr<ID3D11PixelShader> person_ps, dressed_ps;
    ComPtr<ID3D11VertexShader> dressed_vs;

    // All pictures of a stack have one size and format. Smaller ones are laid side by side (the answer says how often), of larger
    // ones the finest level stays out; every block of 4 x 4 pixels is taken over as it is.
    static bool StackPicture(const TextureData& t, uint32_t size, bool bc3, std::vector<std::vector<uint8_t>>& levels, float& times) {
        const bool from_bc3 = t.format == TextureFormat::BC3;
        if (!t.valid() || t.width != t.height || (!from_bc3 && t.format != TextureFormat::BC1)) return false;
        size_t first = 0u;
        while (first < t.mips.size() && t.mips[first].width > size) ++first;
        if (first == t.mips.size() || t.mips[first].width == 0u || size % t.mips[first].width != 0u) return false;
        times = static_cast<float>(size / t.mips[first].width);
        const size_t in = from_bc3 ? 16u : 8u, out = bc3 ? 16u : 8u;
        for (size_t l = 0u; l < levels.size(); ++l) {
            const TextureMip& m = t.mips[std::min(first + l, t.mips.size() - 1u)];
            const size_t mine = std::max<size_t>((size >> l) / 4u, 1u), its = std::max<size_t>(m.width / 4u, 1u);
            levels[l].resize(mine * mine * out);
            for (size_t y = 0u; y < mine; ++y) {
                for (size_t x = 0u; x < mine; ++x) {
                    const size_t at = m.data_offset + (y % its) * m.row_pitch + (x % its) * in;
                    if (at + in > t.data.size()) return false;
                    uint8_t* to = levels[l].data() + (y * mine + x) * out;
                    const uint8_t* color = t.data.data() + at + (from_bc3 ? 8u : 0u);
                    if (bc3) {
                        static constexpr uint8_t kSolid[8] = { 255u, 255u };
                        std::memcpy(to, from_bc3 ? t.data.data() + at : kSolid, 8u);
                        std::memcpy(to + 8u, color, 8u);
                        continue;
                    }
                    uint16_t c[2];
                    uint32_t which;
                    std::memcpy(c, color, 4u);
                    std::memcpy(&which, color + 4u, 4u);
                    if (from_bc3 && c[0] <= c[1]) { // the other order means something else in BC1
                        std::swap(c[0], c[1]);
                        which = c[0] == c[1] ? 0u : which ^ 0x55555555u;
                    }
                    std::memcpy(to, c, 4u);
                    std::memcpy(to + 4u, &which, 4u);
                }
            }
        }
        return true;
    }

    // Where the pictures ended up: slice and how often they lie side by side in it
    struct Slice { uint32_t at = 0u; float times = 1.0f; bool there = false; };
    ComPtr<ID3D11ShaderResourceView> StackPictures(const LoadedLevel& level, uint32_t size, bool bc3, std::unordered_map<int32_t, Slice>& slices) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width = d.Height = size;
        d.MipLevels = static_cast<UINT>(std::bit_width(size)) - 2u; // down to one block
        d.Format = bc3 ? DXGI_FORMAT_BC3_UNORM : DXGI_FORMAT_BC1_UNORM;
        d.SampleDesc.Count = 1;
        d.Usage = D3D11_USAGE_IMMUTABLE;
        d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        std::vector<std::vector<std::vector<uint8_t>>> data;
        for (auto& [id, s] : slices) {
            std::vector<std::vector<uint8_t>> levels(d.MipLevels);
            if (!StackPicture(level.textures[static_cast<size_t>(id)], size, bc3, levels, s.times)) continue;
            s.at = static_cast<uint32_t>(data.size());
            s.there = true;
            data.push_back(std::move(levels));
        }
        std::vector<D3D11_SUBRESOURCE_DATA> init;
        for (const auto& levels : data) {
            for (size_t l = 0u; l < levels.size(); ++l) init.push_back({ levels[l].data(), std::max(size >> l, 4u) / 4u * (bc3 ? 16u : 8u), 0u });
        }
        d.ArraySize = static_cast<UINT>(data.size());
        ComPtr<ID3D11Texture2D> tex;
        ComPtr<ID3D11ShaderResourceView> srv;
        if (data.empty() || FAILED(device->CreateTexture2D(&d, init.data(), &tex)) || FAILED(device->CreateShaderResourceView(tex.Get(), nullptr, &srv))) {
            for (auto& [id, s] : slices) s.there = false;
        }
        return srv;
    }

    void LoadPeople(const LoadedLevel& level) {
        worn.clear();
        std::memcpy(worn_arms, level.fp_arms_paints, sizeof(worn_arms));
        std::unordered_map<int32_t, Slice> patterns, masks;
        for (const PeoplePaint& p : level.people_paints) {
            for (const PeoplePaint::Uniform& u : p.uniforms) {
                if (u.pattern >= 0) patterns[u.pattern];
                if (u.mask >= 0) masks[u.mask];
            }
        }
        worn_stacks[0] = StackPictures(level, 512u, false, patterns);
        worn_stacks[1] = StackPictures(level, 256u, true, masks);
        const auto slice_of = [](const std::unordered_map<int32_t, Slice>& in, int32_t id) {
            const auto it = in.find(id);
            return it == in.end() ? Slice{} : it->second;
        };
        for (const PeoplePaint& p : level.people_paints) {
            WornPaint& w = worn.emplace_back();
            std::array<WearGpu, kUniformCount> rows;
            for (size_t u = 0u; u < kUniformCount; ++u) {
                rows[u] = PackWear(p, u);
                const Slice pattern = slice_of(patterns, p.uniforms[u].pattern), mask = slice_of(masks, p.uniforms[u].mask);
                rows[u].pattern = pattern.at;
                rows[u].mask = mask.at;
                if (!pattern.there) rows[u].flags &= ~(1u << (WearGpu::kThere + WearGpu::kPattern));
                if (!mask.there) rows[u].flags &= ~(1u << (WearGpu::kThere + WearGpu::kMask));
                rows[u].pattern_scale = 1.0f / pattern.times;
            }
            D3D11_BUFFER_DESC bd{};
            bd.ByteWidth = static_cast<UINT>(sizeof(rows));
            bd.Usage = D3D11_USAGE_IMMUTABLE;
            bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
            const D3D11_SUBRESOURCE_DATA init{ rows.data(), 0u, 0u };
            if (FAILED(device->CreateBuffer(&bd, &init, &w.rows))) continue;
            w.kind = p.kind;
            w.cover = GlassCover(p);
            for (size_t i = 0u; i < w.pictures.size(); ++i) w.pictures[i] = GetTexOrWhite(p.pictures[i]);
        }
    }

    bool PeopleDressed() const { return tc.Active() && !worn.empty(); }

    // False = nothing TC would draw, or not in this round: goggles come after what is behind them
    bool BindWorn(int32_t first, const GpuSubMesh& sm, bool glass) {
        const size_t at = static_cast<size_t>(first + sm.wear);
        if (first < 0 || sm.wear < 0 || at >= worn.size() || sm.index_count == 0u) return false;
        const WornPaint& w = worn[at];
        if (w.kind == PeoplePaint::None || (w.cover < 0.95f) != glass) return false;
        ctx->PSSetConstantBuffers(8, 1, w.rows.GetAddressOf());
        ctx->PSSetShaderResources(102, static_cast<UINT>(w.pictures.size()), w.pictures.data());
        return true;
    }

    template <class Draw> void DrawWorn(const std::vector<GpuSubMesh>& parts, int32_t first, Draw&& draw) {
        ID3D11ShaderResourceView* stacks[2] = { worn_stacks[0].Get(), worn_stacks[1].Get() };
        ctx->PSSetShaderResources(109, 2, stacks);
        ctx->RSSetState(rs_no_cull.Get());
        const float no_factor[4] = {};
        for (const bool glass : { false, true }) {
            for (const GpuSubMesh& sm : parts) {
                if (!BindWorn(first, sm, glass)) continue;
                if (glass) ctx->OMSetBlendState(bs_alpha.Get(), no_factor, 0xFFFFFFFF);
                draw(sm);
                if (glass) ctx->OMSetBlendState(bs_opaque.Get(), nullptr, 0xFFFFFFFF);
            }
        }
    }

    // People that are drawn one by one: the player's arms, who sits in a vehicle
    void DrawDressed(const SkinnedDrawBatchItem& sd) {
        ID3D11Buffer *vb = nullptr, *svb = nullptr, *ib = nullptr;
        uint32_t indices = 0u;
        const std::vector<GpuSubMesh>* parts = nullptr;
        bool skinned = false, translucent = false;
        sd.mesh->GetLodViews(0u, vb, svb, ib, indices, parts, skinned, translucent);
        if (!vb || !svb || !ib || !parts) return;
        ID3D11Buffer* vbs[3] = { vb, skinned_draw_inst_vb.Get(), svb };
        const UINT strides[3] = { sizeof(MeshVertex), sizeof(StaticInstanceGPU), sizeof(SkinVertexData) };
        const UINT offsets[3] = { 0u, sd.inst_index * static_cast<UINT>(sizeof(StaticInstanceGPU)), 0u };
        ctx->IASetVertexBuffers(0, 3, vbs, strides, offsets);
        ctx->IASetIndexBuffer(ib, DXGI_FORMAT_R32_UINT, 0);
        ComPtr<ID3D11VertexShader> usual_vs;
        ComPtr<ID3D11PixelShader> usual_ps;
        ctx->VSGetShader(&usual_vs, nullptr, nullptr);
        ctx->PSGetShader(&usual_ps, nullptr, nullptr);
        ctx->VSSetShader(dressed_vs.Get(), nullptr, 0);
        ctx->PSSetShader(dressed_ps.Get(), nullptr, 0);
        // the two last numbers: which uniform, and is it the player's own arm
        UpdateObjectCB(Mat4::identity(), { 1.0f, 1.0f, 1.0f, 1.0f }, 1.0f, 0.0f, 0.0f, 11.0f, {}, {},
                       { sd.is_1p_overlay ? 1.0f : 0.0f, 0.0f, 1.0f, static_cast<float>(sd.uniform) }, sd.palette_offset, sd.bone_count);
        DrawWorn(*parts, sd.first_wear, [&](const GpuSubMesh& sm) { ctx->DrawIndexedInstanced(sm.index_count, 1, sm.index_offset, 0, 0); });
        ctx->VSSetShader(usual_vs.Get(), nullptr, 0);
        ctx->PSSetShader(usual_ps.Get(), nullptr, 0);
        ++skin_stats.skinned_draw_calls;
        skin_stats.nonzero_skinned_vertices += sd.mesh->nonzero_skin_vertex_count;
    }

    // How people are painted on TC maps, see render/tc_people_hlsl.h and LoadedLevel::people_paints
    struct PeopleGpu {
        struct Paint { uint32_t kind = PeoplePaint::None; float cover = 1.0f; };
        std::vector<Paint> paints;
        Dx12Buffer rows;                    // WearGpu, one for every uniform of every paint
        int32_t arms[2][4] = {};            // LoadedLevel::fp_arms_paints
    } people;
    // Cloth and so on, goggles that let something through; + 2 * skinned
    std::array<ComPtr<ID3D12PipelineState>, 4> pso_person;
    std::array<ComPtr<ID3D12PipelineState>, 2> pso_dressed; // the same with StaticMeshVS: arms of the player, people in vehicles

    void DropPeople() {
        people.paints.clear();
        people.rows.Release(descs);
    }

    void LoadPeople(ID3D12GraphicsCommandList* cmd, std::vector<ComPtr<ID3D12Resource>>& staging, const LoadedLevel& level) {
        DropPeople();
        std::memcpy(people.arms, level.fp_arms_paints, sizeof(people.arms));
        std::vector<WearGpu> rows;
        rows.reserve(level.people_paints.size() * kUniformCount);
        for (const PeoplePaint& p : level.people_paints) {
            people.paints.push_back({ p.kind, GlassCover(p) });
            const uint32_t some = ResolveTexSrv(std::max(p.pictures[PeoplePaint::Color], 0)); // a shader may only name textures that exist
            const auto srv = [&](int32_t id) { const uint32_t s = ResolveTexSrv(id); return s != 0u ? s : some; };
            for (size_t u = 0u; u < kUniformCount; ++u) {
                WearGpu& r = rows.emplace_back(PackWear(p, u));
                r.pattern = srv(p.uniforms[u].pattern);
                r.mask = srv(p.uniforms[u].mask);
                for (size_t i = 0u; i < r.pictures.size(); ++i) r.pictures[i] = srv(p.pictures[i]);
            }
        }
        if (!rows.empty() && !CreateStructuredBufferWithData(ctx.Device(), cmd, descs, staging, rows.data(), static_cast<uint32_t>(rows.size()),
                                                             sizeof(WearGpu), people.rows)) people.paints.clear();
    }

    // Null = nothing TC would draw
    const PeopleGpu::Paint* PaintOfPerson(int32_t first, const GpuSubMesh& sm, uint32_t uniform, DrawPushData& push) const {
        const size_t at = static_cast<size_t>(first + sm.wear);
        if (first < 0 || sm.wear < 0 || at >= people.paints.size() || people.paints[at].kind == PeoplePaint::None) return nullptr;
        push.p3 = static_cast<uint32_t>(at * kUniformCount);
        push.f0 = { std::bit_cast<float>(people.paints[at].kind), std::bit_cast<float>(people.rows.srv_index), std::bit_cast<float>(uniform), 0.0f };
        return &people.paints[at];
    }

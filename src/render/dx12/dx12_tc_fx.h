#pragma once
// DX12 side of the TC effects: draws RenderFrameData::fx. The calls stand in the order of a frame.

#include "dx12_tc_look.h"

#include <array>
#include <functional>

namespace turncoat::render::dx12 {

class Dx12TcFx {
public:
    bool CreatePipelines(ID3D12Device* device, ID3D12RootSignature* root, const Dx12TcLook::Compile& compile);
    void LoadLevel(ID3D12Device* device, ID3D12GraphicsCommandList* cmd, Dx12DescriptorManager& descs,
                   std::vector<ComPtr<ID3D12Resource>>& staging, const LoadedLevel& level);
    void ReleaseLevel(Dx12DescriptorManager& descs);
    // Lets go of what outlives a level; the graphics card must be idle
    void Shutdown();

    // level_texture: index into LoadedLevel::textures -> shader descriptor, 0 = missing
    void BeginFrame(Dx12Context& ctx, Dx12DescriptorManager& descs, FrameContext& fc, uint32_t slot, const RenderFrameData& frame,
                    const std::function<uint32_t(int32_t)>& level_texture);
    bool Active() const { return active_; }
    bool HasMarks() const { return active_ && mark_count_ > 0u; }

    // Into the G-buffer, after the level and before soldiers; the depth buffer must be readable
    void DrawMarks(ID3D12GraphicsCommandList* cmd, uint32_t depth_srv);
    // Onto the lit picture; tags = the G-buffer's emissive picture
    void DrawShade(ID3D12GraphicsCommandList* cmd, uint32_t depth_srv, uint32_t tags_srv);
    void DrawParticles(ID3D12GraphicsCommandList* cmd, uint32_t depth_srv);

private:
    enum Table { Quads, Marks, Balls, People, TableCount };
    void Push(ID3D12GraphicsCommandList* cmd, uint32_t a, uint32_t b, uint32_t c, uint32_t d);

    ComPtr<ID3D12PipelineState> pso_quads_, pso_zero_, pso_marks_, pso_wet_, pso_shade_;
    Dx12Texture sheet_, normals_;
    std::array<std::array<uint32_t, TableCount>, kFrameCount> srv_ = [] {
        std::array<std::array<uint32_t, TableCount>, kFrameCount> a{};
        for (auto& f : a) f.fill(kInvalidDescriptor);
        return a;
    }();
    bool active_ = false;
    uint32_t slot_ = 0u;
    uint32_t quad_count_ = 0u, mark_count_ = 0u, person_count_ = 0u;
};

} // namespace turncoat::render::dx12

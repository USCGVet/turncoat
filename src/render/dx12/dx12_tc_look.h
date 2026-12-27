#pragma once
// DX12 side of the look of TC levels: textures, lamps and constants of TcLook, and the passes that use them.

#include "../tc_look.h"
#include "../tc_post.h"
#include "dx12_context.h"
#include "dx12_descriptors.h"
#include "dx12_resources.h"
#include "dx12_shaders.h"

#include <array>
#include <functional>

namespace turncoat::render::dx12 {

class Dx12TcLook final : public TcPostDevice {
public:
    using Compile = std::function<bool(const std::string& source, const char* entry, const char* profile, ShaderBytecode& out)>;
    bool CreatePipelines(ID3D12Device* device, ID3D12RootSignature* root, const Compile& compile);

    // Called while the level's meshes are uploaded, for every geometry of the ray tracing scene that has holes
    // (`geometry` = its line in the material table); texture = the one with the holes, kInvalidDescriptor = solid after all
    void AddCutout(const LoadedMesh& mesh, uint32_t index_offset, uint32_t index_count, uint32_t geometry, uint32_t texture);
    void LoadLevel(ID3D12Device* device, ID3D12GraphicsCommandList* cmd, Dx12DescriptorManager& descs,
                   std::vector<ComPtr<ID3D12Resource>>& staging, const LoadedLevel& level);
    void ReleaseLevel(Dx12DescriptorManager& descs);
    void ReleaseTargets(Dx12DescriptorManager& descs);
    // Lets go of what outlives a level; the graphics card must be idle
    void Shutdown();

    // Start of a frame: blends the look at the camera and uploads it. Constants() must be bound to b3 either way
    void BeginFrame(Dx12Context& ctx, Dx12DescriptorManager& descs, FrameContext& fc, uint32_t slot,
                    const RenderFrameData& frame, uint32_t width, uint32_t height);
    bool Active() const { return active_; }
    D3D12_GPU_VIRTUAL_ADDRESS Constants() const { return constants_va_; }

    struct Pictures {
        Dx12Texture* scene = nullptr;
        Dx12Texture* depth = nullptr;
        Dx12Texture* velocity = nullptr;
        Dx12Texture* output = nullptr;
    };
    void RunPost(ID3D12GraphicsCommandList* cmd, const Pictures& pictures, uint32_t width, uint32_t height);

    TcLook look;
    ComPtr<ID3D12PipelineState> pso_shadows_ao;
    ComPtr<ID3D12PipelineState> pso_shadows_ao_pairs; // ShadowLevel::shared_rays
    ComPtr<ID3D12PipelineState> pso_denoise;
    ComPtr<ID3D12PipelineState> pso_reflections;
    ComPtr<ID3D12PipelineState> pso_deferred;

    // TcPostDevice
    bool Target(int id, uint32_t w, uint32_t h, uint32_t dxgi_format) override;
    void Run(TcPostShader shader, std::initializer_list<int> in, std::initializer_list<int> out, const float (&k)[8], uint32_t w, uint32_t h) override;
    void ReadBack(int id) override;

private:
    Dx12Texture* Picture(int id);

    std::vector<Dx12Texture> textures_;
    Dx12Buffer instances_, lamp_cells_, lamp_indices_, cutouts_, cutout_corners_;
    std::vector<std::array<uint32_t, 2>> cutout_table_; // first triangle, texture
    std::vector<std::array<uint32_t, 3>> cutout_uvs_;   // the three corners of each triangle, two half floats each
    std::array<uint32_t, kFrameCount> lamp_srv_{ kInvalidDescriptor, kInvalidDescriptor, kInvalidDescriptor };
    std::array<uint32_t, kFrameCount> wall_srv_{ kInvalidDescriptor, kInvalidDescriptor, kInvalidDescriptor };
    std::array<ComPtr<ID3D12PipelineState>, kPostShaderCount> post_pso_;
    std::array<Dx12Texture, kOwnMax> targets_;
    std::array<ComPtr<ID3D12Resource>, kFrameCount> readback_;
    std::array<bool, kFrameCount> readback_filled_{};

    bool active_ = false;
    D3D12_GPU_VIRTUAL_ADDRESS constants_va_ = 0;
    // Only during a frame
    Dx12Context* ctx_ = nullptr;
    Dx12DescriptorManager* descs_ = nullptr;
    ID3D12GraphicsCommandList* cmd_ = nullptr;
    Pictures pictures_{};
    uint32_t slot_ = 0u;
};

} // namespace turncoat::render::dx12

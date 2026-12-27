#pragma once

#include "../../core/types.h"
#include "dx12_context.h"
#include "dx12_descriptors.h"
#include "dx12_resources.h"

#include <cstdint>
#include <span>
#include <vector>

namespace turncoat::render::dx12 {

struct BlasEntry {
    ComPtr<ID3D12Resource> blas_buffer;
    ComPtr<ID3D12Resource> refit_scratch; // only for shapes that move
    D3D12_GPU_VIRTUAL_ADDRESS gpu_va = 0;
    uint32_t vertex_count = 0;
    uint32_t index_count = 0;
    bool valid() const { return blas_buffer != nullptr && gpu_va != 0; }
};

// Per-submesh geometry range for multi-geometry BLAS construction (CommittedGeometryIndex -> submesh LUT)
struct RtGeometryRange {
    uint32_t index_offset = 0;
    uint32_t index_count = 0;
    bool opaque = true;
};

// Lightweight ray-tracing geometry reference for BLAS construction
struct RtMeshSource {
    D3D12_GPU_VIRTUAL_ADDRESS vb_va = 0;
    uint32_t vertex_count = 0;
    uint32_t vertex_stride = 0;
    D3D12_GPU_VIRTUAL_ADDRESS ib_va = 0;
    uint32_t index_count = 0;
    bool opaque = true;
    bool moves = false;         // RefitBlas may follow its vertices later
    std::vector<RtGeometryRange> geometries;
};

struct RtInstanceDesc {
    uint32_t blas_index = 0;
    uint32_t instance_id = 0;   // Low 24 bits: material/color hint for GI bounce
    uint8_t mask = 0xFF;        // 0x01=Terrain, 0x02=Building, 0x04=Vehicle, 0x08=Foliage
    Mat4 world = Mat4::identity();
    D3D12_GPU_VIRTUAL_ADDRESS override_blas_va = 0;
};

struct DynamicBlasSlot {
    const void* mesh_key = nullptr;
    uint32_t vertex_count = 0u;
    uint32_t index_count = 0u;
    bool built_once = false;
    Dx12Buffer skinned_vb;
    ComPtr<ID3D12Resource> blas_buffer;
    ComPtr<ID3D12Resource> build_scratch;
    ComPtr<ID3D12Resource> update_scratch;
    uint64_t blas_size = 0u;
    uint64_t build_scratch_size = 0u;
    uint64_t update_scratch_size = 0u;

    void Release(Dx12DescriptorManager& descs) {
        skinned_vb.Release(descs);
        blas_buffer.Reset();
        build_scratch.Reset();
        update_scratch.Reset();
        mesh_key = nullptr;
        vertex_count = 0u;
        index_count = 0u;
        built_once = false;
        blas_size = 0u;
        build_scratch_size = 0u;
        update_scratch_size = 0u;
    }
};

class Dx12RaytracingScene {
public:
    Dx12RaytracingScene() = default;
    ~Dx12RaytracingScene() { Shutdown(); }
    Dx12RaytracingScene(const Dx12RaytracingScene&) = delete;
    Dx12RaytracingScene& operator=(const Dx12RaytracingScene&) = delete;

    bool Init(ID3D12Device5* device, Dx12DescriptorManager& descs, uint32_t max_instances = 4096u);
    void ClearLevelBlas();
    void Shutdown();

    // Build a Bottom-Level Acceleration Structure on an open immediate command list.
    // Scratch resources are appended to scratch_keepalive until EndImmediateAndWait().
    uint32_t BuildBlas(
        ID3D12Device5* device,
        ID3D12GraphicsCommandList4* cmd,
        std::vector<ComPtr<ID3D12Resource>>& scratch_keepalive,
        const RtMeshSource& mesh);

    // Follows the vertices of a mesh that was built with `moves`, after they have changed on the same command list
    void RefitBlas(ID3D12GraphicsCommandList4* cmd, uint32_t blas_index, const RtMeshSource& mesh);

    // The same during a frame: `index_data` replaces the mesh's index buffer (an object that has lost pieces).
    D3D12_GPU_VIRTUAL_ADDRESS BuildFrameBlas(
        ID3D12Device5* device,
        ID3D12GraphicsCommandList4* cmd,
        FrameContext& fc,
        const RtMeshSource& mesh,
        const std::vector<uint32_t>& index_data,
        ComPtr<ID3D12Resource>& out_blas);

    // Rebuild Top-Level Acceleration Structure each frame using per-frame upload ring memory.
    // Returns true if TLAS is valid and ready for RayQuery binding at Root SRV t0.
    bool UpdateTlas(
        ID3D12Device5* device,
        ID3D12GraphicsCommandList4* cmd,
        FrameContext& fc,
        std::span<const RtInstanceDesc> instances);

    // Dynamic skinned BLAS slot pool (ALLOW_UPDATE initial build -> PERFORM_UPDATE refit)
    DynamicBlasSlot* AcquireDynamicSlot(
        ID3D12Device5* device,
        FrameContext& fc,
        uint32_t slot_idx,
        const void* mesh_key,
        uint32_t vertex_count,
        uint32_t index_count);

    D3D12_GPU_VIRTUAL_ADDRESS BuildOrRefitDynamicBlas(
        ID3D12Device5* device,
        ID3D12GraphicsCommandList4* cmd,
        FrameContext& fc,
        DynamicBlasSlot& slot,
        D3D12_GPU_VIRTUAL_ADDRESS ib_va,
        uint32_t total_index_count,
        const std::vector<RtGeometryRange>& geometries,
        bool opaque,
        bool emit_uav_barrier = true);

    static void EmitDynamicBlasUavBarriers(
        ID3D12GraphicsCommandList4* cmd,
        const std::vector<DynamicBlasSlot*>& slots);

    const DynamicBlasSlot* GetDynamicSlot(uint32_t slot_idx) const {
        return (slot_idx < dyn_slots_.size()) ? &dyn_slots_[slot_idx] : nullptr;
    }
    DynamicBlasSlot* GetDynamicSlotMutable(uint32_t slot_idx) {
        return (slot_idx < dyn_slots_.size()) ? &dyn_slots_[slot_idx] : nullptr;
    }

    D3D12_GPU_VIRTUAL_ADDRESS TlasGpuVa() const { return tlas_valid_ ? tlas_buffer_->GetGPUVirtualAddress() : 0; }
    uint32_t TlasSrvIndex() const { return tlas_srv_index_; }
    uint32_t BlasCount() const { return static_cast<uint32_t>(blas_list_.size()); }
    uint32_t ActiveInstanceCount() const { return active_instance_count_; }
    bool IsReady() const { return initialized_ && tlas_valid_; }

private:
    bool initialized_ = false;
    bool tlas_valid_ = false;
    uint32_t max_instances_ = 0;
    uint32_t active_instance_count_ = 0;
    uint32_t tlas_srv_index_ = kInvalidDescriptor;

    Dx12DescriptorManager* descs_ = nullptr;
    std::vector<BlasEntry> blas_list_;
    std::vector<DynamicBlasSlot> dyn_slots_;
    ComPtr<ID3D12Resource> tlas_buffer_;
    ComPtr<ID3D12Resource> tlas_scratch_;
    uint64_t tlas_buffer_size_ = 0;
    uint64_t tlas_scratch_size_ = 0;
};

} // namespace turncoat::render::dx12

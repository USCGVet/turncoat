#include "dx12_raytracing.h"

#include "../helpers.h"
#include "dx12_level_upload.h"

#include <algorithm>
#include <cstring>

namespace turncoat::render::dx12 {

namespace {

ComPtr<ID3D12Resource> create_rt_buffer(
    ID3D12Device5* device,
    uint64_t bytes,
    D3D12_RESOURCE_FLAGS flags,
    D3D12_RESOURCE_STATES init_state)
{
    const uint64_t aligned = std::max<uint64_t>(256u, (bytes + 255u) & ~255ULL);
    D3D12_HEAP_PROPERTIES hp{};
    hp.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    rd.Width = aligned;
    rd.Height = 1;
    rd.DepthOrArraySize = 1;
    rd.MipLevels = 1;
    rd.SampleDesc.Count = 1;
    rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    rd.Flags = flags;

    ComPtr<ID3D12Resource> res;
    if (FAILED(device->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd, init_state, nullptr, IID_PPV_ARGS(&res)))) {
        return nullptr;
    }
    return res;
}

} // namespace

bool Dx12RaytracingScene::Init(ID3D12Device5* device, Dx12DescriptorManager& descs, uint32_t max_instances) {
    Shutdown();
    if (!device) return false;
    descs_ = &descs;
    max_instances_ = std::max<uint32_t>(256u, max_instances);

    // Pre-size TLAS & scratch buffers for max_instances so per-frame TLAS rebuilds have ZERO allocations!
    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS inputs{};
    inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
    inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
    inputs.NumDescs = max_instances_;
    inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;

    D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO info{};
    device->GetRaytracingAccelerationStructurePrebuildInfo(&inputs, &info);
    if (info.ResultDataMaxSizeInBytes == 0) return false;

    tlas_buffer_size_ = std::max<uint64_t>(256u, info.ResultDataMaxSizeInBytes);
    tlas_scratch_size_ = std::max<uint64_t>(256u, info.ScratchDataSizeInBytes);

    tlas_buffer_ = create_rt_buffer(device, tlas_buffer_size_,
                                    D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                                    D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE);
    tlas_scratch_ = create_rt_buffer(device, tlas_scratch_size_,
                                     D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                                     D3D12_RESOURCE_STATE_COMMON);
    if (!tlas_buffer_ || !tlas_scratch_) {
        Shutdown();
        return false;
    }

    tlas_srv_index_ = descs.AllocBindless();
    if (tlas_srv_index_ == kInvalidDescriptor) {
        Shutdown();
        return false;
    }

    D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
    srv.ViewDimension = D3D12_SRV_DIMENSION_RAYTRACING_ACCELERATION_STRUCTURE;
    srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srv.RaytracingAccelerationStructure.Location = tlas_buffer_->GetGPUVirtualAddress();
    device->CreateShaderResourceView(nullptr, &srv, descs.BindlessCpu(tlas_srv_index_));

    initialized_ = true;
    tlas_valid_ = false;
    return true;
}

void Dx12RaytracingScene::ClearLevelBlas() {
    blas_list_.clear();
    if (descs_) {
        for (auto& ds : dyn_slots_) ds.Release(*descs_);
    }
    dyn_slots_.clear();
    tlas_valid_ = false;
    active_instance_count_ = 0;
}

void Dx12RaytracingScene::Shutdown() {
    blas_list_.clear();
    if (descs_) {
        for (auto& ds : dyn_slots_) ds.Release(*descs_);
    }
    dyn_slots_.clear();
    tlas_buffer_.Reset();
    tlas_scratch_.Reset();
    if (descs_ && tlas_srv_index_ != kInvalidDescriptor) {
        descs_->FreeBindless(tlas_srv_index_);
    }
    tlas_srv_index_ = kInvalidDescriptor;
    descs_ = nullptr;
    initialized_ = false;
    tlas_valid_ = false;
    active_instance_count_ = 0;
}

static std::vector<D3D12_RAYTRACING_GEOMETRY_DESC> GeometriesOf(const RtMeshSource& mesh, uint32_t& total_indices) {
    std::vector<D3D12_RAYTRACING_GEOMETRY_DESC> geoms;
    total_indices = 0u;
    if (!mesh.geometries.empty() && mesh.ib_va != 0) {
        geoms.reserve(mesh.geometries.size());
        for (const auto& g : mesh.geometries) {
            if (g.index_count < 3u) continue;
            D3D12_RAYTRACING_GEOMETRY_DESC geom{};
            geom.Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES;
            geom.Flags = g.opaque ? D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE : D3D12_RAYTRACING_GEOMETRY_FLAG_NONE;
            geom.Triangles.VertexBuffer.StartAddress = mesh.vb_va;
            geom.Triangles.VertexBuffer.StrideInBytes = mesh.vertex_stride;
            geom.Triangles.VertexFormat = DXGI_FORMAT_R32G32B32_FLOAT; // Position is always at offset 0 (float3)!
            geom.Triangles.VertexCount = mesh.vertex_count;
            geom.Triangles.IndexBuffer = mesh.ib_va + static_cast<uint64_t>(g.index_offset) * sizeof(uint32_t);
            geom.Triangles.IndexFormat = DXGI_FORMAT_R32_UINT;
            geom.Triangles.IndexCount = g.index_count;
            geoms.push_back(geom);
            total_indices += g.index_count;
        }
    } else {
        D3D12_RAYTRACING_GEOMETRY_DESC geom{};
        geom.Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES;
        geom.Flags = mesh.opaque ? D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE : D3D12_RAYTRACING_GEOMETRY_FLAG_NONE;
        geom.Triangles.VertexBuffer.StartAddress = mesh.vb_va;
        geom.Triangles.VertexBuffer.StrideInBytes = mesh.vertex_stride;
        geom.Triangles.VertexFormat = DXGI_FORMAT_R32G32B32_FLOAT; // Position is always at offset 0 (float3)!
        geom.Triangles.VertexCount = mesh.vertex_count;
        if (mesh.ib_va != 0 && mesh.index_count >= 3u) {
            geom.Triangles.IndexBuffer = mesh.ib_va;
            geom.Triangles.IndexFormat = DXGI_FORMAT_R32_UINT;
            geom.Triangles.IndexCount = mesh.index_count;
            total_indices = mesh.index_count;
        }
        geoms.push_back(geom);
    }
    return geoms;
}

uint32_t Dx12RaytracingScene::BuildBlas(
    ID3D12Device5* device,
    ID3D12GraphicsCommandList4* cmd,
    std::vector<ComPtr<ID3D12Resource>>& scratch_keepalive,
    const RtMeshSource& mesh)
{
    if (!initialized_ || !device || !cmd || mesh.vb_va == 0 || mesh.vertex_count < 3u) {
        return UINT32_MAX;
    }

    uint32_t total_indices = 0u;
    std::vector<D3D12_RAYTRACING_GEOMETRY_DESC> geoms = GeometriesOf(mesh, total_indices);
    if (geoms.empty()) return UINT32_MAX;

    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS inputs{};
    inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
    inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
    if (mesh.moves) inputs.Flags |= D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_UPDATE;
    inputs.NumDescs = static_cast<UINT>(geoms.size());
    inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
    inputs.pGeometryDescs = geoms.data();

    D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO info{};
    device->GetRaytracingAccelerationStructurePrebuildInfo(&inputs, &info);
    if (info.ResultDataMaxSizeInBytes == 0) return UINT32_MAX;

    BlasEntry entry{};
    entry.vertex_count = mesh.vertex_count;
    entry.index_count = total_indices;
    if (mesh.moves)
        entry.refit_scratch = create_rt_buffer(device, std::max<uint64_t>(info.UpdateScratchDataSizeInBytes, 256u), D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                                               D3D12_RESOURCE_STATE_COMMON);
    const uint32_t idx = static_cast<uint32_t>(blas_list_.size());
    if (Dx12LevelUpload* level = Dx12LevelUpload::Here()) {
        if (!level->Shape(inputs, std::move(geoms), info, entry.blas_buffer, entry.gpu_va)) return UINT32_MAX;
        blas_list_.push_back(std::move(entry));
        return idx;
    }

    ComPtr<ID3D12Resource> blas = create_rt_buffer(
        device, info.ResultDataMaxSizeInBytes,
        D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
        D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE);
    ComPtr<ID3D12Resource> scratch = create_rt_buffer(
        device, info.ScratchDataSizeInBytes,
        D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
        D3D12_RESOURCE_STATE_COMMON);
    if (!blas || !scratch) return UINT32_MAX;

    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC build_desc{};
    build_desc.DestAccelerationStructureData = blas->GetGPUVirtualAddress();
    build_desc.Inputs = inputs;
    build_desc.ScratchAccelerationStructureData = scratch->GetGPUVirtualAddress();

    cmd->BuildRaytracingAccelerationStructure(&build_desc, 0, nullptr);

    D3D12_RESOURCE_BARRIER uav{};
    uav.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
    uav.UAV.pResource = blas.Get();
    cmd->ResourceBarrier(1, &uav);

    entry.blas_buffer = blas;
    entry.gpu_va = blas->GetGPUVirtualAddress();
    blas_list_.push_back(std::move(entry));
    scratch_keepalive.push_back(std::move(scratch));
    return idx;
}

void Dx12RaytracingScene::RefitBlas(ID3D12GraphicsCommandList4* cmd, uint32_t blas_index, const RtMeshSource& mesh) {
    if (!initialized_ || !cmd || blas_index >= blas_list_.size() || !blas_list_[blas_index].refit_scratch) return;
    const BlasEntry& entry = blas_list_[blas_index];
    uint32_t total_indices = 0u;
    const std::vector<D3D12_RAYTRACING_GEOMETRY_DESC> geoms = GeometriesOf(mesh, total_indices);
    if (total_indices != entry.index_count || mesh.vertex_count != entry.vertex_count) return;
    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC desc{};
    desc.Inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
    desc.Inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE | D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_UPDATE |
                        D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PERFORM_UPDATE;
    desc.Inputs.NumDescs = static_cast<UINT>(geoms.size());
    desc.Inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
    desc.Inputs.pGeometryDescs = geoms.data();
    desc.SourceAccelerationStructureData = entry.gpu_va;
    desc.DestAccelerationStructureData = entry.gpu_va;
    desc.ScratchAccelerationStructureData = entry.refit_scratch->GetGPUVirtualAddress();
    D3D12_RESOURCE_BARRIER uav{};
    uav.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
    uav.UAV.pResource = entry.blas_buffer.Get();
    cmd->ResourceBarrier(1, &uav);
    cmd->BuildRaytracingAccelerationStructure(&desc, 0, nullptr);
    cmd->ResourceBarrier(1, &uav);
}

D3D12_GPU_VIRTUAL_ADDRESS Dx12RaytracingScene::BuildFrameBlas(
    ID3D12Device5* device,
    ID3D12GraphicsCommandList4* cmd,
    FrameContext& fc,
    const RtMeshSource& mesh,
    const std::vector<uint32_t>& index_data,
    ComPtr<ID3D12Resource>& out_blas)
{
    if (!initialized_ || !device || !cmd || mesh.vb_va == 0 || mesh.geometries.empty() || index_data.empty()) return 0;
    const uint64_t bytes = static_cast<uint64_t>(index_data.size()) * sizeof(uint32_t);
    const UploadAllocation indices = fc.AllocUpload(bytes, 256u);
    if (!indices.cpu_ptr) return 0;
    std::memcpy(indices.cpu_ptr, index_data.data(), static_cast<size_t>(bytes));

    std::vector<D3D12_RAYTRACING_GEOMETRY_DESC> geoms;
    geoms.reserve(mesh.geometries.size());
    for (const RtGeometryRange& g : mesh.geometries) {
        D3D12_RAYTRACING_GEOMETRY_DESC geom{};
        geom.Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES;
        geom.Flags = g.opaque ? D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE : D3D12_RAYTRACING_GEOMETRY_FLAG_NONE;
        geom.Triangles.VertexBuffer.StartAddress = mesh.vb_va;
        geom.Triangles.VertexBuffer.StrideInBytes = mesh.vertex_stride;
        geom.Triangles.VertexFormat = DXGI_FORMAT_R32G32B32_FLOAT;
        geom.Triangles.VertexCount = mesh.vertex_count;
        geom.Triangles.IndexBuffer = indices.gpu_va + static_cast<uint64_t>(g.index_offset) * sizeof(uint32_t);
        geom.Triangles.IndexFormat = DXGI_FORMAT_R32_UINT;
        geom.Triangles.IndexCount = g.index_count;
        geoms.push_back(geom);
    }

    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS inputs{};
    inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
    inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
    inputs.NumDescs = static_cast<UINT>(geoms.size());
    inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
    inputs.pGeometryDescs = geoms.data();
    D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO info{};
    device->GetRaytracingAccelerationStructurePrebuildInfo(&inputs, &info);
    if (info.ResultDataMaxSizeInBytes == 0) return 0;

    ComPtr<ID3D12Resource> blas = create_rt_buffer(device, info.ResultDataMaxSizeInBytes, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                                                   D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE);
    ComPtr<ID3D12Resource> scratch = create_rt_buffer(device, info.ScratchDataSizeInBytes, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                                                      D3D12_RESOURCE_STATE_COMMON);
    if (!blas || !scratch) return 0;
    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC build{};
    build.DestAccelerationStructureData = blas->GetGPUVirtualAddress();
    build.Inputs = inputs;
    build.ScratchAccelerationStructureData = scratch->GetGPUVirtualAddress();
    cmd->BuildRaytracingAccelerationStructure(&build, 0, nullptr);
    D3D12_RESOURCE_BARRIER uav{};
    uav.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
    uav.UAV.pResource = blas.Get();
    cmd->ResourceBarrier(1, &uav);
    fc.retired_resources.push_back(std::move(scratch)); // needed until the GPU is through with this frame
    out_blas = std::move(blas);
    return out_blas->GetGPUVirtualAddress();
}

DynamicBlasSlot* Dx12RaytracingScene::AcquireDynamicSlot(
    ID3D12Device5* device,
    FrameContext& fc,
    uint32_t slot_idx,
    const void* mesh_key,
    uint32_t vertex_count,
    uint32_t index_count)
{
    if (!initialized_ || !device || !descs_ || vertex_count < 3u) return nullptr;
    if (slot_idx >= dyn_slots_.size()) {
        dyn_slots_.resize(static_cast<size_t>(slot_idx) + 1u);
    }
    DynamicBlasSlot& slot = dyn_slots_[slot_idx];

    const uint64_t needed_vb_bytes = static_cast<uint64_t>(vertex_count) * sizeof(MeshVertex);
    if (!slot.skinned_vb.valid() || slot.skinned_vb.size_bytes < needed_vb_bytes) {
        if (slot.skinned_vb.resource) {
            fc.retired_resources.push_back(std::move(slot.skinned_vb.resource));
        }
        if (slot.skinned_vb.srv_index != kInvalidDescriptor) {
            fc.retired_bindless_descriptors.push_back(slot.skinned_vb.srv_index);
            slot.skinned_vb.srv_index = kInvalidDescriptor;
        }
        if (slot.skinned_vb.uav_index != kInvalidDescriptor) {
            fc.retired_bindless_descriptors.push_back(slot.skinned_vb.uav_index);
            slot.skinned_vb.uav_index = kInvalidDescriptor;
        }
        slot.skinned_vb.gpu_va = 0;
        slot.skinned_vb.size_bytes = 0;
        slot.skinned_vb.stride_bytes = 0;
        slot.skinned_vb.count = 0;
        slot.skinned_vb.state = D3D12_RESOURCE_STATE_COMMON;

        D3D12_HEAP_PROPERTIES hp{};
        hp.Type = D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC rd{};
        rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        rd.Width = std::max<uint64_t>(256u, (needed_vb_bytes + 255u) & ~255ULL);
        rd.Height = 1;
        rd.DepthOrArraySize = 1;
        rd.MipLevels = 1;
        rd.SampleDesc.Count = 1;
        rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        rd.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

        if (FAILED(device->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd,
                                                   D3D12_RESOURCE_STATE_COMMON, nullptr,
                                                   IID_PPV_ARGS(&slot.skinned_vb.resource)))) {
            return nullptr;
        }
        slot.skinned_vb.gpu_va = slot.skinned_vb.resource->GetGPUVirtualAddress();
        slot.skinned_vb.size_bytes = rd.Width;
        slot.skinned_vb.stride_bytes = sizeof(MeshVertex);
        slot.skinned_vb.count = vertex_count;
        slot.skinned_vb.state = D3D12_RESOURCE_STATE_COMMON;
        slot.skinned_vb.srv_index = descs_->AllocBindless();
        slot.skinned_vb.uav_index = descs_->AllocBindless();
        if (slot.skinned_vb.srv_index == kInvalidDescriptor || slot.skinned_vb.uav_index == kInvalidDescriptor) {
            slot.skinned_vb.Release(*descs_);
            return nullptr;
        }

        D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
        srv.Format = DXGI_FORMAT_UNKNOWN;
        srv.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
        srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srv.Buffer.FirstElement = 0;
        srv.Buffer.NumElements = vertex_count;
        srv.Buffer.StructureByteStride = sizeof(MeshVertex);
        device->CreateShaderResourceView(slot.skinned_vb.resource.Get(), &srv,
                                         descs_->BindlessCpu(slot.skinned_vb.srv_index));

        D3D12_UNORDERED_ACCESS_VIEW_DESC uav{};
        uav.Format = DXGI_FORMAT_UNKNOWN;
        uav.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
        uav.Buffer.FirstElement = 0;
        uav.Buffer.NumElements = vertex_count;
        uav.Buffer.StructureByteStride = sizeof(MeshVertex);
        device->CreateUnorderedAccessView(slot.skinned_vb.resource.Get(), nullptr, &uav,
                                          descs_->BindlessCpu(slot.skinned_vb.uav_index));
        slot.built_once = false;
    } else if (slot.skinned_vb.count != vertex_count) {
        // Defer retiring old SRV/UAV indices until fence completion before allocating fresh slots
        if (slot.skinned_vb.srv_index != kInvalidDescriptor) {
            fc.retired_bindless_descriptors.push_back(slot.skinned_vb.srv_index);
        }
        if (slot.skinned_vb.uav_index != kInvalidDescriptor) {
            fc.retired_bindless_descriptors.push_back(slot.skinned_vb.uav_index);
        }
        slot.skinned_vb.srv_index = descs_->AllocBindless();
        slot.skinned_vb.uav_index = descs_->AllocBindless();
        if (slot.skinned_vb.srv_index == kInvalidDescriptor || slot.skinned_vb.uav_index == kInvalidDescriptor) {
            slot.skinned_vb.Release(*descs_);
            return nullptr;
        }
        slot.skinned_vb.count = vertex_count;
        D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
        srv.Format = DXGI_FORMAT_UNKNOWN;
        srv.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
        srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srv.Buffer.FirstElement = 0;
        srv.Buffer.NumElements = vertex_count;
        srv.Buffer.StructureByteStride = sizeof(MeshVertex);
        device->CreateShaderResourceView(slot.skinned_vb.resource.Get(), &srv,
                                         descs_->BindlessCpu(slot.skinned_vb.srv_index));

        D3D12_UNORDERED_ACCESS_VIEW_DESC uav{};
        uav.Format = DXGI_FORMAT_UNKNOWN;
        uav.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
        uav.Buffer.FirstElement = 0;
        uav.Buffer.NumElements = vertex_count;
        uav.Buffer.StructureByteStride = sizeof(MeshVertex);
        device->CreateUnorderedAccessView(slot.skinned_vb.resource.Get(), nullptr, &uav,
                                          descs_->BindlessCpu(slot.skinned_vb.uav_index));
        slot.built_once = false;
    }

    if (slot.mesh_key != mesh_key || slot.vertex_count != vertex_count || slot.index_count != index_count) {
        slot.mesh_key = mesh_key;
        slot.vertex_count = vertex_count;
        slot.index_count = index_count;
        slot.built_once = false;
    }
    return &slot;
}

D3D12_GPU_VIRTUAL_ADDRESS Dx12RaytracingScene::BuildOrRefitDynamicBlas(
    ID3D12Device5* device,
    ID3D12GraphicsCommandList4* cmd,
    FrameContext& fc,
    DynamicBlasSlot& slot,
    D3D12_GPU_VIRTUAL_ADDRESS ib_va,
    uint32_t total_index_count,
    const std::vector<RtGeometryRange>& geometries,
    bool opaque,
    bool emit_uav_barrier)
{
    if (!initialized_ || !device || !cmd || !slot.skinned_vb.valid() || slot.vertex_count < 3u) return 0;

    std::vector<D3D12_RAYTRACING_GEOMETRY_DESC> geoms;
    if (!geometries.empty() && ib_va != 0) {
        geoms.reserve(geometries.size());
        for (const auto& g : geometries) {
            if (g.index_count < 3u) continue;
            D3D12_RAYTRACING_GEOMETRY_DESC geom{};
            geom.Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES;
            geom.Flags = g.opaque ? D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE : D3D12_RAYTRACING_GEOMETRY_FLAG_NONE;
            geom.Triangles.VertexBuffer.StartAddress = slot.skinned_vb.gpu_va;
            geom.Triangles.VertexBuffer.StrideInBytes = sizeof(MeshVertex);
            geom.Triangles.VertexFormat = DXGI_FORMAT_R32G32B32_FLOAT;
            geom.Triangles.VertexCount = slot.vertex_count;
            geom.Triangles.IndexBuffer = ib_va + static_cast<uint64_t>(g.index_offset) * sizeof(uint32_t);
            geom.Triangles.IndexFormat = DXGI_FORMAT_R32_UINT;
            geom.Triangles.IndexCount = g.index_count;
            geoms.push_back(geom);
        }
    } else {
        D3D12_RAYTRACING_GEOMETRY_DESC geom{};
        geom.Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES;
        geom.Flags = opaque ? D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE : D3D12_RAYTRACING_GEOMETRY_FLAG_NONE;
        geom.Triangles.VertexBuffer.StartAddress = slot.skinned_vb.gpu_va;
        geom.Triangles.VertexBuffer.StrideInBytes = sizeof(MeshVertex);
        geom.Triangles.VertexFormat = DXGI_FORMAT_R32G32B32_FLOAT;
        geom.Triangles.VertexCount = slot.vertex_count;
        if (ib_va != 0 && total_index_count >= 3u) {
            geom.Triangles.IndexBuffer = ib_va;
            geom.Triangles.IndexFormat = DXGI_FORMAT_R32_UINT;
            geom.Triangles.IndexCount = total_index_count;
        }
        geoms.push_back(geom);
    }
    if (geoms.empty()) return 0;

    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS inputs{};
    inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
    inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_UPDATE |
                   D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_BUILD;
    inputs.NumDescs = static_cast<UINT>(geoms.size());
    inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
    inputs.pGeometryDescs = geoms.data();

    D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO info{};
    device->GetRaytracingAccelerationStructurePrebuildInfo(&inputs, &info);
    if (info.ResultDataMaxSizeInBytes == 0) return 0;

    const uint64_t need_blas = std::max<uint64_t>(256u, info.ResultDataMaxSizeInBytes);
    const uint64_t need_bscr = std::max<uint64_t>(256u, info.ScratchDataSizeInBytes);
    const uint64_t need_uscr = std::max<uint64_t>(256u, info.UpdateScratchDataSizeInBytes);

    if (!slot.blas_buffer || slot.blas_size < need_blas) {
        if (slot.blas_buffer) fc.retired_resources.push_back(std::move(slot.blas_buffer));
        slot.blas_buffer = create_rt_buffer(device, need_blas,
                                            D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                                            D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE);
        if (!slot.blas_buffer) return 0;
        slot.blas_size = need_blas;
        slot.built_once = false;
    }
    if (!slot.build_scratch || slot.build_scratch_size < need_bscr) {
        if (slot.build_scratch) fc.retired_resources.push_back(std::move(slot.build_scratch));
        slot.build_scratch = create_rt_buffer(device, need_bscr,
                                              D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                                              D3D12_RESOURCE_STATE_COMMON);
        if (!slot.build_scratch) return 0;
        slot.build_scratch_size = need_bscr;
    }
    if (!slot.update_scratch || slot.update_scratch_size < need_uscr) {
        if (slot.update_scratch) fc.retired_resources.push_back(std::move(slot.update_scratch));
        slot.update_scratch = create_rt_buffer(device, need_uscr,
                                               D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                                               D3D12_RESOURCE_STATE_COMMON);
        if (!slot.update_scratch) return 0;
        slot.update_scratch_size = need_uscr;
    }

    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC build_desc{};
    build_desc.DestAccelerationStructureData = slot.blas_buffer->GetGPUVirtualAddress();
    if (slot.built_once) {
        inputs.Flags |= D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PERFORM_UPDATE;
        build_desc.SourceAccelerationStructureData = slot.blas_buffer->GetGPUVirtualAddress();
        build_desc.ScratchAccelerationStructureData = slot.update_scratch->GetGPUVirtualAddress();
    } else {
        build_desc.SourceAccelerationStructureData = 0;
        build_desc.ScratchAccelerationStructureData = slot.build_scratch->GetGPUVirtualAddress();
        slot.built_once = true;
    }
    build_desc.Inputs = inputs;

    cmd->BuildRaytracingAccelerationStructure(&build_desc, 0, nullptr);

    if (emit_uav_barrier) {
        D3D12_RESOURCE_BARRIER uav{};
        uav.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
        uav.UAV.pResource = slot.blas_buffer.Get();
        cmd->ResourceBarrier(1, &uav);
    }

    return slot.blas_buffer->GetGPUVirtualAddress();
}

void Dx12RaytracingScene::EmitDynamicBlasUavBarriers(
    ID3D12GraphicsCommandList4* cmd,
    const std::vector<DynamicBlasSlot*>& slots)
{
    if (!cmd || slots.empty()) return;
    std::vector<D3D12_RESOURCE_BARRIER> uavs;
    uavs.reserve(slots.size());
    for (const DynamicBlasSlot* s : slots) {
        if (!s || !s->blas_buffer) continue;
        ID3D12Resource* res = s->blas_buffer.Get();
        bool dup = false;
        for (const auto& existing : uavs) {
            if (existing.UAV.pResource == res) { dup = true; break; }
        }
        if (dup) continue;
        D3D12_RESOURCE_BARRIER b{};
        b.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
        b.UAV.pResource = res;
        uavs.push_back(b);
    }
    if (!uavs.empty()) {
        cmd->ResourceBarrier(static_cast<UINT>(uavs.size()), uavs.data());
    }
}

bool Dx12RaytracingScene::UpdateTlas(
    ID3D12Device5* device,
    ID3D12GraphicsCommandList4* cmd,
    FrameContext& fc,
    std::span<const RtInstanceDesc> instances)
{
    if (!initialized_ || !device || !cmd || !tlas_buffer_ || !tlas_scratch_) return false;

    const auto convert = [&](const RtInstanceDesc& src, D3D12_RAYTRACING_INSTANCE_DESC& to) {
        // Without a shape it takes part, but no ray meets it
        const D3D12_GPU_VIRTUAL_ADDRESS blas_va = src.override_blas_va != 0 ? src.override_blas_va
            : src.blas_index < blas_list_.size() && blas_list_[src.blas_index].valid() ? blas_list_[src.blas_index].gpu_va : 0;
        D3D12_RAYTRACING_INSTANCE_DESC d{};
        // DXR Transform is 3x4 row-major matrix multiplying column vector (p' = M * p).
        // TC2 Next Mat4 is row-vector convention (p' = p * M), so transpose upper 3x4!
        d.Transform[0][0] = src.world.m[0][0]; d.Transform[0][1] = src.world.m[1][0]; d.Transform[0][2] = src.world.m[2][0]; d.Transform[0][3] = src.world.m[3][0];
        d.Transform[1][0] = src.world.m[0][1]; d.Transform[1][1] = src.world.m[1][1]; d.Transform[1][2] = src.world.m[2][1]; d.Transform[1][3] = src.world.m[3][1];
        d.Transform[2][0] = src.world.m[0][2]; d.Transform[2][1] = src.world.m[1][2]; d.Transform[2][2] = src.world.m[2][2]; d.Transform[2][3] = src.world.m[3][2];
        d.InstanceID = src.instance_id & 0x00FFFFFFu;
        d.InstanceMask = src.mask;
        d.InstanceContributionToHitGroupIndex = 0;
        d.Flags = D3D12_RAYTRACING_INSTANCE_FLAG_NONE;
        d.AccelerationStructure = blas_va;
        to = d;
    };

    // Dynamically grow TLAS & scratch buffers if scene instance count exceeds initial capacity.
    // Retire previous buffers to fc.retired_resources so in-flight frames complete before release.
    const uint32_t needed_descs = static_cast<uint32_t>(instances.size());
    if (needed_descs > max_instances_) {
        uint32_t new_max = std::max<uint32_t>(256u, max_instances_);
        while (new_max < needed_descs) {
            if (new_max > (UINT32_MAX / 2u)) {
                new_max = needed_descs;
                break;
            }
            new_max *= 2u;
        }
        D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS grow_inputs{};
        grow_inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
        grow_inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
        grow_inputs.NumDescs = new_max;
        grow_inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;

        D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO grow_info{};
        device->GetRaytracingAccelerationStructurePrebuildInfo(&grow_inputs, &grow_info);
        if (grow_info.ResultDataMaxSizeInBytes > 0) {
            const uint64_t new_tlas_bytes = std::max<uint64_t>(256u, grow_info.ResultDataMaxSizeInBytes);
            const uint64_t new_scratch_bytes = std::max<uint64_t>(256u, grow_info.ScratchDataSizeInBytes);

            ComPtr<ID3D12Resource> new_tlas = tlas_buffer_;
            ComPtr<ID3D12Resource> new_scratch = tlas_scratch_;
            bool grew_ok = true;

            if (new_tlas_bytes > tlas_buffer_size_) {
                new_tlas = create_rt_buffer(device, new_tlas_bytes,
                                            D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                                            D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE);
                if (!new_tlas) grew_ok = false;
            }
            if (grew_ok && new_scratch_bytes > tlas_scratch_size_) {
                new_scratch = create_rt_buffer(device, new_scratch_bytes,
                                               D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                                               D3D12_RESOURCE_STATE_COMMON);
                if (!new_scratch) grew_ok = false;
            }
            if (grew_ok) {
                if (new_tlas.Get() != tlas_buffer_.Get()) {
                    fc.retired_resources.push_back(std::move(tlas_buffer_));
                    tlas_buffer_ = std::move(new_tlas);
                    tlas_buffer_size_ = new_tlas_bytes;
                    if (descs_ && tlas_srv_index_ != kInvalidDescriptor) {
                        fc.retired_bindless_descriptors.push_back(tlas_srv_index_);
                        const uint32_t new_tlas_srv = descs_->AllocBindless();
                        if (new_tlas_srv != kInvalidDescriptor) {
                            tlas_srv_index_ = new_tlas_srv;
                            D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
                            srv.ViewDimension = D3D12_SRV_DIMENSION_RAYTRACING_ACCELERATION_STRUCTURE;
                            srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                            srv.RaytracingAccelerationStructure.Location = tlas_buffer_->GetGPUVirtualAddress();
                            device->CreateShaderResourceView(nullptr, &srv, descs_->BindlessCpu(tlas_srv_index_));
                        } else {
                            tlas_srv_index_ = kInvalidDescriptor;
                        }
                    }
                }
                if (new_scratch.Get() != tlas_scratch_.Get()) {
                    fc.retired_resources.push_back(std::move(tlas_scratch_));
                    tlas_scratch_ = std::move(new_scratch);
                    tlas_scratch_size_ = new_scratch_bytes;
                }
                max_instances_ = new_max;
            }
        }
    }
    const uint32_t count = std::min(needed_descs, max_instances_);

    D3D12_GPU_VIRTUAL_ADDRESS desc_va = 0;
    if (count > 0u) {
        const uint64_t bytes = static_cast<uint64_t>(count) * sizeof(D3D12_RAYTRACING_INSTANCE_DESC);
        UploadAllocation alloc = fc.AllocUpload(bytes, D3D12_RAYTRACING_INSTANCE_DESCS_BYTE_ALIGNMENT);
        if (!alloc.cpu_ptr) return false;
        auto* const to = reinterpret_cast<D3D12_RAYTRACING_INSTANCE_DESC*>(alloc.cpu_ptr);
        Helpers().parallel_for(count, 512u, [&](uint32_t, uint32_t b, uint32_t e) {
            for (uint32_t i = b; i < e; ++i) convert(instances[i], to[i]);
        });
        desc_va = alloc.gpu_va;
    }

    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS inputs{};
    inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
    inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
    inputs.NumDescs = count;
    inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
    inputs.InstanceDescs = desc_va;

    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC build_desc{};
    build_desc.DestAccelerationStructureData = tlas_buffer_->GetGPUVirtualAddress();
    build_desc.Inputs = inputs;
    build_desc.ScratchAccelerationStructureData = tlas_scratch_->GetGPUVirtualAddress();

    cmd->BuildRaytracingAccelerationStructure(&build_desc, 0, nullptr);

    D3D12_RESOURCE_BARRIER uav{};
    uav.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
    uav.UAV.pResource = tlas_buffer_.Get();
    cmd->ResourceBarrier(1, &uav);

    active_instance_count_ = count;
    tlas_valid_ = true;
    return true;
}

} // namespace turncoat::render::dx12

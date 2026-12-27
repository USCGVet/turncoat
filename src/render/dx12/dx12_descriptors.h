#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d12.h>
#include <wrl/client.h>

#include <cstdint>
#include <mutex>
#include <vector>

namespace turncoat::render::dx12 {

using Microsoft::WRL::ComPtr;

constexpr uint32_t kInvalidDescriptor = 0xFFFFFFFFu;
constexpr uint32_t kBindlessHeapCapacity = 65536u;
constexpr uint32_t kRtvHeapCapacity = 128u;
constexpr uint32_t kDsvHeapCapacity = 32u;
constexpr uint32_t kSamplerHeapCapacity = 16u;

enum class SamplerSlot : uint32_t {
    LinearWrap    = 0,
    LinearClamp   = 1,
    PointClamp    = 2,
    Aniso16xWrap  = 3,
    ShadowCmp     = 4,
    Aniso16xClamp = 5
};

class DescriptorHeapAllocator {
public:
    bool Init(ID3D12Device* device, D3D12_DESCRIPTOR_HEAP_TYPE type, uint32_t capacity, bool shader_visible);
    void Shutdown();

    uint32_t Allocate();
    void Free(uint32_t index);
    void ResetAll();

    D3D12_CPU_DESCRIPTOR_HANDLE CpuHandle(uint32_t index) const;
    D3D12_GPU_DESCRIPTOR_HANDLE GpuHandle(uint32_t index) const;
    ID3D12DescriptorHeap* Heap() const { return heap_.Get(); }
    uint32_t Capacity() const { return capacity_; }
    uint32_t AllocatedCount() const { return next_free_ - static_cast<uint32_t>(free_list_.size()); }

private:
    ComPtr<ID3D12DescriptorHeap> heap_;
    D3D12_CPU_DESCRIPTOR_HANDLE cpu_start_{};
    D3D12_GPU_DESCRIPTOR_HANDLE gpu_start_{};
    uint32_t inc_size_ = 0;
    uint32_t capacity_ = 0;
    uint32_t next_free_ = 0;
    bool shader_visible_ = false;
    std::vector<uint32_t> free_list_;
    std::mutex mtx_;    // models are copied to the graphics card in the background
};

class Dx12DescriptorManager {
public:
    bool Init(ID3D12Device* device);
    void Shutdown();

    // Bindless CBV/SRV/UAV (slot 0 reserved as null/invalid sentinel)
    uint32_t AllocBindless();
    void FreeBindless(uint32_t index);
    D3D12_CPU_DESCRIPTOR_HANDLE BindlessCpu(uint32_t index) const { return bindless_.CpuHandle(index); }
    D3D12_GPU_DESCRIPTOR_HANDLE BindlessGpu(uint32_t index) const { return bindless_.GpuHandle(index); }

    uint32_t AllocRtv() { return rtv_.Allocate(); }
    void FreeRtv(uint32_t idx) { rtv_.Free(idx); }
    D3D12_CPU_DESCRIPTOR_HANDLE RtvCpu(uint32_t idx) const { return rtv_.CpuHandle(idx); }

    uint32_t AllocDsv() { return dsv_.Allocate(); }
    void FreeDsv(uint32_t idx) { dsv_.Free(idx); }
    D3D12_CPU_DESCRIPTOR_HANDLE DsvCpu(uint32_t idx) const { return dsv_.CpuHandle(idx); }

    ID3D12DescriptorHeap* BindlessHeap() const { return bindless_.Heap(); }
    ID3D12DescriptorHeap* SamplerHeap() const { return samplers_.Heap(); }
    // 1..16; nothing may be drawn meanwhile
    void SetAnisotropy(ID3D12Device* device, uint32_t most);

    void BindHeaps(ID3D12GraphicsCommandList* cmd) const;

private:
    DescriptorHeapAllocator bindless_;
    DescriptorHeapAllocator rtv_;
    DescriptorHeapAllocator dsv_;
    DescriptorHeapAllocator samplers_;
};

} // namespace turncoat::render::dx12

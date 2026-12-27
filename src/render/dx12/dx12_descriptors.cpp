#include "dx12_descriptors.h"

namespace turncoat::render::dx12 {

bool DescriptorHeapAllocator::Init(ID3D12Device* device, D3D12_DESCRIPTOR_HEAP_TYPE type, uint32_t capacity, bool shader_visible) {
    Shutdown();
    if (!device || capacity == 0u) return false;

    D3D12_DESCRIPTOR_HEAP_DESC hd{};
    hd.Type = type;
    hd.NumDescriptors = capacity;
    hd.Flags = shader_visible ? D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE : D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
    if (FAILED(device->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&heap_))) || !heap_) {
        return false;
    }

    cpu_start_ = heap_->GetCPUDescriptorHandleForHeapStart();
    if (shader_visible) {
        gpu_start_ = heap_->GetGPUDescriptorHandleForHeapStart();
    } else {
        gpu_start_.ptr = 0;
    }
    inc_size_ = device->GetDescriptorHandleIncrementSize(type);
    capacity_ = capacity;
    next_free_ = 0;
    shader_visible_ = shader_visible;
    free_list_.clear();
    return true;
}

void DescriptorHeapAllocator::Shutdown() {
    heap_.Reset();
    cpu_start_.ptr = 0;
    gpu_start_.ptr = 0;
    inc_size_ = 0;
    capacity_ = 0;
    next_free_ = 0;
    shader_visible_ = false;
    free_list_.clear();
}

uint32_t DescriptorHeapAllocator::Allocate() {
    std::lock_guard<std::mutex> lk(mtx_);
    if (!free_list_.empty()) {
        const uint32_t idx = free_list_.back();
        free_list_.pop_back();
        return idx;
    }
    if (next_free_ >= capacity_) {
        return kInvalidDescriptor;
    }
    return next_free_++;
}

void DescriptorHeapAllocator::Free(uint32_t index) {
    std::lock_guard<std::mutex> lk(mtx_);
    if (index == kInvalidDescriptor || index >= next_free_) return;
    free_list_.push_back(index);
}

void DescriptorHeapAllocator::ResetAll() {
    next_free_ = 0;
    free_list_.clear();
}

D3D12_CPU_DESCRIPTOR_HANDLE DescriptorHeapAllocator::CpuHandle(uint32_t index) const {
    D3D12_CPU_DESCRIPTOR_HANDLE h = cpu_start_;
    h.ptr += static_cast<SIZE_T>(index) * inc_size_;
    return h;
}

D3D12_GPU_DESCRIPTOR_HANDLE DescriptorHeapAllocator::GpuHandle(uint32_t index) const {
    D3D12_GPU_DESCRIPTOR_HANDLE h = gpu_start_;
    h.ptr += static_cast<UINT64>(index) * inc_size_;
    return h;
}

bool Dx12DescriptorManager::Init(ID3D12Device* device) {
    Shutdown();
    if (!bindless_.Init(device, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, kBindlessHeapCapacity, true)) return false;
    if (!rtv_.Init(device, D3D12_DESCRIPTOR_HEAP_TYPE_RTV, kRtvHeapCapacity, false)) return false;
    if (!dsv_.Init(device, D3D12_DESCRIPTOR_HEAP_TYPE_DSV, kDsvHeapCapacity, false)) return false;
    if (!samplers_.Init(device, D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER, kSamplerHeapCapacity, true)) return false;

    // Reserve slot 0 as null/invalid texture sentinel with a valid null 2D SRV
    const uint32_t null_slot = bindless_.Allocate();
    D3D12_SHADER_RESOURCE_VIEW_DESC null_srv{};
    null_srv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    null_srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    null_srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    null_srv.Texture2D.MipLevels = 1;
    device->CreateShaderResourceView(nullptr, &null_srv, bindless_.CpuHandle(null_slot));

    // Populate standard sampler heap (accessible via SamplerDescriptorHeap[slot] in SM 6.6!)
    auto make_sampler = [&](SamplerSlot slot, D3D12_FILTER filter, D3D12_TEXTURE_ADDRESS_MODE addr,
                            uint32_t max_aniso, D3D12_COMPARISON_FUNC cmp) {
        const uint32_t idx = samplers_.Allocate();
        (void)slot;
        D3D12_SAMPLER_DESC sd{};
        sd.Filter = filter;
        sd.AddressU = addr;
        sd.AddressV = addr;
        sd.AddressW = addr;
        sd.MaxAnisotropy = max_aniso;
        sd.ComparisonFunc = cmp;
        sd.MaxLOD = D3D12_FLOAT32_MAX;
        device->CreateSampler(&sd, samplers_.CpuHandle(idx));
    };

    make_sampler(SamplerSlot::LinearWrap,    D3D12_FILTER_MIN_MAG_MIP_LINEAR, D3D12_TEXTURE_ADDRESS_MODE_WRAP,  1,  D3D12_COMPARISON_FUNC_NEVER);
    make_sampler(SamplerSlot::LinearClamp,   D3D12_FILTER_MIN_MAG_MIP_LINEAR, D3D12_TEXTURE_ADDRESS_MODE_CLAMP, 1,  D3D12_COMPARISON_FUNC_NEVER);
    make_sampler(SamplerSlot::PointClamp,    D3D12_FILTER_MIN_MAG_MIP_POINT,  D3D12_TEXTURE_ADDRESS_MODE_CLAMP, 1,  D3D12_COMPARISON_FUNC_NEVER);
    make_sampler(SamplerSlot::Aniso16xWrap,  D3D12_FILTER_ANISOTROPIC,        D3D12_TEXTURE_ADDRESS_MODE_WRAP,  16, D3D12_COMPARISON_FUNC_NEVER);
    make_sampler(SamplerSlot::ShadowCmp,     D3D12_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT, D3D12_TEXTURE_ADDRESS_MODE_CLAMP, 1, D3D12_COMPARISON_FUNC_LESS_EQUAL);
    make_sampler(SamplerSlot::Aniso16xClamp, D3D12_FILTER_ANISOTROPIC,        D3D12_TEXTURE_ADDRESS_MODE_CLAMP, 16, D3D12_COMPARISON_FUNC_NEVER);

    return true;
}

void Dx12DescriptorManager::SetAnisotropy(ID3D12Device* device, uint32_t most) {
    D3D12_SAMPLER_DESC sd{};
    sd.Filter = D3D12_FILTER_ANISOTROPIC;
    sd.MaxAnisotropy = most;
    sd.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
    sd.MaxLOD = D3D12_FLOAT32_MAX;
    for (const SamplerSlot slot : { SamplerSlot::Aniso16xWrap, SamplerSlot::Aniso16xClamp }) {
        sd.AddressU = sd.AddressV = sd.AddressW = slot == SamplerSlot::Aniso16xWrap ? D3D12_TEXTURE_ADDRESS_MODE_WRAP : D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        device->CreateSampler(&sd, samplers_.CpuHandle(static_cast<uint32_t>(slot)));
    }
}

void Dx12DescriptorManager::Shutdown() {
    bindless_.Shutdown();
    rtv_.Shutdown();
    dsv_.Shutdown();
    samplers_.Shutdown();
}

uint32_t Dx12DescriptorManager::AllocBindless() {
    return bindless_.Allocate();
}

void Dx12DescriptorManager::FreeBindless(uint32_t index) {
    if (index == 0u || index == kInvalidDescriptor) return; // Never free slot 0 null sentinel
    bindless_.Free(index);
}

void Dx12DescriptorManager::BindHeaps(ID3D12GraphicsCommandList* cmd) const {
    ID3D12DescriptorHeap* heaps[2] = { bindless_.Heap(), samplers_.Heap() };
    cmd->SetDescriptorHeaps(2, heaps);
}

} // namespace turncoat::render::dx12

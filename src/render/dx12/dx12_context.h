#pragma once

#include "../../core/types.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace turncoat::render::dx12 {

using Microsoft::WRL::ComPtr;

constexpr uint32_t kFrameCount = 3u;
constexpr uint64_t kFrameUploadBytes = 64ULL * 1024ULL * 1024ULL; // 64 MB per-frame ring upload heap

struct UploadAllocation {
    uint8_t* cpu_ptr = nullptr;
    D3D12_GPU_VIRTUAL_ADDRESS gpu_va = 0;
    uint64_t offset = 0;
    uint64_t size = 0;
};

struct FrameContext {
    ComPtr<ID3D12CommandAllocator> cmd_alloc;
    std::vector<ComPtr<ID3D12CommandAllocator>> more_allocs; // one for each further list
    ComPtr<ID3D12Resource> upload_heap;
    uint8_t* upload_cpu_base = nullptr;
    D3D12_GPU_VIRTUAL_ADDRESS upload_gpu_base = 0;
    uint64_t upload_cursor = 0;
    uint64_t fence_value = 0;
    std::vector<ComPtr<ID3D12Resource>> retired_resources;
    std::vector<uint32_t> retired_bindless_descriptors;

    UploadAllocation AllocUpload(uint64_t bytes, uint64_t alignment = 256u);
    void ResetUpload() { upload_cursor = 0; }
};

struct Dx12Capabilities {
    std::string adapter_name;
    uint64_t dedicated_vram_mb = 0;
    D3D_SHADER_MODEL max_shader_model = D3D_SHADER_MODEL_5_1;
    D3D12_RAYTRACING_TIER raytracing_tier = D3D12_RAYTRACING_TIER_NOT_SUPPORTED;
    D3D12_RESOURCE_BINDING_TIER binding_tier = D3D12_RESOURCE_BINDING_TIER_1;
    bool supports_sm66_bindless = false;
    bool supports_dxr11 = false;
    bool tearing_supported = false;
};

class Dx12Context {
public:
    Dx12Context() = default;
    ~Dx12Context() { Shutdown(); }
    Dx12Context(const Dx12Context&) = delete;
    Dx12Context& operator=(const Dx12Context&) = delete;

    bool Init(HWND hwnd, uint32_t width, uint32_t height, bool enable_debug_layer, std::string* out_error = nullptr);
    void Resize(uint32_t width, uint32_t height);
    void Shutdown();

    // Frame synchronization
    FrameContext& BeginFrame(uint32_t& out_backbuffer_idx);
    // The picture goes on in this many further lists, which several threads may fill at once. They are played in this order behind those there are so
    // far, and none knows what was set in another. What comes after them goes into the last one. Empty: no more to be had.
    std::span<ID3D12GraphicsCommandList4* const> MoreLists(uint32_t count);
    void ExecuteAndPresent(ID3D12GraphicsCommandList4* cmd, bool vsync); // cmd: the last list of the picture
    float LastGpuMs() const { return last_gpu_ms_; }
    float WaitedMs() const { return waited_ms_; } // in the last picture for the card and the screen
    // Measuring (StageClock): what was put into the list since the last call is the part `name` of the picture
    void Stage(ID3D12GraphicsCommandList4* cmd, const char* name);
    void WaitForGpu();

    // One-shot upload command list (used during level load / resize / BLAS build)
    ID3D12GraphicsCommandList4* BeginImmediate();
    void EndImmediateAndWait();

    // Validation telemetry (non-zero only if debug layer enabled and errors occurred)
    uint32_t GetValidationErrorCount() const;
    void DumpDebugMessages() const;

    ID3D12Device5* Device() const { return device_.Get(); }
    ID3D12CommandQueue* DirectQueue() const { return direct_queue_.Get(); }
    ID3D12CommandQueue* ComputeQueue() const { return compute_queue_.Get(); }
    ID3D12GraphicsCommandList4* FrameCmdList() const { return frame_cmd_list_.Get(); }
    IDXGISwapChain4* SwapChain() const { return swap_chain_.Get(); }
    ID3D12Resource* BackBuffer(uint32_t idx) const { return backbuffers_[idx % kFrameCount].Get(); }
    D3D12_CPU_DESCRIPTOR_HANDLE BackBufferRtv(uint32_t idx) const { return backbuffer_rtvs_[idx % kFrameCount]; }
    uint32_t Width() const { return width_; }
    uint32_t Height() const { return height_; }
    uint32_t CurrentBackBufferIndex() const { return cur_backbuffer_idx_; }
    const Dx12Capabilities& Caps() const { return caps_; }
    bool IsInitialized() const { return initialized_; }
    FrameContext& Frame(uint32_t idx) { return frames_[idx % kFrameCount]; }

private:
    bool CreateBackBufferRtvs();
    void ReleaseBackBuffers();
    void WaitForFenceValue(uint64_t value);
    void BeginStages();

    bool initialized_ = false;
    bool debug_enabled_ = false;
    uint32_t width_ = 0;
    uint32_t height_ = 0;
    uint32_t cur_backbuffer_idx_ = 0;
    Dx12Capabilities caps_{};

    ComPtr<IDXGIFactory6> factory_;
    ComPtr<IDXGIAdapter4> adapter_;
    ComPtr<ID3D12Device5> device_;
    ComPtr<ID3D12InfoQueue> info_queue_;
    ComPtr<ID3D12CommandQueue> direct_queue_;
    ComPtr<ID3D12CommandQueue> compute_queue_;
    ComPtr<IDXGISwapChain4> swap_chain_;

    ComPtr<ID3D12DescriptorHeap> swap_rtv_heap_;
    uint32_t rtv_desc_size_ = 0;
    std::array<ComPtr<ID3D12Resource>, kFrameCount> backbuffers_;
    std::array<D3D12_CPU_DESCRIPTOR_HANDLE, kFrameCount> backbuffer_rtvs_{};
    std::array<FrameContext, kFrameCount> frames_;

    ComPtr<ID3D12GraphicsCommandList4> frame_cmd_list_;
    std::vector<ComPtr<ID3D12GraphicsCommandList4>> more_lists_;
    std::vector<ID3D12GraphicsCommandList4*> playing_; // this picture's lists in their order
    ComPtr<ID3D12CommandAllocator> imm_cmd_alloc_;
    ComPtr<ID3D12GraphicsCommandList4> imm_cmd_list_;

    ComPtr<ID3D12QueryHeap> time_heap_;
    ComPtr<ID3D12Resource> time_readback_;
    uint64_t time_frequency_ = 0u;
    bool time_pending_[kFrameCount]{};
    float last_gpu_ms_ = 0.0f, waited_ms_ = 0.0f;
    static constexpr uint32_t kStages = 64u;
    ComPtr<ID3D12QueryHeap> stage_heap_;
    ComPtr<ID3D12Resource> stage_readback_;
    std::array<std::array<const char*, kStages>, kFrameCount> stage_names_{};
    std::array<uint32_t, kFrameCount> stage_count_{};

    ComPtr<ID3D12Fence> fence_;
    HANDLE fence_event_ = nullptr;
    uint64_t next_fence_value_ = 1u;
};

} // namespace turncoat::render::dx12

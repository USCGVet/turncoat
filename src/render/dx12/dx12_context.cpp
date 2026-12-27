#include "dx12_context.h"
#include "../../core/stage_clock.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace turncoat::render::dx12 {

UploadAllocation FrameContext::AllocUpload(uint64_t bytes, uint64_t alignment) {
    UploadAllocation out{};
    if (!upload_cpu_base || bytes == 0u) return out;
    const uint64_t align = std::max<uint64_t>(1u, alignment);
    const uint64_t aligned = (upload_cursor + (align - 1u)) & ~(align - 1u);
    if (aligned + bytes > kFrameUploadBytes) {
        return out;
    }
    out.cpu_ptr = upload_cpu_base + aligned;
    out.gpu_va = upload_gpu_base + aligned;
    out.offset = aligned;
    out.size = bytes;
    upload_cursor = aligned + bytes;
    return out;
}

bool Dx12Context::Init(HWND hwnd, uint32_t width, uint32_t height, bool enable_debug_layer, std::string* out_error) {
    Shutdown();
    width_ = std::max<uint32_t>(1u, width);
    height_ = std::max<uint32_t>(1u, height);
    debug_enabled_ = enable_debug_layer;

    UINT dxgi_flags = 0u;
    if (enable_debug_layer) {
        ComPtr<ID3D12Debug> dbg;
        if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&dbg))) && dbg) {
            dbg->EnableDebugLayer();
            ComPtr<ID3D12Debug1> dbg1;
            if (SUCCEEDED(dbg.As(&dbg1)) && dbg1) {
                dbg1->SetEnableSynchronizedCommandQueueValidation(TRUE);
            }
            dxgi_flags |= DXGI_CREATE_FACTORY_DEBUG;
        }
    }

    if (FAILED(CreateDXGIFactory2(dxgi_flags, IID_PPV_ARGS(&factory_))) || !factory_) {
        if (out_error) *out_error = "CreateDXGIFactory2 failed";
        return false;
    }

    // Query tearing support for unlocked 144+ Hz / RTX 4090 low-latency presentation
    BOOL allow_tearing = FALSE;
    if (SUCCEEDED(factory_->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &allow_tearing, sizeof(allow_tearing)))) {
        caps_.tearing_supported = (allow_tearing == TRUE);
    }

    // Select highest-performance hardware DX12 Ultimate adapter
    for (UINT i = 0; ; ++i) {
        ComPtr<IDXGIAdapter1> cand;
        if (factory_->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&cand)) == DXGI_ERROR_NOT_FOUND) {
            break;
        }
        DXGI_ADAPTER_DESC1 desc{};
        cand->GetDesc1(&desc);
        if (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) continue;

        ComPtr<ID3D12Device5> test_dev;
        if (SUCCEEDED(D3D12CreateDevice(cand.Get(), D3D_FEATURE_LEVEL_12_1, IID_PPV_ARGS(&test_dev))) && test_dev) {
            device_ = test_dev;
            cand.As(&adapter_);
            char name_utf8[256]{};
            WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, name_utf8, sizeof(name_utf8) - 1, nullptr, nullptr);
            caps_.adapter_name = name_utf8;
            caps_.dedicated_vram_mb = static_cast<uint64_t>(desc.DedicatedVideoMemory) / (1024ULL * 1024ULL);
            break;
        }
    }

    if (!device_) {
        if (out_error) *out_error = "No DirectX 12.1+ hardware GPU found";
        return false;
    }

    // Query DX12 Ultimate capabilities (SM 6.6 Bindless + DXR Tier 1.1)
    {
        D3D12_FEATURE_DATA_SHADER_MODEL sm{ D3D_SHADER_MODEL_6_8 };
        if (FAILED(device_->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &sm, sizeof(sm)))) {
            sm.HighestShaderModel = D3D_SHADER_MODEL_6_6;
            if (FAILED(device_->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &sm, sizeof(sm)))) {
                sm.HighestShaderModel = D3D_SHADER_MODEL_6_0;
                device_->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &sm, sizeof(sm));
            }
        }
        caps_.max_shader_model = sm.HighestShaderModel;

        D3D12_FEATURE_DATA_D3D12_OPTIONS opts{};
        if (SUCCEEDED(device_->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS, &opts, sizeof(opts)))) {
            caps_.binding_tier = opts.ResourceBindingTier;
        }
        caps_.supports_sm66_bindless = (caps_.max_shader_model >= D3D_SHADER_MODEL_6_6) &&
                                       (caps_.binding_tier >= D3D12_RESOURCE_BINDING_TIER_3);

        D3D12_FEATURE_DATA_D3D12_OPTIONS5 opts5{};
        if (SUCCEEDED(device_->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS5, &opts5, sizeof(opts5)))) {
            caps_.raytracing_tier = opts5.RaytracingTier;
            caps_.supports_dxr11 = (opts5.RaytracingTier >= D3D12_RAYTRACING_TIER_1_1);
        }
    }

    if (enable_debug_layer) {
        if (SUCCEEDED(device_.As(&info_queue_)) && info_queue_) {
            info_queue_->SetMuteDebugOutput(FALSE);
            // Filter out benign clear-value info noise while keeping ALL errors & corruptions strictly counted
            D3D12_MESSAGE_SEVERITY deny_sev[] = { D3D12_MESSAGE_SEVERITY_INFO };
            D3D12_INFO_QUEUE_FILTER flt{};
            flt.DenyList.NumSeverities = 1;
            flt.DenyList.pSeverityList = deny_sev;
            info_queue_->PushStorageFilter(&flt);
        }
    }

    // Create DIRECT and ASYNC COMPUTE command queues
    {
        D3D12_COMMAND_QUEUE_DESC qd{};
        qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
        qd.Priority = D3D12_COMMAND_QUEUE_PRIORITY_NORMAL;
        if (FAILED(device_->CreateCommandQueue(&qd, IID_PPV_ARGS(&direct_queue_)))) {
            if (out_error) *out_error = "CreateCommandQueue(DIRECT) failed";
            return false;
        }
        qd.Type = D3D12_COMMAND_LIST_TYPE_COMPUTE;
        device_->CreateCommandQueue(&qd, IID_PPV_ARGS(&compute_queue_));
    }

    // Create Fence + Win32 Event
    if (FAILED(device_->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence_)))) {
        if (out_error) *out_error = "CreateFence failed";
        return false;
    }
    fence_event_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!fence_event_) {
        if (out_error) *out_error = "CreateEventW failed";
        return false;
    }
    next_fence_value_ = 1u;

    // Create SwapChain (if hwnd provided; also works headless if hwnd == nullptr for offscreen tests!)
    if (hwnd) {
        DXGI_SWAP_CHAIN_DESC1 scd{};
        scd.Width = width_;
        scd.Height = height_;
        scd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        scd.SampleDesc.Count = 1;
        scd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        scd.BufferCount = kFrameCount;
        scd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        scd.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
        scd.Flags = caps_.tearing_supported ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0u;

        ComPtr<IDXGISwapChain1> sc1;
        if (FAILED(factory_->CreateSwapChainForHwnd(direct_queue_.Get(), hwnd, &scd, nullptr, nullptr, &sc1)) || !sc1) {
            if (out_error) *out_error = "CreateSwapChainForHwnd failed";
            return false;
        }
        factory_->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);
        if (FAILED(sc1.As(&swap_chain_)) || !swap_chain_) {
            if (out_error) *out_error = "SwapChain4 QueryInterface failed";
            return false;
        }
        cur_backbuffer_idx_ = swap_chain_->GetCurrentBackBufferIndex();
    }

    // Create swapchain RTV descriptor heap
    {
        D3D12_DESCRIPTOR_HEAP_DESC hd{};
        hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        hd.NumDescriptors = kFrameCount;
        hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        if (FAILED(device_->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&swap_rtv_heap_)))) {
            if (out_error) *out_error = "CreateDescriptorHeap(SwapRTV) failed";
            return false;
        }
        rtv_desc_size_ = device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    }

    if (!CreateBackBufferRtvs()) {
        if (out_error) *out_error = "CreateBackBufferRtvs failed";
        return false;
    }

    // Create triple-buffered FrameContexts + 64 MB persistent upload ring buffers
    for (uint32_t i = 0; i < kFrameCount; ++i) {
        auto& fc = frames_[i];
        if (FAILED(device_->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&fc.cmd_alloc)))) {
            if (out_error) *out_error = "CreateCommandAllocator(Frame) failed";
            return false;
        }

        D3D12_HEAP_PROPERTIES hp{};
        hp.Type = D3D12_HEAP_TYPE_UPLOAD;
        D3D12_RESOURCE_DESC rd{};
        rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        rd.Width = kFrameUploadBytes;
        rd.Height = 1;
        rd.DepthOrArraySize = 1;
        rd.MipLevels = 1;
        rd.SampleDesc.Count = 1;
        rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

        if (FAILED(device_->CreateCommittedResource(
                &hp, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_GENERIC_READ,
                nullptr, IID_PPV_ARGS(&fc.upload_heap)))) {
            if (out_error) *out_error = "CreateCommittedResource(UploadRing) failed";
            return false;
        }
        D3D12_RANGE read_none{ 0, 0 };
        if (FAILED(fc.upload_heap->Map(0, &read_none, reinterpret_cast<void**>(&fc.upload_cpu_base)))) {
            if (out_error) *out_error = "UploadRing Map failed";
            return false;
        }
        fc.upload_gpu_base = fc.upload_heap->GetGPUVirtualAddress();
        fc.upload_cursor = 0;
        fc.fence_value = 0;
    }

    // Create main frame command list (starts closed)
    if (FAILED(device_->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, frames_[0].cmd_alloc.Get(), nullptr, IID_PPV_ARGS(&frame_cmd_list_)))) {
        if (out_error) *out_error = "CreateCommandList(Frame) failed";
        return false;
    }
    frame_cmd_list_->Close();

    // Create one-shot immediate upload allocator & command list (starts closed)
    if (FAILED(device_->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&imm_cmd_alloc_))) ||
        FAILED(device_->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, imm_cmd_alloc_.Get(), nullptr, IID_PPV_ARGS(&imm_cmd_list_)))) {
        if (out_error) *out_error = "CreateCommandList(Immediate) failed";
        return false;
    }
    imm_cmd_list_->Close();

    initialized_ = true;
    std::printf("[DX12 Ultimate] GPU: %s (%llu MB VRAM) | SM 0x%X | Bindless=%s | DXR 1.1=%s | Tearing=%s\n",
                caps_.adapter_name.c_str(),
                static_cast<unsigned long long>(caps_.dedicated_vram_mb),
                static_cast<unsigned int>(caps_.max_shader_model),
                caps_.supports_sm66_bindless ? "YES" : "NO",
                caps_.supports_dxr11 ? "YES" : "NO",
                caps_.tearing_supported ? "YES" : "NO");
    return true;
}

bool Dx12Context::CreateBackBufferRtvs() {
    D3D12_CPU_DESCRIPTOR_HANDLE h = swap_rtv_heap_->GetCPUDescriptorHandleForHeapStart();
    for (uint32_t i = 0; i < kFrameCount; ++i) {
        if (swap_chain_) {
            if (FAILED(swap_chain_->GetBuffer(i, IID_PPV_ARGS(&backbuffers_[i])))) {
                return false;
            }
        } else {
            // Headless offscreen backbuffer fallback (for automated GPU tests without HWND)
            D3D12_HEAP_PROPERTIES hp{};
            hp.Type = D3D12_HEAP_TYPE_DEFAULT;
            D3D12_RESOURCE_DESC rd{};
            rd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            rd.Width = width_;
            rd.Height = height_;
            rd.DepthOrArraySize = 1;
            rd.MipLevels = 1;
            rd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            rd.SampleDesc.Count = 1;
            rd.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
            D3D12_CLEAR_VALUE cv{};
            cv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            if (FAILED(device_->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd,
                                                        D3D12_RESOURCE_STATE_PRESENT, &cv,
                                                        IID_PPV_ARGS(&backbuffers_[i])))) {
                return false;
            }
        }
        device_->CreateRenderTargetView(backbuffers_[i].Get(), nullptr, h);
        backbuffer_rtvs_[i] = h;
        h.ptr += rtv_desc_size_;
    }
    return true;
}

void Dx12Context::ReleaseBackBuffers() {
    for (auto& bb : backbuffers_) {
        bb.Reset();
    }
}

void Dx12Context::Resize(uint32_t width, uint32_t height) {
    if (!initialized_ || width == 0u || height == 0u) return;
    if (width == width_ && height == height_) return;

    WaitForGpu();
    ReleaseBackBuffers();

    width_ = width;
    height_ = height;

    if (swap_chain_) {
        const UINT flags = caps_.tearing_supported ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0u;
        swap_chain_->ResizeBuffers(kFrameCount, width_, height_, DXGI_FORMAT_R8G8B8A8_UNORM, flags);
        cur_backbuffer_idx_ = swap_chain_->GetCurrentBackBufferIndex();
    } else {
        cur_backbuffer_idx_ = 0u;
    }
    CreateBackBufferRtvs();
}

template <class Work> static float MsOf(const Work& work) {
    const auto before = std::chrono::steady_clock::now();
    work();
    return std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - before).count();
}

void Dx12Context::WaitForFenceValue(uint64_t value) {
    if (!fence_ || value == 0u) return;
    if (fence_->GetCompletedValue() < value) {
        fence_->SetEventOnCompletion(value, fence_event_);
        WaitForSingleObject(fence_event_, INFINITE);
    }
}

void Dx12Context::WaitForGpu() {
    if (!direct_queue_ || !fence_) return;
    const uint64_t val = next_fence_value_++;
    if (SUCCEEDED(direct_queue_->Signal(fence_.Get(), val))) {
        WaitForFenceValue(val);
    }
}

FrameContext& Dx12Context::BeginFrame(uint32_t& out_backbuffer_idx) {
    if (swap_chain_) {
        cur_backbuffer_idx_ = swap_chain_->GetCurrentBackBufferIndex();
    }
    out_backbuffer_idx = cur_backbuffer_idx_;
    FrameContext& fc = frames_[cur_backbuffer_idx_];
    waited_ms_ = MsOf([&] { WaitForFenceValue(fc.fence_value); });
    StageClock::Mark("waiting for the card");
    fc.retired_resources.clear();
    fc.cmd_alloc->Reset();
    fc.ResetUpload();
    frame_cmd_list_->Reset(fc.cmd_alloc.Get(), nullptr);
    playing_.assign(1u, frame_cmd_list_.Get());
    if (!time_heap_ && time_frequency_ == 0u) {
        D3D12_QUERY_HEAP_DESC qd{ D3D12_QUERY_HEAP_TYPE_TIMESTAMP, kFrameCount * 2u, 0u };
        D3D12_HEAP_PROPERTIES hp{};
        hp.Type = D3D12_HEAP_TYPE_READBACK;
        D3D12_RESOURCE_DESC rd{};
        rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        rd.Width = sizeof(uint64_t) * kFrameCount * 2u;
        rd.Height = 1u;
        rd.DepthOrArraySize = 1u;
        rd.MipLevels = 1u;
        rd.SampleDesc.Count = 1u;
        rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        if (FAILED(direct_queue_->GetTimestampFrequency(&time_frequency_)) ||
            FAILED(device_->CreateQueryHeap(&qd, IID_PPV_ARGS(&time_heap_))) ||
            FAILED(device_->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                    IID_PPV_ARGS(&time_readback_)))) {
            time_heap_.Reset();
            time_frequency_ = 1u;
        }
    }
    if (time_heap_) {
        const uint32_t q = cur_backbuffer_idx_ * 2u;
        if (time_pending_[cur_backbuffer_idx_]) {
            const D3D12_RANGE range{ q * sizeof(uint64_t), (q + 2u) * sizeof(uint64_t) };
            uint64_t* t = nullptr;
            if (SUCCEEDED(time_readback_->Map(0, &range, reinterpret_cast<void**>(&t))) && t) {
                if (t[q + 1u] > t[q]) last_gpu_ms_ = static_cast<float>(double(t[q + 1u] - t[q]) * 1000.0 / double(time_frequency_));
                const D3D12_RANGE none{ 0u, 0u };
                time_readback_->Unmap(0, &none);
            }
        }
        frame_cmd_list_->EndQuery(time_heap_.Get(), D3D12_QUERY_TYPE_TIMESTAMP, q);
    }
    BeginStages();
    return fc;
}

std::span<ID3D12GraphicsCommandList4* const> Dx12Context::MoreLists(uint32_t count) {
    FrameContext& fc = frames_[cur_backbuffer_idx_];
    const size_t before = playing_.size();
    while (more_lists_.size() < before - 1u + count) { // they begin closed
        ComPtr<ID3D12GraphicsCommandList4> list;
        if (FAILED(device_->CreateCommandList1(0, D3D12_COMMAND_LIST_TYPE_DIRECT, D3D12_COMMAND_LIST_FLAG_NONE, IID_PPV_ARGS(&list)))) return {};
        more_lists_.push_back(std::move(list));
    }
    while (fc.more_allocs.size() < before - 1u + count) {
        ComPtr<ID3D12CommandAllocator> alloc;
        if (FAILED(device_->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&alloc)))) return {};
        fc.more_allocs.push_back(std::move(alloc));
    }
    for (uint32_t i = 0u; i < count; ++i) {
        const size_t at = playing_.size() - 1u;
        fc.more_allocs[at]->Reset();
        more_lists_[at]->Reset(fc.more_allocs[at].Get(), nullptr);
        playing_.push_back(more_lists_[at].Get());
    }
    return std::span(playing_).subspan(before);
}

void Dx12Context::Stage(ID3D12GraphicsCommandList4* cmd, const char* name) {
    if (!StageClock::On()) return;
    StageClock::Mark(name);
    uint32_t& n = stage_count_[cur_backbuffer_idx_];
    if (!stage_heap_ || n == 0u || n >= kStages) return;
    cmd->EndQuery(stage_heap_.Get(), D3D12_QUERY_TYPE_TIMESTAMP, cur_backbuffer_idx_ * kStages + n);
    stage_names_[cur_backbuffer_idx_][n++] = name;
}

void Dx12Context::BeginStages() {
    if (!StageClock::On() || !time_heap_) return;
    if (!stage_heap_) {
        D3D12_QUERY_HEAP_DESC qd{ D3D12_QUERY_HEAP_TYPE_TIMESTAMP, kFrameCount * kStages, 0u };
        D3D12_HEAP_PROPERTIES hp{};
        hp.Type = D3D12_HEAP_TYPE_READBACK;
        D3D12_RESOURCE_DESC rd = time_readback_->GetDesc();
        rd.Width = sizeof(uint64_t) * kFrameCount * kStages;
        if (FAILED(device_->CreateQueryHeap(&qd, IID_PPV_ARGS(&stage_heap_))) ||
            FAILED(device_->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&stage_readback_)))) {
            stage_heap_.Reset();
            return;
        }
    }
    const uint32_t at = cur_backbuffer_idx_ * kStages;
    uint32_t& n = stage_count_[cur_backbuffer_idx_];
    uint64_t* t = nullptr;
    const D3D12_RANGE range{ at * sizeof(uint64_t), (at + n) * sizeof(uint64_t) };
    if (n > 1u && SUCCEEDED(stage_readback_->Map(0, &range, reinterpret_cast<void**>(&t))) && t) {
        for (uint32_t i = 1u; i < n; ++i) {
            StageClock::AddCard(stage_names_[cur_backbuffer_idx_][i], t[at + i] > t[at + i - 1u] ? double(t[at + i] - t[at + i - 1u]) * 1000.0 / double(time_frequency_) : 0.0);
        }
        const D3D12_RANGE none{ 0u, 0u };
        stage_readback_->Unmap(0, &none);
    }
    frame_cmd_list_->EndQuery(stage_heap_.Get(), D3D12_QUERY_TYPE_TIMESTAMP, at);
    n = 1u;
}

void Dx12Context::ExecuteAndPresent(ID3D12GraphicsCommandList4* cmd, bool vsync) {
    if (!cmd || !direct_queue_) return;
    if (const uint32_t n = stage_count_[cur_backbuffer_idx_]; stage_heap_ && n > 1u) {
        cmd->ResolveQueryData(stage_heap_.Get(), D3D12_QUERY_TYPE_TIMESTAMP, cur_backbuffer_idx_ * kStages, n, stage_readback_.Get(), cur_backbuffer_idx_ * kStages * sizeof(uint64_t));
    }
    if (time_heap_) {
        const uint32_t q = cur_backbuffer_idx_ * 2u;
        cmd->EndQuery(time_heap_.Get(), D3D12_QUERY_TYPE_TIMESTAMP, q + 1u);
        cmd->ResolveQueryData(time_heap_.Get(), D3D12_QUERY_TYPE_TIMESTAMP, q, 2u, time_readback_.Get(), q * sizeof(uint64_t));
        time_pending_[cur_backbuffer_idx_] = true;
    }
    for (ID3D12GraphicsCommandList4* list : playing_) list->Close();
    StageClock::Mark("closing the lists");
    std::vector<ID3D12CommandList*> lists(playing_.begin(), playing_.end());
    direct_queue_->ExecuteCommandLists(static_cast<UINT>(lists.size()), lists.data());
    StageClock::Mark("handing it to the card");

    if (swap_chain_) {
        const UINT sync_interval = vsync ? 1u : 0u;
        const UINT flags = (!vsync && caps_.tearing_supported) ? DXGI_PRESENT_ALLOW_TEARING : 0u;
        waited_ms_ += MsOf([&] { swap_chain_->Present(sync_interval, flags); });
    }
    StageClock::Mark("present");

    const uint64_t val = next_fence_value_++;
    direct_queue_->Signal(fence_.Get(), val);
    frames_[cur_backbuffer_idx_].fence_value = val;

    if (!swap_chain_) {
        cur_backbuffer_idx_ = (cur_backbuffer_idx_ + 1u) % kFrameCount;
    }
}

ID3D12GraphicsCommandList4* Dx12Context::BeginImmediate() {
    imm_cmd_alloc_->Reset();
    imm_cmd_list_->Reset(imm_cmd_alloc_.Get(), nullptr);
    return imm_cmd_list_.Get();
}

void Dx12Context::EndImmediateAndWait() {
    imm_cmd_list_->Close();
    ID3D12CommandList* lists[] = { imm_cmd_list_.Get() };
    direct_queue_->ExecuteCommandLists(1, lists);
    WaitForGpu();
}

uint32_t Dx12Context::GetValidationErrorCount() const {
    if (!info_queue_) return 0u;
    const UINT64 n = info_queue_->GetNumStoredMessagesAllowedByRetrievalFilter();
    uint32_t errs = 0u;
    for (UINT64 i = 0; i < n; ++i) {
        SIZE_T len = 0;
        info_queue_->GetMessage(i, nullptr, &len);
        if (len == 0) continue;
        std::vector<uint8_t> buf(len);
        auto* msg = reinterpret_cast<D3D12_MESSAGE*>(buf.data());
        if (SUCCEEDED(info_queue_->GetMessage(i, msg, &len))) {
            if (msg->Severity == D3D12_MESSAGE_SEVERITY_CORRUPTION ||
                msg->Severity == D3D12_MESSAGE_SEVERITY_ERROR) {
                ++errs;
            }
        }
    }
    return errs;
}

void Dx12Context::DumpDebugMessages() const {
    if (!info_queue_) return;
    const UINT64 n = info_queue_->GetNumStoredMessagesAllowedByRetrievalFilter();
    for (UINT64 i = 0; i < n; ++i) {
        SIZE_T len = 0;
        info_queue_->GetMessage(i, nullptr, &len);
        if (len == 0) continue;
        std::vector<uint8_t> buf(len);
        auto* msg = reinterpret_cast<D3D12_MESSAGE*>(buf.data());
        if (SUCCEEDED(info_queue_->GetMessage(i, msg, &len))) {
            const char* sev = (msg->Severity == D3D12_MESSAGE_SEVERITY_CORRUPTION) ? "CORRUPTION"
                : (msg->Severity == D3D12_MESSAGE_SEVERITY_ERROR) ? "ERROR"
                : (msg->Severity == D3D12_MESSAGE_SEVERITY_WARNING) ? "WARN" : "INFO";
            std::fprintf(stderr, "[D3D12 %s #%d] %s\n", sev, static_cast<int>(msg->ID),
                         msg->pDescription ? msg->pDescription : "");
        }
    }
}

void Dx12Context::Shutdown() {
    if (initialized_) {
        WaitForGpu();
    }
    for (auto& fc : frames_) {
        if (fc.upload_heap && fc.upload_cpu_base) {
            fc.upload_heap->Unmap(0, nullptr);
            fc.upload_cpu_base = nullptr;
        }
        fc.upload_heap.Reset();
        fc.cmd_alloc.Reset();
        fc.more_allocs.clear();
        fc.retired_resources.clear();
        fc.retired_bindless_descriptors.clear();
        fc.fence_value = 0;
    }
    imm_cmd_list_.Reset();
    imm_cmd_alloc_.Reset();
    frame_cmd_list_.Reset();
    playing_.clear();
    more_lists_.clear();
    ReleaseBackBuffers();
    swap_rtv_heap_.Reset();
    swap_chain_.Reset();
    if (fence_event_) {
        CloseHandle(fence_event_);
        fence_event_ = nullptr;
    }
    fence_.Reset();
    compute_queue_.Reset();
    direct_queue_.Reset();
    info_queue_.Reset();
    device_.Reset();
    adapter_.Reset();
    factory_.Reset();
    initialized_ = false;
}

} // namespace turncoat::render::dx12

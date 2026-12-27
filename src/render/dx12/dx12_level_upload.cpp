#include "dx12_level_upload.h"

#include "../../core/load_progress.h"

#include <algorithm>
#include <cstring>
#include <numeric>

namespace turncoat::render::dx12 {

namespace {

constexpr D3D12_RESOURCE_STATES kRead = D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER | D3D12_RESOURCE_STATE_INDEX_BUFFER | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;

uint64_t up_to(uint64_t at, uint64_t align) { return (at + align - 1u) / align * align; }

} // namespace

ComPtr<ID3D12Resource> Dx12LevelUpload::Make(D3D12_HEAP_TYPE heap, uint64_t bytes, D3D12_RESOURCE_FLAGS flags, D3D12_RESOURCE_STATES state) const {
    D3D12_HEAP_PROPERTIES hp{};
    hp.Type = heap;
    D3D12_RESOURCE_DESC rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    rd.Width = bytes;
    rd.Height = 1;
    rd.DepthOrArraySize = 1;
    rd.MipLevels = 1;
    rd.SampleDesc.Count = 1;
    rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    rd.Flags = flags;
    ComPtr<ID3D12Resource> r;
    device_->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd, state, nullptr, IID_PPV_ARGS(&r));
    return r;
}

ID3D12GraphicsCommandList4* Dx12LevelUpload::Begin(Dx12Context& ctx) {
    device_ = ctx.Device();
    queue_ = ctx.DirectQueue();
    if (!device_ || !queue_ || FAILED(device_->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence_)))) return nullptr;
    for (auto& l : lists_) {
        if (FAILED(device_->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&l.allocator)))) return nullptr;
        l.busy_until = 0u;
    }
    if (FAILED(device_->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, lists_[0].allocator.Get(), nullptr, IID_PPV_ARGS(&list_)))) return nullptr;
    sent_ = 0u;
    at_ = 0u;
    drawn_ = std::chrono::steady_clock::now();
    here_ = this;
    return list_.Get();
}

void Dx12LevelUpload::Wait(uint64_t value) {
    while (KeepShowing() && fence_->GetCompletedValue() < value) { // other programs may keep the graphics card busy for a while
        Sleep(1);
        if (std::chrono::steady_clock::now() - drawn_ < std::chrono::milliseconds(80)) continue;
        const Apart apart;
        KeepShowing()();
        drawn_ = std::chrono::steady_clock::now();
    }
    if (fence_->GetCompletedValue() < value) fence_->SetEventOnCompletion(value, nullptr); // returns when it is there
}

Dx12LevelUpload::Room Dx12LevelUpload::Staging(uint64_t bytes, uint64_t align) {
    if (bytes == 0u) return {};
    Breathe();
    if (bytes > kStagingBlock) {
        ComPtr<ID3D12Resource> own = Make(D3D12_HEAP_TYPE_UPLOAD, bytes, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_GENERIC_READ);
        const D3D12_RANGE none{ 0, 0 };
        Room r{ own.Get(), 0u, nullptr };
        if (!own || FAILED(own->Map(0, &none, reinterpret_cast<void**>(&r.cpu)))) return {};
        std::erase_if(once_, [&](const auto& o) { return o.second <= fence_->GetCompletedValue(); });
        once_.emplace_back(std::move(own), sent_ + 1u);
        return r;
    }
    if (writing_ && up_to(writing_->used, align) + bytes > writing_->resource->GetDesc().Width) writing_ = nullptr;
    if (!writing_) {
        // The list that reads the full blocks has to be on its way before one of them can come back
        for (StagingBlock& b : staging_) if (b.busy_until <= fence_->GetCompletedValue() && b.used == 0u) writing_ = &b;
        if (!writing_ && staging_.size() < kStagingBlocks) {
            StagingBlock b;
            b.resource = Make(D3D12_HEAP_TYPE_UPLOAD, kStagingBlock, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_GENERIC_READ);
            const D3D12_RANGE none{ 0, 0 };
            if (!b.resource || FAILED(b.resource->Map(0, &none, reinterpret_cast<void**>(&b.cpu)))) return {};
            staging_.reserve(kStagingBlocks);
            staging_.push_back(std::move(b));
            writing_ = &staging_.back();
        }
        if (!writing_) {
            Submit();
            StagingBlock* first = &staging_.front();
            for (StagingBlock& b : staging_) if (b.busy_until < first->busy_until) first = &b;
            Wait(first->busy_until);
            writing_ = first;
            writing_->used = 0u;
        }
    }
    const uint64_t offset = up_to(writing_->used, align);
    writing_->used = offset + bytes;
    return { writing_->resource.Get(), offset, writing_->cpu + offset };
}

bool Dx12LevelUpload::Shared(const void* data, uint64_t bytes, uint64_t align, Dx12Buffer& out) {
    align = std::lcm<uint64_t, uint64_t>(std::max<uint64_t>(align, 1u), 16u);
    if (shared_.empty() || up_to(shared_.back().used, align) + bytes > shared_.back().size) {
        SharedBlock b;
        b.size = std::max(kSharedBlock, bytes);
        b.resource = Make(D3D12_HEAP_TYPE_DEFAULT, b.size, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COMMON);
        if (!b.resource) return false;
        shared_.push_back(std::move(b));
    }
    const Room up = Staging(bytes, 16u);
    if (!up.cpu) return false;
    std::memcpy(up.cpu, data, static_cast<size_t>(bytes));
    SharedBlock& b = shared_.back();
    b.written = true; // a buffer becomes the target of a copy by itself, and nothing reads it before BuildShapes
    const uint64_t at = up_to(b.used, align);
    list_->CopyBufferRegion(b.resource.Get(), at, up.resource, up.offset, bytes);
    b.used = at + bytes;
    out.resource = b.resource;
    out.offset = at;
    out.gpu_va = b.resource->GetGPUVirtualAddress() + at;
    out.size_bytes = bytes;
    out.state = D3D12_RESOURCE_STATE_COMMON;
    return true;
}

bool Dx12LevelUpload::Shape(const D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS& inputs, std::vector<D3D12_RAYTRACING_GEOMETRY_DESC>&& geometries,
                            const D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO& needs, ComPtr<ID3D12Resource>& out, D3D12_GPU_VIRTUAL_ADDRESS& out_va) {
    constexpr uint64_t kAlign = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BYTE_ALIGNMENT;
    Breathe();
    const uint64_t bytes = up_to(needs.ResultDataMaxSizeInBytes, kAlign);
    if (!shapes_.resource || shapes_.used + bytes > shapes_.size) {
        shapes_.size = std::max(kShapeBlock, bytes);
        shapes_.used = 0u;
        shapes_.resource = Make(D3D12_HEAP_TYPE_DEFAULT, shapes_.size, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE);
        if (!shapes_.resource) return false;
    }
    out = shapes_.resource;
    out_va = shapes_.resource->GetGPUVirtualAddress() + shapes_.used;
    shapes_.used += bytes;
    pending_.push_back({ std::move(geometries), inputs.Flags, out_va, up_to(needs.ScratchDataSizeInBytes, kAlign) });
    return true;
}

void Dx12LevelUpload::BuildShapes() {
    if (pending_.empty()) return;
    std::vector<D3D12_RESOURCE_BARRIER> read;
    for (SharedBlock& b : shared_) {
        if (!b.written) continue;
        D3D12_RESOURCE_BARRIER r{};
        r.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        r.Transition = { b.resource.Get(), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, D3D12_RESOURCE_STATE_COPY_DEST, kRead };
        read.push_back(r);
    }
    if (!read.empty()) list_->ResourceBarrier(static_cast<UINT>(read.size()), read.data());
    if (!scratch_) scratch_ = Make(D3D12_HEAP_TYPE_DEFAULT, kScratch, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COMMON);
    D3D12_RESOURCE_BARRIER done{};
    done.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV; // of everything
    uint64_t used = 0u;
    for (const Pending& p : pending_) {
        D3D12_GPU_VIRTUAL_ADDRESS room = 0u;
        if (p.scratch > kScratch || !scratch_) {
            ComPtr<ID3D12Resource> own = Make(D3D12_HEAP_TYPE_DEFAULT, p.scratch, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COMMON);
            if (!own) continue;
            room = own->GetGPUVirtualAddress();
            once_.emplace_back(std::move(own), sent_ + 1u);
        } else {
            if (used + p.scratch > kScratch) {
                list_->ResourceBarrier(1, &done);
                used = 0u;
            }
            room = scratch_->GetGPUVirtualAddress() + used;
            used += p.scratch;
        }
        D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC d{};
        d.DestAccelerationStructureData = p.to;
        d.ScratchAccelerationStructureData = room;
        d.Inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
        d.Inputs.Flags = p.flags;
        d.Inputs.NumDescs = static_cast<UINT>(p.geometries.size());
        d.Inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
        d.Inputs.pGeometryDescs = p.geometries.data();
        list_->BuildRaytracingAccelerationStructure(&d, 0, nullptr);
    }
    list_->ResourceBarrier(1, &done);
    pending_.clear();
}

void Dx12LevelUpload::Close() {
    BuildShapes();
    list_->Close();
    ID3D12CommandList* lists[] = { list_.Get() };
    queue_->ExecuteCommandLists(1, lists);
    queue_->Signal(fence_.Get(), ++sent_);
    lists_[at_].busy_until = sent_;
    for (StagingBlock& b : staging_) {
        if (b.used == 0u) continue;
        b.busy_until = sent_;
        if (&b != writing_) b.used = 0u; // full: free again once the graphics card has read it
    }
    for (SharedBlock& b : shared_) b.written = false; // buffers fall back into the common state with the end of a list
}

void Dx12LevelUpload::Submit() {
    Close();
    at_ = (at_ + 1u) % kLists;
    Wait(lists_[at_].busy_until);
    lists_[at_].allocator->Reset();
    list_->Reset(lists_[at_].allocator.Get(), nullptr);
}

void Dx12LevelUpload::Breathe() {
    if (!KeepShowing()) return;
    if (std::chrono::steady_clock::now() - drawn_ < std::chrono::milliseconds(80)) return;
    Submit();
    const Apart apart;
    KeepShowing()();
    drawn_ = std::chrono::steady_clock::now();
}

void Dx12LevelUpload::End() {
    if (here_ != this) return;
    here_ = nullptr;
    Close();
    Wait(sent_);
    writing_ = nullptr;
    staging_.clear();
    once_.clear();
    shared_.clear();
    shapes_ = {};
    scratch_.Reset();
    list_.Reset();
    for (auto& l : lists_) l.allocator.Reset();
    fence_.Reset();
    device_.Reset();
}

} // namespace turncoat::render::dx12

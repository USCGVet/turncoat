#pragma once

// Copying a level to the graphics card. Making a buffer takes longer than filling it, and a level has tens of thousands of them: what the
// processor writes goes through a few big blocks that are used again and again, and meshes, which never change, share big blocks as well, like
// their shapes for the ray tracing. What has been written so far can be sent at any time, so the loading screen goes on in between.

#include "dx12_context.h"
#include "dx12_resources.h"

#include <chrono>
#include <cstdint>
#include <vector>

namespace turncoat::render::dx12 {

class Dx12LevelUpload {
public:
    // Of the thread that is between Begin and End, null everywhere else. The builders of dx12_resources.h and BuildBlas ask for it.
    static Dx12LevelUpload* Here() { return here_; }

    // While one of these lives, this thread makes its resources one by one again: for things that stay longer than the level
    class Apart {
    public:
        Apart() : was_(here_) { here_ = nullptr; }
        ~Apart() { here_ = was_; }
        Apart(const Apart&) = delete;
        Apart& operator=(const Apart&) = delete;
    private:
        Dx12LevelUpload* was_;
    };

    Dx12LevelUpload() = default;
    ~Dx12LevelUpload() { End(); }
    ID3D12GraphicsCommandList4* Begin(Dx12Context& ctx); // the list for everything, until End; null = no room or no device
    void End();                                          // returns when the graphics card has finished
    // Between two resources, and every Staging and Shape does it by itself: when it is time for a picture of the loading screen, sends
    // what there is and lets the app draw it
    void Breathe();

    struct Room {
        ID3D12Resource* resource = nullptr;
        uint64_t offset = 0u;
        uint8_t* cpu = nullptr;
    };
    Room Staging(uint64_t bytes, uint64_t align);        // for one copy on the list
    // A buffer that nobody writes to afterwards; `align` so that it can start on a whole element
    bool Shared(const void* data, uint64_t bytes, uint64_t align, Dx12Buffer& out);
    // Room for a shape of the ray tracing, which is built with the next Submit at the latest
    bool Shape(const D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS& inputs, std::vector<D3D12_RAYTRACING_GEOMETRY_DESC>&& geometries,
               const D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO& needs, ComPtr<ID3D12Resource>& out, D3D12_GPU_VIRTUAL_ADDRESS& out_va);

private:
    static constexpr uint64_t kStagingBlock = 64ull << 20, kSharedBlock = 32ull << 20, kShapeBlock = 32ull << 20, kScratch = 32ull << 20;
    static constexpr uint32_t kStagingBlocks = 4u, kLists = 4u;

    struct StagingBlock { ComPtr<ID3D12Resource> resource; uint8_t* cpu = nullptr; uint64_t used = 0u, busy_until = 0u; };
    struct SharedBlock { ComPtr<ID3D12Resource> resource; uint64_t size = 0u, used = 0u; bool written = false; }; // on the open list
    struct ShapeBlock { ComPtr<ID3D12Resource> resource; uint64_t size = 0u, used = 0u; };
    struct Pending {
        std::vector<D3D12_RAYTRACING_GEOMETRY_DESC> geometries;
        D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAGS flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_NONE;
        D3D12_GPU_VIRTUAL_ADDRESS to = 0u;
        uint64_t scratch = 0u;
    };

    ComPtr<ID3D12Resource> Make(D3D12_HEAP_TYPE heap, uint64_t bytes, D3D12_RESOURCE_FLAGS flags, D3D12_RESOURCE_STATES state) const;
    void Wait(uint64_t value);
    void BuildShapes();
    void Close();
    void Submit();                                       // the list goes on empty

    static inline thread_local Dx12LevelUpload* here_ = nullptr;
    ComPtr<ID3D12Device5> device_;
    ID3D12CommandQueue* queue_ = nullptr;
    ComPtr<ID3D12GraphicsCommandList4> list_;
    struct { ComPtr<ID3D12CommandAllocator> allocator; uint64_t busy_until = 0u; } lists_[kLists];
    ComPtr<ID3D12Fence> fence_;
    uint64_t sent_ = 0u;
    uint32_t at_ = 0u;
    std::vector<StagingBlock> staging_;
    StagingBlock* writing_ = nullptr;
    std::vector<std::pair<ComPtr<ID3D12Resource>, uint64_t>> once_; // too big for a block, and until when they are read
    std::vector<SharedBlock> shared_; // the last one is being filled; the buffers in them keep them alive
    ShapeBlock shapes_;
    ComPtr<ID3D12Resource> scratch_;
    std::vector<Pending> pending_;
    std::chrono::steady_clock::time_point drawn_{};
};

// Room for one copy: from the level's blocks between Begin and End, a resource of its own in `keepalive` everywhere else
Dx12LevelUpload::Room StagingRoom(ID3D12Device* device, std::vector<ComPtr<ID3D12Resource>>& keepalive, uint64_t bytes, uint64_t align);

} // namespace turncoat::render::dx12

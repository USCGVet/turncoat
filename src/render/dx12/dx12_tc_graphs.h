#pragma once
// DX12 side of the materials of TC levels: one pixel shader for each of TC's shader graphs. They are built in the
// background and kept in the user's cache; until one is ready its things are drawn with the general shader of the level.

#include "../asked_first.h"
#include "../../core/types.h"
#include "dx12_descriptors.h"
#include "dx12_resources.h"
#include "dx12_shaders.h"

#include <array>
#include <atomic>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace turncoat { struct TcGraphData; struct TcGraphCode; }

namespace turncoat::render::dx12 {

class Dx12TcGraphs {
public:
    ~Dx12TcGraphs() { Stop(); }
    // `base` = shader text up to and including that of level geometry; `picture` = bindless number of a level texture, 0 = none
    void LoadLevel(ID3D12Device* device, ID3D12RootSignature* root, ID3D12GraphicsCommandList* cmd, Dx12DescriptorManager& descs,
                   std::vector<ComPtr<ID3D12Resource>>& staging, const LoadedLevel& level, const std::string& base,
                   const std::function<uint32_t(int32_t texture)>& picture);
    void ReleaseLevel(Dx12DescriptorManager& descs);
    float Ready() const { return code_count_ == 0u ? 1.0f : static_cast<float>(done_.load()) / static_cast<float>(code_count_); }

    // Pipeline of a material, null = not ready yet, draw it plainly. Its shaders want Row(material) in p2, Table() in f0.x
    // and in p3 whether the mesh brings its own GraphVertexData in the second vertex stream. For TcGraphCode::ground the
    // second choice is not about sides: false = the ground mesh itself, true = something that lies on it
    ID3D12PipelineState* Pipeline(int32_t material, bool two_sided) const {
        if (material < 0 || static_cast<size_t>(material) >= rows_.size()) return nullptr;
        const size_t code = code_of_[static_cast<size_t>(material)];
        ID3D12PipelineState* ready = pipelines_[code * 2u + (two_sided ? 1u : 0u)].load(std::memory_order_acquire);
        if (!ready) turn_.Ask(code);
        return ready;
    }
    uint32_t Row(int32_t material) const { return rows_[static_cast<size_t>(material)]; }
    uint32_t Table() const { return table_.srv_index; }
    // Second vertex stream for meshes without one
    D3D12_VERTEX_BUFFER_VIEW NoExtra() const { return { nothing_.gpu_va, 16u, 0u }; }

    // The complete shader text of one graph; `vertex` = for the vertex shader of TcGraphCode::scatter
    static std::string Source(const std::string& base, const std::string& frame, const TcGraphCode& code, bool vertex);

private:
    void Stop();

    std::vector<uint32_t> rows_, code_of_;
    std::unique_ptr<std::atomic<ID3D12PipelineState*>[]> pipelines_; // two for each graph: back faces hidden, both sides
    size_t code_count_ = 0u;
    std::shared_ptr<const TcGraphData> data_;
    std::string base_, frame_; // see TcGraphFrame
    Dx12Buffer table_, nothing_;
    std::array<Dx12Texture, 3> plain_;
    std::vector<std::thread> workers_;
    AskedFirst turn_;
    std::atomic<uint32_t> done_{ 0u };
    std::atomic<bool> stop_{ false };
    std::mutex mutex_;
    std::condition_variable all_done_;
};

} // namespace turncoat::render::dx12

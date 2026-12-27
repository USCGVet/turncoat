#pragma once
// DX12 side of the painted ground of TC levels: the ground mesh in TC's own material, edges of paths and tracks on it,
// and what is strewn over it.

#include "../../core/tc_ground_data.h"
#include "../tc_scatter.h"
#include "dx12_context.h"
#include "dx12_resources.h"

#include <functional>
#include <memory>
#include <vector>

namespace turncoat { struct LoadedLevel; struct TcGraphData; }

namespace turncoat::render::dx12 {

class Dx12TcGraphs;

class Dx12TcGround {
public:
    // `ground` = the vertices of the ground mesh, `side` in each row; the first row lies in the north
    void LoadLevel(ID3D12Device* device, ID3D12GraphicsCommandList* cmd, std::vector<ComPtr<ID3D12Resource>>& staging, const LoadedLevel& level,
                   const TcGroundVertex* ground, uint32_t side);
    void ReleaseLevel(Dx12DescriptorManager& descs);
    bool Active() const { return data_ != nullptr; }
    // After craters: puts everything back on the ground. `upload` copies bytes to a place in the buffer
    void Settle(ID3D12GraphicsCommandList* cmd, const TcGroundVertex* ground,
                const std::function<void(ID3D12Resource* to, uint64_t offset, const void* bytes, uint64_t size)>& upload);
    // Grass and litter there have to grow anew
    void Dug(const Vec3& at, float radius) { scatter_.Forget(at, radius); }
    void SetShareOfScatter(float share) { scatter_.SetShare(share); }
    // Draws the ground mesh, whose buffers the caller has bound, and then what lies on it. False: the material is not ready,
    // nothing was drawn. `push` hands material row and table to the shaders
    bool Draw(ID3D12GraphicsCommandList* cmd, const Dx12TcGraphs& graphs, uint32_t index_count, const std::function<void(uint32_t row, uint32_t table)>& push) const;
    // Grass, flowers, leaves and litter around the camera
    void DrawScatter(ID3D12GraphicsCommandList* cmd, FrameContext& fc, const Dx12TcGraphs& graphs, const Vec3& eye, const Mat4& view_proj, const TcGroundVertex* ground,
                     const std::function<void(uint32_t row, uint32_t table)>& push);

private:
    void Lay(const TcGroundVertex* ground);
    std::shared_ptr<const TcGraphData> data_;
    std::vector<TcGroundVertex> vertices_;
    Dx12Buffer vb_, ib_, far_vb_, far_ib_, scatter_vb_, scatter_ib_;
    TcScatter scatter_;
    float half_ = 512.0f;
    uint32_t side_ = 0u;
};

} // namespace turncoat::render::dx12

#include "dx12_tc_ground.h"

#include "../../core/tc_graph_data.h"
#include "dx12_tc_graphs.h"

#include <cstring>

namespace turncoat::render::dx12 {

void Dx12TcGround::ReleaseLevel(Dx12DescriptorManager& descs) {
    data_.reset();
    vertices_.clear();
    for (Dx12Buffer* b : { &vb_, &ib_, &far_vb_, &far_ib_, &scatter_vb_, &scatter_ib_ }) b->Release(descs);
    scatter_.SetLevel(nullptr, {}, true);
}

void Dx12TcGround::Lay(const TcGroundVertex* ground) {
    TcLayOnGround(vertices_.data(), vertices_.size(), half_, side_, true,
                   [&](uint32_t x, uint32_t z) -> const TcGroundVertex& { return ground[static_cast<size_t>(side_ - 1u - z) * side_ + x]; });
}

void Dx12TcGround::LoadLevel(ID3D12Device* device, ID3D12GraphicsCommandList* cmd, std::vector<ComPtr<ID3D12Resource>>& staging, const LoadedLevel& level,
                              const TcGroundVertex* ground, uint32_t side) {
    data_ = level.tc_graphs && level.tc_graphs->ground.material >= 0 && side >= 2u ? level.tc_graphs : nullptr;
    scatter_.SetLevel(data_, level.terrain, true);
    if (scatter_.Active()) {
        const TcScatterData& s = data_->scatter;
        CreateDefaultBufferWithData(device, cmd, staging, s.vertices.data(), s.vertices.size() * sizeof(TcGroundVertex), D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER, scatter_vb_);
        CreateDefaultBufferWithData(device, cmd, staging, s.indices.data(), s.indices.size() * sizeof(uint32_t), D3D12_RESOURCE_STATE_INDEX_BUFFER, scatter_ib_);
    }
    if (data_ && !data_->ground.far_indices.empty()) {
        const TcGroundData& g = data_->ground;
        CreateDefaultBufferWithData(device, cmd, staging, g.far_vertices.data(), g.far_vertices.size() * sizeof(TcGroundVertex), D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER, far_vb_);
        CreateDefaultBufferWithData(device, cmd, staging, g.far_indices.data(), g.far_indices.size() * sizeof(uint32_t), D3D12_RESOURCE_STATE_INDEX_BUFFER, far_ib_);
    }
    if (!data_ || data_->ground.indices.empty()) return;
    half_ = level.terrain.world_size_x * 0.5f;
    side_ = side;
    vertices_ = data_->ground.vertices;
    Lay(ground);
    CreateDefaultBufferWithData(device, cmd, staging, vertices_.data(), vertices_.size() * sizeof(TcGroundVertex), D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER, vb_);
    CreateDefaultBufferWithData(device, cmd, staging, data_->ground.indices.data(), data_->ground.indices.size() * sizeof(uint32_t), D3D12_RESOURCE_STATE_INDEX_BUFFER, ib_);
}

void Dx12TcGround::Settle(ID3D12GraphicsCommandList* cmd, const TcGroundVertex* ground,
                           const std::function<void(ID3D12Resource* to, uint64_t offset, const void* bytes, uint64_t size)>& upload) {
    if (!data_ || !vb_.valid()) return;
    const std::vector<TcGroundVertex> before = vertices_;
    Lay(ground);
    constexpr size_t kBlock = 256u;
    bool open = false;
    const D3D12_RESOURCE_STATES state = vb_.state;
    for (size_t i = 0u; i < vertices_.size(); i += kBlock) {
        const size_t n = std::min(kBlock, vertices_.size() - i);
        if (std::memcmp(&before[i], &vertices_[i], n * sizeof(TcGroundVertex)) == 0) continue;
        if (!open) vb_.Transition(cmd, D3D12_RESOURCE_STATE_COPY_DEST);
        open = true;
        upload(vb_.resource.Get(), i * sizeof(TcGroundVertex), &vertices_[i], n * sizeof(TcGroundVertex));
    }
    if (open) vb_.Transition(cmd, state);
}

bool Dx12TcGround::Draw(ID3D12GraphicsCommandList* cmd, const Dx12TcGraphs& graphs, uint32_t index_count, const std::function<void(uint32_t row, uint32_t table)>& push) const {
    if (!data_) return false;
    ID3D12PipelineState* pso = graphs.Pipeline(data_->ground.material, false);
    if (!pso) return false;
    cmd->SetPipelineState(pso);
    push(graphs.Row(data_->ground.material), graphs.Table());
    cmd->DrawIndexedInstanced(index_count, 1u, 0u, 0, 0u);
    if (far_vb_.valid() && far_ib_.valid()) {
        const D3D12_VERTEX_BUFFER_VIEW v{ far_vb_.gpu_va, static_cast<UINT>(far_vb_.size_bytes), sizeof(TcGroundVertex) };
        const D3D12_INDEX_BUFFER_VIEW i{ far_ib_.gpu_va, static_cast<UINT>(far_ib_.size_bytes), DXGI_FORMAT_R32_UINT };
        cmd->IASetVertexBuffers(0u, 1u, &v);
        cmd->IASetIndexBuffer(&i);
        cmd->DrawIndexedInstanced(static_cast<uint32_t>(data_->ground.far_indices.size()), 1u, 0u, 0, 0u);
    }
    if (!vb_.valid() || !ib_.valid()) return true;
    const D3D12_VERTEX_BUFFER_VIEW v{ vb_.gpu_va, static_cast<UINT>(vb_.size_bytes), sizeof(TcGroundVertex) };
    const D3D12_INDEX_BUFFER_VIEW i{ ib_.gpu_va, static_cast<UINT>(ib_.size_bytes), DXGI_FORMAT_R32_UINT };
    cmd->IASetVertexBuffers(0u, 1u, &v);
    cmd->IASetIndexBuffer(&i);
    for (const TcGroundPiece& p : data_->ground.pieces) {
        ID3D12PipelineState* lying = graphs.Pipeline(p.material, true);
        if (!lying) continue;
        cmd->SetPipelineState(lying);
        push(graphs.Row(p.material), graphs.Table());
        cmd->DrawIndexedInstanced(p.index_count, 1u, p.first_index, 0, 0u);
    }
    return true;
}

void Dx12TcGround::DrawScatter(ID3D12GraphicsCommandList* cmd, FrameContext& fc, const Dx12TcGraphs& graphs, const Vec3& eye, const Mat4& view_proj, const TcGroundVertex* ground,
                                const std::function<void(uint32_t row, uint32_t table)>& push) {
    if (!data_ || !scatter_.Active() || !scatter_vb_.valid() || !scatter_ib_.valid()) return;
    const std::vector<TcScatterInstance>& seen = scatter_.Collect(eye, view_proj, ground);
    if (seen.empty()) return;
    const UploadAllocation copies = fc.AllocUpload(seen.size() * sizeof(TcScatterInstance), 16u);
    if (!copies.cpu_ptr) return;
    std::memcpy(copies.cpu_ptr, seen.data(), seen.size() * sizeof(TcScatterInstance));
    const D3D12_VERTEX_BUFFER_VIEW v[2] = { { scatter_vb_.gpu_va, static_cast<UINT>(scatter_vb_.size_bytes), sizeof(TcGroundVertex) },
                                            { copies.gpu_va, static_cast<UINT>(seen.size() * sizeof(TcScatterInstance)), sizeof(TcScatterInstance) } };
    const D3D12_INDEX_BUFFER_VIEW i{ scatter_ib_.gpu_va, static_cast<UINT>(scatter_ib_.size_bytes), DXGI_FORMAT_R32_UINT };
    cmd->IASetVertexBuffers(0u, 2u, v);
    cmd->IASetIndexBuffer(&i);
    for (const TcScatter::Batch& b : scatter_.Batches()) {
        const TcScatterKind& k = data_->scatter.kinds[b.kind];
        ID3D12PipelineState* pso = graphs.Pipeline(k.material, true);
        if (!pso) continue;
        cmd->SetPipelineState(pso);
        push(graphs.Row(k.material), graphs.Table());
        cmd->DrawIndexedInstanced(k.index_count, b.count, k.first_index, 0, b.first);
    }
}

} // namespace turncoat::render::dx12

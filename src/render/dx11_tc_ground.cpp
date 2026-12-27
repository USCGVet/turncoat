#include "dx11_tc_ground.h"

#include "../core/tc_graph_data.h"
#include "dx11_tc_graphs.h"

#include <cstring>

namespace turncoat::render {

void Dx11TcGround::LoadLevel(ID3D11Device* device, const LoadedLevel& level, const TcGroundVertex* ground, uint32_t side) {
    data_ = level.tc_graphs && level.tc_graphs->ground.material >= 0 ? level.tc_graphs : nullptr;
    vertices_.clear();
    vb_.Reset();
    ib_.Reset();
    far_vb_.Reset();
    far_ib_.Reset();
    const auto make = [&](const void* bytes, size_t size, UINT bind, ComPtr<ID3D11Buffer>& out) {
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth = static_cast<UINT>(size);
        bd.Usage = D3D11_USAGE_IMMUTABLE;
        bd.BindFlags = bind;
        const D3D11_SUBRESOURCE_DATA init{ bytes, 0u, 0u };
        out.Reset();
        device->CreateBuffer(&bd, &init, &out);
    };
    if (data_ && side >= 2u && !data_->ground.far_indices.empty()) {
        make(data_->ground.far_vertices.data(), data_->ground.far_vertices.size() * sizeof(TcGroundVertex), D3D11_BIND_VERTEX_BUFFER, far_vb_);
        make(data_->ground.far_indices.data(), data_->ground.far_indices.size() * sizeof(uint32_t), D3D11_BIND_INDEX_BUFFER, far_ib_);
    }
    scatter_.SetLevel(side >= 2u ? data_ : nullptr, level.terrain, false);
    if (scatter_.Active()) {
        const TcScatterData& s = data_->scatter;
        make(s.vertices.data(), s.vertices.size() * sizeof(TcGroundVertex), D3D11_BIND_VERTEX_BUFFER, scatter_vb_);
        make(s.indices.data(), s.indices.size() * sizeof(uint32_t), D3D11_BIND_INDEX_BUFFER, scatter_ib_);
        D3D11_SAMPLER_DESC sd{};
        sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
        sd.MaxLOD = D3D11_FLOAT32_MAX;
        device->CreateSamplerState(&sd, &scatter_wrap_);
        D3D11_RASTERIZER_DESC rd{};
        rd.FillMode = D3D11_FILL_SOLID;
        rd.CullMode = D3D11_CULL_NONE;
        rd.DepthClipEnable = TRUE;
        device->CreateRasterizerState(&rd, &scatter_raster_);
        D3D11_DEPTH_STENCIL_DESC dd{};
        dd.DepthEnable = TRUE;
        dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
        dd.DepthFunc = D3D11_COMPARISON_LESS;
        device->CreateDepthStencilState(&dd, &scatter_depth_);
    }
    if (!data_ || data_->ground.indices.empty() || side < 2u) return;
    half_ = level.terrain.world_size_x * 0.5f;
    side_ = side;
    vertices_ = data_->ground.vertices;
    TcLayOnGround(vertices_.data(), vertices_.size(), half_, side_, false, [&](uint32_t x, uint32_t z) -> const TcGroundVertex& { return ground[static_cast<size_t>(z) * side_ + x]; });
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = static_cast<UINT>(vertices_.size() * sizeof(TcGroundVertex));
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    const D3D11_SUBRESOURCE_DATA v{ vertices_.data(), 0u, 0u }, i{ data_->ground.indices.data(), 0u, 0u };
    device->CreateBuffer(&bd, &v, &vb_);
    bd = {};
    bd.ByteWidth = static_cast<UINT>(data_->ground.indices.size() * sizeof(uint32_t));
    bd.Usage = D3D11_USAGE_IMMUTABLE;
    bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
    device->CreateBuffer(&bd, &i, &ib_);
    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    rd.DepthBias = -48;
    rd.SlopeScaledDepthBias = -1.2f;
    rd.DepthBiasClamp = -0.002f;
    device->CreateRasterizerState(&rd, &lying_raster_);
    D3D11_DEPTH_STENCIL_DESC dd{};
    dd.DepthEnable = TRUE;
    dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
    dd.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
    device->CreateDepthStencilState(&dd, &lying_depth_);
}

void Dx11TcGround::Settle(ID3D11DeviceContext* ctx, const TcGroundVertex* ground) {
    if (!vb_) return;
    TcLayOnGround(vertices_.data(), vertices_.size(), half_, side_, false, [&](uint32_t x, uint32_t z) -> const TcGroundVertex& { return ground[static_cast<size_t>(z) * side_ + x]; });
    D3D11_MAPPED_SUBRESOURCE m{};
    if (FAILED(ctx->Map(vb_.Get(), 0u, D3D11_MAP_WRITE_DISCARD, 0u, &m))) return;
    std::memcpy(m.pData, vertices_.data(), vertices_.size() * sizeof(TcGroundVertex));
    ctx->Unmap(vb_.Get(), 0u);
}

bool Dx11TcGround::Draw(ID3D11DeviceContext* ctx, Dx11TcGraphs& graphs, UINT index_count) {
    if (!data_) return false;
    graphs.Unbind();
    if (!graphs.BindGround(ctx, data_->ground.material)) return false;
    ctx->DrawIndexed(index_count, 0u, 0);
    const UINT stride = sizeof(TcGroundVertex), offset = 0u;
    if (far_vb_ && far_ib_) {
        ctx->IASetVertexBuffers(0u, 1u, far_vb_.GetAddressOf(), &stride, &offset);
        ctx->IASetIndexBuffer(far_ib_.Get(), DXGI_FORMAT_R32_UINT, 0u);
        ctx->DrawIndexed(static_cast<UINT>(data_->ground.far_indices.size()), 0u, 0);
    }
    if (vb_ && ib_) {
        ctx->IASetVertexBuffers(0u, 1u, vb_.GetAddressOf(), &stride, &offset);
        ctx->IASetIndexBuffer(ib_.Get(), DXGI_FORMAT_R32_UINT, 0u);
        ctx->RSSetState(lying_raster_.Get());
        ctx->OMSetDepthStencilState(lying_depth_.Get(), 0u);
        for (const TcGroundPiece& p : data_->ground.pieces) if (graphs.BindGround(ctx, p.material)) ctx->DrawIndexed(p.index_count, p.first_index, 0);
    }
    graphs.Unbind();
    return true;
}

void Dx11TcGround::DrawScatter(ID3D11DeviceContext* ctx, Dx11TcGraphs& graphs, const Vec3& eye, const Mat4& view_proj, const TcGroundVertex* ground) {
    if (!data_ || !scatter_.Active() || !scatter_vb_ || !scatter_ib_) return;
    const std::vector<TcScatterInstance>& seen = scatter_.Collect(eye, view_proj, ground);
    if (seen.empty()) return;
    if (copies_room_ < seen.size()) {
        ComPtr<ID3D11Device> device;
        ctx->GetDevice(&device);
        copies_room_ = seen.size() + seen.size() / 2u + 256u;
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth = static_cast<UINT>(copies_room_ * sizeof(TcScatterInstance));
        bd.Usage = D3D11_USAGE_DYNAMIC;
        bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        copies_.Reset();
        if (FAILED(device->CreateBuffer(&bd, nullptr, &copies_))) { copies_room_ = 0u; return; }
    }
    D3D11_MAPPED_SUBRESOURCE m{};
    if (FAILED(ctx->Map(copies_.Get(), 0u, D3D11_MAP_WRITE_DISCARD, 0u, &m))) return;
    std::memcpy(m.pData, seen.data(), seen.size() * sizeof(TcScatterInstance));
    ctx->Unmap(copies_.Get(), 0u);

    ID3D11Buffer* const buffers[2] = { scatter_vb_.Get(), copies_.Get() };
    const UINT strides[2] = { sizeof(TcGroundVertex), sizeof(TcScatterInstance) }, offsets[2] = {};
    ctx->IASetVertexBuffers(0u, 2u, buffers, strides, offsets);
    ctx->IASetIndexBuffer(scatter_ib_.Get(), DXGI_FORMAT_R32_UINT, 0u);
    ctx->VSSetSamplers(0u, 1u, scatter_wrap_.GetAddressOf());
    ctx->RSSetState(scatter_raster_.Get());
    ctx->OMSetDepthStencilState(scatter_depth_.Get(), 0u);
    graphs.Unbind();
    for (const TcScatter::Batch& b : scatter_.Batches()) {
        const TcScatterKind& k = data_->scatter.kinds[b.kind];
        if (graphs.BindScatter(ctx, k.material)) ctx->DrawIndexedInstanced(k.index_count, b.count, k.first_index, 0, b.first);
    }
    graphs.Unbind();
}

} // namespace turncoat::render

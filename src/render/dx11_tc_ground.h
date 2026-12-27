#pragma once
// DX11 side of the painted ground of TC levels: the ground mesh in TC's own material, edges of paths and tracks on it,
// and what is strewn over it.

#include "../core/tc_ground_data.h"
#include "tc_scatter.h"

#include <d3d11.h>
#include <memory>
#include <wrl/client.h>

namespace turncoat { struct LoadedLevel; struct TcGraphData; }

namespace turncoat::render {

class Dx11TcGraphs;

class Dx11TcGround {
public:
    // `ground` = the vertices of the ground mesh, `side` in each row
    void LoadLevel(ID3D11Device* device, const LoadedLevel& level, const TcGroundVertex* ground, uint32_t side);
    // After craters: puts everything back on the ground
    void Settle(ID3D11DeviceContext* ctx, const TcGroundVertex* ground);
    // Grass and litter there have to grow anew
    void Dug(const Vec3& at, float radius) { scatter_.Forget(at, radius); }
    void SetShareOfScatter(float share) { scatter_.SetShare(share); }
    // Draws the ground mesh, whose buffers and layout the caller has bound, and then what lies on it. False: the material is
    // not ready, nothing was drawn. Changes shaders, vertex and index buffers, depth and rasterizer state
    bool Draw(ID3D11DeviceContext* ctx, Dx11TcGraphs& graphs, UINT index_count);
    // Grass, flowers, leaves and litter around the camera. Changes shaders, input layout, buffers, depth and rasterizer state
    void DrawScatter(ID3D11DeviceContext* ctx, Dx11TcGraphs& graphs, const Vec3& eye, const Mat4& view_proj, const TcGroundVertex* ground);

private:
    template <class T> using ComPtr = Microsoft::WRL::ComPtr<T>;
    std::shared_ptr<const TcGraphData> data_;
    std::vector<TcGroundVertex> vertices_;
    ComPtr<ID3D11Buffer> vb_, ib_, far_vb_, far_ib_;
    ComPtr<ID3D11RasterizerState> lying_raster_;
    ComPtr<ID3D11DepthStencilState> lying_depth_;
    TcScatter scatter_;
    ComPtr<ID3D11Buffer> scatter_vb_, scatter_ib_, copies_;
    ComPtr<ID3D11SamplerState> scatter_wrap_;
    ComPtr<ID3D11RasterizerState> scatter_raster_;
    ComPtr<ID3D11DepthStencilState> scatter_depth_;
    size_t copies_room_ = 0u;
    float half_ = 512.0f;
    uint32_t side_ = 0u;
};

} // namespace turncoat::render

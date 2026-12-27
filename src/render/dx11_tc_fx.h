#pragma once
// DX11 side of the TC effects: draws RenderFrameData::fx. The calls stand in the order of a frame.

#include "../core/types.h"

#include <windows.h>
#include <d3d11.h>
#include <wrl/client.h>

#include <functional>
#include <string>
#include <vector>

namespace turncoat::render {

class Dx11TcFx {
public:
    using Compile = std::function<bool(const std::string& source, const char* entry, const char* profile, Microsoft::WRL::ComPtr<ID3DBlob>& out)>;
    bool CreatePipelines(ID3D11Device* device, const Compile& compile);
    void LoadLevel(ID3D11Device* device, const LoadedLevel& level);
    void SetAnisotropy(ID3D11Device* device, uint32_t most);

    void BeginFrame(ID3D11DeviceContext* ctx, const RenderFrameData& frame);
    bool Active() const { return active_; }
    // Only a few effects on a map that is not from TC (TcFxFrame::guest)
    bool Guest() const { return active_ && guest_; }

    struct Scene {
        ID3D11RenderTargetView* color = nullptr;
        ID3D11DepthStencilView* depth = nullptr;
        ID3D11ShaderResourceView* depth_srv = nullptr;   // the same picture, cannot be read while it is bound for drawing
        ID3D11Texture2D* depth_tex = nullptr;
        ID3D11ShaderResourceView* shadows = nullptr;
        ID3D11SamplerState* shadow_sampler = nullptr;
        ID3D11Buffer* frame_constants = nullptr;         // b0
        ID3D11Buffer* light_constants = nullptr;         // b4
        std::function<ID3D11ShaderResourceView*(int32_t)> level_texture;
    };
    // After the level, before soldiers and everything else that moves. Leaves shaders and states changed.
    void DrawMarks(ID3D11DeviceContext* ctx, const Scene& scene);
    // After everything solid
    void DrawShade(ID3D11DeviceContext* ctx, const Scene& scene);
    // Among the see-through things; depth_copy = the solid world
    void DrawParticles(ID3D11DeviceContext* ctx, const Scene& scene, ID3D11ShaderResourceView* depth_copy);
    // How far things have moved on the screen: xy = beyond what the camera did, z = 1 if it moves, w = 1 if xy is known
    ID3D11ShaderResourceView* DrawMotion(ID3D11DeviceContext* ctx, const Scene& scene, ID3D11ShaderResourceView* depth_copy, const Mat4& last_view_proj);

private:
    template <class T> using ComPtr = Microsoft::WRL::ComPtr<T>;
    struct Rows {
        ComPtr<ID3D11Buffer> buffer;
        ComPtr<ID3D11ShaderResourceView> srv;
        uint32_t room = 0u;
    };
    struct Constants {
        float first[4] = {};
        Mat4 now{}, last{};
    };
    void Upload(ID3D11DeviceContext* ctx, Rows& rows, const void* data, size_t count, uint32_t stride);
    void SetConstants(ID3D11DeviceContext* ctx, const Constants& c);
    void Bind(ID3D11DeviceContext* ctx, const Scene& scene, ID3D11ShaderResourceView* depth);
    void Unbind(ID3D11DeviceContext* ctx);
    bool MakePictures(uint32_t w, uint32_t h, DXGI_FORMAT depth_format);

    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11VertexShader> quad_vs_, decal_vs_, person_vs_, full_vs_;
    ComPtr<ID3D11PixelShader> quad_ps_, decal_ps_, shade_ps_, mask_ps_, motion_ps_, zero_ps_;
    ComPtr<ID3D11RasterizerState> both_sides_, far_sides_;
    ComPtr<ID3D11DepthStencilState> no_depth_, behind_, in_front_;
    ComPtr<ID3D11BlendState> premultiplied_, over_, replace_, particles_, alpha_only_;
    ComPtr<ID3D11SamplerState> aniso_;
    static constexpr uint32_t kMostAnisotropy = 8u;
    ComPtr<ID3D11Buffer> constants_;
    ComPtr<ID3D11ShaderResourceView> sheet_, normals_;
    Rows quads_, decals_, balls_, people_;
    ComPtr<ID3D11Texture2D> still_, motion_;
    ComPtr<ID3D11ShaderResourceView> still_srv_, motion_srv_;
    ComPtr<ID3D11RenderTargetView> motion_rtv_;
    uint32_t w_ = 0u, h_ = 0u;
    DXGI_FORMAT depth_format_ = DXGI_FORMAT_UNKNOWN;

    bool active_ = false, guest_ = false;
    bool have_still_ = false;
    uint32_t quad_count_ = 0u, person_count_ = 0u;
    struct Batch { int32_t color, normals, extra; uint32_t first, count; };
    std::vector<Batch> batches_;
};

} // namespace turncoat::render

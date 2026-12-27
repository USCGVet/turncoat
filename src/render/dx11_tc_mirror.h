#pragma once
// Contact shade and mirror images of TC levels on DX11, both read from the picture itself; DX12 traces rays for them.
// What is drawn leaves next to its colour where it faces and how much of its light comes from all around and out of the
// reflection cubes (B3Out in dx11_tc_hlsl.h), so shade takes nothing from the sun. Smooth surfaces are drawn without
// a mirror image; it is added here, from the picture or, where that does not show it, from the light of the level.
// What hangs over the ground (cars, benches) brings its own shade, see tc_ground_shade.h.

#include "tc_ground_shade.h"

#include <windows.h>
#include <d3d11.h>
#include <wrl/client.h>

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace turncoat::render {

class Dx11TcMirror {
public:
    using Compile = std::function<bool(const std::string& source, const char* entry, const char* profile, Microsoft::WRL::ComPtr<ID3DBlob>& out)>;
    bool CreatePipelines(ID3D11Device* device, const Compile& compile);

    void LoadLevel(const LoadedLevel& level);
    bool StandsOnGround(int32_t mesh) const { return mesh >= 0 && static_cast<size_t>(mesh) < ground_.map_of_mesh.size() && ground_.map_of_mesh[static_cast<size_t>(mesh)] >= 0; }
    // Something of the level that stands in or near the picture, for the next DrawShade: axes and place of its matrix
    void AddThing(int32_t mesh, const Vec3& x, const Vec3& y, const Vec3& z, const Vec3& at, float dist);

    struct Scene {
        ID3D11RenderTargetView* color = nullptr;
        ID3D11DepthStencilView* depth = nullptr;
        ID3D11ShaderResourceView* depth_srv = nullptr;
        ID3D11Buffer* frame_constants = nullptr;         // b0
        uint32_t width = 0u, height = 0u;
    };
    // Start of the frame's picture: makes and empties what the level draws into
    void Begin(ID3D11DeviceContext* ctx, const Scene& scene);
    // Before everything whose shader fills all of B3Out. For anything else the caller binds the colour alone
    void BindAll(ID3D11DeviceContext* ctx, const Scene& scene);
    // After everything solid. Both leave shaders, states and targets changed
    void DrawShade(ID3D11DeviceContext* ctx, const Scene& scene, bool wanted);
    // After the sky; picture = a copy of the colour so far, scene.depth_srv must not be bound for drawing
    void DrawMirrors(ID3D11DeviceContext* ctx, const Scene& scene, ID3D11ShaderResourceView* picture);

private:
    template <class T> using ComPtr = Microsoft::WRL::ComPtr<T>;
    struct Picture {
        ComPtr<ID3D11Texture2D> tex;
        ComPtr<ID3D11ShaderResourceView> srv;                // all sizes
        std::vector<ComPtr<ID3D11ShaderResourceView>> each;  // one size
        std::vector<ComPtr<ID3D11RenderTargetView>> rtv;
    };
    bool MakePicture(Picture& p, uint32_t w, uint32_t h, DXGI_FORMAT format, uint32_t sizes, bool generated);
    bool MakePictures(uint32_t w, uint32_t h);
    void Setup(ID3D11DeviceContext* ctx, const Scene& scene);
    void DrawThings(ID3D11DeviceContext* ctx, const Scene& scene);
    void Pass(ID3D11DeviceContext* ctx, ID3D11PixelShader* shader, ID3D11RenderTargetView* to, uint32_t w, uint32_t h, float x = 0.0f, float y = 0.0f);

    static constexpr uint32_t kSpanSizes = 6u;
    static constexpr uint32_t kSoftSizes = 6u;
    static constexpr size_t kMostThings = 512u;
    struct Thing { // MrThing in the shader
        Vec4 at, x, y, z, u, v, up, map;
    };

    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11VertexShader> full_vs_, thing_vs_;
    ComPtr<ID3D11PixelShader> shade_ps_, smooth_ps_, apply_ps_, span_ps_, soft_ps_, mirror_ps_, thing_ps_;
    ComPtr<ID3D11RasterizerState> raster_;
    ComPtr<ID3D11DepthStencilState> no_depth_;
    ComPtr<ID3D11BlendState> replace_, multiply_, add_, darkest_;
    ComPtr<ID3D11Buffer> constants_;
    Picture normal_, mirror_, parts_;
    Picture shade_[2];
    Picture span_, soft_;
    GroundShade ground_;
    ComPtr<ID3D11ShaderResourceView> ground_srv_, things_srv_;
    ComPtr<ID3D11Buffer> things_buffer_;
    std::vector<Thing> things_;
    uint32_t w_ = 0u, h_ = 0u;
    bool ready_ = false; // the pictures of this frame are there
};

} // namespace turncoat::render

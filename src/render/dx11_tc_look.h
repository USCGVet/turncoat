#pragma once
// DX11 side of the look of TC levels: textures, lamps and constants of TcLook at the registers tc_look_hlsl.h names,
// and the picture chain of tc_post.h.

#include "tc_look.h"
#include "tc_post.h"

#include <windows.h>
#include <d3d11.h>
#include <wrl/client.h>

#include <array>
#include <functional>
#include <string>
#include <vector>

namespace turncoat::render {

class Dx11TcLook final : public TcPostDevice {
public:
    using Compile = std::function<bool(const std::string& source, const char* entry, const char* profile, Microsoft::WRL::ComPtr<ID3DBlob>& out)>;
    bool CreatePipelines(ID3D11Device* device, const Compile& compile);
    void LoadLevel(ID3D11Device* device, const LoadedLevel& level);

    // Start of a frame: blends the look at the camera, uploads it and binds it for all pixel shaders
    void BeginFrame(ID3D11DeviceContext* ctx, const RenderFrameData& frame, uint32_t width, uint32_t height);
    bool Active() const { return active_; }

    struct Pictures {
        ID3D11ShaderResourceView* scene = nullptr;
        ID3D11ShaderResourceView* depth = nullptr;       // the world without the held weapon
        ID3D11ShaderResourceView* near_depth = nullptr;  // the held weapon alone
        ID3D11Resource* output = nullptr;                // R8G8B8A8, gets the finished picture
    };
    void RunPost(ID3D11DeviceContext* ctx, const Pictures& pictures, uint32_t width, uint32_t height);

    TcLook look;

    // TcPostDevice
    bool Target(int id, uint32_t w, uint32_t h, uint32_t dxgi_format) override;
    void Run(TcPostShader shader, std::initializer_list<int> in, std::initializer_list<int> out, const float (&k)[8], uint32_t w, uint32_t h) override;
    void ReadBack(int id) override;

private:
    template <class T> using ComPtr = Microsoft::WRL::ComPtr<T>;
    struct Picture {
        ComPtr<ID3D11Texture2D> tex;
        ComPtr<ID3D11ShaderResourceView> srv;
        ComPtr<ID3D11UnorderedAccessView> uav;
        uint32_t w = 0u, h = 0u, format = 0u;
    };
    ID3D11ShaderResourceView* InputOf(int id) const;

    ComPtr<ID3D11Device> device_;
    std::vector<ComPtr<ID3D11ShaderResourceView>> textures_;
    ComPtr<ID3D11ShaderResourceView> instances_, lamp_cells_, lamp_indices_, lamps_srv_, walls_srv_;
    ComPtr<ID3D11Buffer> walls_;
    uint32_t walls_cap_ = 0u, walls_seen_ = 0u;
    ComPtr<ID3D11Buffer> lamps_;
    uint32_t lamps_cap_ = 0u;
    ComPtr<ID3D11Buffer> constants_, post_constants_;
    ComPtr<ID3D11SamplerState> clamp_, wrap_;
    std::array<ComPtr<ID3D11ComputeShader>, kPostShaderCount> post_;
    std::array<Picture, kOwnMax> targets_;
    static constexpr uint32_t kReadbacks = 4u;
    std::array<ComPtr<ID3D11Texture2D>, kReadbacks> readback_;
    std::array<bool, kReadbacks> readback_filled_{};
    uint32_t readback_next_ = 0u;

    bool active_ = false;
    std::array<ID3D11ShaderResourceView*, kLookSlotCount> bound_{};
    ID3D11DeviceContext* ctx_ = nullptr; // only while the picture chain runs
    Pictures pictures_{};
};

} // namespace turncoat::render

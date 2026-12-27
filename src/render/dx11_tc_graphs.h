#pragma once
// DX11 side of the materials of TC levels: one pixel shader for each of TC's shader graphs. They are built in the
// background and kept in the user's cache; until one is ready its things are drawn with the general shader of the level.

#include "asked_first.h"
#include "dx11_tc_look.h"

#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>

namespace turncoat { struct TcGraphData; struct TcGraphCode; }

namespace turncoat::render {

class Dx11TcGraphs {
public:
    using Compile = Dx11TcLook::Compile;
    using Picture = std::function<ID3D11ShaderResourceView*(int32_t texture)>; // also for TcGraphMaterial::kWhite and the like

    ~Dx11TcGraphs() { Stop(); }
    // `base` = shader text up to and including that of level geometry
    void LoadLevel(ID3D11Device* device, const LoadedLevel& level, const std::string& base, const Compile& compile, const Picture& picture);
    // Sets shader, textures and numbers of a material; false: not ready yet, draw it plainly. See-through materials write
    // colour times opacity
    bool Bind(ID3D11DeviceContext* ctx, int32_t material);
    float Ready() const { return shader_count_ == 0u ? 1.0f : static_cast<float>(done_.load()) / static_cast<float>(shader_count_); }
    void Unbind() { bound_ = nullptr; }
    // The same for the ground mesh and what lies on it (TcGraphCode::ground), with its vertex shader
    bool BindGround(ID3D11DeviceContext* ctx, int32_t material);
    // And for things strewn over the ground (TcGraphCode::scatter), with vertex shader and input layout. The vertex shader
    // reads the textures too: it wants a sampler that repeats in its first slot
    bool BindScatter(ID3D11DeviceContext* ctx, int32_t material);

    // The complete shader text of one graph; `vertex` = for the vertex shader of TcGraphCode::scatter
    static std::string Source(const std::string& base, const std::string& frame, const TcGraphCode& code, bool vertex);

private:
    void Stop();
    template <class T> using ComPtr = Microsoft::WRL::ComPtr<T>;
    struct Material {
        ComPtr<ID3D11Buffer> numbers;
        std::vector<ID3D11ShaderResourceView*> textures;
        uint32_t code = 0u;
    };
    std::vector<Material> materials_;
    std::unique_ptr<std::atomic<ID3D11PixelShader*>[]> shaders_;
    size_t shader_count_ = 0u;
    std::atomic<ID3D11VertexShader*> ground_vs_{ nullptr }, scatter_vs_{ nullptr };
    std::atomic<ID3D11InputLayout*> scatter_layout_{ nullptr };
    std::shared_ptr<const TcGraphData> data_;
    std::string base_, frame_; // see TcGraphFrame
    std::vector<std::thread> workers_;
    AskedFirst turn_;
    std::atomic<uint32_t> done_{ 0u };
    std::atomic<bool> stop_{ false };
    std::mutex mutex_;
    std::condition_variable all_done_;
    ID3D11PixelShader* bound_ = nullptr;
};

} // namespace turncoat::render

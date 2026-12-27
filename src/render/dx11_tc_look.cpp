#include "dx11_tc_look.h"

#include "../core/load_progress.h"
#include "tc_look_hlsl.h"
#include "tc_post_hlsl.h"

#include <algorithm>
#include <cstring>

namespace turncoat::render {

using Microsoft::WRL::ComPtr;

namespace {

ComPtr<ID3D11ShaderResourceView> make_texture(ID3D11Device* device, const TcLookTexture& t) {
    using T = TcLookTexture;
    ComPtr<ID3D11ShaderResourceView> srv;
    const uint32_t slices = t.kind == T::Array || t.kind == T::Cube ? t.d : 1u;
    if (t.parts.size() != static_cast<size_t>(slices) * t.mips || t.w == 0u || t.h == 0u) return srv;
    std::vector<D3D11_SUBRESOURCE_DATA> init(t.parts.size());
    for (size_t i = 0u; i < init.size(); ++i) {
        init[i].pSysMem = t.parts[i].data;
        init[i].SysMemPitch = t.parts[i].row_bytes;
        init[i].SysMemSlicePitch = t.parts[i].row_bytes * t.parts[i].rows;
    }
    D3D11_SHADER_RESOURCE_VIEW_DESC v{};
    v.Format = static_cast<DXGI_FORMAT>(t.dxgi_format);
    ComPtr<ID3D11Resource> tex;
    if (t.kind == T::Volume) {
        D3D11_TEXTURE3D_DESC d{};
        d.Width = t.w;
        d.Height = t.h;
        d.Depth = t.d;
        d.MipLevels = t.mips;
        d.Format = v.Format;
        d.Usage = D3D11_USAGE_IMMUTABLE;
        d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        ComPtr<ID3D11Texture3D> t3;
        if (FAILED(device->CreateTexture3D(&d, init.data(), &t3))) return srv;
        tex = t3;
        v.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE3D;
        v.Texture3D.MipLevels = t.mips;
    } else {
        D3D11_TEXTURE2D_DESC d{};
        d.Width = t.w;
        d.Height = t.h;
        d.MipLevels = t.mips;
        d.ArraySize = slices;
        d.Format = v.Format;
        d.SampleDesc.Count = 1;
        d.Usage = D3D11_USAGE_IMMUTABLE;
        d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        if (t.kind == T::Cube) d.MiscFlags = D3D11_RESOURCE_MISC_TEXTURECUBE;
        ComPtr<ID3D11Texture2D> t2;
        if (FAILED(device->CreateTexture2D(&d, init.data(), &t2))) return srv;
        tex = t2;
        if (t.kind == T::Cube) {
            v.ViewDimension = D3D11_SRV_DIMENSION_TEXTURECUBE;
            v.TextureCube.MipLevels = t.mips;
        } else if (t.kind == T::Array) {
            v.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
            v.Texture2DArray.MipLevels = t.mips;
            v.Texture2DArray.ArraySize = slices;
        } else {
            v.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
            v.Texture2D.MipLevels = t.mips;
        }
    }
    device->CreateShaderResourceView(tex.Get(), &v, &srv);
    return srv;
}

// A structured buffer and its view; without data it can be rewritten every frame
ComPtr<ID3D11ShaderResourceView> make_buffer(ID3D11Device* device, const void* data, uint32_t count, uint32_t stride, ComPtr<ID3D11Buffer>* keep = nullptr) {
    ComPtr<ID3D11ShaderResourceView> srv;
    if (count == 0u) return srv;
    D3D11_BUFFER_DESC d{};
    d.ByteWidth = count * stride;
    d.Usage = data ? D3D11_USAGE_IMMUTABLE : D3D11_USAGE_DYNAMIC;
    d.CPUAccessFlags = data ? 0u : D3D11_CPU_ACCESS_WRITE;
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    d.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    d.StructureByteStride = stride;
    D3D11_SUBRESOURCE_DATA init{ data, 0, 0 };
    ComPtr<ID3D11Buffer> b;
    if (FAILED(device->CreateBuffer(&d, data ? &init : nullptr, &b))) return srv;
    D3D11_SHADER_RESOURCE_VIEW_DESC v{};
    v.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
    v.Buffer.NumElements = count;
    device->CreateShaderResourceView(b.Get(), &v, &srv);
    if (keep) *keep = b;
    return srv;
}

void write(ID3D11DeviceContext* ctx, ID3D11Buffer* b, const void* data, size_t bytes) {
    D3D11_MAPPED_SUBRESOURCE m{};
    if (b && bytes && SUCCEEDED(ctx->Map(b, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
        std::memcpy(m.pData, data, bytes);
        ctx->Unmap(b, 0);
    }
}

} // namespace

bool Dx11TcLook::CreatePipelines(ID3D11Device* device, const Compile& compile) {
    device_ = device;
    const std::string post = std::string(tchlsl::kTcLookHLSL) + "\n" + tchlsl::kTcPostHLSL;
    for (uint32_t i = 0u; i < kPostShaderCount; ++i) {
        ComPtr<ID3DBlob> code;
        if (!compile(post, kTcPostEntry[i], "cs_5_0", code) ||
            FAILED(device->CreateComputeShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &post_[i]))) return false;
    }
    D3D11_BUFFER_DESC d{};
    d.Usage = D3D11_USAGE_DYNAMIC;
    d.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    d.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    d.ByteWidth = sizeof(TcLookConstants);
    if (FAILED(device->CreateBuffer(&d, nullptr, &constants_))) return false;
    d.ByteWidth = 32u;
    if (FAILED(device->CreateBuffer(&d, nullptr, &post_constants_))) return false;
    D3D11_SAMPLER_DESC s{};
    s.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    s.AddressU = s.AddressV = s.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    s.ComparisonFunc = D3D11_COMPARISON_NEVER;
    s.MaxLOD = D3D11_FLOAT32_MAX;
    if (FAILED(device->CreateSamplerState(&s, &clamp_))) return false;
    s.AddressU = s.AddressV = s.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    return SUCCEEDED(device->CreateSamplerState(&s, &wrap_));
}

void Dx11TcLook::LoadLevel(ID3D11Device* device, const LoadedLevel& level) {
    device_ = device;
    textures_.clear();
    instances_.Reset();
    lamp_cells_.Reset();
    lamp_indices_.Reset();
    readback_filled_.fill(false);
    active_ = false;
    look.SetLevel(level);
    if (!look.HasData()) return;
    for (const TcLookTexture& t : look.Textures()) {
        ShowIfDue();
        textures_.push_back(make_texture(device, t));
    }
    instances_ = make_buffer(device, look.instances.data(), static_cast<uint32_t>(look.instances.size()), sizeof(TcBakedLight::Instance));
    lamp_cells_ = make_buffer(device, look.lamp_cells.data(), static_cast<uint32_t>(look.lamp_cells.size()), 4u);
    lamp_indices_ = make_buffer(device, look.lamp_indices.data(), static_cast<uint32_t>(look.lamp_indices.size()), 4u);
}

void Dx11TcLook::BeginFrame(ID3D11DeviceContext* ctx, const RenderFrameData& frame, uint32_t width, uint32_t height) {
    active_ = look.HasData() && look.Active(frame) && instances_ && lamp_cells_ && lamp_indices_;
    TcLookConstants c{};
    bound_.fill(nullptr);
    if (active_) {
        // The oldest measurement that has arrived; the graphics card is never waited for
        for (uint32_t k = 0u; k < kReadbacks; ++k) {
            const uint32_t i = (readback_next_ + k) % kReadbacks;
            D3D11_MAPPED_SUBRESOURCE m{};
            if (!readback_filled_[i] || FAILED(ctx->Map(readback_[i].Get(), 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &m))) continue;
            float v[2] = {};
            std::memcpy(v, m.pData, sizeof(v));
            ctx->Unmap(readback_[i].Get(), 0);
            readback_filled_[i] = false;
            if (v[0] > 0.0f && v[0] < 1e6f) look.SetMeasuredLuminance(v[0], v[1]);
        }
        look.Update(frame, width, height);
        c = look.constants;
        const uint32_t n = static_cast<uint32_t>(std::max<size_t>(1u, look.lamps.size()));
        if (!lamps_srv_ || n > lamps_cap_) {
            lamps_srv_ = make_buffer(device_.Get(), nullptr, n, sizeof(TcLampGpu), &lamps_);
            lamps_cap_ = n;
        }
        write(ctx, lamps_.Get(), look.lamps.data(), look.lamps.size() * sizeof(TcLampGpu));
        if (!walls_srv_ || walls_seen_ != look.walls_version) {
            const uint32_t rows = static_cast<uint32_t>(std::max<size_t>(1u, look.walls.size()));
            if (!walls_srv_ || rows > walls_cap_) {
                walls_cap_ = rows + 256u;
                walls_srv_ = make_buffer(device_.Get(), nullptr, walls_cap_, sizeof(Vec4), &walls_);
            }
            write(ctx, walls_.Get(), look.walls.data(), look.walls.size() * sizeof(Vec4));
            walls_seen_ = look.walls_version;
        }
        for (uint32_t s = 0u; s < kLookSlotCount; ++s) {
            const int32_t t = look.TextureOf(static_cast<TcLookSlot>(s));
            if (t >= 0 && static_cast<size_t>(t) < textures_.size()) bound_[s] = textures_[static_cast<size_t>(t)].Get();
        }
        bound_[kLookInstances] = instances_.Get();
        bound_[kLookLamps] = lamps_srv_.Get();
        bound_[kLookLampCells] = lamp_cells_.Get();
        bound_[kLookLampIndices] = lamp_indices_.Get();
    }
    // Other levels get zeros, which switches the look off in every shader
    write(ctx, constants_.Get(), &c, sizeof(c));
    ID3D11Buffer* cb = constants_.Get();
    ID3D11SamplerState* samplers[2] = { clamp_.Get(), wrap_.Get() };
    ctx->PSSetConstantBuffers(5, 1, &cb);
    ctx->PSSetSamplers(8, 2, samplers);
    ctx->PSSetShaderResources(kLookFirstRegister, kLookSlotCount, bound_.data());
    ctx->PSSetShaderResources(kLookWallsRegister, 1, walls_srv_.GetAddressOf());
    // Smoke is lit at its corners
    ctx->VSSetConstantBuffers(5, 1, &cb);
    ctx->VSSetSamplers(8, 2, samplers);
    ctx->VSSetShaderResources(kLookFirstRegister, kLookSlotCount, bound_.data());
}

void Dx11TcLook::RunPost(ID3D11DeviceContext* ctx, const Pictures& pictures, uint32_t width, uint32_t height) {
    ctx_ = ctx;
    pictures_ = pictures;
    ID3D11Buffer* cb[2] = { constants_.Get(), post_constants_.Get() };
    ID3D11SamplerState* samplers[2] = { clamp_.Get(), wrap_.Get() };
    ctx->CSSetConstantBuffers(5, 2, cb);
    ctx->CSSetSamplers(8, 2, samplers);
    ctx->CSSetShaderResources(kLookFirstRegister, kLookSlotCount, bound_.data());
    // A swap chain picture cannot be written by compute shaders, so the last one goes into a picture of the same format
    const int last = kOwn + kOwnMax - 1;
    if (Target(last, width, height, DXGI_FORMAT_R8G8B8A8_UNORM)) {
        RunTcPost(*this, look, width, height);
        ctx->CopyResource(pictures.output, targets_[static_cast<size_t>(last - kOwn)].tex.Get());
    }
    ctx->CSSetShader(nullptr, nullptr, 0);
    ctx_ = nullptr;
}

ID3D11ShaderResourceView* Dx11TcLook::InputOf(int id) const {
    switch (id) {
    case kScene: return pictures_.scene;
    case kDepth: return pictures_.depth;
    case kNearDepth: return pictures_.near_depth;
    default: return id >= kOwn && id < kOwn + kOwnMax ? targets_[static_cast<size_t>(id - kOwn)].srv.Get() : nullptr;
    }
}

bool Dx11TcLook::Target(int id, uint32_t w, uint32_t h, uint32_t dxgi_format) {
    if (id < kOwn || id >= kOwn + kOwnMax) return false;
    Picture& p = targets_[static_cast<size_t>(id - kOwn)];
    if (p.uav && p.w == w && p.h == h && p.format == dxgi_format) return true;
    p = Picture{};
    D3D11_TEXTURE2D_DESC d{};
    d.Width = w;
    d.Height = h;
    d.MipLevels = 1;
    d.ArraySize = 1;
    d.Format = static_cast<DXGI_FORMAT>(dxgi_format);
    d.SampleDesc.Count = 1;
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
    if (FAILED(device_->CreateTexture2D(&d, nullptr, &p.tex)) ||
        FAILED(device_->CreateShaderResourceView(p.tex.Get(), nullptr, &p.srv)) ||
        FAILED(device_->CreateUnorderedAccessView(p.tex.Get(), nullptr, &p.uav))) {
        p = Picture{};
        return false;
    }
    p.w = w;
    p.h = h;
    p.format = dxgi_format;
    return true;
}

void Dx11TcLook::Run(TcPostShader shader, std::initializer_list<int> in, std::initializer_list<int> out, const float (&k)[8], uint32_t w, uint32_t h) {
    write(ctx_, post_constants_.Get(), k, sizeof(k));
    ID3D11ShaderResourceView* srv[6] = {};
    UINT n = 0u;
    for (int id : in) if (n < 6u) srv[n++] = InputOf(id);
    ID3D11UnorderedAccessView* uav[2] = {};
    n = 0u;
    for (int id : out) {
        if (n == 2u) break;
        const int at = id == kOutput ? kOwnMax - 1 : id - kOwn;
        uav[n++] = at >= 0 && at < kOwnMax ? targets_[static_cast<size_t>(at)].uav.Get() : nullptr;
    }
    ctx_->CSSetShaderResources(0, 6, srv);
    ctx_->CSSetUnorderedAccessViews(0, 2, uav, nullptr);
    ctx_->CSSetShader(post_[shader].Get(), nullptr, 0);
    ctx_->Dispatch((w + 7u) / 8u, (h + 7u) / 8u, 1);
    ID3D11ShaderResourceView* no_srv[6] = {};
    ID3D11UnorderedAccessView* no_uav[2] = {};
    ctx_->CSSetUnorderedAccessViews(0, 2, no_uav, nullptr);
    ctx_->CSSetShaderResources(0, 6, no_srv);
}

void Dx11TcLook::ReadBack(int id) {
    if (id < kOwn || id >= kOwn + kOwnMax) return;
    const Picture& p = targets_[static_cast<size_t>(id - kOwn)];
    if (!p.tex) return;
    ComPtr<ID3D11Texture2D>& to = readback_[readback_next_];
    if (!to) {
        D3D11_TEXTURE2D_DESC d{};
        p.tex->GetDesc(&d);
        d.Usage = D3D11_USAGE_STAGING;
        d.BindFlags = 0;
        d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        if (FAILED(device_->CreateTexture2D(&d, nullptr, &to))) return;
    }
    ctx_->CopyResource(to.Get(), p.tex.Get());
    readback_filled_[readback_next_] = true;
    readback_next_ = (readback_next_ + 1u) % kReadbacks;
}

} // namespace turncoat::render

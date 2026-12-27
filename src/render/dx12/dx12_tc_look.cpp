#include "dx12_tc_look.h"

#include "dx12_tc_hlsl.h"
#include "dx12_level_upload.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace turncoat::render::dx12 {

namespace {

uint32_t float_to_half(float f) {
    const uint32_t x = std::bit_cast<uint32_t>(f), sign = (x >> 16) & 0x8000u;
    const int e = static_cast<int>((x >> 23) & 0xFFu) - 112;
    if (e <= 0) return sign;
    return e >= 31 ? sign | 0x7BFFu : sign | (static_cast<uint32_t>(e) << 10) | ((x >> 13) & 0x3FFu);
}

D3D12_RESOURCE_DESC buffer_desc(uint64_t bytes) {
    D3D12_RESOURCE_DESC d{};
    d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    d.Width = bytes;
    d.Height = 1;
    d.DepthOrArraySize = 1;
    d.MipLevels = 1;
    d.SampleDesc.Count = 1;
    d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    return d;
}

bool make_texture(ID3D12Device* device, ID3D12GraphicsCommandList* cmd, Dx12DescriptorManager& descs,
                  std::vector<ComPtr<ID3D12Resource>>& staging, const TcLookTexture& t, Dx12Texture& out) {
    using T = TcLookTexture;
    const bool volume = t.kind == T::Volume;
    const uint32_t slices = volume ? 1u : (t.kind == T::Flat ? 1u : t.d);
    if (t.parts.size() != static_cast<size_t>(slices) * t.mips || t.w == 0u || t.h == 0u) return false;

    D3D12_RESOURCE_DESC d{};
    d.Dimension = volume ? D3D12_RESOURCE_DIMENSION_TEXTURE3D : D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    d.Width = t.w;
    d.Height = t.h;
    d.DepthOrArraySize = static_cast<UINT16>(volume ? t.d : slices);
    d.MipLevels = static_cast<UINT16>(t.mips);
    d.Format = static_cast<DXGI_FORMAT>(t.dxgi_format);
    d.SampleDesc.Count = 1;
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;
    if (FAILED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&out.resource)))) return false;

    const UINT count = static_cast<UINT>(t.parts.size());
    std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> at(count);
    UINT64 bytes = 0;
    device->GetCopyableFootprints(&d, 0, count, 0, at.data(), nullptr, nullptr, &bytes);
    const Dx12LevelUpload::Room up = StagingRoom(device, staging, bytes, D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT);
    if (!up.cpu) {
        out.resource.Reset();
        return false;
    }
    out.state = D3D12_RESOURCE_STATE_COMMON;
    out.Transition(cmd, D3D12_RESOURCE_STATE_COPY_DEST);
    for (UINT i = 0; i < count; ++i) {
        const T::Part& p = t.parts[i];
        const uint32_t depth = volume ? t.d : 1u;
        for (uint32_t z = 0u; z < depth; ++z) for (uint32_t r = 0u; r < p.rows; ++r) {
            std::memcpy(up.cpu + at[i].Offset + (static_cast<size_t>(z) * p.rows + r) * at[i].Footprint.RowPitch,
                        p.data + (static_cast<size_t>(z) * p.rows + r) * p.row_bytes, p.row_bytes);
        }
        D3D12_TEXTURE_COPY_LOCATION to{}, from{};
        to.pResource = out.resource.Get();
        to.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        to.SubresourceIndex = i;
        from.pResource = up.resource;
        from.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        from.PlacedFootprint = at[i];
        from.PlacedFootprint.Offset += up.offset;
        cmd->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
    }
    out.Transition(cmd, D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE);

    out.format = d.Format;
    out.width = t.w;
    out.height = t.h;
    out.mip_levels = t.mips;
    out.srv_index = descs.AllocBindless();
    if (out.srv_index == kInvalidDescriptor) return false;
    D3D12_SHADER_RESOURCE_VIEW_DESC v{};
    v.Format = d.Format;
    v.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    switch (t.kind) {
    case T::Flat: v.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D; v.Texture2D.MipLevels = t.mips; break;
    case T::Array: v.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY; v.Texture2DArray.MipLevels = t.mips; v.Texture2DArray.ArraySize = slices; break;
    case T::Cube: v.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBE; v.TextureCube.MipLevels = t.mips; break;
    case T::Volume: v.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE3D; v.Texture3D.MipLevels = t.mips; break;
    }
    device->CreateShaderResourceView(out.resource.Get(), &v, descs.BindlessCpu(out.srv_index));
    return true;
}

} // namespace

bool Dx12TcLook::CreatePipelines(ID3D12Device* device, ID3D12RootSignature* root, const Compile& compile) {
    auto make = [&](const std::string& src, const char* entry, ComPtr<ID3D12PipelineState>& out) {
        ShaderBytecode code;
        if (!compile(src, entry, "cs_6_6", code)) return false;
        D3D12_COMPUTE_PIPELINE_STATE_DESC d{};
        d.pRootSignature = root;
        d.CS = code.AsD3D12();
        return SUCCEEDED(device->CreateComputePipelineState(&d, IID_PPV_ARGS(&out)));
    };
    const std::string common = shaders::CommonWithLook();
    const std::string scene = common + shaders::kDx12TcHLSL;
    if (!make(scene, "B3ShadowsAoCS", pso_shadows_ao) || !make(scene, "B3ShadowsAoPairsCS", pso_shadows_ao_pairs) || !make(scene, "B3DenoiseCS", pso_denoise) || !make(scene, "B3ReflectionsCS", pso_reflections) || !make(scene, "B3DeferredCS", pso_deferred)) return false;
    const std::string post = common + render::tchlsl::kTcPostHLSL;
    for (uint32_t i = 0u; i < kPostShaderCount; ++i) {
        if (!make(post, kTcPostEntry[i], post_pso_[i])) return false;
    }
    return true;
}

void Dx12TcLook::AddCutout(const LoadedMesh& mesh, uint32_t index_offset, uint32_t index_count, uint32_t geometry, uint32_t texture) {
    if (geometry >= cutout_table_.size()) cutout_table_.resize(static_cast<size_t>(geometry) + 1u, { 0u, kInvalidDescriptor });
    if (texture == kInvalidDescriptor) return;
    cutout_table_[geometry] = { static_cast<uint32_t>(cutout_uvs_.size()), texture };
    const uint32_t end = std::min(index_offset + index_count, static_cast<uint32_t>(mesh.indices.size()));
    for (uint32_t i = index_offset; i + 2u < end; i += 3u) {
        Vec2 uv[3];
        for (uint32_t k = 0u; k < 3u; ++k) uv[k] = mesh.vertices[mesh.indices[i + k]].uv;
        // Small numbers keep the precision
        const float u0 = std::floor(std::min({ uv[0].x, uv[1].x, uv[2].x })), v0 = std::floor(std::min({ uv[0].y, uv[1].y, uv[2].y }));
        std::array<uint32_t, 3> t{};
        for (uint32_t k = 0u; k < 3u; ++k) t[k] = float_to_half(uv[k].x - u0) | (float_to_half(uv[k].y - v0) << 16);
        cutout_uvs_.push_back(t);
    }
}

void Dx12TcLook::LoadLevel(ID3D12Device* device, ID3D12GraphicsCommandList* cmd, Dx12DescriptorManager& descs,
                            std::vector<ComPtr<ID3D12Resource>>& staging, const LoadedLevel& level) {
    look.SetLevel(level);
    if (look.HasData() && !cutout_uvs_.empty()) {
        CreateStructuredBufferWithData(device, cmd, descs, staging, cutout_table_.data(), static_cast<uint32_t>(cutout_table_.size()), 8u, cutouts_);
        CreateStructuredBufferWithData(device, cmd, descs, staging, cutout_uvs_.data(), static_cast<uint32_t>(cutout_uvs_.size()), 12u, cutout_corners_);
        std::printf("[TC Look] %zu triangles with holes for the shadow rays\n", cutout_uvs_.size());
    }
    cutout_table_ = {};
    cutout_uvs_ = {};
    if (!look.HasData()) return;
    const std::vector<TcLookTexture> list = look.Textures();
    textures_.resize(list.size());
    for (size_t i = 0u; i < list.size(); ++i) make_texture(device, cmd, descs, staging, list[i], textures_[i]);
    CreateStructuredBufferWithData(device, cmd, descs, staging, look.instances.data(), static_cast<uint32_t>(look.instances.size()),
                                   sizeof(TcBakedLight::Instance), instances_);
    CreateStructuredBufferWithData(device, cmd, descs, staging, look.lamp_cells.data(), static_cast<uint32_t>(look.lamp_cells.size()), 4u, lamp_cells_);
    CreateStructuredBufferWithData(device, cmd, descs, staging, look.lamp_indices.data(), static_cast<uint32_t>(look.lamp_indices.size()), 4u, lamp_indices_);
}

void Dx12TcLook::ReleaseLevel(Dx12DescriptorManager& descs) {
    for (auto& t : textures_) t.Release(descs);
    textures_.clear();
    instances_.Release(descs);
    lamp_cells_.Release(descs);
    lamp_indices_.Release(descs);
    cutouts_.Release(descs);
    cutout_corners_.Release(descs);
    readback_filled_.fill(false);
    look.SetLevel(LoadedLevel{});
    active_ = false;
}

void Dx12TcLook::ReleaseTargets(Dx12DescriptorManager& descs) {
    for (auto& t : targets_) t.Release(descs);
}

void Dx12TcLook::Shutdown() {
    pso_shadows_ao.Reset();
    pso_shadows_ao_pairs.Reset();
    pso_denoise.Reset();
    pso_reflections.Reset();
    pso_deferred.Reset();
    for (auto& p : post_pso_) p.Reset();
    for (auto& r : readback_) r.Reset();
}

void Dx12TcLook::BeginFrame(Dx12Context& ctx, Dx12DescriptorManager& descs, FrameContext& fc, uint32_t slot,
                             const RenderFrameData& frame, uint32_t width, uint32_t height) {
    ctx_ = &ctx;
    descs_ = &descs;
    slot_ = slot % kFrameCount;
    active_ = look.HasData() && look.Active(frame) && instances_.valid() && lamp_cells_.valid() && lamp_indices_.valid() && cutouts_.valid() && cutout_corners_.valid();
    TcLookConstants c{};
    if (active_) {
        // The frame that used this slot last is finished, so its measured brightness is there
        if (readback_filled_[slot_]) {
            readback_filled_[slot_] = false;
            float* v = nullptr;
            const D3D12_RANGE all{ 0, 16 };
            const D3D12_RANGE none{ 0, 0 };
            if (SUCCEEDED(readback_[slot_]->Map(0, &all, reinterpret_cast<void**>(&v)))) {
                if (v[0] > 0.0f && v[0] < 1e6f) look.SetMeasuredLuminance(v[0], v[1]);
                readback_[slot_]->Unmap(0, &none);
            }
        }
        look.Update(frame, width, height);
        c = look.constants;
        for (uint32_t s = 0u; s < kLookSlotCount; ++s) {
            const int32_t t = look.TextureOf(static_cast<TcLookSlot>(s));
            c.srv[s] = t >= 0 && static_cast<size_t>(t) < textures_.size() && textures_[t].valid() ? textures_[t].srv_index : 0u;
        }
        c.srv[kLookInstances] = instances_.srv_index;
        c.srv[kLookLampCells] = lamp_cells_.srv_index;
        c.srv[kLookLampIndices] = lamp_indices_.srv_index;
        c.srv[30] = cutouts_.srv_index; // see B3Solid
        c.srv[31] = cutout_corners_.srv_index;
        const auto send = [&](const auto& list, uint32_t& srv) {
            using Row = typename std::decay_t<decltype(list)>::value_type;
            // An empty structured view needs at least one element
            const uint32_t n = static_cast<uint32_t>(std::max<size_t>(1u, list.size()));
            const UploadAllocation up = fc.AllocUpload(static_cast<uint64_t>(n) * sizeof(Row), sizeof(Row));
            if (srv == kInvalidDescriptor) srv = descs.AllocBindless();
            if (!up.cpu_ptr || srv == kInvalidDescriptor) return false;
            std::memset(up.cpu_ptr, 0, sizeof(Row));
            if (!list.empty()) std::memcpy(up.cpu_ptr, list.data(), list.size() * sizeof(Row));
            D3D12_SHADER_RESOURCE_VIEW_DESC v{};
            v.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
            v.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            v.Buffer.FirstElement = up.offset / sizeof(Row);
            v.Buffer.NumElements = n;
            v.Buffer.StructureByteStride = sizeof(Row);
            ctx.Device()->CreateShaderResourceView(fc.upload_heap.Get(), &v, descs.BindlessCpu(srv));
            return true;
        };
        active_ = send(look.lamps, lamp_srv_[slot_]) && send(look.walls, wall_srv_[slot_]);
        c.srv[kLookLamps] = lamp_srv_[slot_];
        c.srv[kLookWallsSrv] = wall_srv_[slot_];
        if (!active_) c = TcLookConstants{};
    }
    const UploadAllocation cb = fc.AllocUpload(sizeof(c), 256u);
    if (cb.cpu_ptr) std::memcpy(cb.cpu_ptr, &c, sizeof(c));
    constants_va_ = cb.gpu_va;
}

void Dx12TcLook::RunPost(ID3D12GraphicsCommandList* cmd, const Pictures& pictures, uint32_t width, uint32_t height) {
    cmd_ = cmd;
    pictures_ = pictures;
    RunTcPost(*this, look, width, height);
    cmd_ = nullptr;
}

Dx12Texture* Dx12TcLook::Picture(int id) {
    switch (id) {
    case kScene: return pictures_.scene;
    case kDepth: case kNearDepth: return pictures_.depth;
    case kVelocity: return pictures_.velocity;
    case kOutput: return pictures_.output;
    default: return id >= kOwn && id < kOwn + kOwnMax ? &targets_[static_cast<size_t>(id - kOwn)] : nullptr;
    }
}

bool Dx12TcLook::Target(int id, uint32_t w, uint32_t h, uint32_t dxgi_format) {
    Dx12Texture* t = id >= kOwn ? Picture(id) : nullptr;
    if (!t) return false;
    if (t->valid() && t->width == w && t->height == h && t->format == static_cast<DXGI_FORMAT>(dxgi_format)) return true;
    if (t->valid()) {
        ctx_->WaitForGpu();
        t->Release(*descs_);
    }
    return CreateStorageTexture2D(ctx_->Device(), *descs_, w, h, static_cast<DXGI_FORMAT>(dxgi_format), *t);
}

void Dx12TcLook::Run(TcPostShader shader, std::initializer_list<int> in, std::initializer_list<int> out, const float (&k)[8], uint32_t w, uint32_t h) {
    struct Push { uint32_t p[4]; uint32_t f0[4]; float k[8]; } push{};
    static_assert(sizeof(Push) == 64);
    uint32_t n = 0u;
    for (int id : in) {
        Dx12Texture* t = Picture(id);
        if (t && t->valid()) {
            t->Transition(cmd_, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            if (n < 4u) push.p[n] = t->srv_index;
            else if (n < 6u) push.f0[n - 4u] = t->srv_index;
        }
        ++n;
    }
    n = 0u;
    for (int id : out) {
        Dx12Texture* t = Picture(id);
        if (t && t->valid() && n < 2u) {
            t->Transition(cmd_, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
            push.f0[2u + n] = t->uav_index;
        }
        ++n;
    }
    std::memcpy(push.k, k, sizeof(push.k));
    cmd_->SetPipelineState(post_pso_[shader].Get());
    cmd_->SetComputeRoot32BitConstants(2, 16, &push, 0);
    cmd_->Dispatch((w + 7u) / 8u, (h + 7u) / 8u, 1);
}

void Dx12TcLook::ReadBack(int id) {
    Dx12Texture* t = Picture(id);
    if (!t || !t->valid()) return;
    if (!readback_[slot_]) {
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_READBACK;
        const D3D12_RESOURCE_DESC d = buffer_desc(256u);
        if (FAILED(ctx_->Device()->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&readback_[slot_])))) return;
    }
    t->Transition(cmd_, D3D12_RESOURCE_STATE_COPY_SOURCE);
    D3D12_TEXTURE_COPY_LOCATION to{}, from{};
    to.pResource = readback_[slot_].Get();
    to.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    to.PlacedFootprint.Footprint = { t->format, 1u, 1u, 1u, 256u };
    from.pResource = t->resource.Get();
    from.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    cmd_->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
    readback_filled_[slot_] = true;
}

} // namespace turncoat::render::dx12

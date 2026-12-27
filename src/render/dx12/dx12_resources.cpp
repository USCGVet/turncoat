#include "dx12_resources.h"
#include "dx12_level_upload.h"

#include <wincodec.h>
#include <algorithm>
#include <cstring>
#include <fstream>

namespace turncoat::render::dx12 {

void Dx12Texture::Transition(ID3D12GraphicsCommandList* cmd, D3D12_RESOURCE_STATES new_state) {
    if (!cmd || !resource || state == new_state) return;
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition.pResource = resource.Get();
    b.Transition.StateBefore = state;
    b.Transition.StateAfter = new_state;
    b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    cmd->ResourceBarrier(1, &b);
    state = new_state;
}

void Dx12Texture::Release(Dx12DescriptorManager& descs) {
    if (srv_index != kInvalidDescriptor) { descs.FreeBindless(srv_index); srv_index = kInvalidDescriptor; }
    if (uav_index != kInvalidDescriptor) { descs.FreeBindless(uav_index); uav_index = kInvalidDescriptor; }
    if (rtv_index != kInvalidDescriptor) { descs.FreeRtv(rtv_index); rtv_index = kInvalidDescriptor; }
    if (dsv_index != kInvalidDescriptor) { descs.FreeDsv(dsv_index); dsv_index = kInvalidDescriptor; }
    resource.Reset();
    width = height = 0;
    mip_levels = 1;
    format = DXGI_FORMAT_UNKNOWN;
    state = D3D12_RESOURCE_STATE_COMMON;
}

void Dx12Buffer::Transition(ID3D12GraphicsCommandList* cmd, D3D12_RESOURCE_STATES new_state) {
    if (!cmd || !resource || state == new_state) return;
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition.pResource = resource.Get();
    b.Transition.StateBefore = state;
    b.Transition.StateAfter = new_state;
    b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    cmd->ResourceBarrier(1, &b);
    state = new_state;
}

void Dx12Buffer::Release(Dx12DescriptorManager& descs) {
    if (srv_index != kInvalidDescriptor) { descs.FreeBindless(srv_index); srv_index = kInvalidDescriptor; }
    if (uav_index != kInvalidDescriptor) { descs.FreeBindless(uav_index); uav_index = kInvalidDescriptor; }
    resource.Reset();
    offset = 0;
    gpu_va = 0;
    size_bytes = 0;
    stride_bytes = 0;
    count = 0;
    state = D3D12_RESOURCE_STATE_COMMON;
}

DXGI_FORMAT ToDxgiFormat(TextureFormat fmt) {
    switch (fmt) {
        case TextureFormat::RGBA8:      return DXGI_FORMAT_R8G8B8A8_UNORM;
        case TextureFormat::RGBA8_SRGB: return DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        case TextureFormat::BGRA8:      return DXGI_FORMAT_B8G8R8A8_UNORM;
        case TextureFormat::BC1:        return DXGI_FORMAT_BC1_UNORM;
        case TextureFormat::BC2:        return DXGI_FORMAT_BC2_UNORM;
        case TextureFormat::BC3:        return DXGI_FORMAT_BC3_UNORM;
        case TextureFormat::BC4:        return DXGI_FORMAT_BC4_UNORM;
        case TextureFormat::BC5:        return DXGI_FORMAT_BC5_UNORM;
        case TextureFormat::BC7:        return DXGI_FORMAT_BC7_UNORM;
        default:                        return DXGI_FORMAT_UNKNOWN;
    }
}

bool IsBlockCompressed(DXGI_FORMAT fmt) {
    return fmt == DXGI_FORMAT_BC1_UNORM || fmt == DXGI_FORMAT_BC1_UNORM_SRGB ||
           fmt == DXGI_FORMAT_BC2_UNORM || fmt == DXGI_FORMAT_BC2_UNORM_SRGB ||
           fmt == DXGI_FORMAT_BC3_UNORM || fmt == DXGI_FORMAT_BC3_UNORM_SRGB ||
           fmt == DXGI_FORMAT_BC4_UNORM || fmt == DXGI_FORMAT_BC4_SNORM ||
           fmt == DXGI_FORMAT_BC5_UNORM || fmt == DXGI_FORMAT_BC5_SNORM ||
           fmt == DXGI_FORMAT_BC7_UNORM || fmt == DXGI_FORMAT_BC7_UNORM_SRGB;
}

Dx12LevelUpload::Room StagingRoom(ID3D12Device* device, std::vector<ComPtr<ID3D12Resource>>& keepalive, uint64_t bytes, uint64_t align) {
    if (Dx12LevelUpload* level = Dx12LevelUpload::Here()) return level->Staging(bytes, align);
    D3D12_HEAP_PROPERTIES hp{};
    hp.Type = D3D12_HEAP_TYPE_UPLOAD;
    D3D12_RESOURCE_DESC rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    rd.Width = bytes;
    rd.Height = 1;
    rd.DepthOrArraySize = 1;
    rd.MipLevels = 1;
    rd.SampleDesc.Count = 1;
    rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ComPtr<ID3D12Resource> r;
    Dx12LevelUpload::Room room;
    const D3D12_RANGE none{ 0, 0 };
    if (FAILED(device->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&r))) ||
        FAILED(r->Map(0, &none, reinterpret_cast<void**>(&room.cpu)))) return {};
    room.resource = r.Get();
    keepalive.push_back(std::move(r));
    return room;
}

bool CreateDefaultBufferWithData(
    ID3D12Device* device,
    ID3D12GraphicsCommandList* cmd,
    std::vector<ComPtr<ID3D12Resource>>& staging_keepalive,
    const void* src_data,
    uint64_t size_bytes,
    D3D12_RESOURCE_STATES final_state,
    Dx12Buffer& out_buf,
    uint32_t shared_stride)
{
    if (!device || !cmd || !src_data || size_bytes == 0u) return false;
    if (shared_stride > 0u && Dx12LevelUpload::Here()) return Dx12LevelUpload::Here()->Shared(src_data, size_bytes, shared_stride, out_buf);

    D3D12_HEAP_PROPERTIES def_hp{};
    def_hp.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    rd.Width = size_bytes;
    rd.Height = 1;
    rd.DepthOrArraySize = 1;
    rd.MipLevels = 1;
    rd.SampleDesc.Count = 1;
    rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

    if (FAILED(device->CreateCommittedResource(&def_hp, D3D12_HEAP_FLAG_NONE, &rd,
                                               D3D12_RESOURCE_STATE_COMMON, nullptr,
                                               IID_PPV_ARGS(&out_buf.resource)))) {
        return false;
    }

    const Dx12LevelUpload::Room staging = StagingRoom(device, staging_keepalive, size_bytes, 16u);
    if (!staging.cpu) {
        out_buf.resource.Reset();
        return false;
    }
    std::memcpy(staging.cpu, src_data, static_cast<size_t>(size_bytes));

    out_buf.state = D3D12_RESOURCE_STATE_COMMON;
    out_buf.Transition(cmd, D3D12_RESOURCE_STATE_COPY_DEST);
    cmd->CopyBufferRegion(out_buf.resource.Get(), 0, staging.resource, staging.offset, size_bytes);
    out_buf.Transition(cmd, final_state);

    out_buf.offset = 0;
    out_buf.gpu_va = out_buf.resource->GetGPUVirtualAddress();
    out_buf.size_bytes = size_bytes;
    return true;
}

bool CreateStructuredBufferWithData(
    ID3D12Device* device,
    ID3D12GraphicsCommandList* cmd,
    Dx12DescriptorManager& descs,
    std::vector<ComPtr<ID3D12Resource>>& staging_keepalive,
    const void* src_data,
    uint32_t count,
    uint32_t stride_bytes,
    Dx12Buffer& out_buf)
{
    if (count == 0u || stride_bytes == 0u) return false;
    if (!CreateDefaultBufferWithData(device, cmd, staging_keepalive, src_data,
                                     static_cast<uint64_t>(count) * stride_bytes,
                                     D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE, out_buf)) {
        return false;
    }
    out_buf.count = count;
    out_buf.stride_bytes = stride_bytes;
    out_buf.srv_index = descs.AllocBindless();
    if (out_buf.srv_index == kInvalidDescriptor) {
        out_buf.resource.Reset();
        return false;
    }

    D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
    srv.Format = DXGI_FORMAT_UNKNOWN;
    srv.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
    srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srv.Buffer.FirstElement = 0;
    srv.Buffer.NumElements = count;
    srv.Buffer.StructureByteStride = stride_bytes;
    device->CreateShaderResourceView(out_buf.resource.Get(), &srv, descs.BindlessCpu(out_buf.srv_index));
    return true;
}

bool CreateTexture2DFromTextureData(
    ID3D12Device* device,
    ID3D12GraphicsCommandList* cmd,
    Dx12DescriptorManager& descs,
    std::vector<ComPtr<ID3D12Resource>>& staging_keepalive,
    const TextureData& td,
    Dx12Texture& out_tex)
{
    if (!device || !cmd || !td.valid()) return false;
    const DXGI_FORMAT fmt = ToDxgiFormat(td.format);
    if (fmt == DXGI_FORMAT_UNKNOWN) return false;
    const bool bc = IsBlockCompressed(fmt);
    if (bc && ((td.width % 4u) != 0u || (td.height % 4u) != 0u)) return false;
    const uint32_t block_bytes = (fmt == DXGI_FORMAT_BC1_UNORM || fmt == DXGI_FORMAT_BC1_UNORM_SRGB ||
                                  fmt == DXGI_FORMAT_BC4_UNORM || fmt == DXGI_FORMAT_BC4_SNORM) ? 8u : 16u;

    uint32_t max_possible_mips = 0u;
    for (uint32_t dim = std::max(td.width, td.height); dim > 0u; dim >>= 1u) {
        ++max_possible_mips;
    }
    max_possible_mips = std::max<uint32_t>(1u, max_possible_mips);

    // Validate how many mip levels actually fit inside td.data (honoring td.mips if populated)
    uint32_t valid_mips = 0u;
    const bool use_explicit_mips = !td.mips.empty();
    if (use_explicit_mips) {
        const uint32_t hinted_mips = (td.mip_count > 0u) ? td.mip_count : static_cast<uint32_t>(td.mips.size());
        const uint32_t req_mips = std::min<uint32_t>({ static_cast<uint32_t>(td.mips.size()), hinted_mips, max_possible_mips });
        for (uint32_t m = 0; m < req_mips; ++m) {
            const auto& mip = td.mips[m];
            const uint32_t mw = (mip.width > 0u) ? mip.width : std::max<uint32_t>(1u, td.width >> m);
            const uint32_t mh = (mip.height > 0u) ? mip.height : std::max<uint32_t>(1u, td.height >> m);
            const uint32_t min_row_bytes = bc ? (std::max<uint32_t>(1u, (mw + 3u) / 4u) * block_bytes) : (mw * 4u);
            const uint32_t rows = bc ? std::max<uint32_t>(1u, (mh + 3u) / 4u) : mh;
            const uint32_t src_row_pitch = (mip.row_pitch >= min_row_bytes) ? mip.row_pitch : min_row_bytes;
            const size_t src_off = static_cast<size_t>(mip.data_offset);
            const size_t min_slice = static_cast<size_t>(src_row_pitch) * (rows - 1u) + min_row_bytes;
            if (src_off > td.data.size() || min_slice > td.data.size() - src_off) break;
            if (mip.data_size > 0u && (static_cast<size_t>(mip.data_size) > td.data.size() - src_off ||
                                       static_cast<size_t>(mip.data_size) < min_row_bytes)) {
                break;
            }
            ++valid_mips;
            if (mw == 1u && mh == 1u) break;
        }
    } else {
        size_t scan_off = 0u;
        const uint32_t req_mips = std::min<uint32_t>(std::max<uint32_t>(1u, td.mip_count), max_possible_mips);
        for (uint32_t m = 0; m < req_mips; ++m) {
            const uint32_t mw = std::max<uint32_t>(1u, td.width >> m);
            const uint32_t mh = std::max<uint32_t>(1u, td.height >> m);
            const uint32_t row_bytes = bc ? (std::max<uint32_t>(1u, (mw + 3u) / 4u) * block_bytes) : (mw * 4u);
            const uint32_t rows = bc ? std::max<uint32_t>(1u, (mh + 3u) / 4u) : mh;
            const size_t mip_sz = static_cast<size_t>(row_bytes) * rows;
            if (scan_off > td.data.size() || mip_sz > td.data.size() - scan_off) break;
            scan_off += mip_sz;
            ++valid_mips;
            if (mw == 1u && mh == 1u) break;
        }
    }
    if (valid_mips == 0u) return false;

    D3D12_HEAP_PROPERTIES def_hp{};
    def_hp.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    rd.Width = td.width;
    rd.Height = td.height;
    rd.DepthOrArraySize = 1;
    rd.MipLevels = static_cast<UINT16>(valid_mips);
    rd.Format = fmt;
    rd.SampleDesc.Count = 1;

    if (FAILED(device->CreateCommittedResource(&def_hp, D3D12_HEAP_FLAG_NONE, &rd,
                                               D3D12_RESOURCE_STATE_COMMON, nullptr,
                                               IID_PPV_ARGS(&out_tex.resource)))) {
        return false;
    }

    std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> layouts(valid_mips);
    std::vector<UINT> num_rows(valid_mips);
    std::vector<UINT64> row_sizes(valid_mips);
    UINT64 total_bytes = 0;
    device->GetCopyableFootprints(&rd, 0, valid_mips, 0, layouts.data(), num_rows.data(), row_sizes.data(), &total_bytes);
    if (total_bytes == 0u || total_bytes == UINT64_MAX) {
        out_tex.resource.Reset();
        return false;
    }

    const Dx12LevelUpload::Room staging = StagingRoom(device, staging_keepalive, total_bytes, D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT);
    if (!staging.cpu) {
        out_tex.resource.Reset();
        return false;
    }
    for (auto& l : layouts) l.Offset += staging.offset;

    size_t tight_off = 0u;
    for (uint32_t m = 0; m < valid_mips; ++m) {
        const uint32_t mw = (use_explicit_mips && td.mips[m].width > 0u) ? td.mips[m].width : std::max<uint32_t>(1u, td.width >> m);
        const uint32_t mh = (use_explicit_mips && td.mips[m].height > 0u) ? td.mips[m].height : std::max<uint32_t>(1u, td.height >> m);
        const uint32_t min_row_bytes = bc ? (std::max<uint32_t>(1u, (mw + 3u) / 4u) * block_bytes) : (mw * 4u);
        const uint32_t rows = bc ? std::max<uint32_t>(1u, (mh + 3u) / 4u) : mh;
        const uint32_t src_row_pitch = (use_explicit_mips && td.mips[m].row_pitch >= min_row_bytes) ? td.mips[m].row_pitch : min_row_bytes;
        const size_t src_off = use_explicit_mips ? static_cast<size_t>(td.mips[m].data_offset) : tight_off;
        const UINT dst_pitch = layouts[m].Footprint.RowPitch;
        uint8_t* dst_mip = staging.cpu + (layouts[m].Offset - staging.offset);
        const uint32_t copy_rows = std::min<uint32_t>(rows, num_rows[m]);
        const size_t copy_bytes = std::min<size_t>(min_row_bytes, static_cast<size_t>(row_sizes[m]));
        for (uint32_t r = 0; r < copy_rows; ++r) {
            std::memcpy(dst_mip + static_cast<size_t>(r) * dst_pitch,
                        td.data.data() + src_off + static_cast<size_t>(r) * src_row_pitch,
                        copy_bytes);
        }
        if (!use_explicit_mips) {
            tight_off += static_cast<size_t>(min_row_bytes) * rows;
        }
    }

    out_tex.state = D3D12_RESOURCE_STATE_COMMON;
    out_tex.Transition(cmd, D3D12_RESOURCE_STATE_COPY_DEST);
    for (uint32_t m = 0; m < valid_mips; ++m) {
        D3D12_TEXTURE_COPY_LOCATION dst_loc{};
        dst_loc.pResource = out_tex.resource.Get();
        dst_loc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        dst_loc.SubresourceIndex = m;

        D3D12_TEXTURE_COPY_LOCATION src_loc{};
        src_loc.pResource = staging.resource;
        src_loc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        src_loc.PlacedFootprint = layouts[m];
        cmd->CopyTextureRegion(&dst_loc, 0, 0, 0, &src_loc, nullptr);
    }
    out_tex.Transition(cmd, D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE);

    out_tex.format = fmt;
    out_tex.width = td.width;
    out_tex.height = td.height;
    out_tex.mip_levels = valid_mips;
    out_tex.srv_index = descs.AllocBindless();
    if (out_tex.srv_index == kInvalidDescriptor) {
        out_tex.resource.Reset();
        return false;
    }

    D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
    srv.Format = fmt;
    srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srv.Texture2D.MipLevels = valid_mips;
    device->CreateShaderResourceView(out_tex.resource.Get(), &srv, descs.BindlessCpu(out_tex.srv_index));
    return true;
}

bool CreateTexture2DRGBA8(
    ID3D12Device* device,
    ID3D12GraphicsCommandList* cmd,
    Dx12DescriptorManager& descs,
    std::vector<ComPtr<ID3D12Resource>>& staging_keepalive,
    uint32_t width,
    uint32_t height,
    const void* rgba8_pixels,
    bool srgb,
    Dx12Texture& out_tex)
{
    TextureData td{};
    td.width = width;
    td.height = height;
    td.mip_count = 1;
    td.format = srgb ? TextureFormat::RGBA8_SRGB : TextureFormat::RGBA8;
    const size_t sz = static_cast<size_t>(width) * height * 4u;
    td.data.resize(sz);
    std::memcpy(td.data.data(), rgba8_pixels, sz);
    return CreateTexture2DFromTextureData(device, cmd, descs, staging_keepalive, td, out_tex);
}

bool CreateTexture2DFloat32(
    ID3D12Device* device,
    ID3D12GraphicsCommandList* cmd,
    Dx12DescriptorManager& descs,
    std::vector<ComPtr<ID3D12Resource>>& staging_keepalive,
    uint32_t width,
    uint32_t height,
    const float* r32f_pixels,
    Dx12Texture& out_tex)
{
    if (!device || !cmd || !r32f_pixels || width == 0u || height == 0u) return false;

    D3D12_HEAP_PROPERTIES def_hp{};
    def_hp.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    rd.Width = width;
    rd.Height = height;
    rd.DepthOrArraySize = 1;
    rd.MipLevels = 1;
    rd.Format = DXGI_FORMAT_R32_FLOAT;
    rd.SampleDesc.Count = 1;

    if (FAILED(device->CreateCommittedResource(&def_hp, D3D12_HEAP_FLAG_NONE, &rd,
                                               D3D12_RESOURCE_STATE_COMMON, nullptr,
                                               IID_PPV_ARGS(&out_tex.resource)))) {
        return false;
    }

    D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout{};
    UINT num_rows = 0;
    UINT64 row_size = 0, total_bytes = 0;
    device->GetCopyableFootprints(&rd, 0, 1, 0, &layout, &num_rows, &row_size, &total_bytes);

    const Dx12LevelUpload::Room staging = StagingRoom(device, staging_keepalive, total_bytes, D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT);
    if (!staging.cpu) {
        out_tex.resource.Reset();
        return false;
    }
    layout.Offset += staging.offset;
    const size_t src_row_bytes = static_cast<size_t>(width) * sizeof(float);
    for (uint32_t r = 0; r < height; ++r) {
        std::memcpy(staging.cpu + (layout.Offset - staging.offset) + static_cast<size_t>(r) * layout.Footprint.RowPitch,
                    reinterpret_cast<const uint8_t*>(r32f_pixels) + static_cast<size_t>(r) * src_row_bytes,
                    src_row_bytes);
    }

    out_tex.state = D3D12_RESOURCE_STATE_COMMON;
    out_tex.Transition(cmd, D3D12_RESOURCE_STATE_COPY_DEST);
    D3D12_TEXTURE_COPY_LOCATION dst_loc{ out_tex.resource.Get(), D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, 0 };
    D3D12_TEXTURE_COPY_LOCATION src_loc{ staging.resource, D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, layout };
    cmd->CopyTextureRegion(&dst_loc, 0, 0, 0, &src_loc, nullptr);
    out_tex.Transition(cmd, D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE);

    out_tex.format = DXGI_FORMAT_R32_FLOAT;
    out_tex.width = width;
    out_tex.height = height;
    out_tex.mip_levels = 1;
    out_tex.srv_index = descs.AllocBindless();
    if (out_tex.srv_index == kInvalidDescriptor) {
        out_tex.resource.Reset();
        return false;
    }

    D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
    srv.Format = DXGI_FORMAT_R32_FLOAT;
    srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srv.Texture2D.MipLevels = 1;
    device->CreateShaderResourceView(out_tex.resource.Get(), &srv, descs.BindlessCpu(out_tex.srv_index));
    return true;
}

bool CreateRenderTarget2D(
    ID3D12Device* device,
    Dx12DescriptorManager& descs,
    uint32_t width,
    uint32_t height,
    DXGI_FORMAT format,
    bool allow_uav,
    const float clear_rgba[4],
    Dx12Texture& out_tex)
{
    if (!device || width == 0u || height == 0u) return false;
    D3D12_HEAP_PROPERTIES hp{};
    hp.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    rd.Width = width;
    rd.Height = height;
    rd.DepthOrArraySize = 1;
    rd.MipLevels = 1;
    rd.Format = format;
    rd.SampleDesc.Count = 1;
    rd.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET |
               (allow_uav ? D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS : D3D12_RESOURCE_FLAG_NONE);

    D3D12_CLEAR_VALUE cv{};
    cv.Format = format;
    if (clear_rgba) {
        for (int i = 0; i < 4; ++i) cv.Color[i] = clear_rgba[i];
    }

    if (FAILED(device->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd,
                                               D3D12_RESOURCE_STATE_COMMON, &cv,
                                               IID_PPV_ARGS(&out_tex.resource)))) {
        return false;
    }

    out_tex.format = format;
    out_tex.width = width;
    out_tex.height = height;
    out_tex.mip_levels = 1;
    out_tex.state = D3D12_RESOURCE_STATE_COMMON;

    out_tex.rtv_index = descs.AllocRtv();
    out_tex.srv_index = descs.AllocBindless();
    if (out_tex.rtv_index == kInvalidDescriptor || out_tex.srv_index == kInvalidDescriptor) return false;
    device->CreateRenderTargetView(out_tex.resource.Get(), nullptr, descs.RtvCpu(out_tex.rtv_index));

    D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
    srv.Format = format;
    srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srv.Texture2D.MipLevels = 1;
    device->CreateShaderResourceView(out_tex.resource.Get(), &srv, descs.BindlessCpu(out_tex.srv_index));

    if (allow_uav) {
        out_tex.uav_index = descs.AllocBindless();
        if (out_tex.uav_index == kInvalidDescriptor) return false;
        D3D12_UNORDERED_ACCESS_VIEW_DESC uav{};
        uav.Format = format;
        uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
        device->CreateUnorderedAccessView(out_tex.resource.Get(), nullptr, &uav, descs.BindlessCpu(out_tex.uav_index));
    }
    return true;
}

bool CreateStorageTexture2D(
    ID3D12Device* device,
    Dx12DescriptorManager& descs,
    uint32_t width,
    uint32_t height,
    DXGI_FORMAT format,
    Dx12Texture& out_tex)
{
    if (!device || width == 0u || height == 0u) return false;
    D3D12_HEAP_PROPERTIES hp{};
    hp.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    rd.Width = width;
    rd.Height = height;
    rd.DepthOrArraySize = 1;
    rd.MipLevels = 1;
    rd.Format = format;
    rd.SampleDesc.Count = 1;
    rd.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

    if (FAILED(device->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd,
                                               D3D12_RESOURCE_STATE_COMMON, nullptr,
                                               IID_PPV_ARGS(&out_tex.resource)))) {
        return false;
    }

    out_tex.format = format;
    out_tex.width = width;
    out_tex.height = height;
    out_tex.mip_levels = 1;
    out_tex.state = D3D12_RESOURCE_STATE_COMMON;

    out_tex.srv_index = descs.AllocBindless();
    out_tex.uav_index = descs.AllocBindless();
    if (out_tex.srv_index == kInvalidDescriptor || out_tex.uav_index == kInvalidDescriptor) return false;

    D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
    srv.Format = format;
    srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srv.Texture2D.MipLevels = 1;
    device->CreateShaderResourceView(out_tex.resource.Get(), &srv, descs.BindlessCpu(out_tex.srv_index));

    D3D12_UNORDERED_ACCESS_VIEW_DESC uav{};
    uav.Format = format;
    uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
    device->CreateUnorderedAccessView(out_tex.resource.Get(), nullptr, &uav, descs.BindlessCpu(out_tex.uav_index));
    return true;
}

bool CreateDepthTarget2D(
    ID3D12Device* device,
    Dx12DescriptorManager& descs,
    uint32_t width,
    uint32_t height,
    Dx12Texture& out_tex)
{
    if (!device || width == 0u || height == 0u) return false;
    D3D12_HEAP_PROPERTIES hp{};
    hp.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    rd.Width = width;
    rd.Height = height;
    rd.DepthOrArraySize = 1;
    rd.MipLevels = 1;
    rd.Format = DXGI_FORMAT_R32_TYPELESS;
    rd.SampleDesc.Count = 1;
    rd.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;

    D3D12_CLEAR_VALUE cv{};
    cv.Format = DXGI_FORMAT_D32_FLOAT;
    cv.DepthStencil.Depth = 1.0f;
    cv.DepthStencil.Stencil = 0;

    if (FAILED(device->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd,
                                               D3D12_RESOURCE_STATE_DEPTH_WRITE, &cv,
                                               IID_PPV_ARGS(&out_tex.resource)))) {
        return false;
    }

    out_tex.format = DXGI_FORMAT_D32_FLOAT;
    out_tex.width = width;
    out_tex.height = height;
    out_tex.mip_levels = 1;
    out_tex.state = D3D12_RESOURCE_STATE_DEPTH_WRITE;

    out_tex.dsv_index = descs.AllocDsv();
    out_tex.srv_index = descs.AllocBindless();
    if (out_tex.dsv_index == kInvalidDescriptor || out_tex.srv_index == kInvalidDescriptor) return false;

    D3D12_DEPTH_STENCIL_VIEW_DESC dsv{};
    dsv.Format = DXGI_FORMAT_D32_FLOAT;
    dsv.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
    device->CreateDepthStencilView(out_tex.resource.Get(), &dsv, descs.DsvCpu(out_tex.dsv_index));

    D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
    srv.Format = DXGI_FORMAT_R32_FLOAT;
    srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srv.Texture2D.MipLevels = 1;
    device->CreateShaderResourceView(out_tex.resource.Get(), &srv, descs.BindlessCpu(out_tex.srv_index));
    return true;
}

bool CaptureResourceToImage(
    Dx12Context& ctx,
    ID3D12Resource* src_resource,
    D3D12_RESOURCE_STATES src_state,
    uint32_t width,
    uint32_t height,
    const std::string& path,
    bool as_png)
{
    if (!ctx.IsInitialized() || !src_resource || width == 0u || height == 0u || path.empty()) return false;
    ctx.WaitForGpu();

    D3D12_RESOURCE_DESC src_desc = src_resource->GetDesc();
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout{};
    UINT num_rows = 0;
    UINT64 row_size = 0, total_bytes = 0;
    ctx.Device()->GetCopyableFootprints(&src_desc, 0, 1, 0, &layout, &num_rows, &row_size, &total_bytes);

    D3D12_HEAP_PROPERTIES rb_hp{};
    rb_hp.Type = D3D12_HEAP_TYPE_READBACK;
    D3D12_RESOURCE_DESC rb_rd{};
    rb_rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    rb_rd.Width = total_bytes;
    rb_rd.Height = 1;
    rb_rd.DepthOrArraySize = 1;
    rb_rd.MipLevels = 1;
    rb_rd.SampleDesc.Count = 1;
    rb_rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

    ComPtr<ID3D12Resource> readback;
    if (FAILED(ctx.Device()->CreateCommittedResource(&rb_hp, D3D12_HEAP_FLAG_NONE, &rb_rd,
                                                   D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                   IID_PPV_ARGS(&readback)))) {
        return false;
    }

    auto* cmd = ctx.BeginImmediate();
    if (src_state != D3D12_RESOURCE_STATE_COPY_SOURCE) {
        D3D12_RESOURCE_BARRIER b{};
        b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition.pResource = src_resource;
        b.Transition.StateBefore = src_state;
        b.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
        b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        cmd->ResourceBarrier(1, &b);
    }
    D3D12_TEXTURE_COPY_LOCATION dst_loc{ readback.Get(), D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, layout };
    D3D12_TEXTURE_COPY_LOCATION src_loc{ src_resource, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, 0 };
    cmd->CopyTextureRegion(&dst_loc, 0, 0, 0, &src_loc, nullptr);
    if (src_state != D3D12_RESOURCE_STATE_COPY_SOURCE) {
        D3D12_RESOURCE_BARRIER b{};
        b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition.pResource = src_resource;
        b.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
        b.Transition.StateAfter = src_state;
        b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        cmd->ResourceBarrier(1, &b);
    }
    ctx.EndImmediateAndWait();

    const uint8_t* mapped = nullptr;
    D3D12_RANGE range{ 0, static_cast<SIZE_T>(total_bytes) };
    if (FAILED(readback->Map(0, &range, reinterpret_cast<void**>(const_cast<uint8_t**>(&mapped))))) {
        return false;
    }

    bool ok = false;
    const uint32_t pitch = layout.Footprint.RowPitch;

    if (as_png) {
        std::vector<uint8_t> bgra(static_cast<size_t>(width) * height * 4u);
        for (uint32_t y = 0; y < height; ++y) {
            const uint8_t* srow = mapped + layout.Offset + static_cast<size_t>(y) * pitch;
            uint8_t* drow = bgra.data() + static_cast<size_t>(y) * width * 4u;
            for (uint32_t x = 0; x < width; ++x) {
                drow[x * 4 + 0] = srow[x * 4 + 2];
                drow[x * 4 + 1] = srow[x * 4 + 1];
                drow[x * 4 + 2] = srow[x * 4 + 0];
                drow[x * 4 + 3] = 255;
            }
        }
        HRESULT co_hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        const bool need_uninit = SUCCEEDED(co_hr);
        {
            ComPtr<IWICImagingFactory> wic;
            if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))) && wic) {
                int wlen = MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, nullptr, 0);
                std::wstring wpath(static_cast<size_t>(std::max(1, wlen - 1)), L'\0');
                if (wlen > 1) MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, wpath.data(), wlen);

                ComPtr<IWICStream> stream;
                ComPtr<IWICBitmapEncoder> enc;
                ComPtr<IWICBitmapFrameEncode> frame;
                if (SUCCEEDED(wic->CreateStream(&stream)) &&
                    SUCCEEDED(stream->InitializeFromFilename(wpath.c_str(), GENERIC_WRITE)) &&
                    SUCCEEDED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc)) &&
                    SUCCEEDED(enc->Initialize(stream.Get(), WICBitmapEncoderNoCache)) &&
                    SUCCEEDED(enc->CreateNewFrame(&frame, nullptr)) &&
                    SUCCEEDED(frame->Initialize(nullptr)) &&
                    SUCCEEDED(frame->SetSize(width, height))) {
                    WICPixelFormatGUID pf = GUID_WICPixelFormat32bppBGRA;
                    if (SUCCEEDED(frame->SetPixelFormat(&pf)) &&
                        SUCCEEDED(frame->WritePixels(height, width * 4u, static_cast<UINT>(bgra.size()), bgra.data())) &&
                        SUCCEEDED(frame->Commit()) &&
                        SUCCEEDED(enc->Commit())) {
                        ok = true;
                    }
                }
            }
        }
        if (need_uninit) CoUninitialize();
    } else {
        const uint32_t bgr_stride = (width * 3u + 3u) & ~3u;
        const uint32_t img_bytes = bgr_stride * height;
        std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
        if (ofs.is_open()) {
            BITMAPFILEHEADER bfh{};
            bfh.bfType = 0x4D42;
            bfh.bfOffBits = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);
            bfh.bfSize = bfh.bfOffBits + img_bytes;
            BITMAPINFOHEADER bih{};
            bih.biSize = sizeof(BITMAPINFOHEADER);
            bih.biWidth = static_cast<LONG>(width);
            bih.biHeight = static_cast<LONG>(height); // bottom-up
            bih.biPlanes = 1;
            bih.biBitCount = 24;
            bih.biSizeImage = img_bytes;
            ofs.write(reinterpret_cast<const char*>(&bfh), sizeof(bfh));
            ofs.write(reinterpret_cast<const char*>(&bih), sizeof(bih));
            std::vector<uint8_t> row(bgr_stride, 0);
            for (int y = static_cast<int>(height) - 1; y >= 0; --y) {
                const uint8_t* srow = mapped + layout.Offset + static_cast<size_t>(y) * pitch;
                for (uint32_t x = 0; x < width; ++x) {
                    row[x * 3 + 0] = srow[x * 4 + 2];
                    row[x * 3 + 1] = srow[x * 4 + 1];
                    row[x * 3 + 2] = srow[x * 4 + 0];
                }
                ofs.write(reinterpret_cast<const char*>(row.data()), bgr_stride);
            }
            ok = ofs.good();
        }
    }

    D3D12_RANGE written{ 0, 0 };
    readback->Unmap(0, &written);
    return ok;
}

} // namespace turncoat::render::dx12

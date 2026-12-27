#pragma once

#include "../../core/types.h"
#include "dx12_context.h"
#include "dx12_descriptors.h"

#include <cstdint>
#include <string>
#include <vector>

namespace turncoat::render::dx12 {

struct Dx12Texture {
    ComPtr<ID3D12Resource> resource;
    DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t mip_levels = 1;
    D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_COMMON;

    uint32_t srv_index = kInvalidDescriptor;
    uint32_t uav_index = kInvalidDescriptor;
    uint32_t rtv_index = kInvalidDescriptor;
    uint32_t dsv_index = kInvalidDescriptor;

    bool valid() const { return resource != nullptr; }
    void Transition(ID3D12GraphicsCommandList* cmd, D3D12_RESOURCE_STATES new_state);
    void Release(Dx12DescriptorManager& descs);
};

struct Dx12Buffer {
    ComPtr<ID3D12Resource> resource;
    uint64_t offset = 0;                    // of the first byte in the resource, which may hold other buffers as well
    D3D12_GPU_VIRTUAL_ADDRESS gpu_va = 0;
    uint64_t size_bytes = 0;
    uint32_t stride_bytes = 0;
    uint32_t count = 0;
    D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_COMMON;
    uint32_t srv_index = kInvalidDescriptor;
    uint32_t uav_index = kInvalidDescriptor;

    bool valid() const { return resource != nullptr; }
    void Transition(ID3D12GraphicsCommandList* cmd, D3D12_RESOURCE_STATES new_state);
    void Release(Dx12DescriptorManager& descs);
};

DXGI_FORMAT ToDxgiFormat(TextureFormat fmt);
bool IsBlockCompressed(DXGI_FORMAT fmt);

// Resource builders (batch uploads into an open immediate command list, keeping staging buffers alive until EndImmediateAndWait!)
// `shared_stride`: the buffer is never written again and may share its resource with others (dx12_level_upload.h); size of its elements
bool CreateDefaultBufferWithData(
    ID3D12Device* device,
    ID3D12GraphicsCommandList* cmd,
    std::vector<ComPtr<ID3D12Resource>>& staging_keepalive,
    const void* src_data,
    uint64_t size_bytes,
    D3D12_RESOURCE_STATES final_state,
    Dx12Buffer& out_buf,
    uint32_t shared_stride = 0u);

bool CreateStructuredBufferWithData(
    ID3D12Device* device,
    ID3D12GraphicsCommandList* cmd,
    Dx12DescriptorManager& descs,
    std::vector<ComPtr<ID3D12Resource>>& staging_keepalive,
    const void* src_data,
    uint32_t count,
    uint32_t stride_bytes,
    Dx12Buffer& out_buf);

bool CreateTexture2DFromTextureData(
    ID3D12Device* device,
    ID3D12GraphicsCommandList* cmd,
    Dx12DescriptorManager& descs,
    std::vector<ComPtr<ID3D12Resource>>& staging_keepalive,
    const TextureData& td,
    Dx12Texture& out_tex);

bool CreateTexture2DRGBA8(
    ID3D12Device* device,
    ID3D12GraphicsCommandList* cmd,
    Dx12DescriptorManager& descs,
    std::vector<ComPtr<ID3D12Resource>>& staging_keepalive,
    uint32_t width,
    uint32_t height,
    const void* rgba8_pixels,
    bool srgb,
    Dx12Texture& out_tex);

bool CreateTexture2DFloat32(
    ID3D12Device* device,
    ID3D12GraphicsCommandList* cmd,
    Dx12DescriptorManager& descs,
    std::vector<ComPtr<ID3D12Resource>>& staging_keepalive,
    uint32_t width,
    uint32_t height,
    const float* r32f_pixels,
    Dx12Texture& out_tex);

bool CreateRenderTarget2D(
    ID3D12Device* device,
    Dx12DescriptorManager& descs,
    uint32_t width,
    uint32_t height,
    DXGI_FORMAT format,
    bool allow_uav,
    const float clear_rgba[4],
    Dx12Texture& out_tex);

bool CreateStorageTexture2D(
    ID3D12Device* device,
    Dx12DescriptorManager& descs,
    uint32_t width,
    uint32_t height,
    DXGI_FORMAT format,
    Dx12Texture& out_tex);

bool CreateDepthTarget2D(
    ID3D12Device* device,
    Dx12DescriptorManager& descs,
    uint32_t width,
    uint32_t height,
    Dx12Texture& out_tex);

// Backbuffer readback -> 24-bit BMP or PNG (WIC)
bool CaptureResourceToImage(
    Dx12Context& ctx,
    ID3D12Resource* src_resource,
    D3D12_RESOURCE_STATES src_state,
    uint32_t width,
    uint32_t height,
    const std::string& path,
    bool as_png);

} // namespace turncoat::render::dx12

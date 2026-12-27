#pragma once

// GPU copy of a HUD texture that changes while the game runs (TC's glyphs, icons and level map).

#include "dx12_context.h"
#include "dx12_resources.h"

#include "../hud_geometry.h"

#include <algorithm>
#include <cstring>

namespace turncoat::render::dx12 {

struct Dx12HudTexture {
    Dx12Texture tex;
    uint32_t generation = 0xFFFFFFFFu;

    bool valid() const { return tex.valid(); }

    void Release(Dx12DescriptorManager& descs) {
        tex.Release(descs);
        generation = 0xFFFFFFFFu;
    }

    // Copies what changed. A lot of new content is spread over a few frames, so that it always
    // fits the frame's upload memory.
    void Sync(ID3D12Device* device, ID3D12GraphicsCommandList* cmd, Dx12DescriptorManager& descs, FrameContext& fc, HudDynamicTexture* src) {
        if (!src || src->w == 0u || src->h == 0u) return;
        if (!tex.valid() || generation != src->generation) {
            if (tex.valid()) {      // earlier frames may still draw with it
                fc.retired_resources.push_back(tex.resource);
                if (tex.srv_index != kInvalidDescriptor) fc.retired_bindless_descriptors.push_back(tex.srv_index);
                tex = Dx12Texture{};
            }
            D3D12_HEAP_PROPERTIES heap{};
            heap.Type = D3D12_HEAP_TYPE_DEFAULT;
            D3D12_RESOURCE_DESC rd{};
            rd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            rd.Width = src->w;
            rd.Height = src->h;
            rd.DepthOrArraySize = 1;
            rd.MipLevels = 1;
            rd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            rd.SampleDesc.Count = 1;
            if (FAILED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&tex.resource)))) return;
            tex.state = D3D12_RESOURCE_STATE_COMMON;
            tex.format = rd.Format;
            tex.width = src->w;
            tex.height = src->h;
            tex.srv_index = descs.AllocBindless();
            if (tex.srv_index == kInvalidDescriptor) { tex.resource.Reset(); return; }
            D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
            srv.Format = rd.Format;
            srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            srv.Texture2D.MipLevels = 1;
            device->CreateShaderResourceView(tex.resource.Get(), &srv, descs.BindlessCpu(tex.srv_index));
            generation = src->generation;
            src->Touch(0u, 0u, src->w, src->h);
        }
        if (!src->dirty()) return;
        uint64_t left = 12ull * 1024ull * 1024ull; // bytes for this frame
        D3D12_TEXTURE_COPY_LOCATION to{};
        to.pResource = tex.resource.Get();
        to.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        D3D12_TEXTURE_COPY_LOCATION from{};
        from.pResource = fc.upload_heap.Get();
        from.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        tex.Transition(cmd, D3D12_RESOURCE_STATE_COPY_DEST);
        while (src->dirty() && left > 0u) {
            HudDynamicTexture::Box& b = src->touched.back();
            const uint32_t w = b.x1 - b.x0;
            const uint64_t pitch = (static_cast<uint64_t>(w) * 4u + D3D12_TEXTURE_DATA_PITCH_ALIGNMENT - 1ull) & ~(static_cast<uint64_t>(D3D12_TEXTURE_DATA_PITCH_ALIGNMENT) - 1ull);
            const uint32_t rows = std::min(b.y1 - b.y0, static_cast<uint32_t>(std::max<uint64_t>(1ull, left / pitch)));
            const UploadAllocation up = fc.AllocUpload(pitch * rows, D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT);
            if (!up.cpu_ptr) break;
            for (uint32_t r = 0u; r < rows; ++r) {
                std::memcpy(up.cpu_ptr + r * pitch, src->rgba.data() + (static_cast<size_t>(b.y0 + r) * src->w + b.x0) * 4u, static_cast<size_t>(w) * 4u);
            }
            from.PlacedFootprint.Offset = up.offset;
            from.PlacedFootprint.Footprint = {DXGI_FORMAT_R8G8B8A8_UNORM, w, rows, 1u, static_cast<UINT>(pitch)};
            cmd->CopyTextureRegion(&to, b.x0, b.y0, 0u, &from, nullptr);
            left -= std::min(left, pitch * rows);
            b.y0 += rows;
            if (b.y0 >= b.y1) src->touched.pop_back();
        }
        tex.Transition(cmd, D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE);
    }
};

} // namespace turncoat::render::dx12

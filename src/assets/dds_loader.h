#pragma once

#include "../core/types.h"
#include "vfs.h"

#include <cstdint>
#include <string>
#include <vector>

namespace turncoat::assets {

// Parses a real TC2 .dds file in memory into TextureData (preserving hardware BC1/BC2/BC3/RGBA8 mip chains).
bool ParseDDS(const uint8_t* bytes, size_t byte_len, TextureData& out_tex, const std::string& debug_name = "");

// Loads and parses a .dds file directly from VFS.
bool LoadDDSFromVFS(const VirtualFileSystem& vfs, const std::string& virtual_path, TextureData& out_tex);

// Decodes a specific mip level of a TextureData (BC1/BC2/BC3/RGBA8/BGRA8) into tightly packed RGBA8 pixels.
bool DecodeMipToRGBA8(const TextureData& tex, uint32_t mip_index,
                      std::vector<uint8_t>& out_rgba, uint32_t& out_w, uint32_t& out_h);

// Generates a full RGBA8 box-filter mipmap chain in-place for a TextureData whose mip 0 is RGBA8.
void GenerateRGBA8Mipmaps(TextureData& tex);

// Packs an RGBA8 texture with all its mips into BC1 (opaque colours, an eighth of the size).
void CompressBC1(TextureData& tex);

// Stitches TC2 terrain Colormaps/txXXxYY.dds tiles from VFS into a single seamless
// 2048x2048 RGBA8 TextureData with full mipmaps.
// Returns the number of real colormap tiles stitched (0 if none found, in which case a
// height-shaded fallback colormap is synthesized).
uint32_t StitchTerrainColormap(const VirtualFileSystem& vfs,
                               const TerrainData& terrain,
                               uint32_t target_size,
                               bool flip_vertical,
                               TextureData& out_colormap);

} // namespace turncoat::assets

#include "dds_loader.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>

namespace turncoat::assets {

namespace {

inline uint16_t rd16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

inline uint32_t rd32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

constexpr uint32_t kDdsMagic = 0x20534444u; // "DDS "
constexpr uint32_t kDdpfAlphaPixels = 0x1u;
constexpr uint32_t kDdpfFourCC      = 0x4u;
constexpr uint32_t kDdpfRgb         = 0x40u;
constexpr uint32_t kDdpfLuminance   = 0x20000u;

constexpr uint32_t make_fourcc(char a, char b, char c, char d) {
    return static_cast<uint32_t>(static_cast<uint8_t>(a)) |
           (static_cast<uint32_t>(static_cast<uint8_t>(b)) << 8) |
           (static_cast<uint32_t>(static_cast<uint8_t>(c)) << 16) |
           (static_cast<uint32_t>(static_cast<uint8_t>(d)) << 24);
}

constexpr uint32_t kFourCC_DXT1 = make_fourcc('D', 'X', 'T', '1');
constexpr uint32_t kFourCC_DXT3 = make_fourcc('D', 'X', 'T', '3');
constexpr uint32_t kFourCC_DXT5 = make_fourcc('D', 'X', 'T', '5');
constexpr uint32_t kFourCC_DX10 = make_fourcc('D', 'X', '1', '0');

inline uint32_t mask_shift(uint32_t mask) {
    if (mask == 0) return 0;
    uint32_t shift = 0;
    while ((mask & 1u) == 0) {
        mask >>= 1;
        ++shift;
    }
    return shift;
}

inline uint8_t extract_channel(uint32_t px, uint32_t mask, uint8_t default_val = 255) {
    if (mask == 0) return default_val;
    uint32_t sh = mask_shift(mask);
    uint32_t max_v = mask >> sh;
    if (max_v == 0) return default_val;
    uint32_t v = (px & mask) >> sh;
    return static_cast<uint8_t>((v * 255u + (max_v / 2u)) / max_v);
}

// ============================================================================
// Software BC1 / BC2 / BC3 (DXT1 / DXT3 / DXT5) Block Decoders
// ============================================================================

inline void unpack_rgb565(uint16_t c, uint8_t& r, uint8_t& g, uint8_t& b) {
    uint32_t r5 = (c >> 11) & 31u;
    uint32_t g6 = (c >> 5) & 63u;
    uint32_t b5 = c & 31u;
    r = static_cast<uint8_t>((r5 << 3) | (r5 >> 2));
    g = static_cast<uint8_t>((g6 << 2) | (g6 >> 4));
    b = static_cast<uint8_t>((b5 << 3) | (b5 >> 2));
}

void decode_bc1_block(const uint8_t* blk, uint8_t out_rgba[16][4], bool allow_1bit_alpha) {
    uint16_t c0 = rd16(blk + 0);
    uint16_t c1 = rd16(blk + 2);
    uint32_t bits = rd32(blk + 4);

    uint8_t pal[4][4];
    unpack_rgb565(c0, pal[0][0], pal[0][1], pal[0][2]); pal[0][3] = 255;
    unpack_rgb565(c1, pal[1][0], pal[1][1], pal[1][2]); pal[1][3] = 255;

    if (c0 > c1 || !allow_1bit_alpha) {
        for (int ch = 0; ch < 3; ++ch) {
            pal[2][ch] = static_cast<uint8_t>((2 * pal[0][ch] + pal[1][ch] + 1) / 3);
            pal[3][ch] = static_cast<uint8_t>((pal[0][ch] + 2 * pal[1][ch] + 1) / 3);
        }
        pal[2][3] = 255;
        pal[3][3] = 255;
    } else {
        for (int ch = 0; ch < 3; ++ch) {
            pal[2][ch] = static_cast<uint8_t>((pal[0][ch] + pal[1][ch]) / 2);
            pal[3][ch] = 0;
        }
        pal[2][3] = 255;
        pal[3][3] = 0;
    }

    for (int i = 0; i < 16; ++i) {
        uint32_t idx = (bits >> (i * 2)) & 3u;
        out_rgba[i][0] = pal[idx][0];
        out_rgba[i][1] = pal[idx][1];
        out_rgba[i][2] = pal[idx][2];
        out_rgba[i][3] = pal[idx][3];
    }
}

void decode_bc2_block(const uint8_t* blk, uint8_t out_rgba[16][4]) {
    decode_bc1_block(blk + 8, out_rgba, false);
    for (int i = 0; i < 16; ++i) {
        uint8_t byte = blk[i / 2];
        uint8_t a4 = (i & 1) ? (byte >> 4) : (byte & 0x0Fu);
        out_rgba[i][3] = static_cast<uint8_t>((a4 << 4) | a4);
    }
}

void decode_bc3_block(const uint8_t* blk, uint8_t out_rgba[16][4]) {
    decode_bc1_block(blk + 8, out_rgba, false);

    uint8_t a[8];
    a[0] = blk[0];
    a[1] = blk[1];
    if (a[0] > a[1]) {
        for (int i = 1; i <= 6; ++i) {
            a[i + 1] = static_cast<uint8_t>(((7 - i) * a[0] + i * a[1] + 3) / 7);
        }
    } else {
        for (int i = 1; i <= 4; ++i) {
            a[i + 1] = static_cast<uint8_t>(((5 - i) * a[0] + i * a[1] + 2) / 5);
        }
        a[6] = 0;
        a[7] = 255;
    }

    uint64_t abits = 0;
    for (int i = 0; i < 6; ++i) {
        abits |= static_cast<uint64_t>(blk[2 + i]) << (i * 8);
    }
    for (int i = 0; i < 16; ++i) {
        uint32_t idx = static_cast<uint32_t>((abits >> (i * 3)) & 7u);
        out_rgba[i][3] = a[idx];
    }
}

// Parse tile coordinates from ".../txXXxYY.dds" (returns false for tx_s0..tx_s7 or non-matching)
bool parse_colormap_tile_coords(const std::string& path, int& out_tx, int& out_ty) {
    size_t slash = path.rfind('/');
    std::string fn = (slash == std::string::npos) ? path : path.substr(slash + 1);
    if (fn.size() < 11) return false; // "tx00x00.dds" == 11
    if (fn[0] != 't' || fn[1] != 'x') return false;
    if (!std::isdigit(static_cast<unsigned char>(fn[2])) ||
        !std::isdigit(static_cast<unsigned char>(fn[3])) ||
        fn[4] != 'x' ||
        !std::isdigit(static_cast<unsigned char>(fn[5])) ||
        !std::isdigit(static_cast<unsigned char>(fn[6]))) {
        return false;
    }
    if (fn.substr(7) != ".dds") return false;
    out_tx = (fn[2] - '0') * 10 + (fn[3] - '0');
    out_ty = (fn[5] - '0') * 10 + (fn[6] - '0');
    return true;
}

} // namespace

bool ParseDDS(const uint8_t* bytes, size_t byte_len, TextureData& out_tex, const std::string& debug_name) {
    out_tex = TextureData{};
    if (!bytes || byte_len < 128) return false;
    if (rd32(bytes) != kDdsMagic) return false;

    const uint32_t hdr_size = rd32(bytes + 4);
    if (hdr_size != 124) return false;

    const uint32_t height = rd32(bytes + 12);
    const uint32_t width  = rd32(bytes + 16);
    uint32_t mip_count    = rd32(bytes + 28);
    if (width == 0 || height == 0 || width > 16384 || height > 16384) return false;
    if (mip_count == 0) mip_count = 1;

    const uint32_t pf_flags = rd32(bytes + 80);
    const uint32_t fourcc   = rd32(bytes + 84);
    const uint32_t rgb_bits = rd32(bytes + 88);
    const uint32_t r_mask   = rd32(bytes + 92);
    const uint32_t g_mask   = rd32(bytes + 96);
    const uint32_t b_mask   = rd32(bytes + 100);
    const uint32_t a_mask   = rd32(bytes + 104);

    size_t data_start = 128;
    TextureFormat fmt = TextureFormat::Unknown;
    bool is_block_compressed = false;
    uint32_t block_bytes = 0;
    bool needs_uncompressed_convert = false;

    if (pf_flags & kDdpfFourCC) {
        if (fourcc == kFourCC_DXT1) {
            fmt = TextureFormat::BC1;
            is_block_compressed = true;
            block_bytes = 8;
        } else if (fourcc == kFourCC_DXT3) {
            fmt = TextureFormat::BC2;
            is_block_compressed = true;
            block_bytes = 16;
        } else if (fourcc == kFourCC_DXT5) {
            fmt = TextureFormat::BC3;
            is_block_compressed = true;
            block_bytes = 16;
        } else if (fourcc == kFourCC_DX10) {
            if (byte_len < 148) return false;
            uint32_t dxgi_fmt = rd32(bytes + 128);
            data_start = 148;
            if (dxgi_fmt == 71 || dxgi_fmt == 72) {
                fmt = TextureFormat::BC1; is_block_compressed = true; block_bytes = 8;
            } else if (dxgi_fmt == 74 || dxgi_fmt == 75) {
                fmt = TextureFormat::BC2; is_block_compressed = true; block_bytes = 16;
            } else if (dxgi_fmt == 77 || dxgi_fmt == 78) {
                fmt = TextureFormat::BC3; is_block_compressed = true; block_bytes = 16;
            } else if (dxgi_fmt == 28 || dxgi_fmt == 29) {
                fmt = TextureFormat::RGBA8;
            } else if (dxgi_fmt == 87 || dxgi_fmt == 91) {
                fmt = TextureFormat::BGRA8;
            } else {
                return false;
            }
        } else {
            return false;
        }
    } else if (pf_flags & (kDdpfRgb | kDdpfLuminance)) {
        if (rgb_bits == 32 && r_mask == 0x000000FFu && g_mask == 0x0000FF00u && b_mask == 0x00FF0000u) {
            fmt = TextureFormat::RGBA8;
            if ((pf_flags & kDdpfAlphaPixels) == 0 || a_mask == 0) {
                needs_uncompressed_convert = true; // fill alpha=255
            }
        } else if (rgb_bits == 32 && r_mask == 0x00FF0000u && g_mask == 0x0000FF00u && b_mask == 0x000000FFu) {
            fmt = TextureFormat::RGBA8;
            needs_uncompressed_convert = true; // BGRA/BGRX -> RGBA8
        } else if (rgb_bits == 24 || rgb_bits == 16 || rgb_bits == 8 || rgb_bits == 32) {
            fmt = TextureFormat::RGBA8;
            needs_uncompressed_convert = true;
        } else {
            return false;
        }
    } else {
        return false;
    }

    out_tex.width = width;
    out_tex.height = height;
    out_tex.format = fmt;
    out_tex.name = debug_name;

    if (is_block_compressed) {
        size_t src_off = data_start;
        uint32_t mw = width;
        uint32_t mh = height;
        uint32_t valid_mips = 0;

        for (uint32_t m = 0; m < mip_count; ++m) {
            uint32_t bx = std::max(1u, (mw + 3u) / 4u);
            uint32_t by = std::max(1u, (mh + 3u) / 4u);
            uint32_t row_pitch = bx * block_bytes;
            uint32_t slice_pitch = row_pitch * by;
            if (src_off + slice_pitch > byte_len) {
                break;
            }

            TextureMip mip;
            mip.width = mw;
            mip.height = mh;
            mip.row_pitch = row_pitch;
            mip.slice_pitch = slice_pitch;
            mip.data_offset = static_cast<uint32_t>(out_tex.data.size());
            mip.data_size = slice_pitch;
            out_tex.mips.push_back(mip);

            out_tex.data.insert(out_tex.data.end(), bytes + src_off, bytes + src_off + slice_pitch);
            src_off += slice_pitch;
            ++valid_mips;

            if (mw == 1 && mh == 1) break;
            mw = std::max(1u, mw >> 1);
            mh = std::max(1u, mh >> 1);
        }
        out_tex.mip_count = valid_mips;
        return valid_mips > 0;
    }

    // Uncompressed pixel formats
    const uint32_t src_bpp = std::max(1u, rgb_bits / 8u);
    size_t src_off = data_start;
    uint32_t mw = width;
    uint32_t mh = height;
    uint32_t valid_mips = 0;

    for (uint32_t m = 0; m < mip_count; ++m) {
        const size_t src_slice = static_cast<size_t>(mw) * mh * src_bpp;
        if (src_off + src_slice > byte_len) break;

        TextureMip mip;
        mip.width = mw;
        mip.height = mh;
        mip.row_pitch = mw * 4u;
        mip.slice_pitch = mw * mh * 4u;
        mip.data_offset = static_cast<uint32_t>(out_tex.data.size());
        mip.data_size = mip.slice_pitch;
        out_tex.mips.push_back(mip);

        if (!needs_uncompressed_convert && src_bpp == 4) {
            out_tex.data.insert(out_tex.data.end(), bytes + src_off, bytes + src_off + src_slice);
        } else {
            const size_t dst_start = out_tex.data.size();
            out_tex.data.resize(dst_start + mip.slice_pitch);
            uint8_t* dst = out_tex.data.data() + dst_start;
            const uint8_t* src = bytes + src_off;
            const size_t npix = static_cast<size_t>(mw) * mh;
            const bool has_alpha = ((pf_flags & kDdpfAlphaPixels) != 0) && (a_mask != 0);

            if (src_bpp == 4 && r_mask == 0x00FF0000u && g_mask == 0x0000FF00u && b_mask == 0x000000FFu) {
                for (size_t i = 0; i < npix; ++i) {
                    dst[i * 4 + 0] = src[i * 4 + 2];
                    dst[i * 4 + 1] = src[i * 4 + 1];
                    dst[i * 4 + 2] = src[i * 4 + 0];
                    dst[i * 4 + 3] = has_alpha ? src[i * 4 + 3] : 255;
                }
            } else if (src_bpp == 3) {
                const bool is_bgr = (b_mask == 0x000000FFu || r_mask == 0x00FF0000u);
                for (size_t i = 0; i < npix; ++i) {
                    if (is_bgr) {
                        dst[i * 4 + 0] = src[i * 3 + 2];
                        dst[i * 4 + 1] = src[i * 3 + 1];
                        dst[i * 4 + 2] = src[i * 3 + 0];
                    } else {
                        dst[i * 4 + 0] = src[i * 3 + 0];
                        dst[i * 4 + 1] = src[i * 3 + 1];
                        dst[i * 4 + 2] = src[i * 3 + 2];
                    }
                    dst[i * 4 + 3] = 255;
                }
            } else if ((pf_flags & kDdpfLuminance) && src_bpp == 1) {
                for (size_t i = 0; i < npix; ++i) {
                    uint8_t v = src[i];
                    dst[i * 4 + 0] = v;
                    dst[i * 4 + 1] = v;
                    dst[i * 4 + 2] = v;
                    dst[i * 4 + 3] = 255;
                }
            } else {
                for (size_t i = 0; i < npix; ++i) {
                    uint32_t px = 0;
                    for (uint32_t b = 0; b < src_bpp; ++b) {
                        px |= static_cast<uint32_t>(src[i * src_bpp + b]) << (b * 8);
                    }
                    dst[i * 4 + 0] = extract_channel(px, r_mask, 0);
                    dst[i * 4 + 1] = extract_channel(px, g_mask, 0);
                    dst[i * 4 + 2] = extract_channel(px, b_mask, 0);
                    dst[i * 4 + 3] = has_alpha ? extract_channel(px, a_mask, 255) : 255;
                }
            }
        }

        src_off += src_slice;
        ++valid_mips;

        if (mw == 1 && mh == 1) break;
        mw = std::max(1u, mw >> 1);
        mh = std::max(1u, mh >> 1);
    }

    out_tex.mip_count = valid_mips;
    return valid_mips > 0;
}

bool LoadDDSFromVFS(const VirtualFileSystem& vfs, const std::string& virtual_path, TextureData& out_tex) {
    std::vector<uint8_t> raw;
    if (!vfs.ReadBytes(virtual_path, raw)) return false;
    return ParseDDS(raw.data(), raw.size(), out_tex, virtual_path);
}

bool DecodeMipToRGBA8(const TextureData& tex, uint32_t mip_index,
                      std::vector<uint8_t>& out_rgba, uint32_t& out_w, uint32_t& out_h) {
    if (!tex.valid() || mip_index >= tex.mips.size()) return false;
    const TextureMip& mip = tex.mips[mip_index];
    if (mip.width == 0u || mip.height == 0u || mip.width > 16384u || mip.height > 16384u) return false;

    size_t required_bytes = 0u;
    if (tex.format == TextureFormat::RGBA8 || tex.format == TextureFormat::RGBA8_SRGB || tex.format == TextureFormat::BGRA8) {
        required_bytes = static_cast<size_t>(mip.width) * mip.height * 4u;
    } else if (tex.format == TextureFormat::BC1 || tex.format == TextureFormat::BC2 || tex.format == TextureFormat::BC3) {
        const uint32_t block_bytes = (tex.format == TextureFormat::BC1) ? 8u : 16u;
        const uint32_t bx_cnt = std::max(1u, (mip.width + 3u) / 4u);
        const uint32_t by_cnt = std::max(1u, (mip.height + 3u) / 4u);
        required_bytes = static_cast<size_t>(bx_cnt) * by_cnt * block_bytes;
    } else {
        // BC4/BC5/BC7 are uploaded natively to GPU; return false safely without reading OOB.
        return false;
    }

    if (mip.data_offset > tex.data.size() ||
        mip.data_size < required_bytes ||
        required_bytes > tex.data.size() - mip.data_offset ||
        mip.data_size > tex.data.size() - mip.data_offset) {
        return false;
    }

    out_w = mip.width;
    out_h = mip.height;
    out_rgba.resize(static_cast<size_t>(out_w) * out_h * 4u);
    const uint8_t* src = tex.data.data() + mip.data_offset;

    if (tex.format == TextureFormat::RGBA8 || tex.format == TextureFormat::RGBA8_SRGB) {
        std::memcpy(out_rgba.data(), src, out_rgba.size());
        return true;
    }
    if (tex.format == TextureFormat::BGRA8) {
        const size_t npix = static_cast<size_t>(out_w) * out_h;
        for (size_t i = 0; i < npix; ++i) {
            out_rgba[i * 4 + 0] = src[i * 4 + 2];
            out_rgba[i * 4 + 1] = src[i * 4 + 1];
            out_rgba[i * 4 + 2] = src[i * 4 + 0];
            out_rgba[i * 4 + 3] = src[i * 4 + 3];
        }
        return true;
    }

    const uint32_t block_bytes = (tex.format == TextureFormat::BC1) ? 8u : 16u;
    const uint32_t bx_cnt = std::max(1u, (out_w + 3u) / 4u);
    const uint32_t by_cnt = std::max(1u, (out_h + 3u) / 4u);

    uint8_t blk_px[16][4];
    for (uint32_t by = 0; by < by_cnt; ++by) {
        for (uint32_t bx = 0; bx < bx_cnt; ++bx) {
            const uint8_t* blk = src + (static_cast<size_t>(by) * bx_cnt + bx) * block_bytes;
            if (tex.format == TextureFormat::BC1) {
                decode_bc1_block(blk, blk_px, true);
            } else if (tex.format == TextureFormat::BC2) {
                decode_bc2_block(blk, blk_px);
            } else if (tex.format == TextureFormat::BC3) {
                decode_bc3_block(blk, blk_px);
            } else {
                return false;
            }

            for (uint32_t py = 0; py < 4; ++py) {
                uint32_t y = by * 4 + py;
                if (y >= out_h) continue;
                for (uint32_t px = 0; px < 4; ++px) {
                    uint32_t x = bx * 4 + px;
                    if (x >= out_w) continue;
                    uint8_t* dst = out_rgba.data() + (static_cast<size_t>(y) * out_w + x) * 4u;
                    const uint8_t* sp = blk_px[py * 4 + px];
                    dst[0] = sp[0];
                    dst[1] = sp[1];
                    dst[2] = sp[2];
                    dst[3] = sp[3];
                }
            }
        }
    }
    return true;
}

namespace {

// One block of 4x4 pixels: the ends of the diagonal of its colours, pulled in a little, and the nearest of the four steps
void encode_bc1_block(const uint8_t px[16][4], uint8_t out[8]) {
    int lo[3] = { 255, 255, 255 }, hi[3] = { 0, 0, 0 };
    for (int i = 0; i < 16; ++i) {
        for (int c = 0; c < 3; ++c) {
            lo[c] = std::min<int>(lo[c], px[i][c]);
            hi[c] = std::max<int>(hi[c], px[i][c]);
        }
    }
    // Which way the diagonal runs: green goes up, the other two up or down with it
    const int mid[3] = { (lo[0] + hi[0]) / 2, (lo[1] + hi[1]) / 2, (lo[2] + hi[2]) / 2 };
    int along_r = 0, along_b = 0;
    for (int i = 0; i < 16; ++i) {
        const int g = px[i][1] - mid[1];
        along_r += (px[i][0] - mid[0]) * g;
        along_b += (px[i][2] - mid[2]) * g;
    }
    for (int c = 0; c < 3; ++c) {
        const int inset = (hi[c] - lo[c]) / 16;
        lo[c] += inset;
        hi[c] -= inset;
    }
    if (along_r < 0) std::swap(lo[0], hi[0]);
    if (along_b < 0) std::swap(lo[2], hi[2]);
    const auto pack = [](const int c[3]) {
        return static_cast<uint16_t>((((c[0] * 31 + 127) / 255) << 11) | (((c[1] * 63 + 127) / 255) << 5) | ((c[2] * 31 + 127) / 255));
    };
    uint16_t c0 = pack(hi), c1 = pack(lo);
    if (c0 < c1) std::swap(c0, c1);
    uint32_t bits = 0u;
    if (c0 != c1) {
        uint8_t a[3], b[3];
        unpack_rgb565(c0, a[0], a[1], a[2]);
        unpack_rgb565(c1, b[0], b[1], b[2]);
        const int d[3] = { a[0] - b[0], a[1] - b[1], a[2] - b[2] };
        const int len = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
        for (int i = 0; i < 16; ++i) {
            const int t = (px[i][0] - b[0]) * d[0] + (px[i][1] - b[1]) * d[1] + (px[i][2] - b[2]) * d[2]; // 0 at c1, len at c0
            const int step = std::clamp((t * 6 + len) / (2 * len), 0, 3);                                  // thirds of the way
            static constexpr uint32_t kIndex[4] = { 1u, 3u, 2u, 0u };
            bits |= kIndex[step] << (i * 2);
        }
    }
    out[0] = static_cast<uint8_t>(c0); out[1] = static_cast<uint8_t>(c0 >> 8);
    out[2] = static_cast<uint8_t>(c1); out[3] = static_cast<uint8_t>(c1 >> 8);
    for (int i = 0; i < 4; ++i) out[4 + i] = static_cast<uint8_t>(bits >> (i * 8));
}

} // namespace

void CompressBC1(TextureData& tex) {
    if (!tex.valid() || tex.format != TextureFormat::RGBA8) return;
    std::vector<uint8_t> data;
    std::vector<TextureMip> mips;
    for (const TextureMip& m : tex.mips) {
        const uint32_t bw = std::max(1u, (m.width + 3u) / 4u), bh = std::max(1u, (m.height + 3u) / 4u);
        TextureMip o;
        o.width = m.width;
        o.height = m.height;
        o.row_pitch = bw * 8u;
        o.slice_pitch = bw * bh * 8u;
        o.data_offset = static_cast<uint32_t>(data.size());
        o.data_size = o.slice_pitch;
        data.resize(data.size() + o.data_size);
        const uint8_t* src = tex.data.data() + m.data_offset;
        uint8_t* dst = data.data() + o.data_offset;
        uint8_t px[16][4];
        for (uint32_t by = 0; by < bh; ++by) {
            for (uint32_t bx = 0; bx < bw; ++bx, dst += 8) {
                for (uint32_t i = 0; i < 16u; ++i) {
                    const uint32_t x = std::min(bx * 4u + (i & 3u), m.width - 1u), y = std::min(by * 4u + (i >> 2), m.height - 1u);
                    std::memcpy(px[i], src + (static_cast<size_t>(y) * m.width + x) * 4u, 4u);
                }
                encode_bc1_block(px, dst);
            }
        }
        mips.push_back(o);
    }
    tex.data = std::move(data);
    tex.mips = std::move(mips);
    tex.mip_count = static_cast<uint32_t>(tex.mips.size());
    tex.format = TextureFormat::BC1;
}

void GenerateRGBA8Mipmaps(TextureData& tex) {
    if (!tex.valid() || tex.format != TextureFormat::RGBA8 || tex.mips.empty()) return;
    tex.mips.resize(1);
    tex.data.resize(tex.mips[0].data_offset + tex.mips[0].data_size);

    uint32_t cur_w = tex.mips[0].width;
    uint32_t cur_h = tex.mips[0].height;
    uint32_t cur_off = tex.mips[0].data_offset;

    while (cur_w > 1 || cur_h > 1) {
        uint32_t next_w = std::max(1u, cur_w >> 1);
        uint32_t next_h = std::max(1u, cur_h >> 1);

        TextureMip mip;
        mip.width = next_w;
        mip.height = next_h;
        mip.row_pitch = next_w * 4u;
        mip.slice_pitch = next_w * next_h * 4u;
        mip.data_offset = static_cast<uint32_t>(tex.data.size());
        mip.data_size = mip.slice_pitch;

        tex.data.resize(mip.data_offset + mip.data_size);
        const uint8_t* src = tex.data.data() + cur_off;
        uint8_t* dst = tex.data.data() + mip.data_offset;

        for (uint32_t y = 0; y < next_h; ++y) {
            uint32_t sy0 = std::min(y * 2, cur_h - 1);
            uint32_t sy1 = std::min(y * 2 + 1, cur_h - 1);
            for (uint32_t x = 0; x < next_w; ++x) {
                uint32_t sx0 = std::min(x * 2, cur_w - 1);
                uint32_t sx1 = std::min(x * 2 + 1, cur_w - 1);
                const uint8_t* p00 = src + (static_cast<size_t>(sy0) * cur_w + sx0) * 4u;
                const uint8_t* p10 = src + (static_cast<size_t>(sy0) * cur_w + sx1) * 4u;
                const uint8_t* p01 = src + (static_cast<size_t>(sy1) * cur_w + sx0) * 4u;
                const uint8_t* p11 = src + (static_cast<size_t>(sy1) * cur_w + sx1) * 4u;
                uint8_t* d = dst + (static_cast<size_t>(y) * next_w + x) * 4u;
                for (int c = 0; c < 4; ++c) {
                    d[c] = static_cast<uint8_t>((p00[c] + p10[c] + p01[c] + p11[c] + 2) >> 2);
                }
            }
        }

        tex.mips.push_back(mip);
        cur_w = next_w;
        cur_h = next_h;
        cur_off = mip.data_offset;
    }

    tex.mip_count = static_cast<uint32_t>(tex.mips.size());
}

uint32_t StitchTerrainColormap(const VirtualFileSystem& vfs,
                               const TerrainData& terrain,
                               uint32_t target_size,
                               bool flip_vertical,
                               TextureData& out_colormap) {
    if (target_size == 0) target_size = 2048;

    // 1. Discover all Colormaps/txXXxYY.dds tiles
    struct TileEntry {
        int tx = 0;
        int ty = 0;
        std::string path;
    };
    std::vector<TileEntry> tiles;
    int max_coord = -1;

    auto candidates = vfs.FindByPrefix("colormaps/");
    for (const auto& p : candidates) {
        int tx = 0, ty = 0;
        if (parse_colormap_tile_coords(p, tx, ty)) {
            tiles.push_back({tx, ty, p});
            max_coord = std::max(max_coord, std::max(tx, ty));
        }
    }

    // Infer tile grid count (typically 8x8 for 1025 heightmap, 4x4 for 513 heightmap, 2x2 for 257)
    uint32_t grid_n = 8;
    if (terrain.width > 1) {
        uint32_t inferred = (terrain.width - 1) / 128;
        if (inferred >= 2 && inferred <= 16) {
            grid_n = inferred;
        }
    }
    if (max_coord >= static_cast<int>(grid_n)) {
        // Round up to next power of 2
        grid_n = 1;
        while (static_cast<int>(grid_n) <= max_coord) grid_n <<= 1;
    }

    // Ensure target_size is cleanly divisible by grid_n
    const uint32_t tile_px = std::max(64u, target_size / grid_n);
    const uint32_t atlas_size = tile_px * grid_n;

    out_colormap = TextureData{};
    out_colormap.width = atlas_size;
    out_colormap.height = atlas_size;
    out_colormap.format = TextureFormat::RGBA8;
    out_colormap.name = "terrain_stitched_colormap";

    TextureMip mip0;
    mip0.width = atlas_size;
    mip0.height = atlas_size;
    mip0.row_pitch = atlas_size * 4u;
    mip0.slice_pitch = atlas_size * atlas_size * 4u;
    mip0.data_offset = 0;
    mip0.data_size = mip0.slice_pitch;
    out_colormap.mips.push_back(mip0);
    out_colormap.data.resize(mip0.slice_pitch);

    // 2. Pre-fill atlas with natural terrain/seabed fallback color so missing ocean tiles look seamless
    for (uint32_t y = 0; y < atlas_size; ++y) {
        float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(atlas_size);
        float wz = (v - 0.5f) * terrain.world_size_z;
        for (uint32_t x = 0; x < atlas_size; ++x) {
            float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(atlas_size);
            float wx = (u - 0.5f) * terrain.world_size_x;
            float h = terrain.valid() ? terrain.sample_height(wx, wz) : 0.0f;
            float rel = h - terrain.water_height;

            uint8_t r, g, b;
            if (rel < -6.0f) {
                r = 38; g = 62; b = 74;   // Deep sandy-blue ocean floor
            } else if (rel < 1.5f) {
                float t = saturate((rel + 6.0f) / 7.5f);
                r = static_cast<uint8_t>(lerp(38.0f, 198.0f, t));
                g = static_cast<uint8_t>(lerp(62.0f, 182.0f, t));
                b = static_cast<uint8_t>(lerp(74.0f, 146.0f, t));
            } else if (rel < 14.0f) {
                float t = saturate((rel - 1.5f) / 12.5f);
                r = static_cast<uint8_t>(lerp(182.0f, 88.0f, t));
                g = static_cast<uint8_t>(lerp(168.0f, 108.0f, t));
                b = static_cast<uint8_t>(lerp(126.0f, 66.0f, t));
            } else {
                r = 104; g = 98; b = 82;
            }
            uint8_t* dst = out_colormap.data.data() + (static_cast<size_t>(y) * atlas_size + x) * 4u;
            dst[0] = r; dst[1] = g; dst[2] = b; dst[3] = 255;
        }
    }

    // 3. Decode each real TC2 Colormap DDS tile and blit into its exact grid cell
    uint32_t stitched_count = 0;
    std::vector<uint8_t> tile_rgba;
    for (const auto& t : tiles) {
        if (t.tx < 0 || t.ty < 0 ||
            static_cast<uint32_t>(t.tx) >= grid_n ||
            static_cast<uint32_t>(t.ty) >= grid_n) {
            continue;
        }
        TextureData dds;
        if (!LoadDDSFromVFS(vfs, t.path, dds)) continue;

        // Pick the mip closest to tile_px (e.g., mip 1 = 256x256 when tile is 512x512 and atlas is 8*256=2048!)
        uint32_t chosen_mip = 0;
        for (uint32_t m = 0; m < dds.mips.size(); ++m) {
            if (dds.mips[m].width == tile_px && dds.mips[m].height == tile_px) {
                chosen_mip = m;
                break;
            }
            if (dds.mips[m].width >= tile_px && dds.mips[m].height >= tile_px) {
                chosen_mip = m;
            }
        }

        uint32_t tw = 0, th = 0;
        if (!DecodeMipToRGBA8(dds, chosen_mip, tile_rgba, tw, th)) continue;

        const uint32_t dst_x0 = static_cast<uint32_t>(t.tx) * tile_px;
        const uint32_t dst_y0 = static_cast<uint32_t>(t.ty) * tile_px;

        for (uint32_t dy = 0; dy < tile_px; ++dy) {
            uint32_t sy = (th == tile_px) ? dy : std::min(th - 1, (dy * th) / tile_px);
            uint32_t atlas_y = dst_y0 + dy;
            if (flip_vertical) {
                atlas_y = (atlas_size - 1) - atlas_y;
            }
            uint8_t* dst_row = out_colormap.data.data() + (static_cast<size_t>(atlas_y) * atlas_size + dst_x0) * 4u;
            const uint8_t* src_row = tile_rgba.data() + static_cast<size_t>(sy) * tw * 4u;

            if (tw == tile_px) {
                std::memcpy(dst_row, src_row, static_cast<size_t>(tile_px) * 4u);
            } else {
                for (uint32_t dx = 0; dx < tile_px; ++dx) {
                    uint32_t sx = std::min(tw - 1, (dx * tw) / tile_px);
                    std::memcpy(dst_row + dx * 4u, src_row + sx * 4u, 4u);
                }
            }
        }
        ++stitched_count;
    }

    // 4. Generate full mipmap chain for razor-sharp terrain anisotropic filtering
    GenerateRGBA8Mipmaps(out_colormap);
    return stitched_count;
}

} // namespace turncoat::assets

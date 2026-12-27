#include "wav_loader.h"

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

constexpr uint32_t make_tag(char a, char b, char c, char d) {
    return static_cast<uint32_t>(static_cast<uint8_t>(a)) |
           (static_cast<uint32_t>(static_cast<uint8_t>(b)) << 8) |
           (static_cast<uint32_t>(static_cast<uint8_t>(c)) << 16) |
           (static_cast<uint32_t>(static_cast<uint8_t>(d)) << 24);
}

constexpr uint32_t kTagRIFF = make_tag('R', 'I', 'F', 'F');
constexpr uint32_t kTagWAVE = make_tag('W', 'A', 'V', 'E');
constexpr uint32_t kTagFmt  = make_tag('f', 'm', 't', ' ');
constexpr uint32_t kTagData = make_tag('d', 'a', 't', 'a');

} // namespace

bool ParseWav(const uint8_t* bytes, size_t byte_len, WavSoundData& out_wav, const std::string& debug_name) {
    out_wav = WavSoundData{};
    if (!bytes || byte_len < 44) return false;
    if (rd32(bytes + 0) != kTagRIFF || rd32(bytes + 8) != kTagWAVE) return false;

    bool has_fmt = false;
    bool has_data = false;

    size_t off = 12;
    while (off + 8 <= byte_len) {
        uint32_t chunk_id = rd32(bytes + off);
        uint32_t chunk_sz = rd32(bytes + off + 4);
        off += 8;

        if (off + chunk_sz > byte_len) {
            // Clamp truncated data chunk safely if RIFF size was slightly off
            chunk_sz = static_cast<uint32_t>(byte_len - off);
        }

        if (chunk_id == kTagFmt && chunk_sz >= 16) {
            out_wav.format_tag      = rd16(bytes + off + 0);
            out_wav.channels        = rd16(bytes + off + 2);
            out_wav.sample_rate     = rd32(bytes + off + 4);
            out_wav.bits_per_sample = rd16(bytes + off + 14);
            has_fmt = (out_wav.format_tag == 1 || out_wav.format_tag == 3) &&
                      out_wav.channels >= 1 && out_wav.channels <= 8 &&
                      out_wav.sample_rate >= 4000 && out_wav.sample_rate <= 192000;
        } else if (chunk_id == kTagData && chunk_sz > 0) {
            out_wav.pcm_data.assign(bytes + off, bytes + off + chunk_sz);
            has_data = true;
        }

        off += chunk_sz;
        if (chunk_sz & 1u) ++off; // RIFF chunks are word-aligned
    }

    out_wav.name = debug_name;
    return has_fmt && has_data && out_wav.valid();
}

bool LoadWavFromVFS(const VirtualFileSystem& vfs, const std::string& virtual_path, WavSoundData& out_wav) {
    std::vector<uint8_t> bytes;
    if (!vfs.ReadBytes(virtual_path, bytes)) return false;
    return ParseWav(bytes.data(), bytes.size(), out_wav, virtual_path);
}

} // namespace turncoat::assets

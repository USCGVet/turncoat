#pragma once

#include "../core/types.h"

#include <cstdint>
#include <string>

namespace turncoat::audio {

enum class OggDecodeBackend : uint8_t {
    None = 0,
    DiskCache = 1,
    MediaFoundation = 2,
    FfmpegPipe = 3
};

struct OggDecodeOptions {
    bool enable_disk_cache = true;
    bool try_media_foundation = true;
    bool allow_ffmpeg_fallback = true;
    // Empty = per-user cache (%LOCALAPPDATA%\Turncoat\cache\audio). Decoded game audio is derived
    // from the player's own install and must never be written next to the executable or into the repo.
    std::string cache_dir;
};

struct OggDecodeInfo {
    OggDecodeBackend backend = OggDecodeBackend::None;
    double elapsed_ms = 0.0;
    std::string cache_path;
};

// Decodes raw .ogg Vorbis bytes in memory into 16-bit PCM WavSoundData.
// Order:
//   1. Instant disk cache lookup (<2ms) keyed by content hash
//   2. Windows Media Foundation in-memory source reader (zero subprocess)
//   3. Rock-solid ffmpeg.exe anonymous Win32 pipe fallback (CREATE_NO_WINDOW)
// Decoded PCM is saved to the disk cache for near-instant subsequent launches.
bool DecodeOggToWav(
    const uint8_t* ogg_bytes,
    size_t ogg_len,
    const std::string& logical_name,
    WavSoundData& out_wav,
    const OggDecodeOptions& opts = {},
    OggDecodeInfo* out_info = nullptr,
    std::string* out_error = nullptr);

// Convenience overload reading a .ogg file directly from disk.
bool DecodeOggFileToWav(
    const std::string& file_path,
    const std::string& logical_name,
    WavSoundData& out_wav,
    const OggDecodeOptions& opts = {},
    OggDecodeInfo* out_info = nullptr,
    std::string* out_error = nullptr);

// Parses a RIFF/WAVE PCM buffer (supports streaming WAV headers with 0xFFFFFFFF chunk sizes).
bool ParsePcmWavBuffer(
    const uint8_t* bytes,
    size_t byte_len,
    const std::string& logical_name,
    WavSoundData& out_wav);

const char* OggDecodeBackendName(OggDecodeBackend b);

} // namespace turncoat::audio

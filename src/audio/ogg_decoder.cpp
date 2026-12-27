#include "ogg_decoder.h"
#include "../core/user_paths.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <thread>
#include <vector>

#ifdef _MSC_VER
#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfreadwrite.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "ole32.lib")
#endif

namespace turncoat::audio {

namespace {

inline uint16_t rd_u16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

inline uint32_t rd_u32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

inline void wr_u16(uint8_t* p, uint16_t v) {
    p[0] = static_cast<uint8_t>(v & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
}

inline void wr_u32(uint8_t* p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    p[2] = static_cast<uint8_t>((v >> 16) & 0xFFu);
    p[3] = static_cast<uint8_t>((v >> 24) & 0xFFu);
}

uint64_t fnv1a_64(const uint8_t* data, size_t len) {
    uint64_t h = 14695981039346656037ULL;
    for (size_t i = 0; i < len; ++i) {
        h ^= static_cast<uint64_t>(data[i]);
        h *= 1099511628211ULL;
    }
    h ^= static_cast<uint64_t>(len);
    h *= 1099511628211ULL;
    return h;
}

std::string sanitize_cache_prefix(const std::string& name) {
    std::string out;
    out.reserve(std::min<size_t>(name.size(), 40));
    for (char c : name) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '_' || c == '-') {
            out.push_back(c);
        } else {
            out.push_back('_');
        }
        if (out.size() >= 40) break;
    }
    if (out.empty()) out = "clip";
    return out;
}

std::string build_cache_file_path(const std::string& cache_dir,
                                  const std::string& logical_name,
                                  const uint8_t* ogg_bytes,
                                  size_t ogg_len) {
    const uint64_t hash = fnv1a_64(ogg_bytes, ogg_len);
    char hex[20]{};
    std::snprintf(hex, sizeof(hex), "%016llx", static_cast<unsigned long long>(hash));
    std::filesystem::path dir(cache_dir);
    std::string fname = sanitize_cache_prefix(logical_name) + "_" + hex + ".wav";
    return (dir / fname).string();
}

bool read_file_bytes(const std::string& path, std::vector<uint8_t>& out) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) return false;
    const std::streamoff sz = f.tellg();
    if (sz <= 0) return false;
    out.resize(static_cast<size_t>(sz));
    f.seekg(0, std::ios::beg);
    return static_cast<bool>(f.read(reinterpret_cast<char*>(out.data()), sz));
}

bool read_wav_cache_file(const std::string& path,
                         const std::string& logical_name,
                         WavSoundData& out_wav) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) return false;
    const std::streamoff total_sz = f.tellg();
    if (total_sz < 44) return false;
    f.seekg(0, std::ios::beg);

    uint8_t hdr[44]{};
    if (!f.read(reinterpret_cast<char*>(hdr), sizeof(hdr))) return false;
    if (std::memcmp(hdr + 0, "RIFF", 4) != 0 ||
        std::memcmp(hdr + 8, "WAVE", 4) != 0 ||
        std::memcmp(hdr + 12, "fmt ", 4) != 0 ||
        rd_u32(hdr + 16) != 16u ||
        std::memcmp(hdr + 36, "data", 4) != 0) {
        // Fallback to general parser for non-canonical WAV layout
        std::vector<uint8_t> raw;
        return read_file_bytes(path, raw) && ParsePcmWavBuffer(raw.data(), raw.size(), logical_name, out_wav);
    }

    const uint16_t format_tag = rd_u16(hdr + 20);
    const uint16_t channels = rd_u16(hdr + 22);
    const uint32_t sample_rate = rd_u32(hdr + 24);
    const uint16_t bits_per_sample = rd_u16(hdr + 34);
    const uint32_t data_size = rd_u32(hdr + 40);
    if ((format_tag != 1u && format_tag != 3u) || channels == 0u || sample_rate == 0u || bits_per_sample == 0u) {
        return false;
    }
    const size_t avail = static_cast<size_t>(total_sz - 44);
    if (avail != static_cast<size_t>(data_size)) return false; // cut off: the sound is decoded anew
    const size_t read_sz = avail;
    if (read_sz == 0u) return false;

    out_wav = WavSoundData{};
    out_wav.name = logical_name;
    out_wav.format_tag = format_tag;
    out_wav.channels = channels;
    out_wav.sample_rate = sample_rate;
    out_wav.bits_per_sample = bits_per_sample;
    out_wav.pcm_data.resize(read_sz);
    if (!f.read(reinterpret_cast<char*>(out_wav.pcm_data.data()), static_cast<std::streamsize>(read_sz))) {
        out_wav = WavSoundData{};
        return false;
    }
    return out_wav.valid();
}

bool write_wav_cache_file(const std::string& path, const WavSoundData& wav) {
    if (!wav.valid() || wav.pcm_data.empty()) return false;
    if (wav.pcm_data.size() > 0x7FFFFFF0u) return false;

    std::error_code ec;
    std::filesystem::path p(path);
    if (p.has_parent_path()) {
        std::filesystem::create_directories(p.parent_path(), ec);
    }

    const uint32_t data_size = static_cast<uint32_t>(wav.pcm_data.size());
    const uint32_t riff_size = 36u + data_size;
    const uint16_t block_align = static_cast<uint16_t>((wav.channels * wav.bits_per_sample) / 8u);
    const uint32_t byte_rate = wav.sample_rate * static_cast<uint32_t>(block_align);

    uint8_t hdr[44]{};
    std::memcpy(hdr + 0, "RIFF", 4);
    wr_u32(hdr + 4, riff_size);
    std::memcpy(hdr + 8, "WAVE", 4);
    std::memcpy(hdr + 12, "fmt ", 4);
    wr_u32(hdr + 16, 16u);
    wr_u16(hdr + 20, wav.format_tag);
    wr_u16(hdr + 22, wav.channels);
    wr_u32(hdr + 24, wav.sample_rate);
    wr_u32(hdr + 28, byte_rate);
    wr_u16(hdr + 32, block_align);
    wr_u16(hdr + 34, wav.bits_per_sample);
    std::memcpy(hdr + 36, "data", 4);
    wr_u32(hdr + 40, data_size);

    std::string tmp_path = path + ".tmp";
    {
        std::ofstream f(tmp_path, std::ios::binary | std::ios::trunc);
        if (!f) return false;
        f.write(reinterpret_cast<const char*>(hdr), sizeof(hdr));
        f.write(reinterpret_cast<const char*>(wav.pcm_data.data()), static_cast<std::streamsize>(wav.pcm_data.size()));
        if (!f.good()) return false;
    }

    if (!MoveFileExA(tmp_path.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileA(tmp_path.c_str());
        return false;
    }
    return true;
}

// ============================================================================
// Primary Path: Windows Media Foundation in-memory Ogg Vorbis decoder
// ============================================================================
bool decode_with_media_foundation(const uint8_t* ogg_bytes,
                                  size_t ogg_len,
                                  const std::string& logical_name,
                                  WavSoundData& out_wav,
                                  std::string* out_error) {
    static std::mutex mf_init_mtx;
    bool mf_started = false;
    bool com_inited = false;

    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (SUCCEEDED(hr)) {
        com_inited = true;
    } else if (hr != RPC_E_CHANGED_MODE) {
        if (out_error) *out_error = "CoInitializeEx failed";
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(mf_init_mtx);
        hr = MFStartup(MF_VERSION, MFSTARTUP_LITE);
        if (FAILED(hr)) {
            hr = MFStartup(MF_VERSION, MFSTARTUP_FULL);
        }
        mf_started = SUCCEEDED(hr);
    }
    if (!mf_started) {
        if (com_inited) CoUninitialize();
        if (out_error) *out_error = "MFStartup failed";
        return false;
    }

    auto cleanup_mf = [&]() {
        std::lock_guard<std::mutex> lock(mf_init_mtx);
        MFShutdown();
        if (com_inited) CoUninitialize();
    };

    HGLOBAL hmem = GlobalAlloc(GMEM_MOVEABLE, ogg_len);
    if (!hmem) {
        cleanup_mf();
        if (out_error) *out_error = "GlobalAlloc failed";
        return false;
    }
    void* ptr = GlobalLock(hmem);
    if (!ptr) {
        GlobalFree(hmem);
        cleanup_mf();
        if (out_error) *out_error = "GlobalLock failed";
        return false;
    }
    std::memcpy(ptr, ogg_bytes, ogg_len);
    GlobalUnlock(hmem);

    IStream* istream = nullptr;
    hr = CreateStreamOnHGlobal(hmem, TRUE, &istream);
    if (FAILED(hr) || !istream) {
        GlobalFree(hmem);
        cleanup_mf();
        if (out_error) *out_error = "CreateStreamOnHGlobal failed";
        return false;
    }

    IMFByteStream* byte_stream = nullptr;
    hr = MFCreateMFByteStreamOnStream(istream, &byte_stream);
    istream->Release();
    if (FAILED(hr) || !byte_stream) {
        cleanup_mf();
        if (out_error) *out_error = "MFCreateMFByteStreamOnStream failed";
        return false;
    }

    // Hint container extension & MIME type so Windows Ogg Vorbis MFT recognizes the stream
    IMFAttributes* bs_attrs = nullptr;
    if (SUCCEEDED(byte_stream->QueryInterface(IID_PPV_ARGS(&bs_attrs))) && bs_attrs) {
        bs_attrs->SetString(MF_BYTESTREAM_ORIGIN_NAME, L"tc2_clip.ogg");
        bs_attrs->SetString(MF_BYTESTREAM_CONTENT_TYPE, L"audio/ogg");
        bs_attrs->Release();
    }

    IMFSourceReader* reader = nullptr;
    hr = MFCreateSourceReaderFromByteStream(byte_stream, nullptr, &reader);
    byte_stream->Release();
    if (FAILED(hr) || !reader) {
        cleanup_mf();
        if (out_error) *out_error = "MFCreateSourceReaderFromByteStream unsupported for Ogg Vorbis";
        return false;
    }

    auto release_reader = [&]() {
        if (reader) reader->Release();
        cleanup_mf();
    };

    reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS), FALSE);
    hr = reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM), TRUE);
    if (FAILED(hr)) {
        release_reader();
        if (out_error) *out_error = "MF audio stream selection failed";
        return false;
    }

    IMFMediaType* partial_type = nullptr;
    hr = MFCreateMediaType(&partial_type);
    if (FAILED(hr) || !partial_type) {
        release_reader();
        if (out_error) *out_error = "MFCreateMediaType failed";
        return false;
    }
    partial_type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
    partial_type->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
    partial_type->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16u);
    hr = reader->SetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM), nullptr, partial_type);
    partial_type->Release();
    if (FAILED(hr)) {
        release_reader();
        if (out_error) *out_error = "MF SetCurrentMediaType PCM16 failed";
        return false;
    }

    IMFMediaType* actual_type = nullptr;
    hr = reader->GetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM), &actual_type);
    if (FAILED(hr) || !actual_type) {
        release_reader();
        if (out_error) *out_error = "MF GetCurrentMediaType failed";
        return false;
    }

    WAVEFORMATEX* wfx = nullptr;
    UINT32 wfx_size = 0;
    hr = MFCreateWaveFormatExFromMFMediaType(actual_type, &wfx, &wfx_size);
    actual_type->Release();
    if (FAILED(hr) || !wfx) {
        release_reader();
        if (out_error) *out_error = "MFCreateWaveFormatExFromMFMediaType failed";
        return false;
    }

    WavSoundData decoded;
    decoded.name = logical_name;
    decoded.format_tag = (wfx->wFormatTag == WAVE_FORMAT_EXTENSIBLE) ? 1u : wfx->wFormatTag;
    decoded.channels = wfx->nChannels;
    decoded.sample_rate = wfx->nSamplesPerSec;
    decoded.bits_per_sample = wfx->wBitsPerSample;
    CoTaskMemFree(wfx);

    if (decoded.channels == 0 || decoded.sample_rate == 0 ||
        (decoded.bits_per_sample != 16u && decoded.bits_per_sample != 32u)) {
        release_reader();
        if (out_error) *out_error = "MF returned invalid PCM format";
        return false;
    }

    decoded.pcm_data.reserve(ogg_len * 8u);
    for (;;) {
        DWORD flags = 0;
        IMFSample* sample = nullptr;
        hr = reader->ReadSample(
            static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM),
            0, nullptr, &flags, nullptr, &sample);
        if (FAILED(hr)) {
            if (sample) sample->Release();
            release_reader();
            if (out_error) *out_error = "MF ReadSample failed";
            return false;
        }
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM) {
            if (sample) sample->Release();
            break;
        }
        if (sample) {
            IMFMediaBuffer* buf = nullptr;
            if (SUCCEEDED(sample->ConvertToContiguousBuffer(&buf)) && buf) {
                BYTE* audio_ptr = nullptr;
                DWORD audio_len = 0;
                if (SUCCEEDED(buf->Lock(&audio_ptr, nullptr, &audio_len)) && audio_ptr && audio_len > 0) {
                    const size_t old_sz = decoded.pcm_data.size();
                    decoded.pcm_data.resize(old_sz + audio_len);
                    std::memcpy(decoded.pcm_data.data() + old_sz, audio_ptr, audio_len);
                    buf->Unlock();
                }
                buf->Release();
            }
            sample->Release();
        }
    }

    release_reader();

    if (!decoded.valid()) {
        if (out_error) *out_error = "MF decoded 0 PCM bytes";
        return false;
    }

    out_wav = std::move(decoded);
    return true;
}

// ============================================================================
// Rock-Solid Fallback: ffmpeg.exe via anonymous Win32 pipes (CREATE_NO_WINDOW)
// ============================================================================
bool decode_with_ffmpeg_pipe(const uint8_t* ogg_bytes,
                             size_t ogg_len,
                             const std::string& logical_name,
                             WavSoundData& out_wav,
                             std::string* out_error) {
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    sa.lpSecurityDescriptor = nullptr;

    HANDLE stdin_read = nullptr, stdin_write = nullptr;
    HANDLE stdout_read = nullptr, stdout_write = nullptr;
    if (!CreatePipe(&stdin_read, &stdin_write, &sa, 0)) {
        if (out_error) *out_error = "CreatePipe(stdin) failed";
        return false;
    }
    if (!CreatePipe(&stdout_read, &stdout_write, &sa, 0)) {
        CloseHandle(stdin_read);
        CloseHandle(stdin_write);
        if (out_error) *out_error = "CreatePipe(stdout) failed";
        return false;
    }

    // Parent ends must NOT be inherited by child process
    SetHandleInformation(stdin_write, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(stdout_read, HANDLE_FLAG_INHERIT, 0);

    // Route stderr to NUL so ffmpeg never blocks on stderr pipe or prints noise
    HANDLE nul_err = CreateFileA("NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                 &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);

    STARTUPINFOA si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdInput = stdin_read;
    si.hStdOutput = stdout_write;
    si.hStdError = (nul_err != INVALID_HANDLE_VALUE) ? nul_err : stdout_write;

    PROCESS_INFORMATION pi{};
    char cmdline[] = "ffmpeg.exe -v error -nostdin -f ogg -i pipe:0 -f wav -acodec pcm_s16le -ac 2 -ar 44100 pipe:1";
    // Note: -nostdin disables interactive key handling, NOT -i pipe:0.
    // Wait: in some ffmpeg builds -nostdin interferes with stdin; omit -nostdin and use -loglevel error!
    char cmdline_safe[] = "ffmpeg.exe -loglevel error -f ogg -i pipe:0 -f wav -acodec pcm_s16le -ac 2 -ar 44100 pipe:1";
    (void)cmdline;

    BOOL ok = CreateProcessA(
        nullptr,
        cmdline_safe,
        nullptr,
        nullptr,
        TRUE,
        CREATE_NO_WINDOW,
        nullptr,
        nullptr,
        &si,
        &pi);

    // Close child-side ends immediately in parent
    CloseHandle(stdin_read);
    CloseHandle(stdout_write);
    if (nul_err != INVALID_HANDLE_VALUE) CloseHandle(nul_err);

    if (!ok) {
        CloseHandle(stdin_write);
        CloseHandle(stdout_read);
        if (out_error) *out_error = "CreateProcess(ffmpeg.exe) failed";
        return false;
    }

    // Feed Ogg bytes on a writer thread while draining WAV stdout on this thread (zero deadlock!)
    std::thread writer([&]() {
        size_t offset = 0;
        while (offset < ogg_len) {
            const DWORD chunk = static_cast<DWORD>(std::min<size_t>(65536u, ogg_len - offset));
            DWORD written = 0;
            if (!WriteFile(stdin_write, ogg_bytes + offset, chunk, &written, nullptr) || written == 0) {
                break;
            }
            offset += written;
        }
        CloseHandle(stdin_write);
    });

    std::vector<uint8_t> wav_bytes;
    wav_bytes.reserve(std::min<size_t>(ogg_len * 12u, 64u * 1024u * 1024u));
    uint8_t chunk_buf[65536];
    for (;;) {
        DWORD got = 0;
        BOOL rd_ok = ReadFile(stdout_read, chunk_buf, sizeof(chunk_buf), &got, nullptr);
        if (!rd_ok || got == 0) break;
        const size_t old_sz = wav_bytes.size();
        wav_bytes.resize(old_sz + got);
        std::memcpy(wav_bytes.data() + old_sz, chunk_buf, got);
    }
    CloseHandle(stdout_read);

    if (writer.joinable()) writer.join();

    WaitForSingleObject(pi.hProcess, 15000);
    DWORD exit_code = 1;
    GetExitCodeProcess(pi.hProcess, &exit_code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    if (wav_bytes.size() < 44u) {
        if (out_error) {
            *out_error = "ffmpeg pipe produced empty WAV output (exit_code=" + std::to_string(exit_code) + ")";
        }
        return false;
    }

    if (!ParsePcmWavBuffer(wav_bytes.data(), wav_bytes.size(), logical_name, out_wav)) {
        if (out_error) *out_error = "Failed to parse WAV output from ffmpeg pipe";
        return false;
    }
    return true;
}

} // namespace

const char* OggDecodeBackendName(OggDecodeBackend b) {
    switch (b) {
        case OggDecodeBackend::DiskCache:       return "DiskCache";
        case OggDecodeBackend::MediaFoundation: return "MediaFoundation";
        case OggDecodeBackend::FfmpegPipe:      return "FFmpegPipe";
        default:                                return "None";
    }
}

bool ParsePcmWavBuffer(const uint8_t* bytes,
                       size_t byte_len,
                       const std::string& logical_name,
                       WavSoundData& out_wav) {
    out_wav = WavSoundData{};
    if (!bytes || byte_len < 44u) return false;
    if (std::memcmp(bytes, "RIFF", 4) != 0 || std::memcmp(bytes + 8, "WAVE", 4) != 0) {
        return false;
    }

    bool have_fmt = false;
    bool have_data = false;
    uint16_t format_tag = 0;
    uint16_t channels = 0;
    uint32_t sample_rate = 0;
    uint16_t bits_per_sample = 0;
    const uint8_t* pcm_ptr = nullptr;
    size_t pcm_len = 0;

    size_t pos = 12u;
    while (pos + 8u <= byte_len) {
        const uint8_t* id = bytes + pos;
        const uint32_t chunk_sz = rd_u32(bytes + pos + 4u);
        pos += 8u;

        const size_t avail = byte_len - pos;
        const bool streaming_sz = (chunk_sz == 0xFFFFFFFFu || static_cast<size_t>(chunk_sz) > avail);
        const size_t effective_sz = streaming_sz ? avail : static_cast<size_t>(chunk_sz);

        if (std::memcmp(id, "fmt ", 4) == 0 && effective_sz >= 16u) {
            format_tag = rd_u16(bytes + pos + 0u);
            channels = rd_u16(bytes + pos + 2u);
            sample_rate = rd_u32(bytes + pos + 4u);
            bits_per_sample = rd_u16(bytes + pos + 14u);
            // Handle WAVE_FORMAT_EXTENSIBLE (0xFFFE) carrying PCM subformat
            if (format_tag == 0xFFFEu && effective_sz >= 40u) {
                const uint16_t sub_tag = rd_u16(bytes + pos + 24u);
                format_tag = sub_tag;
            }
            have_fmt = true;
        } else if (std::memcmp(id, "data", 4) == 0) {
            pcm_ptr = bytes + pos;
            pcm_len = effective_sz;
            have_data = true;
            if (streaming_sz) break; // data runs to EOF in streaming WAV
        }

        if (streaming_sz) break;
        pos += effective_sz + (effective_sz & 1u);
    }

    if (!have_fmt || !have_data || !pcm_ptr || pcm_len == 0u) return false;
    if ((format_tag != 1u && format_tag != 3u) || channels == 0u || sample_rate == 0u || bits_per_sample == 0u) {
        return false;
    }

    const size_t block_align = std::max<size_t>(1u, (static_cast<size_t>(channels) * bits_per_sample) / 8u);
    pcm_len = (pcm_len / block_align) * block_align;
    if (pcm_len == 0u) return false;

    out_wav.name = logical_name;
    out_wav.format_tag = format_tag;
    out_wav.channels = channels;
    out_wav.sample_rate = sample_rate;
    out_wav.bits_per_sample = bits_per_sample;
    out_wav.pcm_data.assign(pcm_ptr, pcm_ptr + pcm_len);
    return out_wav.valid();
}

bool DecodeOggToWav(const uint8_t* ogg_bytes,
                    size_t ogg_len,
                    const std::string& logical_name,
                    WavSoundData& out_wav,
                    const OggDecodeOptions& opts,
                    OggDecodeInfo* out_info,
                    std::string* out_error) {
    const auto t0 = std::chrono::steady_clock::now();
    if (out_info) {
        *out_info = OggDecodeInfo{};
    }

    if (!ogg_bytes || ogg_len < 32u) {
        if (out_error) *out_error = "Empty or truncated Ogg buffer";
        return false;
    }

    std::string cache_path;
    if (opts.enable_disk_cache) {
        const std::string cache_dir = opts.cache_dir.empty() ? UserCacheDir("audio") : opts.cache_dir;
        cache_path = build_cache_file_path(cache_dir, logical_name, ogg_bytes, ogg_len);
        if (read_wav_cache_file(cache_path, logical_name, out_wav)) {
            if (out_info) {
                out_info->backend = OggDecodeBackend::DiskCache;
                out_info->elapsed_ms = std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - t0).count();
                out_info->cache_path = cache_path;
            }
            return true;
        }
    }

    std::string mf_err;
    if (opts.try_media_foundation) {
        if (decode_with_media_foundation(ogg_bytes, ogg_len, logical_name, out_wav, &mf_err)) {
            if (!cache_path.empty()) {
                write_wav_cache_file(cache_path, out_wav);
            }
            if (out_info) {
                out_info->backend = OggDecodeBackend::MediaFoundation;
                out_info->elapsed_ms = std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - t0).count();
                out_info->cache_path = cache_path;
            }
            return true;
        }
    }

    std::string ff_err;
    if (opts.allow_ffmpeg_fallback) {
        if (decode_with_ffmpeg_pipe(ogg_bytes, ogg_len, logical_name, out_wav, &ff_err)) {
            if (!cache_path.empty()) {
                write_wav_cache_file(cache_path, out_wav);
            }
            if (out_info) {
                out_info->backend = OggDecodeBackend::FfmpegPipe;
                out_info->elapsed_ms = std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - t0).count();
                out_info->cache_path = cache_path;
            }
            return true;
        }
    }

    if (out_error) {
        *out_error = "Ogg decode failed (MF: " + mf_err + "; FFmpeg: " + ff_err + ")";
    }
    return false;
}

bool DecodeOggFileToWav(const std::string& file_path,
                        const std::string& logical_name,
                        WavSoundData& out_wav,
                        const OggDecodeOptions& opts,
                        OggDecodeInfo* out_info,
                        std::string* out_error) {
    std::vector<uint8_t> ogg;
    if (!read_file_bytes(file_path, ogg)) {
        if (out_error) *out_error = "Failed to read Ogg file: " + file_path;
        return false;
    }
    return DecodeOggToWav(ogg.data(), ogg.size(), logical_name, out_wav, opts, out_info, out_error);
}

} // namespace turncoat::audio

#include "vfs.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>

namespace fs = std::filesystem;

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

inline std::string to_lower_ascii(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

// ============================================================================
// RFC 1951 Raw DEFLATE Decompressor (with fast 9-bit lookup table acceleration)
// ============================================================================

struct BitReader {
    const uint8_t* data;
    size_t size;
    size_t byte_pos = 0;
    uint32_t bit_buf = 0;
    int bit_cnt = 0;

    inline void fill(int need) {
        while (bit_cnt < need && byte_pos < size) {
            bit_buf |= static_cast<uint32_t>(data[byte_pos++]) << bit_cnt;
            bit_cnt += 8;
        }
    }

    inline uint32_t read_bits(int n) {
        if (n == 0) return 0;
        fill(n);
        uint32_t val = bit_buf & ((1u << n) - 1u);
        bit_buf >>= n;
        bit_cnt -= n;
        return val;
    }

    inline void align_byte() {
        int drop = bit_cnt & 7;
        bit_buf >>= drop;
        bit_cnt -= drop;
        while (bit_cnt >= 8) {
            bit_cnt -= 8;
            if (byte_pos > 0) --byte_pos;
        }
        bit_buf = 0;
        bit_cnt = 0;
    }
};

struct HuffTable {
    static constexpr int MAX_BITS = 15;
    static constexpr int MAX_SYMS = 288;
    static constexpr int FAST_BITS = 9;
    static constexpr int FAST_SIZE = 1 << FAST_BITS;

    std::array<uint16_t, MAX_BITS + 1> count{};
    std::array<uint16_t, MAX_SYMS> symbol{};
    // Fast LUT: low 12 bits = symbol, high 4 bits = code length (0 = slow path)
    std::array<uint16_t, FAST_SIZE> fast_lut{};

    static inline uint32_t bit_reverse(uint32_t code, int bits) {
        uint32_t rev = 0;
        for (int i = 0; i < bits; ++i) {
            rev = (rev << 1) | (code & 1u);
            code >>= 1;
        }
        return rev;
    }

    bool build(const uint8_t* lengths, int num_syms) {
        count.fill(0);
        fast_lut.fill(0);
        for (int i = 0; i < num_syms; ++i) {
            if (lengths[i] > MAX_BITS) return false;
            count[lengths[i]]++;
        }
        if (count[0] == num_syms) return true;

        int left = 1;
        for (int len = 1; len <= MAX_BITS; ++len) {
            left <<= 1;
            left -= count[len];
            if (left < 0) return false;
        }

        std::array<uint16_t, MAX_BITS + 1> offs{};
        std::array<uint32_t, MAX_BITS + 1> next_code{};
        offs[1] = 0;
        uint32_t code = 0;
        for (int len = 1; len <= MAX_BITS; ++len) {
            if (len < MAX_BITS) {
                offs[len + 1] = static_cast<uint16_t>(offs[len] + count[len]);
            }
            code = (code + count[len - 1]) << 1;
            next_code[len] = code;
        }
        next_code[0] = 0;

        for (int sym = 0; sym < num_syms; ++sym) {
            int len = lengths[sym];
            if (len != 0) {
                symbol[offs[len]++] = static_cast<uint16_t>(sym);
                uint32_t c = next_code[len]++;
                if (len <= FAST_BITS) {
                    uint32_t rev = bit_reverse(c, len);
                    uint16_t entry = static_cast<uint16_t>((len << 12) | (sym & 0x0FFF));
                    uint32_t step = 1u << len;
                    for (uint32_t idx = rev; idx < FAST_SIZE; idx += step) {
                        fast_lut[idx] = entry;
                    }
                }
            }
        }
        return true;
    }

    inline int decode(BitReader& br) const {
        br.fill(FAST_BITS);
        if (br.bit_cnt > 0) {
            uint16_t entry = fast_lut[br.bit_buf & (FAST_SIZE - 1)];
            int len = entry >> 12;
            if (len > 0 && len <= br.bit_cnt) {
                br.bit_buf >>= len;
                br.bit_cnt -= len;
                return static_cast<int>(entry & 0x0FFF);
            }
        }
        int code = 0;
        int first = 0;
        int index = 0;
        for (int len = 1; len <= MAX_BITS; ++len) {
            br.fill(1);
            if (br.bit_cnt < 1) return -1;
            code |= static_cast<int>(br.bit_buf & 1u);
            br.bit_buf >>= 1;
            br.bit_cnt -= 1;

            int cnt = count[len];
            if (code - cnt < first) {
                return symbol[index + (code - first)];
            }
            index += cnt;
            first += cnt;
            first <<= 1;
            code <<= 1;
        }
        return -1;
    }
};

bool decode_huffman_block(BitReader& br, const HuffTable& litlen,
                          const HuffTable& dist, std::vector<uint8_t>& out) {
    static constexpr uint16_t kLenBase[29] = {
        3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
        35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258
    };
    static constexpr uint8_t kLenExtra[29] = {
        0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
        3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0
    };
    static constexpr uint16_t kDistBase[30] = {
        1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
        257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577
    };
    static constexpr uint8_t kDistExtra[30] = {
        0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
        7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13
    };

    for (;;) {
        int sym = litlen.decode(br);
        if (sym < 0) return false;
        if (sym < 256) {
            out.push_back(static_cast<uint8_t>(sym));
        } else if (sym == 256) {
            return true;
        } else {
            int lidx = sym - 257;
            if (lidx < 0 || lidx >= 29) return false;
            uint32_t length = kLenBase[lidx] + br.read_bits(kLenExtra[lidx]);

            int dsym = dist.decode(br);
            if (dsym < 0 || dsym >= 30) return false;
            uint32_t distance = kDistBase[dsym] + br.read_bits(kDistExtra[dsym]);
            if (distance == 0 || distance > out.size()) return false;

            size_t start = out.size() - distance;
            size_t old_size = out.size();
            out.resize(old_size + length);
            uint8_t* dst_ptr = out.data() + old_size;
            const uint8_t* src_ptr = out.data() + start;
            if (distance >= length) {
                std::memcpy(dst_ptr, src_ptr, length);
            } else {
                for (uint32_t i = 0; i < length; ++i) {
                    dst_ptr[i] = src_ptr[i];
                }
            }
        }
    }
}

bool read_file_slice(FILE* fp, uint64_t offset, void* dst, size_t len) {
    if (!fp) return false;
    if (_fseeki64(fp, static_cast<__int64>(offset), SEEK_SET) != 0) return false;
    return std::fread(dst, 1, len, fp) == len;
}

} // namespace

bool InflateRaw(const uint8_t* src, size_t src_len,
                std::vector<uint8_t>& dst, size_t expected_size) {
    dst.clear();
    if (expected_size > 0) dst.reserve(expected_size);

    BitReader br{src, src_len};

    static const HuffTable kFixedLitLen = []() {
        HuffTable t;
        uint8_t lengths[288];
        for (int i = 0; i <= 143; ++i) lengths[i] = 8;
        for (int i = 144; i <= 255; ++i) lengths[i] = 9;
        for (int i = 256; i <= 279; ++i) lengths[i] = 7;
        for (int i = 280; i <= 287; ++i) lengths[i] = 8;
        t.build(lengths, 288);
        return t;
    }();

    static const HuffTable kFixedDist = []() {
        HuffTable t;
        uint8_t dlengths[32];
        for (int i = 0; i < 32; ++i) dlengths[i] = 5;
        t.build(dlengths, 32);
        return t;
    }();

    static constexpr uint8_t kCodeLenOrder[19] = {
        16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15
    };

    uint32_t bfinal = 0;
    do {
        bfinal = br.read_bits(1);
        uint32_t btype = br.read_bits(2);

        if (btype == 0) {
            br.align_byte();
            if (br.byte_pos + 4 > br.size) return false;
            uint16_t len = rd16(br.data + br.byte_pos);
            uint16_t nlen = rd16(br.data + br.byte_pos + 2);
            br.byte_pos += 4;
            if ((len ^ 0xFFFFu) != nlen) return false;
            if (br.byte_pos + len > br.size) return false;
            dst.insert(dst.end(), br.data + br.byte_pos, br.data + br.byte_pos + len);
            br.byte_pos += len;
        } else if (btype == 1) {
            if (!decode_huffman_block(br, kFixedLitLen, kFixedDist, dst)) return false;
        } else if (btype == 2) {
            uint32_t hlit = br.read_bits(5) + 257u;
            uint32_t hdist = br.read_bits(5) + 1u;
            uint32_t hclen = br.read_bits(4) + 4u;
            if (hlit > 286u || hdist > 30u || hclen > 19u) return false;

            uint8_t clen[19]{};
            for (uint32_t i = 0; i < hclen; ++i) {
                clen[kCodeLenOrder[i]] = static_cast<uint8_t>(br.read_bits(3));
            }
            HuffTable code_tbl;
            if (!code_tbl.build(clen, 19)) return false;

            uint8_t all_lens[286 + 32]{};
            uint32_t total = hlit + hdist;
            uint32_t idx = 0;
            while (idx < total) {
                int sym = code_tbl.decode(br);
                if (sym < 0) return false;
                if (sym < 16) {
                    all_lens[idx++] = static_cast<uint8_t>(sym);
                } else {
                    uint8_t rep_val = 0;
                    uint32_t rep_cnt = 0;
                    if (sym == 16) {
                        if (idx == 0) return false;
                        rep_val = all_lens[idx - 1];
                        rep_cnt = 3u + br.read_bits(2);
                    } else if (sym == 17) {
                        rep_cnt = 3u + br.read_bits(3);
                    } else if (sym == 18) {
                        rep_cnt = 11u + br.read_bits(7);
                    } else {
                        return false;
                    }
                    if (idx + rep_cnt > total) return false;
                    for (uint32_t r = 0; r < rep_cnt; ++r) {
                        all_lens[idx++] = rep_val;
                    }
                }
            }

            HuffTable litlen_tbl, dist_tbl;
            if (!litlen_tbl.build(all_lens, static_cast<int>(hlit))) return false;
            if (!dist_tbl.build(all_lens + hlit, static_cast<int>(hdist))) return false;
            if (!decode_huffman_block(br, litlen_tbl, dist_tbl, dst)) return false;
        } else {
            return false;
        }
    } while (!bfinal);

    return true;
}

// ============================================================================
// ZipArchive (Streaming EOCD + Central Directory)
// ============================================================================

struct ZipArchive::FileHandle {
    FILE* fp = nullptr;
    std::mutex mtx;

    ~FileHandle() {
        if (fp) {
            std::fclose(fp);
            fp = nullptr;
        }
    }
};

ZipArchive::ZipArchive() = default;
ZipArchive::~ZipArchive() = default;
ZipArchive::ZipArchive(ZipArchive&&) noexcept = default;
ZipArchive& ZipArchive::operator=(ZipArchive&&) noexcept = default;

bool ZipArchive::IsOpen() const {
    return handle_ && handle_->fp != nullptr && !entries_.empty();
}

void ZipArchive::Close() {
    entries_.clear();
    handle_.reset();
    zip_path_.clear();
    file_size_ = 0;
}

bool ZipArchive::Open(const std::string& zip_path) {
    Close();

    FILE* fp = nullptr;
    if (fopen_s(&fp, zip_path.c_str(), "rb") != 0 || !fp) {
        return false;
    }

    if (_fseeki64(fp, 0, SEEK_END) != 0) {
        std::fclose(fp);
        return false;
    }
    __int64 sz64 = _ftelli64(fp);
    if (sz64 < 22) {
        std::fclose(fp);
        return false;
    }
    const uint64_t fsize = static_cast<uint64_t>(sz64);

    // Read tail window (up to 65557 bytes) to locate EOCD (0x06054b50)
    const size_t tail_len = static_cast<size_t>(std::min<uint64_t>(fsize, 65557u));
    const uint64_t tail_off = fsize - tail_len;
    std::vector<uint8_t> tail(tail_len);
    if (!read_file_slice(fp, tail_off, tail.data(), tail_len)) {
        std::fclose(fp);
        return false;
    }

    size_t eocd_rel = std::string::npos;
    for (size_t p = tail_len - 22; ; --p) {
        if (rd32(tail.data() + p) == 0x06054b50u) {
            eocd_rel = p;
            break;
        }
        if (p == 0) break;
    }
    if (eocd_rel == std::string::npos) {
        std::fclose(fp);
        return false;
    }

    const uint16_t num_entries = rd16(tail.data() + eocd_rel + 10);
    const uint32_t cd_size = rd32(tail.data() + eocd_rel + 12);
    const uint32_t cd_offset = rd32(tail.data() + eocd_rel + 16);
    if (static_cast<uint64_t>(cd_offset) + cd_size > fsize) {
        std::fclose(fp);
        return false;
    }

    // Read ONLY the Central Directory bytes
    std::vector<uint8_t> cd(cd_size);
    if (!read_file_slice(fp, cd_offset, cd.data(), cd_size)) {
        std::fclose(fp);
        return false;
    }

    entries_.reserve(num_entries);
    size_t pos = 0;
    while (pos + 46 <= cd.size()) {
        const uint8_t* h = cd.data() + pos;
        if (rd32(h) != 0x02014b50u) break;

        ZipEntryInfo info;
        info.method = rd16(h + 10);
        info.compressed_size = rd32(h + 20);
        info.uncompressed_size = rd32(h + 24);
        const uint16_t name_len = rd16(h + 28);
        const uint16_t extra_len = rd16(h + 30);
        const uint16_t comm_len = rd16(h + 32);
        info.local_header_offset = rd32(h + 42);

        if (pos + 46 + name_len > cd.size()) break;
        info.raw_name.assign(reinterpret_cast<const char*>(h + 46), name_len);
        entries_.push_back(std::move(info));

        pos += 46 + name_len + extra_len + comm_len;
    }

    if (entries_.empty()) {
        std::fclose(fp);
        return false;
    }

    handle_ = std::make_unique<FileHandle>();
    handle_->fp = fp;
    zip_path_ = zip_path;
    file_size_ = fsize;
    return true;
}

bool ZipArchive::ReadEntry(const ZipEntryInfo& entry, std::vector<uint8_t>& out_data) const {
    if (!handle_ || !handle_->fp) return false;
    const uint64_t lh = entry.local_header_offset;
    if (lh + 30 > file_size_) return false;

    uint8_t lhdr[30]{};
    std::vector<uint8_t> comp_buf;
    {
        std::lock_guard<std::mutex> lock(handle_->mtx);
        if (!read_file_slice(handle_->fp, lh, lhdr, 30)) return false;
        if (rd32(lhdr) != 0x04034b50u) return false;

        const uint16_t name_len = rd16(lhdr + 26);
        const uint16_t extra_len = rd16(lhdr + 28);
        const uint64_t data_off = lh + 30 + name_len + extra_len;
        if (data_off + entry.compressed_size > file_size_) return false;

        if (entry.method == 0) {
            out_data.resize(entry.compressed_size);
            if (entry.compressed_size == 0) return true;
            return read_file_slice(handle_->fp, data_off, out_data.data(), entry.compressed_size);
        }
        if (entry.method == 8) {
            comp_buf.resize(entry.compressed_size);
            if (!read_file_slice(handle_->fp, data_off, comp_buf.data(), entry.compressed_size)) {
                return false;
            }
        } else {
            return false;
        }
    }

    return InflateRaw(comp_buf.data(), comp_buf.size(), out_data, entry.uncompressed_size);
}

// ============================================================================
// VirtualFileSystem
// ============================================================================

std::string VirtualFileSystem::NormalizePath(const std::string& path) {
    std::string out;
    out.reserve(path.size());
    bool prev_slash = false;
    for (char c : path) {
        if (c == '\\') c = '/';
        if (c == '/') {
            if (out.empty() || prev_slash) continue;
            prev_slash = true;
            out.push_back('/');
        } else {
            prev_slash = false;
            out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        }
    }
    while (!out.empty() && out.back() == '/') {
        out.pop_back();
    }
    return out;
}

void VirtualFileSystem::Clear() {
    archives_.clear();
    index_.clear();
    staticmesh_by_base_.clear();
    bundledmesh_by_base_.clear();
    skinnedmesh_by_base_.clear();
    by_filename_.clear();
}

void VirtualFileSystem::RegisterIndexEntry(const std::string& norm_path, const Location& loc) {
    if (norm_path.empty()) return;
    // Earlier mounted archive wins!
    if (index_.find(norm_path) != index_.end()) return;
    index_.emplace(norm_path, loc);

    size_t slash = norm_path.rfind('/');
    std::string fname = (slash == std::string::npos) ? norm_path : norm_path.substr(slash + 1);
    if (!fname.empty() && by_filename_.find(fname) == by_filename_.end()) {
        by_filename_.emplace(fname, norm_path);
    }

    size_t dot = fname.rfind('.');
    if (dot != std::string::npos) {
        std::string base = fname.substr(0, dot);
        std::string ext = fname.substr(dot);
        if (ext == ".staticmesh") {
            staticmesh_by_base_.try_emplace(base, norm_path);
        } else if (ext == ".bundledmesh") {
            bundledmesh_by_base_.try_emplace(base, norm_path);
        } else if (ext == ".skinnedmesh") {
            skinnedmesh_by_base_.try_emplace(base, norm_path);
        }
    }
}

bool VirtualFileSystem::MountZip(const std::string& zip_path, const std::string& mount_prefix) {
    std::error_code ec;
    if (!fs::exists(zip_path, ec) || !fs::is_regular_file(zip_path, ec)) {
        return false;
    }

    auto arc = std::make_unique<ZipArchive>();
    if (!arc->Open(zip_path)) {
        return false;
    }

    const int32_t arc_idx = static_cast<int32_t>(archives_.size());
    std::string norm_pfx = NormalizePath(mount_prefix);
    if (!norm_pfx.empty()) norm_pfx.push_back('/');

    const auto& entries = arc->Entries();
    for (uint32_t i = 0; i < static_cast<uint32_t>(entries.size()); ++i) {
        const auto& e = entries[i];
        if (!e.raw_name.empty() && (e.raw_name.back() == '/' || e.raw_name.back() == '\\')) {
            continue; // directory entry
        }
        std::string norm = NormalizePath(norm_pfx + e.raw_name);
        Location loc;
        loc.archive_idx = arc_idx;
        loc.entry_idx = i;
        RegisterIndexEntry(norm, loc);
    }

    archives_.push_back(std::move(arc));
    return true;
}

void VirtualFileSystem::MountDirectory(const std::string& dir_path, const std::string& mount_prefix) {
    std::error_code ec;
    if (!fs::exists(dir_path, ec) || !fs::is_directory(dir_path, ec)) return;

    std::string norm_pfx = NormalizePath(mount_prefix);
    if (!norm_pfx.empty()) norm_pfx.push_back('/');

    fs::path root(dir_path);
    for (auto it = fs::recursive_directory_iterator(root, ec); !ec && it != fs::recursive_directory_iterator(); ++it) {
        if (!it->is_regular_file(ec)) continue;
        std::string rel = fs::relative(it->path(), root, ec).generic_string();
        if (ec) continue;
        std::string norm = NormalizePath(norm_pfx + rel);
        Location loc;
        loc.archive_idx = -1;
        loc.disk_path = it->path().string();
        RegisterIndexEntry(norm, loc);
    }
}

bool VirtualFileSystem::Exists(const std::string& virtual_path) const {
    return index_.find(NormalizePath(virtual_path)) != index_.end();
}

bool VirtualFileSystem::ReadBytes(const std::string& virtual_path, std::vector<uint8_t>& out_data) const {
    auto it = index_.find(NormalizePath(virtual_path));
    if (it == index_.end()) return false;
    const Location& loc = it->second;
    if (loc.archive_idx >= 0) {
        const auto& arc = archives_[static_cast<size_t>(loc.archive_idx)];
        return arc->ReadEntry(arc->Entries()[loc.entry_idx], out_data);
    }
    std::ifstream f(loc.disk_path, std::ios::binary | std::ios::ate);
    if (!f) return false;
    auto sz = f.tellg();
    if (sz < 0) return false;
    f.seekg(0, std::ios::beg);
    out_data.resize(static_cast<size_t>(sz));
    return sz == 0 || static_cast<bool>(f.read(reinterpret_cast<char*>(out_data.data()), sz));
}

bool VirtualFileSystem::ReadText(const std::string& virtual_path, std::string& out_text) const {
    std::vector<uint8_t> bytes;
    if (!ReadBytes(virtual_path, bytes)) return false;
    out_text.assign(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    return true;
}

std::vector<std::string> VirtualFileSystem::FindByPrefix(const std::string& prefix) const {
    std::string pfx = NormalizePath(prefix);
    std::vector<std::string> results;
    for (const auto& kv : index_) {
        if (kv.first.rfind(pfx, 0) == 0) {
            results.push_back(kv.first);
        }
    }
    std::sort(results.begin(), results.end());
    return results;
}

std::string VirtualFileSystem::FindMeshByBaseName(const std::string& base_name, const std::string& preferred_ext) const {
    std::string key = to_lower_ascii(base_name);
    std::string pref = to_lower_ascii(preferred_ext);

    auto try_map = [&](const std::unordered_map<std::string, std::string>& m) -> std::string {
        auto it = m.find(key);
        return (it != m.end()) ? it->second : std::string{};
    };

    if (pref == ".bundledmesh") {
        if (auto r = try_map(bundledmesh_by_base_); !r.empty()) return r;
        if (auto r = try_map(staticmesh_by_base_); !r.empty()) return r;
        return try_map(skinnedmesh_by_base_);
    }
    if (pref == ".skinnedmesh") {
        if (auto r = try_map(skinnedmesh_by_base_); !r.empty()) return r;
        if (auto r = try_map(bundledmesh_by_base_); !r.empty()) return r;
        return try_map(staticmesh_by_base_);
    }
    // Default: prefer .staticmesh
    if (auto r = try_map(staticmesh_by_base_); !r.empty()) return r;
    if (auto r = try_map(bundledmesh_by_base_); !r.empty()) return r;
    return try_map(skinnedmesh_by_base_);
}

std::string VirtualFileSystem::FindByFileName(const std::string& file_name) const {
    auto it = by_filename_.find(to_lower_ascii(file_name));
    return (it != by_filename_.end()) ? it->second : std::string{};
}

} // namespace turncoat::assets

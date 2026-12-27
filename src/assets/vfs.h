#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace turncoat::assets {

struct ZipEntryInfo {
    std::string raw_name;
    uint16_t method = 0;
    uint32_t compressed_size = 0;
    uint32_t uncompressed_size = 0;
    uint32_t local_header_offset = 0;
};

// Pure RFC 1951 raw DEFLATE decompressor.
bool InflateRaw(const uint8_t* src, size_t src_len,
                std::vector<uint8_t>& dst, size_t expected_size = 0);

// Fast, zero-dependency streaming ZIP archive reader (Store + Deflate).
// Only reads the Central Directory into memory on open (~1-2 MB even for 1 GB TC2 zips),
// and seeks directly to requested entries on demand so mounting takes milliseconds.
class ZipArchive {
public:
    ZipArchive();
    ~ZipArchive();
    ZipArchive(const ZipArchive&) = delete;
    ZipArchive& operator=(const ZipArchive&) = delete;
    ZipArchive(ZipArchive&&) noexcept;
    ZipArchive& operator=(ZipArchive&&) noexcept;

    bool Open(const std::string& zip_path);
    void Close();

    bool IsOpen() const;
    const std::string& Path() const { return zip_path_; }
    const std::vector<ZipEntryInfo>& Entries() const { return entries_; }

    bool ReadEntry(const ZipEntryInfo& entry, std::vector<uint8_t>& out_data) const;

private:
    struct FileHandle;
    std::string zip_path_;
    uint64_t file_size_ = 0;
    std::vector<ZipEntryInfo> entries_;
    std::unique_ptr<FileHandle> handle_;
};

// TC2/AIX2 priority-layered Virtual Filesystem with O(1) case-insensitive lookup.
class VirtualFileSystem {
public:
    VirtualFileSystem() = default;
    ~VirtualFileSystem() = default;

    void Clear();

    // Mounts a ZIP archive at a virtual prefix (e.g. "", "objects/", "common/").
    // Earlier MountZip calls have HIGHER priority (first mounted wins, matching TC2 ClientArchives.con).
    bool MountZip(const std::string& zip_path, const std::string& mount_prefix = "");

    // Mounts a loose directory on disk (optional fallback). Earlier mounts still win.
    void MountDirectory(const std::string& dir_path, const std::string& mount_prefix = "");

    // Case-insensitive normalized existence check and read.
    bool Exists(const std::string& virtual_path) const;
    bool ReadBytes(const std::string& virtual_path, std::vector<uint8_t>& out_data) const;
    bool ReadText(const std::string& virtual_path, std::string& out_text) const;

    // Enumerate all virtual paths starting with a prefix (case-insensitive, normalized).
    std::vector<std::string> FindByPrefix(const std::string& prefix) const;

    // Fast lookup of a mesh file by template basename (e.g. "ch_house_05_v3" -> ".../ch_house_05_v3.staticmesh").
    // Prefers .staticmesh for static objects, or .bundledmesh / .skinnedmesh when requested.
    std::string FindMeshByBaseName(const std::string& base_name, const std::string& preferred_ext = ".staticmesh") const;

    // Fast lookup of any file by basename + extension (case-insensitive).
    std::string FindByFileName(const std::string& file_name) const;

    size_t MountedArchiveCount() const { return archives_.size(); }
    size_t IndexedFileCount() const { return index_.size(); }

    static std::string NormalizePath(const std::string& path);

private:
    struct Location {
        int32_t archive_idx = -1; // >= 0: ZipArchive, -1: disk file
        uint32_t entry_idx = 0;
        std::string disk_path;
    };

    std::vector<std::unique_ptr<ZipArchive>> archives_;
    std::unordered_map<std::string, Location> index_;
    // Basename (without ext) -> virtual path for fast template->mesh resolution
    std::unordered_map<std::string, std::string> staticmesh_by_base_;
    std::unordered_map<std::string, std::string> bundledmesh_by_base_;
    std::unordered_map<std::string, std::string> skinnedmesh_by_base_;
    // Filename (with ext, lower) -> virtual path
    std::unordered_map<std::string, std::string> by_filename_;

    void RegisterIndexEntry(const std::string& norm_path, const Location& loc);
};

} // namespace turncoat::assets

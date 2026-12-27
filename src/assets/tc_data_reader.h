#pragma once

#include "tc_turncoat_loader.h"

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace turncoat::assets {

using TcGuid = std::array<uint8_t, 16>;

// Where a data chunk lies inside the player's TC install. With this a chunk can be read again
// without loading the archive index first.
struct TcChunkPlace {
    uint64_t offset = 0;
    uint32_t size = 0;      // 0 = not installed (other languages, expansions)
    uint16_t file = 0;      // index into TcDataReader::Files()
    uint16_t packed = 0;    // 1 = stored in the archives' block compression
};

// Reads documents of one level's superbundle (and the global ones) and finds their chunks.
// One reader per thread.
class TcDataReader {
public:
    TcDataReader();
    ~TcDataReader();
    TcDataReader(const TcDataReader&) = delete;
    TcDataReader& operator=(const TcDataReader&) = delete;

    // level: folder and file name below Levels, for example "MP_Subway".
    bool Open(const std::string& level, const std::string& explicit_tc_root = "");
    // Then also the documents of another level whose names begin like one of these; false = that level is not installed.
    bool Borrow(const std::string& level, const std::vector<std::string>& wanted);
    const std::string& Root() const;

    const std::vector<std::string>& Names() const;            // lower case, sorted
    bool ReadRaw(const std::string& name, std::vector<uint8_t>& out);
    bool Read(const std::string& name, Fb2EbxDocument& out);
    // Where the copies in the big placement group of a document of this level stand: those with physics are kept in a file of
    // their own, member after member. TC's coordinates, rows = axes and place. False without the file or with another number of copies.
    bool ReadGroupPlaces(const std::string& name, uint32_t count, std::vector<Mat4>& out);

    bool FindChunk(const TcGuid& id, TcChunkPlace& out) const;
    const std::vector<std::string>& Files() const;            // paths below Root()

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// Undoes the block compression of a chunk; data that is not compressed is copied.
bool TcUnpackChunk(const std::vector<uint8_t>& raw, std::vector<uint8_t>& out);

// Position of a point of Operation Metro in game coordinates.
Vec3 TcSubwayToGame(const Vec3& tc);

// Folder of the installed game, empty without one.
std::string TcInstallDir(const std::string& explicit_tc_root = "");

} // namespace turncoat::assets

#pragma once
// What every class of TC wears in every uniform, with the paint of each piece, read from the installed game. The first reading
// takes a few seconds, then it is one small file in the player's cache.

#include "../core/tc_people_paint.h"
#include "../core/types.h"

#include <functional>
#include <map>
#include <string>
#include <vector>

namespace turncoat::assets {

// One material of a piece, as PeoplePaint with the names of its textures
struct TcClothesPaint {
    PeoplePaint::Kind kind = PeoplePaint::None;
    std::array<std::string, PeoplePaint::PictureCount> pictures;
    struct Uniform {
        std::array<float, PeoplePaint::NumberCount> n{};
        std::string pattern, mask;
    };
    std::array<Uniform, kUniformCount> uniforms{};
};

struct TcWardrobe {
    // Materials by "us 0 characters/.../us_upperbody04_mesh" (side, TcSoldierClass, mesh), in the order of the mesh
    std::map<std::string, std::vector<TcClothesPaint>> clothes;
    std::map<std::string, TextureData> textures;    // those the caller did not have

    static std::string Key(uint8_t team, uint8_t cls, const std::string& mesh) {
        return std::string(team == 2u ? "ru " : "us ") + static_cast<char>('0' + cls) + ' ' + mesh;
    }
    const std::vector<TcClothesPaint>* Find(uint8_t team, uint8_t cls, const std::string& mesh) const {
        const auto it = clothes.find(Key(team, cls, mesh));
        return it == clothes.end() ? nullptr : &it->second;
    }
};

// Appends the paints of a piece and returns where they start. texture_id says which number a texture has in the level, and may
// take it away; it answers -1 for one that cannot be used
int32_t AddPeoplePaints(const std::vector<TcClothesPaint>& piece, TcWardrobe& wardrobe,
                        const std::function<int32_t(const std::string&, TextureData&)>& texture_id, std::vector<PeoplePaint>& to);

// have = textures the caller holds already
bool LoadTcWardrobe(TcWardrobe& out, const std::function<bool(const std::string&)>& have, const std::string& cache_dir = "",
                     const std::string& explicit_tc_root = "");

} // namespace turncoat::assets

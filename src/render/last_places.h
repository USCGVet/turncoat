#pragma once

#include <algorithm>
#include <cstdint>
#include <utility>
#include <vector>

#include "../core/number_table.h"
#include "../core/types.h"

namespace turncoat::render {

// Where loose things were in the picture before, by their numbers. Of two with the same number the last one counts.
class LastPlaces {
public:
    void Clear() { before_.Clear(); now_.Clear(); }
    // A picture begins: what was said since the last call is what was before
    void Next() {
        std::swap(before_, now_);
        now_.Clear();
    }
    const Mat4* Before(uint32_t id) const { // null = it was not there
        const uint32_t* at = before_.at.Find(id);
        return at ? &before_.places[*at] : nullptr;
    }
    void Now(uint32_t id, const Mat4& place) {
        const uint32_t mine = static_cast<uint32_t>(now_.places.size()), at = now_.at.Add(id, mine);
        if (at == mine) now_.places.push_back(place);
        else now_.places[at] = place;
    }

private:
    struct Picture {
        NumberTable at;
        std::vector<Mat4> places;
        void Clear() { at.Clear(); places.clear(); }
    };
    Picture before_, now_;
};

// Loose things of the same mesh one behind the other, those of a mesh in the order they come: mesh << 32 | place in `all`
template <class Meshes>
void SortByMesh(const std::vector<MeshInstance>& all, const Meshes& meshes, std::vector<uint64_t>& out) {
    out.clear();
    for (size_t i = 0u; i < all.size(); ++i) {
        const int32_t m = all[i].mesh_id;
        if (m >= 0 && static_cast<size_t>(m) < meshes.size() && meshes[static_cast<size_t>(m)].valid()) out.push_back(static_cast<uint64_t>(m) << 32u | i);
    }
    std::sort(out.begin(), out.end());
}

} // namespace turncoat::render

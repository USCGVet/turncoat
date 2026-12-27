#pragma once

// The Christmas tree of Operation Metro, in the flower box beside the ticket booth of the Ticket Hall. Only a picture: nobody
// is stopped by it, and it goes when its box or the wall behind it is blown up.

#include "../core/types.h"

#include <cstdint>
#include <vector>

namespace turncoat::render {

class HolidayTree {
public:
    void Plant(LoadedLevel& level);       // adds its mesh: before the renderer gets to see the level
    void Show(RenderFrameData& f, uint32_t id) const;

private:
    const LoadedLevel* level_ = nullptr;
    int32_t mesh_ = -1;
    Vec3 foot_{};
    std::vector<uint32_t> holds_;         // what it stands on and leans against, indices of LoadedLevel::static_placements

    bool Stands(const RenderFrameData& f) const;
};

} // namespace turncoat::render

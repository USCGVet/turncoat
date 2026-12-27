#pragma once

#include <compare>
#include <cstdint>

namespace turncoat {

// What exactly is in the hands.
struct HeldItemKey {
    enum class Kind : uint8_t { None = 0, Primary, Sidearm, Gadget, Coat }; // Coat = only the paint of `camo`, for a gun in the hands of others
    Kind kind = Kind::None;
    uint8_t id = 0u;                // PrimaryWeaponId, SidearmId or KitGadgetId (None = hand grenade)
    uint8_t team = 1u;
    uint8_t optic = 0u;
    uint8_t slot2 = 0u;
    uint8_t slot3 = 0u;
    uint8_t launcher = 0u;          // under the barrel: 1 = M320, 2 = M26
    uint8_t camo = 0u;              // which of its patterns a main gun is painted with, 0 = as it left the factory
    auto operator<=>(const HeldItemKey&) const = default;
};

} // namespace turncoat

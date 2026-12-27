#pragma once
// Which crosshair TC shows for what somebody holds. Its document ui/flow/graph/ingame/soldier/uiweapongraphmp names a screen for each
// weapon: CrosshairDefault for everything it does not list.
#include "core/tc_arsenal.h"
#include "core/game_state.h"

namespace turncoat {

enum class TcCrosshair : uint8_t { Arms, Circle, Ladder, Dot, None };

inline TcCrosshair TcCrosshairOf(KitEquipSlot slot, PrimaryWeaponId gun, KitGadgetId gadget) {
    switch (slot) {
    case KitEquipSlot::Primary:
        return gun != PrimaryWeaponId::KitDefault && TcPrimary(gun).cat == TcWeaponCategory::Shotgun ? TcCrosshair::Circle : TcCrosshair::Arms;
    case KitEquipSlot::Sidearm: return TcCrosshair::Arms;
    case KitEquipSlot::Gadget1:
    case KitEquipSlot::Gadget2: break;
    default: return TcCrosshair::Dot; // knife and grenades
    }
    switch (gadget) {
    case KitGadgetId::M320GrenadeLauncher:
    case KitGadgetId::M320Smoke:
    case KitGadgetId::M320Lvg: return TcCrosshair::Ladder;
    case KitGadgetId::M320Buckshot:
    case KitGadgetId::M26Buckshot:
    case KitGadgetId::M26Flechette:
    case KitGadgetId::M26Frag:
    case KitGadgetId::M26Slug: return TcCrosshair::Circle;
    case KitGadgetId::AtLauncher:
    case KitGadgetId::Crossbow:
    case KitGadgetId::CrossbowScoped: return TcCrosshair::Arms;
    case KitGadgetId::AaMissile:
    case KitGadgetId::Javelin: return TcCrosshair::None; // only the frame around what they lock on to
    default: return TcCrosshair::Dot;
    }
}

} // namespace turncoat

#include "key_bindings.h"

#include "../core/types.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <iterator>
#include <windows.h>

namespace turncoat::input {

namespace {

using enum Act;
constexpr KeyGroup kFoot = KeyGroup::Foot, kLand = KeyGroup::Land, kJet = KeyGroup::Jet, kHeli = KeyGroup::Heli,
                   kCommon = KeyGroup::Common, kExtra = KeyGroup::Extra;

#define TC_CONCEPT(name) "ID_M_OPTIONS_CONCEPT" name

// Two rows of a group with the same key are meant that way: [Shift] runs or holds the breath, [C] lowers a helicopter as well
constexpr KeyRow kRows[] = {
    { kFoot, Forward, kOnBoth, true, "forward", TC_CONCEPT("MOVEFB_FOOT"), "WALK FORWARD", { 'W', VK_UP } },
    { kFoot, Back, kOnBoth, true, "back", TC_CONCEPT("MOVEFB_FOOT_NEG"), "WALK BACKWARD", { 'S', VK_DOWN } },
    { kFoot, Left, kOnBoth, true, "left", TC_CONCEPT("MOVELR_FOOT_NEG"), "STRAFE LEFT", { 'A', VK_LEFT } },
    { kFoot, Right, kOnBoth, true, "right", TC_CONCEPT("MOVELR_FOOT"), "STRAFE RIGHT", { 'D', VK_RIGHT } },
    { kFoot, Up, kOnBoth, true, "jump", TC_CONCEPT("JUMP"), "JUMP", { VK_SPACE } },
    { kFoot, Down, kOnBoth, true, "crouch", TC_CONCEPT("CROUCH"), "CROUCH (TOGGLE)", { VK_CONTROL, 'C' } },
    { kFoot, CrouchHold, kOnBoth, true, "crouch_hold", TC_CONCEPT("CROUCHONHOLD"), "CROUCH (HOLD)", {} },
    { kFoot, Prone, kOnBoth, true, "prone", TC_CONCEPT("PRONE"), "PRONE", { 'Z' } },
    { kFoot, Sprint, kOnBoth, true, "sprint", TC_CONCEPT("SPRINT"), "SPRINT (HOLD)", { VK_SHIFT } },
    { kFoot, Breath, kOnBoth, true, "steady_scope", TC_CONCEPT("BREATHCONTROL"), "STEADY SCOPE", { VK_SHIFT } },
    { kFoot, Fire, kOnBoth, true, "fire", TC_CONCEPT("FIRE"), "FIRE", { VK_LBUTTON } },
    { kFoot, Zoom, kOnBoth, true, "zoom", TC_CONCEPT("ZOOM"), "ZOOM", { VK_RBUTTON } },
    { kFoot, Reload, kOnBoth, true, "reload", TC_CONCEPT("RELOAD"), "RELOAD", { 'R' } },
    { kFoot, Mode, kOnBoth, true, "fire_mode", TC_CONCEPT("CYCLEFIREMODE"), "CYCLE FIRE MODE", { 'V', VK_MBUTTON } },
    { kFoot, Melee, kOnBoth, true, "melee", TC_CONCEPT("MELEEATTACK"), "MELEE ATTACK", { 'F', VK_XBUTTON2 } },
    { kFoot, Grenade, kOnBoth, true, "throw_grenade", TC_CONCEPT("THROWGRENADE"), "THROW GRENADE", { 'G', VK_XBUTTON1 } },
    { kFoot, Light, kOnTc, true, "weapon_light", TC_CONCEPT("TOGGLEWEAPONLIGHT"), "TOGGLE WEAPON LIGHT", { 'T' } },
    { kFoot, Interact, kOnBoth, true, "interact", TC_CONCEPT("INTERACT"), "INTERACT", { 'E' } },
    { kFoot, ItemUp, kOnBoth, true, "item_up", TC_CONCEPT("SWITCHINVENTORYITEM"), "SWITCH INVENTORY UP", { kWheelUp } },
    { kFoot, ItemDown, kOnBoth, true, "item_down", TC_CONCEPT("SWITCHINVENTORYITEM_NEG"), "SWITCH INVENTORY DOWN", { kWheelDown } },
    { kFoot, Item1, kOnBoth, true, "item_1", TC_CONCEPT("SELECTINVENTORYITEM1"), "SELECT PRIMARY WEAPON", { '1' } },
    { kFoot, Item2, kOnBoth, true, "item_2", TC_CONCEPT("SELECTINVENTORYITEM2"), "SELECT SECONDARY WEAPON", { '2' } },
    { kFoot, Item3, kOnBoth, true, "item_3", TC_CONCEPT("SELECTINVENTORYITEM4"), "SELECT GADGET 1", { '3' } },
    { kFoot, Item4, kOnBoth, true, "item_4", TC_CONCEPT("SELECTINVENTORYITEM5"), "SELECT GADGET 2", { '4' } },
    { kFoot, Item5, kOnBoth, true, "item_5", TC_CONCEPT("SELECTINVENTORYITEM6"), "SELECT GRENADE", { '5' } },
    { kFoot, Item6, kOnBoth, true, "item_6", TC_CONCEPT("SELECTINVENTORYITEM7"), "SELECT KNIFE", { '6' } },
    { kFoot, Item7, kOnBoth, true, "item_7", "", "SELECT GADGET 3", { '7' } },
    { kFoot, Item8, kOnBoth, true, "item_8", "", "SELECT DETONATOR", { '8' } },
    { kFoot, Item9, kOnTc2, true, "item_9", "", "SELECT BINOCULARS (TC2 MAPS)", { '9' } },
    { kFoot, Radar, kOnTc, true, "zoom_minimap", TC_CONCEPT("MAPZOOM"), "ZOOM MINIMAP", { 'N' } },
    { kFoot, View1, kOnTc2, false, "view_1", "", "VIEW 1", { VK_F1 } },
    { kFoot, View2, kOnTc2, false, "view_2", "", "VIEW 2", { VK_F2 } },

    { kLand, Forward, kOnBoth, true, "land_forward", TC_CONCEPT("MOVEFB_VEHICLE"), "ACCELERATE", { 'W', VK_UP } },
    { kLand, Back, kOnBoth, true, "land_back", TC_CONCEPT("MOVEFB_VEHICLE_NEG"), "BRAKE / REVERSE", { 'S', VK_DOWN } },
    { kLand, Left, kOnBoth, true, "land_left", TC_CONCEPT("MOVELR_VEHICLE_NEG"), "STEER LEFT", { 'A', VK_LEFT } },
    { kLand, Right, kOnBoth, true, "land_right", TC_CONCEPT("MOVELR_VEHICLE"), "STEER RIGHT", { 'D', VK_RIGHT } },
    { kLand, Sprint, kOnBoth, true, "land_boost", TC_CONCEPT("SPRINT_VEHICLE"), "BOOST (HOLD)", { VK_SHIFT } },
    { kLand, Up, kOnTc2, true, "land_jump", "", "JUMP (K.I.T.T.)", { VK_SPACE } },
    { kLand, Fire, kOnBoth, true, "land_fire", TC_CONCEPT("FIRE"), "FIRE", { VK_LBUTTON } },
    { kLand, Zoom, kOnBoth, true, "land_fire_2", "", "FIRE SECOND WEAPON", { VK_RBUTTON } },
    { kLand, Camera, kOnBoth, true, "land_camera", TC_CONCEPT("TOGGLECAMERA"), "TOGGLE CHASE CAMERA", { 'C' } },
    { kLand, Thermal, kOnBoth, true, "land_thermal", "", "THERMAL OPTICS", { 'N' } },
    { kLand, Interact, kOnBoth, true, "land_leave", TC_CONCEPT("CHANGEVEHICLE"), "ENTER/EXIT VEHICLE", { 'E' } },

    { kJet, Forward, kOnBoth, true, "jet_throttle_up", TC_CONCEPT("MOVEFB_JET"), "THROTTLE UP", { 'W', VK_UP } },
    { kJet, Back, kOnBoth, true, "jet_throttle_down", TC_CONCEPT("MOVEFB_JET_NEG"), "THROTTLE DOWN", { 'S', VK_DOWN } },
    { kJet, Up, kOnBoth, true, "jet_ease_up", "", "THROTTLE UP, GENTLY", { VK_SPACE } },
    { kJet, Down, kOnBoth, true, "jet_ease_down", "", "THROTTLE DOWN, GENTLY", { VK_CONTROL, 'C' } },
    { kJet, Left, kOnBoth, true, "jet_left", TC_CONCEPT("ROLL_NEG"), "ROLL LEFT", { 'A', VK_LEFT } },
    { kJet, Right, kOnBoth, true, "jet_right", TC_CONCEPT("ROLL"), "ROLL RIGHT", { 'D', VK_RIGHT } },
    { kJet, Sprint, kOnBoth, true, "jet_afterburner", TC_CONCEPT("SPRINT_JET"), "AFTERBURNER (HOLD)", { VK_SHIFT } },
    { kJet, Fire, kOnBoth, true, "jet_fire", TC_CONCEPT("FIRE"), "FIRE", { VK_LBUTTON } },
    { kJet, Zoom, kOnBoth, true, "jet_fire_2", "", "FIRE SECOND WEAPON", { VK_RBUTTON } },
    { kJet, Mode, kOnBoth, true, "jet_switch_weapon", "ID_M_LAYOUT_SWITCH_WEAPON", "SWITCH WEAPON", { 'V', VK_MBUTTON } },
    { kJet, Flares, kOnBoth, true, "jet_countermeasures", TC_CONCEPT("FIRECOUNTERMEASURE"), "FIRE COUNTERMEASURES", { 'X' } },
    { kJet, Camera, kOnBoth, true, "jet_camera", TC_CONCEPT("TOGGLECAMERA"), "TOGGLE CHASE CAMERA", { 'C' } },
    { kJet, Thermal, kOnBoth, true, "jet_thermal", "", "THERMAL OPTICS", { 'N' } },
    { kJet, Interact, kOnBoth, true, "jet_leave", TC_CONCEPT("CHANGEVEHICLE"), "ENTER/EXIT VEHICLE", { 'E' } },

    { kHeli, Up, kOnBoth, true, "heli_throttle_up", TC_CONCEPT("MOVEFB_HELI"), "THROTTLE UP", { VK_SPACE } },
    { kHeli, Down, kOnBoth, true, "heli_throttle_down", TC_CONCEPT("MOVEFB_HELI_NEG"), "THROTTLE DOWN", { VK_CONTROL, 'C' } },
    { kHeli, Forward, kOnBoth, true, "heli_pitch_down", TC_CONCEPT("PITCH_HELI"), "PITCH DOWN", { 'W', VK_UP } },
    { kHeli, Back, kOnBoth, true, "heli_pitch_up", TC_CONCEPT("PITCH_HELI_NEG"), "PITCH UP", { 'S', VK_DOWN } },
    { kHeli, Left, kOnBoth, true, "heli_left", TC_CONCEPT("ROLL_NEG"), "ROLL LEFT", { 'A', VK_LEFT } },
    { kHeli, Right, kOnBoth, true, "heli_right", TC_CONCEPT("ROLL"), "ROLL RIGHT", { 'D', VK_RIGHT } },
    { kHeli, Sprint, kOnBoth, true, "heli_boost", TC_CONCEPT("SPRINT_VEHICLE"), "BOOST (HOLD)", { VK_SHIFT } },
    { kHeli, Fire, kOnBoth, true, "heli_fire", TC_CONCEPT("FIRE"), "FIRE", { VK_LBUTTON } },
    { kHeli, Zoom, kOnBoth, true, "heli_fire_2", "", "FIRE SECOND WEAPON", { VK_RBUTTON } },
    { kHeli, Mode, kOnBoth, true, "heli_switch_weapon", "ID_M_LAYOUT_SWITCH_WEAPON", "SWITCH WEAPON", { 'V', VK_MBUTTON } },
    { kHeli, Flares, kOnBoth, true, "heli_countermeasures", TC_CONCEPT("FIRECOUNTERMEASURE"), "FIRE COUNTERMEASURES", { 'X' } },
    { kHeli, Seat1, kOnBoth, true, "heli_seat_1", TC_CONCEPT("SELECTPOSITION1"), "VEHICLE SEAT 1", { VK_F1 } },
    { kHeli, Seat2, kOnBoth, true, "heli_seat_2", TC_CONCEPT("SELECTPOSITION2"), "VEHICLE SEAT 2", { VK_F2 } },
    { kHeli, Camera, kOnBoth, true, "heli_camera", TC_CONCEPT("TOGGLECAMERA"), "TOGGLE CHASE CAMERA", { 'C' } },
    { kHeli, Thermal, kOnBoth, true, "heli_thermal", "", "THERMAL OPTICS", { 'N' } },
    { kHeli, Interact, kOnBoth, true, "heli_leave", TC_CONCEPT("CHANGEVEHICLE"), "ENTER/EXIT VEHICLE", { 'E' } },

    { kCommon, Spot, kOnBoth, true, "spot", TC_CONCEPT("COMMMENU1"), "SPOT/COMMUNICATIONS", { 'Q' } },
    { kCommon, Scores, kOnBoth, true, "scoreboard", TC_CONCEPT("SCOREBOARD"), "SCOREBOARD", { VK_TAB } },
    { kCommon, Map, kOnBoth, true, "full_map", TC_CONCEPT("MAPSIZE"), "FULL MAP", { 'M' } },
    { kCommon, ChatAll, kOnBoth, true, "chat_all", TC_CONCEPT("SAYALLCHAT"), "CHAT ALL", { 'J', VK_RETURN } },
    { kCommon, ChatTeam, kOnBoth, true, "chat_team", TC_CONCEPT("TEAMCHAT"), "CHAT TEAM", { 'K' } },
    { kCommon, ChatSquad, kOnBoth, true, "chat_squad", TC_CONCEPT("SQUADCHAT"), "CHAT SQUAD", { 'L' } },

    { kExtra, Outside, kOnBoth, true, "outside_view", "", "WATCH YOUR OWN SOLDIER", { 'H' } },
    { kExtra, GiveUp, kOnBoth, true, "give_up", "", "GIVE UP AND RESPAWN", { VK_BACK } },
    { kExtra, FreeCamera, kOnBoth, true, "free_camera", "", "FREE CAMERA", { 'F' } },
    { kExtra, Fps, kOnBoth, true, "frame_rate", "", "SHOW FRAME RATE", { VK_F11 } },
    { kExtra, Screenshot, kOnBoth, true, "screenshot", "", "SCREENSHOT", { VK_F12 } },
    { kExtra, Rose, kOnTc2, true, "tc2_orders", "", "ORDERS (TC2 MAPS)", { 'T' } },
    { kExtra, Artillery, kOnTc2, true, "tc2_artillery", "", "ARTILLERY (TC2 MAPS)", { 'B' } },
    { kExtra, Uav, kOnTc2, true, "tc2_uav", "", "UAV (TC2 MAPS)", { 'U' } },
    { kExtra, Laser, kOnTc2, true, "tc2_laser", "", "LASER SIGHT (TC2 MAPS)", { 'Y' } },
    { kExtra, View3, kOnTc2, false, "view_3", "", "VIEW 3", { VK_F3 } },
    { kExtra, WakeIsland, kOnTc2, false, "wake_island", "", "WAKE ISLAND", { VK_F5 } },
    { kExtra, Weather, kOnBoth, false, "weather", "", "NEXT WEATHER", { VK_F6 } },
    { kExtra, Inspector, kOnBoth, false, "ai_inspector", "", "AI INSPECTOR", { VK_F7 } },
    { kExtra, Archipelago, kOnTc2, false, "archipelago", "", "ARCHIPELAGO", { VK_F8 } },
    { kExtra, Lab, kOnTc2, false, "destruction_lab", "", "DESTRUCTION LAB", { VK_F9 } },
    { kExtra, MoreBots, kOnBoth, false, "more_bots", "", "MORE BOTS", { VK_OEM_PLUS, VK_ADD } },
    { kExtra, FewerBots, kOnBoth, false, "fewer_bots", "", "FEWER BOTS", { VK_OEM_MINUS, VK_SUBTRACT } },
};
static_assert(std::size(kRows) == kKeyRows);

struct NamedKey {
    KeyCode key;
    const char* ini;
    const char* id;
    const char* text;
};
// TC counts mouse buttons from 0 and calls the wheel's MOUSE2; these are the numbers printed on mice and used by Windows
constexpr NamedKey kNames[] = {
    { VK_LBUTTON, "LMB", "ID_IDB_Button_0", "LMB" }, { VK_RBUTTON, "RMB", "ID_IDB_Button_1", "RMB" }, { VK_MBUTTON, "MMB", "", "MMB" },
    { VK_XBUTTON1, "MOUSE4", "", "MOUSE4" }, { VK_XBUTTON2, "MOUSE5", "", "MOUSE5" },
    { kWheelUp, "WHEEL_UP", "", "WHEEL UP" }, { kWheelDown, "WHEEL_DOWN", "", "WHEEL DOWN" },
    { VK_SHIFT, "SHIFT", "", "SHIFT" }, { VK_CONTROL, "CTRL", "", "CTRL" }, { VK_MENU, "ALT", "", "ALT" },
    { VK_LSHIFT, "LSHIFT", "IDK_LeftShift", "LSHIFT" }, { VK_RSHIFT, "RSHIFT", "IDK_RightShift", "RSHIFT" },
    { VK_LCONTROL, "LCTRL", "IDK_LeftCtrl", "LCTRL" }, { VK_RCONTROL, "RCTRL", "IDK_RightCtrl", "RCTRL" },
    { VK_LMENU, "LALT", "IDK_LeftAlt", "LALT" }, { VK_RMENU, "RALT", "IDK_RightAlt", "RALT" },
    { VK_SPACE, "SPACE", "IDK_Space", "SPACE" }, { VK_TAB, "TAB", "IDK_Tab", "TAB" }, { VK_RETURN, "ENTER", "IDK_Enter", "ENTER" },
    { VK_BACK, "BACKSPACE", "IDK_Backspace", "BACKSPC" }, { VK_CAPITAL, "CAPS_LOCK", "ID_IDK_Capital", "CAPS LOCK" },
    { VK_UP, "UP", "IDK_ArrowUp", "UP" }, { VK_DOWN, "DOWN", "IDK_ArrowDown", "DOWN" },
    { VK_LEFT, "LEFT", "IDK_ArrowLeft", "LEFT" }, { VK_RIGHT, "RIGHT", "IDK_ArrowRight", "RIGHT" },
    { VK_PRIOR, "PAGE_UP", "IDK_PageUp", "PAGE UP" }, { VK_NEXT, "PAGE_DOWN", "IDK_PageDown", "PAGE DOWN" },
    { VK_HOME, "HOME", "IDK_Home", "HOME" }, { VK_END, "END", "IDK_End", "END" }, { VK_INSERT, "INSERT", "IDK_Insert", "INSERT" },
    { VK_PAUSE, "PAUSE", "IDK_Pause", "PAUSE" }, { VK_SCROLL, "SCROLL_LOCK", "IDK_ScrollLock", "SCROLL LOCK" },
    { VK_NUMLOCK, "NUM_LOCK", "IDK_Numlock", "NUMLOCK" }, { VK_APPS, "MENU_KEY", "IDK_AppMenu", "APP MENU" },
    { VK_MULTIPLY, "NUM_MULTIPLY", "", "NUM *" }, { VK_DIVIDE, "NUM_DIVIDE", "", "NUM /" }, { VK_DECIMAL, "NUM_COMMA", "IDK_Decimal", "NUM COMMA" },
    { VK_ADD, "NUM_PLUS", "IDK_Add", "NUM PLUS" }, { VK_SUBTRACT, "NUM_MINUS", "IDK_Subtract", "NUM MINUS" },
};

const NamedKey* Named(KeyCode key) {
    const auto at = std::find_if(std::begin(kNames), std::end(kNames), [&](const NamedKey& n) { return n.key == key; });
    return at == std::end(kNames) ? nullptr : at;
}

bool PlainKey(KeyCode key) { return (key >= '0' && key <= '9') || (key >= 'A' && key <= 'Z'); }
bool IsNumpad(KeyCode key) { return key >= VK_NUMPAD0 && key <= VK_NUMPAD9; }
bool IsFunctionKey(KeyCode key) { return key >= VK_F1 && key <= VK_F24; }
bool IsLayoutKey(KeyCode key) { return (key >= VK_OEM_1 && key <= VK_OEM_3) || (key >= VK_OEM_4 && key <= VK_OEM_8) || key == VK_OEM_102; }

// Somebody who types a name or a message with it means the letter
bool Writes(KeyCode key) { return PlainKey(key) || IsNumpad(key) || IsLayoutKey(key) || key == VK_SPACE || (key >= VK_MULTIPLY && key <= VK_DIVIDE); }

// [Shift], [Ctrl] and [Alt] of the table are either of the two on the keyboard
KeyCode EitherSide(KeyCode key) {
    switch (key) {
    case VK_LSHIFT: case VK_RSHIFT: return VK_SHIFT;
    case VK_LCONTROL: case VK_RCONTROL: return VK_CONTROL;
    case VK_LMENU: case VK_RMENU: return VK_MENU;
    default: return key;
    }
}
bool SameKey(KeyCode a, KeyCode b) { return a != kNoKey && (a == b || (a == EitherSide(b)) || (b == EitherSide(a))); }

bool ShareInTable(const KeyRow& a, const KeyRow& b) {
    for (const KeyCode k : a.keys) for (const KeyCode l : b.keys) if (SameKey(k, l)) return true;
    return false;
}

bool Together(const KeyRow& a, const KeyRow& b) {
    const auto anywhere = [](KeyGroup g) { return g == kCommon || g == kExtra; };
    return (a.maps & b.maps) != 0u && (a.group == b.group || anywhere(a.group) || anywhere(b.group)) && !ShareInTable(a, b);
}

std::string IniName(KeyCode key) {
    if (key == kNoKey) return "NONE";
    if (const NamedKey* n = Named(key)) return n->ini;
    if (PlainKey(key)) return std::string(1u, static_cast<char>(key));
    char text[16];
    if (IsFunctionKey(key)) std::snprintf(text, sizeof(text), "F%d", key - VK_F1 + 1);
    else if (IsNumpad(key)) std::snprintf(text, sizeof(text), "NUM_%d", key - VK_NUMPAD0);
    else std::snprintf(text, sizeof(text), "KEY_%02X", static_cast<unsigned>(key));
    return text;
}

} // namespace

bool KeyOfIniName(std::string_view name, KeyCode& out) {
    std::string upper;
    for (const char c : name) if (!std::isspace(static_cast<unsigned char>(c))) upper += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    if (upper == "NONE") { out = kNoKey; return true; }
    for (KeyCode k = 1u; k < kKeyCodes; ++k) if (Bindable(k) && IniName(k) == upper) { out = k; return true; }
    return false;
}

std::span<const KeyRow, kKeyRows> KeyTable() { return kRows; }

bool Bindable(KeyCode key) {
    return Named(key) || PlainKey(key) || IsNumpad(key) || IsFunctionKey(key) || IsLayoutKey(key);
}

KeyName NameOf(KeyCode key) {
    if (key == kNoKey) return { "", "-" };
    if (const NamedKey* n = Named(key)) return { n->id, n->text };
    if (IsLayoutKey(key)) { // what is printed on it depends on the keyboard
        const UINT c = MapVirtualKeyA(key, MAPVK_VK_TO_CHAR) & 0xFFu;
        if (c > 32u && c < 127u) return { "", std::string(1u, static_cast<char>(c)) };
    }
    std::string text = IniName(key);
    std::replace(text.begin(), text.end(), '_', ' ');
    return { "", text };
}

KeyCode KeyBindings::Key(size_t row, size_t column) const {
    const KeyCode k = own[row][column];
    return k == kAsInTable ? kRows[row].keys[column] : k;
}

void KeyBindings::Set(size_t row, size_t column, KeyCode key) {
    own[row][column] = key == kRows[row].keys[column] ? kAsInTable : key;
}

std::vector<size_t> KeyBindings::Taken(size_t row, KeyCode key) const {
    std::vector<size_t> out;
    for (size_t k = 0u; k < kKeyRows; ++k) {
        if (k != row && Together(kRows[row], kRows[k]) && (SameKey(Key(k, 0u), key) || SameKey(Key(k, 1u), key))) out.push_back(k);
    }
    return out;
}

bool KeyBindings::CanSwap(size_t row, size_t column, KeyCode key) const {
    const KeyCode old = Key(row, column);
    if (old == kNoKey || SameKey(old, key)) return false;
    for (const size_t other : Taken(row, key)) {
        for (const size_t k : Taken(other, old)) if (k != row && kRows[k].listed) return false;
    }
    return true;
}

void KeyBindings::Give(size_t row, size_t column, KeyCode key, bool swap) {
    const KeyCode old = Key(row, column);
    for (const size_t other : Taken(row, key)) {
        for (size_t c = 0u; c < 2u; ++c) {
            if (!SameKey(Key(other, c), key)) continue;
            Set(other, c, swap && kRows[other].listed && !SameKey(Key(other, 1u - c), old) ? old : kNoKey);
        }
    }
    const size_t beside = 1u - column;
    if (SameKey(Key(row, beside), key)) Set(row, beside, kNoKey); // the same in both columns says nothing new
    Set(row, column, key);
}

std::string KeysToIni(const KeyBindings& keys) {
    std::string out;
    for (size_t k = 0u; k < kKeyRows; ++k) {
        if (keys.own[k][0] == KeyBindings::kAsInTable && keys.own[k][1] == KeyBindings::kAsInTable) continue;
        out += std::string(kRows[k].ini) + " = " + IniName(keys.Key(k, 0u)) + ", " + IniName(keys.Key(k, 1u)) + "\n";
    }
    return out;
}

bool KeyFromIni(KeyBindings& keys, std::string_view name, std::string_view value) {
    const auto row = std::find_if(std::begin(kRows), std::end(kRows), [&](const KeyRow& r) { return name == r.ini; });
    if (row == std::end(kRows)) return false;
    const size_t comma = value.find(',');
    KeyCode first = kNoKey, second = kNoKey;
    if (!KeyOfIniName(value.substr(0u, comma), first)) return false;
    if (comma != std::string_view::npos && !KeyOfIniName(value.substr(comma + 1u), second)) return false;
    const size_t at = static_cast<size_t>(row - std::begin(kRows));
    keys.Set(at, 0u, first);
    keys.Set(at, 1u, second);
    return true;
}

// ---------------------------------------------------------------------------------------------------------------------

void Keys::Press(KeyCode key, bool again) {
    if (key == kNoKey || key >= kKeyCodes) return;
    const KeyCode either = EitherSide(key);
    if (key < kWheelUp) down_[key] = down_[either] = true;
    if (again) return;
    if (next_[key] < 255u) ++next_[key];
    if (either != key && next_[either] < 255u) ++next_[either];
    if (next_struck_ == kNoKey) next_struck_ = key;
}

void Keys::Release(KeyCode key) {
    if (key >= kKeyCodes) return;
    down_[key] = false;
    // Windows does not always tell which of the two [Shift] keys went up; one still held says so again at once
    switch (EitherSide(key)) {
    case VK_SHIFT: down_[VK_SHIFT] = down_[VK_LSHIFT] = down_[VK_RSHIFT] = false; break;
    case VK_CONTROL: down_[VK_CONTROL] = down_[VK_LCONTROL] = down_[VK_RCONTROL] = false; break;
    case VK_MENU: down_[VK_MENU] = down_[VK_LMENU] = down_[VK_RMENU] = false; break;
    default: break;
    }
}

void Keys::ReleaseAll() { down_.fill(false); }

void Keys::Wheel(int travel) {
    if ((travel > 0) != (travel_ > 0)) travel_ = 0;
    next_[travel > 0 ? kWheelDown : kWheelUp] = 0u;
    travel_ += travel;
    for (; travel_ >= WHEEL_DELTA; travel_ -= WHEEL_DELTA) Press(kWheelUp);
    for (; travel_ <= -WHEEL_DELTA; travel_ += WHEEL_DELTA) Press(kWheelDown);
}

void Keys::NextFrame() {
    hits_ = next_;
    next_.fill(0u);
    struck_ = next_struck_;
    next_struck_ = kNoKey;
}

void Keys::Stand(KeyGroup group, bool tc_map, bool typing) {
    group_ = group;
    tc_ = tc_map;
    typing_ = typing;
}

bool Keys::AnyDown() const {
    return std::any_of(down_.begin(), down_.end(), [](bool down) { return down; });
}

int Keys::Digit() const {
    for (int d = 1; d <= 9; ++d) if (hits_[static_cast<size_t>('0' + d)]) return d;
    return 0;
}

bool Keys::WantsAlt() const {
    if (listening) return true;
    for (size_t k = 0u; k < kKeyRows; ++k) {
        for (const size_t c : { 0u, 1u }) if (EitherSide(bound.Key(k, c)) == VK_MENU || bound.Key(k, c) == VK_F10) return true;
    }
    return false;
}

bool Keys::Counts(const KeyRow& row) const {
    return (row.maps & (tc_ ? kOnTc : kOnTc2)) != 0u && (row.group == group_ || row.group == kCommon || row.group == kExtra);
}

bool Keys::Answers(const KeyRow& row, KeyCode key) const {
    if (key == kNoKey || (typing_ && Writes(key))) return false;
    if (tc_ || row.act != Melee) return true;
    // [F] belongs to the free camera on TC2 maps, as long as it is there
    const auto camera = std::find_if(std::begin(kRows), std::end(kRows), [](const KeyRow& r) { return r.act == FreeCamera; });
    const size_t at = static_cast<size_t>(camera - std::begin(kRows));
    return !SameKey(bound.Key(at, 0u), key) && !SameKey(bound.Key(at, 1u), key);
}

bool Keys::Held(Act act) const {
    if (listening) return false;
    for (size_t k = 0u; k < kKeyRows; ++k) {
        if (kRows[k].act != act || !Counts(kRows[k])) continue;
        for (const size_t c : { 0u, 1u }) if (const KeyCode key = bound.Key(k, c); IsDown(key) && Answers(kRows[k], key)) return true;
    }
    return false;
}

int Keys::Pressed(Act act) const {
    int out = 0;
    if (listening) return out;
    for (size_t k = 0u; k < kKeyRows; ++k) {
        if (kRows[k].act != act || !Counts(kRows[k])) continue;
        for (const size_t c : { 0u, 1u }) if (const KeyCode key = bound.Key(k, c); key < kKeyCodes && Answers(kRows[k], key)) out += hits_[key];
    }
    return out;
}

void Keys::Fill(PlayerInputState& in, const Player& who) const {
    if (Held(Forward)) in.move_forward += 1.0f;
    if (Held(Back)) in.move_forward -= 1.0f;
    if (Held(Right)) in.move_right += 1.0f;
    if (Held(Left)) in.move_right -= 1.0f;
    in.fire = Held(Fire);
    in.alt_fire = Held(Zoom);
    in.sprint = in.turbo_shift = Held(group_ == kFoot && who.aims ? Breath : Sprint);
    in.jump = Held(Up);
    in.crouch = Held(Down) || Held(CrouchHold);
    in.collective = (in.jump ? 1.0f : 0.0f) - (in.crouch ? 1.0f : 0.0f);
    in.crouch_key = Pressed(Down) != 0;
    in.toggle_prone_z = Pressed(Prone) != 0;
    in.reload = Pressed(Reload) != 0;
    in.reload_held = Held(Reload);
    in.interact_e = Pressed(Interact) != 0;
    in.interact_held = Held(Interact);
    in.spot_held = Held(Spot);
    in.heal_q = Pressed(Spot) != 0;
    in.throw_grenade_g = Pressed(Grenade) != 0;
    in.grenade_held = Held(Grenade);
    in.melee = Pressed(Melee) != 0;
    in.melee_held = Held(Melee);
    in.toggle_freecam_f = who.free_camera && Pressed(FreeCamera) != 0;
    in.toggle_ordnance_v = Pressed(Mode) != 0;
    in.toggle_laser = Pressed(Light) != 0 || Pressed(Laser) != 0;
    in.toggle_veh_cam_c = Pressed(Camera) != 0;
    in.deploy_flares_x = Pressed(Flares) != 0;
    in.toggle_flir_n = Pressed(Thermal) != 0 || Pressed(Radar) != 0;
    if (Pressed(Seat1) || Pressed(View1)) in.seat_select = 1;
    else if (Pressed(Seat2) || Pressed(View2)) in.seat_select = 2;
    in.toggle_commo_t = Pressed(Rose) != 0;
    in.call_arty_b = Pressed(Artillery) != 0;
    in.call_uav_u = Pressed(Uav) != 0;
    in.toggle_minimap_tab = Pressed(Scores) != 0;
    in.scoreboard_held = Held(Scores);
    in.respawn_key = Pressed(GiveUp) != 0;
    in.toggle_outside = Pressed(Outside) != 0;
    constexpr Act kItems[] = { Item1, Item2, Item3, Item4, Item5, Item6, Item7, Item8, Item9 };
    for (size_t k = 0u; k < std::size(kItems); ++k) if (Pressed(kItems[k])) in.equip_slot = static_cast<int32_t>(k + 1u);
    // Down the kit bar with the wheel towards the player
    in.scroll_slot_delta = static_cast<int8_t>(std::clamp(Pressed(ItemDown) - Pressed(ItemUp), -127, 127));
    in.bot_count_delta = 500 * (Pressed(MoreBots) - Pressed(FewerBots));
    if (who.seats) { // in a vehicle by TC's rules: every seat, and its weapons
        for (KeyCode k = 0u; k < 8u; ++k) if (hits_[VK_F1 + k]) in.seat_select = static_cast<int32_t>(k + 1u);
        if (const int d = Digit()) in.equip_slot = d;
        in.scroll_slot_delta = static_cast<int8_t>(std::clamp<int>(hits_[kWheelDown] - hits_[kWheelUp], -127, 127));
    }
}

KeyName Keys::Prompt(std::string_view key) const {
    size_t best = kKeyRows;
    for (size_t k = 0u; k < kKeyRows; ++k) {
        const KeyRow& row = kRows[k];
        if (!row.listed || !Counts(row) || (best < kKeyRows && row.group != group_)) continue;
        for (const KeyCode table : row.keys) if (table != kNoKey && IniName(table) == key) best = k;
    }
    if (best == kKeyRows) return { "", std::string(key) };
    const std::array<KeyCode, 2> now{ bound.Key(best, 0u), bound.Key(best, 1u) };
    for (const KeyCode k : now) if (k != kNoKey && IniName(k) == key) return { "", std::string(key) }; // still the one it asks for
    return NameOf(now[0] != kNoKey ? now[0] : now[1]);
}

std::string Keys::Prompts(std::string_view text) const {
    std::string out;
    for (size_t open = text.find_first_of("[{"); open != std::string_view::npos; open = text.find_first_of("[{")) {
        const bool bare = text[open] == '{';
        const size_t close = text.find(bare ? '}' : ']', open);
        if (close == std::string_view::npos) break;
        out += text.substr(0u, bare ? open : open + 1u);
        out += Prompt(text.substr(open + 1u, close - open - 1u)).text;
        if (!bare) out += ']';
        text.remove_prefix(close + 1u);
    }
    return out += text;
}

Keys& TheKeys() {
    static Keys keys;
    return keys;
}

} // namespace turncoat::input

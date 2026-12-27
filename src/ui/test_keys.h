#pragma once

// Part of test_ui: the table of keys. As it comes it has to do what every key did before there was a table, on foot and in every
// kind of vehicle, on TC's maps and on TC2's; and a key that the player has moved does so in one place only.

#include "../app/aim_keys.h"
#include "../config/config_ini.h"
#include "../core/types.h"
#include "../input/key_bindings.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <utility>
#include <vector>

namespace turncoat::ui::test {

#define KEY_CHECK(cond)                                                                 \
    do {                                                                                \
        if (!(cond)) {                                                                  \
            std::fprintf(stderr, "[test_ui] keys, line %d: %s\n", __LINE__, #cond);     \
            return false;                                                               \
        }                                                                               \
    } while (0)

// The keys by their fixed meaning
inline PlayerInputState FixedKeys(const std::vector<int>& down, bool tc, bool on_foot) {
    const auto is = [&](int key) { return std::find(down.begin(), down.end(), key) != down.end(); };
    enum { kLmb = 1, kRmb = 2, kMmb = 4, kRear = 5, kFront = 6, kBack = 8, kTab = 9, kShift = 0x10, kCtrl = 0x11, kSpace = 0x20,
           kArrowLeft = 0x25, kArrowUp, kArrowRight, kArrowDown, kF1 = 0x70, kF2 = 0x71 };
    PlayerInputState in{};
    in.move_forward = (is('W') || is(kArrowUp) ? 1.0f : 0.0f) - (is('S') || is(kArrowDown) ? 1.0f : 0.0f);
    in.move_right = (is('D') || is(kArrowRight) ? 1.0f : 0.0f) - (is('A') || is(kArrowLeft) ? 1.0f : 0.0f);
    in.fire = is(kLmb);
    in.alt_fire = is(kRmb);
    in.sprint = in.turbo_shift = is(kShift);
    in.interact_e = in.interact_held = is('E');
    in.spot_held = in.heal_q = is('Q');
    in.toggle_minimap_tab = in.scoreboard_held = is(kTab);
    in.respawn_key = is(kBack);
    in.toggle_outside = is('H');
    if (!tc) {
        in.toggle_commo_t = is('T');
        in.call_arty_b = is('B');
        in.call_uav_u = is('U');
        in.toggle_laser = is('Y');
        in.toggle_freecam_f = is('F');
    }
    in.jump = is(kSpace);
    in.crouch = is(kCtrl) || is('C');
    if (!tc || !on_foot) in.seat_select = is(kF1) ? 1 : is(kF2) ? 2 : 0; // the views of a TC2 map, or the seats
    if (on_foot) {
        in.reload = is('R');
        in.throw_grenade_g = is('G') || is(kRear);
        in.melee = in.melee_held = is(kFront) || (tc && is('F'));
        in.crouch_key = in.crouch;
        in.toggle_prone_z = is('Z');
        in.toggle_ordnance_v = is('V') || is(kMmb);
        in.toggle_laser = tc ? is('T') : is('Y');
        in.toggle_flir_n = tc && is('N');
        for (int k = 1; k <= (tc ? 8 : 9); ++k) if (is('0' + k)) in.equip_slot = k;
        in.scroll_slot_delta = static_cast<int8_t>((is(input::kWheelDown) ? 1 : 0) - (is(input::kWheelUp) ? 1 : 0));
    } else {
        in.toggle_veh_cam_c = is('C');
        in.toggle_flir_n = is('N');
        in.toggle_ordnance_v = is('V') || is(kMmb);
        in.deploy_flares_x = is('X');
    }
    return in;
}

inline bool SameWishes(const PlayerInputState& a, const PlayerInputState& b, input::KeyGroup group) {
    const bool foot = group == input::KeyGroup::Foot, air = group == input::KeyGroup::Jet || group == input::KeyGroup::Heli;
    bool same = a.move_forward == b.move_forward && a.move_right == b.move_right && a.fire == b.fire && a.alt_fire == b.alt_fire && a.sprint == b.sprint &&
        a.turbo_shift == b.turbo_shift && a.interact_e == b.interact_e && a.interact_held == b.interact_held && a.spot_held == b.spot_held &&
        a.heal_q == b.heal_q && a.toggle_minimap_tab == b.toggle_minimap_tab && a.scoreboard_held == b.scoreboard_held && a.respawn_key == b.respawn_key &&
        a.toggle_outside == b.toggle_outside && a.toggle_commo_t == b.toggle_commo_t && a.call_arty_b == b.call_arty_b && a.call_uav_u == b.call_uav_u &&
        a.toggle_laser == b.toggle_laser && a.toggle_freecam_f == b.toggle_freecam_f && a.toggle_flir_n == b.toggle_flir_n;
    if (foot) {
        same = same && a.jump == b.jump && a.crouch == b.crouch && a.reload == b.reload && a.throw_grenade_g == b.throw_grenade_g && a.melee == b.melee && a.melee_held == b.melee_held &&
            a.crouch_key == b.crouch_key && a.toggle_prone_z == b.toggle_prone_z && a.equip_slot == b.equip_slot && a.scroll_slot_delta == b.scroll_slot_delta &&
            a.toggle_ordnance_v == b.toggle_ordnance_v && a.seat_select == b.seat_select;
    } else {
        same = same && a.toggle_veh_cam_c == b.toggle_veh_cam_c;
    }
    if (air) same = same && a.jump == b.jump && a.crouch == b.crouch && a.toggle_ordnance_v == b.toggle_ordnance_v && a.deploy_flares_x == b.deploy_flares_x;
    if (group == input::KeyGroup::Heli) same = same && a.seat_select == b.seat_select;
    return same;
}

inline bool RunKeyTests() {
    using namespace input;
    using enum Act;
    const auto table = KeyTable();
    const auto row_of = [&](const char* ini) {
        for (size_t k = 0u; k < table.size(); ++k) if (std::strcmp(table[k].ini, ini) == 0) return k;
        return table.size();
    };
    const auto pressed = [](Keys& keys, std::initializer_list<int> down) {
        keys.ReleaseAll();
        for (const int k : down) keys.Press(static_cast<KeyCode>(k));
        keys.NextFrame();
    };

    // 1. The table as it comes, every key alone and with every other one
    for (size_t k = 0u; k < table.size(); ++k) for (size_t j = 0u; j < k; ++j) KEY_CHECK(std::strcmp(table[k].ini, table[j].ini) != 0);
    std::vector<int> all;
    for (KeyCode k = 1u; k < kKeyCodes; ++k) if (Bindable(k)) all.push_back(k);
    size_t tried = 0u;
    for (const KeyGroup group : { KeyGroup::Foot, KeyGroup::Land, KeyGroup::Jet, KeyGroup::Heli }) {
        for (const bool tc : { true, false }) {
            Keys keys;
            keys.Stand(group, tc, false);
            Keys::Player who;
            who.free_camera = !tc;
            for (const int a : all) for (const int b : all) {
                if (a > b) continue;
                if (a == b) pressed(keys, { a });
                else pressed(keys, { a, b });
                PlayerInputState in{};
                keys.Fill(in, who);
                const auto either = [](int k) { return k == 0xA0 || k == 0xA1 ? 0x10 : k == 0xA2 || k == 0xA3 ? 0x11 : k; };
                if (!SameWishes(in, FixedKeys({ either(a), either(b) }, tc, group == KeyGroup::Foot), group)) {
                    std::fprintf(stderr, "[test_ui] key %d with %d does something else in group %d, TC %d\n", a, b, static_cast<int>(group), tc ? 1 : 0);
                    return false;
                }
                ++tried;
            }
        }
    }

    // 2. Held and pressed are two things, a wheel goes by whole notches and turning back starts afresh
    Keys keys;
    keys.Stand(KeyGroup::Foot, true, false);
    pressed(keys, { 'E' });
    KEY_CHECK(keys.Held(Interact) && keys.Pressed(Interact) == 1);
    keys.Press('E', true);
    keys.NextFrame();
    KEY_CHECK(keys.Held(Interact) && keys.Pressed(Interact) == 0);
    keys.Release('E');
    KEY_CHECK(!keys.Held(Interact) && !keys.AnyDown());
    keys.Wheel(60);
    keys.NextFrame();
    KEY_CHECK(keys.Pressed(ItemUp) == 0);
    keys.Wheel(300);
    keys.NextFrame();
    KEY_CHECK(keys.Pressed(ItemUp) == 3 && keys.Pressed(ItemDown) == 0);
    keys.Wheel(120);
    keys.Wheel(-240);
    keys.NextFrame();
    KEY_CHECK(keys.Pressed(ItemUp) == 0 && keys.Pressed(ItemDown) == 2);

    // What does not go through the soldier's wishes
    const auto does = [&](bool tc, int key, Act act) {
        keys.Stand(KeyGroup::Foot, tc, false);
        pressed(keys, { key });
        return keys.Pressed(act) == 1;
    };
    for (const auto& [key, act] : { std::pair{ 'J', ChatAll }, { 13, ChatAll }, { 'K', ChatTeam }, { 'L', ChatSquad }, { 'N', Radar }, { 'M', Map } }) {
        KEY_CHECK(does(true, key, act));
    }
    for (const auto& [key, act] : { std::pair{ 'J', ChatAll }, { 13, ChatAll }, { 'K', ChatTeam }, { 'L', ChatSquad }, { 'Y', Laser }, { 'M', Map }, { 0x72, View3 }, { 0x74, WakeIsland },
                                    { 0x75, Weather }, { 0x76, Inspector }, { 0x77, Archipelago }, { 0x78, Lab }, { 0x7A, Fps }, { 0x7B, Screenshot } }) {
        KEY_CHECK(does(false, key, act));
    }
    KEY_CHECK(!does(true, 'Y', Laser) && !does(false, 'N', Radar));
    keys.Stand(KeyGroup::Land, false, false);
    pressed(keys, { 0x20 });
    KEY_CHECK(keys.Held(Up)); // the car that jumps
    keys.Stand(KeyGroup::Foot, true, false);

    // 3. Another key does it, and the old one does nothing any more
    const size_t crouch = row_of("crouch"), melee = row_of("melee"), spot = row_of("spot"), jump = row_of("jump"), sprint = row_of("sprint");
    KeyBindings& own = keys.bound;
    KEY_CHECK(own.Taken(crouch, 'X').empty()); // [X] is for aircraft
    own.Give(crouch, 0u, 'X', false);
    own.Give(crouch, 1u, kNoKey, false);
    own.Give(melee, 0u, kNoKey, false);
    own.Give(melee, 1u, 0x04, false);
    const auto now = [&](std::initializer_list<int> down) {
        pressed(keys, down);
        PlayerInputState in{};
        keys.Fill(in, { false, false });
        return in;
    };
    KEY_CHECK(now({ 'X' }).crouch_key && now({ 'X' }).crouch && !now({ 0x11 }).crouch_key && !now({ 'C' }).crouch);
    KEY_CHECK(now({ 0x04 }).melee && !now({ 'F' }).melee && !now({ 'F' }).toggle_freecam_f && !now({ 0x06 }).melee);
    KEY_CHECK(!now({ 0x04 }).toggle_ordnance_v && now({ 'V' }).toggle_ordnance_v); // which has lost its second key to the knife
    keys.Stand(KeyGroup::Heli, true, false);
    KEY_CHECK(now({ 'X' }).deploy_flares_x && !now({ 'X' }).crouch && now({ 0x11 }).crouch);
    keys.Stand(KeyGroup::Foot, true, true);
    KEY_CHECK(!now({ 'X' }).crouch_key && now({ 0x10 }).sprint); // a letter is a letter while somebody types
    keys.Stand(KeyGroup::Foot, true, false);

    // 4. A key that is taken: whose it is, freed or swapped
    own = KeyBindings{};
    KEY_CHECK(own.Taken(jump, 'Q') == std::vector<size_t>{ spot });
    KEY_CHECK(own.Taken(sprint, 0xA0).empty() && own.Taken(jump, 0xA0).size() == 2u); // the left [Shift] is a [Shift]
    KEY_CHECK(!own.CanSwap(jump, 0u, 'Q')); // [Space] lifts a helicopter, and there is spotting from one as well
    const size_t prone = row_of("prone"), reload = row_of("reload");
    KEY_CHECK(own.CanSwap(prone, 0u, 'R'));
    own.Give(prone, 0u, 'R', true);
    KEY_CHECK(own.Key(prone, 0u) == 'R' && own.Key(reload, 0u) == 'Z');
    own.Give(prone, 0u, 'Z', true);
    KEY_CHECK(own == KeyBindings{});
    own.Give(jump, 1u, 'Q', false);
    KEY_CHECK(own.Key(jump, 1u) == 'Q' && own.Key(jump, 0u) == 0x20 && own.Key(spot, 0u) == kNoKey);
    KEY_CHECK(!own.CanSwap(prone, 1u, 'E')); // nothing to give for it
    own.Give(jump, 0u, 'Q', false);
    KEY_CHECK(own.Key(jump, 0u) == 'Q' && own.Key(jump, 1u) == kNoKey);
    own.Give(jump, 1u, 0x75, false); // [F6] changes the weather for whoever tests, until somebody wants it
    pressed(keys, { 0x75 });
    KEY_CHECK(keys.Pressed(Weather) == 0 && keys.Held(Up));

    // 5. Saved and read again, only what is different, and nonsense does no harm
    const std::filesystem::path file = std::filesystem::temp_directory_path() / "turncoat_test_keys.ini";
    OptionsState options;
    MatchConfig match;
    KEY_CHECK(save_config_ini(file.string(), options, match));
    std::string text;
    KEY_CHECK(ReadTextFile(file, text) && text.find("[Keys]") == std::string::npos);
    for (const int k : all) {
        KeyBindings one;
        one.Set(melee, 0u, static_cast<KeyCode>(k));
        const std::string line = KeysToIni(one);
        KeyBindings back;
        KEY_CHECK(k == 'F' ? line.empty() : KeyFromIni(back, "melee", line.substr(line.find('=') + 1u, line.size() - line.find('=') - 2u)) && back == one);
        KEY_CHECK(!NameOf(static_cast<KeyCode>(k)).text.empty());
    }
    options.keys = own;
    options.keys.Set(row_of("item_up"), 0u, 0xC0);
    KEY_CHECK(save_config_ini(file.string(), options, match));
    OptionsState read;
    KEY_CHECK(load_config_ini(file.string(), read, match) && read.keys == options.keys);
    {
        std::ofstream out(file, std::ios::app);
        out << "[Keys]\njump = BANANA\nfly = E\nprone = \ncrouch = lshift , mouse5\n";
    }
    read = OptionsState{};
    KEY_CHECK(load_config_ini(file.string(), read, match));
    KEY_CHECK(read.keys.Key(jump, 0u) == 'Q' && read.keys.Key(prone, 0u) == 'Z');
    KEY_CHECK(read.keys.Key(crouch, 0u) == 0xA0 && read.keys.Key(crouch, 1u) == 0x06);
    std::error_code gone;
    std::filesystem::remove(file, gone);

    // 6. The prompts
    own = KeyBindings{};
    for (const char* key : { "E", "SPACE", "SHIFT", "Q", "R", "3", "4", "TAB", "ESC" }) KEY_CHECK(keys.Prompt(key).text == key);
    own.Set(row_of("interact"), 0u, 0x05);
    own.Set(row_of("steady_scope"), 0u, 0xA2);
    own.Set(jump, 0u, kNoKey);
    KEY_CHECK(keys.Prompt("E").text == "MOUSE4" && keys.Prompt("SHIFT").text == "LCTRL" && keys.Prompt("SPACE").text == "-");
    own.Set(jump, 1u, 'P');
    KEY_CHECK(keys.Prompt("SPACE").text == "P" && keys.Prompt("Q").text == "Q");
    keys.Stand(KeyGroup::Land, true, false);
    KEY_CHECK(keys.Prompt("E").text == "E"); // leaving a vehicle is another line of the table
    own.Set(row_of("land_leave"), 0u, 'O');
    KEY_CHECK(keys.Prompt("E").text == "O");

    KEY_CHECK(keys.Prompts("[ALL] {E}:Veh {Q}:Spot {") == "[ALL] O:Veh Q:Spot {");
    KEY_CHECK(keys.Prompts("[E] LEAVE, [Q] SPOT") == "[O] LEAVE, [Q] SPOT" && keys.Prompts("[ALL] HO[") == "[ALL] HO[" && keys.Prompts("E").size() == 1u);

    KEY_CHECK(!keys.WantsAlt());
    own.Set(jump, 0u, 0xA4);
    KEY_CHECK(keys.WantsAlt());

    // 7. What the CONTROLS page does with them
    {
        HandlingOptions hold, toggle;
        toggle.zoom_toggles = toggle.breath_toggles = true;
        app::AimToggle aim;
        const app::AimToggle::Person hip{}, sight{ true, true, false }, scope{ true, true, true }, driver{ false, false, false };
        const auto step = [&](const HandlingOptions& o, const app::AimToggle::Person& who, bool zoom, bool shift = false, bool walks = false, int slot = 0) {
            PlayerInputState in;
            in.alt_fire = zoom;
            in.sprint = shift;
            in.move_forward = walks ? 1.0f : 0.0f;
            in.equip_slot = slot;
            aim.Step(in, who, o, 0.1f);
            return (in.alt_fire ? 1 : 0) | (in.sprint ? 2 : 0);
        };
        KEY_CHECK(step(hold, hip, true) == 1 && step(hold, sight, true, true, true) == 3 && step(hold, sight, false) == 0 && step(hold, scope, true, true) == 3 &&
                  step(hold, scope, false, false) == 0);
        KEY_CHECK(step(toggle, hip, true) == 1 && step(toggle, sight, true) == 1 && step(toggle, sight, false) == 1 && step(toggle, hip, false) == 1);
        KEY_CHECK(step(toggle, sight, true) == 0 && step(toggle, hip, true) == 0 && step(toggle, hip, false) == 0); // the second press
        KEY_CHECK(step(toggle, hip, true) == 1 && step(toggle, scope, false) == 1 && step(toggle, scope, false, true, true) == 3 && step(toggle, scope, false) == 3 &&
                  step(toggle, scope, false, true) == 1 && step(toggle, scope, false) == 1);
        KEY_CHECK(step(toggle, sight, false, true, true) == 2 && step(toggle, hip, false) == 0); // a sprint ends it, and so does another gun
        KEY_CHECK(step(toggle, hip, true) == 1 && step(toggle, sight, false) == 1 && step(toggle, sight, false, false, false, 2) == 0);
        KEY_CHECK(step(toggle, hip, true) == 1);
        for (int i = 0; i < 9; ++i) step(toggle, hip, false);                                    // a thing nobody can aim with
        KEY_CHECK(step(toggle, hip, false) == 0 && step(toggle, driver, true) == 1 && step(toggle, driver, false, true) == 2);

        {
            app::C4Keys keys_of_c4;
            HandlingOptions swapped;
            swapped.c4_as_in_tc = false;
            const auto press = [&](const HandlingOptions& o, bool has_c4, bool fire, bool zoom) {
                PlayerInputState in;
                in.fire = fire;
                in.alt_fire = zoom;
                keys_of_c4.Step(in, has_c4, o);
                return (in.fire ? 1 : 0) | (in.alt_fire ? 2 : 0);
            };
            KEY_CHECK(press(hold, false, true, false) == 1 && press(hold, true, true, false) == 0 && press(hold, true, true, true) == 1 && press(hold, true, false, true) == 1); // still firing, then throwing
            KEY_CHECK(press(hold, true, false, false) == 0 && press(hold, true, true, false) == 2 && press(hold, true, false, false) == 0);                                      // set off
            KEY_CHECK(press(swapped, true, true, false) == 1 && press(swapped, true, false, true) == 2 && press(swapped, false, false, true) == 2 && press(swapped, true, false, true) == 0);
        }

        HandlingOptions turned;
        turned.look_inverted = true;
        turned.vehicle_sensitivity = 2.0f;
        PlayerHudState hud;
        hud.player_alive = true;
        const auto mouse = [&](const HandlingOptions& o) {
            PlayerInputState in;
            in.mouse_dx = 3.0f;
            in.mouse_dy = 4.0f;
            app::TurnMouse(in, hud, o);
            return std::pair(in.mouse_dx, in.mouse_dy);
        };
        KEY_CHECK(mouse(hold) == std::pair(3.0f, 4.0f) && mouse(turned) == std::pair(3.0f, -4.0f));
        hud.in_vehicle_idx = 0;
        hud.in_vehicle_kind = VehicleKind::Jet;
        KEY_CHECK(mouse(hold) == std::pair(3.0f, 4.0f) && mouse(turned) == std::pair(6.0f, 8.0f));
        turned.flight_inverted = true;
        turned.look_inverted = false;
        KEY_CHECK(mouse(turned) == std::pair(6.0f, -8.0f));
        hud.vehicle_seat = 1;
        KEY_CHECK(mouse(turned) == std::pair(6.0f, 8.0f));
    }
    std::printf("[test_ui] keys: %zu rows, %zu pairs of keys as before, bound, swapped, saved and shown\n", table.size(), tried);
    return true;
}

#undef KEY_CHECK

} // namespace turncoat::ui::test

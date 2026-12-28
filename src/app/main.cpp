#include "../assets/tc_arsenal_models.h"
#include "tc_hud_demo.h"

#include "../assets/tc_turncoat_loader.h"
#include "../assets/tc_rules_loader.h"
#include "../assets/tc_ui_assets.h"
#include "../assets/game_folders.h"
#include "../audio/audio_engine.h"
#include "../config/config_ini.h"
#include "../core/stage_clock.h"
#include "../core/tc_deeds.h"
#include "../core/tc_ui_theme.h"
#include "../core/branding.h"
#include "../core/engine_interfaces.h"
#include "../core/user_paths.h"
#include "../input/ffb_joystick.h"
#include "../input/key_bindings.h"
#include "../render/drawing_thread.h"
#include "../render/tc_wall_edges.h"
#include "../core/holiday.h"
#include "../render/tc_effects.h"
#include "../render/holiday.h"
#include "../render/tc_gunfire.h"
#include "../sim/tc_career.h"
#include "../sim/static_collider.h"
#include "../sim/player_and_vehicles.h"
#include "../sim/war_simulation.h"
#include "../core/tc_rose.h"
#include "../ui/tc_battlelog.h"
#include "../ui/tc_loading.h"
#include "../ui/tc_menu.h"
#include "../ui/menu_system.h"
#include "ai_players.h"
#include "battlelog_files.h"
#include "level_loading.h"
#include "required_games.h"
#include "scripted_input.h"
#include "aim_keys.h"
#include "stance_keys.h"
#include "item_gallery.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <fstream>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace turncoat;
using input::Act;

struct AppConfig {
    std::string game_root; // Turncoat and
    std::string tc_root;  // Turncoat. Empty: from turncoat.ini or looked for, see assets/game_folders.h
    std::string mod_name = "AIX2";
    std::string map_name = "aix_wake_island_2007";
    GameMode mode = GameMode::Conquest;
    uint32_t bot_count = 4000;
    uint32_t team1_ratio_pct = 50;
    uint32_t thread_count = 32;
    uint32_t width = 1920;
    uint32_t height = 1080;
    bool start_freecam = false;
    bool enable_audio = true;
#ifdef TURNCOAT_DEFAULT_DX12
    bool use_dx12 = true;
#else
    bool use_dx12 = false;
#endif
    int32_t camera_preset = -1; // -1 = default; 0/1/2/3/10..15/16..22 = preset
    bool has_camera_pos = false;
    Vec3 camera_pos_override{};
    bool has_camera_look = false;
    Vec3 camera_look_override{};
    bool breach_barricades = false;
    bool d3d12_debug = false;

    // v2 App flow & CLI testing flags
    AppScreen initial_screen = AppScreen::MainMenu;
    bool screen_explicit = false;
    bool quickplay = false;
    KitId initial_kit = KitId::Assault;
    bool initial_spy = false;          // --spy: as the spy of one's side
    uint32_t initial_team = 1;
    std::vector<std::pair<std::string, std::string>> cli_loadout; // field of set_loadout_field and value
    bool cli_kit = false;
    bool bench = false;
    bool scope_immediate = false;
    ScriptedInput scripted_input; // --do
    bool no_hud = false;          // --no-hud: pictures of the scene alone
    std::string gallery;          // --gallery, see item_gallery.h
    std::string join_addr; // e.g. "127.0.0.1:17567"
    std::string server_args; // --server-args "<args>": more for a server started from the menu

    // Automated verification / screenshot capture mode
    std::string screenshot_path;
    std::string loading_shot_path; // a picture of the loading screen
    uint32_t capture_frames = 60;
    std::string screenshot2_path;
    int32_t camera_preset2 = 1;

    // Sprint 6: CLI override tracking (so INI defaults load cleanly unless overridden) & test capture helper
    bool cli_map = false;
    bool cli_mod = false;
    bool cli_mode = false;
    bool cli_bots = false;
    bool cli_ratio = false;
    uint32_t all_tc_rules = 0u; // 1 = the maps of TC2 and AIX2 play by TC's rules, too
    bool cli_all_tc_rules = false;
    bool cli_threads = false;
    bool cli_weather = false;
    bool cli_frames = false;
    bool cli_ui_scale = false;
    float ui_scale = 1.0f;
    bool cli_scoreboard = false;
    std::string career_file;          // instead of the player's own
    std::string holiday;              // off, auto or on, instead of the option HOLIDAY SPIRIT
    std::string player_name;          // instead of the one in the ini, like the next three (-1 = as it is there)
    int quick_respawn = -1, overrule_bots = -1, knife_checks = -1, power_cuts = -1, bots_iq = -1;
    TcRuleArgs tc_rules;            // on top of what the ini says
    bool chat_demo = false;
    app::TcDemoScene hud_demo = app::TcDemoScene::None;
    app::TcDemoClicks hud_demo_clicks;
    WeatherPreset weather = WeatherPreset::TropicalNoon;
    std::string test_sprint6; // "arty" | "commo" | "horde"
    std::string test_sprint7; // "jet" | "heli"
    std::string test_sprint8; // "jet" | "heli"
    std::string test_sprint9; // "sunset" | "night" | "scope"
    std::string test_sprint10; // "chute" | "bomb"
    std::string test_sprint12; // "a10" | "spoof"
    std::string test_sprint13; // "cockpit" | "flir" | "tv"
    std::string test_sprint14; // "deck"
    std::string test_sprint15; // "clouds" | "water"
    std::string test_sprint16; // "destruct"
    std::string test_sprint17; // "showcase"
    std::string test_sprint18; // "vehicles" | "doorway" | "tactical"
    std::string test_sprint20; // "airassault"
    std::string test_sprint21; // "dogfight"
    std::string test_sprint22; // "inspector"
    std::string test_sprint23; // "weapons_at" | "weapons_rifle" | "water_swim"
    std::string test_sprint24; // "stances" | "highready" | "combat"
    std::string test_sprint25; // "m4_ads" | "at_ads" | "m249_ads" | "m16_ads" | "m4_shoulder"
    std::string test_sprint26; // "pinpoint_m4" | "pinpoint_at" | "pinpoint_m249" | "player_hit_feel"
    std::string test_sprint27; // "tc_kill" | "tc_death_lowhp" | "carrier_spawn" | "bridge_and_humvee"
    std::string test_sprint28; // "tracers_impacts" | "sniper_trace" | "carrier_stairs"
    std::string test_sprint29; // "killcam_3p" | "bullet_decals_blood" | "ads_flash" | "carrier_ladder" | "corner_crater"
    std::string test_sprint30; // "showcase" | "cockpit_alarm"
    std::string test_sprint31; // "destruction"
    std::string vehicle_yard;  // WarSimulation::PutUpVehicleYard
    std::string test_sprint32; // "hd"
    std::string test_sprint33; // "nature"
    std::string test_sprint34; // "day_destruction" | "sunset_fire_war"
    std::string test_sprint35; // "sunset_toned" | "stealth_heli_dash" | "stealth_heli_virtual_hud" | "stealth_heli_follow"
    std::string test_e2e;      // "b2k_road_vista" | "aircraft_walkaround_interior" | "aircraft_pylons" | "laser_hipfire" | "laser_ads" | "laser_sprint" | "destruction_pre" | "destruction_post"
    std::string capture_wav_path;
    std::string sound_demo;    // Operation Metro: plays through TC's sounds, "all" or one part
    std::string sound_log;     // Operation Metro: text file that lists every recording played
    std::string tour_path;     // --tour: text file with one "name x,y,z lx,ly,lz" per line; one PNG per line, then exit
    std::string tour_out;      // --tour-out: folder of the PNGs
    uint32_t tour_settle = 48; // --tour-settle: frames rendered at each camera before its picture
    uint32_t tour_burst = 1;   // --tour-burst: pictures in a row at each camera, name_00.png ... (tools/still_pictures.py)
    float tour_step = 0.0f;    // --tour-step: centimetres the camera goes forward from one of them to the next
};

struct WindowState {
    HWND hwnd = nullptr;
    uint32_t width = 1920;
    uint32_t height = 1080;
    uint32_t client_w = 1920, client_h = 1080;  // of the window; the picture may be smaller, see fit_picture
    uint32_t wanted_w = 0, wanted_h = 0;        // RESOLUTION of the options, 0 = as large as the window
    bool resized = false;
    bool running = true;
    bool fullscreen = false;
    bool mouse_captured = false;
    bool allow_fps_capture = false;
    bool window_active = true;
    bool activate_changed = false;
    RECT windowed_rect = {100, 100, 2020, 1180};
    DWORD windowed_style = WS_OVERLAPPEDWINDOW;

    // Raw FPS mouse delta
    float raw_mouse_dx = 0.0f;
    float raw_mouse_dy = 0.0f;

    // UI cursor & click/text events
    float cursor_x = 640.0f;
    float cursor_y = 360.0f;
    bool ui_lmb_clicked = false;
    bool ui_rmb_clicked = false;
    int ui_wheel_delta = 0;
    int ui_wheel_accum = 0;
    std::string ui_typed; // letters wait here: a menu takes one in every picture
    bool ui_backspace = false;
    bool ui_enter = false;
    bool ui_escape = false;
    int ui_step_x = 0, ui_step_y = 0, ui_tab = 0;

    input::Keys& keys = input::TheKeys();
};

WindowState g_win;

input::KeyGroup key_group(const PlayerHudState& hud) {
    if (hud.in_vehicle_idx < 0) return input::KeyGroup::Foot;
    if (sim::is_fixed_wing_kind(hud.in_vehicle_kind)) return input::KeyGroup::Jet;
    return sim::is_rotorcraft_kind(hud.in_vehicle_kind) ? input::KeyGroup::Heli : input::KeyGroup::Land;
}

render::TcEffects g_effects; // of the level that is loaded, silent on all but TC levels
render::HolidayDress g_holiday;
render::TcGunfire g_gunfire;  // flashes at their muzzles, empty cases
bool g_may_dress_up = true;   // false: pictures and measurements that did not ask for it
uint32_t g_chances = 0u;      // 1: pictures and measurements, where the level's fires and lamps do the same every time

void set_mouse_capture(HWND hwnd, bool capture) {
    capture = capture && g_win.window_active;
    if (g_win.mouse_captured == capture) return;
    g_win.mouse_captured = capture;
    if (capture) {
        RECT r{};
        GetClientRect(hwnd, &r);
        POINT tl{r.left, r.top};
        POINT br{r.right, r.bottom};
        ClientToScreen(hwnd, &tl);
        ClientToScreen(hwnd, &br);
        RECT clip{tl.x, tl.y, br.x, br.y};
        ClipCursor(&clip);
        while (ShowCursor(FALSE) >= 0) {}
    } else {
        ClipCursor(nullptr);
        while (ShowCursor(TRUE) < 0) {}
    }
}

// On the whole screen the picture has the size the player wants and is stretched. A window has that size itself.
void fit_picture() {
    const bool own = g_win.fullscreen && g_win.wanted_w > 0u && g_win.wanted_h > 0u && g_win.wanted_w <= g_win.client_w && g_win.wanted_h <= g_win.client_h;
    const uint32_t w = own ? g_win.wanted_w : g_win.client_w, h = own ? g_win.wanted_h : g_win.client_h;
    if (w == g_win.width && h == g_win.height) return;
    g_win.width = w;
    g_win.height = h;
    g_win.resized = true;
}

void size_window(HWND hwnd) {
    if (!g_win.fullscreen && g_win.wanted_w > 0u && g_win.wanted_h > 0u && (g_win.client_w != g_win.wanted_w || g_win.client_h != g_win.wanted_h)) {
        if (IsZoomed(hwnd)) ShowWindow(hwnd, SW_RESTORE);
        RECT rc{0, 0, static_cast<LONG>(g_win.wanted_w), static_cast<LONG>(g_win.wanted_h)};
        AdjustWindowRect(&rc, static_cast<DWORD>(GetWindowLongPtrA(hwnd, GWL_STYLE)), FALSE);
        SetWindowPos(hwnd, nullptr, 0, 0, rc.right - rc.left, rc.bottom - rc.top, SWP_NOMOVE | SWP_NOZORDER);
    }
    fit_picture();
}

void want_picture_size(HWND hwnd, uint32_t w, uint32_t h) {
    if (w == g_win.wanted_w && h == g_win.wanted_h) return;
    g_win.wanted_w = w;
    g_win.wanted_h = h;
    size_window(hwnd);
}

// What the screen the window is on can show
std::vector<std::array<uint16_t, 2>> screen_sizes_of(HWND hwnd) {
    std::vector<std::array<uint16_t, 2>> sizes;
    MONITORINFOEXA mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoA(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi)) return sizes;
    DEVMODEA mode{};
    mode.dmSize = sizeof(mode);
    for (DWORD k = 0; EnumDisplaySettingsA(mi.szDevice, k, &mode); ++k) {
        if (mode.dmPelsWidth < 1024u || mode.dmPelsHeight < 720u || mode.dmPelsWidth > 16384u || mode.dmPelsHeight > 16384u) continue;
        sizes.push_back({static_cast<uint16_t>(mode.dmPelsWidth), static_cast<uint16_t>(mode.dmPelsHeight)});
    }
    std::sort(sizes.begin(), sizes.end());
    sizes.erase(std::unique(sizes.begin(), sizes.end()), sizes.end());
    return sizes;
}

void set_fullscreen(HWND hwnd, bool want_fullscreen) {
    if (g_win.fullscreen == want_fullscreen) return;
    if (want_fullscreen) {
        g_win.windowed_style = static_cast<DWORD>(GetWindowLongPtrA(hwnd, GWL_STYLE));
        GetWindowRect(hwnd, &g_win.windowed_rect);

        HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{sizeof(mi)};
        GetMonitorInfoA(mon, &mi);

        SetWindowLongPtrA(hwnd, GWL_STYLE, WS_POPUP | WS_VISIBLE);
        SetWindowPos(
            hwnd, HWND_TOP,
            mi.rcMonitor.left, mi.rcMonitor.top,
            mi.rcMonitor.right - mi.rcMonitor.left,
            mi.rcMonitor.bottom - mi.rcMonitor.top,
            SWP_FRAMECHANGED | SWP_SHOWWINDOW);
        g_win.fullscreen = true;
    } else {
        SetWindowLongPtrA(hwnd, GWL_STYLE, g_win.windowed_style);
        SetWindowPos(
            hwnd, nullptr,
            g_win.windowed_rect.left, g_win.windowed_rect.top,
            g_win.windowed_rect.right - g_win.windowed_rect.left,
            g_win.windowed_rect.bottom - g_win.windowed_rect.top,
            SWP_FRAMECHANGED | SWP_NOZORDER | SWP_SHOWWINDOW);
        g_win.fullscreen = false;
    }
    size_window(hwnd);
}

// Windows has one code for both [Shift] keys, and so on; the rest of the message tells them apart
input::KeyCode key_of(WPARAM wParam, LPARAM lParam) {
    const bool right = (lParam & (1 << 24)) != 0;
    switch (wParam) {
        case VK_SHIFT: return ((lParam >> 16) & 0xFF) == 0x36 ? VK_RSHIFT : VK_LSHIFT;
        case VK_CONTROL: return right ? VK_RCONTROL : VK_LCONTROL;
        case VK_MENU: return right ? VK_RMENU : VK_LMENU;
        default: return static_cast<input::KeyCode>(wParam & 0xFFu);
    }
}

// The other way round: for keys and buttons of a mouse that the command line presses
void post_key(HWND hwnd, input::KeyCode key, bool down) {
    switch (key) {
        case VK_LBUTTON: PostMessageW(hwnd, down ? WM_LBUTTONDOWN : WM_LBUTTONUP, 0, 0); return;
        case VK_RBUTTON: PostMessageW(hwnd, down ? WM_RBUTTONDOWN : WM_RBUTTONUP, 0, 0); return;
        case VK_MBUTTON: PostMessageW(hwnd, down ? WM_MBUTTONDOWN : WM_MBUTTONUP, 0, 0); return;
        case VK_XBUTTON1:
        case VK_XBUTTON2: PostMessageW(hwnd, down ? WM_XBUTTONDOWN : WM_XBUTTONUP, MAKEWPARAM(0, key == VK_XBUTTON1 ? XBUTTON1 : XBUTTON2), 0); return;
        case input::kWheelUp:
        case input::kWheelDown: if (down) PostMessageW(hwnd, WM_MOUSEWHEEL, MAKEWPARAM(0, key == input::kWheelUp ? WHEEL_DELTA : -WHEEL_DELTA), 0); return;
        default: break;
    }
    const bool shift = key == VK_LSHIFT || key == VK_RSHIFT, control = key == VK_LCONTROL || key == VK_RCONTROL, alt = key == VK_LMENU || key == VK_RMENU;
    const UINT scan = MapVirtualKeyW(key, MAPVK_VK_TO_VSC_EX);
    const uint32_t rest = 1u | (scan & 0xFFu) << 16u | ((scan & 0xFF00u) != 0u ? 1u << 24u : 0u) | (down ? 0u : 0xC0000000u);
    PostMessageW(hwnd, alt ? (down ? WM_SYSKEYDOWN : WM_SYSKEYUP) : (down ? WM_KEYDOWN : WM_KEYUP),
                 shift ? VK_SHIFT : control ? VK_CONTROL : alt ? VK_MENU : key, static_cast<LPARAM>(rest));
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_CLOSE:
            ShowWindow(hwnd, SW_HIDE); // gone at once, while the program still finishes what it is at
            [[fallthrough]];
        case WM_DESTROY:
            g_win.running = false;
            set_mouse_capture(hwnd, false);
            PostQuitMessage(0);
            return 0;

        case WM_SIZE: {
            uint32_t w = LOWORD(lParam);
            uint32_t h = HIWORD(lParam);
            if (w > 0 && h > 0) {
                g_win.client_w = w;
                g_win.client_h = h;
                fit_picture();
            }
            return 0;
        }

        case WM_ACTIVATE:
            if (LOWORD(wParam) == WA_INACTIVE) {
                g_win.window_active = false;
                g_win.activate_changed = true;
                set_mouse_capture(hwnd, false);
                g_win.keys.ReleaseAll();
            } else {
                g_win.window_active = true;
                g_win.activate_changed = true;
            }
            return 0;

        case WM_MOUSEMOVE: {
            int mx = static_cast<short>(LOWORD(lParam));
            int my = static_cast<short>(HIWORD(lParam));
            g_win.cursor_x = static_cast<float>(mx) * static_cast<float>(g_win.width) / static_cast<float>(g_win.client_w);
            g_win.cursor_y = static_cast<float>(my) * static_cast<float>(g_win.height) / static_cast<float>(g_win.client_h);
            return 0;
        }

        case WM_MOUSEWHEEL: {
            // High-resolution wheels send fractions of a notch, so travel is summed; turning back starts afresh
            const int delta = static_cast<int>(GET_WHEEL_DELTA_WPARAM(wParam));
            if (g_win.mouse_captured && g_win.allow_fps_capture) {
                g_win.keys.Wheel(delta);
                return 0;
            }
            int& accum = g_win.ui_wheel_accum;
            if ((delta > 0) != (accum > 0)) accum = 0;
            accum += delta;
            g_win.ui_wheel_delta += accum / WHEEL_DELTA;
            accum %= WHEEL_DELTA;
            return 0;
        }

        case WM_LBUTTONDOWN:
            g_win.keys.Press(VK_LBUTTON);
            g_win.ui_lmb_clicked = true;
            if (g_win.allow_fps_capture && !g_win.mouse_captured) {
                set_mouse_capture(hwnd, true);
            }
            return 0;

        case WM_LBUTTONUP:
            g_win.keys.Release(VK_LBUTTON);
            return 0;

        case WM_RBUTTONDOWN:
            g_win.keys.Press(VK_RBUTTON);
            g_win.ui_rmb_clicked = true;
            return 0;

        case WM_RBUTTONUP:
            g_win.keys.Release(VK_RBUTTON);
            return 0;

        case WM_MBUTTONDOWN:
            g_win.keys.Press(VK_MBUTTON);
            return 0;

        case WM_MBUTTONUP:
            g_win.keys.Release(VK_MBUTTON);
            return 0;

        case WM_XBUTTONDOWN:
            g_win.keys.Press(GET_XBUTTON_WPARAM(wParam) == XBUTTON1 ? VK_XBUTTON1 : VK_XBUTTON2);
            return TRUE;

        case WM_XBUTTONUP:
            g_win.keys.Release(GET_XBUTTON_WPARAM(wParam) == XBUTTON1 ? VK_XBUTTON1 : VK_XBUTTON2);
            return TRUE; // or Windows makes a browser command of it

        case WM_CHAR: {
            if (!g_win.mouse_captured) {
                unsigned int ch = static_cast<unsigned int>(wParam);
                if (ch >= 32 && ch <= 126 && g_win.ui_typed.size() < 64u) g_win.ui_typed.push_back(static_cast<char>(ch));
            }
            return 0;
        }

        case WM_INPUT: {
            UINT size = 0;
            GetRawInputData(reinterpret_cast<HRAWINPUT>(lParam), RID_INPUT, nullptr, &size, sizeof(RAWINPUTHEADER));
            if (size > 0 && size <= 128) {
                BYTE buf[128];
                if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lParam), RID_INPUT, buf, &size, sizeof(RAWINPUTHEADER)) == size) {
                    const auto* raw = reinterpret_cast<const RAWINPUT*>(buf);
                    if (raw->header.dwType == RIM_TYPEMOUSE && g_win.mouse_captured) {
                        g_win.raw_mouse_dx += static_cast<float>(raw->data.mouse.lLastX);
                        g_win.raw_mouse_dy += static_cast<float>(raw->data.mouse.lLastY);
                    }
                }
            }
            return 0;
        }

        case WM_SYSKEYDOWN:
            if (wParam == VK_RETURN && (lParam & (1 << 29))) {
                set_fullscreen(hwnd, !g_win.fullscreen);
                return 0;
            }
            if (wParam == VK_F4 || !g_win.keys.WantsAlt()) break;
            [[fallthrough]];

        case WM_KEYDOWN: {
            const uint32_t vk = static_cast<uint32_t>(wParam) & 0xFFu;
            const bool repeat = (lParam & (1 << 30)) != 0;
            g_win.keys.Press(key_of(wParam, lParam), repeat);

            if (vk == VK_BACK) {
                g_win.ui_backspace = true;
            }
            // A held arrow key goes on through a list
            if (vk == VK_LEFT || vk == VK_RIGHT) g_win.ui_step_x = vk == VK_RIGHT ? 1 : -1;
            if (vk == VK_UP || vk == VK_DOWN) g_win.ui_step_y = vk == VK_DOWN ? 1 : -1;
            if (vk == VK_TAB && !repeat) g_win.ui_tab = GetKeyState(VK_SHIFT) < 0 ? -1 : 1;
            if (!repeat && vk == VK_ESCAPE) g_win.ui_escape = true;
            if (!repeat && vk == VK_RETURN) g_win.ui_enter = true;
            return 0;
        }

        case WM_KEYUP:
            g_win.keys.Release(key_of(wParam, lParam));
            return 0;

        case WM_SYSKEYUP:
            g_win.keys.Release(key_of(wParam, lParam));
            if (g_win.keys.WantsAlt()) return 0; // or the window menu opens
            break;

        case WM_SYSCHAR:
            if (g_win.keys.WantsAlt()) return 0;
            break;

        default:
            break;
    }
    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

std::string to_lower_str(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

void parse_host_port(const std::string& addr, std::string& out_ip, uint16_t& out_port) {
    auto colon = addr.rfind(':');
    if (colon != std::string::npos && colon + 1 < addr.size()) {
        out_ip = addr.substr(0, colon);
        unsigned long p = std::strtoul(addr.substr(colon + 1).c_str(), nullptr, 10);
        if (p > 0 && p <= 65535) out_port = static_cast<uint16_t>(p);
    } else if (!addr.empty()) {
        out_ip = addr;
    }
}

void print_usage() {
    std::printf(
        TURNCOAT_PRODUCT_NAME " v2 - open-source 64-bit C++20 + DX11/DX12 war engine (4,000+ soldiers)\n"
        "  " TURNCOAT_DISCLAIMER "\n"
        "Usage: turncoat.exe [options]\n"
        "  --map <name>           Map name, for example MP_Subway, XP2_Skybar or Strike_at_Karkand (default: the last one played)\n"
        "  --mod <name>           Mod name (default: AIX2; also tc2, TC)\n"
        "  --mode <mode>          Game mode: conquest | domination | rush | squadrush | tdm | sdm | gunmaster | coop | horde\n"
        "  --bots <N>             Initial soldier count (default: 4000, max: 10000)\n"
        "  --ratio <10..90>       Team 1 percentage (default: 50; horde uses 10)\n"
        "  --threads <N>          Simulation worker threads (default: 32)\n"
        "  --game-root <path>     Folder of your Turncoat (default: [Paths] tc2_root in turncoat.ini, or looked for)\n"
        "  --tc-root <path>      Folder of your Turncoat (default: [Paths] tc_root in turncoat.ini, or looked for)\n"
        "                         Both games are required. Without one of them the program ends with exit code 20.\n"
        "  --width <W>            Window width (default: 1920)\n"
        "  --height <H>           Window height (default: 1080)\n"
        "  --ui-scale <0.75..2.0> Override UI scale factor (default: 1.0 / Auto)\n"
        "  --quickplay            Skip menus and deploy immediately into combat\n"
        "  --auto-deploy          Alias for --quickplay\n"
        "  --screen <name>        Start on screen: mainmenu | setup | browser | options | deploy | playing\n"
        "  --kit <name>           Initial kit: assault | support | antitank | sniper | medic\n"
        "  --team <1|2>           Side to start on (default: 1)\n"
        "  --primary <name>       Loadout to start with, by the names of [Loadouts] / [LoadoutsTC] in turncoat.ini;\n"
        "  --optic, --slot2, --slot3, --sidearm, --gadget1, --gadget2, --spec <name>  the same for the rest of it\n"
        "  --camo <0|1|2>         TC maps: which of its patterns the main gun is painted with (0 = none)\n"
        "  --knife <knife|acb90>  TC maps: which of its two knives\n"
        "  --join <ip[:port]>     Connect directly to a running turncoat_server.exe\n"
        "  --server-args <args>   More arguments for a server that is started from the menu\n"
        "  --freecam              Start in 6-DOF Free-Cam mode\n"
        "  --camera-preset <N>    Initial camera preset (0=FPS, 1=Battle Overlook, 2=StealthHeli Assault, 3=Metro, 10..15=Wave B.3, 16..22=Metro Audit)\n"
        "  --camera-pos <x,y,z>   Override fixed camera eye position in world LH coordinates\n"
        "  --camera-look <x,y,z>  Override fixed camera look-at target in world LH coordinates\n"
        "  --breach-barricades    Fire M320/rifle shots at framed entry wooden boards before capture\n"
        "  --d3d12-debug          Enable D3D12 Debug Layer validation and fail on any debug error\n"
        "  --screenshot <path>    Render --frames frames, save BMP/PNG screenshot, and exit\n"
        "  --frames <N>           Frames to simulate before screenshot (default: 60)\n"
        "  --tour <file>          One picture per line \"name x,y,z lx,ly,lz\" of the file (--tour-out <folder>, --tour-settle <frames>,\n"
        "                         --tour-burst <pictures in a row>, --tour-step <cm forward between them>)\n"
        "  --screenshot2 <path>   Optional second screenshot after switching to --camera-preset2\n"
        "  --camera-preset2 <N>   Camera preset for --screenshot2 (default: 1)\n"
        "  --loading-shot <path>  Picture of the loading screen, taken when a level is half loaded\n"
        "  --test-sprint6 <mode>  Deterministic Sprint 6 capture helper: arty | commo | horde\n"
        "  --test-sprint7 <mode>  Deterministic Sprint 7 flight capture helper: jet | heli\n"
        "  --test-sprint8 <mode>  Deterministic Sprint 8 dynamic stick & reticle capture: jet | heli\n"
        "  --weather <preset>     Weather/Time-of-Day: noon | sunset | storm | night\n"
        "  --test-sprint9 <mode>  Deterministic Sprint 9 visual capture: sunset | night | scope\n"
        "  --test-sprint10 <mode> Deterministic Sprint 10 capture: chute | bomb\n"
        "  --test-sprint12 <mode> Deterministic Sprint 12 capture: a10 | spoof\n"
        "  --test-sprint13 <mode> Deterministic Sprint 13 capture: cockpit | flir | tv\n"
        "  --test-sprint14 <mode> Deterministic Sprint 14 capture: deck\n"
        "  --test-sprint15 <mode> Deterministic Sprint 15 capture: clouds | water\n"
        "  --test-sprint16 <mode> Deterministic Sprint 16 capture: destruct\n"
        "  --test-sprint17 <mode> Deterministic Sprint 17 capture: showcase\n"
        "  --test-sprint18 <mode> Deterministic Sprint 18 audit capture: vehicles | doorway | tactical\n"
        "  --test-sprint20 <mode> Deterministic Sprint 20 capture: airassault\n"
        "  --test-sprint21 <mode> Deterministic Sprint 21 capture: dogfight\n"
        "  --test-sprint22 <mode> Deterministic Sprint 22 capture: inspector\n"
        "  --test-sprint23 <mode> Deterministic Sprint 23 capture: weapons_at | weapons_rifle | water_swim\n"
        "  --test-sprint24 <mode> Deterministic Sprint 24 capture: stances | highready | combat\n"
        "  --test-sprint25 <mode> Deterministic Sprint 25 1P ADS capture: m4_ads | at_ads | m249_ads | m16_ads | m4_shoulder\n"
        "  --test-sprint26 <mode> Deterministic Sprint 26 capture: pinpoint_m4 | pinpoint_at | pinpoint_m249 | player_hit_feel\n"
        "  --test-sprint27 <mode> Deterministic Sprint 27 capture: tc_kill | tc_death_lowhp | carrier_spawn | bridge_and_humvee\n"
        "  --test-sprint28 <mode> Deterministic Sprint 28 capture: tracers_impacts | sniper_trace | carrier_stairs\n"
        "  --test-sprint29 <mode> Deterministic Sprint 29 capture: killcam_3p | bullet_decals_blood | ads_flash | carrier_ladder | corner_crater\n"
        "  --test-sprint30 <mode> Deterministic Sprint 30 capture: showcase | cockpit_alarm\n"
        "  --vehicles <state[:n]> All vehicles of the map in a row: fresh | hurt | disabled | critical | parts | wreck | kill | fall; :n looks at one, :n: does it to that one only;\n"
        "                         a + after the state adds every other kind the level has read, a - turns them round\n"
        "  --test-sprint31 <mode> Deterministic Sprint 31 capture: destruction\n"
        "  --test-sprint32 <mode> Deterministic Sprint 32 capture: hd\n"
        "  --test-sprint33 <mode> Deterministic Sprint 33 capture: nature\n"
        "  --test-sprint34 <mode> Deterministic Sprint 34 capture: day_destruction | sunset_fire_war\n"
        "  --test-sprint35 <mode> Deterministic Sprint 35 capture: sunset_toned | stealth_heli_dash | stealth_heli_virtual_hud | stealth_heli_follow\n"
        "  --test-e2e <preset>    Deterministic E2E preset: b2k_road_vista | aircraft_walkaround_interior |\n"
        "                         aircraft_pylons | laser_hipfire | laser_ads | laser_sprint | pistol_sprint |\n"
        "                         destruction_pre | destruction_post | reload_ads_align | engineer_kit_slots |\n"
        "                         scope_10x_lod | recoil_fire\n"
        "  --freecam              Start in free camera mode\n"
        "  --scoreboard           Keep tactical scoreboard overlay open (useful with --screenshot)\n"
        "  --chat-demo            Seed sample [ALL]/[TEAM]/[SQUAD] chat lines (useful with --screenshot)\n"
        "  --hud-demo <scene>     TC maps: show a HUD or menu scene with made-up data: play | capture | rush |\n"
        "                         down | revive | killcard | deploy | customize | squad | scoreboard | roundend |\n"
        "                         (roundend:winner|board|progress|tabs,lost|draw,rush|squadrush|tdm|sdm|domination|gunmaster,new|full|much|server,names)\n"
        "                         preround | outofbounds | ribbons | rose | chat | map | vehicle | pause | options | calls\n"
        "  --career <file>        TC maps: keep points, awards and dog tags in this file, not in the player's own\n"
        "  --player-name <tag>    Your name, up to 16 letters, digits, - and _ (default: player_name in turncoat.ini);\n"
        "                         [ABC]Name brings a clan tag as well\n"
        "  --quick-respawn <0|1>  TC maps: back 3 seconds after giving up, or 15 after going down as in TC\n"
        "  --overrule-bots <0|1>  TC maps: the spy's place is yours once the bot that has it falls\n"
        "  --knife-checks <n>     TC maps: one bot in n fires at its own people with a knife to find spies, 0 = none\n"
        "  --power-cuts <s>       TC maps: a hall whose power was cut has it back after s seconds, 9999 = not by itself, 0 = nobody can cut it\n"
        "  --preset <name>        TC maps: normal | hardcore | infantry, as on TC's servers\n"
        "  --vars.<name> <value>  TC maps: one of TC's settings on top of that: friendlyFire, soldierHealth, killCam, ...\n"
        "  --holiday <off|auto|on> Christmas hats, bows, snow and jokes: never, 24 to 26 December, always (off in runs with --frames or --do)\n"
        "  --bench                Run --frames frames and print RenderPerfStats, ANT & Avg/1%%-low FPS telemetry\n"
        "  --scope-immediate      Engage ADS / 8x-10x sniper scope zoom immediately from frame 0\n"
        "  --capture-wav <path>   Capture mixed PCM16 stereo audio over --frames to WAV\n"
        "  --sound-demo <part>    Operation Metro: play test sounds: all | own | guns | impacts | flybys | explosions |\n"
        "                         breaking | steps | grenade | voices_us | voices_ru | announcer | rush | interface | hearing | music\n"
        "  --sound-log <path>     Operation Metro: list every TC recording that is played in a text file\n"
        "  --no-audio             Disable XAudio2 sound engine\n"
        "  --dx12 / --dx11        Select DirectX 12 Ultimate (DXR 1.1) or DirectX 11 renderer\n"
    );
}

// --primary, --optic ...: after the loadouts of the .ini file and before the player deploys.
void apply_cli_loadout(const AppConfig& cfg, DeployRequest& req) {
    if (cfg.cli_loadout.empty()) return;
    const bool tc = req.loadout.tc_rules;
    for (const auto& [field, value] : cfg.cli_loadout) {
        if (field == "primary" && !cfg.cli_kit) { // a kit that has the gun
            const PrimaryWeaponId gun = ParsePrimaryWeaponIdIni(value);
            for (uint8_t k = 0u; k < static_cast<uint8_t>(KitId::Count) && (TcPrimary(gun).classes & KitClassBit(req.kit)) == 0u; ++k) {
                if ((TcPrimary(gun).classes & KitClassBit(static_cast<KitId>(k))) != 0u) req.kit = static_cast<KitId>(k);
            }
        }
        if (!set_loadout_field(req.kit, tc, field, value, req.loadout.for_kit(req.kit))) {
            std::fprintf(stderr, "[Turncoat] WARN: '%s' is not known or not allowed as %s here\n", value.c_str(), field.c_str());
        }
    }
    req.primary_weapon_id = static_cast<uint8_t>(req.loadout.for_kit(req.kit).primary_weapon_id);
}

AppConfig parse_args(int argc, char** argv) {
    AppConfig cfg;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        auto next_str = [&](std::string& dst) {
            if (i + 1 < argc) dst = argv[++i];
        };
        auto next_u32 = [&](uint32_t& dst) {
            if (i + 1 < argc) dst = static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 10));
        };
        auto next_i32 = [&](int32_t& dst) {
            if (i + 1 < argc) dst = static_cast<int32_t>(std::strtol(argv[++i], nullptr, 10));
        };

        const auto loadout_field = [&]() -> const char* {
            static constexpr const char* kNames[][2] = {
                { "--primary", "primary" }, { "--optic", "optic" }, { "--slot2", "underbarrel" }, { "--slot3", "barrel" }, { "--camo", "guncamo" }, { "--uniform", "camo" },
                { "--sidearm", "sidearm" }, { "--gadget1", "gadget1" }, { "--gadget2", "gadget2" }, { "--spec", "specialization" }, { "--knife", "knife" } };
            for (const auto& n : kNames) if (arg == n[0]) return n[1];
            return nullptr;
        }();
        if (loadout_field) {
            std::string v;
            next_str(v);
            cfg.cli_loadout.emplace_back(loadout_field, v);
        }
        else if (arg == "--team") next_u32(cfg.initial_team);
        else if (arg == "--no-hud") cfg.no_hud = true;
        else if (arg == "--gallery") next_str(cfg.gallery);
        else if (arg == "--do") { std::string v; next_str(v); cfg.scripted_input.Parse(v); }
        else if (arg == "--do-file") next_str(cfg.scripted_input.file);
        else if (arg == "--map") { next_str(cfg.map_name); cfg.cli_map = true; }
        else if (arg == "--mod") { next_str(cfg.mod_name); cfg.cli_mod = true; }
        else if (arg == "--game-root") next_str(cfg.game_root);
        else if (arg == "--tc-root") next_str(cfg.tc_root);
        else if (arg == "--bots") { next_u32(cfg.bot_count); cfg.cli_bots = true; }
        else if (arg == "--tc-rules") { next_u32(cfg.all_tc_rules); cfg.cli_all_tc_rules = true; }
        else if (arg == "--ratio") { next_u32(cfg.team1_ratio_pct); cfg.cli_ratio = true; }
        else if (arg == "--threads") { next_u32(cfg.thread_count); cfg.cli_threads = true; }
        else if (arg == "--width") next_u32(cfg.width);
        else if (arg == "--height") next_u32(cfg.height);
        else if (arg == "--ui-scale") {
            std::string us;
            next_str(us);
            if (!us.empty()) {
                cfg.ui_scale = ClampUserUiScale(std::strtof(us.c_str(), nullptr));
                cfg.cli_ui_scale = true;
            }
        }
        else if (arg == "--frames") { next_u32(cfg.capture_frames); cfg.cli_frames = true; }
        else if (arg == "--screenshot") next_str(cfg.screenshot_path);
        else if (arg == "--screenshot2") next_str(cfg.screenshot2_path);
        else if (arg == "--loading-shot") next_str(cfg.loading_shot_path);
        else if (arg == "--tour") next_str(cfg.tour_path);
        else if (arg == "--tour-out") next_str(cfg.tour_out);
        else if (arg == "--tour-settle") next_u32(cfg.tour_settle);
        else if (arg == "--tour-burst") next_u32(cfg.tour_burst);
        else if (arg == "--tour-step") { std::string v; next_str(v); cfg.tour_step = std::strtof(v.c_str(), nullptr); }
        else if (arg == "--camera-preset") next_i32(cfg.camera_preset);
        else if (arg == "--camera-preset2") next_i32(cfg.camera_preset2);
        else if (arg == "--camera-pos") {
            std::string s;
            next_str(s);
            float vx = 0.0f, vy = 0.0f, vz = 0.0f;
            if (std::sscanf(s.c_str(), "%f,%f,%f", &vx, &vy, &vz) == 3) {
                cfg.camera_pos_override = {vx, vy, vz};
                cfg.has_camera_pos = true;
            } else {
                std::fprintf(stderr, "[Turncoat] WARN: Invalid --camera-pos '%s' (expected x,y,z)\n", s.c_str());
            }
        } else if (arg == "--camera-look") {
            std::string s;
            next_str(s);
            float vx = 0.0f, vy = 0.0f, vz = 0.0f;
            if (std::sscanf(s.c_str(), "%f,%f,%f", &vx, &vy, &vz) == 3) {
                cfg.camera_look_override = {vx, vy, vz};
                cfg.has_camera_look = true;
            } else {
                std::fprintf(stderr, "[Turncoat] WARN: Invalid --camera-look '%s' (expected x,y,z)\n", s.c_str());
            }
        } else if (arg == "--breach-barricades") {
            if (i + 1 < argc && argv[i + 1][0] != '-') {
                std::string v = to_lower_str(argv[++i]);
                cfg.breach_barricades = (v != "0" && v != "false" && v != "off");
            } else {
                cfg.breach_barricades = true;
            }
        } else if (arg == "--d3d12-debug") {
            cfg.d3d12_debug = true;
        }
        else if (arg == "--freecam") cfg.start_freecam = true;
        else if (arg == "--scoreboard") cfg.cli_scoreboard = true;
        else if (arg == "--career") next_str(cfg.career_file);
        else if (arg == "--player-name") next_str(cfg.player_name);
        else if (arg == "--holiday") next_str(cfg.holiday);
        else if (arg == "--quick-respawn" || arg == "--overrule-bots" || arg == "--knife-checks" || arg == "--power-cuts" || arg == "--bots-iq") {
            std::string v;
            next_str(v);
            if (!v.empty()) (arg == "--quick-respawn" ? cfg.quick_respawn : arg == "--overrule-bots" ? cfg.overrule_bots : arg == "--knife-checks" ? cfg.knife_checks : arg == "--bots-iq" ? cfg.bots_iq : cfg.power_cuts) = std::clamp(std::atoi(v.c_str()), 0, 10000);
        }
        else if (TcRuleArgs::Is(arg)) {
            std::string v;
            next_str(v);
            if (!cfg.tc_rules.Read(arg, v)) std::fprintf(stderr, "[Turncoat] %s %s: not known, ignored\n", arg.c_str(), v.c_str());
        }
        else if (arg == "--chat-demo") cfg.chat_demo = true;
        else if (arg == "--hud-demo") {
            std::string scene;
            next_str(scene);
            if (!app::ParseTcDemoScene(to_lower_str(scene), cfg.hud_demo)) {
                std::fprintf(stderr, "[Turncoat] --hud-demo: unknown scene '%s' (%s)\n", scene.c_str(), app::TcDemoSceneNames());
                std::exit(1);
            }
            cfg.initial_screen = app::TcDemoScreen(cfg.hud_demo);
            cfg.quickplay = cfg.initial_screen == AppScreen::Playing;
            if (cfg.hud_demo == app::TcDemoScene::Rush) { cfg.mode = GameMode::Rush; cfg.cli_mode = true; }
            cfg.screen_explicit = true;
        }
        else if (arg == "--hud-demo-clicks") {
            std::string steps;
            next_str(steps);
            cfg.hud_demo_clicks.Parse(steps);
        }
        else if (arg == "--no-audio") cfg.enable_audio = false;
        else if (arg == "--dx12") cfg.use_dx12 = true;
        else if (arg == "--dx11") cfg.use_dx12 = false;
        else if (arg == "--quickplay" || arg == "--auto-deploy") {
            cfg.quickplay = true;
            cfg.initial_screen = AppScreen::Playing;
            cfg.screen_explicit = true;
        } else if (arg == "--join") {
            next_str(cfg.join_addr);
        } else if (arg == "--server-args") {
            next_str(cfg.server_args);
        } else if (arg == "--mode") {
            std::string m;
            next_str(m);
            cfg.cli_mode = true;
            cfg.mode = GameMode::Conquest;
            GameModeFromText(m, cfg.mode);
            if (cfg.mode == GameMode::ZombieHorde && !cfg.cli_ratio) cfg.team1_ratio_pct = 10;
        } else if (arg == "--test-sprint6") {
            next_str(cfg.test_sprint6);
            cfg.test_sprint6 = to_lower_str(cfg.test_sprint6);
            cfg.initial_screen = AppScreen::Playing;
            cfg.screen_explicit = true;
            cfg.quickplay = true;
            if (cfg.test_sprint6 == "horde") {
                cfg.mode = GameMode::ZombieHorde;
                cfg.cli_mode = true;
                if (!cfg.cli_ratio) cfg.team1_ratio_pct = 10;
            }
        } else if (arg == "--test-sprint7") {
            next_str(cfg.test_sprint7);
            cfg.test_sprint7 = to_lower_str(cfg.test_sprint7);
            cfg.initial_screen = AppScreen::Playing;
            cfg.screen_explicit = true;
            cfg.quickplay = true;
        } else if (arg == "--test-sprint8") {
            next_str(cfg.test_sprint8);
            cfg.test_sprint8 = to_lower_str(cfg.test_sprint8);
            cfg.initial_screen = AppScreen::Playing;
            cfg.screen_explicit = true;
            cfg.quickplay = true;
        } else if (arg == "--weather") {
            std::string w;
            next_str(w);
            w = to_lower_str(w);
            cfg.cli_weather = true;
            if (w == "sunset" || w == "golden" || w == "1") {
                cfg.weather = WeatherPreset::GoldenSunset;
            } else if (w == "storm" || w == "overcast" || w == "2") {
                cfg.weather = WeatherPreset::OvercastStorm;
            } else if (w == "night" || w == "nvg" || w == "3") {
                cfg.weather = WeatherPreset::NightNvgOps;
            } else {
                cfg.weather = WeatherPreset::TropicalNoon;
            }
        } else if (arg == "--test-sprint9") {
            next_str(cfg.test_sprint9);
            cfg.test_sprint9 = to_lower_str(cfg.test_sprint9);
            cfg.initial_screen = AppScreen::Playing;
            cfg.screen_explicit = true;
            cfg.quickplay = true;
            if (cfg.test_sprint9 == "sunset") {
                cfg.weather = WeatherPreset::GoldenSunset;
                cfg.cli_weather = true;
            } else if (cfg.test_sprint9 == "night") {
                cfg.weather = WeatherPreset::NightNvgOps;
                cfg.cli_weather = true;
            } else if (cfg.test_sprint9 == "storm") {
                cfg.weather = WeatherPreset::OvercastStorm;
                cfg.cli_weather = true;
            } else if (cfg.test_sprint9 == "scope") {
                cfg.initial_kit = KitId::Sniper;
            }
        } else if (arg == "--test-sprint10") {
            next_str(cfg.test_sprint10);
            cfg.test_sprint10 = to_lower_str(cfg.test_sprint10);
            cfg.initial_screen = AppScreen::Playing;
            cfg.screen_explicit = true;
            cfg.quickplay = true;
        } else if (arg == "--test-sprint12") {
            next_str(cfg.test_sprint12);
            cfg.test_sprint12 = to_lower_str(cfg.test_sprint12);
            cfg.initial_screen = AppScreen::Playing;
            cfg.screen_explicit = true;
            cfg.quickplay = true;
        } else if (arg == "--test-sprint13") {
            next_str(cfg.test_sprint13);
            cfg.test_sprint13 = to_lower_str(cfg.test_sprint13);
            cfg.initial_screen = AppScreen::Playing;
            cfg.screen_explicit = true;
            cfg.quickplay = true;
        } else if (arg == "--test-sprint14") {
            next_str(cfg.test_sprint14);
            cfg.test_sprint14 = to_lower_str(cfg.test_sprint14);
            cfg.initial_screen = AppScreen::Playing;
            cfg.screen_explicit = true;
            cfg.quickplay = true;
        } else if (arg == "--test-sprint15") {
            next_str(cfg.test_sprint15);
            cfg.test_sprint15 = to_lower_str(cfg.test_sprint15);
            cfg.initial_screen = AppScreen::Playing;
            cfg.screen_explicit = true;
            cfg.quickplay = true;
            if (!cfg.cli_frames) cfg.capture_frames = 55;
        } else if (arg == "--test-sprint16") {
            next_str(cfg.test_sprint16);
            cfg.test_sprint16 = to_lower_str(cfg.test_sprint16);
            cfg.initial_screen = AppScreen::Playing;
            cfg.screen_explicit = true;
            cfg.quickplay = true;
            if (!cfg.cli_frames) cfg.capture_frames = 55;
        } else if (arg == "--test-sprint17") {
            next_str(cfg.test_sprint17);
            cfg.test_sprint17 = to_lower_str(cfg.test_sprint17);
            cfg.initial_screen = AppScreen::Playing;
            cfg.screen_explicit = true;
            cfg.quickplay = true;
            if (!cfg.cli_frames) cfg.capture_frames = 55;
        } else if (arg == "--test-sprint18") {
            next_str(cfg.test_sprint18);
            cfg.test_sprint18 = to_lower_str(cfg.test_sprint18);
            cfg.initial_screen = AppScreen::Playing;
            cfg.screen_explicit = true;
            cfg.quickplay = true;
            if (!cfg.cli_frames) cfg.capture_frames = (cfg.test_sprint18 == "tactical") ? 90 : 45;
        } else if (arg == "--test-sprint20") {
            next_str(cfg.test_sprint20);
            cfg.test_sprint20 = to_lower_str(cfg.test_sprint20);
            cfg.initial_screen = AppScreen::Playing;
            cfg.screen_explicit = true;
            cfg.quickplay = true;
            if (!cfg.cli_frames) cfg.capture_frames = 65;
        } else if (arg == "--test-sprint21") {
            next_str(cfg.test_sprint21);
            cfg.test_sprint21 = to_lower_str(cfg.test_sprint21);
            cfg.initial_screen = AppScreen::Playing;
            cfg.screen_explicit = true;
            cfg.quickplay = true;
            if (!cfg.cli_frames) cfg.capture_frames = 65;
        } else if (arg == "--test-sprint22") {
            next_str(cfg.test_sprint22);
            cfg.test_sprint22 = to_lower_str(cfg.test_sprint22);
            cfg.initial_screen = AppScreen::Playing;
            cfg.screen_explicit = true;
            cfg.quickplay = true;
            if (!cfg.cli_frames) cfg.capture_frames = 70;
        } else if (arg == "--test-sprint23") {
            next_str(cfg.test_sprint23);
            cfg.test_sprint23 = to_lower_str(cfg.test_sprint23);
            cfg.initial_screen = AppScreen::Playing;
            cfg.screen_explicit = true;
            cfg.quickplay = true;
            if (!cfg.cli_frames) cfg.capture_frames = 35;
        } else if (arg == "--test-sprint24") {
            next_str(cfg.test_sprint24);
            cfg.test_sprint24 = to_lower_str(cfg.test_sprint24);
            cfg.initial_screen = AppScreen::Playing;
            cfg.screen_explicit = true;
            cfg.quickplay = true;
            if (!cfg.cli_frames) cfg.capture_frames = 35;
        } else if (arg == "--test-sprint25") {
            next_str(cfg.test_sprint25);
            cfg.test_sprint25 = to_lower_str(cfg.test_sprint25);
            cfg.initial_screen = AppScreen::Playing;
            cfg.screen_explicit = true;
            cfg.quickplay = true;
            if (!cfg.cli_frames) cfg.capture_frames = 25;
        } else if (arg == "--test-sprint26") {
            next_str(cfg.test_sprint26);
            cfg.test_sprint26 = to_lower_str(cfg.test_sprint26);
            cfg.initial_screen = AppScreen::Playing;
            cfg.screen_explicit = true;
            cfg.quickplay = true;
            if (!cfg.cli_frames) cfg.capture_frames = 25;
        } else if (arg == "--test-sprint27") {
            next_str(cfg.test_sprint27);
            cfg.test_sprint27 = to_lower_str(cfg.test_sprint27);
            cfg.initial_screen = AppScreen::Playing;
            cfg.screen_explicit = true;
            cfg.quickplay = true;
            if (!cfg.cli_frames) cfg.capture_frames = 30;
        } else if (arg == "--test-sprint28") {
            next_str(cfg.test_sprint28);
            cfg.test_sprint28 = to_lower_str(cfg.test_sprint28);
            cfg.initial_screen = AppScreen::Playing;
            cfg.screen_explicit = true;
            cfg.quickplay = true;
            if (!cfg.cli_frames) cfg.capture_frames = 30;
        } else if (arg == "--test-sprint29") {
            next_str(cfg.test_sprint29);
            cfg.test_sprint29 = to_lower_str(cfg.test_sprint29);
            cfg.initial_screen = AppScreen::Playing;
            cfg.screen_explicit = true;
            cfg.quickplay = true;
            if (!cfg.cli_frames) cfg.capture_frames = 30;
        } else if (arg == "--vehicles") {
            next_str(cfg.vehicle_yard);
            cfg.initial_screen = AppScreen::Playing;
            cfg.screen_explicit = true;
            cfg.quickplay = true;
        } else if (arg == "--test-sprint30") {
            next_str(cfg.test_sprint30);
            cfg.test_sprint30 = to_lower_str(cfg.test_sprint30);
            cfg.initial_screen = AppScreen::Playing;
            cfg.screen_explicit = true;
            cfg.quickplay = true;
            if (!cfg.cli_frames) cfg.capture_frames = 35;
        } else if (arg == "--test-sprint31") {
            next_str(cfg.test_sprint31);
            cfg.test_sprint31 = to_lower_str(cfg.test_sprint31);
            cfg.initial_screen = AppScreen::Playing;
            cfg.screen_explicit = true;
            cfg.quickplay = true;
            if (!cfg.cli_frames) cfg.capture_frames = 30;
        } else if (arg == "--test-sprint32") {
            next_str(cfg.test_sprint32);
            cfg.test_sprint32 = to_lower_str(cfg.test_sprint32);
            cfg.initial_screen = AppScreen::Playing;
            cfg.screen_explicit = true;
            cfg.quickplay = true;
            if (!cfg.cli_frames) cfg.capture_frames = 30;
        } else if (arg == "--test-sprint33") {
            next_str(cfg.test_sprint33);
            cfg.test_sprint33 = to_lower_str(cfg.test_sprint33);
            cfg.initial_screen = AppScreen::Playing;
            cfg.screen_explicit = true;
            cfg.quickplay = true;
            if (!cfg.cli_frames) cfg.capture_frames = 30;
        } else if (arg == "--test-sprint34") {
            next_str(cfg.test_sprint34);
            cfg.test_sprint34 = to_lower_str(cfg.test_sprint34);
            cfg.initial_screen = AppScreen::Playing;
            cfg.screen_explicit = true;
            cfg.quickplay = true;
            if (!cfg.cli_frames) cfg.capture_frames = 35;
            if (!cfg.cli_weather) {
                if (cfg.test_sprint34 == "sunset_fire_war") {
                    cfg.weather = WeatherPreset::GoldenSunset;
                    cfg.cli_weather = true;
                } else if (cfg.test_sprint34 == "day_destruction") {
                    cfg.weather = WeatherPreset::TropicalNoon;
                    cfg.cli_weather = true;
                }
            }
        } else if (arg == "--test-sprint35") {
            next_str(cfg.test_sprint35);
            cfg.test_sprint35 = to_lower_str(cfg.test_sprint35);
            cfg.initial_screen = AppScreen::Playing;
            cfg.screen_explicit = true;
            cfg.quickplay = true;
            if (!cfg.cli_frames) cfg.capture_frames = 28;
            if (!cfg.cli_weather) {
                if (cfg.test_sprint35 == "sunset_toned") {
                    cfg.weather = WeatherPreset::GoldenSunset;
                    cfg.cli_weather = true;
                } else {
                    cfg.weather = WeatherPreset::TropicalNoon;
                    cfg.cli_weather = true;
                }
            }
        } else if (arg == "--test-e2e") {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "[Turncoat] ERROR: --test-e2e requires a preset name.\n");
                std::exit(1);
            }
            const std::string preset = to_lower_str(argv[++i]);
            const bool valid_preset =
                (preset == "b2k_road_vista" ||
                 preset == "aircraft_walkaround_interior" ||
                 preset == "aircraft_pylons" ||
                 preset == "laser_hipfire" ||
                 preset == "laser_ads" ||
                 preset == "laser_sprint" ||
                 preset == "pistol_sprint" ||
                 preset == "destruction_pre" ||
                 preset == "destruction_post" ||
                 preset == "reload_ads_align" ||
                 preset == "engineer_kit_slots" ||
                 preset == "scope_10x_lod" ||
                 preset == "recoil_fire");
            if (!valid_preset) {
                std::fprintf(
                    stderr,
                    "[Turncoat] ERROR: Unknown --test-e2e preset '%s'. Expected one of: "
                    "b2k_road_vista | aircraft_walkaround_interior | aircraft_pylons | "
                    "laser_hipfire | laser_ads | laser_sprint | pistol_sprint | destruction_pre | destruction_post | "
                    "reload_ads_align | engineer_kit_slots | scope_10x_lod | recoil_fire\n",
                    preset.c_str());
                std::exit(1);
            }
            cfg.test_e2e = preset;
            cfg.initial_screen = AppScreen::Playing;
            cfg.screen_explicit = true;
            cfg.quickplay = true;
            if (preset == "engineer_kit_slots" && !cfg.cli_kit) {
                cfg.initial_kit = KitId::AntiTank;
            } else if (preset == "scope_10x_lod") {
                if (!cfg.cli_kit) cfg.initial_kit = KitId::Sniper;
                cfg.scope_immediate = true;
            } else if ((preset == "reload_ads_align" || preset == "recoil_fire") && !cfg.cli_kit) {
                cfg.initial_kit = KitId::Assault;
            }
            if (!cfg.cli_frames) {
                if (preset == "reload_ads_align") cfg.capture_frames = 190u;
                else if (preset == "pistol_sprint" || preset == "scope_10x_lod") cfg.capture_frames = 45u;
                else cfg.capture_frames = 35u;
            }
        } else if (arg == "--bench") {
            cfg.bench = true;
            if (!cfg.screen_explicit) {
                cfg.initial_screen = AppScreen::Playing;
                cfg.quickplay = true;
            }
            if (!cfg.cli_frames) cfg.capture_frames = 120u;
        } else if (arg == "--scope-immediate") {
            cfg.scope_immediate = true;
            if (!cfg.cli_kit) cfg.initial_kit = KitId::Sniper;
        } else if (arg == "--capture-wav") {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "[Turncoat] ERROR: --capture-wav requires an output WAV path.\n");
                std::exit(1);
            }
            cfg.capture_wav_path = argv[++i];
            if (cfg.capture_wav_path.empty()) {
                std::fprintf(stderr, "[Turncoat] ERROR: --capture-wav path must not be empty.\n");
                std::exit(1);
            }
        } else if (arg == "--sound-demo") {
            next_str(cfg.sound_demo);
        } else if (arg == "--sound-log") {
            next_str(cfg.sound_log);
        } else if (arg == "--spy") {
            cfg.initial_spy = true;
        } else if (arg == "--kit") {
            std::string k;
            next_str(k);
            k = to_lower_str(k);
            cfg.cli_kit = true;
            if (k == "support") cfg.initial_kit = KitId::Support;
            else if (k == "antitank" || k == "at") cfg.initial_kit = KitId::AntiTank;
            else if (k == "sniper") cfg.initial_kit = KitId::Sniper;
            else if (k == "medic") cfg.initial_kit = KitId::Medic;
            else cfg.initial_kit = KitId::Assault;
        } else if (arg == "--screen") {
            std::string s;
            next_str(s);
            s = to_lower_str(s);
            cfg.screen_explicit = true;
            if (s == "mainmenu" || s == "menu") cfg.initial_screen = AppScreen::MainMenu;
            else if (s == "setup" || s == "sp" || s == "singleplayer") cfg.initial_screen = AppScreen::SingleplayerSetup;
            else if (s == "browser" || s == "mp" || s == "servers") cfg.initial_screen = AppScreen::ServerBrowser;
            else if (s == "options") cfg.initial_screen = AppScreen::Options;
            else if (s == "deploy") cfg.initial_screen = AppScreen::DeployScreen;
            else if (s == "playing" || s == "play") {
                cfg.initial_screen = AppScreen::Playing;
                cfg.quickplay = true;
            }
        } else if (arg == "--help" || arg == "-h") {
            print_usage();
            std::exit(0);
        }
    }
    cfg.bot_count = clamp_val<uint32_t>(cfg.bot_count, 0u, kMaxSoldiers);
    cfg.team1_ratio_pct = clamp_val<uint32_t>(cfg.team1_ratio_pct, 5u, 95u);
    cfg.thread_count = clamp_val<uint32_t>(cfg.thread_count, 1u, 64u);
    cfg.width = clamp_val<uint32_t>(cfg.width, 320u, 7680u);
    cfg.height = clamp_val<uint32_t>(cfg.height, 240u, 4320u);
    if (cfg.capture_frames < 1) cfg.capture_frames = 1;
    if (!cfg.capture_wav_path.empty()) {
        cfg.enable_audio = true;
    }
    // Backwards compatibility: if --screenshot is given without --screen and with --camera-preset or --camera-pos, go straight to Playing
    if (!cfg.screenshot_path.empty() && !cfg.screen_explicit &&
        (cfg.camera_preset >= 0 || cfg.has_camera_pos)) {
        cfg.initial_screen = AppScreen::Playing;
        cfg.quickplay = true;
    }
    if (cfg.breach_barricades && !cfg.cli_kit) {
        cfg.initial_kit = KitId::Assault;
    }
    return cfg;
}

bool save_screenshot_auto(render::IRenderer& renderer, const std::string& path) {
    std::string lower = to_lower_str(path);
    if (lower.size() >= 4 && lower.substr(lower.size() - 4) == ".png") {
        if (renderer.CaptureScreenshotPng(path)) return true;
        return renderer.CaptureScreenshotBmp(path);
    }
    return renderer.CaptureScreenshotBmp(path);
}

UiMouseInput poll_ui_input() {
    UiMouseInput u{};
    u.x = g_win.cursor_x;
    u.y = g_win.cursor_y;
    u.lmb_down = g_win.keys.IsDown(VK_LBUTTON);
    u.key = g_win.keys.Struck();
    u.lmb_clicked = g_win.ui_lmb_clicked;
    u.rmb_clicked = g_win.ui_rmb_clicked;
    u.wheel_delta = g_win.ui_wheel_delta;
    if (!g_win.ui_typed.empty()) {
        u.typed_char = g_win.ui_typed.front();
        g_win.ui_typed.erase(0u, 1u);
    }
    u.backspace = g_win.ui_backspace;
    u.enter = g_win.ui_enter;
    u.escape = g_win.ui_escape;
    u.step_x = std::exchange(g_win.ui_step_x, 0);
    u.step_y = std::exchange(g_win.ui_step_y, 0);
    u.tab = std::exchange(g_win.ui_tab, 0);

    g_win.ui_lmb_clicked = false;
    g_win.ui_rmb_clicked = false;
    g_win.ui_wheel_delta = 0;
    g_win.ui_backspace = false;
    g_win.ui_enter = false;
    g_win.ui_escape = false;
    return u;
}

PlayerInputState poll_gameplay_input(uint32_t width, uint32_t height, float mouse_sens, const PlayerHudState& hud) {
    PlayerInputState in{};
    in.aspect_ratio = static_cast<float>(width) / static_cast<float>(std::max<uint32_t>(1, height));
    in.mouse_sens = mouse_sens;
    in.mouse_dx = std::exchange(g_win.raw_mouse_dx, 0.0f);
    in.mouse_dy = std::exchange(g_win.raw_mouse_dy, 0.0f);
    input::Keys::Player who;
    who.aims = hud.ads_active;
    who.free_camera = !hud.tc.active || hud.free_cam || !hud.player_alive;
    who.seats = hud.tc.wheel.on;
    g_win.keys.Fill(in, who);
    return in;
}

void clear_gameplay_input() {
    g_win.raw_mouse_dx = 0.0f;
    g_win.raw_mouse_dy = 0.0f;
    g_win.keys.ForgetWheel();
}

// aside: a run that nobody plays leaves the keyboard and the mouse to whoever works at this computer. A click into the window takes them
HWND create_engine_window(uint32_t width, uint32_t height, bool aside) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    WNDCLASSEXA wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW | CS_OWNDC;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = GetModuleHandleA(nullptr);
    wc.hCursor = LoadCursorA(nullptr, IDC_ARROW);
    wc.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
    wc.lpszClassName = "TurncoatWindowClass";
    RegisterClassExA(&wc);

    DWORD style = WS_OVERLAPPEDWINDOW;
    RECT rc{0, 0, static_cast<LONG>(width), static_cast<LONG>(height)};
    AdjustWindowRect(&rc, style, FALSE);

    int win_w = rc.right - rc.left;
    int win_h = rc.bottom - rc.top;
    int screen_w = GetSystemMetrics(SM_CXSCREEN);
    int screen_h = GetSystemMetrics(SM_CYSCREEN);
    int pos_x = std::max(0, (screen_w - win_w) / 2);
    int pos_y = std::max(0, (screen_h - win_h) / 2);

    HWND hwnd = CreateWindowExA(
        0,
        wc.lpszClassName,
        TURNCOAT_PRODUCT_NAME_UPPER " - Loading assets from your game install...",
        style,
        pos_x, pos_y, win_w, win_h,
        nullptr, nullptr, wc.hInstance, nullptr);

    if (hwnd) {
        RAWINPUTDEVICE rid{};
        rid.usUsagePage = 0x01;
        rid.usUsage = 0x02;
        rid.dwFlags = 0;
        rid.hwndTarget = hwnd;
        RegisterRawInputDevices(&rid, 1, sizeof(rid));

        g_win.window_active = !aside;
        ShowWindow(hwnd, aside ? SW_SHOWNOACTIVATE : SW_SHOW);
        UpdateWindow(hwnd);
    }

    g_win.hwnd = hwnd;
    g_win.width = g_win.client_w = width;
    g_win.height = g_win.client_h = height;
    g_win.cursor_x = width * 0.5f;
    g_win.cursor_y = height * 0.5f;
    return hwnd;
}

// Every camera is set up to see 3.5 km. A level with something farther away moves the end out.
void look_as_far(RenderFrameData& f, float sight) {
    if (sight <= f.far_plane) return;
    const float range = sight / (sight - f.near_plane);
    f.far_plane = sight;
    f.camera_proj.m[2][2] = range;
    f.camera_proj.m[3][2] = -f.near_plane * range;
    f.camera_view_proj = f.camera_view * f.camera_proj;
}

std::vector<std::string> g_test_effects; // --tour can play effects the level does not use
bool g_loading_music = false;            // TC levels have music for the time they load
uint32_t g_levels_loaded = 0u;           // counts up whenever another level takes the place of the one before
bool g_menu_comes_first = false;         // the level is only the background of the front menu for now

// A level on its way from the disk, read by threads of its own
struct LevelReader {
    LoadedLevel level;
    std::string err;
    std::shared_ptr<const CarriedSet> carried; // third-person models of everything TC's classes carry; the same on all its maps
    std::thread carried_loader;
    std::unique_ptr<BesideTheWindow> reading;

    LevelReader(const std::string& game_root, const MatchConfig& match_cfg, bool enable_audio, std::shared_ptr<const CarriedSet> known, bool beside) : carried(std::move(known)) {
        if (PlaysTcRules(match_cfg)) {
            assets::SharedHeldItems().Get(assets::HeldGadgetKey(KitGadgetId::Knife, 1u)); // starts reading the first-person animations
            if (!carried) carried_loader = std::thread([this] { LoadClock::Part part("things in hands"); carried = assets::LoadTcCarriedSet(); });
        } else {
            carried.reset();
        }
        assets::LoadLevelOptions opts;
        opts.game_root = game_root;
        opts.mod_name = match_cfg.mod_name;
        opts.map_name = match_cfg.map_name;
        opts.load_static_meshes = true;
        opts.load_vehicle_meshes = true;
        opts.load_sounds = enable_audio;
        opts.verbose_log = true;
        opts.extra_effects = g_test_effects;
        opts.tc_rules = match_cfg.tc_rules;
        LoadProgress() = 0.0f;
        reading = std::make_unique<BesideTheWindow>([this, opts] { LoadClock::Part part("LoadLevel"); return assets::LoadLevel(opts, level, &err); }, beside);
    }
    ~LevelReader() { reading.reset(); if (carried_loader.joinable()) carried_loader.join(); }

    bool Wait() {
        PaintLoading();
        const bool ok = reading->Wait();
        if (carried_loader.joinable()) carried_loader.join();
        level.tc_carried = std::move(carried);
        return ok;
    }
};

bool load_level_into_engine(
    const std::string& game_root,
    const MatchConfig& match_cfg,
    bool enable_audio,
    bool start_freecam,
    HWND hwnd,
    LoadedLevel& level,
    sim::WarSimulation& sim,
    render::DrawingThread& renderer,
    audio::AudioEngine& audio_eng,
    bool first_init,
    std::unique_ptr<LevelReader> reader = nullptr) // the level is being read already
{
    auto t0 = std::chrono::steady_clock::now();
    renderer.Finish(); // the last picture of the old level
    LoadClock::Part whole("load_level_into_engine");
    if (enable_audio) audio_eng.BeginLevel(match_cfg.map_name, g_loading_music);
    if (!reader) reader = std::make_unique<LevelReader>(game_root, match_cfg, enable_audio, level.tc_carried, LoadingPainter() != nullptr);
    std::string& err = reader->err;
    if (!reader->Wait()) {
        std::fprintf(stderr, "[Turncoat] ERROR: Failed to load level '%s' (mod '%s'): %s\n",
                     match_cfg.map_name.c_str(), match_cfg.mod_name.c_str(), err.c_str());
        return false;
    }
    if (!g_win.running) return false; // the window was closed meanwhile
    {
        LoadClock::Part part("the last level goes");
        static std::jthread cleaner; // giving back a level's memory takes up to a second
        cleaner = std::jthread([old = std::make_unique<LoadedLevel>(std::exchange(level, std::move(reader->level)))]() mutable { old.reset(); });
    }
    ++g_levels_loaded;
    LoadProgress() = 0.76f;
    PaintLoading();
    {
        LoadClock::Part part("placements, holiday");
        sim::PopulateTcEnvironmentPlacements(level);
        if (g_may_dress_up) g_holiday.SetLevel(level);
        g_gunfire.SetLevel(level);
    }

    auto t1 = std::chrono::steady_clock::now();
    double load_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
    std::printf("[Turncoat] Level loaded in %.1f ms: %s\n", load_ms, level.load_summary.c_str());

    sim::SimConfig sim_cfg;
    sim_cfg.initial_bot_count = match_cfg.bot_count;
    sim_cfg.thread_count = match_cfg.threads;
    sim_cfg.seed = 1337;
    sim_cfg.start_in_freecam = start_freecam;
    sim_cfg.match = match_cfg;
    const auto load_sounds = [&] {
        LoadClock::Part part("sounds");
        audio_eng.LoadLevelSounds(level);
        for (const auto& kv : level.ogg_sounds) {
            if (!kv.second.empty()) {
                audio_eng.LoadOggSound(kv.first, kv.second);
            }
        }
        // Sprint 51: Stream real Turncoat Turncoat audio upgrades (strictly read-only from local TC install,
        // cached to the per-user cache for <10ms warm startup; requires the install) — footsteps, prone, crawl, vault, getting shot/hit,
        // bullet whiz, body fall, kit reloads, defib revive, RPG, core-bass explosions & concrete building collapse!
        static assets::TcAudioPack s_tc_audio_pack;
        static bool s_tc_audio_probed = false;
        if (!s_tc_audio_probed) {
            s_tc_audio_probed = true;
            if (assets::LoadTurncoatAudioPack(s_tc_audio_pack)) {
                std::printf("[TC Turncoat] Mounted '%s' -> loaded %zu studio audio assets (%u from CAS, %u cached)!\n",
                            s_tc_audio_pack.tc_root.c_str(),
                            s_tc_audio_pack.clips.size(),
                            s_tc_audio_pack.from_cas_count,
                            s_tc_audio_pack.from_cache_count);
            }
        }
        for (const auto& kv : s_tc_audio_pack.clips) {
            audio_eng.LoadSound(kv.first, kv.second);
        }
        return true;
    };
    // Beside each other: the match, the sounds and the graphics card only read the level. The bots' ways of a map that has none in the cache take up to a minute
    BesideTheWindow sounds([&] { return !enable_audio || load_sounds(); });
    BesideTheWindow match_start([&] { LoadClock::Part part("sim.Init"); return sim.Init(level, sim_cfg); });

    LoadClock::Part to_gpu("renderer");
    ShowWhileWorking showing;
    if (first_init) {
        if (!renderer.Init(hwnd, g_win.width, g_win.height, level, &err)) {
            std::fprintf(stderr, "[Turncoat] ERROR: %s::Init failed: %s\n", renderer.BackendName(), err.c_str());
            return false;
        }
    } else {
        if (!renderer.ReloadLevel(level, &err)) {
            std::fprintf(stderr, "[Turncoat] ERROR: %s::ReloadLevel failed: %s\n", renderer.BackendName(), err.c_str());
            return false;
        }
    }

    to_gpu.Done();
    {
        LoadClock::Part part("effects");
        g_effects.SetLevel(level, g_chances);
    }
    LoadProgress() = 0.80f;
    {
        LoadClock::Part part("waiting for sim.Init");
        const bool started = match_start.Wait();
        sounds.Wait();
        if (!started) {
            std::fprintf(stderr, "[Turncoat] ERROR: WarSimulation::Init failed.\n");
            return false;
        }
    }
    if (!g_win.running) return false;
    sim.SetMatchConfig(match_cfg);
    if (g_menu_comes_first || renderer.MaterialsReady() >= 1.0f) LoadProgress() = 0.97f;
    PaintLoading();

    LoadClock::Part shaders("waiting for the shaders");
    if (!g_menu_comes_first) WaitForGraphics([&] { return renderer.MaterialsReady(); });
    return true;
}

// A server nobody has given a name has one like those of the server browser
std::string HostedName(const MatchConfig& m) {
    if (m.server_name != MatchConfig{}.server_name) return m.server_name;
    std::string map = ui::MapTitle(m.mod_name, m.map_name);
    for (size_t at; (at = map.find("\xC3\x89")) != std::string::npos;) map.replace(at, 2u, "E"); // the way through the command line would spoil it
    const bool spies = PlaysTcRules(m) && m.bot_count >= 32u && m.mode != GameMode::SquadRush && m.mode != GameMode::SquadDeathmatch && m.mode != GameMode::GunMaster;
    const std::string name = "24/7 " + map + (spies ? ", SPIES WELCOME" : ", NO CAMPING");
    return name.size() < 48u ? name : map;
}

bool spawn_local_dedicated_server(const MatchConfig& cfg, const OptionsState& options, const std::string& game_root, const std::string& tc_root, const std::string& more, PROCESS_INFORMATION& out_pi) {
    char exe_path[MAX_PATH] = {};
    GetModuleFileNameA(nullptr, exe_path, MAX_PATH);
    std::filesystem::path dir = std::filesystem::path(exe_path).parent_path();
    std::filesystem::path srv_exe = dir / "turncoat_server.exe";
    if (!std::filesystem::exists(srv_exe)) {
        std::fprintf(stderr, "[Turncoat] Dedicated server binary not found at: %s\n", srv_exe.string().c_str());
        return false;
    }

    const char* mode_arg = GameModeKey(cfg.mode);
    const TcHouseRules& rules = options.rules;

    std::string cmd = "\"" + srv_exe.string() + "\""
        + " --game-root \"" + game_root + "\""
        + " --mod \"" + cfg.mod_name + "\""
        + " --map \"" + cfg.map_name + "\""
        + " --mode " + mode_arg
        + " --bots " + std::to_string(cfg.bot_count)
        + " --ratio " + std::to_string(cfg.team1_ratio_pct)
        + " --threads " + std::to_string(cfg.threads)
        + " --port " + std::to_string(cfg.port)
        + " --name \"" + HostedName(cfg) + "\""
        + " --quick-respawn " + (rules.quick_respawn ? "1" : "0")
        + " --overrule-bots " + (rules.overrule_bots ? "1" : "0")
        + " --knife-checks " + std::to_string(rules.knife_check_one_in)
        + " --power-cuts " + std::to_string(rules.power_cuts)
        + " --bots-iq " + std::to_string(rules.bots_iq)
        + TcRulesAsArguments(cfg.tc_server) + (cfg.tc_rules ? " --tc-rules 1" : "")
        + " --holiday " + (HolidayNow().on ? "on" : "off");
    if (!tc_root.empty()) {
        cmd += " --tc-root \"" + tc_root + "\"";
    }
    if (options.ai.door != AiDoor::Closed) cmd += " --ai-door " + std::to_string(options.ai.port);
    if (options.ai.door == AiDoor::Lan && !options.ai.code.empty()) cmd += " --ai-lan " + options.ai.code;
    if (options.ai.door != AiDoor::Closed && options.ai.commander) cmd += " --ai-commander";
    if (!more.empty()) cmd += " " + more;

    STARTUPINFOA si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_SHOWMINNOACTIVE; // its window waits in the task bar, the game keeps the keyboard
    PROCESS_INFORMATION pi{};
    std::vector<char> cmd_buf(cmd.begin(), cmd.end());
    cmd_buf.push_back('\0');

    BOOL ok = CreateProcessA(
        nullptr,
        cmd_buf.data(),
        nullptr,
        nullptr,
        FALSE,
        CREATE_NEW_CONSOLE,
        nullptr,
        dir.string().c_str(),
        &si,
        &pi);
    if (!ok) {
        std::fprintf(stderr, "[Turncoat] Failed to launch turncoat_server.exe (err=%lu)\n", GetLastError());
        return false;
    }
    out_pi = pi;
    std::printf("[Turncoat] Launched local dedicated server PID=%lu on UDP port %u (%s / %s, %u bots)\n",
                pi.dwProcessId, cfg.port, cfg.mod_name.c_str(), cfg.map_name.c_str(), cfg.bot_count);
    return true;
}

void ensure_valid_camera(RenderFrameData& frame, const LoadedLevel& level, float time_sec, uint32_t width, uint32_t height) {
    // Check if camera_proj is degenerate (e.g. MP client waiting for first packet)
    const float proj_check = std::abs(frame.camera_proj.m[0][0]) + std::abs(frame.camera_proj.m[1][1]);
    if (proj_check > 0.05f) return;

    float ang = time_sec * 0.09f;
    float radius = std::min(level.terrain.world_size_x, level.terrain.world_size_z) * 0.24f;
    Vec3 eye = {std::cos(ang) * radius, level.terrain.water_height + 95.0f, std::sin(ang) * radius};
    Vec3 tgt = {0.0f, level.terrain.water_height + 8.0f, 0.0f};
    float aspect = static_cast<float>(width) / static_cast<float>(std::max(1u, height));

    frame.camera_pos = eye;
    frame.camera_fwd = normalize(tgt - eye, {0, 0, 1});
    frame.camera_right = normalize(cross({0, 1, 0}, frame.camera_fwd), {1, 0, 0});
    frame.camera_up = cross(frame.camera_fwd, frame.camera_right);
    frame.camera_view = Mat4::look_at_lh(eye, tgt, {0, 1, 0});
    frame.camera_proj = Mat4::perspective_lh(deg_to_rad(68.0f), aspect, 0.25f, 3500.0f);
    frame.camera_view_proj = frame.camera_view * frame.camera_proj;
}

struct WaterVistaCam {
    bool valid = false;
    Vec3 base_pos{};
    Vec3 fwd{0.0f, 0.0f, 1.0f};
    Vec3 right{1.0f, 0.0f, 0.0f};
    int water_samples = 0;
    int static_hits = 0;
};

WaterVistaCam compute_scenic_water_camera(const LoadedLevel& level) {
    WaterVistaCam best{};
    const auto& terr = level.terrain;
    if (!terr.valid()) return best;

    const float half_x = terr.world_size_x * 0.44f;
    const float half_z = terr.world_size_z * 0.44f;
    const float wh = terr.water_height;
    const Vec3 sun_horiz = normalize(Vec3{0.82f, 0.0f, -0.53f}, {1.0f, 0.0f, 0.0f});

    // Gather prominent static buildings/structures above waterline so we frame rich SSR reflections!
    struct RefStatic {
        float x, z, y, r;
    };
    std::vector<RefStatic> structures;
    structures.reserve(std::min<size_t>(level.static_placements.size(), 1024));
    for (const auto& sp : level.static_placements) {
        if (sp.pos.y >= wh - 1.0f && sp.radius >= 3.5f) {
            structures.push_back({sp.pos.x, sp.pos.z, sp.pos.y, sp.radius});
            if (structures.size() >= 1024) break;
        }
    }

    float best_score = -1e9f;
    constexpr int kGrid = 24;
    for (int gz = 0; gz < kGrid; ++gz) {
        const float wz = lerp(-half_z, half_z, (static_cast<float>(gz) + 0.5f) / static_cast<float>(kGrid));
        for (int gx = 0; gx < kGrid; ++gx) {
            const float wx = lerp(-half_x, half_x, (static_cast<float>(gx) + 0.5f) / static_cast<float>(kGrid));
            const float ch = terr.sample_height(wx, wz);
            if (ch >= wh - 0.35f) continue; // Camera must sit over open water!

            // Ensure no building directly intersects camera spot
            bool blocked = false;
            for (const auto& st : structures) {
                const float dx = st.x - wx;
                const float dz = st.z - wz;
                const float pad = st.r + 14.0f;
                if (dx * dx + dz * dz < pad * pad) {
                    blocked = true;
                    break;
                }
            }
            if (blocked) continue;

            for (int k = 0; k < 16; ++k) {
                const float yaw = static_cast<float>(k) * (kTwoPi / 16.0f);
                const float fx = std::sin(yaw);
                const float fz = std::cos(yaw);

                // Count foreground water (14..78m) for broad continuous SSR mirror surface
                int fg_water = 0;
                static constexpr float kFgDists[5] = {14.0f, 28.0f, 44.0f, 60.0f, 76.0f};
                for (float d : kFgDists) {
                    const float sx = wx + fx * d;
                    const float sz = wz + fz * d;
                    if (std::abs(sx) <= half_x * 1.04f && std::abs(sz) <= half_z * 1.04f &&
                        terr.sample_height(sx, sz) < wh - 0.25f) {
                        ++fg_water;
                    }
                }
                if (fg_water < 3) continue;

                // Count midground shoreline / terrain relief (85..240m)
                int mg_land = 0;
                float max_land_h = 0.0f;
                static constexpr float kMgDists[5] = {88.0f, 118.0f, 152.0f, 190.0f, 235.0f};
                for (float d : kMgDists) {
                    const float sx = wx + fx * d;
                    const float sz = wz + fz * d;
                    if (std::abs(sx) <= half_x * 1.08f && std::abs(sz) <= half_z * 1.08f) {
                        const float lh = terr.sample_height(sx, sz);
                        if (lh > wh + 0.8f) {
                            ++mg_land;
                            max_land_h = std::max(max_land_h, lh - wh);
                        }
                    }
                }

                // Count tall static structures (buildings, bridges, docks, palms) across the water!
                int vis_statics = 0;
                float static_weight = 0.0f;
                for (const auto& st : structures) {
                    const float dx = st.x - wx;
                    const float dz = st.z - wz;
                    const float fwd_d = dx * fx + dz * fz;
                    if (fwd_d < 48.0f || fwd_d > 270.0f) continue;
                    const float lat_d = std::abs(dx * fz - dz * fx);
                    if (lat_d <= fwd_d * 0.56f) {
                        ++vis_statics;
                        static_weight += clamp_val(st.r * 0.25f, 1.0f, 6.0f);
                    }
                }

                // Reward Golden Sunset alignment so sky clouds glow & water shimmers!
                const float sun_dot = fx * sun_horiz.x + fz * sun_horiz.z;
                const float sun_bonus = (sun_dot > 0.20f) ? (sun_dot * 28.0f) : (sun_dot * 10.0f);

                const float score =
                    static_cast<float>(fg_water) * 18.0f +
                    static_cast<float>(mg_land) * 16.0f +
                    std::min(max_land_h, 30.0f) * 1.6f +
                    std::min(static_weight, 140.0f) * 1.45f +
                    sun_bonus;

                if (score > best_score) {
                    best_score = score;
                    best.valid = true;
                    best.base_pos = {wx, wh + 11.5f, wz};
                    const float pitch = -0.055f;
                    const float cp = std::cos(pitch);
                    best.fwd = normalize(Vec3{fx * cp, std::sin(pitch), fz * cp}, {0.0f, 0.0f, 1.0f});
                    best.right = normalize(cross(Vec3{0.0f, 1.0f, 0.0f}, best.fwd), {1.0f, 0.0f, 0.0f});
                    best.water_samples = fg_water;
                    best.static_hits = vis_statics;
                }
            }
        }
    }
    return best;
}

} // namespace

int main(int argc, char** argv) {
    LoadClock::ThisIsTheWindow();
    LoadClock::Say("the program starts");
    AppConfig cfg = parse_args(argc, argv);
    struct AtTheEnd { ~AtTheEnd() { assets::StopHeldItems(); } } at_the_end;

    std::printf("=================================================================\n");
    std::printf("  " TURNCOAT_PRODUCT_NAME_UPPER " v2 - 64-bit C++20 + DX11 + UDP Engine\n");
    std::printf("  " TURNCOAT_DISCLAIMER "\n");
    std::printf("  Map: %s | Mod: %s | Mode: %s | Bots: %u | Screen: %s | %ux%u\n",
                cfg.map_name.c_str(), cfg.mod_name.c_str(), GameModeName(cfg.mode),
                cfg.bot_count, AppScreenName(cfg.initial_screen), cfg.width, cfg.height);
    std::printf("=================================================================\n");

    // Load persistent config first: [Paths] decides which game installs every loader reads from.
    char exe_path_buf[MAX_PATH] = {};
    GetModuleFileNameA(nullptr, exe_path_buf, MAX_PATH);
    const std::string ini_path = (std::filesystem::path(exe_path_buf).parent_path() / "turncoat.ini").string();

    OptionsState options_state;
    MatchConfig active_match;
    PlayerLoadoutConfig active_loadouts;
    PathsConfig ini_paths;
    const bool loaded_ini = load_config_ini(ini_path, options_state, active_match, &active_loadouts, &ini_paths);
    g_win.keys.bound = options_state.keys;
    if (loaded_ini) {
        std::printf("[Turncoat] Loaded persistent config: %s\n", ini_path.c_str());
    }

    // Both games are read from the player's own installs: command line > turncoat.ini [Paths] > search. A missing one is asked for
    // in a window, unless the run takes pictures or measures by itself.
    const bool nobody_there = cfg.bench || !cfg.screenshot_path.empty() || !cfg.tour_path.empty() || !cfg.capture_wav_path.empty();
    bool chosen = false;
    const bool both_there = app::RequireOwnGames(cfg.game_root, cfg.tc_root, ini_paths, nobody_there ? nullptr : &chosen);
    if (chosen && !save_config_ini(ini_path, options_state, active_match, &active_loadouts, &ini_paths)) {
        std::fprintf(stderr, "[Turncoat] cannot write %s: the chosen folder is forgotten when the game ends\n", ini_path.c_str());
    }
    if (!both_there) return assets::kGameMissingExitCode;
    assets::SetTurncoatRootOverride(cfg.tc_root);
    assets::StartLoadingTcUiAssets("", cfg.game_root); // the menus and loading screens of all maps
    std::jthread animations_ahead;
    if (!nobody_there) animations_ahead = std::jthread([] { LoadClock::Part part("animations of every match"); sim::WarSimulation::ReadAnimationsAhead(); });

    HWND hwnd = create_engine_window(cfg.width, cfg.height, nobody_there && !cfg.bench);
    if (!hwnd) {
        std::fprintf(stderr, "[Turncoat] ERROR: Failed to create Win32 window.\n");
        return 1;
    }

    // Scan all installed TC2, AIX2 & TC maps for the Singleplayer Setup & Server Host menus
    std::vector<MapCatalogEntry> installed_maps = assets::ScanInstalledMaps(cfg.game_root);
    {
        const std::vector<MapCatalogEntry> tc_maps = assets::ScanTcInstalledMaps(cfg.tc_root);
        for (const auto& bm : tc_maps) {
            bool exists = false;
            for (const auto& existing : installed_maps) {
                if (to_lower_str(existing.mod_name) == to_lower_str(bm.mod_name) &&
                    to_lower_str(existing.map_name) == to_lower_str(bm.map_name)) {
                    exists = true;
                    break;
                }
            }
            if (!exists) {
                installed_maps.push_back(bm);
            }
        }
        std::printf("[Turncoat] Discovered %zu installed maps (%zu TC).\n",
                    installed_maps.size(), tc_maps.size());
    }

    audio::AudioEngine audio_eng;
    if (cfg.enable_audio) {
        std::string audio_err;
        if (!audio_eng.Init(&audio_err)) {
            std::printf("[Turncoat] Audio notice: %s\n", audio_err.c_str());
        }
    }

    net::NetClient net_client;
    {
        std::string net_err;
        if (!net_client.Init(&net_err)) {
            std::printf("[Turncoat] NetClient init notice: %s\n", net_err.c_str());
        }
    }

    const bool has_screenshot = !cfg.screenshot_path.empty();
    const bool has_wav_capture = !cfg.capture_wav_path.empty();
    // "name eye look [effect frames [direction]]": the effect is played where the camera looks, so many frames before the picture.
    // "@shot", "@hit", "@run" and "@dead" instead of an effect wait for a soldier who fires, is hit, runs or is dead, "@wall" for a
    // wall that is hit, "@blast" and "@flight" for an explosion on the ground and something that flies;
    // the camera then stands beside them: eye = metres to the right, up and back. "@light" waits for a soldier with a torch
    // (look.x = 1: a laser, 2: a scope) on the gun. "=hurt", "=faint", "=night", "=drone", "=outside", "=fire", "=rocket" and "=turn" happen to the
    // player for so many frames before the picture; dir.x = how much of it, dir.y = where from.
    struct TourStop { std::string name; Vec3 eye{}, look{}; std::string effect; uint32_t age = 6u; Vec3 dir{ 0.0f, 1.0f, 0.0f }; };
    std::vector<TourStop> tour;
    if (!cfg.tour_path.empty()) {
        std::ifstream tf(cfg.tour_path);
        std::string line;
        while (std::getline(tf, line)) {
            char nm[96] = {};
            TourStop t;
            char fx[200] = {};
            if (std::sscanf(line.c_str(), "%95s %f,%f,%f %f,%f,%f %199s %u %f,%f,%f", nm, &t.eye.x, &t.eye.y, &t.eye.z, &t.look.x, &t.look.y, &t.look.z,
                            fx, &t.age, &t.dir.x, &t.dir.y, &t.dir.z) >= 7 && nm[0] != '#') {
                t.name = nm;
                t.effect = fx;
                if (fx[0]) g_test_effects.push_back(fx);
                tour.push_back(t);
            }
        }
        if (tour.empty()) {
            std::fprintf(stderr, "[Turncoat] ERROR: --tour '%s' has no cameras.\n", cfg.tour_path.c_str());
            return 1;
        }
        cfg.has_camera_pos = cfg.has_camera_look = true;
        cfg.camera_pos_override = tour[0].eye;
        cfg.camera_look_override = tour[0].look;
    }
    size_t tour_at = 0u;
    uint32_t tour_shot = 0u;   // of the --tour-burst pictures at this camera
    uint32_t tour_found = 0u;  // "@" cameras: the frame in which they found what they waited for
    int32_t tour_who = -1;
    std::vector<Vec3> tour_people;
    uint32_t tour_next_frame = tour.empty() || tour[0].effect.empty() ? cfg.capture_frames : std::max(cfg.capture_frames, tour[0].age + 2u);
    std::vector<float> tour_gpu_ms, tour_cpu_ms, tour_fx_ms;
    const bool auto_capture = has_screenshot || has_wav_capture || !tour.empty();
    const bool auto_exit = auto_capture || cfg.bench;
    const bool allow_ini_save = !auto_exit && !cfg.scope_immediate && !cfg.has_camera_pos && !cfg.breach_barricades && !cfg.d3d12_debug && cfg.test_e2e.empty() && cfg.test_sprint6.empty() && cfg.test_sprint7.empty() && cfg.test_sprint8.empty() && cfg.test_sprint9.empty() && cfg.test_sprint10.empty() && cfg.test_sprint12.empty() && cfg.test_sprint13.empty() && cfg.test_sprint14.empty() && cfg.test_sprint15.empty() && cfg.test_sprint16.empty() && cfg.test_sprint17.empty() && cfg.test_sprint18.empty() && cfg.test_sprint20.empty() && cfg.test_sprint21.empty() && cfg.test_sprint22.empty() && cfg.test_sprint23.empty() && cfg.test_sprint24.empty() && cfg.test_sprint25.empty() && cfg.test_sprint26.empty() && cfg.test_sprint27.empty() && cfg.test_sprint28.empty() && cfg.test_sprint29.empty() && cfg.test_sprint30.empty() && cfg.vehicle_yard.empty() && cfg.test_sprint31.empty() && cfg.test_sprint32.empty() && cfg.test_sprint33.empty() && cfg.test_sprint34.empty() && cfg.test_sprint35.empty() && !cfg.cli_mode && !cfg.cli_weather && !cfg.cli_ui_scale && !cfg.cli_scoreboard && !cfg.chat_demo && cfg.hud_demo == app::TcDemoScene::None;

    if (cfg.cli_ui_scale) {
        options_state.ui_scale = cfg.ui_scale;
    }

    // Initialize Native DirectInput 8 Flight Stick & Hardware Force Feedback (SideWinder FF2)
    input::FfbJoystick ffb_joy;
    if (ffb_joy.Init(hwnd, !auto_capture)) {
        options_state.detected_stick_name = ffb_joy.GetDeviceName();
        options_state.detected_stick_ffb = ffb_joy.SupportsForceFeedback();
    } else {
        options_state.detected_stick_name.clear();
        options_state.detected_stick_ffb = false;
    }

    // Apply CLI overrides (or defaults when no INI existed) cleanly on top of loaded INI
    if (!cfg.player_name.empty()) options_state.player_name = TcPlayerName(cfg.player_name);
    if (!cfg.player_name.empty() && TcClanEnd(cfg.player_name) != 0u) options_state.clan_tag = TcClanOf(cfg.player_name);
    options_state.holiday_spirit = static_cast<uint8_t>(HolidaySpiritOf(cfg.holiday, static_cast<HolidaySpirit>(options_state.holiday_spirit)));
    const bool staged = !allow_ini_save || cfg.cli_frames || !cfg.scripted_input.keys.empty(); // pictures and measurements are the same on every day
    SetHoliday(cfg.holiday.empty() && staged ? HolidaySpirit::Off : static_cast<HolidaySpirit>(options_state.holiday_spirit));
    g_may_dress_up = !staged || HolidayNow().on;
    g_chances = staged ? 1u : 0u;
    if (cfg.quick_respawn >= 0) options_state.rules.quick_respawn = cfg.quick_respawn != 0;
    if (cfg.overrule_bots >= 0) options_state.rules.overrule_bots = cfg.overrule_bots != 0;
    if (cfg.knife_checks >= 0) options_state.rules.knife_check_one_in = static_cast<uint16_t>(cfg.knife_checks);
    if (cfg.power_cuts >= 0) options_state.rules.power_cuts = static_cast<uint16_t>(cfg.power_cuts);
    if (cfg.bots_iq >= 0) options_state.rules.bots_iq = static_cast<uint16_t>(std::clamp(cfg.bots_iq, 55, 145));
    if (cfg.cli_mod && !cfg.cli_map && to_lower_str(cfg.mod_name) == "tc") {
        cfg.map_name = "MP_Subway";
        cfg.cli_map = true;
    } else if (cfg.cli_map && !cfg.cli_mod && IsTcMap("", cfg.map_name)) {
        cfg.mod_name = "TC";
        cfg.cli_mod = true;
    }
    if (!loaded_ini && !cfg.cli_map && !cfg.cli_mod) { // the first start: a map that everybody with the two games has, at TC's own size
        cfg.mod_name = "TC";
        cfg.map_name = "MP_Subway";
        if (!cfg.cli_bots) cfg.bot_count = 64u;
    }
    if (cfg.cli_mod || !loaded_ini)     active_match.mod_name = cfg.mod_name;
    if (cfg.cli_map || !loaded_ini)     active_match.map_name = cfg.map_name;
    if (cfg.cli_mode || !loaded_ini)    active_match.mode = cfg.mode;
    if (cfg.cli_bots || !loaded_ini)    active_match.bot_count = cfg.bot_count;
    if (cfg.cli_all_tc_rules)          active_match.tc_rules = cfg.all_tc_rules != 0u;
    if (cfg.cli_threads || !loaded_ini) active_match.threads = cfg.thread_count;
    if (cfg.cli_weather || !loaded_ini) active_match.weather = cfg.weather;
    active_match.weather_chosen = cfg.cli_weather;
    cfg.tc_rules.Apply(active_match.tc_server);
    active_match.mode = ModeOnMap(active_match);
    if (cfg.cli_ratio || !loaded_ini || (cfg.cli_mode && cfg.mode == GameMode::ZombieHorde)) {
        active_match.team1_ratio_pct = cfg.team1_ratio_pct;
    }

    auto save_ini_if_allowed = [&]() {
        if (!allow_ini_save) return;
        save_config_ini(ini_path, options_state, active_match, &active_loadouts, &ini_paths);
    };

    LoadedLevel level;
    sim::WarSimulation war_sim;
    war_sim.AllowOutsideView(true, !auto_exit || cfg.scripted_input.Has("rest"));

    // TC maps: what the player has earned, won and taken from others
    const std::filesystem::path career_file = cfg.career_file.empty() ? UserDataRoot() / "career.txt" : std::filesystem::path(cfg.career_file);
    std::string career_text;
    const bool career_kept = (allow_ini_save || !cfg.career_file.empty()) && ReadTextFile(career_file, career_text);
    war_sim.SetCareer(career_text);
    war_sim.SetEarning(options_state.earn_unlocks);
    war_sim.SetPlayerName(TcFullName(options_state.clan_tag, options_state.player_name));
    war_sim.SetFieldOfView(options_state.picture.field_of_view);
    war_sim.SetHouseRules(options_state.rules);
    // Other people in every match, but the same ones as long as it goes on. Tests always meet the same.
    uint32_t name_set = allow_ini_save ? static_cast<uint32_t>(std::chrono::system_clock::now().time_since_epoch() / std::chrono::seconds(1)) : 0u;
    war_sim.SetNameSet(name_set);
    ui::TcUseCareer(&war_sim.Career());
    uint32_t career_saved = war_sim.Career().Revision();
    // The simulation knows what a career is worth only on TC's maps. The menu before a match shows it on the others too, from a copy.
    sim::TcCareer career_copy;
    auto show_career = [&, copied = 0u, earning = false]() mutable {
        const sim::TcCareer& own = war_sim.Career();
        if (!own.Rules() && (!career_copy.Rules() || copied != own.Revision() || earning != options_state.earn_unlocks)) {
            career_copy = {};
            career_copy.Read(war_sim.GetCareer());
            career_copy.SetEarning(earning = options_state.earn_unlocks);
            career_copy.Use(&assets::TcRulesFor("MP_Subway"));
            copied = own.Revision();
        }
        ui::TcUseCareer(own.Rules() ? &own : &career_copy);
    };
    auto career_next_try = std::chrono::steady_clock::time_point{};
    auto save_career = [&](bool leaving) {
        const uint32_t revision = war_sim.Career().Revision();
        const auto now = std::chrono::steady_clock::now();
        if (!career_kept || revision == career_saved || (!leaving && now < career_next_try)) return;
        if (ReplaceTextFile(career_file, war_sim.GetCareer())) {
            career_saved = revision;
            return;
        }
        career_next_try = now + std::chrono::seconds(5); // another program may have the file open for a moment
        std::fprintf(stderr, "[Turncoat] cannot write %s\n", career_file.string().c_str());
    };
    app::BattlelogFiles battlelog(career_file, cfg.career_file.empty(), allow_ini_save || !cfg.career_file.empty());
    ui::TcUsePeople(&battlelog.People());
    war_sim.SetScoresOf(battlelog.People().Scores());
    const std::filesystem::path ai_notes = allow_ini_save || !cfg.career_file.empty() ? career_file.parent_path() / "ai_notes" : std::filesystem::path{};
    app::AiPlayers ai_players(ai_notes);
    bool own_match = false; // a match runs on this computer, and not only the background of the menu
    struct OcclusionQueryScopeGuard {
        audio::AudioEngine& engine;
        ~OcclusionQueryScopeGuard() { engine.SetOcclusionQuery(nullptr); engine.SetGroundQuery(nullptr); engine.SetWayRoundQuery(nullptr); }
    } occ_guard{audio_eng};
    std::unique_ptr<render::IRenderer> renderer_ptr = cfg.use_dx12
        ? std::unique_ptr<render::IRenderer>(std::make_unique<render::Dx12Renderer>())
        : std::unique_ptr<render::IRenderer>(std::make_unique<render::Dx11Renderer>());
    render::Dx12Renderer* dx12_renderer_ptr = cfg.use_dx12
        ? static_cast<render::Dx12Renderer*>(renderer_ptr.get())
        : nullptr;
    if (dx12_renderer_ptr && cfg.d3d12_debug) {
        dx12_renderer_ptr->SetEnableDebugLayer(true);
        std::printf("[Turncoat] D3D12 Debug Layer validation ENABLED via --d3d12-debug\n");
    }
    render::DrawingThread renderer(std::move(renderer_ptr));
    std::printf("[Turncoat] Active Graphics Backend: %s\n", renderer.BackendName());

    // What the player will carry on a TC map is loaded while the level is, and again when they choose something else.
    const auto preload_hands = [](const DeployRequest& d) {
        const KitLoadoutSelection& sel = d.loadout.for_kit(d.kit);
        if (sel.tc_rules) assets::PreloadHeldItems(sim::SanitizeKitLoadout(d.kit, sel), UniformOf(d.team));
    };
    {
        DeployRequest d;
        d.team = static_cast<uint8_t>(1u + SideIndex(cfg.initial_team));
        d.kit = cfg.initial_kit;
        d.loadout = active_loadouts;
        d.loadout.SetTcRules(PlaysTcRules(active_match));
        apply_cli_loadout(cfg, d);
        assets::PublishTcArsenal(); // what fits on the guns and which patterns they have
        preload_hands(d);
    }
    const auto apply_sound_options = [&](const OptionsState& o) {
        audio_eng.SetMasterVolume(has_wav_capture ? std::max(o.master_volume, 0.80f) : o.master_volume);
        audio_eng.SetMixOptions(o.music_volume, o.dialog_volume, o.speakers, o.enhanced_stereo, o.elevator_music);
    };
    apply_sound_options(options_state);
    g_loading_music = cfg.enable_audio && !auto_capture;
    if (!cfg.sound_log.empty() && !audio_eng.StartTcSoundLog(cfg.sound_log)) std::printf("[TC sound] cannot write '%s'\n", cfg.sound_log.c_str());
    // The first start after an update: the renderer cannot draw yet, so Windows itself writes into the window
    if (!auto_capture && !cfg.bench) ShowPreparing() = [hwnd](float done) {
        MSG msg{};
        while (PeekMessageA(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) { PostQuitMessage(static_cast<int>(msg.wParam)); break; }
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
        RECT r{};
        GetClientRect(hwnd, &r);
        const int w = r.right, h = r.bottom, u = std::max(1, h / 45);
        HDC window = w > 0 && h > 0 ? GetDC(hwnd) : nullptr;
        if (!window) return;
        HDC dc = CreateCompatibleDC(window);
        HBITMAP page = CreateCompatibleBitmap(window, w, h);
        HGDIOBJ old_page = SelectObject(dc, page);
        FillRect(dc, &r, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
        SetBkMode(dc, TRANSPARENT);
        const auto line = [&](const char* text, int size, int top, COLORREF ink, int weight) {
            HFONT font = CreateFontA(-size, 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                     CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, "Segoe UI");
            HGDIOBJ old_font = SelectObject(dc, font);
            SetTextColor(dc, ink);
            RECT at{ 0, top, w, top + size * 2 };
            DrawTextA(dc, text, -1, &at, DT_CENTER | DT_SINGLELINE | DT_NOPREFIX);
            DeleteObject(SelectObject(dc, old_font));
        };
        line("PREPARING THE GRAPHICS", u + u / 4, h / 2 - 3 * u, RGB(225, 232, 236), FW_SEMIBOLD);
        line("Only once after an update", u * 3 / 4, h / 2 - u, RGB(130, 142, 150), FW_NORMAL);
        const int bw = w / 4, by = h / 2 + u, bh = std::max(2, h / 270);
        const auto bar = [&](int width, COLORREF c) {
            RECT b{ (w - bw) / 2, by, (w - bw) / 2 + width, by + bh };
            HBRUSH brush = CreateSolidBrush(c);
            FillRect(dc, &b, brush);
            DeleteObject(brush);
        };
        bar(bw, RGB(42, 48, 52));
        bar(static_cast<int>(static_cast<float>(bw) * std::clamp(done, 0.0f, 1.0f)), RGB(255, 170, 64));
        BitBlt(window, 0, 0, w, h, dc, 0, 0, SRCCOPY);
        SelectObject(dc, old_page);
        DeleteObject(page);
        DeleteDC(dc);
        ReleaseDC(hwnd, window);
    };
    // The renderer starts with an empty level so that there is something to look at while the real one loads
    bool renderer_runs = false;
    std::unique_ptr<LevelReader> level_ahead;
    if ((!auto_capture && !cfg.bench) || !cfg.loading_shot_path.empty()) {
        level_ahead = std::make_unique<LevelReader>(cfg.game_root, active_match, cfg.enable_audio || has_wav_capture, nullptr, true);
        std::string early_err;
        level.mod_name = active_match.mod_name;
        level.map_name = active_match.map_name;
        LoadClock::Part part("renderer, empty");
        renderer_runs = renderer.Init(hwnd, g_win.width, g_win.height, level, &early_err);
    }
    LoadingPainter() = [&, since = std::chrono::steady_clock::now()] {
        net_client.KeepAlive();
        if (!renderer_runs) return;
        if (g_win.resized) {
            g_win.resized = false;
            renderer.Resize(g_win.width, g_win.height);
        }
        RenderFrameData f;
        f.render_3d_world = false; // the page covers it, and the level may be on its way out
        f.screen = AppScreen::Loading;
        ui::MenuContext c;
        c.screen = AppScreen::Loading;
        c.screen_w = g_win.width;
        c.screen_h = g_win.height;
        c.time_sec = std::chrono::duration<float>(std::chrono::steady_clock::now() - since).count();
        static float shown = 0.0f; // glides from step to step, and starts again with the next level
        const float done = LoadProgress();
        shown = done < shown ? done : shown + (done - shown) * 0.12f;
        c.loading_progress = shown;
        if (PreparingGraphics()) c.loading_note = "PREPARING THE GRAPHICS, ONLY ONCE AFTER AN UPDATE";
        if (!ui::DrawTcLoading(c, active_match, f.ui_draw)) return;
        renderer.Render(f);
        if (shown > 0.4f && !cfg.loading_shot_path.empty()) save_screenshot_auto(renderer, std::exchange(cfg.loading_shot_path, {}));
    };
    g_menu_comes_first = renderer_runs && cfg.initial_screen == AppScreen::MainMenu; // whoever is reading a menu does not have to wait
    if (!load_level_into_engine(cfg.game_root, active_match, cfg.enable_audio || has_wav_capture, cfg.start_freecam,
                                hwnd, level, war_sim, renderer, audio_eng, !renderer_runs, std::move(level_ahead))) {
        net_client.Shutdown();
        audio_eng.SetOcclusionQuery(nullptr);
        audio_eng.Shutdown();
        const int result = g_win.running ? 1 : 0;
        DestroyWindow(hwnd);
        return result;
    }
    g_menu_comes_first = false;
    renderer_runs = true;
    LoadClock::Steps getting_ready;
    getting_ready.Next("options");
    renderer.ApplyOptions(options_state);
    g_effects.SetQuality(options_state.picture.effects);
    g_effects.SetGround([&war_sim](const Vec3& feet) { return war_sim.QueryGround(feet); });
    g_gunfire.SetTouch([&war_sim](const Vec3& from, const Vec3& to, Vec3& at, Vec3& normal) { return war_sim.Touches(from, to, at, normal); });
    if (cfg.enable_audio || has_wav_capture) {
        apply_sound_options(options_state);
        audio_eng.SetOcclusionQuery([&war_sim](const Vec3& listener, const Vec3& source) -> float {
            return war_sim.QueryAcousticOcclusion(listener, source);
        });
        audio_eng.SetGroundQuery([&war_sim](const Vec3& feet) { return war_sim.QueryGround(feet); });
        audio_eng.SetWayRoundQuery([&war_sim](const Vec3& ears, const Vec3& source) { return war_sim.QueryWayRound(ears, source); });
        if (!cfg.sound_demo.empty() && !audio_eng.StartTcSoundDemo(cfg.sound_demo)) std::printf("[TC sound] no demo '%s' here\n", cfg.sound_demo.c_str());
        if (!cfg.sound_log.empty() && !audio_eng.UsesTcSounds()) std::printf("[TC sound] nothing to log on this level\n");
    }
    if (!auto_capture) {
        want_picture_size(hwnd, options_state.picture.width, options_state.picture.height);
        if (options_state.fullscreen) set_fullscreen(hwnd, true);
    }
    getting_ready.Next("sizes of the screen");
    const std::vector<std::array<uint16_t, 2>> screen_sizes = screen_sizes_of(hwnd);
    getting_ready.Next("menu");
    TcColorblindOn() = options_state.picture.colorblind;

    ui::MenuSystem menu_system;
    menu_system.SetMatchConfig(active_match);
    menu_system.SetOptions(options_state);
    DeployRequest initial_deploy;
    initial_deploy.team = 1;
    initial_deploy.kit = cfg.initial_kit;
    initial_deploy.spy = cfg.initial_spy;
    initial_deploy.cp_index = 0;
    initial_deploy.team = static_cast<uint8_t>(1u + SideIndex(cfg.initial_team));
    initial_deploy.loadout = active_loadouts;
    initial_deploy.loadout.SetTcRules(PlaysTcRules(level));
    apply_cli_loadout(cfg, initial_deploy);
    if (cfg.test_e2e == "laser_hipfire" || cfg.test_e2e == "laser_ads" || cfg.test_e2e == "laser_sprint") {
        initial_deploy.kit = KitId::Assault;
        auto& assault_sel = initial_deploy.loadout.for_kit(KitId::Assault);
        assault_sel.optic = OpticAttachment::Acog4x;
        assault_sel.barrel = BarrelAttachment::Suppressor;
        assault_sel.underbarrel = UnderbarrelAttachment::LaserSight;
    } else if (cfg.test_e2e == "reload_ads_align") {
        initial_deploy.kit = KitId::Assault;
        initial_deploy.loadout.for_kit(KitId::Assault).optic = OpticAttachment::Acog4x;
    } else if (cfg.test_e2e == "engineer_kit_slots") {
        initial_deploy.kit = KitId::AntiTank;
        initial_deploy.loadout.for_kit(KitId::AntiTank) = DefaultKitLoadout(KitId::AntiTank);
    } else if (cfg.test_e2e == "recoil_fire") {
        initial_deploy.kit = KitId::Assault;
        auto& assault_sel = initial_deploy.loadout.for_kit(KitId::Assault);
        assault_sel = DefaultKitLoadout(KitId::Assault);
        assault_sel.optic = OpticAttachment::EOTech552;
    } else if (cfg.test_e2e == "scope_10x_lod") {
        initial_deploy.kit = KitId::Sniper;
        auto& sniper_sel = initial_deploy.loadout.for_kit(KitId::Sniper);
        sniper_sel = DefaultKitLoadout(KitId::Sniper);
        sniper_sel.primary_weapon_id = static_cast<uint16_t>(PrimaryWeaponId::KitDefault); // Force M40A5 bolt-action sniper rifle (ignore INI override)
        sniper_sel.optic = OpticAttachment::RifleScope8x;
        sniper_sel.barrel = BarrelAttachment::HeavyBarrel;
    }
    const bool cli_optic = std::any_of(cfg.cli_loadout.begin(), cfg.cli_loadout.end(), [](const auto& f) { return f.first == "optic"; });
    if (cfg.scope_immediate && !cli_optic && cfg.test_e2e != "scope_10x_lod") {
        initial_deploy.loadout.for_kit(initial_deploy.kit).optic = OpticAttachment::RifleScope8x;
    }
    menu_system.SetDeploySelection(initial_deploy);
    ItemGallery gallery;
    if (!cfg.gallery.empty()) gallery.Start(cfg.gallery, initial_deploy);

    bool e2e_use_fixed_cam = false;
    Vec3 e2e_cam_eye{};
    Vec3 e2e_cam_target{};
    float e2e_cam_fov = 60.0f;
    float e2e_cam_near = 0.20f;
    int32_t e2e_target_veh_id = -1;
    uint8_t e2e_veh_cam_mode = 0; // 0=none, 1=aircraft_walkaround_interior, 2=aircraft_pylons

    AppScreen current_screen = cfg.initial_screen;
    bool is_multiplayer = false;
    bool pending_mp_connect = false;
    bool pending_auto_deploy_mp = false;
    MatchConfig guest_match; // what the server was playing when we came in
    std::string mp_target_ip = "127.0.0.1";
    uint16_t mp_target_port = net::kDefaultGamePort;
    float host_auto_join_delay = 0.0f;
    float host_wait = 0.0f; // how much longer the server started from the menu may take until it answers
    std::string status_banner;
    float loading_progress = 0.0f;
    std::string loading_status;

    std::vector<ServerListing> discovered_servers;
    PROCESS_INFORMATION hosted_server_pi{};
    bool has_hosted_server = false;
    WaterVistaCam sprint15_water_cam{};

    // Wave B R2: In-game [ALL]/[TEAM]/[SQUAD] chat state (J/Enter = ALL, K = TEAM, L = SQUAD, Tab = Cycle)
    float app_time_sec = 0.0f;
    float last_sp_sim_time_sec = 0.0f;
    bool chat_open = false;
    uint8_t chat_channel = 0u; // 0=ALL, 1=TEAM, 2=SQUAD
    std::string chat_input;
    uint32_t server_lines_read = 0u;
    std::vector<std::string> local_chat_log;
    std::vector<float> local_chat_times;
    auto push_chat_line = [&](const std::string& line) {
        if (line.empty()) return;
        local_chat_log.push_back(line);
        local_chat_times.push_back(is_multiplayer ? app_time_sec : last_sp_sim_time_sec);
        while (local_chat_log.size() > 10u) {
            local_chat_log.erase(local_chat_log.begin());
            local_chat_times.erase(local_chat_times.begin());
        }
    };
    // While an AI player thinks with this computer's graphics card, the game draws no more pictures than the screen shows
    bool shares_card = false;
    const auto apply_picture = [&] {
        OptionsState o = options_state;
        o.picture.vertical_sync = o.picture.vertical_sync || shares_card;
        renderer.ApplyOptions(o);
    };
    // Between two ticks: whoever plays through the door for AI players. A match of one's own begins with its deploy screen and ends in a menu
    const auto keep_ai_players = [&] {
        switch (current_screen) {
        case AppScreen::DeployScreen: case AppScreen::Playing: case AppScreen::DeathCam: case AppScreen::PauseMenu: case AppScreen::RoundEnd: own_match = true; break;
        case AppScreen::Options: break; // of either
        default: own_match = false; break;
        }
        const bool elsewhere = is_multiplayer || host_auto_join_delay > 0.0f || host_wait > 0.0f;
        ai_players.Keep(options_state.ai, war_sim, own_match && !elsewhere && PlaysTcRules(active_match) ? &active_match : nullptr, elsewhere ? mp_target_ip : std::string{});
        if (std::exchange(shares_card, ai_players.ThinksHere()) != ai_players.ThinksHere()) apply_picture();
    };
    auto reset_chat_state = [&]() {
        local_chat_log.clear();
        local_chat_times.clear();
        chat_input.clear();
        chat_open = false;
        last_sp_sim_time_sec = 0.0f;
    };
    if (cfg.chat_demo) {
        push_chat_line("[ALL] Alpha-1: Pushing Subway Entrance from Park North!");
        push_chat_line("[TEAM] Bravo-2: Hold Ticket Hall escalators, M-COM A armed!");
        push_chat_line("[SQUAD] SquadLead: Need ammo crate on Platform C.");
    }

    bool preset_use_fixed_cam = false;
    bool preset3_reaimed_live = false;
    Vec3 preset_cam_eye{};
    Vec3 preset_cam_target{};
    float preset_cam_fov = 66.0f;
    float preset_cam_near = 0.25f;
    AudioEnvZone preset_audio_zone = AudioEnvZone::Open;
    sim::StaticCollider preset_collider;
    bool preset_collider_built = false;

    struct BreachPlankTarget {
        uint32_t placement_idx = 0u;
        Vec3 center{};
        uint32_t attempts = 0u;
        bool skipped = false;
    };
    std::vector<BreachPlankTarget> breach_targets;
    uint32_t breach_done_frame = UINT32_MAX;
    bool breach_capture_done = false;

    auto apply_camera_preset_choice = [&](int32_t preset_idx, const std::vector<SoldierInstance>* live_soldiers) {
        preset_use_fixed_cam = false;
        if (cfg.has_camera_pos) {
            preset_cam_eye = cfg.camera_pos_override;
            preset_cam_target = cfg.has_camera_look
                ? cfg.camera_look_override
                : (preset_cam_eye + Vec3{0.0f, -0.15f, -12.0f});
            preset_cam_fov = 68.0f;
            preset_cam_near = 0.20f;
            preset_audio_zone = (level.terrain.valid() &&
                                 preset_cam_eye.y < level.terrain.sample_height(preset_cam_eye.x, preset_cam_eye.z) - 1.0f)
                ? AudioEnvZone::Interior
                : AudioEnvZone::UrbanCanyon;
            preset_use_fixed_cam = true;
            return;
        }
        if (preset_idx < 0) return;

        const bool is_subway_map =
            (to_lower_str(level.map_name).find("mp_subway") != std::string::npos);

        if (is_subway_map && (preset_idx == 0 || preset_idx == 3 || (preset_idx >= 10 && preset_idx <= 22))) {
            if (!preset_collider_built) {
                preset_collider.Build(level);
                preset_collider.SetTerrain(&level.terrain);
                preset_collider_built = true;
            }

            auto ray_clear_5 = [&](const Vec3& eye, const Vec3& tgt, float min_forward_clear, float& out_min_dist) -> bool {
                const Vec3 fwd = normalize(tgt - eye, {0.0f, 0.0f, 1.0f});
                const Vec3 rgt = normalize(cross({0.0f, 1.0f, 0.0f}, fwd), {1.0f, 0.0f, 0.0f});
                const Vec3 up = normalize(cross(fwd, rgt), {0.0f, 1.0f, 0.0f});

                float rt = 1.0f;
                Vec3 rn{};
                if (preset_collider.RaycastSegment(eye, eye - fwd * 0.85f, rt, rn)) {
                    return false;
                }

                const float max_probe = 28.0f;
                const Vec3 offsets[5] = {
                    {0.0f, 0.0f, 0.0f},
                    rgt * 0.50f,
                    rgt * -0.50f,
                    up * 0.35f,
                    up * -0.35f
                };
                out_min_dist = max_probe;
                for (const Vec3& off : offsets) {
                    const Vec3 o = eye + off;
                    float ht = 1.0f;
                    Vec3 hn{};
                    if (preset_collider.RaycastSegment(o, o + fwd * max_probe, ht, hn)) {
                        const float dist = ht * max_probe;
                        if (dist < out_min_dist) out_min_dist = dist;
                    }
                }
                return out_min_dist >= min_forward_clear;
            };

            auto collect_ug_soldiers = [&]() -> std::vector<Vec3> {
                RenderFrameData snap_frame{};
                const std::vector<SoldierInstance>* src_soldiers = live_soldiers;
                if (!src_soldiers && !is_multiplayer) {
                    war_sim.BuildRenderFrame(snap_frame);
                    src_soldiers = &snap_frame.soldiers;
                }
                std::vector<Vec3> out;
                if (src_soldiers) {
                    out.reserve(src_soldiers->size());
                    for (const auto& s : *src_soldiers) {
                        if ((s.team_and_flags & (1u << 6)) != 0u || s.hp_frac <= 0.0f) continue;
                        out.push_back(s.pos);
                    }
                }
                return out;
            };

            if (preset_idx >= 10 && preset_idx <= 22) {
                struct SubwayCamCandidate {
                    Vec3 eye;
                    Vec3 tgt;
                    float fov = 68.0f;
                    AudioEnvZone zone = AudioEnvZone::Interior;
                    float min_clear = 4.0f;
                    bool require_ceiling = false;
                };

                auto eval_candidates = [&](const std::vector<SubwayCamCandidate>& cands,
                                           Vec3& out_eye, Vec3& out_tgt, float& out_fov, AudioEnvZone& out_zone) {
                    const std::vector<Vec3> soldiers = collect_ug_soldiers();
                    float best_score = -1e9f;
                    out_eye = cands.front().eye;
                    out_tgt = cands.front().tgt;
                    out_fov = cands.front().fov;
                    out_zone = cands.front().zone;

                    for (const auto& c : cands) {
                        Vec3 eye = c.eye;
                        Vec3 feet = {eye.x, eye.y - 1.65f, eye.z};
                        preset_collider.ResolveCircleXZ(feet, 0.50f, 1.75f);
                        eye.x = feet.x;
                        eye.z = feet.z;

                        const Vec3 fwd = normalize(c.tgt - eye, {0.0f, 0.0f, 1.0f});
                        float bt = 1.0f;
                        Vec3 bn{};
                        if (preset_collider.RaycastSegment(eye, eye - fwd * 0.70f, bt, bn)) {
                            continue;
                        }
                        if (c.require_ceiling) {
                            float ct = 1.0f;
                            Vec3 cn{};
                            if (!preset_collider.RaycastSegment(eye, eye + Vec3{0.0f, 10.0f, 0.0f}, ct, cn)) {
                                continue;
                            }
                        }

                        float min_d = 0.0f;
                        if (!ray_clear_5(eye, c.tgt, c.min_clear, min_d)) {
                            continue;
                        }

                        float light_score = 0.0f;
                        const Vec3 focus = eye + fwd * std::min(10.0f, min_d * 0.6f);
                        for (const auto& sl : level.static_lights) {
                            if (distance(sl.pos, focus) <= 26.0f) {
                                light_score += sl.intensity * 1.5f;
                            }
                        }

                        uint32_t vis_soldiers = 0u;
                        for (const Vec3& sp : soldiers) {
                            if (std::fabs(sp.y - (eye.y - 1.65f)) > 7.5f) continue;
                            const Vec3 dvec = sp - eye;
                            const float dist = length(dvec);
                            if (dist < 2.0f || dist > 55.0f) continue;
                            if (dot(dvec / dist, fwd) < 0.50f) continue;
                            if (preset_collider.HasLineOfSight(eye, sp + Vec3{0.0f, 1.30f, 0.0f})) {
                                ++vis_soldiers;
                            }
                        }

                        const float score = min_d + light_score + 60.0f * static_cast<float>(vis_soldiers);
                        if (score > best_score) {
                            best_score = score;
                            out_eye = eye;
                            out_tgt = c.tgt;
                            out_fov = c.fov;
                            out_zone = c.zone;
                        }
                    }
                    std::printf("[Turncoat] Wave B.3 Preset %d Metro camera: eye=(%.2f,%.2f,%.2f) tgt=(%.2f,%.2f,%.2f) score=%.1f\n",
                                preset_idx, out_eye.x, out_eye.y, out_eye.z,
                                out_tgt.x, out_tgt.y, out_tgt.z, best_score);
                };

                if (preset_idx == 10) {
                    // Locker Room & Interior Doorways (PI[36..39] around (54..72, 59.26, -47..-38))
                    std::vector<SubwayCamCandidate> cands = {
                        { {61.75f, 60.95f, -51.0f}, {61.55f, 60.45f, -38.7f}, 72.0f, AudioEnvZone::Interior, 2.8f, true },
                        { {64.80f, 60.95f, -50.6f}, {61.55f, 60.45f, -42.5f}, 74.0f, AudioEnvZone::Interior, 2.8f, true },
                        { {62.00f, 60.95f, -42.6f}, {71.90f, 60.45f, -39.9f}, 72.0f, AudioEnvZone::Interior, 3.5f, true },
                        { {65.40f, 60.95f, -43.0f}, {54.80f, 60.45f, -47.0f}, 74.0f, AudioEnvZone::Interior, 3.5f, true },
                        { {67.20f, 60.95f, -42.5f}, {61.45f, 60.45f, -38.7f}, 72.0f, AudioEnvZone::Interior, 3.5f, true }
                    };
                    eval_candidates(cands, preset_cam_eye, preset_cam_target, preset_cam_fov, preset_audio_zone);
                    preset_cam_near = 0.18f;
                    preset_use_fixed_cam = true;
                    return;
                }

                if (preset_idx == 11) {
                    // Restored US Park Entrance & Stairwell (parkentranceundestroyed_mesh: solid stone stairs & colonnade, zero void)
                    std::vector<SubwayCamCandidate> cands = {
                        { {14.0f, 71.2f, 102.0f}, {27.0f, 70.6f, 112.0f}, 68.0f, AudioEnvZone::UrbanCanyon, 3.5f, false },
                        { {26.0f, 72.6f, 122.0f}, {28.0f, 70.0f,  98.0f}, 68.0f, AudioEnvZone::UrbanCanyon, 4.0f, false },
                        { {32.0f, 72.2f, 114.0f}, {25.0f, 69.8f,  98.0f}, 68.0f, AudioEnvZone::UrbanCanyon, 4.0f, false }
                    };
                    eval_candidates(cands, preset_cam_eye, preset_cam_target, preset_cam_fov, preset_audio_zone);
                    preset_cam_near = 0.22f;
                    preset_use_fixed_cam = true;
                    return;
                }

                if (preset_idx == 12) {
                    // US Service Tunnel Portal (servicetunnel_startsegment_mesh: looking down sealed concrete service tunnel)
                    std::vector<SubwayCamCandidate> cands = {
                        { {-16.8f, 63.1f, 81.5f}, {-16.4f, 62.3f, 66.0f}, 70.0f, AudioEnvZone::Interior, 1.5f, false },
                        { {-16.4f, 62.8f, 78.0f}, {-16.2f, 62.2f, 64.0f}, 70.0f, AudioEnvZone::Interior, 1.5f, false },
                        { {-15.0f, 63.1f, 79.0f}, {-17.0f, 62.3f, 66.0f}, 70.0f, AudioEnvZone::Interior, 1.5f, false }
                    };
                    eval_candidates(cands, preset_cam_eye, preset_cam_target, preset_cam_fov, preset_audio_zone);
                    preset_cam_near = 0.20f;
                    preset_use_fixed_cam = true;
                    return;
                }

                if (preset_idx == 13) {
                    // Tunnel Interior & South Ticket Hall (fb_z=-480..-454, clean dry floor, zero sign obstruction, zero terrain poke)
                    std::vector<SubwayCamCandidate> cands = {
                        { {84.5f, 66.4f, -238.0f}, {84.5f, 65.9f, -206.0f}, 72.0f, AudioEnvZone::Interior, 8.0f, true },
                        { {76.5f, 66.4f, -236.0f}, {84.5f, 65.9f, -206.0f}, 72.0f, AudioEnvZone::Interior, 8.0f, true },
                        { {92.5f, 66.4f, -236.0f}, {84.5f, 65.9f, -206.0f}, 72.0f, AudioEnvZone::Interior, 8.0f, true },
                        { {84.5f, 66.4f, -225.0f}, {84.5f, 65.8f, -184.0f}, 72.0f, AudioEnvZone::Interior, 8.0f, true },
                        { {80.0f, 66.4f, -252.0f}, {86.0f, 65.9f, -214.0f}, 72.0f, AudioEnvZone::Interior, 8.0f, true }
                    };
                    eval_candidates(cands, preset_cam_eye, preset_cam_target, preset_cam_fov, preset_audio_zone);
                    preset_cam_near = 0.20f;
                    preset_use_fixed_cam = true;
                    return;
                }

                if (preset_idx == 14) {
                    // Destructible Entry Boards spanning open Metro doorways/corridors
                    struct BarCenter { Vec3 c; uint32_t pi; bool is_wooden; };
                    std::vector<BarCenter> bars;
                    std::vector<uint8_t> is_board_pi(level.static_placements.size(), 0u);
                    for (uint32_t pi = 0u; pi < static_cast<uint32_t>(level.static_placements.size()); ++pi) {
                        const auto& sp = level.static_placements[pi];
                        if (sp.collider_only || sp.mesh_id < 0 || static_cast<size_t>(sp.mesh_id) >= level.meshes.size()) continue;
                        const std::string plo = to_lower_str(sp.mesh_path);
                        const bool is_wooden = (plo.find("woodenboard") != std::string::npos);
                        const bool is_osb = (plo.find("osbboard") != std::string::npos);
                        if (!is_wooden && !is_osb) continue;
                        const auto& mb = level.meshes[static_cast<size_t>(sp.mesh_id)].bounds;
                        Vec3 bmin{1e30f, 1e30f, 1e30f}, bmax{-1e30f, -1e30f, -1e30f};
                        for (int ci = 0; ci < 8; ++ci) {
                            const Vec3 lc{(ci & 1) ? mb.max_pt.x : mb.min_pt.x,
                                          (ci & 2) ? mb.max_pt.y : mb.min_pt.y,
                                          (ci & 4) ? mb.max_pt.z : mb.min_pt.z};
                            const Vec3 wc = sp.transform.transform_point(lc);
                            bmin.x = std::min(bmin.x, wc.x); bmin.y = std::min(bmin.y, wc.y); bmin.z = std::min(bmin.z, wc.z);
                            bmax.x = std::max(bmax.x, wc.x); bmax.y = std::max(bmax.y, wc.y); bmax.z = std::max(bmax.z, wc.z);
                        }
                        bars.push_back({(bmin + bmax) * 0.5f, pi, is_wooden});
                        is_board_pi[pi] = 1u;
                    }

                    auto trace_through_boards = [&](const Vec3& orig_start, const Vec3& seg_end,
                                                    int32_t target_pi, bool& out_blocked_before_target) -> bool {
                        out_blocked_before_target = false;
                        const Vec3 dir = normalize(seg_end - orig_start, {0.0f, 0.0f, 1.0f});
                        Vec3 cur = orig_start;
                        for (int step = 0; step < 5; ++step) {
                            if (distance(cur, seg_end) <= 0.10f) return true;
                            float ht = 1.0f;
                            Vec3 hn{};
                            int32_t hp = -1;
                            if (!preset_collider.RaycastStaticAndTerrain(cur, seg_end, ht, hn, &hp, true, true)) {
                                return true;
                            }
                            if (target_pi >= 0 && hp == target_pi) {
                                return true;
                            }
                            if (hp >= 0 && static_cast<size_t>(hp) < is_board_pi.size() && is_board_pi[static_cast<size_t>(hp)] != 0u) {
                                cur = lerp(cur, seg_end, ht) + dir * 0.12f;
                                continue;
                            }
                            out_blocked_before_target = true;
                            return false;
                        }
                        out_blocked_before_target = true;
                        return false;
                    };

                    // Pick viewpoints facing open-corridor Metro entry barricade clusters (never wall-leaning boards)
                    float best_score = -1e9f;
                    Vec3 best_eye = {66.76f, 59.94f, -3.45f};
                    Vec3 best_tgt = {61.10f, 59.76f, 2.21f};
                    for (const auto& b : bars) {
                        // Prefer underground/Metro entry boards (y in [57.5..64], z > -120)
                        if (b.c.y < 57.5f || b.c.y > 64.0f || b.c.z < -120.0f) continue;
                        for (float dist : {5.8f, 7.2f, 8.8f}) {
                            for (int a = 0; a < 16; ++a) {
                                const float ang = static_cast<float>(a) * (kTwoPi / 16.0f);
                                const float sx = b.c.x + std::cos(ang) * dist;
                                const float sz = b.c.z + std::sin(ang) * dist;
                                float fy = 0.0f;
                                if (!preset_collider.SampleWalkableSurface(sx, sz, b.c.y + 0.5f, 2.5f, fy)) continue;
                                if (std::fabs(fy - (b.c.y - 1.85f)) > 1.8f) continue;
                                Vec3 feet{sx, fy, sz};
                                if (preset_collider.ResolveCircleXZ(feet, 0.50f, 1.75f)) continue;
                                const Vec3 eye{feet.x, fy + 1.68f, feet.z};
                                const Vec3 fwd = normalize(b.c - eye, {0.0f, 0.0f, 1.0f});
                                const Vec3 rgt = normalize(cross({0.0f, 1.0f, 0.0f}, fwd), {1.0f, 0.0f, 0.0f});
                                float bt = 1.0f; Vec3 bn{};
                                if (preset_collider.RaycastSegment(eye, eye - fwd * 0.8f, bt, bn)) continue;

                                // Forward sightline from eye must first hit a board (not a wall/pillar)
                                float ht = 1.0f; Vec3 hn{}; int32_t hpidx = -1;
                                const Vec3 ray_end = eye + fwd * (dist + 2.0f);
                                if (!preset_collider.RaycastStaticAndTerrain(eye, ray_end, ht, hn, &hpidx, true, true)) continue;
                                if (hpidx < 0 || static_cast<size_t>(hpidx) >= is_board_pi.size() || is_board_pi[static_cast<size_t>(hpidx)] == 0u) continue;

                                // Verify open corridor/doorway BEHIND the board plane (reject boards leaning against solid concrete walls)
                                Vec3 behind_start = lerp(eye, ray_end, ht) + fwd * 0.15f;
                                const Vec3 behind_end = behind_start + fwd * 20.0f;
                                float behind_clear = 20.0f;
                                for (int bstep = 0; bstep < 4; ++bstep) {
                                    float bht = 1.0f; Vec3 bhn{}; int32_t bhp = -1;
                                    if (!preset_collider.RaycastStaticAndTerrain(behind_start, behind_end, bht, bhn, &bhp, true, true)) {
                                        behind_clear = 20.0f;
                                        break;
                                    }
                                    if (bhp >= 0 && static_cast<size_t>(bhp) < is_board_pi.size() && is_board_pi[static_cast<size_t>(bhp)] != 0u) {
                                        behind_start = lerp(behind_start, behind_end, bht) + fwd * 0.15f;
                                        continue;
                                    }
                                    behind_clear = distance(b.c, lerp(behind_start, behind_end, bht));
                                    break;
                                }
                                if (behind_clear < 6.0f) continue;

                                // Lateral framing rays shouldn't clip into a foreground concrete column
                                bool blocked_l = false, blocked_r = false;
                                trace_through_boards(eye, b.c - rgt * 0.55f, -1, blocked_l);
                                trace_through_boards(eye, b.c + rgt * 0.55f, -1, blocked_r);
                                if (blocked_l && blocked_r) continue;

                                uint32_t vis_bars = 0u;
                                for (const auto& b2 : bars) {
                                    const Vec3 dv = b2.c - eye;
                                    const float d = length(dv);
                                    if (d < 1.5f || d > 16.0f) continue;
                                    if (dot(dv / d, fwd) < 0.72f) continue;
                                    bool blk = false;
                                    if (trace_through_boards(eye, b2.c, static_cast<int32_t>(b2.pi), blk)) {
                                        ++vis_bars;
                                    }
                                }
                                float light_score = 0.0f;
                                for (const auto& sl : level.static_lights) {
                                    if (distance(sl.pos, b.c) <= 24.0f || distance(sl.pos, b.c + fwd * 6.0f) <= 18.0f) {
                                        light_score += sl.intensity;
                                    }
                                }
                                const float sc = (b.is_wooden ? 30.0f : 0.0f)
                                               + std::min(behind_clear, 20.0f) * 3.0f
                                               + static_cast<float>(vis_bars) * 18.0f
                                               + dist * 0.8f
                                               + light_score;
                                if (sc > best_score) {
                                    best_score = sc;
                                    best_eye = eye;
                                    best_tgt = b.c;
                                }
                            }
                        }
                    }
                    preset_cam_eye = best_eye;
                    preset_cam_target = best_tgt;
                    preset_cam_fov = 68.0f;
                    preset_cam_near = 0.20f;
                    preset_audio_zone = AudioEnvZone::Interior;
                    preset_use_fixed_cam = true;
                    std::printf("[Turncoat] Wave B.3 Preset 14 Barricades camera: eye=(%.2f,%.2f,%.2f) tgt=(%.2f,%.2f,%.2f) score=%.1f\n",
                                preset_cam_eye.x, preset_cam_eye.y, preset_cam_eye.z,
                                preset_cam_target.x, preset_cam_target.y, preset_cam_target.z, best_score);
                    return;
                }

                if (preset_idx == 15) {
                    // Bots Navigating Multi-Floor Metro (Escalators, Stuck Trains, Doorways, Platforms)
                    std::vector<SubwayCamCandidate> cands = {
                        { {71.5f, 61.2f,  -96.0f}, {63.5f, 60.4f, -118.0f}, 72.0f, AudioEnvZone::Interior, 5.0f, true },
                        { {74.0f, 61.2f,  -62.0f}, {76.0f, 62.5f,  -88.0f}, 70.0f, AudioEnvZone::Interior, 5.0f, true },
                        { {76.5f, 61.5f,  -70.0f}, {77.5f, 62.6f,  -96.0f}, 70.0f, AudioEnvZone::Interior, 5.0f, true },
                        { {84.5f, 65.9f, -210.0f}, {84.5f, 62.2f, -182.0f}, 72.0f, AudioEnvZone::Interior, 5.0f, true },
                        { {76.0f, 61.6f,  -92.0f}, {80.0f, 62.2f, -112.0f}, 70.0f, AudioEnvZone::Interior, 5.0f, true },
                        { {65.5f, 61.2f, -102.0f}, {62.5f, 60.4f, -124.0f}, 70.0f, AudioEnvZone::Interior, 5.0f, true }
                    };
                    eval_candidates(cands, preset_cam_eye, preset_cam_target, preset_cam_fov, preset_audio_zone);
                    preset_cam_near = 0.20f;
                    preset_use_fixed_cam = true;
                    return;
                }

                if (preset_idx == 16) {
                    // Metro Audit Preset 16: Cafe North (Flag A plaza, Parisian cafe storefronts & South Ticket Hall exit)
                    std::vector<SubwayCamCandidate> cands = {
                        { {82.5f, 66.4f, -308.0f}, {84.0f, 66.2f, -268.0f}, 70.0f, AudioEnvZone::UrbanCanyon, 4.0f, false },
                        { {88.0f, 66.4f, -296.0f}, {76.0f, 66.2f, -262.0f}, 70.0f, AudioEnvZone::UrbanCanyon, 4.0f, false },
                        { {76.0f, 66.4f, -274.0f}, {86.0f, 65.8f, -314.0f}, 70.0f, AudioEnvZone::UrbanCanyon, 4.0f, false },
                        { {84.0f, 66.6f, -252.0f}, {83.0f, 65.8f, -308.0f}, 70.0f, AudioEnvZone::UrbanCanyon, 4.0f, false }
                    };
                    eval_candidates(cands, preset_cam_eye, preset_cam_target, preset_cam_fov, preset_audio_zone);
                    preset_cam_near = 0.20f;
                    preset_use_fixed_cam = true;
                    return;
                }

                if (preset_idx == 17) {
                    // Metro Audit Preset 17: Cafe South / RU Street (graded lower street deck, delivery vans, RU HQ & open skyline)
                    std::vector<SubwayCamCandidate> cands = {
                        { {83.5f, 62.6f, -342.0f}, {83.7f, 62.0f, -392.0f}, 70.0f, AudioEnvZone::UrbanCanyon, 4.0f, false },
                        { {88.0f, 63.2f, -334.0f}, {82.0f, 61.8f, -385.0f}, 70.0f, AudioEnvZone::UrbanCanyon, 4.0f, false },
                        { {76.0f, 63.0f, -356.0f}, {86.0f, 62.2f, -398.0f}, 70.0f, AudioEnvZone::UrbanCanyon, 4.0f, false },
                        { {84.0f, 64.6f, -386.0f}, {83.0f, 62.5f, -336.0f}, 70.0f, AudioEnvZone::UrbanCanyon, 4.0f, false }
                    };
                    eval_candidates(cands, preset_cam_eye, preset_cam_target, preset_cam_fov, preset_audio_zone);
                    preset_cam_near = 0.20f;
                    preset_use_fixed_cam = true;
                    return;
                }

                if (preset_idx == 18) {
                    // Metro Audit Preset 18: Collapsed park crater & main tunnel mouth
                    std::vector<SubwayCamCandidate> cands = {
                        { { 2.5f, 71.2f,  98.0f}, { 0.5f, 64.5f,  74.0f}, 70.0f, AudioEnvZone::UrbanCanyon, 3.0f, false },
                        { {-5.0f, 71.4f,  96.0f}, { 2.0f, 64.5f,  74.0f}, 70.0f, AudioEnvZone::UrbanCanyon, 3.0f, false },
                        { { 6.5f, 71.4f,  95.0f}, {-1.0f, 64.5f,  74.0f}, 70.0f, AudioEnvZone::UrbanCanyon, 3.0f, false },
                        { { 0.5f, 62.2f,  66.0f}, { 0.5f, 68.5f,  92.0f}, 70.0f, AudioEnvZone::Interior,    3.0f, false }
                    };
                    eval_candidates(cands, preset_cam_eye, preset_cam_target, preset_cam_fov, preset_audio_zone);
                    preset_cam_near = 0.20f;
                    preset_use_fixed_cam = true;
                    return;
                }

                if (preset_idx == 19) {
                    // Metro Audit Preset 19: Park Pond (localized water surface sub_park_reflecting_pond_mesh / sub_park_pond_water_mesh, unobstructed shore angle)
                    std::vector<SubwayCamCandidate> cands = {
                        { {-79.0f, 69.6f, 249.5f}, {-79.0f, 65.2f, 266.0f}, 68.0f, AudioEnvZone::Open, 4.0f, false },
                        { {-64.0f, 69.6f, 255.0f}, {-79.0f, 65.2f, 266.0f}, 68.0f, AudioEnvZone::Open, 4.0f, false },
                        { {-24.0f, 71.2f, 174.0f}, {-24.0f, 67.2f, 188.0f}, 68.0f, AudioEnvZone::Open, 4.0f, false },
                        { { -8.5f, 71.2f, 177.5f}, {-25.0f, 67.2f, 188.0f}, 68.0f, AudioEnvZone::Open, 4.0f, false }
                    };
                    eval_candidates(cands, preset_cam_eye, preset_cam_target, preset_cam_fov, preset_audio_zone);
                    preset_cam_near = 0.22f;
                    preset_use_fixed_cam = true;
                    return;
                }

                if (preset_idx == 20) {
                    // Metro Audit Preset 20: Escalators Down (Ticket Hall mezzanine looking down escalators toward Platforms)
                    std::vector<SubwayCamCandidate> cands = {
                        { {84.5f, 66.2f, -196.0f}, {82.5f, 61.5f, -162.0f}, 72.0f, AudioEnvZone::Interior, 4.0f, true },
                        { {76.0f, 66.2f, -194.0f}, {76.0f, 61.5f, -160.0f}, 72.0f, AudioEnvZone::Interior, 4.0f, true },
                        { {70.0f, 66.2f, -194.0f}, {70.0f, 61.5f, -160.0f}, 72.0f, AudioEnvZone::Interior, 4.0f, true },
                        { {82.5f, 61.4f, -156.0f}, {84.0f, 64.8f, -190.0f}, 72.0f, AudioEnvZone::Interior, 4.0f, true },
                        { {70.5f, 61.4f, -156.0f}, {70.5f, 64.8f, -190.0f}, 72.0f, AudioEnvZone::Interior, 4.0f, true }
                    };
                    eval_candidates(cands, preset_cam_eye, preset_cam_target, preset_cam_fov, preset_audio_zone);
                    preset_cam_near = 0.20f;
                    preset_use_fixed_cam = true;
                    return;
                }

                if (preset_idx == 21) {
                    // Metro Audit Preset 21: Platform C / Rush M-COMs (textured pillars, overhead metrosigns & train platforms)
                    std::vector<SubwayCamCandidate> cands = {
                        { {64.0f, 61.4f, -142.0f}, {64.0f, 60.8f,  -88.0f}, 72.0f, AudioEnvZone::Interior, 5.0f, true },
                        { {76.0f, 61.4f, -138.0f}, {74.0f, 60.8f,  -86.0f}, 72.0f, AudioEnvZone::Interior, 5.0f, true },
                        { {82.0f, 61.4f, -132.0f}, {76.0f, 60.8f,  -82.0f}, 72.0f, AudioEnvZone::Interior, 5.0f, true },
                        { {68.0f, 61.4f,  -70.0f}, {66.0f, 60.8f, -124.0f}, 72.0f, AudioEnvZone::Interior, 5.0f, true },
                        { {80.0f, 61.4f,  -76.0f}, {76.0f, 60.8f, -128.0f}, 72.0f, AudioEnvZone::Interior, 5.0f, true }
                    };
                    eval_candidates(cands, preset_cam_eye, preset_cam_target, preset_cam_fov, preset_audio_zone);
                    preset_cam_near = 0.20f;
                    preset_use_fixed_cam = true;
                    return;
                }

                if (preset_idx == 22) {
                    // Metro Audit Preset 22: Rush Sector 0 M-COM Close-Up (3D M-COM A/B chassis + beacon + grounded combat)
                    Vec3 mcom_a = { 6.00f, 70.92f, 100.00f };
                    Vec3 mcom_b = { -18.00f, 69.75f, 100.00f };
                    if (!is_multiplayer) {
                        RenderFrameData rsnap{};
                        war_sim.BuildRenderFrame(rsnap);
                        if (rsnap.hud.rush_mcom_count >= 2u) {
                            mcom_a = rsnap.hud.rush_mcoms[0].pos;
                            mcom_b = rsnap.hud.rush_mcoms[1].pos;
                        }
                    }
                    std::vector<SubwayCamCandidate> cands = {
                        { { mcom_a.x - 4.5f, mcom_a.y + 2.2f, mcom_a.z + 12.0f }, { mcom_a.x, mcom_a.y + 0.9f, mcom_a.z }, 68.0f, AudioEnvZone::UrbanCanyon, 3.5f, false },
                        { { mcom_a.x + 5.5f, mcom_a.y + 2.2f, mcom_a.z + 11.5f }, { mcom_a.x, mcom_a.y + 0.9f, mcom_a.z }, 68.0f, AudioEnvZone::UrbanCanyon, 3.5f, false },
                        { { mcom_b.x + 4.5f, mcom_b.y + 2.2f, mcom_b.z + 12.0f }, { mcom_b.x, mcom_b.y + 0.9f, mcom_b.z }, 68.0f, AudioEnvZone::UrbanCanyon, 3.5f, false },
                        { { mcom_b.x - 5.5f, mcom_b.y + 2.2f, mcom_b.z + 11.5f }, { mcom_b.x, mcom_b.y + 0.9f, mcom_b.z }, 68.0f, AudioEnvZone::UrbanCanyon, 3.5f, false }
                    };
                    eval_candidates(cands, preset_cam_eye, preset_cam_target, preset_cam_fov, preset_audio_zone);
                    preset_cam_near = 0.20f;
                    preset_use_fixed_cam = true;
                    return;
                }
            }

            if (preset_idx == 0) {
                if (!is_multiplayer) war_sim.SetCameraPreset(0);
                if (cfg.mode == GameMode::Rush) {
                    Vec3 mcom_a = { 6.00f, 70.92f, 100.00f };
                    Vec3 mcom_b = { -18.00f, 69.75f, 100.00f };
                    if (!is_multiplayer) {
                        RenderFrameData rsnap{};
                        war_sim.BuildRenderFrame(rsnap);
                        if (rsnap.hud.rush_mcom_count >= 2u) {
                            mcom_a = rsnap.hud.rush_mcoms[0].pos;
                            mcom_b = rsnap.hud.rush_mcoms[1].pos;
                        }
                    }
                    struct RushSeed { float x; float z; Vec3 tgt; };
                    const RushSeed rush_seeds[] = {
                        { mcom_a.x - 4.0f, mcom_a.z + 12.5f, { mcom_a.x, mcom_a.y + 0.85f, mcom_a.z } },
                        { mcom_a.x + 5.0f, mcom_a.z + 12.0f, { mcom_a.x, mcom_a.y + 0.85f, mcom_a.z } },
                        { mcom_b.x + 4.0f, mcom_b.z + 12.5f, { mcom_b.x, mcom_b.y + 0.85f, mcom_b.z } },
                        { mcom_b.x - 5.0f, mcom_b.z + 12.0f, { mcom_b.x, mcom_b.y + 0.85f, mcom_b.z } }
                    };
                    for (const auto& rs : rush_seeds) {
                        const float ty = level.terrain.valid() ? level.terrain.sample_height(rs.x, rs.z) : mcom_a.y;
                        const float gy = preset_collider.SampleSupportHeight(level.terrain, rs.x, rs.z, ty + 2.0f, 3.0f);
                        Vec3 feet = { rs.x, gy, rs.z };
                        preset_collider.ResolveCircleXZ(feet, 0.85f, 2.0f);
                        const Vec3 eye = { feet.x, feet.y + 1.68f, feet.z };
                        float min_d = 0.0f;
                        if (!ray_clear_5(eye, rs.tgt, 8.0f, min_d)) continue;
                        if (!is_multiplayer) {
                            const Vec3 to_tgt = rs.tgt - eye;
                            const float yaw = std::atan2(to_tgt.x, to_tgt.z);
                            const float pitch = std::asin(clamp_val(to_tgt.y / std::max(1.0f, length(to_tgt)), -0.35f, 0.25f));
                            war_sim.SetPlayerPositionHint(feet, yaw, pitch);
                        } else {
                            preset_cam_eye = { feet.x, feet.y + 2.2f, feet.z };
                            preset_cam_target = rs.tgt;
                            preset_cam_fov = 68.0f;
                            preset_cam_near = 0.20f;
                            preset_audio_zone = AudioEnvZone::UrbanCanyon;
                            preset_use_fixed_cam = true;
                        }
                        return;
                    }
                }
                const float fallback_terr_y = level.terrain.valid() ? level.terrain.sample_height(2.0f, 128.0f) : 68.1f;
                struct ParkSeed { float x; float z; float tx; float tz; };
                const ParkSeed seeds[] = {
                    { -12.0f, 122.0f,  2.0f, 72.0f },
                    {  16.0f, 124.0f,  2.0f, 72.0f },
                    {   2.0f, 132.0f,  2.0f, 72.0f },
                    { -24.0f, 114.0f,  4.0f, 68.0f },
                    {  28.0f, 118.0f,  0.0f, 68.0f },
                    {   0.0f, 145.0f,  2.0f, 72.0f }
                };
                bool found = false;
                float best_score = -1.0f;
                Vec3 best_feet = {2.0f, fallback_terr_y, 136.0f};
                Vec3 best_tgt = {2.0f, fallback_terr_y + 1.5f, 72.0f};
                for (const auto& s : seeds) {
                    const float ty = level.terrain.valid() ? level.terrain.sample_height(s.x, s.z) : fallback_terr_y;
                    const float gy = preset_collider.SampleSupportHeight(level.terrain, s.x, s.z, ty + 2.0f, 3.0f);
                    Vec3 feet = {s.x, gy, s.z};
                    preset_collider.ResolveCircleXZ(feet, 0.85f, 2.0f);
                    const Vec3 eye = {feet.x, feet.y + 1.68f, feet.z};
                    const float tty = level.terrain.valid() ? level.terrain.sample_height(s.tx, s.tz) : fallback_terr_y;
                    const Vec3 tgt = {s.tx, tty + 1.5f, s.tz};
                    float min_d = 0.0f;
                    if (!ray_clear_5(eye, tgt, 14.0f, min_d)) continue;
                    float dt_hit = 1.0f;
                    Vec3 dn{};
                    if (preset_collider.RaycastSegment(eye, eye - Vec3{0.0f, 1.0f, 0.0f}, dt_hit, dn)) continue;
                    if (min_d > best_score) {
                        best_score = min_d;
                        best_feet = feet;
                        best_tgt = tgt;
                        found = true;
                    }
                }
                if (!is_multiplayer && found) {
                    const Vec3 eye = {best_feet.x, best_feet.y + 1.68f, best_feet.z};
                    const Vec3 to_tgt = best_tgt - eye;
                    const float yaw = std::atan2(to_tgt.x, to_tgt.z);
                    const float pitch = std::asin(clamp_val(to_tgt.y / std::max(1.0f, length(to_tgt)), -0.35f, 0.25f));
                    war_sim.SetPlayerPositionHint(best_feet, yaw, pitch);
                } else {
                    preset_cam_eye = {best_feet.x, best_feet.y + 4.5f, best_feet.z};
                    preset_cam_target = best_tgt;
                    preset_cam_fov = 66.0f;
                    preset_cam_near = 0.25f;
                    preset_audio_zone = AudioEnvZone::UrbanCanyon;
                    preset_use_fixed_cam = true;
                }
                return;
            }

            if (preset_idx == 3) {
                RenderFrameData snap_frame{};
                const std::vector<SoldierInstance>* src_soldiers = live_soldiers;
                if (!src_soldiers && !is_multiplayer) {
                    war_sim.BuildRenderFrame(snap_frame);
                    src_soldiers = &snap_frame.soldiers;
                }
                std::vector<Vec3> ug_soldiers;
                if (src_soldiers) {
                    ug_soldiers.reserve(src_soldiers->size());
                    for (const auto& s : *src_soldiers) {
                        if ((s.team_and_flags & (1u << 6)) != 0u || s.hp_frac <= 0.0f) continue;
                        const float ty = level.terrain.valid() ? level.terrain.sample_height(s.pos.x, s.pos.z) : 70.0f;
                        if (s.pos.y < ty - 1.2f) {
                            ug_soldiers.push_back(s.pos);
                        }
                    }
                }
                std::vector<Vec3> ug_cps;
                for (const auto& cp : level.control_points) {
                    const float ty = level.terrain.valid() ? level.terrain.sample_height(cp.pos.x, cp.pos.z) : 70.0f;
                    if (cp.pos.y < ty - 1.2f) {
                        ug_cps.push_back(cp.pos);
                    }
                }

                struct ZoneBand {
                    float min_x, max_x, step_x;
                    float min_z, max_z, step_z;
                    float ref_y;
                    Vec3 look_target;
                };
                const ZoneBand bands[] = {
                    { 46.0f, 82.0f, 6.0f,  -78.0f, -54.0f, 6.0f, 63.0f, { 64.0f, 60.8f, -142.0f } },
                    { 46.0f, 82.0f, 6.0f, -148.0f,-124.0f, 6.0f, 63.0f, { 64.0f, 60.8f,  -62.0f } },
                    { 56.0f, 92.0f, 6.0f, -232.0f,-202.0f, 6.0f, 64.5f, { 72.0f, 65.5f, -155.0f } },
                    { 48.0f, 64.0f, 4.0f, -228.0f,-206.0f, 6.0f, 64.5f, { 96.0f, 65.6f, -214.0f } },
                    { 62.0f, 86.0f, 6.0f, -196.0f,-176.0f, 5.0f, 64.5f, { 68.0f, 60.5f, -110.0f } }
                };

                float best_score = -1.0f;
                Vec3 best_eye = {64.0f, 61.3f, -138.0f};
                Vec3 best_tgt = {64.0f, 60.8f, -62.0f};
                float best_roof_dist_m = -1.0f;

                auto evaluate_aim = [&](const Vec3& eye, float floor_y, float roof_dist_m, const Vec3& cand_tgt) {
                    Vec3 aim_tgt = cand_tgt;
                    if (aim_tgt.y > eye.y - 0.10f) {
                        aim_tgt.y = eye.y - 0.10f;
                    }
                    float min_d = 0.0f;
                    if (!ray_clear_5(eye, aim_tgt, 12.0f, min_d)) {
                        return;
                    }
                    const Vec3 fwd = normalize(aim_tgt - eye, {0.0f, 0.0f, 1.0f});
                    const Vec3 fwd_xz = normalize(Vec3{fwd.x, 0.0f, fwd.z}, {0.0f, 0.0f, 1.0f});
                    const Vec3 focus = eye + fwd * 12.0f;
                    float focus_roof_t = 1.0f;
                    Vec3 focus_roof_n{};
                    if (!preset_collider.RaycastSegment(focus, focus + Vec3{0.0f, 10.0f, 0.0f}, focus_roof_t, focus_roof_n)) {
                        return;
                    }
                    float light_score = 0.0f;
                    for (const auto& sl : level.static_lights) {
                        if (distance(sl.pos, focus) <= 28.0f) {
                            light_score += sl.intensity * 1.5f;
                        }
                    }
                    uint32_t vis_soldiers = 0u;
                    for (const Vec3& sp : ug_soldiers) {
                        if (std::fabs(sp.y - floor_y) > 4.5f) continue;
                        const Vec3 delta = sp - eye;
                        const float dist = length(delta);
                        if (dist < 4.5f || dist > 58.0f) continue;
                        const Vec3 dir_xz = normalize(Vec3{delta.x, 0.0f, delta.z}, {0.0f, 0.0f, 1.0f});
                        if (dot(dir_xz, fwd_xz) < 0.72f) continue;
                        if (preset_collider.HasLineOfSight(eye, sp + Vec3{0.0f, 1.35f, 0.0f})) {
                            ++vis_soldiers;
                        }
                    }
                    const float score = min_d + light_score + 25.0f * static_cast<float>(vis_soldiers);
                    if (score > best_score) {
                        best_score = score;
                        best_eye = eye;
                        best_tgt = aim_tgt;
                        best_roof_dist_m = roof_dist_m;
                    }
                };

                for (const auto& b : bands) {
                    for (float x = b.min_x; x <= b.max_x; x += b.step_x) {
                        for (float z = b.min_z; z <= b.max_z; z += b.step_z) {
                            float floor_y = 0.0f;
                            if (!preset_collider.SampleWalkableSurface(x, z, b.ref_y, 2.0f, floor_y)) {
                                continue;
                            }
                            if (floor_y > 65.0f) {
                                continue;
                            }
                            Vec3 feet = {x, floor_y, z};
                            preset_collider.ResolveCircleXZ(feet, 0.75f, 1.8f);
                            const Vec3 eye = {feet.x, floor_y + 2.05f, feet.z};
                            float ct = 1.0f;
                            Vec3 cn{};
                            if (preset_collider.RaycastSegment(eye, eye + Vec3{0.0f, 0.85f, 0.0f}, ct, cn)) {
                                continue;
                            }
                            float roof_t = 1.0f;
                            Vec3 roof_n{};
                            if (!preset_collider.RaycastSegment(eye, eye + Vec3{0.0f, 10.0f, 0.0f}, roof_t, roof_n)) {
                                continue;
                            }
                            const float roof_dist_m = roof_t * 10.0f;

                            evaluate_aim(eye, floor_y, roof_dist_m, b.look_target);
                            for (const Vec3& cp : ug_cps) {
                                const float dx = cp.x - eye.x;
                                const float dz = cp.z - eye.z;
                                const float hdist = std::sqrt(dx * dx + dz * dz);
                                if (hdist >= 12.0f && hdist <= 95.0f && std::fabs(cp.y - floor_y) <= 5.5f) {
                                    evaluate_aim(eye, floor_y, roof_dist_m, cp + Vec3{0.0f, 1.35f, 0.0f});
                                }
                            }
                            // Aim toward the densest underground soldier cluster reachable from this eye
                            Vec3 best_cluster{};
                            uint32_t best_cluster_cnt = 0u;
                            for (size_t si = 0; si < ug_soldiers.size(); ++si) {
                                const Vec3& s0 = ug_soldiers[si];
                                if (std::fabs(s0.y - floor_y) > 4.5f) continue;
                                const float dx = s0.x - eye.x;
                                const float dz = s0.z - eye.z;
                                const float hd = std::sqrt(dx * dx + dz * dz);
                                if (hd < 8.0f || hd > 52.0f) continue;
                                if (!preset_collider.HasLineOfSight(eye, s0 + Vec3{0.0f, 1.35f, 0.0f})) continue;
                                Vec3 sum = s0;
                                uint32_t cnt = 1u;
                                for (size_t sj = 0; sj < ug_soldiers.size(); ++sj) {
                                    if (sj == si) continue;
                                    if (distance(ug_soldiers[sj], s0) <= 14.0f) {
                                        sum += ug_soldiers[sj];
                                        ++cnt;
                                    }
                                }
                                if (cnt > best_cluster_cnt) {
                                    best_cluster_cnt = cnt;
                                    best_cluster = sum / static_cast<float>(cnt);
                                }
                            }
                            if (best_cluster_cnt > 0u) {
                                evaluate_aim(eye, floor_y, roof_dist_m, best_cluster + Vec3{0.0f, 1.25f, 0.0f});
                            }
                        }
                    }
                }
                if (best_roof_dist_m < 0.0f) {
                    float fb_rt = 1.0f;
                    Vec3 fb_rn{};
                    if (preset_collider.RaycastSegment(best_eye, best_eye + Vec3{0.0f, 10.0f, 0.0f}, fb_rt, fb_rn)) {
                        best_roof_dist_m = fb_rt * 10.0f;
                    }
                }
                std::printf("[Turncoat] Preset 3 Metro camera: eye=(%.2f,%.2f,%.2f) tgt=(%.2f,%.2f,%.2f) roof_hit=%.2fm score=%.1f live_ug_bots=%zu\n",
                            best_eye.x, best_eye.y, best_eye.z,
                            best_tgt.x, best_tgt.y, best_tgt.z,
                            best_roof_dist_m, best_score, ug_soldiers.size());
                preset_cam_eye = best_eye;
                preset_cam_target = best_tgt;
                preset_cam_fov = 68.0f;
                preset_cam_near = 0.20f;
                preset_audio_zone = AudioEnvZone::Interior;
                preset_use_fixed_cam = true;
                return;
            }
        }

        if (!is_multiplayer) {
            if (preset_idx >= 0 && preset_idx <= 2) {
                war_sim.SetCameraPreset(preset_idx);
            } else if (preset_idx >= 3) {
                war_sim.SetCameraPreset(1);
            }
        }
    };

    // Sprint 22: Optional [F7] Tactical AI Inspector & Minimap Danger Heatmap (strictly OFF by default)
    bool show_ai_inspector = false;

    // Sprint 27: Tactical Radar Zoom [M] (0 = 220m Close DEFAULT, 1 = 420m Tactical, 2 = Full Map)
    uint8_t radar_zoom_mode = 0;

    // Configure initial screen state
    if (!cfg.join_addr.empty()) {
        parse_host_port(cfg.join_addr, mp_target_ip, mp_target_port);
        std::string conn_err;
        if (net_client.Connect(mp_target_ip, mp_target_port, TcFullName(options_state.clan_tag, options_state.player_name), &conn_err)) {
            is_multiplayer = true;
            pending_mp_connect = true;
            pending_auto_deploy_mp = cfg.quickplay || (cfg.initial_screen == AppScreen::Playing);
            current_screen = AppScreen::Loading;
            loading_progress = 0.35f;
            loading_status = "CONNECTING TO " + mp_target_ip + ":" + std::to_string(mp_target_port) + "...";
            war_sim.SetMenuBackgroundMode(true);
            std::printf("[Turncoat] Connecting to UDP server %s:%u...\n", mp_target_ip.c_str(), mp_target_port);
        } else {
            status_banner = "CONNECT FAILED: " + conn_err;
            current_screen = AppScreen::ServerBrowser;
            war_sim.SetMenuBackgroundMode(true);
        }
    } else if (current_screen == AppScreen::Playing) {
        war_sim.SetMenuBackgroundMode(false);
        war_sim.DeployPlayer(to_lower_str(level.mod_name) == "tc" && cfg.test_e2e.empty() && !cfg.scope_immediate
                                 ? ui::TcDeployRequest(initial_deploy) : initial_deploy);
        const std::string& flight_test_mode = !cfg.test_sprint8.empty() ? cfg.test_sprint8 : cfg.test_sprint7;
        if (!flight_test_mode.empty()) {
            const bool want_jet = (flight_test_mode == "jet");
            if (!war_sim.enter_aircraft_for_test(want_jet)) {
                std::fprintf(stderr, "[Turncoat] WARN: enter_aircraft_for_test(%s) returned false.\n",
                             flight_test_mode.c_str());
            }
        }
        if (cfg.test_sprint10 == "chute") {
            if (!war_sim.deploy_parachute_for_test()) {
                std::fprintf(stderr, "[Turncoat] WARN: deploy_parachute_for_test() returned false.\n");
            }
        } else if (cfg.test_sprint10 == "bomb") {
            if (!war_sim.enter_aircraft_for_test(true)) {
                std::fprintf(stderr, "[Turncoat] WARN: enter_aircraft_for_test(true) returned false for sprint10 bomb.\n");
            }
        }
        if (cfg.test_sprint12 == "a10" || cfg.test_sprint12 == "spoof" || cfg.test_sprint12 == "sam") {
            if (!war_sim.enter_a10_with_missile_threat_for_test()) {
                std::fprintf(stderr, "[Turncoat] WARN: enter_a10_with_missile_threat_for_test() returned false.\n");
            }
        }
        if (cfg.test_sprint13 == "cockpit" || cfg.test_sprint13 == "a10cockpit") {
            const bool want_a10 = (cfg.test_sprint13 == "a10cockpit");
            if (!war_sim.enter_cockpit_1p_for_test(want_a10)) {
                std::fprintf(stderr, "[Turncoat] WARN: enter_cockpit_1p_for_test(%d) returned false.\n", want_a10 ? 1 : 0);
            }
        } else if (cfg.test_sprint13 == "flir") {
            if (!war_sim.enter_gunner_tv_for_test(false)) {
                std::fprintf(stderr, "[Turncoat] WARN: enter_gunner_tv_for_test(false) returned false.\n");
            }
        } else if (cfg.test_sprint13 == "tv") {
            if (!war_sim.enter_gunner_tv_for_test(true)) {
                std::fprintf(stderr, "[Turncoat] WARN: enter_gunner_tv_for_test(true) returned false.\n");
            }
        }
        if (cfg.test_sprint14 == "deck" || cfg.test_sprint14 == "carrier" || cfg.test_sprint14 == "bridge") {
            if (!war_sim.place_on_walkable_deck_for_test()) {
                std::fprintf(stderr, "[Turncoat] WARN: place_on_walkable_deck_for_test() returned false.\n");
            }
        }
        if (cfg.test_sprint15 == "clouds") {
            if (!war_sim.enter_clouds_flight_for_test()) {
                std::fprintf(stderr, "[Turncoat] WARN: enter_clouds_flight_for_test() returned false.\n");
            }
        } else if (cfg.test_sprint15 == "water") {
            sprint15_water_cam = compute_scenic_water_camera(level);
            if (sprint15_water_cam.valid) {
                std::printf("[Turncoat] Sprint 15 Water Vista Cam: pos=(%.1f, %.1f, %.1f) fwd=(%.2f, %.2f, %.2f) water=%d statics=%d\n",
                            sprint15_water_cam.base_pos.x, sprint15_water_cam.base_pos.y, sprint15_water_cam.base_pos.z,
                            sprint15_water_cam.fwd.x, sprint15_water_cam.fwd.y, sprint15_water_cam.fwd.z,
                            sprint15_water_cam.water_samples, sprint15_water_cam.static_hits);
            } else {
                war_sim.SetCameraPreset(1);
            }
        }
        if (cfg.test_sprint16 == "destruct" || cfg.test_sprint16 == "destruction" || cfg.test_sprint16 == "crater") {
            if (!war_sim.trigger_destruction_demo_for_test()) {
                std::fprintf(stderr, "[Turncoat] WARN: trigger_destruction_demo_for_test() returned false.\n");
            }
        }
        if (cfg.test_sprint17 == "showcase") {
            if (!war_sim.setup_sprint17_showcase_for_test()) {
                std::fprintf(stderr, "[Turncoat] WARN: setup_sprint17_showcase_for_test() returned false.\n");
            }
            push_chat_line("[TEAM] Alpha-1: Abrams turret tracking beach AA!");
            push_chat_line("[ALL] Viper-2: Patrol boat & ragdolls inbound!");
        }
        if (!cfg.test_sprint18.empty()) {
            int s18_mode = -1;
            if (cfg.test_sprint18 == "vehicles" || cfg.test_sprint18 == "ground" || cfg.test_sprint18 == "0") {
                s18_mode = 0;
            } else if (cfg.test_sprint18 == "doorway" || cfg.test_sprint18 == "door" || cfg.test_sprint18 == "1") {
                s18_mode = 1;
            } else if (cfg.test_sprint18 == "tactical" || cfg.test_sprint18 == "ai" || cfg.test_sprint18 == "cover" || cfg.test_sprint18 == "2") {
                s18_mode = 2;
            }
            if (s18_mode >= 0) {
                if (!war_sim.setup_sprint18_audit_for_test(s18_mode)) {
                    std::fprintf(stderr, "[Turncoat] WARN: setup_sprint18_audit_for_test(%d) returned false.\n", s18_mode);
                }
            } else {
                std::fprintf(stderr, "[Turncoat] WARN: unknown --test-sprint18 mode '%s' (expected vehicles|doorway|tactical).\n",
                             cfg.test_sprint18.c_str());
            }
        }
        if (!cfg.test_sprint20.empty()) {
            if (cfg.test_sprint20 == "airassault" || cfg.test_sprint20 == "air_assault" || cfg.test_sprint20 == "blackhawk") {
                if (!war_sim.setup_sprint20_air_assault_for_test()) {
                    std::fprintf(stderr, "[Turncoat] WARN: setup_sprint20_air_assault_for_test() returned false.\n");
                }
            } else {
                std::fprintf(stderr, "[Turncoat] WARN: unknown --test-sprint20 mode '%s' (expected airassault).\n",
                             cfg.test_sprint20.c_str());
            }
        }
        if (!cfg.test_sprint21.empty()) {
            if (cfg.test_sprint21 == "dogfight" || cfg.test_sprint21 == "bfm" || cfg.test_sprint21 == "ace" || cfg.test_sprint21 == "ace_dogfight") {
                if (!war_sim.setup_sprint21_ace_dogfight_for_test()) {
                    std::fprintf(stderr, "[Turncoat] WARN: setup_sprint21_ace_dogfight_for_test() returned false.\n");
                }
            } else {
                std::fprintf(stderr, "[Turncoat] WARN: unknown --test-sprint21 mode '%s' (expected dogfight).\n",
                             cfg.test_sprint21.c_str());
            }
        }
        if (!cfg.test_sprint22.empty()) {
            if (cfg.test_sprint22 == "inspector" || cfg.test_sprint22 == "ai" || cfg.test_sprint22 == "heatmap") {
                show_ai_inspector = true;
                if (!war_sim.setup_sprint22_ai_inspector_for_test()) {
                    std::fprintf(stderr, "[Turncoat] WARN: setup_sprint22_ai_inspector_for_test() returned false.\n");
                }
            } else {
                std::fprintf(stderr, "[Turncoat] WARN: unknown --test-sprint22 mode '%s' (expected inspector).\n",
                             cfg.test_sprint22.c_str());
            }
        }
        if (!cfg.test_sprint23.empty()) {
            if (cfg.test_sprint23 == "weapons_at" || cfg.test_sprint23 == "weapons_rifle" || cfg.test_sprint23 == "water_swim") {
                if (!war_sim.setup_sprint23_audit_for_test(cfg.test_sprint23)) {
                    std::fprintf(stderr, "[Turncoat] WARN: setup_sprint23_audit_for_test(%s) returned false.\n",
                                 cfg.test_sprint23.c_str());
                }
            } else {
                std::fprintf(stderr, "[Turncoat] WARN: unknown --test-sprint23 mode '%s' (expected weapons_at|weapons_rifle|water_swim).\n",
                             cfg.test_sprint23.c_str());
            }
        }
        if (!cfg.test_sprint24.empty()) {
            if (cfg.test_sprint24 == "stances" || cfg.test_sprint24 == "highready" || cfg.test_sprint24 == "combat") {
                if (!war_sim.setup_sprint24_human_soldiers_for_test(cfg.test_sprint24)) {
                    std::fprintf(stderr, "[Turncoat] WARN: setup_sprint24_human_soldiers_for_test(%s) returned false.\n",
                                 cfg.test_sprint24.c_str());
                }
            } else {
                std::fprintf(stderr, "[Turncoat] WARN: unknown --test-sprint24 mode '%s' (expected stances|highready|combat).\n",
                             cfg.test_sprint24.c_str());
            }
        }
        if (!cfg.test_sprint25.empty()) {
            if (cfg.test_sprint25 == "m4_ads" || cfg.test_sprint25 == "at_ads" ||
                cfg.test_sprint25 == "m249_ads" || cfg.test_sprint25 == "m16_ads" ||
                cfg.test_sprint25 == "m4_shoulder") {
                if (!war_sim.setup_sprint25_fp_ads_audit_for_test(cfg.test_sprint25)) {
                    std::fprintf(stderr, "[Turncoat] WARN: setup_sprint25_fp_ads_audit_for_test(%s) returned false.\n",
                                 cfg.test_sprint25.c_str());
                }
            } else {
                std::fprintf(stderr, "[Turncoat] WARN: unknown --test-sprint25 mode '%s' (expected m4_ads|at_ads|m249_ads|m16_ads|m4_shoulder).\n",
                             cfg.test_sprint25.c_str());
            }
        }
        if (!cfg.test_sprint26.empty()) {
            if (cfg.test_sprint26 == "pinpoint_m4" || cfg.test_sprint26 == "pinpoint_at" ||
                cfg.test_sprint26 == "pinpoint_m249" || cfg.test_sprint26 == "player_hit_feel") {
                if (!war_sim.setup_sprint26_combat_feel_for_test(cfg.test_sprint26)) {
                    std::fprintf(stderr, "[Turncoat] WARN: setup_sprint26_combat_feel_for_test(%s) returned false.\n",
                                 cfg.test_sprint26.c_str());
                }
            } else {
                std::fprintf(stderr, "[Turncoat] WARN: unknown --test-sprint26 mode '%s' (expected pinpoint_m4|pinpoint_at|pinpoint_m249|player_hit_feel).\n",
                             cfg.test_sprint26.c_str());
            }
        }
        if (!cfg.test_sprint27.empty()) {
            if (cfg.test_sprint27 == "tc_kill" || cfg.test_sprint27 == "tc_death_lowhp" ||
                cfg.test_sprint27 == "carrier_spawn" || cfg.test_sprint27 == "bridge_and_humvee") {
                if (!war_sim.setup_sprint27_audit_for_test(cfg.test_sprint27)) {
                    std::fprintf(stderr, "[Turncoat] WARN: setup_sprint27_audit_for_test(%s) returned false.\n",
                                 cfg.test_sprint27.c_str());
                }
            } else {
                std::fprintf(stderr, "[Turncoat] WARN: unknown --test-sprint27 mode '%s' (expected tc_kill|tc_death_lowhp|carrier_spawn|bridge_and_humvee).\n",
                             cfg.test_sprint27.c_str());
            }
        }
        if (!cfg.test_sprint28.empty()) {
            if (cfg.test_sprint28 == "tracers_impacts" || cfg.test_sprint28 == "sniper_trace" ||
                cfg.test_sprint28 == "carrier_stairs") {
                if (!war_sim.setup_sprint28_ballistics_carrier_for_test(cfg.test_sprint28)) {
                    std::fprintf(stderr, "[Turncoat] WARN: setup_sprint28_ballistics_carrier_for_test(%s) returned false.\n",
                                 cfg.test_sprint28.c_str());
                }
            } else {
                std::fprintf(stderr, "[Turncoat] WARN: unknown --test-sprint28 mode '%s' (expected tracers_impacts|sniper_trace|carrier_stairs).\n",
                             cfg.test_sprint28.c_str());
            }
        }
        if (!cfg.test_sprint29.empty()) {
            if (cfg.test_sprint29 == "killcam_3p" || cfg.test_sprint29 == "bullet_decals_blood" ||
                cfg.test_sprint29 == "ads_flash" || cfg.test_sprint29 == "carrier_ladder" ||
                cfg.test_sprint29 == "corner_crater") {
                if (!war_sim.setup_sprint29_audit_for_test(cfg.test_sprint29)) {
                    std::fprintf(stderr, "[Turncoat] WARN: setup_sprint29_audit_for_test(%s) returned false.\n",
                                 cfg.test_sprint29.c_str());
                }
            } else {
                std::fprintf(stderr, "[Turncoat] WARN: unknown --test-sprint29 mode '%s' (expected killcam_3p|bullet_decals_blood|ads_flash|carrier_ladder|corner_crater).\n",
                             cfg.test_sprint29.c_str());
            }
        }
        if (!cfg.test_sprint30.empty()) {
            if (cfg.test_sprint30 == "showcase" || cfg.test_sprint30 == "cockpit_alarm") {
                if (!war_sim.setup_sprint30_vehicle_fire_for_test(cfg.test_sprint30)) {
                    std::fprintf(stderr, "[Turncoat] WARN: setup_sprint30_vehicle_fire_for_test(%s) returned false.\n",
                                 cfg.test_sprint30.c_str());
                }
            } else {
                std::fprintf(stderr, "[Turncoat] WARN: unknown --test-sprint30 mode '%s' (expected showcase|cockpit_alarm).\n",
                             cfg.test_sprint30.c_str());
            }
        }
        if (!cfg.vehicle_yard.empty() && !war_sim.PutUpVehicleYard(cfg.vehicle_yard, level)) {
            std::fprintf(stderr, "[Turncoat] WARN: no room or no vehicles for --vehicles %s\n", cfg.vehicle_yard.c_str());
        }
        if (!cfg.test_sprint31.empty()) {
            if (cfg.test_sprint31 == "destruction") {
                if (!war_sim.setup_sprint31_destruction_for_test()) {
                    std::fprintf(stderr, "[Turncoat] WARN: setup_sprint31_destruction_for_test() returned false.\n");
                }
            } else {
                std::fprintf(stderr, "[Turncoat] WARN: unknown --test-sprint31 mode '%s' (expected destruction).\n",
                             cfg.test_sprint31.c_str());
            }
        }
        if (!cfg.test_sprint32.empty()) {
            if (cfg.test_sprint32 == "hd") {
                if (!war_sim.setup_sprint32_hd_showcase_for_test()) {
                    std::fprintf(stderr, "[Turncoat] WARN: setup_sprint32_hd_showcase_for_test() returned false.\n");
                }
            } else {
                std::fprintf(stderr, "[Turncoat] WARN: unknown --test-sprint32 mode '%s' (expected hd).\n",
                             cfg.test_sprint32.c_str());
            }
        }
        if (!cfg.test_sprint33.empty()) {
            if (cfg.test_sprint33 == "nature") {
                if (!war_sim.setup_sprint33_nature_showcase_for_test()) {
                    std::fprintf(stderr, "[Turncoat] WARN: setup_sprint33_nature_showcase_for_test() returned false.\n");
                }
            } else {
                std::fprintf(stderr, "[Turncoat] WARN: unknown --test-sprint33 mode '%s' (expected nature).\n",
                             cfg.test_sprint33.c_str());
            }
        }
        if (!cfg.test_sprint34.empty()) {
            if (cfg.test_sprint34 == "day_destruction" || cfg.test_sprint34 == "sunset_fire_war") {
                if (!war_sim.setup_sprint34_final_showcase_for_test(cfg.test_sprint34)) {
                    std::fprintf(stderr, "[Turncoat] WARN: setup_sprint34_final_showcase_for_test(%s) returned false.\n",
                                 cfg.test_sprint34.c_str());
                }
            } else {
                std::fprintf(stderr, "[Turncoat] WARN: unknown --test-sprint34 mode '%s' (expected day_destruction|sunset_fire_war).\n",
                             cfg.test_sprint34.c_str());
            }
        }
        if (!cfg.test_sprint35.empty()) {
            if (cfg.test_sprint35 == "sunset_toned" || cfg.test_sprint35 == "stealth_heli_dash" ||
                cfg.test_sprint35 == "stealth_heli_virtual_hud" || cfg.test_sprint35 == "stealth_heli_follow") {
                if (!war_sim.setup_sprint35_audit_for_test(cfg.test_sprint35)) {
                    std::fprintf(stderr, "[Turncoat] WARN: setup_sprint35_audit_for_test(%s) returned false.\n",
                                 cfg.test_sprint35.c_str());
                }
            } else {
                std::fprintf(stderr, "[Turncoat] WARN: unknown --test-sprint35 mode '%s' (expected sunset_toned|stealth_heli_dash|stealth_heli_virtual_hud|stealth_heli_follow).\n",
                             cfg.test_sprint35.c_str());
            }
        }
        if (cfg.camera_preset >= 0 || cfg.has_camera_pos) {
            apply_camera_preset_choice(cfg.camera_preset, nullptr);
        }
        if (cfg.breach_barricades && preset_use_fixed_cam) {
            if (!preset_collider_built) {
                preset_collider.Build(level);
                preset_collider.SetTerrain(&level.terrain);
                preset_collider_built = true;
            }
            const Vec3 cam_fwd = normalize(preset_cam_target - preset_cam_eye, {0.0f, 0.0f, 1.0f});
            std::vector<uint8_t> is_board_pi(level.static_placements.size(), 0u);
            struct CandBar { uint32_t pi; Vec3 center; float d_eye; };
            std::vector<CandBar> all_bars;
            for (uint32_t pi = 0u; pi < static_cast<uint32_t>(level.static_placements.size()); ++pi) {
                const auto& sp = level.static_placements[pi];
                if (sp.collider_only || sp.mesh_id < 0 || static_cast<size_t>(sp.mesh_id) >= level.meshes.size()) continue;
                const std::string plo = to_lower_str(sp.mesh_path);
                if (plo.find("woodenboard") == std::string::npos && plo.find("osbboard") == std::string::npos) continue;
                is_board_pi[pi] = 1u;
                const auto& mb = level.meshes[static_cast<size_t>(sp.mesh_id)].bounds;
                Vec3 bmin{1e30f, 1e30f, 1e30f}, bmax{-1e30f, -1e30f, -1e30f};
                for (int ci = 0; ci < 8; ++ci) {
                    const Vec3 lc{(ci & 1) ? mb.max_pt.x : mb.min_pt.x,
                                  (ci & 2) ? mb.max_pt.y : mb.min_pt.y,
                                  (ci & 4) ? mb.max_pt.z : mb.min_pt.z};
                    const Vec3 wc = sp.transform.transform_point(lc);
                    bmin.x = std::min(bmin.x, wc.x); bmin.y = std::min(bmin.y, wc.y); bmin.z = std::min(bmin.z, wc.z);
                    bmax.x = std::max(bmax.x, wc.x); bmax.y = std::max(bmax.y, wc.y); bmax.z = std::max(bmax.z, wc.z);
                }
                const Vec3 bc = (bmin + bmax) * 0.5f;
                const float d_tgt = distance(bc, preset_cam_target);
                const float d_eye = distance(bc, preset_cam_eye);
                if (d_tgt > 7.5f || d_eye < 1.2f || d_eye > 16.0f) continue;
                const Vec3 to_b = normalize(bc - preset_cam_eye, cam_fwd);
                if (dot(to_b, cam_fwd) < 0.65f) continue;
                all_bars.push_back({pi, bc, d_eye});
            }
            std::vector<CandBar> cands;
            for (const auto& cb : all_bars) {
                // Verify no concrete wall blocks sightline (allow stepping past foreground boards)
                const Vec3 dir = normalize(cb.center - preset_cam_eye, cam_fwd);
                Vec3 cur = preset_cam_eye;
                bool visible_or_behind_board = false;
                for (int step = 0; step < 5; ++step) {
                    if (distance(cur, cb.center) <= 0.12f) { visible_or_behind_board = true; break; }
                    float ht = 1.0f; Vec3 hn{}; int32_t hpidx = -1;
                    if (!preset_collider.RaycastStaticAndTerrain(cur, cb.center, ht, hn, &hpidx, true, true)) {
                        visible_or_behind_board = true;
                        break;
                    }
                    if (hpidx == static_cast<int32_t>(cb.pi)) {
                        visible_or_behind_board = true;
                        break;
                    }
                    if (hpidx >= 0 && static_cast<size_t>(hpidx) < is_board_pi.size() &&
                        is_board_pi[static_cast<size_t>(hpidx)] != 0u) {
                        cur = lerp(cur, cb.center, ht) + dir * 0.10f;
                        continue;
                    }
                    break;
                }
                if (visible_or_behind_board) {
                    cands.push_back(cb);
                }
            }
            std::sort(cands.begin(), cands.end(), [](const CandBar& a, const CandBar& b) { return a.d_eye < b.d_eye; });
            for (const auto& c : cands) {
                breach_targets.push_back({c.pi, c.center});
            }
            std::printf("[Turncoat] --breach-barricades armed: %zu visible wooden barricade placements in FOV.\n",
                        breach_targets.size());
        }
        if (!cfg.test_e2e.empty()) {
            if (cfg.test_e2e == "b2k_road_vista") {
                bool framed_road = false;
                for (const auto& rm : level.road_meshes) {
                    if (rm.mesh.vertices.size() >= 2u) {
                        const size_t i0 = rm.mesh.vertices.size() / 2u;
                        const Vec3 v0 = rm.mesh.vertices[i0].pos;
                        Vec3 v1 = rm.mesh.vertices[(i0 + 1u < rm.mesh.vertices.size()) ? (i0 + 1u) : 0u].pos;
                        for (size_t vi = i0 + 1u; vi < rm.mesh.vertices.size(); ++vi) {
                            const float d = length(rm.mesh.vertices[vi].pos - v0);
                            if (d >= 18.0f && d <= 45.0f) {
                                v1 = rm.mesh.vertices[vi].pos;
                                break;
                            }
                        }
                        const Vec3 dir = normalize(Vec3{ v1.x - v0.x, 0.0f, v1.z - v0.z }, { 0.0f, 0.0f, 1.0f });
                        e2e_cam_eye = v0 + Vec3{ 0.0f, 3.8f, 0.0f };
                        e2e_cam_target = v0 + dir * 28.0f + Vec3{ 0.0f, 1.0f, 0.0f };
                        e2e_cam_fov = 60.0f;
                        e2e_cam_near = 0.20f;
                        e2e_use_fixed_cam = true;
                        framed_road = true;
                        break;
                    }
                }
                if (!framed_road && level.control_points.size() >= 2u) {
                    const Vec3 p0 = level.control_points[0].pos;
                    const Vec3 p1 = level.control_points[1].pos;
                    const Vec3 dir = normalize(Vec3{ p1.x - p0.x, 0.0f, p1.z - p0.z }, { 0.0f, 0.0f, 1.0f });
                    const float h0 = level.terrain.valid() ? level.terrain.sample_height(p0.x, p0.z) : p0.y;
                    e2e_cam_eye = Vec3{ p0.x, h0 + 4.5f, p0.z };
                    const float tx = e2e_cam_eye.x + dir.x * 38.0f;
                    const float tz = e2e_cam_eye.z + dir.z * 38.0f;
                    const float h1 = level.terrain.valid() ? level.terrain.sample_height(tx, tz) : p1.y;
                    e2e_cam_target = Vec3{ tx, h1 + 2.0f, tz };
                    e2e_cam_fov = 60.0f;
                    e2e_cam_near = 0.20f;
                    e2e_use_fixed_cam = true;
                }
            } else if (cfg.test_e2e == "aircraft_walkaround_interior") {
                e2e_veh_cam_mode = 1;
            } else if (cfg.test_e2e == "aircraft_pylons") {
                if (!war_sim.setup_sprint18_audit_for_test(0)) {
                    std::fprintf(stderr, "[Turncoat] WARN: setup_sprint18_audit_for_test(0) returned false for aircraft_pylons.\n");
                }
                e2e_veh_cam_mode = 2;
            } else if (cfg.test_e2e == "laser_hipfire") {
                if (!war_sim.setup_sprint25_fp_ads_audit_for_test("m4_shoulder")) {
                    std::fprintf(stderr, "[Turncoat] WARN: setup_sprint25_fp_ads_audit_for_test(m4_shoulder) returned false.\n");
                }
            } else if (cfg.test_e2e == "laser_ads") {
                if (!war_sim.setup_sprint25_fp_ads_audit_for_test("m4_ads")) {
                    std::fprintf(stderr, "[Turncoat] WARN: setup_sprint25_fp_ads_audit_for_test(m4_ads) returned false.\n");
                }
            } else if (cfg.test_e2e == "laser_sprint" || cfg.test_e2e == "pistol_sprint") {
                Vec3 best_pos = level.destruction_lab.valid ? level.destruction_lab.viewer_pos : Vec3{0.0f, 0.0f, 0.0f};
                float best_yaw = level.destruction_lab.valid ? level.destruction_lab.viewer_yaw : 0.0f;
                if (level.terrain.valid()) {
                    std::vector<Vec3> seeds;
                    for (const auto& cp : level.control_points) {
                        const std::string ln = to_lower_str(cp.name);
                        if (ln.find("airfield") != std::string::npos || ln.find("runway") != std::string::npos) {
                            seeds.insert(seeds.begin(), cp.pos);
                        } else {
                            seeds.push_back(cp.pos);
                        }
                    }
                    if (level.destruction_lab.valid) {
                        seeds.push_back(level.destruction_lab.viewer_pos);
                    }
                    const Vec3 sun_xz = normalize(Vec3{level.terrain.sun_dir.x, 0.0f, level.terrain.sun_dir.z}, {0.55f, 0.0f, -0.83f});
                    const float sun_ang = std::atan2(sun_xz.x, sun_xz.z);
                    bool found_lane = false;
                    for (const Vec3& seed : seeds) {
                        for (int r = 0; r < 4 && !found_lane; ++r) {
                            const float rad = static_cast<float>(r) * 14.0f;
                            const int steps = (r == 0) ? 1 : 8;
                            for (int a = 0; a < steps && !found_lane; ++a) {
                                const float ang = static_cast<float>(a) * (kTwoPi / static_cast<float>(steps));
                                const float sx = seed.x + std::cos(ang) * rad;
                                const float sz = seed.z + std::sin(ang) * rad;
                                const float sy = level.terrain.sample_height(sx, sz);
                                if (sy < level.terrain.water_height + 0.8f) continue;
                                for (int yk = 0; yk < 8 && !found_lane; ++yk) {
                                    const float cand_yaw = sun_ang + 2.4f + static_cast<float>(yk) * (kTwoPi / 8.0f);
                                    const Vec3 fwd{std::sin(cand_yaw), 0.0f, std::cos(cand_yaw)};
                                    bool clear_lane = true;
                                    for (float d = 0.0f; d <= 28.0f && clear_lane; d += 4.0f) {
                                        const float px = sx + fwd.x * d;
                                        const float pz = sz + fwd.z * d;
                                        const float py = level.terrain.sample_height(px, pz);
                                        if (py < level.terrain.water_height + 0.6f || std::fabs(py - sy) > 2.2f) {
                                            clear_lane = false;
                                            break;
                                        }
                                        for (const auto& sp : level.static_placements) {
                                            if (sp.mesh_id < 0 || sp.radius < 0.5f || sp.radius > 22.0f) continue;
                                            const float dx = px - sp.pos.x;
                                            const float dz = pz - sp.pos.z;
                                            const float pad = sp.radius + 4.0f;
                                            if (dx * dx + dz * dz < pad * pad) {
                                                clear_lane = false;
                                                break;
                                            }
                                        }
                                    }
                                    if (clear_lane) {
                                        best_pos = Vec3{sx, sy, sz};
                                        best_yaw = cand_yaw;
                                        found_lane = true;
                                    }
                                }
                            }
                        }
                        if (found_lane) break;
                    }
                    if (!found_lane) {
                        best_pos.y = level.terrain.sample_height(best_pos.x, best_pos.z);
                        best_yaw = wrap_angle(best_yaw - 1.25f);
                    }
                }
                war_sim.SetPlayerPositionHint(best_pos, best_yaw, 0.02f);
            } else if (cfg.test_e2e == "scope_10x_lod" || cfg.test_e2e == "recoil_fire") {
                RenderFrameData e2e_probe{};
                war_sim.BuildRenderFrame(e2e_probe);
                const bool is_scope = (cfg.test_e2e == "scope_10x_lod");
                const float min_dist = is_scope ? 145.0f : 55.0f;
                const float max_dist = is_scope ? 315.0f : 190.0f;
                const float ideal_dist = is_scope ? 225.0f : 110.0f;

                Vec3 best_pos = e2e_probe.hud.pos;
                float best_yaw = e2e_probe.hud.yaw;
                float best_pitch = is_scope ? -0.05f : -0.01f;
                float best_score = -1e9f;

                Vec3 fb_pos = best_pos;
                float fb_yaw = best_yaw;
                float fb_pitch = best_pitch;
                float fb_score = -1e9f;

                if (level.terrain.valid() && !level.control_points.empty()) {
                    const float water_h = level.terrain.water_height;
                    const float min_stand_h = water_h + 0.6f;

                    for (size_t cpi = 0; cpi < level.control_points.size(); ++cpi) {
                        const auto& cp = level.control_points[cpi];
                        const float tgt_terr_h = level.terrain.sample_height(cp.pos.x, cp.pos.z);
                        const float tgt_h = std::max(tgt_terr_h, cp.pos.y) + 2.4f;
                        const Vec3 tgt{ cp.pos.x, tgt_h, cp.pos.z };

                        // Score target richness (buildings, vehicles, active soldiers, enemy flag)
                        int near_statics = 0;
                        for (const auto& sp : level.static_placements) {
                            if (sp.mesh_id < 0) continue;
                            const float dx = sp.pos.x - tgt.x;
                            const float dz = sp.pos.z - tgt.z;
                            if (dx * dx + dz * dz <= 95.0f * 95.0f) ++near_statics;
                        }
                        int near_vehicles = 0;
                        for (const auto& rv : e2e_probe.vehicles) {
                            if (rv.is_wreck) continue;
                            const float dx = rv.pos.x - tgt.x;
                            const float dz = rv.pos.z - tgt.z;
                            if (dx * dx + dz * dz <= 110.0f * 110.0f) ++near_vehicles;
                        }
                        int near_soldiers = 0;
                        for (const auto& rs : e2e_probe.soldiers) {
                            if (rs.hp_frac <= 0.0f || (rs.team_and_flags & (1u << 6)) != 0u) continue;
                            const float dx = rs.pos.x - tgt.x;
                            const float dz = rs.pos.z - tgt.z;
                            if (dx * dx + dz * dz <= 115.0f * 115.0f) ++near_soldiers;
                        }
                        float cp_bonus = static_cast<float>(near_statics) * 3.0f
                                       + static_cast<float>(near_vehicles) * 28.0f
                                       + static_cast<float>(near_soldiers) * 1.6f;
                        if (cpi < e2e_probe.control_points.size() && e2e_probe.control_points[cpi].owner_team == 2) {
                            cp_bonus += 45.0f;
                        }

                        const float radii[4] = {
                            min_dist + (max_dist - min_dist) * 0.12f,
                            min_dist + (max_dist - min_dist) * 0.38f,
                            min_dist + (max_dist - min_dist) * 0.65f,
                            min_dist + (max_dist - min_dist) * 0.90f
                        };
                        for (float rad : radii) {
                            for (int a = 0; a < 16; ++a) {
                                const float ang = static_cast<float>(a) * (kTwoPi / 16.0f);
                                const float sx = tgt.x + std::cos(ang) * rad;
                                const float sz = tgt.z + std::sin(ang) * rad;
                                const float sy = level.terrain.sample_height(sx, sz);
                                if (sy < min_stand_h) continue;

                                // Keep >= 18m away from every vehicle so zero "PRESS [E]" interact prompt shows
                                bool near_veh = false;
                                for (const auto& rv : e2e_probe.vehicles) {
                                    const float dx = sx - rv.pos.x;
                                    const float dz = sz - rv.pos.z;
                                    if (dx * dx + dz * dz < 18.0f * 18.0f) {
                                        near_veh = true;
                                        break;
                                    }
                                }
                                if (near_veh) continue;

                                bool inside_static = false;
                                for (const auto& sp : level.static_placements) {
                                    if (sp.mesh_id < 0 || sp.radius < 0.8f) continue;
                                    const float dx = sx - sp.pos.x;
                                    const float dz = sz - sp.pos.z;
                                    const float pad = sp.radius + 3.5f;
                                    if (dx * dx + dz * dz < pad * pad) {
                                        inside_static = true;
                                        break;
                                    }
                                }
                                if (inside_static) continue;

                                const Vec3 eye{ sx, sy + 1.68f, sz };
                                const Vec3 to_tgt = tgt - eye;
                                const float d_xz = std::sqrt(to_tgt.x * to_tgt.x + to_tgt.z * to_tgt.z);
                                const float d_3d = length(to_tgt);
                                if (d_xz < min_dist * 0.85f || d_3d < 1.0f) continue;

                                const float cand_pitch = std::asin(clamp_val(to_tgt.y / d_3d, -0.45f, 0.25f));
                                const bool pitch_ok = is_scope
                                    ? (cand_pitch >= -0.32f && cand_pitch <= 0.14f)
                                    : (cand_pitch >= -0.18f && cand_pitch <= 0.14f);

                                // Ray-march sightline against terrain dunes & major static structures
                                bool terr_blocked = false;
                                bool static_blocked = false;
                                float min_terr_clear = 999.0f;
                                const Vec3 dir = to_tgt / d_3d;
                                const float ray_end = is_scope ? std::min(d_3d - 16.0f, 270.0f) : std::min(d_3d - 10.0f, 90.0f);
                                for (float d = 3.0f; d <= ray_end; d += 3.5f) {
                                    const Vec3 rp = eye + dir * d;
                                    const float th = level.terrain.sample_height(rp.x, rp.z);
                                    const float clear = rp.y - th;
                                    min_terr_clear = std::min(min_terr_clear, clear);
                                    const float req_clear = 0.45f;
                                    if (clear < req_clear) {
                                        terr_blocked = true;
                                        break;
                                    }
                                    if (d < d_3d * 0.78f && !static_blocked) {
                                        for (const auto& sp : level.static_placements) {
                                            if (sp.mesh_id < 0 || sp.radius < 1.2f || sp.radius > 35.0f) continue;
                                            const float dx = rp.x - sp.pos.x;
                                            const float dz = rp.z - sp.pos.z;
                                            const float pad = sp.radius + 1.4f;
                                            if (dx * dx + dz * dz < pad * pad &&
                                                rp.y < sp.pos.y + sp.radius * 1.5f + 2.5f) {
                                                static_blocked = true;
                                                break;
                                            }
                                        }
                                    }
                                }

                                const float cand_yaw = std::atan2(to_tgt.x, to_tgt.z);
                                const float elev_score = (sy - water_h) * (is_scope ? 4.5f : 1.8f);
                                const float score = cp_bonus
                                                  + elev_score
                                                  + std::min(min_terr_clear, 12.0f) * 2.5f
                                                  - std::fabs(d_xz - ideal_dist) * 0.25f;

                                if (min_terr_clear > 0.1f && score > fb_score) {
                                    fb_score = score;
                                    fb_pos = Vec3{ sx, sy, sz };
                                    fb_yaw = cand_yaw;
                                    fb_pitch = cand_pitch;
                                }

                                if (pitch_ok && !terr_blocked && !static_blocked && score > best_score) {
                                    best_score = score;
                                    best_pos = Vec3{ sx, sy, sz };
                                    best_yaw = cand_yaw;
                                    best_pitch = cand_pitch;
                                }
                            }
                        }
                    }

                    // Guaranteed fallback: never stay in default K.I.T.T. spawn if strict filters rejected every ring sample
                    if (best_score <= -1e8f && fb_score > -1e8f) {
                        best_score = fb_score;
                        best_pos = fb_pos;
                        best_yaw = fb_yaw;
                        best_pitch = fb_pitch;
                    } else if (best_score <= -1e8f) {
                        const Vec3& cp = level.control_points.size() > 1u ? level.control_points[1].pos : level.control_points[0].pos;
                        for (int a = 0; a < 32; ++a) {
                            const float ang = static_cast<float>(a) * (kTwoPi / 32.0f);
                            const float sx = cp.x + std::cos(ang) * ideal_dist;
                            const float sz = cp.z + std::sin(ang) * ideal_dist;
                            const float sy = level.terrain.sample_height(sx, sz);
                            if (sy < water_h + 0.5f) continue;
                            bool near_veh = false;
                            for (const auto& rv : e2e_probe.vehicles) {
                                const float dx = sx - rv.pos.x;
                                const float dz = sz - rv.pos.z;
                                if (dx * dx + dz * dz < 18.0f * 18.0f) {
                                    near_veh = true;
                                    break;
                                }
                            }
                            if (near_veh) continue;
                            const Vec3 to_cp = Vec3{ cp.x - sx, (cp.y + 2.4f) - (sy + 1.68f), cp.z - sz };
                            best_pos = Vec3{ sx, sy, sz };
                            best_yaw = std::atan2(to_cp.x, to_cp.z);
                            best_pitch = std::asin(clamp_val(to_cp.y / std::max(1.0f, length(to_cp)), -0.32f, 0.14f));
                            best_score = 0.0f;
                            break;
                        }
                    }
                }
                if (best_score > -1e8f) {
                    war_sim.SetPlayerPositionHint(best_pos, best_yaw, best_pitch);
                    std::printf("[Turncoat] E2E '%s' overlook: pos=(%.1f,%.1f,%.1f) yaw=%.2f pitch=%.2f score=%.1f\n",
                                cfg.test_e2e.c_str(), best_pos.x, best_pos.y, best_pos.z, best_yaw, best_pitch, best_score);
                }
            } else if (cfg.test_e2e == "destruction_pre") {
                if (!war_sim.setup_sprint63_destruction_lab_for_test(false)) {
                    std::fprintf(stderr, "[Turncoat] WARN: setup_sprint63_destruction_lab_for_test(false) returned false.\n");
                }
            } else if (cfg.test_e2e == "destruction_post") {
                if (!war_sim.setup_sprint63_destruction_lab_for_test(true)) {
                    std::fprintf(stderr, "[Turncoat] WARN: setup_sprint63_destruction_lab_for_test(true) returned false.\n");
                }
            }
        }
    } else {
        war_sim.SetMenuBackgroundMode(true);
        if (current_screen == AppScreen::ServerBrowser) {
            net_client.BeginDiscovery(net::kDefaultDiscoveryPort, net::kDefaultGamePort);
        }
    }
    menu_system.SetScreen(current_screen);

    RenderFrameData frame;
    frame.soldiers.reserve(kMaxSoldiers);
    frame.tracers.reserve(kMaxTracers);
    frame.particles.reserve(kMaxParticles);
    // Another level may come in while a picture is being put together. What that picture lists (broken walls, debris, people)
    // belongs to the one before and need not even exist here: all of it anew, except for what the menus have drawn
    uint32_t frame_level = g_levels_loaded;
    const auto keep_to_level = [&] {
        if (std::exchange(frame_level, g_levels_loaded) == g_levels_loaded) return;
        RenderFrameData fresh;
        fresh.screen = frame.screen;
        fresh.render_3d_world = frame.render_3d_world;
        fresh.ui_draw = std::move(frame.ui_draw);
        fresh.ui_scale = frame.ui_scale;
        fresh.hud_size = frame.hud_size;
        frame = std::move(fresh);
        PlayerInputState nothing{};
        nothing.aspect_ratio = static_cast<float>(g_win.width) / static_cast<float>(std::max<uint32_t>(1, g_win.height));
        war_sim.Tick(1.0f / 60.0f, nothing);
        war_sim.BuildRenderFrame(frame);
    };

    const bool wav_capture_started = has_wav_capture ? audio::StartAudioWavCapture(audio_eng, 44100u) : false;
    if (has_wav_capture && !wav_capture_started) {
        std::fprintf(stderr, "[Turncoat] ERROR: StartAudioWavCapture failed for '%s'.\n", cfg.capture_wav_path.c_str());
    }
    bool wav_finished = false;
    bool wav_ok = !has_wav_capture || wav_capture_started;
    AudioEnvZone last_env_zone = AudioEnvZone::Open;
    bool has_env_zone = false;

    if (wav_capture_started && cfg.test_e2e == "destruction_post") {
        // Flush setup-time concrete_collapse audio events before frame 0's Tick() clears frame_audio_.
        war_sim.BuildRenderFrame(frame);
        frame.dt_sec = 1.0f / 60.0f;
        audio_eng.SetListener(frame.camera_pos, frame.camera_fwd, frame.camera_right, {0.0f, 0.0f, 0.0f});
        audio_eng.SetEnvironmentZone(frame.audio_env_zone);
        last_env_zone = frame.audio_env_zone;
        has_env_zone = true;
        audio_eng.SetAmbientWarRoar(std::max(frame.combat_intensity, 0.30f));
        audio_eng.ProcessFrameAudio(frame);
    }

    bool commo_rose_open = false;
    // TC maps
    float commo_rose_sec = 0.0f;             // how long the wheel has been up
    float rose_key_sec = 0.0f;               // how long its key has been held
    app::CrouchToggle crouch_toggle;
    app::AimToggle aim_toggle;
    app::C4Keys c4_keys;
    bool commo_rose_held = false;            // its key was held down long enough to pick by letting go
    bool tc_large_map = false;
    PlayerInputState tc_requests{};         // squad, suicide and calls, handed to the next tick
    auto chosen_deploy = [&]() -> DeployRequest {
        const DeployRequest& d = menu_system.GetDeploySelection();
        return level.tc_rules || to_lower_str(level.mod_name) == "tc" ? ui::TcDeployRequest(d) : d;
    };
    if (cfg.hud_demo == app::TcDemoScene::Customize) menu_system.OpenTcPage(1u);
    if (cfg.hud_demo == app::TcDemoScene::Squad) menu_system.OpenTcPage(2u);
    struct { bool asked = false, looks_on = false, over = false; } tc_seat; // joined on a TC map: wants to deploy, only watches, the round is over
    SquadOrderType pending_commo_order = SquadOrderType::None;
    bool pending_commo_arty = false;
    bool pending_commo_uav = false;
    bool pending_commo_gadget = false;
    uint32_t total_craters_deformed = 0;

    // Sprint 40: Near-instant bidirectional Flight Stick <-> Mouse/Keyboard Input Mode Arbiter
    // - False = Auto-Stabilized Mouse & Keyboard flight (easy & fun, FFB motors rest quietly)
    // - True  = Full 6-DOF SideWinder Force Feedback 2 flight dynamics + Hardware FFB!
    input::InputModeArbiter input_arbiter{};
    bool stick_flight_mode = false;

    uint32_t frame_index = 0;
    float server_refresh_timer = 0.0f;
    double accum_fps_time = 0.0;
    uint32_t accum_frames = 0;
    float smooth_fps = 60.0f;
    float smooth_frame_ms = 16.6f;
    double total_frame_ms = 0.0;
    double total_sim_ms = 0.0;
    double total_ant_ms = 0.0;
    double total_cpu_render_ms = 0.0, total_gpu_ms = 0.0;
    uint64_t total_ant_evals = 0;
    uint64_t total_ant_hits = 0;
    uint32_t measured_frames = 0;
    std::vector<double> bench_frame_ms;
    if (cfg.bench) bench_frame_ms.reserve(cfg.capture_frames);

    enum class MusicTrackState { None, Menu, Loading, Gameplay };
    MusicTrackState music_state = MusicTrackState::None;
    Vec3 prev_listener_pos{};
    bool has_prev_listener = false;
    bool was_round_over = false;

    auto sync_music_for_screen = [&](AppScreen scr) {
        if (!cfg.enable_audio || auto_capture) return;
        MusicTrackState desired = MusicTrackState::Menu;
        if (scr == AppScreen::Playing || scr == AppScreen::DeathCam) {
            desired = MusicTrackState::Gameplay;
        } else if (scr == AppScreen::Loading) {
            desired = MusicTrackState::Loading;
        } else if (scr != AppScreen::MainMenu && audio_eng.UsesTcSounds()) {
            // Between two lives and after the round TC plays its own music or none.
            if (scr == AppScreen::DeployScreen || scr == AppScreen::PauseMenu || scr == AppScreen::RoundEnd) desired = MusicTrackState::Gameplay;
            else if (music_state != MusicTrackState::None) desired = music_state;
        } else {
            desired = MusicTrackState::Menu;
        }
        if (desired == music_state) return;
        music_state = desired;
        if (desired == MusicTrackState::Menu) {
            audio_eng.PlayMusic("music_menu", 0.35f, true);
        } else if (desired == MusicTrackState::Loading) {
            if (audio_eng.UsesTcSounds() || level.ogg_sounds.find("music_loading") != level.ogg_sounds.end()) {
                audio_eng.PlayMusic("music_loading", 0.32f, true);
            } else {
                audio_eng.PlayMusic("music_menu", 0.30f, true);
            }
        } else {
            audio_eng.StopMusic();
        }
    };
    sync_music_for_screen(current_screen);

    getting_ready.Done();
    auto prev_time = std::chrono::steady_clock::now();

    while (g_win.running) {
        LoadClock::Answered();
        const float last_picture_ms = renderer.NextPicture();
        MSG msg{};
        while (PeekMessageA(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                g_win.running = false;
                break;
            }
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
        StageClock::Mark("window: messages");
        if (!g_win.running) break;
        g_win.keys.NextFrame();
        g_win.keys.listening = menu_system.ListensForKey();
        g_win.keys.Stand(key_group(frame.hud), frame.hud.tc.active, chat_open || (current_screen != AppScreen::Playing && current_screen != AppScreen::DeathCam));

        if (g_win.resized) {
            g_win.resized = false;
            renderer.Resize(g_win.width, g_win.height);
        }

        if (g_win.activate_changed) {
            g_win.activate_changed = false;
            ffb_joy.OnWindowActivate(g_win.window_active);
        }

        // Handle live map switch hotkeys (F5-F8) when in SP
        const bool to_wake = g_win.keys.Pressed(Act::WakeIsland) != 0;
        if ((to_wake || g_win.keys.Pressed(Act::Archipelago)) && !is_multiplayer) {
            const MatchConfig before = active_match;
            const uint32_t loaded_before = g_levels_loaded;
            active_match.map_name = to_wake ? "aix_wake_island_2007" : "AIX_Archipelago";
            active_match.mod_name = "AIX2";
            preset_collider_built = false;
            preset_collider.Clear();
            preset_use_fixed_cam = false;
            reset_chat_state();
            std::printf("[Turncoat] Switching map -> %s (%s)...\n", active_match.map_name.c_str(), active_match.mod_name.c_str());
            battlelog.Follow(war_sim, true);
            if (!load_level_into_engine(cfg.game_root, active_match, cfg.enable_audio, cfg.start_freecam,
                                        hwnd, level, war_sim, renderer, audio_eng, false)) {
                if (!g_win.running || g_levels_loaded != loaded_before) break;
                push_chat_line("[SERVER] " + active_match.map_name + " (" + active_match.mod_name + ") cannot be loaded");
                active_match = before; // that map is not here: the match goes on
                prev_time = std::chrono::steady_clock::now();
                continue;
            }
            keep_to_level();
            menu_system.SetMatchConfig(active_match);
            if (current_screen == AppScreen::Playing) {
                war_sim.SetMenuBackgroundMode(false);
                war_sim.DeployPlayer(chosen_deploy());
            } else {
                war_sim.SetMenuBackgroundMode(true);
            }
            prev_time = std::chrono::steady_clock::now();
            continue;
        }

        if (g_win.keys.Pressed(Act::View3) && !is_multiplayer) war_sim.SetCameraPreset(2);

        if (g_win.keys.Pressed(Act::Weather)) {
            if (current_screen == AppScreen::Playing) {
                CycleWeather(active_match);
                menu_system.SetMatchConfig(active_match);
                std::printf("[Turncoat] Weather preset -> %s\n", MatchWeatherName(active_match));
            }
        }

        if (g_win.keys.Pressed(Act::Inspector)) {
            if (current_screen == AppScreen::Playing && !chat_open) {
                show_ai_inspector = !show_ai_inspector;
                std::printf("[Turncoat] Tactical AI Inspector [F7] -> %s\n", show_ai_inspector ? "ON" : "OFF");
            }
        }

        if (g_win.keys.Pressed(Act::Lab)) {
            if (!is_multiplayer && !chat_open &&
                (current_screen == AppScreen::Playing || current_screen == AppScreen::DeployScreen)) {
                if (current_screen == AppScreen::DeployScreen) {
                    current_screen = AppScreen::Playing;
                    menu_system.SetScreen(current_screen);
                    war_sim.SetMenuBackgroundMode(false);
                    war_sim.DeployPlayer(chosen_deploy());
                }
                if (war_sim.TeleportToDestructionLab()) {
                    std::printf("[Turncoat] Teleported to 3-Bay Destruction Proving Ground [F9]\n");
                    push_chat_line("[LAB] Teleported to 3-Bay Destruction Proving Ground! (Opt 1: TC | Opt 2: Wall-Breach | Opt 3: Hybrid+TC Props)");
                }
            }
        }

        if (g_win.keys.Pressed(Act::Map) || cfg.scripted_input.Now("map", frame_index)) {
            if (frame.hud.tc.active) {
                tc_large_map = !tc_large_map && current_screen == AppScreen::Playing && !chat_open;
            } else if ((current_screen == AppScreen::Playing || current_screen == AppScreen::DeathCam) && !chat_open) {
                radar_zoom_mode = static_cast<uint8_t>((radar_zoom_mode + 1u) % 3u);
                const char* radar_labels[3] = {"220M CLOSE", "420M TACTICAL", "FULL MAP"};
                std::printf("[Turncoat] Tactical Radar Zoom [M] -> %s\n", radar_labels[radar_zoom_mode]);
            }
        }

        if (g_win.keys.Pressed(Act::Fps)) {
            options_state.show_fps = !options_state.show_fps;
            menu_system.SetOptions(options_state);
        }

        if (auto_exit && is_multiplayer) { // a server does not wait for whoever takes pictures
            static auto next_frame = std::chrono::steady_clock::now();
            next_frame = std::max(next_frame + std::chrono::microseconds(16667), std::chrono::steady_clock::now() - std::chrono::milliseconds(200));
            std::this_thread::sleep_until(next_frame);
        }
        auto now = std::chrono::steady_clock::now();
        double raw_dt = std::chrono::duration<double>(now - prev_time).count();
        prev_time = now;
        // Never clamp dt UP to 1ms (0.001f) — above 1,000 FPS that manufactures fake elapsed time and runs the game at 2x speed!
        float dt = (auto_exit || !cfg.gallery.empty()) ? (1.0f / 60.0f) : clamp_val(static_cast<float>(raw_dt), 1e-5f, 0.05f);
        app_time_sec += dt;

        // Manage mouse capture based on active screen
        if (current_screen != AppScreen::Playing) {
            commo_rose_open = false;
            chat_open = false;
            tc_large_map = false;
        }
        const bool in_gameplay = (current_screen == AppScreen::Playing || current_screen == AppScreen::DeathCam);
        g_win.allow_fps_capture = (current_screen == AppScreen::Playing && !commo_rose_open && !chat_open);
        if ((!g_win.allow_fps_capture) && g_win.mouse_captured) {
            set_mouse_capture(hwnd, false);
        }

        UiMouseInput ui_mouse = poll_ui_input();
        cfg.scripted_input.Follow(frame_index);
        cfg.hud_demo_clicks.Apply(frame_index, g_win.width, g_win.height, ui_mouse);
        cfg.scripted_input.Apply(ui_mouse, frame_index, g_win.width, g_win.height);
        if (const auto* step = cfg.hud_demo_clicks.KeyAt(frame_index)) {
            if (step->down) post_key(hwnd, static_cast<input::KeyCode>(step->key), true);
            if (step->up) post_key(hwnd, static_cast<input::KeyCode>(step->key), false);
        }
        cfg.scripted_input.Press(frame_index, [&](input::KeyCode key, bool down) { post_key(hwnd, key, down); });

        // Handle Esc in gameplay -> close Chat first, then Commo-Rose, else PauseMenu
        if (current_screen == AppScreen::Playing && chat_open && ui_mouse.escape) {
            chat_open = false;
            chat_input.clear();
            if (!auto_capture) {
                set_mouse_capture(hwnd, true);
            }
            ui_mouse.escape = false;
        } else if (current_screen == AppScreen::Playing && commo_rose_open && ui_mouse.escape) {
            commo_rose_open = false;
            if (!auto_capture) {
                set_mouse_capture(hwnd, true);
            }
            ui_mouse.escape = false;
        } else if (current_screen == AppScreen::Playing && ui_mouse.escape) {
            current_screen = AppScreen::PauseMenu;
            menu_system.SetScreen(current_screen);
            set_mouse_capture(hwnd, false);
            ui_mouse.escape = false;
        } else if (current_screen == AppScreen::PauseMenu && ui_mouse.escape && !menu_system.ShowsTcScreens()) {
            current_screen = AppScreen::Playing;
            menu_system.SetScreen(current_screen);
            ui_mouse.escape = false;
        }

        // Poll LAN server discovery when on ServerBrowser (deduplicate localhost + LAN IP for same local server)
        if (current_screen == AppScreen::ServerBrowser) {
            std::vector<ServerListing> raw_servers;
            net_client.PollDiscovery(raw_servers);
            discovered_servers.clear();
            for (const auto& s : raw_servers) {
                bool dup = false;
                for (auto& existing : discovered_servers) {
                    if (existing.port == s.port &&
                        existing.server_name == s.server_name &&
                        existing.map_name == s.map_name) {
                        // Prefer 127.0.0.1 (or lower ping) when same server answers both LAN broadcast & localhost
                        if (s.host_ip == "127.0.0.1" || s.ping_ms < existing.ping_ms) {
                            existing = s;
                        }
                        dup = true;
                        break;
                    }
                }
                if (!dup) discovered_servers.push_back(s);
            }
            server_refresh_timer += dt;
            if (server_refresh_timer >= 1.5f) {
                server_refresh_timer = 0.0f;
                net_client.BeginDiscovery(net::kDefaultDiscoveryPort, net::kDefaultGamePort);
            }
        } else {
            server_refresh_timer = 1.5f; // called as soon as the page opens
        }

        // Handle delayed auto-join after hosting a local dedicated server
        if (host_auto_join_delay > 0.0f) {
            host_auto_join_delay -= dt;
            if (host_auto_join_delay <= 0.0f) {
                std::string conn_err;
                if (net_client.Connect(mp_target_ip, mp_target_port, TcFullName(options_state.clan_tag, options_state.player_name), &conn_err)) {
                    is_multiplayer = true;
                    pending_mp_connect = true;
                    current_screen = AppScreen::Loading;
                    menu_system.SetScreen(current_screen);
                    loading_progress = 0.45f;
                    loading_status = "JOINING LOCAL DEDICATED SERVER...";
                } else {
                    status_banner = "HOST READY - CLICK REFRESH LAN TO JOIN";
                    current_screen = AppScreen::ServerBrowser;
                    menu_system.SetScreen(current_screen);
                    net_client.BeginDiscovery(net::kDefaultDiscoveryPort, net::kDefaultGamePort);
                }
            }
        }

        // --------------------------------------------------------------------
        // Simulation / Network Tick
        // --------------------------------------------------------------------
        auto f_start = std::chrono::steady_clock::now();
        StageClock::Mark("window, keys");

        PlayerInputState gp_input{};
        if (in_gameplay) {
            const bool open_team_chat = g_win.keys.Pressed(Act::ChatTeam) != 0;
            const bool open_squad_chat = g_win.keys.Pressed(Act::ChatSquad) != 0;
            const bool typed_enter = ui_mouse.enter && !g_win.keys.Hit(VK_RETURN); // by a script
            const bool open_all_chat = g_win.keys.Pressed(Act::ChatAll) != 0 || (!chat_open && typed_enter);
            const bool cycle_chat_tab = chat_open && ui_mouse.tab != 0;

            gp_input = poll_gameplay_input(g_win.width, g_win.height, options_state.mouse_sens, frame.hud);
            app::TurnMouse(gp_input, frame.hud, options_state.handling);

            // [N] changes the range of TC's minimap on foot
            if (frame.hud.tc.active && gp_input.toggle_flir_n && frame.hud.in_vehicle_idx < 0 && !chat_open) {
                gp_input.toggle_flir_n = false;
                radar_zoom_mode = static_cast<uint8_t>((radar_zoom_mode + 1u) % 3u);
            }

            // Gate mouse-wheel gameplay slot cycling strictly on active unoccluded on-foot play
            if (!(current_screen == AppScreen::Playing && g_win.mouse_captured &&
                  !commo_rose_open && !chat_open && frame.hud.in_vehicle_idx < 0)) {
                gp_input.scroll_slot_delta = 0;
            }

            // Wave B R2: In-game [ALL] / [TEAM] / [SQUAD] chat input (J/Enter=ALL, K=TEAM, L=SQUAD, as in both games, Tab=Cycle)
            bool chat_suppress_frame = false;
            if (current_screen == AppScreen::Playing && !commo_rose_open) {
                if (!chat_open && (open_all_chat || open_team_chat || open_squad_chat)) {
                    chat_open = true;
                    chat_channel = open_squad_chat ? 2u : (open_team_chat ? 1u : 0u);
                    chat_input.clear();
                    ui_mouse.enter = false;
                    ui_mouse.typed_char = 0;
                    set_mouse_capture(hwnd, false);
                    chat_suppress_frame = true;
                } else if (chat_open) {
                    chat_suppress_frame = true;
                    if (cycle_chat_tab) {
                        chat_channel = static_cast<uint8_t>((chat_channel + 1u) % 3u);
                    }
                    if (ui_mouse.backspace && !chat_input.empty()) {
                        chat_input.pop_back();
                    }
                    if (ui_mouse.typed_char >= 32 && ui_mouse.typed_char <= 126 && chat_input.size() < 90) {
                        chat_input.push_back(ui_mouse.typed_char);
                    }
                    if (ui_mouse.enter) {
                        if (!chat_input.empty()) {
                            if (is_multiplayer && net_client.IsConnected()) {
                                net_client.SendChatMessageChannel(chat_input, chat_channel);
                            } else {
                                const char* tag = "[ALL] ";
                                if (chat_channel == 2u) tag = "[SQUAD] ";
                                else if (chat_channel == 1u) tag = "[TEAM] ";
                                push_chat_line(std::string(tag) + (options_state.player_name.empty() ? std::string("Player") : options_state.player_name) + ": " + chat_input);
                                war_sim.PersonSays(sim::kNobodyInMatch, chat_channel, chat_input);
                            }
                        }
                        chat_input.clear();
                        chat_open = false;
                        if (!auto_capture) {
                            set_mouse_capture(hwnd, true);
                        }
                    }
                }
            }

            if (chat_suppress_frame) {
                PlayerInputState clean_in{};
                clean_in.aspect_ratio = gp_input.aspect_ratio;
                clean_in.mouse_sens = gp_input.mouse_sens;
                gp_input = clean_in;
            }

            // Preserve F1/F2 camera presets on foot while reserving F1/F2 for vehicle seats inside vehicles
            if (!is_multiplayer && current_screen == AppScreen::Playing && !chat_open &&
                frame.hud.in_vehicle_idx < 0 && gp_input.seat_select > 0) {
                preset_use_fixed_cam = false;
                war_sim.SetCameraPreset(gp_input.seat_select - 1);
            }

            const TcWheelHud& ride = frame.hud.tc.wheel; // a joined pilot has only this to go by
            const bool now_in_aircraft = frame.hud.in_vehicle_idx >= 0 && (frame.hud.flight.active || (net_client.IsConnected() && ride.on && ride.air && ride.seat == 0u));

            // Sprint 40: Poll DirectInput 8 Flight Stick (SideWinder FF2) with Near-Instant Bidirectional Swap!
            // - Swaps MKB -> Stick in 0ms on deliberate stick deflection, throttle slide, button, or POV hat.
            // - Swaps Stick -> MKB in ~0.08-0.12s on smooth mouse movement, WASD/Space/Ctrl, or LMB/RMB
            //   (even if throttle lever is parked at 70%!), while ignoring 1-5px FFB desk jitter & utility keys.
            if (current_screen == AppScreen::Playing && !commo_rose_open && !chat_open &&
                options_state.joystick_enabled && !auto_capture && ffb_joy.IsConnected()) {
                input::StickSample stick_sample;
                if (ffb_joy.Poll(options_state.joy_deadzone, options_state.joy_invert_pitch, stick_sample)) {
                    input_arbiter.Update(
                        dt,
                        now_in_aircraft,
                        true,
                        options_state.joystick_enabled,
                        stick_sample,
                        gp_input);
                    stick_flight_mode = input_arbiter.stick_mode;

                    if (stick_flight_mode) {
                        ffb_joy.ApplyToInput(stick_sample, gp_input);
                    }
                }
            } else {
                input_arbiter.Reset();
                stick_flight_mode = false;
            }

            // TC maps: [T] is for the lamp or laser on the gun, and the wheel of calls comes up while [Q] is held
            if (frame.hud.tc.active) {
                gp_input.toggle_laser = gp_input.toggle_laser || gp_input.toggle_commo_t;
                const bool ready = current_screen == AppScreen::Playing && !chat_open && frame.hud.player_alive;
                const float before = rose_key_sec;
                rose_key_sec = ready && g_win.keys.Held(Act::Spot) ? rose_key_sec + dt : 0.0f;
                gp_input.toggle_commo_t = !commo_rose_open && before <= 0.30f && rose_key_sec > 0.30f;
            }

            // Toggle Commo-Rose with [T] during active gameplay
            if (current_screen == AppScreen::Playing && gp_input.toggle_commo_t) {
                commo_rose_open = !commo_rose_open;
                commo_rose_sec = 0.0f;
                commo_rose_held = false;
                if (commo_rose_open) {
                    set_mouse_capture(hwnd, false);
                    g_win.cursor_x = static_cast<float>(g_win.width) * 0.5f;
                    g_win.cursor_y = static_cast<float>(g_win.height) * 0.5f;
                } else if (!auto_capture) {
                    set_mouse_capture(hwnd, true);
                }
            }

            // Deliver any Commo-Rose mouse-click actions captured on the previous frame
            if (pending_commo_order != SquadOrderType::None) {
                gp_input.requested_order = pending_commo_order;
                pending_commo_order = SquadOrderType::None;
            }
            if (pending_commo_arty) {
                gp_input.call_arty_b = true;
                pending_commo_arty = false;
            }
            if (pending_commo_uav) {
                gp_input.call_uav_u = true;
                pending_commo_uav = false;
            }
            if (pending_commo_gadget) {
                gp_input.heal_q = true;
                gp_input.request_support_voice = true;
                pending_commo_gadget = false;
            }

            // Quick hotkeys (1-5, B, U, Q) while Commo-Rose is open + suppress accidental fire
            if (current_screen == AppScreen::Playing && commo_rose_open && frame.hud.tc.active) {
                gp_input.equip_slot = gp_input.weapon_slot = 0;
                gp_input.scroll_slot_delta = 0;
                gp_input.fire = gp_input.alt_fire = false;
                gp_input.mouse_dx = gp_input.mouse_dy = 0.0f;
            } else if (current_screen == AppScreen::Playing && commo_rose_open) {
                bool quick_acted = false;
                const int32_t cr_slot = gp_input.equip_slot > 0 ? gp_input.equip_slot : g_win.keys.Digit();
                if (cr_slot == 1) {
                    gp_input.requested_order = SquadOrderType::AttackFlag;
                    gp_input.weapon_slot = 0;
                    gp_input.equip_slot = 0;
                    quick_acted = true;
                } else if (cr_slot == 2) {
                    gp_input.requested_order = SquadOrderType::DefendFlag;
                    gp_input.weapon_slot = 0;
                    gp_input.equip_slot = 0;
                    quick_acted = true;
                } else if (cr_slot == 3) {
                    gp_input.requested_order = SquadOrderType::FollowMe;
                    gp_input.weapon_slot = 0;
                    gp_input.equip_slot = 0;
                    quick_acted = true;
                } else if (cr_slot == 4) {
                    gp_input.call_arty_b = true;
                    gp_input.weapon_slot = 0;
                    gp_input.equip_slot = 0;
                    quick_acted = true;
                } else if (cr_slot == 5) {
                    gp_input.call_uav_u = true;
                    gp_input.weapon_slot = 0;
                    gp_input.equip_slot = 0;
                    quick_acted = true;
                } else if (gp_input.call_arty_b || gp_input.call_uav_u || gp_input.heal_q) {
                    if (gp_input.heal_q) gp_input.request_support_voice = true;
                    quick_acted = true;
                }
                if (quick_acted) {
                    commo_rose_open = false;
                    if (!auto_capture) {
                        set_mouse_capture(hwnd, true);
                    }
                }
                gp_input.equip_slot = 0;
                gp_input.scroll_slot_delta = 0;
                gp_input.fire = false;
                gp_input.alt_fire = false;
                gp_input.mouse_dx = 0.0f;
                gp_input.mouse_dy = 0.0f;
            }

            // Deterministic Sprint 6 QA capture choreography
            if (!cfg.test_sprint6.empty() && current_screen == AppScreen::Playing) {
                if (cfg.test_sprint6 == "arty") {
                    if (frame_index == 10) gp_input.call_arty_b = true;
                    if (frame_index == 14) gp_input.call_uav_u = true;
                    if (frame_index == 180) gp_input.requested_order = SquadOrderType::AttackFlag;
                } else if (cfg.test_sprint6 == "commo") {
                    if (frame_index == 10) gp_input.requested_order = SquadOrderType::AttackFlag;
                    if (frame_index == 15) commo_rose_open = true;
                    if (commo_rose_open) {
                        ui_mouse.x = static_cast<float>(g_win.width) * 0.5f;
                        ui_mouse.y = static_cast<float>(g_win.height) * 0.5f - 150.0f;
                        ui_mouse.lmb_clicked = false;
                        ui_mouse.rmb_clicked = false;
                    }
                }
            }

            // Deterministic Sprint 7 / Sprint 8 Flight QA capture choreography
            if ((!cfg.test_sprint7.empty() || !cfg.test_sprint8.empty()) && current_screen == AppScreen::Playing) {
                const bool is_s8 = !cfg.test_sprint8.empty();
                const std::string& fmode = is_s8 ? cfg.test_sprint8 : cfg.test_sprint7;
                if (fmode == "jet") {
                    gp_input.joy_active = true;
                    gp_input.joy_throttle = 1.0f;
                    gp_input.joy_throttle_valid = true;
                    gp_input.turbo_shift = true;
                    if (is_s8) {
                        // Crisp banked dive-and-pull attack maneuver:
                        // visibly separates Nose Boresight (+), Velocity Vector (-O-), CCIP terrain pipper
                        // on Wake Island below, Air-to-Air Lead Pipper on MiG-29, and live Stick Deflection Ball!
                        gp_input.joy_roll = (frame_index < 24) ? -0.44f : -0.34f;
                        gp_input.joy_pitch = (frame_index < 26) ? -0.20f : 0.28f;
                        gp_input.joy_yaw = 0.20f;
                        gp_input.fire = (frame_index >= 24 && frame_index <= 72);
                        if (frame_index == 38) gp_input.deploy_flares_x = true;
                    } else {
                        // Smooth banked dogfight curve with Vulcan burst + countermeasure flares
                        gp_input.joy_roll = (frame_index < 28) ? -0.32f : -0.18f;
                        gp_input.joy_pitch = (frame_index < 18) ? -0.18f : 0.32f;
                        gp_input.joy_yaw = 0.14f;
                        gp_input.fire = (frame_index >= 22 && frame_index <= 65);
                        if (frame_index == 36) gp_input.deploy_flares_x = true;
                    }
                } else if (fmode == "heli") {
                    gp_input.joy_active = true;
                    gp_input.joy_throttle = 0.58f;
                    gp_input.joy_throttle_valid = true;
                    if (is_s8) {
                        // Dynamic integrated-rate cyclic attack bank toward Wake Island battlefront:
                        // visibly banks horizon/camera, offsets FPM (-O-) & CCIP rocket pipper over land, displaces Stick Ball!
                        gp_input.joy_roll = (frame_index < 30) ? -0.44f : -0.26f;
                        gp_input.joy_pitch = (frame_index < 28) ? -0.34f : -0.22f;
                        gp_input.joy_yaw = -0.22f;
                        gp_input.fire = (frame_index >= 24 && frame_index <= 72);
                        if (frame_index == 38) gp_input.deploy_flares_x = true;
                    } else {
                        gp_input.joy_pitch = -0.28f;
                        gp_input.joy_roll = (frame_index < 30) ? 0.42f : 0.16f;
                        gp_input.joy_yaw = -0.16f;
                        gp_input.fire = (frame_index >= 24 && frame_index <= 65);
                        if (frame_index == 40) gp_input.deploy_flares_x = true;
                    }
                }
            }
            // Deterministic Sprint 9 QA capture choreography
            if (!cfg.test_sprint9.empty() && current_screen == AppScreen::Playing) {
                if (cfg.test_sprint9 == "scope") {
                    // Sprint forward-right up onto the Wake Island beach crest (clear of StealthHeli & dune),
                    // sight onto the live battlefront across Wake Island, then engage 10X M95 Barrett ADS scope.
                    if (cfg.scope_immediate || frame_index >= 68) {
                        gp_input.alt_fire = true;
                    } else {
                        gp_input.move_forward = 1.0f;
                        gp_input.move_right = 0.25f;
                        gp_input.sprint = true;
                    }
                    if (frame_index >= 18 && frame_index < 96 && !frame.control_points.empty()) {
                        // Pick a live enemy-held or contested control point 90..600m away to sight in on
                        Vec3 best_tgt = frame.control_points[0].pos + Vec3{0.0f, 3.5f, 0.0f};
                        float best_score = -1e9f;
                        for (const auto& cp : frame.control_points) {
                            const float d = length(cp.pos - frame.camera_pos);
                            if (d < 65.0f || d > 750.0f) continue;
                            const float fight_score = static_cast<float>(cp.team1_count + cp.team2_count) * 4.0f
                                                    + (cp.owner_team == 2 ? 120.0f : 0.0f)
                                                    - std::abs(d - 220.0f) * 0.35f;
                            if (fight_score > best_score) {
                                best_score = fight_score;
                                best_tgt = cp.pos + Vec3{0.0f, 3.0f, 0.0f};
                            }
                        }
                        const Vec3 desired = normalize(best_tgt - frame.camera_pos, frame.camera_fwd);
                        const float cur_yaw = std::atan2(frame.camera_fwd.x, frame.camera_fwd.z);
                        const float tgt_yaw = std::atan2(desired.x, desired.z);
                        float dyaw = tgt_yaw - cur_yaw;
                        while (dyaw > kPi) dyaw -= 2.0f * kPi;
                        while (dyaw < -kPi) dyaw += 2.0f * kPi;
                        const float cur_pitch = std::asin(clamp_val(frame.camera_fwd.y, -0.99f, 0.99f));
                        const float tgt_pitch = std::asin(clamp_val(desired.y, -0.99f, 0.99f));
                        const float dpitch = tgt_pitch - cur_pitch;
                        const float sens = std::max(gp_input.mouse_sens, 0.0005f);
                        const float gain = (frame_index < 46) ? 0.35f : 0.65f;
                        gp_input.mouse_dx = clamp_val(dyaw * gain / sens, -180.0f, 180.0f);
                        gp_input.mouse_dy = clamp_val(-dpitch * gain / sens, -120.0f, 120.0f);
                    }
                } else if (cfg.test_sprint9 == "sunset") {
                    // Position 6-DOF tactical camera over Western Karkand city blocks looking East-Southeast
                    // across PBR masonry buildings, asphalt roads, vehicles & battle fire into Golden Sunset God-Rays!
                    if (frame_index == 2) {
                        gp_input.toggle_freecam_f = true;
                    } else if (frame_index >= 3 && frame_index < 86) {
                        const Vec3 sun_aim = normalize(Vec3{0.82f, -0.04f, -0.53f});
                        const float cur_yaw = std::atan2(frame.camera_fwd.x, frame.camera_fwd.z);
                        const float tgt_yaw = std::atan2(sun_aim.x, sun_aim.z);
                        float dyaw = tgt_yaw - cur_yaw;
                        while (dyaw > kPi) dyaw -= 2.0f * kPi;
                        while (dyaw < -kPi) dyaw += 2.0f * kPi;
                        const float cur_pitch = std::asin(clamp_val(frame.camera_fwd.y, -0.99f, 0.99f));
                        const float tgt_pitch = std::asin(clamp_val(sun_aim.y, -0.99f, 0.99f));
                        const float dpitch = tgt_pitch - cur_pitch;
                        const float sens = std::max(gp_input.mouse_sens, 0.0005f);
                        gp_input.mouse_dx = clamp_val(dyaw * 0.45f / sens, -220.0f, 220.0f);
                        gp_input.mouse_dy = clamp_val(-dpitch * 0.45f / sens, -140.0f, 140.0f);
                        if (frame_index >= 12 && frame_index < 80) {
                            gp_input.jump = (frame_index < 40);       // rise above rooftops
                            gp_input.move_forward = -1.0f;            // pull back over Karkand city blocks
                            gp_input.move_right = 0.25f;
                            gp_input.sprint = true;
                        }
                    }
                }
            }
            // Deterministic Sprint 10 QA capture choreography
            if (!cfg.test_sprint10.empty() && current_screen == AppScreen::Playing) {
                if (cfg.test_sprint10 == "chute") {
                    // Gentle forward parachute canopy glide over Wake Island's 4,000-soldier battlefront
                    gp_input.move_forward = 0.65f;
                } else if (cfg.test_sprint10 == "bomb") {
                    // Toggle F/A-18 Hornet into Mk-82 500lb CCIP Bomb mode, fly a crisp shallow bombing run
                    // over Wake Island's beach/airfield, and release a bomb salvo so the amber CCIP BOMB pipper
                    // sits over Wake Island terrain with falling bombs and detonations ahead!
                    gp_input.joy_active = true;
                    gp_input.joy_throttle = 0.92f;
                    gp_input.joy_throttle_valid = true;
                    if (frame_index == 2) {
                        gp_input.toggle_ordnance_v = true;
                    }
                    gp_input.joy_pitch = (frame_index < 18) ? -0.18f : ((frame_index < 46) ? -0.05f : 0.06f);
                    gp_input.joy_roll = (frame_index < 20) ? -0.14f : 0.06f;
                    gp_input.joy_yaw = 0.04f;
                    gp_input.alt_fire = (frame_index >= 10 && frame_index <= 90);
                }
            }
            // Deterministic Sprint 12 QA capture choreography (A-10 GAU-8 BRRRT + RWR SAM threat & decoy flare spoofing)
            if (!cfg.test_sprint12.empty() && current_screen == AppScreen::Playing) {
                if (cfg.test_sprint12 == "a10" || cfg.test_sprint12 == "sam") {
                    gp_input.joy_active = true;
                    gp_input.joy_throttle = 0.88f;
                    gp_input.joy_throttle_valid = true;
                    gp_input.joy_pitch = (frame_index < 20) ? -0.14f : -0.04f;
                    gp_input.joy_roll = (frame_index < 18) ? -0.12f : 0.04f;
                    gp_input.joy_yaw = 0.02f;
                    gp_input.fire = (frame_index >= 4);
                } else if (cfg.test_sprint12 == "spoof") {
                    gp_input.joy_active = true;
                    gp_input.joy_throttle = 0.92f;
                    gp_input.joy_throttle_valid = true;
                    gp_input.joy_pitch = (frame_index < 15) ? -0.10f : 0.14f;
                    gp_input.joy_roll = (frame_index < 15) ? -0.10f : 0.24f;
                    gp_input.joy_yaw = (frame_index < 15) ? 0.0f : 0.08f;
                    gp_input.fire = (frame_index >= 4 && frame_index <= 20);
                    if (frame_index == 15) {
                        gp_input.deploy_flares_x = true;
                    }
                }
            }
            // Deterministic Sprint 15 QA capture choreography (Fly-Through 3D Volumetric Clouds + SSR Water & TAA+CAS)
            if (!cfg.test_sprint15.empty() && current_screen == AppScreen::Playing) {
                if (cfg.test_sprint15 == "clouds") {
                    gp_input.joy_active = true;
                    gp_input.joy_throttle = 0.88f;
                    gp_input.joy_throttle_valid = true;
                    gp_input.turbo_shift = false;
                    // Hold steady ~-22 deg banked cruise right through the sunlit 3D volumetric cloud deck
                    gp_input.joy_roll = (frame_index < 18) ? -0.04f : 0.01f;
                    gp_input.joy_pitch = (frame_index < 24) ? 0.04f : 0.08f;
                    gp_input.joy_yaw = -0.02f;
                } else if (cfg.test_sprint15 == "water") {
                    if (frame_index == 0) {
                        gp_input.toggle_freecam_f = true;
                    }
                }
            }
            if (!cfg.test_e2e.empty() && current_screen == AppScreen::Playing) {
                if (cfg.test_e2e == "laser_hipfire") {
                    gp_input.alt_fire = false;
                    gp_input.fire = false;
                } else if (cfg.test_e2e == "laser_ads") {
                    gp_input.alt_fire = true;
                    gp_input.fire = false;
                } else if (cfg.test_e2e == "laser_sprint" || cfg.test_e2e == "pistol_sprint") {
                    if (cfg.test_e2e == "pistol_sprint" && frame_index == 0) {
                        gp_input.equip_slot = 2;
                    }
                    gp_input.move_forward = 1.0f;
                    gp_input.sprint = true;
                    gp_input.alt_fire = false;
                    gp_input.fire = false;
                } else if (cfg.test_e2e == "reload_ads_align") {
                    if (frame_index < 6) {
                        gp_input.fire = true;
                    } else if (frame_index == 6) {
                        gp_input.reload = true;
                    } else if (frame_index >= 156) {
                        gp_input.alt_fire = true;
                    }
                } else if (cfg.test_e2e == "engineer_kit_slots") {
                    if (frame_index == 0) {
                        gp_input.equip_slot = 1;
                    }
                } else if (cfg.test_e2e == "scope_10x_lod") {
                    gp_input.alt_fire = true;
                    gp_input.sprint = false;
                    gp_input.mouse_dx = 0.0f;
                    gp_input.mouse_dy = 0.0f;
                } else if (cfg.test_e2e == "recoil_fire") {
                    gp_input.alt_fire = true;
                    gp_input.sprint = false;
                    if (frame_index >= 16 && frame_index < cfg.capture_frames) {
                        gp_input.fire = true;
                    }
                }
            }
            cfg.scripted_input.Apply(gp_input, frame_index);
            {
                const auto& hud = frame.hud;
                app::CrouchToggle::Person who;
                who.on_foot = hud.player_alive && hud.in_vehicle_idx < 0 && !hud.free_cam && !hud.parachuting && !hud.swimming;
                who.steers = hud.tc.remote != TcRemoteView::None;
                who.aims = hud.ads_active;
                who.holds = !chat_open && g_win.keys.Held(Act::CrouchHold);
                c4_keys.Step(gp_input, who.on_foot && hud.tc.active && hud.active_slot != static_cast<uint8_t>(KitEquipSlot::SpecialTool) && HudHeldGadget(hud) == KitGadgetId::C4Explosive,
                             options_state.handling);
                // TC's scopes from 6x on, 11.6 degrees and less, are those that ask for a calm breath
                aim_toggle.Step(gp_input, { who.on_foot && !who.steers, who.aims, who.aims && frame.camera_fov_deg < 14.0f }, options_state.handling, dt);
                crouch_toggle.Step(gp_input, who);
                if (cfg.scripted_input.Now("crouch", frame_index)) gp_input.crouch = true;
            }
            if (Vec3 to{}; !is_multiplayer) {
                float yaw_deg = 0.0f;
                if (cfg.scripted_input.Place(frame_index, frame, to, yaw_deg)) war_sim.SetPlayerPositionHint(to, deg_to_rad(yaw_deg), 0.0f);
                float pitch = 0.0f;
                if (cfg.scripted_input.Look(frame_index, frame, [&](uint32_t who) { return war_sim.WhatTheyDo(who); }, to, yaw_deg, pitch)) {
                    war_sim.SetPlayerPositionHint(to, deg_to_rad(yaw_deg), pitch);
                }
                if (cfg.scripted_input.Now("safe", frame_index)) war_sim.ProtectPlayer(0.1f);
                const uint8_t own_side = TcOwnSide(frame.hud.tc, frame.hud.player_team);
                if (cfg.scripted_input.Now("win", frame_index)) war_sim.EndRound(own_side);
                if (cfg.scripted_input.Now("lose", frame_index)) war_sim.EndRound(own_side == 1u ? 2u : 1u);
            }
            if (gallery.Active()) {
                if (current_screen != AppScreen::Playing) gallery.Again(); // shot dead in the middle of a picture
                if (DeployRequest next; gallery.Step(gp_input, next, frame.held_model.get())) {
                    war_sim.DeployPlayer(next);
                    current_screen = AppScreen::Playing;
                    menu_system.SetScreen(current_screen);
                }
            }
            if (cfg.scope_immediate && current_screen == AppScreen::Playing && !commo_rose_open && !chat_open) {
                gp_input.alt_fire = true;
                gp_input.sprint = false;
            }
            if (cfg.breach_barricades && !breach_targets.empty() && !is_multiplayer &&
                current_screen == AppScreen::Playing && breach_done_frame == UINT32_MAX && frame_index < 280u) {
                auto is_plank_destroyed = [&](uint32_t pidx) -> bool {
                    for (const auto& ds : frame.damaged_statics) {
                        if (ds.placement_idx == pidx && ds.hide_mesh) return true;
                    }
                    return false;
                };
                // Step past already-destroyed planks in immutable startup preset_collider
                auto raycast_unbroken = [&](const Vec3& a, const Vec3& b, int32_t& out_hp, float& out_dist_frac) -> bool {
                    const Vec3 dir = normalize(b - a, {0.0f, 0.0f, 1.0f});
                    const float total_d = std::max(0.01f, distance(a, b));
                    Vec3 cur = a;
                    for (int step = 0; step < 6; ++step) {
                        if (distance(cur, b) <= 0.10f) { out_hp = -1; out_dist_frac = 1.0f; return false; }
                        float ht = 1.0f; Vec3 hn{}; int32_t hp = -1;
                        if (!preset_collider.RaycastStaticAndTerrain(cur, b, ht, hn, &hp, true, true)) {
                            out_hp = -1; out_dist_frac = 1.0f; return false;
                        }
                        if (hp >= 0 && is_plank_destroyed(static_cast<uint32_t>(hp))) {
                            cur = lerp(cur, b, ht) + dir * 0.10f;
                            continue;
                        }
                        out_hp = hp;
                        out_dist_frac = clamp_val(distance(a, lerp(cur, b, ht)) / total_d, 0.0f, 1.0f);
                        return true;
                    }
                    out_hp = -1; out_dist_frac = 1.0f;
                    return false;
                };

                int32_t next_ti = -1;
                Vec3 chosen_feet{};
                Vec3 chosen_eye{};
                auto find_queued_idx = [&](int32_t hp) -> int32_t {
                    if (hp < 0) return -1;
                    for (size_t qi = 0u; qi < breach_targets.size(); ++qi) {
                        if (breach_targets[qi].placement_idx == static_cast<uint32_t>(hp) &&
                            !breach_targets[qi].skipped &&
                            !is_plank_destroyed(breach_targets[qi].placement_idx)) {
                            return static_cast<int32_t>(qi);
                        }
                    }
                    return -1;
                };
                for (size_t ti = 0u; ti < breach_targets.size(); ++ti) {
                    auto& bt = breach_targets[ti];
                    if (bt.skipped || is_plank_destroyed(bt.placement_idx)) continue;
                    if (bt.attempts >= 45u) {
                        bt.skipped = true;
                        continue;
                    }
                    const uint32_t target_pi = bt.placement_idx;
                    const Vec3 aim_pt = bt.center;
                    const Vec3 dir_back = normalize(preset_cam_eye - aim_pt, {0.0f, 0.0f, 1.0f});
                    Vec3 shoot_eye = aim_pt + dir_back * std::min(2.8f, std::max(1.8f, distance(preset_cam_eye, aim_pt)));
                    {
                        int32_t hpidx = -1; float df = 1.0f;
                        if (raycast_unbroken(aim_pt - dir_back * 0.08f, shoot_eye, hpidx, df) &&
                            hpidx != static_cast<int32_t>(target_pi)) {
                            const float clear_d = distance(aim_pt, shoot_eye) * std::max(0.25f, df - 0.15f);
                            shoot_eye = aim_pt + dir_back * std::max(1.4f, clear_d);
                        }
                    }
                    Vec3 shoot_feet = {shoot_eye.x, shoot_eye.y - 1.68f, shoot_eye.z};
                    {
                        float ground_y = 0.0f;
                        if (preset_collider.SampleWalkableSurface(shoot_feet.x, shoot_feet.z, shoot_eye.y, 2.5f, ground_y)) {
                            shoot_feet.y = ground_y;
                        }
                        preset_collider.ResolveCircleXZ(shoot_feet, 0.36f, 1.75f);
                        shoot_eye = {shoot_feet.x, shoot_feet.y + 1.68f, shoot_feet.z};
                    }
                    int32_t hpidx = -1; float df = 1.0f;
                    bool los_ok = !raycast_unbroken(shoot_eye, aim_pt, hpidx, df) || (hpidx == static_cast<int32_t>(target_pi));
                    int32_t redirect_ti = (!los_ok) ? find_queued_idx(hpidx) : -1;
                    if (!los_ok && redirect_ti < 0) {
                        const Vec3 rgt = normalize(cross({0.0f, 1.0f, 0.0f}, dir_back), {1.0f, 0.0f, 0.0f});
                        for (float lat : {0.45f, -0.45f, 0.90f, -0.90f, 1.35f, -1.35f}) {
                            Vec3 alt_feet = shoot_feet + rgt * lat;
                            float agy = 0.0f;
                            if (preset_collider.SampleWalkableSurface(alt_feet.x, alt_feet.z, shoot_eye.y, 2.5f, agy)) {
                                alt_feet.y = agy;
                            }
                            preset_collider.ResolveCircleXZ(alt_feet, 0.36f, 1.75f);
                            const Vec3 alt_eye = {alt_feet.x, alt_feet.y + 1.68f, alt_feet.z};
                            int32_t ahp = -1; float adf = 1.0f;
                            if (!raycast_unbroken(alt_eye, aim_pt, ahp, adf) || (ahp == static_cast<int32_t>(target_pi))) {
                                shoot_feet = alt_feet;
                                shoot_eye = alt_eye;
                                los_ok = true;
                                break;
                            }
                            const int32_t alt_redir = find_queued_idx(ahp);
                            if (alt_redir >= 0) {
                                shoot_feet = alt_feet;
                                shoot_eye = alt_eye;
                                redirect_ti = alt_redir;
                                break;
                            }
                        }
                    }
                    if (!los_ok && redirect_ti >= 0) {
                        // Redirect directly onto the front intact queued plank blocking the shot
                        const auto& rbt = breach_targets[static_cast<size_t>(redirect_ti)];
                        if (rbt.attempts < 45u) {
                            next_ti = redirect_ti;
                            chosen_feet = shoot_feet;
                            chosen_eye = shoot_eye;
                            break;
                        }
                    }
                    if (!los_ok) {
                        bt.skipped = true;
                        continue;
                    }
                    next_ti = static_cast<int32_t>(ti);
                    chosen_feet = shoot_feet;
                    chosen_eye = shoot_eye;
                    break;
                }
                if (next_ti >= 0) {
                    const Vec3 aim_pt = breach_targets[static_cast<size_t>(next_ti)].center;
                    const Vec3 to_plank = aim_pt - chosen_eye;
                    const float yaw = std::atan2(to_plank.x, to_plank.z);
                    const float pitch = std::asin(clamp_val(to_plank.y / std::max(0.5f, length(to_plank)), -0.85f, 0.85f));
                    war_sim.SetPlayerPositionHint(chosen_feet, yaw, pitch);
                    gp_input.alt_fire = true;
                    gp_input.sprint = false;
                    if (frame_index >= 1u) {
                        gp_input.fire = true;
                        if (frame.hud.reload_progress <= 0.001f) {
                            ++breach_targets[static_cast<size_t>(next_ti)].attempts;
                        }
                    }
                } else {
                    breach_done_frame = frame_index;
                    gp_input.fire = false;
                    gp_input.alt_fire = false;
                    size_t destroyed_cnt = 0u;
                    for (const auto& bt : breach_targets) {
                        if (is_plank_destroyed(bt.placement_idx)) ++destroyed_cnt;
                    }
                    std::printf("[Turncoat] Wave B.3 breach COMPLETE at frame %u: %zu/%zu target planks destroyed (waiting smoke/reload settle).\n",
                                breach_done_frame, destroyed_cnt, breach_targets.size());
                }
            }
            if (cfg.breach_barricades && !breach_targets.empty() && breach_done_frame == UINT32_MAX && frame_index == 280u) {
                breach_done_frame = frame_index;
                gp_input.fire = false;
                gp_input.alt_fire = false;
                size_t destroyed_cnt = 0u;
                for (const auto& bt : breach_targets) {
                    for (const auto& ds : frame.damaged_statics) {
                        if (ds.placement_idx == bt.placement_idx && ds.hide_mesh) {
                            ++destroyed_cnt;
                            break;
                        }
                    }
                }
                std::printf("[Turncoat] Wave B.3 breach cap at frame 280: %zu/%zu target planks destroyed.\n",
                            destroyed_cnt, breach_targets.size());
            }
        } else {
            if (current_screen != AppScreen::PauseMenu) {
                input_arbiter.Reset();
                stick_flight_mode = false;
            }
            clear_gameplay_input();
            gp_input.aspect_ratio = static_cast<float>(g_win.width) / static_cast<float>(std::max<uint32_t>(1, g_win.height));
            if (!frame.hud.player_alive) crouch_toggle.down = false;
            gp_input.crouch = crouch_toggle.down; // nobody gets up because a menu is open
        }
        gp_input.field_of_view = options_state.picture.field_of_view;
        // What TC's menus asked for counts on every screen
        cfg.scripted_input.Apply(tc_requests, frame_index);
        gp_input.tc_squad_op = tc_requests.tc_squad_op;
        gp_input.tc_squad_id = tc_requests.tc_squad_id;
        gp_input.tc_give_up = tc_requests.tc_give_up;
        gp_input.tc_call = tc_requests.tc_call;
        tc_requests = PlayerInputState{};
        const bool tc_joined = is_multiplayer && net_client.IsConnected() && PlaysTcRules(net_client.GetServerMatchConfig());
        const bool choosing = current_screen == AppScreen::DeployScreen && (!is_multiplayer || tc_joined);
        const uint8_t wanted_side = menu_system.GetDeploySelection().team;
        gp_input.tc_side = !choosing ? uint8_t{ 0u } : frame.hud.tc.side != 0u ? static_cast<uint8_t>(1u + SideIndex(wanted_side)) : UniformOf(wanted_side);
        gp_input.tc_watch = choosing ? menu_system.TcWatchedMate() : -1;
        gp_input.tc_to_spy = choosing ? menu_system.TcWantsSpy() : uint8_t{ 0u };
        gp_input.view_shake = audio_eng.CameraShake();
        gp_input.touched = g_win.keys.AnyDown() || tc_large_map;
        if (current_screen != AppScreen::Playing) save_career(false);

        // The last picture may still be drawn from `frame`: Finish() comes before anything is written into it
        if (is_multiplayer) {
            renderer.Finish();
            if (pending_mp_connect) {
                if (net_client.Poll(dt, frame, &level)) {
                    war_sim.FollowWrecks(frame, dt);
                    war_sim.PopulateSoldierSkinningForFrame(frame, dt);
                }
                loading_progress = std::min(0.92f, loading_progress + dt * 0.25f);
                host_wait -= dt;
                if (net_client.IsConnected()) {
                    pending_mp_connect = false;
                    status_banner.clear();
                    const MatchConfig& srv_cfg = net_client.GetServerMatchConfig();
                    guest_match = srv_cfg;
                    if (!srv_cfg.map_name.empty() &&
                        (to_lower_str(srv_cfg.map_name) != to_lower_str(level.map_name) ||
                         to_lower_str(srv_cfg.mod_name) != to_lower_str(level.mod_name) || PlaysTcRules(srv_cfg) != PlaysTcRules(level))) {
                        active_match = srv_cfg;
                        if (!load_level_into_engine(cfg.game_root, active_match, cfg.enable_audio, false,
                                                    hwnd, level, war_sim, renderer, audio_eng, false)) {
                            status_banner = "FAILED TO LOAD " + active_match.map_name;
                            active_match = menu_system.GetMatchConfig();
                            net_client.Disconnect();
                            is_multiplayer = pending_auto_deploy_mp = false;
                        }
                        keep_to_level();
                    } else {
                        WaitForGraphics([&] { return renderer.MaterialsReady(); });
                    }
                    if (is_multiplayer) std::printf("[Turncoat] Connected to UDP server! client_id=%u map=%s (%s) bots=%u ping=%.1fms\n",
                                net_client.GetClientId(), srv_cfg.map_name.c_str(), srv_cfg.mod_name.c_str(),
                                srv_cfg.bot_count, net_client.GetPingMs());

                    tc_seat = {};
                    if (pending_auto_deploy_mp) {
                        pending_auto_deploy_mp = false;
                        net_client.SendDeploy(chosen_deploy());
                        tc_seat.asked = true;
                        current_screen = AppScreen::Playing;
                    } else {
                        current_screen = is_multiplayer ? AppScreen::DeployScreen : AppScreen::ServerBrowser;
                    }
                    menu_system.SetScreen(current_screen);
                } else if (!net_client.IsConnecting() && net_client.GetRefusal().empty() && host_wait > 0.0f &&
                           WaitForSingleObject(hosted_server_pi.hProcess, 0u) == WAIT_TIMEOUT &&
                           net_client.Connect(mp_target_ip, mp_target_port, TcFullName(options_state.clan_tag, options_state.player_name))) {
                    // Our own server answers only when it has read its map
                } else if (!net_client.IsConnecting()) {
                    pending_mp_connect = false;
                    is_multiplayer = false;
                    status_banner = net_client.GetRefusal().empty() ? "CONNECTION TIMED OUT - CHECK SERVER" : "THE SERVER SAYS: " + net_client.GetRefusal();
                    std::printf("[Turncoat] Not joined: %s\n", status_banner.c_str());
                    current_screen = AppScreen::ServerBrowser;
                    menu_system.SetScreen(current_screen);
                }
            } else if (!net_client.IsConnected()) {
                is_multiplayer = false;
                war_sim.SetMenuBackgroundMode(true);
                status_banner = "CONNECTION TO THE SERVER LOST";
                std::printf("[Turncoat] %s\n", status_banner.c_str());
                current_screen = AppScreen::ServerBrowser;
                menu_system.SetScreen(current_screen);
                set_mouse_capture(hwnd, false);
            } else if (const MatchConfig& on = net_client.GetServerMatchConfig();
                       (on.map_name != guest_match.map_name || on.mod_name != guest_match.mod_name || on.mode != guest_match.mode || on.tc_rules != guest_match.tc_rules) &&
                       net_client.Connect(mp_target_ip, mp_target_port, TcFullName(options_state.clan_tag, options_state.player_name))) {
                // The server has gone on to another map: come in anew, which reads that one
                pending_mp_connect = true;
                pending_auto_deploy_mp = false;
                loading_progress = 0.35f;
                loading_status = "THE SERVER GOES ON TO " + on.map_name + "...";
                std::printf("[Turncoat] The server goes on to %s (%s)\n", on.map_name.c_str(), on.mod_name.c_str());
                current_screen = AppScreen::Loading;
                menu_system.SetScreen(current_screen);
                set_mouse_capture(hwnd, false);
            }

            if (net_client.IsConnected()) {
                keep_ai_players();
                if (current_screen == AppScreen::Playing || tc_joined) {
                    net_client.SendInput(gp_input, frame.hud.pos, frame.hud.yaw, frame.hud.pitch);
                }
                net_client.ShowOwnSoldier(tc_joined && war_sim.IsOutside());
                if (net_client.Poll(dt, frame, &level)) {
                    war_sim.FollowWrecks(frame, dt);
                    if (tc_joined) war_sim.LookFromOutside(frame, gp_input, dt);
                    war_sim.PopulateSoldierSkinningForFrame(frame, dt);
                }
                if (tc_joined) { // the career and the Battlelog are those of this computer
                    war_sim.CountDeeds(net_client.TakeDeeds(), frame, dt);
                    for (TcRoundReport& r : net_client.TakeReports()) war_sim.KeepReport(std::move(r));
                    net_client.SetRank(static_cast<uint8_t>(std::min(255u, war_sim.Career().Rank())));
                    net_client.SetSmoothing(options_state.picture.net_smoothing);
                }
                {
                    std::vector<std::string> incoming_chat;
                    net_client.PollChatMessages(incoming_chat);
                    for (const auto& cm : incoming_chat) {
                        push_chat_line(cm);
                    }
                }
                frame.hud.is_multiplayer = true;
                frame.hud.ping_ms = net_client.GetPingMs();
                frame.hud.poor_connection = net_client.IsPoor();
                frame.hud.show_scoreboard = gp_input.scoreboard_held || cfg.cli_scoreboard;
                frame.time_sec = app_time_sec;
                frame.dt_sec = dt;
                ensure_valid_camera(frame, level, app_time_sec, g_win.width, g_win.height);
            } else {
                // Keep live background scene while connecting
                keep_ai_players();
                war_sim.Tick(dt, gp_input);
                {
                    std::vector<std::pair<uint8_t, std::string>> cmd_msgs;
                    war_sim.pop_commander_chat_messages(cmd_msgs);
                }
                war_sim.BuildRenderFrame(frame);
                frame.hud.ai_inspector.show_ai_inspector = show_ai_inspector;
                frame.hud.radar_zoom_mode = radar_zoom_mode;
            }
        } else {
            if (gp_input.bot_count_delta != 0 && current_screen == AppScreen::Playing) {
                int32_t next_bots = static_cast<int32_t>(war_sim.GetBotCount()) + gp_input.bot_count_delta;
                next_bots = clamp_val<int32_t>(next_bots, 0, static_cast<int32_t>(kMaxSoldiers));
                war_sim.SetBotCount(static_cast<uint32_t>(next_bots));
                active_match.bot_count = static_cast<uint32_t>(next_bots);
            }

            StageClock::Mark("orders to the match");
            keep_ai_players();
            war_sim.Tick(dt, gp_input);
            StageClock::Mark("match");
            renderer.Finish();
            StageClock::Mark("waiting for the last picture");
            StageClock::Picture();
            {
                std::vector<std::pair<uint8_t, std::string>> cmd_msgs;
                war_sim.pop_commander_chat_messages(cmd_msgs);
                if (in_gameplay) {
                    for (const auto& cm : cmd_msgs) {
                        if (cm.second.empty()) continue;
                        std::string formatted = cm.second;
                        if (formatted.front() != '[') {
                            if (cm.first == 1) formatted = "[US CMD] " + formatted;
                            else if (cm.first == 2) formatted = "[OPFOR CMD] " + formatted;
                            else formatted = "[SYSTEM] " + formatted;
                        }
                        push_chat_line(formatted);
                    }
                }
            }
            war_sim.BuildRenderFrame(frame);
            last_sp_sim_time_sec = frame.time_sec;
            frame.hud.ai_inspector.show_ai_inspector = show_ai_inspector;
            frame.hud.radar_zoom_mode = radar_zoom_mode;
            total_craters_deformed += static_cast<uint32_t>(frame.new_terrain_craters.size());
            frame.hud.is_multiplayer = false;
            frame.hud.show_scoreboard = gp_input.scoreboard_held || cfg.cli_scoreboard;

            // Sprint 15 coastal/river SSR + Volumetric Clouds + TAA+CAS scenic camera override (zero jump, smooth convergence!)
            if (cfg.test_sprint15 == "water" && sprint15_water_cam.valid && current_screen == AppScreen::Playing) {
                const float drift = static_cast<float>(frame_index) * 0.035f;
                const Vec3 eye = sprint15_water_cam.base_pos + sprint15_water_cam.right * drift;
                const Vec3 fwd = sprint15_water_cam.fwd;
                const Vec3 rgt = sprint15_water_cam.right;
                const Vec3 up = normalize(cross(fwd, rgt), {0.0f, 1.0f, 0.0f});
                const float aspect = static_cast<float>(g_win.width) / static_cast<float>(std::max<uint32_t>(1, g_win.height));
                const float fov_deg = 68.0f;
                const float near_z = 0.25f;
                const float far_z = 3500.0f;

                frame.camera_pos = eye;
                frame.camera_fwd = fwd;
                frame.camera_right = rgt;
                frame.camera_up = up;
                frame.camera_view = Mat4::look_at_lh(eye, eye + fwd * 40.0f, up);
                frame.camera_proj = Mat4::perspective_lh(deg_to_rad(fov_deg), aspect, near_z, far_z);
                frame.camera_view_proj = frame.camera_view * frame.camera_proj;
                frame.camera_fov_deg = fov_deg;
                frame.near_plane = near_z;
                frame.far_plane = far_z;
                frame.hud.free_cam = true;
                frame.hud.pos = eye;
            }

            if (!cfg.test_e2e.empty() && current_screen == AppScreen::Playing) {
                auto apply_e2e_cam = [&](const Vec3& eye, const Vec3& target, float fov_deg, float near_z) {
                    const Vec3 fwd = normalize(target - eye, {0.0f, 0.0f, 1.0f});
                    const Vec3 rgt = normalize(cross({0.0f, 1.0f, 0.0f}, fwd), {1.0f, 0.0f, 0.0f});
                    const Vec3 up = normalize(cross(fwd, rgt), {0.0f, 1.0f, 0.0f});
                    const float aspect = static_cast<float>(g_win.width) / static_cast<float>(std::max<uint32_t>(1, g_win.height));
                    frame.camera_pos = eye;
                    frame.camera_fwd = fwd;
                    frame.camera_right = rgt;
                    frame.camera_up = up;
                    frame.camera_view = Mat4::look_at_lh(eye, target, up);
                    frame.camera_proj = Mat4::perspective_lh(deg_to_rad(fov_deg), aspect, near_z, 3500.0f);
                    frame.camera_view_proj = frame.camera_view * frame.camera_proj;
                    frame.camera_fov_deg = fov_deg;
                    frame.near_plane = near_z;
                    frame.far_plane = 3500.0f;
                    frame.hud.free_cam = true;
                    frame.hud.pos = eye;
                    frame.hud.near_vehicle_prompt = false;
                    frame.hud.interact_prompt.clear();
                };

                if (e2e_use_fixed_cam) {
                    apply_e2e_cam(e2e_cam_eye, e2e_cam_target, e2e_cam_fov, e2e_cam_near);
                    if (cfg.test_e2e == "b2k_road_vista") {
                        frame.audio_env_zone = AudioEnvZone::UrbanCanyon;
                    }
                } else if (e2e_veh_cam_mode != 0) {
                    if (e2e_target_veh_id < 0) {
                        int best_tier = 99;
                        for (const auto& rv : frame.vehicles) {
                            if (rv.is_wreck) continue;
                            int tier = 99;
                            if (e2e_veh_cam_mode == 1) {
                                if (rv.kind == VehicleKind::BlackHawk && rv.interior_mesh_id >= 0) tier = 0;
                                else if (rv.kind == VehicleKind::BlackHawk) tier = 1;
                                else if (rv.interior_mesh_id >= 0) tier = 2;
                                else if (rv.kind == VehicleKind::Heli) tier = 3;
                                else if (rv.kind == VehicleKind::Jet || rv.kind == VehicleKind::A10Warthog) tier = 4;
                            } else {
                                const bool has_missiles = (rv.mounted_missile_mask != 0u && rv.hardpoint_count > 0u);
                                if (has_missiles && rv.kind == VehicleKind::Jet) tier = 0;
                                else if (has_missiles && (rv.kind == VehicleKind::Heli || rv.kind == VehicleKind::A10Warthog || rv.kind == VehicleKind::StealthHeli)) tier = 1;
                                else if (rv.kind == VehicleKind::Jet) tier = 2;
                                else if (rv.kind == VehicleKind::Heli || rv.kind == VehicleKind::A10Warthog || rv.kind == VehicleKind::StealthHeli) tier = 3;
                            }
                            if (tier < best_tier) {
                                best_tier = tier;
                                e2e_target_veh_id = rv.vehicle_id;
                                if (tier == 0) break;
                            }
                        }
                    }
                    for (const auto& rv : frame.vehicles) {
                        if (rv.vehicle_id == e2e_target_veh_id) {
                            const Vec3 rgt{ std::cos(rv.yaw), 0.0f, -std::sin(rv.yaw) };
                            const Vec3 fwd{ std::sin(rv.yaw), 0.0f, std::cos(rv.yaw) };
                            if (e2e_veh_cam_mode == 1) {
                                const Vec3 eye = rv.pos + rgt * 5.6f + fwd * 1.8f + Vec3{ 0.0f, 1.25f, 0.0f };
                                const Vec3 tgt = rv.pos + Vec3{ 0.0f, 1.25f, 0.0f };
                                apply_e2e_cam(eye, tgt, 54.0f, 0.20f);
                            } else {
                                const Vec3 eye = rv.pos + rgt * 9.5f + fwd * 8.5f + Vec3{ 0.0f, 0.85f, 0.0f };
                                const Vec3 tgt = rv.pos + Vec3{ 0.0f, 1.15f, 0.0f };
                                apply_e2e_cam(eye, tgt, 52.0f, 0.20f);
                            }
                            break;
                        }
                    }
                }
            }
        }

        // Populate Flight HUD hardware stick badge, live stick deflection & drive SideWinder Force Feedback 2 motors
        frame.hud.flight.ffb_connected = ffb_joy.IsConnected() && ffb_joy.SupportsForceFeedback();
        if (!auto_capture || gp_input.joy_active) {
            frame.hud.flight.flight_stick_active = gp_input.joy_active;
        }
        if (gp_input.joy_active) {
            frame.hud.flight.stick_x = gp_input.joy_roll;
            frame.hud.flight.stick_y = gp_input.joy_pitch;
            frame.hud.flight.stick_rz = gp_input.joy_yaw;
        }
        if (ffb_joy.IsConnected() && !ffb_joy.GetDeviceName().empty()) {
            std::snprintf(frame.hud.flight.stick_name, sizeof(frame.hud.flight.stick_name), "%s",
                          ffb_joy.GetDeviceName().c_str());
        } else {
            frame.hud.flight.stick_name[0] = '\0';
        }
        if (current_screen == AppScreen::Playing && !commo_rose_open &&
            options_state.joystick_enabled && stick_flight_mode && !auto_capture && g_win.window_active) {
            ffb_joy.UpdateForceFeedback(frame.ffb, options_state.ffb_strength, dt);
        } else {
            ffb_joy.StopAllEffects();
        }

        // TC maps: a medic may still come
        const bool tc_on_the_floor = frame.hud.tc.active &&
            (frame.hud.tc.life == TcLifeState::ManDown || frame.hud.tc.life == TcLifeState::ReviveOffered);

        // A server's match on a TC map: the screens of whoever plays its soldier follow what happens to it as in a match of
        // one's own. The others look on, until the soldier becomes theirs.
        const bool tc_guest = is_multiplayer && frame.hud.tc.active;
        const bool tc_plays = tc_guest && net_client.Plays();
        if (tc_guest) {
            AppScreen to = current_screen;
            const bool in_match = current_screen == AppScreen::Playing || current_screen == AppScreen::DeathCam || current_screen == AppScreen::DeployScreen;
            if (tc_seat.over && !frame.hud.round_over) { // the next round: the sides change places
                DeployRequest dr = menu_system.GetDeploySelection();
                dr.team = NextSide(dr.team, SidesOf(static_cast<GameMode>(frame.hud.tc.mode)));
                menu_system.SetDeploySelection(dr);
                reset_chat_state();
                tc_seat.asked = false;
                if (current_screen == AppScreen::RoundEnd) to = tc_plays ? AppScreen::DeployScreen : AppScreen::Playing;
            } else if (!tc_plays && in_match) {
                to = AppScreen::Playing;
            } else if (tc_plays && tc_seat.looks_on && in_match && net_client.Away()) {
                to = AppScreen::DeployScreen;
            } else if (current_screen == AppScreen::DeployScreen && tc_seat.asked && !net_client.DeployWaits() && frame.hud.player_alive) {
                to = AppScreen::Playing;
            }
            if (to == AppScreen::Playing && to != current_screen) tc_seat.asked = false;
            if (tc_plays == tc_seat.looks_on) push_chat_line(tc_plays ? "[SERVER] There is a place for you now" : "[SERVER] Every place is taken: you look on until somebody leaves");
            tc_seat.looks_on = !tc_plays;
            tc_seat.over = frame.hud.round_over;
            if (to != current_screen) {
                current_screen = to;
                menu_system.SetScreen(to);
                set_mouse_capture(hwnd, to == AppScreen::Playing && !auto_capture);
            }
        }

        // Automatic gameplay screen transitions (DeathCam -> DeployScreen / Medic Revive -> Playing, RoundEnd)
        if (current_screen == AppScreen::Playing) {
            if (frame.hud.round_over) {
                current_screen = AppScreen::RoundEnd;
                menu_system.SetScreen(current_screen);
                set_mouse_capture(hwnd, false);
            } else if (!frame.hud.player_alive && (!is_multiplayer || tc_plays)) {
                current_screen = (frame.hud.death_timer > 0.0f || tc_on_the_floor) ? AppScreen::DeathCam : AppScreen::DeployScreen;
                menu_system.SetScreen(current_screen);
                set_mouse_capture(hwnd, false);
            }
        } else if (current_screen == AppScreen::DeathCam) {
            if (frame.hud.round_over) {
                current_screen = AppScreen::RoundEnd;
                menu_system.SetScreen(current_screen);
                set_mouse_capture(hwnd, false);
            } else if (frame.hud.player_alive || (!is_multiplayer && war_sim.IsPlayerAlive())) {
                current_screen = AppScreen::Playing;
                menu_system.SetScreen(current_screen);
                if (!auto_capture) {
                    set_mouse_capture(hwnd, true);
                }
            } else if (frame.hud.death_timer <= 0.01f && !tc_on_the_floor) {
                current_screen = AppScreen::DeployScreen;
                menu_system.SetScreen(current_screen);
                set_mouse_capture(hwnd, false);
            }
        } else if (current_screen == AppScreen::DeployScreen && frame.hud.round_over && frame.hud.tc.active) {
            current_screen = AppScreen::RoundEnd;
            menu_system.SetScreen(current_screen);
        }

        if (Vec3 from, at; cfg.scripted_input.Eye(frame_index, frame, from, at)) {
            preset_cam_eye = from;
            preset_cam_target = at;
            preset_cam_fov = 60.0f;
            preset_cam_near = 0.1f;
            preset_use_fixed_cam = true;
        }
        if (current_screen == AppScreen::Playing && preset_use_fixed_cam) {
            if ((cfg.camera_preset == 3 || cfg.camera_preset == 10 || cfg.camera_preset == 15 ||
                 cfg.camera_preset == 20 || cfg.camera_preset == 21 || cfg.camera_preset == 22) &&
                !preset3_reaimed_live && !frame.soldiers.empty() &&
                frame_index >= std::min<uint32_t>(40u, std::max<uint32_t>(1u, cfg.capture_frames / 2u))) {
                apply_camera_preset_choice(cfg.camera_preset, &frame.soldiers);
                preset3_reaimed_live = true;
            }
            const Vec3 fwd = normalize(preset_cam_target - preset_cam_eye, {0.0f, 0.0f, 1.0f});
            const Vec3 rgt = normalize(cross({0.0f, 1.0f, 0.0f}, fwd), {1.0f, 0.0f, 0.0f});
            const Vec3 up = normalize(cross(fwd, rgt), {0.0f, 1.0f, 0.0f});
            const float aspect = static_cast<float>(g_win.width) / static_cast<float>(std::max<uint32_t>(1, g_win.height));
            frame.camera_pos = preset_cam_eye;
            frame.camera_fwd = fwd;
            frame.camera_right = rgt;
            frame.camera_up = up;
            frame.camera_view = Mat4::look_at_lh(preset_cam_eye, preset_cam_target, up);
            frame.camera_proj = Mat4::perspective_lh(deg_to_rad(preset_cam_fov), aspect, preset_cam_near, 3500.0f);
            frame.camera_view_proj = frame.camera_view * frame.camera_proj;
            frame.camera_fov_deg = preset_cam_fov;
            frame.near_plane = preset_cam_near;
            frame.far_plane = 3500.0f;
            frame.hud.free_cam = true;
            frame.hud.pos = preset_cam_eye;
            frame.hud.near_vehicle_prompt = false;
            frame.hud.interact_prompt.clear();
            frame.audio_env_zone = preset_audio_zone;
            if (frame.held_model) { // this camera stands somewhere else: the player's arms do not belong in its picture
                frame.held_model.reset();
                std::erase_if(frame.skinned_draws, [](const SkinnedMeshDraw& d) { return d.is_1p_overlay; });
            }

            if (!level.static_lights.empty()) {
                frame.static_point_lights.clear();
                struct ScoredLight { size_t idx; float score; };
                std::vector<ScoredLight> candidates;
                candidates.reserve(level.static_lights.size());
                for (size_t i = 0; i < level.static_lights.size(); ++i) {
                    const StaticPointLightDef& sl = level.static_lights[i];
                    if (sl.radius <= 0.25f || sl.intensity <= 0.005f) continue;
                    const float d = distance(sl.pos, frame.camera_pos);
                    if (d > sl.radius + 260.0f) continue;
                    candidates.push_back({i, (sl.intensity * sl.radius) / (d + 8.0f)});
                }
                const size_t keep = std::min<size_t>(18u, candidates.size());
                if (keep > 0u) {
                    std::partial_sort(
                        candidates.begin(),
                        candidates.begin() + static_cast<std::ptrdiff_t>(keep),
                        candidates.end(),
                        [](const ScoredLight& a, const ScoredLight& b) { return a.score > b.score; });
                    frame.static_point_lights.reserve(keep);
                    for (size_t k = 0; k < keep; ++k) {
                        const StaticPointLightDef& sl = level.static_lights[candidates[k].idx];
                        DynamicPointLight dpl{};
                        dpl.pos = sl.pos;
                        dpl.radius = sl.radius;
                        dpl.color = sl.color;
                        dpl.intensity = sl.intensity;
                        frame.static_point_lights.push_back(dpl);
                    }
                }
            }
        }

        frame.stats.fps = smooth_fps;
        frame.stats.frame_ms = smooth_frame_ms;
        frame.stats.map_name = level.map_name;
        menu_system.SetTcRules(PlaysTcRules(level));
        if (current_screen == AppScreen::DeployScreen) preload_hands(chosen_deploy());
        frame.weather = active_match.weather;
        frame.weather_chosen = active_match.weather_chosen;
        frame.hud.commo_rose_open = (current_screen == AppScreen::Playing && commo_rose_open);
        frame.hud.chat_open = (current_screen == AppScreen::Playing && chat_open);
        frame.hud.chat_channel = chat_channel;
        frame.hud.chat_team_only = (chat_channel != 0u);
        std::snprintf(frame.hud.chat_input_buf, sizeof(frame.hud.chat_input_buf), "%s", chat_input.c_str());
        if (!is_multiplayer) { // a joined client gets them from the server
            if (frame.server_line_count < server_lines_read) server_lines_read = 0u;
            const size_t fresh = std::min<size_t>(frame.server_line_count - server_lines_read, frame.server_lines.size());
            for (size_t i = frame.server_lines.size() - fresh; i < frame.server_lines.size(); ++i) push_chat_line(frame.server_lines[i]);
            server_lines_read = frame.server_line_count;
        }
        frame.hud.chat_log = local_chat_log;
        frame.hud.chat_log_times = local_chat_times;
        frame.hud.ai_inspector.show_ai_inspector = (current_screen == AppScreen::Playing && show_ai_inspector);
        frame.hud.radar_zoom_mode = radar_zoom_mode;
        frame.ui_scale = ComputeEffectiveUiScale(g_win.width, g_win.height, options_state.ui_scale);
        frame.hud_size = options_state.ui_scale;
        frame.view_shake = gp_input.view_shake;
        if (!frame.minimap_bounds.valid() && level.minimap_bounds.valid()) {
            frame.minimap_bounds = level.minimap_bounds;
        }
        frame.hud.tc.large_map = tc_large_map || frame.hud.tc.remote == TcRemoteView::Mortar; // which is aimed on the map
        frame.hud.tc.show_fps = options_state.show_fps;
        frame.hud.tc.map_opacity = options_state.picture.map_opacity;
        frame.hud.tc.key_hints = options_state.picture.key_hints;
        frame.hud.tc.c4_as_in_tc = options_state.handling.c4_as_in_tc;
        frame.hud.tc.reload_hint = options_state.picture.reload_hint;
        frame.hud.tc.shakes = options_state.picture.hud_shake;
        app::FillTcHudDemo(cfg.hud_demo, auto_capture && !app::TcDemoMoves(cfg.hud_demo) ? 1.1f : app_time_sec, frame);
        ui::PrepareTcFrame(frame, menu_system.GetDeploySelection());
        frame.screen = current_screen;
        frame.render_3d_world = true;
        frame.ui_draw.clear();

        // --------------------------------------------------------------------
        // TC2 Menu / Server Browser / Deploy Screen / Scoreboard Update
        // --------------------------------------------------------------------
        show_career();
        ui::MenuContext mctx;
        mctx.screen = current_screen;
        mctx.screen_w = g_win.width;
        mctx.screen_h = g_win.height;
        mctx.dt_sec = dt;
        mctx.time_sec = app_time_sec;
        mctx.loading_progress = loading_progress;
        mctx.loading_status = loading_status;
        mctx.status_banner = status_banner;
        mctx.is_multiplayer = is_multiplayer;
        mctx.terrain_world_x = level.terrain.world_size_x;
        mctx.terrain_world_z = level.terrain.world_size_z;
        mctx.user_ui_scale = options_state.ui_scale;
        mctx.minimap_bounds = level.minimap_bounds;
        mctx.maps = &installed_maps;
        mctx.servers = &discovered_servers;
        if (!screen_sizes.empty()) mctx.screen_sizes = &screen_sizes;
        mctx.frame = &frame;
        mctx.ai = &ai_players.View();

        ui::MenuAction action = menu_system.UpdateAndBuildDrawList(mctx, ui_mouse, frame.ui_draw);
        current_screen = menu_system.GetScreen();
        frame.screen = current_screen;
        if (action.ui_sound != 0u && cfg.enable_audio) audio_eng.PlayUiSound(static_cast<audio::AudioEngine::UiSound>(action.ui_sound - 1u));

        // TC2 Commo-Rose tactical radial overlay during Playing
        if (current_screen == AppScreen::Playing && commo_rose_open && frame.hud.tc.active) {
            // TC's wheel, drawn by the HUD: a click picks, and so does letting go of a key that was held
            commo_rose_sec += dt;
            frame.ui_draw.show_cursor = true;
            const bool let_go = commo_rose_held && !g_win.keys.Held(Act::Spot);
            if (ui_mouse.lmb_clicked || ui_mouse.rmb_clicked || let_go) {
                if (!ui_mouse.rmb_clicked) {
                    const float unit = TcHudScale(static_cast<float>(g_win.width), static_cast<float>(g_win.height), frame.hud_size);
                    const int call = TcRosePick((ui_mouse.x - static_cast<float>(g_win.width) * 0.5f) / unit,
                                                 (ui_mouse.y - static_cast<float>(g_win.height) * 0.5f) / unit, TcLeadsSquad(frame.hud.tc));
                    tc_requests.tc_call = static_cast<uint8_t>(call + 1);
                    if (call == 6) pending_commo_order = SquadOrderType::FollowMe;
                    if (call == 11) pending_commo_order = ui::TcOrderAtAim(frame);
                }
                commo_rose_open = false;
                g_win.keys.Release(VK_LBUTTON);
                if (!auto_capture) set_mouse_capture(hwnd, true);
            }
            commo_rose_held = commo_rose_open && g_win.keys.Held(Act::Spot);
        } else if (current_screen == AppScreen::Playing && commo_rose_open) {
            CommoRoseResult cr = ui::UpdateCommoRose(
                ui_mouse,
                static_cast<float>(g_win.width),
                static_cast<float>(g_win.height),
                frame.hud,
                frame.ui_draw,
                options_state.ui_scale);
            if (cr.order != SquadOrderType::None) pending_commo_order = cr.order;
            if (cr.call_arty) pending_commo_arty = true;
            if (cr.call_uav) pending_commo_uav = true;
            if (cr.request_gadget) pending_commo_gadget = true;
            if (cr.close_requested) {
                commo_rose_open = false;
                g_win.keys.Release(VK_LBUTTON);
                if (!auto_capture) {
                    set_mouse_capture(hwnd, true);
                }
            }
        }

        // Handle Menu Actions
        if (frame.hud.tc.thrown_out != TcThrownOut::No && current_screen != AppScreen::MainMenu && action.type == ui::MenuActionType::None) {
            status_banner = frame.hud.tc.thrown_out == TcThrownOut::Idle ? "THROWN OUT: YOU DID NOTHING FOR TOO LONG" : "THROWN OUT: TOO MANY OF YOUR OWN SHOT";
            action.type = ui::MenuActionType::DisconnectToMainMenu;
        }
        battlelog.Follow(war_sim, app::BattlelogFiles::Ends(action.type));
        switch (action.type) {
            case ui::MenuActionType::None:
                break;

            case ui::MenuActionType::LaunchSingleplayer: {
                LoadClock::Say("START");
                if (is_multiplayer) {
                    net_client.Disconnect();
                    is_multiplayer = false;
                    pending_mp_connect = false;
                }
                const bool need_reload =
                    (to_lower_str(action.match_config.map_name) != to_lower_str(level.map_name)) ||
                    (to_lower_str(action.match_config.mod_name) != to_lower_str(level.mod_name)) ||
                    PlaysTcRules(action.match_config) != PlaysTcRules(level);
                const MatchConfig before = active_match;
                active_match = action.match_config;
                save_ini_if_allowed();
                status_banner.clear();
                if (name_set != 0u) war_sim.SetNameSet(++name_set);

                if (need_reload) {
                    // Render one clean Loading frame before synchronous level load
                    frame.screen = AppScreen::Loading;
                    frame.ui_scale = ComputeEffectiveUiScale(g_win.width, g_win.height, options_state.ui_scale);
                    frame.hud_size = options_state.ui_scale;
                    mctx.screen = AppScreen::Loading;
                    mctx.user_ui_scale = options_state.ui_scale;
                    mctx.minimap_bounds = level.minimap_bounds;
                    mctx.loading_progress = 0.0f;
                    mctx.loading_status.clear();
                    menu_system.SetScreen(AppScreen::Loading);
                    frame.ui_draw.clear();
                    menu_system.UpdateAndBuildDrawList(mctx, UiMouseInput{}, frame.ui_draw);
                    frame.weather = active_match.weather;
                    frame.weather_chosen = active_match.weather_chosen;
                    renderer.Render(frame);

                    if (!load_level_into_engine(cfg.game_root, active_match, cfg.enable_audio, false,
                                                hwnd, level, war_sim, renderer, audio_eng, false)) {
                        status_banner = "FAILED TO LOAD " + active_match.map_name;
                        if (g_win.running) { // the game must not start with it the next time
                            active_match = before;
                            menu_system.SetMatchConfig(active_match);
                            save_ini_if_allowed();
                        }
                        current_screen = AppScreen::SingleplayerSetup;
                        menu_system.SetScreen(current_screen);
                        break;
                    }
                    preset_collider_built = false;
                    preset_collider.Clear();
                    preset_use_fixed_cam = false;
                } else {
                    sim::SimConfig sim_cfg;
                    sim_cfg.initial_bot_count = active_match.bot_count;
                    sim_cfg.thread_count = active_match.threads;
                    sim_cfg.seed = 1337;
                    sim_cfg.match = active_match;
                    WorkWhileDrawing([&] { LoadClock::Part part("sim.Init"); return war_sim.Init(level, sim_cfg); });
                    war_sim.SetMatchConfig(active_match);
                    WaitForGraphics([&] { return renderer.MaterialsReady(); }); // it has only been the background of the menu so far
                }
                reset_chat_state();
                war_sim.SetMenuBackgroundMode(true);
                war_sim.HoldRoundForPlayer(options_state.match_waits);
                current_screen = AppScreen::DeployScreen;
                menu_system.SetScreen(current_screen);
                prev_time = std::chrono::steady_clock::now();
                break;
            }

            case ui::MenuActionType::RefreshServers:
                discovered_servers.clear();
                net_client.BeginDiscovery(net::kDefaultDiscoveryPort, net::kDefaultGamePort);
                server_refresh_timer = 0.0f;
                status_banner.clear();
                break;

            case ui::MenuActionType::JoinServer: {
                mp_target_ip = action.target_ip.empty() ? "127.0.0.1" : action.target_ip;
                mp_target_port = action.target_port ? action.target_port : net::kDefaultGamePort;
                host_auto_join_delay = host_wait = 0.0f;
                std::string conn_err;
                if (net_client.Connect(mp_target_ip, mp_target_port, TcFullName(options_state.clan_tag, options_state.player_name), &conn_err)) {
                    reset_chat_state();
                    is_multiplayer = true;
                    pending_mp_connect = true;
                    pending_auto_deploy_mp = false;
                    current_screen = AppScreen::Loading;
                    menu_system.SetScreen(current_screen);
                    loading_progress = 0.35f;
                    loading_status = "CONNECTING TO " + mp_target_ip + ":" + std::to_string(mp_target_port) + "...";
                    status_banner.clear();
                } else {
                    status_banner = "CONNECT ERROR: " + conn_err;
                }
                break;
            }

            case ui::MenuActionType::HostDedicatedServer: {
                active_match = action.match_config;
                save_ini_if_allowed();
                PROCESS_INFORMATION pi{};
                if (has_hosted_server) { // it would keep the port, and the player would come back to its map
                    TerminateProcess(hosted_server_pi.hProcess, 0u);
                    WaitForSingleObject(hosted_server_pi.hProcess, 2000u);
                }
                ai_players.Close(war_sim); // it has the door from now on
                if (spawn_local_dedicated_server(active_match, options_state, cfg.game_root, cfg.tc_root, "--ai-notes \"" + (ai_notes.empty() ? std::string("none") : ai_notes.string()) + "\" " + cfg.server_args, pi)) {
                    if (has_hosted_server) {
                        CloseHandle(hosted_server_pi.hProcess);
                        CloseHandle(hosted_server_pi.hThread);
                    }
                    hosted_server_pi = pi;
                    has_hosted_server = true;
                    mp_target_ip = "127.0.0.1";
                    mp_target_port = active_match.port;
                    status_banner = "DEDICATED SERVER LAUNCHED ON PORT " + std::to_string(active_match.port);
                    if (action.auto_join_hosted) {
                        current_screen = AppScreen::Loading;
                        menu_system.SetScreen(current_screen);
                        loading_progress = 0.25f;
                        loading_status = "STARTING DEDICATED SERVER (" + active_match.map_name + ")...";
                        host_auto_join_delay = 1.6f;
                        host_wait = 90.0f;
                    } else {
                        current_screen = AppScreen::ServerBrowser;
                        menu_system.SetScreen(current_screen);
                        net_client.BeginDiscovery(net::kDefaultDiscoveryPort, active_match.port);
                    }
                } else {
                    status_banner = "FAILED TO START turncoat_server.exe";
                }
                break;
            }

            case ui::MenuActionType::DeployPlayer:
                active_loadouts = menu_system.ShowsTcScreens() ? menu_system.GetDeploySelection().loadout : action.deploy_request.loadout;
                save_ini_if_allowed();
                if (is_multiplayer && net_client.IsConnected()) {
                    net_client.SendDeploy(action.deploy_request);
                    tc_seat.asked = true;
                    if (tc_guest) break; // the server says when
                } else {
                    war_sim.SetMenuBackgroundMode(false);
                    war_sim.DeployPlayer(action.deploy_request);
                }
                current_screen = AppScreen::Playing;
                menu_system.SetScreen(current_screen);
                if (!auto_capture) {
                    set_mouse_capture(hwnd, true);
                }
                break;

            case ui::MenuActionType::ResumeGame:
                current_screen = AppScreen::Playing;
                menu_system.SetScreen(current_screen);
                if (!auto_capture) {
                    set_mouse_capture(hwnd, true);
                }
                break;

            case ui::MenuActionType::OpenDeployScreen:
                current_screen = AppScreen::DeployScreen;
                menu_system.SetScreen(current_screen);
                set_mouse_capture(hwnd, false);
                break;

            case ui::MenuActionType::SwitchTeam: {
                DeployRequest dr = menu_system.GetDeploySelection();
                dr.team = NextSide(dr.team, frame.hud.tc.side != 0u ? kMaxSides : 2u);
                menu_system.SetDeploySelection(dr);
                if (tc_guest && frame.hud.player_alive) tc_requests.tc_give_up = true; // nobody changes sides alive on a server
                current_screen = AppScreen::DeployScreen;
                menu_system.SetScreen(current_screen);
                set_mouse_capture(hwnd, false);
                break;
            }

            case ui::MenuActionType::PlayAgain:
                LoadClock::Say("PLAY AGAIN");
                if (!is_multiplayer) {
                    sim::SimConfig sim_cfg;
                    sim_cfg.initial_bot_count = active_match.bot_count;
                    sim_cfg.thread_count = active_match.threads;
                    sim_cfg.seed = 1337 + frame_index;
                    sim_cfg.match = active_match;
                    WorkWhileDrawing([&] { LoadClock::Part part("sim.Init"); return war_sim.Init(level, sim_cfg); });
                    war_sim.SetMatchConfig(active_match);
                    war_sim.SetMenuBackgroundMode(true);
                    war_sim.HoldRoundForPlayer(options_state.match_waits);
                    if (PlaysTcRules(active_match)) { // the sides change places
                        DeployRequest dr = menu_system.GetDeploySelection();
                        dr.team = NextSide(dr.team, SidesOf(active_match.mode));
                        menu_system.SetDeploySelection(dr);
                    }
                }
                reset_chat_state();
                current_screen = AppScreen::DeployScreen;
                menu_system.SetScreen(current_screen);
                set_mouse_capture(hwnd, false);
                break;

            case ui::MenuActionType::NextMap:
                if (!installed_maps.empty() && !is_multiplayer) {
                    size_t next_idx = 0;
                    for (size_t i = 0; i < installed_maps.size(); ++i) {
                        if (to_lower_str(installed_maps[i].map_name) == to_lower_str(active_match.map_name)) {
                            next_idx = (i + 1) % installed_maps.size();
                            break;
                        }
                    }
                    const MatchConfig before = active_match;
                    active_match.mod_name = installed_maps[next_idx].mod_name;
                    active_match.map_name = installed_maps[next_idx].map_name;
                    active_match.mode = ModeOnMap(active_match);
                    menu_system.SetMatchConfig(active_match);
                    if (!load_level_into_engine(cfg.game_root, active_match, cfg.enable_audio, false,
                                                hwnd, level, war_sim, renderer, audio_eng, false)) {
                        status_banner = "FAILED TO LOAD " + active_match.map_name;
                        if (g_win.running) { // the game must not start with it the next time
                            active_match = before;
                            menu_system.SetMatchConfig(active_match);
                        }
                        war_sim.SetMenuBackgroundMode(true);
                        reset_chat_state();
                        current_screen = AppScreen::SingleplayerSetup;
                        menu_system.SetScreen(current_screen);
                        set_mouse_capture(hwnd, false);
                        break;
                    }
                    preset_collider_built = false;
                    preset_collider.Clear();
                    preset_use_fixed_cam = false;
                    war_sim.SetMenuBackgroundMode(true);
                    war_sim.HoldRoundForPlayer(options_state.match_waits);
                }
                reset_chat_state();
                current_screen = AppScreen::DeployScreen;
                menu_system.SetScreen(current_screen);
                set_mouse_capture(hwnd, false);
                break;

            case ui::MenuActionType::StartWithoutMe:
                war_sim.HoldRoundForPlayer(false);
                break;

            case ui::MenuActionType::RestartCareer: {
                // Nothing is lost: the old one stays beside the new one
                const std::time_t clock = std::time(nullptr);
                char day[32]{};
                if (std::tm local{}; localtime_s(&local, &clock) == 0) std::strftime(day, sizeof(day), "%Y-%m-%d_%H%M%S", &local);
                std::filesystem::path old = career_file;
                old.replace_filename(career_file.stem().string() + "_until_" + day + ".txt");
                if (career_kept && !ReplaceTextFile(old, war_sim.GetCareer())) {
                    std::fprintf(stderr, "[Turncoat] cannot write %s, so the career goes on\n", old.string().c_str());
                    break;
                }
                if (!battlelog.StartOver(day)) std::fprintf(stderr, "[Turncoat] the Battlelog could not be put aside, so it goes on\n");
                war_sim.SetCareer({});
                career_saved = war_sim.Career().Revision() + 1u;
                save_career(true);
                break;
            }

            case ui::MenuActionType::DisconnectToMainMenu:
                if (is_multiplayer) {
                    net_client.Disconnect();
                    is_multiplayer = false;
                    pending_mp_connect = false;
                }
                host_auto_join_delay = host_wait = 0.0f;
                reset_chat_state();
                preset_use_fixed_cam = false;
                war_sim.SetMenuBackgroundMode(true);
                current_screen = current_screen == AppScreen::Loading ? AppScreen::ServerBrowser : AppScreen::MainMenu;
                menu_system.SetScreen(current_screen);
                set_mouse_capture(hwnd, false);
                break;

            case ui::MenuActionType::AskAiIn:
                options_state.ai = action.options.ai;
                save_ini_if_allowed();
                ai_players.AskIn(options_state.ai, battlelog.People());
                break;

            case ui::MenuActionType::SendAiOff:
                ai_players.SendOff(action.ai_tag);
                break;

            case ui::MenuActionType::EndAi:
                ai_players.End(action.ai_number);
                break;

            case ui::MenuActionType::ApplyOptions:
                if (action.options.holiday_spirit != options_state.holiday_spirit) SetHoliday(static_cast<HolidaySpirit>(action.options.holiday_spirit));
                options_state = action.options;
                if (options_state.ai.door == AiDoor::Lan && options_state.ai.code.empty()) options_state.ai.code = app::AiPlayers::NewCode();
                options_state.detected_stick_name = ffb_joy.GetDeviceName();
                options_state.detected_stick_ffb = ffb_joy.SupportsForceFeedback();
                g_win.keys.bound = options_state.keys;
                menu_system.SetOptions(options_state);
                apply_picture();
                g_effects.SetQuality(options_state.picture.effects);
                war_sim.SetEarning(options_state.earn_unlocks);
                war_sim.SetPlayerName(TcFullName(options_state.clan_tag, options_state.player_name));
                war_sim.SetFieldOfView(options_state.picture.field_of_view);
                war_sim.SetHouseRules(options_state.rules);
                if (!options_state.match_waits) war_sim.HoldRoundForPlayer(false);
                if (cfg.enable_audio) apply_sound_options(options_state);
                if (!options_state.joystick_enabled || options_state.ffb_strength <= 0.01f) {
                    ffb_joy.StopAllEffects();
                }
                TcColorblindOn() = options_state.picture.colorblind;
                set_fullscreen(hwnd, options_state.fullscreen);
                want_picture_size(hwnd, options_state.picture.width, options_state.picture.height);
                save_ini_if_allowed();
                break;

            case ui::MenuActionType::SaveLoadout:
                active_loadouts = action.deploy_request.loadout;
                save_ini_if_allowed();
                break;

            case ui::MenuActionType::QuitApp:
                g_win.running = false;
                break;

            case ui::MenuActionType::TcSquad:
                tc_requests.tc_squad_op = action.squad_op;
                tc_requests.tc_squad_id = action.squad_id;
                break;

            case ui::MenuActionType::TcSuicide:
                tc_requests.tc_give_up = true;
                current_screen = AppScreen::Playing;
                menu_system.SetScreen(current_screen);
                if (!auto_capture) set_mouse_capture(hwnd, true);
                break;
        }
        keep_to_level();

        // --------------------------------------------------------------------
        // Render 3D HDR World + 2D TC2 HUD & Menus
        // --------------------------------------------------------------------
        frame.weather = active_match.weather;
        frame.weather_chosen = active_match.weather_chosen;
        if (cfg.no_hud) frame.ui_draw.draw_ingame_hud = false;
        if (cfg.scripted_input.Now("bare", frame_index)) { // nothing of their own in the way of the picture
            frame.held_model.reset();
            frame.skinned_draws.clear();
            frame.hud.free_cam = true;
        }
        gallery.Camera(frame);
        if (tour_at < tour.size() && !tour[tour_at].effect.empty() && tour[tour_at].effect[0] == '@') {
            const TourStop& t = tour[tour_at];
            const auto stand = [&](const Vec3& at, const Vec3& along, const Vec3& look) {
                const Vec3 fwd = normalize(Vec3{ along.x, 0.0f, along.z }, { 0.0f, 0.0f, 1.0f });
                cfg.camera_pos_override = at + Vec3{ fwd.z, 0.0f, -fwd.x } * t.eye.x + Vec3{ 0.0f, t.eye.y, 0.0f } - fwd * t.eye.z;
                cfg.camera_look_override = look;
                apply_camera_preset_choice(-1, nullptr);
                tour_found = frame_index;
                tour_next_frame = frame_index + std::max(2u, t.age);
                // The effect of this very event is left out where the camera was until now
                frame.camera_pos = cfg.camera_pos_override;
                frame.camera_fwd = normalize(look - frame.camera_pos, fwd);
                std::printf("[Turncoat] TOUR: %s stands at %.2f,%.2f,%.2f looks at %.2f,%.2f,%.2f\n", t.name.c_str(), frame.camera_pos.x, frame.camera_pos.y, frame.camera_pos.z, look.x, look.y, look.z);
            };
            if (tour_found == 0u) {
                tour_next_frame = frame_index + 1000u;
                if (t.effect == "@shot") {
                    for (const TcShotEvent& s : frame.shots) {
                        if (s.by_player || s.held != 0u || (t.look.x > 0.0f && distance(s.pos, frame.camera_pos) > t.look.x) || (t.look.y > 0.0f && !s.silenced)) continue;
                        tour_who = s.soldier;
                        stand(s.pos, s.dir, s.pos + s.dir * 5.0f);
                        break;
                    }
                } else if (t.effect == "@blast") {
                    for (const TcFxEvent& e : frame.fx_events) {
                        if (e.ground == TcSurface::Count) continue;
                        stand(e.ground_pos, { 0.0f, 0.0f, 1.0f }, e.ground_pos);
                        break;
                    }
                } else if (t.effect == "@flight") {
                    // look.x = 1: no hand grenades, look.y = seconds it has to have flown already
                    static std::vector<std::pair<uint32_t, uint32_t>> since;
                    for (const TcFlight& g : frame.flights) {
                        const bool hand = g.kind == TcFlight::HandGrenade;
                        if (hand && t.look.x > 0.0f) continue;
                        const auto it = std::find_if(since.begin(), since.end(), [&](const auto& s) { return s.first == g.id; });
                        const bool first = it == since.end();
                        const uint32_t flying = first ? frame_index : it->second;
                        if (first) since.push_back({ g.id, frame_index });
                        if (static_cast<float>(first ? 0u : frame_index - flying) * frame.dt_sec < t.look.y) continue;
                        stand(g.pos, g.dir, g.pos + g.dir * ((hand ? 15.0f : 90.0f) * static_cast<float>(t.age) * frame.dt_sec));
                        break;
                    }
                } else if (t.effect == "@tracer") {
                    for (const TracerInstance& r : frame.tracers) {
                        if (length(r.end - r.start) < 0.5f) continue;
                        const Vec3 along = normalize(r.end - r.start);
                        const Vec3 then = r.end + along * (600.0f * static_cast<float>(std::max(2u, t.age)) * frame.dt_sec);
                        stand(then, along, then);
                        break;
                    }
                } else if (t.effect.compare(0u, 4u, "@fx:") == 0) {
                    for (const TcFxEvent& e : frame.fx_events) {
                        if (e.fx != TcName(t.effect.substr(4u))) continue;
                        stand(e.pos, { 0.0f, 0.0f, 1.0f }, e.pos + Vec3{ 0.0f, 1.0f, 0.0f });
                        break;
                    }
                } else if (t.effect == "@dead") {
                    // Somebody who was killed; look.x = how many others to pass over, look.y = only this way of dying (7 = by an explosion)
                    float others = t.look.x;
                    for (const SoldierInstance& s : frame.soldiers) {
                        if ((s.team_and_flags & (1u << 6)) == 0u || (t.look.y > 0.0f && static_cast<float>(unpack_soldier_death_mode(s.team_and_flags)) != t.look.y)) continue;
                        if ((others -= 1.0f) >= 0.0f) continue;
                        stand(s.pos, { std::sin(s.yaw), 0.0f, std::cos(s.yaw) }, s.pos);
                        break;
                    }
                } else if (t.effect == "@light" && level.tc_carried) {
                    float others = t.look.y;
                    for (const CarriedMeshInstance& c : frame.carried) {
                        if (c.soldier >= frame.soldier_weapon_transforms.size() || (frame.soldiers[c.soldier].team_and_flags & (1u << 6)) != 0u ||
                            level.tc_carried->meshes[c.mesh].name.find(t.look.x > 1.0f ? "rifle_scope_3p" : t.look.x > 0.0f ? "/targetpointer/" : "/flashlight/") == std::string::npos) continue;
                        const Mat4& gun = frame.soldier_weapon_transforms[c.soldier];
                        const float yaw = frame.soldiers[c.soldier].yaw;
                        if (dot(normalize(gun.transform_dir({ 0.0f, 0.0f, 1.0f })), { std::sin(yaw), 0.0f, std::cos(yaw) }) < 0.9f || (others -= 1.0f) >= 0.0f) continue; // carries it, does not aim
                        stand({ gun.m[3][0], gun.m[3][1], gun.m[3][2] }, gun.transform_dir({ 0.0f, 0.0f, 1.0f }), { gun.m[3][0], gun.m[3][1], gun.m[3][2] });
                        break;
                    }
                } else if (t.effect == "@run") {
                    // Somebody on the move; look.x = least speed in m/s
                    for (size_t i = 0u; i < frame.soldiers.size() && i < tour_people.size() && frame.dt_sec > 0.0f; ++i) {
                        const Vec3 at = frame.soldiers[i].pos, v = (at - tour_people[i]) / frame.dt_sec;
                        if ((frame.soldiers[i].team_and_flags & (1u << 6)) != 0u || length(v) < std::max(1.0f, t.look.x) || length(v) > 9.0f) continue;
                        const Vec3 then = at + v * (static_cast<float>(t.age) * frame.dt_sec) + Vec3{ 0.0f, 0.9f, 0.0f };
                        stand(then, v, then);
                        break;
                    }
                    tour_people.clear();
                    for (const SoldierInstance& s : frame.soldiers) tour_people.push_back(s.pos);
                } else {
                    for (const TcImpactEvent& i : frame.impacts) {
                        if ((i.surface == TcSurface::Flesh) != (t.effect == "@hit") || i.surface == TcSurface::Glass) continue;
                        if (t.look.x > 0.0f && static_cast<float>(i.surface) != t.look.x) continue;
                        if (t.effect == "@hit") stand(i.pos, i.travel, i.pos + i.travel * 0.6f);
                        else if (std::fabs(i.normal.y) < 0.4f) stand(i.pos, -i.normal, i.pos);
                        else continue;
                        std::printf("[Turncoat] TOUR: %s surface %d kind %d at %.1f,%.1f,%.1f\n", t.name.c_str(), static_cast<int>(i.surface), static_cast<int>(i.kind), i.pos.x, i.pos.y, i.pos.z);
                        break;
                    }
                }
            } else if (t.effect == "@shot" && frame_index > tour_found + 24u) {
                for (const TcShotEvent& s : frame.shots) if (s.soldier == tour_who) tour_next_frame = std::min(tour_next_frame, frame_index + 1u);
            }
        } else if (tour_at < tour.size() && !tour[tour_at].effect.empty() && tour[tour_at].effect[0] == '=') {
            const TourStop& t = tour[tour_at];
            const std::string what = t.effect.substr(1);
            PlayerHudState& h = frame.hud;
            h.hp = h.max_hp;
            h.player_alive = true;
            h.free_cam = false;
            if (what == "turn") {
                const float a = t.dir.x * static_cast<float>(static_cast<int32_t>(tour_next_frame) - static_cast<int32_t>(frame_index));
                const Vec3 d = t.look - t.eye;
                cfg.camera_look_override = t.eye + Vec3{ d.x * std::cos(a) + d.z * std::sin(a), d.y, d.z * std::cos(a) - d.x * std::sin(a) };
                apply_camera_preset_choice(-1, nullptr);
            } else if (what == "walk") {
                // On the way to the place with dir metres a second, all the time
                const Vec3 back = t.dir * (static_cast<float>(static_cast<int32_t>(tour_next_frame) - static_cast<int32_t>(frame_index)) / 60.0f);
                cfg.camera_pos_override = t.eye - back;
                cfg.camera_look_override = t.look - back;
                apply_camera_preset_choice(-1, nullptr);
            } else if (what == "sun" && level.tc_look && !level.tc_look->environments.empty()) {
                // Into the sun, turned away from it by dir.x and dir.y radians
                const Vec3 s = level.tc_look->environments[0].sun_dir;
                const float yaw = std::atan2(s.x, s.z) + t.dir.x, pitch = std::asin(std::clamp(s.y, -1.0f, 1.0f)) + t.dir.y;
                cfg.camera_look_override = t.eye + Vec3{ std::sin(yaw) * std::cos(pitch), std::sin(pitch), std::cos(yaw) * std::cos(pitch) } * 50.0f;
                apply_camera_preset_choice(-1, nullptr);
            } else if (frame_index + t.age >= tour_next_frame) {
                const float much = t.dir.x > 0.0f ? t.dir.x : 1.0f;
                if (what == "hurt") { h.hp = h.max_hp * (1.0f - much); h.hit_dir_angle = t.dir.y; }
                else if (what == "faint") h.hp = h.max_hp * (t.dir.x > 0.0f ? t.dir.x : 0.15f);
                else if (what == "night") { frame.flir_mode = 3u; h.ads_active = true; frame.sight_glass = { 0.0f, 0.0f, 0.55f * much, 1.0f }; }
                else if (what == "heat") frame.flir_mode = 1u;
                else if (what == "drone" || what == "robot" || what == "laser") { h.tc.remote = what == "drone" ? TcRemoteView::Mav : what == "robot" ? TcRemoteView::EodBot : TcRemoteView::Soflam; h.tc.remote_range_m = 47.0f; h.tc.remote_state = {}; h.tc.remote_state.age = 20.0f; h.tc.remote_state.health01 = much; }
                else if (what == "outside") h.tc.out_of_bounds_sec = 7.0f;
                else if (what == "fire") h.suppression = much;
                else if (what == "crater") { // one grenade hole where the camera looks, dir.x = how large
                    if (frame_index + t.age == tour_next_frame) frame.new_terrain_craters.push_back({ t.look, 2.5f * much, 0.45f * much });
                }
                else if (what == "rocket") { // one flies past on the right
                    const Vec3 along = normalize(t.look - t.eye);
                    const float way = static_cast<float>(frame_index + t.age - tour_next_frame) * frame.dt_sec * 100.0f;
                    frame.flights.push_back({ 0x7FFFFFF1u, t.eye + Vec3{ along.z * 1.5f, 0.6f, along.x * -1.5f } + along * (way - 3.0f), along, TcFlight::Rocket });
                }
            }
        } else if (tour_at < tour.size() && !tour[tour_at].effect.empty() && frame_index + 1u + tour[tour_at].age == tour_next_frame) {
            if (!g_effects.Play(TcName(tour[tour_at].effect), tour[tour_at].look, tour[tour_at].dir)) std::printf("[Turncoat] TOUR: no effect '%s'\n", tour[tour_at].effect.c_str());
        }
        const auto fx_start = std::chrono::steady_clock::now();
        StageClock::Mark("menus, screens");
        war_sim.LookAround(frame);
        StageClock::Mark("lamps on guns");
        g_effects.Update(frame);
        StageClock::Mark("effects: moving them");
        render::AddWallEdges(frame, level);
        g_holiday.Dress(frame);
        g_gunfire.Update(frame);
        StageClock::Mark("wall edges, holiday, empty cases");
        const float fx_ms = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - fx_start).count();
        // These cameras stand beside a stranger: our own gun would only be in the way
        if (tour_at < tour.size() && tour[tour_at].effect[0] == '@') {
            frame.hud.free_cam = true;
            std::erase_if(frame.skinned_draws, [](const SkinnedMeshDraw& d) { return d.is_1p_overlay; });
        }
        look_as_far(frame, level.tc_place.sight);
        renderer.Render(frame);
        LoadClock::Picture();
        if (LoadClock::On()) {
            static AppScreen shown = AppScreen::Loading;
            if (shown != current_screen) LoadClock::Say(AppScreenName(shown = current_screen));
            const RenderPerfStats perf = renderer.GetRenderPerfStats();
            char what[160];
            std::snprintf(what, sizeof(what), "%s, picture %u, match %.2f, effects %.2f, drawing %.2f, graphics card %.2f", AppScreenName(current_screen), frame_index, frame.stats.sim_ms, fx_ms, perf.cpu_render_ms, perf.gpu_ms);
            LoadClock::Frame(what);
        }
        if (const std::string file = gallery.Picture(); !file.empty()) save_screenshot_auto(renderer, file);
        bool take = cfg.scripted_input.Now("shot", frame_index) || cfg.scripted_input.Shows(frame_index);
        if (cfg.scripted_input.Now("snaps", frame_index)) { // a moment after every change of screen or of the player's fate
            static uint32_t was = UINT32_MAX, due = 0u;
            const uint32_t is = static_cast<uint32_t>(current_screen) * 16u + static_cast<uint32_t>(frame.hud.tc.life);
            if (is != was) { was = is; due = frame_index + 25u; }
            take = take || frame_index == due;
        }
        if (has_screenshot && take) {
            const std::filesystem::path to(cfg.screenshot_path);
            save_screenshot_auto(renderer, (to.parent_path() / (to.stem().string() + "_" + std::to_string(frame_index) + to.extension().string())).string());
        }
        if (gallery.Finished()) {
            std::printf("[Turncoat] Gallery done, %u pictures with empty hands\n", gallery.EmptyHands());
            break;
        }
        auto f_end = std::chrono::steady_clock::now();

        double this_frame_ms = std::chrono::duration<double, std::milli>(f_end - f_start).count() + last_picture_ms;
        if (frame_index >= 2) {
            float cur_ms = static_cast<float>(std::max(this_frame_ms, 0.05));
            float cur_fps = 1000.0f / cur_ms;
            if (frame_index == 2) {
                smooth_frame_ms = cur_ms;
                smooth_fps = cur_fps;
            } else {
                smooth_frame_ms = smooth_frame_ms * 0.90f + cur_ms * 0.10f;
                smooth_fps = smooth_fps * 0.90f + cur_fps * 0.10f;
            }
        }
        if (frame_index >= 5) {
            total_frame_ms += this_frame_ms;
            total_sim_ms += frame.stats.sim_ms;
            total_ant_ms += frame.stats.ant_eval_ms;
            if (cfg.bench) {
                const RenderPerfStats perf = renderer.GetRenderPerfStats();
                total_cpu_render_ms += perf.cpu_render_ms;
                total_gpu_ms += perf.gpu_ms;
            }
            total_ant_evals += frame.ant_eval_count;
            total_ant_hits += frame.ant_cache_hits;
            if (cfg.bench) bench_frame_ms.push_back(this_frame_ms);
            ++measured_frames;
        }

        if (cfg.enable_audio && (!auto_capture || wav_capture_started)) {
            if (!auto_capture) {
                sync_music_for_screen(current_screen);
            }

            Vec3 listener_vel = {0.0f, 0.0f, 0.0f};
            if (has_prev_listener && dt > 0.0005f) {
                Vec3 delta = frame.camera_pos - prev_listener_pos;
                if (length(delta) < 120.0f) {
                    listener_vel = delta / dt;
                }
            }
            prev_listener_pos = frame.camera_pos;
            has_prev_listener = true;
            audio_eng.SetListener(frame.camera_pos, frame.camera_fwd, frame.camera_right, listener_vel);

            if (audio_eng.ProcessTcAudio(frame, current_screen, listener_vel, dt)) {
                // Operation Metro has TC's own sounds.
            } else if (current_screen == AppScreen::Playing || current_screen == AppScreen::DeathCam) {
                if (!has_env_zone || frame.audio_env_zone != last_env_zone) {
                    audio_eng.SetEnvironmentZone(frame.audio_env_zone);
                    last_env_zone = frame.audio_env_zone;
                    has_env_zone = true;
                }
                const float roar_intensity = wav_capture_started ? std::max(frame.combat_intensity, 0.30f) : frame.combat_intensity;
                audio_eng.SetAmbientWarRoar(roar_intensity);
                audio_eng.ProcessFrameAudio(frame);
                if (wav_capture_started && frame_index == 2u) {
                    if (cfg.test_e2e == "b2k_road_vista") {
                        audio_eng.PlaySpatial("rifle", frame.camera_pos + frame.camera_fwd * 24.0f + frame.camera_right * 6.0f, 0.70f, 1.0f, 350.0f);
                        audio_eng.PlaySpatial("amb_explosion_distant", frame.camera_pos - frame.camera_fwd * 22.0f, 0.78f, 0.95f, 450.0f);
                    } else if (cfg.test_e2e == "destruction_post") {
                        const Vec3 blast_pos = level.destruction_lab.valid
                            ? level.destruction_lab.bay_centers[0]
                            : (frame.camera_pos + frame.camera_fwd * 24.0f);
                        audio_eng.PlaySpatial("concrete_collapse", blast_pos, 0.85f, 0.92f, 250.0f);
                        audio_eng.PlaySpatial("explosion", blast_pos + Vec3{4.0f, 1.0f, 0.0f}, 0.72f, 0.88f, 350.0f);
                    }
                }
            } else {
                if (!has_env_zone || last_env_zone != AudioEnvZone::Open) {
                    audio_eng.SetEnvironmentZone(AudioEnvZone::Open);
                    last_env_zone = AudioEnvZone::Open;
                    has_env_zone = true;
                }
                audio_eng.SetAmbientWarRoar(0.0f);
                audio_eng.SetHelicopterLoop(false, 0.0f, 0.0f);
                if (!auto_capture && current_screen == AppScreen::RoundEnd && !was_round_over) {
                    const bool won = frame.hud.winner_team == TcOwnSide(frame.hud.tc, frame.hud.player_team);
                    audio_eng.PlayRadio(won ? "radio_victory" : "radio_defeat", 0.80f);
                }
            }
            was_round_over = (current_screen == AppScreen::RoundEnd);

            if (wav_capture_started) {
                audio::AdvanceAudioWavCapture(audio_eng, dt);
            }
        }

        StageClock::Mark("sound");
        // Manual F12 screenshot
        if (g_win.keys.Pressed(Act::Screenshot)) {
            char fname[128];
            std::snprintf(fname, sizeof(fname), "turncoat_shot_%u.png", frame_index);
            if (renderer.CaptureScreenshotPng(fname)) {
                std::printf("[Turncoat] Saved screenshot: %s\n", fname);
            }
        }

        // Update FPS / title bar every 0.4s
        accum_fps_time += std::max(raw_dt, 0.0001);
        ++accum_frames;
        if (accum_fps_time >= 0.4) {
            smooth_fps = static_cast<float>(accum_frames / accum_fps_time);
            smooth_frame_ms = static_cast<float>((accum_fps_time / accum_frames) * 1000.0);
            accum_fps_time = 0.0;
            accum_frames = 0;

            char title[256];
            std::snprintf(
                title, sizeof(title),
                TURNCOAT_PRODUCT_NAME_UPPER " v2 | %s | %s%s | %u Soldiers | %.1f FPS (%.2f ms) | Sim %.2f ms",
                level.map_name.c_str(),
                AppScreenName(current_screen),
                is_multiplayer ? " [MP]" : "",
                frame.stats.total_soldiers,
                smooth_fps,
                smooth_frame_ms,
                frame.stats.sim_ms);
            SetWindowTextA(hwnd, title);
        }

        StageClock::Mark("window: title");
        ++frame_index;

        if (!tour.empty()) {
            const RenderPerfStats tp = renderer.GetRenderPerfStats();
            if (frame_index + 24u > tour_next_frame) {
                tour_gpu_ms.push_back(tp.gpu_ms);
                tour_cpu_ms.push_back(tp.cpu_render_ms);
                tour_fx_ms.push_back(fx_ms);
            }
            if (frame_index >= tour_next_frame) {
                const std::string nth = cfg.tour_burst > 1u ? (tour_shot < 10u ? "_0" : "_") + std::to_string(tour_shot) : std::string();
                const std::string path = (cfg.tour_out.empty() ? std::string() : cfg.tour_out + "/") + tour[tour_at].name + nth + ".png";
                const bool ok = save_screenshot_auto(renderer, path);
                if (ok && ++tour_shot < cfg.tour_burst) {
                    const Vec3 on = normalize(tour[tour_at].look - tour[tour_at].eye, { 0.0f, 0.0f, 1.0f }) * (cfg.tour_step * 0.01f * static_cast<float>(tour_shot));
                    cfg.camera_pos_override = tour[tour_at].eye + on;
                    cfg.camera_look_override = tour[tour_at].look + on;
                    apply_camera_preset_choice(-1, nullptr);
                    tour_next_frame = frame_index + 1u;
                    continue;
                }
                tour_shot = 0u;
                std::sort(tour_gpu_ms.begin(), tour_gpu_ms.end());
                std::sort(tour_cpu_ms.begin(), tour_cpu_ms.end());
                std::sort(tour_fx_ms.begin(), tour_fx_ms.end());
                std::printf("[Turncoat] TOUR %s | %s | GPU min=%.2f med=%.2f ms | CpuRender min=%.2f med=%.2f ms | Fx min=%.2f med=%.2f ms | Sim=%.2f ms | Soldiers=%u Particles=%zu Decals=%zu Lights=%zu | Exposure=%.3f Mean=%.4f\n",
                            tour[tour_at].name.c_str(), ok ? "OK" : "FAILED", tour_gpu_ms.front(), tour_gpu_ms[tour_gpu_ms.size() / 2u],
                            tour_cpu_ms.front(), tour_cpu_ms[tour_cpu_ms.size() / 2u],
                            tour_fx_ms.front(), tour_fx_ms[tour_fx_ms.size() / 2u], frame.stats.sim_ms, frame.stats.total_soldiers,
                            frame.fx.active ? frame.fx.quads.size() : frame.particles.size() + frame.fx.quads.size(), frame.fx.decals.size(), frame.fx.lights.size(), tp.exposure, tp.mean_light);
                std::fflush(stdout);
                tour_gpu_ms.clear();
                tour_cpu_ms.clear();
                tour_fx_ms.clear();
                tour_found = 0u;
                if (++tour_at >= tour.size()) break;
                cfg.camera_pos_override = tour[tour_at].eye;
                cfg.camera_look_override = tour[tour_at].look;
                apply_camera_preset_choice(-1, nullptr);
                tour_next_frame = frame_index + std::max(1u, cfg.tour_settle);
            }
            continue;
        }

        // Automated verification, benchmark & screenshot capture exit
        const bool breach_mode_active = (cfg.breach_barricades && !breach_targets.empty());
        bool should_trigger_auto_exit = auto_exit && !breach_capture_done && (frame_index == cfg.capture_frames);
        if (breach_mode_active) {
            const bool settle_done = (breach_done_frame != UINT32_MAX)
                ? (frame_index >= std::max(cfg.capture_frames, breach_done_frame + 35u))
                : (frame_index >= std::max(cfg.capture_frames, 315u));
            const bool weapon_ready = (frame.hud.reload_progress <= 0.001f) || (frame_index >= 460u);
            should_trigger_auto_exit = auto_exit && !breach_capture_done && settle_done && weapon_ready;
        }
        if (should_trigger_auto_exit) {
            breach_capture_done = true;
            if (cfg.bench) {
                const double avg_frame = measured_frames > 0 ? (total_frame_ms / measured_frames) : this_frame_ms;
                const double avg_sim = measured_frames > 0 ? (total_sim_ms / measured_frames) : frame.stats.sim_ms;
                const double avg_ant_ms = measured_frames > 0 ? (total_ant_ms / measured_frames) : frame.stats.ant_eval_ms;
                const double avg_ant_evals = measured_frames > 0 ? (static_cast<double>(total_ant_evals) / measured_frames) : static_cast<double>(frame.ant_eval_count);
                const double avg_ant_hits = measured_frames > 0 ? (static_cast<double>(total_ant_hits) / measured_frames) : static_cast<double>(frame.ant_cache_hits);
                const double avg_fps = avg_frame > 0.001 ? (1000.0 / avg_frame) : 0.0;
                double one_pct_low_fps = avg_fps;
                if (!bench_frame_ms.empty()) {
                    std::sort(bench_frame_ms.begin(), bench_frame_ms.end(),
                              [](double a, double b) { return a > b; });
                    const size_t tail_n = std::max<size_t>(1u, bench_frame_ms.size() / 100u);
                    double tail_sum = 0.0;
                    for (size_t bi = 0; bi < tail_n; ++bi) tail_sum += bench_frame_ms[bi];
                    const double tail_ms = tail_sum / static_cast<double>(tail_n);
                    if (tail_ms > 0.001) one_pct_low_fps = 1000.0 / tail_ms;
                }
                const RenderPerfStats perf = renderer.GetRenderPerfStats();
                std::printf(
                    "[Turncoat] BENCHMARK | Backend=%s | Map=%s | %ux%u | Bots=%u | Frames=%u | FOV=%.1f | "
                    "AvgFPS=%.1f | 1%%LowFPS=%.1f | AvgFrame=%.2fms | AvgSim=%.2fms | "
                    "AntEval=%.2fms (evals=%.1f hits=%.1f) | CpuRender=%.2fms | GPU=%.2fms | "
                    "Statics=(tot=%u draw=%u cull=%u) | Soldiers=(tot=%u draw=%u cull=%u) | "
                    "LOD=(%u/%u/%u/%u) | Skin=(jobs=%u barriers=%u) | BLASRefits=%u TLAS=%u\n",
                    renderer.BackendName(),
                    level.map_name.c_str(),
                    g_win.width, g_win.height,
                    frame.stats.total_soldiers,
                    frame_index,
                    frame.camera_fov_deg,
                    avg_fps, one_pct_low_fps, avg_frame, avg_sim,
                    avg_ant_ms, avg_ant_evals, avg_ant_hits,
                    measured_frames > 0 ? total_cpu_render_ms / measured_frames : perf.cpu_render_ms,
                    measured_frames > 0 ? total_gpu_ms / measured_frames : perf.gpu_ms,
                    perf.static_total, perf.static_drawn, perf.static_culled,
                    perf.soldier_total, perf.soldier_drawn, perf.soldier_culled,
                    perf.lod_draws[0], perf.lod_draws[1], perf.lod_draws[2], perf.lod_draws[3],
                    perf.skin_dispatch_count, perf.skin_barrier_batches,
                    perf.dynamic_blas_refits, perf.tlas_instances);
                std::fflush(stdout);
                StageClock::Print();
            }
            if (has_screenshot) {
                bool ok = save_screenshot_auto(renderer, cfg.screenshot_path);
                double avg_frame = measured_frames > 0 ? (total_frame_ms / measured_frames) : this_frame_ms;
                double avg_sim = measured_frames > 0 ? (total_sim_ms / measured_frames) : frame.stats.sim_ms;
                double avg_fps = avg_frame > 0.001 ? (1000.0 / avg_frame) : 0.0;

                uint32_t s30_fire_veh = 0;
                uint32_t s30_dmg_veh = 0;
                uint32_t s30_wreck_veh = 0;
                for (const auto& rv : frame.vehicles) {
                    if (rv.is_wreck) ++s30_wreck_veh;
                    else if (rv.on_fire || rv.damage_frac >= 0.65f) ++s30_fire_veh;
                    else if (rv.damage_frac >= 0.35f) ++s30_dmg_veh;
                }
                uint32_t s31_breach_count = 0;
                for (const auto& bd : frame.bullet_decals) {
                    if (bd.kind == 3u) ++s31_breach_count;
                }
                std::printf(
                    "[Turncoat] CAPTURE #1 (%s): %s | Screen=%s | MP=%d | Servers=%zu | Frame %u | "
                    "Soldiers=%u (T1=%u T2=%u) | Tracers=%zu Particles=%zu Vehicles=%zu Scorch=%zu Undergrowth=%zu | "
                    "Weather=%s PointLights=%zu Kit=%s ADS=%d FOV=%.1f | "
                    "Chute=%d(can=%d alt=%.1fm) OrdMode=%u Resupply=%d | "
                    "Arty=%d(%.1fs) UAV=%d(%.1fs) Order=%u(%u troops) Horde=%d(W%u rem=%u) Commo=%d | "
                    "Flight=%d(jet=%d a10=%d spd=%.0fkts alt=%.0fm roll=%.1fdeg g=%.1f aoa=%.1f lock=%d rwrLock=%d rwrInb=%d rwrDist=%.0fm rwrCnt=%u spoofT=%.2f nose=%d vel=%d ccip=%d lead=%d stick=(%.2f,%.2f,%.2f) ffb=%d spring=%.2f buffet=%.2f dev='%s') | "
                    "S13=(cockpit=%d seat=%u flir=%u tvCam=%d tvAct=%d tvFuel=%.2f tvDist=%.0fm) | "
                    "S14=(pos=(%.1f,%.1f,%.1f) water=%.1f veh=%d) | "
                    "S15=(cam=(%.1f,%.1f,%.1f) altW=%.1fm water=%.1f) | "
                    "S16=(damaged=%zu destroyed=%u craters=%u) | "
                    "S17=(prone=%d crouch=%d chat=%zu) | "
                    "S22=(insp=%d t1='%s' t2='%s' bfm='%s' sq=(%u,%u,%u,%u,%u) air=%u rl=%u) | "
                    "S24=(ready=%.2f spd=%.2f spr=%d) | "
                    "S27=(sc=%u pink=%.2f grey=%.2f fall=%.2f radar=%u alive=%d) | "
                    "S29=(down3p=%d medWait=%d medDist=%.1f revBan=%.2f decals=%zu adsLight=%d ladder=%d) | "
                    "S30=(vehTier=%u dmgVeh=%u fireVeh=%u wreckVeh=%u) | "
                    "S31=(decals=%zu breach=%u debris=%zu) | "
                    "S34=(sw=%.2f uv=(%.2f,%.2f) r=%.2f haze=%.2f) | "
                    "S35=(camMode=%u thirdP=%d) | "
                    "AvgFPS=%.1f AvgFrame=%.2fms AvgSim=%.2fms\n",
                    ok ? "OK" : "FAILED",
                    cfg.screenshot_path.c_str(),
                    AppScreenName(current_screen),
                    is_multiplayer ? 1 : 0,
                    discovered_servers.size(),
                    frame_index,
                    frame.stats.total_soldiers,
                    frame.stats.team1_alive,
                    frame.stats.team2_alive,
                    frame.tracers.size(),
                    frame.particles.size(),
                    frame.vehicles.size(),
                    frame.scorch_decals.size(),
                    level.terrain.undergrowth_instances.size(),
                    WeatherPresetName(frame.weather),
                    frame.point_lights.size(),
                    KitName(frame.hud.kit),
                    frame.hud.ads_active ? 1 : 0,
                    frame.camera_fov_deg,
                    frame.hud.parachuting ? 1 : 0,
                    frame.hud.can_deploy_parachute ? 1 : 0,
                    frame.hud.parachute_alt_m,
                    static_cast<unsigned>(frame.hud.aircraft_ordnance_mode),
                    frame.hud.airfield_resupply_active ? 1 : 0,
                    frame.hud.commander.arty_active ? 1 : 0,
                    frame.hud.commander.arty_remaining,
                    frame.hud.commander.uav_active ? 1 : 0,
                    frame.hud.commander.uav_remaining,
                    static_cast<unsigned>(frame.hud.squad_order.type),
                    frame.hud.squad_order.obeying_count,
                    frame.hud.horde.active ? 1 : 0,
                    frame.hud.horde.wave_number,
                    frame.hud.horde.wave_enemies_remaining,
                    frame.hud.commo_rose_open ? 1 : 0,
                    frame.hud.flight.active ? 1 : 0,
                    frame.hud.flight.is_jet ? 1 : 0,
                    frame.hud.flight.is_a10 ? 1 : 0,
                    frame.hud.flight.airspeed_kts,
                    frame.hud.flight.altitude_m,
                    frame.hud.flight.roll_rad * (180.0f / kPi),
                    frame.hud.flight.g_load,
                    frame.hud.flight.aoa_deg,
                    frame.hud.flight.missile_locked ? 1 : 0,
                    frame.hud.flight.rwr_lock_warning ? 1 : 0,
                    frame.hud.flight.rwr_missile_inbound ? 1 : 0,
                    frame.hud.flight.rwr_missile_dist_m,
                    frame.hud.flight.rwr_threat_count,
                    frame.hud.flight.flare_spoof_banner_timer,
                    frame.hud.flight.nose_aim_valid ? 1 : 0,
                    frame.hud.flight.velocity_valid ? 1 : 0,
                    frame.hud.flight.ccip_valid ? 1 : 0,
                    frame.hud.flight.lead_pipper_valid ? 1 : 0,
                    frame.hud.flight.stick_x,
                    frame.hud.flight.stick_y,
                    frame.hud.flight.stick_rz,
                    frame.hud.flight.ffb_connected ? 1 : 0,
                    frame.ffb.spring_gain,
                    frame.ffb.buffet_mag,
                    frame.hud.flight.stick_name,
                    frame.active_cockpit_mesh_id,
                    static_cast<unsigned>(frame.hud.vehicle_seat),
                    static_cast<unsigned>(frame.flir_mode),
                    frame.tv_missile_cam ? 1 : 0,
                    frame.hud.tv_missile_active ? 1 : 0,
                    frame.hud.tv_missile_fuel_frac,
                    frame.hud.tv_missile_dist_m,
                    frame.hud.pos.x,
                    frame.hud.pos.y,
                    frame.hud.pos.z,
                    level.terrain.water_height,
                    frame.hud.in_vehicle_idx,
                    frame.camera_pos.x,
                    frame.camera_pos.y,
                    frame.camera_pos.z,
                    frame.camera_pos.y - level.terrain.water_height,
                    level.terrain.water_height,
                    frame.damaged_statics.size(),
                    frame.destroyed_buildings_count,
                    total_craters_deformed,
                    frame.hud.prone ? 1 : 0,
                    frame.hud.crouched ? 1 : 0,
                    frame.hud.chat_log.size(),
                    frame.hud.ai_inspector.show_ai_inspector ? 1 : 0,
                    frame.hud.ai_inspector.t1_strategy,
                    frame.hud.ai_inspector.t2_strategy,
                    frame.hud.ai_inspector.ace_bfm_status,
                    static_cast<unsigned>(frame.hud.ai_inspector.squads_assault),
                    static_cast<unsigned>(frame.hud.ai_inspector.squads_flank),
                    static_cast<unsigned>(frame.hud.ai_inspector.squads_defend),
                    static_cast<unsigned>(frame.hud.ai_inspector.squads_breach),
                    static_cast<unsigned>(frame.hud.ai_inspector.squads_overwatch),
                    static_cast<unsigned>(frame.hud.ai_inspector.active_air_assaults),
                    static_cast<unsigned>(frame.hud.ai_inspector.rl_adaptations),
                    frame.hud.weapon_ready_blend,
                    frame.hud.move_speed_norm,
                    frame.hud.sprinting ? 1 : 0,
                    static_cast<unsigned>(frame.hud.tc_score_count),
                    frame.hud.injury_pink_amount,
                    frame.hud.injury_grey_desat,
                    frame.hud.death_fall_progress,
                    static_cast<unsigned>(frame.hud.radar_zoom_mode),
                    frame.hud.player_alive ? 1 : 0,
                    frame.player_downed_3p ? 1 : 0,
                    frame.hud.waiting_for_medic ? 1 : 0,
                    frame.hud.medic_nearest_dist_m,
                    frame.hud.medic_revived_banner_timer,
                    frame.bullet_decals.size(),
                    frame.player_ads_muzzle_light ? 1 : 0,
                    frame.hud.on_ladder ? 1 : 0,
                    static_cast<unsigned>(frame.hud.vehicle_damage_tier),
                    s30_dmg_veh,
                    s30_fire_veh,
                    s30_wreck_veh,
                    frame.bullet_decals.size(),
                    s31_breach_count,
                    frame.debris_chunks.size(),
                    frame.shockwave_intensity,
                    frame.shockwave_screen_uv.x,
                    frame.shockwave_screen_uv.y,
                    frame.shockwave_radius,
                    frame.heat_haze_strength,
                    static_cast<unsigned>(frame.hud.vehicle_cam_mode),
                    frame.hud.vehicle_third_person ? 1 : 0,
                    avg_fps,
                    avg_frame,
                    avg_sim);
            }

            if (has_screenshot && !cfg.screenshot2_path.empty()) {
                apply_camera_preset_choice(cfg.camera_preset2, &frame.soldiers);
            } else {
                break;
            }
        } else if (auto_capture && has_screenshot && !cfg.screenshot2_path.empty() && frame_index == cfg.capture_frames + 10) {
            bool ok2 = save_screenshot_auto(renderer, cfg.screenshot2_path);
            std::printf("[Turncoat] CAPTURE #2 (%s): %s | Preset=%d | Soldiers=%u Tracers=%zu Particles=%zu\n",
                        ok2 ? "OK" : "FAILED",
                        cfg.screenshot2_path.c_str(),
                        cfg.camera_preset2,
                        frame.stats.total_soldiers,
                        frame.tracers.size(),
                        frame.particles.size());
            break;
        }
    }

    renderer.Finish();
    if (wav_capture_started && !wav_finished) {
        wav_finished = true;
        audio::WavCaptureStats wstats{};
        wav_ok = audio::FinishAudioWavCapture(audio_eng, cfg.capture_wav_path, &wstats);
        std::printf("[Turncoat] WAV CAPTURE (%s): %s | %uHz %uch | Frames=%llu Dur=%.2fs RMS=%.4f Peak=%.4f Clipped=%d Events=%u\n",
                    wav_ok ? "OK" : "FAILED",
                    cfg.capture_wav_path.c_str(),
                    wstats.sample_rate, wstats.channels,
                    static_cast<unsigned long long>(wstats.frames),
                    wstats.duration_sec, wstats.rms, wstats.peak,
                    wstats.clipped ? 1 : 0, wstats.active_voice_mix_events);
        if (!wav_ok) {
            std::fprintf(stderr, "[Turncoat] ERROR: FinishAudioWavCapture failed for '%s'.\n", cfg.capture_wav_path.c_str());
        }
    }

    if (auto_exit || !cfg.sound_demo.empty() || !cfg.sound_log.empty()) {
        const std::string report = audio_eng.TcSoundReport();
        if (!report.empty()) std::printf("[TC sound] %s\n", report.c_str());
    }

    // Auto-save persistent user config on clean exit (skipped in automated QA/CLI override modes)
    save_career(true);
    battlelog.Follow(war_sim, true);
    if (allow_ini_save) {
        options_state = menu_system.GetOptions();
        active_match = menu_system.GetMatchConfig();
        active_loadouts = menu_system.GetDeploySelection().loadout;
        save_config_ini(ini_path, options_state, active_match, &active_loadouts, &ini_paths);
    }

    if (has_hosted_server) {
        CloseHandle(hosted_server_pi.hProcess);
        CloseHandle(hosted_server_pi.hThread);
    }
    ffb_joy.Shutdown();
    net_client.Shutdown();
    audio_eng.SetOcclusionQuery(nullptr);
    audio_eng.Shutdown();
    const uint32_t d3d12_debug_errors = (dx12_renderer_ptr && cfg.d3d12_debug)
        ? dx12_renderer_ptr->GetDebugValidationErrorCount()
        : 0u;
    if (dx12_renderer_ptr && cfg.d3d12_debug) {
        std::printf("[Turncoat] D3D12 Debug Layer Validation Errors: %u\n", d3d12_debug_errors);
    }
    renderer.Shutdown();
    DestroyWindow(hwnd);
    if (d3d12_debug_errors > 0u) return 1;
    return (has_wav_capture && (!wav_capture_started || !wav_ok)) ? 1 : 0;
}

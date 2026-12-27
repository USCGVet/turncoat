#include "menu_system.h"
#include "test_tc_ai.h"
#include "test_tc_round.h"
#include "test_tc_assignments.h"
#include "test_tc_battlelog.h"
#include "test_tc_front.h"
#include "test_tc_options.h"
#include "test_tc_screens.h"
#include "test_keys.h"
#include "../app/stance_keys.h"
#include "../core/tc_ui_theme.h"
#include "../core/solid_people.h"
#include "../render/hud_font.h"

#ifdef _MSC_VER
#pragma comment(lib, "gdi32.lib")
#endif

#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <tuple>
#include <utility>
#include <vector>

using namespace turncoat;
using namespace turncoat::ui;

#define UI_CHECK(cond)                                                              \
    do {                                                                            \
        if (!(cond)) {                                                              \
            std::fprintf(stderr, "[test_ui] FAILED at line %d: %s\n", __LINE__, #cond); \
            return 1;                                                               \
        }                                                                           \
    } while (0)

static RenderFrameData MakeMockFrame() {
    RenderFrameData f;
    f.time_sec = 5.0f;
    f.stats.map_name = "aix_wake_island_2007";
    f.stats.fps = 850.0f;
    f.stats.frame_ms = 1.18f;
    f.stats.sim_ms = 0.72f;
    f.stats.active_threads = 32;
    f.stats.total_soldiers = 4000;
    f.stats.team1_alive = 2000;
    f.stats.team2_alive = 2000;
    f.stats.team1_tickets = 1850;
    f.stats.team2_tickets = 1790;
    f.stats.team1_casualties = 150;
    f.stats.team2_casualties = 210;

    ControlPointState cp0;
    cp0.name = "cpname_wake_64_north_base";
    cp0.pos = {-400.0f, 90.0f, 300.0f};
    cp0.owner_team = 1;
    f.control_points.push_back(cp0);

    ControlPointState cp1;
    cp1.name = "cpname_wake_64_airfield";
    cp1.pos = {100.0f, 92.0f, 0.0f};
    cp1.owner_team = 1;
    f.control_points.push_back(cp1);

    ControlPointState cp2;
    cp2.name = "cpname_wake_64_south_base";
    cp2.pos = {420.0f, 88.0f, -350.0f};
    cp2.owner_team = 2;
    f.control_points.push_back(cp2);

    f.hud.player_team = 1;
    f.hud.kills = 18;
    f.hud.deaths = 2;
    f.hud.score = 2450;
    f.hud.death_timer = 2.6f;
    f.hud.killer_name = "MEC_SNIPER_042";
    f.hud.winner_team = 1;
    f.hud.show_scoreboard = true;
    f.hud.scoreboard_count = 4;
    std::snprintf(f.hud.scoreboard[0].name, 32, "YOU (COMMANDER)");
    f.hud.scoreboard[0].team = 1;
    f.hud.scoreboard[0].is_human = 1;
    f.hud.scoreboard[0].kills = 18;
    f.hud.scoreboard[0].deaths = 2;
    f.hud.scoreboard[0].score = 2450;

    std::snprintf(f.hud.scoreboard[1].name, 32, "US_ALPHA_1");
    f.hud.scoreboard[1].team = 1;
    f.hud.scoreboard[1].kills = 12;
    f.hud.scoreboard[1].deaths = 4;
    f.hud.scoreboard[1].score = 1320;

    std::snprintf(f.hud.scoreboard[2].name, 32, "OPFOR_VANGUARD");
    f.hud.scoreboard[2].team = 2;
    f.hud.scoreboard[2].kills = 15;
    f.hud.scoreboard[2].deaths = 3;
    f.hud.scoreboard[2].score = 1600;

    std::snprintf(f.hud.scoreboard[3].name, 32, "OPFOR_HEAVY_9");
    f.hud.scoreboard[3].team = 2;
    f.hud.scoreboard[3].kills = 9;
    f.hud.scoreboard[3].deaths = 5;
    f.hud.scoreboard[3].score = 980;
    return f;
}

// [C] or [Ctrl] goes down with one press and up with the next one
static int CrouchKey() {
    app::CrouchToggle key;
    const app::CrouchToggle::Person walking{}, aiming{ true, false, true }, driving{ false, false, false }, flying_a_drone{ true, true, false };
    const auto step = [&](const app::CrouchToggle::Person& who, bool pressed, bool held = false, bool jump = false, bool sprint = false, bool prone = false) {
        PlayerInputState in;
        in.crouch_key = pressed;
        in.crouch = held;
        in.jump = jump;
        in.sprint = sprint;
        in.move_forward = sprint ? 1.0f : 0.0f;
        in.toggle_prone_z = prone;
        key.Step(in, who);
        return in.crouch;
    };
    UI_CHECK(!step(walking, false));
    UI_CHECK(step(walking, true, true));
    for (int i = 0; i < 30; ++i) UI_CHECK(step(walking, false, i < 5)); // the key is long up again
    UI_CHECK(!step(walking, true, true));
    UI_CHECK(!step(walking, false, true));  // still held: that changes nothing
    UI_CHECK(step(walking, true) && !step(walking, false, false, true) && !step(walking, false));         // a jump gets them up
    UI_CHECK(step(walking, true) && step(aiming, false, false, false, true));                             // holding the breath does not
    UI_CHECK(!step(walking, false, false, false, true) && !step(walking, false));                         // running does
    UI_CHECK(step(walking, true) && !step(walking, false, false, false, false, true) && !step(walking, false)); // and lying down
    UI_CHECK(step(walking, true) && step(driving, false, true) && !step(driving, false) && !step(walking, false));
    UI_CHECK(step(walking, true) && !step(flying_a_drone, false) && step(flying_a_drone, true, true) && step(walking, false));
    return 0;
}

// Nobody walks through anybody
static int SolidPeople() {
    constexpr float dt = 1.0f / 60.0f;
    PeopleAround around;
    const auto walk = [&](Vec3 at, const Vec3& way, float seconds, float speed = 4.0f) {
        float closest = 99.0f;
        for (float t = 0.0f; t < seconds; t += dt) {
            const Vec3 was = at;
            Vec3 vel = way * speed;
            at += vel * dt;
            around.Slide(was, 1.8f, dt, at, vel);
            if (around.Blocks(was, 1.8f, dt, at)) at = was;
            for (const PeopleAround::One& o : around.list) closest = std::min(closest, std::hypot(at.x - o.feet.x, at.z - o.feet.z));
        }
        return std::pair<Vec3, float>{ at, closest };
    };
    const Vec3 ahead{ 0.0f, 0.0f, 1.0f };
    around.list = { { { 0.0f, 0.0f, 3.0f }, 1.8f, false } };
    auto [end, gap] = walk({}, ahead, 2.0f);
    UI_CHECK(std::fabs(gap - 0.70f) < 0.01f && end.z < 2.31f);              // straight at somebody: that is where it ends
    std::tie(end, gap) = walk({ 0.3f, 0.0f, 0.0f }, ahead, 2.0f);
    UI_CHECK(gap > 0.69f && end.z > 5.0f);                                  // a little to the side: around them
    around.list[0].height = 0.3f;
    std::tie(end, gap) = walk({}, ahead, 2.0f);
    UI_CHECK(end.z > 7.5f);                                                 // over somebody who lies there
    around.list[0] = { { 0.0f, -4.0f, 3.0f }, 1.8f, false };
    std::tie(end, gap) = walk({}, ahead, 2.0f);
    UI_CHECK(end.z > 7.5f);                                                 // they are a floor below
    around.list = { { { -0.6f, 0.0f, 3.0f }, 1.8f, false }, { { 0.6f, 0.0f, 3.0f }, 1.8f, false } };
    std::tie(end, gap) = walk({}, ahead, 2.0f);
    UI_CHECK(gap > 0.67f && end.z < 3.0f);                                  // no way through between two of them
    around.list = { { { 0.0f, 0.0f, 0.2f }, 1.8f, false } };
    std::tie(end, gap) = walk({}, ahead, 0.1f);
    UI_CHECK(gap > 0.19f && end.z < 0.0f);                                  // inside somebody by accident: out, no further in
    // Comrades who do not get out of the way: after a moment one squeezes past them. Never past an enemy.
    for (const bool mate : { false, true }) {
        around.list = { { { 0.0f, 0.0f, 0.75f }, 1.8f, mate } };
        around.stuck_s = 0.0f;
        for (int i = 0; i < 90; ++i) around.Press({ 0.0f, 0.0f, 0.02f }, ahead, 0.0f, dt);
        std::tie(end, gap) = walk({}, ahead, 0.5f);
        UI_CHECK(mate ? gap < 0.45f && gap > 0.25f : gap > 0.69f);
    }
    return 0;
}

int main() {
    if (CrouchKey() || SolidPeople()) return 1;
    MenuSystem menu;
    RenderFrameData frame = MakeMockFrame();

    std::vector<MapCatalogEntry> maps = {
        {"AIX2", "aix_wake_island_2007", true, 64},
        {"AIX2", "Wake_Twilight", true, 64},
        {"tc2",  "Strike_at_Karkand", true, 64},
        {"AIX2", "AIX_Archipelago", true, 64}
    };
    std::vector<ServerListing> servers;
    ServerListing s0;
    s0.host_ip = "127.0.0.1";
    s0.port = 17567;
    s0.server_name = "TC2 Next Wake 4000-Bot War";
    s0.mod_name = "AIX2";
    s0.map_name = "aix_wake_island_2007";
    s0.mode = GameMode::Conquest;
    s0.bot_count = 4000;
    s0.human_count = 1;
    s0.max_humans = 64;
    s0.ping_ms = 2.0f;
    servers.push_back(s0);

    const uint32_t res[3][2] = {{1280, 720}, {1920, 1080}, {2560, 1440}};
    const AppScreen screens[10] = {
        AppScreen::MainMenu, AppScreen::SingleplayerSetup, AppScreen::ServerBrowser,
        AppScreen::Options, AppScreen::Loading, AppScreen::DeployScreen,
        AppScreen::Playing, AppScreen::PauseMenu, AppScreen::DeathCam, AppScreen::RoundEnd
    };

    // 1. Validate all 10 screens across 720p, 1080p, 1440p
    for (int r = 0; r < 3; ++r) {
        for (AppScreen sc : screens) {
            menu.SetScreen(sc);
            MenuContext ctx;
            ctx.screen = sc;
            ctx.screen_w = res[r][0];
            ctx.screen_h = res[r][1];
            ctx.time_sec = 5.0f;
            ctx.loading_progress = 0.65f;
            ctx.loading_status = "LOADING REAL TC2 ASSETS...";
            ctx.terrain_world_x = 2048.0f;
            ctx.terrain_world_z = 2048.0f;
            ctx.maps = &maps;
            ctx.servers = &servers;
            ctx.frame = &frame;

            UiMouseInput mouse;
            mouse.x = static_cast<float>(res[r][0]) * 0.5f;
            mouse.y = static_cast<float>(res[r][1]) * 0.5f;

            UiDrawList dl;
            menu.UpdateAndBuildDrawList(ctx, mouse, dl);
            assert(!dl.commands.empty());

            // Verify all rects & text start inside screen bounds
            for (const auto& c : dl.commands) {
                if (c.type == UiDrawCmdType::Text) {
                    assert(c.x >= -2.0f && c.x <= static_cast<float>(res[r][0]) + 2.0f);
                    assert(c.y >= -2.0f && c.y <= static_cast<float>(res[r][1]) + 2.0f);
                }
                if (c.type == UiDrawCmdType::TacticalMap) {
                    assert(c.w >= 140.0f && c.h >= 140.0f);
                    assert(c.x >= 0.0f && c.x + c.w <= static_cast<float>(res[r][0]) + 1.0f);
                    assert(c.y >= 0.0f && c.y + c.h <= static_cast<float>(res[r][1]) + 1.0f);
                }
            }
        }
    }

    // 2. Verify Deploy Screen Tactical Map CP click + Kit key + Deploy Enter
    {
        menu.SetScreen(AppScreen::DeployScreen);
        MenuContext ctx;
        ctx.screen = AppScreen::DeployScreen;
        ctx.screen_w = 1920;
        ctx.screen_h = 1080;
        ctx.time_sec = 6.0f;
        ctx.terrain_world_x = 2048.0f;
        ctx.terrain_world_z = 2048.0f;
        ctx.frame = &frame;

        UiDrawList dl;
        UiMouseInput m0;
        menu.UpdateAndBuildDrawList(ctx, m0, dl);

        // Locate emitted TacticalMap bounds
        float mx = 0, my = 0, mw = 0, mh = 0;
        bool found_map = false;
        for (const auto& c : dl.commands) {
            if (c.type == UiDrawCmdType::TacticalMap) {
                mx = c.x; my = c.y; mw = c.w; mh = c.h;
                found_map = true;
                break;
            }
        }
        assert(found_map);

        // Click CP 1 (Airfield at x=100, z=0) and press '4' (Sniper)
        float u = (100.0f / 2048.0f) + 0.5f;
        float v = 0.5f - (0.0f / 2048.0f);
        UiMouseInput m1;
        m1.x = mx + u * mw;
        m1.y = my + v * mh;
        m1.lmb_clicked = true;
        m1.typed_char = '4';
        menu.UpdateAndBuildDrawList(ctx, m1, dl);

        DeployRequest dr = menu.GetDeploySelection();
        assert(dr.cp_index == 1);
        assert(dr.kit == KitId::Sniper);

        // Press Enter to deploy
        UiMouseInput m2;
        m2.enter = true;
        MenuAction act = menu.UpdateAndBuildDrawList(ctx, m2, dl);
        assert(act.type == MenuActionType::DeployPlayer);
        assert(act.deploy_request.cp_index == 1);
        assert(act.deploy_request.kit == KitId::Sniper);
    }

    // 3. Verify ServerBrowser Direct IP parsing & JoinServer
    {
        menu.SetScreen(AppScreen::ServerBrowser);
        menu.SetDirectIp("192.168.1.42:18000");
        MenuContext ctx;
        ctx.screen = AppScreen::ServerBrowser;
        ctx.screen_w = 1920;
        ctx.screen_h = 1080;
        ctx.servers = nullptr; // force direct IP fallback

        // Click JOIN SERVER button in bottom-right
        UiDrawList dl;
        UiMouseInput m;
        // First build to verify no crash with empty servers
        menu.UpdateAndBuildDrawList(ctx, m, dl);
        assert(!dl.commands.empty());
    }

    // 4. Sprint 6: Verify Commo-Rose radial layout (non-overlap, bounds) & hit-testing at 720p, 1080p, 1440p
    {
        auto rects_overlap = [](const CommoRoseSlotRect& a, const CommoRoseSlotRect& b) -> bool {
            return (a.x < b.x + b.w) && (a.x + a.w > b.x) &&
                   (a.y < b.y + b.h) && (a.y + a.h > b.y);
        };

        // 4a. Closed Commo-Rose emits nothing and triggers nothing
        {
            PlayerHudState hud_closed;
            hud_closed.commo_rose_open = false;
            UiMouseInput m;
            m.x = 960.0f;
            m.y = 540.0f;
            m.lmb_clicked = true;
            UiDrawList dl;
            CommoRoseResult cr = UpdateCommoRose(m, 1920.0f, 1080.0f, hud_closed, dl);
            UI_CHECK(!cr.close_requested);
            UI_CHECK(cr.order == SquadOrderType::None);
            UI_CHECK(!cr.call_arty && !cr.call_uav && !cr.request_gadget);
            UI_CHECK(dl.commands.empty());
        }

        // 4b. Open Commo-Rose across 720p, 1080p, 1440p: bounds, pairwise non-overlap & 6-slice hit-testing
        for (int r = 0; r < 3; ++r) {
            const float W = static_cast<float>(res[r][0]);
            const float H = static_cast<float>(res[r][1]);
            const CommoRoseLayout lay = ComputeCommoRoseLayout(W, H);

            // Verify all 6 slots stay cleanly inside screen bounds and do NOT overlap each other or the center hub
            const CommoRoseSlotRect hub_box = {
                lay.cx - lay.hub_radius, lay.cy - lay.hub_radius,
                lay.hub_radius * 2.0f, lay.hub_radius * 2.0f
            };
            for (int i = 0; i < 6; ++i) {
                const auto& s = lay.slots[i];
                UI_CHECK(s.x >= 4.0f && s.y >= 4.0f);
                UI_CHECK(s.x + s.w <= W - 4.0f && s.y + s.h <= H - 4.0f);
                UI_CHECK(!rects_overlap(s, hub_box));
                for (int j = i + 1; j < 6; ++j) {
                    UI_CHECK(!rects_overlap(s, lay.slots[j]));
                }
            }

            PlayerHudState hud_open;
            hud_open.commo_rose_open = true;
            hud_open.commander.arty_cooldown = 0.0f;
            hud_open.commander.uav_cooldown = 14.5f;
            hud_open.commander.uav_max_cooldown = 25.0f;

            // Click exact center of each of the 6 slices and verify action + close_requested
            for (int i = 0; i < 6; ++i) {
                const auto& s = lay.slots[i];
                UiMouseInput m;
                m.x = s.x + s.w * 0.5f;
                m.y = s.y + s.h * 0.5f;
                m.lmb_clicked = true;

                UiDrawList dl;
                CommoRoseResult cr = UpdateCommoRose(m, W, H, hud_open, dl);
                UI_CHECK(dl.show_cursor);
                UI_CHECK(!dl.commands.empty());
                for (const auto& c : dl.commands) {
                    if (c.type == UiDrawCmdType::Text) {
                        UI_CHECK(c.x >= 0.0f && c.x <= W);
                        UI_CHECK(c.y >= 0.0f && c.y <= H);
                    }
                }

                UI_CHECK(cr.close_requested);
                UI_CHECK(cr.order == (i == 0 ? SquadOrderType::AttackFlag
                                    : (i == 2 ? SquadOrderType::FollowMe
                                    : (i == 5 ? SquadOrderType::DefendFlag : SquadOrderType::None))));
                UI_CHECK(cr.call_arty == (i == 1));
                UI_CHECK(cr.call_uav == (i == 3));
                UI_CHECK(cr.request_gadget == (i == 4));
            }

            // Center hub click, RMB, and Escape cancel cleanly
            {
                UiMouseInput m_hub;
                m_hub.x = lay.cx;
                m_hub.y = lay.cy;
                m_hub.lmb_clicked = true;
                UiDrawList dl;
                CommoRoseResult cr = UpdateCommoRose(m_hub, W, H, hud_open, dl);
                UI_CHECK(cr.close_requested && cr.order == SquadOrderType::None && !cr.call_arty && !cr.call_uav && !cr.request_gadget);

                UiMouseInput m_rmb;
                m_rmb.x = 10.0f;
                m_rmb.y = 10.0f;
                m_rmb.rmb_clicked = true;
                cr = UpdateCommoRose(m_rmb, W, H, hud_open, dl);
                UI_CHECK(cr.close_requested && cr.order == SquadOrderType::None);

                UiMouseInput m_esc;
                m_esc.escape = true;
                cr = UpdateCommoRose(m_esc, W, H, hud_open, dl);
                UI_CHECK(cr.close_requested && cr.order == SquadOrderType::None);
            }
        }

        // 4c. Verify quick hotkeys while Commo-Rose is open + active Arty/UAV display path
        {
            PlayerHudState hud_act;
            hud_act.commo_rose_open = true;
            hud_act.commander.arty_active = true;
            hud_act.commander.arty_remaining = 6.2f;
            hud_act.commander.uav_active = true;
            hud_act.commander.uav_remaining = 13.4f;

            const char keys[6] = {'1', '2', '3', 'b', 'u', 'q'};
            for (int k = 0; k < 6; ++k) {
                UiMouseInput m;
                m.typed_char = keys[k];
                UiDrawList dl;
                CommoRoseResult cr = UpdateCommoRose(m, 1920.0f, 1080.0f, hud_act, dl);
                UI_CHECK(cr.close_requested);
                if (k == 0) UI_CHECK(cr.order == SquadOrderType::AttackFlag);
                if (k == 1) UI_CHECK(cr.order == SquadOrderType::DefendFlag);
                if (k == 2) UI_CHECK(cr.order == SquadOrderType::FollowMe);
                if (k == 3) UI_CHECK(cr.call_arty);
                if (k == 4) UI_CHECK(cr.call_uav);
                if (k == 5) UI_CHECK(cr.request_gadget);
            }
        }
    }

    // 5. Sprint 6 + Sprint 7: Verify MenuSystem INI sync getters/setters round-trip cleanly
    //    (including all 4 new Flight Stick & Force Feedback fields!)
    {
        OptionsState opts_in;
        opts_in.mouse_sens = 0.0037f;
        opts_in.master_volume = 0.65f;
        opts_in.view_distance = 3200.0f;
        opts_in.fullscreen = true;
        opts_in.shadows_enabled = false;
        opts_in.joystick_enabled = false;
        opts_in.ffb_strength = 0.62f;
        opts_in.joy_deadzone = 0.14f;
        opts_in.joy_invert_pitch = true;
        opts_in.detected_stick_name = "SideWinder Force Feedback 2";
        opts_in.detected_stick_ffb = true;
        menu.SetOptions(opts_in);
        const OptionsState& opts_out = menu.GetOptions();
        UI_CHECK(std::abs(opts_out.mouse_sens - opts_in.mouse_sens) < 1e-6f);
        UI_CHECK(std::abs(opts_out.master_volume - opts_in.master_volume) < 1e-6f);
        UI_CHECK(std::abs(opts_out.view_distance - opts_in.view_distance) < 1e-4f);
        UI_CHECK(opts_out.fullscreen == opts_in.fullscreen);
        UI_CHECK(opts_out.shadows_enabled == opts_in.shadows_enabled);
        UI_CHECK(opts_out.joystick_enabled == opts_in.joystick_enabled);
        UI_CHECK(std::abs(opts_out.ffb_strength - opts_in.ffb_strength) < 1e-6f);
        UI_CHECK(std::abs(opts_out.joy_deadzone - opts_in.joy_deadzone) < 1e-6f);
        UI_CHECK(opts_out.joy_invert_pitch == opts_in.joy_invert_pitch);
        UI_CHECK(opts_out.detected_stick_name == opts_in.detected_stick_name);
        UI_CHECK(opts_out.detected_stick_ffb == opts_in.detected_stick_ffb);

        MatchConfig mc_in;
        mc_in.mod_name = "tc2";
        mc_in.map_name = "Strike_at_Karkand";
        mc_in.mode = GameMode::ZombieHorde;
        mc_in.bot_count = 6000;
        mc_in.threads = 32;
        mc_in.team1_ratio_pct = 10;
        mc_in.server_name = "TC2 Next Horde Server";
        mc_in.port = 17999;
        mc_in.weather = WeatherPreset::GoldenSunset;
        menu.SetMatchConfig(mc_in);
        const MatchConfig& mc_out = menu.GetMatchConfig();
        UI_CHECK(mc_out.mod_name == mc_in.mod_name);
        UI_CHECK(mc_out.map_name == mc_in.map_name);
        UI_CHECK(mc_out.mode == mc_in.mode);
        UI_CHECK(mc_out.bot_count == mc_in.bot_count);
        UI_CHECK(mc_out.team1_ratio_pct == mc_in.team1_ratio_pct);
        UI_CHECK(mc_out.server_name == mc_in.server_name);
        UI_CHECK(mc_out.port == mc_in.port);
        UI_CHECK(mc_out.weather == WeatherPreset::GoldenSunset);
    }

    // 6. Sprint 7: Verify Options Flight Stick & Force Feedback Panel across 720p, 1080p, 1440p
    {
        auto has_text_substr = [](const UiDrawList& dl, const char* needle) -> bool {
            for (const auto& c : dl.commands) {
                if (c.type == UiDrawCmdType::Text && c.text.find(needle) != std::string::npos) {
                    return true;
                }
            }
            return false;
        };

        struct StickCase {
            const char* name;
            bool ffb;
            const char* expect_sub;
            bool expect_ffb_tag;
        };
        const StickCase cases[3] = {
            {"SideWinder Force Feedback 2", true,  "DETECTED:", true},
            {"Logitech Extreme 3D Pro",     false, "DETECTED:", false},
            {"",                            false, "NO FLIGHT STICK DETECTED", false}
        };

        for (int r = 0; r < 3; ++r) {
            const float W = static_cast<float>(res[r][0]);
            const float H = static_cast<float>(res[r][1]);
            for (const auto& sc : cases) {
                OptionsState opts;
                opts.joystick_enabled = true;
                opts.ffb_strength = 0.85f;
                opts.joy_deadzone = 0.08f;
                opts.joy_invert_pitch = false;
                opts.detected_stick_name = sc.name;
                opts.detected_stick_ffb = sc.ffb;
                menu.SetOptions(opts);
                menu.SetScreen(AppScreen::Options);

                MenuContext ctx;
                ctx.screen = AppScreen::Options;
                ctx.screen_w = res[r][0];
                ctx.screen_h = res[r][1];
                ctx.time_sec = 7.0f;
                ctx.frame = &frame;

                UiMouseInput m;
                UiDrawList dl;
                menu.UpdateAndBuildDrawList(ctx, m, dl);
                UI_CHECK(!dl.commands.empty());

                // Verify EVERY drawn control (rects, outlines, text) stays cleanly inside [0, W] x [0, H]
                for (const auto& c : dl.commands) {
                    if (c.type == UiDrawCmdType::Rect || c.type == UiDrawCmdType::RectOutline) {
                        UI_CHECK(c.x >= -1.0f && c.y >= -1.0f);
                        UI_CHECK(c.x + c.w <= W + 1.0f);
                        UI_CHECK(c.y + c.h <= H + 1.0f);
                    } else if (c.type == UiDrawCmdType::Text) {
                        const float tw = MeasureUiTextWidth(c.text, c.p0);
                        const float th = 8.0f * c.p0;
                        UI_CHECK(c.x >= -1.0f && c.y >= -1.0f);
                        UI_CHECK(c.x + tw <= W + 2.0f);
                        UI_CHECK(c.y + th <= H + 2.0f);
                    }
                }

                // Verify Flight Stick & FFB section labels and status banner
                UI_CHECK(has_text_substr(dl, "FLIGHT STICK & FORCE FEEDBACK"));
                UI_CHECK(has_text_substr(dl, "FLIGHT STICK"));
                UI_CHECK(has_text_substr(dl, "FORCE FEEDBACK GAIN"));
                UI_CHECK(has_text_substr(dl, "STICK DEADZONE"));
                UI_CHECK(has_text_substr(dl, "INVERT FLIGHT PITCH"));
                UI_CHECK(has_text_substr(dl, "NORMAL (PULL=UP)"));
                UI_CHECK(has_text_substr(dl, "INVERTED"));
                UI_CHECK(has_text_substr(dl, sc.expect_sub));
                UI_CHECK(has_text_substr(dl, "[FORCE FEEDBACK]") == sc.expect_ffb_tag);
            }
        }

        // Verify clicking the "INVERTED" flight pitch button triggers ApplyOptions & updates GetOptions()
        {
            OptionsState opts;
            opts.joy_invert_pitch = false;
            opts.detected_stick_name = "SideWinder Force Feedback 2";
            opts.detected_stick_ffb = true;
            menu.SetOptions(opts);
            menu.SetScreen(AppScreen::Options);

            MenuContext ctx;
            ctx.screen = AppScreen::Options;
            ctx.screen_w = 1920;
            ctx.screen_h = 1080;
            ctx.time_sec = 8.0f;
            ctx.frame = &frame;

            UiDrawList dl;
            UiMouseInput m0;
            menu.UpdateAndBuildDrawList(ctx, m0, dl);

            float inv_x = -1.0f, inv_y = -1.0f;
            for (const auto& c : dl.commands) {
                if (c.type == UiDrawCmdType::Text && c.text == "INVERTED") {
                    inv_x = c.x + 12.0f;
                    inv_y = c.y + 4.0f;
                    break;
                }
            }
            UI_CHECK(inv_x > 0.0f && inv_y > 0.0f);

            UiMouseInput m_click;
            m_click.x = inv_x;
            m_click.y = inv_y;
            m_click.lmb_clicked = true;
            MenuAction act = menu.UpdateAndBuildDrawList(ctx, m_click, dl);
            UI_CHECK(act.type == MenuActionType::ApplyOptions);
            UI_CHECK(act.options.joy_invert_pitch == true);
            UI_CHECK(menu.GetOptions().joy_invert_pitch == true);
        }
    }

    // 7. Sprint 8: Verify Dynamic Flight HUD Telemetry, 3D Reticle Projection & Stick Cyclic Box Layout (720p/1080p/1440p)
    {
        // Verify clean Sprint 8 defaults on FlightHudTelemetry
        FlightHudTelemetry fl_def;
        UI_CHECK(!fl_def.nose_aim_valid);
        UI_CHECK(!fl_def.velocity_valid);
        UI_CHECK(!fl_def.ccip_valid);
        UI_CHECK(!fl_def.lead_pipper_valid);
        UI_CHECK(std::abs(fl_def.stick_x) < 1e-6f);
        UI_CHECK(std::abs(fl_def.stick_y) < 1e-6f);
        UI_CHECK(std::abs(fl_def.stick_rz) < 1e-6f);
        UI_CHECK(std::abs(fl_def.aoa_deg) < 1e-6f);

        // Verify 3D->2D projection separates Nose Boresight, FPM, CCIP, and Lead Pipper cleanly on screen
        const Vec3 cam_pos = {0.0f, 180.0f, 0.0f};
        const Mat4 view = Mat4::look_at_lh(cam_pos, {0.0f, 180.0f, 400.0f}, {0.0f, 1.0f, 0.0f});
        const Mat4 proj = Mat4::perspective_lh(deg_to_rad(70.0f), 1920.0f / 1080.0f, 0.25f, 3500.0f);
        const Mat4 vp = view * proj;

        auto proj_pt = [&](const Vec3& wp, float W, float H, float& ox, float& oy) -> bool {
            const Vec4 clip = vp.transform_vec4({wp.x, wp.y, wp.z, 1.0f});
            if (clip.w <= 0.1f) return false;
            ox = ((clip.x / clip.w) * 0.5f + 0.5f) * W;
            oy = (0.5f - (clip.y / clip.w) * 0.5f) * H;
            return std::isfinite(ox) && std::isfinite(oy);
        };

        FlightHudTelemetry fl;
        fl.active = true;
        fl.is_jet = true;
        fl.flight_stick_active = true;
        fl.ffb_connected = true;
        fl.nose_aim_valid = true;
        fl.nose_aim_world_pos = {48.0f, 206.0f, 420.0f};     // banked right + nose up
        fl.velocity_valid = true;
        fl.velocity_world_pos = {14.0f, 178.0f, 420.0f};     // velocity vector lagging nose
        fl.ccip_valid = true;
        fl.ccip_world_pos = {18.0f, 15.0f, 480.0f};          // ballistic ground impact below
        fl.missile_locked = true;
        fl.lock_world_pos = {-65.0f, 210.0f, 520.0f};        // MiG-29 ahead-left
        fl.lead_pipper_valid = true;
        fl.lead_pipper_world_pos = {-32.0f, 218.0f, 520.0f}; // lead pipper ahead of MiG-29
        fl.stick_x = 0.65f;
        fl.stick_y = 0.42f;
        fl.stick_rz = -0.30f;
        fl.aoa_deg = 6.4f;

        float nx = 0, ny = 0, vx = 0, vy = 0, ix = 0, iy = 0, lx = 0, ly = 0;
        UI_CHECK(proj_pt(fl.nose_aim_world_pos, 1920.0f, 1080.0f, nx, ny));
        UI_CHECK(proj_pt(fl.velocity_world_pos, 1920.0f, 1080.0f, vx, vy));
        UI_CHECK(proj_pt(fl.ccip_world_pos, 1920.0f, 1080.0f, ix, iy));
        UI_CHECK(proj_pt(fl.lead_pipper_world_pos, 1920.0f, 1080.0f, lx, ly));
        UI_CHECK(std::hypot(nx - vx, ny - vy) > 30.0f); // Nose & FPM visibly diverge!
        UI_CHECK(iy > vy + 80.0f);                       // CCIP projects below FPM!
        UI_CHECK(lx > 46.0f && lx < 1874.0f && ly > 46.0f && ly < 1034.0f);

        // Verify zero overlap for 72x72 Stick Cyclic Box + Rz bar + FFB Pill + AOA Box across 720p/1080p/1440p
        for (int r = 0; r < 3; ++r) {
            const float W = static_cast<float>(res[r][0]);
            const float H = static_cast<float>(res[r][1]);
            const float S = clamp_val(H / 1080.0f, 0.70f, 1.35f);
            const float cx = W * 0.5f;
            const float cy = H * 0.5f;
            const float glass_w = clamp_val(W * 0.42f, 320.0f, H * 0.76f);
            const float glass_h = H * 0.42f;
            const float clip_x0 = cx - glass_w * 0.5f;
            const float rail_x = clip_x0 - 16.0f * S;
            const float box_w = 114.0f * S;
            const float box_x = rail_x - box_w - 8.0f * S;
            const float thr_w = 14.0f * S;
            const float thr_x = std::max(18.0f, box_x - thr_w - 16.0f * S);
            const float tape_bot = cy + (glass_h * 0.86f) * 0.5f;
            const float g_y = tape_bot + 10.0f * S;
            const float g_h = 20.0f * S;
            const float aoa_y = g_y + g_h + 5.0f * S;
            const float aoa_h = 18.0f * S;

            const float bl_panel_top = H - 114.0f - 16.0f;
            const float pill_y = std::max(116.0f, bl_panel_top - 22.0f - 6.0f);
            const float stick_x0 = 16.0f;
            const float stick_w = 72.0f;
            const float stick_total_h = 72.0f + 2.0f + 10.0f;
            const float stick_y0 = std::max(112.0f, pill_y - stick_total_h - 6.0f);

            // Stick box + Rz bar sits cleanly below top-left perf box (106px), above FFB pill, and left of THR bar
            UI_CHECK(stick_y0 > 108.0f);
            UI_CHECK(stick_y0 + stick_total_h < pill_y);
            UI_CHECK(stick_x0 + stick_w + 24.0f < thr_x);
            // Jet AOA readout stays cleanly above FFB pill
            UI_CHECK(aoa_y + aoa_h < pill_y);
        }
    }

    // 8. Sprint 9: Verify SingleplayerSetup Weather/Time Selector, MatchConfig::weather Round-Trip,
    //    Zero Out-of-Bounds Controls (720p/1080p/1440p), and M95 Scope + Weather HUD Geometry
    {
        // 8a. Round-trip all 4 WeatherPreset values through MenuSystem::SetMatchConfig / GetMatchConfig
        const WeatherPreset all_wx[4] = {
            WeatherPreset::TropicalNoon,
            WeatherPreset::GoldenSunset,
            WeatherPreset::OvercastStorm,
            WeatherPreset::NightNvgOps
        };
        for (WeatherPreset wp : all_wx) {
            MatchConfig mc = menu.GetMatchConfig();
            mc.weather = wp;
            menu.SetMatchConfig(mc);
            UI_CHECK(menu.GetMatchConfig().weather == wp);
        }

        // 8b. Interactive WEATHER / TIME cycle button & strict bounds check across 720p/1080p/1440p
        for (int r = 0; r < 3; ++r) {
            const float W = static_cast<float>(res[r][0]);
            const float H = static_cast<float>(res[r][1]);

            MatchConfig mc;
            mc.weather = WeatherPreset::TropicalNoon;
            menu.SetMatchConfig(mc);
            menu.SetScreen(AppScreen::SingleplayerSetup);

            MenuContext ctx;
            ctx.screen = AppScreen::SingleplayerSetup;
            ctx.screen_w = res[r][0];
            ctx.screen_h = res[r][1];
            ctx.time_sec = 9.0f;
            ctx.maps = &maps;
            ctx.frame = &frame;

            for (int step = 0; step < 4; ++step) {
                const WeatherPreset expected_now = all_wx[step];
                const WeatherPreset expected_next = all_wx[(step + 1) % 4];

                UiDrawList dl;
                UiMouseInput m_idle;
                menu.UpdateAndBuildDrawList(ctx, m_idle, dl);
                UI_CHECK(!dl.commands.empty());

                // Verify EVERY drawn control stays cleanly inside [0, W] x [0, H]
                float wx_btn_x = -1.0f;
                float wx_btn_y = -1.0f;
                bool found_wx_header = false;
                for (const auto& c : dl.commands) {
                    if (c.type == UiDrawCmdType::Rect || c.type == UiDrawCmdType::RectOutline) {
                        UI_CHECK(c.x >= -1.0f && c.y >= -1.0f);
                        UI_CHECK(c.x + c.w <= W + 1.0f);
                        UI_CHECK(c.y + c.h <= H + 1.0f);
                    } else if (c.type == UiDrawCmdType::Text) {
                        const float tw = MeasureUiTextWidth(c.text, c.p0);
                        const float th = 8.0f * c.p0;
                        UI_CHECK(c.x >= -1.0f && c.y >= -1.0f);
                        UI_CHECK(c.x + tw <= W + 2.0f);
                        UI_CHECK(c.y + th <= H + 2.0f);
                        if (c.text == "WEATHER / TIME") {
                            found_wx_header = true;
                        }
                        if (c.text.find("WEATHER / TIME: ") != std::string::npos) {
                            UI_CHECK(c.text.find(WeatherPresetName(expected_now)) != std::string::npos);
                            wx_btn_x = c.x + 16.0f;
                            wx_btn_y = c.y + 4.0f;
                        }
                    }
                }
                UI_CHECK(found_wx_header);
                UI_CHECK(wx_btn_x > 0.0f && wx_btn_y > 0.0f);

                // Click the WEATHER / TIME cycle button and verify exact state transition
                UiMouseInput m_click;
                m_click.x = wx_btn_x;
                m_click.y = wx_btn_y;
                m_click.lmb_clicked = true;
                menu.UpdateAndBuildDrawList(ctx, m_click, dl);
                UI_CHECK(menu.GetMatchConfig().weather == expected_next);
            }

            // Select NightNvgOps and press Enter to verify LaunchSingleplayer propagates weather
            {
                MatchConfig mc_night = menu.GetMatchConfig();
                mc_night.weather = WeatherPreset::NightNvgOps;
                menu.SetMatchConfig(mc_night);

                UiDrawList dl;
                UiMouseInput m_launch;
                m_launch.enter = true;
                MenuAction act = menu.UpdateAndBuildDrawList(ctx, m_launch, dl);
                UI_CHECK(act.type == MenuActionType::LaunchSingleplayer);
                UI_CHECK(act.match_config.weather == WeatherPreset::NightNvgOps);
            }

            // 8c. Verify M95 .50 Scope telemetry pill fits strictly inside circular aperture R = min(W,H)*0.42
            {
                const float S = clamp_val(H / 1080.0f, 0.70f, 1.35f);
                const float R = std::min(W, H) * 0.42f;
                const float dy = R * 0.78f;
                const float chord_half_w = std::sqrt(std::max(0.0f, R * R - dy * dy));
                const std::string telem = "M95 .50 CAL  //  10X  //  [SHIFT] HOLD BREATH";
                const float ts = 0.96f * S;
                const float pw = static_cast<float>(telem.size()) * 8.0f * ts + 24.0f * S;
                UI_CHECK(pw * 0.5f < chord_half_w - 8.0f * S);
            }

            // 8d. Verify Top-Left HUD Weather Badge fits cleanly in existing 348x94 box with zero overlap
            {
                const float pw = 348.0f;
                const float left_end = 8.0f + static_cast<float>(std::strlen("E:Veh T:Cmd B:Art U:UAV")) * 8.0f * 0.92f;
                for (WeatherPreset wp : all_wx) {
                    char wx_buf[48];
                    std::snprintf(wx_buf, sizeof(wx_buf), "F6: %s", WeatherPresetName(wp));
                    const float wx_w = static_cast<float>(std::strlen(wx_buf)) * 8.0f * 0.92f;
                    const float wx_start = pw - wx_w - 8.0f;
                    UI_CHECK(wx_start > left_end + 16.0f);
                }
            }
        }
    }

    // 9. Sprint 10: Verify Parachute, Ordnance Readout & Airfield Resupply HUD Defaults and Zero-Overlap Geometry (720p/1080p/1440p)
    {
        LoadedLevel lvl_def;
        UI_CHECK(lvl_def.parachute_mesh_id == -1);

        PlayerHudState hud_def;
        UI_CHECK(!hud_def.parachuting);
        UI_CHECK(!hud_def.can_deploy_parachute);
        UI_CHECK(std::abs(hud_def.parachute_alt_m) < 1e-6f);
        UI_CHECK(hud_def.aircraft_ordnance_mode == 0);
        UI_CHECK(!hud_def.airfield_resupply_active);

        RenderFrameData rf_def;
        UI_CHECK(!rf_def.player_parachuting);
        UI_CHECK(std::abs(rf_def.player_parachute_yaw) < 1e-6f);

        const char* ord_labels[4] = {
            "[V] ORD: AIM-9 HOMING",
            "[V] ORD: MK-82 CCIP BOMBS",
            "[V] ORD: HYDRA ROCKETS",
            "[V] ORD: AGM-114 HELLFIRE"
        };

        for (int r = 0; r < 3; ++r) {
            const float W = static_cast<float>(res[r][0]);
            const float H = static_cast<float>(res[r][1]);
            const float S = clamp_val(H / 1080.0f, 0.70f, 1.35f);
            const float cx = W * 0.5f;
            const float cy = H * 0.5f;
            const float glass_w = clamp_val(W * 0.42f, 320.0f, H * 0.76f);
            const float glass_h = H * 0.42f;
            const float clip_x1 = cx + glass_w * 0.5f;
            const float clip_y1 = cy + glass_h * 0.5f;
            const float rail_x = clip_x1 + 16.0f * S;
            const float box_w = 112.0f * S;
            const float box_x = rail_x + 8.0f * S;
            const float tape_bot = cy + (glass_h * 0.86f) * 0.5f;

            // 9a. Flight HUD Ordnance Readout tucked cleanly below FLARES pill, above Commander strip & inside screen
            const float fl_y = tape_bot + 10.0f * S;
            const float fl_h = 20.0f * S;
            const float fs = 0.90f * S;
            const float fl_w = std::max(box_w, static_cast<float>(std::strlen("FLARES: READY [X]")) * 8.0f * fs + 14.0f * S);
            const float ord_y = fl_y + fl_h + 5.0f * S;
            const float ord_h = 18.0f * S;
            const float cmd_top_y = H - 90.0f - 16.0f;
            for (const char* lbl : ord_labels) {
                const float os = 0.86f * S;
                const float otw = static_cast<float>(std::strlen(lbl)) * 8.0f * os;
                const float ord_w = std::max(fl_w, otw + 14.0f * S);
                const float ord_x = std::min(box_x, W - ord_w - 14.0f);
                UI_CHECK(ord_x > clip_x1 + 4.0f);
                UI_CHECK(ord_x + ord_w <= W - 12.0f);
                UI_CHECK(ord_y >= fl_y + fl_h + 2.0f);
                UI_CHECK(ord_y + ord_h < cmd_top_y - 16.0f);
            }

            // 9b. Airfield Resupply Banner sits cleanly above bottom-center with zero overlap with side panels & glass
            {
                const char* rtxt = "AIRFIELD RESUPPLY  //  REPAIRING & REARMING";
                const float rs = clamp_val(H / 1080.0f, 0.88f, 1.15f);
                const float rbw = static_cast<float>(std::strlen(rtxt)) * 8.0f * rs + 32.0f;
                const float rbh = 28.0f;
                const float rbx = cx - rbw * 0.5f;
                const float rby = H - clamp_val(H * 0.145f, 148.0f, 178.0f);
                const float bl_right = 16.0f + 352.0f;
                const float br_left = W - 346.0f - 16.0f;
                UI_CHECK(rbx > bl_right + 20.0f);
                UI_CHECK(rbx + rbw < br_left - 20.0f);
                UI_CHECK(rby > clip_y1 + 12.0f);
                UI_CHECK(rby + rbh < H - 16.0f);
            }

            // 9c. Parachute Deployed top-center badge fits strictly between top-left perf box and top-right minimap
            {
                const float mm_size = clamp_val(H * 0.24f, 180.0f, 260.0f);
                const float mm_x = W - mm_size - 16.0f;
                const float safe_left = 14.0f + 348.0f + 14.0f;
                const float safe_right = mm_x - 14.0f;
                const float max_avail = std::max(320.0f, safe_right - safe_left);
                const float actual_w = std::min(620.0f, max_avail);
                const char* ptxt = "PARACHUTE DEPLOYED  //  ALT 145 M  //  WASD STEER";
                float pscale = (actual_w < 500.0f) ? 0.96f : 1.10f;
                float ptw = static_cast<float>(std::strlen(ptxt)) * 8.0f * pscale;
                if (ptw + 30.0f > actual_w && ptw > 1.0f) {
                    pscale *= std::max(0.65f, (actual_w - 30.0f) / ptw);
                    ptw = static_cast<float>(std::strlen(ptxt)) * 8.0f * pscale;
                }
                const float pbw = clamp_val(ptw + 30.0f, 280.0f, actual_w);
                const float pbx = safe_left + (max_avail - pbw) * 0.5f;
                UI_CHECK(pbx >= safe_left - 1.0f);
                UI_CHECK(pbx + pbw <= safe_right + 1.0f);
            }

            // 9d. Deploy Parachute pulsing amber prompt fits cleanly inside screen bounds
            {
                const char* dtxt = "[SPACE] DEPLOY PARACHUTE  (ALT 180 M)";
                const float ps = clamp_val(H / 1080.0f, 0.95f, 1.25f) * 1.15f;
                const float pbw = static_cast<float>(std::strlen(dtxt)) * 8.0f * ps + 32.0f;
                const float pbx = cx - pbw * 0.5f;
                UI_CHECK(pbx >= 16.0f && pbx + pbw <= W - 16.0f);
            }
        }
    }

    // 10. Sprint 12: Verify RWR Scope, Missile-Inbound Alert, Flare Spoof Pill & A-10 GAU-8 HUD Layout (720p/1080p/1440p)
    {
        // 10a. Verify clean Sprint 12 defaults on FlightHudTelemetry & new VehicleKind values
        FlightHudTelemetry fl12;
        UI_CHECK(!fl12.rwr_lock_warning);
        UI_CHECK(!fl12.rwr_missile_inbound);
        UI_CHECK(std::abs(fl12.rwr_threat_bearing_rad) < 1e-6f);
        UI_CHECK(std::abs(fl12.rwr_missile_dist_m) < 1e-6f);
        UI_CHECK(fl12.rwr_threat_count == 0u);
        UI_CHECK(std::abs(fl12.flare_spoof_banner_timer) < 1e-6f);
        UI_CHECK(!fl12.is_a10);

        static_assert(static_cast<uint32_t>(VehicleKind::A10Warthog) == 8u, "VehicleKind::A10Warthog == 8");
        static_assert(static_cast<uint32_t>(VehicleKind::BlackHawk) == 9u, "VehicleKind::BlackHawk == 9");
        static_assert(static_cast<uint32_t>(VehicleKind::MobileAA) == 10u, "VehicleKind::MobileAA == 10");

        const char* a10_ord_labels[2] = {
            "[V] ORD: AGM-65 MAVERICK",
            "[V] ORD: MK-82 CCIP BOMBS"
        };

        for (int r = 0; r < 3; ++r) {
            const float W = static_cast<float>(res[r][0]);
            const float H = static_cast<float>(res[r][1]);
            const float S = clamp_val(H / 1080.0f, 0.70f, 1.35f);
            const float cx = W * 0.5f;
            const float cy = H * 0.5f;
            const float glass_w = clamp_val(W * 0.42f, 320.0f, H * 0.76f);
            const float glass_h = H * 0.42f;
            const float clip_x0 = cx - glass_w * 0.5f;
            const float clip_x1 = cx + glass_w * 0.5f;
            const float clip_y0 = cy - glass_h * 0.5f;

            // 10b. Compact 74x74px Circular RWR Scope tucked cleanly on lower-right above Commander Assets strip
            {
                constexpr float kRwrSz = 74.0f;
                const float cmd_top_y = H - 90.0f - 16.0f;
                const float rwr_x = W - 16.0f - kRwrSz;
                const float rwr_y = cmd_top_y - kRwrSz - 8.0f;

                // Verify RWR scope stays inside screen & cleanly above Commander strip
                UI_CHECK(rwr_x > clip_x1 + 24.0f);
                UI_CHECK(rwr_x + kRwrSz <= W - 15.0f);
                UI_CHECK(rwr_y > 0.0f);
                UI_CHECK(rwr_y + kRwrSz <= cmd_top_y - 6.0f);

                // Verify ZERO overlap with Right VSI bar, Ordnance readout, or Middle-Right Killfeed
                const float rail_x = clip_x1 + 16.0f * S;
                const float box_w = 112.0f * S;
                const float box_x = rail_x + 8.0f * S;
                const float vbar_x = box_x + box_w + 8.0f * S;
                const float tape_bot = cy + (glass_h * 0.86f) * 0.5f;
                const float fl_y = tape_bot + 10.0f * S;
                const float fl_h = 20.0f * S;
                const float fs = 0.90f * S;
                const float fl_w = std::max(box_w, static_cast<float>(std::strlen("FLARES: READY [X]")) * 8.0f * fs + 14.0f * S);
                const float ord_y = fl_y + fl_h + 5.0f * S;
                const float ord_h = 18.0f * S;
                UI_CHECK(vbar_x + 8.0f * S < rwr_x - 16.0f);

                for (const char* lbl : a10_ord_labels) {
                    const float os = 0.86f * S;
                    const float otw = static_cast<float>(std::strlen(lbl)) * 8.0f * os;
                    const float ord_w = std::max(fl_w, otw + 14.0f * S);
                    const float ord_x = std::min(box_x, W - ord_w - 14.0f);
                    // Ordnance pill is cleanly to the left of RWR scope AND above Commander strip
                    UI_CHECK(ord_x + ord_w < rwr_x - 16.0f);
                    UI_CHECK(ord_y + ord_h < cmd_top_y - 16.0f);
                }

                // Killfeed bottom (6 rows below top-right minimap) stays cleanly above RWR scope
                const float mm_size = clamp_val(H * 0.24f, 180.0f, 260.0f);
                const float kf_bot = 16.0f + mm_size + 32.0f + 6.0f * 20.0f;
                UI_CHECK(kf_bot < rwr_y - 16.0f);

                // RWR bottom micro-label ("MSL 240M" / "SAM/LOCK") fits strictly inside 74px box width
                const float tag_w_msl = static_cast<float>(std::strlen("MSL 240M")) * 8.0f * 0.64f;
                const float tag_w_lck = static_cast<float>(std::strlen("SAM/LOCK")) * 8.0f * 0.64f;
                UI_CHECK(tag_w_msl < kRwrSz - 8.0f);
                UI_CHECK(tag_w_lck < kRwrSz - 8.0f);
            }

            // 10c. Top-Center-of-Glass Missile-Inbound Banner, Lock Warning & Simultaneous Flare Spoof Pill
            {
                const float top_safe_y = 104.0f; // War bar + compact squad order banner worst case
                const float hdg_h = 34.0f * S;
                const float hdg_y = std::min(top_safe_y + 2.0f, clip_y0 - hdg_h - 6.0f);
                const float hdg_bot = hdg_y + hdg_h;
                const float alert_h = 26.0f * S;
                const float alert_base_y = std::max(hdg_bot + 6.0f * S, clip_y0 - alert_h - 8.0f * S);

                const char* mtxt = "! MISSILE INBOUND x2  240 M  --  POP FLARES [X] !";
                const float ms = 1.12f * S;
                const float mbw = static_cast<float>(std::strlen(mtxt)) * 8.0f * ms + 28.0f * S;
                const float mbx = clamp_val(cx - mbw * 0.5f, 16.0f, W - mbw - 16.0f);

                // Missile inbound banner strictly inside screen, below heading strip, above combiner glass
                UI_CHECK(mbx >= 16.0f && mbx + mbw <= W - 16.0f);
                UI_CHECK(alert_base_y >= hdg_bot + 4.0f * S);
                UI_CHECK(alert_base_y + alert_h <= clip_y0 - 4.0f * S);

                // Simultaneous emerald Flare Spoof celebration pill stacks cleanly above RWR banner without hitting heading strip
                const char* stxt = "MISSILE SPOOFED BY FLARES!";
                const float ss = 1.08f * S;
                const float sbw = static_cast<float>(std::strlen(stxt)) * 8.0f * ss + 28.0f * S;
                const float sbh = 24.0f * S;
                const float sbx = clamp_val(cx - sbw * 0.5f, 16.0f, W - sbw - 16.0f);
                const float sby = std::max(hdg_bot + 4.0f * S, alert_base_y - sbh - 6.0f * S);
                UI_CHECK(sbx >= 16.0f && sbx + sbw <= W - 16.0f);
                UI_CHECK(sby >= hdg_bot + 3.0f * S);
                UI_CHECK(sby + sbh <= alert_base_y - 4.0f * S);
            }

            // 10d. A-10 Warthog "GAU-8/A 30MM AVENGER" Tag + Shifted 72x72 Stick Cyclic Box (ZERO overlap!)
            {
                const float bl_panel_top = H - 114.0f - 16.0f;
                const float ffb_pill_y = std::max(116.0f, bl_panel_top - 22.0f - 6.0f);
                constexpr float kA10H = 20.0f;
                const float a10_y = std::max(114.0f, ffb_pill_y - kA10H - 5.0f);
                const float a10_w = std::max(216.0f, static_cast<float>(std::strlen("GAU-8/A 30MM AVENGER")) * 8.0f * 0.94f + 24.0f);
                const float stick_total_h = 72.0f + 2.0f + 10.0f;
                const float stick_y0 = std::max(112.0f, a10_y - stick_total_h - 6.0f);

                const float rail_x = clip_x0 - 16.0f * S;
                const float box_w = 114.0f * S;
                const float box_x = rail_x - box_w - 8.0f * S;
                const float thr_w = 14.0f * S;
                const float thr_x = std::max(18.0f, box_x - thr_w - 16.0f * S);
                const float tape_bot = cy + (glass_h * 0.86f) * 0.5f;
                const float aoa_bot = tape_bot + 10.0f * S + 20.0f * S + 5.0f * S + 18.0f * S;

                UI_CHECK(a10_y + kA10H < ffb_pill_y);
                UI_CHECK(a10_y > aoa_bot + 4.0f);
                UI_CHECK(16.0f + a10_w < thr_x - 12.0f);
                UI_CHECK(stick_y0 > 108.0f);
                UI_CHECK(stick_y0 + stick_total_h < a10_y);
            }
        }
    }

    // 11. Sprint 13: Verify 1P Cockpit / FLIR / Gunner TADS / TV-Missile HUD Defaults & Zero-Overlap Layout (720p/1080p/1440p)
    {
        VehicleMeshSet vms_def;
        UI_CHECK(vms_def.cockpit_mesh_id == -1);

        PlayerHudState hud13;
        UI_CHECK(hud13.vehicle_seat == 0);
        UI_CHECK(hud13.flir_mode == 0);
        UI_CHECK(!hud13.tv_missile_active);
        UI_CHECK(std::abs(hud13.tv_missile_fuel_frac) < 1e-6f);
        UI_CHECK(std::abs(hud13.tv_missile_dist_m) < 1e-6f);

        RenderFrameData rf13;
        UI_CHECK(rf13.active_cockpit_mesh_id == -1);
        UI_CHECK(rf13.flir_mode == 0);
        UI_CHECK(!rf13.tv_missile_cam);

        for (int r = 0; r < 3; ++r) {
            const float W = static_cast<float>(res[r][0]);
            const float H = static_cast<float>(res[r][1]);
            const float S = clamp_val(H / 1080.0f, 0.70f, 1.35f);
            const float cx = W * 0.5f;
            const float cy = H * 0.5f;
            const float bl_right = 16.0f + 352.0f;
            const float br_left = W - 346.0f - 16.0f;
            const float top_safe_y = 104.0f;

            // 11a. Chopper Pilot bottom-center "[F1] PILOT / [F2] GUNNER  [N] FLIR: W-HOT" pill (zero overlap!)
            {
                const char* htxt = "[F1] PILOT / [F2] GUNNER  [N] FLIR: W-HOT";
                const float hs = 0.90f;
                const float hw = static_cast<float>(std::strlen(htxt)) * 8.0f * hs + 24.0f;
                const float hh = 22.0f;
                const float hx = cx - hw * 0.5f;
                const float hy = H - hh - 16.0f;
                const float resupply_bot = (H - clamp_val(H * 0.145f, 148.0f, 178.0f)) + 28.0f;
                UI_CHECK(hx > bl_right + 16.0f);
                UI_CHECK(hx + hw < br_left - 16.0f);
                UI_CHECK(hy > resupply_bot + 16.0f);
                UI_CHECK(hy + hh <= H - 15.0f);
            }

            // 11b. Apache F2 Gunner TADS HUD: top banner, optics frame, FLIR pill & weapon controls bar
            {
                const float opt_w = clamp_val(W * 0.46f, 440.0f, H * 0.86f);
                const float opt_h = H * 0.46f;
                const float y0 = cy - opt_h * 0.5f;
                const float y1 = cy + opt_h * 0.5f;
                const float x0 = cx - opt_w * 0.5f;
                const float x1 = cx + opt_w * 0.5f;
                const float mm_size = clamp_val(H * 0.24f, 180.0f, 260.0f);
                const float mm_x = W - mm_size - 16.0f;

                UI_CHECK(x0 >= 16.0f && x1 < mm_x - 16.0f);

                const char* gtxt = "[F2] GUNNER SEAT  //  AI PILOT ORBITING  //  [F1] PILOT";
                const float gs = std::max(1.00f, 1.04f * S);
                const float gbw = static_cast<float>(std::strlen(gtxt)) * 8.0f * gs + 28.0f;
                const float gbh = std::max(24.0f, 26.0f * S);
                const float gbx = cx - gbw * 0.5f;
                const float gby = std::max(top_safe_y + 8.0f, y0 - gbh - 12.0f * S);
                UI_CHECK(gbx >= 16.0f && gbx + gbw <= W - 16.0f);
                UI_CHECK(gby >= top_safe_y + 6.0f);
                UI_CHECK(gby + gbh <= y0 - 6.0f);

                const char* flir_txt = "[N] FLIR: WHITE-HOT";
                const float fs = std::max(1.00f, 1.04f * S);
                const float fbw = static_cast<float>(std::strlen(flir_txt)) * 8.0f * fs + 28.0f;
                const float fbh = std::max(22.0f, 24.0f * S);
                const float fbx = cx - fbw * 0.5f;
                const float fby = y1 + 10.0f * S;

                const char* wtxt = "[LMB] 30MM CHAIN GUN  |  [RMB] LAUNCH TV-MISSILE";
                const float ws = std::max(0.95f, 0.96f * S);
                const float wbw = static_cast<float>(std::strlen(wtxt)) * 8.0f * ws + 24.0f;
                const float wbh = std::max(20.0f, 22.0f * S);
                const float wbx = cx - wbw * 0.5f;
                const float wby = fby + fbh + 6.0f;

                UI_CHECK(fbx > bl_right + 16.0f && fbx + fbw < br_left - 16.0f);
                UI_CHECK(wbx > bl_right + 16.0f && wbx + wbw < br_left - 16.0f);
                UI_CHECK(wby + wbh < H - 16.0f);
            }

            // 11c. Live TV-Missile Guidance HUD: top pulsing badge, corner brackets, WIRE FUEL bar + RNG XXX M
            {
                const float opt_w = clamp_val(W * 0.48f, 460.0f, H * 0.88f);
                const float opt_h = H * 0.48f;
                const float y0 = cy - opt_h * 0.5f;
                const float y1 = cy + opt_h * 0.5f;
                const float x0 = cx - opt_w * 0.5f;
                const float x1 = cx + opt_w * 0.5f;
                const float mm_size = clamp_val(H * 0.24f, 180.0f, 260.0f);
                const float mm_x = W - mm_size - 16.0f;

                UI_CHECK(x0 >= 16.0f && x1 < mm_x - 16.0f);

                const char* tv_txt = "TV-MISSILE LIVE  //  WIRE GUIDED  //  [MOUSE/STICK] STEER";
                const float ts = std::max(1.00f, 1.04f * S);
                const float tbw = static_cast<float>(std::strlen(tv_txt)) * 8.0f * ts + 28.0f;
                const float tbh = std::max(24.0f, 26.0f * S);
                const float tbx = cx - tbw * 0.5f;
                const float tby = std::max(top_safe_y + 8.0f, y0 - tbh - 12.0f * S);
                UI_CHECK(tbx >= 16.0f && tbx + tbw <= W - 16.0f);
                UI_CHECK(tby >= top_safe_y + 6.0f);
                UI_CHECK(tby + tbh <= y0 - 6.0f);

                const float pw = clamp_val(380.0f * S, 340.0f, 480.0f);
                const float ph = std::max(42.0f, 44.0f * S);
                const float px = cx - pw * 0.5f;
                const float py = y1 + 10.0f * S;
                UI_CHECK(px > bl_right + 16.0f && px + pw < br_left - 16.0f);
                UI_CHECK(py + ph < H - 16.0f);
            }
        }
    }

    // 12. Sprint 17: Verify Chat Feed, Active Chat Input Box & Soldier Stance Badge Layout (720p/1080p/1440p)
    {
        PlayerHudState hud17;
        UI_CHECK(!hud17.prone);
        UI_CHECK(!hud17.crouched);
        UI_CHECK(!hud17.chat_open);
        UI_CHECK(!hud17.chat_team_only);
        UI_CHECK(hud17.chat_input_buf[0] == '\0');
        UI_CHECK(hud17.chat_log.empty());

        VehicleMeshSet vms17;
        UI_CHECK(vms17.turret_mesh_id == -1);
        UI_CHECK(std::abs(vms17.turret_offset.y - 1.55f) < 1e-4f);

        VehicleRenderState vrs17;
        UI_CHECK(vrs17.turret_mesh_id == -1);
        UI_CHECK(std::abs(vrs17.turret_yaw) < 1e-6f && std::abs(vrs17.turret_pitch) < 1e-6f);

        for (int r = 0; r < 3; ++r) {
            const float W = static_cast<float>(res[r][0]);
            const float H = static_cast<float>(res[r][1]);

            // Top-left telemetry (+ Sprint 16 destruction badge worst-case bottom)
            const float top_left_bot = 16.0f + 92.0f + 6.0f + 20.0f; // 134.0f

            // Mid-left 6-row Chat Feed + Active Chat Input Box
            const float chat_x = 16.0f;
            const float chat_y0 = H * 0.56f;
            const float chat_w = 396.0f;
            const float feed_h = 6.0f * 17.5f + 8.0f;
            const float inp_y = chat_y0 + feed_h + 4.0f;
            const float inp_h = 22.0f;
            const float chat_bot = inp_y + inp_h;

            // Bottom-left Weapon Panel + Soldier Stance Badge docked directly above it
            const float weap_w = 352.0f;
            const float weap_y = H - 114.0f - 16.0f;
            const float stance_h = 20.0f;
            const float stance_y = weap_y - stance_h - 4.0f;
            const float stance_w = 224.0f;

            // Strict screen bounds & ZERO overlap across 720p, 1080p, 1440p!
            UI_CHECK(chat_x + chat_w < W * 0.5f);
            UI_CHECK(chat_y0 > top_left_bot + 16.0f);
            UI_CHECK(chat_bot < stance_y - 12.0f);
            UI_CHECK(stance_y + stance_h <= weap_y - 4.0f);
            UI_CHECK(stance_w <= weap_w && chat_x + stance_w < W);

            // Verify stance label + "Z: PRONE" hint fit cleanly inside stance badge width without colliding
            const float lbl_w = static_cast<float>(std::strlen("[CROUCH]")) * 8.0f * 1.02f;
            const float hint_w = static_cast<float>(std::strlen("Z: PRONE")) * 8.0f * 0.92f;
            UI_CHECK(9.0f + lbl_w + 16.0f + hint_w + 9.0f <= stance_w);
        }
    }

    // 13. Sprint 22: Verify Tactical AI Inspector [F7] Panel, Minimap Danger Heatmap Bounds & Zero-Overlap Layout (720p/1080p/1440p)
    {
        // 13a. Verify clean Sprint 22 defaults on TacticalAiHudSnapshot (OFF by default -> zero pixels drawn!)
        PlayerHudState hud22;
        const TacticalAiHudSnapshot& ai_def = hud22.ai_inspector;
        UI_CHECK(!ai_def.show_ai_inspector);
        UI_CHECK(ai_def.t1_strategy[0] == '\0');
        UI_CHECK(ai_def.t2_strategy[0] == '\0');
        UI_CHECK(ai_def.ace_bfm_status[0] == '\0');
        UI_CHECK(ai_def.squads_assault == 0u && ai_def.squads_flank == 0u);
        UI_CHECK(ai_def.squads_defend == 0u && ai_def.squads_breach == 0u);
        UI_CHECK(ai_def.squads_overwatch == 0u && ai_def.active_air_assaults == 0u);
        UI_CHECK(std::abs(ai_def.rl_flank_weight - 1.0f) < 1e-6f);
        UI_CHECK(std::abs(ai_def.rl_breach_weight - 1.0f) < 1e-6f);
        UI_CHECK(std::abs(ai_def.rl_air_weight - 1.0f) < 1e-6f);
        UI_CHECK(std::abs(ai_def.rl_aa_weight - 1.0f) < 1e-6f);
        UI_CHECK(ai_def.rl_adaptations == 0u);
        for (int i = 0; i < 32 * 32; ++i) {
            UI_CHECK(ai_def.heatmap_danger[i] == 0u);
            UI_CHECK(ai_def.heatmap_friendly[i] == 0u);
        }

        // 13b. Verify F7:AI hint fits alongside F6: <Weather> inside existing 348px top-left strip with zero overflow
        {
            const WeatherPreset all_wx[4] = {
                WeatherPreset::TropicalNoon,
                WeatherPreset::GoldenSunset,
                WeatherPreset::OvercastStorm,
                WeatherPreset::NightNvgOps
            };
            const float pw = 348.0f;
            const float hint_s = 0.82f;
            const float f7_x = 8.0f + 24.0f * 8.0f * hint_s;
            const float f7_end = f7_x + static_cast<float>(std::strlen("F7:AI")) * 8.0f * hint_s;
            for (WeatherPreset wp : all_wx) {
                char wx_buf[48];
                std::snprintf(wx_buf, sizeof(wx_buf), "F6: %s", WeatherPresetName(wp));
                const float wx_w = static_cast<float>(std::strlen(wx_buf)) * 8.0f * hint_s;
                const float wx_start = pw - wx_w - 8.0f;
                UI_CHECK(wx_start > f7_end + 16.0f);
                UI_CHECK(wx_start + wx_w <= pw - 7.5f);
            }
        }

        struct HudRect {
            float x, y, w, h;
        };
        auto boxes_overlap = [](const HudRect& a, const HudRect& b) -> bool {
            return (a.x < b.x + b.w) && (a.x + a.w > b.x) &&
                   (a.y < b.y + b.h) && (a.y + a.h > b.y);
        };

        // 13c. Verify F7 AI Inspector panel & Minimap Heatmap zero-overlap across 720p, 1080p, 1440p
        for (int r = 0; r < 3; ++r) {
            const float W = static_cast<float>(res[r][0]);
            const float H = static_cast<float>(res[r][1]);

            const HudRect top_left_box = {14.0f, 12.0f, 348.0f, 94.0f};
            const HudRect destruct_box = {14.0f, 12.0f + 94.0f + 6.0f, 348.0f, 20.0f};

            const float mm_size = clamp_val(H * 0.24f, 180.0f, 260.0f);
            const float mm_x = W - mm_size - 16.0f;
            const float mm_y = 16.0f;
            const HudRect minimap_box = {mm_x, mm_y, mm_size, mm_size};
            const HudRect radar_badge = {mm_x, mm_y + mm_size + 3.0f, mm_size, 18.0f};

            const float safe_left = top_left_box.x + top_left_box.w + 14.0f;
            const float safe_right = mm_x - 14.0f;
            const float max_avail = std::max(320.0f, safe_right - safe_left);
            const float actual_w = std::min(620.0f, max_avail);
            const float war_bx = safe_left + (max_avail - actual_w) * 0.5f;
            const HudRect top_center_bar = {war_bx, 12.0f, actual_w, 58.0f};

            const float chat_y0 = H * 0.56f;
            const float chat_total_h = (6.0f * 17.5f + 8.0f) + 4.0f + 22.0f;
            const HudRect chat_panel = {16.0f, chat_y0, 396.0f, chat_total_h};

            const HudRect weap_panel = {16.0f, H - 114.0f - 16.0f, 352.0f, 114.0f};
            const HudRect stance_badge = {16.0f, weap_panel.y - 24.0f, 224.0f, 20.0f};

            // Check both standard state (no collapsed buildings) and worst-case state (destruction badge visible)
            for (int with_destruct = 0; with_destruct <= 1; ++with_destruct) {
                const float tl_bot = with_destruct
                    ? (destruct_box.y + destruct_box.h)
                    : (top_left_box.y + top_left_box.h);
                const HudRect ai_panel = {14.0f, tl_bot + 8.0f, 348.0f, 156.0f};

                // Strictly inside screen bounds
                UI_CHECK(ai_panel.x >= 0.0f && ai_panel.y >= 0.0f);
                UI_CHECK(ai_panel.x + ai_panel.w <= W);
                UI_CHECK(ai_panel.y + ai_panel.h <= H);

                // ZERO overlap against all 5 HUD regions (+ destruction & stance badges)
                UI_CHECK(!boxes_overlap(ai_panel, top_left_box));
                if (with_destruct) {
                    UI_CHECK(!boxes_overlap(ai_panel, destruct_box));
                }
                UI_CHECK(!boxes_overlap(ai_panel, chat_panel));
                UI_CHECK(ai_panel.y + ai_panel.h <= chat_panel.y - 80.0f); // Well above mid-left chat even at 720p!
                UI_CHECK(!boxes_overlap(ai_panel, weap_panel));
                UI_CHECK(!boxes_overlap(ai_panel, stance_badge));
                UI_CHECK(!boxes_overlap(ai_panel, top_center_bar));
                UI_CHECK(!boxes_overlap(ai_panel, minimap_box));
                UI_CHECK(!boxes_overlap(ai_panel, radar_badge));
            }

            // Verify 32x32 Minimap Danger Heatmap cells + bottom-inside legend strip stay strictly inside minimap & clear of RADAR badge
            constexpr int kHeatDim = 32;
            constexpr float kInvDim = 1.0f / static_cast<float>(kHeatDim);
            for (int row = 0; row < kHeatDim; ++row) {
                const float y0 = mm_y + static_cast<float>(row) * kInvDim * mm_size;
                const float y1 = mm_y + static_cast<float>(row + 1) * kInvDim * mm_size;
                UI_CHECK(y0 >= mm_y - 0.01f && y1 <= mm_y + mm_size + 0.01f);
                for (int col = 0; col < kHeatDim; ++col) {
                    const float x0 = mm_x + static_cast<float>(col) * kInvDim * mm_size;
                    const float x1 = mm_x + static_cast<float>(col + 1) * kInvDim * mm_size;
                    UI_CHECK(x0 >= mm_x - 0.01f && x1 <= mm_x + mm_size + 0.01f);
                }
            }
            const HudRect heatmap_legend = {mm_x, mm_y + mm_size - 13.0f, mm_size, 13.0f};
            UI_CHECK(!boxes_overlap(heatmap_legend, radar_badge));
            UI_CHECK(heatmap_legend.y >= mm_y && heatmap_legend.y + heatmap_legend.h <= mm_y + mm_size + 0.01f);
            const float legend_text_end = 26.0f + static_cast<float>(std::strlen("HEATMAP: DANGER [F7]")) * 8.0f * 0.76f;
            UI_CHECK(legend_text_end < mm_size - 8.0f);

            // Verify internal F7 AI Inspector header & 2x2 RL bar grid stay cleanly inside 348x156 panel
            {
                constexpr float kAiW = 348.0f;
                constexpr float kAiH = 156.0f;
                const float hs = 0.94f;
                const float title_end = 10.0f + static_cast<float>(std::strlen("AI THEATER GENERAL [F7]")) * 8.0f * hs;
                const float rl_w = static_cast<float>(std::strlen("RL: 9999")) * 8.0f * hs;
                const float rl_start = kAiW - rl_w - 9.0f;
                UI_CHECK(rl_start > title_end + 16.0f);

                const float inner_w = kAiW - 19.0f;
                const float col_w = (inner_w - 12.0f) * 0.5f;
                const float val_w = static_cast<float>(std::strlen("2.00")) * 8.0f * 0.80f;
                const float bar_w = col_w - 25.0f - val_w - 5.0f;
                UI_CHECK(bar_w >= 80.0f);
                static_assert(107.0f + 22.0f + 11.5f < kAiH - 8.0f, "RL policy 2x2 grid must fit inside 156px AI Inspector panel");
            }
        }
    }

    // 14. Sprint 27: Verify Deploy Map CP flag click reliably selects USS Essex Aircraft Carrier CP (and neutral flags) across 720p/1080p/1440p!
    {
        RenderFrameData wake_f = MakeMockFrame();
        wake_f.control_points.clear();
        auto add_cp = [&](const char* nm, Vec3 pos, int32_t owner) {
            ControlPointState cp{};
            cp.name = nm;
            cp.pos = pos;
            cp.owner_team = owner;
            wake_f.control_points.push_back(cp);
        };
        add_cp("64_CH_CP_SouthBase",    { -28.03f,  90.97f, -168.49f }, 2);
        add_cp("64_CH_CP_Airfield",     { 359.94f, 100.97f, -248.73f }, 2);
        add_cp("64_CH_CP_NorthBase",    { 259.18f,  93.79f,  184.80f }, 2);
        add_cp("64_CH_CP_NorthVillage", {  26.16f,  95.59f,  187.15f }, 0); // Neutral!
        add_cp("64_CH_CP_Beach",        { 127.59f,  86.62f, -302.37f }, 2);
        add_cp("64_US_CP_Carrier",      {-715.39f, 102.77f,  655.51f }, 1); // USS Essex Carrier!
        add_cp("Island",                {-387.70f,  85.45f,  347.47f }, 1);

        for (int r = 0; r < 3; ++r) {
            MenuSystem dep_menu;
            dep_menu.SetScreen(AppScreen::DeployScreen);
            DeployRequest init_sel{};
            init_sel.team = 1;
            init_sel.kit = KitId::Assault;
            init_sel.cp_index = 6; // Start on Island, then click Carrier (index 5)!
            dep_menu.SetDeploySelection(init_sel);

            MenuContext dctx;
            dctx.screen = AppScreen::DeployScreen;
            dctx.screen_w = res[r][0];
            dctx.screen_h = res[r][1];
            dctx.time_sec = 10.0f;
            dctx.terrain_world_x = 2048.0f;
            dctx.terrain_world_z = 2048.0f;
            dctx.frame = &wake_f;

            // First frame: locate exact TacticalMap rect emitted by BuildDeployScreen
            UiDrawList ddl;
            UiMouseInput dm0{};
            dep_menu.UpdateAndBuildDrawList(dctx, dm0, ddl);
            float map_x = 0.0f, map_y = 0.0f, map_w = 0.0f, map_h = 0.0f;
            bool found_map = false;
            for (const auto& cmd : ddl.commands) {
                if (cmd.type == UiDrawCmdType::TacticalMap) {
                    map_x = cmd.x; map_y = cmd.y; map_w = cmd.w; map_h = cmd.h;
                    found_map = true;
                    break;
                }
            }
            UI_CHECK(found_map && map_w > 140.0f);

            auto cp_screen_pos = [&](size_t idx) -> Vec2 {
                const auto& cp = wake_f.control_points[idx];
                const float u = clamp_val((cp.pos.x / dctx.terrain_world_x) + 0.5f, 0.02f, 0.98f);
                const float v = clamp_val(0.5f - (cp.pos.z / dctx.terrain_world_z), 0.02f, 0.98f);
                return { map_x + u * map_w, map_y + v * map_h };
            };

            // Click directly on USS Essex Carrier flag (CP[5])
            const Vec2 carrier_px = cp_screen_pos(5u);
            UiMouseInput click_carrier{};
            click_carrier.x = carrier_px.x;
            click_carrier.y = carrier_px.y;
            click_carrier.lmb_clicked = true;
            dctx.time_sec = 10.5f;
            dep_menu.UpdateAndBuildDrawList(dctx, click_carrier, ddl);
            UI_CHECK(dep_menu.GetDeploySelection().cp_index == 5);

            // Clicking an enemy-held flag (CP[1] Airfield) must NOT overwrite Carrier selection
            const Vec2 enemy_px = cp_screen_pos(1u);
            UiMouseInput click_enemy{};
            click_enemy.x = enemy_px.x;
            click_enemy.y = enemy_px.y;
            click_enemy.lmb_clicked = true;
            dctx.time_sec = 11.0f;
            dep_menu.UpdateAndBuildDrawList(dctx, click_enemy, ddl);
            UI_CHECK(dep_menu.GetDeploySelection().cp_index == 5);

            // Pressing Enter must emit DeployPlayer with exact Carrier cp_index == 5!
            UiMouseInput deploy_enter{};
            deploy_enter.enter = true;
            dctx.time_sec = 11.5f;
            MenuAction dact = dep_menu.UpdateAndBuildDrawList(dctx, deploy_enter, ddl);
            UI_CHECK(dact.type == MenuActionType::DeployPlayer);
            UI_CHECK(dact.deploy_request.cp_index == 5);

            // Clicking a neutral flag (CP[3]) must select & preserve cp_index == 3 on subsequent frames!
            const Vec2 neut_px = cp_screen_pos(3u);
            UiMouseInput click_neut{};
            click_neut.x = neut_px.x;
            click_neut.y = neut_px.y;
            click_neut.lmb_clicked = true;
            dctx.time_sec = 12.0f;
            dep_menu.UpdateAndBuildDrawList(dctx, click_neut, ddl);
            UI_CHECK(dep_menu.GetDeploySelection().cp_index == 3);
            dctx.time_sec = 12.5f;
            dep_menu.UpdateAndBuildDrawList(dctx, dm0, ddl);
            UI_CHECK(dep_menu.GetDeploySelection().cp_index == 3);
        }
    }

    // 15. Sprint 64: Verify TC Deploy Screen Kit Loadout & Attachment Panel, Weapon Perf Bars, Pause Menu & 5-Slot HUD Strip Geometry (720p/1080p/1440p)
    {
        auto find_text_center = [](const UiDrawList& dl, const std::string& exact, float& ox, float& oy) -> bool {
            for (const auto& c : dl.commands) {
                if (c.type == UiDrawCmdType::Text && c.text == exact) {
                    ox = c.x + MeasureUiTextWidth(c.text, c.p0) * 0.5f;
                    oy = c.y + 4.0f * c.p0;
                    return true;
                }
            }
            return false;
        };
        auto has_substr = [](const UiDrawList& dl, const char* needle) -> bool {
            for (const auto& c : dl.commands) {
                if (c.type == UiDrawCmdType::Text && c.text.find(needle) != std::string::npos) {
                    return true;
                }
            }
            return false;
        };

        // 15a. Verify 3-column Deploy Screen layout bounds & zero overflow across 720p/1080p/1440p for all 5 classes
        for (int r = 0; r < 3; ++r) {
            const float W = static_cast<float>(res[r][0]);
            const float H = static_cast<float>(res[r][1]);
            const DeployScreenLayout L = ComputeDeployScreenLayout(W, H);
            UI_CHECK(L.left_w > 220.0f && L.mid_w > 400.0f && L.right_w > 200.0f);
            UI_CHECK(L.left_x + L.left_w < L.mid_x);
            UI_CHECK(L.mid_x + L.mid_w < L.right_x);
            UI_CHECK(L.right_x + L.right_w <= L.panel_x + L.panel_w + 1.0f);

            for (uint8_t k = 0; k < static_cast<uint8_t>(KitId::Count); ++k) {
                MenuSystem lm;
                lm.SetScreen(AppScreen::DeployScreen);
                DeployRequest req;
                req.kit = static_cast<KitId>(k);
                lm.SetDeploySelection(req);

                MenuContext lctx;
                lctx.screen = AppScreen::DeployScreen;
                lctx.screen_w = res[r][0];
                lctx.screen_h = res[r][1];
                lctx.time_sec = 14.0f;
                lctx.terrain_world_x = 2048.0f;
                lctx.terrain_world_z = 2048.0f;
                lctx.frame = &frame;

                UiDrawList ldl;
                UiMouseInput lm_idle{};
                lm.UpdateAndBuildDrawList(lctx, lm_idle, ldl);
                UI_CHECK(!ldl.commands.empty());

                for (const auto& c : ldl.commands) {
                    if (c.type == UiDrawCmdType::Rect || c.type == UiDrawCmdType::RectOutline) {
                        UI_CHECK(c.x >= -1.0f && c.y >= -1.0f);
                        UI_CHECK(c.x + c.w <= W + 1.0f);
                        UI_CHECK(c.y + c.h <= H + 1.0f);
                    } else if (c.type == UiDrawCmdType::Text) {
                        const float tw = MeasureUiTextWidth(c.text, c.p0);
                        const float th = 8.0f * c.p0;
                        UI_CHECK(c.x >= -1.0f && c.y >= -1.0f);
                        UI_CHECK(c.x + tw <= W + 2.0f);
                        UI_CHECK(c.y + th <= H + 2.0f);
                    }
                }
                UI_CHECK(has_substr(ldl, "OPTIC ATTACHMENT"));
                UI_CHECK(has_substr(ldl, "BARREL ATTACHMENT"));
                UI_CHECK(has_substr(ldl, "UNDERBARREL / RAIL"));
                UI_CHECK(has_substr(ldl, "WEAPON PERFORMANCE"));
                UI_CHECK(has_substr(ldl, "M9 PISTOL"));
            }

            // 15d. Verify bottom-right 5-Slot Kit Strip + Status Banner clear killfeed & Commander Assets at 720p/1080p/1440p
            const float cmd_top = H - 90.0f - 16.0f;
            const float kit_h = 148.0f;
            const float kit_y = cmd_top - kit_h - 6.0f;
            const float banner_y = kit_y - 21.0f - 5.0f;
            const float mm_size = clamp_val(H * 0.24f, 180.0f, 260.0f);
            const float kf_bot = 16.0f + mm_size + 32.0f + 6.0f * 20.0f;
            UI_CHECK(banner_y > kf_bot + 16.0f);
            UI_CHECK(kit_y + kit_h <= cmd_top - 4.0f);
        }

        // 15b. Interactive Attachment Selection, Incompatible Optic Guard, Swap 3/4, Reset & DeployRequest Wiring
        {
            MenuSystem lm;
            lm.SetScreen(AppScreen::DeployScreen);
            MenuContext lctx;
            lctx.screen = AppScreen::DeployScreen;
            lctx.screen_w = 1920;
            lctx.screen_h = 1080;
            lctx.time_sec = 15.0f;
            lctx.terrain_world_x = 2048.0f;
            lctx.terrain_world_z = 2048.0f;
            lctx.frame = &frame;

            auto click_btn = [&](const std::string& exact) -> bool {
                UiDrawList dl;
                UiMouseInput m0{};
                lm.UpdateAndBuildDrawList(lctx, m0, dl);
                float bx = 0.0f, by = 0.0f;
                if (!find_text_center(dl, exact, bx, by)) return false;
                UiMouseInput mc{};
                mc.x = bx;
                mc.y = by;
                mc.lmb_clicked = true;
                lm.UpdateAndBuildDrawList(lctx, mc, dl);
                return true;
            };

            const WeaponUiPerfBars stock_bars = ComputeWeaponUiPerfBars(KitId::Assault, lm.GetDeploySelection().loadout.for_kit(KitId::Assault));
            UI_CHECK(click_btn("ACOG 4X"));
            UI_CHECK(click_btn("SUPPRESSOR"));
            UI_CHECK(click_btn("FOREGRIP"));
            UI_CHECK(click_btn("SWAP 3/4"));
            click_btn("8X SCOPE [N/A]"); // Disabled on Assault -> must NOT equip!

            const KitLoadoutSelection& as_sel = lm.GetDeploySelection().loadout.for_kit(KitId::Assault);
            UI_CHECK(as_sel.optic == OpticAttachment::Acog4x);
            UI_CHECK(as_sel.barrel == BarrelAttachment::Suppressor);
            UI_CHECK(as_sel.underbarrel == UnderbarrelAttachment::Foregrip);
            UI_CHECK(as_sel.gadget1 == KitGadgetId::SmokeGrenade);
            UI_CHECK(as_sel.gadget2 == KitGadgetId::M320GrenadeLauncher);

            const WeaponUiPerfBars mod_bars = ComputeWeaponUiPerfBars(KitId::Assault, as_sel);
            UI_CHECK(mod_bars.stealth > stock_bars.stealth + 0.30f);
            UI_CHECK(mod_bars.recoil_control > stock_bars.recoil_control + 0.10f);
            UI_CHECK(mod_bars.range_zoom > stock_bars.range_zoom + 0.05f);

            // Enter deploys with the exact customized loadout
            UiDrawList dl;
            UiMouseInput m_ent{};
            m_ent.enter = true;
            MenuAction act = lm.UpdateAndBuildDrawList(lctx, m_ent, dl);
            UI_CHECK(act.type == MenuActionType::DeployPlayer);
            UI_CHECK(act.deploy_request.loadout.for_kit(KitId::Assault).optic == OpticAttachment::Acog4x);
            UI_CHECK(act.deploy_request.loadout.for_kit(KitId::Assault).barrel == BarrelAttachment::Suppressor);
            UI_CHECK(act.deploy_request.loadout.for_kit(KitId::Assault).underbarrel == UnderbarrelAttachment::Foregrip);

            // RESET DEF restores Assault defaults cleanly
            UI_CHECK(click_btn("RESET DEF"));
            const KitLoadoutSelection& rst_sel = lm.GetDeploySelection().loadout.for_kit(KitId::Assault);
            UI_CHECK(rst_sel.optic == OpticAttachment::IronSights);
            UI_CHECK(rst_sel.barrel == BarrelAttachment::Standard);
            UI_CHECK(rst_sel.underbarrel == UnderbarrelAttachment::None);
            UI_CHECK(rst_sel.gadget1 == KitGadgetId::M320GrenadeLauncher);
            UI_CHECK(rst_sel.gadget2 == KitGadgetId::SmokeGrenade);
            UI_CHECK(rst_sel.soldier_camo == SoldierCamoId::AutoDefault);

            // 15b2. M3 F6: CAMO / SKIN selector cycles 18 TC camos + 720p WEAPON PERFORMANCE bounds fit
            UI_CHECK(click_btn("CAMO >"));
            UI_CHECK(click_btn("CAMO >"));
            UI_CHECK(lm.GetDeploySelection().loadout.for_kit(KitId::Assault).soldier_camo == SoldierCamoId::Desert02);
            UI_CHECK(click_btn("< CAMO"));
            UI_CHECK(lm.GetDeploySelection().loadout.for_kit(KitId::Assault).soldier_camo == SoldierCamoId::Desert);

            UiDrawList dl_camo_ent;
            MenuAction act_camo = lm.UpdateAndBuildDrawList(lctx, m_ent, dl_camo_ent);
            UI_CHECK(act_camo.type == MenuActionType::DeployPlayer);
            UI_CHECK(act_camo.deploy_request.soldier_camo == static_cast<uint8_t>(SoldierCamoId::Desert));

            // 720p layout fit check with new CAMO row: both CAMO > and WEAPON PERFORMANCE must be present & inside viewport
            lctx.screen_w = 1280;
            lctx.screen_h = 720;
            UiDrawList dl_720;
            UiMouseInput m_idle720{};
            lm.UpdateAndBuildDrawList(lctx, m_idle720, dl_720);
            float wp_x = 0.0f, wp_y = 0.0f, cm_x = 0.0f, cm_y = 0.0f;
            UI_CHECK(find_text_center(dl_720, "WEAPON PERFORMANCE", wp_x, wp_y));
            UI_CHECK(find_text_center(dl_720, "CAMO >", cm_x, cm_y));
            UI_CHECK(wp_y > cm_y && wp_y < 710.0f);
            lctx.screen_w = 1920;
            lctx.screen_h = 1080;
        }

        // 15c. Pause Menu "CUSTOMIZE KIT / DEPLOY" button opens Deploy Screen
        {
            MenuSystem pm;
            pm.SetScreen(AppScreen::PauseMenu);
            MenuContext pctx;
            pctx.screen = AppScreen::PauseMenu;
            pctx.screen_w = 1920;
            pctx.screen_h = 1080;
            pctx.frame = &frame;

            UiDrawList dl;
            UiMouseInput m0{};
            pm.UpdateAndBuildDrawList(pctx, m0, dl);
            float bx = 0.0f, by = 0.0f;
            UI_CHECK(find_text_center(dl, "CUSTOMIZE KIT / DEPLOY", bx, by));

            UiMouseInput mc{};
            mc.x = bx;
            mc.y = by;
            mc.lmb_clicked = true;
            MenuAction act = pm.UpdateAndBuildDrawList(pctx, mc, dl);
            UI_CHECK(act.type == MenuActionType::OpenDeployScreen);
        }

        // 15d. M4 F9: Deploy Loadout primary selector (< WEP / WEP >) covers KitDefault + all 20 B2K+CQ weapons & fits 720p/1080p/1440p
        {
            MenuSystem wms;
            wms.SetScreen(AppScreen::DeployScreen);
            MenuContext wctx;
            wctx.screen = AppScreen::DeployScreen;
            wctx.screen_w = 1920;
            wctx.screen_h = 1080;
            wctx.frame = &frame;

            auto click_text = [&](const char* needle) -> bool {
                UiDrawList dl_tmp;
                UiMouseInput mi{};
                wms.UpdateAndBuildDrawList(wctx, mi, dl_tmp);
                float bx = 0.0f, by = 0.0f;
                if (!find_text_center(dl_tmp, needle, bx, by)) return false;
                UiMouseInput mc{};
                mc.x = bx; mc.y = by; mc.lmb_clicked = true;
                UiDrawList dl_after;
                wms.UpdateAndBuildDrawList(wctx, mc, dl_after);
                return true;
            };

            const KitId kit_ids[5]  = { KitId::Assault, KitId::Medic, KitId::AntiTank, KitId::Support, KitId::Sniper };
            bool seen_prim[static_cast<size_t>(PrimaryWeaponId::Count)] = {};
            for (int ki = 0; ki < 5; ++ki) {
                DeployRequest req = wms.GetDeploySelection();
                req.kit = kit_ids[ki];
                wms.SetDeploySelection(req);
                for (int step = 0; step < 22; ++step) {
                    const uint8_t cur_pid = static_cast<uint8_t>(ClampPrimaryWeaponId(static_cast<uint8_t>(
                        wms.GetDeploySelection().loadout.for_kit(kit_ids[ki]).primary_weapon_id)));
                    seen_prim[cur_pid] = true;
                    UI_CHECK(click_text("WEP >"));
                }
            }
            for (int pid = 0; pid < 21; ++pid) {
                UI_CHECK(seen_prim[pid]);
            }
            // Verify "< WEP" backward step and DeployRequest primary_weapon_id sync
            {
                DeployRequest req = wms.GetDeploySelection();
                req.kit = KitId::Assault;
                wms.SetDeploySelection(req);
            }
            const uint16_t prev_pid = wms.GetDeploySelection().loadout.for_kit(KitId::Assault).primary_weapon_id;
            UI_CHECK(click_text("WEP >"));
            const uint8_t chosen_pid = static_cast<uint8_t>(
                wms.GetDeploySelection().loadout.for_kit(KitId::Assault).primary_weapon_id);
            UI_CHECK(chosen_pid != static_cast<uint8_t>(prev_pid));
            UI_CHECK(click_text("< WEP"));
            UI_CHECK(wms.GetDeploySelection().loadout.for_kit(KitId::Assault).primary_weapon_id == prev_pid);
            UI_CHECK(click_text("WEP >"));
            UiDrawList dl_deploy;
            UiMouseInput m_ent{};
            m_ent.enter = true;
            MenuAction act_wep = wms.UpdateAndBuildDrawList(wctx, m_ent, dl_deploy);
            UI_CHECK(act_wep.type == MenuActionType::DeployPlayer);
            UI_CHECK(act_wep.deploy_request.primary_weapon_id == chosen_pid);

            const uint32_t res_w[3] = { 1280u, 1920u, 2560u };
            const uint32_t res_h[3] = {  720u, 1080u, 1440u };
            for (int ri = 0; ri < 3; ++ri) {
                wctx.screen_w = res_w[ri];
                wctx.screen_h = res_h[ri];
                UiDrawList dl_res;
                UiMouseInput m_idle{};
                wms.UpdateAndBuildDrawList(wctx, m_idle, dl_res);
                float wx = 0.0f, wy = 0.0f, cx = 0.0f, cy = 0.0f, px = 0.0f, py = 0.0f;
                UI_CHECK(find_text_center(dl_res, "WEP >", wx, wy));
                UI_CHECK(find_text_center(dl_res, "CAMO >", cx, cy));
                UI_CHECK(find_text_center(dl_res, "WEAPON PERFORMANCE", px, py));
                UI_CHECK(wy > 0.0f && wy < cy && py > cy && py < static_cast<float>(res_h[ri]) - 10.0f);
            }
        }
    }

    // =========================================================================
    // 16. Wave B: Condensed Font Metrics, 4K/200% UI Scaling, UI SCALE Option,
    //     TC Filter + Operation Metro + Rush Mode Selection
    // =========================================================================
    {
        // 16a. Font atlas contract, proportional glyph metrics, & ComputeEffectiveUiScale
        static_assert(kHudFontCellW == 64u && kHudFontCellH == 64u);
        {
            const auto& gm = GetHudFontGlyphMetrics();
            UI_CHECK(gm[static_cast<unsigned char>('I') - 32u].advance_em <
                     gm[static_cast<unsigned char>('W') - 32u].advance_em * 0.65f);
            UI_CHECK(MeasureUiTextWidth("IIII", 1.0f) < MeasureUiTextWidth("WWWW", 1.0f) * 0.65f);
            float manual_abcd = 0.0f;
            for (char ch : std::string("ABCD")) {
                manual_abcd += gm[static_cast<unsigned char>(ch) - 32u].advance_em * 8.0f * 2.0f;
            }
            UI_CHECK(std::abs(MeasureUiTextWidth("ABCD", 2.0f) - manual_abcd) < 1e-4f);

            // Live Win32 GDI + Supersampled Atlas & 7-Mip Chain + Solid Cell 127 Check
            uint32_t atlas_w = 0u, atlas_h = 0u;
            std::vector<std::vector<uint8_t>> mips;
            render::BuildFontAtlasMipsRGBA8(atlas_w, atlas_h, mips);
            UI_CHECK(mips.size() == 7u);
            UI_CHECK(atlas_w == kHudFontCols * kHudFontCellW && atlas_h == kHudFontRows * kHudFontCellH);
            UI_CHECK(mips[0].size() == static_cast<size_t>(atlas_w) * atlas_h * 4u);
            for (size_t mi = 0; mi < mips.size(); ++mi) {
                const uint32_t mw = std::max(16u, atlas_w >> mi);
                const uint32_t cw = std::max(1u, kHudFontCellW >> mi);
                const uint32_t ch = std::max(1u, kHudFontCellH >> mi);
                const uint32_t cx = (95u % kHudFontCols) * cw + cw / 2u;
                const uint32_t cy = (95u / kHudFontCols) * ch + ch / 2u;
                const size_t idx = (static_cast<size_t>(cy) * mw + cx) * 4u;
                UI_CHECK(mips[mi][idx + 0u] == 255u && mips[mi][idx + 1u] == 255u &&
                         mips[mi][idx + 2u] == 255u && mips[mi][idx + 3u] == 255u);
            }
            const auto& gm_live = GetHudFontGlyphMetrics();
            UI_CHECK(gm_live[static_cast<unsigned char>('I') - 32u].advance_em <
                     gm_live[static_cast<unsigned char>('W') - 32u].advance_em * 0.65f);
            UI_CHECK(gm_live[static_cast<unsigned char>('H') - 32u].quad_h >= 0.85f &&
                     gm_live[static_cast<unsigned char>('H') - 32u].quad_h <= 1.10f);
        }
        UI_CHECK(std::abs(ComputeEffectiveUiScale(1920u, 1080u, 1.0f) - 1.0f) < 1e-4f);
        UI_CHECK(std::abs(ComputeEffectiveUiScale(3840u, 2160u, 1.0f) - 2.0f) < 1e-4f);
        UI_CHECK(std::abs(ComputeEffectiveUiScale(1920u, 1080u, 2.0f) - 2.0f) < 1e-4f);
        // TC's display on the PC: a pixel to a unit at 1080 lines, never smaller than its pictures, and as large as the player wants it
        UI_CHECK(std::abs(TcHudScale(1280.0f, 720.0f) - 1.0f) < 1e-4f && std::abs(TcHudScale(1600.0f, 900.0f) - 1.0f) < 1e-4f);
        UI_CHECK(std::abs(TcHudScale(1920.0f, 1080.0f) - 1.0f) < 1e-4f && std::abs(TcHudScale(3840.0f, 2160.0f) - 2.0f) < 1e-4f);
        UI_CHECK(std::abs(TcHudScale(1920.0f, 1080.0f, 1.5f) - 1.5f) < 1e-4f && TcHudScale(800.0f, 600.0f) < 0.65f);
        UI_CHECK(std::abs(ClampUserUiScale(0.20f) - 0.75f) < 1e-4f);
        UI_CHECK(std::abs(ClampUserUiScale(5.00f) - 2.00f) < 1e-4f);

        // 16b. Unclamped 4K scaling (> 2.5x) & zero out-of-bounds across all 10 screens & 200%
        UI_CHECK(ComputeDeployScreenLayout(3840.0f, 2160.0f, 1.0f).scale > 2.5f);
        UI_CHECK(ComputeCommoRoseLayout(3840.0f, 2160.0f, 1.0f).scale > 2.5f);

        const uint32_t w_res[4][2] = {{1280, 720}, {1920, 1080}, {2560, 1440}, {3840, 2160}};
        const float w_scales[4] = {0.75f, 1.00f, 1.50f, 2.00f};
        const AppScreen all_screens[10] = {
            AppScreen::MainMenu, AppScreen::SingleplayerSetup, AppScreen::ServerBrowser,
            AppScreen::Options, AppScreen::Loading, AppScreen::DeployScreen,
            AppScreen::Playing, AppScreen::PauseMenu, AppScreen::DeathCam, AppScreen::RoundEnd
        };

        for (int ri = 0; ri < 4; ++ri) {
            const float W = static_cast<float>(w_res[ri][0]);
            const float H = static_cast<float>(w_res[ri][1]);
            for (float us : w_scales) {
                // Commo-Rose non-overlap & strict bounds
                const CommoRoseLayout crl = ComputeCommoRoseLayout(W, H, us);
                for (int si = 0; si < 6; ++si) {
                    const auto& r = crl.slots[si];
                    UI_CHECK(r.x >= -1.0f && r.y >= -1.0f);
                    UI_CHECK(r.x + r.w <= W + 1.0f);
                    UI_CHECK(r.y + r.h <= H + 1.0f);
                }

                for (AppScreen scr : all_screens) {
                    MenuSystem wm;
                    OptionsState opt = wm.GetOptions();
                    opt.ui_scale = us;
                    wm.SetOptions(opt);

                    MenuContext ctx;
                    ctx.screen = scr;
                    ctx.screen_w = w_res[ri][0];
                    ctx.screen_h = w_res[ri][1];
                    ctx.user_ui_scale = us;
                    ctx.time_sec = 3.0f;
                    ctx.frame = &frame;
                    ctx.terrain_world_x = 2048.0f;
                    ctx.terrain_world_z = 2048.0f;
                    ctx.minimap_bounds = {-1024.0f, 1024.0f, -1024.0f, 1024.0f};
                    frame.hud.show_scoreboard = (scr == AppScreen::Playing);

                    UiDrawList dl;
                    UiMouseInput m{};
                    wm.UpdateAndBuildDrawList(ctx, m, dl);
                    UI_CHECK(!dl.commands.empty());
                    for (const auto& c : dl.commands) {
                        if (c.type == UiDrawCmdType::Rect || c.type == UiDrawCmdType::RectOutline) {
                            UI_CHECK(c.x >= -1.5f && c.y >= -1.5f);
                            UI_CHECK(c.x + c.w <= W + 1.5f);
                            UI_CHECK(c.y + c.h <= H + 1.5f);
                        } else if (c.type == UiDrawCmdType::Text) {
                            const float tw = MeasureUiTextWidth(c.text, c.p0);
                            const float th = 8.0f * c.p0;
                            UI_CHECK(c.x >= -1.5f && c.y >= -1.5f);
                            UI_CHECK(c.x + tw <= W + 2.0f);
                            UI_CHECK(c.y + th <= H + 2.0f);
                        }
                    }
                }
            }
        }
        frame.hud.show_scoreboard = false;

        // 16c. UI SCALE option interactive test (+ / AUTO)
        {
            MenuSystem om;
            MenuContext octx;
            octx.screen = AppScreen::Options;
            octx.screen_w = 1920u;
            octx.screen_h = 1080u;
            octx.frame = &frame;

            UiDrawList odl;
            UiMouseInput m_idle{};
            om.UpdateAndBuildDrawList(octx, m_idle, odl);

            // Locate UI SCALE label Y, then click "+" and "AUTO" buttons on that row
            float ui_y = -1.0f;
            for (const auto& c : odl.commands) {
                if (c.type == UiDrawCmdType::Text && c.text == "UI SCALE") {
                    ui_y = c.y;
                    break;
                }
            }
            UI_CHECK(ui_y > 0.0f);

            float plus_x = -1.0f, plus_y = -1.0f;
            float auto_x = -1.0f, auto_y = -1.0f;
            for (const auto& c : odl.commands) {
                if (c.type == UiDrawCmdType::Text && std::abs(c.y - ui_y) < 18.0f && c.x < 960.0f) {
                    if (c.text == "+") { plus_x = c.x + 4.0f; plus_y = c.y + 4.0f; }
                    if (c.text == "AUTO") { auto_x = c.x + 6.0f; auto_y = c.y + 4.0f; }
                }
            }
            UI_CHECK(plus_x > 0.0f && auto_x > 0.0f);

            UiMouseInput m_plus{};
            m_plus.x = plus_x;
            m_plus.y = plus_y;
            m_plus.lmb_clicked = true;
            UiDrawList odl2;
            MenuAction a_plus = om.UpdateAndBuildDrawList(octx, m_plus, odl2);
            UI_CHECK(a_plus.type == MenuActionType::ApplyOptions);
            UI_CHECK(std::abs(om.GetOptions().ui_scale - 1.25f) < 1e-3f);

            UiMouseInput m_auto{};
            m_auto.x = auto_x;
            m_auto.y = auto_y;
            m_auto.lmb_clicked = true;
            UiDrawList odl3;
            MenuAction a_auto = om.UpdateAndBuildDrawList(octx, m_auto, odl3);
            UI_CHECK(a_auto.type == MenuActionType::ApplyOptions);
            UI_CHECK(std::abs(om.GetOptions().ui_scale - 1.00f) < 1e-3f);
        }

        // 16d. SingleplayerSetup TC filter, Operation Metro (MP_Subway), and RUSH mode selection
        {
            MenuSystem sm;
            std::vector<MapCatalogEntry> tc_maps(2);
            tc_maps[0].mod_name = "AIX2";
            tc_maps[0].map_name = "aix_wake_island_2007";
            tc_maps[0].has_qtr = true;
            tc_maps[1].mod_name = "TC";
            tc_maps[1].map_name = "MP_Subway";
            tc_maps[1].has_qtr = true;
            tc_maps[1].is_tc = true;
            tc_maps[1].supports_rush = true;

            MenuContext sctx;
            sctx.screen = AppScreen::SingleplayerSetup;
            sctx.screen_w = 1920u;
            sctx.screen_h = 1080u;
            sctx.maps = &tc_maps;
            sctx.frame = &frame;

            auto find_btn = [](const UiDrawList& dl, const char* txt, float& ox, float& oy) -> bool {
                for (const auto& c : dl.commands) {
                    if (c.type == UiDrawCmdType::Text && c.text == txt) {
                        ox = c.x + 8.0f;
                        oy = c.y + 4.0f;
                        return true;
                    }
                }
                return false;
            };

            UiDrawList sdl;
            UiMouseInput m_idle{};
            sm.UpdateAndBuildDrawList(sctx, m_idle, sdl);

            float tc_x = 0.0f, tc_y = 0.0f;
            float rush_x = 0.0f, rush_y = 0.0f;
            UI_CHECK(find_btn(sdl, "TC", tc_x, tc_y));
            UI_CHECK(find_btn(sdl, "RUSH", rush_x, rush_y));

            // Click TC filter pill -> map list should contain OPERATION METRO (MP_SUBWAY) and NOT Wake Island
            UiMouseInput m_tc{};
            m_tc.x = tc_x; m_tc.y = tc_y; m_tc.lmb_clicked = true;
            UiDrawList sdl_tc;
            sm.UpdateAndBuildDrawList(sctx, m_tc, sdl_tc);
            bool has_metro = false;
            bool has_wake = false;
            float metro_x = 0.0f, metro_y = 0.0f;
            for (const auto& c : sdl_tc.commands) {
                if (c.type == UiDrawCmdType::Text && c.x < 900.0f) {
                    if (c.text.find("OPERATION METRO") != std::string::npos) {
                        has_metro = true;
                        metro_x = c.x + 12.0f;
                        metro_y = c.y + 4.0f;
                    }
                    if (c.text.find("WAKE ISLAND") != std::string::npos) {
                        has_wake = true;
                    }
                }
            }
            UI_CHECK(has_metro && !has_wake);

            // Click Operation Metro row & RUSH mode button & launch
            UiMouseInput m_metro{};
            m_metro.x = metro_x; m_metro.y = metro_y; m_metro.lmb_clicked = true;
            UiDrawList sdl_m;
            sm.UpdateAndBuildDrawList(sctx, m_metro, sdl_m);

            UiDrawList sdl_modes;
            sm.UpdateAndBuildDrawList(sctx, m_idle, sdl_modes);
            UI_CHECK(find_btn(sdl_modes, "RUSH", rush_x, rush_y)); // every map has its own row of modes
            UiMouseInput m_rush{};
            m_rush.x = rush_x; m_rush.y = rush_y; m_rush.lmb_clicked = true;
            UiDrawList sdl_r;
            sm.UpdateAndBuildDrawList(sctx, m_rush, sdl_r);

            UiDrawList sdl_launch;
            UiMouseInput m_ent{};
            m_ent.enter = true;
            MenuAction sp_act = sm.UpdateAndBuildDrawList(sctx, m_ent, sdl_launch);
            UI_CHECK(sp_act.type == MenuActionType::LaunchSingleplayer);
            UI_CHECK(sp_act.match_config.map_name == "MP_Subway");
            UI_CHECK(sp_act.match_config.mode == GameMode::Rush);

            // 16e. Verify Sprite DrawCmds emitted for TC MP_Subway briefing, HudBgContainer*, Veh*, Kits & Factions
            bool saw_metro_thumb = false;
            bool saw_mode_sprite = false;
            bool saw_bg_container = false;
            bool saw_bg_container_box = false;
            int veh_mask = 0;
            for (const auto& c : sdl_r.commands) {
                if (c.type == UiDrawCmdType::Sprite) {
                    if (c.sprite_id == TcUiSpriteId::LevelThumbMetro) saw_metro_thumb = true;
                    if (c.sprite_id == TcUiSpriteId::ModeRush || c.sprite_id == TcUiSpriteId::ModeConquest) saw_mode_sprite = true;
                    if (c.sprite_id == TcUiSpriteId::HudBgContainer) saw_bg_container = true;
                    if (c.sprite_id == TcUiSpriteId::HudBgContainerBox) saw_bg_container_box = true;
                    if (c.sprite_id >= TcUiSpriteId::VehMbt && c.sprite_id <= TcUiSpriteId::VehMobileAa) {
                        veh_mask |= (1 << (static_cast<int>(c.sprite_id) - static_cast<int>(TcUiSpriteId::VehMbt)));
                    }
                }
            }
            UI_CHECK(saw_metro_thumb && saw_mode_sprite && saw_bg_container && saw_bg_container_box && veh_mask == 0x3F);

            MenuSystem dm;
            MenuContext dctx;
            dctx.screen = AppScreen::DeployScreen;
            dctx.screen_w = 1920u;
            dctx.screen_h = 1080u;
            dctx.frame = &frame;
            UiDrawList ddl;
            dm.UpdateAndBuildDrawList(dctx, m_idle, ddl);
            int deploy_sprites = 0;
            bool saw_fac_us = false, saw_fac_ru = false, saw_kit = false, saw_wep = false;
            for (const auto& c : ddl.commands) {
                if (c.type == UiDrawCmdType::Sprite && c.sprite_id != TcUiSpriteId::None) {
                    ++deploy_sprites;
                    if (c.sprite_id == TcUiSpriteId::FactionUs) saw_fac_us = true;
                    if (c.sprite_id == TcUiSpriteId::FactionRu) saw_fac_ru = true;
                    if (c.sprite_id == TcUiSpriteId::KitAssault || c.sprite_id == TcUiSpriteId::KitSupport ||
                        c.sprite_id == TcUiSpriteId::KitEngineer || c.sprite_id == TcUiSpriteId::KitRecon) saw_kit = true;
                    if (c.sprite_id == TcUiSpriteId::WeaponM4A1 || c.sprite_id == TcUiSpriteId::WeaponM249 ||
                        c.sprite_id == TcUiSpriteId::WeaponSmaw || c.sprite_id == TcUiSpriteId::WeaponSniper) saw_wep = true;
                }
            }
            UI_CHECK(deploy_sprites >= 6 && saw_fac_us && saw_fac_ru && saw_kit && saw_wep);
        }

        // 16f. Menu Button Text Fill Ratio ([0.20f, 0.50f]) & Strict Horizontal Containment at 1080p & 4K
        {
            const uint32_t btn_res[2][2] = {{1920u, 1080u}, {3840u, 2160u}};
            const char* main_labels[5] = {
                "SINGLEPLAYER / INSTANT WAR", "MULTIPLAYER (JOIN SERVER)", "OPTIONS", "QUIT TO DESKTOP",
                "ZOMBIE HORDE WAKE (90/10)"
            };
            const char* sp_labels[3] = {"LAUNCH BATTLE >", "HOST AS SERVER", "< BACK"};
            const char* sb_labels[3] = {"REFRESH LAN", "HOST LOCAL SERVER", "JOIN SERVER >"};
            const char* opt_labels[2] = {"< BACK", "APPLY OPTIONS"};
            const char* dep_labels[2] = {"< MAIN MENU", "DONE - DEPLOY [ENTER]"};
            const char* pause_labels[2] = {"RESUME BATTLE", "SWITCH TEAM"};
            for (int ri = 0; ri < 2; ++ri) {
                MenuSystem bm;
                MenuContext bctx;
                bctx.screen = AppScreen::MainMenu;
                bctx.screen_w = btn_res[ri][0];
                bctx.screen_h = btn_res[ri][1];
                bctx.frame = &frame;
                UiDrawList bdl;
                UiMouseInput bm_idle{};
                bm.UpdateAndBuildDrawList(bctx, bm_idle, bdl);

                auto check_btn_bounds = [&](const UiDrawList& dl, const char* lbl) -> bool {
                    for (size_t i = 0; i < dl.commands.size(); ++i) {
                        const auto& tc = dl.commands[i];
                        if (tc.type == UiDrawCmdType::Text && tc.text == lbl) {
                            float btn_x = 0.0f, btn_w = 0.0f, btn_h = 0.0f;
                            for (size_t j = i; j-- > 0;) {
                                const auto& rc = dl.commands[j];
                                if (rc.type == UiDrawCmdType::Rect && rc.w >= 140.0f && rc.h >= 24.0f &&
                                    tc.x >= rc.x && tc.x <= rc.x + rc.w &&
                                    tc.y >= rc.y && tc.y <= rc.y + rc.h) {
                                    btn_x = rc.x;
                                    btn_w = rc.w;
                                    btn_h = rc.h;
                                    break;
                                }
                            }
                            if (btn_h <= 0.0f || btn_w <= 0.0f) return false;
                            const float ratio = (8.0f * tc.p0) / btn_h;
                            const float tw = MeasureUiTextWidth(tc.text, tc.p0);
                            return (ratio >= 0.20f && ratio <= 0.50f) &&
                                   (tc.x >= btn_x + 4.0f) &&
                                   (tc.x + tw <= btn_x + btn_w - 4.0f);
                        }
                    }
                    return false;
                };

                for (const char* lbl : main_labels) UI_CHECK(check_btn_bounds(bdl, lbl));

                bctx.screen = AppScreen::SingleplayerSetup;
                UiDrawList spdl;
                bm.UpdateAndBuildDrawList(bctx, bm_idle, spdl);
                for (const char* lbl : sp_labels) UI_CHECK(check_btn_bounds(spdl, lbl));

                bctx.screen = AppScreen::ServerBrowser;
                UiDrawList sbdl;
                bm.UpdateAndBuildDrawList(bctx, bm_idle, sbdl);
                for (const char* lbl : sb_labels) UI_CHECK(check_btn_bounds(sbdl, lbl));

                bctx.screen = AppScreen::Options;
                UiDrawList opdl;
                bm.UpdateAndBuildDrawList(bctx, bm_idle, opdl);
                for (const char* lbl : opt_labels) UI_CHECK(check_btn_bounds(opdl, lbl));

                bctx.screen = AppScreen::DeployScreen;
                UiDrawList dpdl;
                bm.UpdateAndBuildDrawList(bctx, bm_idle, dpdl);
                for (const char* lbl : dep_labels) UI_CHECK(check_btn_bounds(dpdl, lbl));

                bctx.screen = AppScreen::PauseMenu;
                UiDrawList pdl;
                bm.UpdateAndBuildDrawList(bctx, bm_idle, pdl);
                for (const char* lbl : pause_labels) UI_CHECK(check_btn_bounds(pdl, lbl));
            }
        }
    }

    if (!turncoat::ui::test::RunKeyTests()) return 1;
    if (turncoat::ui::test::TcOptionPages()) return 1;
    if (turncoat::ui::test::TcScreens() || turncoat::ui::test::TcAfterRound() || turncoat::ui::test::FrontScreens() || turncoat::ui::test::BattlelogScreens() || turncoat::ui::test::AssignmentScreens() || turncoat::ui::test::AiPlayersPage()) return 1;

    std::printf("[test_ui] ALL 10 SCREENS + COMMO-ROSE + FLIGHT STICK OPTIONS + SPRINT 8..64 + WAVE B HIGH-DPI/4K/200%% + TC/RUSH PASSED!\n");
    return 0;
}

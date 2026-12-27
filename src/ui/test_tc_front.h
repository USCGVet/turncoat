#pragma once

// Part of test_ui: the menu before a match, without a TC installation. What the tabs open, what START, JOIN and the others ask for,
// and that everything stays in its place at every window size.

#include "test_tc_screens.h"

#include "tc_front.h"
#include "../core/tc_hide_marks.h"
#include "../core/branding.h"

namespace turncoat::ui::test {

struct FrontRig : TcRig {
    std::vector<MapCatalogEntry> maps;
    std::vector<ServerListing> servers;

    explicit FrontRig(bool on_tc_map) {
        frame.hud.tc.active = on_tc_map;
        maps = {{"AIX2", "aix_wake_island_2007", true}, {"AIX2", "AIX_The_Longest_Name_That_Anybody_Has_Ever_Given_To_A_Map", false}, {"tc2", "Strike_at_Karkand", true},
                {"TC", "MP_Subway", true, 64, true}, {"TC", "XP2_Skybar", true, 64, true}};
        for (int i = 0; i < 24; ++i) maps.push_back({"tc2", "Map_No_" + std::to_string(i), false});
        ctx.maps = &maps;
        ctx.servers = &servers;
        MatchConfig m;
        m.mod_name = "TC";
        m.map_name = "MP_Subway";
        m.bot_count = 1000u;
        menu.SetMatchConfig(m);
        Go(AppScreen::MainMenu);
        Idle();
    }
    const TcUiCmd* Text(const std::string& text) const {
        for (const TcUiCmd& c : dl.tc) if (c.type == TcUiCmdType::Text && c.text == text) return &c;
        return nullptr;
    }
    // The first thing that is called so, wherever its text begins
    MenuAction Press(const std::string& text, float beside = 0.0f) {
        const TcUiCmd* const c = Text(text);
        if (!c) {
            std::fprintf(stderr, "[test_ui] '%s' is not on the screen\n", text.c_str());
            return {};
        }
        const float w = static_cast<float>(ctx.screen_w), h = static_cast<float>(ctx.screen_h), s = std::min(w / 1280.0f, h / 720.0f);
        const float x = (c->x - (w - 1280.0f * s) * 0.5f) / s + (c->p0 == 0.0f ? 4.0f : c->p0 == 1.0f ? 0.0f : -4.0f);
        const MenuAction a = Click(x + beside, (c->y - (h - 720.0f * s) * 0.5f) / s - 4.0f);
        Idle();
        return a;
    }
    MenuAction Arrow(int x, int y) {
        UiMouseInput in = Mouse(-50.0f, -50.0f);
        in.step_x = x;
        in.step_y = y;
        const MenuAction a = Step(in);
        Idle();
        return a;
    }
    MenuAction Tab(int step) {
        UiMouseInput in = Mouse(-50.0f, -50.0f);
        in.tab = step;
        const MenuAction a = Step(in);
        Idle();
        return a;
    }
    const MatchConfig& match() const { return menu.GetMatchConfig(); }
};

inline ServerListing Server(const char* name, const char* mod, const char* map, uint16_t people, uint32_t bots, float ping, uint16_t port) {
    ServerListing s;
    s.host_ip = "192.168.0.7";
    s.port = port;
    s.server_name = name;
    s.mod_name = mod;
    s.map_name = map;
    s.human_count = people;
    s.bot_count = bots;
    s.ping_ms = ping;
    return s;
}

// No name may be wider than its place. Every letter counts 0.56 of its size here.
inline int CheckWidths(const FrontRig& r, float from, float to, float top, float bottom, const char* what) {
    const float w = static_cast<float>(r.ctx.screen_w), h = static_cast<float>(r.ctx.screen_h), s = std::min(w / 1280.0f, h / 720.0f);
    for (const TcUiCmd& c : r.dl.tc) {
        if (c.type != TcUiCmdType::Text || c.p0 != 0.0f) continue;
        const float x = (c.x - (w - 1280.0f * s) * 0.5f) / s, y = (c.y - (h - 720.0f * s) * 0.5f) / s;
        if (x < from || x > to || y < top || y > bottom) continue;
        const float wide = static_cast<float>(c.text.size()) * c.style.size / s * 0.56f, room = c.w > 0.0f ? std::min(wide, c.w / s) : wide;
        if (x + room <= to + 1.0f) continue;
        std::fprintf(stderr, "[test_ui] FAILED: %s: '%s' from %.0f is %.0f wide, there is room to %.0f\n", what, c.text.c_str(), x, wide, to);
        return 1;
    }
    return 0;
}

inline int FrontLayouts() {
    struct Size { uint32_t w, h; };
    for (const Size z : {Size{1280u, 720u}, Size{1920u, 1080u}, Size{2560u, 1440u}, Size{3840u, 2160u}, Size{3440u, 1440u}, Size{1024u, 768u}}) {
        for (const bool on_tc : {true, false}) {
            FrontRig r(on_tc);
            r.Size(z.w, z.h);
            r.Idle();
            TC_CHECK(r.dl.commands.empty() && r.dl.show_cursor && !r.dl.draw_ingame_hud && !r.menu.ShowsTcScreens());
            TC_CHECK(r.Shows(TURNCOAT_PRODUCT_NAME_UPPER) && r.Shows("MAIN / PLAY /") && r.Shows(TURNCOAT_DISCLAIMER));
            if (CheckLayout(r, "play") || CheckWidths(r, 96.0f, 760.0f, 176.0f, 620.0f, "maps")) return 1;
            r.Press("ALL SETTINGS");
            TC_CHECK(r.Shows("ONLY SQUAD LEADER SPAWN") && r.Shows("BACK") && !r.Shows("QUICK START"));
            if (CheckLayout(r, "server settings") || CheckWidths(r, 96.0f, 550.0f, 130.0f, 630.0f, "names of the settings")) return 1;
            r.Key(0, false, true);
            r.Idle();
            TC_CHECK(r.Shows("OPERATION METRO") && r.Shows("MAIN / PLAY /"));
            r.Press("AIX2");
            const std::string longest = r.Beginning("AIX THE LONGEST");
            TC_CHECK(longest.size() > 18u && longest.ends_with("...") && !r.Shows("STRIKE AT KARKAND"));
            r.Press(longest.c_str());
            if (CheckLayout(r, "a long name") || CheckWidths(r, 769.0f, 1184.0f, 176.0f, 620.0f, "match")) return 1;
            for (const char* tab : {"SERVERS", "MY SOLDIER", "BATTLELOG", "AI PLAYERS", "OPTIONS", "QUIT", "PLAY"}) {
                r.Press(tab);
                TC_CHECK(r.Shows((std::string("MAIN / ") + tab + " /").c_str()) && r.dl.commands.empty());
                if (CheckLayout(r, tab)) return 1;
            }
            r.Press("SERVERS");
            TC_CHECK(r.Shows("LOOKING FOR SERVERS"));
            for (int i = 0; i < 6; ++i) r.Idle();
            TC_CHECK(r.Shows("NO SERVER FOUND") && r.Shows("0 SERVERS"));
            for (int i = 0; i < 40; ++i) {
                r.servers.push_back(Server("The server with the longest name in the whole network, and it goes on and on", "AIX2", r.maps[1].map_name.c_str(), 64, 10000u, 999.0f, static_cast<uint16_t>(100 + i)));
                r.servers.back().mode = GameMode::ZombieHorde;
            }
            r.ctx.status_banner = "A message that is much longer than the room it has at the upper right of all these pages and must not run into the title";
            r.Idle();
            TC_CHECK(r.Shows("40 SERVERS"));
            if (CheckLayout(r, "servers") || CheckWidths(r, 96.0f, 396.0f, 212.0f, 600.0f, "server names") || CheckWidths(r, 398.0f, 608.0f, 212.0f, 600.0f, "server maps") ||
                CheckWidths(r, 610.0f, 770.0f, 212.0f, 600.0f, "server modes") || CheckWidths(r, 772.0f, 898.0f, 212.0f, 600.0f, "server presets") || CheckWidths(r, 900.0f, 1098.0f, 212.0f, 600.0f, "players") || !r.Shows("64/64  +10,000 BOTS")) return 1;
            r.Press("MY SOLDIER");
            for (int i = 0; i < 10; ++i) {
                r.Arrow(0, 1);
                if (CheckLayout(r, "kits before a match")) return 1;
            }
            r.Press("DOG TAGS");
            if (CheckLayout(r, "dog tags before a match")) return 1;
            r.Press("AWARDS");
            if (CheckLayout(r, "awards")) return 1;
            r.Press("ASSIGNMENTS");
            TC_CHECK(r.Shows("NOTHING TO SEE HERE"));              // nobody's career; test_tc_assignments.h has one
            if (CheckLayout(r, "no assignments")) return 1;
        }
    }
    return 0;
}

inline int FrontPlay() {
    // What was played last is chosen, and START is one click away
    FrontRig r(true);
    TC_CHECK(r.Shows("OPERATION METRO") && r.Shows("1,000 BOTS") && r.Shows("CONQUEST"));
    MenuAction a = r.Press("START");
    TC_CHECK(a.type == MenuActionType::LaunchSingleplayer && a.match_config.map_name == "MP_Subway" && a.match_config.bot_count == 1000u && a.ui_sound == 2u);
    TC_CHECK(r.Key(0, true).type == MenuActionType::LaunchSingleplayer);

    // Both halves of a line, and only what the map has
    for (const char* mode : {"RUSH", "SQUAD RUSH", "TEAM DEATHMATCH", "SQUAD DEATHMATCH"}) {
        r.Press("GAME MODE", 300.0f);
        TC_CHECK(r.Text(mode));
    }
    // Four squads of the same size: instead of the sides one chooses one's own
    TC_CHECK(!r.Shows("SIDES") && r.Shows("YOUR SQUAD") && r.Text("ALPHA"));
    for (const char* squad : {"BRAVO", "CHARLIE", "DELTA", "ALPHA"}) {
        r.Press("YOUR SQUAD", 300.0f);
        TC_CHECK(r.Text(squad));
    }
    r.Press("YOUR SQUAD", 150.0f);
    a = r.Press("START");
    TC_CHECK(a.match_config.mode == GameMode::SquadDeathmatch && r.menu.GetDeploySelection().team == 4u);
    r.Press("GAME MODE", 300.0f);
    TC_CHECK(r.menu.GetDeploySelection().team == 2u && r.Shows("SIDES")); // two sides again
    TC_CHECK(r.match().mode == GameMode::ZombieHorde && r.match().team1_ratio_pct == 10u);
    r.Press("GAME MODE", 150.0f);
    r.Press("GAME MODE", 150.0f);
    TC_CHECK(r.match().mode == GameMode::TeamDeathmatch && r.match().team1_ratio_pct == 50u);
    r.Press("ZIBA TOWER");
    a = r.Press("START");
    TC_CHECK(a.match_config.map_name == "XP2_Skybar" && a.match_config.mode == GameMode::TeamDeathmatch);
    r.Press("GAME MODE", 300.0f);
    TC_CHECK(r.match().mode == GameMode::SquadDeathmatch);
    r.Press("GAME MODE", 300.0f);
    TC_CHECK(r.match().mode == GameMode::GunMaster);
    r.Press("GAME MODE", 300.0f);
    TC_CHECK(r.match().mode == GameMode::Domination); // Conquest as Close Quarters has it
    r.Press("GAME MODE", 300.0f);
    TC_CHECK(r.match().mode == GameMode::TeamDeathmatch);
    r.Press("STRIKE AT KARKAND");
    TC_CHECK(r.match().mod_name == "tc2" && r.match().map_name == "Strike_at_Karkand" && r.match().mode == GameMode::Conquest && !r.Shows("THE MATCH"));
    r.Press("GAME MODE", 300.0f);
    r.Press("GAME MODE", 300.0f);
    TC_CHECK(r.match().mode == GameMode::Coop && r.Shows("CO-OP"));
    r.Press("GAME MODE", 300.0f);
    a = r.Press("START");
    TC_CHECK(a.match_config.mode == GameMode::ZombieHorde && a.match_config.team1_ratio_pct == 10u);

    // Numbers: from one that is not in the list to its neighbours
    r.Press("SOLDIERS", 300.0f);
    r.Press("SOLDIERS", 300.0f);
    r.Press("SOLDIERS", 300.0f);
    TC_CHECK(r.match().bot_count == 10000u && r.Shows("10,000 BOTS"));
    MatchConfig odd = r.match();
    odd.bot_count = 300u;
    odd.team1_ratio_pct = 60u;
    r.menu.SetMatchConfig(odd);
    r.Idle();
    TC_CHECK(r.Shows("300 BOTS"));
    r.Press("SOLDIERS", 150.0f);
    r.Press("SIDES", 300.0f);
    TC_CHECK(r.match().bot_count == 250u && r.match().team1_ratio_pct == 75u);
    r.menu.SetMatchConfig(odd);
    r.Idle();
    r.Press("SOLDIERS", 300.0f);
    TC_CHECK(r.match().bot_count == 1000u);
    odd.bot_count = 10000u;
    r.menu.SetMatchConfig(odd);
    r.Idle();
    r.Press("OPERATION METRO");
    TC_CHECK(r.match().bot_count == 2000u && r.Shows("AS ON THE MAP"));

    // The weather goes round both ways
    std::vector<std::string> seen;
    for (int i = 0; i < static_cast<int>(WeatherPreset::Count) + 1; ++i) {
        seen.push_back(MatchWeatherName(r.match()));
        r.Press("WEATHER", 300.0f);
    }
    TC_CHECK(seen.front() == MatchWeatherName(r.match()));
    for (size_t i = seen.size(); i-- > 0u;) {
        r.Press("WEATHER", 150.0f);
        TC_CHECK(seen[i] == MatchWeatherName(r.match()));
    }
    a = r.Press("THE MATCH", 300.0f);
    TC_CHECK(a.type == MenuActionType::ApplyOptions && !a.options.match_waits && r.Shows("STARTS WITHOUT ME"));

    // With the arrow keys: over the maps, to the right of them into the match, and back
    for (int i = 0; i < 8 && r.match().mode != GameMode::Rush; ++i) r.Press("GAME MODE", 300.0f);
    r.Arrow(1, 0);
    TC_CHECK(r.match().map_name == "XP2_Skybar" && r.match().mode == GameMode::Domination);
    r.Arrow(-1, 0);
    TC_CHECK(r.match().map_name == "MP_Subway" && r.match().mode == GameMode::Rush); // the only mode of a map is nobody's choice
    r.Arrow(0, 1);
    TC_CHECK(r.match().map_name != "MP_Subway" && r.match().map_name != "XP2_Skybar");   // the first map of the second row
    r.Arrow(0, -1);
    TC_CHECK(r.match().map_name == "MP_Subway");
    for (int i = 0; i < 3; ++i) r.Arrow(1, 0);
    const std::string last = r.match().map_name;
    r.Arrow(1, 0);
    TC_CHECK(r.match().map_name == last);
    r.Arrow(0, 1);
    const uint32_t bots = r.match().bot_count;
    r.Arrow(1, 0);
    TC_CHECK(r.match().bot_count != bots && r.match().map_name == last);
    r.Arrow(0, -1);
    r.Arrow(0, -1);
    r.Arrow(-1, 0);
    TC_CHECK(r.match().map_name != last);

    // A chosen map is always in sight, also in a long list
    r.Press("TC2");
    TC_CHECK(!r.Shows("MAP NO 20"));
    for (int i = 0; i < 6; ++i) r.Arrow(0, 1);
    TC_CHECK(r.match().map_name.rfind("Map_No_", 0) == 0 && r.Text("MAP NO " + r.match().map_name.substr(7)));

    a = r.Press("HOST AS SERVER");
    TC_CHECK(a.type == MenuActionType::HostDedicatedServer && a.auto_join_hosted && a.match_config.map_name == r.match().map_name);
    a = r.Press("HORDE ON WAKE ISLAND");
    TC_CHECK(a.type == MenuActionType::LaunchSingleplayer && a.match_config.mode == GameMode::ZombieHorde && a.match_config.bot_count == 4000u && a.match_config.team1_ratio_pct == 10u);

    // Neither a map of this kind nor any at all
    FrontRig few(false);
    few.maps = {{"tc2", "Dalian_Plant", true}};
    few.Idle();
    TC_CHECK(!few.Shows("ALL MAPS") && !few.Shows("QUICK START") && few.match().map_name == "Dalian_Plant");
    few.maps.clear();
    few.Idle();
    TC_CHECK(few.Shows("NO MAPS FOUND"));
    return CheckLayout(few, "no maps");
}

inline int FrontServers() {
    FrontRig r(false);
    r.servers = {Server("Bravo", "tc2", "Strike_at_Karkand", 3, 1000u, 80.0f, 17567), Server("alpha", "TC", "XP2_Skybar", 12, 0u, 20.0f, 17568), Server("Charlie", "AIX2", "aix_wake_island_2007", 0, 4000u, 140.0f, 17569)};
    r.Press("SERVERS");
    TC_CHECK(r.menu.GetScreen() == AppScreen::ServerBrowser);     // the servers are called only on that screen
    const auto order = [&](const char* a, const char* b, const char* c) { return r.Text(a) && r.Text(b) && r.Text(c) && r.Text(a)->y < r.Text(b)->y && r.Text(b)->y < r.Text(c)->y; };
    TC_CHECK(order("alpha", "Bravo", "Charlie") && r.Shows("3/64  +1,000 BOTS") && r.Shows("12/64"));
    r.Press("PING");
    TC_CHECK(order("Charlie", "Bravo", "alpha"));
    r.Press("NAME");
    TC_CHECK(order("alpha", "Bravo", "Charlie"));
    r.Press("MAP");
    TC_CHECK(order("Charlie", "Bravo", "alpha"));                 // Aix Wake, Strike, Ziba
    r.Press("PLAYERS");
    TC_CHECK(order("alpha", "Bravo", "Charlie"));

    // The chosen one stays chosen when the list turns round, and its address can be read
    r.Press("Bravo");
    TC_CHECK(r.Shows("192.168.0.7:17567"));
    r.Press("PLAYERS");
    MenuAction a = r.Press("JOIN");
    TC_CHECK(a.type == MenuActionType::JoinServer && a.target_ip == "192.168.0.7" && a.target_port == 17567u);
    r.Go(AppScreen::Loading);
    r.Go(AppScreen::ServerBrowser);
    r.Idle();
    r.Arrow(0, -1);
    TC_CHECK(r.Key(0, true).target_port == 17569u);               // the arrow keys and ENTER do it as well

    // Two quick clicks
    r.Press("alpha");
    r.ctx.time_sec -= 0.9f;
    TC_CHECK(r.Press("alpha").target_port == 17568u);

    // Somebody else's address, typed. The letters Q and E belong to it, and ENTER joins.
    r.Press("192.168.0.7:17568");
    for (int i = 0; i < 30; ++i) {
        UiMouseInput back = r.Mouse(-50.0f, -50.0f);
        back.backspace = true;
        r.Step(back);
    }
    for (const char c : std::string("qe-server.lan:/ 4711")) r.Key(c);
    TC_CHECK(r.menu.GetScreen() == AppScreen::ServerBrowser);
    a = r.Key(0, true);
    TC_CHECK(a.type == MenuActionType::JoinServer && a.target_ip == "qe-server.lan" && a.target_port == 4711u);
    r.Key(0, false, true);                                         // the first ESC ends the typing, the second one leaves the page
    TC_CHECK(r.menu.GetScreen() == AppScreen::ServerBrowser);
    r.Key(0, false, true);
    TC_CHECK(r.menu.GetScreen() == AppScreen::MainMenu);
    r.Idle();
    TC_CHECK(r.Shows("MAIN / PLAY /"));
    r.Press("SERVERS");
    TC_CHECK(r.Press("REFRESH").type == MenuActionType::RefreshServers);
    a = r.Press("HOST A SERVER");
    TC_CHECK(a.type == MenuActionType::HostDedicatedServer && a.match_config.map_name == "MP_Subway");
    return 0;
}

// What a TC server is set to: a line beside the mode, a page with every setting, and those of others to read
inline int FrontRules() {
    FrontRig r(true);
    const auto preset = [&] { return PresetOf(r.match().tc_server); };
    TC_CHECK(r.Shows("PRESET") && r.Shows("NORMAL") && preset() == TcPreset::Normal);
    for (const TcPreset next : {TcPreset::Hardcore, TcPreset::InfantryOnly, TcPreset::Normal}) {
        r.Press("PRESET", 300.0f);
        TC_CHECK(preset() == next && r.Text(TcPresetName(next)));
    }
    r.Press("PRESET", 150.0f);
    r.Press("PRESET", 150.0f);
    TC_CHECK(preset() == TcPreset::Hardcore && r.Shows("HARDCORE"));

    // Every setting. One of them changed makes it CUSTOM, and that is kept while the player looks at the presets
    r.Press("ALL SETTINGS");
    TC_CHECK(r.Shows("60 %") && r.match().tc_server.On(TcRule::FriendlyFire));
    r.Press("KILL CAM", 600.0f);
    r.Press("PLAYER HEALTH IN %", 1000.0f);
    r.Press("PLAYER HEALTH IN %", 1000.0f);
    TC_CHECK(preset() == TcPreset::Custom && r.match().tc_server.On(TcRule::KillCam) && r.match().tc_server.Of(TcRule::Health) == 80);
    const TcServerRules own = r.match().tc_server;
    r.Press("NORMAL");
    TC_CHECK(preset() == TcPreset::Normal && r.Shows("100 %"));
    r.Press("CUSTOM");
    TC_CHECK(r.match().tc_server == own);
    r.Press("HARDCORE");
    r.Press("PLAYER HEALTH IN %", 600.0f);
    r.Press("PLAYER HEALTH IN %", 1000.0f);
    TC_CHECK(preset() == TcPreset::Hardcore);                    // back at what it was
    r.Press(assets::TcUiText(InfoOf(TcRule::KickTeamKills).text_id, InfoOf(TcRule::KickTeamKills).name), 1000.0f);
    TC_CHECK(preset() == TcPreset::Hardcore && r.match().tc_server.Of(TcRule::KickTeamKills) == 1); // no part of a preset
    for (int i = 0; i < 40; ++i) r.Press("PLAYER HEALTH IN %", 600.0f);
    TC_CHECK(r.match().tc_server.Of(TcRule::Health) == 10);

    // The arrow keys: from the preset down to the first setting, and START works here as well
    r.Arrow(0, 1);
    r.Arrow(1, 0);
    const TcPreset stepped = preset();
    r.Press("NORMAL");
    r.Arrow(0, 1);
    r.Arrow(1, 0);
    TC_CHECK(stepped != TcPreset::Hardcore && r.match().tc_server.On(TcRule::FriendlyFire) && preset() == TcPreset::Custom);
    MenuAction a = r.Key(0, true);
    TC_CHECK(a.type == MenuActionType::LaunchSingleplayer && a.match_config.tc_server == r.match().tc_server);
    r.Key(0, false, true);
    r.Idle();
    TC_CHECK(r.Shows("QUICK START") && r.menu.GetScreen() == AppScreen::MainMenu);
    r.Press("STRIKE AT KARKAND");
    TC_CHECK(!r.Shows("PRESET") && !r.Shows("ALL SETTINGS"));     // the other game has none of that

    // Servers: the preset in the list, the settings of the chosen one to read and not to change
    r.servers = {Server("Soft", "TC", "MP_Subway", 1, 64u, 20.0f, 17567), Server("Hard", "TC", "MP_Subway", 1, 64u, 30.0f, 17568), Server("Old", "tc2", "Strike_at_Karkand", 1, 64u, 40.0f, 17569)};
    r.servers[1].tc_server.Take(TcPreset::Hardcore);
    r.Press("SERVERS");
    TC_CHECK(r.Shows("NORMAL") && r.Shows("HARDCORE"));
    r.Press("SERVER SETTINGS");
    TC_CHECK(!r.Shows("FRIENDLY FIRE"));                          // of whom?
    r.Press("Old");
    r.Press("SERVER SETTINGS");
    TC_CHECK(!r.Shows("FRIENDLY FIRE"));
    r.Press("Hard");
    r.Press("SERVER SETTINGS");
    const TcServerRules mine = r.match().tc_server;
    TC_CHECK(r.Shows("FRIENDLY FIRE") && r.Shows("60 %"));
    r.Press("FRIENDLY FIRE", 600.0f);
    r.Press("NORMAL");
    TC_CHECK(r.servers[1].tc_server == TcServerRules(TcPreset::Hardcore) && r.match().tc_server == mine && r.Shows("60 %"));
    if (CheckLayout(r, "settings of a server")) return 1;
    a = r.Press("JOIN");
    TC_CHECK(a.type == MenuActionType::JoinServer && a.target_port == 17568u);
    r.Go(AppScreen::ServerBrowser);
    r.Idle();
    r.Press("Hard");
    r.Press("SERVER SETTINGS");
    r.servers.clear();                                             // it has gone while the player reads
    r.Idle();
    TC_CHECK(!r.Shows("FRIENDLY FIRE") && r.menu.GetScreen() == AppScreen::ServerBrowser);

    // In the game menu
    TcRig game;
    game.frame.hud.tc.server.Take(TcPreset::Hardcore);
    game.Go(AppScreen::PauseMenu);
    game.Idle();
    float x = 0.0f, y = 0.0f;
    TC_CHECK(game.Shows("HARDCORE") && game.Find("ALL SETTINGS", x, y));
    if (CheckLayout(game, "game menu of a hardcore server")) return 1;
    game.Click(x, y);
    game.Idle();
    TC_CHECK(game.Shows("SERVER SETTINGS") && game.Shows("FRIENDLY FIRE") && !game.Shows("OBJECTIVES"));
    if (CheckLayout(game, "settings in the game menu")) return 1;
    TC_CHECK(game.Key(0, false, true).type == MenuActionType::None); // [ESC] closes the page and not the menu
    game.Idle();
    TC_CHECK(game.Shows("OBJECTIVES"));

    // What a server hides
    RenderFrameData f;
    f.camera_fwd = {0.0f, 0.0f, 1.0f};
    const auto mark = [&](float px, float pz, bool enemy) {
        WorldIffMarker m;
        m.world_pos = {px, 0.8f, pz};
        m.is_enemy = enemy;
        f.world_markers.push_back(m);
    };
    mark(0.0f, 20.0f, true);
    mark(0.0f, 10.0f, false);                                      // looks this one in the face
    mark(3.0f, 10.0f, false);
    mark(0.0f, 20.0f, false);                                      // too far off to tell
    f.soldier_iff_flags = {0x0Au, 0x04u, 0x01u, 0x20u, 0x21u, 0x02u}; // the last one: a comrade who needs a medic
    f.hud.player_team = 1u;
    for (const uint32_t team : {2u, 2u, 1u, 1u, 1u, 1u}) {
        SoldierInstance who{};
        who.team_and_flags = team;
        f.soldiers.push_back(who);
    }
    const RenderFrameData all = f;
    HideTcMarks(f);
    TC_CHECK(f.world_markers.size() == 4u && f.soldier_iff_flags == all.soldier_iff_flags);
    f.hud.tc.server.Take(TcPreset::Hardcore);
    HideTcMarks(f);
    TC_CHECK(f.world_markers.size() == 1u && !f.world_markers[0].is_enemy && f.world_markers[0].world_pos.z == 10.0f && f.world_markers[0].world_pos.x == 0.0f);
    TC_CHECK((f.soldier_iff_flags == std::vector<uint8_t>{0x0Au, 0x04u, 0x01u, 0x00u, 0x21u, 0x02u})); // spotted ones stay on the map, the spy is known to the squad only
    f.hud.tc.server.Set(TcRule::MinimapSpotting, 0);
    HideTcMarks(f);
    TC_CHECK(f.soldier_iff_flags[0] == 0x00u && f.soldier_iff_flags[1] == 0x04u && f.soldier_iff_flags[5] == 0x02u);
    return 0;
}

inline int FrontSoldier() {
    for (const bool on_tc : {true, false}) {
        FrontRig r(on_tc);
        r.menu.SetTcRules(on_tc);
        r.Press("MY SOLDIER");
        const auto gun = [&](KitId kit) { return r.loadout().tc_kits[static_cast<size_t>(kit)].primary_weapon_id; };
        const uint16_t before = gun(KitId::Assault);
        MenuAction a = r.Arrow(1, 0);
        TC_CHECK(a.type == MenuActionType::SaveLoadout && gun(KitId::Assault) != before && a.deploy_request.loadout.tc_kits[0].primary_weapon_id == gun(KitId::Assault));
        TC_CHECK(r.loadout().tc_rules == on_tc && r.menu.GetDeploySelection().team == 1u);
        TC_CHECK(r.Idle().type == MenuActionType::None);
        r.Press("RU");
        r.Key('4');
        r.Idle();
        TC_CHECK(r.menu.GetDeploySelection().kit == KitId::Sniper && r.menu.GetDeploySelection().team == 1u);  // it only dresses the other side
        const auto look = [&] { return r.loadout().tc_kits[static_cast<size_t>(KitId::Sniper)]; };
        for (int i = 0; i < 8; ++i) r.Arrow(0, 1);                 // to the knife ...
        TC_CHECK(look().knife == 0u && r.Arrow(1, 0).type == MenuActionType::SaveLoadout && look().knife == static_cast<uint8_t>(TcKnife::Acb90) && r.Shows("ACB-90"));
        for (int i = 0; i < 2; ++i) r.Arrow(0, 1);                 // ... and to the uniform
        const int camo = TcItemInUse(TcSlot::Camo, TcSoldierClass::Recon, 2u, r.loadout());
        a = r.Arrow(1, 0);
        TC_CHECK(a.type == MenuActionType::SaveLoadout && TcItemInUse(TcSlot::Camo, TcSoldierClass::Recon, 2u, r.loadout()) != camo);
        TC_CHECK(r.Press("RESET CLASS").type == MenuActionType::SaveLoadout && look().primary_weapon_id == DefaultTcLoadout(KitId::Sniper).primary_weapon_id);
        r.Press("DOG TAGS");
        TC_CHECK(r.Shows("DOG TAGS TAKEN"));
        r.Press("AWARDS");
        TC_CHECK(r.Shows("NOTHING TO SEE HERE"));                 // nobody's career

        // Whoever is somebody sees it on every map
        TcRules rules;
        rules.career.ranks = {{"", "", 1000, {}}, {"", "", 8000, {}}};
        for (int i = 0; i < 30; ++i) {
            TcAward w;
            w.code = "r" + std::to_string(i);
            w.name = "RIBBON " + std::to_string(i);
            w.group = i < 20 ? TcAwardGroup::Ribbon : TcAwardGroup::Medal;
            w.possible = i != 5;
            rules.awards.awards.push_back(w);
        }
        sim::TcCareer career;
        career.Read("402300\nwon r1 12\nwon r21 1\n");
        career.Use(&rules);
        TcUseCareer(&career);
        r.Idle();
        const bool told = r.Shows("402,300 POINTS") && r.Shows("x12") && r.Shows("RIBBONS   1 OF 19") && r.Shows("MEDALS   1 OF 10") && !r.Shows("RIBBON 5");
        const int bad = CheckLayout(r, "awards of a career");
        TcUseCareer(nullptr);
        TC_CHECK(told && !bad);
    }
    return 0;
}

inline int FrontTabs() {
    FrontRig r(false);
    // TAB, Q and E go round, and nobody leaves the game by accident
    for (const char* page : {"SERVERS", "MY SOLDIER", "BATTLELOG", "AI PLAYERS", "OPTIONS", "QUIT", "PLAY"}) {
        TC_CHECK(r.Tab(1).type != MenuActionType::QuitApp && r.Shows((std::string("MAIN / ") + page + " /").c_str()));
    }
    r.Key('q');
    r.Idle();
    TC_CHECK(r.Shows("BACK TO WINDOWS?") && r.Press("STAY").type == MenuActionType::None && r.Shows("MAIN / PLAY /"));
    r.Tab(-1);
    TC_CHECK(r.Key(0, true).type == MenuActionType::QuitApp);
    r.Key('E');
    r.Idle();
    TC_CHECK(r.Shows("MAIN / PLAY /") && r.Key(0, false, true).type == MenuActionType::None);

    // The options say it at once, and a name may have a Q in it
    r.Press("OPTIONS");
    TC_CHECK(r.menu.GetScreen() == AppScreen::Options);
    MenuAction a = r.Press("IT STARTS WITHOUT ME");
    TC_CHECK(a.type == MenuActionType::ApplyOptions && !a.options.match_waits);
    r.Press("VIDEO");
    r.Arrow(0, 1);
    r.Arrow(0, 1);
    UiMouseInput right = r.Mouse(-50.0f, -50.0f);                  // the second line is the window, the second last before RESET how far one sees
    right.step_x = 1;
    a = r.Step(right);
    TC_CHECK(a.type == MenuActionType::ApplyOptions && a.options.fullscreen);
    for (int k = 0; k < 40; ++k) r.Arrow(0, 1);
    r.Arrow(0, -1);
    r.Arrow(0, -1);
    a = r.Step(right);
    TC_CHECK(a.type == MenuActionType::ApplyOptions && a.options.view_distance > OptionsState{}.view_distance + 100.0f);
    r.Press("GAMEPLAY");
    r.Press(OptionsState{}.player_name);
    r.Key('Q');
    TC_CHECK(r.menu.GetScreen() == AppScreen::Options);
    a = r.Press("PLAY");                                           // a click elsewhere takes the name, whatever it hits
    TC_CHECK(a.type == MenuActionType::ApplyOptions && a.options.player_name == OptionsState{}.player_name + "Q" && r.Shows("MAIN / PLAY /"));

    // What a page of the game menu left behind does not matter here
    r.Go(AppScreen::PauseMenu);
    r.frame.hud.tc.active = true;
    r.Idle();
    r.Click(200.0f, 382.0f);
    r.Idle();
    TC_CHECK(r.menu.GetScreen() == AppScreen::Options && r.menu.ShowsTcScreens() && r.Shows("BACK"));
    r.Go(AppScreen::MainMenu);
    r.Idle();
    r.Press("OPTIONS");
    TC_CHECK(r.Shows("MAIN / OPTIONS /") && r.Text("BACK") && r.Text("BACK")->style.size < 14.0f);   // what [ESC] does, not the button

    // From a match back to PLAY, and there after a map that could not be loaded
    r.Go(AppScreen::DeployScreen);
    r.Idle();
    r.Go(AppScreen::MainMenu);
    r.Idle();
    TC_CHECK(r.Shows("MAIN / PLAY /"));
    r.Press("MY SOLDIER");
    r.Go(AppScreen::SingleplayerSetup);
    r.ctx.status_banner = "FAILED TO LOAD Strike_at_Karkand";
    r.Idle();
    TC_CHECK(r.Shows("MAIN / PLAY /") && r.Shows("FAILED TO LOAD STRIKE_AT_KARKAND"));
    r.Tab(1);
    TC_CHECK(!r.Shows("FAILED TO LOAD STRIKE_AT_KARKAND"));       // it has been read
    r.Go(AppScreen::SingleplayerSetup);
    r.Idle();
    TC_CHECK(r.Shows("FAILED TO LOAD STRIKE_AT_KARKAND"));        // the same once more

    // Another page, the mouse or a key on something new, something chosen
    FrontRig s(true);
    TC_CHECK(s.Idle().ui_sound == 0u);
    UiMouseInput key = s.Mouse(-50.0f, -50.0f);
    key.step_x = 1;
    TC_CHECK(s.Step(key).ui_sound == 1u && s.Press("SERVERS").ui_sound == 3u && s.Idle().ui_sound == 0u);
    return 0;
}

inline int FrontScreens() {
    TcMenu::DrawWithoutAssets(true);
    const int failed = FrontLayouts() || FrontPlay() || FrontRules() || FrontServers() || FrontSoldier() || FrontTabs();
    TcMenu::DrawWithoutAssets(false);
    if (!failed) std::printf("[test_ui] The menu before a match: layouts at 6 window sizes, play, server settings, servers, soldier, options, quit OK\n");
    return failed;
}

} // namespace turncoat::ui::test

#include "../ai/ai_table.h"
#include "../assets/tc_arsenal_models.h"
#include "../assets/tc_turncoat_loader.h"
#include "../assets/tc_rules_loader.h"
#include "../assets/game_folders.h"
#include "../core/engine_interfaces.h"
#include "../core/holiday.h"
#include "../core/user_paths.h"
#include "server_people.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace turncoat;

std::atomic<bool> g_running{true};

BOOL WINAPI ConsoleCtrlHandler(DWORD ctrl_type) {
    if (ctrl_type == CTRL_C_EVENT || ctrl_type == CTRL_BREAK_EVENT || ctrl_type == CTRL_CLOSE_EVENT) {
        g_running.store(false, std::memory_order_release);
        return TRUE;
    }
    return FALSE;
}

std::string ToLower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

GameMode ParseGameMode(const std::string& s) {
    GameMode m = GameMode::Conquest;
    GameModeFromText(s, m);
    return m;
}

WeatherPreset ParseWeatherPreset(const std::string& s) {
    const std::string low = ToLower(s);
    if (low == "sunset" || low == "golden" || low == "1") return WeatherPreset::GoldenSunset;
    if (low == "storm" || low == "overcast" || low == "2") return WeatherPreset::OvercastStorm;
    if (low == "night" || low == "nvg" || low == "3") return WeatherPreset::NightNvgOps;
    return WeatherPreset::TropicalNoon;
}

struct MapRotationEntry {
    std::string mod_name;
    std::string map_name;
};

struct ServerCliOptions {
    std::string game_root, tc_root; // empty: looked for
    MatchConfig match;
    TcHouseRules rules;
    TcRuleArgs tc_rules;
    GameMode asked_mode = GameMode::Conquest; // match.mode is another one on maps that do not have it
    uint16_t discover_port = net::kDefaultDiscoveryPort;
    uint32_t tick_hz = 60;
    double duration_sec = 0.0; // 0 = run until Ctrl+C
    double end_round_sec = 0.0; // 0 = the round ends by itself
    bool stand = false;
    Vec3 stand_at{};
    float stand_deg = 0.0f;
    std::string holiday; // off, auto or on
    bool ratio_explicit = false;
    bool map_explicit = false;
    bool mod_explicit = false;
    bool loopback_only = false;
    ai::Door::Settings ai_door{ 0u }; // port 0: nobody
    bool ai_waits = false;
    bool ai_commander = false;
    std::string ai_notes;    // empty: where the game keeps them
    std::vector<std::string> map_list_raw;
    std::vector<MapRotationEntry> map_list;
};

void PrintUsage() {
    std::printf(
        TURNCOAT_PRODUCT_NAME " - 64-Bit Dedicated War Server\n"
        "  " TURNCOAT_DISCLAIMER "\n"
        "Usage: turncoat_server.exe [options]\n"
        "  --map <name>          Level name (default: aix_wake_island_2007; also MP_Subway)\n"
        "  --map-list <m1,m2,..> Comma-separated map rotation list (auto-rotates 6s after round end, TC maps after the results)\n"
        "  --mod <name>          Mod name: AIX2 | tc2 | TC (default: AIX2)\n"
        "  --mode <mode>         conquest | domination | rush | squadrush | tdm | sdm | gunmaster | coop | horde (default: conquest)\n"
        "  --weather <preset>    noon | sunset | storm | night (default: noon)\n"
        "  --bots <count>        Soldier count 16..10000 (default: 4000)\n"
        "  --ratio <pct>         Team 1 percentage 5..95 (default: 50, or 10 in horde)\n"
        "  --threads <count>     Worker threads 1..64 (default: 32)\n"
        "  --port <port>         UDP game port (default: 17567)\n"
        "  --discover-port <p>   UDP LAN discovery port (default: 17568)\n"
        "  --loopback            Bind UDP sockets to 127.0.0.1 (loopback only)\n"
        "  --tickrate <hz>       Server tick rate 15..120 (default: 60)\n"
        "  --name <title>        Server browser name (default: \"" TURNCOAT_PRODUCT_NAME " Local War\")\n"
        "  --game-root <path>    Folder of your Turncoat (default: looked for)\n"
        "  --tc-root <path>     Folder of your Turncoat (default: looked for)\n"
        "  --tc-rules 0|1       Maps of Turncoat play by TC's rules (default 1)\n"
        "                        Both games are required. Without one of them the server ends with exit code 20.\n"
        "  --quick-respawn <0|1> TC maps: back 3 seconds after giving up (default), or 15 after going down as in TC\n"
        "  --overrule-bots <0|1> TC maps: a player gets the spy's place although a bot has it, once that one falls (default: 1)\n"
        "  --knife-checks <n>    TC maps: one bot in n fires at its own people with a knife to find spies, 0 = none (default: 20)\n"
        "  --power-cuts <s>      TC maps: a hall whose power was cut has it back after s seconds, 9999 = not by itself, 0 = nobody can cut it (default: 60)\n"
        "  --preset <name>       TC maps: normal | hardcore | infantry (default: normal)\n"
        "  --vars.<name> <value> TC maps: one of TC's settings on top of that: friendlyFire, soldierHealth, killCam, ...\n"
        "  --holiday <off|auto|on> Christmas jokes in the chat: never, 24 to 26 December (default), always\n"
        "  --duration <sec>      Auto-shutdown after N seconds (0 = infinite)\n"
        "  --ai-door <port>      TC maps: AI players come in at http://127.0.0.1:<port>/ (usually 27970, 0 = none, the default)\n"
        "  --ai-lan <code>       They may also come from other computers, with this match code\n"
        "  --ai-waits            The match stands still while an AI player thinks (to compare them)\n"
        "  --ai-commander        One of them may command a side (TC had no commander, so usually nobody may)\n"
        "  --ai-notes <folder>   Where the AI players keep what they learn about the maps (none = nowhere, usually with the game's own files)\n"
        "  --end-round <sec>     TC maps: team 1 wins every round after N seconds (for tests)\n"
    );
}

std::string TrimWhitespace(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

bool ParseArgs(int argc, char** argv, ServerCliOptions& opts) {
    opts.match.server_name = TURNCOAT_PRODUCT_NAME " Local War";
    opts.match.mod_name = "AIX2";
    opts.match.tc_rules = true; // as in a game of one's own: else nobody who joins could dive or crawl
    opts.match.map_name = "aix_wake_island_2007";
    opts.match.mode = GameMode::Conquest;
    opts.match.bot_count = 4000;
    opts.match.threads = 32;
    opts.match.team1_ratio_pct = 50;
    opts.match.port = net::kDefaultGamePort;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        auto need_val = [&](const char* name) -> const char* {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "[ERROR] Missing value for %s\n", name);
                return nullptr;
            }
            return argv[++i];
        };

        if (arg == "--help" || arg == "-h") {
            PrintUsage();
            return false;
        } else if (arg == "--map") {
            if (const char* v = need_val("--map")) {
                opts.match.map_name = v;
                opts.map_explicit = true;
            }
        } else if (arg == "--map-list") {
            if (const char* v = need_val("--map-list")) {
                const std::string raw = v;
                size_t start = 0;
                while (start <= raw.size()) {
                    size_t comma = raw.find(',', start);
                    std::string tok = (comma == std::string::npos) ? raw.substr(start) : raw.substr(start, comma - start);
                    tok = TrimWhitespace(tok);
                    if (!tok.empty()) opts.map_list_raw.push_back(std::move(tok));
                    if (comma == std::string::npos) break;
                    start = comma + 1;
                }
            }
        } else if (arg == "--mod") {
            if (const char* v = need_val("--mod")) {
                opts.match.mod_name = v;
                opts.mod_explicit = true;
            }
        } else if (arg == "--mode") {
            if (const char* v = need_val("--mode")) opts.match.mode = ParseGameMode(v);
        } else if (arg == "--weather") {
            if (const char* v = need_val("--weather")) opts.match.weather = ParseWeatherPreset(v);
        } else if (arg == "--bots") {
            if (const char* v = need_val("--bots")) {
                opts.match.bot_count = static_cast<uint32_t>(clamp_val(std::atoi(v), 0, static_cast<int>(kMaxSoldiers))); // none: only people, on a TC map
            }
        } else if (arg == "--ratio") {
            if (const char* v = need_val("--ratio")) {
                opts.match.team1_ratio_pct = static_cast<uint32_t>(clamp_val(std::atoi(v), 5, 95));
                opts.ratio_explicit = true;
            }
        } else if (arg == "--threads") {
            if (const char* v = need_val("--threads")) {
                opts.match.threads = static_cast<uint32_t>(clamp_val(std::atoi(v), 1, 64));
            }
        } else if (arg == "--port") {
            if (const char* v = need_val("--port")) {
                opts.match.port = static_cast<uint16_t>(clamp_val(std::atoi(v), 1024, 65535));
            }
        } else if (arg == "--discover-port") {
            if (const char* v = need_val("--discover-port")) {
                opts.discover_port = static_cast<uint16_t>(clamp_val(std::atoi(v), 0, 65535));
            }
        } else if (arg == "--loopback") {
            opts.loopback_only = true;
        } else if (arg == "--tickrate") {
            if (const char* v = need_val("--tickrate")) {
                opts.tick_hz = static_cast<uint32_t>(clamp_val(std::atoi(v), 15, 120));
            }
        } else if (arg == "--name") {
            if (const char* v = need_val("--name")) opts.match.server_name = v;
        } else if (arg == "--game-root") {
            if (const char* v = need_val("--game-root")) opts.game_root = v;
        } else if (arg == "--tc-root") {
            if (const char* v = need_val("--tc-root")) opts.tc_root = v;
        } else if (arg == "--tc-rules") {
            if (const char* v = need_val("--tc-rules")) opts.match.tc_rules = std::atoi(v) != 0;
        } else if (arg == "--quick-respawn") {
            if (const char* v = need_val("--quick-respawn")) opts.rules.quick_respawn = std::atoi(v) != 0;
        } else if (arg == "--overrule-bots") {
            if (const char* v = need_val("--overrule-bots")) opts.rules.overrule_bots = std::atoi(v) != 0;
        } else if (arg == "--knife-checks") {
            if (const char* v = need_val("--knife-checks")) opts.rules.knife_check_one_in = static_cast<uint16_t>(clamp_val(std::atoi(v), 0, 10000));
        } else if (arg == "--power-cuts") {
            if (const char* v = need_val("--power-cuts")) opts.rules.power_cuts = static_cast<uint16_t>(clamp_val(std::atoi(v), 0, 10000));
        } else if (arg == "--bots-iq") {
            if (const char* v = need_val("--bots-iq")) opts.rules.bots_iq = static_cast<uint16_t>(clamp_val(std::atoi(v), 55, 145));
        } else if (TcRuleArgs::Is(arg)) {
            if (const char* v = need_val(arg.c_str()); v && !opts.tc_rules.Read(arg, v)) std::fprintf(stderr, "[WARN] %s %s: not known, ignored\n", arg.c_str(), v);
        } else if (arg == "--holiday") {
            if (const char* v = need_val("--holiday")) opts.holiday = v;
        } else if (arg == "--duration") {
            if (const char* v = need_val("--duration")) opts.duration_sec = std::max(0.0, std::atof(v));
        } else if (arg == "--stand") { // for pictures, see server::People::StandAt
            if (const char* v = need_val("--stand")) opts.stand = std::sscanf(v, "%f/%f/%f/%f", &opts.stand_at.x, &opts.stand_at.y, &opts.stand_at.z, &opts.stand_deg) == 4;
        } else if (arg == "--ai-door") {
            if (const char* v = need_val("--ai-door")) opts.ai_door.port = static_cast<uint16_t>(clamp_val(std::atoi(v), 0, 65535));
        } else if (arg == "--ai-lan") {
            if (const char* v = need_val("--ai-lan")) { opts.ai_door.code = v; opts.ai_door.lan = !opts.ai_door.code.empty(); }
        } else if (arg == "--ai-waits") {
            opts.ai_waits = true;
        } else if (arg == "--ai-commander") {
            opts.ai_commander = true;
        } else if (arg == "--ai-notes") {
            if (const char* v = need_val("--ai-notes")) opts.ai_notes = v;
        } else if (arg == "--end-round") {
            if (const char* v = need_val("--end-round")) opts.end_round_sec = std::max(0.0, std::atof(v));
        }
    }

    opts.tc_rules.Apply(opts.match.tc_server);
    if (opts.match.mode == GameMode::ZombieHorde && !opts.ratio_explicit) {
        opts.match.team1_ratio_pct = 10;
    }

    if (opts.mod_explicit && !opts.map_explicit && ToLower(opts.match.mod_name) == "tc") {
        opts.match.map_name = "MP_Subway";
    } else if (opts.map_explicit && !opts.mod_explicit && IsTcMap("", opts.match.map_name)) {
        opts.match.mod_name = "TC";
    }

    // Resolve optional --map-list entries (supports both "map_name" and "mod/map_name")
    for (const auto& raw_entry : opts.map_list_raw) {
        MapRotationEntry entry;
        const size_t slash = raw_entry.find_first_of("/\\");
        if (slash != std::string::npos && slash > 0 && slash + 1 < raw_entry.size()) {
            entry.mod_name = raw_entry.substr(0, slash);
            entry.map_name = raw_entry.substr(slash + 1);
        } else {
            entry.mod_name = IsTcMap("", raw_entry) ? "TC" : opts.match.mod_name;
            entry.map_name = raw_entry;
        }
        opts.map_list.push_back(std::move(entry));
    }
    if (!opts.map_list.empty() && !opts.map_explicit) {
        opts.match.mod_name = opts.map_list[0].mod_name;
        opts.match.map_name = opts.map_list[0].map_name;
    }
    opts.asked_mode = opts.match.mode;
    opts.match.mode = ModeOnMap(opts.match);
    if (!PlaysTcRules(opts.match)) opts.match.bot_count = std::max(16u, opts.match.bot_count);
    return true;
}

} // namespace

int main(int argc, char** argv) {
    SetConsoleCtrlHandler(ConsoleCtrlHandler, TRUE);
    struct AtTheEnd { ~AtTheEnd() { assets::StopHeldItems(); } } at_the_end;

    ServerCliOptions opts;
    if (!ParseArgs(argc, argv, opts)) {
        return 0;
    }
    SetHoliday(HolidaySpiritOf(opts.holiday, opts.duration_sec > 0.0 ? HolidaySpirit::Off : HolidaySpirit::Season)); // tests are the same on every day

    if (!assets::RequireOwnGames(opts.game_root, opts.tc_root)) return assets::kGameMissingExitCode;
    assets::SetTurncoatRootOverride(opts.tc_root);

    // Merge TC2/AIX2 + TC map catalogs for map & rotation validation
    std::vector<MapCatalogEntry> catalog = assets::ScanInstalledMaps(opts.game_root);
    {
        const std::vector<MapCatalogEntry> tc_maps = assets::ScanTcInstalledMaps();
        for (const auto& bm : tc_maps) {
            bool exists = false;
            for (const auto& cm : catalog) {
                if (ToLower(cm.mod_name) == ToLower(bm.mod_name) &&
                    ToLower(cm.map_name) == ToLower(bm.map_name)) {
                    exists = true;
                    break;
                }
            }
            if (!exists) catalog.push_back(bm);
        }
    }
    auto find_in_catalog = [&](const std::string& mod_n, const std::string& map_n, const MapCatalogEntry*& out_entry) -> bool {
        const std::string mlo = ToLower(mod_n);
        const std::string plo = ToLower(map_n);
        for (const auto& e : catalog) {
            if (ToLower(e.mod_name) == mlo && ToLower(e.map_name) == plo) {
                out_entry = &e;
                return true;
            }
        }
        for (const auto& e : catalog) {
            if (ToLower(e.map_name) == plo) {
                out_entry = &e;
                return true;
            }
        }
        return false;
    };
    {
        const MapCatalogEntry* resolved = nullptr;
        if (find_in_catalog(opts.match.mod_name, opts.match.map_name, resolved) && resolved) {
            if (!opts.mod_explicit) opts.match.mod_name = resolved->mod_name;
            opts.match.map_name = resolved->map_name;
        } else if (!catalog.empty()) {
            std::fprintf(stderr, "[WARN] Map %s/%s not found in scanned catalog (%zu maps); attempting LoadLevel anyway.\n",
                         opts.match.mod_name.c_str(), opts.match.map_name.c_str(), catalog.size());
        }
        for (auto& rot : opts.map_list) {
            const MapCatalogEntry* rot_res = nullptr;
            if (find_in_catalog(rot.mod_name, rot.map_name, rot_res) && rot_res) {
                rot.mod_name = rot_res->mod_name;
                rot.map_name = rot_res->map_name;
            } else if (!catalog.empty()) {
                std::fprintf(stderr, "[WARN] Rotation map %s/%s not found in scanned catalog.\n",
                             rot.mod_name.c_str(), rot.map_name.c_str());
            }
        }
    }

    std::printf("====================================================================\n");
    std::printf("  " TURNCOAT_PRODUCT_NAME_UPPER " v2 - 64-Bit Authoritative Dedicated War Server\n");
    std::printf("====================================================================\n");
    std::printf("  Server Name : %s\n", opts.match.server_name.c_str());
    std::printf("  Mod / Map   : %s / %s\n", opts.match.mod_name.c_str(), opts.match.map_name.c_str());
    if (!opts.map_list.empty()) {
        std::printf("  Map List    : %zu maps (", opts.map_list.size());
        for (size_t i = 0; i < opts.map_list.size(); ++i) {
            if (i > 0) std::printf(", ");
            std::printf("%s/%s", opts.map_list[i].mod_name.c_str(), opts.map_list[i].map_name.c_str());
        }
        std::printf(")\n");
    }
    std::printf("  Mode        : %s (Team 1 ratio %u%%)\n", GameModeName(opts.match.mode), opts.match.team1_ratio_pct);
    std::printf("  Weather     : %s\n", WeatherPresetName(opts.match.weather));
    if (PlaysTcRules(opts.match)) std::printf("  Preset      : %s\n", PresetKey(PresetOf(opts.match.tc_server)));
    std::printf("  Soldiers    : %u across %u worker threads @ %u Hz\n",
                opts.match.bot_count, opts.match.threads, opts.tick_hz);
    std::printf("  UDP Ports   : Game=%u | LAN Discovery=%u%s\n",
                static_cast<unsigned>(opts.match.port), static_cast<unsigned>(opts.discover_port),
                opts.loopback_only ? " (loopback 127.0.0.1)" : "");
    if (opts.duration_sec > 0.0) {
        std::printf("  Duration    : %.1f s (auto-exit)\n", opts.duration_sec);
    }
    std::printf("====================================================================\n");
    std::fflush(stdout);

    // 1. Load real TC2/AIX2 level (headless fast path: terrain + navmesh + CPs + vehicle spawns)
    auto t_load0 = std::chrono::steady_clock::now();
    LoadedLevel level;
    assets::LoadLevelOptions load_opts;
    load_opts.game_root = opts.game_root;
    load_opts.mod_name = opts.match.mod_name;
    load_opts.map_name = opts.match.map_name;
    // By TC's rules people fight in and around the houses, which are solid from what the level's meshes say
    const auto wants_houses = [&opts](const std::string& mod, const std::string& map) { return opts.match.tc_rules && !IsTcMap(mod, map); };
    load_opts.load_static_meshes = wants_houses(load_opts.mod_name, load_opts.map_name);
    // A vehicle's meshes say how large it is and where its wheels, seats and guns are
    const auto wants_wheels = [&opts](const std::string& mod, const std::string& map) {
        return opts.match.tc_rules && !IsTcMap(mod, map) ? true : IsTcMap(mod, map) && !assets::TcRulesFor(map).AllVehicles().empty();
    };
    const auto drop_pictures = [](LoadedLevel& l) { for (TextureData& t : l.textures) std::vector<uint8_t>().swap(t.data); }; // nobody looks at them here
    load_opts.load_vehicle_meshes = wants_wheels(load_opts.mod_name, load_opts.map_name);
    load_opts.load_sounds = false;
    load_opts.verbose_log = false;
    load_opts.tc_rules = opts.match.tc_rules;

    std::string err;
    if (!assets::LoadLevel(load_opts, level, &err)) {
        std::fprintf(stderr, "[ERROR] Failed to load level %s/%s: %s\n",
                     opts.match.mod_name.c_str(), opts.match.map_name.c_str(), err.c_str());
        return 1;
    }
    drop_pictures(level);
    auto t_load1 = std::chrono::steady_clock::now();
    double load_ms = std::chrono::duration<double, std::milli>(t_load1 - t_load0).count();
    std::printf("[SERVER] Level loaded in %.1f ms (%zu CPs, %zu vehicle spawns, %u QTR nav polys)\n",
                load_ms, level.control_points.size(), level.vehicle_spawns.size(), level.navmesh.num_polys);
    std::fflush(stdout);

    // 2. Initialize 32-thread WarSimulation
    sim::WarSimulation war_sim;
    sim::SimConfig sim_cfg;
    sim_cfg.initial_bot_count = opts.match.bot_count;
    sim_cfg.thread_count = opts.match.threads;
    sim_cfg.seed = 1337;
    sim_cfg.start_in_freecam = false;
    sim_cfg.match = opts.match;
    sim_cfg.keeps_career = false;
    // On a TC map everybody who joins has a soldier; elsewhere the first one plays and the others look on
    const auto places = [](const MatchConfig& m) { return PlaysTcRules(m) ? sim::kMostPeople : 0u; };
    sim_cfg.places = places(opts.match);

    // Other gamer tags in every match
    uint32_t name_set = static_cast<uint32_t>(std::chrono::system_clock::now().time_since_epoch() / std::chrono::seconds(1));
    war_sim.SetNameSet(name_set);
    war_sim.SetHouseRules(opts.rules);
    if (!war_sim.Init(level, sim_cfg)) {
        std::fprintf(stderr, "[ERROR] Failed to initialize WarSimulation.\n");
        return 2;
    }
    war_sim.SetMatchConfig(opts.match);
    // This program itself plays nobody on a TC map
    war_sim.SetMenuBackgroundMode(PlaysTcRules(opts.match));
    server::People people;
    if (opts.stand) people.StandAt(opts.stand_at, deg_to_rad(opts.stand_deg));
    uint16_t who_plays = 0u;

    // 3. Start WinSock2 UDP Dedicated Server
    net::NetServer net_server;
    if (!net_server.Start(opts.match, opts.discover_port, &err, opts.loopback_only)) {
        std::fprintf(stderr, "[ERROR] Failed to start UDP NetServer: %s\n", err.c_str());
        return 3;
    }

    net_server.SetEverybodyPlays(PlaysTcRules(opts.match));

    std::printf("[SERVER] Listening on UDP :%u (LAN discovery :%u). Press Ctrl+C to stop.\n",
                static_cast<unsigned>(net_server.GetPort()), static_cast<unsigned>(opts.discover_port));
    std::fflush(stdout);

    ai::Table ai_table;
    if (opts.ai_door.port != 0u) {
        if (opts.ai_notes != "none") ai_table.KeepNotesIn(opts.ai_notes.empty() ? UserDataRoot() / "ai_notes" : std::filesystem::path(opts.ai_notes));
        if (!ai_table.Open(opts.ai_door, &err)) std::fprintf(stderr, "[WARN] AI players cannot come in: %s\n", err.c_str());
        else std::printf("[SERVER] AI players may join at http://127.0.0.1:%u/%s\n", static_cast<unsigned>(ai_table.Port()), opts.ai_door.lan ? " and from the LAN" : "");
        std::fflush(stdout);
    }

    // 4. Authoritative Fixed-Timestep Server Loop (30-60 Hz)
    const double fixed_dt = 1.0 / static_cast<double>(opts.tick_hz);
    const auto tick_period = std::chrono::duration_cast<std::chrono::steady_clock::duration>(
        std::chrono::duration<double>(fixed_dt));

    RenderFrameData frame;
    std::vector<net::ClientDeployEvent> pending_deploys;
    net::ClientInputPacket primary_input{};
    PlayerInputState idle_input{};

    const auto start_time = std::chrono::steady_clock::now();
    auto next_tick_time = start_time;
    auto last_status_time = start_time;

    uint32_t server_tick = 0;
    uint32_t status_ticks = 0;
    double status_sim_ms_sum = 0.0;

    // Sprint 17: Automatic map rotation state (6s grace window after round_over)
    size_t current_map_idx = 0;
    for (size_t i = 0; i < opts.map_list.size(); ++i) {
        if (ToLower(opts.map_list[i].map_name) == ToLower(opts.match.map_name) &&
            ToLower(opts.map_list[i].mod_name) == ToLower(opts.match.mod_name)) {
            current_map_idx = i;
            break;
        }
    }
    bool round_over_waiting = false;
    std::chrono::steady_clock::time_point round_over_start{};

    // Reading a map and building the bots' ways in it can take a minute: whoever is here would take silence for the end of the server
    const auto answering = [&](const auto& work) {
        std::atomic<bool> done{ false };
        bool ok = false;
        std::thread worker([&] { ok = work(); done.store(true, std::memory_order_release); });
        while (!done.load(std::memory_order_acquire)) {
            net_server.Poll(static_cast<float>(fixed_dt));
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
        }
        worker.join();
        return ok;
    };

    while (g_running.load(std::memory_order_acquire)) {
        const auto now = std::chrono::steady_clock::now();
        const double elapsed_sec = std::chrono::duration<double>(now - start_time).count();
        if (opts.duration_sec > 0.0 && elapsed_sec >= opts.duration_sec) {
            break;
        }

        // 4a. Poll incoming UDP packets (discovery, handshakes, deploys, 60 Hz client inputs)
        pending_deploys.clear();
        bool has_client_input = false;
        net_server.Poll(static_cast<float>(fixed_dt), &pending_deploys, PlaysTcRules(opts.match) ? nullptr : &primary_input, &has_client_input);

        const bool tc = PlaysTcRules(opts.match);
        if (tc) {
            people.Before(net_server, war_sim, pending_deploys, static_cast<float>(fixed_dt));
            for (const std::string& line : people.News()) std::printf("[SERVER] %s\n", line.c_str());
            if (!people.News().empty()) std::fflush(stdout);
        }
        if (!tc && net_server.GetPlayingClient() != who_plays) {
            who_plays = net_server.GetPlayingClient();
            war_sim.SetPlayerName(net_server.GetPlayingName());
        }

        for (const auto& ev : pending_deploys) {
            if (tc) break; // they are on the field already, or go on asking
            const auto& ksel = ev.request.loadout.for_kit(ev.request.kit);
            std::printf("[SERVER] Client #%u deployed -> Team %u, Kit %s (%s | G3=%s), CP #%d\n",
                        static_cast<unsigned>(ev.client_id),
                        static_cast<unsigned>(ev.request.team),
                        KitName(ev.request.kit),
                        PrimaryWeaponIdName(ev.request.primary_weapon_id, ev.request.kit),
                        KitGadgetShortName(ksel.gadget3),
                        ev.request.cp_index);
            std::fflush(stdout);
            war_sim.DeployPlayer(ev.request);
        }

        if (ai_table.IsOpen()) {
            war_sim.LetAiCommand(opts.ai_commander);
            ai_table.Serve(war_sim, tc ? &opts.match : nullptr);
            for (const std::string& line : ai_table.News()) std::printf("[AI] %s\n", line.c_str());
            if (opts.ai_waits && ai_table.Thinks()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
                next_tick_time = std::chrono::steady_clock::now();
                continue;
            }
        }

        // 4b. Authoritative 32-thread simulation tick
        const auto t_sim0 = std::chrono::steady_clock::now();
        if (has_client_input) {
            war_sim.Tick(static_cast<float>(fixed_dt), primary_input.input);
        } else {
            war_sim.Tick(static_cast<float>(fixed_dt), idle_input);
        }
        if (tc && opts.end_round_sec > 0.0 && frame.hud.tc.round_time_sec >= opts.end_round_sec && !frame.hud.round_over) war_sim.EndRound(1u);
        war_sim.BuildRenderFrame(frame);
        const auto t_sim1 = std::chrono::steady_clock::now();
        const double tick_sim_ms = std::chrono::duration<double, std::milli>(t_sim1 - t_sim0).count();
        status_sim_ms_sum += tick_sim_ms;

        // 4c. Broadcast compact UDP world header, quantized 4,000-soldier chunks, and closest FX
        if (tc) people.Show(net_server, war_sim, frame, server_tick);
        else net_server.BroadcastSnapshot(frame, server_tick);

        // The results of a TC map say when it goes on: with another round, if there is no other map
        const bool results_done = frame.hud.round_over && frame.hud.tc.round_end.shown && frame.hud.tc.round_end.next_round_sec <= 0.0f;
        if (tc && opts.map_list.empty() && results_done) {
            sim_cfg.seed = 1337u + server_tick;
            war_sim.SetNameSet(++name_set);
            if (!answering([&] { return war_sim.Init(level, sim_cfg); })) {
                std::fprintf(stderr, "[ERROR] The next round cannot be set up.\n");
                break;
            }
            war_sim.SetMatchConfig(opts.match);
            war_sim.SetMenuBackgroundMode(true);
            people.Anew();
            war_sim.BuildRenderFrame(frame);
            next_tick_time = std::chrono::steady_clock::now();
            std::printf("[SERVER] Next round on %s/%s\n", opts.match.mod_name.c_str(), opts.match.map_name.c_str());
            std::fflush(stdout);
        }

        // 4c-2. Sprint 17: Dedicated Server Map Rotation (wait 6s after round_over, then load next map cleanly!)
        if (!opts.map_list.empty()) {
            if (frame.hud.round_over) {
                if (!round_over_waiting) {
                    round_over_waiting = true;
                    round_over_start = now;
                    std::printf("[SERVER] Match ended (Winner Team %d). Rotating to next map in %.1fs...\n",
                                frame.hud.winner_team, tc ? static_cast<double>(frame.hud.tc.round_end.next_round_sec) : 6.0);
                    std::fflush(stdout);
                } else if (std::chrono::duration<double>(now - round_over_start).count() >= 6.0 && (!tc || results_done)) {
                    bool rotated = false;
                    for (size_t attempt = 0; attempt < opts.map_list.size(); ++attempt) {
                        current_map_idx = (current_map_idx + 1) % opts.map_list.size();
                        const auto& next_entry = opts.map_list[current_map_idx];
                        LoadedLevel next_level;
                        assets::LoadLevelOptions next_load_opts = load_opts;
                        next_load_opts.mod_name = next_entry.mod_name;
                        next_load_opts.map_name = next_entry.map_name;
                        next_load_opts.load_static_meshes = wants_houses(next_entry.mod_name, next_entry.map_name);
                        next_load_opts.load_vehicle_meshes = wants_wheels(next_entry.mod_name, next_entry.map_name);
                        std::string rot_err;
                        const auto t_rot0 = std::chrono::steady_clock::now();
                        if (!answering([&] { return assets::LoadLevel(next_load_opts, next_level, &rot_err); })) {
                            std::fprintf(stderr, "[WARN] Map rotation failed for %s/%s: %s\n",
                                         next_entry.mod_name.c_str(), next_entry.map_name.c_str(), rot_err.c_str());
                            continue;
                        }
                        drop_pictures(next_level);
                        opts.match.mod_name = next_entry.mod_name;
                        opts.match.map_name = next_entry.map_name;
                        opts.match.mode = opts.asked_mode;
                        opts.match.mode = ModeOnMap(opts.match);
                        sim_cfg.match = opts.match;
                        sim_cfg.places = places(opts.match);
                        war_sim.SetNameSet(++name_set);
                        if (!answering([&] { return war_sim.Init(next_level, sim_cfg); })) {
                            std::fprintf(stderr, "[WARN] WarSimulation::Init failed during rotation to %s/%s\n",
                                         next_entry.mod_name.c_str(), next_entry.map_name.c_str());
                            continue;
                        }
                        war_sim.SetMatchConfig(opts.match);
                        war_sim.SetMenuBackgroundMode(PlaysTcRules(opts.match));
                        people.Anew();
                        net_server.UpdateMatchConfig(opts.match);
                        net_server.SetEverybodyPlays(PlaysTcRules(opts.match));
                        level = std::move(next_level);
                        round_over_waiting = false;
                        next_tick_time = std::chrono::steady_clock::now();
                        const double rot_ms = std::chrono::duration<double, std::milli>(next_tick_time - t_rot0).count();
                        std::printf("[SERVER] Rotated to map %zu/%zu: %s/%s in %.1f ms (%zu CPs, %zu vehicle spawns)\n",
                                    current_map_idx + 1, opts.map_list.size(),
                                    opts.match.mod_name.c_str(), opts.match.map_name.c_str(),
                                    rot_ms, level.control_points.size(), level.vehicle_spawns.size());
                        std::fflush(stdout);
                        rotated = true;
                        break;
                    }
                    if (!rotated) {
                        round_over_start = now; // Back off 6s before retrying if all entries failed
                    }
                }
            } else {
                round_over_waiting = false;
            }
        }

        ++server_tick;
        ++status_ticks;

        // 4d. Crisp live console status line every 2.0 seconds
        const double since_status = std::chrono::duration<double>(t_sim1 - last_status_time).count();
        if (since_status >= 2.0) {
            const double actual_hz = static_cast<double>(status_ticks) / since_status;
            const double avg_sim_ms = status_sim_ms_sum / std::max(1u, status_ticks);
            if (frame.hud.rush_active) {
                std::printf("[SERVER] Map=%s | RUSH Sector %u/%u | Tick=%.1f Hz | Sim=%.2f ms | Clients=%u | AtkTkt=%u | T1=%u vs T2=%u\n",
                            opts.match.map_name.c_str(),
                            static_cast<unsigned>(frame.hud.rush_sector + 1u),
                            static_cast<unsigned>(frame.hud.rush_total_sectors),
                            actual_hz,
                            avg_sim_ms,
                            static_cast<unsigned>(net_server.GetClientCount()),
                            static_cast<unsigned>(frame.hud.rush_attacker_tickets),
                            frame.stats.team1_alive,
                            frame.stats.team2_alive);
            } else if (tc && SidesOf(opts.match.mode) > 2u) {
                const auto& kills = frame.hud.tc.tickets;
                std::printf("[SERVER] Map=%s | Tick=%.1f Hz | Sim=%.2f ms | Clients=%u | Kills of the squads: %d %d %d %d\n",
                            opts.match.map_name.c_str(), actual_hz, avg_sim_ms, static_cast<unsigned>(net_server.GetClientCount()),
                            kills[0], kills[1], kills[2], kills[3]);
            } else {
                std::printf("[SERVER] Map=%s | Tick=%.1f Hz | Sim=%.2f ms | Clients=%u | T1=%u (Tkt %d) vs T2=%u (Tkt %d)\n",
                            opts.match.map_name.c_str(),
                            actual_hz,
                            avg_sim_ms,
                            static_cast<unsigned>(net_server.GetClientCount()),
                            frame.stats.team1_alive,
                            frame.stats.team1_tickets,
                            frame.stats.team2_alive,
                            frame.stats.team2_tickets);
            }
            std::fflush(stdout);
            last_status_time = t_sim1;
            status_ticks = 0;
            status_sim_ms_sum = 0.0;
        }

        // 4e. Precision pacing to target tick rate
        next_tick_time += tick_period;
        const auto after = std::chrono::steady_clock::now();
        if (next_tick_time > after) {
            const auto remaining = next_tick_time - after;
            if (remaining > std::chrono::milliseconds(2)) {
                std::this_thread::sleep_for(remaining - std::chrono::milliseconds(1));
            }
            while (std::chrono::steady_clock::now() < next_tick_time) {
                std::this_thread::yield();
            }
        } else if (after - next_tick_time > std::chrono::milliseconds(200)) {
            next_tick_time = after; // Avoid catch-up spiral after OS pause
        }
    }

    ai_table.Close();
    net_server.Stop();
    std::printf("[SERVER] Clean shutdown after %u ticks.\n", server_tick);
    std::fflush(stdout);
    return 0;
}

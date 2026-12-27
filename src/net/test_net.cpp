#include "../core/engine_interfaces.h"
#include "net_protocol.h"
#include "net_socket.h"

#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <unordered_set>
#include <vector>

using namespace turncoat;

#define CHECK(cond, msg)                                                      \
    do {                                                                      \
        if (!(cond)) {                                                        \
            std::fprintf(stderr, "[FAIL] %s (line %d)\n", msg, __LINE__);     \
            return 1;                                                         \
        }                                                                     \
    } while (0)

#include "test_net_tc.inl"

int RunLiveServerProbe(uint16_t game_port, uint16_t disc_port) {
    std::printf("=== TC2 Next v2 Live Dedicated Server Probe (UDP :%u / disc :%u) ===\n",
                static_cast<unsigned>(game_port), static_cast<unsigned>(disc_port));
    net::NetClient client;
    std::string err;
    CHECK(client.Init(&err), ("NetClient::Init failed: " + err).c_str());

    // 1. Discover real running turncoat_server.exe
    std::vector<ServerListing> listings;
    for (int attempt = 0; attempt < 20 && listings.empty(); ++attempt) {
        if (attempt % 5 == 0) client.BeginDiscovery(disc_port, game_port);
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        client.PollDiscovery(listings);
    }
    CHECK(!listings.empty(), "Live LAN discovery found 0 servers");
    const auto& s = listings[0];
    std::printf("[PASS] Live Discovery: \"%s\" (%s/%s, mode=%s, bots=%u, port=%u, ping=%.2f ms)\n",
                s.server_name.c_str(), s.mod_name.c_str(), s.map_name.c_str(),
                GameModeName(s.mode), s.bot_count, static_cast<unsigned>(s.port), s.ping_ms);

    // 2. Connect to real server
    CHECK(client.Connect("127.0.0.1", game_port, "LiveProbe", &err), ("Connect failed: " + err).c_str());
    RenderFrameData frame;
    for (int i = 0; i < 60 && !client.IsConnected(); ++i) {
        client.Poll(1.0f / 60.0f, frame);
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    CHECK(client.IsConnected(), "Failed to connect to live turncoat_server.exe");
    std::printf("[PASS] Live Handshake: client_id=%u, map=%s/%s, weather=%s, bots=%u, ping=%.2f ms\n",
                static_cast<unsigned>(client.GetClientId()),
                client.GetServerMatchConfig().mod_name.c_str(),
                client.GetServerMatchConfig().map_name.c_str(),
                WeatherPresetName(client.GetServerMatchConfig().weather),
                client.GetServerMatchConfig().bot_count,
                client.GetPingMs());

    // 3. Deploy & pump 60 Hz inputs while streaming 4,000 real soldiers
    DeployRequest dreq{1, KitId::Assault, 0};
    client.SendDeploy(dreq);

    bool got_world = false;
    for (int i = 0; i < 35; ++i) {
        PlayerInputState in{};
        in.move_forward = 1.0f;
        in.fire = (i % 4 == 0);
        client.SendInput(in, frame.hud.pos, frame.hud.yaw, frame.hud.pitch);
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
        if (client.Poll(0.016f, frame)) {
            got_world = true;
        }
    }
    CHECK(got_world, "Never received live world snapshot from turncoat_server.exe");
    CHECK(frame.soldiers.size() >= 4000, "Expected >= 4000 live soldiers streamed over UDP");
    CHECK(!frame.control_points.empty(), "Expected live control points from server");
    CHECK(!frame.vehicles.empty(), "Expected live vehicles from server");
    CHECK(frame.hud.player_alive, "Expected deployed player to be alive on live server");
    std::printf("[PASS] Live 4,000-Soldier Stream: %zu soldiers, %zu vehicles, %zu CPs, %zu tracers, %zu particles, %u scoreboard, alive=%d, ping=%.2f ms\n",
                frame.soldiers.size(), frame.vehicles.size(), frame.control_points.size(),
                frame.tracers.size(), frame.particles.size(), frame.hud.scoreboard_count,
                frame.hud.player_alive ? 1 : 0, client.GetPingMs());

    client.Disconnect();
    std::printf("=== LIVE SERVER PROBE PASSED ===\n");
    return 0;
}

int main(int argc, char** argv) {
    if (argc >= 2 && std::strcmp(argv[1], "--live") == 0) {
        uint16_t gp = (argc >= 3) ? static_cast<uint16_t>(std::atoi(argv[2])) : net::kDefaultGamePort;
        uint16_t dp = (argc >= 4) ? static_cast<uint16_t>(std::atoi(argv[3])) : net::kDefaultDiscoveryPort;
        return RunLiveServerProbe(gp, dp);
    }
    std::printf("=== TC2 Next v2 UDP Netcode Automated Loopback Test ===\n");

    constexpr uint16_t kTestGamePort = 17667;
    constexpr uint16_t kTestDiscPort = 17668;
    constexpr uint32_t kNumSoldiers = 4000;

    // 1. Start NetServer
    MatchConfig cfg;
    cfg.server_name = "TC2 Next Test War 4000";
    cfg.mod_name = "AIX2";
    cfg.map_name = "aix_wake_island_2007";
    cfg.mode = GameMode::ZombieHorde;
    cfg.weather = WeatherPreset::GoldenSunset;
    cfg.bot_count = kNumSoldiers;
    cfg.team1_ratio_pct = 10;
    cfg.threads = 32;
    cfg.port = kTestGamePort;
    cfg.tc_server.Take(TcPreset::Hardcore);
    cfg.tc_server.Set(TcRule::KickTeamKills, 4);

    net::NetServer server;
    std::string err;
    CHECK(server.Start(cfg, kTestDiscPort, &err, true), ("NetServer::Start failed: " + err).c_str());
    CHECK(server.IsRunning(), "NetServer should be running");
    CHECK(server.GetPort() == kTestGamePort, "NetServer bound port mismatch");

    // 2. Init NetClient & test LAN Discovery
    net::NetClient client;
    CHECK(client.Init(&err), ("NetClient::Init failed: " + err).c_str());
    client.BeginDiscovery(kTestDiscPort, kTestGamePort);

    std::vector<ServerListing> listings;
    for (int i = 0; i < 40 && listings.empty(); ++i) {
        server.Poll(1.0f / 60.0f);
        client.PollDiscovery(listings);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }

    CHECK(!listings.empty(), "LAN discovery returned 0 servers");
    const ServerListing& s0 = listings[0];
    std::printf("[PASS] Discovery: found \"%s\" (%s/%s, mode=%s, bots=%u, port=%u, ping=%.2f ms)\n",
                s0.server_name.c_str(), s0.mod_name.c_str(), s0.map_name.c_str(),
                GameModeName(s0.mode), s0.bot_count, static_cast<unsigned>(s0.port), s0.ping_ms);
    CHECK(s0.server_name == cfg.server_name, "Discovered server_name mismatch");
    CHECK(s0.mod_name == cfg.mod_name, "Discovered mod_name mismatch");
    CHECK(s0.map_name == cfg.map_name, "Discovered map_name mismatch");
    CHECK(s0.mode == cfg.mode, "Discovered mode mismatch");
    CHECK(s0.bot_count == kNumSoldiers, "Discovered bot_count mismatch");
    CHECK(s0.port == kTestGamePort, "Discovered port mismatch");
    CHECK(s0.tc_server == cfg.tc_server && PresetOf(s0.tc_server) == TcPreset::Hardcore, "Discovered server settings mismatch");

    // 3. Test Client Handshake (CONNECT_REQ -> CONNECT_ACK)
    CHECK(client.Connect("127.0.0.1", kTestGamePort, "Stringfellow", &err),
          ("NetClient::Connect failed: " + err).c_str());

    RenderFrameData client_frame;
    for (int i = 0; i < 40 && !client.IsConnected(); ++i) {
        server.Poll(1.0f / 60.0f);
        client.Poll(1.0f / 60.0f, client_frame);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }

    CHECK(client.IsConnected(), "Client failed to complete UDP handshake");
    CHECK(client.GetClientId() > 0, "Client ID should be > 0");
    CHECK(server.GetClientCount() == 1, "Server should report 1 connected client");
    CHECK(client.GetServerMatchConfig().map_name == cfg.map_name, "ACK map_name mismatch");
    CHECK(client.GetServerMatchConfig().mod_name == cfg.mod_name, "ACK mod_name mismatch");
    CHECK(client.GetServerMatchConfig().bot_count == kNumSoldiers, "ACK bot_count mismatch");
    CHECK(client.GetServerMatchConfig().weather == WeatherPreset::GoldenSunset, "ACK weather preset mismatch");
    CHECK(net::SanitizeWeatherPreset(99) == WeatherPreset::TropicalNoon, "SanitizeWeatherPreset out-of-range fallback failed");
    std::printf("[PASS] Handshake: client_id=%u, map=%s/%s, weather=%s, ping=%.2f ms\n",
                static_cast<unsigned>(client.GetClientId()),
                client.GetServerMatchConfig().mod_name.c_str(),
                client.GetServerMatchConfig().map_name.c_str(),
                WeatherPresetName(client.GetServerMatchConfig().weather),
                client.GetPingMs());

    // 4. Test Deploy Request
    DeployRequest dreq{};
    dreq.team = 1;
    dreq.kit = KitId::Sniper;
    dreq.cp_index = 4;
    client.SendDeploy(dreq);

    std::vector<net::ClientDeployEvent> deploys;
    for (int i = 0; i < 20 && deploys.empty(); ++i) {
        server.Poll(1.0f / 60.0f, &deploys);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    CHECK(deploys.size() == 1, "Server did not receive DeployRequest");
    CHECK(deploys[0].client_id == client.GetClientId(), "Deploy client_id mismatch");
    CHECK(deploys[0].request.team == 1, "Deploy team mismatch");
    CHECK(deploys[0].request.kit == KitId::Sniper, "Deploy kit mismatch");
    CHECK(deploys[0].request.cp_index == 4, "Deploy cp_index mismatch");
    std::printf("[PASS] DeployRequest: client #%u -> Team %u, Kit %s, CP #%d\n",
                static_cast<unsigned>(deploys[0].client_id),
                static_cast<unsigned>(deploys[0].request.team),
                KitName(deploys[0].request.kit), deploys[0].request.cp_index);

    // 5. Test 60 Hz Client Input Round-Trip
    PlayerInputState in{};
    in.move_forward = 1.0f;
    in.move_right = -0.5f;
    in.mouse_dx = 12.5f;
    in.mouse_dy = -4.25f;
    in.fire = true;
    in.alt_fire = true;
    in.reload = true;
    in.heal_q = true;
    in.throw_grenade_g = in.grenade_held = true;
    in.melee = in.melee_held = true;
    in.toggle_veh_cam_c = true;
    in.call_arty_b = true;
    in.call_uav_u = true;
    in.deploy_flares_x = true;
    in.toggle_ordnance_v = true;
    in.toggle_prone_z = true;
    in.weapon_slot = 4;
    in.field_of_view = 85u;
    const Vec3 sent_hint = {123.5f, 18.25f, -310.75f};
    client.SendInput(in, sent_hint, 1.25f, -0.15f);

    net::ClientInputPacket srv_in{};
    bool has_in = false;
    for (int i = 0; i < 20 && !has_in; ++i) {
        server.Poll(1.0f / 60.0f, nullptr, &srv_in, &has_in);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    CHECK(has_in, "Server did not receive ClientInputPacket");
    CHECK(std::fabs(srv_in.input.move_forward - 1.0f) < 1e-4f, "Input move_forward mismatch");
    CHECK(std::fabs(srv_in.input.move_right + 0.5f) < 1e-4f, "Input move_right mismatch");
    CHECK(std::fabs(srv_in.input.mouse_dx - 12.5f) < 1e-4f, "Input mouse_dx mismatch");
    CHECK(srv_in.input.fire && srv_in.input.alt_fire && srv_in.input.reload && srv_in.input.heal_q, "Input button bits mismatch");
    CHECK(srv_in.input.throw_grenade_g && srv_in.input.melee && srv_in.input.toggle_veh_cam_c, "Sprint 3 edge inputs mismatch");
    CHECK(srv_in.input.grenade_held && srv_in.input.melee_held, "The server does not know that a key is held");
    CHECK(srv_in.input.call_arty_b && srv_in.input.call_uav_u, "Sprint 6 commander edge inputs mismatch");
    CHECK(srv_in.input.deploy_flares_x && srv_in.input.toggle_ordnance_v, "Sprint 7-10 flight/ordnance edge inputs mismatch");
    CHECK(srv_in.input.toggle_prone_z, "Sprint 17 toggle_prone_z edge input mismatch");
    CHECK(srv_in.input.field_of_view == 85u, "The field of view of a guest does not reach the server");
    CHECK(srv_in.input.weapon_slot == 4, "Input weapon_slot mismatch");
    CHECK(distance(srv_in.pos_hint, sent_hint) < 1e-3f, "Input pos_hint mismatch");

    // Verify edge flags are consumed on subsequent poll (no sticky flares/arty/uav/ordnance)
    net::ClientInputPacket srv_in2{};
    bool has_in2 = false;
    server.Poll(1.0f / 60.0f, nullptr, &srv_in2, &has_in2);
    CHECK(has_in2, "Server should retain continuous client input state");
    CHECK(srv_in2.input.grenade_held && srv_in2.input.melee_held, "A key that is held counts for one tick only");
    CHECK(!srv_in2.input.deploy_flares_x && !srv_in2.input.toggle_ordnance_v &&
          !srv_in2.input.call_arty_b && !srv_in2.input.call_uav_u &&
          !srv_in2.input.throw_grenade_g && !srv_in2.input.melee && !srv_in2.input.toggle_veh_cam_c &&
          !srv_in2.input.toggle_prone_z,
          "Edge input flags stuck across server ticks");
    std::printf("[PASS] 60Hz ClientInput: seq=%u, WASD/fire/ADS/reload/heal_q + Sprint 7-10 edges (flares/ordnance/arty/uav) + pos_hint verified\n", srv_in.seq);

    // 6. Full 4,000-Soldier + 54-Vehicle + 8-CP + Top-256 FX + Scoreboard UDP Round-Trip!
    RenderFrameData srv_frame;
    srv_frame.time_sec = 42.5f;
    srv_frame.stats.total_soldiers = kNumSoldiers;
    srv_frame.stats.team1_alive = 1950;
    srv_frame.stats.team2_alive = 1920;
    srv_frame.stats.team1_casualties = 50;
    srv_frame.stats.team2_casualties = 80;
    srv_frame.stats.team1_tickets = 1950;
    srv_frame.stats.team2_tickets = 1920;
    srv_frame.stats.sim_ms = 0.78f;
    srv_frame.stats.active_threads = 32;
    srv_frame.stats.map_name = cfg.map_name;

    srv_frame.hud.pos = sent_hint;
    srv_frame.hud.yaw = 1.25f;
    srv_frame.hud.pitch = -0.15f;
    srv_frame.hud.hp = 87.5f;
    srv_frame.hud.max_hp = 100.0f;
    srv_frame.hud.player_team = 1;
    srv_frame.hud.kit = KitId::Sniper;
    srv_frame.hud.ammo = 5;
    srv_frame.hud.max_ammo = 5;
    srv_frame.hud.weapon_name = "M95 .50 CAL";
    srv_frame.hud.player_alive = true;
    srv_frame.hud.ads_active = true;
    srv_frame.hud.kills = 17;
    srv_frame.hud.deaths = 2;
    srv_frame.hud.score = 1850;
    srv_frame.hud.scoreboard_count = 24;
    for (uint32_t i = 0; i < 24; ++i) {
        std::snprintf(srv_frame.hud.scoreboard[i].name, sizeof(srv_frame.hud.scoreboard[i].name), "Soldier_%02u", i);
        srv_frame.hud.scoreboard[i].team = (i < 12) ? 1 : 2;
        srv_frame.hud.scoreboard[i].is_human = (i == 0) ? 1 : 0;
        srv_frame.hud.scoreboard[i].kills = static_cast<uint16_t>(30 - i);
        srv_frame.hud.scoreboard[i].deaths = static_cast<uint16_t>(i / 2);
        srv_frame.hud.scoreboard[i].score = static_cast<int32_t>((30 - i) * 100);
    }
    for (int i = 0; i < 6; ++i) {
        srv_frame.hud.killfeed.push_back("Hawke [M95] OpFor_" + std::to_string(i));
    }

    // Populate 8 Control Points
    srv_frame.control_points.resize(8);
    for (int i = 0; i < 8; ++i) {
        auto& cp = srv_frame.control_points[i];
        cp.name = "CP_" + std::to_string(i);
        cp.pos = {-400.0f + i * 110.0f, 12.0f, -200.0f + (i % 3) * 150.0f};
        cp.radius = 22.0f;
        cp.owner_team = (i % 2) + 1;
        cp.capture_progress = (cp.owner_team == 1) ? 0.75f : -0.60f;
        cp.team1_count = 15 + i;
        cp.team2_count = 12 + i;
    }

    // Populate 54 Vehicles
    srv_frame.vehicles.resize(54);
    for (int i = 0; i < 54; ++i) {
        auto& v = srv_frame.vehicles[i];
        v.vehicle_id = i;
        v.kind = static_cast<VehicleKind>(i % 7);
        v.team = (i % 2) + 1;
        v.pos = {-500.0f + i * 18.5f, 10.0f + (i % 5) * 3.0f, -300.0f + (i % 9) * 65.0f};
        v.yaw = -2.5f + (i % 10) * 0.5f;
        v.rotor_angle = 0.25f * i;
        v.tc_no = static_cast<int16_t>(i % 32 - 1);
        v.speed = 15.5f;
        v.hp = 92.0f;
        v.max_hp = 100.0f;
        v.turbo_active = (i == 0);
    }

    // Populate 4,000 Soldiers with deterministic pattern across Wake Island bounds
    srv_frame.soldiers.resize(kNumSoldiers);
    for (uint32_t i = 0; i < kNumSoldiers; ++i) {
        SoldierInstance& s = srv_frame.soldiers[i];
        s.pos.x = -900.0f + static_cast<float>(i % 180) * 10.0f + 0.25f;
        s.pos.y = 5.0f + static_cast<float>(i % 40) * 0.5f;
        s.pos.z = -850.0f + static_cast<float>(i / 180) * 75.0f + 0.125f;
        s.yaw = std::fmod(static_cast<float>(i) * 0.37f, kTwoPi);
        const uint32_t team = (i % 2u) + 1u;
        const uint32_t weap = i % 4u;
        const bool firing = (i % 7u) == 0u;
        const bool dead = (i % 29u) == 0u;
        const bool crouched = !dead && ((i % 5u) == 0u);
        s.team_and_flags = pack_soldier_flags(team, weap, firing, false, dead, crouched, (i / 16u) & 0xFFu,
                                              dead ? 0.8f : 0.0f, dead ? 0.0f : 0.75f);
        s.anim_phase = std::fmod(static_cast<float>(i) * 0.13f, kTwoPi);
        s.pitch_or_muzzle = -0.25f + static_cast<float>(i % 10) * 0.05f;
        s.hp_frac = dead ? 0.0f : (0.3f + 0.7f * static_cast<float>(i % 11) / 10.0f);
    }

    // Populate 1,200 Tracers & 1,500 Particles (256 close to client, rest far away)
    srv_frame.tracers.resize(1200);
    for (uint32_t i = 0; i < 1200; ++i) {
        float offset = (i < 256) ? (5.0f + static_cast<float>(i) * 0.2f) : (700.0f + static_cast<float>(i) * 0.5f);
        srv_frame.tracers[i].start = sent_hint + Vec3{offset, 2.0f, 0.0f};
        srv_frame.tracers[i].end = sent_hint + Vec3{offset + 8.0f, 2.5f, 1.0f};
        srv_frame.tracers[i].color = {1.0f, 0.8f, 0.3f, 1.0f};
        srv_frame.tracers[i].thickness = 0.08f;
        srv_frame.tracers[i].intensity = 3.5f;
    }
    srv_frame.particles.resize(1500);
    for (uint32_t i = 0; i < 1500; ++i) {
        float offset = (i < 256) ? (4.0f + static_cast<float>(i) * 0.2f) : (800.0f + static_cast<float>(i) * 0.5f);
        srv_frame.particles[i].pos = sent_hint + Vec3{0.0f, 1.0f, offset};
        srv_frame.particles[i].size = 2.5f;
        srv_frame.particles[i].color = {1.0f, 0.5f, 0.1f, 0.9f};
        srv_frame.particles[i].age_frac = 0.35f;
        srv_frame.particles[i].type = static_cast<uint32_t>(ParticleType::ExplosionFire);
        srv_frame.particles[i].emissive = 2.0f;
    }

    // Broadcast 2 snapshots so every staggered/initial chunk arrives completely
    bool got_snapshot = false;
    for (uint32_t tick = 1; tick <= 3; ++tick) {
        server.BroadcastSnapshot(srv_frame, tick);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        if (client.Poll(1.0f / 60.0f, client_frame)) {
            got_snapshot = true;
        }
    }

    CHECK(got_snapshot, "Client did not receive world snapshot");
    CHECK(client_frame.soldiers.size() == kNumSoldiers, "Did not receive full 4,000-soldier vector");

    // Verify ZERO packet corruption across ALL 4,000 soldiers!
    float max_pos_err = 0.0f;
    uint32_t flag_mismatches = 0;
    for (uint32_t i = 0; i < kNumSoldiers; ++i) {
        const SoldierInstance& exp = srv_frame.soldiers[i];
        const SoldierInstance& got = client_frame.soldiers[i];
        const float err_m = distance(exp.pos, got.pos);
        if (err_m > max_pos_err) max_pos_err = err_m;
        if ((exp.team_and_flags & 0xFFu) != (got.team_and_flags & 0xFFu)) {
            ++flag_mismatches;
        }
    }
    CHECK(max_pos_err < 0.12f, "Soldier position quantization error exceeded tolerance");
    CHECK(flag_mismatches == 0, "Soldier team/weapon/dead/firing flag corruption detected");

    // Verify vehicles, control points, FX culling, HUD, and scoreboard
    CHECK(client_frame.vehicles.size() == 54, "Vehicle count mismatch (expected 54)");
    float max_veh_err = 0.0f;
    for (size_t i = 0; i < 54; ++i) {
        max_veh_err = std::max(max_veh_err, distance(srv_frame.vehicles[i].pos, client_frame.vehicles[i].pos));
    }
    CHECK(max_veh_err < 0.01f, "Vehicle position mismatch");
    size_t other_wheels = 0u; // which of TC's vehicles it is shares a number with the rotor
    for (size_t i = 0; i < 54; ++i) {
        const VehicleRenderState& sent = srv_frame.vehicles[i];
        const VehicleRenderState& got = client_frame.vehicles[i];
        other_wheels += got.tc_no != sent.tc_no || std::fabs(std::remainder(got.rotor_angle - sent.rotor_angle, kTwoPi)) > 0.004f;
    }
    CHECK(other_wheels == 0u, "Vehicle rotor or TC number mismatch");

    CHECK(client_frame.control_points.size() == 8, "ControlPoint count mismatch (expected 8)");
    CHECK(client_frame.control_points[3].name == "CP_3", "ControlPoint name mismatch");
    CHECK(client_frame.tracers.size() == 256, "Expected top 256 closest tracers");
    CHECK(client_frame.particles.size() == 256, "Expected top 256 closest particles");

    // Confirm FX spatial culling actually kept the closest 256 (distance < 100m, NOT the 700m+ ones!)
    float max_tracer_dist = 0.0f;
    for (const auto& t : client_frame.tracers) {
        max_tracer_dist = std::max(max_tracer_dist, distance(t.start, sent_hint));
    }
    CHECK(max_tracer_dist < 100.0f, "Tracer FX spatial culling failed to select closest 256");

    float max_part_dist = 0.0f;
    for (const auto& p : client_frame.particles) {
        max_part_dist = std::max(max_part_dist, distance(p.pos, sent_hint));
    }
    CHECK(max_part_dist < 100.0f, "Particle FX spatial culling failed to select closest 256");

    CHECK(client_frame.hud.weapon_name == "M95 .50 CAL", "HUD weapon_name mismatch");
    CHECK(client_frame.hud.kills == 17 && client_frame.hud.score == 1850, "HUD score/kills mismatch");
    CHECK(client_frame.hud.scoreboard_count == 24, "Scoreboard count mismatch");
    CHECK(client_frame.hud.killfeed.size() == 6, "Killfeed count mismatch");
    CHECK(client_frame.stats.team1_tickets == 1950 && client_frame.stats.team2_tickets == 1920, "Ticket stats mismatch");
    CHECK(client_frame.weather == WeatherPreset::GoldenSunset, "World snapshot weather preset mismatch");

    // Verify dynamic weather sync via UpdateMatchConfig -> WorldHeader
    cfg.weather = WeatherPreset::NightNvgOps;
    server.UpdateMatchConfig(cfg);
    for (uint32_t tick = 4; tick <= 6; ++tick) {
        server.BroadcastSnapshot(srv_frame, tick);
        std::this_thread::sleep_for(std::chrono::milliseconds(4));
        client.Poll(1.0f / 60.0f, client_frame);
    }
    CHECK(client_frame.weather == WeatherPreset::NightNvgOps, "Dynamic weather sync to NightNvgOps failed");
    CHECK(client.GetServerMatchConfig().weather == WeatherPreset::NightNvgOps, "Client server_config weather not updated");
    std::printf("[PASS] Weather Sync: Handshake (GOLDEN SUNSET) + Dynamic WorldHeader (NIGHT NVG OPS) verified\n");

    std::printf("[PASS] 4,000-Soldier UDP Round-Trip: 4000/4000 intact (max pos err=%.4fm, 0 flag errors)\n", max_pos_err);
    std::printf("[PASS] World Sync: 54 vehicles (err=%.5fm), 8 CPs, 256 closest tracers (max %.1fm), 256 closest particles (max %.1fm), 24 scoreboard, 6 killfeed\n",
                max_veh_err, max_tracer_dist, max_part_dist);

    // 7. Steady-State Staggered Streaming (ticks 5..14, arbitrary non-grid floats) + 2nd Client
    net::NetClient client2;
    CHECK(client2.Init(&err), "Client2 Init failed");
    CHECK(client2.Connect("127.0.0.1", kTestGamePort, "DominicSantini", &err), "Client2 Connect failed");
    RenderFrameData client2_frame;
    for (int i = 0; i < 40 && !client2.IsConnected(); ++i) {
        server.Poll(1.0f / 60.0f);
        client2.Poll(1.0f / 60.0f, client2_frame);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    CHECK(client2.IsConnected() && client2.GetClientId() != client.GetClientId(), "Client2 handshake/unique ID failed");
    CHECK(server.GetClientCount() == 2, "Server should report 2 connected clients");

    // Move all 4,000 soldiers by arbitrary non-1/16 delta and pump steady-state round-robin ticks
    for (uint32_t i = 0; i < kNumSoldiers; ++i) {
        srv_frame.soldiers[i].pos.x += 1.37f;
        srv_frame.soldiers[i].pos.z -= 0.83f;
    }
    for (uint32_t tick = 7; tick <= 21; ++tick) {
        server.BroadcastSnapshot(srv_frame, tick);
        std::this_thread::sleep_for(std::chrono::milliseconds(4));
        client.Poll(0.05f, client_frame);
        client2.Poll(0.05f, client2_frame);
    }
    float max_steady_err = 0.0f;
    for (uint32_t i = 0; i < kNumSoldiers; ++i) {
        max_steady_err = std::max(max_steady_err, distance(srv_frame.soldiers[i].pos, client_frame.soldiers[i].pos));
    }
    CHECK(max_steady_err < 0.15f, "Steady-state staggered 4,000-soldier convergence error too large");
    CHECK(client2_frame.soldiers.size() == kNumSoldiers, "Client2 did not receive full 4,000 soldiers");
    std::printf("[PASS] Steady-State Staggered + 2-Client Sync: 4000/4000 converged (max err=%.4fm, clients=%u)\n",
                max_steady_err, static_cast<unsigned>(server.GetClientCount()));

    // 7b. Sprint 17: Multiplayer PKT_CHAT_MSG Round-Trip (ALL Broadcast + TEAM Filtering!)
    {
        // Deploy client2 onto Team 2 (client is already deployed on Team 1)
        DeployRequest dreq2{};
        dreq2.team = 2;
        dreq2.kit = KitId::Assault;
        dreq2.cp_index = 2;
        client2.SendDeploy(dreq2);
        std::vector<net::ClientDeployEvent> deploys2;
        for (int i = 0; i < 20 && deploys2.empty(); ++i) {
            server.Poll(1.0f / 60.0f, &deploys2);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        CHECK(deploys2.size() == 1 && deploys2[0].request.team == 2, "Client2 Team 2 deploy failed");

        // 1) ALL chat from Team 1 -> received by BOTH Team 1 and Team 2
        client.SendChatMessage("Attack the airfield!", false);
        std::vector<std::string> c1_msgs, c2_msgs;
        for (int i = 0; i < 20 && (c1_msgs.empty() || c2_msgs.empty()); ++i) {
            server.Poll(1.0f / 60.0f);
            client.Poll(1.0f / 60.0f, client_frame);
            client2.Poll(1.0f / 60.0f, client2_frame);
            client.PollChatMessages(c1_msgs);
            client2.PollChatMessages(c2_msgs);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        CHECK(c1_msgs.size() == 1 && c1_msgs[0] == "[ALL] Stringfellow: Attack the airfield!",
              "Client1 did not receive expected ALL chat broadcast");
        CHECK(c2_msgs.size() == 1 && c2_msgs[0] == "[ALL] Stringfellow: Attack the airfield!",
              "Client2 did not receive expected ALL chat broadcast");

        // 2) TEAM chat from Team 1 -> received by Team 1 ONLY, filtered from Team 2!
        c1_msgs.clear();
        c2_msgs.clear();
        client.SendChatMessage("Flank north beach now", true);
        for (int i = 0; i < 15; ++i) {
            server.Poll(1.0f / 60.0f);
            client.Poll(1.0f / 60.0f, client_frame);
            client2.Poll(1.0f / 60.0f, client2_frame);
            client.PollChatMessages(c1_msgs);
            client2.PollChatMessages(c2_msgs);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        CHECK(c1_msgs.size() == 1 && c1_msgs[0] == "[TEAM] Stringfellow: Flank north beach now",
              "Client1 did not receive expected TEAM chat message");
        CHECK(c2_msgs.empty(), "Team 2 client erroneously received Team 1 TEAM-only chat!");
        std::printf("[PASS] Sprint 17 PKT_CHAT_MSG: ALL broadcast + TEAM filtering verified (sizeof=%zu B)\n",
                    sizeof(net::PktChatMsg));
    }

    // 7c. M2 F-R4 (>8-pylon server -> 6-pylon client scaling) & R2.1 (multi-chunk PKT_STATIC_DAMAGE_CHUNK + 0-reset)
    {
        LoadedLevel client_lvl;
        client_lvl.jet_meshes.hardpoints.resize(6);
        for (uint8_t p = 0; p < 6u; ++p) {
            client_lvl.jet_meshes.hardpoints[p].pylon_index = p;
        }

        srv_frame.vehicles[0].kind = VehicleKind::Jet;
        srv_frame.vehicles[0].team = 1;
        srv_frame.vehicles[0].hardpoint_count = 20u;
        srv_frame.vehicles[0].mounted_missile_mask = 0xFFC00u; // 10/20 upper bits set (low 8 bits == 0)

        srv_frame.damaged_statics.resize(250);
        for (uint32_t i = 0; i < 250u; ++i) {
            StaticDamageState ds{};
            ds.placement_idx = 1000u + i;
            ds.damage_01 = 0.5f;
            ds.collapse_01 = (i % 3u == 0u) ? 1.0f : 0.0f;
            ds.height_m = 10.0f;
            ds.hide_mesh = (i % 2u == 0u);
            srv_frame.damaged_statics[i] = ds;
        }

        for (uint32_t tick = 22; tick <= 25; ++tick) {
            server.BroadcastSnapshot(srv_frame, tick);
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            client.Poll(1.0f / 60.0f, client_frame, &client_lvl);
        }

        CHECK(!client_frame.vehicles.empty(), "Expected vehicle list during F-R4 net scaling test");
        CHECK(client_frame.vehicles[0].hardpoint_count == 6u,
              "Expected client Jet hardpoint_count mapped to local 6-pylon VehicleMeshSet");
        CHECK(std::popcount(client_frame.vehicles[0].mounted_missile_mask & 0x3Fu) == 3,
              "Expected 10/20 server missile mask to scale proportionally to 3/6 client pylons");

        srv_frame.vehicles[0].mounted_missile_mask = 0u;
        for (uint32_t tick = 26; tick <= 28; ++tick) {
            server.BroadcastSnapshot(srv_frame, tick);
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            client.Poll(1.0f / 60.0f, client_frame, &client_lvl);
        }
        CHECK((client_frame.vehicles[0].mounted_missile_mask & 0x3Fu) == 0u,
              "Expected empty server missile mask to clear client pylons");

        CHECK(client_frame.damaged_statics.size() == 250u,
              "Expected 250 multi-chunk StaticDamageState records assembled via staging buffer");
        CHECK(client_frame.damaged_statics[249].placement_idx == 1249u &&
              client_frame.damaged_statics[0].hide_mesh &&
              !client_frame.damaged_statics[1].hide_mesh,
              "Multi-chunk StaticDamageState content mismatch");

        srv_frame.damaged_statics.clear();
        for (uint32_t tick = 29; tick <= 31; ++tick) {
            server.BroadcastSnapshot(srv_frame, tick);
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            client.Poll(1.0f / 60.0f, client_frame, &client_lvl);
        }
        CHECK(client_frame.damaged_statics.empty(),
              "Expected 0-count PKT_STATIC_DAMAGE_CHUNK reset to clear damaged_statics");
        std::printf("[PASS] M2 Net Audit: F-R4 20->6 pylon scaling + R2.1 250-item multi-chunk StaticDamageState + 0-reset verified\n");
    }

    // 7d. M6 Tier 5 Adversarial Net Checks: R1.1_MP_B2K_Resolve, MP_ADS_Optic_FOV, and R1.5/F-R5/S64 Replication
    {
        LoadedLevel b2k_lvl;
        b2k_lvl.jet_meshes.body_mesh_id   = 101;
        b2k_lvl.tank_meshes.body_mesh_id  = 102;
        b2k_lvl.jeep_meshes.body_mesh_id  = 103;
        b2k_lvl.f35b_meshes.body_mesh_id  = 701;
        b2k_lvl.btr90_meshes.body_mesh_id = 702;
        b2k_lvl.dpv_meshes.body_mesh_id   = 703;

        srv_frame.vehicles.resize(3);
        srv_frame.vehicles[0].vehicle_id = 0;
        srv_frame.vehicles[0].kind = VehicleKind::Jet;
        srv_frame.vehicles[0].team = 1;
        srv_frame.vehicles[0].name = "usair_f35b";
        srv_frame.vehicles[0].pos = { 10.0f, 15.0f, 10.0f };

        srv_frame.vehicles[1].vehicle_id = 1;
        srv_frame.vehicles[1].kind = VehicleKind::Tank;
        srv_frame.vehicles[1].team = 2;
        srv_frame.vehicles[1].name = "apc_btr90";
        srv_frame.vehicles[1].pos = { 30.0f, 10.0f, 10.0f };

        srv_frame.vehicles[2].vehicle_id = 2;
        srv_frame.vehicles[2].kind = VehicleKind::Jeep;
        srv_frame.vehicles[2].team = 1;
        srv_frame.vehicles[2].name = "jeep_dpv";
        srv_frame.vehicles[2].pos = { 50.0f, 10.0f, 10.0f };

        srv_frame.hud.player_alive = true;
        srv_frame.hud.in_vehicle_idx = -1;
        srv_frame.hud.ads_active = true;
        srv_frame.hud.kit = KitId::Sniper;
        srv_frame.hud.active_optic = OpticAttachment::RifleScope8x;
        srv_frame.audio_env_zone = AudioEnvZone::Interior;

        srv_frame.tactical_beam.laser_active = true;
        srv_frame.tactical_beam.has_converged_target = true;
        srv_frame.tactical_beam.converged_target = { 12.5f, 34.0f, 56.25f };
        srv_frame.tactical_beam.laser_emitter_offset = { 0.06f, 0.02f, 0.25f };
        srv_frame.tactical_beam.viewmodel_carry_blend = 0.85f;
        srv_frame.tactical_beam.repair_torch_active = true;
        srv_frame.tactical_beam.repair_intensity = 0.75f;

        srv_frame.deployed_gadgets.clear();
        DeployedGadgetRenderInstance g0{};
        g0.pos = { 100.0f, 10.5f, 120.0f };
        g0.yaw = 1.25f;
        g0.normal = { 0.0f, 1.0f, 0.0f };
        g0.gadget_id = static_cast<uint32_t>(KitGadgetId::C4Explosive);
        g0.team = 1u;
        g0.health_frac = 0.9f;
        g0.flags = 0x5u;
        srv_frame.deployed_gadgets.push_back(g0);

        DeployedGadgetRenderInstance g1{};
        g1.pos = { 104.0f, 10.5f, 122.0f };
        g1.yaw = 0.40f;
        g1.normal = { 0.0f, 1.0f, 0.0f };
        g1.gadget_id = static_cast<uint32_t>(KitGadgetId::AmmoBox);
        g1.team = 1u;
        g1.health_frac = 1.0f;
        g1.flags = 0x1u;
        srv_frame.deployed_gadgets.push_back(g1);

        for (uint32_t tick = 32; tick <= 35; ++tick) {
            server.BroadcastSnapshot(srv_frame, tick);
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            client.Poll(1.0f / 60.0f, client_frame, &b2k_lvl);
        }

        // R1.1_MP_B2K_Resolve
        CHECK(client_frame.vehicles.size() == 3u, "Expected 3 B2K vehicles in net snapshot");
        CHECK(client_frame.vehicles[0].body_mesh_id == 701, "Expected F-35B UDP vehicle to resolve f35b_meshes (701)");
        CHECK(client_frame.vehicles[1].body_mesh_id == 702, "Expected BTR-90 UDP vehicle to resolve btr90_meshes (702)");
        CHECK(client_frame.vehicles[2].body_mesh_id == 703, "Expected DPV UDP vehicle to resolve dpv_meshes (703)");

        // MP_ADS_Optic_FOV (8x = 12 deg, then Acog4x = 20 deg)
        CHECK(client_frame.hud.active_optic == OpticAttachment::RifleScope8x, "Expected RifleScope8x optic replicated");
        CHECK(std::abs(client_frame.camera_fov_deg - 12.0f) < 0.05f, "Expected MP ADS FOV == 12.0 deg for RifleScope8x");

        // R1.5 / F-R5 / S64 replication
        CHECK(client_frame.audio_env_zone == AudioEnvZone::Interior, "Expected AudioEnvZone::Interior replicated");
        CHECK(client_frame.tactical_beam.laser_active && client_frame.tactical_beam.has_converged_target &&
              client_frame.tactical_beam.repair_torch_active &&
              length(client_frame.tactical_beam.converged_target - Vec3{12.5f, 34.0f, 56.25f}) < 0.01f &&
              std::abs(client_frame.tactical_beam.viewmodel_carry_blend - 0.85f) < 0.01f,
              "Expected TacticalBeamRenderState replicated accurately over UDP");
        CHECK(client_frame.deployed_gadgets.size() == 2u &&
              client_frame.deployed_gadgets[0].gadget_id == static_cast<uint32_t>(KitGadgetId::C4Explosive) &&
              client_frame.deployed_gadgets[1].gadget_id == static_cast<uint32_t>(KitGadgetId::AmmoBox),
              "Expected 2 DeployedGadgetRenderInstance items replicated over UDP");

        // Switch to Acog4x (20 deg) and clear deployed_gadgets; nobody shoots any more
        CHECK(!client_frame.tracers.empty() && !client_frame.particles.empty(), "Expected tracers and particles before they are cleared");
        srv_frame.hud.kit = KitId::Assault;
        srv_frame.hud.active_optic = OpticAttachment::Acog4x;
        srv_frame.deployed_gadgets.clear();
        srv_frame.tracers.clear();
        srv_frame.particles.clear();
        for (uint32_t tick = 36; tick <= 39; ++tick) {
            server.BroadcastSnapshot(srv_frame, tick);
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            client.Poll(1.0f / 60.0f, client_frame, &b2k_lvl);
        }
        CHECK(std::abs(client_frame.camera_fov_deg - 20.0f) < 0.05f, "Expected MP ADS FOV == 20.0 deg for Acog4x");
        CHECK(client_frame.deployed_gadgets.empty(), "Expected 0-count PKT_GADGET_CHUNK reset to clear deployed_gadgets");
        CHECK(client_frame.tracers.empty() && client_frame.particles.empty(), "The last tracers and particles stay in the air for ever");

        // Adversarial Finding 4: Sniper + IronSights ADS FOV MUST match SP (46.0 deg) in NetClient::BuildClientCamera
        srv_frame.hud.kit = KitId::Sniper;
        srv_frame.hud.active_optic = OpticAttachment::IronSights;
        srv_frame.hud.ads_active = true;
        for (uint32_t tick = 40; tick <= 43; ++tick) {
            server.BroadcastSnapshot(srv_frame, tick);
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            client.Poll(1.0f / 60.0f, client_frame, &b2k_lvl);
        }
        CHECK(std::abs(client_frame.camera_fov_deg - 46.0f) < 0.05f,
              "Expected MP ADS FOV == 46.0 deg for Sniper + IronSights (SP parity)");
        srv_frame.hud.ads_active = false;
        PlayerInputState wide{};
        wide.field_of_view = 85u;
        client.SendInput(wide, srv_frame.hud.pos, 0.0f, 0.0f);
        for (int again = 0; again < 4; ++again) {
            server.BroadcastSnapshot(srv_frame, 43u);
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            client.Poll(1.0f / 60.0f, client_frame, &b2k_lvl);
        }
        CHECK(std::abs(client_frame.camera_fov_deg - 85.0f) < 0.05f, "FIELD OF VIEW does not reach the camera of a guest");

        // Adversarial Finding 3: PKT_GADGET_CHUNK Chunk-0 UDP drop MUST NOT emit phantom zero-initialized gadgets
        {
            net::detail::UdpSocket mock_srv;
            std::string merr;
            CHECK(mock_srv.Open(0, false, false, &merr, true), ("Mock UDP socket failed: " + merr).c_str());
            const uint16_t mock_port = mock_srv.BoundPort();

            net::NetClient drop_client;
            CHECK(drop_client.Init(&merr), ("drop_client Init failed: " + merr).c_str());
            CHECK(drop_client.Connect("127.0.0.1", mock_port, "DropProbe", &merr), "drop_client Connect failed");

            RenderFrameData drop_frame;
            sockaddr_in cli_addr{};
            bool got_cli = false;
            for (int attempt = 0; attempt < 50 && !drop_client.IsConnected(); ++attempt) {
                uint8_t rbuf[net::kMaxPacketBytes]{};
                sockaddr_in from{};
                int n = mock_srv.RecvFrom(rbuf, sizeof(rbuf), from);
                if (n >= static_cast<int>(sizeof(net::PacketHeader) + sizeof(net::PktConnectReq))) {
                    net::PacketHeader rh{};
                    std::memcpy(&rh, rbuf, sizeof(rh));
                    if (rh.magic == net::kProtocolMagic && rh.type == static_cast<uint8_t>(net::PacketType::PKT_CONNECT_REQ)) {
                        net::PktConnectReq creq{};
                        std::memcpy(&creq, rbuf + sizeof(rh), sizeof(creq));
                        cli_addr = from;
                        got_cli = true;
                        net::PktConnectAck acc{};
                        acc.echo_timestamp_us = creq.client_timestamp_us;
                        acc.client_nonce = creq.client_nonce;
                        acc.accepted = 1;
                        acc.assigned_client_id = 77;
                        acc.server_tick_hz = 60;
                        acc.bot_count = 0;
                        acc.map_name[0] = 'w';
                        net::detail::SendTypedPacket(mock_srv, cli_addr, net::PacketType::PKT_CONNECT_ACK, 77, acc);
                    }
                }
                drop_client.Poll(1.0f / 60.0f, drop_frame);
                std::this_thread::sleep_for(std::chrono::milliseconds(4));
            }
            CHECK(got_cli && drop_client.IsConnected(), "drop_client handshake with mock UDP server failed");

            auto send_gadget_chunk = [&](uint32_t srv_tick, uint16_t total_items, uint16_t start_idx, uint16_t cnt) {
                uint8_t pkt[net::kMaxPacketBytes]{};
                net::PacketHeader hdr{};
                hdr.magic = net::kProtocolMagic;
                hdr.version = net::kProtocolVersion;
                hdr.type = static_cast<uint8_t>(net::PacketType::PKT_GADGET_CHUNK);
                hdr.client_id = 77;
                hdr.payload_size = static_cast<uint16_t>(sizeof(net::PktGadgetChunkHeader) + cnt * sizeof(net::NetDeployedGadget32));

                net::PktGadgetChunkHeader gch{};
                gch.server_tick = srv_tick;
                gch.total_items = total_items;
                gch.start_index = start_idx;
                gch.count = cnt;

                std::memcpy(pkt, &hdr, sizeof(hdr));
                std::memcpy(pkt + sizeof(hdr), &gch, sizeof(gch));
                for (uint16_t gi = 0; gi < cnt; ++gi) {
                    DeployedGadgetRenderInstance dg{};
                    dg.pos = { 50.0f + static_cast<float>(start_idx + gi), 12.0f, 30.0f };
                    dg.yaw = 0.5f;
                    dg.normal = { 0.0f, 1.0f, 0.0f };
                    dg.gadget_id = static_cast<uint32_t>(KitGadgetId::AtMine);
                    dg.team = 1u;
                    dg.health_frac = 1.0f;
                    dg.flags = 1u;
                    const net::NetDeployedGadget32 packed = net::PackDeployedGadget32(dg);
                    std::memcpy(pkt + sizeof(hdr) + sizeof(gch) + gi * sizeof(net::NetDeployedGadget32),
                                &packed, sizeof(packed));
                }
                mock_srv.SendTo(cli_addr, pkt, sizeof(hdr) + hdr.payload_size);
            };

            // Send minimal PKT_WORLD_HEADER so NetClient::Poll builds frames (has_world_snapshot = true)
            {
                net::PktWorldHeaderFixed wh{};
                wh.server_tick = 10u;
                wh.server_time_sec = 1.0f;
                wh.cp_count = 0u;
                net::detail::SendTypedPacket(mock_srv, cli_addr, net::PacketType::PKT_WORLD_HEADER, 77, wh);
            }

            // Inject ONLY Chunk 1 (start_index=36, count=4 of total_items=40) without Chunk 0
            send_gadget_chunk(10u, 40u, 36u, 4u);
            bool polled_drop = false;
            for (int p = 0; p < 6; ++p) {
                std::this_thread::sleep_for(std::chrono::milliseconds(4));
                if (drop_client.Poll(1.0f / 60.0f, drop_frame)) polled_drop = true;
            }
            CHECK(polled_drop, "drop_client.Poll must return true after receiving PKT_WORLD_HEADER");
            CHECK(drop_frame.deployed_gadgets.empty(),
                  "Partial PKT_GADGET_CHUNK (Chunk 0 dropped) must NOT emit phantom zero-initialized gadgets");

            // Now deliver BOTH Chunk 0 and Chunk 1 for tick 11 -> must commit all 40 valid gadgets
            send_gadget_chunk(11u, 40u, 0u, 36u);
            send_gadget_chunk(11u, 40u, 36u, 4u);
            bool polled_full = false;
            for (int p = 0; p < 6; ++p) {
                std::this_thread::sleep_for(std::chrono::milliseconds(4));
                if (drop_client.Poll(1.0f / 60.0f, drop_frame)) polled_full = true;
            }
            CHECK(polled_full && drop_frame.deployed_gadgets.size() == 40u,
                  "Complete multi-chunk PKT_GADGET_CHUNK (tick 11) must commit all 40 gadgets");
            for (size_t gi = 0; gi < drop_frame.deployed_gadgets.size(); ++gi) {
                CHECK(drop_frame.deployed_gadgets[gi].gadget_id == static_cast<uint32_t>(KitGadgetId::AtMine),
                      "Committed multi-chunk gadget entry must have valid AtMine gadget_id (no zero phantom)");
            }

            // Sounds: a lost packet is made up for by the next one, nothing plays twice, a stall leaves no burst
            auto send_sounds = [&](uint32_t srv_tick, uint32_t srv_ms, uint32_t first_seq, uint32_t cnt) {
                uint8_t pkt[net::kMaxPacketBytes]{};
                size_t len = sizeof(net::PacketHeader);
                net::PktAudioChunkHeader ah{};
                ah.server_tick = srv_tick;
                ah.server_ms = srv_ms;
                ah.first_seq = first_seq;
                ah.sound_count = static_cast<uint8_t>(cnt);
                std::memcpy(pkt + len, &ah, sizeof(ah));
                len += sizeof(ah);
                for (uint32_t k = 0; k < cnt; ++k) {
                    AudioEvent ev{SoundEventType::RifleShot, {static_cast<float>(first_seq + k), 1.0f, 2.0f}, 0.5f, 1.0f, false};
                    len += net::PackSound(ev, pkt + len);
                }
                net::PacketHeader hdr{};
                hdr.magic = net::kProtocolMagic;
                hdr.version = net::kProtocolVersion;
                hdr.type = static_cast<uint8_t>(net::PacketType::PKT_AUDIO_CHUNK);
                hdr.client_id = 77;
                hdr.payload_size = static_cast<uint16_t>(len - sizeof(hdr));
                std::memcpy(pkt, &hdr, sizeof(hdr));
                mock_srv.SendTo(cli_addr, pkt, len);
            };
            auto heard = [&]() {
                std::string seqs;
                for (int p = 0; p < 4; ++p) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(3));
                    drop_client.Poll(1.0f / 60.0f, drop_frame);
                    for (const auto& ev : drop_frame.audio_events) seqs += std::to_string(std::lround(ev.pos.x)) + " ";
                }
                return seqs;
            };
            send_sounds(20u, 5000u, 1u, 2u);           // tick 20: 1 2
            CHECK(heard() == "1 2 ", "The first sounds of a tick did not reach the client");
            /* tick 21 (sounds 3 4, repeating 1 2) is lost */
            send_sounds(22u, 5033u, 3u, 4u);           // tick 22: 3 4 again, 5 6 new
            CHECK(heard() == "3 4 5 6 ", "Sounds of a lost packet were not recovered from the next one");
            send_sounds(22u, 5033u, 3u, 4u);           // the network delivered it twice
            send_sounds(21u, 5016u, 1u, 4u);           // and the lost one late
            CHECK(heard().empty(), "A repeated or late packet made sounds play twice");
            for (uint32_t k = 0; k < 60u; ++k) send_sounds(30u + k, 6000u + k * 100u, 100u + k, 1u); // 6 s piled up in one frame
            const std::string after_stall = heard();
            CHECK(after_stall == "157 158 159 ", ("After a stall only the last quarter second may sound: " + after_stall).c_str());

            drop_client.Disconnect();
            mock_srv.Close();
        }
        std::printf("[PASS] M6 Net Adversarial: R1.1_MP_B2K_Resolve + MP_ADS_Optic_FOV(8x=12,4x=20,SniperIron=46) + R1.5/F-R5/S64 + PKT_GADGET_CHUNK Drop Guard verified!\n");
    }

    // 7b. M3 F6: PktDeployReq soldier_camo replication (sizeof == 12 preserved)
    {
        DeployRequest m3_dreq{};
        m3_dreq.team = 2;
        m3_dreq.kit = KitId::Sniper;
        m3_dreq.cp_index = 1;
        m3_dreq.soldier_camo = static_cast<uint8_t>(SoldierCamoId::Xp2Abu);
        client.SendDeploy(m3_dreq);

        bool got_camo_deploy = false;
        for (int attempt = 0; attempt < 30 && !got_camo_deploy; ++attempt) {
            std::vector<net::ClientDeployEvent> devs;
            server.Poll(1.0f / 60.0f, &devs);
            for (const auto& ev : devs) {
                if (ev.request.team == 2 && ev.request.kit == KitId::Sniper &&
                    ev.request.soldier_camo == static_cast<uint8_t>(SoldierCamoId::Xp2Abu) &&
                    ev.request.loadout.for_kit(KitId::Sniper).soldier_camo == SoldierCamoId::Xp2Abu) {
                    got_camo_deploy = true;
                    break;
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        CHECK(got_camo_deploy, "PktDeployReq must replicate soldier_camo cleanly without wire layout break");
        std::printf("[PASS] M3 Net F6: PktDeployReq soldier_camo replication verified!\n");
    }

    // A TC map: the whole kit travels behind the request, with what the gun is painted with
    {
        DeployRequest go{};
        go.team = 2;
        go.kit = KitId::Support;
        go.cp_index = 1;
        go.loadout.SetTcRules(true);
        KitLoadoutSelection& want = go.loadout.for_kit(KitId::Support);
        want.primary_weapon_id = static_cast<uint16_t>(PrimaryWeaponId::Pecheneg);
        want.optic = OpticAttachment::PkA;
        want.underbarrel = UnderbarrelAttachment::Bipod;
        want.gun_camo = 2u;
        want.bolt = static_cast<uint8_t>(CrossbowBolt::Explosive);
        want.bolts = 0x5u;
        want.knife = static_cast<uint8_t>(TcKnife::Acb90);
        go.primary_weapon_id = static_cast<uint8_t>(want.primary_weapon_id);
        client.SendDeploy(go);
        bool got = false;
        for (int attempt = 0; attempt < 30 && !got; ++attempt) {
            std::vector<net::ClientDeployEvent> devs;
            server.Poll(1.0f / 60.0f, &devs);
            for (const auto& ev : devs) {
                const KitLoadoutSelection& s = ev.request.loadout.for_kit(KitId::Support);
                got = got || (ev.request.loadout.tc_rules && s.primary_weapon_id == want.primary_weapon_id && s.optic == want.optic && s.underbarrel == want.underbarrel && s.gun_camo == 2u && s.bolt == want.bolt && s.bolts == want.bolts && s.knife == want.knife);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        CHECK(got, "the kit of a TC map does not reach the server");
        std::printf("[PASS] TC kit with a painted gun reaches the server\n");
    }

    // 7b2. M4 F9: PktDeployReq primary_weapon_id replication (sizeof == 12 preserved)
    {
        static_assert(sizeof(net::PktDeployReq) == 12, "PktDeployReq wire size must remain 12 bytes");
        DeployRequest m4_dreq{};
        m4_dreq.team = 1;
        m4_dreq.kit = KitId::Support;
        m4_dreq.cp_index = 2;
        m4_dreq.primary_weapon_id = 17u;
        m4_dreq.loadout.for_kit(KitId::Support).primary_weapon_id = 17u;
        client.SendDeploy(m4_dreq);

        bool got_prim_deploy = false;
        for (int attempt = 0; attempt < 30 && !got_prim_deploy; ++attempt) {
            std::vector<net::ClientDeployEvent> devs;
            server.Poll(1.0f / 60.0f, &devs);
            for (const auto& ev : devs) {
                if (ev.request.team == 1 && ev.request.kit == KitId::Support &&
                    ev.request.primary_weapon_id == 17u &&
                    ev.request.loadout.for_kit(KitId::Support).primary_weapon_id == 17u) {
                    got_prim_deploy = true;
                    break;
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        CHECK(got_prim_deploy, "PktDeployReq must replicate primary_weapon_id cleanly without wire layout break");
        std::printf("[PASS] M4 Net F9: PktDeployReq primary_weapon_id replication verified!\n");
    }

    // 7c. M3 Net: NetClient::Poll clears stale SP menu skinning/weapon vectors & populates MP variants/camos
    {
        RenderFrameData mp_snap;
        for (uint32_t si = 0u; si < 6u; ++si) {
            SoldierInstance s{};
            s.pos = { 10.0f + static_cast<float>(si) * 3.0f, 12.0f, 20.0f };
            s.yaw = 0.5f;
            s.team_and_flags = pack_soldier_flags((si & 1u) ? 2u : 1u, si & 3u, false, false, false, false,
                                                  si, 0.0f, 0.5f, static_cast<uint32_t>(si % 5u));
            s.hp_frac = 1.0f;
            mp_snap.soldiers.push_back(s);
        }
        server.BroadcastSnapshot(mp_snap, 42u);

        auto mock_lvl = std::make_unique<LoadedLevel>();
        mock_lvl->soldier_variant_meshes.resize(24u);
        for (int t = 0; t < 2; ++t) {
            for (int c = 0; c < 4; ++c) {
                for (int v = 0; v < 3; ++v) {
                    mock_lvl->soldier_variant_map[t][c][v] = t * 12 + c * 3 + v;
                }
            }
        }

        RenderFrameData stale_frame;
        stale_frame.skin_palettes.assign(500u, Mat4::identity());
        stale_frame.prev_skin_palettes.assign(500u, Mat4::identity());
        stale_frame.active_skin_clip_names.push_back("StaleMenuClip");
        stale_frame.soldier_palette_offsets.assign(30u, 77u);
        stale_frame.soldier_prev_palette_offsets.assign(30u, 88u);
        stale_frame.soldier_palette_counts.assign(30u, 108u);
        stale_frame.soldier_variant_indices.assign(30u, 999u);
        stale_frame.soldier_camo_ids.assign(30u, 0u);
        stale_frame.soldier_weapon_transforms.assign(30u, Mat4::translation({ 555.0f, 666.0f, 777.0f }));
        stale_frame.soldier_iff_flags.assign(30u, 0xFFu);

        bool got_mp_poll = false;
        for (int attempt = 0; attempt < 30; ++attempt) {
            std::this_thread::sleep_for(std::chrono::milliseconds(4));
            if (client.Poll(1.0f / 60.0f, stale_frame, mock_lvl.get()) && stale_frame.soldiers.size() == 6u) {
                got_mp_poll = true;
                break;
            }
        }
        CHECK(got_mp_poll, "NetClient::Poll did not receive 6-soldier MP snapshot");
        CHECK(stale_frame.skin_palettes.empty() && stale_frame.prev_skin_palettes.empty() &&
              stale_frame.active_skin_clip_names.empty(),
              "NetClient::Poll must clear stale SP menu skin_palettes and clip names");
        CHECK(stale_frame.soldier_palette_offsets.size() == 6u &&
              stale_frame.soldier_prev_palette_offsets.size() == 6u &&
              stale_frame.soldier_palette_counts.size() == 6u &&
              stale_frame.soldier_variant_indices.size() == 6u &&
              stale_frame.soldier_camo_ids.size() == 6u &&
              stale_frame.soldier_weapon_transforms.size() == 6u &&
              stale_frame.soldier_iff_flags.size() == 6u,
              "NetClient::Poll must resize all M3 soldier vectors to match MP soldiers.size()");
        for (size_t i = 0u; i < 6u; ++i) {
            CHECK(stale_frame.soldier_palette_offsets[i] == UINT32_MAX &&
                  stale_frame.soldier_prev_palette_offsets[i] == UINT32_MAX &&
                  stale_frame.soldier_palette_counts[i] == 0u,
                  "NetClient::Poll must reset stale palette offsets/counts to UINT32_MAX/0");
            CHECK(stale_frame.soldier_weapon_transforms[i].m[3][3] == 0.0f,
                  "NetClient::Poll must clear stale menu soldier_weapon_transforms");
            CHECK(stale_frame.soldier_variant_indices[i] < 24u &&
                  stale_frame.soldier_camo_ids[i] >= 1u && stale_frame.soldier_camo_ids[i] <= 18u,
                  "NetClient::Poll must populate valid MP soldier_variant_indices and soldier_camo_ids");
        }
        std::printf("[PASS] M3 Net Stale-Vector Reset + MP Variants/Camos verified!\n");
    }

    // 7d. M4 F9: PktWorldHeaderFixed primary_weapon_id replication
    {
        RenderFrameData m4_snap{};
        m4_snap.hud.kit = KitId::Sniper;
        m4_snap.hud.primary_weapon_id = 14u;
        server.BroadcastSnapshot(m4_snap, 43u);
        RenderFrameData m4_rx{};
        bool got_m4_hdr = false;
        for (int attempt = 0; attempt < 30; ++attempt) {
            std::this_thread::sleep_for(std::chrono::milliseconds(4));
            if (client.Poll(1.0f / 60.0f, m4_rx) &&
                m4_rx.hud.primary_weapon_id == 14u) {
                got_m4_hdr = true;
                break;
            }
        }
        CHECK(got_m4_hdr, "PktWorldHeaderFixed must replicate hud.primary_weapon_id cleanly");
        std::printf("[PASS] M4 Net F9: PktWorldHeaderFixed primary_weapon_id verified!\n");
    }

    // 7e. M6 T5 Finding 6: Full Sprint 13/64 PlayerInputState fields + edge latch/clear over 127.0.0.1
    {
        for (int i = 0; i < 4; ++i) {
            server.Poll(1.0f / 60.0f);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }

        PlayerInputState s13_in{};
        s13_in.use_gadget_1 = true;
        s13_in.use_gadget_2 = true;
        s13_in.detonate_c4 = true;
        s13_in.toggle_laser = true;
        s13_in.toggle_flir_n = true;
        s13_in.equip_slot = 3;
        s13_in.seat_select = 2;
        s13_in.vehicle_cam_select = 1;
        s13_in.joy_active = s13_in.joy_throttle_valid = true;
        s13_in.joy_roll = -0.5f;
        s13_in.joy_pitch = 1.0f;
        s13_in.joy_throttle = 0.75f;
        client.SendInput(s13_in, { 12.0f, 34.0f, 56.0f }, 0.75f, -0.25f);

        net::ClientInputPacket rx_in{};
        bool got_s13 = false;
        for (int attempt = 0; attempt < 30; ++attempt) {
            bool has_s13_in = false;
            net::ClientInputPacket pkt{};
            server.Poll(1.0f / 60.0f, nullptr, &pkt, &has_s13_in);
            if (has_s13_in && pkt.client_id == client.GetClientId() && pkt.input.detonate_c4) {
                rx_in = pkt;
                got_s13 = true;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        CHECK(got_s13, "Server did not receive urgent Sprint 13/64 PlayerInputState packet");
        CHECK(rx_in.input.use_gadget_1, "use_gadget_1 lost across PktClientInput");
        CHECK(rx_in.input.use_gadget_2, "use_gadget_2 lost across PktClientInput");
        CHECK(rx_in.input.detonate_c4, "detonate_c4 lost across PktClientInput");
        CHECK(rx_in.input.toggle_laser, "toggle_laser lost across PktClientInput");
        CHECK(rx_in.input.toggle_flir_n, "toggle_flir_n lost across PktClientInput");
        CHECK(rx_in.input.equip_slot == 3, "equip_slot lost across PktClientInput");
        CHECK(rx_in.input.seat_select == 2, "seat_select lost across PktClientInput");
        CHECK(rx_in.input.vehicle_cam_select == 1, "vehicle_cam_select lost across PktClientInput");
        CHECK(rx_in.input.joy_active && rx_in.input.joy_throttle_valid && std::fabs(rx_in.input.joy_roll + 0.5f) < 0.005f && rx_in.input.joy_pitch == 1.0f && std::fabs(rx_in.input.joy_throttle - 0.75f) < 0.005f,
              "the flight stick is lost across PktClientInput");

        std::this_thread::sleep_for(std::chrono::milliseconds(25));
        PlayerInputState idle_in{};
        client.SendInput(idle_in, { 12.0f, 34.0f, 56.0f }, 0.75f, -0.25f);
        bool got_idle = false;
        for (int attempt = 0; attempt < 30; ++attempt) {
            bool has_idle_in = false;
            net::ClientInputPacket pkt{};
            server.Poll(1.0f / 60.0f, nullptr, &pkt, &has_idle_in);
            if (has_idle_in && pkt.client_id == client.GetClientId() &&
                !pkt.input.detonate_c4 && pkt.input.equip_slot == 0 && pkt.input.seat_select == 0) {
                got_idle = true;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        CHECK(got_idle, "Sprint 13/64 edge/slot fields did not clear cleanly on subsequent idle input");
        std::printf("[PASS] M6 Net F6: Full Sprint 13/64 PlayerInputState round-trip verified!\n");
    }

    // 7f. M6 T5 Finding 7: NetSoldier16 kit/swimming/prone/aiming/camo_id/variant_idx round-trip
    {
        RenderFrameData s_snap{};
        s_snap.time_sec = 44.0f;
        s_snap.hud.kit = KitId::Sniper;
        s_snap.hud.primary_weapon_id = 14u;

        SoldierInstance f7_s0{};
        f7_s0.pos = { 12.5f, 20.0f, -8.0f };
        f7_s0.yaw = 0.5f;
        f7_s0.team_and_flags = pack_soldier_flags(
            1u, 3u, true, false, false, false, 2u, 0.0f, 0.5f,
            3u, true, true, true, 0.0f, 1.0f);
        f7_s0.hp_frac = 0.90f;

        SoldierInstance f7_s1{};
        f7_s1.pos = { -30.0f, 5.0f, 15.0f };
        f7_s1.yaw = -0.4f;
        f7_s1.team_and_flags = pack_soldier_flags(
            2u, 0u, false, false, false, false, 1u, 0.0f, 0.25f,
            4u, false, false, true, 0.0f, 1.0f);
        f7_s1.hp_frac = 0.75f;

        s_snap.soldiers = { f7_s0, f7_s1 };
        s_snap.soldier_camo_ids = { 11u, 14u };
        s_snap.soldier_variant_indices = { 2u, 3u };
        server.BroadcastSnapshot(s_snap, 44u);

        RenderFrameData s_rx{};
        bool got_s16 = false;
        for (int attempt = 0; attempt < 40; ++attempt) {
            std::this_thread::sleep_for(std::chrono::milliseconds(4));
            if (client.Poll(1.0f / 60.0f, s_rx) &&
                s_rx.soldiers.size() == 2u &&
                s_rx.soldier_camo_ids.size() == 2u &&
                s_rx.soldier_variant_indices.size() == 2u) {
                got_s16 = true;
                break;
            }
        }
        CHECK(got_s16, "NetSoldier16 snapshot did not replicate 2 soldiers + camo/variant metadata");

        size_t i0 = ((s_rx.soldiers[0].team_and_flags & 0x3u) == 1u) ? 0u : 1u;
        size_t i1 = 1u - i0;
        const uint32_t f0 = s_rx.soldiers[i0].team_and_flags;
        const uint32_t f1 = s_rx.soldiers[i1].team_and_flags;
        CHECK((f0 & 0x3u) == 1u, "Soldier 0 team mismatch");
        CHECK(((f0 >> 12) & 0x7u) == 3u, "Soldier 0 kit_id=3 lost across NetSoldier16");
        CHECK((f0 & (1u << 15)) != 0u, "Soldier 0 swimming=true lost across NetSoldier16");
        CHECK((f0 & (1u << 16)) != 0u, "Soldier 0 prone=true lost across NetSoldier16");
        CHECK((f0 & (1u << 17)) != 0u, "Soldier 0 aiming=true lost across NetSoldier16");
        CHECK(s_rx.soldier_camo_ids[i0] == 11u, "Soldier 0 camo_id=11 lost across NetSoldier16");
        CHECK(s_rx.soldier_variant_indices[i0] == 2u, "Soldier 0 variant_idx=2 lost across NetSoldier16");

        CHECK((f1 & 0x3u) == 2u, "Soldier 1 team mismatch");
        CHECK(((f1 >> 12) & 0x7u) == 4u, "Soldier 1 kit_id=4 lost across NetSoldier16");
        CHECK((f1 & (1u << 15)) == 0u, "Soldier 1 swimming=false corrupted");
        CHECK((f1 & (1u << 16)) == 0u, "Soldier 1 prone=false corrupted");
        CHECK((f1 & (1u << 17)) != 0u, "Soldier 1 aiming=true lost across NetSoldier16");
        CHECK(s_rx.soldier_camo_ids[i1] == 14u, "Soldier 1 camo_id=14 lost across NetSoldier16");
        CHECK(s_rx.soldier_variant_indices[i1] == 3u, "Soldier 1 variant_idx=3 lost across NetSoldier16");
        std::printf("[PASS] M6 Net F7: NetSoldier16 kit/swimming/prone/aiming/camo_id/variant round-trip verified!\n");
    }

    // 7g. Wave A R5: 1..9 equip_slot switches, scroll_slot_delta, hud.active_slot, available_slots_mask, gadget3 & slots 6-9
    {
        static_assert(sizeof(net::PktDeployReq) == 12, "PktDeployReq wire size must remain 12 bytes");
        static_assert(sizeof(net::PktClientInput) == 104, "PktClientInput wire size must remain 104 bytes");
        static_assert(sizeof(net::PacketHeader) + sizeof(net::PktWorldHeaderFixed) +
                      net::kMaxWireControlPoints * sizeof(net::NetControlPoint28) <= net::kMaxPacketBytes,
                      "PktWorldHeaderFixed + 32 CPs must stay within kMaxPacketBytes=1350");

        // 1) Engineer PktDeployReq with G36C carbine + gadget3 (AtMine)
        DeployRequest r5_dreq{};
        r5_dreq.team = 1;
        r5_dreq.kit = KitId::AntiTank;
        r5_dreq.cp_index = 1;
        r5_dreq.primary_weapon_id = static_cast<uint8_t>(PrimaryWeaponId::G36C);
        r5_dreq.loadout.for_kit(KitId::AntiTank).primary_weapon_id = static_cast<uint16_t>(PrimaryWeaponId::G36C);
        r5_dreq.loadout.for_kit(KitId::AntiTank).gadget3 = KitGadgetId::AtMine;
        client.SendDeploy(r5_dreq);

        bool got_r5_deploy = false;
        for (int attempt = 0; attempt < 30 && !got_r5_deploy; ++attempt) {
            std::vector<net::ClientDeployEvent> devs;
            server.Poll(1.0f / 60.0f, &devs);
            for (const auto& ev : devs) {
                if (ev.request.kit == KitId::AntiTank &&
                    ev.request.primary_weapon_id == static_cast<uint8_t>(PrimaryWeaponId::G36C) &&
                    ev.request.loadout.for_kit(KitId::AntiTank).gadget3 == KitGadgetId::AtMine) {
                    got_r5_deploy = true;
                    break;
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        CHECK(got_r5_deploy, "Wave A R5: Engineer PktDeployReq (G36C + AtMine gadget3) failed to replicate");

        // 2) Direct 1..9 equip_slot switches (testing 6..9) and scroll_slot_delta (+1 / -1) urgent send & clear
        for (int i = 0; i < 4; ++i) {
            server.Poll(1.0f / 60.0f);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }

        const int test_slots[4] = { 6, 7, 8, 9 };
        for (int sidx = 0; sidx < 4; ++sidx) {
            PlayerInputState slot_in{};
            slot_in.equip_slot = test_slots[sidx];
            client.SendInput(slot_in, { 12.0f, 34.0f, 56.0f }, 0.75f, -0.25f);

            bool got_slot = false;
            for (int attempt = 0; attempt < 30 && !got_slot; ++attempt) {
                bool r5_has_in = false;
                net::ClientInputPacket r5_pkt{};
                server.Poll(1.0f / 60.0f, nullptr, &r5_pkt, &r5_has_in);
                if (r5_has_in && r5_pkt.client_id == client.GetClientId() && r5_pkt.input.equip_slot == test_slots[sidx]) {
                    got_slot = true;
                    break;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(3));
            }
            CHECK(got_slot, "Wave A R5: equip_slot 6..9 did not replicate over UDP");
        }

        // Scroll wheel +1 and -1 urgent send & server poll clear
        const int8_t scroll_dirs[2] = { 1, -1 };
        for (int sd = 0; sd < 2; ++sd) {
            PlayerInputState scr_in{};
            scr_in.scroll_slot_delta = scroll_dirs[sd];
            client.SendInput(scr_in, { 12.0f, 34.0f, 56.0f }, 0.75f, -0.25f);

            bool got_scr = false;
            for (int attempt = 0; attempt < 30 && !got_scr; ++attempt) {
                bool r5_has_in = false;
                net::ClientInputPacket r5_pkt{};
                server.Poll(1.0f / 60.0f, nullptr, &r5_pkt, &r5_has_in);
                if (r5_has_in && r5_pkt.client_id == client.GetClientId() && r5_pkt.input.scroll_slot_delta == scroll_dirs[sd]) {
                    got_scr = true;
                    break;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(3));
            }
            CHECK(got_scr, "Wave A R5: scroll_slot_delta (+1/-1) did not replicate urgently over UDP");
        }

        // Subsequent idle input clears both equip_slot and scroll_slot_delta
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
        PlayerInputState clr_in{};
        client.SendInput(clr_in, { 12.0f, 34.0f, 56.0f }, 0.75f, -0.25f);
        bool got_clr = false;
        for (int attempt = 0; attempt < 30 && !got_clr; ++attempt) {
            bool r5_has_in = false;
            net::ClientInputPacket r5_pkt{};
            server.Poll(1.0f / 60.0f, nullptr, &r5_pkt, &r5_has_in);
            if (r5_has_in && r5_pkt.client_id == client.GetClientId() &&
                r5_pkt.input.equip_slot == 0 && r5_pkt.input.scroll_slot_delta == 0) {
                got_clr = true;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        CHECK(got_clr, "Wave A R5: equip_slot / scroll_slot_delta did not clear on idle input");

        // 3) Replicate hud.active_slot, available_slots_mask, gadget1/2/3 & slots 6-9 ammo/cooldowns in PktWorldHeaderFixed
        RenderFrameData r5_snap{};
        r5_snap.time_sec = 45.0f;
        r5_snap.hud.kit = KitId::AntiTank;
        r5_snap.hud.primary_weapon_id = static_cast<uint8_t>(PrimaryWeaponId::G36C);
        r5_snap.hud.active_slot = 6u; // Slot 7 (Gadget3 = AtMine)
        r5_snap.hud.available_slots_mask = 0x17Fu; // bits 0..6 + bit 8
        r5_snap.hud.gadget1_id = KitGadgetId::AtLauncher;
        r5_snap.hud.gadget2_id = KitGadgetId::RepairTorch;
        r5_snap.hud.gadget3_id = KitGadgetId::AtMine;
        r5_snap.hud.sidearm_ammo = 12;
        r5_snap.hud.sidearm_reserve = 45;
        r5_snap.hud.gadget1_ammo = 4;
        r5_snap.hud.gadget2_ammo = 100;
        r5_snap.hud.gadget3_ammo = 3;
        r5_snap.hud.gadget3_max_ammo = 3;
        r5_snap.hud.gadget3_cooldown = 4.25f;
        r5_snap.hud.special_tool_ammo = 2;
        r5_snap.hud.tactical_gear_ammo = 1;
        r5_snap.hud.grenades = 2;
        r5_snap.hud.max_grenades = 3;
        r5_snap.hud.reserve_ammo = 150;
        r5_snap.hud.laser_sight_on = true;
        r5_snap.hud.weapon_suppressed = true;
        server.BroadcastSnapshot(r5_snap, 45u);

        RenderFrameData r5_rx{};
        bool got_r5_hdr = false;
        for (int attempt = 0; attempt < 30; ++attempt) {
            std::this_thread::sleep_for(std::chrono::milliseconds(4));
            if (client.Poll(1.0f / 60.0f, r5_rx) &&
                r5_rx.hud.active_slot == 6u &&
                r5_rx.hud.available_slots_mask == 0x17Fu) {
                got_r5_hdr = true;
                break;
            }
        }
        CHECK(got_r5_hdr, "Wave A R5: hud.active_slot / available_slots_mask failed to replicate in PktWorldHeaderFixed");
        CHECK(r5_rx.hud.gadget1_id == KitGadgetId::AtLauncher &&
              r5_rx.hud.gadget2_id == KitGadgetId::RepairTorch &&
              r5_rx.hud.gadget3_id == KitGadgetId::AtMine,
              "Wave A R5: gadget1/2/3 IDs failed to replicate");
        CHECK(r5_rx.hud.gadget3_ammo == 3 && r5_rx.hud.gadget3_max_ammo == 3 &&
              std::abs(r5_rx.hud.gadget3_cooldown - 4.25f) < 0.02f &&
              r5_rx.hud.special_tool_ammo == 2 && r5_rx.hud.tactical_gear_ammo == 1 &&
              r5_rx.hud.sidearm_ammo == 12 && r5_rx.hud.grenades == 2 &&
              r5_rx.hud.laser_sight_on && r5_rx.hud.weapon_suppressed,
              "Wave A R5: slots 6-9 ammo/cooldowns & tactical flags failed to replicate");
        std::printf("[PASS] Wave A R5 Net: 1-9 slots, scroll_slot_delta, active_slot, available_slots_mask & gadget3 verified!\n");
    }

    // 7e. Sounds: every event reaches a joined player once, with everything the audio engine picks the clip from
    {
        for (int i = 0; i < 4; ++i) {
            client.Poll(1.0f / 60.0f, client_frame);
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        RenderFrameData snd = srv_frame;
        snd.combat_intensity = 0.6f;
        snd.active_grenades = {{snd.hud.pos.x + 5.0f, 2.0f, snd.hud.pos.z}, {snd.hud.pos.x + 900.0f, 3.0f, snd.hud.pos.z}};
        snd.hud.flight.active = true;
        snd.hud.flight.missile_locked = true;
        snd.hud.flight.rwr_missile_inbound = true;
        snd.hud.flight.rwr_missile_dist_m = 123.4f;
        snd.hud.vehicle_damage_tier = 2u;
        snd.hud.commander.arty_active = true;
        snd.hud.commander.arty_target = {40.0f, 5.0f, -60.0f};
        snd.hud.spot_banner_timer = 2.0f;
        std::snprintf(snd.hud.spot_banner_text, sizeof(snd.hud.spot_banner_text), "ENEMY JET SPOTTED");

        auto run_tick = [&](uint32_t tick, std::vector<AudioEvent> evs) {
            snd.audio_events = std::move(evs);
            server.BroadcastSnapshot(snd, tick);
        };
        std::vector<AudioEvent> got;
        auto collect = [&]() {
            for (int i = 0; i < 3; ++i) {
                std::this_thread::sleep_for(std::chrono::milliseconds(3));
                client.Poll(1.0f / 60.0f, client_frame);
                got.insert(got.end(), client_frame.audio_events.begin(), client_frame.audio_events.end());
            }
        };

        AudioEvent shot{SoundEventType::RifleShot, snd.hud.pos, 0.93f, 1.037f, true};
        shot.primary_weapon_id = 7u;
        shot.gadget_id = 3u;
        shot.silenced = 1u;
        shot.barrel = 2u;
        shot.team = 2u;
        shot.sidearm_id = 5u;
        AudioEvent plane{SoundEventType::CustomSound, {120.5f, 60.0f, -300.25f}, 1.25f, 0.88f, false, "gau8", {-80.0f, 12.0f, 140.0f}, 750.0f};
        plane.tc_surface = 9u;
        AudioEvent radio{SoundEventType::RadioCallout, snd.hud.pos, 0.8f, 1.0f, false, "radio_flag_captured"};
        radio.is_radio = true;
        AudioEvent reload{SoundEventType::CustomSound, snd.hud.pos, 0.85f, 1.0f, true, "reload"};
        reload.is_reload_empty = 1u;

        run_tick(5000u, {shot, plane});
        collect();
        run_tick(5001u, {radio, reload});
        collect();
        for (uint32_t t = 5002u; t < 5006u; ++t) { run_tick(t, {}); collect(); }

        CHECK(got.size() == 4u, ("Expected 4 sounds, each once, got " + std::to_string(got.size())).c_str());
        CHECK(got[0].type == SoundEventType::RifleShot && got[0].is_player && !got[0].is_radio && got[0].sound_name.empty() &&
              got[0].primary_weapon_id == 7u && got[0].gadget_id == 3u && got[0].silenced == 1u && got[0].barrel == 2u &&
              got[0].team == 2u && std::abs(got[0].volume - 0.93f) < 0.006f && std::abs(got[0].pitch - 1.037f) < 0.001f,
              "The player's own shot lost its weapon, barrel or silencer on the way");
        CHECK(got[0].sidearm_id == 5u && got[0].tc_surface == 0xFFu && got[1].sidearm_id == 0u && got[1].tc_surface == 9u,
              "A sound lost its pistol or the ground it was made on");
        CHECK(got[1].sound_name == "gau8" && distance(got[1].pos, plane.pos) < 0.1f && distance(got[1].velocity, plane.velocity) < 0.1f &&
              got[1].max_dist == 750.0f && !got[1].is_player, "A 3D sound lost its name, place, speed or range");
        CHECK(got[2].is_radio && got[2].sound_name == "radio_flag_captured", "Radio call lost");
        CHECK(got[3].sound_name == "reload" && got[3].is_reload_empty == 1u && got[3].is_player, "Reload sound lost");

        CHECK(std::abs(client_frame.combat_intensity - 0.6f) < 0.01f && client_frame.active_grenades.size() == 2u &&
              std::abs(client_frame.active_grenades[0].x - (snd.hud.pos.x + 5.0f)) < 0.1f,
              "Battle roar or grenades in the air did not reach the client");
        CHECK(client_frame.hud.flight.warnings_only && client_frame.hud.flight.missile_locked && client_frame.hud.flight.rwr_missile_inbound &&
              std::abs(client_frame.hud.flight.rwr_missile_dist_m - 123.4f) < 0.1f && !client_frame.hud.flight.stall_warning &&
              client_frame.hud.vehicle_damage_tier == 2u && client_frame.hud.commander.arty_active &&
              distance(client_frame.hud.commander.arty_target, snd.hud.commander.arty_target) < 0.1f &&
              std::string(client_frame.hud.spot_banner_text) == "ENEMY JET SPOTTED",
              "A state behind the warning tones did not reach the client");

        // A crowded tick keeps the player's own sounds, the radio and whatever is loudest at the player's ear
        std::vector<AudioEvent> crowd;
        for (int i = 0; i < 300; ++i) {
            crowd.push_back({SoundEventType::RifleShot, snd.hud.pos + Vec3{static_cast<float>(300 - i), 0.0f, 0.0f}, 0.6f, 1.0f, false});
        }
        crowd.push_back(shot);
        crowd.push_back(radio);
        got.clear();
        run_tick(5010u, crowd);
        collect();
        run_tick(5011u, {});
        collect();
        CHECK(got.size() == net::kMaxSoundsPerTick, "A crowded tick must send exactly the most audible sounds");
        CHECK(got[got.size() - 2].is_player && got.back().is_radio, "A crowded tick dropped the player's own shot or the radio");
        for (size_t i = 0; i + 2 < got.size(); ++i) {
            CHECK(distance(got[i].pos, snd.hud.pos) < 63.5f, "A crowded tick kept a far shot instead of a near one");
        }
        std::printf("[PASS] Sounds: every shot, reload, radio call and warning reaches a joined player exactly once, also with a lost packet!\n");
    }

    // 8. Clean Disconnect
    client2.Disconnect();
    client.Disconnect();
    for (int i = 0; i < 20 && server.GetClientCount() > 0; ++i) {
        server.Poll(1.0f / 60.0f);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    CHECK(server.GetClientCount() == 0, "Server did not remove disconnected client");
    server.Stop();
    std::printf("[PASS] Clean Disconnect & Shutdown verified!\n");

    // 9. TC maps: doors that open by themselves are as far for a joined player as on the server
    {
        MatchConfig tc = cfg;
        tc.mod_name = "TC";
        tc.map_name = "MP_Subway";
        tc.mode = GameMode::Conquest;
        LoadedLevel level;
        level.mod_name = tc.mod_name;
        level.map_name = tc.map_name;
        level.static_placements.resize(1u);
        level.sequences.resize(2u);
        for (LevelSequence& s : level.sequences) s.length = 8.0f;
        level.sequences[1].moves.resize(1u);
        level.sequences[1].moves[0].parts[0].keys = { { 0.0f, 0.0f }, { 1.0f, 2.0f } };

        net::NetServer host;
        net::NetClient guest;
        CHECK(host.Start(tc, kTestDiscPort, &err, true) && guest.Init(&err) && guest.Connect("127.0.0.1", kTestGamePort, "Doorman", &err),
              ("TC session failed: " + err).c_str());
        RenderFrameData frame, seen;
        frame.soldiers.resize(1u);
        const auto pass = [&](int polls) {
            for (int i = 0; i < polls; ++i) {
                host.Poll(1.0f / 60.0f);
                std::this_thread::sleep_for(std::chrono::milliseconds(3));
                guest.Poll(1.0f / 60.0f, seen, &level);
            }
        };
        for (int i = 0; i < 40 && !guest.IsConnected(); ++i) pass(1);
        frame.sequence_times = { -1.0f, 3.0f };
        host.BroadcastSnapshot(frame, 2u);
        pass(3);
        CHECK(seen.sequence_times.size() == 2u && seen.sequence_times[0] < 0.0f && seen.sequence_times[1] >= 3.0f && seen.sequence_times[1] < 3.1f,
              "How far a door has got did not reach the client");
        pass(30);
        CHECK(std::fabs(seen.sequence_times[1] - 3.5f) < 0.1f, "A door has to go on between two packets");
        frame.sequence_times = { -1.0f, -1.0f };
        host.BroadcastSnapshot(frame, 4u);
        pass(3);
        CHECK(seen.sequence_times[1] < 0.0f, "A door that has closed stands open for a joined player");
        // Two halls: the second goes dark, and comes back
        level.power.sections.resize(2u);
        host.BroadcastSnapshot(frame, 6u);
        pass(3);
        CHECK(seen.power.empty(), "Everything has current, and a joined player is told of a cut");
        frame.power = { { false, 1000.0f }, { true, 0.0f } };
        host.BroadcastSnapshot(frame, 8u);
        pass(33);
        CHECK(seen.power.size() == 2u && !seen.power[0].off && seen.power[1].off && std::fabs(seen.power[1].since - 0.5f) < 0.1f && seen.power[0].since > 100.0f,
              "The light does not go out for a joined player");
        frame.power[1] = { false, 0.0f };
        host.BroadcastSnapshot(frame, 10u);
        pass(3);
        CHECK(seen.power.size() == 2u && !seen.power[1].off && seen.power[1].since < 0.1f, "The light does not come back for a joined player");
        guest.Disconnect();
        host.Stop();
        std::printf("[PASS] Doors stand where they do on the server\n");
    }
    if (TestTcNames() != 0 || TestTcHudPackets() != 0 || TestTcSteps() != 0 || TestTcEvents() != 0 || TestTcLooks() != 0 || TestTcLetters() != 0 || TestTcJoined() != 0) return 1;
    std::printf("=== ALL UDP NETCODE TESTS PASSED (0 ERRORS) ===\n");
    return 0;
}

#include "../core/tc_flags.h"
#include "../core/tc_power.h"
#include "../core/tc_rules.h"
#include "../core/tc_things.h"
#include "../core/engine_interfaces.h"
#include "../core/solid_people.h"
#include "../sim/static_collider.h"
#include "net_tc_join.h"
#include "net_tc_letters.h"
#include "net_tc_wheels.h"
#include "net_protocol.h"
#include "net_socket.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace turncoat::net {

namespace {

constexpr uint64_t kConnectRetryUs = 350'000ULL;      // 350 ms
constexpr uint64_t kConnectTimeoutUs = 6'000'000ULL;   // 6 seconds
constexpr uint64_t kHeartbeatIntervalUs = 1'000'000ULL; // 1 second
constexpr uint64_t kServerTimeoutUs = 15'000'000ULL;   // 15 seconds
constexpr uint64_t kDiscoveryExpireUs = 4'500'000ULL;  // 4.5 seconds (flicker-free refresh)
constexpr uint64_t kInputSendIntervalUs = 16'000ULL;   // ~60 Hz input pacing (even at 900 FPS)
constexpr uint64_t kDeployRetryUs = 100'000ULL;        // TC maps: a wish to deploy is repeated until it has come true
constexpr size_t kMostPendingSounds = 1024;
constexpr size_t kMostServersFound = 256;

// Numbers of a packet as they are, not packed: anything may be in them
bool AllSane(std::initializer_list<float> v, float most = 1.0e6f) {
    return std::all_of(v.begin(), v.end(), [&](float x) { return std::isfinite(x) && std::fabs(x) <= most; });
}

struct DiscoveredEntry {
    ServerListing listing;
    uint64_t last_seen_us = 0;
};

enum class ConnState : uint8_t {
    Disconnected = 0,
    Connecting = 1,
    Connected = 2
};

inline float LerpAngleRad(float a, float b, float t) {
    float diff = wrap_angle(b - a);
    return a + diff * t;
}

inline const VehicleMeshSet* ResolveVehicleMeshes(
    const LoadedLevel* level,
    VehicleKind kind,
    int32_t team = 1,
    const std::string& name = "")
{
    if (!level) return nullptr;
    std::string name_lo = name;
    for (char& ch : name_lo) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    switch (kind) {
        case VehicleKind::StealthHeli:    return &level->stealth_heli_meshes;
        case VehicleKind::Interceptor:       return &level->interceptor_meshes;
        case VehicleKind::ATeamVan:   return &level->ateam_van_meshes;
        case VehicleKind::MobileAA:
            if (level->mobile_aa_meshes.body_mesh_id >= 0) return &level->mobile_aa_meshes;
            if (team == 2 && level->opfor_ifv_meshes.body_mesh_id >= 0) return &level->opfor_ifv_meshes;
            return (level->lav_meshes.body_mesh_id >= 0) ? &level->lav_meshes : &level->tank_meshes;
        case VehicleKind::Tank:
            if (name_lo.find("btr90") != std::string::npos || name_lo.find("btr-90") != std::string::npos ||
                name_lo.find("btr") != std::string::npos) {
                if (level->btr90_meshes.body_mesh_id >= 0) return &level->btr90_meshes;
                if (team == 2 && level->opfor_ifv_meshes.body_mesh_id >= 0) return &level->opfor_ifv_meshes;
                if (level->lav_meshes.body_mesh_id >= 0) return &level->lav_meshes;
            } else if (name_lo.find("bmp") != std::string::npos) {
                if (level->opfor_ifv_meshes.body_mesh_id >= 0) return &level->opfor_ifv_meshes;
            } else if (name_lo.find("lav") != std::string::npos || name_lo.find("bradley") != std::string::npos) {
                if (level->lav_meshes.body_mesh_id >= 0) return &level->lav_meshes;
            } else if (name_lo.find("apc") != std::string::npos) {
                if (team == 2 && level->opfor_ifv_meshes.body_mesh_id >= 0) return &level->opfor_ifv_meshes;
                if (team == 1 && level->lav_meshes.body_mesh_id >= 0) return &level->lav_meshes;
                if (level->btr90_meshes.body_mesh_id >= 0) return &level->btr90_meshes;
                if (level->lav_meshes.body_mesh_id >= 0) return &level->lav_meshes;
            }
            if (team == 2 && level->opfor_tank_meshes.body_mesh_id >= 0) return &level->opfor_tank_meshes;
            return (level->tank_meshes.body_mesh_id >= 0 || level->opfor_tank_meshes.body_mesh_id < 0)
                ? &level->tank_meshes : &level->opfor_tank_meshes;
        case VehicleKind::Jeep:
            if (name_lo.find("dpv") != std::string::npos && level->dpv_meshes.body_mesh_id >= 0) {
                return &level->dpv_meshes;
            }
            return (team == 2 && level->opfor_jeep_meshes.body_mesh_id >= 0) ? &level->opfor_jeep_meshes : &level->jeep_meshes;
        case VehicleKind::Boat:
            return (team == 2 && level->opfor_boat_meshes.body_mesh_id >= 0) ? &level->opfor_boat_meshes : &level->boat_meshes;
        case VehicleKind::BlackHawk:
            if (team == 2 && level->opfor_blackhawk_meshes.body_mesh_id >= 0) return &level->opfor_blackhawk_meshes;
            return (level->blackhawk_meshes.body_mesh_id >= 0) ? &level->blackhawk_meshes : &level->attack_heli_meshes;
        case VehicleKind::Heli:
            if (team == 2 && level->hind_meshes.body_mesh_id >= 0) return &level->hind_meshes;
            return (level->attack_heli_meshes.body_mesh_id >= 0) ? &level->attack_heli_meshes : &level->stealth_heli_meshes;
        case VehicleKind::A10Warthog:
            return (level->a10_meshes.body_mesh_id >= 0) ? &level->a10_meshes : &level->jet_meshes;
        case VehicleKind::Jet:
            if ((name_lo.find("f35") != std::string::npos || name_lo.find("f-35") != std::string::npos) &&
                level->f35b_meshes.body_mesh_id >= 0) {
                return &level->f35b_meshes;
            }
            if (team == 2) {
                if ((name_lo.find("su-47") != std::string::npos || name_lo.find("su47") != std::string::npos ||
                     name_lo.find("berkut") != std::string::npos) && level->su47_meshes.body_mesh_id >= 0) {
                    return &level->su47_meshes;
                }
                if (level->opfor_jet_meshes.body_mesh_id >= 0) return &level->opfor_jet_meshes;
                if (level->su47_meshes.body_mesh_id >= 0) return &level->su47_meshes;
            }
            return &level->jet_meshes;
        default:                      return &level->jeep_meshes;
    }
}

inline const char* DefaultVehicleName(VehicleKind kind) {
    switch (kind) {
        case VehicleKind::StealthHeli:    return "STEALTH_HELI";
        case VehicleKind::Interceptor:       return "K.I.T.T.";
        case VehicleKind::ATeamVan:   return "A-TEAM VAN";
        case VehicleKind::MobileAA:   return "MOBILE AA";
        case VehicleKind::Tank:       return "M1A2 ABRAMS";
        case VehicleKind::Jeep:       return "HMMWV";
        case VehicleKind::Boat:       return "PATROL BOAT";
        case VehicleKind::BlackHawk:  return "UH-60 BLACK HAWK";
        case VehicleKind::Heli:       return "ATTACK HELI";
        case VehicleKind::A10Warthog: return "A-10 WARTHOG";
        case VehicleKind::Jet:        return "FIGHTER JET";
        default:                      return "VEHICLE";
    }
}

} // namespace

struct NetClient::Impl {
    bool initialized = false;
    detail::UdpSocket disc_sock;
    detail::UdpSocket game_sock;

    // LAN Discovery state
    uint32_t discover_nonce = 1;
    std::vector<DiscoveredEntry> discovered_servers;

    // Connection state
    ConnState state = ConnState::Disconnected;
    sockaddr_in server_addr{};
    std::string server_ip;
    uint16_t server_port = kDefaultGamePort;
    std::string player_name = "TC2Player";
    uint32_t connect_nonce = 1;
    uint16_t client_id = 0;
    MatchConfig server_config{};
    std::string refused;             // why the server has not let us in
    // TC maps: the player as the server and their own hands have them, see net_tc_join.h
    TcJoin join;
    WheelsIn wheels;                     // TC's vehicles
    PktDeployTc go{};
    bool go_waits = false;
    uint64_t last_go_send_us = 0;
    PktClientInput asks{};           // only what the player has asked for: goes along until they ask for something else
    LettersIn letters;               // for their career and their Battlelog, which stay on this computer
    LettersRead read;
    std::vector<Letter> opened;
    uint8_t rank = 0u;
    float smoothing = 1.0f;

    // TC maps: the objects that do not belong to the mode being played
    const LoadedLevel* masked_level = nullptr;
    uint8_t masked_mode = 0u;
    uint32_t mask_version = 0u;
    std::vector<PieceMaskState> mode_masks;

    uint64_t connect_start_us = 0;
    uint64_t last_connect_send_us = 0;
    uint64_t last_server_recv_us = 0;
    uint64_t last_heartbeat_send_us = 0;
    uint64_t last_input_send_us = 0;
    uint32_t heartbeat_seq = 1;
    uint32_t deploy_seq = 1;
    uint32_t input_seq = 1;
    uint8_t last_deploy_camo = 0u;
    uint8_t last_deploy_primary_weapon_id = 0u;
    float ping_ms = 0.0f;

    // 60 Hz input accumulator (prevents 900 FPS packet flood while preserving every mouse delta & edge press)
    float accum_mouse_dx = 0.0f;
    float accum_mouse_dy = 0.0f;
    uint32_t pending_edge_btns = 0;
    int32_t pending_weapon_slot = 0;
    int32_t pending_equip_slot = 0;
    int32_t pending_scroll_slot_delta = 0;
    int32_t pending_seat_select = 0;
    int32_t pending_vehicle_cam_select = -1;
    int32_t pending_bot_delta = 0;
    float latest_move_fwd = 0.0f;
    float latest_move_right = 0.0f;
    bool latest_sprint = false;

    // World snapshot assembly & smooth interpolation buffers
    bool has_world_snapshot = false;
    uint32_t last_world_tick = 0;
    float server_time_sec = 0.0f;
    float aspect_ratio = 16.0f / 9.0f;
    uint8_t field_of_view = kFovUsual;

    // Local predicted player camera/position (zero rubber-banding!)
    bool has_pred_pose = false;
    Vec3 pred_pos{};
    float pred_pace = 0.0f;         // m/s they got ahead with the last step
    PeopleAround around;            // nobody walks through anybody here either
    std::vector<SoldierInstance> people_near;
    bool own_in_picture = false;     // NetClient::ShowOwnSoldier
    float pred_yaw = 0.0f;
    float pred_pitch = 0.0f;
    Vec3 auth_pos{};
    float auth_yaw = 0.0f;
    float auth_pitch = 0.0f;
    bool has_auth_pose = false;

    WarStats latest_stats{};
    PlayerHudState latest_hud{};
    std::vector<ControlPointState> latest_cps;

    // Soldiers: target (latest quantized server state) + smooth interpolated render state
    std::vector<SoldierInstance> target_soldiers;
    std::vector<uint8_t> target_soldier_camos;
    std::vector<uint16_t> target_soldier_variants;
    std::vector<uint8_t> soldier_valid;
    bool looks_there = false; // the server also tells what everybody holds and does, see PktSoldierChunkHeader::looks
    std::vector<SoldierLook> target_looks; // only what goes with their places
    uint32_t soldiers_tick = 0u;           // of the newest places
    // Whoever is far away is told less often: until then they go on as they have gone
    struct Track { Vec3 at{}, vel{}; uint32_t tick = 0u; float since = 0.0f; };
    std::vector<Track> tracks;
    float tick_s = 1.0f / 60.0f, told_time_sec = 0.0f; // of the server, by its clock
    std::vector<SoldierInstance> interp_soldiers;

    // Vehicles: target + smooth interpolated
    std::vector<VehicleRenderState> target_vehicles;
    std::vector<uint8_t> vehicle_valid;
    std::vector<VehicleRenderState> interp_vehicles;

    // FX double-buffer staging (by server tick)
    uint32_t tracer_tick = 0;
    std::vector<TracerInstance> latest_tracers;
    uint32_t particle_tick = 0;
    std::vector<ParticleInstance> latest_particles;

    // Sounds waiting for the next frame, each played once although it arrives twice
    struct PendingSound {
        uint32_t server_ms = 0;
        AudioEvent ev;
    };
    std::vector<PendingSound> pending_sounds;
    std::array<uint32_t, 1024> heard_sound_seq{};
    bool has_audio_state = false;
    uint32_t audio_ms = 0;
    float latest_combat_intensity = 0.0f;
    std::vector<Vec3> latest_grenades;

    // R1.5 + F-R5 + S64 + Wave B Rush replicated state
    AudioEnvZone latest_audio_env_zone = AudioEnvZone::Open;
    uint32_t tactical_tick = 0;
    TacticalBeamRenderState latest_tactical_beam{};
    uint32_t rush_tick = 0;

    // PKT_GADGET_CHUNK double-buffered staging (prevents phantom zeroed gadgets on partial chunk loss)
    bool has_gadget_snapshot = false;
    uint32_t committed_gadget_tick = 0;
    std::vector<DeployedGadgetRenderInstance> latest_gadgets;

    bool has_staging_gadget = false;
    uint32_t staging_gadget_tick = 0;
    uint16_t staging_gadget_total = 0;
    uint32_t staging_gadget_received = 0;
    std::vector<DeployedGadgetRenderInstance> staging_gadgets;
    std::vector<uint8_t> staging_gadget_seen;

    // R2.1: StaticDamageState double-buffered chunk assembly
    bool has_static_damage_snapshot = false;
    uint32_t committed_static_damage_tick = 0;
    std::vector<StaticDamageState> latest_damaged_statics;

    bool has_staging_static_damage = false;
    uint32_t staging_static_damage_tick = 0;
    uint16_t staging_static_damage_total = 0;
    uint32_t staging_static_damage_received = 0;
    std::vector<StaticDamageState> staging_damaged_statics;
    std::vector<uint8_t> staging_static_damage_seen;

    // TC maps: pieces of objects that are gone, and the game mode whose objects stand on the map
    struct PieceSlot { uint32_t index; uint32_t tick; };
    std::vector<PieceMaskState> latest_piece_masks;
    std::unordered_map<uint32_t, PieceSlot> piece_slots; // by placement
    uint32_t piece_epoch = 0;
    uint32_t piece_tick = 0;
    uint32_t piece_version = 0x80000000u; // never that of a match played on this machine
    uint8_t piece_mode_bit = 0;
    uint32_t round = 0;                          // RenderFrameData::round: goes up with every list that begins a match

    // and how far its doors have got, see RenderFrameData. They go on by themselves between two packets.
    std::vector<float> sequence_times;
    std::vector<float> told_times;       // as the last packet had them
    std::vector<uint8_t> sequence_stands; // it has not moved between the last two
    uint32_t moves_tick = 0;
    // The halls without current. How long ago it was cut or came back everybody counts for themselves.
    uint16_t dark = 0u;
    std::array<float, kMaxPowerSections> dark_since{};

    // Sprint 17: Incoming multiplayer chat queue
    std::vector<std::string> pending_chat_msgs;

    // M3: Lazily cached static collider for underground Metro prediction & static damage sync
    turncoat::sim::StaticCollider cached_collider;
    const LoadedLevel* cached_collider_level = nullptr;
    std::string cached_collider_map;
    size_t cached_collider_placements = 0;
    std::vector<uint8_t> cached_hidden_statics;
    PieceMaskTable cached_pieces;
    LevelMovers cached_movers;

    void EnsureAndSyncCollider(const LoadedLevel* level) {
        if (!level || !PlaysTcRules(*level)) {
            if (cached_collider_level != nullptr) {
                cached_collider.Clear();
                cached_collider_level = nullptr;
                cached_collider_map.clear();
                cached_collider_placements = 0u;
                cached_hidden_statics.clear();
                cached_pieces = {};
                cached_movers = {};
                join = {}; // where they stood was there
                wheels = {};
            }
            return;
        }
        if (cached_collider_level != level ||
            cached_collider_map != level->map_name ||
            cached_collider_placements != level->static_placements.size()) {
            cached_collider.Build(*level);
            cached_collider.SetTerrain(&level->terrain);
            cached_collider_level = level;
            cached_collider_map = level->map_name;
            cached_collider_placements = level->static_placements.size();
            cached_hidden_statics.assign(level->static_placements.size(), 0u);
            cached_pieces.Reset(InitialPieceMasks(*level));
            cached_movers = InitialMovers(*level, false);
        }
        cached_movers.Apply(sequence_times, [&](const LevelMovers::Object& o) { cached_collider.MovePlacement(o.how.placement, o.by); });
        if (!cached_hidden_statics.empty()) {
            std::vector<uint8_t> desired(cached_hidden_statics.size(), 0u);
            for (const StaticDamageState& sd : latest_damaged_statics) {
                if (sd.hide_mesh && sd.placement_idx < desired.size()) {
                    desired[sd.placement_idx] = 1u;
                }
            }
            for (size_t pi = 0; pi < desired.size(); ++pi) {
                if (desired[pi] != cached_hidden_statics[pi]) {
                    if (desired[pi] != 0u) {
                        cached_collider.DisablePlacement(static_cast<uint32_t>(pi));
                    } else {
                        cached_collider.EnablePlacement(static_cast<uint32_t>(pi));
                    }
                    cached_hidden_statics[pi] = desired[pi];
                }
            }
        }
        if (piece_mode_bit == 0u) return;
        const bool other_mode = cached_collider.GameModeBit() != piece_mode_bit;
        if (other_mode) cached_collider.SetGameMode(piece_mode_bit);
        cached_pieces.Apply(latest_piece_masks, piece_version, [&](uint32_t p) { cached_collider.SetHidden(p, cached_pieces.now[p]); });
        if (other_mode) for (const PieceMaskState& s : latest_piece_masks) cached_collider.SetHidden(s.placement_idx, s.hidden);
    }

    void ClearPieceMasks() {
        latest_piece_masks.clear();
        piece_slots.clear();
        piece_epoch = 0;
        piece_tick = 0;
        ++piece_version;
    }

    void ResetWorldState() {
        join = {};
        masked_level = nullptr; // the next server's map comes to the same place in memory
        wheels = {};
        go_waits = false;
        asks = {};
        asks.watch = -1;
        letters = {};
        read = {};
        has_world_snapshot = false;
        last_world_tick = 0;
        server_time_sec = 0.0f;
        has_pred_pose = false;
        has_auth_pose = false;
        last_input_send_us = 0;
        accum_mouse_dx = 0.0f;
        accum_mouse_dy = 0.0f;
        pending_edge_btns = 0;
        pending_weapon_slot = 0;
        pending_equip_slot = 0;
        pending_scroll_slot_delta = 0;
        pending_seat_select = 0;
        pending_vehicle_cam_select = -1;
        pending_bot_delta = 0;
        latest_move_fwd = 0.0f;
        latest_move_right = 0.0f;
        latest_sprint = false;
        latest_stats = {};
        latest_hud = {};
        latest_hud.tc.life = TcLifeState::Dead; // until the server says otherwise
        last_deploy_camo = 0u;
        last_deploy_primary_weapon_id = 0u;
        latest_cps.clear();
        target_soldiers.clear();
        target_looks.clear();
        tracks.clear();
        soldiers_tick = 0u;
        target_soldier_camos.clear();
        target_soldier_variants.clear();
        soldier_valid.clear();
        interp_soldiers.clear();
        target_vehicles.clear();
        vehicle_valid.clear();
        interp_vehicles.clear();
        latest_tracers.clear();
        latest_particles.clear();
        pending_sounds.clear();
        heard_sound_seq.fill(0u);
        has_audio_state = false;
        audio_ms = 0;
        latest_combat_intensity = 0.0f;
        latest_grenades.clear();
        latest_audio_env_zone = AudioEnvZone::Open;
        tactical_tick = 0;
        latest_tactical_beam = {};
        rush_tick = 0;
        has_gadget_snapshot = false;
        committed_gadget_tick = 0;
        latest_gadgets.clear();
        has_staging_gadget = false;
        staging_gadget_tick = 0;
        staging_gadget_total = 0;
        staging_gadget_received = 0;
        staging_gadgets.clear();
        staging_gadget_seen.clear();
        has_static_damage_snapshot = false;
        committed_static_damage_tick = 0;
        for (size_t pi = 0; pi < cached_hidden_statics.size(); ++pi) {
            if (cached_hidden_statics[pi] != 0u) {
                cached_collider.EnablePlacement(static_cast<uint32_t>(pi));
                cached_hidden_statics[pi] = 0u;
            }
        }
        latest_damaged_statics.clear();
        has_staging_static_damage = false;
        staging_static_damage_tick = 0;
        staging_static_damage_total = 0;
        staging_static_damage_received = 0;
        staging_damaged_statics.clear();
        staging_static_damage_seen.clear();
        ClearPieceMasks();
        piece_mode_bit = 0;
        sequence_times.clear();
        told_times.clear();
        sequence_stands.clear();
        moves_tick = 0;
        dark = 0u;
        pending_chat_msgs.clear();
    }

    void HandleDiscoverResp(const sockaddr_in& from, const PktDiscoverResp& resp, uint64_t now_us) {
        // Accept replies to current or previous refresh nonce so rapid refreshes never drop in-flight replies
        if (resp.nonce != discover_nonce && (resp.nonce + 1u) != discover_nonce) return;

        ServerListing item{};
        item.host_ip = detail::SockAddrIp(from);
        if (item.host_ip == "0.0.0.0") item.host_ip = "127.0.0.1";
        item.port = resp.game_port;
        item.server_name = ReadFixedStr(resp.server_name, sizeof(resp.server_name));
        item.mod_name = ReadFixedStr(resp.mod_name, sizeof(resp.mod_name));
        item.map_name = ReadFixedStr(resp.map_name, sizeof(resp.map_name));
        item.mode = GameModeFromByte(resp.mode);
        item.bot_count = resp.bot_count;
        item.human_count = resp.human_count;
        item.max_humans = resp.max_humans;
        item.t1_tickets = resp.t1_tickets;
        item.t2_tickets = resp.t2_tickets;
        for (size_t i = 0u; i < std::min<size_t>(resp.rule_count, kTcRules); ++i) item.tc_server.Set(static_cast<TcRule>(i), resp.rules[i]);
        if (now_us >= resp.echo_timestamp_us) {
            item.ping_ms = static_cast<float>(now_us - resp.echo_timestamp_us) * 0.001f;
        } else {
            item.ping_ms = 0.5f;
        }

        // Deduplicate by (host_ip, port) — keep freshest metadata & smoothed ping
        for (auto& existing : discovered_servers) {
            if (existing.listing.host_ip == item.host_ip && existing.listing.port == item.port) {
                if (resp.nonce == discover_nonce && existing.last_seen_us == now_us) {
                    item.ping_ms = std::min(existing.listing.ping_ms, item.ping_ms);
                }
                existing.listing = std::move(item);
                existing.last_seen_us = now_us;
                return;
            }
        }
        if (discovered_servers.size() < kMostServersFound) discovered_servers.push_back(DiscoveredEntry{std::move(item), now_us});
    }

    void SendConnectReq(uint64_t now_us) {
        PktConnectReq req{};
        req.client_timestamp_us = now_us;
        req.client_nonce = connect_nonce;
        CopyFixedStr(req.player_name, sizeof(req.player_name), player_name);
        detail::SendTypedPacket(game_sock, server_addr, PacketType::PKT_CONNECT_REQ, 0, req);
        last_connect_send_us = now_us;
    }

    void ProcessGamePacket(const sockaddr_in& from, const uint8_t* buf, size_t len, uint64_t now_us) {
        PacketHeader hdr{};
        if (!ValidatePacketHeader(buf, len, hdr)) return;

        const uint8_t* payload = buf + sizeof(PacketHeader);
        const size_t plen = hdr.payload_size;
        const auto type = static_cast<PacketType>(hdr.type);

        if (type == PacketType::PKT_DISCOVER_RESP) {
            if (plen >= kLeastDiscoverResp) {
                PktDiscoverResp resp{};
                std::memcpy(&resp, payload, std::min(plen, sizeof(resp)));
                HandleDiscoverResp(from, resp, now_us);
            }
            return;
        }

        if (state == ConnState::Disconnected || !detail::SockAddrEqual(from, server_addr)) return;
        last_server_recv_us = now_us;

        switch (type) {
            case PacketType::PKT_CONNECT_ACK: {
                if (plen < sizeof(PktConnectAck)) break;
                PktConnectAck ack{};
                std::memcpy(&ack, payload, sizeof(ack));
                if (ack.client_nonce != connect_nonce) break;
                if (state == ConnState::Connected && !ack.accepted) break;
                if (ack.accepted) {
                    client_id = ack.assigned_client_id;
                    state = ConnState::Connected;
                    server_config.server_name = ReadFixedStr(ack.server_name, sizeof(ack.server_name));
                    server_config.mod_name = ReadFixedStr(ack.mod_name, sizeof(ack.mod_name));
                    server_config.map_name = ReadFixedStr(ack.map_name, sizeof(ack.map_name));
                    server_config.mode = GameModeFromByte(ack.mode);
                    server_config.weather = SanitizeWeatherPreset(ack.weather);
                    server_config.bot_count = ack.bot_count;
                    server_config.team1_ratio_pct = ack.team1_ratio_pct;
                    server_config.tc_rules = ack.tc_rules != 0u;
                    server_config.port = server_port;
                    if (now_us >= ack.echo_timestamp_us) {
                        ping_ms = static_cast<float>(now_us - ack.echo_timestamp_us) * 0.001f;
                    }
                } else {
                    state = ConnState::Disconnected;
                    client_id = 0;
                    refused = ReadFixedStr(ack.reject_reason, sizeof(ack.reject_reason));
                }
                break;
            }

            case PacketType::PKT_OWN_STATE: {
                if (!PlaysTcRules(server_config)) break;
                join.OwnState(payload, plen, (hdr.flags & kHeaderYouPlay) != 0u, latest_hud);
                // Whoever is on the field has got there by another wish: this one would go on asking until they are dead. And no
                // wish lives longer than its round, or the next one begins with a soldier nobody plays.
                if (join.Deployed() == go.base.deploy_seq || latest_hud.round_over || (join.Plays() && !join.Away() && latest_hud.player_alive)) go_waits = false;
                break;
            }
            case PacketType::PKT_HUD_PART:
                if (PlaysTcRules(server_config)) join.HudPacket(payload, plen, latest_hud);
                break;
            case PacketType::PKT_PEOPLE_MARKS:
                if (PlaysTcRules(server_config)) join.Marks(payload, plen);
                break;
            case PacketType::PKT_PEOPLE_LOOKS:
                if (PlaysTcRules(server_config)) join.Looks(payload, plen);
                break;
            case PacketType::PKT_TC_EVENTS:
                if (PlaysTcRules(server_config)) join.Events(payload, plen);
                break;
            case PacketType::PKT_LETTER:
                opened.clear();
                letters.Take(payload, plen, opened);
                for (const Letter& l : opened) read.Open(l);
                break;

            case PacketType::PKT_WORLD_HEADER: {
                if (plen < sizeof(PktWorldHeaderFixed)) break;
                PktWorldHeaderFixed wh{};
                std::memcpy(&wh, payload, sizeof(wh));
                if (!AllSane({ wh.server_time_sec, wh.sim_ms, wh.path_ms, wh.combat_ms, wh.player_x, wh.player_y, wh.player_z, wh.hp, wh.max_hp, wh.vehicle_speed,
                               wh.vehicle_alt, wh.turbo_energy, wh.hitmarker_timer, wh.damage_flash_timer, wh.muzzle_flash_timer, wh.death_timer, wh.weapon_recoil,
                               wh.weapon_bob, wh.hit_dir_angle, wh.reload_progress }) || !AllSane({ wh.player_yaw, wh.player_pitch }, 100.0f)) break;
                if (has_world_snapshot && wh.server_tick < last_world_tick && (last_world_tick - wh.server_tick) > 300u) {
                    // Server restarted round/simulation tick counter: accept fresh snapshot epoch
                    has_static_damage_snapshot = false;
                    committed_static_damage_tick = 0u;
                    has_staging_static_damage = false;
                    staging_static_damage_tick = 0u;
                    staging_static_damage_received = 0u;
                    staging_damaged_statics.clear();
                    staging_static_damage_seen.clear();
                    latest_damaged_statics.clear();
                    last_world_tick = wh.server_tick;
                } else if (has_world_snapshot && static_cast<int32_t>(wh.server_tick - last_world_tick) < 0) {
                    break; // Ignore stale out-of-order header
                }
                if (has_world_snapshot && wh.server_tick > last_world_tick) {
                    const float each = (wh.server_time_sec - told_time_sec) / static_cast<float>(wh.server_tick - last_world_tick);
                    if (each > 0.002f && each < 0.2f) tick_s = each;
                }
                told_time_sec = wh.server_time_sec;
                has_world_snapshot = true;
                last_world_tick = wh.server_tick;
                server_time_sec = wh.server_time_sec;

                if (wh.echo_client_timestamp_us > 0 && now_us >= wh.echo_client_timestamp_us) {
                    const float sample_ms = static_cast<float>(now_us - wh.echo_client_timestamp_us) * 0.001f;
                    ping_ms = (ping_ms <= 0.001f) ? sample_ms : lerp(ping_ms, sample_ms, 0.25f);
                }

                latest_stats.total_soldiers = wh.total_soldiers;
                latest_stats.team1_alive = wh.team1_alive;
                latest_stats.team2_alive = wh.team2_alive;
                latest_stats.team1_casualties = wh.team1_casualties;
                latest_stats.team2_casualties = wh.team2_casualties;
                latest_stats.team1_tickets = wh.team1_tickets;
                latest_stats.team2_tickets = wh.team2_tickets;
                latest_stats.sim_ms = wh.sim_ms;
                latest_stats.path_ms = wh.path_ms;
                latest_stats.combat_ms = wh.combat_ms;
                latest_stats.active_threads = wh.active_threads;
                latest_stats.active_projectiles = wh.active_projectiles;
                latest_stats.active_particles = wh.active_particles;
                latest_stats.map_name = server_config.map_name;

                auth_pos = {wh.player_x, wh.player_y, wh.player_z};
                auth_yaw = wh.player_yaw;
                auth_pitch = wh.player_pitch;
                has_auth_pose = true;

                // Reconcile local prediction smoothly (snap on big teleport/deploy/vehicle transition)
                if (!has_pred_pose || distance(pred_pos, auth_pos) > 3.5f || wh.in_vehicle_idx >= 0) {
                    pred_pos = auth_pos;
                    if (!has_pred_pose) {
                        pred_yaw = auth_yaw;
                        pred_pitch = auth_pitch;
                    }
                    has_pred_pose = true;
                } else {
                    pred_pos = lerp(pred_pos, auth_pos, 0.22f);
                }

                latest_hud.pos = pred_pos;
                latest_hud.yaw = has_pred_pose ? pred_yaw : auth_yaw;
                latest_hud.pitch = has_pred_pose ? pred_pitch : auth_pitch;
                latest_hud.hp = wh.hp;
                latest_hud.max_hp = wh.max_hp;
                latest_hud.team = std::min<uint8_t>(wh.player_team, 4u);
                latest_hud.player_team = std::min<uint8_t>(wh.player_team, 4u);
                latest_hud.kit = static_cast<KitId>(std::min<uint8_t>(wh.kit, static_cast<uint8_t>(KitId::Count) - 1));
                latest_hud.weapon_idx = std::min<uint8_t>(wh.weapon_idx, 4u);
                if (!PlaysTcRules(server_config)) latest_hud.in_vehicle_idx = wh.in_vehicle_idx; // else it comes with the own state
                latest_hud.in_vehicle_kind = static_cast<VehicleKind>(std::min<uint32_t>(wh.in_vehicle_kind, static_cast<uint32_t>(VehicleKind::MobileAA)));
                latest_hud.ammo = wh.ammo;
                latest_hud.max_ammo = wh.max_ammo;
                latest_hud.vehicle_speed = wh.vehicle_speed;
                latest_hud.vehicle_alt = wh.vehicle_alt;
                latest_hud.turbo_energy = wh.turbo_energy;
                latest_hud.hitmarker_timer = wh.hitmarker_timer;
                latest_hud.damage_flash_timer = wh.damage_flash_timer;
                latest_hud.muzzle_flash_timer = wh.muzzle_flash_timer;
                if (!join.Told()) { // TC maps: the own state says it, and it is newer
                    latest_hud.death_timer = wh.death_timer;
                    latest_hud.winner_team = wh.winner_team;
                    latest_hud.player_alive = (wh.hud_flags & kHudPlayerAlive) != 0;
                    latest_hud.round_over = (wh.hud_flags & kHudRoundOver) != 0;
                }
                latest_hud.weapon_recoil = wh.weapon_recoil;
                latest_hud.weapon_bob = wh.weapon_bob;
                latest_hud.hit_dir_angle = wh.hit_dir_angle;
                latest_hud.score = wh.score;
                latest_hud.kills = wh.kills;
                latest_hud.deaths = wh.deaths;
                server_config.weather = SanitizeWeatherPreset(wh.weather);
                latest_hud.active_optic = (wh.active_optic < static_cast<uint8_t>(OpticAttachment::Count))
                    ? static_cast<OpticAttachment>(wh.active_optic)
                    : OpticAttachment::IronSights;
                latest_audio_env_zone = (wh.audio_env_zone <= static_cast<uint8_t>(AudioEnvZone::Coast))
                    ? static_cast<AudioEnvZone>(wh.audio_env_zone)
                    : AudioEnvZone::Open;
                latest_hud.primary_weapon_id = static_cast<uint8_t>(ClampPrimaryWeaponId(wh.primary_weapon_id));
                latest_hud.active_slot = std::min<uint8_t>(wh.reserved_wep_pad, static_cast<uint8_t>(KitEquipSlot::Count) - 1u);
                latest_hud.available_slots_mask = (wh.available_slots_mask != 0u)
                    ? static_cast<uint16_t>(wh.available_slots_mask & 0x1FFu)
                    : 0x1FFu;
                auto clamp_gadget = [](uint8_t raw) -> KitGadgetId {
                    return (raw < static_cast<uint8_t>(KitGadgetId::Count))
                        ? static_cast<KitGadgetId>(raw)
                        : KitGadgetId::None;
                };
                latest_hud.gadget1_id = clamp_gadget(wh.gadget1_id);
                latest_hud.gadget2_id = clamp_gadget(wh.gadget2_id);
                latest_hud.gadget3_id = clamp_gadget(wh.gadget3_id);
                latest_hud.grenades = wh.grenades;
                latest_hud.max_grenades = wh.max_grenades;
                latest_hud.c4_planted_count = wh.c4_planted_count;
                latest_hud.active_barrel = (wh.active_barrel < static_cast<uint8_t>(BarrelAttachment::Count))
                    ? static_cast<BarrelAttachment>(wh.active_barrel)
                    : BarrelAttachment::Standard;
                latest_hud.active_underbarrel = (wh.active_underbarrel < static_cast<uint8_t>(UnderbarrelAttachment::Count))
                    ? static_cast<UnderbarrelAttachment>(wh.active_underbarrel)
                    : UnderbarrelAttachment::None;
                latest_hud.laser_sight_on = (wh.tactical_flags & (1u << 0)) != 0u;
                latest_hud.weapon_suppressed = (wh.tactical_flags & (1u << 1)) != 0u;
                latest_hud.bipod_deployed = (wh.tactical_flags & (1u << 2)) != 0u;
                latest_hud.defib_target_in_range = (wh.tactical_flags & (1u << 3)) != 0u;
                latest_hud.repair_target_in_range = (wh.tactical_flags & (1u << 4)) != 0u;
                latest_hud.repair_target_is_enemy = (wh.tactical_flags & (1u << 5)) != 0u;
                latest_hud.reserve_ammo = wh.reserve_ammo;
                latest_hud.sidearm_ammo = wh.sidearm_ammo;
                latest_hud.sidearm_max_ammo = wh.sidearm_max_ammo;
                latest_hud.sidearm_reserve = wh.sidearm_reserve;
                latest_hud.gadget1_ammo = wh.gadget1_ammo;
                latest_hud.gadget1_max_ammo = wh.gadget1_max_ammo;
                latest_hud.gadget2_ammo = wh.gadget2_ammo;
                latest_hud.gadget2_max_ammo = wh.gadget2_max_ammo;
                latest_hud.gadget3_ammo = wh.gadget3_ammo;
                latest_hud.gadget3_max_ammo = wh.gadget3_max_ammo;
                latest_hud.special_tool_ammo = wh.special_tool_ammo;
                latest_hud.tactical_gear_ammo = wh.tactical_gear_ammo;
                latest_hud.gadget1_cooldown = static_cast<float>(wh.gadget1_cd_q) * 0.01f;
                latest_hud.gadget2_cooldown = static_cast<float>(wh.gadget2_cd_q) * 0.01f;
                latest_hud.gadget3_cooldown = static_cast<float>(wh.gadget3_cd_q) * 0.01f;
                latest_hud.reload_progress = wh.reload_progress;

                latest_hud.ads_active = (wh.hud_flags & kHudAdsActive) != 0;
                latest_hud.turbo_active = (wh.hud_flags & kHudTurboActive) != 0;
                latest_hud.free_cam = (wh.hud_flags & kHudFreeCam) != 0;
                latest_hud.near_vehicle_prompt = (wh.hud_flags & kHudNearVehiclePrompt) != 0;
                latest_hud.hitmarker_kill = (wh.hud_flags & kHudHitmarkerKill) != 0;
                latest_hud.is_multiplayer = true;
                latest_hud.ping_ms = ping_ms;

                latest_hud.weapon_name = ReadFixedStr(wh.weapon_name, sizeof(wh.weapon_name));
                if (latest_hud.active_slot == 0u && latest_hud.in_vehicle_idx < 0 && !join.Told()) {
                    // The server sends the held item only; remember the primary for the kit bar while something else is in hand
                    std::snprintf(latest_hud.primary_name, sizeof(latest_hud.primary_name), "%s",
                                  latest_hud.weapon_name.substr(0, latest_hud.weapon_name.find(" [")).c_str());
                    latest_hud.primary_ammo = latest_hud.ammo;
                    latest_hud.primary_reserve = latest_hud.reserve_ammo;
                }
                latest_hud.vehicle_name = ReadFixedStr(wh.vehicle_name, sizeof(wh.vehicle_name));
                latest_hud.interact_prompt = ReadFixedStr(wh.interact_prompt, sizeof(wh.interact_prompt));
                latest_hud.killer_name = ReadFixedStr(wh.killer_name, sizeof(wh.killer_name));

                // Control points
                const uint16_t max_possible_cps = static_cast<uint16_t>(
                    (plen - sizeof(PktWorldHeaderFixed)) / sizeof(NetControlPoint28));
                const uint16_t cp_n = std::min<uint16_t>({wh.cp_count, max_possible_cps, kMaxWireControlPoints});
                latest_cps.resize(cp_n);
                const uint8_t* cp_ptr = payload + sizeof(PktWorldHeaderFixed);
                for (uint16_t i = 0; i < cp_n; ++i) {
                    NetControlPoint28 wire{};
                    std::memcpy(&wire, cp_ptr + i * sizeof(NetControlPoint28), sizeof(wire));
                    ControlPointState& cp = latest_cps[i];
                    cp.pos = {DequantizeCoord16(wire.x_q), DequantizeCoord16(wire.y_q), DequantizeCoord16(wire.z_q)};
                    cp.radius = static_cast<float>(wire.radius);
                    cp.owner_team = wire.owner_team;
                    cp.capture_progress = static_cast<float>(wire.capture_i8) * 0.01f;
                    cp.team1_count = wire.t1_count;
                    cp.team2_count = wire.t2_count;
                    cp.unable_to_change_team = ((wire.reserved & 0x01u) != 0u);
                    cp.name = ReadFixedStr(wire.name, sizeof(wire.name));
                }
                break;
            }

            case PacketType::PKT_PEOPLE_CHUNK:
            case PacketType::PKT_SOLDIER_CHUNK: {
                if (plen < sizeof(PktSoldierChunkHeader)) break;
                const bool placed = hdr.type == static_cast<uint8_t>(PacketType::PKT_PEOPLE_CHUNK); // each comes with their number
                PktSoldierChunkHeader sch{};
                std::memcpy(&sch, payload, sizeof(sch));
                const uint32_t total = std::min<uint32_t>(sch.total_soldiers, kMaxSoldiers);
                if (total == 0) break;

                if (target_soldiers.size() != total) {
                    target_soldiers.resize(total);
                    target_looks.resize(total);
                    tracks.assign(total, {});
                    target_soldier_camos.assign(total, 0u);
                    target_soldier_variants.assign(total, UINT16_MAX);
                    soldier_valid.assign(total, 0);
                    interp_soldiers.resize(total);
                }

                const size_t each = placed ? sizeof(NetPerson18) : sizeof(NetSoldier16), avail = (plen - sizeof(PktSoldierChunkHeader)) / each;
                const uint32_t count = static_cast<uint32_t>(std::min<size_t>(sch.count, avail));
                const uint8_t* src = payload + sizeof(PktSoldierChunkHeader);
                const float per_m = sch.per_m > 0u ? static_cast<float>(sch.per_m) : 16.0f;
                looks_there = sch.looks != 0u && PlaysTcRules(server_config);
                if (soldiers_tick == 0u || static_cast<int32_t>(sch.server_tick - soldiers_tick) > 0 || soldiers_tick - sch.server_tick > 300u) soldiers_tick = sch.server_tick;

                for (uint32_t i = 0; i < count; ++i) {
                    NetPerson18 one{};
                    if (placed) std::memcpy(&one, src + i * each, sizeof(one));
                    else std::memcpy(&one.soldier, src + i * each, sizeof(one.soldier));
                    const uint32_t idx = placed ? one.place : static_cast<uint32_t>(sch.start_index) + i;
                    if (idx >= total) continue;
                    const NetSoldier16 ns = one.soldier;
                    Track& track = tracks[idx];
                    const int32_t passed = static_cast<int32_t>(sch.server_tick - track.tick);
                    if (placed && track.tick != 0u && passed < 0 && passed > -60) continue; // overtaken on the way
                    if (ns.x_q == kNobodyHere) {
                        soldier_valid[idx] = 0u;
                        continue;
                    }
                    uint8_t camo_id = 0u;
                    uint16_t var_idx = UINT16_MAX;
                    const SoldierInstance unpacked = UnpackSoldier16(ns, &camo_id, &var_idx, per_m, looks_there ? &target_looks[idx] : nullptr);
                    target_soldiers[idx] = unpacked;
                    target_soldier_camos[idx] = camo_id;
                    target_soldier_variants[idx] = var_idx;
                    if (placed && passed != 0) {
                        const Vec3 way = unpacked.pos - track.at;
                        const bool goes_on = soldier_valid[idx] != 0u && passed > 0 && passed < 16 && length_sq(way) < 4.0f;
                        track.vel = goes_on ? lerp(track.vel, way / (static_cast<float>(passed) * tick_s), passed == 1 ? 0.3f : 0.6f) : Vec3{};
                        track.at = unpacked.pos;
                        track.tick = sch.server_tick;
                        track.since = 0.0f;
                    }
                    if (!soldier_valid[idx]) {
                        interp_soldiers[idx] = unpacked;
                        soldier_valid[idx] = 1;
                    }
                }
                break;
            }

            case PacketType::PKT_TC_WHEELS:
                if (PlaysTcRules(server_config)) wheels.Take(payload, plen);
                break;

            case PacketType::PKT_VEHICLE_CHUNK: {
                if (plen < sizeof(PktVehicleChunkHeader)) break;
                PktVehicleChunkHeader vch{};
                std::memcpy(&vch, payload, sizeof(vch));
                const uint32_t total = std::min<uint32_t>(vch.total_vehicles, kMaxVehicles);
                if (target_vehicles.size() != total) {
                    target_vehicles.resize(total);
                    vehicle_valid.assign(total, 0);
                    interp_vehicles.resize(total);
                }

                const size_t avail = (plen - sizeof(PktVehicleChunkHeader)) / sizeof(NetVehicle24);
                const uint32_t count = static_cast<uint32_t>(std::min<size_t>(vch.count, avail));
                const uint8_t* src = payload + sizeof(PktVehicleChunkHeader);

                for (uint32_t i = 0; i < count; ++i) {
                    const uint32_t idx = static_cast<uint32_t>(vch.start_index) + i;
                    if (idx >= total) break;
                    NetVehicle24 nv{};
                    std::memcpy(&nv, src + i * sizeof(NetVehicle24), sizeof(nv));
                    if (!AllSane({ nv.x, nv.y, nv.z }, 1.0e5f) || (nv.kind & 0x0Fu) > static_cast<uint8_t>(VehicleKind::MobileAA)) continue;
                    VehicleRenderState v = UnpackVehicle24(nv);
                    if (v.name.empty()) {
                        v.name = DefaultVehicleName(v.kind);
                    }
                    target_vehicles[idx] = std::move(v);

                    if (!vehicle_valid[idx]) {
                        interp_vehicles[idx] = target_vehicles[idx];
                        vehicle_valid[idx] = 1;
                    }
                }
                break;
            }

            case PacketType::PKT_FX_CHUNK: {
                if (plen < sizeof(PktFxChunkHeader)) break;
                PktFxChunkHeader fh{};
                std::memcpy(&fh, payload, sizeof(fh));
                const uint8_t* src = payload + sizeof(PktFxChunkHeader);

                if (fh.fx_kind == 0) {
                    // Tracers
                    if (static_cast<int32_t>(fh.server_tick - tracer_tick) > 0) {
                        tracer_tick = fh.server_tick;
                        latest_tracers.resize(std::min<uint16_t>(fh.total_items, kMaxFxPerClient));
                    } else if (fh.server_tick != tracer_tick) {
                        break;
                    }
                    const size_t avail = (plen - sizeof(PktFxChunkHeader)) / sizeof(NetTracer20);
                    const uint32_t count = static_cast<uint32_t>(std::min<size_t>(fh.count, avail));
                    for (uint32_t i = 0; i < count; ++i) {
                        const uint32_t idx = fh.start_index + i;
                        if (idx >= latest_tracers.size()) break;
                        NetTracer20 nt{};
                        std::memcpy(&nt, src + i * sizeof(NetTracer20), sizeof(nt));
                        latest_tracers[idx] = UnpackTracer20(nt);
                    }
                } else if (fh.fx_kind == 1) {
                    // Particles
                    if (static_cast<int32_t>(fh.server_tick - particle_tick) > 0) {
                        particle_tick = fh.server_tick;
                        latest_particles.resize(std::min<uint16_t>(fh.total_items, kMaxFxPerClient));
                    } else if (fh.server_tick != particle_tick) {
                        break;
                    }
                    const size_t avail = (plen - sizeof(PktFxChunkHeader)) / sizeof(NetParticle16);
                    const uint32_t count = static_cast<uint32_t>(std::min<size_t>(fh.count, avail));
                    for (uint32_t i = 0; i < count; ++i) {
                        const uint32_t idx = fh.start_index + i;
                        if (idx >= latest_particles.size()) break;
                        NetParticle16 np{};
                        std::memcpy(&np, src + i * sizeof(NetParticle16), sizeof(np));
                        latest_particles[idx] = UnpackParticle16(np);
                    }
                }
                break;
            }

            case PacketType::PKT_AUDIO_CHUNK: {
                if (plen < sizeof(PktAudioChunkHeader)) break;
                PktAudioChunkHeader ah{};
                std::memcpy(&ah, payload, sizeof(ah));
                size_t off = sizeof(ah);
                if (ah.grenade_count > kMaxWireGrenades || plen < off + ah.grenade_count * 3u * sizeof(int16_t)) break;

                if (!has_audio_state || static_cast<int32_t>(ah.server_ms - audio_ms) >= 0) {
                    has_audio_state = true;
                    audio_ms = ah.server_ms;
                    latest_combat_intensity = DequantizeUnorm8(ah.combat_q);
                    latest_hud.flight.warnings_only = true;
                    latest_hud.flight.missile_locked = (ah.state_flags & kAudMissileLocked) != 0u;
                    latest_hud.flight.rwr_missile_inbound = (ah.state_flags & kAudMissileInbound) != 0u;
                    latest_hud.flight.rwr_lock_warning = (ah.state_flags & kAudRadarLock) != 0u;
                    latest_hud.flight.stall_warning = (ah.state_flags & kAudStall) != 0u;
                    latest_hud.flight.rwr_missile_dist_m = static_cast<float>(ah.missile_dist_q) * 0.1f;
                    latest_hud.flight.flare_spoof_banner_timer = static_cast<float>(ah.flare_spoof_q) * 0.02f;
                    latest_hud.parachuting = (ah.state_flags & kAudParachuting) != 0u;
                    latest_hud.parachute_alt_m = static_cast<float>(ah.chute_alt_q) * 0.1f;
                    latest_hud.airfield_resupply_active = (ah.state_flags & kAudAirfieldRepair) != 0u;
                    latest_hud.commander.arty_active = (ah.state_flags & kAudArtilleryActive) != 0u;
                    latest_hud.commander.arty_target = {
                        DequantizeCoord16(ah.arty_q[0]), DequantizeCoord16(ah.arty_q[1]), DequantizeCoord16(ah.arty_q[2])};
                    latest_hud.commander.arty_remaining = static_cast<float>(ah.arty_remaining_s);
                    latest_hud.vehicle_damage_tier = ah.vehicle_damage_tier;
                    latest_hud.spot_banner_timer = static_cast<float>(ah.spot_banner_q) * 0.02f;
                    CopyFixedStr(latest_hud.spot_banner_text, sizeof(latest_hud.spot_banner_text),
                                 ReadFixedStr(ah.spot_banner_text, sizeof(ah.spot_banner_text)));
                    latest_grenades.resize(ah.grenade_count);
                    for (uint8_t gi = 0; gi < ah.grenade_count; ++gi) {
                        int16_t g[3];
                        std::memcpy(g, payload + off + gi * sizeof(g), sizeof(g));
                        latest_grenades[gi] = {DequantizeCoord16(g[0]), DequantizeCoord16(g[1]), DequantizeCoord16(g[2])};
                    }
                }
                off += ah.grenade_count * 3u * sizeof(int16_t);

                for (uint32_t i = 0; i < ah.sound_count; ++i) {
                    PendingSound ps;
                    const size_t used = UnpackSound(payload + off, plen - off, ps.ev);
                    if (used == 0) break;
                    off += used;
                    const uint32_t seq = ah.first_seq + i;
                    uint32_t& heard = heard_sound_seq[seq % heard_sound_seq.size()];
                    if (heard != 0u && static_cast<int32_t>(seq - heard) <= 0) continue;
                    heard = seq;
                    ps.server_ms = ah.server_ms;
                    if (pending_sounds.size() < kMostPendingSounds) pending_sounds.push_back(std::move(ps));
                }
                break;
            }

            case PacketType::PKT_STATIC_DAMAGE_CHUNK: {
                if (plen < sizeof(PktStaticDamageChunkHeader)) break;
                PktStaticDamageChunkHeader sdh{};
                std::memcpy(&sdh, payload, sizeof(sdh));
                if (has_static_damage_snapshot && sdh.server_tick < committed_static_damage_tick &&
                    (committed_static_damage_tick - sdh.server_tick) > 300u) {
                    has_static_damage_snapshot = false;
                    committed_static_damage_tick = 0u;
                    has_staging_static_damage = false;
                    staging_static_damage_tick = 0u;
                    staging_static_damage_received = 0u;
                    staging_damaged_statics.clear();
                    staging_static_damage_seen.clear();
                    latest_damaged_statics.clear();
                } else if (has_static_damage_snapshot &&
                    static_cast<int32_t>(sdh.server_tick - committed_static_damage_tick) <= 0) {
                    break;
                }
                if (has_staging_static_damage && sdh.server_tick < staging_static_damage_tick &&
                    (staging_static_damage_tick - sdh.server_tick) > 300u) {
                    has_staging_static_damage = false;
                }
                if (!has_staging_static_damage ||
                    static_cast<int32_t>(sdh.server_tick - staging_static_damage_tick) > 0) {
                    has_staging_static_damage = true;
                    staging_static_damage_tick = sdh.server_tick;
                    staging_static_damage_total = static_cast<uint16_t>(std::min<uint32_t>(sdh.total_items, 8192u));
                    staging_static_damage_received = 0u;
                    staging_damaged_statics.resize(staging_static_damage_total);
                    staging_static_damage_seen.assign(staging_static_damage_total, 0u);
                } else if (sdh.server_tick != staging_static_damage_tick ||
                           static_cast<uint16_t>(std::min<uint32_t>(sdh.total_items, 8192u)) != staging_static_damage_total) {
                    break;
                }

                if (staging_static_damage_total == 0u) {
                    latest_damaged_statics.clear();
                    committed_static_damage_tick = sdh.server_tick;
                    has_static_damage_snapshot = true;
                    has_staging_static_damage = false;
                    staging_damaged_statics.clear();
                    staging_static_damage_seen.clear();
                    staging_static_damage_received = 0u;
                    break;
                }

                const size_t avail = (plen - sizeof(PktStaticDamageChunkHeader)) / sizeof(NetStaticDamage12);
                const uint32_t count = static_cast<uint32_t>(std::min<size_t>(sdh.count, avail));
                const uint8_t* src = payload + sizeof(PktStaticDamageChunkHeader);
                for (uint32_t i = 0; i < count; ++i) {
                    const uint32_t idx = static_cast<uint32_t>(sdh.start_index) + i;
                    if (idx >= staging_damaged_statics.size()) break;
                    NetStaticDamage12 nsd{};
                    std::memcpy(&nsd, src + i * sizeof(NetStaticDamage12), sizeof(nsd));
                    staging_damaged_statics[idx] = UnpackStaticDamage12(nsd);
                    if (staging_static_damage_seen[idx] == 0u) {
                        staging_static_damage_seen[idx] = 1u;
                        ++staging_static_damage_received;
                    }
                }
                if (staging_static_damage_received >= static_cast<uint32_t>(staging_static_damage_total)) {
                    latest_damaged_statics.swap(staging_damaged_statics);
                    committed_static_damage_tick = staging_static_damage_tick;
                    has_static_damage_snapshot = true;
                    has_staging_static_damage = false;
                    staging_damaged_statics.clear();
                    staging_static_damage_seen.clear();
                    staging_static_damage_received = 0u;
                }
                break;
            }

            case PacketType::PKT_LEVEL_MOVES: {
                if (plen < sizeof(PktLevelMovesHeader)) break;
                PktLevelMovesHeader mh{};
                std::memcpy(&mh, payload, sizeof(mh));
                const int32_t late = static_cast<int32_t>(moves_tick - mh.server_tick);
                if (moves_tick != 0u && late > 0 && late <= 300) break;
                if (moves_tick == 0u) dark_since.fill(PowerState{}.since); // it was like that before one came
                else for (uint32_t s = 0u; s < kMaxPowerSections; ++s) if (((dark ^ mh.dark) >> s & 1u) != 0u) dark_since[s] = 0.0f;
                dark = mh.dark;
                moves_tick = mh.server_tick;
                sequence_times.resize(std::min<size_t>({ mh.count, kMaxLevelSequences, (plen - sizeof(mh)) / sizeof(float) }), -1.0f);
                told_times.resize(sequence_times.size(), -1.0f);
                sequence_stands.resize(sequence_times.size(), 0u);
                for (size_t i = 0; i < sequence_times.size(); ++i) {
                    float t = -1.0f;
                    std::memcpy(&t, payload + sizeof(mh) + i * sizeof(float), sizeof(float));
                    if (!(t >= 0.0f && t < 1e6f)) t = -1.0f;
                    float& mine = sequence_times[i];
                    sequence_stands[i] = t == told_times[i] ? 1u : 0u; // a lift waits with its doors open
                    told_times[i] = t;
                    if (t < 0.0f || mine < 0.0f || std::fabs(t - mine) > 0.15f) mine = t;
                    else mine += (t - mine) * 0.1f; // packets do not come evenly, doors slide smoothly
                }
                break;
            }

            case PacketType::PKT_PIECE_MASK_CHUNK: {
                if (plen < sizeof(PktPieceMaskChunkHeader)) break;
                PktPieceMaskChunkHeader ph{};
                std::memcpy(&ph, payload, sizeof(ph));
                const int32_t late = static_cast<int32_t>(piece_tick - ph.server_tick);
                if (ph.epoch != piece_epoch || late > 300) {
                    if (piece_epoch != 0u && late > 0 && late <= 300) break; // of the list before
                    if (piece_mode_bit != kModeBitRush || ph.mode_bit != kModeBitRushLater) ++round;
                    ClearPieceMasks();
                    piece_epoch = ph.epoch;
                    piece_tick = ph.server_tick;
                    piece_mode_bit = ph.mode_bit;
                }
                if (static_cast<int32_t>(ph.server_tick - piece_tick) > 0) piece_tick = ph.server_tick;
                const size_t avail = (plen - sizeof(PktPieceMaskChunkHeader)) / sizeof(NetPieceMask12);
                const size_t count = std::min<size_t>(ph.count, avail);
                for (size_t i = 0; i < count; ++i) {
                    NetPieceMask12 m{};
                    std::memcpy(&m, payload + sizeof(PktPieceMaskChunkHeader) + i * sizeof(NetPieceMask12), sizeof(m));
                    const auto [it, first] = piece_slots.try_emplace(m.placement, PieceSlot{static_cast<uint32_t>(latest_piece_masks.size()), ph.server_tick});
                    if (first) {
                        latest_piece_masks.push_back({m.placement, m.hidden, m.part, m.state});
                        ++piece_version;
                        continue;
                    }
                    if (static_cast<int32_t>(ph.server_tick - it->second.tick) < 0) continue;
                    it->second.tick = ph.server_tick;
                    PieceMaskState& now = latest_piece_masks[it->second.index];
                    if (now.hidden != m.hidden) ++piece_version;
                    now = {m.placement, m.hidden, m.part, m.state};
                }
                break;
            }

            case PacketType::PKT_TACTICAL_STATE: {
                if (plen < sizeof(PktTacticalState)) break;
                PktTacticalState pt{};
                std::memcpy(&pt, payload, sizeof(pt));
                if (!AllSane({ pt.laser_start[0], pt.laser_start[1], pt.laser_start[2], pt.laser_end[0], pt.laser_end[1], pt.laser_end[2], pt.repair_origin[0],
                               pt.repair_origin[1], pt.repair_origin[2], pt.repair_hit_pos[0], pt.repair_hit_pos[1], pt.repair_hit_pos[2], pt.repair_intensity,
                               pt.laser_emitter_offset[0], pt.laser_emitter_offset[1], pt.laser_emitter_offset[2], pt.converged_target[0], pt.converged_target[1],
                               pt.converged_target[2], pt.viewmodel_ads_blend, pt.viewmodel_carry_blend })) break;
                if (tactical_tick == 0u || static_cast<int32_t>(pt.server_tick - tactical_tick) >= 0) {
                    tactical_tick = pt.server_tick;
                    latest_tactical_beam = UnpackTacticalState(pt);
                }
                break;
            }

            case PacketType::PKT_RUSH_STATE: {
                if (plen < sizeof(PktRushState)) break;
                PktRushState pr{};
                std::memcpy(&pr, payload, sizeof(pr));
                if (!std::all_of(std::begin(pr.mcoms), std::end(pr.mcoms), [](const NetRushMcom24& m) { return AllSane({ m.pos[0], m.pos[1], m.pos[2] }); })) break;
                if (rush_tick == 0u || static_cast<int32_t>(pr.server_tick - rush_tick) >= 0) {
                    rush_tick = pr.server_tick;
                    UnpackRushState(pr, latest_hud);
                }
                break;
            }

            case PacketType::PKT_GADGET_CHUNK: {
                if (plen < sizeof(PktGadgetChunkHeader)) break;
                PktGadgetChunkHeader gch{};
                std::memcpy(&gch, payload, sizeof(gch));
                if (has_gadget_snapshot &&
                    static_cast<int32_t>(gch.server_tick - committed_gadget_tick) <= 0) {
                    break;
                }
                const uint16_t clamped_total = static_cast<uint16_t>(std::min<uint32_t>(gch.total_items, 256u));
                if (!has_staging_gadget ||
                    static_cast<int32_t>(gch.server_tick - staging_gadget_tick) > 0) {
                    has_staging_gadget = true;
                    staging_gadget_tick = gch.server_tick;
                    staging_gadget_total = clamped_total;
                    staging_gadget_received = 0u;
                    staging_gadgets.resize(staging_gadget_total);
                    staging_gadget_seen.assign(staging_gadget_total, 0u);
                } else if (gch.server_tick != staging_gadget_tick ||
                           clamped_total != staging_gadget_total) {
                    break;
                }

                if (staging_gadget_total == 0u) {
                    latest_gadgets.clear();
                    committed_gadget_tick = gch.server_tick;
                    has_gadget_snapshot = true;
                    has_staging_gadget = false;
                    staging_gadgets.clear();
                    staging_gadget_seen.clear();
                    staging_gadget_received = 0u;
                    break;
                }

                const size_t avail = (plen - sizeof(PktGadgetChunkHeader)) / sizeof(NetDeployedGadget32);
                const uint32_t count = static_cast<uint32_t>(std::min<size_t>(gch.count, avail));
                const uint8_t* src = payload + sizeof(PktGadgetChunkHeader);
                for (uint32_t i = 0; i < count; ++i) {
                    const uint32_t idx = static_cast<uint32_t>(gch.start_index) + i;
                    if (idx >= staging_gadgets.size()) break;
                    NetDeployedGadget32 ng{};
                    std::memcpy(&ng, src + i * sizeof(NetDeployedGadget32), sizeof(ng));
                    if (!AllSane({ ng.pos[0], ng.pos[1], ng.pos[2], ng.pulse_phase })) continue;
                    staging_gadgets[idx] = UnpackDeployedGadget32(ng);
                    if (staging_gadgets[idx].gadget_id >= static_cast<uint8_t>(KitGadgetId::Count)) staging_gadgets[idx].gadget_id = 0u;
                    if (staging_gadget_seen[idx] == 0u) {
                        staging_gadget_seen[idx] = 1u;
                        ++staging_gadget_received;
                    }
                }
                if (staging_gadget_received >= static_cast<uint32_t>(staging_gadget_total)) {
                    latest_gadgets.swap(staging_gadgets);
                    committed_gadget_tick = staging_gadget_tick;
                    has_gadget_snapshot = true;
                    has_staging_gadget = false;
                    staging_gadgets.clear();
                    staging_gadget_seen.clear();
                    staging_gadget_received = 0u;
                }
                break;
            }

            case PacketType::PKT_SCOREBOARD_SYNC: {
                if (plen < sizeof(PktScoreboardSyncHeader)) break;
                PktScoreboardSyncHeader sh{};
                std::memcpy(&sh, payload, sizeof(sh));
                const uint8_t sb_n = std::min<uint8_t>(sh.scoreboard_count, kMaxWireScoreboard);
                const uint8_t kf_n = std::min<uint8_t>(sh.killfeed_count, kMaxWireKillfeed);
                const size_t expected = sizeof(PktScoreboardSyncHeader) +
                                        sb_n * sizeof(NetScoreboardEntry36) +
                                        kf_n * 48;
                if (plen < expected) break;

                const uint8_t* ptr = payload + sizeof(PktScoreboardSyncHeader);
                latest_hud.scoreboard_count = sb_n;
                for (uint8_t i = 0; i < sb_n; ++i) {
                    NetScoreboardEntry36 e{};
                    std::memcpy(&e, ptr, sizeof(e));
                    ptr += sizeof(e);
                    ScoreboardEntry& dst = latest_hud.scoreboard[i];
                    CopyFixedCStr(dst.name, sizeof(dst.name), e.name);
                    dst.team = e.team;
                    dst.is_human = e.is_human;
                    dst.kills = e.kills;
                    dst.deaths = e.deaths;
                    dst.score = e.score;
                }
                latest_hud.killfeed.clear();
                latest_hud.killfeed.reserve(kf_n);
                for (uint8_t i = 0; i < kf_n; ++i) {
                    char line[48]{};
                    std::memcpy(line, ptr, sizeof(line));
                    ptr += sizeof(line);
                    std::string s = ReadFixedStr(line, sizeof(line));
                    if (!s.empty()) latest_hud.killfeed.push_back(std::move(s));
                }
                break;
            }

            case PacketType::PKT_HEARTBEAT: {
                if (plen >= sizeof(PktHeartbeat)) {
                    PktHeartbeat hb{};
                    std::memcpy(&hb, payload, sizeof(hb));
                    if (hb.is_reply && now_us >= hb.timestamp_us) {
                        const float sample_ms = static_cast<float>(now_us - hb.timestamp_us) * 0.001f;
                        ping_ms = (ping_ms <= 0.001f) ? sample_ms : lerp(ping_ms, sample_ms, 0.3f);
                    }
                }
                break;
            }

            case PacketType::PKT_DISCONNECT: {
                state = ConnState::Disconnected;
                client_id = 0;
                break;
            }

            case PacketType::PKT_CHAT_MSG: {
                if (len < sizeof(PktChatMsg)) break;
                PktChatMsg pkt{};
                std::memcpy(&pkt, buf, sizeof(pkt));
                const std::string sender = ReadFixedStr(pkt.sender, sizeof(pkt.sender));
                const std::string text = ReadFixedStr(pkt.text, sizeof(pkt.text));
                if (text.empty()) break;
                std::string formatted;
                if (pkt.sender_team == 0 && (sender == "SYSTEM" || sender == "SERVER" || sender == "AI")) {
                    formatted = "[" + sender + "] " + text;
                } else {
                    const char* tag = "[ALL] ";
                    if (pkt.team_only == 2u) tag = "[SQUAD] ";
                    else if (pkt.team_only != 0u) tag = "[TEAM] ";
                    formatted = std::string(tag) + (sender.empty() ? "Player" : sender) + ": " + text;
                }
                pending_chat_msgs.push_back(std::move(formatted));
                if (pending_chat_msgs.size() > 32) {
                    pending_chat_msgs.erase(pending_chat_msgs.begin());
                }
                break;
            }

            default:
                break;
        }
    }

    void BuildClientCamera(RenderFrameData& out_frame, const LoadedLevel* level) const {
        const float aspect = (aspect_ratio > 0.2f && aspect_ratio < 5.0f) ? aspect_ratio : (16.0f / 9.0f);
        float fov_deg = 70.0f;
        Vec3 cam_pos{};
        Vec3 cam_target{};

        if (latest_hud.player_alive && has_pred_pose) {
            const float yaw = latest_hud.yaw;
            const float pitch = clamp_val(latest_hud.pitch, -1.45f, 1.45f);
            const Vec3 fwd = normalize({
                std::sin(yaw) * std::cos(pitch),
                std::sin(pitch),
                std::cos(yaw) * std::cos(pitch)
            });

            if (latest_hud.in_vehicle_idx >= 0) {
                // Smooth 3rd-person chase camera for vehicles (StealthHeli / K.I.T.T. / Van / Tank)
                const bool is_heli = (latest_hud.in_vehicle_kind == VehicleKind::StealthHeli ||
                                      latest_hud.in_vehicle_kind == VehicleKind::Heli);
                const float back_dist = is_heli ? 15.0f : 9.5f;
                const float up_off = is_heli ? 4.8f : 3.4f;
                cam_pos = pred_pos - fwd * back_dist + Vec3{0.0f, up_off, 0.0f};
                cam_target = pred_pos + fwd * 25.0f + Vec3{0.0f, 1.5f, 0.0f};
                fov_deg = latest_hud.turbo_active ? 84.0f : 74.0f;
            } else {
                // First-person soldier view
                cam_pos = pred_pos + Vec3{0.0f, 1.68f, 0.0f};
                cam_target = cam_pos + fwd * 50.0f;
                fov_deg = static_cast<float>(field_of_view);
                if (latest_hud.ads_active) {
                    float base_ads_fov = 52.0f;
                    switch (latest_hud.kit) {
                    case KitId::Assault:  base_ads_fov = 52.0f; break;
                    case KitId::Support:  base_ads_fov = 54.0f; break;
                    case KitId::AntiTank: base_ads_fov = 48.0f; break;
                    case KitId::Sniper:   base_ads_fov = 46.0f; break;
                    case KitId::Medic:    base_ads_fov = 52.0f; break;
                    default:              base_ads_fov = 52.0f; break;
                    }
                    fov_deg = (latest_hud.active_slot == static_cast<uint8_t>(KitEquipSlot::TacticalGear))
                        ? kBinocularFovDeg : OpticAdsFovDeg(latest_hud.active_optic, base_ads_fov);
                }
            }
        } else {
            // Scenic battlefront orbit camera while on DeployScreen / DeathCam / Menu
            const float angle = server_time_sec * 0.06f;
            float cx = 0.0f, cz = 0.0f;
            if (!latest_cps.empty()) {
                for (const auto& cp : latest_cps) {
                    cx += cp.pos.x;
                    cz += cp.pos.z;
                }
                cx /= static_cast<float>(latest_cps.size());
                cz /= static_cast<float>(latest_cps.size());
            }
            const float orbit_r = 220.0f;
            const float ex = cx + std::cos(angle) * orbit_r;
            const float ez = cz + std::sin(angle) * orbit_r;
            const float ground_h = (level && level->terrain.valid()) ? level->terrain.sample_height(ex, ez) : 15.0f;
            cam_pos = {ex, std::max(ground_h + 75.0f, 90.0f), ez};
            const float tgt_h = (level && level->terrain.valid()) ? level->terrain.sample_height(cx, cz) : 5.0f;
            cam_target = {cx, tgt_h + 8.0f, cz};
        }

        const Vec3 world_up = {0.0f, 1.0f, 0.0f};
        const Vec3 fwd = normalize(cam_target - cam_pos, {0.0f, 0.0f, 1.0f});
        const Vec3 right = normalize(cross(world_up, fwd), {1.0f, 0.0f, 0.0f});
        const Vec3 up = cross(fwd, right);

        out_frame.camera_pos = cam_pos;
        out_frame.camera_fwd = fwd;
        out_frame.camera_right = right;
        out_frame.camera_up = up;
        out_frame.camera_fov_deg = fov_deg;
        out_frame.near_plane = 0.25f;
        out_frame.far_plane = 3500.0f;
        out_frame.camera_view = Mat4::look_at_lh(cam_pos, cam_target, world_up);
        out_frame.camera_proj = Mat4::perspective_lh(deg_to_rad(fov_deg), aspect, out_frame.near_plane, out_frame.far_plane);
        out_frame.camera_view_proj = out_frame.camera_view * out_frame.camera_proj;
    }
};

NetClient::NetClient() : impl_(std::make_unique<Impl>()) {}
NetClient::~NetClient() { Shutdown(); }

bool NetClient::Init(std::string* out_error) {
    if (!impl_) return false;
    if (impl_->initialized) return true;
    if (!detail::EnsureWsaInit(out_error)) return false;
    impl_->initialized = true;
    return true;
}

void NetClient::Shutdown() {
    if (!impl_) return;
    Disconnect();
    impl_->disc_sock.Close();
    impl_->discovered_servers.clear();
    impl_->initialized = false;
}

void NetClient::BeginDiscovery(uint16_t discovery_port, uint16_t local_port) {
    if (!impl_) return;
    if (!impl_->initialized && !Init()) return;

    if (!impl_->disc_sock.IsOpen()) {
        impl_->disc_sock.Open(0, true, false);
    }

    ++impl_->discover_nonce;

    PktDiscoverReq req{};
    req.client_timestamp_us = detail::NowUs();
    req.nonce = impl_->discover_nonce;

    sockaddr_in dst{};
    // 1. LAN UDP broadcast on discovery_port (17568)
    if (discovery_port != 0 && detail::MakeSockAddr("255.255.255.255", discovery_port, dst)) {
        detail::SendTypedPacket(impl_->disc_sock, dst, PacketType::PKT_DISCOVER_REQ, 0, req);
    }
    // 2. Direct loopback query to discovery_port (17568)
    if (discovery_port != 0 && detail::MakeSockAddr("127.0.0.1", discovery_port, dst)) {
        detail::SendTypedPacket(impl_->disc_sock, dst, PacketType::PKT_DISCOVER_REQ, 0, req);
    }
    // 3. Direct loopback query to game port (17567)
    if (local_port != 0 && detail::MakeSockAddr("127.0.0.1", local_port, dst)) {
        detail::SendTypedPacket(impl_->disc_sock, dst, PacketType::PKT_DISCOVER_REQ, 0, req);
    }
}

void NetClient::PollDiscovery(std::vector<ServerListing>& out_servers) {
    if (!impl_) return;
    const uint64_t now_us = detail::NowUs();
    uint8_t buf[kMaxPacketBytes + 64];
    sockaddr_in from{};

    if (impl_->disc_sock.IsOpen()) {
        for (int iter = 0; iter < 128; ++iter) {
            int n = impl_->disc_sock.RecvFrom(buf, sizeof(buf), from);
            if (n < 0) break;
            PacketHeader hdr{};
            if (ValidatePacketHeader(buf, static_cast<size_t>(n), hdr) &&
                static_cast<PacketType>(hdr.type) == PacketType::PKT_DISCOVER_RESP &&
                hdr.payload_size >= kLeastDiscoverResp) {
                PktDiscoverResp resp{};
                std::memcpy(&resp, buf + sizeof(PacketHeader), std::min<size_t>(hdr.payload_size, sizeof(resp)));
                impl_->HandleDiscoverResp(from, resp, now_us);
            }
        }
    }

    // Expire servers that stopped responding (> 4.5s) without flickering active ones
    impl_->discovered_servers.erase(
        std::remove_if(impl_->discovered_servers.begin(), impl_->discovered_servers.end(),
                       [now_us](const DiscoveredEntry& e) {
                           return now_us > e.last_seen_us && (now_us - e.last_seen_us) > kDiscoveryExpireUs;
                       }),
        impl_->discovered_servers.end());

    std::sort(impl_->discovered_servers.begin(), impl_->discovered_servers.end(),
              [](const DiscoveredEntry& a, const DiscoveredEntry& b) {
                  return a.listing.ping_ms < b.listing.ping_ms;
              });

    out_servers.clear();
    out_servers.reserve(impl_->discovered_servers.size());
    for (const auto& e : impl_->discovered_servers) {
        out_servers.push_back(e.listing);
    }
}

bool NetClient::Connect(const std::string& ip, uint16_t port, const std::string& player_name, std::string* out_error) {
    if (!impl_) return false;
    if (!impl_->initialized && !Init(out_error)) return false;

    Disconnect();
    impl_->ResetWorldState();

    const bool loopback_only = (ip == "127.0.0.1" || ip == "localhost");
    if (!impl_->game_sock.Open(0, false, false, out_error, loopback_only)) {
        return false;
    }

    if (!detail::MakeSockAddr(ip, port, impl_->server_addr)) {
        if (out_error) *out_error = "Invalid server address: " + ip;
        impl_->game_sock.Close();
        return false;
    }

    impl_->server_ip = ip;
    impl_->server_port = port;
    impl_->player_name = player_name.empty() ? "TC2Player" : player_name;
    impl_->connect_nonce = static_cast<uint32_t>(detail::NowUs() & 0xFFFFFFFFu) ^ 0xA53C91F7u;
    impl_->client_id = 0;
    impl_->refused.clear();
    impl_->ping_ms = 0.0f;
    impl_->state = ConnState::Connecting;

    const uint64_t now_us = detail::NowUs();
    impl_->connect_start_us = now_us;
    impl_->last_server_recv_us = now_us;
    impl_->last_heartbeat_send_us = now_us;
    impl_->SendConnectReq(now_us);
    return true;
}

void NetClient::Disconnect() {
    if (!impl_) return;
    if (impl_->state == ConnState::Connected && impl_->game_sock.IsOpen()) {
        PktDisconnect disc{};
        disc.reason_code = 0;
        CopyFixedCStr(disc.reason, sizeof(disc.reason), "Client disconnect");
        detail::SendTypedPacket(impl_->game_sock, impl_->server_addr, PacketType::PKT_DISCONNECT, impl_->client_id, disc);
    }
    impl_->game_sock.Close();
    impl_->state = ConnState::Disconnected;
    impl_->client_id = 0;
    impl_->ResetWorldState();
}

bool NetClient::IsConnecting() const {
    return impl_ && impl_->state == ConnState::Connecting;
}

bool NetClient::IsConnected() const {
    return impl_ && impl_->state == ConnState::Connected;
}

uint16_t NetClient::GetClientId() const {
    return impl_ ? impl_->client_id : 0;
}

std::string NetClient::GetRefusal() const { return impl_ ? impl_->refused : std::string{}; }
bool NetClient::Plays() const { return impl_ && (!impl_->join.Told() || impl_->join.Plays()); }
bool NetClient::Away() const { return impl_ && impl_->join.Away(); }
bool NetClient::DeployWaits() const { return impl_ && impl_->go_waits; }
std::vector<TcDeed> NetClient::TakeDeeds() { return impl_ ? std::exchange(impl_->read.deeds, {}) : std::vector<TcDeed>{}; }
std::vector<TcRoundReport> NetClient::TakeReports() { return impl_ ? std::exchange(impl_->read.reports, {}) : std::vector<TcRoundReport>{}; }
void NetClient::SetRank(uint8_t rank) { if (impl_) impl_->rank = rank; }
void NetClient::SetSmoothing(float factor) { if (impl_) impl_->smoothing = clamp_val(factor, 0.01f, 1.0f); }
void NetClient::ShowOwnSoldier(bool on) { if (impl_) impl_->own_in_picture = on; }

float NetClient::GetPingMs() const {
    return impl_ ? impl_->ping_ms : 0.0f;
}

// TC has a sign for it (`ui/assets/latencyindicator`), but none of its files says from when on it shows: both limits are our own
bool NetClient::IsPoor() const {
    constexpr float kSlowMs = 250.0f;
    constexpr uint64_t kSilentUs = 400'000ULL;
    if (!impl_ || impl_->state != ConnState::Connected) return false;
    const uint64_t now_us = detail::NowUs();
    return impl_->ping_ms > kSlowMs || (now_us > impl_->last_server_recv_us && now_us - impl_->last_server_recv_us > kSilentUs);
}

const MatchConfig& NetClient::GetServerMatchConfig() const {
    return impl_->server_config;
}

void NetClient::SendDeploy(const DeployRequest& req) {
    if (!impl_ || impl_->state != ConnState::Connected || !impl_->game_sock.IsOpen()) return;
    PktDeployReq pkt{};
    pkt.deploy_seq = impl_->deploy_seq++;
    pkt.team = static_cast<uint8_t>(1u + SideIndex(req.team));
    pkt.kit = static_cast<uint8_t>(req.kit);
    pkt.cp_index = static_cast<int16_t>(req.cp_index);
    uint8_t camo = req.soldier_camo;
    if (camo == 0u) {
        camo = static_cast<uint8_t>(req.loadout.for_kit(req.kit).soldier_camo);
    }
    pkt.soldier_camo = static_cast<uint8_t>(ClampSoldierCamo(camo));
    uint16_t pwid = static_cast<uint16_t>(req.primary_weapon_id);
    if (pwid == 0u) {
        pwid = req.loadout.for_kit(req.kit).primary_weapon_id;
    }
    pkt.primary_weapon_id = static_cast<uint16_t>(ClampPrimaryWeaponId(static_cast<uint32_t>(pwid)));
    {
        KitGadgetId g3 = req.loadout.for_kit(req.kit).gadget3;
        if (g3 == KitGadgetId::None || g3 == KitGadgetId::M9Sidearm || !IsGadgetValidForKit(req.kit, g3)) {
            g3 = DefaultKitLoadout(req.kit).gadget3;
        }
        pkt.reserved = static_cast<uint8_t>(g3);
    }
    impl_->last_deploy_camo = pkt.soldier_camo;
    impl_->last_deploy_primary_weapon_id = static_cast<uint8_t>(pkt.primary_weapon_id);
    impl_->latest_hud.player_team = UniformOf(pkt.team);
    impl_->latest_hud.team = static_cast<int32_t>(UniformOf(pkt.team));
    impl_->latest_hud.soldier_camo = pkt.soldier_camo;
    impl_->latest_hud.primary_weapon_id = static_cast<uint8_t>(pkt.primary_weapon_id);
    const KitLoadoutSelection& sel = req.loadout.for_kit(req.kit);
    if (sel.tc_rules) {
        PktDeployTc full{};
        full.base = pkt;
        full.optic = static_cast<uint8_t>(sel.optic);
        full.barrel = static_cast<uint8_t>(sel.barrel);
        full.underbarrel = static_cast<uint8_t>(sel.underbarrel);
        full.gadget1 = static_cast<uint8_t>(sel.gadget1);
        full.gadget2 = static_cast<uint8_t>(sel.gadget2);
        full.sidearm = sel.sidearm_id;
        full.specialization = sel.specialization;
        full.gun_camo = sel.gun_camo;
        full.bolts = static_cast<uint8_t>((sel.bolt & 15u) | (sel.bolts << 4u));
        full.knife = sel.knife;
        full.spawn_ref = req.spawn_ref;
        full.spawn_kind = req.spawn_kind;
        full.spy = req.spy ? 1u : 0u;
        impl_->go = full;
        impl_->go_waits = true;
        impl_->last_go_send_us = detail::NowUs();
        detail::SendTypedPacket(impl_->game_sock, impl_->server_addr, PacketType::PKT_DEPLOY_REQ, impl_->client_id, full);
        return;
    }
    detail::SendTypedPacket(impl_->game_sock, impl_->server_addr, PacketType::PKT_DEPLOY_REQ, impl_->client_id, pkt);
}

void NetClient::SendChatMessage(const std::string& msg, bool team_only) {
    SendChatMessageChannel(msg, team_only ? 1u : 0u);
}

void NetClient::SendChatMessageChannel(const std::string& msg, uint8_t channel) {
    if (!impl_ || impl_->state != ConnState::Connected || !impl_->game_sock.IsOpen() || msg.empty()) return;
    const uint8_t clamped_chan = std::min<uint8_t>(channel, 2u);
    PktChatMsg pkt{};
    pkt.hdr.magic = kProtocolMagic;
    pkt.hdr.version = kProtocolVersion;
    pkt.hdr.type = static_cast<uint8_t>(PacketType::PKT_CHAT_MSG);
    pkt.hdr.flags = 0;
    pkt.hdr.client_id = impl_->client_id;
    pkt.hdr.payload_size = static_cast<uint16_t>(sizeof(PktChatMsg) - sizeof(PacketHeader));
    pkt.team_only = clamped_chan;
    pkt.sender_team = static_cast<uint8_t>(impl_->latest_hud.player_team);
    pkt.pad = 0;
    CopyFixedStr(pkt.sender, sizeof(pkt.sender), impl_->player_name);
    CopyFixedStr(pkt.text, sizeof(pkt.text), msg);
    impl_->game_sock.SendTo(impl_->server_addr, &pkt, sizeof(pkt));
}

void NetClient::PollChatMessages(std::vector<std::string>& out_msgs) {
    if (!impl_ || impl_->pending_chat_msgs.empty()) return;
    for (auto& m : impl_->pending_chat_msgs) {
        out_msgs.push_back(std::move(m));
    }
    impl_->pending_chat_msgs.clear();
}

void NetClient::SendInput(const PlayerInputState& input, Vec3 pos_hint, float yaw, float pitch) {
    if (!impl_ || impl_->state != ConnState::Connected || !impl_->game_sock.IsOpen()) return;

    impl_->aspect_ratio = (input.aspect_ratio > 0.2f && input.aspect_ratio < 5.0f) ? input.aspect_ratio : (16.0f / 9.0f);
    impl_->field_of_view = input.field_of_view;
    const float sens = (input.mouse_sens > 0.0001f && input.mouse_sens < 0.1f) ? input.mouse_sens : 0.0022f;

    // Instant client-side look prediction (0 ms mouse feel even at 900 FPS!)
    if (impl_->join.OwnEyes()) {
        const float turn = sens * impl_->join.Look();
        impl_->join.Turn(input.mouse_dx * turn, -input.mouse_dy * turn);
        impl_->join.Shake(input.view_shake);
    }
    if (!impl_->has_pred_pose) {
        impl_->pred_yaw = yaw;
        impl_->pred_pitch = pitch;
    }
    impl_->pred_yaw = wrap_angle(impl_->pred_yaw + input.mouse_dx * sens);
    impl_->pred_pitch = clamp_val(impl_->pred_pitch - input.mouse_dy * sens, -1.45f, 1.45f);
    impl_->latest_hud.yaw = impl_->pred_yaw;
    impl_->latest_hud.pitch = impl_->pred_pitch;

    impl_->latest_move_fwd = input.move_forward;
    impl_->latest_move_right = input.move_right;
    impl_->latest_sprint = input.sprint;

    // Accumulate mouse deltas and edge-triggered actions between 60 Hz wire sends
    impl_->accum_mouse_dx += input.mouse_dx;
    impl_->accum_mouse_dy += input.mouse_dy;

    uint32_t edge_btns = 0;
    if (input.reload)             edge_btns |= kBtnReload;
    if (input.interact_e)         edge_btns |= kBtnInteractE;
    if (input.toggle_freecam_f)   edge_btns |= kBtnToggleFreecam;
    if (input.toggle_minimap_tab) edge_btns |= kBtnToggleMinimap;
    if (input.respawn_key)        edge_btns |= kBtnRespawnKey;
    if (input.heal_q)             edge_btns |= kBtnUseMedkit;
    if (input.throw_grenade_g)    edge_btns |= kBtnThrowGrenadeG;
    if (input.melee)              edge_btns |= kBtnMelee;
    if (input.toggle_veh_cam_c)   edge_btns |= kBtnToggleVehCamC;
    if (input.call_arty_b)        edge_btns |= kBtnCallArtyB;
    if (input.call_uav_u)         edge_btns |= kBtnCallUavU;
    if (input.deploy_flares_x)    edge_btns |= kBtnDeployFlaresX;
    if (input.toggle_ordnance_v)  edge_btns |= kBtnToggleOrdnanceV;
    if (input.toggle_prone_z)     edge_btns |= kBtnToggleProneZ;
    if (input.use_gadget_1)       edge_btns |= kBtnUseGadget1;
    if (input.use_gadget_2)       edge_btns |= kBtnUseGadget2;
    if (input.detonate_c4)        edge_btns |= kBtnDetonateC4;
    if (input.toggle_laser)       edge_btns |= kBtnToggleLaser;
    if (input.toggle_flir_n)      edge_btns |= kBtnToggleFlirN;
    impl_->pending_edge_btns |= edge_btns;
    if (input.fire) impl_->pending_edge_btns |= kBtnFire; // a quick press between two packets counts as well
    if (input.jump) impl_->pending_edge_btns |= kBtnJump;
    if (input.weapon_slot > 0)           impl_->pending_weapon_slot = input.weapon_slot;
    if (input.equip_slot > 0)            impl_->pending_equip_slot = input.equip_slot;
    if (input.scroll_slot_delta != 0)    impl_->pending_scroll_slot_delta = clamp_val(impl_->pending_scroll_slot_delta + static_cast<int32_t>(input.scroll_slot_delta), -127, 127);
    if (input.seat_select > 0)           impl_->pending_seat_select = input.seat_select;
    if (input.vehicle_cam_select >= 0)   impl_->pending_vehicle_cam_select = input.vehicle_cam_select;
    impl_->pending_bot_delta += input.bot_count_delta;

    const bool asks = input.tc_squad_op != 0u || input.tc_call != 0u || input.requested_order != SquadOrderType::None || input.tc_give_up;
    if (asks) {
        PktClientInput& a = impl_->asks;
        a.ask_number = static_cast<uint8_t>(a.ask_number == 255u ? 1u : a.ask_number + 1u);
        a.ask_squad_op = input.tc_squad_op;
        a.ask_squad_id = input.tc_squad_id;
        a.ask_call = input.tc_call;
        a.ask_order = static_cast<uint8_t>(input.requested_order);
        a.ask_give_up = input.tc_give_up ? 1u : 0u;
    }

    const uint64_t now_us = detail::NowUs();
    const bool urgent = asks || (edge_btns != 0) || (input.weapon_slot > 0) ||
                        (input.equip_slot > 0) || (input.scroll_slot_delta != 0) ||
                        (impl_->pending_scroll_slot_delta != 0) || (input.seat_select > 0) ||
                        (input.vehicle_cam_select >= 0) || (impl_->last_input_send_us == 0);
    if (!urgent && (now_us - impl_->last_input_send_us) < kInputSendIntervalUs) {
        return; // Pace continuous stream cleanly to 60 Hz
    }

    PktClientInput pkt = impl_->asks;
    pkt.side = input.tc_side;
    pkt.watch = input.tc_watch;
    pkt.to_spy = input.tc_to_spy;
    pkt.seen_tick = impl_->soldiers_tick;
    pkt.letters = impl_->letters.Next();
    pkt.rank = impl_->rank;
    pkt.input_seq = impl_->input_seq++;
    pkt.client_timestamp_us = now_us;
    pkt.move_forward = input.move_forward;
    pkt.move_right = input.move_right;
    pkt.mouse_dx = impl_->accum_mouse_dx;
    pkt.mouse_dy = impl_->accum_mouse_dy;
    pkt.collective = input.collective;
    pkt.stick_flags = static_cast<uint8_t>((input.joy_active ? 1u : 0u) | (input.joy_throttle_valid ? 2u : 0u));
    const float stick[] = { input.joy_roll, input.joy_pitch, input.joy_yaw, input.joy_throttle, input.joy_hat_yaw, input.joy_hat_pitch };
    for (size_t k = 0u; k < std::size(stick); ++k) pkt.stick[k] = static_cast<int8_t>(std::lround(clamp_val(stick[k], -1.0f, 1.0f) * 127.0f));
    pkt.aspect_ratio = impl_->aspect_ratio;
    pkt.mouse_sens = sens;

    uint32_t btns = impl_->pending_edge_btns;
    if (input.fire)               btns |= kBtnFire;
    if (input.alt_fire)           btns |= kBtnAltFire;
    if (input.sprint)             btns |= kBtnSprint;
    if (input.turbo_shift)        btns |= kBtnTurboShift;
    if (input.jump)               btns |= kBtnJump;
    if (input.crouch)             btns |= kBtnCrouch;
    if (input.scoreboard_held)    btns |= kBtnScoreboardHeld;
    if (input.interact_held)      btns |= kBtnInteractHeld;
    if (input.reload_held)        btns |= kBtnReloadHeld;
    if (input.melee_held)         btns |= kBtnMeleeHeld;
    if (input.grenade_held)       btns |= kBtnGrenadeHeld;
    if (input.spot_held)          btns |= kBtnSpotHeld;
    pkt.buttons = btns;

    pkt.weapon_slot = static_cast<int8_t>(clamp_val(impl_->pending_weapon_slot, 0, 127));
    pkt.bot_count_delta_100 = static_cast<int8_t>(clamp_val(impl_->pending_bot_delta / 100, -127, 127));
    pkt.flags = static_cast<uint16_t>(1u | (input.field_of_view << 8u)); // 1 = has_pos_hint
    const Vec3 send_pos = (impl_->has_pred_pose && distance_sq(pos_hint, impl_->pred_pos) < 100.0f)
                              ? impl_->pred_pos
                              : pos_hint;
    pkt.pos_hint_x = send_pos.x;
    pkt.pos_hint_y = send_pos.y;
    pkt.pos_hint_z = send_pos.z;
    pkt.yaw = impl_->pred_yaw;
    pkt.pitch = impl_->pred_pitch;
    pkt.equip_slot = static_cast<uint8_t>(clamp_val(impl_->pending_equip_slot, 0, 9));
    pkt.seat_select = static_cast<uint8_t>(clamp_val(impl_->pending_seat_select, 0, 8));
    pkt.vehicle_cam_select = static_cast<int8_t>(clamp_val(impl_->pending_vehicle_cam_select, -1, 2));
    pkt.reserved_pad = static_cast<uint8_t>(static_cast<int8_t>(clamp_val(impl_->pending_scroll_slot_delta, -127, 127)));

    if (detail::SendTypedPacket(impl_->game_sock, impl_->server_addr, PacketType::PKT_CLIENT_INPUT, impl_->client_id, pkt)) {
        impl_->last_input_send_us = now_us;
        impl_->join.Sent(pkt.input_seq);
        impl_->accum_mouse_dx = 0.0f;
        impl_->accum_mouse_dy = 0.0f;
        impl_->pending_edge_btns = 0;
        impl_->pending_weapon_slot = 0;
        impl_->pending_equip_slot = 0;
        impl_->pending_scroll_slot_delta = 0;
        impl_->pending_seat_select = 0;
        impl_->pending_vehicle_cam_select = -1;
        impl_->pending_bot_delta = 0;
    }
}

void NetClient::KeepAlive() {
    if (!impl_ || impl_->state != ConnState::Connected) return;
    const uint64_t now_us = detail::NowUs();
    if ((now_us - impl_->last_heartbeat_send_us) < kHeartbeatIntervalUs) return;
    PktHeartbeat hb{};
    hb.timestamp_us = now_us;
    hb.seq = impl_->heartbeat_seq++;
    hb.is_reply = 0;
    detail::SendTypedPacket(impl_->game_sock, impl_->server_addr, PacketType::PKT_HEARTBEAT, impl_->client_id, hb);
    impl_->last_heartbeat_send_us = now_us;
}

bool NetClient::Poll(float dt_sec, RenderFrameData& out_frame, const LoadedLevel* level) {
    out_frame.audio_events.clear(); // A frame that stays on screen while nothing arrives must not repeat its sounds
    out_frame.announcements.clear();
    out_frame.voices.clear();
    out_frame.named_sounds.clear();
    out_frame.fx_events.clear();
    out_frame.shots.clear();
    out_frame.impacts.clear();
    if (!impl_) return false;
    const float dt = clamp_val(dt_sec, 0.0001f, 0.1f);
    const uint64_t now_us = detail::NowUs();

    // Drain all incoming packets on game socket (high limit to cleanly drain 40+ soldier chunks per frame)
    if (impl_->game_sock.IsOpen()) {
        uint8_t buf[kMaxPacketBytes + 64];
        sockaddr_in from{};
        for (int iter = 0; iter < 512; ++iter) {
            int n = impl_->game_sock.RecvFrom(buf, sizeof(buf), from);
            if (n < 0) break;
            impl_->ProcessGamePacket(from, buf, static_cast<size_t>(n), now_us);
        }
    }

    // Handle connect retries & timeouts
    if (impl_->state == ConnState::Connecting) {
        if ((now_us - impl_->connect_start_us) > kConnectTimeoutUs) {
            impl_->state = ConnState::Disconnected;
            return false;
        }
        if ((now_us - impl_->last_connect_send_us) >= kConnectRetryUs) {
            impl_->SendConnectReq(now_us);
        }
        return false;
    }

    if (impl_->state != ConnState::Connected) {
        return false;
    }

    // Timeout if server stops responding
    if ((now_us - impl_->last_server_recv_us) > kServerTimeoutUs) {
        impl_->state = ConnState::Disconnected;
        impl_->client_id = 0;
        return false;
    }

    // Keeps the connection and the ping up to date on the deploy screen too
    KeepAlive();
    if (impl_->go_waits && now_us - impl_->last_go_send_us >= kDeployRetryUs) {
        impl_->last_go_send_us = now_us;
        detail::SendTypedPacket(impl_->game_sock, impl_->server_addr, PacketType::PKT_DEPLOY_REQ, impl_->client_id, impl_->go);
    }
    const bool tc_match = PlaysTcRules(impl_->server_config);

    if (!impl_->has_world_snapshot && impl_->target_soldiers.empty() && !impl_->join.Told()) {
        if (!level || !PlaysTcRules(*level)) impl_->EnsureAndSyncCollider(level);
        return false;
    }

    // Advance local clock smoothly between 30 Hz world headers
    impl_->server_time_sec += dt;
    for (float& s : impl_->dark_since) s += dt;
    for (size_t i = 0; level && i < std::min(impl_->sequence_times.size(), level->sequences.size()); ++i) {
        float& t = impl_->sequence_times[i];
        const bool stands = i < impl_->sequence_stands.size() && impl_->sequence_stands[i] != 0u;
        if (stands) t = impl_->told_times[i];
        else if (t >= 0.0f) t = level->sequences[i].looping ? std::fmod(t + dt, level->sequences[i].length) : std::min(t + dt, level->sequences[i].length);
    }

    if (impl_->has_pred_pose) {
        impl_->EnsureAndSyncCollider(level);
    }

    if (impl_->join.Told()) {
        impl_->people_near.clear();
        for (size_t i = 0u; i < impl_->interp_soldiers.size(); ++i) {
            if (!impl_->soldier_valid[i] || static_cast<int32_t>(i) == impl_->join.Who()) continue;
            if (distance_sq(impl_->interp_soldiers[i].pos, impl_->join.Feet()) < 16.0f) impl_->people_near.push_back(impl_->join.Seen(i, impl_->interp_soldiers[i]));
        }
        if (level) {
            impl_->join.Walk(impl_->latest_move_fwd, impl_->latest_move_right, impl_->latest_sprint, dt, impl_->cached_collider, level->terrain, impl_->people_near,
                             impl_->latest_hud.player_team);
        }
        impl_->join.Step(dt);
        impl_->latest_hud.pos = impl_->join.Feet();
        impl_->latest_hud.yaw = impl_->join.Yaw();
        impl_->latest_hud.pitch = impl_->join.Pitch();
    // Lightweight local WASD foot-movement prediction + smooth server reconciliation (zero rubber-banding!)
    } else if (impl_->has_pred_pose && impl_->latest_hud.player_alive && impl_->latest_hud.in_vehicle_idx < 0) {
        const bool tc_map = level && PlaysTcRules(*level) && !impl_->cached_collider.Empty();
        const float move_mag = std::fabs(impl_->latest_move_fwd) + std::fabs(impl_->latest_move_right);
        if (move_mag > 0.01f) {
            const TcMovementRules tc_move{};
            const float speed = tc_map ? tc_move.speed[0] * (impl_->latest_sprint ? tc_move.sprint : 1.0f)
                                        : (impl_->latest_sprint ? 9.5f : 6.0f);
            const Vec3 fwd_xz = {std::sin(impl_->pred_yaw), 0.0f, std::cos(impl_->pred_yaw)};
            const Vec3 right_xz = {std::cos(impl_->pred_yaw), 0.0f, -std::sin(impl_->pred_yaw)};
            Vec3 wish = fwd_xz * impl_->latest_move_fwd + right_xz * impl_->latest_move_right;
            const float wlen = length(wish);
            if (wlen > 1.0f) wish /= wlen;
            const Vec3 from = impl_->pred_pos, way = normalize(wish);
            Vec3 pace = wish * speed;
            impl_->around.list.clear();
            impl_->around.apart = 2.0f * tc_move.radius;
            for (size_t i = 0u; i < impl_->interp_soldiers.size() && i < impl_->soldier_valid.size(); ++i) {
                const SoldierInstance& s = impl_->interp_soldiers[i];
                if (!impl_->soldier_valid[i] || (s.team_and_flags & (1u << 6)) != 0u || std::fabs(s.pos.x - from.x) > 2.0f || std::fabs(s.pos.z - from.z) > 2.0f) continue;
                const uint32_t stance = unpack_soldier_prone(s.team_and_flags) ? 2u : ((s.team_and_flags & (1u << 7)) != 0u ? 1u : 0u);
                impl_->around.list.push_back({ s.pos, tc_move.body[stance], (s.team_and_flags & 3u) == static_cast<uint32_t>(impl_->latest_hud.player_team) });
            }
            impl_->around.Press(from, way, impl_->pred_pace, dt);
            impl_->pred_pos.x += wish.x * speed * dt;
            impl_->pred_pos.z += wish.z * speed * dt;
            impl_->around.Slide(from, 1.72f, dt, impl_->pred_pos, pace);
            if (tc_map) impl_->cached_collider.ResolveCircleXZ(impl_->pred_pos, 0.28f, 1.75f);
            impl_->pred_pace = ((impl_->pred_pos.x - from.x) * way.x + (impl_->pred_pos.z - from.z) * way.z) / dt;
            if (level && level->terrain.valid()) {
                Vec3& p = impl_->pred_pos;
                if (tc_map) {
                    const float dy = impl_->cached_collider.SampleSupportHeightFootprint(level->terrain, p.x, p.z, p.y, 1.15f, 0.24f) - p.y;
                    if (dy > -2.5f) p.y += std::fabs(dy) <= 0.65f ? dy : dy * (1.0f - std::exp(-20.0f * dt));
                } else {
                    const float terr_y = level->terrain.sample_height(p.x, p.z);
                    if (p.y < terr_y - 0.35f || (impl_->has_auth_pose && impl_->auth_pos.y < terr_y - 0.35f)) {
                        if (impl_->has_auth_pose) p.y += (impl_->auth_pos.y - p.y) * (1.0f - std::exp(-12.0f * dt));
                    } else {
                        p.y = std::max(terr_y, level->terrain.water_height + 0.1f);
                    }
                }
            }
        }
        if (impl_->has_auth_pose && distance(impl_->pred_pos, impl_->auth_pos) < 3.5f) {
            const float rec_alpha = 1.0f - std::exp(-8.0f * dt);
            impl_->pred_pos = lerp(impl_->pred_pos, impl_->auth_pos, rec_alpha);
        }
        impl_->latest_hud.pos = impl_->pred_pos;
    }

    // 1. Smoothly interpolate 4,000+ soldiers (zero jitter, snap on respawn teleport)
    const float s_alpha = 1.0f - std::exp(-22.0f * dt / impl_->smoothing);
    out_frame.soldiers.clear();
    out_frame.soldier_ids.clear();
    out_frame.soldier_looks.clear();
    out_frame.lying_guns.clear();
    const bool looks = impl_->looks_there && impl_->join.Told();
    out_frame.own_soldier = impl_->join.OwnEyes() ? impl_->join.Who() : -1;
    for (size_t i = 0; i < impl_->target_soldiers.size(); ++i) {
        if (!impl_->soldier_valid[i]) continue; // not there, or nothing heard of them yet
        const bool own = static_cast<int32_t>(i) == impl_->join.Who();
        if (own && !(looks && impl_->own_in_picture && impl_->join.OwnEyes())) continue; // these are the eyes one looks through
        out_frame.soldier_ids.push_back(static_cast<uint32_t>(i));
        SoldierInstance tgt = impl_->target_soldiers[i];
        if (Impl::Track& track = impl_->tracks[i]; track.tick != 0u) {
            if ((tgt.team_and_flags & (1u << 6)) == 0u) tgt.pos = track.at + track.vel * std::min(track.since, 0.2f);
            track.since += dt;
        }
        if (own) { // they are where their own keys have brought them already
            tgt.pos = impl_->join.Feet();
            tgt.yaw = impl_->join.Yaw();
            tgt.pitch_or_muzzle = impl_->join.Pitch();
        }
        SoldierInstance& cur = impl_->interp_soldiers[i];
        const float dist_sq = distance_sq(cur.pos, tgt.pos);
        const SoldierLook& told = impl_->target_looks[i];
        const bool gets_up = looks && (cur.team_and_flags & (1u << 6)) != 0u && (tgt.team_and_flags & (1u << 6)) == 0u;
        if (dist_sq > 144.0f || gets_up) { // > 12m teleport/respawn -> instant snap
            const float phase = cur.anim_phase;
            cur = tgt;
            if (looks) cur.anim_phase = phase;
        } else {
            const Vec3 drawn_pos = cur.pos;
            cur.pos = own ? tgt.pos : lerp(cur.pos, tgt.pos, s_alpha);
            cur.yaw = own ? tgt.yaw : LerpAngleRad(cur.yaw, tgt.yaw, s_alpha);
            cur.team_and_flags = tgt.team_and_flags;
            cur.pitch_or_muzzle = own ? tgt.pitch_or_muzzle : lerp(cur.pitch_or_muzzle, tgt.pitch_or_muzzle, s_alpha);
            cur.hp_frac = tgt.hp_frac;
            // Keep smooth run animation advancing between chunk updates
            const bool is_dead = (tgt.team_and_flags & (1u << 6)) != 0;
            const float speed_norm = static_cast<float>((tgt.team_and_flags >> 24) & 0xFFu) * (1.0f / 255.0f);
            if (!is_dead && speed_norm > 0.05f) {
                // Leg cycle follows the ground the drawn soldier covers
                const float mx = cur.pos.x - drawn_pos.x, mz = cur.pos.z - drawn_pos.z;
                const float moved_m = std::sqrt(mx * mx + mz * mz);
                const uint32_t fl = tgt.team_and_flags;
                const uint32_t stance = unpack_soldier_prone(fl) ? 2u : (((fl & (1u << 7)) != 0u) ? 1u : 0u);
                const float rdot = looks ? std::sin(told.way) : unpack_soldier_strafe_norm(fl);
                const float fdot = looks ? std::cos(told.way) : std::sqrt(std::max(0.0f, 1.0f - rdot * rdot));
                const float speed = looks ? told.pace : (speed_norm > 0.90f ? 6.0f : speed_norm * 4.8f);
                const float stride = soldier_gait(stance, speed, fdot, rdot).stride;
                cur.anim_phase = std::fmod(cur.anim_phase + moved_m * (kTwoPi / stride), kTwoPi);
            } else if (!looks) {
                cur.anim_phase = tgt.anim_phase;
            }
        }
        out_frame.soldiers.push_back(cur);
        if (looks) {
            SoldierLook l = impl_->join.LookOf(static_cast<uint32_t>(i));
            l.pitch = cur.pitch_or_muzzle;
            l.way = told.way;
            l.pace = told.pace;
            out_frame.soldier_looks.push_back(l);
        }
    }
    const size_t num_soldiers = out_frame.soldiers.size();

    // 1b. M3 F6+F7: Clear stale SP menu skinning/weapon vectors & assign deterministic MP soldier variants/camos
    out_frame.skin_palettes.clear();
    out_frame.prev_skin_palettes.clear();
    out_frame.active_skin_clip_names.clear();
    out_frame.soldier_palette_offsets.assign(num_soldiers, UINT32_MAX);
    out_frame.soldier_prev_palette_offsets.assign(num_soldiers, UINT32_MAX);
    out_frame.soldier_palette_counts.assign(num_soldiers, 0u);
    {
        Mat4 invalid_wep = Mat4::identity();
        invalid_wep.m[3][3] = 0.0f;
        out_frame.soldier_weapon_transforms.assign(num_soldiers, invalid_wep);
    }
    out_frame.soldier_iff_flags.assign(num_soldiers, 0u);
    out_frame.soldier_variant_indices.resize(num_soldiers);
    out_frame.soldier_camo_ids.resize(num_soldiers);
    const uint8_t p_team_u8 = static_cast<uint8_t>((impl_->latest_hud.player_team == 2) ? 2u : 1u);
    const bool tc_people = level && !level->people_paints.empty();
    for (size_t i = 0; i < num_soldiers; ++i) {
        const uint32_t who = out_frame.soldier_ids[i];
        const uint32_t fl = out_frame.soldiers[i].team_and_flags;
        const uint32_t tm = ((fl & 3u) == 2u) ? 2u : 1u;
        const KitId kit = static_cast<KitId>(std::min<uint32_t>(unpack_soldier_kit(fl), static_cast<uint32_t>(KitId::Count) - 1u));
        const uint32_t sq = (fl >> 8) & 0x0Fu;
        const uint32_t vh = (who * 2654435761u) ^ (sq * 0x9E3779B9u);
        const uint8_t net_camo = (who < impl_->target_soldier_camos.size()) ? impl_->target_soldier_camos[who] : 0u;
        const uint8_t sub = tc_people ? (net_camo != 0u ? TcOutfitOf(net_camo) : uint8_t{ 0u }) : static_cast<uint8_t>((vh >> 16) % 3u);
        uint16_t vidx = 0u;
        const uint16_t net_vidx = (who < impl_->target_soldier_variants.size()) ? impl_->target_soldier_variants[who] : UINT16_MAX;
        if (level && !level->soldier_variant_meshes.empty()) {
            if (net_vidx < level->soldier_variant_meshes.size()) {
                vidx = net_vidx;
            } else {
                const size_t t = (tm == 2u) ? 1u : 0u;
                const size_t c = std::min<size_t>(static_cast<size_t>(KitToTcSoldierClass(kit)), 3u);
                int32_t idx = level->soldier_variant_map[t][c][sub];
                if (idx < 0 || static_cast<size_t>(idx) >= level->soldier_variant_meshes.size()) idx = level->soldier_variant_map[t][c][0];
                if (idx < 0 || static_cast<size_t>(idx) >= level->soldier_variant_meshes.size()) idx = level->soldier_variant_map[t][0][0];
                if (idx >= 0 && static_cast<size_t>(idx) < level->soldier_variant_meshes.size()) {
                    vidx = static_cast<uint16_t>(idx);
                }
            }
        } else if (net_vidx != UINT16_MAX) {
            vidx = net_vidx;
        }
        out_frame.soldier_variant_indices[i] = vidx;
        if (net_camo != 0u) {
            out_frame.soldier_camo_ids[i] = static_cast<uint8_t>(ClampSoldierCamo(net_camo));
        } else {
            const uint32_t ch = (who * 2654435761u) ^ (sq * 2246822519u);
            out_frame.soldier_camo_ids[i] = static_cast<uint8_t>(1u + ((sq * 5u + (ch & 7u)) % 18u));
        }
        if ((fl & (1u << 6)) == 0u && tm == p_team_u8 && (sq == 0u || sq == 1u)) {
            out_frame.soldier_iff_flags[i] = 0x01u;
        }
    }

    // 2. Smoothly interpolate vehicles and resolve real TC2/AIX2 mesh IDs from LoadedLevel
    const float v_alpha = 1.0f - std::exp(-20.0f * dt / impl_->smoothing);
    const size_t num_vehicles = impl_->target_vehicles.size();
    out_frame.vehicles.resize(num_vehicles);
    for (size_t i = 0; i < num_vehicles; ++i) {
        const VehicleRenderState& tgt = impl_->target_vehicles[i];
        VehicleRenderState& cur = impl_->interp_vehicles[i];
        if (!impl_->vehicle_valid[i] || distance_sq(cur.pos, tgt.pos) > 400.0f) {
            cur = tgt;
        } else {
            cur.pos = lerp(cur.pos, tgt.pos, v_alpha);
            cur.yaw = LerpAngleRad(cur.yaw, tgt.yaw, v_alpha);
            cur.rotor_angle = LerpAngleRad(cur.rotor_angle, tgt.rotor_angle, v_alpha);
            cur.speed = lerp(cur.speed, tgt.speed, v_alpha);
            cur.hp = tgt.hp;
            cur.max_hp = tgt.max_hp;
            cur.is_wreck = tgt.is_wreck;
            cur.damage_frac = tgt.damage_frac;
            cur.on_fire = tgt.on_fire;
            cur.team = tgt.team;
            cur.player_occupied = tgt.player_occupied;
            cur.turbo_active = tgt.turbo_active;
            cur.kind = tgt.kind;
            cur.vehicle_id = tgt.vehicle_id;
            cur.tc_no = tgt.tc_no;
            cur.hardpoint_count = tgt.hardpoint_count;
            cur.mounted_missile_mask = tgt.mounted_missile_mask;
            cur.name = tgt.name;
        }

        float scale = 1.0f;
        if (const VehicleMeshSet* vms = ResolveVehicleMeshes(level, cur.kind, cur.team, cur.name)) {
            cur.body_mesh_id = vms->body_mesh_id;
            cur.main_rotor_mesh_id = vms->main_rotor_mesh_id;
            cur.tail_rotor_mesh_id = vms->tail_rotor_mesh_id;
            cur.main_rotor_offset = vms->main_rotor_offset;
            cur.tail_rotor_offset = vms->tail_rotor_offset;
            cur.interior_mesh_id = vms->interior_mesh_id;
            cur.turret_mesh_id = vms->turret_mesh_id;
            cur.turret_offset = vms->turret_offset;
            cur.turret_yaw = cur.yaw;
            scale = vms->scale;

            if (!vms->hardpoints.empty()) {
                uint32_t local_valid = 0u;
                uint8_t local_cnt = 0u;
                for (const auto& hp : vms->hardpoints) {
                    if (hp.pylon_index >= 32u) continue;
                    local_valid |= (1u << hp.pylon_index);
                    local_cnt = std::max<uint8_t>(local_cnt, static_cast<uint8_t>(hp.pylon_index + 1u));
                }
                if (local_cnt > 0u) {
                    cur.hardpoint_count = local_cnt;
                    if (tgt.hardpoint_count > 8u) {
                        const uint32_t wire_bits = static_cast<uint32_t>(std::popcount(tgt.mounted_missile_mask & 0xFFu));
                        if (wire_bits == 0u) {
                            cur.mounted_missile_mask = 0u;
                        } else {
                            const uint32_t total_local = static_cast<uint32_t>(std::popcount(local_valid));
                            const uint32_t target_local = std::clamp<uint32_t>(
                                static_cast<uint32_t>(std::ceil(static_cast<float>(total_local) * static_cast<float>(wire_bits) / 8.0f)),
                                1u, total_local);
                            uint32_t scaled_mask = 0u;
                            uint32_t added = 0u;
                            for (int b = 31; b >= 0 && added < target_local; --b) {
                                const uint32_t bit = (1u << static_cast<uint32_t>(b));
                                if ((local_valid & bit) != 0u) {
                                    scaled_mask |= bit;
                                    ++added;
                                }
                            }
                            cur.mounted_missile_mask = scaled_mask;
                        }
                    } else {
                        cur.mounted_missile_mask = tgt.mounted_missile_mask & local_valid;
                    }
                }
            }
        }
        cur.transform = Mat4::scale(scale) * Mat4::rotation_y(cur.yaw) * Mat4::translation(cur.pos);
        out_frame.vehicles[i] = cur;
    }
    if (impl_->wheels.Any()) impl_->wheels.Show(out_frame.vehicles, impl_->join.Clock(), level, impl_->latest_hud.player_team);
    const int32_t own_ride = impl_->latest_hud.in_vehicle_idx;
    if (impl_->wheels.Any() && own_ride >= 0 && own_ride < static_cast<int32_t>(out_frame.vehicles.size())) {
        out_frame.vehicles[static_cast<size_t>(own_ride)].player_occupied = impl_->latest_hud.tc.wheel.seat == 0u;
    }

    // 3. Populate control points, FX, StaticDamageState, HUD, Stats, and Camera
    out_frame.control_points = impl_->latest_cps;
    if (level && PlaysTcRules(impl_->server_config)) {
        const uint8_t bit = TcModeBit(impl_->server_config.mode);
        if (impl_->masked_level != level || impl_->masked_mode != bit) {
            impl_->masked_level = level;
            impl_->masked_mode = bit;
            ++impl_->mask_version;
            impl_->mode_masks.clear();
            for (size_t p = 0u; p < level->static_placements.size(); ++p) {
                if ((level->static_placements[p].modes & bit) == 0u) impl_->mode_masks.push_back({ static_cast<uint32_t>(p), kAllPiecesHidden });
            }
        }
        // Until the server has said what stands and what is broken: the objects of this game mode, all whole
        const bool told = impl_->piece_mode_bit != 0u;
        const uint32_t version = told ? impl_->piece_version : impl_->mask_version;
        if (out_frame.piece_mask_version != version) {
            out_frame.piece_masks = told ? impl_->latest_piece_masks : impl_->mode_masks;
            out_frame.piece_mask_version = version;
        }
        out_frame.piece_mode_bit = bit;
        out_frame.sequence_times = impl_->sequence_times;
        out_frame.power.clear();
        if (impl_->moves_tick != 0u && level) {
            const size_t n = std::min<size_t>(kMaxPowerSections, level->power.sections.size());
            bool news = false;
            for (size_t s = 0u; s < n; ++s) news = news || (impl_->dark >> s & 1u) != 0u || impl_->dark_since[s] < 60.0f;
            for (size_t s = 0u; news && s < n; ++s) out_frame.power.push_back({ (impl_->dark >> s & 1u) != 0u, impl_->dark_since[s] });
        }
        out_frame.round = impl_->round;
        out_frame.loose_meshes.clear();
        out_frame.loose_touches.clear();
        if ((bit & kModeBitFlags) != 0u) HoistTcFlags(level->flags, out_frame.control_points, impl_->server_time_sec, out_frame.loose_meshes);
    }
    // The server says nothing about them when there are none. One lost packet does not make them vanish.
    const auto gone = [&](uint32_t tick) { return static_cast<int32_t>(impl_->last_world_tick - tick) > 3; };
    if (gone(impl_->tracer_tick)) impl_->latest_tracers.clear();
    if (gone(impl_->particle_tick)) impl_->latest_particles.clear();
    out_frame.tracers = impl_->latest_tracers;
    out_frame.particles = impl_->latest_particles;
    if (impl_->has_static_damage_snapshot) {
        out_frame.damaged_statics = impl_->latest_damaged_statics;
    } else if (level) {
        out_frame.damaged_statics.clear();
        if (level->destruction_lab.valid && level->destruction_lab.bay1_ruin_placement != 0xFFFFFFFFu) {
            StaticDamageState ruin_ds{};
            ruin_ds.placement_idx = level->destruction_lab.bay1_ruin_placement;
            ruin_ds.height_m = 4.0f;
            ruin_ds.hide_mesh = true;
            out_frame.damaged_statics.push_back(ruin_ds);
        }
        for (const auto& pair : level->map_ruin_swaps) {
            if (pair.ruin_placement != 0xFFFFFFFFu) {
                StaticDamageState ruin_ds{};
                ruin_ds.placement_idx = pair.ruin_placement;
                ruin_ds.height_m = 4.0f;
                ruin_ds.hide_mesh = true;
                out_frame.damaged_statics.push_back(ruin_ds);
            }
        }
    }
    for (auto& ps : impl_->pending_sounds) {
        // After a stall (level load, window drag) only the last quarter second is worth hearing
        if (static_cast<int32_t>(impl_->audio_ms - ps.server_ms) <= 250) out_frame.audio_events.push_back(std::move(ps.ev));
    }
    impl_->pending_sounds.clear();
    out_frame.combat_intensity = impl_->latest_combat_intensity;
    out_frame.active_grenades = impl_->latest_grenades;
    out_frame.tactical_beam = impl_->latest_tactical_beam;
    out_frame.deployed_gadgets = impl_->latest_gadgets;
    out_frame.things.clear();
    if (level && level->tc_carried) ThingsOfOthers(out_frame.deployed_gadgets, out_frame.active_grenades, out_frame.things);
    out_frame.audio_env_zone = impl_->latest_audio_env_zone;
    if (tc_match) RunHudClocks(impl_->latest_hud, dt);
    out_frame.hud = impl_->latest_hud;
    out_frame.hud.tc.active = tc_match;
    out_frame.hud.tc.spot_denied = impl_->join.TakeDenied();
    if (impl_->last_deploy_camo != 0u) {
        out_frame.hud.soldier_camo = impl_->last_deploy_camo;
        out_frame.player_downed_camo = impl_->last_deploy_camo;
    } else {
        out_frame.player_downed_camo = out_frame.hud.soldier_camo;
    }
    out_frame.hud.ping_ms = impl_->ping_ms;
    out_frame.hud.is_multiplayer = true;
    out_frame.stats = impl_->latest_stats;
    out_frame.stats.visible_soldiers = static_cast<uint32_t>(out_frame.soldiers.size());
    out_frame.weather = impl_->server_config.weather;
    out_frame.time_sec = impl_->server_time_sec;
    out_frame.dt_sec = dt;
    if (level && level->minimap_bounds.valid()) {
        out_frame.minimap_bounds = level->minimap_bounds;
    }

    impl_->BuildClientCamera(out_frame, level);
    if (impl_->join.Told()) {
        const float aspect = impl_->aspect_ratio;
        impl_->join.Camera(out_frame, aspect > 0.2f && aspect < 5.0f ? aspect : 16.0f / 9.0f);
        impl_->join.OwnRide(out_frame, level);
        impl_->join.People(out_frame, impl_->cached_collider, dt);
        if (looks) impl_->join.LyingGuns(out_frame.lying_guns);
    }
    out_frame.own_hands = impl_->join.Hands();
    impl_->join.Happenings(out_frame);

    out_frame.static_point_lights.clear();
    if (level && !level->static_lights.empty()) {
        struct ScoredLight {
            size_t idx;
            float score;
        };
        std::vector<ScoredLight> candidates;
        candidates.reserve(level->static_lights.size());
        for (size_t i = 0; i < level->static_lights.size(); ++i) {
            const StaticPointLightDef& sl = level->static_lights[i];
            if (sl.radius <= 0.25f || sl.intensity <= 0.005f) continue;
            const float dist = distance(sl.pos, out_frame.camera_pos);
            if (dist > sl.radius + 260.0f) continue;
            const float score = (sl.intensity * sl.radius) / (dist + 8.0f);
            candidates.push_back({i, score});
        }
        const size_t keep = std::min<size_t>(18u, candidates.size());
        if (keep > 0u) {
            std::partial_sort(
                candidates.begin(),
                candidates.begin() + static_cast<std::ptrdiff_t>(keep),
                candidates.end(),
                [](const ScoredLight& a, const ScoredLight& b) { return a.score > b.score; });
            out_frame.static_point_lights.reserve(keep);
            for (size_t k = 0; k < keep; ++k) {
                const StaticPointLightDef& sl = level->static_lights[candidates[k].idx];
                DynamicPointLight dpl{};
                dpl.pos = sl.pos;
                dpl.radius = sl.radius;
                dpl.color = sl.color;
                dpl.intensity = sl.intensity;
                out_frame.static_point_lights.push_back(dpl);
            }
        }
    }

    return impl_->has_world_snapshot;
}

} // namespace turncoat::net

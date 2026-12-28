#pragma once

#include "../core/math.h"
#include "../core/types.h"

#include <algorithm>
#include <bit>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>

namespace turncoat::net {

// ============================================================================
// TC2 Next v2 — Compact Binary UDP Wire Protocol
// All packets fit strictly within kMaxPacketBytes (<= 1,350 bytes) to avoid
// IP fragmentation on Ethernet/LAN and localhost.
// ============================================================================

constexpr uint32_t kProtocolMagic = 0x324E4642u; // "BFN2"
constexpr uint16_t kProtocolVersion = 11;
constexpr size_t kMaxPacketBytes = 1350;

constexpr uint16_t kDefaultGamePortProto = 17567;
constexpr uint16_t kDefaultDiscoveryPortProto = 17568;

constexpr uint16_t kMaxSoldiersPerChunk = 80;  // 80 * 16B = 1280B + 24B hdrs = 1304B
constexpr uint16_t kMaxPeoplePerChunk = 72;    // 72 * 18B = 1296B + 24B hdrs = 1320B
constexpr uint16_t kMaxTracersPerChunk = 64;   // 64 * 20B = 1280B + 24B hdrs = 1304B
constexpr uint16_t kMaxParticlesPerChunk = 80; // 80 * 16B = 1280B + 24B hdrs = 1304B
constexpr uint16_t kMaxVehiclesPerChunk = 50;  // 50 * 24B = 1200B + 24B hdrs = 1224B
constexpr uint16_t kMaxStaticDamagePerChunk = 100; // 100 * 12B = 1200B + 24B hdrs = 1224B
constexpr uint16_t kMaxPieceMasksPerChunk = 100;   // 100 * 12B = 1200B + 28B hdrs = 1228B
constexpr uint16_t kMaxLevelSequences = 256;   // 256 * 4B = 1024B + 20B hdrs = 1044B
constexpr uint16_t kMaxGadgetsPerChunk = 36;   // 36 * 32B = 1152B + 24B hdrs = 1176B
constexpr uint16_t kMaxFxPerClient = 256;      // Top 256 tracers & 256 particles closest to client
constexpr uint16_t kMaxSoundsPerTick = 64;     // Most audible one-shot sounds of one server tick
constexpr uint8_t kMaxWireGrenades = 16;       // Flying grenades nearest to the player
constexpr size_t kMaxSoundNameChars = 47;
constexpr uint16_t kMaxWireControlPoints = 32;
constexpr uint16_t kMaxWireScoreboard = 24;
constexpr uint16_t kMaxWireKillfeed = 6;
constexpr uint32_t kHudPacketBytes = 1320;     // TC's HUD goes out in parts (net_tc_hud.h), each in up to
constexpr uint32_t kMaxHudPackets = 16;        // so many packets with so many bytes
constexpr uint32_t kMaxMarksPerPacket = 1024;
constexpr int16_t kNobodyHere = INT16_MIN;     // NetSoldier16::x_q of somebody who is not to be seen; no place is there

enum class PacketType : uint8_t {
    PKT_DISCOVER_REQ    = 1,
    PKT_DISCOVER_RESP   = 2,
    PKT_CONNECT_REQ     = 3,
    PKT_CONNECT_ACK     = 4,
    PKT_DEPLOY_REQ      = 5,
    PKT_CLIENT_INPUT    = 6,
    PKT_WORLD_HEADER    = 7,
    PKT_SOLDIER_CHUNK   = 8,
    PKT_FX_CHUNK        = 9,
    PKT_VEHICLE_CHUNK   = 10,
    PKT_SCOREBOARD_SYNC = 11,
    PKT_HEARTBEAT       = 12,
    PKT_DISCONNECT      = 13,
    PKT_CHAT_MSG        = 14,
    PKT_STATIC_DAMAGE_CHUNK = 15,
    PKT_TACTICAL_STATE  = 16,
    PKT_GADGET_CHUNK    = 17,
    PKT_RUSH_STATE      = 18,
    PKT_AUDIO_CHUNK     = 19,
    PKT_PIECE_MASK_CHUNK = 20,
    PKT_LEVEL_MOVES     = 21,
    // TC maps
    PKT_OWN_STATE       = 22,
    PKT_HUD_PART        = 23,
    PKT_PEOPLE_MARKS    = 24,
    PKT_TC_EVENTS      = 25,
    PKT_PEOPLE_LOOKS    = 26, // what they hold and do, see net_tc_looks.h
    PKT_LETTER          = 27, // what must not get lost, see net_tc_letters.h
    PKT_PEOPLE_CHUNK    = 28, // soldiers where several people play: each with their number, the near ones more often
    PKT_TC_WHEELS      = 29  // vehicles by TC's rules, see net_tc_wheels.h
};

// PacketHeader::flags
constexpr uint8_t kHeaderYouPlay = 1u << 0;    // PKT_OWN_STATE: the soldier in it is this client's own; the others look on

enum InputButtonBits : uint32_t {
    kBtnFire            = 1u << 0,
    kBtnAltFire         = 1u << 1,
    kBtnSprint          = 1u << 2,
    kBtnTurboShift      = 1u << 3,
    kBtnJump            = 1u << 4,
    kBtnCrouch          = 1u << 5,
    kBtnReload          = 1u << 6,
    kBtnInteractE       = 1u << 7,
    kBtnToggleFreecam   = 1u << 8,
    kBtnToggleMinimap   = 1u << 9,
    kBtnRespawnKey      = 1u << 10,
    kBtnUseMedkit       = 1u << 11,
    kBtnScoreboardHeld  = 1u << 12,
    kBtnThrowGrenadeG   = 1u << 13,
    kBtnToggleVehCamC   = 1u << 14,
    kBtnCallArtyB       = 1u << 15,
    kBtnCallUavU        = 1u << 16,
    kBtnDeployFlaresX   = 1u << 17,
    kBtnToggleOrdnanceV = 1u << 18,
    kBtnToggleProneZ    = 1u << 19,
    kBtnUseGadget1      = 1u << 20,
    kBtnUseGadget2      = 1u << 21,
    kBtnDetonateC4      = 1u << 22,
    kBtnToggleLaser     = 1u << 23,
    kBtnToggleFlirN     = 1u << 24,
    kBtnInteractHeld    = 1u << 25,
    kBtnSpotHeld        = 1u << 26,
    kBtnMelee           = 1u << 27,
    kBtnReloadHeld      = 1u << 28,
    kBtnMeleeHeld       = 1u << 29,
    kBtnGrenadeHeld     = 1u << 30,
};

enum HudFlagBits : uint16_t {
    kHudPlayerAlive       = 1u << 0,
    kHudAdsActive         = 1u << 1,
    kHudTurboActive       = 1u << 2,
    kHudFreeCam           = 1u << 3,
    kHudNearVehiclePrompt = 1u << 4,
    kHudHitmarkerKill     = 1u << 5,
    kHudRoundOver         = 1u << 6,
};

#pragma pack(push, 1)

struct PacketHeader {
    uint32_t magic;        // kProtocolMagic ("BFN2")
    uint16_t version;      // kProtocolVersion
    uint8_t  type;         // PacketType
    uint8_t  flags;        // reserved / flags
    uint16_t client_id;    // 0 = server / unassigned
    uint16_t payload_size; // byte size of payload following this header
};

struct PktDiscoverReq {
    uint64_t client_timestamp_us;
    uint32_t nonce;
};

struct PktDiscoverResp {
    uint64_t echo_timestamp_us;
    uint32_t nonce;
    uint16_t game_port;
    uint8_t  mode;    // GameMode
    uint8_t  weather; // WeatherPreset
    uint32_t bot_count;
    uint16_t human_count;
    uint16_t max_humans;
    int32_t  t1_tickets;
    int32_t  t2_tickets;
    char     server_name[48];
    char     mod_name[24];
    char     map_name[48];
    uint16_t rule_count;    // what the server is set to, in the order of TcRule; 0 or not even sent: by one that knows only NORMAL
    uint16_t rules[24];
};
constexpr size_t kLeastDiscoverResp = offsetof(PktDiscoverResp, rule_count);
static_assert(kLeastDiscoverResp == 152u, "servers and programs of before could not read each other's answers any more");
static_assert(kTcRules <= std::size(PktDiscoverResp{}.rules));

struct PktConnectReq {
    uint64_t client_timestamp_us;
    uint32_t client_nonce;
    char     player_name[32];
};

struct PktConnectAck {
    uint64_t echo_timestamp_us;
    uint32_t client_nonce;
    uint16_t assigned_client_id;
    uint8_t  accepted; // 1 = accepted, 0 = rejected
    uint8_t  mode;     // GameMode
    uint32_t bot_count;
    uint32_t team1_ratio_pct;
    uint16_t server_tick_hz;
    uint16_t max_humans;
    char     server_name[48];
    char     mod_name[24];
    char     map_name[48];
    char     reject_reason[32];
    uint8_t  weather;     // WeatherPreset
    uint8_t  tc_rules;   // 1 = TC's rules on a map that is not TC's
    uint8_t  reserved[2];
};

struct PktDeployReq {
    uint32_t deploy_seq;
    uint8_t  team;              // 1 = US/AIX, 2 = OPFOR; Squad Deathmatch: 1 ALPHA to 4 DELTA
    uint8_t  kit;               // KitId (0..4)
    int16_t  cp_index;          // ControlPoint index
    uint8_t  soldier_camo;      // SoldierCamoId (0..18)
    uint8_t  reserved;          // Wave A R5: gadget3 KitGadgetId (0 = KitDefault)
    uint16_t primary_weapon_id; // PrimaryWeaponId (0=KitDefault, 1..26)
};
static_assert(sizeof(PktDeployReq) == 12, "PktDeployReq must stay 12 bytes");

// On TC maps this follows the request: what hangs on the gun, what else is carried and where to appear. It is sent again
// and again until the server says that it has come true (NetOwnHead::deployed).
struct PktDeployTc {
    PktDeployReq base;
    uint8_t  optic;             // OpticAttachment
    uint8_t  barrel;            // BarrelAttachment
    uint8_t  underbarrel;       // UnderbarrelAttachment
    uint8_t  gadget1;           // KitGadgetId
    uint8_t  gadget2;
    uint8_t  sidearm;           // SidearmId
    uint8_t  specialization;    // TcSpecialization
    uint8_t  gun_camo;          // KitLoadoutSelection::gun_camo
    int32_t  spawn_ref;         // TcSpawnOption::ref
    uint8_t  spawn_kind;        // TcSpawnKind
    uint8_t  spy;               // 1 = as the spy of the side
    uint8_t  bolts;             // of a crossbow: KitLoadoutSelection::bolt, and four bits up ::bolts
    uint8_t  knife;             // TcKnife
};
static_assert(sizeof(PktDeployTc) == 28, "PktDeployTc layout");

struct PktClientInput {
    uint32_t input_seq;
    uint64_t client_timestamp_us;
    float    move_forward;
    float    move_right;
    float    mouse_dx;
    float    mouse_dy;
    float    collective;
    float    aspect_ratio;
    float    mouse_sens;
    uint32_t buttons;
    int8_t   weapon_slot;
    int8_t   bot_count_delta_100;
    uint16_t flags; // bit 0 = has_pos_hint; from bit 8 on the field of view in degrees, 0 = the usual one
    float    pos_hint_x;
    float    pos_hint_y;
    float    pos_hint_z;
    float    yaw;
    float    pitch;
    uint8_t  equip_slot;         // 0=unchanged, 1..9=Primary/M9/Gadget1/Gadget2/Grenade/Knife/Gadget3/SpecialTool/TacticalGear
    uint8_t  seat_select;        // 0=unchanged, 1..8=F1..F8
    int8_t   vehicle_cam_select; // -1=unchanged, 0..2 explicit camera mode
    uint8_t  reserved_pad;       // Wave A R5: packed int8_t scroll_slot_delta (-1/0/+1)

    // TC maps. What is asked for once has a number and is sent along until something else is asked for: a lost packet loses nothing
    uint8_t  ask_number;         // 0 = nothing yet
    uint8_t  ask_squad_op;       // PlayerInputState::tc_squad_op and so on
    uint8_t  ask_squad_id;
    uint8_t  ask_call;
    uint8_t  ask_order;          // SquadOrderType
    uint8_t  ask_give_up;
    uint8_t  side;               // on the deploy screen: the side chosen there
    uint8_t  to_spy;
    int32_t  watch;
    uint32_t seen_tick;          // PktSoldierChunkHeader::server_tick of the places they see everybody at, 0 = none yet
    uint32_t letters;            // PKT_LETTER: all before this one have arrived
    uint8_t  rank;               // in the career they keep at home
    uint8_t  stick_flags;        // a flight stick: bit 0 = it flies, bit 1 = it has a throttle
    int8_t   stick[6];           // roll, pitch, yaw, throttle, hat to the side and up, times 127
    uint8_t  reserved[4];
};

// Compact 28-byte Control Point wire record (32 * 28 = 896 bytes)
struct NetControlPoint28 {
    int16_t  x_q;
    int16_t  y_q;
    int16_t  z_q;
    uint8_t  radius;
    uint8_t  owner_team;
    int8_t   capture_i8; // -100..+100 -> -1.0..+1.0
    uint8_t  reserved;
    uint16_t t1_count;
    uint16_t t2_count;
    char     name[14];
};

// Fixed header portion of PKT_WORLD_HEADER (followed by cp_count * NetControlPoint28)
struct PktWorldHeaderFixed {
    uint32_t server_tick;
    float    server_time_sec;
    uint32_t echo_input_seq;
    uint64_t echo_client_timestamp_us;

    // WarStats
    uint32_t total_soldiers;
    uint32_t team1_alive;
    uint32_t team2_alive;
    uint32_t team1_casualties;
    uint32_t team2_casualties;
    int32_t  team1_tickets;
    int32_t  team2_tickets;
    float    sim_ms;
    float    path_ms;
    float    combat_ms;
    uint16_t active_threads;
    uint16_t active_projectiles;
    uint16_t active_particles;
    uint16_t cp_count; // number of NetControlPoint28 immediately following

    // Player HUD & Authoritative State
    float    player_x;
    float    player_y;
    float    player_z;
    float    player_yaw;
    float    player_pitch;
    float    hp;
    float    max_hp;
    uint8_t  player_team;
    uint8_t  kit;
    uint8_t  weapon_idx;
    uint8_t  in_vehicle_kind;
    int16_t  in_vehicle_idx;
    uint16_t hud_flags; // HudFlagBits
    int16_t  ammo;
    int16_t  max_ammo;
    float    vehicle_speed;
    float    vehicle_alt;
    float    turbo_energy;
    float    hitmarker_timer;
    float    damage_flash_timer;
    float    muzzle_flash_timer;
    float    death_timer;
    float    weapon_recoil;
    float    weapon_bob;
    float    hit_dir_angle;
    int32_t  score;
    uint16_t kills;
    uint16_t deaths;
    uint8_t  winner_team;
    uint8_t  weather; // WeatherPreset
    uint8_t  active_optic;      // OpticAttachment (Sprint 64 ADS FOV parity)
    uint8_t  audio_env_zone;    // AudioEnvZone (R1.5 environmental reverb zone)
    uint8_t  primary_weapon_id; // M4 F9: PrimaryWeaponId (0..26)
    uint8_t  reserved_wep_pad;  // Wave A R5: hud.active_slot (0..8 matching KitEquipSlot)
    char     weapon_name[24];
    char     vehicle_name[24];
    char     interact_prompt[40];
    char     killer_name[24];

    // Wave A R5: Replicated 1-9 kit slots, gadgets, ammo & cooldowns
    uint16_t available_slots_mask;
    uint8_t  gadget1_id;
    uint8_t  gadget2_id;
    uint8_t  gadget3_id;
    uint8_t  grenades;
    uint8_t  max_grenades;
    uint8_t  c4_planted_count;
    uint8_t  active_barrel;
    uint8_t  active_underbarrel;
    uint8_t  tactical_flags; // bit0=laser_on, bit1=suppressed, bit2=bipod_deployed, bit3=defib_in_range, bit4=repair_in_range, bit5=repair_enemy
    uint8_t  pad_g;
    int16_t  reserve_ammo;
    int16_t  sidearm_ammo;
    int16_t  sidearm_max_ammo;
    int16_t  sidearm_reserve;
    int16_t  gadget1_ammo;
    int16_t  gadget1_max_ammo;
    int16_t  gadget2_ammo;
    int16_t  gadget2_max_ammo;
    int16_t  gadget3_ammo;
    int16_t  gadget3_max_ammo;
    int16_t  special_tool_ammo;
    int16_t  tactical_gear_ammo;
    uint16_t gadget1_cd_q; // clamp(cd, 0..60) * 100
    uint16_t gadget2_cd_q;
    uint16_t gadget3_cd_q;
    float    reload_progress;
};

// Exact 16-byte quantized soldier state (~80 soldiers per 1,304-byte UDP packet!)
// Preserves full 32-bit SoldierInstance::team_and_flags (kit, swimming, prone, aiming, strafe, death mode)
// plus per-soldier camo_id and variant_idx.
struct NetSoldier16 {
    int16_t  x_q;         // pos.x * 16.0f
    int16_t  y_q;         // pos.y * 16.0f
    int16_t  z_q;         // pos.z * 16.0f
    uint8_t  yaw_q;       // [0, 2pi) -> [0, 255]
    uint8_t  team_flags;  // bits 0..7 of SoldierInstance::team_and_flags
    uint16_t flags_mid;   // bits 8..23 of SoldierInstance::team_and_flags
    uint8_t  speed_q;     // bits 24..31 of SoldierInstance::team_and_flags
    uint8_t  anim_q;      // anim_phase mod 2pi -> [0, 255] (or death_progress if dead bit set)
    uint8_t  hp_q;        // hp_frac [0..1] -> [0..255]
    uint8_t  pitch_q;     // aim pitch [-pi/2, +pi/2] -> [0..255]
    uint8_t  camo_id;     // SoldierCamoId (0 = fallback, 1..18 = explicit server camo)
    uint8_t  variant_idx; // Soldier variant index (255 = fallback)
};

struct PktSoldierChunkHeader {
    uint32_t server_tick;
    uint16_t total_soldiers;
    uint16_t start_index;
    uint16_t count; // <= kMaxSoldiersPerChunk (80)
    uint8_t per_m;  // steps of x_q, y_q and z_q in a metre
    uint8_t looks;  // 1: of those who live anim_q is SoldierLook::way, speed_q SoldierLook::pace and pitch_q always SoldierLook::pitch
};

struct NetPerson18 { // PKT_PEOPLE_CHUNK: PktSoldierChunkHeader with start_index 0, then these
    uint16_t place;
    NetSoldier16 soldier;
};

struct NetTracer20 {
    int16_t  sx_q, sy_q, sz_q;
    int16_t  ex_q, ey_q, ez_q;
    uint8_t  r, g, b, a;
    uint16_t thickness_q; // thickness * 1000
    uint16_t intensity_q; // intensity * 100
};

struct NetParticle16 {
    int16_t  x_q, y_q, z_q;
    uint16_t size_q; // size * 100
    uint8_t  r, g, b, a;
    uint8_t  age_q;      // age_frac * 255
    uint8_t  type;       // ParticleType, +128 = the flash of a gun
    uint8_t  rot_q;      // rotation mod 2pi -> [0..255]
    uint8_t  emissive_q; // clamp(emissive, 0..8) * 31
};

struct PktFxChunkHeader {
    uint32_t server_tick;
    uint8_t  fx_kind; // 0 = tracers (NetTracer20), 1 = particles (NetParticle16)
    uint8_t  chunk_index;
    uint16_t total_items;
    uint16_t start_index;
    uint16_t count;
};

struct NetVehicle24 {
    int16_t  vehicle_id;
    uint8_t  kind;
    uint8_t  team_flags; // bits 0..1 team, bit 2 player_occupied, bit 3 turbo_active, bits 4..7 hardpoint_count (0..15)
    float    x;
    float    y;
    float    z;
    int16_t  yaw_q;      // wrapped yaw [-pi, pi] * 10000
    uint16_t rotor_q;    // rotor_angle mod 2pi -> [0..65535]
    int16_t  speed_q;    // speed * 100 (clamped)
    uint8_t  hp_q;       // hp / max_hp * 255
    uint8_t  missile_mask_8; // low 8 bits of mounted_missile_mask
};

struct PktVehicleChunkHeader {
    uint32_t server_tick;
    uint16_t total_vehicles;
    uint16_t start_index;
    uint16_t count; // <= kMaxVehiclesPerChunk (50)
    uint16_t reserved;
};

struct NetStaticDamage12 {
    uint32_t placement_idx;
    uint8_t  damage_q;
    uint8_t  collapse_q;
    uint8_t  flags;      // bit 0 = hide_mesh
    uint8_t  tilt_q;
    uint16_t height_q;   // clamp(height_m, 0..250) * 260
    uint16_t reserved;
};

struct PktStaticDamageChunkHeader {
    uint32_t server_tick;
    uint16_t total_items;
    uint16_t start_index;
    uint16_t count; // <= kMaxStaticDamagePerChunk (100)
    uint16_t reserved;
};

// TC maps: pieces of an object that are gone. What changes is sent a few times, and the whole list goes round
// packet by packet, so a lost packet is made up for.
struct NetPieceMask12 {
    uint16_t placement; // no level has more objects
    uint8_t  part, state; // see PieceMaskState
    uint64_t hidden;
};

struct PktPieceMaskChunkHeader {
    uint32_t server_tick;
    uint32_t epoch;    // another one: the list starts anew (new round, other game mode)
    uint16_t count;    // <= kMaxPieceMasksPerChunk (100)
    uint8_t  mode_bit; // kModeBit... whose objects stand on the map
    uint8_t  reserved;
};

// TC maps: how far the doors have got that open by themselves, and which halls are without current. One float per
// LoadedLevel::sequences follows, as in RenderFrameData::sequence_times.
struct PktLevelMovesHeader {
    uint32_t server_tick;
    uint16_t count;    // <= kMaxLevelSequences (256)
    uint16_t dark;     // a bit for each section of LoadedLevel::power whose current is cut
};

struct NetScoreboardEntry36 {
    char     name[24];
    uint8_t  team;
    uint8_t  is_human;
    uint16_t kills;
    uint16_t deaths;
    int32_t  score;
    uint16_t reserved;
};

struct PktScoreboardSyncHeader {
    uint32_t server_tick;
    uint8_t  scoreboard_count; // <= kMaxWireScoreboard (24)
    uint8_t  killfeed_count;   // <= kMaxWireKillfeed (6)
    uint16_t reserved;
};

struct PktHeartbeat {
    uint64_t timestamp_us;
    uint32_t seq;
    uint8_t  is_reply;
    uint8_t  reserved[3];
};

struct PktDisconnect {
    uint32_t reason_code;
    char     reason[32];
};

// Sprint 17: Multiplayer All/Team Chat Packet (self-framed with PacketHeader)
struct PktChatMsg {
    PacketHeader hdr;
    uint8_t      team_only;
    uint8_t      sender_team;
    uint16_t     pad;
    char         sender[kTcNameRoom];
    char         text[96];
};

// M6 F-R5: Tactical Laser Sight & Repair Torch wire state (96 bytes)
struct PktTacticalState {
    uint32_t server_tick;
    uint8_t  flags; // bit0=laser_active, bit1=repair_torch_active, bit2=repair_torch_damaging_enemy, bit3=has_converged_target, bit4=the torch touches nothing
    uint8_t  reserved[3];
    float    laser_start[3];
    float    laser_end[3];
    uint8_t  laser_rgba[4];
    float    repair_origin[3];
    float    repair_hit_pos[3];
    float    repair_intensity;
    float    laser_emitter_offset[3];
    float    converged_target[3];
    float    viewmodel_ads_blend;
    float    viewmodel_carry_blend;
};

// M6 S64: Compact 32-byte Deployed Gadget wire record (up to 36 per MTU packet)
struct NetDeployedGadget32 {
    float    pos[3];
    uint16_t yaw_q;
    int8_t   normal_q[3];
    uint8_t  gadget_id;
    uint8_t  team;
    uint8_t  health_q;
    uint16_t flags;
    float    pulse_phase;
    uint8_t  reserved[6];
};

struct PktGadgetChunkHeader {
    uint32_t server_tick;
    uint16_t total_items;
    uint16_t start_index;
    uint16_t count; // <= kMaxGadgetsPerChunk (36)
    uint16_t reserved;
};

// Wave B R3: Compact 24-byte Rush M-COM wire record (8 * 24 = 192B)
struct NetRushMcom24 {
    float    pos[3];
    uint8_t  sector;
    uint8_t  index;
    uint8_t  state;    // 0=Intact, 1=Armed, 2=Destroyed
    uint8_t  arm_q;    // [0..1] -> [0..255]
    uint16_t fuse_q;   // clamp(fuse_timer, 0..600) * 100
    uint8_t  defuse_q; // [0..1] -> [0..255]
    char     label[5];
};

// Wave B R3: Rush mode sector, attacker tickets, and active M-COM state (204 bytes <= 256)
struct PktRushState {
    uint32_t      server_tick;
    uint8_t       rush_active;
    uint8_t       rush_sector;
    uint8_t       rush_total_sectors;
    uint8_t       rush_mcom_count;
    uint16_t      rush_attacker_tickets;
    uint16_t      reserved;
    NetRushMcom24 mcoms[8];
};

enum NetSoundFlagBits : uint8_t {
    kSndPlayer      = 1u << 0,
    kSndRadio       = 1u << 1,
    kSndSilenced    = 1u << 2,
    kSndReloadEmpty = 1u << 3,
    kSndVelocity    = 1u << 4, // int16 velocity[3] follows the record
    kSndTeamShift   = 5        // bits 5..6: AudioEvent::team
};

// One sound. Followed by int16 velocity[3] (when kSndVelocity is set) and name_len characters.
struct NetSoundHead {
    uint8_t  type;       // SoundEventType
    uint8_t  flags;      // NetSoundFlagBits
    int16_t  x_q, y_q, z_q;
    uint8_t  volume_q;   // volume * 100
    uint16_t pitch_q;    // pitch * 10000
    uint16_t max_dist_q; // metres
    uint8_t  primary_weapon_id;
    uint8_t  gadget_id;
    uint8_t  barrel;
    uint8_t  tc_surface; // TcSurface, 0xFF = unknown
    uint8_t  sidearm_id;
    uint8_t  name_len;
};
constexpr size_t kMaxNetSoundBytes = sizeof(NetSoundHead) + 3 * sizeof(int16_t) + kMaxSoundNameChars;

enum NetAudioStateBits : uint16_t {
    kAudMissileLocked   = 1u << 0,
    kAudMissileInbound  = 1u << 1,
    kAudRadarLock       = 1u << 2,
    kAudStall           = 1u << 3,
    kAudParachuting     = 1u << 4,
    kAudAirfieldRepair  = 1u << 5,
    kAudArtilleryActive = 1u << 6
};

// Sounds of the last two server ticks, plus the few states behind the battle roar and the warning tones.
// A sound is sent in two consecutive ticks, so one lost packet does not swallow a gunshot; the client plays
// each sequence number once. Followed by grenade_count * int16[3] and sound_count sounds.
struct PktAudioChunkHeader {
    uint32_t server_tick;
    uint32_t server_ms;   // server clock; sounds older than a quarter second are dropped after a stall
    uint32_t first_seq;   // sequence number of the first sound, the others follow without gaps
    uint8_t  sound_count;
    uint8_t  grenade_count;
    uint16_t state_flags; // NetAudioStateBits
    uint8_t  combat_q;    // RenderFrameData::combat_intensity
    uint8_t  vehicle_damage_tier;
    uint8_t  flare_spoof_q; // seconds * 50
    uint8_t  spot_banner_q; // seconds * 50
    uint16_t missile_dist_q; // metres * 10
    uint16_t chute_alt_q;    // metres * 10
    int16_t  arty_q[3];
    uint8_t  arty_remaining_s;
    uint8_t  reserved;
    char     spot_banner_text[48];
};

struct PktHudPartHeader {
    uint16_t number;     // another one for every sending
    uint8_t  kind;       // HudPart
    uint8_t  packet;     // which one of
    uint8_t  packets;
    uint8_t  reserved;
    uint16_t bytes;      // in all of them
};

// Followed by a bit for each soldier and a byte for each bit that is set
struct PktPeopleMarksHeader {
    uint32_t server_tick;
    uint16_t total;
    uint16_t start;
    uint16_t count;      // <= kMaxMarksPerPacket
};

// Followed by 12 bytes for each look, 16 more for who climbs over something, and 16 for each gun
struct PktPeopleLooksHeader {
    uint32_t server_tick;
    uint8_t looks;       // <= kLooksPerPacket
    uint8_t guns;        // <= kLyingGunsPerPacket
};

#pragma pack(pop)

// Compile-time MTU & size verification
static_assert(sizeof(PacketHeader) == 12, "PacketHeader must be 12 bytes");
static_assert(sizeof(PktChatMsg) == sizeof(PacketHeader) + 128, "PktChatMsg must be 140 bytes");
static_assert(sizeof(NetPerson18) == 18 && sizeof(PacketHeader) + sizeof(PktSoldierChunkHeader) + kMaxPeoplePerChunk * sizeof(NetPerson18) <= kMaxPacketBytes, "a chunk of people exceeds the MTU");
static_assert(sizeof(PktChatMsg) <= kMaxPacketBytes, "PktChatMsg exceeds MTU");
static_assert(sizeof(PktClientInput) == 104, "PktClientInput must be 104 bytes");
static_assert(sizeof(PacketHeader) + sizeof(PktHudPartHeader) + kHudPacketBytes <= kMaxPacketBytes && kHudPacketBytes * kMaxHudPackets <= 0xFFFFu,
              "HUD part exceeds MTU");
static_assert(sizeof(PacketHeader) + sizeof(PktPeopleMarksHeader) + kMaxMarksPerPacket / 8 + kMaxMarksPerPacket <= kMaxPacketBytes,
              "People marks exceed MTU");
static_assert(sizeof(PacketHeader) + sizeof(PktClientInput) <= kMaxPacketBytes,
              "PktClientInput exceeds MTU");
static_assert(sizeof(NetSoldier16) == 16, "NetSoldier16 must be 16 bytes");
static_assert(sizeof(PktSoldierChunkHeader) == 12, "PktSoldierChunkHeader must be 12 bytes");
static_assert(sizeof(PacketHeader) + sizeof(PktSoldierChunkHeader) + kMaxSoldiersPerChunk * sizeof(NetSoldier16) <= kMaxPacketBytes,
              "Soldier chunk exceeds MTU");
static_assert(sizeof(NetTracer20) == 20, "NetTracer20 must be 20 bytes");
static_assert(sizeof(NetParticle16) == 16, "NetParticle16 must be 16 bytes");
static_assert(sizeof(PacketHeader) + sizeof(PktFxChunkHeader) + kMaxTracersPerChunk * sizeof(NetTracer20) <= kMaxPacketBytes,
              "Tracer chunk exceeds MTU");
static_assert(sizeof(PacketHeader) + sizeof(PktFxChunkHeader) + kMaxParticlesPerChunk * sizeof(NetParticle16) <= kMaxPacketBytes,
              "Particle chunk exceeds MTU");
static_assert(sizeof(NetVehicle24) == 24, "NetVehicle24 must be 24 bytes");
static_assert(sizeof(PacketHeader) + sizeof(PktVehicleChunkHeader) + kMaxVehiclesPerChunk * sizeof(NetVehicle24) <= kMaxPacketBytes,
              "Vehicle chunk exceeds MTU");
static_assert(sizeof(NetStaticDamage12) == 12, "NetStaticDamage12 must be 12 bytes");
static_assert(sizeof(PktStaticDamageChunkHeader) == 12, "PktStaticDamageChunkHeader must be 12 bytes");
static_assert(sizeof(PacketHeader) + sizeof(PktStaticDamageChunkHeader) + kMaxStaticDamagePerChunk * sizeof(NetStaticDamage12) <= kMaxPacketBytes,
              "StaticDamage chunk exceeds MTU");
static_assert(sizeof(NetPieceMask12) == 12, "NetPieceMask12 must be 12 bytes");
static_assert(sizeof(PacketHeader) + sizeof(PktPieceMaskChunkHeader) + kMaxPieceMasksPerChunk * sizeof(NetPieceMask12) <= kMaxPacketBytes,
              "PieceMask chunk exceeds MTU");
static_assert(sizeof(PacketHeader) + sizeof(PktLevelMovesHeader) + kMaxLevelSequences * sizeof(float) <= kMaxPacketBytes,
              "Level moves packet exceeds MTU");
static_assert(sizeof(NetControlPoint28) == 28, "NetControlPoint28 must be 28 bytes");
static_assert(sizeof(PacketHeader) + sizeof(PktWorldHeaderFixed) + kMaxWireControlPoints * sizeof(NetControlPoint28) <= kMaxPacketBytes,
              "WorldHeader with 32 CPs exceeds MTU");
static_assert(sizeof(NetScoreboardEntry36) == 36, "NetScoreboardEntry36 must be 36 bytes");
static_assert(sizeof(PacketHeader) + sizeof(PktScoreboardSyncHeader) + kMaxWireScoreboard * sizeof(NetScoreboardEntry36) + kMaxWireKillfeed * 48 <= kMaxPacketBytes,
              "ScoreboardSync exceeds MTU");
static_assert(sizeof(PacketHeader) + sizeof(PktDiscoverResp) <= kMaxPacketBytes,
              "PktDiscoverResp exceeds MTU");
static_assert(sizeof(PacketHeader) + sizeof(PktConnectAck) <= kMaxPacketBytes,
              "PktConnectAck exceeds MTU");
static_assert(sizeof(PktTacticalState) == 96, "PktTacticalState must be 96 bytes");
static_assert(sizeof(PacketHeader) + sizeof(PktTacticalState) <= kMaxPacketBytes,
              "PktTacticalState exceeds MTU");
static_assert(sizeof(NetDeployedGadget32) == 32, "NetDeployedGadget32 must be 32 bytes");
static_assert(sizeof(PktGadgetChunkHeader) == 12, "PktGadgetChunkHeader must be 12 bytes");
static_assert(sizeof(PacketHeader) + sizeof(PktGadgetChunkHeader) + kMaxGadgetsPerChunk * sizeof(NetDeployedGadget32) <= kMaxPacketBytes,
              "Gadget chunk exceeds MTU");
static_assert(sizeof(NetSoundHead) == 19, "NetSoundHead must be 19 bytes");
static_assert(sizeof(PktAudioChunkHeader) == 80, "PktAudioChunkHeader must be 80 bytes");
static_assert(sizeof(PacketHeader) + sizeof(PktAudioChunkHeader) + kMaxWireGrenades * 6 + kMaxNetSoundBytes <= kMaxPacketBytes,
              "Audio chunk exceeds MTU");
static_assert(sizeof(NetRushMcom24) == 24, "NetRushMcom24 must be 24 bytes");
static_assert(sizeof(PktRushState) <= 256, "PktRushState must be <= 256 bytes");
static_assert(sizeof(PacketHeader) + sizeof(PktRushState) <= kMaxPacketBytes,
              "PktRushState exceeds MTU");

inline WeatherPreset SanitizeWeatherPreset(uint8_t raw) {
    return (raw < static_cast<uint8_t>(WeatherPreset::Count))
               ? static_cast<WeatherPreset>(raw)
               : WeatherPreset::TropicalNoon;
}

// ============================================================================
// Safe String & Quantization Helpers
// ============================================================================

inline void CopyFixedStr(char* dst, size_t dst_size, const std::string& src) {
    if (dst_size == 0) return;
    std::memset(dst, 0, dst_size);
    const size_t n = std::min(src.size(), dst_size - 1);
    if (n > 0) std::memcpy(dst, src.data(), n);
}

inline void CopyFixedCStr(char* dst, size_t dst_size, const char* src) {
    if (dst_size == 0) return;
    std::memset(dst, 0, dst_size);
    if (!src) return;
    const size_t n = std::min(std::strlen(src), dst_size - 1);
    if (n > 0) std::memcpy(dst, src, n);
}

inline std::string ReadFixedStr(const char* src, size_t max_len) {
    size_t len = 0;
    while (len < max_len && src[len] != '\0') ++len;
    return std::string(src, len);
}

inline int16_t QuantizeCoord16(float v, float per_m = 16.0f) {
    const float scaled = clamp_val(v * per_m, -32767.0f, 32767.0f);
    return static_cast<int16_t>(std::lround(scaled));
}

inline float DequantizeCoord16(int16_t q) {
    return static_cast<float>(q) * (1.0f / 16.0f);
}

inline uint8_t QuantizeAngleU8(float rad) {
    float wrapped = std::fmod(rad, kTwoPi);
    if (wrapped < 0.0f) wrapped += kTwoPi;
    int q = static_cast<int>(std::lround((wrapped / kTwoPi) * 255.0f));
    return static_cast<uint8_t>(clamp_val(q, 0, 255));
}

inline float DequantizeAngleU8(uint8_t q) {
    return (static_cast<float>(q) / 255.0f) * kTwoPi;
}

inline uint16_t QuantizeAngleU16(float rad) {
    float wrapped = std::fmod(rad, kTwoPi);
    if (wrapped < 0.0f) wrapped += kTwoPi;
    int q = static_cast<int>(std::lround((wrapped / kTwoPi) * 65535.0f));
    return static_cast<uint16_t>(clamp_val(q, 0, 65535));
}

inline float DequantizeAngleU16(uint16_t q) {
    return (static_cast<float>(q) / 65535.0f) * kTwoPi;
}

inline uint8_t QuantizeUnorm8(float v) {
    return static_cast<uint8_t>(clamp_val(v, 0.0f, 1.0f) * 255.0f + 0.5f);
}

inline float DequantizeUnorm8(uint8_t q) {
    return static_cast<float>(q) * (1.0f / 255.0f);
}

// Writes one sound to dst (room for kMaxNetSoundBytes) and returns its size, 0 for one that cannot be placed.
inline size_t PackSound(const AudioEvent& ev, uint8_t* dst) {
    if (!std::isfinite(ev.pos.x) || !std::isfinite(ev.pos.y) || !std::isfinite(ev.pos.z) ||
        !std::isfinite(ev.volume) || !std::isfinite(ev.pitch) || !std::isfinite(ev.max_dist)) {
        return 0;
    }
    const bool moving = std::isfinite(ev.velocity.x) && std::isfinite(ev.velocity.y) && std::isfinite(ev.velocity.z) &&
                        (std::fabs(ev.velocity.x) + std::fabs(ev.velocity.y) + std::fabs(ev.velocity.z) > 0.1f);
    NetSoundHead h{};
    h.type = static_cast<uint8_t>(ev.type);
    h.flags = static_cast<uint8_t>(
        (ev.is_player ? kSndPlayer : 0u) | (ev.is_radio ? kSndRadio : 0u) | (ev.silenced ? kSndSilenced : 0u) |
        (ev.is_reload_empty ? kSndReloadEmpty : 0u) | (moving ? kSndVelocity : 0u) |
        ((ev.team & 3u) << kSndTeamShift));
    h.x_q = QuantizeCoord16(ev.pos.x);
    h.y_q = QuantizeCoord16(ev.pos.y);
    h.z_q = QuantizeCoord16(ev.pos.z);
    h.volume_q = static_cast<uint8_t>(std::lround(clamp_val(ev.volume, 0.0f, 2.55f) * 100.0f));
    h.pitch_q = static_cast<uint16_t>(std::lround(clamp_val(ev.pitch, 0.0f, 6.5f) * 10000.0f));
    h.max_dist_q = static_cast<uint16_t>(std::lround(clamp_val(ev.max_dist, 0.0f, 65535.0f)));
    h.primary_weapon_id = ev.primary_weapon_id;
    h.gadget_id = ev.gadget_id;
    h.barrel = ev.barrel;
    h.tc_surface = ev.tc_surface;
    h.sidearm_id = ev.sidearm_id;
    h.name_len = static_cast<uint8_t>(std::min(ev.sound_name.size(), kMaxSoundNameChars));
    size_t n = sizeof(h);
    std::memcpy(dst, &h, sizeof(h));
    if (moving) {
        const int16_t v[3] = {QuantizeCoord16(ev.velocity.x), QuantizeCoord16(ev.velocity.y), QuantizeCoord16(ev.velocity.z)};
        std::memcpy(dst + n, v, sizeof(v));
        n += sizeof(v);
    }
    if (h.name_len > 0) std::memcpy(dst + n, ev.sound_name.data(), h.name_len);
    return n + h.name_len;
}

// Reads one sound and returns the bytes it took, 0 when the packet is cut short.
inline size_t UnpackSound(const uint8_t* src, size_t avail, AudioEvent& out) {
    NetSoundHead h{};
    if (avail < sizeof(h)) return 0;
    std::memcpy(&h, src, sizeof(h));
    const bool moving = (h.flags & kSndVelocity) != 0u;
    size_t n = sizeof(h) + (moving ? 3 * sizeof(int16_t) : 0u);
    if (h.name_len > kMaxSoundNameChars || avail < n + h.name_len) return 0;
    out = AudioEvent{};
    out.type = static_cast<SoundEventType>(h.type);
    out.pos = {DequantizeCoord16(h.x_q), DequantizeCoord16(h.y_q), DequantizeCoord16(h.z_q)};
    out.volume = static_cast<float>(h.volume_q) * 0.01f;
    out.pitch = static_cast<float>(h.pitch_q) * 0.0001f;
    out.max_dist = static_cast<float>(h.max_dist_q);
    out.is_player = (h.flags & kSndPlayer) != 0u;
    out.is_radio = (h.flags & kSndRadio) != 0u;
    out.silenced = (h.flags & kSndSilenced) ? 1u : 0u;
    out.is_reload_empty = (h.flags & kSndReloadEmpty) ? 1u : 0u;
    out.team = static_cast<uint8_t>((h.flags >> kSndTeamShift) & 3u);
    out.primary_weapon_id = h.primary_weapon_id;
    out.gadget_id = h.gadget_id;
    out.barrel = h.barrel;
    out.tc_surface = h.tc_surface;
    out.sidearm_id = h.sidearm_id;
    if (moving) {
        int16_t v[3];
        std::memcpy(v, src + sizeof(h), sizeof(v));
        out.velocity = {DequantizeCoord16(v[0]), DequantizeCoord16(v[1]), DequantizeCoord16(v[2])};
    }
    out.sound_name.assign(reinterpret_cast<const char*>(src + n), h.name_len);
    return n + h.name_len;
}

constexpr float kPaceSteps = 32.0f; // of SoldierLook::pace in one m/s

inline NetSoldier16 PackSoldier16(
    const SoldierInstance& s,
    uint8_t camo_id = 0u,
    uint16_t variant_idx = UINT16_MAX,
    float per_m = 16.0f,
    const SoldierLook* look = nullptr)
{
    NetSoldier16 out{};
    out.x_q = QuantizeCoord16(s.pos.x, per_m);
    out.y_q = QuantizeCoord16(s.pos.y, per_m);
    out.z_q = QuantizeCoord16(s.pos.z, per_m);
    out.yaw_q = QuantizeAngleU8(s.yaw);
    out.team_flags = static_cast<uint8_t>(s.team_and_flags & 0xFFu);
    out.flags_mid  = static_cast<uint16_t>((s.team_and_flags >> 8) & 0xFFFFu);
    out.speed_q    = static_cast<uint8_t>((s.team_and_flags >> 24) & 0xFFu);
    const bool is_dead = (out.team_flags & (1u << 6)) != 0;
    if (is_dead) {
        out.anim_q = static_cast<uint8_t>((s.team_and_flags >> 16) & 0xFFu); // death_progress
    } else {
        out.anim_q = QuantizeAngleU8(look ? look->way : s.anim_phase);
        if (look) out.speed_q = static_cast<uint8_t>(clamp_val(look->pace * kPaceSteps + 0.5f, 0.0f, 255.0f));
    }
    out.hp_q = QuantizeUnorm8(s.hp_frac);
    // Map pitch [-pi/2, +pi/2] -> [0, 255]
    const float p_norm = clamp_val(((look && !is_dead ? look->pitch : s.pitch_or_muzzle) + 1.5707963f) / 3.14159265f, 0.0f, 1.0f);
    out.pitch_q = QuantizeUnorm8(p_norm);
    out.camo_id = camo_id;
    out.variant_idx = (variant_idx < 255u) ? static_cast<uint8_t>(variant_idx) : 255u;
    return out;
}

inline SoldierInstance UnpackSoldier16(
    const NetSoldier16& n,
    uint8_t* out_camo_id = nullptr,
    uint16_t* out_variant_idx = nullptr,
    float per_m = 16.0f,
    SoldierLook* look = nullptr)
{
    SoldierInstance s{};
    s.pos = Vec3{ static_cast<float>(n.x_q), static_cast<float>(n.y_q), static_cast<float>(n.z_q) } * (1.0f / per_m);
    s.yaw = DequantizeAngleU8(n.yaw_q);
    const bool is_dead = (n.team_flags & (1u << 6)) != 0;
    s.team_and_flags = static_cast<uint32_t>(n.team_flags) |
                       (static_cast<uint32_t>(n.flags_mid) << 8) |
                       (static_cast<uint32_t>(n.speed_q) << 24);
    s.anim_phase = is_dead ? 0.0f : DequantizeAngleU8(n.anim_q);
    s.pitch_or_muzzle = DequantizeUnorm8(n.pitch_q) * 3.14159265f - 1.5707963f;
    if (look) {
        *look = {};
        if (!is_dead) {
            look->pitch = s.pitch_or_muzzle;
            look->way = wrap_angle(s.anim_phase);
            look->pace = static_cast<float>(n.speed_q) * (1.0f / kPaceSteps);
            s.team_and_flags = (s.team_and_flags & 0xFFFFFFu) | (static_cast<uint32_t>(saturate(look->pace * (1.0f / 4.8f)) * 255.0f + 0.5f) << 24);
            s.anim_phase = 0.0f;
        }
    }
    s.hp_frac = DequantizeUnorm8(n.hp_q);
    if (out_camo_id) *out_camo_id = n.camo_id;
    if (out_variant_idx) {
        *out_variant_idx = (n.variant_idx < 255u) ? static_cast<uint16_t>(n.variant_idx) : UINT16_MAX;
    }
    return s;
}

inline NetTracer20 PackTracer20(const TracerInstance& t) {
    NetTracer20 out{};
    out.sx_q = QuantizeCoord16(t.start.x);
    out.sy_q = QuantizeCoord16(t.start.y);
    out.sz_q = QuantizeCoord16(t.start.z);
    out.ex_q = QuantizeCoord16(t.end.x);
    out.ey_q = QuantizeCoord16(t.end.y);
    out.ez_q = QuantizeCoord16(t.end.z);
    out.r = QuantizeUnorm8(t.color.x);
    out.g = QuantizeUnorm8(t.color.y);
    out.b = QuantizeUnorm8(t.color.z);
    out.a = QuantizeUnorm8(t.color.w);
    out.thickness_q = static_cast<uint16_t>(clamp_val(t.thickness * 1000.0f, 0.0f, 65535.0f));
    out.intensity_q = static_cast<uint16_t>(clamp_val(t.intensity * 100.0f, 0.0f, 65535.0f));
    return out;
}

inline TracerInstance UnpackTracer20(const NetTracer20& n) {
    TracerInstance t{};
    t.start = {DequantizeCoord16(n.sx_q), DequantizeCoord16(n.sy_q), DequantizeCoord16(n.sz_q)};
    t.end = {DequantizeCoord16(n.ex_q), DequantizeCoord16(n.ey_q), DequantizeCoord16(n.ez_q)};
    t.color = {DequantizeUnorm8(n.r), DequantizeUnorm8(n.g), DequantizeUnorm8(n.b), DequantizeUnorm8(n.a)};
    t.thickness = static_cast<float>(n.thickness_q) * 0.001f;
    t.intensity = static_cast<float>(n.intensity_q) * 0.01f;
    return t;
}

inline NetParticle16 PackParticle16(const ParticleInstance& p) {
    NetParticle16 out{};
    out.x_q = QuantizeCoord16(p.pos.x);
    out.y_q = QuantizeCoord16(p.pos.y);
    out.z_q = QuantizeCoord16(p.pos.z);
    out.size_q = static_cast<uint16_t>(clamp_val(p.size * 100.0f, 0.0f, 65535.0f));
    out.r = QuantizeUnorm8(p.color.x);
    out.g = QuantizeUnorm8(p.color.y);
    out.b = QuantizeUnorm8(p.color.z);
    out.a = QuantizeUnorm8(p.color.w);
    out.age_q = QuantizeUnorm8(p.age_frac);
    out.type = static_cast<uint8_t>((p.type & 0x7Fu) | (FlashShapeOf(p) != 0u ? 0x80u : 0u)); // guests see the same flash of a gun
    out.rot_q = QuantizeAngleU8(p.rotation);
    out.emissive_q = static_cast<uint8_t>(clamp_val(p.emissive * 31.0f, 0.0f, 255.0f));
    return out;
}

inline ParticleInstance UnpackParticle16(const NetParticle16& n) {
    ParticleInstance p{};
    p.pos = {DequantizeCoord16(n.x_q), DequantizeCoord16(n.y_q), DequantizeCoord16(n.z_q)};
    p.size = static_cast<float>(n.size_q) * 0.01f;
    p.color = {DequantizeUnorm8(n.r), DequantizeUnorm8(n.g), DequantizeUnorm8(n.b), DequantizeUnorm8(n.a)};
    p.age_frac = DequantizeUnorm8(n.age_q);
    p.type = n.type & 0x7Fu;
    p.rotation = DequantizeAngleU8(n.rot_q) + ((n.type & 0x80u) != 0u ? kFlashMark : 0.0f);
    p.emissive = static_cast<float>(n.emissive_q) * (1.0f / 31.0f);
    return p;
}

enum class VehicleNetVariant : uint8_t {
    Default = 0,
    F35B    = 1,
    BTR90   = 2,
    DPV     = 3,
    LAV25   = 4,
    BMP2    = 5,
    Su47    = 6
};

inline uint8_t DetectVehicleNetVariant(const std::string& name) {
    if (name.empty()) return static_cast<uint8_t>(VehicleNetVariant::Default);
    std::string lo = name;
    for (char& ch : lo) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    if (lo.find("f35") != std::string::npos || lo.find("f-35") != std::string::npos) {
        return static_cast<uint8_t>(VehicleNetVariant::F35B);
    }
    if (lo.find("btr90") != std::string::npos || lo.find("btr-90") != std::string::npos ||
        lo.find("btr") != std::string::npos) {
        return static_cast<uint8_t>(VehicleNetVariant::BTR90);
    }
    if (lo.find("dpv") != std::string::npos) {
        return static_cast<uint8_t>(VehicleNetVariant::DPV);
    }
    if (lo.find("lav") != std::string::npos || lo.find("bradley") != std::string::npos) {
        return static_cast<uint8_t>(VehicleNetVariant::LAV25);
    }
    if (lo.find("bmp") != std::string::npos) {
        return static_cast<uint8_t>(VehicleNetVariant::BMP2);
    }
    if (lo.find("su-47") != std::string::npos || lo.find("su47") != std::string::npos ||
        lo.find("berkut") != std::string::npos) {
        return static_cast<uint8_t>(VehicleNetVariant::Su47);
    }
    return static_cast<uint8_t>(VehicleNetVariant::Default);
}

inline const char* VariantVehicleName(uint8_t variant) {
    switch (static_cast<VehicleNetVariant>(variant)) {
        case VehicleNetVariant::F35B:  return "F-35B LIGHTNING II";
        case VehicleNetVariant::BTR90: return "BTR-90 IFV";
        case VehicleNetVariant::DPV:   return "DPV FAST ATTACK";
        case VehicleNetVariant::LAV25: return "LAV-25 IFV";
        case VehicleNetVariant::BMP2:  return "BMP-2 IFV";
        case VehicleNetVariant::Su47:  return "SU-47 BERKUT";
        default:                       return "";
    }
}

inline NetVehicle24 PackVehicle24(const VehicleRenderState& v) {
    NetVehicle24 out{};
    out.vehicle_id = static_cast<int16_t>(v.vehicle_id);
    const uint8_t variant = DetectVehicleNetVariant(v.name);
    out.kind = static_cast<uint8_t>((static_cast<uint8_t>(v.kind) & 0x0Fu) | ((variant & 0x0Fu) << 4));
    const uint8_t hp_nibble = static_cast<uint8_t>(std::min<uint8_t>(v.hardpoint_count, 15u));
    out.team_flags = static_cast<uint8_t>((v.team & 0x3) |
                                          (v.player_occupied ? (1u << 2) : 0u) |
                                          (v.turbo_active ? (1u << 3) : 0u) |
                                          ((hp_nibble & 0x0Fu) << 4));
    out.x = v.pos.x;
    out.y = v.pos.y;
    out.z = v.pos.z;
    float yw = std::fmod(v.yaw + kPi, kTwoPi);
    if (yw < 0.0f) yw += kTwoPi;
    yw -= kPi;
    out.yaw_q = static_cast<int16_t>(clamp_val(yw * 10000.0f, -32767.0f, 32767.0f));
    // Its lowest five bits say which of TC's vehicles it is (tc_no + 1); a rotor still turns in steps of 0.2 degrees
    out.rotor_q = static_cast<uint16_t>((QuantizeAngleU16(v.rotor_angle) & 0xFFE0u) | static_cast<uint32_t>(clamp_val(static_cast<int>(v.tc_no) + 1, 0, 31)));
    out.speed_q = static_cast<int16_t>(clamp_val(v.speed * 100.0f, -32767.0f, 32767.0f));
    const float hp_frac = (v.max_hp > 0.001f) ? (v.hp / v.max_hp) : 1.0f;
    out.hp_q = v.is_wreck ? uint8_t{ 0u } : std::max<uint8_t>(QuantizeUnorm8(hp_frac), 1u); // nothing left: a wreck
    if (v.hardpoint_count <= 8u) {
        out.missile_mask_8 = static_cast<uint8_t>(v.mounted_missile_mask & 0xFFu);
    } else {
        const uint32_t valid_bits = (v.hardpoint_count >= 32u) ? 0xFFFFFFFFu : ((1u << v.hardpoint_count) - 1u);
        const uint32_t active_mask = v.mounted_missile_mask & valid_bits;
        if (active_mask == 0u) {
            out.missile_mask_8 = 0u;
        } else {
            const uint32_t set_bits = static_cast<uint32_t>(std::popcount(active_mask));
            const uint8_t active_8 = std::clamp<uint8_t>(
                static_cast<uint8_t>(std::ceil(8.0f * static_cast<float>(set_bits) / static_cast<float>(v.hardpoint_count))),
                1u, 8u);
            out.missile_mask_8 = (active_8 >= 8u) ? 0xFFu : static_cast<uint8_t>((1u << active_8) - 1u);
        }
    }
    return out;
}

inline VehicleRenderState UnpackVehicle24(const NetVehicle24& nv) {
    VehicleRenderState v{};
    v.vehicle_id = nv.vehicle_id;
    v.kind = static_cast<VehicleKind>(nv.kind & 0x0Fu);
    const uint8_t variant = (nv.kind >> 4) & 0x0Fu;
    const char* vname = VariantVehicleName(variant);
    if (vname[0] != '\0') {
        v.name = vname;
    }
    v.team = nv.team_flags & 0x3;
    v.player_occupied = (nv.team_flags & (1u << 2)) != 0;
    v.turbo_active = (nv.team_flags & (1u << 3)) != 0;
    v.hardpoint_count = static_cast<uint8_t>((nv.team_flags >> 4) & 0x0Fu);
    v.mounted_missile_mask = static_cast<uint32_t>(nv.missile_mask_8);
    v.pos = {nv.x, nv.y, nv.z};
    v.yaw = static_cast<float>(nv.yaw_q) * 0.0001f;
    v.rotor_angle = DequantizeAngleU16(static_cast<uint16_t>(nv.rotor_q & 0xFFE0u));
    v.tc_no = static_cast<int16_t>((nv.rotor_q & 31u) - 1);
    v.speed = static_cast<float>(nv.speed_q) * 0.01f;
    v.max_hp = 100.0f;
    const float left = nv.hp_q <= 1u ? 0.0f : DequantizeUnorm8(nv.hp_q);
    v.hp = left * 100.0f;
    v.is_wreck = nv.hp_q == 0u;
    v.damage_frac = 1.0f - left;
    v.on_fire = left < 0.35f;
    return v;
}

inline NetStaticDamage12 PackStaticDamage12(const StaticDamageState& ds) {
    NetStaticDamage12 out{};
    out.placement_idx = ds.placement_idx;
    out.damage_q = QuantizeUnorm8(ds.damage_01);
    out.collapse_q = QuantizeUnorm8(ds.collapse_01);
    out.flags = ds.hide_mesh ? 1u : 0u;
    out.tilt_q = QuantizeAngleU8(ds.tilt_seed);
    out.height_q = static_cast<uint16_t>(clamp_val(ds.height_m, 0.0f, 250.0f) * 260.0f + 0.5f);
    out.reserved = 0u;
    return out;
}

inline StaticDamageState UnpackStaticDamage12(const NetStaticDamage12& n) {
    StaticDamageState ds{};
    ds.placement_idx = n.placement_idx;
    ds.damage_01 = DequantizeUnorm8(n.damage_q);
    ds.collapse_01 = DequantizeUnorm8(n.collapse_q);
    ds.hide_mesh = (n.flags & 1u) != 0u;
    ds.tilt_seed = DequantizeAngleU8(n.tilt_q);
    ds.height_m = static_cast<float>(n.height_q) * (1.0f / 260.0f);
    return ds;
}

inline PktTacticalState PackTacticalState(const TacticalBeamRenderState& tb, uint32_t server_tick) {
    PktTacticalState out{};
    out.server_tick = server_tick;
    out.flags = static_cast<uint8_t>(
        (tb.laser_active ? (1u << 0) : 0u) |
        (tb.repair_torch_active ? (1u << 1) : 0u) |
        (tb.repair_torch_damaging_enemy ? (1u << 2) : 0u) |
        (tb.has_converged_target ? (1u << 3) : 0u) |
        (tb.repair_touches ? 0u : (1u << 4)));
    out.laser_start[0] = tb.laser_start.x;
    out.laser_start[1] = tb.laser_start.y;
    out.laser_start[2] = tb.laser_start.z;
    out.laser_end[0] = tb.laser_end.x;
    out.laser_end[1] = tb.laser_end.y;
    out.laser_end[2] = tb.laser_end.z;
    out.laser_rgba[0] = QuantizeUnorm8(tb.laser_color.x);
    out.laser_rgba[1] = QuantizeUnorm8(tb.laser_color.y);
    out.laser_rgba[2] = QuantizeUnorm8(tb.laser_color.z);
    out.laser_rgba[3] = QuantizeUnorm8(tb.laser_color.w);
    out.repair_origin[0] = tb.repair_origin.x;
    out.repair_origin[1] = tb.repair_origin.y;
    out.repair_origin[2] = tb.repair_origin.z;
    out.repair_hit_pos[0] = tb.repair_hit_pos.x;
    out.repair_hit_pos[1] = tb.repair_hit_pos.y;
    out.repair_hit_pos[2] = tb.repair_hit_pos.z;
    out.repair_intensity = tb.repair_intensity;
    out.laser_emitter_offset[0] = tb.laser_emitter_offset.x;
    out.laser_emitter_offset[1] = tb.laser_emitter_offset.y;
    out.laser_emitter_offset[2] = tb.laser_emitter_offset.z;
    out.converged_target[0] = tb.converged_target.x;
    out.converged_target[1] = tb.converged_target.y;
    out.converged_target[2] = tb.converged_target.z;
    out.viewmodel_ads_blend = tb.viewmodel_ads_blend;
    out.viewmodel_carry_blend = tb.viewmodel_carry_blend;
    return out;
}

inline TacticalBeamRenderState UnpackTacticalState(const PktTacticalState& p) {
    TacticalBeamRenderState tb{};
    tb.laser_active = (p.flags & (1u << 0)) != 0u;
    tb.repair_torch_active = (p.flags & (1u << 1)) != 0u;
    tb.repair_torch_damaging_enemy = (p.flags & (1u << 2)) != 0u;
    tb.has_converged_target = (p.flags & (1u << 3)) != 0u;
    tb.repair_touches = (p.flags & (1u << 4)) == 0u;
    tb.laser_start = {p.laser_start[0], p.laser_start[1], p.laser_start[2]};
    tb.laser_end = {p.laser_end[0], p.laser_end[1], p.laser_end[2]};
    tb.laser_color = {
        DequantizeUnorm8(p.laser_rgba[0]),
        DequantizeUnorm8(p.laser_rgba[1]),
        DequantizeUnorm8(p.laser_rgba[2]),
        DequantizeUnorm8(p.laser_rgba[3])
    };
    tb.repair_origin = {p.repair_origin[0], p.repair_origin[1], p.repair_origin[2]};
    tb.repair_hit_pos = {p.repair_hit_pos[0], p.repair_hit_pos[1], p.repair_hit_pos[2]};
    tb.repair_intensity = p.repair_intensity;
    tb.laser_emitter_offset = {p.laser_emitter_offset[0], p.laser_emitter_offset[1], p.laser_emitter_offset[2]};
    tb.converged_target = {p.converged_target[0], p.converged_target[1], p.converged_target[2]};
    tb.viewmodel_ads_blend = p.viewmodel_ads_blend;
    tb.viewmodel_carry_blend = p.viewmodel_carry_blend;
    return tb;
}

inline NetDeployedGadget32 PackDeployedGadget32(const DeployedGadgetRenderInstance& g) {
    NetDeployedGadget32 out{};
    out.pos[0] = g.pos.x;
    out.pos[1] = g.pos.y;
    out.pos[2] = g.pos.z;
    out.yaw_q = QuantizeAngleU16(g.yaw);
    auto qn = [](float v) -> int8_t {
        return static_cast<int8_t>(std::lround(clamp_val(v * 127.0f, -127.0f, 127.0f)));
    };
    out.normal_q[0] = qn(g.normal.x);
    out.normal_q[1] = qn(g.normal.y);
    out.normal_q[2] = qn(g.normal.z);
    out.gadget_id = static_cast<uint8_t>(std::min<uint32_t>(g.gadget_id, 255u));
    out.team = static_cast<uint8_t>(std::min<uint32_t>(g.team, 255u));
    out.health_q = QuantizeUnorm8(g.health_frac);
    out.flags = static_cast<uint16_t>(g.flags & 0xFFFFu);
    out.pulse_phase = g.pulse_phase;
    return out;
}

inline DeployedGadgetRenderInstance UnpackDeployedGadget32(const NetDeployedGadget32& n) {
    DeployedGadgetRenderInstance g{};
    g.pos = {n.pos[0], n.pos[1], n.pos[2]};
    g.yaw = DequantizeAngleU16(n.yaw_q);
    g.normal = normalize(Vec3{
        static_cast<float>(n.normal_q[0]) * (1.0f / 127.0f),
        static_cast<float>(n.normal_q[1]) * (1.0f / 127.0f),
        static_cast<float>(n.normal_q[2]) * (1.0f / 127.0f)
    }, {0.0f, 1.0f, 0.0f});
    g.gadget_id = n.gadget_id;
    g.team = n.team;
    g.health_frac = DequantizeUnorm8(n.health_q);
    g.flags = n.flags;
    g.pulse_phase = n.pulse_phase;
    return g;
}

inline PktRushState PackRushState(const PlayerHudState& hud, uint32_t server_tick) {
    PktRushState out{};
    out.server_tick = server_tick;
    out.rush_active = hud.rush_active ? 1u : 0u;
    out.rush_sector = hud.rush_sector;
    out.rush_total_sectors = hud.rush_total_sectors;
    const uint8_t cnt = std::min<uint8_t>(hud.rush_mcom_count, 8u);
    out.rush_mcom_count = cnt;
    out.rush_attacker_tickets = hud.rush_attacker_tickets;
    for (uint8_t i = 0u; i < cnt; ++i) {
        const RushMcomState& src = hud.rush_mcoms[i];
        NetRushMcom24& dst = out.mcoms[i];
        dst.pos[0] = src.pos.x;
        dst.pos[1] = src.pos.y;
        dst.pos[2] = src.pos.z;
        dst.sector = src.sector;
        dst.index = src.index;
        dst.state = src.state;
        dst.arm_q = QuantizeUnorm8(src.arm_progress);
        dst.fuse_q = static_cast<uint16_t>(std::lround(clamp_val(src.fuse_timer, 0.0f, 600.0f) * 100.0f));
        dst.defuse_q = QuantizeUnorm8(src.defuse_progress);
        CopyFixedCStr(dst.label, sizeof(dst.label), src.label);
    }
    return out;
}

inline void UnpackRushState(const PktRushState& p, PlayerHudState& out_hud) {
    out_hud.rush_active = (p.rush_active != 0u);
    out_hud.rush_sector = p.rush_sector;
    out_hud.rush_total_sectors = (p.rush_total_sectors > 0u) ? p.rush_total_sectors : 4u;
    out_hud.rush_attacker_tickets = p.rush_attacker_tickets;
    const uint8_t cnt = std::min<uint8_t>(p.rush_mcom_count, 8u);
    out_hud.rush_mcom_count = cnt;
    for (uint8_t i = 0u; i < 8u; ++i) {
        out_hud.rush_mcoms[i] = RushMcomState{};
        if (i < cnt) {
            const NetRushMcom24& src = p.mcoms[i];
            RushMcomState& dst = out_hud.rush_mcoms[i];
            dst.pos = { src.pos[0], src.pos[1], src.pos[2] };
            dst.sector = src.sector;
            dst.index = src.index;
            dst.state = (src.state <= 2u) ? src.state : 0u;
            dst.arm_progress = DequantizeUnorm8(src.arm_q);
            dst.fuse_timer = static_cast<float>(src.fuse_q) * 0.01f;
            dst.defuse_progress = DequantizeUnorm8(src.defuse_q);
            CopyFixedCStr(dst.label, sizeof(dst.label), src.label);
        }
    }
}

inline bool ValidatePacketHeader(const uint8_t* buf, size_t len, PacketHeader& out_hdr) {
    if (!buf || len < sizeof(PacketHeader)) return false;
    std::memcpy(&out_hdr, buf, sizeof(PacketHeader));
    if (out_hdr.magic != kProtocolMagic) return false;
    if (out_hdr.version != kProtocolVersion) return false;
    if (sizeof(PacketHeader) + static_cast<size_t>(out_hdr.payload_size) > len) return false;
    return true;
}

} // namespace turncoat::net

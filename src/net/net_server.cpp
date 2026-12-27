#include "../core/tc_rose.h"
#include "../core/engine_interfaces.h"
#include "net_tc_events.h"
#include "net_tc_letters.h"
#include "net_tc_looks.h"
#include "net_tc_wheels.h"
#include "net_protocol.h"
#include "net_socket.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace turncoat::net {

namespace {

constexpr uint16_t kMaxClients = 72;  // 64 of them can play, the others wait for a place
constexpr uint16_t kMostHumans = 64;  // what a list of servers says
constexpr uint64_t kClientTimeoutUs = 15'000'000ULL; // 15 seconds
constexpr uint64_t kQuietUs = 250'000ULL;            // without an input for that long, a player stands still
constexpr uint32_t kSoldierChunksPerTick = 20;     // ~26 KB/tick -> 4,000 soldiers in ~2.5 ticks (30 Hz @ 60 Hz tick)
constexpr uint8_t kPieceNewsRepeats = 4;           // Broken pieces are sent this many ticks in a row
constexpr uint32_t kInitialBurstChunks = 50;       // Instant full-world 4,000-soldier fill right after connect (50 * 80 = 4,000)

// TC maps: shots of others are in RenderFrameData::shots as well, and those go out with PKT_TC_EVENTS
bool ToldAsAShot(const AudioEvent& e) {
    if (e.is_player) return false;
    switch (e.type) {
    case SoundEventType::RifleShot:
    case SoundEventType::MgShot:
    case SoundEventType::SniperShot:
    case SoundEventType::BulletWhiz: return true;
    case SoundEventType::RocketLaunch: return e.sound_name != "sam_launch" && e.sound_name != "tank_cannon";
    default: return false;
    }
}

// Matches with several people: what one of them does sounds for those around them as well. Their shots come with PKT_TC_EVENTS,
// the rest here; whatever is not in this list is in their own ears only.
bool OthersHear(const AudioEvent& e) {
    switch (e.type) {
    case SoundEventType::Explosion:
    case SoundEventType::GrenadeThrow:
    case SoundEventType::BodyFallThud: return true;
    case SoundEventType::CustomSound: break;
    default: return false;
    }
    constexpr std::string_view kHeard[] = {
        "reload", "knife_slash", "knife_hit", "gadget_plant", "c4_plant", "at_mine_plant", "claymore_plant", "bag_drop", "c4_detonator",
        "defib_zap", "repair_torch", "soflam_lock", "mortar_fire",
    };
    return std::any_of(std::begin(kHeard), std::end(kHeard), [&](std::string_view k) { return std::string_view(e.sound_name).substr(0u, k.size()) == k; });
}

struct PackedSound {
    uint32_t seq = 0;
    uint16_t size = 0;
    uint8_t bytes[kMaxNetSoundBytes];
};

// Sounds of the previous tick followed by those of the current one
struct SoundsOut {
    std::vector<PackedSound> list;
    size_t first_new = 0;
    uint32_t next_seq = 1;
};

struct ConnectedClient {
    uint16_t client_id = 0;
    sockaddr_in addr{};
    std::string player_name, clan;
    uint64_t last_heard_us = 0;
    uint64_t last_input_us = 0; // on the server's clock

    uint32_t last_input_seq = 0;
    uint32_t seen_tick = 0; // PktClientInput::seen_tick
    uint32_t taken_seq = 0u; // the input the match goes on with ...
    float taken_s = 0.0f;    // ... and for how long already
    uint64_t last_input_ts_us = 0;
    bool has_input = false;
    bool has_pos_hint = false;
    Vec3 pos_hint{};
    float yaw_hint = 0.0f;
    float pitch_hint = 0.0f;

    // Continuous + accumulated edge input between server ticks
    PlayerInputState live_input{};
    float accum_mouse_dx = 0.0f;
    float accum_mouse_dy = 0.0f;
    bool pending_reload = false;
    bool pending_interact_e = false;
    bool pending_freecam = false;
    bool pending_minimap = false;
    bool pending_respawn = false;
    bool pending_heal = false;
    bool pending_grenade_g = false;
    bool pending_melee = false;
    bool pending_fire = false, pending_jump = false; // pressed and let go again within one tick
    bool pending_veh_cam_c = false;
    bool pending_call_arty_b = false;
    bool pending_call_uav_u = false;
    bool pending_deploy_flares_x = false;
    bool pending_toggle_ordnance_v = false;
    bool pending_toggle_prone_z = false;
    bool pending_use_gadget_1 = false;
    bool pending_use_gadget_2 = false;
    bool pending_detonate_c4 = false;
    bool pending_toggle_laser = false;
    bool pending_toggle_flir_n = false;
    int32_t pending_weapon_slot = 0;
    int32_t pending_equip_slot = 0;
    int8_t  pending_scroll_slot_delta = 0;
    int32_t pending_seat_select = 0;
    int32_t pending_vehicle_cam_select = -1;
    int32_t pending_bot_delta = 0;

    uint8_t team = 1, squad = 0xFF; // squad: 0 = in none, 0xFF = there are none to choose from
    bool team_assigned = false;
    uint32_t last_deploy_seq = 0;
    uint32_t soldier_chunk_cursor = 0;
    uint32_t initial_burst_ticks = 4;
    uint32_t snapshots_sent = 0;
    uint32_t last_static_damage_count = UINT32_MAX;
    uint64_t last_static_damage_sig = 0ULL;
    uint32_t piece_cursor = 0;

    // TC maps
    HudPartsOut hud_out;
    bool plays = false;           // as of the last snapshot
    uint32_t marks_cursor = 0;
    uint32_t deployed = 0;        // PktDeployReq::deploy_seq that has come true
    uint8_t last_ask = 0;
    PlayerInputState asked{};     // only what they asked for once, until the next tick takes it
    uint8_t denied = 0;           // counts on with every TcMatchHud::spot_denied
    bool own_streams = false;     // what follows is in use: several people play
    SoundsOut sounds;
    TcEventsOut events;
    uint32_t nonce = 0u;          // PktConnectReq::client_nonce of this visit
    uint64_t gadgets_look = 0u;   // of what has been told last
    uint8_t gadgets_again = 0u;   // how often still
    std::vector<TcDeed> deeds;   // not in a letter yet
    LettersOut letters;
    uint8_t rank = 0u;
};

// Whatever comes over the network may be anything
inline float Tame(float v, float most) { return std::isfinite(v) ? clamp_val(v, -most, most) : 0.0f; }

struct DistIdx {
    float dist_sq;
    uint32_t idx;
};

} // namespace

struct NetServer::Impl {
    LooksOut looks;
    uint32_t shown_tick = 0u; // of the last snapshot
    detail::UdpSocket game_sock;
    detail::UdpSocket discover_sock;
    bool running = false;

    MatchConfig config{};
    int32_t live_t1_tickets = 2000;
    int32_t live_t2_tickets = 2000;
    uint32_t live_bot_count = 4000;

    uint16_t next_client_id = 1;
    std::vector<ConnectedClient> clients;
    bool everybody_plays = false; // on a TC map

    // Reusable serialization buffers (zero per-frame heap churn)
    std::vector<NetSoldier16> packed_soldiers;
    std::vector<uint32_t> left_at;       // by place: the tick from which on nobody is there; where several people play
    std::vector<uint16_t> due;
    std::vector<DistIdx> aimed_at;
    std::vector<NetVehicle24> packed_vehicles;
    std::vector<NetStaticDamage12> packed_static_damage;

    // Broken objects of a TC map, in the order of the simulation
    struct PieceNews { uint32_t index; uint8_t times; };
    std::vector<NetPieceMask12> piece_masks;
    std::vector<PieceNews> piece_news; // changed lately, still to be sent
    uint32_t piece_epoch = 1;
    uint32_t piece_round = 0;
    uint32_t piece_version = 0;
    uint8_t piece_mode_bit = 0;

    std::vector<DistIdx> fx_rank;
    std::vector<NetTracer20> packed_tracers;
    std::vector<NetParticle16> packed_particles;

    // For everybody the same as long as the match has one player
    SoundsOut sounds;
    TcEventsOut events;
    uint32_t lines_said = 0u; // of what the server has to say to everybody
    std::vector<NetSaid> said;                  // by the clients, for TakeSaid
    std::vector<std::pair<float, uint32_t>> sound_rank;

    // Through whose eyes a client sees the match
    struct Eyes {
        const RenderFrameData* own = nullptr; // the whole frame, or what BuildPersonFrame has made of it
        uint32_t who = 0xFFFFFFFFu;           // a person's number in a match with several of them
        uint8_t team = 0u;
        bool plays = false, away = false;
    };
    // What is made of one pair of eyes, once for all clients who look through them
    struct SeenNow {
        const RenderFrameData* of = nullptr;
        PktWorldHeaderFixed world{};
        PktTacticalState tactical{};
        PktRushState rush{};
        std::vector<NetDeployedGadget32> gadgets;
        uint64_t gadgets_look = 0u;
        // TC maps. The HUD's parts are packed when somebody needs them: [0] for who plays, [1] for those who look on
        struct HudNow { bool made = false; std::vector<uint8_t> bytes; uint64_t look = 0u; };
        std::array<std::array<HudNow, kHudParts>, 2> hud;
        std::vector<uint8_t> marks; // RenderFrameData::soldier_iff_flags by the soldiers' numbers
    } seen;

    void SendBytes(const ConnectedClient& client, PacketType type, uint8_t flags, const uint8_t* bytes, size_t n) {
        if (sizeof(PacketHeader) + n > kMaxPacketBytes) return;
        uint8_t pkt[kMaxPacketBytes];
        PacketHeader hdr{};
        hdr.magic = kProtocolMagic;
        hdr.version = kProtocolVersion;
        hdr.type = static_cast<uint8_t>(type);
        hdr.flags = flags;
        hdr.client_id = client.client_id;
        hdr.payload_size = static_cast<uint16_t>(n);
        std::memcpy(pkt, &hdr, sizeof(hdr));
        std::memcpy(pkt + sizeof(hdr), bytes, n);
        game_sock.SendTo(client.addr, pkt, sizeof(hdr) + n);
    }

    // What a TC map's HUD shows. Who only looks on gets a shorter one, and sees through the eyes of the one who plays.
    void SendTcHud(ConnectedClient& client, const Eyes& eyes, uint32_t tick, bool now) {
        const RenderFrameData& frame = *eyes.own;
        const bool plays = eyes.plays;
        const bool all_anew = client.plays != plays;
        client.plays = plays;
        if (all_anew) client.hud_out.AllAnew();
        const size_t whose = plays ? 0u : 1u;
        PlayerHudState shorter;
        bool has_shorter = false;
        const auto hud = [&]() -> const PlayerHudState& {
            if (plays) return frame.hud;
            if (!has_shorter) shorter = HudForWatchers(frame.hud);
            has_shorter = true;
            return shorter;
        };
        if (now || plays || client.snapshots_sent % 2u == 0u) {
            NetOwnHead head;
            head.tick = tick;
            head.time_sec = frame.time_sec;
            head.input_seq = client.taken_seq;
            head.input_s = client.taken_s;
            head.deployed = client.deployed;
            head.denied = client.denied;
            head.away = eyes.away;
            head.who = eyes.who < kMaxSoldiers ? static_cast<int32_t>(eyes.who) : -1;
            head.body = frame.own_body;
            head.body.cockpit = head.body.rides && frame.active_cockpit_mesh_id >= 0;
            head.hands = frame.own_hands;
            head.view.there = true;
            head.view.pos = frame.camera_pos;
            head.view.fwd = frame.camera_fwd;
            head.view.up = frame.camera_up;
            head.view.fov_deg = frame.camera_fov_deg;
            head.view.near_m = frame.near_plane;
            head.view.exposure_area = frame.exposure_area;
            const std::vector<uint8_t> bytes = WriteOwnState(head, hud());
            SendBytes(client, PacketType::PKT_OWN_STATE, plays ? kHeaderYouPlay : uint8_t{ 0u }, bytes.data(), bytes.size());
        }
        if (now || client.snapshots_sent % 6u == 1u) {
            for (size_t k = 0u; k < kHudParts; ++k) {
                const HudPart part = static_cast<HudPart>(k);
                SeenNow::HudNow& h = seen.hud[whose][k];
                if (!h.made) {
                    h.look = LookOf(WriteHudPart(part, hud(), true));
                    h.bytes = WriteHudPart(part, hud(), false);
                    h.made = true;
                }
                if (h.bytes.empty() || h.bytes.size() > kHudPacketBytes * kMaxHudPackets || !client.hud_out.Due(part, h.look, tick)) continue;
                PktHudPartHeader ph{};
                ph.number = client.hud_out.Number(part);
                ph.kind = static_cast<uint8_t>(k);
                ph.packets = static_cast<uint8_t>((h.bytes.size() + kHudPacketBytes - 1u) / kHudPacketBytes);
                ph.bytes = static_cast<uint16_t>(h.bytes.size());
                uint8_t payload[sizeof(ph) + kHudPacketBytes];
                for (; ph.packet < ph.packets; ++ph.packet) {
                    const size_t from = ph.packet * kHudPacketBytes, len = std::min<size_t>(kHudPacketBytes, h.bytes.size() - from);
                    std::memcpy(payload, &ph, sizeof(ph));
                    std::memcpy(payload + sizeof(ph), h.bytes.data() + from, len);
                    SendBytes(client, PacketType::PKT_HUD_PART, 0u, payload, sizeof(ph) + len);
                }
            }
        }
        if (!seen.marks.empty() && (now || client.snapshots_sent % 4u == 3u)) {
            if (client.marks_cursor >= seen.marks.size()) client.marks_cursor = 0u;
            const std::vector<uint8_t> bytes = WritePeopleMarks(seen.marks, client.marks_cursor, tick);
            SendBytes(client, PacketType::PKT_PEOPLE_MARKS, 0u, bytes.data(), bytes.size());
            client.marks_cursor += kMaxMarksPerPacket;
        }
    }

    // What counts for the career and the Battlelog they keep at home: what has come together, ten times a second
    void SendLetters(ConnectedClient& client, const NetPerson* person, uint64_t now_us) {
        if (person != nullptr) {
            if (person->deeds != nullptr) client.deeds.insert(client.deeds.end(), person->deeds->begin(), person->deeds->end());
            if (!client.deeds.empty() && (person->report != nullptr || client.deeds.size() >= kDeedsPerLetter || client.snapshots_sent % 6u == 2u)) {
                for (size_t from = 0u; from < client.deeds.size(); from += kDeedsPerLetter) {
                    client.letters.Put(WriteDeeds(client.deeds.data() + from, std::min<size_t>(kDeedsPerLetter, client.deeds.size() - from)));
                }
                client.deeds.clear();
            }
            if (person->report != nullptr) for (Letter& l : WriteReport(*person->report)) client.letters.Put(std::move(l));
        }
        client.letters.Send(now_us, [&](const uint8_t* bytes, size_t n) { SendBytes(client, PacketType::PKT_LETTER, 0u, bytes, n); });
    }

    void NotePieceMasks(const RenderFrameData& frame) {
        const std::vector<PieceMaskState>& list = frame.piece_masks;
        if (frame.piece_mask_version == piece_version && frame.piece_mode_bit == piece_mode_bit && frame.round == piece_round && list.size() == piece_masks.size()) return;
        bool anew = frame.piece_mode_bit != piece_mode_bit || frame.round != piece_round || list.size() < piece_masks.size();
        for (size_t i = 0; i < piece_masks.size() && !anew; ++i) anew = list[i].placement_idx != piece_masks[i].placement;
        if (anew) {
            ++piece_epoch;
            piece_masks.clear();
            piece_news.clear();
        }
        piece_version = frame.piece_mask_version;
        piece_mode_bit = frame.piece_mode_bit;
        piece_round = frame.round;
        for (size_t i = 0; i < list.size(); ++i) {
            if (i < piece_masks.size()) {
                if (piece_masks[i].hidden == list[i].hidden && piece_masks[i].part == list[i].part && piece_masks[i].state == list[i].state) continue;
            } else {
                piece_masks.emplace_back();
            }
            piece_masks[i] = {static_cast<uint16_t>(list[i].placement_idx), list[i].part, list[i].state, list[i].hidden};
            piece_news.push_back({static_cast<uint32_t>(i), kPieceNewsRepeats});
        }
    }

    // `index(k)` is the k-th of `n` entries to send
    template <typename Fn>
    void SendPieceMasks(const ConnectedClient& client, uint32_t server_tick, uint32_t n, Fn&& index) {
        uint8_t pkt[kMaxPacketBytes];
        for (uint32_t off = 0; off == 0u || off < n; off += kMaxPieceMasksPerChunk) {
            const uint32_t cnt = std::min<uint32_t>(kMaxPieceMasksPerChunk, n - off);
            PacketHeader hdr{};
            hdr.magic = kProtocolMagic;
            hdr.version = kProtocolVersion;
            hdr.type = static_cast<uint8_t>(PacketType::PKT_PIECE_MASK_CHUNK);
            hdr.client_id = client.client_id;
            hdr.payload_size = static_cast<uint16_t>(sizeof(PktPieceMaskChunkHeader) + cnt * sizeof(NetPieceMask12));

            PktPieceMaskChunkHeader ph{};
            ph.server_tick = server_tick;
            ph.epoch = piece_epoch;
            ph.count = static_cast<uint16_t>(cnt);
            ph.mode_bit = piece_mode_bit;

            std::memcpy(pkt, &hdr, sizeof(hdr));
            std::memcpy(pkt + sizeof(hdr), &ph, sizeof(ph));
            for (uint32_t k = 0; k < cnt; ++k) {
                std::memcpy(pkt + sizeof(hdr) + sizeof(ph) + k * sizeof(NetPieceMask12), &piece_masks[index(off + k)], sizeof(NetPieceMask12));
            }
            game_sock.SendTo(client.addr, pkt, sizeof(hdr) + hdr.payload_size);
        }
    }

    void SendLevelMoves(const ConnectedClient& client, uint32_t server_tick, const std::vector<float>& times, const std::vector<PowerState>& power) {
        PktLevelMovesHeader mh{};
        mh.server_tick = server_tick;
        mh.count = static_cast<uint16_t>(std::min<size_t>(kMaxLevelSequences, times.size()));
        for (size_t s = 0u; s < std::min<size_t>(16u, power.size()); ++s) if (power[s].off) mh.dark |= static_cast<uint16_t>(1u << s);
        PacketHeader hdr{};
        hdr.magic = kProtocolMagic;
        hdr.version = kProtocolVersion;
        hdr.type = static_cast<uint8_t>(PacketType::PKT_LEVEL_MOVES);
        hdr.client_id = client.client_id;
        hdr.payload_size = static_cast<uint16_t>(sizeof(mh) + mh.count * sizeof(float));
        uint8_t pkt[kMaxPacketBytes];
        std::memcpy(pkt, &hdr, sizeof(hdr));
        std::memcpy(pkt + sizeof(hdr), &mh, sizeof(mh));
        std::memcpy(pkt + sizeof(hdr) + sizeof(mh), times.data(), mh.count * sizeof(float));
        game_sock.SendTo(client.addr, pkt, sizeof(hdr) + hdr.payload_size);
    }

    ConnectedClient* FindClientByAddr(const sockaddr_in& addr) {
        for (auto& c : clients) {
            if (detail::SockAddrEqual(c.addr, addr)) return &c;
        }
        return nullptr;
    }

    // Another version of the game: it is told so in its own version, or it would only wait and wonder
    bool RefuseOtherVersion(const sockaddr_in& from, const uint8_t* buf, size_t len) {
        PacketHeader hdr{};
        PktConnectReq req{};
        if (len < sizeof(hdr) + sizeof(req)) return false;
        std::memcpy(&hdr, buf, sizeof(hdr));
        std::memcpy(&req, buf + sizeof(hdr), sizeof(req));
        if (hdr.magic != kProtocolMagic || hdr.version == kProtocolVersion || hdr.type != static_cast<uint8_t>(PacketType::PKT_CONNECT_REQ)) return false;
        PktConnectAck ack{};
        ack.echo_timestamp_us = req.client_timestamp_us;
        ack.client_nonce = req.client_nonce;
        ack.max_humans = kMostHumans;
        CopyFixedStr(ack.server_name, sizeof(ack.server_name), config.server_name);
        CopyFixedCStr(ack.reject_reason, sizeof(ack.reject_reason), "Other version of the game");
        hdr.client_id = 0;
        hdr.flags = 0;
        hdr.payload_size = static_cast<uint16_t>(sizeof(ack));
        uint8_t pkt[sizeof(hdr) + sizeof(ack)];
        std::memcpy(pkt, &hdr, sizeof(hdr));
        pkt[6] = static_cast<uint8_t>(PacketType::PKT_CONNECT_ACK);
        std::memcpy(pkt + sizeof(hdr), &ack, sizeof(ack));
        game_sock.SendTo(from, pkt, sizeof(pkt));
        return true;
    }

    void SendDiscoverReply(const detail::UdpSocket& reply_sock, const sockaddr_in& to, const PktDiscoverReq& req) {
        PktDiscoverResp resp{};
        resp.echo_timestamp_us = req.client_timestamp_us;
        resp.nonce = req.nonce;
        resp.game_port = game_sock.BoundPort();
        resp.mode = static_cast<uint8_t>(config.mode);
        resp.weather = static_cast<uint8_t>(config.weather);
        resp.bot_count = live_bot_count;
        resp.human_count = static_cast<uint16_t>(clients.size());
        resp.max_humans = kMostHumans;
        resp.t1_tickets = live_t1_tickets;
        resp.t2_tickets = live_t2_tickets;
        CopyFixedStr(resp.server_name, sizeof(resp.server_name), config.server_name);
        CopyFixedStr(resp.mod_name, sizeof(resp.mod_name), config.mod_name);
        CopyFixedStr(resp.map_name, sizeof(resp.map_name), config.map_name);
        resp.rule_count = static_cast<uint16_t>(kTcRules);
        std::copy(config.tc_server.v.begin(), config.tc_server.v.end(), resp.rules);

        detail::SendTypedPacket(reply_sock, to, PacketType::PKT_DISCOVER_RESP, 0, resp);
    }

    // What is being played here
    PktConnectAck Answer(uint64_t client_timestamp_us, uint32_t client_nonce) const {
        PktConnectAck ack{};
        ack.echo_timestamp_us = client_timestamp_us;
        ack.client_nonce = client_nonce;
        ack.mode = static_cast<uint8_t>(config.mode);
        ack.weather = static_cast<uint8_t>(config.weather);
        ack.bot_count = live_bot_count;
        ack.team1_ratio_pct = config.team1_ratio_pct;
        ack.tc_rules = config.tc_rules ? 1u : 0u;
        ack.server_tick_hz = 60;
        ack.max_humans = kMostHumans;
        CopyFixedStr(ack.server_name, sizeof(ack.server_name), config.server_name);
        CopyFixedStr(ack.mod_name, sizeof(ack.mod_name), config.mod_name);
        CopyFixedStr(ack.map_name, sizeof(ack.map_name), config.map_name);
        return ack;
    }

    void HandleConnectReq(const sockaddr_in& from, const PktConnectReq& req, uint64_t now_us) {
        PktConnectAck ack = Answer(req.client_timestamp_us, req.client_nonce);
        ConnectedClient* existing = FindClientByAddr(from);
        if (existing) {
            existing->last_heard_us = now_us;
            existing->initial_burst_ticks = 4;
            if (existing->nonce != req.client_nonce) { // they have come anew, and count from the beginning
                existing->nonce = req.client_nonce;
                existing->has_input = false;
                existing->letters = {};
            }
            ack.assigned_client_id = existing->client_id;
            ack.accepted = 1;
            detail::SendTypedPacket(game_sock, from, PacketType::PKT_CONNECT_ACK, existing->client_id, ack);
            return;
        }

        if (clients.size() >= kMaxClients) {
            ack.assigned_client_id = 0;
            ack.accepted = 0;
            CopyFixedCStr(ack.reject_reason, sizeof(ack.reject_reason), "Server full");
            detail::SendTypedPacket(game_sock, from, PacketType::PKT_CONNECT_ACK, 0, ack);
            return;
        }

        ConnectedClient c{};
        c.client_id = next_client_id++;
        c.nonce = req.client_nonce;
        if (next_client_id == 0) next_client_id = 1;
        c.addr = from;
        c.player_name = ReadFixedStr(req.player_name, sizeof(req.player_name));
        c.clan = TcClanOf(c.player_name);
        c.player_name = TcPlayerName(c.player_name);
        c.last_heard_us = now_us;
        c.initial_burst_ticks = 4;
        clients.push_back(c);

        ack.assigned_client_id = c.client_id;
        ack.accepted = 1;
        detail::SendTypedPacket(game_sock, from, PacketType::PKT_CONNECT_ACK, c.client_id, ack);
    }

    void ProcessPacket(
        const detail::UdpSocket& recv_sock,
        const sockaddr_in& from,
        const uint8_t* buf,
        size_t len,
        uint64_t now_us,
        std::vector<ClientDeployEvent>* out_deploys)
    {
        PacketHeader hdr{};
        if (!ValidatePacketHeader(buf, len, hdr)) {
            RefuseOtherVersion(from, buf, len);
            return;
        }

        const uint8_t* payload = buf + sizeof(PacketHeader);
        const size_t plen = hdr.payload_size;
        const auto type = static_cast<PacketType>(hdr.type);

        switch (type) {
            case PacketType::PKT_DISCOVER_REQ: {
                if (plen >= sizeof(PktDiscoverReq)) {
                    PktDiscoverReq req{};
                    std::memcpy(&req, payload, sizeof(req));
                    SendDiscoverReply(recv_sock, from, req);
                }
                break;
            }

            case PacketType::PKT_CONNECT_REQ: {
                if (plen >= sizeof(PktConnectReq)) {
                    PktConnectReq req{};
                    std::memcpy(&req, payload, sizeof(req));
                    HandleConnectReq(from, req, now_us);
                }
                break;
            }

            case PacketType::PKT_DEPLOY_REQ: {
                if (plen >= sizeof(PktDeployReq)) {
                    ConnectedClient* c = FindClientByAddr(from);
                    if (c) {
                        c->last_heard_us = now_us;
                        PktDeployReq req{};
                        std::memcpy(&req, payload, sizeof(req));
                        // On a TC map it comes again until it can be done (see Deployed)
                        const bool tc = plen >= sizeof(PktDeployTc) && PlaysTcRules(config);
                        const bool waits = tc && out_deploys && std::any_of(out_deploys->begin(), out_deploys->end(), [&](const ClientDeployEvent& e) {
                            return e.client_id == c->client_id;
                        });
                        if (tc ? req.deploy_seq != c->deployed && !waits : req.deploy_seq != c->last_deploy_seq || req.deploy_seq == 0) {
                            c->last_deploy_seq = req.deploy_seq;
                            c->team = static_cast<uint8_t>(1u + SideIndex(req.team));
                            c->team_assigned = true;
                            if (out_deploys && (!PlaysTcRules(config) || everybody_plays || c == clients.data())) { // else the others have no soldier on a TC map
                                ClientDeployEvent ev{};
                                ev.client_id = c->client_id;
                                ev.seq = req.deploy_seq;
                                ev.request.team = c->team;
                                ev.request.kit = static_cast<KitId>(std::min<uint8_t>(req.kit, static_cast<uint8_t>(KitId::Count) - 1));
                                ev.request.cp_index = req.cp_index;
                                ev.request.loadout.for_kit(ev.request.kit) = DefaultKitLoadout(ev.request.kit);
                                ev.request.soldier_camo = static_cast<uint8_t>(ClampSoldierCamo(req.soldier_camo));
                                ev.request.loadout.for_kit(ev.request.kit).soldier_camo =
                                    ClampSoldierCamo(req.soldier_camo);
                                PrimaryWeaponId clamped_pw = ClampPrimaryWeaponId(static_cast<uint32_t>(req.primary_weapon_id));
                                if (static_cast<uint8_t>(clamped_pw) >= 21u && !IsPrimaryWeaponValidForKit(ev.request.kit, clamped_pw)) {
                                    clamped_pw = PrimaryWeaponId::KitDefault;
                                }
                                ev.request.primary_weapon_id = static_cast<uint8_t>(clamped_pw);
                                ev.request.loadout.for_kit(ev.request.kit).primary_weapon_id =
                                    static_cast<uint16_t>(clamped_pw);
                                if (req.reserved > 0u && req.reserved < static_cast<uint8_t>(KitGadgetId::Count)) {
                                    const KitGadgetId g3 = static_cast<KitGadgetId>(req.reserved);
                                    if (g3 != KitGadgetId::M9Sidearm && IsGadgetValidForKit(ev.request.kit, g3)) {
                                        ev.request.loadout.for_kit(ev.request.kit).gadget3 = g3;
                                    }
                                }
                                if (plen >= sizeof(PktDeployTc)) {
                                    // A TC map: the simulation checks these against the gun and the class
                                    PktDeployTc full{};
                                    std::memcpy(&full, payload, sizeof(full));
                                    KitLoadoutSelection& sel = ev.request.loadout.tc_kits[static_cast<size_t>(ev.request.kit)];
                                    sel.primary_weapon_id = static_cast<uint16_t>(clamped_pw);
                                    sel.soldier_camo = ClampSoldierCamo(req.soldier_camo);
                                    if (full.optic < kOpticSlots) sel.optic = static_cast<OpticAttachment>(full.optic);
                                    if (full.barrel < kBarrelSlots) sel.barrel = static_cast<BarrelAttachment>(full.barrel);
                                    if (full.underbarrel < kUnderbarrelSlots) sel.underbarrel = static_cast<UnderbarrelAttachment>(full.underbarrel);
                                    if (full.gadget1 < static_cast<uint8_t>(KitGadgetId::Count)) sel.gadget1 = static_cast<KitGadgetId>(full.gadget1);
                                    if (full.gadget2 < static_cast<uint8_t>(KitGadgetId::Count)) sel.gadget2 = static_cast<KitGadgetId>(full.gadget2);
                                    sel.sidearm_id = full.sidearm;
                                    sel.specialization = full.specialization;
                                    if (full.gun_camo <= kTcGunCamos) sel.gun_camo = full.gun_camo;
                                    sel.bolt = static_cast<uint8_t>(full.bolts & 15u), sel.bolts = static_cast<uint8_t>(full.bolts >> 4u);
                                    if (full.knife < kTcKnives) sel.knife = full.knife;
                                    ev.request.loadout.SetTcRules(true);
                                    ev.request.spy = full.spy == 1u;
                                    const bool mate = full.spawn_kind == static_cast<uint8_t>(TcSpawnKind::SquadMate);
                                    if (full.spawn_kind <= static_cast<uint8_t>(TcSpawnKind::Vehicle) && full.spawn_ref >= -1 &&
                                        (!mate || static_cast<int64_t>(full.spawn_ref) < static_cast<int64_t>(everybody_plays ? kMaxSoldiers : live_bot_count))) {
                                        ev.request.spawn_kind = full.spawn_kind;
                                        ev.request.spawn_ref = full.spawn_ref;
                                    }
                                }
                                out_deploys->push_back(ev);
                            }
                        }
                    }
                }
                break;
            }

            case PacketType::PKT_CLIENT_INPUT: {
                if (plen >= sizeof(PktClientInput)) {
                    ConnectedClient* c = FindClientByAddr(from);
                    if (c) {
                        c->last_heard_us = now_us;
                        PktClientInput pkt{};
                        std::memcpy(&pkt, payload, sizeof(pkt));
                        // Ignore stale out-of-order input packets (wrap-safe signed diff)
                        if (c->has_input && static_cast<int32_t>(pkt.input_seq - c->last_input_seq) <= 0) {
                            break;
                        }
                        c->has_input = true;
                        c->last_input_us = now_us;
                        c->last_input_seq = pkt.input_seq;
                        c->seen_tick = pkt.seen_tick;
                        c->letters.Arrived(pkt.letters);
                        c->rank = std::min<uint8_t>(pkt.rank, kMostRank);
                        c->last_input_ts_us = pkt.client_timestamp_us;

                        c->live_input.move_forward = Tame(pkt.move_forward, 1.0f);
                        c->live_input.move_right = Tame(pkt.move_right, 1.0f);
                        c->accum_mouse_dx = Tame(c->accum_mouse_dx + Tame(pkt.mouse_dx, 1.0e5f), 1.0e5f);
                        c->accum_mouse_dy = Tame(c->accum_mouse_dy + Tame(pkt.mouse_dy, 1.0e5f), 1.0e5f);
                        c->live_input.collective = Tame(pkt.collective, 1.0f);
                        c->live_input.joy_active = (pkt.stick_flags & 1u) != 0u;
                        c->live_input.joy_throttle_valid = (pkt.stick_flags & 2u) != 0u;
                        const auto stick = [&pkt](size_t k) { return std::max(-1.0f, static_cast<float>(pkt.stick[k]) / 127.0f); };
                        c->live_input.joy_roll = stick(0u);
                        c->live_input.joy_pitch = stick(1u);
                        c->live_input.joy_yaw = stick(2u);
                        c->live_input.joy_throttle = std::max(0.0f, stick(3u));
                        c->live_input.joy_hat_yaw = stick(4u);
                        c->live_input.joy_hat_pitch = stick(5u);
                        c->live_input.aspect_ratio = (pkt.aspect_ratio > 0.2f && pkt.aspect_ratio < 5.0f) ? pkt.aspect_ratio : (16.0f / 9.0f);
                        c->live_input.field_of_view = (pkt.flags >> 8u) != 0u ? static_cast<uint8_t>(pkt.flags >> 8u) : kFovUsual;
                        c->live_input.mouse_sens = (pkt.mouse_sens > 0.0001f && pkt.mouse_sens < 0.1f) ? pkt.mouse_sens : 0.0022f;

                        const uint32_t b = pkt.buttons;
                        c->live_input.fire = (b & kBtnFire) != 0;
                        c->live_input.alt_fire = (b & kBtnAltFire) != 0;
                        c->live_input.sprint = (b & kBtnSprint) != 0;
                        c->live_input.turbo_shift = (b & kBtnTurboShift) != 0;
                        c->live_input.jump = (b & kBtnJump) != 0;
                        c->live_input.crouch = (b & kBtnCrouch) != 0;
                        c->live_input.scoreboard_held = (b & kBtnScoreboardHeld) != 0;
                        c->live_input.interact_held = (b & kBtnInteractHeld) != 0;
                        c->live_input.reload_held = (b & kBtnReloadHeld) != 0;
                        c->live_input.melee_held = (b & kBtnMeleeHeld) != 0;
                        c->live_input.grenade_held = (b & kBtnGrenadeHeld) != 0;
                        c->live_input.spot_held = (b & kBtnSpotHeld) != 0;

                        if (b & kBtnReload)        c->pending_reload = true;
                        if (b & kBtnInteractE)     c->pending_interact_e = true;
                        if (b & kBtnToggleFreecam) c->pending_freecam = true;
                        if (b & kBtnToggleMinimap) c->pending_minimap = true;
                        if (b & kBtnRespawnKey)      c->pending_respawn = true;
                        if (b & kBtnUseMedkit)       c->pending_heal = true;
                        if (b & kBtnThrowGrenadeG)   c->pending_grenade_g = true;
                        if (b & kBtnMelee)           c->pending_melee = true;
                        if (b & kBtnFire)            c->pending_fire = true;
                        if (b & kBtnJump)            c->pending_jump = true;
                        if (b & kBtnToggleVehCamC)   c->pending_veh_cam_c = true;
                        if (b & kBtnCallArtyB)       c->pending_call_arty_b = true;
                        if (b & kBtnCallUavU)        c->pending_call_uav_u = true;
                        if (b & kBtnDeployFlaresX)   c->pending_deploy_flares_x = true;
                        if (b & kBtnToggleOrdnanceV) c->pending_toggle_ordnance_v = true;
                        if (b & kBtnToggleProneZ)    c->pending_toggle_prone_z = true;
                        if (b & kBtnUseGadget1)      c->pending_use_gadget_1 = true;
                        if (b & kBtnUseGadget2)      c->pending_use_gadget_2 = true;
                        if (b & kBtnDetonateC4)      c->pending_detonate_c4 = true;
                        if (b & kBtnToggleLaser)     c->pending_toggle_laser = true;
                        if (b & kBtnToggleFlirN)     c->pending_toggle_flir_n = true;
                        if (pkt.weapon_slot > 0)     c->pending_weapon_slot = pkt.weapon_slot;
                        if (pkt.equip_slot > 0)      c->pending_equip_slot = clamp_val<int32_t>(pkt.equip_slot, 0, 9);
                        {
                            const int8_t sc_delta = static_cast<int8_t>(pkt.reserved_pad);
                            if (sc_delta != 0) {
                                c->pending_scroll_slot_delta = static_cast<int8_t>(clamp_val<int32_t>(
                                    static_cast<int32_t>(c->pending_scroll_slot_delta) + static_cast<int32_t>(sc_delta),
                                    -127, 127));
                            }
                        }
                        if (pkt.seat_select > 0)     c->pending_seat_select = clamp_val<int32_t>(pkt.seat_select, 0, 8);
                        if (pkt.vehicle_cam_select >= 0) {
                            c->pending_vehicle_cam_select = clamp_val<int32_t>(pkt.vehicle_cam_select, -1, 2);
                        }
                        if (pkt.bot_count_delta_100 != 0) {
                            c->pending_bot_delta += static_cast<int32_t>(pkt.bot_count_delta_100) * 100;
                        }

                        if (pkt.flags & 1u) {
                            c->has_pos_hint = true;
                            c->pos_hint = {Tame(pkt.pos_hint_x, 1.0e5f), Tame(pkt.pos_hint_y, 1.0e5f), Tame(pkt.pos_hint_z, 1.0e5f)};
                            c->yaw_hint = Tame(pkt.yaw, 1.0e3f);
                            c->pitch_hint = Tame(pkt.pitch, 1.0e3f);
                        }

                        c->live_input.tc_side = pkt.side <= kMaxSides ? pkt.side : uint8_t{ 0u };
                        c->live_input.tc_to_spy = pkt.to_spy <= 2u ? pkt.to_spy : uint8_t{ 0u };
                        c->live_input.tc_watch = pkt.watch >= -2 - 64 && pkt.watch < static_cast<int32_t>(kMaxSoldiers) ? pkt.watch : -1; // -2 and below: a flag
                        if (pkt.ask_number != c->last_ask) {
                            c->last_ask = pkt.ask_number;
                            if (pkt.ask_squad_op >= 1u && pkt.ask_squad_op <= 4u) {
                                c->asked.tc_squad_op = pkt.ask_squad_op;
                                c->asked.tc_squad_id = pkt.ask_squad_id;
                            }
                            if (pkt.ask_call >= 1u && pkt.ask_call <= kTcRoseCount) c->asked.tc_call = pkt.ask_call;
                            if (pkt.ask_order >= 1u && pkt.ask_order <= static_cast<uint8_t>(SquadOrderType::FollowMe)) {
                                c->asked.requested_order = static_cast<SquadOrderType>(pkt.ask_order);
                            }
                            if (pkt.ask_give_up == 1u) c->asked.tc_give_up = true;
                        }
                    }
                }
                break;
            }

            case PacketType::PKT_HEARTBEAT: {
                if (plen >= sizeof(PktHeartbeat)) {
                    ConnectedClient* c = FindClientByAddr(from);
                    if (c) {
                        c->last_heard_us = now_us;
                        PktHeartbeat hb{};
                        std::memcpy(&hb, payload, sizeof(hb));
                        if (!hb.is_reply) {
                            hb.is_reply = 1;
                            detail::SendTypedPacket(game_sock, from, PacketType::PKT_HEARTBEAT, c->client_id, hb);
                            // The map may be another one than when they came: with every beat, as one packet alone can get lost
                            PktConnectAck ack = Answer(hb.timestamp_us, c->nonce);
                            ack.assigned_client_id = c->client_id;
                            ack.accepted = 1;
                            detail::SendTypedPacket(game_sock, from, PacketType::PKT_CONNECT_ACK, c->client_id, ack);
                        }
                    }
                }
                break;
            }

            case PacketType::PKT_DISCONNECT: {
                for (size_t i = 0; i < clients.size(); ++i) {
                    if (detail::SockAddrEqual(clients[i].addr, from)) {
                        clients.erase(clients.begin() + static_cast<ptrdiff_t>(i));
                        break;
                    }
                }
                break;
            }

            case PacketType::PKT_CHAT_MSG: {
                if (len < sizeof(PktChatMsg)) break;
                ConnectedClient* c = FindClientByAddr(from);
                if (!c) break;
                c->last_heard_us = now_us;

                PktChatMsg pkt{};
                std::memcpy(&pkt, buf, sizeof(pkt));
                const std::string text = ReadFixedStr(pkt.text, sizeof(pkt.text));
                if (text.empty()) break;

                const uint8_t sender_team = c->team_assigned
                    ? c->team
                    : ((pkt.sender_team == 2) ? 2u : 1u);
                const uint8_t chat_chan = (pkt.team_only <= 2u) ? pkt.team_only : 1u;
                const bool team_filtered = (chat_chan != 0u);

                PktChatMsg out{};
                out.hdr.magic = kProtocolMagic;
                out.hdr.version = kProtocolVersion;
                out.hdr.type = static_cast<uint8_t>(PacketType::PKT_CHAT_MSG);
                out.hdr.flags = 0;
                out.hdr.client_id = c->client_id;
                out.hdr.payload_size = static_cast<uint16_t>(sizeof(PktChatMsg) - sizeof(PacketHeader));
                out.team_only = chat_chan;
                out.sender_team = sender_team;
                out.pad = 0;
                CopyFixedStr(out.sender, sizeof(out.sender), c->player_name);
                CopyFixedStr(out.text, sizeof(out.text), text);
                if (said.size() < 64u) said.push_back({ c->client_id, chat_chan, text });

                for (const auto& dst : clients) {
                    if (team_filtered && dst.client_id != c->client_id && (dst.team != sender_team || (chat_chan == 2u && (c->squad == 0u || dst.squad != c->squad)))) {
                        continue;
                    }
                    game_sock.SendTo(dst.addr, &out, sizeof(out));
                }
                break;
            }

            default:
                break;
        }
    }

    // What a client has pressed since the last time, for one tick: accumulated mouse delta and edge-triggered actions are used up
    static void TakeInput(ConnectedClient& c, float dt_sec, ClientInputPacket& out) {
        out.client_id = c.client_id;
        out.seq = c.last_input_seq;
        out.rank = c.rank;
        c.taken_s = c.taken_seq == c.last_input_seq ? std::min(1.0f, c.taken_s + dt_sec) : dt_sec;
        c.taken_seq = c.last_input_seq;
        out.input = c.live_input;
        out.input.mouse_dx = c.accum_mouse_dx;
        out.input.mouse_dy = c.accum_mouse_dy;
        out.input.reload = c.pending_reload;
        out.input.interact_e = c.pending_interact_e;
        out.input.toggle_freecam_f = c.pending_freecam;
        out.input.toggle_minimap_tab = c.pending_minimap;
        out.input.respawn_key = c.pending_respawn;
        out.input.heal_q = c.pending_heal;
        out.input.throw_grenade_g = c.pending_grenade_g;
        out.input.melee = c.pending_melee;
        out.input.fire |= c.pending_fire;
        out.input.jump |= c.pending_jump;
        out.input.toggle_veh_cam_c = c.pending_veh_cam_c;
        out.input.call_arty_b = c.pending_call_arty_b;
        out.input.call_uav_u = c.pending_call_uav_u;
        out.input.deploy_flares_x = c.pending_deploy_flares_x;
        out.input.toggle_ordnance_v = c.pending_toggle_ordnance_v;
        out.input.toggle_prone_z = c.pending_toggle_prone_z;
        out.input.use_gadget_1 = c.pending_use_gadget_1;
        out.input.use_gadget_2 = c.pending_use_gadget_2;
        out.input.detonate_c4 = c.pending_detonate_c4;
        out.input.toggle_laser = c.pending_toggle_laser;
        out.input.toggle_flir_n = c.pending_toggle_flir_n;
        out.input.weapon_slot = c.pending_weapon_slot;
        out.input.equip_slot = clamp_val<int32_t>(c.pending_equip_slot, 0, 9);
        out.input.scroll_slot_delta = c.pending_scroll_slot_delta;
        out.input.seat_select = c.pending_seat_select;
        out.input.vehicle_cam_select = c.pending_vehicle_cam_select;
        out.input.bot_count_delta = c.pending_bot_delta;
        out.input.tc_squad_op = c.asked.tc_squad_op;
        out.input.tc_squad_id = c.asked.tc_squad_id;
        out.input.tc_call = c.asked.tc_call;
        out.input.requested_order = c.asked.requested_order;
        out.input.tc_give_up = c.asked.tc_give_up;
        out.pos_hint = c.pos_hint;
        out.yaw = c.yaw_hint;
        out.pitch = c.pitch_hint;

        // Consume edge actions & mouse deltas
        c.accum_mouse_dx = 0.0f;
        c.accum_mouse_dy = 0.0f;
        c.pending_reload = false;
        c.pending_interact_e = false;
        c.pending_freecam = false;
        c.pending_minimap = false;
        c.pending_respawn = false;
        c.pending_heal = false;
        c.pending_grenade_g = false;
        c.pending_melee = false;
        c.pending_fire = c.pending_jump = false;
        c.pending_veh_cam_c = false;
        c.pending_call_arty_b = false;
        c.pending_call_uav_u = false;
        c.pending_deploy_flares_x = false;
        c.pending_toggle_ordnance_v = false;
        c.pending_toggle_prone_z = false;
        c.pending_use_gadget_1 = false;
        c.pending_use_gadget_2 = false;
        c.pending_detonate_c4 = false;
        c.pending_toggle_laser = false;
        c.pending_toggle_flir_n = false;
        c.pending_weapon_slot = 0;
        c.pending_equip_slot = 0;
        c.pending_scroll_slot_delta = 0;
        c.pending_seat_select = 0;
        c.pending_vehicle_cam_select = -1;
        c.pending_bot_delta = 0;
        c.asked = {};
    }

    Eyes EyesOf(const ConnectedClient& client, const RenderFrameData& all, bool away, const std::vector<NetPerson>* people) const;
    // `seen` becomes what there is to send of these eyes
    void SeeThrough(const RenderFrameData& all, const Eyes& eyes, const PktWorldHeaderFixed& world, uint32_t server_tick);
    void Broadcast(const RenderFrameData& frame, uint32_t server_tick, bool away, const std::vector<NetPerson>* people);
    void SendPeople(ConnectedClient& client, const RenderFrameData& own, const RenderFrameData& all, uint32_t server_tick, float per_m, bool looks_there, bool everybody);

    // What the server has to say goes to everybody's chat, or to that of a side or a squad
    void SayToAll(const RenderFrameData& frame) {
        uint32_t fresh = frame.server_line_count >= lines_said ? frame.server_line_count - lines_said : frame.server_line_count;
        lines_said = frame.server_line_count;
        fresh = std::min<uint32_t>(fresh, static_cast<uint32_t>(frame.server_lines.size()));
        for (size_t i = frame.server_lines.size() - fresh; i < frame.server_lines.size(); ++i) {
            const ServerLineFor to = i < frame.server_lines_for.size() ? frame.server_lines_for[i] : ServerLineFor{};
            std::string_view text = frame.server_lines[i];
            std::string sender = "SERVER";
            for (const auto& [mark, from] : { std::pair<std::string_view, const char*>{ "[SERVER] ", "SERVER" }, { "[AI] ", "AI" } }) {
                if (text.substr(0u, mark.size()) != mark) continue;
                text.remove_prefix(mark.size());
                sender = from;
                break;
            }
            // "[SQUAD] AI-Kestrel: on my way" goes out as if somebody at a keyboard had written it
            if (const size_t a = text.find("] "), b = text.find(": "); to.team != 0u && a != std::string_view::npos && b != std::string_view::npos && b > a) {
                sender = std::string(text.substr(a + 2u, b - a - 2u));
                text.remove_prefix(b + 2u);
            }
            while (!text.empty()) {
                PktChatMsg out{};
                size_t len = text.size();
                if (len >= sizeof(out.text)) { // on to a second one at the last space that fits
                    len = text.rfind(' ', sizeof(out.text) - 1u);
                    if (len == std::string_view::npos || len == 0u) len = sizeof(out.text) - 1u;
                }
                out.hdr.magic = kProtocolMagic;
                out.hdr.version = kProtocolVersion;
                out.hdr.type = static_cast<uint8_t>(PacketType::PKT_CHAT_MSG);
                out.hdr.payload_size = static_cast<uint16_t>(sizeof(PktChatMsg) - sizeof(PacketHeader));
                out.team_only = static_cast<uint8_t>(to.team == 0u ? 0u : (to.squad != 0u ? 2u : 1u));
                out.sender_team = to.team;
                CopyFixedStr(out.sender, sizeof(out.sender), sender);
                CopyFixedStr(out.text, sizeof(out.text), std::string(text.substr(0u, len)));
                for (const auto& dst : clients) if ((to.team == 0u || dst.team == to.team) && (to.squad == 0u || dst.squad == to.squad)) game_sock.SendTo(dst.addr, &out, sizeof(out));
                text.remove_prefix(len);
                while (!text.empty() && text.front() == ' ') text.remove_prefix(1u);
            }
        }
    }

    // `who`: of several people the one who is to hear them
    void PackSounds(SoundsOut& to, const RenderFrameData& frame, const Vec3& ears, uint32_t who = 0xFFFFFFFFu) {
        to.list.erase(to.list.begin(), to.list.begin() + static_cast<ptrdiff_t>(to.first_new));
        to.first_new = to.list.size();

        const size_t n = frame.audio_events.size();
        const bool several = who != 0xFFFFFFFFu;
        const auto somebody_elses = [&](const AudioEvent& ev) { return several && ev.is_player && ev.owner != who; };
        sound_rank.clear();
        for (size_t i = 0; i < n; ++i) {
            const AudioEvent& ev = frame.audio_events[i];
            const bool theirs = somebody_elses(ev);
            if (theirs ? !OthersHear(ev) : frame.hud.tc.active && ToldAsAShot(ev)) continue;
            const float d = distance(ev.pos, ears);
            const float loud = ((ev.is_player && !theirs) || ev.is_radio) ? 1.0e9f : ev.volume * ev.max_dist / (d + 8.0f);
            sound_rank.push_back({std::isfinite(loud) ? loud : 0.0f, static_cast<uint32_t>(i)});
        }
        if (sound_rank.size() > kMaxSoundsPerTick) {
            // Keep the most audible ones, in the order they happened
            std::nth_element(sound_rank.begin(), sound_rank.begin() + kMaxSoundsPerTick, sound_rank.end(),
                             [](const auto& a, const auto& b) { return a.first > b.first; });
            sound_rank.resize(kMaxSoundsPerTick);
            std::sort(sound_rank.begin(), sound_rank.end(), [](const auto& a, const auto& b) { return a.second < b.second; });
        }
        for (const auto& r : sound_rank) {
            const AudioEvent& ev = frame.audio_events[r.second];
            PackedSound ps;
            if (somebody_elses(ev)) {
                AudioEvent there = ev;
                there.is_player = false;
                ps.size = static_cast<uint16_t>(PackSound(there, ps.bytes));
            } else {
                ps.size = static_cast<uint16_t>(PackSound(ev, ps.bytes));
            }
            if (ps.size == 0) continue;
            ps.seq = to.next_seq++;
            to.list.push_back(ps);
        }
    }

    static PktAudioChunkHeader MakeAudioHeader(const RenderFrameData& frame, uint32_t server_tick) {
        const PlayerHudState& hud = frame.hud;
        auto q = [](float v, float scale, float hi) {
            return static_cast<float>(std::lround(clamp_val(std::isfinite(v) ? v * scale : 0.0f, 0.0f, hi)));
        };
        PktAudioChunkHeader h{};
        h.server_tick = server_tick;
        h.server_ms = static_cast<uint32_t>(detail::NowUs() / 1000u);
        uint32_t f = 0u;
        if (hud.flight.active) {
            if (hud.flight.missile_locked) f |= kAudMissileLocked;
            if (hud.flight.rwr_missile_inbound) f |= kAudMissileInbound;
            if (hud.flight.rwr_lock_warning) f |= kAudRadarLock;
            if (hud.flight.stall_warning) f |= kAudStall;
            h.flare_spoof_q = static_cast<uint8_t>(q(hud.flight.flare_spoof_banner_timer, 50.0f, 255.0f));
            h.missile_dist_q = static_cast<uint16_t>(q(hud.flight.rwr_missile_dist_m, 10.0f, 65535.0f));
        }
        if (hud.parachuting) f |= kAudParachuting;
        if (hud.airfield_resupply_active) f |= kAudAirfieldRepair;
        if (hud.commander.arty_active) f |= kAudArtilleryActive;
        h.state_flags = static_cast<uint16_t>(f);
        h.combat_q = QuantizeUnorm8(std::isfinite(frame.combat_intensity) ? frame.combat_intensity : 0.0f);
        h.vehicle_damage_tier = hud.vehicle_damage_tier;
        h.spot_banner_q = static_cast<uint8_t>(q(hud.spot_banner_timer, 50.0f, 255.0f));
        h.chute_alt_q = static_cast<uint16_t>(q(hud.parachute_alt_m, 10.0f, 65535.0f));
        h.arty_q[0] = QuantizeCoord16(hud.commander.arty_target.x);
        h.arty_q[1] = QuantizeCoord16(hud.commander.arty_target.y);
        h.arty_q[2] = QuantizeCoord16(hud.commander.arty_target.z);
        h.arty_remaining_s = static_cast<uint8_t>(q(std::ceil(hud.commander.arty_remaining), 1.0f, 255.0f));
        CopyFixedCStr(h.spot_banner_text, sizeof(h.spot_banner_text), hud.spot_banner_text);
        return h;
    }

    void SendAudioChunksForClient(const ConnectedClient& client, const RenderFrameData& frame, const RenderFrameData& own, const SoundsOut& sounds_now, uint32_t server_tick) {
        PktAudioChunkHeader ah = MakeAudioHeader(own, server_tick);
        const std::vector<PackedSound>& packed_sounds = sounds_now.list;

        // Grenades in the air near the player: they are drawn, and a close one makes a team mate shout
        int16_t gren[kMaxWireGrenades][3];
        fx_rank.clear();
        for (size_t i = 0; i < frame.active_grenades.size(); ++i) {
            fx_rank.push_back({distance_sq(frame.active_grenades[i], own.hud.pos), static_cast<uint32_t>(i)});
        }
        const size_t gren_n = std::min<size_t>(fx_rank.size(), kMaxWireGrenades);
        std::partial_sort(fx_rank.begin(), fx_rank.begin() + static_cast<ptrdiff_t>(gren_n), fx_rank.end(),
                          [](const DistIdx& a, const DistIdx& b) { return a.dist_sq < b.dist_sq; });
        for (size_t i = 0; i < gren_n; ++i) {
            const Vec3& g = frame.active_grenades[fx_rank[i].idx];
            gren[i][0] = QuantizeCoord16(g.x);
            gren[i][1] = QuantizeCoord16(g.y);
            gren[i][2] = QuantizeCoord16(g.z);
        }
        ah.grenade_count = static_cast<uint8_t>(gren_n);

        uint8_t pkt[kMaxPacketBytes];
        size_t next = 0;
        do {
            ah.first_seq = (next < packed_sounds.size()) ? packed_sounds[next].seq : sounds_now.next_seq;
            ah.sound_count = 0;
            size_t len = sizeof(PacketHeader) + sizeof(ah);
            std::memcpy(pkt + len, gren, gren_n * sizeof(gren[0]));
            len += gren_n * sizeof(gren[0]);
            while (next < packed_sounds.size() && ah.sound_count < 255u && len + packed_sounds[next].size <= kMaxPacketBytes) {
                std::memcpy(pkt + len, packed_sounds[next].bytes, packed_sounds[next].size);
                len += packed_sounds[next].size;
                ++ah.sound_count;
                ++next;
            }
            PacketHeader hdr{};
            hdr.magic = kProtocolMagic;
            hdr.version = kProtocolVersion;
            hdr.type = static_cast<uint8_t>(PacketType::PKT_AUDIO_CHUNK);
            hdr.client_id = client.client_id;
            hdr.payload_size = static_cast<uint16_t>(len - sizeof(hdr));
            std::memcpy(pkt, &hdr, sizeof(hdr));
            std::memcpy(pkt + sizeof(hdr), &ah, sizeof(ah));
            game_sock.SendTo(client.addr, pkt, len);
        } while (next < packed_sounds.size());
    }

    void SendFxChunksForClient(
        const ConnectedClient& client,
        const RenderFrameData& frame,
        const Vec3& eyes,
        uint32_t server_tick)
    {
        const Vec3 ref_pos = client.has_pos_hint ? client.pos_hint : eyes;

        // 1. Top 256 tracers closest to client
        if (!frame.tracers.empty()) {
            const size_t n = frame.tracers.size();
            const size_t keep = std::min<size_t>(n, kMaxFxPerClient);
            fx_rank.resize(n);
            for (size_t i = 0; i < n; ++i) {
                const Vec3 mid = (frame.tracers[i].start + frame.tracers[i].end) * 0.5f;
                const Vec3 d = mid - ref_pos;
                fx_rank[i] = {d.x * d.x + d.y * d.y + d.z * d.z, static_cast<uint32_t>(i)};
            }
            if (keep < n) {
                std::nth_element(fx_rank.begin(), fx_rank.begin() + static_cast<ptrdiff_t>(keep), fx_rank.end(),
                                 [](const DistIdx& a, const DistIdx& b) { return a.dist_sq < b.dist_sq; });
            }

            packed_tracers.resize(keep);
            for (size_t i = 0; i < keep; ++i) {
                packed_tracers[i] = PackTracer20(frame.tracers[fx_rank[i].idx]);
            }

            uint8_t pkt_buf[kMaxPacketBytes];
            uint8_t chunk_idx = 0;
            for (size_t offset = 0; offset < keep; offset += kMaxTracersPerChunk, ++chunk_idx) {
                const uint16_t count = static_cast<uint16_t>(std::min<size_t>(kMaxTracersPerChunk, keep - offset));
                const uint16_t payload_bytes = static_cast<uint16_t>(sizeof(PktFxChunkHeader) + count * sizeof(NetTracer20));

                PacketHeader hdr{};
                hdr.magic = kProtocolMagic;
                hdr.version = kProtocolVersion;
                hdr.type = static_cast<uint8_t>(PacketType::PKT_FX_CHUNK);
                hdr.client_id = client.client_id;
                hdr.payload_size = payload_bytes;

                PktFxChunkHeader fh{};
                fh.server_tick = server_tick;
                fh.fx_kind = 0; // tracers
                fh.chunk_index = chunk_idx;
                fh.total_items = static_cast<uint16_t>(keep);
                fh.start_index = static_cast<uint16_t>(offset);
                fh.count = count;

                std::memcpy(pkt_buf, &hdr, sizeof(hdr));
                std::memcpy(pkt_buf + sizeof(hdr), &fh, sizeof(fh));
                std::memcpy(pkt_buf + sizeof(hdr) + sizeof(fh), packed_tracers.data() + offset, count * sizeof(NetTracer20));
                game_sock.SendTo(client.addr, pkt_buf, sizeof(hdr) + payload_bytes);
            }
        }

        // 2. Top 256 particles/explosions closest to client
        if (!frame.particles.empty()) {
            const size_t n = frame.particles.size();
            const size_t keep = std::min<size_t>(n, kMaxFxPerClient);
            fx_rank.resize(n);
            for (size_t i = 0; i < n; ++i) {
                const Vec3 d = frame.particles[i].pos - ref_pos;
                fx_rank[i] = {d.x * d.x + d.y * d.y + d.z * d.z, static_cast<uint32_t>(i)};
            }
            if (keep < n) {
                std::nth_element(fx_rank.begin(), fx_rank.begin() + static_cast<ptrdiff_t>(keep), fx_rank.end(),
                                 [](const DistIdx& a, const DistIdx& b) { return a.dist_sq < b.dist_sq; });
            }

            packed_particles.resize(keep);
            for (size_t i = 0; i < keep; ++i) {
                packed_particles[i] = PackParticle16(frame.particles[fx_rank[i].idx]);
            }

            uint8_t pkt_buf[kMaxPacketBytes];
            uint8_t chunk_idx = 0;
            for (size_t offset = 0; offset < keep; offset += kMaxParticlesPerChunk, ++chunk_idx) {
                const uint16_t count = static_cast<uint16_t>(std::min<size_t>(kMaxParticlesPerChunk, keep - offset));
                const uint16_t payload_bytes = static_cast<uint16_t>(sizeof(PktFxChunkHeader) + count * sizeof(NetParticle16));

                PacketHeader hdr{};
                hdr.magic = kProtocolMagic;
                hdr.version = kProtocolVersion;
                hdr.type = static_cast<uint8_t>(PacketType::PKT_FX_CHUNK);
                hdr.client_id = client.client_id;
                hdr.payload_size = payload_bytes;

                PktFxChunkHeader fh{};
                fh.server_tick = server_tick;
                fh.fx_kind = 1; // particles
                fh.chunk_index = chunk_idx;
                fh.total_items = static_cast<uint16_t>(keep);
                fh.start_index = static_cast<uint16_t>(offset);
                fh.count = count;

                std::memcpy(pkt_buf, &hdr, sizeof(hdr));
                std::memcpy(pkt_buf + sizeof(hdr), &fh, sizeof(fh));
                std::memcpy(pkt_buf + sizeof(hdr) + sizeof(fh), packed_particles.data() + offset, count * sizeof(NetParticle16));
                game_sock.SendTo(client.addr, pkt_buf, sizeof(hdr) + payload_bytes);
            }
        }
    }
};

NetServer::NetServer() : impl_(std::make_unique<Impl>()) {}
NetServer::~NetServer() { Stop(); }

bool NetServer::Start(const MatchConfig& config, uint16_t discovery_port, std::string* out_error, bool loopback_only) {
    Stop();
    impl_->config = config;
    impl_->live_bot_count = config.bot_count;
    impl_->live_t1_tickets = 2000;
    impl_->live_t2_tickets = 2000;

    if (!impl_->game_sock.Open(config.port, false, false, out_error, loopback_only)) {
        return false;
    }

    if (discovery_port != 0 && discovery_port != config.port) {
        std::string disc_err;
        if (!impl_->discover_sock.Open(discovery_port, true, true, &disc_err, loopback_only)) {
            // Non-fatal: another local server may own the broadcast port; direct game_port discovery still works
            std::fprintf(stderr, "[NetServer] Note: LAN discovery port %u busy (%s); direct port %u discovery active.\n",
                         static_cast<unsigned>(discovery_port), disc_err.c_str(),
                         static_cast<unsigned>(impl_->game_sock.BoundPort()));
        }
    }

    impl_->running = true;
    return true;
}

void NetServer::Stop() {
    if (!impl_) return;
    if (impl_->running && impl_->game_sock.IsOpen()) {
        PktDisconnect disc{};
        disc.reason_code = 1;
        CopyFixedCStr(disc.reason, sizeof(disc.reason), "Server shutting down");
        for (const auto& c : impl_->clients) {
            detail::SendTypedPacket(impl_->game_sock, c.addr, PacketType::PKT_DISCONNECT, c.client_id, disc);
        }
    }
    impl_->clients.clear();
    impl_->discover_sock.Close();
    impl_->game_sock.Close();
    impl_->running = false;
}

bool NetServer::IsRunning() const {
    return impl_ && impl_->running;
}

uint16_t NetServer::GetPort() const {
    return impl_ ? impl_->game_sock.BoundPort() : 0;
}

uint16_t NetServer::GetClientCount() const {
    return impl_ ? static_cast<uint16_t>(impl_->clients.size()) : 0;
}

void NetServer::UpdateMatchConfig(const MatchConfig& config) {
    if (!impl_) return;
    impl_->config = config;
    impl_->live_bot_count = config.bot_count;
}

void NetServer::Poll(
    float dt_sec,
    std::vector<ClientDeployEvent>* out_deploys,
    ClientInputPacket* out_primary_input,
    bool* out_has_input)
{
    if (out_has_input) *out_has_input = false;
    if (!impl_ || !impl_->running) return;

    const uint64_t now_us = detail::NowUs();
    uint8_t buf[kMaxPacketBytes + 64];
    sockaddr_in from{};

    // Pump discovery socket
    if (impl_->discover_sock.IsOpen()) {
        for (int iter = 0; iter < 128; ++iter) {
            int n = impl_->discover_sock.RecvFrom(buf, sizeof(buf), from);
            if (n < 0) break;
            impl_->ProcessPacket(impl_->discover_sock, from, buf, static_cast<size_t>(n), now_us, out_deploys);
        }
    }

    // Pump main game socket
    if (impl_->game_sock.IsOpen()) {
        for (int iter = 0; iter < 512; ++iter) {
            int n = impl_->game_sock.RecvFrom(buf, sizeof(buf), from);
            if (n < 0) break;
            impl_->ProcessPacket(impl_->game_sock, from, buf, static_cast<size_t>(n), now_us, out_deploys);
        }
    }

    // Timeout dead clients
    impl_->clients.erase(
        std::remove_if(impl_->clients.begin(), impl_->clients.end(),
                       [now_us](const ConnectedClient& c) {
                           return (now_us > c.last_heard_us) && ((now_us - c.last_heard_us) > kClientTimeoutUs);
                       }),
        impl_->clients.end());

    // Emit primary client's input
    if (out_primary_input && !impl_->clients.empty() && impl_->clients.front().has_input) {
        impl_->TakeInput(impl_->clients.front(), dt_sec, *out_primary_input);
        if (out_has_input) *out_has_input = true;
    }
}

void NetServer::Deployed(const ClientDeployEvent& ev) {
    if (!impl_) return;
    for (ConnectedClient& c : impl_->clients) if (c.client_id == ev.client_id) c.deployed = ev.seq;
}

uint16_t NetServer::GetPlayingClient() const {
    return impl_ && !impl_->clients.empty() ? impl_->clients.front().client_id : uint16_t{ 0u };
}

std::string NetServer::GetPlayingName() const {
    return impl_ && !impl_->clients.empty() ? TcFullName(impl_->clients.front().clan, impl_->clients.front().player_name) : std::string{};
}

void NetServer::SetEverybodyPlays(bool on) {
    if (impl_) impl_->everybody_plays = on;
}

std::vector<NetGuest> NetServer::GetClients() const {
    std::vector<NetGuest> out;
    if (impl_) for (const ConnectedClient& c : impl_->clients) out.push_back({ c.client_id, TcFullName(c.clan, c.player_name) });
    return out;
}

std::vector<NetSaid> NetServer::TakeSaid() { return impl_ ? std::exchange(impl_->said, {}) : std::vector<NetSaid>{}; }

void NetServer::TakeInputs(float dt_sec, std::vector<ClientInputPacket>& out) {
    out.clear();
    if (!impl_ || !impl_->running) return;
    const uint64_t now_us = detail::NowUs();
    for (ConnectedClient& c : impl_->clients) {
        if (!c.has_input) continue;
        PlayerInputState& in = out.emplace_back().input;
        Impl::TakeInput(c, dt_sec, out.back());
        // From the picture they see to the tick that comes now, and the client draws everybody a little later than it hears of them
        constexpr float kDrawnLater = 0.04f, kMostBehind = 0.25f;
        const uint32_t late = impl_->shown_tick - c.seen_tick;
        if (c.seen_tick != 0u && late < 600u) in.tc_behind = std::min(static_cast<float>(late + 1u) * dt_sec + kDrawnLater, kMostBehind);
        if (now_us <= c.last_input_us + kQuietUs) continue;
        PlayerInputState nothing{}; // no news from them: they have let go of everything
        nothing.aspect_ratio = in.aspect_ratio;
        nothing.field_of_view = in.field_of_view;
        nothing.mouse_sens = in.mouse_sens;
        nothing.tc_side = in.tc_side;
        nothing.tc_to_spy = in.tc_to_spy;
        nothing.tc_watch = in.tc_watch;
        in = nothing;
    }
}

void NetServer::BroadcastSnapshot(const RenderFrameData& frame, uint32_t server_tick, bool away) {
    if (impl_ && impl_->running) impl_->Broadcast(frame, server_tick, away, nullptr);
}

uint64_t NetServer::SentBytes(uint8_t packet_type) const { return impl_ ? impl_->game_sock.Sent(packet_type) : 0u; }

void NetServer::BroadcastSnapshot(const RenderFrameData& all, uint32_t server_tick, const std::vector<NetPerson>& people) {
    if (impl_ && impl_->running) impl_->Broadcast(all, server_tick, true, &people);
}

// The player's part of the world header
static void TellPlayer(PktWorldHeaderFixed& wh, const RenderFrameData& own) {
    const PlayerHudState& hud = own.hud;
    wh.player_x = hud.pos.x;
    wh.player_y = hud.pos.y;
    wh.player_z = hud.pos.z;
    wh.player_yaw = hud.yaw;
    wh.player_pitch = hud.pitch;
    wh.hp = hud.hp;
    wh.max_hp = hud.max_hp;
    wh.player_team = hud.player_team;
    wh.kit = static_cast<uint8_t>(hud.kit);
    wh.weapon_idx = static_cast<uint8_t>(clamp_val(hud.weapon_idx, 0, 255));
    wh.in_vehicle_kind = static_cast<uint8_t>(hud.in_vehicle_kind);
    wh.in_vehicle_idx = static_cast<int16_t>(hud.in_vehicle_idx);
    uint16_t hflags = 0;
    if (hud.player_alive)        hflags |= kHudPlayerAlive;
    if (hud.ads_active)          hflags |= kHudAdsActive;
    if (hud.turbo_active)        hflags |= kHudTurboActive;
    if (hud.free_cam)            hflags |= kHudFreeCam;
    if (hud.near_vehicle_prompt) hflags |= kHudNearVehiclePrompt;
    if (hud.hitmarker_kill)      hflags |= kHudHitmarkerKill;
    if (hud.round_over)          hflags |= kHudRoundOver;
    wh.hud_flags = hflags;
    wh.ammo = static_cast<int16_t>(clamp_val(hud.ammo, -32768, 32767));
    wh.max_ammo = static_cast<int16_t>(clamp_val(hud.max_ammo, -32768, 32767));
    wh.vehicle_speed = hud.vehicle_speed;
    wh.vehicle_alt = hud.vehicle_alt;
    wh.turbo_energy = hud.turbo_energy;
    wh.hitmarker_timer = hud.hitmarker_timer;
    wh.damage_flash_timer = hud.damage_flash_timer;
    wh.muzzle_flash_timer = hud.muzzle_flash_timer;
    wh.death_timer = hud.death_timer;
    wh.weapon_recoil = hud.weapon_recoil;
    wh.weapon_bob = hud.weapon_bob;
    wh.hit_dir_angle = hud.hit_dir_angle;
    wh.score = hud.score;
    wh.kills = static_cast<uint16_t>(clamp_val(hud.kills, 0, 65535));
    wh.deaths = static_cast<uint16_t>(clamp_val(hud.deaths, 0, 65535));
    wh.winner_team = hud.winner_team;
    wh.active_optic = static_cast<uint8_t>(hud.active_optic);
    wh.audio_env_zone = static_cast<uint8_t>(own.audio_env_zone);
    wh.primary_weapon_id = static_cast<uint8_t>(ClampPrimaryWeaponId(hud.primary_weapon_id));
    wh.reserved_wep_pad = std::min<uint8_t>(hud.active_slot, static_cast<uint8_t>(KitEquipSlot::Count) - 1u);
    CopyFixedStr(wh.weapon_name, sizeof(wh.weapon_name), hud.weapon_name);
    CopyFixedStr(wh.vehicle_name, sizeof(wh.vehicle_name), hud.vehicle_name);
    CopyFixedStr(wh.interact_prompt, sizeof(wh.interact_prompt), hud.interact_prompt);
    CopyFixedStr(wh.killer_name, sizeof(wh.killer_name), hud.killer_name);

    wh.available_slots_mask = static_cast<uint16_t>(hud.available_slots_mask & 0x1FFu);
    wh.gadget1_id = static_cast<uint8_t>(hud.gadget1_id);
    wh.gadget2_id = static_cast<uint8_t>(hud.gadget2_id);
    wh.gadget3_id = static_cast<uint8_t>(hud.gadget3_id);
    wh.grenades = static_cast<uint8_t>(std::min<uint32_t>(hud.grenades, 255u));
    wh.max_grenades = static_cast<uint8_t>(std::min<uint32_t>(hud.max_grenades, 255u));
    wh.c4_planted_count = hud.c4_planted_count;
    wh.active_barrel = static_cast<uint8_t>(hud.active_barrel);
    wh.active_underbarrel = static_cast<uint8_t>(hud.active_underbarrel);
    wh.tactical_flags = static_cast<uint8_t>(
        (hud.laser_sight_on ? (1u << 0) : 0u) |
        (hud.weapon_suppressed ? (1u << 1) : 0u) |
        (hud.bipod_deployed ? (1u << 2) : 0u) |
        (hud.defib_target_in_range ? (1u << 3) : 0u) |
        (hud.repair_target_in_range ? (1u << 4) : 0u) |
        (hud.repair_target_is_enemy ? (1u << 5) : 0u));
    wh.pad_g = 0u;
    wh.reserve_ammo = static_cast<int16_t>(clamp_val(hud.reserve_ammo, -32768, 32767));
    wh.sidearm_ammo = static_cast<int16_t>(clamp_val(hud.sidearm_ammo, -32768, 32767));
    wh.sidearm_max_ammo = static_cast<int16_t>(clamp_val(hud.sidearm_max_ammo, -32768, 32767));
    wh.sidearm_reserve = static_cast<int16_t>(clamp_val(hud.sidearm_reserve, -32768, 32767));
    wh.gadget1_ammo = static_cast<int16_t>(clamp_val(hud.gadget1_ammo, -32768, 32767));
    wh.gadget1_max_ammo = static_cast<int16_t>(clamp_val(hud.gadget1_max_ammo, -32768, 32767));
    wh.gadget2_ammo = static_cast<int16_t>(clamp_val(hud.gadget2_ammo, -32768, 32767));
    wh.gadget2_max_ammo = static_cast<int16_t>(clamp_val(hud.gadget2_max_ammo, -32768, 32767));
    wh.gadget3_ammo = static_cast<int16_t>(clamp_val(hud.gadget3_ammo, -32768, 32767));
    wh.gadget3_max_ammo = static_cast<int16_t>(clamp_val(hud.gadget3_max_ammo, -32768, 32767));
    wh.special_tool_ammo = static_cast<int16_t>(clamp_val(hud.special_tool_ammo, -32768, 32767));
    wh.tactical_gear_ammo = static_cast<int16_t>(clamp_val(hud.tactical_gear_ammo, -32768, 32767));
    wh.gadget1_cd_q = static_cast<uint16_t>(std::lround(clamp_val(hud.gadget1_cooldown, 0.0f, 60.0f) * 100.0f));
    wh.gadget2_cd_q = static_cast<uint16_t>(std::lround(clamp_val(hud.gadget2_cooldown, 0.0f, 60.0f) * 100.0f));
    wh.gadget3_cd_q = static_cast<uint16_t>(std::lround(clamp_val(hud.gadget3_cooldown, 0.0f, 60.0f) * 100.0f));
    wh.reload_progress = hud.reload_progress;
}

NetServer::Impl::Eyes NetServer::Impl::EyesOf(const ConnectedClient& client, const RenderFrameData& all, bool away, const std::vector<NetPerson>* people) const {
    if (people == nullptr) return { &all, 0xFFFFFFFFu, 0u, &client == clients.data(), away };
    const NetPerson* seen_through = nullptr; // for who looks on
    const auto worth = [](const NetPerson& p) { return p.away ? 0 : (p.own->hud.player_alive ? 2 : 1); };
    for (const NetPerson& p : *people) {
        if (p.own == nullptr) continue;
        if (p.client_id == client.client_id) return { p.own, p.who, p.team, true, p.away };
        if (seen_through == nullptr || worth(p) > worth(*seen_through)) seen_through = &p;
    }
    if (seen_through == nullptr) return { &all, 0xFFFFFFFFu, 0u, false, true };
    return { seen_through->own, seen_through->who, seen_through->team, false, seen_through->away };
}

void NetServer::Impl::SeeThrough(const RenderFrameData& all, const Eyes& eyes, const PktWorldHeaderFixed& world, uint32_t server_tick) {
    const RenderFrameData& own = *eyes.own;
    if (seen.of == &own) return;
    seen.of = &own;
    seen.world = world;
    TellPlayer(seen.world, own);
    seen.tactical = PackTacticalState(own.tactical_beam, server_tick);
    seen.rush = PackRushState(own.hud, server_tick);
    seen.gadgets.resize(std::min<size_t>(own.deployed_gadgets.size(), 65535u));
    seen.gadgets_look = 14695981039346656037ull;
    for (size_t i = 0; i < seen.gadgets.size(); ++i) {
        NetDeployedGadget32 g = seen.gadgets[i] = PackDeployedGadget32(own.deployed_gadgets[i]);
        g.pulse_phase = 0.0f; // runs on by itself
        uint64_t words[sizeof(g) / sizeof(uint64_t)];
        std::memcpy(words, &g, sizeof(words));
        for (const uint64_t w : words) seen.gadgets_look = (seen.gadgets_look ^ w) * 1099511628211ull;
    }
    for (auto& who : seen.hud) for (auto& part : who) part.made = false;
    seen.marks.assign(all.hud.tc.active ? world.total_soldiers : 0u, uint8_t{ 0u });
    const bool numbered = all.soldier_ids.size() == all.soldiers.size();
    for (size_t i = 0; i < own.soldier_iff_flags.size(); ++i) {
        const size_t place = numbered && i < all.soldier_ids.size() ? all.soldier_ids[i] : i;
        if (place < seen.marks.size()) seen.marks[place] = own.soldier_iff_flags[i];
    }
}

// A shot is judged by where its target was on the shooter's screen (PlayerInputState::tc_behind), which holds for whoever comes with
// every tick: hence those they look at, however far away. Empty places are told eight times, and later now and then.
void NetServer::Impl::SendPeople(ConnectedClient& client, const RenderFrameData& own, const RenderFrameData& all, uint32_t server_tick, float per_m, bool looks_there, bool everybody) {
    const Vec3 at = own.camera_pos, ahead = normalize(own.camera_fwd, { 0.0f, 0.0f, 1.0f });
    const uint32_t total = static_cast<uint32_t>(packed_soldiers.size());
    const float zoom = clamp_val(own.camera_fov_deg / 70.0f, 0.1f, 1.0f);
    due.clear();
    aimed_at.clear();
    for (uint32_t i = 0u; i < static_cast<uint32_t>(std::min<size_t>(all.soldiers.size(), all.soldier_ids.size())); ++i) {
        const uint32_t place = all.soldier_ids[i];
        if (place >= total) continue;
        const Vec3 to = all.soldiers[i].pos + Vec3{ 0.0f, 1.0f, 0.0f } - at;
        const float d2 = length_sq(to), along = dot(to, ahead), off = 1.0f - along * along / std::max(d2, 1.0f); // off: the sine, squared
        const uint32_t every = d2 < 25.0f * 25.0f ? 1u : (d2 < 50.0f * 50.0f ? 2u : (d2 < 100.0f * 100.0f || along > 0.0f ? 3u : 6u));
        if (everybody || (server_tick + place) % every == 0u) due.push_back(static_cast<uint16_t>(place));
        else if (along > 0.0f && off < 0.10f * zoom) aimed_at.push_back({ off, place });     // 18 degrees to every side, less through a scope
    }
    if (constexpr size_t kMostAimedAt = 24u; aimed_at.size() > kMostAimedAt) {
        std::nth_element(aimed_at.begin(), aimed_at.begin() + kMostAimedAt, aimed_at.end(), [](const DistIdx& a, const DistIdx& b) { return a.dist_sq < b.dist_sq; });
        aimed_at.resize(kMostAimedAt);
    }
    for (const DistIdx& a : aimed_at) due.push_back(static_cast<uint16_t>(a.idx));
    for (uint32_t i = 0u; i < total; ++i) {
        if (packed_soldiers[i].x_q == kNobodyHere && (everybody || server_tick - left_at[i] < 8u || (server_tick + i) % 64u == 0u)) due.push_back(static_cast<uint16_t>(i));
    }
    uint8_t packet[kMaxPacketBytes];
    for (size_t from = 0u; from < due.size(); from += kMaxPeoplePerChunk) {
        const size_t n = std::min<size_t>(kMaxPeoplePerChunk, due.size() - from);
        PktSoldierChunkHeader head{};
        head.server_tick = server_tick;
        head.total_soldiers = static_cast<uint16_t>(total);
        head.count = static_cast<uint16_t>(n);
        head.per_m = static_cast<uint8_t>(per_m);
        head.looks = looks_there ? 1u : 0u;
        std::memcpy(packet, &head, sizeof(head));
        for (size_t k = 0u; k < n; ++k) {
            const NetPerson18 p{ due[from + k], packed_soldiers[due[from + k]] };
            std::memcpy(packet + sizeof(head) + k * sizeof(p), &p, sizeof(p));
        }
        SendBytes(client, PacketType::PKT_PEOPLE_CHUNK, 0u, packet, sizeof(head) + n * sizeof(NetPerson18));
    }
}

// `people`: a TC map on which everybody plays; null: the match has one player, the first client
void NetServer::Impl::Broadcast(const RenderFrameData& frame, uint32_t server_tick, bool away, const std::vector<NetPerson>* people) {
    // Refresh LAN discovery stats even when 0 clients are connected
    live_t1_tickets = frame.stats.team1_tickets;
    live_t2_tickets = frame.stats.team2_tickets;
    if (frame.stats.total_soldiers > 0) {
        live_bot_count = frame.stats.total_soldiers;
    } else if (!frame.soldiers.empty()) {
        live_bot_count = static_cast<uint32_t>(frame.soldiers.size());
    }

    shown_tick = server_tick;
    if (clients.empty()) {
        sounds.list.clear();
        sounds.first_new = 0;
        events.Forget();
        looks.Forget();
        lines_said = frame.server_line_count;
        return;
    }
    if (people != nullptr) for (const NetPerson& p : *people) for (ConnectedClient& c : clients) if (c.client_id == p.client_id) { // whose chat they read
        c.team = p.team;
        c.squad = p.squad;
        c.team_assigned = true;
    }
    SayToAll(frame);
    seen.of = nullptr;
    if (people == nullptr) {
        for (ConnectedClient& c : clients) {
            if (!std::exchange(c.own_streams, false)) continue;
            sounds.next_seq = std::max(sounds.next_seq, c.sounds.next_seq);
            events.CountFrom(c.events);
        }
        PackSounds(sounds, frame, frame.hud.pos);
    }

    // 1. Pre-pack quantized 16-byte soldiers once for all clients. Everybody has a place of their own by their number, so
    // that a client knows who is who; those who are not to be seen leave it empty.
    const uint32_t listed = static_cast<uint32_t>(std::min<size_t>(frame.soldiers.size(), kMaxSoldiers));
    const bool numbered = frame.soldier_ids.size() == frame.soldiers.size() && listed > 0u;
    const bool tc = frame.hud.tc.active;
    uint32_t total_soldiers = listed;
    if (numbered) {
        total_soldiers = std::max(frame.stats.total_soldiers, *std::max_element(frame.soldier_ids.begin(), frame.soldier_ids.end()) + 1u);
        total_soldiers = std::min(total_soldiers, kMaxSoldiers);
    }
    // Where the battle is no larger than TC's own ones there are steps of 1.6 cm. Along with the looks goes where everybody looks and which way they move
    const bool looks_there = tc && frame.soldier_looks.size() == frame.soldiers.size();
    float per_m = looks_there ? 64.0f : 16.0f;
    for (uint32_t i = 0u; i < listed && per_m > 16.0f; ++i) {
        const Vec3& p = frame.soldiers[i].pos;
        if (std::max({ std::fabs(p.x), std::fabs(p.y), std::fabs(p.z) }) > 500.0f) per_m = 16.0f;
    }
    NetSoldier16 nobody{};
    nobody.x_q = nobody.y_q = nobody.z_q = kNobodyHere;
    packed_soldiers.assign(total_soldiers, nobody);
    for (uint32_t i = 0; i < listed; ++i) {
        const uint32_t place = numbered ? frame.soldier_ids[i] : i;
        if (place >= total_soldiers) continue;
        const uint8_t camo = (i < frame.soldier_camo_ids.size()) ? frame.soldier_camo_ids[i] : 0u;
        const uint16_t var_idx = (i < frame.soldier_variant_indices.size()) ? frame.soldier_variant_indices[i] : UINT16_MAX;
        packed_soldiers[place] = PackSoldier16(frame.soldiers[i], camo, var_idx, per_m, looks_there ? &frame.soldier_looks[i] : nullptr);
    }

    if (people != nullptr) {
        if (left_at.size() != total_soldiers) left_at.assign(total_soldiers, server_tick);
        for (uint32_t i = 0u; i < total_soldiers; ++i) {
            if (packed_soldiers[i].x_q != kNobodyHere) left_at[i] = 0u;
            else if (left_at[i] == 0u) left_at[i] = std::max(1u, server_tick);
        }
    }

    // 2. Pre-pack WorldHeader template + Control Points
    const uint16_t cp_count = static_cast<uint16_t>(std::min<size_t>(frame.control_points.size(), kMaxWireControlPoints));
    PktWorldHeaderFixed wh{};
    wh.server_tick = server_tick;
    wh.server_time_sec = frame.time_sec;
    wh.total_soldiers = total_soldiers;
    wh.team1_alive = frame.stats.team1_alive;
    wh.team2_alive = frame.stats.team2_alive;
    wh.team1_casualties = frame.stats.team1_casualties;
    wh.team2_casualties = frame.stats.team2_casualties;
    wh.team1_tickets = frame.stats.team1_tickets;
    wh.team2_tickets = frame.stats.team2_tickets;
    wh.sim_ms = frame.stats.sim_ms;
    wh.path_ms = frame.stats.path_ms;
    wh.combat_ms = frame.stats.combat_ms;
    wh.active_threads = static_cast<uint16_t>(std::min<uint32_t>(frame.stats.active_threads, 65535u));
    wh.active_projectiles = static_cast<uint16_t>(std::min<uint32_t>(frame.stats.active_projectiles, 65535u));
    wh.active_particles = static_cast<uint16_t>(std::min<uint32_t>(frame.stats.active_particles, 65535u));
    wh.cp_count = cp_count;
    wh.weather = static_cast<uint8_t>(config.weather);

    uint8_t world_pkt[kMaxPacketBytes];
    const uint16_t world_payload_size = static_cast<uint16_t>(sizeof(PktWorldHeaderFixed) + cp_count * sizeof(NetControlPoint28));
    NetControlPoint28* cp_dst = reinterpret_cast<NetControlPoint28*>(world_pkt + sizeof(PacketHeader) + sizeof(PktWorldHeaderFixed));
    for (uint16_t i = 0; i < cp_count; ++i) {
        const auto& cp = frame.control_points[i];
        NetControlPoint28 wire{};
        wire.x_q = QuantizeCoord16(cp.pos.x);
        wire.y_q = QuantizeCoord16(cp.pos.y);
        wire.z_q = QuantizeCoord16(cp.pos.z);
        wire.radius = static_cast<uint8_t>(clamp_val(cp.radius, 1.0f, 255.0f));
        wire.owner_team = static_cast<uint8_t>(clamp_val(cp.owner_team, 0, 2));
        wire.capture_i8 = static_cast<int8_t>(clamp_val(cp.capture_progress * 100.0f, -100.0f, 100.0f));
        wire.t1_count = static_cast<uint16_t>(clamp_val(cp.team1_count, 0, 65535));
        wire.t2_count = static_cast<uint16_t>(clamp_val(cp.team2_count, 0, 65535));
        wire.reserved = cp.unable_to_change_team ? uint8_t{1u} : uint8_t{0u};
        CopyFixedStr(wire.name, sizeof(wire.name), cp.name);
        cp_dst[i] = wire;
    }

    // 3. Pre-pack Vehicles
    const uint16_t total_vehicles = static_cast<uint16_t>(std::min<size_t>(frame.vehicles.size(), kMaxVehicles));
    packed_vehicles.resize(total_vehicles);
    for (uint16_t i = 0; i < total_vehicles; ++i) {
        packed_vehicles[i] = PackVehicle24(frame.vehicles[i]);
    }

    const bool rolls = tc && !frame.vehicles.empty() && std::all_of(frame.vehicles.begin(), frame.vehicles.end(), [](const VehicleRenderState& v) { return v.tc_no >= 0; });

    // 3b. Pre-pack StaticDamageState records (R2.1 ruin-swaps, building collapse & R3 barricade state)
    const uint16_t total_damaged_statics = static_cast<uint16_t>(std::min<size_t>(frame.damaged_statics.size(), 65535u));
    packed_static_damage.resize(total_damaged_statics);
    uint64_t static_damage_sig = 14695981039346656037ULL;
    for (uint16_t i = 0; i < total_damaged_statics; ++i) {
        packed_static_damage[i] = PackStaticDamage12(frame.damaged_statics[i]);
        const uint8_t* bytes = reinterpret_cast<const uint8_t*>(&packed_static_damage[i]);
        for (size_t bi = 0; bi < sizeof(NetStaticDamage12); ++bi) {
            static_damage_sig ^= static_cast<uint64_t>(bytes[bi]);
            static_damage_sig *= 1099511628211ULL;
        }
    }

    NotePieceMasks(frame);

    // 4. Pre-pack Scoreboard + Killfeed (sent at ~6 Hz or on initial snapshots)
    uint8_t sb_pkt[kMaxPacketBytes];
    const uint8_t sb_count = static_cast<uint8_t>(std::min<uint32_t>(frame.hud.scoreboard_count, kMaxWireScoreboard));
    const uint8_t kf_count = static_cast<uint8_t>(std::min<size_t>(frame.hud.killfeed.size(), kMaxWireKillfeed));
    const uint16_t sb_payload_size = static_cast<uint16_t>(
        sizeof(PktScoreboardSyncHeader) + sb_count * sizeof(NetScoreboardEntry36) + kf_count * 48);
    {
        PktScoreboardSyncHeader sh{};
        sh.server_tick = server_tick;
        sh.scoreboard_count = sb_count;
        sh.killfeed_count = kf_count;
        std::memcpy(sb_pkt + sizeof(PacketHeader), &sh, sizeof(sh));
        uint8_t* ptr = sb_pkt + sizeof(PacketHeader) + sizeof(sh);
        for (uint8_t i = 0; i < sb_count; ++i) {
            NetScoreboardEntry36 e{};
            CopyFixedCStr(e.name, sizeof(e.name), frame.hud.scoreboard[i].name);
            e.team = frame.hud.scoreboard[i].team;
            e.is_human = frame.hud.scoreboard[i].is_human;
            e.kills = frame.hud.scoreboard[i].kills;
            e.deaths = frame.hud.scoreboard[i].deaths;
            e.score = frame.hud.scoreboard[i].score;
            std::memcpy(ptr, &e, sizeof(e));
            ptr += sizeof(e);
        }
        for (uint8_t i = 0; i < kf_count; ++i) {
            char line[48]{};
            // Send the most recent kf_count killfeed entries
            const size_t src_idx = frame.hud.killfeed.size() - kf_count + i;
            CopyFixedStr(line, sizeof(line), frame.hud.killfeed[src_idx]);
            std::memcpy(ptr, line, sizeof(line));
            ptr += sizeof(line);
        }
    }

    // 5. Stream to every connected client
    const uint32_t total_soldier_chunks = (total_soldiers + kMaxSoldiersPerChunk - 1) / kMaxSoldiersPerChunk;
    uint8_t chunk_pkt[kMaxPacketBytes];

    const std::vector<std::vector<uint8_t>> nothing;
    const std::vector<std::vector<uint8_t>>& happened_to_all = tc && people == nullptr ? events.Packets(frame) : nothing;
    const std::vector<std::vector<uint8_t>>& new_looks = looks_there ? looks.Take(frame, server_tick) : nothing;
    std::vector<std::vector<uint8_t>> all_looks; // for those who have just come
    if (looks_there && std::any_of(clients.begin(), clients.end(), [](const auto& c) { return c.initial_burst_ticks > 0; })) all_looks = looks.Everything();

    for (auto& client : clients) {
        const Eyes eyes = EyesOf(client, frame, away, people);
        SeeThrough(frame, eyes, wh, server_tick);
        if (eyes.own->hud.tc.spot_denied) ++client.denied;
        if (people != nullptr) {
            if (!std::exchange(client.own_streams, true)) {
                client.sounds = {};
                client.sounds.next_seq = sounds.next_seq;
                client.events = {};
                client.events.CountFrom(events);
            }
            PackSounds(client.sounds, frame, eyes.own->hud.pos, eyes.who);
        }
        const std::vector<std::vector<uint8_t>>& happened = people != nullptr ? client.events.Packets(frame, { eyes.own->camera_pos, eyes.who, eyes.team }) : happened_to_all;
        const SoundsOut& sounds_now = people != nullptr ? client.sounds : sounds;
        const uint16_t total_gadgets = static_cast<uint16_t>(seen.gadgets.size());
        const bool is_initial = (client.initial_burst_ticks > 0);
        const bool send_header_and_fx = is_initial || ((client.snapshots_sent % 2u) == 0u);
        const bool send_scoreboard = is_initial || ((client.snapshots_sent % 10u) == 0u);
        if (tc) SendTcHud(client, eyes, server_tick, is_initial);
        for (const std::vector<uint8_t>& bytes : is_initial ? all_looks : new_looks) SendBytes(client, PacketType::PKT_PEOPLE_LOOKS, 0u, bytes.data(), bytes.size());
        for (const std::vector<uint8_t>& bytes : happened) SendBytes(client, PacketType::PKT_TC_EVENTS, 0u, bytes.data(), bytes.size());
        if (people != nullptr) {
            const auto person = std::find_if(people->begin(), people->end(), [&](const NetPerson& p) { return p.client_id == client.client_id; });
            SendLetters(client, person != people->end() ? &*person : nullptr, detail::NowUs());
        }

        // 5a. PKT_WORLD_HEADER (30 Hz)
        if (send_header_and_fx) {
            PacketHeader hdr{};
            hdr.magic = kProtocolMagic;
            hdr.version = kProtocolVersion;
            hdr.type = static_cast<uint8_t>(PacketType::PKT_WORLD_HEADER);
            hdr.client_id = client.client_id;
            hdr.payload_size = world_payload_size;

            seen.world.echo_input_seq = client.last_input_seq;
            seen.world.echo_client_timestamp_us = client.last_input_ts_us;

            std::memcpy(world_pkt, &hdr, sizeof(hdr));
            std::memcpy(world_pkt + sizeof(hdr), &seen.world, sizeof(seen.world));
            game_sock.SendTo(client.addr, world_pkt, sizeof(hdr) + world_payload_size);

            // 5b. PKT_VEHICLE_CHUNK (30 Hz)
            if (rolls) for (const std::vector<uint8_t>& bytes : WriteWheels(frame, server_tick, client.snapshots_sent / 2u, eyes.team, is_initial)) {
                SendBytes(client, PacketType::PKT_TC_WHEELS, 0u, bytes.data(), bytes.size());
            }
            for (uint16_t off = 0; off < total_vehicles && !rolls; off = static_cast<uint16_t>(off + kMaxVehiclesPerChunk)) {
                const uint16_t cnt = static_cast<uint16_t>(std::min<uint32_t>(kMaxVehiclesPerChunk, total_vehicles - off));
                const uint16_t v_payload = static_cast<uint16_t>(sizeof(PktVehicleChunkHeader) + cnt * sizeof(NetVehicle24));

                PacketHeader vhdr{};
                vhdr.magic = kProtocolMagic;
                vhdr.version = kProtocolVersion;
                vhdr.type = static_cast<uint8_t>(PacketType::PKT_VEHICLE_CHUNK);
                vhdr.client_id = client.client_id;
                vhdr.payload_size = v_payload;

                PktVehicleChunkHeader vch{};
                vch.server_tick = server_tick;
                vch.total_vehicles = total_vehicles;
                vch.start_index = off;
                vch.count = cnt;

                std::memcpy(chunk_pkt, &vhdr, sizeof(vhdr));
                std::memcpy(chunk_pkt + sizeof(vhdr), &vch, sizeof(vch));
                std::memcpy(chunk_pkt + sizeof(vhdr) + sizeof(vch), packed_vehicles.data() + off, cnt * sizeof(NetVehicle24));
                game_sock.SendTo(client.addr, chunk_pkt, sizeof(vhdr) + v_payload);
            }

            // 5c. PKT_FX_CHUNK (30 Hz, top 256 tracers + 256 particles closest to client)
            SendFxChunksForClient(client, frame, eyes.own->hud.pos, server_tick);
        }

        // 5c-audio. PKT_AUDIO_CHUNK (every tick that has sounds, otherwise with the header for the warning tones)
        if (send_header_and_fx || !sounds_now.list.empty()) {
            SendAudioChunksForClient(client, frame, *eyes.own, sounds_now, server_tick);
        }

        // 5c-bis. PKT_STATIC_DAMAGE_CHUNK (30 Hz heartbeat + immediate delta push on barricade/building change or 0-count round reset)
        const bool static_dmg_changed =
            (client.last_static_damage_count != static_cast<uint32_t>(total_damaged_statics)) ||
            (client.last_static_damage_sig != static_damage_sig);
        if (send_header_and_fx || static_dmg_changed) {
            if (total_damaged_statics == 0u) {
                const uint16_t sd_payload = static_cast<uint16_t>(sizeof(PktStaticDamageChunkHeader));
                PacketHeader sdhdr{};
                sdhdr.magic = kProtocolMagic;
                sdhdr.version = kProtocolVersion;
                sdhdr.type = static_cast<uint8_t>(PacketType::PKT_STATIC_DAMAGE_CHUNK);
                sdhdr.client_id = client.client_id;
                sdhdr.payload_size = sd_payload;

                PktStaticDamageChunkHeader sdh{};
                sdh.server_tick = server_tick;
                sdh.total_items = 0u;
                sdh.start_index = 0u;
                sdh.count = 0u;

                std::memcpy(chunk_pkt, &sdhdr, sizeof(sdhdr));
                std::memcpy(chunk_pkt + sizeof(sdhdr), &sdh, sizeof(sdh));
                game_sock.SendTo(client.addr, chunk_pkt, sizeof(sdhdr) + sd_payload);
            } else {
                for (uint16_t off = 0; off < total_damaged_statics; off = static_cast<uint16_t>(off + kMaxStaticDamagePerChunk)) {
                    const uint16_t cnt = static_cast<uint16_t>(
                        std::min<uint32_t>(kMaxStaticDamagePerChunk, total_damaged_statics - off));
                    const uint16_t sd_payload = static_cast<uint16_t>(
                        sizeof(PktStaticDamageChunkHeader) + cnt * sizeof(NetStaticDamage12));

                    PacketHeader sdhdr{};
                    sdhdr.magic = kProtocolMagic;
                    sdhdr.version = kProtocolVersion;
                    sdhdr.type = static_cast<uint8_t>(PacketType::PKT_STATIC_DAMAGE_CHUNK);
                    sdhdr.client_id = client.client_id;
                    sdhdr.payload_size = sd_payload;

                    PktStaticDamageChunkHeader sdh{};
                    sdh.server_tick = server_tick;
                    sdh.total_items = total_damaged_statics;
                    sdh.start_index = off;
                    sdh.count = cnt;

                    std::memcpy(chunk_pkt, &sdhdr, sizeof(sdhdr));
                    std::memcpy(chunk_pkt + sizeof(sdhdr), &sdh, sizeof(sdh));
                    std::memcpy(chunk_pkt + sizeof(sdhdr) + sizeof(sdh),
                                packed_static_damage.data() + off,
                                cnt * sizeof(NetStaticDamage12));
                    game_sock.SendTo(client.addr, chunk_pkt, sizeof(sdhdr) + sd_payload);
                }
            }
            client.last_static_damage_count = static_cast<uint32_t>(total_damaged_statics);
            client.last_static_damage_sig = static_damage_sig;
        }

        // PKT_PIECE_MASK_CHUNK: everything on joining, what has just changed at once, and one packet of the whole list at 30 Hz
        if (piece_mode_bit != 0u) {
            const uint32_t total = static_cast<uint32_t>(piece_masks.size());
            if (is_initial) {
                SendPieceMasks(client, server_tick, total, [](uint32_t k) { return k; });
            } else {
                if (!piece_news.empty()) {
                    SendPieceMasks(client, server_tick, static_cast<uint32_t>(piece_news.size()),
                                          [&](uint32_t k) { return piece_news[k].index; });
                }
                if (people == nullptr ? send_header_and_fx : client.snapshots_sent % 6u == 0u) {
                    if (client.piece_cursor >= total) client.piece_cursor = 0;
                    const uint32_t from = client.piece_cursor;
                    const uint32_t cnt = std::min<uint32_t>(kMaxPieceMasksPerChunk, total - from);
                    SendPieceMasks(client, server_tick, cnt, [from](uint32_t k) { return from + k; });
                    client.piece_cursor = from + cnt;
                }
            }
        }

        if (send_header_and_fx && !frame.sequence_times.empty()) SendLevelMoves(client, server_tick, frame.sequence_times, frame.power);

        if (send_header_and_fx) {
            // 5c-ter. PKT_TACTICAL_STATE (30 Hz, 1P laser & repair torch telemetry)
            {
                PacketHeader thdr{};
                thdr.magic = kProtocolMagic;
                thdr.version = kProtocolVersion;
                thdr.type = static_cast<uint8_t>(PacketType::PKT_TACTICAL_STATE);
                thdr.client_id = client.client_id;
                thdr.payload_size = static_cast<uint16_t>(sizeof(PktTacticalState));
                std::memcpy(chunk_pkt, &thdr, sizeof(thdr));
                std::memcpy(chunk_pkt + sizeof(thdr), &seen.tactical, sizeof(seen.tactical));
                game_sock.SendTo(client.addr, chunk_pkt, sizeof(thdr) + sizeof(seen.tactical));
            }

            // 5c-ter-bis. PKT_RUSH_STATE (30 Hz, Rush sector, attacker tickets & M-COM state; in other modes now and then)
            if (frame.hud.rush_active || send_scoreboard) {
                PacketHeader rhdr{};
                rhdr.magic = kProtocolMagic;
                rhdr.version = kProtocolVersion;
                rhdr.type = static_cast<uint8_t>(PacketType::PKT_RUSH_STATE);
                rhdr.client_id = client.client_id;
                rhdr.payload_size = static_cast<uint16_t>(sizeof(PktRushState));
                std::memcpy(chunk_pkt, &rhdr, sizeof(rhdr));
                std::memcpy(chunk_pkt + sizeof(rhdr), &seen.rush, sizeof(seen.rush));
                game_sock.SendTo(client.addr, chunk_pkt, sizeof(rhdr) + sizeof(seen.rush));
            }

            // 5c-quater. PKT_GADGET_CHUNK (30 Hz, deployed world gadgets + 0-count clear; for several people when something has changed)
            if (seen.gadgets_look != client.gadgets_look) {
                client.gadgets_look = seen.gadgets_look;
                client.gadgets_again = 3u;
            }
            const bool tell_gadgets = people == nullptr || is_initial || client.gadgets_again > 0u || client.snapshots_sent % 12u == 0u;
            if (client.gadgets_again > 0u) --client.gadgets_again;
            if (!tell_gadgets) {
            } else if (total_gadgets == 0u) {
                const uint16_t g_payload = static_cast<uint16_t>(sizeof(PktGadgetChunkHeader));
                PacketHeader ghdr{};
                ghdr.magic = kProtocolMagic;
                ghdr.version = kProtocolVersion;
                ghdr.type = static_cast<uint8_t>(PacketType::PKT_GADGET_CHUNK);
                ghdr.client_id = client.client_id;
                ghdr.payload_size = g_payload;

                PktGadgetChunkHeader gch{};
                gch.server_tick = server_tick;
                gch.total_items = 0u;
                gch.start_index = 0u;
                gch.count = 0u;

                std::memcpy(chunk_pkt, &ghdr, sizeof(ghdr));
                std::memcpy(chunk_pkt + sizeof(ghdr), &gch, sizeof(gch));
                game_sock.SendTo(client.addr, chunk_pkt, sizeof(ghdr) + g_payload);
            } else {
                for (uint16_t off = 0; off < total_gadgets; off = static_cast<uint16_t>(off + kMaxGadgetsPerChunk)) {
                    const uint16_t cnt = static_cast<uint16_t>(
                        std::min<uint32_t>(kMaxGadgetsPerChunk, total_gadgets - off));
                    const uint16_t g_payload = static_cast<uint16_t>(
                        sizeof(PktGadgetChunkHeader) + cnt * sizeof(NetDeployedGadget32));

                    PacketHeader ghdr{};
                    ghdr.magic = kProtocolMagic;
                    ghdr.version = kProtocolVersion;
                    ghdr.type = static_cast<uint8_t>(PacketType::PKT_GADGET_CHUNK);
                    ghdr.client_id = client.client_id;
                    ghdr.payload_size = g_payload;

                    PktGadgetChunkHeader gch{};
                    gch.server_tick = server_tick;
                    gch.total_items = total_gadgets;
                    gch.start_index = off;
                    gch.count = cnt;

                    std::memcpy(chunk_pkt, &ghdr, sizeof(ghdr));
                    std::memcpy(chunk_pkt + sizeof(ghdr), &gch, sizeof(gch));
                    std::memcpy(chunk_pkt + sizeof(ghdr) + sizeof(gch),
                                seen.gadgets.data() + off,
                                cnt * sizeof(NetDeployedGadget32));
                    game_sock.SendTo(client.addr, chunk_pkt, sizeof(ghdr) + g_payload);
                }
            }
        }

        // 5d. Where several people play everybody gets those near them and those they look at with every tick, the others less often
        if (people != nullptr) {
            SendPeople(client, *eyes.own, frame, server_tick, per_m, looks_there, is_initial);
        // PKT_SOLDIER_CHUNK (smooth staggered round-robin ~20 chunks/tick, or full burst on join)
        } else if (total_soldier_chunks > 0) {
            const uint32_t budget = is_initial ? kInitialBurstChunks : kSoldierChunksPerTick;
            const uint32_t to_send = std::min(total_soldier_chunks, budget);
            for (uint32_t k = 0; k < to_send; ++k) {
                const uint32_t chunk_id = client.soldier_chunk_cursor % total_soldier_chunks;
                client.soldier_chunk_cursor = (chunk_id + 1u) % total_soldier_chunks;

                const uint32_t start_idx = chunk_id * kMaxSoldiersPerChunk;
                const uint16_t cnt = static_cast<uint16_t>(
                    std::min<uint32_t>(kMaxSoldiersPerChunk, total_soldiers - start_idx));
                const uint16_t s_payload = static_cast<uint16_t>(
                    sizeof(PktSoldierChunkHeader) + cnt * sizeof(NetSoldier16));

                PacketHeader shdr{};
                shdr.magic = kProtocolMagic;
                shdr.version = kProtocolVersion;
                shdr.type = static_cast<uint8_t>(PacketType::PKT_SOLDIER_CHUNK);
                shdr.client_id = client.client_id;
                shdr.payload_size = s_payload;

                PktSoldierChunkHeader sch{};
                sch.server_tick = server_tick;
                sch.total_soldiers = static_cast<uint16_t>(total_soldiers);
                sch.start_index = static_cast<uint16_t>(start_idx);
                sch.count = cnt;
                sch.per_m = static_cast<uint8_t>(per_m);
                sch.looks = looks_there ? 1u : 0u;

                std::memcpy(chunk_pkt, &shdr, sizeof(shdr));
                std::memcpy(chunk_pkt + sizeof(shdr), &sch, sizeof(sch));
                std::memcpy(chunk_pkt + sizeof(shdr) + sizeof(sch),
                            packed_soldiers.data() + start_idx,
                            cnt * sizeof(NetSoldier16));
                game_sock.SendTo(client.addr, chunk_pkt, sizeof(shdr) + s_payload);
            }
        }

        // 5e. PKT_SCOREBOARD_SYNC (~6 Hz); TC's scoreboard comes with its HUD
        if (send_scoreboard && !tc) {
            PacketHeader sbhdr{};
            sbhdr.magic = kProtocolMagic;
            sbhdr.version = kProtocolVersion;
            sbhdr.type = static_cast<uint8_t>(PacketType::PKT_SCOREBOARD_SYNC);
            sbhdr.client_id = client.client_id;
            sbhdr.payload_size = sb_payload_size;
            std::memcpy(sb_pkt, &sbhdr, sizeof(sbhdr));
            game_sock.SendTo(client.addr, sb_pkt, sizeof(sbhdr) + sb_payload_size);
        }

        if (client.initial_burst_ticks > 0) --client.initial_burst_ticks;
        ++client.snapshots_sent;
    }
    for (auto& news : piece_news) --news.times;
    std::erase_if(piece_news, [](const PieceNews& n) { return n.times == 0u; });
}

} // namespace turncoat::net

#include "net_tc_hud.h"

namespace turncoat::net {

namespace {

template <class Io, class Hud> void VisitPart(HudPart part, Io& io, Hud& h) {
    switch (part) {
    case HudPart::Match: VisitMatch(io, h); break;
    case HudPart::Feed:  VisitFeed(io, h); break;
    case HudPart::Ride:  VisitRide(io, h); break;
    default:             VisitBoard(io, h); break;
    }
}

constexpr uint32_t kTicksASecond = 60u;

} // namespace

std::vector<uint8_t> WriteOwnState(const NetOwnHead& head, const PlayerHudState& hud) {
    HudWriter w;
    VisitHead(w, head);
    VisitFast(w, hud);
    return w.to.Done();
}

bool ReadOwnState(const uint8_t* bytes, size_t n, NetOwnHead& head, PlayerHudState& hud) {
    {
        HudReader r(bytes, n);
        NetOwnHead h;
        PlayerHudState scratch;
        VisitHead(r, h);
        VisitFast(r, scratch);
        if (!r.Done()) return false;
    }
    HudReader r(bytes, n);
    head = {};
    VisitHead(r, head);
    VisitFast(r, hud);
    return true;
}

std::vector<uint8_t> WriteHudPart(HudPart part, const PlayerHudState& hud, bool still) {
    HudWriter w;
    w.still = still;
    VisitPart(part, w, hud);
    return w.to.Done();
}

bool ReadHudPart(HudPart part, const uint8_t* bytes, size_t n, PlayerHudState& hud) {
    {
        HudReader r(bytes, n);
        PlayerHudState scratch;
        VisitPart(part, r, scratch);
        if (!r.Done()) return false;
    }
    HudReader r(bytes, n);
    VisitPart(part, r, hud);
    return true;
}

uint64_t LookOf(const std::vector<uint8_t>& bytes) {
    uint64_t h = 14695981039346656037ull;
    for (const uint8_t b : bytes) h = (h ^ b) * 1099511628211ull;
    return h;
}

void RunHudClocks(PlayerHudState& hud, float dt) {
    HudClocks run{ dt };
    VisitMatch(run, hud);
    VisitFeed(run, hud);
    VisitBoard(run, hud);
}

PlayerHudState HudForWatchers(const PlayerHudState& hud) {
    PlayerHudState out;
    const TcMatchHud& m = hud.tc;
    TcMatchHud& o = out.tc;
    out.player_alive = hud.player_alive;
    out.round_over = hud.round_over;
    out.winner_team = hud.winner_team;
    o.life = hud.player_alive ? TcLifeState::Alive : TcLifeState::Dead;
    o.active = m.active;
    o.mode = m.mode;
    o.side = m.side; // friend and foe are told as that player sees them
    o.name_set = m.name_set;
    o.people = m.people;
    o.round_time_sec = m.round_time_sec;
    o.preround_sec = m.preround_sec;
    std::copy(std::begin(m.tickets), std::end(m.tickets), std::begin(o.tickets));
    o.tickets_max = m.tickets_max;
    o.ticket_scale = m.ticket_scale;
    o.bleeding_teams = m.bleeding_teams;
    o.attackers = m.attackers;
    o.field_min = m.field_min;
    o.field_max = m.field_max;
    o.fuse_s = m.fuse_s;
    o.kill_rows = m.kill_rows;
    o.score_rows = m.score_rows;
    o.wheel_kinds = m.wheel_kinds;
    o.round_end = m.round_end;
    { // but not what is the player's own
        const TcRoundEnd& all = m.round_end;
        TcRoundEnd& e = o.round_end;
        e = {};
        e.active = all.active;
        e.winner_team = all.winner_team;
        CopyFixedStr(e.reason, sizeof(e.reason), all.reason);
        e.next_round_sec = all.next_round_sec;
        CopyFixedStr(e.best_squad, sizeof(e.best_squad), all.best_squad);
        e.best_squad_score = all.best_squad_score;
        for (size_t i = 0u; i < 3u; ++i) {
            CopyFixedStr(e.ace_name[i], sizeof(e.ace_name[i]), all.ace_name[i]);
            e.ace_score[i] = all.ace_score[i];
        }
        std::copy(std::begin(all.results), std::end(all.results), std::begin(e.results));
        e.display01 = all.display01;
        e.white01 = all.white01;
        e.black01 = all.black01;
        e.shown = all.shown;
        e.board_at = all.board_at;
        e.progress_at = all.progress_at;
        e.page_fade_s = all.page_fade_s;
    }
    for (const TcMessage& t : m.messages) if (t.yell) o.messages.push_back(t); // the server's own words are for everybody

    for (TcKillRow& r : o.kill_rows) r.by_you = r.by_squad = r.of_squad = r.you_died = false;
    for (TcScoreRow& r : o.score_rows) r.is_you = r.in_your_squad = false;
    return out;
}

bool HudPartsOut::Due(HudPart part, uint64_t look, uint32_t tick) {
    One& o = of_[static_cast<size_t>(part)];
    const uint32_t since = tick - o.tick;
    const bool news = o.sent == 0u || look != o.look;
    if (o.sent > 0u) {
        const uint32_t wait = news ? (part == HudPart::Board ? kTicksASecond : kTicksASecond / 10u)
                                   : (o.sent == 1u ? kTicksASecond / 6u : kTicksASecond);
        if (since < wait) return false;
    }
    o.sent = news ? uint8_t{ 1u } : uint8_t{ 2u };
    o.look = look;
    o.tick = tick;
    ++o.number;
    return true;
}

const std::vector<uint8_t>* HudPartsIn::Take(const uint8_t* payload, size_t n, HudPart& part) {
    PktHudPartHeader h{};
    if (n < sizeof(h)) return nullptr;
    std::memcpy(&h, payload, sizeof(h));
    if (h.kind >= kHudParts || h.bytes == 0u || h.bytes > kMaxHudPackets * kHudPacketBytes) return nullptr;
    const uint32_t packets = (h.bytes + kHudPacketBytes - 1u) / kHudPacketBytes;
    if (h.packets != packets || h.packet >= packets) return nullptr;
    const size_t from = static_cast<size_t>(h.packet) * kHudPacketBytes;
    const size_t len = std::min<size_t>(kHudPacketBytes, h.bytes - from);
    if (n != sizeof(h) + len) return nullptr;

    One& o = of_[h.kind];
    // Late ones are of no use any more. A number far off means that the counting has begun anew.
    const int32_t ahead = static_cast<int16_t>(h.number - o.done);
    if (o.any && ahead <= 0 && ahead > -256) return nullptr;
    if (o.have == 0u || o.number != h.number || o.bytes.size() != h.bytes) {
        const int32_t newer = static_cast<int16_t>(h.number - o.number);
        if (o.have != 0u && newer < 0 && newer > -256) return nullptr;
        o.number = h.number;
        o.have = 0u;
        o.bytes.assign(h.bytes, 0u);
    }
    std::memcpy(o.bytes.data() + from, payload + sizeof(h), len);
    o.have |= 1u << h.packet;
    if (o.have != (1u << packets) - 1u) return nullptr;
    o.have = 0u;
    o.done = h.number;
    o.any = true;
    part = static_cast<HudPart>(h.kind);
    return &o.bytes;
}

std::vector<uint8_t> WritePeopleMarks(const std::vector<uint8_t>& marks, uint32_t start, uint32_t tick) {
    PktPeopleMarksHeader h{};
    h.server_tick = tick;
    h.total = static_cast<uint16_t>(std::min<size_t>(marks.size(), 0xFFFFu));
    h.start = static_cast<uint16_t>(std::min<uint32_t>(start, h.total));
    h.count = static_cast<uint16_t>(std::min<uint32_t>(kMaxMarksPerPacket, static_cast<uint32_t>(h.total - h.start)));
    std::vector<uint8_t> out(sizeof(h) + (h.count + 7u) / 8u, uint8_t{ 0u });
    std::memcpy(out.data(), &h, sizeof(h));
    for (uint32_t i = 0u; i < h.count; ++i) {
        const uint8_t m = marks[h.start + i];
        if (m == 0u) continue;
        out[sizeof(h) + i / 8u] |= static_cast<uint8_t>(1u << (i % 8u));
        out.push_back(m);
    }
    return out;
}

bool ReadPeopleMarks(const uint8_t* payload, size_t n, std::vector<uint8_t>& marks) {
    PktPeopleMarksHeader h{};
    if (n < sizeof(h)) return false;
    std::memcpy(&h, payload, sizeof(h));
    if (h.total > kMaxSoldiers || h.count > kMaxMarksPerPacket || h.start + h.count > h.total) return false;
    const size_t bits = (h.count + 7u) / 8u;
    if (n < sizeof(h) + bits) return false;
    const uint8_t* const is_set = payload + sizeof(h);
    size_t set = 0u;
    for (size_t i = 0u; i < bits; ++i) set += static_cast<size_t>(std::popcount(is_set[i]));
    if (n != sizeof(h) + bits + set || (h.count % 8u != 0u && (is_set[bits - 1u] >> (h.count % 8u)) != 0u)) return false;
    marks.resize(h.total, uint8_t{ 0u });
    const uint8_t* next = is_set + bits;
    for (uint32_t i = 0u; i < h.count; ++i) marks[h.start + i] = ((is_set[i / 8u] >> (i % 8u)) & 1u) != 0u ? *next++ : uint8_t{ 0u };
    return true;
}

} // namespace turncoat::net

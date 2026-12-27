#pragma once

// What TC's HUD shows, on its way from the server to the one who plays there. Every group of fields has one visitor. The
// writer, the reader, the clocks that run on between two packets and the tests all go through it, so nothing can be written
// one way and read another. The reader refuses whatever is out of its range.

#include "net_protocol.h"

#include <array>
#include <vector>

namespace turncoat::net {

// Bits needed for 0..most
constexpr uint32_t BitsFor(uint64_t most) { return static_cast<uint32_t>(std::bit_width(most)); }

class BitWriter {
public:
    void Put(uint32_t v, uint32_t bits) {
        acc_ |= (static_cast<uint64_t>(v) & ((1ull << bits) - 1ull)) << fill_;
        for (fill_ += bits; fill_ >= 8u; fill_ -= 8u, acc_ >>= 8u) bytes_.push_back(static_cast<uint8_t>(acc_));
    }
    const std::vector<uint8_t>& Done() {
        if (fill_ > 0u) bytes_.push_back(static_cast<uint8_t>(acc_));
        fill_ = 0u;
        acc_ = 0u;
        return bytes_;
    }
    void Clear() { bytes_.clear(); fill_ = 0u; acc_ = 0u; }

private:
    std::vector<uint8_t> bytes_;
    uint64_t acc_ = 0u;
    uint32_t fill_ = 0u;
};

class BitReader {
public:
    BitReader(const uint8_t* bytes, size_t n) : at_(bytes), end_(bytes + n) {}
    uint32_t Get(uint32_t bits) {
        for (; fill_ < bits; fill_ += 8u) {
            if (at_ == end_) { short_ = true; return 0u; }
            acc_ |= static_cast<uint64_t>(*at_++) << fill_;
        }
        const uint32_t v = static_cast<uint32_t>(acc_ & ((1ull << bits) - 1ull));
        acc_ >>= bits;
        fill_ -= bits;
        return v;
    }
    bool Short() const { return short_; }
    bool AtEnd() const { return !short_ && at_ == end_ && acc_ == 0u; }

private:
    const uint8_t* at_;
    const uint8_t* end_;
    uint64_t acc_ = 0u;
    uint32_t fill_ = 0u;
    bool short_ = false;
};

struct HudWriter {
    static constexpr bool kReads = false;
    BitWriter to;
    bool still = false; // without what moves by itself: two of these are equal as long as there is nothing new to tell

    void Flag(bool b) { to.Put(b ? 1u : 0u, 1u); }
    template <class T> void Whole(const T& v, int64_t least, int64_t most) {
        to.Put(static_cast<uint32_t>(std::clamp<int64_t>(static_cast<int64_t>(v), least, most) - least), BitsFor(static_cast<uint64_t>(most - least)));
    }
    template <class E> void Kind(const E& e, uint32_t count) { Whole(static_cast<uint8_t>(e), 0, static_cast<int64_t>(count) - 1); }
    // `least` and so many steps more. Not more than 22 bits, a float has no more to give.
    void Real(float v, float least, float step, uint32_t bits) {
        const float q = std::isfinite(v) ? (v - least) / step : 0.0f;
        to.Put(static_cast<uint32_t>(std::lround(clamp_val(q, 0.0f, static_cast<float>((1u << bits) - 1u)))), bits);
    }
    void Exact(float v, float least, float most) { to.Put(std::bit_cast<uint32_t>(std::isfinite(v) ? clamp_val(v, least, most) : least), 32u); }
    void Share(float v) { Real(v, 0.0f, 1.0f / 255.0f, 8u); }
    // Below 0 = there is none
    void Maybe(float v, float step, uint32_t bits) {
        Flag(v >= 0.0f);
        if (v >= 0.0f) Real(v, 0.0f, step, bits);
    }
    void Turn(float rad) { Real(rad - kTwoPi * std::floor(rad / kTwoPi), 0.0f, kTwoPi / 65535.0f, 16u); }
    void Place(const Vec3& p) {
        Real(p.x, -2048.0f, 1.0f / 16.0f, 16u);
        Real(p.y, -2048.0f, 1.0f / 16.0f, 16u);
        Real(p.z, -2048.0f, 1.0f / 16.0f, 16u);
    }
    template <size_t N> void Text(const char (&s)[N]) {
        size_t n = 0u;
        while (n + 1u < N && s[n] != '\0') ++n;
        Whole(n, 0, static_cast<int64_t>(N) - 1);
        for (size_t i = 0u; i < n; ++i) to.Put(static_cast<uint8_t>(s[i]), 8u);
    }
    template <class V, class F> void List(const std::vector<V>& v, uint32_t most, F&& each) {
        const size_t n = std::min<size_t>(v.size(), most);
        Whole(n, 0, most);
        for (size_t i = 0u; i < n; ++i) each(v[i]);
    }
    // Seconds that go on by themselves: runs > 0 up, < 0 down to nothing
    void Clock(float v, int runs, float step, uint32_t bits) {
        (void)runs;
        if (!still) Real(v, 0.0f, step, bits);
    }
    // What moves all the time: sent along, but no reason for sending
    template <class F> void Loose(F&& f) { if (!still) f(); }
};

struct HudReader {
    static constexpr bool kReads = true;
    BitReader from;
    bool ok = true;

    HudReader(const uint8_t* bytes, size_t n) : from(bytes, n) {}
    bool Done() const { return ok && from.AtEnd(); }

    uint32_t Get(uint32_t bits) {
        const uint32_t v = ok ? from.Get(bits) : 0u;
        if (from.Short()) ok = false;
        return ok ? v : 0u;
    }
    void Flag(bool& b) { b = Get(1u) != 0u; }
    template <class T> void Whole(T& v, int64_t least, int64_t most) {
        const int64_t q = Get(BitsFor(static_cast<uint64_t>(most - least)));
        if (q > most - least) ok = false;
        v = static_cast<T>(ok ? least + q : least);
    }
    template <class E> void Kind(E& e, uint32_t count) {
        uint8_t v = 0u;
        Whole(v, 0, static_cast<int64_t>(count) - 1);
        e = static_cast<E>(v);
    }
    void Real(float& v, float least, float step, uint32_t bits) { v = least + static_cast<float>(Get(bits)) * step; }
    void Exact(float& v, float least, float most) {
        v = std::bit_cast<float>(Get(32u));
        if (!(v >= least && v <= most)) { // neither does NaN pass
            ok = false;
            v = least;
        }
    }
    void Share(float& v) { Real(v, 0.0f, 1.0f / 255.0f, 8u); }
    void Maybe(float& v, float step, uint32_t bits) {
        bool there = false;
        Flag(there);
        v = -1.0f;
        if (there) Real(v, 0.0f, step, bits);
    }
    void Turn(float& rad) { Real(rad, 0.0f, kTwoPi / 65535.0f, 16u); }
    void Place(Vec3& p) {
        Real(p.x, -2048.0f, 1.0f / 16.0f, 16u);
        Real(p.y, -2048.0f, 1.0f / 16.0f, 16u);
        Real(p.z, -2048.0f, 1.0f / 16.0f, 16u);
    }
    template <size_t N> void Text(char (&s)[N]) {
        size_t n = 0u;
        Whole(n, 0, static_cast<int64_t>(N) - 1);
        std::memset(s, 0, N);
        for (size_t i = 0u; i < n && ok; ++i) {
            const uint8_t c = static_cast<uint8_t>(Get(8u));
            s[i] = static_cast<char>((c < 0x20u && c != '\n') || c == 0x7Fu ? ' ' : c);
        }
    }
    template <class V, class F> void List(std::vector<V>& v, uint32_t most, F&& each) {
        size_t n = 0u;
        Whole(n, 0, most);
        v.assign(ok ? n : 0u, V{});
        for (size_t i = 0u; i < v.size() && ok; ++i) each(v[i]);
    }
    void Clock(float& v, int runs, float step, uint32_t bits) {
        (void)runs;
        Real(v, 0.0f, step, bits);
    }
    template <class F> void Loose(F&& f) { f(); }
};

// Lets the clocks run on until the next packet comes
struct HudClocks {
    static constexpr bool kReads = false;
    float dt = 0.0f;

    void Flag(const bool&) {}
    template <class T> void Whole(const T&, int64_t, int64_t) {}
    template <class E> void Kind(const E&, uint32_t) {}
    void Real(const float&, float, float, uint32_t) {}
    void Exact(const float&, float, float) {}
    void Share(const float&) {}
    void Maybe(const float&, float, uint32_t) {}
    void Turn(const float&) {}
    void Place(const Vec3&) {}
    template <size_t N> void Text(const char (&)[N]) {}
    template <class V, class F> void List(std::vector<V>& v, uint32_t, F&& each) { for (V& e : v) each(e); }
    void Clock(float& v, int runs, float, uint32_t) { v = runs > 0 ? v + dt : std::max(0.0f, v - dt); }
    template <class F> void Loose(F&& f) { f(); }
};

// ---- the fields -----------------------------------------------------------------------------------------------------------

constexpr int64_t kMostTeam = 4;      // 1 and 2, or the four sides of a squad deathmatch
constexpr int64_t kMostCount = 0xFFFF;
constexpr int64_t kMostPoints = 0x7FFFFFFF;

template <class Io, class T> void VisitTags(Io& io, T& t) {
    io.Whole(t.left, 0, 0xFFFF);
    io.Whole(t.right, 0, 0xFFFF);
    io.Kind(t.kind, static_cast<uint32_t>(TcTagKind::Count));
    io.Flag(t.human);
}

template <class Io, class T> void VisitSpawn(Io& io, T& s) {
    io.Kind(s.kind, 7u);
    io.Whole(s.ref, INT32_MIN, INT32_MAX);
    io.Text(s.label);
    io.Loose([&] { io.Place(s.pos); });
    io.Flag(s.available);
    io.Text(s.reason);
    io.Flag(s.wait);
}

template <class Io, class T> void VisitMate(Io& io, T& q) {
    io.Text(q.name);
    io.Whole(q.soldier, INT32_MIN, INT32_MAX);
    io.Whole(q.cls, 0, 3);
    io.Whole(q.spec, 0, 15);
    io.Kind(q.life, 4u);
    io.Flag(q.leader);
    io.Flag(q.is_you);
    io.Flag(q.spy);
    io.Whole(q.rides, 0, 2);
    io.Flag(q.in_combat);
    io.Loose([&] {
        io.Share(q.hp01);
        io.Place(q.pos);
    });
    io.Clock(q.respawn_sec, -1, 0.05f, 12u);
}

template <class Io, class T> void VisitSquad(Io& io, T& q) {
    io.Whole(q.id, 0, 255);
    io.Whole(q.players, 0, 255);
    io.Flag(q.locked);
}

template <class Io, class T> void VisitSpy(Io& io, T& s) {
    io.Flag(s.allowed);
    io.Flag(s.on);
    io.Flag(s.company);
    io.Flag(s.covered);
    io.Flag(s.beacon);
    io.Flag(s.beacon_left);
    io.Whole(s.guests, 0, 255);
    io.Real(s.doubter_m, -1.0f, 0.25f, 8u);
    io.Real(s.doubter_deg, -180.0f, 1.0f, 9u);
    io.Text(s.as);
    io.Text(s.who);
    io.Flag(s.overrule);
}

template <class Io, class T> void VisitKillRow(Io& io, T& r) {
    io.Text(r.killer);
    io.Text(r.weapon);
    io.Text(r.victim);
    io.Whole(r.killer_team, 0, kMostTeam);
    io.Whole(r.victim_team, 0, kMostTeam);
    io.Flag(r.headshot);
    io.Flag(r.by_you);
    io.Flag(r.by_squad);
    io.Flag(r.of_squad);
    io.Flag(r.you_died);
    io.Flag(r.killer_ai);
    io.Flag(r.victim_ai);
    io.Flag(r.passed);
    io.Clock(r.age_sec, 1, 0.02f, 12u);
}

template <class Io, class T> void VisitMessage(Io& io, T& m) {
    io.Text(m.id);
    io.Text(m.text);
    io.Flag(m.yell);
    io.Kind(m.tone, 4u);
    io.Clock(m.age_sec, 1, 0.02f, 14u);
    io.Real(m.life_sec, 0.0f, 0.02f, 14u);
}

template <class Io, class T> void VisitObjectives(Io& io, T& o) {
    io.Whole(o.number, 0, 0xFFFFFFFFll);
    io.Clock(o.age_sec, 1, 0.02f, 14u);
    io.Real(o.stay_sec, 0.0f, 0.02f, 14u);
    io.Real(o.done_sec, 0.0f, 0.02f, 14u);
    io.List(o.lines, 4u, [&](auto& l) {
        io.Text(l.id);
        io.Text(l.text);
        io.Flag(l.sub);
        io.Flag(l.done);
        io.Flag(l.was_done);
    });
}

template <class Io, class T> void VisitTooltip(Io& io, T& t) {
    io.Whole(t.number, 0, 0xFFFFFFFFll);
    for (size_t i = 0u; i < 2u; ++i) {
        io.Text(t.key[i]);
        io.Text(t.id[i]);
        io.Text(t.text[i]);
    }
    io.Clock(t.age_sec, 1, 0.02f, 12u);
    io.Real(t.life_sec, 0.0f, 0.02f, 12u);
}

template <class Io, class T> void VisitReward(Io& io, T& r) {
    io.Whole(r.number, 0, 0xFFFFFFFFll);
    io.Kind(r.look, 4u);
    io.Clock(r.age_sec, 1, 0.02f, 12u);
    io.Text(r.picture);
    io.Text(r.name);
    io.Whole(r.points, 0, kMostPoints);
    VisitTags(io, r.tags);
    io.Whole(r.tags_in_all, 0, kMostPoints);
    io.Whole(r.tags_of_theirs, 0, kMostPoints);
    io.Whole(r.tags_of_kind, 0, kMostPoints);
}

template <class Io, class T> void VisitKillCard(Io& io, T& k) {
    io.Flag(k.active);
    io.Kind(k.own_fault, 3u);
    VisitTags(io, k.tags);
    io.Text(k.name);
    io.Whole(k.team, 0, kMostTeam);
    io.Whole(k.cls, 0, 3);
    io.Whole(k.rank, 0, 255);
    io.Text(k.weapon);
    io.Text(k.attachments);
    io.Whole(k.primary_weapon_id, 0, 255);
    io.Whole(k.optic, 0, 255);
    io.Whole(k.slot2, 0, 255);
    io.Whole(k.slot3, 0, 255);
    io.Real(k.hp, 0.0f, 0.25f, 10u);
    io.Real(k.dist_m, 0.0f, 0.1f, 15u);
    io.Flag(k.headshot);
    io.Whole(k.you_killed_them, 0, kMostCount);
    io.Whole(k.they_killed_you, 0, kMostCount);
    io.Flag(k.nemesis);
    io.Text(k.model);
}

template <class Io, class T> void VisitScoreRow(Io& io, T& r) {
    io.Text(r.name);
    io.Text(r.clan);
    io.Whole(r.place, 0, 0xFFFF);
    io.Whole(r.team, 0, kMostTeam);
    io.Whole(r.squad, 0, 255);
    io.Whole(r.cls, 0, 3);
    io.Whole(r.rank, 0, 255);
    io.Flag(r.alive);
    io.Flag(r.is_you);
    io.Flag(r.in_your_squad);
    io.Flag(r.is_human);
    io.Flag(r.is_ai);
    io.Whole(r.kills, 0, kMostCount);
    io.Whole(r.deaths, 0, kMostCount);
    io.Whole(r.ping, 0, 999);
    io.Whole(r.score, -0x40000, 0xBFFFF);
    io.Whole(r.level, 0, 63);
}

template <class Io, class T> void VisitAward(Io& io, T& a) {
    io.Kind(a.look, 4u);
    io.Kind(a.kind, static_cast<uint32_t>(TcRoundGain::Count));
    io.Text(a.picture);
    io.Text(a.name);
    io.Text(a.text);
    io.Whole(a.times, 0, kMostCount);
    io.Whole(a.in_all, 0, kMostPoints);
    io.Whole(a.points, 0, kMostPoints);
    io.Whole(a.by, 0, 255);
    io.Whole(a.of, 0, 255);
    io.Whole(a.item, 0, 255);
    io.Whole(a.value, 0, 255);
    io.Whole(a.need, 0, kMostPoints);
    io.Text(a.category);
    io.Text(a.source);
}

// What the server is set to: NORMAL, HARDCORE ...
template <class Io, class T> void VisitServerRules(Io& io, T& s) {
    for (size_t i = 0u; i < kTcRules; ++i) io.Whole(s.v[i], kTcRuleInfo[i].least, kTcRuleInfo[i].most);
}

// These groups go out when something in them has changed, each in as many packets as it takes
enum class HudPart : uint8_t { Match = 0, Feed = 1, Board = 2, Ride = 3, Count = 4 };
constexpr size_t kHudParts = static_cast<size_t>(HudPart::Count);

// The match, the squad, where one may appear, orders and the names of things
template <class Io, class Hud> void VisitMatch(Io& io, Hud& h) {
    auto& m = h.tc;
    io.Whole(m.mode, 0, static_cast<int64_t>(GameMode::Count) - 1);
    io.Whole(m.name_set, 0, 0xFFFFFFFFll);
    io.List(m.people, 64u, [&](auto& p) {
        io.Whole(p.who, 0, static_cast<int64_t>(kMaxSoldiers));
        io.Text(p.name);
        io.Kind(p.mind, static_cast<uint32_t>(TcPlayedBy::Count));
    });
    VisitSpy(io, m.spy);
    io.Whole(m.tickets_max, 0, 0xFFFFF);
    io.Exact(m.ticket_scale, 0.0f, 100000.0f);
    io.Whole(m.attackers, 0, kMostTeam);
    io.Text(m.reviver);
    io.List(m.spawns, 64u, [&](auto& s) { VisitSpawn(io, s); });
    for (auto* v : { &m.field_min, &m.field_max }) {
        io.Exact(v->x, -100000.0f, 100000.0f);
        io.Exact(v->y, -100000.0f, 100000.0f);
    }
    io.Exact(m.low_ammo01, 0.0f, 1.0f);
    io.Exact(m.fuse_s, 0.0f, 100000.0f);
    io.Clock(m.base_opens_sec, -1, 0.02f, 14u);
    io.Whole(m.specialization, 0, static_cast<int64_t>(TcSpecialization::Count) - 1);
    io.Whole(m.squad_specs, 0, 255);
    io.Whole(m.squad_id, 0, 255);
    io.Text(m.squad_name);
    io.List(m.squad, 16u, [&](auto& q) { VisitMate(io, q); });
    io.List(m.squads, 64u, [&](auto& q) { VisitSquad(io, q); });
    io.Whole(m.rank, 0, 255);
    io.Text(m.rank_name);
    io.Whole(m.career_score, 0, kMostPoints);
    io.Loose([&] { io.Share(m.rank01); });
    io.Whole(m.kill_streak, 0, kMostCount);

    auto& o = h.squad_order;
    io.Kind(o.type, 4u);
    io.Loose([&] { io.Place(o.target_pos); });
    io.Whole(o.target_cp_idx, -1, kMaxWireControlPoints - 1);
    io.Text(o.target_name);
    io.Loose([&] { io.Whole(o.obeying_count, 0, kMostCount); });
    io.Clock(o.banner_timer, -1, 0.02f, 12u);

    io.Text(h.gadget_label);
    io.Text(h.attachment_summary);
    io.Text(h.sidearm_name);
    io.Text(h.primary_name);
    io.Text(h.veh_secondary_label);
    io.Text(h.gadget_status_banner);
    io.Clock(h.gadget_status_timer, -1, 0.02f, 12u);
    io.Whole(m.side, 0, kMostTeam);
    VisitServerRules(io, m.server);
    io.Kind(m.thrown_out, 3u);
    auto& g = m.gun;
    io.List(g.list, 32u, [&](auto& w) {
        io.Whole(w.held, 0, 3);
        io.Whole(w.id, 0, 127);
    });
    io.Whole(g.level, 0, 31);
    io.Whole(g.kills, 0, 1023);
    io.Whole(g.needed, 0, 1023);
    io.Whole(g.best, 0, 31);
    io.Flag(g.leads);
    io.Whole(g.moved, -1, 1);
    io.Clock(g.moved_s, 1, 0.02f, 9u);
}

// Who killed whom, points, messages and the card of one's killer
template <class Io, class Hud> void VisitFeed(Io& io, Hud& h) {
    auto& m = h.tc;
    io.List(m.kill_rows, kMostKillRows, [&](auto& r) { VisitKillRow(io, r); });
    io.List(m.messages, 8u, [&](auto& t) { VisitMessage(io, t); });
    VisitObjectives(io, m.objectives);
    VisitTooltip(io, m.tooltip);
    VisitReward(io, m.reward);
    VisitKillCard(io, m.kill_card);
    io.Whole(h.tc_score_count, 0, 5);
    for (uint8_t i = 0u; i < h.tc_score_count && i < 5u; ++i) {
        auto& e = h.tc_score_events[i];
        io.Text(e.label);
        io.Whole(e.points, -0x40000000ll, 0x3FFFFFFF);
        io.Flag(e.is_bonus);
        io.Clock(e.age_sec, 1, 0.02f, 12u);
    }
    io.Whole(h.tc_streak_points, -0x40000000ll, 0x3FFFFFFF);
    io.Clock(h.tc_streak_timer, -1, 0.02f, 12u);
    io.Text(h.tc_last_victim);
    io.Text(h.tc_last_weapon);
    io.Flag(h.tc_kill_was_headshot);
    io.Clock(h.tc_kill_banner_timer, -1, 0.02f, 12u);
    io.Text(h.killer_weapon);
    io.Text(h.killer_kit);
    io.Share(h.killer_hp_frac);
    io.Real(h.killer_dist_m, 0.0f, 0.1f, 15u);
    io.Flag(h.killer_headshot);
}

// The scoreboard and how the round ended
template <class Io, class Hud> void VisitBoard(Io& io, Hud& h) {
    auto& m = h.tc;
    io.List(m.score_rows, 128u, [&](auto& r) { VisitScoreRow(io, r); });
    io.List(m.squad_rows, 4u, [&](auto& r) { VisitScoreRow(io, r); }); // the player's own squad
    for (auto* n : { &m.gun.ours, &m.gun.theirs }) io.List(*n, 32u, [&](auto& on) { io.Whole(on, 0, 255); });
    auto& e = m.round_end;
    io.Flag(e.active);
    if (!e.active) {
        if constexpr (Io::kReads) e = {};
        return;
    }
    io.Whole(e.winner_team, 0, kMostTeam);
    io.Text(e.reason);
    io.Clock(e.next_round_sec, -1, 0.05f, 14u);
    io.Text(e.best_squad);
    io.Whole(e.best_squad_score, INT32_MIN, INT32_MAX);
    for (size_t i = 0u; i < 3u; ++i) {
        io.Text(e.ace_name[i]);
        io.Whole(e.ace_score[i], INT32_MIN, INT32_MAX);
    }
    io.Whole(e.your_score, INT32_MIN, INT32_MAX);
    io.Whole(e.your_kills, 0, kMostPoints);
    io.Whole(e.your_deaths, 0, kMostPoints);
    io.Whole(e.your_tags, 0, kMostPoints);
    io.List(e.awards, 32u, [&](auto& a) { VisitAward(io, a); });
    for (auto& r : e.results) io.Whole(r, 0, kMostPoints);
    io.Text(e.best_gun);
    io.Text(e.best_gun_name);
    io.Whole(e.best_gun_kills, 0, kMostPoints);
    io.Whole(e.best_streak, 0, kMostPoints);
    io.Whole(e.best_feud, 0, kMostPoints);
    io.Real(e.longest_headshot_m, 0.0f, 0.1f, 15u);
    io.Real(e.played_sec, 0.0f, 0.5f, 18u);
    io.Whole(e.award_score, 0, kMostPoints);
    // TcRoundEnd::career, classes and vehicles stay behind: a server counts for nobody's career
    io.Real(e.board_at, 0.0f, 0.05f, 12u);
    io.Real(e.progress_at, 0.0f, 0.05f, 12u);
    io.Real(e.page_fade_s, 0.0f, 0.05f, 8u);
}

// The eyes and the feet: 2 mm, so that nothing trembles in front of the camera
template <class Io, class V> void VisitPoint(Io& io, V& p) {
    for (auto* f : { &p.x, &p.y, &p.z }) io.Real(*f, -2048.0f, 1.0f / 512.0f, 21u);
}

// What kinds of vehicles there are, and the one they sit in as long as it stays the same
template <class Io, class Hud> void VisitRide(Io& io, Hud& h) {
    auto& w = h.tc.wheel;
    io.List(h.tc.wheel_kinds, kMaxVehicles, [&](auto& k) { io.Whole(k, 0, 63); });
    io.Text(w.name);
    io.Whole(w.armour, 0, 63);
    io.Flag(w.air);
    io.Real(w.disabled_at, 0.0f, 1.0f / 1023.0f, 10u);
    io.List(w.seats, 8u, [&](auto& s) {
        io.Whole(s.who, 0, 3);
        io.Whole(s.role, 0, 2);
        io.Text(s.name);
    });
}

// ... and what moves on its display
template <class Io, class W> void VisitWheel(Io& io, W& w) {
    io.Whole(w.seat, 0, 7);
    io.Flag(w.disabled);
    io.Flag(w.mended);
    io.Real(w.health01, 0.0f, 1.0f / 1023.0f, 10u);
    io.List(w.guns, 6u, [&](auto& g) {
        io.Whole(g.kind, 0, 15);
        for (auto* b : { &g.in_hand, &g.second, &g.jammed, &g.guided, &g.heavy }) io.Flag(*b);
        io.Whole(g.magazine, 0, 4095);
        io.Whole(g.rounds, -1, 4094);
        io.Maybe(g.heat01, 1.0f / 255.0f, 8u);
        io.Maybe(g.reload01, 1.0f / 255.0f, 8u);
    });
    io.Whole(w.counter, 0, 2);
    if (w.counter != 0u) {
        io.Share(w.counter01);
        io.Whole(w.counter_left, 0, 255);
    }
    io.Flag(w.aims);
    if (w.aims) {
        VisitPoint(io, w.aim_at);
        io.Real(w.aim_m, 0.0f, 0.25f, 12u);
        io.Real(w.spread_deg, 0.0f, 0.01f, 12u);
    }
    bool locks = w.lock01 > 0.0f;
    io.Flag(locks);
    if (locks) {
        io.Share(w.lock01);
        VisitPoint(io, w.lock_at);
    } else if constexpr (Io::kReads) {
        w.lock01 = 0.0f;
    }
    io.Whole(w.warning, 0, 2);
    io.Turn(w.heading);
    io.Real(w.turret, -kPi, kTwoPi / 65535.0f, 16u);
    io.Real(w.speed_kmh, 0.0f, 0.5f, 13u);
    io.Real(w.alt_m, 0.0f, 0.25f, 14u);
}

// Goes out with every snapshot: what one watches while playing
template <class Io, class Hud> void VisitFast(Io& io, Hud& h) {
    auto& m = h.tc;
    io.Flag(m.in_scene);
    io.Flag(m.hurt_by_nobody);
    io.Real(m.round_time_sec, 0.0f, 0.05f, 20u);
    io.Real(m.preround_sec, 0.0f, 0.02f, 14u);
    for (auto& t : m.tickets) io.Whole(t, 0, 0xFFFF);
    io.Whole(m.bleeding_teams, 0, 15);
    io.Whole(m.capture_cp, -1, kMaxWireControlPoints - 1);
    io.Kind(m.capture_state, 6u);
    if (m.capture_state != TcCaptureState::None) {
        io.Real(m.capture01, 0.0f, 1.0f / 1023.0f, 10u);
        io.Whole(m.capture_team, 0, kMostTeam);
        io.Whole(m.capture_friends, 0, 255);
        io.Whole(m.capture_enemies, 0, 255);
    }
    io.Maybe(m.out_of_bounds_sec, 0.02f, 14u);
    io.Kind(m.life, 4u);
    io.Flag(h.player_alive);
    io.Real(h.death_timer, 0.0f, 0.02f, 12u);
    io.Flag(h.round_over);
    io.Whole(h.winner_team, 0, kMostTeam);
    io.Real(m.man_down_sec, 0.0f, 0.02f, 14u);
    io.Real(m.respawn_sec, 0.0f, 0.02f, 14u);
    io.Real(m.spawn_protect_sec, 0.0f, 0.02f, 14u);
    bool spying = m.spy.on || m.spy.company;
    io.Flag(spying);
    if (spying) {
        io.Share(m.spy.wonder01);
        io.Real(m.spy.back_sec, 0.0f, 0.02f, 14u);
    } else if constexpr (Io::kReads) {
        m.spy.wonder01 = m.spy.back_sec = 0.0f;
    }
    io.Flag(m.goggles.on);
    if (m.goggles.on) {
        io.Whole(m.goggles.who, -1, 0x3FFE);
        io.Real(m.goggles.dist_m, 0.0f, 0.25f, 9u);
        io.Share(m.goggles.odds01);
        io.Whole(m.goggles.eyes, 0, 255);
        io.Whole(m.goggles.ears, 0, 255);
        io.Whole(m.goggles.coming, 0, 255);
        io.Flag(m.goggles.back);
        io.Flag(m.goggles.runs);
        io.Text(m.goggles.name);
        for (auto& w : m.goggles.watchers) io.Whole(w, -1, 0x3FFE);
    } else if constexpr (Io::kReads) {
        m.goggles = TcGogglesHud{};
    }

    // What is in the hands
    io.Kind(m.fire_mode, 5u);
    io.Whole(m.fire_mode_count, 0, 7);
    io.Whole(m.tube, -1, 62);
    io.Whole(m.bolt, 0, kCrossbowBolts - 1);
    io.Whole(m.bolts, 0, kAllCrossbowBolts);
    io.Whole(m.mags_left, 0, 1023);
    io.Flag(m.light_on);
    io.Flag(m.bipod_ready);
    io.Share(m.breath01);
    io.Maybe(m.crosshair_spread_deg, 0.01f, 13u);
    io.Flag(m.on_friend);
    io.Flag(m.launcher_under_gun);
    io.Whole(h.primary_ammo, 0, kMostCount);
    io.Whole(h.primary_reserve, 0, kMostCount);
    io.Share(h.weapon_ready_blend);
    io.Share(h.move_speed_norm);
    io.Share(h.knife_swing01);
    io.Share(h.repair_target_hp_frac);

    // What it does to one
    io.Flag(h.hitmarker_headshot);
    io.Flag(h.hitmarker_vehicle);
    io.Flag(h.hitmarker_heavy);
    io.Share(h.damage_punch_intensity);
    io.Share(h.near_miss_flash);
    io.Share(h.suppression);
    io.Share(h.night_eyes);
    io.Share(h.injury_pink_amount);
    io.Share(h.injury_grey_desat);
    io.Share(h.death_fall_progress);
    io.Flag(h.waiting_for_medic);
    io.Real(h.medic_nearest_dist_m, 0.0f, 0.25f, 12u);
    io.Real(h.medic_revived_banner_timer, 0.0f, 0.02f, 12u);
    io.Flag(h.player_is_spotted);
    io.Whole(h.spotted_enemy_count, 0, kMostCount);

    // How one stands
    io.Flag(h.prone);
    io.Flag(h.crouched);
    io.Flag(h.sprinting);
    io.Flag(h.on_ladder);
    io.Flag(h.parachuting);
    io.Flag(h.can_deploy_parachute);
    io.Flag(h.swimming);
    io.Real(h.water_depth, 0.0f, 0.02f, 10u);
    bool aboard = h.in_vehicle_idx >= 0;
    io.Flag(aboard);
    if (aboard) {
        io.Share(h.vehicle_hp_frac);
        io.Whole(h.vehicle_seat, 0, 7);
        io.Whole(h.vehicle_cam_mode, 0, 3);
        io.Flag(h.vehicle_third_person);
        io.Whole(h.flir_mode, 0, 2);
        io.Whole(h.veh_primary_ammo, 0, kMostCount);
        io.Whole(h.veh_primary_ammo_max, 0, kMostCount);
        io.Whole(h.veh_secondary_ammo, 0, kMostCount);
        io.Whole(h.veh_secondary_ammo_max, 0, kMostCount);
        io.Whole(h.in_vehicle_idx, 0, static_cast<int64_t>(kMaxVehicles) - 1);
        io.Flag(m.wheel.on);
        if (m.wheel.on) VisitWheel(io, m.wheel);
        if constexpr (Io::kReads) m.wheel.third_person = h.vehicle_third_person;
    } else if constexpr (Io::kReads) {
        h.in_vehicle_idx = -1;
        m.wheel = TcWheelHud{};
    }

    // What lies and flies about, and what may be done here
    io.List(m.grenades, 16u, [&](auto& g) {
        io.Place(g.pos);
        io.Real(g.dist_m, 0.0f, 0.05f, 10u);
    });
    io.List(m.downed, 16u, [&](auto& d) {
        io.Place(d.pos);
        io.Share(d.left01);
        io.Flag(d.squad);
        io.Flag(d.leader);
    });
    io.Flag(m.can_revive);
    io.Maybe(m.leader_sec, 0.02f, 9u);
    io.Kind(m.hint, 5u);
    io.Kind(m.interact.kind, 8u);
    if (m.interact.kind != TcInteractKind::None) {
        io.Text(m.interact.text);
        io.Share(m.interact.progress01);
        io.Flag(m.interact.there);
        if (m.interact.there) {
            io.Place(m.interact.pos);
            io.Whole(m.interact.cls, 0, 3);
            io.Whole(m.interact.weapon, 0, 0xFFFF);
        }
    }

    // The screens of things steered from afar, and what a launcher locks on to
    io.Kind(m.remote, 6u);
    if (m.remote != TcRemoteView::None) {
        auto& r = m.remote_state;
        io.Real(m.remote_range_m, 0.0f, 0.1f, 15u);
        io.Real(m.remote_limit_m, 0.0f, 0.1f, 15u);
        io.Real(r.age, 0.0f, 0.02f, 15u);
        io.Share(r.health01);
        io.Share(r.heat01);
        io.Share(r.near01);
        io.Place(r.at);
        io.Turn(r.yaw);
        io.Turn(r.stands_yaw);
        io.Flag(r.smoke);
        io.Share(r.load01);
        io.Place(r.aim);
        io.Real(r.radius_m, 0.0f, 0.05f, 12u);
        io.Real(r.aside_deg, 0.0f, 0.05f, 13u);
        io.List(r.strikes, static_cast<uint32_t>(kMostStrikes), [&](auto& s) {
            io.Place(s.at);
            io.Real(s.age, 0.0f, 0.05f, 6u);
        });
    }
    bool locks = m.lock01 > 0.0f;
    io.Flag(locks);
    if (locks) {
        io.Share(m.lock01);
        io.Place(m.lock_at);
        io.Flag(m.lock_by_laser);
    } else if constexpr (Io::kReads) {
        m.lock01 = 0.0f;
    }

    // On the way to the results
    io.Flag(m.round_end.active);
    if (m.round_end.active) {
        io.Share(m.round_end.display01);
        io.Share(m.round_end.white01);
        io.Share(m.round_end.black01);
        io.Flag(m.round_end.shown);
    }
}

// ---- in packets -----------------------------------------------------------------------------------------------------------

// Where the server looks from. As long as they look through their own eyes, a joined player's program only takes from it
// what is between the aim and the view, and turns by itself.
struct NetView {
    bool there = false;
    Vec3 pos{};
    Vec3 fwd{ 0.0f, 0.0f, 1.0f };
    Vec3 up{ 0.0f, 1.0f, 0.0f };
    float fov_deg = 70.0f;
    float near_m = 0.05f;
    float exposure_area = 1.0f;   // RenderFrameData::exposure_area
};

// PKT_OWN_STATE is this and the fast part of the HUD
struct NetOwnHead {
    uint32_t tick = 0u;
    float time_sec = 0.0f;        // of the match
    uint32_t input_seq = 0u;      // the last PktClientInput that is in it ...
    float input_s = 0.0f;         // ... and how long the match has gone on with that one
    uint32_t deployed = 0u;       // PktDeployReq::deploy_seq of the last wish that has come true
    uint8_t denied = 0u;          // counts on with every TcMatchHud::spot_denied
    bool away = false;            // not in the field: has not deployed yet
    int32_t who = -1;             // whose eyes these are, when several people play: this soldier is not drawn. -1 = nobody's in the list
    TcOwnBody body;
    TcOwnHands hands;
    NetView view;
};

// What the client needs to walk on by itself until the next packet
template <class Io, class Body> void VisitBody(Io& io, Body& b) {
    VisitPoint(io, b.feet);
    io.Turn(b.yaw);
    io.Real(b.pitch, -1.6f, 3.2f / 65535.0f, 16u);
    io.Flag(b.own_eyes);
    io.Flag(b.walks);
    for (auto* f : { &b.ahead, &b.back, &b.side, &b.sprint }) io.Real(*f, 0.0f, 0.02f, 10u);
    io.Real(b.look, 0.0f, 1.0f / 1023.0f, 10u);
    for (auto* f : { &b.range.down, &b.range.up }) io.Real(*f, -1.6f, 3.2f / 1023.0f, 10u);
    io.Real(b.range.side, 0.0f, 3.2f / 1023.0f, 10u);
    if (b.range.side > 0.0f) io.Turn(b.range.middle);
    io.Flag(b.rides);
    if (!b.rides) return;
    io.Flag(b.sight);
    io.Flag(b.cockpit);
    if (b.cockpit) for (auto* f : { &b.eyes_in.x, &b.eyes_in.y, &b.eyes_in.z }) io.Real(*f, -16.0f, 1.0f / 512.0f, 14u);
    io.Flag(b.swings);
    if (b.swings) for (auto* f : { &b.pivot.x, &b.pivot.y, &b.pivot.z }) io.Real(*f, -16.0f, 1.0f / 512.0f, 14u);
    io.Real(b.tilt, 0.0f, 1.0f / 1023.0f, 10u);
    io.Kind(b.turret, 3u);
    io.Turn(b.turret_yaw);
    io.Real(b.turret_pitch, -1.6f, 3.2f / 65535.0f, 16u);
    for (auto* f : { &b.turret_turn, &b.turret_tilt }) io.Real(*f, 0.0f, 0.01f, 10u);
    for (auto* f : { &b.turret_down, &b.turret_up }) io.Real(*f, -1.6f, 3.2f / 1023.0f, 10u);
}

// What the hands hold and do, and since when
template <class Io, class Hands> void VisitHands(Io& io, Hands& h) {
    const auto part = [&](auto& v) { io.Real(v, 0.0f, 1.0f / 1023.0f, 10u); };
    const auto seconds = [&](auto& v, uint32_t bits) { io.Real(v, 0.0f, 0.001f, bits); };
    constexpr uint32_t kKits = static_cast<uint32_t>(KitId::Count), kThings = static_cast<uint32_t>(KitGadgetId::Count);
    io.Kind(h.kit, kKits);
    io.Kind(h.wears, kKits);
    auto& s = h.sel;
    io.Whole(s.primary_weapon_id, 0, static_cast<int64_t>(PrimaryWeaponId::Count) - 1);
    io.Kind(s.optic, static_cast<uint32_t>(OpticAttachment::Count));
    io.Kind(s.barrel, static_cast<uint32_t>(BarrelAttachment::Count));
    io.Kind(s.underbarrel, static_cast<uint32_t>(UnderbarrelAttachment::Count));
    io.Whole(s.gun_camo, 0, kTcGunCamos);
    io.Whole(s.bolt, 0, kCrossbowBolts - 1);
    io.Whole(s.knife, 0, kTcKnives - 1);
    io.Kind(s.sidearm, kThings);
    io.Whole(s.sidearm_id, 0, static_cast<int64_t>(kTcSidearmCount) - 1);
    io.Kind(s.gadget1, kThings);
    io.Kind(s.gadget2, kThings);
    io.Kind(s.gadget3, kThings);
    io.Whole(s.specialization, 0, static_cast<int64_t>(TcSpecialization::Count) - 1);
    io.Kind(s.soldier_camo, static_cast<uint32_t>(SoldierCamoId::Count));
    io.Whole(h.team, 1, 2);
    io.Whole(h.gear_team, 0, 2);
    io.Whole(h.uniform, 0, 2);
    io.Kind(h.slot, static_cast<uint32_t>(KitEquipSlot::Count));

    io.Flag(h.alive);
    io.Flag(h.eyes_done);
    io.Flag(h.lamp);
    io.Flag(h.arms);
    if (h.arms) {
        io.Flag(h.gone);
        io.Whole(h.act, 0, 10);
        if (h.act != 0u) {
            seconds(h.act_left, 14u);
            seconds(h.act_s, 14u);
        }
        io.Whole(h.shots, 0, 255);
        seconds(h.shot_left, 9u);
        seconds(h.flash_left, 7u);
        part(h.sprint01);
        part(h.aim01);
        io.Flag(h.aims);
        io.Flag(h.sprints);
        io.Flag(h.reloads);
        io.Flag(h.rests);
        io.Flag(h.pin_out);
        io.Flag(h.could_rest);
        io.Flag(h.holds_breath);
        io.Whole(h.stance, 0, 2);
        seconds(h.stance_left, 11u);
        io.Whole(h.climbs, 0, 3);
        seconds(h.dive_s, 11u);
        seconds(h.since_jump, 12u);
        seconds(h.since_land, 12u);
        io.Real(h.stick.x, -1.0f, 1.0f / 127.0f, 8u);
        io.Real(h.stick.y, -1.0f, 1.0f / 127.0f, 8u);
        io.Real(h.speed, 0.0f, 0.02f, 10u);
        io.Turn(h.yaw);
        io.Real(h.pitch, -1.6f, 3.2f / 65535.0f, 16u);
        io.Flag(h.post);
        if (h.post) {
            io.Real(h.post_pitch, -1.6f, 3.2f / 65535.0f, 16u);
            io.Real(h.post_fov, 1.0f, 0.02f, 13u);
            seconds(h.post_load, 14u);
        }
    }
    io.Whole(h.scene, 0, 24);
    if (h.scene != 0u) {
        io.Flag(h.in_scene);
        seconds(h.scene_s, 14u);
        seconds(h.scene_out, 11u);
    }
    io.Flag(h.body);
    if (h.body || h.scene != 0u) {
        VisitPoint(io, h.at);
        io.Turn(h.turned);
        seconds(h.down_s, 16u);
        io.Whole(h.fall, 0, 255);
        io.Whole(h.fell, 0, 15);
        io.Whole(h.deaths, 0, 2);
        io.Flag(h.lay);
        io.Flag(h.side_neg);
        io.Flag(h.dropped);
        io.Real(h.rise.x, -2.0f, 1.0f / 64.0f, 8u);
        io.Real(h.rise.y, -2.0f, 1.0f / 64.0f, 8u);
        seconds(h.let_go, 11u);
        io.Flag(h.flung);
        if (h.flung) io.Turn(h.flung_to);
    }
}

// Everything about the player that goes out in every step
template <class Io, class Head> void VisitHead(Io& io, Head& h) {
    io.Whole(h.tick, 0, 0xFFFFFFFFll);
    io.Exact(h.time_sec, 0.0f, 1.0e7f);
    io.Whole(h.input_seq, 0, 0xFFFFFFFFll);
    io.Real(h.input_s, 0.0f, 0.001f, 9u);
    io.Whole(h.deployed, 0, 0xFFFFFFFFll);
    io.Whole(h.denied, 0, 255);
    io.Flag(h.away);
    io.Whole(h.who, -1, static_cast<int64_t>(kMaxSoldiers));
    VisitBody(io, h.body);
    VisitHands(io, h.hands);
    auto& v = h.view;
    io.Flag(v.there);
    if (!v.there) return;
    VisitPoint(io, v.pos);
    for (auto* f : { &v.fwd.x, &v.fwd.y, &v.fwd.z, &v.up.x, &v.up.y, &v.up.z }) io.Real(*f, -1.0f, 1.0f / 32767.0f, 16u);
    io.Real(v.fov_deg, 1.0f, 0.02f, 13u);
    io.Real(v.near_m, 0.005f, 0.005f, 8u);
    io.Share(v.exposure_area);
}

std::vector<uint8_t> WriteOwnState(const NetOwnHead& head, const PlayerHudState& hud);
// These two change nothing when anything in the packet is not as it should be
bool ReadOwnState(const uint8_t* bytes, size_t n, NetOwnHead& head, PlayerHudState& hud);
bool ReadHudPart(HudPart part, const uint8_t* bytes, size_t n, PlayerHudState& hud);
// `still`: only for comparing
std::vector<uint8_t> WriteHudPart(HudPart part, const PlayerHudState& hud, bool still);
uint64_t LookOf(const std::vector<uint8_t>& bytes);

// Everything in the HUD that goes on by itself
void RunHudClocks(PlayerHudState& hud, float dt);

// What those are told who only look on
PlayerHudState HudForWatchers(const PlayerHudState& hud);

// When a client gets a part again: soon after it has changed, a moment later once more, and every second
class HudPartsOut {
public:
    bool Due(HudPart part, uint64_t look, uint32_t tick);
    void AllAnew() { for (One& o : of_) o.sent = 0u; } // the numbers go on: the other side takes smaller ones for late
    uint16_t Number(HudPart part) const { return of_[static_cast<size_t>(part)].number; }

private:
    struct One { uint64_t look = 0u; uint32_t tick = 0u; uint16_t number = 0u; uint8_t sent = 0u; };
    std::array<One, kHudParts> of_{};
};

// Puts the packets together again
class HudPartsIn {
public:
    // A payload of PKT_HUD_PART. The bytes of a part that is complete with it, good until the next call, or null
    const std::vector<uint8_t>* Take(const uint8_t* payload, size_t n, HudPart& part);

private:
    struct One { std::vector<uint8_t> bytes; uint32_t have = 0u; uint16_t number = 0u; uint16_t done = 0u; bool any = false; };
    std::array<One, kHudParts> of_{};
};

// PKT_PEOPLE_MARKS: RenderFrameData::soldier_iff_flags by the soldiers' numbers. Most of them are 0, so a bit for each says
// whether a byte follows.
std::vector<uint8_t> WritePeopleMarks(const std::vector<uint8_t>& marks, uint32_t start, uint32_t tick);
bool ReadPeopleMarks(const uint8_t* payload, size_t n, std::vector<uint8_t>& marks);

} // namespace turncoat::net

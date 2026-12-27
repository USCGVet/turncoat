#pragma once

// TC maps: what happens in the match and is seen or heard once: shots, impacts, effects, sounds, voices and the commander.
// It goes out in numbered parcels. One whose loss would be noticed goes out twice, and nobody opens the same one twice.

#include "net_tc_hud.h"

#include <algorithm>
#include <array>
#include <vector>

namespace turncoat::net {

inline constexpr float kSeeDebris = 150.0f; // m: what breaks nearer than that a joined computer works out itself, with all that comes of it

struct TcHappenings {
    uint32_t number = 0u;
    bool passing = false; // shots, impacts and what flies; otherwise the rest
    std::vector<TcAnnounceEvent> announcements;
    std::vector<TcVoiceEvent> voices;
    std::vector<TcNamedSound> named_sounds;
    std::vector<TcFxEvent> fx_events;
    std::vector<TcBreak> breaks;

    std::vector<TcShotEvent> shots;
    std::vector<TcImpactEvent> impacts;
    bool flies = false;   // `flights` is everything that is in the air at time_sec
    float time_sec = 0.0f;
    std::vector<TcFlight> flights;
};

// Fine enough for a mark on a wall
template <class Io, class V> void VisitSpot(Io& io, V& p) {
    for (auto* f : { &p.x, &p.y, &p.z }) io.Real(*f, -2048.0f, 1.0f / 128.0f, 19u);
}

template <class Io, class V> void VisitWay(Io& io, V& d) {
    float round = 0.0f, steep = 0.0f;
    if constexpr (!Io::kReads) {
        round = std::atan2(d.x, d.z);
        steep = std::asin(clamp_val(d.y, -1.0f, 1.0f));
    }
    io.Real(round, -kPi, kTwoPi / 1023.0f, 10u);
    io.Real(steep, -0.5f * kPi, kPi / 511.0f, 9u);
    if constexpr (Io::kReads) d = { std::sin(round) * std::cos(steep), std::sin(steep), std::cos(round) * std::cos(steep) };
}

constexpr uint32_t kMostFlying = 24u, kMostShots = 24u, kMostImpacts = 24u; // in one tick
constexpr uint32_t kMostToHear = 63u;                                       // of a kind in one parcel

template <class Io, class H> void VisitHappenings(Io& io, H& h) {
    io.Whole(h.number, 0, 0xFFFFFFFFll);
    io.Flag(h.passing);
    if (!h.passing) {
        io.List(h.announcements, 7u, [&](auto& a) {
            io.Kind(a.line, static_cast<uint32_t>(TcAnnounce::Count));
            io.Whole(a.team, 0, kMostTeam);
            io.Whole(a.arg, -1, 6);
        });
        io.List(h.voices, kMostToHear, [&](auto& v) {
            io.Kind(v.line, static_cast<uint32_t>(TcVoice::Count));
            io.Whole(v.team, 0, kMostTeam);
            io.Whole(v.voice, 0, 255);
            io.Whole(v.soldier, -1, static_cast<int64_t>(kMaxSoldiers)); // the player's number is the one after all others
            io.Place(v.pos);
            io.Flag(v.by_player);
            io.Flag(v.radio);
        });
        io.List(h.named_sounds, kMostToHear, [&](auto& s) {
            io.Whole(s.sound, 0, 0xFFFFFFFFll);
            io.Place(s.pos);
            io.Real(s.volume, 0.0f, 1.0f / 32.0f, 7u);
            bool one_of_several = s.event != 0u;
            io.Flag(one_of_several);
            if (one_of_several) io.Whole(s.event, 0, 0xFFFFFFFFll);
        });
        io.List(h.fx_events, kMostToHear, [&](auto& e) {
            io.Whole(e.fx, 0, 0xFFFFFFFFll);
            VisitSpot(io, e.pos);
            VisitWay(io, e.dir);
            io.Real(e.scale, 0.0f, 1.0f / 64.0f, 9u);
            io.Whole(e.ground, 0, static_cast<int64_t>(TcSurface::Count));
            if (e.ground == TcSurface::Count) return;
            VisitSpot(io, e.ground_pos);
            VisitWay(io, e.ground_dir);
        });
        io.List(h.breaks, kMostToHear, [&](auto& b) {
            io.Whole(b.placement, 0, 0xFFFF);
            io.Whole(b.part, 0, 255);
            io.Whole(b.state, 0, 255);
            io.Place(b.from);
            io.Real(b.impulse, 0.0f, 4.0f, 12u);
        });
        return;
    }
    io.List(h.shots, kMostShots, [&](auto& s) {
        VisitSpot(io, s.pos);
        VisitWay(io, s.dir);
        io.Real(s.speed, 0.0f, 1.0f, 11u);
        io.Whole(s.soldier, -1, static_cast<int64_t>(kMaxSoldiers));
        io.Whole(s.team, 0, kMostTeam);
        io.Whole(s.weapon, 0, 255);
        io.Whole(s.held, 0, 3);
        io.Whole(s.under, 0, 255);
        io.Flag(s.silenced);
        io.Flag(s.by_player);
    });
    io.List(h.impacts, kMostImpacts, [&](auto& i) {
        VisitSpot(io, i.pos);
        VisitWay(io, i.normal);
        VisitWay(io, i.travel);
        io.Kind(i.surface, static_cast<uint32_t>(TcSurface::Count));
        io.Kind(i.kind, static_cast<uint32_t>(TcImpactKind::Exit) + 1u);
        io.Flag(i.by_player);
    });
    io.Flag(h.flies);
    if (!h.flies) return;
    io.Exact(h.time_sec, 0.0f, 1.0e7f);
    io.List(h.flights, kMostFlying, [&](auto& a) {
        io.Whole(a.id, 0, 0xFFFFFFFFll);
        VisitSpot(io, a.pos);
        VisitWay(io, a.dir);
        io.Whole(a.kind, 0, 5);
        io.Flag(a.burns);
        if (a.kind == TcFlight::Bolt) io.Flag(a.charged);
    });
}

// The server's side
class TcEventsOut {
public:
    // Whose ears and eyes they are. `who` is a person of a match with several, everything is told as it is for them; without one
    // the match has one player, and what is theirs is marked already.
    struct Ears {
        Vec3 at{};
        uint32_t who = 0xFFFFFFFFu;
        uint8_t team = 0u;
    };
    // What there is to tell of this tick: payloads of PKT_TC_EVENTS
    const std::vector<std::vector<uint8_t>>& Packets(const RenderFrameData& f) { return Packets(f, { f.camera_pos }); }
    const std::vector<std::vector<uint8_t>>& Packets(const RenderFrameData& f, const Ears& ears);
    // Nobody is there to be told
    void Forget() { again_.clear(); breaks_.clear(); }
    // The parcels of whoever hands on to this one were counted up to here
    void CountFrom(const TcEventsOut& before) { number_ = std::max(number_, before.number_); }

private:
    using Parcel = std::vector<uint8_t>;
    std::vector<Parcel> again_;                 // from the tick before
    std::vector<TcBreak> breaks_;              // still to be told, in the order in which it happened: one gives way because of another
    std::vector<std::vector<uint8_t>> packets_;
    uint32_t number_ = 0u, ticks_ = 0u, landed_ = 99u;
};

// The player's side
class TcEventsIn {
public:
    void Take(const uint8_t* payload, size_t n);
    // What came since the last picture, and everything that flies as it is at `clock`, the time of the match in the picture
    void Show(RenderFrameData& f, double clock);

private:
    bool Fresh(uint32_t number) const;
    struct Air { double at = -1.0; std::vector<TcFlight> flights; };

    TcHappenings new_;
    Air was_, is_;
    uint64_t taken_ = 0u;      // which ones up to newest_, bit 0 = that one
    uint32_t newest_ = 0u, refused_ = 0u;
};

} // namespace turncoat::net

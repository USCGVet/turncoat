#pragma once

// TC maps: what must not get lost on its way to somebody, for the career they keep at home and for their Battlelog. It goes in
// letters with running numbers. The server keeps every letter until the client has said that it is there; the client opens
// each one once, in order.

#include "net_tc_hud.h"

#include "../core/tc_awards.h"
#include "../core/tc_deeds.h"
#include "../core/tc_round_report.h"
#include "../core/tc_rules.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <deque>
#include <string>
#include <utility>
#include <vector>

namespace turncoat::net {

constexpr size_t kMostLetter = kMaxPacketBytes - sizeof(PacketHeader) - sizeof(uint32_t);
constexpr uint8_t kMostRank = 145u;                  // TC has no higher one
constexpr uint32_t kLettersAhead = 64u;              // the client keeps what comes too early, up to so many

using Letter = std::vector<uint8_t>;

class LettersOut {
public:
    void Put(Letter letter) {
        if (letter.size() <= kMostLetter && waiting_.size() < 4096u) waiting_.push_back({ std::move(letter), 0u });
    }
    // The client has all before this one
    void Arrived(uint32_t next) {
        const uint32_t n = next - first_;
        if (n > waiting_.size()) return;             // from before, or nonsense
        waiting_.erase(waiting_.begin(), waiting_.begin() + static_cast<std::ptrdiff_t>(n));
        first_ = next;
    }
    // What is due, a few at a time; again and again until it has arrived. send(bytes, n)
    template <class F> void Send(uint64_t now_us, F&& send) {
        constexpr uint64_t kAgainUs = 250000u;
        uint32_t left = 4u;
        for (size_t k = 0u; k < std::min<size_t>(waiting_.size(), kLettersAhead) && left > 0u; ++k) {
            One& o = waiting_[k];
            if (o.sent_us != 0u && now_us < o.sent_us + kAgainUs) continue;
            o.sent_us = now_us;
            --left;
            uint8_t bytes[sizeof(uint32_t) + kMostLetter];
            const uint32_t number = first_ + static_cast<uint32_t>(k);
            std::memcpy(bytes, &number, sizeof(number));
            std::memcpy(bytes + sizeof(number), o.bytes.data(), o.bytes.size());
            send(bytes, sizeof(number) + o.bytes.size());
        }
    }
    size_t Waiting() const { return waiting_.size(); }

private:
    struct One { Letter bytes; uint64_t sent_us = 0u; };
    std::deque<One> waiting_;
    uint32_t first_ = 0u;                            // number of the first of them
};

class LettersIn {
public:
    // A packet; whatever can be opened now goes to `out`
    void Take(const uint8_t* bytes, size_t n, std::vector<Letter>& out) {
        uint32_t number = 0u;
        if (n < sizeof(number)) return;
        std::memcpy(&number, bytes, sizeof(number));
        if (number - next_ >= kLettersAhead) return; // has been here, or nonsense
        std::pair<bool, Letter>& place = early_[number % kLettersAhead];
        if (place.first) return;
        place = { true, Letter(bytes + sizeof(number), bytes + n) };
        for (std::pair<bool, Letter>* p = &early_[next_ % kLettersAhead]; p->first; p = &early_[++next_ % kLettersAhead]) {
            out.push_back(std::move(p->second));
            *p = {};
        }
    }
    uint32_t Next() const { return next_; }          // the one it waits for

private:
    std::array<std::pair<bool, Letter>, kLettersAhead> early_{};
    uint32_t next_ = 0u;
};

// ---- what is in them ----------------------------------------------------------------------------------------------------------

enum class LetterAbout : uint8_t { Deeds = 0, Report = 1, Count = 2 };
constexpr uint32_t kDeedsPerLetter = 24u;

template <class Io, class S> void VisitWords(Io& io, S& s, uint32_t most) {
    if constexpr (Io::kReads) {
        size_t n = 0u;
        io.Whole(n, 0, most);
        s.clear();
        for (size_t i = 0u; i < n && io.ok; ++i) {
            uint8_t c = 0u;
            io.Whole(c, 0, 255);
            s.push_back(static_cast<char>(c < 0x20u || c == 0x7Fu ? ' ' : c));
        }
    } else {
        const size_t n = std::min<size_t>(s.size(), most);
        io.Whole(n, 0, most);
        for (size_t i = 0u; i < n; ++i) io.Whole(static_cast<uint8_t>(s[i]), 0, 255);
    }
}

template <class Io, class D> void VisitDeed(Io& io, D& d) {
    using Kind = TcDeed::Kind;
    io.Kind(d.kind, static_cast<uint32_t>(Kind::Count));
    if (d.kind == Kind::Stat || d.kind == Kind::Points) {
        io.Whole(d.cls, 0, 3);
        io.Whole(d.amount, 0, 0xFFFFFF);
    }
    if (d.kind == Kind::Points) io.Whole(d.vehicle, -1, static_cast<int64_t>(kTcVehicleClasses) - 1);
    if (d.kind == Kind::Stat) {
        io.Whole(d.stat, 0, static_cast<int64_t>(kTcStatCount) - 1);
        io.Whole(d.x, -1, 4094);
        io.Whole(d.y, -1, 4094);
    }
    if (d.kind == Kind::Tags) {
        io.Text(d.name);
        VisitTags(io, d.tags);
    }
}

template <class Io, class P> void VisitDeedsOf(Io& io, P& p) {
    constexpr int64_t kMostSeconds = 0xFFFFF;
    VisitWords(io, p.name, 31u);
    io.Kind(p.mind, static_cast<uint32_t>(TcPlayedBy::Count));
    if (p.mind == TcPlayedBy::Ai) {
        VisitWords(io, p.model, 47u);
        VisitWords(io, p.effort, 15u);
    }
    io.Flag(p.you);
    io.Whole(p.team, 0, kMostTeam);
    io.Whole(p.squad, 0, 255);
    io.Whole(p.cls, 0, 3);
    io.Whole(p.score, 0, 0xFFFFFF);
    for (auto* const n : { &p.kills, &p.deaths, &p.headshots, &p.knifed, &p.tags }) io.Whole(*n, 0, kMostCount);
    io.Whole(p.seconds, 0, kMostSeconds);
    for (auto& s : p.class_s) io.Whole(s, 0, kMostSeconds);
    bool spy = p.spy_s > 0 || p.spy_knifed > 0, met = p.by_you > 0 || p.of_you > 0 || p.tags_by_you > 0 || p.tags_of_you > 0;
    io.Flag(spy);
    if (spy) {
        io.Whole(p.spy_s, 0, kMostSeconds);
        io.Whole(p.spy_knifed, 0, kMostCount);
    }
    io.Flag(met);
    if (met) for (auto* const n : { &p.by_you, &p.of_you, &p.tags_by_you, &p.tags_of_you }) io.Whole(*n, 0, kMostCount);
    io.List(p.guns, 12u, [&](auto& g) {
        VisitWords(io, g.gun, 31u);
        io.Whole(g.kills, 0, kMostCount);
    });
}

template <class Io, class R> void VisitReport(Io& io, R& r) {
    VisitWords(io, r.mod, 31u);
    VisitWords(io, r.map, 63u);
    io.Kind(r.mode, static_cast<uint32_t>(GameMode::Count));
    io.Flag(r.over);
    io.Whole(r.winner, 0, kMostTeam);
    for (auto& n : r.results) io.Whole(n, 0, 0xFFFFFF);
    io.Whole(r.seconds, 0, 0xFFFFF);
    VisitWords(io, r.best_squad, 63u);
    io.List(r.people, static_cast<uint32_t>(kPeopleInReport), [&](auto& p) { VisitDeedsOf(io, p); });
}

inline Letter WriteDeeds(const TcDeed* deeds, size_t n) {
    HudWriter w;
    w.Kind(LetterAbout::Deeds, static_cast<uint32_t>(LetterAbout::Count));
    w.Whole(n, 0, kDeedsPerLetter);
    for (size_t i = 0u; i < n; ++i) VisitDeed(w, deeds[i]);
    return w.to.Done();
}

// A report fills several letters
std::vector<Letter> WriteReport(const TcRoundReport& r);

// Puts back together what comes in the letters
class LettersRead {
public:
    void Open(const Letter& letter);
    std::vector<TcDeed> deeds;                      // in the order in which they happened
    std::vector<TcRoundReport> reports;

private:
    std::vector<uint8_t> report_;                    // its parts so far
};

} // namespace turncoat::net

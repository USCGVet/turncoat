#include "net_tc_events.h"

#include <algorithm>

namespace turncoat::net {

namespace {

constexpr size_t kMostBytes = kMaxPacketBytes - sizeof(PacketHeader);
constexpr size_t kMostParcels = 3u;     // of what is told twice, in one tick
constexpr uint32_t kParcelBits = 4800u; // two of them and what passes by leave room in two packets
constexpr float kHearVoices = 90.0f, kSeeFlights = 260.0f; // m, as in tc_metro_audio.cpp and tc_effects.cpp

// Bits one of them takes at most
constexpr uint32_t kVoiceBits = 81u, kSoundBits = 122u, kFxBits = 200u, kBreakBits = 92u;

template <class V, class Rank> void Best(const std::vector<V>& from, size_t most, std::vector<V>& out, Rank&& rank) {
    std::vector<std::pair<float, uint32_t>> order;
    order.reserve(from.size());
    for (uint32_t i = 0u; i < from.size(); ++i) {
        const float r = rank(from[i]);
        if (r < 1.0e6f) order.emplace_back(r, i);
    }
    std::sort(order.begin(), order.end());
    order.resize(std::min(order.size(), most));
    out.clear();
    for (const auto& [r, i] : order) out.push_back(from[i]);
}

// The first of them that fit
template <class V> void Move(std::vector<V>& from, std::vector<V>& to, uint32_t each, uint32_t& bits) {
    const size_t n = std::min({ from.size(), static_cast<size_t>(kMostToHear), static_cast<size_t>(bits / each) });
    to.assign(from.begin(), from.begin() + static_cast<std::ptrdiff_t>(n));
    from.erase(from.begin(), from.begin() + static_cast<std::ptrdiff_t>(n));
    bits -= static_cast<uint32_t>(n) * each;
}

std::vector<uint8_t> Pack(const TcHappenings& h) {
    HudWriter w;
    VisitHappenings(w, h);
    return w.to.Done();
}

template <class V> void Add(std::vector<V>& to, const std::vector<V>& more) {
    constexpr size_t kMostWaiting = 256u; // a program that has stood still does not catch up on everything
    to.insert(to.end(), more.begin(), more.end());
    if (to.size() > kMostWaiting) to.erase(to.begin(), to.end() - static_cast<std::ptrdiff_t>(kMostWaiting));
}

} // namespace

const std::vector<std::vector<uint8_t>>& TcEventsOut::Packets(const RenderFrameData& f, const Ears& me) {
    packets_.clear();
    ++ticks_;
    const Vec3 ears = me.at;
    const bool several = me.who != 0xFFFFFFFFu;
    const auto mine = [&](int32_t soldier) { return several && soldier == static_cast<int32_t>(me.who); };
    std::vector<Parcel> parcels;

    TcHappenings all;
    // What is meant for one person: where only one plays, everybody else looks and listens along with them
    for (const TcAnnounceEvent& a : f.announcements) if (a.to == 0xFFFFFFFFu || !several || a.to == me.who) all.announcements.push_back(a);
    Best(f.voices, 2u * kMostToHear, all.voices, [&](const TcVoiceEvent& v) {
        const bool radio = v.radio && (!several || v.team == me.team);
        const float d = v.by_player || mine(v.soldier) || radio ? 0.0f : distance(v.pos, ears);
        return d <= kHearVoices ? d : 1.0e9f;
    });
    if (several) for (TcVoiceEvent& v : all.voices) {
        v.by_player = mine(v.soldier);
        v.radio = v.radio && v.team == me.team && distance(v.pos, ears) > kHearVoices;
    }
    // Big ones first, however far away: they are heard all over the map
    const auto theirs = [&](bool broke, float d) { return broke && d < kSeeDebris - 10.0f; };
    Best(f.named_sounds, 2u * kMostToHear, all.named_sounds, [&](const TcNamedSound& s) {
        const float d = distance(s.pos, ears);
        return theirs(s.broke, d) ? 1.0e9f : d - (s.event != 0u ? 5000.0f : 0.0f);
    });
    Best(f.fx_events, 2u * kMostToHear, all.fx_events, [&](const TcFxEvent& e) {
        const float d = distance(e.pos, ears);
        return theirs(e.broke, d) ? 1.0e9f : d - (e.scale > 1.25f ? 5000.0f : 0.0f);
    });
    for (const TcBreak& b : f.breaks) if (distance_sq(b.from, ears) < kSeeDebris * kSeeDebris) breaks_.push_back(b);
    if (breaks_.size() > 1024u) breaks_.erase(breaks_.begin(), breaks_.end() - 1024); // the list of the pieces makes up for them
    all.breaks.swap(breaks_);
    while (parcels.size() < kMostParcels && (!all.announcements.empty() || !all.voices.empty() || !all.named_sounds.empty() || !all.fx_events.empty() || !all.breaks.empty())) {
        TcHappenings h;
        h.number = ++number_;
        uint32_t bits = kParcelBits;
        Move(all.breaks, h.breaks, kBreakBits, bits);
        const size_t lines = std::min<size_t>(all.announcements.size(), 7u);
        h.announcements.assign(all.announcements.begin(), all.announcements.begin() + static_cast<std::ptrdiff_t>(lines));
        all.announcements.erase(all.announcements.begin(), all.announcements.begin() + static_cast<std::ptrdiff_t>(lines));
        Move(all.voices, h.voices, kVoiceBits, bits);
        Move(all.named_sounds, h.named_sounds, kSoundBits, bits);
        Move(all.fx_events, h.fx_events, kFxBits, bits);
        parcels.push_back(Pack(h));
    }
    breaks_.swap(all.breaks);
    std::vector<Parcel> now = parcels;
    parcels.insert(parcels.end(), again_.begin(), again_.end());
    again_ = std::move(now);

    TcHappenings h;
    h.passing = true;
    Best(f.shots, kMostShots, h.shots, [&](const TcShotEvent& s) { return s.by_player || mine(s.soldier) ? -1.0f : distance_sq(s.pos, ears); });
    Best(f.impacts, kMostImpacts, h.impacts, [&](const TcImpactEvent& i) { return i.by_player || (several && i.by == me.who) ? -1.0f : distance_sq(i.pos, ears); });
    if (several) {
        for (TcShotEvent& s : h.shots) s.by_player = mine(s.soldier);
        for (TcImpactEvent& i : h.impacts) i.by_player = i.by == me.who;
    }
    landed_ = f.flights.empty() ? std::min(landed_ + 1u, 99u) : 0u;
    h.flies = ticks_ % 2u == 0u && landed_ < 6u;
    if (h.flies) {
        h.time_sec = f.time_sec;
        Best(f.flights, kMostFlying, h.flights, [&](const TcFlight& a) {
            const float d = distance(a.pos, ears);
            return d < kSeeFlights ? d : 1.0e9f;
        });
    }
    if (h.flies || !h.shots.empty() || !h.impacts.empty()) {
        h.number = ++number_;
        parcels.push_back(Pack(h));
    }

    for (const Parcel& p : parcels) {
        if (p.size() + 2u > kMostBytes) continue;
        if (packets_.empty() || packets_.back().size() + p.size() + 2u > kMostBytes) packets_.emplace_back();
        std::vector<uint8_t>& to = packets_.back();
        to.push_back(static_cast<uint8_t>(p.size()));
        to.push_back(static_cast<uint8_t>(p.size() >> 8u));
        to.insert(to.end(), p.begin(), p.end());
    }
    return packets_;
}

bool TcEventsIn::Fresh(uint32_t number) const {
    if (taken_ == 0u) return true;
    const int32_t ahead = static_cast<int32_t>(number - newest_);
    if (ahead > 0) return ahead < 100000; // hours of silence do not happen
    return ahead > -64 && (taken_ >> static_cast<uint32_t>(-ahead) & 1u) == 0u;
}

void TcEventsIn::Take(const uint8_t* payload, size_t n) {
    for (size_t at = 0u; at + 2u <= n;) {
        const size_t size = static_cast<size_t>(payload[at]) | static_cast<size_t>(payload[at + 1u]) << 8u;
        at += 2u;
        if (size > n - at) return;
        const uint8_t* const bytes = payload + at;
        at += size;
        if (size < 4u) continue;
        if (!Fresh(BitReader(bytes, size).Get(32u))) {
            if (++refused_ > 600u) taken_ = 0u; // nothing but old ones for seconds: they are counted anew
            continue;
        }
        TcHappenings h;
        HudReader r(bytes, size);
        VisitHappenings(r, h);
        if (!r.Done()) continue;
        refused_ = 0u;

        const int32_t ahead = static_cast<int32_t>(h.number - newest_);
        if (taken_ == 0u || ahead > 0) {
            taken_ = taken_ == 0u || ahead >= 64 ? 1u : taken_ << static_cast<uint32_t>(ahead) | 1u;
            newest_ = h.number;
        } else {
            taken_ |= 1ull << static_cast<uint32_t>(-ahead);
        }
        Add(new_.announcements, h.announcements);
        Add(new_.voices, h.voices);
        Add(new_.named_sounds, h.named_sounds);
        Add(new_.fx_events, h.fx_events);
        Add(new_.breaks, h.breaks);
        Add(new_.shots, h.shots);
        Add(new_.impacts, h.impacts);
        if (h.flies && (h.time_sec > is_.at || h.time_sec < is_.at - 2.0)) { // later, or another round
            was_ = std::move(is_);
            is_.at = h.time_sec;
            is_.flights = std::move(h.flights);
        }
    }
}

void TcEventsIn::Show(RenderFrameData& f, double clock) {
    f.announcements.swap(new_.announcements);
    f.voices.swap(new_.voices);
    f.named_sounds.swap(new_.named_sounds);
    f.fx_events.swap(new_.fx_events);
    f.breaks.swap(new_.breaks);
    f.shots.swap(new_.shots);
    f.impacts.swap(new_.impacts);
    new_ = {};

    f.flights.clear();
    const double apart = is_.at - was_.at;
    const bool between = apart > 0.0 && apart < 0.25;
    if (clock > is_.at + 0.15) return; // nothing flies any more, or nobody says so
    for (const TcFlight& to : is_.flights) {
        const TcFlight* from = nullptr;
        if (between) for (const TcFlight& a : was_.flights) if (a.id == to.id && a.kind == to.kind) from = &a;
        if (!from) {
            if (clock >= is_.at - 0.02) f.flights.push_back(to);
            continue;
        }
        const float k = static_cast<float>(clamp_val((clock - was_.at) / apart, 0.0, 2.0));
        TcFlight now = to;
        now.pos = lerp(from->pos, to.pos, k);
        now.dir = normalize(lerp(from->dir, to.dir, std::min(k, 1.0f)), to.dir);
        f.flights.push_back(now);
    }
}

} // namespace turncoat::net

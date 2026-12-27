#include "net_tc_looks.h"

#include "../core/tc_arsenal.h"
#include "../core/game_state.h"

#include <algorithm>
#include <cmath>

namespace turncoat::net {
namespace {

using Does = SoldierLook::Does;
using Kind = HeldItemKey::Kind;

constexpr float kSinceStep = 1.0f / 60.0f, kLastsStep = 1.0f / 25.0f;
constexpr uint32_t kSinceMost = 1023u, kLastsMost = 255u;
constexpr float kLongAgo = 16.0f;       // s; beyond that nobody asks when it was
constexpr uint32_t kBitsPerLook = 96u, kBitsPerClimb = 128u, kBitsPerGun = 128u;
constexpr uint32_t kBitsPerPacket = 9600u;
constexpr float kHitStep = 1.0f / 100.0f;
constexpr uint32_t kNoHit = 127u;
constexpr uint32_t kRepeats = 2u;
constexpr uint32_t kGunEvery = 3u;      // ticks between two places of a gun that is still falling
constexpr uint32_t kGunAgain = 180u;    // ticks until one that lies still is mentioned once more
constexpr float kGunForgotten = 9.0f;   // s

static_assert(static_cast<uint32_t>(PrimaryWeaponId::Count) <= 128u && static_cast<uint32_t>(KitGadgetId::Count) <= 128u && kTcSidearmCount <= 128u);
static_assert(static_cast<uint32_t>(OpticAttachment::Count) <= 32u && static_cast<uint32_t>(UnderbarrelAttachment::Count) <= 16u &&
              static_cast<uint32_t>(BarrelAttachment::Count) <= 16u && static_cast<uint32_t>(Does::Count) <= 16u);

// 31 bits
uint32_t PackItem(const HeldItemKey& k) {
    return static_cast<uint32_t>(k.kind) | (static_cast<uint32_t>(k.id & 127u) << 3u) | ((k.team == 2u ? 1u : 0u) << 10u) |
           (static_cast<uint32_t>(k.optic & 31u) << 11u) | (static_cast<uint32_t>(k.slot2 & 15u) << 16u) | (static_cast<uint32_t>(k.slot3 & 15u) << 20u) |
           (static_cast<uint32_t>(k.launcher & 3u) << 24u) | (static_cast<uint32_t>(k.camo & 31u) << 26u);
}

bool UnpackItem(uint32_t bits, HeldItemKey& k) {
    k.kind = static_cast<Kind>(bits & 7u);
    k.id = static_cast<uint8_t>((bits >> 3u) & 127u);
    k.team = static_cast<uint8_t>(1u + ((bits >> 10u) & 1u));
    k.optic = static_cast<uint8_t>((bits >> 11u) & 31u);
    k.slot2 = static_cast<uint8_t>((bits >> 16u) & 15u);
    k.slot3 = static_cast<uint8_t>((bits >> 20u) & 15u);
    k.launcher = static_cast<uint8_t>((bits >> 24u) & 3u);
    k.camo = static_cast<uint8_t>((bits >> 26u) & 31u);
    const uint32_t ids = k.kind == Kind::None ? 1u : k.kind == Kind::Primary ? static_cast<uint32_t>(PrimaryWeaponId::Count)
                         : k.kind == Kind::Sidearm ? static_cast<uint32_t>(kTcSidearmCount) : static_cast<uint32_t>(KitGadgetId::Count);
    return k.kind <= Kind::Gadget && k.id < ids && k.optic < static_cast<uint8_t>(OpticAttachment::Count) &&
           k.slot2 < static_cast<uint8_t>(UnderbarrelAttachment::Count) && k.slot3 < static_cast<uint8_t>(BarrelAttachment::Count) && k.launcher < 3u;
}

uint32_t BitsOf(const SoldierLook& l) { return kBitsPerLook + (l.does == Does::Climbs ? kBitsPerClimb : 0u); }

// A number that has been rounded to its steps, as so many bits with a sign, and back
uint32_t Signed(float v, float step, uint32_t bits) { return static_cast<uint32_t>(std::lround(v / step)) & ((1u << bits) - 1u); }
float FromSigned(uint32_t v, float step, uint32_t bits) {
    return static_cast<float>(static_cast<int32_t>(v) - ((v >> (bits - 1u)) != 0u ? static_cast<int32_t>(1u << bits) : 0)) * step;
}

void PutClimb(BitWriter& w, ClimbLook c) {
    using C = ClimbLook;
    c.Round();
    w.Put(static_cast<uint32_t>(c.way), 2u);
    w.Put(Signed(c.from.x, C::kPlace, 18u), 18u);
    w.Put(Signed(c.from.y, C::kPlace, 16u), 16u);
    w.Put(Signed(c.from.z, C::kPlace, 18u), 18u);
    w.Put(Signed(c.yaw, C::kTurn, 10u), 10u);
    w.Put(Signed(c.whole, C::kStep, 8u), 7u);
    for (const float v : { c.edge, c.far_edge, c.along }) w.Put(Signed(v, C::kStep, 10u), 9u);
    for (const float v : { c.top, c.end, c.hand }) w.Put(Signed(v, C::kStep, 9u), 9u);
    w.Put(c.aside, 2u);
    w.Put(0u, 1u);
}

bool GetClimb(BitReader& r, ClimbLook& c) {
    using C = ClimbLook;
    c.way = static_cast<C::Way>(r.Get(2u));
    c.from.x = FromSigned(r.Get(18u), C::kPlace, 18u);
    c.from.y = FromSigned(r.Get(16u), C::kPlace, 16u);
    c.from.z = FromSigned(r.Get(18u), C::kPlace, 18u);
    c.yaw = FromSigned(r.Get(10u), C::kTurn, 10u);
    c.whole = static_cast<float>(r.Get(7u)) * C::kStep;
    for (float* v : { &c.edge, &c.far_edge, &c.along }) *v = static_cast<float>(r.Get(9u)) * C::kStep;
    for (float* v : { &c.top, &c.end, &c.hand }) *v = FromSigned(r.Get(9u), C::kStep, 9u);
    c.aside = static_cast<uint8_t>(r.Get(2u));
    return r.Get(1u) == 0u && c.way != C::Way::None && c.whole > 0.0f && c.far_edge >= c.edge;
}

uint32_t Steps(float s, float step, uint32_t most) { return static_cast<uint32_t>(clamp_val(s / step + 0.5f, 0.0f, static_cast<float>(most))); }

// The three smaller of the four numbers, the greatest one follows from them
uint32_t PackTurn(const Quat& q) {
    const float v[4] = { q.x, q.y, q.z, q.w };
    uint32_t big = 0u;
    for (uint32_t i = 1u; i < 4u; ++i) if (std::fabs(v[i]) > std::fabs(v[big])) big = i;
    const float sign = v[big] < 0.0f ? -1.0f : 1.0f;
    uint32_t bits = big, at = 2u;
    for (uint32_t i = 0u; i < 4u; ++i) {
        if (i == big) continue;
        bits |= static_cast<uint32_t>(std::lround(clamp_val(sign * v[i] * 1.41421356f, -1.0f, 1.0f) * 127.0f + 127.0f)) << at;
        at += 8u;
    }
    return bits;
}

Quat UnpackTurn(uint32_t bits) {
    float v[4] = {};
    const uint32_t big = bits & 3u;
    float rest = 1.0f;
    for (uint32_t i = 0u, at = 2u; i < 4u; ++i) {
        if (i == big) continue;
        v[i] = (static_cast<float>((bits >> at) & 255u) - 127.0f) / 127.0f * 0.70710678f;
        rest -= v[i] * v[i];
        at += 8u;
    }
    v[big] = std::sqrt(std::max(0.0f, rest));
    return Quat{ v[0], v[1], v[2], v[3] }.normalized();
}

float Alike(const Quat& a, const Quat& b) { return std::fabs(a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w); }

Quat Between(const Quat& a, const Quat& b, float k) {
    const float s = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w < 0.0f ? -k : k;
    return Quat{ a.x * (1.0f - k) + b.x * s, a.y * (1.0f - k) + b.y * s, a.z * (1.0f - k) + b.z * s, a.w * (1.0f - k) + b.w * s }.normalized();
}

// All that makes it something else. `since` is not part of it: that goes on by itself.
uint64_t KeyOf(const SoldierLook& l) {
    // The bits of `lasts` tell one way over something from another
    const uint32_t lasts = l.does == Does::Climbs ? (static_cast<uint32_t>(l.climb.way) + Signed(l.climb.from.x + l.climb.from.z + l.climb.yaw, ClimbLook::kPlace, 24u)) & kLastsMost : l.does == Does::Scene ? (l.lasts > 0.0f ? 1u : 0u) : Steps(l.lasts, kLastsStep, kLastsMost);
    return static_cast<uint64_t>(PackItem(l.item)) | (l.gone ? 1ull << 31u : 0ull) | (static_cast<uint64_t>(l.does) << 32u) | (static_cast<uint64_t>(l.which) << 36u) |
           (static_cast<uint64_t>(lasts) << 44u) | (l.flies ? 1ull << 52u : 0ull) | (l.bipod ? 1ull << 53u : 0ull);
}

} // namespace

std::vector<uint8_t> WriteLooks(uint32_t tick, const std::vector<ToldLook>& looks, const std::vector<LyingGun>& guns) {
    PktPeopleLooksHeader h{};
    h.server_tick = tick;
    h.looks = static_cast<uint8_t>(std::min<size_t>(looks.size(), kLooksPerPacket));
    h.guns = static_cast<uint8_t>(std::min<size_t>(guns.size(), kLyingGunsPerPacket));
    BitWriter w;
    for (uint32_t i = 0u; i < h.looks; ++i) {
        const SoldierLook& l = looks[i].look;
        w.Put(looks[i].who, 16u);
        w.Put(PackItem(l.item), 31u);
        w.Put(l.gone ? 1u : 0u, 1u);
        w.Put(static_cast<uint32_t>(l.does), 4u);
        w.Put(l.which, 8u);
        w.Put(Steps(l.since, kSinceStep, kSinceMost), 10u);
        w.Put(Steps(l.lasts, kLastsStep, kLastsMost), 8u);
        w.Put(l.flies ? 1u : 0u, 1u);
        w.Put(l.bipod ? 1u : 0u, 1u);
        w.Put(l.hit < 0.0f ? kNoHit : Steps(l.hit, kHitStep, kNoHit - 1u), 7u);
        w.Put(l.hit_side, 2u);
        w.Put(l.hit_row, 2u);
        w.Put(0u, 5u);
        if (l.does == Does::Climbs) PutClimb(w, l.climb);
    }
    for (uint32_t i = 0u; i < h.guns; ++i) {
        const LyingGun& g = guns[i];
        w.Put(g.id & 0xFFFFu, 16u);
        w.Put(PackItem(g.item), 31u);
        w.Put(0u, 1u);
        for (const float v : { g.pos.x, g.pos.y, g.pos.z }) w.Put(static_cast<uint16_t>(static_cast<int16_t>(std::lround(clamp_val(v * 32.0f, -32767.0f, 32767.0f)))), 16u);
        w.Put(PackTurn(g.rot), 26u);
        w.Put(Steps(g.left, 0.5f, 63u), 6u);
    }
    const std::vector<uint8_t>& bits = w.Done();
    std::vector<uint8_t> out(sizeof(h) + bits.size());
    std::memcpy(out.data(), &h, sizeof(h));
    if (!bits.empty()) std::memcpy(out.data() + sizeof(h), bits.data(), bits.size());
    return out;
}

bool ReadLooks(const uint8_t* payload, size_t n, uint32_t& tick, std::vector<ToldLook>& looks, std::vector<LyingGun>& guns) {
    looks.clear();
    guns.clear();
    PktPeopleLooksHeader h{};
    if (n < sizeof(h)) return false;
    std::memcpy(&h, payload, sizeof(h));
    if (h.looks > kLooksPerPacket || h.guns > kLyingGunsPerPacket || n < sizeof(h) + (h.looks * kBitsPerLook + h.guns * kBitsPerGun) / 8u) return false;
    tick = h.server_tick;
    BitReader r(payload + sizeof(h), n - sizeof(h));
    bool good = true;
    for (uint32_t i = 0u; i < h.looks; ++i) {
        ToldLook t;
        SoldierLook& l = t.look;
        t.who = r.Get(16u);
        good = UnpackItem(r.Get(31u), l.item) && good;
        l.gone = r.Get(1u) != 0u;
        l.does = static_cast<Does>(r.Get(4u));
        l.which = static_cast<uint8_t>(r.Get(8u));
        l.since = static_cast<float>(r.Get(10u)) * kSinceStep;
        l.lasts = static_cast<float>(r.Get(8u)) * kLastsStep;
        l.flies = r.Get(1u) != 0u;
        l.bipod = r.Get(1u) != 0u;
        const uint32_t hit = r.Get(7u);
        l.hit = hit == kNoHit ? -1.0f : static_cast<float>(hit) * kHitStep;
        l.hit_side = static_cast<uint8_t>(r.Get(2u));
        l.hit_row = static_cast<uint8_t>(r.Get(2u));
        good = r.Get(5u) == 0u && (l.does != Does::Climbs || GetClimb(r, l.climb)) && t.who < kMaxSoldiers && l.does < Does::Count && (l.does != Does::Scene || (l.which >= 1u && l.which <= 24u)) &&
               (l.does != Does::Rises || (l.which >= 1u && l.which <= 2u)) && good;
        looks.push_back(t);
    }
    for (uint32_t i = 0u; i < h.guns; ++i) {
        LyingGun g;
        g.id = r.Get(16u);
        good = UnpackItem(r.Get(31u), g.item) && r.Get(1u) == 0u && good;
        for (float* v : { &g.pos.x, &g.pos.y, &g.pos.z }) *v = static_cast<float>(static_cast<int16_t>(r.Get(16u))) / 32.0f;
        g.rot = UnpackTurn(r.Get(26u));
        g.left = static_cast<float>(r.Get(6u)) * 0.5f;
        guns.push_back(g);
    }
    if (good && r.AtEnd()) return true;
    looks.clear();
    guns.clear();
    return false;
}

const std::vector<std::vector<uint8_t>>& LooksOut::Take(const RenderFrameData& f, uint32_t tick) {
    if (f.time_sec < time_ - 1.0f) Forget(); // another round
    out_.clear();
    time_ = f.time_sec;
    tick_ = tick;
    for (Told& t : of_) t.there = false;
    const size_t n = std::min(f.soldier_looks.size(), f.soldier_ids.size());
    for (size_t i = 0u; i < n; ++i) {
        const uint32_t who = f.soldier_ids[i];
        if (who >= kMaxSoldiers) continue;
        if (who >= of_.size()) of_.resize(static_cast<size_t>(who) + 1u);
        Told& t = of_[who];
        const SoldierLook& l = f.soldier_looks[i];
        const uint64_t key = KeyOf(l) | (1ull << 63u); // 0: nothing told yet
        const float began = f.time_sec - l.since;
        const bool anew = l.does != Does::Nothing && l.since < kLongAgo && std::fabs(began - t.began) > 0.1f;
        const float hit = l.hit < 0.0f ? -1.0f : f.time_sec - l.hit;
        const bool struck = hit >= 0.0f && std::fabs(hit - t.hit) > 0.03f;
        if (struck) t.hit = hit;
        if (key != t.key || anew || struck) {
            t.key = key;
            t.began = began;
            t.news = kRepeats;
        }
        t.look = l;
        t.there = true;
    }
    for (Gun& g : guns_) g.there = false;
    for (const LyingGun& g : f.lying_guns) {
        auto it = std::find_if(guns_.begin(), guns_.end(), [&](const Gun& k) { return k.now.id == g.id; });
        if (it == guns_.end()) {
            guns_.push_back({ g, g, tick - kGunEvery, kRepeats, true });
            continue;
        }
        it->there = true;
        it->now = g;
        if (distance_sq(g.pos, it->told.pos) > 0.02f * 0.02f || Alike(g.rot, it->told.rot) < 0.9999f) it->news = kRepeats;
    }
    if ((tick & 1u) != 0u) return out_;

    std::vector<ToldLook> looks;
    std::vector<LyingGun> guns;
    uint32_t bits = 0u;
    const auto add = [&](uint32_t who) {
        looks.push_back({ who, of_[who].look });
        bits += BitsOf(of_[who].look);
    };
    const auto send = [&] {
        bits = 0u;
        if (looks.empty() && guns.empty()) return;
        out_.push_back(WriteLooks(tick, looks, guns));
        looks.clear();
        guns.clear();
    };
    for (uint32_t who = 0u; who < of_.size() && out_.size() < 4u; ++who) {
        Told& t = of_[who];
        if (t.news == 0u) continue;
        if (!t.there) { t.news = 0u; continue; }
        --t.news;
        add(who);
        if (looks.size() == kLooksPerPacket || bits > kBitsPerPacket) send();
    }
    // And some of all the others: everybody within two to four seconds
    const uint32_t all = static_cast<uint32_t>(of_.size());
    for (uint32_t k = 0u, some = (all + 119u) / (all > 400u ? 120u : 60u); k < some && looks.size() < kLooksPerPacket && bits < kBitsPerPacket && all > 0u; ++k) {
        cursor_ = (cursor_ + 1u) % all;
        if (of_[cursor_].there) add(cursor_);
    }
    for (Gun& g : guns_) {
        if (guns.size() == kLyingGunsPerPacket || bits + (guns.size() + 1u) * kBitsPerGun > kBitsPerPacket) break;
        const uint32_t since = tick - g.sent;
        if (!g.there) g.now.item = {}; // that is how they hear that it is gone
        if (!g.there && g.told.item.kind != Kind::None) g.news = kRepeats + 1u;
        if (since < kGunEvery || (g.news == 0u && since < kGunAgain + g.now.id % 32u)) continue;
        if (g.news > 0u) --g.news;
        g.sent = tick;
        g.told = g.now;
        guns.push_back(g.now);
    }
    std::erase_if(guns_, [](const Gun& g) { return !g.there && g.news == 0u && g.told.item.kind == Kind::None; });
    send();
    return out_;
}

std::vector<std::vector<uint8_t>> LooksOut::Everything() const {
    std::vector<std::vector<uint8_t>> out;
    std::vector<ToldLook> looks;
    std::vector<LyingGun> guns;
    uint32_t bits = 0u;
    for (uint32_t who = 0u; who < of_.size(); ++who) {
        if (of_[who].there) looks.push_back({ who, of_[who].look });
        if (of_[who].there) bits += BitsOf(of_[who].look);
        if (looks.size() < kLooksPerPacket && bits < kBitsPerPacket && who + 1u < of_.size()) continue;
        if (!looks.empty()) out.push_back(WriteLooks(tick_, looks, guns));
        looks.clear();
        bits = 0u;
    }
    for (size_t k = 0u; k < guns_.size(); ++k) {
        if (guns_[k].there) guns.push_back(guns_[k].now);
        if (guns.size() < kLyingGunsPerPacket && k + 1u < guns_.size()) continue;
        if (!guns.empty()) out.push_back(WriteLooks(tick_, looks, guns));
        guns.clear();
    }
    return out;
}

void LooksIn::Take(const uint8_t* payload, size_t n) {
    uint32_t tick = 0u;
    std::vector<ToldLook> looks;
    std::vector<LyingGun> guns;
    if (!ReadLooks(payload, n, tick, looks, guns)) return;
    const auto late = [&](uint32_t known) { return static_cast<int32_t>(tick - known) < 0; };
    for (const ToldLook& t : looks) {
        if (t.who >= of_.size()) of_.resize(static_cast<size_t>(t.who) + 1u);
        Known& k = of_[t.who];
        if (k.any && late(k.tick)) continue;
        // The own clock runs more evenly than packets come in
        const bool same = k.any && KeyOf(k.look) == KeyOf(t.look) && std::fabs(k.look.since - t.look.since) < 0.1f;
        const float since = k.look.since, lasts = k.look.lasts, hit = k.look.hit;
        const bool same_hit = k.any && hit >= 0.0f && t.look.hit >= 0.0f && std::fabs(hit - t.look.hit) < 0.08f && k.look.hit_row == t.look.hit_row;
        k.look = t.look;
        if (same_hit) k.look.hit = hit;
        if (same) {
            k.look.since = since;
            k.look.lasts = lasts;
        }
        k.tick = tick;
        k.any = true;
    }
    for (const LyingGun& g : guns) {
        auto it = std::find_if(guns_.begin(), guns_.end(), [&](const Gun& k) { return k.told.id == g.id; });
        if (it != guns_.end() && late(it->tick)) continue;
        if (g.item.kind == Kind::None) {
            if (it != guns_.end()) guns_.erase(it);
            continue;
        }
        if (it == guns_.end()) {
            guns_.push_back({ g, g, tick, 0.0f });
            continue;
        }
        it->told = g;
        it->shown.item = g.item;
        it->shown.left = g.left;
        it->tick = tick;
        it->quiet = 0.0f;
    }
}

void LooksIn::Step(float dt) {
    for (Known& k : of_) {
        if (k.look.hit >= 0.0f && (k.look.hit += dt) > kHitStep * static_cast<float>(kNoHit)) k.look.hit = -1.0f;
        if (k.look.does == Does::Nothing) continue;
        k.look.since += dt;
        if (k.look.does == Does::Scene && k.look.lasts > 0.0f) k.look.lasts += dt;
    }
    const float near_it = 1.0f - std::exp(-25.0f * dt);
    for (Gun& g : guns_) {
        g.quiet += dt;
        g.shown.left = std::max(0.0f, g.shown.left - dt);
        if (distance_sq(g.shown.pos, g.told.pos) > 9.0f) g.shown.pos = g.told.pos;
        g.shown.pos = lerp(g.shown.pos, g.told.pos, near_it);
        g.shown.rot = Between(g.shown.rot, g.told.rot, near_it);
    }
    std::erase_if(guns_, [](const Gun& g) { return g.quiet > kGunForgotten; });
}

SoldierLook LooksIn::Of(uint32_t who) const { return who < of_.size() && of_[who].any ? of_[who].look : SoldierLook{}; }

void LooksIn::Guns(std::vector<LyingGun>& out) const {
    out.clear();
    for (const Gun& g : guns_) out.push_back(g.shown);
}

} // namespace turncoat::net

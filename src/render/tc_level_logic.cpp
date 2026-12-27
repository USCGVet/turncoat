#include "tc_level_logic.h"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace turncoat::render {
namespace {

using Node = TcLogicNode;

constexpr uint32_t kMe = UINT32_MAX;     // among those who are inside of an area
constexpr double kAlways = -1e6;         // when something began that was there before the match
constexpr size_t kMostCalls = 4096u;     // of one step: wires that lead in a circle must not keep it going

constexpr uint32_t kRestart = TcFieldId("Restart");
constexpr uint32_t kIn = TcFieldId("In"), kOut = TcFieldId("Out"), kValue = TcFieldId("Value");
constexpr uint32_t kStart = TcFieldId("Start"), kStop = TcFieldId("Stop"), kFinished = TcFieldId("OnFinished"), kStarted = TcFieldId("OnStarted");
constexpr uint32_t kEnable = TcFieldId("Enable"), kDisable = TcFieldId("Disable");
constexpr uint32_t kEnter = TcFieldId("OnEnter"), kLeave = TcFieldId("OnLeave"), kInside = TcFieldId("OnInsideArea");
constexpr uint32_t kForPlayer = TcFieldId("OnTriggerOnlyForPlayer");
constexpr uint32_t kSetTrue = TcFieldId("SetTrue"), kSetFalse = TcFieldId("SetFalse"), kTurn = TcFieldId("Toggle");
constexpr uint32_t kOnTrue = TcFieldId("OnTrue"), kOnFalse = TcFieldId("OnFalse");
constexpr uint32_t kSuccess = TcFieldId("OnSuccess"), kFail = TcFieldId("OnFail");
constexpr uint32_t kOpen = TcFieldId("Open"), kClose = TcFieldId("Close");
constexpr uint32_t kA = TcFieldId("A"), kB = TcFieldId("B");
constexpr uint32_t kIntensity = TcFieldId("Intensity"), kRadius = TcFieldId("Radius"), kVisible = TcFieldId("Visible");
constexpr uint32_t kImpulse = TcFieldId("Impulse"), kDestroyed = TcFieldId("OnDestroyed");
constexpr uint32_t kWay[] = { TcFieldId("Out0"), TcFieldId("Out1"), TcFieldId("Out2"), TcFieldId("Out3"),
                              TcFieldId("Out4"), TcFieldId("Out5"), TcFieldId("Out6"), TcFieldId("Out7") };

} // namespace

void TcLevelLogic::SetLevel(std::shared_ptr<const TcLogicData> data, uint32_t seed) {
    *this = TcLevelLogic{};
    if (!data || data->nodes.empty()) return;
    if (seed == 0u) seed = static_cast<uint32_t>(std::chrono::steady_clock::now().time_since_epoch().count());
    random_ = (seed * 2654435761u) | 1u;
    data_ = std::move(data);
    own_only_.assign(data_->nodes.size(), 0u);
    for (size_t i = 0u; i < data_->nodes.size(); ++i) {
        const Node& n = data_->nodes[i];
        if (n.kind != Node::Trigger) continue;
        own_only_[i] = std::all_of(n.wires.begin(), n.wires.end(), [&](const TcLogicWire& w) { return data_->nodes[w.to].kind == Node::OwnOnly; }) ? 1u : 0u;
    }
    Restart();
}

void TcLevelLogic::Restart() {
    states_.assign(data_ ? data_->nodes.size() : 0u, {});
    calls_.clear();
    sounds_.clear();
    lamps_.clear();
    flights_.assign(data_ ? data_->movers.size() : 0u, {});
    things_.clear();
    mode_ = 0u;
    watches_others_ = false;
}

const TcLevelLogic::State& TcLevelLogic::At(int32_t node) const {
    static const State kNone;
    return node >= 0 && static_cast<size_t>(node) < states_.size() ? states_[static_cast<size_t>(node)] : kNone;
}

float TcLevelLogic::Random() {
    random_ ^= random_ << 13;
    random_ ^= random_ >> 17;
    random_ ^= random_ << 5;
    return static_cast<float>(random_ >> 8) * (1.0f / 16777216.0f);
}

// ------------------------------------------------------------------------------------------------------------- the wires

void TcLevelLogic::Send(uint32_t node, uint32_t id, bool mine) {
    for (const TcLogicWire& w : data_->nodes[node].wires) if (!w.value && w.out == id) calls_.push_back({ w.to, w.in, 0.0f, false, mine });
}

void TcLevelLogic::Put(uint32_t node, uint32_t id, float value) {
    for (const TcLogicWire& w : data_->nodes[node].wires) if (w.value && w.out == id) calls_.push_back({ w.to, w.in, value, true, false });
}

void TcLevelLogic::Settle() {
    for (size_t i = 0u; i < calls_.size() && i < kMostCalls; ++i) {
        const Call c = calls_[i];
        if (Here(c.node)) Take(c);
    }
    calls_.clear();
}

// ------------------------------------------------------------------------------------------------------------- the nodes

void TcLevelLogic::Reset(uint32_t node) {
    const Node& n = data_->nodes[node];
    State& s = states_[node];
    s = State{};
    if (!Here(node)) return;
    switch (n.kind) {
        case Node::Trigger: case Node::Flag: case Node::Gate: case Node::Thing: s.on = n.begins; break;
        case Node::Effect: s.on = n.begins; s.since = kAlways; break;
        case Node::Lamp: s.on = n.begins; s.a = s.b = -1.0f; break;
        case Node::Nearness: s.on = true; s.a = -1.0f; break;
        case Node::Compare: s.a = n.a; s.b = n.b; break;
        default: break;
    }
}

// What the mode of the match brings with it wakes up, what does not belong to it falls asleep
void TcLevelLogic::Begin(uint8_t before) {
    const uint32_t count = static_cast<uint32_t>(data_->nodes.size());
    const auto fresh = [&](uint32_t i) { return Here(i) && !In(data_->nodes[i], before); };
    for (uint32_t i = 0u; i < count; ++i) if (fresh(i) || !Here(i)) Reset(i);
    for (uint32_t i = 0u; i < count; ++i) if (fresh(i) && data_->nodes[i].kind == Node::Hub) Put(i, kOut, 0.0f);
    Settle();
    // How the switches stand is known before anything happens
    for (uint32_t i = 0u; i < count; ++i) {
        const Node& n = data_->nodes[i];
        if (!fresh(i) || n.kind != Node::Flag) continue;
        for (const TcLogicWire& w : n.wires) {
            const Node::Kind to = data_->nodes[w.to].kind;
            if (w.value && to == Node::FlagEvents) states_[w.to].on = n.begins;
            else if (w.value && (to == Node::Hub || to == Node::Thing)) calls_.push_back({ w.to, w.in, n.begins ? 1.0f : 0.0f, true, false });
        }
    }
    for (uint32_t i = 0u; i < count; ++i) {
        const Node& n = data_->nodes[i];
        if (!fresh(i) || !Works(i) || !n.begins) continue;
        switch (n.kind) {
            case Node::FlagEvents: Send(i, states_[i].on ? kOnTrue : kOnFalse, false); break;
            case Node::Compare: case Node::Wait: case Node::Dice: calls_.push_back({ i, kIn, 0.0f, false, false }); break;
            case Node::Sequence: case Node::Sound: calls_.push_back({ i, kStart, 0.0f, false, false }); break;
            default: break;
        }
    }
    Settle();
}

void TcLevelLogic::Decide(uint32_t node) {
    static constexpr uint32_t kLess = TcFieldId("A<B"), kMore = TcFieldId("A>B"), kSame = TcFieldId("A=B"),
                              kLessOrSame = TcFieldId("A<=B"), kMoreOrSame = TcFieldId("A>=B");
    const State& s = states_[node];
    if (s.a < s.b) { Send(node, kLess, false); Send(node, kLessOrSame, false); }
    else if (s.a > s.b) { Send(node, kMore, false); Send(node, kMoreOrSame, false); }
    else { Send(node, kSame, false); Send(node, kLessOrSame, false); Send(node, kMoreOrSame, false); }
}

void TcLevelLogic::Take(const Call& c) {
    const Node& n = data_->nodes[c.node];
    State& s = states_[c.node];
    if (c.is_value) {
        switch (n.kind) {
            case Node::Relay: Put(c.node, c.id, c.value); break;
            case Node::Hub: Put(c.node, kOut, c.value); break;
            case Node::Thing: if (c.id == kVisible) s.on = c.value > 0.5f; break;
            case Node::Compare: {
                float& mine = c.id == kB ? s.b : s.a;
                if ((c.id != kA && c.id != kB) || mine == c.value) break;
                mine = c.value;
                if (n.on_change) Decide(c.node);
                break;
            }
            case Node::Flag: case Node::FlagEvents: {
                const bool on = c.value > 0.5f;
                if (on == s.on || (c.id != kValue && c.id != kIn)) break;
                s.on = on;
                Send(c.node, on ? kOnTrue : kOnFalse, false);
                Put(c.node, kValue, c.value);
                Put(c.node, kOut, c.value);
                break;
            }
            case Node::Lamp:
                if (c.id == kIntensity) s.a = std::max(0.0f, c.value);
                else if (c.id == kRadius) s.b = std::max(0.0f, c.value);
                else if (c.id == kVisible) s.on = c.value > 0.5f;
                break;
            default: break;
        }
        return;
    }
    switch (n.kind) {
        case Node::Relay: Send(c.node, c.id, c.mine); break;
        case Node::OwnOnly: if (c.id == kIn && c.mine) Send(c.node, kForPlayer, true); break;
        case Node::Trigger:
            if (c.id == kEnable) { s.on = true; s.spent = false; }
            else if (c.id == kDisable) { s.on = false; s.inside.clear(); }
            break;
        case Node::Compare: if (c.id == kIn) Decide(c.node); break;
        case Node::Flag: {
            const bool on = c.id == kSetTrue || (c.id == kTurn && !s.on);
            if (on == s.on || (c.id != kSetTrue && c.id != kSetFalse && c.id != kTurn)) break;
            s.on = on;
            Send(c.node, on ? kOnTrue : kOnFalse, c.mine);
            Put(c.node, kValue, on ? 1.0f : 0.0f);
            Put(c.node, kOut, on ? 1.0f : 0.0f);
            break;
        }
        case Node::Wait:
            if (c.id == kRestart) s.due.clear(); // it waits from the beginning again, for the next plane to cross the sky
            else if (c.id != kIn || s.spent || (n.one_at_a_time && !s.due.empty())) break;
            s.spent = n.once;
            s.due.push_back({ now_ + n.a + (n.b - n.a) * Random(), c.mine });
            break;
        case Node::Dice: if (c.id == kIn) Send(c.node, Random() < n.a ? kSuccess : kFail, c.mine); break;
        case Node::Sequence:
            if (c.id == kStart && !s.on) {
                s.on = true;
                s.a = 0.0f;
                s.since = now_;
                Send(c.node, kStarted, c.mine);
            } else if (c.id == kStop) {
                s.on = false;
            }
            break;
        case Node::Gate:
            if (c.id == kOpen) s.on = true;
            else if (c.id == kClose) s.on = false;
            else if (c.id == kIn && s.on && Works(c.node)) Send(c.node, kOut, c.mine);
            break;
        case Node::Switch:
            if (c.id == kIn) Send(c.node, kWay[s.starts++ % std::clamp(static_cast<uint32_t>(n.a), 1u, 8u)], c.mine);
            break;
        case Node::Splitter: // its ways out are Out1, Out2 and so on, all at once, or only OnImpulse
            if ((c.id != kIn && c.id != kImpulse) || s.spent) break;
            s.spent = n.once;
            for (const TcLogicWire& w : n.wires) if (!w.value) calls_.push_back({ w.to, w.in, 0.0f, false, c.mine });
            break;
        case Node::Effect:
            if (c.id == kStart) {
                if (!s.on) s.since = now_;
                s.on = true;
                ++s.starts;
                if (n.heard && n.mover < 0) sounds_.push_back({ n.name, n.pos() });
            } else if (c.id == kStop) {
                s.on = false;
            }
            break;
        case Node::Sound:
            if (c.id == kStart && n.mover < 0 && !n.loops) sounds_.push_back({ n.name, n.pos() });
            else if (c.id == kStart) { s.on = true; ++s.starts; }
            else if (c.id == kStop) s.on = false;
            break;
        case Node::Lamp:
            if (c.id == kEnable) s.on = true;
            else if (c.id == kDisable) s.on = false;
            break;
        default: break;
    }
}

// Who has come into an area and who has left it. Somebody who dies or is taken out of the match leaves it as well.
void TcLevelLogic::Look(uint32_t node, const Vec3* me, const std::vector<Person>& others) {
    const Node& n = data_->nodes[node];
    State& s = states_[node];
    if (!s.on || s.spent) return;
    const auto in = [&](const Vec3& p) {
        for (const TcLogicArea& a : n.areas) if (a.Distance(p) <= 0.0f) return true;
        return false;
    };
    now_inside_.clear();
    if (own_only_[node] == 0u) {
        for (const Person& p : others) {
            if (!in(p.pos)) continue;
            now_inside_.push_back(p.id);
            if (n.once) break; // the first one is enough
        }
    }
    if (me && in(*me)) now_inside_.push_back(kMe);
    std::sort(now_inside_.begin(), now_inside_.end());
    for (const uint32_t who : now_inside_) {
        if (std::binary_search(s.inside.begin(), s.inside.end(), who)) continue;
        Send(node, kEnter, who == kMe);
        Send(node, kInside, who == kMe);
        s.spent = n.once;
    }
    for (const uint32_t who : s.inside) {
        if (!std::binary_search(now_inside_.begin(), now_inside_.end(), who)) Send(node, kLeave, who == kMe);
    }
    s.inside.swap(now_inside_);
}

void TcLevelLogic::Play(uint32_t node, float dt) {
    const Node& n = data_->nodes[node];
    State& s = states_[node];
    while (s.on && dt > 0.0f) {
        const float from = s.a, to = std::min(from + dt, n.length);
        for (const Node::Event& e : n.events) if (e.at >= from && (e.at < to || (e.at <= to && to >= n.length))) Send(node, e.id, false);
        s.a = to;
        dt -= to - from;
        if (to < n.length) break;
        s.a = 0.0f;
        if (n.loops) continue;
        s.on = false;
        for (const Node::Track& t : n.tracks) Put(node, t.id, t.At(n.length));
        Send(node, kFinished, false);
        return;
    }
    if (s.on) for (const Node::Track& t : n.tracks) Put(node, t.id, t.At(s.a));
}

// Where everything is that the sequences move. What rides on something ends with its flight.
void TcLevelLogic::Fly(float dt) {
    for (size_t m = 0u; m < flights_.size(); ++m) {
        const TcLogicMover& mover = data_->movers[m];
        const TcLogicMover::Way* way = nullptr;
        for (const TcLogicMover::Way& w : mover.ways) {
            if (Here(w.sequence) && states_[w.sequence].on && (!way || states_[w.sequence].since > states_[way->sequence].since)) way = &w;
        }
        Flight& f = flights_[m];
        f.on = way != nullptr;
        if (!way) continue;
        const float t = states_[way->sequence].a;
        // Planes wait for their turn and stay at their end in mid-air, far out behind the city. Nobody is to see them there.
        f.under_way = data_->nodes[way->sequence].loops || std::any_of(way->parts.begin(), way->parts.end(), [&](const MoveCurve& c) { return !c.keys.empty() && t >= c.keys.front().time && t <= c.keys.back().time; });
        Mat4 world = MovedBy(way->parts, t) * mover.around;
        if (mover.on >= 0) world = world * flights_[static_cast<size_t>(mover.on)].world;
        f.velocity = t > dt && dt > 0.0f ? (world.transform_point({}) - f.world.transform_point({})) * (1.0f / dt) : Vec3{};
        f.world = world;
    }
    things_.clear();
    for (uint32_t i = 0u; i < static_cast<uint32_t>(data_->nodes.size()); ++i) {
        const Node& n = data_->nodes[i];
        State& s = states_[i];
        if (n.kind < Node::Effect || !Here(i)) continue;
        const Flight* f = n.mover >= 0 ? &flights_[static_cast<size_t>(n.mover)] : nullptr;
        if (n.kind == Node::Thing) {
            const int32_t picture = n.pictures > 1u ? static_cast<int32_t>(static_cast<uint64_t>(std::max(0.0, now_ - n.late) * n.per_second) % n.pictures) : 0;
            if (s.on && !s.broken && n.mesh >= 0 && (!f || (f->on && f->under_way))) things_.push_back({ i, n.mesh + picture, f != nullptr, f ? n.place * f->world : n.place });
        } else if (f && !f->on) {
            s.on = false;
        } else if (f && s.on && (n.kind == Node::Sound || n.heard)) {
            sounds_.push_back({ n.name, f->world.transform_point(n.pos()), (i + 1u) | (s.starts << 16), f->velocity });
        } else if (n.kind == Node::Sound && n.loops && s.on) {
            sounds_.push_back({ n.name, n.pos(), (i + 1u) | (s.starts << 16) });
        }
    }
}

void TcLevelLogic::SeeDamage(const std::vector<PieceMaskState>& damaged) {
    for (uint32_t i = 0u; i < static_cast<uint32_t>(states_.size()); ++i) {
        const Node& n = data_->nodes[i];
        if (n.stands_for < 0 || !Here(i)) continue;
        State& s = states_[i];
        const bool was = s.broken;
        s.broken = std::any_of(damaged.begin(), damaged.end(), [&](const PieceMaskState& p) { return p.placement_idx == static_cast<uint32_t>(n.stands_for); });
        if (s.broken && !was && n.kind == Node::Object) Send(i, kDestroyed, false);
    }
}

// -------------------------------------------------------------------------------------------------------------- the clock

void TcLevelLogic::Step(float dt, uint8_t mode, const Vec3& eye, const Vec3* me, const std::vector<Person>& others) {
    sounds_.clear();
    lamps_.clear();
    if (!data_) return;
    now_ += dt;
    if (mode != mode_) {
        const uint8_t before = mode_;
        mode_ = mode;
        Begin(before);
    }
    const uint32_t count = static_cast<uint32_t>(data_->nodes.size());
    for (uint32_t i = 0u; i < count; ++i) {
        if (!Here(i)) continue;
        const Node& n = data_->nodes[i];
        State& s = states_[i];
        if (n.kind == Node::Trigger) {
            if (Works(i)) Look(i, me, others);
        } else if (n.kind == Node::Nearness && s.on) {
            float away = 1e9f;
            for (const TcLogicArea& a : n.areas) away = std::min(away, a.Distance(eye));
            const float value = clamp_val(1.0f - away / std::max(n.a, 0.01f), 0.0f, 1.0f);
            if (value != s.a) Put(i, kOut, value);
            s.a = value;
        } else if (n.kind == Node::Sequence) {
            Play(i, dt);
        } else if (n.kind == Node::Wait) {
            for (const State::Due& d : s.due) if (d.at <= now_) Send(i, kOut, d.mine);
            std::erase_if(s.due, [&](const State::Due& d) { return d.at <= now_; });
        }
    }
    Settle();
    Fly(dt);
    watches_others_ = false;
    for (uint32_t i = 0u; i < count; ++i) {
        const Node& n = data_->nodes[i];
        const State& s = states_[i];
        if (!Here(i)) continue;
        if (n.kind == Node::Trigger) watches_others_ = watches_others_ || (own_only_[i] == 0u && s.on && !s.spent && Works(i));
        else if (n.kind == Node::Lamp && (!s.on || s.a >= 0.0f || s.b >= 0.0f)) lamps_.push_back({ n.lamp, s.on ? s.a : 0.0f, s.b });
    }
}

} // namespace turncoat::render

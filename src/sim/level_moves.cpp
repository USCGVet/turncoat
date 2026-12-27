#include "level_moves.h"

#include <algorithm>
#include <cmath>

namespace turncoat::sim {

void LevelMoves::Build(const LoadedLevel& level, ShotWorld& shots, StaticCollider& collider, DestructionWorld& destruction) {
    *this = LevelMoves{};
    shots_ = &shots;
    collider_ = &collider;
    destruction_ = &destruction;
    sequences_ = level.sequences;
    times_.assign(sequences_.size(), -1.0f);
    movers_ = InitialMovers(level, false);
    for (const LevelSequence& s : sequences_) {
        Run r;
        r.lo = { 1e9f, 1e9f };
        r.hi = { -1e9f, -1e9f };
        for (const LevelArea& a : s.starts) {
            for (const Vec2& p : a.outline) {
                r.lo = { std::min(r.lo.x, p.x), std::min(r.lo.y, p.y) };
                r.hi = { std::max(r.hi.x, p.x), std::max(r.hi.y, p.y) };
            }
        }
        if (!s.starts.empty()) {
            constexpr float kClose = 6.0f; // m
            Row* row = !rows_.empty() && rows_.back().to == runs_.size() ? &rows_.back() : nullptr;
            if (!row || r.lo.x > row->hi.x + kClose || r.hi.x < row->lo.x - kClose || r.lo.y > row->hi.y + kClose || r.hi.y < row->lo.y - kClose) {
                rows_.push_back({ runs_.size(), runs_.size(), r.lo, r.hi });
                row = &rows_.back();
            }
            row->to = runs_.size() + 1u;
            row->lo = { std::min(row->lo.x, r.lo.x), std::min(row->lo.y, r.lo.y) };
            row->hi = { std::max(row->hi.x, r.hi.x), std::max(row->hi.y, r.hi.y) };
        }
        runs_.push_back(std::move(r));
    }
    for (const LevelLift& h : level.lifts) {
        Lift l;
        l.how = h;
        l.to = h.frame.inverse();
        lifts_.push_back(std::move(l));
    }
    for (const LevelBelt& h : level.belts) {
        Belt b;
        b.how = h;
        b.to = h.frame.inverse();
        for (int k = 0; k < 4; ++k) {
            const float z = (k & 2) != 0 ? h.Length() : 0.0f;
            b.box.expand(h.frame.transform_point({ (k & 1) != 0 ? h.half_width + 0.1f : -h.half_width - 0.1f, h.SlopeAt(z) + ((k & 2) != 0 ? 0.0f : -0.35f), z }));
        }
        belts_box_.expand(b.box);
        belts_.push_back(std::move(b));
    }
    section_.assign(sequences_.size(), -1);
    pace_.assign(sequences_.size(), 1.0f);
    dead_.assign(sequences_.size(), false);
    if (level.power.Empty()) return;
    for (size_t i = 0u; i < sequences_.size(); ++i) {
        if (runs_[i].lo.x <= runs_[i].hi.x) section_[i] = level.power.At({ (runs_[i].lo.x + runs_[i].hi.x) * 0.5f, sequences_[i].starts.front().y0 + 1.0f, (runs_[i].lo.y + runs_[i].hi.y) * 0.5f });
    }
    for (const LevelLift& h : level.lifts) section_[h.sequence] = level.power.At(h.frame.transform_point({ 0.0f, h.rise + 1.0f, h.stops[1].out + 0.5f }));
    for (const LevelBelt& h : level.belts) section_[h.sequence] = level.power.At(h.frame.transform_point({ 0.0f, h.high, h.Length() }));
}

void LevelMoves::Power(const std::vector<PowerState>& now) {
    for (size_t i = 0u; i < section_.size(); ++i) {
        const PowerState* const s = section_[i] >= 0 && static_cast<size_t>(section_[i]) < now.size() ? &now[static_cast<size_t>(section_[i])] : nullptr;
        pace_[i] = s ? PowerPace(*s) : 1.0f;
        dead_[i] = s && s->off;
    }
    for (Lift& l : lifts_) {
        const int32_t k = section_.empty() ? -1 : section_[l.how.sequence];
        l.dark = k >= 0 && dead_[l.how.sequence] ? now[static_cast<size_t>(k)].since : -1.0f;
    }
}

void LevelMoves::Reset(uint8_t mode_bit) {
    mode_ = mode_bit;
    for (size_t i = 0u; i < runs_.size(); ++i) {
        runs_[i].over = false;
        runs_[i].runs = sequences_[i].auto_start && (sequences_[i].modes & mode_) != 0u;
        runs_[i].seen.clear();
        times_[i] = runs_[i].runs ? 0.0f : -1.0f;
    }
    for (Lift& l : lifts_) {
        Lift fresh;
        fresh.how = l.how;
        fresh.to = l.to;
        l = std::move(fresh);
        times_[l.how.sequence] = 0.0f;
    }
    place();
    shifts_.clear();
}

void LevelMoves::Stands(uint32_t who, const Vec3& feet, float height, bool waits, const Vec2& look) {
    constexpr float kInFront = 1.3f, kPatience = 0.35f; // m in front of the doors, s to stand there
    for (Lift& l : lifts_) {
        const LevelLift& h = l.how;
        const Vec3 p = l.to.transform_point(feet);
        if (std::fabs(p.x) > 4.0f || p.z < -h.depth - 0.5f || p.z > 6.0f) continue;
        const Vec3 facing = l.to.transform_dir({ look.x, 0.0f, look.y });
        const auto seen = [&](std::vector<Lift::Seen>& all) -> Lift::Seen& {
            if (who >= all.size()) all.resize(static_cast<size_t>(who) + 1u);
            Lift::Seen& s = all[who];
            if (s.tick + 1u != tick_) s.since = clock_;
            return s;
        };
        const bool in = std::fabs(p.x) < h.half_width + 0.1f && p.z < 0.0f && p.y > l.y - 0.6f && p.y < l.y + h.height;
        bool wants = false;
        if (in) {
            Lift::Seen& s = seen(l.riders);
            l.came = l.came || s.since == clock_;
            s.tick = tick_;
            ++l.inside;
            wants = p.z > -0.8f && facing.z > 0.3f; // out again
        }
        for (int k = 0; k < 2; ++k) {
            const LevelLift::Stop& s = h.stops[k];
            if (std::fabs(p.y - (k == 0 ? 0.0f : h.rise)) > 0.7f) continue;
            if (k == l.stop && p.x > s.left - 0.3f && p.x < s.right + 0.3f && p.z > -0.27f && p.z < 0.45f) l.blocked = true;
            wants = wants || (!in && p.z < s.out + kInFront && p.x > s.left - 0.5f && p.x < s.right + 0.5f && facing.z < -0.3f);
            if (!wants) continue;
            Lift::Seen& w = seen(l.waiters);
            w.tick = tick_;
            if (clock_ - w.since >= kPatience) l.called[k] = true;
        }
    }
    for (const Row& row : rows_) {
        if (feet.x < row.lo.x || feet.x > row.hi.x || feet.z < row.lo.y || feet.z > row.hi.y) continue;
        for (size_t i = row.from; i < row.to; ++i) {
            Run& r = runs_[i];
            if (feet.x < r.lo.x || feet.x > r.hi.x || feet.z < r.lo.y || feet.z > r.hi.y || (sequences_[i].modes & mode_) == 0u) continue;
            const std::vector<LevelArea>& areas = sequences_[i].starts;
            if (std::none_of(areas.begin(), areas.end(), [&](const LevelArea& a) { return a.Holds(feet, height); })) continue;
            if (who >= r.seen.size()) r.seen.resize(static_cast<size_t>(who) + 1u, 0u);
            const bool enters = r.seen[who] + 1u != tick_;
            r.seen[who] = tick_;
            if (r.runs || r.over || !(enters || waits || sequences_[i].again)) continue;
            r.runs = true;
            times_[i] = 0.0f;
        }
    }
}

int32_t LevelMoves::LiftFor(const Vec3& feet) const {
    for (size_t i = 0u; i < lifts_.size(); ++i) {
        const Lift& l = lifts_[i];
        if (l.does == Lift::Does::Rides || l.sent || l.dark >= 0.0f) continue;
        if (l.Holds(feet, l.y)) return static_cast<int32_t>(i);
        if (l.does != Lift::Does::Open && l.does != Lift::Does::Opens) continue;
        const LevelLift::Stop& s = l.how.stops[l.stop];
        const Vec3 p = l.to.transform_point(feet);
        if (std::fabs(p.y - l.y) < 0.7f && p.z >= 0.0f && p.z < s.out + 1.6f && p.x > s.left - 1.0f && p.x < s.right + 1.0f) return static_cast<int32_t>(i);
    }
    return -1;
}

void LevelMoves::step_lift(Lift& l, float dt) {
    const LevelLift& h = l.how;
    const int other = 1 - l.stop;
    float& at = times_[h.sequence];
    const auto starts = [&] {
        at = h.LeavesAt(l.stop);
        l.does = Lift::Does::Rides;
        l.stop = other;
        l.served = false;
    };
    if (l.came) l.goes = true;
    if (l.inside == 0u) l.goes = false;
    if (l.dark >= 0.0f) without_current(l, dt);
    else switch (l.does) {
    case Lift::Does::Rests:
        l.left -= dt;
        if (l.left > 0.0f) break;
        if (l.goes || l.sent || (l.called[other] && (l.served || !l.called[l.stop]))) starts();
        else if (l.called[l.stop]) {
            at = h.ArrivesAt(l.stop);
            l.does = Lift::Does::Opens;
            l.left = 2.5f;
        }
        break;
    case Lift::Does::Rides:
        at += dt;
        if (at < (l.stop == 0 ? h.Round() : h.ArrivesAt(1))) break;
        at = h.ArrivesAt(l.stop);
        l.does = Lift::Does::Opens;
        l.goes = l.sent = false;
        l.left = 6.0f; // for whoever has come along
        break;
    case Lift::Does::Opens:
        at = std::min(at + dt, h.StandsOpen(l.stop));
        if (at >= h.StandsOpen(l.stop)) l.does = Lift::Does::Open;
        break;
    case Lift::Does::Open:
        l.served = true;
        l.left -= dt;
        if (l.came) l.left = 2.0f;
        if (l.blocked) l.left = std::max(l.left, 0.8f);
        else if (l.sent) l.left = 0.0f;
        else if (l.called[l.stop] && !l.goes && !l.called[other]) l.left = std::max(l.left, 1.5f);
        if (l.left > 0.0f) break;
        l.does = Lift::Does::Shuts;
        break;
    case Lift::Does::Shuts:
        if (l.blocked || (l.called[l.stop] && !l.goes && !l.sent && !l.called[other])) {
            at = 2.0f * h.StandsOpen(l.stop) - at;
            l.does = Lift::Does::Opens;
            l.left = 1.5f;
            break;
        }
        at += dt;
        if (at < h.LeavesAt(l.stop)) break;
        at = h.LeavesAt(l.stop);
        l.does = Lift::Does::Rests;
        l.left = 0.35f;
        break;
    }
    l.before = l.y;
    l.y = sequences_[h.sequence].moves[0].parts[1].At(at);
    l.inside = 0u;
    l.came = l.blocked = l.called[0] = l.called[1] = false;
}

// It comes to a stop where it is, creeps down to the lower floor after a while, and opens for whoever is inside
void LevelMoves::without_current(Lift& l, float dt) {
    constexpr float kHangs = 3.0f, kCreeps = 0.45f; // s, of its usual speed
    const LevelLift& h = l.how;
    float& at = times_[h.sequence];
    l.goes = l.sent = false;
    switch (l.does) {
    case Lift::Does::Rides: {
        const float pace = pace_[h.sequence] > 0.0f ? pace_[h.sequence] : (l.dark > kHangs ? kCreeps : 0.0f);
        const bool down = l.stop == 0;
        const float end = down ? h.Round() : h.LeavesAt(0);
        at += dt * pace * (down || pace_[h.sequence] > 0.0f ? 1.0f : -1.0f);
        if (down ? at < end : at > end && at < h.ArrivesAt(1)) break;
        l.stop = !down && at >= h.ArrivesAt(1) ? 1 : 0;
        at = h.ArrivesAt(l.stop);
        l.does = Lift::Does::Opens;
        break;
    }
    case Lift::Does::Rests:
        if (l.inside == 0u) break;
        at = h.ArrivesAt(l.stop);
        l.does = Lift::Does::Opens;
        break;
    case Lift::Does::Opens:
        at = std::min(at + 0.5f * dt, h.StandsOpen(l.stop));
        if (at >= h.StandsOpen(l.stop)) l.does = Lift::Does::Open;
        break;
    case Lift::Does::Open:
        l.left = 2.0f;
        break;
    case Lift::Does::Shuts:
        at = 2.0f * h.StandsOpen(l.stop) - at;
        l.does = Lift::Does::Opens;
        break;
    }
}

void LevelMoves::Step(float dt) {
    ++tick_;
    clock_ += dt;
    for (Lift& l : lifts_) step_lift(l, dt);
    for (size_t i = 0u; i < runs_.size(); ++i) {
        Run& r = runs_[i];
        const LevelSequence& s = sequences_[i];
        if (dead_[i] && !s.looping && !s.starts.empty() && s.returns && (s.modes & mode_) != 0u) { // springs push it open
            if (!r.runs) times_[i] = 0.0f;
            r.runs = true;
            if (times_[i] > s.OpenAt()) times_[i] = std::max(0.0f, s.length - times_[i]);
            times_[i] = std::min(times_[i] + dt, s.OpenAt());
            continue;
        }
        if (!r.runs) continue;
        times_[i] += s.looping ? dt * pace_[i] : dt;
        if (times_[i] < s.length) continue;
        if (s.looping) {
            times_[i] = std::fmod(times_[i], s.length);
        } else {
            r.runs = false;
            r.over = !s.returns;
            times_[i] = s.returns ? -1.0f : s.length;
        }
    }
    place();
}

void LevelMoves::place() {
    shifts_.clear();
    movers_.Apply(times_, [&](const LevelMovers::Object& o) {
        shots_->MovePlacement(o.how.placement, o.now);
        collider_->MovePlacement(o.how.placement, o.by);
        destruction_->MovePlacement(o.how.placement, o.now);
        shifts_.push_back({ o.how.placement, o.before.inverse() * o.now });
    });
}

} // namespace turncoat::sim

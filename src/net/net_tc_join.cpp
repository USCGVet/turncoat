#include "net_tc_join.h"

#include "../core/tc_hide_marks.h"
#include "../core/tc_names.h"
#include "../core/tc_rules.h"

#include <algorithm>
#include <cstdio>

namespace turncoat::net {

namespace {

constexpr float kSpotFades = 0.6f;       // s, as the HUD lets a mark go
constexpr float kFeetFollow = 14.0f, kViewFollows = 25.0f, kTurretFollows = 1.0f; // per second: how fast the server's word is taken over

Vec3 Ahead(float yaw) { return { std::sin(yaw), 0.0f, std::cos(yaw) }; }
Vec3 Aside(float yaw) { return { std::cos(yaw), 0.0f, -std::sin(yaw) }; }
float Share(float per_s, float dt) { return 1.0f - std::exp(-per_s * dt); }

struct Basis {
    Vec3 right, up, fwd;
    Basis(float yaw, float pitch) : right(Aside(yaw)) {
        fwd = Ahead(yaw) * std::cos(pitch) + Vec3{ 0.0f, std::sin(pitch), 0.0f };
        up = cross(fwd, right);
    }
};

NetOwnHead Between(const NetOwnHead& a, const NetOwnHead& b, float k) {
    // Another place, other eyes: there is no way in between
    const float far_off = a.body.rides && b.body.rides ? 12.0f : 3.0f; // a jet is fast
    if (a.away != b.away || a.body.own_eyes != b.body.own_eyes || a.body.rides != b.body.rides || a.body.sight != b.body.sight || a.body.tilt != b.body.tilt ||
        distance_sq(a.view.pos, b.view.pos) > far_off * far_off || dot(a.view.fwd, b.view.fwd) < 0.3f) return k < 1.0f ? a : b;
    NetOwnHead h = b;
    h.time_sec = lerp(a.time_sec, b.time_sec, k);
    h.body.feet = lerp(a.body.feet, b.body.feet, k);
    h.body.yaw = wrap_angle(a.body.yaw + wrap_angle(b.body.yaw - a.body.yaw) * k);
    h.body.pitch = lerp(a.body.pitch, b.body.pitch, k);
    h.body.pivot = lerp(a.body.pivot, b.body.pivot, k);
    h.body.turret_yaw = wrap_angle(a.body.turret_yaw + wrap_angle(b.body.turret_yaw - a.body.turret_yaw) * k);
    h.body.turret_pitch = lerp(a.body.turret_pitch, b.body.turret_pitch, k);
    h.view.pos = lerp(a.view.pos, b.view.pos, k);
    h.view.fwd = normalize(lerp(a.view.fwd, b.view.fwd, k), b.view.fwd);
    h.view.up = normalize(lerp(a.view.up, b.view.up, k), b.view.up);
    h.view.fov_deg = lerp(a.view.fov_deg, b.view.fov_deg, k);
    h.view.exposure_area = lerp(a.view.exposure_area, b.view.exposure_area, k);
    return h;
}

// What begins, begins when the clock has come to it. Until the next state everything goes on by itself.
TcOwnHands HandsAt(const NetOwnHead& a, const NetOwnHead* b, float clock) {
    TcOwnHands h = a.hands;
    const float since = clamp_val(clock - a.time_sec, 0.0f, 0.25f);
    h.RunOn(since);
    if (!b) return h;
    const TcOwnHands& to = b->hands;
    const float k = saturate(since / std::max(1e-4f, b->time_sec - a.time_sec));
    if (h.scene == to.scene && h.body == to.body && h.alive == to.alive && distance_sq(h.at, to.at) < 1.0f) {
        h.at = lerp(h.at, to.at, k);
        h.turned = wrap_angle(h.turned + wrap_angle(to.turned - h.turned) * k);
    }
    if (!h.arms || !to.arms) return h;
    h.sprint01 = lerp(h.sprint01, to.sprint01, k);
    h.aim01 = lerp(h.aim01, to.aim01, k);
    h.speed = lerp(h.speed, to.speed, k);
    h.yaw = wrap_angle(h.yaw + wrap_angle(to.yaw - h.yaw) * k);
    h.pitch = lerp(h.pitch, to.pitch, k);
    h.post_pitch = lerp(h.post_pitch, to.post_pitch, k);
    h.post_fov = lerp(h.post_fov, to.post_fov, k);
    return h;
}

} // namespace

void TcJoin::OwnState(const uint8_t* bytes, size_t n, bool plays, PlayerHudState& hud) {
    BitReader peek(bytes, n);
    const uint32_t tick = peek.Get(32u);
    if (Told()) {
        const int32_t late = static_cast<int32_t>(Newest().tick - tick);
        if (late >= 0 && late <= 600) return;
    }
    NetOwnHead h;
    if (!ReadOwnState(bytes, n, h, hud)) return;
    if (!Told()) denied_ = false;
    else if (h.denied != Newest().denied) denied_ = true;
    if (!Told() || plays != plays_ || h.time_sec <= Newest().time_sec || h.time_sec > Newest().time_sec + 2.0f) { // another round
        heard_n_ = 0u;
        in_step_ = false;
        Here();
        mine_ = false;
        clock_ = h.time_sec;
    } else {
        apart_ = lerp(apart_, clamp_val(h.time_sec - Newest().time_sec, 0.004f, 0.1f), 0.1f);
    }
    plays_ = plays;
    if (heard_n_ == heard_.size()) {
        std::move(heard_.begin() + 1, heard_.end(), heard_.begin());
        --heard_n_;
    }
    heard_[heard_n_++] = h;
    // The clock of the picture runs a little behind, so that there is nearly always a state on both sides of it
    const double off = h.time_sec - 1.5 * apart_ - clock_;
    clock_ += std::fabs(off) > 0.25 ? off : off * 0.1;

    // Packets do not arrive as evenly as they are sent, so a single one does not say much about how far ahead they are here
    for (uint32_t i = way_n_; i-- > 0u;) {
        if (way_[i].seq != h.input_seq) continue;
        const double ahead = way_[i].at + h.input_s - h.time_sec;
        ahead_ = in_step_ && std::fabs(ahead - ahead_) < 0.1 ? ahead_ + (ahead - ahead_) * 0.05 : ahead;
        in_step_ = true;
        break;
    }

    uint32_t gone = 0u;
    while (gone < out_n_ && static_cast<int32_t>(out_[gone].seq - h.input_seq) <= 0) ++gone;
    std::move(out_.begin() + gone, out_.begin() + out_n_, out_.begin());
    out_n_ -= gone;
}

void TcJoin::HudPacket(const uint8_t* bytes, size_t n, PlayerHudState& hud) {
    HudPart part = HudPart::Count;
    if (const std::vector<uint8_t>* whole = parts_.Take(bytes, n, part)) ReadHudPart(part, whole->data(), whole->size(), hud);
}

TcJoin::Done TcJoin::StillOut() const {
    Done sum = now_;
    for (uint32_t i = 0u; i < out_n_; ++i) {
        sum.yaw += out_[i].yaw;
        sum.pitch += out_[i].pitch;
    }
    return sum;
}

Vec3 TcJoin::WalkedBy(double at) const {
    Vec3 then = walked_;
    double when = clock_all_;
    for (uint32_t i = way_n_; i-- > 0u && when > at;) {
        const Way& w = way_[i];
        if (w.at <= at) return lerp(w.walked, then, static_cast<float>((at - w.at) / std::max(1e-6, when - w.at)));
        then = w.walked;
        when = w.at;
    }
    return then;
}

void TcJoin::Here() {
    out_n_ = 0u;
    way_n_ = 1u;
    way_[0] = { -1, clock_all_, Vec3{} };
    now_ = Done{};
    slip_ = vel_ = walked_ = Vec3{};
}

void TcJoin::Turn(float yaw, float pitch) {
    if (!mine_) return;
    const TcLookRange& can = Newest().body.range;
    const float was = pitch_, from = yaw_;
    yaw_ = can.Turned(wrap_angle(yaw_ + yaw));
    pitch_ = clamp_val(pitch_ + pitch, std::min(was, can.down), std::max(was, can.up));
    now_.yaw += wrap_angle(yaw_ - from);
    now_.pitch += pitch_ - was;
}

void TcJoin::Walk(float ahead, float right, bool sprint, float dt, const sim::StaticCollider& walls, const TerrainData& terrain,
                   const std::vector<SoldierInstance>& people, uint32_t team) {
    if (!mine_ || !Walks()) return;
    const TcOwnBody& b = Newest().body;
    const TcMovementRules rules;
    float f = clamp_val(ahead, -1.0f, 1.0f), r = clamp_val(right, -1.0f, 1.0f);
    const float len = std::sqrt(f * f + r * r);
    keys_ = { r, f };
    const Vec3 fwd = Ahead(yaw_), rgt = Aside(yaw_);
    if (len > 0.01f) {
        f /= std::max(1.0f, len);
        r /= std::max(1.0f, len);
        const bool runs = sprint && f > 0.5f && b.sprint > 0.0f;
        const Vec3 want = runs ? normalize(fwd * std::max(f, 0.3f) + rgt * (r * 0.6f), fwd) * b.sprint : fwd * (f * (f >= 0.0f ? b.ahead : b.back)) + rgt * (r * b.side);
        vel_ += (want - vel_) * (1.0f - std::pow(1.0f - (runs ? rules.sprint_gain : rules.gain[0]), dt * 30.0f));
    } else {
        const float v = std::sqrt(vel_.x * vel_.x + vel_.z * vel_.z);
        vel_ *= v > 1e-4f ? std::max(0.0f, v - rules.brake[0] * dt) / v : 0.0f;
    }
    vel_.y = 0.0f;
    if (length_sq(vel_) < 1e-4f) { pace_ = 0.0f; return; }

    const Vec3 from = feet_, way = normalize(vel_, fwd);
    around_.list.clear();
    around_.apart = 2.0f * rules.radius;
    for (const SoldierInstance& s : people) {
        const uint32_t fl = s.team_and_flags;
        if ((fl & (1u << 6)) != 0u || std::fabs(s.pos.x - from.x) > 2.0f || std::fabs(s.pos.z - from.z) > 2.0f) continue;
        around_.list.push_back({ s.pos, rules.body[unpack_soldier_prone(fl) ? 2u : ((fl & (1u << 7)) != 0u ? 1u : 0u)], (fl & 3u) == team });
    }
    around_.Press(from, way, pace_, dt);
    Vec3 to = from + vel_ * dt;
    around_.Slide(from, 1.72f, dt, to, vel_);
    if (!walls.Empty()) walls.ResolveCircleXZ(to, 0.28f, 1.75f);
    pace_ = ((to.x - from.x) * way.x + (to.z - from.z) * way.z) / dt;
    if (terrain.valid()) {
        const float up = walls.SampleSupportHeightFootprint(terrain, to.x, to.z, from.y, 1.15f, 0.24f) - walls.SampleSupportHeightFootprint(terrain, from.x, from.z, from.y, 1.15f, 0.24f);
        if (std::fabs(up) < 0.65f) to.y += up;
    }
    if (distance_sq(to, from) > 1.0f) return; // never that far in one picture
    walked_ += to - from;
    feet_ = to;
}

void TcJoin::Sent(uint32_t input_seq) {
    if (out_n_ == out_.size()) { // nobody confirms anything any more
        std::move(out_.begin() + 1, out_.end(), out_.begin());
        --out_n_;
    }
    now_.seq = input_seq;
    out_[out_n_++] = now_;
    now_ = Done{};
    if (way_n_ == way_.size()) {
        std::move(way_.begin() + 1, way_.end(), way_.begin());
        --way_n_;
    }
    way_[way_n_++] = { input_seq, clock_all_, walked_ };
}

void TcJoin::Step(float dt) {
    clock_all_ += dt;
    looks_.Step(dt);
    if (!Told()) return;
    clock_ += dt;
    uint32_t at = heard_n_ - 1u;
    while (at > 0u && heard_[at].time_sec > clock_) --at;
    const float clock = static_cast<float>(clock_);
    if (at + 1u < heard_n_) {
        const NetOwnHead& a = heard_[at];
        const NetOwnHead& b = heard_[at + 1u];
        seen_ = Between(a, b, saturate((clock - a.time_sec) / std::max(1e-4f, b.time_sec - a.time_sec)));
        seen_.hands = HandsAt(a, &b, clock);
    } else {
        seen_ = Newest();
        seen_.hands = HandsAt(Newest(), nullptr, clock);
    }

    const TcOwnBody& now = Newest().body;
    if (!OwnEyes()) {
        mine_ = turret_ = false;
        feet_ = seen_.body.feet;
        yaw_ = seen_.body.yaw;
        pitch_ = seen_.body.pitch;
        Here();
        return;
    }
    if (!mine_) { // they have just been put here
        mine_ = true;
        feet_ = now.feet;
        yaw_ = now.yaw;
        pitch_ = now.pitch;
        Here();
        seen_ = Newest();
        clock_ = seen_.time_sec;
    }
    const Done still = StillOut();
    yaw_ = wrap_angle(yaw_ + wrap_angle(now.yaw + wrap_angle(still.yaw) - yaw_) * Share(kViewFollows, dt));
    pitch_ += (clamp_val(now.pitch + still.pitch, now.range.down, now.range.up) - pitch_) * Share(kViewFollows, dt);
    if (now.walks) {
        const Vec3 want = now.feet + walked_ - WalkedBy(in_step_ ? ahead_ + Newest().time_sec : -1.0);
        feet_ = distance_sq(want, feet_) > 6.0f ? want : lerp(feet_, want, Share(kFeetFollow, dt));
        slip_ = feet_ - seen_.body.feet;
    } else {
        slip_ = distance_sq(slip_, Vec3{}) > 6.0f ? Vec3{} : slip_ * (1.0f - Share(kFeetFollow, dt));
        feet_ = seen_.body.feet + slip_;
        if (heard_n_ > 1u) { // so that landing does not stop them
            const NetOwnHead& a = heard_[heard_n_ - 2u];
            vel_ = (now.feet - a.body.feet) * (1.0f / std::max(0.004f, Newest().time_sec - a.time_sec));
            vel_.y = 0.0f;
        }
    }
    Turret(dt);
}

// Turns after the eyes as the server turns it, so that the view through its sight does not wait for the server
void TcJoin::Turret(float dt) {
    const TcOwnBody& now = Newest().body;
    if (now.turret == TcOwnBody::Turret::Stays) {
        turret_ = false;
        return;
    }
    const float pitch = clamp_val(pitch_, now.turret_down, now.turret_up);
    if (now.turret == TcOwnBody::Turret::Goes) {
        turret_yaw_ = yaw_;
        turret_pitch_ = pitch;
    } else {
        if (!turret_) {
            turret_yaw_ = now.turret_yaw;
            turret_pitch_ = now.turret_pitch;
        }
        const float most = now.turret_turn * dt, tilt = now.turret_tilt * dt;
        turret_yaw_ = wrap_angle(turret_yaw_ + clamp_val(wrap_angle(yaw_ - turret_yaw_), -most, most));
        turret_pitch_ += clamp_val(pitch - turret_pitch_, -tilt, tilt);
        turret_yaw_ = wrap_angle(turret_yaw_ + wrap_angle(now.turret_yaw - turret_yaw_) * Share(kTurretFollows, dt));
    }
    turret_ = true;
}

void TcJoin::OwnRide(RenderFrameData& f, const LoadedLevel* level) const {
    if (!Rides()) return;
    const TcOwnBody& b = Newest().body;
    TcWheelHud& w = f.hud.tc.wheel;
    const int32_t in = f.hud.in_vehicle_idx;
    if (b.cockpit && level != nullptr && in >= 0 && in < static_cast<int32_t>(f.vehicles.size())) {
        const VehicleRenderState& v = f.vehicles[static_cast<size_t>(in)];
        const auto sets = VehicleMeshSets(*level);
        if (v.mesh_set < sets.size()) { // its place comes in fewer packets than the eyes: they keep their place in it all the same
            f.active_cockpit_mesh_id = sets[v.mesh_set]->cockpit_mesh_id;
            f.active_cockpit_transform = v.transform * Mat4::translation(f.camera_pos - v.transform.transform_point(b.eyes_in));
        }
    }
    if (!mine_) return; // a pilot looks where the nose goes
    if (turret_ && in >= 0 && in < static_cast<int32_t>(f.vehicles.size())) {
        VehicleRenderState& v = f.vehicles[static_cast<size_t>(in)];
        v.turret_yaw = turret_yaw_;
        v.turret_pitch = turret_pitch_;
        w.turret = wrap_angle(turret_yaw_ - v.yaw);
    }
    if (!w.aims) return;
    const bool follows = b.turret == TcOwnBody::Turret::Follows;
    const Basis was(follows ? b.turret_yaw : b.yaw, follows ? b.turret_pitch : b.pitch), is(follows ? turret_yaw_ : yaw_, follows ? turret_pitch_ : pitch_);
    const Vec3 around = b.swings ? b.pivot : Newest().view.pos - b.feet, off = w.aim_at - b.feet - around;
    w.aim_at = feet_ + around + is.right * dot(off, was.right) + is.up * dot(off, was.up) + is.fwd * dot(off, was.fwd);
}

TcOwnHands TcJoin::Hands() const {
    if (!Told() || !Plays()) return {};
    TcOwnHands h = seen_.hands;
    if (mine_) {
        h.yaw = yaw_;
        h.pitch = pitch_;
        if (Newest().body.walks) {
            h.speed = std::sqrt(vel_.x * vel_.x + vel_.z * vel_.z);
            h.stick = keys_;
        }
    }
    return h;
}

void TcJoin::Camera(RenderFrameData& f, float aspect) const {
    if (!Told()) return;
    const NetView& v = seen_.view;
    Vec3 pos = v.pos, fwd = v.fwd, up = v.up;
    if (mine_) {
        const TcOwnBody& b = seen_.body;
        const bool sight = b.sight && turret_;
        const Basis was(sight ? b.turret_yaw : b.yaw, sight ? b.turret_pitch : b.pitch * b.tilt), is(sight ? turret_yaw_ : yaw_, sight ? turret_pitch_ : pitch_ * b.tilt);
        const auto turn = [&](const Vec3& d) { return is.right * dot(d, was.right) + is.up * dot(d, was.up) + is.fwd * dot(d, was.fwd); };
        fwd = turn(fwd);
        up = turn(up);
        const Vec3 off = v.pos - b.feet;
        if (b.rides) pos = feet_ + (b.swings ? b.pivot + turn(off - b.pivot) : off);
        else pos = feet_ + Aside(yaw_) * dot(off, Aside(b.yaw)) + Vec3{ 0.0f, off.y, 0.0f } + Ahead(yaw_) * dot(off, Ahead(b.yaw));
        Vec3 right = normalize(cross(up, fwd), is.right);
        fwd = normalize(fwd + up * std::tan(shake_.x) + right * std::tan(shake_.y), fwd);
        right = normalize(cross(up, fwd), right);
        up = cross(fwd, right);
        up = normalize(up * std::cos(shake_.z) + right * std::sin(shake_.z), up);
    }
    fwd = normalize(fwd, { 0.0f, 0.0f, 1.0f });
    f.camera_pos = pos;
    f.camera_fwd = fwd;
    f.camera_right = normalize(cross(up, fwd), { 1.0f, 0.0f, 0.0f });
    f.camera_up = cross(fwd, f.camera_right);
    f.camera_fov_deg = v.fov_deg;
    f.near_plane = v.near_m;
    f.far_plane = 3500.0f;
    f.exposure_area = v.exposure_area;
    f.camera_view = Mat4::look_at_lh(pos, pos + fwd * 10.0f, f.camera_up);
    f.camera_proj = Mat4::perspective_lh(deg_to_rad(v.fov_deg), aspect, f.near_plane, f.far_plane);
    f.camera_view_proj = f.camera_view * f.camera_proj;
}

void TcJoin::People(RenderFrameData& f, const sim::StaticCollider& walls, float dt) {
    const size_t n = f.soldiers.size();
    f.soldier_iff_flags.resize(n);
    for (size_t i = 0u; i < n; ++i) f.soldier_iff_flags[i] = f.soldier_ids[i] < marks_.size() ? marks_[f.soldier_ids[i]] : uint8_t{ 0u };
    f.world_markers.clear();
    PlayerHudState& hud = f.hud;
    const float time = static_cast<float>(clock_all_);
    const uint8_t team = hud.player_team == 2u ? 2u : 1u;
    const auto body = [&](int32_t who) -> const SoldierInstance* {
        const auto it = std::lower_bound(f.soldier_ids.begin(), f.soldier_ids.end(), static_cast<uint32_t>(who));
        return who >= 0 && it != f.soldier_ids.end() && *it == static_cast<uint32_t>(who) ? &f.soldiers[static_cast<size_t>(it - f.soldier_ids.begin())] : nullptr;
    };
    for (TcSquadMate& q : hud.tc.squad) {
        if (q.is_you) {
            if (Away()) continue;
            q.pos = feet_;
            q.hp01 = saturate(hud.hp / std::max(1.0f, hud.max_hp));
        } else if (const SoldierInstance* const s = body(q.soldier)) {
            q.pos = s->pos;
            if (q.life == TcLifeState::Alive) q.hp01 = s->hp_frac;
        }
    }
    for (TcSpawnOption& s : hud.tc.spawns) {
        if (s.kind == TcSpawnKind::Vehicle && s.ref >= 0 && s.ref < static_cast<int32_t>(f.vehicles.size())) s.pos = f.vehicles[static_cast<size_t>(s.ref)].pos;
        if (s.kind != TcSpawnKind::SquadMate && s.kind != TcSpawnKind::Spy) continue;
        if (const SoldierInstance* const who = body(s.ref)) s.pos = who->pos;
    }
    if (hud.tc.crosshair_spread_deg >= 0.0f) {
        spread_ = spread_ < 0.0f ? hud.tc.crosshair_spread_deg : spread_ + (hud.tc.crosshair_spread_deg - spread_) * Share(40.0f, dt);
        hud.tc.crosshair_spread_deg = spread_;
    } else {
        spread_ = -1.0f;
    }
    if (Away()) return;

    spotted_since_.resize(std::max(spotted_since_.size(), marks_.size()), -99.0f);
    spotted_last_.resize(spotted_since_.size(), -99.0f);
    const bool far_sight = hud.ads_active && hud.kit == KitId::Sniper;
    static constexpr const char* kKitShort[5] = { "ASSAULT", "SUPPORT", "ENG/AT", "RECON", "MEDIC" };
    struct Scored { float score; WorldIffMarker m; };
    std::vector<Scored> friends, enemies;
    const auto add = [&](std::vector<Scored>& to, WorldIffMarker& m, float most_m, float least_m, float cone, float per_m, float per_off, float less) {
        const Vec3 way = m.world_pos - f.camera_pos;
        const float d2 = length_sq(way);
        if (d2 < least_m * least_m || d2 > most_m * most_m) return;
        m.dist_m = std::sqrt(d2);
        const float ahead = dot(way, f.camera_fwd) / m.dist_m;
        if (ahead >= cone) to.push_back({ m.dist_m * per_m + (1.0f - ahead) * per_off - less, m });
    };
    for (size_t i = 0u; i < n; ++i) {
        const uint32_t who = f.soldier_ids[i];
        const uint8_t marks = f.soldier_iff_flags[i];
        const SoldierInstance& s = f.soldiers[i];
        const uint32_t fl = s.team_and_flags;
        if ((fl & (1u << 6)) != 0u || who >= spotted_since_.size() || static_cast<int32_t>(who) == Who()) continue;
        uint8_t side = static_cast<uint8_t>((fl & 3u) == 2u ? 2u : 1u);
        if ((marks & 0x10u) != 0u) side = static_cast<uint8_t>(3u - side);
        WorldIffMarker m;
        m.is_enemy = side != team;
        if (m.is_enemy && (marks & 0x02u) != 0u) {
            if (time - spotted_last_[who] > kSpotFades) spotted_since_[who] = time - ((marks & 0x08u) != 0u ? 0.0f : 99.0f);
            spotted_last_[who] = time;
        }
        const float since = time - spotted_last_[who];
        if (m.is_enemy && since >= kSpotFades) continue;
        m.world_pos = s.pos + Vec3{ 0.0f, kTcTagAt[unpack_soldier_prone(fl) ? 2u : ((fl & (1u << 7)) != 0u ? 1u : 0u)], 0.0f };
        m.yaw = s.yaw;
        m.hp_frac = s.hp_frac;
        m.team = side;
        m.kit_id = static_cast<uint8_t>(std::min<uint32_t>(unpack_soldier_kit(fl), 4u));
        m.is_squadmate = !m.is_enemy && (marks & 0x01u) != 0u;
        m.is_spy = (marks & 0x20u) != 0u;
        m.is_leader = (marks & 0x80u) != 0u;
        m.needs = m.is_enemy ? uint8_t{ 0u } : static_cast<uint8_t>((marks >> 1u) & 3u);
        m.spot_timer = !m.is_enemy ? 0.0f : ((marks & 0x02u) != 0u ? 9.0f : kSpotFades - since);
        m.spot_age = m.is_enemy ? time - spotted_since_[who] : 99.0f;
        m.soldier = static_cast<int32_t>(who);
        std::snprintf(m.tag, sizeof(m.tag), "%s", kKitShort[m.kit_id]);
        const auto person = std::find_if(hud.tc.people.begin(), hud.tc.people.end(), [&](const TcPersonName& p) { return p.who == who; });
        if (person != hud.tc.people.end()) std::snprintf(m.name, sizeof(m.name), "%s", person->name);
        else TcBotName(m.name, who, hud.tc.name_set);
        if (m.is_enemy) add(enemies, m, far_sight ? 580.0f : 310.0f, 1.5f, 0.30f, 1.0f, 140.0f, 0.0f);
        else add(friends, m, m.is_spy ? 1000.0f : (far_sight ? 240.0f : 155.0f), 1.5f, 0.30f, 1.0f, 140.0f, m.is_squadmate ? 32.0f : (m.is_spy ? 1000.0f : 0.0f));
    }
    for (size_t k = 0u; k < f.vehicles.size(); ++k) {
        const VehicleRenderState& v = f.vehicles[k];
        if (k < wheel_spotted_.size()) wheel_spotted_[k] = !v.spotted_for_player ? 0.0f : wheel_spotted_[k] > 0.0f ? wheel_spotted_[k] : time;
        if (v.is_wreck || v.hp <= 0.0f || v.team == 0 || static_cast<int32_t>(k) == hud.in_vehicle_idx) continue;
        WorldIffMarker m;
        m.is_enemy = v.team != static_cast<int32_t>(team);
        if (m.is_enemy && !v.spotted_for_player) continue;
        const bool flies = v.main_rotor_mesh_id >= 0 || v.kind == VehicleKind::Jet || v.kind == VehicleKind::A10Warthog;
        m.world_pos = v.pos + Vec3{ 0.0f, flies ? 3.2f : 2.9f, 0.0f };
        m.yaw = v.yaw;
        m.hp_frac = saturate(v.hp / std::max(1.0f, v.max_hp));
        m.team = static_cast<uint8_t>(v.team);
        m.vehicle_kind = v.kind;
        m.is_vehicle = true;
        m.spot_timer = m.is_enemy ? 9.0f : 0.0f;
        m.spot_age = m.is_enemy && k < wheel_spotted_.size() ? time - wheel_spotted_[k] : 99.0f;
        for (size_t s = 0u; s < v.crew.size() && !m.is_enemy && m.name[0] == '\0'; ++s) {
            const auto person = std::find_if(hud.tc.people.begin(), hud.tc.people.end(), [&](const TcPersonName& p) { return p.who == v.crew[s]; });
            if (person != hud.tc.people.end()) std::snprintf(m.name, sizeof(m.name), "%s", person->name);
        }
        std::snprintf(m.tag, sizeof(m.tag), "%s", v.name.c_str());
        add(m.is_enemy ? enemies : friends, m, m.is_enemy ? 620.0f : 280.0f, 3.0f, 0.25f, 0.65f, 120.0f, 45.0f);
    }
    // Friends first, so that no enemy hides behind one of them; whoever is behind something is drawn fainter
    const auto keep = [&](std::vector<Scored>& from, size_t most) {
        most = std::min(most, from.size());
        std::partial_sort(from.begin(), from.begin() + static_cast<ptrdiff_t>(most), from.end(), [](const Scored& a, const Scored& b) { return a.score < b.score; });
        for (size_t k = 0u; k < most; ++k) {
            WorldIffMarker& m = from[k].m;
            if (!walls.Empty()) m.los_visible = walls.HasLineOfSight(f.camera_pos, m.world_pos - Vec3{ 0.0f, m.is_vehicle ? 1.2f : 0.75f, 0.0f });
            f.world_markers.push_back(m);
        }
    };
    friend_marks_.Add(friends, f.world_markers, ++pictures_, [&](const WorldIffMarker& m) {
        return walls.Empty() || walls.HasLineOfSight(f.camera_pos, m.world_pos - Vec3{ 0.0f, m.is_vehicle ? 1.2f : 0.75f, 0.0f });
    });
    keep(enemies, 48u);
    HideTcMarks(f);
}

} // namespace turncoat::net

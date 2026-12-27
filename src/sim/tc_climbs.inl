// Over cover: TC has an animation for low things (jumped over at a run), one for high ones (the left hand on the edge, the
// legs swung over) and one for climbing onto something. They carry the height themselves, so nobody goes up with the arc of
// the simulation here: the animation is fitted to what stands there, and the pose is told how far the body is from where the
// simulation has the soldier. Bullets, pictures and joined computers all get it from here. Part of war_simulation.cpp.

namespace {

using assets::TcClimbWay;

float smooth_step(float x) {
    x = clamp_val(x, 0.0f, 1.0f);
    return x * x * (3.0f - 2.0f * x);
}

constexpr float kClimbIn = 0.10f, kClimbOut = 0.14f; // s, from what they did before into it and out again
constexpr float kStandingHips = 0.87f;               // m, of TC's soldier at a run
constexpr float kClimbAside[4] = { 0.0f, 0.04f, 0.16f, 0.30f }; // m the left hand may be to the left, by ClimbLook::aside

// How far behind the edge the palm lies
float climb_inside(const ClimbLook& c) { return std::min(0.10f, 0.5f * std::max(0.0f, c.far_edge - c.edge)); }

} // namespace

// Where the body is `t` seconds after it began
TcClimb::At TcClimb::now(float t) const {
    const float k = clamp_val(t / std::max(0.01f, look.whole), 0.0f, 1.0f) * static_cast<float>(kSteps);
    const size_t i = std::min(static_cast<size_t>(k), static_cast<size_t>(kSteps - 1u));
    const float part = k - static_cast<float>(i);
    const At &a = at[i], &b = at[i + 1u];
    return { lerp(a.clip, b.clip, part), lerp(a.ahead, b.ahead, part), lerp(a.up, b.up, part), lerp(a.aside, b.aside, part), lerp(a.floor, b.floor, part), lerp(a.hips, b.hips, part) };
}

// What stands between two places somebody jumps or climbs between, nothing higher than `most`
ClimbLook WarSimulation::Impl::tc_way_over(const Vec3& from, const Vec3& to, float yaw, float most, float whole, bool running) const {
    using Way = ClimbLook::Way;
    ClimbLook c;
    c.from = from;
    c.whole = whole;
    c.end = to.y - from.y;
    c.along = std::hypot(to.x - from.x, to.z - from.z);
    c.yaw = c.along > 0.05f ? std::atan2(to.x - from.x, to.z - from.z) : yaw;
    const Vec3 way{ std::sin(c.yaw), 0.0f, std::cos(c.yaw) };
    // How far off something is at that height, from the beginning or from the end; below 0 nothing
    const auto meets = [&](float h, bool back) {
        const Vec3 a = from + Vec3{ 0.0f, h, 0.0f }, b = a + way * c.along;
        float t = 0.0f;
        Vec3 n{};
        return collider_.RaycastSegment(back ? b : a, back ? a : b, t, n) ? t * c.along : -1.0f;
    };
    float high = -1.0f, first = 0.0f;
    const auto try_at = [&](float h) {
        const float d = meets(h, false);
        if (d < 0.0f) return false;
        high = h;
        first = d;
        return true;
    };
    // Something for the left hand to lie on, best a forearm's length to the left
    const auto find_hold = [&] {
        const float inside = c.edge + climb_inside(c);
        for (uint8_t k = 3u; k >= 1u; --k) {
            const Vec3 above = from + way * inside - Vec3{ way.z, 0.0f, -way.x } * kClimbAside[k] + Vec3{ 0.0f, c.top + 0.30f, 0.0f };
            float t = 0.0f;
            Vec3 n{};
            if (!collider_.RaycastSegment(above, above - Vec3{ 0.0f, 0.60f, 0.0f }, t, n) || t < 0.02f || std::fabs(n.y) < 0.5f) continue;
            c.aside = k;
            c.hand = c.top + 0.30f - 0.60f * t;
            return;
        }
    };
    for (float h = std::max(0.0f, c.end) + 0.22f; h <= most + 0.01f; h += 0.12f) try_at(h);
    const TcMovementRules& m = rules_->movement;
    const float low = m.over_low.height * m.over_low.height_scale[1] + 0.05f, lowest = m.over_high.height * m.over_high.height_scale[0];
    if (high > 0.0f) {
        for (float step = 0.06f; step > 0.02f; step *= 0.5f) try_at(high + step);
        float t = 0.0f;
        Vec3 n{};
        const Vec3 above = from + way * (first + 0.05f) + Vec3{ 0.0f, high + 0.16f, 0.0f };
        c.top = collider_.RaycastSegment(above, above - Vec3{ 0.0f, 0.34f, 0.0f }, t, n) ? high + 0.16f - 0.34f * t : high + 0.015f;
        c.edge = first;
        const float back = meets(high - 0.03f, true);
        c.far_edge = back >= 0.0f ? std::max(first + 0.04f, c.along - back) : first + 0.08f;
        c.way = c.top < lowest || (running && c.top <= low && c.far_edge - c.edge < 0.6f) ? Way::Low : Way::High;
        find_hold();
        return c;
    }
    c.top = c.end;
    c.far_edge = c.along + 1.0f;
    if (c.end > 0.2f) {
        c.edge = c.along - 0.25f;
        for (const float h : { c.end - 0.06f, 0.65f * c.end, 0.35f * c.end }) {
            const float d = meets(h, false);
            if (d < 0.0f) continue;
            c.edge = d;
            break;
        }
        c.way = c.end >= m.up_high.height * m.up_high.height_scale[0] - 0.05f ? Way::Up : Way::Low;
        if (c.way == Way::Up) find_hold();
        return c;
    }
    // Down from something, or up in the air to get out of a tight corner
    const float back = c.end < -0.2f ? meets(0.5f * c.end, true) : -1.0f;
    c.edge = c.far_edge = back >= 0.0f ? c.along - back : 0.5f * c.along;
    c.top = 0.0f;
    c.way = Way::Low;
    return c;
}

// Fits TC's animation to it. Everything follows from `look`: another computer that is told it gets the same.
std::shared_ptr<const TcClimb> WarSimulation::Impl::tc_fit_climb(const ClimbLook& look, assets::TcHold hold) const {
    using Way = ClimbLook::Way;
    const auto out = std::make_shared<TcClimb>();
    out->look = look;
    if (look.way == Way::None) return out;
    const TcClimbWay& w = shared_ant_->bank.climbs[static_cast<size_t>(hold)][static_cast<size_t>(look.way) - 1u];
    const float whole = std::max(0.1f, look.whole), along = std::max(0.05f, look.along), step = whole / static_cast<float>(TcClimb::kSteps);
    // How high the ground or the thing is between two places of the way
    const auto ground = [&](float from, float to) {
        float g = -9.0f;
        if (from < look.edge) g = 0.0f;
        if (to > look.edge && from < look.far_edge) g = std::max(g, look.top);
        if (to > look.far_edge) g = std::max(g, look.end);
        return g;
    };
    const auto falls = [&](float z) { // from the far edge down
        const float down = clamp_val((z - look.far_edge) / std::max(0.1f, along - look.far_edge), 0.0f, 1.0f);
        return lerp(look.top, look.end, down * down);
    };
    const bool by_hand = w.seconds > 0.0f && w.rests >= 0.0f, onto = look.way == Way::Up;
    out->clip = w.clip;

    // Where the root of the clip goes by itself: with the hand on the edge, and over something deep it slides on while the legs are
    // up; without a hand both feet pass over the middle.
    const float shift = look.edge + climb_inside(look) - w.edge, middle = 0.5f * (look.edge + std::min(look.far_edge, along));
    const float pace = clamp_val(along / whole, 2.0f, 4.2f), passes = by_hand ? 0.0f : w.lands - 0.18f;
    const float slides = by_hand && !onto ? std::max(0.0f, look.far_edge - look.edge - 0.65f) : 0.0f, from_there = 0.42f * w.lands, to_there = 0.80f * w.lands;
    const auto root = [&](float t) {
        return by_hand ? shift + w.at(t).root.z + slides * smooth_step((t - from_there) / std::max(0.01f, to_there - from_there)) : middle + (t - passes) * pace;
    };
    const auto when = [&](float z) {
        float t = 0.0f;
        while (t < w.seconds && root(t) < z) t += 0.01f;
        return t;
    };
    // Which part of it there is time for. Who is too close already leans back a little; who is still too far away runs on
    constexpr float kLeansBack = 0.22f, kRuns = 4.8f;
    float first = 0.0f, last = w.seconds;
    if (by_hand) {
        first = root(0.0f) >= -kLeansBack ? 0.0f : std::min(when(-kLeansBack), 0.5f * (w.rests + w.leaves));
        const float soonest = onto ? w.lands + 0.14f : w.lands - 0.04f, latest = std::min(w.seconds, onto ? w.lands + 0.44f : w.lands + 0.25f);
        last = clamp_val(when(along), soonest, latest);
    } else {
        first = clamp_val(when(0.0f), 0.0f, 0.12f);
        last = clamp_val(when(along), w.lands - 0.02f, w.lands + 0.14f);
    }
    const float run_up = root(first) > 0.08f ? root(first) - 0.05f : 0.0f;
    out->begins = std::min(0.5f * whole, run_up / std::max(kRuns, along / whole));
    out->over = root(last) < along - 0.15f ? std::max(out->begins + 0.2f * whole, whole * root(last) / along) : whole;
    const float at_first = run_up > 0.0f ? run_up - root(first) : -root(first), at_last = along * out->over / whole - root(last);
    const float leaves = by_hand ? std::min({ w.leaves, last - 0.12f, slides > 0.1f ? 0.5f * (from_there + to_there) : 9.0f }) : 0.0f;
    const float settles = onto ? w.steps.back().feet[0].sole : 0.0f, rests = std::max(w.rests, first + 0.04f);
    const float holds = look.aside != 0u ? look.hand : look.top;
    if (by_hand && look.aside != 0u) {
        out->grip = rests;
        out->frees = leaves;
    }

    std::array<float, TcClimb::kSteps + 1u> least{};
    const float ends = out->over + 0.01f * step;
    for (uint32_t k = 0u; k <= TcClimb::kSteps; ++k) {
        const float time = step * static_cast<float>(k);
        TcClimb::At& a = out->at[k];
        const float part = clamp_val((time - out->begins) / std::max(0.01f, out->over - out->begins), 0.0f, 1.0f);
        a.clip = lerp(first, last, part) + std::max(0.0f, time - out->over);
        least[k] = -9.0f;
        if (w.seconds <= 0.0f || time > ends) a.ahead = along * time / whole;
        else if (time < out->begins) a.ahead = run_up * time / out->begins;
        const bool runs = w.seconds <= 0.0f || time < out->begins || time > ends;
        const TcClimbWay::Step s = w.seconds > 0.0f ? w.at(a.clip) : TcClimbWay::Step{};
        if (!runs) a.ahead = root(a.clip) + at_first * (1.0f - smooth_step((time - out->begins) / 0.14f)) + at_last * smooth_step((a.clip - leaves) / std::max(0.05f, last - leaves));
        a.floor = time < out->begins + kClimbIn ? 0.0f : (a.ahead > look.far_edge ? falls(a.ahead) : (a.ahead > look.edge ? look.top : 0.0f));
        a.hips = kStandingHips + a.floor;
        a.up = a.floor;
        if (runs) continue;
        a.aside = s.root.x - lerp(w.at(first).root.x, w.at(last).root.x, part);
        if (by_hand) {
            const float on = holds - w.surface, after = onto ? look.top - settles : look.end;
            a.up = a.clip < rests ? on * smooth_step((a.clip - first) / (rests - first)) : lerp(on, after, smooth_step((a.clip - leaves) / std::max(0.05f, last - leaves)));
        } else if (look.end < look.top) {
            a.up = a.ahead > look.far_edge ? std::min(0.0f, falls(a.ahead)) : 0.0f;
        } else {
            a.up = look.end * smooth_step((a.clip - 0.08f) / std::max(0.1f, w.lands - 0.2f));
        }
        for (const TcClimbWay::Foot& f : s.feet) least[k] = std::max(least[k], ground(a.ahead + f.heel - s.root.z, a.ahead + f.tip - s.root.z) - f.sole);
        a.hips = s.hips;
    }
    // No foot goes through the ground or through what they climb over, and nobody is thrown up for it
    constexpr float kRises = 2.6f; // m/s
    for (uint32_t k = 0u; k <= TcClimb::kSteps; ++k) {
        TcClimb::At& a = out->at[k];
        const float time = step * static_cast<float>(k);
        if (w.seconds > 0.0f && time > ends) a.up = out->at[k - 1u].up; // while they run on, the clip fades from where it ended
        if (w.seconds <= 0.0f || time < out->begins || time > ends) continue;
        for (uint32_t j = 0u; j <= TcClimb::kSteps; ++j) a.up = std::max(a.up, least[j] - kRises * step * std::fabs(static_cast<float>(j) - static_cast<float>(k)));
        a.hips += a.up;
    }
    return out;
}

// One tick of it. `told`: by the server
void WarSimulation::Impl::tc_look_at_climb(uint32_t who, float dt, const SoldierLook* told) {
    const bool me = who == me_;
    TcLooks& l = tc_of(who).looks;
    const TcPlayerState& b = player_.tc;
    const bool on = told ? told->does == SoldierLook::Does::Climbs && told->since < told->climb.whole + kClimbOut : (me ? b.vault != nullptr : army_.vault_active[who] != 0u);
    // Where the way over it has the body, from where the simulation has them. At its end the simulation may lift them by half a metre
    // at once, so the height is looked at until they run as usual; ahead and to the side only what was left at the end fades.
    const auto place = [&](float t) {
        const bool over = t > l.climb->look.whole;
        const TcClimb::At a = l.climb->now(std::min(t, l.climb->look.whole));
        const Vec3 left = l.climb->look.from + Vec3{ std::sin(l.climb->look.yaw) * a.ahead, a.floor, std::cos(l.climb->look.yaw) * a.ahead } - tc_feet_of(who);
        if (over && l.climb_ends) l.climb_left.y = left.y;
        else l.climb_left = left;
        l.climb_ends = over;
    };
    if (!on || !shared_ant_ || !shared_ant_->valid) {
        if (l.climb && (l.climbed = std::max(l.climbed, l.climb->look.whole) + dt) > l.climb->look.whole + kClimbOut) l.climb.reset();
        if (l.climb) place(l.climbed);
        l.climbs = false;
        return;
    }
    const float t = told ? told->since : (me ? b.vault_t : army_.vault_timer[who]);
    if (!l.climbs || (told ? l.climb && !(l.climb->look == told->climb) : t <= l.climbed)) {
        l.climbs = true;
        ClimbLook c;
        if (told) {
            c = told->climb;
        } else {
            const float pace = std::max(l.pace, me ? std::hypot(player_.vel.x, player_.vel.z) : std::hypot(army_.vel_x[who], army_.vel_z[who]));
            if (me) {
                float highest = 0.0f;
                for (const TcSpecialMove::Point& p : b.vault->path) highest = std::max(highest, p.at.y);
                const Vec3 to = b.vault_from + b.vault_dir * (b.vault->path.back().at.z * b.vault_along) + Vec3{ 0.0f, b.vault_end_y, 0.0f };
                c = tc_way_over(b.vault_from, to, player_.yaw, b.vault_up * highest, b.vault->Duration(), pace > 4.8f);
                c.way = b.vault == &b.move->over_low ? ClimbLook::Way::Low : b.vault == &b.move->up_high ? ClimbLook::Way::Up : ClimbLook::Way::High;
            } else {
                const Vec3& from = army_.vault_start[who];
                c = tc_way_over(from, army_.vault_end[who], army_.yaw[who], army_.vault_cover_max_y[who] - from.y + 0.04f, std::max(0.18f, army_.vault_duration[who]), pace > 4.8f);
            }
            c.Round();
        }
        assets::SoldierAntState held;
        tc_hands_on(l.item, held);
        l.climb = tc_fit_climb(c, held.hold);
        l.climb_ends = false;
    }
    l.climbed = t;
    if (!l.climb) return;
    place(t);
    if (std::hypot(l.climb_left.x, l.climb_left.z) > 1.5f || std::fabs(l.climb_left.y) > 3.0f) l.climb.reset(); // they are somewhere else by now
}

// How far the body is from where the simulation has them: right, up (of somebody who runs), ahead
Vec3 WarSimulation::Impl::tc_climbs_beside(uint32_t who) const {
    const TcLooks& l = tc_of(who).looks;
    const Vec3 off = l.climb_left * (1.0f - smooth_step((l.climbed - l.climb->look.whole) / kClimbOut));
    const float yaw = who == me_ ? player_.yaw : army_.yaw[who], sy = std::sin(yaw), cy = std::cos(yaw);
    return { off.x * cy - off.z * sy, off.y, off.x * sy + off.z * cy };
}

void WarSimulation::Impl::tc_show_climb(uint32_t who, assets::SoldierAntState& st) const {
    const TcLooks& l = tc_of(who).looks;
    if (!l.climb) return;
    const TcClimb& c = *l.climb;
    const TcClimb::At a = c.now(l.climbed);
    const Vec3 off = tc_climbs_beside(who);
    st.climbs = true;
    st.airborne = false;
    st.climb = c.clip;
    st.climb_time = a.clip + std::max(0.0f, l.climbed - c.look.whole);
    st.climb_weight = smooth_step((l.climbed - c.begins) / kClimbIn) * (1.0f - smooth_step((l.climbed - c.over) / kClimbOut));
    st.climb_turn = wrap_angle(c.look.yaw - (who == me_ ? player_.yaw : army_.yaw[who]));
    st.climb_lift = a.up - a.floor;
    const float aside = a.aside * st.climb_weight; // the clip sways to the left
    st.climb_at = { aside * std::cos(st.climb_turn) - off.x, off.y, off.z + aside * std::sin(st.climb_turn) };
    if (c.grip >= 0.0f && l.climbed <= c.look.whole) {
        const Vec3 feet = tc_feet_of(who);
        const float gone = (feet.x - c.look.from.x) * std::sin(c.look.yaw) + (feet.z - c.look.from.z) * std::cos(c.look.yaw);
        const float beside = (feet.x - c.look.from.x) * std::cos(c.look.yaw) - (feet.z - c.look.from.z) * std::sin(c.look.yaw); // to the right
        st.climb_hold = st.climb_weight * smooth_step((a.clip - c.grip + 0.10f) / 0.10f) * (1.0f - smooth_step((a.clip - c.frees) / 0.12f));
        const float inside = climb_inside(c.look);
        st.climb_edge = { c.look.edge + 0.6f * inside - gone, std::max(c.look.edge + inside, c.look.far_edge - 0.04f) - gone };
        st.climb_high = c.look.from.y + c.look.hand - feet.y;
        st.climb_aside = kClimbAside[c.look.aside] + 0.04f + beside;
    }
}

// How much higher their body is than that of somebody who stands where they are; most of the way it is far lower than the arc
float WarSimulation::Impl::tc_climbs_higher(uint32_t who) const {
    const TcLooks& l = tc_of(who).looks;
    if (!l.climb || l.climbed > l.climb->look.whole) return 0.0f;
    const TcClimb::At a = l.climb->now(l.climbed);
    return l.climb->look.from.y + a.hips - kStandingHips - tc_feet_of(who).y;
}

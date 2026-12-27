// How the player's arms and eyes go along with the body on TC maps: which of TC's clips run, from where, and how one
// gives way to the next. The times are those of TC's own state machines for the first person (1P_MovementStateFlow,
// 1P_TransitionStateFlow, 1P_ActionsStateFlow, 1P_TwistGunStateflow), in ticks of 1/60 s. Its 1P_HitReactionStateFlow is
// not here: it waits for Game.AI.HitReaction, and only the soldiers of the campaign give that, not mpsoldier.
// Part of war_simulation.cpp; only what the picture shows, nothing here changes the match.

struct ArmMoves {
    using Move = assets::TcMove;
    static constexpr Move kNone = Move::Count;
    static constexpr float kTick = 1.0f / 60.0f;
    static float Ease(float t) { t = clamp_val(t, 0.0f, 1.0f); return t * t * (3.0f - 2.0f * t); }

    // One thing runs at a time; what ran before fades away under it.
    struct Track {
        struct Run { Move hip = kNone, aimed = kNone; float t = 0.0f, pace = 1.0f, in = 0.0f, in_s = 0.0f; };
        std::array<Run, 5> runs{};                  // the newest last
        uint32_t n = 0u;

        Move now() const { return n > 0u ? runs[n - 1u].hip : kNone; }
        float age() const { return n > 0u ? runs[n - 1u].t : 1.0e9f; }
        void Start(Move hip, Move aimed, float ticks, float from = 0.0f) {
            if (n == 0u) runs[n++] = {};            // out of nothing
            if (n == runs.size()) {
                std::move(runs.begin() + 1, runs.end(), runs.begin());
                --n;
            }
            runs[n++] = { hip, aimed, from, 1.0f, 0.0f, std::max(1.0f, ticks) * kTick };
        }
        void Change(Move to, float ticks) { if (now() != to) Start(to, to, ticks); }
        void Step(float dt) {
            for (uint32_t i = 0u; i < n; ++i) {
                runs[i].t += dt * runs[i].pace;
                runs[i].in += dt;
            }
            for (uint32_t i = n; i-- > 1u;) {
                if (runs[i].in < runs[i].in_s) continue;
                std::move(runs.begin() + i, runs.begin() + n, runs.begin());
                n -= i;
                break;
            }
        }
        void Add(assets::HeldPoseInput& in, const assets::HeldClips& clips, float zoom, float share) const {
            for (uint32_t i = n; i-- > 0u;) {
                const Run& r = runs[i];
                const float k = i > 0u ? Ease(r.in / r.in_s) : 1.0f, w = share * k;
                if (r.hip == r.aimed) {
                    if (r.hip != kNone) in.Add(r.hip, Seconds(clips, r.hip, r.t), w);
                } else {
                    if (r.hip != kNone) in.Add(r.hip, Seconds(clips, r.hip, r.t), w * (1.0f - zoom));
                    if (r.aimed != kNone) in.Add(r.aimed, Seconds(clips, r.aimed, r.t), w * zoom);
                }
                share *= 1.0f - k;
            }
        }
    };

    static float Length(const assets::HeldClips& clips, Move m) {
        const assets::AntClip* k = clips.move(m);
        return k ? assets::ClipSeconds(*k) : 0.0f;
    }
    // Where in its clip a movement is after so many seconds
    static float Seconds(const assets::HeldClips& clips, Move m, float t) {
        const float len = Length(clips, m);
        if (m == Move::Run) {
            const float again = clips.run_to - clips.run_from;
            return t < clips.run_to || again < 0.1f ? t : clips.run_from + std::fmod(t - clips.run_from, again);
        }
        if (m <= Move::Sprint || (m >= Move::CrawlAhead && m <= Move::CrawlRight)) return len > 0.0f ? std::fmod(t, len) : 0.0f;
        return std::min(t, len);
    }

    // What the clips have to know about the body
    struct Body {
        uint8_t stance = 0u;                        // 0 standing, 1 crouched, 2 lying
        bool settled = true;                        // not on the way from one to the other
        bool aims = false, reloads = false, shoots = false, sprints = false, holds_breath = false, rests = false;
        float zoom = 0.0f, speed = 0.0f;
        Vec2 stick{};                               // which way they want to go: right, ahead
        float yaw = 0.0f, pitch = 0.0f;
        float since_jump = 9.0f, since_land = 9.0f;
        Move climbs = kNone;
        bool dives = false;
    };

    Track way, change, act;
    float lean_x = 0.0f, lean_y = 0.0f, look = 0.0f;  // the gun leans when they step aside, dips when they look up
    float twist = 0.0f, twist_to = 0.0f;            // lying: how far the gun points to the side of the body
    float aimed = 0.0f, lying = 0.0f, still = 1.0f; // shares of the ways to lean, and of any
    float body_yaw = 0.0f;                          // which way they lie
    uint8_t stance = 0u;
    bool sprinted = false, climbed = false, dived = false;
    float jump_age = 9.0f, land_age = 9.0f;
    uint32_t dice = 0x2545F491u;
    // The gun follows the view with a little controller of TC's for each axis
    Vec3 behind{}, gathered{};                      // up, right, leaning
    float yaw_was = 0.0f, pitch_was = 0.0f;
    bool fresh = true;

    bool OneIn(uint32_t n) {
        dice ^= dice << 13; dice ^= dice >> 17; dice ^= dice << 5;
        return dice % n == 0u;
    }

    void Reset(const Body& b) {
        *this = ArmMoves{};
        stance = b.stance;
        body_yaw = yaw_was = b.yaw;
        pitch_was = b.pitch;
        jump_age = b.since_jump;
        land_age = b.since_land;
        fresh = false;
        change.Start(Move::Idle, kNone, 1.0f);
        change.Step(kTick);
    }

    void Step(const Body& b, const assets::HeldClips& clips, float dt) {
        if (fresh) Reset(b);
        way.Step(dt);
        change.Step(dt);
        act.Step(dt);
        const bool moves = b.speed > 0.25f;
        Climb(b, clips);
        Walk(b, moves);
        Changes(b, clips);
        Lean(b, dt);
        Trail(b, clips, dt);

        stance = b.stance;
        sprinted = b.sprints;
        climbed = b.climbs != kNone;
        dived = b.dives;
        jump_age = b.since_jump;
        land_age = b.since_land;
    }

    // Over a wall, onto it, down from a sprint, crawling
    void Climb(const Body& b, const assets::HeldClips& clips) {
        const Move now = act.now();
        const bool crawls = now >= Move::CrawlAhead && now <= Move::CrawlRight;
        if (b.climbs != kNone && !climbed) {
            act.Start(b.climbs, b.climbs, 15.0f);
        } else if (b.dives && !dived) {
            act.Start(Move::Dive, Move::Dive, 20.0f);
        } else if (now == Move::OverLow || now == Move::OverHigh || now == Move::UpHigh) {
            const float out = b.aims ? 20.0f : b.sprints ? 12.0f : b.stance != 0u ? 5.0f : now == Move::OverLow ? 15.0f : 20.0f;
            if (b.climbs == kNone && (b.aims || b.shoots || b.sprints || b.reloads || b.stance != 0u || act.age() > Length(clips, now) - out * kTick)) act.Change(kNone, out);
        } else if (now == Move::Dive) {
            if (!b.dives && (b.stance != 2u || b.aims || b.shoots || b.reloads || act.age() > Length(clips, now) - 15.0f * kTick)) act.Change(kNone, 15.0f);
        } else if (b.stance == 2u && b.settled && b.speed > 0.15f && !b.shoots && !b.reloads && !b.aims) {
            const Move to = std::fabs(b.stick.y) >= std::fabs(b.stick.x) ? (b.stick.y >= 0.0f ? Move::CrawlAhead : Move::CrawlBack) : b.stick.x > 0.0f ? Move::CrawlRight : Move::CrawlLeft;
            if (to != now) act.Start(to, to, crawls ? 15.0f : 20.0f, crawls ? act.age() : 0.0f);
        } else if (crawls) {
            act.Change(kNone, b.shoots ? 5.0f : b.reloads || b.stance != 2u ? 20.0f : 15.0f);
        }
    }

    // Steps
    void Walk(const Body& b, bool moves) {
        const Move was = way.now();
        Move to = kNone;
        if (b.climbs != kNone || b.stance == 2u) to = b.stance == 2u && b.aims ? (moves ? Move::AimedWalk : Move::AimedIdle) : kNone;
        else if (b.sprints) to = Move::Sprint;
        else if (b.aims) to = moves ? Move::AimedWalk : Move::AimedIdle;
        else if (moves) to = b.stance == 1u ? Move::Sneak : Move::Run;
        if (to == Move::AimedIdle && (b.rests || b.holds_breath)) to = kNone;
        if (to != was) {
            float ticks = 20.0f;
            if (to == Move::Sprint) ticks = was == Move::Run ? 30.0f : 20.0f;
            else if (to == Move::Run) ticks = was == Move::AimedIdle || was == Move::AimedWalk ? 30.0f : 20.0f;
            else if (to == Move::Sneak) ticks = 12.0f;
            else if (was == Move::Run) ticks = to == kNone ? 10.0f : 8.0f;
            way.Start(to, to, ticks);
        }
        for (uint32_t i = 0u; i < way.n; ++i) {
            Track::Run& r = way.runs[i];
            if (r.hip == Move::Run) r.pace = clamp_val(b.speed / 3.6f, 0.3f, 1.6f);
            else if (r.hip == Move::Sneak || r.hip == Move::AimedWalk) r.pace = clamp_val(b.speed / 1.8f, 0.3f, 1.6f);
        }
    }

    // Getting up and down, jumping, landing, turning on the ground; breathing in between
    void Changes(const Body& b, const assets::HeldClips& clips) {
        const Move now = change.now();
        const bool aloft = b.since_jump < 8.0f && b.since_land > b.since_jump;
        if (b.stance != stance && now == Move::Jump && aloft) return; // the clip of the jump goes on whatever they do in the air
        if (b.stance != stance) {
            if (b.climbs != kNone || b.dives) change.Change(Move::Idle, 20.0f);
            else if (b.stance == 2u) change.Start(Move::ToProne, Move::ToProneAimed, 20.0f);
            else if (stance == 2u && b.reloads) change.Start(Move::Idle, kNone, 20.0f);
            else if (stance == 2u) change.Start(Move::FromProne, Move::FromProneAimed, 20.0f);
            else if (b.stance == 1u) change.Start(Move::ToCrouch, Move::ToCrouchAimed, now == Move::FromCrouch ? 10.0f : 20.0f);
            else change.Start(Move::FromCrouch, Move::FromCrouchAimed, now == Move::ToCrouch ? 40.0f : 4.0f);
            body_yaw = b.yaw;
            return;
        }
        if (b.since_jump < jump_age && b.climbs == kNone) {
            // Once a rifle is up for the sprint, a jump does not show until they come down
            if (b.sprints && now != Move::StartSprint && clips.move(Move::StartSprint)) return;
            change.Start(Move::Jump, Move::Jump, 8.0f);
            return;
        }
        if (b.since_land < land_age) { change.Start(Move::Land, Move::Land, 5.0f); return; }
        if (b.sprints && !sprinted && now == Move::Idle && clips.move(Move::StartSprint)) { change.Start(Move::StartSprint, Move::StartSprint, 1.0f); return; }
        if (b.stance == 2u && b.settled && b.speed < 0.15f && !b.rests) {
            // The elbows stay where they are until the neck has to give; then they shift
            constexpr float kReach = 0.6f;          // rad
            const float off = wrap_angle(b.yaw - body_yaw);
            if (std::fabs(off) > kReach) {
                if (now != Move::ProneTurn || change.age() > Length(clips, Move::ProneTurn) - 0.2f) change.Start(Move::ProneTurn, Move::ProneTurn, 15.0f);
                body_yaw = wrap_angle(b.yaw - (off > 0.0f ? 0.5f : -0.5f) * kReach);
            }
            twist_to = clamp_val(wrap_angle(b.yaw - body_yaw) / kReach, -1.0f, 1.0f);
        } else {
            body_yaw = b.yaw;
            twist_to = 0.0f;
        }
        const bool quiet = b.holds_breath || b.rests;
        if (now == Move::Idle || now == Move::IdleOther) {
            const float len = Length(clips, now);
            if (quiet) change.Start(kNone, kNone, 10.0f);
            else if (now == Move::IdleOther ? change.age() > len - 10.0f * kTick : len > 0.0f && change.age() >= len) {
                if (now == Move::Idle && clips.move(Move::IdleOther) && OneIn(20u)) change.Start(Move::IdleOther, kNone, 10.0f);
                else if (now == Move::IdleOther) change.Start(Move::Idle, kNone, 10.0f);
                else change.runs[change.n - 1u].t = std::fmod(change.age(), len);
            }
            return;
        }
        if (now == kNone) {
            if (!quiet) change.Start(Move::Idle, kNone, 20.0f);
            return;
        }
        if (now == Move::Jump && aloft) return;
        const float ticks = now == Move::FromProne ? 40.0f : 20.0f;
        if (change.age() > Length(clips, now) - ticks * kTick || (now == Move::StartSprint && !b.sprints)) change.Start(quiet ? kNone : Move::Idle, kNone, ticks);
    }

    void Lean(const Body& b, float dt) {
        const auto toward = [dt](float& x, float to, float per_tick) { x += clamp_val(to - x, -per_tick * dt / kTick, per_tick * dt / kTick); };
        const Vec2 stick = b.speed > 0.15f ? b.stick : Vec2{};
        toward(lean_x, stick.x, 0.04f);
        toward(lean_y, stick.y, 0.04f);
        toward(look, b.pitch, 0.1f);
        toward(twist, twist_to, 0.2f);
        const bool crawls = act.now() != kNone;
        toward(still, b.sprints || crawls ? 0.0f : 1.0f, 1.0f / 20.0f);
        toward(aimed, b.aims ? 1.0f : 0.0f, b.aims ? 1.0f / 10.0f : 1.0f / 15.0f);
        toward(lying, b.stance == 2u && !b.aims ? 1.0f : 0.0f, 1.0f / 20.0f);
    }

    // Behind the view by what a proportional and an integral part have not caught up with yet
    void Trail(const Body& b, const assets::HeldClips& clips, float dt) {
        const float turned[3] = { b.pitch - pitch_was, wrap_angle(b.yaw - yaw_was), wrap_angle(b.yaw - yaw_was) };
        pitch_was = b.pitch;
        yaw_was = b.yaw;
        float* const e[3] = { &behind.x, &behind.y, &behind.z };
        float* const sum[3] = { &gathered.x, &gathered.y, &gathered.z };
        const int steps = std::max(1, static_cast<int>(std::ceil(dt / 0.004f)));
        const float h = dt / static_cast<float>(steps);
        for (int a = 0; a < 3; ++a) {
            const auto part = [&](float assets::TcGunLag::*f) {
                const float rests = b.rests ? 1.0f : 0.0f;
                return lerp(lerp(clips.lag[0][0][a].*f, clips.lag[1][0][a].*f, b.zoom), lerp(clips.lag[0][1][a].*f, clips.lag[1][1][a].*f, b.zoom), rests);
            };
            const float pull = 30.0f * part(&assets::TcGunLag::pull), gather = 30.0f * part(&assets::TcGunLag::gather);
            if (pull <= 0.0f || std::fabs(turned[a]) > 1.5f) { *e[a] = *sum[a] = 0.0f; continue; } // turned round in one go: placed there
            const float add = turned[a] / static_cast<float>(steps);
            for (int s = 0; s < steps; ++s) {
                *e[a] += add;
                *sum[a] += *e[a] * h;
                *e[a] = (*e[a] - gather * *sum[a] * h) / (1.0f + pull * h);
            }
        }
    }
    Vec3 Lag(const assets::HeldClips& clips, float zoom, bool rests) const {
        const float e[3] = { behind.x, behind.y, behind.z };
        float r[3] = {};
        for (int a = 0; a < 3; ++a) {
            const assets::TcGunLag& hip = clips.lag[0][rests ? 1 : 0][a];
            const assets::TcGunLag& eye = clips.lag[1][rests ? 1 : 0][a];
            const float most = deg_to_rad(lerp(hip.most_deg, eye.most_deg, zoom));
            r[a] = clamp_val(e[a] * lerp(hip.share, eye.share, zoom), -most, most);
        }
        return { -r[0], -r[1], r[2] };
    }

    void Into(assets::HeldPoseInput& in, const assets::HeldClips& clips, float zoom, bool rests) const {
        change.Add(in, clips, zoom, 1.0f);
        way.Add(in, clips, zoom, 1.0f);
        if (way.now() == Move::Run) {
            const Track::Run& r = way.runs[way.n - 1u];
            in.Add(Move::RunNoise, Seconds(clips, Move::RunNoise, r.t), Ease(r.in / r.in_s));
        }
        act.Add(in, clips, zoom, 1.0f);
        const float hip = still * (1.0f - aimed) * (1.0f - lying), eye = still * aimed, flat = still * lying * (1.0f - aimed);
        const float far_x = std::fabs(lean_x), far_y = std::fabs(lean_y), whole = std::max(1.0f, far_x + far_y);
        in.Add(lean_x < 0.0f ? Move::LeanLeft : Move::LeanRight, 9.0f, hip * far_x / whole);
        in.Add(lean_y < 0.0f ? Move::LeanBack : Move::LeanAhead, 9.0f, hip * far_y / whole);
        in.Add(look > 0.0f ? Move::LookUp : Move::LookDown, 9.0f, hip * std::fabs(look) / (look > 0.0f ? 3.2f : 4.0f));
        in.Add(lean_x < 0.0f ? Move::AimedLeanLeft : Move::AimedLeanRight, 9.0f, eye * far_x);
        in.Add(twist < 0.0f ? Move::LyingLeanLeft : Move::LyingLeanRight, 9.0f, flat * std::fabs(twist));
        in.lag = Lag(clips, zoom, rests);
    }
};

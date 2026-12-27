// Included by war_simulation.cpp. The lamps, lasers and scopes on the guns of others, for the picture: where they are, what
// they shine on and what stands between them and the camera. Nothing in the match asks for this.

namespace {
constexpr float kLampSeen = 50.0f, kLaserSeen = 75.0f;   // metres; TC has faded their flares out by then, a scope flashes at any distance
constexpr float kLampReach = 25.0f, kLaserReach = 300.0f;
constexpr size_t kLightsFollowed = 24u;                  // so many are shown: of the nearest kLightsKnown those in plain view, then the others,
constexpr size_t kLightsKnown = 64u;
constexpr size_t kAskedAtOnce = 3u;                      // so many are looked at in one frame: what hides them, what they shine on
constexpr size_t kBodiesTested = 6u;                     // lasers that end on somebody's body
} // namespace

void WarSimulation::Impl::add_gun_light(RenderFrameData& out, uint32_t who, const CarriedSet::Light& l) const {
    const bool own = who == UINT32_MAX && out.outside.on && out.player_downed_has_weapon; // the player, seen from outside
    if (own) {
        if (l.kind == GunLight::Kind::Lamp ? !player_.tc.light : l.kind == GunLight::Kind::Laser && !player_.laser_sight_enabled) return;
    } else if (who >= out.soldiers.size() || who >= out.soldier_weapon_transforms.size() || (out.soldiers[who].team_and_flags & (1u << 6)) != 0u) {
        return; // nobody, or dead
    }
    const Mat4& gun = own ? out.player_downed_weapon : out.soldier_weapon_transforms[who];
    if (gun.m[3][3] < 0.5f || l.place >= carried_set_->places.size()) return;
    const Mat4 at = carried_set_->places[l.place] * gun;
    GunLight g;
    g.soldier = who;
    g.kind = l.kind;
    g.pos = { at.m[3][0], at.m[3][1], at.m[3][2] };
    g.dir = normalize({ at.m[2][0], at.m[2][1], at.m[2][2] }, { 0.0f, 0.0f, 1.0f });
    out.gun_lights.push_back(g);
}

// Keeps those that matter from where the camera is, the nearest first
void WarSimulation::Impl::look_at_gun_lights(RenderFrameData& f) const {
    auto& all = f.gun_lights;
    std::erase_if(all, [&](const GunLight& g) {
        const Vec3 to = f.camera_pos - g.pos;
        const float away = length(to);
        // A scope flashes only for those it points at
        if (g.kind == GunLight::Kind::Glint) return dot(g.dir, to) < 0.85f * away || dot(to, f.camera_fwd) > 0.0f;
        return away > (g.kind == GunLight::Kind::Lamp ? kLampSeen : kLaserSeen);
    });
    // A flash in the distance matters more than a lamp there
    const auto away = [&](const GunLight& g) { return distance_sq(g.pos, f.camera_pos) * (g.kind == GunLight::Kind::Glint ? 0.25f : 1.0f); };
    std::sort(all.begin(), all.end(), [&](const GunLight& a, const GunLight& b) { return away(a) < away(b); });
    if (all.size() > kLightsKnown) all.resize(kLightsKnown);
    // Every ray through the level costs time, so only a few are asked anew each time, those that have waited longest. For the
    // others the wall they shone on is remembered, on which the spot goes on moving.
    ++light_round_;
    std::array<std::pair<uint32_t, uint32_t>, kLightsKnown> turn{}; // last time asked, which light
    std::array<LookedAt*, kLightsKnown> memory{};
    looked_at_.reserve(kLightsKnown * 4u);                          // so that the pointers stay good
    std::erase_if(looked_at_, [&](const LookedAt& l) { return light_round_ - l.used > 30u; });
    for (size_t i = 0u; i < all.size(); ++i) {
        const uint32_t id = all[i].soldier < f.soldier_ids.size() ? f.soldier_ids[all[i].soldier] : all[i].soldier;
        const uint32_t key = id * 4u + static_cast<uint32_t>(all[i].kind);
        turn[i].second = static_cast<uint32_t>(i);
        auto it = std::find_if(looked_at_.begin(), looked_at_.end(), [&](const LookedAt& l) { return l.key == key; });
        if (it == looked_at_.end()) {
            if (looked_at_.size() == looked_at_.capacity()) continue;
            it = looked_at_.insert(looked_at_.end(), LookedAt{});
            it->key = key;
        }
        it->used = light_round_;
        memory[i] = &*it;
        turn[i].first = it->asked;
    }
    // In a crowd most of them are behind walls: the places go to those in plain view first, and one of the others is asked each time
    const size_t shown = std::min(all.size(), kLightsFollowed), others = all.size() > shown ? 1u : 0u;
    const auto rest = turn.begin() + static_cast<std::ptrdiff_t>(shown), last = turn.begin() + static_cast<std::ptrdiff_t>(all.size());
    if (others != 0u) std::stable_partition(turn.begin(), last, [&](const auto& t) { return memory[t.second] && (memory[t.second]->seen || memory[t.second]->spot_seen); });
    std::sort(turn.begin(), rest);
    size_t asked = 0u, bodies = 0u;
    for (size_t n = 0u; n < shown + others; ++n) {
        const uint32_t which = n < others ? std::min_element(rest, last)->second : turn[n - others].second;
        GunLight& g = all[which];
        LookedAt* const was = memory[which];
        if (!was) continue;
        const bool lamp = g.kind == GunLight::Kind::Lamp, glint = g.kind == GunLight::Kind::Glint;
        const float farthest = lamp ? kLampReach : kLaserReach;
        if (asked < kAskedAtOnce) {
            ++asked;
            was->asked = light_round_;
            ShotHit h;
            was->seen = (lamp || glint || dot(g.dir, f.camera_pos - g.pos) > 0.0f) && !tc_ray(f.camera_pos, g.pos, h, UINT32_MAX, true);
            if (!glint) {
                was->wall = tc_ray(g.pos, g.pos + g.dir * farthest, h, UINT32_MAX, true);
                g.reach = was->wall ? distance(g.pos, h.pos) : farthest;
                g.normal = was->wall ? h.normal : -g.dir;
                if (lamp) {
                    ShotHit between;
                    was->spot_seen = was->wall && !tc_ray(f.camera_pos, h.pos + h.normal * 0.1f, between, UINT32_MAX, true);
                } else {
                    laser_on_body(f, g, bodies);
                }
                was->reach = g.reach;
                was->normal = g.normal;
                was->plane = dot(g.pos + g.dir * g.reach, g.normal);
            }
        } else if (!glint) {
            const float down = dot(g.dir, was->normal);
            const float along = std::fabs(down) > 0.05f ? (was->plane - dot(g.pos, was->normal)) / down : was->reach;
            g.reach = along > 0.0f ? std::min(along, farthest) : was->reach;
            g.normal = was->normal;
        }
        g.seen = was->seen;
        g.spot_seen = was->spot_seen;
    }
    if (others == 0u) return;
    std::sort(turn.begin(), rest, [](const auto& a, const auto& b) { return a.second < b.second; }); // the nearest first again
    for (size_t n = 0u; n < shown; ++n) all[n] = all[turn[n].second];
    all.resize(shown);
}

// Somebody who stands in the way of a laser has the dot on them
void WarSimulation::Impl::laser_on_body(const RenderFrameData& f, GunLight& g, size_t& io_tested) const {
    uint32_t who = UINT32_MAX;
    float nearest = g.reach;
    for (uint32_t i = 0u; i < f.soldiers.size() && i < f.soldier_ids.size(); ++i) {
        if (i == g.soldier || (f.soldiers[i].team_and_flags & (1u << 6)) != 0u) continue;
        const Vec3 to = f.soldiers[i].pos + Vec3{ 0.0f, 0.9f, 0.0f } - g.pos;
        const float along = dot(to, g.dir);
        if (along < 0.5f || along > nearest) continue;
        const Vec3 aside = to - g.dir * along;
        if (aside.x * aside.x + aside.z * aside.z > 0.35f * 0.35f || std::fabs(aside.y) > 1.0f) continue;
        nearest = along;
        who = i;
    }
    if (who == UINT32_MAX) return;
    const uint32_t id = f.soldier_ids[who];
    if (id >= army_.active_count || io_tested == kBodiesTested) return;
    ++io_tested;
    static thread_local std::vector<assets::BoneTrs> pose;
    float t = 1.0f;
    TcBodyZone zone{};
    if (!tc_ray_body(id, g.pos, g.pos + g.dir * g.reach, pose, t, zone)) return;
    g.reach *= t;
    g.normal = -g.dir;
}

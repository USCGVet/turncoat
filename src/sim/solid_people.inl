// People are solid (included by war_simulation.cpp, for every map): nobody walks through anybody, and nobody appears where
// somebody already stands. The player's own steps are taken in player_and_vehicles.cpp, with core/solid_people.h.

namespace {

constexpr float kBotsApart = 0.60f;         // m between two bots, a little less than TC's 0.70 for matches with a thousand of them
constexpr float kBotsPacked = 0.38f;        // and in the worst crowd
constexpr float kRoom = 0.80f;              // m around the spot where somebody appears
constexpr float kKeepOff = 0.15f;           // m beyond that in which others may still come too close within one tick

uint64_t people_cell_key(float x, float z) {
    const auto cell = [](float v) { return static_cast<uint32_t>(static_cast<int32_t>(std::floor(v * 0.5f))); };
    return (static_cast<uint64_t>(cell(x)) << 32u) | cell(z);
}

} // namespace

// Sorts tc_unsorted_ into cells of two metres, everybody in the order they were put in: the same on any number of threads
void WarSimulation::Impl::sort_into_cells(TcNearGrid& g) {
    const auto cell = [](float v) { return static_cast<uint32_t>(static_cast<int32_t>(std::floor(v * (1.0f / kNearCell)))) & (kNearSide - 1u); };
    tc_cells_.clear();
    for (const TcNeighbour& o : tc_unsorted_) tc_cells_.push_back(cell(o.z) * kNearSide + cell(o.x));
    g.start.assign(static_cast<size_t>(kNearSide) * kNearSide + 1u, 0u);
    for (const uint32_t c : tc_cells_) ++g.start[c + 1u];
    for (size_t c = 1u; c < g.start.size(); ++c) g.start[c] += g.start[c - 1u];
    g.fill.assign(g.start.begin(), g.start.end() - 1);
    g.list.resize(tc_unsorted_.size());
    for (size_t k = 0u; k < tc_unsorted_.size(); ++k) g.list[g.fill[tc_cells_[k]]++] = tc_unsorted_[k];
    tc_unsorted_.clear();
}

// Nobody lets themselves be pushed off the floor they know: over an edge, into a gap they cannot leave again
bool WarSimulation::Impl::keep_to_the_floor(uint32_t from_node, float px, float py, float pz, float& nx, float& nz) const {
    const uint32_t n_nodes = nav_.num_nodes();
    if (from_node >= n_nodes) return false;
    const uint32_t nn = tc_step_near(from_node, nx, py, nz);
    if (nn >= n_nodes) return false;
    const float ox = nx - nav_.node_x[nn], oz = nz - nav_.node_z[nn], off2 = ox * ox + oz * oz;
    const float wx = px - nav_.node_x[nn], wz = pz - nav_.node_z[nn];
    if (off2 <= 0.52f * 0.52f || off2 <= wx * wx + wz * wz + 1e-4f || std::abs(nav_.node_y[nn] - py) >= 1.0f) return false;
    const float inv = 1.0f / std::sqrt(off2), out = ((nx - px) * ox + (nz - pz) * oz) * inv;
    nx -= ox * inv * out; // along the edge instead
    nz -= oz * inv * out;
    return true;
}

// Before the player moves: who is close, and which way the player wants to go
void WarSimulation::Impl::look_around_player(const PlayerInputState& in, float dt) {
    around_me_.list.clear();
    my_way_ = {};
    const bool walks = tc_on_the_field(me_) && !player_.on_ladder && !player_.swimming && !player_.tc.vault && (!rules_ || tc_of(me_).scene < 0);
    if (!walks) {
        around_me_.stuck_s = 0.0f;
        return;
    }
    const float r = rules_ ? rules_->movement.radius : kPersonRadius;
    around_me_.apart = 2.0f * r;
    const Vec3 fwd{ std::sin(player_.yaw), 0.0f, std::cos(player_.yaw) }, right{ fwd.z, 0.0f, -fwd.x };
    const Vec3 wish = fwd * in.move_forward + right * in.move_right;
    if (length_sq(wish) > 0.04f) my_way_ = normalize(wish);
    static constexpr float kTall[3] = { 1.8f, 1.15f, 0.3f };
    const uint8_t team = tc_team_of(me_);
    const uint32_t n = army_.active_count;
    for (uint32_t i = 0u; i < n; ++i) {
        const float dx = army_.pos_x[i] - player_.pos.x, dz = army_.pos_z[i] - player_.pos.z;
        if (std::fabs(dx) > 2.5f || std::fabs(dz) > 2.5f || std::fabs(army_.pos_y[i] - player_.pos.y) > 2.5f) continue;
        if (i == me_ || army_.alive[i] == 0u || army_.in_vehicle_cabin[i] != 0u || army_.vault_active[i] != 0u) continue;
        const uint32_t stance = tc_stance_of(i);
        const float tall = rules_ ? rules_->movement.body[stance] : kTall[stance];
        around_me_.list.push_back({ { army_.pos_x[i], army_.pos_y[i], army_.pos_z[i] }, tall, army_.team[i] == team });
    }
    around_me_.Press(player_.pos, my_way_, player_.vel.x * my_way_.x + player_.vel.z * my_way_.z, dt);
}

// After everybody has moved: whoever has come too close to somebody else goes back, and it is those who walked into the others,
// not the ones who stood there.
void WarSimulation::Impl::keep_people_apart(float dt) {
    const uint32_t n = army_.active_count;
    fresh_.clear();
    tc_unsorted_.clear();
    solid_.assign(n, 0u);
    held_up_.resize(n, 0.0f);
    for (uint32_t i = 0u; i < n; ++i) {
        if (army_.alive[i] == 0u || army_.in_vehicle_cabin[i] != 0u) continue;
        tc_unsorted_.push_back({ army_.pos_x[i], army_.pos_y[i], army_.pos_z[i], army_.vel_x[i], army_.vel_z[i], i, army_.team[i] });
        if (army_.vault_active[i] == 0u) solid_[i] = (rules_ && tc_[i].scene >= 0) || i >= guest_first_ ? 2u : 1u;
    }
    if (tc_on_the_field(me_)) {
        tc_unsorted_.push_back({ player_.pos.x, player_.pos.y, player_.pos.z, player_.vel.x, player_.vel.z, me_, tc_team_of(me_) });
    }
    sort_into_cells(people_);
    if (n == 0u || snap_pos_x_.size() != n || people_.list.size() < 2u) return;

    const bool i_block = !player_.on_ladder && !player_.tc.vault;
    const float me_apart = 2.0f * (rules_ ? rules_->movement.radius : kPersonRadius);
    const float reach = std::max(me_apart, kBotsApart) + kKeepOff;
    touching_.resize(static_cast<size_t>(n) * kMostTouching);
    touching_n_.assign(n, 0u);
    pool_->parallel_for(n, 32u, [&](uint32_t, uint32_t b, uint32_t e) {
        for (uint32_t i = b; i < e; ++i) {
            if (solid_[i] != 1u) continue;
            const float x = army_.pos_x[i], y = army_.pos_y[i], z = army_.pos_z[i], ix = snap_pos_x_[i], iz = snap_pos_z_[i];
            uint8_t count = 0u;
            tc_near(people_, x, z, reach, [&](const TcNeighbour& o) {
                const bool me = o.who == me_;
                if (o.who == i || count == kMostTouching || std::fabs(o.y - y) > 1.2f || (me ? !i_block : solid_[o.who] == 0u)) return;
                const float d2 = (o.x - x) * (o.x - x) + (o.z - z) * (o.z - z);
                if (d2 > reach * reach) return;
                const float ox = me ? o.x : snap_pos_x_[o.who], oz = me ? o.z : snap_pos_z_[o.who];
                const float nx = ox - ix, nz = oz - iz, before = std::sqrt(nx * nx + nz * nz);
                float apart = me ? me_apart : kBotsApart;
                if (o.team == army_.team[i]) {
                    apart = me ? PeopleApart(apart, std::max(held_up_[i], around_me_.stuck_s))
                               : std::max(kBotsPacked, PeopleApart(apart, std::max(held_up_[i], held_up_[o.who])));
                }
                const float least = std::min(apart, before + kPartSpeed * dt);
                if (d2 > (least + kKeepOff) * (least + kKeepOff)) return;
                float share = 1.0f;
                if (!me && solid_[o.who] == 1u) {
                    const float inv = 1.0f / std::max(1e-3f, before);
                    const float mine = std::max(0.0f, ((x - ix) * nx + (z - iz) * nz) * inv);
                    const float theirs = std::max(0.0f, -((o.x - ox) * nx + (o.z - oz) * nz) * inv);
                    share = clamp_val((mine + 0.004f) / (mine + theirs + 0.008f), 0.1f, 0.9f);
                }
                touching_[static_cast<size_t>(i) * kMostTouching + count++] = { o.who, least, share };
            });
            touching_n_[i] = count;
        }
    });

    // Everybody at the same time, a few times over: the result does not depend on who comes first
    for (int side = 0; side < 2; ++side) {
        solid_x_[side].assign(army_.pos_x.begin(), army_.pos_x.begin() + n);
        solid_z_[side].assign(army_.pos_z.begin(), army_.pos_z.begin() + n);
    }
    constexpr int kRounds = 3;
    for (int round = 0; round < kRounds; ++round) {
        const std::vector<float>&x0 = solid_x_[round & 1], &z0 = solid_z_[round & 1];
        std::vector<float>&x1 = solid_x_[(round & 1) ^ 1], &z1 = solid_z_[(round & 1) ^ 1];
        pool_->parallel_for(n, 64u, [&](uint32_t, uint32_t b, uint32_t e) {
            for (uint32_t i = b; i < e; ++i) {
                if (touching_n_[i] == 0u) continue;
                float sx = 0.0f, sz = 0.0f, hits = 0.0f;
                for (uint32_t k = 0u; k < touching_n_[i]; ++k) {
                    const PersonContact& c = touching_[static_cast<size_t>(i) * kMostTouching + k];
                    const bool me = c.who == me_;
                    float dx = x0[i] - (me ? player_.pos.x : x0[c.who]), dz = z0[i] - (me ? player_.pos.z : z0[c.who]);
                    float d = std::sqrt(dx * dx + dz * dz);
                    if (d >= c.least) continue;
                    if (d < 1e-3f) {
                        // On the very same spot there is no direction to part in: give them one
                        const float a = static_cast<float>((std::min(i, c.who) * 2654435761u) >> 20) * (kTwoPi / 4096.0f), s = i < c.who ? 1.0f : -1.0f;
                        dx = std::cos(a) * s;
                        dz = std::sin(a) * s;
                        d = 1.0f;
                    }
                    const float push = (c.least - (d == 1.0f ? 0.0f : d)) * c.share / d;
                    sx += dx * push;
                    sz += dz * push;
                    hits += 1.0f;
                }
                const float f = hits > 1.0f ? 1.4f / hits : 1.0f;
                x1[i] = x0[i] + sx * f;
                z1[i] = z0[i] + sz * f;
            }
        });
    }

    const std::vector<float>&to_x = solid_x_[kRounds & 1], &to_z = solid_z_[kRounds & 1];
    const float radius = SoldierCapsuleRadius(collider_.OnTcMap(), 0.32f);
    const bool walls = !collider_.Empty(), floors = !collider_.WalkableEmpty(), ground = terrain_.valid();
    pool_->parallel_for(n, 16u, [&](uint32_t, uint32_t b, uint32_t e) {
        for (uint32_t i = b; i < e; ++i) {
            if (solid_[i] != 1u) {
                held_up_[i] = 0.0f;
                continue;
            }
            const float x = army_.pos_x[i], y = army_.pos_y[i], z = army_.pos_z[i];
            float dx = to_x[i] - x, dz = to_z[i] - z, off = std::sqrt(dx * dx + dz * dz);
            if (touching_n_[i] != 0u && off > 0.002f) {
                Vec3 at{ to_x[i], y, to_z[i] };
                if (walls) collider_.ResolveCircleXZ(at, radius, 1.72f);
                if (rules_ && !tc_[i].steps) keep_to_the_floor(army_.nav_node[i], x, y, z, at.x, at.z);
                float sup = y;
                bool fits = std::hypot(at.x - x, at.z - z) < off + 0.15f;
                if (fits && ground && army_.swimming[i] == 0u) {
                    sup = floors ? collider_.SampleSupportHeight(terrain_, at.x, at.z, y, 1.4f) : sample_terrain_exact(terrain_, at.x, at.z);
                    fits = std::fabs(sup - y) < 0.6f && (sup >= terrain_.water_height - 1.1f || y < terrain_.water_height - 1.1f);
                }
                if (fits) {
                    army_.pos_x[i] = at.x;
                    army_.pos_y[i] = sup;
                    army_.pos_z[i] = at.z;
                    dx = at.x - x;
                    dz = at.z - z;
                    off = std::sqrt(dx * dx + dz * dz);
                    const float inv = 1.0f / std::max(1e-4f, off), into = (army_.vel_x[i] * dx + army_.vel_z[i] * dz) * inv;
                    if (into < 0.0f) {
                        const float less = std::min(-into, off / std::max(1e-4f, dt));
                        army_.vel_x[i] += dx * inv * less;
                        army_.vel_z[i] += dz * inv * less;
                    }
                }
            }
            const float wish = i < people_wish_.size() ? people_wish_[i] : 0.0f;
            const float gone = std::hypot(army_.pos_x[i] - snap_pos_x_[i], army_.pos_z[i] - snap_pos_z_[i]);
            held_up_[i] = touching_n_[i] != 0u && wish > 1.0f && gone < 0.3f * wish * dt ? std::min(8.0f, held_up_[i] + dt) : std::max(0.0f, held_up_[i] - 2.0f * dt);
        }
    });
}

// Which way soldier i steps aside for the player, who wants to get past: m/s, nothing when they are not in the way
Vec3 WarSimulation::Impl::out_of_my_way(uint32_t i, const Vec3& at) const {
    if (length_sq(my_way_) == 0.0f || army_.team[i] != tc_team_of(me_) || std::fabs(at.y - player_.pos.y) > 1.6f) return {};
    const float dx = at.x - player_.pos.x, dz = at.z - player_.pos.z;
    const float along = dx * my_way_.x + dz * my_way_.z, side = dx * my_way_.z - dz * my_way_.x; // > 0: right of the way
    if (along < 0.0f || along > 1.7f || std::fabs(side) > 0.8f) return {};
    const float s = std::fabs(side) < 0.08f ? (((i * 2654435761u) >> 31u) != 0u ? 1.0f : -1.0f) : (side > 0.0f ? 1.0f : -1.0f);
    const float hurry = 2.2f * std::min(1.0f, (1.7f - along) * 1.5f) * std::min(1.0f, (0.8f - std::fabs(side)) * 4.0f);
    return Vec3{ my_way_.z * s, 0.0f, -my_way_.x * s } * hurry;
}

// Over an obstacle one after the other: whether soldier i, who wants to climb that way, finds nobody on it or behind it
bool WarSimulation::Impl::may_climb(uint32_t i, const Vec3& at, float dx, float dz, float dt) {
    const float len = std::sqrt(dx * dx + dz * dz);
    if (len < 1e-3f) return true;
    dx /= len;
    dz /= len;
    bool climbed = false, stood_on = false, company = false;
    tc_near(near_, at.x, at.z, 3.4f, [&](const TcNeighbour& o) {
        if (o.who == i || std::fabs(o.y - at.y) > 2.2f) return;
        const float ox = o.x - at.x, oz = o.z - at.z, along = ox * dx + oz * dz, side = std::fabs(ox * dz - oz * dx);
        if (side > 0.75f || along < -0.6f) return;
        if (o.climbs) climbed = climbed || along < (o.vx * dx + o.vz * dz > 0.0f ? 0.85f : 3.2f);
        else if (along > 0.35f && along < len + 0.5f && side < 0.55f) stood_on = true;
        else if (along < 0.9f) company = true;
    });
    // Those who wait for the same gap do not all go at once. And nobody waits forever for somebody who only stands there.
    const bool turn = !company || (static_cast<uint32_t>(sim_tick_) + i * 7u) % 10u == 0u;
    if (!climbed && turn && (!stood_on || climb_wait_[i] > 0.7f)) {
        climb_wait_[i] = 0.0f;
        return true;
    }
    climb_wait_[i] = std::min(3.0f, climb_wait_[i] + dt);
    return false;
}

// Whether anybody but `but` stands within `room` metres of a place
bool WarSimulation::Impl::somebody_there(const Vec3& at, float room, uint32_t but) const {
    const auto on_it = [&](float x, float y, float z) {
        return std::fabs(y - at.y) < 1.5f && (x - at.x) * (x - at.x) + (z - at.z) * (z - at.z) < room * room;
    };
    if (but != me_ && tc_on_the_field(me_) && on_it(player_.pos.x, player_.pos.y, player_.pos.z)) return true;
    const uint32_t n = army_.active_count;
    const auto stands = [&](uint32_t i) { return i != but && i < n && army_.alive[i] != 0u && army_.in_vehicle_cabin[i] == 0u; };
    bool taken = false;
    tc_near(people_, at.x, at.z, room + 0.2f, [&](const TcNeighbour& o) {
        if (!taken && stands(o.who)) taken = on_it(army_.pos_x[o.who], army_.pos_y[o.who], army_.pos_z[o.who]);
    });
    for (int k = 0; k < 4 && !taken && !fresh_.empty(); ++k) { // the room reaches into four cells at the most
        const float x = at.x + ((k & 1) != 0 ? room : -room), z = at.z + ((k & 2) != 0 ? room : -room);
        const auto it = fresh_.find(people_cell_key(x, z));
        if (it == fresh_.end()) continue;
        for (const uint32_t i : it->second) taken = taken || (stands(i) && on_it(army_.pos_x[i], army_.pos_y[i], army_.pos_z[i]));
    }
    return taken;
}

// The next place to `at` that is free, on the same floor and not behind a wall. Leaves everything as it is when there is none.
bool WarSimulation::Impl::find_room(Vec3& at, uint32_t& node, uint32_t who) {
    if (!somebody_there(at, kRoom, who)) return true;
    if (rules_ && nav_.valid()) {
        const uint32_t from = node < nav_.num_nodes() ? node : nav_.find_nearest_node_3d(at.x, at.y, at.z, true);
        if (from >= nav_.num_nodes()) return false;
        room_seen_.resize(nav_.num_nodes(), 0u);
        ++room_look_;
        room_open_.assign(1u, from);
        room_seen_[from] = room_look_;
        for (size_t k = 0u; k < room_open_.size() && k < 4000u; ++k) {
            const uint32_t u = room_open_[k];
            const Vec3 p{ nav_.node_x[u], nav_.node_y[u], nav_.node_z[u] };
            if (!somebody_there(p, kRoom, who)) {
                at = p;
                node = u;
                return true;
            }
            for (uint32_t e = nav_.adj_offsets[u]; e < nav_.adj_offsets[u + 1u]; ++e) {
                const uint32_t v = nav_.adj_neighbors[e];
                const uint8_t way = e < nav_.adj_flags.size() ? nav_.adj_flags[e] : uint8_t{ 0u }; // a simple graph has none
                if ((way & (NAV_EDGE_VAULT | NAV_EDGE_BREACH)) != 0u || room_seen_[v] == room_look_) continue;
                room_seen_[v] = room_look_;
                room_open_.push_back(v);
            }
        }
        return false;
    }
    const float radius = SoldierCapsuleRadius(collider_.OnTcMap(), 0.34f);
    const bool in_water = terrain_.valid() && at.y < terrain_.water_height - 0.6f;
    for (int ring = 1; ring <= 16; ++ring) {
        const float r = 0.85f * static_cast<float>(ring);
        const int places = std::min(6 * ring, 40);
        for (int k = 0; k < places; ++k) {
            const float a = (static_cast<float>(k) + 0.5f * static_cast<float>(ring & 1)) * (kTwoPi / static_cast<float>(places));
            Vec3 p{ at.x + std::cos(a) * r, at.y, at.z + std::sin(a) * r };
            if (terrain_.valid()) {
                p.y = collider_.WalkableEmpty() ? sample_terrain_exact(terrain_, p.x, p.z) : collider_.SampleSupportHeight(terrain_, p.x, p.z, at.y, 1.4f);
                if (std::fabs(p.y - at.y) > 0.5f + 0.35f * r || (!in_water && p.y < terrain_.water_height - 0.6f)) continue;
            }
            if (somebody_there(p, kRoom, who)) continue;
            Vec3 probe = p;
            if (!collider_.Empty() && (collider_.ResolveCircleXZ(probe, radius, 1.72f) ||
                                       !collider_.HasLineOfSight(at + Vec3{ 0.0f, 1.0f, 0.0f }, p + Vec3{ 0.0f, 1.0f, 0.0f }))) continue;
            at = p;
            return true;
        }
    }
    return false;
}

// Somebody has appeared there, before the next tick knows about it
void WarSimulation::Impl::took_place(uint32_t who) {
    fresh_[people_cell_key(army_.pos_x[who], army_.pos_z[who])].push_back(who);
}

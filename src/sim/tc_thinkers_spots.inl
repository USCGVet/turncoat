// AI players: what people call by its name on a map (map_spots.h), and getting from floor to floor. "Ride the elevator", "meet me at the burning train",
// "flank them by the stairs". Member functions of WarSimulation::Impl, included at the end of war_simulation.cpp. TC maps only.

namespace {

constexpr float kDoorsAt = 0.75f;      // m in front of the doors: there one waits for an elevator
constexpr float kOtherLift = 15.0f;    // s until they try the one next to it,
constexpr float kNoLift = 45.0f;       // and until they have had enough
constexpr float kLiftStands = 12.0f;   // s in a cabin that does not go
constexpr size_t kMostSpots = 24u;     // answers to one question

} // namespace

// How far they have to walk to each of these
std::vector<float> WarSimulation::Impl::tc_thinker_walks(const Thinker& t, std::initializer_list<const MapSpot::End*> ends) const {
    std::vector<float> m(ends.size(), 0.0f);
    if (t.who >= bots()) return m;
    const Vec3 at = tc_feet_of(t.who);
    const std::vector<MapWords::Road> roads = map_words_.Roads(map_words_.At(nav_, at));
    std::transform(ends.begin(), ends.end(), m.begin(), [&](const MapSpot::End* e) {
        const uint32_t place = e->Valid() ? map_words_.At(nav_, e->at) : MapWords::kNowhere;
        return (place < roads.size() ? std::min(roads[place].m, 5000.0f) : 5000.0f) + 0.1f * flat_distance(e->at, at) + std::fabs(e->at.y - at.y); // the last two: for what lies in the same place
    });
    return m;
}

// The one with that name; of several, the one with the shortest way for them. "ANY": of those that lead to another floor
const MapSpot* WarSimulation::Impl::tc_thinker_spot(const Thinker& t, const std::string& name) const {
    const auto far_off = [&](const MapSpot& s) {
        const std::vector<float> m = s.Climbs() ? tc_thinker_walks(t, { &s.up[0], &s.up[1] }) : tc_thinker_walks(t, { &s.stand });
        return *std::min_element(m.begin(), m.end());
    };
    if (name != "ANY" && !name.empty()) return map_spots_.Find(name, far_off);
    const MapSpot* pick = nullptr;
    for (const MapSpot& s : map_spots_.All()) if (s.Climbs() && (pick == nullptr || far_off(s) < far_off(*pick))) pick = &s;
    return pick;
}

// Where somebody is who is "at" it. HOUSE2F3 is the third floor
MapSpot::End WarSimulation::Impl::tc_thinker_spot_at(const Thinker& t, const std::string& name) const {
    if (name.empty() || name == "ANY") return {};
    if (const size_t f = name.rfind('F'); f != std::string::npos && f >= 5u && f + 2u == name.size() && name[f + 1u] >= '1' && name[f + 1u] <= '9') {
        const MapSpot* const s = tc_thinker_spot(t, name.substr(0u, f));
        const size_t floor = static_cast<size_t>(name[f + 1u] - '1');
        return s != nullptr && s->is == MapSpot::Is::House && floor < s->floors.size() ? s->floors[floor] : MapSpot::End{};
    }
    const MapSpot* const s = tc_thinker_spot(t, name);
    if (s == nullptr) return {};
    if (!s->Climbs() || t.who >= bots()) return s->stand;
    const std::vector<float> m = tc_thinker_walks(t, { &s->up[0], &s->up[1] }); // the end they get to first
    return m[0] <= m[1] ? s->up[0] : s->up[1];
}

// ---------------------------------------------------------------------------------------------------------------------
// From floor to floor
// ---------------------------------------------------------------------------------------------------------------------

// One tick further. `way`: 1 up, -1 down, 0 = from the end that is closer. `goes`: one tick closer to that node, true = there
WarSimulation::Impl::ThinkerStep WarSimulation::Impl::tc_thinker_rides(Thinker& t, const std::string& name, int way, float dt, std::string& why, const std::function<bool(uint32_t, float)>& goes) {
    using Step = ThinkerStep;
    using Does = LevelMoves::Lift::Does;
    Thinker::Ride& r = t.ride;
    const uint32_t i = t.who;
    const Vec3 at = tc_feet_of(i);
    const auto fails = [&](std::string text) { why = std::move(text); r = {}; return Step::Failed; };
    if (r.phase == 0u) {
        const MapSpot* const s = tc_thinker_spot(t, name);
        if (s == nullptr || !s->Climbs()) return fails("there is nothing like that here");
        if (way == 0) way = distance_sq(tc_thinker_spot_at(t, s->name).at, s->up[0].at) < 0.01f ? 1 : -1;
        r = {};
        r.spot = static_cast<uint32_t>(s - map_spots_.All().data());
        r.up = way > 0;
        r.phase = 1u;
    }
    if (r.spot >= map_spots_.All().size()) return fails("the map has changed");
    r.tick = sim_tick_;
    r.s += dt;
    const MapSpot& s = map_spots_.All()[r.spot];
    const std::array<MapSpot::End, 2>& ends = r.up ? s.up : s.down;
    if (s.is != MapSpot::Is::Elevator) {
        if (r.phase == 1u && goes(ends[0].node, 1.8f)) r.phase = 2u;
        if (r.phase == 1u || !goes(ends[1].node, 1.8f)) return Step::On;
        r = {};
        return Step::Done;
    }

    // An elevator: to its doors, look at them until they open, in, wait, out
    const std::vector<LevelMoves::Lift>& lifts = level_moves_.Lifts();
    const int from = r.up ? 0 : 1, to = 1 - from;
    const auto spot = [&](const LevelMoves::Lift& l, int stop, float x, float z) { return l.how.frame.transform_point({ x, stop == 0 ? 0.0f : l.how.rise, z }); };
    const auto middle = [](const LevelMoves::Lift& l, int stop) { return 0.5f * (l.how.stops[stop].left + l.how.stops[stop].right); };
    TcSoldier& b = tc_[i];
    if (r.lift >= lifts.size()) {
        float least = 1e9f;
        for (const uint32_t k : s.lifts) {
            const LevelMoves::Lift& l = lifts[k];
            if (l.dark >= 0.0f || k == r.not_that) continue;
            const Vec3 front = spot(l, from, middle(l, from), l.how.stops[from].out + kDoorsAt);
            const float d = flat_distance(front, at) + (l.stop == from && l.does != Does::Rides ? 0.0f : 6.0f);
            if (d < least) { least = d; r.lift = k; r.node = nav_.find_nearest_node_3d(front.x, front.y, front.z, true); }
        }
        if (r.lift >= lifts.size()) return fails("the elevators have no power");
    }
    const LevelMoves::Lift& l = lifts[r.lift];
    const Vec3 q = l.to.transform_point(at), out = l.how.frame.transform_dir({ 0.0f, 0.0f, 1.0f });
    const bool inside = l.Holds(at, l.y) && q.z < -0.2f;
    const auto steps = [&](const Vec3& p) { // no need to run
        b.steps = true;
        b.steps_to = p;
        b.easy = std::max(b.easy, 0.3f);
    };
    if (r.phase < 3u) {
        if (l.dark >= 0.0f && !inside) { r.lift = UINT32_MAX; return Step::On; } // the current has gone: is there another one?
        if (inside) {
            r.phase = 3u;
            r.waits_s = 0.0f;
            return Step::On;
        }
        const LevelLift::Stop& stop = l.how.stops[from];
        const bool before = std::fabs(at.y - (l.how.frame.transform_point({}).y + (from == 0 ? 0.0f : l.how.rise))) < 0.8f && q.z < stop.out + 3.0f && q.z > -0.3f && std::fabs(q.x - middle(l, from)) < 3.0f;
        if (r.phase == 1u || !before) {
            r.phase = 1u;
            if (goes(r.node, 1.2f) && before) r.phase = 2u;
            return Step::On;
        }
        goes(r.node, 4.0f); // here they stay, whatever else they have in mind
        r.waits_s += dt;
        const float mid = middle(l, from);
        army_.look_yaw[i] = std::atan2(-out.x, -out.z);
        if (l.does == Does::Open && l.stop == from) steps(spot(l, from, mid, std::fabs(q.x - mid) > 0.3f && q.z > stop.out - 0.1f ? stop.out + 0.3f : -0.55f * l.how.depth));
        else {
            steps(spot(l, from, mid, stop.out + kDoorsAt));
            b.calls = { -out.x, -out.z };
        }
        if (r.waits_s > kOtherLift && r.not_that >= lifts.size() && s.lifts.size() > 1u) {
            r.not_that = r.lift;
            r.lift = UINT32_MAX;
            r.phase = 1u;
        } else if (r.waits_s > kNoLift) {
            return fails("it does not come");
        }
        return Step::On;
    }

    // In the cabin, or on the way out of it
    r.waits_s += dt;
    const bool arrived = l.stop == to && l.does == Does::Open, stuck = l.stop == from && l.does == Does::Open && (l.dark >= 0.0f || r.waits_s > kLiftStands);
    const int stop = arrived ? to : from;
    army_.look_yaw[i] = std::atan2(out.x, out.z);
    if (!inside && !arrived && !stuck && q.z > 0.1f) { // pushed out again
        r.phase = 1u;
        return Step::On;
    }
    if (!arrived && !stuck) {
        steps(l.how.frame.transform_point({ middle(l, stop), l.y, -0.55f * l.how.depth }));
        if (l.does == Does::Rests || l.does == Does::Shuts) if (l.stop == to || r.waits_s > kLiftStands) { // shut again before they were out
            b.steps_to = l.how.frame.transform_point({ middle(l, l.stop), l.y, -0.5f });
            b.calls = { out.x, out.z };
        }
        return r.waits_s > kNoLift ? fails("it does not go") : Step::On;
    }
    steps(spot(l, stop, middle(l, stop), l.how.stops[stop].out + 1.0f));
    if (q.z < l.how.stops[stop].out + 0.45f) return Step::On;
    b.steps = false;
    army_.nav_node[i] = nav_.find_nearest_node_3d(at.x, at.y, at.z, true);
    army_.wp_count[i] = army_.wp_index[i] = 0u;
    if (stuck) return fails("the elevator does not go");
    r = {};
    return Step::Done;
}

// First past the place they have named, or that way from floor to floor. True: that is behind them
bool WarSimulation::Impl::tc_thinker_comes_by(Thinker& t, const std::string& by, const Vec3& to, float close, float dt, const std::function<bool(uint32_t, float)>& goes) {
    if (by.empty()) return true;
    const MapSpot* const s = t.ride.phase != 0u && t.ride.spot < map_spots_.All().size() ? &map_spots_.All()[t.ride.spot] : (map_words_.Find(by) == MapWords::kNowhere ? tc_thinker_spot(t, by) : nullptr);
    if (s == nullptr || !s->Climbs()) {
        const ThinkerGoal g = tc_thinker_finds(t, by);
        return !g.known || goes(g.node, close);
    }
    // To the floor they want to get to. Are they on it already, then only past the end of it
    const Vec3 at = tc_feet_of(t.who);
    const float half = 0.5f * (s->up[0].at.y + s->up[1].at.y);
    if (t.ride.phase == 0u && (to.y > half) == (at.y > half)) return goes(s->up[at.y > half ? 1u : 0u].node, close);
    std::string why;
    const ThinkerStep step = tc_thinker_rides(t, by, to.y > half ? 1 : -1, dt, why, goes);
    if (step == ThinkerStep::Failed) tc_thinker_hears(t, 0u, "not by " + s->name + " (" + why + "), but on foot");
    return step != ThinkerStep::On;
}

// Whoever stands in the cabin of an elevator and does not ride gets out of there first: no way on foot begins inside
void WarSimulation::Impl::tc_thinker_gets_out(Thinker& t) {
    using Does = LevelMoves::Lift::Does;
    TcSoldier& b = tc_[t.who];
    b.steps = false;
    b.calls = {};
    if (t.ride.phase != 0u && t.ride.tick + 2u >= sim_tick_) return;
    t.ride = {};
    const Vec3 at = tc_feet_of(t.who);
    for (const LevelMoves::Lift& l : level_moves_.Lifts()) {
        const Vec3 q = l.to.transform_point(at);
        const LevelLift::Stop& stop = l.how.stops[l.stop];
        const float mid = 0.5f * (stop.left + stop.right);
        if (l.does == Does::Rides || std::fabs(q.x) > l.how.half_width + 0.1f || q.z < -l.how.depth - 0.1f || q.z > stop.out + 0.3f || std::fabs(q.y - l.y) > 0.6f) continue;
        if (q.z > -0.1f && std::fabs(q.x - mid) > 0.6f * (stop.right - stop.left)) continue; // beside the doorway
        b.steps = true;
        b.steps_to = l.how.frame.transform_point({ mid, l.y, l.does == Does::Open || q.z > -0.1f ? stop.out + 1.0f : -0.5f });
        const Vec3 out = l.how.frame.transform_dir({ 0.0f, 0.0f, 1.0f });
        if (l.does != Does::Open) b.calls = { out.x, out.z };
        return;
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// In words
// ---------------------------------------------------------------------------------------------------------------------

namespace {

const std::string& code_of(const MapWords& words, const RuntimeNavGraph& nav, const MapSpot::End& e) { return words.Code(e.Valid() ? words.At(nav, e.at) : MapWords::kNowhere); }

std::string in_small(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

const char* compass(const Vec2& way) {
    static constexpr const char* kWay[8] = { "N", "NE", "E", "SE", "S", "SW", "W", "NW" };
    return kWay[static_cast<int>(std::floor(std::atan2(way.x, way.y) / kTwoPi * 8.0f + 8.5f)) & 7];
}

} // namespace

// All of them, for the map card
std::string WarSimulation::Impl::tc_spots_card() const {
    using Is = MapSpot::Is;
    if (map_spots_.All().empty()) return {};
    std::string lines[static_cast<size_t>(Is::Count)];
    for (const MapSpot& s : map_spots_.All()) {
        std::string& line = lines[static_cast<size_t>(s.is)];
        line += (line.empty() ? "" : ", ") + s.name + " ";
        if (s.Climbs()) line += code_of(map_words_, nav_, s.up[0]) + "-" + code_of(map_words_, nav_, s.up[1]);
        else line += code_of(map_words_, nav_, s.stand);
        if (s.is == Is::Door) line += std::string(" ") + compass(s.out) + " " + whole(s.size) + "m wide";
        if (s.is == Is::House) line += " " + std::to_string(s.floors.size()) + " floors";
        if (s.burns && s.biggest) line += " big";
    }
    static constexpr const char* kAbout[] = { "", "", "", " (out of the building, which way)", " (HOUSE1F2 is its second floor, at a window with a view of the flag if it has one)", " (burning)", " (whoever stands in the smoke is hard to see)" };
    std::string r = "Landmarks, names to use like those of places (\"go STAIRS1\"). \"ride ELEVATOR up\" goes all the way, \"take B by ESCALATOR1\" too. From-to is below-above.\n";
    for (size_t k = 0u; k < std::size(lines); ++k) if (!lines[k].empty()) r += lines[k] + kAbout[k] + "\n";
    return r;
}

// "the stairs right of flag C (ours), 40 m from it, from the platform up to the hall"
std::string WarSimulation::Impl::tc_spot_says(const Thinker& t, const MapSpot& s) const {
    using Is = MapSpot::Is;
    const std::vector<MapWords::Place>& places = map_words_.Places();
    const auto place_of = [&](const MapSpot::End& e) { return e.Valid() ? map_words_.At(nav_, e.at) : MapWords::kNowhere; };
    const auto kind_of = [&](const MapSpot::End& e) { // "platform", also on the stairs that lead there
        const uint32_t p = place_of(e);
        std::string kind = p < places.size() ? places[p].kind : std::string{};
        if (kind.ends_with(" stairs")) kind.resize(kind.size() - 7u);
        return kind;
    };
    const Vec3 at = s.Climbs() ? (s.up[0].at + s.up[1].at) * 0.5f : s.stand.at;
    std::string r;
    switch (s.is) {
    case Is::Elevator: r = "the elevator"; break;
    case Is::Escalator: r = "the escalator"; break;
    case Is::Stairs: r = "the stairs, stairwell"; break;
    case Is::Door: r = s.size > 9.0f ? "the wide entrance, the way out" : "the door to the outside"; break;
    case Is::House: r = "the building with " + std::to_string(s.floors.size()) + " floors"; break;
    case Is::Wreck: r = std::string(s.what == "train" ? "the wrecked, derailed, burning " : "the wrecked, burning ") + s.what + (s.biggest ? ", a big fire with lots of smoke," : ""); break;
    default: r = std::string(s.biggest ? "the big fire with lots of smoke" : "the fire") + (s.what.empty() ? "" : std::string(" beside the ") + (s.what == "train" ? "derailed " : "") + s.what) + ", burning"; break;
    }
    // Where: by the closest flag, as seen from their own base
    const uint32_t place = place_of(s.Climbs() && s.up[1].Valid() && place_of(s.up[1]) < places.size() && places[place_of(s.up[1])].walk < places[std::min<size_t>(place_of(s.up[0]), places.size() - 1u)].walk ? s.up[1] : s.stand);
    if (place < places.size()) {
        const uint32_t flag = places[place].flag;
        const MapWords::Flag& f = map_words_.Flags()[flag];
        const MapWords::Flag* base = nullptr;
        for (const MapWords::Flag& o : map_words_.Flags()) if (o.base && o.code.starts_with(t.card.team == 2u ? 'R' : 'U')) base = &o;
        const float off = flat_distance(at, f.at);
        std::string side;
        if (base != nullptr && !f.base && off > 12.0f) {
            const float dx = f.at.x - base->at.x, dz = f.at.z - base->at.z, len = std::max(1.0f, std::hypot(dx, dz)), wx = at.x - f.at.x, wz = at.z - f.at.z;
            const float right = (wx * dz - wz * dx) / len, on = (wx * dx + wz * dz) / len;
            if (std::fabs(right) > 9.0f) side = right > 0.0f ? "right of" : "left of";
            if (std::fabs(on) > 12.0f && std::fabs(on) > 0.5f * std::fabs(right)) side += (side.empty() ? "" : " and ") + std::string(on > 0.0f ? "behind" : "in front of");
        }
        const std::string flag_name = tc_thinker_flag(t, flag, true);
        if (off <= 12.0f || side.empty()) r += (f.base ? " in or near " : " at ") + flag_name + (f.base && f.code.starts_with(t.card.team == 2u ? 'R' : 'U') ? ", where our side starts and spawns" : "");
        else r += " " + side + " " + flag_name + ", " + whole(off) + " m from it";
    }
    if (const std::string low = s.Climbs() ? kind_of(s.up[0]) : std::string{}, high = s.Climbs() ? kind_of(s.up[1]) : std::string{}; low != high && !low.empty() && !high.empty()) {
        r += ", from the " + low + " up to the " + high;
    }
    // Which of several, as somebody counts them who comes from their base
    uint32_t count = 0u, before = 0u;
    const MapWords::Flag* own = nullptr;
    for (const MapWords::Flag& o : map_words_.Flags()) if (o.base && o.code.starts_with(t.card.team == 2u ? 'R' : 'U')) own = &o;
    for (const MapSpot& o : map_spots_.All()) if (own != nullptr && o.is == s.is) { ++count; before += flat_distance(o.stand.at, own->at) < flat_distance(s.stand.at, own->at) ? 1u : 0u; }
    if (count > 1u && before == 0u) r += ", the first one from our base";
    float home = 1e9f, away = 1e9f;
    for (const MapWords::Flag& o : map_words_.Flags()) if (o.base) (&o == own ? home : away) = flat_distance(o.at, s.stand.at);
    if (count > 1u && before + 1u == count) r += std::string(", the last one from our base") + (home > away ? ", far at the back" : "");
    return r;
}

// The spots somebody may mean by what they write: of that kind, and those of them that fit what else they say, as long as there are any. "The big fire on the
// derailed train by the flag near our base": there are two burning trains, and small heads mix them up
std::vector<const MapSpot*> WarSimulation::Impl::tc_spots_meant(uint8_t team, const std::string& text) const {
    const uint32_t kinds = SpotsMeant(text);
    std::vector<const MapSpot*> meant;
    for (const MapSpot& s : map_spots_.All()) if ((kinds >> static_cast<uint32_t>(s.is) & 1u) != 0u) meant.push_back(&s);
    const auto only = [&](const std::function<bool(const MapSpot&)>& fits) {
        if (std::any_of(meant.begin(), meant.end(), [&](const MapSpot* s) { return fits(*s); })) meant.erase(std::remove_if(meant.begin(), meant.end(), [&](const MapSpot* s) { return !fits(*s); }), meant.end());
    };
    const auto by_flag = [&](const std::function<bool(uint32_t)>& fits) { // whatever leads from floor to floor has two ends
        only([&](const MapSpot& s) {
            for (const MapSpot::End* const e : { &s.stand, &s.up[0], &s.up[1] }) {
                const uint32_t p = e->Valid() ? map_words_.At(nav_, e->at) : MapWords::kNowhere;
                if (p < map_words_.Places().size() && map_words_.Places()[p].flag < map_words_.Flags().size() && fits(map_words_.Places()[p].flag)) return true;
            }
            return false;
        });
    };
    if (const std::string what = WreckMeant(text); !what.empty() && std::any_of(meant.begin(), meant.end(), [&](const MapSpot* s) { return s->what == what; })) only([&](const MapSpot& s) { return !s.burns || s.what == what; });
    if (const int part = PartMeant(text); part != 0) {
        const char base = (team == 2u) == (part > 0) ? 'R' : 'U';
        by_flag([&](uint32_t flag) { return std::abs(part) == 1 ? map_words_.Flags()[flag].base && map_words_.Flags()[flag].code.starts_with(base) : tc_first_flag(flag, base); });
    }
    if (const std::string at = FlagsAt(text); !at.empty()) by_flag([&](uint32_t flag) { return map_words_.Flags()[flag].code.size() == 1u && at.find(map_words_.Flags()[flag].code) != std::string::npos && !map_words_.Flags()[flag].base; });
    if (BigMeant(text) && std::any_of(meant.begin(), meant.end(), [](const MapSpot* s) { return s->biggest; })) only([](const MapSpot& s) { return !s.burns || s.biggest; });
    return meant;
}

// They mean the elevator, some stairs, a building, a train: which one, and what comes then?
std::vector<ThinkerQuestion> WarSimulation::Impl::tc_thinker_asked_spot(Thinker& t, std::string& state) {
    using Is = MapSpot::Is;
    std::vector<ThinkerQuestion> all{ tc_thinker_asked(t, state) };
    ThinkerQuestion& q = all.front();
    q.options.clear();
    const bool gun = tc_thinker_has_gun(t.who);
    const auto put = [&](const std::string& says, const std::string& order, std::string about) { q.options.push_back({ "say squad \"" + says + "\"; " + order, std::move(about) }); };
    std::vector<const MapSpot*> meant = tc_spots_meant(t.card.team, t.asked.text);
    const auto allowed = [&] { meant.erase(std::remove_if(meant.begin(), meant.end(), [&](const MapSpot* s) { return !tc_thinker_may(t, s->stand.at); }), meant.end()); };
    allowed();
    if (meant.empty()) {
        for (const MapSpot& s : map_spots_.All()) meant.push_back(&s);
        allowed();
    }
    // Too many to choose from: those farthest from a flag go first
    const auto answers = [&] { size_t n = 0u; for (const MapSpot* s : meant) n += s->is == Is::House ? s->floors.size() : (s->is == Is::Elevator ? 2u : 1u); return n; };
    const auto walk = [&](const MapSpot* s) { const uint32_t p = map_words_.At(nav_, s->stand.at); return p < map_words_.Places().size() ? map_words_.Places()[p].walk : 1e9f; };
    while (answers() > kMostSpots) meant.erase(std::max_element(meant.begin(), meant.end(), [&](const MapSpot* a, const MapSpot* b) { return walk(a) < walk(b); }));
    const int way = WayMeant(t.asked.text);
    for (const MapSpot* s : meant) {
        const std::string about = tc_spot_says(t, *s);
        const std::string word = s->is == Is::Wreck ? s->what : (s->is == Is::House ? "building" : in_small(s->name.substr(0u, s->name.find_first_of("0123456789"))));
        const Vec3 feet = tc_feet_of(t.who);
        const bool high = s->Climbs() && std::fabs(feet.y - s->up[1].at.y) < std::fabs(feet.y - s->up[0].at.y); // they are on its upper floor
        const bool up = way != 0 ? way > 0 : s->Climbs() && distance_sq(tc_thinker_spot_at(t, s->name).at, s->up[0].at) < 0.01f; // otherwise: they get to its lower end first
        if (s->Climbs() && way != 0 && up == high && flat_distance(feet, s->up[high ? 1u : 0u].at) < 40.0f) { // "go up the elevator", and there they are
            put(way > 0 ? "Already up here, moving on" : "Already down here, moving on", "go " + s->name, std::string(way > 0 ? "You are upstairs" : "You are downstairs") + " already, so go straight on from " + about);
            continue;
        }
        switch (s->is) {
        case Is::Elevator: {
            put("Taking the elevator", "ride " + s->name + (up ? " up" : " down"), std::string("Ride ") + (up ? "up" : "down") + " in " + about);
            put("Waiting at the elevator", "go " + s->name, "Wait in front of the elevator, without riding it");
            break;
        }
        case Is::Escalator:
        case Is::Stairs: put("Taking the " + word, "ride " + s->name + (way == 0 ? "" : (up ? " up" : " down")), std::string(way == 0 ? "Go by " : (up ? "Go up " : "Go down ")) + about); break;
        case Is::House:
            for (size_t f = 0u; f < s->floors.size(); ++f) {
                put("On my way into the building", "go " + s->name + "F" + std::to_string(f + 1u), "Go into " + about + ", to the " + (f == 0u ? "ground floor" : (f + 1u == s->floors.size() ? "top floor, to a window" : "second floor, to a window")));
            }
            break;
        default: put("On my way to the " + word, "go " + s->name, "Go to " + about); break;
        }
    }
    q.options.push_back({ "say squad \"I don't know that spot\"", "None of these" });
    ThinkerQuestion then;
    then.name = "then";
    then.asks = "Somebody of your side has written to you in the chat: \"" + t.asked.text + "\". You do that first. And when you are there?";
    const bool leads = gun && !FlagsMeant(t.asked.text).empty() && !meant.empty() && std::all_of(meant.begin(), meant.end(), [](const MapSpot* s) { return s->Climbs(); }); // "take the stairs to B"
    if (!leads) then.options.push_back({ "then stay 120s", "Wait there, meet them there, hide there or hold that spot" });
    for (uint32_t f = 0u; gun && f < map_words_.Flags().size(); ++f) {
        const MapWords::Flag& flag = map_words_.Flags()[f];
        const int16_t goal = flag.base ? int16_t{ -1 } : tc_goal_at(map_words_.Find(flag.code));
        if (goal < 0 || tc_goal_state(goal, t.card.team) == GoalState::Gone) continue;
        const bool ours = tc_goal_state(goal, t.card.team) == GoalState::Ours;
        then.options.push_back({ "then " + std::string(ours ? "" : "take " + flag.code + "; then ") + "hold " + flag.code + " 120s", std::string(ours ? "Defend " : "Attack or flank ") + tc_thinker_flag(t, f, true) + " from there" });
    }
    if (gun) then.options.push_back({ "then fight", "Flank or fight the enemies who are around there" });
    else then.options.push_back({ "then stab any", "Stab somebody there from behind" });
    all.push_back(std::move(then));
    t.asked.spots = false;
    t.answers_spot = true;
    return all;
}

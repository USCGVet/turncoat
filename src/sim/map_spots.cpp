#include "map_spots.h"

#include "nav_goal_field.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <numeric>

namespace turncoat::sim {
namespace {

using Is = MapSpot::Is;
using End = MapSpot::End;

constexpr float kDeepIn = 6.0f, kDeepOut = 2.5f;      // m from the open sky, or from any roof: from there on one is inside, or outside, without a doubt
constexpr float kThreshold = 9.0f;                    // m: whatever has a roof and is so close to the inside belongs to it
constexpr uint32_t kStation = 5000u;                  // nodes: a building so large is a place of its own, and its doors matter
constexpr uint32_t kLanding = 1500u;                  // nodes: a way between two flights of stairs, not a hall
constexpr size_t kMostOf[] = { 4u, 8u, 8u, 8u, 8u, 6u, 6u }; // of each kind
constexpr const char* kWords[] = { "ELEVATOR", "ESCALATOR", "STAIRS", "DOOR", "HOUSE", "WRECK", "FIRE" };

float Flat(const Vec3& a, const Vec3& b) { return std::hypot(a.x - b.x, a.z - b.z); }

// Everything there is to ask about the spots of the graph
struct Ground {
    const RuntimeNavGraph& nav;
    uint32_t n = 0u;
    float step = 0.4f;                                // m from one node to the next, about

    explicit Ground(const RuntimeNavGraph& g) : nav(g), n(g.num_nodes()) {
        double sum = 0.0;
        uint32_t count = 0u;
        for (uint32_t u = 0u; u < n && count < 20000u; u += 7u) for (uint32_t e = nav.adj_offsets[u]; e < nav.adj_offsets[u + 1u]; ++e) {
            if (!Plain(e) || nav.adj_neighbors[e] >= n) continue;
            sum += std::sqrt(distance_sq(At(u), At(nav.adj_neighbors[e])));
            ++count;
        }
        if (count > 0u) step = std::max(0.1f, static_cast<float>(sum / count));
    }
    Vec3 At(uint32_t u) const { return { nav.node_x[u], nav.node_y[u], nav.node_z[u] }; }
    bool Plain(uint32_t e) const { return e >= nav.adj_flags.size() || (nav.adj_flags[e] & (NAV_EDGE_VAULT | NAV_EDGE_BREACH)) == 0u; }
    template <class F> void Next(uint32_t u, F&& f) const {
        for (uint32_t e = nav.adj_offsets[u]; e < nav.adj_offsets[u + 1u]; ++e) if (Plain(e) && nav.adj_neighbors[e] < n) f(nav.adj_neighbors[e]);
    }
    // How far (m, about) every spot is on foot from the closest one of `from`
    std::vector<float> From(const std::vector<uint8_t>& from) const {
        std::vector<float> d(n, 1e9f);
        std::vector<uint32_t> q;
        q.reserve(n);
        for (uint32_t u = 0u; u < n; ++u) if (from[u] != 0u) { d[u] = 0.0f; q.push_back(u); }
        for (size_t k = 0u; k < q.size(); ++k) Next(q[k], [&](uint32_t v) {
            if (d[v] < 1e9f) return;
            d[v] = d[q[k]] + step;
            q.push_back(v);
        });
        return d;
    }
    // What hangs together: f(nodes) for every piece of the spots in `of`
    template <class F> void Pieces(const std::vector<uint8_t>& of, F&& f) const {
        std::vector<uint8_t> left = of;
        std::vector<uint32_t> piece;
        for (uint32_t u = 0u; u < n; ++u) {
            if (left[u] == 0u) continue;
            piece.assign(1u, u);
            left[u] = 0u;
            for (size_t k = 0u; k < piece.size(); ++k) Next(piece[k], [&](uint32_t v) { if (left[v] != 0u) { left[v] = 0u; piece.push_back(v); } });
            f(piece);
        }
    }
    End Closest(const Vec3& p, float reach) const {
        const uint32_t u = nav.find_nearest_node_3d(p.x, p.y, p.z, true);
        return u < n && Flat(At(u), p) < reach && std::fabs(nav.node_y[u] - p.y) < 1.5f ? End{ At(u), u } : End{ p, RuntimeNavGraph::kInvalidNode };
    }
};

struct Box {
    Vec3 lo{ 1e9f, 1e9f, 1e9f }, hi{ -1e9f, -1e9f, -1e9f };
    void Add(const Vec3& p) {
        lo = { std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z) };
        hi = { std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z) };
    }
    bool Over(const Box& o, float reach) const { return lo.x < o.hi.x + reach && o.lo.x < hi.x + reach && lo.z < o.hi.z + reach && o.lo.z < hi.z + reach; }
    float Across() const { return std::max(hi.x - lo.x, hi.z - lo.z); }
};

// Which of them belong together, by a rule for two of them
template <class F> std::vector<std::vector<size_t>> Together(size_t count, F&& do_two) {
    std::vector<std::vector<size_t>> out;
    std::vector<uint8_t> done(count, 0u);
    for (size_t a = 0u; a < count; ++a) {
        if (done[a] != 0u) continue;
        std::vector<size_t> all{ a };
        done[a] = 1u;
        for (size_t k = 0u; k < all.size(); ++k) for (size_t b = 0u; b < count; ++b) if (done[b] == 0u && do_two(all[k], b)) { done[b] = 1u; all.push_back(b); }
        out.push_back(std::move(all));
    }
    return out;
}

// ---------------------------------------------------------------------------------------------------------------------

struct Flight { uint32_t low = 0u, high = 0u; Box box; std::vector<uint32_t> nodes; };

// Is there a passage from the upper end of this flight to one that goes on from there? Such are the stairs with a turn half way up
bool GoesOn(const Ground& g, const Flight& a, const Flight& b) {
    const float y = g.nav.node_y[a.high];
    if (std::fabs(g.nav.node_y[b.low] - y) > 1.3f) return false;
    if (Flat(g.At(a.high), g.At(b.low)) < 8.0f || a.box.Over(b.box, 1.5f)) return true;
    if (Flat(g.At(a.high), g.At(b.low)) > 40.0f) return false;
    std::vector<uint32_t> q{ a.high };
    std::vector<uint32_t> been{ a.high };
    const auto seen = [&](uint32_t v) { // a sorted list: there are few of them
        const auto it = std::lower_bound(been.begin(), been.end(), v);
        if (it != been.end() && *it == v) return true;
        been.insert(it, v);
        return false;
    };
    bool there = false;
    for (size_t k = 0u; k < q.size() && q.size() < kLanding; ++k) g.Next(q[k], [&](uint32_t v) {
        if (std::fabs(g.nav.node_y[v] - y) > 0.8f || seen(v)) return;
        there = there || v == b.low;
        q.push_back(v);
    });
    return there && q.size() < kLanding;
}

std::string Lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
bool Has(const std::string& s, std::initializer_list<const char*> words) { return std::any_of(words.begin(), words.end(), [&](const char* w) { return s.find(w) != std::string::npos; }); }

} // namespace

std::vector<LevelWreck> WrecksOf(const LoadedLevel& level) {
    std::vector<LevelWreck> out;
    if (level.hurts.empty() && level.smokes.empty()) return out;
    const auto burns_there = [&](const Vec3& p) {
        for (const LevelSmoke& s : level.smokes) if (Flat(s.pos, p) < 12.0f && std::fabs(s.pos.y - p.y) < 5.0f) return true;
        for (const LevelHurt& h : level.hurts) if (!h.area.outline.empty() && std::hypot(h.area.outline[0].x - p.x, h.area.outline[0].y - p.z) < 12.0f && std::fabs(h.area.y0 - p.y) < 5.0f) return true;
        return false;
    };
    for (const StaticPlacement& p : level.static_placements) {
        const size_t dir = p.template_name.rfind('/');
        const std::string name = Lower(p.template_name.substr(dir == std::string::npos ? 0u : dir + 1u));
        std::string what;
        bool ruined = false;
        for (size_t from = 0u; from < name.size();) { // "subwaytrain_01_ruin_mesh"
            const size_t end = std::min(name.find_first_of("_0123456789 ", from), name.size());
            const std::string w = name.substr(from, end - from);
            from = end + 1u;
            if (w.empty()) continue;
            if (what.empty()) {
                if (w.ends_with("train") || w.ends_with("wagon") || w == "tram") what = "train";
                else if (w.ends_with("bus")) what = "bus";
                else if (w.ends_with("truck") || w == "van" || w.ends_with("launcher")) what = "truck";
                else if (w.ends_with("car") || w == "taxi" || w == "sedan" || w == "suv") what = "car";
                else if (w.ends_with("tank") || w == "abrams" || w == "bmp" || w == "btr" || w == "lav" || w == "amtrac" || w == "aav") what = "tank";
                else if (w.starts_with("heli") || w.ends_with("copter")) what = "helicopter";
                else if (w.ends_with("plane") || w == "jet") what = "plane";
            }
            ruined = ruined || Has(w, { "ruin", "wreck", "burn", "destr", "damaged" });
        }
        if ((what.empty() && !Has(name, { "wreck" })) || Has(name, { "door", "lamp", "light", "seat", "window", "glass", "rail", "track" }) || !burns_there(p.pos)) continue;
        out.push_back({ p.pos, what.empty() ? "wreck" : what, ruined });
    }
    return out;
}

void MapSpots::Build(const RuntimeNavGraph& nav, const MapWords& words, const Level& level, const Sees& sees) {
    Clear();
    if (nav.num_nodes() == 0u || !words.Built()) return;
    const Ground g(nav);
    const uint32_t n = g.n;
    const auto walk = [&](const End& e) { // m on foot to the closest flag
        const uint32_t place = e.Valid() ? words.At(nav, e.at) : MapWords::kNowhere;
        return place < words.Places().size() ? words.Places()[place].walk : 1e9f;
    };
    std::vector<MapSpot> found;

    // The elevators: two side by side are one to people
    const auto lift_front = [&](size_t k, int stop) {
        const LevelLift& how = level.lifts[k].how;
        const LevelLift::Stop& s = how.stops[stop];
        return g.Closest(how.frame.transform_point({ 0.5f * (s.left + s.right), stop == 0 ? 0.0f : how.rise, s.out + 0.75f }), 2.5f);
    };
    for (const std::vector<size_t>& row : Together(level.lifts.size(), [&](size_t a, size_t b) { return Flat(level.lifts[a].how.frame.transform_point({}), level.lifts[b].how.frame.transform_point({})) < 12.0f; })) {
        MapSpot s;
        s.is = Is::Elevator;
        const End low = lift_front(row[0], 0), high = lift_front(row[0], 1);
        if (!low.Valid() || !high.Valid()) continue;
        s.up = { low, high };
        s.down = { high, low };
        s.stand = low;
        for (const size_t k : row) s.lifts.push_back(static_cast<uint32_t>(k));
        found.push_back(std::move(s));
    }

    // The escalators: those next to each other are one, with a way up and a way down
    const auto belt_end = [&](size_t k, bool high) {
        const LevelBelt& how = level.belts[k].how;
        return g.Closest(how.frame.transform_point({ 0.0f, high ? how.high : how.low, high ? how.head + 0.8f : how.foot - 0.8f }), 2.5f);
    };
    for (const std::vector<size_t>& row : Together(level.belts.size(), [&](size_t a, size_t b) { const Vec3 p = level.belts[a].how.frame.transform_point({}), q = level.belts[b].how.frame.transform_point({}); return Flat(p, q) < 9.0f && std::fabs(p.y - q.y) < 1.5f; })) {
        MapSpot s;
        s.is = Is::Escalator;
        for (const bool falls : { false, true }) for (const size_t k : row) {
            if (level.belts[k].how.down != falls) continue;
            const End low = belt_end(k, false), high = belt_end(k, true);
            if (low.Valid() && high.Valid() && !(falls ? s.down : s.up)[0].Valid()) (falls ? s.down : s.up) = falls ? std::array<End, 2>{ high, low } : std::array<End, 2>{ low, high };
        }
        if (!s.up[0].Valid() && !s.down[0].Valid()) continue;
        if (!s.up[0].Valid()) s.up = { s.down[1], s.down[0] };   // all of them run the same way: against it, on foot
        if (!s.down[0].Valid()) s.down = { s.up[1], s.up[0] };
        s.stand = s.up[0];
        found.push_back(std::move(s));
    }

    // What has a roof, and what is really inside
    std::vector<uint8_t> sky(n, 0u), steep(n, 0u), deep(n, 0u), open(n, 0u), inside(n, 0u);
    for (uint32_t u = 0u; u < n; ++u) {
        const Vec3 p = g.At(u) + Vec3{ 0.0f, 1.0f, 0.0f };
        sky[u] = sees(p, p + Vec3{ 0.0f, 60.0f, 0.0f }) ? 1u : 0u;
        steep[u] = NavGoalFields::OnStairs(nav, u) ? 1u : 0u;
    }
    {
        const std::vector<float> to_sky = g.From(sky);
        for (uint32_t u = 0u; u < n; ++u) deep[u] = to_sky[u] > kDeepIn ? 1u : 0u;
        const std::vector<float> to_deep = g.From(deep);
        for (uint32_t u = 0u; u < n; ++u) inside[u] = sky[u] == 0u && to_deep[u] <= kThreshold ? 1u : 0u;
    }

    // Houses: two floors and more over each other. And the doors of whatever is larger than a house
    struct House { MapSpot spot; std::vector<uint32_t> nodes; std::vector<float> floors; };
    std::vector<House> houses;
    std::vector<std::vector<uint32_t>> stations;
    std::vector<uint8_t> in_house(n, 0u);
    g.Pieces(inside, [&](const std::vector<uint32_t>& piece) {
        if (piece.size() < 250u) return;
        Box box;
        for (const uint32_t u : piece) box.Add(g.At(u));
        if (piece.size() >= kStation) stations.push_back(piece);
        if (box.Across() > 50.0f || box.hi.y - box.lo.y < 2.4f) return;
        std::vector<uint32_t> level_at(static_cast<size_t>((box.hi.y - box.lo.y) * 2.0f) + 2u, 0u);
        for (const uint32_t u : piece) if (steep[u] == 0u) ++level_at[static_cast<size_t>((nav.node_y[u] - box.lo.y) * 2.0f)];
        House h;
        while (h.floors.size() < 12u) {
            size_t most = 0u;
            for (size_t k = 0u; k + 1u < level_at.size(); ++k) if (level_at[k] + level_at[k + 1u] > level_at[most] + level_at[most + 1u]) most = k;
            const uint32_t count = level_at[most] + level_at[most + 1u];
            if (count < std::max<size_t>(40u, piece.size() / 20u)) break;
            h.floors.push_back(box.lo.y + 0.5f * static_cast<float>(most + 1u));
            for (size_t k = most >= 4u ? most - 4u : 0u; k < std::min(level_at.size(), most + 6u); ++k) level_at[k] = 0u;
        }
        if (h.floors.size() < 2u) return;
        std::sort(h.floors.begin(), h.floors.end());
        h.nodes = piece;
        h.spot.is = Is::House;
        for (const uint32_t u : piece) in_house[u] = 1u;
        const Vec3 mid = (box.lo + box.hi) * 0.5f;
        h.spot.stand = { mid, piece[0] };
        for (const uint32_t u : piece) if (std::fabs(nav.node_y[u] - h.floors[0]) < 0.8f && (std::fabs(nav.node_y[h.spot.stand.node] - h.floors[0]) > 0.8f || Flat(g.At(u), mid) < Flat(g.At(h.spot.stand.node), mid))) h.spot.stand.node = u;
        h.spot.stand.at = g.At(h.spot.stand.node);
        houses.push_back(std::move(h));
    });
    std::sort(houses.begin(), houses.end(), [&](const House& a, const House& b) { return walk(a.spot.stand) < walk(b.spot.stand); });
    if (houses.size() > kMostOf[static_cast<size_t>(Is::House)]) houses.resize(kMostOf[static_cast<size_t>(Is::House)]);
    for (House& h : houses) {
        const Vec3 mid = h.spot.stand.at;
        const MapWords::Flag* flag = nullptr; // the one they are fought over from there
        for (const MapWords::Flag& f : words.Flags()) if (flag == nullptr || (f.base == flag->base ? Flat(f.at, mid) < Flat(flag->at, mid) : flag->base)) flag = &f;
        for (const float y : h.floors) {
            End best, blind; // whoever sees the flag comes before all who do not
            float least = 1e9f, nearest = 1e9f;
            for (const uint32_t u : h.nodes) {
                if (steep[u] != 0u || std::fabs(nav.node_y[u] - y) > 0.8f) continue;
                const Vec3 p = g.At(u);
                const float d = Flat(p, flag->at);
                if (d < least && sees(p + Vec3{ 0.0f, 1.55f, 0.0f }, flag->at + Vec3{ 0.0f, 1.4f, 0.0f })) { least = d; best = { p, u }; }
                else if (d < nearest) { nearest = d; blind = { p, u }; }
            }
            if (!best.Valid()) best = blind;
            if (best.Valid()) h.spot.floors.push_back(best);
        }
        found.push_back(std::move(h.spot));
    }

    {
        std::vector<uint8_t> roof(n, 0u);
        for (uint32_t u = 0u; u < n; ++u) roof[u] = sky[u] == 0u ? 1u : 0u;
        const std::vector<float> to_roof = g.From(roof);
        for (uint32_t u = 0u; u < n; ++u) open[u] = to_roof[u] > kDeepOut ? 1u : 0u;
        const std::vector<float> to_open = g.From(open);
        for (const std::vector<uint32_t>& piece : stations) {
            struct Gap { Vec3 mid{}; float wide = 0.0f; Vec2 out{}; std::vector<uint32_t> nodes; };
            std::vector<uint32_t> edge;
            for (const uint32_t u : piece) {
                bool leads_out = false;
                if (to_open[u] <= 6.0f) g.Next(u, [&](uint32_t v) { leads_out = leads_out || inside[v] == 0u; });
                if (leads_out) edge.push_back(u);
            }
            std::vector<Gap> gaps;
            for (const std::vector<size_t>& row : Together(edge.size(), [&](size_t a, size_t b) { return distance_sq(g.At(edge[a]), g.At(edge[b])) < 1.6f * 1.6f; })) {
                Gap gap;
                Box box;
                for (const size_t k : row) {
                    box.Add(g.At(edge[k]));
                    gap.nodes.push_back(edge[k]);
                    g.Next(edge[k], [&](uint32_t v) { if (inside[v] == 0u) { gap.out.x += nav.node_x[v] - nav.node_x[edge[k]]; gap.out.y += nav.node_z[v] - nav.node_z[edge[k]]; } });
                }
                gap.mid = (box.lo + box.hi) * 0.5f;
                gap.wide = std::hypot(box.hi.x - box.lo.x, box.hi.z - box.lo.z);
                if (gap.wide >= 0.8f) gaps.push_back(std::move(gap));
            }
            for (const std::vector<size_t>& row : Together(gaps.size(), [&](size_t a, size_t b) { return Flat(gaps[a].mid, gaps[b].mid) < 9.0f + 0.5f * (gaps[a].wide + gaps[b].wide); })) {
                MapSpot s;
                s.is = Is::Door;
                size_t widest = row[0];
                for (const size_t k : row) {
                    if (gaps[k].wide > gaps[widest].wide) widest = k;
                    s.size += gaps[k].wide;
                    s.out.x += gaps[k].out.x;
                    s.out.y += gaps[k].out.y;
                }
                for (const uint32_t u : gaps[widest].nodes) if (!s.stand.Valid() || Flat(g.At(u), gaps[widest].mid) < Flat(s.stand.at, gaps[widest].mid)) s.stand = { g.At(u), u };
                const float len = std::hypot(s.out.x, s.out.y);
                if (len > 0.0f) { s.out.x /= len; s.out.y /= len; }
                found.push_back(std::move(s));
            }
        }
    }

    // Stairs. Those in a house belong to it, and the strip between two escalators is not one
    std::vector<Flight> flights;
    g.Pieces(steep, [&](const std::vector<uint32_t>& piece) {
        if (piece.size() < 20u || piece.size() > kLanding) return;
        Flight f;
        f.low = f.high = piece[0];
        size_t outside = 0u, housed = 0u;
        for (const uint32_t u : piece) {
            f.box.Add(g.At(u));
            if (nav.node_y[u] < nav.node_y[f.low]) f.low = u;
            if (nav.node_y[u] > nav.node_y[f.high]) f.high = u;
            outside += sky[u];
            housed += in_house[u];
        }
        const float rise = nav.node_y[f.high] - nav.node_y[f.low];
        if (rise < 2.2f || rise < 0.33f * Flat(g.At(f.low), g.At(f.high)) || 2u * outside > piece.size() || 2u * housed > piece.size()) return;
        for (const LevelMoves::Belt& b : level.belts) {
            Box box;
            box.Add(b.box.min_pt);
            box.Add(b.box.max_pt);
            if (box.Over(f.box, 1.0f) && box.lo.y < f.box.hi.y && f.box.lo.y < box.hi.y) return;
        }
        f.nodes = piece;
        flights.push_back(std::move(f));
    });
    for (const std::vector<size_t>& row : Together(flights.size(), [&](size_t a, size_t b) { return GoesOn(g, flights[a], flights[b]) || GoesOn(g, flights[b], flights[a]); })) {
        uint32_t low = flights[row[0]].low, high = flights[row[0]].high;
        for (const size_t k : row) {
            if (nav.node_y[flights[k].low] < nav.node_y[low]) low = flights[k].low;
            if (nav.node_y[flights[k].high] > nav.node_y[high]) high = flights[k].high;
        }
        MapSpot s;
        s.is = Is::Stairs;
        s.up = { End{ g.At(low), low }, End{ g.At(high), high } };
        s.down = { s.up[1], s.up[0] };
        s.stand = s.up[0];
        found.push_back(std::move(s));
    }

    // Fires, and what burns there
    struct Flames { Vec3 at{}; float reach = 0.0f; };
    std::vector<Flames> flames;
    for (const LevelSmoke& s : level.smokes) flames.push_back({ s.pos, s.radius });
    for (const LevelHurt& h : level.hurts) {
        if ((h.modes & level.mode) == 0u || h.area.outline.empty()) continue;
        Vec3 mid{ 0.0f, h.area.y0, 0.0f };
        for (const Vec2& p : h.area.outline) { mid.x += p.x / static_cast<float>(h.area.outline.size()); mid.z += p.y / static_cast<float>(h.area.outline.size()); }
        if (std::none_of(flames.begin(), flames.end(), [&](const Flames& f) { return Flat(f.at, mid) < 5.0f && std::fabs(f.at.y - mid.y) < 3.0f; })) flames.push_back({ mid, 1.5f });
    }
    const auto wreck_of = [&](const Flames& f, bool ruined) {
        const LevelWreck* w = nullptr;
        for (const LevelWreck& o : level.wrecks) {
            const float d = Flat(o.at, f.at);
            if (std::fabs(o.at.y - f.at.y) < 4.0f && (ruined ? (o.ruined ? d < 9.5f : d < 3.5f) : d < 9.5f) && (w == nullptr || d < Flat(w->at, f.at))) w = &o;
        }
        return w;
    };
    for (const std::vector<size_t>& row : Together(flames.size(), [&](size_t a, size_t b) {
             const LevelWreck *const v = wreck_of(flames[a], true), *const w = wreck_of(flames[b], true);
             return (v != nullptr && v == w) || (Flat(flames[a].at, flames[b].at) < 8.0f && std::fabs(flames[a].at.y - flames[b].at.y) < 3.0f);
         })) {
        MapSpot s;
        const Flames* big = &flames[row[0]];
        const LevelWreck *wreck = nullptr, *beside = nullptr;
        for (const size_t k : row) {
            if (flames[k].reach > big->reach) big = &flames[k];
            if (wreck == nullptr) wreck = wreck_of(flames[k], true);
            if (beside == nullptr) beside = wreck_of(flames[k], false);
        }
        s.is = wreck != nullptr ? Is::Wreck : Is::Fire;
        s.what = wreck != nullptr ? wreck->what : (beside != nullptr ? beside->what : "");
        s.burns = true;
        s.size = big->reach;
        // As close as one can stand without catching fire, best in the smoke: whoever is in there is hard to see
        float least = 1e9f;
        for (uint32_t u = 0u; u < n; ++u) {
            const Vec3 p = g.At(u);
            const float d = Flat(p, big->at);
            if (d > 9.0f || std::fabs(p.y - big->at.y) > 2.5f || nav.component_id[u] != nav.main_component_id) continue;
            const float worth = d + (d < big->reach - 0.8f ? 0.0f : 4.0f);
            if (worth >= least || std::any_of(level.hurts.begin(), level.hurts.end(), [&](const LevelHurt& h) {
                    if ((h.modes & level.mode) == 0u || h.area.outline.empty()) return false;
                    if (h.area.Holds(p, 1.8f)) return true;
                    for (size_t k = 0u, j = h.area.outline.size() - 1u; k < h.area.outline.size(); j = k++) { // m to its edge
                        const Vec2 &a = h.area.outline[j], &b = h.area.outline[k];
                        const float len = (b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y), along = len > 0.0f ? saturate(((p.x - a.x) * (b.x - a.x) + (p.z - a.y) * (b.y - a.y)) / len) : 0.0f;
                        if (std::hypot(a.x + along * (b.x - a.x) - p.x, a.y + along * (b.y - a.y) - p.z) < 1.3f) return true;
                    }
                    return false;
                })) continue;
            least = worth;
            s.stand = { p, u };
        }
        if (s.stand.Valid()) found.push_back(std::move(s));
    }

    // The closest to the flags of each kind, and their names. They are counted from the base of the US on
    for (size_t kind = 0u; kind < static_cast<size_t>(Is::Count); ++kind) {
        std::vector<std::pair<float, size_t>> of;
        for (size_t k = 0u; k < found.size(); ++k) if (static_cast<size_t>(found[k].is) == kind) of.push_back({ std::min(walk(found[k].stand), found[k].Climbs() ? walk(found[k].up[1]) : 1e9f), k });
        std::sort(of.begin(), of.end());
        for (size_t k = 0u; k < std::min(of.size(), kMostOf[kind]); ++k) if (of[k].first < 1e8f) all_.push_back(std::move(found[of[k].second]));
    }
    Vec3 from = words.Flags().front().at;
    for (const MapWords::Flag& f : words.Flags()) if (f.code == "U") from = f.at;
    std::stable_sort(all_.begin(), all_.end(), [&](const MapSpot& a, const MapSpot& b) { return a.is != b.is ? a.is < b.is : distance_sq(a.stand.at, from) < distance_sq(b.stand.at, from); });
    std::map<std::string, uint32_t> count, no;
    const auto word = [](const MapSpot& s) {
        std::string w = s.is == Is::Wreck ? s.what : kWords[static_cast<size_t>(s.is)];
        for (char& c : w) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        return w;
    };
    for (const MapSpot& s : all_) ++count[word(s)];
    std::map<uint32_t, MapSpot*> biggest;
    for (MapSpot& s : all_) {
        const std::string w = word(s);
        s.name = count[w] > 1u ? w + std::to_string(++no[w]) : w;
        if (!s.burns) continue;
        const uint32_t place = words.At(nav, s.stand.at), flag = place < words.Places().size() ? words.Places()[place].flag : UINT32_MAX;
        MapSpot*& most = biggest[flag];
        if (most == nullptr || s.size > most->size) most = &s;
    }
    for (const auto& [flag, s] : biggest) s->biggest = true;
    for (MapSpot& s : all_) { // "the big fire by the train": its wagons are longer than a fire is wide
        float most = 22.0f;
        if (s.is == Is::Fire && s.biggest && s.what.empty()) for (const MapSpot& w : all_) if (w.is == Is::Wreck && std::fabs(w.stand.at.y - s.stand.at.y) < 4.0f && Flat(w.stand.at, s.stand.at) < most) { most = Flat(w.stand.at, s.stand.at); s.what = w.what; }
    }
}

void MapSpots::Refit(const RuntimeNavGraph& nav) {
    const auto again = [&](End& e) {
        if (!e.Valid()) return;
        const uint32_t u = nav.find_nearest_node_3d(e.at.x, e.at.y, e.at.z, true);
        if (u < nav.num_nodes()) e.node = u;
    };
    for (MapSpot& s : all_) {
        again(s.stand);
        for (int k = 0; k < 2; ++k) { again(s.up[k]); again(s.down[k]); }
        for (End& e : s.floors) again(e);
    }
}

const MapSpot* MapSpots::Find(const std::string& name, const std::function<float(const MapSpot&)>& far) const {
    std::string word = name;
    size_t digits = word.size();
    while (digits > 0u && word[digits - 1u] >= '0' && word[digits - 1u] <= '9') --digits;
    const std::string number = word.substr(digits);
    word.resize(digits);
    // What else people call them
    static constexpr std::pair<const char*, const char*> kAlso[] = {
        { "LIFT", "ELEVATOR" }, { "ELEVATORS", "ELEVATOR" }, { "LIFTS", "ELEVATOR" }, { "ESCALATORS", "ESCALATOR" }, { "STAIR", "STAIRS" }, { "STAIRWELL", "STAIRS" }, { "STAIRCASE", "STAIRS" },
        { "DOORS", "DOOR" }, { "EXIT", "DOOR" }, { "ENTRANCE", "DOOR" }, { "BUILDING", "HOUSE" }, { "FIRES", "FIRE" }, { "SUBWAY", "TRAIN" }, { "WAGON", "TRAIN" } };
    for (const auto& [a, b] : kAlso) if (word == a) word = b;
    const MapSpot* pick = nullptr;
    float least = 1e30f;
    for (const MapSpot& s : all_) {
        if (!number.empty()) {
            if (s.name == word + number) return &s;
            continue;
        }
        const bool same = s.name == word || (s.name.size() > word.size() && s.name.starts_with(word) && std::isdigit(static_cast<unsigned char>(s.name[word.size()])) != 0) || (word == "WRECK" && s.is == Is::Wreck);
        if (!same) continue;
        const float d = far(s);
        if (pick == nullptr || d < least) { pick = &s; least = d; }
    }
    if (pick == nullptr && number == "1") return Find(word, far); // there is only one, and it has no number
    return pick;
}

} // namespace turncoat::sim

#include "map_words.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <numeric>
#include <queue>

namespace turncoat::sim {
namespace {

constexpr float kFar = 1e8f;
constexpr float kDetour = 1.35f, kDetourM = 25.0f;                  // a spot matters if the way over it from one flag to another is not longer than that
constexpr float kAround = 45.0f;                                    // m, or if it is so close to one

std::string Rounded(float v) { return std::to_string(static_cast<int>(v + 0.5f)); }

} // namespace

void MapWords::Build(const RuntimeNavGraph& nav, const NavGoalFields& fields, std::vector<Flag> flags,
                     const std::function<std::string(const Vec3&)>& area, const std::function<bool(const Vec3&)>& under_sky) {
    Clear();
    flags_ = std::move(flags);
    const RuntimeNavGraph& g = nav.flow_graph();
    const bool coarse = nav.has_macro_graph();
    const uint32_t n = g.num_nodes();
    if (n == 0u || flags_.empty()) return;
    const auto fine = [&](uint32_t u) { return coarse ? nav.to_fine_node(u) : u; };
    const auto point = [&](uint32_t u) { return Vec3{ g.node_x[u], g.node_y[u], g.node_z[u] }; };
    const auto apart = [&](uint32_t u, uint32_t v) { return std::hypot(std::hypot(g.node_x[u] - g.node_x[v], g.node_z[u] - g.node_z[v]), 1.5f * (g.node_y[u] - g.node_y[v])); };

    // How far every spot is from every flag, on foot
    using Item = std::pair<float, uint32_t>;
    std::vector<std::vector<float>> to(flags_.size(), std::vector<float>(n, kFar));
    std::vector<uint32_t> seat(flags_.size(), UINT32_MAX);
    for (size_t f = 0u; f < flags_.size(); ++f) {
        const uint32_t u = coarse ? nav.to_macro_node(flags_[f].node) : flags_[f].node;
        if (u >= n) continue;
        seat[f] = u;
        std::priority_queue<Item, std::vector<Item>, std::greater<Item>> q;
        to[f][u] = 0.0f;
        q.push({ 0.0f, u });
        while (!q.empty()) {
            const auto [d, at] = q.top();
            q.pop();
            if (d > to[f][at]) continue;
            for (uint32_t e = g.adj_offsets[at]; e < g.adj_offsets[at + 1u]; ++e) {
                const uint32_t v = g.adj_neighbors[e];
                if (v >= n || (e < g.adj_flags.size() && (g.adj_flags[e] & NAV_EDGE_BREACH) != 0u)) continue;
                const float len = d + apart(at, v);
                if (len >= to[f][v]) continue;
                to[f][v] = len;
                q.push({ len, v });
            }
        }
    }
    // The spots that matter: around a flag, or on some way from one to the next. For every flag the next ones are those nothing lies in between of
    std::vector<uint8_t> matters(n, 0u);
    for (size_t a = 0u; a < flags_.size(); ++a) {
        if (seat[a] == UINT32_MAX) continue;
        for (uint32_t u = 0u; u < n; ++u) if (to[a][u] < kAround) matters[u] = 1u;
        for (size_t b = a + 1u; b < flags_.size(); ++b) {
            if (seat[b] == UINT32_MAX || to[a][seat[b]] >= kFar) continue;
            const float direct = to[a][seat[b]];
            bool between = false;
            for (size_t c = 0u; c < flags_.size() && !between; ++c) between = c != a && c != b && seat[c] != UINT32_MAX && to[a][seat[c]] + to[b][seat[c]] < 1.08f * direct;
            if (between) continue;
            for (uint32_t u = 0u; u < n; ++u) if (to[a][u] + to[b][u] < kDetour * direct + kDetourM) matters[u] = 1u;
        }
    }

    // The flags themselves are places, and then always the spot that is farthest from all of them
    std::vector<float> best(n, kFar);
    of_.assign(n, kNowhere);
    std::vector<uint32_t> middle;
    const auto spread = [&](uint32_t from) {
        const uint32_t id = static_cast<uint32_t>(middle.size());
        if (best[from] <= 0.0f) return;
        middle.push_back(from);
        std::priority_queue<Item, std::vector<Item>, std::greater<Item>> q;
        best[from] = 0.0f;
        of_[from] = id;
        q.push({ 0.0f, from });
        while (!q.empty()) {
            const auto [d, u] = q.top();
            q.pop();
            if (d > best[u] || of_[u] != id) continue;
            for (uint32_t e = g.adj_offsets[u]; e < g.adj_offsets[u + 1u]; ++e) {
                const uint32_t v = g.adj_neighbors[e];
                if (v >= n || matters[v] == 0u) continue;
                const float len = d + apart(u, v);
                if (len >= best[v]) continue;
                best[v] = len;
                of_[v] = id;
                q.push({ len, v });
            }
        }
    };
    std::vector<uint32_t> flag_of_place;
    for (size_t f = 0u; f < flags_.size(); ++f) {
        if (seat[f] == UINT32_MAX) continue;
        const size_t before = middle.size();
        spread(seat[f]);
        if (middle.size() > before) flag_of_place.push_back(static_cast<uint32_t>(f));
    }
    const size_t own = middle.size();
    while (middle.size() < kMost) {
        uint32_t remote = UINT32_MAX;
        float d = kSize;
        for (uint32_t u = 0u; u < n; ++u) if (matters[u] != 0u && best[u] < kFar && best[u] > d) { d = best[u]; remote = u; }
        if (remote == UINT32_MAX) break;
        spread(remote);
    }

    struct Sum { double x = 0.0, y = 0.0, z = 0.0; float low = 1e9f, high = -1e9f; uint32_t nodes = 0u, shut = 0u, sky = 0u; std::map<uint32_t, float> next; };
    std::vector<Sum> sum(middle.size());
    for (uint32_t u = 0u; u < n; ++u) {
        if (of_[u] == kNowhere) continue;
        Sum& s = sum[of_[u]];
        const Vec3 p = point(u);
        ++s.nodes;
        s.x += p.x;
        s.y += p.y;
        s.z += p.z;
        s.low = std::min(s.low, p.y);
        s.high = std::max(s.high, p.y);
        if (const uint32_t at = fine(u); at < nav.node_shut_in.size() && nav.node_shut_in[at] != 0u) ++s.shut;
        if (under_sky(p + Vec3{ 0.0f, 1.0f, 0.0f })) ++s.sky;
        for (uint32_t e = g.adj_offsets[u]; e < g.adj_offsets[u + 1u]; ++e) {
            const uint32_t v = g.adj_neighbors[e];
            if (v >= n || of_[v] == kNowhere || of_[v] == of_[u] || (e < g.adj_flags.size() && (g.adj_flags[e] & NAV_EDGE_BREACH) != 0u)) continue;
            const float len = best[u] + apart(u, v) + best[v]; // from middle to middle
            const auto [at, fresh] = s.next.try_emplace(of_[v], len);
            if (!fresh) at->second = std::min(at->second, len);
        }
    }
    places_.resize(middle.size());
    for (size_t k = 0u; k < middle.size(); ++k) {
        Place& p = places_[k];
        const Sum& s = sum[k];
        const double c = std::max(1u, s.nodes);
        p.node = fine(middle[k]);
        p.at = k < own ? point(middle[k]) : Vec3{ static_cast<float>(s.x / c), static_cast<float>(s.y / c), static_cast<float>(s.z / c) };
        if (k >= own) { // the spot in the middle of it all, not at its edge
            float least = 1e9f;
            for (uint32_t u = 0u; u < n; ++u) {
                if (of_[u] != k) continue;
                const Vec3 q = point(u);
                if (const float d = std::hypot(q.x - p.at.x, q.z - p.at.z) + 2.0f * std::fabs(q.y - p.at.y); d < least) { least = d; p.node = fine(u); }
            }
        }
        p.walk = kFar;
        const uint32_t from = coarse ? nav.to_macro_node(p.node) : p.node;
        for (size_t f = 0u; f < flags_.size(); ++f) if (from < n && to[f][from] < p.walk) { p.walk = to[f][from]; p.flag = static_cast<uint32_t>(f); }
        if (k < own) p.flag = flag_of_place[k];
        // Where exactly the exact fields know better
        if (const int32_t exact = fields.Valid() ? fields.Find(flags_[p.flag].node) : -1; exact >= 0 && k >= own) if (const float d = fields.Dist(exact, 0u, p.node); d < kFar) p.walk = d;
        const std::string name = area(p.at);
        const float climbs = s.high - s.low;
        // A street has more spots in the houses beside it than on it, so its middle counts more
        if (2u * s.sky > s.nodes || (4u * s.sky > s.nodes && under_sky(p.at + Vec3{ 0.0f, 1.0f, 0.0f }))) p.kind = climbs > 6.0f ? "slope" : "outside";
        else if (climbs > 2.6f) p.kind = name.empty() ? "stairs" : name + " stairs";
        else p.kind = !name.empty() ? name : (2u * s.shut > s.nodes ? "rooms" : "hall");
    }
    for (size_t k = 0u; k < middle.size(); ++k) {
        for (const auto& [v, m] : sum[k].next) places_[k].next.push_back({ v, m, sum[v].next.find(static_cast<uint32_t>(k)) == sum[v].next.end() });
        std::sort(places_[k].next.begin(), places_[k].next.end(), [](const Place::Way& a, const Place::Way& b) { return a.m < b.m; });
    }
    for (size_t f = 0u; f < flags_.size(); ++f) {
        std::vector<uint32_t> mine;
        for (uint32_t k = static_cast<uint32_t>(own); k < places_.size(); ++k) if (places_[k].flag == f) mine.push_back(k);
        std::sort(mine.begin(), mine.end(), [&](uint32_t a, uint32_t b) { return places_[a].walk < places_[b].walk; });
        for (size_t m = 0u; m < mine.size(); ++m) places_[mine[m]].code = flags_[f].code + std::to_string(m + 1u);
    }
    for (size_t k = 0u; k < own; ++k) places_[k].code = flags_[flag_of_place[k]].code;
    // Whatever lies farther out belongs to the closest of them: somebody may stand there
    for (uint32_t u = 0u; u < n; ++u) if (of_[u] == kNowhere) best[u] = kFar;
    Reach(g, best);
}

// Every node belongs to the place that is closest by the way there. `best`: how far those are that belong to one already
void MapWords::Reach(const RuntimeNavGraph& g, std::vector<float>& best) {
    using Item = std::pair<float, uint32_t>;
    std::priority_queue<Item, std::vector<Item>, std::greater<Item>> q;
    const uint32_t n = g.num_nodes();
    for (uint32_t u = 0u; u < n; ++u) if (of_[u] != kNowhere) q.push({ best[u], u });
    while (!q.empty()) {
        const auto [d, u] = q.top();
        q.pop();
        if (d > best[u]) continue;
        for (uint32_t e = g.adj_offsets[u]; e < g.adj_offsets[u + 1u]; ++e) {
            const uint32_t v = g.adj_neighbors[e];
            if (v >= n) continue;
            const float len = d + std::hypot(std::hypot(g.node_x[u] - g.node_x[v], g.node_z[u] - g.node_z[v]), 1.5f * (g.node_y[u] - g.node_y[v]));
            if (len >= best[v]) continue;
            best[v] = len;
            of_[v] = of_[u];
            q.push({ len, v });
        }
    }
}

void MapWords::Refit(const RuntimeNavGraph& nav) {
    const RuntimeNavGraph& g = nav.flow_graph();
    const bool coarse = nav.has_macro_graph();
    const uint32_t n = g.num_nodes();
    std::vector<float> best(n, kFar);
    of_.assign(n, kNowhere);
    for (uint32_t k = 0u; k < places_.size(); ++k) {
        Place& p = places_[k];
        const uint32_t node = nav.find_nearest_node_3d(p.at.x, p.at.y, p.at.z, true);
        if (node < nav.num_nodes()) p.node = node;
        const uint32_t u = coarse ? nav.to_macro_node(p.node) : p.node;
        if (u >= n || best[u] <= 0.0f) continue;
        best[u] = 0.0f;
        of_[u] = k;
    }
    for (Flag& f : flags_) f.node = nav.find_nearest_node_3d(f.at.x, f.at.y, f.at.z, true);
    Reach(g, best);
}

uint32_t MapWords::At(const RuntimeNavGraph& nav, const Vec3& p) const {
    const uint32_t node = nav.find_nearest_node_3d(p.x, p.y, p.z, true);
    const uint32_t u = nav.has_macro_graph() ? nav.to_macro_node(node) : node;
    return u < of_.size() ? of_[u] : kNowhere;
}

uint32_t MapWords::Find(const std::string& code) const {
    for (uint32_t k = 0u; k < places_.size(); ++k) if (places_[k].code == code) return k;
    return kNowhere;
}

const std::string& MapWords::Code(uint32_t place) const {
    static const std::string kUnknown = "off the map";
    return place < places_.size() ? places_[place].code : kUnknown;
}

std::string MapWords::Ways(uint32_t place) const {
    std::string t;
    if (place < places_.size()) for (const Place::Way& w : places_[place].next) t += (t.empty() ? "" : " ") + places_[w.to].code + " " + Rounded(w.m) + (w.one_way ? "!" : "");
    return t;
}

std::vector<MapWords::Road> MapWords::Roads(uint32_t from) const {
    std::vector<Road> to(places_.size());
    if (from >= places_.size()) return to;
    using Item = std::pair<float, uint32_t>;
    std::priority_queue<Item, std::vector<Item>, std::greater<Item>> open;
    to[from] = { 0.0f, from };
    open.push({ 0.0f, from });
    while (!open.empty()) {
        const auto [d, u] = open.top();
        open.pop();
        if (d > to[u].m) continue;
        for (const Place::Way& w : places_[u].next) {
            if (d + w.m >= to[w.to].m) continue;
            to[w.to] = { d + w.m, u == from ? w.to : to[u].first };
            open.push({ d + w.m, w.to });
        }
    }
    return to;
}

uint32_t MapWords::Next(uint32_t from, uint32_t to) const {
    if (from >= places_.size() || to >= places_.size() || from == to) return to;
    const uint32_t first = Roads(from)[to].first;
    return first == kNowhere ? to : first;
}

std::string MapWords::Apart() const {
    std::string t;
    for (const Flag& from : flags_) {
        const std::vector<Road> roads = Roads(Find(from.code));
        t += from.code + ":";
        for (const Flag& to : flags_) {
            const uint32_t place = Find(to.code);
            if (&to != &from && place < roads.size() && roads[place].m < 1e6f) t += " " + to.code + " " + Rounded(roads[place].m);
        }
        t += "\n";
    }
    return t;
}

std::string MapWords::Card() const {
    static constexpr const char* kWay[8] = { "N", "NE", "E", "SE", "S", "SW", "W", "NW" };
    std::vector<uint32_t> order(places_.size());
    std::iota(order.begin(), order.end(), 0u);
    std::sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) {
        const Place &p = places_[a], &q = places_[b];
        return p.flag != q.flag ? p.flag < q.flag : (p.walk != q.walk ? p.walk < q.walk : a < b);
    });
    std::string t;
    for (const uint32_t k : order) {
        const Place& p = places_[k];
        const Flag& f = flags_[p.flag];
        const float up = p.at.y - f.at.y;
        t += p.code + " " + p.kind;
        if (up > 2.5f) t += " up";
        if (up < -2.5f) t += " down";
        if (p.code != f.code) {
            const int way = static_cast<int>(std::floor(std::atan2(p.at.x - f.at.x, p.at.z - f.at.z) / kTwoPi * 8.0f + 8.5f)) & 7;
            t += std::string(" ") + kWay[way] + Rounded(p.walk);
        }
        t += ": " + Ways(k) + "\n";
    }
    return t;
}

} // namespace turncoat::sim

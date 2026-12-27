#pragma once

// The blue marks over the heads of friends. In a crowd of hundreds the usual number does not go round, and somebody in plain view
// without one looks like an enemy: whoever is seen has one too. The walls in between are looked for every few pictures only, so
// that a hundred friends cost no more rays than thirty did. For a match of one's own as well as for a joined one (net_tc_join.cpp).

#include "types.h"

#include <algorithm>
#include <vector>

namespace turncoat {

constexpr size_t kMostFriendMarks = 32u;   // the best ones, whatever is in between
constexpr size_t kMostSeenFriends = 64u;   // of the nearest others those in plain view

// Whether somebody is in plain view: looked for every few pictures only, and not for all of them in the same one
class TcInView {
public:
    // Whether it is time to look for them again
    bool Due(uint32_t who, uint32_t picture, uint32_t every) {
        if (who >= of_.size()) of_.resize(static_cast<size_t>(who) + 1u);
        const Seen& s = of_[who];
        return !s.known || picture - s.at >= every || (picture + who) % every == 0u;
    }
    void Found(uint32_t who, uint32_t picture, bool yes) { of_[who] = { picture, true, yes }; }
    bool Sees(uint32_t who) const { return who < of_.size() && of_[who].yes; }

private:
    struct Seen { uint32_t at = 0u; bool known = false, yes = false; };
    std::vector<Seen> of_;
};

class TcFriendMarks {
public:
    // from: friends with a score, the least is the best; look: whether nothing is between the camera and that mark;
    // each(n, work) calls work(0) .. work(n - 1), in any order and from any thread
    template <class Scored, class Look, class Each>
    void Add(std::vector<Scored>& from, std::vector<WorldIffMarker>& to, uint32_t picture, Look&& look, Each&& each) {
        const size_t usual = std::min(from.size(), kMostFriendMarks), all = std::min(from.size(), kMostFriendMarks + kMostSeenFriends);
        const auto best = from.begin() + static_cast<std::ptrdiff_t>(usual);
        std::partial_sort(from.begin(), best, from.end(), [](const Scored& a, const Scored& b) { return a.score < b.score; });
        std::partial_sort(best, from.begin() + static_cast<std::ptrdiff_t>(all), from.end(), [](const Scored& a, const Scored& b) { return a.m.dist_m < b.m.dist_m; });
        due_.clear();
        for (size_t k = 0u; k < all; ++k) {
            const WorldIffMarker& m = from[k].m;
            if (m.soldier < 0 || in_view_.Due(static_cast<uint32_t>(m.soldier), picture, k < usual ? 2u : 4u)) due_.push_back(static_cast<uint32_t>(k));
        }
        each(due_.size(), [&](size_t d) { from[due_[d]].m.los_visible = look(from[due_[d]].m); });
        for (const uint32_t k : due_) if (from[k].m.soldier >= 0) in_view_.Found(static_cast<uint32_t>(from[k].m.soldier), picture, from[k].m.los_visible);
        for (size_t k = 0u; k < all; ++k) {
            WorldIffMarker& m = from[k].m;
            if (m.soldier >= 0) m.los_visible = in_view_.Sees(static_cast<uint32_t>(m.soldier));
            if (k < usual || m.los_visible) to.push_back(m);
        }
    }
    template <class Scored, class Look>
    void Add(std::vector<Scored>& from, std::vector<WorldIffMarker>& to, uint32_t picture, Look&& look) {
        Add(from, to, picture, look, [](size_t n, const auto& work) { for (size_t i = 0u; i < n; ++i) work(i); });
    }

private:
    TcInView in_view_;
    std::vector<uint32_t> due_;
};

} // namespace turncoat

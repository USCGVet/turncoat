#pragma once

// TC's assignments: small missions that came with its expansions, one after the other, and most of them with something to win. The
// page stands in MY SOLDIER with all of them, and after a round with those that it has moved on. What counts for them and what they
// give is in sim/tc_career.h and core/tc_awards.h.

#include <cstddef>
#include <cstdint>
#include <vector>

namespace turncoat::sim { class TcCareer; }

namespace turncoat::ui {

struct TcPen;

class TcAssignments {
public:
    // Every one of them, expansion by expansion, between the tabs of MY SOLDIER and the hints below
    void ShowAll(TcPen& p);
    // Those of the round, where TC has them. They have been there for `age` seconds: what the round has added comes in after one.
    // True if the player has chosen one
    bool ShowRound(TcPen& p, float age);

private:
    size_t book_ = 0u;                  // the expansion
    size_t chosen_ = SIZE_MAX;          // in TcAwards::awards
    int gift_ = 0;                      // which of the things it gives
    float scroll_ = 0.0f;

    // run: how much of what the round has added is there, below 0 = that is not told apart
    void Details(TcPen& p, const sim::TcCareer& c, float y, float h, float run);
};

// Those the round has moved on or opened: the ones it has finished first, then by how far they are
std::vector<size_t> TcAssignmentsOfRound(const sim::TcCareer& c);
// 0..1; what cannot be done here is not asked for
float TcAssignmentShare(const sim::TcCareer& c, size_t award);
// How many have been won, of those that can be won here, and the one that is closest to it (SIZE_MAX = none is left)
struct TcAssignmentSum { int won = 0, all = 0; size_t next = SIZE_MAX; };
TcAssignmentSum TcSumOfAssignments(const sim::TcCareer& c);

} // namespace turncoat::ui

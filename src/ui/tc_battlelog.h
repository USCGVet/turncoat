#pragma once

// The tab BATTLELOG of the menu before a match (tc_front.h): what the player has done in all their matches, and everybody they
// have met there. Laid out in the units of tc_menu_pen.h.
//
// PROFILE         somebody's rank, the four numbers everybody looks at first, guns and classes. Of the player also what comes
//                 next, awards, dog tags and the last rounds; of others what the player and they have done to each other
// STATS           the player's numbers in tables
// BATTLE REPORTS  the last rounds, each with its score board
// SOLDIERS        everybody met so far
// COMPARE, on a profile, puts two of them next to each other.
//
// The player's numbers are those of their career (TcCareerInUse), everybody else's come from sim/tc_people.h.

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace turncoat::sim { class TcPeople; }

namespace turncoat::ui {

struct TcPen;

// Whom the pages are about; the pointer has to stay good. nullptr: nobody has been met yet.
void TcUsePeople(const sim::TcPeople* people);
const sim::TcPeople* TcPeopleInUse();

class TcBattlelog {
public:
    // The room from 96, 139 to 1184, 662; title, tabs and the night behind it are drawn already. own_keys: it wants ESC, Q and E
    // for itself, to go back or because somebody writes.
    void Build(TcPen& p, const std::string& player, bool& own_keys);
    int Shown() const;                                // another number for every kind of page, 0 to 7

    // A list: what it is sorted by, how far it is scrolled, and the line the arrow keys are on
    struct List {
        int sort = -1;                                // column, -1 = nobody has chosen one yet
        bool up = false;                              // the smallest first
        float scroll = 0.0f;
        int at = -1;
    };

private:
    enum class Page : uint8_t { Profile, Stats, Reports, Soldiers, Count };
    struct View {
        Page page = Page::Profile;
        std::string who;                              // PROFILE: of this soldier, empty = the player
        int battle = -1;                              // BATTLE REPORTS: this round, -1 = all of them
        std::optional<std::string> beside;            // PROFILE: next to this one. SOLDIERS: to choose somebody to put next to them
        List list;
    };

    void OpenSoldier(const std::string& name);        // empty = the player
    void OpenBattle(size_t battle);
    void OpenChoice(const std::string& beside);       // of somebody to compare them with
    void Profile(TcPen& p, View& v);
    void OwnProfile(TcPen& p, float y);
    void TheirProfile(TcPen& p, View& v, float y);
    void Compare(TcPen& p, const View& v);
    void Stats(TcPen& p);
    void Guns(TcPen& p, bool gadgets);
    void Vehicles(TcPen& p);
    void Modes(TcPen& p);
    void Spy(TcPen& p);
    void Reports(TcPen& p, View& v);
    void Report(TcPen& p, View& v);
    void Soldiers(TcPen& p, View& v);
    void Best(TcPen& p, float x, float y, float w, float h);

    const sim::TcPeople* people_ = nullptr;
    uint32_t revision_ = 0u;                          // of the people the pages below were opened with
    std::string player_;
    std::vector<View> trail_;                         // the page that is shown, and before it those that lead back
    std::optional<View> next_;                        // clicked in this frame

    int part_ = 0;                                    // of STATS
    List tables_[2];

    bool typing_ = false;                             // a name to look for
    std::string find_;
    uint8_t kind_ = 0u;                               // of SOLDIERS, who is shown: everybody, people, AI players, bots
    std::vector<uint32_t> order_;                     // of SOLDIERS: the people in it,
    std::string ordered_;                             // and what they were sorted by
};

} // namespace turncoat::ui

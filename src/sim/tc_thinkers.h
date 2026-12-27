#pragma once

#include "tc_state.h"
#include "tc_thinker_words.h"
#include "../core/math.h"

#include <array>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

// AI players: somebody in the match whose head is outside of the program, a language model or whatever else can read and write.
// Their body is one of the army's, and as long as it is theirs no bot thinks for it. The head is slow. So it says in words what it
// wants (tc_thinker_words.h), the body does that step by step, keeps to the habits it was given, and wakes the head when something
// happens. They know what their own eyes have seen and what a person would read on the screen, and nothing else.

namespace turncoat::sim {

inline constexpr uint32_t kMostThinkers = 16u;

// Somebody they have seen
struct ThinkerSight {
    uint32_t who = 0xFFFFFFFFu;        // this number is never told
    uint32_t life = 0u;                // TcSoldier::life_no: whoever has died and come back is somebody else to them
    uint16_t number = 0u;              // T9 or M4, in the order in which they turned up
    uint16_t was = 0u;                 // a spy of the others who used to be M4
    bool foe = false;
    bool now = false;                  // in view
    float since = -1e6f, when = -1e6f; // in view since; last seen
    Vec3 at{}, stands{};               // there; and where they were when they last came to a stop
    float still = 0.0f;                // s they have not gone from there, as far as is known
    float yaw = 0.0f, pace = 0.0f;
    uint32_t place = 0xFFFFFFFFu;      // of MapWords
};

struct Thinker {
    uint32_t id = 0u;                  // nobody else ever gets it
    ThinkerCard card;
    uint32_t who = 0xFFFFFFFFu;        // their body; nobody: none was free yet
    float asks_s = 0.0f;               // s they have been waiting for one
    struct Lent { TcTalent talent{}; int32_t score = 0; uint16_t kills = 0u, deaths = 0u; TcDiary diary; } lent{}; // what was the bot's

    // What they want, one after the other
    std::vector<Wish> wishes;
    size_t at = 0u;                    // the one they are at,
    bool begun = false;                // and it has begun
    float step_s = 0.0f, list_s = 0.0f; // s they have been at it, and at the whole list,
    float there_s = 0.0f;              // and have been where it is to happen
    uint8_t leg = 0u;                  // 0: on the way to the place they are to come by
    uint32_t prey = 0xFFFFFFFFu;       // whom it is about,
    float lost_s = 0.0f;               // not in view for so long
    Vec3 goal_at{};                    // the place or the person they have named, as of the last look,
    uint32_t goal_who = 0xFFFFFFFFu, goal_place = 0xFFFFFFFFu;
    bool goal_known = false;
    uint32_t spot = 0xFFFFFFFFu;       // the nav node there,
    float spot_yaw = 0.0f;             // and which way to face
    float patience_s = 0.0f;           // s until they try again
    bool laying = false;               // the claymore is in their hands
    uint8_t held = 0u;                 // how often they did not get through
    bool pressed = false;              // these orders were given after they had been found out: they count, not the habit
    float think_s = 0.0f;              // s until they look round for something better
    uint32_t deploy_at = 0xFFFFFFFFu;  // the flag they want to come back at (place of MapWords),
    uint32_t deploy_who = 0xFFFFFFFFu; // or the comrade
    // With a gun (tc_thinkers_fight.inl)
    int16_t goal = -1;                 // the flag or station this step is about, as TcMind::goal
    float rests_s = 0.0f;              // s they stay where they are, now that all of it is done
    std::array<TcSpy, 4> walks{};     // the way each of their squad is on; their own is in there as well
    uint8_t kit = 0u;                  // with a gun: the KitId they come back with,
    bool kit_asked = false;            // for that one: otherwise it is whatever the squad has none of,
    uint8_t spec = 0u, spec_offer = 0u; // and the specialization (its low three bits). 0: they have not come in yet. And the one they have been told they would get instead
    bool spec_asked = false;           // for that one: then they keep it, even if somebody else in the squad takes it as well
    uint8_t tries = 0u;                // to put something down
    uint32_t wheel = 0xFFFFFFFFu;      // the vehicle that is repaired, or fired at
    // By the elevator, an escalator or some stairs to another floor (tc_thinkers_spots.inl)
    struct Ride {
        uint32_t spot = 0xFFFFFFFFu;   // of MapSpots::All()
        bool up = true;
        uint8_t phase = 0u;            // 0: not on it; 1: on the way there, 2: at the doors, or on the way up; 3: in the cabin
        uint32_t lift = 0xFFFFFFFFu, not_that = 0xFFFFFFFFu; // of LevelMoves::Lifts(); that one did not come
        uint32_t node = 0xFFFFFFFFu;   // in front of its doors
        float s = 0.0f, waits_s = 0.0f;
        uint64_t tick = 0u;            // the last one they were at it
    } ride{};
    // A leader: what the squad is to do
    Wish squad{};
    bool leads_on = false;
    float leads_s = 0.0f;              // for how long already
    int16_t goal_squad = -1;
    uint8_t passed = 0u;               // which of the four have come past the place they were to come by
    std::array<uint32_t, 4> men_at{};  // and the nav node each of them is to stand at
    // Somebody has written to a head that only picks answers: what, who it was, and whether it is an order of the commander's
    struct Asked { std::string text; uint32_t by = 0xFFFFFFFFu; bool command = false; std::string before, as; bool spots = false; } asked{}; // before: the last one they were asked about; spots: which landmark was meant; as: "Qwen 2"
    uint32_t caller = 0xFFFFFFFFu;     // whom "CALLER" in their orders means: somebody else may have written something since
    bool answers = false, answers_spot = false; // that is what the last question was about,
    bool told = false;                 // and what they are at now is what was asked of them: it comes before anything they would pick themselves

    // A commander, who has no body (tc_commander.inl)
    float commands_s = 0.0f, reports_s = 0.0f; // for how long already; s since the last reports of the soldiers
    int32_t points = 0;                // for flags that have fallen to squads they had sent there,
    uint32_t taken = 0u;               // and how many those were

    // What they do of their own accord
    bool strikes = true;               // whoever comes within reach from behind,
    int strike_odds = 50, strike_eyes = 1; // if it looks that good
    FoundOutHabit found_out = FoundOutHabit::Hide;
    bool corner = true;                // somebody comes to see who they are: round the next corner
    bool hides_after = true;           // after a stab
    float join_behind = 0.3f;          // joins the spy once so many of the others are behind them. 0: at once
    bool picky = false;                // as the spy: bots join only where they host. People may always
    float slips_s = 0.0f;              // s they keep out of sight for one of those reasons,
    uint32_t slips_to = 0xFFFFFFFFu;   // there

    // What they know
    std::vector<ThinkerSight> seen;
    uint16_t foes = 0u, mates = 0u;    // numbers given so far
    std::vector<TcTread> trod;        // where they have seen the others run
    float trod_s = 0.0f;
    std::vector<int32_t> flags;        // who held them at the last look
    uint32_t spy = 0xFFFFFFFFu;        // the spy of their side they know of
    struct Been { uint32_t place = 0xFFFFFFFFu; float when = 0.0f; };
    std::vector<Been> been;            // the places they have come through lately, and when they left them; the last one is where they are
    struct Failed { std::string does, at, why; float when = 0.0f; };
    std::vector<Failed> failed;        // what has not worked lately, the newest first

    // What to tell them
    struct News { std::string text, about; bool chat = false; }; // whatever is about the same thing takes the place of what was said before
    std::vector<News> news;
    std::string note;                  // what they have written down for themselves
    uint32_t wakes = ThinkerWords::kAlways | ThinkerWords::kFoundOut | ThinkerWords::kStab | ThinkerWords::kMine | ThinkerWords::kChecked | ThinkerWords::kDone | ThinkerWords::kChat;
    float wake_s = 0.0f, wake_near = 0.0f;
    bool picks = false;                // they only pick one of several answers, and the game knows when it is worth asking them:
    bool tense = false;                // more often while somebody is close, or after them,
    bool busy = false;                 // and not in the middle of a stab
    bool woken = false;
    float slept_s = 0.0f;              // s since the last look
    float hit_s = 99.0f, near_s = 99.0f; // s since they were told of a hit; of somebody close
    float chat_s = 0.0f;               // s until they may say something again
    uint32_t looks = 0u;
    bool up = false, covered = false;  // as of the last tick
    uint32_t checked_by = 0xFFFFFFFFu;
    uint32_t stabs = 0u, claymores = 0u, falls = 0u, found = 0u; // in this round

    // Where they come in next, found while they wait
    Vec3 comes_at{};
    uint32_t comes_node = 0xFFFFFFFFu;
    float comes_yaw = 0.0f;
    bool comes_by_beacon = false;
};

} // namespace turncoat::sim

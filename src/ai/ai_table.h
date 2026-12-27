#pragma once

#include "ai_door.h"
#include "ai_notes.h"
#include "../core/ai_players.h"
#include "../core/types.h"
#include "../sim/tc_thinker_words.h"

#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace turncoat::sim { class WarSimulation; }

namespace turncoat::ai {

std::string AsQuestions(const std::string& state, const std::vector<sim::ThinkerQuestion>& asks); // JSON, see there

// Where the AI players sit. It takes what they say from the door into the match, lets each of them wait until there is something to
// tell, and remembers who they are from one round to the next.
class Table {
public:
    bool Open(const Door::Settings& settings, std::string* error = nullptr);
    void Close();                         // they stay seated, in case it opens again
    void KeepNotesIn(const std::filesystem::path& folder) { notes_.KeepIn(folder); } // what they learn about the maps
    const Notes& Notebook() const { return notes_; }
    bool IsOpen() const { return door_.IsOpen(); }
    uint16_t Port() const { return door_.Port(); }

    // Between two ticks. `match`: what is being played, nullptr: nothing
    void Serve(sim::WarSimulation& war, const MatchConfig* match);
    bool Thinks() const;                  // somebody with a place in the match is thinking: a match that waits for them stands still
    std::vector<AiGuest> Guests() const;
    bool SendOff(const std::string& tag); // the host does not want them here
    void Forgive();                       // whoever was sent off may come again
    std::vector<std::string> News();      // who has come and gone since the last time

private:
    using Clock = std::chrono::steady_clock;
    struct Seat {
        std::string key;
        sim::ThinkerCard who;
        std::string from;
        uint32_t id = 0u;                 // in this match, 0: not there
        std::shared_ptr<Door::Call> call; // waits for an answer
        Clock::time_point came{}, told{}; // when it came in; when the last one was answered
        std::string before;               // what has to be said before everything else
        std::string refused;              // why there is no place for them in this match
        bool at_once = false, everything = false, choices = false;
        sim::ThinkerWords keeps;          // habits, and orders that make sense in any round
        size_t knows_map = 0u;            // the places they have been told of,
        Notes::List knows_notes;          // and what stood in the notebook then
        bool away = false, off = false;
        uint32_t calls = 0u, thoughts = 0u;
        uint32_t idle = 0u;               // answers in a row that nothing is played
        float thought_s = 0.0f;
    };

    void Hear(sim::WarSimulation& war, const std::shared_ptr<Door::Call>& call, const MatchConfig* match);
    void SitDown(sim::WarSimulation& war, Seat& s, const MatchConfig* match);
    void Tell(sim::WarSimulation& war, Seat& s, const MatchConfig* match);
    std::string NewKey() const;

    Door door_;
    Notes notes_;
    std::vector<std::unique_ptr<Seat>> seats_;
    std::vector<std::string> news_;
};

} // namespace turncoat::ai

#pragma once

#include "../sim/tc_thinker_words.h"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace turncoat::ai {

// What the AI players of a side have learnt about a map: a small text file for each map, mode and side, a line for each note. People may write, change and
// delete lines as they like, also while a match is running. All AI players of that side read it, in every match to come.
class Notes {
public:
    using List = std::shared_ptr<const std::vector<sim::ThinkerNote>>;

    void KeepIn(std::filesystem::path folder); // empty: nothing is written, they know it as long as the game runs
    const std::filesystem::path& Folder() const { return folder_; }

    void Open(const std::string& map, const std::string& mode); // what is being played
    void Look();                               // whether somebody has changed the files: now and then
    const List& Of(uint8_t team) const { return Book(team).notes; }
    std::filesystem::path File(uint8_t team) const { return Book(team).file; } // empty: there is none
    bool Take(const sim::ThinkerNoteNews& news, std::string* error = nullptr); // write it down, or strike it out. False: nothing has changed
    std::string Told(uint8_t team) const;      // the notes of that side, for whoever can read

    static constexpr size_t kMost = 40u;       // so many: then the oldest one of an AI player's goes. What people have written stays

private:
    struct Line { std::string raw; bool note = false; sim::ThinkerNote says; };
    struct Pages {
        std::filesystem::path file;
        std::vector<Line> lines;               // of the file, with everything in it that is no note
        List notes = std::make_shared<const std::vector<sim::ThinkerNote>>();
        std::filesystem::file_time_type changed{};
        uintmax_t size = 0u;
        bool there = false;
    };
    const Pages& Book(uint8_t team) const { return pages_[team == 2u ? 1u : 0u]; }
    static void Read(Pages& p);
    static bool Write(Pages& p, std::string* error);
    static void Gather(Pages& p);
    static void Remember(Pages& p);            // how the file looks now

    std::filesystem::path folder_;
    std::string map_, mode_;
    Pages pages_[2];
    std::chrono::steady_clock::time_point next_look_{};
};

sim::ThinkerNote ReadNote(const std::string& line);   // "the side stairs are the best way to B [STAIRS4, by YourGamerTag at B27]"
std::string WriteNote(const sim::ThinkerNote& note);

} // namespace turncoat::ai

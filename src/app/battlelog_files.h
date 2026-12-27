#pragma once

// The two files of the Battlelog, beside the one of the career: who the player has met, and their last rounds. Written when a
// round has ended or was left, never while one is played.

#include "../config/config_ini.h"
#include "../core/engine_interfaces.h"
#include "../sim/tc_people.h"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <string>

namespace turncoat::app {

class BattlelogFiles {
public:
    // Beside "career.txt" of the player they are "people.txt" and "battles.txt", beside any other "x.txt" "x.people.txt" and
    // "x.battles.txt". Without `kept` nothing is read or written.
    BattlelogFiles(const std::filesystem::path& career, bool players_own, bool kept) {
        const std::string before = players_own ? std::string() : career.stem().string() + ".";
        for (File* const f : { &people_file_, &battles_file_ }) {
            f->path = career.parent_path() / (before + (f == &people_file_ ? "people.txt" : "battles.txt"));
            f->kept = kept && ReadTextFile(f->path, f->text);
        }
        people_.Read(people_file_.text, battles_file_.text);
        people_file_.text.clear();
        battles_file_.text.clear();
    }

    const sim::TcPeople& People() const { return people_; }

    // Whether the player gives up the match for that
    static bool Ends(ui::MenuActionType next) {
        using enum ui::MenuActionType;
        return next == LaunchSingleplayer || next == PlayAgain || next == NextMap || next == DisconnectToMainMenu || next == JoinServer || next == QuitApp;
    }

    // Every frame, and with `leaving` before the player gives up the match or the game
    void Follow(sim::WarSimulation& war, bool leaving) {
        if (TcRoundReport r; war.TakeRoundReport(r, leaving) && people_.Add(r, sim::TcDateNow())) {
            Keep(people_file_, people_.PeopleText());
            Keep(battles_file_, people_.BattlesText());
            war.SetScoresOf(people_.Scores());
        }
        const auto now = std::chrono::steady_clock::now();
        if ((people_file_.text.empty() && battles_file_.text.empty()) || (!leaving && now < next_try_)) return;
        next_try_ = now + std::chrono::seconds(5);         // another program may have one of them open for a moment
        for (File* const f : { &people_file_, &battles_file_ }) {
            if (f->text.empty()) continue;
            if (ReplaceTextFile(f->path, f->text)) f->text.clear();
            else std::fprintf(stderr, "[Turncoat] cannot write %s\n", f->path.string().c_str());
        }
    }

    // The player begins a new career. What was goes into files of its own, as that of the old career does; false: it could not.
    bool StartOver(const std::string& day) {
        for (File* const f : { &people_file_, &battles_file_ }) {
            std::filesystem::path old = f->path;
            old.replace_filename(f->path.stem().string() + "_until_" + day + ".txt");
            if (f->kept && !ReplaceTextFile(old, f == &people_file_ ? people_.PeopleText() : people_.BattlesText())) return false;
        }
        people_.ForgetPlayer();
        Keep(people_file_, people_.PeopleText());
        Keep(battles_file_, people_.BattlesText());
        next_try_ = {};
        return true;
    }

private:
    struct File {
        std::filesystem::path path;
        std::string text;                                  // still to be written
        bool kept = false;
    };
    static void Keep(File& f, std::string text) { if (f.kept) f.text = std::move(text); }

    sim::TcPeople people_;
    File people_file_, battles_file_;
    std::chrono::steady_clock::time_point next_try_{};
};

} // namespace turncoat::app

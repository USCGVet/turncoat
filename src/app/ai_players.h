#pragma once

// AI players in the game itself: their door, their table and those the player has asked in from the menu (core/ai_players.h).

#include "../ai/ai_invite.h"
#include "../ai/ai_table.h"
#include "../core/ai_players.h"
#include "../core/tc_names.h"
#include "../sim/tc_people.h"
#include "../sim/war_simulation.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <random>
#include <string>

namespace turncoat::app {

class AiPlayers {
public:
    // `notes`: where the notebooks of the AI players are, empty = they are not kept
    explicit AiPlayers(const std::filesystem::path& notes) { table_.KeepNotesIn(notes); }

    // Every frame, between two ticks. `match`: what is played on this computer, nullptr = nothing is. `server`: the address of the
    // server the player is on, which has the door then, empty = none
    void Keep(const AiOptions& o, sim::WarSimulation& war, const MatchConfig* match, const std::string& server) {
        server_ = server;
        wished_ = o.port;
        const bool wanted = o.door != AiDoor::Closed && server.empty();
        const bool lan = o.door == AiDoor::Lan && !o.code.empty();
        if (table_.IsOpen() && (!wanted || o.port != port_ || lan != lan_ || o.code != code_)) Close(war);
        if (wanted && !table_.IsOpen() && Clock::now() >= next_try_) {
            port_ = o.port;
            lan_ = lan;
            code_ = o.code;
            wrong_.clear();
            if (std::string error; table_.Open({ o.port, lan, o.code }, &error)) {
                std::printf("[AI] The door for AI players is open: %s\n", Address().c_str());
            } else {
                std::fprintf(stderr, "[AI] The door for AI players does not open: %s\n", error.c_str());
                wrong_ = "PORT " + std::to_string(o.port) + " IS TAKEN, PERHAPS BY A SERVER THAT STILL RUNS";
                next_try_ = Clock::now() + std::chrono::seconds(5);
            }
        }
        if (!wanted) wrong_.clear();
        war.LetAiCommand(o.commander);
        table_.Serve(war, match);
        for (const std::string& line : table_.News()) std::printf("[AI] %s\n", line.c_str());
    }

    // Before a server that is started from here opens the same door
    void Close(sim::WarSimulation& war) {
        table_.Serve(war, nullptr);
        table_.Close();
        next_try_ = {};
    }

    // Starts the program of whoever the options name
    void AskIn(const AiOptions& o, const sim::TcPeople& known) {
        ai::Invites::Place place;
        place.port = Port();
        if (!server_.empty()) {
            place.host = server_;
            place.code = o.code;
        }
        table_.Forgive();
        place.tag = TagOf(o, known);
        refused_.clear();
        if (!ai::Door::IsThere(place.host, place.port)) refused_ = server_.empty() ? "THE DOOR IS NOT OPEN YET" : "THIS SERVER HAS NO DOOR FOR AI PLAYERS";
        else invites_.Start(o, place, &refused_);
        if (!refused_.empty()) std::fprintf(stderr, "[AI] Nobody could be asked in: %s\n", refused_.c_str());
        refused_until_ = Clock::now() + std::chrono::seconds(12);
    }
    // Whether one of them thinks with this computer's graphics card. Without a pause between two pictures nothing of it is left for them
    bool ThinksHere() {
        if (const auto now = Clock::now(); now >= next_look_) {
            next_look_ = now + std::chrono::seconds(1);
            const auto& asked = invites_.Look();
            here_ = std::any_of(asked.begin(), asked.end(), [](const AiInvited& i) { return i.runs && i.here; });
        }
        return here_;
    }
    void SendOff(const std::string& tag) { (void)table_.SendOff(tag); }
    void End(uint32_t number) { invites_.End(number); }

    const AiTableView& View() {
        view_.open = table_.IsOpen();
        view_.elsewhere = !server_.empty();
        view_.address = Address();
        view_.wrong = wrong_;
        view_.notebook = server_.empty() || server_ == "127.0.0.1" ? std::filesystem::path(table_.Notebook().Folder()).make_preferred().string() : std::string{};
        view_.refused = Clock::now() < refused_until_ ? refused_ : std::string{};
        view_.guests = table_.Guests();
        view_.invited = invites_.Look();
        return view_;
    }

    static std::string NewCode() {
        static constexpr char kSigns[] = "abcdefghjkmnpqrstuvwxyz23456789";
        std::random_device dice;
        std::string code;
        for (int k = 0; k < 6; ++k) code += kSigns[dice() % (sizeof(kSigns) - 1u)];
        return code;
    }

private:
    using Clock = std::chrono::steady_clock;

    // A server that was started from here has the port of the options, somebody else's the usual one
    uint16_t Port() const { return server_.empty() ? port_ : server_ == "127.0.0.1" ? wished_ : kAiDoorPort; }
    std::string Address() {
        if (!server_.empty()) return "http://" + server_ + ":" + std::to_string(Port());
        if (lan_ && own_.empty()) own_ = ai::Door::OwnAddress();
        return "http://" + (lan_ && !own_.empty() ? own_ : std::string("127.0.0.1")) + ":" + std::to_string(port_);
    }

    // The gamer tag they have had before, so that it stays one person in the Battlelog: that of the last time, unless somebody has it now
    std::string TagOf(const AiOptions& o, const sim::TcPeople& known) {
        const std::string model = AiNameOf(o), effort = AiEffortOf(o);
        const auto here = table_.Guests();
        const auto& asked = invites_.Look();
        const sim::TcPeople::Person* best = nullptr;
        for (const sim::TcPeople::Person& p : known.Everybody()) {
            if (p.mind != TcPlayedBy::Ai || p.model != model || p.effort != effort || (best != nullptr && p.last <= best->last)) continue;
            if (std::none_of(here.begin(), here.end(), [&](const AiGuest& g) { return g.tag == p.name; })
                && std::none_of(asked.begin(), asked.end(), [&](const AiInvited& i) { return i.runs && i.tag == p.name; })) best = &p;
        }
        return best != nullptr ? best->name : std::string{};
    }

    ai::Table table_;
    ai::Invites invites_;                 // ends before the table does
    AiTableView view_;
    std::string server_, wrong_, own_, refused_;
    uint16_t port_ = kAiDoorPort, wished_ = kAiDoorPort;
    bool lan_ = false;
    std::string code_;
    Clock::time_point next_try_{}, refused_until_{}, next_look_{};
    bool here_ = false;
};

} // namespace turncoat::app

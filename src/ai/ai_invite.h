#pragma once

#include "../core/ai_players.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace turncoat::ai {

// Asks AI players in: starts the program that runs them, without a window. Claude Code plays for the Claude models. It gets no tool
// but the door's own, reads no settings and stops at the sum the player has allowed. Decision models are played by
// tools/ai_players/decider.py, and so is a model of the player's own, which is started as well if need be. All of them end with the game.
class Invites {
public:
    struct Place {                    // where the door is
        std::string host = "127.0.0.1";
        uint16_t port = kAiDoorPort;
        std::string code;             // the match code, for a door on another computer
        std::string tag;              // the gamer tag they had the last time, empty = they choose one
    };

    Invites();
    ~Invites();                       // sends all of them home
    Invites(const Invites&) = delete;
    Invites& operator=(const Invites&) = delete;

    bool Start(const AiOptions& who, const Place& place, std::string* error);
    void End(uint32_t number);        // 0 = all
    const std::vector<AiInvited>& Look(); // how they are doing. The ones that have ended stay for a while

    // What Start gives them, for tests: the words they begin with, and the line that starts Claude Code
    static std::string FirstWords(const AiOptions& who, const std::string& tag);
    static std::string ClaudeArguments(const AiOptions& who, const std::string& door_file);
    static std::string DoorFile(const Place& place);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace turncoat::ai

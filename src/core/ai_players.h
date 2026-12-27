#pragma once

// AI players as the settings and the menus know them: whether their door is open, who can be asked in and who is there.
// The door itself is ai/ai_door.h, what is said through it sim/tc_thinker_words.h.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

namespace turncoat {

enum class AiDoor : uint8_t { Closed, Here, Lan, Count }; // for nobody, for programs on this computer, for those in the local network as well

// Claude is played by Claude Code. A decision model and a model of the player's own only pick one of the things that can be done, so there is no
// effort to choose (tools/ai_players)
enum class AiKind : uint8_t { Claude, Decides, Own, Count };

// Whom the menu can ask in
struct AiMind {
    const char* name;                 // what everybody sees
    const char* model;                // what the program that runs them calls it
    AiKind kind = AiKind::Claude;
    bool free = false;                // costs nothing, but may ask no more than 20 times a minute
};
inline constexpr AiMind kAiMinds[] = {
    {"Claude Opus 5.6", "claude-opus-5-6"},
    {"Claude Sonnet 5.6", "claude-sonnet-5-6"},
    {"Claude Haiku 5.5", "claude-haiku-5-5"},
    {"Claude Fable 5.2", "claude-fable-5-2"},
    {"Jev 1.16", "typesafe/jev-1.16", AiKind::Decides},
    {"Gemini Decision 2", "google/gemini-decision-2", AiKind::Decides},
    {"GPT-6 Luna Decisions", "openai/gpt-6-luna-decisions", AiKind::Decides},
    {"Nemotron 3.5 Decision", "nvidia/nemotron-3.5-decision-8b", AiKind::Decides},
    {"Perplexity Decider 1.3", "perplexity/pplx-decider-v1.3:free", AiKind::Decides, true},
    {"", "", AiKind::Own},            // AiOptions::own_model
};
inline constexpr const char* kAiEfforts[] = {"low", "medium", "high", "xhigh", "max"};
inline constexpr const char* kAiJobs[] = {"comrade", "spy", "soldier", "leader", "commander"}; // as sim::kThinkerJobs

inline constexpr uint16_t kAiDoorPort = 27970u;
inline constexpr size_t kAiCodeMost = 8u;

// OptionsState::ai
struct AiOptions {
    AiDoor door = AiDoor::Closed;
    uint16_t port = kAiDoorPort;
    std::string code;                 // what programs from other computers have to know
    uint8_t mind = 0u, effort = 1u, job = 0u;    // of the next one to be asked in: kAiMinds, kAiEfforts, kAiJobs
    uint8_t dollars = 2u;             // what they may cost at most
    std::string key_file;             // a text file with OPENROUTER_API_KEY=..., for decision models. Only its place is known here
    std::string own_model;            // a model of the player's own, by the name it has where it runs
    std::string own_url = "http://127.0.0.1:11434/v1/chat/completions"; // and where that is: Ollama's usual place
    std::string own_start;            // the command that starts it on this computer when nothing answers there. Empty: the player does that
    bool commander = false;           // one of them may command a side. TC had no commander
    friend bool operator==(const AiOptions&, const AiOptions&) = default;
};

inline const AiMind& AiMindOf(const AiOptions& o) { return kAiMinds[std::min<size_t>(o.mind, std::size(kAiMinds) - 1u)]; }
inline const char* AiEffortOf(const AiOptions& o) { return AiMindOf(o).kind == AiKind::Claude ? kAiEfforts[std::min<size_t>(o.effort, std::size(kAiEfforts) - 1u)] : ""; }
inline bool AiCommands(const AiOptions& o) { return std::string_view(kAiJobs[std::min<size_t>(o.job, std::size(kAiJobs) - 1u)]) == "commander"; }
// Where a model of the player's own is asked: "127.0.0.1:11434"
inline std::string_view AiModelAt(const AiOptions& o) {
    std::string_view at = o.own_url;
    if (const size_t scheme = at.find("://"); scheme != at.npos) at.remove_prefix(scheme + 3u);
    return at.substr(0u, at.find('/'));
}
inline uint16_t AiModelPort(const AiOptions& o) {
    const std::string at(AiModelAt(o));
    const size_t colon = at.rfind(':');
    const int port = colon == std::string::npos || at.back() == ']' ? 80 : std::atoi(at.c_str() + colon + 1u);
    return static_cast<uint16_t>(port > 0 && port < 65536 ? port : 80);
}
// Whether it thinks on this computer. The game then has to share the graphics card with it
inline bool AiThinksHere(const AiOptions& o) {
    const std::string_view at = AiModelAt(o);
    return AiMindOf(o).kind == AiKind::Own && (at.starts_with("127.") || at.starts_with("localhost") || at.starts_with("[::1]"));
}
// Of a model of the player's own neither the folder nor the size behind the colon belongs to its name
inline std::string AiNameOf(const AiOptions& o) {
    if (AiMindOf(o).kind != AiKind::Own) return AiMindOf(o).name;
    const std::string name = o.own_model.substr(o.own_model.find_last_of('/') + 1u);
    return name.substr(0u, name.find(':'));
}

// Of what somebody types: small letters and digits, no more than there is room for
inline std::string AiCode(const std::string& wish) {
    std::string code;
    for (const char c : wish) {
        const char low = c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
        if (code.size() < kAiCodeMost && ((low >= 'a' && low <= 'z') || (low >= '0' && low <= '9'))) code.push_back(low);
    }
    return code;
}

// Somebody at the table
struct AiGuest {
    std::string tag, model, effort, job, from;    // from: the address of another computer
    bool in = false;                  // has a place in the match
    bool thinks = false;              // was told something and has not come back yet
    float thought_s = 0.0f;           // s between an answer and their next words, on average
    uint32_t calls = 0u;
    std::string why;                  // why they have no place
};

// A program that was started from the menu
struct AiInvited {
    uint32_t number = 0u;
    std::string who;                  // "Claude Opus 5.6, max"
    std::string tag;                  // the gamer tag it was given, empty = it chooses one
    std::string says;                 // how it is going, or how it has ended
    bool runs = false;
    bool here = false;                // with a model on this computer
};

// What the page AI PLAYERS shows
struct AiTableView {
    bool open = false;
    bool elsewhere = false;           // the match runs on a server, and so does its door
    std::string address;              // how programs get there
    std::string wrong;                // why the door does not open
    std::string refused;              // why nobody could be asked in, for a moment
    std::string notebook;             // the folder with what they have learnt about the maps, empty: nobody keeps it here
    std::vector<AiGuest> guests;
    std::vector<AiInvited> invited;
};

} // namespace turncoat

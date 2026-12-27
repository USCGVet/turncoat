#pragma once

// Everybody on a TC map has a gamer tag. The bots' follow from their number and the match's set of names, so that a joined player's
// program knows them too; people choose their own.

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <string>
#include <vector>

#if __has_include("my_name.local.h")
#include "my_name.local.h"
#endif
#ifndef TURNCOAT_MY_NAME
#define TURNCOAT_MY_NAME "Soldier"
#endif

namespace turncoat {

inline constexpr size_t kTcNameMost = 16u; // letters, as in TC
inline constexpr size_t kTcNameRoom = 28u; // wherever a gamer tag and its end are kept: those of AI players are longer
inline constexpr size_t kTcClanMost = 4u;  // of the clan tag, which the score board puts in brackets in front of the name

// Who thinks for a soldier: a bot of the game, somebody at a keyboard, or a model that plays through the door (ai/ai_door.h)
enum class TcPlayedBy : uint8_t { Bot = 0, Human, Ai, Count };

// Every gamer tag is one person in the Battlelog. But two models may have thought of the same one, and a model at another effort
// is somebody else as well
inline std::string TcWhoKey(const std::string& name, TcPlayedBy mind, const std::string& model, const std::string& effort) {
    return mind == TcPlayedBy::Ai ? name + '\n' + model + '\n' + effort : name;
}
// "Claude Opus 5.6, max"
inline std::string TcModelText(const std::string& model, const std::string& effort) { return effort.empty() ? model : model + ", " + effort; }

inline bool TcNameLetter(char c) {
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_' || c == '-';
}

// The clan tag somebody wants, letters and digits
inline std::string TcClanTag(const std::string& wish) {
    std::string tag;
    for (const char c : wish) if (tag.size() < kTcClanMost && TcNameLetter(c) && c != '_' && c != '-') tag.push_back(c);
    return tag;
}

// "[TAG]Name", as the score board shows it and as a joining player's program introduces them
inline std::string TcFullName(const std::string& clan, const std::string& name) { return clan.empty() ? name : "[" + clan + "]" + name; }
inline size_t TcClanEnd(const std::string& full) { // where the name behind the tag begins, 0 without one
    const size_t end = !full.empty() && full[0] == '[' ? full.find(']') : std::string::npos;
    return end != std::string::npos && end <= kTcClanMost + 1u ? end + 1u : 0u;
}
inline std::string TcClanOf(const std::string& full) { return TcClanTag(full.substr(0u, TcClanEnd(full))); }

// What somebody wants to be called, as far as it can be had. A clan tag in front of it does not count.
inline std::string TcPlayerName(const std::string& wish) {
    std::string name;
    for (size_t i = TcClanEnd(wish); i < wish.size(); ++i) if (name.size() < kTcNameMost && TcNameLetter(wish[i])) name.push_back(wish[i]);
    return name.empty() ? "Soldier" : name;
}

// An AI player is called AI-model-something, so that the name alone tells everybody who it is: AI-CL-O5.6-MaximumEffort is Claude
// Opus 5.6, AI-QN4-BareMinimum is Qwen 4. Only the last part is of their own choice.
inline constexpr const char* kTcAiMark = "AI-";
inline constexpr size_t kTcAiModelMost = 9u, kTcAiTagMost = 13u, kTcAiNameMost = 3u + kTcAiModelMost + 1u + kTcAiTagMost;
static_assert(kTcAiNameMost < kTcNameRoom);

inline char TcCapital(char c) { return c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c; }

// What the model itself is called, without who offers it: "typesafe/jev-1.16"
inline std::string TcModelsName(const std::string& model) {
    const size_t from = model.find_last_of("/\\");
    return from != std::string::npos && from + 1u < model.size() ? model.substr(from + 1u) : model;
}

// The model in a few letters, whatever it is called where it runs: "Claude Opus 5.6" and "claude-opus-5-6" are CL-O5.6, "Qwen4-35B-A3B" is
// QN4, "Jev 1.16" JEV1.16. One that is not in the list has the first three letters of its name
inline std::string TcAiModel(const std::string& model) {
    static constexpr const char* kFamilies[][2] = {
        { "OPUS", "CL-O" }, { "SONNET", "CL-S" }, { "HAIKU", "CL-H" }, { "FABLE", "CL-F" }, { "MYTHOS", "CL-M" }, { "CLAUDE", "CL" }, { "QWEN", "QN" }, { "GEMINI", "GMN" },
        { "GEMMA", "GMA" }, { "GPT-OSS", "OSS" }, { "PERPLEXITY", "PPX" }, { "PPLX", "PPX" }, { "LLAMA", "LMA" }, { "DEEPSEEK", "DS" }, { "GROK", "GRK" },
    };
    std::string s = TcModelsName(model), code;
    for (char& c : s) c = TcCapital(c);
    const auto letter = [&](size_t i) { return i < s.size() && s[i] >= 'A' && s[i] <= 'Z'; };
    const auto digit = [&](size_t i) { return i < s.size() && s[i] >= '0' && s[i] <= '9'; };
    size_t at = 0u;
    for (const auto& f : kFamilies) {
        const size_t found = s.find(f[0]);
        if (found == std::string::npos) continue;
        code = f[1];
        at = found + std::string(f[0]).size();
        break;
    }
    if (code.empty()) {
        for (; at < s.size() && code.size() < 3u && (code.empty() || !digit(at)); ++at) if (letter(at)) code.push_back(s[at]);
        while (letter(at)) ++at;
    }
    // A number that may be a version. "35B" is how large it is, "20261210" when it was made
    const auto version = [&](size_t i) {
        size_t n = 0u;
        while (digit(i + n)) ++n;
        const bool size = i + n < s.size() && (s[i + n] == 'B' || s[i + n] == 'M' || s[i + n] == 'K') && !letter(i + n + 1u);
        return n > 2u || size ? size_t{ 0u } : n;
    };
    std::string number;
    for (const size_t from : { at, size_t{ 0u } }) {
        for (size_t i = from; i < s.size() && number.empty(); ++i) {
            if (!digit(i)) continue;
            if (const size_t n = version(i); n > 0u) {
                number = s.substr(i, n);
                const size_t next = i + n;
                if (next < s.size() && (s[next] == '.' || s[next] == '-' || s[next] == '_') && version(next + 1u) > 0u) number += '.' + s.substr(next + 1u, version(next + 1u));
            }
            while (digit(i + 1u)) ++i;
        }
        if (!number.empty()) break;
    }
    code = (code + number).substr(0u, kTcAiModelMost);
    while (!code.empty() && (code.back() == '.' || code.back() == '-')) code.pop_back();
    return code;
}

// What they have chosen for themselves: "BareMinimum", "ai_BareMinimum" and Qwen 4's "AI-QN4-BareMinimum" are all BareMinimum
inline std::string TcAiTag(const std::string& wish, const std::string& model) {
    std::string name;
    for (size_t i = TcClanEnd(wish); i < wish.size(); ++i) if (TcNameLetter(wish[i]) || wish[i] == '.') name.push_back(wish[i]);
    const auto drop = [&](const std::string& front) {
        if (front.size() < 2u || name.size() < front.size()) return false;
        for (size_t i = 0u; i < front.size(); ++i) if (TcCapital(name[i]) != front[i] && !(front[i] == '-' && name[i] == '_')) return false;
        name.erase(0u, front.size());
        return true;
    };
    const std::string code = TcAiModel(model) + '-';
    while (drop(kTcAiMark) || drop(code)) {}
    std::erase(name, '.');
    return name.empty() ? std::string("Player") : name.substr(0u, kTcAiTagMost);
}
inline std::string TcAiName(const std::string& wish, const std::string& model) {
    const std::string code = TcAiModel(model);
    return kTcAiMark + (code.empty() ? code : code + '-') + TcAiTag(wish, model);
}

// What people call them instead: CLAUDE and OPUS, QWEN, JEV
inline std::vector<std::string> TcAiCalled(const std::string& model) {
    std::vector<std::string> words(1u);
    for (const char c : TcModelsName(model)) {
        const char big = TcCapital(c);
        if (big >= 'A' && big <= 'Z') words.back().push_back(big);
        else if (!words.back().empty()) words.emplace_back();
    }
    words.resize(words[0] == "CLAUDE" && words.size() > 1u ? 2u : 1u); // "Large" and "Decision" are words like any other
    std::erase_if(words, [](const std::string& w) { return w.size() < 3u; });
    return words;
}

inline constexpr const char* kTcBotTags[] = {
#include "tc_bot_tags.inl"
};
inline constexpr uint32_t kTcBotTagCount = static_cast<uint32_t>(std::size(kTcBotTags));

// `set`: which of them are here, and in what order. 0 = always the same, for tests and pictures.
template <size_t N> void TcBotName(char (&out)[N], uint32_t i, uint32_t set) {
    static_assert(N >= 24u);
    constexpr uint32_t n = kTcBotTagCount;
    static constexpr uint32_t kSteps[] = { 211u, 313u, 419u, 523u, 617u, 727u, 829u, 937u }; // each of them reaches every tag
    static_assert([] { for (const uint32_t s : kSteps) if (n % s == 0u) return false; return n > 0u; }());
    uint32_t mix = set * 2654435761u;
    mix ^= mix >> 15;
    const uint32_t at = static_cast<uint32_t>((static_cast<uint64_t>(i % n) * kSteps[mix % std::size(kSteps)] + (mix >> 3)) % n);
    // With more players than tags some want to be somebody else
    static constexpr const char* kForms[] = { "%s", "Not%s", "%s_TTV", "Real%s", "xX%sXx", "%s_Jr", "Mc%s", "%s_II" };
    if (const uint32_t form = i / n; form < std::size(kForms)) std::snprintf(out, sizeof(out), kForms[form], kTcBotTags[at]);
    else std::snprintf(out, sizeof(out), "%s_%u", kTcBotTags[at], form);
}

// Clans of the bots: somebody of that name is always in the same one, or in none at all.
inline const char* TcBotClan(const char* name) {
    static constexpr const char* kClans[] = {
        "AFK", "LAG", "404", "NPC", "RIP", "L2P", "EZ", "GG", "KIA", "MIA", "DNF", "NOOB", "N00B", "CAMP", "56K", "1HP", "BRB", "WTF", "OMG", "LOL", "IDK",
        "MEH", "HUH", "NOPE", "OOPS", "YOLO", "RAGE", "QUIT", "SALT", "DEAD", "GONE", "LOST", "BUGS", "BETA", "NULL", "NAN", "ERR", "CTRL", "ESC", "DEL",
        "TAXI", "SOUP", "TACO", "BEER", "CAKE", "EGGS", "DUCK", "GOAT", "CRAB", "MEOW", "BONK", "YEET", "SUS", "HR", "DMV", "IRS", "RSVP", "TGIF", "ASAP",
        "FYI", "TLDR", "NSFW", "WIFI", "FAX", "NAPS", "ZZZ", "HAX", "BOT", "F2P", "P2W", "RNG", "OVER", "KNEE", "OUCH", "MOM", "DAD", "EX", "13", "42", "666",
    };
    uint32_t h = 2166136261u;
    for (const char* c = name; *c != '\0'; ++c) h = (h ^ static_cast<uint8_t>(*c)) * 16777619u;
    h ^= h >> 13;
    return h % 100u < 45u ? kClans[(h / 100u) % std::size(kClans)] : "";
}

// Every third of them had bought Premium and has the knife that came with it
inline bool TcBotHasPremium(const char* name) {
    uint32_t h = 2166136261u;
    for (const char* c = name; *c != '\0'; ++c) h = (h ^ static_cast<uint8_t>(*c)) * 16777619u;
    return ((h >> 7) ^ (h >> 19)) % 3u == 0u;
}

// ... and what four of them wear who really play together. These are the ones to watch out for.
inline const char* TcTeamClan(uint32_t team, uint32_t set) {   // team: the first of them in the match is 0, the next 1 ...
    static constexpr const char* kClans[] = { "PTFO", "1337", "DADS", "MOMS", "ACES", "GRIM", "DOOM", "STAB", "WOLF", "OMEN", "HUNT", "ZERO", "FEAR", "SWAT", "VIPS", "PAIN" };
    return kClans[(team + set * 5u) % std::size(kClans)];
}

} // namespace turncoat

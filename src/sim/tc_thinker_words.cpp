#include "tc_thinker_words.h"

#include "../core/tc_names.h"
#include "../core/game_state.h"
#include "map_spots.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <initializer_list>

namespace turncoat::sim {
namespace {

std::string Large(std::string_view t) {
    std::string s(t);
    for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}
bool Same(std::string_view a, std::string_view b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) { return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y)); });
}
bool IsSpace(char c) { return c == ' ' || c == '\t' || c == '\r'; }
std::string_view Trim(std::string_view t) {
    while (!t.empty() && (IsSpace(t.front()) || t.front() == ',' || t.front() == '.')) t.remove_prefix(1u);
    while (!t.empty() && (IsSpace(t.back()) || t.back() == ',' || t.back() == '.')) t.remove_suffix(1u);
    return t;
}

struct Token { std::string_view text; bool quoted = false; };

std::vector<Token> Tokens(std::string_view t) {
    std::vector<Token> out;
    for (size_t at = 0u; at < t.size();) {
        if (IsSpace(t[at]) || t[at] == ',') { ++at; continue; }
        if (t[at] == '"') {
            const size_t end = std::min(t.find('"', at + 1u), t.size());
            out.push_back({ t.substr(at + 1u, end - at - 1u), true });
            at = end + 1u;
            continue;
        }
        size_t end = at;
        while (end < t.size() && !IsSpace(t[end]) && t[end] != ',' && t[end] != '"') ++end;
        std::string_view w = t.substr(at, end - at);
        while (w.size() > 1u && (w.back() == '.' || w.back() == ')' || w.back() == '%')) w.remove_suffix(1u);
        while (w.size() > 1u && w.front() == '(') w.remove_prefix(1u);
        out.push_back({ w, false });
        at = end;
    }
    return out;
}

// "40", "40s", "40 %", "15m"; false: no number
bool Number(std::string_view w, float& out, char* unit = nullptr) {
    size_t k = 0u;
    while (k < w.size() && ((w[k] >= '0' && w[k] <= '9') || w[k] == '.')) ++k;
    if (k == 0u || w.size() - k > 1u) return false;
    if (k < w.size() && std::string_view("smSM%").find(w[k]) == std::string_view::npos) return false;
    out = std::strtof(std::string(w.substr(0u, k)).c_str(), nullptr);
    if (unit) *unit = k < w.size() ? static_cast<char>(std::tolower(static_cast<unsigned char>(w[k]))) : '\0';
    return true;
}

struct Verb { const char* word; WishDo does; };
constexpr Verb kVerbs[] = {
    { "go", WishDo::Go }, { "move", WishDo::Go }, { "run", WishDo::Go }, { "walk", WishDo::Walk }, { "sneak", WishDo::Walk }, { "mingle", WishDo::Mingle }, { "blend", WishDo::Mingle },
    { "stay", WishDo::Stay }, { "wait", WishDo::Stay }, { "hide", WishDo::Hide }, { "follow", WishDo::Follow }, { "stab", WishDo::Stab }, { "knife", WishDo::Stab },
    { "mine", WishDo::Mine }, { "claymore", WishDo::Mine }, { "host", WishDo::Host }, { "beacon", WishDo::Beacon }, { "look", WishDo::Look }, { "face", WishDo::Look },
    { "take", WishDo::Take }, { "attack", WishDo::Take }, { "capture", WishDo::Take }, { "hold", WishDo::Hold }, { "defend", WishDo::Hold }, { "guard", WishDo::Hold },
    { "fight", WishDo::Fight }, { "kill", WishDo::Fight }, { "free", WishDo::Fight }, { "revive", WishDo::Revive }, { "spot", WishDo::Spot }, { "throw", WishDo::Throw }, { "plant", WishDo::Plant },
    { "deploy", WishDo::Deploy }, { "spawn", WishDo::Deploy }, { "lights", WishDo::Lights }, { "light", WishDo::Lights }, { "power", WishDo::Lights }, { "cut", WishDo::Lights },
    { "switch", WishDo::Lights }, { "turn", WishDo::Lights }, { "ride", WishDo::Ride }, { "elevator", WishDo::Ride }, { "lift", WishDo::Ride }, { "escalator", WishDo::Ride }, { "use", WishDo::Use }, { "give", WishDo::Use }, { "place", WishDo::Use }, { "put", WishDo::Use },
    { "drop", WishDo::Use }, { "heal", WishDo::Use }, { "medkit", WishDo::Use }, { "resupply", WishDo::Use }, { "ammo", WishDo::Use }, { "sensor", WishDo::Use }, { "repair", WishDo::Use }, { "fix", WishDo::Use }, { "torch", WishDo::Use },
    { "rocket", WishDo::Use }, { "repeat", WishDo::Repeat },
};
constexpr char kAllVerbs[] = "go, walk, mingle, stay, hide, follow, stab, mine, host, beacon, look, take, hold, fight, revive, spot, throw, plant, deploy, lights, ride, use, repeat";

bool IsSquad(std::string_view w) {
    return w.size() >= 2u && w.size() <= 4u && (w[0] == 'S' || w[0] == 's') && std::all_of(w.begin() + 1, w.end(), [](char c) { return c >= '0' && c <= '9'; });
}

// The words that come before a name and say nothing: "go to B7", "stab the one at B4"
bool Filler(std::string_view w) {
    static constexpr const char* kWords[] = { "to", "at", "the", "a", "an", "in", "into", "on", "for", "of", "near", "around", "with", "up", "towards", "toward", "somebody", "someone", "one", "flag", "place", "please", "them", "and", "from", "my", "our", "big", "burning", "wrecked", "derailed" };
    return std::any_of(std::begin(kWords), std::end(kWords), [&](const char* f) { return Same(w, f); });
}

bool OneOf(std::string_view w, std::initializer_list<const char*> of) {
    return std::any_of(of.begin(), of.end(), [&](const char* o) { return Same(w, o); });
}

// What there may be several of on a map, told apart by their numbers: ESCALATOR2 (tc_thinkers_spots.inl)
bool Numbered(std::string_view name) { return OneOf(name, { "elevator", "lift", "escalator", "stairs", "stair", "staircase", "stairwell", "door", "exit", "entrance", "house", "building", "fire", "wreck", "train", "bus", "car", "truck", "tank", "helicopter", "plane" }); }

// What a kit has got for others, or to leave behind
const char* ThingCalled(std::string_view w) {
    if (OneOf(w, { "medkit", "medkits", "med", "medpack", "health", "heal", "healing", "first-aid" })) return "MEDKIT";
    if (OneOf(w, { "ammo", "ammunition", "ammobox", "resupply", "magazines", "bullets" })) return "AMMO";
    if (OneOf(w, { "sensor", "sensors", "t-ugs", "tugs", "motion" })) return "SENSOR";
    if (OneOf(w, { "beacon", "radio" })) return "BEACON";
    if (OneOf(w, { "claymore", "claymores", "mine", "mines" })) return "CLAYMORE";
    if (OneOf(w, { "torch", "repair", "repairs", "fix", "weld" })) return "TORCH";
    if (OneOf(w, { "rocket", "rockets", "launcher", "rpg", "smaw", "missile" })) return "ROCKET";
    return nullptr;
}

// Written in a hurry: one letter wrong, missing, too many or in the wrong place, in a long word two
bool Nearly(std::string_view a, std::string_view b) {
    constexpr size_t kMost = 16u;
    const size_t n = a.size(), m = b.size(), allowed = m >= 8u ? 2u : (m >= 5u ? 1u : 0u);
    if (allowed == 0u || n > kMost || m > kMost || n + allowed < m || m + allowed < n) return Same(a, b);
    size_t d[kMost + 1u][kMost + 1u];
    const auto low = [](char c) { return std::tolower(static_cast<unsigned char>(c)); };
    for (size_t i = 0u; i <= n; ++i) for (size_t k = 0u; k <= m; ++k) {
        if (i == 0u || k == 0u) { d[i][k] = i + k; continue; }
        d[i][k] = std::min({ d[i - 1u][k] + 1u, d[i][k - 1u] + 1u, d[i - 1u][k - 1u] + (low(a[i - 1u]) == low(b[k - 1u]) ? 0u : 1u) });
        if (i > 1u && k > 1u && low(a[i - 1u]) == low(b[k - 2u]) && low(a[i - 2u]) == low(b[k - 1u])) d[i][k] = std::min(d[i][k], d[i - 2u][k - 2u] + 1u);
    }
    return d[n][m] <= allowed;
}

// Word by word, as somebody writes in a chat
template <typename Fn> void EachWord(std::string_view text, Fn&& fn) {
    const auto letter = [](char c) { return std::isalpha(static_cast<unsigned char>(c)) != 0; };
    for (size_t at = 0u; at < text.size();) {
        size_t end = at;
        while (end < text.size() && letter(text[end])) ++end;
        if (end > at) fn(text.substr(at, end - at));
        at = end + 1u;
    }
}

// The same with numbers and "don't" in one piece, to look at more than one at a time
std::vector<std::string_view> WordsOf(std::string_view text) {
    std::vector<std::string_view> words;
    for (size_t at = 0u; at < text.size();) {
        size_t end = at;
        while (end < text.size() && (std::isalnum(static_cast<unsigned char>(text[end])) != 0 || text[end] == '\'')) ++end;
        if (end > at) words.push_back(text.substr(at, end - at));
        at = end + 1u;
    }
    return words;
}

// "go A" is the flag, "go to a quiet place" is not
bool FlagA(const std::vector<Token>& t, size_t k) {
    if (!Same(t[k].text, "a")) return false;
    if (t[k].text == "A" || k + 1u >= t.size()) return true;
    float n = 0.0f;
    return Number(t[k + 1u].text, n) || OneOf(t[k + 1u].text, { "by", "via", "through", "facing", "against", "odds", "if", "eyes", "witnesses", "standing", "still", "idle", "for", "with", "from" });
}

// One step: "stab T9 if odds 60 eyes 0"
void ReadWish(std::string_view part, uint8_t when, ThinkerWords& out) {
    const std::vector<Token> t = Tokens(part);
    if (t.empty()) return;
    Wish w;
    w.when = when;
    size_t k = 0u;
    while (k < t.size() && IsSquad(t[k].text)) w.squads.push_back(Large(t[k++].text));
    if (k < t.size() && w.squads.empty() && (Same(t[k].text, "order") || Same(t[k].text, "squad"))) { // a leader to the squad
        w.squads.push_back("SQUAD");
        ++k;
    }
    if (k < t.size() && w.squads.empty() && Same(t[k].text, "all") && k + 1u < t.size()) { w.squads.push_back("ALL"); ++k; }
    if (k >= t.size()) { out.wrong.push_back("what should they do in \"" + PlainText(part, 60u) + "\"?"); return; }
    for (const Verb& v : kVerbs) if (Same(t[k].text, v.word)) w.does = v.does;
    if (w.does == WishDo::Nothing) {
        out.wrong.push_back("I don't know \"" + PlainText(t[k].text, 24u) + "\". Verbs: " + kAllVerbs);
        return;
    }
    if (w.does == WishDo::Go && Same(t[k].text, "run") && k + 1u >= t.size()) { out.found_out = static_cast<int>(FoundOutHabit::Run); return; }
    if (Same(t[k].text, "cut")) w.what = "OFF";
    if ((w.does == WishDo::Go || w.does == WishDo::Walk || w.does == WishDo::Take) && k + 1u < t.size() && !t[k + 1u].quoted && OneOf(t[k + 1u].text, { "up", "upstairs", "down", "downstairs" })) {
        w.does = WishDo::Ride; // "go up the elevator", "walk down STAIRS3"
    } else if (w.does == WishDo::Ride && !Same(t[k].text, "ride")) {
        w.at = Same(t[k].text, "escalator") ? "ESCALATOR" : "ELEVATOR";
    }
    if (w.does == WishDo::Use) if (const char* const thing = ThingCalled(t[k].text)) w.what = thing;
    ++k;
    enum class Next : uint8_t { At, By, Odds, Eyes } next = Next::At;
    std::string* named = &w.at;
    for (; k < t.size(); ++k) {
        const std::string_view x = t[k].text;
        float n = 0.0f;
        char unit = '\0';
        if (w.does == WishDo::Lights) { // "cut the power in the ticket hall", "turn the lights on the platform off": a hall may have a name of two words
            if (!t[k].quoted && OneOf(x, { "off", "out", "down" })) w.what = "OFF";
            else if (!t[k].quoted && OneOf(x, { "on", "back" })) w.what = w.what.empty() ? "ON" : w.what;
            else if ((t[k].quoted || FlagA(t, k) || (!Filler(x) && !Number(x, n) && !OneOf(x, { "lights", "light", "power", "electricity", "current", "switch", "box", "by" }))) && w.at.size() + x.size() < 40u) w.at += (w.at.empty() ? "" : " ") + Large(x);
            continue;
        }
        if (w.does == WishDo::Use && !t[k].quoted && w.what.empty()) { // "give medkit to CALLER", "place a sensor at B7"
            if (const char* const thing = ThingCalled(x)) { w.what = thing; continue; }
        } else if (w.does == WishDo::Use && !t[k].quoted && OneOf(x, { "kit", "pack", "box", "bag", "sensor", "beacon", "mine", "down", "me" })) {
            continue;
        }
        if (w.does == WishDo::Ride && !t[k].quoted && OneOf(x, { "up", "upstairs", "down", "downstairs" })) { w.what = std::tolower(static_cast<unsigned char>(x[0])) == 'u' ? "UP" : "DOWN"; continue; }
        if (!t[k].quoted && (Same(x, "by") || Same(x, "via") || Same(x, "through") || Same(x, "facing") || Same(x, "against"))) { next = Next::By; continue; }
        if (!t[k].quoted && (Same(x, "odds") || Same(x, "if"))) { if (Same(x, "odds")) next = Next::Odds; continue; }
        if (!t[k].quoted && (Same(x, "eyes") || Same(x, "witnesses"))) { next = Next::Eyes; continue; }
        if (!t[k].quoted && (Same(x, "standing") || Same(x, "still") || Same(x, "idle"))) { w.standing = true; continue; }
        if (!t[k].quoted && (Same(x, "frag") || Same(x, "smoke") || Same(x, "grenade"))) { w.what = Same(x, "smoke") ? "SMOKE" : "FRAG"; continue; }
        if (!t[k].quoted && Number(x, n, &unit)) {
            if (next == Next::At && unit == '\0' && Numbered(*named)) *named += std::to_string(static_cast<int>(n)); // "the escalator 2"
            else if (next == Next::Odds) w.odds = std::clamp(static_cast<int>(n), 0, 100);
            else if (next == Next::Eyes) w.eyes = std::clamp(static_cast<int>(n), 0, 99);
            else if (unit != 'm') w.secs = std::clamp(n, 0.0f, 600.0f);
            next = Next::At;
            continue;
        }
        if (!t[k].quoted && !FlagA(t, k) && (Filler(x) || OneOf(x, { "seconds", "sec", "s", "least", ">=", "<=", "<", ">" }))) continue;
        if (Same(x, "none") && next == Next::Eyes) { w.eyes = 0; next = Next::At; continue; }
        std::string& to = next == Next::By || (!w.at.empty() && (w.does == WishDo::Stab || w.does == WishDo::Fight)) ? w.by : w.at; // "stab any at B4"
        if (w.does == WishDo::Ride && &to == &w.at && to == Large(x)) continue;
        if (!to.empty()) { out.wrong.push_back("\"" + PlainText(x, 24u) + "\" in \"" + PlainText(part, 60u) + "\" is one word too many"); continue; }
        to = Large(x);
        named = &to;
        next = Next::At;
    }
    if (w.at == "ANYBODY" || w.at == "ANYONE" || w.at == "NEAREST" || w.at == "CLOSEST") w.at = "ANY";
    if (w.does == WishDo::Lights && w.what.empty()) w.what = "OFF";
    if (w.does == WishDo::Use && w.what.empty()) { out.wrong.push_back("use what? medkit, ammo, sensor, beacon or claymore"); return; }
    out.wishes.push_back(std::move(w));
}

void ReadWishes(std::string_view part, ThinkerWords& out) {
    // Steps, one after the other: "mine here, then stab any, else hide"
    uint8_t when = 0u;
    size_t from = 0u;
    bool quoted = false;
    for (size_t at = 0u; at <= part.size(); ++at) {
        if (at < part.size() && part[at] == '"') quoted = !quoted;
        const bool end = at == part.size();
        uint8_t next = 0u;
        size_t skip = 0u;
        if (!end && !quoted && at + 4u <= part.size() && (at == 0u || IsSpace(part[at - 1u]) || part[at - 1u] == ',') && (at + 4u == part.size() || IsSpace(part[at + 4u]))) {
            if (Same(part.substr(at, 4u), "then")) { next = 1u; skip = 4u; }
            else if (Same(part.substr(at, 4u), "else")) { next = 2u; skip = 4u; }
        }
        if (!end && skip == 0u) continue;
        const std::string_view step = Trim(part.substr(from, at - from));
        if (!step.empty()) ReadWish(step, when, out);
        if (end) break;
        when = next;
        from = at + skip;
        at = from - 1u;
    }
}

void ReadWakes(std::string_view part, ThinkerWords& out) {
    static constexpr struct { const char* word; uint32_t bit; } kWakes[] = {
        { "stab", ThinkerWords::kStab }, { "kill", ThinkerWords::kStab }, { "claymore", ThinkerWords::kMine }, { "mine", ThinkerWords::kMine }, { "hit", ThinkerWords::kHit }, { "hurt", ThinkerWords::kHit },
        { "checked", ThinkerWords::kChecked }, { "done", ThinkerWords::kDone }, { "order", ThinkerWords::kDone }, { "chat", ThinkerWords::kChat }, { "seen", ThinkerWords::kSeen }, { "enemy", ThinkerWords::kSeen },
        { "flag", ThinkerWords::kFlags }, { "flags", ThinkerWords::kFlags }, { "spy", ThinkerWords::kSpy }, { "down", ThinkerWords::kDown }, { "dead", ThinkerWords::kDown },
        { "everything", 0xFFFFFFFFu }, { "all", 0xFFFFFFFFu },
    };
    out.wakes_said = true;
    const std::vector<Token> t = Tokens(part);
    for (size_t k = 0u; k < t.size(); ++k) {
        float n = 0.0f;
        char unit = '\0';
        if (Same(t[k].text, "found")) { out.wakes |= ThinkerWords::kFoundOut; continue; }
        if (Same(t[k].text, "close") || Same(t[k].text, "within")) {
            if (k + 1u < t.size() && Number(t[k + 1u].text, n)) { out.wake_near = std::clamp(n, 1.0f, 60.0f); ++k; }
            else out.wake_near = 15.0f;
            continue;
        }
        if (Number(t[k].text, n, &unit)) { out.wake_s = std::clamp(n, 1.0f, 600.0f); continue; }
        if (Same(t[k].text, "out") || Same(t[k].text, "nothing") || Same(t[k].text, "only") || Same(t[k].text, "or") || Same(t[k].text, "after") || Same(t[k].text, "in") || Filler(t[k].text)) continue;
        const auto it = std::find_if(std::begin(kWakes), std::end(kWakes), [&](const auto& w) { return Same(t[k].text, w.word); });
        if (it == std::end(kWakes)) out.wrong.push_back("wake: I don't know \"" + PlainText(t[k].text, 24u) + "\". Known: found out, stab, claymore, hit, checked, done, chat, seen, flags, close 15m, 40s, everything");
        else out.wakes |= it->bit;
    }
}

// "strike: odds 60 eyes 0", "found out: run". False: no such habit
bool ReadHabit(std::string_view key, std::string_view what, ThinkerWords& out) {
    const std::vector<Token> t = Tokens(what);
    const auto has = [&](std::initializer_list<const char*> words) {
        return std::any_of(t.begin(), t.end(), [&](const Token& x) { return std::any_of(words.begin(), words.end(), [&](const char* w) { return Same(x.text, w); }); });
    };
    if (Same(key, "wake") || Same(key, "wake me") || Same(key, "wake when") || Same(key, "wake on")) { ReadWakes(what, out); return true; }
    if (Same(key, "strike")) {
        if (has({ "never", "no", "off", "not" })) { out.strike = 0; return true; }
        out.strike = 1;
        for (size_t k = 0u; k + 1u < t.size(); ++k) {
            float n = 0.0f;
            if (!Number(t[k + 1u].text, n)) continue;
            if (Same(t[k].text, "odds")) out.strike_odds = std::clamp(static_cast<int>(n), 0, 100);
            if (Same(t[k].text, "eyes")) out.strike_eyes = std::clamp(static_cast<int>(n), 0, 99);
        }
        return true;
    }
    if (Same(key, "found out") || Same(key, "found")) {
        if (has({ "run", "away", "flee" })) out.found_out = static_cast<int>(FoundOutHabit::Run);
        else if (has({ "fight", "stab", "attack" })) out.found_out = static_cast<int>(FoundOutHabit::Fight);
        else if (has({ "hide" })) out.found_out = static_cast<int>(FoundOutHabit::Hide);
        else out.wrong.push_back("found out: hide, run or fight");
        return true;
    }
    if (Same(key, "checked")) {
        if (has({ "still", "stay", "stand", "calm" })) out.corner = 0;
        else if (has({ "corner", "away", "hide", "leave", "run" })) out.corner = 1;
        else out.wrong.push_back("checked: corner or still");
        return true;
    }
    if (Same(key, "after stab") || Same(key, "after")) {
        if (has({ "stay", "next", "on", "nothing", "again" })) out.after_hides = 0;
        else if (has({ "hide", "away", "leave", "slip" })) out.after_hides = 1;
        else out.wrong.push_back("after stab: hide or stay");
        return true;
    }
    if (Same(key, "comrades") || Same(key, "guests")) {
        if (has({ "host", "hosting", "called" })) out.picky = 1;
        else if (has({ "anytime", "always", "yes" })) out.picky = 0;
        else out.wrong.push_back("comrades: anytime or host");
        return true;
    }
    if (Same(key, "join") || Same(key, "join when")) {
        float n = 0.0f;
        for (const Token& x : t) if (Number(x.text, n)) out.join_behind = std::clamp(static_cast<int>(n), 0, 100);
        if (out.join_behind < 0) out.wrong.push_back("join: behind 30%");
        return true;
    }
    return false;
}

// "join as spy, tag MaximumEffort, model Claude Opus 5.6, effort max, for the RU". What they are called with it: TcAiName
void ReadJoin(std::string_view part, ThinkerWords& out) {
    out.join = true;
    size_t from = 0u;
    bool quoted = false, job = false;
    for (size_t at = 0u; at <= part.size(); ++at) {
        if (at < part.size() && part[at] == '"') quoted = !quoted;
        if (at < part.size() && (part[at] != ',' || quoted)) continue;
        std::string_view p = Trim(part.substr(from, at - from));
        from = at + 1u;
        const auto word = [&] {
            const size_t end = std::min(p.find_first_of(" \t:="), p.size());
            const std::string_view w = p.substr(0u, end);
            p = Trim(p.substr(std::min(end + 1u, p.size())));
            while (!p.empty() && (p.front() == ':' || p.front() == '=')) p = Trim(p.substr(1u));
            return w;
        };
        while (!p.empty()) {
            const std::string_view w = word();
            const auto rest = [&](size_t longest) {
                std::string_view r = p;
                if (r.size() >= 2u && r.front() == '"') r = r.substr(1u, std::min(r.find('"', 1u), r.size()) - 1u);
                p = {};
                return PlainText(r, longest);
            };
            if (Same(w, "tag") || Same(w, "name") || Same(w, "gamertag")) out.who.tag = rest(40u);
            else if (Same(w, "model")) out.who.model = rest(40u);
            else if (Same(w, "effort")) out.who.effort = rest(16u);
            else if (Same(w, "us") || Same(w, "usmc")) out.who.team = 1u;
            else if (Same(w, "ru") || Same(w, "russians")) out.who.team = 2u;
            else if (Same(w, "as") || Same(w, "for") || Filler(w)) continue;
            else {
                for (size_t j = 0u; j < std::size(kThinkerJobs); ++j) if (Same(w, kThinkerJobs[j])) { out.who.job = static_cast<ThinkerJob>(j); job = out.job_said = true; }
                if (!job) out.wrong.push_back("join as comrade, spy, soldier, leader or commander, not \"" + PlainText(w, 24u) + "\"");
            }
        }
    }
}

} // namespace

int KitCalled(std::string_view word) {
    static constexpr struct { const char* word; KitId kit; } kKits[] = {
        { "assault", KitId::Assault }, { "rifleman", KitId::Assault }, { "medic", KitId::Medic }, { "doc", KitId::Medic }, { "doctor", KitId::Medic }, { "healer", KitId::Medic }, { "corpsman", KitId::Medic },
        { "support", KitId::Support }, { "gunner", KitId::Support }, { "gunnie", KitId::Support }, { "gunny", KitId::Support }, { "lmg", KitId::Support },
        { "engineer", KitId::AntiTank }, { "engi", KitId::AntiTank }, { "engy", KitId::AntiTank }, { "antitank", KitId::AntiTank }, { "rockets", KitId::AntiTank },
        { "recon", KitId::Sniper }, { "sniper", KitId::Sniper }, { "scout", KitId::Sniper }, { "marksman", KitId::Sniper },
    };
    for (const auto& k : kKits) if (Same(word, k.word)) return static_cast<int>(k.kit);
    for (const auto& k : kKits) if (Nearly(word, k.word)) return static_cast<int>(k.kit);
    return -1;
}

namespace {

// "I need a med kit", "throw me a medic kit", "drop your health kit": that is something to be used, and no kit to come back with. k: where "kit" stands
bool FirstAid(const std::vector<std::string_view>& words, size_t k) {
    const std::string_view before = k > 0u ? words[k - 1u] : std::string_view{};
    if (OneOf(before, { "med", "medical", "health", "aid", "healing" })) return true;
    return Same(before, "medic") && std::any_of(words.begin(), words.end(), [](std::string_view w) { return OneOf(w, { "throw", "drop", "toss", "give", "gimme", "need", "put", "place", "lay", "leave", "down", "here", "me" }); });
}

// "Medic!", "I need a medic", "any medic around?"
bool CallsMedic(const std::vector<std::string_view>& words) {
    for (size_t k = 0u; k < words.size(); ++k) {
        if (!OneOf(words[k], { "medic", "medics", "doc", "doctor" })) continue;
        size_t from = k;
        while (from > 0u && OneOf(words[from - 1u], { "a", "an", "the", "our", "some", "any", "another" })) --from;
        if (k > 0u && Same(words[k - 1u], "any")) return true;
        if (from > 0u && OneOf(words[from - 1u], { "need", "needs", "want", "wants", "gimme", "get", "send", "call" })) return true;
        if (k == 0u && (words.size() == 1u || OneOf(words[1], { "please", "pls", "plz", "here", "now", "medic", "over", "to", "at", "i'm", "im", "i" }))) return true;
    }
    return false;
}

} // namespace

bool KitsMeant(std::string_view text) {
    bool about = false;
    EachWord(text, [&](std::string_view w) { about = about || OneOf(w, { "kit", "kits", "class", "loadout", "machinegun" }) || KitCalled(w) >= 0; });
    return about;
}

bool KitWanted(std::string_view text) {
    const std::vector<std::string_view> words = WordsOf(text);
    for (size_t k = 0u; k < words.size(); ++k) {
        if (OneOf(words[k], { "class", "loadout" }) || (OneOf(words[k], { "kit", "kits" }) && !FirstAid(words, k))) return true;
        if (KitCalled(words[k]) < 0) continue;
        const std::string_view next = k + 1u < words.size() ? words[k + 1u] : std::string_view{};
        if (OneOf(words[k], { "support", "scout" }) && !next.empty() && !OneOf(next, { "and", "next", "please", "now", "then", "when", "this" })) continue; // "go support B"
        size_t from = k;
        bool to = false; // "go to the medic"
        while (from > 0u && OneOf(words[from - 1u], { "as", "a", "an", "back", "with", "our", "to", "the", "into", "my" })) to = OneOf(words[--from], { "to", "the", "into", "my", "our" }) || to;
        if (from == 0u) continue;
        const std::string_view verb = words[from - 1u];
        if (OneOf(verb, { "be", "become", "play", "respawn", "spawn", "come", "switch", "change", "swap" }) || (!to && OneOf(verb, { "go", "stay" }))) return true;
    }
    return false;
}

int SpecCalled(std::string_view w) {
    static constexpr struct { const char* word; int spec; } kSpecs[] = {
        { "other", 0 }, { "others", 0 }, { "another", 0 }, { "different", 0 }, { "sprint", 1 }, { "sprnt", 1 }, { "speed", 1 }, { "ammo", 2 }, { "ammunition", 2 }, { "flak", 3 }, { "explosives", 4 }, { "explosive", 4 },
        { "expl", 4 }, { "suppression", 5 }, { "supr", 5 }, { "cover", 6 }, { "covr", 6 }, { "resistance", 6 }, { "grenades", 7 }, { "grenade", 7 }, { "frag", 7 }, { "frags", 7 }, { "nades", 7 },
    };
    for (const auto& k : kSpecs) if (Same(w, k.word)) return k.spec;
    return -1;
}

bool SpecsMeant(std::string_view text) {
    const std::vector<std::string_view> words = WordsOf(text);
    const auto word = [&](size_t k) { return k < words.size() ? words[k] : std::string_view{}; };
    bool nobody = false, others = false, not_ = false, has = false; // "one that nobody else has", "what the others are not using"
    for (size_t k = 0u; k < words.size(); ++k) {
        if (OneOf(words[k], { "spec", "specs", "flak", "perk", "perks", "bonus", "bonuses", "specialty", "specialties", "speciality", "specialities" }) || Nearly(words[k], "specialization")) return true;
        if (OneOf(words[k], { "special", "extra" }) && (Same(word(k + 1u), "sprint") || Same(word(k + 1u), "selection"))) return true;
        nobody = nobody || (Same(word(k + 1u), "else") && OneOf(words[k], { "nobody", "noone", "one" }));
        others = others || Same(words[k], "others");
        not_ = not_ || OneOf(words[k], { "not", "aren't", "arent", "don't", "dont" });
        has = has || OneOf(words[k], { "has", "have", "use", "uses", "using", "got", "took", "picked" });
        // "Take ammo", "swap your sprint for grenades"; but "take cover", "use your grenades" and "take ammo to B" are something to do
        const bool swaps = OneOf(words[k], { "switch", "change", "swap", "choose", "select", "pick", "equip" });
        if (!swaps && !OneOf(words[k], { "take", "use" })) continue;
        size_t at = k + 1u;
        while (OneOf(word(at), { "to", "your", "the", "squad", "for", "from", "into", "a" })) ++at;
        const int spec = SpecCalled(word(at));
        if (spec == 1 || (spec > 1 && (swaps || (Same(words[k], "take") && spec != 6)) && !OneOf(word(at + 1u), { "to", "from", "box", "over" }))) return true;
    }
    return (nobody || (others && not_)) && has && FlagsMeant(text).empty() && !KitsMeant(text) && ThingMeant(text).empty() && SpotsMeant(text) == 0u;
}

Lesson LessonIn(std::string_view text) {
    const std::vector<std::string_view> words = WordsOf(text);
    const auto word = [&](size_t k) { return k < words.size() ? words[k] : std::string_view{}; };
    for (size_t k = 0u; k < std::min<size_t>(words.size(), 8u); ++k) { // it stands at the beginning, after a name and "please"
        const bool told = k > 0u && OneOf(word(k - 1u), { "you", "i", "we", "they", "to", "can", "not", "if", "don't", "dont", "can't", "cant" }); // "do you remember"
        const size_t end = static_cast<size_t>(words[k].data() - text.data()) + words[k].size();
        const bool marked = end < text.size() && text[end] == ':';
        size_t from = 0u;
        if (OneOf(word(k), { "remember", "memorize", "memorise" }) && !told) from = k + 1u;
        else if (OneOf(word(k), { "note", "learn" }) && !told && (marked || OneOf(word(k + 1u), { "that", "this", "down" }))) from = k + 1u;
        else if (OneOf(word(k), { "don't", "dont", "not", "never" }) && Same(word(k + 1u), "forget") && !Same(word(k + 2u), "to")) from = k + 2u; // "don't forget to ..." is for now
        else if (Same(word(k), "keep") && Same(word(k + 1u), "in") && Same(word(k + 2u), "mind")) from = k + 3u;
        if (from == 0u) continue;
        while (OneOf(word(from), { "that", "this", "down" })) ++from;
        Lesson lesson;
        lesson.to_do = Same(word(from), "to");
        from += lesson.to_do ? 1u : 0u;
        if (from + 1u >= words.size()) return {};
        lesson.text = PlainText(text.substr(static_cast<size_t>(words[from].data() - text.data())), kLessonMost);
        return lesson.text.size() < 8u || lesson.text.back() == '?' ? Lesson{} : lesson;
    }
    return {};
}

bool ForgetsThat(std::string_view text) {
    const std::vector<std::string_view> words = WordsOf(text);
    for (size_t k = 1u; k < words.size(); ++k) {
        if (OneOf(words[k - 1u], { "forget", "scratch" }) && OneOf(words[k], { "that", "it", "this" })) return k < 2u || !OneOf(words[k - 2u], { "not", "never", "don't", "dont" });
    }
    return false;
}

std::string FlagsMeant(std::string_view text) {
    const std::vector<std::string_view> words = WordsOf(text);
    std::string flags;
    for (size_t k = 0u; k < words.size(); ++k) {
        if (words[k].size() != 1u) continue;
        const char f = static_cast<char>(std::toupper(static_cast<unsigned char>(words[k][0])));
        if (f < 'A' || f > 'H' || flags.find(f) != std::string::npos) continue;
        const std::string_view before = k > 0u ? words[k - 1u] : std::string_view{}, after = k + 1u < words.size() ? words[k + 1u] : std::string_view{};
        const bool led = OneOf(before, { "to", "at", "flag", "station", "on", "near", "from", "take", "hold", "defend", "attack", "flank", "around", "behind", "reach", "for", "of", "into", "towards", "and", "or", "between",
                                         "go", "push", "cap", "capture", "rush", "hit", "retake", "secure", "protect", "guard", "clear", "assault" });
        if (words[k][0] != f && !led) continue;
        // "to a quiet place", "A sniper sits there": that is no flag
        if (f == 'A' && !after.empty() && !OneOf(before, { "flag", "station" }) &&
            !OneOf(after, { "and", "or", "by", "from", "via", "with", "is", "are", "through", "over", "if", "when", "while", "because", "where", "but", "to", "first", "flag", "never", "always", "the", "they", "we", "at", "on" })) continue;
        flags += f;
    }
    return flags;
}

std::string FlagsAt(std::string_view text) {
    const std::vector<std::string_view> words = WordsOf(text);
    const std::string flags = FlagsMeant(text);
    std::string at;
    for (size_t k = 0u; k < words.size(); ++k) {
        const char f = words[k].size() == 1u ? static_cast<char>(std::toupper(static_cast<unsigned char>(words[k][0]))) : '\0';
        if (f == '\0' || flags.find(f) == std::string::npos || at.find(f) != std::string::npos) continue;
        for (size_t back = 1u; back <= std::min<size_t>(k, 4u); ++back) { // "near B", "next to the flag B"
            if (OneOf(words[k - back], { "at", "near", "by", "behind", "around", "beside", "next", "close", "inside", "outside", "of" })) { at += f; break; }
            if (!OneOf(words[k - back], { "to", "the", "flag", "station" })) break;
        }
    }
    return at;
}

std::string ThingMeant(std::string_view text) {
    const std::vector<std::string_view> words = WordsOf(text);
    const auto word = [&](size_t k) { return k < words.size() ? words[k] : std::string_view{}; };
    for (size_t k = 0u; k < words.size(); ++k) {
        const std::string_view w = words[k], next = word(k + 1u);
        const bool me = OneOf(next, { "me", "us" }), am = k > 0u && OneOf(words[k - 1u], { "i'm", "im", "am", "we're" });
        if ((OneOf(w, { "patch", "fix" }) && me) || (am && OneOf(w, { "hurt", "bleeding", "wounded", "dying" }))) return "MEDKIT";
        if (OneOf(w, { "medic", "medical", "med", "meds", "health" }) && OneOf(next, { "box", "boxes", "bag", "bags", "pack", "packs", "crate", "crates", "pouch", "station" })) return "MEDKIT";
        if (OneOf(w, { "kit", "kits" }) && FirstAid(words, k)) return "MEDKIT";
        if (const char* const t = ThingCalled(w)) return t;
    }
    return CallsMedic(words) ? "MEDKIT" : "";
}

bool HelpMeant(std::string_view text) {
    const std::vector<std::string_view> words = WordsOf(text);
    for (size_t k = 0u; k < words.size(); ++k) {
        const std::string_view next = k + 1u < words.size() ? words[k + 1u] : std::string_view{};
        if (OneOf(words[k], { "revive", "rez", "res", "paddles", "defib", "defibs", "defibrillator" })) return true;
        if (OneOf(words[k], { "pick", "get", "help", "zap", "raise", "bring" }) && Same(next, "me") && (Same(words[k], "zap") || (k + 2u < words.size() && OneOf(words[k + 2u], { "up", "back" })))) return true;
    }
    return false;
}

bool LightsMeant(std::string_view text) {
    const std::vector<std::string_view> words = WordsOf(text);
    const auto word = [&](size_t k) { return k < words.size() ? words[k] : std::string_view{}; };
    for (size_t k = 0u; k < words.size(); ++k) {
        const std::string_view w = words[k], next = word(k + 1u), before = k > 0u ? words[k - 1u] : std::string_view{};
        if (OneOf(w, { "lights", "lamp", "lamps", "electricity", "electric", "electrical", "electrics", "dark", "darkness", "blackout", "breaker", "breakers", "fuse", "fuses", "fusebox", "switchbox", "powerbox", "bulb", "bulbs" })) return true;
        if (Same(w, "power") && !OneOf(before, { "fire", "more" }) && !OneOf(next, { "up", "through" })) return true;
        if (Same(w, "light") && !OneOf(next, { "them", "em", "him", "her", "it", "up", "machine", "weapon", "weapons" })) return true; // "light them up"
        if (Same(w, "switch") && (OneOf(before, { "the", "power" }) || OneOf(next, { "box", "boxes", "off", "on" }) || (OneOf(next, { "it", "them", "that" }) && OneOf(word(k + 2u), { "off", "on", "back", "out" })))) return true; // not "switch to B"
    }
    return false;
}

namespace {

// Not now, not at all, or they want to know something: whatever it is, somebody has to think about it
bool Tells(const std::vector<std::string_view>& words) {
    for (size_t k = 0u; k < words.size(); ++k) {
        const std::string_view w = words[k], next = k + 1u < words.size() ? words[k + 1u] : std::string_view{};
        if (OneOf(w, { "never", "stop", "won't", "wont", "when", "if", "unless", "until", "while", "after", "before", "because", "since", "was", "were", "went", "did", "didn't", "didnt", "remember", "took", "stole", "saw", "found", "sorry" })) return true;
        if (OneOf(w, { "don't", "dont", "not" }) && !OneOf(next, { "have", "got", "enough", "much", "many" })) return true;
        if (k < 3u && OneOf(w, { "why", "what", "what's", "whats", "how", "where", "which" })) return true;
        if (k < 3u && OneOf(w, { "who", "who's", "whos" }) && !OneOf(next, { "has", "have", "got", "can" })) return true;
    }
    return false;
}

} // namespace

namespace {

// On or off, as far as these words say so. "The lights are out" is no order
LightsWish Switched(const std::vector<std::string_view>& words) {
    const auto word = [&](size_t k) { return k < words.size() ? words[k] : std::string_view{}; };
    const auto light = [](std::string_view w) { return OneOf(w, { "light", "lights", "lamp", "lamps", "power", "electricity", "current", "breaker", "breakers", "fuse", "fuses", "bulbs" }); };
    bool off = false, on = false, other = false, wants = false;
    for (size_t k = 0u; k < words.size(); ++k) {
        const std::string_view w = words[k], next = word(k + 1u), before = k > 0u ? words[k - 1u] : std::string_view{};
        if (OneOf(w, { "i'll", "i'm", "im", "i've", "we're", "we'll", "they", "they're", "he", "she", "it's", "its" })) return LightsWish::Unclear;
        if (OneOf(w, { "i", "we" }) && !OneOf(next, { "want", "need", "would", "said", "told", "asked" }) && !OneOf(before, { "can", "could" })) return LightsWish::Unclear;
        const bool at_them = light(next) || light(word(k + 2u)) || light(word(k + 3u));
        const bool is_so = OneOf(before, { "are", "is", "still", "stay", "went", "watch", "look", "find", "get" });
        off = off || ((Same(w, "off") || (Same(w, "out") && !Same(next, "of"))) && !is_so) || (OneOf(w, { "cut", "kill", "shut", "disable", "douse", "smash" }) && at_them) || Same(w, "blackout") ||
            (Same(w, "down") && (light(before) || OneOf(before, { "shut", "turn" }))) || (OneOf(w, { "dark", "darkness" }) && wants && !OneOf(before, { "so", "too", "very", "really", "pretty" }));
        on = on || Same(w, "restore") || (Same(w, "on") && (light(before) || OneOf(before, { "turn", "switch", "put", "get", "back", "them", "it", "that" }))) || (Same(w, "back") && (light(before) || OneOf(before, { "them", "it" }) || at_them));
        other = other || Same(w, "switch") || (OneOf(w, { "hit", "flip", "pull", "press", "use", "get" }) && (at_them || OneOf(next, { "the", "that" })));
        wants = wants || OneOf(w, { "make", "want", "need", "get", "keep", "go" });
    }
    return off ? LightsWish::Off : (on ? LightsWish::On : (other ? LightsWish::Other : LightsWish::Unclear));
}

} // namespace

bool OnlyTalks(std::string_view text) {
    const std::vector<std::string_view> words = WordsOf(text);
    const auto word = [&](size_t k) { return k < words.size() ? words[k] : std::string_view{}; };
    bool glad = false, wants = false;
    for (size_t k = 0u; k < words.size(); ++k) {
        const std::string_view w = words[k], next = word(k + 1u);
        if (OneOf(w, { "thanks", "thank", "thx", "ty", "cheers" }) && (Same(next, "for") || Same(word(k + 2u), "for"))) return true;
        if (k < 3u && OneOf(w, { "who", "who's", "whos" }) && !OneOf(next, { "has", "have", "got", "can" })) return true;
        if (k < 2u && Same(w, "did") && OneOf(next, { "you", "they", "he", "she", "we", "i", "someone", "somebody", "anyone", "anybody" })) return true;
        glad = glad || OneOf(w, { "thanks", "thank", "thx", "ty", "cheers", "nice", "good", "great", "cool", "awesome", "sweet", "love", "loved", "hate", "wow", "lol", "lmao", "rofl", "haha", "gg" });
        wants = wants || OneOf(w, { "need", "want", "give", "gimme", "throw", "drop", "toss", "bring", "put", "send", "out", "please", "pls", "plz" });
    }
    return glad && (LightsMeant(text) ? Switched(words) == LightsWish::Unclear : !wants); // "nice, now cut the power" is an order
}

LightsWish LightsAsked(std::string_view text) {
    if (const size_t then = text.rfind(" ... "); then != std::string_view::npos && !LightsMeant(text.substr(then + 5u))) { // "cut the power ... turn it back on": what comes last counts
        const LightsWish last = Switched(WordsOf(text.substr(then + 5u)));
        return last == LightsWish::Off || last == LightsWish::On ? last : LightsAsked(text.substr(0u, then));
    }
    const std::vector<std::string_view> words = WordsOf(text);
    if (!LightsMeant(text) || Tells(words) || OnlyTalks(text)) return LightsWish::Unclear;
    const LightsWish wish = Switched(words);
    return wish == LightsWish::Unclear && words.size() <= 2u ? LightsWish::Other : wish; // "lights!"
}

bool ThingAsked(std::string_view text) {
    const std::string thing = ThingMeant(text);
    const std::vector<std::string_view> words = WordsOf(text);
    if ((thing != "MEDKIT" && thing != "AMMO") || Tells(words) || OnlyTalks(text)) return false;
    bool asks = words.size() <= 3u, has = false, none = false;
    for (size_t k = 0u; k < words.size(); ++k) {
        const std::string_view w = words[k], before = k > 0u ? words[k - 1u] : std::string_view{};
        if (OneOf(w, { "enemy", "enemies", "their", "theirs" }) || (Same(w, "my") && OneOf(before, { "take", "use", "grab" }))) return false;
        has = has || (OneOf(w, { "have", "got" }) && OneOf(before, { "i", "we", "i've", "we've" })) || OneOf(w, { "there's", "i'll", "here's" }); // "I got ammo for you"
        none = none || OneOf(w, { "no", "out", "low", "without", "empty", "zero", "little", "need", "last", "don't", "dont", "not" });
        asks = asks || OneOf(w, { "need", "needs", "want", "give", "gimme", "throw", "drop", "toss", "bring", "put", "place", "lay", "leave", "send", "get", "got", "any", "anyone", "anybody", "someone", "somebody", "please", "pls", "plz", "heal", "patch",
                                  "fix", "resupply", "refill", "reload", "out", "low", "without", "empty", "here", "now", "over", "can", "could", "spare", "share", "some", "me", "us", "no", "hurt", "dying", "bleeding", "wounded" });
    }
    return asks && (!has || none);
}

bool HelpAsked(std::string_view text) { return HelpMeant(text) && !Tells(WordsOf(text)); }

bool SmokeAsked(std::string_view text) {
    const std::vector<std::string_view> words = WordsOf(text);
    if (Tells(words) || OnlyTalks(text)) return false;
    bool smoke = false, asks = words.size() <= 3u;
    for (size_t k = 0u; k < words.size(); ++k) {
        const std::string_view next = k + 1u < words.size() ? words[k + 1u] : std::string_view{};
        smoke = smoke || (OneOf(words[k], { "smoke", "smokes", "smokescreen" }) && !OneOf(next, { "him", "her", "them", "em" }));
        asks = asks || OneOf(words[k], { "throw", "pop", "need", "want", "give", "drop", "put", "use", "lay", "shoot", "fire", "launch", "please", "pls", "plz" }) || (Same(words[k], "smoke") && OneOf(next, { "the", "that", "on", "at", "for", "here" }));
    }
    return smoke && asks;
}

int KitAsked(std::string_view text) {
    if (!KitWanted(text) || Tells(WordsOf(text))) return -1;
    int one = -1;
    for (const std::string_view w : WordsOf(text)) {
        const int kit = KitCalled(w);
        if (kit < 0 || kit == one) continue;
        if (one >= 0) return -1; // "Qwen 1 gunner, Qwen 2 sniper": which of them is meant for whom?
        one = kit;
    }
    return one;
}

int SpecAsked(std::string_view text) {
    const std::vector<std::string_view> words = WordsOf(text);
    const auto any = [&](std::initializer_list<const char*> of) { return std::any_of(words.begin(), words.end(), [&](std::string_view w) { return OneOf(w, of); }); };
    if (!SpecsMeant(text) || Tells(words) || (text.find('?') != std::string_view::npos && !any({ "can", "could", "would", "will" }))) return -1;
    if (any({ "i", "i'm", "im", "i've", "ive", "we", "we're", "they", "they're", "he", "she" }) && !any({ "you", "u" })) return -1; // "I'm using flak"
    int one = -1;
    bool other = false;
    for (size_t k = 0u; k < words.size(); ++k) {
        const int spec = SpecCalled(words[k]);
        other = other || spec == 0 || OneOf(words[k], { "else", "switch", "change", "swap" });
        if (spec <= 0 || (Same(words[k], "suppression") && k + 1u < words.size() && Same(words[k + 1u], "resistance"))) continue;
        size_t from = k;
        while (from > 0u && OneOf(words[from - 1u], { "the", "your", "ur", "squad", "a", "extra", "special" })) --from;
        if (from > 0u && OneOf(words[from - 1u], { "switch", "change", "swap", "drop", "from", "of", "than", "but", "except" })) { // "swap your sprint for grenades": that is the one to give up
            other = true;
            continue;
        }
        if (one >= 0 && one != spec) return -1;
        one = spec;
    }
    return one >= 0 ? one : (other ? 0 : -1);
}

std::vector<ForWhom> CutAtNames(std::string_view text, std::vector<CalledAt> names, uint32_t others) {
    const auto letter = [&](size_t k) { return k < text.size() && std::isalnum(static_cast<unsigned char>(text[k])) != 0; };
    const auto says = [](std::string_view part) { // without what holds the parts together
        const auto sign = [](char c) { return !std::isalnum(static_cast<unsigned char>(c)) && c != '\'' && c != '?'; };
        for (size_t was = std::string_view::npos; was != part.size();) {
            was = part.size();
            while (!part.empty() && sign(part.front())) part.remove_prefix(1u);
            while (!part.empty() && sign(part.back())) part.remove_suffix(1u);
            for (const std::string_view w : { "and", "then", "but", "while", "also", "or" }) {
                if (part.size() >= w.size() && Same(part.substr(0u, w.size()), w) && (part.size() == w.size() || sign(part[w.size()]))) part.remove_prefix(w.size());
                if (part.size() >= w.size() && Same(part.substr(part.size() - w.size()), w) && (part.size() == w.size() || sign(part[part.size() - w.size() - 1u]))) part.remove_suffix(w.size());
            }
        }
        return part;
    };
    uint32_t all = 0u;
    for (const CalledAt& n : names) all |= n.who;
    others &= ~all;
    if (names.empty()) return {};
    // "... and the others follow me", but not "help the others" or "the other side"
    for (size_t k = 0u; others != 0u && k < text.size(); ++k) {
        if (k > 0u && letter(k - 1u)) continue;
        const std::string_view before = text.substr(0u, k), first = says(before);
        const size_t last = before.find_last_not_of(' ');
        if (last != std::string_view::npos && !first.empty() && static_cast<size_t>(first.data() - before.data()) + first.size() == last + 1u) continue; // in the middle of something
        for (const std::string_view w : { "the other ones", "the other one", "the other guys", "the other two", "the others", "the rest of you", "the rest", "everyone else", "everybody else", "others", "the other" }) {
            if (!Same(text.substr(k, w.size()), w) || letter(k + w.size())) continue;
            const std::vector<std::string_view> next = WordsOf(text.substr(k + w.size()));
            if (next.empty() || OneOf(next[0], { "side", "stairs", "stairwell", "flag", "team", "way", "door", "train", "end", "hall", "squad", "squads", "elevator", "escalator", "building", "house", "room", "base", "spy", "are", "is", "of", "need" })) break;
            names.push_back({ k, k + w.size(), others });
            all |= others;
            others = 0u;
            break;
        }
    }
    std::sort(names.begin(), names.end(), [](const CalledAt& a, const CalledAt& b) { return a.from != b.from ? a.from < b.from : a.to > b.to; });
    std::vector<CalledAt> at; // several names with nothing but "and" between them are told the same
    for (const CalledAt& n : names) {
        if (!at.empty() && (n.from <= at.back().to || says(text.substr(at.back().to, n.from - at.back().to)).empty())) {
            at.back().who |= n.who;
            at.back().to = std::max(at.back().to, n.to);
        } else {
            at.push_back(n);
        }
    }
    const std::vector<ForWhom> whole{ { all, std::string(text) } };
    if (at.size() < 2u) return whole;
    const bool behind = !says(text.substr(0u, at.front().from)).empty() && says(text.substr(at.back().to)).empty(); // "take B Qwen 1, follow me Qwen 2"
    std::vector<ForWhom> parts;
    std::vector<std::pair<size_t, std::string>> kits; // one word, and that is a kit
    bool only_kits = false;
    uint32_t told = 0u;
    for (size_t k = 0u; k < at.size(); ++k) {
        const size_t from = !behind ? at[k].to : (k > 0u ? at[k - 1u].to : 0u), to = behind ? at[k].from : (k + 1u < at.size() ? at[k + 1u].from : text.size());
        const std::string_view part = says(text.substr(from, to - from));
        const std::vector<std::string_view> words = WordsOf(part);
        if (words.empty()) { // "..., thanks Qwen 1"
            if ((at[k].who & ~told) != 0u) return whole;
            continue;
        }
        // "Qwen 1 follow Qwen 2", "Qwen 1 is with Qwen 2 at B": there one of them is only talked about
        if ((k + 1u < at.size() || behind) && OneOf(words.back(), { "follow", "help", "cover", "join", "with", "to", "behind", "revive", "support", "protect", "give", "bring", "like", "for", "beside", "near", "at", "escort", "guard", "meet", "heal", "tell",
                                                                    "is", "as", "by", "of", "from", "than", "where", "did", "does", "was" })) return whole;
        if (OneOf(words.front(), { "with", "in", "near", "by", "from", "is", "has", "was", "did", "does", "who", "he", "him", "his", "said", "got", "will", "can't", "cant", "'s" })) return whole;
        told |= at[k].who;
        const bool enough = OrderAsked(part) != PlainOrder::None || LightsMeant(part) || HelpMeant(part) || SmokeAsked(part) || KitWanted(part) || SpecsMeant(part) || !ThingMeant(part).empty() || !FlagsMeant(part).empty() || SpotsMeant(part) != 0u;
        parts.push_back({ at[k].who, std::string(enough ? part : text) });
        const bool kit = words.size() == 1u && KitCalled(words[0]) >= 0;
        if (kit) kits.push_back({ parts.size() - 1u, std::string(words[0]) });
        only_kits = only_kits || KitWanted(part) || (kit && !enough);
    }
    if (only_kits) for (const auto& [k, kit] : kits) parts[k].text = "go " + kit; // "Qwen 1 gunner, Qwen 2 medic": there it is not a call for one
    return parts;
}

PlainOrder OrderAsked(std::string_view text) {
    std::vector<std::string_view> words = WordsOf(text);
    for (size_t k = 0u; k + 1u < words.size(); ++k) { // "stay where you are" is "stay here", "come where I am" is "come to me"
        if (!Same(words[k], "where")) continue;
        const std::string_view next = words[k + 1u];
        const bool two = k + 2u < words.size() && OneOf(words[k + 2u], { "are", "r", "am" });
        const bool you = OneOf(next, { "you're", "youre", "ur" }) || (OneOf(next, { "you", "u" }) && two), me = OneOf(next, { "i'm", "im" }) || (Same(next, "i") && two);
        if (!you && !me) continue;
        words[k] = you ? "here" : "me";
        words.erase(words.begin() + static_cast<ptrdiff_t>(k) + 1, words.begin() + static_cast<ptrdiff_t>(k) + (two ? 3 : 2));
    }
    const std::string flags = FlagsMeant(text);
    if (words.empty() || words.size() > 12u || flags.size() > 1u || Tells(words) || OnlyTalks(text) || SpotsMeant(text) != 0u || LightsMeant(text) || HelpMeant(text) || SmokeAsked(text) || !ThingMeant(text).empty() ||
        KitWanted(text) || SpecsMeant(text) || AsTaught(text)) return PlainOrder::None;
    const auto word = [&](size_t k) { return k < words.size() ? words[k] : std::string_view{}; };
    const auto flag = [&](std::string_view w) { return !flags.empty() && w.size() == 1u && std::toupper(static_cast<unsigned char>(w[0])) == flags[0]; };
    const auto me = [](std::string_view w) { return OneOf(w, { "me", "us" }); };
    const size_t at = static_cast<size_t>(std::find_if(words.begin(), words.end(), flag) - words.begin());
    const bool all = std::any_of(words.begin(), words.end(), [](std::string_view w) { return OneOf(w, { "everyone", "everybody", "all", "both", "you", "u", "you're", "youre", "team", "squad" }); });
    bool take = false, go = false, come = false, here = false, stay = false;
    for (size_t k = 0u; k < words.size(); ++k) {
        const std::string_view w = words[k], before = k > 0u ? words[k - 1u] : std::string_view{}, next = word(k + 1u), third = word(k + 2u);
        // They speak of themselves or of the others, want to know something, say how it should be done, or want more than one thing
        if (OneOf(w, { "i'll", "i'm", "im", "i've", "i'd", "we're", "we'll", "we've", "they", "they're", "they've", "he", "he's", "she", "she's", "it's", "its", "there's", "enemy", "enemies", "russian", "russians", "american", "americans",
                       "someone's", "somebody's", "nobody", "should", "shall", "does", "has", "had", "let", "lost", "lose", "losing", "leave", "leaving", "away", "avoid", "ignore", "forget", "skip", "abandon", "else", "others", "rest",
                       "then", "or", "but", "maybe", "perhaps", "later", "flank", "flanking", "sneak", "around", "side", "sides", "left", "quiet", "quietly", "stealth", "stealthy", "crawl", "slow", "slowly", "through", "via", "without" })) return PlainOrder::None;
        if (OneOf(w, { "is", "are", "am" }) && !OneOf(before, { "you", "u" })) return PlainOrder::None;
        if ((Same(w, "do") && OneOf(next, { "you", "u", "we" })) || (Same(w, "have") && !Same(next, "to")) || (Same(w, "right") && !OneOf(next, { "now", "here", "there", "away" }) && !next.empty())) return PlainOrder::None;
        if (OneOf(w, { "i", "we" }) && !OneOf(next, { "want", "need", "would", "said", "gotta", "have", "must" }) && !OneOf(before, { "can", "could" })) return PlainOrder::None;
        if ((OneOf(w, { "behind", "by" }) && !me(next)) || (Same(w, "hold") && Same(next, "on"))) return PlainOrder::None;
        if (k < at && at < words.size()) {
            take = take || OneOf(w, { "take", "capture", "cap", "conquer", "attack", "assault", "push", "rush", "storm", "grab", "secure", "retake", "recapture", "recap", "clear", "hit", "hold", "defend", "guard", "protect" });
            go = go || OneOf(w, { "go", "goto", "head", "move", "run", "walk", "get", "meet", "advance", "retreat", "reach", "back", "fall", "need", "want", "keep", "watch", "cover", "camp", "stay", "wait", "come", "regroup", "rally", "help",
                                  "rotate", "reinforce", "support", "fight", "to", "towards", "toward" }) || (Same(w, "on") && all);
        }
        const auto to_me = [&](std::string_view a, std::string_view b) { return OneOf(a, { "to", "with", "on", "near", "by", "behind", "beside" }) && me(b); };
        come = come || (Same(w, "follow") && (me(next) || Same(next, "my"))) || (Same(w, "come") && (OneOf(next, { "here", "over", "back", "along" }) || me(next) || words.size() == 1u)) ||
            (OneOf(w, { "come", "get", "go", "run", "move", "walk", "back", "regroup", "rally", "gather", "form", "close", "stick", "stay", "keep", "head" }) && (to_me(next, third) || to_me(third, word(k + 3u)))) || (OneOf(w, { "go", "run", "move", "walk", "head" }) && Same(next, "me")) ||
            (OneOf(w, { "get", "move", "run", "back", "over" }) && (Same(next, "here") || (OneOf(next, { "over", "back", "up", "down" }) && Same(third, "here")))) ||
            (OneOf(w, { "cover", "protect", "escort", "guard", "support", "join", "back" }) && me(next)) || (OneOf(w, { "cover", "watch", "guard", "got" }) && Same(next, "my") && OneOf(third, { "back", "six", "6", "ass", "rear" })) ||
            (words.size() <= 3u && to_me(w, next) && !OneOf(before, { "talk", "listen", "speak", "answer", "lie" })) || Same(w, "regroup") || (OneOf(w, { "form", "group", "rally" }) && Same(next, "up")) || (Same(w, "meet") && me(next) && flags.empty());
        here = here || (OneOf(w, { "stay", "wait", "hold", "remain", "camp", "sit", "stand" }) && (OneOf(next, { "here", "there", "put", "still" }) || (Same(next, "right") && OneOf(third, { "here", "there" }))));
        stay = stay || (OneOf(w, { "hold", "keep" }) && (OneOf(next, { "position", "positions" }) || OneOf(third, { "position", "positions", "line", "spot", "place" }))) || (OneOf(w, { "stay", "freeze", "halt" }) && words.size() <= 2u) ||
            (OneOf(w, { "wait", "stay" }) && Same(next, "for") && me(third));
    }
    if (!flags.empty()) {
        if (here || (take && come)) return PlainOrder::None; // "stay here and watch B"
        const bool bare = std::all_of(words.begin(), words.end(), [&](std::string_view w) { // "B now!"
            return flag(w) || OneOf(w, { "now", "please", "pls", "plz", "go", "guys", "everyone", "everybody", "all", "team", "squad", "flag", "quick", "quickly", "the", "lets", "let's", "next", "asap" });
        });
        return come ? PlainOrder::Come : (take || go || bare ? PlainOrder::Flag : PlainOrder::None);
    }
    return come != (here || stay) ? (come ? PlainOrder::Come : PlainOrder::Stay) : PlainOrder::None;
}

bool AllMeant(std::string_view text) {
    bool yes = false;
    EachWord(text, [&](std::string_view w) { yes = yes || OneOf(w, { "all", "every", "everywhere", "everything", "whole", "entire" }); });
    return yes;
}

bool GoesOn(std::string_view text) {
    std::vector<std::string_view> words = WordsOf(text);
    if (words.empty() || words.size() > 9u) return false;
    const auto empty = [](std::string_view w) { // says nothing by itself
        return OneOf(w, { "do", "did", "does", "try", "it", "that", "this", "them", "again", "now", "right", "please", "pls", "plz", "hurry", "up", "quick", "quickly", "fast", "faster", "just", "go", "on", "off", "out", "back", "and", "then",
                          "yes", "yeah", "yep", "ok", "okay", "sure", "still", "waiting", "i'm", "im", "am", "i", "we", "you", "u", "guys", "guy", "all", "both", "one", "more", "another", "time", "same", "thing", "for", "well", "so", "what", "are",
                          "why", "not", "didn't", "didnt", "can", "could", "will", "would", "somebody", "someone", "anybody", "anyone", "the", "a", "of", "too", "also", "once", "need", "said", "already", "turn", "switch", "qwen", "claude" }) ||
               (w.size() == 1u && w[0] >= '1' && w[0] <= '4');
    };
    if (words.size() > 1u && !empty(words[0])) words.erase(words.begin()); // a name
    if (!std::all_of(words.begin(), words.end(), empty)) return false;
    for (size_t k = 0u; k < words.size(); ++k) {
        const std::string_view next = k + 1u < words.size() ? words[k + 1u] : std::string_view{};
        if (OneOf(words[k], { "again", "hurry", "waiting", "another" }) || (Same(words[k], "one") && Same(next, "more")) || (Same(words[k], "now") && words.size() <= 3u)) return true;
        if (OneOf(words[k], { "do", "try", "turn", "switch" }) && OneOf(next, { "it", "that", "this", "them" })) return true;
    }
    return false;
}

bool AsTaught(std::string_view text) {
    bool yes = false;
    std::string before;
    EachWord(text, [&](std::string_view w) {
        yes = yes || OneOf(w, { "showed", "shown", "taught", "told", "said", "explained", "learned", "learnt", "notebook", "note", "notes", "noted", "remember", "usual", "trick", "know" }) ||
            (Same(w, "way") && OneOf(before, { "the", "that", "same", "best", "good", "usual", "other" }));
        before = std::string(w);
    });
    return yes;
}

bool BigMeant(std::string_view text) {
    bool yes = false;
    EachWord(text, [&](std::string_view w) { yes = yes || OneOf(w, { "big", "bigger", "biggest", "huge", "large", "largest", "massive", "giant", "main", "lots" }); });
    return yes;
}

std::string WreckMeant(std::string_view text) {
    static constexpr const char* kWrecks[][2] = { { "train", "train" }, { "trains", "train" }, { "wagon", "train" }, { "subway", "train" }, { "metro", "train" }, { "derailed", "train" }, { "car", "car" }, { "cars", "car" }, { "bus", "bus" },
                                                 { "truck", "truck" }, { "tank", "tank" }, { "helicopter", "helicopter" }, { "plane", "plane" } };
    std::string what;
    EachWord(text, [&](std::string_view w) { for (const auto& k : kWrecks) if (what.empty() && Same(w, k[0])) what = k[1]; });
    return what;
}

int PartMeant(std::string_view text) {
    bool flag = false, ours = false, theirs = false, first = false, last = false;
    std::string one, two; // the two words before
    EachWord(text, [&](std::string_view w) {
        const auto after = [&](std::initializer_list<const char*> of) { return OneOf(one, of) || OneOf(two, of); };
        if (OneOf(w, { "flag", "flags" })) {
            flag = true;
            first = first || OneOf(one, { "first", "nearest", "closest", "our" });
            last = last || OneOf(one, { "last", "farthest", "furthest", "their" });
        } else if (OneOf(w, { "base", "spawn", "spawned", "start", "started", "begin", "began", "side" })) {
            if (after({ "their", "they", "enemy", "enemys" })) theirs = true;
            else if (after({ "our", "we", "my", "i", "us" }) || (Same(w, "base") && OneOf(one, { "the", "at", "to" }))) ours = true;
        }
        two = one;
        one = std::string(w);
    });
    if (flag) return theirs ? -2 : (ours || first ? 2 : (last ? -2 : 0));
    return theirs ? -1 : (ours ? 1 : 0);
}

int WayMeant(std::string_view text) {
    bool up = false, down = false;
    EachWord(text, [&](std::string_view w) {
        up = up || OneOf(w, { "up", "upstairs", "climb", "upwards" });
        down = down || OneOf(w, { "down", "downstairs", "downwards" });
    });
    return up == down ? 0 : (up ? 1 : -1);
}

uint32_t SpotsMeant(std::string_view text) {
    using Is = MapSpot::Is;
    static constexpr struct { const char* word; Is is; } kSpots[] = {
        { "elevator", Is::Elevator }, { "elevators", Is::Elevator }, { "lift", Is::Elevator }, { "lifts", Is::Elevator }, { "escalator", Is::Escalator }, { "escalators", Is::Escalator },
        { "stair", Is::Stairs }, { "stairs", Is::Stairs }, { "staircase", Is::Stairs }, { "stairwell", Is::Stairs }, { "stairway", Is::Stairs }, { "steps", Is::Stairs },
        { "door", Is::Door }, { "doors", Is::Door }, { "doorway", Is::Door }, { "exit", Is::Door }, { "entrance", Is::Door }, { "outside", Is::Door }, { "outdoors", Is::Door },
        { "building", Is::House }, { "buildings", Is::House }, { "house", Is::House }, { "floor", Is::House }, { "window", Is::House }, { "roof", Is::House }, { "balcony", Is::House }, { "apartment", Is::House },
        { "train", Is::Wreck }, { "trains", Is::Wreck }, { "wagon", Is::Wreck }, { "subway", Is::Wreck }, { "wreck", Is::Wreck }, { "wreckage", Is::Wreck }, { "derailed", Is::Wreck }, { "car", Is::Wreck }, { "bus", Is::Wreck },
        { "truck", Is::Wreck }, { "tank", Is::Wreck }, { "helicopter", Is::Wreck }, { "plane", Is::Wreck },
        { "fire", Is::Fire }, { "fires", Is::Fire }, { "flames", Is::Fire }, { "burning", Is::Fire }, { "burns", Is::Fire }, { "smoke", Is::Fire }, { "smoky", Is::Fire },
    };
    uint32_t kinds = 0u;
    EachWord(text, [&](std::string_view w) {
        const auto it = std::find_if(std::begin(kSpots), std::end(kSpots), [&](const auto& s) { return Same(w, s.word); });
        const auto like = it != std::end(kSpots) ? it : std::find_if(std::begin(kSpots), std::end(kSpots), [&](const auto& s) { return Nearly(w, s.word); });
        if (like != std::end(kSpots)) kinds |= 1u << static_cast<uint32_t>(like->is);
    });
    const uint32_t fire = 1u << static_cast<uint32_t>(Is::Fire), wreck = 1u << static_cast<uint32_t>(Is::Wreck);
    return kinds | ((kinds & fire) != 0u ? wreck : 0u) | ((kinds & wreck) != 0u ? fire : 0u); // it is the trains that burn
}

std::string PlainText(std::string_view text, size_t longest) {
    std::string t;
    for (const char c : text) {
        if (t.size() >= longest) break;
        const unsigned char v = static_cast<unsigned char>(c);
        if (v < 0x20u || v > 0x7Eu) { if (v < 0x20u && !t.empty() && t.back() != ' ') t += ' '; continue; }
        t += c == '"' ? '\'' : c;
    }
    while (!t.empty() && t.back() == ' ') t.pop_back();
    while (!t.empty() && t.front() == ' ') t.erase(t.begin());
    return t;
}

std::string WishText(const Wish& w) {
    static constexpr const char* kNames[] = { "nothing", "go", "walk", "mingle", "stay", "hide", "follow", "stab", "mine", "host", "beacon", "look", "take", "hold", "fight", "revive", "spot", "throw", "plant", "deploy", "lights", "ride", "use", "repeat" };
    std::string t;
    for (const std::string& s : w.squads) t += (s == "SQUAD" ? std::string("squad") : (s == "ALL" ? std::string("all") : s)) + " ";
    t += kNames[static_cast<size_t>(w.does)];
    if (!w.what.empty()) t += " " + w.what;
    if (!w.at.empty()) t += " " + w.at;
    if (!w.by.empty()) t += (w.does == WishDo::Stab || w.does == WishDo::Fight ? " at " : (w.does == WishDo::Mine ? " facing " : " by ")) + w.by;
    if (w.standing) t += " standing";
    if (w.odds >= 0) t += " odds " + std::to_string(w.odds);
    if (w.eyes >= 0) t += " eyes " + std::to_string(w.eyes);
    if (w.secs > 0.0f) t += " " + std::to_string(static_cast<int>(w.secs)) + "s";
    return t;
}

ThinkerWords ReadThinkerWords(std::string_view text) {
    ThinkerWords out;
    size_t from = 0u;
    bool quoted = false;
    for (size_t at = 0u; at <= text.size() && out.wrong.size() < 6u; ++at) {
        if (at < text.size() && text[at] == '"') quoted = !quoted;
        if (at < text.size() && ((text[at] != ';' && text[at] != '\n') || (quoted && text[at] == ';'))) continue;
        if (at < text.size() && text[at] == '\n') quoted = false;
        const std::string_view part = Trim(text.substr(from, at - from));
        from = at + 1u;
        if (part.empty()) continue;
        const std::string_view first = part.substr(0u, std::min(part.find_first_of(" \t,:"), part.size()));
        const std::string_view rest = Trim(part.substr(first.size()));
        if (Same(first, "join") && !rest.starts_with(":") && !rest.starts_with("when")) { ReadJoin(rest, out); continue; }
        if (Same(first, "leave") || Same(first, "quit")) { out.leave = true; continue; }
        if (Same(first, "card") || Same(first, "rules") || Same(first, "map")) { out.card = true; continue; }
        if (Same(first, "stop") || Same(first, "clear") || Same(first, "cancel")) { out.clear = true; continue; }
        if (Same(first, "look") && (rest.empty() || Same(rest, "full") || Same(rest, "around"))) { out.look = true; continue; }
        if ((Same(first, "wait") && rest.empty()) || Same(first, "carry")) continue; // nothing new, only listening
        if (Same(first, "choices")) { out.choices = true; continue; }
        if (Same(first, "landmarks")) { out.spots = true; continue; }
        if ((Same(first, "kit") || Same(first, "class")) && !rest.empty()) { // "kit medic", "kit: a sniper"
            int kit = -1;
            EachWord(rest, [&](std::string_view w) { if (kit < 0) kit = KitCalled(w); });
            if (kit < 0) out.wrong.push_back("kit assault, medic, engineer, support or recon");
            else out.kit = kit;
            continue;
        }
        if ((Same(first, "spec") || Same(first, "specialization") || Same(first, "perk")) && !rest.empty()) { // "spec flak"
            int spec = -1;
            EachWord(rest, [&](std::string_view w) { if (const int s = SpecCalled(w); s >= 0 && (spec < 0 || s == 6)) spec = s; }); // "suppression resistance" is that
            if (spec < 0) out.wrong.push_back("spec sprint, ammo, flak, explosives, suppression, cover, grenades, or other");
            else out.spec = spec;
            continue;
        }
        if (Same(first, "note")) { out.note = PlainText(rest.starts_with(":") ? Trim(rest.substr(1u)) : rest, 400u); continue; }
        if (Same(first, "remember")) { // for everybody of their side, next time as well
            std::string_view what = rest.starts_with(":") ? Trim(rest.substr(1u)) : rest;
            if (what.size() >= 2u && what.front() == '"' && what.back() == '"') what = what.substr(1u, what.size() - 2u);
            out.lesson = PlainText(what, kLessonMost);
            if (out.lesson.size() < 8u) { out.lesson.clear(); out.wrong.push_back("remember \"what everybody of your side should know next time\""); }
            continue;
        }
        if (Same(first, "say") || Same(first, "chat")) {
            ThinkerWords::Line l;
            const size_t open = rest.find('"');
            const std::string_view to = Trim(rest.substr(0u, std::min(open, rest.size())));
            const std::string_view w = to.substr(0u, std::min(to.find_first_of(" :"), to.size()));
            l.to = Same(w, "all") || Same(w, "everybody") ? uint8_t{ 2u } : (Same(w, "team") ? uint8_t{ 1u } : uint8_t{ 0u });
            const bool named = l.to != 0u || Same(w, "squad");
            std::string_view what = open != std::string_view::npos ? rest.substr(open + 1u, std::min(rest.find('"', open + 1u), rest.size()) - open - 1u) : (named ? to.substr(w.size()) : to);
            while (!what.empty() && (what.front() == ':' || what.front() == ' ')) what.remove_prefix(1u);
            l.text = PlainText(what, 90u);
            if (!l.text.empty()) out.says.push_back(std::move(l));
            continue;
        }
        if (const size_t colon = part.find(':'); colon != std::string_view::npos && colon < 16u && ReadHabit(Trim(part.substr(0u, colon)), Trim(part.substr(colon + 1u)), out)) continue;
        if (Same(first, "wake")) { ReadWakes(rest, out); continue; }
        ReadWishes(part, out);
    }
    if (out.wishes.size() > 12u) {
        out.wishes.resize(12u);
        out.wrong.push_back("twelve steps at most");
    }
    return out;
}

} // namespace turncoat::sim

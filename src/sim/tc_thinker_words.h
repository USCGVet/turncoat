#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// The words of a thinker, a player whose head is outside of the game (tc_thinkers.h): what they may say, read without any idea of
// the match. Places, people and squads are still names here, in capitals, as they were written.

namespace turncoat::sim {

enum class ThinkerJob : uint8_t { Comrade = 0, Spy, Soldier, Leader, Commander };
inline constexpr const char* kThinkerJobs[] = { "comrade", "spy", "soldier", "leader", "commander" };
inline constexpr const char* kThinkerKits[] = { "assault", "support", "engineer", "recon", "medic" }; // by KitId
inline constexpr const char* kThinkerSpecs[] = { "other", "sprint", "ammo", "flak", "explosives", "suppression", "cover", "grenades" }; // by TcSpecialization, its low three bits

// Who somebody is, as they say themselves
struct ThinkerCard {
    std::string tag, model, effort;
    ThinkerJob job = ThinkerJob::Comrade;
    uint8_t team = 0u;                 // 0: that of the people, or the one that needs them
};

enum class WishDo : uint8_t {
    Nothing = 0, Go, Walk, Mingle, Stay, Hide, Follow, Stab, Mine, Host, Beacon, Look, Take, Hold, Fight, Revive, Spot, Throw, Plant, Deploy, Lights, Ride, Use, Repeat,
};

struct Wish {
    WishDo does = WishDo::Nothing;
    std::vector<std::string> squads;   // whose; empty: their own
    std::string at;                    // where or whom: B7, T3, M1, SPY, ANY, HERE
    std::string by;                    // the way there, or which way a claymore faces
    std::string what;                  // FRAG or SMOKE; ON or OFF; UP or DOWN; MEDKIT, AMMO, SENSOR, BEACON or CLAYMORE
    int odds = -1, eyes = -1;          // only if: per cent, witnesses. Below 0: they do not care
    bool standing = false;             // only somebody who stands about
    float secs = 0.0f;                 // for so long; 0: until it is done
    uint8_t when = 0u;                 // 0: from now on, 1 ("then"): after the one before, 2 ("else"): only if that one has not worked
};

enum class FoundOutHabit : uint8_t { Hide = 0, Run, Fight };

struct ThinkerWords {
    enum : uint32_t { kFoundOut = 1u, kStab = 2u, kMine = 4u, kHit = 8u, kChecked = 16u, kDone = 32u, kChat = 64u, kSeen = 128u, kFlags = 256u, kSpy = 512u, kDown = 1024u, kAlways = kDown | kSpy };
    struct Line { uint8_t to = 0u; std::string text; }; // 0 the squad, 1 the team, 2 everybody
    bool join = false, leave = false, look = false, card = false, clear = false;
    bool choices = false;              // they want the answer as a list of things they could do now,
    bool spots = false;                // and have to be asked which spot somebody has written about
    int kit = -1;                      // the KitId they want to come back with,
    int spec = -1;                     // and the specialization, a number of kThinkerSpecs. 0: another one, that nobody else in the squad has
    ThinkerCard who;                   // with `join`
    bool job_said = false;
    std::vector<Wish> wishes;
    std::vector<Line> says;
    std::string note;
    std::string lesson;                // for all AI players of their side, in every match to come on this map
    // What goes on until they say something else. Below 0 or empty: nothing said about it
    int strike_odds = -1, strike_eyes = -1, strike = -1; // strike: 0 never by themselves, 1 whoever comes within reach
    int found_out = -1, corner = -1, after_hides = -1, picky = -1;
    int join_behind = -1;              // per cent of the others who have to be behind the spy
    uint32_t wakes = 0u;               // the bits above
    bool wakes_said = false;
    float wake_s = 0.0f, wake_near = 0.0f;
    std::vector<std::string> wrong;    // what was not understood, told to whoever said it
};

// What the AI players of a side keep about a map from one match to the next (tc_thinkers_notes.inl, ai/ai_notes.h)
struct ThinkerNote {
    std::string text;                  // in plain words
    std::string by, at;                // who has written it, and the place where they stood: "A12"
    std::string means;                 // the stairs, the door or the place it is about: "STAIRS4"
    uint32_t no = 0u;                  // counts up, whatever becomes of the others
};
struct ThinkerNoteNews { uint8_t team = 0u; bool out = false; ThinkerNote note; }; // written down, or struck out

// For a head that writes nothing and only picks one of several answers: a question, and what there is to pick from
struct ThinkerQuestion {
    struct Option { std::string order, about; }; // what they would say with it; what speaks for it and against it
    std::string name, asks;
    std::vector<Option> options;
};

ThinkerWords ReadThinkerWords(std::string_view text);
int KitCalled(std::string_view word);       // the KitId of "medic", "gunner", "snipper"; -1: that is no kit
bool KitsMeant(std::string_view text);      // is it about kits?
bool KitWanted(std::string_view text);      // "go medic", "switch to the sniper kit": it is about nothing else. "Cover our sniper" is something else
int SpecCalled(std::string_view word);      // the number in kThinkerSpecs of "flak", "ammo", "frags"; -1: that is none of them
bool SpecsMeant(std::string_view text);     // is it about specializations? "take flak", "change your perk", "use one that nobody else has"
struct Lesson { std::string text; bool to_do = false; }; // to_do: "remember to stay with me", which is a request as well
Lesson LessonIn(std::string_view text);     // what they are taught: "qwen, remember: the side stairs are the best way to B" is "the side stairs are the best way to B"
bool ForgetsThat(std::string_view text);    // "qwen, forget that"
std::string FlagsMeant(std::string_view text); // the flags somebody writes about, in capitals: "BC"
std::string FlagsAt(std::string_view text);    // those of them where something is: "the fire at C", but not "the way to B"
std::string ThingMeant(std::string_view text); // what they would like somebody to use: "MEDKIT", "AMMO", "TORCH" ..., or nothing. "Medic!" is a MEDKIT as well
bool HelpMeant(std::string_view text);      // "revive me", "pick me up": they lie there
bool LightsMeant(std::string_view text);    // is it about the lights? "Kill the power", but not "light them up"
// Said so plainly that nobody has to think about it: "can somebody cut the power?", "I need ammo". Not so "who cut the power?", "thanks for the ammo"
enum class LightsWish : uint8_t { Unclear = 0, Off, On, Other }; // Other: "hit the switch", whichever it is not now
bool OnlyTalks(std::string_view text);      // glad about it, or wants to know who it was: "thanks for the ammo", "who cut the power?"
LightsWish LightsAsked(std::string_view text);
bool ThingAsked(std::string_view text);     // a medkit or ammunition, for whoever has written it
bool HelpAsked(std::string_view text);      // back on their feet
bool SmokeAsked(std::string_view text);     // wherever they want it
int KitAsked(std::string_view text);        // the KitId, if they name one and no more than one; -1
int SpecAsked(std::string_view text);       // the same for a specialization. 0: another one than now, whichever it is; -1: that is not clear
enum class PlainOrder : uint8_t { None = 0, Flag, Come, Stay };
PlainOrder OrderAsked(std::string_view text); // "take B", "follow me", "wait here": one thing to do, and nothing about how, when or who else. "Take B by the stairs" is more than that
// Several of them are told different things in one line: "Qwen 1 cut the power and Qwen 2 take B". Where somebody is called in there, and who: a bit for each
struct CalledAt { size_t from = 0u, to = 0u; uint32_t who = 0u; };
struct ForWhom { uint32_t who = 0u; std::string text; };
// What each of them is told; the whole line, if it cannot be taken apart, or their part says too little: "Qwen 1 take sprint, Qwen 2 use one nobody else has". `others`: who is meant by "and the others follow me", as far as they are not called by name
std::vector<ForWhom> CutAtNames(std::string_view text, std::vector<CalledAt> names, uint32_t others = 0u);
bool AllMeant(std::string_view text);       // "all the lights", "everywhere"
bool GoesOn(std::string_view text);         // "do it now", "again", "hurry up": it says nothing without what they have written before
bool AsTaught(std::string_view text);       // "the way I showed you": is it about what they have been taught?
bool BigMeant(std::string_view text);       // "the big fire"
std::string WreckMeant(std::string_view text); // "the derailed train": "train", or "car", "tank" ..., or nothing
int PartMeant(std::string_view text);       // "where we spawn" is 1, "the flag near our base" 2, the same on their side -1 and -2, 0: nothing said about it
int WayMeant(std::string_view text);        // "go up the stairs" is 1, "down" is -1, 0: nothing said about it
uint32_t SpotsMeant(std::string_view text); // the kinds of landmarks somebody writes about, a bit for each MapSpot::Is. "escilator" will do
std::string WishText(const Wish& w); // and back again: "stab T9 (odds 60, eyes 0)"

// A gamer tag, a chat line and the like as they may stand in the game: signs of plain ASCII, no quotation marks, not too long
std::string PlainText(std::string_view text, size_t longest);
inline constexpr size_t kLessonMost = 160u; // letters of a note

} // namespace turncoat::sim

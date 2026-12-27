#pragma once

// Everything TC's HUD, deploy screen, kill card and scoreboards show that the older
// PlayerHudState has no field for. The simulation fills it every frame on TC maps
// (TcMatchHud::active); on other maps it stays at its defaults.

#include "tc_names.h"
#include "tc_server_rules.h"
#include "math.h"

#include <cstdint>
#include <string>
#include <vector>

namespace turncoat {

enum class TcLifeState : uint8_t {
    Dead = 0,          // waiting on the deploy screen
    Alive = 1,
    ManDown = 2,       // on the floor, a medic can still help
    ReviveOffered = 3  // a medic has used the defibrillator: accept or let go
};

enum class TcCaptureState : uint8_t {
    None = 0,          // not inside a capture area
    Capturing = 1,     // neutral flag going up for us
    Neutralizing = 2,  // enemy flag coming down
    Contested = 3,     // both sides equally strong here
    Losing = 4,        // the enemy is taking it while we stand here
    Held = 5           // ours, fully up
};

enum class TcFireMode : uint8_t { Auto = 0, Burst = 1, Single = 2, BoltAction = 3, PumpAction = 4 };

enum class TcSpawnKind : uint8_t { Base = 0, Flag = 1, SquadMate = 2, Beacon = 3, Spy = 4, SpyBeacon = 5, Vehicle = 6 };
constexpr uint8_t kTcSpySquad = 255u; // the squad a spy forms with whoever has joined them

struct TcSpawnOption {
    TcSpawnKind kind = TcSpawnKind::Base;
    int32_t ref = -1;             // control point index, soldier id or beacon id
    char label[28] = "";          // "US BASE", "BRAVO", squad mate's name, "RADIO BEACON"
    Vec3 pos{};
    bool available = false;
    char reason[28] = "";         // why not: "NO FREE SEAT", "DEAD", "ENEMY HOLDS IT"
    bool wait = false;            // full: may be chosen all the same, and one gets in once there is a place
};

// TC's sign on the map for one of TcMatchHud::wheel_kinds
inline const char* TcWheelIcon(uint8_t kind) {
    switch (kind) {
    case 1u: return "iconsingame/mc_iconsingamebig/boat";
    case 39u: return "iconsingame/mc_iconsingamebig/tank";
    case 40u: return "iconsingame/mc_iconsingamebig/tankifv";
    case 41u: return "iconsingame/mc_iconsingamebig/tankaa";
    case 42u: return "iconsingame/mc_iconsingamebig/transport_heli";
    case 43u: return "iconsingame/mc_iconsingamebig/heliattack";
    case 44u: return "iconsingame/mc_iconsingamebig/heliscout";
    case 46u: return "iconsingame/mc_iconsingamebig/jetbomber";
    case 47u: return "iconsingame/mc_iconsingamebig/jet";
    case 48u: return "iconsingame/mc_iconsingamebig/tankat";
    default: return "iconsingame/mc_iconsingamebig/car";
    }
}

// In a vehicle: what its display says to whoever sits in it
struct TcWheelHud {
    struct Seat { uint8_t who = 0u, role = 0u; char name[kTcNameRoom] = ""; };    // 0 free, 1 of the side, 2 of the squad, 3 you; 0 driver, 1 gunner, 2 rides along
    struct Gun {
        uint8_t kind = 0u;             // TcWheelGun::Kind
        bool in_hand = false, second = false, jammed = false, guided = false, heavy = false;
        int32_t rounds = -1, magazine = 0; // -1: never runs dry
        float heat01 = -1.0f, reload01 = -1.0f; // -1: does not get hot; is loaded
    };
    bool on = false, air = false, disabled = false, third_person = false, mended = false;
    char name[32] = "";
    uint8_t armour = 0u;               // TcArmour
    float health01 = 1.0f, disabled_at = 0.5f;
    uint8_t seat = 0u;
    std::vector<Seat> seats;
    std::vector<Gun> guns;             // of this seat, in the order of the keys
    uint8_t counter = 0u;              // 1 flares, 2 smoke, 0 this seat has none
    float counter01 = 1.0f;            // 1 = ready
    int32_t counter_left = 0;
    bool aims = false;
    Vec3 aim_at{};                     // what the weapon in use would hit now
    float aim_m = 0.0f, spread_deg = 0.0f;
    float lock01 = 0.0f;               // of the own missile, 1 = locked on
    Vec3 lock_at{};
    uint8_t warning = 0u;              // 1: somebody locks on to it, 2: a missile comes
    float heading = 0.0f, turret = 0.0f; // radians; the turret's from the hull's
    float speed_kmh = 0.0f, alt_m = 0.0f;
};

struct TcSquadMate {
    char name[kTcNameRoom] = "";
    int32_t soldier = -1;
    uint8_t cls = 0u;             // TcSoldierClass
    uint8_t spec = 0u;            // TcSpecialization
    TcLifeState life = TcLifeState::Alive;
    bool leader = false;
    bool is_you = false;
    bool spy = false;             // the spy of the side
    uint8_t rides = 0u;           // in a vehicle: 1 = in another one, 2 = in the player's
    bool in_combat = false;
    float hp01 = 1.0f;
    float respawn_sec = 0.0f;
    Vec3 pos{};
};

// The spy kit: how the player fares as the spy of their side or in the company of one
struct TcSpyHud {
    bool allowed = false;         // this match has spies: the deploy screen offers the kit
    bool on = false;              // the player is the spy
    bool company = false;         // ... or goes about with one, in the others' uniform
    bool covered = false;         // nobody has noticed
    bool beacon = false;          // the beacon stands
    bool beacon_left = false;     // ... or is still in the pocket
    uint8_t guests = 0u;
    float wonder01 = 0.0f;        // > 0: they have a reason to wonder, and for how much longer
    float back_sec = 0.0f;        // still to stay out of sight until the disguise works again
    float doubter_m = -1.0f;      // somebody comes to find out whether they are one of them: how far away, < 0 = nobody,
    float doubter_deg = 0.0f;     // and where, seen from the player: 0 ahead, + to the right
    char as[kTcNameRoom] = "";   // what the others think they are called
    char who[kTcNameRoom] = "";  // the spy of the side when it is somebody else,
    bool overrule = true;         // and whether the player may wait for that place, which no other bot gets then
};

struct TcGogglesHud {            // what the spy's goggles say about whoever they rest on
    bool on = false;
    int32_t who = -1;             // that soldier, -1 = nobody
    float dist_m = 0.0f;
    float odds01 = 0.0f;          // that nobody finds out who it was, neither when they stab nor in the ten seconds after it
    uint8_t eyes = 0u, ears = 0u, coming = 0u; // who would see it, who would only hear it, who is on their way there
    bool back = false;            // one gets at them from behind or from the side
    bool runs = false;
    char name[kTcNameRoom] = "";
    std::array<int32_t, 6> watchers{ -1, -1, -1, -1, -1, -1 }; // some of those who would see it, the worst first
};

struct TcSquadInfo {             // the squads of your side, for the squad screen
    uint8_t id = 0u;              // 1 = ALPHA
    uint8_t players = 0u;         // 0..4
    bool locked = false;          // nobody else may join
};

struct TcDownedMate {            // on the floor, a defibrillator can still bring them back
    Vec3 pos{};
    float left01 = 1.0f;          // how much of the time is left
    bool squad = false;
    bool leader = false;          // of a squad
};

constexpr size_t kMostKillRows = 8u;       // on somebody's screen
struct TcKillRow {
    char killer[kTcNameRoom] = "";
    char weapon[24] = "";
    char victim[kTcNameRoom] = "";
    uint8_t killer_team = 0u;
    uint8_t victim_team = 0u;
    bool headshot = false;
    bool by_you = false;
    bool by_squad = false;
    bool of_squad = false;                 // ... and it was somebody of the player's squad
    bool you_died = false;
    bool killer_ai = false, victim_ai = false; // an AI player
    bool passed = false;                   // it has left the list in the corner: one of the player's own, which still stands in the middle
    float age_sec = 0.0f;
    uint32_t by = 0xFFFFFFFFu, of = 0xFFFFFFFFu; // the numbers of both and where it was, in the simulation only: by_you and the like are worked out from them
    Vec3 pos{};
};

// The spies wear tags of violet metal. What one spy takes from another glows, if nobody had any reason to wonder about either.
enum class TcTagKind : uint8_t { Plain = 0, Spy = 1, SpyBySpy = 2, Count = 3 };

// The pair of tags round a soldier's neck: number of TC's picture, 0 = the plain one.
struct TcDogTags {
    uint16_t left = 0u;           // "dtb041": usually the rank, with the name on it
    uint16_t right = 0u;          // "dta001": a medal
    TcTagKind kind = TcTagKind::Plain;
    bool human = false;           // a spy's, and it was no bot: they have a golden rim
};

enum class TcOwnFault : uint8_t { No = 0, Suicide = 1, BadLuck = 2 };

struct TcKillCard {
    bool active = false;
    TcOwnFault own_fault = TcOwnFault::No; // nobody else did it: only `name` and `tags` count, the player's own
    TcDogTags tags{};
    char name[kTcNameRoom] = "";
    uint8_t team = 0u;
    uint8_t cls = 0u;             // TcSoldierClass
    uint8_t rank = 0u;
    char weapon[32] = "";
    char attachments[48] = "";    // "ACOG 4X + SUPP + GRIP"
    uint8_t primary_weapon_id = 0u;
    uint8_t optic = 0xFFu;        // OpticAttachment, UnderbarrelAttachment, BarrelAttachment of the
    uint8_t slot2 = 0xFFu;        // gun; 0xFF = not filled in, the card shows `attachments` as text
    uint8_t slot3 = 0xFFu;
    float hp = 0.0f;              // what was left of the killer, 0..100
    float dist_m = 0.0f;
    bool headshot = false;
    uint16_t you_killed_them = 0u;
    uint16_t they_killed_you = 0u;
    bool nemesis = false;         // this one keeps killing you
    char model[56] = "";          // an AI player: "Claude Opus 5.6, max"
};

enum class TcInteractKind : uint8_t {
    None = 0, ArmMcom = 1, DisarmMcom = 2, PickUpKit = 3, Revive = 4, Repair = 5, EnterVehicle = 6, UseStationary = 7
};

struct TcInteraction {
    TcInteractKind kind = TcInteractKind::None;
    char text[64] = "";           // "ARM"; PickUpKit: only the name of what lies there
    float progress01 = 0.0f;      // hold-to-use progress
    bool there = false;           // a kit: the prompt stands at it, and it wants the reload key held
    Vec3 pos{};
    uint8_t cls = 0u;             // TcSoldierClass of whoever lost it
    uint16_t weapon = 0u;         // PrimaryWeaponId
};

// What [Q] would arrange with the comrade in front. TC says so for two seconds when somebody like that comes into view.
enum class TcQuickHint : uint8_t { None = 0, AskAmmo = 1, AskMedic = 2, GiveAmmo = 3, GiveMedic = 4 };

constexpr size_t kMostGrenadeWarnings = 6u;
struct TcGrenadeWarning {
    Vec3 pos{};
    float dist_m = 0.0f;
};

enum class TcMessageTone : uint8_t { Neutral = 0, Good = 1, Bad = 2, Objective = 3 };

struct TcMessage {               // the large lines in the middle of the screen
    char id[64] = "";             // TC's text id, "" = only `text`
    char text[160] = "";
    bool yell = false;            // from the server's admin, to everybody
    TcMessageTone tone = TcMessageTone::Neutral;
    float age_sec = 0.0f;
    float life_sec = 4.0f;
};

// TC's list of objectives in the upper left corner: what there is to do, and later what of it is done.
struct TcObjectiveLine {
    char id[64] = "";             // TC's text id
    char text[48] = "";
    bool sub = false;             // one of the smaller ones below the first
    bool done = false;            // it is struck through while the list stands there
    bool was_done = false;        // it is when the list comes
};

struct TcObjectiveList {
    uint32_t number = 0u;         // another one for every list, 0 = there has been none
    float age_sec = 0.0f;
    float stay_sec = 5.0f;        // from the moment on when everything is there
    float done_sec = 0.0f;        // until something is struck through, from the same moment on
    std::vector<TcObjectiveLine> lines; // at most 3, empty = nothing stands there

    // The clock of TC's movie: first the head, then one line after the other
    float LineAt(size_t i) const {
        float t = 0.7f;
        for (size_t k = 0u; k < i && k < lines.size(); ++k) t += lines[k].sub ? 0.1f : 0.3f;
        return t;
    }
    float Complete() const { return LineAt(lines.size()); }
    float Leaves() const { return Complete() + stay_sec; }
    float Gone() const { return Leaves() + 0.45f; }
};

// A short line at the right edge of the screen: what a key is good for right now, or what has just happened.
struct TcTooltip {
    static constexpr float kLeaves = 8.0f / 30.0f; // s, on its way out
    uint32_t number = 0u;         // another one for every line, 0 = there has been none
    char key[2][8] = {};          // in front of the first and the second row
    char id[2][64] = {};
    char text[2][48] = {};        // the second one is there only sometimes
    float age_sec = 0.0f;
    float life_sec = 0.0f;        // 0 = nothing stands there
};

// Something won: a ribbon, a new rank, a gun ... TC tells of one after the other, high in the middle. Its own four kinds:
enum class TcRewardLook : uint8_t { Basic = 0, RankUp = 1, Advanced = 2, DogTags = 3 };

struct TcRewardMessage {
    static constexpr float kLeaves = 10.0f / 30.0f; // s, on its way out
    uint32_t number = 0u;         // another one for every message, 0 = there is none
    TcRewardLook look = TcRewardLook::Basic;
    float age_sec = 0.0f;
    char picture[64] = "";        // inside ui/art/persistence/
    char name[64] = "";           // text id or text; DogTags: whose they were
    int32_t points = 0;           // for the career, 0 = not shown
    TcDogTags tags{};
    int32_t tags_in_all = 0;      // the player has by now
    int32_t tags_of_theirs = 0;   // how often this pair has been taken
    int32_t tags_of_kind = 0;     // how many of the same kind there are
    float Stays() const { return look == TcRewardLook::RankUp || tags.kind == TcTagKind::SpyBySpy ? 7.0f : 5.0f; } // s, before it leaves (hudmpscreen, RewardMessageInfo)
};

struct TcPersonName {
    uint32_t who = 0u;            // their number in the match
    char name[kTcNameRoom] = ""; // what is to be read over their head
    TcPlayedBy mind = TcPlayedBy::Human; // as far as one may know: a spy of the others in disguise is a bot like many
};

struct TcScoreRow {
    char name[kTcNameRoom] = "";
    char clan[5] = "";            // without the brackets
    uint16_t place = 0u;          // among the whole side, from 1 on
    uint8_t team = 0u;
    uint8_t squad = 0u;           // 0 = none, 1 = ALPHA, 2 = BRAVO ...
    uint8_t cls = 0u;
    uint8_t rank = 0u;
    bool alive = true;
    bool is_you = false;
    bool in_your_squad = false;
    bool is_human = false;
    bool is_ai = false;           // an AI player, no bot of the game
    uint16_t kills = 0u;
    uint16_t deaths = 0u;
    uint16_t ping = 0u;
    int32_t score = 0;
    uint8_t level = 0u;           // Gun Master: which weapon they have got to, from 1 on
};

enum class TcRoundGain : uint8_t { Promotion = 0, Medal, Ribbon, DogTag, Star, Unlock, Count };

// Something won in a round, as the pages after it show it.
struct TcRoundAward {
    TcRewardLook look = TcRewardLook::Basic;
    TcRoundGain kind = TcRoundGain::Ribbon;
    char picture[64] = "";        // inside ui/art/persistence/
    char name[64] = "";           // text id or text
    char text[64] = "";           // text id: what it is given for, or what an unlock is
    int32_t times = 1;
    int32_t in_all = 0;           // times ever, with these
    int32_t points = 0;           // for the career, all times together
    // Of an unlock
    uint8_t by = 0u;              // TcUnlockWay::By
    uint8_t of = 0u;              // the rank or the TcSoldierClass that brought it
    uint8_t item = 0u;            // TcUnlockKind
    uint8_t value = 0u;           // which one of them
    int32_t need = 0;             // points it took
    char category[32] = "";       // text id: "ID_P_CAT_MAINWEAPON"
    char source[48] = "";         // text id or text: the class, the rank or the gun it comes from
};

// Points at which a bar of those pages is full and starts over.
struct TcRoundLevel {
    int32_t points = 0;
    char picture[64] = "";        // what comes with it; of the career the rank
    char name[64] = "";
    char category[32] = "";
};

// Such a bar: the career, a class or a kind of vehicle. `levels` has the last one reached before the round, all that the round has
// passed and the next one, which is missing at the very end.
struct TcRoundTrack {
    char name[48] = "";           // text id
    char picture[64] = "";        // whole name
    int32_t from = 0, to = 0;     // points before and after the round
    std::vector<TcRoundLevel> levels;
};

struct TcRoundEnd {
    bool active = false;
    uint8_t winner_team = 0u;     // 0 = draw
    char reason[48] = "";
    float next_round_sec = 0.0f;
    char best_squad[24] = "";
    int32_t best_squad_score = 0;
    char ace_name[3][kTcNameRoom] = {}; // three best players of the round
    int32_t ace_score[3] = {};
    int32_t your_score = 0;
    int32_t your_kills = 0;
    int32_t your_deaths = 0;
    int32_t your_tags = 0;        // dog tags taken in this round
    std::vector<TcRoundAward> awards;  // promotion, medals, ribbons, unlocks
    int32_t results[4] = {};      // tickets or kills of US and RU, kills of the four squads; rush: the attackers' tickets, M-COM stations left
    // The player's round, for TC's STATS
    char best_gun[64] = "";       // picture inside ui/art/persistence/
    char best_gun_name[64] = "";
    int32_t best_gun_kills = 0;
    int32_t best_streak = 0;
    int32_t best_feud = 0;        // kills of the same enemy without being killed by them
    float longest_headshot_m = 0.0f;
    float played_sec = 0.0f;
    int32_t award_score = 0;      // points for the career that the round itself does not count
    // Empty while nobody counts for the player's career (on a server)
    TcRoundTrack career;
    std::vector<TcRoundTrack> classes, vehicles;
    // When the pages change, s after the results are up
    float board_at = 4.0f, progress_at = 9.0f;
    float page_fade_s = 1.0f;
    // On the way to the results: the display fades, the picture turns white, then black
    float display01 = 1.0f;
    float white01 = 0.0f;
    float black01 = 0.0f;
    bool shown = true;            // the results are up
};

// What a remote gadget's screen needs.
enum class TcRemoteView : uint8_t { None = 0, Mortar = 1, Mav = 2, EodBot = 3, Launcher = 4, Soflam = 5 };
// The picture is the one of a device or of the mortar: neither the hands nor the gun of the player are in it.
inline bool LooksThroughDevice(TcRemoteView v) {
    return v == TcRemoteView::Mav || v == TcRemoteView::EodBot || v == TcRemoteView::Soflam || v == TcRemoteView::Mortar;
}

struct TcMortarStrike {
    Vec3 at{};
    float age = 0.0f;             // s
};
constexpr size_t kMostStrikes = 8u;
constexpr float kStrikeShows = 3.0f;

struct TcRemoteState {
    float age = 0.0f;             // s since taking over
    float health01 = 1.0f;
    float heat01 = 0.0f;          // robot: of its torch, 1 = has to cool down
    float near01 = 0.0f;          // 1 = its camera has come nearer (right mouse button)
    Vec3 at{};                    // where it is
    float yaw = 0.0f;             // where its camera or its tube points
    float stands_yaw = 0.0f;
    // Mortar
    bool smoke = false;
    float load01 = 1.0f;          // 1 = ready to fire
    Vec3 aim{};                   // where the shell comes down
    float radius_m = 0.0f;        // of the blast or the cloud
    float aside_deg = 0.0f;       // how far the tube turns to each side
    std::vector<TcMortarStrike> strikes; // where one's own shells have just come down
};

// Gun Master: how far the player has got in the list of weapons
struct TcGunMasterHud {
    struct Weapon {
        uint8_t held = 0u;        // 0 a main gun, 1 a pistol, 2 a launcher, 3 the knife
        uint8_t id = 0u;          // PrimaryWeaponId, SidearmId, KitGadgetId
        bool operator==(const Weapon&) const = default;
    };
    std::vector<Weapon> list;     // empty: another mode
    uint8_t level = 0u;           // the player's, from 0 on
    uint16_t kills = 0u, needed = 0u; // on it
    uint8_t best = 0u;            // how far the best of all has got ...
    bool leads = false;           // ... and that is the player
    int8_t moved = 0;             // 1 promoted, -1 demoted, so long ago:
    float moved_s = 0.0f;
    std::vector<uint8_t> ours, theirs; // how many of each side are at every weapon, at most 255
};

struct TcMatchHud {
    bool active = false;          // TC map: use TC's rules and HUD
    bool in_scene = false;        // a takedown has the player: no crosshair, nothing to press
    bool hurt_by_nobody = false;  // a fall or a fire: nowhere to point at
    uint8_t mode = 0u;            // GameMode
    uint32_t name_set = 0u;       // of the bots, see TcBotName
    std::vector<TcPersonName> people; // who is no bot, and whoever is not to be called by their own name
    bool IsAi(int64_t who) const {
        for (const TcPersonName& p : people) if (p.who == who) return p.mind == TcPlayedBy::Ai;
        return false;
    }
    TcSpyHud spy{};
    TcGogglesHud goggles{};

    // Round
    float round_time_sec = 0.0f;
    float preround_sec = 0.0f;    // > 0: countdown before the round, nobody may move
    bool waits_for_you = false;   // it does not even begin before the player deploys (never on a server)
    int32_t tickets[4] = {};      // [1] US, [2] RU; squad deathmatch: kills of squads 0..3
    uint8_t side = 0u;            // Squad Deathmatch: the player's own, 1 ALPHA to 4 DELTA. Two sides: 0, the uniform says it
    int32_t tickets_max = 0;
    float ticket_scale = 1.0f;    // more than TC's own number, for more players than it was made for
    uint8_t bleeding_teams = 0u;  // mask: 1 = US, 2 = RU losing tickets to flags
    uint8_t attackers = 0u;       // Rush: team that arms

    // Capture area you are standing in
    int8_t capture_cp = -1;
    TcCaptureState capture_state = TcCaptureState::None;
    float capture01 = 0.0f;       // how far the flag is up for whoever is taking it
    uint8_t capture_team = 0u;
    uint8_t capture_friends = 0u;
    uint8_t capture_enemies = 0u;

    float out_of_bounds_sec = -1.0f; // >= 0: seconds left to get back into the combat area

    // Down, revive, deploy
    TcLifeState life = TcLifeState::Alive;
    float man_down_sec = 0.0f;
    float respawn_sec = 0.0f;     // seconds until you may deploy
    char reviver[kTcNameRoom] = "";
    float spawn_protect_sec = 0.0f;
    std::vector<TcSpawnOption> spawns;
    Vec2 field_min{}, field_max{}; // x, z of the ground fought over, for the large map; equal: the objectives say it

    // Weapon in hand
    TcFireMode fire_mode = TcFireMode::Auto;
    uint8_t fire_mode_count = 1u; // how many modes the gun has ([V] switches)
    int32_t tube = -1;              // launcher in hand: rounds that are in it, -1 = something else
    uint8_t bolt = 0u, bolts = 0u;  // crossbow in hand: the CrossbowBolt on it and the ones along, a bit for each; 0 = something else
    int32_t mags_left = 0;
    bool light_on = false;
    bool bipod_ready = false;     // something to rest the bipod on
    float breath01 = 1.0f;        // breath left while holding it in a scope
    float crosshair_spread_deg = -1.0f; // half angle of the shot cone; < 0: the HUD estimates it
    bool on_friend = false;       // a comrade is under the cross
    bool launcher_under_gun = false; // the first gadget hangs under the rifle
    bool spot_denied = false;     // this frame: [Q] once too often
    float low_ammo01 = 0.3f;      // the display warns from this share of a magazine on
    float low_health01 = 0.3f;    // below this share of it the soldier hears their own heart
    float fuse_s = 25.0f;         // of a charge on a station
    uint8_t specialization = 0u;  // TcSpecialization
    uint8_t squad_specs = 0u;     // bit n = squad bonus n in effect

    // Squad
    uint8_t squad_id = 0u;        // 1 = ALPHA
    char squad_name[12] = "";
    std::vector<TcSquadMate> squad;
    std::vector<TcSquadInfo> squads;        // your side; empty: the screen counts score_rows

    // Career
    uint8_t rank = 0u;
    char rank_name[32] = "";
    int32_t career_score = 0;
    float rank01 = 0.0f;          // progress to the next rank
    int32_t kill_streak = 0;

    // Feeds and prompts
    std::vector<TcKillRow> kill_rows;       // newest last, at most kMostKillRows
    std::vector<TcMessage> messages;        // newest last, at most 3
    TcRewardMessage reward;
    std::vector<TcGrenadeWarning> grenades; // live grenades close enough to hurt, the nearest first
    std::vector<TcDownedMate> downed;       // fallen comrades nearby; nearest first, at most 12
    bool can_revive = false;      // the player carries a defibrillator
    float leader_sec = -1.0f;     // since the player has been told that they lead their squad, -1 = not now
    TcInteraction interact;
    TcQuickHint hint = TcQuickHint::None;  // what [Q] would arrange; the tooltip tells it when it is new
    TcObjectiveList objectives;
    TcTooltip tooltip;
    float base_opens_sec = 0.0f;  // Rush, > 0: the next base opens in so long; until then nobody sees its stations
    bool large_map = false;       // [M]
    bool show_fps = false;        // options screen or F-key; TC maps have no telemetry box
    float map_opacity = 1.0f;     // the options, too, and so are the next three
    bool key_hints = true, reload_hint = true;
    bool shakes = true;        // PictureOptions::hud_shake
    bool c4_as_in_tc = true;  // HandlingOptions, for the line that names the keys
    TcRemoteView remote = TcRemoteView::None;
    float remote_range_m = 0.0f;  // mortar: distance to the aim point; MAV, robot: distance to you
    float remote_limit_m = 0.0f;  // where the reach ends, 0 = nowhere
    TcRemoteState remote_state;
    float lock01 = 0.0f;          // guided launcher: 0..1 while locking on, 1 = locked
    Vec3 lock_at{};               // what it locks on to ...
    bool lock_by_laser = false;   // ... because somebody paints it
    TcKillCard kill_card;
    std::vector<TcScoreRow> score_rows;     // both teams, best first; at most 32 per team, and the player's own is always there
    std::vector<TcScoreRow> squad_rows;     // everybody in `squads`, the player's own squad first: most of them are not on the board
    TcRoundEnd round_end;
    TcServerRules server;        // what this server plays by, and what the screen may show there
    TcThrownOut thrown_out = TcThrownOut::No;
    TcGunMasterHud gun;
    TcWheelHud wheel;
    std::vector<uint8_t> wheel_kinds; // TcArmour of RenderFrameData::vehicles, 1 = a boat; empty: TC2's rules, or no vehicles
};

// The side of a match somebody is on: in Squad Deathmatch there are more of them than uniforms.
inline uint8_t TcOwnSide(const TcMatchHud& m, uint8_t uniform) { return m.side != 0u ? m.side : uniform == 2u ? uint8_t{ 2u } : uint8_t{ 1u }; }
// Squad Deathmatch: TC's text for the name of a side; without its files it is TcSquadName
inline const char* TcSideId(uint8_t side) {
    static constexpr const char* kIds[4] = { "ID_H_SDM_TEAM_0_SHORT", "ID_H_SDM_TEAM_1_SHORT", "ID_H_SDM_TEAM_2_SHORT", "ID_H_SDM_TEAM_3_SHORT" };
    return kIds[(side - 1u) & 3u];
}
inline int32_t TcTicketsOf(const TcMatchHud& m, uint8_t side) { return m.tickets[m.side != 0u ? (side - 1u) & 3u : side & 3u]; }

inline const char* TcSquadName(uint8_t squad_id) {
    static constexpr const char* kNames[] = {
        "NO SQUAD", "ALPHA", "BRAVO", "CHARLIE", "DELTA", "ECHO", "FOXTROT", "GOLF", "HOTEL",
        "INDIA", "JULIET", "KILO", "LIMA", "MIKE", "NOVEMBER", "OSCAR", "PAPA"
    };
    return kNames[squad_id < 17u ? squad_id : 0u];
}

// With more than sixteen squads on a side the names come round again: "ALPHA 2".
inline std::string TcSquadLabel(uint8_t squad_id) {
    if (squad_id == 0u) return TcSquadName(0u);
    if (squad_id == kTcSpySquad) return "SPIES";
    std::string o = TcSquadName(static_cast<uint8_t>((squad_id - 1u) % 16u + 1u));
    if (squad_id > 16u) o += " " + std::to_string((squad_id - 1u) / 16u + 1u);
    return o;
}

} // namespace turncoat

#pragma once

// What TC's rules add to soldiers, bullets and grenades. Only used on TC maps (WarSimulation::Impl::tc_rules_).

#include "../core/tc_destruction.h"
#include "../core/tc_held_model.h"
#include "../core/tc_rules.h"
#include "../core/tc_soldier_look.h"
#include "../core/tc_things.h"
#include "gun_feel.h"
#include "kit_loadout.h"

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace turncoat::assets { struct BoneTrs; struct AntClip; }

namespace turncoat::sim {

inline constexpr float kTcFovDeg = 70.0f; // TC's own setting as it comes, from top to bottom
// FIELD OF VIEW of the options changes only the view of somebody on foot who does not aim: all other cameras and all sights of TC
// say AllowFieldOfViewScaling = false. The lens of the gun in the hands goes along, so it keeps its size against the world.
inline float TcHandsLens(float more_view) {
    constexpr float kUsual = 55.0f;
    if (more_view == 0.0f) return kUsual;
    return rad_to_deg(2.0f * std::atan(std::tan(deg_to_rad(kUsual) * 0.5f) * std::tan(deg_to_rad(kTcFovDeg + more_view) * 0.5f) / std::tan(deg_to_rad(kTcFovDeg) * 0.5f)));
}

// "Who" is an index into the army, the player, or nobody.
inline constexpr uint32_t kTcMe = 0xFFFFFFFEu;
inline constexpr uint32_t kTcNobody = 0xFFFFFFFFu;

// Height of a soldier's head, chest, hips and eyes above the feet, by stance (0 standing, 1 crouched, 2 prone)
inline constexpr float kTcHeadAt[3] = { 1.62f, 1.10f, 0.30f };
inline constexpr float kTcChestAt[3] = { 1.30f, 0.85f, 0.25f };
inline constexpr float kTcHipsAt[3] = { 0.92f, 0.50f, 0.22f };
inline constexpr float kTcEyeAt[3] = { 1.62f, 1.10f, 0.34f };

// s from the last picture of a takedown back to what a soldier does otherwise
inline constexpr float kTcActOut = 0.2f;

// What somebody is hurt with, for the kill feed and the points.
enum class TcArmKind : uint8_t {
    None = 0,
    Gun = 1,       // id: PrimaryWeaponId
    Sidearm = 2,   // id: SidearmId
    Gadget = 3,    // id: KitGadgetId
    Grenade = 4,
    Knife = 5,
    Fall = 6,
    OutOfBounds = 7,
    Wreckage = 8,  // the M-COM charge, a building part
    GaveUp = 9,
    Fire = 10,
    Burst = 11,    // a gas bottle, a tank, an oil barrel
    Vehicle = 12   // id: TcWheel::no, with kRanOver when its wheels did it
};
struct TcArm {
    TcArmKind kind = TcArmKind::None;
    uint8_t id = 0u;
    uint8_t bolt = 0u;                 // of a crossbow: CrossbowBolt
};

// What somebody has done in a round, for the Battlelog (tc_diary.inl)
struct TcDiary {
    std::vector<std::pair<TcArm, int32_t>> kills;  // by weapon
    int32_t headshots = 0, knifed = 0, tags = 0;
    int32_t seconds = 0, class_s[4] = {}, spy_s = 0, spy_knifed = 0;
};

// A bullet, pellet, rocket or shell on its way.
struct TcRound {
    TcArm arm{};
    DestructHit direct = DestructHit::Bullet;
    DestructHit burst = DestructHit::RocketBlast;
    bool shell = false;                // blows up where it strikes
    bool fragments = false;            // 12 gauge frag round: a small burst that shakes nobody
    float suppression = 0.07f;         // what passing close by adds
    TcNearMiss near_miss{};
    float knock = 25.0f;               // the push of a hit
    TcBodyFactors body{};
    float power = 1.0f;                // share of the damage left after going through things and people
    uint32_t met[2] = { 0xFFFFFFFFu, 0xFFFFFFFFu }; // the last people it went through
    bool counted = false;              // as one of the player's hits
    bool scanned = false;              // a scanning bolt has done its work
    float blast_damage = 0.0f, blast_inner = 0.0f, blast_radius = 0.0f, blast_impulse = 0.0f;
    float dud_damage = 0.0f, dud_inner = 0.0f, dud_radius = 0.0f; // when it strikes before it is armed
    float arm_flight_s = 0.0f;
    float push = 0.0f, push_to = 0.0f, push_from_s = 0.0f; // a rocket's engine: m/s more every second, up to this speed, from then on
    uint8_t report = 0u;               // 1 = a shot to be heard (the first pellet of one), 2 = a silenced one
    uint32_t meant = 0xFFFFFFFFu;      // whom a bot fired it at, kTcNobody: at a place
    uint32_t inside = UINT32_MAX;      // object it is travelling through
    uint16_t inside_material = 0xFFFFu;
    float inside_left = 0.0f;          // m
    uint32_t target = 0u;              // guided: TcThing::id
    uint8_t seeker = 0u;               // ... and which seeker of the launcher found it
    Vec3 aim{};                        // ... and where the launcher pointed
    float behind = 0.0f;               // s: whoever fired it saw the match this late (PlayerInputState::tc_behind)
    // Fired from a vehicle (tc_wheels.inl)
    uint16_t off = 0u;                 // which one, counted from 1
    uint8_t wheel_gun = 0u;            // of TcWheelSpec::guns
    uint8_t material = 0u, blast_material = 0u; // what TC's table of materials calls the round and its explosion
};

enum class TcLife : uint8_t { Alive = 0, Down = 1, Dead = 2 };

// What a bot is good at, for life: 0..1, most are close to 0.5 (tc_bots.inl)
struct TcTalent {
    float aim = 0.5f;                  // holds the gun steady, leads a runner
    float reflex = 0.5f;               // how soon they react, how fast they turn
    float wits = 0.5f;                 // notices things, remembers them, takes cover, reloads in time, picks a good place
    float pace = 1.0f;                 // walks a little faster or slower than others
};

// What a bot is up to
enum class TcAim : uint8_t {
    Orders = 0, // goes where the commander wants the squad
    Flag,       // takes a flag (in Rush: blows up a station) of their own choice
    Fight,      // goes where it is loud
    Guard,      // looks after a place their side holds
    Sneak,      // alone, around the back, and lets the others walk past
};

// What goes on in a bot's head, apart from the shooting (tc_minds.inl)
struct TcMind {
    // The same for the whole round
    float team = 0.5f;                 // 0 plays for themself .. 1 talks, listens, waits for the others; a squad is much alike
    float apart = 0.0f;                // how far they are from the rest of their squad in that
    float calls = 0.5f;                // 0..1: how likely they are to call out or spot whom they see
    float throws = 0.3f;               // 0..1: how often they bring a hand grenade into it
    float tunnel = 0.35f;              // 0..1: how much they forget about everything else while they are at something
    float nerve = 0.5f;                // 0..1: 0 never wants to be the first through the door, 1 does not even think about it
    float likes[4] = {};               // how much they are for Flag, Fight, Guard and Sneak
    float temper = 0.0f;               // when things go badly: -1 gets careful .. 1 sees red
    float heeds = 0.5f;                // 0..1: how likely it is that something which is not right in front of them makes them drop what they are at
    float stays = 1.0f;                // how long they stay with one thing, next to others
    float puzzled = 0.0f;              // s until they have understood what is going on beside or behind them, and turn round
    float looks_s = 0.0f;              // s they stop running to look where that noise came from
    // What they remember beyond their own death
    struct Fell {
        Vec3 at{};
        float when = -1e9f;
        uint32_t by = 0xFFFFFFFFu;
        int16_t goal = -1;             // what they were after
    };
    std::array<Fell, 4> fell{};
    uint32_t falls = 0u;
    float heat = 0.0f;                 // 0 calm .. 1 fed up
    // Comrades have just gone down on the road ahead: how many, about where, and whether this one stops short of it
    float toll = 0.0f;
    Vec3 peril{};
    Vec3 menace{};                     // where they were shot from,
    bool menaced = false;              // if anybody knows
    bool short_of = false;
    // For now
    TcAim aim = TcAim::Orders;
    int16_t goal = -1;                 // the control point or M-COM station they have picked, below 0: that of the squad
    bool think = true;                 // has to make up their mind
    bool done = false;                 // the flag is taken, they are about to move on
    bool grenade = false;              // they mean to use one this time
    float since = 0.0f;                // s since they made up their mind,
    float until = 0.0f;                // and for how long that is good if nothing happens
    float radar_in = 60.0f;            // s until the next look at the map
    float radar_s = 0.0f;              // s they still have in mind what it showed
    float say_in = 0.0f;               // s until they might call out again whom they see
    float waited = 0.0f;               // s they have been lying in wait in front of the goal,
    float go_s = 0.0f;                 // and s they go in for, now that they have taken heart
    float held = 0.0f;                 // s they have waited for company on the way around
    // What they have taken up for the next few minutes. A death or two does not change it; after that they want to try something else
    TcAim stint = TcAim::Orders;     // Orders: nothing yet
    float stint_s = 0.0f;              // s that are left of it
    uint8_t stints = 0u;               // how many there have been
    bool torn = false;                 // the map has shown something that matters more to them
    uint8_t party = 0u;                // goes around together with everybody of this one (TcParty::no); 0: with nobody
    uint8_t party_road = 0u;           // and by this road
    float absorbed = 0.0f;             // 0..1: how much they are at something right now
    float calm_s = 0.0f;               // s since they last saw, heard or felt anything of the enemy
    float low_s = 0.0f;                // s they still keep low because somebody might notice them,
    float flat_s = 0.0f;               // and flat on the ground
    float stalk_s = 0.0f;              // s they have been after somebody's back with the knife; below 0: not again so soon
};

// Who has cut the current of a section and who sees to it, see tc_power.inl
struct TcPowerWatch {
    float back_in = -1.0f;             // s until it comes back by itself; below 0: it does not
    float steady_s = 0.0f;             // s during which it does not go out again
    float wits = 10.0f;                // s of darkness until somebody goes to put it right
    uint32_t by = 0xFFFFFFFFu;         // who has cut it,
    uint8_t team = 0u;                 // and for which side
    uint32_t sent = 0xFFFFFFFFu;       // the bot on the way to a cabinet
};

// Somebody who lies in wait in front of a goal, or goes in
struct TcWaiter {
    uint32_t who = 0u;
    Vec3 at{};
    bool goes = false;
};

// Four who play together, or just happen to be in the same squad
struct TcCrew {
    float skill = 0.4f;                // as TcMind::team
    bool good = false;                 // one of the few real teams
    bool listens = false;              // does what the commander says, for now,
    float listen_s = 0.0f;             // and s until that may change
    int16_t order = -1;                // an AI player who commands their side has sent them there, as TcMind::goal; below 0: nowhere (tc_commander.inl)
    float order_s = 0.0f;              // s that still counts
    bool obeys = false;                // and they do it
    Vec3 told{};                       // where one of them has seen somebody,
    float told_age = 999.0f;           // and how long ago; below 0: they are just saying it
    float wait_s = 0.0f;               // s the first ones have been waiting in front of the goal
    float go_s = 0.0f;                 // s: all of them go in now
    bool smoke = false;                // and somebody lays smoke for it
    int16_t way_goal = -1;             // one of them has said by which road to go around to this objective:
    uint8_t way = 0u;                  // by this one,
    float way_s = 0.0f;                // whoever sets out within so many s
};

// A few who go around together: one has the idea, and whoever deploys at the same place within the next moments may come along.
// Where the last ones have been shot down they gather first, get ready, and go on all at once.
struct TcParty {
    enum class Stage : uint8_t { OnTheWay, Ready, Go };
    uint8_t no = 0u;                   // as TcMind::party; 0: none
    int16_t goal = -1;                 // as TcMind::goal
    uint8_t road = 0u;                 // of the ways around to it
    uint8_t place = 0u;                // where they deploy, one of tc_places_
    uint8_t room = 0u;                 // so many more may join
    uint8_t smoke = 0u;                // so many of them bring some
    uint8_t frags = 0u;                // so many of them still throw a hand grenade now
    uint8_t beacons = 0u;              // so many of them bring a radio beacon
    float way = 0.0f;                  // m from where they deploy
    Stage stage = Stage::OnTheWay;
    float stage_s = 0.0f;              // s since that began, or since the first of them stand at such a place
    float open_s = 0.0f;               // s until it is too late to join
    Vec3 threat{};                     // from where they would be shot,
    bool hidden = false;               // unless the smoke is good
};

// What has given a spy away
enum class TcBlown : uint8_t {
    No = 0,
    Suspected, // somebody has looked twice
    Seen,      // somebody has seen the knife at work,
    Heard,     // or turned round because of the scream
    Hit,       // a bullet of theirs has struck, and they have seen whom
    Spotted,   // the player has pointed at them
    Joined,    // a comrade has appeared next to them
    Charge,    // they have laid hands on an M-COM station
    Tested,    // somebody has put a bullet into them, just to find out
};
inline constexpr const char* kTcBlownText[] = { "nothing", "looked twice", "saw the stab", "heard the stab", "shot you", "spotted you", "saw a comrade appear next to you", "saw you at the station", "tested you with a bullet" };

enum class TcSpyDoes : uint8_t { Walks = 0, Waits, Stalks, Slips, Hides, Hosts, Plants, Mines };

// What somebody has on them. Whoever joins a spy behind the lines comes with less than the others
enum class TcCarries : uint8_t { All = 0, Pistol, Knife, Gun, Launcher }; // the last two in Gun Master only: one thing, and the knife
inline KitEquipSlot TcMainSlot(TcCarries c) {
    switch (c) {
    case TcCarries::Pistol: return KitEquipSlot::Sidearm;
    case TcCarries::Knife: return KitEquipSlot::Knife;
    case TcCarries::Launcher: return KitEquipSlot::Gadget1;
    default: return KitEquipSlot::Primary;
    }
}

// Gun Master: one of the weapons that everybody gets through, ready to be handed out, and how far somebody has got
struct TcGunLevel {
    TcCarries carries = TcCarries::Gun;
    TcArm arm{};                      // what has to kill
    KitLoadoutSelection sel{};
    int32_t kills = 2;                 // TC's number
};
struct TcGunStep {
    uint8_t level = 0u;
    uint16_t kills = 0u;               // on it
    int8_t moved = 0;                  // the last time: 1 = up, -1 = down
    float moved_s = 99.0f;             // since then
    bool due = false;                  // the weapon has yet to change hands
};

// The one soldier of a side who goes about in the other side's uniform, and each of the comrades who have joined them (tc_spy.inl)
struct TcSpy {
    uint32_t who = 0xFFFFFFFFu;        // nobody
    uint32_t as = 0xFFFFFFFFu;         // whose name they go by
    bool covered = false;              // the others take them for one of theirs
    TcBlown why = TcBlown::No;       // what has given them away,
    uint32_t by = 0xFFFFFFFFu;         // and who has noticed
    float open_s = 0.0f;               // s in which somebody may notice: they have just used the knife, or somebody saw a comrade join them
    float unseen_s = 0.0f;             // s since anybody who knows has last seen them
    float next_s = 0.0f;               // s until their side may send another one
    float on_s = 0.0f;                 // s they have been at it
    float through = 0.0f;              // 0..1: how many of the others stand between them and their own people
    std::array<uint32_t, 3> guests{ 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu }; // who has joined them there and is still about
    bool quiet = false;                // hardly anybody looks: a bot would join them now (one may do so at any time)
    bool beacon_left = true;           // still has one with them that looks like the others' own,
    uint32_t beacon = 0u;              // or has put it down: a TcThing, 0 = none there,
    bool beacon_quiet = false;         // and a bot would come out of it now
    float gather_s = 0.0f;             // s those who came by it wait for each other
    uint32_t mark = 0xFFFFFFFFu;       // whose back those guests are after,
    float mark_s = 0.0f;               // and for how long already
    float host_in_s = 0.0f;            // s until they look for a quiet corner again to let others join
    float look_s = 0.0f;
    // What a bot is about to do
    TcSpyDoes does = TcSpyDoes::Walks;
    uint32_t shuns = 0xFFFFFFFFu;      // has seen that one coming, who wants to know who they are
    uint32_t prey = 0xFFFFFFFFu, spared = 0xFFFFFFFFu; // who is next; who has been given up,
    float spared_s = 0.0f;             // and for how much longer
    uint8_t station = 0u;              // Rush: the M-COM they have a charge for,
    bool sets = false;                 // and they are at it
    float charge_s = 0.0f;             // s until they think about that again
    float mine_s = 2.0f;               // a comrade of theirs: s until they look for a place for the next claymore,
    float mine_yaw = 0.0f;             // and which way it is to face
    uint32_t node = 0xFFFFFFFFu;       // where they walk to
    std::array<uint32_t, 48> road{};   // and how: places some metres apart, the last one first
    uint32_t road_n = 0u;
    uint32_t goal = 0xFFFFFFFFu;       // the end of it
    float plan_s = 0.0f;               // s until they look for a better one
    uint32_t avoid = 0xFFFFFFFFu;      // did not get through there,
    float avoid_s = 0.0f;              // and will not try again for so long
    Vec3 to{};                         // the last metres: right there,
    bool straight = false;             // without a road
    bool runs = false;
    bool struck = false;               // has just put somebody down
    float pace = 1.0f;                 // share of the walking speed
    float left_s = 0.0f, think_s = 0.0f, idle_s = 0.0f; // s for this; s until the next thought; s since the last one they got
    float bold = 0.0f;                 // so many witnesses they put up with
    Vec3 anchor{};
    float held_s = 0.0f;               // s they have not got away from there
};

// A cell of 2 m somebody has run through lately: how many, and their places and directions summed up
struct TcTread { int32_t cell = INT32_MIN; float men = 0.0f, when = 0.0f, x = 0.0f, z = 0.0f; Vec3 at{}; };
constexpr uint32_t kTreads = 8192u;

// The way over something they are on, with TC's animation fitted to it (tc_climbs.inl)
struct TcClimb {
    static constexpr uint32_t kSteps = 20u;
    // At one moment: s of the clip; where the body is, from where it began (m); how high the clip is lifted and how far it sways to
    // the left; where somebody who runs would have the feet; how high the hips are
    struct At { float clip = 0.0f, ahead = 0.0f, up = 0.0f, aside = 0.0f, floor = 0.0f, hips = 0.0f; };
    ClimbLook look{};
    const assets::AntClip* clip = nullptr;
    float begins = 0.0f, over = 0.0f;  // s: before and after it they run
    float grip = -1.0f, frees = -1.0f; // s of the clip: meanwhile the hand lies on the edge
    std::array<At, kSteps + 1u> at{};
    At now(float t) const;
};

// How a soldier looks from outside, as far as that takes time: their pose needs to know since when (tc_looks.inl). A time
// below 0 means that it does not happen, or was over long ago.
struct TcLooks {
    bool fresh = true;                 // has just come onto the field
    HeldItemKey item{};                // in their hands,
    bool gone = false;                 // or it has just left them
    uint8_t stance = 0u, before = 0u;  // standing, crouching, lying; and the one they came from
    float changed = -1.0f;             // s since they began to get up or down
    float drawn = -1.0f;               // s since they took that into their hands
    float shot = -1.0f, flash = 0.0f;  // s since the last shot; the timer of the muzzle flash, which tells of new ones
    float reload = -1.0f, reload_len = 0.0f;
    float put = -1.0f;                 // s since they began to throw or put down what is in their hands
    float throws = -1.0f;              // s since they began to throw a grenade
    float air = -1.0f;                 // s since they left the ground
    float pace = 0.0f;                 // m/s, a tick ago
    float lowers = 0.0f;               // 0..1: the gun is down because of a comrade in front of it
    std::shared_ptr<const TcClimb> climb; // the way over something, and
    float climbed = 0.0f;              // s since it began;
    bool climbs = false;               // the simulation still has them on it
    Vec3 climb_left{};                 // how far the body is from where the simulation has them, in the world
    bool climb_ends = false;           // it is over, and that fades
    float floor_y = 0.0f;              // the floor they were on a tick ago; the simulation takes a kerb or the platform's edge at once,
    float step = 0.0f, step_v = 0.0f;  // so the body is still seen this much higher and follows, at m/s
    float at_x = 0.0f, at_z = 0.0f, gets_on = 0.0f; // where they were a tick ago, and how fast they have really got on since then, m/s
    float hit = -1.0f, hit_before = -1.0f; // s since the last hit; how old the one before it was then, if they still reacted to that
    uint8_t hit_side = 0u, hit_row = 0u; // from the front, back, left, right; so many in a row
    float went = 0.0f;                 // m/s, the fastest of the last moments
    float stopped = -1.0f;             // s since they came to a halt,
    uint8_t stop_from = 0u;            // out of a walk, a run, a sprint (1 to 3)
    bool dives = false;                // went down onto the belly out of a sprint
    float bipod = -1.0f, bipod_up = -1.0f; // s since the hand began to fold it out; since the gun was lifted again
    float bipod_high = -1.0f, bipod_yaw = 0.0f; // what it stands on, above the feet; where they looked then
    Vec2 bipod_reach{};                // from there to there that is ahead of them
    float feet = 0.0f;                 // where their feet point (yaw); on the spot the look goes ahead of them
    uint8_t turn = 0u;                 // stepping round: 1 left by 90 degrees, 2 left by 180, 3 right by 90, 4 right by 180
    float turned = -1.0f, turn_from = 0.0f;
    // At a mortar: only for the picture, the simulation knows them where they stand
    uint32_t post = 0u;                // the one they fire
    Vec3 post_at{};
    float post_yaw = 0.0f, post_aim = 0.0f; // the way it is turned, and is to be
    float post_work = 99.0f;           // s since they took a shell
    float at_post = 0.0f;              // 0..1: they are there
};

// Something a bot needs both hands for: it comes out of the pocket, is thrown or put down, and then the gun comes up again.
struct TcTask {
    KitGadgetId id = KitGadgetId::None; // None = a hand grenade, which leaves the gun in the other hand
    uint8_t slot = 0xFFu;              // gadget 1 or 2 has one less afterwards
    float t = -1.0f;                   // s since it began, below 0 = nothing to do
    float begins = 0.0f;               // when it is in the hand,
    float out = 0.0f;                  // when it leaves it,
    float over = 0.0f;                 // and when the hands are free
    bool still = false;                // they kneel down for it and stay where they are
    Vec3 to{}, vel{};                  // where it is to land; how fast a grenade was meant to fly
    float yaw = 0.0f;                  // which way they look meanwhile
};

// What a bot is on the way to: a fallen soldier's kit, a bag, or a comrade who offers one
enum class TcFetch : uint8_t { Nothing = 0, Kit = 1, Ammo = 2, Medkit = 3, Offer = 4, Breaker = 5 };

struct TcSoldier {
    TcLife life = TcLife::Alive;
    uint8_t perks = 0u;                // bit n = bonus n of TcSpecialization, own or from the squad
    bool cost_due = false;             // the next deployment takes a ticket
    float protect = 0.0f;              // s: cannot be hurt just after deploying ...
    bool protect_ends = false;         // ... until they do something
    float unspottable = 0.0f;          // s: nobody can mark them, after smoke has burst round them
    float since_hurt = 99.0f;
    Vec3 knock{};                      // m/s: the push of all the bullets that struck them in the same instant
    float suppression = 0.0f;
    float lowers_s = 0.0f;             // so long their gun is still down because of a comrade in front of it
    float glare = 0.0f;                // 0..1: somebody's lamp in their eyes (tc_glare.inl),
    float glare_yaw = 0.0f;            // which way it comes from,
    uint32_t glare_by = 0xFFFFFFFFu;   // and whose it is
    float suppress_hold = 0.0f;
    float since_suppressed = 99.0f;
    uint32_t suppressor = kTcNobody;
    float down_left = 0.0f;            // s: how long a medic can still help
    float down_harm = 0.0f;
    float since_down = 99.0f;
    bool dropped = false;              // the gun has fallen out of their hands

    struct Wound { uint32_t by = kTcNobody; float harm = 0.0f; float age = 99.0f; };
    std::array<Wound, 4> wounds{};     // who had a share in it

    int32_t score = 0;
    float since_kill = 99.0f;
    uint8_t multi_kill = 0u;
    uint16_t streak = 0u;              // kills since deploying
    uint16_t bad_run = 0u;             // deaths without a kill
    uint32_t last_harmed = kTcNobody; // enemy this soldier hurt last, and when
    float since_harmed = 99.0f;
    uint32_t last_victim = kTcNobody;
    uint32_t killer = kTcNobody;      // who brought this soldier down
    TcArm arm_of_death{};
    uint32_t reviver = kTcNobody;

    // Help with a defibrillator
    uint32_t medic = kTcNobody;       // bot on the way to this soldier
    uint32_t patient = kTcNobody;     // whom this bot is on the way to
    float rescue_s = 0.0f;             // since setting out
    float at_patient = 0.0f;           // s the bot has been kneeling there
    float foe_near = 0.0f;             // s an enemy has been within reach of the paddles in their hands
    float hope = 0.0f;                 // 0..1, drawn when going down: few have a comrade who takes the risk

    bool reloading = false;            // last tick
    bool opens_fire = false;           // a bot: the first round of a burst has just left
    bool below_half = false;

    // What the round is about
    uint8_t zone = 0xFFu;              // control point whose area they stand in
    float zone_s = 0.0f;               // for how long
    int8_t crate = -1;                 // bot: M-COM station it is on the way to, to arm or disarm it

    // Bots: the gun in their hands
    TcTalent talent{};
    float late = 0.0f;                 // s the shot that is due now comes too late for its cadence
    float ready = 0.0f;                // 0..1: stood still and looked that way when the enemy came into view
    GunFeel feel{};                    // spread and kick, as in the player's hands
    SightDrift sway{};
    uint8_t gun_stance = 0u;           // as of the last tick
    bool aims = false;                 // looks through the sight
    bool hushed = false;               // the last shot came through a silencer
    float aim_x = 0.0f, aim_y = 0.0f;  // how far off the aim is in this burst (radians)
    float launcher_wait = 0.0f;        // s until another rocket or 40 mm grenade makes sense
    int16_t burst_left = 0;
    int16_t reserve = 0;               // rounds beyond the magazine
    int16_t pistol_reserve = 0;        // the same for the pistol
    uint8_t wears = 0xFFu;             // class whose clothes they still wear since they took another one's kit, 0xFF = their own
    TcFetch fetches = TcFetch::Nothing; // hurt or hardly a round left: what they are on the way to
    bool at_bag = false;               // close enough to it
    uint32_t fetch = 0u;               // which kit (TcKit::id) or bag (TcThing::id)
    float fetch_wait = 0.0f;           // s until they look around for one again
    uint8_t launcher_rounds = 0u;
    uint8_t bolt = 0u;                 // CrossbowBolt on the crossbow

    // Bags, sensors and what else bots carry (tc_gadgets.inl)
    uint8_t gadget_left[2] = {};       // of gadget 1 and 2, what can be put down
    float gadget_wait = 0.0f;          // s until the hands are free for the next one
    int16_t post = -1;                 // goal of goal_fields_ this bot stands guard at
    uint32_t errand = UINT32_MAX;      // nav node where it wants to put a charge or a sensor first ...
    bool errand_there = false;         // ... and has arrived
    float errand_yaw = 0.0f, errand_s = 0.0f;
    // Where they walk and stand (tc_bots.inl)
    float lane = 0.0f;                 // a little to one side of the others of the squad; changes slowly
    float easy = 0.0f;                 // s: does not run
    float pause = 0.0f;                // s: stops and looks around
    float company = 0.0f;              // s they wait for whoever comes the same way around, close behind
    float queue = 0.0f;                // s: waits until there is room ahead
    float waited = 0.0f;               // s: spent in that queue lately; the longer, the further they will walk to get around it
    float halt = 0.0f, halt_wait = 0.0f; // s: has stopped to shoot; until the next time
    float dash = 0.0f;                 // s: runs for the next corner, whoever shoots
    float hold = 0.0f;                 // s: stays where they are out of sight, unless they see somebody
    float guns_up = 0.0f;              // s: does not run, ready to shoot
    int16_t place_goal = -1;           // the objective (goal_fields_) at which they have a place of their own,
    uint16_t place = 0xFFFFu;          // which one
    bool place_waits = false;          // whether it is one of those for waiting until all go in,
    bool stands_by = false;            // and that only because there was no room at the objective itself
    int16_t asks = -1;                 // wants one there
    bool asks_waits = false;
    float place_idle = 0.0f;           // s: has neither been there nor on the way
    float no_room = 0.0f;              // s: all were taken; asks again later
    float flee_s = 0.0f, flee_x = 0.0f, flee_z = 0.0f; // runs from a grenade
    uint32_t client = kTcNobody;      // who has asked for a bag
    float client_s = 0.0f;
    uint32_t served_by[2] = {};        // medic crate and ammo bag this soldier stands at (TcThing::id), and since when not
    uint32_t thanked = 0u;             // the last bag of the player's they said thanks for
    float unserved[2] = { 9.0f, 9.0f };
    float supply_s = 0.0f;             // time at the ammo bag
    float healed = 0.0f;               // by that crate, since its owner last got points for it
    TcCarries carries = TcCarries::All;
    bool strikes = false;              // ... or somebody will in a moment: no more hiding
    uint8_t uniform = 0u;              // the side whose clothes they wear, 0 = their own
    bool masked = false;               // in the other side's uniform, and nobody has noticed. Changes between two ticks only
    Vec3 doubts{};                     // whose beacon is that? A few shots will tell,
    float doubts_s = 0.0f;             // for so much longer,
    uint32_t doubted = 0u;             // and once is enough for each of them
    uint32_t heads_for = 0xFFFFFFFFu;  // a nav node they make for, whatever else they have in mind
    float heads_s = 0.0f;              // ... for so long
    float astray_s = 0.0f;             // far from all ways on foot for so long
    float astray_m = 0.0f;             // ... and so far when that began
    // Somebody else has told them what to do: the head of an AI player, or one who leads their squad (tc_thinkers_fight.inl)
    bool led = false;                  // they do not make up their own mind for now,
    uint32_t walks_to = 0xFFFFFFFFu;   // this nav node is where they are wanted; nowhere in particular: the objective of TcMind::goal
    float walks_close = 1.5f;          // m: that is close enough; 0: from there it goes on
    bool steps = false;                // an AI player: straight to `steps_to`, where no way leads: into an elevator and out of it (tc_thinkers_spots.inl),
    Vec3 steps_to{};
    Vec2 calls{};                      // and they look that way (x, z), so that its doors open
    // Is that really one of ours, with nothing but a knife in hand? (tc_checks)
    uint32_t life_no = 0u;             // no two deployments of a round have the same
    uint32_t checks = kTcNobody;      // whom they go after to find out,
    float checks_s = 0.0f;             // for so long already,
    float lost_s = 0.0f;               // without having seen them for so long;
    float aims_s = 0.0f;               // s since they have been taking aim,
    uint8_t tries = 0u;                // and so many shots
    float stops_s = 0.0f;              // s until "friendly fire!" gets through to whoever has taken them for an enemy
    uint32_t lets_pass = 0u;           // the `life_no` of somebody they need not look at again
    uint32_t checked_by = kTcNobody;  // who comes after them for that
    float checked_s = 0.0f;            // s until somebody else may
    // Where shots at one of their own hurt (tc_friendly_fire.inl)
    float in_way_s = 0.0f;             // bot: one of theirs has been in front of the gun for so long,
    bool reckless = false;             // and it has not noticed, or does not care
    float wary_s = 0.0f;               // s they still remember that some of theirs are about
    float aside_s = 0.0f, aside_x = 0.0f, aside_z = 0.0f; // takes a step out of that line,
    float aside_wait = 0.0f;           // and not again before so many seconds
    float sorry_s = 0.0f;              // s until they say so
    bool mistaken = false;             // takes the one of `checks` for an enemy, and is wrong
    float mixed_up_s = 0.0f;           // spy: s until the next comrade may get them wrong
    float sensed[kMaxSides] = {};      // s: a motion sensor of that side has just felt this soldier
    uint32_t sensed_by[kMaxSides] = { kTcNobody, kTcNobody, kTcNobody, kTcNobody };
    KitGadgetId sensed_with[kMaxSides] = {};

    // Their part in a takedown with the knife (tc_takedown.inl)
    int16_t scene = -1;                // the one of tc_takedowns_ that holds them
    uint8_t act = 0u;                  // 0 none, else 1 + 8 * stance of the victim + 2 * side + (1: they are the victim);
                                       // the dead keep it, they lie as the scene has left them
    float act_t = 0.0f;                // s since it began
    float act_out = 0.0f;              // s since they were let go

    // How they go down when no explosion throws them (tc_falls.inl)
    uint8_t fall = 0u;                 // 0 none, else 1 + which of TC's deaths
    bool rests = false;                // the body has come to rest
    float let_go = 0.0f;               // s after the hit: the body gives way, physics may have it
    Vec3 drift{};                      // m/s: what is left of the run; later how fast the body moves

    // Whoever lies on a slope or on stairs lies along them: rise of the ground (m per m) ahead and to the right, as it shows
    // now and as it is
    float rise[2] = {};
    float rise_to[2] = {};

    // Somebody helped them: getting up from the back (1) or the stomach (2), for how long already, and how they lay there
    uint8_t helped = 0u;
    float helped_t = 0.0f;
    std::shared_ptr<const std::vector<assets::BoneTrs>> lay;
    TcLooks looks{};
    TcTask task{};
};

// Two people in a takedown. Side: 0 from behind, 1 from ahead, 2 from the victim's left, 3 from their right.
struct TcTakedown {
    uint32_t who[2] = { kTcNobody, kTcNobody }; // attacker, victim
    bool in[2] = {};                   // still held by it
    uint8_t act = 0u;                  // of the attacker
    float t = 0.0f;
    bool stabbed = false;
    Vec3 at{};                         // where the scene has its origin, and which way it faces
    float yaw = 0.0f;
    Vec3 from{};                       // the attacker comes from here
    float from_yaw = 0.0f;
    TcTagKind tags = TcTagKind::Plain; // what the attacker is about to get
};

// Something a soldier has put down, stuck to a wall or thrown: crates and bags, charges, mines, sensors, beacons.
struct TcThing {
    uint32_t id = 0u;                  // never used twice in a round
    KitGadgetId kind = KitGadgetId::None;
    uint8_t team = 0u;
    uint32_t owner = kTcNobody;
    Vec3 pos{};                        // the point it stands on
    Vec3 vel{};
    Vec3 normal = { 0.0f, 1.0f, 0.0f }; // of what it stands on
    float yaw = 0.0f;
    bool resting = false;
    float still = 0.0f;                // s since it came to rest, or in the air until then
    float health = 1.0f;               // 0 = taken away at the end of the tick,
    float smoulders = -1.0f;           // or once it has smoked for so long (s); below 0 it does not
    float due = 0.0f;                  // s until it does its work again
    float fuse = -1.0f;                // >= 0: goes off then
    float orphan = 0.0f;               // s since its owner went down
    float spotted = 0.0f;              // s: the other side has it on the map
    uint8_t party = 0u;                // of somebody on a way around with others (TcParty::no): who deploys at it goes on with them
    bool fake = false;                 // a spy has put it there: looks like one of the other side's
    float painted = 0.0f;              // s: the other side's laser designator marks it
    uint32_t painted_by = kTcNobody;  // ... that of this person
    float look_yaw = 0.0f, look_pitch = 0.0f; // a laser designator: where it was left looking,
    uint32_t looks_on = 0u;            // what it is on there,
    float looks_s = 0.0f;              // and for how long
    float since_hurt = 99.0f;
    uint32_t placement = UINT32_MAX;   // what it sticks to
    uint32_t piece = kNoMeshPiece;
};

// A 40 mm smoke round has burst here: nobody sees through.
struct TcSmokeCloud {
    Vec3 pos{};
    float radius = 7.0f;
    float age = 0.0f;
};

// The player's body and hands on a TC map (tc_player.inl).
struct TcPlayerState {
    const TcMovementRules* move = nullptr;   // set by the simulation on TC maps: TC's rules apply
    const TcSoldierRules* soldier = nullptr;
    uint8_t perks = 0u;                       // as in TcSoldier
    uint8_t ground = 0xFFu;                   // TcSurface under the feet, 0xFF = not known
    TcCarries carries = TcCarries::All;     // a spy has only a knife and a radio beacon with them
    bool spy = false;
    bool hurt_by_nobody = false;              // the last thing that hurt was a fall or a fire
    Vec3 shake{};                             // of the view by explosions, radians: pitch, yaw, roll. Never of the aim
    uint8_t gear_team = 0u;                   // side the kit is from that they picked up, 0 = it is the one they deployed with
    KitId wears = KitId::Assault;             // then: whose uniform they still have on

    // Body
    uint8_t stance = 0u;                      // 0 standing, 1 crouched, 2 prone; on the way there while stance_left > 0
    bool on_the_ground = false;               // lying down or getting up: both hands are needed
    float stance_left = 0.0f, stance_total = 0.0f;
    float eye_from = 1.6f, eye_t = 0.0f, eye_s = 0.0f; // the eyes are faster down than the body and slower up
    Vec2 stick{};                             // where the keys want them to go: right, ahead
    const TcSpecialMove* vault = nullptr;    // under way
    float vault_t = 0.0f;
    Vec3 vault_from{}, vault_dir{};
    float vault_up = 1.0f, vault_along = 1.0f, vault_end_y = 0.0f; // stretched to fit the obstacle
    float dive_t = -1.0f;                     // >= 0: diving to the ground
    float dive_shows = 0.0f;                  // s the arms still go down with them: out of a sprint, on the ground or in the air
    bool let_go = true;                       // lying: the keys that get them up have been free since
    float since_jump = 9.0f, since_land = 9.0f;
    Vec3 pushes{};              // how fast they wanted to go this tick, whatever stopped them: panes break by it
    float step_m = 0.0f;                      // walked since the last footstep
    float fall_hurt = 0.0f;                   // the simulation takes it off the health
    bool vaulted = false;                     // this tick

    // Hands
    float busy = 0.0f;                        // s until they can fire or aim again
    bool busy_shooting = false;               // only because of a launcher's shot: one goes on aiming
    float draws = 0.0f, sight_in = 0.0f;      // of that, for what is just being drawn; aiming works before it is all the way up
    bool raise = false;                       // what they hold has to come up first: they have just been helped
    float zoom = 0.0f;                        // 0 from the hip .. 1 the shots go where the sight looks
    float nears = 0.0f;                       // the same for the view, which takes a little longer
    float goggles = 0.0f;                     // the same for a spy's goggles
    bool comrade_ahead = false;               // somebody of theirs stands right in front of the gun ...
    bool lowers = false;                      // ... and it is one that goes down then
    bool resting = false;                     // the gun stands on its bipod ...
    float rested_s = 0.0f;                    // ... or could: for so long
    bool light = true;                        // the lamp under the barrel is on, as TC hands guns out; [T] switches it
    GunFeel feel{};                           // spread and kick; what PlayerState shows of it (recoil_*, weapon_bloom_*) counts
    SightDrift drift{};
    bool fresh_pull = true;                   // no shot yet since the trigger was pulled or a magazine went in
    float rest_yaw = 0.0f;                    // where the gun on its bipod pointed when it was set down
    float throw_in = 0.0f;                    // s until the grenade leaves the hand
    bool holds = false;                       // its pin is out, and it stays in the hand until the key is let go
    bool stab = false;                        // [F]: a quick blow, then back to the gun
    KitEquipSlot before_stab = KitEquipSlot::Primary;

    // Gadgets
    KitGadgetId in_hand = KitGadgetId::None;
    float out_in = 0.0f;                      // s until the thing in hand stands, flies or does its work
    KitGadgetId out_id = KitGadgetId::None;
    uint8_t out_slot = 0u;                    // gadget 1..3
    bool gone = false;                        // it has left the hand
    bool leave = false;                       // nothing left to put down: back to the gun
    KitGadgetId steers = KitGadgetId::None;   // out there: the tablet in the hand takes over
    int16_t loaded[3] = { -1, -1, -1 };       // launchers: rounds in the tube of gadget 1..3, -1 = as it comes
    uint8_t gun_above = 0u;                   // PrimaryWeaponId of the gun gadget 1 hangs under, 0 = it is carried on its own
    float lock01 = 0.0f;                      // guided launcher or laser designator: 1 = locked on
    Vec3 lock_at{};                           // for the HUD: what it locks on to, and whether because somebody paints it
    bool lock_by_laser = false;
    float torch_s = 0.0f;                     // s the repair tool has been burning
    float torch_heat = 0.0f, torch_due = 0.0f;
    bool torch_hot = false;                   // too hot, has to cool down first
    float supply[6] = {};                     // s at an ammo bag for: main gun, sidearm, grenades, gadget 1..3

    // Coming down from the sky: a radio beacon in the open
    bool in_the_air = false;
    bool canopy_open = false;
    float canopy = 0.0f;                      // 0 folded .. 1 open
    float canopy_yaw = 0.0f, canopy_turn = 0.0f; // where it glides to, rad and rad/s
    bool jump_before = false;

    // Trigger
    std::array<uint8_t, static_cast<size_t>(PrimaryWeaponId::Count) + kTcSidearmCount> modes = [] { // TcFireMode chosen for each gun and pistol, 0xFF = as it comes
        std::array<uint8_t, static_cast<size_t>(PrimaryWeaponId::Count) + kTcSidearmCount> m{};
        m.fill(0xFFu);
        return m;
    }();
    uint8_t& ModeOf(const KitLoadoutSelection& sel, bool sidearm) {
        const size_t guns = static_cast<size_t>(PrimaryWeaponId::Count);
        return modes[sidearm ? guns + std::min<size_t>(sel.sidearm_id, kTcSidearmCount - 1u) : std::min<size_t>(sel.primary_weapon_id, guns - 1u)];
    }
    uint8_t bolt = 0xFFu;                     // CrossbowBolt on the crossbow, 0xFF = the one of the loadout
    bool new_bolt = false;                    // it has just been changed
    uint8_t BoltOn(const KitLoadoutSelection& sel) const { return bolt < kCrossbowBolts && ((sel.bolts >> bolt) & 1u) != 0u ? bolt : sel.bolt; }
    float until_shot = 0.0f;
    float since_pull = 9.0f;                  // s since the trigger was pulled and not used
    uint8_t burst_left = 0u;
    bool bolt_due = false;                    // has to be worked before the next shot
    float bolt_left = 0.0f;
    bool aim_again = false;                   // the bolt took the eye off the sight: the key has to be pressed anew
    bool shell_by_shell = false;              // this reload

    // While they are not on the field, the camera looks at somebody else (TC's killer and spawn cameras) or stands
    // where the level says
    enum class Watch : uint8_t { None, View, Comrade, Killer, Remote };
    Watch watch = Watch::None;
    Vec3 watch_at{};                          // feet, or where the camera stands
    Vec3 watch_dir{ 0.0f, 0.0f, 1.0f };
    float watch_yaw = 0.0f, watch_eye = 1.6f, watch_fov = 55.0f;
    bool watch_self = false;                  // Remote: their own body can be in the picture

    // In a takedown with the knife (tc_takedown.inl)
    uint8_t scene = 0u;                       // 1 attacking, 2 being attacked: hands and feet do what the scene says
    float scene_view = 0.0f;                  // 0..1: how far the camera follows it
    Vec3 scene_eye{}, scene_dir{ 0.0f, 0.0f, 1.0f }, scene_up{ 0.0f, 1.0f, 0.0f };
};

// What the player steers from afar, or the mortar they work at (tc_remote.inl).
struct TcRemote {
    KitGadgetId kind = KitGadgetId::None;
    uint32_t thing = 0u;                      // TcThing::id
    float since = 0.0f;                       // s
    float yaw = 0.0f, pitch = 0.0f;           // where its camera looks; mortar: where the tube points
    float zoom = 0.0f;                        // 0..1
    Vec3 at{}, eye{};
    Vec3 vel{};                               // MAV
    float speed = 0.0f, fall = 0.0f;          // robot
    float heat = 0.0f;                        // of its torch
    bool hot = false;
    bool working = false;                     // its arm does something
    float keyed = 0.0f;                       // robot at an M-COM station: s that [E] has been held
    float range = 120.0f, load = 0.0f;        // mortar: m to where the shell comes down, s until the next one
    bool smoke = false;
};

// What the sight of a guided launcher or a laser designator is on (tc_gadgets.inl).
struct TcLock {
    uint32_t thing = 0u;                      // TcThing::id, 0 = nothing
    uint8_t seeker = 0u;                      // which of the two found it
    float on_it = 0.0f;                       // s
    float lost = 0.0f;                        // s since it has left the sight
    float other = 0.0f;                       // s that another one has looked better
};

// A mortar shell on its way.
struct TcFallingShell {
    Vec3 at{}, from{};
    float tube_s = 0.0f;               // s until it leaves the tube
    float in_s = 0.0f;                 // ... and until it strikes
    uint32_t by = kTcNobody;
    uint8_t team = 0u;
    bool smoke = false;
};

// How the round stands (tc_modes.inl).
struct TcMatch {
    uint8_t stage_bit = kModeBitConquest; // what stands on the map
    float time_s = 0.0f;               // since the fighting began
    bool hold = false;                 // nothing starts before the player has deployed
    float preround_s = 0.0f;           // > 0: countdown, everybody stands still
    float scale = 1.0f;                // tickets next to TC's own number, for more players than it was made for
    int32_t tickets_max = 0;
    int32_t kills[kMaxSides] = {};     // deathmatch, by side
    int32_t told_kills[kMaxSides] = {}; // what the commanders know of it
    uint8_t ahead = 0u;                // side that was in front last
    float lead_told = -1e3f;           // Squad Deathmatch: when that was said (time_s)
    float ends_s = 0.0f;               // Team Deathmatch and Domination: when the sides change ends (time_s),
    float ends_kept_s = 0.0f;          // ... and until when each of them keeps to its new one
    float bleed_due[2] = {};
    uint8_t bleeding = 0u;             // bit 0 US, bit 1 RU
    uint8_t all_held = 0u;             // side that holds every flag
    uint8_t told_low = 0u;             // bit per side: "tickets low" was announced
    float fallback_s = 0.0f;           // Rush, > 0: a base has fallen, and the next one opens in so long. Until then the attackers stay on their old ground
    float list_s = -1.0f;              // >= 0: the next list of objectives comes up in so long,
    bool list_fallen = false;          // ... about the base that has fallen
    bool overtime = false;             // no tickets left, but a charge is ticking
    bool event = false;                // the first base has fallen: pilots, bombs, the park entrance comes down
    float event_s = 0.0f;              // since the bombs; below 0 the pilots are still on their way
    float over_s = 0.0f;               // since the end of the round
};

// A link through a hole in a wall, between two places of the bots' floor
struct TcWay { uint32_t a = 0u, b = 0u; float length = 0.0f; };

// How often the player and one enemy have killed each other: in a row, and in the whole round
struct TcFeud {
    uint16_t you_them = 0u, they_you = 0u, all_you_them = 0u, all_they_you = 0u;
    uint16_t tags_you_them = 0u, tags_they_you = 0u; // dog tags taken from each other in the round
};

// One hit, blast or blow.
struct TcHarm {
    uint32_t target = kTcNobody;
    uint32_t by = kTcNobody;
    uint8_t by_team = 0u;
    float damage = 0.0f;
    TcBodyZone zone = TcBodyZone::Body;
    TcArm arm{};
    Vec3 from{};                       // where the shooter or the blast was
    Vec3 push{};                       // m/s, for a body that falls
    float blast_radius = 0.0f;         // > 0: an explosion at `from`
    float blast_power = 1.0f;          // next to a hand grenade
    float distance = 0.0f;             // m, of the shot
    float aside = 0.0f;                // m to the right of the middle of the body
    TcTagKind tags = TcTagKind::Plain; // which dog tags the knife takes
};

// What a bot wants to shoot at.
struct TcBotAim {
    Vec3 eye{};
    Vec3 to{};                         // from the eye
    Vec3 target_vel{};
    bool sees = false;                 // the enemy is in view; otherwise this is where they were last
    bool pins = false;                 // keeps heads down
    bool crowd = false;                // worth a rocket or a grenade
    bool lobs = false;                 // only that, nothing else
    uint32_t who = 0xFFFFFFFFu;        // whom they see there
};

struct TcBlast {
    Vec3 pos{};                        // on the free side of whatever it lies on
    Vec3 normal = { 0.0f, 1.0f, 0.0f };
    float damage = 0.0f, inner = 0.0f, radius = 0.0f, impulse = 2000.0f;
    DestructHit kind = DestructHit::FragBlast;
    uint32_t by = kTcNobody;
    uint8_t team = 0u;                 // 0: hurts everybody
    TcArm arm{};
    uint32_t fx = 0u;                  // TcName() of the effect
    bool deafens = true;
    bool through = false;              // walls and things are no cover for people
    uint8_t material = 0u;             // of a vehicle's shell: TcRound::blast_material
    uint16_t off = 0u;                 // ... and which one is spared, counted from 1
};

// What a worker found on the way of a projectile; carried out in the order of the projectiles.
struct TcStrike {
    enum class Kind : uint8_t { World, Body, Near, Blow, Thing, Wheel };
    uint32_t source_idx = 0u;          // projectile, or the soldier for a Blow
    Kind kind = Kind::World;
    TcBodyZone zone = TcBodyZone::Body;
    bool exit = false;                 // came out on the other side
    bool stopped = false;              // ends here
    bool glass = false;
    uint32_t who = kTcNobody;         // Body, Near, Blow; Thing: its id; Wheel: which vehicle
    float damage = 0.0f;
    Vec3 pos{};
    Vec3 normal = { 0.0f, 1.0f, 0.0f };
    Vec3 dir = { 0.0f, 0.0f, 1.0f };
    uint32_t placement = UINT32_MAX;
    uint32_t piece = kNoMeshPiece;
    uint16_t material = 0xFFFFu;
    TcSurface surface = TcSurface::Concrete;
};

} // namespace turncoat::sim

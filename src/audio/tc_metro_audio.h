#pragma once

#include "tc_ambience.h"
#include "tc_elevator_music.h"
#include "tc_voice.h"

#include "../assets/tc_level_info.h"
#include "../core/tc_fx_data.h"
#include "../core/tc_wheels.h"
#include "../core/types.h"

#include <functional>
#include <memory>
#include <random>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

// Turns what the simulation reports about a TC match into TC's own sounds: guns, bullets, footsteps, voices, the
// level's ambience, music and the interface. Exists only while a TC level is loaded from an installed TC.
namespace turncoat::audio {

struct TcAudioCounts {
    uint32_t shots = 0;             // reported by the simulation
    uint32_t guns = 0;              // shots that were played
    uint32_t impacts = 0, flybys = 0, steps = 0, voices = 0, announcements = 0, explosions = 0, named = 0, ui = 0;
    uint32_t unknown = 0;           // named sounds and effects without a recording
    uint32_t motors = 0;            // of vehicles
};

// The music for the end of a round: which of TC's three pieces, and how far it has come.
struct TcEndMusic {
    enum Piece : uint8_t { None, Winning, Losing, Ending } piece = None;
    int level = 0;                  // 1 the first layer, 2 one more, 3 the climax
};
// `armed_s`: how long a charge has been ticking at an M-COM station.
TcEndMusic TcEndMusicFor(const PlayerHudState& hud, double armed_s);

class TcMetroAudio {
public:
    using OpenFn = std::function<float(const Vec3& listener, const Vec3& source)>; // 1 open .. 0 blocked
    using GroundFn = std::function<uint8_t(const Vec3& feet)>;                     // a TcSurface, 0xFF = not known

    // Null without a TC install or for other levels. with_thread: recordings are loaded in the background.
    static std::unique_ptr<TcMetroAudio> Create(const std::string& level, bool with_thread, const std::string& tc_root = "");
    // A level of TC2 under TC's rules: outdoors everywhere, with the air of a town or of open country from a level of TC
    static std::unique_ptr<TcMetroAudio> CreateOutdoors(const std::string& level, const std::string& air_from, bool in_town, bool with_thread, const std::string& tc_root = "");
    const std::string& Map() const { return level_.map; }
    ~TcMetroAudio();

    // One frame of the game. Events this class has no TC sound for are added to `rest`.
    void Frame(const RenderFrameData& frame, AppScreen screen, const Vec3& ears_velocity, float dt, const OpenFn& open,
               std::vector<AudioEvent>* rest);

    // What others step on. Without it their steps sound like the part of the station they are in.
    void SetGround(GroundFn ground) { ground_ = std::move(ground); }
    // How many metres farther than straight ahead a sound has to go round what stands between, through doors and openings.
    // Without it walls count in full wherever the level's halls are not known by their names.
    using WayRoundFn = std::function<float(const Vec3& ears, const Vec3& source)>;
    void SetWayRound(WayRoundFn way_round) { way_round_ = std::move(way_round); }

    // False when TC has no recording for it.
    bool PlayMusic(const std::string& name, float volume);
    void StopMusic();
    enum class Ui : uint8_t { Highlight, Select, Page, Promotion, Unlock, Item, Assignments };   // as AudioEngine::UiSound
    void Interface(Ui what);

    void SetVolume(float master, float music, float speech);
    void SetLiftMusic(bool on) { lift_music_ = on; }    // tunes in the cabins of lifts, as loud as the music is set
    void SetSpeakers(int setting, bool around_the_head);
    void Reset();                                       // a new match: forget everybody
    void LeaveMatch();                                  // silence, but for music that was asked for by name
    // A line the game asks for by its own name ("radio_victory").
    void Radio(const std::string& name, const PlayerHudState& hud);

    // Mixes the next frames at the given rate (stereo, interleaved). Belongs to one thread.
    void Render(float* stereo, int frames, int rate);
    void Flush() { if (tunes_) tunes_->Wait(); store_.Flush(); } // loads what is waiting now (offline rendering)
    void Prepare();                                     // starts loading what a match needs from its first second
    void SetLevel(const LoadedLevel& level);            // its doors, lifts and escalators

    TcSoundRuntime& Runtime() { return rt_; }
    TcSoundStore& Store() { return store_; }
    const assets::TcSoundLibrary& Library() const { return lib_; }
    const TcAmbience& Ambience() const { return *ambience_; }
    const TcVoices& Voices() const { return *voices_; }
    const TcAudioCounts& Counts() const { return counts_; }
    double Now() const { return now_; }                 // seconds since the level was loaded

private:
    TcMetroAudio(const assets::TcLevelInfo& level, std::unique_ptr<assets::TcSoundLibrary> lib);

    struct GunSound {
        int32_t asset[2] = {-1, -1};    // normal, silenced
        bool on_shot[2]{};              // fires on Shot instead of StartFire
        bool bolt = false;
        uint8_t caliber = 0;            // 0 rifle, 1 heavy, 2 sniper, 3 grenade, 4 bolt of a crossbow
        float period = 0.09f;
    };
    struct Gun {
        uint32_t handle = 0;
        int32_t asset = -1;
        double last = -10.0, stop_at = 0.0;
        double loads_until = -10.0;     // somebody else's magazine is being changed
        float delay = 0.0f, distance = 0.0f;
        bool burst = false;
        bool far_away = false;
        Vec3 pos{};
    };
    struct Walker {
        uint32_t id = 0xFFFFFFFFu;      // who it is, where the frame says so
        Vec3 pos{};
        float phase = 0.0f, distance = 0.0f, speed = 0.0f;
        uint32_t flags = 0;
        uint32_t steps = 0, cloth = 0;  // handles
        uint8_t pose = 0;               // 0 standing, 1 crouched, 2 prone
        bool dead = false, left = false, seen = false, over = false; // over: going over something
        int32_t gun = -1;
    };
    struct Thrown {
        Vec3 pos{}, vel{};
        bool seen = false;
        double quiet_until = 0.0;
    };
    struct Rocket {                     // guessed from the shot, where nobody reports what flies
        Vec3 pos{}, vel{};
        uint32_t handle = 0;
        double until = 0.0;
    };
    struct Flight {                     // a rocket or shell the simulation reports in every frame
        Vec3 pos{};
        uint32_t handle = 0;
        float nearest = 1.0e9f;
        bool seen = false, passed = false;
    };
    struct Sight { Vec3 from{}; float open = 1.0f; double at = -10.0; float most = -1.0f; }; // most: the walls count no more than this, -1 not looked at yet
    struct Loop { uint32_t handle = 0; double until = 0.0; int32_t asset = -1; Vec3 pos{}; uint32_t stop = 0; bool rolls = false, fades = false; };

    const assets::TcLevelInfo& level_;
    std::unique_ptr<assets::TcSoundLibrary> owned_;
    const assets::TcSoundLibrary& lib_;
    TcSoundStore store_;
    TcSoundRuntime rt_;
    std::unique_ptr<TcAmbience> ambience_;
    std::unique_ptr<TcVoices> voices_;
    std::mt19937 rng_{12345u};
    TcAudioCounts counts_;

    double now_ = 0.0;
    Vec3 ears_{}, ears_vel_{};
    bool world_on_ = false;
    bool prepared_ = false;
    std::vector<GunSound> guns_of_;                         // by PrimaryWeaponId, then by SidearmId, then launchers
    std::unordered_map<int32_t, Gun> guns_;                 // by soldier
    std::unordered_map<int32_t, double> prepared_guns_;
    Gun own_[3];                                            // gun, pistol, launcher or whatever else fires
    std::vector<Walker> walkers_, walkers_before_;
    struct Rattle { uint32_t handle = 0; double born = 0.0, until = 0.0; Vec3 pos{}; float hit = 0.0f; bool slides = false, once = false; };
    std::unordered_map<uint32_t, Rattle> rattles_;          // by loose piece
    std::vector<Thrown> thrown_;
    std::vector<Rocket> rockets_;
    std::unordered_map<uint32_t, Flight> flights_;          // by TcFlight::id
    bool flights_known_ = false;
    struct Machine { Vec3 first{}, last{}; double moved = -9.0, seen = 0.0; float speed = 0.0f; };
    std::unordered_map<uint32_t, Machine> machines_;   // MAVs and robots, by LooseThing::id
    Vec3 last_ears_{};
    std::unordered_map<uint64_t, Sight> sights_;
    std::unordered_map<uint32_t, int32_t> carriers_;        // effect or object -> asset
    uint32_t falls_[TcFxData::ProjectileCount][static_cast<size_t>(TcSurface::Count)]{}; // TcFxImpact::sound
    std::unordered_map<uint32_t, uint32_t> takedowns_;      // recording of a knife attack -> event of the melee patch
    uint32_t mode_ = 0;                                     // the part of the level that belongs to the game mode
    std::unordered_map<uint32_t, Loop> loops_;              // sounds that go on while something is reported
    struct Rider { uint32_t handle = 0; int32_t asset = -1; bool told = false; };
    std::unordered_map<uint32_t, Rider> riders_;            // TcFxFrame::sounds with a key
    const OpenFn* open_ = nullptr;
    WayRoundFn way_round_;
    GroundFn ground_;
    int rays_left_ = 0;
    double last_shots_ = -100.0, last_voices_ = -100.0, last_impacts_ = -100.0, last_announce_ = -100.0, last_thud_ = -100.0;
    double last_bounce_ = -100.0, knife_at_ = -100.0;
    double next_flyby_ = 0.0;
    std::vector<std::pair<int32_t, Vec3>> played_now_;      // assets started in this frame

    // Player
    uint32_t own_steps_ = 0, own_cloth_ = 0, health_ = 0, capping_ = 0, bounds_ = 0;
    bool own_left_ = false;
    bool was_alive_ = true, was_ads_ = false, was_bipod_ = false, was_light_ = false, was_over_ = false, was_reloading_ = false;
    bool hurt_ = false, breathing_in_ = false;
    float hp_ = 100.0f, fall_speed_ = 0.0f, reload_01_ = 0.0f, breath_ = 1.0f;
    uint8_t fire_mode_ = 0, primary_ = 0, slot_ = 0;
    int32_t ammo_total_ = 0;
    uint32_t reward_ = 0;                                   // TcRewardMessage::number
    uint8_t gun_level_ = 0;                                 // Gun Master: the player's
    bool gun_leads_ = false;
    uint32_t list_ = 0;                                     // TcObjectiveList::number
    double alive_since_ = 0.0, flesh_at_ = -10.0;
    int own_held_ = 0;                                      // index in own_, 3 = something that is none of these
    uint8_t own_sidearm_ = 0;                               // SidearmId of own_[1]
    uint8_t own_gadget_ = 0;                                // KitGadgetId of own_[2]
    uint8_t own_under_ = 0;                                 // PrimaryWeaponId of the gun it hangs under, 0 = none
    struct Scene { Vec3 pos; double until = 0.0; bool stab = false, cry = false, fall = false; };
    std::vector<Scene> scenes_;                             // knife takedowns going on
    double rang_ = -100.0;                                  // when a blast has last muffled the hearing
    double shocked_ = -100.0;                               // the last shock of a medic close by
    void ring_ears();
    bool in_scene(const Vec3& pos, bool Scene::*what);      // once for each thing the recording of a takedown has in it already
    uint32_t own_tool_ = 0;                                 // what else is in hand: some hum until they are put away
    void put_away();
    double handled_[8] = {-10.0, -10.0, -10.0, -10.0, -10.0, -10.0, -10.0, -10.0};
    uint32_t air_ = 0;                                      // free fall and parachute
    int air_state_ = 0;                                     // 0 on the ground, 1 falling, 2 under the canopy
    double air_ended_ = 0.0;
    float lock_ = 0.0f;                                     // 0..1 how far a guided rocket has locked on
    std::vector<bool> states_;
    std::vector<uint32_t> mcom_loops_;                      // four per station: alarm, arming, disarming, humming
    std::vector<uint8_t> mcom_state_;

    // What moves by itself, all of it told by RenderFrameData::sequence_times
    struct Door {
        uint32_t sequence = 0;
        Vec3 pos{};
        float opens = 0.0f, shuts = 0.0f;                   // when it starts to
        float was = -1.0f;
    };
    struct Lift {
        enum class Does : uint8_t { Shut, Opens, Open, Shuts, Rides };
        LevelLift how;
        MoveCurve height;                                   // of the cabin
        size_t area = 0, volume = 0;                        // of the library: the cabin, which hums
        Does does = Does::Shut;
        bool known = false;
        int32_t section = -1;                               // of power_: whose current it runs on
        uint32_t music = 0;
    };
    std::vector<Door> doors_;
    std::vector<Lift> lifts_;
    struct Carried {
        uint32_t spot = 0, placement = 0;
        uint64_t whole = 0;                                 // pieces hidden while nothing is broken
    };
    std::vector<Carried> carried_;                          // the level's sounds that come out of things that break
    uint32_t masks_seen_ = UINT32_MAX;
    size_t own_areas_ = 0, own_volumes_ = 0;                // of the library, before those of lifts and escalators

    // Whose current somebody can cut (core/tc_power.h), see tc_metro_audio_power.cpp
    LevelPower power_;
    struct Tube { Vec3 pos; uint32_t lamp = 0; int32_t section = -1; bool lit = true; };
    std::vector<Tube> tubes_;
    std::unique_ptr<TcElevatorMusic> tunes_;
    bool lift_music_ = true;
    float music_volume_ = 0.7f;
    float current(const RenderFrameData& f, const Vec3& p) const;
    void lift_music(const RenderFrameData& f, float dt);
    void tubes(const RenderFrameData& f);
    void look_for_tubes(const LoadedLevel& level);

    // Vehicles by TC's rules (tc_wheel_sounds.inl)
    struct WheelGun { GunSound sound; int32_t passes = -1; float passes_m = 0.0f; };
    struct Motor {                                          // a vehicle and how it moves
        uint32_t handle = 0;
        Vec3 pos{}, vel{};
        float yaw = 0.0f, speed = 0.0f, health = 0.0f, turret = 0.0f;
        double seen = -1.0, left = -100.0, shifted = -100.0, stops = 0.0, looked = 0.0; // left: when somebody was last in it
        float turning = 0.0f, turret_turns = 0.0f, push = 0.0f, strain = 1.0f; // rad/s, rad/s, m/s2, g
        float spin = 0.0f, revs = 0.0f, throttle = 0.0f, told = 0.0f, lost = 0.0f; // told: m/s; lost: since the last frame
        size_t gear = 0;
    };
    std::vector<std::vector<WheelGun>> wheel_guns_;         // by TcWheelData::specs, then by gun
    std::unordered_set<uint32_t> prepared_wheels_;
    std::unordered_map<int32_t, Motor> motors_;             // by VehicleRenderState::vehicle_id
    std::unordered_map<int32_t, Gun> wheel_shots_;          // by who fires; below 0 what the player hears from inside
    double last_wheels_ = -100.0, warned_ = 0.0;
    int32_t wheel_ = -1, wheel_gun_ = -1;                   // the one the player is in, and the weapon in use
    uint8_t wheel_seat_ = 0;
    bool wheel_outside_ = false, loading_ = false;
    float locks_ = 0.0f;
    void build_wheels();
    const WheelGun* wheel_gun(uint8_t vehicle, uint8_t gun) const;
    void prepare_wheel(size_t no);
    void wheel_shot(const RenderFrameData& f, const TcShotEvent& s);
    static void follow(Motor& m, const VehicleRenderState& v, float dt, double now);
    void drive(Motor& m, const VehicleRenderState& v, const TcWheelSpec& spec, bool own, bool inside, float dt);
    void wheels(const RenderFrameData& f, float dt);
    void aboard(const RenderFrameData& f, const VehicleRenderState* v);
    void leave_wheels();

    // Music
    uint32_t music_ = 0;
    int32_t music_asset_ = -1;
    int music_level_ = 0;                                   // 0 none, 1..3 how far the end of the round has come
    bool music_match_ = false;
    double unarmed_ = 0.0;                                  // last time no charge was ticking
    uint32_t squelch_ = 0u;
    double squelch_until_ = 0.0;
    std::string music_name_;

    // Output
    std::vector<float> block_;
    double out_pos_ = 0.0;

    float uniform(float a, float b);
    int32_t find(const char* name) const { return lib_.Find(name); }
    float blocked(const Vec3& p);
    float distance(const Vec3& p) const;
    uint32_t play(int32_t asset, const Vec3& pos, float gain_db = 0.0f, float pitch = 1.0f, float delay = 0.0f, uint32_t event = 0,
                  std::vector<std::pair<uint32_t, float>> params = {});
    uint32_t play_own(int32_t asset, float gain_db = 0.0f, float pitch = 1.0f, uint32_t event = 0,
                      std::vector<std::pair<uint32_t, float>> params = {}, float delay = 0.0f);
    void build_guns();
    const GunSound* gun_sound(uint8_t weapon, uint8_t held, uint8_t team, uint8_t under = 0) const;
    void prepare_gun(const GunSound* g, bool silenced, bool pin);
    bool hold(Gun& g, const GunSound& s, int silenced, bool own, const Vec3& pos, float occlusion, bool heavy = false);
    void fire(Gun& g, const GunSound& s, bool silenced, bool own, const Vec3& pos, float occlusion, float delay, bool heavy);
    void other_reload(const AudioEvent& e, uint8_t team, const RenderFrameData& f);
    int32_t gun_at(const Vec3& pos, const RenderFrameData& f);
    void quiet_guns();
    Gun& hold_own(uint8_t weapon, int held, uint8_t team, bool silenced, uint8_t under = 0);
    void handle_own(const PlayerHudState& hud, int action);

    void set_state(int32_t state, bool on);
    void sound_states(const RenderFrameData& f, AppScreen screen);
    void shots(const RenderFrameData& f);
    bool give_way(float d);
    void flyby(const TcShotEvent& s, uint8_t caliber, int32_t asset = -1);
    void impacts(const RenderFrameData& f);
    void impact(const TcImpactEvent& e, float dist);
    void named(const RenderFrameData& f);
    void burn(uint32_t name, int32_t asset, const Vec3& pos);
    void ride(const RenderFrameData& f);
    bool is_blast(int32_t asset) const;
    void explosion(const Vec3& pos, const char* what, bool collapse, bool own);
    void after_blast(const Vec3& pos);
    bool event(const AudioEvent& e, const RenderFrameData& f);
    void own_step(const AudioEvent& e, const PlayerHudState& hud);
    void soldiers(const RenderFrameData& f, float dt);
    void grenades(const RenderFrameData& f, float dt);
    void fly_rockets(float dt);
    void flights(const RenderFrameData& f, float dt);
    void in_the_air(const PlayerHudState& h, bool alive);
    void bounce(const Vec3& pos, uint8_t surface, float speed);
    void talk(const RenderFrameData& f);
    void player(const RenderFrameData& f, AppScreen screen);
    void machines(const RenderFrameData& f);
    void rush(const RenderFrameData& f);
    void moving_parts(const RenderFrameData& f, float dt);
    void rattle(const RenderFrameData& f);
    void interface_sounds(const RenderFrameData& f);
    void match_music(const RenderFrameData& f, AppScreen screen);
    uint32_t loop(uint32_t key, int32_t asset, const Vec3& pos, bool own, float seconds, uint32_t event = 0, uint32_t stop_event = 0);
    uint32_t torch_of(const AudioEvent& e) const;
    float footstep_surface(uint8_t surface, const Vec3& pos) const;
    bool loops(int32_t asset) const;
};

} // namespace turncoat::audio

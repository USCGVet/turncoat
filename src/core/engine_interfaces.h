#pragma once

#include "types.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace turncoat {

struct TcDeed;                             // tc_deeds.h
struct TcRoundReport;                      // tc_round_report.h
struct TcWheelBook;                        // tc_wheels.h

// ============================================================================
// 1. Asset & Level Loader (`src/assets/`)
// ============================================================================
namespace assets {

struct LoadLevelOptions {
    std::string game_root = R"(C:\Program Files (x86)\EA Games\Turncoat Complete Collection)";
    std::string mod_name = "AIX2";
    std::string map_name = "aix_wake_island_2007";
    bool load_static_meshes = true;
    bool load_vehicle_meshes = true;
    bool load_sounds = true;
    bool verbose_log = true;
    std::vector<std::string> extra_effects; // TC effects to load besides those the level uses
    bool tc_rules = false;                 // TC2's maps for TC's rules (MatchConfig::tc_rules)
};

// Loads real TC2/AIX2 terrain, stitched colormap, QTR navmesh, static meshes &
// placements, StealthHeli/INTERCEPTOR/A-Team Van vehicle meshes, real US/OPFOR soldier meshes,
// 1P handheld weapon meshes, control points, and WAVs.
bool LoadLevel(const LoadLevelOptions& opts, LoadedLevel& out_level, std::string* out_error = nullptr);

// Scans mods/AIX2/Levels/ and mods/tc2/Levels/ under tc2_root for all playable levels.
std::vector<MapCatalogEntry> ScanInstalledMaps(const std::string& tc2_root);

// Wave B R3: Scans local Turncoat install for native TC maps (e.g., MP_Subway).
std::vector<MapCatalogEntry> ScanTcInstalledMaps(const std::string& tc_root = "");

} // namespace assets

// ============================================================================
// 2. 32-Thread 4,000-10,000 Soldier War Simulation (`src/sim/`)
// ============================================================================
namespace sim {

struct SimConfig {
    uint32_t initial_bot_count = 4000;
    uint32_t thread_count = 32;
    uint32_t seed = 1337;
    bool start_in_freecam = false;
    float map_latitude_deg = 25.0f; // M5b: Physical Coriolis latitude (deg; +N / -S; Wake Island ~ 19.3N, Persian Gulf ~ 25N)
    float coriolis_scale = 1.0f;    // M5b: Coriolis strength scalar (default 1.0 = authentic Earth Omega)
    MatchConfig match;
    bool keeps_career = true;       // TC maps: what the player does is counted. For nobody on a server.
    uint32_t places = 0u;           // TC maps: so many people may join, on top of the bots, see WarSimulation::AddPerson
};

constexpr uint32_t kNobodyInMatch = 0xFFFFFFFFu; // no number of anybody in WarSimulation
constexpr uint32_t kMostPeople = 64u;            // who play at the same time, as many as TC has on a server; everybody else looks on

class TcCareer;
struct ThinkerCard;                              // tc_thinker_words.h
struct ThinkerWords;
struct ThinkerQuestion;
struct ThinkerNote;
struct ThinkerNoteNews;

class WarSimulation {
public:
    WarSimulation();
    ~WarSimulation();
    WarSimulation(const WarSimulation&) = delete;
    WarSimulation& operator=(const WarSimulation&) = delete;

    bool Init(const LoadedLevel& level, const SimConfig& config);
    static void ReadAnimationsAhead(); // those that every match shares: called on another thread, the first Init finds them there
    void Tick(float dt_sec, const PlayerInputState& input);
    void BuildRenderFrame(RenderFrameData& out_frame) const;

    void SetBotCount(uint32_t count);
    uint32_t GetBotCount() const;
    void RespawnPlayer();

    // TC2 Next v2 Gameplay Flow, Kits, Modes & Client/Server Sync
    void SetMatchConfig(const MatchConfig& cfg);
    MatchConfig GetMatchConfig() const;

    void DeployPlayer(const DeployRequest& req);
    bool IsPlayerAlive() const;
    void SetMenuBackgroundMode(bool active);
    void PlayerLeaves();                    // whoever played the soldier of a server's match has gone
    // TC maps with SimConfig::places: several people in one match, each with a soldier of their own. The player of this
    // computer stays away then. Everything between two ticks, and anew after every Init (sim/tc_together.inl).
    uint32_t AddPerson(uint8_t team, const std::string& name); // their number from now on; team 0 = where fewer people are. kNobodyInMatch: every place is taken
    void RemovePerson(uint32_t who);
    // TC maps: AI players, whose head is outside of the game (sim/tc_thinkers.h). They are told in words what they see and say in words what they want
    uint32_t AddThinker(const ThinkerCard& card);               // their number from now on, 0: no place. A new round sends all of them home
    void RemoveThinker(uint32_t id);
    std::string RefusesThinker(const ThinkerCard& card) const;  // why there is no place, empty: there is one
    void LetAiCommand(bool may);                                // whether one of them may command a side. TC had no commander, so nobody may unless the host says so
    bool ThinkerIsHere(uint32_t id) const;
    std::string ThinkerSays(uint32_t id, const ThinkerWords& words); // the answer: what cannot be done, a line each
    bool ThinkerWakes(uint32_t id) const;                       // something has happened that they want to know about
    std::string ThinkerLook(uint32_t id, bool everything);
    std::vector<ThinkerQuestion> ThinkerChoices(uint32_t id, std::string& state); // what they see and could do now, for a head that only picks one of several answers
    std::string ThinkerMap(uint32_t id) const;                  // the places of the map, a line each. For a commander only the flags
    void PersonSays(uint32_t who, uint8_t channel, const std::string& text); // in the chat: to all, their side, their squad. kNobodyInMatch: the player of this computer
    std::vector<ThinkerNoteNews> TakeThinkerNotes();            // what has to be written into the notebook of a side since the last call, or struck out,
    void SetThinkerNotes(uint8_t team, std::shared_ptr<const std::vector<ThinkerNote>> notes); // and what stands in it. It counts until the next call
    const ThinkerCard* ThinkerWho(uint32_t id, uint32_t* body = nullptr) const; // as the match has taken them in, and which soldier of the army is theirs
    bool DeployPerson(uint32_t who, const DeployRequest& req);  // false = not yet, they have to ask again
    void SetPersonInput(uint32_t who, const PlayerInputState& input); // for the next tick and all after it
    bool PersonIsAway(uint32_t who) const;  // they have not been deployed yet
    uint8_t SideOfPerson(uint32_t who) const;
    void PlacePerson(uint32_t who, const Vec3& pos, float yaw, float pitch); // for tests and pictures
    // What is not the same for everybody: camera, marks of the soldiers in `all`, hud, own_body, own_hands, tactical_beam,
    // deployed_gadgets, combat_intensity and audio_env_zone. `all` comes from BuildRenderFrame, once per tick; the rest of `own` stays as it is.
    void BuildPersonFrame(uint32_t who, const RenderFrameData& all, RenderFrameData& own) const;
    // Their career stays on their own computer. It is told what they have done since the last call, in order, and says how far
    // they have got (their rank, for the others to see). Once the round is over there is a report of it for their Battlelog.
    void TakeDeeds(uint32_t who, std::vector<TcDeed>& out);
    bool TakeReportOf(uint32_t who, TcRoundReport& out, size_t most);
    void SetRankOf(uint32_t who, uint8_t rank);
    // ... and there: the player of this computer has joined a server. What it has seen them do counts for the career here, and
    // what that has to say comes into the picture. The report is handed on by TakeRoundReport.
    void CountDeeds(const std::vector<TcDeed>& deeds, RenderFrameData& io_frame, float dt_sec);
    void KeepReport(TcRoundReport&& r);
    void HoldRoundForPlayer(bool on = true); // TC maps: everybody waits in their base until the player has deployed, or this lets them go
    // TC maps: what the player has done and won in all their rounds, as text to be kept (sim/tc_career.h)
    void SetCareer(const std::string& text);
    std::string GetCareer() const;
    const TcCareer& Career() const;
    // TC maps: the round for the Battlelog, once it is over or because the player is `leaving` it. Once per round, and only if
    // they have been on the field; otherwise false.
    bool TakeRoundReport(TcRoundReport& out, bool leaving);
    TcWheelBook WheelBook() const;   // TC2 maps by TC's rules: what their vehicles have done and suffered
    void SetEarning(bool on);         // weapons and attachments have to be earned as in TC; otherwise they are all there
    void SetPlayerName(const std::string& name); // with or without a clan tag, see TcFullName
    void SetFieldOfView(uint8_t degrees);   // for the hands on a guest's screen; a match of its own has it from PlayerInputState
    void SetHouseRules(const TcHouseRules& rules);
    void LetBotsUseBows(bool on); // whether a bot shoots the crossbow it carries; for tests
    void SetNameSet(uint32_t set);    // TC maps: which gamer tags the bots have, see TcBotName
    void SetScoresOf(std::unordered_map<std::string, int32_t> people); // what they have earned in the rounds before this one, for their ranks
    // The camera may leave the player's eyes, only where this program shows the picture itself; also by itself, once nobody
    // has touched anything for a while
    void AllowOutsideView(bool on, bool rests);
    // The same for a player who has joined a server, between NetClient::Poll and PopulateSoldierSkinningForFrame. Their body
    // is in the picture if NetClient::ShowOwnSoldier has been told in time that the camera is out there.
    void LookFromOutside(RenderFrameData& io_frame, const PlayerInputState& input, float dt_sec);
    bool IsOutside() const;
    void SetPlayerPositionHint(const Vec3& pos, float yaw, float pitch);
    // TC maps: nobody can hurt the player for that long (s), as right after a deployment. For pictures.
    void ProtectPlayer(float seconds);
    void EndRound(uint8_t winner);                      // TC maps
    void EmptyPockets(uint32_t soldier);                // TC maps: a bot has shot all it had for its gun
    void PlaceSoldier(uint32_t soldier, const Vec3& pos, float yaw); // TC maps: a bot stands here now, for tests. From elsewhere it brings no memory of whom it saw
    void Wound(uint32_t soldier, float health01);       // TC maps: this much of a bot's health is left
    std::string WhatTheyDo(uint32_t soldier) const;     // in a few words, for pictures of a certain moment
    bool Startle(uint32_t soldier, const Vec3& from);   // TC maps: a bot hears somebody being knifed there. False: it goes on with what it is doing

    // Client/Server state helpers for multiplayer synchronization
    void ExportNetState(NetWorldSnapshot& out_snap) const;
    void ApplyNetState(const NetWorldSnapshot& snap);
    void PopulateSoldierSkinningForFrame(RenderFrameData& io_frame, float dt_sec) const;
    // A frame that came from a server: vehicles that are wrecks now break up here, too
    void FollowWrecks(RenderFrameData& io_frame, float dt_sec);

    // Camera presets useful for automated visual verification or quick sightseeing:
    // 0 = Default Player FPS / Vehicle camera
    // 1 = Dramatic panoramic overlook of the 4,000-soldier battlefront + Wake Island
    // 2 = Low-altitude StealthHeli chase / beach assault view
    void SetCameraPreset(int32_t preset_idx);

    // Sprint 7: Automated flight test helper (places player airborne in F/A-18 Jet or Attack Chopper)
    bool enter_aircraft_for_test(bool want_jet);

    // Sprint 10: Automated parachute test helper (places player gliding under TC2 parachute)
    bool deploy_parachute_for_test();

    // Sprint 12: Automated A-10 Warthog + active incoming enemy SAM/A2A missile test helper
    bool enter_a10_with_missile_threat_for_test();

    // Sprint 13: Automated 1P 3D Cockpit & Apache F2 Gunner FLIR / Wire-Guided TV-Missile test helpers
    bool enter_cockpit_1p_for_test(bool want_a10);
    bool enter_gunner_tv_for_test(bool fire_tv);

    // Sprint 14: Automated walkable 3D carrier deck / bridge surface test helper
    bool place_on_walkable_deck_for_test();

    // Sprint 15: Automated 3D volumetric cloud-deck flight test helper (F/A-18 inside cloud deck)
    bool enter_clouds_flight_for_test();

    // Sprint 16: Automated destructible buildings & 3D terrain crater deformation test helper
    bool trigger_destruction_demo_for_test();

    // Sprint 17: Automated combined-arms showcase helper (Abrams turret + Patrol Boat + Ragdolls)
    bool setup_sprint17_showcase_for_test();

    // Sprint 18: Automated visual audit helper (mode: 0=vehicles, 1=doorway, 2=tactical)
    bool setup_sprint18_audit_for_test(int mode);

    // Sprint 20: Automated UH-60 Black Hawk Air-Assault + GOAP Breach test helper
    bool setup_sprint20_air_assault_for_test();

    // Sprint 21: Automated Ace Pilot BFM Dogfight + AI Decoy Flare test helper
    bool setup_sprint21_ace_dogfight_for_test();

    // Sprint 22: Automated Tactical AI Inspector + Adaptive RL Theater Commander test helper & radio chat
    bool setup_sprint22_ai_inspector_for_test();
    void pop_commander_chat_messages(std::vector<std::pair<uint8_t, std::string>>& out_msgs);

    // Sprint 23: Automated 1P Weapons, Kit-Accurate 3P Bot Weapons & True Water Swimming audit helper
    bool setup_sprint23_audit_for_test(const std::string& mode);

    // Sprint 24: Automated Humanistic Soldier Stances, 1P High-Ready & Zero-Aura Combat audit helper
    bool setup_sprint24_human_soldiers_for_test(const std::string& mode);

    // Sprint 25: Automated 1P Cheek-Weld Shoulder & Close-Up Optical/Iron-Sight ADS audit helper
    bool setup_sprint25_fp_ads_audit_for_test(const std::string& mode);

    // Sprint 26: Automated Pinpoint Reticle & Visceral Combat Feel audit helper
    bool setup_sprint26_combat_feel_for_test(const std::string& mode);

    // Sprint 27: Automated TC Feel, Radar Zoom, Carrier Spawn & Bridge/Humvee audit helper
    bool setup_sprint27_audit_for_test(const std::string& mode);

    // Sprint 28: Automated Thin Tracers, Sniper Ballistic Trace, Impact Puffs & Carrier Stairs audit helper
    bool setup_sprint28_ballistics_carrier_for_test(const std::string& mode);

    // Sprint 29: Automated 3P Downed Killcam, Bullet Decals/Blood, ADS Flash, Carrier Ladder & Corner Crater audit helper
    bool setup_sprint29_audit_for_test(const std::string& mode);

    // Sprint 30: Automated Progressive Vehicle Damage, Fire, Smoke & Critical Alarm Showcase helper
    bool setup_sprint30_vehicle_fire_for_test(const std::string& mode);

    // Every vehicle model of the level side by side on flat ground, to look at them. State: "fresh", "hurt", "disabled",
    // "critical", "parts" (without their doors and wheels), "wreck", "kill", "fall" (aircraft shot down); ":n" looks at one of them.
    bool PutUpVehicleYard(const std::string& state, const LoadedLevel& level);

    // Sprint 31: Automated Wall-Chipping, Parallax Rebar Wall Breaches & 3D Tumbling Rubble Debris helper
    bool setup_sprint31_destruction_for_test();

    // Sprint 32: Automated RTX 4090 HD PBR Soldiers, Vehicles, Buildings & SSCS Showcase helper
    bool setup_sprint32_hd_showcase_for_test();

    // Sprint 33: Automated RTX 4090 HD Ocean Caustics, Shoreline Surf, Palms & Tropical Beach Grass Showcase helper
    bool setup_sprint33_nature_showcase_for_test();

    // Sprint 34: Automated TC2 Next 5.0 Final Master Showcase helper ("day_destruction" | "sunset_fire_war")
    bool setup_sprint34_final_showcase_for_test(const std::string& mode);

    // Sprint 35: Automated Sunset/HUD & StealthHeli Flight/Camera audit helper ("sunset_toned" | "stealth_heli_dash" | "stealth_heli_virtual_hud" | "stealth_heli_follow")
    bool setup_sprint35_audit_for_test(const std::string& mode);

    // Sprint 63: 3-Bay Destruction Proving Ground live teleport [F9] & automated before/after test helper
    bool TeleportToDestructionLab();
    bool setup_sprint63_destruction_lab_for_test(bool trigger_after_damage);

    // R1.5: Lock-free geometry acoustic occlusion query ([0..1] transmission factor)
    float QueryAcousticOcclusion(const Vec3& listener, const Vec3& source) const;
    // How many metres farther than straight ahead a sound has to go to get there through doors and openings, very many where
    // there is no way. On the thread of Tick only: it remembers what lies around the ears.
    float QueryWayRound(const Vec3& ears, const Vec3& source) const;
    // What somebody with their feet here stands on, for the sound of their steps: a TcSurface, 0xFF = not known
    uint8_t QueryGround(const Vec3& feet) const;
    // TC maps: what there is to see near the camera and only matters for the picture (lamps on guns, steps). Once the camera
    // of the frame stands where it is to stand
    void LookAround(RenderFrameData& io_frame) const;
    // The closest thing of the level between two points, soldiers and vehicles aside: for what only the picture knows
    bool Touches(const Vec3& from, const Vec3& to, Vec3& out_at, Vec3& out_normal) const;

    // M5b: Simulation environment & read-only telemetry queries for deterministic testing
    struct WakePathingTelemetry {
        uint32_t alive_bots = 0;
        uint32_t swimming_bots = 0;
        uint32_t lagoon_center_swimmers = 0;
        uint32_t bridge_traversals = 0;
        uint32_t wade_stall_events = 0;
        bool main_to_north_connected = false;
        bool main_to_south_connected = false;
        bool main_to_island_same_comp = false;
        uint32_t offshore_flags = 0; // takeable flags on small islands of their own
    };
    void SetBallisticEnvironmentForTest(float latitude_deg, float coriolis_scale);
    WakePathingTelemetry QueryWakePathingTelemetryForTest() const;
    uint32_t QueryActiveProjectileCountForTest() const;
    bool QueryFirstActiveProjectileForTest(Vec3& out_pos, Vec3& out_vel, Vec3& out_origin) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace sim

// ============================================================================
// 3. Renderer Abstraction (`IRenderer`) + DirectX 11 & DirectX 12 Ultimate
// ============================================================================
namespace render {

class IRenderer {
public:
    virtual ~IRenderer() = default;

    // hwnd is Win32 HWND cast to void* so core headers stay free of <windows.h>.
    virtual bool Init(void* hwnd, uint32_t width, uint32_t height, const LoadedLevel& level, std::string* out_error = nullptr) = 0;
    virtual bool ReloadLevel(const LoadedLevel& level, std::string* out_error = nullptr) = 0;
    virtual void ApplyOptions(const OptionsState& opts) = 0;
    virtual void Resize(uint32_t width, uint32_t height) = 0;
    virtual void Render(const RenderFrameData& frame) = 0;

    // Captures the most recently rendered backbuffer to a 24-bit BMP or PNG.
    virtual bool CaptureScreenshotBmp(const std::string& path) = 0;
    virtual bool CaptureScreenshotPng(const std::string& path) = 0;

    virtual const char* BackendName() const = 0;
    virtual SkinningRuntimeStats GetSkinningRuntimeStats() const { return {}; }
    virtual RenderPerfStats GetRenderPerfStats() const { return {}; }
    virtual float MaterialsReady() const { return 1.0f; } // 0..1: the first time after an update a level's own shaders are made while the game goes on
    virtual void Shutdown() = 0;
};

class Dx11Renderer final : public IRenderer {
public:
    Dx11Renderer();
    ~Dx11Renderer() override;
    Dx11Renderer(const Dx11Renderer&) = delete;
    Dx11Renderer& operator=(const Dx11Renderer&) = delete;

    bool Init(void* hwnd, uint32_t width, uint32_t height, const LoadedLevel& level, std::string* out_error = nullptr) override;
    bool ReloadLevel(const LoadedLevel& level, std::string* out_error = nullptr) override;
    void ApplyOptions(const OptionsState& opts) override;
    void Resize(uint32_t width, uint32_t height) override;
    void Render(const RenderFrameData& frame) override;

    bool CaptureScreenshotBmp(const std::string& path) override;
    bool CaptureScreenshotPng(const std::string& path) override;

    const char* BackendName() const override { return "DirectX 11"; }
    SkinningRuntimeStats GetSkinningRuntimeStats() const override;
    RenderPerfStats GetRenderPerfStats() const override;
    float MaterialsReady() const override;
    void Shutdown() override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

class Dx12Renderer final : public IRenderer {
public:
    Dx12Renderer();
    ~Dx12Renderer() override;
    Dx12Renderer(const Dx12Renderer&) = delete;
    Dx12Renderer& operator=(const Dx12Renderer&) = delete;

    bool Init(void* hwnd, uint32_t width, uint32_t height, const LoadedLevel& level, std::string* out_error = nullptr) override;
    bool ReloadLevel(const LoadedLevel& level, std::string* out_error = nullptr) override;
    void ApplyOptions(const OptionsState& opts) override;
    void Resize(uint32_t width, uint32_t height) override;
    void Render(const RenderFrameData& frame) override;

    bool CaptureScreenshotBmp(const std::string& path) override;
    bool CaptureScreenshotPng(const std::string& path) override;

    const char* BackendName() const override { return "DirectX 12 Ultimate"; }
    SkinningRuntimeStats GetSkinningRuntimeStats() const override;
    RenderPerfStats GetRenderPerfStats() const override;
    float MaterialsReady() const override;
    void Shutdown() override;

    // Enable D3D12 Debug Layer validation before Init() (used by test_dx12_verify.exe)
    void SetEnableDebugLayer(bool enable);
    uint32_t GetDebugValidationErrorCount() const;
    bool IsRaytracingActive() const;
    uint32_t GetActiveTlasInstanceCount() const;
    bool ReadbackLastSkinnedVertices(uint32_t slot_index, std::vector<MeshVertex>& out_vertices) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace render

// ============================================================================
// 4. XAudio2 Sound Engine (`src/audio/`)
// ============================================================================
namespace audio {

class AudioEngine {
public:
    AudioEngine();
    ~AudioEngine();
    AudioEngine(const AudioEngine&) = delete;
    AudioEngine& operator=(const AudioEngine&) = delete;

    bool Init(std::string* out_error = nullptr);
    void LoadLevelSounds(const LoadedLevel& level);
    bool LoadSound(const std::string& name, const WavSoundData& wav);
    bool LoadOggSound(const std::string& name, const std::vector<uint8_t>& ogg_bytes);

    // 3D Spatial Listener & Playback (Sprint 5)
    void SetListener(Vec3 pos, Vec3 forward, Vec3 right, Vec3 velocity = {0.0f, 0.0f, 0.0f});
    void PlaySpatial(const std::string& name, Vec3 world_pos, float volume = 1.0f, float pitch = 1.0f, float max_dist = 350.0f);

    // Spatial/2D one-shot playback (pan in [-1, +1])
    void PlayOneShot(const std::string& name, float volume = 1.0f, float pitch = 1.0f, float pan = 0.0f);

    // Dedicated Music, Radio & Dynamic War-Roar Channels (Sprint 5)
    void PlayMusic(const std::string& name, float volume = 0.35f, bool loop = true);
    void StopMusic();
    void PlayRadio(const std::string& name, float volume = 0.75f);
    void SetAmbientWarRoar(float intensity_0_to_1);
    void SetMasterVolume(float vol);

    // Processes frame.audio_events, ambient war roar, and vehicle helicopter rotor loop automatically.
    void ProcessFrameAudio(const RenderFrameData& frame);

    void SetHelicopterLoop(bool active, float throttle_0_to_1, float turbo_0_to_1);

    // R1.5: Geometry acoustic occlusion hook (1.0f = clear LOS, < 1.0f = occluded) & environmental reverb zone
    using OcclusionQueryFn = std::function<float(const Vec3& listener, const Vec3& source)>;
    void SetOcclusionQuery(OcclusionQueryFn fn);
    // The ground other soldiers step on (WarSimulation::QueryGround). Asked by ProcessTcAudio only, on its thread.
    using GroundQueryFn = std::function<uint8_t(const Vec3& feet)>;
    void SetGroundQuery(GroundQueryFn fn);
    // How far a sound has to go round (WarSimulation::QueryWayRound). Asked by ProcessTcAudio only, on its thread.
    using WayRoundQueryFn = std::function<float(const Vec3& ears, const Vec3& source)>;
    void SetWayRoundQuery(WayRoundQueryFn fn);
    void SetEnvironmentZone(AudioEnvZone zone);

    // Operation Metro with TC's own sounds (src/audio/tc_metro_audio.h). Handles one frame on any screen. False on
    // every other level, without a TC install and without a sound card: then ProcessFrameAudio does the work.
    bool ProcessTcAudio(const RenderFrameData& frame, AppScreen screen, Vec3 listener_velocity, float dt);
    enum class UiSound : uint8_t { Highlight, Select, Page, Promotion, Unlock, Item, Assignments };  // from Promotion on: TC's pages after a round
    void PlayUiSound(UiSound what);                              // silent on other levels
    // TC levels only. speakers: 0 war tapes, 1 TV, 2 hi-fi, 3 home cinema, 4 headphones
    void SetMixOptions(float music, float speech, int speakers, bool enhanced_stereo, bool elevator_music);
    // Before a level is loaded: ends the sounds of the match before it; a TC level brings its music for the wait.
    void BeginLevel(const std::string& map_name, bool music);
    bool UsesTcSounds() const;
    Vec3 CameraShake() const;                                    // of explosions, in degrees: pitch, yaw, roll. TC levels only
    // Test events instead of the battle's: "all" or the name of one part. The log lists every recording that starts.
    bool StartTcSoundDemo(const std::string& part);
    bool StartTcSoundLog(const std::string& path);
    std::string TcSoundReport() const;                          // empty when not in use

    void Shutdown();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace audio

// ============================================================================
// 5. 64-Bit UDP Networking & Dedicated Server (`src/net/`)
// ============================================================================
namespace net {

constexpr uint16_t kDefaultGamePort = 17567;
constexpr uint16_t kDefaultDiscoveryPort = 17568;

struct ClientInputPacket {
    uint16_t client_id = 0;
    uint32_t seq = 0;
    PlayerInputState input;
    Vec3 pos_hint;
    float yaw = 0.0f;
    float pitch = 0.0f;
    uint8_t rank = 0u;           // TC maps: how far they have got in the career they keep at home
};

struct ClientDeployEvent {
    uint16_t client_id = 0;
    DeployRequest request;
    uint32_t seq = 0;             // for NetServer::Deployed
};

// Something a client has written in the chat. channel: 0 to all, 1 their side, 2 their squad
struct NetSaid {
    uint16_t client_id = 0;
    uint8_t channel = 0u;
    std::string text;
};

struct NetGuest {
    uint16_t client_id = 0;
    std::string name;             // with the clan tag, see TcFullName
};

// TC maps: a client who plays, with a soldier of their own in the match (WarSimulation::AddPerson)
struct NetPerson {
    uint16_t client_id = 0;
    uint32_t who = 0xFFFFFFFFu;   // their number in the match
    uint8_t team = 1u, squad = 0xFFu;
    bool away = false;            // they have not been deployed yet
    const RenderFrameData* own = nullptr; // WarSimulation::BuildPersonFrame of this tick
    const std::vector<TcDeed>* deeds = nullptr;  // for their career, since the last tick; none of it gets lost on the way
    const TcRoundReport* report = nullptr;       // the round for their Battlelog, once
};

class NetServer {
public:
    NetServer();
    ~NetServer();
    NetServer(const NetServer&) = delete;
    NetServer& operator=(const NetServer&) = delete;

    bool Start(
        const MatchConfig& config,
        uint16_t discovery_port = kDefaultDiscoveryPort,
        std::string* out_error = nullptr,
        bool loopback_only = false);
    void Stop();
    bool IsRunning() const;
    uint16_t GetPort() const;
    uint16_t GetClientCount() const;

    // Pumps incoming UDP packets: discovery replies, handshakes, deploys, and inputs.
    void Poll(
        float dt_sec,
        std::vector<ClientDeployEvent>* out_deploys = nullptr,
        ClientInputPacket* out_primary_input = nullptr,
        bool* out_has_input = nullptr);

    // TC maps: a deployment has been carried out. Until then the client keeps asking, and Poll reports it again and again.
    void Deployed(const ClientDeployEvent& ev);
    // The client whose player the match's one human soldier is, 0 = nobody has joined
    uint16_t GetPlayingClient() const;
    std::string GetPlayingName() const;

    // TC maps where everybody who joins has a soldier: Poll then reports the deployments of all of them, TakeInputs what they
    // press, once per tick, and BroadcastSnapshot shows each of them what they see. A client who is not in `people` looks on.
    void SetEverybodyPlays(bool on);
    std::vector<NetGuest> GetClients() const;   // in the order in which they came
    void TakeInputs(float dt_sec, std::vector<ClientInputPacket>& out);
    std::vector<NetSaid> TakeSaid();            // since the last time; everybody it is for has got it already
    void BroadcastSnapshot(const RenderFrameData& all, uint32_t server_tick, const std::vector<NetPerson>& people);

    // Streams world header, quantized 4,000-soldier chunks, and FX to connected clients.
    // `away`: the human soldier has not been deployed yet
    void BroadcastSnapshot(const RenderFrameData& frame, uint32_t server_tick, bool away = false);
    uint64_t SentBytes(uint8_t packet_type = 0u) const; // since the start, 0 = of all kinds
    void UpdateMatchConfig(const MatchConfig& config);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

class NetClient {
public:
    NetClient();
    ~NetClient();
    NetClient(const NetClient&) = delete;
    NetClient& operator=(const NetClient&) = delete;

    bool Init(std::string* out_error = nullptr);
    void Shutdown();

    // Broadcasts LAN discovery on discovery_port + direct query to 127.0.0.1:local_port.
    void BeginDiscovery(
        uint16_t discovery_port = kDefaultDiscoveryPort,
        uint16_t local_port = kDefaultGamePort);
    void PollDiscovery(std::vector<ServerListing>& out_servers);

    bool Connect(
        const std::string& ip,
        uint16_t port,
        const std::string& player_name = "TC2Player",
        std::string* out_error = nullptr);
    void Disconnect();

    bool IsConnecting() const;
    bool IsConnected() const;
    uint16_t GetClientId() const;
    float GetPingMs() const;
    bool IsPoor() const;                // the way to the server is slow, or nothing has come from there for a moment
    const MatchConfig& GetServerMatchConfig() const;
    std::string GetRefusal() const;     // what the server said when it did not let us in, empty = nothing

    // TC maps: one player of a server's match has a soldier, the others look on
    bool Plays() const;
    bool Away() const;                  // the soldier has not been deployed yet
    bool DeployWaits() const;           // the last SendDeploy has not come true yet
    // For the player's career and their Battlelog, which stay on this computer (WarSimulation::CountDeeds, KeepReport)
    std::vector<TcDeed> TakeDeeds();
    std::vector<TcRoundReport> TakeReports();
    void SetRank(uint8_t rank);         // for the others to see
    void SetSmoothing(float factor);    // 0..1: how softly the others move
    void ShowOwnSoldier(bool on);       // Poll puts them among the others, for a view from outside (WarSimulation::LookFromOutside)

    void SendDeploy(const DeployRequest& req);
    void SendInput(const PlayerInputState& input, Vec3 pos_hint, float yaw, float pitch);

    // Sprint 17: In-game multiplayer chat send & receive
    void SendChatMessage(const std::string& msg, bool team_only);
    void SendChatMessageChannel(const std::string& msg, uint8_t channel);
    void PollChatMessages(std::vector<std::string>& out_msgs);

    // Keeps the place on the server while nothing else is sent: a level may take longer to load than the server waits.
    void KeepAlive();

    // Receives UDP world/soldier/FX packets and updates out_frame (client-side camera/interpolation).
    bool Poll(float dt_sec, RenderFrameData& out_frame, const LoadedLevel* level = nullptr);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace net

// ============================================================================
// 6. Turncoat Front Menu, Server Browser & Deploy UI (`src/ui/`)
// ============================================================================
namespace ui {

enum class MenuActionType : uint8_t {
    None = 0,
    LaunchSingleplayer,   // uses match_config
    RefreshServers,       // triggers NetClient::BeginDiscovery
    JoinServer,           // uses target_ip, target_port
    HostDedicatedServer,  // spawns turncoat_server.exe with match_config
    DeployPlayer,         // uses deploy_request
    ResumeGame,
    OpenDeployScreen,
    SwitchTeam,
    PlayAgain,
    NextMap,
    DisconnectToMainMenu,
    ApplyOptions,         // uses options
    QuitApp,
    TcSquad,             // TC maps: uses squad_op, squad_id
    TcSuicide,
    StartWithoutMe,       // TC maps: the match has been waiting for the player
    RestartCareer,        // TC maps: back to the lowest rank
    SaveLoadout,          // before a match: uses deploy_request.loadout
    AskAiIn,              // starts an AI player as the options say
    SendAiOff,            // uses ai_tag: whoever sits at the table under that name
    EndAi                 // uses ai_number: the program that was started from the menu, 0 = all
};

struct MenuAction {
    MenuActionType type = MenuActionType::None;
    MatchConfig match_config;
    DeployRequest deploy_request;
    OptionsState options;
    std::string target_ip = "127.0.0.1";
    uint16_t target_port = net::kDefaultGamePort;
    bool auto_join_hosted = true;
    uint8_t squad_op = 0u;        // as PlayerInputState::tc_squad_op
    uint8_t squad_id = 0u;
    uint8_t ui_sound = 0u;        // TC's screens: AudioEngine::UiSound + 1 that belongs to this frame, 0 = none
    std::string ai_tag;
    uint32_t ai_number = 0u;
};

struct MenuContext {
    AppScreen screen = AppScreen::MainMenu;
    uint32_t screen_w = 1280;
    uint32_t screen_h = 720;
    float dt_sec = 0.0166f;
    float time_sec = 0.0f;
    float loading_progress = 0.0f;
    std::string loading_status;
    std::string loading_note;     // why it takes longer this time
    std::string status_banner;
    bool is_multiplayer = false;
    float terrain_world_x = 1024.0f;
    float terrain_world_z = 1024.0f;
    float user_ui_scale = 1.0f;
    MinimapWorldBounds minimap_bounds{};
    const std::vector<MapCatalogEntry>* maps = nullptr;
    const std::vector<ServerListing>* servers = nullptr;
    const std::vector<std::array<uint16_t, 2>>* screen_sizes = nullptr; // what the screen can show, for the options
    const RenderFrameData* frame = nullptr;
    const AiTableView* ai = nullptr;  // who plays through the door for AI players
};

class MenuSystem {
public:
    MenuSystem();
    ~MenuSystem();
    MenuSystem(const MenuSystem&) = delete;
    MenuSystem& operator=(const MenuSystem&) = delete;

    void SetScreen(AppScreen screen);
    AppScreen GetScreen() const;

    void SetMatchConfig(const MatchConfig& cfg);
    const MatchConfig& GetMatchConfig() const;

    void SetOptions(const OptionsState& opts);
    const OptionsState& GetOptions() const;

    void SetTcRules(bool on); // the deploy screen offers what is allowed on TC maps
    void SetDeploySelection(const DeployRequest& req);
    const DeployRequest& GetDeploySelection() const;

    void SetDirectIp(const std::string& ip_and_port);

    // TC maps: page of the deploy screen and the game menu (0 = main page, 1 = customize, 2 = squad)
    void OpenTcPage(uint8_t page);
    bool ShowsTcScreens() const;     // the last screen built was one of TC's
    int32_t TcWatchedMate() const;   // the squad mate chosen as deploy point, -2 and below a flag, -1 = neither
    bool ListensForKey() const;       // the page KEY BINDINGS gets whatever is pressed next
    uint8_t TcWantsSpy() const;      // 1 = ... or the spy, or the beacon they have left; 2 = wants to be the spy

    // Processes mouse/keyboard UI input, updates screen state, returns any triggered
    // MenuAction, and emits crisp 2D draw commands into out_draw for HudRenderer.
    MenuAction UpdateAndBuildDrawList(
        const MenuContext& ctx,
        const UiMouseInput& mouse,
        UiDrawList& out_draw);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace ui

} // namespace turncoat

#pragma once
// Plays the effects of a TC level: what burns, smokes and drips there, impacts, muzzle flashes, blasts, trails and the
// marks they leave. Runs on the main thread between the simulation and the renderer; both renderers draw the result
// (RenderFrameData::fx and loose_meshes). Nothing here feeds back into the match. On other maps it is a guest: it only
// plays the fire, smoke and explosions of vehicles, and everything else is left to that map's own sprites.

#include "tc_level_logic.h"
#include "tc_gun_lamps.h"
#include "tc_look.h"
#include "tc_steps.h"
#include "../core/tc_fx_data.h"
#include "../core/player_options.h"
#include "../core/types.h"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <unordered_map>
#include <vector>

namespace turncoat::render {

class TcEffects {
public:
    // chances = 0: what the level leaves to chance is different every time
    void SetLevel(const LoadedLevel& level, uint32_t chances = 0u);
    // What the ground at a place is made of: a TcSurface, 0xFF = not known. Stays when the level changes
    using GroundFn = std::function<uint8_t(const Vec3& feet)>;
    void SetGround(GroundFn f) { ground_ = std::move(f); }
    // EFFECTS QUALITY of the options
    void SetQuality(Quality quality);
    bool Active() const { return data_ != nullptr; }
    void Update(RenderFrameData& frame);
    // Plays an effect once, or until the level ends if it is one that goes on
    bool Play(uint32_t fx, const Vec3& pos, const Vec3& dir, float scale = 1.0f);

    uint32_t LiveParticles() const { return static_cast<uint32_t>(live_.size()); }
    uint32_t LiveSources() const { return static_cast<uint32_t>(sources_.size() - free_sources_.size()); }

private:
    // Something that carries effects along: the player's gun, a grenade, a rocket
    struct Anchor {
        Mat4 world = Mat4::identity();
        Vec3 velocity{};
        float size = 1.0f;
        bool used = false;
    };
    // An emitter at work
    struct Source {
        int32_t emitter = -1;         // -1 = free
        int32_t anchor = -1;
        int32_t parent = -1;          // particle it hangs on
        uint32_t parent_born = 0u;
        uint32_t born = 0u;
        Mat4 local = Mat4::identity();
        Mat4 world = Mat4::identity();
        Vec3 last_pos{}, velocity{};
        float age = 0.0f;             // negative while it waits
        float carry = 1.0f;
        float scale = 1.0f;
        float power = 1.0f;
        uint32_t live = 0u;
        uint32_t seed = 0u;
        uint32_t round = 0u;          // of an emitter that gives everything at once, again and again
        bool placed = false;          // part of the level
        bool lasting = false;         // burns on and on: leaves room for what happens in a moment
        bool ended = false;           // no more particles, waits for the last to go
        bool in_hand = false;
        bool sure = false;            // never goes without for lack of room
    };
    struct Particle {
        int32_t emitter = -1;         // -1 = free
        int32_t source = -1;
        uint32_t source_born = 0u;
        uint32_t born = 0u;
        Vec3 pos{}, vel{};            // in the space of the source where the emitter says so
        Vec3 out{};                   // where it was sent
        Vec3 push{};                  // where the wind of its emitter blows
        float age = 0.0f, life = 1.0f;
        float size = 1.0f;
        float turn = 0.0f, turn_speed = 0.0f;
        float frame = 0.0f, frame_speed = 0.0f;
        float scale = 1.0f;
        uint32_t seed = 0u;
        bool in_hand = false;
        bool attached = false;        // lives in the space of its source
        bool fresh = true;
    };
    // What follows from an emitter's numbers, found once
    struct Traits {
        float size = 1.0f;            // largest usual size of a particle
        float life = 1.0f;
        float reach = 100.0f;         // metres beyond which nobody would see it
        float usual_reach = 100.0f;   // ... on ULTRA
        float load = 0.0f;            // particles times seconds it puts into the air, with those that come out of them
        bool still = false;           // gravity, drag, force and turbulence are all zero
    };
    struct Mark {
        TcFxDecalBox box;
        float born = 0.0f;
        float grows = 0.0f;           // seconds until it has its full size
        float reach = 100.0f;
        bool own = false;             // the player made it
    };
    // A soldier model as balls that hang on its bones
    struct SoldierShape {
        struct Ball { Vec3 center; float radius; uint32_t bone; };
        std::vector<Ball> balls;
        size_t chest = 0u;
        bool mirror = false, moved = false;
        Mat4 post = Mat4::identity(), inv_post = Mat4::identity();
    };
    struct Body {
        Vec3 pos{};                   // of the soldier
        uint32_t model = 0u;
        std::array<Vec3, 16> balls{};
    };
    // What a running effect does to the picture
    struct Screen {
        const TcFxEffect::Screen* what = nullptr; // in data_, which stays as it is while the level is up
        Vec3 pos{};
        float age = 0.0f;             // negative while it waits
        float kept = -1.0f;           // its strength where the player stood when it began, below 0 = measured all the time
        int32_t logic = -1;           // of an effect of the level: see TcFxData::Placed
    };
    struct Trail { uint32_t id = 0u; int32_t anchor = -1; bool seen = false, burns = false; };
    // A fire of RenderFrameData::burning
    struct Blaze {
        uint64_t key = 0ull;
        uint32_t fx = 0u;
        int32_t effect = -1, anchor = -1;
        float since = 0.0f;
        bool seen = false;
        struct Part { uint32_t born = 0u; int32_t source = -1; bool on = false, played = false, never = false; };
        std::vector<Part> parts;      // of the effect
    };
    struct Glare { Vec3 pos{}; float age = 0.0f; };
    struct Smoker { Vec3 pos{}; bool seen = false; };
    // One emitter of an effect that belongs to the level, or that something in the match has left burning. It only works
    // while somebody is near enough to see it.
    struct Standing {
        int32_t emitter = -1;
        int32_t logic = -1;           // see TcFxData::Placed
        int32_t mover = -1;           // TcLogicData::movers it rides on: `local` is measured there
        int32_t source = -1;
        uint32_t born = 0u;           // of the source
        uint32_t starts = 0u;         // that it knows of
        Mat4 local = Mat4::identity(), effect = Mat4::identity();
        Vec3 pos{};
        float reach = 100.0f;
        float delay = 0.0f, scale = 1.0f;
        float since = -1e6f;          // when the effect was started
        bool on = false, played = false;
    };

    float Random();
    float Random(float lo, float hi) { return lo + (hi - lo) * Random(); }
    float Value(const TcFxTrack& t, const Particle& p, float emitter_age, uint32_t slot, float far_scale) const;
    float DistanceScale(const TcFxEmitter& e, const Vec3& at) const;

    int32_t Start(int32_t effect, const Mat4& world, float scale, int32_t anchor, float farthest, bool in_hand = false, bool passing_only = false, bool sure = false);
    void StartAt(int32_t effect, const Vec3& pos, const Vec3& dir, float scale, float farthest = 1e9f, bool sure = false);
    void StartToStay(int32_t effect, const Mat4& world, float scale, float farthest);
    void MakeRoom(float dt);
    void RememberBlast(const Vec3& pos, int32_t decal);
    void Stand(int32_t effect, const TcFxEffect::Part& part, const Mat4& world, float scale, int32_t logic, float since);
    void StandLevel();
    bool Shows(const TcFxEffect::Part& part) const;
    int32_t StartEmitter(int32_t emitter, const Mat4& local, const Mat4& world, float delay, float scale);
    int32_t NewAnchor();
    void DropAnchor(int32_t anchor);
    int32_t Emit(int32_t source, float late);
    void Step(Particle& p, const TcFxEmitter& e, const Traits& t, float emitter_age, float far_scale, float dt) const;
    void Warm(int32_t source, float seconds);
    float EmitterAge(const Source& s, const TcFxEmitter& e) const;

    void NewRound();
    void RunLogic(RenderFrameData& f, float dt);
    void SinkCars(RenderFrameData& f);
    void UpdatePlaced();
    void End(Standing& st);
    void UpdateFires(const RenderFrameData& f, float dt);
    void UpdateAsGuest(RenderFrameData& f);
    bool TakeEvent(const TcFxEvent& e, bool own_mark);
    void TakeEvents(const RenderFrameData& f);
    void TakeImpacts(const RenderFrameData& f);
    void TakeShots(const RenderFrameData& f);
    void Fire(const RenderFrameData& f, const TcShotEvent& s, const Mat4& muzzle, bool in_hand);
    void TakeTorch(RenderFrameData& f);
    void TakeFlights(const RenderFrameData& f);
    void TakeSteps(const RenderFrameData& f, float dt); // see tc_steps.cpp
    void RunSources(float dt);
    void RunParticles(float dt);
    void BuildQuads(RenderFrameData& f);
    void BuildTracers(RenderFrameData& f);
    void BuildDecals(RenderFrameData& f);
    void BuildLights(RenderFrameData& f);
    void BuildScreens(RenderFrameData& f, float dt);
    void BuildShapes();
    void BuildPeople(RenderFrameData& f);
    void WatchDead(const Vec3& chest);
    void AddMark(int32_t decal, const Vec3& pos, const Vec3& normal, float size, float depth, float grows, bool own = false);
    void AddSpray(int32_t decal, const Vec3& pos, const Vec3& along, float size, float length);
    TcFxDecalBox BoxOf(const TcDecalLook& look) const;
    bool InHandMuzzle(const RenderFrameData& f, Mat4& out, float& size) const;
    const Mat4* WeaponOf(const RenderFrameData& f, const TcShotEvent& s, size_t& who) const;
    Vec3 MuzzleOf(const RenderFrameData& f, const TcShotEvent& s);
    Vec3 TipOf(uint16_t carried_mesh);
    void SetPicture(TcFxQuad& q, const TcFxEmitter& e, float frame) const;

    std::shared_ptr<const TcFxData> data_;
    const LoadedLevel* level_ = nullptr;
    GroundFn ground_;
    TcLook look_;
    std::vector<Traits> traits_;
    std::vector<Anchor> anchors_;
    std::vector<Source> sources_;
    std::vector<uint32_t> free_sources_;
    std::vector<Particle> particles_;
    std::vector<uint32_t> free_particles_, live_;
    float air_reach_ = 320.0f;        // m: as far away effects begin while the air is as full as it is
    int32_t smoke_ = -1;              // of a smoke grenade: people hide in it, so it always comes
    std::vector<Standing> standing_;   // those of the level first
    size_t level_standing_ = 0u;
    Quality quality_ = Quality::Ultra;
    std::vector<TcFxSound> lasting_;  // TcFxFrame::lasting, near or not
    TcLevelLogic logic_;
    std::unordered_map<uint32_t, float> flats_; // wheels that have burst, placement * 64 + number: when
    bool watched_ = false;                      // whether they burst while we were looking
    std::vector<int32_t> mover_anchors_; // of every mover of the level's machines, -1 while it does not move
    std::vector<TcLevelLogic::Person> people_;
    uint32_t round_ = 0u;              // RenderFrameData::round
    std::vector<Screen> screens_, standing_screens_;
    std::vector<Mark> marks_;
    size_t next_mark_ = 0u;
    std::vector<SoldierShape> shapes_;
    std::vector<Trail> trails_;
    std::vector<Blaze> fires_;
    std::vector<Glare> glares_;        // of explosions on maps of other games
    bool guest_ = false;
    float glow_ = 1.0f;                // how bright what glows is there, TC's own maps have an eye that adapts
    std::vector<Smoker> smokers_;      // smoke grenades that already smoke
    struct BlastMark { Vec3 pos{}; int32_t decal = -1; };
    std::vector<BlastMark> blast_marks_; // what the last blasts left on the ground, by x
    std::vector<BlastMark>::const_iterator FirstBlast(float x) const;
    struct Dead { Vec3 pos{}; float since = 0.0f; bool done = false; bool seen = false; };
    std::vector<Dead> dead_;
    std::vector<Body> bodies_, last_bodies_;
    struct Order { float depth; uint32_t index; };
    std::vector<Order> order_;
    struct Piece { float off; MeshInstance mesh; }; // m^2 from the camera
    std::vector<Piece> pieces_;
    std::vector<TcFxQuad> unsorted_;
    struct Portion { std::vector<Piece> pieces; uint32_t quads = 0u; }; // of the particles, for one helper; where its quads end
    std::vector<Portion> portions_;
    std::vector<uint8_t> gone_; // by place in live_

    Vec3 cam_{}, fwd_{ 0.0f, 0.0f, 1.0f };
    Frustum6Planes frustum_{};
    float now_ = 0.0f;
    uint32_t births_ = 0u;
    uint32_t random_ = 0x9E3779B9u;
    int32_t hand_anchor_ = -1;
    int32_t torch_anchor_ = -1;
    float torch_hit_ = 0.0f;
    std::vector<TcFxLight> lamps_;
    TcGunLamps gun_lamps_;            // of others
    TcSteps steps_;
    float steps_left_ = 0.0f;          // that may still stir something up at the moment
    std::vector<Vec4> tips_;           // front end of every carried mesh, w = 1 once it has been looked for
};

} // namespace turncoat::render

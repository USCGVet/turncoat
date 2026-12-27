#pragma once
// Runs the machines of a TC level that start and stop its effects, sounds and lamps (core/tc_logic_data.h). Every
// computer runs them for itself from what its pictures show, as TC's clients do: nothing here feeds back into the match.

#include "../core/tc_destruction.h"
#include "../core/tc_logic_data.h"

#include <cstdint>
#include <memory>
#include <vector>

namespace turncoat::render {

class TcLevelLogic {
public:
    struct Person { uint32_t id = 0u; Vec3 pos{}; };
    // key: 0 for a sound that is told once and plays where it began. Others are told as long as they last: they move.
    struct Sound { uint32_t name = 0u; Vec3 pos{}; uint32_t key = 0u; Vec3 velocity{}; }; // TcName
    struct Lamp { int32_t lamp = -1; float intensity = -1.0f, radius = -1.0f; }; // below 0 = the usual one
    struct Flight { bool on = false, under_way = false; Mat4 world = Mat4::identity(); Vec3 velocity{}; };
    struct Thing { uint32_t node = 0u; int32_t mesh = -1; bool flies = false; Mat4 world = Mat4::identity(); };

    // seed: what the dice begin with, 0 = something else every time
    void SetLevel(std::shared_ptr<const TcLogicData> data, uint32_t seed = 0u);
    // Everything back to where a match begins
    void Restart();
    // mode: kModeBit... of the match; eye: where the picture is seen from; me: where the player of this computer stands,
    // nullptr while there is none; others: everybody else who is alive, only looked at while WatchesOthers()
    void Step(float dt, uint8_t mode, const Vec3& eye, const Vec3* me, const std::vector<Person>& others);
    bool WatchesOthers() const { return watches_others_; }
    // Which of the level's own objects have lost pieces
    void SeeDamage(const std::vector<PieceMaskState>& damaged);

    // What an effect does: whether it runs, how often it has been started, and for how many seconds it has been running
    bool Runs(int32_t node) const { return At(node).on; }
    uint32_t Starts(int32_t node) const { return At(node).starts; }
    float RunsFor(int32_t node) const { return At(node).on ? static_cast<float>(now_ - At(node).since) : 0.0f; }

    // Sounds that began in the last step, those of effects under the effect's name, and the lamps that were told how to shine
    const std::vector<Sound>& Sounds() const { return sounds_; }
    const std::vector<Lamp>& Lamps() const { return lamps_; }
    // Where a mover is while a sequence moves it, and the objects to draw
    const std::vector<Flight>& Flights() const { return flights_; }
    const std::vector<Thing>& Things() const { return things_; }

private:
    struct State {
        bool on = false;                 // it works, plays, runs, is open or is seen; Flag: its value
        bool spent = false;              // was to work only once and has
        bool broken = false;             // Thing, Object
        // Compare: its values; Nearness: its value; Sequence: how far it has played; Lamp: intensity and radius, below 0 = as usual
        float a = 0.0f, b = 0.0f;
        double since = 0.0;              // Effect, Sequence: when it was started
        uint32_t starts = 0u;            // Effect, Sound; Switch: how many events have come
        struct Due { double at; bool mine; };
        std::vector<Due> due;            // Wait: what is to come out, and when
        std::vector<uint32_t> inside;    // Trigger: who is in it, ascending
    };
    struct Call { uint32_t node, id; float value; bool is_value, mine; };

    const State& At(int32_t node) const;
    float Random();
    static bool In(const TcLogicNode& n, uint8_t mode) { return ((n.modes | n.after) & mode) != 0u; }
    bool Here(uint32_t node) const { return In(data_->nodes[node], mode_); }
    // It can begin something, not only go on with what has begun
    bool Works(uint32_t node) const { return (data_->nodes[node].modes & mode_) != 0u; }
    void Begin(uint8_t before);
    void Reset(uint32_t node);
    void Send(uint32_t node, uint32_t id, bool mine);
    void Put(uint32_t node, uint32_t id, float value);
    void Settle();
    void Take(const Call& c);
    void Decide(uint32_t node);
    void Look(uint32_t node, const Vec3* me, const std::vector<Person>& others);
    void Play(uint32_t node, float dt);
    void Fly(float dt);

    std::shared_ptr<const TcLogicData> data_;
    std::vector<State> states_;
    std::vector<uint8_t> own_only_;      // triggers that are only there for the player of this computer
    std::vector<Call> calls_;
    std::vector<uint32_t> now_inside_;
    std::vector<Sound> sounds_;
    std::vector<Lamp> lamps_;
    std::vector<Flight> flights_;
    std::vector<Thing> things_;
    double now_ = 0.0;
    uint32_t random_ = 0x6D2B79F5u;
    uint8_t mode_ = 0u;
    bool watches_others_ = false;
};

} // namespace turncoat::render

#pragma once

#include "tc_sound_runtime.h"

#include "../core/tc_events.h"

#include <functional>
#include <random>
#include <unordered_map>
#include <vector>

// The sound of a TC level itself: its sound areas with their echoes, everything that hums, burns or flaps at a fixed
// place, and what is heard from far away.
namespace turncoat::audio {

enum class TcPlace : uint8_t { Unknown, Field, Pond, Street, Alley, Station, Platform, Tunnel, Train, Room, Stairs, Scaffold };

class TcAmbience {
public:
    using Blocked = std::function<float(const Vec3&)>;      // 0 open .. 1 behind walls, seen from the listener
    using Current = std::function<float(const Vec3&)>;      // 0 somebody has cut the power there .. 1 as always; empty = everywhere

    TcAmbience(const assets::TcSoundLibrary& lib, TcSoundStore& store, TcSoundRuntime& runtime, uint32_t seed);

    // Name of the game mode's part of the level ("levels/mp_subway/rush"); 0 = none of them.
    void SetMode(uint32_t world) { mode_ = world; }
    // battle: 0 quiet .. 1 fighting everywhere
    void Update(const Vec3& ears, float dt, float battle, const Blocked& blocked, const Current& current = {});
    void Silence();
    // What carries one of the level's sounds has been broken, or stands whole again when a new round begins.
    void SetBroken(size_t spot, bool broken) { if (spot < spots_.size()) spots_[spot].broken = broken; }

    TcPlace PlaceAt(const Vec3& p) const;
    static bool Underground(TcPlace p) {
        return p == TcPlace::Station || p == TcPlace::Platform || p == TcPlace::Tunnel || p == TcPlace::Train || p == TcPlace::Room;
    }
    // What a boot meets in such a place when nothing better is known.
    static TcSurface GroundAt(TcPlace p);
    // The kind of surroundings the patches ask for: 0 field, 1 street, 2 large hall, 3 alley, 6 small room.
    int AreaType() const { return area_type_; }
    TcPlace Here() const { return here_; }
    float Proximity(size_t area, const Vec3& p) const;
    float Playing(size_t area) const { return area < areas_.size() ? areas_[area].level : 0.0f; }
    int SpotsPlaying() const { return spots_playing_; }

private:
    struct AreaRun {
        float near01 = 0.0f;            // how much we are in it
        float level = 0.0f;             // amplitude that was sent
        float input = 1.0f;             // from the mixers
        bool has_input = false;
        uint32_t handle = 0;
        float silent = 0.0f;
        bool inside = false;
        TcPlace place = TcPlace::Unknown;
    };
    struct SpotRun {
        uint32_t handle = 0;
        double next = 0.0;              // one-shots: when it is heard again
        float range = 0.0f;
        bool looping = false;
        bool usable = false;
        bool broken = false;
        bool electric = false;
        float pace = 1.0f;              // of what is electric
    };
    struct FarRun {
        int32_t world = -1;
        size_t sound = 0;
        double next = 0.0;
        uint32_t handle = 0;
        double end = 0.0;
    };

    const assets::TcSoundLibrary& lib_;
    TcSoundStore& store_;
    TcSoundRuntime& rt_;
    std::mt19937 rng_;
    double now_ = 0.0;
    float wait_ = 0.0f;
    size_t spot_at_ = 0;
    int spots_playing_ = 0;
    uint32_t mode_ = 0;
    std::vector<AreaRun> areas_;
    std::vector<SpotRun> spots_;
    std::vector<FarRun> far_;
    std::vector<float> node_;           // value every node of the level's sound logic puts out
    std::unordered_map<uint64_t, float> sent_;
    TcPlace here_ = TcPlace::Unknown;
    int area_type_ = 0;
    int32_t blast_far_ = -1, blast_above_ = -1;
    double next_blast_ = 6.0;

    float uniform(float a, float b);
    void update_areas(const Vec3& ears, float dt, const Current& current);
    void update_spots(const Vec3& ears, const Blocked& blocked, const Current& current);
    void update_far(const Vec3& ears, float battle);
};

} // namespace turncoat::audio

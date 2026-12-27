#pragma once

// TC's map of a level: the satellite picture, the building outlines and the hatched area
// outside the round's borders, baked into one texture the way TC's shader lays them over each
// other. The borders differ per mode, side and Rush stage, so the picture is baked again on a
// worker thread when one of those changes.

#include "../assets/tc_level_info.h"
#include "hud_geometry.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace turncoat::assets {
class TcUiAssets;
}

namespace turncoat::render {

enum class TcMapBorders : uint8_t { Conquest, Rush, SquadRush, TeamDeathmatch, SquadDeathmatch };

class TcLevelMap {
public:
    ~TcLevelMap();

    // False when the install has no map for this level.
    bool Init(const assets::TcUiAssets& ui, const std::string& map_name);
    // A level of TC2 under TC's rules: the map of its commander's screen, in TC's colours
    bool Init(const assets::TcUiAssets& ui, const LoadedLevel& level);
    bool valid() const { return valid_; }
    // False until the first picture is there.
    bool ready() const { return texture_.w != 0u; }

    // Called every frame. attackers is the arming side in Rush, stage counts from 0. In a building with several floors the
    // walls of the one the viewer is on are drawn.
    void Update(TcMapBorders borders, uint8_t team, uint8_t attackers, uint8_t stage, float pixels_per_meter, const Vec3& viewer);

    // Texture position of a point of the level.
    float U(float world_x) const { return (world_x - x0_) / (x1_ - x0_); }
    float V(float world_z) const { return (z1_ - world_z) / (z1_ - z0_); }
    float x0() const { return x0_; }
    float x1() const { return x1_; }
    float z0() const { return z0_; }
    float z1() const { return z1_; }

    HudDynamicTexture& texture() { return texture_; }

private:
    struct Bake {
        std::thread thread;
        std::atomic<bool> done{false};
        std::string borders;
        int storey = -1;
        uint32_t w = 0u, h = 0u;
        std::vector<uint8_t> rgba;
    };
    void Run(Bake& b) const;

    struct Own;                          // the pictures of a level of TC2
    std::shared_ptr<const Own> own_;
    const assets::TcUiAssets* ui_ = nullptr;
    bool valid_ = false;
    std::string folder_;                 // "levels/mp_subway/ui/"
    std::vector<assets::TcLevelInfo::Storey> storeys_;
    float opacity_ = 1.0f, plan_edge_ = 0.5f, plan_opacity_ = 1.0f;
    int satellite_ = -1, detail_ = -1, plants_ = -1;
    float center_x_ = 0.0f, center_z_ = 0.0f, size_ = 1024.0f;   // the whole picture, in the level's meters
    float x0_ = 0.0f, x1_ = 1.0f, z0_ = 0.0f, z1_ = 1.0f;        // the part that is baked
    std::string wanted_, shown_;
    int shown_storey_ = -1;
    std::unique_ptr<Bake> bake_;
    HudDynamicTexture texture_;
};

} // namespace turncoat::render

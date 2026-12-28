#pragma once

// What only the picture knows of guns that are fired. Every flash sits at the muzzle it comes from, wherever that is right now,
// and looks the way the flash of that kind of gun does, with the flames it throws. And the empty cases fly out: a few turns
// through the air, a hop or two, then they lie on the ground for a while. Every player's own program throws them for the shots
// it hears of, the match knows nothing about them.

#include "../core/types.h"

#include <array>
#include <cstdint>
#include <functional>
#include <vector>

namespace turncoat::render {

class TcGunfire {
public:
    struct GunFlash {
        FlashLook look = FlashLook::Rifle;
        float size = 1.0f;                                  // of the flash itself, times what the match says
        float often = 0.0f, shortest = 0.0f, longest = 0.0f; // the flame along the barrel: how many of the shots have one, m
        float thin = 0.0f, thick = 0.0f, heat = 0.0f;       // m, and 0 = a thin flame .. 1 = a blast
    };
    // The closest thing between two points: whether there is one, where it is and how it faces
    using Touch = std::function<bool(const Vec3& from, const Vec3& to, Vec3& at, Vec3& normal)>;

    void SetTouch(Touch touch) { touch_ = std::move(touch); }
    void SetLevel(LoadedLevel& level);   // adds the shapes of the cases: before the renderer gets to see the level
    void Update(RenderFrameData& f);     // before a picture is drawn, after everything else has been put into it

private:
    struct Case {
        Vec3 pos{}, vel{}, spin{};       // of its middle; spin: axis times radians a second
        Quat turn = Quat::identity(), flat = Quat::identity(); // now, and how it is going to lie
        float age = 0.0f, lies = -1.0f;  // seconds; lies: since it came to rest, below 0 = it flies
        float stays = 8.0f;              // seconds it may lie there
        float lens = 1.0f;               // how much smaller it is drawn at first: as large as the gun in the hands
        uint32_t id = 0u;
        uint8_t kind = 0u;               // which of meshes_
    };

    struct Muzzle { Vec3 pos{}, right{}, up{}, ahead{}; const GunFlash* flash = nullptr; }; // its place and its axes in the world

    Touch touch_;
    std::array<int32_t, 3> meshes_{ -1, -1, -1 }; // LoadedLevel::meshes: of rifles, of the larger ones, of pistols
    std::vector<Case> cases_;
    mutable std::vector<Muzzle> muzzles_; // of everybody near enough, for one picture
    Vec3 eye_{};
    float time_ = -1.0f;
    uint32_t next_ = 0u, dice_ = 0x2545F491u;

    float Roll(float low, float high);
    void Blaze(RenderFrameData& f) const;
    void Throw(const RenderFrameData& f, const TcShotEvent& s, const Vec3& walks);
    void Move(Case& c, float dt);
};

} // namespace turncoat::render

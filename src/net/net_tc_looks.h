#pragma once

// PKT_PEOPLE_LOOKS: what everybody holds and does, and the guns that lie about (core/tc_soldier_look.h). It is the same for
// all who play. Whatever has changed goes out at once and a second time shortly after, and little by little all the rest does
// too, so that a lost packet does not matter for long.

#include "net_tc_hud.h"

#include "../core/tc_soldier_look.h"

#include <vector>

namespace turncoat::net {

constexpr uint32_t kLooksPerPacket = 100u, kLyingGunsPerPacket = 24u;

// A packet by itself. Reading refuses whatever is not a look: false, and nothing is taken over.
struct ToldLook { uint32_t who = 0u; SoldierLook look{}; };
std::vector<uint8_t> WriteLooks(uint32_t tick, const std::vector<ToldLook>& looks, const std::vector<LyingGun>& guns);
bool ReadLooks(const uint8_t* payload, size_t n, uint32_t& tick, std::vector<ToldLook>& looks, std::vector<LyingGun>& guns);

// The server's side
class LooksOut {
public:
    // Takes down what there is to see in this tick, and returns what is to be told of it now
    const std::vector<std::vector<uint8_t>>& Take(const RenderFrameData& f, uint32_t tick);
    std::vector<std::vector<uint8_t>> Everything() const; // for somebody who has just come
    void Forget() { *this = LooksOut{}; }

private:
    struct Told {
        SoldierLook look{};
        uint64_t key = 0u;
        float began = 0.0f;          // when they began with it, by the clock of the match
        float hit = -1.0f;           // when they were hit
        uint8_t news = 0u;           // so many times it still has to go out
        bool there = false;
    };
    struct Gun {
        LyingGun told{}, now{};
        uint32_t sent = 0u;          // in this tick, for the last time
        uint8_t news = 0u;
        bool there = false;
    };
    std::vector<Told> of_;           // by the soldiers' numbers
    std::vector<Gun> guns_;
    std::vector<std::vector<uint8_t>> out_;
    uint32_t cursor_ = 0u, tick_ = 0u;
    float time_ = 0.0f;
};

// The player's side
class LooksIn {
public:
    void Take(const uint8_t* payload, size_t n);
    void Step(float dt);                          // time goes on for everybody, whether there is news or not
    SoldierLook Of(uint32_t who) const;           // without pitch and way, which go with their place
    void Guns(std::vector<LyingGun>& out) const;

private:
    struct Known {
        SoldierLook look{};
        uint32_t tick = 0u;
        bool any = false;
    };
    struct Gun {
        LyingGun shown{}, told{};
        uint32_t tick = 0u;
        float quiet = 0.0f;                       // s since the last word of it
    };
    std::vector<Known> of_;
    std::vector<Gun> guns_;
};

} // namespace turncoat::net

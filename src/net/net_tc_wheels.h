#pragma once

// PKT_TC_WHEELS: the vehicles of TC's rules, hull and turret, and who sits in them. Every packet says at what time of the match
// they stood like that, so that a joined player's program can show them as they are for the eyes that ride along in one.

#include "net_tc_hud.h"

#include <array>
#include <vector>

namespace turncoat::net {

constexpr uint32_t kWheelsPerPacket = 20u;
constexpr uint32_t kStandingWheelsEvery = 8u; // steps: those that stand still and are empty are not told of in every one

struct NetWheel {
    uint32_t index = 0u;             // of RenderFrameData::vehicles
    VehicleKind kind = VehicleKind::Jeep;
    int16_t tc_no = -1;
    uint8_t mesh_set = 63u;          // of VehicleMeshSets, 63 = the server does not know
    uint8_t team = 0u;
    bool absent = false, wreck = false, burns = false, turbo = false;
    bool spotted = false;            // by the side of whoever gets the packet
    Vec3 at{}, fwd{ 0.0f, 0.0f, 1.0f }, up{ 0.0f, 1.0f, 0.0f };
    float turret_yaw = 0.0f, turret_pitch = 0.0f, rotor = 0.0f, speed = 0.0f;
    float left01 = 1.0f;             // of its health
    uint8_t pylons = 0u;
    uint32_t missiles = 0u;          // on them
    std::array<uint16_t, 8> crew{ 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu };
    std::array<float, 8> crew_yaw{}, crew_pitch{}; // where they look, or point the gun of their seat
    float recoil = 0.0f;
};

struct NetWheels {
    uint32_t tick = 0u;
    float time_sec = 0.0f;           // of the match
    uint32_t all = 0u;               // vehicles there are
    std::vector<NetWheel> wheels;
};

template <class Io, class W> void VisitNetWheel(Io& io, W& w) {
    io.Whole(w.index, 0, static_cast<int64_t>(kMaxVehicles) - 1);
    io.Kind(w.kind, static_cast<uint32_t>(VehicleKind::MobileAA) + 1u);
    io.Whole(w.tc_no, -1, 126);
    io.Whole(w.mesh_set, 0, 63);
    io.Flag(w.absent);
    if (w.absent) return;
    io.Whole(w.team, 0, 2);
    io.Flag(w.wreck);
    io.Flag(w.burns);
    io.Flag(w.turbo);
    io.Flag(w.spotted);
    for (auto* f : { &w.at.x, &w.at.y, &w.at.z }) io.Real(*f, -2048.0f, 1.0f / 1024.0f, 22u);
    for (auto* f : { &w.fwd.x, &w.fwd.y, &w.fwd.z, &w.up.x, &w.up.y, &w.up.z }) io.Real(*f, -1.0f, 1.0f / 16383.0f, 15u);
    io.Turn(w.turret_yaw);
    io.Real(w.turret_pitch, -1.6f, 3.2f / 4095.0f, 12u);
    io.Real(w.rotor, 0.0f, kTwoPi / 1023.0f, 10u);
    io.Real(w.speed, 0.0f, 0.02f, 13u);
    io.Share(w.left01);
    io.Whole(w.pylons, 0, 32);
    if (w.pylons != 0u) io.Whole(w.missiles, 0, 0xFFFFFFFFll);
    bool kicks = w.recoil > 0.0f;
    io.Flag(kicks);
    if (kicks) io.Real(w.recoil, 0.0f, 1.0f / 15.0f, 4u);
    for (size_t k = 0u; k < w.crew.size(); ++k) {
        bool there = w.crew[k] != 0xFFFFu;
        io.Flag(there);
        if (!there) continue;
        io.Whole(w.crew[k], 0, 0xFFFE);
        io.Real(w.crew_yaw[k], -kPi, kTwoPi / 1023.0f, 10u);
        io.Real(w.crew_pitch[k], -1.6f, 3.2f / 127.0f, 7u);
    }
}

template <class Io, class P> void VisitWheels(Io& io, P& p) {
    io.Whole(p.tick, 0, 0xFFFFFFFFll);
    io.Exact(p.time_sec, 0.0f, 1.0e7f);
    io.Whole(p.all, 0, kMaxVehicles);
    io.List(p.wheels, kWheelsPerPacket, [&](auto& w) { VisitNetWheel(io, w); });
}

// What a side is told in this step. `all`: those that stand around as well
std::vector<std::vector<uint8_t>> WriteWheels(const RenderFrameData& f, uint32_t tick, uint32_t step, uint8_t side, bool all);

class WheelsIn {
public:
    // Whatever is wrong with a packet or too late is thrown away
    void Take(const uint8_t* payload, size_t n);
    bool Any() const { return !of_.empty(); }
    size_t All() const { return of_.size(); }
    double Newest() const { return newest_; }
    // How that one stands at `clock`, the time of the match in the picture. False: nothing has been heard of it yet
    bool At(size_t index, double clock, NetWheel& out) const;
    // All of them, with the meshes of the player's own files. `team`: their side
    void Show(std::vector<VehicleRenderState>& out, double clock, const LoadedLevel* level, uint8_t team) const;

private:
    struct Stand { float time_sec = 0.0f; NetWheel w; };
    struct Way { std::array<Stand, 6> of{}; uint32_t n = 0u; }; // the last few, oldest first
    std::vector<Way> of_;
    float newest_ = 0.0f;
};

} // namespace turncoat::net

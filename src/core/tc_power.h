#pragma once

// The electricity of a TC level, hall by hall, and the cabinets on its walls that cut it. TC has nothing of the kind, this is
// ours (TcHouseRules::power_cuts). Picture, bots, lifts and sound all ask here how much light or current there is, so that they
// agree.

#include "math.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace turncoat {

inline constexpr uint32_t kMaxPowerSections = 8u;
inline constexpr uint32_t kMaxPowerAreas = 12u; // of all sections of a level together, as many as the shaders have room for

// An upright box, turned about its middle like an object with that yaw
struct PowerArea {
    float x = 0.0f, z = 0.0f, half_x = 1.0f, half_z = 1.0f; // along its own axes
    float low = 0.0f, high = 1.0f;                          // y
    float sin_a = 0.0f, cos_a = 1.0f;
    float soft = 2.0f;                                      // m around it over which everything becomes as usual again

    static PowerArea Of(float x0, float x1, float z0, float z1, float low, float high, float soft = 2.0f) {
        PowerArea a;
        a.x = (x0 + x1) * 0.5f;
        a.z = (z0 + z1) * 0.5f;
        a.half_x = (x1 - x0) * 0.5f;
        a.half_z = (z1 - z0) * 0.5f;
        a.low = low;
        a.high = high;
        a.soft = soft;
        return a;
    }
    static PowerArea Turned(float x, float z, float half_x, float half_z, float yaw_deg, float low, float high, float soft = 2.0f) {
        PowerArea a = Of(x - half_x, x + half_x, z - half_z, z + half_z, low, high, soft);
        a.sin_a = std::sin(deg_to_rad(yaw_deg));
        a.cos_a = std::cos(deg_to_rad(yaw_deg));
        return a;
    }
    // 1 inside, falling to 0 over `soft`. The shaders do the same, see B3Power
    float Share(const Vec3& p) const {
        const float dx = p.x - x, dz = p.z - z;
        const float u = std::max(0.0f, std::fabs(dx * cos_a - dz * sin_a) - half_x), w = std::max(0.0f, std::fabs(dx * sin_a + dz * cos_a) - half_z);
        const float v = std::max({ 0.0f, low - p.y, p.y - high });
        const float s = saturate(1.0f - std::sqrt(u * u + v * v + w * w) / soft);
        return s * s * (3.0f - 2.0f * s);
    }
};

struct PowerSection {
    std::string name;               // "TICKET HALL"
    std::vector<PowerArea> areas;
    std::vector<Vec3> lights;       // emergency lights: they come on when all others go out
    float Share(const Vec3& p) const {
        float s = 0.0f;
        for (const PowerArea& a : areas) s = std::max(s, a.Share(p));
        return s;
    }
};

// A cabinet that cuts the current of its section, and gives it back
struct PowerBox {
    uint32_t placement = 0u;        // index into LoadedLevel::static_placements
    uint32_t section = 0u;
    Vec3 front{};                   // the middle of its doors
    Vec3 out{ 0.0f, 0.0f, 1.0f };   // the way they look
    Vec3 lamp{};                    // the small lamp on top of it: green, and red while the current is off
    uint32_t lamp_placement = 0u;
};

struct LevelPower {
    std::vector<PowerSection> sections; // at most kMaxPowerSections
    std::vector<PowerBox> boxes;

    bool Empty() const { return sections.empty(); }
    // The section a place belongs to, -1 = none
    int32_t At(const Vec3& p) const {
        int32_t best = -1;
        float most = 0.5f;
        for (size_t i = 0u; i < sections.size(); ++i) {
            const float s = sections[i].Share(p);
            if (s > most || (best < 0 && s >= most)) most = s, best = static_cast<int32_t>(i);
        }
        return best;
    }
};

// The current in a section right now
struct PowerState {
    bool off = false;
    float since = 1000.0f;          // s since it was cut or came back
};

inline float PowerChance(uint32_t a, uint32_t b) {
    uint32_t h = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u) * 0x85EBCA6Bu;
    h ^= h >> 15u;
    h *= 0x2C1B3C6Du;
    h ^= h >> 12u;
    h *= 0x297A2D39u;
    h ^= h >> 15u;
    return static_cast<float>(h >> 8u) / 16777216.0f;
}

inline constexpr float kPowerDies = 1.1f, kPowerWakes = 2.6f; // s after which every lamp is out, and burns again

// How bright a lamp burns, 1 = as always: each dies and wakes in its own way. `who` = any number of its own
inline float PowerLamp(const PowerState& s, uint32_t who) {
    if (s.since > (s.off ? kPowerDies + 2.5f : kPowerWakes)) return s.off ? 0.0f : 1.0f;
    const float a = PowerChance(who, 1u), b = PowerChance(who, 2u);
    const auto blinks = [&](float per_s) { return PowerChance(who, 16u + static_cast<uint32_t>(s.since * per_s + b * 8.0f)); };
    if (s.off) {
        const float dies = 0.25f + (kPowerDies - 0.25f) * a;
        if (s.since >= dies) return 0.06f * std::exp((dies - s.since) * 2.5f); // tubes glow on for a moment
        const float t = s.since / dies;
        return (blinks(18.0f) < 0.35f + 0.4f * t ? 0.12f : 1.0f) * (1.0f - 0.45f * t);
    }
    const float wakes = 0.1f + 1.4f * a * a, settles = 0.25f + 0.65f * b;
    const float t = s.since - wakes;
    if (t < 0.0f) return 0.0f;
    if (t < settles) return blinks(14.0f) < 0.45f ? 0.08f : 0.5f + 0.4f * t / settles;
    return std::min(1.0f, 0.9f + 0.5f * (t - settles));
}
// What the lamps of a section give together
inline float PowerMean(const PowerState& s) {
    if (s.since > (s.off ? kPowerDies + 2.5f : kPowerWakes)) return s.off ? 0.0f : 1.0f;
    float sum = 0.0f;
    for (uint32_t i = 0u; i < 9u; ++i) sum += PowerLamp(s, 0x5151u + i);
    return sum / 9.0f;
}
// Motors run down and up again
inline float PowerPace(const PowerState& s) { return s.off ? saturate(1.0f - s.since / 0.9f) : saturate(s.since / 1.4f); }
// Nobody makes anything out by the light of the lamps any more
inline bool PowerIsOut(const PowerState& s) { return s.off ? s.since > 0.8f : s.since < 0.6f; }

} // namespace turncoat

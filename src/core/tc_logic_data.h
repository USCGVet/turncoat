#pragma once
// The small machines of a TC level that start and stop what is seen and heard around the match: areas somebody walks
// into, clocks, dice and switches, and the wires between them. Read from the level's own documents by
// assets/tc_subway_logic.inl, run by render/tc_level_logic.cpp. Positions are game coordinates.

#include "tc_moves.h"
#include "math.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string_view>
#include <vector>

namespace turncoat {

// TC names the events and values of its entities by this number
constexpr uint32_t TcFieldId(std::string_view name) {
    uint32_t h = 5381u;
    for (const char c : name) h = (h * 33u) ^ static_cast<uint8_t>(c);
    return h;
}

// An upright prism
struct TcLogicArea {
    std::vector<Vec2> outline; // x, z
    float y_min = 0.0f, y_max = 0.0f;

    // Metres to it, 0 inside
    float Distance(const Vec3& p) const {
        if (outline.size() < 3u) return 1e9f;
        bool inside = false;
        float edge = 1e18f;
        for (size_t i = 0u, j = outline.size() - 1u; i < outline.size(); j = i++) {
            const Vec2 &a = outline[i], &b = outline[j];
            if ((a.y > p.z) != (b.y > p.z) && p.x < (b.x - a.x) * (p.z - a.y) / (b.y - a.y) + a.x) inside = !inside;
            const float dx = b.x - a.x, dz = b.y - a.y, len = dx * dx + dz * dz;
            const float t = len > 1e-6f ? clamp_val(((p.x - a.x) * dx + (p.z - a.y) * dz) / len, 0.0f, 1.0f) : 0.0f;
            const float ex = p.x - a.x - dx * t, ez = p.z - a.y - dz * t;
            edge = std::min(edge, ex * ex + ez * ez);
        }
        const float up = std::max({ 0.0f, y_min - p.y, p.y - y_max });
        return std::sqrt((inside ? 0.0f : edge) + up * up);
    }
};

struct TcLogicWire {
    uint32_t to = 0u;               // node
    uint32_t out = 0u, in = 0u;     // TcFieldId of what leaves the one and of what it is to the other
    bool value = false;             // carries a number, otherwise an event
};

struct TcLogicNode {
    enum Kind : uint8_t {
        Relay,      // the border of a prefab: what goes in comes out under the same name
        Trigger,    // somebody enters, leaves or is in one of its areas
        OwnOnly,    // lets pass what the player of this computer has caused
        Nearness,   // 1 for a camera in its areas, falling to 0 `a` metres away
        Compare,    // its values a and b
        Flag,       // a switch
        FlagEvents, // tells when a switch is turned
        Wait,       // passes an event on after a to b seconds
        Dice,       // passes an event on as a success with the chance a, otherwise as a failure
        Sequence,   // events and values along `length` seconds
        Gate,       // passes events on while it is open
        Splitter,   // passes events on; `once`: only the first
        Switch,     // passes every event on by the next of its `a` ways
        Hub,        // passes on whichever of its values has come last
        Object,     // something of the match: tells when it is destroyed
        Effect, Sound, Lamp, Thing // what all of them are for; a thing is an object that they move, show or hide
    };
    struct Event { float at = 0.0f; uint32_t id = 0u; };
    struct Track {
        uint32_t id = 0u;
        bool steps = false;         // keeps a value until the next one
        std::vector<Vec2> keys;     // seconds, value
        float At(float t) const {
            if (keys.empty()) return 0.0f;
            size_t k = 0u;
            while (k + 1u < keys.size() && keys[k + 1u].x <= t) ++k;
            if (steps || k + 1u >= keys.size() || t <= keys[k].x) return keys[k].y;
            const Vec2 &from = keys[k], &to = keys[k + 1u];
            return from.y + (to.y - from.y) * (t - from.x) / std::max(to.x - from.x, 1e-6f);
        }
    };

    Kind kind = Relay;
    uint8_t modes = 0xFFu;          // kModeBit... of the matches it belongs to
    uint8_t after = 0u;             // in these, which follow them, it only goes on with what it has begun
    bool begins = false;            // with the match, by itself; Flag, Gate: how it stands then; Trigger: works then
    bool once = false;
    bool loops = false;             // Sequence; Sound: goes on until somebody stops it
    bool on_change = false;         // Compare: also when one of its values changes
    bool one_at_a_time = false;     // Wait: takes nothing in while something is waiting
    float a = 0.0f, b = 0.0f;
    float length = 0.0f;
    uint32_t name = 0u;             // Effect, Sound: TcName
    bool heard = false;             // Effect: has a sound of its own
    int32_t lamp = -1;              // TcLookData::lamps
    int32_t mesh = -1;              // Thing: LoadedLevel::meshes
    uint32_t pictures = 1u;         // Thing: cloth that waves by itself has a mesh for each picture of it, one after the other ...
    float per_second = 0.0f, late = 0.0f; // ... shown at this rate, and not all of them in step (s)
    int32_t stands_for = -1;        // Thing, Object: the one of LoadedLevel::static_placements that is this very object
    int32_t mover = -1;             // Effect, Sound, Thing: TcLogicData::movers it is fixed to, -1 = to the level
    Mat4 place = Mat4::identity();  // Effect, Sound, Thing: in the level or on its mover
    Vec3 pos() const { return { place.m[3][0], place.m[3][1], place.m[3][2] }; }
    std::vector<TcLogicArea> areas;
    std::vector<Event> events;      // Sequence
    std::vector<Track> tracks;      // Sequence
    std::vector<TcLogicWire> wires; // to those it works on
};

// A plane, a missile, the search light of a helicopter: sequences move it about, and what is fixed to it goes along
struct TcLogicMover {
    struct Way {
        uint32_t sequence = 0u;     // node
        std::array<MoveCurve, 6> parts;
    };
    std::vector<Way> ways;
    int32_t on = -1;                // the mover it is itself fixed to, -1 = the level
    Mat4 around = Mat4::identity(); // what the ways are measured in, in the level or on that mover
    Mat4 rest = Mat4::identity();   // where it is before it has gone one of them
};

struct TcLogicData {
    std::vector<TcLogicNode> nodes;
    std::vector<TcLogicMover> movers;
};

} // namespace turncoat

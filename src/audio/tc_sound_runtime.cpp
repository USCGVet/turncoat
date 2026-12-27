#include "tc_sound_runtime.h"

#include "tc_room_reverb.h"
#include "../core/tc_opened.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

#include <immintrin.h>

namespace turncoat::audio {

using namespace assets;

namespace {

constexpr int kBlock = TcSoundRuntime::kBlock;
constexpr float kRate = static_cast<float>(TcSoundRuntime::kRate);
constexpr float kDt = static_cast<float>(kBlock) / kRate;
constexpr float kPi = 3.14159265358979f;
constexpr float kSilence = -200.0f;
constexpr float kHalfPower = 0.7071f;   // share of the centre, the bass and a rear speaker in each of two speakers
constexpr float kMakeUp = 0.0f;         // dB added at the end, to be about as loud as the rest of the game

constexpr uint32_t code(const char (&s)[5]) {
    return (uint32_t(uint8_t(s[0])) << 24) | (uint32_t(uint8_t(s[1])) << 16) | (uint32_t(uint8_t(s[2])) << 8) | uint8_t(s[3]);
}

float from_db(float db) { return std::pow(10.0f, db * 0.05f); }
float to_db(float a) { return a > 1.0e-10f ? 20.0f * std::log10(a) : kSilence; }
float clamp01(float x) { return std::clamp(x, 0.0f, 1.0f); }

// Cubic between the points, with the slopes stored in the data; flat outside.
float curve_at(const TcCurvePoint* p, size_t n, float x) {
    if (n == 0u) return 0.0f;
    if (x <= p[0].x) return p[0].y;
    for (size_t i = 1; i < n; ++i) {
        if (x > p[i].x) continue;
        const float h = p[i].x - p[i - 1].x;
        if (h <= 0.0f) return p[i].y;
        const float t = (x - p[i - 1].x) / h, t2 = t * t, t3 = t2 * t;
        return (2.0f * t3 - 3.0f * t2 + 1.0f) * p[i - 1].y + (t3 - 2.0f * t2 + t) * h * p[i - 1].k +
               (-2.0f * t3 + 3.0f * t2) * p[i].y + (t3 - t2) * h * p[i].k;
    }
    return p[n - 1].y;
}

// Decibels lost over the distance to a positioned output. Without a curve of its own it falls off like in the open.
float fall_off(const TcSoundGraph& g, const TcSoundNode& n, float distance) {
    if (n.curve_count > 0u) return curve_at(&g.curve[n.curve], n.curve_count, std::max(0.0f, distance - n.number[0]));
    if (n.type == TcNodeType::Direct) return 0.0f;
    return -20.0f * std::log10(std::max(1.0f, distance / std::max(0.1f, n.number[0])));
}

struct Biquad {
    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;

    static Biquad low_pass(float hz, float q) { return cook(hz, q, 0, 1.0f); }
    static Biquad high_pass(float hz, float q) { return cook(hz, q, 1, 1.0f); }
    static Biquad band_pass(float hz, float width) { return cook(hz, hz / std::max(1.0f, width), 2, 1.0f); }
    static Biquad peak(float hz, float gain, float q) { return cook(hz, q, 3, gain); }
    static Biquad low_shelf(float hz, float gain) { return cook(hz, 0.7071f, 4, gain); }
    static Biquad high_shelf(float hz, float gain) { return cook(hz, 0.7071f, 5, gain); }

private:
    static Biquad cook(float hz, float q, int kind, float gain) {
        const float w = 2.0f * kPi * std::clamp(hz, 10.0f, 23000.0f) / kRate;
        const float cs = std::cos(w), sn = std::sin(w);
        const float al = sn / (2.0f * std::clamp(q, 0.05f, 40.0f));
        const float a = std::sqrt(std::max(1.0e-4f, gain));     // gain is an amplitude
        float b0 = 1, b1 = 0, b2 = 0, a0 = 1, a1 = 0, a2 = 0;
        switch (kind) {
            case 0: b0 = (1 - cs) / 2; b1 = 1 - cs; b2 = b0; a0 = 1 + al; a1 = -2 * cs; a2 = 1 - al; break;
            case 1: b0 = (1 + cs) / 2; b1 = -(1 + cs); b2 = b0; a0 = 1 + al; a1 = -2 * cs; a2 = 1 - al; break;
            case 2: b0 = al; b1 = 0; b2 = -al; a0 = 1 + al; a1 = -2 * cs; a2 = 1 - al; break;
            case 3: b0 = 1 + al * a; b1 = -2 * cs; b2 = 1 - al * a; a0 = 1 + al / a; a1 = -2 * cs; a2 = 1 - al / a; break;
            default: {
                const float s = 2 * std::sqrt(a) * al, sg = kind == 4 ? 1.0f : -1.0f;
                b0 = a * ((a + 1) - sg * (a - 1) * cs + s);
                b1 = sg * 2 * a * ((a - 1) - sg * (a + 1) * cs);
                b2 = a * ((a + 1) - sg * (a - 1) * cs - s);
                a0 = (a + 1) + sg * (a - 1) * cs + s;
                a1 = sg * -2 * ((a - 1) + sg * (a + 1) * cs);
                a2 = (a + 1) + sg * (a - 1) * cs - s;
            }
        }
        return Biquad{b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0};
    }
};

struct BiquadState {
    float z1 = 0, z2 = 0;
    void run(const Biquad& c, float* x, int n) {
        float a = z1, b = z2;
        for (int i = 0; i < n; ++i) {
            const float v = x[i];
            const float y = c.b0 * v + a;
            a = c.b1 * v - c.a1 * y + b;
            b = c.b2 * v - c.a2 * y;
            x[i] = y;
        }
        z1 = a;
        z2 = b;
    }
};

constexpr int kMaxChannels = 6;

struct Buffer {
    int channels = 0;           // 0 = silent
    float x[kMaxChannels][kBlock];

    void reset() { channels = 0; }
    void open(int n) {
        n = std::min(n, kMaxChannels);
        for (int c = channels; c < n; ++c) std::fill(x[c], x[c] + kBlock, 0.0f);
        channels = std::max(channels, n);
    }
};

// A recording in play.
struct Lane {
    TcStreamDecoder dec;
    std::shared_ptr<TcClip> clip;
    int32_t wave = -1;
    uint32_t variation = 0;
    std::vector<uint16_t> order;        // segments still to play, last one first
    bool shuffle = false;
    bool tail = false;                  // plays what comes after the loop
    bool waiting = false;
    bool released = false;
    uint8_t loop_mode = 0;
    double phase = 0.0;                 // position inside `fifo`
    int have = 0;                       // samples in `fifo`, including four of history
    int channels = 1;
    int rate = 48000;
    double delay = 0.0;                 // samples until it starts
    double waited = 0.0;
    float gain = -1.0f;                 // of the last block, < 0 = not started
    float fade = 1.0f, fade_step = 0.0f;
    double fade_wait = 0.0;             // samples until the fade begins
    double played = 0.0;                // output samples
    double left = 0.0;                  // samples of the segment that are not decoded yet
    double step = 1.0;                  // recording samples per output sample
    double offset = 0.0;                // seconds to leave out at the start
    float fifo[TcStreamDecoder::kMaxChannels][TcStreamDecoder::kFrame + 4]{};
};

struct NodeState {
    float f[4]{};
    int32_t i[4]{};
    double time = 0.0;                  // samplers: start of the last piece
    uint32_t prev = 0;                  // trigger inputs of the last step, one bit each
    uint32_t live = 0;                  // crossfader: groups that are playing
    bool running = false;
    bool fresh = true;
};

struct PluginState {
    BiquadState z[kMaxChannels];
    float a = 0.0f, b = 0.0f, c = 0.0f;
    std::vector<float> line;
    uint32_t pos = 0;
};

// Hearing with two ears: the far one gets the sound later and duller.
struct EarState {
    float line[64]{};
    uint32_t pos = 0;
    float delay[2]{}, gain[2]{}, dull[2]{}, z[2]{};
    bool set = false;
};

struct OutputState {
    int32_t node = -1;
    float level = kSilence;             // dB before the window
    float gain = 0.0f;                  // amplitude of the last block
    float env = 0.0f;                   // how loud the recording itself is right now
    float cutoff = 24000.0f;
    float pan[kMaxChannels][4]{};       // shares of the four speakers in the last block, for every channel
    bool hdr = true, bypass_headroom = false, started = false;
    bool mixed = false;                 // something came out of it in this block
    std::unique_ptr<EarState> ears;
    BiquadState bass[kMaxChannels];
};

struct Instance {
    uint32_t handle = 0;
    TcPlay play;
    const TcSoundPatch* patch = nullptr;
    int32_t scope = -1;
    float loudness = 0.0f;
    std::vector<float> slots;
    std::vector<NodeState> nodes;
    std::vector<PluginState> plugins;
    std::vector<std::unique_ptr<Lane>> lanes;       // by position in graph.lanes
    std::vector<uint16_t> next_lane;                // per node: lane for the next start
    std::vector<OutputState> outs;
    std::vector<uint32_t> events;                   // to raise, oldest first
    std::vector<std::pair<float, uint32_t>> later;  // seconds left, event
    std::vector<int32_t> raised;                    // slots to clear after the step
    uint32_t last_event = 0;
    int reacted = -1;                               // counts instead of playing when not negative
    float delay = 0.0f;
    float gain = 1.0f, gain_step = 0.0f;            // for Kill
    float occlusion = 0.0f;
    float distance = 0.0f, azimuth = 0.0f, elevation = 0.0f, radial = 0.0f;
    double age = 0.0;
    float quiet = 0.0f;                             // seconds without anything to hear
    double touched = 0.0;                           // when the last event was raised
    bool rests = false;                             // nothing in the patch happens by itself while it is silent
    bool stopped = false, dead = false, asleep = false;
    bool hushed = false;                            // left out of the output on purpose (TURNCOAT_SOUND_SOLO)
    float loudest = kSilence;
};

struct Command {
    enum Kind { Add, Event, Param, Place, Gain, Pitch, Occlusion, Stop, Finish, Kill, StopTag, KillAll } kind = Add;
    uint32_t handle = 0, name = 0;
    float value = 0.0f;
    Vec3 pos{}, velocity{};
    std::unique_ptr<Instance> instance;
};

struct MixerRun {
    std::vector<float> slots;
    std::vector<std::pair<uint32_t, float>> inputs;
    int users = 0;
    bool always = false;
};

struct GroupRun {
    int32_t parent = -1;
    float gain_db = 0.0f, pitch = 1.0f;         // own, smoothed
    float total_db = 0.0f, total_pitch = 1.0f;  // with the parents'
};

struct StateRun {
    bool active = false;
    float left = 0.0f;                          // seconds, for states with a duration
    float amount = 0.0f;                        // 0..1
    uint32_t sound = 0;
};

float dot3(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 cross3(const Vec3& a, const Vec3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

} // namespace

struct TcSoundRuntime::Impl {
    const TcSoundLibrary& lib;
    TcSoundStore& store;

    // Shared with the game thread.
    mutable std::mutex mutex;
    std::vector<Command> queue;
    uint32_t next_handle = 0;
    struct Alive { uint32_t tag = 0u; int32_t asset = -1; };
    std::unordered_map<uint32_t, Alive> alive;          // by handle
    std::unordered_map<uint32_t, int> tagged;
    TcEars ears;
    std::vector<TcRoomSend> rooms;
    std::vector<std::pair<int32_t, bool>> mixer_switch, state_switch;
    std::vector<std::pair<int32_t, std::pair<uint32_t, float>>> mixer_input;
    std::vector<std::pair<float, float>> outside_new;
    std::unordered_map<int32_t, std::vector<uint8_t>> room_data;
    float volume = 1.0f, music = 1.0f, speech = 1.0f;
    int master = 2;                                     // "HiFi", TC's default
    bool paused = false;
    bool headphones = false;
    TcRuntimeStats stats;
    std::vector<Trace> trace;
    bool tracing = false;
    std::atomic<float> window_seen{80.0f};
    std::atomic<float> shake_seen[3]{};
    std::unordered_map<uint64_t, float> mixer_out;      // mixer and output -> value
    mutable std::unordered_map<int32_t, float> range_of;

    // The mixing thread's own.
    Vec3 shake{};
    std::vector<std::unique_ptr<Instance>> live;
    std::vector<Buffer> voices;
    Buffer louder_bass;
    float bus_dialog = 1.0f, bus_loading = 1.0f;
    TcEars here;
    Vec3 right{1, 0, 0};
    std::vector<MixerRun> mixers;
    std::vector<GroupRun> groups;
    std::vector<StateRun> states;
    std::vector<std::pair<float, float>> outside;       // level, seconds left
    std::mt19937 rng;
    std::unordered_map<int32_t, uint32_t> last_variation;
    float window_top = 80.0f, window_charge = 0.0f;
    int32_t loudest_asset = -1;
    struct Spawn { int32_t scope, asset; double time; Vec3 pos; };
    std::vector<Spawn> spawns;
    std::unordered_map<uint64_t, double> gates;         // asset and node -> when it opens again
    double now = 0.0;
    // Where the sounds are added up, left and right. The game itself is mixed for four speakers around the listener;
    // speech, interface, music and bass have ways of their own past the compressor.
    enum Bank { kMain, kMainRear, kAlt, kAltRear, kAside, kTune, kBass, kEcho, kBanks };
    float bank[kBanks][2][kBlock]{};
    // The same for sounds that take part in the loudness window. They are heard a millisecond later, so that the
    // window is down when a loud one begins.
    static constexpr int kAhead = 48;
    float windowed[kBanks][2][kBlock + kAhead]{};
    float window_gain = 1.0f;
    TcRoomReverb reverb[2];
    int32_t reverb_room[2] = {-1, -1};
    float reverb_gain[2] = {0.0f, 0.0f};
    BiquadState muffle[4][2], high_pass[4], dirt_z[4][3], shelf[4], shelf_low[4], rear_shelf[2];
    float muffle_hz = 24000.0f;
    float comp_env = 0.0f, comp_gain = 1.0f, out_gain = 1.0f;
    float ready[kBlock * 2]{};
    int ready_at = kBlock;
    float cpu = 0.0f;
    float pause_gain = 1.0f;
    std::vector<std::string> solo;

    Impl(const TcSoundLibrary& l, TcSoundStore& s, uint32_t seed) : lib(l), store(s), rng(seed) {
        mixers.resize(lib.mixers.size());
        for (size_t i = 0; i < mixers.size(); ++i) mixers[i].slots.assign(lib.mixers[i].graph.slots, 0.0f);
        states.resize(lib.states.size());
        groups.resize(lib.groups.size());
        for (size_t i = 0; i < groups.size(); ++i) {
            for (size_t k = 0; k < groups.size(); ++k) {
                if (k != i && lib.groups[k].index == lib.groups[i].parent) groups[i].parent = static_cast<int32_t>(k);
            }
        }
        window_top = lib.hdr.top_min;
        // For measuring one kind of sound in the middle of a battle: only assets with one of these parts in their
        // name are heard, everything else goes on in silence and still counts for the loudness window.
        if (const char* only = std::getenv("TURNCOAT_SOUND_SOLO")) {
            for (const char* p = only; *p;) {
                const char* e = std::strchr(p, ',');
                const size_t n = e ? static_cast<size_t>(e - p) : std::strlen(p);
                if (n > 0u) solo.emplace_back(p, n);
                p += n + (e ? 1u : 0u);
            }
        }
        // These two describe where the listener is; the level drives them all the time.
        for (size_t i = 0; i < mixers.size(); ++i) {
            if (lib.mixers[i].name.find("areatype") != std::string::npos || lib.mixers[i].name.find("ambienttype") != std::string::npos) {
                mixers[i].always = true;
            }
        }
    }

    float uniform(float a, float b) {
        return a + (b - a) * static_cast<float>(rng() >> 8) * (1.0f / 16777216.0f);
    }

    // ---- Game thread ----

    const TcSoundPatch* patch_of(int32_t asset, const TcSoundConfig** config = nullptr) const {
        if (asset < 0 || static_cast<size_t>(asset) >= lib.assets.size()) return nullptr;
        const TcSoundAsset& a = lib.assets[static_cast<size_t>(asset)];
        if (a.kind == TcSoundAsset::Patch) return &lib.patches[static_cast<size_t>(a.index)];
        if (a.kind != TcSoundAsset::Config) return nullptr;
        const TcSoundConfig& c = lib.configs[static_cast<size_t>(a.index)];
        if (config) *config = &c;
        return &lib.patches[static_cast<size_t>(c.patch)];
    }

    std::unique_ptr<Instance> build(const TcPlay& p) const {
        const TcSoundConfig* config = nullptr;
        const TcSoundPatch* patch = patch_of(p.asset, &config);
        if (!patch) return nullptr;
        auto in = std::make_unique<Instance>();
        const TcSoundGraph& g = patch->graph;
        in->play = p;
        in->patch = patch;
        in->scope = config && config->scope >= 0 ? config->scope : patch->scope;
        in->loudness = p.loudness_db != 0.0f ? p.loudness_db : config && config->loudness != 0.0f ? config->loudness : patch->loudness;
        in->slots.assign(g.slots, 0.0f);
        in->nodes.resize(g.nodes.size());
        in->plugins.resize(g.plugins.size());
        in->lanes.resize(g.lanes.size());
        in->next_lane.assign(g.nodes.size(), 0u);
        in->delay = p.delay;
        in->occlusion = p.occlusion;
        for (const TcSoundInput& i : g.inputs) {
            if (i.slot < 0 || i.slot >= static_cast<int32_t>(g.slots) || i.kind == 1u) continue;
            float v = i.value;
            if (i.kind == 2u) {
                if (config) {
                    for (const auto& [name, wave] : config->waves) {
                        if (name == i.name) v = static_cast<float>(wave + 1);
                    }
                }
                if (p.wave >= 0) v = static_cast<float>(p.wave + 1);
            } else {
                if (config) {
                    for (const auto& [name, value] : config->params) {
                        if (name == i.name) v = value;
                    }
                }
                for (const auto& [name, value] : p.params) {
                    if (name == i.name) v = value;
                }
            }
            in->slots[static_cast<size_t>(i.slot)] = v;
        }
        for (size_t i = 0; i < g.nodes.size(); ++i) {
            const TcNodeType t = g.nodes[i].type;
            if (t != TcNodeType::Cone && t != TcNodeType::Flat && t != TcNodeType::Direct) continue;
            OutputState o;
            o.node = static_cast<int32_t>(i);
            in->outs.push_back(std::move(o));
        }
        if (!solo.empty()) {
            const std::string_view name = lib.AssetName(p.asset);
            in->hushed = std::none_of(solo.begin(), solo.end(), [&](const std::string& s) { return name.find(s) != std::string_view::npos; });
        }
        in->rests = p.keep && patch->looping == 0u;
        for (const TcSoundNode& n : g.nodes) in->rests = in->rests && n.type != TcNodeType::LoopPlayer;
        const uint32_t start = p.event ? p.event : patch->start_event;
        if (start && start != TcPlay::kNoEvent) in->events.push_back(start);
        return in;
    }

    void push(Command&& c) {
        std::lock_guard<std::mutex> lock(mutex);
        queue.push_back(std::move(c));
    }

    // ---- Mixing thread: control ----

    static float port(const Instance& in, const TcSoundGraph& g, size_t i) {
        const TcSoundPort& p = g.ports[i];
        return p.slot >= 0 && static_cast<size_t>(p.slot) < in.slots.size() ? in.slots[static_cast<size_t>(p.slot)] : p.value;
    }
    static void set(Instance& in, const TcSoundGraph& g, size_t i, float v) {
        const TcSoundPort& p = g.ports[i];
        if (p.slot >= 0 && static_cast<size_t>(p.slot) < in.slots.size()) in.slots[static_cast<size_t>(p.slot)] = v;
    }
    static bool rises(NodeState& s, int bit, float v) {
        const uint32_t m = 1u << bit;
        const bool on = v > 0.5f, was = (s.prev & m) != 0u;
        s.prev = on ? s.prev | m : s.prev & ~m;
        return on && !was;
    }

    float mixer_value(int32_t mixer, uint32_t name) const {
        if (mixer < 0 || static_cast<size_t>(mixer) >= mixers.size()) return 0.0f;
        const TcSoundGraph& g = lib.mixers[static_cast<size_t>(mixer)].graph;
        for (const TcSoundInput& o : g.inputs) {
            if (o.kind != 3u || o.name != name) continue;
            const MixerRun& r = mixers[static_cast<size_t>(mixer)];
            if (!r.always && r.users == 0) return o.value;
            return o.slot >= 0 && static_cast<size_t>(o.slot) < r.slots.size() ? r.slots[static_cast<size_t>(o.slot)] : o.value;
        }
        return 0.0f;
    }

    void run_mixer(size_t index) {
        const TcSoundGraph& g = lib.mixers[index].graph;
        MixerRun& r = mixers[index];
        const auto get = [&](size_t i) {
            const TcSoundPort& p = g.ports[i];
            return p.slot >= 0 ? r.slots[static_cast<size_t>(p.slot)] : p.value;
        };
        const auto put = [&](size_t i, float v) {
            const int32_t s = g.ports[i].slot;
            if (s >= 0) r.slots[static_cast<size_t>(s)] = v;
        };
        for (const TcSoundNode& n : g.nodes) {
            switch (n.type) {
                case TcNodeType::MixerInput:
                    for (int k = 0; k < n.item_count; ++k) {
                        const TcSoundItem& it = g.items[static_cast<size_t>(n.item + k)];
                        float v = it.number[1];
                        for (const auto& [name, value] : r.inputs) {
                            if (name == static_cast<uint32_t>(it.ref)) v = value;
                        }
                        put(it.port, v);
                    }
                    break;
                case TcNodeType::MixerOutput:
                    for (int k = 0; k < n.item_count; ++k) {
                        const TcSoundItem& it = g.items[static_cast<size_t>(n.item + k)];
                        for (const TcSoundInput& o : g.inputs) {
                            if (o.kind == 3u && o.name == static_cast<uint32_t>(it.ref) && o.slot >= 0) r.slots[static_cast<size_t>(o.slot)] = get(it.port);
                        }
                    }
                    break;
                case TcNodeType::MixerValue: put(n.port, n.number[0]); break;
                case TcNodeType::Transform: put(n.port + 2u, transform(n.mode, get(n.port), get(n.port + 1u), n.number[0] != 0.0f)); break;
                case TcNodeType::ScaleClamp:
                    put(n.port + 5u, scale_clamp(get(n.port), get(n.port + 1u), get(n.port + 2u), get(n.port + 3u), get(n.port + 4u)));
                    break;
                case TcNodeType::MinMax: {
                    float hi = -1.0e30f, lo = 1.0e30f;
                    int hi_at = 0, lo_at = 0;
                    for (int k = 0; k < n.item_count; ++k) {
                        const float v = get(g.items[static_cast<size_t>(n.item + k)].port);
                        if (v > hi) { hi = v; hi_at = k; }
                        if (v < lo) { lo = v; lo_at = k; }
                    }
                    put(n.port, hi);
                    put(n.port + 1u, static_cast<float>(hi_at));
                    put(n.port + 2u, lo);
                    put(n.port + 3u, static_cast<float>(lo_at));
                    break;
                }
                default: break;
            }
        }
    }

    static float transform(int op, float x, float y, bool degrees) {
        switch (op) {
            case 0: return x + y;
            case 1: return x - y;
            case 2: return x * y;
            case 3: return y != 0.0f ? x / y : 0.0f;
            case 4: return std::sin(degrees ? x * kPi / 180.0f : x);
            case 12: return x >= 0.0f ? std::pow(x, y) : 0.0f;
            case 14: return std::fabs(x);
            default: return x;
        }
    }
    static float scale_clamp(float v, float in0, float in1, float out0, float out1) {
        const float t = in1 == in0 ? (v >= in1 ? 1.0f : 0.0f) : clamp01((v - in0) / (in1 - in0));
        return out0 + (out1 - out0) * t;
    }
    static float shape(float type, float t) {
        t = clamp01(t);
        return type >= 0.5f ? std::sin(t * kPi * 0.5f) : t;
    }
    static float fader(const TcSoundGraph& g, const TcSoundNode& n, int k, float c) {
        const TcSoundItem& it = g.items[static_cast<size_t>(n.item + k)];
        float a = 1.0f;
        if (c > it.number[1]) a *= shape(it.number[3], 1.0f - (c - it.number[1]) / std::max(1.0e-6f, it.number[2] - it.number[1]));
        if (k > 0) {
            const TcSoundItem& before = g.items[static_cast<size_t>(n.item + k - 1)];
            a *= shape(before.number[3], (c - before.number[1]) / std::max(1.0e-6f, before.number[2] - before.number[1]));
        }
        return a * it.number[0];
    }

    int32_t pick_variation(int32_t wave) {
        const TcSoundWave& w = lib.waves[static_cast<size_t>(wave)];
        const uint32_t n = static_cast<uint32_t>(w.variations.size());
        if (n <= 1u) return 0;
        const auto it = last_variation.find(wave);
        uint32_t v = 0;
        if (it == last_variation.end()) v = w.random ? rng() % n : 0u;
        else if (w.random) v = (it->second + 1u + rng() % (n - 1u)) % n;
        else v = (it->second + 1u) % n;
        last_variation[wave] = v;
        return static_cast<int32_t>(v);
    }

    void fill_order(Lane& l, bool first) {
        const TcSoundWave& w = lib.waves[static_cast<size_t>(l.wave)];
        const TcSoundVariation& v = w.variations[l.variation];
        const int n = v.segment_count, a = std::min<int>(v.loop_first, n - 1), b = std::clamp<int>(v.loop_last, a, n - 1);
        l.order.clear();
        if (l.loop_mode == 0) {
            if (!first) return;
            for (int i = n - 1; i >= 0; --i) l.order.push_back(static_cast<uint16_t>(i));
            if (l.shuffle) std::shuffle(l.order.begin(), l.order.end(), rng);
            return;
        }
        if (l.released) {
            // The loop has ended: only what comes after it.
            if (!first) for (int i = n - 1; i > b; --i) l.order.push_back(static_cast<uint16_t>(i));
            l.loop_mode = 0;
            l.tail = true;
            return;
        }
        for (int i = b; i >= a; --i) l.order.push_back(static_cast<uint16_t>(i));
        if (l.shuffle) std::shuffle(l.order.begin(), l.order.end(), rng);
        if (first) for (int i = a - 1; i >= 0; --i) l.order.push_back(static_cast<uint16_t>(i));
    }

    // The loop ends: the piece that plays now (or the first one, when none does) is followed by the end of the recording.
    void release_lane(Lane& l) {
        const TcSoundVariation& v = lib.waves[static_cast<size_t>(l.wave)].variations[l.variation];
        const int n = v.segment_count, a = std::min<int>(v.loop_first, n - 1), b = std::clamp<int>(v.loop_last, a, n - 1);
        l.released = true;
        if (l.tail || l.loop_mode == 0) return;
        const bool begun = !l.waiting;
        const uint16_t first = l.order.empty() ? static_cast<uint16_t>(0) : l.order.back();
        l.order.clear();
        for (int i = n - 1; i > b; --i) l.order.push_back(static_cast<uint16_t>(i));
        if (!begun) l.order.push_back(first);
        l.loop_mode = 0;
    }

    // One shot of an automatic gun: a piece of the loop with the end of the recording behind it.
    void one_piece(Lane& l, int count) {
        const TcSoundVariation& v = lib.waves[static_cast<size_t>(l.wave)].variations[l.variation];
        const int n = v.segment_count, b = std::clamp<int>(v.loop_last, 0, n - 1);
        l.order.clear();
        for (int i = n - 1; i > b; --i) l.order.push_back(static_cast<uint16_t>(i));
        l.order.push_back(piece_of(l, count));
        l.loop_mode = 0;
    }
    uint16_t piece_of(const Lane& l, int count) {
        const TcSoundVariation& v = lib.waves[static_cast<size_t>(l.wave)].variations[l.variation];
        const int n = v.segment_count, a = std::min<int>(v.loop_first, n - 1), b = std::clamp<int>(v.loop_last, a, n - 1);
        if (count < a) return static_cast<uint16_t>(count);
        if (!l.shuffle) return static_cast<uint16_t>(a + (count - a) % (b - a + 1));
        return static_cast<uint16_t>(a + static_cast<int>(rng() % static_cast<uint32_t>(b - a + 1)));
    }

    // Opens the next segment of the recording; false when there is none.
    bool open_next(Lane& l) {
        if (l.order.empty()) fill_order(l, false);
        if (l.order.empty()) return false;
        const TcSoundWave& w = lib.waves[static_cast<size_t>(l.wave)];
        const TcSoundVariation& v = w.variations[l.variation];
        const uint16_t piece = l.order.back();
        l.order.pop_back();
        if (!l.dec.Open(l.clip, w.segments[v.segment + piece].offset)) return false;
        l.tail = piece > v.loop_last;
        l.left = l.dec.Length();
        l.channels = std::min(l.dec.Channels(), kMaxChannels);
        l.rate = l.dec.Rate();
        return true;
    }

    // The next shot. It follows the last piece without a seam when it comes at about its end.
    void next_piece(Instance& in, size_t node, int32_t wave, float offset) {
        const TcSoundNode& n = in.patch->graph.nodes[node];
        NodeState& s = in.nodes[node];
        if (n.voice_count == 0u) return;
        const int count = s.i[2]++;
        const double at = std::max(now, s.time + static_cast<double>(in.play.period) * 0.97);
        Lane* cur = in.lanes[static_cast<size_t>(n.voice + (in.next_lane[node] + n.voice_count - 1u) % n.voice_count)].get();
        if (cur && cur->wave == wave && !cur->tail) {
            if (cur->waiting) {
                if (!cur->order.empty()) cur->order.insert(cur->order.end() - 1, piece_of(*cur, count));
                s.time = at;
                return;
            }
            const double end = now + (cur->left + cur->have - cur->phase) / std::max(0.01, cur->step * kRate);
            if (at > end - 0.025 && at < end + 0.003) {
                cur->order.push_back(piece_of(*cur, count));
                s.time = end;
                return;
            }
        }
        const float wait = static_cast<float>(at - now);
        Lane* next = start_lane(in, node, wave, -1, wait, offset, n.mode, n.number[1] != 0.0f);
        s.time = at;
        if (!next) return;
        one_piece(*next, count);
        if (cur) {
            cur->fade_wait = wait * kRate;
            cur->fade_step = -1.0f / (0.02f * kRate);
        }
    }

    Lane* start_lane(Instance& in, size_t node, int32_t wave, int32_t variation, float delay, float offset, uint8_t loop, bool shuffle) {
        const TcSoundGraph& g = in.patch->graph;
        const TcSoundNode& n = g.nodes[node];
        if (n.voice_count == 0u || wave < 0 || static_cast<size_t>(wave) >= lib.waves.size() ||
            lib.waves[static_cast<size_t>(wave)].variations.empty()) return nullptr;
        if (in.reacted >= 0) { ++in.reacted; return nullptr; }
        const uint16_t slot = static_cast<uint16_t>(n.voice + in.next_lane[node] % n.voice_count);
        in.next_lane[node] = static_cast<uint16_t>(in.next_lane[node] + 1u);
        auto l = std::make_unique<Lane>();
        l->wave = wave;
        l->variation = static_cast<uint32_t>(variation >= 0 ? variation : pick_variation(wave)) %
                       static_cast<uint32_t>(lib.waves[static_cast<size_t>(wave)].variations.size());
        l->delay = std::max(0.0f, delay) * kRate;
        l->offset = lib.waves[static_cast<size_t>(wave)].seekable ? offset + in.play.from_s : 0.0f;
        l->loop_mode = loop;
        l->shuffle = shuffle;
        l->clip = store.Get(wave, l->variation, true);
        l->waiting = true;
        fill_order(*l, true);
        in.lanes[slot] = std::move(l);
        ++stats.started;
        if (tracing) {
            std::lock_guard<std::mutex> lock(mutex);
            trace.push_back({in.handle, lib.AssetName(in.play.asset), lib.waves[static_cast<size_t>(wave)].name,
                             static_cast<int>(in.lanes[slot]->variation), now, in.loudest, in.distance, in.occlusion});
        }
        return in.lanes[slot].get();
    }

    bool lanes_busy(const Instance& in, size_t node) const {
        const TcSoundNode& n = in.patch->graph.nodes[node];
        for (int k = 0; k < n.voice_count; ++k) {
            if (in.lanes[static_cast<size_t>(n.voice + k)]) return true;
        }
        return false;
    }

    // One step of the graph. Returns true while something will still happen on its own.
    bool evaluate(Instance& in) {
        const TcSoundGraph& g = in.patch->graph;
        bool busy = false;
        for (const int32_t s : in.raised) in.slots[static_cast<size_t>(s)] = 0.0f;
        in.raised.clear();
        const auto raise = [&](int32_t slot) {
            if (slot < 0 || static_cast<size_t>(slot) >= in.slots.size()) return;
            in.slots[static_cast<size_t>(slot)] = 1.0f;
            in.raised.push_back(slot);
        };
        // An event that was raised in the last step waits for the next one, so that its edge is seen.
        for (auto& [left, event] : in.later) {
            left -= kDt;
            if (left <= 0.0f) in.events.push_back(event);
        }
        in.later.erase(std::remove_if(in.later.begin(), in.later.end(), [](const auto& e) { return e.first <= 0.0f; }), in.later.end());
        busy = !in.later.empty();
        const uint32_t last = in.last_event;
        in.last_event = 0u;
        for (size_t i = 0; i < in.events.size();) {
            if (in.events[i] == last) { ++i; busy = true; continue; }
            for (const TcSoundInput& e : g.inputs) {
                if (e.kind == 1u && e.name == in.events[i]) raise(e.slot);
            }
            in.last_event = in.events[i];
            in.events.erase(in.events.begin() + static_cast<std::ptrdiff_t>(i));
            break;
        }
        busy = busy || !in.events.empty();

        for (size_t i = 0; i < g.nodes.size(); ++i) {
            const TcSoundNode& n = g.nodes[i];
            NodeState& s = in.nodes[i];
            const size_t p = n.port;
            const auto get = [&](size_t k) { return port(in, g, p + k); };
            const auto put = [&](size_t k, float v) { set(in, g, p + k, v); };
            const auto item = [&](int k) -> const TcSoundItem& { return g.items[static_cast<size_t>(n.item + k)]; };
            switch (n.type) {
                case TcNodeType::Receive:
                    for (int k = 0; k < n.item_count; ++k) set(in, g, item(k).port, port(in, g, item(k).port + 1u));
                    break;
                case TcNodeType::Send:
                    for (int k = 0; k < n.item_count; ++k) {
                        const float v = port(in, g, item(k).port);
                        if (item(k).number[0] == 0.0f) set(in, g, item(k).port + 1u, v);
                        else if (rises(s, k, v)) in.events.push_back(static_cast<uint32_t>(item(k).ref));
                    }
                    break;
                case TcNodeType::MixerReceive:
                    for (int k = 0; k < n.item_count; ++k) {
                        uint32_t name = 0;
                        std::memcpy(&name, &item(k).number[0], 4);
                        set(in, g, item(k).port, mixer_value(item(k).ref, name));
                    }
                    break;
                case TcNodeType::Transform: put(2, transform(n.mode, get(0), get(1), n.number[0] != 0.0f)); break;
                case TcNodeType::ScaleClamp: put(5, scale_clamp(get(0), get(1), get(2), get(3), get(4))); break;
                case TcNodeType::Random:
                    if (rises(s, 0, get(0)) || s.fresh) s.f[0] = uniform(n.number[0], n.number[1]);
                    put(1, s.f[0]);
                    break;
                case TcNodeType::MultiCrossfader: {
                    const bool start = rises(s, 0, get(0)), stop = rises(s, 1, get(1));
                    if (start || n.mode == 0u) s.f[0] = get(2);
                    if (start) s.running = true;
                    for (int k = 0; k < n.item_count; ++k) {
                        const float a = fader(g, n, k, s.f[0]);
                        const uint32_t m = 1u << (k & 31);
                        const bool was = (s.live & m) != 0u, on = s.running && a > 0.0005f;
                        // Started and stopped at once: a single shot, the loop's first piece and then its end.
                        const bool begin = on && (start || (!was && !stop)), end = stop ? was || begin : was && !on;
                        set(in, g, item(k).port, a);
                        set(in, g, item(k).port + 1u, begin ? 1.0f : 0.0f);
                        set(in, g, item(k).port + 2u, end ? 1.0f : 0.0f);
                        s.live = on && !stop ? s.live | m : s.live & ~m;
                    }
                    if (stop) s.running = false;
                    break;
                }
                case TcNodeType::Crossfader2: {
                    const float c = clamp01(get(0));
                    put(1, std::cos(c * kPi * 0.5f));
                    put(2, std::sin(c * kPi * 0.5f));
                    break;
                }
                case TcNodeType::WaveSwitcher: {
                    const int count = n.wave_count;
                    if (count == 0) { put(2, 0.0f); break; }
                    int at = s.i[0];
                    if (s.fresh) at = n.number[1] != 0.0f ? static_cast<int>(rng() % static_cast<uint32_t>(count)) : static_cast<int>(n.number[0]);
                    const bool step = rises(s, 0, get(1));
                    if (g.ports[p].slot >= 0) at = static_cast<int>(std::floor(get(0) + 0.5f));
                    else if (step && n.mode != 0u && count > 1) at = (at + 1 + static_cast<int>(rng() % static_cast<uint32_t>(count - 1))) % count;
                    else if (step && !s.fresh) at = (at + 1) % count;
                    at = std::clamp(at, 0, count - 1);
                    put(3, !s.fresh && at != s.i[0] ? 1.0f : 0.0f);
                    s.i[0] = at;
                    put(2, static_cast<float>(g.waves[static_cast<size_t>(n.wave + at)] + 1));
                    break;
                }
                case TcNodeType::SimpleSelector: {
                    if (n.item_count == 0u) break;
                    const int at = std::clamp(static_cast<int>(std::floor(get(0) + 0.5f)), 0, static_cast<int>(n.item_count) - 1);
                    put(1, port(in, g, item(at).port));
                    break;
                }
                case TcNodeType::Selector: {
                    const float v = get(0);
                    int at = -1, other = -1;
                    for (int k = 0; k < n.item_count; ++k) {
                        if (std::fabs(item(k).number[0] - v) < 0.5f) at = k;
                        if (std::fabs(item(k).number[0] - n.number[0]) < 0.5f) other = k;
                    }
                    if (at < 0) at = other;
                    put(1, at >= 0 ? port(in, g, item(at).port) : 0.0f);
                    break;
                }
                case TcNodeType::Logic: {
                    bool any = false, all = n.item_count > 0u;
                    for (int k = 0; k < n.item_count; ++k) {
                        const bool on = port(in, g, item(k).port) > 0.5f;
                        any = any || on;
                        all = all && on;
                    }
                    put(0, (n.mode == 1u ? any : all) ? 1.0f : 0.0f);
                    break;
                }
                case TcNodeType::Condition:
                    for (int k = 0; k < n.item_count; ++k) {
                        const float x = port(in, g, item(k).port), y = port(in, g, item(k).port + 1u);
                        bool yes = false;
                        switch (static_cast<int>(item(k).number[0])) {
                            case 3: yes = std::fabs(x - y) < 1.0e-4f; break;
                            case 4: yes = x < y; break;
                            case 5: yes = x > y; break;
                            case 6: yes = x <= y; break;
                            case 7: yes = x >= y; break;
                            default: break;
                        }
                        set(in, g, item(k).port + 2u, yes ? 1.0f : 0.0f);
                    }
                    break;
                case TcNodeType::DeMux: {
                    const bool hit = rises(s, 0, get(0));
                    int at = static_cast<int>(std::floor(get(1) + 0.5f));
                    const int count = n.item_count;
                    if (count > 0) at = n.mode != 0u ? ((at % count) + count) % count : std::clamp(at, 0, count - 1);
                    for (int k = 0; k < count; ++k) set(in, g, item(k).port, hit && k == at ? 1.0f : 0.0f);
                    break;
                }
                case TcNodeType::Switcher: {
                    const bool hit = rises(s, 0, get(0));
                    const float v = get(1);
                    int at = -1, other = -1;
                    for (int k = 0; k < n.item_count; ++k) {
                        if (std::fabs(item(k).number[0] - v) < 0.5f) at = k;
                        if (std::fabs(item(k).number[0] - n.number[0]) < 0.5f) other = k;
                    }
                    if (at < 0) at = other;
                    for (int k = 0; k < n.item_count; ++k) set(in, g, item(k).port, hit && k == at ? 1.0f : 0.0f);
                    break;
                }
                case TcNodeType::EventSwitcher:
                    for (int k = 0; k < n.item_count; ++k) {
                        if (rises(s, k, port(in, g, item(k).port))) s.f[0] = item(k).number[0];
                    }
                    put(0, s.f[0]);
                    break;
                case TcNodeType::EventGate: {
                    // A sound that is started anew every time never gets a second event itself: there the pause counts from
                    // one start to the next (somebody who is hit by a burst cries out once and not with every bullet).
                    const bool once = in.patch->looping == 0u && !in.play.keep;
                    double& open = once ? gates[(static_cast<uint64_t>(in.play.asset) << 32) | i] : s.time;
                    const bool hit = rises(s, 0, get(0)) && get(3) > 0.5f && now >= open;
                    if (hit) open = now + get(2);
                    put(1, hit ? 1.0f : 0.0f);
                    break;
                }
                case TcNodeType::Timer: {
                    const bool start = rises(s, 0, get(0)), stop = rises(s, 1, get(1));
                    if (start) { s.running = true; s.f[0] = 0.0f; }
                    if (stop) s.running = false;
                    bool tick = false;
                    const float period = get(2);
                    if (s.running && !start) {
                        s.f[0] += kDt;
                        if (s.f[0] >= period) {
                            tick = true;
                            s.f[0] = n.mode == 0u ? std::max(0.0f, s.f[0] - period) : period;
                            if (n.mode != 0u) s.running = false;
                        }
                    }
                    put(3, tick ? 1.0f : 0.0f);
                    put(4, period > 0.0f ? clamp01(s.f[0] / period) : 1.0f);
                    busy = busy || s.running;
                    break;
                }
                case TcNodeType::Lfo: {
                    if (s.fresh) s.f[0] = n.mode != 0u ? uniform(0.0f, 1.0f) : 0.0f;
                    s.f[0] += get(0) * kDt;
                    s.f[0] -= std::floor(s.f[0]);
                    const float w = 0.5f + 0.5f * std::sin(s.f[0] * 2.0f * kPi) * std::clamp(get(1), 0.0f, 1.0f);
                    put(2, n.number[0] + (n.number[1] - n.number[0]) * w);
                    break;
                }
                case TcNodeType::Adsr: {
                    // f: value, time in the phase, value at release. i: 0 idle, 1 attack, 2 decay, 3 hold, 4 release.
                    const bool held = g.ports[p + 1u].slot >= 0;
                    const float a = get(2), d = get(3), hold = get(4), r = get(5);
                    bool done = false;
                    if (rises(s, 0, get(0))) { s.i[0] = 1; s.f[1] = 0.0f; }
                    if (rises(s, 1, get(1)) && s.i[0] != 0 && s.i[0] != 4) { s.i[0] = 4; s.f[1] = 0.0f; s.f[2] = s.f[0]; }
                    if (s.i[0] == 1) {
                        s.f[0] = a > kDt ? std::min(1.0f, s.f[1] / a) : 1.0f;
                        if (s.f[1] >= a) { s.i[0] = 2; s.f[1] = 0.0f; }
                    }
                    if (s.i[0] == 2) {
                        s.f[0] = d > kDt ? 1.0f + (hold - 1.0f) * std::min(1.0f, s.f[1] / d) : hold;
                        if (s.f[1] >= d) { s.i[0] = held ? 3 : 4; s.f[1] = 0.0f; s.f[2] = s.f[0]; }
                    }
                    if (s.i[0] == 3) s.f[0] = hold;
                    if (s.i[0] == 4) {
                        s.f[0] = r > kDt ? s.f[2] * std::max(0.0f, 1.0f - s.f[1] / r) : 0.0f;
                        if (s.f[1] >= r) { s.i[0] = 0; s.f[0] = 0.0f; done = true; }
                    }
                    s.f[1] += kDt;
                    put(6, s.f[0]);
                    put(7, done ? 1.0f : 0.0f);
                    busy = busy || s.i[0] == 1 || s.i[0] == 2 || s.i[0] == 4;
                    break;
                }
                case TcNodeType::FilterLinear: {
                    const float v = get(0);
                    if (s.fresh) s.f[0] = v;
                    s.f[0] = v > s.f[0] ? std::min(v, s.f[0] + get(2) * kDt) : std::max(v, s.f[0] - get(3) * kDt);
                    put(1, s.f[0]);
                    break;
                }
                case TcNodeType::FilterLp: {
                    const float v = get(0);
                    if (s.fresh) s.f[0] = v;
                    s.f[0] += (v - s.f[0]) * (1.0f - std::exp(-2.0f * kPi * std::max(0.0f, get(2)) * kDt));
                    put(1, s.f[0]);
                    break;
                }
                case TcNodeType::Delta:
                    for (int k = 0; k < std::min<int>(n.item_count, 4); ++k) {
                        const float v = port(in, g, item(k).port);
                        set(in, g, item(k).port + 1u, s.fresh ? 0.0f : v - s.f[k]);
                        s.f[k] = v;
                    }
                    break;
                case TcNodeType::Sequence: {
                    const float lo = get(2), hi = get(3), step = get(4);
                    if (s.fresh || rises(s, 1, get(1))) s.f[0] = lo;
                    else if (rises(s, 0, get(0))) s.f[0] = s.f[0] + step > hi + 1.0e-4f ? lo : s.f[0] + step;
                    put(5, s.f[0]);
                    break;
                }
                case TcNodeType::Physics:
                    put(0, in.distance);
                    put(1, std::sqrt(dot3(in.play.velocity, in.play.velocity)));
                    put(2, in.radial);
                    put(3, in.azimuth);
                    put(4, in.elevation);
                    break;
                case TcNodeType::CameraShake: shake = shake + Vec3{get(0), get(1), get(2)}; break;
                case TcNodeType::Orientation:
                    put(0, in.azimuth);
                    put(1, in.elevation);
                    put(2, 0.0f);
                    break;
                case TcNodeType::Sampler: {
                    const float outside_wave = get(0);
                    const int32_t wave = g.waves[n.wave] >= 0 ? g.waves[n.wave] : static_cast<int32_t>(outside_wave + 0.5f) - 1;
                    // Step by step: every shot plays one piece of the loop instead of the loop running by itself.
                    const bool stepped = n.mode == 2u && get(6) > 0.5f;
                    const bool step = rises(s, 2, get(9));
                    const bool begin = rises(s, 0, get(7));
                    if (begin) {
                        const int32_t v = g.ports[p + 1u].slot >= 0 ? static_cast<int32_t>(get(1))
                                          : wave == in.play.wave ? in.play.variation : -1;
                        Lane* l = start_lane(in, i, wave, v, get(3), get(2), n.mode, n.number[1] != 0.0f);
                        s.i[1] = 1;
                        s.i[2] = 1;
                        s.time = now;
                        if (l && stepped) one_piece(*l, 0);
                    } else if (stepped && step && s.i[1] != 0) {
                        next_piece(in, i, wave, get(2));
                    }
                    // One event for both starts a loop afresh
                    if (rises(s, 1, get(8)) && !(begin && n.mode == 3u)) {
                        s.i[1] = 0;
                        for (int k = 0; k < n.voice_count; ++k) {
                            Lane* l = in.lanes[static_cast<size_t>(n.voice + k)].get();
                            if (!l) continue;
                            if (n.mode == 2u) release_lane(*l);
                            else if (n.mode != 0u) l->fade_step = -1.0f / (0.02f * kRate);
                            else if (!begin) l->fade_step = -1.0f / (0.06f * kRate);
                            l->released = true;
                        }
                    }
                    const bool on = lanes_busy(in, i);
                    put(10, s.i[0] != 0 && !on ? 1.0f : 0.0f);
                    s.i[0] = on ? 1 : 0;
                    if (g.ports[p + 11u].slot >= 0) {
                        const Lane* l = n.voice_count == 0u ? nullptr
                            : in.lanes[static_cast<size_t>(n.voice + (in.next_lane[i] + n.voice_count - 1u) % n.voice_count)].get();
                        if (l) put(11, static_cast<float>(l->played / kRate));
                    }
                    break;
                }
                case TcNodeType::LoopPlayer: {
                    const int32_t wave = g.waves[n.wave] >= 0 ? g.waves[n.wave] : static_cast<int32_t>(get(0) + 0.5f) - 1;
                    if (rises(s, 0, get(1)) && wave >= 0 && !lib.waves[static_cast<size_t>(wave)].variations.empty()) {
                        const int count = static_cast<int>(lib.waves[static_cast<size_t>(wave)].variations.size());
                        s.i[0] = n.number[1] != 0.0f ? static_cast<int32_t>(rng() % static_cast<uint32_t>(count)) : 0;
                        s.running = true;
                        if (Lane* l = start_lane(in, i, wave, s.i[0], 0.0f, 0.0f, 0u, false)) l->fade = 0.0f, l->fade_step = 1.0f / (0.25f * kRate);
                    }
                    if (rises(s, 1, get(2))) {
                        s.running = false;
                        for (int k = 0; k < n.voice_count; ++k) {
                            if (Lane* l = in.lanes[static_cast<size_t>(n.voice + k)].get()) l->fade_step = -1.0f / (0.5f * kRate);
                        }
                    }
                    if (s.running && n.voice_count > 0u) {
                        // The next piece begins while the last one still sounds; both are cut to overlap.
                        const size_t cur = static_cast<size_t>(n.voice + (in.next_lane[i] + n.voice_count - 1u) % n.voice_count);
                        Lane* l = in.lanes[cur].get();
                        const float fade = std::max(0.02f, n.number[0]);
                        const TcSoundWave& w = lib.waves[static_cast<size_t>(wave)];
                        const TcSoundVariation& v = w.variations[static_cast<size_t>(s.i[0])];
                        float total = 0.0f;
                        for (int k = 0; k < v.segment_count; ++k) total += w.segments[v.segment + static_cast<uint32_t>(k)].seconds;
                        const int32_t ahead = (s.i[0] + 1) % static_cast<int32_t>(w.variations.size());
                        if (!l) {
                            s.i[0] = ahead;
                            start_lane(in, i, wave, s.i[0], 0.0f, 0.0f, 0u, false);
                        } else if (l->played / kRate > total - fade - kDt && l->fade_step >= 0.0f && n.voice_count > 1u) {
                            l->fade_step = -1.0f / (fade * kRate);
                            s.i[0] = ahead;
                            if (Lane* q = start_lane(in, i, wave, s.i[0], 0.0f, 0.0f, 0u, false)) q->fade = 0.0f, q->fade_step = 1.0f / (fade * kRate);
                        } else if (l->played / kRate > total - 2.0f * fade - 0.5f) {
                            store.Get(wave, static_cast<uint32_t>(ahead), true);
                        }
                    }
                    busy = busy || s.running;
                    break;
                }
                case TcNodeType::DialogSampler: {
                    // A line of speech is given to the patch when it starts.
                    const bool on = lanes_busy(in, i);
                    bool begun = false;
                    if (s.i[1] == 0 && in.play.wave >= 0 && !in.stopped) {
                        begun = start_lane(in, i, in.play.wave, in.play.variation, 0.0f, 0.0f, 0u, false) != nullptr;
                        s.i[1] = 1;
                    }
                    if (s.i[0] != 0 && !on) s.f[0] = 1.0f + n.number[0];
                    const bool done = s.f[0] >= 1.0f && s.i[1] == 1 && s.i[0] == 0 && !on && !begun;
                    put(3, begun ? 1.0f : 0.0f);
                    put(4, done && s.i[2] == 0 ? 1.0f : 0.0f);
                    if (done) s.i[2] = 1;
                    s.i[0] = on || begun ? 1 : 0;
                    break;
                }
                default: break;
            }
            s.fresh = false;
        }
        return busy;
    }

    // ---- Mixing thread: audio ----

    // Adds a lane's next samples to the voice. Returns false when the recording is over.
    // Adds `count` samples of a recording from position `ph` on, `step` recording samples per output sample.
    // Reads from one sample before to two after each place.
    static void add_resampled(const float* f, int have, double ph, double step, float a, float da, float* o, int count) {
        int k = 0;
        const int safe = static_cast<int>((have - 3.0 - ph) / step);        // up to here all four samples are there
        const __m256 count_up = _mm256_setr_ps(0, 1, 2, 3, 4, 5, 6, 7), eighth = _mm256_set1_ps(0.5f);
        const __m256 steps = _mm256_mul_ps(count_up, _mm256_set1_ps(static_cast<float>(step))), gains = _mm256_mul_ps(count_up, _mm256_set1_ps(da));
        for (; k + 8 <= count && k + 7 <= safe; k += 8) {
            const double p = ph + step * k;
            const int j = static_cast<int>(p);
            const __m256 at = _mm256_add_ps(_mm256_set1_ps(static_cast<float>(p - j)), steps);
            const __m256i i = _mm256_cvttps_epi32(at);
            const __m256 t = _mm256_sub_ps(at, _mm256_cvtepi32_ps(i));
            const __m256 xm = _mm256_i32gather_ps(f + j - 1, i, 4), x0 = _mm256_i32gather_ps(f + j, i, 4);
            const __m256 x1 = _mm256_i32gather_ps(f + j + 1, i, 4), x2 = _mm256_i32gather_ps(f + j + 2, i, 4);
            const __m256 d = _mm256_sub_ps(x1, x0);
            const __m256 c1 = _mm256_mul_ps(eighth, _mm256_sub_ps(x1, xm));
            const __m256 c3 = _mm256_sub_ps(_mm256_mul_ps(eighth, _mm256_sub_ps(x2, xm)), _mm256_mul_ps(_mm256_set1_ps(1.5f), d));
            const __m256 c2 = _mm256_sub_ps(_mm256_sub_ps(d, c1), c3);
            const __m256 v = _mm256_fmadd_ps(_mm256_fmadd_ps(_mm256_fmadd_ps(c3, t, c2), t, c1), t, x0);
            const __m256 g = _mm256_add_ps(_mm256_set1_ps(a + da * static_cast<float>(k)), gains);
            _mm256_storeu_ps(o + k, _mm256_fmadd_ps(v, g, _mm256_loadu_ps(o + k)));
        }
        for (; k < count; ++k) {
            const double p = ph + step * k;
            const int j = static_cast<int>(p);
            const float t = static_cast<float>(p - j);
            const float xm = f[j - 1], x0 = f[j], x1 = f[j + 1], x2 = f[j + 2 < have ? j + 2 : j + 1];
            const float c1 = 0.5f * (x1 - xm), c2 = xm - 2.5f * x0 + 2.0f * x1 - 0.5f * x2, c3 = 0.5f * (x2 - xm) + 1.5f * (x0 - x1);
            o[k] += (((c3 * t + c2) * t + c1) * t + x0) * (a + da * static_cast<float>(k));
        }
    }

    bool render_lane(Lane& l, Buffer& out, float gain, float pitch, bool audible) {
        if (l.waiting) {
            const int state = l.clip ? l.clip->state.load(std::memory_order_acquire) : 2;
            if (state == 2) return false;
            if (state == 0) {
                // Not loaded yet: the sound may start a little late, but not much.
                if (l.delay <= 0.0) l.waited += kBlock;
                l.delay = std::max(0.0, l.delay - kBlock);
                if (l.waited > kRate * (l.loop_mode != 0u ? 5.0f : 0.4f)) { ++stats.late; return false; }
                return true;
            }
            if (!open_next(l)) return false;
            if (l.offset > 0.0) l.dec.Skip(static_cast<uint32_t>(l.offset * l.rate));
            l.waiting = false;
            l.have = 4;
            l.phase = 4.0;
        }
        int at = 0;
        if (l.delay >= kBlock) { l.delay -= kBlock; return true; }
        at = static_cast<int>(l.delay);
        l.delay = 0.0;

        const double step = std::clamp(static_cast<double>(pitch), 0.02, 8.0) * l.rate / kRate;
        l.step = step;
        const float fade_step = l.fade_wait >= kBlock ? 0.0f : l.fade_step;
        l.fade_wait = std::max(0.0, l.fade_wait - kBlock);
        const float g0 = l.gain < 0.0f ? gain : l.gain;
        const float dg = (gain - g0) / static_cast<float>(kBlock);
        l.gain = gain;
        const int channels = l.channels;
        if (audible) out.open(channels);
        float g = g0 + dg * static_cast<float>(at);
        while (at < kBlock) {
            // Interpolation reaches two samples ahead.
            while (l.phase + 2.0 >= l.have) {
                const int keep = std::min(l.have, 4);
                const double base = l.have - keep;
                for (int c = 0; c < channels; ++c) {
                    for (int k = 0; k < keep; ++k) l.fifo[c][k] = l.fifo[c][l.have - keep + k];
                }
                l.phase -= base;
                float frame[TcStreamDecoder::kMaxChannels][TcStreamDecoder::kFrame];
                int n = l.dec.Next(frame);
                if (n == 0 && open_next(l)) n = l.dec.Next(frame);
                if (n == 0) return false;
                l.left -= n;
                for (int c = 0; c < channels; ++c) std::memcpy(l.fifo[c] + keep, frame[c], static_cast<size_t>(n) * sizeof(float));
                l.have = keep + n;
            }
            const int room = std::min(kBlock - at, static_cast<int>((l.have - 2.0 - l.phase) / step) + 1);
            const int count = std::max(1, room);
            if (audible) {
                for (int c = 0; c < channels; ++c) {
                    const float* f = l.fifo[c];
                    float* o = out.x[c] + at;
                    double ph = l.phase;
                    float a = g, fd = l.fade;
                    if (fade_step == 0.0f && !(step == 1.0 && ph == std::floor(ph))) {
                        add_resampled(f, l.have, ph, step, a * fd, dg * fd, o, count);
                    } else if (step == 1.0 && ph == std::floor(ph)) {
                        const float* q = f + static_cast<int>(ph);
                        for (int k = 0; k < count; ++k) {
                            o[k] += q[k] * a * fd;
                            a += dg;
                            fd = std::clamp(fd + fade_step, 0.0f, 1.0f);
                        }
                    } else {
                        for (int k = 0; k < count; ++k) {
                            const int j = static_cast<int>(ph);
                            const float t = static_cast<float>(ph - j);
                            const float xm = f[j - 1], x0 = f[j], x1 = f[j + 1], x2 = f[j + 2 < l.have ? j + 2 : j + 1];
                            const float c1 = 0.5f * (x1 - xm), c2 = xm - 2.5f * x0 + 2.0f * x1 - 0.5f * x2, c3 = 0.5f * (x2 - xm) + 1.5f * (x0 - x1);
                            o[k] += (((c3 * t + c2) * t + c1) * t + x0) * a * fd;
                            ph += step;
                            a += dg;
                            fd = std::clamp(fd + fade_step, 0.0f, 1.0f);
                        }
                    }
                }
            }
            l.phase += step * count;
            l.fade = std::clamp(l.fade + fade_step * static_cast<float>(count), 0.0f, 1.0f);
            l.played += count;
            g += dg * static_cast<float>(count);
            at += count;
            if (l.fade <= 0.0f && fade_step < 0.0f) return false;
        }
        return true;
    }

    void run_plugin(Instance& in, const TcSoundPlugin& pl, PluginState& st, Buffer& b) {
        const TcSoundGraph& g = in.patch->graph;
        const auto attr = [&](int i, float def) { return i < pl.port_count ? port(in, g, static_cast<size_t>(pl.port + i)) : def; };
        const auto filter = [&](const Biquad& c) {
            for (int k = 0; k < b.channels; ++k) st.z[k].run(c, b.x[k], kBlock);
        };
        switch (pl.id) {
            case code("Gai0"): {
                if (pl.role == TcPluginRole::PlayerGain) return;      // done while the recording was added
                const float to = attr(0, 1.0f), from = st.pos == 0u ? to : st.a;
                st.a = to;
                st.pos = 1u;
                const float d = (to - from) / static_cast<float>(kBlock);
                for (int k = 0; k < b.channels; ++k) {
                    float a = from;
                    for (int i = 0; i < kBlock; ++i, a += d) b.x[k][i] *= a;
                }
                return;
            }
            case code("HI20"): {
                const float hz = attr(0, 20.0f);
                if (hz > 15.0f) filter(Biquad::high_pass(hz, 0.7071f));
                return;
            }
            case code("LI20"): {
                const float hz = attr(0, 24000.0f);
                if (hz < 20000.0f) filter(Biquad::low_pass(hz, 0.7071f));
                return;
            }
            case code("PI20"): filter(Biquad::peak(attr(0, 1000.0f), attr(1, 1.0f), attr(2, 1.0f))); return;
            case code("HS20"): filter(Biquad::high_shelf(attr(0, 8000.0f), attr(1, 1.0f))); return;
            case code("LS20"): filter(Biquad::low_shelf(attr(0, 100.0f), attr(1, 1.0f))); return;
            case code("BI20"): filter(Biquad::band_pass(attr(0, 1000.0f), attr(1, 200.0f))); return;
            case code("DCl0"): {
                const float level = std::max(0.001f, attr(0, 1.0f));
                for (int k = 0; k < b.channels; ++k) {
                    for (int i = 0; i < kBlock; ++i) b.x[k][i] = std::clamp(b.x[k][i], -level, level);
                }
                return;
            }
            case code("Del0"): {
                constexpr uint32_t kLine = 65536u;
                if (st.line.empty()) st.line.assign(kLine, 0.0f);
                const uint32_t d = static_cast<uint32_t>(std::clamp(attr(0, 0.0f) * kRate, 0.0f, static_cast<float>(kLine - 1u)));
                const float back = std::clamp(attr(1, 0.0f), 0.0f, 0.95f);
                for (int i = 0; i < kBlock; ++i) {
                    const float y = st.line[(st.pos + kLine - d) % kLine];
                    st.line[st.pos] = b.x[0][i] + y * back;
                    b.x[0][i] = d == 0u ? b.x[0][i] : y;
                    st.pos = (st.pos + 1u) % kLine;
                }
                for (int k = 1; k < b.channels; ++k) std::memcpy(b.x[k], b.x[0], sizeof(b.x[0]));
                return;
            }
            case code("Li10"): {
                const float top = from_db(attr(0, 0.0f));
                const float fall = std::exp(-1.0f / (std::max(0.005f, attr(1, 0.2f)) * kRate));
                for (int i = 0; i < kBlock; ++i) {
                    float peak = 0.0f;
                    for (int k = 0; k < b.channels; ++k) peak = std::max(peak, std::fabs(b.x[k][i]));
                    st.a = std::max(peak, st.a * fall);
                    if (st.a > top) {
                        for (int k = 0; k < b.channels; ++k) b.x[k][i] *= top / st.a;
                    }
                }
                return;
            }
            case code("FSS0"): {
                // Moves all frequencies by a few hertz: a pair of all-pass chains gives the 90 degree shift.
                static constexpr float kA[4] = {0.6923878f, 0.9360654322959f, 0.9882295226860f, 0.9987488452737f};
                static constexpr float kB[4] = {0.4021921162426f, 0.8561710882420f, 0.9722909545651f, 0.9952884791278f};
                if (st.line.empty()) st.line.assign(40u, 0.0f);
                const float turn = attr(0, 0.0f) / kRate;
                for (int i = 0; i < kBlock; ++i) {
                    const auto chain = [&](const float* c, size_t base, float x) {
                        for (int k = 0; k < 4; ++k) {
                            float* z = &st.line[base + static_cast<size_t>(k) * 4u];     // x1 x2 y1 y2
                            const float y = c[k] * c[k] * (x + z[3]) - z[1];
                            z[1] = z[0]; z[0] = x;
                            z[3] = z[2]; z[2] = y;
                            x = y;
                        }
                        return x;
                    };
                    const float x = b.x[0][i];
                    const float re = chain(kA, 0u, x), im = st.line[36];
                    st.line[36] = chain(kB, 16u, x);
                    st.a += turn;
                    st.a -= std::floor(st.a);
                    b.x[0][i] = re * std::cos(2.0f * kPi * st.a) - im * std::sin(2.0f * kPi * st.a);
                }
                for (int k = 1; k < b.channels; ++k) std::memcpy(b.x[k], b.x[0], sizeof(b.x[0]));
                return;
            }
            default: return;
        }
    }

    void locate(Instance& in) const {
        if (in.play.at_ears) {
            in.distance = in.azimuth = in.elevation = in.radial = 0.0f;
            return;
        }
        const Vec3 d{in.play.pos.x - here.pos.x, in.play.pos.y - here.pos.y, in.play.pos.z - here.pos.z};
        const float len = std::sqrt(dot3(d, d));
        in.distance = len;
        if (len < 0.01f) { in.azimuth = in.elevation = in.radial = 0.0f; return; }
        const float x = dot3(d, right) / len, y = dot3(d, here.up) / len, z = dot3(d, here.forward) / len;
        in.azimuth = std::atan2(x, z) * 180.0f / kPi;
        in.elevation = std::asin(std::clamp(y, -1.0f, 1.0f)) * 180.0f / kPi;
        const Vec3 rel{in.play.velocity.x - here.velocity.x, in.play.velocity.y - here.velocity.y, in.play.velocity.z - here.velocity.z};
        in.radial = -dot3(rel, d) / len;         // towards the listener is positive
    }

    // Level of every output before the loudness window.
    void level_outputs(Instance& in) {
        const TcSoundGraph& g = in.patch->graph;
        const float group_db = in.patch->group >= 0 ? groups[static_cast<size_t>(in.patch->group)].total_db : 0.0f;
        in.loudest = kSilence;
        for (OutputState& o : in.outs) {
            const TcSoundNode& n = g.nodes[static_cast<size_t>(o.node)];
            const float d = std::max(0.0f, in.distance - n.number[0]);
            const float fall = in.play.at_ears ? 0.0f : fall_off(g, n, in.distance);
            const float block = in.occlusion * clamp01(n.number[3]);
            o.hdr = n.number[5] != 0.0f;
            o.bypass_headroom = port(in, g, n.port) > 0.5f;
            o.level = (o.hdr ? in.loudness : 0.0f) + n.number[4] + fall + in.play.gain_db + group_db - 5.0f * block;
            // Air takes the high frequencies first, walls take more of them. TC only says which sounds this happens to;
            // how much is ours: a shot behind one wall keeps its crack, one two rooms away does not.
            const float air = 20000.0f / (1.0f + (in.play.at_ears ? 0.0f : d) * clamp01(n.number[1]) / 45.0f);
            o.cutoff = air * std::pow(0.15f, block);
            const float effective = o.hdr ? o.level + to_db(std::max(o.env, 0.00001f)) : kSilence;
            in.loudest = std::max(in.loudest, effective);
        }
    }

    // One sound at a place around the head, for headphones. `side` is -1 (left) .. 1 (right), `back` 0 .. 1.
    static void between_ears(EarState& e, const float* x, float from, float to, float side, float back, float* out_l, float* out_r) {
        const float s = std::fabs(side);
        const float late = 0.0875f / 343.0f * (std::asin(std::min(1.0f, s)) + s) * kRate;
        const int far_ear = side > 0.0f ? 0 : 1;
        float delay[2], gain[2], dull[2];
        for (int k = 0; k < 2; ++k) {
            const bool away = k == far_ear;
            delay[k] = away ? late : 0.0f;
            gain[k] = 0.7071f * (away ? 1.0f - 0.28f * s : 1.0f + 0.25f * s);
            dull[k] = std::min(0.95f, (away ? 0.82f * s : 0.0f) + 0.35f * back);
        }
        if (!e.set) {
            for (int k = 0; k < 2; ++k) { e.delay[k] = delay[k]; e.gain[k] = gain[k]; e.dull[k] = dull[k]; }
            e.set = true;
        }
        constexpr float kInv = 1.0f / static_cast<float>(kBlock);
        constexpr float kSoft = 0.18f;      // one pole at about 1.5 kHz
        float* out[2] = {out_l, out_r};
        for (int i = 0; i < kBlock; ++i) {
            const float t = static_cast<float>(i) * kInv;
            e.line[e.pos & 63u] = x[i] * (from + (to - from) * t);
            for (int k = 0; k < 2; ++k) {
                const float d = e.delay[k] + (delay[k] - e.delay[k]) * t;
                const uint32_t whole = static_cast<uint32_t>(d);
                const float part = d - static_cast<float>(whole);
                const float v = e.line[(e.pos - whole) & 63u] * (1.0f - part) + e.line[(e.pos - whole - 1u) & 63u] * part;
                e.z[k] += (v - e.z[k]) * kSoft;
                const float a = e.dull[k] + (dull[k] - e.dull[k]) * t;
                out[k][i] += (v + (e.z[k] - v) * a) * (e.gain[k] + (gain[k] - e.gain[k]) * t);
            }
            ++e.pos;
        }
        for (int k = 0; k < 2; ++k) { e.delay[k] = delay[k]; e.gain[k] = gain[k]; e.dull[k] = dull[k]; }
    }

    // How a direction is shared out between speakers at 45 and 135 degrees: front left, front right, rear left, rear
    // right. `point` 0 is a sound all around the listener, 1 one at a single place.
    static void four_speakers(float angle, float point, float (&g)[4]) {
        float t = angle / (kPi * 0.5f) + 0.5f;                      // 0 front left, 1 front right, 2 rear right, 3 rear left
        t -= 4.0f * std::floor(t * 0.25f);
        const int k = std::min(3, static_cast<int>(t));
        const float f = (t - static_cast<float>(k)) * kPi * 0.5f;
        float ring[4]{};
        ring[k] = std::cos(f);
        ring[(k + 1) & 3] = std::sin(f);
        float sum = 0.0f;
        for (float& r : ring) { r = 0.5f + (r - 0.5f) * point; sum += r * r; }
        const float even = 1.0f / std::sqrt(std::max(0.01f, sum));
        g[0] = ring[0] * even;
        g[1] = ring[1] * even;
        g[2] = ring[3] * even;
        g[3] = ring[2] * even;
    }

    void mix_output(Instance& in, OutputState& o, Buffer& given, uint8_t bus) {
        const TcSoundGraph& g = in.patch->graph;
        const TcSoundNode& n = g.nodes[static_cast<size_t>(o.node)];
        Buffer* source = &given;
        if (in.play.bass_db != 0.0f) {
            const Biquad shelf_eq = Biquad::low_shelf(200.0f, from_db(in.play.bass_db));
            louder_bass.channels = given.channels;
            for (int c = 0; c < given.channels; ++c) {
                std::memcpy(louder_bass.x[c], given.x[c], sizeof(given.x[c]));
                o.bass[c].run(shelf_eq, louder_bass.x[c], kBlock);
            }
            source = &louder_bass;
        }
        const Buffer& b = *source;
        __m256 most = _mm256_setzero_ps();
        const __m256 no_sign = _mm256_castsi256_ps(_mm256_set1_epi32(0x7FFFFFFF));
        for (int c = 0; c < b.channels; ++c) {
            for (int i = 0; i < kBlock; i += 8) most = _mm256_max_ps(most, _mm256_and_ps(_mm256_loadu_ps(b.x[c] + i), no_sign));
        }
        alignas(32) float eight[8];
        _mm256_store_ps(eight, most);
        const float peak = *std::max_element(eight, eight + 8);
        o.env = std::max(peak, o.mixed ? o.env : o.env * 0.8f);
        o.mixed = true;

        const float window = o.hdr ? lib.hdr.top_min : 0.0f;    // apply_window() does the rest for all of them
        const float room = o.bypass_headroom || !o.hdr ? 0.0f : lib.hdr.headroom;
        float amp = from_db(o.level - window - room) * in.gain;
        const TcSoundBus to = static_cast<TcSoundBus>(bus);
        if (to == TcSoundBus::Music || to == TcSoundBus::LoadingMusic) amp *= music;
        if (to == TcSoundBus::LoadingMusic) amp *= bus_loading;
        if (to == TcSoundBus::Dialog) amp *= speech * bus_dialog;
        const float before = o.started ? o.gain : amp;
        o.gain = amp;
        const bool first = !o.started;
        o.started = true;
        if (peak <= 0.0f || in.hushed) return;

        const int front = to == TcSoundBus::Main ? kMain : to == TcSoundBus::Alt ? kAlt : to == TcSoundBus::Lfe ? kBass
            : to == TcSoundBus::Music ? kTune : kAside;
        const auto at = [&](int which, int side) { return o.hdr ? windowed[which][side] + kAhead : bank[which][side]; };
        const int rear = front == kMain ? kMainRear : front == kAlt ? kAltRear : front;
        float* const speaker[4] = {at(front, 0), at(front, 1), at(rear, 0), at(rear, 1)};
        float* echo_l = at(kEcho, 0);
        float* echo_r = at(kEcho, 1);
        const float send = n.type == TcNodeType::Direct ? 0.0f : from_db(n.number[6]);
        const float az = in.azimuth * kPi / 180.0f;
        const float near = n.type == TcNodeType::Cone ? std::max(0.05f, n.number[8]) : 1.0f;
        const float width = in.play.at_ears ? 0.0f : clamp01(in.distance / near) * std::cos(in.elevation * kPi / 180.0f);
        const bool around = headphones && b.channels == 1 && n.type != TcNodeType::Direct && width > 0.01f;
        if (around) {
            if (!o.ears) o.ears = std::make_unique<EarState>();
            between_ears(*o.ears, b.x[0], before, amp, std::sin(az) * width, clamp01(-std::cos(az)) * width, speaker[0], speaker[1]);
        }
        for (int c = 0; c < b.channels; ++c) {
            float share[4]{};
            if (to == TcSoundBus::Lfe) {
                share[0] = 1.0f / static_cast<float>(b.channels);       // one channel, shared out at the end
            } else if (n.type == TcNodeType::Direct) {
                // Speaker channels: left, right, rear left, rear right (or with centre and bass in between).
                const float side = (c & 1) ? 1.0f : 0.0f, k = c >= 2 ? kHalfPower : 1.0f;
                if (b.channels == 1) share[0] = share[1] = kHalfPower;
                else if (b.channels == 6 && (c == 2 || c == 3)) share[0] = share[1] = 0.5f;
                else { share[0] = (1.0f - side) * k; share[1] = side * k; }
            } else if (b.channels == 1) {
                // Even a source at the very side is heard a little from the other speakers.
                if (in.play.at_ears) share[0] = share[1] = kHalfPower;
                else four_speakers(az, width * 0.9f, share);
            } else {
                // The channels of a wide recording stand side by side; one that is right here is all around.
                const float spread = n.type == TcNodeType::Flat ? n.number[7] : in.play.at_ears ? 75.0f : 180.0f - 140.0f * width;
                const float place = c == 0 ? -0.5f : c == 1 ? 0.5f : c == 2 ? -1.5f : 1.5f;
                four_speakers(az * width + place * spread * kPi / 180.0f, 1.0f, share);
                if (n.type == TcNodeType::Cone) for (float& s : share) s *= 0.8409f;
            }
            const float l = std::sqrt(share[0] * share[0] + share[2] * share[2]), r = std::sqrt(share[1] * share[1] + share[3] * share[3]);
            constexpr float kInv = 1.0f / static_cast<float>(kBlock);
            const float* x = b.x[c];
            for (int s = 0; s < 4; ++s) {
                const float from = before * (first ? share[s] : o.pan[c][s]), step = (amp * share[s] - from) * kInv;
                o.pan[c][s] = share[s];
                if (around || (from < 1.0e-5f && amp * share[s] < 1.0e-5f)) continue;
                float* y = speaker[s];
                for (int i = 0; i < kBlock; ++i) y[i] += x[i] * (from + step * static_cast<float>(i));
            }
            if (send > 0.0005f) {
                const float wl = (0.4f + 0.6f * l) * send, wr = (0.4f + 0.6f * r) * send, da = (amp - before) * kInv;
                for (int i = 0; i < kBlock; ++i) {
                    const float v = x[i] * (before + da * static_cast<float>(i));
                    echo_l[i] += v * wl;
                    echo_r[i] += v * wr;
                }
            }
        }
    }

    // Renders one instance into the buses. Returns whether any recording is still in play.
    bool render_instance(Instance& in, bool audible) {
        const TcSoundGraph& g = in.patch->graph;
        if (voices.size() < g.voices.size()) voices.resize(g.voices.size());
        for (size_t v = 0; v < g.voices.size(); ++v) voices[v].reset();
        const float group_pitch = in.patch->group >= 0 ? groups[static_cast<size_t>(in.patch->group)].total_pitch : 1.0f;
        const float doppler = in.patch->doppler > 0.0f && !in.play.at_ears
            ? std::clamp(1.0f + in.radial * in.patch->doppler * lib.doppler / lib.sound_speed, 0.5f, 2.0f) : 1.0f;
        bool playing = false;
        for (size_t i = 0; i < g.nodes.size(); ++i) {
            const TcSoundNode& n = g.nodes[i];
            if (n.voice_count == 0u || (n.type != TcNodeType::Sampler && n.type != TcNodeType::LoopPlayer && n.type != TcNodeType::DialogSampler)) continue;
            float amp = 1.0f, pitch = in.patch->pitch * in.play.pitch * group_pitch * doppler;
            if (n.type == TcNodeType::Sampler) {
                amp = port(in, g, static_cast<size_t>(n.port + 5));
                pitch *= port(in, g, static_cast<size_t>(n.port + 4)) * (n.number[0] != 0.0f ? n.number[0] : 1.0f);
            } else if (n.type == TcNodeType::LoopPlayer) {
                amp = port(in, g, static_cast<size_t>(n.port + 3));
            } else {
                pitch *= port(in, g, n.port);
                amp = port(in, g, static_cast<size_t>(n.port + 1));
            }
            for (int k = 0; k < n.voice_count; ++k) {
                const size_t at = static_cast<size_t>(n.voice + k);
                std::unique_ptr<Lane>& l = in.lanes[at];
                if (!l) continue;
                Buffer& b = voices[g.lanes[at]];
                const float a = std::max(0.0f, amp);
                if (!render_lane(*l, b, a, pitch, audible)) l.reset();
                else playing = true;
            }
        }
        if (!audible) return playing;

        // Voices in the order of their stage, so that a send reaches a voice before it is worked on.
        static thread_local std::vector<std::pair<int32_t, uint16_t>> order;
        order.clear();
        for (size_t v = 0; v < g.voices.size(); ++v) {
            if (g.voices[v].stage >= 0) order.emplace_back(g.voices[v].stage, static_cast<uint16_t>(v));
        }
        std::stable_sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        for (const auto& [stage, v] : order) {
            Buffer& b = voices[v];
            const TcSoundVoice& voice = g.voices[v];
            for (int k = 0; k < voice.plugin_count; ++k) {
                const size_t pi = static_cast<size_t>(voice.plugin + k);
                const TcSoundPlugin& pl = g.plugins[pi];
                PluginState& st = in.plugins[pi];
                if (pl.id == code("Del0") && b.channels == 0 && !st.line.empty() && playing) b.open(1);
                if (b.channels == 0) continue;
                if (pl.id == code("Sen0")) {
                    if (pl.target >= 0) {
                        Buffer& to = voices[static_cast<size_t>(pl.target)];
                        const int from = b.channels;
                        const int width = std::max(from, to.channels);
                        const int had = to.channels;
                        to.open(width);
                        // Mono parts of a wider voice go to all its channels.
                        if (had == 1 && width > 1) for (int c = 1; c < width; ++c) std::memcpy(to.x[c], to.x[0], sizeof(to.x[0]));
                        for (int c = 0; c < width; ++c) {
                            const float* x = b.x[from == 1 ? 0 : std::min(c, from - 1)];
                            for (int i = 0; i < kBlock; ++i) to.x[c][i] += x[i];
                        }
                    } else if (pl.role == TcPluginRole::MainSend && pl.node >= 0) {
                        for (OutputState& o : in.outs) {
                            if (o.node == pl.node) mix_output(in, o, b, pl.bus);
                        }
                    }
                } else if (pl.id == code("LPB0")) {
                    for (const OutputState& o : in.outs) {
                        if (o.node != pl.node || o.cutoff >= 18000.0f) continue;
                        const Biquad c = Biquad::low_pass(o.cutoff, 0.6f);
                        for (int q = 0; q < b.channels; ++q) st.z[q].run(c, b.x[q], kBlock);
                    }
                } else if (pl.id == code("Rou0")) {
                    if (pl.target < 0) continue;
                    Buffer& to = voices[static_cast<size_t>(pl.target)];
                    const float a = pl.port_count > 0u ? port(in, g, pl.port) : 1.0f;
                    to.open(b.channels);
                    for (int c = 0; c < b.channels; ++c) {
                        for (int i = 0; i < kBlock; ++i) to.x[c][i] += b.x[c][i] * a;
                    }
                } else {
                    run_plugin(in, pl, st, b);
                }
            }
        }
        return playing;
    }

    // ---- Voice limits ----

    bool admit(Instance& in) {
        locate(in);
        const TcSoundScope* s = in.scope >= 0 ? &lib.scopes[static_cast<size_t>(in.scope)] : nullptr;
        if (!s) return true;
        const auto same = [&](const Instance& o) { return &o != &in && !o.dead && o.scope == in.scope && o.gain_step == 0.0f && o.quiet < 0.2f; };
        const auto drop = [&](Instance& o) { o.gain_step = -1.0f / 6.0f; };
        if (s->kind == TcSoundScope::Duplicate) {
            for (const Spawn& q : spawns) {
                const Vec3 d{q.pos.x - in.play.pos.x, q.pos.y - in.play.pos.y, q.pos.z - in.play.pos.z};
                if (q.scope == in.scope && now - q.time < s->seconds && (s->group_types || q.asset == in.play.asset) &&
                    dot3(d, d) < s->distance * s->distance) return false;
            }
        }
        if (s->count > 0 && s->kind != TcSoundScope::None) {
            // What is only ringing out has to make way for something new that is not much farther away.
            const auto weight = [&](const Instance& o) {
                return o.patch->looping ? o.distance : o.distance * 1.1f + std::min(25.0f, 5.0f * static_cast<float>(now - o.touched));
            };
            Instance* worst = nullptr;
            int count = 0;
            for (const auto& o : live) {
                if (!same(*o)) continue;
                ++count;
                if (!worst || (s->kind == TcSoundScope::MaxInstances ? o->age > worst->age : weight(*o) > weight(*worst))) worst = o.get();
            }
            if (count >= s->count && worst) {
                if (s->kind == TcSoundScope::MaxInstances ? s->keep_oldest != 0u : weight(*worst) <= in.distance) return false;
                drop(*worst);
            }
        }
        if (s->kind == TcSoundScope::Duplicate) spawns.push_back({in.scope, in.play.asset, now, in.play.pos});
        return true;
    }

    void forget(uint32_t handle) {
        const auto it = alive.find(handle);
        if (it == alive.end()) return;
        if (it->second.tag != 0u) {
            const auto t = tagged.find(it->second.tag);
            if (t != tagged.end() && --t->second <= 0) tagged.erase(t);
        }
        alive.erase(it);
    }

    Instance* find(uint32_t handle) {
        for (const auto& i : live) {
            if (i->handle == handle) return i.get();
        }
        return nullptr;
    }

    void stop(Instance& in) {
        if (in.stopped) return;
        in.stopped = true;
        if (in.patch->stop_event) in.events.push_back(in.patch->stop_event);
        else in.gain_step = -0.05f;
    }

    void take_commands() {
        std::vector<Command> list;
        std::vector<std::pair<int32_t, bool>> mixer_sw, state_sw;
        std::vector<std::pair<int32_t, std::pair<uint32_t, float>>> mixer_in;
        std::vector<TcRoomSend> want;
        {
            std::lock_guard<std::mutex> lock(mutex);
            list.swap(queue);
            mixer_sw.swap(mixer_switch);
            state_sw.swap(state_switch);
            mixer_in.swap(mixer_input);
            outside.insert(outside.end(), outside_new.begin(), outside_new.end());
            outside_new.clear();
            here = ears;
            want = rooms;
        }
        right = cross3(here.up, here.forward);
        const float len = std::sqrt(dot3(right, right));
        right = len > 1.0e-5f ? Vec3{right.x / len, right.y / len, right.z / len} : Vec3{1, 0, 0};
        for (const auto& [m, on] : mixer_sw) {
            if (m >= 0 && static_cast<size_t>(m) < mixers.size()) mixers[static_cast<size_t>(m)].users += on ? 1 : -1;
        }
        for (const auto& [m, v] : mixer_in) {
            if (m < 0 || static_cast<size_t>(m) >= mixers.size()) continue;
            auto& inputs = mixers[static_cast<size_t>(m)].inputs;
            bool have = false;
            for (auto& i : inputs) if (i.first == v.first) { i.second = v.second; have = true; }
            if (!have) inputs.push_back(v);
        }
        for (const auto& [s, on] : state_sw) switch_state(s, on);
        for (Command& c : list) {
            if (c.kind == Command::Add) {
                Instance& in = *c.instance;
                in.touched = now;
                if (admit(in)) {
                    if (in.patch->mixer >= 0) ++mixers[static_cast<size_t>(in.patch->mixer)].users;
                    live.push_back(std::move(c.instance));
                } else {
                    ++stats.dropped;
                    std::lock_guard<std::mutex> lock(mutex);
                    forget(in.handle);
                }
                continue;
            }
            if (c.kind == Command::KillAll) { for (const auto& i : live) i->gain_step = -0.25f; continue; }
            if (c.kind == Command::StopTag) { for (const auto& i : live) if (i->play.tag == c.name) stop(*i); continue; }
            Instance* in = find(c.handle);
            if (!in) continue;
            switch (c.kind) {
                case Command::Event:
                    // A gun that was silent has to find room again.
                    if (in->play.keep && in->quiet >= 0.2f) {
                        if (!admit(*in)) { ++stats.dropped; break; }
                        in->quiet = 0.0f;
                    }
                    in->touched = now;
                    if (c.value > 0.0f) in->later.emplace_back(c.value, c.name);
                    else in->events.push_back(c.name);
                    break;
                case Command::Param:
                    for (const TcSoundInput& i : in->patch->graph.inputs) {
                        if (i.kind == 0u && i.name == c.name && i.slot >= 0) in->slots[static_cast<size_t>(i.slot)] = c.value;
                    }
                    break;
                case Command::Place: in->play.pos = c.pos; in->play.velocity = c.velocity; break;
                case Command::Gain: in->play.gain_db = c.value; break;
                case Command::Pitch: in->play.pitch = c.value; break;
                case Command::Occlusion: in->play.occlusion = c.value; break;
                case Command::Stop: stop(*in); break;
                case Command::Finish: in->stopped = true; break;
                case Command::Kill: in->gain_step = -std::max(0.01f, kDt / std::max(kDt, c.value)); break;
                default: break;
            }
        }
        choose_rooms(want);
    }

    void switch_state(int32_t s, bool on) {
        if (s < 0 || static_cast<size_t>(s) >= states.size()) return;
        StateRun& r = states[static_cast<size_t>(s)];
        const TcSoundState& d = lib.states[static_cast<size_t>(s)];
        if (on && d.duration > 0.0f) r.left = d.duration;
        if (r.active == on) return;
        r.active = on;
        if (d.mixer >= 0) mixers[static_cast<size_t>(d.mixer)].users += on ? 1 : -1;
        if (d.bypass_sound < 0) return;
        if (on) {
            TcPlay p;
            p.asset = d.bypass_sound;
            p.at_ears = true;
            if (auto in = build(p)) {
                std::lock_guard<std::mutex> lock(mutex);
                in->handle = r.sound = ++next_handle;
                alive[in->handle] = {0u, p.asset};
                live.push_back(std::move(in));
            }
        } else if (Instance* in = find(r.sound)) {
            stop(*in);
        }
    }

    // TC plays the two strongest rooms.
    void choose_rooms(const std::vector<TcRoomSend>& want) {
        std::unordered_map<int32_t, float> best;
        for (const TcRoomSend& w : want) {
            if (w.room < 0 || w.volume <= 0.001f) continue;
            float& b = best[w.room];
            b = std::max(b, clamp01(w.volume) * from_db(w.gain_db));
        }
        float target[2] = {0.0f, 0.0f};
        for (int i = 0; i < 2; ++i) {
            const auto it = best.find(reverb_room[i]);
            if (it == best.end()) continue;
            target[i] = it->second;
            best.erase(it);
        }
        for (const auto& [room, gain] : best) {
            for (int i = 0; i < 2; ++i) {
                if (target[i] > 0.0f || reverb_gain[i] > 0.0005f) continue;
                std::vector<uint8_t> data;
                {
                    std::lock_guard<std::mutex> lock(mutex);
                    const auto d = room_data.find(room);
                    if (d == room_data.end()) break;
                    data = d->second;
                }
                if (reverb[i].Load(data)) { reverb_room[i] = room; target[i] = gain; }
                break;
            }
        }
        for (int i = 0; i < 2; ++i) reverb_gain[i] += (target[i] - reverb_gain[i]) * 0.06f;
    }

    void run_groups() {
        for (size_t i = 0; i < groups.size(); ++i) {
            float db = 0.0f, pitch = 1.0f, attack = 0.1f, release = 0.3f;
            for (size_t m = 0; m < mixers.size(); ++m) {
                for (const TcMixPreset::Group& p : lib.mixers[m].preset.groups) {
                    if (p.group != static_cast<int32_t>(i)) continue;
                    release = std::max(release, p.release);
                    if (mixers[m].users <= 0) continue;
                    db += p.mute ? -120.0f : p.gain_db;
                    pitch *= p.pitch > 0.0f ? p.pitch : 1.0f;
                    attack = p.attack;
                }
            }
            GroupRun& g = groups[i];
            const float time = db < g.gain_db ? attack : release;
            const float k = 1.0f - std::exp(-kDt * 3.0f / std::max(0.005f, time));
            // Fading in decibels would make a deep cut take effect too late: blend the amplitude.
            const float a = from_db(g.gain_db), t = from_db(db);
            g.gain_db = std::max(-120.0f, to_db(a + (t - a) * k));
            if (std::fabs(g.gain_db - db) < 0.01f) g.gain_db = db;
            g.pitch += (pitch - g.pitch) * k;
        }
        for (GroupRun& g : groups) {
            g.total_db = g.gain_db;
            g.total_pitch = g.pitch;
            int guard = 0;
            for (int32_t p = g.parent; p >= 0 && guard < 12; p = groups[static_cast<size_t>(p)].parent, ++guard) {
                g.total_db += groups[static_cast<size_t>(p)].gain_db;
                g.total_pitch *= groups[static_cast<size_t>(p)].pitch;
            }
        }
    }

    void run_window() {
        double sum = 0.0;
        float most = 30.0f;
        loudest_asset = -1;
        for (const auto& i : live) {
            if (i->loudest <= 30.0f || i->asleep) continue;
            sum += std::pow(10.0, static_cast<double>(i->loudest) * 0.1);
            if (i->loudest > most) { most = i->loudest; loudest_asset = i->play.asset; }
        }
        for (auto& [level, left] : outside) {
            sum += std::pow(10.0, static_cast<double>(level) * 0.1);
            left -= kDt;
        }
        outside.erase(std::remove_if(outside.begin(), outside.end(), [](const auto& o) { return o.second <= 0.0f; }), outside.end());
        const TcHdrSetting& h = lib.hdr;
        float want = sum > 1.0 ? static_cast<float>(10.0 * std::log10(sum)) : 0.0f;
        // Many loud sounds together only raise the window by a part of their sum.
        if (want > h.max_energy) want = h.max_energy + (want - h.max_energy) * h.compress;
        want = std::max(h.top_min, want);
        const float over = clamp01((window_top - h.top_min) / std::max(1.0f, h.max_energy - h.top_min));
        window_charge = over > window_charge ? std::min(over, window_charge + kDt * h.discharge * 0.5f) : std::max(over, window_charge - kDt / std::max(0.1f, h.discharge));
        if (want > window_top) {
            // Short peaks may overshoot a little instead of pushing everything else down.
            const float k = 1.0f - std::exp(-kDt * 3.0f / std::max(0.005f, h.attack));
            window_top += (want - window_top) * k;
            window_top = std::max(window_top, want - h.overshoot);
        } else {
            const float quick = curve_at(h.release_curve.data(), h.release_curve.size(), window_charge);
            const float time = h.release_max + (h.release_min - h.release_max) * clamp01(quick);
            window_top += (want - window_top) * (1.0f - std::exp(-kDt / std::max(0.005f, time)));
        }
        window_seen.store(window_top);
    }

    // Turns everything that takes part in the window down by the same amount: down at once, up slowly.
    void apply_window() {
        const float to = from_db(lib.hdr.top_min - window_top);
        const int ramp = to < window_gain ? kAhead : kBlock;
        for (int bus = 0; bus < kBanks; ++bus) {
            for (int c = 0; c < 2; ++c) {
                float* x = windowed[bus][c];
                float* y = bank[bus][c];
                const float step = (to - window_gain) / static_cast<float>(ramp);
                for (int i = 0; i < ramp; ++i) y[i] += x[i] * (window_gain + step * static_cast<float>(i));
                for (int i = ramp; i < kBlock; ++i) y[i] += x[i] * to;
                std::memcpy(x, x + kBlock, kAhead * sizeof(float));
                std::fill(x + kAhead, x + kAhead + kBlock, 0.0f);
            }
        }
        window_gain = to;
    }

    void run_states() {
        float hz = 24000.0f;
        for (size_t i = 0; i < states.size(); ++i) {
            StateRun& r = states[i];
            const TcSoundState& d = lib.states[i];
            if (r.active && d.duration > 0.0f) {
                r.left -= kDt;
                if (r.left <= 0.0f) switch_state(static_cast<int32_t>(i), false);
            }
            const float time = r.active ? d.fade_in : d.fade_out;
            const float step = time > kDt ? kDt / time : 1.0f;
            r.amount = r.active ? std::min(1.0f, r.amount + step) : std::max(0.0f, r.amount - step);
            if (r.amount > 0.0f && d.cutoff < 23000.0f) {
                hz = std::min(hz, std::exp(std::log(24000.0f) + (std::log(std::max(20.0f, d.cutoff)) - std::log(24000.0f)) * r.amount));
            }
            if (r.sound && d.fade_sound) {
                if (Instance* in = find(r.sound)) in->play.gain_db = std::max(-80.0f, to_db(r.amount));
            }
        }
        muffle_hz = hz;
    }

    void block(float* out) {
        const auto t0 = std::chrono::steady_clock::now();
        now += kDt;
        take_commands();
        for (size_t m = 0; m < mixers.size(); ++m) run_mixer(m);
        {
            std::lock_guard<std::mutex> lock(mutex);
            for (size_t m = 0; m < mixers.size(); ++m) {
                if (!mixers[m].always) continue;
                for (const TcSoundInput& o : lib.mixers[m].graph.inputs) {
                    if (o.kind == 3u) mixer_out[(static_cast<uint64_t>(m) << 32) | o.name] = mixer_value(static_cast<int32_t>(m), o.name);
                }
            }
        }
        run_groups();
        run_states();
        std::fill(&bank[0][0][0], &bank[0][0][0] + kBanks * 2 * kBlock, 0.0f);

        int streams = 0;
        shake = {};
        for (const auto& i : live) {
            Instance& in = *i;
            if (in.delay > 0.0f) { in.delay -= kDt; continue; }
            if (in.rests && in.quiet > 0.25f && !in.stopped && in.events.empty() && in.later.empty()) {
                // A gun that is not firing, a soldier who stands still.
                in.age += kDt;
                in.loudest = kSilence;
                in.asleep = true;
                continue;
            }
            locate(in);
            in.occlusion += (in.play.occlusion - in.occlusion) * (in.age == 0.0 ? 1.0f : 0.12f);
            const bool busy = evaluate(in);
            level_outputs(in);
            bool lanes = false;
            for (const auto& l : in.lanes) lanes = lanes || l != nullptr;
            const bool holds = in.patch->looping != 0u || in.play.keep;
            in.quiet = busy || lanes ? 0.0f : in.quiet + kDt;
            if (in.quiet > 0.3f && (in.stopped || !holds)) in.dead = true;
            // A stopped sound whose recordings loop on without being heard is over too.
            if (in.stopped && in.age > 1.0) {
                bool heard = false;
                for (const OutputState& o : in.outs) heard = heard || o.level > (o.hdr ? 20.0f : -60.0f);
                if (!heard) in.gain_step = std::min(in.gain_step, -0.02f);
            }
            in.age += kDt;
        }
        for (const auto& i : live) {
            Instance& in = *i;
            if (in.delay > 0.0f || in.dead || (in.rests && in.asleep && in.quiet > 0.25f)) continue;
            bool heard = false;
            for (const OutputState& o : in.outs) {
                heard = heard || (o.hdr ? o.level > window_top - lib.hdr.size - 6.0f : o.level > -70.0f);
            }
            in.asleep = !heard;
            for (OutputState& o : in.outs) o.mixed = false;
            render_instance(in, heard);
            // An output nothing comes out of must not hold the window up.
            for (OutputState& o : in.outs) if (!o.mixed) o.env *= 0.8f;
            in.loudest = kSilence;
            for (const OutputState& o : in.outs) {
                if (o.hdr) in.loudest = std::max(in.loudest, o.level + to_db(std::max(o.env, 0.00001f)));
            }
            for (const auto& l : in.lanes) streams += l != nullptr;
            if (in.gain_step != 0.0f) {
                in.gain += in.gain_step;
                if (in.gain <= 0.0f) in.dead = true;
            }
        }
        shake_seen[0] = shake.x;
        shake_seen[1] = shake.y;
        shake_seen[2] = shake.z;
        run_window();
        apply_window();
        for (auto& i : live) {
            if (!i->dead) continue;
            if (i->patch->mixer >= 0) --mixers[static_cast<size_t>(i->patch->mixer)].users;
            std::lock_guard<std::mutex> lock(mutex);
            forget(i->handle);
        }
        live.erase(std::remove_if(live.begin(), live.end(), [](const auto& i) { return i->dead; }), live.end());
        spawns.erase(std::remove_if(spawns.begin(), spawns.end(), [&](const Spawn& s) { return now - s.time > 4.0; }), spawns.end());

        finish(out);
        const float used = std::chrono::duration<float>(std::chrono::steady_clock::now() - t0).count();
        cpu += (used / kDt - cpu) * 0.02f;
        std::lock_guard<std::mutex> lock(mutex);
        stats.instances = static_cast<int>(live.size());
        stats.streams = streams;
        stats.window_top = window_top;
        stats.loudest = loudest_asset;
        stats.cpu = cpu;
        stats.lowpass = muffle_hz;
    }

    uint64_t bent_total = 0, sample_total = 0;

    // What TC's master mix does with the sum: rooms and muffled hearing, then three ways side by side - the sound as it
    // is, compressed, and distorted. The first keeps the punch of a shot, the second its body, the third its bite. Bass,
    // speech, interface and music go past them. At the end the four speakers and the rest are folded into two.
    void finish(float* out) {
        const TcMasterSetting none{};
        const TcMasterSetting& m = lib.masters.empty() ? none : lib.masters[static_cast<size_t>(std::clamp(master, 0, static_cast<int>(lib.masters.size()) - 1))];
        const TcMasterMix& mix = lib.master_mix;
        bus_dialog = from_db(m.dialog);
        bus_loading = from_db(m.volume);
        for (int i = 0; i < 2; ++i) {
            if (reverb_gain[i] < 0.0003f || !reverb[i].Loaded()) continue;
            float l[kBlock], r[kBlock];
            reverb[i].Process(bank[kEcho][0], bank[kEcho][1], l, r);
            const float a = reverb_gain[i] * from_db(m.reverb);
            for (int k = 0; k < kBlock; ++k) {
                bank[kMain][0][k] += l[k] * a;
                bank[kMain][1][k] += r[k] * a;
            }
        }
        float* const ch[4] = {bank[kMain][0], bank[kMain][1], bank[kMainRear][0], bank[kMainRear][1]};
        const float* const alt[4] = {bank[kAlt][0], bank[kAlt][1], bank[kAltRear][0], bank[kAltRear][1]};
        const float dirty = m.dirt > -60.0f ? from_db(m.dirt) : 0.0f;
        const Biquad dull = Biquad::low_pass(muffle_hz, 0.7071f), pass = Biquad::high_pass(m.high_pass_hz, 0.7071f);
        const Biquad dirt_eq[3] = {Biquad::low_pass(mix.dirt_low_pass, 0.7071f), Biquad::high_pass(mix.dirt_high_pass, 0.7071f),
                                   Biquad::peak(mix.dirt_peak_hz, mix.dirt_peak, mix.dirt_peak_q)};
        float dirt[4][kBlock];
        for (int c = 0; c < 4; ++c) {
            if (muffle_hz < 20000.0f) {
                muffle[c][0].run(dull, ch[c], kBlock);
                if (muffle_hz < 5000.0f) muffle[c][1].run(dull, ch[c], kBlock);
            }
            for (int k = 0; k < kBlock; ++k) ch[c][k] += alt[c][k];
            if (m.high_pass_hz > 10.0f) high_pass[c].run(pass, ch[c], kBlock);
            if (dirty <= 0.0f) continue;
            for (int k = 0; k < kBlock; ++k) dirt[c][k] = std::clamp(ch[c][k], -mix.dirt_clip, mix.dirt_clip);
            for (int q = 0; q < 3; ++q) dirt_z[c][q].run(dirt_eq[q], dirt[c], kBlock);
        }
        const float* const tune[2] = {bank[kTune][0], bank[kTune][1]};
        const float dry = from_db(m.dry), squeezed = from_db(m.squeezed);
        const float ratio = std::max(1.0f, m.ratio);
        // The data gives these times in milliseconds.
        const float up = std::exp(-1.0f / (std::max(0.5f, m.attack) * 0.001f * kRate));
        const float down = std::exp(-1.0f / (std::max(20.0f, m.release) * 0.001f * kRate));
        constexpr int kStep = 16;
        for (int k = 0; k < kBlock; k += kStep) {
            // One gain for all four speakers, so that nothing moves when a loud sound pushes the others down.
            for (int i = k; i < k + kStep; ++i) {
                const float x = std::max({std::fabs(ch[0][i] + tune[0][i]), std::fabs(ch[1][i] + tune[1][i]), std::fabs(ch[2][i]), std::fabs(ch[3][i])});
                comp_env = x > comp_env ? x + (comp_env - x) * up : x + (comp_env - x) * down;
            }
            const float over = to_db(comp_env) - m.threshold;
            const float goal = over > 0.0f && m.threshold < 0.0f ? from_db(-over * (1.0f - 1.0f / ratio)) : 1.0f;
            const float step = (goal - comp_gain) / static_cast<float>(kStep);
            for (int c = 0; c < 4; ++c) {
                for (int i = 0; i < kStep; ++i) {
                    const float x = ch[c][k + i], with = c < 2 ? x + tune[c][k + i] : x;
                    ch[c][k + i] = x * dry + with * (comp_gain + step * static_cast<float>(i + 1)) * squeezed + (dirty > 0.0f ? dirt[c][k + i] * dirty : 0.0f);
                }
            }
            comp_gain = goal;
        }
        const Biquad high = Biquad::high_shelf(m.high_shelf_hz > 0.0f ? m.high_shelf_hz : 8000.0f, from_db(m.high_shelf_db));
        const Biquad low = Biquad::low_shelf(m.low_shelf_hz > 0.0f ? m.low_shelf_hz : 90.0f, from_db(m.low_shelf_db));
        const Biquad behind = Biquad::high_shelf(mix.rear_shelf_hz, mix.rear_shelf);
        const float bus_main = from_db(m.main), ceiling = std::max(0.25f, m.ceiling);
        for (int c = 0; c < 4; ++c) {
            if (m.low_shelf_db != 0.0f) shelf_low[c].run(low, ch[c], kBlock);
            if (m.high_shelf_db != 0.0f) shelf[c].run(high, ch[c], kBlock);
            for (int k = 0; k < kBlock; ++k) ch[c][k] = std::clamp(ch[c][k] * bus_main, -ceiling, ceiling);
            if (c >= 2) rear_shelf[c - 2].run(behind, ch[c], kBlock);
        }
        const float bass = from_db(m.lfe) * kHalfPower, rear = mix.rear * kHalfPower;
        const float goal = volume * (paused ? 0.0f : 1.0f) * from_db(m.volume + kMakeUp) * mix.stereo;
        float peak = 0.0f, raw = 0.0f;
        int bent = 0;
        for (int k = 0; k < kBlock; ++k) {
            out_gain += (goal - out_gain) * 0.0005f;
            const auto soft = [](float v) {
                const float s = std::fabs(v);
                return s <= 0.8f ? v : std::copysign(0.8f + 0.18f * std::tanh((s - 0.8f) / 0.18f), v);
            };
            const float thump = bank[kBass][0][k] * bass;
            const float l = (ch[0][k] + ch[2][k] * rear + bank[kAside][0][k] + tune[0][k] + thump) * out_gain;
            const float r = (ch[1][k] + ch[3][k] * rear + bank[kAside][1][k] + tune[1][k] + thump) * out_gain;
            const float x = std::max(std::fabs(l), std::fabs(r));
            raw = std::max(raw, x);
            bent += x > 0.8f;
            out[2 * k] = soft(l);
            out[2 * k + 1] = soft(r);
            peak = std::max({peak, std::fabs(out[2 * k]), std::fabs(out[2 * k + 1])});
        }
        std::lock_guard<std::mutex> lock(mutex);
        stats.peak = std::max(stats.peak, peak);
        stats.raw_peak = std::max(stats.raw_peak, raw);
        bent_total += static_cast<uint64_t>(bent);
        sample_total += static_cast<uint64_t>(kBlock);
        stats.limited = static_cast<float>(static_cast<double>(bent_total) / static_cast<double>(sample_total));
    }
};

TcSoundRuntime::TcSoundRuntime(const TcSoundLibrary& lib, TcSoundStore& store, uint32_t seed)
    : impl_(std::make_unique<Impl>(lib, store, seed)) {}
TcSoundRuntime::~TcSoundRuntime() = default;

float TcSoundRuntime::Loudness(int32_t asset) const {
    const TcSoundConfig* c = nullptr;
    const TcSoundPatch* p = impl_->patch_of(asset, &c);
    return !p ? 0.0f : c && c->loudness != 0.0f ? c->loudness : p->loudness;
}

float TcSoundRuntime::Range(int32_t asset) const {
    Impl& im = *impl_;
    const TcSoundPatch* p = im.patch_of(asset);
    if (!p) return 0.0f;
    {
        std::lock_guard<std::mutex> lock(im.mutex);
        const auto it = im.range_of.find(asset);
        if (it != im.range_of.end()) return it->second;
    }
    const TcSoundGraph& g = p->graph;
    const float loud = Loudness(asset);
    float range = 0.0f;
    const bool placed = std::any_of(g.nodes.begin(), g.nodes.end(), [](const TcSoundNode& n) { return n.type == TcNodeType::Cone || n.type == TcNodeType::Flat; });
    for (const TcSoundNode& n : g.nodes) {
        // The bass of a sound that has a place in the world is not heard farther than the sound itself.
        if (n.type == TcNodeType::Direct && !placed) range = 1.0e6f;
        if (n.type != TcNodeType::Cone && n.type != TcNodeType::Flat) continue;
        const float base = (n.number[5] != 0.0f ? loud : im.lib.hdr.top_min) + n.number[4];
        for (float d = 1.0f; d < 2000.0f; d *= 1.05f) {
            if (base + fall_off(g, n, d) > im.lib.hdr.bottom_min - 5.0f) range = std::max(range, d);
        }
    }
    std::lock_guard<std::mutex> lock(im.mutex);
    im.range_of[asset] = range;
    return range;
}

uint32_t TcSoundRuntime::Start(const TcPlay& play) {
    Impl& im = *impl_;
    if (TcOpenedList* const list = TcOpenedList::Get()) list->Note('S', std::string(im.lib.AssetName(play.asset)));
    if (!play.at_ears) {
        Vec3 e;
        {
            std::lock_guard<std::mutex> lock(im.mutex);
            e = im.ears.pos;
        }
        const Vec3 d{play.pos.x - e.x, play.pos.y - e.y, play.pos.z - e.z};
        const float range = Range(play.asset) * 1.05f + 1.0f;
        if (dot3(d, d) > range * range) return 0u;
    }
    Command c;
    c.kind = Command::Add;
    c.instance = im.build(play);
    if (!c.instance) return 0u;
    std::lock_guard<std::mutex> lock(im.mutex);
    const uint32_t h = ++im.next_handle;
    c.handle = h;
    c.instance->handle = h;
    im.alive[h] = {play.tag, play.asset};
    if (play.tag != 0u) ++im.tagged[play.tag];
    im.queue.push_back(std::move(c));
    return h;
}

namespace {
Command command(Command::Kind k, uint32_t handle, uint32_t name = 0u, float value = 0.0f) {
    Command c;
    c.kind = k;
    c.handle = handle;
    c.name = name;
    c.value = value;
    return c;
}
} // namespace

void TcSoundRuntime::Raise(uint32_t h, uint32_t event, float delay) { if (h) impl_->push(command(Command::Event, h, event, delay)); }
void TcSoundRuntime::Finish(uint32_t h) { if (h) impl_->push(command(Command::Finish, h)); }
void TcSoundRuntime::Set(uint32_t h, uint32_t param, float v) { if (h) impl_->push(command(Command::Param, h, param, v)); }
void TcSoundRuntime::SetGain(uint32_t h, float db) { if (h) impl_->push(command(Command::Gain, h, 0u, db)); }
void TcSoundRuntime::SetPitch(uint32_t h, float pitch) { if (h) impl_->push(command(Command::Pitch, h, 0u, pitch)); }
void TcSoundRuntime::SetOcclusion(uint32_t h, float a) { if (h) impl_->push(command(Command::Occlusion, h, 0u, a)); }
void TcSoundRuntime::Stop(uint32_t h) { if (h) impl_->push(command(Command::Stop, h)); }
void TcSoundRuntime::Kill(uint32_t h, float fade) { if (h) impl_->push(command(Command::Kill, h, 0u, fade)); }
void TcSoundRuntime::StopTagged(uint32_t tag) { impl_->push(command(Command::StopTag, 0u, tag)); }
void TcSoundRuntime::KillAll() { impl_->push(command(Command::KillAll, 0u)); }
void TcSoundRuntime::Move(uint32_t h, const Vec3& pos, const Vec3& velocity) {
    if (!h) return;
    Command c = command(Command::Place, h);
    c.pos = pos;
    c.velocity = velocity;
    impl_->push(std::move(c));
}

bool TcSoundRuntime::Playing(uint32_t h) const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->alive.count(h) != 0u;
}
int TcSoundRuntime::CountPlaying(int32_t asset) const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return static_cast<int>(std::count_if(impl_->alive.begin(), impl_->alive.end(), [&](const auto& a) { return a.second.asset == asset; }));
}
int TcSoundRuntime::CountTagged(uint32_t tag) const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    const auto it = impl_->tagged.find(tag);
    return it == impl_->tagged.end() ? 0 : it->second;
}

void TcSoundRuntime::SetEars(const TcEars& ears) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->ears = ears;
}
void TcSoundRuntime::SetRooms(const std::vector<TcRoomSend>& rooms) {
    Impl& im = *impl_;
    for (const TcRoomSend& r : rooms) {
        if (r.room < 0 || r.volume <= 0.0f || static_cast<size_t>(r.room) >= im.lib.rooms.size()) continue;
        {
            std::lock_guard<std::mutex> lock(im.mutex);
            if (im.room_data.count(r.room)) continue;
        }
        std::vector<uint8_t> data;
        im.store.ReadNow(im.lib.rooms[static_cast<size_t>(r.room)].chunk, data);
        std::lock_guard<std::mutex> lock(im.mutex);
        im.room_data[r.room] = std::move(data);
    }
    std::lock_guard<std::mutex> lock(im.mutex);
    im.rooms = rooms;
}
void TcSoundRuntime::SetMixer(int32_t mixer, bool active) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->mixer_switch.emplace_back(mixer, active);
}
void TcSoundRuntime::SetMixerInput(int32_t mixer, uint32_t param, float value) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->mixer_input.push_back({mixer, {param, value}});
}
float TcSoundRuntime::MixerValue(int32_t mixer, uint32_t output) const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    const auto it = impl_->mixer_out.find((static_cast<uint64_t>(static_cast<uint32_t>(mixer)) << 32) | output);
    return it == impl_->mixer_out.end() ? 1.0f : it->second;
}
void TcSoundRuntime::SetState(int32_t state, bool active) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->state_switch.emplace_back(state, active);
}
void TcSoundRuntime::SetMaster(int32_t setting) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->master = setting;
}
void TcSoundRuntime::SetHeadphones(bool on) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->headphones = on;
}
int TcSoundRuntime::Reacts(int32_t asset, uint32_t event, float distance, const std::vector<std::pair<uint32_t, float>>& params) {
    Impl& im = *impl_;
    TcPlay p;
    p.asset = asset;
    p.event = TcPlay::kNoEvent;
    p.pos = {im.here.pos.x + distance, im.here.pos.y, im.here.pos.z};
    p.params = params;
    const auto in = im.build(p);
    if (!in) return 0;
    in->reacted = 0;
    im.locate(*in);
    // The first step only sets the values up.
    im.evaluate(*in);
    in->reacted = 0;
    in->events.push_back(event);
    for (int i = 0; i < 4; ++i) im.evaluate(*in);
    return in->reacted;
}
void TcSoundRuntime::SetVolume(float master, float music, float speech) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->volume = master;
    impl_->music = music;
    impl_->speech = speech;
}
void TcSoundRuntime::SetPaused(bool paused) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->paused = paused;
}
void TcSoundRuntime::NoteLoud(float loudness_db, float seconds) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (impl_->outside_new.size() < 256u) impl_->outside_new.emplace_back(loudness_db, seconds);
}
float TcSoundRuntime::WindowGain(float loudness_db) const {
    return std::min(0.0f, std::max(loudness_db, impl_->lib.hdr.top_min) - impl_->window_seen.load());
}

void TcSoundRuntime::Render(float* stereo, int frames) {
    Impl& im = *impl_;
    _mm_setcsr(_mm_getcsr() | 0x8040u);     // no denormals
    while (frames > 0) {
        if (im.ready_at >= kBlock) {
            im.block(im.ready);
            im.ready_at = 0;
        }
        const int n = std::min(frames, kBlock - im.ready_at);
        std::memcpy(stereo, im.ready + 2 * im.ready_at, static_cast<size_t>(n) * 2u * sizeof(float));
        stereo += 2 * n;
        im.ready_at += n;
        frames -= n;
    }
}

Vec3 TcSoundRuntime::Shake() const { return {impl_->shake_seen[0], impl_->shake_seen[1], impl_->shake_seen[2]}; }

TcRuntimeStats TcSoundRuntime::Stats() const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->stats;
}
void TcSoundRuntime::EnableTrace(bool on) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->tracing = on;
}
std::vector<TcSoundRuntime::Trace> TcSoundRuntime::TakeTrace() {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    std::vector<Trace> t;
    t.swap(impl_->trace);
    return t;
}

} // namespace turncoat::audio

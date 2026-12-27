#pragma once

#include "tc_data_reader.h"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

// Index of TC's sound assets for one level: the sound patches (node graphs that choose, delay, pitch, filter
// and place recordings), the recordings' places inside the install, the level's sound areas and the sound
// system's settings. No audio is stored; it is read from the player's own TC install when needed.
namespace turncoat::assets {

struct TcSoundSegment {
    uint32_t offset = 0;    // start of the encoded stream inside the chunk
    float seconds = 0.0f;
};

struct TcSoundVariation {
    uint16_t chunk = 0;
    uint16_t loop_first = 0;
    uint16_t loop_last = 0;
    uint16_t segment_count = 0;
    uint32_t segment = 0;   // first one in TcSoundWave::segments
    uint32_t end = 0;       // where the next recording of the chunk starts, 0 = at the end of the chunk
};

struct TcSoundWave {
    std::string name;
    uint8_t channels = 1;
    bool random = true;     // false: the variations are played in order
    bool seekable = false;  // only these can start somewhere behind their beginning
    std::vector<TcChunkPlace> chunks;
    std::vector<TcSoundVariation> variations;   // installed language only
    std::vector<TcSoundSegment> segments;
};

enum class TcNodeType : uint8_t {
    Unknown, Receive, Send, MixerReceive, Transform, ScaleClamp, Random, MultiCrossfader, Crossfader2, WaveSwitcher,
    SimpleSelector, Selector, Logic, Condition, DeMux, Switcher, EventSwitcher, EventGate, Timer, Lfo, Adsr,
    FilterLinear, FilterLp, Delta, Sequence, Physics, Orientation, Sampler, LoopPlayer, DialogSampler,
    Cone, Flat, Direct, MixerInput, MixerOutput, MixerValue, MinMax, CameraShake,
};

// A value of a node: a constant, or a slot of the graph's value table when connected.
struct TcSoundPort {
    float value = 0.0f;
    int32_t slot = -1;
};

struct TcCurvePoint {
    float x = 0.0f, y = 0.0f, k = 0.0f;
};

// Entry of a node's list: crossfader group, switch case, condition, received parameter...
struct TcSoundItem {
    uint16_t port = 0;
    uint16_t port_count = 0;
    int32_t ref = -1;
    float number[4]{};
};

struct TcSoundNode {
    TcNodeType type = TcNodeType::Unknown;
    uint8_t mode = 0;           // operation, loop type...
    uint8_t flags = 0;
    uint8_t pad = 0;
    uint16_t port = 0, port_count = 0;
    uint16_t item = 0, item_count = 0;
    uint16_t wave = 0, wave_count = 0;
    uint16_t curve = 0, curve_count = 0;
    uint16_t voice = 0, voice_count = 0;    // samplers: entries of TcSoundGraph::lanes; outputs: the voice they end
    float number[12]{};
};

enum class TcPluginRole : uint8_t { None, MainSend, ReverbSend, Pan, LowPass, Meter, Player, PlayerGain };

struct TcSoundPlugin {
    uint32_t id = 0;            // four letters, first one in the highest byte
    int16_t target = -1;        // sends: receiving voice, -1 = one of the output buses
    int16_t node = -1;          // sampler or output it belongs to
    uint16_t port = 0;          // attributes, in the order of the plugin's own numbering
    uint8_t port_count = 0;
    uint8_t channels = 0;
    TcPluginRole role = TcPluginRole::None;
    uint8_t bus = 0;            // TcSoundBus
    uint16_t param = 0;
    uint16_t param_count = 0;
};

enum class TcSoundBus : uint8_t { Main, Alt, DirectOut, Dialog, Lfe, Music, Movies, LoadingMusic, Reverb };

struct TcSoundVoice {
    uint16_t plugin = 0, plugin_count = 0;
    int32_t stage = 0;
};

struct TcSoundInput {
    uint32_t name = 0;      // hash of the parameter or event
    int32_t slot = -1;
    float value = 0.0f;     // default; recordings: index + 1
    uint32_t kind = 0;      // 0 parameter, 1 event, 2 recording
};

struct TcSoundGraph {
    uint32_t slots = 0;
    std::vector<TcSoundNode> nodes;     // in the order they are evaluated
    std::vector<TcSoundItem> items;
    std::vector<TcSoundPort> ports;
    std::vector<TcCurvePoint> curve;
    std::vector<int32_t> waves;
    std::vector<uint16_t> lanes;
    std::vector<TcSoundVoice> voices;
    std::vector<TcSoundPlugin> plugins;
    std::vector<float> params;
    std::vector<TcSoundInput> inputs;
};

struct TcSoundPatch {
    std::string name;
    TcSoundGraph graph;
    float loudness = 0.0f;
    float radius = 0.0f;
    float doppler = 0.0f;
    float pitch = 1.0f;
    uint32_t looping = 0;
    int32_t scope = -1;
    int32_t group = -1;
    int32_t mixer = -1;
    uint32_t start_event = 0, stop_event = 0, enter_event = 0;
};

// A patch with other recordings, parameters or loudness.
struct TcSoundConfig {
    std::string name;
    int32_t patch = -1;
    int32_t scope = -1;
    float loudness = 0.0f;
    std::vector<std::pair<uint32_t, int32_t>> waves;
    std::vector<std::pair<uint32_t, float>> params;
};

struct TcMixPreset {
    struct Group {
        int32_t group = -1;
        uint32_t mute = 0;
        float attack = 0.0f, release = 0.0f;
        float gain_db = 0.0f, pitch = 1.0f;
    };
    std::vector<Group> groups;
};

struct TcSoundMixer {
    std::string name;
    TcSoundGraph graph;
    TcMixPreset preset;
};

struct TcMixGroup {
    std::string name;
    int32_t index = 0;
    int32_t parent = 0;
};

struct TcSoundScope {
    enum Kind : uint32_t { None, Closest, Duplicate, MaxInstances };
    std::string name;
    uint32_t kind = None;
    int32_t count = 0;
    float seconds = 0.0f, distance = 0.0f;
    uint32_t group_types = 0;
    uint32_t keep_oldest = 0;
};

struct TcSoundState {
    std::string name;
    float cutoff = 24000.0f;
    float duration = 0.0f, fade_in = 0.0f, fade_out = 0.0f;
    uint32_t fade_sound = 0;
    int32_t bypass_sound = -1;      // asset
    int32_t mixer = -1;
};

struct TcHdrSetting {
    float top_min = 0.0f, bottom_min = 0.0f, size = 0.0f, headroom = 0.0f, overshoot = 0.0f;
    float attack = 0.0f, release_min = 0.0f, release_max = 0.0f, bottom_attack = 0.0f, bottom_release = 0.0f;
    float discharge = 0.0f, max_energy = 0.0f, compress = 0.0f;
    std::vector<TcCurvePoint> release_curve;
};

struct TcMasterSetting {
    std::string name;
    float low_shelf_hz = 0.0f, low_shelf_db = 0.0f, high_shelf_hz = 0.0f, high_shelf_db = 0.0f, high_pass_hz = 0.0f;
    float ratio = 1.0f, threshold = 0.0f, attack = 0.0f, release = 0.0f;
    float volume = 0.0f, lfe = 0.0f, dialog = 0.0f, reverb = 0.0f, main = 0.0f;
    // Three ways run side by side and are added up: the sound as it is, compressed, and distorted.
    float dry = 0.0f, squeezed = 0.0f, dirt = -96.0f;
    float ceiling = 2.0f;       // amplitude the sum is cut off at
};

// The parts of the master mix that are the same for every setting.
struct TcMasterMix {
    float dirt_clip = 0.25f, dirt_low_pass = 4000.0f, dirt_high_pass = 50.0f;
    float dirt_peak_hz = 1400.0f, dirt_peak = 2.0f, dirt_peak_q = 0.5f;
    // With two speakers: what comes from behind is duller, and everything is turned down to leave room.
    float rear_shelf_hz = 3500.0f, rear_shelf = 0.7f, rear = 0.95f;
    float stereo = 0.6f;
};

// Room response, already cut into partitions and transformed.
struct TcImpulseResponse {
    std::string name;
    TcChunkPlace chunk;
};

struct TcBigWorldSound {
    int32_t asset = -1;
    float near_distance = 0.0f, far_distance = 0.0f;
    float min_minutes = 0.0f, max_minutes = 0.0f;
};

struct TcBigWorld {
    std::string name;
    std::vector<TcBigWorldSound> sounds;
};

struct TcSoundAsset {
    enum Kind : uint32_t { Patch, Config, Wave };
    uint32_t name = 0;      // TcName of the path
    uint32_t kind = Patch;
    int32_t index = -1;
};

// The level's sound areas and what they drive. Positions are in game coordinates.
struct TcAreaVolume {
    uint32_t box = 0;
    Vec3 centre{}, half{}, axis[3]{};
    float bottom = 0.0f, height = 0.0f;
    std::vector<Vec2> outline;
};

struct TcAreaNode {
    enum Kind : uint32_t { Area, Reverb, Sum, Constant, Mixer, Sound, Other };
    uint32_t kind = Other;
    int32_t ref = -1;       // sound asset, impulse response or mixer
    int32_t big_world = -1;
    float fade_width = 0.0f, multiplier = 1.0f;
    float value = 0.0f;     // reverb gain in dB, constant
    std::vector<uint32_t> volumes;
};

struct TcAreaLink {
    uint32_t from = 0, to = 0;
    uint32_t from_field = 0, to_field = 0;
    uint32_t event = 0;     // 1 = event connection, 0 = value
};

// A sound with a fixed place: humming machines, fires, flags.
struct TcSoundSpot {
    int32_t asset = -1;
    Vec3 pos{};
    Vec3 home{};            // where the object or effect stands that carries it
    uint32_t source = 0;    // TcName of it
    uint32_t world = 0;     // TcName of the game mode's part of the level ("levels/mp_subway/rush"), 0 = always there
};

// Made of TC's recordings
inline constexpr const char* kTcLiftChime = "sound/levels/lifts/chime";
inline constexpr const char* kTcPowerSwitch = "sound/levels/power/switch";

class TcSoundLibrary {
public:
    // Reads the index from the user's cache or builds it from the install (one to a few seconds). False without TC.
    bool Load(const std::string& level, const std::string& cache_dir = "", const std::string& explicit_tc_root = "");

    int32_t Find(std::string_view name) const;      // asset index, -1 = unknown
    int32_t FindHash(uint32_t name_hash) const;
    int32_t FindMixer(std::string_view name) const;
    int32_t FindState(std::string_view name) const;
    const char* AssetName(int32_t asset) const;
    int32_t Add(TcSoundPatch patch);               // one that is not in the install; before anything plays

    std::string root;
    std::vector<std::string> files;
    std::vector<TcSoundWave> waves;
    std::vector<TcSoundPatch> patches;
    std::vector<TcSoundConfig> configs;
    std::vector<TcSoundMixer> mixers;
    std::vector<TcMixGroup> groups;
    std::vector<TcSoundScope> scopes;
    std::vector<TcSoundState> states;
    std::vector<TcImpulseResponse> rooms;
    std::vector<TcBigWorld> big_worlds;
    std::vector<TcMasterSetting> masters;
    TcMasterMix master_mix;
    std::vector<TcSoundAsset> assets;
    TcHdrSetting hdr;
    float sound_speed = 340.0f;
    float doppler = 0.0f;

    std::vector<TcAreaVolume> volumes;
    std::vector<TcAreaNode> areas;
    std::vector<TcAreaLink> links;
    std::vector<TcSoundSpot> spots;
    // Sounds inside effects and objects: name hash of the carrier -> asset.
    std::vector<std::pair<uint32_t, int32_t>> carriers;

    double build_seconds = 0.0;
    bool from_cache = false;

private:
    std::unordered_map<uint32_t, int32_t> by_name_;
    void index_names();
};

// Hash of parameter and event names inside the patches.
constexpr uint32_t TcFieldHash(std::string_view s) {
    uint32_t h = 5381u;
    for (const char c : s) h = (h * 33u) ^ static_cast<uint8_t>(c);
    return h;
}

} // namespace turncoat::assets

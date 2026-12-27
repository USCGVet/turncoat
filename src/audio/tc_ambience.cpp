#include "tc_ambience.h"

#include "../core/tc_opened.h"

#include <algorithm>
#include <cmath>
#include <string_view>

namespace turncoat::audio {

using namespace assets;

namespace {

constexpr uint32_t kProximity = TcFieldHash("Proximity");
constexpr uint32_t kVolume = TcFieldHash("Volume");
constexpr uint32_t kOut = TcFieldHash("Out");
constexpr uint32_t kStart = TcFieldHash("Start");
constexpr uint32_t kStop = TcFieldHash("Stop");
constexpr uint32_t kOnEnter = TcFieldHash("OnEnter");
constexpr uint32_t kAmplitude = TcFieldHash("Amplitude");
constexpr uint32_t kAreaTag = TcName("tag/area");
constexpr uint32_t kSpotTag = TcName("tag/spot");
constexpr uint32_t kFarTag = TcName("tag/far");
constexpr float kStep = 0.05f;

bool has(std::string_view s, std::string_view part) { return s.find(part) != std::string_view::npos; }

TcPlace place_of(std::string_view asset) {
    if (has(asset, "park_pond")) return TcPlace::Pond;
    if (has(asset, "park_")) return TcPlace::Field;
    if (has(asset, "street")) return TcPlace::Street;
    if (has(asset, "alley")) return TcPlace::Alley;
    if (has(asset, "platform")) return TcPlace::Platform;
    if (has(asset, "walkway") || has(asset, "subway_station")) return TcPlace::Station;
    if (has(asset, "tunnel")) return TcPlace::Tunnel;
    if (has(asset, "subwaycars")) return TcPlace::Train;
    if (has(asset, "stairwell")) return TcPlace::Stairs;
    if (has(asset, "scaffolding")) return TcPlace::Scaffold;
    if (has(asset, "roomtone") || has(asset, "backroom") || has(asset, "bigbuilding") || has(asset, "passage")) return TcPlace::Room;
    return TcPlace::Unknown;
}

// Metres from the volume, 0 inside. Metres up and down can count more: storeys lie above one another.
float outside_of(const TcAreaVolume& v, const Vec3& p, float height_counts = 1.0f) {
    if (v.box) {
        const Vec3 d{p.x - v.centre.x, p.y - v.centre.y, p.z - v.centre.z};
        const float h[3] = {v.half.x, v.half.y, v.half.z};
        float sum = 0.0f;
        for (int i = 0; i < 3; ++i) {
            const float a = std::fabs(d.x * v.axis[i].x + d.y * v.axis[i].y + d.z * v.axis[i].z);
            const float o = std::max(0.0f, a - h[i]);
            sum += o * o;
        }
        return std::sqrt(sum);
    }
    const size_t n = v.outline.size();
    if (n < 3u) return 1.0e9f;
    bool in = false;
    float best = 1.0e18f;
    for (size_t i = 0, k = n - 1u; i < n; k = i++) {
        const Vec2 a = v.outline[k], b = v.outline[i];
        if ((a.y > p.z) != (b.y > p.z) && p.x < (b.x - a.x) * (p.z - a.y) / (b.y - a.y) + a.x) in = !in;
        const float ex = b.x - a.x, ez = b.y - a.y, len = ex * ex + ez * ez;
        const float t = len > 0.0f ? std::clamp(((p.x - a.x) * ex + (p.z - a.y) * ez) / len, 0.0f, 1.0f) : 0.0f;
        const float dx = a.x + ex * t - p.x, dz = a.y + ez * t - p.z;
        best = std::min(best, dx * dx + dz * dz);
    }
    const float side = in ? 0.0f : std::sqrt(best);
    const float up = std::max({0.0f, v.bottom - p.y, p.y - (v.bottom + v.height)}) * height_counts;
    return std::sqrt(side * side + up * up);
}

} // namespace

TcAmbience::TcAmbience(const TcSoundLibrary& lib, TcSoundStore& store, TcSoundRuntime& runtime, uint32_t seed)
    : lib_(lib), store_(store), rt_(runtime), rng_(seed) {
    if (TcOpenedList* const list = TcOpenedList::Get()) {
        for (const TcAreaNode& n : lib_.areas) if (n.kind == TcAreaNode::Area && n.ref >= 0) list->Note('s', lib_.AssetName(n.ref));
        for (const TcSoundSpot& n : lib_.spots) list->Note('s', lib_.AssetName(n.asset));
        for (const auto& n : lib_.carriers) list->Note('s', lib_.AssetName(n.second));
    }
    areas_.resize(lib_.areas.size());
    node_.assign(lib_.areas.size(), 0.0f);
    for (size_t i = 0; i < lib_.areas.size(); ++i) {
        const TcAreaNode& a = lib_.areas[i];
        if (a.kind != TcAreaNode::Area || a.ref < 0) continue;
        areas_[i].place = place_of(lib_.AssetName(a.ref));
        // An area without end is the open air of a level that is not TC's (TcMetroAudio::CreateOutdoors)
        const bool open = a.volumes.size() == 1u && lib_.volumes[a.volumes[0]].half.x > 1e4f;
        if (open) areas_[i].place = has(lib_.AssetName(a.ref), "_field_") ? TcPlace::Field : TcPlace::Street;
    }
    for (const TcAreaLink& l : lib_.links) {
        if (!l.event && lib_.areas[l.to].kind == TcAreaNode::Area && l.to_field != kProximity) areas_[l.to].has_input = true;
    }
    spots_.resize(lib_.spots.size());
    for (size_t i = 0; i < spots_.size(); ++i) {
        const TcSoundSpot& s = lib_.spots[i];
        const std::string_view name = lib_.AssetName(s.asset);
        SpotRun& r = spots_[i];
        // The game itself decides about alarms, music and warnings.
        r.usable = !has(name, "sound/music/") && !has(name, "sound/ui/") && !has(name, "/music/") && !has(name, "rush_alarm");
        r.electric = has(name, "hum") || has(name, "aircon") || has(name, "vendingmachine");
        r.range = rt_.Range(s.asset);
        const TcSoundAsset& a = lib_.assets[static_cast<size_t>(s.asset)];
        const int32_t patch = a.kind == TcSoundAsset::Config ? lib_.configs[static_cast<size_t>(a.index)].patch : a.index;
        r.looping = a.kind != TcSoundAsset::Wave && lib_.patches[static_cast<size_t>(patch)].looping != 0u;
    }
    for (size_t w = 0; w < lib_.big_worlds.size(); ++w) {
        for (size_t k = 0; k < lib_.big_worlds[w].sounds.size(); ++k) {
            const TcBigWorldSound& s = lib_.big_worlds[w].sounds[k];
            if (s.asset < 0) continue;
            // The first one may come earlier: otherwise a short match hears none.
            far_.push_back({static_cast<int32_t>(w), k, uniform(0.1f, 1.0f) * std::max(0.2f, s.max_minutes) * 60.0f});
        }
    }
    blast_far_ = lib_.Find("sound/levels/shared/explosions/shared_ambients_warfare_jet_distant_explosion");
    blast_above_ = lib_.Find("sound/levels/shared/explosions/shared_ambients_bigworld_explosions_muffled_underground");
    // The outputs of the mixers are only known after they have run once.
}

float TcAmbience::uniform(float a, float b) { return a + (b - a) * static_cast<float>(rng_() >> 8) * (1.0f / 16777216.0f); }

float TcAmbience::Proximity(size_t area, const Vec3& p) const {
    if (area >= lib_.areas.size() || lib_.areas[area].kind != TcAreaNode::Area) return 0.0f;
    const TcAreaNode& a = lib_.areas[area];
    float best = 1.0e9f;
    for (const uint32_t v : a.volumes) best = std::min(best, outside_of(lib_.volumes[v], p));
    return a.fade_width > 0.01f ? std::clamp(1.0f - best / a.fade_width, 0.0f, 1.0f) : best <= 0.0f ? 1.0f : 0.0f;
}

TcPlace TcAmbience::PlaceAt(const Vec3& p) const {
    // The smallest thing we are in counts: a room in a station, a train at a platform.
    static constexpr int kOrder[] = {0, 1, 4, 2, 3, 6, 7, 5, 9, 8, 10, 11};
    TcPlace best = TcPlace::Unknown;
    float most = 0.0f;
    for (size_t i = 0; i < areas_.size(); ++i) {
        const TcPlace pl = areas_[i].place;
        if (pl == TcPlace::Unknown) continue;
        const float n = Proximity(i, p);
        if (n < 0.5f) continue;
        const float score = n * 2.0f + static_cast<float>(kOrder[static_cast<size_t>(pl)]) * 0.5f;
        if (score > most) { most = score; best = pl; }
    }
    if (best != TcPlace::Unknown) return best;
    // In a gap between the areas: whatever is nearest on the same storey.
    float nearest = 40.0f;
    for (size_t i = 0; i < areas_.size(); ++i) {
        if (areas_[i].place == TcPlace::Unknown || lib_.areas[i].kind != TcAreaNode::Area) continue;
        for (const uint32_t v : lib_.areas[i].volumes) {
            const float d = outside_of(lib_.volumes[v], p, 3.0f);
            if (d < nearest) { nearest = d; best = areas_[i].place; }
        }
    }
    return best;
}

TcSurface TcAmbience::GroundAt(TcPlace p) {
    switch (p) {
        case TcPlace::Field: return TcSurface::Grass;
        case TcPlace::Pond: return TcSurface::Gravel;
        case TcPlace::Street:
        case TcPlace::Alley: return TcSurface::Asphalt;
        case TcPlace::Tunnel: return TcSurface::Gravel;
        case TcPlace::Train: return TcSurface::Metal;
        case TcPlace::Scaffold: return TcSurface::Wood;
        case TcPlace::Station:
        case TcPlace::Platform: return TcSurface::Tile;
        default: return TcSurface::Concrete;
    }
}

void TcAmbience::update_areas(const Vec3& ears, float dt, const Current& current) {
    // Half of what one hears of an empty hall is its lamps and fans
    const float tone = current ? lerp(0.3f, 1.0f, current(ears)) : 1.0f;
    const size_t n = lib_.areas.size();
    for (size_t i = 0; i < n; ++i) {
        const TcAreaNode& a = lib_.areas[i];
        if (a.kind == TcAreaNode::Area) areas_[i].near01 = node_[i] = Proximity(i, ears);
        else if (a.kind == TcAreaNode::Constant) node_[i] = a.value * a.multiplier;
        else node_[i] = 0.0f;
    }
    const auto value = [&](const TcAreaLink& l) {
        if (lib_.areas[l.from].kind == TcAreaNode::Mixer) return rt_.MixerValue(lib_.areas[l.from].ref, l.from_field);
        return node_[l.from];
    };
    // Sums may feed sums: a few rounds are enough.
    std::vector<float> sum(n, 0.0f);
    for (int round = 0; round < 3; ++round) {
        std::fill(sum.begin(), sum.end(), 0.0f);
        for (const TcAreaLink& l : lib_.links) {
            if (!l.event && lib_.areas[l.to].kind == TcAreaNode::Sum) sum[l.to] += value(l);
        }
        for (size_t i = 0; i < n; ++i) if (lib_.areas[i].kind == TcAreaNode::Sum) node_[i] = std::min(1.0f, sum[i]);
    }

    std::unordered_map<uint64_t, float> inputs;
    std::vector<TcRoomSend> rooms;
    for (AreaRun& a : areas_) a.input = a.has_input ? 0.0f : 1.0f;
    for (const TcAreaLink& l : lib_.links) {
        const TcAreaNode& to = lib_.areas[l.to];
        if (l.event) continue;
        const float v = value(l);
        if (to.kind == TcAreaNode::Mixer) {
            float& in = inputs[(static_cast<uint64_t>(static_cast<uint32_t>(to.ref)) << 32) | l.to_field];
            in = std::max(in, v);
        } else if (to.kind == TcAreaNode::Reverb) {
            if (l.to_field == kVolume && v > 0.001f) rooms.push_back({to.ref, to.value, v});
        } else if (to.kind == TcAreaNode::Area) {
            areas_[l.to].input = std::max(areas_[l.to].input, v);
        }
    }
    for (const auto& [key, v] : inputs) {
        float& before = sent_.try_emplace(key, -1.0f).first->second;
        if (std::fabs(before - v) < 0.002f) continue;
        before = v;
        rt_.SetMixerInput(static_cast<int32_t>(key >> 32), static_cast<uint32_t>(key), v);
    }
    rt_.SetRooms(rooms);

    for (size_t i = 0; i < n; ++i) {
        const TcAreaNode& a = lib_.areas[i];
        if (a.kind != TcAreaNode::Area) continue;
        AreaRun& r = areas_[i];
        const bool inside = r.near01 > 0.5f;
        if (inside != r.inside) {
            r.inside = inside;
            // A door or a corner that switches a radio or a siren on.
            for (const TcAreaLink& l : lib_.links) {
                if (!l.event || l.from != i || lib_.areas[l.to].kind != TcAreaNode::Sound) continue;
                const bool enter = l.from_field == kOnEnter;
                if (enter != inside) continue;
                AreaRun& s = areas_[l.to];
                if (l.to_field == kStart && s.handle == 0u) {
                    TcPlay p;
                    p.asset = lib_.areas[l.to].ref;
                    p.tag = kSpotTag;
                    // These have no place of their own in the data: somewhere down the street.
                    p.pos = {ears.x + uniform(-60.0f, 60.0f), ears.y + 4.0f, ears.z + uniform(-60.0f, 60.0f)};
                    p.at_ears = false;
                    s.handle = rt_.Start(p);
                } else if (l.to_field == kStop && s.handle != 0u) {
                    rt_.Stop(s.handle);
                    s.handle = 0u;
                }
            }
        }
        if (a.ref < 0) continue;
        const float want = r.near01 * a.multiplier * r.input * tone;
        if (want > 0.002f && r.handle == 0u) {
            TcPlay p;
            p.asset = a.ref;
            p.at_ears = true;
            p.tag = kAreaTag;
            p.params = {{kAmplitude, want}};
            r.handle = rt_.Start(p);
            r.level = want;
            r.silent = 0.0f;
        } else if (r.handle != 0u) {
            if (std::fabs(want - r.level) > 0.003f || (want == 0.0f && r.level != 0.0f)) {
                rt_.Set(r.handle, kAmplitude, want);
                r.level = want;
            }
            r.silent = want > 0.002f ? 0.0f : r.silent + dt;
            if (r.silent > 2.0f) {
                rt_.Stop(r.handle);
                r.handle = 0u;
            }
        }
    }

    here_ = PlaceAt(ears);
    switch (here_) {
        case TcPlace::Street: area_type_ = 1; break;
        case TcPlace::Alley:
        case TcPlace::Scaffold: area_type_ = 3; break;
        case TcPlace::Station:
        case TcPlace::Platform:
        case TcPlace::Tunnel: area_type_ = 2; break;
        case TcPlace::Train:
        case TcPlace::Room:
        case TcPlace::Stairs: area_type_ = 6; break;
        default: area_type_ = 0; break;
    }
}

void TcAmbience::update_spots(const Vec3& ears, const Blocked& blocked, const Current& current) {
    // All of them once in half a second.
    const size_t n = spots_.size();
    if (n == 0u) return;
    const size_t count = std::max<size_t>(1u, n / 10u);
    for (size_t k = 0; k < count; ++k) {
        const size_t i = spot_at_;
        spot_at_ = (spot_at_ + 1u) % n;
        SpotRun& r = spots_[i];
        const TcSoundSpot& s = lib_.spots[i];
        if (!r.usable || r.broken || (s.world != 0u && s.world != mode_) || (r.electric && current && current(s.pos) < 0.5f)) {
            if (r.handle != 0u) { rt_.Stop(r.handle); r.handle = 0u; --spots_playing_; }
            continue;
        }
        const Vec3 d{s.pos.x - ears.x, s.pos.y - ears.y, s.pos.z - ears.z};
        const float dist = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
        if (r.handle != 0u && (dist > r.range * 1.15f + 3.0f || !rt_.Playing(r.handle))) {
            if (r.looping) rt_.Kill(r.handle, 0.4f);
            r.handle = 0u;
            --spots_playing_;
        }
        if (dist > r.range) continue;
        if (r.handle != 0u) {
            if (r.looping && blocked) rt_.SetOcclusion(r.handle, blocked(s.pos));
            continue;
        }
        if (now_ < r.next) continue;
        r.next = now_ + (r.looping ? 1.0 : uniform(7.0f, 22.0f));
        TcPlay p;
        p.asset = s.asset;
        p.pos = s.pos;
        p.occlusion = blocked ? blocked(s.pos) : 0.0f;
        p.tag = kSpotTag;
        r.pace = r.electric && current ? current(s.pos) : 1.0f;
        p.pitch = 0.4f + 0.6f * r.pace;
        r.handle = rt_.Start(p);
        if (r.handle != 0u) ++spots_playing_;
    }
}

void TcAmbience::update_far(const Vec3& ears, float battle) {
    int32_t world = -1;
    float most = 0.4f;
    for (size_t i = 0; i < areas_.size(); ++i) {
        if (lib_.areas[i].big_world >= 0 && areas_[i].near01 > most) { most = areas_[i].near01; world = lib_.areas[i].big_world; }
    }
    for (FarRun& f : far_) {
        if (f.handle != 0u && now_ > f.end) { rt_.Kill(f.handle, 4.0f); f.handle = 0u; }
        if (f.world != world) {
            // Going down the stairs leaves the sirens behind.
            if (f.handle != 0u) { rt_.Kill(f.handle, 2.0f); f.handle = 0u; }
            continue;
        }
        if (now_ < f.next || f.handle != 0u) continue;
        const TcBigWorldSound& s = lib_.big_worlds[static_cast<size_t>(f.world)].sounds[f.sound];
        f.next = now_ + uniform(std::max(0.1f, s.min_minutes), std::max(0.15f, s.max_minutes)) * 60.0f;
        const float a = uniform(0.0f, 6.2831853f), d = uniform(s.near_distance, std::max(s.near_distance, s.far_distance));
        TcPlay p;
        p.asset = s.asset;
        p.pos = {ears.x + std::cos(a) * d, ears.y + 0.25f * d, ears.z + std::sin(a) * d};
        p.tag = kFarTag;
        f.handle = rt_.Start(p);
        f.end = now_ + uniform(18.0f, 30.0f);
    }
    // The war goes on elsewhere: the more is going on here, the more there.
    if (now_ >= next_blast_) {
        const float often = 34.0f - 25.0f * std::clamp(battle, 0.0f, 1.0f);
        next_blast_ = now_ + uniform(0.5f, 1.5f) * often;
        const bool below = Underground(here_);
        const float a = uniform(0.0f, 6.2831853f), d = below ? uniform(25.0f, 70.0f) : uniform(180.0f, 420.0f);
        TcPlay p;
        p.asset = below ? blast_above_ : blast_far_;
        p.pos = {ears.x + std::cos(a) * d, ears.y + (below ? 14.0f : 5.0f), ears.z + std::sin(a) * d};
        p.tag = kFarTag;
        if (p.asset >= 0) rt_.Start(p);
    }
}

void TcAmbience::Update(const Vec3& ears, float dt, float battle, const Blocked& blocked, const Current& current) {
    now_ += dt;
    wait_ -= dt;
    if (wait_ > 0.0f) return;
    wait_ = kStep;
    update_areas(ears, kStep, current);
    update_spots(ears, blocked, current);
    for (size_t i = 0u; current && i < spots_.size(); ++i) { // what turns runs down, and up again
        SpotRun& r = spots_[i];
        if (!r.electric || r.handle == 0u) continue;
        const float pace = current(lib_.spots[i].pos);
        if (pace == r.pace) continue;
        r.pace = pace;
        rt_.SetPitch(r.handle, 0.4f + 0.6f * pace);
    }
    update_far(ears, battle);
}

void TcAmbience::Silence() {
    rt_.StopTagged(kAreaTag);
    rt_.StopTagged(kSpotTag);
    rt_.StopTagged(kFarTag);
    for (AreaRun& a : areas_) { a.handle = 0u; a.level = 0.0f; a.inside = false; }
    for (SpotRun& s : spots_) s.handle = 0u;
    for (FarRun& f : far_) f.handle = 0u;
    spots_playing_ = 0;
    rt_.SetRooms({});
}

} // namespace turncoat::audio

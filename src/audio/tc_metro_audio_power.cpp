#include "tc_metro_audio.h"

#include "../core/tc_look_data.h"

#include <cmath>

// The electricity of our own (core/tc_power.h) and what hangs on it: lamps, machines, and the music in the lifts.
namespace turncoat::audio {

using namespace assets;

namespace {

const PowerState* mains(const RenderFrameData& f, int32_t section) {
    return section >= 0 && static_cast<size_t>(section) < f.power.size() ? &f.power[static_cast<size_t>(section)] : nullptr;
}

} // namespace

// 1 = as always, 0 = somebody has cut it there
float TcMetroAudio::current(const RenderFrameData& f, const Vec3& p) const {
    const PowerState* const s = mains(f, power_.At(p));
    return s ? PowerPace(*s) : 1.0f;
}

void TcMetroAudio::look_for_tubes(const LoadedLevel& level) {
    tubes_.clear();
    if (!level.tc_look || level.power.Empty()) return;
    const std::vector<TcLamp>& lamps = level.tc_look->lamps;
    for (uint32_t i = 0u; i < static_cast<uint32_t>(lamps.size()); ++i) {
        if (lamps[i].section >= 0 && lamps[i].duty == TcLamp::Duty::None) tubes_.push_back({ lamps[i].pos, i, lamps[i].section });
    }
}

// They crackle as they come to life again, each in its own time
void TcMetroAudio::tubes(const RenderFrameData& f) {
    if (f.power.empty()) return;
    constexpr float kNear = 13.0f;
    int most = 3;
    for (Tube& t : tubes_) {
        const PowerState* const s = mains(f, t.section);
        const bool lit = !s || PowerLamp(*s, t.lamp) > 0.4f;
        if (lit == t.lit) continue;
        t.lit = lit;
        if (!lit || most == 0 || distance(t.pos) > kNear) continue;
        --most;
        play(find("sound/levels/shared/props/lights/shared_ambients_objects_lights_flicker"), t.pos, -15.0f, 0.9f + 0.3f * PowerChance(t.lamp, 3u));
    }
}

// Out of the ceiling of each cabin: clear inside, through the gap of the doors outside, and like a tape that runs down when the
// current goes
void TcMetroAudio::lift_music(const RenderFrameData& f, float dt) {
    if (!tunes_ || tunes_->Asset() < 0 || lifts_.empty()) return;
    tunes_->Step(dt, store_);
    for (Lift& l : lifts_) {
        const LevelLift& h = l.how;
        const float t = h.sequence < f.sequence_times.size() ? std::max(0.0f, f.sequence_times[h.sequence]) : 0.0f, y = l.height.At(t);
        const PowerState* const s = mains(f, l.section);
        const float pace = s ? PowerPace(*s) : 1.0f, volume = lift_music_ ? music_volume_ / 0.7f * std::min(1.0f, 1.5f * pace) : 0.0f;
        const Vec3 speaker = h.frame.transform_point({ 0.0f, y + h.height - 0.15f, -0.5f * h.depth });
        if (volume < 0.02f || tunes_->Tune() < 0 || distance(speaker) > 24.0f) {
            rt_.Kill(l.music, 0.2f);
            l.music = 0u;
            continue;
        }
        const int stop = t < h.ArrivesAt(1) ? 0 : 1;
        const float since = t - h.ArrivesAt(stop), open = std::clamp(since < h.open_s ? since / h.open_s : 2.0f - since / h.open_s, 0.0f, 1.0f);
        const Vec3 at = ears_ - h.frame.translation_part();
        const float right = dot(at, h.frame.right_axis()), up = dot(at, h.frame.up_axis()) - y, ahead = dot(at, h.frame.forward_axis());
        const bool inside = std::fabs(right) < h.half_width && up > -0.3f && up < h.height && ahead < 0.1f && ahead > -h.depth;
        // More than a wall takes from other sounds: next to nothing of the treble gets through the doors
        const float muffled = inside ? 0.0f : lerp(1.8f, 0.15f + 0.6f * blocked({ speaker.x, speaker.y - 1.1f, speaker.z }), open);
        const float gain = 20.0f * std::log10(volume) - (inside ? 0.0f : lerp(9.0f, 0.0f, open)), pitch = 0.3f + 0.7f * pace;
        if (l.music != 0u && rt_.Playing(l.music)) {
            rt_.Move(l.music, speaker, {});
            rt_.SetGain(l.music, gain);
            rt_.SetPitch(l.music, pitch);
            rt_.SetOcclusion(l.music, muffled);
        } else if (tunes_->Left() > 0.3f) {
            TcPlay p;
            p.asset = tunes_->Asset();
            p.wave = tunes_->Wave();
            p.variation = tunes_->Tune();
            p.from_s = tunes_->At();
            p.pos = speaker;
            p.gain_db = gain;
            p.pitch = pitch;
            p.occlusion = muffled;
            p.tag = TcName("tag/world");
            l.music = rt_.Start(p);
        }
    }
}

} // namespace turncoat::audio

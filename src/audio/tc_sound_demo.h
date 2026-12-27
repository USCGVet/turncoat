#pragma once

#include "../core/types.h"

#include <iosfwd>
#include <string>
#include <vector>

namespace turncoat::assets { class TcSoundLibrary; }

namespace turncoat::audio {

// Plays through everything TcMetroAudio can do, without a battle (--sound-demo).
class TcSoundDemo {
public:
    // part: "all" or the name of one of the parts below.
    TcSoundDemo(const assets::TcSoundLibrary& lib, const std::string& part);

    // Adds what happens in the next dt seconds around the camera of `f`.
    void Step(float dt, RenderFrameData& f);
    // Name of the part that is playing; empty before the first and after the last one.
    const std::string& Part() const { return part_; }
    bool Done() const { return at_ >= order_.size(); }
    static std::vector<std::string> Parts();

private:
    const assets::TcSoundLibrary& lib_;
    std::vector<size_t> order_;
    size_t at_ = 0;
    float t_ = 0.0f;                // in this part
    float wait_ = 1.0f;
    std::string part_;
    Vec3 grenade_{}, grenade_vel_{};
    float phase_ = 0.0f;
};

// What the simulation reports in this frame, one line each, to compare with the recordings that were started.
void LogTcReports(std::ostream& log, double now, const assets::TcSoundLibrary& lib, const RenderFrameData& f);

} // namespace turncoat::audio

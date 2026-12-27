#include "tc_menu_sounds.h"

#include "tc_sound_runtime.h"
#include "tc_sound_store.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace turncoat::audio {

std::array<WavSoundData, 3> RenderTcMenuSounds() {
    std::array<WavSoundData, 3> out;
    assets::TcSoundLibrary lib;
    if (!lib.Load("MP_Subway")) return out;                         // the sounds of the menus are the same on every map
    static constexpr const char* kSounds[] = {"sound/ui/frontend/ui_frontend_navigate_highlight", "sound/ui/frontend/ui_frontend_navigate_select",
                                              "sound/ui/frontend/ui_frontend_navigate_page_swap"};
    for (size_t i = 0u; i < out.size(); ++i) {
        TcPlay play;
        play.asset = lib.Find(kSounds[i]);
        play.at_ears = true;
        if (play.asset < 0) continue;
        TcSoundStore store(lib);
        store.Prepare(play.asset, true);
        store.Flush();
        TcSoundRuntime runtime(lib, store, 1u);
        runtime.Start(play);
        std::vector<float> mix(static_cast<size_t>(TcSoundRuntime::kRate) * 2u * 2u);
        runtime.Render(mix.data(), static_cast<int>(mix.size() / 2u));
        while (!mix.empty() && std::fabs(mix.back()) < 0.0002f) mix.pop_back();
        std::vector<int16_t> samples(mix.size() / 2u * 2u);
        for (size_t s = 0u; s < samples.size(); ++s) samples[s] = static_cast<int16_t>(std::lround(std::clamp(mix[s], -1.0f, 1.0f) * 32767.0f));
        WavSoundData& wav = out[i];
        wav.name = kSounds[i];
        wav.channels = 2u;
        wav.sample_rate = static_cast<uint32_t>(TcSoundRuntime::kRate);
        wav.pcm_data.resize(samples.size() * sizeof(int16_t));
        if (!samples.empty()) std::memcpy(wav.pcm_data.data(), samples.data(), wav.pcm_data.size());
    }
    return out;
}

} // namespace turncoat::audio

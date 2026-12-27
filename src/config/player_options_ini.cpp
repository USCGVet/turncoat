#include "player_options_ini.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>

namespace turncoat {
namespace {

struct Row {
    const char* name;
    float least, most;
    bool whole; // no digits after the point
    float (*get)(const OptionsState&);
    void (*set)(OptionsState&, float);
};

constexpr float Number(bool b) { return b ? 1.0f : 0.0f; }
constexpr float Number(Quality q) { return static_cast<float>(q); }
constexpr Quality Level(float v) { return static_cast<Quality>(static_cast<int>(v)); }
// 1, 2, 4, 8 or 16
uint8_t Power(float v) {
    uint8_t n = 16u;
    while (n > 1u && static_cast<float>(n) > v) n = static_cast<uint8_t>(n / 2u);
    return n;
}

template <typename T, size_t N> constexpr float Last(const T (&)[N]) { return static_cast<float>(N - 1u); }

using O = OptionsState;
constexpr Row kRows[] = {
    {"field_of_view", kFovLeast, kFovMost, true, [](const O& o) { return static_cast<float>(o.picture.field_of_view); }, [](O& o, float v) { o.picture.field_of_view = static_cast<uint8_t>(v); }},
    {"brightness", 0.0f, 1.0f, false, [](const O& o) { return o.picture.brightness; }, [](O& o, float v) { o.picture.brightness = v; }},
    {"motion_blur", 0.0f, 1.0f, false, [](const O& o) { return o.picture.motion_blur; }, [](O& o, float v) { o.picture.motion_blur = v; }},
    {"vertical_sync", 0.0f, 1.0f, true, [](const O& o) { return Number(o.picture.vertical_sync); }, [](O& o, float v) { o.picture.vertical_sync = v > 0.5f; }},
    {"width", 0.0f, 16384.0f, true, [](const O& o) { return static_cast<float>(o.picture.width); }, [](O& o, float v) { o.picture.width = static_cast<uint16_t>(v); }},
    {"height", 0.0f, 16384.0f, true, [](const O& o) { return static_cast<float>(o.picture.height); }, [](O& o, float v) { o.picture.height = static_cast<uint16_t>(v); }},
    {"colorblind", 0.0f, 1.0f, true, [](const O& o) { return Number(o.picture.colorblind); }, [](O& o, float v) { o.picture.colorblind = v > 0.5f; }},
    {"map_opacity", 0.0f, 1.0f, false, [](const O& o) { return o.picture.map_opacity; }, [](O& o, float v) { o.picture.map_opacity = v; }},
    {"net_smoothing", 0.0f, 1.0f, false, [](const O& o) { return o.picture.net_smoothing; }, [](O& o, float v) { o.picture.net_smoothing = v; }},
    {"key_hints", 0.0f, 1.0f, true, [](const O& o) { return Number(o.picture.key_hints); }, [](O& o, float v) { o.picture.key_hints = v > 0.5f; }},
    {"reload_hint", 0.0f, 1.0f, true, [](const O& o) { return Number(o.picture.reload_hint); }, [](O& o, float v) { o.picture.reload_hint = v > 0.5f; }},
    {"hud_shake", 0.0f, 1.0f, true, [](const O& o) { return Number(o.picture.hud_shake); }, [](O& o, float v) { o.picture.hud_shake = v > 0.5f; }},
    {"shadow_quality", 0.0f, 3.0f, true, [](const O& o) { return Number(o.picture.shadows); }, [](O& o, float v) { o.picture.shadows = Level(v); }},
    {"effects_quality", 0.0f, 3.0f, true, [](const O& o) { return Number(o.picture.effects); }, [](O& o, float v) { o.picture.effects = Level(v); }},
    {"terrain_decoration", 0.0f, 3.0f, true, [](const O& o) { return Number(o.picture.decoration); }, [](O& o, float v) { o.picture.decoration = Level(v); }},
    {"mesh_quality", 0.0f, 3.0f, true, [](const O& o) { return Number(o.picture.meshes); }, [](O& o, float v) { o.picture.meshes = Level(v); }},
    {"anisotropic_filter", 1.0f, 16.0f, true, [](const O& o) { return static_cast<float>(o.picture.anisotropic); }, [](O& o, float v) { o.picture.anisotropic = Power(v); }},
    {"ambient_occlusion", 0.0f, 1.0f, true, [](const O& o) { return Number(o.picture.ambient_occlusion); }, [](O& o, float v) { o.picture.ambient_occlusion = v > 0.5f; }},
    {"zoom_toggles", 0.0f, 1.0f, true, [](const O& o) { return Number(o.handling.zoom_toggles); }, [](O& o, float v) { o.handling.zoom_toggles = v > 0.5f; }},
    {"steady_scope_toggles", 0.0f, 1.0f, true, [](const O& o) { return Number(o.handling.breath_toggles); }, [](O& o, float v) { o.handling.breath_toggles = v > 0.5f; }},
    {"look_inverted", 0.0f, 1.0f, true, [](const O& o) { return Number(o.handling.look_inverted); }, [](O& o, float v) { o.handling.look_inverted = v > 0.5f; }},
    {"flight_inverted", 0.0f, 1.0f, true, [](const O& o) { return Number(o.handling.flight_inverted); }, [](O& o, float v) { o.handling.flight_inverted = v > 0.5f; }},
    {"c4_as_in_tc", 0.0f, 1.0f, true, [](const O& o) { return Number(o.handling.c4_as_in_tc); }, [](O& o, float v) { o.handling.c4_as_in_tc = v > 0.5f; }},
    {"ai_door", 0.0f, 2.0f, true, [](const O& o) { return static_cast<float>(o.ai.door); }, [](O& o, float v) { o.ai.door = static_cast<AiDoor>(static_cast<int>(v)); }},
    {"ai_port", 1024.0f, 65535.0f, true, [](const O& o) { return static_cast<float>(o.ai.port); }, [](O& o, float v) { o.ai.port = static_cast<uint16_t>(v); }},
    {"ai_mind", 0.0f, Last(kAiMinds), true, [](const O& o) { return static_cast<float>(o.ai.mind); }, [](O& o, float v) { o.ai.mind = static_cast<uint8_t>(v); }},
    {"ai_effort", 0.0f, Last(kAiEfforts), true, [](const O& o) { return static_cast<float>(o.ai.effort); }, [](O& o, float v) { o.ai.effort = static_cast<uint8_t>(v); }},
    {"ai_job", 0.0f, Last(kAiJobs), true, [](const O& o) { return static_cast<float>(o.ai.job); }, [](O& o, float v) { o.ai.job = static_cast<uint8_t>(v); }},
    {"ai_commander", 0.0f, 1.0f, true, [](const O& o) { return Number(o.ai.commander); }, [](O& o, float v) { o.ai.commander = v > 0.5f; }},
    {"ai_dollars", 1.0f, 100.0f, true, [](const O& o) { return static_cast<float>(o.ai.dollars); }, [](O& o, float v) { o.ai.dollars = static_cast<uint8_t>(v); }},
    {"vehicle_mouse", 0.1f, 5.0f, false, [](const O& o) { return o.handling.vehicle_sensitivity; }, [](O& o, float v) { o.handling.vehicle_sensitivity = v; }},
};

} // namespace

std::string PlayerOptionsToIni(const OptionsState& options) {
    std::string out;
    for (const Row& r : kRows) {
        char line[64];
        std::snprintf(line, sizeof(line), r.whole ? "%s=%.0f\n" : "%s=%.4f\n", r.name, static_cast<double>(std::clamp(r.get(options), r.least, r.most)));
        out += line;
    }
    return out;
}

bool PlayerOptionFromIni(OptionsState& options, std::string_view name, std::string_view value) {
    for (const Row& r : kRows) {
        if (name != r.name) continue;
        float v = 0.0f;
        const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), v);
        if (error == std::errc{} && end != value.data() && std::isfinite(v)) r.set(options, std::clamp(v, r.least, r.most));
        return true;
    }
    return false;
}

} // namespace turncoat

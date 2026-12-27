#pragma once

// COLORBLIND SUPPORT of the options: enemies in red instead of orange, the squad in yellow instead of green, friends keep
// their blue. TC has colours of its own for this, but only inside its program, so these were chosen by measure: the two
// closest of the three are 24 to 27 apart (CIEDE2000, normal sight and the three kinds of dichromacy) instead of 3 to 10.

#include "math.h"

#include <algorithm>

namespace turncoat {

inline bool& TcColorblindOn() { static bool on = false; return on; }

// The same brightness in another hue: `pure` is that hue at its strongest.
inline Vec4 TcInHue(const Vec4& c, const Vec3& pure, float stronger, float brighter) {
    const float most = std::max({c.x, c.y, c.z}), least = std::min({c.x, c.y, c.z});
    if (most <= 0.0f) return c;
    const float s = std::min(1.0f, (most - least) / most * stronger);
    const float v = std::min(1.0f, most * (1.0f + (brighter - 1.0f) * s));
    return {v * (1.0f - s + s * pure.x), v * (1.0f - s + s * pure.y), v * (1.0f - s + s * pure.z), c.w};
}

inline Vec4 TcEnemyTint(const Vec4& usual) { return TcColorblindOn() ? TcInHue(usual, {1.0f, 0.0f, 0.0f}, 2.5f, 1.0f) : usual; }
inline Vec4 TcSquadTint(const Vec4& usual) { return TcColorblindOn() ? TcInHue(usual, {1.0f, 1.0f, 0.0f}, 2.0f, 1.15f) : usual; }

} // namespace turncoat

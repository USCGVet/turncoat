#include "tc_hud.h"

#include "tc_hud_util.h"

#include "../core/tc_ui_names.h"
#include "../core/tc_wheels.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

// TC's display inside a vehicle: how it is, who sits where, the weapons of the player's seat and what they point at.
// Which seat has what is TcWheelHud's business.

namespace turncoat::render {

using namespace tchud;
using Kind = TcWheelGun::Kind;

namespace {

const char* PictureOf(const TcWheelHud::Gun& g) {
    switch (static_cast<Kind>(g.kind)) {
    case Kind::Shell: return g.magazine > 1 ? "vehicleaccessory/he_ammo" : "vehicleaccessory/apfsds-t";
    case Kind::Rockets: return "vehicleaccessory/rocketpod";
    case Kind::Missile: return g.guided ? "vehicleaccessory/sidewinder" : "vehicleaccessory/atgm";
    default: return g.heavy ? "vehicleaccessory/coaxhmg" : "vehicleaccessory/coaxmg";
    }
}

const char* NameOf(const TcWheelHud::Gun& g) {
    switch (static_cast<Kind>(g.kind)) {
    case Kind::Shell: return g.magazine > 1 ? "CANNON" : "MAIN GUN";
    case Kind::Rockets: return "ROCKETS";
    case Kind::Missile: return "MISSILE";
    default: return "MACHINE GUN";
    }
}

} // namespace

// Bottom right, where the soldier's own ammunition and health are when on foot
void TcHud::WheelPanel(const RenderFrameData& f) {
    const TcWheelHud& w = f.hud.tc.wheel;
    TiltRight(R(1194.0f), B(669.0f));
    const TcWheelHud::Gun* gun = nullptr;
    for (const TcWheelHud::Gun& g : w.guns) if (g.in_hand) gun = &g;

    // Rounds, or how hot it is
    if (gun) {
        Glass(R(1093.0f), B(627.0f), U(187.0f), U(80.0f), 1.0f, true);
        char t[16];
        const bool loads = gun->reload01 >= 0.0f;
        if (gun->rounds >= 0) {
            std::snprintf(t, sizeof(t), "%d", loads ? 0 : gun->rounds);
            TcTextStyle big = St(loads || gun->rounds == 0 ? TcLook::Warning : TcLook::Hud, TcFace::HudMedium, 43.0f);
            big.glow.blur = 10.0f;
            big.glow.strength = 1.5f;
            c_.Text(R(1190.0f), B(671.7f), big, t, 2);
            c_.Text(R(1196.0f), B(669.0f), St(TcLook::Hud, TcFace::HudMedium, 18.0f), "/");
            std::snprintf(t, sizeof(t), "%d", gun->magazine);
            c_.Text(R(1246.0f), B(670.8f), St(TcLook::Hud, TcFace::HudMedium, 21.0f), t, 2);
        } else if (gun->heat01 >= 0.0f) {
            const float h = Sat(gun->heat01), x = R(1106.0f), y = B(650.0f), wide = U(146.0f), tall = U(13.0f);
            const bool blink = gun->jammed && Blink(4.0f);
            c_.Rect(x, y, wide, tall, {0.18f, 0.40f, 0.47f, 0.35f});
            const Vec4 cold = Rgb(174, 234, 248, 0.95f), hot = Rgb(255, 86, 40, 0.98f);
            const Vec4 now = gun->jammed ? hot : lerp(cold, hot, Sat((h - 0.45f) / 0.45f));
            c_.Rect(x, y, wide * h, tall, blink ? Fade(now, 0.4f) : now);
            for (int k = 1; k < 10; ++k) c_.Rect(x + wide * 0.1f * static_cast<float>(k), y, std::max(1.0f, U(1.2f)), tall, {0.0f, 0.05f, 0.08f, 0.6f});
            c_.Text(x, y - U(5.0f), St(gun->jammed ? TcLook::Warning : TcLook::Dim, TcFace::MenuMedium, 14.0f), gun->jammed ? "OVERHEATED" : "HEAT");
        }
        c_.Text(R(1106.0f), B(696.0f), St(TcLook::Hud, TcFace::MenuMedium, 15.0f), NameOf(*gun));
        if (loads) {
            const float wide = U(88.0f), x = R(1172.0f), y = B(688.0f);
            c_.Rect(x, y, wide, U(4.0f), {0.18f, 0.40f, 0.47f, 0.45f});
            c_.Rect(x - U(1.0f), y - U(1.0f), wide * Sat(gun->reload01) + U(2.0f), U(6.0f), {0.20f, 0.60f, 0.95f, 0.30f});
            c_.Rect(x, y, wide * Sat(gun->reload01), U(4.0f), {0.90f, 0.98f, 1.0f, 0.95f});
        }
    }

    // The other weapons of the seat and its countermeasure, left of that
    const float x = R(1080.0f);
    float y = B(692.0f);
    if (w.counter != 0u) {
        const int image = PersistencePicture(w.counter == 1u ? "vehicleaccessory/flare" : "vehicleaccessory/smoke");
        const bool ready = w.counter01 >= 1.0f;
        const float pw = U(68.0f), ph = U(17.0f);
        if (image >= 0) c_.Picture(image, x - pw, y - ph * 0.5f, pw, ph, ready ? Vec4{1.9f, 2.2f, 2.4f, 0.95f} : Vec4{1.0f, 1.2f, 1.3f, 0.45f});
        c_.Rect(x - pw, y + U(10.0f), pw, U(2.5f), {0.18f, 0.40f, 0.47f, 0.45f});
        c_.Rect(x - pw, y + U(10.0f), pw * Sat(w.counter01), U(2.5f), ready ? Rgb(174, 234, 248, 0.95f) : Rgb(255, 196, 120, 0.9f));
        c_.Text(x - pw - U(8.0f), y + U(5.0f), St(TcLook::Dim, TcFace::HudMedium, 14.0f), OwnKey("X"), 2);
        y -= U(30.0f);
    }
    for (size_t k = w.guns.size(); k-- > 0u;) {
        const TcWheelHud::Gun& g = w.guns[k];
        const int image = PersistencePicture(PictureOf(g));
        const float pw = U(84.0f), ph = U(21.0f), a = g.in_hand ? 1.0f : 0.62f;
        if (image >= 0) c_.Picture(image, x - pw, y - ph * 0.5f, pw, ph, g.in_hand ? Vec4{2.0f, 2.3f, 2.5f, a} : Vec4{1.4f, 1.7f, 1.9f, a});
        else c_.Text(x, y + U(5.0f), St(g.in_hand ? TcLook::Hud : TcLook::Dim, TcFace::MenuMedium, 14.0f), NameOf(g), 2);
        const char key[2] = {static_cast<char>('1' + std::min<size_t>(k, 8u)), '\0'};
        c_.Text(x - pw - U(8.0f), y + U(5.0f), St(g.in_hand ? TcLook::Hud : TcLook::Dim, TcFace::HudMedium, 14.0f, a), key, 2);
        if (g.reload01 >= 0.0f && !g.in_hand) c_.Rect(x - pw, y + U(11.0f), pw * Sat(g.reload01), U(2.0f), Rgb(255, 196, 120, 0.9f));
        y -= U(28.0f);
    }
    c_.ClearTilt();

    // Its health. Below the mark it is disabled and burns
    TiltRight(R(1193.0f), B(605.0f));
    Glass(R(1093.0f), B(583.0f), U(175.0f), U(40.0f), 1.0f, true);
    const float hp = Sat(w.health01), bx = R(1101.0f), bw = U(98.0f), by = B(597.0f), bh = U(12.0f);
    const bool low = w.disabled || hp <= w.disabled_at;
    const Vec4 fill = low ? (Blink(2.0f) ? Rgb(255, 86, 40, 0.98f) : Rgb(255, 140, 60, 0.95f)) : (w.mended ? Rgb(170, 255, 170, 0.98f) : Rgb(174, 234, 248, 0.95f));
    c_.Rect(bx, by, bw, bh, {0.18f, 0.40f, 0.47f, 0.35f});
    c_.Rect(bx, by, bw * hp, bh, fill);
    c_.Rect(bx + bw * w.disabled_at - U(0.8f), by - U(3.0f), std::max(1.0f, U(1.6f)), bh + U(6.0f), Rgb(255, 196, 120, 0.9f));
    char t[24];
    const TcLook look = low ? TcLook::Warning : TcLook::Hud;
    std::snprintf(t, sizeof(t), "%d", static_cast<int>(std::ceil(hp * 100.0f)));
    c_.Text(R(1247.0f), B(611.0f), St(look, TcFace::HudMedium, 21.0f), t, 2);
    c_.Text(R(1250.0f), B(611.0f), St(look, TcFace::HudMedium, 16.0f), "%");
    c_.Icon(c_.SpriteId(TcWheelIcon(w.armour)), R(1105.0f), B(568.0f), 0.62f, {1.0f, 1.0f, 1.0f, 0.95f});
    c_.Text(R(1262.0f), B(574.0f), St(TcLook::Hud, TcFace::MenuMedium, 17.0f), Upper(w.name), 2);

    // Who sits where
    float sy = B(546.0f);
    for (size_t k = w.seats.size(); k-- > 0u;) {
        const TcWheelHud::Seat& s = w.seats[k];
        static constexpr const char* kSides[4] = {"neutral", "friend", "squad", "squad"};
        static constexpr const char* kRoles[3] = {"driver", "turret", "idle"};
        const std::string icon = std::string("iconsingame/mc_iconhudvehiclefriend/") + kSides[s.who & 3u] + kRoles[std::min<uint32_t>(s.role, 2u)];
        const bool you = s.who == 3u, free = s.who == 0u;
        const float a = free ? 0.45f : 1.0f;
        c_.Icon(c_.SpriteId(icon.c_str()), R(1252.0f), sy - U(4.5f), 0.9f, {1.0f, 1.0f, 1.0f, a});
        const TcLook who = you ? TcLook::Hud : (s.who == 2u ? TcLook::Squad : TcLook::Friend);
        c_.Text(R(1238.0f), sy, St(free ? TcLook::Dim : who, TcFace::MenuMedium, 14.0f, a), free ? std::string("FREE") : Upper(s.name), 2);
        std::snprintf(t, sizeof(t), "F%zu", k + 1u);
        c_.Text(R(1272.0f), sy, St(you ? TcLook::Hud : TcLook::Dim, TcFace::HudMedium, 11.0f, 0.9f), t, 1);
        sy -= U(17.0f);
    }
    c_.ClearTilt();
}

// The sign of its kind over a vehicle, with its name and state for whoever looks at it. Empty ones have none
void TcHud::WheelMark(const RenderFrameData& f, const WorldIffMarker& m) {
    size_t k = 0u;
    while (k < f.vehicles.size() && (f.vehicles[k].pos.x != m.world_pos.x || f.vehicles[k].pos.z != m.world_pos.z)) ++k;
    if (k >= f.vehicles.size() || k >= f.hud.tc.wheel_kinds.size() || f.vehicles[k].team == 0) return;
    float x = 0.0f, y = 0.0f;
    if (!Project(m.world_pos, x, y)) return;
    const float alpha = m.is_enemy ? Sat((m.spot_timer - 1.0f) / 0.6f) : (scoped_ ? 0.4f : 0.85f); // its last second is for the map only
    if (alpha <= 0.01f) return;
    const Vec4 c = m.is_enemy ? TcEnemyTint(Rgb(255, 130, 60, alpha)) : Rgb(130, 205, 255, alpha);
    c_.Icon(c_.SpriteId(TcWheelIcon(f.hud.tc.wheel_kinds[k])), x, y, 0.58f * (m.is_enemy ? 1.0f + 0.7f * Sat(1.0f - m.spot_age / 0.22f) : 1.0f), m.is_enemy ? OnBlueSign(c) : Vec4{ 1.0f, 1.0f, 1.0f, alpha });
    const float dx = x - w_ * 0.5f, dy = y - h_ * 0.5f;
    if (dx * dx + dy * dy > U(70.0f) * U(70.0f) || !m.los_visible) return;
    const float wide = U(46.0f);
    c_.Text(x, y - U(12.0f), St(m.is_enemy ? TcLook::Enemy : TcLook::Friend, TcFace::MenuMedium, 13.0f, alpha), m.tag, 1);
    if (m.is_enemy) return;
    if (m.name[0] != '\0') c_.Text(x, y - U(26.0f), St(TcLook::Friend, TcFace::MenuMedium, 13.0f, alpha), m.name, 1); // a person sits in it
    c_.Rect(x - wide * 0.5f, y + U(11.0f), wide, U(2.5f), { 0.0f, 0.05f, 0.08f, 0.5f * alpha });
    c_.Rect(x - wide * 0.5f, y + U(11.0f), wide * Sat(m.hp_frac), U(2.5f), c);
}

// What the weapon in use points at, what a missile is locked on to, and what comes for the vehicle
void TcHud::WheelSight(const RenderFrameData& f) {
    const TcWheelHud& w = f.hud.tc.wheel;
    const Vec4 ink = Rgb(190, 238, 250, 0.92f), dark{0.0f, 0.05f, 0.08f, 0.45f};
    const float thin = std::max(1.0f, U(1.6f));
    const auto bar = [&](float x, float y, float bw, float bh) { // with a dark edge, to be seen in front of the sky
        c_.Rect(x - 1.0f, y - 1.0f, bw + 2.0f, bh + 2.0f, dark);
        c_.Rect(x, y, bw, bh, ink);
    };
    const TcWheelHud::Gun* gun = nullptr;
    for (const TcWheelHud::Gun& g : w.guns) if (g.in_hand) gun = &g;
    float cx = w_ * 0.5f, cy = h_ * 0.5f;
    const bool seen = !w.aims || (w.seat != 0u && !w.third_person) || Project(w.aim_at, cx, cy);
    if (seen && gun) {
        const Kind kind = static_cast<Kind>(gun->kind);
        const float a = gun->reload01 >= 0.0f || gun->jammed ? 0.45f : 1.0f;
        c_.Disc(cx, cy, std::max(1.8f, U(2.6f)), dark);
        c_.Disc(cx, cy, std::max(1.2f, U(1.7f)), Fade(ink, a));
        if (kind == Kind::Shell) { // a tank's: the horizon left and right, the drop below
            for (const float s : {-1.0f, 1.0f}) {
                bar(cx + s * U(34.0f) - U(16.0f), cy - thin * 0.5f, U(32.0f), thin);
                bar(cx + s * U(50.0f) - thin * 0.5f, cy, thin, U(7.0f));
            }
            for (int k = 1; k <= 3; ++k) bar(cx - U(9.0f - 2.0f * static_cast<float>(k)), cy + U(13.0f * static_cast<float>(k)), U(18.0f - 4.0f * static_cast<float>(k)), thin);
            char t[16];
            if (w.aim_m > 1.0f && w.aim_m < 480.0f) {
                std::snprintf(t, sizeof(t), "%d M", static_cast<int>(w.aim_m));
                c_.Text(cx + U(58.0f), cy + U(20.0f), St(TcLook::Hud, TcFace::HudMedium, 14.0f), t);
            }
        } else if (kind == Kind::Rockets) {
            c_.Ring(cx, cy, U(21.0f), U(22.8f), 0.0f, 1.0f, Fade(ink, a));
            for (const float s : {-1.0f, 1.0f}) bar(cx + s * U(28.0f) - U(5.0f), cy - thin * 0.5f, U(10.0f), thin);
        } else if (kind == Kind::Missile) {
            const float r = U(46.0f), arm = U(13.0f);
            for (const float sx : {-1.0f, 1.0f}) for (const float sy : {-1.0f, 1.0f}) {
                bar(sx < 0.0f ? cx - r : cx + r - arm, cy + sy * r - thin * 0.5f, arm, thin);
                bar(cx + sx * r - thin * 0.5f, sy < 0.0f ? cy - r : cy + r - arm, thin, arm);
            }
        } else {
            const float gap = std::max(U(7.0f), std::tan(deg_to_rad(std::min(w.spread_deg, 20.0f))) * fov_y_), len = U(9.0f);
            bar(cx - gap - len, cy - thin * 0.5f, len, thin);
            bar(cx + gap, cy - thin * 0.5f, len, thin);
            bar(cx - thin * 0.5f, cy + gap, thin, len);
            if (w.air) bar(cx - thin * 0.5f, cy - gap - len, thin, len);
        }
        if (gun->reload01 >= 0.0f) c_.Ring(cx, cy, U(11.0f), U(13.4f), 0.0f, Sat(gun->reload01), Rgb(174, 234, 248, 0.9f));
        else if (gun->heat01 > 0.35f) c_.Ring(cx, cy, U(11.0f), U(13.4f), 0.0f, Sat(gun->heat01), gun->jammed ? Rgb(255, 86, 40, 0.95f) : Rgb(255, 196, 120, 0.8f));
    }

    // The hull below the view, so that one knows which way it drives
    if (!w.air && std::fabs(w.turret) > 0.05f && !w.third_person && w.seat == 0u) {
        const float mx = C(640.0f), my = B(668.0f), a = -w.turret, sn = std::sin(a), cs = std::cos(a);
        const auto at = [&](float px, float py) { return Vec2{mx + U(px * cs - py * sn), my + U(px * sn + py * cs)}; };
        const Vec2 c[4] = {at(-9.0f, -15.0f), at(9.0f, -15.0f), at(9.0f, 15.0f), at(-9.0f, 15.0f)};
        for (int k = 0; k < 4; ++k) c_.Line(c[k].x, c[k].y, c[(k + 1) & 3].x, c[(k + 1) & 3].y, k == 0 ? U(3.2f) : U(1.6f), Fade(ink, 0.85f));
        c_.Line(mx, my, mx, my - U(22.0f), U(2.6f), ink);
        c_.Disc(mx, my, U(5.0f), ink);
    }
    if (w.air) {
        char t[24];
        std::snprintf(t, sizeof(t), "%d", static_cast<int>(w.speed_kmh));
        c_.Text(C(510.0f), M(366.0f), St(TcLook::Hud, TcFace::HudMedium, 21.0f), t, 2);
        c_.Text(C(510.0f), M(382.0f), St(TcLook::Dim, TcFace::MenuMedium, 12.0f), "KM/H", 2);
        std::snprintf(t, sizeof(t), "%d", static_cast<int>(w.alt_m));
        c_.Text(C(770.0f), M(366.0f), St(w.alt_m < 25.0f && w.seat == 0u ? TcLook::Warning : TcLook::Hud, TcFace::HudMedium, 21.0f), t);
        c_.Text(C(770.0f), M(382.0f), St(TcLook::Dim, TcFace::MenuMedium, 12.0f), "ALTITUDE M");
    }

    float x = 0.0f, y = 0.0f;
    if (w.lock01 > 0.0f && Project(w.lock_at, x, y)) {
        const bool locked = w.lock01 >= 1.0f;
        const float frame = std::fmod(time_ * 30.0f, 12.0f);
        c_.Icon(locked ? "trackingandlockingmanager/#9" : "trackingandlockingmanager/#6", x, y, 1.0f, {1.0f, 1.0f, 1.0f, locked || frame < 5.0f ? 0.8f : frame < 6.0f ? 0.38f : 0.10f});
        c_.Text(x, y + U(42.0f), St(locked ? TcLook::Warning : TcLook::Hud, TcFace::MenuMedium, 15.0f), locked ? "LOCKED" : "LOCKING", 1);
    }
    const auto says = [&](const char* text, float at, float hz) {
        if (!Blink(hz)) return;
        const TcTextStyle st = St(TcLook::Warning, TcFace::MenuMedium, 25.0f);
        const float half = c_.TextWidth(st, text) * 0.5f + U(22.0f), tx = C(640.0f), ty = M(at);
        const Vec4 back{0.38f, 0.02f, 0.0f, 0.5f};
        c_.GradientH(tx - half, ty - U(17.0f), half, U(34.0f), Fade(back, 0.1f), back);
        c_.GradientH(tx, ty - U(17.0f), half, U(34.0f), back, Fade(back, 0.1f));
        c_.Text(tx, ty + st.size * 0.357f, st, text, 1);
    };
    if (w.warning == 2u) says("INCOMING MISSILE", 236.0f, 5.0f);
    else if (w.warning == 1u) says("ENEMY LOCK", 236.0f, 2.5f);
    if (w.disabled || w.health01 <= w.disabled_at) says("VEHICLE DISABLED", 470.0f, 1.4f);
}

} // namespace turncoat::render

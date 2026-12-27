#include "tc_menu_rules.h"

#include "tc_menu_pen.h"

#include <algorithm>

namespace turncoat::ui {
namespace {

constexpr float kX = 96.0f, kW = 1088.0f, kFrom = kX + 464.0f, kTo = kX + kW - 10.0f; // as the options page has it
constexpr float kRow = 23.0f, kStep = 24.5f, kBase = 17.0f;

// What it is about, in one or two lines
const char* About(TcRule r) {
    switch (r) {
    case TcRule::FriendlyFire:    return "Bullets, grenades and knives hurt your own side as well. The others look out for you, most of the time. Look out for them.";
    case TcRule::KickIdle:        return "Whoever does nothing at all for so long is sent back to the menu.";
    case TcRule::TeamBalance:     return "The bots fill up both sides anyway, so this changes nothing here.";
    case TcRule::KickTeamKills:   return "Shoot so many of your own in one round and you are thrown out. Bots are never thrown out.";
    case TcRule::BanKicks:        return "Nobody is banned here, so this changes nothing.";
    case TcRule::Vehicles:        return "Tanks, jeeps, boats and aircraft on the maps of Turncoat. The maps of Turncoat that are here have none.";
    case TcRule::VehicleCam:      return "Vehicles can be seen from outside as well, with the camera key. Without it their crews see only what is in front of them.";
    case TcRule::Regeneration:    return "Wounds heal by themselves after a while. Without it only medics and their crates help.";
    case TcRule::LeaderSpawn:     return "Squads come back beside their leader only. You lead yours: the others find you, you start at a flag, the base or a beacon.";
    case TcRule::Minimap:         return "The small map at the lower left. The large one stays.";
    case TcRule::Hud:             return "Crosshair, hit marker, health and ammunition. Tickets, flags, squad and messages stay.";
    case TcRule::MinimapSpotting: return "Spotted enemies show on the maps.";
    case TcRule::Spotting3d:      return "Spotted enemies carry a mark over their heads.";
    case TcRule::KillCam:         return "Who got you, with what, and how much health was left. Without it you see neither the card nor whoever it was.";
    case TcRule::NameTags:        return "Names over everybody's heads, your own side's too. Without them you must look somebody in the face, and nobody knows your spy.";
    case TcRule::RespawnTime:     return "How long you wait before you can come back.";
    case TcRule::ManDownTime:     return "How long you can be saved after going down.";
    case TcRule::Health:          return "How much everybody can take.";
    case TcRule::BulletDamage:    return "How hard bullets hit. Grenades, rockets and knives stay as they are.";
    default:                       return "";
    }
}

bool ChangesNothing(TcRule r) { return r == TcRule::TeamBalance || r == TcRule::BanKicks; }

std::string ValueOf(TcRule r, int v) {
    const TcRuleInfo& k = InfoOf(r);
    if (k.most == 1u) return v != 0 ? "ON" : "OFF";
    if (k.counts) return std::to_string(v) + " %";
    return v == 0 ? "NEVER" : std::to_string(v);
}

} // namespace

std::string TcPresetName(TcPreset preset) {
    switch (preset) {
    case TcPreset::Hardcore:     return Txt("ID_M_HARDCORE", "HARDCORE");
    case TcPreset::InfantryOnly: return "INFANTRY ONLY";
    case TcPreset::Custom:       return Txt("ID_M_OPTIONS_CUSTOM", "CUSTOM");
    default:                      return Txt("ID_M_NORMAL", "NORMAL");
    }
}

void TcRulePage::Keep(const TcServerRules& now) {
    if (PresetOf(now) != TcPreset::Custom) return;
    own_ = now;
    has_own_ = true;
}

void TcRulePage::Choose(TcServerRules& s, TcPreset preset) const {
    if (preset != TcPreset::Custom) s.Take(preset);
    else if (has_own_) s = own_;
}

void TcRulePage::Step(TcServerRules& s, int go) const {
    const int n = has_own_ ? 4 : 3, at = static_cast<int>(PresetOf(s));
    Choose(s, static_cast<TcPreset>((at + go + n) % n));
}

void TcRulePage::Show(TcPen& p, float y, float foot, TcServerRules& s, bool may_change) {
    if (may_change) Keep(s);
    constexpr int kLines = static_cast<int>(kTcRules) + 1;
    if (!may_change) row = -1;
    else if (p.in.step_y != 0) row = (row < 0 ? (p.in.step_y > 0 ? 0 : kLines - 1) : (row + p.in.step_y + kLines) % kLines);
    const char* about = may_change ? "What differs from NORMAL is orange. Change one of the settings, and the server is a CUSTOM one." : "What differs from NORMAL is orange.";
    const auto line = [&](int at, const char* name, bool grey) {
        const bool hot = p.Hot(kX, y, kW, kRow), on = at == row;
        p.Row(kX, y, kW, kRow, false, hot || on);
        if (on) p.Rect(kX, y, 3.0f, kRow, Rgb(255, 146, 43));
        p.Bold(kX + 10.0f, y + kBase, name, 16.0f, grey ? TcLook::Dim : TcLook::Hud, 0, kFrom - kX - 20.0f);
        return hot;
    };

    const TcPreset now = PresetOf(s);
    line(0, Txt("ID_M_SERVER_GAME_TYPE", "PRESET"), false);
    constexpr float kBox = (kX + kW - kFrom) / 4.0f;
    for (int i = 0; i < 4; ++i) {
        const TcPreset preset = static_cast<TcPreset>(i);
        const float x = kFrom + kBox * static_cast<float>(i);
        const bool can = may_change && (preset != TcPreset::Custom || has_own_), hot = can && p.Hot(x, y, kBox - 2.0f, kRow);
        p.Row(x, y, kBox - 2.0f, kRow, preset == now, hot);
        p.Bold(x + 0.5f * kBox - 1.0f, y + kBase, TcPresetName(preset), 16.0f, preset == now ? TcLook::Hud : TcLook::Dim, 1, kBox - 14.0f);
        if (hot && p.in.lmb_clicked) Choose(s, preset);
    }
    if (row == 0 && p.in.step_x != 0) Step(s, p.in.step_x);
    y += kStep;

    const TcServerRules normal;
    for (size_t i = 0u; i < kTcRules; ++i) {
        const TcRule r = static_cast<TcRule>(i);
        const TcRuleInfo& k = InfoOf(r);
        const int at = static_cast<int>(i) + 1;
        const bool hot = line(at, Txt(k.text_id, k.name), ChangesNothing(r));
        if (hot || at == row) about = About(r);
        if (may_change) {
            int go = at == row ? p.in.step_x : 0;
            if (hot && p.in.lmb_clicked) go = p.mx < 0.5f * (kFrom + kTo) ? -1 : 1;
            else if (hot && p.in.wheel_delta != 0 && k.most > 1u) go = p.in.wheel_delta > 0 ? 1 : -1;
            if (go != 0) s.Set(r, k.most == 1u ? 1 - s.Of(r) : s.Of(r) + go * k.step);
            const Vec4 ink = Rgb(200, 230, 245, hot || at == row ? 0.95f : 0.45f);
            const float m = y + kRow * 0.5f;
            p.Tri(kFrom, m, kFrom + 7.0f, m - 6.0f, kFrom + 7.0f, m + 6.0f, ink);
            p.Tri(kTo, m, kTo - 7.0f, m - 6.0f, kTo - 7.0f, m + 6.0f, ink);
        }
        p.Bold(0.5f * (kFrom + kTo), y + kBase, ValueOf(r, s.Of(r)), 16.0f, s.Of(r) != normal.Of(r) ? TcLook::Orange : ChangesNothing(r) ? TcLook::Dim : TcLook::Hud, 1);
        y += kStep;
    }
    for (const std::string& l : p.Wrap(about, 14.0f, 650.0f, 2u)) {
        p.Text(kX, foot, l, 14.0f, TcLook::Dim);
        foot += 18.0f;
    }
}

} // namespace turncoat::ui

#include "tc_loading.h"

#include "../core/tc_ui_names.h"
#include "tc_menu_pen.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <ctime>
#include <unordered_map>

namespace turncoat::ui {

namespace {

constexpr Vec4 kInk{ 0.93f, 0.94f, 0.95f, 1.0f }, kSoft{ 0.70f, 0.74f, 0.78f, 1.0f }, kAccent{ 0.95f, 0.74f, 0.25f, 1.0f };
constexpr float kHintSeconds = 9.0f;

struct ModeIds { const char* name; const char* what; const char* plain; const char* plain_what; };
ModeIds IdsOf(GameMode mode, bool tc_map) {
    switch (mode) {
    case GameMode::Coop:            return { "", "", GameModeName(mode), "All people fight on one side, the other one is all bots." };
    case GameMode::ZombieHorde:     return { "", "", GameModeName(mode), "A few soldiers against a horde of many times their number." };
    case GameMode::Rush:            return { "ID_M_GAMEMODE_RUSH", "ID_M_IGMMP_GAMEMODE_DESCRIPTION_RUSH_ATTACK", "RUSH", "One side blows up the stations, the other keeps them whole." };
    case GameMode::SquadRush:       return { "ID_M_GAMEMODE_SQUADRUSH", "ID_M_IGMMP_GAMEMODE_DESCRIPTION_RUSH_ATTACK", "SQUAD RUSH", "One squad blows up the stations, the other keeps them whole." };
    case GameMode::TeamDeathmatch:  return { "ID_M_GAMEMODE_TEAMDEATHMATCH", "", "TEAM DEATHMATCH", "The side with more kills wins." };
    case GameMode::SquadDeathmatch: return { "ID_M_GAMEMODE_SQUADDEATHMATCH", "", "SQUAD DEATHMATCH", "The squad with more kills wins." };
    case GameMode::GunMaster:       return { "ID_M_GAMEMODE_GUNMASTER", "ID_M_GUNMASTER_DESC", "GUN MASTER", "Every kill brings the next weapon. Whoever is through all of them first wins for their team." };
    case GameMode::Domination:      return { "ID_M_GAMEMODE_DOMINATION", "ID_M_DOMINATION_DESC", "CONQUEST DOMINATION", "Hold more flags than the others. There are no bases." };
    default:                        return { tc_map ? "ID_M_GAMEMODE_CONQUEST_LARGE" : "ID_M_GAMEMODE_CONQUEST", "ID_M_IGMMP_GAMEMODE_DESCRIPTION_CONQUEST", "CONQUEST", "Hold more flags than the others." };
    }
}

std::string Low(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
std::string KeyOf(const std::string& mod, const std::string& map) { return "maps/" + Low(mod) + "/" + Low(map); }

// "levels/<map>/ui/..._loading", whatever number the level has there, in the expansions "levels/<map>/ui/loading_..."
std::string PictureOf(const assets::TcUiAssets& ui, const std::string& map) {
    const std::string folder = "levels/" + map + "/ui/";
    constexpr std::string_view kEnd = "_loading", kStart = "loading_";
    for (const assets::TcUiImage& im : ui.images) {
        const std::string_view n = im.name;
        if (n.size() <= folder.size() + kEnd.size() || n.substr(0u, folder.size()) != folder) continue;
        if (n.substr(n.size() - kEnd.size()) == kEnd || n.substr(folder.size(), kStart.size()) == kStart) return im.name;
    }
    return {};
}

// Those with a placeholder in them need somebody who fills it in
std::vector<const char*> HintsOf(const assets::TcUiAssets& ui) {
    std::vector<const char*> out;
    for (int i = 1; i < 100; ++i) {
        char id[24];
        std::snprintf(id, sizeof(id), "ID_M_HINT_MP%02d", i);
        const char* t = ui.Text(id);
        if (t && t[0] && !std::strpbrk(t, "%{}[]<>|")) out.push_back(t);
    }
    return out;
}

} // namespace

std::string MapTitle(const std::string& mod, const std::string& map, bool in_list) {
    const assets::TcUiAssets* ui = assets::GetTcUiAssets();
    if (IsTcMap(mod, map)) {
        const std::string up = UpperText(map);
        const char* plain = up == "MP_SUBWAY" ? "OPERATION METRO" : up == "XP2_SKYBAR" ? "ZIBA TOWER" : up.c_str();
        const std::string title = ui ? ui->TextOr("ID_M_LEVELNAME_" + up, plain) : plain;
        return in_list && up.starts_with("XP1_") ? title + " (TC)" : title; // Back to Karkand: maps of TC2, built anew
    }
    if (ui) {
        const auto it = ui->map_names.find(KeyOf(mod, map));
        if (it != ui->map_names.end()) return UpperText(it->second);
    }
    std::string name = UpperText(map);
    std::replace(name.begin(), name.end(), '_', ' ');
    return name;
}

std::string MapPicture(const std::string& mod, const std::string& map, bool large) {
    const assets::TcUiAssets* ui = assets::GetTcUiAssets();
    if (!ui) return {};
    if (IsTcMap(mod, map)) {
        static std::unordered_map<std::string, std::string> known;
        const auto [it, first] = known.try_emplace(Low(map));
        if (first) it->second = PictureOf(*ui, it->first);
        return it->second;
    }
    const std::string name = KeyOf(mod, map) + (large ? "/loading" : "/tile");
    return ui->FindImage(name) >= 0 ? name : std::string();
}

std::string ModeTitle(GameMode mode, bool tc_map) {
    const ModeIds ids = IdsOf(mode, tc_map);
    return ids.name[0] ? assets::TcUiText(ids.name, ids.plain) : ids.plain;
}

bool DrawTcLoading(const MenuContext& ctx, const MatchConfig& match, UiDrawList& dl) {
    const assets::TcUiAssets* ui = assets::GetTcUiAssets();
    if (!ui) return false;
    dl.draw_ingame_hud = false;
    dl.show_cursor = false;
    const UiMouseInput no_mouse{};
    TcPen p(ctx, no_mouse, dl);
    const float w = static_cast<float>(ctx.screen_w), h = static_cast<float>(ctx.screen_h);
    const auto whole = [&](TcUiCmdType type, float x, float y, float cw, float ch, const Vec4& c) -> TcUiCmd& {
        TcUiCmd& o = p.Add(type);
        o.x = x; o.y = y; o.w = cw; o.h = ch;
        o.color = c;
        return o;
    };
    whole(TcUiCmdType::Rect, 0.0f, 0.0f, w, h, { 0.02f, 0.025f, 0.03f, 1.0f });

    const bool tc_map = PlaysTcRules(match);
    const std::string picture = MapPicture(match.mod_name, match.map_name, true);
    if (!picture.empty()) {
        const assets::TcUiImage& im = ui->images[static_cast<size_t>(ui->FindImage(picture))];
        // Fills the window, whatever is too much is cut off on both sides
        const float zoom = std::max(w / static_cast<float>(im.w), h / static_cast<float>(im.h));
        const float pw = static_cast<float>(im.w) * zoom, ph = static_cast<float>(im.h) * zoom;
        whole(TcUiCmdType::Picture, (w - pw) * 0.5f, (h - ph) * 0.5f, pw, ph, { 1.0f, 1.0f, 1.0f, 1.0f }).text = picture;
    }

    // A dark foot under the picture with everything there is to read. TC2 has a story for each of its maps where TC has hints.
    const auto story = IsTcMap(match) ? ui->map_stories.end() : ui->map_stories.find(KeyOf(match.mod_name, match.map_name));
    const std::vector<std::string> told = story == ui->map_stories.end() ? std::vector<std::string>() : p.Wrap(story->second, 15.0f, 520.0f, 8u);
    const float up = 19.0f * static_cast<float>(told.size() > 5u ? told.size() - 5u : 0u);
    const float top = p.Y(528.0f - up);
    whole(TcUiCmdType::Gradient, 0.0f, p.Y(470.0f - up), w, top - p.Y(470.0f - up), { 0.02f, 0.025f, 0.03f, 0.0f }).color2 = { 0.02f, 0.025f, 0.03f, 0.88f };
    whole(TcUiCmdType::Rect, 0.0f, top, w, h - top, { 0.02f, 0.025f, 0.03f, 0.88f });

    const bool known = !match.map_name.empty();                    // a server that was joined by its address has not said yet
    const ModeIds mode = IdsOf(match.mode, tc_map);
    p.Ink(60.0f, 560.0f - up, known ? MapTitle(match.mod_name, match.map_name, false) : "JOINING A SERVER", 34.0f, kInk, 0, 560.0f, TcFace::MenuBold);
    if (known) p.Ink(60.0f, 586.0f - up, ModeTitle(match.mode, tc_map), 18.0f, kAccent, 0, 560.0f, TcFace::MenuBold);
    const char* what = !known ? "" : mode.what[0] ? ui->TextOr(mode.what, mode.plain_what) : mode.plain_what;
    float y = 611.0f - up;
    for (const std::string& line : p.Wrap(what, 15.0f, 540.0f, 3u)) { p.Ink(60.0f, y, line, 15.0f, kSoft); y += 19.0f; }

    static const std::vector<const char*> hints = HintsOf(*ui);
    if (!told.empty()) {
        y = 558.0f - up;
        for (const std::string& line : told) { p.Ink(700.0f, y, line, 15.0f, kInk); y += 19.0f; }
        p.Rect(684.0f, 546.0f - up, 2.0f, 96.0f + up, WithA(kAccent, 0.8f));
    } else if (tc_map && !hints.empty()) {
        static const size_t first = static_cast<size_t>(std::time(nullptr)); // another one with every start
        const size_t turn = first + static_cast<size_t>(std::max(0.0f, ctx.time_sec) / kHintSeconds);
        y = 560.0f;
        for (const std::string& line : p.Wrap(hints[turn * 37u % hints.size()], 16.0f, 520.0f, 5u)) { p.Ink(700.0f, y, line, 16.0f, kInk); y += 21.0f; }
        p.Rect(684.0f, 546.0f, 2.0f, 96.0f, WithA(kAccent, 0.8f));
    }

    p.Rect(60.0f, 682.0f, 1160.0f, 5.0f, { 1.0f, 1.0f, 1.0f, 0.16f });
    if (!ctx.loading_status.empty()) {                              // waits for a server, and nobody knows how long
        p.Rect(60.0f + 1000.0f * (0.5f - 0.5f * std::cos(ctx.time_sec * 1.6f)), 682.0f, 160.0f, 5.0f, kAccent);
        p.Ink(60.0f, 674.0f, ctx.loading_status, 12.0f, kSoft, 0, 900.0f);
        p.Ink(1220.0f, 674.0f, "ESC  BACK", 12.0f, kSoft, 2);
        return true;
    }
    const float done = clamp_val(ctx.loading_progress, 0.0f, 1.0f);
    if (done > 0.0f) p.Rect(60.0f, 682.0f, 1160.0f * done, 5.0f, kAccent);
    if (!ctx.loading_note.empty()) p.Ink(60.0f, 674.0f, ctx.loading_note, 12.0f, kSoft, 0, 900.0f);
    char pct[8];
    std::snprintf(pct, sizeof(pct), "%d%%", static_cast<int>(done * 100.0f + 0.5f));
    p.Ink(1220.0f, 674.0f, pct, 12.0f, kSoft, 2);
    return true;
}

} // namespace turncoat::ui

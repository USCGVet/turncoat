#include "tc_front.h"

#include "../core/branding.h"
#include "../sim/tc_career.h"
#include "tc_loading.h"
#include "tc_menu_pen.h"
#include "tc_menu_xmas.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <type_traits>

namespace turncoat::ui {

namespace {

constexpr float kX = 96.0f, kW = 1088.0f, kRight = kX + kW;        // TC's menus leave 96 free on both sides
constexpr float kTop = 140.0f;                                     // below the tabs
constexpr float kFoot = 630.0f;                                    // the buttons at the bottom

bool Same(const std::string& a, const std::string& b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
        return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
    });
}

const char* NameOf(TcFront::Tab t) {
    switch (t) {
    case TcFront::Tab::Servers:   return "SERVERS";
    case TcFront::Tab::Soldier:   return Txt("ID_M_MY_SOLDIER", "MY SOLDIER");
    case TcFront::Tab::Battlelog: return "BATTLELOG";
    case TcFront::Tab::Ai:        return "AI PLAYERS";
    case TcFront::Tab::Options:   return Txt("ID_M_IGMMP_OPTIONS", "OPTIONS");
    case TcFront::Tab::Quit:      return Txt("ID_M_QUIT", "QUIT");
    default:                       return "PLAY";
    }
}

// A list that is longer than its box
void Scroll(TcPen& p, float& at, float x, float y, float w, float h, float all, float step) {
    const float most = std::max(0.0f, all - h);
    if (p.in.wheel_delta != 0 && p.Over(x, y, w, h)) at -= (p.in.wheel_delta > 0 ? 1.0f : -1.0f) * step;
    if (most > 0.5f) {
        constexpr float kBar = 4.0f;
        const float bx = x + w - kBar, len = std::max(24.0f, h * h / all);
        if (p.in.lmb_down && p.Over(bx - 4.0f, y, kBar + 8.0f, h)) at = std::clamp((p.my - y - len * 0.5f) / std::max(1.0f, h - len), 0.0f, 1.0f) * most;
        at = std::clamp(at, 0.0f, most);
        p.Rect(bx, y, kBar, h, Rgb(170, 215, 240, 0.10f));
        p.Rect(bx, y + (h - len) * at / most, kBar, len, Rgb(170, 215, 240, 0.60f));
    }
    at = std::clamp(at, 0.0f, most);
}

// Keys and what they do, small at the foot of the page
void KeyHints(TcPen& p, std::initializer_list<std::pair<const char*, const char*>> keys) {
    float x = kX;
    for (const auto& [key, what] : keys) {
        const float kw = p.Width(key, 12.0f, TcFace::MenuBold) + 10.0f;
        p.Rect(x, 679.0f, kw, 16.0f, Rgb(190, 215, 228, 0.20f));
        p.Bold(x + kw * 0.5f, 691.3f, key, 12.0f, TcLook::Hud, 1);
        x += kw + 5.0f;
        if (!what[0]) continue;
        p.Text(x, 691.3f, what, 13.0f, TcLook::Dim);
        x += p.Width(what, 13.0f) + 18.0f;
    }
}

} // namespace

bool TcFront::Handles(AppScreen screen, AppScreen options_return) {
    if (!TcMenu::HasPictures()) return false;
    switch (screen) {
    case AppScreen::MainMenu:
    case AppScreen::SingleplayerSetup:
    case AppScreen::ServerBrowser: return true;
    case AppScreen::Options:       return options_return == AppScreen::MainMenu;
    default:                       return false;
    }
}

void TcFront::GoTo(Tab tab, const Choices& c) {
    tab_ = tab;
    typing_ = show_rules_ = false;
    row_ = -1;
    ai_.Leave();
    find_chosen_ = true;
    if (tab == Tab::Servers) asked_ = last_time_;                   // the game calls for servers as soon as it sees that page
    c.screen = shown_ = tab == Tab::Servers ? AppScreen::ServerBrowser : tab == Tab::Options ? AppScreen::Options : AppScreen::MainMenu;
}

MenuAction TcFront::Build(const MenuContext& ctx, const UiMouseInput& mouse, UiDrawList& dl, TcMenu& pages, const Choices& c) {
    TcPen p(ctx, mouse, dl);
    const bool back = ctx.time_sec - last_time_ > 1.0f || ctx.time_sec < last_time_; // from a match, or the game has just started
    last_time_ = ctx.time_sec;
    if (c.screen != shown_ || ctx.status_banner.empty()) read_.clear();
    if (c.screen != shown_) GoTo(c.screen == AppScreen::ServerBrowser ? Tab::Servers : c.screen == AppScreen::Options ? Tab::Options : Tab::Play, c);
    if (back) {
        find_chosen_ = true;
        show_rules_ = false;
        row_ = -1;
    }
    dl.show_cursor = true;
    dl.draw_ingame_hud = false;

    p.Backdrop(0.60f);
    MenuSnow(p);
    const std::string name = NameOf(tab_);
    p.Bold(kX, 42.0f, std::string(Txt("ID_M_MAIN_PATH", "MAIN /")) + " " + name + " /", 19.0f, TcLook::Hud, 0, 640.0f);
    p.Bold(kX - 2.0f, 84.0f, tab_ == Tab::Play ? TURNCOAT_PRODUCT_NAME_UPPER : name, 47.0f, TcLook::Hud, 0, 560.0f);
    if (tab_ != Tab::Play) p.Bold(kRight, 42.0f, TURNCOAT_PRODUCT_NAME_UPPER, 19.0f, TcLook::Dim, 2, 400.0f);
    MenuGreeting(p, kRight, 63.0f, c.options.player_name);
    if (ctx.status_banner != read_) p.Bold(kRight, 84.0f, p.Fit(UpperText(ctx.status_banner), 16.0f, 500.0f), 16.0f, TcLook::Warning, 2);
    p.Text(640.0f, 710.0f, TURNCOAT_DISCLAIMER, 11.0f, TcLook::Dim, 1, kW, TcFace::MenuMedium, 0.75f);

    const Tab shown = tab_;
    const bool writing = typing_ || pages.Typing() || ai_.Typing();
    bool own_keys = writing || (show_rules_ && mouse.escape);       // which only closes them
    MenuAction act;
    switch (tab_) {
    case Tab::Servers: act = Servers(p, c); break;
    case Tab::Soldier: act = Soldier(p, pages, c); break;
    case Tab::Battlelog: {
        bool page_keys = false;
        battlelog_.Build(p, c.options.player_name, page_keys);
        own_keys = own_keys || page_keys;
        KeyHints(p, {{"ARROW KEYS", "CHOOSE"}, {"ENTER", "OPEN"}, {"ESC", "BACK"}, {"Q", ""}, {"E", ""}, {"TAB", "OTHER PAGES"}});
        break;
    }
    case Tab::Ai:
        act = ai_.Show(p, c.options, kTop);
        if (!ai_.Typing()) KeyHints(p, {{"ARROW KEYS", "CHOOSE"}, {"ESC", "BACK"}, {"Q", ""}, {"E", ""}, {"TAB", "OTHER PAGES"}});
        break;
    case Tab::Options:
        p.Lower(kTop - 97.0f);
        act = pages.OptionsInFront(p, c.options);
        p.Lower(97.0f - kTop);
        KeyHints(p, {{"ARROW KEYS", "CHOOSE"}, {"ESC", "BACK"}, {"Q", ""}, {"E", ""}, {"TAB", "OTHER PAGES"}});
        break;
    case Tab::Quit: act = Quit(p, c); break;
    default: act = Play(p, c); break;
    }

    // After the page: a click on a tab may be what ends the writing in it
    constexpr int kTabs = static_cast<int>(Tab::Count);
    std::vector<std::string> names;
    for (int i = 0; i < kTabs; ++i) names.push_back(NameOf(static_cast<Tab>(i)));
    int go = p.Tabs(kX, 96.0f, kW, 34.0f, names, static_cast<int>(shown));
    if (go < 0 && p.TabStep(own_keys) != 0) go = (static_cast<int>(shown) + p.TabStep(own_keys) + kTabs) % kTabs;
    if (go < 0 && mouse.escape && !own_keys && shown != Tab::Play) go = 0;
    if (go >= 0 && tab_ == shown && go != static_cast<int>(shown)) {
        GoTo(static_cast<Tab>(go), c);
        read_ = ctx.status_banner;
    }

    const bool begun = act.type == MenuActionType::LaunchSingleplayer || act.type == MenuActionType::HostDedicatedServer || act.type == MenuActionType::JoinServer;
    act.ui_sound = pages.SoundOf(p, 1000 + static_cast<int>(tab_) * 8 + (tab_ == Tab::Soldier ? soldier_page_ : tab_ == Tab::Battlelog ? battlelog_.Shown() : 0), begun, mouse.step_x != 0 || mouse.step_y != 0);
    return act;
}

// ---------------------------------------------------------------------------
// PLAY
// ---------------------------------------------------------------------------
namespace {

constexpr float kPanelX = 769.0f, kPanelW = kRight - kPanelX;      // what is being played, beside the maps
constexpr float kMapsW = kPanelX - 9.0f - kX, kMapsY = 176.0f, kMapsH = 444.0f;
constexpr int kColumns = 4;
constexpr float kGap = 6.0f, kTileW = (kMapsW - 10.0f - kGap * 3.0f) / 4.0f, kTileH = 106.5f;
constexpr float kLineH = 34.0f, kLineStep = 37.0f;

// What the maps of either game are laid out for
std::vector<GameMode> ModesOf(const MatchConfig& m) {
    if (PlaysTcRules(m) && !IsTcMap(m)) return { GameMode::Conquest }; // the flags of TC2 say nothing about where M-COMs would stand
    std::vector<GameMode> modes = IsTcMap(m)
        ? std::vector<GameMode>{GameMode::Conquest, GameMode::Domination, GameMode::Rush, GameMode::SquadRush, GameMode::TeamDeathmatch, GameMode::SquadDeathmatch, GameMode::GunMaster, GameMode::ZombieHorde}
        : std::vector<GameMode>{GameMode::Conquest, GameMode::Rush, GameMode::Coop, GameMode::ZombieHorde};
    std::erase_if(modes, [&](GameMode g) { return ModeOnMap(m.map_name, g) != g; });
    return modes;
}

void SetMode(MatchConfig& m, GameMode mode) {
    if (mode == GameMode::ZombieHorde) m.team1_ratio_pct = 10u;
    else if (m.mode == GameMode::ZombieHorde && m.team1_ratio_pct == 10u) m.team1_ratio_pct = 50u;
    m.mode = mode;
}

// The next of some numbers in order, from one that need not be among them
uint32_t NextOf(std::initializer_list<uint32_t> list, uint32_t v, int step) {
    const auto* const it = std::lower_bound(list.begin(), list.end(), v);
    const int n = static_cast<int>(list.size()), at = static_cast<int>(it - list.begin());
    const int to = step > 0 ? (at < n && *it == v ? at + 1 : at) : at - 1;
    return list.begin()[(to + n) % n];
}

void StepWeather(MatchConfig& m, int step) {
    if (step > 0) {
        CycleWeather(m);
        return;
    }
    const std::string from = MatchWeatherName(m);                  // it only goes round forwards
    for (int i = 0; i < 16; ++i) {
        MatchConfig next = m;
        CycleWeather(next);
        if (from == MatchWeatherName(next)) return;
        CycleWeather(m);
    }
}

// wish: the mode the player would like, on a map that has it
void ChooseMap(MatchConfig& m, const MapCatalogEntry& map, GameMode wish) {
    if (Same(m.mod_name, map.mod_name) && Same(m.map_name, map.map_name)) return;
    m.mod_name = map.mod_name;
    m.map_name = map.map_name;
    m.weather_chosen = false;
    if (PlaysTcRules(m)) m.bot_count = std::min(m.bot_count, 2000u);
    const std::vector<GameMode> modes = ModesOf(m);
    SetMode(m, std::find(modes.begin(), modes.end(), wish) != modes.end() ? wish : modes.front());
}

std::string Thousands(uint32_t n) {
    std::string s = std::to_string(n);
    for (size_t at = s.size(); at > 3u; at -= 3u) s.insert(at - 3u, ",");
    return s;
}

} // namespace

void TcFront::Choose(MatchConfig& m, const MapCatalogEntry& map) {
    ChooseMap(m, map, own_mode_);
    if (m.mode == own_mode_) return;
    given_map_ = m.map_name; // that map has not got it: this one is not the player's choice
    given_mode_ = m.mode;
}

MenuAction TcFront::Play(TcPen& p, const Choices& c) {
    if (show_rules_) return Rules(p, c, nullptr);
    static const std::vector<MapCatalogEntry> kNone;
    const std::vector<MapCatalogEntry>& all = p.ctx.maps ? *p.ctx.maps : kNone;
    // TC's own first; within a game the order of the catalog, the best known maps at the top
    std::vector<const MapCatalogEntry*> maps;
    std::vector<std::string> games;
    for (const bool tc : {true, false}) {
        for (const MapCatalogEntry& m : all) {
            if (IsTcMap(m.mod_name, m.map_name) != tc) continue;
            if (std::none_of(games.begin(), games.end(), [&](const std::string& g) { return Same(g, m.mod_name); })) games.push_back(m.mod_name);
            if (filter_.empty() || Same(filter_, m.mod_name)) maps.push_back(&m);
        }
    }
    if (c.match.mode != given_mode_ || !Same(c.match.map_name, given_map_)) own_mode_ = c.match.mode;
    const auto is_chosen = [&](const MapCatalogEntry& m) { return Same(m.mod_name, c.match.mod_name) && Same(m.map_name, c.match.map_name); };
    // The settings may tell of a map that is not there any more
    if (!all.empty() && std::none_of(all.begin(), all.end(), is_chosen)) Choose(c.match, !maps.empty() ? *maps.front() : all.front());

    if (games.size() > 1u) {
        std::vector<std::string> names{"ALL MAPS"};
        int on = 0;
        for (const std::string& g : games) {
            if (Same(g, filter_)) on = static_cast<int>(names.size());
            names.push_back(UpperText(g));
        }
        const int go = p.Tabs(kX, 139.0f, kMapsW, 34.0f, names, on, 20.0f);
        if (go >= 0 && go != on) {
            filter_ = go == 0 ? std::string() : games[static_cast<size_t>(go) - 1u];
            scroll_ = 0.0f;
            find_chosen_ = true;
        }
    }

    const auto found = std::find_if(maps.begin(), maps.end(), [&](const MapCatalogEntry* m) { return is_chosen(*m); });
    const int n = static_cast<int>(maps.size()), at = found == maps.end() ? -1 : static_cast<int>(found - maps.begin());
    // The arrow keys walk over the maps, and to the right of them into the match
    const int lines = IsTcMap(c.match) ? 6 : PlaysTcRules(c.match) ? 7 : 5;
    int step = 0;
    if (row_ >= 0) {
        row_ = std::min(row_ + p.in.step_y, lines - 1);
        step = row_ >= 0 ? p.in.step_x : 0;
        if (p.in.escape) row_ = -1;
    } else if (p.in.step_x > 0 && (at < 0 || at % kColumns == kColumns - 1 || at == n - 1)) {
        row_ = 0;
    } else if (p.in.step_x != 0 || p.in.step_y != 0) {
        const int to = at < 0 ? 0 : at + p.in.step_x + p.in.step_y * kColumns;
        if (to >= 0 && to < n) {
            Choose(c.match, *maps[static_cast<size_t>(to)]);
            find_chosen_ = true;
        }
    }
    Maps(p, maps, at, c.match);

    MenuAction act = Match(p, c, step);
    const MenuAction quick = QuickStarts(p, c);
    if (quick.type != MenuActionType::None) act = quick;
    KeyHints(p, {{"ARROW KEYS", "CHOOSE"}, {"ENTER", "START"}, {"Q", ""}, {"E", ""}, {"TAB", "OTHER PAGES"}});
    return act;
}

void TcFront::Maps(TcPen& p, const std::vector<const MapCatalogEntry*>& maps, int chosen, MatchConfig& match) {
    p.Rect(kX, kMapsY, kMapsW, kMapsH, Rgb(6, 10, 13, 0.55f));
    if (maps.empty()) {
        p.Bold(kX + kMapsW * 0.5f, kMapsY + 210.0f, "NO MAPS FOUND", 24.0f, TcLook::Hud, 1);
        p.Text(kX + kMapsW * 0.5f, kMapsY + 236.0f, "Neither of the two games could be read.", 16.0f, TcLook::Dim, 1);
        return;
    }
    constexpr float kStep = kTileH + kGap;
    const int rows = (static_cast<int>(maps.size()) + kColumns - 1) / kColumns;
    if (find_chosen_ && chosen >= 0) {
        const float y = static_cast<float>(chosen / kColumns) * kStep;
        if (y < scroll_) scroll_ = y;
        else if (y + kTileH > scroll_ + kMapsH) scroll_ = y + kTileH - kMapsH;
    }
    find_chosen_ = false;
    Scroll(p, scroll_, kX, kMapsY, kMapsW, kMapsH, static_cast<float>(rows) * kStep - kGap, kStep);

    p.Clip(kX, kMapsY, kMapsW, kMapsH);
    const bool inside = p.my >= kMapsY && p.my < kMapsY + kMapsH;
    for (size_t i = 0u; i < maps.size(); ++i) {
        const MapCatalogEntry& m = *maps[i];
        const float x = kX + static_cast<float>(static_cast<int>(i) % kColumns) * (kTileW + kGap);
        const float y = kMapsY + static_cast<float>(static_cast<int>(i) / kColumns) * kStep - scroll_;
        if (y + kTileH <= kMapsY || y >= kMapsY + kMapsH) continue;
        const bool on = static_cast<int>(i) == chosen, hot = inside && p.Hot(x, y, kTileW, kTileH);
        p.Rect(x, y, kTileW, kTileH, Rgb(28, 38, 45, 0.95f));
        p.Cover(MapPicture(m.mod_name, m.map_name, false), x, y, kTileW, kTileH, on || hot ? Rgb(255, 255, 255) : Rgb(205, 212, 216));
        p.Down(x, y + kTileH - 46.0f, kTileW, 46.0f, Rgb(0, 0, 0, 0.0f), Rgb(0, 0, 0, 0.86f));
        const std::string title = MapTitle(m.mod_name, m.map_name);
        const float fits = std::clamp((kTileW - 14.0f) / std::max(1.0f, p.Width(title, 1.0f, TcFace::MenuBold)), 10.5f, 14.0f);
        p.Bold(x + 7.0f, y + kTileH - 7.5f, p.Fit(title, fits, kTileW - 14.0f), fits, on ? TcLook::Orange : TcLook::Hud);
        const std::string game = UpperText(m.mod_name);
        const float gw = p.Width(game, 11.0f, TcFace::MenuBold) + 8.0f;
        p.Rect(x + kTileW - gw, y, gw, 15.0f, Rgb(0, 0, 0, 0.62f));
        p.Bold(x + kTileW - gw * 0.5f, y + 11.5f, game, 11.0f, TcLook::Hud, 1);
        if (on) p.Frame(x, y, kTileW, kTileH, Rgb(255, 146, 43), 2.0f);
        else if (hot) p.Frame(x, y, kTileW, kTileH, Rgb(190, 226, 245, 0.85f));
        if (hot && p.in.lmb_clicked) {
            Choose(match, m);
            row_ = -1;
        }
    }
    p.Unclip();
}

// What is played on the map: picture, the lines to choose from, START
MenuAction TcFront::Match(TcPen& p, const Choices& c, int step) {
    MenuAction act;
    MatchConfig& m = c.match;
    const bool of_tc = IsTcMap(m), tc = PlaysTcRules(m);
    const float kPicture = tc && !of_tc ? 159.0f : 196.0f;
    p.Rect(kPanelX, kMapsY, kPanelW, kPicture, Rgb(28, 38, 45, 0.95f));
    p.Cover(MapPicture(m.mod_name, m.map_name, of_tc), kPanelX, kMapsY, kPanelW, kPicture);
    p.Down(kPanelX, kMapsY + kPicture - 90.0f, kPanelW, 90.0f, Rgb(0, 0, 0, 0.0f), Rgb(0, 0, 0, 0.88f));
    p.Bold(kPanelX + 12.0f, kMapsY + kPicture - 29.0f, p.Fit(MapTitle(m.mod_name, m.map_name), 27.0f, kPanelW - 24.0f), 27.0f, TcLook::Hud);
    p.Bold(kPanelX + 12.0f, kMapsY + kPicture - 10.0f, ModeTitle(m.mode, tc), 16.0f, TcLook::Orange);

    float y = kMapsY + kPicture + 3.0f;
    int row = 0;
    // One line: a click on its left half goes back, on the right half on, and so do the arrow keys
    const auto line = [&](const char* name, const std::string& value) {
        constexpr float kFrom = kPanelX + 120.0f, kMid = (kFrom + kRight) * 0.5f;
        const bool hot = p.Hot(kPanelX, y, kPanelW, kLineH), on = row == row_;
        p.Row(kPanelX, y, kPanelW, kLineH, false, hot || on);
        if (on) p.Rect(kPanelX, y, 3.0f, kLineH, Rgb(255, 146, 43));
        p.Text(kPanelX + 12.0f, y + 22.0f, name, 14.0f, TcLook::Dim, 0, 104.0f);
        p.Bold(kMid, y + 23.0f, value, 17.0f, TcLook::Hud, 1, kRight - kFrom - 44.0f);
        const Vec4 ink = Rgb(200, 230, 245, hot || on ? 0.95f : 0.45f);
        const float my = y + kLineH * 0.5f;
        p.Tri(kFrom + 4.0f, my, kFrom + 11.0f, my - 6.0f, kFrom + 11.0f, my + 6.0f, ink);
        p.Tri(kRight - 8.0f, my, kRight - 15.0f, my - 6.0f, kRight - 15.0f, my + 6.0f, ink);
        int go = on ? step : 0;
        if (hot && p.in.lmb_clicked) {
            go = p.mx < kMid ? -1 : 1;
            row_ = -1;
        }
        y += kLineStep;
        ++row;
        return go;
    };

    const std::vector<GameMode> modes = ModesOf(m);
    if (const int go = line(Txt("ID_M_GAMEMODE", "GAME MODE"), ModeTitle(m.mode, tc)); go != 0) {
        const int n = static_cast<int>(modes.size());
        const int at = static_cast<int>(std::find(modes.begin(), modes.end(), m.mode) - modes.begin());
        SetMode(m, modes[static_cast<size_t>((at % n + go + n) % n)]);
    }
    if (const int go = line("SOLDIERS", m.bot_count == 0u ? "NONE BUT ME" : Thousands(m.bot_count) + " BOTS"); go != 0) {
        m.bot_count = tc ? NextOf({0u, 32u, 64u, 250u, 1000u, 2000u}, m.bot_count, go) : NextOf({0u, 250u, 1000u, 2000u, 4000u, 10000u}, m.bot_count, go);
    }
    const uint32_t us = m.team1_ratio_pct;
    const char* const what = us == 50u ? "EVEN" : us == 75u ? "MORE OF US" : us == 10u ? "A HORDE" : "";
    const bool squads = tc && m.mode == GameMode::SquadDeathmatch; // four of the same size: which one is yours
    if (squads) {
        const uint8_t own = static_cast<uint8_t>(1u + SideIndex(c.deploy.team));
        if (const int go = line("YOUR SQUAD", Txt(TcSideId(own), TcSquadName(own))); go != 0) {
            c.deploy.team = static_cast<uint8_t>(1u + (own - 1u + kMaxSides + static_cast<uint32_t>(go)) % kMaxSides);
        }
    } else if (const int go = line("SIDES", std::to_string(us) + " : " + std::to_string(100u - std::min(us, 100u)) + "   " + what); go != 0) {
        m.team1_ratio_pct = NextOf({10u, 50u, 75u}, us, go);
    }
    if (const int go = line("WEATHER", MatchWeatherName(m)); go != 0) StepWeather(m, go);
    if (tc) {
        rules_.Keep(m.tc_server);
        if (const int go = line(Txt("ID_M_SERVER_GAME_TYPE", "PRESET"), TcPresetName(PresetOf(m.tc_server))); go != 0) rules_.Step(m.tc_server, go);
    }
    if (tc && line("THE MATCH", c.options.match_waits ? "WAITS FOR ME" : "STARTS WITHOUT ME") != 0) {
        c.options.match_waits = !c.options.match_waits;
        act.type = MenuActionType::ApplyOptions;
        act.options = c.options;
    }

    if (!of_tc && line("RULES", m.tc_rules ? "OF TURNCOAT" : "OF TURNCOAT") != 0) {
        m.tc_rules = !m.tc_rules;
        if (m.tc_rules) m.bot_count = std::min(m.bot_count, 2000u);
        const std::vector<GameMode> had = ModesOf(m);
        if (std::find(had.begin(), had.end(), m.mode) == had.end()) SetMode(m, had.front());
    }

    const uint32_t first = static_cast<uint32_t>(static_cast<uint64_t>(m.bot_count) * std::min(us, 100u) / 100u), second = m.bot_count - first;
    std::string told;
    if (m.bot_count == 0u) {
        told = tc ? "Nobody else is there: look around." : "Nobody else is there: look around, try the weapons and the vehicles.";
    } else if (squads) {
        told = "Four squads of " + Thousands(std::max(1u, (m.bot_count + 8u) / 16u) * 4u) + ", each against the three others";
    } else if (tc) {
        told = Thousands(first) + " US against " + Thousands(second) + " RU";
    } else {
        int32_t t1 = 0, t2 = 0;
        ComputeProportionalTickets(m.bot_count, m.mode, m.team1_ratio_pct, t1, t2);
        told = Thousands(first) + " against " + Thousands(second) + ", tickets " + Thousands(static_cast<uint32_t>(t1)) + " to " + Thousands(static_cast<uint32_t>(t2));
    }
    p.Text(kPanelX + 12.0f, y + 13.0f, told, 14.0f, TcLook::Dim, 0, kPanelW - (tc ? 170.0f : 24.0f));
    if (tc && p.Button(kRight - 146.0f, y - 2.0f, 146.0f, 23.0f, "ALL SETTINGS", TcBtn::Normal, 14.0f)) {
        show_rules_ = true;
        rules_.row = -1;
    }

    if (p.Button(kPanelX, kFoot, 172.0f, 40.0f, "HOST AS SERVER")) {
        act.type = MenuActionType::HostDedicatedServer;
        act.match_config = c.loading = m;
        act.auto_join_hosted = true;
    }
    if (p.Button(944.0f, kFoot, 240.0f, 40.0f, "START", TcBtn::Main, 25.0f) || p.in.enter) {
        act.type = MenuActionType::LaunchSingleplayer;
        act.match_config = c.loading = m;
    }
    return act;
}

// Every setting of the match, in place of the maps, or those of a server, where there is nothing to change
MenuAction TcFront::Rules(TcPen& p, const Choices& c, const ServerListing* server) {
    MenuAction act;
    TcServerRules theirs = server ? server->tc_server : TcServerRules{};
    rules_.Show(p, kTop, kFoot + 19.0f, server ? theirs : c.match.tc_server, !server);
    if (p.Button(kPanelX, kFoot + 6.0f, 172.0f, 34.0f, Txt("ID_M_BACK", "BACK")) || p.in.escape) show_rules_ = false;
    if (p.Button(944.0f, kFoot + 6.0f, 240.0f, 34.0f, server ? Txt("ID_M_JOIN", "JOIN") : "START", TcBtn::Main, 23.0f) || p.in.enter) {
        if (server) {
            act = Join(server, c);
        } else {
            act.type = MenuActionType::LaunchSingleplayer;
            act.match_config = c.loading = c.match;
        }
    }
    if (server) KeyHints(p, {{"ENTER", "JOIN"}, {"ESC", "BACK"}, {"Q", ""}, {"E", ""}, {"TAB", "OTHER PAGES"}});
    else KeyHints(p, {{"ARROW KEYS", "CHOOSE"}, {"ENTER", "START"}, {"ESC", "BACK"}, {"Q", ""}, {"E", ""}, {"TAB", "OTHER PAGES"}});
    return act;
}

// The big battles with one click, as far as their maps are installed
MenuAction TcFront::QuickStarts(TcPen& p, const Choices& c) {
    struct Quick { const char* name; const char* mod; const char* map; GameMode mode; uint32_t us; };
    static constexpr Quick kQuick[] = {
        {"4,000 ON WAKE ISLAND", "AIX2", "aix_wake_island_2007", GameMode::Conquest, 50u},
        {"HORDE ON WAKE ISLAND", "AIX2", "aix_wake_island_2007", GameMode::ZombieHorde, 10u},
        {"4,000 IN KARKAND", "tc2", "Strike_at_Karkand", GameMode::Conquest, 50u},
    };
    MenuAction act;
    float x = kX;
    for (const Quick& q : kQuick) {
        const auto same = [&](const MapCatalogEntry& m) { return Same(m.mod_name, q.mod) && Same(m.map_name, q.map); };
        if (!p.ctx.maps || std::none_of(p.ctx.maps->begin(), p.ctx.maps->end(), same)) continue;
        if (x == kX) {
            p.Text(x, kFoot + 24.0f, "QUICK START", 14.0f, TcLook::Dim);
            x += 94.0f;
        }
        if (p.Button(x, kFoot + 3.0f, 186.0f, 34.0f, q.name, TcBtn::Normal, 15.0f)) {
            c.match.mod_name = q.mod;
            c.match.map_name = q.map;
            c.match.mode = q.mode;
            c.match.bot_count = 4000u;
            c.match.team1_ratio_pct = q.us;
            act.type = MenuActionType::LaunchSingleplayer;
            act.match_config = c.loading = c.match;
        }
        x += 189.0f;
    }
    return act;
}

// ---------------------------------------------------------------------------
// SERVERS
// ---------------------------------------------------------------------------
namespace {

// Columns of TC's own list (serverbrowserscreen): name, map, mode, preset, players, ping
struct Column { const char* id; const char* plain; float x, w; };
constexpr Column kServerColumns[] = {
    {"ID_M_SB_NAME", "NAME", 96.0f, 300.0f}, {"ID_M_SB_MAP", "MAP", 398.0f, 210.0f}, {"ID_M_SB_MODE", "MODE", 610.0f, 160.0f},
    {"ID_M_SB_GAMETYPE", "PRESET", 772.0f, 126.0f}, {"ID_M_SB_PLAYER", "PLAYERS", 900.0f, 198.0f}, {"ID_M_SB_CONNECTION", "PING", 1100.0f, 84.0f}};
constexpr float kHeadY = 178.0f, kListY = 210.0f, kListH = 390.0f, kServerRow = 28.0f, kServerStep = 30.0f;

std::string AddressOf(const ServerListing& s) { return s.host_ip + ":" + std::to_string(s.port); }
// Only the maps of TC are played by its settings
std::string PresetOn(const ServerListing& s) { return IsTcMap(s.mod_name, s.map_name) ? TcPresetName(PresetOf(s.tc_server)) : std::string(); }
std::string ServerName(const ServerListing& s) { return s.server_name.empty() ? std::string(TURNCOAT_PRODUCT_NAME) : s.server_name; }

int Compare(const std::string& a, const std::string& b) {
    const std::string x = UpperText(a), y = UpperText(b);
    return x < y ? -1 : x > y ? 1 : 0;
}

} // namespace

// From the list, or whatever was typed
MenuAction TcFront::Join(const ServerListing* server, const Choices& c) {
    MenuAction act;
    act.type = MenuActionType::JoinServer;
    c.loading = c.match;
    c.loading.mod_name = server ? server->mod_name : std::string();
    c.loading.map_name = server ? server->map_name : std::string();
    if (server) {
        c.loading.mode = server->mode;
        act.target_ip = server->host_ip;
        act.target_port = server->port;
        return act;
    }
    std::string text;
    for (const char l : c.address) if (l != ' ') text += l;
    const size_t colon = text.rfind(':');
    const long port = colon == std::string::npos ? 0 : std::strtol(text.c_str() + colon + 1u, nullptr, 10);
    act.target_ip = text.substr(0u, colon);
    if (act.target_ip.empty()) act.target_ip = "127.0.0.1";
    act.target_port = port > 0 && port <= 65535 ? static_cast<uint16_t>(port) : net::kDefaultGamePort;
    return act;
}

void TcFront::Address(TcPen& p, const Choices& c) {
    constexpr float kBoxX = 190.0f, kBoxW = 324.0f, kBoxY = kTop;
    p.Text(kX, kBoxY + 22.0f, "ADDRESS", 14.0f, TcLook::Dim, 0, 90.0f);
    const bool hot = p.Hot(kBoxX, kBoxY, kBoxW, 34.0f);
    if (typing_) {
        const char l = p.in.typed_char;
        if (p.in.backspace && !c.address.empty()) c.address.pop_back();
        if ((std::isalnum(static_cast<unsigned char>(l)) || l == '.' || l == ':' || l == '-') && c.address.size() < 48u) c.address.push_back(l);
        if (p.in.backspace || l != 0) server_.clear();
        if (p.in.escape || (p.in.lmb_clicked && !hot)) typing_ = false;
    } else if (hot && p.in.lmb_clicked) {
        typing_ = true;
    }
    p.Row(kBoxX, kBoxY, kBoxW, 34.0f, typing_, hot);
    const bool line = typing_ && std::fmod(p.ctx.time_sec, 1.0f) < 0.6f;
    p.Bold(kBoxX + 10.0f, kBoxY + 23.5f, c.address + (line ? "|" : ""), 18.0f, typing_ ? TcLook::Hud : TcLook::Friend, 0, kBoxW - 20.0f);
}

MenuAction TcFront::Servers(TcPen& p, const Choices& c) {
    MenuAction act;
    std::vector<const ServerListing*> servers;
    if (p.ctx.servers) for (const ServerListing& s : *p.ctx.servers) servers.push_back(&s);
    std::stable_sort(servers.begin(), servers.end(), [&](const ServerListing* a, const ServerListing* b) {
        int d = 0;
        switch (sort_) {
        case 0: d = Compare(ServerName(*a), ServerName(*b)); break;
        case 1: d = Compare(MapTitle(a->mod_name, a->map_name), MapTitle(b->mod_name, b->map_name)); break;
        case 2: d = Compare(GameModeName(a->mode), GameModeName(b->mode)); break;
        case 3: d = Compare(PresetOn(*a), PresetOn(*b)); break;
        case 4: d = a->human_count != b->human_count ? (a->human_count > b->human_count ? -1 : 1) : a->bot_count > b->bot_count ? -1 : a->bot_count < b->bot_count ? 1 : 0; break;
        default: d = a->ping_ms < b->ping_ms ? -1 : a->ping_ms > b->ping_ms ? 1 : 0; break;
        }
        return sort_down_ ? d > 0 : d < 0;
    });
    const auto found = std::find_if(servers.begin(), servers.end(), [&](const ServerListing* s) { return AddressOf(*s) == server_; });
    const ServerListing* const one = found == servers.end() ? nullptr : *found;
    if (show_rules_ && one) return Rules(p, c, one);
    show_rules_ = false;                                            // it may have gone meanwhile
    const bool wrote = typing_;
    Address(p, c);
    if (p.Button(524.0f, kTop, 160.0f, 34.0f, "SERVER SETTINGS", one && !PresetOn(*one).empty() ? TcBtn::Normal : TcBtn::Off, 15.0f)) show_rules_ = true;
    if (p.Button(1024.0f, kTop, 160.0f, 34.0f, "REFRESH")) {
        act.type = MenuActionType::RefreshServers;
        asked_ = p.ctx.time_sec;
    }
    const bool searching = servers.empty() && p.ctx.time_sec - asked_ < 2.5f;
    p.Bold(1010.0f, kTop + 22.5f, searching ? "SEARCHING ..." : servers.size() == 1u ? "1 SERVER" : std::to_string(servers.size()) + " SERVERS", 16.0f, TcLook::Dim, 2);

    const MenuAction from_list = ServerList(p, servers, c);
    if (from_list.type != MenuActionType::None) act = from_list;
    if (servers.empty()) {
        p.Bold(640.0f, kListY + 170.0f, searching ? "LOOKING FOR SERVERS" : "NO SERVER FOUND", 24.0f, TcLook::Hud, 1);
        p.Text(640.0f, kListY + 198.0f, "The list shows who plays in your own network. Friends elsewhere tell you their address: type it in above.", 16.0f, TcLook::Dim, 1);
    }

    p.Text(kX, kFoot + 17.0f, "A server of your own plays what is chosen under PLAY:", 14.0f, TcLook::Dim);
    p.Text(kX, kFoot + 35.0f, p.Fit(MapTitle(c.match.mod_name, c.match.map_name) + ", " + ModeTitle(c.match.mode, PlaysTcRules(c.match)) +
                                          (PlaysTcRules(c.match) ? ", " + TcPresetName(PresetOf(c.match.tc_server)) : "") + ", " + Thousands(c.match.bot_count) + " BOTS", 14.0f, 640.0f, TcFace::MenuMedium), 14.0f, TcLook::Hud);
    if (p.Button(kPanelX, kFoot, 172.0f, 40.0f, "HOST A SERVER")) {
        act.type = MenuActionType::HostDedicatedServer;
        act.match_config = c.loading = c.match;
        act.auto_join_hosted = true;
    }
    const bool can = one || !c.address.empty();
    if (p.Button(944.0f, kFoot, 240.0f, 40.0f, Txt("ID_M_JOIN", "JOIN"), can ? TcBtn::Main : TcBtn::Off, 25.0f) || (can && p.in.enter && (one || wrote))) act = Join(one, c);
    KeyHints(p, {{"ARROW KEYS", "CHOOSE"}, {"ENTER", "JOIN"}, {"ESC", "BACK"}, {"Q", ""}, {"E", ""}, {"TAB", "OTHER PAGES"}});
    return act;
}

MenuAction TcFront::ServerList(TcPen& p, const std::vector<const ServerListing*>& servers, const Choices& c) {
    MenuAction act;
    for (int i = 0; i < static_cast<int>(std::size(kServerColumns)); ++i) {
        const Column& h = kServerColumns[i];
        const bool hot = p.Hot(h.x, kHeadY, h.w, 30.0f), on = i == sort_;
        p.Down(h.x, kHeadY, h.w, 30.0f, hot ? Rgb(70, 128, 166, 0.95f) : Rgb(48, 110, 147, 0.92f), hot ? Rgb(60, 112, 146, 0.95f) : Rgb(38, 88, 118, 0.92f));
        const std::string name = Txt(h.id, h.plain);
        p.Bold(h.x + 9.0f, kHeadY + 20.5f, name, 16.0f, TcLook::Hud, 0, h.w - 30.0f);
        if (on) {
            const float x = h.x + h.w - 13.0f, y = kHeadY + 15.0f, k = sort_down_ ? -4.0f : 4.0f;
            p.Tri(x, y - k, x - 5.0f, y + k, x + 5.0f, y + k, Rgb(255, 255, 255, 0.9f));
        }
        if (!hot || !p.in.lmb_clicked) continue;
        sort_down_ = on && !sort_down_;
        sort_ = i;
    }
    p.Rect(kX, kListY, kW, kListH, Rgb(6, 10, 13, 0.55f));

    const auto found = std::find_if(servers.begin(), servers.end(), [&](const ServerListing* s) { return AddressOf(*s) == server_; });
    int at = found == servers.end() ? -1 : static_cast<int>(found - servers.begin());
    const int n = static_cast<int>(servers.size());
    const auto choose = [&](int i) {
        server_ = AddressOf(*servers[static_cast<size_t>(i)]);
        c.address = server_;
        at = i;
    };
    if (p.in.step_y != 0 && n > 0) {
        choose(std::clamp(at + p.in.step_y, 0, n - 1));
        const float y = static_cast<float>(at) * kServerStep;
        if (y < server_scroll_) server_scroll_ = y;
        else if (y + kServerRow > server_scroll_ + kListH) server_scroll_ = y + kServerRow - kListH;
    }
    Scroll(p, server_scroll_, kX, kListY, kW, kListH, static_cast<float>(n) * kServerStep, kServerStep);

    p.Clip(kX, kListY, kW, kListH);
    const bool inside = p.my >= kListY && p.my < kListY + kListH;
    for (int i = 0; i < n; ++i) {
        const ServerListing& s = *servers[static_cast<size_t>(i)];
        const float y = kListY + static_cast<float>(i) * kServerStep - server_scroll_, base = y + 19.5f;
        if (y + kServerRow <= kListY || y >= kListY + kListH) continue;
        const bool hot = inside && p.Hot(kX, y, kW - 6.0f, kServerRow);
        p.Row(kX, y, kW - 6.0f, kServerRow, i == at, hot);
        const auto cell = [&](int column, const std::string& text, TcLook look) {
            const Column& h = kServerColumns[column];
            p.Text(h.x + 9.0f, base, p.Fit(text, 17.0f, h.w - 14.0f, TcFace::MenuMedium), 17.0f, look);
        };
        cell(0, ServerName(s), TcLook::Hud);
        cell(1, MapTitle(s.mod_name, s.map_name), TcLook::Hud);
        cell(2, ModeTitle(s.mode, IsTcMap(s.mod_name, s.map_name)), TcLook::Hud);
        cell(3, PresetOn(s), TcLook::Hud);
        cell(4, std::to_string(s.human_count) + "/" + std::to_string(s.max_humans) + (s.bot_count > 0u ? "  +" + Thousands(s.bot_count) + " BOTS" : ""), TcLook::Hud);
        cell(5, std::to_string(static_cast<int>(s.ping_ms + 0.5f)), s.ping_ms < 40.0f ? TcLook::Friend : s.ping_ms < 100.0f ? TcLook::Hud : TcLook::Warning);
        if (!hot || !p.in.lmb_clicked) continue;
        const bool twice = i == at && p.ctx.time_sec - click_time_ < 0.40f;
        choose(i);
        click_time_ = p.ctx.time_sec;
        if (twice) act = Join(&s, c);
    }
    p.Unclip();
    return act;
}

// ---------------------------------------------------------------------------
// MY SOLDIER
// ---------------------------------------------------------------------------
MenuAction TcFront::Soldier(TcPen& p, TcMenu& pages, const Choices& c) {
    MenuAction act;
    constexpr float kPageY = 176.0f;
    const int go = p.Tabs(kX, 139.0f, 590.0f, 34.0f, {Txt("ID_M_TAB_KITS", "KITS"), Txt("ID_M_DOGTAGS", "DOG TAGS"), "AWARDS", Txt("ID_M_ASSIGNMENTS", "ASSIGNMENTS")}, soldier_page_, 20.0f);
    if (go >= 0) {
        soldier_page_ = go;
        award_scroll_ = 0.0f;
    }
    if (soldier_page_ == 2) {
        Awards(p);
        KeyHints(p, {{"ESC", "BACK"}, {"Q", ""}, {"E", ""}, {"TAB", "OTHER PAGES"}});
        return act;
    }
    if (soldier_page_ == 3) {
        assignments_.ShowAll(p);
        KeyHints(p, {{"ARROW KEYS", "CHOOSE"}, {"ESC", "BACK"}, {"Q", ""}, {"E", ""}, {"TAB", "OTHER PAGES"}});
        return act;
    }
    DeployRequest d = c.deploy;
    d.team = side_;
    d.loadout.SetTcRules(true);                                    // what is chosen here is worn on TC's maps
    if (soldier_page_ == 0) {
        const int side = p.Tabs(1024.0f, 139.0f, 160.0f, 34.0f, {"US", "RU"}, side_ - 1, 20.0f);
        if (side >= 0) side_ = static_cast<uint8_t>(side + 1);
        if (p.Button(861.0f, 139.0f, 160.0f, 34.0f, "RESET CLASS")) TcMenu::ResetClass(d);
    }
    if (d.kit == KitId::Medic) d.kit = KitId::Assault;
    const KitId kit = d.kit;
    p.Lower(kPageY - 97.0f);
    act = pages.ShowInFront(p, soldier_page_ == 0 ? TcPage::Customize : TcPage::DogTags, d);
    p.Lower(97.0f - kPageY);
    if (d.kit != kit) {
        c.deploy.kit = d.kit;
        c.deploy.spy = false;
    }
    d.loadout.SetTcRules(c.deploy.loadout.tc_rules);
    static_assert(std::is_trivially_copyable_v<PlayerLoadoutConfig>);
    if (std::memcmp(&d.loadout, &c.deploy.loadout, sizeof(d.loadout)) != 0) {
        c.deploy.loadout = d.loadout;
        act.type = MenuActionType::SaveLoadout;
        act.deploy_request = c.deploy;
    }
    if (soldier_page_ == 0) KeyHints(p, {{"ARROW KEYS", "CHOOSE"}, {"1", ""}, {"2", ""}, {"3", ""}, {"4", "CLASS"}, {"ESC", "BACK"}, {"Q", ""}, {"E", ""}, {"TAB", "OTHER PAGES"}});
    else KeyHints(p, {{"ESC", "BACK"}, {"Q", ""}, {"E", ""}, {"TAB", "OTHER PAGES"}});
    return act;
}

// Rank, ribbons and medals of the career. What is still to be won stays dark.
void TcFront::Awards(TcPen& p) {
    constexpr float kY = 176.0f, kListTop = 246.0f, kH = 412.0f, kCell = (kW - 8.0f) / 8.0f, kRow = 103.0f, kHead = 30.0f;
    const sim::TcCareer* career = TcCareerInUse();
    const TcRules* rules = career ? career->Rules() : nullptr;
    p.Bar(kX, kY, kW, 40.0f, TcBar::Orange);
    p.Panel(kX, kY + 40.0f, kW, kListTop + kH - kY - 40.0f);
    if (!rules || rules->awards.empty()) {
        p.Bold(640.0f, 420.0f, "NOTHING TO SEE HERE", 24.0f, TcLook::Hud, 1);
        p.Text(640.0f, 446.0f, "The awards could not be read.", 16.0f, TcLook::Dim, 1);
        return;
    }
    const uint32_t rank = career->Rank();
    const std::vector<TcRank>& ranks = rules->career.ranks;
    std::string name = "RANK " + std::to_string(rank);
    if (rank < ranks.size()) name += "   " + UpperText(Txt(ranks[rank].name_id.c_str(), ""));
    if (rank > 0u) {
        char icon[64];
        std::snprintf(icon, sizeof(icon), "ranks/icons/rank%03u", std::min(rank, 45u));
        p.Persistence(icon, kX + 7.0f, kY + 2.0f, 36.0f, 36.0f);
    }
    p.Bold(kX + (rank > 0u ? 52.0f : 12.0f), kY + 28.0f, name, 22.0f, TcLook::Dark, 0, 560.0f);
    p.Bold(kRight - 12.0f, kY + 28.0f, Thousands(static_cast<uint32_t>(std::max(0, career->Points()))) + " POINTS", 22.0f, TcLook::Dark, 2, 400.0f);
    p.Rect(kX, kY + 40.0f, kW, 4.0f, Rgb(0, 0, 0, 0.6f));
    p.Rect(kX, kY + 40.0f, kW * std::clamp(career->RankProgress(), 0.0f, 1.0f), 4.0f, Rgb(196, 230, 246));

    struct Part { TcAwardGroup group; const char* name; };
    const Part parts[] = {{TcAwardGroup::Ribbon, Txt("ID_M_RIBBONS", "RIBBONS")}, {TcAwardGroup::Medal, Txt("ID_M_MEDALS", "MEDALS")}};
    const std::vector<TcAward>& awards = rules->awards.awards;
    float all = 0.0f;
    std::vector<size_t> of[2];
    int won[2]{};
    for (size_t k = 0u; k < 2u; ++k) {
        for (size_t i = 0u; i < awards.size(); ++i) {
            if (awards[i].group != parts[k].group || !awards[i].possible) continue;
            of[k].push_back(i);
            if (career->Won(i) > 0) ++won[k];
        }
        all += kHead + static_cast<float>((of[k].size() + 7u) / 8u) * kRow;
    }
    award_scroll_ += static_cast<float>(p.in.step_y) * kRow;
    Scroll(p, award_scroll_, kX, kListTop, kW, kH, all, kRow);
    std::string told = "Point at one of them to see what it is given for.";
    p.Clip(kX, kListTop, kW, kH);
    const bool inside = p.my >= kListTop && p.my < kListTop + kH;
    float y = kListTop - award_scroll_;
    for (size_t k = 0u; k < 2u; ++k) {
        p.Bold(kX + 12.0f, y + 21.0f, parts[k].name + std::string("   ") + std::to_string(won[k]) + " OF " + std::to_string(of[k].size()), 16.0f, TcLook::Friend);
        y += kHead;
        for (size_t i = 0u; i < of[k].size(); ++i) {
            const TcAward& a = awards[of[k][i]];
            const int32_t times = career->Won(of[k][i]);
            const float x = kX + static_cast<float>(i % 8u) * kCell, ty = y + static_cast<float>(i / 8u) * kRow;
            if (ty + kRow <= kListTop || ty >= kListTop + kH) continue;
            const bool hot = inside && p.Hot(x + 2.0f, ty + 2.0f, kCell - 4.0f, kRow - 4.0f);
            p.Rect(x + 2.0f, ty + 2.0f, kCell - 4.0f, kRow - 4.0f, times > 0 ? Rgb(90, 140, 168, hot ? 0.34f : 0.18f) : Rgb(60, 72, 80, hot ? 0.30f : 0.12f));
            const float side = k == 0u ? kCell - 10.0f : kRow - 34.0f;           // a ribbon is a strip in the middle of its square picture
            p.Persistence(a.image.c_str(), x + (kCell - side) * 0.5f, ty + 42.0f - side * 0.5f, side, side, times > 0 ? Rgb(255, 255, 255) : Rgb(80, 94, 102, 0.55f));
            p.Bold(x + kCell * 0.5f, ty + kRow - 12.0f, UpperText(Txt(a.name.c_str(), a.code.c_str())), 12.0f, times > 0 ? TcLook::Hud : TcLook::Dim, 1, kCell - 12.0f);
            if (times > 1) p.Bold(x + kCell - 9.0f, ty + 20.0f, "x" + std::to_string(times), 16.0f, TcLook::Orange, 2);
            if (hot) told = Txt(a.text.c_str(), "");
        }
        y += static_cast<float>((of[k].size() + 7u) / 8u) * kRow;
    }
    p.Unclip();
    p.Text(kX + 12.0f, kY + 62.0f, p.Fit(told, 15.0f, kW - 24.0f, TcFace::MenuMedium), 15.0f, TcLook::Hud);
}

// ---------------------------------------------------------------------------
// QUIT
// ---------------------------------------------------------------------------
MenuAction TcFront::Quit(TcPen& p, const Choices& c) {
    MenuAction act;
    p.Panel(400.0f, 290.0f, 480.0f, 140.0f);
    p.Bold(640.0f, 340.0f, "BACK TO WINDOWS?", 28.0f, TcLook::Hud, 1);
    if (p.Button(420.0f, 372.0f, 218.0f, 40.0f, "STAY")) GoTo(Tab::Play, c);
    if (p.Button(642.0f, 372.0f, 218.0f, 40.0f, NameOf(Tab::Quit), TcBtn::Main, 22.0f) || p.in.enter) act.type = MenuActionType::QuitApp;
    KeyHints(p, {{"ENTER", "QUIT"}, {"ESC", "BACK"}, {"Q", ""}, {"E", ""}, {"TAB", "OTHER PAGES"}});
    return act;
}

} // namespace turncoat::ui

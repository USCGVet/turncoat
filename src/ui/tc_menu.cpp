#include "tc_menu.h"

#include "tc_menu_guns.h"
#include "tc_menu_pen.h"

#include "../core/tc_map_view.h"
#include "../core/tc_ui_cost.h"
#include "../core/tc_ui_theme.h"
#include "../sim/tc_career.h"

#include <cstring>
#include <initializer_list>
#include <utility>

namespace turncoat::ui {
namespace {

bool g_without_assets = false, g_without_pictures = false;

const char* ModeName(uint8_t mode) {
    switch (static_cast<GameMode>(mode)) {
    case GameMode::Rush:            return Txt("ID_M_GAMEMODE_RUSH", "RUSH");
    case GameMode::SquadRush:       return Txt("ID_M_GAMEMODE_SQUADRUSH", "SQUAD RUSH");
    case GameMode::TeamDeathmatch:  return Txt("ID_M_GAMEMODE_TEAMDEATHMATCH", "TEAM DEATHMATCH");
    case GameMode::SquadDeathmatch: return Txt("ID_M_GAMEMODE_SQUADDEATHMATCH", "SQUAD DEATHMATCH");
    case GameMode::Domination:      return Txt("ID_M_GAMEMODE_DOMINATION", "CONQUEST DOMINATION");
    case GameMode::GunMaster:       return Txt("ID_M_GAMEMODE_GUNMASTER", "GUN MASTER");
    default:                        return Txt("ID_M_GAMEMODE_CONQUEST_LARGE", "CONQUEST LARGE");
    }
}

// Where only one side has a base TC calls it an assault
const char* ModeName(const RenderFrameData& f) {
    const auto base = [](const ControlPointState& c) { return c.unable_to_change_team; };
    if (static_cast<GameMode>(f.hud.tc.mode) == GameMode::Conquest && f.stats.map_name.starts_with("XP") &&
        std::count_if(f.control_points.begin(), f.control_points.end(), base) == 1) return Txt("ID_M_GAMEMODE_CONQUEST_ASSAULT_LARGE", "CONQUEST ASSAULT LARGE");
    return ModeName(f.hud.tc.mode);
}

std::string LevelName(const RenderFrameData& f) {
    std::string map = UpperText(f.stats.map_name);
    if (map.empty()) map = "MP_SUBWAY";
    std::string words = map; // STRIKE_AT_KARKAND is not one of TC's own
    std::replace(words.begin(), words.end(), '_', ' ');
    const char* plain = map == "MP_SUBWAY" ? "OPERATION METRO" : map == "XP2_SKYBAR" ? "ZIBA TOWER" : words.c_str();
    return Txt(("ID_M_LEVELNAME_" + map).c_str(), plain);
}

// Letters of the flags, in the order the HUD counts them.
char FlagLetter(const RenderFrameData& f, int cp) {
    char letter = 'A';
    for (int i = 0; i < cp && static_cast<size_t>(i) < f.control_points.size(); ++i) {
        if (!f.control_points[static_cast<size_t>(i)].unable_to_change_team) ++letter;
    }
    return letter;
}

struct SquadLine { uint8_t id = 0u; int players = 0; bool locked = false; };

std::vector<SquadLine> SquadsOf(const RenderFrameData& f) {
    std::vector<SquadLine> out;
    const TcMatchHud& m = f.hud.tc;
    for (const TcSquadInfo& q : m.squads) if (q.id) out.push_back({q.id, q.players, q.locked});
    if (out.empty()) {
        for (const TcScoreRow& r : m.score_rows) {
            if (r.team != OwnTeam(f) || r.squad == 0u) continue;
            auto it = std::find_if(out.begin(), out.end(), [&](const SquadLine& l) { return l.id == r.squad; });
            if (it == out.end()) out.push_back({r.squad, 1, false});
            else ++it->players;
        }
    }
    if (m.squad_id && std::none_of(out.begin(), out.end(), [&](const SquadLine& l) { return l.id == m.squad_id; })) {
        out.push_back({m.squad_id, static_cast<int>(m.squad.size()), false});
    }
    std::sort(out.begin(), out.end(), [](const SquadLine& a, const SquadLine& b) { return a.id < b.id; });
    return out;
}


// A server counts for nobody and does not know the player's rank; their own career does
uint8_t OwnRank(uint8_t told) {
    const sim::TcCareer* const c = told == 0u ? TcCareerInUse() : nullptr;
    return c ? static_cast<uint8_t>(std::min(255u, c->Rank())) : told;
}
} // namespace

bool TcMenu::Handles(const MenuContext& ctx, AppScreen screen) {
    if (!HasPictures()) return false;
    if (screen == AppScreen::Options) return true; // the same on every map
    if (!ctx.frame || !ctx.frame->hud.tc.active) return false;
    switch (screen) {
    case AppScreen::DeployScreen:
    case AppScreen::Playing:
    case AppScreen::PauseMenu:
    case AppScreen::DeathCam:
    case AppScreen::RoundEnd: return true;
    default: return false;
    }
}

void TcMenu::DrawWithoutAssets(bool on) { g_without_assets = on; }
void TcMenu::KeepPlainPages(bool on) { g_without_pictures = on; }
bool TcMenu::HasPictures() { return !g_without_pictures && (g_without_assets || assets::GetTcUiAssets()); }

void PrepareTcFrame(RenderFrameData& f, const DeployRequest& deploy) {
    TcMatchHud& m = f.hud.tc;
    if (!m.active || f.hud.player_alive) return;
    const uint8_t team = UniformOf(deploy.team);
    if (m.side != 0u) { // the four of Squad Deathmatch have the same places to come back to
        m.side = static_cast<uint8_t>(1u + SideIndex(deploy.team));
        f.hud.player_team = team;
        return;
    }
    if (f.hud.player_team != team) {
        f.hud.player_team = team;
        m.spawns.clear();
    }
    if (!m.spawns.empty()) return;
    for (size_t i = 0u; i < f.control_points.size(); ++i) {
        const ControlPointState& cp = f.control_points[i];
        const bool own = cp.owner_team == team;
        if (cp.unable_to_change_team && !own) continue;
        TcSpawnOption o;
        o.kind = cp.unable_to_change_team ? TcSpawnKind::Base : TcSpawnKind::Flag;
        o.ref = static_cast<int32_t>(i);
        o.pos = cp.pos;
        o.available = own;
        if (cp.unable_to_change_team) std::snprintf(o.label, sizeof(o.label), "%s BASE", TeamName(team));
        else std::snprintf(o.label, sizeof(o.label), "FLAG %c", FlagLetter(f, static_cast<int>(i)));
        if (!own) std::snprintf(o.reason, sizeof(o.reason), "%s", cp.owner_team == 0 ? "NOT HELD" : "ENEMY HOLDS IT");
        m.spawns.push_back(o);
    }
}

SquadOrderType TcOrderAtAim(const RenderFrameData& f) {
    float best = 0.35f;
    SquadOrderType order = SquadOrderType::AttackFlag;
    for (const ControlPointState& cp : f.control_points) {
        const Vec3 to = cp.pos - f.camera_pos;
        const float aim = dot(to, f.camera_fwd) / std::max(1.0f, length(to));
        if (aim <= best || cp.unable_to_change_team) continue;
        best = aim;
        order = cp.owner_team == f.hud.player_team ? SquadOrderType::DefendFlag : SquadOrderType::AttackFlag;
    }
    return order;
}

MenuAction TcMenu::Build(const MenuContext& ctx, const UiMouseInput& mouse, UiDrawList& dl, DeployRequest& deploy,
                          OptionsState& options, AppScreen& screen, AppScreen& options_return) {
    static TcUiCost cost("screens");
    const TcUiCost::Scope timed(cost);
    TcPen p(ctx, mouse, dl);
    if (screen != last_screen_) {
        opened_ = ctx.time_sec;
        auto_deploy_ = false;
        picker_ = TcSlot::Count;
        drag_option_ = option_row_ = -1;
        naming_ = false;
        key_wait_ = {};
        sure_until_ = -1.0f;
        end_board_ = show_rules_ = false;
        asks_ = MenuActionType::None;
        end_countdown_ = 0.0f;
        round_.reset();
        page_ = next_page_;
        last_screen_ = screen;
    }
    next_page_ = TcPage::Deploy;
    if (deploy.kit == KitId::Medic) deploy.kit = KitId::Assault;
    dl.show_cursor = true;
    dl.draw_ingame_hud = false;

    const bool pages = screen == AppScreen::DeployScreen || screen == AppScreen::PauseMenu;
    const int page = static_cast<int>(screen) * 8 + (pages ? static_cast<int>(page_) : 0);
    const KitId kit = deploy.kit;
    MenuAction act = Show(p, deploy, options, screen, options_return);
    const uint8_t menu_sound = SoundOf(p, page, deploy.kit != kit || act.type == MenuActionType::DeployPlayer);
    if (act.ui_sound == 0u) act.ui_sound = menu_sound;
    return act;
}

// TC's menus know three sounds: another page, something chosen, the mouse or the arrow keys on something new.
uint8_t TcMenu::SoundOf(const TcPen& p, int page, bool chosen, bool stepped) {
    const bool other = page != heard_page_;
    const bool same = heard_[0] == p.hot_x && heard_[1] == p.hot_y && heard_[2] == p.hot_w && heard_[3] == p.hot_h;
    const bool moved = p.mx != heard_x_ || p.my != heard_y_;        // not when a list scrolls under it
    heard_page_ = page;
    heard_[0] = p.hot_x;
    heard_[1] = p.hot_y;
    heard_[2] = p.hot_w;
    heard_[3] = p.hot_h;
    heard_x_ = p.mx;
    heard_y_ = p.my;
    if (!p.dl.show_cursor) return 0u;
    if (other) return 3u;
    if (chosen || (p.hot_w > 0.0f && p.in.lmb_clicked)) return 2u;
    return stepped || (p.hot_w > 0.0f && !same && moved) ? 1u : 0u;
}

MenuAction TcMenu::ShowInFront(TcPen& p, TcPage page, DeployRequest& deploy) {
    if (deploy.kit == KitId::Medic) deploy.kit = KitId::Assault;
    in_front_ = true;
    MenuAction act;
    if (page == TcPage::Customize) act = Customize(p, deploy);
    else if (page == TcPage::DogTags) DogTags(p);
    in_front_ = false;
    return act;
}

MenuAction TcMenu::OptionsInFront(TcPen& p, OptionsState& options) {
    AppScreen stays = AppScreen::Options;
    in_front_ = true;
    const MenuAction act = Options(p, options, stays, AppScreen::MainMenu);
    in_front_ = false;
    return act;
}

MenuAction TcMenu::Show(TcPen& p, DeployRequest& deploy, OptionsState& options, AppScreen& screen, AppScreen& options_return) {
    const MenuContext& ctx = p.ctx;
    const UiMouseInput& mouse = p.in;
    UiDrawList& dl = p.dl;
    switch (screen) {
    case AppScreen::DeployScreen:
    case AppScreen::PauseMenu:
        if (page_ == TcPage::Customize) return Customize(p, deploy);
        if (page_ == TcPage::Squad) return Squad(p, deploy, screen);
        if (page_ == TcPage::DogTags) { DogTags(p); return {}; }
        return screen == AppScreen::PauseMenu ? Pause(p, deploy, options, screen, options_return) : Deploy(p, deploy, screen);
    case AppScreen::Options: return Options(p, options, screen, options_return);
    case AppScreen::RoundEnd: return RoundEnd(p);
    case AppScreen::DeathCam: {
        // The HUD shows the kill card and the medic's chances; only a dead soldier may go on early
        MenuAction act;
        dl.show_cursor = false;
        dl.draw_ingame_hud = true;
        if (ctx.frame->hud.show_scoreboard) Scoreboard(p, true);
        const bool dead = ctx.frame->hud.tc.life == TcLifeState::Dead;
        if (dead && ctx.time_sec - opened_ > 0.6f && (mouse.enter || mouse.typed_char == ' ')) act.type = MenuActionType::OpenDeployScreen;
        return act;
    }
    default:
        dl.show_cursor = false;
        dl.draw_ingame_hud = true;
        if (ctx.frame->hud.show_scoreboard) Scoreboard(p, true);
        return {};
    }
}

// ---------------------------------------------------------------------------
// Frame
// ---------------------------------------------------------------------------

void TcMenu::Backdrop(TcPen& p, float shade) { if (!in_front_) p.Backdrop(shade); }

void TcMenu::Title(TcPen& p, const std::string& path, const std::string& name) {
    if (in_front_) return;
    if (last_screen_ == AppScreen::DeployScreen) {
        PageTabs(p);
    } else {
        p.Bold(96.0f, 42.0f, path, 19.0f, TcLook::Hud, 0, 640.0f);
        p.Bold(94.0f, 84.0f, name, 47.0f, TcLook::Hud, 0, 670.0f);
    }
    if (!p.ctx.status_banner.empty()) p.Bold(1184.0f, 84.0f, p.ctx.status_banner, 15.0f, TcLook::Warning, 2, last_screen_ == AppScreen::DeployScreen ? 300.0f : 400.0f);
}

// Between two lives TC on a PC has no title but its tabs at 96, 54, 192 wide each (spawnscreenpc: TabBar_01). DOG TAGS is ours.
void TcMenu::PageTabs(TcPen& p) {
    const RenderFrameData& f = *p.ctx.frame;
    const bool kits = f.hud.tc.gun.list.empty(); // in Gun Master nobody has one of their own
    const std::vector<TcPage> kPages = kits ? std::vector<TcPage>{TcPage::Deploy, TcPage::Squad, TcPage::Customize, TcPage::DogTags}
                                             : std::vector<TcPage>{TcPage::Deploy, TcPage::Squad, TcPage::DogTags};
    p.Bold(96.0f, 42.0f, std::string(ModeName(f)) + " / " + LevelName(f) + " /", 19.0f, TcLook::Hud, 0, 770.0f);
    const int count = static_cast<int>(std::size(kPages));
    int at = 0;
    while (at < count - 1 && kPages[at] != page_) ++at;
    std::vector<std::string> names = {Txt("ID_M_TAB_SPAWN", "DEPLOY"), Txt("ID_M_TAB_SQUAD", "SQUAD"), Txt("ID_M_TAB_CUSTOMIZE", "CUSTOMIZE"), Txt("ID_M_DOGTAGS", "DOG TAGS")};
    if (!kits) names.erase(names.begin() + 2);
    int go = p.Tabs(96.0f, 54.0f, 774.0f, 34.0f, names, at);
    if (go < 0 && p.TabStep() != 0) go = (at + p.TabStep() + count) % count;
    if (go < 0 || go == at) return;
    page_ = kPages[go];
    picker_ = TcSlot::Count;
}

void TcMenu::TicketBoxes(TcPen& p, float x, float y, float w, float h) {
    const RenderFrameData& f = *p.ctx.frame;
    const uint8_t own = OwnTeam(f), other = own == 2u ? 1u : 2u;
    const float half = (w - 2.0f) * 0.5f, base = y + h * 0.5f + 7.0f;
    auto count = [&](uint8_t team) {
        const TcMatchHud& m = f.hud.tc;
        if (f.hud.rush_active && m.attackers && m.attackers != team) return std::string("-");
        return std::to_string(std::max(0, m.tickets[team]));
    };
    p.Bar(x, y, half, h, TcBar::Friend);
    p.Bar(x + half + 2.0f, y, half, h, TcBar::Enemy);
    p.Bold(x + 10.0f, base, TeamName(own), 20.0f, TcLook::Hud);
    p.Bold(x + half - 10.0f, base, count(own), 20.0f, TcLook::Hud, 2);
    p.Bold(x + half + 12.0f, base, count(other), 20.0f, TcLook::Hud);
    p.Bold(x + w - 10.0f, base, TeamName(other), 20.0f, TcLook::Hud, 2);
}

// TC's four boxes for the squads of Squad Deathmatch, always in the same order. Where one may choose, a click changes over.
void TcMenu::SquadBoxes(TcPen& p, float x, float y, float w, float h, DeployRequest* choose) {
    const RenderFrameData& f = *p.ctx.frame;
    const float wide = (w - 6.0f) * 0.25f, base = y + h * 0.5f + 6.5f;
    for (uint8_t side = 1u; side <= kMaxSides; ++side, x += wide + 2.0f) {
        const std::string kills = std::to_string(std::max(0, TcTicketsOf(f.hud.tc, side)));
        const bool own = side == OwnTeam(f), hot = choose && !own && p.Hot(x, y, wide, h);
        p.Bar(x, y, wide, h, own ? TcBar::Friend : hot ? TcBar::Orange : TcBar::Enemy);
        const TcLook look = hot ? TcLook::Dark : TcLook::Hud;
        p.Bold(x + 6.0f, base, SideName(f, side), 18.0f, look, 0, wide - 16.0f - p.Width(kills, 18.0f, TcFace::MenuBold));
        p.Bold(x + wide - 5.0f, base, kills, 18.0f, look, 2);
        if (hot && p.in.lmb_clicked) choose->team = side;
    }
}

// ---------------------------------------------------------------------------
// Deploy screen
// ---------------------------------------------------------------------------

bool TcMenu::ChooseSpawn(const TcPen& p) {
    const std::vector<TcSpawnOption>& s = p.ctx.frame->hud.tc.spawns;
    spawn_option_ = -1;
    for (size_t i = 0u; i < s.size(); ++i) {
        if (s[i].kind == spawn_kind_ && s[i].ref == spawn_ref_ && (s[i].available || s[i].wait)) spawn_option_ = static_cast<int>(i);
    }
    // Any other spy is just as good, and as long as there is none one waits
    for (size_t i = 0u; i < s.size() && spawn_option_ < 0 && spawn_kind_ == TcSpawnKind::Spy; ++i) {
        if (s[i].kind == TcSpawnKind::Spy && (s[i].available || s[i].wait)) spawn_option_ = static_cast<int>(i);
    }
    if (spawn_option_ < 0 && WantsSpy()) auto_deploy_ = false; // the spy is no more: nobody ends up elsewhere without having asked for it
    // The chosen point is gone: back to the base, else to whatever is open
    for (int pass = 0; pass < 2 && spawn_option_ < 0; ++pass) {
        for (size_t i = 0u; i < s.size() && spawn_option_ < 0; ++i) {
            if (s[i].available && (pass == 1 || s[i].kind == TcSpawnKind::Base)) spawn_option_ = static_cast<int>(i);
        }
    }
    if (spawn_option_ < 0) return false;
    spawn_kind_ = s[static_cast<size_t>(spawn_option_)].kind;
    spawn_ref_ = s[static_cast<size_t>(spawn_option_)].ref;
    return true;
}

void TcMenu::SpawnList(TcPen& p, DeployRequest& deploy, bool live) {
    const RenderFrameData& f = *p.ctx.frame;
    const TcMatchHud& m = f.hud.tc;
    const float x = 769.0f, w = 415.0f;
    const float row = std::min(29.0f, 335.0f / static_cast<float>(m.spawns.size() + 1u)); // maps of TC2 can have eight flags and more
    const float small = std::min(1.0f, row / 23.0f); // of letters and signs where the rows are low
    float y = 133.0f;
    p.Panel(x, y, w, 391.0f);
    const bool was = p.live;
    p.live = live;

    auto heading = [&](const std::string& left, const std::string& right) {
        p.Bar(x, y, w, 24.0f, TcBar::Teal);
        p.Bold(x + 10.0f, y + 17.5f, left, 15.0f, TcLook::Hud);
        p.Bold(x + w - 10.0f, y + 17.5f, right, 15.0f, TcLook::Hud, 2);
        y += 25.0f;
    };
    auto line = [&](size_t i) {
        const TcSpawnOption& o = m.spawns[i];
        const bool chosen = static_cast<int>(i) == spawn_option_, hot = p.Hot(x, y, w, row - 1.0f);
        const bool may = o.available || o.wait;
        const float a = o.available || (chosen && may) ? 1.0f : (may ? 0.62f : 0.45f);
        p.Row(x, y, w, row - 1.0f, chosen, hot && may);
        TcLook look = TcLook::Friend;
        const float ix = x + 18.0f, iy = y + std::min(14.0f, 0.5f * row);
        switch (o.kind) {
        case TcSpawnKind::Base:
            p.Icon("iconsingame/mc_iconsingamebig/friendlybase", ix, iy, 0.50f * small, {1.0f, 1.0f, 1.0f, a});
            break;
        case TcSpawnKind::Flag: {
            const bool known = o.ref >= 0 && static_cast<size_t>(o.ref) < f.control_points.size();
            const int owner = known ? f.control_points[static_cast<size_t>(o.ref)].owner_team : 0;
            const bool own = owner == OwnTeam(f);
            p.Icon(own ? "iconsingame/mc_iconsingamesmall/friendlyflag" : (owner == 0 ? "iconsingame/mc_iconsingamesmall/neutralflag"
                                                                                       : "iconsingame/mc_iconsingamesmall/enemyflag"), ix, iy, small);
            const char letter[2] = {FlagLetter(f, o.ref), 0};
            p.Bold(ix, iy + 4.6f * small, letter, 13.0f * small, TcLook::Plain, 1);
            look = own ? TcLook::Friend : (owner == 0 ? TcLook::Neutral : TcLook::Enemy);
            break;
        }
        case TcSpawnKind::SquadMate: {
            uint8_t cls = 0u;
            bool leader = false;
            for (const TcSquadMate& q : m.squad) if (q.soldier == o.ref) { cls = q.cls; leader = q.leader; }
            p.Icon(SmallClassIcon(cls), ix, iy, small, {1.0f, 1.0f, 1.0f, a});
            if (leader) p.Icon("iconsingame/mc_iconsingamesmall/squadleader", ix + 18.0f, iy, 0.9f, {1.0f, 1.0f, 1.0f, a});
            look = TcLook::Squad;
            break;
        }
        case TcSpawnKind::Beacon:
            p.Icon("iconsingame/mc_iconsingamebig/radiobeacon", ix, iy, 0.42f * small, {1.0f, 1.0f, 1.0f, a});
            look = TcLook::Squad;
            break;
        case TcSpawnKind::Vehicle:
            p.Icon(TcWheelIcon(o.ref >= 0 && static_cast<size_t>(o.ref) < m.wheel_kinds.size() ? m.wheel_kinds[static_cast<size_t>(o.ref)] : uint8_t{ 0u }), ix, iy, 0.62f * small, {1.0f, 1.0f, 1.0f, a});
            break;
        case TcSpawnKind::Spy:
            p.SpyMark(ix, iy, a);
            look = TcLook::Spy;
            break;
        case TcSpawnKind::SpyBeacon:
            p.Icon("iconsingame/mc_iconsingamebig/radiobeacon", ix, iy, 0.42f * small, {0.86f, 0.74f, 1.0f, a});
            look = TcLook::Spy;
            break;
        }
        std::string label = o.label;
        if (o.kind == TcSpawnKind::Flag && o.ref >= 0 && static_cast<size_t>(o.ref) < f.control_points.size() &&
            !f.control_points[static_cast<size_t>(o.ref)].name.empty()) {
            label = UpperText(f.control_points[static_cast<size_t>(o.ref)].name);
        }
        const float tx = x + (o.kind == TcSpawnKind::SquadMate ? 50.0f : 38.0f);
        p.Bold(tx, y + std::min(19.5f, 0.5f * row + 5.5f * small), label, 16.0f * small, chosen ? TcLook::Hud : look, 0, 230.0f, a);
        if ((o.kind == TcSpawnKind::SquadMate || o.kind == TcSpawnKind::Spy) && m.IsAi(o.ref)) p.AiMark(tx + std::min(230.0f, p.Width(label, 16.0f * small, TcFace::MenuBold)) + 13.0f * small, iy, 7.4f * small, a);
        if (!o.available) p.Bold(x + w - 10.0f, y + std::min(19.0f, 0.5f * row + 4.6f * small), chosen && o.wait && auto_deploy_ ? "YOU ARE NEXT" : o.reason, 13.0f * small, may ? TcLook::Hud : TcLook::Warning, 2, may ? 170.0f : 120.0f, 0.9f);
        else if (chosen) p.Icon("list/check", x + w - 26.0f, y + 4.0f * small, 0.9f * small);
        if (hot && p.in.lmb_clicked && may) {
            spawn_kind_ = o.kind;
            spawn_ref_ = o.ref;
            if (WantsSpy()) deploy.spy = false; // next to them, not in their place
            const bool twice = last_click_option_ == static_cast<int>(i) && p.ctx.time_sec - last_click_ < 0.4f;
            last_click_option_ = twice ? -2 : static_cast<int>(i);      // -2: go
            last_click_ = p.ctx.time_sec;
        }
        y += row;
    };

    char t[40];
    // First of all the spy, for whoever wants to join them
    for (size_t i = 0u; i < m.spawns.size(); ++i) if (m.spawns[i].kind == TcSpawnKind::Spy || m.spawns[i].kind == TcSpawnKind::SpyBeacon) line(i);
    if (m.squad_id) {
        std::snprintf(t, sizeof(t), "%zu/4", m.squad.size());
        heading("SQUAD " + (m.squad_name[0] ? std::string(m.squad_name) : SquadLabel(m.squad_id)), t);
        for (size_t i = 0u; i < m.spawns.size(); ++i) if (m.spawns[i].kind == TcSpawnKind::SquadMate) line(i);
    } else {
        heading("NO SQUAD", "");
        const bool hot = p.Hot(x, y, w, row - 1.0f);
        p.Row(x, y, w, row - 1.0f, false, hot);
        p.Bold(x + 38.0f, y + 19.5f, "JOIN A SQUAD", 16.0f, TcLook::Squad);
        if (hot && p.in.lmb_clicked) page_ = TcPage::Squad;
        y += row;
    }
    for (size_t i = 0u; i < m.spawns.size(); ++i) if (m.spawns[i].kind == TcSpawnKind::Beacon) line(i);
    y += 6.0f;
    heading("TEAM " + std::string(SideName(f, OwnTeam(f))), "");
    for (size_t i = 0u; i < m.spawns.size(); ++i) if (m.spawns[i].kind <= TcSpawnKind::Flag) line(i);
    for (size_t i = 0u; i < m.spawns.size(); ++i) if (m.spawns[i].kind == TcSpawnKind::Vehicle && y + row < 640.0f) line(i); // the rest are on the map
    p.live = was;
}

void TcMenu::ClassBar(TcPen& p, DeployRequest& deploy, bool live) {
    TcSoldierClass cls = KitToTcSoldierClass(deploy.kit);
    const TcSpyHud& spy = p.ctx.frame->hud.tc.spy;
    if (!spy.allowed) deploy.spy = false;
    const float more = spy.allowed ? 66.0f : 0.0f;          // room for a fifth kit
    const auto place = [&](float x) { return 360.0f + more + (x - 360.0f) * (824.0f - more) / 824.0f; };
    const bool was = p.live;
    p.live = live;
    const bool joins = !deploy.spy && WantsSpy();           // whatever they have chosen, there they get what the spy's comrades have
    p.Bar(96.0f, 526.0f, 262.0f + more, 30.0f, TcBar::Orange);
    const char* as = Txt("ID_M_SPAWN_DEPLOY_AS", "DEPLOY AS");
    p.Bold(102.0f, 547.0f, as, 17.0f, TcLook::Dark);
    p.Bold(102.0f + p.Width(as, 17.0f, TcFace::MenuBold) + 7.0f, 547.0f, deploy.spy ? "SPY" : (joins ? "THE SPY'S COMRADE" : ClassName(cls)), 17.0f, TcLook::Hud);
    p.Bar(360.0f + more, 526.0f, 824.0f - more, 30.0f, TcBar::Dark);
    if (joins) {
        p.Bold(place(368.0f), 546.5f, "THE SAME FOR EVERY KIT", 15.0f, TcLook::Hud);
    } else if (!deploy.spy) {
        p.Bold(place(368.0f), 546.5f, Txt("ID_M_CUST_ACCESSORIES", "ACCESSORIES"), 15.0f, TcLook::Hud);
        p.Bold(place(613.0f), 546.5f, Txt("ID_M_SPAWN_CHANGE_ITEM", "CHANGE ITEM"), 15.0f, TcLook::Hud);
    } else {
        const std::vector<TcSpawnOption>& to = p.ctx.frame->hud.tc.spawns;
        const bool joinable = std::any_of(to.begin(), to.end(), [](const TcSpawnOption& o) { return o.kind == TcSpawnKind::Spy; });
        std::string line = "ONE FOR EACH SIDE";
        if (spy.who[0]) line = UpperText(spy.who) + " HAS THE PLACE" + (!spy.overrule ? "" : auto_deploy_ ? ". YOU ARE NEXT" : joinable ? ". BE NEXT, OR JOIN THEM IN THE LIST ABOVE" : ". YOU CAN BE NEXT");
        p.Bold(place(368.0f), 546.5f, line, 15.0f, TcLook::Spy, 0, 735.0f);
    }

    p.Down(360.0f + more, 557.0f, 824.0f - more, 64.0f, Rgb(128, 152, 172, 0.90f), Rgb(96, 116, 132, 0.90f));
    for (int i = 0; i < 4; ++i) {
        const TcSoldierClass c = static_cast<TcSoldierClass>(i);
        const float x = 96.0f + static_cast<float>(i) * 66.0f;
        const bool on = c == cls && !deploy.spy, hot = p.Hot(x, 557.0f, 64.0f, 64.0f);
        if (on) p.Down(x, 557.0f, 64.0f, 64.0f, Rgb(248, 250, 252, 0.98f), Rgb(190, 200, 207, 0.98f));
        else if (hot) p.Down(x, 557.0f, 64.0f, 64.0f, Rgb(92, 128, 152, 0.96f), Rgb(82, 110, 130, 0.96f));
        else p.Down(x, 557.0f, 64.0f, 64.0f, Rgb(38, 53, 62, 0.94f), Rgb(48, 67, 78, 0.94f));
        p.Picture(ClassPicture(c), x + 9.0f, 566.0f, 46.0f, 46.0f, on ? Rgb(16, 24, 32) : Rgb(255, 255, 255, hot ? 1.0f : 0.88f));
        const char number[2] = {static_cast<char>('1' + i), 0};
        p.Ink(x + 5.0f, 569.0f, number, 11.0f, on ? Rgb(16, 24, 32, 0.8f) : Rgb(200, 220, 232, 0.6f));
        if ((hot && p.in.lmb_clicked) || (live && p.in.typed_char == number[0])) {
            deploy.kit = TcClassKit(c);
            deploy.spy = false;
            cls = c;
            grid_slot_ = TcSlot::Count;
        }
    }
    if (spy.allowed) {
        const float x = 360.0f;
        const bool on = deploy.spy, hot = p.Hot(x, 557.0f, 64.0f, 64.0f);
        if (on) p.Down(x, 557.0f, 64.0f, 64.0f, Rgb(232, 214, 255, 0.98f), Rgb(178, 132, 250, 0.98f));
        else if (hot) p.Down(x, 557.0f, 64.0f, 64.0f, Rgb(112, 88, 160, 0.96f), Rgb(96, 74, 140, 0.96f));
        else p.Down(x, 557.0f, 64.0f, 64.0f, Rgb(50, 40, 78, 0.94f), Rgb(62, 50, 96, 0.94f));
        p.Picture("ui/art/persistence/weapons/knife", x + 6.0f, 578.0f, 52.0f, 24.0f, on ? Rgb(24, 12, 44) : Rgb(236, 224, 255, hot ? 1.0f : 0.88f));
        p.Ink(x + 5.0f, 569.0f, "5", 11.0f, on ? Rgb(24, 12, 44, 0.8f) : Rgb(214, 196, 240, 0.6f));
        if ((hot && p.in.lmb_clicked) || (live && p.in.typed_char == '5')) {
            deploy.spy = true;
            picker_ = TcSlot::Count;
            if (WantsSpy()) spawn_kind_ = TcSpawnKind::Base; // in their place, not next to them
        }
    }
    if (deploy.spy || joins) {
        const auto card = [&](float x, const char* picture, const char* name, float w, float h) {
            p.Down(x, 561.0f, 112.0f, 56.0f, Rgb(38, 53, 62, 0.94f), Rgb(48, 67, 78, 0.94f));
            p.Picture(picture, x + 56.0f - 0.5f * w, 583.0f - 0.5f * h, w, h, Rgb(236, 224, 255));
            p.Bold(x + 56.0f, 612.0f, name, 12.0f, TcLook::Hud, 1, 106.0f);
        };
        const TcUiName knife = TcKnifeUi(static_cast<uint8_t>(TcItemInUse(TcSlot::Knife, cls, deploy.team, deploy.loadout)));
        card(430.0f, (std::string("ui/art/persistence/") + knife.picture).c_str(), knife.name, 76.0f, 35.0f);
        if (joins) {
            card(544.0f, "ui/art/persistence/kititem/claymore", "2 CLAYMORES", 76.0f, 35.0f);
            p.Bold(668.0f, 577.0f, "THEIR UNIFORM, AND RIGHT NEXT TO THE SPY", 14.0f, TcLook::Hud, 0, 510.0f);
            p.Ink(668.0f, 594.0f, "Lay the claymores [4] first, then use the knife from the side or from behind.", 13.0f, Rgb(16, 24, 32, 0.95f));
            p.Ink(668.0f, 611.0f, "Everybody for themselves after that. The goggles are the spy's alone.", 13.0f, Rgb(16, 24, 32, 0.95f));
            p.live = was;
            return;
        }
        card(544.0f, "ui/art/persistence/kititem/radiobeacon", "RADIO BEACON", 76.0f, 35.0f);
        card(658.0f, "ui/art/persistence/kititem/soflam", "GOGGLES", 76.0f, 35.0f);
        p.Bold(782.0f, 577.0f, "THEIR UNIFORM AND ONE OF THEIR NAMES", 14.0f, TcLook::Hud, 0, 396.0f);
        p.Ink(782.0f, 594.0f, "Nobody wonders until you use the knife or a comrade drops in.", 13.0f, Rgb(16, 24, 32, 0.95f));
        p.Ink(782.0f, 611.0f, "Goggles, right mouse button: whom you can get away with.", 13.0f, Rgb(16, 24, 32, 0.95f));
        p.live = was;
        return;
    }

    struct Place { TcSlot slot; float x, w; };
    static constexpr Place kPlaces[] = {
        {TcSlot::Optic, 364.0f, 79.0f}, {TcSlot::Slot2, 445.0f, 79.0f}, {TcSlot::Slot3, 526.0f, 79.0f},
        {TcSlot::Primary, 611.0f, 112.0f}, {TcSlot::Sidearm, 725.0f, 112.0f}, {TcSlot::Gadget1, 838.5f, 112.0f},
        {TcSlot::Gadget2, 952.0f, 112.0f}, {TcSlot::Spec, 1066.0f, 114.0f}};
    const auto tile = [&](const Place& t, bool named) {
        TcUiName ui{};
        const int in_use = TcItemInUse(t.slot, cls, deploy.team, deploy.loadout);
        for (const TcItem& it : TcItemsFor(t.slot, cls, deploy.team, deploy.loadout)) if (it.value == in_use) ui = it.ui;
        const float x = place(t.x), w = place(t.x + t.w) - x;
        const bool hot = p.Hot(x, 561.0f, w, 56.0f), open = picker_ == t.slot;
        if (!named) ui.picture = "";
        ItemTile(p, x, 561.0f, w, 56.0f, ui, t.slot, open, hot, named);
        if (!named) p.Picture(kTcBoltMarks[static_cast<size_t>(in_use) % kCrossbowBolts], x + w * 0.5f - 14.0f, 575.0f, 28.0f, 28.0f, open ? Rgb(20, 22, 24) : Rgb(220, 239, 249)); // too small for more than its mark on the display
        if (!open && named) p.Icon("button/plussign", x + w - 17.0f, 561.5f, 0.68f, {1.0f, 1.0f, 1.0f, 0.9f});
        if (hot && p.in.lmb_clicked) { picker_ = open ? TcSlot::Count : t.slot; grid_slot_ = TcSlot::Count; }
    };
    for (Place t : kPlaces) {
        // A crossbow leaves room for the bolt that is on it
        constexpr float kBolt = 38.0f;
        const bool gadget = t.slot == TcSlot::Gadget1 || t.slot == TcSlot::Gadget2;
        const bool bow = gadget && IsCrossbow(static_cast<KitGadgetId>(TcItemInUse(t.slot, cls, deploy.team, deploy.loadout)));
        if (bow) {
            tile({TcSlot::Bolt, t.x + t.w - kBolt, kBolt}, false);
            t.w -= kBolt + 2.0f;
        }
        tile(t, true);
    }
    p.live = was;
}

MenuAction TcMenu::Deploy(TcPen& p, DeployRequest& deploy, AppScreen& screen) {
    MenuAction act;
    const RenderFrameData& f = *p.ctx.frame;
    const TcMatchHud& m = f.hud.tc;
    Backdrop(p, 0.46f);
    Title(p, std::string(ModeName(f)) + " /", LevelName(f));
    if (m.side != 0u) SquadBoxes(p, 769.0f, 97.0f, 415.0f, 34.0f, &deploy);
    else TicketBoxes(p, 769.0f, 97.0f, 415.0f, 34.0f);
    p.Bar(96.0f, 97.0f, 670.0f, 34.0f, TcBar::Orange);
    p.Bold(105.0f, 121.0f, Txt("ID_M_SPAWN_DEPLOY_POINTS", "DEPLOY POINTS"), 20.0f, TcLook::Dark);
    p.Bold(757.0f, 121.0f, ClockText(m.round_time_sec), 18.0f, TcLook::Dark, 2);

    if (!m.gun.list.empty()) { // everybody gets the same
        picker_ = TcSlot::Count;
        deploy.spy = false;
    }
    const bool open = picker_ != TcSlot::Count;
    const float px = 360.0f, py = 141.0f, pw = 824.0f, ph = 383.0f;       // the list of items covers this
    const bool below = !(open && p.Over(px, py, pw, ph));
    const bool somewhere = ChooseSpawn(p);

    const float map_h = m.waits_for_you ? 357.0f : 391.0f; // the bar below it must not cover the Russian base
    TcUiCmd& map = p.Box(TcUiCmdType::Map, 96.0f, 133.0f, 670.0f, map_h, {1.0f, 1.0f, 1.0f, 1.0f});
    map.p0 = static_cast<float>(spawn_option_);
    map.p1 = 1.0f;
    const float bx = map.x, by = map.y, bw = map.w, bh = map.h;
    bool go = false;
    const TcSpawnKind was_kind = spawn_kind_;
    const int32_t was_ref = spawn_ref_;
    if (p.in.lmb_clicked && below && p.Over(96.0f, 133.0f, 670.0f, map_h)) {
        const TcMapView view = FitTcMap(f, bx, by, bw, bh);
        float best = 18.0f * p.s;
        int hit = -1;
        for (const TcSpawnIcon& s : PlaceTcSpawns(f, view, 34.0f * p.s)) {
            const float d = std::hypot(p.in.x - s.x, p.in.y - s.y);
            const TcSpawnOption& o = m.spawns[static_cast<size_t>(s.option)];
            if (d < best && (o.available || o.wait)) { best = d; hit = s.option; }
        }
        if (hit >= 0) {
            spawn_kind_ = m.spawns[static_cast<size_t>(hit)].kind;
            spawn_ref_ = m.spawns[static_cast<size_t>(hit)].ref;
            if (WantsSpy()) deploy.spy = false;
            go = last_click_option_ == hit && p.ctx.time_sec - last_click_ < 0.4f;
            last_click_option_ = go ? -1 : hit;
            last_click_ = p.ctx.time_sec;
        }
    }
    SpawnList(p, deploy, below);
    if (m.waits_for_you) {
        p.Rect(96.0f, 490.0f, 670.0f, 34.0f, Rgb(8, 13, 17, 0.86f));
        p.Bold(107.0f, 513.0f, "THE MATCH WAITS UNTIL YOU DEPLOY", 17.0f, TcLook::Hud);
        const bool live = p.live;
        p.live = live && below;
        if (p.Button(556.0f, 493.0f, 207.0f, 28.0f, "START WITHOUT ME", TcBtn::Normal, 16.0f)) act.type = MenuActionType::StartWithoutMe;
        p.live = live;
    }
    if (last_click_option_ == -2) { go = true; last_click_option_ = -1; }
    if ((spawn_kind_ != was_kind || spawn_ref_ != was_ref) && m.respawn_sec <= 0.05f) auto_deploy_ = false; // was waiting for something else
    if (m.gun.list.empty()) ClassBar(p, deploy, true);
    else GunList(p);

    if (open && picker_ != TcSlot::Count) {
        const TcSoldierClass cls = KitToTcSoldierClass(deploy.kit);
        p.Down(px, py, pw, ph, Rgb(10, 15, 19, 0.97f), Rgb(22, 30, 36, 0.97f));
        p.Bar(px, py, pw, 26.0f, TcBar::Orange);
        p.Bold(px + 9.0f, py + 19.0f, TcSlotName(picker_, cls, deploy.team, deploy.loadout), 16.0f, TcLook::Dark);
        const bool shut = p.Hot(px + pw - 28.0f, py, 28.0f, 26.0f);
        p.Bold(px + pw - 14.0f, py + 19.0f, "X", 16.0f, shut ? TcLook::Hud : TcLook::Dark, 1);
        const int before = TcItemInUse(picker_, cls, deploy.team, deploy.loadout);
        const int columns = picker_ == TcSlot::Spec ? 2 : 4;
        hover_value_ = ItemGrid(p, px + 279.0f, py + 30.0f, pw - 282.0f, ph - 34.0f, columns, 56.0f, picker_, deploy, true);
        const int now = TcItemInUse(picker_, cls, deploy.team, deploy.loadout);
        Intel(p, px + 3.0f, py + 29.0f, 272.0f, ph - 32.0f, picker_, hover_value_ >= 0 ? hover_value_ : now, deploy);
        p.Frame(px, py, pw, ph, Rgb(255, 170, 90, 0.55f));
        const bool outside = p.in.lmb_clicked && !p.Over(px, py, pw, ph) && !p.Over(360.0f, 557.0f, 824.0f, 64.0f);
        if (now != before || outside || (shut && p.in.lmb_clicked) || p.in.rmb_clicked) picker_ = TcSlot::Count;
    }

    // Bottom row
    const bool escape = p.in.escape;
    if (escape && open) picker_ = TcSlot::Count;
    if (p.Button(96.0f, 633.0f, 126.0f, 34.0f, Txt("ID_M_SPAWN_GAME_MENU", "GAME MENU")) || (escape && !open)) screen = AppScreen::PauseMenu;

    const float wait = std::max(0.0f, m.respawn_sec);
    const bool ready = wait <= 0.05f;
    // A bot is the spy already, or has the last place next to them: one waits here until it falls
    const bool taken = deploy.spy && m.spy.who[0] != '\0', never = taken && !m.spy.overrule;
    const bool closed = taken || (somewhere && !m.spawns[static_cast<size_t>(spawn_option_)].available);
    if (never) auto_deploy_ = false;
    char t[64];
    if (m.preround_sec > 0.0f) std::snprintf(t, sizeof(t), "ROUND STARTS IN %d", static_cast<int>(std::ceil(m.preround_sec)));
    else if (!somewhere) std::snprintf(t, sizeof(t), "NO DEPLOY POINT");
    else if (!ready) std::snprintf(t, sizeof(t), "%s", auto_deploy_ ? Txt("ID_M_SPAWN_TIME_TO_AUTODEPLOY", "TIME TO AUTO-DEPLOY") : Txt("ID_M_SPAWN_TIME_TO_DEPLOY", "TIME TO DEPLOY"));
    else if (taken) std::snprintf(t, sizeof(t), auto_deploy_ ? "AS SOON AS %s FALLS" : "%s IS THE SPY", UpperText(m.spy.who).c_str());
    else std::snprintf(t, sizeof(t), "%s", closed && auto_deploy_ ? "AS SOON AS THERE IS A PLACE" : m.spawns[static_cast<size_t>(spawn_option_)].label);
    p.Bold(930.0f, 656.0f, t, 17.0f, somewhere ? (closed ? TcLook::Spy : TcLook::Hud) : TcLook::Warning, 2, 340.0f);
    const bool asked = p.in.enter || p.in.typed_char == ' ' || go;
    bool pressed;
    if (ready && !(closed && auto_deploy_)) {
        pressed = p.Button(944.0f, 630.0f, 240.0f, 40.0f, taken && !never ? "BE NEXT" : Txt("ID_M_SPAWN_DEPLOY", "DEPLOY"), somewhere && !never ? TcBtn::Main : TcBtn::Off, 27.0f);
    } else if (ready) { // waits for the spy
        const bool hot = p.Hot(944.0f, 630.0f, 240.0f, 40.0f);
        pressed = hot && p.in.lmb_clicked;
        p.Down(944.0f, 630.0f, 240.0f, 40.0f, Rgb(38, 26, 60, 0.95f), Rgb(58, 40, 92, 0.95f));
        for (int i = 0; i < 9; ++i) {
            const float lit = 0.5f + 0.5f * std::sin(p.ctx.time_sec * 5.0f - static_cast<float>(i) * 0.7f);
            const Vec4 c = Rgb(188, 140, 255, 0.14f + 0.66f * lit * lit);
            p.Rect(1026.0f - static_cast<float>(i) * 9.0f, 638.0f, 4.0f, 24.0f, c);
            p.Rect(1098.0f + static_cast<float>(i) * 9.0f, 638.0f, 4.0f, 24.0f, c);
        }
        p.Picture("ui/art/persistence/weapons/knife", 1036.0f, 638.0f, 56.0f, 25.0f, {0.92f, 0.84f, 1.0f, 0.80f + 0.20f * std::sin(p.ctx.time_sec * 5.0f)});
        p.Frame(944.0f, 630.0f, 240.0f, 40.0f, Rgb(188, 140, 255, hot ? 0.95f : 0.65f));
    } else {
        // TC's counter: light bars running out on both sides of the number
        const bool hot = p.Hot(944.0f, 630.0f, 240.0f, 40.0f);
        pressed = hot && p.in.lmb_clicked;
        p.Down(944.0f, 630.0f, 240.0f, 40.0f, Rgb(30, 42, 50, 0.95f), Rgb(44, 60, 70, 0.95f));
        const float part = wait - std::floor(wait);
        for (int i = 0; i < 9; ++i) {
            const float lit = std::clamp(part * 9.0f - static_cast<float>(i), 0.0f, 1.0f);
            const Vec4 c = Rgb(auto_deploy_ ? 255 : 150, auto_deploy_ ? 168 : 205, auto_deploy_ ? 80 : 235, 0.16f + 0.70f * lit);
            p.Rect(1034.0f - static_cast<float>(i) * 9.0f, 638.0f, 4.0f, 24.0f, c);
            p.Rect(1090.0f + static_cast<float>(i) * 9.0f, 638.0f, 4.0f, 24.0f, c);
        }
        std::snprintf(t, sizeof(t), "%d", static_cast<int>(std::ceil(wait)));
        p.Bold(1064.0f, 661.0f, t, 31.0f, TcLook::Hud, 1);
        p.Frame(944.0f, 630.0f, 240.0f, 40.0f, auto_deploy_ ? Rgb(255, 160, 60, 0.8f) : Rgb(170, 215, 240, hot ? 0.6f : 0.2f));
    }
    if ((!ready || closed) && !never && (pressed || asked)) auto_deploy_ = !auto_deploy_ || go;
    if (somewhere && ready && !closed && (pressed || asked || auto_deploy_) && p.ctx.time_sec - opened_ > 0.15f) {
        deploy.spawn_kind = static_cast<uint8_t>(spawn_kind_);
        deploy.spawn_ref = spawn_ref_;
        if (spawn_kind_ <= TcSpawnKind::Flag) {
            deploy.cp_index = spawn_ref_;
        } else {
            for (const TcSpawnOption& o : m.spawns) if (o.kind == TcSpawnKind::Base) deploy.cp_index = o.ref;
        }
        act.type = MenuActionType::DeployPlayer;
        act.deploy_request = TcDeployRequest(deploy);
        auto_deploy_ = false;
        picker_ = TcSlot::Count;
    }
    return act;
}

// ---------------------------------------------------------------------------
// Squad screen
// ---------------------------------------------------------------------------

MenuAction TcMenu::Squad(TcPen& p, DeployRequest& deploy, AppScreen&) {
    MenuAction act;
    const RenderFrameData& f = *p.ctx.frame;
    const TcMatchHud& m = f.hud.tc;
    const uint8_t own = OwnTeam(f);
    p.live = asks_ == MenuActionType::None;
    Backdrop(p, 0.60f);
    Title(p, Txt("ID_M_IGMMP_MULTIPLAYER_PATH", "MULTIPLAYER /"), Txt("ID_M_IGMMP_SQUAD", "SQUAD & TEAM"));
    p.Bar(96.0f, 97.0f, 1088.0f, 34.0f, TcBar::Orange);
    p.Bold(105.0f, 121.0f, "SQUADS", 20.0f, TcLook::Dark);
    std::string mine = m.squad_id ? "YOU ARE IN " + (m.squad_name[0] ? std::string(m.squad_name) : SquadLabel(m.squad_id)) : std::string("YOU ARE NOT IN A SQUAD");
    p.Bold(1175.0f, 121.0f, mine, 18.0f, TcLook::Dark, 2);

    const std::vector<SquadLine> squads = SquadsOf(f);
    if (squad_shown_ == 0u) squad_shown_ = m.squad_id ? m.squad_id : (squads.empty() ? 0u : squads.front().id);
    p.Panel(96.0f, 133.0f, 562.0f, 391.0f);
    const float row = 30.0f;
    const float most = std::max(0.0f, static_cast<float>(squads.size()) * row - 391.0f);
    if (p.in.wheel_delta != 0 && p.Over(96.0f, 133.0f, 562.0f, 391.0f)) squad_scroll_ -= (p.in.wheel_delta > 0 ? 1.0f : -1.0f) * row;
    squad_scroll_ = std::clamp(squad_scroll_, 0.0f, most);
    p.Clip(96.0f, 133.0f, 562.0f, 391.0f);
    float y = 133.0f - squad_scroll_;
    const SquadLine* shown = nullptr;
    char t[64];
    for (const SquadLine& q : squads) {
        if (y + row > 133.0f && y < 524.0f) {
            const bool hot = p.my >= 133.0f && p.my < 524.0f && p.Hot(96.0f, y, 562.0f, row - 1.0f);
            p.Row(96.0f, y, 562.0f, row - 1.0f, q.id == squad_shown_, hot);
            const bool yours = q.id == m.squad_id;
            if (yours) p.Icon("list/check", 104.0f, y + 4.0f, 1.0f);
            p.Bold(140.0f, y + 21.0f, SquadLabelOf(f, own, q.id), 18.0f, yours ? TcLook::Squad : TcLook::Hud);
            std::snprintf(t, sizeof(t), "%d / 4", q.players);
            p.Bold(646.0f, y + 21.0f, t, 17.0f, q.players >= 4 ? TcLook::Dim : TcLook::Hud, 2);
            if (q.locked) p.Icon("iconsshared/iconsshared_padlock", 566.0f, y - 1.0f, 0.95f);
            if (hot && p.in.lmb_clicked) squad_shown_ = q.id;
        }
        if (q.id == squad_shown_) shown = &q;
        y += row;
    }
    p.Unclip();

    auto change = [&](uint8_t op, uint8_t id) {
        act.type = MenuActionType::TcSquad;
        act.squad_op = op;
        act.squad_id = id;
    };
    const bool yours = shown && shown->id == m.squad_id;
    const bool four = m.side != 0u;     // Squad Deathmatch: nobody is without a squad there, or with one that is not of the four
    if (yours) {
        if (p.Button(96.0f, 527.0f, 186.0f, 34.0f, "LEAVE SQUAD", four ? TcBtn::Off : TcBtn::Normal)) change(2u, m.squad_id);
    } else {
        const bool can = shown && shown->players < 4 && !shown->locked;
        if (p.Button(96.0f, 527.0f, 186.0f, 34.0f, "JOIN SQUAD", can ? TcBtn::Main : TcBtn::Off)) change(1u, shown->id);
    }
    if (p.Button(284.0f, 527.0f, 186.0f, 34.0f, "CREATE SQUAD", four ? TcBtn::Off : TcBtn::Normal)) { change(3u, 0u); squad_shown_ = 0u; }
    if (p.Button(472.0f, 527.0f, 186.0f, 34.0f, Txt("ID_M_SWITCH_TEAM", "SWITCH TEAM"))) asks_ = MenuActionType::SwitchTeam;

    // The people of the squad on the right
    const float rx = 661.0f, rw = 523.0f;
    p.Bar(rx, 133.0f, rw, 30.0f, yours ? TcBar::Teal : TcBar::Dark);
    p.Bold(rx + 10.0f, 154.0f, shown ? SquadLabelOf(f, own, shown->id) : std::string(), 17.0f, TcLook::Hud);
    p.Bold(rx + 384.0f, 154.0f, "K", 15.0f, TcLook::Hud, 2);
    p.Bold(rx + 428.0f, 154.0f, "D", 15.0f, TcLook::Hud, 2);
    p.Bold(rx + 512.0f, 154.0f, "SCORE", 15.0f, TcLook::Hud, 2);
    p.Panel(rx, 164.0f, rw, 397.0f);
    y = 164.0f;
    int people = 0;
    auto person = [&](const char* name, uint8_t cls, uint8_t rank, bool leader, bool alive, bool you, bool ai, const TcScoreRow* score, int32_t by = -1) {
        const bool hot = by >= 0 && p.Hot(rx, y, rw, 33.0f);
        p.Row(rx, y, rw, 33.0f, you, hot);
        if (hot && p.in.lmb_clicked) { asks_ = MenuActionType::DeployPlayer; ask_by_ = by; }
        RankIcon(p, rank, rx + 7.0f, y + 5.0f, 23.0f);
        p.Icon(alive ? SmallClassIcon(cls) : "iconsingame/mc_iconsingamesmall/dead", rx + 47.0f, y + 16.5f, 1.05f);
        if (leader) p.Icon("iconsingame/mc_iconsingamesmall/squadleader", rx + 68.0f, y + 16.5f, 1.0f);
        p.Bold(rx + 84.0f, y + 22.5f, name, 17.0f, yours ? TcLook::Squad : TcLook::Friend, 0, 250.0f);
        if (ai) p.AiMark(rx + 97.0f + std::min(250.0f, p.Width(name, 17.0f, TcFace::MenuBold)), y + 16.5f);
        if (score) {
            p.Bold(rx + 384.0f, y + 22.5f, std::to_string(score->kills), 16.0f, TcLook::Hud, 2);
            p.Bold(rx + 428.0f, y + 22.5f, std::to_string(score->deaths), 16.0f, TcLook::Hud, 2);
            p.Bold(rx + 512.0f, y + 22.5f, std::to_string(score->score), 16.0f, TcLook::Hud, 2);
        }
        y += 34.0f;
        ++people;
    };
    const std::vector<TcScoreRow>& known = m.squad_rows.empty() ? m.score_rows : m.squad_rows;
    const auto place_by = [&](int32_t who) { // whoever waits can go in next to one of the squad with a click, as in TC
        return !f.hud.player_alive && std::any_of(m.spawns.begin(), m.spawns.end(), [&](const TcSpawnOption& o) {
            return o.kind == TcSpawnKind::SquadMate && o.ref == who && (o.available || o.wait);
        });
    };
    if (yours) {
        for (const TcSquadMate& q : m.squad) {
            const TcScoreRow* score = nullptr;
            for (const TcScoreRow& r : known) {
                if (r.team == own && ((q.is_you && r.is_you) || (!q.is_you && std::strncmp(r.name, q.name, sizeof(q.name)) == 0))) score = &r;
            }
            person(q.name, q.cls, q.is_you ? OwnRank(score ? score->rank : m.rank) : score ? score->rank : 0u, q.leader, q.life == TcLifeState::Alive, q.is_you, !q.is_you && m.IsAi(q.soldier), score,
                   !q.is_you && place_by(q.soldier) ? q.soldier : -1);
        }
    } else if (shown) {
        for (const TcScoreRow& r : known) {
            if (r.team == own && r.squad == shown->id && people < 4) person(r.name, r.cls, r.rank, people == 0, r.alive, r.is_you, r.is_ai, &r);
        }
    }
    for (; people < 4; ++people) { // a guest of a server knows how many there are and not who
        p.Row(rx, y, rw, 33.0f, false, false, 0.55f);
        p.Bold(rx + 84.0f, y + 22.5f, shown && people < shown->players ? "TAKEN" : "OPEN", 15.0f, TcLook::Dim, 0, 0.0f, 0.45f);
        y += 34.0f;
    }
    if (yours && !four) { // whoever leads it decides whether others may join
        const bool leads = std::any_of(m.squad.begin(), m.squad.end(), [](const TcSquadMate& q) { return q.is_you && q.leader; });
        y += 6.0f;
        p.Row(rx, y, rw, 33.0f, false, false, leads ? 1.0f : 0.55f);
        p.Bold(rx + 12.0f, y + 22.5f, Txt("ID_M_PRIVACY", "PRIVACY"), 17.0f, leads ? TcLook::Hud : TcLook::Dim);
        const std::pair<bool, const char*> ways[] = { { false, Txt("ID_M_SQUAD_PUBLIC", "PUBLIC") }, { true, Txt("ID_M_SQUAD_PRIVATE", "PRIVATE") } };
        float cx = rx + rw - 2.0f * 132.0f;
        for (const auto& [closed, word] : ways) {
            const bool hot = leads && p.Hot(cx, y, 130.0f, 33.0f);
            p.Row(cx, y, 130.0f, 33.0f, closed == shown->locked, hot, leads ? 1.0f : 0.55f);
            p.Bold(cx + 65.0f, y + 22.5f, word, 16.0f, closed == shown->locked ? TcLook::Hud : TcLook::Dim, 1);
            if (hot && p.in.lmb_clicked && closed != shown->locked) change(4u, closed ? 1u : 0u);
            cx += 132.0f;
        }
        y += 34.0f;
    }
    y += 14.0f;
    for (const std::string& line : p.Wrap("Squad members can deploy on each other, share the bonus of a squad specialization and earn points for spawns, "
                                          "revives and supplies within the squad. A squad holds four soldiers.", 15.0f, rw - 24.0f, 5u)) {
        p.Text(rx + 12.0f, y + 12.0f, line, 15.0f, TcLook::Dim);
        y += 19.0f;
    }

    if (p.Button(96.0f, 592.0f, 160.0f, 34.0f, "BACK") || (p.live && (p.in.escape || p.in.backspace))) { page_ = TcPage::Deploy; squad_shown_ = 0u; }
    const bool goes_in = asks_ == MenuActionType::DeployPlayer;
    if (!p.live && Asked(p, goes_in ? Txt("ID_M_CUSTOMIZATION_DEPLOY_HEADER", "DEPLOY") : Txt("ID_M_SWITCH_TEAM", "SWITCH TEAM"),
                         goes_in ? Txt("ID_M_CUSTOMIZATION_DEPLOY_DESC", "Do you want to deploy?") : Txt("ID_M_TEAM_SWITCH_CONFIRM", "Switch to the other side?"),
                         Txt("ID_M_POPUP_YES", "YES"), Txt("ID_M_POPUP_NO", "NO"))) {
        if (goes_in) { // the page with the clock sees to it
            spawn_kind_ = TcSpawnKind::SquadMate;
            spawn_ref_ = ask_by_;
            auto_deploy_ = place_by(ask_by_);
        } else {
            act.type = MenuActionType::SwitchTeam;
            act.deploy_request = deploy;
        }
        page_ = TcPage::Deploy;
    }
    return act;
}

// ---------------------------------------------------------------------------
// Scoreboard
// ---------------------------------------------------------------------------

// One side's table as on the boards of TC's PC version: rows of 28 lines with a few players (scoreboardtwoteamshud16screen and ...hud32screen), of 20 with many
// (...hud64screen). Everybody is white, the player's squad on green, the player black on orange, and the pictures of the ranks bear their number.
void TcMenu::TeamTable(TcPen& p, float x, float y, float w, float h, uint8_t team, int rows, float row_h, int first) {
    const RenderFrameData& f = *p.ctx.frame;
    const TcMatchHud& m = f.hud.tc;
    const bool own = team == OwnTeam(f);
    const float head = 30.0f, base = y + 20.5f, scale = w / 536.0f;
    const auto at = [&](float unit) { return x + unit * scale; };
    const auto shade = [](Vec4 c, float alpha) { c.w = alpha; return c; };
    const Vec4 color = own ? Rgb(115, 195, 255) : TcEnemyTint(Rgb(150, 50, 50));
    p.Down(x, y, w, head, shade(color, 0.98f), shade(color, 0.60f));
    const bool rush = f.hud.rush_active && m.attackers != 0u;
    const std::string name = !rush ? SideName(f, team) : team == m.attackers ? Txt("ID_M_ATTACKER", "ATTACKER") : Txt("ID_M_DEFENDER", "DEFENDER");
    p.Bold(x + 9.0f, base, name, 18.0f, TcLook::Hud);
    float next = x + 9.0f + p.Width(name, 18.0f, TcFace::MenuBold) + 25.0f;
    if (!rush || team == m.attackers) {
        const std::string tickets = std::to_string(std::max(0, TcTicketsOf(m, team)));
        p.Bold(next, base, tickets, 18.0f, TcLook::Hud);
        next += p.Width(tickets, 18.0f, TcFace::MenuBold) + 25.0f;
    } else {
        // What they still have to defend here; a station with a ticking charge blinks
        for (uint32_t i = 0u; i < std::min<uint32_t>(f.hud.rush_mcom_count, 8u); ++i) {
            const RushMcomState& mc = f.hud.rush_mcoms[i];
            if (mc.sector != f.hud.rush_sector || mc.state == 2u) continue;
            const float lit = mc.state == 1u ? 0.55f + 0.45f * std::sin(p.ctx.time_sec * 9.0f) : 1.0f;
            p.Icon(own ? "iconsingame/mc_iconsingamesmall/friendlyflag" : "iconsingame/mc_iconsingamesmall/enemyflag", next + 12.0f, y + 0.5f * head, 1.0f, {1.0f, 1.0f, 1.0f, lit});
            next += 24.0f;
        }
        next += 25.0f;
    }
    if (m.round_end.active && m.round_end.winner_team == team) p.Bold(next, base, Txt("ID_H_SCOREBOARD_WINNER", "WINNER"), 18.0f, TcLook::Hud);
    p.Bold(at(359.5f), base, Txt("ID_H_SCOREBOARD_KILLS", "K"), 18.0f, TcLook::Hud, 1);
    p.Bold(at(393.5f), base, Txt("ID_H_SCOREBOARD_DEATH", "D"), 18.0f, TcLook::Hud, 1);
    p.Bold(at(450.5f), base, Txt("ID_H_SCOREBOARD_SCORE", "SCORE"), 18.0f, TcLook::Hud, 1);
    const bool levels = !m.gun.list.empty(); // Gun Master: more to the point than the way to the server
    p.Bold(at(510.0f), base, levels ? Txt("ID_H_LEVEL", "LEVEL") : Txt("ID_M_SB_CONNECTION", "PING"), levels ? 15.0f : 18.0f, TcLook::Hud, 1);
    p.Rect(x, y + head, w, h - head, Rgb(0, 0, 0, 0.25f));

    // TC has rows of 28 and of 20 lines; ours may lie between, or below where there are more people than TC has
    const float small = std::min(1.0f, row_h / 20.0f), wide = std::clamp((row_h - 20.0f) / 8.0f, 0.0f, 1.0f);
    const float text = (15.0f + wide) * small, down = (15.4f + 3.0f * wide) * small;
    int shown = 0, seen = 0;
    float ry = y + head;
    for (const TcScoreRow& r : m.score_rows) {
        if (r.team != team || ++seen <= first || shown >= rows) continue;
        ++shown;
        const Vec4 back = r.is_you ? Rgb(247, 135, 18) : r.in_your_squad ? TcSquadTint(Rgb(128, 161, 51)) : Rgb(41, 56, 64);
        const float solid = r.is_you || r.in_your_squad ? 0.90f : 1.0f;
        p.Down(x, ry + 1.0f, w, row_h - 1.0f, shade(back, 0.98f * solid), shade(back, 0.82f * solid));
        TcTextStyle st = TcStyle(TcLook::Plain, TcFace::MenuMedium, text * p.s);
        if (r.is_you) {
            st.color = Rgb(0, 0, 0);
            st.glow = {Rgb(0, 0, 0), 8.0f, 0.75f};
        } else {
            st.glow = {Rgb(115, 195, 255), 8.0f, 1.0f};
        }
        const float line = ry + down;
        p.Styled(at(5.0f), line, std::to_string(r.place != 0u ? r.place : seen), st);
        const uint8_t rank = r.is_you ? OwnRank(r.rank) : r.rank;
        if (rank != 0u) p.Icon(("iconsranks/iconsranks/" + std::to_string(std::min<int>(rank, 145))).c_str(), at(49.0f), ry + 0.5f * row_h, scale * std::min(1.0f, row_h / 20.0f));
        const std::string whole = TcFullName(r.clan, r.name);
        const float room = (r.is_ai ? 240.0f : 262.0f) * scale;
        p.Styled(at(84.0f), line, whole, st, 0, room);
        if (r.is_ai) p.AiMark(at(84.0f) + std::min(p.Width(whole, text), room) + 12.0f * small, ry + 0.5f * row_h, 7.0f * small);
        p.Styled(at(352.0f), line, std::to_string(r.kills), st);
        p.Styled(at(386.0f), line, std::to_string(r.deaths), st);
        p.Styled(at(420.0f), line, std::to_string(r.score), st);
        if (levels) p.Styled(at(510.0f), line, std::to_string(r.level), st, 1);
        else if (r.ping > 0u) p.Styled(at(492.0f), line, std::to_string(r.ping), st);
        ry += row_h;
    }
    for (; shown < rows; ++shown, ry += row_h) p.Rect(x, ry + 1.0f, w, row_h - 1.0f, Rgb(41, 56, 64, 0.45f)); // room for more
}

// The board of Squad Deathmatch (scoreboardfoursquadsscreen): two tables above two others, the own squad first. As in TC each has
// room for five; with more people the tables grow into `high`. `first` says who is on top, -1 = the best, but the player's own row
// is in sight. Returns how high it has all become.
float TcMenu::FourTables(TcPen& p, float top, float high, float gap, int most_rows, int first) {
    const RenderFrameData& f = *p.ctx.frame;
    const uint8_t own = OwnTeam(f);
    int count[kMaxSides] = {}, mine = 0;
    for (const TcScoreRow& r : f.hud.tc.score_rows) if (++count[SideIndex(r.team)]; r.is_you) mine = count[SideIndex(r.team)];
    const float list = (high - gap) * 0.5f - 31.0f;
    const int rows = std::clamp(*std::max_element(std::begin(count), std::end(count)), 5, most_rows);
    const float row_h = std::min(22.0f, list / static_cast<float>(rows)), h = 31.0f + row_h * static_cast<float>(rows) + 1.0f;
    for (uint8_t k = 0u; k < kMaxSides; ++k) {
        const uint8_t side = static_cast<uint8_t>(k == 0u ? own : k < own ? k : k + 1u);
        const int from = first >= 0 ? first : k == 0u && mine > rows ? mine - rows : 0;
        TeamTable(p, (k & 1u) == 0u ? 103.0f : 641.0f, top + (k < 2u ? 0.0f : h + gap), 536.0f, h, side, rows, row_h, from);
    }
    return 2.0f * h + gap;
}

// The board over the running game stands in the middle of the picture and has the size of the display, as in TC (scoreboardtwoteamshud16screen, ...hud32screen and
// ...hud64screen); a page of the menu shows it as large as the rest of the menu.
void TcMenu::Scoreboard(TcPen& pen, bool over_game) {
    TcPen p = pen;
    const RenderFrameData& f = *p.ctx.frame;
    const TcMatchHud& m = f.hud.tc;
    if (over_game) p.Resize(TcHudScale(static_cast<float>(p.ctx.screen_w), static_cast<float>(p.ctx.screen_h), f.hud_size));
    const uint8_t own = OwnTeam(f), other = own == 2u ? 1u : 2u;
    int count[3] = {};
    for (const TcScoreRow& r : m.score_rows) if (r.team <= 2u) ++count[r.team];
    const int most = std::max(count[1], count[2]), rows = most <= 8 ? 8 : most <= 16 ? 16 : 32;
    const float room = over_game ? 670.0f : 491.0f, row_h = std::min(rows == 32 ? 20.0f : 28.0f, (room - 30.0f) / static_cast<float>(rows));
    float h = 30.0f + row_h * static_cast<float>(rows);
    const float top = over_game ? 360.0f - 0.5f * h : 97.0f;
    if (m.side != 0u) {
        const float high = over_game ? 618.0f : 491.0f;
        h = FourTables(p, over_game ? 360.0f - 0.5f * high : top, high, 26.0f, 16);
    } else {
        TeamTable(p, 103.0f, top, 536.0f, h, own, rows, row_h);
        TeamTable(p, 641.0f, top, 536.0f, h, other, rows, row_h);
    }
}

// ---------------------------------------------------------------------------
// Game menu
// ---------------------------------------------------------------------------

// TC's movie popupgeneric over the page asks_ belongs to, which is dark and deaf meanwhile
bool TcMenu::Asked(TcPen& p, const char* title, const char* question, const char* yes, const char* no) {
    p.live = true;
    TcUiCmd& dark = p.Add(TcUiCmdType::Rect);
    dark.w = static_cast<float>(p.ctx.screen_w);
    dark.h = static_cast<float>(p.ctx.screen_h);
    dark.color = {0.0f, 0.0f, 0.0f, 0.60f};
    p.Bar(335.0f, 227.0f, 610.0f, 55.0f, TcBar::Orange);
    p.Rect(335.0f, 282.0f, 610.0f, 245.0f, Rgb(0, 0, 0, 0.90f));
    p.Bold(350.0f, 263.0f, title, 24.0f, TcLook::Dark, 0, 580.0f);
    float y = 311.0f;
    for (const std::string& line : p.Wrap(question, 20.0f, 580.0f, 6u)) { p.Text(350.0f, y, line, 20.0f, TcLook::Hud); y += 25.0f; }
    const bool agreed = p.Button(348.0f, 480.0f, 160.0f, 34.0f, yes, TcBtn::Main) || p.in.enter;
    const bool refused = p.Button(511.0f, 480.0f, 160.0f, 34.0f, no) || p.in.escape || p.in.backspace;
    if (agreed || refused) asks_ = MenuActionType::None;
    return agreed && !refused;
}

MenuAction TcMenu::Pause(TcPen& p, DeployRequest& deploy, OptionsState& options, AppScreen& screen, AppScreen& options_return) {
    MenuAction act;
    const RenderFrameData& f = *p.ctx.frame;
    const TcMatchHud& m = f.hud.tc;
    if (end_board_) {
        Backdrop(p, 0.60f);
        Title(p, Txt("ID_M_IGMMP_MULTIPLAYER_PATH", "MULTIPLAYER /"), Txt("ID_M_IGMMP_SCOREBOARD", "SCOREBOARD"));
        Scoreboard(p, false);
        if (p.Button(96.0f, 633.0f, 160.0f, 34.0f, "BACK") || p.in.escape || p.in.backspace) end_board_ = false;
        return act;
    }
    if (show_rules_) {
        Backdrop(p, 0.60f);
        Title(p, Txt("ID_M_IGMMP_MULTIPLAYER_PATH", "MULTIPLAYER /"), Txt("ID_M_IGMMP_SERVERSETTINGS", "SERVER SETTINGS"));
        TcServerRules now = m.server;
        rules_.Show(p, 97.0f, 97.0f + TcRulePage::kHeight + 18.0f, now, false);
        if (p.Button(96.0f, 633.0f, 160.0f, 34.0f, "BACK") || p.in.escape || p.in.backspace) show_rules_ = false;
        return act;
    }
    if (show_ai_) {
        Backdrop(p, 0.60f);
        Title(p, Txt("ID_M_IGMMP_MULTIPLAYER_GAME_MENU_PATH", "MULTIPLAYER / GAME MENU /"), "AI PLAYERS");
        const bool typing = ai_.Typing();
        act = ai_.Show(p, options, 97.0f);
        if (p.Button(96.0f, 633.0f, 160.0f, 34.0f, "BACK") || (!typing && (p.in.escape || p.in.backspace))) {
            show_ai_ = false;
            ai_.Leave();
        }
        return act;
    }
    p.live = asks_ == MenuActionType::None;
    if (p.live && p.in.escape) { act.type = MenuActionType::ResumeGame; return act; }
    Backdrop(p, 0.52f);
    Title(p, Txt("ID_M_IGMMP_MULTIPLAYER_PATH", "MULTIPLAYER /"), Txt("ID_M_IGMMP_GAME_MENU_HEADER", "GAME MENU"));

    enum Entry { Resume, Board, Team, Customise, Tags, Ai, Settings, Suicide, Quit, EntryCount };
    const char* names[EntryCount] = {Txt("ID_M_IGMMP_RESUME", "RESUME"), Txt("ID_M_IGMMP_SCOREBOARD", "SCOREBOARD"), Txt("ID_M_IGMMP_SQUAD", "SQUAD & TEAM"),
                                     "CUSTOMIZE", Txt("ID_M_DOGTAGS", "DOG TAGS"), "AI PLAYERS", Txt("ID_M_IGMMP_OPTIONS", "OPTIONS"), Txt("ID_M_IGMMP_SUICIDE", "SUICIDE"), Txt("ID_M_IGMMP_QUIT", "QUIT")};
    float y = 97.0f;
    for (int i = 0; i < EntryCount; ++i) {
        const bool can = i == Customise ? m.gun.list.empty() : i != Suicide || f.hud.player_alive; // in Gun Master everybody has the same
        const bool hot = can && p.Hot(96.0f, y, 371.0f, 42.0f);
        if (hot) p.Bar(96.0f, y, 371.0f, 42.0f, TcBar::Orange);
        else p.Row(96.0f, y, 371.0f, 42.0f, false, false);
        p.Bold(108.0f, y + 29.5f, names[i], 24.0f, hot ? TcLook::Dark : TcLook::Hud, 0, 350.0f, can ? 1.0f : 0.35f);
        if (hot && p.in.lmb_clicked) {
            switch (i) {
            case Resume:    act.type = MenuActionType::ResumeGame; break;
            case Board:     end_board_ = true; break;
            case Team:      page_ = TcPage::Squad; break;
            case Customise: page_ = TcPage::Customize; break;
            case Tags:      page_ = TcPage::DogTags; break;
            case Ai:        show_ai_ = true; break;
            case Settings:  options_return = AppScreen::PauseMenu; screen = AppScreen::Options; break;
            case Suicide:   asks_ = MenuActionType::TcSuicide; break;                // both ask first, as in TC
            case Quit:      asks_ = MenuActionType::DisconnectToMainMenu; break;
            default: break;
            }
        }
        y += 44.0f;
    }

    // What the server is set to
    {
        const TcPreset preset = PresetOf(m.server);
        const bool hot = p.Hot(96.0f, 514.0f, 371.0f, 42.0f);
        p.Row(96.0f, 514.0f, 371.0f, 42.0f, false, hot);
        p.Text(108.0f, 541.0f, Txt("ID_M_SERVER_GAME_TYPE", "PRESET"), 15.0f, TcLook::Dim, 0, 90.0f);
        p.Bold(204.0f, 543.0f, TcPresetName(preset), 20.0f, preset == TcPreset::Normal ? TcLook::Hud : TcLook::Orange, 0, 150.0f);
        p.Text(457.0f, 541.0f, "ALL SETTINGS", 14.0f, hot ? TcLook::Hud : TcLook::Dim, 2, 110.0f);
        if (hot && p.in.lmb_clicked) show_rules_ = true;
    }

    // What the round is about
    const bool rush = f.hud.rush_active;
    p.Bar(470.0f, 97.0f, 354.0f, 56.0f, TcBar::Orange);
    p.Bold(479.0f, 115.0f, ModeName(f), 15.0f, TcLook::Dark);
    p.Bold(478.0f, 143.0f, LevelName(f), 27.0f, TcLook::Hud, 0, 336.0f);
    p.Panel(470.0f, 154.0f, 354.0f, 402.0f);
    p.Bold(479.0f, 180.0f, Txt("ID_M_IGMMP_OBJECTIVES", "OBJECTIVES"), 21.0f, TcLook::Hud);
    const char* what = Txt("ID_M_IGMMP_GAMEMODE_DESCRIPTION_CONQUEST", "Take the flags and wear the other side down.");
    const GameMode mode = static_cast<GameMode>(m.mode);
    const bool frags = IsDeathmatchMode(mode);
    if (rush) {
        what = m.attackers == OwnTeam(f)
            ? Txt("ID_M_IGMMP_GAMEMODE_DESCRIPTION_RUSH_ATTACK", "Blow up every M-COM station before your side runs out of tickets.")
            : Txt("ID_M_IGMMP_GAMEMODE_DESCRIPTION_RUSH_DEFEND", "Keep the M-COM stations whole: hold off the attackers and disarm their charges.");
    } else if (mode == GameMode::SquadDeathmatch) {
        what = "Four squads against each other. Whoever gets to the kill limit first wins."; // TC's own words promise an infantry fighting vehicle, and no map here has one
    } else if (mode == GameMode::GunMaster) {
        what = Txt("ID_M_GUNMASTER_DESC", "Every kill brings the next weapon. Whoever is through all of them first wins for their team.");
    } else if (frags) {
        what = Txt("ID_M_TEAM_DEATHMATCH_DESC", "Two teams against each other. Whoever gets to the kill limit first wins.");
    } else if (mode == GameMode::Domination) {
        what = Txt("ID_M_DOMINATION_DESC", "Two teams fight for the flags. Whoever has more of them bleeds the others.");
    }
    y = 203.0f;
    for (const std::string& line : p.Wrap(what, 16.0f, 334.0f, frags || mode == GameMode::Domination ? 9u : 5u)) { p.Text(479.0f, y, line, 16.0f, TcLook::Dim); y += 20.0f; }
    y += 14.0f;
    if (rush) {
        // The two stations this is about right now
        const bool attack = m.attackers == OwnTeam(f);
        for (uint32_t i = 0u; i < std::min<uint32_t>(f.hud.rush_mcom_count, 8u); ++i) {
            const RushMcomState& mc = f.hud.rush_mcoms[i];
            if (mc.sector != f.hud.rush_sector) continue;
            const char letter[2] = {mc.label[0] ? mc.label[0] : static_cast<char>('A' + i % 2u), 0};
            const bool armed = mc.state == 1u, gone = mc.state == 2u;
            const TcLook look = gone ? TcLook::Dim : (armed ? TcLook::Enemy : (attack ? TcLook::Hud : TcLook::Friend));
            p.Row(470.0f, y - 17.0f, 354.0f, 26.0f, false, false);
            p.Icon(attack ? "iconsingame/mc_iconsingamebig/objectiveattacker" : "iconsingame/mc_iconsingamebig/objectivedefender", 491.0f, y - 4.0f, 0.55f, {1.0f, 1.0f, 1.0f, gone ? 0.35f : 1.0f});
            p.Bold(491.0f, y + 0.9f, letter, 14.0f, TcLook::Plain, 1);
            p.Bold(510.0f, y + 1.5f, letter[0] == 'A' ? Txt("ID_M_IGMMP_OBJECTIVE_RUSH_A", "Rush objective A.") : Txt("ID_M_IGMMP_OBJECTIVE_RUSH_B", "Rush objective B."), 15.0f, look, 0, 200.0f);
            if (armed || gone) p.Bold(815.0f, y + 1.5f, gone ? "DESTROYED" : Txt("ID_H_INT_LEVEL_SETUPS_ARMED", "ARMED"), 15.0f, look, 2);
            y += 28.0f;
        }
    } else if (frags) {
        char goal[48];
        std::snprintf(goal, sizeof(goal), "KILLS TO WIN: %d", static_cast<int>(m.tickets_max));
        p.Bold(479.0f, y, goal, 16.0f, TcLook::Hud);
    } else {
        struct Sign { const char* icon; const char* id; const char* text; TcLook look; };
        const Sign signs[] = {
            {"iconsingame/mc_iconsingamesmall/friendlyflag", "ID_M_IGMMP_OBJECTIVE_CONQUEST_FRIENDLY", "Captured flag", TcLook::Friend},
            {"iconsingame/mc_iconsingamesmall/enemyflag", "ID_M_IGMMP_OBJECTIVE_CONQUEST_ENEMY", "Enemy flag", TcLook::Enemy},
            {"iconsingame/mc_iconsingamesmall/neutralflag", "ID_M_IGMMP_OBJECTIVE_CONQUEST_NEUTRAL", "Neutral flag", TcLook::Hud}};
        for (const Sign& s : signs) {
            p.Icon(s.icon, 491.0f, y - 5.5f, 1.0f);
            p.Bold(510.0f, y, Txt(s.id, s.text), 16.0f, s.look);
            y += 26.0f;
        }
        y += 6.0f;
        for (size_t i = 0u; i < f.control_points.size() && y < 540.0f; ++i) {
            const ControlPointState& cp = f.control_points[i];
            if (cp.unable_to_change_team) continue;
            const bool own = cp.owner_team == OwnTeam(f);
            p.Row(470.0f, y - 17.0f, 354.0f, 26.0f, false, false);
            p.Icon(own ? signs[0].icon : (cp.owner_team == 0 ? signs[2].icon : signs[1].icon), 491.0f, y - 4.0f, 1.0f);
            const char letter[2] = {FlagLetter(f, static_cast<int>(i)), 0};
            p.Bold(491.0f, y + 0.6f, letter, 13.0f, TcLook::Plain, 1);
            p.Bold(510.0f, y + 1.5f, UpperText(cp.name), 15.0f, own ? TcLook::Friend : (cp.owner_team == 0 ? TcLook::Hud : TcLook::Enemy), 0, 300.0f);
            y += 28.0f;
        }
    }

    // Your side
    if (m.side != 0u) SquadBoxes(p, 827.0f, 97.0f, 357.0f, 56.0f, nullptr);
    else TicketBoxes(p, 827.0f, 97.0f, 357.0f, 56.0f);
    p.Panel(827.0f, 154.0f, 357.0f, 402.0f);
    p.Bold(838.0f, 180.0f, Txt("ID_M_IGMMP_YOUR_TEAM", "YOUR TEAM"), 21.0f, TcLook::Hud);
    y = 192.0f;
    int place = 0;
    for (const TcScoreRow& r : m.score_rows) {
        if (r.team != OwnTeam(f) || place >= 12) continue;
        ++place;
        p.Row(827.0f, y, 357.0f, 24.0f, r.is_you, false);
        RankIcon(p, r.rank, 834.0f, y + 2.0f, 20.0f);
        p.Icon(SmallClassIcon(r.cls), 869.0f, y + 12.0f, 0.9f);
        p.Bold(884.0f, y + 17.0f, r.name, 15.0f, r.in_your_squad ? TcLook::Squad : TcLook::Friend, 0, 200.0f);
        p.Bold(1175.0f, y + 17.0f, std::to_string(r.score), 15.0f, TcLook::Hud, 2);
        y += 25.0f;
    }
    if (place == 0) {
        for (const TcSquadMate& q : m.squad) {
            p.Row(827.0f, y, 357.0f, 24.0f, q.is_you, false);
            p.Icon(SmallClassIcon(q.cls), 842.0f, y + 12.0f, 0.9f);
            p.Bold(862.0f, y + 17.0f, q.name, 15.0f, TcLook::Squad, 0, 240.0f);
            y += 25.0f;
        }
    }
    if (p.live) return act;
    const MenuActionType what_for = asks_;
    const bool dies = what_for == MenuActionType::TcSuicide;
    if (dies && !f.hud.player_alive) {                                            // somebody else was quicker
        asks_ = MenuActionType::None;
    } else if (Asked(p, dies ? Txt("ID_M_POPUP_SUICIDE_HEADER", "COMMIT SUICIDE?") : Txt("ID_M_POPUP_QUIT_TO_MENU", "QUIT TO MENU"),
                     dies ? Txt("ID_M_POPUP_SUICIDE_TEXT", "Your soldier dies, and you can deploy again.") : Txt("ID_M_POPUP_QUIT_TEXT", "Leave this match and go back to the menu?"),
                     Txt("ID_M_POPUP_OK", "OK"), Txt("ID_M_POPUP_CANCEL", "CANCEL"))) {
        act.type = what_for;
        act.deploy_request = deploy;
    }
    return act;
}

} // namespace turncoat::ui

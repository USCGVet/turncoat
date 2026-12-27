#pragma once

// Part of test_ui: TC's screens without a TC installation. Layout at every window size, what a
// click does, and the requests that come out of it.

#include "tc_menu.h"
#include "../assets/tc_ui_assets.h"

#include "../core/tc_crosshair.h"
#include "../core/tc_rose.h"
#include "../core/tc_ui_theme.h"
#include "../core/holiday.h"
#include "../sim/tc_career.h"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace turncoat::ui::test {

#define TC_CHECK(cond)                                                                             \
    do {                                                                                            \
        if (!(cond)) {                                                                              \
            std::fprintf(stderr, "[test_ui] FAILED in TC screens, line %d: %s\n", __LINE__, #cond); \
            return 1;                                                                               \
        }                                                                                           \
    } while (0)

struct TcRig {
    RenderFrameData frame;
    MenuSystem menu;
    MenuContext ctx;
    UiDrawList dl;

    TcRig() {
        frame.stats.map_name = "MP_Subway";
        auto flag = [&](const char* name, Vec3 pos, int owner, bool base) {
            ControlPointState cp;
            cp.name = name;
            cp.pos = pos;
            cp.owner_team = owner;
            cp.unable_to_change_team = base;
            frame.control_points.push_back(cp);
        };
        flag("CAFE / STREET", {82.7f, 64.4f, -313.2f}, 2, false);
        flag("TICKET HALL", {84.6f, 64.6f, -201.6f}, 0, false);
        flag("LOCKERS / METRO", {70.4f, 59.3f, -66.3f}, 1, false);
        flag("US HQ", {-2.0f, 68.2f, 104.0f}, 1, true);
        flag("RU HQ", {83.7f, 63.4f, -390.2f}, 2, true);
        frame.hud.player_team = 1u;
        frame.hud.player_alive = false;
        TcMatchHud& m = frame.hud.tc;
        m.active = true;
        m.life = TcLifeState::Dead;
        m.tickets[1] = 214;
        m.tickets[2] = 187;
        m.squad_id = 3u;
        std::snprintf(m.squad_name, sizeof(m.squad_name), "CHARLIE");
        for (int i = 0; i < 4; ++i) {
            TcSquadMate q;
            std::snprintf(q.name, sizeof(q.name), "Mate%d", i);
            q.soldier = 100 + i;
            q.is_you = i == 1;
            m.squad.push_back(q);
        }
        for (int i = 0; i < 64; ++i) {
            TcScoreRow r;
            std::snprintf(r.name, sizeof(r.name), "Soldier%d", i);
            r.team = static_cast<uint8_t>(1 + i % 2);
            r.squad = static_cast<uint8_t>(1 + i / 8);
            r.rank = static_cast<uint8_t>(i);
            r.score = 6400 - i * 90;
            r.ping = static_cast<uint16_t>(i * 4);
            r.is_you = i == 18;
            m.score_rows.push_back(r);
        }
        m.squads = {{1u, 2u, false}, {2u, 4u, false}, {3u, 4u, false}, {4u, 1u, true}, {21u, 3u, false}};
        DeployRequest d;
        d.team = 1u;
        menu.SetDeploySelection(d);
        ctx.screen = AppScreen::DeployScreen;
        ctx.frame = &frame;
        Size(1280u, 720u);
        ctx.time_sec = 10.0f;
    }
    // Squad Deathmatch, with so many people in each of its four squads
    void FourSides(uint8_t own, int people) {
        TcMatchHud& m = frame.hud.tc;
        m.mode = static_cast<uint8_t>(GameMode::SquadDeathmatch);
        m.side = own;
        const int32_t kills[4] = {12, 34, 7, 21};
        std::copy(std::begin(kills), std::end(kills), std::begin(m.tickets));
        m.tickets_max = 50;
        m.score_rows.clear();
        for (int i = 0; i < people * 4; ++i) {
            TcScoreRow r;
            std::snprintf(r.name, sizeof(r.name), "Soldier%d", i);
            r.team = static_cast<uint8_t>(1 + i % 4);
            r.squad = static_cast<uint8_t>(r.team + 4 * (i / 16));
            r.is_you = i == own - 1;
            m.score_rows.push_back(r);
        }
        m.squads.clear();
        TcSpawnOption o;
        o.kind = TcSpawnKind::Base;
        o.available = true;
        m.spawns = {o};
        DeployRequest d;
        d.team = own;
        menu.SetDeploySelection(d);
    }
    void Size(uint32_t w, uint32_t h) {
        ctx.screen_w = w;
        ctx.screen_h = h;
        frame.ui_scale = ComputeEffectiveUiScale(w, h, 1.0f);
    }
    void Go(AppScreen s) {
        ctx.screen = s;
        frame.screen = s;
        menu.SetScreen(s);
    }
    UiMouseInput Mouse(float x, float y) const {
        const float w = static_cast<float>(ctx.screen_w), h = static_cast<float>(ctx.screen_h), s = std::min(w / 1280.0f, h / 720.0f);
        UiMouseInput in;
        in.x = (w - 1280.0f * s) * 0.5f + x * s;
        in.y = (h - 720.0f * s) * 0.5f + y * s;
        return in;
    }
    MenuAction Step(const UiMouseInput& in) {
        ctx.time_sec += 0.5f;
        PrepareTcFrame(frame, menu.GetDeploySelection());
        const MenuAction a = menu.UpdateAndBuildDrawList(ctx, in, dl);
        ctx.screen = menu.GetScreen();
        return a;
    }
    MenuAction Idle() { return Step(Mouse(-50.0f, -50.0f)); }
    MenuAction Click(float x, float y) {            // stage units
        UiMouseInput in = Mouse(x, y);
        in.lmb_clicked = in.lmb_down = true;
        return Step(in);
    }
    MenuAction Key(char c, bool enter = false, bool escape = false) {
        UiMouseInput in = Mouse(-50.0f, -50.0f);
        in.typed_char = c;
        in.enter = enter;
        in.escape = escape;
        return Step(in);
    }
    bool Shows(const char* text) const {
        for (const TcUiCmd& c : dl.tc) if (c.type == TcUiCmdType::Text && c.text == text) return true;
        return false;
    }
    // The whole of the text that begins like this
    std::string Beginning(const char* with) const {
        for (const TcUiCmd& c : dl.tc) if (c.type == TcUiCmdType::Text && c.text.rfind(with, 0u) == 0u) return c.text;
        return {};
    }
    // The tabs of the deploy screen
    void Page(const char* name) {
        Idle();
        float x = 0.0f, y = 0.0f;
        if (Find(name, x, y)) Click(x, y);
        Idle();
    }
    // Out of a match, from the game menu
    void OpenOptions() {
        Go(AppScreen::Playing);
        Idle();                                     // the game menu opens with its first page
        Go(AppScreen::PauseMenu);
        Idle();
        Click(200.0f, 382.0f);
        Idle();
    }
    const PlayerLoadoutConfig& loadout() const { return menu.GetDeploySelection().loadout; }
    // Middle of a tile, found by its label, in stage units
    bool Find(const char* text, float& x, float& y) const {
        const float w = static_cast<float>(ctx.screen_w), h = static_cast<float>(ctx.screen_h), s = std::min(w / 1280.0f, h / 720.0f);
        for (const TcUiCmd& c : dl.tc) {
            if (c.type != TcUiCmdType::Text || c.text != text) continue;
            x = (c.x - (w - 1280.0f * s) * 0.5f) / s + 4.0f;
            y = (c.y - (h - 720.0f * s) * 0.5f) / s - 4.0f;
        }
        return x > 0.0f;
    }
};

inline int CheckLayout(const TcRig& r, const char* what) {
    const float w = static_cast<float>(r.ctx.screen_w), h = static_cast<float>(r.ctx.screen_h);
    int depth = 0;
    TC_CHECK(!r.dl.tc.empty() && r.dl.tc.size() < 6000u);
    for (const TcUiCmd& c : r.dl.tc) {
        const bool finite = std::isfinite(c.x) && std::isfinite(c.y) && std::isfinite(c.w) && std::isfinite(c.h);
        bool inside = true;
        if (c.type == TcUiCmdType::ClipPush) ++depth;
        if (c.type == TcUiCmdType::ClipPop) --depth;
        const bool box = c.type == TcUiCmdType::Rect || c.type == TcUiCmdType::Gradient || c.type == TcUiCmdType::Outline ||
                         c.type == TcUiCmdType::Map || c.type == TcUiCmdType::ClipPush;
        if (box && depth == 0) inside = c.x >= -1.0f && c.y >= -1.0f && c.x + c.w <= w + 1.0f && c.y + c.h <= h + 1.0f && c.w >= 0.0f && c.h >= 0.0f;
        if (c.type == TcUiCmdType::Text) inside = c.x >= -1.0f && c.x <= w + 1.0f && (depth > 0 || (c.y > 0.0f && c.y <= h + 1.0f)) && c.style.size >= 7.0f;
        if (!finite || !inside || depth < 0) {
            std::fprintf(stderr, "[test_ui] FAILED: TC %s at %.0fx%.0f: command %d '%s' at %.1f,%.1f %.1fx%.1f\n", what, w, h,
                         static_cast<int>(c.type), c.text.c_str(), c.x, c.y, c.w, c.h);
            return 1;
        }
    }
    TC_CHECK(depth == 0);
    return 0;
}

inline int TcLayouts() {
    struct Size { uint32_t w, h; };
    for (const Size z : {Size{1280u, 720u}, Size{1920u, 1080u}, Size{2560u, 1440u}, Size{3840u, 2160u}, Size{3440u, 1440u}, Size{1024u, 768u}}) {
        TcRig r;
        r.Size(z.w, z.h);
        r.Idle();
        if (CheckLayout(r, "deploy")) return 1;
        TC_CHECK(r.menu.ShowsTcScreens() && r.dl.commands.empty() && r.dl.show_cursor && !r.dl.draw_ingame_hud);
        for (float x : {400.0f, 480.0f, 565.0f, 660.0f, 780.0f, 890.0f, 1000.0f, 1120.0f}) {      // every list of items
            r.Click(x, 590.0f);
            r.Idle();
            if (CheckLayout(r, "item list")) return 1;
            r.Click(x, 590.0f);
        }
        for (uint8_t page = 1u; page <= 3u; ++page) {
            r.menu.OpenTcPage(page);
            for (int slot = 0; slot < 9; ++slot) {
                if (page == 1u) r.Click(200.0f, 158.0f + 49.5f * static_cast<float>(slot));
                r.Idle();
                if (CheckLayout(r, page == 1u ? "customize" : page == 2u ? "squad" : "dog tags")) return 1;
            }
        }
        r.Go(AppScreen::Playing);
        r.frame.hud.player_alive = true;
        r.frame.hud.show_scoreboard = true;
        r.Idle();
        if (CheckLayout(r, "scoreboard")) return 1;
        TC_CHECK(r.dl.draw_ingame_hud && !r.dl.show_cursor);
        r.frame.hud.show_scoreboard = false;
        r.Idle();
        TC_CHECK(r.dl.tc.empty() && r.dl.draw_ingame_hud);
        r.Go(AppScreen::PauseMenu);
        r.Idle();
        if (CheckLayout(r, "game menu")) return 1;
        r.OpenOptions();
        if (CheckLayout(r, "options: rules")) return 1;
        r.Page("VIDEO, AUDIO, CONTROLS");
        if (CheckLayout(r, "options")) return 1;
    }
    return 0;
}

inline int TcDeploying() {
    TcRig r;
    // Without a list from the simulation the flags make one
    r.Idle();
    const std::vector<TcSpawnOption>& s = r.frame.hud.tc.spawns;
    TC_CHECK(s.size() == 4u && s[0].kind == TcSpawnKind::Flag && !s[0].available && s[2].available && s[3].kind == TcSpawnKind::Base && s[3].ref == 3);
    MenuAction a = r.Click(1064.0f, 650.0f);
    TC_CHECK(a.type == MenuActionType::DeployPlayer && a.deploy_request.spawn_kind == 0u && a.deploy_request.cp_index == 3 && a.deploy_request.kit == KitId::Assault);

    // List on the right: heading, four mates' lines are missing here (no such spawn points), then the flags
    float x = 0.0f, y = 0.0f;
    TC_CHECK(r.Find("LOCKERS / METRO", x, y));
    r.Click(x, y);
    a = r.Key(' ');
    TC_CHECK(a.type == MenuActionType::DeployPlayer && a.deploy_request.spawn_kind == 1u && a.deploy_request.spawn_ref == 2 && a.deploy_request.cp_index == 2);
    x = 0.0f;
    TC_CHECK(r.Find("TICKET HALL", x, y));
    r.Click(x, y);                                  // not ours: the choice stays
    a = r.Key(0, true);
    TC_CHECK(a.type == MenuActionType::DeployPlayer && a.deploy_request.spawn_ref == 2);
    r.frame.control_points[2].owner_team = 2;       // lost meanwhile: back to the base
    r.frame.hud.tc.spawns.clear();
    a = r.Key(0, true);
    TC_CHECK(a.deploy_request.spawn_kind == 0u && a.deploy_request.spawn_ref == 3);

    // A squad mate, chosen on the map with a double click
    TcSpawnOption mate;
    mate.kind = TcSpawnKind::SquadMate;
    mate.ref = 102;
    mate.pos = {75.0f, 60.0f, -150.0f};
    mate.available = true;
    std::snprintf(mate.label, sizeof(mate.label), "Mate2");
    r.frame.hud.tc.spawns.push_back(mate);
    r.Idle();
    x = 0.0f;
    TC_CHECK(r.Find("Mate2", x, y));
    r.Click(x, y);
    r.ctx.time_sec -= 0.4f;
    a = r.Click(x, y);
    TC_CHECK(a.type == MenuActionType::DeployPlayer && a.deploy_request.spawn_kind == 2u && a.deploy_request.spawn_ref == 102 && a.deploy_request.cp_index == 3);

    // Too early: the button arms, and the soldier goes in when the time is up
    r.frame.hud.tc.respawn_sec = 3.0f;
    a = r.Click(1064.0f, 650.0f);
    TC_CHECK(a.type == MenuActionType::None);
    a = r.Idle();
    TC_CHECK(a.type == MenuActionType::None);
    r.frame.hud.tc.respawn_sec = 0.0f;
    a = r.Idle();
    TC_CHECK(a.type == MenuActionType::DeployPlayer);
    TC_CHECK(r.Idle().type == MenuActionType::None);

    // The spy: chosen at any time, and one gets in once there is a place
    {
        std::vector<TcSpawnOption>& list = r.frame.hud.tc.spawns;
        r.frame.hud.tc.spy.allowed = true;
        TcSpawnOption spy;
        spy.kind = TcSpawnKind::Spy;
        spy.ref = 77;
        spy.pos = {75.0f, 60.0f, -250.0f};
        spy.wait = true;
        std::snprintf(spy.label, sizeof(spy.label), "SPY Somebody");
        std::snprintf(spy.reason, sizeof(spy.reason), "SQUAD IS FULL");
        // There is none yet: one waits for whoever will be the next
        list.push_back(spy);
        list.back().ref = -1;
        std::snprintf(list.back().label, sizeof(list.back().label), "SPY");
        std::snprintf(list.back().reason, sizeof(list.back().reason), "NOBODY TO JOIN YET");
        r.Idle();
        if (CheckLayout(r, "deploy screen without a spy to join")) return 1;
        x = 0.0f;
        TC_CHECK(r.Find("NOBODY TO JOIN YET", x, y));
        r.Click(x, y);
        TC_CHECK(r.menu.TcWantsSpy() == 1u && r.menu.TcWatchedMate() == -1);
        TC_CHECK(r.Key(' ').type == MenuActionType::None && r.Idle().type == MenuActionType::None && r.Shows("YOU ARE NEXT"));
        list.back() = spy;
        list.back().available = true;
        a = r.Idle();
        TC_CHECK(a.type == MenuActionType::DeployPlayer && a.deploy_request.spawn_kind == static_cast<uint8_t>(TcSpawnKind::Spy) && a.deploy_request.spawn_ref == 77);
        list.back() = spy;
        r.Idle();
        if (CheckLayout(r, "deploy screen with a spy")) return 1;
        x = 0.0f;
        TC_CHECK(r.Find("SPY Somebody", x, y));
        // Whoever has chosen to be the spy finds them there as well, and a click on them means: next to them
        r.Key('5');
        r.Idle();
        TC_CHECK(r.menu.TcWantsSpy() == 2u && r.Find("SPY Somebody", x, y));
        r.Click(x, y);
        r.Idle();
        TC_CHECK(r.menu.TcWantsSpy() == 1u && r.Shows("THE SPY'S COMRADE") && r.Shows("2 CLAYMORES"));
        r.Key('5');
        r.Idle();
        TC_CHECK(r.menu.TcWantsSpy() == 2u && !r.Shows("THE SPY'S COMRADE"));
        x = 0.0f;
        TC_CHECK(r.Find("SPY Somebody", x, y));
        r.ctx.time_sec += 1.0f;
        r.Click(x, y);
        TC_CHECK(r.menu.TcWantsSpy() && r.menu.TcWatchedMate() == 77);
        TC_CHECK(r.Key(' ').type == MenuActionType::None);
        TC_CHECK(r.Idle().type == MenuActionType::None);       // waits
        if (CheckLayout(r, "deploy screen waiting for the spy")) return 1;
        list.back().available = true;
        a = r.Idle();
        TC_CHECK(a.type == MenuActionType::DeployPlayer && a.deploy_request.spawn_kind == static_cast<uint8_t>(TcSpawnKind::Spy) && a.deploy_request.spawn_ref == 77);
        // Waits, and then takes the base after all: only when told so
        list.back().available = false;
        r.Idle();
        r.Key(' ');
        x = 0.0f;
        TC_CHECK(r.Find("US BASE", x, y));
        TC_CHECK(r.Click(x, y).type == MenuActionType::None);
        TC_CHECK(r.Idle().type == MenuActionType::None && !r.menu.TcWantsSpy());
        // The spy dies meanwhile: nobody ends up elsewhere unasked
        x = 0.0f;
        TC_CHECK(r.Find("SPY Somebody", x, y));
        r.ctx.time_sec += 1.0f;
        r.Click(x, y);
        r.Key(' ');
        list.pop_back();
        TC_CHECK(r.Idle().type == MenuActionType::None && r.Idle().type == MenuActionType::None && !r.menu.TcWantsSpy());
        // Or be the spy. A bot is it already: one is next, or not, as the match has it
        TcSpyHud& own = r.frame.hud.tc.spy;
        std::snprintf(own.who, sizeof(own.who), "OneOfThem");
        r.Key('5');
        r.Idle();
        TC_CHECK(r.menu.TcWantsSpy() == 2u && r.Shows("ONEOFTHEM IS THE SPY"));
        if (CheckLayout(r, "deploy screen, the spy's place is taken")) return 1;
        TC_CHECK(r.Key(' ').type == MenuActionType::None && r.Idle().type == MenuActionType::None && r.Shows("AS SOON AS ONEOFTHEM FALLS"));
        if (CheckLayout(r, "deploy screen, next in line for the spy's place")) return 1;
        own.who[0] = '\0';
        a = r.Idle();
        TC_CHECK(a.type == MenuActionType::DeployPlayer && a.deploy_request.spy);
        std::snprintf(own.who, sizeof(own.who), "OneOfThem");
        own.overrule = false;
        r.Idle();
        TC_CHECK(r.Key(' ').type == MenuActionType::None && r.Idle().type == MenuActionType::None && r.Shows("ONEOFTHEM IS THE SPY"));
        own.who[0] = '\0';
        TC_CHECK(r.Idle().type == MenuActionType::None);       // nobody has asked for anything since
        own.overrule = true;
        if (CheckLayout(r, "deploy screen as a spy")) return 1;
        TC_CHECK(r.Key(' ').deploy_request.spy);
        r.Key('1');
        TC_CHECK(!r.Key(' ').deploy_request.spy);
    }

    // Classes by key; the recon goes in with a bolt or marksman rifle and its scope
    r.Key('2');
    TC_CHECK(r.menu.GetDeploySelection().kit == KitId::AntiTank);
    r.Key('4');
    a = r.Key(' ');
    TC_CHECK(a.deploy_request.kit == KitId::Sniper);
    TC_CHECK(a.deploy_request.loadout.for_kit(KitId::Sniper).optic == OpticAttachment::RifleScope8x);
    TC_CHECK(a.deploy_request.loadout.for_kit(KitId::Sniper).gadget1 == TcDefaultGadget(TcSoldierClass::Recon, 1));

    // Pick a gun from the list above the class bar
    r.Key('1');
    r.Click(660.0f, 590.0f);
    r.Idle();
    x = 0.0f;
    TC_CHECK(r.Find("M416", x, y));
    r.Click(x, y);
    r.Idle();
    a = r.Key(' ');
    TC_CHECK(a.type == MenuActionType::DeployPlayer && a.deploy_request.primary_weapon_id == static_cast<uint8_t>(PrimaryWeaponId::M416));
    TC_CHECK(a.deploy_request.loadout.for_kit(KitId::Assault).primary_weapon_id == static_cast<uint16_t>(PrimaryWeaponId::M416));

    // Medic is a TC2 kit
    DeployRequest medic = r.menu.GetDeploySelection();
    medic.kit = KitId::Medic;
    TC_CHECK(TcDeployRequest(medic).kit == KitId::Assault);

    // Other pages and back
    r.Page("SQUAD");
    TC_CHECK(r.Shows("SQUADS"));
    r.Key(0, false, true);
    r.Page("CUSTOMIZE");
    TC_CHECK(r.Shows("RESET CLASS"));
    r.Page("DEPLOY");                               // the tabs are there on every page
    TC_CHECK(r.Shows("DEPLOY POINTS") && !r.Shows("RESET CLASS"));
    for (const char* page : {"SQUADS", "RESET CLASS", "DOG TAGS TAKEN", "DEPLOY POINTS"}) {
        r.Key('e');
        r.Idle();
        TC_CHECK(r.Shows(page));
    }
    r.Key('q');
    r.Idle();
    TC_CHECK(r.Shows("DOG TAGS TAKEN"));
    r.Key(0, false, true);
    r.Key(0, false, true);
    TC_CHECK(r.menu.GetScreen() == AppScreen::PauseMenu);
    return 0;
}

inline int TcKits() {
    // Whatever a list offers can be worn, fits, and is what goes to the simulation
    PlayerLoadoutConfig l;
    for (int c = 0; c < 4; ++c) {
        const TcSoldierClass cls = static_cast<TcSoldierClass>(c);
        for (uint8_t team = 1u; team <= 2u; ++team) {
            for (const TcItem& gun : TcItemsFor(TcSlot::Primary, cls, team, l)) {
                TcEquip(TcSlot::Primary, gun.value, cls, team, l);
                for (int i = 0; i < static_cast<int>(TcSlot::Count); ++i) {
                    const TcSlot slot = static_cast<TcSlot>(i);
                    const std::vector<TcItem> items = TcItemsFor(slot, cls, team, l);
                    TC_CHECK(items.empty() != TcSlotShown(slot, cls, team, l));
                    TC_CHECK(TcSlotName(slot, cls, team, l)[0] != 0);
                    if (slot == TcSlot::Primary) continue;
                    for (const TcItem& it : items) {
                        TC_CHECK(it.ui.name && it.ui.name[0]);
                        TcEquip(slot, it.value, cls, team, l);
                        TC_CHECK(TcItemInUse(slot, cls, team, l) == it.value);
                    }
                }
                TC_CHECK(TcItemInUse(TcSlot::Primary, cls, team, l) == gun.value);
                DeployRequest d;
                d.team = team;
                d.kit = TcClassKit(cls);
                d.loadout = l;
                const KitLoadoutSelection s = TcDeployRequest(d).loadout.for_kit(d.kit);
                const TcGunOptions& fit = TcGunOptionsFor(static_cast<PrimaryWeaponId>(gun.value));
                TC_CHECK(fit.fits(s.optic) && fit.fits(s.underbarrel) && fit.fits(s.barrel));
                TC_CHECK(IsTcGadgetValid(cls, 1, s.gadget1) && IsTcGadgetValid(cls, 2, s.gadget2) && s.gadget3 == KitGadgetId::None);
            }
        }
    }

    // Every gun keeps its own attachments
    PlayerLoadoutConfig k;
    const TcSoldierClass a = TcSoldierClass::Assault;
    TcEquip(TcSlot::Primary, static_cast<int>(PrimaryWeaponId::M416), a, 1u, k);
    TcEquip(TcSlot::Optic, static_cast<int>(OpticAttachment::Acog4x), a, 1u, k);
    TcEquip(TcSlot::Primary, static_cast<int>(PrimaryWeaponId::Aek971), a, 1u, k);
    TC_CHECK(TcItemInUse(TcSlot::Optic, a, 1u, k) == static_cast<int>(OpticAttachment::IronSights));
    TcEquip(TcSlot::Primary, static_cast<int>(PrimaryWeaponId::M416), a, 1u, k);
    TC_CHECK(TcItemInUse(TcSlot::Optic, a, 1u, k) == static_cast<int>(OpticAttachment::Acog4x));
    // Patterns: only those the gun has, and they stay with it. They are there from the start, also for who earns the rest.
    struct Painted {
        TcGunOptions& m416 = TcGunOptionsFor(PrimaryWeaponId::M416);
        const TcGunOptions was = m416;
        Painted() { for (const size_t i : {size_t{0u}, size_t{1u}}) std::snprintf(m416.camos[i], sizeof(m416.camos[i]), "%s", i == 0u ? "abu" : "kamysh"); }
        ~Painted() { m416 = was; }
    } painted;
    const auto patterns = [&] { return TcItemsFor(TcSlot::GunCamo, a, 1u, k); };
    TC_CHECK(patterns().size() == 3u && patterns()[1].ui.picture == std::string("specializations/camo/premiumcamo_abu") && patterns()[2].ui.picture == std::string("specializations/camo/premiumcamo_kamysh"));
    TcEquip(TcSlot::GunCamo, 2, a, 1u, k);
    TC_CHECK(TcItemInUse(TcSlot::GunCamo, a, 1u, k) == 2 && TcItemInUse(TcSlot::Optic, a, 1u, k) == static_cast<int>(OpticAttachment::Acog4x));
    TcEquip(TcSlot::Primary, static_cast<int>(PrimaryWeaponId::Aek971), a, 1u, k);
    TC_CHECK(patterns().size() == 1u && TcItemInUse(TcSlot::GunCamo, a, 1u, k) == 0);
    TcEquip(TcSlot::Primary, static_cast<int>(PrimaryWeaponId::M416), a, 1u, k);
    TC_CHECK(TcItemInUse(TcSlot::GunCamo, a, 1u, k) == 2 && !TcLockOn(TcSlot::GunCamo, 2, PrimaryWeaponId::M416, 1u));
    DeployRequest go;
    go.team = 1u;
    go.kit = KitId::Assault;
    go.loadout = k;
    TC_CHECK(TcDeployRequest(go).loadout.for_kit(KitId::Assault).gun_camo == 2u);
    // The side's own gun follows a change of sides, a chosen one does not
    PlayerLoadoutConfig n;
    TC_CHECK(TcItemInUse(TcSlot::Primary, a, 1u, n) != TcItemInUse(TcSlot::Primary, a, 2u, n));
    TC_CHECK(TcItemInUse(TcSlot::Primary, a, 1u, k) == TcItemInUse(TcSlot::Primary, a, 2u, k));
    // The TC2 kits are left alone
    TC_CHECK(k.kits[0].primary_weapon_id == PlayerLoadoutConfig{}.kits[0].primary_weapon_id && !k.tc_rules);

    // Customize screen: second row = optics, then the ACOG
    TcRig r;
    r.menu.OpenTcPage(1u);
    r.Idle();
    r.Click(200.0f, 207.0f);
    r.Idle();
    float x = 0.0f, y = 0.0f;
    const TcUiName acog = TcOpticUi(OpticAttachment::Acog4x);
    std::string label = acog.name;
    for (char& ch : label) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    TC_CHECK(r.Find(label.c_str(), x, y));
    r.Click(x, y);
    TC_CHECK(TcItemInUse(TcSlot::Optic, a, 1u, r.loadout()) == static_cast<int>(OpticAttachment::Acog4x));
    r.Click(330.0f, 610.0f);       // reset
    TC_CHECK(TcItemInUse(TcSlot::Optic, a, 1u, r.loadout()) == static_cast<int>(OpticAttachment::IronSights));
    return 0;
}

// The dog tags on their shelves, and guns that have to be earned.
inline int TcCareerScreens() {
    const TcSoldierClass a = TcSoldierClass::Assault;
    const PrimaryWeaponId own = TcDefaultPrimary(KitId::Assault, 1u), better = PrimaryWeaponId::M416;
    TcRules rules;
    for (const int32_t p : {0, 1000, 8000}) rules.career.ranks.push_back({"", "", p, {}});
    TcAwards& w = rules.awards;
    w.categories = {{"wahA", -1}, {"arOwn", 0}};
    w.gun.assign(static_cast<size_t>(PrimaryWeaponId::Count), -1);
    w.gun[static_cast<size_t>(own)] = 1;
    w.unlocks = {{"u_better", TcUnlockKind::Gun, static_cast<uint8_t>(better)}, {"u_own_acog", TcUnlockKind::Part, 0u, 0u, 1, static_cast<uint8_t>(OpticAttachment::Acog4x)},
                 {"u_defib", TcUnlockKind::Gadget, static_cast<uint8_t>(KitGadgetId::Defibrillator)}};
    w.ways = {{0, TcUnlockWay::By::Rank, 2, 8000}, {1, TcUnlockWay::By::Kills, 1, 10}, {2, TcUnlockWay::By::Class, 0, 4000}};
    sim::TcCareer career;
    career.Use(&rules);
    struct Whose {
        explicit Whose(const sim::TcCareer& c) { TcUseCareer(&c); }
        ~Whose() { TcUseCareer(nullptr); }
    } whose(career);

    // Everything is there until the player wants to earn it. What they had chosen comes back with it.
    TcRig r;
    const auto gun = [&] { return static_cast<PrimaryWeaponId>(TcDeployRequest(r.menu.GetDeploySelection()).loadout.for_kit(KitId::Assault).primary_weapon_id); };
    DeployRequest d = r.menu.GetDeploySelection();
    TcEquip(TcSlot::Primary, static_cast<int>(better), a, 1u, d.loadout);
    r.menu.SetDeploySelection(d);
    TC_CHECK(gun() == better);
    career.SetEarning(true);
    TC_CHECK(gun() == own && TcItemInUse(TcSlot::Primary, a, 1u, r.loadout()) == static_cast<int>(own));
    TC_CHECK(TcDeployRequest(d).loadout.for_kit(KitId::Assault).gadget2 == KitGadgetId::None);
    r.menu.OpenTcPage(1u);
    r.Idle();
    float x = 0.0f, y = 0.0f;
    TC_CHECK(r.Shows("RANK 2") && r.Find("M416", x, y));
    career.SetEarning(false);
    TcEquip(TcSlot::Primary, static_cast<int>(own), a, 1u, d.loadout);
    r.menu.SetDeploySelection(d);
    career.SetEarning(true);
    r.Click(x, y);
    career.SetEarning(false);
    TC_CHECK(gun() == own);                        // nobody could take it
    career.SetEarning(true);
    career.SetPoints(8000);
    r.Click(x, y);
    TC_CHECK(gun() == better && !r.Shows("LOCKED"));
    const auto sight = [&] { return TcLockOn(TcSlot::Optic, static_cast<int>(OpticAttachment::Acog4x), own, 1u); };
    TC_CHECK(sight() && sight()->need == 10 && !TcLockOn(TcSlot::Optic, static_cast<int>(OpticAttachment::Acog4x), better, 1u));
    career.Count(TcStat::KillWith, 1, -1, 10);
    TC_CHECK(!sight());
    // Patterns on a gun: a service star with it for each
    const auto pattern = [&](uint8_t p) { return TcLockOn(TcSlot::GunCamo, p, own, 1u); };
    TC_CHECK(!pattern(0u) && pattern(1u) && pattern(1u)->need == 100 && career.Reached(*pattern(1u)) == 10 && pattern(2u) && pattern(2u)->need == 200);
    career.Count(TcStat::KillWith, 1, -1, 90);
    TC_CHECK(!pattern(1u) && pattern(2u));
    career.SetEarning(false);

    // The shelves
    const auto pairs = [&] {
        std::vector<const TcUiCmd*> p;
        for (const TcUiCmd& c : r.dl.tc) if (c.type == TcUiCmdType::DogTags) p.push_back(&c);
        return p;
    };
    r.menu.OpenTcPage(0u);
    r.Idle();
    r.Page("DOG TAGS");
    TC_CHECK(r.Shows("THIS SHELF IS WAITING FOR ITS FIRST PAIR") && r.Shows("0"));
    for (int i = 0; i < 600; ++i) career.TakeTags("Victim_" + std::to_string(i % 500), { static_cast<uint16_t>(41 + i % 500 % 44), static_cast<uint16_t>(i % 500 % 56) });
    r.Idle();
    TC_CHECK(r.Shows("600") && r.Shows("x2") && pairs().size() >= 15u && pairs().size() <= 20u);
    TC_CHECK(pairs()[0]->text == "Victim_99" && pairs()[0]->w == 52.0f && pairs()[0]->h == 43.0f && pairs()[1]->text == "Victim_98");
    if (CheckLayout(r, "dog tags on the shelves")) return 1;
    UiMouseInput wheel = r.Mouse(600.0f, 300.0f);
    wheel.wheel_delta = -1;
    r.Step(wheel);
    TC_CHECK(pairs()[0]->text == "Victim_94");
    for (int i = 0; i < 200; ++i) r.Step(wheel);
    TC_CHECK(pairs().back()->text == "Victim_100");
    wheel.wheel_delta = 1;
    for (int i = 0; i < 200; ++i) r.Step(wheel);
    career.TakeTags("Double", { 50u, 3u, TcTagKind::SpyBySpy });
    career.TakeTags("Caught", { 51u, 4u, TcTagKind::Spy });
    career.TakeTags("Somebody", { 52u, 5u });
    r.Idle();
    const auto first = pairs();
    TC_CHECK(first[0]->text == "Double" && first[0]->p1 == 2.0f && first[1]->text == "Caught" && first[1]->p1 == 1.0f && first[2]->text == "Somebody" && first[2]->p1 == 0.0f);
    TC_CHECK(r.Shows("SPIES: 2     SPY VERSUS SPY: 1"));
    if (CheckLayout(r, "dog tags with those of spies")) return 1;
    // The first takedown at Christmas has the first place, once and for all, and goes through the file as a line of its own
    TC_CHECK(!r.Shows("SILENT KNIFE") && career.FindSilentKnife(2026, true) && !career.FindSilentKnife(2027, false));
    sim::TcCareer again;
    again.Read(career.Text());
    TC_CHECK(again.HasSilentKnife().year == 2026 && again.HasSilentKnife().christmas && again.TagCount() == career.TagCount());
    r.Idle();
    TC_CHECK(r.Shows("SILENT KNIFE") && r.Shows("THE FIRST TAKEDOWN, CHRISTMAS 2026") && pairs()[0]->text == "Double");
    if (CheckLayout(r, "dog tags with the silent knife")) return 1;
    r.Click(180.0f, 610.0f);
    r.Idle();
    TC_CHECK(pairs().empty() && r.Shows("DEPLOY"));
    r.Go(AppScreen::PauseMenu);
    r.Idle();
    r.Click(280.0f, 294.0f);
    r.Idle();
    TC_CHECK(pairs().size() >= 14u);

    // The switch
    r.OpenOptions();
    x = y = 0.0f;
    TC_CHECK(r.Find("EARN THEM AS IN TC", x, y));
    const MenuAction act = r.Click(x, y);
    TC_CHECK(act.type == MenuActionType::ApplyOptions && act.options.earn_unlocks);

    // The game dresses up for Christmas
    TC_CHECK(r.Find("24-26 DEC", x, y) && r.Click(x, y).type == MenuActionType::None);
    TC_CHECK(HolidayOf(HolidaySpirit::Season, 2026, 12, 24).on && !HolidayOf(HolidaySpirit::Season, 2026, 12, 27).on && !HolidayOf(HolidaySpirit::Season, 2026, 11, 25).on);
    TC_CHECK(HolidayOf(HolidaySpirit::Always, 2027, 7, 4).on && !HolidayOf(HolidaySpirit::Always, 2027, 7, 4).christmas && !HolidayOf(HolidaySpirit::Off, 2026, 12, 25).on);

    // What this game adds to TC's rules: with the mouse, and with the arrow keys
    TC_CHECK(r.Find("AS IN TC: 15 SECONDS", x, y) && !r.Click(x, y).options.rules.quick_respawn);
    TC_CHECK(r.Find("NONE", x, y) && r.Click(x, y).options.rules.power_cuts == 0u);
    TC_CHECK(r.Find("2 MINUTES", x, y) && r.Click(x, y).options.rules.power_cuts == 120u);
    TC_CHECK(r.Find("ONLY BY HAND", x, y) && r.Click(x, y).options.rules.power_cuts == TcHouseRules::kForGood);
    TC_CHECK(r.Find("100 PEOPLE", x, y) && r.Click(x, y).type == MenuActionType::None);
    TC_CHECK(r.Find("70 POTATOES", x, y) && r.Click(x, y).options.rules.bots_iq == 70u);
    TC_CHECK(r.Find("130 TRYHARDS", x, y) && r.Click(x, y).options.rules.bots_iq == 130u);
    TC_CHECK(r.Find("THE BOT KEEPS IT", x, y) && !r.Click(x, y).options.rules.overrule_bots);
    TC_CHECK(r.Find("NEVER", x, y) && r.Click(x, y).options.rules.knife_check_one_in == 0u);
    TC_CHECK(r.Find("1 IN 10", x, y) && r.Click(x, y).options.rules.knife_check_one_in == 10u);
    TC_CHECK(r.Click(x, y).type == MenuActionType::None);
    for (const uint16_t next : {0u, 40u, 20u}) {
        for (int i = 0; i < 8; ++i) {                 // the seventh line; the mouse has let go of all of them
            UiMouseInput key = r.Mouse(-50.0f, -50.0f);
            key.step_y = i < 7 && next == 0u ? 1 : 0;
            key.step_x = i == 7 ? 1 : 0;
            const MenuAction now = r.Step(key);
            TC_CHECK(i < 7 || (now.type == MenuActionType::ApplyOptions && now.options.rules.knife_check_one_in == next));
        }
    }

    // The player's name: typed letter by letter, and what does not belong into one stays out
    r.Idle();
    x = y = 0.0f;
    TC_CHECK(r.Find(OptionsState{}.player_name.c_str(), x, y));
    r.Click(x, y);
    for (int i = 0; i < 20; ++i) {
        UiMouseInput back = r.Mouse(-50.0f, -50.0f);
        back.backspace = true;
        TC_CHECK(r.Step(back).type == MenuActionType::None && r.ctx.screen == AppScreen::Options);
    }
    for (const char c : std::string("Dog Tag_7&7-and-much-more")) r.Key(c);
    const MenuAction named = r.Key(0, true);
    TC_CHECK(named.type == MenuActionType::ApplyOptions && named.options.player_name == "DogTag_77-and-mu" && r.Shows("DogTag_77-and-mu"));
    r.Click(x, y);
    r.Key('x');
    r.Key(0, false, true); // [ESC] forgets it, and only then leaves the page
    TC_CHECK(r.ctx.screen == AppScreen::Options && r.Shows("DogTag_77-and-mu"));
    // The clan tag beside it: four letters or digits, and it may go again
    x = y = 0.0f;
    TC_CHECK(r.Find("NO CLAN", x, y));
    r.Click(x, y);
    for (const char c : std::string("a-_7[bcd")) r.Key(c);
    MenuAction clan = r.Key(0, true);
    TC_CHECK(clan.type == MenuActionType::ApplyOptions && clan.options.clan_tag == "a7bc" && clan.options.player_name == "DogTag_77-and-mu" && r.Shows("[a7bc]"));
    r.Click(x, y);
    for (int i = 0; i < 4; ++i) {
        UiMouseInput back = r.Mouse(-50.0f, -50.0f);
        back.backspace = true;
        r.Step(back);
    }
    clan = r.Key(0, true);
    TC_CHECK(clan.type == MenuActionType::ApplyOptions && clan.options.clan_tag.empty() && r.Shows("NO CLAN"));
    TC_CHECK(r.Find("DogTag_77-and-mu", x, y));

    // The match starts without the player; their career starts again only when they mean it
    x = y = 0.0f;
    TC_CHECK(r.Find("IT STARTS WITHOUT ME", x, y));
    TC_CHECK(!r.Click(x, y).options.match_waits);
    TC_CHECK(r.Find("START OVER AT THE LOWEST RANK", x, y));
    TC_CHECK(r.Click(x, y).type != MenuActionType::RestartCareer);
    r.Idle();
    TC_CHECK(r.Shows("SURE? CLICK ONCE MORE"));
    TC_CHECK(r.Click(x, y).type == MenuActionType::RestartCareer);
    r.Click(x, y);
    for (int i = 0; i < 10; ++i) r.Idle();
    TC_CHECK(r.Click(x, y).type != MenuActionType::RestartCareer);
    r.Key(0, false, true);
    r.Go(AppScreen::DeployScreen);
    r.Idle();
    TC_CHECK(!r.Shows("START WITHOUT ME"));
    r.frame.hud.tc.waits_for_you = true;
    r.Idle();
    x = y = 0.0f;
    TC_CHECK(r.Find("START WITHOUT ME", x, y) && r.Click(x, y).type == MenuActionType::StartWithoutMe);
    return 0;
}

inline int TcOtherScreens() {
    TcRig r;
    r.menu.OpenTcPage(2u);
    r.Idle();
    MenuAction a = r.Click(180.0f, 544.0f);
    TC_CHECK(a.type == MenuActionType::TcSquad && a.squad_op == 2u && a.squad_id == 3u);
    r.Click(300.0f, 147.0f);
    a = r.Click(180.0f, 544.0f);
    TC_CHECK(a.type == MenuActionType::TcSquad && a.squad_op == 1u && a.squad_id == 1u);
    r.Click(300.0f, 177.0f);                        // full
    TC_CHECK(r.Click(180.0f, 544.0f).type == MenuActionType::None);
    r.Click(300.0f, 237.0f);                        // locked
    TC_CHECK(r.Click(180.0f, 544.0f).type == MenuActionType::None);
    // Whoever leads the squad decides whether others may join, nobody else
    r.Click(300.0f, 207.0f);                        // the own one
    float px = 0.0f, py = 0.0f;
    const char* const closed = assets::TcUiText("ID_M_SQUAD_PRIVATE", "PRIVATE");
    r.Idle();
    TC_CHECK(r.Find(closed, px, py) && r.Click(px, py).type == MenuActionType::None);
    std::vector<TcSquadMate>& mates = r.frame.hud.tc.squad;
    for (TcSquadMate& q : mates) q.leader = q.is_you;
    a = r.Click(px, py);
    TC_CHECK(a.type == MenuActionType::TcSquad && a.squad_op == 4u && a.squad_id == 1u);
    for (TcSquadMate& q : mates) q.leader = false;
    a = r.Click(370.0f, 544.0f);
    TC_CHECK(a.type == MenuActionType::TcSquad && a.squad_op == 3u);
    TC_CHECK(r.Shows("ECHO 2"));                   // the 21st squad
    TC_CHECK(r.Click(560.0f, 544.0f).type == MenuActionType::None);         // it asks first
    r.Idle();
    TC_CHECK(r.Shows(assets::TcUiText("ID_M_POPUP_YES", "YES")) && r.Click(590.0f, 497.0f).type == MenuActionType::None);
    r.Click(560.0f, 544.0f);
    TC_CHECK(r.Click(428.0f, 497.0f).type == MenuActionType::SwitchTeam);

    // A click on one of the squad asks, and goes in next to them; not where nobody can
    const char* const question = assets::TcUiText("ID_M_CUSTOMIZATION_DEPLOY_DESC", "Do you want to deploy?");
    TcRig w;
    TcSpawnOption next;
    next.kind = TcSpawnKind::SquadMate;
    next.ref = 102;
    std::snprintf(next.reason, sizeof(next.reason), "IN COMBAT");
    w.frame.hud.tc.spawns = {next};
    w.Page("SQUAD");
    w.Click(900.0f, 248.0f);
    w.Idle();
    TC_CHECK(w.Shows("SQUADS") && !w.Shows(question));
    w.frame.hud.tc.spawns[0].available = true;
    w.Click(900.0f, 214.0f);                        // that is the player
    w.Idle();
    TC_CHECK(!w.Shows(question));
    w.Click(900.0f, 248.0f);
    w.Idle();
    TC_CHECK(w.Shows(question) && w.Click(590.0f, 497.0f).type == MenuActionType::None);
    w.Idle();
    TC_CHECK(w.Shows("SQUADS") && !w.Shows(question));
    w.Click(900.0f, 248.0f);
    w.frame.hud.tc.respawn_sec = 2.0f;
    TC_CHECK(w.Click(428.0f, 497.0f).type == MenuActionType::None && w.Idle().type == MenuActionType::None);
    w.frame.hud.tc.respawn_sec = 0.0f;
    a = w.Idle();
    TC_CHECK(a.type == MenuActionType::DeployPlayer && a.deploy_request.spawn_kind == 2u && a.deploy_request.spawn_ref == 102);

    // Game menu
    TcRig g;
    g.frame.hud.player_alive = true;
    g.Go(AppScreen::PauseMenu);
    g.Idle();
    TC_CHECK(g.Key(0, false, true).type == MenuActionType::ResumeGame);
    TC_CHECK(g.Click(200.0f, 118.0f).type == MenuActionType::ResumeGame);
    // It asks before the two that cannot be taken back; the page behind the question is deaf
    TC_CHECK(g.Click(200.0f, 426.0f).type == MenuActionType::None);
    g.Idle();
    TC_CHECK(g.Shows(assets::TcUiText("ID_M_POPUP_SUICIDE_HEADER", "COMMIT SUICIDE?")));
    TC_CHECK(g.Click(200.0f, 118.0f).type == MenuActionType::None);
    TC_CHECK(g.Click(590.0f, 497.0f).type == MenuActionType::None);
    g.Idle();
    TC_CHECK(!g.Shows(assets::TcUiText("ID_M_POPUP_SUICIDE_HEADER", "COMMIT SUICIDE?")));
    g.Click(200.0f, 426.0f);
    TC_CHECK(g.Click(428.0f, 497.0f).type == MenuActionType::TcSuicide);
    g.Click(200.0f, 470.0f);
    TC_CHECK(g.Key(0, false, true).type == MenuActionType::None);
    g.Click(200.0f, 470.0f);
    TC_CHECK(g.Key(0, true).type == MenuActionType::DisconnectToMainMenu);
    g.Click(200.0f, 426.0f);
    g.frame.hud.player_alive = false;               // shot while the question was up
    TC_CHECK(g.Key(0, true).type == MenuActionType::None);
    g.frame.hud.player_alive = true;
    g.Click(200.0f, 162.0f);
    g.Idle();
    TC_CHECK(g.Shows("Soldier0") && g.Shows("Soldier1"));
    TC_CHECK(g.Key(0, false, true).type == MenuActionType::None);
    g.Click(200.0f, 382.0f);
    TC_CHECK(g.menu.GetScreen() == AppScreen::Options);
    g.Idle();
    g.Page("VIDEO");
    float ox = 0.0f, oy = 0.0f;
    TC_CHECK(g.Find(assets::TcUiText("ID_M_OPTIONS_FULLSCREEN", "FULLSCREEN"), ox, oy));
    a = g.Click(ox, oy);
    TC_CHECK(a.type == MenuActionType::ApplyOptions && a.options.fullscreen);
    a = g.Key(0, false, true);
    TC_CHECK(a.type == MenuActionType::ApplyOptions && g.menu.GetScreen() == AppScreen::PauseMenu);

    // Volumes and speakers; a volume is heard while it is dragged
    g.Click(200.0f, 382.0f);
    g.Idle();
    TC_CHECK(g.Find(assets::TcUiText("ID_M_OPTIONS_FULLSCREEN", "FULLSCREEN"), ox, oy)); // on the page where one was last
    g.Page("AUDIO");
    TC_CHECK(g.Find(assets::TcUiText("ID_M_MUSIC", "MUSIC VOLUME"), ox, oy));
    a = g.Click(808.0f, oy);
    TC_CHECK(a.type == MenuActionType::ApplyOptions && std::fabs(a.options.music_volume - 0.5f) < 0.01f);
    g.Idle();
    TC_CHECK(g.Find(assets::TcUiText("ID_M_DIALOG", "DIALOG VOLUME"), ox, oy));
    a = g.Click(1056.0f, oy);
    TC_CHECK(a.type == MenuActionType::ApplyOptions && a.options.dialog_volume > 0.99f && std::fabs(a.options.music_volume - 0.5f) < 0.01f);
    g.Idle();
    TC_CHECK(g.Find(assets::TcUiText("ID_M_YOUR_SOUND_SYSTEM", "YOUR SPEAKER SYSTEM"), ox, oy));
    a = g.Click(810.0f, oy);
    TC_CHECK(a.type == MenuActionType::ApplyOptions && a.options.speakers == 3u);
    g.Click(570.0f, oy);
    a = g.Click(570.0f, oy);
    TC_CHECK(a.type == MenuActionType::ApplyOptions && a.options.speakers == 1u);
    TC_CHECK(g.Find(assets::TcUiText("ID_M_STEREOMODE", "ENHANCED STEREO MODE"), ox, oy));
    a = g.Click(690.0f, oy);
    TC_CHECK(a.type == MenuActionType::ApplyOptions && a.options.enhanced_stereo);
    TC_CHECK(g.Find("ELEVATOR MUSIC", ox, oy));
    a = g.Click(1050.0f, oy);
    TC_CHECK(a.type == MenuActionType::ApplyOptions && !a.options.elevator_music);

    // What the menus of TC let you hear: a page that opens, something under the mouse, something chosen
    TcRig u;
    TC_CHECK(u.Idle().ui_sound == 3u && u.Idle().ui_sound == 0u);
    TC_CHECK(u.Step(u.Mouse(180.0f, 650.0f)).ui_sound == 1u && u.Step(u.Mouse(181.0f, 650.0f)).ui_sound == 0u);
    float tx = 0.0f, ty = 0.0f;
    TC_CHECK(u.Find("SQUAD", tx, ty) && u.Step(u.Mouse(tx, ty)).ui_sound == 1u && u.Click(tx, ty).ui_sound == 2u);
    TC_CHECK(u.Idle().ui_sound == 3u && u.Click(20.0f, 20.0f).ui_sound == 0u);
    u.Go(AppScreen::Playing);
    TC_CHECK(u.Idle().ui_sound == 0u && u.Click(tx, ty).ui_sound == 0u);

    // Dead: Enter goes on, but not while a medic may still come
    TcRig d;
    d.Go(AppScreen::DeathCam);
    d.frame.hud.tc.life = TcLifeState::ManDown;
    d.Idle();
    d.Idle();
    TC_CHECK(d.Key(0, true).type == MenuActionType::None && d.dl.draw_ingame_hud && !d.dl.show_cursor);
    d.frame.hud.tc.life = TcLifeState::Dead;
    TC_CHECK(d.Key(0, true).type == MenuActionType::OpenDeployScreen);

    // The wheel of calls
    TC_CHECK(TcRosePick(0.0f, 0.0f, true) == 0 && TcRosePick(-180.0f, -75.0f, true) == 1 && TcRosePick(180.0f, -75.0f, true) == 6);
    TC_CHECK(TcRosePick(200.0f, 45.0f, true) == 10 && TcRosePick(5.0f, 90.0f, true) == kTcRoseOrder && TcRosePick(-900.0f, 20.0f, true) == 4);
    TC_CHECK(TcRosePick(5.0f, 90.0f, false) == -1); // only a leader gives orders

    // Which crosshair goes with what is in hand
    const auto cross = [](KitEquipSlot slot, KitGadgetId gadget) { return TcCrosshairOf(slot, PrimaryWeaponId::KitDefault, gadget); };
    TC_CHECK(cross(KitEquipSlot::Primary, KitGadgetId::MedkitBag) == TcCrosshair::Arms && cross(KitEquipSlot::Knife, KitGadgetId::MedkitBag) == TcCrosshair::Dot &&
              cross(KitEquipSlot::Grenade, KitGadgetId::MedkitBag) == TcCrosshair::Dot && cross(KitEquipSlot::Gadget1, KitGadgetId::MedkitBag) == TcCrosshair::Dot);
    TC_CHECK(cross(KitEquipSlot::Gadget1, KitGadgetId::M320Smoke) == TcCrosshair::Ladder && cross(KitEquipSlot::Gadget1, KitGadgetId::M26Slug) == TcCrosshair::Circle &&
              cross(KitEquipSlot::Gadget1, KitGadgetId::Crossbow) == TcCrosshair::Arms && cross(KitEquipSlot::Gadget1, KitGadgetId::Javelin) == TcCrosshair::None);

    // Other maps keep their screens
    TcRig o;
    o.frame.hud.tc.active = false;
    o.Idle();
    TC_CHECK(!o.menu.ShowsTcScreens() && o.dl.tc.empty() && !o.dl.commands.empty());
    return 0;
}

// Four sides on every screen that has two in other modes, and the own one chosen on the deploy screen.
inline int TcFourSquads() {
    struct Size { uint32_t w, h; };
    const auto all_named = [](const TcRig& r) { return r.Shows("ALPHA") && r.Shows("BRAVO") && r.Shows("CHARLIE") && r.Shows("DELTA"); };
    for (const Size z : {Size{1280u, 720u}, Size{1920u, 1080u}, Size{3440u, 1440u}, Size{1024u, 768u}}) {
        for (const int people : {4, 16}) {
            TcRig r;
            r.Size(z.w, z.h);
            r.FourSides(3u, people);
            r.Idle();
            if (CheckLayout(r, "deploy with four squads")) return 1;
            TC_CHECK(all_named(r) && r.Shows("34"));
            r.menu.OpenTcPage(2u);
            r.Idle();
            if (CheckLayout(r, "squad page with four squads")) return 1;
            r.Go(AppScreen::Playing);
            r.frame.hud.player_alive = true;
            r.frame.hud.show_scoreboard = true;
            r.Idle();
            if (CheckLayout(r, "score board with four squads")) return 1;
            TC_CHECK(all_named(r) && r.Shows("Soldier0") && r.Shows("Soldier1") && r.Shows("Soldier2") && r.Shows("Soldier3") && !r.Shows("WINNER"));
        }
    }
    TcRig r;
    r.FourSides(3u, 4);
    r.Idle();
    for (const auto& [name, side] : {std::pair<const char*, uint8_t>{"BRAVO", uint8_t{2u}}, {"DELTA", uint8_t{4u}}, {"ALPHA", uint8_t{1u}}}) {
        float x = 0.0f, y = 0.0f;
        TC_CHECK(r.Find(name, x, y));
        r.Click(x, y);
        r.Idle();
        TC_CHECK(r.menu.GetDeploySelection().team == side && r.frame.hud.tc.side == side && r.frame.hud.player_team == UniformOf(side));
        const MenuAction a = r.Key(' ');
        TC_CHECK(a.type == MenuActionType::DeployPlayer && a.deploy_request.team == side);
        r.Go(AppScreen::DeployScreen);
        r.Idle();
    }
    return 0;
}

// Gun Master: the list of weapons stands where the kits are in other modes, and the board says how far everybody has got.
inline int TcGunMasterScreens() {
    struct Size { uint32_t w, h; };
    for (const Size z : {Size{1280u, 720u}, Size{1920u, 1080u}, Size{3440u, 1440u}, Size{1024u, 768u}}) {
        TcRig r;
        r.Size(z.w, z.h);
        TcMatchHud& m = r.frame.hud.tc;
        m.mode = static_cast<uint8_t>(GameMode::GunMaster);
        for (uint8_t k = 1u; k <= 15u; ++k) m.gun.list.push_back({k < 4u ? uint8_t{1u} : uint8_t{0u}, k});
        m.gun.list.push_back({2u, static_cast<uint8_t>(KitGadgetId::M320Lvg)});
        m.gun.list.push_back({3u, 0u});
        m.gun.level = 4u;
        m.gun.kills = 1u;
        m.gun.needed = 2u;
        m.gun.best = 6u;
        m.gun.ours.assign(m.gun.list.size(), 12u);
        m.gun.theirs.assign(m.gun.list.size(), 11u);
        for (size_t i = 0u; i < m.score_rows.size(); ++i) m.score_rows[i].level = static_cast<uint8_t>(1u + i % 3u);
        r.Idle();
        if (CheckLayout(r, "deploy in Gun Master")) return 1;
        TC_CHECK(r.Shows("LEVEL 5 / 17") && r.Shows("1 / 2") && !r.Shows("DEPLOY AS") && !r.Shows("CUSTOMIZE") && !r.Shows("Soldier0"));
        for (const float x : {110.0f, 640.0f, 1170.0f}) { // what is under the mouse, and who is at it
            r.Step(r.Mouse(x, 590.0f));
            if (CheckLayout(r, "a weapon of Gun Master")) return 1;
            TC_CHECK(r.Shows("Soldier0") == (x < 200.0f));
        }
        for (const char* page : {"SQUADS", "DOG TAGS TAKEN", "DEPLOY POINTS"}) {
            r.Key('e');
            r.Idle();
            TC_CHECK(r.Shows(page));
        }
        r.Go(AppScreen::Playing);
        r.frame.hud.player_alive = true;
        r.frame.hud.show_scoreboard = true;
        r.Idle();
        if (CheckLayout(r, "score board of Gun Master")) return 1;
        TC_CHECK(r.Shows("LEVEL") && !r.Shows("PING"));
    }
    return 0;
}

inline int TcScreens() {
    TcMenu::DrawWithoutAssets(true);
    const int failed = TcLayouts() || TcDeploying() || TcFourSquads() || TcGunMasterScreens() || TcKits() || TcCareerScreens() || TcOtherScreens();
    TcMenu::DrawWithoutAssets(false);
    if (!failed) std::printf("[test_ui] TC screens: layouts at 6 window sizes, deploy, kits, squads, game menu OK\n");
    return failed;
}

} // namespace turncoat::ui::test

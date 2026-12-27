#pragma once
// TC's option pages with the mouse and with the keys: values, the page of the keys, and RESET.

#include "test_tc_screens.h"
#include "tc_menu_pen.h"
#include "../config/player_options_ini.h"

namespace turncoat::ui::test {

inline constexpr input::KeyCode kTabKey = 0x09u, kEnterKey = 0x0Du;

struct OptionRig : TcRig {
    explicit OptionRig(const char* page) {
        OpenOptions();
        Page(page);
    }
    static size_t RowOf(const char* ini) {
        const auto table = input::KeyTable();
        for (size_t k = 0u; k < table.size(); ++k) if (std::string_view(table[k].ini) == ini) return k;
        return 0u;
    }
    static std::string NameOf(const char* ini) {
        const input::KeyRow& r = input::KeyTable()[RowOf(ini)];
        return UpperText(assets::TcUiText(r.id, r.text));
    }
    input::KeyCode Key1(const char* ini) const { return menu.GetOptions().keys.Key(RowOf(ini), 0u); }
    input::KeyCode Key2(const char* ini) const { return menu.GetOptions().keys.Key(RowOf(ini), 1u); }
    MenuAction ClickCell(const char* ini, bool second) {
        float x = 0.0f, y = 0.0f;
        Idle();
        return Find(NameOf(ini).c_str(), x, y) ? Click(second ? 1000.0f : 700.0f, y) : MenuAction{};
    }
    MenuAction Hit(input::KeyCode key) {
        UiMouseInput in = Mouse(-50.0f, -50.0f);
        in.key = key;
        in.escape = key == input::kKeyEscape;         // main.cpp sends both
        in.tab = key == kTabKey ? 1 : 0;
        in.enter = key == kEnterKey;
        in.typed_char = key >= 'A' && key <= 'Z' ? static_cast<char>(key + 32) : '\0';
        return Step(in);
    }
    MenuAction Arrow(int x, int y) {
        UiMouseInput in = Mouse(-50.0f, -50.0f);
        in.step_x = x;
        in.step_y = y;
        return Step(in);
    }
    bool ShowsPart(const char* text) const {
        for (const TcUiCmd& c : dl.tc) if (c.type == TcUiCmdType::Text && c.text.find(text) != std::string::npos) return true;
        return false;
    }
};

inline int OptionPages() {
    using namespace input;
    const auto usual = [](const char* ini, size_t c) { return KeyTable()[OptionRig::RowOf(ini)].keys[c]; };
    {
        OptionRig g(assets::TcUiText("ID_M_VIDEO", "VIDEO"));
        float x = 0.0f, y = 0.0f;
        // The size of the picture waits until the player has settled on one
        TC_CHECK(g.Find("RESOLUTION", x, y));
        TC_CHECK(g.Click(500.0f, y).type == MenuActionType::None);
        MenuAction a = g.Click(500.0f, y);
        TC_CHECK(a.type == MenuActionType::None && g.menu.GetOptions().picture.width == 1600u);
        g.Idle();
        a = g.Idle();
        TC_CHECK(a.type == MenuActionType::ApplyOptions && a.options.picture.height == 900u && g.Idle().type == MenuActionType::None);
        // One line sets the others, and one of those makes it CUSTOM
        TC_CHECK(g.Find("ALL OF THEM", x, y) && !g.Shows(assets::TcUiText("ID_M_OPTIONS_CUSTOM", "CUSTOM")));
        a = g.Click(1100.0f, y);
        TC_CHECK(a.type == MenuActionType::ApplyOptions && a.options.picture.shadows == Quality::Low && a.options.picture.meshes == Quality::Low && !a.options.picture.ambient_occlusion);
        TC_CHECK(g.Find(assets::TcUiText("ID_M_OPTIONS_SHADOW_QUALITY", "SHADOW QUALITY"), x, y));
        a = g.Click(900.0f, y);
        TC_CHECK(a.type == MenuActionType::ApplyOptions && !a.options.shadows_enabled);
        g.Idle();
        TC_CHECK(g.Shows(assets::TcUiText("ID_M_OPTIONS_CUSTOM", "CUSTOM")));
        // The view goes in whole degrees and keeps to TC's range
        TC_CHECK(g.Find(assets::TcUiText("ID_M_OPTIONS_FIELD_OF_VIEW", "FIELD OF VIEW"), x, y));
        TC_CHECK(g.Click(551.0f, y).type == MenuActionType::None);        // held
        a = g.Idle();
        TC_CHECK(a.type == MenuActionType::ApplyOptions && a.options.picture.field_of_view == 90u);
        g.Click(343.0f, y);
        a = g.Idle();
        TC_CHECK(a.options.picture.field_of_view == 60u);
        // How softly the others of a joined match move
        TC_CHECK(g.Find(assets::TcUiText("ID_M_FREQUENCY_FACTOR", "NETWORK SMOOTHING FACTOR"), x, y) && a.options.picture.net_smoothing == 1.0f);
        g.Click(1000.0f, y);
        a = g.Idle();
        TC_CHECK(a.type == MenuActionType::ApplyOptions && std::fabs(a.options.picture.net_smoothing - 0.5f) < 0.01f);
        TC_CHECK(CheckLayout(g, "video") == 0);
        // What is written is what is read
        OptionsState again;
        const std::string ini = PlayerOptionsToIni(a.options);
        for (size_t at = 0u; at < ini.size();) {
            const size_t end = ini.find('\n', at), is = ini.find('=', at);
            TC_CHECK(PlayerOptionFromIni(again, std::string_view(ini).substr(at, is - at), std::string_view(ini).substr(is + 1u, end - is - 1u)));
            at = end + 1u;
        }
        TC_CHECK(again.picture == a.options.picture && again.handling == a.options.handling && !PlayerOptionFromIni(again, "speakers", "1"));
        TC_CHECK(PlayerOptionFromIni(again, "field_of_view", "500") && again.picture.field_of_view == 90u);
        TC_CHECK(PlayerOptionFromIni(again, "field_of_view", "wide") && again.picture.field_of_view == 90u);
        // RESET asks once
        TC_CHECK(g.Click(380.0f, 608.0f).type == MenuActionType::None);
        a = g.Click(380.0f, 608.0f);
        TC_CHECK(a.type == MenuActionType::ApplyOptions && a.options.picture == PictureOptions{} && a.options.shadows_enabled);
    }
    {
        OptionRig g(assets::TcUiText("ID_M_OPTIONS_KEY_BINDINGS", "KEY BINDINGS"));
        TC_CHECK(CheckLayout(g, "keys") == 0 && !g.menu.ListensForKey());
        // [Esc] leaves the key as it was, and the page stays
        g.ClickCell("crouch", false);
        TC_CHECK(g.menu.ListensForKey());
        g.Idle();
        TC_CHECK(g.ShowsPart("ESC LEAVES") || g.ShowsPart("ESC leaves"));
        TC_CHECK(g.Hit(kKeyEscape).type == MenuActionType::None && !g.menu.ListensForKey() && g.menu.GetScreen() == AppScreen::Options);
        TC_CHECK(g.Key1("crouch") == usual("crouch", 0u));
        // The connection to the server breaks while the page waits: the other screens go on, and nothing waits when it is opened again
        g.ClickCell("crouch", false);
        TC_CHECK(g.menu.ListensForKey());
        g.ctx.screen = AppScreen::ServerBrowser;
        g.Idle();
        TC_CHECK(!g.menu.ListensForKey() && g.menu.GetScreen() == AppScreen::ServerBrowser);
        g.ctx.screen = AppScreen::Options;
        g.Idle();
        TC_CHECK(!g.menu.ListensForKey());
        g.Page(assets::TcUiText("ID_M_OPTIONS_KEY_BINDINGS", "KEY BINDINGS"));
        TC_CHECK(g.Key1("crouch") == usual("crouch", 0u));
        // A free key, a mouse button and the wheel
        g.ClickCell("crouch", false);
        MenuAction a = g.Hit('I');
        TC_CHECK(a.type == MenuActionType::ApplyOptions && a.options.keys.Key(OptionRig::RowOf("crouch"), 0u) == 'I' && g.Key2("crouch") == usual("crouch", 1u));
        g.ClickCell("crouch", true);
        a = g.Hit(kWheelUp);
        TC_CHECK(g.menu.ListensForKey() == false);
        g.Idle();
        // The keys that move in a menu can be chosen as well, and [Delete] leaves none
        g.ClickCell("crouch", true);
        if (g.menu.ListensForKey()) g.Hit(kKeyDelete);
        TC_CHECK(g.Key2("crouch") == kNoKey || g.ShowsPart("IS TAKEN BY"));
        g.Hit(kKeyEscape);
        TC_CHECK(g.menu.GetScreen() == AppScreen::Options);
    }
    {
        // A key that something else has: leave it, take it, swap
        OptionRig g(assets::TcUiText("ID_M_OPTIONS_KEY_BINDINGS", "KEY BINDINGS"));
        g.ClickCell("prone", false);
        MenuAction a = g.Hit('R');
        TC_CHECK(a.type == MenuActionType::None && !g.menu.ListensForKey());
        g.Idle();
        TC_CHECK(g.ShowsPart(("R IS TAKEN BY " + OptionRig::NameOf("reload")).c_str()) && g.Shows("TAKE IT") && g.Shows("SWAP") && g.Shows("LEAVE IT"));
        TC_CHECK(CheckLayout(g, "taken key") == 0);
        g.Hit(kKeyEscape);
        TC_CHECK(g.Key1("prone") == usual("prone", 0u) && g.Key1("reload") == 'R' && g.menu.GetScreen() == AppScreen::Options);
        g.ClickCell("prone", false);
        g.Hit('R');
        g.Arrow(1, 0);
        a = g.Hit(kEnterKey);
        TC_CHECK(a.type == MenuActionType::ApplyOptions && g.Key1("prone") == 'R' && g.Key1("reload") == usual("prone", 0u));
        g.ClickCell("prone", false);
        g.Hit('E');
        g.Idle();
        float x = 0.0f, y = 0.0f;
        TC_CHECK(g.Find("TAKE IT", x, y));
        a = g.Click(x, y);
        TC_CHECK(a.type == MenuActionType::ApplyOptions && g.Key1("prone") == 'E' && g.Key1("interact") == kNoKey);
        // [Tab] is a key like any other here and opens no other page
        g.ClickCell("prone", true);
        g.Hit(kTabKey);
        g.Idle();
        TC_CHECK(g.ShowsPart("IS TAKEN BY"));
        g.Hit(kKeyEscape);
        TC_CHECK(g.Click(380.0f, 608.0f).type == MenuActionType::None);
        a = g.Click(380.0f, 608.0f);
        TC_CHECK(a.type == MenuActionType::ApplyOptions && a.options.keys == KeyBindings{});
    }
    {
        // Without the mouse: down from the tabs to the groups, their lines, and [Enter] on a cell
        OptionRig g(assets::TcUiText("ID_M_OPTIONS_KEY_BINDINGS", "KEY BINDINGS"));
        g.Arrow(0, 1);
        g.Arrow(0, 1);
        g.Arrow(1, 0);
        g.Hit(kEnterKey);
        TC_CHECK(g.menu.ListensForKey());
        MenuAction a = g.Hit('I');
        TC_CHECK(a.type == MenuActionType::ApplyOptions && g.Key2("forward") == 'I');
        for (int k = 0; k < 40; ++k) g.Arrow(0, 1);         // down to RESET, through all lines
        g.Idle();
        TC_CHECK(g.Shows(OptionRig::NameOf("zoom_minimap").c_str()) || g.Shows(OptionRig::NameOf("item_8").c_str()));
        g.Hit(kEnterKey);
        a = g.Hit(kEnterKey);
        TC_CHECK(a.type == MenuActionType::ApplyOptions && a.options.keys == KeyBindings{});
        for (int k = 0; k < 41; ++k) g.Arrow(0, -1);        // and up to the tabs, where left and right go to other pages
        g.Arrow(-1, 0);
        g.Idle();
        TC_CHECK(g.Shows(assets::TcUiText("ID_M_MOUSE_SENSITIVITY", "MOUSE SENSITIVITY")));
    }
    // Every page and group at every size; a map of TC2 has the same pages
    for (const bool tc : {true, false}) {
        for (const auto& [w, h] : {std::pair<uint32_t, uint32_t>{1280u, 720u}, {1920u, 1080u}, {2560u, 1440u}, {3440u, 1440u}, {1024u, 768u}}) {
            OptionRig g(assets::TcUiText("ID_M_VIDEO", "VIDEO"));
            g.frame.hud.tc.active = tc;
            g.Size(w, h);
            for (int page = 0; page < 5; ++page) {
                g.Idle();
                TC_CHECK(g.menu.ShowsTcScreens() && CheckLayout(g, "option page") == 0);
                g.Key('e');
            }
            g.Page(assets::TcUiText("ID_M_OPTIONS_KEY_BINDINGS", "KEY BINDINGS"));
            g.Arrow(0, 1);
            for (int group = 0; group < 6; ++group) {
                g.Arrow(1, 0);
                g.Idle();
                TC_CHECK(CheckLayout(g, "key group") == 0);
            }
        }
    }
    std::printf("[test_ui] TC option pages: values, keys, clash, reset OK\n");
    return 0;
}

inline int TcOptionPages() {
    TcMenu::DrawWithoutAssets(true);
    const int failed = OptionPages();
    TcMenu::DrawWithoutAssets(false);
    return failed;
}

} // namespace turncoat::ui::test

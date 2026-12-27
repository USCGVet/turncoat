#pragma once

// The menu before a match the way TC has it: a line of tabs and a page below each, the same on the maps of every game. MenuSystem
// shows it as soon as TC's pictures can be read, without them its own older pages. Laid out in the units of tc_menu_pen.h.
//
// PLAY        which map, how and with how many
// SERVERS     who plays in the local network
// MY SOLDIER  what the four classes carry and wear, the dog tags, the awards, tc_assignments.h; nobody has to be in a match for that
// BATTLELOG   tc_battlelog.h
// AI PLAYERS  tc_ai_page.h
// OPTIONS     the page of the game menu

#include "tc_ai_page.h"
#include "tc_assignments.h"
#include "tc_battlelog.h"
#include "tc_menu.h"
#include "tc_menu_rules.h"

#include <string>
#include <vector>

namespace turncoat::ui {

class TcFront {
public:
    enum class Tab : uint8_t { Play, Servers, Soldier, Battlelog, Ai, Options, Quit, Count };

    // Everything it changes
    struct Choices {
        AppScreen& screen;
        MatchConfig& match;
        MatchConfig& loading;       // what the loading screen tells about: the match, or that of the server. No map = unknown
        DeployRequest& deploy;
        OptionsState& options;
        std::string& address;       // of a server, as it is typed
    };

    static bool Handles(AppScreen screen, AppScreen options_return);
    MenuAction Build(const MenuContext& ctx, const UiMouseInput& mouse, UiDrawList& dl, TcMenu& pages, const Choices& c);

    Tab tab() const { return tab_; }

private:
    void GoTo(Tab tab, const Choices& c);
    MenuAction Play(TcPen& p, const Choices& c);
    void Choose(MatchConfig& m, const MapCatalogEntry& map);
    void Maps(TcPen& p, const std::vector<const MapCatalogEntry*>& maps, int chosen, MatchConfig& match);
    MenuAction Match(TcPen& p, const Choices& c, int step);
    MenuAction QuickStarts(TcPen& p, const Choices& c);
    MenuAction Rules(TcPen& p, const Choices& c, const ServerListing* server);
    MenuAction Servers(TcPen& p, const Choices& c);
    MenuAction ServerList(TcPen& p, const std::vector<const ServerListing*>& servers, const Choices& c);
    MenuAction Join(const ServerListing* server, const Choices& c);
    void Address(TcPen& p, const Choices& c);
    MenuAction Soldier(TcPen& p, TcMenu& pages, const Choices& c);
    void Awards(TcPen& p);
    MenuAction Quit(TcPen& p, const Choices& c);

    Tab tab_ = Tab::Play;
    AppScreen shown_ = AppScreen::Loading;            // the screen it left behind; another one means somebody else chose it
    float last_time_ = -10.0f;
    std::string read_;                                // what went wrong is told until another tab is opened

    std::string filter_;                              // the maps of one game only, "" = all
    float scroll_ = 0.0f;
    bool find_chosen_ = true;                         // scroll to the chosen map
    GameMode own_mode_ = GameMode::Conquest;          // what the player chose
    GameMode given_mode_ = GameMode::Conquest;        // what a map without that mode was given instead
    std::string given_map_;
    int row_ = -1;                                    // line of the match the arrow keys are on, -1 = they walk over the maps
    TcRulePage rules_;                               // of the match, and of the chosen server
    bool show_rules_ = false;

    std::string server_;                              // "ip:port" of the chosen one, the list comes in another order every time
    bool typing_ = false;                             // the address
    int sort_ = 5;                                    // column of the list
    bool sort_down_ = false;
    float server_scroll_ = 0.0f;
    float asked_ = -10.0f;                            // when the servers were called last
    float click_time_ = -10.0f;

    int soldier_page_ = 0;
    uint8_t side_ = 1u;                               // whose soldier is dressed
    float award_scroll_ = 0.0f;
    TcAssignments assignments_;

    TcBattlelog battlelog_;
    TcAiPage ai_;
};

} // namespace turncoat::ui

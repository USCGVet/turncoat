#pragma once

// Turncoat's screens on TC maps: deploy, customize, squad, scoreboard, end of the round,
// game menu and options. Laid out in the units of TC's own 1280x720 menus and written as
// drawing commands into UiDrawList::tc; other maps keep the screens they always had. The menu before a match (tc_front.h)
// shows some of the pages too, there on every map.
//
// tc_menu.cpp      frame, deploy, squad, scoreboard, game menu, options
// tc_menu_round.cpp the pages after a round
// tc_menu_kit.cpp  what a class carries: item lists, the picker, weapon data, customize screen
// tc_menu_tags.cpp the dog tags the player has taken

#include "../core/tc_ui_names.h"
#include "../core/engine_interfaces.h"
#include "../core/game_state.h"
#include "../core/types.h"
#include "tc_ai_page.h"
#include "tc_menu_rules.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace turncoat {
struct TcUnlockWay;
namespace sim { class TcCareer; }
}

namespace turncoat::ui {

struct TcPen;
struct TcRoundShow;

enum class TcPage : uint8_t { Deploy = 0, Customize = 1, Squad = 2, DogTags = 3 };
enum class TcSlot : uint8_t { Primary = 0, Optic, Slot2, Slot3, GunCamo, Sidearm, Gadget1, Gadget2, Bolt, Knife, Spec, Camo, Count };

struct TcItem {
    int value = 0;
    TcUiName ui{};
    const char* group = "";
};

// Everything the class may put into a slot, in the order the screen shows it.
std::vector<TcItem> TcItemsFor(TcSlot slot, TcSoldierClass cls, uint8_t team, const PlayerLoadoutConfig& loadout);
// The value in use, with the side's default filled in.
int TcItemInUse(TcSlot slot, TcSoldierClass cls, uint8_t team, const PlayerLoadoutConfig& loadout);
void TcEquip(TcSlot slot, int value, TcSoldierClass cls, uint8_t team, PlayerLoadoutConfig& loadout);
const char* TcSlotName(TcSlot slot, TcSoldierClass cls, uint8_t team, const PlayerLoadoutConfig& loadout);
// The place of the bolts is only there with a crossbow among the gadgets.
bool TcSlotShown(TcSlot slot, TcSoldierClass cls, uint8_t team, const PlayerLoadoutConfig& loadout);

// The career of whoever sits at the screen, for everything below: their dog tags, and what they have not earned yet if they want to
// earn it (TcCareer::Earning). Their choices are kept, but show and count only as far as they are allowed. nullptr = nobody's.
void TcUseCareer(const sim::TcCareer* career);
const sim::TcCareer* TcCareerInUse();
// What an item still has to be earned with, nullptr = it is free. gun: whose attachment it is.
const TcUnlockWay* TcLockOn(TcSlot slot, int value, PrimaryWeaponId gun, uint8_t team);

// What TC's pages say of a gun as it comes, and its fire modes (as TcHandlingSpec::fire_modes) as pictures from x on.
struct TcGunFacts { const char* caliber = ""; int rpm = 0; int range_m = 0; uint8_t modes = 1u; };
TcGunFacts TcFactsOf(PrimaryWeaponId gun);
void TcFireModes(TcPen& p, uint8_t modes, float x, float y);

// The request as the simulation wants it on a TC map: the class's TC choice stands in for the
// kit's own, a medic goes in as assault.
DeployRequest TcDeployRequest(const DeployRequest& request);

// Fills spawn points from the flags when the simulation gave none, and shows the side the player
// picked. Call before the menu and the renderer see the frame.
void PrepareTcFrame(RenderFrameData& frame, const DeployRequest& deploy);

// GIVE ORDER on the wheel of calls: attack or defend, by whose flag the player looks at.
SquadOrderType TcOrderAtAim(const RenderFrameData& frame);

// The page KEY BINDINGS waits for a key of a line of input::KeyTable(), or for what to do with one that something else has
struct TcKeyWait {
    int row = -1, column = 0;
    input::KeyCode key = input::kNoKey;               // the one that is taken
    int answer = 0;                                   // the arrow keys are on
    bool Waits() const { return row >= 0; }
    bool Listens() const { return row >= 0 && key == input::kNoKey; }
};

class TcMenu {
public:
    // A TC map whose user interface could be read. Tests may do without the pictures.
    static bool Handles(const MenuContext& ctx, AppScreen screen);
    static void DrawWithoutAssets(bool on);
    static void KeepPlainPages(bool on);              // tests of the pages that are shown when TC's pictures cannot be read
    static bool HasPictures();

    MenuAction Build(const MenuContext& ctx, const UiMouseInput& mouse, UiDrawList& dl, DeployRequest& deploy,
                     OptionsState& options, AppScreen& screen, AppScreen& options_return);
    void OpenPage(TcPage page) { page_ = next_page_ = page; picker_ = TcSlot::Count; }
    TcPage page() const { return page_; }
    // The soldier to look at; a flag as -2 and below, -1 = neither
    int32_t WatchedMate() const { return spawn_kind_ == TcSpawnKind::SquadMate || spawn_kind_ == TcSpawnKind::Spy ? spawn_ref_ : spawn_kind_ == TcSpawnKind::Flag ? -2 - spawn_ref_ : -1; }
    // A page below the tabs of the menu before a match: without a title and a way back of its own. Its first line lies where the
    // pen has y = 97.
    MenuAction ShowInFront(TcPen& p, TcPage page, DeployRequest& deploy);
    MenuAction OptionsInFront(TcPen& p, OptionsState& options);
    static void ResetClass(DeployRequest& deploy);
    bool Typing() const { return naming_ || key_wait_.Waits() || ai_.Typing(); }
    void StopTyping() { naming_ = false; key_wait_ = {}; ai_.Leave(); }      // another screen has come in front, whoever has opened it
    bool ListensForKey() const { return key_wait_.Listens(); }  // whatever is pressed next is meant for the page KEY BINDINGS
    // The sound that belongs to this picture of a page: MenuAction::ui_sound
    uint8_t SoundOf(const TcPen& p, int page, bool chosen, bool stepped = false);
    bool WantsSpy() const { return spawn_kind_ == TcSpawnKind::Spy || spawn_kind_ == TcSpawnKind::SpyBeacon; }

private:
    MenuAction Show(TcPen& p, DeployRequest& deploy, OptionsState& options, AppScreen& screen, AppScreen& options_return);
    void Backdrop(TcPen& p, float shade);
    void Title(TcPen& p, const std::string& path, const std::string& name);
    void PageTabs(TcPen& p);
    void TicketBoxes(TcPen& p, float x, float y, float w, float h);
    void SquadBoxes(TcPen& p, float x, float y, float w, float h, DeployRequest* choose);
    float FourTables(TcPen& p, float top, float high, float gap, int most_rows, int first = -1);

    MenuAction Deploy(TcPen& p, DeployRequest& deploy, AppScreen& screen);
    void SpawnList(TcPen& p, DeployRequest& deploy, bool live);
    bool ChooseSpawn(const TcPen& p);      // false when there is nowhere to go
    void ClassBar(TcPen& p, DeployRequest& deploy, bool live);
    MenuAction Squad(TcPen& p, DeployRequest& deploy, AppScreen& screen);
    MenuAction Pause(TcPen& p, DeployRequest& deploy, OptionsState& options, AppScreen& screen, AppScreen& options_return);
    bool Asked(TcPen& p, const char* title, const char* question, const char* yes, const char* no);  // the pop-up; true once it is answered with yes
    void Scoreboard(TcPen& p, bool over_game);
    void TeamTable(TcPen& p, float x, float y, float w, float h, uint8_t team, int rows, float row_h, int first = 0);  // first: rows left out at the top

    // tc_menu_options.cpp
    MenuAction OwnRules(TcPen& p, OptionsState& options);

    // tc_menu_settings.cpp. about: what the line the player is on is for
    MenuAction Options(TcPen& p, OptionsState& options, AppScreen& screen, AppScreen options_return);
    void Video(TcPen& p, OptionsState& options, std::string& about);
    void Sound(TcPen& p, OptionsState& options, std::string& about);
    void Controls(TcPen& p, OptionsState& options, std::string& about);
    void ResetPage(OptionsState& options) const;

    // tc_menu_keys.cpp
    void KeyLines(TcPen& p, input::KeyBindings& keys, std::string& about);
    void KeyQuestion(TcPen& p, input::KeyBindings& keys, float y);

    // tc_menu_kit.cpp
    MenuAction Customize(TcPen& p, DeployRequest& deploy);
    int ItemGrid(TcPen& p, float x, float y, float w, float h, int columns, float tile_h, TcSlot slot, DeployRequest& deploy, bool live);
    void ItemTile(TcPen& p, float x, float y, float w, float h, const TcUiName& ui, TcSlot slot, bool selected, bool hot, bool named, const std::string& locked = {});
    void Intel(TcPen& p, float x, float y, float w, float h, TcSlot slot, int value, const DeployRequest& deploy);

    // tc_menu_tags.cpp
    void DogTags(TcPen& p);

    // tc_menu_round.cpp
    MenuAction RoundEnd(TcPen& p);
    MenuAction RoundTabs(TcPen& p);
    void RoundBoard(TcPen& p, float alpha);

    TcPage page_ = TcPage::Deploy;
    bool in_front_ = false;                           // shown by the menu before a match
    AppScreen last_screen_ = AppScreen::MainMenu;
    TcPage next_page_ = TcPage::Deploy;             // page a new screen opens on
    float opened_ = 0.0f;                             // time the screen came up

    TcSpawnKind spawn_kind_ = TcSpawnKind::Base;
    int32_t spawn_ref_ = -1;
    int spawn_option_ = -1;                           // index in this frame's list
    bool auto_deploy_ = false;
    float last_click_ = -10.0f;
    int last_click_option_ = -1;

    TcSlot picker_ = TcSlot::Count;                 // slot whose list is open above the class bar
    TcSlot custom_slot_ = TcSlot::Primary;
    TcSlot grid_slot_ = TcSlot::Count;              // the grid starts at its top when the slot changes
    float scroll_ = 0.0f;
    float shelf_scroll_ = 0.0f;                       // dog tags
    int hover_value_ = -1;

    uint8_t squad_shown_ = 0u;
    float squad_scroll_ = 0.0f;
    bool end_board_ = false;                          // game menu: scoreboard on top
    bool show_rules_ = false;                         // or what the server is set to
    MenuActionType asks_ = MenuActionType::None;      // or the question whether this is really wanted
    int32_t ask_by_ = -1;                             // and next to whom, for DeployPlayer
    TcRulePage rules_;
    bool show_ai_ = false;                            // or the AI players
    TcAiPage ai_;
    float end_countdown_ = 0.0f;                      // to the next round
    std::shared_ptr<TcRoundShow> round_;             // where the pages after the round are
    int drag_option_ = -1;                            // slider held in the options
    bool option_held_ = false;                        // one was held in the last picture
    int options_page_ = 0;                            // 0 what this game adds, then TC's own
    int option_row_ = -1, option_rows_ = 0;           // the line the arrow keys are on
    float settle_until_ = -1.0f;                      // the player is still choosing a size of the picture
    TcKeyWait key_wait_;                             // key bindings: what the player has been asked for
    int key_group_ = 0, key_first_ = 0, key_column_ = 0; // ... the tab, its first line shown, and the column of the arrow keys
    bool naming_ = false;                             // options: the player is typing a name ...
    bool naming_clan_ = false;                        // ... that of their clan ...
    std::string name_;                                // ... this far
    float sure_until_ = -1.0f;                        // options: the next click starts the career anew

    int heard_page_ = -1;                             // for the sounds of the menu: the page and the thing under the mouse
    float heard_[4]{};
    float heard_x_ = 0.0f, heard_y_ = 0.0f;
};

} // namespace turncoat::ui

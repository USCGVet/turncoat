// TC's option pages VIDEO, AUDIO and CONTROLS, as far as this game has something for their lines, and what is around all of them.

#include "tc_menu.h"

#include "tc_menu_lines.h"
#include "tc_menu_pen.h"

#include <array>
#include <utility>

namespace turncoat::ui {
namespace {

constexpr float kWide = 1088.0f, kFoot = 592.0f;
constexpr int kOnTabs = -2;                                // of option_row_: the arrow keys are on the tabs above the page

enum Page { GameplayPage, VideoPage, AudioPage, ControlsPage, KeysPage };

std::array<const char*, 4> Levels() {
    return {Txt("ID_M_OPTIONS_LOW", "LOW"), Txt("ID_M_OPTIONS_MEDIUM", "MEDIUM"), Txt("ID_M_OPTIONS_HIGH", "HIGH"), Txt("ID_M_OPTIONS_ULTRA", "ULTRA")};
}

// TC's GRAPHICS QUALITY sets all lines below it
void SetAll(OptionsState& o, Quality q) {
    static constexpr uint8_t kFilter[] = {2u, 4u, 8u, 16u};
    PictureOptions& v = o.picture;
    v.shadows = v.effects = v.decoration = v.meshes = q;
    v.anisotropic = kFilter[static_cast<size_t>(q)];
    v.ambient_occlusion = q != Quality::Low;
    o.shadows_enabled = true;
}

int OverallQuality(const OptionsState& o) {
    for (int q = 0; q < 4; ++q) {
        OptionsState all = o;
        SetAll(all, static_cast<Quality>(q));
        if (all == o) return q;
    }
    return -1;
}

void Level(ValueLines& l, const char* name, const char* about, Quality& q) {
    q = static_cast<Quality>(l.Pick(name, about, static_cast<int>(q), Levels()));
}

} // namespace

// Two columns: what the player sees at the left, what it costs at the right
void TcMenu::Video(TcPen& p, OptionsState& o, std::string& about) {
    constexpr float kHalf = 534.0f;
    const bool here = !in_front_, tc = p.ctx.frame && p.ctx.frame->hud.tc.active;
    const auto lines = [&](float x) { return ValueLines{{p, kHalf, option_row_, false, kTop, 0, x}, drag_option_, x + 246.0f, x + kHalf - 78.0f}; };
    PictureOptions& v = o.picture;

    ValueLines l = lines(kX);
    l.Heading(Txt("ID_M_VIDEO", "VIDEO"));
    {
        static const std::vector<std::array<uint16_t, 2>> kUsual = {{1280u, 720u}, {1600u, 900u}, {1920u, 1080u}, {2560u, 1440u}, {3840u, 2160u}};
        const auto& sizes = p.ctx.screen_sizes ? *p.ctx.screen_sizes : kUsual;
        std::vector<std::string> names = {Txt("ID_M_OPTIONS_AUTO", "AUTO")};
        int now = v.width == 0u ? 0 : -1;
        for (const auto& s : sizes) {
            if (s[0] == v.width && s[1] == v.height) now = static_cast<int>(names.size());
            names.push_back(std::to_string(s[0]) + " X " + std::to_string(s[1]));
        }
        const std::string own = std::to_string(v.width) + " X " + std::to_string(v.height);
        const int next = l.Pick("RESOLUTION", o.fullscreen ? "Size of the picture, which then fills the screen. AUTO is the size of the screen." : "Size of the window. AUTO leaves it as it is.", now, names, own.c_str());
        if (next != now) {
            const std::array<uint16_t, 2> size = next == 0 ? std::array<uint16_t, 2>{} : sizes[static_cast<size_t>(next - 1)];
            v.width = size[0];
            v.height = size[1];
            settle_until_ = p.ctx.time_sec + 0.9f;
        }
    }
    l.Choice(Txt("ID_M_OPTIONS_FULLSCREEN", "FULLSCREEN"), "", o.fullscreen);
    l.Choice(Txt("ID_M_OPTIONS_VERTICAL_SYNC", "VERTICAL SYNC"), Txt("ID_M_OPTIONS_VERTICAL_SYNC_HINT", "The picture waits for the screen: no torn lines, but no more pictures than the screen shows."), v.vertical_sync);
    l.Slider(Txt("ID_M_BRIGHTNESS", "BRIGHTNESS"), "How bright the picture is, above all its dark parts.", v.brightness, 0.0f, 1.0f, 0.05f, "%.0f %%", 100.0f);
    float degrees = v.field_of_view;
    l.Slider(Txt("ID_M_OPTIONS_FIELD_OF_VIEW", "FIELD OF VIEW"), "The view from top to bottom in degrees. Sights keep their own.", degrees,
             kFovLeast, kFovMost, 1.0f, "%.0f");
    v.field_of_view = static_cast<uint8_t>(std::lround(degrees));
    if (tc || !here) {
        l.Slider(Txt("ID_M_OPTIONS_MOTION_BLUR_AMOUNT", "MOTION BLUR AMOUNT"), Txt("ID_M_OPTIONS_MOTION_BLUR_AMOUNT_HINT", "How much the picture smears when the view turns fast."), v.motion_blur,
                 0.0f, 1.0f, 0.05f, "%.0f %%", 100.0f);
    }
    l.Choice(Txt("ID_M_OPTIONS_COLORBLIND_SUPPORT", "COLORBLIND SUPPORT"), "Enemies in red, the squad in yellow, friends in blue.", v.colorblind);
    l.y += 4.0f;
    l.Heading("HUD");
    l.Slider("HUD SIZE", "", o.ui_scale, 0.75f, 1.50f, 0.0f, "%.0f %%", 100.0f);
    if (tc || !here) {
        l.Slider(Txt("ID_M_MINIMAPTEXTUREOPACITY", "MINIMAP OPACITY"), Txt("ID_M_MINIMAPTEXTUREOPACITY_HINT", "How much of the world the small map hides."), v.map_opacity, 0.0f, 1.0f, 0.1f, "%.0f %%", 100.0f);
        l.Choice(Txt("ID_M_HINT_SYSTEM", "HINT SYSTEM"), Txt("ID_M_HINT_SYSTEM_HINT", "Short lines at the right edge that name a key and what it does."), v.key_hints);
        l.Choice(Txt("ID_M_RELOAD_HINT", "RELOAD HINT"), Txt("ID_M_RELOAD_HINT_HINT", "Says so when the magazine is empty."), v.reload_hint);
        l.Choice("HUD SHAKE", "The display moves a little when you jump, land, fire from the hip or a blast is near, as in TC.", v.hud_shake);
    }
    l.Choice("SHOW FRAMES PER SECOND", "", o.show_fps);

    ValueLines r = lines(kX + kWide - kHalf);
    r.count = l.count;
    r.Heading(Txt("ID_M_OPTIONS_GRAPHICS_QUALITY", "GRAPHICS QUALITY"));
    const int all = OverallQuality(o), next_all = r.Pick("ALL OF THEM", "Sets all the lines below.", all, Levels(), Txt("ID_M_OPTIONS_CUSTOM", "CUSTOM"));
    if (next_all != all) SetAll(o, static_cast<Quality>(next_all));
    {
        std::vector<const char*> names = {Txt("ID_M_OPTIONS_OFF", "OFF")};
        for (const char* n : Levels()) names.push_back(n);
        const int now = o.shadows_enabled ? 1 + static_cast<int>(v.shadows) : 0;
        const int next = r.Pick(Txt("ID_M_OPTIONS_SHADOW_QUALITY", "SHADOW QUALITY"), "How fine the sun's shadows are, and how far away people have one.", now, names);
        o.shadows_enabled = next > 0;
        if (next > 0) v.shadows = static_cast<Quality>(next - 1);
    }
    if (tc || !here) Level(r, Txt("ID_M_OPTIONS_EFFECTS_QUALITY", "EFFECTS QUALITY"), "LOW and MEDIUM show TC's simpler smoke, dust and fire. Also says how near they have to be.", v.effects);
    Level(r, Txt("ID_M_OPTIONS_UNDERGROWTH_QUALITY", "TERRAIN DECORATION"), "How dense grass, leaves and litter lie.", v.decoration);
    Level(r, Txt("ID_M_OPTIONS_MESH_QUALITY", "MESH QUALITY"), "How near people and things have to be to get their finest shape.", v.meshes);
    {
        static constexpr uint8_t kTimes[] = {1u, 2u, 4u, 8u, 16u};
        static constexpr const char* kNames[] = {"1X", "2X", "4X", "8X", "16X"};
        int now = 0;
        while (now < 4 && kTimes[now] < v.anisotropic) ++now;
        v.anisotropic = kTimes[r.Pick(Txt("ID_M_OPTIONS_ANISOTROPIC_FILTER", "ANISOTROPIC FILTER"), "How sharp floors and roads stay in the distance.", now, kNames)];
    }
    r.Choice(Txt("ID_M_OPTIONS_AMBIENT_OCCLUSION", "AMBIENT OCCLUSION"), "Soft shade in corners and where things touch.", v.ambient_occlusion);
    if (!tc || !here) r.Slider("VIEW DISTANCE", in_front_ ? "How far one sees on maps of TC2." : "", o.view_distance, 400.0f, 4000.0f, 0.0f, "%.0f m");
    r.y += 4.0f;
    r.Heading("NETWORK");
    r.Slider(Txt("ID_M_FREQUENCY_FACTOR", "NETWORK SMOOTHING FACTOR"), "In a joined match: how softly others move. With less you see them where they are a little sooner, but less evenly.",
             v.net_smoothing, 0.0f, 1.0f, 0.05f, "%.0f %%", 100.0f);
    option_rows_ = r.count;
    about = *l.about ? l.about : r.about;
}

void TcMenu::Sound(TcPen& p, OptionsState& o, std::string& about) {
    ValueLines l{{p, kWide, option_row_, false}, drag_option_, kX + 464.0f, kX + 960.0f};
    l.Heading(Txt("ID_M_AUDIO", "AUDIO"));
    l.Slider(Txt("ID_M_MASTER", "MASTER VOLUME"), "", o.master_volume, 0.0f, 1.0f, 0.0f, "%.0f %%", 100.0f);
    l.Slider(Txt("ID_M_MUSIC", "MUSIC VOLUME"), "", o.music_volume, 0.0f, 1.0f, 0.0f, "%.0f %%", 100.0f);
    l.Slider(Txt("ID_M_DIALOG", "DIALOG VOLUME"), "", o.dialog_volume, 0.0f, 1.0f, 0.0f, "%.0f %%", 100.0f);
    const std::array<const char*, 5> speakers = {Txt("ID_M_OPTIONS_WAR_TAPES", "WAR TAPES"), Txt("ID_M_OPTIONS_TV", "TV"), Txt("ID_M_OPTIONS_HIFI", "HI-FI"),
                                                 Txt("ID_M_OPTIONS_HOME_CINEMA", "HOME CINEMA"), Txt("ID_M_OPTIONS_HEADPHONES", "HEADPHONES")};
    o.speakers = static_cast<uint8_t>(l.Pick(Txt("ID_M_YOUR_SOUND_SYSTEM", "YOUR SPEAKER SYSTEM"), "", o.speakers, speakers));
    l.Choice(Txt("ID_M_STEREOMODE", "ENHANCED STEREO MODE"), "", o.enhanced_stereo);
    l.Choice("ELEVATOR MUSIC", "In the elevators of Operation M\303\251tro, as loud as the music above. Not from TC: tunes by Kevin MacLeod (incompetech.com) and Shane Ivers (silvermansound.com).",
             o.elevator_music);
    option_rows_ = l.count;
    about = l.about;
}

void TcMenu::Controls(TcPen& p, OptionsState& o, std::string& about) {
    ValueLines l{{p, kWide, option_row_, false}, drag_option_, kX + 464.0f, kX + 960.0f};
    HandlingOptions& h = o.handling;
    const char* const normal = Txt("ID_M_NORMAL", "NORMAL");
    const char* const toggle = Txt("ID_M_TOGGLE", "TOGGLE");
    l.Heading("MOUSE");
    l.Slider(Txt("ID_M_MOUSE_SENSITIVITY", "MOUSE SENSITIVITY"), "", o.mouse_sens, 0.0004f, 0.0080f, 0.0f, "%.1f", 1000.0f);
    l.Slider(Txt("ID_M_MOUSE_VEHICLE_SENSITIVITY", "VEHICLE MOUSE SENSITIVITY"), "In vehicles, against the one on foot.", h.vehicle_sensitivity, 0.1f, 5.0f, 0.1f, "%.0f %%", 100.0f);
    l.Choice(Txt("ID_M_VERTICAL_LOOK", "VERTICAL LOOK"), "INVERTED: pull the mouse to look up.", h.look_inverted, "INVERTED", normal);
    l.Choice(Txt("ID_M_VERTICAL_FLIGHT", "VERTICAL FLIGHT"), "The same for the mouse in aircraft.", h.flight_inverted, "INVERTED", normal);
    l.Choice(Txt("ID_M_ZOOM_TOGGLE", "WEAPON ZOOM"), "HOLD: aims as long as the key is down. TOGGLE: a press begins it, the next one ends it.", h.zoom_toggles, toggle, "HOLD");
    l.Choice(Txt("ID_M_BREATH_TOGGLE", "STEADY SCOPE"), "HOLD: holds the breath as long as the key is down. TOGGLE: a press begins it, the next one ends it.", h.breath_toggles, toggle, "HOLD");
    l.Choice("C4", "AS IN TC: the key for aiming throws it, the key for firing sets it off. SWAPPED: the other way round.", h.c4_as_in_tc, "AS IN TC", "SWAPPED");
    l.y += 4.0f;
    l.Heading("JOYSTICK");
    l.Choice("JOYSTICK", "", o.joystick_enabled);
    l.Slider("JOYSTICK DEADZONE", "", o.joy_deadzone, 0.0f, 0.25f, 0.0f, "%.0f %%", 100.0f);
    l.Slider("FORCE FEEDBACK", "", o.ffb_strength, 0.0f, 1.0f, 0.0f, "%.0f %%", 100.0f);
    l.Choice("INVERT PITCH", "", o.joy_invert_pitch);
    option_rows_ = l.count;
    about = l.about;
}

// Back to how the game comes, only what the page at hand shows
void TcMenu::ResetPage(OptionsState& o) const {
    const OptionsState fresh;
    switch (options_page_) {
    case VideoPage:
        o.picture = fresh.picture;
        o.shadows_enabled = fresh.shadows_enabled;
        o.fullscreen = fresh.fullscreen;
        o.view_distance = fresh.view_distance;
        o.ui_scale = fresh.ui_scale;
        o.show_fps = fresh.show_fps;
        break;
    case AudioPage:
        o.master_volume = fresh.master_volume;
        o.music_volume = fresh.music_volume;
        o.dialog_volume = fresh.dialog_volume;
        o.speakers = fresh.speakers;
        o.enhanced_stereo = fresh.enhanced_stereo;
        o.elevator_music = fresh.elevator_music;
        break;
    case ControlsPage:
        o.handling = fresh.handling;
        o.mouse_sens = fresh.mouse_sens;
        o.joystick_enabled = fresh.joystick_enabled;
        o.joy_deadzone = fresh.joy_deadzone;
        o.ffb_strength = fresh.ffb_strength;
        o.joy_invert_pitch = fresh.joy_invert_pitch;
        break;
    case KeysPage: o.keys = fresh.keys; break;
    default: break;
    }
}

MenuAction TcMenu::Options(TcPen& p, OptionsState& o, AppScreen& screen, AppScreen options_return) {
    MenuAction act;
    Backdrop(p, 0.62f);
    Title(p, options_return == AppScreen::PauseMenu ? Txt("ID_M_IGMMP_MULTIPLAYER_GAME_MENU_PATH", "MULTIPLAYER / GAME MENU /") : "MAIN MENU /",
          Txt("ID_M_IGMMP_OPTIONS", "OPTIONS"));
    const OptionsState before = o;
    const bool typing = Typing();

    // The arrow keys: up and down choose a line, left and right change it. Above the first line are the tabs, below the last RESET.
    const int stepped = typing ? 0 : p.in.step_y;
    if (stepped < 0 && option_row_ <= 0) option_row_ = kOnTabs;
    else if (stepped != 0) option_row_ = std::clamp(std::max(option_row_, -1) + stepped, 0, std::max(0, option_rows_ - 1));
    if (p.in.lmb_clicked) option_row_ = -1;

    const int first = option_row_;
    std::string about;
    switch (options_page_) {
    case VideoPage: Video(p, o, about); break;
    case AudioPage: Sound(p, o, about); break;
    case ControlsPage: Controls(p, o, about); break;
    case KeysPage: KeyLines(p, o.keys, about); break;
    default: act = OwnRules(p, o); break;
    }
    if (!about.empty()) p.Text(kX + 10.0f, 582.0f, about, 15.0f, TcLook::Dim, 0, kWide - 20.0f);
    if (options_page_ != GameplayPage) {
        const float x = in_front_ ? kX : 266.0f, w = 240.0f;
        const bool sure = p.ctx.time_sec < sure_until_, on = option_row_ == option_rows_++;
        const bool pressed = p.Button(x, kFoot, w, 34.0f, sure ? "SURE? ONCE MORE" : Txt("ID_M_OPTIONS_RESET_SETTINGS", "RESET SETTINGS"));
        if (on) p.Frame(x, kFoot, w, 34.0f, Rgb(255, 146, 43));
        if (pressed || (on && !typing && p.in.enter)) {
            if (sure) ResetPage(o);
            sure_until_ = sure ? -1.0f : p.ctx.time_sec + 4.0f;
        }
    }

    // After the page: a click on a tab may be what ends the writing in it
    const std::vector<std::string> pages = {Txt("ID_M_GAMEPLAY", "GAMEPLAY"), Txt("ID_M_VIDEO", "VIDEO"), Txt("ID_M_AUDIO", "AUDIO"), Txt("ID_M_CONTROLS", "CONTROLS"),
                                            Txt("ID_M_OPTIONS_KEY_BINDINGS", "KEY BINDINGS")};
    const int n = static_cast<int>(pages.size());
    int go = p.Tabs(kX, 96.0f, 880.0f, 34.0f, pages, options_page_, 20.0f);
    if (option_row_ == kOnTabs) p.Frame(kX, 96.0f, 880.0f, 34.0f, Rgb(255, 146, 43));
    if (go < 0 && first == kOnTabs && !typing && p.in.step_x != 0) go = (options_page_ + n + p.in.step_x) % n;
    if (go < 0 && !in_front_ && !key_wait_.Waits()) {
        if (const int step = p.TabStep(typing); step != 0) go = (options_page_ + n + step) % n;
    }
    if (go >= 0 && go != options_page_) {
        options_page_ = go;
        if (option_row_ != kOnTabs) option_row_ = -1;
        drag_option_ = -1;
        naming_ = false;
        sure_until_ = -1.0f;
        key_wait_ = {};
    }

    // A slider takes effect when it is let go, a volume at once and a new size of the picture when the player has settled on it
    const bool volume = before.master_volume != o.master_volume || before.music_volume != o.music_volume || before.dialog_volume != o.dialog_volume;
    const bool held = drag_option_ >= 0 || p.ctx.time_sec < settle_until_;
    if (volume || (!held && (option_held_ || !(before == o)))) {
        act.type = MenuActionType::ApplyOptions;
        act.options = o;
    }
    option_held_ = held;

    if (in_front_) return act;
    if (p.Button(96.0f, kFoot, 160.0f, 34.0f, Txt("ID_M_OPTIONS_BACK", "BACK")) || (!typing && (p.in.escape || p.in.backspace))) {
        act.type = MenuActionType::ApplyOptions;
        act.options = o;
        screen = options_return;
        drag_option_ = -1;
        settle_until_ = -1.0f;
        key_wait_ = {};
    }
    return act;
}

} // namespace turncoat::ui

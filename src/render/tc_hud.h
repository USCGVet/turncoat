#pragma once

// Turncoat's HUD on TC maps, laid out in the units of TC's own 1280x720 movies and drawn
// with the fonts, icons and pictures of the player's install. Also draws the TC menus the
// menu system writes into UiDrawList::tc.
//
// tc_hud.cpp        corner panels, feeds, messages, the kill card
// tc_hud_world.cpp  markers in the world, crosshair, hits, scopes, prompts
// tc_hud_menu.cpp   menu commands and the large map

#include "tc_canvas.h"
#include "tc_hud_marks.h"
#include "tc_level_map.h"

#include "../core/tc_map_view.h"
#include "../core/tc_rose.h"
#include "../core/tc_rules.h"
#include "../core/types.h"

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace turncoat::render {

// TC's signs of vehicles are painted in the blue of friends; this gives them another colour
inline Vec4 OnBlueSign(const Vec4& c) { return { c.x * 1.82f, c.y * 1.1f, c.z, c.w }; }

class TcHud {
public:
    // Null when the install's UI could not be read; the HUD the game had before is used then. On a level of another game it
    // only draws the menus.
    static std::unique_ptr<TcHud> Create(const LoadedLevel& level);

    bool Handles(const RenderFrameData& frame) const;
    // Each clears the geometry first; the caller draws it before calling the next.
    void DrawFrame(float w, float h, const RenderFrameData& frame);
    void DrawMenu(const RenderFrameData& frame);

    TcCanvas& canvas() { return c_; }
    HudDynamicTexture& map_texture() { return map_.texture(); }

private:
    // --- layout: stage units to pixels, held to an edge of the screen ---
    float L(float x) const { return mx_ + x * s_; }
    float R(float x) const { return w_ - mx_ - (1280.0f - x) * s_; }
    float C(float x) const { return w_ * 0.5f + (x - 640.0f) * s_; }
    float T(float y) const { return my_ + y * s_; }
    float B(float y) const { return h_ - my_ - (720.0f - y) * s_; }
    float M(float y) const { return h_ * 0.5f + (y - 360.0f) * s_; }
    float U(float v) const { return v * s_; }
    void TiltLeft(float x, float y, float xrot = -15.0f, float yrot = -15.0f);
    void TiltRight(float x, float y, float xrot = -15.0f, float yrot = 15.0f);

    TcTextStyle St(TcLook look, TcFace face, float units, float alpha = 1.0f) const { return TcStyle(look, face, units * s_, alpha); }
    TcLook TeamLook(uint8_t side) const { return side == side_ ? TcLook::Friend : TcLook::Enemy; }
    const char* Txt(const char* id, const char* fallback) const;
    int PersistencePicture(const char* name);   // picture inside ui/art/persistence/, -1 = none
    void Glass(float x, float y, float w, float h, float alpha, bool right);
    std::string OwnKey(std::string_view usual) const;
    float KeyCap(float x, float y, std::string_view usual, float size, float alpha, TcLook look, float least = 24.0f);
    void KeyText(float cx, float y, std::string_view before, std::string_view key, std::string_view after, float size, float alpha, TcLook look = TcLook::Hud);

    // --- corner panels (tc_hud.cpp) ---
    void Minimap(const RenderFrameData& f);
    Vec2 Jolt(const RenderFrameData& f);
    void MinimapIcons(const RenderFrameData& f, const TcMapView& v, float zoom, bool minimap);
    void Compass(const RenderFrameData& f);
    void Tickets(const RenderFrameData& f);
    void GunRow(const RenderFrameData& f);
    void Objectives(const RenderFrameData& f);
    void ObjectiveList(const RenderFrameData& f);
    void Tooltip(const RenderFrameData& f);
    void SquadList(const RenderFrameData& f);
    void Ammo(const RenderFrameData& f);
    void Health(const RenderFrameData& f);
    void Gadgets(const RenderFrameData& f);
    void VehiclePanel(const RenderFrameData& f);
    void WheelPanel(const RenderFrameData& f);          // the next ones: tc_hud_wheels.cpp
    void WheelSight(const RenderFrameData& f);
    void KillFeed(const RenderFrameData& f);
    void KillRow(const TcKillRow& r, float x, float y, int align, float alpha);
    void Chat(const RenderFrameData& f);
    void ScoreLines(const RenderFrameData& f);
    void Messages(const RenderFrameData& f);
    void Rewards(const RenderFrameData& f);
    void Alerts(const RenderFrameData& f);
    void KillCard(const RenderFrameData& f);
    enum class TagLook : uint8_t { Moving, Filled, Still }; // Filled: their outline only; Still: of one size, sharper when small
    void DogTags(float x, float y, float size, const TcDogTags& tags, std::string_view name, const Vec4& tint, TagLook look = TagLook::Moving);
    void ManDown(const RenderFrameData& f);
    void Connection(const RenderFrameData& f);
    void Fps(const RenderFrameData& f);

    // --- in the world and around the crosshair (tc_hud_world.cpp) ---
    bool Project(const Vec3& p, float& x, float& y) const;
    // Like Project, but keeps the point in the picture; true when it had to. `up` moves it up by so many units.
    bool Snap(const Vec3& p, float up, float safe, float& x, float& y) const;
    // For markers held at the edge: moves the point along the edge until the earlier ones can be seen beside it.
    void KeepApart(float& x, float& y);
    bool NameFits(float x, float y, float width);   // false when it would cover a name already written in this frame
    struct Mark { float x = 0.0f, y = 0.0f, size = 1.0f, alpha = 0.0f; };
    struct Banner {                                 // what hangs over a flag or a station
        const char* icon = "";
        const char* letter = "";
        std::string_view word;
        Vec3 at{};
        float dist = 0.0f, ring = 0.0f, blink = 1.0f;
        TcLook look = TcLook::Hud, ring_look = TcLook::Hud;
        bool here = false, anew = false, alarm = false;     // the player is at it; it has a new owner; the others are taking it
    };
    struct BannerMemory { float here = 0.0f, word = 0.0f; bool anew = false, seen = false; };
    Mark DrawBanner(const Banner& b, BannerMemory& s);
    struct HeadTag {                                // over somebody's head, or over something they have set up
        float x = 0.0f, y = 0.0f, alpha = 1.0f, zoom = 1.0f, hp01 = -1.0f;  // < 0: no bar
        TcMark mark = TcMark::Man;
        TcLook look = TcLook::Friend;
        bool leader = false, spy = false, ai = false;
        const char* name = nullptr;
    };
    float NameOver(const HeadTag& t) const;
    void DrawTag(const HeadTag& t);
    void DrawMark(TcMark mark, TcMarkOf whose, float x, float y, float zoom, float alpha, float angle = 0.0f);
    void Flags(const RenderFrameData& f);
    void Mcoms(const RenderFrameData& f);
    void Orders(const RenderFrameData& f);
    void Soldiers(const RenderFrameData& f);
    void WheelMark(const RenderFrameData& f, const WorldIffMarker& m);
    void SpyMark(float x, float y, float size, float alpha);
    void AiMark(float x, float y, float r, float alpha, bool letters = true);
    void SpyStrip(const RenderFrameData& f);
    void GogglesRim(const RenderFrameData& f);
    void GogglesTarget(const RenderFrameData& f);
    void SquadTags(const RenderFrameData& f);
    void Equipment(const RenderFrameData& f);
    void Grenades(const RenderFrameData& f);
    void Crosshair(const RenderFrameData& f);
    void HitMarker(const RenderFrameData& f);
    void DamageDirection(const RenderFrameData& f);
    void ScreenEdges(const RenderFrameData& f);
    void Scope(const RenderFrameData& f);
    void DeviceSight(const RenderFrameData& f);
    void LauncherSight(const RenderFrameData& f);
    void LaunchUnit(const RenderFrameData& f);
    void Prompt(float x, float y, std::string_view verb, std::string_view key, std::string_view what, std::string_view bold, float said);
    void Prompts(const RenderFrameData& f);
    void Breath(const RenderFrameData& f);
    void CommoRose(const RenderFrameData& f);

    // --- maps (tc_hud_menu.cpp) ---
    void UpdateMap(const RenderFrameData& f, float ppm);
    void MapQuad(float x, float y, float w, float h, float cx, float cz, float half_w, float half_h, float fx, float fz, const Vec4& tint, int cells);
    void LargeMap(const RenderFrameData& f, float x, float y, float w, float h, int selected, bool spawns, float alpha);
    void MortarSight(const RenderFrameData& f, const TcMapView& v, float alpha);

    struct FlagInfo { char letter[4]; bool base; bool attacked; };
    FlagInfo Flag(const RenderFrameData& f, size_t index) const;
    bool Blink(float hz = 3.0f) const { return std::fmod(time_ * hz, 1.0f) < 0.5f; }

    TcCanvas c_;
    int marks_sheet_ = -1;                     // TC's picture of all its marks, -1 = the install lacks it
    TcLevelMap map_;
    TcTags tags_;                             // how marks in the world behave on the screen

    // Set at the start of every frame
    float w_ = 1280.0f, h_ = 720.0f, s_ = 1.0f, mx_ = 0.0f, my_ = 0.0f;
    float time_ = 0.0f, dt_ = 0.0f;
    uint8_t team_ = 1u;         // the own uniform
    uint8_t side_ = 1u;         // TcOwnSide
    Mat4 view_proj_ = Mat4::identity();
    Vec3 eye_{}, fwd_{}, right_{}, up_{};
    float fov_x_ = 1.0f, fov_y_ = 1.0f;        // half screen over tan
    bool scoped_ = false;
    Mark edge_marks_[12] = {};                 // markers at the edge so far
    int edge_count_ = 0;
    struct NameBox { float x, y, half; };
    NameBox names_[16] = {};                  // names over heads so far
    int name_count_ = 0;
    Mark flag_marks_[16] = {}, mcom_marks_[8] = {}; // where this frame's flags and stations ended up, alpha 0 = nowhere
    bool spawn_map_ = false;                   // the large map marks flags as spawn points itself (nobody deploys at those of Domination)

    // Carried from frame to frame
    float spread_px_ = 8.0f, crosshair01_ = 1.0f;
    float goggles01_ = 0.0f, goggles_odds_ = 0.0f, spy_age_ = 0.0f;
    int32_t goggles_who_ = -1;
    float map_zoom_ = 60.0f, large_map_ = 0.0f;
    float ticket_fill_[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    int8_t flag_owner_[16] = {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1};
    float flag_progress_[16] = {};
    float flag_changed_[16] = {};
    float flag_moving_[16] = {}, flag_against_[16] = {};    // counts down while somebody works on it, and while the other side does
    BannerMemory flag_memory_[16] = {}, mcom_memory_[8] = {};
    float hit_age_ = 99.0f, last_hit_timer_ = 0.0f;
    bool hit_heavy_ = false;
    TcInteractKind last_prompt_ = TcInteractKind::None;
    float prompt01_ = 0.0f;                    // how far its words are out
    float dir_age_ = 99.0f, last_flash_ = 0.0f, dir_angle_ = 0.0f;
    bool dir_heavy_ = false;
    float last_hp_ = 100.0f, heart_phase_ = 0.0f;
    float slot_age_ = 99.0f;
    uint8_t last_slot_ = 0xFFu;
    KitGadgetId held_ = KitGadgetId::None, told_ = KitGadgetId::None; // in the hands, and the last one the screen has told about
    float told_age_ = 99.0f;
    float score_total_shown_ = 0.0f;
    float score_bottom_ = 0.0f;           // down to where the score lines reach in this picture
    float list_bottom_ = 0.0f;            // ... and the list of objectives, on TC's stage of 720 lines, 0 = there is none
    float chat_top_ = 0.0f;               // below it
    float card_age_ = 0.0f, alert_age_ = 0.0f, rose_age_ = 0.0f;
    Vec2 jolts_[32] = {};                 // of the last pictures of 1/60 s, see Jolt
    uint32_t jolt_n_ = 0u, jolt_dice_ = 0x2545F491u;
    float jolt_t_ = 0.0f;
    float poor_s_ = 0.0f, poor_ = 0.0f; // sign for a bad connection: seconds it still stays, how far it is there
    float mode_age_ = 99.0f;
    uint8_t last_mode_ = 0u;
};

} // namespace turncoat::render

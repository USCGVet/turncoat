#pragma once

// MenuSystem class interface is declared canonically in src/core/engine_interfaces.h.
#include "../core/engine_interfaces.h"

namespace turncoat::ui {

// Sprint 6: TC2 Commo-Rose radial tactical command wheel geometry (used by layout & unit tests)
struct CommoRoseSlotRect {
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;
};

struct CommoRoseLayout {
    float cx = 0.0f;
    float cy = 0.0f;
    float hub_radius = 52.0f;
    float outer_radius = 126.0f;
    float scale = 1.0f;
    // Indices: 0=Top(Attack), 1=TopRight(Artillery), 2=Right(FollowMe),
    //          3=BottomRight(UAV), 4=Bottom(Medkit/Ammo), 5=Left(Defend)
    CommoRoseSlotRect slots[6] = {};
};

CommoRoseLayout ComputeCommoRoseLayout(float screen_w, float screen_h, float user_ui_scale = 1.0f);

// Appends the TC2 Commo-Rose radial overlay to out_ui whenever hud.commo_rose_open is true,
// handles mouse hover/click, RMB/Escape cancel, and quick hotkeys (1/2/3/B/U/Q).
CommoRoseResult UpdateCommoRose(
    const UiMouseInput& mouse,
    float screen_w,
    float screen_h,
    const PlayerHudState& hud,
    UiDrawList& out_ui,
    float user_ui_scale = 1.0f);

// Sprint 64: TC-style 3-column Deploy & Kit Loadout Screen layout (used by BuildDeployScreen & tests)
struct DeployScreenLayout {
    float panel_x = 0.0f;
    float panel_y = 0.0f;
    float panel_w = 0.0f;
    float panel_h = 0.0f;
    float hdr_h = 50.0f;
    float bot_h = 50.0f;
    float pad = 12.0f;
    float body_y = 0.0f;
    float body_h = 0.0f;
    float left_x = 0.0f;
    float left_w = 0.0f;
    float mid_x = 0.0f;
    float mid_w = 0.0f;
    float right_x = 0.0f;
    float right_w = 0.0f;
    float scale = 1.0f;
};

DeployScreenLayout ComputeDeployScreenLayout(float screen_w, float screen_h, float user_ui_scale = 1.0f);

} // namespace turncoat::ui

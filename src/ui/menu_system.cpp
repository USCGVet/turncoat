#include "menu_system.h"
#include "tc_front.h"
#include "tc_loading.h"
#include "tc_menu.h"
#include "../assets/tc_ui_assets.h"
#include "../core/tc_ui_theme.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace turncoat::ui {

namespace {

// ============================================================================
// Turncoat Turncoat UI Theme Palette (see core/tc_ui_theme.h)
// ============================================================================
constexpr Vec4 kBgDark       = {kTcBgDark.x, kTcBgDark.y, kTcBgDark.z, 0.92f};
constexpr Vec4 kPanelBg      = {kTcPanelBg.x, kTcPanelBg.y, kTcPanelBg.z, 0.90f};
constexpr Vec4 kPanelBgDeep  = {kTcPanelBgDeep.x, kTcPanelBgDeep.y, kTcPanelBgDeep.z, 0.95f};
constexpr Vec4 kHeaderBg     = {kTcHeaderBg.x, kTcHeaderBg.y, kTcHeaderBg.z, 0.96f};
constexpr Vec4 kBorderSteel  = kTcBorderCyan;
constexpr Vec4 kBorderDim    = kTcBorderDim;
constexpr Vec4 kGold         = kTcAmber;
constexpr Vec4 kGoldBright   = kTcAmberBright;
constexpr Vec4 kOliveAccent  = kTcIceCyan;
constexpr Vec4 kTeam1Cyan    = kTcIceCyanBright;
constexpr Vec4 kTeam2Red     = kTcEnemyRedOrange;
constexpr Vec4 kTextPrimary  = kTcTextPrimary;
constexpr Vec4 kTextMuted    = kTcTextMuted;
constexpr Vec4 kTextDark     = {0.024f, 0.045f, 0.070f, 1.00f};

constexpr Vec4 kBtnNormal    = {0.055f, 0.115f, 0.178f, 0.90f};
constexpr Vec4 kBtnHover     = {0.100f, 0.220f, 0.340f, 0.96f};
constexpr Vec4 kBtnSelected  = {0.145f, 0.285f, 0.420f, 0.98f};
constexpr Vec4 kBtnCta       = {0.820f, 0.560f, 0.080f, 0.96f};
constexpr Vec4 kBtnCtaHover  = {0.980f, 0.720f, 0.140f, 1.00f};
constexpr Vec4 kBtnDanger    = {0.460f, 0.120f, 0.100f, 0.92f};
constexpr Vec4 kBtnDangerHov = {0.680f, 0.180f, 0.150f, 0.98f};

inline Vec4 WithAlpha(const Vec4& c, float a) {
    return TcWithAlpha(c, a);
}

inline Vec4 TeamCol(uint8_t team, float a = 1.0f) {
    if (team == 1) return WithAlpha(kTcFriendlyBlue, a);
    if (team == 2) return WithAlpha(kTcEnemyRedOrange, a);
    return {0.76f, 0.80f, 0.84f, a};
}

inline bool PointInRect(float px, float py, float x, float y, float w, float h) {
    return px >= x && px <= (x + w) && py >= y && py <= (y + h);
}

inline float TextWidth(const std::string& s, float scale) {
    return MeasureUiTextWidth(s, scale);
}

inline std::string ToUpper(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    }
    return s;
}

inline bool EqualsIgnoreCase(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

inline std::string FitText(const std::string& s, float max_w, float scale) {
    if (scale <= 0.01f || max_w <= 2.0f || s.empty()) return "";
    if (MeasureUiTextWidth(s, scale) <= max_w) return s;
    std::string out = s;
    while (out.size() > 1u && MeasureUiTextWidth(out + "..", scale) > max_w) {
        out.pop_back();
    }
    if (out.size() > 1u && MeasureUiTextWidth(out + "..", scale) <= max_w) {
        return out + "..";
    }
    while (!out.empty() && MeasureUiTextWidth(out, scale) > max_w) {
        out.pop_back();
    }
    return out;
}

inline std::string PrettyMapName(const std::string& raw) {
    if (EqualsIgnoreCase(raw, "MP_Subway")) {
        return "OPERATION METRO (MP_SUBWAY)";
    }
    if (TcPackOf(raw) > 0 || IsTcNumber(raw)) { // the name TC has for it
        const std::string file = ToUpper(raw);
        const char* plain = file == "XP2_SKYBAR" ? "ZIBA TOWER" : file.c_str();
        return ToUpper(assets::TcUiText(("ID_M_LEVELNAME_" + file).c_str(), plain)) + " (" + file + ")";
    }
    std::string s = raw;
    for (char& c : s) {
        if (c == '_') c = ' ';
        else c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    }
    return s;
}

inline std::string CleanCpLabel(const std::string& raw, int32_t idx) {
    if (raw.empty()) {
        char buf[24];
        std::snprintf(buf, sizeof(buf), "CONTROL POINT %c", static_cast<char>('A' + (idx % 26)));
        return buf;
    }
    std::string s = raw;
    auto strip_pfx = [&](const char* pfx) {
        size_t len = std::strlen(pfx);
        if (s.size() > len && EqualsIgnoreCase(s.substr(0, len), pfx)) {
            s = s.substr(len);
        }
    };
    strip_pfx("cpname_");
    strip_pfx("cp_");
    for (char& c : s) {
        if (c == '_') c = ' ';
        else c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    }
    while (!s.empty() && s.front() == ' ') s.erase(s.begin());
    while (!s.empty() && s.back() == ' ') s.pop_back();
    if (s.empty()) {
        char buf[24];
        std::snprintf(buf, sizeof(buf), "CONTROL POINT %c", static_cast<char>('A' + (idx % 26)));
        return buf;
    }
    return s;
}

inline void ParseHostPort(const std::string& raw, std::string& out_ip, uint16_t& out_port) {
    out_ip = "127.0.0.1";
    out_port = net::kDefaultGamePort;
    std::string trimmed;
    for (char c : raw) {
        if (!std::isspace(static_cast<unsigned char>(c))) trimmed.push_back(c);
    }
    if (trimmed.empty()) return;

    size_t colon = trimmed.rfind(':');
    if (colon != std::string::npos) {
        std::string host = trimmed.substr(0, colon);
        std::string port_s = trimmed.substr(colon + 1);
        if (!host.empty()) out_ip = host;
        if (!port_s.empty()) {
            long p = std::strtol(port_s.c_str(), nullptr, 10);
            if (p > 0 && p <= 65535) out_port = static_cast<uint16_t>(p);
        }
    } else {
        out_ip = trimmed;
    }
}

// ============================================================================
// Reusable Beveled Tactical Panel & Button Primitives
// ============================================================================
void DrawTacticalPanel(
    UiDrawList& dl,
    float x, float y, float w, float h,
    const Vec4& bg = kPanelBg,
    const Vec4& border = kBorderSteel,
    bool corner_accents = true)
{
    dl.add_rect(x, y, w, h, bg);
    if (w > 16.0f && h > 16.0f) {
        dl.add_sprite(x + 2.0f, y + 2.0f, w - 4.0f, h - 4.0f,
                      corner_accents ? TcUiSpriteId::HudBgContainer : TcUiSpriteId::HudBgContainerBox,
                      {kTcIceCyan.x, kTcIceCyan.y, kTcIceCyan.z, 0.14f},
                      corner_accents ? 0u : 1u);
    }
    const float step = std::max(3.0f, h / 120.0f);
    for (float sy = y + 1.0f; sy < y + h - 1.0f; sy += step * 2.0f) {
        dl.add_rect(x + 1.0f, sy, std::max(0.0f, w - 2.0f), 1.0f, {kTcScanlineCol.x, kTcScanlineCol.y, kTcScanlineCol.z, 0.035f});
    }
    dl.add_rect_outline(x, y, w, h, 1.5f, border);
    if (corner_accents) {
        const float brk = std::min(14.0f, std::min(w, h) * 0.25f);
        const Vec4 brk_col = kTcIceCyanBright;
        dl.add_rect(x, y, brk, 2.5f, brk_col);
        dl.add_rect(x, y, 2.5f, brk, brk_col);
        dl.add_rect(x + w - brk, y, brk, 2.5f, brk_col);
        dl.add_rect(x + w - 2.5f, y, 2.5f, brk, brk_col);
        dl.add_rect(x, y + h - 2.5f, brk, 2.5f, brk_col);
        dl.add_rect(x, y + h - brk, 2.5f, brk, brk_col);
        dl.add_rect(x + w - brk, y + h - 2.5f, brk, 2.5f, brk_col);
        dl.add_rect(x + w - 2.5f, y + h - brk, 2.5f, brk, brk_col);
    }
}

void DrawPanelHeader(
    UiDrawList& dl,
    float x, float y, float w, float h,
    const std::string& title,
    const std::string& right_badge,
    float scale)
{
    dl.add_rect(x, y, w, h, kHeaderBg);
    dl.add_rect(x, y, 5.0f, h, kTcAmber);
    dl.add_rect(x, y + h - 1.5f, w, 1.5f, WithAlpha(kTcIceCyan, 0.72f));

    const float ts = 1.42f * scale;
    const float ty = y + (h - 8.0f * ts) * 0.5f;
    const float bs = 1.04f * scale;
    const float right_w = right_badge.empty() ? 0.0f : (TextWidth(right_badge, bs) + 28.0f * scale);
    std::string t_fit = FitText(title, w - 28.0f * scale - right_w, ts);
    dl.add_text(x + 14.0f * scale, ty, ts, t_fit, kTcIceCyanBright, true);

    if (!right_badge.empty()) {
        const float bw = TextWidth(right_badge, bs);
        const float by = y + (h - 8.0f * bs) * 0.5f;
        dl.add_text(x + w - bw - 14.0f * scale, by, bs, right_badge, kGoldBright, true);
    }
}

enum class BtnStyle : uint8_t {
    Normal = 0,
    Selected,
    PrimaryCta,
    Danger,
    Subtle
};

bool DrawButton(
    UiDrawList& dl,
    const UiMouseInput& mouse,
    float x, float y, float w, float h,
    const std::string& label,
    float text_scale,
    BtnStyle style = BtnStyle::Normal,
    bool align_left = false,
    bool enabled = true)
{
    const bool hovered = enabled && PointInRect(mouse.x, mouse.y, x, y, w, h);
    const bool clicked = hovered && mouse.lmb_clicked;

    Vec4 fill = kBtnNormal;
    Vec4 border = kBorderSteel;
    Vec4 tcol = kTextPrimary;
    bool shadow = true;

    if (!enabled) {
        fill = {0.05f, 0.07f, 0.09f, 0.55f};
        border = {0.20f, 0.25f, 0.30f, 0.45f};
        tcol = {0.45f, 0.50f, 0.56f, 0.80f};
    } else if (style == BtnStyle::PrimaryCta) {
        fill = hovered ? kBtnCtaHover : kBtnCta;
        border = hovered ? Vec4{1.0f, 0.96f, 0.65f, 1.0f} : kGoldBright;
        tcol = kTextDark;
        shadow = false;
    } else if (style == BtnStyle::Danger) {
        fill = hovered ? kBtnDangerHov : kBtnDanger;
        border = hovered ? Vec4{1.0f, 0.45f, 0.38f, 1.0f} : Vec4{0.82f, 0.28f, 0.22f, 0.85f};
        tcol = kTextPrimary;
    } else if (style == BtnStyle::Selected) {
        fill = hovered ? Vec4{0.22f, 0.34f, 0.44f, 0.98f} : kBtnSelected;
        border = kGoldBright;
        tcol = kGoldBright;
    } else if (style == BtnStyle::Subtle) {
        fill = hovered ? Vec4{0.11f, 0.18f, 0.25f, 0.90f} : Vec4{0.055f, 0.085f, 0.125f, 0.84f};
        border = hovered ? kGold : kBorderDim;
        tcol = hovered ? kGoldBright : kTextPrimary;
    } else {
        fill = hovered ? kBtnHover : kBtnNormal;
        border = hovered ? kGold : kBorderSteel;
        tcol = hovered ? kGoldBright : kTextPrimary;
    }

    dl.add_rect(x, y, w, h, fill);
    dl.add_rect_outline(x, y, w, h, (hovered || style == BtnStyle::Selected || style == BtnStyle::PrimaryCta) ? 1.8f : 1.2f, border);

    // Subtle top highlight bevel
    dl.add_rect(x + 2.0f, y + 1.5f, w - 4.0f, 1.5f, {1.0f, 1.0f, 1.0f, hovered ? 0.22f : 0.10f});

    // Left accent stripe for left-aligned main menu style buttons
    if (align_left && enabled) {
        const Vec4 stripe = (hovered || style == BtnStyle::Selected) ? kGoldBright : WithAlpha(kBorderSteel, 0.75f);
        dl.add_rect(x, y, hovered ? 6.0f : 4.0f, h, stripe);
    }

    const float pad = std::min(w * 0.16f, align_left ? 16.0f : 8.0f);
    const float max_lw = std::max(4.0f, w - pad * 2.0f);
    const float max_vts = std::max(0.40f, (h * 0.50f) / 8.0f);
    float eff_ts = std::min(text_scale, max_vts);
    const float raw_tw = TextWidth(label, eff_ts);
    if (raw_tw > max_lw && raw_tw > 0.5f) {
        eff_ts *= (max_lw / raw_tw);
    }
    std::string fit = FitText(label, max_lw, eff_ts);
    const float tw = TextWidth(fit, eff_ts);
    const float tx = align_left ? (x + pad + (hovered ? 4.0f : 0.0f)) : (x + (w - tw) * 0.5f);
    const float ty = y + (h - 8.0f * eff_ts) * 0.5f;
    dl.add_text(tx, ty, eff_ts, fit, tcol, shadow);

    return clicked;
}

const std::vector<MapCatalogEntry>& FallbackMapCatalog() {
    static const std::vector<MapCatalogEntry> kFallback = {
        {"AIX2", "aix_wake_island_2007", true, 64},
        {"AIX2", "Wake_Twilight", true, 64},
        {"tc2",  "Strike_at_Karkand", true, 64},
        {"AIX2", "AIX_Archipelago", true, 64},
        {"tc2",  "Gulf_of_Oman", true, 64},
        {"tc2",  "Dragon_Valley", true, 64}
    };
    return kFallback;
}

const char* KitRoleSummary(KitId kit) {
    switch (kit) {
    case KitId::Assault:  return "VERSATILE CARBINE // HIGH ROF";
    case KitId::Support:  return "150-RD BELT LMG // SUPPRESSION";
    case KitId::AntiTank: return "AT ROCKETS // 18M BLAST SPLASH";
    case KitId::Sniper:   return ".50 CAL 10X OPTIC // ONE-SHOT";
    case KitId::Medic:    return "M4A1 + [Q] SELF & SQUAD MEDKIT";
    default:              return "INFANTRY COMBAT KIT";
    }
}

const char* LoadingTipForTime(float time_sec) {
    static const char* kTips[] = {
        "TIP: PRESS [E] NEAR STEALTH_HELI, K.I.T.T., OR THE A-TEAM VAN TO ENTER. HOLD [SHIFT] FOR MACH TURBO!",
        "TIP: HOLD [RMB] TO AIM DOWN SIGHTS — SNIPER KIT ACTIVATES 10X MILDOT OPTIC!",
        "TIP: MEDIC KIT CAN PRESS [Q] TO DEPLOY MEDKIT HEALING YOURSELF AND NEARBY FRIENDLIES!",
        "TIP: HOLD [TAB] IN BATTLE TO VIEW THE LIVE TEAM SCOREBOARD!",
        "TIP: CLICK ANY FRIENDLY FLAG ON THE TACTICAL MAP TO CHOOSE YOUR DEPLOYMENT POINT!"
    };
    const size_t idx = static_cast<size_t>(std::max(0.0f, time_sec) / 4.5f) % (sizeof(kTips) / sizeof(kTips[0]));
    return kTips[idx];
}

} // namespace

// ============================================================================
// MenuSystem::Impl
// ============================================================================
struct MenuSystem::Impl {
    AppScreen screen = AppScreen::MainMenu;
    AppScreen last_ctx_screen = AppScreen::MainMenu;
    bool has_synced_ctx = false;
    AppScreen options_return_screen = AppScreen::MainMenu;
    TcMenu tc;
    TcFront front;
    bool on_tc = false;

    MatchConfig match;
    MatchConfig loading; // for the loading screen; of a server before it has said what it plays
    OptionsState options;
    DeployRequest deploy;

    // Singleplayer Setup UI state
    int32_t mod_filter = 0; // 0 = ALL, 1 = AIX2, 2 = tc2, 3 = TC
    int32_t map_scroll = 0;
    bool sp_auto_scrolled = false;

    // UI Scale context tracking (avoids treating 1.0f as a magic sentinel)
    float last_ctx_user_scale = 1.0f;
    bool has_last_ctx_user_scale = false;

    // Server Browser UI state
    std::string direct_ip = "127.0.0.1:17567";
    bool ip_focused = false;
    int32_t selected_server_idx = -1;
    int32_t server_scroll = 0;
    float last_refresh_time = -10.0f;

    // Double-click tracking
    float last_click_time = -10.0f;
    int32_t last_click_tag = -1;

    bool CheckDoubleClick(float now_sec, int32_t tag) {
        bool dbl = (tag == last_click_tag) && ((now_sec - last_click_time) <= 0.40f);
        last_click_time = now_sec;
        last_click_tag = tag;
        return dbl;
    }

    MenuAction BuildMainMenu(const MenuContext& ctx, const UiMouseInput& mouse, UiDrawList& dl, float W, float H, float S);
    MenuAction BuildSingleplayerSetup(const MenuContext& ctx, const UiMouseInput& mouse, UiDrawList& dl, float W, float H, float S);
    MenuAction BuildServerBrowser(const MenuContext& ctx, const UiMouseInput& mouse, UiDrawList& dl, float W, float H, float S);
    MenuAction BuildOptions(const MenuContext& ctx, const UiMouseInput& mouse, UiDrawList& dl, float W, float H, float S);
    MenuAction BuildLoading(const MenuContext& ctx, const UiMouseInput& mouse, UiDrawList& dl, float W, float H, float S);
    MenuAction BuildDeployScreen(const MenuContext& ctx, const UiMouseInput& mouse, UiDrawList& dl, float W, float H, float S);
    MenuAction BuildPlayingOverlay(const MenuContext& ctx, const UiMouseInput& mouse, UiDrawList& dl, float W, float H, float S);
    MenuAction BuildPauseMenu(const MenuContext& ctx, const UiMouseInput& mouse, UiDrawList& dl, float W, float H, float S);
    MenuAction BuildDeathCam(const MenuContext& ctx, const UiMouseInput& mouse, UiDrawList& dl, float W, float H, float S);
    MenuAction BuildRoundEnd(const MenuContext& ctx, const UiMouseInput& mouse, UiDrawList& dl, float W, float H, float S);

    void DrawScoreboard(const MenuContext& ctx, UiDrawList& dl, float W, float H, float S);
    void DrawStatusBanner(const MenuContext& ctx, UiDrawList& dl, float W, float H, float S);
};

// ============================================================================
// 1. MainMenu (Over Live 3D Wake Island Battle!)
// ============================================================================
MenuAction MenuSystem::Impl::BuildMainMenu(
    const MenuContext& ctx, const UiMouseInput& mouse, UiDrawList& dl, float W, float H, float S_in)
{
    const float S = std::min(S_in, std::min((W - 36.0f) / 1180.0f, (H - 24.0f) / 620.0f));
    MenuAction act;
    dl.draw_ingame_hud = false;
    dl.show_cursor = true;

    // Smooth 24-strip left-side tactical vignette gradient (zero hard vertical seam!)
    const float grad_w = std::min(W * 0.56f, 640.0f * S);
    constexpr int kGradStrips = 24;
    const float strip_w = grad_w / static_cast<float>(kGradStrips);
    for (int gi = 0; gi < kGradStrips; ++gi) {
        const float t = (static_cast<float>(gi) + 0.5f) / static_cast<float>(kGradStrips);
        const float a = 0.76f * (1.0f - t) * (1.0f - t);
        dl.add_rect(static_cast<float>(gi) * strip_w, 0.0f, strip_w + 0.5f, H, {0.015f, 0.030f, 0.052f, a});
    }
    // Top and bottom subtle cinematic letterbox bars
    dl.add_rect(0.0f, 0.0f, W, 44.0f * S, {0.025f, 0.04f, 0.06f, 0.78f});
    dl.add_rect(0.0f, 44.0f * S, W, 1.5f, WithAlpha(kGold, 0.55f));

    // Top live telemetry strip
    {
        char top_l[160];
        if (ctx.frame) {
            std::snprintf(top_l, sizeof(top_l),
                TURNCOAT_PRODUCT_NAME_UPPER " v2  //  LIVE 3D BACKGROUND: %s  |  %u SOLDIERS ACTIVE (US %u vs %u OPFOR)",
                PrettyMapName(ctx.frame->stats.map_name.empty() ? match.map_name : ctx.frame->stats.map_name).c_str(),
                static_cast<uint32_t>(ctx.frame->soldiers.size()),
                ctx.frame->stats.team1_alive,
                ctx.frame->stats.team2_alive);
        } else {
            std::snprintf(top_l, sizeof(top_l), TURNCOAT_PRODUCT_NAME_UPPER " v2  //  64-BIT DIRECTX HDR WAR ENGINE");
        }
        const float ts = 1.04f * S;
        dl.add_text(22.0f * S, (44.0f * S - 8.0f * ts) * 0.5f, ts, FitText(top_l, W - 260.0f * S, ts), kTextMuted, true);

        if (ctx.frame && ctx.frame->stats.fps > 1.0f) {
            char fps_s[64];
            std::snprintf(fps_s, sizeof(fps_s), "RTX 4090 %.0f FPS", ctx.frame->stats.fps);
            const float fw = TextWidth(fps_s, ts);
            dl.add_text(W - fw - 22.0f * S, (44.0f * S - 8.0f * ts) * 0.5f, ts, fps_s, kGoldBright, true);
        }
    }

    // Project title header (the project's own name — see core/branding.h; never a commercial game's title)
    const float lx = 44.0f * S;
    const float ty = 64.0f * S;
    {
        const float title_scale = 2.45f * S;
        dl.add_rect(lx - 14.0f * S, ty - 4.0f * S, 6.0f * S, 114.0f * S, kGold);
        dl.add_text(lx, ty, title_scale, TURNCOAT_PRODUCT_NAME_UPPER, kTextPrimary, true);

        // Glowing gold badge
        const float badge_x = lx + TextWidth(TURNCOAT_PRODUCT_NAME_UPPER, title_scale) + 14.0f * S;
        const float badge_w = 96.0f * S;
        const float badge_h = 28.0f * S;
        dl.add_rect(badge_x, ty, badge_w, badge_h, kGold);
        dl.add_rect_outline(badge_x, ty, badge_w, badge_h, 1.5f, {1.0f, 0.95f, 0.65f, 1.0f});
        const float ns = 1.42f * S;
        dl.add_text(badge_x + (badge_w - TextWidth(TURNCOAT_PRODUCT_BADGE, ns)) * 0.5f,
                    ty + (badge_h - 8.0f * ns) * 0.5f,
                    ns, TURNCOAT_PRODUCT_BADGE, kTextDark, false);

        dl.add_text(lx, ty + 32.0f * S, 1.12f * S, "REBORN // 4,000-SOLDIER 64-BIT WAR ENGINE", kGoldBright, true);
        dl.add_text(lx, ty + 52.0f * S, 0.96f * S, "DIRECTX HDR  |  32-THREAD AI  |  DEDICATED UDP MULTIPLAYER", kTextMuted, true);

        // Legal notice: unofficial, bring-your-own-game
        const float ds = 0.82f * S;
        const float dmax = std::max(200.0f * S, W - lx - 380.0f * S);
        dl.add_text(lx, ty + 72.0f * S, ds, FitText(TURNCOAT_DISCLAIMER_UPPER, dmax, ds), kTextMuted, true);
        dl.add_text(lx, ty + 86.0f * S, ds, FitText(TURNCOAT_REQUIRES_UPPER, dmax, ds), kTextMuted, true);
    }

    // Left Tactical Navigation Column (crisp ~25% button text height ratio, zero overflow!)
    const float btn_w = std::min(460.0f * S, W * 0.44f);
    const float btn_h = 48.0f * S;
    const float btn_gap = 10.0f * S;
    float by = 196.0f * S;
    const float bts = 1.52f * S;

    if (DrawButton(dl, mouse, lx, by, btn_w, btn_h, "SINGLEPLAYER / INSTANT WAR", bts, BtnStyle::Normal, true)) {
        screen = AppScreen::SingleplayerSetup;
    }
    by += btn_h + btn_gap;

    if (DrawButton(dl, mouse, lx, by, btn_w, btn_h, "MULTIPLAYER (JOIN SERVER)", bts, BtnStyle::Normal, true)) {
        screen = AppScreen::ServerBrowser;
        last_refresh_time = ctx.time_sec;
        act.type = MenuActionType::RefreshServers;
    }
    by += btn_h + btn_gap;

    if (DrawButton(dl, mouse, lx, by, btn_w, btn_h, "HOST DEDICATED SERVER", bts, BtnStyle::Normal, true)) {
        act.type = MenuActionType::HostDedicatedServer;
        act.match_config = match;
        act.auto_join_hosted = true;
    }
    by += btn_h + btn_gap;

    if (DrawButton(dl, mouse, lx, by, btn_w, btn_h, "OPTIONS", bts, BtnStyle::Normal, true)) {
        options_return_screen = AppScreen::MainMenu;
        screen = AppScreen::Options;
    }
    by += btn_h + btn_gap;

    if (DrawButton(dl, mouse, lx, by, btn_w, btn_h, "QUIT TO DESKTOP", bts, BtnStyle::Danger, true)) {
        act.type = MenuActionType::QuitApp;
    }

    // Right-side compact Live Battle Status Card (non-intrusive, lets 3D Wake Island breathe!)
    if (W >= 1000.0f) {
        const float cw = 340.0f * S;
        const float ch = 152.0f * S;
        const float cx = W - cw - 28.0f * S;
        const float cy = 66.0f * S;
        DrawTacticalPanel(dl, cx, cy, cw, ch, {0.035f, 0.058f, 0.088f, 0.78f}, kBorderDim, true);
        dl.add_text(cx + 12.0f * S, cy + 10.0f * S, 1.08f * S, "CURRENT BATTLE CONFIG", kGoldBright, true);
        dl.add_rect(cx + 10.0f * S, cy + 29.0f * S, cw - 20.0f * S, 1.0f, kBorderDim);

        char l1[96], l2[96], l3[96], l4[96];
        std::snprintf(l1, sizeof(l1), "MAP:  %s", PrettyMapName(match.map_name).c_str());
        std::snprintf(l2, sizeof(l2), "MOD:  %s  |  %s", ToUpper(match.mod_name).c_str(), GameModeName(match.mode));
        std::snprintf(l3, sizeof(l3), "BOTS: %u (%u%% US / %u%% OPFOR)",
                      match.bot_count, match.team1_ratio_pct, 100u - std::min(match.team1_ratio_pct, 100u));
        std::snprintf(l4, sizeof(l4), "WX:   %s | UDP %u", MatchWeatherName(match), match.port);

        const float cs = 0.96f * S;
        dl.add_text(cx + 12.0f * S, cy + 38.0f * S, cs, FitText(l1, cw - 24.0f * S, cs), kTextPrimary, true);
        dl.add_text(cx + 12.0f * S, cy + 62.0f * S, cs, FitText(l2, cw - 24.0f * S, cs), kTeam1Cyan, true);
        dl.add_text(cx + 12.0f * S, cy + 86.0f * S, cs, FitText(l3, cw - 24.0f * S, cs), kTextMuted, true);
        dl.add_text(cx + 12.0f * S, cy + 110.0f * S, cs, FitText(l4, cw - 24.0f * S, cs), kTextMuted, true);
    }

    // Bottom Quick-Launch Strip
    {
        const float bar_h = 76.0f * S;
        const float bar_y = H - bar_h - 14.0f * S;
        const float bar_x = 24.0f * S;
        const float bar_w = W - 48.0f * S;
        DrawTacticalPanel(dl, bar_x, bar_y, bar_w, bar_h, {0.035f, 0.055f, 0.085f, 0.88f}, kBorderSteel, true);

        const float qlabel_w = 172.0f * S;
        dl.add_rect(bar_x, bar_y, 5.0f, bar_h, kGold);
        dl.add_text(bar_x + 14.0f * S, bar_y + 18.0f * S, 1.14f * S, "QUICK PLAY", kGoldBright, true);
        dl.add_text(bar_x + 14.0f * S, bar_y + 42.0f * S, 0.90f * S, "1-CLICK DEPLOY", kTextMuted, true);

        const float qx0 = bar_x + qlabel_w;
        const float q_avail = bar_w - qlabel_w - 16.0f * S;
        const float q_gap = 12.0f * S;
        const float qw = (q_avail - q_gap * 2.0f) / 3.0f;
        const float qh = bar_h - 22.0f * S;
        const float qy = bar_y + 11.0f * S;
        const float qts = 1.48f * S;

        if (DrawButton(dl, mouse, qx0, qy, qw, qh, "CENTRAL TRANSIT (64 BOTS)", qts, BtnStyle::PrimaryCta)) {
            match.mod_name = "Turncoat";
            match.map_name = "tc_transit";
            match.mode = GameMode::Conquest;
            match.bot_count = 64;
            match.team1_ratio_pct = 50;
            act.type = MenuActionType::LaunchSingleplayer;
            act.match_config = match;
        }
        if (DrawButton(dl, mouse, qx0 + qw + q_gap, qy, qw, qh, "CENTRAL TRANSIT (250 BOTS)", qts, BtnStyle::Danger)) {
            match.mod_name = "Turncoat";
            match.map_name = "tc_transit";
            match.mode = GameMode::Conquest;
            match.bot_count = 250;
            match.team1_ratio_pct = 50;
            act.type = MenuActionType::LaunchSingleplayer;
            act.match_config = match;
        }
        if (DrawButton(dl, mouse, qx0 + (qw + q_gap) * 2.0f, qy, qw, qh, "CENTRAL TRANSIT (1000 BOTS)", qts, BtnStyle::Normal)) {
            match.mod_name = "Turncoat";
            match.map_name = "tc_transit";
            match.mode = GameMode::Conquest;
            match.bot_count = 1000;
            match.team1_ratio_pct = 50;
            act.type = MenuActionType::LaunchSingleplayer;
            act.match_config = match;
        }
    }

    DrawStatusBanner(ctx, dl, W, H, S_in);
    return act;
}

// ============================================================================
// 2. SingleplayerSetup (Real Map Catalog, Mod Filter, Mode, Bots, Balance)
// ============================================================================
MenuAction MenuSystem::Impl::BuildSingleplayerSetup(
    const MenuContext& ctx, const UiMouseInput& mouse, UiDrawList& dl, float W, float H, float S_in)
{
    const float S = std::min(S_in, std::min((W - 36.0f) / 1180.0f, (H - 28.0f) / 650.0f));
    MenuAction act;
    dl.draw_ingame_hud = false;
    dl.show_cursor = true;

    if (mouse.escape) {
        screen = AppScreen::MainMenu;
        return act;
    }

    dl.add_rect(0.0f, 0.0f, W, H, {0.02f, 0.03f, 0.05f, 0.56f});

    const float pw = 1180.0f * S;
    const float ph = 650.0f * S;
    const float px = (W - pw) * 0.5f;
    const float py = (H - ph) * 0.5f;

    DrawTacticalPanel(dl, px, py, pw, ph, kPanelBg, kBorderSteel, true);
    const float hdr_h = 46.0f * S;
    DrawPanelHeader(dl, px, py, pw, hdr_h, "SINGLEPLAYER // INSTANT WAR SETUP", "SELECT MAP & BATTLE PARAMETERS", S);

    const float pad = 16.0f * S;
    const float bot_h = 56.0f * S;
    const float body_y = py + hdr_h + pad;
    const float body_h = ph - hdr_h - bot_h - pad * 2.5f;

    const float left_w = pw * 0.46f - pad * 1.2f;
    const float right_x = px + pad + left_w + pad;
    const float right_w = (px + pw - pad) - right_x;

    // ---- LEFT COLUMN: Mod Filter + Scrollable Real Installed Map List ----
    {
        const float lx = px + pad;
        DrawTacticalPanel(dl, lx, body_y, left_w, body_h, kPanelBgDeep, kBorderDim, false);

        // Mod filter toggle buttons (ALL MODS | AIX2 | TC2 | TC)
        const float mf_y = body_y + 10.0f * S;
        const float mf_h = 34.0f * S;
        const float mf_gap = 6.0f * S;
        const float mf_w = (left_w - 20.0f * S - mf_gap * 3.0f) / 4.0f;
        const char* mod_labels[4] = {"ALL MODS", "AIX2", "TC2", "TC"};
        for (int i = 0; i < 4; ++i) {
            if (DrawButton(dl, mouse, lx + 10.0f * S + static_cast<float>(i) * (mf_w + mf_gap),
                           mf_y, mf_w, mf_h, mod_labels[i], 1.16f * S,
                           mod_filter == i ? BtnStyle::Selected : BtnStyle::Subtle))
            {
                mod_filter = i;
                map_scroll = 0;
            }
        }

        const auto& src_maps = (ctx.maps && !ctx.maps->empty()) ? *ctx.maps : FallbackMapCatalog();
        if (!sp_auto_scrolled) {
            if (EqualsIgnoreCase(match.mod_name, "TC")) {
                mod_filter = 3;
            }
        }

        // Gather filtered maps from real ScanInstalledMaps catalog (or fallback)
        std::vector<const MapCatalogEntry*> filtered;
        filtered.reserve(src_maps.size());
        for (const auto& m : src_maps) {
            if (mod_filter == 1 && !EqualsIgnoreCase(m.mod_name, "AIX2")) continue;
            if (mod_filter == 2 && !EqualsIgnoreCase(m.mod_name, "tc2")) continue;
            if (mod_filter == 3 && !m.is_tc && !EqualsIgnoreCase(m.mod_name, "TC")) continue;
            filtered.push_back(&m);
        }

        // List header
        const float lh_y = mf_y + mf_h + 10.0f * S;
        char cnt_buf[64];
        std::snprintf(cnt_buf, sizeof(cnt_buf), "INSTALLED MAPS (%zu)", filtered.size());
        dl.add_text(lx + 12.0f * S, lh_y, 1.04f * S, cnt_buf, kGoldBright, true);

        const float list_y = lh_y + 22.0f * S;
        const float list_h = (body_y + body_h - 10.0f * S) - list_y;
        const float scroll_w = 26.0f * S;
        const float row_w = left_w - 20.0f * S - scroll_w - 4.0f * S;
        const float row_h = 38.0f * S;
        const int32_t visible_rows = std::max(1, static_cast<int32_t>(list_h / row_h));
        const int32_t max_scroll = std::max(0, static_cast<int32_t>(filtered.size()) - visible_rows);

        // Auto-scroll on first entry so the currently active map (or TC Metro) is visible immediately
        if (!sp_auto_scrolled) {
            sp_auto_scrolled = true;
            for (int32_t i = 0; i < static_cast<int32_t>(filtered.size()); ++i) {
                const auto* e = filtered[static_cast<size_t>(i)];
                if (EqualsIgnoreCase(e->map_name, match.map_name) &&
                    EqualsIgnoreCase(e->mod_name, match.mod_name)) {
                    if (i < map_scroll || i >= map_scroll + visible_rows) {
                        map_scroll = std::max(0, i - visible_rows / 2);
                    }
                    break;
                }
            }
        }

        if (PointInRect(mouse.x, mouse.y, lx, list_y, left_w, list_h) && mouse.wheel_delta != 0) {
            map_scroll -= (mouse.wheel_delta > 0) ? 2 : -2;
        }
        map_scroll = clamp_val(map_scroll, 0, max_scroll);

        for (int32_t r = 0; r < visible_rows; ++r) {
            const int32_t idx = map_scroll + r;
            if (idx >= static_cast<int32_t>(filtered.size())) break;
            const auto* entry = filtered[static_cast<size_t>(idx)];
            const float ry = list_y + static_cast<float>(r) * row_h;
            const bool is_sel = EqualsIgnoreCase(match.map_name, entry->map_name) &&
                                EqualsIgnoreCase(match.mod_name, entry->mod_name);
            const bool hov = PointInRect(mouse.x, mouse.y, lx + 10.0f * S, ry, row_w, row_h - 3.0f * S);

            Vec4 rbg = is_sel ? kBtnSelected : (hov ? kBtnHover : ((r % 2 == 0) ? Vec4{0.055f, 0.088f, 0.125f, 0.85f} : Vec4{0.042f, 0.068f, 0.100f, 0.85f}));
            dl.add_rect(lx + 10.0f * S, ry, row_w, row_h - 3.0f * S, rbg);
            if (is_sel || hov) {
                dl.add_rect_outline(lx + 10.0f * S, ry, row_w, row_h - 3.0f * S, 1.3f, is_sel ? kGoldBright : kGold);
            }
            if (is_sel) {
                dl.add_rect(lx + 10.0f * S, ry, 4.0f * S, row_h - 3.0f * S, kGoldBright);
            }

            // Mod pill
            const bool is_tc = entry->is_tc || EqualsIgnoreCase(entry->mod_name, "TC");
            const bool is_aix = EqualsIgnoreCase(entry->mod_name, "AIX2");
            const float mod_w = 56.0f * S;
            const Vec4 mod_bg = is_tc
                ? Vec4{0.10f, 0.44f, 0.68f, 0.96f}
                : (is_aix ? Vec4{0.58f, 0.42f, 0.08f, 0.92f} : Vec4{0.10f, 0.36f, 0.56f, 0.92f});
            dl.add_rect(lx + 17.0f * S, ry + 6.0f * S, mod_w, row_h - 15.0f * S, mod_bg);
            const float ms = 0.90f * S;
            std::string mtag = is_tc ? "TC" : ToUpper(entry->mod_name);
            dl.add_text(lx + 17.0f * S + (mod_w - TextWidth(mtag, ms)) * 0.5f,
                        ry + (row_h - 3.0f * S - 8.0f * ms) * 0.5f, ms, mtag, kTextPrimary, false);

            // Map name
            const float ns = 1.02f * S;
            const float qtr_w = entry->has_qtr ? 44.0f * S : 0.0f;
            std::string mname = FitText(PrettyMapName(entry->map_name), row_w - mod_w - qtr_w - 28.0f * S, ns);
            dl.add_text(lx + 24.0f * S + mod_w, ry + (row_h - 3.0f * S - 8.0f * ns) * 0.5f,
                        ns, mname, is_sel ? kGoldBright : kTextPrimary, true);

            if (entry->has_qtr) {
                const float nvs = 0.86f * S;
                dl.add_text(lx + 10.0f * S + row_w - TextWidth("NAV", nvs) - 8.0f * S,
                            ry + (row_h - 3.0f * S - 8.0f * nvs) * 0.5f,
                            nvs, "NAV", {0.35f, 0.92f, 0.52f, 0.92f}, true);
            }

            if (hov && mouse.lmb_clicked) {
                match.mod_name = entry->mod_name;
                match.map_name = entry->map_name;
            }
        }

        // Scroll buttons & track
        const float sx = lx + left_w - 10.0f * S - scroll_w;
        const float sbtn_h = 26.0f * S;
        if (DrawButton(dl, mouse, sx, list_y, scroll_w, sbtn_h, "^", 1.05f * S, BtnStyle::Subtle, false, map_scroll > 0)) {
            map_scroll = std::max(0, map_scroll - 3);
        }
        if (DrawButton(dl, mouse, sx, list_y + list_h - sbtn_h, scroll_w, sbtn_h, "v", 1.05f * S, BtnStyle::Subtle, false, map_scroll < max_scroll)) {
            map_scroll = std::min(max_scroll, map_scroll + 3);
        }
        const float track_y = list_y + sbtn_h + 3.0f * S;
        const float track_h = std::max(10.0f, list_h - sbtn_h * 2.0f - 6.0f * S);
        dl.add_rect(sx + 4.0f * S, track_y, scroll_w - 8.0f * S, track_h, {0.08f, 0.12f, 0.16f, 0.90f});
        if (max_scroll > 0) {
            float frac = static_cast<float>(map_scroll) / static_cast<float>(max_scroll);
            float thumb_h = std::max(20.0f * S, track_h * (static_cast<float>(visible_rows) / static_cast<float>(filtered.size())));
            float thumb_y = track_y + frac * (track_h - thumb_h);
            dl.add_rect(sx + 4.0f * S, thumb_y, scroll_w - 8.0f * S, thumb_h, kGold);
        }
    }

    // ---- RIGHT COLUMN: Game Mode, Bot Count, Team Balance, Weather & Briefing ----
    {
        DrawTacticalPanel(dl, right_x, body_y, right_w, body_h, kPanelBgDeep, kBorderDim, false);
        float cy = body_y + 12.0f * S;
        const float rx = right_x + 14.0f * S;
        const float rw = right_w - 28.0f * S;

        // 1. Game Mode; the small ones are laid out on TC maps only
        dl.add_text(rx, cy, 1.04f * S, "GAME MODE", kGoldBright, true);
        cy += 16.0f * S;
        {
            const float gap = 6.0f * S;
            const float bh = 36.0f * S;
            const bool tc_map = IsTcMap(match);
            std::vector<GameMode> modes = tc_map
                ? std::vector<GameMode>{GameMode::Conquest, GameMode::Domination, GameMode::Rush, GameMode::SquadRush, GameMode::TeamDeathmatch, GameMode::SquadDeathmatch, GameMode::GunMaster, GameMode::ZombieHorde}
                : std::vector<GameMode>{GameMode::Conquest, GameMode::Rush, GameMode::Coop, GameMode::ZombieHorde};
            std::erase_if(modes, [&](GameMode m) { return ModeOnMap(match.map_name, m) != m; });
            match.mode = ModeOnMap(match.map_name, match.mode);
            const float bw = (rw - gap * static_cast<float>(modes.size() - 1u)) / static_cast<float>(modes.size());
            for (size_t i = 0u; i < modes.size(); ++i) {
                const bool sel = (match.mode == modes[i]);
                const char* name = modes[i] == GameMode::TeamDeathmatch ? "TEAM DM" : modes[i] == GameMode::SquadDeathmatch ? "SQUAD DM"
                    : tc_map && modes[i] == GameMode::ZombieHorde ? "HORDE" : GameModeName(modes[i]);
                if (DrawButton(dl, mouse, rx + static_cast<float>(i) * (bw + gap), cy, bw, bh,
                               name, 1.24f * S, sel ? BtnStyle::Selected : BtnStyle::Normal))
                {
                    match.mode = modes[i];
                    if (match.mode == GameMode::ZombieHorde) {
                        match.team1_ratio_pct = 10;
                    } else if (match.team1_ratio_pct == 10) {
                        match.team1_ratio_pct = 50;
                    }
                }
            }
            cy += bh + 12.0f * S;
        }

        // 2. Total Soldiers (Bot Count — includes 0 BOTS solo sandbox / proving ground mode!)
        dl.add_text(rx, cy, 1.04f * S, "TURNCOAT SCALE (TOTAL SOLDIERS)", kGoldBright, true);
        cy += 16.0f * S;
        {
            // TC's own numbers on its maps, then the big battles
            const std::array<uint32_t, 6> counts = IsTcMap(match) ? std::array<uint32_t, 6>{0, 32, 64, 250, 1000, 2000}
                                                                    : std::array<uint32_t, 6>{0, 250, 1000, 2000, 4000, 10000};
            const float gap = 7.0f * S;
            const float bw = (rw - gap * 2.0f) / 3.0f;
            const float bh = 36.0f * S;
            for (int i = 0; i < 6; ++i) {
                const int col = i % 3;
                const int row = i / 3;
                char lbl[32];
                if (counts[i] == 0u) {
                    std::snprintf(lbl, sizeof(lbl), "0 BOTS (TEST)");
                } else {
                    std::snprintf(lbl, sizeof(lbl), "%u BOTS", counts[i]);
                }
                const bool sel = (match.bot_count == counts[i]);
                if (DrawButton(dl, mouse, rx + static_cast<float>(col) * (bw + gap),
                               cy + static_cast<float>(row) * (bh + gap),
                               bw, bh, lbl, (counts[i] == 0u ? 1.20f : 1.28f) * S,
                               sel ? BtnStyle::Selected : BtnStyle::Normal))
                {
                    match.bot_count = counts[i];
                }
            }
            cy += bh * 2.0f + gap + 12.0f * S;
        }

        // 3. Team Balance
        dl.add_text(rx, cy, 1.04f * S, "TEAM BALANCE (US/AIX vs OPFOR)", kGoldBright, true);
        cy += 16.0f * S;
        {
            const uint32_t ratios[3] = {50, 75, 10};
            const char* labels[3] = {"50 / 50 EVEN", "75 / 25 US ADV", "10 / 90 HORDE"};
            const float gap = 8.0f * S;
            const float bw = (rw - gap * 2.0f) / 3.0f;
            const float bh = 36.0f * S;
            for (int i = 0; i < 3; ++i) {
                const bool sel = (match.team1_ratio_pct == ratios[i]);
                if (DrawButton(dl, mouse, rx + static_cast<float>(i) * (bw + gap), cy, bw, bh,
                               labels[i], 1.24f * S, sel ? BtnStyle::Selected : BtnStyle::Normal))
                {
                    match.team1_ratio_pct = ratios[i];
                }
            }
            cy += bh + 12.0f * S;
        }

        // 4. Weather / Time-of-Day Preset Selector
        dl.add_text(rx, cy, 1.04f * S, "WEATHER / TIME", kGoldBright, true);
        {
            const std::string hint = "[F6 CYCLE IN-GAME]";
            const float hs = 0.88f * S;
            dl.add_text(rx + rw - TextWidth(hint, hs), cy + 1.5f * S, hs, hint, kTextMuted, true);
        }
        cy += 16.0f * S;
        {
            const float bh = 38.0f * S;
            char wlbl[96];
            std::snprintf(wlbl, sizeof(wlbl), "WEATHER / TIME: %s  [CYCLE >]", MatchWeatherName(match));
            if (DrawButton(dl, mouse, rx, cy, rw, bh, wlbl, 1.32f * S, BtnStyle::Selected, true)) {
                CycleWeather(match);
            }
            Vec4 wcol = {0.98f, 0.90f, 0.45f, 1.0f}; // TropicalNoon
            if (HasOwnLight(match) && !match.weather_chosen) {
                wcol = {0.72f, 0.86f, 0.90f, 1.0f};
            } else if (match.weather == WeatherPreset::GoldenSunset) {
                wcol = {1.00f, 0.58f, 0.22f, 1.0f};
            } else if (match.weather == WeatherPreset::OvercastStorm) {
                wcol = {0.58f, 0.78f, 0.94f, 1.0f};
            } else if (match.weather == WeatherPreset::NightNvgOps) {
                wcol = {0.26f, 0.98f, 0.56f, 1.0f};
            }
            dl.add_rect(rx, cy, 6.0f * S, bh, wcol);
            cy += bh + 12.0f * S;
        }

        // 5. Mission Briefing Summary Box (with authentic TC Mode & Operation Metro Thumb Sprites!)
        const float sum_h = std::max(72.0f * S, (body_y + body_h - 12.0f * S) - cy);
        dl.add_rect(rx, cy, rw, sum_h, {0.032f, 0.052f, 0.080f, 0.95f});
        dl.add_rect_outline(rx, cy, rw, sum_h, 1.2f, kBorderDim);
        dl.add_rect(rx, cy, 4.0f, sum_h, kOliveAccent);

        float brief_text_w = rw - 24.0f * S;
        const bool is_metro_sel = EqualsIgnoreCase(match.map_name, "MP_Subway");
        if (sum_h >= 66.0f * S && is_metro_sel) {
            const float th_h = std::min(68.0f * S, sum_h - 14.0f * S);
            const float th_w = th_h * 1.75f;
            const float th_x = rx + rw - th_w - 10.0f * S;
            const float th_y = cy + (sum_h - th_h) * 0.5f;
            dl.add_sprite(th_x, th_y, th_w, th_h, TcUiSpriteId::LevelThumbMetro, {1.0f, 1.0f, 1.0f, 0.96f});
            dl.add_rect_outline(th_x, th_y, th_w, th_h, 1.0f, kBorderSteel);
            brief_text_w = (th_x - (rx + 12.0f * S)) - 10.0f * S;
        }
        const TcUiSpriteId mode_sid = IsRushMode(match.mode) ? TcUiSpriteId::ModeRush : TcUiSpriteId::ModeConquest;
        const float micon_sz = 24.0f * S;
        dl.add_sprite(rx + 12.0f * S, cy + 9.0f * S, micon_sz, micon_sz, mode_sid, kGoldBright);

        const uint32_t t1_cnt = (match.bot_count * match.team1_ratio_pct) / 100u;
        const uint32_t t2_cnt = match.bot_count - t1_cnt;
        int32_t t1_tix_est = 0, t2_tix_est = 0;
        ComputeProportionalTickets(match.bot_count, match.mode, match.team1_ratio_pct, t1_tix_est, t2_tix_est);
        char b0[128], b1[128], b2[128];
        std::snprintf(b0, sizeof(b0), "OPERATION: %s [%s]  |  %s",
                      PrettyMapName(match.map_name).c_str(),
                      ToUpper(match.mod_name).c_str(),
                      MatchWeatherName(match));
        if (match.bot_count == 0u) {
            std::snprintf(b1, sizeof(b1), "SANDBOX TEST MODE: 0 BOTS  |  FREE FLIGHT + VEHICLES + NO AI");
            std::snprintf(b2, sizeof(b2), "PRESS [F9] IN-GAME FOR 3-BAY DESTRUCTION LAB  |  [Q] REFILL AMMO");
        } else if (IsTcMap(match) && IsDeathmatchMode(match.mode)) {
            if (match.mode == GameMode::SquadDeathmatch) std::snprintf(b1, sizeof(b1), "%s: ALPHA, BRAVO, CHARLIE AND DELTA", GameModeName(match.mode));
            else std::snprintf(b1, sizeof(b1), "%s: %u US  vs  %u RU", GameModeName(match.mode), t1_cnt, t2_cnt);
            std::snprintf(b2, sizeof(b2), match.mode == GameMode::GunMaster ? "WHOEVER GETS THROUGH ALL WEAPONS FIRST WINS FOR THEIR TEAM" : "THE TEAM THAT REACHES THE KILL LIMIT FIRST WINS");
        } else if (IsRushMode(match.mode)) {
            std::snprintf(b1, sizeof(b1), "%s: %u ATTACKERS  vs  %u DEFENDERS  |  M-COM STATIONS", GameModeName(match.mode),
                          t1_cnt, t2_cnt);
            std::snprintf(b2, sizeof(b2), "ARM & DESTROY M-COM [A]/[B] STATIONS TO ADVANCE TO THE NEXT SECTOR");
        } else {
            std::snprintf(b1, sizeof(b1), "FORCES: %u US (%d TIX)  vs  %u OPFOR (%d TIX)  (%s)",
                          t1_cnt, t1_tix_est, t2_cnt, t2_tix_est, GameModeName(match.mode));
            std::snprintf(b2, sizeof(b2), "ASSETS: REAL TC2 TERRAIN, TC SOLDIERS/WEAPONS, [F9] DESTRUCTION LAB");
        }

        const float bs = 0.98f * S;
        dl.add_text(rx + 12.0f * S + micon_sz + 8.0f * S, cy + 14.0f * S, bs * 1.06f,
                    FitText(b0, std::max(60.0f, brief_text_w - micon_sz - 8.0f * S), bs * 1.06f), kGoldBright, true);
        dl.add_text(rx + 12.0f * S, cy + 38.0f * S, bs, FitText(b1, brief_text_w, bs), kTeam1Cyan, true);
        if (sum_h >= 68.0f * S) {
            dl.add_text(rx + 12.0f * S, cy + 58.0f * S, bs * 0.92f, FitText(b2, brief_text_w, bs * 0.92f), kTextMuted, true);
        }
        // Combined-arms vehicle icons strip along briefing box bottom
        if (sum_h >= 82.0f * S) {
            const TcUiSpriteId veh_ids[6] = {
                TcUiSpriteId::VehMbt, TcUiSpriteId::VehIfv, TcUiSpriteId::VehJet,
                TcUiSpriteId::VehAttackHeli, TcUiSpriteId::VehScoutHeli, TcUiSpriteId::VehMobileAa
            };
            const float v_sz = 18.0f * S;
            const float v_y = cy + sum_h - v_sz - 6.0f * S;
            float v_x = rx + 12.0f * S;
            for (int vi = 0; vi < 6; ++vi) {
                dl.add_sprite(v_x, v_y, v_sz * 1.35f, v_sz, veh_ids[vi], kTcIceCyanBright, static_cast<uint8_t>(vi));
                v_x += v_sz * 1.35f + 6.0f * S;
            }
        }
    }

    // ---- BOTTOM ACTION BAR ----
    {
        const float by = py + ph - bot_h - 8.0f * S;
        const float bh = 46.0f * S;
        if (DrawButton(dl, mouse, px + pad, by, 175.0f * S, bh, "< BACK", 1.48f * S, BtnStyle::Normal)) {
            screen = AppScreen::MainMenu;
        }
        if (DrawButton(dl, mouse, px + pw - pad - 520.0f * S, by, 238.0f * S, bh, "HOST AS SERVER", 1.48f * S, BtnStyle::Normal)) {
            act.type = MenuActionType::HostDedicatedServer;
            act.match_config = match;
            act.auto_join_hosted = true;
        }
        if (DrawButton(dl, mouse, px + pw - pad - 268.0f * S, by, 268.0f * S, bh, "LAUNCH BATTLE >", 1.52f * S, BtnStyle::PrimaryCta) || mouse.enter) {
            act.type = MenuActionType::LaunchSingleplayer;
            act.match_config = match;
        }
    }

    DrawStatusBanner(ctx, dl, W, H, S_in);
    return act;
}

// ============================================================================
// 3. ServerBrowser (Multiplayer LAN Discovery, Direct IP & Host Dedicated)
// ============================================================================
MenuAction MenuSystem::Impl::BuildServerBrowser(
    const MenuContext& ctx, const UiMouseInput& mouse, UiDrawList& dl, float W, float H, float S_in)
{
    const float S = std::min(S_in, std::min((W - 36.0f) / 1200.0f, (H - 28.0f) / 650.0f));
    MenuAction act;
    dl.draw_ingame_hud = false;
    dl.show_cursor = true;

    if (mouse.escape) {
        ip_focused = false;
        screen = AppScreen::MainMenu;
        return act;
    }

    dl.add_rect(0.0f, 0.0f, W, H, {0.02f, 0.03f, 0.05f, 0.58f});

    const float pw = 1200.0f * S;
    const float ph = 650.0f * S;
    const float px = (W - pw) * 0.5f;
    const float py = (H - ph) * 0.5f;

    DrawTacticalPanel(dl, px, py, pw, ph, kPanelBg, kBorderSteel, true);
    const float hdr_h = 46.0f * S;
    DrawPanelHeader(dl, px, py, pw, hdr_h, "MULTIPLAYER // SERVER BROWSER", "UDP LAN DISCOVERY & DIRECT IP", S);

    const float pad = 16.0f * S;
    const float tb_y = py + hdr_h + 12.0f * S;
    const float tb_h = 42.0f * S;

    // ---- TOP TOOLBAR: REFRESH LAN + DIRECT IP BOX + CONNECT IP ----
    {
        const float ref_w = 196.0f * S;
        if (DrawButton(dl, mouse, px + pad, tb_y, ref_w, tb_h, "REFRESH LAN", 1.38f * S, BtnStyle::Normal)) {
            last_refresh_time = ctx.time_sec;
            act.type = MenuActionType::RefreshServers;
        }

        // Scanning pulse indicator
        const float since_ref = ctx.time_sec - last_refresh_time;
        if (since_ref >= 0.0f && since_ref < 2.2f) {
            const float pulse = 0.5f + 0.5f * std::sin(ctx.time_sec * 10.0f);
            dl.add_text(px + pad + ref_w + 12.0f * S, tb_y + 15.0f * S, 0.96f * S, "SCANNING LAN...", WithAlpha(kGoldBright, 0.55f + 0.45f * pulse), true);
        }

        // Direct IP input box + CONNECT IP button on the right
        const float conn_w = 176.0f * S;
        const float ip_w = std::min(280.0f * S, pw * 0.25f);
        const float lbl_w = 114.0f * S;
        const float conn_x = px + pw - pad - conn_w;
        const float ip_x = conn_x - ip_w - 8.0f * S;
        const float lbl_x = ip_x - lbl_w - 4.0f * S;

        dl.add_text(lbl_x, tb_y + (tb_h - 8.0f * 1.00f * S) * 0.5f, 1.00f * S, "DIRECT IP:", kTextMuted, true);

        const bool ip_hov = PointInRect(mouse.x, mouse.y, ip_x, tb_y, ip_w, tb_h);
        if (mouse.lmb_clicked) {
            ip_focused = ip_hov;
        }

        if (ip_focused) {
            if (mouse.backspace && !direct_ip.empty()) {
                direct_ip.pop_back();
            }
            if (mouse.typed_char >= 32 && mouse.typed_char <= 126 && direct_ip.size() < 48) {
                char c = mouse.typed_char;
                if (std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == ':' || c == '-') {
                    direct_ip.push_back(c);
                }
            }
        }

        dl.add_rect(ip_x, tb_y, ip_w, tb_h, ip_focused ? Vec4{0.06f, 0.11f, 0.17f, 0.98f} : Vec4{0.035f, 0.055f, 0.085f, 0.95f});
        dl.add_rect_outline(ip_x, tb_y, ip_w, tb_h, ip_focused ? 1.8f : 1.2f, ip_focused ? kGoldBright : kBorderSteel);

        std::string ip_disp = direct_ip;
        if (ip_focused && (static_cast<int>(ctx.time_sec * 2.2f) % 2 == 0)) {
            ip_disp.push_back('_');
        }
        const float ips = 1.04f * S;
        dl.add_text(ip_x + 10.0f * S, tb_y + (tb_h - 8.0f * ips) * 0.5f, ips, FitText(ip_disp, ip_w - 20.0f * S, ips), kTextPrimary, true);

        const bool trigger_direct = DrawButton(dl, mouse, conn_x, tb_y, conn_w, tb_h, "CONNECT IP", 1.38f * S, BtnStyle::Selected) ||
                                    (ip_focused && mouse.enter);
        if (trigger_direct) {
            ParseHostPort(direct_ip, act.target_ip, act.target_port);
            act.type = MenuActionType::JoinServer;
        }
    }

    // ---- MAIN CLASSIC TC2 SERVER LIST TABLE ----
    const float tbl_x = px + pad;
    const float tbl_y = tb_y + tb_h + 12.0f * S;
    const float bot_h = 56.0f * S;
    const float tbl_w = pw - pad * 2.0f;
    const float tbl_h = (py + ph - bot_h - 14.0f * S) - tbl_y;

    DrawTacticalPanel(dl, tbl_x, tbl_y, tbl_w, tbl_h, kPanelBgDeep, kBorderDim, false);

    // 7 Column Layout: SERVER NAME | MAP | MOD | MODE | BOTS | PLAYERS | PING
    const float col_fracs[7] = {0.30f, 0.22f, 0.08f, 0.13f, 0.09f, 0.10f, 0.08f};
    const char* col_names[7] = {"SERVER NAME", "MAP", "MOD", "MODE", "BOTS", "PLAYERS", "PING"};
    float col_x[7];
    float col_w[7];
    {
        float acc = tbl_x + 8.0f * S;
        const float usable = tbl_w - 16.0f * S;
        for (int c = 0; c < 7; ++c) {
            col_x[c] = acc;
            col_w[c] = usable * col_fracs[c];
            acc += col_w[c];
        }
    }

    const float th_h = 34.0f * S;
    dl.add_rect(tbl_x + 1.0f, tbl_y + 1.0f, tbl_w - 2.0f, th_h, kHeaderBg);
    dl.add_rect(tbl_x + 1.0f, tbl_y + th_h, tbl_w - 2.0f, 1.5f, kBorderSteel);
    for (int c = 0; c < 7; ++c) {
        dl.add_text(col_x[c] + 4.0f * S, tbl_y + (th_h - 8.0f * 0.98f * S) * 0.5f, 0.98f * S, col_names[c], kGoldBright, true);
        if (c > 0) {
            dl.add_rect(col_x[c] - 2.0f, tbl_y + 4.0f, 1.0f, tbl_h - 8.0f, WithAlpha(kBorderDim, 0.45f));
        }
    }

    const size_t n_servers = ctx.servers ? ctx.servers->size() : 0;
    const float row_y0 = tbl_y + th_h + 4.0f * S;
    const float row_h = 38.0f * S;
    const int32_t max_vis = std::max(1, static_cast<int32_t>((tbl_h - th_h - 8.0f * S) / row_h));
    const int32_t max_scr = std::max(0, static_cast<int32_t>(n_servers) - max_vis);

    if (PointInRect(mouse.x, mouse.y, tbl_x, row_y0, tbl_w, tbl_h - th_h) && mouse.wheel_delta != 0) {
        server_scroll -= (mouse.wheel_delta > 0) ? 1 : -1;
    }
    server_scroll = clamp_val(server_scroll, 0, max_scr);

    if (n_servers == 0) {
        const float cy = tbl_y + tbl_h * 0.44f;
        const std::string m1 = "NO ACTIVE LAN SERVERS DETECTED YET";
        const std::string m2 = "CLICK 'REFRESH LAN', ENTER A DIRECT IP ABOVE, OR CLICK 'HOST LOCAL SERVER' TO START A 4,000-BOT SERVER!";
        const float s1 = 1.24f * S;
        const float s2 = 0.96f * S;
        dl.add_text(tbl_x + (tbl_w - TextWidth(m1, s1)) * 0.5f, cy, s1, m1, kGoldBright, true);
        std::string f2 = FitText(m2, tbl_w - 40.0f * S, s2);
        dl.add_text(tbl_x + (tbl_w - TextWidth(f2, s2)) * 0.5f, cy + 28.0f * S, s2, f2, kTextMuted, true);
    } else {
        if (selected_server_idx < 0 || selected_server_idx >= static_cast<int32_t>(n_servers)) {
            selected_server_idx = 0;
        }
        for (int32_t r = 0; r < max_vis; ++r) {
            const int32_t idx = server_scroll + r;
            if (idx >= static_cast<int32_t>(n_servers)) break;
            const auto& srv = (*ctx.servers)[static_cast<size_t>(idx)];
            const float ry = row_y0 + static_cast<float>(r) * row_h;
            const bool sel = (idx == selected_server_idx);
            const bool hov = PointInRect(mouse.x, mouse.y, tbl_x + 4.0f, ry, tbl_w - 8.0f, row_h - 3.0f);

            Vec4 bg = sel ? kBtnSelected : (hov ? kBtnHover : ((r % 2 == 0) ? Vec4{0.055f, 0.088f, 0.125f, 0.85f} : Vec4{0.042f, 0.068f, 0.100f, 0.85f}));
            dl.add_rect(tbl_x + 4.0f, ry, tbl_w - 8.0f, row_h - 3.0f, bg);
            if (sel || hov) {
                dl.add_rect_outline(tbl_x + 4.0f, ry, tbl_w - 8.0f, row_h - 3.0f, 1.3f, sel ? kGoldBright : kGold);
            }
            if (sel) {
                dl.add_rect(tbl_x + 4.0f, ry, 4.0f * S, row_h - 3.0f, kGoldBright);
            }

            const float rs = 0.98f * S;
            const float ty = ry + (row_h - 3.0f - 8.0f * rs) * 0.5f;

            char bots_s[32], ply_s[32], ping_s[32];
            std::snprintf(bots_s, sizeof(bots_s), "%u", srv.bot_count);
            std::snprintf(ply_s, sizeof(ply_s), "%u/%u", srv.human_count, srv.max_humans);
            std::snprintf(ping_s, sizeof(ping_s), "%.0fms", srv.ping_ms);

            Vec4 ping_col = (srv.ping_ms < 40.0f) ? Vec4{0.30f, 0.96f, 0.48f, 1.0f}
                          : ((srv.ping_ms < 100.0f) ? kGoldBright : kTeam2Red);

            dl.add_text(col_x[0] + 4.0f * S, ty, rs, FitText(srv.server_name.empty() ? TURNCOAT_PRODUCT_NAME_UPPER " SERVER" : srv.server_name, col_w[0] - 10.0f * S, rs), sel ? kGoldBright : kTextPrimary, true);
            dl.add_text(col_x[1] + 4.0f * S, ty, rs, FitText(PrettyMapName(srv.map_name), col_w[1] - 10.0f * S, rs), kTextPrimary, true);
            dl.add_text(col_x[2] + 4.0f * S, ty, rs, FitText(ToUpper(srv.mod_name), col_w[2] - 8.0f * S, rs), kTeam1Cyan, true);
            dl.add_text(col_x[3] + 4.0f * S, ty, rs, FitText(GameModeName(srv.mode), col_w[3] - 8.0f * S, rs), kTextMuted, true);
            dl.add_text(col_x[4] + 4.0f * S, ty, rs, bots_s, kGoldBright, true);
            dl.add_text(col_x[5] + 4.0f * S, ty, rs, ply_s, kTextPrimary, true);
            dl.add_text(col_x[6] + 4.0f * S, ty, rs, ping_s, ping_col, true);

            if (hov && mouse.lmb_clicked) {
                selected_server_idx = idx;
                char addr[96];
                std::snprintf(addr, sizeof(addr), "%s:%u", srv.host_ip.c_str(), srv.port);
                direct_ip = addr;
                if (CheckDoubleClick(ctx.time_sec, 1000 + idx)) {
                    act.type = MenuActionType::JoinServer;
                    act.target_ip = srv.host_ip;
                    act.target_port = srv.port;
                }
            }
        }
    }

    // ---- BOTTOM ACTION BAR ----
    {
        const float by = py + ph - bot_h - 6.0f * S;
        const float bh = 46.0f * S;

        if (DrawButton(dl, mouse, px + pad, by, 176.0f * S, bh, "< BACK", 1.46f * S, BtnStyle::Normal)) {
            ip_focused = false;
            screen = AppScreen::MainMenu;
        }

        const float host_w = 306.0f * S;
        if (DrawButton(dl, mouse, px + (pw - host_w) * 0.5f - 20.0f * S, by, host_w, bh, "HOST LOCAL SERVER", 1.46f * S, BtnStyle::Normal)) {
            act.type = MenuActionType::HostDedicatedServer;
            act.match_config = match;
            act.auto_join_hosted = true;
        }

        const bool has_valid_sel = (ctx.servers && selected_server_idx >= 0 &&
                                    selected_server_idx < static_cast<int32_t>(ctx.servers->size()));
        const float join_w = 256.0f * S;
        if (DrawButton(dl, mouse, px + pw - pad - join_w, by, join_w, bh, "JOIN SERVER >", 1.50f * S, BtnStyle::PrimaryCta)) {
            if (has_valid_sel) {
                const auto& srv = (*ctx.servers)[static_cast<size_t>(selected_server_idx)];
                act.target_ip = srv.host_ip;
                act.target_port = srv.port;
            } else {
                ParseHostPort(direct_ip, act.target_ip, act.target_port);
            }
            act.type = MenuActionType::JoinServer;
        }
    }

    DrawStatusBanner(ctx, dl, W, H, S_in);
    return act;
}

// ============================================================================
// 4. Options Screen (Graphics, Audio, Mouse + Flight Stick & Force Feedback)
// ============================================================================
MenuAction MenuSystem::Impl::BuildOptions(
    const MenuContext& ctx, const UiMouseInput& mouse, UiDrawList& dl, float W, float H, float S_in)
{
    const float S = std::min(S_in, std::min((W - 36.0f) / 1180.0f, (H - 28.0f) / 590.0f));
    MenuAction act;
    dl.draw_ingame_hud = (options_return_screen == AppScreen::PauseMenu);
    dl.show_cursor = true;

    if (mouse.escape) {
        screen = options_return_screen;
        return act;
    }

    dl.add_rect(0.0f, 0.0f, W, H, {0.02f, 0.03f, 0.05f, 0.65f});

    const float pw = 1180.0f * S;
    const float ph = 590.0f * S;
    const float px = (W - pw) * 0.5f;
    const float py = (H - ph) * 0.5f;

    DrawTacticalPanel(dl, px, py, pw, ph, kPanelBg, kBorderSteel, true);
    const float hdr_h = 46.0f * S;
    DrawPanelHeader(dl, px, py, pw, hdr_h, "SYSTEM OPTIONS", "GRAPHICS, AUDIO & FLIGHT STICK", S);

    const float pad = 16.0f * S;
    const float bot_h = 56.0f * S;
    const float body_y = py + hdr_h + 14.0f * S;
    const float body_h = ph - hdr_h - bot_h - 26.0f * S;
    const float col_gap = 14.0f * S;
    const float col_w = (pw - pad * 2.0f - col_gap) * 0.5f;
    const float left_x = px + pad;
    const float right_x = left_x + col_w + col_gap;
    const float sh_h = 34.0f * S;
    const float ipad = 14.0f * S;
    const float row_step = 56.0f * S;
    const float lbl_scale = 0.96f * S;
    bool changed = false;

    auto draw_slider_row = [&](float col_x, float& ry, const char* label,
                               float& val, float min_v, float max_v, float step,
                               const std::string& disp, const Vec4& fill_col) {
        const float lbl_x = col_x + ipad;
        const float ctrl_x = col_x + col_w * 0.39f;
        const float ctrl_w = (col_x + col_w - ipad) - ctrl_x;
        const float max_lbl_w = (ctrl_x - lbl_x) - 8.0f * S;

        const float btn_sz = 32.0f * S;
        dl.add_text(lbl_x, ry + (btn_sz - 8.0f * lbl_scale) * 0.5f, lbl_scale, FitText(label, max_lbl_w, lbl_scale), kTextPrimary, true);

        const float val_w = 56.0f * S;
        const float bar_x = ctrl_x + btn_sz + 6.0f * S;
        const float bar_w = std::max(40.0f * S, ctrl_w - btn_sz * 2.0f - val_w - 18.0f * S);
        const float bar_y = ry + 9.0f * S;
        const float bar_h = 14.0f * S;

        if (DrawButton(dl, mouse, ctrl_x, ry, btn_sz, btn_sz, "-", 1.15f * S, BtnStyle::Subtle)) {
            val = clamp_val(val - step, min_v, max_v);
            changed = true;
        }
        if (DrawButton(dl, mouse, bar_x + bar_w + 6.0f * S, ry, btn_sz, btn_sz, "+", 1.15f * S, BtnStyle::Subtle)) {
            val = clamp_val(val + step, min_v, max_v);
            changed = true;
        }

        // Clickable / draggable slider bar
        if (mouse.lmb_down && PointInRect(mouse.x, mouse.y, bar_x - 4.0f, ry, bar_w + 8.0f, btn_sz)) {
            float t = clamp_val((mouse.x - bar_x) / std::max(1.0f, bar_w), 0.0f, 1.0f);
            val = lerp(min_v, max_v, t);
            changed = true;
        }

        const float frac = clamp_val((val - min_v) / std::max(0.0001f, max_v - min_v), 0.0f, 1.0f);
        dl.add_rect(bar_x, bar_y, bar_w, bar_h, {0.06f, 0.09f, 0.13f, 0.95f});
        dl.add_rect(bar_x, bar_y, bar_w * frac, bar_h, fill_col);
        dl.add_rect_outline(bar_x, bar_y, bar_w, bar_h, 1.2f, kBorderSteel);
        dl.add_rect(bar_x + bar_w * frac - 3.0f * S, bar_y - 3.5f * S, 6.0f * S, bar_h + 7.0f * S, kGoldBright);

        dl.add_text(ctrl_x + ctrl_w - val_w + 6.0f * S, ry + (btn_sz - 8.0f * 1.02f * S) * 0.5f, 1.02f * S, disp, kGoldBright, true);
        ry += row_step;
    };

    // ---- LEFT CARD: GENERAL (GRAPHICS, AUDIO & MOUSE) ----
    {
        DrawTacticalPanel(dl, left_x, body_y, col_w, body_h, kPanelBgDeep, kBorderDim, false);
        dl.add_rect(left_x + 1.0f, body_y + 1.0f, col_w - 2.0f, sh_h, kHeaderBg);
        dl.add_rect(left_x + 1.0f, body_y + 1.0f, 4.0f, sh_h, kGold);
        dl.add_text(left_x + 12.0f * S, body_y + (sh_h - 8.0f * 1.08f * S) * 0.5f,
                    1.08f * S, "GRAPHICS, AUDIO & MOUSE", kGoldBright, true);

        float ry = body_y + sh_h + 18.0f * S;
        const float lbl_x = left_x + ipad;
        const float ctrl_x = left_x + col_w * 0.39f;
        const float ctrl_w = (left_x + col_w - ipad) - ctrl_x;
        const float max_lbl_w = (ctrl_x - lbl_x) - 8.0f * S;

        char sens_s[32];
        std::snprintf(sens_s, sizeof(sens_s), "%.1f", options.mouse_sens * 1000.0f);
        draw_slider_row(left_x, ry, "MOUSE SENSITIVITY", options.mouse_sens, 0.0006f, 0.0060f, 0.0003f, sens_s, kGold);

        char vol_s[32];
        std::snprintf(vol_s, sizeof(vol_s), "%d%%", static_cast<int>(options.master_volume * 100.0f + 0.5f));
        draw_slider_row(left_x, ry, "MASTER VOLUME", options.master_volume, 0.0f, 1.0f, 0.05f, vol_s, kGold);

        // UI SCALE control (75%..200% slider/stepper + AUTO 100% reset)
        {
            options.ui_scale = ClampUserUiScale(options.ui_scale);
            const float btn_sz = 32.0f * S;
            dl.add_text(lbl_x, ry + (btn_sz - 8.0f * lbl_scale) * 0.5f, lbl_scale, FitText("UI SCALE", max_lbl_w, lbl_scale), kTextPrimary, true);

            const float auto_w = 56.0f * S;
            const float val_w = 60.0f * S;
            const float bar_x = ctrl_x + btn_sz + 5.0f * S;
            const float bar_w = std::max(36.0f * S, ctrl_w - btn_sz * 2.0f - auto_w - val_w - 22.0f * S);
            const float bar_y = ry + 9.0f * S;
            const float bar_h = 14.0f * S;

            if (DrawButton(dl, mouse, ctrl_x, ry, btn_sz, btn_sz, "-", 1.15f * S, BtnStyle::Subtle)) {
                options.ui_scale = ClampUserUiScale(options.ui_scale - 0.25f);
                changed = true;
            }
            if (DrawButton(dl, mouse, bar_x + bar_w + 5.0f * S, ry, btn_sz, btn_sz, "+", 1.15f * S, BtnStyle::Subtle)) {
                options.ui_scale = ClampUserUiScale(options.ui_scale + 0.25f);
                changed = true;
            }
            const bool is_auto = (std::abs(options.ui_scale - 1.0f) < 0.015f);
            if (DrawButton(dl, mouse, bar_x + bar_w + btn_sz + 10.0f * S, ry, auto_w, btn_sz, "AUTO", 0.94f * S,
                           is_auto ? BtnStyle::Selected : BtnStyle::Subtle)) {
                options.ui_scale = 1.0f;
                changed = true;
            }

            if (mouse.lmb_down && PointInRect(mouse.x, mouse.y, bar_x - 4.0f, ry, bar_w + 8.0f, btn_sz)) {
                float t = clamp_val((mouse.x - bar_x) / std::max(1.0f, bar_w), 0.0f, 1.0f);
                options.ui_scale = ClampUserUiScale(lerp(0.75f, 2.00f, t));
                changed = true;
            }

            const float frac = clamp_val((options.ui_scale - 0.75f) / 1.25f, 0.0f, 1.0f);
            dl.add_rect(bar_x, bar_y, bar_w, bar_h, {0.06f, 0.09f, 0.13f, 0.95f});
            dl.add_rect(bar_x, bar_y, bar_w * frac, bar_h, kTcIceCyanBright);
            dl.add_rect_outline(bar_x, bar_y, bar_w, bar_h, 1.2f, kBorderSteel);
            dl.add_rect(bar_x + bar_w * frac - 3.0f * S, bar_y - 3.5f * S, 6.0f * S, bar_h + 7.0f * S, kGoldBright);

            char scale_s[32];
            const int pct = static_cast<int>(std::round(options.ui_scale * 100.0f));
            std::snprintf(scale_s, sizeof(scale_s), "%d%%", pct);
            dl.add_text(ctrl_x + ctrl_w - val_w + 6.0f * S, ry + (btn_sz - 8.0f * 1.00f * S) * 0.5f, 1.00f * S, scale_s, kGoldBright, true);
            ry += row_step;
        }

        // View Distance selector
        {
            dl.add_text(lbl_x, ry + 11.0f * S, lbl_scale, FitText("VIEW DISTANCE", max_lbl_w, lbl_scale), kTextPrimary, true);
            const float dists[4] = {1200.0f, 1800.0f, 2200.0f, 3200.0f};
            const char* dlbls[4] = {"1200M", "1800M", "2200M", "3200M"};
            const float gap = 5.0f * S;
            const float bw = (ctrl_w - gap * 3.0f) / 4.0f;
            for (int i = 0; i < 4; ++i) {
                bool sel = std::abs(options.view_distance - dists[i]) < 150.0f;
                if (DrawButton(dl, mouse, ctrl_x + static_cast<float>(i) * (bw + gap), ry, bw, 34.0f * S,
                               dlbls[i], 1.00f * S, sel ? BtnStyle::Selected : BtnStyle::Normal))
                {
                    options.view_distance = dists[i];
                    changed = true;
                }
            }
            ry += row_step;
        }

        // 4096 Shadows toggle
        {
            dl.add_text(lbl_x, ry + 11.0f * S, lbl_scale, FitText("4096 SHADOW MAPS", max_lbl_w, lbl_scale), kTextPrimary, true);
            const float bw = (ctrl_w - 8.0f * S) * 0.5f;
            if (DrawButton(dl, mouse, ctrl_x, ry, bw, 34.0f * S, "ENABLED", 1.16f * S,
                           options.shadows_enabled ? BtnStyle::Selected : BtnStyle::Normal)) {
                options.shadows_enabled = true;
                changed = true;
            }
            if (DrawButton(dl, mouse, ctrl_x + bw + 8.0f * S, ry, bw, 34.0f * S, "DISABLED", 1.16f * S,
                           !options.shadows_enabled ? BtnStyle::Selected : BtnStyle::Normal)) {
                options.shadows_enabled = false;
                changed = true;
            }
            ry += row_step;
        }

        // Fullscreen toggle
        {
            dl.add_text(lbl_x, ry + 11.0f * S, lbl_scale, FitText("DISPLAY MODE", max_lbl_w, lbl_scale), kTextPrimary, true);
            const float bw = (ctrl_w - 8.0f * S) * 0.5f;
            if (DrawButton(dl, mouse, ctrl_x, ry, bw, 34.0f * S, "WINDOWED", 1.16f * S,
                           !options.fullscreen ? BtnStyle::Selected : BtnStyle::Normal)) {
                options.fullscreen = false;
                changed = true;
            }
            if (DrawButton(dl, mouse, ctrl_x + bw + 8.0f * S, ry, bw, 34.0f * S, "FULLSCREEN", 1.16f * S,
                           options.fullscreen ? BtnStyle::Selected : BtnStyle::Normal)) {
                options.fullscreen = true;
                changed = true;
            }
        }
    }

    // ---- RIGHT CARD: FLIGHT STICK & FORCE FEEDBACK (DirectInput 8 / SideWinder FF2) ----
    {
        std::string stick_name = options.detected_stick_name;
        bool stick_ffb = options.detected_stick_ffb;
        if (stick_name.empty() && ctx.frame && ctx.frame->hud.flight.stick_name[0] != '\0') {
            stick_name = ctx.frame->hud.flight.stick_name;
            stick_ffb = ctx.frame->hud.flight.ffb_connected;
        }
        const bool stick_found = !stick_name.empty();
        const Vec4 kEmerald = {0.20f, 0.98f, 0.54f, 1.00f};
        const Vec4 kMutedGray = {0.58f, 0.65f, 0.72f, 0.92f};
        const Vec4 status_col = stick_found ? (stick_ffb ? kEmerald : kTeam1Cyan) : kMutedGray;

        DrawTacticalPanel(dl, right_x, body_y, col_w, body_h, kPanelBgDeep, kBorderDim, false);
        dl.add_rect(right_x + 1.0f, body_y + 1.0f, col_w - 2.0f, sh_h, kHeaderBg);
        dl.add_rect(right_x + 1.0f, body_y + 1.0f, 4.0f, sh_h, stick_found ? status_col : kGold);
        dl.add_text(right_x + 12.0f * S, body_y + (sh_h - 8.0f * 1.08f * S) * 0.5f,
                    1.08f * S, "FLIGHT STICK & FORCE FEEDBACK", kGoldBright, true);

        const float lbl_x = right_x + ipad;
        const float inner_w = col_w - ipad * 2.0f;
        const float ctrl_x = right_x + col_w * 0.39f;
        const float ctrl_w = (right_x + col_w - ipad) - ctrl_x;
        const float max_lbl_w = (ctrl_x - lbl_x) - 8.0f * S;

        // Live Flight Stick / FFB Hardware Detection Status Banner
        const float ban_y = body_y + sh_h + 14.0f * S;
        const float ban_h = 42.0f * S;
        const Vec4 ban_bg = stick_found
            ? (stick_ffb ? Vec4{0.03f, 0.12f, 0.07f, 0.94f} : Vec4{0.03f, 0.09f, 0.14f, 0.94f})
            : Vec4{0.045f, 0.062f, 0.085f, 0.92f};
        dl.add_rect(lbl_x, ban_y, inner_w, ban_h, ban_bg);
        dl.add_rect_outline(lbl_x, ban_y, inner_w, ban_h, 1.4f, status_col);
        dl.add_rect(lbl_x, ban_y, 5.0f, ban_h, status_col);

        std::string ban_text;
        if (stick_found && stick_ffb) {
            ban_text = "DETECTED: " + ToUpper(stick_name) + " [FORCE FEEDBACK]";
        } else if (stick_found) {
            ban_text = "DETECTED: " + ToUpper(stick_name);
        } else {
            ban_text = "NO FLIGHT STICK DETECTED";
        }
        const float bts = 0.96f * S;
        dl.add_text(lbl_x + 12.0f * S, ban_y + (ban_h - 8.0f * bts) * 0.5f,
                    bts, FitText(ban_text, inner_w - 22.0f * S, bts), status_col, true);

        float ry = ban_y + ban_h + 18.0f * S;

        // 1. Toggle: FLIGHT STICK (ENABLED / DISABLED)
        {
            dl.add_text(lbl_x, ry + 11.0f * S, lbl_scale, FitText("FLIGHT STICK", max_lbl_w, lbl_scale), kTextPrimary, true);
            const float bw = (ctrl_w - 8.0f * S) * 0.5f;
            if (DrawButton(dl, mouse, ctrl_x, ry, bw, 34.0f * S, "ENABLED", 1.16f * S,
                           options.joystick_enabled ? BtnStyle::Selected : BtnStyle::Normal)) {
                options.joystick_enabled = true;
                changed = true;
            }
            if (DrawButton(dl, mouse, ctrl_x + bw + 8.0f * S, ry, bw, 34.0f * S, "DISABLED", 1.16f * S,
                           !options.joystick_enabled ? BtnStyle::Selected : BtnStyle::Normal)) {
                options.joystick_enabled = false;
                changed = true;
            }
            ry += row_step;
        }

        // 2. Slider: FORCE FEEDBACK GAIN (0% - 100%)
        char ffb_s[32];
        std::snprintf(ffb_s, sizeof(ffb_s), "%d%%", static_cast<int>(clamp_val(options.ffb_strength, 0.0f, 1.0f) * 100.0f + 0.5f));
        draw_slider_row(right_x, ry, "FORCE FEEDBACK GAIN", options.ffb_strength, 0.0f, 1.0f, 0.05f, ffb_s, kEmerald);

        // 3. Slider: STICK DEADZONE (0% - 25%)
        char dz_s[32];
        std::snprintf(dz_s, sizeof(dz_s), "%d%%", static_cast<int>(clamp_val(options.joy_deadzone, 0.0f, 0.25f) * 100.0f + 0.5f));
        draw_slider_row(right_x, ry, "STICK DEADZONE", options.joy_deadzone, 0.0f, 0.25f, 0.01f, dz_s, kTeam1Cyan);

        // 4. Toggle: INVERT FLIGHT PITCH (NORMAL (PULL=UP) / INVERTED)
        {
            dl.add_text(lbl_x, ry + 11.0f * S, lbl_scale, FitText("INVERT FLIGHT PITCH", max_lbl_w, lbl_scale), kTextPrimary, true);
            const float bw = (ctrl_w - 8.0f * S) * 0.5f;
            if (DrawButton(dl, mouse, ctrl_x, ry, bw, 34.0f * S, "NORMAL (PULL=UP)", 0.96f * S,
                           !options.joy_invert_pitch ? BtnStyle::Selected : BtnStyle::Normal)) {
                options.joy_invert_pitch = false;
                changed = true;
            }
            if (DrawButton(dl, mouse, ctrl_x + bw + 8.0f * S, ry, bw, 34.0f * S, "INVERTED", 1.16f * S,
                           options.joy_invert_pitch ? BtnStyle::Selected : BtnStyle::Normal)) {
                options.joy_invert_pitch = true;
                changed = true;
            }
        }
    }

    // Bottom buttons
    const float by = py + ph - 54.0f * S;
    if (DrawButton(dl, mouse, px + pad, by, 180.0f * S, 42.0f * S, "< BACK", 1.40f * S, BtnStyle::Normal)) {
        screen = options_return_screen;
        act.type = MenuActionType::ApplyOptions;
        act.options = options;
    }
    if (DrawButton(dl, mouse, px + pw - pad - 236.0f * S, by, 236.0f * S, 42.0f * S, "APPLY OPTIONS", 1.40f * S, BtnStyle::PrimaryCta) || changed) {
        act.type = MenuActionType::ApplyOptions;
        act.options = options;
    }

    DrawStatusBanner(ctx, dl, W, H, S_in);
    return act;
}

// ============================================================================
// 5. Loading Screen
// ============================================================================
MenuAction MenuSystem::Impl::BuildLoading(
    const MenuContext& ctx, const UiMouseInput&, UiDrawList& dl, float W, float H, float S_in)
{
    const float S = std::min(S_in, std::min((W - 48.0f) / 820.0f, (H - 40.0f) / 260.0f));
    MenuAction act;
    dl.draw_ingame_hud = false;
    dl.show_cursor = false;

    dl.add_rect(0.0f, 0.0f, W, H, {0.025f, 0.040f, 0.062f, 0.86f});

    const float pw = 820.0f * S;
    const float ph = 260.0f * S;
    const float px = (W - pw) * 0.5f;
    const float py = (H - ph) * 0.5f;

    DrawTacticalPanel(dl, px, py, pw, ph, kPanelBgDeep, kBorderSteel, true);
    DrawPanelHeader(dl, px, py, pw, 44.0f * S, "DEPLOYING TO COMBAT ZONE", ToUpper(match.mod_name), S);

    const std::string map_title = PrettyMapName(match.map_name);
    const float ms = 1.75f * S;
    std::string mfit = FitText(map_title, pw - 48.0f * S, ms);
    dl.add_text(px + (pw - TextWidth(mfit, ms)) * 0.5f, py + 64.0f * S, ms, mfit, kTextPrimary, true);

    char sub[128];
    std::snprintf(sub, sizeof(sub), "%s  //  %u SOLDIERS  //  64-BIT DIRECTX HDR",
                  GameModeName(match.mode), match.bot_count);
    const float ss = 1.04f * S;
    dl.add_text(px + (pw - TextWidth(sub, ss)) * 0.5f, py + 104.0f * S, ss, sub, kTeam1Cyan, true);

    // Sleek progress bar
    const float bx = px + 36.0f * S;
    const float bw = pw - 72.0f * S;
    const float by = py + 140.0f * S;
    const float bh = 22.0f * S;
    dl.add_rect(bx, by, bw, bh, {0.06f, 0.09f, 0.13f, 0.96f});
    dl.add_rect_outline(bx, by, bw, bh, 1.5f, kBorderSteel);

    float prog = clamp_val(ctx.loading_progress, 0.0f, 1.0f);
    if (prog > 0.01f) {
        dl.add_rect(bx + 2.0f, by + 2.0f, (bw - 4.0f) * prog, bh - 4.0f, kGold);
        char pct[16];
        std::snprintf(pct, sizeof(pct), "%d%%", static_cast<int>(prog * 100.0f + 0.5f));
        dl.add_text(bx + bw - TextWidth(pct, 0.96f * S) - 8.0f * S, by + 6.0f * S, 0.96f * S, pct, kTextPrimary, true);
    } else {
        // Animated tactical sweep bar
        float sweep = 0.5f + 0.5f * std::sin(ctx.time_sec * 3.5f);
        float seg_w = bw * 0.28f;
        dl.add_rect(bx + 2.0f + sweep * (bw - seg_w - 4.0f), by + 2.0f, seg_w, bh - 4.0f, kGold);
    }

    std::string status = ctx.loading_status.empty() ? "STREAMING REAL TC2 TERRAIN, NAVMESH & ASSETS..." : ctx.loading_status;
    const float sts = 0.98f * S;
    std::string stfit = FitText(status, bw, sts);
    dl.add_text(px + (pw - TextWidth(stfit, sts)) * 0.5f, by + bh + 14.0f * S, sts, stfit, kGoldBright, true);

    // Gameplay tip
    std::string tip = FitText(input::TheKeys().Prompts(LoadingTipForTime(ctx.time_sec)), pw - 48.0f * S, 0.90f * S);
    dl.add_text(px + (pw - TextWidth(tip, 0.90f * S)) * 0.5f, py + ph - 26.0f * S, 0.90f * S, tip, kTextMuted, true);

    return act;
}

// ============================================================================
// 6. DeployScreen (THE ICONIC TC2/TC SPAWN & KIT LOADOUT SCREEN!)
// ============================================================================
DeployScreenLayout ComputeDeployScreenLayout(float screen_w, float screen_h, float user_ui_scale) {
    const float W = std::max(320.0f, screen_w);
    const float H = std::max(240.0f, screen_h);
    const float eff = ComputeEffectiveUiScale(static_cast<uint32_t>(W), static_cast<uint32_t>(H), user_ui_scale);
    const float S_raw = clamp_val(1.5f * eff, 0.96f, 3.60f);
    const float S = std::min(S_raw, std::min((W - 32.0f) / 1180.0f, (H - 24.0f) / 680.0f));

    DeployScreenLayout L;
    L.scale = S;
    const float margin_x = std::max(16.0f, W * 0.022f);
    const float margin_y = std::max(12.0f, H * 0.022f);
    L.panel_x = margin_x;
    L.panel_y = margin_y;
    L.panel_w = W - margin_x * 2.0f;
    L.panel_h = H - margin_y * 2.0f;
    L.hdr_h = 48.0f * S;
    L.bot_h = 50.0f * S;
    L.pad = 12.0f * S;
    L.body_y = L.panel_y + L.hdr_h + L.pad;
    L.body_h = std::max(220.0f, L.panel_h - L.hdr_h - L.bot_h - L.pad * 2.1f);

    const float col_gap = 10.0f * S;
    const float inner_w = std::max(280.0f, L.panel_w - L.pad * 2.0f);
    L.left_w  = clamp_val(inner_w * 0.245f, 250.0f * S, 390.0f * S);
    L.mid_w   = clamp_val(inner_w * 0.420f, 420.0f * S, 690.0f * S);
    L.right_w = std::max(200.0f * S, inner_w - L.left_w - L.mid_w - col_gap * 2.0f);

    // Ensure all 3 columns fit strictly inside inner_w on very narrow viewports
    const float total_cols = L.left_w + L.mid_w + L.right_w + col_gap * 2.0f;
    if (total_cols > inner_w + 0.5f) {
        const float shrink = (inner_w - col_gap * 2.0f) / std::max(1.0f, L.left_w + L.mid_w + L.right_w);
        L.left_w *= shrink;
        L.mid_w *= shrink;
        L.right_w *= shrink;
    }

    L.left_x  = L.panel_x + L.pad;
    L.mid_x   = L.left_x + L.left_w + col_gap;
    L.right_x = L.mid_x + L.mid_w + col_gap;
    return L;
}

MenuAction MenuSystem::Impl::BuildDeployScreen(
    const MenuContext& ctx, const UiMouseInput& mouse, UiDrawList& dl, float W, float H, float S)
{
    MenuAction act;
    dl.draw_ingame_hud = false;
    dl.show_cursor = true;

    // Keyboard shortcuts: 1-5 select kit, Space/Enter deploy!
    if (mouse.typed_char >= '1' && mouse.typed_char <= '5') {
        deploy.kit = static_cast<KitId>(mouse.typed_char - '1');
    }

    // Ensure active kit loadout is always valid & synchronized with SanitizeKitLoadout rules
    if (deploy.loadout.tc_rules) {
        KitLoadoutSelection& active_sel = deploy.loadout.for_kit(deploy.kit);
        active_sel = SanitizeTcLoadout(deploy.kit, active_sel);
        deploy.soldier_camo = static_cast<uint8_t>(active_sel.soldier_camo);
        deploy.primary_weapon_id = static_cast<uint8_t>(active_sel.primary_weapon_id);
    } else {
        KitLoadoutSelection& active_sel = deploy.loadout.for_kit(deploy.kit);
        const KitLoadoutSelection def_sel = DefaultKitLoadout(deploy.kit);
        if (!IsOpticValidForKit(deploy.kit, active_sel.optic)) {
            active_sel.optic = def_sel.optic;
        }
        if (!IsGadgetValidForKit(deploy.kit, active_sel.gadget1) || active_sel.gadget1 == KitGadgetId::M9Sidearm) {
            active_sel.gadget1 = def_sel.gadget1;
        }
        if (!IsGadgetValidForKit(deploy.kit, active_sel.gadget2) || active_sel.gadget2 == KitGadgetId::M9Sidearm) {
            active_sel.gadget2 = def_sel.gadget2;
        }
        if (active_sel.gadget1 == active_sel.gadget2) {
            active_sel.gadget2 = (active_sel.gadget1 == def_sel.gadget1) ? def_sel.gadget2 : def_sel.gadget1;
        }
        if (!IsGadgetValidForKit(deploy.kit, active_sel.gadget3) || active_sel.gadget3 == KitGadgetId::M9Sidearm) {
            active_sel.gadget3 = def_sel.gadget3;
        }
        if (active_sel.gadget3 == active_sel.gadget1 || active_sel.gadget3 == active_sel.gadget2) {
            const KitGadgetId candidates[3] = { def_sel.gadget3, def_sel.gadget2, def_sel.gadget1 };
            for (KitGadgetId cand : candidates) {
                if (cand != active_sel.gadget1 && cand != active_sel.gadget2 &&
                    IsGadgetValidForKit(deploy.kit, cand) && cand != KitGadgetId::M9Sidearm) {
                    active_sel.gadget3 = cand;
                    break;
                }
            }
        }
        active_sel.sidearm = KitGadgetId::M9Sidearm;
        active_sel.soldier_camo = ClampSoldierCamo(static_cast<uint8_t>(active_sel.soldier_camo));
        const PrimaryWeaponId clamped_pw = ClampPrimaryWeaponId(static_cast<uint32_t>(active_sel.primary_weapon_id));
        if (static_cast<uint8_t>(clamped_pw) >= 21u && !IsPrimaryWeaponValidForKit(deploy.kit, clamped_pw)) {
            active_sel.primary_weapon_id = 0u;
        } else {
            active_sel.primary_weapon_id = static_cast<uint16_t>(clamped_pw);
        }
        deploy.soldier_camo = static_cast<uint8_t>(active_sel.soldier_camo);
        deploy.primary_weapon_id = static_cast<uint8_t>(active_sel.primary_weapon_id);
    }

    // Ensure valid Control Point selection (auto-pick friendly flag only when invalid or enemy-held)
    const size_t ncp = ctx.frame ? ctx.frame->control_points.size() : 0;
    bool team_owns_any_cp = false;
    auto is_cp_spawnable = [&](const ControlPointState& cp) -> bool {
        return (!team_owns_any_cp) ||
               (cp.owner_team == static_cast<int32_t>(deploy.team)) ||
               (cp.owner_team == 0);
    };
    if (ncp > 0) {
        for (size_t i = 0; i < ncp; ++i) {
            if (ctx.frame->control_points[i].owner_team == static_cast<int32_t>(deploy.team)) {
                team_owns_any_cp = true;
                break;
            }
        }
        if (deploy.cp_index < 0 || deploy.cp_index >= static_cast<int32_t>(ncp)) {
            deploy.cp_index = 0;
            if (team_owns_any_cp) {
                for (size_t i = 0; i < ncp; ++i) {
                    if (ctx.frame->control_points[i].owner_team == static_cast<int32_t>(deploy.team)) {
                        deploy.cp_index = static_cast<int32_t>(i);
                        break;
                    }
                }
            }
        } else if (!is_cp_spawnable(ctx.frame->control_points[static_cast<size_t>(deploy.cp_index)])) {
            for (size_t i = 0; i < ncp; ++i) {
                if (is_cp_spawnable(ctx.frame->control_points[i])) {
                    deploy.cp_index = static_cast<int32_t>(i);
                    break;
                }
            }
        }
    }

    // Translucent dark overlay over live 3D turncoat
    dl.add_rect(0.0f, 0.0f, W, H, {0.02f, 0.035f, 0.055f, 0.56f});

    const DeployScreenLayout L = ComputeDeployScreenLayout(W, H, options.ui_scale);
    S = L.scale;
    const float px = L.panel_x;
    const float py = L.panel_y;
    const float pw = L.panel_w;
    const float ph = L.panel_h;
    const float hdr_h = L.hdr_h;
    const float bot_h = L.bot_h;
    const float pad = L.pad;
    const float body_y = L.body_y;
    const float body_h = L.body_h;

    DrawTacticalPanel(dl, px, py, pw, ph, {0.038f, 0.060f, 0.092f, 0.90f}, kBorderSteel, true);

    // ---- TOP DEPLOY COMMAND BANNER ----
    {
        dl.add_rect(px, py, pw, hdr_h, kHeaderBg);
        dl.add_rect(px, py, 5.0f, hdr_h, kGold);
        dl.add_rect(px, py + hdr_h - 1.8f, pw, 1.8f, WithAlpha(kTeam1Cyan, 0.78f));

        std::string mname = (ctx.frame && !ctx.frame->stats.map_name.empty())
            ? PrettyMapName(ctx.frame->stats.map_name)
            : PrettyMapName(match.map_name);
        char htxt[128];
        std::snprintf(htxt, sizeof(htxt), "DEPLOY & KIT LOADOUT // %s", mname.c_str());
        const float hts = 1.32f * S;
        dl.add_text(px + 14.0f * S, py + (hdr_h - 8.0f * hts) * 0.5f, hts,
                    FitText(htxt, pw * 0.50f, hts), kGoldBright, true);

        if (ctx.frame) {
            const auto& st = ctx.frame->stats;
            char t1s[64], t2s[64];
            std::snprintf(t1s, sizeof(t1s), "US/AIX: %d TIX (%u LIVE)", st.team1_tickets, st.team1_alive);
            std::snprintf(t2s, sizeof(t2s), "OPFOR: %d TIX (%u LIVE)", st.team2_tickets, st.team2_alive);
            const float ts = 0.98f * S;
            const float w2 = TextWidth(t2s, ts);
            const float w1 = TextWidth(t1s, ts);
            const float ty = py + (hdr_h - 8.0f * ts) * 0.5f;
            dl.add_text(px + pw - w2 - 14.0f * S, ty, ts, t2s, kTeam2Red, true);
            dl.add_text(px + pw - w2 - w1 - 36.0f * S, ty, ts, t1s, kTeam1Cyan, true);
        }
    }

    auto short_primary_name = [](KitId k) -> const char* {
        switch (k) {
        case KitId::Assault:  return "M4A1";
        case KitId::Support:  return "M249 SAW";
        case KitId::AntiTank: return "G36C / AKS-74u";
        case KitId::Sniper:   return "M40A5";
        case KitId::Medic:    return "M416";
        default:              return "M4A1";
        }
    };
    (void)short_primary_name;

    auto class_display_label = [](KitId k) -> const char* {
        switch (k) {
        case KitId::Assault:  return "ASSAULT";
        case KitId::Support:  return "SUPPORT";
        case KitId::AntiTank: return "ENGINEER / AT";
        case KitId::Sniper:   return "RECON / SNIPER";
        case KitId::Medic:    return "MEDIC";
        default:              return "ASSAULT";
        }
    };

    // ---- COLUMN 1 (LEFT): FACTION + 5 SOLDIER CLASSES + SELECTED SPAWN POINT ----
    {
        const float lx = L.left_x;
        const float lw = L.left_w;
        DrawTacticalPanel(dl, lx, body_y, lw, body_h, kPanelBgDeep, kBorderDim, false);

        float cy = body_y + 9.0f * S;
        const float ix = lx + 10.0f * S;
        const float iw = lw - 20.0f * S;

        // 1. TEAM SELECT
        dl.add_text(ix, cy, 0.96f * S, "SELECT FACTION", kGoldBright, true);
        cy += 15.0f * S;
        {
            const float tgap = 6.0f * S;
            const float tw = (iw - tgap) * 0.5f;
            const float th = 44.0f * S;

            auto draw_team_btn = [&](uint8_t team, float bx, const char* name, uint32_t alive) {
                const bool sel = (deploy.team == team);
                const bool hov = PointInRect(mouse.x, mouse.y, bx, cy, tw, th);
                const Vec4 tc = TeamCol(team, 1.0f);
                dl.add_rect(bx, cy, tw, th, sel ? Vec4{tc.x * 0.28f, tc.y * 0.28f, tc.z * 0.28f, 0.96f}
                                                : (hov ? kBtnHover : kBtnNormal));
                dl.add_rect(bx, cy, 4.5f, th, tc);
                dl.add_rect_outline(bx, cy, tw, th, sel ? 1.8f : 1.1f, sel ? kGoldBright : (hov ? tc : kBorderDim));

                const float fsz = 20.0f * S;
                dl.add_sprite(bx + 8.0f * S, cy + (th - fsz) * 0.5f, fsz, fsz,
                              (team == 1) ? TcUiSpriteId::FactionUs : TcUiSpriteId::FactionRu,
                              sel ? kGoldBright : tc, 0u);
                dl.add_text(bx + 33.0f * S, cy + 8.0f * S, 1.02f * S, FitText(name, tw - 39.0f * S, 1.02f * S), sel ? kGoldBright : tc, true);
                char sub[32];
                std::snprintf(sub, sizeof(sub), "%u LIVE", alive);
                dl.add_text(bx + 33.0f * S, cy + 26.0f * S, 0.82f * S, FitText(sub, tw - 39.0f * S, 0.82f * S), kTextMuted, true);

                if (hov && mouse.lmb_clicked) {
                    deploy.team = team;
                }
            };

            const uint32_t t1a = ctx.frame ? ctx.frame->stats.team1_alive : (match.bot_count / 2);
            const uint32_t t2a = ctx.frame ? ctx.frame->stats.team2_alive : (match.bot_count / 2);
            draw_team_btn(1, ix, "US / AIX", t1a);
            draw_team_btn(2, ix + tw + tgap, "OPFOR", t2a);
            cy += th + 10.0f * S;
        }

        // 2. 5 SOLDIER CLASSES [1-5]
        dl.add_text(ix, cy, 0.96f * S, "SOLDIER CLASS [1-5]", kGoldBright, true);
        cy += 15.0f * S;

        const float spawn_box_h = 70.0f * S;
        const float kits_avail_h = (body_y + body_h - spawn_box_h - 14.0f * S) - cy;
        const float kit_gap = 5.0f * S;
        const float kit_h = clamp_val((kits_avail_h - kit_gap * 4.0f) / 5.0f, 40.0f * S, 70.0f * S);

        for (uint8_t k = 0; k < static_cast<uint8_t>(KitId::Count); ++k) {
            const KitId kid = static_cast<KitId>(k);
            const bool sel = (deploy.kit == kid);
            const bool hov = PointInRect(mouse.x, mouse.y, ix, cy, iw, kit_h);

            dl.add_rect(ix, cy, iw, kit_h, sel ? kBtnSelected : (hov ? kBtnHover : Vec4{0.052f, 0.086f, 0.126f, 0.88f}));
            dl.add_rect(ix, cy, sel ? 5.5f : 3.5f, kit_h, sel ? kGoldBright : TeamCol(deploy.team, 0.72f));
            dl.add_rect_outline(ix, cy, iw, kit_h, sel ? 1.8f : 1.0f, sel ? kGoldBright : (hov ? kGold : kBorderDim));

            TcUiSpriteId kspr = TcUiSpriteId::KitAssault;
            switch (kid) {
            case KitId::Assault:  kspr = TcUiSpriteId::KitAssault; break;
            case KitId::Support:  kspr = TcUiSpriteId::KitSupport; break;
            case KitId::AntiTank: kspr = TcUiSpriteId::KitEngineer; break;
            case KitId::Sniper:   kspr = TcUiSpriteId::KitRecon; break;
            case KitId::Medic:    kspr = TcUiSpriteId::GadgetMedkit; break;
            default:              kspr = TcUiSpriteId::KitAssault; break;
            }
            const float kico_sz = 19.0f * S;
            dl.add_sprite(ix + 9.0f * S, cy + (kit_h - kico_sz) * 0.5f, kico_sz, kico_sz,
                          kspr, sel ? kGoldBright : kTeam1Cyan, 1u);

            char title[64];
            std::snprintf(title, sizeof(title), "%u. %s", static_cast<unsigned>(k + 1), class_display_label(kid));
            const float ks = 0.96f * S;
            const std::string wep = PrimaryWeaponIdName(deploy.loadout.for_kit(kid).primary_weapon_id, kid);
            const float ws = 0.84f * S;
            const float ww = TextWidth(wep, ws);
            const float tx_k = ix + 33.0f * S;
            dl.add_text(tx_k, cy + 6.5f * S, ks,
                        FitText(title, iw - ww - 46.0f * S, ks),
                        sel ? kGoldBright : kTextPrimary, true);
            dl.add_text(ix + iw - ww - 8.0f * S, cy + 7.5f * S, ws, wep, kTeam1Cyan, true);

            // Active attachment badge line per class!
            const std::string att_sum = FormatAttachmentSummary(deploy.loadout.for_kit(kid));
            const float as = 0.78f * S;
            dl.add_text(tx_k, cy + 23.0f * S, as,
                        FitText(att_sum, iw - 40.0f * S, as),
                        sel ? Vec4{0.46f, 0.94f, 1.0f, 1.0f} : Vec4{0.58f, 0.78f, 0.90f, 0.92f}, true);

            if (kit_h >= 50.0f * S) {
                const KitLoadoutSelection& ksel = deploy.loadout.for_kit(kid);
                char gline[96];
                std::snprintf(gline, sizeof(gline), "%s + %s + %s",
                              KitGadgetShortName(ksel.gadget1),
                              KitGadgetShortName(ksel.gadget2),
                              KitGadgetShortName(ksel.gadget3));
                const float rs = 0.72f * S;
                dl.add_text(tx_k, cy + kit_h - 13.0f * S, rs,
                            FitText(gline, iw - 40.0f * S, rs), kTextMuted, true);
            }

            if (hov && mouse.lmb_clicked) {
                deploy.kit = kid;
            }
            cy += kit_h + kit_gap;
        }

        // 3. SELECTED SPAWN POINT READOUT + PREV/NEXT FLAG BUTTONS
        const float sb_y = body_y + body_h - spawn_box_h - 7.0f * S;
        dl.add_rect(ix, sb_y, iw, spawn_box_h, {0.028f, 0.050f, 0.076f, 0.96f});
        dl.add_rect_outline(ix, sb_y, iw, spawn_box_h, 1.3f, kGold);

        std::string cp_desc = "MAIN BASE SPAWN";
        if (ctx.frame && deploy.cp_index >= 0 && deploy.cp_index < static_cast<int32_t>(ncp)) {
            const auto& cp = ctx.frame->control_points[static_cast<size_t>(deploy.cp_index)];
            char buf[96];
            std::snprintf(buf, sizeof(buf), "FLAG %c: %s",
                          static_cast<char>('A' + (deploy.cp_index % 26)),
                          CleanCpLabel(cp.name, deploy.cp_index).c_str());
            cp_desc = buf;
        }
        dl.add_text(ix + 8.0f * S, sb_y + 6.0f * S, 0.82f * S, "SELECTED DEPLOY POINT", kTextMuted, true);
        dl.add_text(ix + 8.0f * S, sb_y + 20.0f * S, 0.98f * S, FitText(cp_desc, iw - 16.0f * S, 0.98f * S), kGoldBright, true);

        const float cyc_w = 78.0f * S;
        const float cyc_h = 23.0f * S;
        const float cyc_y = sb_y + spawn_box_h - cyc_h - 5.5f * S;
        auto cycle_friendly_cp = [&](int dir) {
            if (ncp == 0) return;
            for (size_t step = 1; step <= ncp; ++step) {
                int32_t cand = (deploy.cp_index + dir * static_cast<int32_t>(step) + static_cast<int32_t>(ncp) * 4) % static_cast<int32_t>(ncp);
                if (is_cp_spawnable(ctx.frame->control_points[static_cast<size_t>(cand)])) {
                    deploy.cp_index = cand;
                    break;
                }
            }
        };
        if (DrawButton(dl, mouse, ix + 8.0f * S, cyc_y, cyc_w, cyc_h, "< PREV", 0.92f * S, BtnStyle::Subtle, false, ncp > 1)) {
            cycle_friendly_cp(-1);
        }
        if (DrawButton(dl, mouse, ix + 8.0f * S + cyc_w + 5.0f * S, cyc_y, cyc_w, cyc_h, "NEXT >", 0.92f * S, BtnStyle::Subtle, false, ncp > 1)) {
            cycle_friendly_cp(+1);
        }
        const float hint_x = ix + 8.0f * S + cyc_w * 2.0f + 12.0f * S;
        const float hint_avail = (ix + iw - 6.0f * S) - hint_x;
        if (hint_avail > 28.0f * S) {
            dl.add_text(hint_x, cyc_y + 7.5f * S, 0.78f * S, FitText("OR CLICK MAP", hint_avail, 0.78f * S), kTextMuted, true);
        }
    }

    // ---- COLUMN 2 (CENTER): TC-STYLE KIT LOADOUT & ATTACHMENTS PANEL ----
    {
        KitLoadoutSelection& sel = deploy.loadout.for_kit(deploy.kit);
        if (!sel.tc_rules && !IsOpticValidForKit(deploy.kit, sel.optic)) {
            sel.optic = DefaultKitLoadout(deploy.kit).optic;
        }
        if (sel.sidearm == KitGadgetId::None) {
            sel.sidearm = KitGadgetId::M9Sidearm;
        }
        sel.soldier_camo = ClampSoldierCamo(static_cast<uint8_t>(sel.soldier_camo));
        sel.primary_weapon_id = static_cast<uint16_t>(ClampPrimaryWeaponId(static_cast<uint32_t>(sel.primary_weapon_id)));
        deploy.soldier_camo = static_cast<uint8_t>(sel.soldier_camo);
        deploy.primary_weapon_id = static_cast<uint8_t>(sel.primary_weapon_id);

        const float mx = L.mid_x;
        const float mw_panel = L.mid_w;
        DrawTacticalPanel(dl, mx, body_y, mw_panel, body_h, {0.030f, 0.050f, 0.080f, 0.95f}, WithAlpha(kTeam1Cyan, 0.78f), false);

        // TC frosted header strip with cyan->gold gradient top accent
        const float mhdr_h = 28.0f * S;
        dl.add_rect(mx + 1.0f, body_y + 1.0f, mw_panel - 2.0f, mhdr_h, {0.058f, 0.100f, 0.155f, 0.96f});
        dl.add_rect(mx + 1.0f, body_y + 1.0f, 4.5f, mhdr_h, kTeam1Cyan);
        dl.add_rect(mx + 1.0f, body_y + mhdr_h, mw_panel - 2.0f, 1.5f, WithAlpha(kTeam1Cyan, 0.70f));

        char khdr[96];
        std::snprintf(khdr, sizeof(khdr), "KIT LOADOUT // %s - %s", KitName(deploy.kit),
                      PrimaryWeaponIdName(sel.primary_weapon_id, deploy.kit));
        const float rst_w = 96.0f * S;
        const float rst_h = 20.0f * S;
        const float hts = 0.98f * S;
        dl.add_text(mx + 11.0f * S, body_y + (mhdr_h - 8.0f * hts) * 0.5f, hts,
                    FitText(khdr, mw_panel - rst_w - 28.0f * S, hts), kGoldBright, true);

        if (DrawButton(dl, mouse, mx + mw_panel - rst_w - 8.0f * S, body_y + (mhdr_h - rst_h) * 0.5f,
                       rst_w, rst_h, "RESET DEF", 0.80f * S, BtnStyle::Subtle))
        {
            sel = sel.tc_rules ? DefaultTcLoadout(deploy.kit) : DefaultKitLoadout(deploy.kit);
            deploy.soldier_camo = 0u;
            deploy.primary_weapon_id = 0u;
        }

        const float ix = mx + 11.0f * S;
        const float iw = mw_panel - 22.0f * S;
        float cy = body_y + mhdr_h + 4.0f * S;

        // Active Loadout Summary Ribbon
        {
            const WeaponStatModifiers mods = ComputeAttachmentModifiers(deploy.kit, sel);
            const float sum_h = 19.0f * S;
            dl.add_rect(ix, cy, iw, sum_h, {0.045f, 0.082f, 0.128f, 0.92f});
            dl.add_rect_outline(ix, cy, iw, sum_h, 1.0f, WithAlpha(kTeam1Cyan, 0.50f));
            dl.add_rect(ix, cy, 3.5f, sum_h, kGold);

            std::string cfg_txt = "ACTIVE: " + FormatAttachmentSummary(sel);
            char zbuf[64];
            std::snprintf(zbuf, sizeof(zbuf), "%.1fX%s%s%s",
                          mods.zoom_mult,
                          mods.suppressed ? " | SUPP" : "",
                          mods.laser_active ? " | LASER" : "",
                          mods.bipod_equipped ? " | BIPOD" : "");
            const float sfs = 0.80f * S;
            const float zw = TextWidth(zbuf, sfs);
            dl.add_text(ix + 8.0f * S, cy + (sum_h - 8.0f * sfs) * 0.5f, sfs,
                        FitText(cfg_txt, iw - zw - 22.0f * S, sfs), kGoldBright, true);
            dl.add_text(ix + iw - zw - 7.0f * S, cy + (sum_h - 8.0f * sfs) * 0.5f, sfs,
                        zbuf, mods.suppressed ? Vec4{0.34f, 1.0f, 0.60f, 1.0f} : kTeam1Cyan, true);
            cy += sum_h + 3.5f * S;
        }

        // ---- 0. PRIMARY WEAPON SELECTOR (KitDefault + 20 B2K/CQ + 6 Engineer Carbines/PDWs) ----
        {
            const float wh = 20.0f * S;
            dl.add_rect(ix, cy, iw, wh, {0.036f, 0.064f, 0.102f, 0.94f});
            dl.add_rect_outline(ix, cy, iw, wh, 1.0f, WithAlpha(kTeam1Cyan, 0.62f));
            dl.add_rect(ix, cy, 4.0f, wh, kTeam1Cyan);

            TcUiSpriteId wspr = TcUiSpriteId::WeaponM4A1;
            if (deploy.kit == KitId::Support) wspr = TcUiSpriteId::WeaponM249;
            else if (deploy.kit == KitId::AntiTank) wspr = TcUiSpriteId::WeaponSmaw;
            else if (deploy.kit == KitId::Sniper) wspr = TcUiSpriteId::WeaponSniper;
            const float wico_h = 14.0f * S;
            const float wico_w = 24.0f * S;
            dl.add_sprite(ix + 7.0f * S, cy + (wh - wico_h) * 0.5f, wico_w, wico_h, wspr, kTeam1Cyan, 0u);

            const float btn_w = 64.0f * S;
            const float btn_h = 16.0f * S;
            const float btn_y = cy + (wh - btn_h) * 0.5f;
            const float next_x = ix + iw - btn_w - 5.0f * S;
            const float prev_x = next_x - btn_w - 4.0f * S;
            const int wep_count = static_cast<int>(PrimaryWeaponId::Count);
            auto step_primary = [&](int dir) {
                const int cur = static_cast<int>(sel.primary_weapon_id);
                for (int step = 1; step <= wep_count; ++step) {
                    const int cand = (cur + dir * step + wep_count * 2) % wep_count;
                    const PrimaryWeaponId cpw = static_cast<PrimaryWeaponId>(cand);
                    const bool allowed = sel.tc_rules
                        ? (TcPrimary(cpw).classes & KitClassBit(deploy.kit)) != 0u
                        : cand <= 20 || (cpw <= PrimaryWeaponId::P90 && IsPrimaryWeaponValidForKit(deploy.kit, cpw));
                    if (allowed) {
                        sel.primary_weapon_id = static_cast<uint16_t>(cand);
                        deploy.primary_weapon_id = static_cast<uint8_t>(cand);
                        break;
                    }
                }
            };
            if (DrawButton(dl, mouse, prev_x, btn_y, btn_w, btn_h, "< WEP", 0.74f * S, BtnStyle::Subtle)) {
                step_primary(-1);
            }
            if (DrawButton(dl, mouse, next_x, btn_y, btn_w, btn_h, "WEP >", 0.74f * S, BtnStyle::Subtle)) {
                step_primary(+1);
            }

            const uint8_t wid = static_cast<uint8_t>(sel.primary_weapon_id);
            const char* pack_tag = (wid == 0u) ? "KIT DEF" : ((wid <= 10u) ? "B2K" : ((wid <= 20u) ? "CQ" : "ENG"));
            char wlbl[96];
            std::snprintf(wlbl, sizeof(wlbl), "PRIMARY: %s [%s]",
                          PrimaryWeaponIdName(sel.primary_weapon_id, deploy.kit), pack_tag);
            const float ws_lbl = 0.82f * S;
            const float wtxt_x = ix + 10.0f * S + wico_w;
            dl.add_text(wtxt_x, cy + (wh - 8.0f * ws_lbl) * 0.5f, ws_lbl,
                        FitText(wlbl, std::max(40.0f, prev_x - wtxt_x - 8.0f * S), ws_lbl), kGoldBright, true);
            cy += wh + 2.0f * S;

            // Interactive 3x9 Armory catalog chips (KitDefault + all 20 B2K/CQ + 6 Engineer Carbines/PDWs G36C..P90!)
            const float chip_gap = 2.0f * S;
            const float chip_w = (iw - chip_gap * 8.0f) / 9.0f;
            const float chip_h = 14.0f * S;
            const float chip_ts = 0.72f * S;
            for (int row = 0; row < 3; ++row) {
                for (int col = 0; col < 9; ++col) {
                    const uint16_t cwid = static_cast<uint16_t>(row * 9 + col);
                    if (cwid >= static_cast<uint16_t>(PrimaryWeaponId::Count)) continue;
                    const PrimaryWeaponId pw_enum = static_cast<PrimaryWeaponId>(cwid);
                    const float cx_c = ix + static_cast<float>(col) * (chip_w + chip_gap);
                    const float cy_c = cy + static_cast<float>(row) * (chip_h + chip_gap);
                    const bool c_hov = PointInRect(mouse.x, mouse.y, cx_c, cy_c, chip_w, chip_h);
                    const bool c_sel = (sel.primary_weapon_id == cwid);
                    const bool c_kit_ok = IsPrimaryWeaponValidForKit(deploy.kit, pw_enum);
                    const bool c_allowed = (cwid <= 20u) || c_kit_ok;
                    const Vec4 c_fill = c_sel
                        ? kBtnSelected
                        : ((c_hov && c_allowed) ? kBtnHover : (c_kit_ok ? Vec4{0.042f, 0.072f, 0.112f, 0.90f} : Vec4{0.028f, 0.045f, 0.068f, 0.72f}));
                    const Vec4 c_bdr = c_sel ? kGoldBright : ((c_hov && c_allowed) ? kGold : (c_kit_ok ? WithAlpha(kTeam1Cyan, 0.42f) : kBorderDim));
                    const Vec4 c_txt = c_sel ? kGoldBright : (c_kit_ok ? kTextPrimary : kTextMuted);
                    dl.add_rect(cx_c, cy_c, chip_w, chip_h, c_fill);
                    dl.add_rect_outline(cx_c, cy_c, chip_w, chip_h, c_sel ? 1.2f : 0.8f, c_bdr);
                    const char* raw_wname = (cwid == 0u && deploy.kit == KitId::AntiTank)
                        ? "G36C/AK"
                        : PrimaryWeaponIdName(pw_enum, deploy.kit);
                    std::string fit_w = FitText(raw_wname, chip_w - 3.0f * S, chip_ts);
                    const float tw = TextWidth(fit_w, chip_ts);
                    const float tx = cx_c + std::max(1.5f * S, (chip_w - tw) * 0.5f);
                    const float ty = cy_c + (chip_h - 8.0f * chip_ts) * 0.5f;
                    dl.add_text(tx, ty, chip_ts, fit_w, c_txt, false);
                    if (c_hov && c_allowed && mouse.lmb_clicked) {
                        sel.primary_weapon_id = cwid;
                        deploy.primary_weapon_id = static_cast<uint8_t>(cwid);
                    }
                }
            }
            cy += chip_h * 3.0f + chip_gap * 2.0f + 3.0f * S;
        }

        // ---- 1. OPTIC ATTACHMENT (7 Optics across 2 crisp rows; shows valid vs N/A for class!) ----
        {
            const float ls = 0.88f * S;
            dl.add_text(ix, cy, ls, "OPTIC ATTACHMENT", kGoldBright, true);
            char opt_cur[64];
            std::snprintf(opt_cur, sizeof(opt_cur), "%s (%.1fX)", OpticAttachmentName(sel.optic), OpticZoomMultiplier(sel.optic));
            const float cw_txt = TextWidth(opt_cur, 0.80f * S);
            dl.add_text(ix + iw - cw_txt, cy + 0.5f * S, 0.80f * S, opt_cur, kTeam1Cyan, true);
            cy += 12.5f * S;

            const float gap = 5.0f * S;
            const float ph_btn = 21.0f * S;

            // Row 1: Iron Sights, EOTech 552, RX01 Reflex, Kobra
            const OpticAttachment row1[4] = {
                OpticAttachment::IronSights, OpticAttachment::EOTech552,
                OpticAttachment::Rx01Reflex, OpticAttachment::Kobra
            };
            const float w1 = (iw - gap * 3.0f) / 4.0f;
            for (int i = 0; i < 4; ++i) {
                const bool valid = IsOpticValidForKit(deploy.kit, row1[i]);
                const bool is_sel = (sel.optic == row1[i]);
                if (DrawButton(dl, mouse, ix + static_cast<float>(i) * (w1 + gap), cy, w1, ph_btn,
                               OpticAttachmentShortName(row1[i]), 0.84f * S,
                               is_sel ? BtnStyle::Selected : BtnStyle::Normal, false, valid))
                {
                    sel.optic = row1[i];
                }
            }
            cy += ph_btn + 3.0f * S;

            // Row 2: M145 3.4x, ACOG 4x, 8x Scope (disabled/greyed when incompatible with selected class)
            const OpticAttachment row2[3] = {
                OpticAttachment::M145_34x, OpticAttachment::Acog4x, OpticAttachment::RifleScope8x
            };
            const float w2 = (iw - gap * 2.0f) / 3.0f;
            for (int i = 0; i < 3; ++i) {
                const bool valid = IsOpticValidForKit(deploy.kit, row2[i]);
                const bool is_sel = (sel.optic == row2[i]);
                std::string lbl = OpticAttachmentShortName(row2[i]);
                if (!valid) lbl += " [N/A]";
                if (DrawButton(dl, mouse, ix + static_cast<float>(i) * (w2 + gap), cy, w2, ph_btn,
                               lbl, 0.82f * S,
                               is_sel ? BtnStyle::Selected : BtnStyle::Normal, false, valid))
                {
                    sel.optic = row2[i];
                }
            }
            cy += ph_btn + 2.5f * S;

            const float ds = 0.74f * S;
            dl.add_text(ix + 2.0f * S, cy, ds, FitText(OpticAttachmentDesc(sel.optic), iw - 4.0f * S, ds), kTextMuted, true);
            cy += 11.5f * S;
        }

        // ---- 2. BARREL ATTACHMENT (Standard, Suppressor, Heavy Barrel) ----
        {
            const float ls = 0.88f * S;
            dl.add_text(ix, cy, ls, "BARREL ATTACHMENT", kGoldBright, true);
            const char* bcur = BarrelAttachmentName(sel.barrel);
            dl.add_text(ix + iw - TextWidth(bcur, 0.80f * S), cy + 0.5f * S, 0.80f * S, bcur, kTeam1Cyan, true);
            cy += 12.5f * S;

            const float gap = 5.0f * S;
            const float ph_btn = 21.0f * S;
            const float bw = (iw - gap * 2.0f) / 3.0f;
            const BarrelAttachment barrels[3] = {
                BarrelAttachment::Standard, BarrelAttachment::Suppressor, BarrelAttachment::HeavyBarrel
            };
            for (int i = 0; i < 3; ++i) {
                const bool valid = IsBarrelValidForKit(deploy.kit, barrels[i]);
                const bool is_sel = (sel.barrel == barrels[i]);
                if (DrawButton(dl, mouse, ix + static_cast<float>(i) * (bw + gap), cy, bw, ph_btn,
                               BarrelAttachmentName(barrels[i]), 0.84f * S,
                               is_sel ? BtnStyle::Selected : BtnStyle::Normal, false, valid))
                {
                    sel.barrel = barrels[i];
                }
            }
            cy += ph_btn + 2.5f * S;

            const float ds = 0.74f * S;
            dl.add_text(ix + 2.0f * S, cy, ds, FitText(BarrelAttachmentDesc(sel.barrel), iw - 4.0f * S, ds), kTextMuted, true);
            cy += 11.5f * S;
        }

        // ---- 3. UNDERBARREL / RAIL ATTACHMENT (None, Foregrip, Laser Sight, Bipod) ----
        {
            const float ls = 0.88f * S;
            dl.add_text(ix, cy, ls, "UNDERBARREL / RAIL", kGoldBright, true);
            const char* ucur = UnderbarrelAttachmentName(sel.underbarrel);
            dl.add_text(ix + iw - TextWidth(ucur, 0.80f * S), cy + 0.5f * S, 0.80f * S, ucur, kTeam1Cyan, true);
            cy += 12.5f * S;

            const float gap = 5.0f * S;
            const float ph_btn = 21.0f * S;
            const float uw = (iw - gap * 3.0f) / 4.0f;
            const UnderbarrelAttachment ubs[4] = {
                UnderbarrelAttachment::None, UnderbarrelAttachment::Foregrip,
                UnderbarrelAttachment::LaserSight, UnderbarrelAttachment::Bipod
            };
            for (int i = 0; i < 4; ++i) {
                const bool valid = IsUnderbarrelValidForKit(deploy.kit, ubs[i]);
                const bool is_sel = (sel.underbarrel == ubs[i]);
                if (DrawButton(dl, mouse, ix + static_cast<float>(i) * (uw + gap), cy, uw, ph_btn,
                               UnderbarrelAttachmentName(ubs[i]), 0.80f * S,
                               is_sel ? BtnStyle::Selected : BtnStyle::Normal, false, valid))
                {
                    sel.underbarrel = ubs[i];
                }
            }
            cy += ph_btn + 2.5f * S;

            const float ds = 0.74f * S;
            dl.add_text(ix + 2.0f * S, cy, ds, FitText(UnderbarrelAttachmentDesc(sel.underbarrel), iw - 4.0f * S, ds), kTextMuted, true);
            cy += 12.0f * S;
        }

        // ---- 4. GADGET 1 [3], GADGET 2 [4], GADGET 3 [7], SIDEARM [2] & KNIFE [6] ----
        {
            // Collect valid tactical gadgets for the currently selected class (matches SanitizeKitLoadout!)
            KitGadgetId class_gadgets[4] = {};
            int class_gadget_count = 0;
            for (uint8_t gi = 1u; gi < static_cast<uint8_t>(KitGadgetId::Count); ++gi) {
                const auto g = static_cast<KitGadgetId>(gi);
                if (g != KitGadgetId::M9Sidearm && IsGadgetValidForKit(deploy.kit, g) && class_gadget_count < 4) {
                    class_gadgets[class_gadget_count++] = g;
                }
            }

            auto cycle_class_gadget = [&](KitGadgetId& slot_g, KitGadgetId& other_a, KitGadgetId& other_b, int dir) {
                if (class_gadget_count <= 1) return;
                int cur = 0;
                for (int i = 0; i < class_gadget_count; ++i) {
                    if (class_gadgets[i] == slot_g) { cur = i; break; }
                }
                const int next_idx = (cur + dir + class_gadget_count * 4) % class_gadget_count;
                const KitGadgetId next_g = class_gadgets[next_idx];
                if (next_g == other_a) {
                    std::swap(slot_g, other_a);
                } else if (next_g == other_b) {
                    std::swap(slot_g, other_b);
                } else {
                    slot_g = next_g;
                }
            };

            const float ls = 0.88f * S;
            dl.add_text(ix, cy + 1.0f * S, ls, "CLASS GADGETS [3/4/7], SIDEARM & KNIFE", kGoldBright, true);
            const float sw_w = 82.0f * S;
            const float sw_h = 14.5f * S;
            if (DrawButton(dl, mouse, ix + iw - sw_w, cy - 1.5f * S, sw_w, sw_h, "SWAP 3/4", 0.76f * S, BtnStyle::Subtle)) {
                std::swap(sel.gadget1, sel.gadget2);
            }
            cy += 15.0f * S;

            auto draw_gadget_row = [&](const char* slot_key, const char* slot_lbl,
                                       KitGadgetId& g_ref, KitGadgetId& other_a, KitGadgetId& other_b, float rh_val) {
                const float rh = rh_val * S;
                dl.add_rect(ix, cy, iw, rh, {0.042f, 0.072f, 0.112f, 0.94f});
                dl.add_rect_outline(ix, cy, iw, rh, 1.1f, WithAlpha(kTeam1Cyan, 0.65f));
                dl.add_rect(ix, cy, 4.0f, rh, kTeam1Cyan);

                // Keycap pill
                const float kw = 24.0f * S;
                const float kh = 13.5f * S;
                const float kx = ix + 8.0f * S;
                const float ky = cy + 3.0f * S;
                dl.add_rect(kx, ky, kw, kh, {0.09f, 0.16f, 0.24f, 0.96f});
                dl.add_rect_outline(kx, ky, kw, kh, 1.0f, kGold);
                const float ks = 0.80f * S;
                dl.add_text(kx + (kw - TextWidth(slot_key, ks)) * 0.5f, ky + (kh - 8.0f * ks) * 0.5f, ks, slot_key, kGoldBright, false);

                // Cycle buttons on right
                const float cb_w = 22.0f * S;
                const float cb_h = 15.0f * S;
                const float cb_y = cy + 2.5f * S;
                const float cb_r_x = ix + iw - cb_w - 5.0f * S;
                const float cb_l_x = cb_r_x - cb_w - 4.0f * S;
                if (DrawButton(dl, mouse, cb_l_x, cb_y, cb_w, cb_h, "<", 0.86f * S, BtnStyle::Subtle)) {
                    cycle_class_gadget(g_ref, other_a, other_b, -1);
                }
                if (DrawButton(dl, mouse, cb_r_x, cb_y, cb_w, cb_h, ">", 0.86f * S, BtnStyle::Subtle)) {
                    cycle_class_gadget(g_ref, other_a, other_b, +1);
                }

                // Gadget title + ammo/charge + class tag
                const int32_t ammo = KitGadgetDefaultAmmo(g_ref);
                char gtitle[96];
                if (g_ref == KitGadgetId::Defibrillator || g_ref == KitGadgetId::RepairTorch ||
                    g_ref == KitGadgetId::Soflam || g_ref == KitGadgetId::Knife) {
                    std::snprintf(gtitle, sizeof(gtitle), "%s: %s [READY]", slot_lbl, KitGadgetName(g_ref));
                } else {
                    std::snprintf(gtitle, sizeof(gtitle), "%s: %s (x%d)", slot_lbl, KitGadgetName(g_ref), ammo);
                }
                const char* ctag = "CLASS";
                const float cts = 0.72f * S;
                const float ctw = TextWidth(ctag, cts) + 8.0f * S;
                const float ctx_tag = cb_l_x - ctw - 6.0f * S;
                dl.add_rect(ctx_tag, ky + 0.5f * S, ctw, 12.0f * S, {0.06f, 0.22f, 0.30f, 0.90f});
                dl.add_text(ctx_tag + 4.0f * S, ky + 3.0f * S, cts, ctag, kTeam1Cyan, false);

                const float tx = kx + kw + 7.0f * S;
                const float max_tw = std::max(40.0f, ctx_tag - tx - 6.0f * S);
                const float gts = 0.86f * S;
                dl.add_text(tx, ky + 2.5f * S, gts, FitText(gtitle, max_tw, gts), kTextPrimary, true);

                // 1-line tactical description
                const float dts = 0.72f * S;
                dl.add_text(kx, cy + rh - 10.5f * S, dts,
                            FitText(KitGadgetDescription(g_ref), iw - 18.0f * S, dts), kTextMuted, true);

                cy += rh + 3.0f * S;
            };

            draw_gadget_row("[3]", "GADGET 1", sel.gadget1, sel.gadget2, sel.gadget3, 29.0f);
            draw_gadget_row("[4]", "GADGET 2", sel.gadget2, sel.gadget1, sel.gadget3, 29.0f);
            draw_gadget_row("[7]", "GADGET 3", sel.gadget3, sel.gadget1, sel.gadget2, 27.0f);

            // Compact Sidearm [2] + Knife [6] + Frag [5] row
            {
                const float sh = 20.0f * S;
                dl.add_rect(ix, cy, iw, sh, {0.036f, 0.060f, 0.094f, 0.90f});
                dl.add_rect_outline(ix, cy, iw, sh, 1.0f, kBorderDim);
                dl.add_rect(ix, cy, 4.0f, sh, kBorderSteel);

                const float kw = 24.0f * S;
                const float kh = 13.0f * S;
                const float kx = ix + 8.0f * S;
                const float ky = cy + (sh - kh) * 0.5f;
                dl.add_rect(kx, ky, kw, kh, {0.09f, 0.14f, 0.20f, 0.96f});
                dl.add_rect_outline(kx, ky, kw, kh, 1.0f, kBorderSteel);
                const float ks = 0.74f * S;
                dl.add_text(kx + (kw - TextWidth("[2]", ks)) * 0.5f, ky + (kh - 8.0f * ks) * 0.5f, ks, "[2]", kTextPrimary, false);

                std::string sline = std::string(KitGadgetName(sel.sidearm)) + " (15-RD)  |  [5] FRAG x3  |  [6] " + KitGadgetName(KitGadgetId::Knife);
                const float ss = 0.76f * S;
                dl.add_text(kx + kw + 7.0f * S, cy + (sh - 8.0f * ss) * 0.5f, ss,
                            FitText(sline, iw - kw - 22.0f * S, ss), kTextMuted, true);
                cy += sh + 3.0f * S;
            }

            // M3 F6: Soldier Camo / Skin selector bar (18 authentic TC camos + AutoDefault)
            {
                const float ch = 21.0f * S;
                dl.add_rect(ix, cy, iw, ch, {0.036f, 0.062f, 0.098f, 0.92f});
                dl.add_rect_outline(ix, cy, iw, ch, 1.0f, WithAlpha(kGold, 0.55f));
                dl.add_rect(ix, cy, 4.0f, ch, kGoldBright);

                float swatch_rgb[3] = {};
                SoldierCamoTintRgb(sel.soldier_camo, deploy.team, swatch_rgb);
                const float sw_x = ix + 8.0f * S;
                const float camo_sw_w = 18.0f * S;
                const float camo_sw_h = 12.0f * S;
                const float sw_y = cy + (ch - camo_sw_h) * 0.5f;
                dl.add_rect(sw_x, sw_y, camo_sw_w, camo_sw_h, {swatch_rgb[0], swatch_rgb[1], swatch_rgb[2], 1.0f});
                dl.add_rect_outline(sw_x, sw_y, camo_sw_w, camo_sw_h, 1.0f, kGold);

                const float btn_w = 68.0f * S;
                const float btn_h = 16.0f * S;
                const float btn_y = cy + (ch - btn_h) * 0.5f;
                const float next_x = ix + iw - btn_w - 5.0f * S;
                const float prev_x = next_x - btn_w - 4.0f * S;
                const int camo_count = static_cast<int>(SoldierCamoId::Count);
                if (DrawButton(dl, mouse, prev_x, btn_y, btn_w, btn_h, "< CAMO", 0.74f * S, BtnStyle::Subtle)) {
                    const int cur = static_cast<int>(sel.soldier_camo);
                    sel.soldier_camo = static_cast<SoldierCamoId>((cur + camo_count - 1) % camo_count);
                    deploy.soldier_camo = static_cast<uint8_t>(sel.soldier_camo);
                }
                if (DrawButton(dl, mouse, next_x, btn_y, btn_w, btn_h, "CAMO >", 0.74f * S, BtnStyle::Subtle)) {
                    const int cur = static_cast<int>(sel.soldier_camo);
                    sel.soldier_camo = static_cast<SoldierCamoId>((cur + 1) % camo_count);
                    deploy.soldier_camo = static_cast<uint8_t>(sel.soldier_camo);
                }

                char clbl[96];
                std::snprintf(clbl, sizeof(clbl), "CAMO / SKIN: %s (%s)",
                              SoldierCamoName(sel.soldier_camo, deploy.team),
                              TcSoldierClassName(KitToTcSoldierClass(deploy.kit)));
                const float tx = sw_x + camo_sw_w + 7.0f * S;
                const float max_cw = std::max(40.0f, prev_x - tx - 6.0f * S);
                const float cs = 0.78f * S;
                dl.add_text(tx, cy + (ch - 8.0f * cs) * 0.5f, cs,
                            FitText(clbl, max_cw, cs), kGoldBright, true);
                cy += ch + 3.5f * S;
            }
        }

        // ---- 5. LIVE VISUAL WEAPON PERFORMANCE BARS (Accuracy, Recoil Control, Range/Zoom, Stealth) ----
        {
            const float rem_h = (body_y + body_h - 8.0f * S) - cy;
            if (rem_h >= 72.0f * S) {
                const WeaponUiPerfBars cur_bars  = ComputeWeaponUiPerfBars(deploy.kit, sel);
                const WeaponUiPerfBars base_bars = ComputeWeaponUiPerfBars(deploy.kit, DefaultKitLoadout(deploy.kit));
                const WeaponStatModifiers mods   = ComputeAttachmentModifiers(deploy.kit, sel);

                dl.add_rect(ix, cy, iw, rem_h, {0.024f, 0.042f, 0.068f, 0.96f});
                dl.add_rect_outline(ix, cy, iw, rem_h, 1.2f, WithAlpha(kTeam1Cyan, 0.55f));
                dl.add_rect(ix, cy, iw, 2.0f, kTeam1Cyan);

                const float phdr_y = cy + 6.0f * S;
                dl.add_text(ix + 9.0f * S, phdr_y, 0.88f * S, "WEAPON PERFORMANCE", kGoldBright, true);

                char telem[64];
                std::snprintf(telem, sizeof(telem), "ZOOM %.1fX | VEL %d%%",
                              mods.zoom_mult, static_cast<int>(std::round(mods.muzzle_vel_mult * 100.0f)));
                const float ts_t = 0.78f * S;
                dl.add_text(ix + iw - TextWidth(telem, ts_t) - 9.0f * S, phdr_y + 0.5f * S, ts_t, telem, kTextMuted, true);

                const float bars_y0 = cy + 21.0f * S;
                const float bars_h = std::max(50.0f * S, rem_h - 24.0f * S);
                const float row_step = bars_h / 4.0f;

                struct PerfRow {
                    const char* label;
                    float cur;
                    float base;
                    Vec4 col;
                };
                const PerfRow rows[4] = {
                    { "ACCURACY",       cur_bars.accuracy,       base_bars.accuracy,       {0.22f, 0.82f, 1.00f, 1.0f} },
                    { "RECOIL CTRL",    cur_bars.recoil_control, base_bars.recoil_control, {0.36f, 0.88f, 0.96f, 1.0f} },
                    { "RANGE / ZOOM",   cur_bars.range_zoom,     base_bars.range_zoom,     {0.98f, 0.78f, 0.22f, 1.0f} },
                    { "STEALTH",        cur_bars.stealth,        base_bars.stealth,        {0.26f, 0.94f, 0.56f, 1.0f} }
                };

                const float lbl_w = 104.0f * S;
                const float val_w = 58.0f * S;
                const float bar_x = ix + 9.0f * S + lbl_w;
                const float bar_w = std::max(60.0f * S, iw - lbl_w - val_w - 24.0f * S);
                const float bar_h = clamp_val(row_step * 0.48f, 8.0f * S, 13.0f * S);

                for (int r = 0; r < 4; ++r) {
                    const float ry = bars_y0 + static_cast<float>(r) * row_step;
                    const float by_bar = ry + (row_step - bar_h) * 0.5f;
                    const float lts = 0.82f * S;
                    dl.add_text(ix + 9.0f * S, ry + (row_step - 8.0f * lts) * 0.5f, lts, rows[r].label, kTextPrimary, true);

                    // Track background + subtle 25% grid ticks
                    dl.add_rect(bar_x, by_bar, bar_w, bar_h, {0.06f, 0.10f, 0.15f, 0.96f});
                    dl.add_rect_outline(bar_x, by_bar, bar_w, bar_h, 1.0f, {0.22f, 0.34f, 0.45f, 0.72f});

                    const float c_v = clamp_val(rows[r].cur, 0.0f, 1.0f);
                    const float b_v = clamp_val(rows[r].base, 0.0f, 1.0f);
                    const float min_v = std::min(c_v, b_v);

                    // Base fill up to min(cur, base)
                    if (min_v > 0.005f) {
                        dl.add_rect(bar_x + 1.0f, by_bar + 1.0f, (bar_w - 2.0f) * min_v, bar_h - 2.0f, rows[r].col);
                    }
                    // TC green (+gain) or red (-loss) attachment delta segment!
                    if (c_v > b_v + 0.005f) {
                        const float x0 = bar_x + 1.0f + (bar_w - 2.0f) * b_v;
                        const float dw = (bar_w - 2.0f) * (c_v - b_v);
                        dl.add_rect(x0, by_bar + 1.0f, dw, bar_h - 2.0f, {0.24f, 1.00f, 0.48f, 1.0f});
                    } else if (c_v < b_v - 0.005f) {
                        const float x0 = bar_x + 1.0f + (bar_w - 2.0f) * c_v;
                        const float dw = (bar_w - 2.0f) * (b_v - c_v);
                        dl.add_rect(x0, by_bar + 1.0f, dw, bar_h - 2.0f, {1.00f, 0.28f, 0.22f, 0.85f});
                    }

                    // Crisp specular top sheen & quarter-ticks
                    dl.add_rect(bar_x + 1.0f, by_bar + 1.0f, (bar_w - 2.0f) * c_v, 2.0f, {1.0f, 1.0f, 1.0f, 0.28f});
                    for (int t = 1; t < 4; ++t) {
                        const float tx = bar_x + bar_w * (static_cast<float>(t) * 0.25f);
                        dl.add_rect(tx, by_bar + 1.0f, 1.0f, bar_h - 2.0f, {0.02f, 0.04f, 0.06f, 0.48f});
                    }

                    // Percentage + signed delta readout
                    const int pct = static_cast<int>(std::round(c_v * 100.0f));
                    const int dpct = pct - static_cast<int>(std::round(b_v * 100.0f));
                    char vbuf[24];
                    Vec4 vcol = kTextPrimary;
                    if (dpct > 0) {
                        std::snprintf(vbuf, sizeof(vbuf), "%d%%+%d", pct, dpct);
                        vcol = {0.32f, 1.00f, 0.56f, 1.0f};
                    } else if (dpct < 0) {
                        std::snprintf(vbuf, sizeof(vbuf), "%d%%%d", pct, dpct);
                        vcol = {1.00f, 0.44f, 0.34f, 1.0f};
                    } else {
                        std::snprintf(vbuf, sizeof(vbuf), "%d%%", pct);
                    }
                    const float vts = 0.82f * S;
                    dl.add_text(bar_x + bar_w + 7.0f * S, ry + (row_step - 8.0f * vts) * 0.5f, vts,
                                FitText(vbuf, val_w, vts), vcol, true);
                }
            }
        }
    }

    // ---- COLUMN 3 (RIGHT): INTERACTIVE TACTICAL SPAWN MAP ----
    {
        const float rx = L.right_x;
        const float rw = L.right_w;
        DrawTacticalPanel(dl, rx, body_y, rw, body_h, kPanelBgDeep, kBorderDim, false);

        const float mhdr_h = 26.0f * S;
        dl.add_text(rx + 10.0f * S, body_y + 7.0f * S, 0.98f * S,
                    FitText("TACTICAL MAP - CLICK FRIENDLY FLAG", rw - 20.0f * S, 0.98f * S), kGoldBright, true);

        const float legend_h = 24.0f * S;
        const float map_avail_w = rw - 18.0f * S;
        const float map_avail_h = body_h - mhdr_h - legend_h - 12.0f * S;
        const float map_sz = std::max(140.0f, std::min(map_avail_w, map_avail_h));
        const float map_x = rx + (rw - map_sz) * 0.5f;
        const float map_y = body_y + mhdr_h + (map_avail_h - map_sz) * 0.5f;

        // Emit TacticalMap draw command (rendered by HudRenderer with 512x512 terrain + 4,000 live dots + pulsing CPs!)
        dl.add_tactical_map(map_x, map_y, map_sz, map_sz, deploy.cp_index, deploy.team, true, true);

        // Hit-test & Hover Tooltip for Control Points using exact same world->map transform!
        if (ctx.frame && ncp > 0) {
            MinimapWorldBounds bounds = ctx.minimap_bounds;
            if (!bounds.valid()) {
                const float hx = std::max(64.0f, ctx.terrain_world_x) * 0.5f;
                const float hz = std::max(64.0f, ctx.terrain_world_z) * 0.5f;
                bounds = {-hx, hx, -hz, hz};
            }
            const float b_span_x = std::max(1.0f, bounds.max_x - bounds.min_x);
            const float b_span_z = std::max(1.0f, bounds.max_z - bounds.min_z);
            const float hit_r = std::max(28.0f, map_sz * 0.058f);

            int32_t hovered_cp = -1;
            float best_d2 = hit_r * hit_r;
            Vec2 hovered_pos{};

            for (size_t i = 0; i < ncp; ++i) {
                const auto& cp = ctx.frame->control_points[i];
                const float u = clamp_val((cp.pos.x - bounds.min_x) / b_span_x, 0.02f, 0.98f);
                const float v = clamp_val((bounds.max_z - cp.pos.z) / b_span_z, 0.02f, 0.98f);
                const float sx = map_x + u * map_sz;
                const float sy = map_y + v * map_sz;
                const float dx = mouse.x - sx;
                const float dy = mouse.y - sy;
                const float d2 = dx * dx + dy * dy;
                if (d2 < best_d2) {
                    best_d2 = d2;
                    hovered_cp = static_cast<int32_t>(i);
                    hovered_pos = {sx, sy};
                }
            }

            // Visually highlight the currently selected deployment flag with crisp gold targeting brackets
            if (deploy.cp_index >= 0 && deploy.cp_index < static_cast<int32_t>(ncp)) {
                const auto& sel_cp = ctx.frame->control_points[static_cast<size_t>(deploy.cp_index)];
                const float su = clamp_val((sel_cp.pos.x - bounds.min_x) / b_span_x, 0.02f, 0.98f);
                const float sv = clamp_val((bounds.max_z - sel_cp.pos.z) / b_span_z, 0.02f, 0.98f);
                const float scx = map_x + su * map_sz;
                const float scy = map_y + sv * map_sz;
                const float pulse = 0.5f + 0.5f * std::sin(ctx.time_sec * 6.5f);
                const float br = (16.0f + pulse * 3.0f) * S;
                const float bl = 6.5f * S;
                const float bt = 2.0f * S;
                const Vec4 hl_col = WithAlpha(kGoldBright, 0.85f + 0.15f * pulse);
                dl.add_rect(scx - br, scy - br, bl, bt, hl_col);
                dl.add_rect(scx - br, scy - br, bt, bl, hl_col);
                dl.add_rect(scx + br - bl, scy - br, bl, bt, hl_col);
                dl.add_rect(scx + br - bt, scy - br, bt, bl, hl_col);
                dl.add_rect(scx - br, scy + br - bt, bl, bt, hl_col);
                dl.add_rect(scx - br, scy + br - bl, bt, bl, hl_col);
                dl.add_rect(scx + br - bl, scy + br - bt, bl, bt, hl_col);
                dl.add_rect(scx + br - bt, scy + br - bl, bt, bl, hl_col);

                const char* stag = "SPAWN";
                const float sts = 0.78f * S;
                const float stw = TextWidth(stag, sts) + 8.0f * S;
                const float sth = 13.0f * S;
                const float stx = clamp_val(scx - stw * 0.5f, map_x + 4.0f, map_x + map_sz - stw - 4.0f);
                const float sty = clamp_val(scy + br + 3.0f * S, map_y + 4.0f, map_y + map_sz - sth - 4.0f);
                dl.add_rect(stx, sty, stw, sth, {0.03f, 0.05f, 0.08f, 0.90f});
                dl.add_rect_outline(stx, sty, stw, sth, 1.0f, kGoldBright);
                dl.add_text(stx + 4.0f * S, sty + 2.5f * S, sts, stag, kGoldBright, true);
            }

            if (hovered_cp >= 0) {
                const auto& cp = ctx.frame->control_points[static_cast<size_t>(hovered_cp)];
                const bool can_spawn = is_cp_spawnable(cp);

                char tip[128];
                std::snprintf(tip, sizeof(tip), "FLAG %c: %s [%s]",
                              static_cast<char>('A' + (hovered_cp % 26)),
                              CleanCpLabel(cp.name, hovered_cp).c_str(),
                              can_spawn ? "CLICK TO SPAWN" : "ENEMY HELD");
                const float ts = 0.90f * S;
                std::string fit_tip = FitText(tip, map_sz - 16.0f * S, ts);
                const float tw = TextWidth(fit_tip, ts) + 14.0f * S;
                const float th = 20.0f * S;
                float tx = clamp_val(hovered_pos.x - tw * 0.5f, map_x + 4.0f, map_x + map_sz - tw - 4.0f);
                float ty = hovered_pos.y - 34.0f * S;
                if (ty < map_y + 4.0f) ty = hovered_pos.y + 22.0f * S;

                dl.add_rect(tx, ty, tw, th, {0.025f, 0.045f, 0.075f, 0.95f});
                dl.add_rect_outline(tx, ty, tw, th, 1.3f, can_spawn ? kGoldBright : kTeam2Red);
                dl.add_text(tx + 7.0f * S, ty + (th - 8.0f * ts) * 0.5f, ts, fit_tip, can_spawn ? kGoldBright : kTeam2Red, true);

                if (mouse.lmb_clicked && can_spawn) {
                    deploy.cp_index = hovered_cp;
                    if (CheckDoubleClick(ctx.time_sec, 2000 + hovered_cp)) {
                        act.type = MenuActionType::DeployPlayer;
                        act.deploy_request = deploy;
                    }
                }
            }
        }

        // Map Legend Strip
        const float leg_y = body_y + body_h - legend_h + 3.0f * S;
        float lx_leg = rx + 10.0f * S;
        const float ls = 0.84f * S;
        auto draw_legend_item = [&](const Vec4& col, const char* txt) {
            if (lx_leg + 24.0f * S >= rx + rw - 8.0f * S) return;
            dl.add_rect(lx_leg, leg_y + 2.0f * S, 9.0f * S, 9.0f * S, col);
            std::string fit_l = FitText(txt, (rx + rw - 8.0f * S) - (lx_leg + 13.0f * S), ls);
            dl.add_text(lx_leg + 13.0f * S, leg_y + 2.0f * S, ls, fit_l, kTextMuted, true);
            lx_leg += 13.0f * S + TextWidth(fit_l, ls) + 14.0f * S;
        };
        draw_legend_item(kTeam1Cyan, "US/AIX");
        draw_legend_item(kTeam2Red, "OPFOR");
        draw_legend_item(kGoldBright, "VEHICLES / SPAWN");
    }

    // ---- BOTTOM ACTION BAR ----
    {
        const float by = py + ph - bot_h - 4.0f * S;
        const float bh = 46.0f * S;
        const float back_w = 200.0f * S;
        const float dep_w = 304.0f * S;

        if (DrawButton(dl, mouse, px + pad, by, back_w, bh, "< MAIN MENU", 1.38f * S, BtnStyle::Normal)) {
            act.type = MenuActionType::DisconnectToMainMenu;
        }

        // Center live deployment summary strip
        const float sum_x = px + pad + back_w + 12.0f * S;
        const float sum_w = (px + pw - pad - dep_w - 12.0f * S) - sum_x;
        if (sum_w > 180.0f * S) {
            const KitLoadoutSelection& s = deploy.loadout.for_kit(deploy.kit);
            char sbuf[192];
            std::snprintf(sbuf, sizeof(sbuf), "%s  //  %s  //  [3] %s  [4] %s  [7] %s",
                          KitName(deploy.kit),
                          FormatAttachmentSummary(s).c_str(),
                          KitGadgetShortName(s.gadget1),
                          KitGadgetShortName(s.gadget2),
                          KitGadgetShortName(s.gadget3));
            dl.add_rect(sum_x, by + 4.0f * S, sum_w, bh - 8.0f * S, {0.028f, 0.048f, 0.074f, 0.92f});
            dl.add_rect_outline(sum_x, by + 4.0f * S, sum_w, bh - 8.0f * S, 1.0f, WithAlpha(kBorderSteel, 0.72f));
            const float sts = 0.90f * S;
            std::string fit_s = FitText(sbuf, sum_w - 18.0f * S, sts);
            dl.add_text(sum_x + (sum_w - TextWidth(fit_s, sts)) * 0.5f,
                        by + (bh - 8.0f * sts) * 0.5f, sts, fit_s, kTeam1Cyan, true);
        }

        const bool trigger_deploy =
            DrawButton(dl, mouse, px + pw - pad - dep_w, by, dep_w, bh, "DONE - DEPLOY [ENTER]", 1.44f * S, BtnStyle::PrimaryCta) ||
            mouse.enter ||
            (mouse.typed_char == ' ');
        if (trigger_deploy) {
            act.type = MenuActionType::DeployPlayer;
            act.deploy_request = deploy;
        }
    }

    DrawStatusBanner(ctx, dl, W, H, S);
    return act;
}

// ============================================================================
// 7. Playing Overlay (Tab Scoreboard + Status Banner)
// ============================================================================
MenuAction MenuSystem::Impl::BuildPlayingOverlay(
    const MenuContext& ctx, const UiMouseInput&, UiDrawList& dl, float W, float H, float S)
{
    MenuAction act;
    dl.draw_ingame_hud = true;
    dl.show_cursor = false;

    if (ctx.frame && ctx.frame->hud.show_scoreboard) {
        DrawScoreboard(ctx, dl, W, H, S);
    }

    DrawStatusBanner(ctx, dl, W, H, S);
    return act;
}

void MenuSystem::Impl::DrawScoreboard(const MenuContext& ctx, UiDrawList& dl, float W, float H, float S_in) {
    if (!ctx.frame) return;
    const float S = std::min(S_in, std::min((W - 40.0f) / 1060.0f, (H - 40.0f) / 540.0f));
    const auto& hud = ctx.frame->hud;
    const auto& st = ctx.frame->stats;

    const float pw = 1060.0f * S;
    const float ph = 540.0f * S;
    const float px = (W - pw) * 0.5f;
    const float py = (H - ph) * 0.5f;

    DrawTacticalPanel(dl, px, py, pw, ph, {0.032f, 0.052f, 0.080f, 0.90f}, kBorderSteel, true);

    char right_hdr[96];
    if (hud.is_multiplayer) {
        std::snprintf(right_hdr, sizeof(right_hdr), "MULTIPLAYER  |  PING %.0fms  |  %u LIVE", hud.ping_ms, st.team1_alive + st.team2_alive);
    } else {
        std::snprintf(right_hdr, sizeof(right_hdr), "%s  |  %u LIVE SOLDIERS", GameModeName(match.mode), st.team1_alive + st.team2_alive);
    }
    char left_hdr[96];
    std::snprintf(left_hdr, sizeof(left_hdr), "SCOREBOARD // %s", PrettyMapName(st.map_name.empty() ? match.map_name : st.map_name).c_str());

    const float hdr_h = 42.0f * S;
    DrawPanelHeader(dl, px, py, pw, hdr_h, left_hdr, right_hdr, S);

    // Split scoreboard entries into Team 1 and Team 2
    std::vector<ScoreboardEntry> t1_rows, t2_rows;
    const uint32_t cnt = std::min<uint32_t>(hud.scoreboard_count, 24u);
    bool has_human = false;
    for (uint32_t i = 0; i < cnt; ++i) {
        const auto& e = hud.scoreboard[i];
        if (e.is_human) has_human = true;
        if (e.team == 2) t2_rows.push_back(e);
        else t1_rows.push_back(e);
    }
    if (!has_human) {
        ScoreboardEntry me{};
        std::snprintf(me.name, sizeof(me.name), "YOU (COMMANDER)");
        me.team = hud.player_team ? hud.player_team : 1;
        me.is_human = 1;
        me.kills = static_cast<uint16_t>(std::max(0, hud.kills));
        me.deaths = static_cast<uint16_t>(std::max(0, hud.deaths));
        me.score = hud.score;
        if (me.team == 2) t2_rows.push_back(me);
        else t1_rows.push_back(me);
    }

    auto sort_desc = [](std::vector<ScoreboardEntry>& v) {
        std::sort(v.begin(), v.end(), [](const ScoreboardEntry& a, const ScoreboardEntry& b) {
            if (a.score != b.score) return a.score > b.score;
            return a.kills > b.kills;
        });
    };
    sort_desc(t1_rows);
    sort_desc(t2_rows);

    const float pad = 14.0f * S;
    const float col_gap = 14.0f * S;
    const float col_w = (pw - pad * 2.0f - col_gap) * 0.5f;
    const float col_y = py + hdr_h + 12.0f * S;
    const float col_h = ph - hdr_h - 24.0f * S;

    auto draw_team_col = [&](float cx, uint8_t team, const char* title, int32_t tickets, uint32_t alive, const std::vector<ScoreboardEntry>& rows) {
        dl.add_rect(cx, col_y, col_w, col_h, kPanelBgDeep);
        dl.add_rect_outline(cx, col_y, col_w, col_h, 1.2f, WithAlpha(TeamCol(team), 0.72f));

        // Team header bar
        const float th = 38.0f * S;
        dl.add_rect(cx, col_y, col_w, th, WithAlpha(TeamCol(team), 0.24f));
        dl.add_rect(cx, col_y, 5.0f, th, TeamCol(team));
        const float fsz = 22.0f * S;
        dl.add_sprite(cx + 10.0f * S, col_y + (th - fsz) * 0.5f, fsz, fsz,
                      (team == 1) ? TcUiSpriteId::FactionUs : TcUiSpriteId::FactionRu, TeamCol(team), 0u);
        dl.add_text(cx + 38.0f * S, col_y + (th - 8.0f * 1.12f * S) * 0.5f, 1.12f * S, title, TeamCol(team), true);

        char tstat[64];
        std::snprintf(tstat, sizeof(tstat), "TIX %d | LIVE %u", tickets, alive);
        dl.add_text(cx + col_w - TextWidth(tstat, 0.96f * S) - 10.0f * S, col_y + (th - 8.0f * 0.96f * S) * 0.5f, 0.96f * S, tstat, kTextPrimary, true);

        // Column labels
        const float ch_y = col_y + th + 4.0f * S;
        const float c_name = cx + 10.0f * S;
        const float c_k = cx + col_w * 0.58f;
        const float c_d = cx + col_w * 0.70f;
        const float c_s = cx + col_w * 0.82f;
        const float hs = 0.94f * S;
        dl.add_text(c_name, ch_y, hs, "SOLDIER", kGoldBright, true);
        dl.add_text(c_k, ch_y, hs, "K", kGoldBright, true);
        dl.add_text(c_d, ch_y, hs, "D", kGoldBright, true);
        dl.add_text(c_s, ch_y, hs, "SCORE", kGoldBright, true);
        dl.add_rect(cx + 6.0f, ch_y + 15.0f * S, col_w - 12.0f, 1.0f, kBorderDim);

        // Rows
        const float ry0 = ch_y + 19.0f * S;
        const float rh = 30.0f * S;
        const size_t max_r = std::min<size_t>(rows.size(), static_cast<size_t>(std::max(1.0f, (col_y + col_h - ry0 - 6.0f) / rh)));
        const float rs = 0.98f * S;
        for (size_t i = 0; i < max_r; ++i) {
            const auto& e = rows[i];
            const float ry = ry0 + static_cast<float>(i) * rh;
            if (e.is_human) {
                dl.add_rect(cx + 4.0f, ry, col_w - 8.0f, rh - 2.0f, {0.42f, 0.32f, 0.08f, 0.72f});
                dl.add_rect_outline(cx + 4.0f, ry, col_w - 8.0f, rh - 2.0f, 1.2f, kGoldBright);
            } else if (i % 2 == 0) {
                dl.add_rect(cx + 4.0f, ry, col_w - 8.0f, rh - 2.0f, {0.055f, 0.088f, 0.125f, 0.60f});
            }

            const Vec4 tc = e.is_human ? kGoldBright : kTextPrimary;
            const float ty = ry + (rh - 2.0f - 8.0f * rs) * 0.5f;
            std::string nm = e.name[0] ? std::string(e.name) : "TROOPER";
            dl.add_text(c_name, ty, rs, FitText(nm, (c_k - c_name) - 8.0f * S, rs), tc, true);

            char kb[16], db[16], sb[24];
            std::snprintf(kb, sizeof(kb), "%u", e.kills);
            std::snprintf(db, sizeof(db), "%u", e.deaths);
            std::snprintf(sb, sizeof(sb), "%d", e.score);
            dl.add_text(c_k, ty, rs, kb, tc, true);
            dl.add_text(c_d, ty, rs, db, kTextMuted, true);
            dl.add_text(c_s, ty, rs, sb, e.is_human ? kGoldBright : TeamCol(team), true);
        }
    };

    draw_team_col(px + pad, 1, "US / AIX", st.team1_tickets, st.team1_alive, t1_rows);
    draw_team_col(px + pad + col_w + col_gap, 2, "OPFOR", st.team2_tickets, st.team2_alive, t2_rows);
}

// ============================================================================
// 8. PauseMenu (Esc In-Game)
// ============================================================================
MenuAction MenuSystem::Impl::BuildPauseMenu(
    const MenuContext& ctx, const UiMouseInput& mouse, UiDrawList& dl, float W, float H, float S_in)
{
    const float S = std::min(S_in, std::min((W - 40.0f) / 480.0f, (H - 40.0f) / 410.0f));
    MenuAction act;
    dl.draw_ingame_hud = true;
    dl.show_cursor = true;

    if (mouse.escape) {
        act.type = MenuActionType::ResumeGame;
        return act;
    }

    dl.add_rect(0.0f, 0.0f, W, H, {0.02f, 0.03f, 0.05f, 0.62f});

    const float pw = 480.0f * S;
    const float ph = 410.0f * S;
    const float px = (W - pw) * 0.5f;
    const float py = (H - ph) * 0.5f;

    DrawTacticalPanel(dl, px, py, pw, ph, kPanelBgDeep, kBorderSteel, true);
    DrawPanelHeader(dl, px, py, pw, 48.0f * S, "MISSION PAUSED", ctx.is_multiplayer ? "MP" : "SP", S);

    const float pad = 24.0f * S;
    const float bw = pw - pad * 2.0f;
    const float bh = 50.0f * S;
    const float gap = 12.0f * S;
    float by = py + 68.0f * S;
    const float ts = 1.50f * S;

    if (DrawButton(dl, mouse, px + pad, by, bw, bh, "RESUME BATTLE", ts, BtnStyle::PrimaryCta)) {
        act.type = MenuActionType::ResumeGame;
    }
    by += bh + gap;

    if (DrawButton(dl, mouse, px + pad, by, bw, bh, "CUSTOMIZE KIT / DEPLOY", ts, BtnStyle::Normal)) {
        act.type = MenuActionType::OpenDeployScreen;
    }
    by += bh + gap;

    if (DrawButton(dl, mouse, px + pad, by, bw, bh, "SWITCH TEAM", ts, BtnStyle::Normal)) {
        act.type = MenuActionType::SwitchTeam;
        act.deploy_request = deploy;
    }
    by += bh + gap;

    if (DrawButton(dl, mouse, px + pad, by, bw, bh, "OPTIONS", ts, BtnStyle::Normal)) {
        options_return_screen = AppScreen::PauseMenu;
        screen = AppScreen::Options;
    }
    by += bh + gap;

    if (DrawButton(dl, mouse, px + pad, by, bw, bh, "DISCONNECT TO MAIN MENU", ts, BtnStyle::Danger)) {
        act.type = MenuActionType::DisconnectToMainMenu;
    }

    return act;
}

// ============================================================================
// 9. DeathCam (Sleek TC Killcam Overlay — Bottom-Right Deploy Button Only)
// ============================================================================
MenuAction MenuSystem::Impl::BuildDeathCam(
    const MenuContext& ctx, const UiMouseInput& mouse, UiDrawList& dl, float W, float H, float S_in)
{
    (void)ctx;
    const float S = std::min(S_in, std::min((W - 40.0f) / 460.0f, (H - 40.0f) / 260.0f));
    MenuAction act;
    dl.draw_ingame_hud = false;
    dl.show_cursor = true;

    const float btn_w = 248.0f * S;
    const float btn_h = 46.0f * S;
    if (DrawButton(dl, mouse, W - btn_w - 24.0f * S, H - btn_h - 24.0f * S, btn_w, btn_h, "DEPLOY SCREEN >", 1.44f * S, BtnStyle::Normal) ||
        mouse.enter || (mouse.typed_char == ' '))
    {
        act.type = MenuActionType::OpenDeployScreen;
    }

    return act;
}

// ============================================================================
// 10. RoundEnd (VICTORY / DEFEAT Summary + Play Again / Next Map / Main Menu)
// ============================================================================
MenuAction MenuSystem::Impl::BuildRoundEnd(
    const MenuContext& ctx, const UiMouseInput& mouse, UiDrawList& dl, float W, float H, float S_in)
{
    const float S = std::min(S_in, std::min((W - 40.0f) / 860.0f, (H - 40.0f) / 500.0f));
    MenuAction act;
    dl.draw_ingame_hud = false;
    dl.show_cursor = true;

    dl.add_rect(0.0f, 0.0f, W, H, {0.02f, 0.035f, 0.055f, 0.72f});

    const uint8_t winner = ctx.frame ? ctx.frame->hud.winner_team : 1;
    const uint8_t pteam = ctx.frame ? (ctx.frame->hud.player_team ? ctx.frame->hud.player_team : 1) : deploy.team;
    const bool victory = (winner == pteam);
    const Vec4 banner_col = (winner == 0) ? kGoldBright : (victory ? kGoldBright : kTeam2Red);

    const float pw = 860.0f * S;
    const float ph = 500.0f * S;
    const float px = (W - pw) * 0.5f;
    const float py = (H - ph) * 0.5f;

    DrawTacticalPanel(dl, px, py, pw, ph, kPanelBgDeep, banner_col, true);

    // Big VICTORY / DEFEAT header banner
    const float top_h = 104.0f * S;
    dl.add_rect(px, py, pw, top_h, victory ? Vec4{0.10f, 0.22f, 0.30f, 0.92f} : Vec4{0.28f, 0.08f, 0.07f, 0.92f});
    dl.add_rect(px, py + top_h - 2.0f, pw, 2.0f, banner_col);

    const std::string title = (winner == 0) ? "ROUND COMPLETE" : (victory ? "VICTORY" : "DEFEAT");
    const float ts = 2.40f * S;
    dl.add_text(px + (pw - TextWidth(title, ts)) * 0.5f, py + 24.0f * S, ts, title, banner_col, true);

    const std::string sub = (winner == 1)
        ? "US / AIX COALITION FORCES HAVE SECURED THE SECTOR"
        : ((winner == 2) ? "OPFOR FORCES HAVE OVERRUN THE TURNCOAT" : "CEASEFIRE DECLARED");
    const float ss = 1.06f * S;
    dl.add_text(px + (pw - TextWidth(sub, ss)) * 0.5f, py + 66.0f * S, ss, sub, kTextPrimary, true);

    // Battle Stats & Player Record Cards
    const float pad = 22.0f * S;
    const float card_y = py + top_h + 20.0f * S;
    const float card_h = ph - top_h - 104.0f * S;
    const float card_w = (pw - pad * 3.0f) * 0.5f;

    // Left Card: Final War Tally
    {
        DrawTacticalPanel(dl, px + pad, card_y, card_w, card_h, kPanelBg, kBorderDim, false);
        dl.add_text(px + pad + 14.0f * S, card_y + 11.0f * S, 1.10f * S, "FINAL BATTLE TALLY", kGoldBright, true);
        dl.add_rect(px + pad + 12.0f * S, card_y + 33.0f * S, card_w - 24.0f * S, 1.0f, kBorderDim);

        const int32_t t1_tix = ctx.frame ? ctx.frame->stats.team1_tickets : 0;
        const int32_t t2_tix = ctx.frame ? ctx.frame->stats.team2_tickets : 0;
        const uint32_t t1_cas = ctx.frame ? ctx.frame->stats.team1_casualties : 0;
        const uint32_t t2_cas = ctx.frame ? ctx.frame->stats.team2_casualties : 0;

        char l1[96], l2[96], l3[96], l4[96];
        std::snprintf(l1, sizeof(l1), "US / AIX TICKETS:  %d", t1_tix);
        std::snprintf(l2, sizeof(l2), "US / AIX KIA:      %u", t1_cas);
        std::snprintf(l3, sizeof(l3), "OPFOR TICKETS:     %d", t2_tix);
        std::snprintf(l4, sizeof(l4), "OPFOR KIA:         %u", t2_cas);

        const float ls = 1.04f * S;
        dl.add_text(px + pad + 14.0f * S, card_y + 48.0f * S, ls, l1, kTeam1Cyan, true);
        dl.add_text(px + pad + 14.0f * S, card_y + 76.0f * S, ls, l2, kTextMuted, true);
        dl.add_text(px + pad + 14.0f * S, card_y + 114.0f * S, ls, l3, kTeam2Red, true);
        dl.add_text(px + pad + 14.0f * S, card_y + 142.0f * S, ls, l4, kTextMuted, true);
    }

    // Right Card: Your Combat Record
    {
        const float rx = px + pad * 2.0f + card_w;
        DrawTacticalPanel(dl, rx, card_y, card_w, card_h, kPanelBg, kBorderDim, false);
        dl.add_text(rx + 14.0f * S, card_y + 11.0f * S, 1.10f * S, "YOUR SERVICE RECORD", kGoldBright, true);
        dl.add_rect(rx + 12.0f * S, card_y + 33.0f * S, card_w - 24.0f * S, 1.0f, kBorderDim);

        const int32_t kills = ctx.frame ? ctx.frame->hud.kills : 0;
        const int32_t deaths = ctx.frame ? ctx.frame->hud.deaths : 0;
        const int32_t score = ctx.frame ? ctx.frame->hud.score : 0;
        const float kd = static_cast<float>(kills) / static_cast<float>(std::max(1, deaths));

        char r1[64], r2[64], r3[64], r4[64];
        std::snprintf(r1, sizeof(r1), "SCORE:       %d", score);
        std::snprintf(r2, sizeof(r2), "KILLS:       %d", kills);
        std::snprintf(r3, sizeof(r3), "DEATHS:      %d", deaths);
        std::snprintf(r4, sizeof(r4), "K/D RATIO:   %.2f", kd);

        const float ls = 1.04f * S;
        dl.add_text(rx + 14.0f * S, card_y + 48.0f * S, ls, r1, kGoldBright, true);
        dl.add_text(rx + 14.0f * S, card_y + 78.0f * S, ls, r2, kTextPrimary, true);
        dl.add_text(rx + 14.0f * S, card_y + 108.0f * S, ls, r3, kTextMuted, true);
        dl.add_text(rx + 14.0f * S, card_y + 138.0f * S, ls, r4, kTeam1Cyan, true);
    }

    // Bottom Action Buttons: PLAY AGAIN | NEXT MAP | MAIN MENU
    {
        const float by = py + ph - 64.0f * S;
        const float bh = 48.0f * S;
        const float gap = 14.0f * S;
        const float bw = (pw - pad * 2.0f - gap * 2.0f) / 3.0f;

        if (DrawButton(dl, mouse, px + pad, by, bw, bh, "PLAY AGAIN", 1.48f * S, BtnStyle::PrimaryCta)) {
            act.type = MenuActionType::PlayAgain;
            act.match_config = match;
        }
        if (DrawButton(dl, mouse, px + pad + bw + gap, by, bw, bh, "NEXT MAP >", 1.48f * S, BtnStyle::Normal)) {
            act.type = MenuActionType::NextMap;
            act.match_config = match;
        }
        if (DrawButton(dl, mouse, px + pad + (bw + gap) * 2.0f, by, bw, bh, "MAIN MENU", 1.48f * S, BtnStyle::Danger)) {
            act.type = MenuActionType::DisconnectToMainMenu;
        }
    }

    return act;
}

void MenuSystem::Impl::DrawStatusBanner(const MenuContext& ctx, UiDrawList& dl, float W, float H, float S_in) {
    if (ctx.status_banner.empty()) return;
    const float S = std::min(S_in, std::min((W - 36.0f) / 760.0f, (H - 36.0f) / 400.0f));
    const float ts = 1.08f * S;
    std::string fit = FitText(ctx.status_banner, W * 0.72f, ts);
    const float bw = TextWidth(fit, ts) + 28.0f * S;
    const float bh = 28.0f * S;
    const float bx = (W - bw) * 0.5f;
    const float by = (screen == AppScreen::Playing) ? 78.0f * S : (H - bh - 98.0f * S);
    dl.add_rect(bx, by, bw, bh, {0.04f, 0.07f, 0.11f, 0.92f});
    dl.add_rect_outline(bx, by, bw, bh, 1.4f, kGold);
    dl.add_text(bx + 14.0f * S, by + (bh - 8.0f * ts) * 0.5f, ts, fit, kGoldBright, true);
}

// ============================================================================
// Public MenuSystem Methods
// ============================================================================
MenuSystem::MenuSystem() : impl_(std::make_unique<Impl>()) {}
MenuSystem::~MenuSystem() = default;

void MenuSystem::SetScreen(AppScreen screen) {
    impl_->screen = screen;
    impl_->last_ctx_screen = screen;
    impl_->has_synced_ctx = true;
}

AppScreen MenuSystem::GetScreen() const {
    return impl_->screen;
}

void MenuSystem::SetMatchConfig(const MatchConfig& cfg) {
    impl_->match = impl_->loading = cfg;
}

const MatchConfig& MenuSystem::GetMatchConfig() const {
    return impl_->match;
}

void MenuSystem::SetOptions(const OptionsState& opts) {
    impl_->options = opts;
}

const OptionsState& MenuSystem::GetOptions() const {
    return impl_->options;
}

void MenuSystem::SetTcRules(bool on) {
    impl_->deploy.loadout.SetTcRules(on);
}

void MenuSystem::SetDeploySelection(const DeployRequest& req) {
    impl_->deploy = req;
}

const DeployRequest& MenuSystem::GetDeploySelection() const {
    return impl_->deploy;
}

void MenuSystem::SetDirectIp(const std::string& ip_and_port) {
    impl_->direct_ip = ip_and_port;
}

void MenuSystem::OpenTcPage(uint8_t page) { impl_->tc.OpenPage(static_cast<TcPage>(page)); }
bool MenuSystem::ShowsTcScreens() const { return impl_->on_tc; }
bool MenuSystem::ListensForKey() const { return impl_->screen == AppScreen::Options && impl_->tc.ListensForKey(); }
int32_t MenuSystem::TcWatchedMate() const { return impl_->on_tc ? impl_->tc.WatchedMate() : -1; }
uint8_t MenuSystem::TcWantsSpy() const { return !impl_->on_tc ? uint8_t{0} : impl_->deploy.spy ? uint8_t{2} : static_cast<uint8_t>(impl_->tc.WantsSpy() ? 1 : 0); }

MenuAction MenuSystem::UpdateAndBuildDrawList(
    const MenuContext& ctx,
    const UiMouseInput& pressed,
    UiDrawList& out_draw)
{
    UiMouseInput mouse = pressed;
    if (ListensForKey()) { // then a key is nothing but a key
        mouse = {};
        mouse.x = pressed.x;
        mouse.y = pressed.y;
        mouse.wheel_delta = pressed.wheel_delta;
        mouse.key = pressed.key;
    }
    out_draw.clear();
    out_draw.cursor_x = mouse.x;
    out_draw.cursor_y = mouse.y;

    // Synchronize external screen transitions from main.cpp while preserving internal menu navigation
    if (!impl_->has_synced_ctx || ctx.screen != impl_->last_ctx_screen) {
        impl_->screen = ctx.screen;
        impl_->last_ctx_screen = ctx.screen;
        impl_->has_synced_ctx = true;
        impl_->sp_auto_scrolled = false;
    }
    if (impl_->screen != AppScreen::Options) impl_->tc.StopTyping();

    // Nobody takes the third or fourth squad of Squad Deathmatch along into a mode with two sides
    if (SidesOf(impl_->match.mode) <= 2u && (ctx.frame == nullptr || ctx.frame->hud.tc.side == 0u)) impl_->deploy.team = UniformOf(impl_->deploy.team);

    // Track ctx.user_ui_scale changes cleanly without treating 1.0f as a magic sentinel:
    // if the caller changed ctx.user_ui_scale (or explicitly supplied a non-1.0f override on init),
    // adopt it; otherwise preserve impl_->options.ui_scale (e.g. edited via Options slider).
    const float clamped_ctx_scale = ClampUserUiScale(ctx.user_ui_scale);
    if (!impl_->has_last_ctx_user_scale) {
        impl_->last_ctx_user_scale = clamped_ctx_scale;
        impl_->has_last_ctx_user_scale = true;
        if (std::abs(clamped_ctx_scale - 1.0f) > 1e-4f) {
            impl_->options.ui_scale = clamped_ctx_scale;
        }
    } else if (std::abs(clamped_ctx_scale - impl_->last_ctx_user_scale) > 1e-4f) {
        impl_->last_ctx_user_scale = clamped_ctx_scale;
        impl_->options.ui_scale = clamped_ctx_scale;
    }

    const float W = static_cast<float>(std::max<uint32_t>(320u, ctx.screen_w));
    const float H = static_cast<float>(std::max<uint32_t>(240u, ctx.screen_h));
    const float active_user_scale = impl_->options.ui_scale;
    const float S = clamp_val(1.5f * ComputeEffectiveUiScale(static_cast<uint32_t>(W), static_cast<uint32_t>(H), active_user_scale), 0.96f, 3.60f);

    if (TcFront::Handles(impl_->screen, impl_->options_return_screen)) {
        impl_->on_tc = false;
        const MenuAction act = impl_->front.Build(ctx, mouse, out_draw, impl_->tc,
                                                  { impl_->screen, impl_->match, impl_->loading, impl_->deploy, impl_->options, impl_->direct_ip });
        if (impl_->screen == AppScreen::Options) impl_->options_return_screen = AppScreen::MainMenu;
        return act;
    }
    impl_->on_tc = TcMenu::Handles(ctx, impl_->screen);
    if (impl_->on_tc) {
        return impl_->tc.Build(ctx, mouse, out_draw, impl_->deploy, impl_->options, impl_->screen, impl_->options_return_screen);
    }

    switch (impl_->screen) {
    case AppScreen::MainMenu:
        return impl_->BuildMainMenu(ctx, mouse, out_draw, W, H, S);
    case AppScreen::SingleplayerSetup:
        return impl_->BuildSingleplayerSetup(ctx, mouse, out_draw, W, H, S);
    case AppScreen::ServerBrowser:
        return impl_->BuildServerBrowser(ctx, mouse, out_draw, W, H, S);
    case AppScreen::Options:
        return impl_->BuildOptions(ctx, mouse, out_draw, W, H, S);
    case AppScreen::Loading:
        if (TcMenu::HasPictures() && DrawTcLoading(ctx, impl_->loading, out_draw)) {
            MenuAction act;
            if (mouse.escape) act.type = MenuActionType::DisconnectToMainMenu; // tired of waiting for a server
            return act;
        }
        return impl_->BuildLoading(ctx, mouse, out_draw, W, H, S);
    case AppScreen::DeployScreen:
        return impl_->BuildDeployScreen(ctx, mouse, out_draw, W, H, S);
    case AppScreen::Playing:
        return impl_->BuildPlayingOverlay(ctx, mouse, out_draw, W, H, S);
    case AppScreen::PauseMenu:
        return impl_->BuildPauseMenu(ctx, mouse, out_draw, W, H, S);
    case AppScreen::DeathCam:
        return impl_->BuildDeathCam(ctx, mouse, out_draw, W, H, S);
    case AppScreen::RoundEnd:
        return impl_->BuildRoundEnd(ctx, mouse, out_draw, W, H, S);
    default:
        out_draw.draw_ingame_hud = true;
        out_draw.show_cursor = false;
        return MenuAction{};
    }
}

// ============================================================================
// Sprint 6: Turncoat Commo-Rose Tactical Radial Command Wheel
// ============================================================================
CommoRoseLayout ComputeCommoRoseLayout(float screen_w, float screen_h, float user_ui_scale) {
    const float W = std::max(320.0f, screen_w);
    const float H = std::max(240.0f, screen_h);
    const float S_raw = clamp_val(1.5f * ComputeEffectiveUiScale(static_cast<uint32_t>(W), static_cast<uint32_t>(H), user_ui_scale), 0.90f, 3.60f);
    const float S = std::min(S_raw, std::min((W - 24.0f) / 690.0f, (H - 24.0f) / 410.0f));

    CommoRoseLayout lay;
    lay.cx = W * 0.5f;
    lay.cy = H * 0.5f;
    lay.scale = S;
    lay.hub_radius = 52.0f * S;
    lay.outer_radius = 126.0f * S;

    const float cw = 198.0f * S;
    const float ch = 54.0f * S;
    auto make_slot = [&](float sx, float sy) -> CommoRoseSlotRect {
        return {sx - cw * 0.5f, sy - ch * 0.5f, cw, ch};
    };

    // Balanced octagonal tactical layout with generous non-overlapping spacing at 720p..4K:
    //   0: Top          -> [1] ATTACK FLAG
    //   1: Top-Right    -> [B] CALL ARTILLERY
    //   2: Right        -> [3] FOLLOW ME
    //   3: Bottom-Right -> [U] LAUNCH UAV
    //   4: Bottom       -> [Q] MEDKIT / AMMO
    //   5: Left         -> [2] DEFEND FLAG
    lay.slots[0] = make_slot(lay.cx,               lay.cy - 168.0f * S);
    lay.slots[1] = make_slot(lay.cx + 216.0f * S,  lay.cy - 92.0f * S);
    lay.slots[2] = make_slot(lay.cx + 238.0f * S,  lay.cy);
    lay.slots[3] = make_slot(lay.cx + 216.0f * S,  lay.cy + 92.0f * S);
    lay.slots[4] = make_slot(lay.cx,               lay.cy + 168.0f * S);
    lay.slots[5] = make_slot(lay.cx - 226.0f * S,  lay.cy);

    return lay;
}

CommoRoseResult UpdateCommoRose(
    const UiMouseInput& mouse,
    float screen_w,
    float screen_h,
    const PlayerHudState& hud,
    UiDrawList& out_ui,
    float user_ui_scale)
{
    CommoRoseResult res;
    if (!hud.commo_rose_open) {
        return res;
    }

    const CommoRoseLayout lay = ComputeCommoRoseLayout(screen_w, screen_h, user_ui_scale);
    const float S = lay.scale;
    const float cx = lay.cx;
    const float cy = lay.cy;

    out_ui.show_cursor = true;
    out_ui.cursor_x = mouse.x;
    out_ui.cursor_y = mouse.y;

    // 1. Subtle translucent radial tactical backdrop & octagonal reticle rings
    auto draw_octagon_fill = [&](float ox, float oy, float rad, const Vec4& col) {
        constexpr int kSegs = 8;
        const float start_ang = kPi / 8.0f;
        for (int i = 0; i < kSegs; ++i) {
            const float a0 = start_ang + static_cast<float>(i) * (kTwoPi / static_cast<float>(kSegs));
            const float a1 = start_ang + static_cast<float>(i + 1) * (kTwoPi / static_cast<float>(kSegs));
            out_ui.add_triangle(
                ox, oy,
                ox + std::cos(a0) * rad, oy + std::sin(a0) * rad,
                ox + std::cos(a1) * rad, oy + std::sin(a1) * rad,
                col);
        }
    };
    auto draw_octagon_outline = [&](float ox, float oy, float rad, float thick, const Vec4& col) {
        constexpr int kSegs = 8;
        const float start_ang = kPi / 8.0f;
        for (int i = 0; i < kSegs; ++i) {
            const float a0 = start_ang + static_cast<float>(i) * (kTwoPi / static_cast<float>(kSegs));
            const float a1 = start_ang + static_cast<float>(i + 1) * (kTwoPi / static_cast<float>(kSegs));
            out_ui.add_line(
                ox + std::cos(a0) * rad, oy + std::sin(a0) * rad,
                ox + std::cos(a1) * rad, oy + std::sin(a1) * rad,
                thick, col);
        }
    };

    // Subtle dark slate octagonal backdrop wheel behind spokes
    draw_octagon_fill(cx, cy, lay.outer_radius * 1.18f, {0.025f, 0.042f, 0.068f, 0.56f});
    draw_octagon_outline(cx, cy, lay.outer_radius * 1.18f, 1.5f, WithAlpha(kBorderSteel, 0.60f));
    draw_octagon_outline(cx, cy, lay.outer_radius * 0.86f, 1.0f, WithAlpha(kTeam1Cyan, 0.32f));

    // Define the 6 Commo-Rose slices
    struct SliceDef {
        const char* key_badge;
        const char* title;
        std::string subtitle;
        Vec4 accent;
        Vec4 sub_col;
        float progress; // < 0 means no progress bar, [0..1] shows cooldown/status fill
        bool on_cooldown;
    };

    const auto& cmd = hud.commander;
    std::string arty_sub = "READY";
    Vec4 arty_sub_col = {0.38f, 1.0f, 0.54f, 1.0f};
    float arty_prog = -1.0f;
    bool arty_cd = false;
    if (cmd.arty_active) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "ACTIVE %ds", static_cast<int>(std::ceil(std::max(0.0f, cmd.arty_remaining))));
        arty_sub = buf;
        arty_sub_col = {1.0f, 0.36f, 0.28f, 1.0f};
    } else if (cmd.arty_cooldown > 0.05f) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "COOLDOWN %ds", static_cast<int>(std::ceil(cmd.arty_cooldown)));
        arty_sub = buf;
        arty_sub_col = kTextMuted;
        arty_prog = 1.0f - clamp_val(cmd.arty_cooldown / std::max(1.0f, cmd.arty_max_cooldown), 0.0f, 1.0f);
        arty_cd = true;
    }

    std::string uav_sub = "READY";
    Vec4 uav_sub_col = {0.34f, 1.0f, 0.62f, 1.0f};
    float uav_prog = -1.0f;
    bool uav_cd = false;
    if (cmd.uav_active) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "SCAN %ds", static_cast<int>(std::ceil(std::max(0.0f, cmd.uav_remaining))));
        uav_sub = buf;
        uav_sub_col = {0.30f, 1.0f, 0.65f, 1.0f};
    } else if (cmd.uav_cooldown > 0.05f) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "COOLDOWN %ds", static_cast<int>(std::ceil(cmd.uav_cooldown)));
        uav_sub = buf;
        uav_sub_col = kTextMuted;
        uav_prog = 1.0f - clamp_val(cmd.uav_cooldown / std::max(1.0f, cmd.uav_max_cooldown), 0.0f, 1.0f);
        uav_cd = true;
    }

    const SliceDef defs[6] = {
        { "[1]", "ATTACK FLAG",    "SQUAD ASSAULT",  {1.00f, 0.78f, 0.20f, 1.0f}, {1.00f, 0.88f, 0.48f, 0.95f}, -1.0f, false },
        { "[B]", "CALL ARTILLERY", arty_sub,         {0.98f, 0.28f, 0.22f, 1.0f}, arty_sub_col,                 arty_prog, arty_cd },
        { "[3]", "FOLLOW ME",      "RALLY SQUAD",    {0.28f, 0.95f, 0.48f, 1.0f}, {0.58f, 0.98f, 0.70f, 0.95f}, -1.0f, false },
        { "[U]", "LAUNCH UAV",     uav_sub,          {0.18f, 0.92f, 0.64f, 1.0f}, uav_sub_col,                  uav_prog,  uav_cd  },
        { "[Q]", "MEDKIT / AMMO",  "DEPLOY SUPPORT", {0.72f, 0.88f, 1.00f, 1.0f}, {0.80f, 0.92f, 1.00f, 0.95f}, -1.0f, false },
        { "[2]", "DEFEND FLAG",    "HOLD POSITION",  {0.24f, 0.84f, 1.00f, 1.0f}, {0.58f, 0.92f, 1.00f, 0.95f}, -1.0f, false }
    };

    // Determine hovered slice
    int hovered_idx = -1;
    for (int i = 0; i < 6; ++i) {
        const auto& r = lay.slots[i];
        if (PointInRect(mouse.x, mouse.y, r.x, r.y, r.w, r.h)) {
            hovered_idx = i;
            break;
        }
    }

    // 2. Connecting tactical spokes from center hub rim to each slice card
    for (int i = 0; i < 6; ++i) {
        const auto& r = lay.slots[i];
        const float scx = r.x + r.w * 0.5f;
        const float scy = r.y + r.h * 0.5f;
        const float dx = scx - cx;
        const float dy = scy - cy;
        const float len = std::max(1.0f, std::sqrt(dx * dx + dy * dy));
        const float ux = dx / len;
        const float uy = dy / len;

        // Anchor spoke from center hub outer edge toward card center
        const float x0 = cx + ux * (lay.hub_radius + 2.0f * S);
        const float y0 = cy + uy * (lay.hub_radius + 2.0f * S);
        const float x1 = scx - ux * (std::min(r.w, r.h) * 0.52f);
        const float y1 = scy - uy * (std::min(r.w, r.h) * 0.52f);

        const bool is_hov = (i == hovered_idx);
        const Vec4 spoke_col = is_hov
            ? WithAlpha(defs[i].accent, 0.96f)
            : WithAlpha(kBorderSteel, 0.52f);
        out_ui.add_line(x0, y0, x1, y1, is_hov ? (3.0f * S) : (1.5f * S), spoke_col);
    }

    // 3. Draw Center Hub Octagon (click center to close)
    const float hdx = mouse.x - cx;
    const float hdy = mouse.y - cy;
    const bool hub_hov = (hovered_idx < 0) && ((hdx * hdx + hdy * hdy) <= (lay.hub_radius * lay.hub_radius));
    draw_octagon_fill(cx, cy, lay.hub_radius, hub_hov ? Vec4{0.10f, 0.16f, 0.24f, 0.94f} : Vec4{0.035f, 0.058f, 0.088f, 0.92f});
    draw_octagon_outline(cx, cy, lay.hub_radius, hub_hov ? 2.4f : 1.8f, hub_hov ? kGoldBright : kGold);

    {
        const float ts1 = 0.96f * S;
        const float ts2 = 0.78f * S;
        const std::string l1 = "ORDERS";
        const std::string l2 = "[ESC] CLOSE";
        out_ui.add_text(cx - TextWidth(l1, ts1) * 0.5f, cy - 12.0f * S, ts1, l1, kGoldBright, true);
        out_ui.add_text(cx - TextWidth(l2, ts2) * 0.5f, cy + 5.0f * S, ts2, l2, hub_hov ? kTextPrimary : kTextMuted, true);
    }

    // 4. Draw the 6 Tactical Radial Command Cards
    for (int i = 0; i < 6; ++i) {
        const auto& r = lay.slots[i];
        const auto& d = defs[i];
        const bool is_hov = (i == hovered_idx);

        Vec4 fill = d.on_cooldown
            ? (is_hov ? Vec4{0.09f, 0.12f, 0.16f, 0.94f} : Vec4{0.042f, 0.058f, 0.080f, 0.88f})
            : (is_hov ? Vec4{0.11f, 0.19f, 0.27f, 0.96f} : Vec4{0.042f, 0.068f, 0.102f, 0.90f});
        Vec4 border = is_hov ? kGoldBright : WithAlpha(d.accent, d.on_cooldown ? 0.48f : 0.82f);

        out_ui.add_rect(r.x, r.y, r.w, r.h, fill);
        out_ui.add_rect_outline(r.x, r.y, r.w, r.h, is_hov ? 2.2f : 1.4f, border);

        // Colored left accent stripe + subtle top specular bevel
        out_ui.add_rect(r.x, r.y, is_hov ? (6.0f * S) : (4.0f * S), r.h,
                        d.on_cooldown ? WithAlpha(d.accent, 0.45f) : d.accent);
        out_ui.add_rect(r.x + 2.0f, r.y + 1.5f, r.w - 4.0f, 1.5f, {1.0f, 1.0f, 1.0f, is_hov ? 0.26f : 0.10f});

        // Hotkey pill box
        const float kx = r.x + 11.0f * S;
        const float ky = r.y + 9.0f * S;
        const float kw = 32.0f * S;
        const float kh = 19.0f * S;
        const float ks = 0.88f * S;
        out_ui.add_rect(kx, ky, kw, kh, is_hov ? d.accent : Vec4{0.08f, 0.12f, 0.17f, 0.96f});
        out_ui.add_rect_outline(kx, ky, kw, kh, 1.0f, is_hov ? kGoldBright : WithAlpha(d.accent, 0.78f));
        const std::string badge = input::TheKeys().Prompts(d.key_badge);
        out_ui.add_text(kx + (kw - TextWidth(badge, ks)) * 0.5f,
                        ky + (kh - 8.0f * ks) * 0.5f,
                        ks, badge, is_hov ? kTextDark : d.accent, !is_hov);

        // Primary label
        const float ts = 0.98f * S;
        const float tx = kx + kw + 7.0f * S;
        const float max_tw = (r.x + r.w - 8.0f * S) - tx;
        out_ui.add_text(tx, ky + 4.5f * S, ts, FitText(d.title, max_tw, ts),
                        is_hov ? kGoldBright : (d.on_cooldown ? kTextMuted : kTextPrimary), true);

        // Subtitle / Readiness / Cooldown readout
        const float ss = 0.84f * S;
        const float sy = r.y + r.h - 18.0f * S;
        out_ui.add_text(kx, sy, ss, FitText(d.subtitle, r.w - 22.0f * S, ss), d.sub_col, true);

        // Optional cooldown progress bar along card bottom
        if (d.progress >= 0.0f) {
            const float pbx = r.x + 8.0f * S;
            const float pbw = r.w - 16.0f * S;
            const float pby = r.y + r.h - 6.0f * S;
            out_ui.add_rect(pbx, pby, pbw, 3.0f * S, {0.10f, 0.14f, 0.18f, 0.92f});
            out_ui.add_rect(pbx, pby, pbw * clamp_val(d.progress, 0.0f, 1.0f), 3.0f * S, WithAlpha(d.accent, 0.85f));
        }
    }

    // 5. Handle Action Triggers (Mouse click on slice, center hub / RMB / Escape cancel, or Quick Hotkeys)
    auto trigger_slice = [&](int idx) {
        res.close_requested = true;
        switch (idx) {
        case 0: res.order = SquadOrderType::AttackFlag; break;
        case 1: res.call_arty = true; break;
        case 2: res.order = SquadOrderType::FollowMe; break;
        case 3: res.call_uav = true; break;
        case 4: res.request_gadget = true; break;
        case 5: res.order = SquadOrderType::DefendFlag; break;
        default: break;
        }
    };

    if (mouse.lmb_clicked) {
        if (hovered_idx >= 0) {
            trigger_slice(hovered_idx);
            return res;
        }
        if (hub_hov) {
            res.close_requested = true;
            return res;
        }
    }

    if (mouse.rmb_clicked || mouse.escape) {
        res.close_requested = true;
        return res;
    }

    const char ch = static_cast<char>(std::toupper(static_cast<unsigned char>(mouse.typed_char)));
    if (ch == '1') {
        trigger_slice(0);
    } else if (ch == '2') {
        trigger_slice(5);
    } else if (ch == '3') {
        trigger_slice(2);
    } else if (ch == 'B' || ch == '4') {
        trigger_slice(1);
    } else if (ch == 'U' || ch == '5') {
        trigger_slice(3);
    } else if (ch == 'Q' || ch == '6') {
        trigger_slice(4);
    }

    return res;
}

} // namespace turncoat::ui

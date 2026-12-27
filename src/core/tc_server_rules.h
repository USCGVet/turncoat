#pragma once

// The settings of a TC server and its presets. TC has three of these, NORMAL, HARDCORE and INFANTRY ONLY; with anything else
// set a server is CUSTOM. They count on TC's maps, alone as well as on a server.

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace turncoat {

// In the order of TC's own list (ui/uicomponents/uidetailedserverinfocomp)
enum class TcRule : uint8_t {
    FriendlyFire,
    KickIdle,
    TeamBalance,
    KickTeamKills,
    BanKicks,
    Vehicles,
    Regeneration,
    LeaderSpawn,
    Minimap,
    Hud,
    MinimapSpotting,
    Spotting3d,
    KillCam,
    VehicleCam,
    NameTags,
    RespawnTime,
    ManDownTime,
    Health,
    BulletDamage,
    Count
};
constexpr size_t kTcRules = static_cast<size_t>(TcRule::Count);

enum class TcPreset : uint8_t { Normal, Hardcore, InfantryOnly, Custom };

struct TcRuleInfo {
    const char* var;            // what it is called after "vars." on a TC server; the ini and the command line use the same word
    const char* text_id;        // of its name in TC's texts
    const char* name;           // the same, in case those are missing
    uint16_t least, most, step; // most == 1: on or off
    uint16_t set[3];            // by the presets: NORMAL, HARDCORE, INFANTRY ONLY
    bool counts;                // part of the presets: with another value the server is CUSTOM
};

// Which preset sets what is known from the table that DICE gave to those who rent a server. How often one may shoot his own and how
// long one may do nothing is not in it, and nobody is thrown out here unless it is set.
inline constexpr std::array<TcRuleInfo, kTcRules> kTcRuleInfo = { {
    { "friendlyFire", "ID_RSP_FRIENDLY_FIRE", "FRIENDLY FIRE", 0, 1, 1, { 0, 1, 0 }, true },
    { "idleTimeout", "ID_RSP_KICK_IDLE_PLAYER", "SECONDS IDLE BEFORE A KICK", 0, 900, 60, { 0, 0, 0 }, false },
    { "autoBalance", "ID_RSP_TEAM_BALANCE", "TEAM BALANCE", 0, 1, 1, { 1, 1, 1 }, true },
    { "teamKillCountForKick", "ID_RSP_KICK_AFTER_OF_TK", "TEAM KILLS BEFORE A KICK", 0, 20, 1, { 0, 0, 0 }, false },
    { "teamKillKickForBan", "ID_RSP_BAN_AFTER_OF_TK", "KICKS BEFORE A BAN", 0, 10, 1, { 0, 0, 0 }, false },
    { "vehicleSpawnAllowed", "ID_RSP_VEHICLES", "VEHICLES", 0, 1, 1, { 1, 1, 0 }, true },
    { "regenerateHealth", "ID_RSP_REGEN_HEALTH", "REGENERATIVE HEALTH", 0, 1, 1, { 1, 0, 1 }, true },
    { "onlySquadLeaderSpawn", "ID_RSP_SQUAD_LEADER_SPAWN", "ONLY SQUAD LEADER SPAWN", 0, 1, 1, { 0, 1, 0 }, true },
    { "miniMap", "ID_RSP_MINIMAP", "SHOW MINIMAP", 0, 1, 1, { 1, 1, 1 }, true },
    { "hud", "ID_RSP_HUD", "SHOW HUD", 0, 1, 1, { 1, 0, 1 }, true },
    { "miniMapSpotting", "ID_RSP_MINIMAP_SPOTTING", "USE MINIMAP SPOTTING", 0, 1, 1, { 1, 1, 1 }, true },
    { "3dSpotting", "ID_RSP_3D_SPOTTING", "USE 3D SPOTTING", 0, 1, 1, { 1, 0, 1 }, true },
    { "killCam", "ID_RSP_KILL_CAM", "KILL CAM", 0, 1, 1, { 1, 0, 1 }, true },
    { "3pCam", "ID_RSP_3P_VEHICLE_CAM", "3P VEHICLE CAM", 0, 1, 1, { 1, 0, 0 }, true },
    { "nameTag", "ID_RSP_NAMETAG", "SHOW NAME TAGS", 0, 1, 1, { 1, 0, 1 }, true },
    { "playerRespawnTime", "ID_RSP_PLAYER_RESPAWN", "PLAYER RESPAWN TIME IN %", 0, 300, 25, { 100, 100, 100 }, true },
    { "playerManDownTime", "ID_RSP_PLAYER_MAN_DOWN", "PLAYER MAN DOWN TIME IN %", 0, 300, 25, { 100, 100, 100 }, true },
    { "soldierHealth", "ID_RSP_PLAYER_HEALTH", "PLAYER HEALTH IN %", 10, 300, 10, { 100, 60, 100 }, true },
    { "bulletDamage", "ID_RSP_BULLET_MODIFIER", "BULLET DAMAGE IN %", 0, 300, 25, { 100, 100, 100 }, true },
} };

inline const TcRuleInfo& InfoOf(TcRule r) { return kTcRuleInfo[static_cast<size_t>(r) < kTcRules ? static_cast<size_t>(r) : 0u]; }

struct TcServerRules {
    std::array<uint16_t, kTcRules> v{};

    constexpr TcServerRules() {
        for (size_t i = 0u; i < kTcRules; ++i) v[i] = kTcRuleInfo[i].set[0];
    }
    constexpr explicit TcServerRules(TcPreset p) : TcServerRules() { Take(p); }

    // What is no part of the presets stays as it is, and CUSTOM is whatever it was before.
    constexpr void Take(TcPreset p) {
        for (size_t i = 0u; i < kTcRules && p != TcPreset::Custom; ++i) {
            if (kTcRuleInfo[i].counts) v[i] = kTcRuleInfo[i].set[static_cast<size_t>(p)];
        }
    }
    constexpr bool On(TcRule r) const { return v[static_cast<size_t>(r)] != 0u; }
    constexpr int Of(TcRule r) const { return v[static_cast<size_t>(r)]; }
    constexpr float Share(TcRule r) const { return static_cast<float>(v[static_cast<size_t>(r)]) / 100.0f; }
    void Set(TcRule r, int value) {
        const TcRuleInfo& k = InfoOf(r);
        v[static_cast<size_t>(r)] = static_cast<uint16_t>(value < k.least ? k.least : (value > k.most ? k.most : value));
    }
    friend constexpr bool operator==(const TcServerRules&, const TcServerRules&) = default;
};

// Why the server does not want the player any more
enum class TcThrownOut : uint8_t { No, TeamKills, Idle };

inline TcPreset PresetOf(const TcServerRules& s) {
    for (size_t p = 0u; p < 3u; ++p) {
        bool same = true;
        for (size_t i = 0u; i < kTcRules; ++i) same = same && (!kTcRuleInfo[i].counts || s.v[i] == kTcRuleInfo[i].set[p]);
        if (same) return static_cast<TcPreset>(p);
    }
    return TcPreset::Custom;
}

// As it is written in the ini and after "--preset"
inline const char* PresetKey(TcPreset p) {
    static constexpr const char* kKeys[] = { "normal", "hardcore", "infantry", "custom" };
    return kKeys[static_cast<size_t>(p) & 3u];
}

namespace detail {
inline bool SameWord(std::string_view a, std::string_view b) {
    const auto low = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; };
    if (a.size() != b.size()) return false;
    for (size_t i = 0u; i < a.size(); ++i) {
        if (low(a[i]) != low(b[i])) return false;
    }
    return true;
}
} // namespace detail

inline bool PresetFromText(std::string_view text, TcPreset& out) {
    for (const TcPreset p : { TcPreset::Normal, TcPreset::Hardcore, TcPreset::InfantryOnly, TcPreset::Custom }) {
        if (detail::SameWord(text, PresetKey(p))) {
            out = p;
            return true;
        }
    }
    return false;
}

// "friendlyFire" or "vars.friendlyFire"; Count: there is no such setting
inline TcRule FindTcRule(std::string_view var) {
    if (var.size() > 5u && detail::SameWord(var.substr(0u, 5u), "vars.")) var.remove_prefix(5u);
    size_t i = 0u;
    while (i < kTcRules && !detail::SameWord(var, kTcRuleInfo[i].var)) ++i;
    return static_cast<TcRule>(i);
}

// "true", "off", "60"... False: neither the one nor the other, and nothing has changed.
inline bool SetTcRule(TcServerRules& s, std::string_view var, std::string_view value) {
    const TcRule r = FindTcRule(var);
    if (r == TcRule::Count || value.empty() || value.size() > 5u) return false;
    int n = 0;
    if (detail::SameWord(value, "true") || detail::SameWord(value, "on")) {
        n = 1;
    } else if (!detail::SameWord(value, "false") && !detail::SameWord(value, "off")) {
        for (const char c : value) {
            if (c < '0' || c > '9') return false;
            n = n * 10 + (c - '0');
        }
    }
    s.Set(r, n);
    return true;
}

// "--preset hardcore" and "--vars.killCam 1" on a command line. Single settings go on top of the preset wherever they stand.
class TcRuleArgs {
public:
    static bool Is(std::string_view arg) { return arg == "--preset" || arg.substr(0u, 7u) == "--vars."; }
    bool Read(std::string_view arg, std::string_view value) { // false: nobody knows what that is
        if (arg == "--preset") {
            const bool known = PresetFromText(value, preset_);
            has_preset_ = has_preset_ || known;
            return known;
        }
        const TcRule r = FindTcRule(arg.substr(2u));
        return SetTcRule(wants_, arg.substr(2u), value) && (single_[static_cast<size_t>(r)] = true);
    }
    void Apply(TcServerRules& s) const {
        if (has_preset_) s.Take(preset_);
        for (size_t i = 0u; i < kTcRules; ++i) {
            if (single_[i]) s.v[i] = wants_.v[i];
        }
    }

private:
    TcServerRules wants_;
    std::array<bool, kTcRules> single_{};
    TcPreset preset_ = TcPreset::Normal;
    bool has_preset_ = false;
};

// Everything that is not as in NORMAL, for the command line of a server: " --vars.friendlyFire 1 ..."
inline std::string TcRulesAsArguments(const TcServerRules& s) {
    const TcServerRules normal;
    std::string out;
    for (size_t i = 0u; i < kTcRules; ++i) {
        if (s.v[i] != normal.v[i]) out += std::string(" --vars.") + kTcRuleInfo[i].var + " " + std::to_string(s.v[i]);
    }
    return out;
}

} // namespace turncoat

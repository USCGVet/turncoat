#include "tc_hud_demo.h"

#include "../core/tc_arsenal.h"
#include "../core/tc_awards.h"
#include "../core/tc_names.h"
#include "../core/tc_ui_names.h"
#include "../core/game_state.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <sstream>

namespace turncoat::app {
namespace {

struct SceneName { const char* name; TcDemoScene scene; };
constexpr SceneName kScenes[] = {
    {"play", TcDemoScene::Play}, {"capture", TcDemoScene::Capture}, {"rush", TcDemoScene::Rush},
    {"down", TcDemoScene::Down}, {"revive", TcDemoScene::Revive}, {"killcard", TcDemoScene::KillCard},
    {"deploy", TcDemoScene::Deploy}, {"customize", TcDemoScene::Customize}, {"squad", TcDemoScene::Squad},
    {"scoreboard", TcDemoScene::Scoreboard}, {"roundend", TcDemoScene::RoundEnd}, {"preround", TcDemoScene::PreRound},
    {"outofbounds", TcDemoScene::OutOfBounds}, {"ribbons", TcDemoScene::Ribbons}, {"rose", TcDemoScene::Rose}, {"chat", TcDemoScene::Chat},
    {"map", TcDemoScene::Map}, {"vehicle", TcDemoScene::Vehicle}, {"hits", TcDemoScene::Hits}, {"pause", TcDemoScene::Pause},
    {"options", TcDemoScene::Options}, {"calls", TcDemoScene::Calls},
};

constexpr const char* kNames[] = {
    "Kestrel_77", "DustyBoots", "Norrland-Nils", "PvtPickle", "SgtRookwood", "Halvard", "MadTiller", "TacoTorsdag",
    "zer0_four", "Fennec", "GreyHeron", "OldMcBarrel", "Lindqvist", "BrickLayer", "QuietStorm", "CplWaffles",
    "Tundra_Fox", "RedLantern", "Marmot", "IronKettle", "SaltyPretzel", "Vandrare", "Hexagon", "TinCanTom",
    "Skyfall_Sue", "BogWalker", "Nettle", "RustyHinge", "Paperclip", "Moonshot", "GustyGus", "Riverbend",
    "Oskar_K", "SlowTurtle", "BlueParka", "Whistler", "Copperhead", "Thunderpants", "Jackdaw", "NightTrain",
    "Bumblebee", "Sandstone", "Icepick", "Fjordman", "Mudlark", "Longshot_L", "Peppermill", "Snowplow",
};
constexpr int kNameCount = static_cast<int>(sizeof(kNames) / sizeof(kNames[0]));

template <size_t N>
void Put(char (&to)[N], const char* text) { std::snprintf(to, N, "%s", text); }

const char* NameOf(int soldier) { return kNames[static_cast<uint32_t>(soldier * 7 + 3) % kNameCount]; }

float Wave(float t, float period) { return t / period - std::floor(t / period); }

void AddKill(TcMatchHud& m, const char* killer, int kt, const char* gun, const char* victim, int vt, float age, bool head = false, bool you = false, bool squad = false) {
    TcKillRow r;
    Put(r.killer, killer);
    Put(r.weapon, gun);
    Put(r.victim, victim);
    r.killer_team = static_cast<uint8_t>(kt);
    r.victim_team = static_cast<uint8_t>(vt);
    r.headshot = head;
    r.by_you = you;
    r.by_squad = squad;
    r.age_sec = age;
    m.kill_rows.push_back(r);
}

void AddMessage(TcMatchHud& m, const char* text, TcMessageTone tone, float age, float life = 5.0f) {
    TcMessage x;
    Put(x.text, text);
    x.tone = tone;
    x.age_sec = age;
    x.life_sec = life;
    m.messages.push_back(x);
}

void AddTip(TcMatchHud& m, float age, float life, const char* key, const char* text, const char* key2 = "", const char* text2 = "") {
    if (age < 0.0f || age > life + TcTooltip::kLeaves) return;
    ++m.tooltip.number;
    m.tooltip.age_sec = age;
    m.tooltip.life_sec = life;
    Put(m.tooltip.key[0], key);
    Put(m.tooltip.text[0], text);
    Put(m.tooltip.key[1], key2);
    Put(m.tooltip.text[1], text2);
}

void AddLine(TcObjectiveList& o, const char* text, bool sub, bool done = false) {
    TcObjectiveLine& l = o.lines.emplace_back();
    Put(l.text, text);
    l.sub = sub;
    l.done = done;
}

void AddScore(PlayerHudState& h, const char* text, int points, float age, bool bonus = false) {
    if (h.tc_score_count >= 5u) return;
    TcScoreEvent& e = h.tc_score_events[h.tc_score_count++];
    Put(e.label, text);
    e.points = points;
    e.age_sec = age;
    e.is_bonus = bonus;
}

// A ribbon, a medal, a promotion and four kinds of dog tags, one after the other.
void ShowReward(TcRewardMessage& r, float t) {
    constexpr float kEach = 8.0f;
    const int i = static_cast<int>(t / kEach);
    static constexpr struct { TcRewardLook look; const char* picture; const char* name; int points; TcTagKind tags = TcTagKind::Plain; bool human = false; } kWhat[7] = {
        {TcRewardLook::Basic, "award/ribbons/r01", "ASSAULT RIFLE RIBBON", 200}, {TcRewardLook::Advanced, "award/medals/m01", "ASSAULT RIFLE MEDAL", 10000},
        {TcRewardLook::RankUp, "ranks/rank024", "STAFF SERGEANT III", 0}, {TcRewardLook::DogTags, "", "Kestrel_77", 0},
        {TcRewardLook::DogTags, "", "TotallyNotASpy", 0, TcTagKind::Spy}, {TcRewardLook::DogTags, "", "DarthVaper", 0, TcTagKind::SpyBySpy},
        {TcRewardLook::DogTags, "", "TacoTorsdag", 0, TcTagKind::SpyBySpy, true}};
    const auto& w = kWhat[i % 7];
    r.number = static_cast<uint32_t>(i + 1);
    r.look = w.look;
    r.age_sec = t - kEach * static_cast<float>(i);
    Put(r.picture, w.picture);
    Put(r.name, w.name);
    r.points = w.points;
    r.tags = {57u, 12u, w.tags, w.human};
    r.tags_in_all = 48;
    r.tags_of_theirs = 3;
    r.tags_of_kind = 2;
}

void AddSpawn(TcMatchHud& m, TcSpawnKind kind, int ref, const char* label, const Vec3& pos, const char* why_not = "") {
    TcSpawnOption o;
    o.kind = kind;
    o.ref = ref;
    Put(o.label, label);
    o.pos = pos;
    o.available = !why_not[0];
    Put(o.reason, why_not);
    m.spawns.push_back(o);
}

// What follows the name of a scene: "roundend:board,lost,rush". "ai" goes with all of them: some are AI players
std::string g_words;
bool Said(const char* word) { return ("," + g_words + ",").find(std::string(",") + word + ",") != std::string::npos; }
constexpr const char* kThinkers[][2] = {{"MaximumEffort", "Claude Opus 5.6"}, {"BareMinimum", "Qwen4-35B-A3B"}, {"TossedACoin", "Jev 1.16"}, {"SettledLess", "Claude Haiku 5.5"}};
std::string ThinkerName(int i) { return TcAiName(kThinkers[static_cast<size_t>(i) % std::size(kThinkers)][0], kThinkers[static_cast<size_t>(i) % std::size(kThinkers)][1]); }

void FillSquad(RenderFrameData& f) {
    TcMatchHud& m = f.hud.tc;
    const int team = f.hud.player_team == 2u ? 2 : 1;
    m.squad_id = 3u;
    Put(m.squad_name, TcSquadName(m.squad_id));
    m.squad.clear();
    TcSquadMate you;
    Put(you.name, TURNCOAT_MY_NAME);
    you.is_you = true;
    you.cls = 0u;
    you.pos = f.hud.pos;
    you.hp01 = f.hud.hp / std::max(1.0f, f.hud.max_hp);

    // The nearest friends stand in for the squad, so that the tags sit on real soldiers
    int best[3] = {-1, -1, -1};
    float dist[3] = {1e9f, 1e9f, 1e9f};
    for (size_t i = 0u; i < f.soldiers.size(); ++i) {
        const SoldierInstance& s = f.soldiers[i];
        if (static_cast<int>(s.team_and_flags & 3u) != team || (s.team_and_flags & 64u)) continue;
        float d = distance(s.pos, f.hud.pos);
        if (d < 1.2f) continue;
        int id = static_cast<int>(i);
        for (int k = 0; k < 3; ++k) {
            if (d < dist[k]) { std::swap(d, dist[k]); std::swap(id, best[k]); }
        }
    }
    const char* names[3] = {"Kestrel_77", "Norrland-Nils", "TacoTorsdag"};
    const uint8_t cls[3] = {2u, 1u, 3u};
    for (int k = 0; k < 3; ++k) {
        const bool ai = Said("ai") && k != 1 && best[k] >= 0;
        const std::string name = ai ? ThinkerName(k / 2) : std::string(names[k]);
        TcSquadMate s;
        Put(s.name, name.c_str());
        s.cls = cls[k];
        s.leader = k == 0;
        s.soldier = best[k];
        s.hp01 = k == 1 ? 0.41f : 1.0f;
        if (best[k] >= 0) s.pos = f.soldiers[static_cast<size_t>(best[k])].pos;
        if (k == 2) { s.life = TcLifeState::Dead; s.respawn_sec = 7.0f; }
        m.squad.push_back(s);
        if (ai) {
            TcPersonName& p = m.people.emplace_back();
            p.who = static_cast<uint32_t>(best[k]);
            p.mind = TcPlayedBy::Ai;
            Put(p.name, name.c_str());
        }
        if (k == 0) m.squad.push_back(you);
    }
}

void FillSpawns(RenderFrameData& f) {
    TcMatchHud& m = f.hud.tc;
    const int team = f.hud.player_team == 2u ? 2 : 1;
    m.spawns.clear();
    char letter = 'A';
    for (size_t i = 0u; i < f.control_points.size(); ++i) {
        const ControlPointState& cp = f.control_points[i];
        if (cp.unable_to_change_team) {
            if (cp.owner_team == team) AddSpawn(m, TcSpawnKind::Base, static_cast<int>(i), team == 1 ? "US BASE" : "RU BASE", cp.pos);
            continue;
        }
        char label[28];
        std::snprintf(label, sizeof(label), "FLAG %c", letter++);
        AddSpawn(m, TcSpawnKind::Flag, static_cast<int>(i), label, cp.pos, cp.owner_team == team ? "" : cp.owner_team == 0 ? "NOT HELD" : "ENEMY HOLDS IT");
    }
    for (const TcSquadMate& s : m.squad) {
        if (s.is_you) continue;
        AddSpawn(m, TcSpawnKind::SquadMate, s.soldier, s.name, s.pos, s.life == TcLifeState::Dead ? "DEAD" : s.hp01 < 0.5f ? "IN COMBAT" : "");
    }
    if (f.control_points.size() > 2u) {
        const Vec3 p = f.control_points[2].pos;
        AddSpawn(m, TcSpawnKind::Beacon, 1, "RADIO BEACON", {p.x - 22.0f, p.y, p.z + 38.0f});
    }
}

void FillScoreRows(TcMatchHud& m, int team, int per_team) {
    m.score_rows.clear();
    for (int t = 1; t <= 2; ++t) {
        for (int i = 0; i < per_team; ++i) {
            TcScoreRow r;
            const bool you = t == team && i == std::min(4, per_team - 1);
            Put(r.name, you ? TURNCOAT_MY_NAME : kNames[static_cast<size_t>((i * 5 + t * 11) % kNameCount)]);
            r.team = static_cast<uint8_t>(t);
            r.squad = static_cast<uint8_t>(i >= per_team - 3 ? 0 : 1 + (i * 3 + 1) % 7);
            if (you) r.squad = 3u;
            r.in_your_squad = t == team && r.squad == 3u;
            r.cls = static_cast<uint8_t>((i * 7 + t) % 4);
            r.rank = static_cast<uint8_t>(std::clamp(44 - i * 2 + (i * 13) % 7, 1, 45));
            r.alive = (i * 5 + t) % 4 != 0;
            r.is_you = you;
            r.is_human = you;
            r.is_ai = Said("ai") && !you && i % 5 == 2;
            if (r.is_ai) Put(r.name, ThinkerName(i / 5 + 2 * (t - 1)).c_str());
            r.score = std::max(120, 6240 - i * 263 - (i * 97) % 140 - (t == 2 ? 310 : 0));
            r.kills = static_cast<uint16_t>(std::max(0, 27 - i + (i * 3) % 4 - t));
            r.deaths = static_cast<uint16_t>(6 + (i * 7) % 15);
            r.ping = static_cast<uint16_t>(18 + (i * 37 + t * 5) % 160);
            m.score_rows.push_back(r);
        }
    }
}

const char* IdOf(const TcUiName& n) { return n.name_id[0] ? n.name_id : n.name; }

// The pages after a round. Words: winner, board, progress or tabs (the page to start with, the first two stay); lost, draw;
// rush, squadrush, tdm, sdm, domination, gunmaster; new (nothing won), full (no rank left), much (more than fits into TC's 40 s), server (no career);
// names (sixteen letters each).
void FillRoundEnd(PlayerHudState& h, int us) {
    TcMatchHud& m = h.tc;
    TcRoundEnd& r = m.round_end;
    const bool rush = Said("rush") || Said("squadrush"), fresh = Said("new"), full = Said("full"), squads = Said("squadrush") || Said("sdm");
    m.mode = static_cast<uint8_t>(Said("rush") ? GameMode::Rush : Said("squadrush") ? GameMode::SquadRush : Said("tdm") ? GameMode::TeamDeathmatch
                                  : Said("sdm") ? GameMode::SquadDeathmatch : Said("domination") ? GameMode::Domination : Said("gunmaster") ? GameMode::GunMaster : GameMode::Conquest);
    m.attackers = rush ? 1u : 0u;
    h.rush_active = rush;
    h.round_over = true;
    h.winner_team = static_cast<uint8_t>(Said("draw") ? 0 : Said("lost") ? 3 - us : us);
    FillScoreRows(m, us, Said("sdm") ? 8 : squads ? 4 : Said("much") ? 32 : 24);
    r.active = true;
    r.winner_team = h.winner_team;
    Put(r.reason, Said("draw") ? "BOTH SIDES HAVE THE SAME" : "THE ENEMY HAS NO TICKETS LEFT");
    r.next_round_sec = 43.9f;
    const int32_t results[2] = {rush ? 62 : Said("tdm") || Said("sdm") ? 47 : 118, rush ? 2 : Said("tdm") || Said("sdm") ? 50 : 0};
    r.results[0] = results[0];
    r.results[1] = results[1];
    m.tickets[1] = results[0];
    m.tickets[2] = rush ? 0 : results[1];
    if (Said("sdm")) { // every other one of a team belongs to the second squad in its uniform
        int n[3] = {};
        for (TcScoreRow& q : m.score_rows) {
            if ((n[q.team]++ & 1) != 0) q.team = static_cast<uint8_t>(q.team + 2u);
            if (q.is_you) m.side = q.team;
        }
        const int32_t kills[4] = {47, 50, 31, 22};
        for (size_t k = 0u; k < 4u; ++k) m.tickets[k] = r.results[k] = kills[k];
        h.winner_team = r.winner_team = Said("lost") ? NextSide(m.side, kMaxSides) : m.side;
    }
    if (Said("winner")) r.board_at = 1.0e6f;
    if (Said("board") || Said("progress") || Said("tabs")) r.board_at = 0.0f;
    if (Said("board")) r.progress_at = 1.0e6f;
    if (Said("progress") || Said("tabs")) r.progress_at = r.page_fade_s = 0.0f;
    if (Said("names")) for (TcScoreRow& q : m.score_rows) Put(q.name, q.is_you ? "WWWWWWWWWWWWWWWW" : "MMMM_Whitewater_");
    Put(r.best_squad, "CHARLIE");
    std::vector<TcScoreRow> best = m.score_rows;
    std::stable_sort(best.begin(), best.end(), [](const TcScoreRow& x, const TcScoreRow& y) { return x.score > y.score; });
    for (const TcScoreRow& q : best) if (q.squad == 3u && q.team == us) r.best_squad_score += q.score;
    for (size_t i = 0u; i < 3u && i < best.size(); ++i) { Put(r.ace_name[i], best[i].name); r.ace_score[i] = best[i].score; }
    r.played_sec = 742.0f;
    if (fresh) {
        r.your_deaths = 4;
        for (TcScoreRow& q : m.score_rows) if (q.is_you) { q.score = 0; q.kills = 0u; }
    } else {
        r.your_score = 4980;
        r.your_kills = 21;
        r.your_deaths = 9;
        r.your_tags = 3;
        r.best_streak = 7;
        r.best_feud = 3;
        r.longest_headshot_m = 87.4f;
        const TcUiName gun = TcPrimaryUi(PrimaryWeaponId::M416);
        Put(r.best_gun, gun.picture);
        Put(r.best_gun_name, IdOf(gun));
        r.best_gun_kills = 16;
    }
    if (Said("server")) return;

    // A career in the middle of its way, with levels at round numbers
    const auto level = [](TcRoundTrack& t, int32_t points, const char* picture, const char* name, const char* category) {
        TcRoundLevel& l = t.levels.emplace_back();
        l.points = points;
        Put(l.picture, picture);
        Put(l.name, name);
        Put(l.category, category);
    };
    const int first = full ? 145 : fresh ? 0 : 11, ranks = full ? 1 : fresh ? 2 : Said("much") ? 7 : 3;
    for (int k = 0; k < ranks; ++k) {
        char picture[24], name[24];
        std::snprintf(picture, sizeof(picture), "ranks/rank%03d", std::min(first + k, 45));
        std::snprintf(name, sizeof(name), "ID_P_RANK%02d_NAME", first + k);
        level(r.career, (Said("much") ? 5000 : 20000) * k + 10000 * first, picture, name, "");
    }
    r.career.from = 10000 * first + (fresh ? 0 : full ? 48210 : Said("much") ? 2600 : 11450);
    r.award_score = fresh ? 0 : 12800;
    r.career.to = r.career.from + r.your_score + r.award_score;
    static constexpr const char* kClass[4][2] = {{"ID_EOR_SCORINGBUCKET_KITASSAULT", "menukitassaultxl"}, {"ID_EOR_SCORINGBUCKET_KITENGINEER", "menukitengineerxl"},
                                                 {"ID_EOR_SCORINGBUCKET_KITSUPPORT", "menukitsupportxl"}, {"ID_EOR_SCORINGBUCKET_KITRECON", "menukitreconxl"}};
    const TcUiName guns[4] = {TcPrimaryUi(PrimaryWeaponId::M416), TcPrimaryUi(PrimaryWeaponId::M4A1), TcPrimaryUi(PrimaryWeaponId::M249), TcPrimaryUi(PrimaryWeaponId::M98B)};
    for (int c = 0; c < 4; ++c) {
        TcRoundTrack& t = r.classes.emplace_back();
        Put(t.name, kClass[c][0]);
        Put(t.picture, (std::string("ui/art/menu/icons/") + kClass[c][1]).c_str());
        level(t, 0, "", "", "");
        level(t, 11000, guns[c].picture, IdOf(guns[c]), "ID_P_CAT_MAINWEAPON");
        level(t, 40000, "kititem/medkit", "ID_P_INAME_MEDKIT", "ID_P_CAT_GADGET");
        t.from = t.to = fresh ? 0 : full ? 14000 + 9000 * c : 9200 - 2100 * c;
        if (!fresh && c == 0) t.to += 3600;
        if (!fresh && c == 2) t.to += 940;
        if (t.from >= 11000) t.levels.erase(t.levels.begin());
        else if (t.to < 11000) t.levels.pop_back();
    }
    static constexpr const char* kVehicle[8][2] = {{"MBT", "mbt"}, {"IFV", "ifv"}, {"AA", "mobileaa"}, {"ATTACKHELI", "attackheli"}, {"SCOUTHELI", "scoutheli"},
                                                   {"JET", "jets"}, {"LBT", "tankdestroyer"}, {"ART", "mobileartillery"}};
    for (const auto& v : kVehicle) {
        TcRoundTrack& t = r.vehicles.emplace_back();
        Put(t.name, (std::string("ID_EOR_SCORINGBUCKET_VEHICLE") + v[0]).c_str());
        Put(t.picture, (std::string("ui/art/menu/icons/menuvehicle") + v[1] + "xl").c_str());
        level(t, 0, "", "", "");
        level(t, 4000, "vehicleaccessory/smoke", "ID_P_VUNAME_MBTSMOKE", "ID_P_CAT_ACTIVE");
    }
    if (fresh) return;

    const auto won = [&r](TcRoundGain kind, const char* picture, const char* name, int32_t times, int32_t points) -> TcRoundAward& {
        TcRoundAward& a = r.awards.emplace_back();
        a.kind = kind;
        a.look = kind == TcRoundGain::Promotion ? TcRewardLook::RankUp : kind == TcRoundGain::Medal ? TcRewardLook::Advanced : TcRewardLook::Basic;
        Put(a.picture, picture);
        Put(a.name, name);
        if (const char* end = std::strstr(name, "_NAME"); end && kind != TcRoundGain::Promotion) Put(a.text, (std::string(name, end) + "_DESC").c_str());
        a.times = times;
        a.in_all = times + 4;
        a.points = points;
        return a;
    };
    const auto unlocked = [&](const TcUiName& ui, TcUnlockWay::By by, int of, int32_t need, const char* category, const char* source) -> TcRoundAward& {
        TcRoundAward& a = won(TcRoundGain::Unlock, ui.picture, IdOf(ui), 1, 0);
        Put(a.text, ui.desc_id);
        a.by = static_cast<uint8_t>(by);
        a.of = static_cast<uint8_t>(of);
        a.need = need;
        Put(a.category, category);
        Put(a.source, source);
        return a;
    };
    if (!full) {
        won(TcRoundGain::Promotion, "ranks/rank012", "ID_P_RANK12_NAME", 1, 0);
        unlocked(TcSpecUi(1u), TcUnlockWay::By::Rank, 12, 0, "ID_P_CAT_SPECIALIZATION", "ID_P_RANK12_NAME");
        TcRoundAward& gun = unlocked(guns[0], TcUnlockWay::By::Class, 0, 11000, "ID_P_CAT_MAINWEAPON", kClass[0][0]);
        gun.item = static_cast<uint8_t>(TcUnlockKind::Gun);
        gun.value = static_cast<uint8_t>(PrimaryWeaponId::M416);
        unlocked(TcOpticUi(OpticAttachment::Acog4x), TcUnlockWay::By::Kills, 0, 60, "ID_P_CAT_OPTICS", IdOf(guns[0]));
    }
    won(TcRoundGain::Medal, "award/medals/m01", "ID_P_AWARD_M01_NAME", 1, 10000);
    for (int k = 1; k <= (Said("much") ? 14 : 4); ++k) {
        char picture[40], name[40];
        std::snprintf(picture, sizeof(picture), "award/ribbons/r%02d", k);
        std::snprintf(name, sizeof(name), "ID_P_AWARD_R%02d_NAME", k);
        won(TcRoundGain::Ribbon, picture, name, k % 3 == 1 ? 2 : 1, k % 3 == 1 ? 400 : 200);
    }
    std::stable_sort(r.awards.begin(), r.awards.end(), [](const TcRoundAward& x, const TcRoundAward& y) { return x.kind < y.kind; });
}

void FillCommon(float t, RenderFrameData& f) {
    PlayerHudState& h = f.hud;
    TcMatchHud& m = h.tc;
    const bool map = m.large_map, fps = m.show_fps;     // their keys go on working, as does the wheel of calls
    m = TcMatchHud{};
    m.large_map = map;
    m.show_fps = fps;
    m.active = true;
    m.mode = static_cast<uint8_t>(GameMode::Conquest);
    m.round_time_sec = 754.0f + t;
    m.tickets[1] = 214;
    m.tickets[2] = 187;
    m.tickets_max = 350;
    m.bleeding_teams = 2u;
    m.fire_mode = TcFireMode::Auto;
    m.fire_mode_count = 3u;
    m.mags_left = h.max_ammo > 0 ? h.reserve_ammo / h.max_ammo : 0;
    m.specialization = static_cast<uint8_t>(TcSpecialization::Sprint);
    m.rank = 23u;
    Put(m.rank_name, "STAFF SERGEANT II");
    m.career_score = 402300;
    m.rank01 = 0.62f;
    h.player_alive = true;
    h.round_over = false;
    h.free_cam = false;
    h.show_minimap = true;
    h.death_timer = 0.0f;
    h.killfeed.clear();
    h.interact_prompt.clear();
    h.hp = 82.0f;
    h.tc_score_count = 0u;
    h.tc_streak_points = 0;
    h.tc_streak_timer = 0.0f;
    // A camera fixed by the command line stands in for the player's eyes
    if (distance(h.pos, f.camera_pos) > 2.5f) {
        h.pos = {f.camera_pos.x, f.camera_pos.y - 1.62f, f.camera_pos.z};
        h.yaw = std::atan2(f.camera_fwd.x, f.camera_fwd.z);
    }
    for (WorldIffMarker& k : f.world_markers) {
        if (!k.is_vehicle && !k.is_lab_banner && !k.name[0]) Put(k.name, NameOf(k.soldier));
    }
    FillSquad(f);
    FillSpawns(f);
    FillScoreRows(m, h.player_team == 2u ? 2 : 1, 24);
}

void FillFight(float t, RenderFrameData& f) {
    PlayerHudState& h = f.hud;
    TcMatchHud& m = h.tc;
    const int us = h.player_team == 2u ? 2 : 1, them = 3 - us;
    const float a = Wave(t, 6.0f) * 6.0f;
    AddKill(m, "GreyHeron", them, "AK-74M", "Lindqvist", us, a + 3.4f);
    AddKill(m, "Kestrel_77", us, "M249", "RedLantern", them, a + 2.1f, false, false, true);
    if (Said("ai")) {
        m.kill_rows.back().killer_ai = m.kill_rows.front().victim_ai = true;
        Put(m.kill_rows.back().killer, ThinkerName(0).c_str());
        Put(m.kill_rows.front().victim, ThinkerName(3).c_str());
    }
    AddKill(m, TURNCOAT_MY_NAME, us, "M416", "IronKettle", them, a, true, true);
    AddScore(h, "HEADSHOT", 10, a, true);
    AddScore(h, "ENEMY KILLED", 100, a + 0.12f);
    AddScore(h, "KILL ASSIST", 36, a + 1.3f);
    h.tc_streak_points = 146;
    h.tc_streak_timer = std::max(0.0f, 4.0f - a);
    h.hitmarker_timer = std::max(0.0f, 0.28f - a);
    h.hitmarker_kill = true;
    h.hitmarker_heavy = true;
    h.hitmarker_headshot = true;
    h.damage_flash_timer = a > 2.0f && a < 2.4f ? 2.4f - a : 0.0f;
    h.hit_dir_angle = 0.9f;
    h.chat_log = {"[TEAM] Marmot: two of them on the escalators", "[SQUAD] Kestrel_77: ammo down at the ticket gates", "[ALL] SlowTurtle: gg nice nade"};
    h.chat_log_times = {f.time_sec - 6.0f, f.time_sec - 3.0f, f.time_sec - 1.0f};
    if (Said("ai")) h.chat_log = {"[AI] " + ThinkerName(0) + " is in: Claude Opus 5.6, max", "[SQUAD] " + ThinkerName(0) + ": on my way, two of them are at the ticket gates", "[TEAM] " + ThinkerName(1) + ": they come through the locker rooms"};
}

void KillYou(PlayerHudState& h) {
    TcMatchHud& m = h.tc;
    h.player_alive = false;
    h.hp = 0.0f;
    m.man_down_sec = 9.0f;
    m.respawn_sec = 8.0f;
    TcKillCard& c = m.kill_card;
    c.active = true;
    Put(c.name, "Tundra_Fox");
    c.team = static_cast<uint8_t>(h.player_team == 2u ? 1 : 2);
    c.cls = 1u;
    c.rank = 37u;
    Put(c.weapon, "AKS-74u");
    Put(c.attachments, "KOBRA + SUPP + GRIP");
    c.primary_weapon_id = 0u;
    for (const TcPrimaryInfo& p : kTcPrimaries) if (std::strstr(p.name, "AKS")) c.primary_weapon_id = static_cast<uint8_t>(p.id);
    c.optic = static_cast<uint8_t>(OpticAttachment::Kobra);
    c.slot2 = static_cast<uint8_t>(UnderbarrelAttachment::Foregrip);
    c.slot3 = static_cast<uint8_t>(BarrelAttachment::Suppressor);
    c.tags = {77u, 12u};
    c.hp = 34.0f;
    c.dist_m = 21.0f;
    c.you_killed_them = 1u;
    c.they_killed_you = 3u;
    c.nemesis = true;
    if (Said("ai")) {
        Put(c.model, "Claude Opus 5.6, max");
        Put(c.name, ThinkerName(0).c_str());
    }
}

} // namespace

bool ParseTcDemoScene(const std::string& whole, TcDemoScene& out) {
    const std::string name = whole.substr(0u, whole.find(':'));
    g_words = whole.substr(std::min(whole.size(), name.size() + 1u));
    for (const SceneName& s : kScenes) {
        if (name == s.name) { out = s.scene; return true; }
    }
    return false;
}

const char* TcDemoSceneNames() {
    static std::string all;
    if (all.empty()) {
        for (const SceneName& s : kScenes) { if (!all.empty()) all += " | "; all += s.name; }
    }
    return all.c_str();
}

AppScreen TcDemoScreen(TcDemoScene scene) {
    switch (scene) {
    case TcDemoScene::Deploy:
    case TcDemoScene::Customize:
    case TcDemoScene::Squad: return AppScreen::DeployScreen;
    case TcDemoScene::RoundEnd: return AppScreen::RoundEnd;
    case TcDemoScene::Pause: return AppScreen::PauseMenu;
    case TcDemoScene::Options: return AppScreen::Options;
    default: return AppScreen::Playing;
    }
}

void TcDemoClicks::Parse(const std::string& text) {
    std::istringstream in(text);
    std::string word;
    while (in >> word) {
        Step s;
        char tail = 0;
        if (std::sscanf(word.c_str(), "%f,%f%c", &s.x, &s.y, &tail) >= 2) {
            s.click = tail != 'h';
            steps.push_back(s);
            continue;
        }
        if (!steps.empty()) { s.x = steps.back().x; s.y = steps.back().y; }    // the mouse stays where it is
        s.click = false;
        if (word.size() > 1u && (word.back() == '+' || word.back() == '-')) {
            (word.back() == '+' ? s.up : s.down) = false;
            word.pop_back();
        }
        struct Named { const char* name; int key; };
        static constexpr Named kNamed[] = {{"ESC", 0x1B}, {"ENTER", 0x0D}, {"TAB", 0x09}, {"SPACE", 0x20}};
        for (const Named& n : kNamed) if (word == n.name) s.key = n.key;
        if (int f = 0; s.key == 0 && std::sscanf(word.c_str(), "F%d", &f) == 1 && f >= 1 && f <= 12) s.key = 0x6F + f;
        if (s.key == 0 && word.size() == 1u && std::isalnum(static_cast<unsigned char>(word[0]))) s.key = std::toupper(static_cast<unsigned char>(word[0]));
        if (s.key != 0) steps.push_back(s);
    }
}

const TcDemoClicks::Step* TcDemoClicks::KeyAt(uint32_t frame) const {
    if (frame < 44u || (frame - 44u) % 10u != 0u) return nullptr;
    const size_t i = (frame - 44u) / 10u;
    return i < steps.size() && steps[i].key != 0 ? &steps[i] : nullptr;
}

void TcDemoClicks::Apply(uint32_t frame, uint32_t w, uint32_t h, UiMouseInput& mouse) const {
    if (steps.empty() || frame < 40u) return;
    const size_t i = std::min<size_t>((frame - 40u) / 10u, steps.size() - 1u);
    if (steps[i].x < 0.0f) return;
    const float s = std::min(static_cast<float>(w) / 1280.0f, static_cast<float>(h) / 720.0f);
    mouse.x = (static_cast<float>(w) - 1280.0f * s) * 0.5f + steps[i].x * s;
    mouse.y = (static_cast<float>(h) - 720.0f * s) * 0.5f + steps[i].y * s;
    mouse.lmb_clicked = steps[i].click && frame == 40u + 10u * static_cast<uint32_t>(i) + 4u;
}

void FillTcHudDemo(TcDemoScene scene, float t, RenderFrameData& f) {
    if (scene == TcDemoScene::None) return;
    PlayerHudState& h = f.hud;
    TcMatchHud& m = h.tc;
    FillCommon(t, f);
    const int us = h.player_team == 2u ? 2 : 1;

    switch (scene) {
    case TcDemoScene::Play:
        FillFight(t, f);
        m.grenades.push_back({h.pos + f.camera_right * 5.0f + f.camera_fwd * 7.0f, 8.6f});
        break;

    case TcDemoScene::Capture: {
        int near_cp = -1;
        float best = 1e9f;
        for (size_t i = 0u; i < f.control_points.size(); ++i) {
            if (f.control_points[i].unable_to_change_team) continue;
            const float d = distance(f.control_points[i].pos, h.pos);
            if (d < best) { best = d; near_cp = static_cast<int>(i); }
        }
        if (near_cp < 0) break;
        const float k = Wave(t, 20.0f);
        ControlPointState& cp = f.control_points[static_cast<size_t>(near_cp)];
        cp.owner_team = 0;
        cp.capture_progress = us == 1 ? k : -k;
        m.capture_cp = static_cast<int8_t>(near_cp);
        m.capture_state = TcCaptureState::Capturing;
        m.capture01 = k;
        m.capture_team = static_cast<uint8_t>(us);
        m.capture_friends = 3u;
        m.capture_enemies = 1u;
        break;
    }

    case TcDemoScene::Rush: {
        m.mode = static_cast<uint8_t>(GameMode::Rush);
        m.attackers = static_cast<uint8_t>(us);
        m.tickets[us] = 63;
        m.tickets[3 - us] = 0;
        m.tickets_max = 75;
        m.bleeding_teams = 0u;
        h.rush_active = true;
        h.rush_total_sectors = 4u;
        h.rush_attacker_tickets = 63u;
        if (h.rush_mcom_count >= 2u) {
            RushMcomState& b = h.rush_mcoms[std::min<uint32_t>(h.rush_sector * 2u + 1u, h.rush_mcom_count - 1u)];
            b.state = 1u;
            b.fuse_timer = 25.0f - Wave(t, 25.0f) * 20.0f;
        }
        m.interact.kind = TcInteractKind::ArmMcom;
        Put(m.interact.text, "ARM");
        m.interact.progress01 = Wave(t, 2.5f);
        AddTip(m, Wave(t, 9.0f) * 9.0f, 5.0f, "", "OBJECTIVE B ARMED!");
        // In turn: one of the stations is gone, the base is taken
        const bool taken = Wave(t, 18.0f) >= 0.5f;
        m.objectives.number = 1u + static_cast<uint32_t>(t / 9.0f);
        m.objectives.age_sec = Wave(t, 9.0f) * 9.0f;
        AddLine(m.objectives, taken ? "BASE TAKEN" : "ATTACK THE BASE OBJECTIVES!", false);
        AddLine(m.objectives, taken ? "WAIT FOR THE ORDER TO ADVANCE" : "OBJECTIVE A", true, !taken);
        if (!taken) AddLine(m.objectives, "OBJECTIVE B", true);
        FillSpawns(f);
        break;
    }

    case TcDemoScene::Down:
        KillYou(h);
        m.life = TcLifeState::ManDown;
        m.man_down_sec = 13.0f - Wave(t, 13.0f) * 13.0f;
        h.medic_nearest_dist_m = 14.0f;
        AddKill(m, "Tundra_Fox", 3 - us, "AKS-74U", TURNCOAT_MY_NAME, us, 1.4f);
        m.kill_rows.back().you_died = true;
        break;

    case TcDemoScene::Revive:
        KillYou(h);
        m.life = TcLifeState::ReviveOffered;
        m.man_down_sec = 5.0f;
        Put(m.reviver, "Norrland-Nils");
        AddTip(m, Wave(t, 2.0f) * 2.0f, 1.0f, "SPACE", "ACCEPT REVIVE", "E", "HOLD TO RESPAWN");
        break;

    case TcDemoScene::KillCard:
        KillYou(h);
        m.life = TcLifeState::Dead;
        m.man_down_sec = 0.0f;
        break;

    case TcDemoScene::Deploy:
    case TcDemoScene::Customize:
    case TcDemoScene::Squad:
        h.player_alive = false;
        m.life = TcLifeState::Dead;
        m.respawn_sec = std::max(0.0f, 6.0f - t);
        FillScoreRows(m, us, 32);
        for (int i = 1; i <= 9; ++i) m.squads.push_back({static_cast<uint8_t>(i), static_cast<uint8_t>(i == 3 ? 4 : 1 + (i * 5) % 4), i == 5});
        break;

    case TcDemoScene::Pause:
        FillScoreRows(m, us, 24);
        break;

    case TcDemoScene::Scoreboard:
        h.show_scoreboard = true;
        FillFight(t, f);
        FillScoreRows(m, us, 24);
        break;

    case TcDemoScene::RoundEnd:
        FillRoundEnd(h, us);
        break;

    case TcDemoScene::PreRound:
        m.preround_sec = 30.0f - Wave(t, 30.0f) * 30.0f;
        break;

    case TcDemoScene::OutOfBounds:
        m.out_of_bounds_sec = 10.0f - Wave(t, 10.0f) * 10.0f;
        break;

    case TcDemoScene::Ribbons: {
        const float a = Wave(t, 6.0f) * 6.0f;
        ShowReward(m.reward, t);
        AddScore(h, "ASSAULT RIFLE RIBBON", 200, a);
        h.tc_streak_points = 400;
        h.tc_streak_timer = 3.0f;
        break;
    }

    case TcDemoScene::Rose:
        FillFight(t, f);
        h.commo_rose_open = true;
        break;

    case TcDemoScene::Chat:       // more than fits, one message of several rows, and a line being typed; the way to the server is slow
        FillFight(t, f);
        h.poor_connection = true;
        for (const char* s : {"[TEAM] Pickle: B is ours again, everybody down to the platform before they come back through the tunnel", "[ALL] Moss: that was my train",
                              "[SQUAD] Kestrel_77: behind you", "[SERVER] The next level is Ziba Tower"}) {
            h.chat_log.push_back(s);
            h.chat_log_times.push_back(f.time_sec);
        }
        h.chat_open = true;
        h.chat_channel = 1u;
        std::snprintf(h.chat_input_buf, sizeof(h.chat_input_buf), "on my way to B with the medkit");
        break;

    case TcDemoScene::Map:
        FillFight(t, f);
        m.large_map = true;
        break;

    case TcDemoScene::Calls:      // somebody with ammunition comes into view, and is asked for it
        m.hint = TcQuickHint::AskAmmo;
        AddTip(m, Wave(t, 6.0f) * 6.0f, 2.0f, "Q", "REQUEST AMMO");
        if (Wave(t, 6.0f) * 6.0f > 2.0f) AddMessage(m, "REQUESTING AMMO", TcMessageTone::Neutral, Wave(t, 6.0f) * 6.0f - 2.0f);
        break;
    case TcDemoScene::Hits:       // hits given and taken in quick turn, so that every picture shows both
        FillFight(t, f);
        h.hitmarker_timer = 0.28f * (1.0f - Wave(t, 0.30f));
        h.hitmarker_kill = h.hitmarker_heavy = Wave(t, 1.20f) >= 0.5f;
        h.hitmarker_headshot = false;
        h.damage_flash_timer = 0.40f * (1.0f - Wave(t, 0.50f));
        h.hit_dir_angle = 0.785f * std::floor(t / 0.50f);
        h.hp = Wave(t, 2.0f) < 0.5f ? 82.0f : 31.0f;
        break;

    case TcDemoScene::Vehicle:
        FillFight(t, f);
        h.in_vehicle_idx = 0;
        h.in_vehicle_kind = VehicleKind::Jeep;
        h.vehicle_name = "M1114 HMMWV";
        h.vehicle_hp_frac = 0.46f;
        h.veh_primary_ammo = 100;
        h.veh_primary_ammo_max = 100;
        break;

    default:
        break;
    }
}

} // namespace turncoat::app

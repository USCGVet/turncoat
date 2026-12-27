#pragma once

// The pages after a round (tc_menu_round.cpp): their order and times, what every one of them shows, and that nothing leaves the
// screen, whatever the round was like.

#include "test_tc_screens.h"

namespace turncoat::ui::test {

struct TcRound {
    GameMode mode = GameMode::Conquest;
    uint8_t winner = 1u;
    bool career = true;
    int won = 6;            // things won in it
    bool long_names = false;
};

inline void TcFillRound(TcRig& r, const TcRound& q) {
    TcMatchHud& m = r.frame.hud.tc;
    m.mode = static_cast<uint8_t>(q.mode);
    if (q.mode == GameMode::SquadDeathmatch) r.FourSides(2u, 5);
    TcRoundEnd& e = m.round_end;
    e = {};
    e.active = true;
    e.winner_team = q.winner;
    e.next_round_sec = 45.0f;
    e.best_squad_score = 18000;
    std::snprintf(e.best_squad, sizeof(e.best_squad), "BRAVO");
    std::snprintf(e.reason, sizeof(e.reason), "THE ENEMY HAS NO TICKETS LEFT");
    e.results[0] = 1234;
    e.results[1] = 987;
    e.your_score = 500;
    e.your_kills = 12;
    e.your_deaths = 5;
    e.your_tags = 2;
    e.played_sec = 600.0f;
    e.award_score = 1100;
    if (q.long_names) for (TcScoreRow& s : m.score_rows) std::snprintf(s.name, sizeof(s.name), "WWWWWWWWWWWWWWWW");
    if (!q.career) return;
    const auto level = [](TcRoundTrack& t, int32_t points, const char* name) {
        TcRoundLevel& l = t.levels.emplace_back();
        l.points = points;
        std::snprintf(l.name, sizeof(l.name), "%s", name);
        std::snprintf(l.picture, sizeof(l.picture), "ranks/rank001");
    };
    e.career.from = 900;
    e.career.to = 2500;
    level(e.career, 800, "OLD RANK");
    level(e.career, 1000, "NEW RANK");
    level(e.career, 4000, "NEXT RANK");
    for (int c = 0; c < 4; ++c) {
        TcRoundTrack& t = e.classes.emplace_back();
        std::snprintf(t.name, sizeof(t.name), "CLASS %d", c);
        t.from = 50;
        t.to = c == 1 ? 350 : 50;
        level(t, 0, "");
        level(t, c == 1 ? 200 : 300, c == 1 ? "FIRST GUN" : "OTHER GUN");
        if (c == 1) level(t, 900, "SECOND GUN");
    }
    for (int v = 0; v < 8; ++v) {
        TcRoundTrack& t = e.vehicles.emplace_back();
        std::snprintf(t.name, sizeof(t.name), "VEHICLE %d", v);
        level(t, 0, "");
        level(t, 100, "FLARES");
    }
    const auto won = [&](TcRoundGain kind, const char* name, int32_t points) -> TcRoundAward& {
        TcRoundAward& a = e.awards.emplace_back();
        a.kind = kind;
        a.points = points;
        a.in_all = 3;
        std::snprintf(a.name, sizeof(a.name), "%s", name);
        std::snprintf(a.picture, sizeof(a.picture), "award/ribbons/r01");
        return a;
    };
    if (q.won > 0) won(TcRoundGain::Promotion, "NEW RANK", 0);
    for (int i = 0; i < q.won; ++i) won(i == 0 ? TcRoundGain::Medal : TcRoundGain::Ribbon, ("AWARD " + std::to_string(i)).c_str(), 200).times = 1 + i % 3;
    TcRoundAward& gun = won(TcRoundGain::Unlock, "FIRST GUN", 0);
    gun.by = 1u;            // TcUnlockWay::By::Class
    gun.of = 1u;
    gun.need = 200;
    gun.item = 1u;          // TcUnlockKind::Gun
    gun.value = 28u;
    TcRoundAward& sprint = won(TcRoundGain::Unlock, "FASTER LEGS", 0);
    std::snprintf(sprint.source, sizeof(sprint.source), "NEW RANK");
    std::snprintf(won(TcRoundGain::Unlock, "SHINY SCOPE", 0).source, 48, "A GUN");
    e.awards.back().by = 3u; // TcUnlockWay::By::Kills
}

// Goes on with small steps, as a game does.
inline MenuAction TcWait(TcRig& r, float sec, std::string* seen = nullptr, std::string* sounds = nullptr) {
    MenuAction last;
    for (float t = 0.0f; t < sec; t += 0.1f) {
        r.ctx.time_sec -= 0.4f;                                         // Step takes half a second
        last = r.Idle();
        if (sounds && last.ui_sound > 3u) *sounds += static_cast<char>('0' + last.ui_sound);
        for (const char* t2 : {"CLASS 1", "UNLOCKED", "FIRST GUN", "YOU HAVE BEEN PROMOTED!", "FASTER LEGS", "SHINY SCOPE", "AWARD 0", "AWARD 1 x2", "ADDITIONAL POINTS"}) {
            if (seen && r.Shows(t2) && seen->find(t2) == std::string::npos) *seen += std::string(t2) + "|";
        }
    }
    return last;
}

inline int TcRoundPages() {
    struct Size { uint32_t w, h; };
    const TcRound rounds[] = {
        {}, {GameMode::Rush, 2u}, {GameMode::TeamDeathmatch, 0u, true, 0}, {GameMode::SquadRush, 1u, false}, {GameMode::SquadDeathmatch, 2u, false}, {GameMode::SquadDeathmatch, 4u}, {GameMode::Conquest, 2u, true, 26, true}};
    for (const Size z : {Size{1280u, 720u}, Size{1920u, 1080u}, Size{2560u, 1440u}, Size{3440u, 1440u}, Size{1024u, 768u}}) {
        for (const TcRound& q : rounds) {
            TcRig r;
            r.Size(z.w, z.h);
            TcFillRound(r, q);
            r.Go(AppScreen::RoundEnd);
            for (int i = 0; i < 110; ++i) {                             // all pages as they come
                r.Idle();
                if (CheckLayout(r, "after the round")) return 1;
            }
            TC_CHECK(r.dl.show_cursor && r.Shows("NEXT ROUND") && r.Shows("QUIT") && r.Shows("END OF ROUND"));
            for (char tab = '1'; tab <= '8'; ++tab) {
                r.Key(tab);
                UiMouseInput roll = r.Mouse(640.0f, 300.0f);
                roll.wheel_delta = -120;
                for (int i = 0; i < 4; ++i) {
                    r.Step(roll);
                    if (CheckLayout(r, "after the round, tabs")) return 1;
                }
            }
        }
    }

    // Who has won for 4 s, the score board for 5, a second through black, then what the round has brought: the class with its
    // gun, the promotion with what it unlocks, the rest of it in TC's order
    TcRig r;
    TcFillRound(r, {});
    r.Go(AppScreen::RoundEnd);
    r.Idle();
    TC_CHECK(r.Shows("YOUR TEAM WON!") && !r.Shows("Soldier0") && !r.dl.show_cursor);
    TcWait(r, 3.6f);
    TC_CHECK(r.Shows("YOUR TEAM WON!"));
    TcWait(r, 0.8f);
    TC_CHECK(!r.Shows("YOUR TEAM WON!") && r.Shows("Soldier0") && r.Shows("Soldier1"));
    TcWait(r, 5.0f);
    TC_CHECK(r.Shows("Soldier0") && !r.Shows("SKIP"));
    TcWait(r, 1.0f);
    TC_CHECK(r.Shows("SKIP") && !r.Shows("Soldier0") && r.dl.show_cursor);
    std::string seen, sounds;
    TC_CHECK(TcWait(r, 38.0f, &seen, &sounds).type == MenuActionType::None);
    TC_CHECK(seen == "CLASS 1|SHINY SCOPE|AWARD 0|AWARD 1 x2|YOU HAVE BEEN PROMOTED!|UNLOCKED|FASTER LEGS|FIRST GUN|ADDITIONAL POINTS|");
    TC_CHECK(sounds == "645566666666");    // a thing moves in, the promotion, two unlocks, the eight others
    TC_CHECK(!r.Shows("SKIP") && r.Shows("NEXT ROUND"));

    // The tabs
    float x = 0.0f, y = 0.0f;
    TC_CHECK(r.Shows("Soldier0") && r.Find("STATS", x, y));
    r.Click(x, y);
    r.Idle();
    TC_CHECK(r.Shows("K/D RATIO") && r.Shows("2.40") && r.Shows("DOG TAGS TAKEN") && r.Shows("1600"));
    r.Key('2');
    r.Idle();
    TC_CHECK(r.Shows("BRAVO") && r.Shows("YOU FINISHED AS #19"));
    r.Key('3');
    r.Idle();
    TC_CHECK(r.Shows("NONE IN THIS ROUND"));                           // test_tc_assignments.h has some
    r.Key('4');
    r.Idle();
    TC_CHECK(r.Shows("FIRST GUN") && r.Shows("CHARACTERISTICS"));
    r.Click(1168.0f, 280.0f);                                           // the arrow at the right
    r.Idle();
    TC_CHECK(!r.Shows("CHARACTERISTICS"));
    r.Key('5');
    r.Idle();
    TC_CHECK(r.Shows("AWARD 0") && r.Shows("TIMES TAKEN: 3"));
    r.Key('6');
    r.Idle();
    TC_CHECK(r.Shows("VEHICLE 5") && !r.Shows("VEHICLE 7"));
    r.Key('7');
    r.Idle();
    TC_CHECK(r.Shows("CLASS 3") && r.Shows("SECOND GUN") && r.Shows("150") && r.Shows("/700") && r.Shows("NEXT RANK"));
    TC_CHECK(r.Click(145.0f, 647.0f).type == MenuActionType::None);     // QUIT asks first, and nothing else answers meanwhile
    r.Idle();
    TC_CHECK(r.Shows("LEAVE THIS MATCH?") && !CheckLayout(r, "leaving after the round"));
    TC_CHECK(r.Click(1084.0f, 647.0f).type == MenuActionType::None);
    r.Key('1');
    r.Click(735.0f, 397.0f);
    r.Idle();
    TC_CHECK(!r.Shows("LEAVE THIS MATCH?") && r.Shows("CLASS 3"));
    r.Click(145.0f, 647.0f);
    r.Idle();
    TC_CHECK(r.Click(545.0f, 397.0f).type == MenuActionType::DisconnectToMainMenu);
    r.Click(735.0f, 397.0f);
    TC_CHECK(r.Click(268.0f, 647.0f).type == MenuActionType::NextMap && r.Click(1084.0f, 647.0f).type == MenuActionType::PlayAgain);

    // A click or ENTER goes on, SKIP ends the page about the career; on a server nobody has one, and the server begins the next round
    TcRig s;
    TcFillRound(s, {});
    s.Go(AppScreen::RoundEnd);
    s.Idle();
    s.Click(640.0f, 400.0f);
    TC_CHECK(s.Shows("Soldier0"));
    s.Key(0, true);
    s.Idle();
    s.Idle();
    TC_CHECK(s.Shows("SKIP"));
    s.Click(145.0f, 647.0f);
    s.Idle();
    TC_CHECK(!s.Shows("SKIP") && s.Shows("KITS"));
    TcRig n;
    TcFillRound(n, {GameMode::Conquest, 2u, false});
    n.ctx.is_multiplayer = true;
    n.Go(AppScreen::RoundEnd);
    n.Idle();
    TC_CHECK(n.Shows("YOUR TEAM LOST!"));
    for (int i = 0; i < 24; ++i) n.Idle();
    TC_CHECK(n.Shows("STATS") && !n.Shows("KITS") && !n.Shows("AWARDS") && !n.Shows("NEXT ROUND") && !n.Shows("NEXT MAP"));
    n.frame.hud.tc.round_end.next_round_sec = 0.0f;
    TC_CHECK(n.Idle().type == MenuActionType::None);

    // Gun Master tells the player's own place instead of the side that has won
    TcRig g;
    TcFillRound(g, {GameMode::GunMaster, 2u, false});
    TcMatchHud& gun = g.frame.hud.tc;
    gun.gun.list.assign(17u, {0u, 1u});
    gun.gun.level = 3u;
    gun.gun.needed = 1u;
    int ahead = 0;
    for (TcScoreRow& q : gun.score_rows) q.level = q.is_you ? 4u : ahead++ < 2 ? 5u : 2u;
    g.Go(AppScreen::RoundEnd);
    g.Idle();
    TC_CHECK(g.Shows("YOU FINISHED THIRD") && !g.Shows("YOUR TEAM LOST!"));
    for (TcScoreRow& q : gun.score_rows) q.level = 17u;
    gun.gun.level = 16u;
    gun.gun.kills = 1u;
    g.Idle();
    TC_CHECK(g.Shows("YOU WON"));

    // The next one starts when the time is up, once
    TcRig e;
    e.Go(AppScreen::RoundEnd);
    e.frame.hud.tc.round_end.active = true;
    e.frame.hud.tc.round_end.next_round_sec = 0.4f;
    TC_CHECK(e.Idle().type == MenuActionType::None);
    e.frame.hud.tc.round_end.next_round_sec = 0.0f;
    TC_CHECK(e.Idle().type == MenuActionType::PlayAgain);
    TC_CHECK(e.Idle().type == MenuActionType::None);
    return 0;
}

inline int TcAfterRound() {
    TcMenu::DrawWithoutAssets(true);
    const int failed = TcRoundPages();
    TcMenu::DrawWithoutAssets(false);
    if (!failed) std::printf("[test_ui] TC pages after a round: order, times, tabs, layouts at 5 window sizes OK\n");
    return failed;
}

} // namespace turncoat::ui::test

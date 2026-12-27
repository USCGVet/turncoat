#pragma once

// Part of test_ui: the Battlelog (tc_battlelog.h) with nobody in it, and with made-up people and numbers.

#include "test_tc_front.h"

#include "tc_battlelog.h"
#include "../sim/tc_career.h"
#include "../sim/tc_people.h"

#include <memory>

namespace turncoat::ui::test {

// Some rounds with the same people, the career that belongs to them, and the menu on their page
struct BattlelogRig : FrontRig {
    TcRules rules;
    sim::TcCareer career;
    sim::TcPeople people;

    BattlelogRig(int rounds, int others) : FrontRig(true) {
        const auto category = [&](const char* code) {
            rules.awards.categories.push_back({code, -1});
            return static_cast<int32_t>(rules.awards.categories.size()) - 1;
        };
        rules.awards.gun.assign(kTcPrimaryCount, -1);
        rules.awards.gun[1] = category("arOne");
        rules.awards.gun[2] = category("arTwo");
        rules.awards.knife = category("wasK");
        rules.awards.won = category("mwin");
        rules.awards.lost = category("mlos");
        const auto number = [&](TcStat stat, int32_t x = -1) {
            TcCriterion c;
            c.stat = static_cast<int32_t>(stat);
            c.x = x;
            c.possible = true;
            rules.awards.statistics.push_back(c);
        };
        number(TcStat::Kill);
        number(TcStat::Death);
        number(TcStat::RoundOver, rules.awards.won);
        number(TcStat::RoundOver, rules.awards.lost);
        for (int i = 0; i < 60; ++i) rules.career.ranks.push_back({"", "", i * 20000, {}});
        TcAward medal;
        medal.code = "m01";
        medal.group = TcAwardGroup::Medal;
        medal.possible = true;
        rules.awards.awards.push_back(medal);
        career.Read("1234567\nclass assault 900000\nstat 0.-.-.2 7654321\nstat 17.-.-.2 1000\nweapon arOne 1234567 1000 20000000 5000000 360000\nweapon wasK 41 0 0 0 0\nwon m01 3\ntag 45 3 2 9 Bravo00\n");
        career.Use(&rules);
        for (int k = 0; k < rounds; ++k) people.Add(Round(others, k), 202612010900 + k);
        TcUseCareer(&career);
        TcUsePeople(&people);
        Press("BATTLELOG");
    }
    ~BattlelogRig() {
        TcUseCareer(nullptr);
        TcUsePeople(nullptr);
    }

    static TcRoundReport Round(int others, int k) {
        TcRoundReport r;
        r.mod = "TC";
        r.map = "MP_Subway";
        r.mode = k % 2 == 0 ? GameMode::Rush : GameMode::TeamDeathmatch;
        r.over = k % 4 != 3;
        r.winner = static_cast<uint8_t>(k % 3);
        r.seconds = 1500 + k;
        r.best_squad = "ALPHA";
        r.awards = {{"m01", 1}, {"rank12", 1}, {"nobody knows it", 2}};
        for (int i = 0; i <= others; ++i) {
            TcDeeds& d = r.people.emplace_back();
            d.you = i == others / 2;
            char name[24];
            std::snprintf(name, sizeof(name), i == 3 ? "WWWWWWWWWWWWWWWWWWWWWWW" : i % 2 == 0 ? "Alpha%02d" : "Bravo%02d", i);
            d.name = d.you ? "me" : name;
            if (i == 44 || i == 46) {                              // the same model and tag at two efforts
                d.name = "AI-CL-O5.6-MaximumEffort";
                d.mind = TcPlayedBy::Ai;
                d.model = "Claude Opus 5.6";
                d.effort = i == 44 ? "max" : "low";
            }
            if (i == 48) {
                d.name = "Visitor48";
                d.mind = TcPlayedBy::Human;
            }
            d.team = static_cast<uint8_t>(1 + i % 2);
            d.cls = static_cast<uint8_t>(i % 4);
            d.score = i == 0 ? 30000000 : 9000 - i;
            d.kills = i == 0 ? 1000000 : 50 - i % 50;
            d.deaths = i % 9;
            d.knifed = i % 5;
            d.tags = i % 4;
            d.seconds = 1400;
            d.class_s[i % 4] = 1300;
            d.spy_s = i < 2 ? 500 : 0;
            d.of_you = i == 7 ? 4 : i == 8 ? 2 : 0;
            d.by_you = i == 9 ? 5 : i == 7 ? 1 : 0;
            d.guns = {{i % 2 == 0 ? "arOne" : "arTwo", d.kills}, {"from somewhere else", 1}};
        }
        return r;
    }
    // Who is on the first line of the list below the titles
    std::string First(float x) const {
        const TcUiCmd* first = nullptr;
        const float s = std::min(static_cast<float>(ctx.screen_w) / 1280.0f, static_cast<float>(ctx.screen_h) / 720.0f);
        for (const TcUiCmd& c : dl.tc) {
            const float cx = (c.x - (static_cast<float>(ctx.screen_w) - 1280.0f * s) * 0.5f) / s, cy = (c.y - (static_cast<float>(ctx.screen_h) - 720.0f * s) * 0.5f) / s;
            if (c.type == TcUiCmdType::Text && std::fabs(cx - x) < 1.5f && cy > 236.0f && (!first || c.y < first->y)) first = &c;
        }
        return first ? first->text : std::string();
    }
    void Write(const char* text) { for (; *text; ++text) Key(*text); }
};

inline int BattlelogPages() {
    constexpr float kNames = 127.0f;                               // where the names of SOLDIERS begin
    {   // Nobody has played yet
        FrontRig r(false);
        r.Press("BATTLELOG");
        TC_CHECK(r.Shows("PROFILE") && r.Shows("NOTHING YET") && r.Shows("KILLS / DEATHS") && r.Shows("-"));
        for (const char* page : {"STATS", "BATTLE REPORTS", "SOLDIERS"}) {
            r.Press(page);
            TC_CHECK(!CheckLayout(r, page));
        }
        TC_CHECK(r.Shows("NOBODY MET YET") && r.Shows("0 SOLDIERS MET") && r.Key(0, true).type == MenuActionType::None);
        r.Key(0, false, true);
        TC_CHECK(r.Shows("MAIN / BATTLELOG /"));                  // drawn before the key counts
        r.Idle();
        TC_CHECK(r.Shows("MAIN / PLAY /"));
    }

    const auto rig = std::make_unique<BattlelogRig>(5, 80);
    BattlelogRig& r = *rig;
    const std::string own = OptionsState{}.player_name;
    // The player: numbers of the career, not of the rounds above
    TC_CHECK(r.Shows(own.c_str()) && r.Shows("7654.32") && r.Shows("7,654,321 / 1,000") && r.Shows("1,234,567 POINTS") && r.Shows("RANK 59"));
    TC_CHECK(r.Shows("M01") && r.Shows("x3") && r.Shows("Bravo00") && r.Shows("2 PAIRS"));

    // A round, somebody in it, and back the same way
    r.Press("BATTLE REPORTS");
    TC_CHECK(r.Shows("LEFT EARLY") && r.Shows("DRAW"));
    r.Arrow(0, 1);
    r.Key(0, true);
    r.Idle();
    TC_CHECK(r.Shows("BEST SQUAD: ALPHA") && r.Shows("PLACE 41 OF 81") && r.Shows("Alpha02") && r.Shows("BACK"));
    r.Press("Alpha02");
    TC_CHECK(r.Shows("YOU AND THEM") && r.Shows("ROUNDS YOU BOTH WERE IN") && r.Shows("5 OF 5") && !r.Shows("LATEST AWARDS"));
    r.Key(0, false, true);
    r.Idle();
    TC_CHECK(r.Shows("BEST SQUAD: ALPHA"));
    r.Key('q');                                                    // still goes to another tab
    r.Idle();
    TC_CHECK(r.Shows("MAIN / MY SOLDIER /"));
    r.Press("BATTLELOG");
    TC_CHECK(r.Shows("BEST SQUAD: ALPHA"));                       // and the page waits there
    r.Press("BACK");
    TC_CHECK(r.Shows("LENGTH") && r.Text("BACK")->style.size < 14.0f);

    // Everybody: the best first, then by who has killed the player, whom the player has killed, and by name
    r.Press("SOLDIERS");
    TC_CHECK(r.Shows("80 SOLDIERS MET") && r.First(kNames) == "Alpha00" && r.Shows("150,000,000"));
    r.Press("KILLED YOU");
    TC_CHECK(r.First(kNames) == "Bravo07" && r.Shows("YOUR NEMESIS") && r.Shows("20"));
    r.Press("YOU KILLED");
    TC_CHECK(r.First(kNames) == "Bravo09");
    r.Press("SOLDIER");
    TC_CHECK(r.First(kNames) == "AI-CL-O5.6-MaximumEffort");
    r.Press("SOLDIER");
    TC_CHECK(r.First(kNames).rfind("WWWW", 0) == 0);

    // Somebody by name: letters are letters there, ENTER opens the first of them
    r.Press("LOOK FOR A SOLDIER");
    r.Write("eq");
    TC_CHECK(r.Shows("MAIN / BATTLELOG /") && r.Shows("NOBODY HAS THAT NAME") && r.Shows("0 OF 80"));
    UiMouseInput back = r.Mouse(-50.0f, -50.0f);
    back.backspace = true;
    r.Step(back);
    r.Step(back);
    r.Write("aLpHa1");
    TC_CHECK(r.Shows("5 OF 80") && r.First(kNames) == "Alpha18");
    r.Key(0, true);
    r.Idle();
    TC_CHECK(r.Shows("YOU AND THEM") && r.Shows("Alpha18"));
    r.Key(0, false, true);
    r.Idle();
    TC_CHECK(r.Shows("5 OF 80"));
    r.Press("ALL");
    TC_CHECK(r.Shows("80 SOLDIERS MET"));
    r.Press("LOOK FOR A SOLDIER");
    r.Write("x");
    r.Key(0, false, true);                                         // the first ESC ends the writing, the second one leaves the page
    r.Idle();
    TC_CHECK(r.Shows("MAIN / BATTLELOG /") && r.Shows("80 SOLDIERS MET"));

    // Who is no bot: the models with their efforts, and people
    r.Press("AI");
    TC_CHECK(r.Shows("2 OF 80") && r.Shows("MODEL, EFFORT") && r.Shows("CLAUDE OPUS 5.6, MAX") && r.Shows("CLAUDE OPUS 5.6, LOW") && r.First(kNames) == "AI-CL-O5.6-MaximumEffort" && !r.Shows("MET LAST"));
    r.Press("MODEL, EFFORT");                                      // from A: LOW before MAX
    r.Arrow(0, 1);
    r.Key(0, true);
    r.Idle();
    TC_CHECK(r.Shows("YOU AND THEM") && r.Shows("AI-CL-O5.6-MaximumEffort") && r.Shows("CLAUDE OPUS 5.6, LOW") && !r.Shows("CLAUDE OPUS 5.6, MAX") && r.Shows("5 OF 5"));
    r.Press("COMPARE");
    TC_CHECK(r.Shows(own.c_str()) && r.Shows("CLAUDE OPUS 5.6, LOW"));
    r.Press("BACK");
    r.Press("BACK");
    r.Press("PEOPLE");
    TC_CHECK(r.Shows("1 OF 80") && r.First(kNames) == "Visitor48" && r.Shows("HUMAN") && r.Shows("MET LAST"));
    r.Press("BOTS");
    TC_CHECK(r.Shows("77 OF 80"));
    r.Press("ALL");
    r.Press("SOLDIER");
    r.Press("SOLDIER");
    TC_CHECK(r.Shows("80 SOLDIERS MET") && r.First(kNames).rfind("WWWW", 0) == 0);

    // Two next to each other: the player and somebody, then somebody else in the place of the player, and back past both of them
    r.Press(r.First(kNames));                                      // too long for the list, which cuts it short
    r.Press("COMPARE");
    TC_CHECK(r.Shows(own.c_str()) && r.Shows("WWWWWWWWWWWWWWWWWWWWWWW") && r.Shows("KILLED THE OTHER") && r.Shows("7654.32") && r.Shows("BEST ROUND") && !r.Shows("YOU AND THEM"));
    r.Press("SOMEBODY ELSE");                                      // the first of the two buttons
    TC_CHECK(r.Shows("COMPARE WWWWWWWWWWWWWWWWWWWWWWW WITH ..."));
    r.Press("Bravo09");
    TC_CHECK(r.Shows("Bravo09") && r.Shows("WWWWWWWWWWWWWWWWWWWWWWW") && !r.Shows(own.c_str()) && !r.Shows("KILLED THE OTHER") && r.Shows("SCORE PER MINUTE"));
    r.Key(0, false, true);
    r.Idle();
    TC_CHECK(r.Shows("YOU AND THEM") && r.Shows("WWWWWWWWWWWWWWWWWWWWWWW"));
    r.Press("PROFILE");
    r.Press("COMPARE");
    TC_CHECK(r.Shows(("COMPARE " + own + " WITH ...").c_str()));
    r.Arrow(0, 1);
    r.Key(0, true);
    r.Idle();
    TC_CHECK(r.Shows(own.c_str()) && r.Shows("Alpha00") && r.Shows("KILLED THE OTHER"));

    // Another round has been played: whatever was open is about older ones
    r.Press("BATTLE REPORTS");
    r.Arrow(0, 1);
    r.Key(0, true);
    r.people.Add(BattlelogRig::Round(80, 9), 202612022000);
    r.Idle();
    TC_CHECK(r.Shows("TOP GUNS") && r.Shows("NEXT UNLOCKS"));
    return 0;
}

inline int BattlelogLayouts() {
    struct Size { uint32_t w, h; };
    for (const Size z : {Size{1280u, 720u}, Size{1920u, 1080u}, Size{2560u, 1440u}, Size{3840u, 2160u}, Size{3440u, 1440u}, Size{1024u, 768u}}) {
        const auto rig = std::make_unique<BattlelogRig>(55, 200);
        BattlelogRig& r = *rig;
        r.Size(z.w, z.h);
        r.Idle();
        if (CheckLayout(r, "profile") || CheckWidths(r, 96.0f, 453.4f, 270.0f, 662.0f, "own profile, left") || CheckWidths(r, 461.0f, 818.8f, 270.0f, 662.0f, "own profile, middle") ||
            CheckWidths(r, 826.0f, 1184.0f, 270.0f, 662.0f, "own profile, right")) return 1;
        r.Press("STATS");
        for (const char* part : {"GUNS", "GADGETS", "VEHICLES", "MODES AND MAPS", "THE SPY", "OVERVIEW"}) {
            r.Press(part);
            if (CheckLayout(r, part) || CheckWidths(r, 274.0f, 1184.0f, 176.0f, 662.0f, part)) return 1;
        }
        r.Press("BATTLE REPORTS");
        if (CheckLayout(r, "reports") || CheckWidths(r, 96.0f, 1184.0f, 176.0f, 662.0f, "reports")) return 1;
        r.Arrow(0, 1);
        r.Key(0, true);
        for (int i = 0; i < 40; ++i) r.Arrow(0, 1);
        if (CheckLayout(r, "a report") || CheckWidths(r, 96.0f, 630.0f, 288.0f, 662.0f, "a report, left") || CheckWidths(r, 638.0f, 1184.0f, 288.0f, 662.0f, "a report, right")) return 1;
        r.Press("SOLDIERS");
        r.Press("SOLDIER");
        r.Press("SOLDIER");
        if (CheckLayout(r, "soldiers") || CheckWidths(r, 96.0f, 890.0f, 236.0f, 662.0f, "soldiers") || CheckWidths(r, 898.0f, 1184.0f, 176.0f, 662.0f, "the best")) return 1;
        r.Press("AI");
        if (CheckLayout(r, "AI players") || CheckWidths(r, 96.0f, 890.0f, 236.0f, 662.0f, "AI players")) return 1;
        r.Press("AI-CL-O5.6-MaximumEffort");
        r.Idle();
        TC_CHECK(r.Shows("YOU AND THEM"));
        if (CheckLayout(r, "an AI player") || CheckWidths(r, 96.0f, 640.0f, 176.0f, 262.0f, "the model")) return 1;
        r.Press("BACK");
        r.Press("ALL");
        r.Press("SOLDIER");
        r.Press("SOLDIER");
        r.Arrow(0, 1);
        r.Key(0, true);
        r.Idle();
        TC_CHECK(r.Shows("YOU AND THEM"));
        if (CheckLayout(r, "a soldier") || CheckWidths(r, 96.0f, 640.0f, 176.0f, 262.0f, "a long name")) return 1;
        r.Press("COMPARE");
        TC_CHECK(r.Shows("KNIFE KILLS") && r.Shows("SOMEBODY ELSE"));
        if (CheckLayout(r, "two people") || CheckWidths(r, 96.0f, 636.0f, 176.0f, 254.0f, "the left one") || CheckWidths(r, 644.0f, 1184.0f, 176.0f, 662.0f, "the right one")) return 1;
    }
    return 0;
}

inline int BattlelogScreens() {
    TcMenu::DrawWithoutAssets(true);
    const int failed = BattlelogPages() || BattlelogLayouts();
    TcMenu::DrawWithoutAssets(false);
    if (!failed) std::printf("[test_ui] The Battlelog: empty and full, from a round to somebody in it and back, sorted, searched, compared, at 6 window sizes: ok\n");
    return failed;
}

} // namespace turncoat::ui::test

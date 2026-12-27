#pragma once

// Part of test_ui: the page AI PLAYERS, before a match and in the game menu (tc_ai_page.h).

#include "test_tc_front.h"

namespace turncoat::ui::test {

inline void SomeAt(AiTableView& table, int guests) {
    table.guests.clear();
    for (int i = 0; i < guests; ++i) {
        AiGuest g;
        g.tag = i == 0 ? "AI-CL-O5.6-MaximumEffort" : "AI-WWWWWWWWW-WWWWWWWWWWW" + std::to_string(10 + i);
        g.model = i == 0 ? "Claude Opus 5.6" : "A model with quite a long name";
        g.effort = "max";
        g.job = i == 0 ? "spy" : "commander";
        g.in = i % 3 != 1;
        if (!g.in) g.why = "the host lets no AI command, TC had no commander";
        g.thinks = i % 2 == 0;
        g.thought_s = 123.4f;
        g.calls = i == 0 ? 1u : 12345u;
        if (i % 2 == 1) g.from = "192.168.100.200";
        table.guests.push_back(g);
    }
    table.invited = {{7u, "Claude Opus 5.6, max", "", "FOR 4 MIN", true}, {6u, "Claude Haiku 5.5, medium", "", "STOPPED, $2.00: " + std::string(70u, 'X'), false}};
}

inline int AiLayouts() {
    struct Size { uint32_t w, h; };
    for (const Size z : {Size{1280u, 720u}, Size{1920u, 1080u}, Size{3840u, 2160u}, Size{3440u, 1440u}, Size{1024u, 768u}}) {
        for (int kind = 0; kind < 6; ++kind) {
            AiTableView table;
            FrontRig r(true);
            r.ctx.ai = &table;
            r.Size(z.w, z.h);
            r.Idle();
            r.Press("AI PLAYERS");
            if (kind == 1 || kind == 2) r.Press("FOR PROGRAMS ON THIS COMPUTER");
            if (kind == 3) r.Press("FOR THE LOCAL NETWORK AS WELL");
            if (kind == 2) r.Press("JEV 1.13");
            table.open = kind > 0 && kind != 4;
            table.elsewhere = kind == 5;
            table.address = "http://192.168.100.200:65535";
            if (kind == 2) table.refused = "IT NEEDS PYTHON, WHICH IS NOT ON THIS COMPUTER";
            if (kind == 4) {
                r.Press("FOR PROGRAMS ON THIS COMPUTER");
                table.wrong = "PORT 65535 IS TAKEN, PERHAPS BY A SERVER THAT STILL RUNS";
            }
            if (kind > 0) SomeAt(table, kind == 3 ? 16 : 3);
            r.Idle();
            const std::string what = "AI players " + std::to_string(kind);
            if (CheckLayout(r, what.c_str()) || CheckWidths(r, 96.0f, 1184.0f, 140.0f, 620.0f, what.c_str())) return 1;
            for (int i = 0; i < 12; ++i) r.Arrow(0, 1);
            if (CheckLayout(r, "AI players with the arrow keys")) return 1;

            TcRig game;
            game.Size(z.w, z.h);
            game.ctx.ai = &table;
            game.Go(AppScreen::PauseMenu);
            game.Page("AI PLAYERS");
            TC_CHECK(game.Shows("ASK ONE IN") && game.Shows("AT THE TABLE") && !game.Shows("OBJECTIVES"));
            if (CheckLayout(game, "AI players in the game menu")) return 1;
        }
    }
    return 0;
}

inline int AiDoorAndGuests() {
    AiTableView table;
    FrontRig r(true);
    r.ctx.ai = &table;
    r.Press("AI PLAYERS");
    TC_CHECK(r.Shows("MAIN / AI PLAYERS /") && r.Shows("Open the door first.") && r.Shows("Nobody yet.") && !r.Shows("THE WAY THERE"));
    TC_CHECK(r.Press("ASK THEM IN").type == MenuActionType::None);
    MenuAction a = r.Press("FOR PROGRAMS ON THIS COMPUTER");
    TC_CHECK(a.type == MenuActionType::ApplyOptions && a.options.ai.door == AiDoor::Here && r.Shows("..."));
    TC_CHECK(r.Press("ASK THEM IN").type == MenuActionType::None);          // it is not open yet
    table.open = true;
    table.address = "http://127.0.0.1:27970";
    r.Idle();
    TC_CHECK(r.Shows("http://127.0.0.1:27970") && !r.Shows("MATCH CODE") && !r.Shows("Open the door first."));

    // TC had no commander, so the host has to say yes first
    r.Press("COMMANDER");
    TC_CHECK(r.Shows("TC had no commander. Say yes to one above first.") && r.Press("ASK THEM IN").type == MenuActionType::None);
    a = r.Press("YES, ONE FOR EACH SIDE");
    TC_CHECK(a.type == MenuActionType::ApplyOptions && a.options.ai.commander && AiCommands(a.options.ai) && !r.Shows("TC had no commander. Say yes to one above first."));
    a = r.Press("NO, AS IN TC");
    TC_CHECK(a.type == MenuActionType::ApplyOptions && !a.options.ai.commander && r.Shows("TC had no commander. Say yes to one above first."));

    // Whom, how, as what and for how much
    r.Press("HAIKU 5.5");
    r.Press("MAX");
    r.Press("SPY");
    a = r.Press("$5");
    AiOptions wish = a.options.ai;
    TC_CHECK(a.type == MenuActionType::ApplyOptions && std::string(kAiMinds[wish.mind].model) == "claude-haiku-5-5" && std::string(kAiEfforts[wish.effort]) == "max"
              && std::string(kAiJobs[wish.job]) == "spy" && wish.dollars == 5u);
    a = r.Press("ASK THEM IN");
    TC_CHECK(a.type == MenuActionType::AskAiIn && a.options.ai == wish);
    TC_CHECK(r.Press("ON THE WAY").type == MenuActionType::None);           // not twice with a double click
    for (int i = 0; i < 4; ++i) r.Idle();
    TC_CHECK(r.Shows("ASK THEM IN"));
    a = r.Press("A DECISION MODEL");
    TC_CHECK(std::string(AiNameOf(a.options.ai)) == "Jev 1.16" && std::string(AiEffortOf(a.options.ai)).empty() && !r.Shows("XHIGH") && !r.Shows("OPUS 5.6")
              && !r.Shows("Starts Claude Code on this computer, without a window, under your own account."));
    a = r.Press("PERPLEXITY DECIDER 1.3");
    TC_CHECK(AiMindOf(a.options.ai).free && r.Shows("Asks OpenRouter with your own key. Costs nothing, but thinks three times as long."));
    a = r.Press("A MODEL OF YOUR OWN");
    TC_CHECK(AiMindOf(a.options.ai).kind == AiKind::Own && AiNameOf(a.options.ai).empty() && r.Shows("NOT NAMED YET: ai_own_model= IN turncoat.ini") && r.Shows("Nothing. It is your own.") && !r.Shows("$5"));
    AiOptions mine = a.options.ai;
    mine.own_model = "somebody/Thinker-3:27b-q4";
    TC_CHECK(AiNameOf(mine) == "Thinker-3");
    const auto at = [&mine](const char* url) { mine.own_url = url; return std::string(AiModelAt(mine)) + " " + std::to_string(AiModelPort(mine)) + (AiThinksHere(mine) ? " here" : ""); };
    TC_CHECK(at("http://127.0.0.1:11434/v1/chat/completions") == "127.0.0.1:11434 11434 here" && at("http://localhost/v1/chat/completions") == "localhost 80 here"
              && at("http://[::1]/v1") == "[::1] 80 here" && at("http://[::1]:8080") == "[::1]:8080 8080 here" && at("http://192.168.1.20:1234/v1") == "192.168.1.20:1234 1234");
    table.refused = "NO KEY";
    r.Idle();
    TC_CHECK(r.Shows("NO KEY"));
    table.refused.clear();

    // The match code: small letters and digits. Q and E belong to it, and [ESC] leaves it as it was
    a = r.Press("FOR THE LOCAL NETWORK AS WELL");
    TC_CHECK(a.options.ai.door == AiDoor::Lan && r.Shows("NONE"));
    r.Press("MATCH CODE");
    for (const char c : std::string("Qe-7 !")) r.Key(c);
    TC_CHECK(r.Shows("MAIN / AI PLAYERS /"));
    a = r.Key(0, true);
    TC_CHECK(a.type == MenuActionType::ApplyOptions && a.options.ai.code == "qe7");
    r.Idle();
    r.Press("MATCH CODE");
    r.Key('x');
    r.Key(0, false, true);
    r.Idle();
    TC_CHECK(r.menu.GetScreen() == AppScreen::MainMenu && r.Shows("MAIN / AI PLAYERS /") && r.Shows("qe7"));
    r.Press("MATCH CODE");
    for (const char c : std::string("abcdefghij")) r.Key(c);
    a = r.Click(640.0f, 600.0f);                                              // a click elsewhere takes it, and there is an end to its length
    TC_CHECK(a.type == MenuActionType::ApplyOptions && a.options.ai.code == "qe7abcde");

    // With the arrow keys
    r.Press("OPTIONS");
    r.Press("AI PLAYERS");
    r.Arrow(0, 1);
    a = r.Arrow(-1, 0);
    TC_CHECK(a.type == MenuActionType::ApplyOptions && a.options.ai.door == AiDoor::Here);
    a = r.Arrow(-1, 0);
    TC_CHECK(a.options.ai.door == AiDoor::Closed);

    // Who is there
    SomeAt(table, 2);
    r.Idle();
    TC_CHECK(r.Shows("AI-CL-O5.6-MaximumEffort") && r.Shows("Claude Opus 5.6, max") && r.Shows("THINKS") && r.Shows("ITS PROGRAM RUNS FOR 4 MIN"));
    a = r.Press("SEND HOME");
    TC_CHECK(a.type == MenuActionType::SendAiOff && a.ai_tag == "AI-CL-O5.6-MaximumEffort");
    a = r.Press("END IT");
    TC_CHECK(a.type == MenuActionType::EndAi && a.ai_number == 7u);

    // On somebody else's server it is their door, and one's own AI goes there with the match code
    AiTableView there;
    there.elsewhere = true;
    there.address = "http://192.168.0.7:27970";
    TcRig game;
    game.ctx.ai = &there;
    game.Go(AppScreen::PauseMenu);
    game.Page("AI PLAYERS");
    TC_CHECK(!game.Shows("FOR PROGRAMS ON THIS COMPUTER") && game.Shows("http://192.168.0.7:27970") && game.Shows("MATCH CODE"));
    float x = 0.0f, y = 0.0f;
    TC_CHECK(game.Find("ASK THEM IN", x, y) && game.Click(x, y).type == MenuActionType::AskAiIn);
    TC_CHECK(game.Key(0, false, true).type == MenuActionType::None);        // [ESC] closes the page and not the menu
    game.Idle();
    TC_CHECK(game.Shows("OBJECTIVES"));
    return 0;
}

inline int AiPlayersPage() {
    TcMenu::DrawWithoutAssets(true);
    const int failed = AiLayouts() || AiDoorAndGuests();
    TcMenu::DrawWithoutAssets(false);
    if (!failed) std::printf("[test_ui] AI players: layouts at 5 window sizes, the door, the match code, who is asked in and who is sent home OK\n");
    return failed;
}

} // namespace turncoat::ui::test

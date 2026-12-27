#pragma once

// Part of test_ui: TC's assignments with made-up ones, without a TC installation. The page in MY SOLDIER, those of a round after it,
// and the line in the Battlelog. Without TC's texts they are called by their codes.

#include "test_tc_front.h"
#include "test_tc_round.h"

#include "tc_assignments.h"
#include "tc_menu_pen.h"

namespace turncoat::ui::test {

struct Missions {
    TcRules rules;
    sim::TcCareer career;
    TcGunOptions& m416 = TcGunOptionsFor(PrimaryWeaponId::M416);
    const TcGunOptions was = m416;
    static constexpr int32_t kRifles = 0, kGun = 1, kOther = 2, kVehicles = 3;      // categories
    size_t first = 0u, second = 0u, never = 0u, premium = 0u, lone = 0u, long_name = 0u;

    static TcCriterion Goal(TcStat stat, int32_t x, int32_t need, bool possible = true) {
        TcCriterion c;
        c.stat = static_cast<int32_t>(stat);
        c.x = x;
        c.need = need;
        c.possible = possible;
        c.text = "NOBODY HAS EVER WRITTEN DOWN WHAT HAS TO BE DONE HERE";
        return c;
    }
    size_t Add(const char* code, std::vector<TcCriterion> goals, int32_t after = -1, int8_t cls = -1, bool possible = true) {
        TcAward a;
        a.code = a.name = code;
        a.group = TcAwardGroup::Assignment;
        a.points = 2500;
        a.criteria = std::move(goals);
        a.cls = cls;
        a.possible = possible;
        a.from_start = after < 0;
        if (after >= 0) a.after.push_back({after, 1});
        rules.awards.awards.push_back(a);
        return rules.awards.awards.size() - 1u;
    }
    void Give(size_t award, TcUnlockKind kind, uint8_t value, int32_t weapon = -1) {
        TcUnlock u;
        u.id = "u" + std::to_string(rules.awards.unlocks.size());
        u.kind = kind;
        u.value = value;
        u.weapon = weapon;
        if (kind == TcUnlockKind::DogTag) u.image = "dogtag/dta030";
        rules.awards.unlocks.push_back(u);
        TcUnlockWay w;
        w.unlock = static_cast<int32_t>(rules.awards.unlocks.size()) - 1;
        w.by = TcUnlockWay::By::Award;
        w.of = static_cast<int32_t>(award);
        w.need = 1;
        rules.awards.ways.push_back(w);
    }

    explicit Missions(int more = 0) {
        for (const int32_t p : {0, 1000, 8000, 400000}) rules.career.ranks.push_back({"", "", p, {}});
        TcAwards& a = rules.awards;
        a.categories = {{"wahA", -1}, {"arOne", kRifles}, {"arTwo", kRifles}, {"vA", -1}};
        a.gun.assign(kTcPrimaryCount, -1);
        a.gun[static_cast<size_t>(PrimaryWeaponId::M416)] = kGun;
        a.gun[static_cast<size_t>(PrimaryWeaponId::Aek971)] = kOther;
        std::snprintf(m416.camos[0], sizeof(m416.camos[0]), "abu");
        // Not in the order in which they are shown
        second = Add("xpma02", {Goal(TcStat::KillWith, kOther, 4)}, 1);
        first = Add("xpma01", {Goal(TcStat::KillWith, kGun, 10), Goal(TcStat::Revive, -1, 2), Goal(TcStat::KillIn, kVehicles, 5, false)}, -1, 0);
        never = Add("xp3ma01", {Goal(TcStat::KillIn, kVehicles, 20, false)}, -1, -1, false);
        premium = Add("xp3prema01", {Goal(TcStat::KillWith, kGun, 40)});
        lone = Add("xp5ma01", {Goal(TcStat::Avenger, -1, 3)});
        long_name = Add("xp3ma02 with a name that is so much longer than anything that has ever stood in a cell", {Goal(TcStat::Savior, -1, 1000000)}, static_cast<int32_t>(lone));
        Give(first, TcUnlockKind::Gun, static_cast<uint8_t>(PrimaryWeaponId::Aek971));
        Give(second, TcUnlockKind::DogTag, 200u);
        Give(premium, TcUnlockKind::GunCamo, 1u, kGun);
        Give(premium, TcUnlockKind::DogTag, 201u);
        for (int i = 10; i < 10 + more; ++i) Add(("xp4ma" + std::to_string(i)).c_str(), {Goal(TcStat::KillWith, kGun, 100)});
        career.Use(&rules);
        TcUseCareer(&career);
    }
    ~Missions() {
        TcUseCareer(nullptr);
        m416 = was;
    }
    void Kill(int32_t gun, int32_t times) { career.Count(TcStat::KillWith, gun, -1, times); }
};

// What the white bars of that height add up to, in stage units
inline float WhiteBars(const TcRig& r, float high) {
    const float s = std::min(static_cast<float>(r.ctx.screen_w) / 1280.0f, static_cast<float>(r.ctx.screen_h) / 720.0f);
    float all = 0.0f;
    for (const TcUiCmd& c : r.dl.tc) {
        if (c.type == TcUiCmdType::Rect && std::fabs(c.h / s - high) < 0.6f && c.color.x > 0.99f && c.color.y > 0.99f && c.color.z > 0.99f && c.color.w > 0.99f) all += c.w / s;
    }
    return all;
}

inline int AssignmentPage() {
    Missions m;
    FrontRig r(true);
    const std::string gun = NameOfItem(TcPrimaryUi(PrimaryWeaponId::Aek971));
    r.Press("MY SOLDIER");
    r.Press("ASSIGNMENTS");
    // What there is of every expansion, and the first one: only for the class of assault, and one of its goals is not asked for
    TC_CHECK(r.Shows("BACK TO KARKAND   0 OF 2") && r.Shows("ARMORED KILL   0 OF 2") && r.Shows("END GAME   0 OF 1") && !r.Shows("CLOSE QUARTERS   0 OF 0"));
    TC_CHECK(r.Shows("XPMA01") && r.Shows("XPMA02") && !r.Shows("XP5MA01"));
    TC_CHECK(r.Shows("0 / 10") && r.Shows("0 / 2") && r.Shows("NOT NEEDED HERE") && r.Shows("ONLY AS ASSAULT") && r.Shows("+2,500 POINTS"));
    TC_CHECK(r.Shows(gun.c_str()) && r.Shows("OPEN ALREADY") && r.Shows("THEN COMES XPMA02") && !r.Shows("COMPLETED"));
    m.career.PlayAs(2u);
    m.Kill(m.kGun, 5);
    r.Idle();
    TC_CHECK(r.Shows("0 / 10"));
    m.career.PlayAs(0u);
    m.Kill(m.kGun, 7);
    m.career.SetEarning(true);
    r.Idle();
    TC_CHECK(r.Shows("7 / 10") && !r.Shows("OPEN ALREADY") && !r.Shows("EARNED"));

    // The one after it waits, and nothing counts for it before
    m.Kill(m.kOther, 3);
    r.Arrow(1, 0);
    TC_CHECK(r.Shows("AFTER XPMA01") && r.Shows("0 / 4") && r.Shows("DOG TAG") && !r.Shows("THEN COMES XPMA02"));
    m.Kill(m.kGun, 5);
    m.career.Count(TcStat::Revive, -1, -1, 2);
    r.Idle();
    TC_CHECK(m.career.Won(m.first) == 1 && !r.Shows("AFTER XPMA01") && r.Shows("BACK TO KARKAND   1 OF 2"));
    m.Kill(m.kOther, 3);
    r.Idle();
    TC_CHECK(r.Shows("3 / 4"));
    r.Arrow(-1, 0);
    TC_CHECK(r.Shows("COMPLETED") && r.Shows("EARNED") && r.Shows("10 / 10") && r.Shows("2 / 2") && r.Shows("NOT NEEDED HERE"));

    // The arrow keys go on into the next expansion, and back
    r.Arrow(1, 0);
    r.Arrow(1, 0);
    TC_CHECK(r.Shows("ARMORED KILL  PREMIUM   0 OF 1") && r.Shows("NOT ON THESE MAPS") && r.Shows("1 MORE CANNOT BE WON ON THE MAPS OF THIS GAME") && !r.Shows("0 / 20"));
    r.Arrow(-1, 0);
    TC_CHECK(r.Shows("3 / 4"));
    r.Arrow(0, 1);
    TC_CHECK(r.Shows("17 / 40"));                      // the last one there is
    // Two things to be won with one of them: the arrows beside the picture go through them
    const std::string pattern = "CAMOUFLAGE PATTERN, " + NameOfItem(TcPrimaryUi(PrimaryWeaponId::M416));
    TC_CHECK(r.Shows(pattern.c_str()) && !r.Shows("DOG TAG"));
    r.Click(893.0f, 590.0f);
    r.Idle();
    TC_CHECK(!r.Shows(pattern.c_str()) && r.Shows("DOG TAG"));
    r.Click(655.0f, 590.0f);
    r.Idle();
    TC_CHECK(r.Shows(pattern.c_str()));
    r.Press("END GAME   0 OF 1");
    TC_CHECK(r.Shows("0 / 3") && r.Shows("NOTHING BUT THE POINTS"));

    // The Battlelog says how many, and which one is closest
    r.Press("BATTLELOG");
    TC_CHECK(r.Shows("ASSIGNMENTS  1 OF 5") && r.Shows("NEXT: XPMA02") && r.Shows("75.0%") && TcSumOfAssignments(m.career).next == m.second);

    // Nothing leaves its place, whatever the names are like and however far they are
    struct Size { uint32_t w, h; };
    for (const Size z : {Size{1280u, 720u}, Size{1920u, 1080u}, Size{3840u, 2160u}, Size{3440u, 1440u}, Size{1024u, 768u}}) {
        Missions n;
        FrontRig q(z.w != 1920u);
        q.Size(z.w, z.h);
        q.Idle();
        q.Press("MY SOLDIER");
        q.Press("ASSIGNMENTS");
        for (int all = 0; all < 2; ++all) {
            for (int i = 0; i < 8; ++i) {
                if (CheckLayout(q, "assignments") || CheckWidths(q, 96.0f, 636.0f, 492.0f, 660.0f, "goals") || CheckWidths(q, 644.0f, 1184.0f, 492.0f, 660.0f, "rewards")) return 1;
                q.Arrow(all == 0 ? 1 : -1, 0);
            }
            for (const int32_t g : {n.kGun, n.kOther}) n.Kill(g, 100);
            for (const TcStat s : {TcStat::Revive, TcStat::Avenger, TcStat::Savior}) n.career.Count(s, -1, -1, 1000000);
            n.Kill(n.kOther, 100);
        }
        q.Press("BATTLELOG");
        TC_CHECK(q.Shows("ASSIGNMENTS  5 OF 5") && q.Shows("ALL OF THEM WON"));
        if (CheckLayout(q, "assignments in the Battlelog")) return 1;
    }
    return 0;
}

// Through the first pages after a round, to what it has brought
inline void ToProgress(TcRig& r, const TcRound& q) {
    TcFillRound(r, q);
    r.Go(AppScreen::RoundEnd);
    r.Idle();
    r.Click(640.0f, 400.0f);
    r.Key(0, true);
    r.Idle();
    r.Idle();
}

inline int AssignmentsOfRound() {
    Missions m;
    m.career.PlayAs(0u);
    m.Kill(m.kGun, 5);
    m.career.NewRound();
    {   // Nothing in this round: TC's page about them is left out
        TcRig r;
        ToProgress(r, {});
        TC_CHECK(r.Shows("SKIP") && TcAssignmentsOfRound(m.career).empty());
        r.Click(145.0f, 647.0f);
        r.Idle();
        TC_CHECK(r.Shows("NEXT ROUND"));
        r.Key('3');
        r.Idle();
        TC_CHECK(r.Shows("NONE IN THIS ROUND") && r.Shows("ASSIGNMENTS") && r.Shows("TOP PLAYERS"));
    }
    // One is won, another moved on, and what comes after the first one is open. Beyond its goal nothing moves on
    m.Kill(m.kGun, 5);
    TC_CHECK((TcAssignmentsOfRound(m.career) == std::vector<size_t>{m.first, m.premium}) && m.career.CountedBefore(m.first, 0u) == 5);
    m.career.Count(TcStat::Revive, -1, -1, 2);
    TC_CHECK((TcAssignmentsOfRound(m.career) == std::vector<size_t>{m.first, m.premium, m.second}));
    for (const bool pick : {false, true}) {
        TcRig r;
        ToProgress(r, {});
        r.Click(145.0f, 647.0f);
        r.Idle();
        TC_CHECK(r.Shows("SKIP") && r.Shows("ASSIGNMENTS") && r.Shows("XPMA01") && r.Shows("XP3PREMA01") && r.Shows("XPMA02") && !r.Shows("XP5MA01") && !r.Shows("TOP PLAYERS"));
        TC_CHECK(WhiteBars(r, 10.0f) == 0.0f);         // the bars begin where they were
        if (pick) {                                     // whoever wants to read about one stays with it
            r.Click(400.0f, 200.0f);
            r.Idle();
            TC_CHECK(r.Shows("NEXT ROUND") && r.Shows("10 / 40"));
            continue;
        }
        std::string sounds;
        TcWait(r, 2.0f, nullptr, &sounds);
        TC_CHECK(sounds == "7" && std::fabs(WhiteBars(r, 10.0f) - 180.0f * 5.0f / 40.0f) < 1.5f && r.Shows("SKIP"));
        if (CheckLayout(r, "assignments of the round")) return 1;
        TcWait(r, 3.0f);
        TC_CHECK(!r.Shows("SKIP") && r.Shows("NEXT ROUND") && r.Shows("Soldier0"));
        r.Key('3');
        r.Idle();
        TC_CHECK(r.Shows("XPMA01") && r.Shows("COMPLETED") && r.Shows("10 / 10") && !CheckLayout(r, "tab of the assignments"));
        UiMouseInput right = r.Mouse(-50.0f, -50.0f);
        right.step_x = 1;
        r.Step(right);
        r.Idle();
        TC_CHECK(r.Shows("10 / 40"));
    }
    // On a server nobody's career counts
    TcRig n;
    n.ctx.is_multiplayer = true;
    ToProgress(n, {GameMode::Conquest, 2u, false});
    for (int i = 0; i < 24; ++i) n.Idle();
    TC_CHECK(n.Shows("STATS") && !n.Shows("ASSIGNMENTS"));
    m.career.NewRound();
    TC_CHECK(TcAssignmentsOfRound(m.career).empty() && m.career.Won(m.first) == 1);
    // More of them than there is room for: the list goes along with the arrow keys
    Missions many(13);
    many.career.PlayAs(0u);
    many.Kill(many.kGun, 1);
    TcRig r;
    ToProgress(r, {});
    r.Click(145.0f, 647.0f);
    r.Idle();
    TC_CHECK(r.Shows("XPMA01") && r.Shows("XP4MA10") && !r.Shows("XP4MA22") && !CheckLayout(r, "more assignments than there is room for"));
    UiMouseInput down = r.Mouse(-50.0f, -50.0f);
    down.step_y = 1;
    for (int i = 0; i < 4; ++i) r.Step(down);
    r.Idle();
    TC_CHECK(r.Shows("XP4MA22") && !r.Shows("XPMA01") && r.Shows("NEXT ROUND") && !CheckLayout(r, "the last of many assignments"));
    return 0;
}

inline int AssignmentScreens() {
    TcMenu::DrawWithoutAssets(true);
    const int failed = AssignmentPage() || AssignmentsOfRound() ? 1 : 0;
    TcMenu::DrawWithoutAssets(false);
    if (!failed) std::printf("[test_ui] TC assignments: their page, order, rewards, the round's own, the Battlelog, layouts at 5 window sizes OK\n");
    return failed;
}

} // namespace turncoat::ui::test

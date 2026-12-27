#include "tc_assignments.h"

#include "tc_battlelog_parts.h"
#include "tc_menu.h"
#include "tc_menu_parts.h"

#include "../core/tc_awards.h"
#include "../core/tc_rules.h"

// The cells, the list of goals and the box with the reward have the places, sizes and times of TC's page after a round
// (ui/flow/screen/eorassignmentstabscreen), in units of 1280x720. The expansions above them are ours: TC lists them on its web site.
namespace turncoat::ui {
namespace {

using sim::TcCareer;

constexpr float kX = 96.0f, kW = 1088.0f, kHalf = 540.0f, kRewardX = 644.0f;
constexpr float kCellW = 212.0f, kCellH = 122.0f, kApart = 7.0f, kStepX = kCellW + kApart, kStepY = kCellH + kApart;
constexpr float kHead = 24.0f, kGridH = 275.0f;     // the name of a group, and room for it and two rows
constexpr float kStrip = 25.0f;                     // the titles of the lists below
constexpr size_t kInRow = 5u;
constexpr const char* kCheck = "hudtextures/gunmaster/check";
constexpr const char* kPadlock = "iconsshared/iconsshared_padlock";

// What the codes of an expansion's assignments begin with, and of those that only came with Premium
constexpr struct { const char* id; const char* text; const char* code; const char* premium; } kBooks[] = {
    {"ID_M_MOD_XPACK1_FULL_NAME", "BACK TO KARKAND", "xpma", ""},
    {"ID_M_MOD_XPACK2_FULL_NAME", "CLOSE QUARTERS", "xp2ma", "xp2prema"},
    {"ID_M_MOD_XPACK3_FULL_NAME", "ARMORED KILL", "xp3ma", "xp3prema"},
    {"ID_M_MOD_XPACK4_FULL_NAME", "AFTERMATH", "xp4ma", "xp4prema"},
    {"ID_M_MOD_XPACK5_FULL_NAME", "END GAME", "xp5ma", "xp5prema"}};

const TcAward& AwardOf(const TcCareer& c, size_t i) { return c.Rules()->awards.awards[i]; }
std::string NameOf(const TcAward& a) { return UpperText(Txt(a.name.c_str(), a.code.c_str())); }

struct Group { std::string name; std::vector<size_t> of; };
struct Book { std::string name; std::vector<Group> groups; std::vector<size_t> all; };

// The expansions there are assignments of
std::vector<Book> BooksOf(const TcAwards& a) {
    std::vector<Book> out;
    for (const auto& b : kBooks) {
        Book book{UpperText(Txt(b.id, b.text)), {}, {}};
        for (const std::string_view code : {std::string_view(b.code), std::string_view(b.premium)}) {
            Group g{code == b.code ? book.name : book.name + "  " + Txt("ID_M_PREMIUM", "PREMIUM"), {}};
            for (size_t i = 0u; i < a.awards.size() && !code.empty(); ++i) {
                if (a.awards[i].group == TcAwardGroup::Assignment && a.awards[i].code.compare(0u, code.size(), code) == 0) g.of.push_back(i);
            }
            std::sort(g.of.begin(), g.of.end(), [&](size_t l, size_t r) { return a.awards[l].code < a.awards[r].code; });
            if (g.of.empty()) continue;
            book.all.insert(book.all.end(), g.of.begin(), g.of.end());
            book.groups.push_back(std::move(g));
        }
        if (!book.all.empty()) out.push_back(std::move(book));
    }
    return out;
}

std::string WonOf(const TcCareer& c, const std::vector<size_t>& of) {
    const auto can = [&](size_t i) { return AwardOf(c, i).possible; };
    return Num(static_cast<int32_t>(std::count_if(of.begin(), of.end(), [&](size_t i) { return can(i) && c.Won(i) > 0; }))) + " OF " +
           Num(static_cast<int32_t>(std::count_if(of.begin(), of.end(), can)));
}

// TC's bar is the mean of the goals. `before`: when the round began
float ShareOf(const TcCareer& c, size_t i, bool before) {
    if (c.Won(i) > (before ? c.WonInRound(i) : 0)) return 1.0f;
    const std::vector<TcCriterion>& goals = AwardOf(c, i).criteria;
    float sum = 0.0f;
    int n = 0;
    for (size_t k = 0u; k < goals.size(); ++k) {
        if (!goals[k].possible) continue;
        sum += Unit(static_cast<float>(before ? c.CountedBefore(i, k) : c.Counted(i, k)) / static_cast<float>(std::max(1, goals[k].need)));
        ++n;
    }
    return n > 0 ? sum / static_cast<float>(n) : 0.0f;
}

// What had to be won before it was won in this round
bool OpenedInRound(const TcCareer& c, size_t i) {
    const TcAward& a = AwardOf(c, i);
    return a.possible && !a.from_start && c.Begun(i) &&
           std::any_of(a.after.begin(), a.after.end(), [&](const TcAward::After& d) { return c.WonInRound(static_cast<size_t>(d.award)) > 0; });
}

// The first one to look at: what is being worked at, else whatever comes first
size_t FirstOf(const TcCareer& c, const std::vector<size_t>& of) {
    for (const bool open : {true, false}) {
        for (const size_t i : of) if (AwardOf(c, i).possible && (!open || (c.Begun(i) && c.Won(i) == 0))) return i;
    }
    return of.empty() ? SIZE_MAX : of.front();
}

// Things of this game that it gives
std::vector<const TcUnlock*> GiftsOf(const TcAwards& a, size_t award) {
    std::vector<const TcUnlock*> out;
    for (const TcUnlockWay& w : a.ways) {
        if (w.by != TcUnlockWay::By::Award || w.of != static_cast<int32_t>(award) || w.unlock < 0) continue;
        const TcUnlock& u = a.unlocks[static_cast<size_t>(w.unlock)];
        const bool twice = std::any_of(out.begin(), out.end(), [&](const TcUnlock* o) { return o->kind == u.kind && o->value == u.value && o->weapon == u.weapon && o->id == u.id; });
        if (!twice && assets::TcUnlockUi(a, u, std::max<uint8_t>(1u, u.side)).picture[0]) out.push_back(&u);
    }
    return out;
}

std::string KindOf(const TcAwards& a, const TcUnlock& u) {
    switch (u.kind) {
    case TcUnlockKind::Gun:     return TcWeaponCategoryName(TcPrimary(static_cast<PrimaryWeaponId>(u.value)).cat);
    case TcUnlockKind::Sidearm: return Txt("ID_P_CAT_SIDEARM", "SIDEARM");
    case TcUnlockKind::Gadget:  return Txt("ID_P_CAT_GADGET", "GADGET");
    case TcUnlockKind::Camo:    return Txt("ID_P_CAT_CAMO", "CAMOUFLAGE PATTERN");
    case TcUnlockKind::GunCamo: return Txt("ID_P_CAT_CAMO", "CAMOUFLAGE PATTERN") + std::string(", ") + NameOfItem(TcPrimaryUi(a.GunOf(u.weapon)));
    case TcUnlockKind::DogTag:  return "DOG TAG";
    case TcUnlockKind::Bolt:    return Txt("ID_P_CAT_AMMO", "AMMO TYPE");
    default:                     return {};
    }
}

// Text with its middle at that height
void Line(TcPen& p, float x, float middle, std::string_view text, float size, int align = 0, const Vec4& color = kWhite, float alpha = 1.0f, float max_w = 0.0f,
          TcFace face = TcFace::MenuMedium) {
    Say(p, x, middle - 2.0f - 0.73f * size, text, size, align, color, alpha, max_w, face);
}

// run: how much of what the round has added is there. light: of a cell that nothing keeps back
void Cell(TcPen& p, const TcCareer& c, size_t i, float x, float y, bool chosen, bool hot, float run, float light) {
    const TcAward& a = AwardOf(c, i);
    const bool now = c.WonInRound(i) > 0, won = c.Won(i) > 0 && (!now || run >= 1.0f), open = a.possible && c.Begun(i);
    const float alpha = !a.possible ? 0.22f : open ? light : 0.38f, mid = x + kCellW * 0.5f;
    p.Down(x, y, kCellW, kCellH, won ? Rgb(48, 109, 148, 0.62f) : Rgb(9, 13, 16, 0.80f), won ? Rgb(28, 58, 80, 0.62f) : Rgb(30, 36, 41, 0.76f));
    if (hot) p.Rect(x, y, kCellW, kCellH, Rgb(90, 120, 140, 0.60f));
    Corners(p, x, y, kCellW, kCellH);
    Say(p, mid, y + 2.0f, NameOf(a), 16.0f, 1, kWhite, std::max(alpha, 0.45f), kCellW - 12.0f, TcFace::MenuMedium);
    p.Persistence(a.image.c_str(), mid - 120.0f, y + 29.0f, 240.0f, 60.0f, WithA(kWhite, alpha));       // with the edge of the drawing inside the cell
    if (won) p.IconIn(kCheck, x + 186.0f, y + 33.0f, 18.0f, 18.0f);                                      // in the drawing's own square for it
    else if (a.possible && !open) p.IconIn(kPadlock, x + 186.0f, y + 32.0f, 18.0f, 18.0f);
    if (!a.possible) {
        Line(p, mid, y + 106.0f, "NOT ON THESE MAPS", 13.0f, 1, kGrey);
    } else {
        const float whole = 180.0f, before = ShareOf(c, i, true) * whole, share = ShareOf(c, i, false) * whole;
        p.Rect(x + 16.0f, y + 101.0f, whole, 10.0f, WithA(kSky, 0.25f * (open ? 1.0f : 0.5f)));
        p.Rect(x + 16.0f, y + 101.0f, won ? whole : before, 10.0f, Rgb(47, 202, 255));
        if (!won && share > before) p.Rect(x + 16.0f + before, y + 101.0f, (share - before) * run, 10.0f, kWhite);
    }
    if (chosen) p.Frame(x, y, kCellW, kCellH, WithA(kWhite, 0.90f), 2.0f);
}

// What the arrow keys do: across the cells, and with up and down a row
int StepIn(const TcPen& p, int at) { return at + p.in.step_x + p.in.step_y * static_cast<int>(kInRow); }

int PlaceOf(const std::vector<size_t>& of, size_t one) {
    const auto it = std::find(of.begin(), of.end(), one);
    return it != of.end() ? static_cast<int>(it - of.begin()) : -1;
}

} // namespace

float TcAssignmentShare(const TcCareer& c, size_t award) { return ShareOf(c, award, false); }

std::vector<size_t> TcAssignmentsOfRound(const TcCareer& c) {
    std::vector<size_t> out;
    if (!c.Rules()) return out;
    for (const Book& book : BooksOf(c.Rules()->awards)) {
        for (const size_t i : book.all) if (AwardOf(c, i).possible && (c.MovedOn(i) || OpenedInRound(c, i))) out.push_back(i);
    }
    std::stable_sort(out.begin(), out.end(), [&](size_t l, size_t r) { return ShareOf(c, l, false) > ShareOf(c, r, false); });
    return out;
}

TcAssignmentSum TcSumOfAssignments(const TcCareer& c) {
    TcAssignmentSum sum;
    if (!c.Rules()) return sum;
    float best = -1.0f;
    for (const Book& book : BooksOf(c.Rules()->awards)) {
        for (const size_t i : book.all) {
            if (!AwardOf(c, i).possible) continue;
            ++sum.all;
            if (c.Won(i) > 0) { ++sum.won; continue; }
            const float share = ShareOf(c, i, false);
            if (!c.Begun(i) || share <= best) continue;
            best = share;
            sum.next = i;
        }
    }
    return sum;
}

void TcAssignments::ShowAll(TcPen& p) {
    constexpr float kY = 176.0f, kTabs = 30.0f, kGrid = kY + kTabs + 4.0f, kBelow = kGrid + kGridH + 7.0f, kEnd = 658.0f;
    const TcCareer* c = TcCareerInUse();
    const std::vector<Book> books = c && c->Rules() ? BooksOf(c->Rules()->awards) : std::vector<Book>{};
    if (books.empty()) {
        p.Panel(kX, kY, kW, kEnd - kY);
        p.Bold(640.0f, 400.0f, "NOTHING TO SEE HERE", 24.0f, TcLook::Hud, 1);
        p.Text(640.0f, 426.0f, "The assignments could not be read. They came with the expansions of Turncoat.", 16.0f, TcLook::Dim, 1);
        return;
    }
    const auto choose = [&](size_t one) {
        if (one != chosen_) gift_ = 0;
        chosen_ = one;
    };

    std::vector<std::string> names;
    for (const Book& b : books) names.push_back(b.name + "   " + WonOf(*c, b.all));
    book_ = std::min(book_, books.size() - 1u);
    if (const int go = p.Tabs(kX, kY, kW, kTabs, names, static_cast<int>(book_), 17.0f); go >= 0) {
        book_ = static_cast<size_t>(go);
        scroll_ = 0.0f;
    }
    bool seek = PlaceOf(books[book_].all, chosen_) < 0;
    if (seek) choose(FirstOf(*c, books[book_].all));
    if (p.in.step_x != 0 || p.in.step_y != 0) {     // on into the next expansion, and back
        int at = StepIn(p, PlaceOf(books[book_].all, chosen_));
        if (at < 0 && book_ > 0u) {
            at += static_cast<int>(books[--book_].all.size());
        } else if (const int n = static_cast<int>(books[book_].all.size()); at >= n && book_ + 1u < books.size()) {
            at -= n;
            ++book_;
        }
        const std::vector<size_t>& of = books[book_].all;
        choose(of[static_cast<size_t>(std::clamp(at, 0, static_cast<int>(of.size()) - 1))]);
        seek = true;
    }
    const std::vector<Group>& groups = books[book_].groups;

    float all = -kApart;
    for (const Group& g : groups) {
        if (const int at = PlaceOf(g.of, chosen_); seek && at >= 0) {
            const float row = all + kApart + kHead + static_cast<float>(static_cast<size_t>(at) / kInRow) * kStepY;
            scroll_ = std::clamp(scroll_, row + kCellH - kGridH, row - kHead);
        }
        all += kHead + static_cast<float>((g.of.size() + kInRow - 1u) / kInRow) * kStepY;
    }
    battlelog::Scroll(p, scroll_, kX, kGrid, kW + 9.0f, kGridH, all, kStepY);
    p.Clip(kX - 2.0f, kGrid, kW + 4.0f, kGridH);
    const bool inside = p.my >= kGrid && p.my < kGrid + kGridH;
    float y = kGrid - scroll_;
    for (const Group& g : groups) {
        const auto never = std::count_if(g.of.begin(), g.of.end(), [&](size_t i) { return !AwardOf(*c, i).possible; });
        const bool none = never == static_cast<ptrdiff_t>(g.of.size());
        const std::string name = groups.size() > 1u ? g.name : "ASSIGNMENTS"; // the tab above has the name already
        p.Bold(kX + 2.0f, y + 17.5f, none || groups.size() < 2u ? name : name + "   " + WonOf(*c, g.of), 16.0f, TcLook::Friend);
        if (never > 0) p.Text(kX + kW - 2.0f, y + 17.0f, none ? "THEY CANNOT BE WON ON THE MAPS OF THIS GAME" : Num(static_cast<int32_t>(never)) + " MORE CANNOT BE WON ON THE MAPS OF THIS GAME", 13.0f, TcLook::Dim, 2);
        y += kHead;
        for (size_t k = 0u; k < g.of.size(); ++k) {
            const float cx = kX + static_cast<float>(k % kInRow) * kStepX, cy = y + static_cast<float>(k / kInRow) * kStepY;
            if (cy + kCellH <= kGrid || cy >= kGrid + kGridH) continue;
            const bool hot = inside && p.Hot(cx, cy, kCellW, kCellH);
            if (hot && p.in.lmb_clicked) choose(g.of[k]);
            Cell(p, *c, g.of[k], cx, cy, g.of[k] == chosen_, hot, 1.0f, 1.0f);
        }
        y += static_cast<float>((g.of.size() + kInRow - 1u) / kInRow) * kStepY;
    }
    p.Unclip();
    Details(p, *c, kBelow, kEnd - kBelow, -1.0f);
}

bool TcAssignments::ShowRound(TcPen& p, float age) {
    constexpr float kGrid = 140.0f, kTwoRows = kGridH - kHead, kBelow = 427.0f, kBelowH = 175.0f;
    const TcCareer* c = TcCareerInUse();
    const std::vector<size_t> of = c ? TcAssignmentsOfRound(*c) : std::vector<size_t>{};
    if (of.empty()) { NoneInRound(p); return false; }
    bool picked = false;
    const auto choose = [&](size_t one) {
        if (one != chosen_) gift_ = 0;
        chosen_ = one;
        picked = true;
    };
    int at = PlaceOf(of, chosen_);
    if (at < 0) {
        at = 0;
        chosen_ = of.front();
        gift_ = 0;
    }
    const float rows = static_cast<float>((of.size() + kInRow - 1u) / kInRow);
    if (p.live && (p.in.step_x != 0 || p.in.step_y != 0)) {
        at = std::clamp(StepIn(p, at), 0, static_cast<int>(of.size()) - 1);
        choose(of[static_cast<size_t>(at)]);
        const float row = static_cast<float>(at / static_cast<int>(kInRow)) * kStepY;
        scroll_ = std::clamp(scroll_, row + kCellH - kTwoRows, row);
    }
    battlelog::Scroll(p, scroll_, kX, kGrid, kW + 9.0f, kTwoRows, rows * kStepY - kApart, kStepY);
    const float run = Unit(age - 1.0f), came = 0.2f + 0.8f * Unit((age - 2.0f) * 2.0f);     // what was opened comes to light last
    p.Clip(kX - 2.0f, kGrid - 2.0f, kW + 4.0f, kTwoRows + 4.0f);
    for (size_t k = 0u; k < of.size(); ++k) {
        const float cx = kX + static_cast<float>(k % kInRow) * kStepX, cy = kGrid + static_cast<float>(k / kInRow) * kStepY - scroll_;
        if (cy + kCellH <= kGrid || cy >= kGrid + kTwoRows) continue;
        const bool hot = p.my >= kGrid && p.my < kGrid + kTwoRows && p.Hot(cx, cy, kCellW, kCellH);
        if (hot && p.in.lmb_clicked) choose(of[k]);
        Cell(p, *c, of[k], cx, cy, of[k] == chosen_, hot, run, OpenedInRound(*c, of[k]) ? came : 1.0f);
    }
    p.Unclip();
    Details(p, *c, kBelow, kBelowH, run);
    return picked;
}

// The goals of the chosen one at the left, what it gives at the right
void TcAssignments::Details(TcPen& p, const TcCareer& c, float y, float h, float run) {
    const TcAwards& all = c.Rules()->awards;
    const TcAward& a = all.awards[chosen_];
    const bool won = c.Won(chosen_) > 0, begun = c.Begun(chosen_);
    const float top = y + kStrip, body = h - kStrip, line = y + kStrip * 0.5f;

    BlueBox(p, kX, y, kHalf, kStrip);
    const char* const title = Txt("ID_M_REQUIREMENTS", "REQUIREMENTS");
    Line(p, kX + 5.0f, line, title, 18.0f);
    float x = kX + 17.0f + p.Width(title, 18.0f);
    if (a.cls >= 0) {
        const std::string only = std::string("ONLY AS ") + ClassName(static_cast<TcSoldierClass>(a.cls));
        p.IconIn(SmallClassIcon(static_cast<uint8_t>(a.cls)), x, y + 3.5f, 18.0f, 18.0f);
        Line(p, x + 23.0f, line, only, 14.0f, 0, Rgb(255, 178, 92));
        x += 31.0f + p.Width(only, 14.0f);
    }
    std::string stands;
    if (!a.possible) stands = "NOT ON THESE MAPS";
    else if (won) stands = "COMPLETED";
    else if (!begun) {
        for (const TcAward::After& d : a.after) if (c.Won(static_cast<size_t>(d.award)) < d.times) stands += (stands.empty() ? "AFTER " : ", ") + NameOf(AwardOf(c, static_cast<size_t>(d.award)));
    }
    stands = p.Fit(stands, 14.0f, kX + kHalf - 34.0f - x, TcFace::MenuMedium);
    Line(p, kX + kHalf - 28.0f, line, stands, 14.0f, 2);
    if (won) p.IconIn(kCheck, kX + kHalf - 23.0f, y + 4.0f, 17.0f, 17.0f);
    else if (a.possible && !begun) p.IconIn(kPadlock, kX + kHalf - 23.0f, y + 4.0f, 17.0f, 17.0f);

    p.Rect(kX, top, kHalf, body, Rgb(6, 10, 13, 0.70f));
    const float row = std::min(28.0f, body / static_cast<float>(std::max<size_t>(1u, a.criteria.size())));
    for (size_t k = 0u; k < a.criteria.size(); ++k) {
        const TcCriterion& g = a.criteria[k];
        const float ry = top + row * static_cast<float>(k), alpha = !a.possible || !g.possible ? 0.40f : begun ? 1.0f : 0.65f;
        const int32_t have = won ? g.need : std::min(c.Counted(chosen_, k), g.need);
        const std::string value = !a.possible ? std::string() : !g.possible ? "NOT NEEDED HERE" : Num(have) + " / " + Num(g.need);
        p.Rect(kX, ry, kHalf, row - 1.0f, Rgb(46, 52, 57, 0.45f));
        const float size = g.possible ? 18.0f : 14.0f;
        Line(p, kX + 5.0f, ry + row * 0.5f - 2.0f, Txt(g.text.c_str(), "..."), 18.0f, 0, kWhite, alpha, kHalf - 30.0f - p.Width(value, size));
        Line(p, kX + kHalf - 6.0f, ry + row * 0.5f - 2.0f, value, size, 2, have >= g.need && g.possible ? kSky : kWhite, alpha);
        if (!g.possible || !a.possible) continue;
        const float whole = kHalf / static_cast<float>(std::max(1, g.need)), share = whole * static_cast<float>(have);
        const float before = run < 0.0f ? share : std::min(share, whole * static_cast<float>(c.CountedBefore(chosen_, k)));
        p.Rect(kX, ry + row - 4.0f, kHalf, 3.0f, WithA(kSky, 0.20f));
        p.Rect(kX, ry + row - 4.0f, before, 3.0f, Rgb(47, 202, 255, begun ? 1.0f : 0.5f));
        if (share > before) p.Rect(kX + before, ry + row - 4.0f, (share - before) * run, 3.0f, kWhite);
    }

    BlueBox(p, kRewardX, y, kHalf, kStrip);
    Line(p, kRewardX + 5.0f, line, "REWARD", 18.0f);
    if (a.points > 0) Line(p, kRewardX + kHalf - 6.0f, line, "+" + battlelog::Num(a.points) + " POINTS", 16.0f, 2);
    p.Rect(kRewardX, top, kHalf, body, Rgb(18, 18, 18, 0.92f));
    Corners(p, kRewardX, top, kHalf, body);
    const std::vector<const TcUnlock*> gifts = GiftsOf(all, chosen_);
    const int n = static_cast<int>(gifts.size());
    gift_ = std::clamp(gift_, 0, std::max(0, n - 1));
    constexpr float kPicture = 260.0f, kText = kRewardX + 265.0f, kTextW = kHalf - 274.0f;
    if (n == 0) {
        Line(p, kRewardX + kHalf * 0.5f, top + body * 0.42f, a.points > 0 ? "NOTHING BUT THE POINTS" : "NOTHING THAT THERE IS IN THIS GAME", 18.0f, 1, kGrey);
    } else {
        const TcUnlock& u = *gifts[static_cast<size_t>(gift_)];
        const TcUiName ui = assets::TcUnlockUi(all, u, std::max<uint8_t>(1u, u.side));
        // Without earning everything is there from the start, but what has been earned is said
        const char* const yours = won ? "EARNED" : !c.Earning() && u.kind != TcUnlockKind::DogTag ? "OPEN ALREADY" : "";
        const float middle = top + body * 0.5f, side_len = u.kind == TcUnlockKind::DogTag ? 200.0f : 240.0f;
        p.Clip(kRewardX, top, kPicture, body);
        p.Contain(LargePicture(ui.picture), kRewardX + (kPicture - side_len) * 0.5f, middle - 4.0f - side_len * 0.5f, side_len, side_len, WithA(kWhite, a.possible ? 1.0f : 0.45f));
        p.Unclip();
        for (int side = -1; side <= 1 && n > 1; side += 2) {
            const float ax = side < 0 ? kRewardX : kRewardX + kPicture - 22.0f, mid = ax + 11.0f, tip = 5.0f * static_cast<float>(side);
            const bool hot = p.Hot(ax, top, 22.0f, body);
            p.Rect(ax, top, 22.0f, body, hot ? Rgb(90, 120, 140, 0.60f) : Rgb(40, 55, 65, 0.60f));
            p.Tri(mid + tip, middle, mid - tip, middle - 9.0f, mid - tip, middle + 9.0f, kWhite);
            if (hot && p.in.lmb_clicked) gift_ = (gift_ + side + n) % n;
        }
        Line(p, kText, top + 15.0f, NameOfItem(ui), 20.0f, 0, Rgb(255, 153, 0), 1.0f, kTextW, TcFace::MenuBold);
        Line(p, kText, top + 35.0f, KindOf(all, u), 14.0f, 0, kSky, 1.0f, kTextW);
        if (u.kind == TcUnlockKind::Gun) {
            const TcGunFacts f = TcFactsOf(static_cast<PrimaryWeaponId>(u.value));
            const auto fact = [&](float at, const char* id, const char* text, const std::string& value) {
                Line(p, kText, top + at, Txt(id, text), 14.0f);
                Line(p, kText + kTextW, top + at, value, 14.0f, 2, kSky);
            };
            fact(56.0f, "ID_M_CUST_AMMO", "AMMO", f.caliber);
            fact(73.0f, "ID_M_CUST_ROF", "RATE OF FIRE", Num(f.rpm));
            fact(90.0f, "ID_M_CUST_RANGE", "RANGE", Num(f.range_m) + " M");
        } else {
            float ty = top + 58.0f;
            for (const std::string& t : p.Wrap(ui.desc_id[0] ? Txt(ui.desc_id, "") : "", 14.0f, kTextW, 3u)) {
                Line(p, kText, ty, t, 14.0f, 0, kWhite, 0.70f);
                ty += 17.0f;
            }
        }
        if (yours[0]) Line(p, kRewardX + kPicture * 0.5f, top + body - 12.0f, yours, 13.0f, 1, won ? kSky : kGrey);
    }

    std::string next;
    int waiting = 0;
    for (size_t i = 0u; i < all.awards.size(); ++i) {
        const TcAward& o = all.awards[i];
        const bool waits = o.group == TcAwardGroup::Assignment && o.possible &&
                           std::any_of(o.after.begin(), o.after.end(), [&](const TcAward::After& d) { return static_cast<size_t>(d.award) == chosen_; });
        if (waits) next += (waiting++ == 0 ? "" : ", ") + NameOf(o);
    }
    if (waiting == 0) return;
    const float room = n == 0 ? kHalf - 20.0f : kTextW;
    const std::vector<std::string> lines = p.Wrap((waiting > 1 ? "THEN COME " : "THEN COMES ") + next, 14.0f, room, 2u);
    for (size_t k = 0u; k < lines.size(); ++k) {
        const float ny = top + body - 13.0f - 17.0f * static_cast<float>(lines.size() - 1u - k);
        Line(p, n == 0 ? kRewardX + kHalf * 0.5f : kText, ny, lines[k], 14.0f, n == 0 ? 1 : 0, Rgb(255, 178, 92), 1.0f, room);
    }
}

} // namespace turncoat::ui

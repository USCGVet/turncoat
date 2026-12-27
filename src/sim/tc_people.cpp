#include "tc_people.h"

#include <algorithm>
#include <charconv>
#include <ctime>
#include <iterator>
#include <limits>

namespace turncoat::sim {
namespace {

// The people:
//   people 1
//   you rounds=3 won=2 lost=1 score=8400 kills=31 ...
//   mode conquest rounds=3 ...
//   map MP_Subway rounds=3 ...
//   man HanSoloQueue rounds=3 ... you=2,1,1,0 first=202612241905 last=202612242010 map=MP_Subway guns=arM16:10,pM9:2
// The rounds, the latest first, each with its score board (score, kills, deaths, side, squad, class, spy, name; * = the player):
//   battles 1
//   battle 202612241905 mod=TC map=MP_Subway mode=conquest over=1 winner=1 team=1 results=57,0,0,0 sec=1234 best=ALPHA_2 awards=r08:3
//   r 4210 12 3 1 2 0 0 HanSoloQueue
// Whoever is no bot has mind=human or mind=ai model=Claude_Opus_5.6 effort=max, and in a score board the same three words after the
// name: ai Claude_Opus_5.6 max.
constexpr int32_t kVersion = 1;

constexpr int32_t kMost = 2000000000;
// Whoever leaves within so many seconds, and has neither done nor suffered anything, was not really there
constexpr int32_t kHardly = 30;

void grow(int32_t& n, int32_t by) { n = static_cast<int32_t>(std::clamp<int64_t>(int64_t{ n } + std::max(0, by), 0, kMost)); }

// --- Reading ---------------------------------------------------------------------------------------------------------

std::string_view cut_line(std::string_view& text) {
    const size_t e = text.find('\n');
    std::string_view line = text.substr(0u, e);
    text.remove_prefix(e == std::string_view::npos ? text.size() : e + 1u);
    if (!line.empty() && line.back() == '\r') line.remove_suffix(1u);
    return line;
}

// What stands before the next `at`; `rest` begins after it
std::string_view cut(std::string_view& rest, char at) {
    const size_t e = rest.find(at);
    const std::string_view word = rest.substr(0u, e);
    rest.remove_prefix(e == std::string_view::npos ? rest.size() : e + 1u);
    return word;
}

std::string_view cut_word(std::string_view& rest) {
    while (!rest.empty() && (rest.front() == ' ' || rest.front() == '\t')) rest.remove_prefix(1u);
    return cut(rest, ' ');
}

template <class N>
bool number(std::string_view word, N& out) {
    N n = 0;
    const auto [end, error] = std::from_chars(word.data(), word.data() + word.size(), n);
    if (word.empty() || error != std::errc{} || end != word.data() + word.size() || n < 0) return false;
    out = n;
    return true;
}

// "3,0,12": as many as there are, the others stay
template <size_t N>
bool numbers(std::string_view word, int32_t* const (&out)[N]) {
    for (size_t i = 0u; i < N && !word.empty(); ++i) if (!number(cut(word, ','), *out[i])) return false;
    return true;
}

bool guns(std::string_view word, std::vector<TcGunKills>& out) {
    while (!word.empty()) {
        std::string_view one = cut(word, ',');
        TcGunKills g;
        g.gun = cut(one, ':');
        if (g.gun.empty() || !number(one, g.kills)) return false;
        out.push_back(std::move(g));
    }
    return true;
}

bool mind_of(std::string_view word, TcPlayedBy& out) {
    out = word == "ai" ? TcPlayedBy::Ai : (word == "human" ? TcPlayedBy::Human : TcPlayedBy::Bot);
    return out != TcPlayedBy::Bot;
}
std::string words_of(std::string_view word) {
    std::string text(word);
    std::replace(text.begin(), text.end(), '_', ' ');
    return text;
}

// One "key=value" about somebody. Those nobody knows go to `more`.
bool about(std::string_view key, std::string_view value, TcPeople::Sum& s, bool& known) {
    known = true;
    if (key == "rounds") return number(value, s.rounds);
    if (key == "won") return number(value, s.won);
    if (key == "lost") return number(value, s.lost);
    if (key == "score") return number(value, s.score);
    if (key == "kills") return number(value, s.kills);
    if (key == "deaths") return number(value, s.deaths);
    if (key == "sec") return number(value, s.seconds);
    known = false;
    return true;
}

bool about(std::string_view key, std::string_view value, TcPeople::Person& p, bool& known) {
    if (!about(key, value, static_cast<TcPeople::Sum&>(p), known)) return false;
    if (known) return true;
    known = true;
    if (key == "head") return number(value, p.headshots);
    if (key == "knife") return number(value, p.knifed);
    if (key == "tags") return number(value, p.tags);
    if (key == "class") return numbers(value, { &p.class_s[0], &p.class_s[1], &p.class_s[2], &p.class_s[3] });
    if (key == "spy") return numbers(value, { &p.spy_rounds, &p.spy_s, &p.spy_knifed });
    if (key == "best") return numbers(value, { &p.best_score, &p.best_kills });
    if (key == "with") return number(value, p.with_you);
    if (key == "you") return numbers(value, { &p.by_you, &p.of_you, &p.tags_by_you, &p.tags_of_you });
    if (key == "first") return number(value, p.first);
    if (key == "last") return number(value, p.last);
    if (key == "map") { p.map = value; return true; }
    if (key == "mind") { known = mind_of(value, p.mind); return true; }
    if (key == "model") { p.model = words_of(value); return true; }
    if (key == "effort") { p.effort = words_of(value); return true; }
    if (key == "guns") return guns(value, p.guns);
    known = false;
    return true;
}

template <class T>
bool line_about(std::string_view rest, T& t, std::string* more) {
    while (!rest.empty()) {
        const std::string_view word = cut_word(rest);
        if (word.empty()) continue;
        std::string_view value = word;
        const std::string_view key = cut(value, '=');
        bool known = false;
        if (key.size() < word.size() && !about(key, value, t, known)) return false;
        if (!known && more) (*more += ' ') += word;
    }
    return true;
}

bool line_about(std::string_view rest, TcPeople::Battle& b) {
    if (!number(cut_word(rest), b.when)) return false;
    while (!rest.empty()) {
        const std::string_view word = cut_word(rest);
        if (word.empty()) continue;
        std::string_view value = word;
        const std::string_view key = cut(value, '=');
        int32_t n = 0;
        bool good = true;
        if (key == "mod") b.mod = value;
        else if (key == "map") b.map = value;
        else if (key == "mode") good = GameModeFromText(std::string(value), b.mode);
        else if (key == "over") { good = number(value, n); b.over = n != 0; }
        else if (key == "winner") { good = number(value, n) && n < 9; b.winner = static_cast<uint8_t>(n); }
        else if (key == "team") { good = number(value, n) && n < 9; b.team = static_cast<uint8_t>(n); }
        else if (key == "results") good = numbers(value, { &b.results[0], &b.results[1], &b.results[2], &b.results[3] });
        else if (key == "sec") good = number(value, b.seconds);
        else if (key == "best") b.best_squad = words_of(value);
        else if (key == "awards") good = guns(value, b.awards);
        else (b.more += ' ') += word;
        if (!good) return false;
    }
    return true;
}

bool line_about(std::string_view rest, TcPeople::Row& r) {
    int32_t team = 0, squad = 0, cls = 0, spy = 0;
    for (int32_t* const n : { &r.score, &r.kills, &r.deaths, &team, &squad, &cls, &spy }) if (!number(cut_word(rest), *n)) return false;
    const std::string_view name = cut_word(rest);
    if (name.empty() || team > 255 || squad > 255 || cls > 3) return false;
    r.team = static_cast<uint8_t>(team);
    r.squad = static_cast<uint8_t>(squad);
    r.cls = static_cast<uint8_t>(cls);
    r.spy = spy != 0;
    if (name != "*") r.name = name;
    if (mind_of(cut_word(rest), r.mind) && r.mind == TcPlayedBy::Ai) {
        r.model = words_of(cut_word(rest));
        r.effort = words_of(cut_word(rest));
    }
    return true;
}

// --- Writing ---------------------------------------------------------------------------------------------------------

template <class N>
void put(std::string& out, N n) {
    char b[24];
    out.append(b, std::to_chars(b, b + sizeof(b), n).ptr);
}

template <class N>
void put(std::string& out, const char* key, N n) {
    if (n == 0) return;
    ((out += ' ') += key) += '=';
    put(out, n);
}

template <size_t N>
void put(std::string& out, const char* key, const int32_t (&n)[N]) {
    size_t last = N;
    while (last > 0u && n[last - 1u] == 0) --last;
    if (last == 0u) return;
    ((out += ' ') += key) += '=';
    for (size_t i = 0u; i < last; ++i) {
        if (i > 0u) out += ',';
        put(out, n[i]);
    }
}

// Names stand in a line of words
void put(std::string& out, const char* key, const std::string& word) {
    if (word.empty()) return;
    ((out += ' ') += key) += '=';
    for (const char c : word) out += static_cast<unsigned char>(c) <= ' ' ? '_' : c;
}

void put(std::string& out, const TcPeople::Person& p, const char* mind) {
    put(out, "mind", std::string(mind));
    put(out, "model", p.model);
    put(out, "effort", p.effort);
}

void put(std::string& out, const char* key, const std::vector<TcGunKills>& list) {
    if (list.empty()) return;
    ((out += ' ') += key) += '=';
    for (const TcGunKills& g : list) {
        if (&g != &list.front()) out += ',';
        (out += g.gun) += ':';
        put(out, g.kills);
    }
}

void put(std::string& out, const TcPeople::Sum& s) {
    put(out, "rounds", s.rounds);
    put(out, "won", s.won);
    put(out, "lost", s.lost);
    put(out, "score", s.score);
    put(out, "kills", s.kills);
    put(out, "deaths", s.deaths);
    put(out, "sec", s.seconds);
}

void put(std::string& out, const TcPeople::Person& p) {
    put(out, static_cast<const TcPeople::Sum&>(p));
    put(out, "head", p.headshots);
    put(out, "knife", p.knifed);
    put(out, "tags", p.tags);
    put(out, "class", p.class_s);
    put(out, "spy", { p.spy_rounds, p.spy_s, p.spy_knifed });
    put(out, "best", { p.best_score, p.best_kills });
    put(out, "with", p.with_you);
    put(out, "you", { p.by_you, p.of_you, p.tags_by_you, p.tags_of_you });
    put(out, "first", p.first);
    put(out, "last", p.last);
    put(out, "map", p.map);
    put(out, "guns", p.guns);
    (out += p.more) += '\n';
}

// --- Adding ----------------------------------------------------------------------------------------------------------

void add(TcPeople::Sum& s, const TcDeeds& d, const TcRoundReport& r) {
    grow(s.rounds, 1);
    if (r.over && r.winner != 0u) grow(r.winner == d.team ? s.won : s.lost, 1);
    grow(s.score, d.score);
    grow(s.kills, d.kills);
    grow(s.deaths, d.deaths);
    grow(s.seconds, d.seconds);
}

void add(TcPeople::Person& p, const TcDeeds& d, const TcRoundReport& r, uint8_t players_team, int64_t when) {
    add(static_cast<TcPeople::Sum&>(p), d, r);
    grow(p.headshots, d.headshots);
    grow(p.knifed, d.knifed);
    grow(p.tags, d.tags);
    for (size_t c = 0u; c < 4u; ++c) grow(p.class_s[c], d.class_s[c]);
    if (d.spy_s > 0) grow(p.spy_rounds, 1);
    grow(p.spy_s, d.spy_s);
    grow(p.spy_knifed, d.spy_knifed);
    p.best_score = std::max(p.best_score, d.score);
    p.best_kills = std::max(p.best_kills, d.kills);
    if (!d.you && d.team == players_team) grow(p.with_you, 1);
    grow(p.by_you, d.by_you);
    grow(p.of_you, d.of_you);
    grow(p.tags_by_you, d.tags_by_you);
    grow(p.tags_of_you, d.tags_of_you);
    if (p.first == 0) p.first = when;
    p.last = std::max(p.last, when);
    p.map = r.map;
    for (const TcGunKills& g : d.guns) {
        const auto it = std::find_if(p.guns.begin(), p.guns.end(), [&](const TcGunKills& k) { return k.gun == g.gun; });
        if (it != p.guns.end()) grow(it->kills, g.kills);
        else p.guns.push_back(g);
    }
    std::stable_sort(p.guns.begin(), p.guns.end(), [](const TcGunKills& a, const TcGunKills& b) { return a.kills > b.kills; });
}

TcPeople::Tally& tally_of(std::vector<TcPeople::Tally>& list, const std::string& name) {
    const auto it = std::find_if(list.begin(), list.end(), [&](const TcPeople::Tally& t) { return t.of == name; });
    if (it != list.end()) return *it;
    list.emplace_back().of = name;
    return list.back();
}

int32_t day_number(int64_t date) { // days since some day, by the calendar everybody uses
    const int64_t day = date / 10000 % 100, month = date / 1000000 % 100, y = date / 100000000 - (month <= 2 ? 1 : 0);
    const int64_t era = (y >= 0 ? y : y - 399) / 400, of_era = y - era * 400;
    const int64_t of_year = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
    return static_cast<int32_t>(era * 146097 + of_era * 365 + of_era / 4 - of_era / 100 + of_year);
}

} // namespace

int64_t TcDateNow() {
    const std::time_t clock = std::time(nullptr);
    std::tm t{};
    if (localtime_s(&t, &clock) != 0) return 0;
    return (((int64_t{ t.tm_year } + 1900) * 100 + t.tm_mon + 1) * 100 + t.tm_mday) * 10000 + t.tm_hour * 100 + t.tm_min;
}

int32_t TcDaysBetween(int64_t from, int64_t to) { return day_number(to) - day_number(from); }

void TcPeople::Read(std::string_view people, std::string_view battles) {
    const uint32_t revision = revision_ + 1u;
    *this = TcPeople{};
    revision_ = revision;
    people_.reserve(static_cast<size_t>(std::count(people.begin(), people.end(), '\n')) + 1u);
    while (!people.empty()) {
        const std::string_view line = cut_line(people);
        std::string_view rest = line;
        const std::string_view kind = cut_word(rest);
        if (kind.empty()) continue;
        if (kind == "people") {
            if (int32_t v = 0; number(cut_word(rest), v)) people_version_ = std::max(v, kVersion);
        } else if (kind == "you") {
            Person p;
            if (line_about(rest, p, &p.more)) you_ = std::move(p);
        } else if (kind == "man") {
            Person p;
            p.name = cut_word(rest);
            if (p.name.empty() || !line_about(rest, p, &p.more)) continue;
            if (index_.emplace(p.Key(), static_cast<uint32_t>(people_.size())).second) people_.push_back(std::move(p));
        } else if (kind == "mode" || kind == "map") {
            Tally t;
            t.of = cut_word(rest);
            if (!t.of.empty() && line_about(rest, t, nullptr)) (kind == "map" ? maps_ : modes_).push_back(std::move(t));
        } else {
            (more_people_ += line) += '\n';
        }
    }
    bool skipping = false;                       // the board of a round whose first line is broken
    while (!battles.empty()) {
        const std::string_view line = cut_line(battles);
        std::string_view rest = line;
        const std::string_view kind = cut_word(rest);
        if (kind.empty()) continue;
        if (kind == "battles") {
            if (int32_t v = 0; number(cut_word(rest), v)) battles_version_ = std::max(v, kVersion);
        } else if (kind == "battle") {
            Battle b;
            skipping = !line_about(rest, b);
            if (skipping) continue;
            if (!battles_.empty()) b.rows.reserve(battles_.back().rows.size() + 1u);
            battles_.push_back(std::move(b));
        } else if (kind == "r") {
            Row r;
            if (skipping || battles_.empty() || !line_about(rest, r)) continue;
            Battle& b = battles_.back();
            b.rows.push_back(std::move(r));
            if (b.rows.back().you() && b.place == 0u) b.place = static_cast<uint32_t>(b.rows.size());
        } else if (!skipping) {
            ((battles_.empty() ? more_battles_ : battles_.back().lines) += line) += '\n';
        }
    }
    std::stable_sort(battles_.begin(), battles_.end(), [](const Battle& a, const Battle& b) { return a.when > b.when; });
    if (battles_.size() > kBattles) battles_.resize(kBattles);
}

std::string TcPeople::PeopleText() const {
    std::string out;
    out.reserve(200u * (people_.size() + 8u));
    out += "people ";
    put(out, people_version_);
    out += '\n';
    out += more_people_;
    out += "you";
    put(out, you_);
    for (const auto* const list : { &modes_, &maps_ }) {
        for (const Tally& t : *list) {
            (out += list == &modes_ ? "mode " : "map ") += t.of;
            put(out, static_cast<const Sum&>(t));
            out += '\n';
        }
    }
    for (const Person& p : people_) {
        (out += "man ") += p.name;
        if (p.mind != TcPlayedBy::Bot) put(out, p, p.mind == TcPlayedBy::Ai ? "ai" : "human");
        put(out, p);
    }
    return out;
}

std::string TcPeople::BattlesText() const {
    std::string out;
    size_t rows = 0u;
    for (const Battle& b : battles_) rows += b.rows.size() + 8u;
    out.reserve(40u * rows + 64u);
    out += "battles ";
    put(out, battles_version_);
    out += '\n';
    out += more_battles_;
    for (const Battle& b : battles_) {
        out += "battle ";
        put(out, b.when);
        put(out, "mod", b.mod);
        put(out, "map", b.map);
        put(out, "mode", std::string(GameModeKey(b.mode)));
        put(out, "over", b.over ? 1 : 0);
        put(out, "winner", static_cast<int32_t>(b.winner));
        put(out, "team", static_cast<int32_t>(b.team));
        put(out, "results", b.results);
        put(out, "sec", b.seconds);
        put(out, "best", b.best_squad);
        put(out, "awards", b.awards);
        (out += b.more) += '\n';
        out += b.lines;
        for (const Row& r : b.rows) {
            out += 'r';
            for (const int32_t n : { r.score, r.kills, r.deaths, int32_t{ r.team }, int32_t{ r.squad }, int32_t{ r.cls }, r.spy ? 1 : 0 }) {
                out += ' ';
                put(out, n);
            }
            out += ' ';
            if (r.you()) out += '*';
            else out += r.name;
            if (r.mind == TcPlayedBy::Human && !r.you()) out += " human";
            if (r.mind == TcPlayedBy::Ai) for (const std::string& word : { std::string("ai"), r.model.empty() ? std::string("?") : r.model, r.effort }) {
                out += ' ';
                for (const char c : word) out += static_cast<unsigned char>(c) <= ' ' ? '_' : c;
            }
            out += '\n';
        }
    }
    return out;
}

std::unordered_map<std::string, int32_t> TcPeople::Scores() const {
    std::unordered_map<std::string, int32_t> all;
    all.reserve(people_.size());
    for (const Person& p : people_) all.emplace(p.Key(), p.score);
    return all;
}

bool TcPeople::Add(const TcRoundReport& r, int64_t when) {
    const auto me = std::find_if(r.people.begin(), r.people.end(), [](const TcDeeds& d) { return d.you; });
    if (me == r.people.end()) return false;
    if (!r.over && me->seconds < kHardly && me->score == 0 && me->kills == 0 && me->deaths == 0) return false;
    ++revision_;
    Battle b;
    b.when = when;
    b.mod = r.mod;
    b.map = r.map;
    b.mode = r.mode;
    b.over = r.over;
    b.winner = r.winner;
    b.team = me->team;
    std::copy(std::begin(r.results), std::end(r.results), std::begin(b.results));
    b.seconds = std::max(0, r.seconds);
    b.best_squad = r.best_squad;
    b.awards = r.awards;
    b.rows.reserve(r.people.size());
    for (const TcDeeds& d : r.people) {
        if (d.you) {
            add(you_, d, r, me->team, when);
            b.place = static_cast<uint32_t>(b.rows.size()) + 1u;
        } else {
            const auto [it, met] = index_.emplace(d.Key(), static_cast<uint32_t>(people_.size()));
            if (met) people_.emplace_back().name = d.name;
            Person& p = people_[it->second];
            if (d.mind != TcPlayedBy::Bot) p.mind = d.mind;
            p.model = d.model;
            p.effort = d.effort;
            add(p, d, r, me->team, when);
        }
        b.rows.push_back({ d.you ? std::string() : d.name, std::max(0, d.score), std::max(0, d.kills), std::max(0, d.deaths), d.team, d.squad, static_cast<uint8_t>(d.cls & 3u), d.spy_s > 0, d.mind, d.model, d.effort });
    }
    add(tally_of(modes_, GameModeKey(r.mode)), *me, r);
    add(tally_of(maps_, r.map), *me, r);
    battles_.insert(battles_.begin(), std::move(b));
    if (battles_.size() > kBattles) battles_.resize(kBattles);
    return true;
}

void TcPeople::ForgetPlayer() {
    ++revision_;
    you_ = {};
    modes_.clear();
    maps_.clear();
    battles_.clear();
    for (Person& p : people_) p.with_you = p.by_you = p.of_you = p.tags_by_you = p.tags_of_you = 0;
}

const TcPeople::Person* TcPeople::Find(std::string_view key) const {
    const auto it = index_.find(std::string(key));
    if (it != index_.end()) return &people_[it->second];
    const auto ai = std::find_if(people_.begin(), people_.end(), [&](const Person& p) { return p.mind == TcPlayedBy::Ai && p.name == key; });
    return ai != people_.end() ? &*ai : nullptr;
}

} // namespace turncoat::sim

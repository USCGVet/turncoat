// AI players: the notebook of their side. "Qwen, remember: the side stairs are the best way to B" is written down, and they still know it in the next match
// on this map. The files are the table's business (ai/ai_notes.h); here is what gets into them, and what a note is about. Member functions of
// WarSimulation::Impl, included at the end of war_simulation.cpp. TC maps only.

namespace {

constexpr float kStandsAtIt = 12.0f;   // m: somebody who stands so close to some stairs means those,
constexpr float kPointsAtIt = 40.0f;   // or so close, if they say "these stairs";
constexpr float kByTheFlag = 90.0f;    // else the closest to the flag they speak of, if it is no farther away. "The fire at C" is one at C wherever they stand
constexpr size_t kNotesTold = 10u;     // the newest ones, for a head that picks answers,
constexpr size_t kNotesRoom = 900u;    // in so many letters
constexpr size_t kNotedWays = 3u;      // and so many of them become answers of their own

} // namespace

// The spot or place a note is about, by its name; empty: none in particular. `from`: where whoever has written it stood
std::string WarSimulation::Impl::tc_note_means(uint8_t team, const std::string& text, const Vec3* from) const {
    const std::string loud = capitals(text);
    const auto letter = [&](size_t k) { return k < loud.size() && std::isalnum(static_cast<unsigned char>(loud[k])) != 0; };
    const auto names = [&](const std::string& name) {
        for (size_t k = loud.find(name); k != std::string::npos; k = loud.find(name, k + 1u)) if ((k == 0u || !letter(k - 1u)) && !letter(k + name.size())) return true;
        return false;
    };
    for (const MapSpot& s : map_spots_.All()) if (names(s.name)) return s.name;
    for (const MapWords::Place& p : map_words_.Places()) if (p.code.size() >= 2u && names(p.code)) return p.code;

    const std::vector<const MapSpot*> meant = tc_spots_meant(team, text);
    const auto closest = [&](const Vec3& to, float most) {
        std::string best;
        for (const MapSpot* const s : meant) {
            for (const MapSpot::End* const e : { &s->stand, &s->up[0], &s->up[1] }) {
                const float d = e->Valid() ? flat_distance(e->at, to) + 2.0f * std::fabs(e->at.y - to.y) : 1e9f;
                if (d < most) { most = d; best = s->name; }
            }
        }
        return best;
    };
    const bool here = names("HERE") || names("THIS") || names("THESE");
    if (!meant.empty()) {
        std::string best = from != nullptr ? closest(*from, here ? kPointsAtIt : kStandsAtIt) : std::string{};
        const std::string flags = FlagsMeant(text);
        for (const MapWords::Flag& f : map_words_.Flags()) if (best.empty() && !f.base && f.code.size() == 1u && flags.find(f.code) != std::string::npos) best = closest(f.at, kByTheFlag);
        if (best.empty() && from != nullptr) best = closest(*from, kPointsAtIt);
        if (best.empty() && (meant.size() == 1u || PartMeant(text) != 0)) best = meant.front()->name; // "the elevator", "the train where we spawn"
        if (!best.empty()) return best;
    }
    if (here && from != nullptr) if (const uint32_t place = map_words_.At(nav_, *from); place != MapWords::kNowhere) return map_words_.Code(place);
    return {};
}

// "the stairs near flag B", for the answer in the chat; empty: nothing by that name here
std::string WarSimulation::Impl::tc_note_says(const std::string& means) const {
    static constexpr const char* kKinds[] = { "elevator", "escalator", "stairs", "door", "building", "", "fire" };
    uint32_t place = means.empty() ? MapWords::kNowhere : map_words_.Find(means);
    std::string what = place != MapWords::kNowhere ? (map_words_.Places()[place].kind.empty() ? "place" : map_words_.Places()[place].kind) + " at " + means : std::string{};
    for (const MapSpot& s : map_spots_.All()) {
        if (s.name != means) continue;
        what = s.is == MapSpot::Is::Wreck ? "burning " + s.what : kKinds[static_cast<size_t>(s.is)];
        place = map_words_.At(nav_, s.stand.at);
    }
    if (what.empty()) return what;
    if (place != MapWords::kNowhere) {
        const MapWords::Flag& f = map_words_.Flags()[map_words_.Places()[place].flag];
        what += f.base ? std::string(f.code.starts_with('R') ? " near the base of the RU" : " near the base of the US") : std::string(IsRushMode(match_config_.mode) ? " near station " : " near flag ") + f.code;
    }
    return "the " + what;
}

// Into the notebook of that side. The answer is what it is about
std::string WarSimulation::Impl::tc_writes_down(uint8_t team, const std::string& text, const std::string& by, uint32_t who) {
    if (!map_words_.Built()) tc_name_places();
    ThinkerNoteNews n;
    n.team = team;
    n.note.text = text;
    n.note.by = by;
    const bool there = who != kTcNobody && tc_somebody(who) && tc_is_up(who);
    const Vec3 at = there ? tc_feet_of(who) : Vec3{};
    if (there) if (const uint32_t place = map_words_.At(nav_, at); place != MapWords::kNowhere) n.note.at = map_words_.Code(place);
    n.note.means = tc_note_means(team, text, there ? &at : nullptr);
    const std::string means = n.note.means;
    lessons_[team == 2u ? 1u : 0u] = { who, n.note };
    note_news_.push_back(std::move(n));
    if (note_news_.size() > 32u) note_news_.erase(note_news_.begin()); // nobody comes for them
    return means;
}

// Somebody teaches the AI players of their side something, or takes back what they have just taught. True: whoever hears it has nothing else to do about it
bool WarSimulation::Impl::tc_person_teaches(uint32_t who, const std::string& said, Thinker& writes) {
    const uint8_t team = tc_team_of(who);
    auto& last = lessons_[team == 2u ? 1u : 0u];
    const Lesson lesson = LessonIn(said);
    std::string answer;
    if (!lesson.text.empty()) {
        const std::string about = tc_note_says(tc_writes_down(team, lesson.text, tc_name_of(who), who));
        answer = about.empty() ? "Noted." : "Noted: " + about;
    } else if (last.by == who && ForgetsThat(said)) {
        note_news_.push_back({ team, true, last.note });
        answer = "Forgotten.";
        last = {};
    } else {
        if (last.by == who) last = {}; // "forget that" is about something else from now on
        return false;
    }
    writes.chat_s = 0.0f;
    tc_thinker_chats(writes, { 0u, answer });
    return !lesson.to_do;
}

// What stands in it, for a head that only picks answers. Without who has written it: that stays on this computer
std::string WarSimulation::Impl::tc_notes_told(uint8_t team) const {
    const auto& notes = notes_[team == 2u ? 1u : 0u];
    if (notes == nullptr || notes->empty()) return {};
    size_t from = notes->size(), room = kNotesRoom;
    while (from > 0u && notes->size() - from < kNotesTold && (*notes)[from - 1u].text.size() + 4u <= room) room -= (*notes)[--from].text.size() + 4u;
    std::string r;
    for (size_t k = from; k < notes->size(); ++k) r += (r.empty() ? "" : ", ") + std::string("\"") + (*notes)[k].text + "\"";
    return r.empty() ? r : " In your notebook about this map: " + r + ".";
}

// What stands in the notebook and can be told as an order: the way to a flag, a place to be, or one for a claymore. The newest first, no two about the same
std::vector<WarSimulation::Impl::NotedWay> WarSimulation::Impl::tc_noted_ways(Thinker& t) {
    std::vector<NotedWay> all;
    const auto& notes = notes_[t.card.team == 2u ? 1u : 0u];
    if (notes == nullptr) return all;
    for (size_t k = notes->size(); k-- > 0u && all.size() < kNotedWays;) {
        const ThinkerNote& n = (*notes)[k];
        const std::string means = n.means.empty() ? tc_note_means(t.card.team, n.text, nullptr) : n.means; // written by hand, into the file
        if (means.empty()) continue;
        const ThinkerGoal g = tc_thinker_finds(t, means);
        if (!g.known || !tc_thinker_may(t, g.at)) continue;
        NotedWay w;
        w.at = means;
        w.thing = ThingMeant(n.text);
        if (w.thing != "CLAYMORE" && w.thing != "SENSOR" && w.thing != "BEACON") w.thing.clear();
        const auto spot = std::find_if(map_spots_.All().begin(), map_spots_.All().end(), [&](const MapSpot& s) { return s.name == means; });
        std::string floor;
        if (spot != map_spots_.All().end() && spot->is == MapSpot::Is::House && spot->floors.size() > 1u) { // from its windows one sees most
            w.at += "F" + std::to_string(spot->floors.size());
            floor = ", on the top floor";
        }
        if (w.thing.empty() && (spot == map_spots_.All().end() || spot->Climbs() || spot->is == MapSpot::Is::Door)) {
            const std::string flags = FlagsMeant(n.text);
            for (uint32_t f = 0u; f < map_words_.Flags().size() && w.flag == UINT32_MAX; ++f) {
                const MapWords::Flag& flag = map_words_.Flags()[f];
                if (!flag.base && flag.code.size() == 1u && flags.find(flag.code) != std::string::npos && tc_goal_at(map_words_.Find(flag.code)) >= 0) w.flag = f;
            }
        }
        const std::string about = tc_note_says(means);
        if (about.empty() || std::any_of(all.begin(), all.end(), [&](const NotedWay& o) { return o.at == w.at && o.flag == w.flag && o.thing == w.thing; })) continue;
        w.about = about + floor + ". Your notebook says: \"" + n.text + "\"";
        all.push_back(std::move(w));
    }
    return all;
}

// The order that puts that thing down there, if there is one in their kit; else nothing
std::string WarSimulation::Impl::tc_noted_thing(const Thinker& t, const NotedWay& w) const {
    if (t.who >= bots()) return {};
    const BotGear& gear = army_.gear[t.who];
    const uint8_t id = static_cast<uint8_t>(GadgetCalled(w.thing));
    const bool has = (gear.gadget1 == id && tc_[t.who].gadget_left[0] > 0u) || (gear.gadget2 == id && tc_[t.who].gadget_left[1] > 0u);
    const bool gun = tc_thinker_has_gun(t.who);
    return !has || (!gun && w.thing != "CLAYMORE") ? std::string{} : (gun ? "use " + w.thing + " " : std::string("mine ")) + w.at;
}

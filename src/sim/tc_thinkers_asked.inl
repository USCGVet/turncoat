// What somebody writes to AI players who only pick one of several answers (tc_thinkers_choices.inl): which of them it is for, and what they could do about it.
// Whatever is about one thing only, the lights, ammunition, another kit, becomes a question about nothing but that: with two dozen answers about flags,
// stairs and smoke beside it, a small head loses its way. Member functions of WarSimulation::Impl, included at the end of war_simulation.cpp.

namespace {

constexpr float kSaidBefore = 75.0f; // s: "do it now" is about what they have written since then
constexpr float kBackSoon = 60.0f;   // m: as far away counts somebody who lies there or has to come back first, and who is still busy with the last thing they were asked for
constexpr float kAtTheFlag = 30.0f;  // m
constexpr float kNotFarOff = 100.0f; // m: so close an errand is finished before they go to a flag. From farther away it is too late for a box anyway
constexpr size_t kTwoOfThem = 2u;    // go to a switch box, or to somebody who lies there: one of them gets through

KitId kit_with(std::string_view thing) {
    return thing == "MEDKIT" ? KitId::Medic : (thing == "SENSOR" || thing == "BEACON" ? KitId::Sniper : (thing == "TORCH" || thing == "ROCKET" ? KitId::AntiTank : (thing == "SMOKE" ? KitId::Assault : KitId::Support)));
}

} // namespace

// Which hall somebody means who writes about the lights: the one they name, that of the flag they name, the one they are in, or the one with the closest
// switch box. dark: one where the lights are out, for "turn them back on". skip: not the closest one, but the next, and so on ("all the lights"). -1: none
int32_t WarSimulation::Impl::tc_hall_meant(const std::string& said, const Vec3& from, uint8_t team, bool dark, uint32_t skip) const {
    const std::string loud = capitals(said);
    for (size_t s = 0u; s < power_.size(); ++s) {
        const std::string hall = level_power_.sections[s].name.substr(0u, level_power_.sections[s].name.find(' '));
        if (!hall.empty() && loud.find(hall) != std::string::npos) return static_cast<int32_t>(s);
    }
    Vec3 at = from;
    const std::string flags = FlagsMeant(said);
    for (const MapWords::Flag& f : map_words_.Flags()) if (!flags.empty() && !f.base && f.code == flags.substr(0u, 1u)) at = f.at;
    const TcArea* const ground = tc_ground(team);
    const int32_t in = level_power_.At(at + Vec3{ 0.0f, 1.0f, 0.0f });
    std::vector<std::pair<float, int32_t>> halls;
    for (size_t s = 0u; s < power_.size(); ++s) {
        float m = 1e9f;
        for (const PowerBox& b : level_power_.boxes) {
            if (b.section == s && (ground == nullptr || ground->Empty() || ground->Contains(b.front))) m = std::min(m, flat_distance(b.front, at) + 3.0f * std::fabs(b.front.y - at.y));
        }
        if (m > 1e8f || (dark && !power_[s].off)) continue;
        halls.push_back({ static_cast<int32_t>(s) == in ? -1.0f : m, static_cast<int32_t>(s) });
    }
    std::sort(halls.begin(), halls.end());
    return halls.empty() ? -1 : halls[skip % halls.size()].second;
}

// "Do it now", "again", "hurry up": that is about what they have asked for just before
std::string WarSimulation::Impl::tc_what_they_mean(uint32_t who, const std::string& said) {
    Said& last = said_[who];
    const float now = match_.time_s;
    const bool goes_on = GoesOn(said) && !last.text.empty() && now >= last.when && now - last.when < kSaidBefore;
    if (!goes_on && said.find(' ') != std::string::npos) last.text = said; // "lol" is not worth it
    if (goes_on || last.text == said) last.when = now;
    return goes_on ? last.text + " ... " + said : said;
}

// One thing to be done, and nobody called by name: then it is not for all of them. Whoever can do it best gets asked, the others go on with what they are at.
// `named`: somebody was called. If they have no medkit, but another one does, that one hears of it as well
void WarSimulation::Impl::tc_who_does_it(uint32_t by, const std::string& said, bool named, std::vector<Thinker*>& asks) {
    if (asks.empty() || SpecsMeant(said) || KitWanted(said)) return; // that is for all of them
    const Vec3 them = tc_feet_of(by);
    const auto errand = [](const Thinker* t) {
        if (!t->told || t->at >= t->wishes.size()) return false;
        const WishDo does = t->wishes[t->at].does;
        return does == WishDo::Lights || does == WishDo::Use || does == WishDo::Revive || does == WishDo::Throw || does == WishDo::Ride;
    };
    const auto away = [&](const Thinker* t, const Vec3& to) { return t->who < bots() ? flat_distance(tc_feet_of(t->who), to) + 3.0f * std::fabs(tc_feet_of(t->who).y - to.y) + (tc_is_up(t->who) ? 0.0f : kBackSoon) + (errand(t) ? kBackSoon : 0.0f) : 1e6f; };
    const auto closest = [&](const Vec3& to, size_t n) {
        std::stable_sort(asks.begin(), asks.end(), [&](const Thinker* a, const Thinker* b) { return away(a, to) < away(b, to); });
        if (asks.size() > n) asks.resize(n);
    };
    const std::string thing = ThingMeant(said).empty() && SmokeAsked(said) ? "SMOKE" : ThingMeant(said);
    const KitGadgetId id = GadgetCalled(thing);
    const auto has = [&](const Thinker* t) { return t->who < bots() && tc_thinker_has_gun(t->who) && in_kit(army_.gear[t->who], id); };
    if (named) {
        if (LightsMeant(said) || (thing != "SMOKE" && !ThingAsked(said)) || std::any_of(asks.begin(), asks.end(), has)) return;
        std::vector<Thinker*> others;
        for (Thinker& t : thinkers_) if (t.picks && has(&t) && tc_same_squad(t.who, by)) others.push_back(&t);
        std::stable_sort(others.begin(), others.end(), [&](const Thinker* a, const Thinker* b) { return away(a, them) < away(b, them); });
        if (!others.empty()) asks.push_back(others.front());
        return;
    }
    if (LightsMeant(said)) {
        const int32_t hall = tc_hall_meant(said, them, tc_team_of(by), false, 0u);
        if (hall < 0 || OnlyTalks(said)) return closest(them, 1u); // one of them says that there is nothing like that here
        Vec3 box = them;
        float least = 1e9f;
        for (const PowerBox& b : level_power_.boxes) if (b.section == static_cast<uint32_t>(hall) && flat_distance(b.front, them) < least) { least = flat_distance(b.front, them); box = b.front; }
        return closest(box, AllMeant(said) ? asks.size() : kTwoOfThem);
    }
    if (HelpMeant(said)) { // those with paddles, if there are any
        const auto paddles = [&](const Thinker* t) { return t->who < bots() && tc_thinker_has_gun(t->who) && in_kit(army_.gear[t->who], KitGadgetId::Defibrillator); };
        if (std::any_of(asks.begin(), asks.end(), paddles)) std::erase_if(asks, [&](const Thinker* t) { return !paddles(t); });
        return closest(them, HelpAsked(said) && tc_can_be_revived(by) ? kTwoOfThem : 1u);
    }
    if (id == KitGadgetId::None) return;
    if (std::any_of(asks.begin(), asks.end(), has)) {
        std::erase_if(asks, [&](const Thinker* t) { return !has(t); });
        return closest(them, 1u);
    }
    // Nobody has one. The first bot who does and sees them brings it, and one of the AI players has some the next time: the one who has promised it already,
    // or else one whom nobody has asked for the kit they have
    if (id == KitGadgetId::MedkitBag || id == KitGadgetId::AmmoBox) tc_ask_for(by, id);
    closest(them, asks.size());
    const auto rather = [&](const Thinker* t) { return t->kit == static_cast<uint8_t>(kit_with(thing)) ? 0 : (t->kit_asked ? 2 : 1); };
    std::stable_sort(asks.begin(), asks.end(), [&](const Thinker* a, const Thinker* b) { return rather(a) < rather(b); });
    asks.resize(1u);
}

// Somebody has written something that is meant for them. What are they to do? Each answer comes with a few words for the chat
ThinkerQuestion WarSimulation::Impl::tc_thinker_asked(Thinker& t, std::string& state) {
    constexpr size_t kKinds = 5u, kMost = 26u; // one letter each (decider.py)
    const uint32_t i = t.who, by = t.asked.by;
    const bool gun = tc_thinker_has_gun(i), with = by != kTcNobody && tc_somebody(by) && tc_is_up(by);
    const float now = match_.time_s;
    const bool known = by != kTcNobody && tc_somebody(by); // whoever has written may lie there, or wait until they are back
    const Vec3 around = known ? tc_feet_of(by) : tc_feet_of(i);
    static constexpr const char* kIs[] = { ", the medic of the squad", ", the gunner", "", ", the sniper", "" }; // in TC it is the assault kit that revives and heals
    const size_t has = std::min<size_t>(army_.kit_id[i], std::size(kThinkerKits) - 1u);
    ThinkerQuestion q;
    q.name = "chat";
    q.asks = "You are " + t.card.tag + (t.asked.as.empty() ? "" : ", called " + t.asked.as) + ", " +
        (gun ? "a soldier with the kit " + std::string(kThinkerKits[has]) + kIs[has] + " (" + tc_thinker_carries(i) + ")" : std::string("a spy with nothing but a knife")) + " in a gunfight between two armies. " +
        (t.asked.command ? "The commander of your side has just given your squad an order: \"" : (by != kTcNobody && tc_led_by(tc_squad_of(i)) == by ? "The leader of your squad" : "A comrade") + std::string(" has just written to you in the chat: \"")) + t.asked.text + "\". What do they want you to do?";
    const auto put = [&](const std::string& says, const std::string& order, std::string about) {
        q.options.push_back({ (says.empty() ? std::string{} : "say squad \"" + says + "\"" + (order.empty() ? "" : "; ")) + order, std::move(about) });
    };
    // An errand is no reason to forget what somebody has asked of them before: afterwards they go on following, or holding that flag. And the box or the lights
    // they have promised a moment ago they still see to, whatever comes next
    const Vec3 feet = i < bots() ? tc_feet_of(i) : around;
    const auto box = [&](int32_t s) { // of that hall, the closest one to them
        Vec3 best = around;
        float least = 1e9f;
        for (const PowerBox& b : level_power_.boxes) if (static_cast<int32_t>(b.section) == s && flat_distance(b.front, feet) < least) { least = flat_distance(b.front, feet); best = b.front; }
        return best;
    };
    struct Errand { std::string text; WishDo does; std::string what; Vec3 at; };
    std::vector<Errand> errands;
    std::string after;
    for (size_t k = t.at; t.told && k < t.wishes.size(); ++k) {
        const Wish& w = t.wishes[k];
        if (w.when == 2u || (w.at == "CALLER" && t.caller != by)) continue; // that one was for somebody else
        if (w.does == WishDo::Follow || w.does == WishDo::Stay || w.does == WishDo::Hold) {
            if (after.empty()) after = "; then " + WishText(w);
        } else if (w.does == WishDo::Lights) {
            const int32_t hall = tc_thinker_hall(t, w.at);
            errands.push_back({ WishText(w), w.does, "", hall >= 0 ? box(hall) : around });
        } else if ((w.does == WishDo::Revive || (w.does == WishDo::Use && (w.what == "MEDKIT" || w.what == "AMMO"))) && !(k == t.at && t.laying)) {
            const ThinkerGoal g = w.at == "CALLER" ? ThinkerGoal{} : tc_thinker_finds(t, w.at);
            errands.push_back({ WishText(w), w.does, w.what, g.known ? g.at : around });
        }
    }
    // Both, then: whatever is closer first. The same thing asked for once more is one errand, and lights off and on again are not two of them
    const auto along = [&](const std::string& order, WishDo does, const std::string& what, const Vec3& there) {
        std::string first, then;
        for (const Errand& e : errands) {
            if (e.does == does && (does != WishDo::Use || e.what == what)) continue;
            if (e.does == WishDo::Revive || (does != WishDo::Revive && flat_distance(e.at, feet) <= flat_distance(there, feet))) first += e.text + "; then ";
            else then += "; then " + e.text;
        }
        return first + order + then;
    };
    const auto first_that = [&](const std::string& order) { // on the way to a flag only what is not far off
        std::string first;
        for (const Errand& e : errands) if ((with || e.does != WishDo::Use) && flat_distance(e.at, feet) < kNotFarOff) first += e.text + "; then ";
        return first + order;
    };
    // It was said plainly and there is one thing to do about it: then nobody has to choose, only to find the words for the chat
    const std::string& said = t.asked.text;
    bool noted = false;
    const auto ends = [&](bool plain = false) {
        const bool sure = plain && q.options.size() <= 1u;
        if (!sure || q.options.empty()) put("", "carry on", "Nothing: they are only talking, joking or asking you something, or it is not meant for you");
        if (!sure) put("Can't do that", "", "Something that is none of these");
        state = "You are down at the moment and will do it as soon as you are back.";
        if (t.up) {
            const uint32_t here = map_words_.At(nav_, tc_feet_of(i));
            state = "You are on your feet" + (with ? ", " + whole(flat_distance(around, tc_feet_of(i))) + " m from them" : std::string{});
            if (here < map_words_.Places().size()) state += ", near " + tc_thinker_flag(t, map_words_.Places()[here].flag);
            state += t.at < t.wishes.size() ? ". Right now you are busy with this: " + WishText(t.wishes[t.at]) + "." : std::string(". Right now you have nothing special to do.");
        }
        if (noted) state += tc_notes_told(t.card.team);
        return q;
    };
    const BotGear& gear = army_.gear[i];
    const auto kits = [&] {
        for (size_t k = 0u; k < std::size(kThinkerKits); ++k) {
            static constexpr const char* kSays[] = { "Assault next time", "Going gunner next time", "Engineer next time", "Going sniper next time", "Going medic next time" };
            static constexpr const char* kAbout[] = { "assault, with a rifle and smoke", "support, gunner or machine gunner, with ammunition for others", "engineer, with rockets against vehicles and a torch to repair them", "recon, sniper or scout, with a motion sensor and a radio beacon", "medic, with medkits and paddles" };
            if (k == has && t.kit == has) put("That is my kit already", "", std::string("They want you to be ") + kAbout[k] + ", and that is what you are already");
            else if (k == static_cast<size_t>(KitId::Medic) && in_kit(gear, KitGadgetId::Defibrillator)) put("Medic already, with medkits next time", "kit medic", "Be their medic: you are one already, with paddles, and come back with medkits as well, in place of the smoke");
            else put(kSays[k], std::string("kit ") + kThinkerKits[k], std::string("Change your kit or class: come back as ") + kAbout[k]);
        }
    };
    const auto lights = [&](LightsWish wish) { // the game knows which hall they mean. Asked about all four of them at once, small heads threw smoke instead
        if (power_.empty()) {
            put("No switch boxes here, sorry", "", "They want the lights or the power off, or back on. That cannot be done here, there are no switch boxes to do it with");
            return;
        }
        const auto in = [&](int32_t s) {
            const PowerSection& hall = level_power_.sections[static_cast<size_t>(s)];
            return "in the " + in_small(hall.name) + (level_power_.At(around + Vec3{ 0.0f, 1.0f, 0.0f }) == s ? ", where they are right now" : "");
        };
        const int32_t out = tc_hall_meant(said, around, t.card.team, false, 0u), on = tc_hall_meant(said, around, t.card.team, true, 0u);
        if (wish == LightsWish::Other) wish = out >= 0 && power_[static_cast<size_t>(out)].off ? LightsWish::On : LightsWish::Off;
        std::vector<int32_t> halls; // to be dark: the one they mean, or all of them, and then each of the AI players begins with another one
        const bool all = AllMeant(said) && out != tc_hall_meant(said, around, t.card.team, false, 1u);
        for (uint32_t k = 0u; k < (all ? power_.size() : 1u); ++k) {
            const int32_t s = tc_hall_meant(said, around, t.card.team, false, all ? k + t.id : 0u);
            if (s >= 0 && !power_[static_cast<size_t>(s)].off && std::find(halls.begin(), halls.end(), s) == halls.end()) halls.push_back(s);
        }
        std::string order;
        for (const int32_t s : halls) order += (order.empty() ? "lights off " : "; then lights off ") + level_power_.sections[static_cast<size_t>(s)].name;
        if (!halls.empty()) order = along(order, WishDo::Lights, "", box(halls[0])) + after;
        if (wish == LightsWish::On) halls.clear();
        else if (halls.size() > 1u) put("Lights out, one hall after the other", order, "Turn all the lights off, cut the power everywhere, make it dark: you go from one switch box to the next");
        else if (!halls.empty()) put("Lights out in the " + in_small(level_power_.sections[static_cast<size_t>(halls[0])].name) + ", coming up", order, "Turn the lights off, cut the power, make it dark: you go to the switch box and do that " + in(halls[0]));
        else if (out >= 0) put("It's dark in there already", "", "They want the lights off " + in(out) + ". They are off there already");
        else put("Can't get at a switch box from here", "", "They want the lights off, but there is no switch box that you can get to");
        if (wish == LightsWish::Off) return;
        if (on >= 0 && power_[static_cast<size_t>(on)].off) {
            put("Getting the lights back on in the " + in_small(level_power_.sections[static_cast<size_t>(on)].name), along("lights on " + level_power_.sections[static_cast<size_t>(on)].name, WishDo::Lights, "", box(on)) + after, "Turn the lights back on, give the power back: you go to the switch box and do that " + in(on) + ". It is dark there now");
        } else if (wish == LightsWish::On) {
            put("The lights are on already", "", "They want the lights back on, but there they are on");
        }
    };
    // It is about one thing only: then they get to read nothing else. That is less to think about, and small heads do not end up somewhere on the map
    const std::string thing = ThingMeant(said).empty() && SmokeAsked(said) ? "SMOKE" : ThingMeant(said);
    if (gun && SpecsMeant(said)) {
        const uint32_t others = tc_squad_specs(i, true), has_now = gear.specialization & 7u;
        t.spec_offer = tc_thinker_spec(t, has_now); // so that they can say which one, and nobody else is promised the same
        const std::string free = kTcSpecializations[t.spec_offer].name;
        put(free + " next time, nobody else has that", "spec other", "Change your specialization, perk or specialty to a different one, that nobody else in the squad is using. That would be " + free);
        for (uint32_t s = 1u; s < std::size(kThinkerSpecs); ++s) {
            const std::string name = kTcSpecializations[s].name;
            const bool own = has_now == s, taken = (others >> s & 1u) != 0u;
            put(own ? "I have that one already" : name + " specialization next time", std::string("spec ") + kThinkerSpecs[s], "Take the specialization " + name + ": " + kTcSpecializations[s].text +
                (own ? ". You have it now" : (taken ? ". Somebody else in the squad has it already" : "")));
        }
        const int one = SpecAsked(said);
        if (one >= 0 && static_cast<size_t>(one) < q.options.size()) q.options = { q.options[static_cast<size_t>(one)] };
        return ends(one >= 0);
    }
    if (gun && KitWanted(said)) {
        kits();
        const int one = KitAsked(said);
        if (one >= 0 && static_cast<size_t>(one) < q.options.size()) q.options = { q.options[static_cast<size_t>(one)] };
        return ends(one >= 0);
    }
    if ((LightsMeant(said) || !thing.empty()) && OnlyTalks(said)) return ends(true); // "thanks for the ammo": something to say about it, but nothing to do
    if (LightsMeant(said)) {
        const LightsWish wish = LightsAsked(said);
        lights(wish);
        const std::string there = FlagsAt(said); // "the lights at B" says which ones
        for (const MapWords::Flag& f : map_words_.Flags()) { // "cut the lights and take B"
            if (f.base || !gun || FlagsMeant(said).find(f.code) == std::string::npos || there.find(f.code) != std::string::npos || q.options[0].order.find("lights ") == std::string::npos) continue;
            const std::string& full = q.options[0].order;
            const size_t from = full.find("\"; ") + 3u; // behind what they say
            const std::string first = full.substr(from, full.size() - after.size() - from);
            put("Lights first, then " + f.code, first + "; then take " + f.code + "; then hold " + f.code + " 120s", "Both, one after the other: first the lights, and when that is done go to flag " + f.code + ", take it and hold it");
            if (wish == LightsWish::Unclear) continue;
            q.options.erase(q.options.begin());
            break;
        }
        return ends(wish != LightsWish::Unclear);
    }
    const bool lies = known && tc_can_be_revived(by), paddles = gun && in_kit(gear, KitGadgetId::Defibrillator);
    if (lies && (HelpMeant(said) || thing == "MEDKIT")) {
        if (paddles) put("Coming to get you up", along("revive CALLER", WishDo::Revive, "", around) + after, "They lie on the ground and want to be brought back to life: go to them and do that with your paddles");
        else put("No paddles with me, sorry", "", "They lie on the ground and want to be brought back to life. You have nothing with you that could do that");
        return ends(HelpAsked(said) || ThingAsked(said));
    }
    if (known && HelpAsked(said)) {
        if (with) put("You are up, aren't you?", "", "They want to be brought back to life, but they are on their feet");
        else put("Too late, see you when you are back", "", "They want to be brought back to life, but it is too late for that");
        return ends(true);
    }
    // A bag for them, from somebody who has it: how it gets there is the body's business. Whoever is dead gets it as soon as they are back
    if (gun && (thing == "MEDKIT" || thing == "AMMO") && in_kit(gear, GadgetCalled(thing)) && known) {
        const std::string what = thing == "MEDKIT" ? "medkit" : "ammo", says = thing == "MEDKIT" ? "Medkit" : "Ammo";
        const std::string does = thing == "MEDKIT" ? "a medkit, heal them" : "ammunition, an ammo box";
        const bool plain = ThingAsked(said) && SpotsMeant(said) == 0u;
        const auto& flags = map_words_.Flags(); // "ammo at B please": there, unless that is where they are
        const auto f = std::find_if(flags.begin(), flags.end(), [&](const MapWords::Flag& x) { return !x.base && FlagsMeant(said).find(x.code) != std::string::npos && flat_distance(x.at, around) > kAtTheFlag; });
        if (!plain || f == flags.end()) put(says + " coming", along("use " + what + " CALLER", WishDo::Use, thing, around) + after, "Bring them " + does + ": you go to where they are and throw it down in front of them");
        if (f != flags.end()) put(says + " for " + f->code, along("use " + what + " " + f->code, WishDo::Use, thing, f->at) + after, "Bring " + does + ", to flag " + f->code + " and throw it down there, for everybody");
        return ends(plain);
    }
    if (gun && thing == "SMOKE" && in_kit(gear, KitGadgetId::M320Smoke) && !tc_has_smoke(i)) {
        put("Out of smoke, sorry", "", "They want smoke somewhere, but you have none left");
        return ends(true);
    }
    const bool for_wheels = thing == "TORCH" || thing == "ROCKET"; // of no use where nobody drives
    const bool lacks = gun && !thing.empty() && !in_kit(gear, GadgetCalled(thing)) && !(for_wheels && wheels_.empty());
    if (lacks) { // ammunition, from somebody who has none: then at least the next time
        const std::string what = in_small(thing), kit = kThinkerKits[static_cast<size_t>(kit_with(thing))];
        const bool smoke = thing == "SMOKE", only = smoke || (FlagsMeant(said).empty() && SpotsMeant(said) == 0u), plain = smoke || (only && ThingAsked(said)); // smoke always goes somewhere
        const auto other = std::find_if(thinkers_.begin(), thinkers_.end(), [&](const Thinker& o) {
            return o.who < bots() && o.who != i && tc_same_squad(o.who, i) && tc_thinker_has_gun(o.who) && in_kit(army_.gear[o.who], GadgetCalled(thing));
        });
        const bool somebody = other != thinkers_.end();
        if (!plain || !somebody) put("None with me, but I bring some next time", "kit " + kit, "They ask for " + what + ". You have none with you now. You change to the kit " + kit + " and bring it after your next respawn");
        if (only) {
            if (somebody) put("None with me, " + TcAiTag(other->card.tag, other->card.model) + " has some", "", "They ask for " + what + ". You have none with you, but somebody else in the squad has some: tell them who");
            else if (!plain) put("I have none with me, sorry", "", "They ask for " + what + ", but you would rather keep the kit you have");
            return ends(plain);
        }
    }
    const auto flag_there = [&](uint32_t f) {
        const MapWords::Flag& flag = map_words_.Flags()[f];
        const int16_t goal = flag.base ? int16_t{ -1 } : tc_goal_at(map_words_.Find(flag.code));
        if (goal < 0) return false;
        const std::string name = tc_thinker_flag(t, f, true);
        if (!gun) put("On my way to " + flag.code, "go " + flag.code, "Go to " + name);
        else if (tc_goal_state(goal, t.card.team) == GoalState::Ours) put("Holding " + flag.code, first_that("hold " + flag.code + " 180s"), "Go to " + name + ", hold it, defend it, guard it");
        else put("On my way to " + flag.code, first_that("take " + flag.code + "; then hold " + flag.code + " 120s"), "Go to " + name + ", attack it, take it and hold it");
        return true;
    };
    const auto comes = [&] { put("Right behind you", first_that("follow CALLER"), "Come to them, follow them, stay with them, cover them"); };
    const auto stays = [&] { put("Staying here", "stay 120s", "Stay where you are right now and wait there"); };
    const std::vector<NotedWay> ways = tc_noted_ways(t);
    const auto as_taught = [&](const NotedWay& w) { // to a flag by the way somebody has told them about
        const std::string& code = map_words_.Flags()[w.flag].code;
        const bool ours = tc_goal_state(tc_goal_at(map_words_.Find(code)), t.card.team) == GoalState::Ours;
        put("On my way to " + code + ", just like you said", first_that((gun && !ours ? "take " : "go ") + code + " by " + w.at + (gun ? "; then hold " + code + " 120s" : "")),
            "Go to " + tc_thinker_flag(t, w.flag, true) + " by " + w.about);
    };
    // "Take B", "follow me", "wait here". If they have been taught a way to B, that is the one, unless they are there already
    const PlainOrder plainly = OrderAsked(said);
    if (plainly == PlainOrder::Come && known) { comes(); return ends(true); }
    if (plainly == PlainOrder::Stay) { stays(); return ends(true); }
    if (plainly == PlainOrder::Flag) {
        const std::string code = FlagsMeant(said);
        for (uint32_t f = 0u; f < map_words_.Flags().size(); ++f) {
            if (map_words_.Flags()[f].code != code) continue;
            for (const NotedWay& w : ways) if (w.flag == f && w.thing.empty() && flat_distance(map_words_.Flags()[f].at, feet) > kAtTheFlag) as_taught(w);
            noted = q.options.size() > 1u;
            if (!q.options.empty() || flag_there(f)) return ends(true);
        }
    }
    for (uint32_t f = 0u; f < map_words_.Flags().size(); ++f) flag_there(f);
    // The way they have been taught, if that is what it is about. A notebook that is open all the time makes small heads do what stands in it, whatever they are asked
    const bool taught = AsTaught(t.asked.text);
    noted = taught;
    for (const NotedWay& w : ways) {
        const auto spot = std::find_if(map_spots_.All().begin(), map_spots_.All().end(), [&](const MapSpot& s) { return w.at.starts_with(s.name); });
        const bool about = (w.flag != UINT32_MAX && FlagsMeant(t.asked.text).find(map_words_.Flags()[w.flag].code) != std::string::npos) || (!w.thing.empty() && ThingMeant(t.asked.text) == w.thing) ||
            (spot != map_spots_.All().end() && (SpotsMeant(t.asked.text) >> static_cast<uint32_t>(spot->is) & 1u) != 0u);
        if (!taught && !about) continue;
        noted = true;
        if (!w.thing.empty()) {
            if (const std::string puts = tc_noted_thing(t, w); !puts.empty()) put("On it, just like you said", puts, "Put down a " + in_small(w.thing) + " at " + w.about);
        } else if (w.flag == UINT32_MAX) {
            put("On my way, just like you said", "go " + w.at + "; then stay 120s", "Go to " + w.about);
        } else {
            as_taught(w);
        }
    }
    if (known) comes();
    stays();
    if (gun) {
        put("Going in", "fight", "Fight, push or attack the enemies around here");
        if (in_kit(gear, KitGadgetId::Defibrillator)) put("Coming to help", "revive any", "Help somebody who is down back on their feet");
        if (known && in_kit(gear, KitGadgetId::MedkitBag)) put("Medkit coming", "use medkit CALLER", "Bring them a medkit, heal them");
        if (known && in_kit(gear, KitGadgetId::AmmoBox)) put("Ammo coming", "use ammo CALLER", "Bring them ammunition");
        for (size_t k = 0u; k < 2u; ++k) {
            const KitGadgetId g = static_cast<KitGadgetId>(k == 0u ? gear.gadget1 : gear.gadget2);
            if (tc_[i].gadget_left[k] == 0u) continue;
            if (g == KitGadgetId::TugsSensor) put("Sensor going down", "use sensor", "Put down a motion sensor");
            if (g == KitGadgetId::RadioBeacon) put("Beacon going down", "use beacon", "Put down the radio beacon, so that the squad can spawn there");
            if (g == KitGadgetId::Claymore) put("Claymore going down", "use claymore", "Lay a claymore, a mine");
        }
        if (!wheels_.empty() && in_kit(gear, KitGadgetId::RepairTorch)) put("Coming to fix it", with ? "use torch CALLER" : "use torch", "Repair their tank or other vehicle, or the closest one that needs it");
        if (!wheels_.empty() && in_kit(gear, KitGadgetId::AtLauncher)) put("Rocket on its way", "use rocket", "Take out an enemy tank or other vehicle, fire rockets at it");
        if (KitsMeant(t.asked.text)) kits();
        if (army_.grenades_left[i] > 0u && std::any_of(t.seen.begin(), t.seen.end(), [&](const ThinkerSight& k) { return k.foe && now - k.when < 10.0f; })) put("Grenade out", "throw frag", "Throw a hand grenade at the enemies");
    } else {
        put("Keeping low", "hide", "Hide, get out of sight");
    }
    if (!power_.empty()) lights(LightsWish::Unclear);
    // What is around them, by what it is: no two of a kind
    std::vector<std::pair<float, uint32_t>> places;
    for (uint32_t p = 0u; p < map_words_.Places().size(); ++p) {
        const MapWords::Place& x = map_words_.Places()[p];
        if (x.kind.empty() || x.code == map_words_.Flags()[x.flag].code || !tc_thinker_may(t, x.at)) continue;
        places.push_back({ flat_distance(x.at, around) + 2.0f * std::fabs(x.at.y - around.y), p });
    }
    std::sort(places.begin(), places.end());
    std::vector<std::string> kinds;
    for (const auto& [m, p] : places) {
        const MapWords::Place& x = map_words_.Places()[p];
        if (kinds.size() >= kKinds || m > 70.0f || q.options.size() + 5u > kMost) break;
        if (std::find(kinds.begin(), kinds.end(), x.kind) != kinds.end()) continue;
        kinds.push_back(x.kind);
        const std::string where = "the " + x.kind + " near " + tc_thinker_flag(t, x.flag) + ", " + whole(m) + " m from them";
        put("On my way to the " + x.kind, "go " + x.code, "Go to " + where);
        if (gun && tc_has_smoke(i)) put("Smoke on the " + x.kind, "throw smoke at " + x.code, "Throw smoke at " + where);
    }
    if (!map_spots_.All().empty()) put("", "landmarks", "They name a certain spot: an elevator, an escalator, stairs, a door, a building, a wrecked or burning train, a fire. Go there, meet them there or go that way");
    return ends();
}

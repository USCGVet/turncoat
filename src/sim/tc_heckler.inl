// The server has something to say whenever somebody gets the knife, and everybody can read it. As on the old servers: the
// victim is meant to blush.

namespace {

// %V the victim, %K whoever had the knife, %N how often
constexpr const char* kHeckles[] = {
    "%V brought a rifle to a knife fight. %K now owns their dog tags.",
    "%V had 30 rounds. %K had one knife. Math is hard.",
    "BREAKING: %V forgot that people can walk up behind them. %K did not.",
    "%K just gave %V a free haircut. Down to the shoulders.",
    "%V, your dog tags are for sale at %K's shop. Slightly used.",
    "If you hear footsteps, %V, that's %K. Oh. Too late.",
    "%V has a new hole in the uniform. Compliments of %K.",
    "%K took %V's dog tags. And their lunch money. And their dignity.",
    "The minimap is free, %V. So were your dog tags, says %K.",
    "%V got knifed by %K. Please form an orderly queue to laugh.",
    "Tech support: %V, have you tried turning around? %K says hi.",
    "%K to %V: \"Hold still, this will only take a second.\"",
    "%V was camping. %K was hiking. Guess who won.",
    "Achievement unlocked, %V: donated dog tags to %K.",
    "%V, that tickle in your back was %K.",
    "%K just collected %V like a trading card.",
    "Somebody tell %V that the back is also a side. %K already did.",
    "%V saw nothing, heard nothing, and is now nothing. Thanks, %K.",
    "Dear diary, today %K knifed me and everybody saw it. Yours, %V.",
    "%K performed surgery on %V. The patient did not make it.",
    "Lost: one set of dog tags. Owner: %V. Finder: %K. Reward: shame.",
    "%V's situational awareness: 404 not found. %K: found.",
    "Roses are red, violets are blue, %K had a knife and %V had no clue.",
    "%V got shanked. Replay at eleven, commentary by %K.",
    "Press F for %V. Actually, %K already pressed F.",
    "%V, please collect your pride at the front desk. %K dropped it there.",
    "Rumour has it %V was checking the phone. %K was checking the pulse.",
    "%V 0, kitchen utensils 1. Served by %K.",
    "%K made %V disappear. The dog tags stay in the act.",
    "Insurance does not cover this, %V. Signed, %K.",
    "%V just became the star of %K's highlight reel.",
    "Not the bullet, not the grenade. The knife, %V. The KNIFE. Ask %K.",
    "%V's last words: \"I think we're cl...\" %K disagreed.",
    "%K knifed %V. We would show it again, but %V has suffered enough.",
    "Everybody look at %V! Well, everybody but %V did look. Especially %K.",
    "%V missed the last train. %K did not miss.",
    "Mind the gap, %V. The one in your back is from %K.",
};
constexpr const char* kHecklesSpy[] = {
    "%V trusted that friendly face. It was %K, the spy.",
    "Awkward: %V's new best friend was %K, the spy.",
    "%K borrowed a uniform, a name and %V's dog tags. Two of them will be returned.",
    "%V said hi to a comrade. The comrade was %K. The comrade had a knife.",
    "Next time look at the hands, %V. %K had a knife in them.",
};
constexpr const char* kHecklesCaught[] = { // a spy
    "%K asked for %V's papers. With a knife.",
    "%V's cover story had a hole in it. Now there are two. Signed, %K.",
    "Right uniform, right name, wrong neighbour: %V, meet %K.",
    "%V blended in perfectly. %K stabs perfectly.",
};
constexpr const char* kHecklesSpies[] = { // one spy the other
    "SPY VERSUS SPY! Nobody knew that %V was here. Nobody knew that %K was, either.",
    "Two spies walk into a metro station. %K walks out, with %V's dog tags.",
    "%V: professional liar. %K: better professional liar.",
    "SPY VERSUS SPY! %K to %V: \"Nice uniform. I nearly fell for it.\"",
};
constexpr const char* kHecklesAgain[] = {
    "%V has been knifed %N times now. Somebody buy them a mirror.",
    "That makes %N, %V. %K says thanks for the subscription.",
    "Knife magnet of the match: %V, %N times. Latest fan: %K.",
    "%V: knifed %N times and still not looking back. %K admires that.",
};
constexpr const char* kHecklesSeries[] = {
    "%K has collected %N sets of dog tags. Today's special guest: %V.",
    "%N knife kills for %K. %V is only the latest. Check your backs!",
    "%K: %N knifings and counting. %V helped with the counting, briefly.",
    "It jingles when %K walks: %N sets of dog tags. The newest one says %V.",
};
// The same when the player is one of the two
constexpr const char* kHecklesMine[] = {
    "You just got knifed by %K. Yes, everybody saw it.",
    "%K has your dog tags now. And your dignity.",
    "Behind you! Oh. %K was faster than this message.",
    "That tickle in your back? That was %K.",
    "%K knifed you. The replay is already going round.",
    "You had a gun. %K had a knife. Let that sink in.",
    "%K just gave you a free haircut. Down to the shoulders.",
    "Smile! %K is hanging your dog tags on the wall.",
    "%K says thanks for the dog tags. Your pride is waiting at the front desk.",
    "Pro tip from %K: you can also look behind you.",
    "%K wants you to know it was nothing personal. It was hilarious.",
    "Your situational awareness: 404 not found. %K: found.",
    "Roses are red, violets are blue, %K had a knife and stood behind you.",
    "Not the bullet, not the grenade. The KNIFE. Courtesy of %K.",
    "Mind the gap! The one in your back is from %K.",
    "Everybody wave! %K did, right before the stab.",
};
constexpr const char* kHecklesMineSpy[] = {
    "That friendly comrade behind you? %K, the spy. Look at the hands next time!",
    "You trusted %K. %K had a knife, a borrowed uniform and no shame.",
    "Fooled! Your new best friend %K was a spy all along.",
};
constexpr const char* kHecklesMineCaught[] = {
    "Cover blown! %K looked at your hands, not at your uniform.",
    "Your papers were fine. Your back was wide open. Greetings from %K.",
    "%K just caught a spy: you. Your purple dog tags look great on their wall.",
};
constexpr const char* kHecklesMineSpies[] = {
    "SPY VERSUS SPY, and you came second. %K sends regards.",
    "You had a uniform, a name and a knife. %K had the same, and better timing.",
};
constexpr const char* kHecklesMineAgain[] = {
    "Knifed %N times now. Would you like a rear-view mirror? %K is selling them.",
    "That makes %N knives in your back. %K sends a loyalty card.",
    "%N times! At this point the queue behind you is longer than the match. Latest: %K.",
};
constexpr const char* kHecklesByMe[] = {
    "You knifed %V, and it was gorgeous.",
    "%V brought a rifle to a knife fight. You now own their dog tags.",
    "%V never knew what hit them. It was you.",
    "You just collected %V like a trading card.",
    "Somebody tell %V that the back is also a side. You already did.",
    "%V's dog tags look better on you anyway.",
    "You made %V disappear. The dog tags stay in the act.",
    "%V had 30 rounds. You had one knife. Math is hard.",
    "That was cold. %V will be hearing footsteps all night.",
    "You gave %V a free haircut. Down to the shoulders.",
    "%V saw nothing, heard nothing, and is now nothing. Nicely done.",
    "Everybody please point and laugh at %V. You earned this one.",
    "Surgery on %V complete. The patient did not make it. You keep the tags.",
    "%V missed the last train. You did not miss.",
};
constexpr const char* kHecklesByMeSpy[] = {
    "%V trusted you. Rookie mistake.",
    "%V said hi to a comrade. The comrade was you. You had a knife.",
    "Best spy in town: you. Worst guard in town: %V.",
};
constexpr const char* kHecklesByMeCaught[] = {
    "You caught a spy! %V's dog tags are purple, and now they are yours.",
    "%V had the right uniform and the wrong enemy: you.",
    "%V fooled everybody but you.",
};
constexpr const char* kHecklesByMeSpies[] = {
    "SPY VERSUS SPY, and you won! %V's dog tags glow in the dark.",
    "Two spies walk into a metro station. You walk out, with %V's dog tags.",
    "%V lied for a living. You lie better.",
};
constexpr const char* kHecklesByMeSeries[] = {
    "%N knife kills! You jingle when you walk. Newest tags: %V.",
    "That makes %N sets of dog tags. %V, meet the collection.",
    "%N knifings. Somebody lock up the kitchen. %V was next in line.",
    "They have started walking backwards because of you. %V was number %N.",
};
// Somebody has fired at the player just to find out whether they are a spy: no,
constexpr const char* kJeersOurs[] = {
    "%K shot at you to see if you are a spy. You are not. Awkward.",
    "Knife in hand, no gun? %K had to be sure. You passed.",
    "%K does not trust people with knives. You did not bleed. Carry on.",
    "Spy test passed. %K says sorry, and still keeps an eye on you.",
};
// ... or no, on a server where such a shot hurts
constexpr const char* kJeersHurt[] = {
    "%K shot you to see if you are a spy. You are not. You are bleeding, though.",
    "Good news from %K: you are no spy. Bad news: that was live ammunition.",
    "%K had to be sure. Now %K is sure, and you need a medic.",
};
// ... or yes
constexpr const char* kJeersSpy[] = {
    "%K had a hunch and you bled on it. Cover blown!",
    "Real comrades do not bleed. You did. %K noticed.",
    "%K tested you with a bullet. You failed.",
    "One knife, no gun, funny accent. %K figured you out.",
};
constexpr const char* kJeersSpyHurt[] = { // where comrades bleed as well
    "%K shot you and waited for a \"friendly fire!\". You said nothing. Comrades complain.",
    "Anybody can bleed. You did it with a foreign accent. %K noticed.",
    "%K tested you with a bullet. You failed.",
};
// The player's own people have taken them for the enemy whose uniform they wear
constexpr const char* kJeersMixedUp[] = {
    "Your disguise is so good that %K shot at you. %K is on your side.",
    "%K saw the uniform, not the friend in it. Shout louder next time.",
    "Compliments to your tailor. %K, your own comrade, fell for it.",
};

// Killed with a defibrillator
constexpr const char* kZaps[] = {
    "%K to %V: \"Clear!\" It was not clear.",
    "%V called for a medic. The wrong one came.",
    "%V has been discharged. In both senses. By Dr. %K.",
    "%K missed the lesson in which the patient lives. %V was the homework.",
    "%V's heart skipped a beat. Then all the others. Thank %K.",
    "%K restarts hearts. %V's was still running.",
    "Side effects of treatment by %K may include death. Ask %V.",
};
constexpr const char* kZapsMine[] = {
    "Dr. %K will see you now. Correction: Dr. %K has seen you.",
    "%K has read the manual of the defibrillator from back to front.",
    "Killed with a medical device by %K. At least it was sterile.",
    "Good news: your heart was perfectly healthy. %K has checked.",
};
constexpr const char* kZapsByMe[] = {
    "Clear! Well, it is now. %V sends no regards.",
    "First, do no harm. Second, do it to %V.",
    "%V has a complaint about your bedside manner.",
    "You had one job, and it was the other one. %V is dead.",
};

// Somebody shoots one of their own: %V the one, %K the other
constexpr const char* kOwn[] = {
    "%K shot %V. Same uniform, same side, same train home. Awkward.",
    "\"Friendly fire\" is a friendly name for what %K just did to %V.",
    "%V was standing in front of %K's rifle. %V is not standing any more.",
    "%K thought %V was the enemy. %V thought %K was a friend. Nobody was right.",
    "Lesson one, by %K: look before you shoot. Volunteer of the day: %V.",
    "The other side thanks %K for the help with %V.",
    "%K saved the enemy a bullet. %V paid for it.",
    "%V had %K's back. %K had %V's back, too. In the sights.",
    "Dear %V, sorry about earlier. You were in the way. Love, %K.",
    "%K, that was %V. The one who lent you a magazine this morning.",
    "%V: born to fight, trained to win, shot by %K from three steps behind.",
    "The good news: %K can aim. The bad news is %V.",
};
constexpr const char* kOwnAgain[] = {
    "%K has shot %N of their own now. At this rate the other side can go home. Latest: %V.",
    "That makes %N comrades, %K. The enemy has sent flowers. %V will not smell them.",
    "%K: %N kills nobody asked for. %V did not ask, either.",
};
constexpr const char* kOwnMine[] = {
    "That was not the enemy. That was %K, your friend and colleague.",
    "%K shot you. On your own side. The report will say \"weather\".",
    "%K is terribly sorry. Not sorry enough to miss, though.",
    "You stood in front of %K's rifle. At least it was one of yours.",
    "Killed by %K, who will say a few warm words at your funeral.",
};
constexpr const char* kOwnByMe[] = {
    "%V was on your side. Was.",
    "Wrong one! %V had the same uniform, the same plan and, until just now, a pulse.",
    "You shot %V, your own comrade. The other side would like to offer you a job.",
    "You shot %V. Nobody saw it. Just kidding, everybody did.",
    "%V trusted you to cover them. You covered them. In holes.",
};
constexpr const char* kOwnByMeAgain[] = {
    "That makes %N of your own. %V says the others are starting to talk.",
    "%N comrades down, all by you. The enemy wants to know if you are free on Sunday. Latest: %V.",
};
// And that one was the spy of their side, in the enemy's uniform
constexpr const char* kOwnSpy[] = {
    "%K shot %V, their own spy. The disguise was excellent, thanks for asking.",
    "%V fooled everybody. Even %K, who is on the same side.",
    "%V was undercover. %K has put them under something else.",
};
constexpr const char* kOwnSpyMine[] = {
    "Your disguise works! %K, your own comrade, fell for it and shot you.",
    "No names over the heads here. %K saw an enemy uniform with you in it.",
    "%K killed an enemy spy! No, wait. %K killed you.",
};
constexpr const char* kOwnSpyByMe[] = {
    "You shot %V, your own spy. In your defence, it was a very good uniform.",
    "%V got past the whole enemy army. Then came you.",
};

} // namespace

void WarSimulation::Impl::tc_heckle(uint32_t victim, uint32_t killer, TcTagKind tags) {
    const size_t v = tc_slot(victim), k = tc_slot(killer);
    if (tags_lost_.size() != tc_.size()) {
        tags_lost_.assign(tc_.size(), 0u);
        tags_taken_.assign(tc_.size(), 0u);
    }
    const uint32_t lost = ++tags_lost_[v], taken = ++tags_taken_[k];
    const bool mine = seat_of(victim) != nullptr || seat_of(killer) != nullptr;
    const bool caught = tags != TcTagKind::Plain, spies = tags == TcTagKind::SpyBySpy;
    if (!mine && !caught && heckled_s_ < 6.0f) return; // in a big crowd not every single one, or nobody could read them
    heckled_s_ = 0.0f;
    uint64_t roll = tc_dice(victim, killer);
    const auto draw = [&](const auto& list) { return tc_fresh(list, roll); };
    const float mood = next_f01(roll);
    const bool spy = tc_spy(killer) != nullptr, again = lost >= 2u, series = taken >= 3u;
    tc_tell_both(victim, killer, TcMessageTone::Good, [&](uint32_t reader) -> std::pair<const char*, uint32_t> {
        if (HolidayNow().on && next_f01(roll) < 0.5f) return { tc_carol(victim, killer, reader, tags, roll), lost };
        if (caught) {
            return { reader == victim ? (spies ? draw(kHecklesMineSpies) : draw(kHecklesMineCaught)) : reader == killer ? (spies ? draw(kHecklesByMeSpies) : draw(kHecklesByMeCaught))
                   : spies ? draw(kHecklesSpies) : draw(kHecklesCaught), lost };
        }
        if (reader == victim) return { spy && mood < 0.6f ? draw(kHecklesMineSpy) : again && mood < 0.75f ? draw(kHecklesMineAgain) : draw(kHecklesMine), lost };
        if (reader == killer) {
            if (series && mood > 0.6f) return { draw(kHecklesByMeSeries), taken };
            return { spy && mood < 0.4f ? draw(kHecklesByMeSpy) : draw(kHecklesByMe), lost };
        }
        if (spy && mood < 0.6f) return { draw(kHecklesSpy), lost };
        if (again && mood < 0.75f) return { draw(kHecklesAgain), lost };
        if (series && mood < 0.85f) return { draw(kHecklesSeries), taken };
        return { draw(kHeckles), lost };
    });
}

// A pair of paddles was not meant for that.
void WarSimulation::Impl::tc_heckle_zap(uint32_t victim, uint32_t killer) {
    if (seat_of(victim) == nullptr && seat_of(killer) == nullptr && heckled_s_ < 6.0f) return;
    heckled_s_ = 0.0f;
    uint64_t roll = tc_dice(victim, killer);
    tc_tell_both(victim, killer, TcMessageTone::Good, [&](uint32_t reader) -> std::pair<const char*, uint32_t> {
        return { reader == victim ? tc_fresh(kZapsMine, roll) : reader == killer ? tc_fresh(kZapsByMe, roll) : tc_fresh(kZaps, roll), 1u };
    });
}

// Nothing the match depends on
uint64_t WarSimulation::Impl::tc_dice(uint32_t victim, uint32_t killer) const {
    return (static_cast<uint64_t>(config_.seed) << 32) ^ (sim_tick_ * 0x9E3779B97F4A7C15ULL) ^ (static_cast<uint64_t>(tc_slot(victim)) * 0xD6E8FEB86659FD93ULL) ^ tc_slot(killer);
}

// One of the lines that have not been heard lately. Those about trains and stations are for the map that has some.
const char* WarSimulation::Impl::tc_fresh(std::span<const char* const> list, uint64_t& roll) const {
    const bool rails = map_name_ == "MP_Subway";
    const auto fits = [&](const char* line) {
        const std::string_view s = line;
        return rails || (s.find("station") == s.npos && s.find("last train") == s.npos && s.find("same train") == s.npos && s.find("the gap") == s.npos);
    };
    const char* line = list[next_u64(roll) % list.size()];
    for (uint32_t t = 0u; t < 8u && (!fits(line) || std::find(heckled_.begin(), heckled_.end(), line) != heckled_.end()); ++t) line = list[next_u64(roll) % list.size()];
    if (!fits(line)) for (const char* other : list) if (fits(other)) return other;
    return line;
}

// `pick` finds a line for a reader and the number in it: the two it is about have lines of their own, kTcNobody is everybody else.
// A line in everybody's chat, or only in that of a side or one of its squads
void WarSimulation::Impl::tc_tell_all(std::string line, uint8_t team, uint8_t squad) {
    server_lines_.push_back(std::move(line));
    server_lines_for_.push_back({ team, squad });
    if (server_lines_.size() > 8u) {
        server_lines_.erase(server_lines_.begin());
        server_lines_for_.erase(server_lines_for_.begin());
    }
    ++server_line_count_;
}

// At home there is one reader. On a server the chat is for everybody, and the two get theirs on the screen.
template <typename Fn>
void WarSimulation::Impl::tc_tell_both(uint32_t victim, uint32_t killer, TcMessageTone tone, Fn&& pick) {
    const auto text = [&](uint32_t reader) {
        const std::pair<const char*, uint32_t> line = pick(reader);
        heckled_[heckled_at_++ % heckled_.size()] = line.first;
        return tc_jest(line.first, victim, killer, line.second);
    };
    const auto yell = [&](uint32_t who, const std::string& said) {
        TcTurn turn(*this, who);
        tc_yell(said, who == victim ? TcMessageTone::Bad : tone);
    };
    const uint32_t one = seat_of(victim) != nullptr ? victim : (seat_of(killer) != nullptr ? killer : kTcNobody);
    const std::string said = text(tc_home() ? one : kTcNobody);
    tc_tell_all("[SERVER] " + said);
    if (one == kTcNobody) return;
    yell(one, tc_home() ? said : text(one));
    if (one != killer && seat_of(killer) != nullptr) yell(killer, text(killer));
}

// Somebody has shot one of their own. Not every single one of those is worth a line, only the player's and a spy's.
void WarSimulation::Impl::tc_heckle_own(uint32_t victim, uint32_t killer) {
    const bool mine = seat_of(victim) != nullptr || seat_of(killer) != nullptr, spy = tc_of(victim).uniform != 0u;
    uint64_t roll = (static_cast<uint64_t>(config_.seed) << 32) ^ (sim_tick_ * 0x9E3779B97F4A7C15ULL) ^ (static_cast<uint64_t>(tc_slot(victim)) * 0xD6E8FEB86659FD93ULL) ^ tc_slot(killer);
    next_u64(roll);
    if (!mine && (heckled_s_ < 8.0f || (!spy && next_f01(roll) > 0.35f))) return;
    heckled_s_ = 0.0f;
    const auto draw = [&](const auto& list) {
        const size_t n = std::size(list);
        const char* line = list[next_u64(roll) % n];
        for (uint32_t t = 0u; t < 8u && std::find(heckled_.begin(), heckled_.end(), line) != heckled_.end(); ++t) line = list[next_u64(roll) % n];
        return line;
    };
    const uint32_t times = own_kills_[tc_slot(killer)];
    const bool again = times >= 3u && next_f01(roll) < 0.7f;
    tc_tell_both(victim, killer, TcMessageTone::Bad, [&](uint32_t reader) -> std::pair<const char*, uint32_t> {
        return { reader == victim   ? (spy ? draw(kOwnSpyMine) : draw(kOwnMine))
                 : reader == killer ? (spy ? draw(kOwnSpyByMe) : again ? draw(kOwnByMeAgain) : draw(kOwnByMe))
                                    : (spy ? draw(kOwnSpy) : again ? draw(kOwnAgain) : draw(kOwn)), times };
    });
}

// Soldier `by` has fired at the player to see whether they are a spy.
void WarSimulation::Impl::tc_jeer(uint32_t who, uint32_t by, bool spy) {
    uint64_t roll = (static_cast<uint64_t>(config_.seed) << 32) ^ (sim_tick_ * 0x9E3779B97F4A7C15ULL) ^ by;
    next_u64(roll);
    const size_t k = static_cast<size_t>(next_u64(roll));
    const auto draw = [&](const auto& list) { return list[k % std::size(list)]; };
    const bool hurts = rule(TcRule::FriendlyFire);
    const char* const line = tc_[by].mistaken ? draw(kJeersMixedUp) : hurts ? (spy ? draw(kJeersSpyHurt) : draw(kJeersHurt)) : (spy ? draw(kJeersSpy) : draw(kJeersOurs));
    tc_yell(tc_jest(line, who, by, 1u), spy ? TcMessageTone::Bad : TcMessageTone::Neutral);
}

std::string WarSimulation::Impl::tc_jest(const char* line, uint32_t victim, uint32_t killer, uint32_t times) const {
    std::string text;
    for (const char* c = line; *c != '\0'; ++c) {
        if (c[0] == '%' && c[1] == 'V') { text += tc_name_of(victim); ++c; }
        else if (c[0] == '%' && c[1] == 'K') { text += tc_name_of(killer); ++c; }
        else if (c[0] == '%' && c[1] == 'N') { text += std::to_string(times); ++c; }
        else text += *c;
    }
    return text;
}

// Right across the screen, for the player alone
void WarSimulation::Impl::tc_yell(const std::string& text, TcMessageTone tone) {
    if (player_.menu_bg_mode) return;
    TcMessage m;
    std::snprintf(m.text, sizeof(m.text), "%s", text.c_str());
    m.tone = tone;
    m.life_sec = 7.0f;
    m.yell = true;
    std::erase_if(tc_messages_, [](const TcMessage& o) { return o.yell; }); // TC shows one of these at a time
    tc_messages_.push_back(m);
    if (tc_messages_.size() > 3u) tc_messages_.erase(tc_messages_.begin());
}

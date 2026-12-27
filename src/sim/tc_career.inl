// The player's career on a TC map: what they do in a match is counted for TC's awards (TcCareer), and what that wins
// them is told on the screen, one thing after the other. Member functions of WarSimulation::Impl, included at the end of
// war_simulation.cpp after tc_hud_feed.inl. Nothing here has a say in the match: no points of the round, no random numbers.

namespace {

constexpr float kReadIn = 2.0f; // s: whoever has seen a message for so long knows what it says

// What TC counts besides the points
struct Counted { TcScore score; TcStat stat; };
constexpr Counted kCounted[] = {
    { TcScore::Avenger, TcStat::Avenger },
    { TcScore::Savior, TcStat::Savior },
    { TcScore::DoubleKill, TcStat::DoubleKill },
    { TcScore::TripleKill, TcStat::TripleKill },
    { TcScore::MultiKill, TcStat::MultiKill },
    { TcScore::Comeback, TcStat::Comeback },
    { TcScore::NemesisKill, TcStat::NemesisKill },
    { TcScore::NemesisPayback, TcStat::NemesisPayback },
    { TcScore::StreakStopped, TcStat::StreakStopped },
    { TcScore::SquadWipe, TcStat::SquadWipe },
    { TcScore::DogTagSavior, TcStat::DogTagSavior },
    { TcScore::SuppressionAssist, TcStat::SuppressionAssist },
    { TcScore::SpotAssist, TcStat::SpotAssist },
    { TcScore::KillAssist, TcStat::KillAssist },
    { TcScore::SquadSpawn, TcStat::SquadSpawn },
    { TcScore::OrderAttack, TcStat::AttackOrder },
    { TcScore::OrderDefend, TcStat::DefendOrder },
    { TcScore::OrderAttackFollowed, TcStat::AttackOrderFollowed },
    { TcScore::OrderDefendFollowed, TcStat::DefendOrderFollowed },
    { TcScore::FlagCapture, TcStat::CaptureFlag },
    { TcScore::FlagCaptureAssist, TcStat::CaptureFlagAssist },
    { TcScore::FlagNeutralize, TcStat::NeutralizeFlag },
    { TcScore::FlagNeutralizeAssist, TcStat::NeutralizeFlagAssist },
    { TcScore::FlagDefend, TcStat::DefendFlag },
    { TcScore::CrateArm, TcStat::ArmCrate },
    { TcScore::CrateDisarm, TcStat::DisarmCrate },
    { TcScore::CrateDestroy, TcStat::DestroyCrate },
    { TcScore::CrateDefend, TcStat::DefendCrate },
    { TcScore::CrateAttack, TcStat::AttackCrate },
    { TcScore::DestroyExplosives, TcStat::DestroyExplosives },
    { TcScore::Heal, TcStat::Heal }, { TcScore::Heal, TcStat::TeamHeal },
    { TcScore::HealSquad, TcStat::Heal }, { TcScore::HealSquad, TcStat::SquadHeal },
    { TcScore::Revive, TcStat::Revive }, { TcScore::Revive, TcStat::TeamRevive },
    { TcScore::ReviveSquad, TcStat::Revive }, { TcScore::ReviveSquad, TcStat::SquadRevive },
    { TcScore::Resupply, TcStat::Resupply }, { TcScore::Resupply, TcStat::TeamResupply },
    { TcScore::ResupplySquad, TcStat::Resupply }, { TcScore::ResupplySquad, TcStat::SquadResupply },
    { TcScore::Repair, TcStat::Repair }, { TcScore::Repair, TcStat::TeamRepair },
    { TcScore::RepairSquad, TcStat::Repair }, { TcScore::RepairSquad, TcStat::SquadRepair },
    { TcScore::RoadKill, TcStat::RoadKill },
    { TcScore::VehicleDestroyAssist, TcStat::VehicleDestroyAssist },
    { TcScore::DriverAssist, TcStat::DriverAssist }, { TcScore::DriverAssist, TcStat::TeamDriverAssist },
    { TcScore::DriverAssistSquad, TcStat::DriverAssist }, { TcScore::DriverAssistSquad, TcStat::SquadDriverAssist },
    { TcScore::PassengerAssist, TcStat::PassengerAssist }, { TcScore::PassengerAssist, TcStat::TeamPassengerAssist },
    { TcScore::PassengerAssistSquad, TcStat::PassengerAssist }, { TcScore::PassengerAssistSquad, TcStat::SquadPassengerAssist },
};

// TC's name for the points of a class and the picture of the class, by TcSoldierClass
struct ClassKit { const char* name; const char* icon; };
constexpr ClassKit kClassKit[4] = {
    { "ID_EOR_SCORINGBUCKET_KITASSAULT", "menukitassaultxl" }, { "ID_EOR_SCORINGBUCKET_KITENGINEER", "menukitengineerxl" },
    { "ID_EOR_SCORINGBUCKET_KITSUPPORT", "menukitsupportxl" }, { "ID_EOR_SCORINGBUCKET_KITRECON", "menukitreconxl" },
};

// What kind of thing TC calls it (text id)
const char* category_of(const TcUnlock& u) {
    switch (u.kind) {
    case TcUnlockKind::Gun: return "ID_P_CAT_MAINWEAPON";
    case TcUnlockKind::Sidearm: return "ID_P_CAT_SIDEARM";
    case TcUnlockKind::Gadget:
        switch (static_cast<KitGadgetId>(u.value)) {
        case KitGadgetId::AtLauncher: case KitGadgetId::AaMissile: case KitGadgetId::Javelin: return "ID_P_CAT_LAUNCHER";
        case KitGadgetId::C4Explosive: case KitGadgetId::Claymore: case KitGadgetId::AtMine: return "ID_P_CAT_EXPLOSIVE";
        case KitGadgetId::M320GrenadeLauncher: case KitGadgetId::M320Smoke: case KitGadgetId::M320Buckshot: case KitGadgetId::M320Lvg:
        case KitGadgetId::M26Buckshot: case KitGadgetId::M26Flechette: case KitGadgetId::M26Frag: case KitGadgetId::M26Slug: return "ID_P_CAT_UNDERSLUNG";
        default: return "ID_P_CAT_GADGET";
        }
    case TcUnlockKind::Part: return u.optic != 0u ? "ID_P_CAT_OPTICS" : "ID_P_CAT_WEPATTACHMENT";
    case TcUnlockKind::Spec: return "ID_P_CAT_SPECIALIZATION";
    case TcUnlockKind::Camo:
    case TcUnlockKind::GunCamo: return "ID_P_CAT_CAMO";
    case TcUnlockKind::Bolt: return "ID_P_CAT_AMMO";
    default: return "";
    }
}

// How TC tells of something won. False: it does not.
bool tell(const TcRules& rules, const TcReward& r, uint8_t team, bool earning, TcRewardMessage& m) {
    const size_t of = static_cast<size_t>(r.of);
    const auto say = [&](TcRewardLook look, const std::string& picture, const std::string& name) {
        m.look = look;
        m.points = r.points;
        put(m.picture, picture);
        put(m.name, name);
        return true;
    };
    if (r.kind == TcRewardKind::Award) { // the dog tags that come with medals and ranks are not worth a word to TC
        const TcAward& w = rules.awards.awards[of];
        if (w.group == TcAwardGroup::None || w.group == TcAwardGroup::DogTag) return false;
        return say(w.group == TcAwardGroup::Ribbon ? TcRewardLook::Basic : TcRewardLook::Advanced, w.image, w.name);
    }
    if (r.kind == TcRewardKind::Rank) {
        char picture[24];
        std::snprintf(picture, sizeof(picture), "ranks/rank%03d", std::min(r.of, 45)); // the colonel's is the last one
        return say(TcRewardLook::RankUp, picture, rules.career.ranks[of].name_id);
    }
    const TcUnlock& u = rules.awards.unlocks[of];
    const TcUiName ui = assets::TcUnlockUi(rules.awards, u, team);
    if (!earning || u.kind == TcUnlockKind::DogTag || (u.side != 0u && u.side != UniformOf(team)) || ui.picture[0] == '\0') return false; // or it was there all the time
    return say(TcRewardLook::Basic, ui.picture, ui.name_id[0] != '\0' ? ui.name_id : ui.name);
}

// What has led to an unlock: a class, a rank, an award or the gun it belongs to (text id or text)
std::string source_of(const TcRules& rules, const TcUnlockWay& w) {
    const size_t of = static_cast<size_t>(std::max(0, w.of));
    switch (w.by) {
    case TcUnlockWay::By::Rank: return of < rules.career.ranks.size() ? rules.career.ranks[of].name_id : std::string{};
    case TcUnlockWay::By::Class: return of < 4u ? kClassKit[of].name : "";
    case TcUnlockWay::By::Award: return of < rules.awards.awards.size() ? rules.awards.awards[of].name : std::string{};
    case TcUnlockWay::By::Kills: {
        const PrimaryWeaponId gun = rules.awards.GunOf(w.of);
        if (gun == PrimaryWeaponId::KitDefault) return {};
        const TcUiName ui = TcPrimaryUi(gun);
        return ui.name_id[0] != '\0' ? ui.name_id : ui.name;
    }
    default: return {};
    }
}

} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// Counting
// ---------------------------------------------------------------------------------------------------------------------

// TC's category of a weapon in the hands of somebody of a side (0 = the player's), -1 = it has none.
int32_t WarSimulation::Impl::tc_category_of(const TcArm& arm, uint8_t team) const {
    const TcAwards& a = rules_->awards;
    switch (arm.kind) {
    case TcArmKind::Gun: return TcAwards::At(a.gun, arm.id);
    case TcArmKind::Sidearm: return TcAwards::At(a.sidearm, arm.id);
    case TcArmKind::Gadget: return TcAwards::At(a.gadget[UniformOf(team != 0u ? team : tc_team_of(me_)) - 1u], arm.id);
    case TcArmKind::Grenade: return a.grenade;
    case TcArmKind::Knife: return a.knife;
    default: return -1;
    }
}

// The same of a vehicle, by its number in TcWheelData::specs
int32_t WarSimulation::Impl::tc_wheel_category(uint32_t no) const {
    const std::vector<TcWheelSpec>& all = assets::TcWheels().specs;
    return no < all.size() ? rules_->awards.Vehicle(all[no].doc) : -1;
}

int32_t WarSimulation::Impl::tc_my_soldier() const {
    return TcAwards::At(rules_->awards.soldier[UniformOf(tc_team_of(me_)) - 1u], static_cast<size_t>(KitToTcSoldierClass(player_.kit)));
}

// What the round has brought, for the pages after it: the finest first, the same thing only once.
void WarSimulation::Impl::tc_fill_awards(TcRoundEnd& e) const {
    e.your_tags = career_.RoundTags();
    e.award_score = 0;
    e.awards.clear();
    const uint8_t team = tc_team_of(me_);
    for (const TcReward& r : career_.RoundRewards()) {
        if (r.kind == TcRewardKind::Award) e.award_score += r.points;
        TcRewardMessage m;
        TcRoundAward now;
        const TcUnlock* u = r.kind == TcRewardKind::Unlock ? &rules_->awards.unlocks[static_cast<size_t>(r.of)] : nullptr;
        if (u && u->kind == TcUnlockKind::DogTag && career_.Earning()) { // not told while playing, but shown among the rest here
            m.look = TcRewardLook::Basic;
            m.points = r.points;
            put(m.picture, u->image);
            put(m.name, u->name.empty() ? "ID_EOR_DOGTAGS" : u->name);
        } else if (!tell(*rules_, r, team, career_.Earning(), m)) {
            continue;
        }
        now.look = m.look;
        put(now.picture, m.picture);
        put(now.name, m.name);
        if (r.kind == TcRewardKind::Award) {
            const TcAward& w = rules_->awards.awards[static_cast<size_t>(r.of)];
            now.kind = w.group == TcAwardGroup::Ribbon ? TcRoundGain::Ribbon : w.group == TcAwardGroup::Star ? TcRoundGain::Star : TcRoundGain::Medal;
            put(now.text, w.text);
        } else if (r.kind == TcRewardKind::Rank) {
            now.kind = TcRoundGain::Promotion;
        } else {
            now.kind = u->kind == TcUnlockKind::DogTag ? TcRoundGain::DogTag : TcRoundGain::Unlock;
            now.item = static_cast<uint8_t>(u->kind);
            now.value = u->value;
            put(now.text, assets::TcUnlockUi(rules_->awards, *u, team).desc_id);
            put(now.category, category_of(*u));
            if (r.way >= 0) {
                const TcUnlockWay& w = rules_->awards.ways[static_cast<size_t>(r.way)];
                now.by = static_cast<uint8_t>(w.by);
                now.of = static_cast<uint8_t>(std::clamp(w.of, 0, 255));
                now.need = w.need;
                put(now.source, source_of(*rules_, w));
            }
        }
        const bool rank = now.kind == TcRoundGain::Promotion;
        const auto it = std::find_if(e.awards.begin(), e.awards.end(), [&](const TcRoundAward& a) {
            return a.kind == now.kind && (rank || (std::strcmp(a.name, now.name) == 0 && std::strcmp(a.source, now.source) == 0));
        });
        if (it == e.awards.end()) {
            now.points = m.points;
            now.in_all = r.times;
            e.awards.push_back(now);
        } else if (rank) { // of several promotions the last one counts
            *it = now;
        } else {
            ++it->times;
            it->points += m.points;
            it->in_all = std::max(it->in_all, r.times);
        }
    }
    std::stable_sort(e.awards.begin(), e.awards.end(), [](const TcRoundAward& x, const TcRoundAward& y) { return x.kind < y.kind; });
}

// Where the bars of those pages stood before the round, where they stand now, and what lies on the way.
void WarSimulation::Impl::tc_fill_tracks(TcRoundEnd& e) const {
    const TcCareerRules& r = rules_->career;
    if (!config_.keeps_career || r.ranks.size() < 2u) return;
    const uint8_t team = tc_team_of(me_);
    // Only the levels from the one the round began in to the one after the last
    const auto cut = [](TcRoundTrack& t) {
        size_t first = 0u, last = 0u;
        for (size_t i = 0u; i < t.levels.size(); ++i) {
            if (t.levels[i].points <= t.from) first = i;
            if (t.levels[i].points <= t.to) last = i;
        }
        t.levels.resize(std::min(t.levels.size(), last + 2u));
        t.levels.erase(t.levels.begin(), t.levels.begin() + static_cast<std::ptrdiff_t>(first));
    };

    // After the last unlock the service star, again and again (TcCareer::Score)
    const auto stars = [&](TcRoundTrack& t, int32_t of, int32_t star, int32_t first) {
        const TcAward* w = nullptr;
        for (const TcAward& a : rules_->awards.awards) {
            if (a.group == TcAwardGroup::Star && !a.criteria.empty() && a.criteria[0].stat == static_cast<int32_t>(TcStat::HighestUnlock) && a.criteria[0].x == of) w = &a;
        }
        for (int32_t n = first; w && star > 0 && of >= 0 && n * star <= t.to + star; ++n) {
            TcRoundLevel& l = t.levels.emplace_back();
            l.points = n * star;
            put(l.picture, w->image);
            put(l.name, w->name);
        }
    };

    e.career.from = career_.RoundFrom();
    e.career.to = career_.Points();
    for (size_t k = 0u; k < r.ranks.size(); ++k) {
        TcRoundLevel& l = e.career.levels.emplace_back();
        l.points = r.ranks[k].points;
        char picture[24];
        std::snprintf(picture, sizeof(picture), "ranks/rank%03u", static_cast<unsigned>(std::min<size_t>(k, 45u)));
        put(l.picture, picture);
        put(l.name, r.ranks[k].name_id);
    }
    cut(e.career);

    for (size_t c = 0u; c < 4u; ++c) {
        TcRoundTrack& t = e.classes.emplace_back();
        put(t.name, kClassKit[c].name);
        put(t.picture, std::string("ui/art/menu/icons/") + kClassKit[c].icon);
        t.from = career_.RoundFromClass(c);
        t.to = career_.ClassPoints(c);
        t.levels.emplace_back();
        for (const TcUnlockWay& w : rules_->awards.ways) {
            if (w.by != TcUnlockWay::By::Class || w.of != static_cast<int32_t>(c)) continue;
            const TcUnlock& u = rules_->awards.unlocks[static_cast<size_t>(w.unlock)];
            const TcUiName ui = assets::TcUnlockUi(rules_->awards, u, team);
            if ((u.side != 0u && u.side != UniformOf(team)) || ui.picture[0] == '\0') continue;
            TcRoundLevel& l = t.levels.emplace_back();
            l.points = w.need;
            put(l.picture, ui.picture);
            put(l.name, ui.name_id[0] != '\0' ? ui.name_id : ui.name);
            put(l.category, category_of(u));
        }
        std::stable_sort(t.levels.begin(), t.levels.end(), [](const TcRoundLevel& a, const TcRoundLevel& b) { return a.points < b.points; });
        stars(t, TcAwards::At(rules_->awards.class_score, c), career_.ClassStar(c), 2);
        cut(t);
    }

    for (size_t v = 0u; v < kTcVehicleClasses; ++v) {
        TcRoundTrack& t = e.vehicles.emplace_back();
        put(t.name, kTcVehicleClass[v].name);
        put(t.picture, std::string("ui/art/menu/icons/") + kTcVehicleClass[v].icon);
        t.from = career_.RoundFromVehicle(v);
        t.to = career_.VehiclePoints(v);
        t.levels.emplace_back();
        for (const TcClassUnlock& u : r.vehicles[v]) {
            if (u.points <= 0) continue; // there from the start
            TcRoundLevel& l = t.levels.emplace_back();
            l.points = u.points;
            put(l.picture, kTcVehicleClass[v].item_picture);
            put(l.name, kTcVehicleClass[v].item);
            put(l.category, kTcVehicleClass[v].item_category);
            break;
        }
        stars(t, TcAwards::At(rules_->awards.vehicle_score, v), career_.VehicleStar(v), 1);
        cut(t);
    }
}

// What else TC's pages after the round say of the player.
void WarSimulation::Impl::tc_fill_tally(TcRoundEnd& e) const {
    const auto best = std::max_element(tally_.kills.begin(), tally_.kills.end(), [](const auto& a, const auto& b) { return a.second < b.second; });
    if (best != tally_.kills.end()) {
        const std::string name = tc_arm_name(best->first);
        put(e.best_gun_name, name);
        put(e.best_gun, TcPictureOfWeapon(name, tc_team_of(me_)));
        e.best_gun_kills = best->second;
    }
    e.best_streak = tally_.streak;
    e.best_feud = tally_.feud;
    e.longest_headshot_m = tally_.headshot_m;
    e.played_sec = std::max(0.0f, match_.time_s - tally_.from_s);
    if (match_config_.mode == GameMode::SquadDeathmatch) {
        for (size_t k = 0u; k < 4u; ++k) e.results[k] = match_.kills[k];
    } else if (match_config_.mode == GameMode::TeamDeathmatch || tc_gun_master()) {
        for (size_t k = 0u; k < 2u; ++k) e.results[k] = match_.kills[k];
    } else {
        e.results[0] = std::max(0, team1_tickets_);
        e.results[1] = std::max(0, team2_tickets_);
        if (IsRushMode(match_config_.mode)) {
            e.results[1] = static_cast<int32_t>(std::count_if(rush_mcoms_.begin(), rush_mcoms_.begin() + rush_mcom_count_, [](const RuntimeRushMcom& c) { return c.state.state != 2u; }));
        }
    }
}

// Into the account of whoever's turn it is. Somebody who has joined keeps theirs at home: they are told, and it counts there.
void WarSimulation::Impl::tc_enter(TcStat stat, int32_t x, int32_t y, int32_t amount) {
    const uint8_t cls = static_cast<uint8_t>(KitToTcSoldierClass(player_.kit));
    if (me_ != kTcMe) {
        deeds_.push_back({ TcDeed::Kind::Stat, cls, static_cast<uint8_t>(stat), static_cast<int16_t>(x), static_cast<int16_t>(y), amount });
        return;
    }
    career_.PlayAs(cls);
    career_.Count(stat, x, y, amount);
}

// A round or a life of theirs begins.
void WarSimulation::Impl::tc_begins(TcDeed::Kind what) {
    if (me_ != kTcMe) deeds_.push_back({ what });
    else if (what == TcDeed::Kind::Round) career_.NewRound();
    else career_.NewLife();
}

// What somebody sits in or steers while they do harm with it: the mortar and the robots count like vehicles
int32_t WarSimulation::Impl::tc_in_category(const TcArm& arm) const {
    if (arm.kind == TcArmKind::Vehicle) return tc_wheel_category(arm.id & ~uint32_t{ kRanOver });
    return arm.kind == TcArmKind::Gadget ? TcAwards::At(rules_->awards.placed, arm.id) : -1;
}

// Something the player has done.
void WarSimulation::Impl::tc_count(TcStat stat, int32_t x, int32_t y, int32_t amount) {
    if (!round_over_) tc_enter(stat, x, y, amount);
}

// The player has got points for something.
void WarSimulation::Impl::tc_earn(TcScore event, int32_t points) {
    const uint8_t cls = static_cast<uint8_t>(KitToTcSoldierClass(player_.kit));
    const uint32_t in = tc_wheel_of(me_);
    const int32_t vehicle = in != kNoWheel ? rules_->awards.ClassOfVehicle(tc_wheel_category(wheels_[in].no)) : -1;
    if (me_ != kTcMe) {
        deeds_.push_back({ TcDeed::Kind::Points, cls, 0u, -1, -1, points, static_cast<int8_t>(vehicle) });
    } else {
        career_.PlayAs(cls);
        career_.Score(points, vehicle);
    }
    for (const Counted& c : kCounted) if (c.score == event) tc_count(c.stat);
}

// The player has killed somebody. After the accounts of both have been brought up to date.
void WarSimulation::Impl::tc_count_kill(const TcHarm& h, bool head) {
    if (!round_over_) {
        const auto with = std::find_if(tally_.kills.begin(), tally_.kills.end(), [&](const auto& k) { return k.first.kind == h.arm.kind && k.first.id == h.arm.id; });
        if (with != tally_.kills.end()) ++with->second;
        else tally_.kills.push_back({ h.arm, 1 });
        tally_.streak = std::max(tally_.streak, static_cast<int32_t>(tc_of(me_).streak));
        if (h.target < tc_feud_.size()) tally_.feud = std::max(tally_.feud, static_cast<int32_t>(tc_feud_[h.target].you_them));
        if (head && (h.arm.kind == TcArmKind::Gun || h.arm.kind == TcArmKind::Sidearm)) tally_.headshot_m = std::max(tally_.headshot_m, h.distance);
    }
    const int32_t weapon = tc_category_of(h.arm), soldier = tc_my_soldier();
    tc_count(TcStat::Kill);
    tc_count(TcStat::KillWith, weapon, soldier);
    tc_count(TcStat::KillAs, soldier);
    if (const int32_t in = tc_in_category(h.arm); in >= 0) tc_count(TcStat::KillIn, in);
    if (head) {
        tc_count(TcStat::Headshot, -1, weapon);
        if (h.arm.kind == TcArmKind::Gun) tc_count(TcStat::HeadshotDistance, weapon, -1, static_cast<int32_t>(std::lround(h.distance)));
    }
    // TC names the numbers of kills but not whether it starts over: here every full six without dying and every full five
    // of the same enemy count once.
    const uint32_t row = static_cast<uint32_t>(std::max(1, rules_->scoring.streak_from));
    if (tc_of(me_).streak % row == 0u) tc_count(TcStat::KillStreak);
    const uint32_t same = static_cast<uint32_t>(std::max(1, rules_->scoring[TcScore::NemesisKill].from));
    if (h.target < tc_feud_.size() && tc_feud_[h.target].you_them != 0u && tc_feud_[h.target].you_them % same == 0u) tc_count(TcStat::NemesisKillX);
}

// Somebody has taken a thing of the other side apart.
void WarSimulation::Impl::tc_credit_thing(const TcThing& t, uint32_t by, const TcArm& arm) {
    TcTurn turn(*this, by);
    const bool charge = t.kind == KitGadgetId::C4Explosive || t.kind == KitGadgetId::Claymore || t.kind == KitGadgetId::AtMine;
    tc_score(by, charge ? TcScore::DestroyExplosives : TcScore::DestroyEquipment);
    const int32_t what = by == me_ ? TcAwards::At(rules_->awards.placed, static_cast<size_t>(t.kind)) : -1;
    if (what < 0) return;
    tc_count(TcStat::Destroy, what);
    tc_count(TcStat::DestroyWith, what, tc_category_of(arm));
    if (const int32_t in = tc_in_category(arm); in >= 0) tc_count(TcStat::DestroyIn, what, in);
}

// The same for a vehicle. Those who helped get their share of it, however long ago that was: TC names a time only for people
void WarSimulation::Impl::tc_credit_wheel(uint32_t vi) {
    const TcWheel& w = wheels_[vi];
    const TcScoringRules& r = rules_->scoring;
    {
        TcTurn turn(*this, w.by);
        tc_score(w.by, TcScore::VehicleDestroyed);
        if (const int32_t what = turn.person ? tc_wheel_category(w.no) : -1; what >= 0) {
            tc_count(TcStat::Destroy, what);
            tc_count(TcStat::DestroyWith, what, tc_category_of(w.by_arm));
            if (const int32_t in = tc_in_category(w.by_arm); in >= 0) tc_count(TcStat::DestroyIn, what, in);
        }
    }
    float all = 0.0f;
    for (const TcWheel::Wound& x : w.wounds) all += x.harm;
    all = std::max({ all, w.spec->health, 1.0f }); // more than its health if some of it has been mended in between
    for (const TcWheel::Wound& x : w.wounds) {
        if (x.by == kTcNobody || x.by == w.by || tc_team_of(x.by) != w.by_team) continue;
        const float share = x.harm / all;
        if (share >= r.vehicle_assist_min) tc_score(x.by, TcScore::VehicleDestroyAssist, static_cast<int32_t>(std::lround(share * r[TcScore::VehicleDestroyAssist].per_value)));
    }
}

// Somebody in a vehicle has killed with it: whoever drives them there and whoever sits beside them get something for it too
void WarSimulation::Impl::tc_thank_the_crew(uint32_t killer) {
    const uint32_t vi = tc_wheel_of(killer);
    if (vi == kNoWheel) return;
    for (uint32_t k = 0u; k < wheels_[vi].seats; ++k) {
        const uint32_t who = wheels_[vi].seat[k].who;
        if (who == kTcNobody || who == killer) continue;
        const bool squad = tc_same_squad(who, killer);
        tc_score(who, k == 0u ? (squad ? TcScore::DriverAssistSquad : TcScore::DriverAssist) : (squad ? TcScore::PassengerAssistSquad : TcScore::PassengerAssist));
    }
}

// The round is over: the player's place among all, whether theirs was the best squad, who has won.
void WarSimulation::Impl::tc_count_round(int32_t place, bool best_squad) {
    if (!took_part_) return;
    took_part_ = false;
    const TcAwards& a = rules_->awards;
    const int32_t mode = TcAwards::At(a.mode, static_cast<size_t>(match_config_.mode));
    const int32_t at = place >= 0 ? TcAwards::At(a.place, static_cast<size_t>(place)) : -1;
    if (at >= 0) {
        tc_enter(TcStat::ScorePlace, at);
        tc_enter(TcStat::ScorePlaceOn, at, mode);
    }
    if (best_squad) tc_enter(TcStat::BestSquad);
    tc_enter(TcStat::RoundOver, static_cast<uint32_t>(winner_team_) == tc_team_of(me_) ? a.won : a.lost, mode);
    tc_enter(TcStat::Rounds);
}

// ---------------------------------------------------------------------------------------------------------------------
// Telling
// ---------------------------------------------------------------------------------------------------------------------

// The player has the tags of whoever they have just stabbed. That comes before everything else there is to tell.
void WarSimulation::Impl::tc_took_tags(uint32_t victim, TcTagKind kind) {
    if (me_ == kTcMe && !config_.keeps_career) return;
    tc_count(TcStat::DogTag);
    TcDeed d;
    d.kind = TcDeed::Kind::Tags;
    put(d.name, tc_name_of(victim));
    d.tags = bot_tags(victim, static_cast<uint8_t>(KitToTcSoldierClass(tc_dressed_as(victim))), army_.team[victim], tc_rank_of(victim));
    d.tags.kind = kind;
    d.tags.human = kind != TcTagKind::Plain && tc_human(victim);
    if (me_ == kTcMe) tc_show_tags(d.name, d.tags);
    else deeds_.push_back(d);
}

void WarSimulation::Impl::tc_show_tags(const char* whose, const TcDogTags& tags) {
    TcRewardMessage m;
    m.look = TcRewardLook::DogTags;
    put(m.name, whose);
    m.tags = tags;
    career_.TakeTags(m.name, m.tags);
    m.tags_in_all = career_.TagCount();
    m.tags_of_theirs = career_.Tags().front().times;
    m.tags_of_kind = career_.TagCount(tags.kind);
    const auto waits = [](const TcRewardMessage& w) { return w.number == 0u && w.look != TcRewardLook::DogTags; };
    rewards_.insert(std::find_if(rewards_.begin(), rewards_.end(), waits), m);
    if (const Holiday day = HolidayNow(); day.on && career_.FindSilentKnife(day.year, day.christmas)) {
        TcRewardMessage knife;
        put(knife.picture, "weapons/knife");
        put(knife.name, "SILENT KNIFE");
        rewards_.push_back(knife);
    }
}

// Once per tick.
void WarSimulation::Impl::tc_update_career(float dt) {
    if (!round_over_ && match_.time_s > 0.0f && tc_is_up(me_)) {
        up_s_ += dt;
        for (; up_s_ >= 1.0f; up_s_ -= 1.0f) {
            tc_count(TcStat::SecondsAs, tc_my_soldier());
            if (const uint32_t in = tc_wheel_of(me_); in != kNoWheel) { // no gun of theirs in their hands
                tc_count(TcStat::SecondsIn, tc_wheel_category(wheels_[in].no));
                continue;
            }
            TcArm held;
            const KitLoadoutSelection sel = SanitizeKitLoadout(player_.kit, player_.loadout.for_kit(player_.kit), tc_team_of(me_));
            if (player_.active_slot == KitEquipSlot::Primary) held = { TcArmKind::Gun, static_cast<uint8_t>(sel.primary_weapon_id) };
            else if (player_.active_slot == KitEquipSlot::Sidearm) held = { TcArmKind::Sidearm, sel.sidearm_id };
            if (const int32_t weapon = tc_category_of(held); weapon >= 0) tc_count(TcStat::SecondsWith, weapon);
        }
    }
    // Not where the card of the killer, the countdown to the round or the call back to the fight stand
    if (me_ == kTcMe) tc_tell_rewards(dt, round_over_, tc_is_up(me_) && !player_.menu_bg_mode && match_.preround_s <= 0.0f && outside_s_ < 0.0f);
}

// What the career brings, one thing after the other. `over`: the round is; `seen`: there is room for it on the screen
void WarSimulation::Impl::tc_tell_rewards(float dt, bool over, bool seen) {
    for (const TcReward& r : career_.TakeNews()) {
        TcRewardMessage m;
        if (!over && tell(*rules_, r, tc_team_of(me_), career_.Earning(), m)) rewards_.push_back(m); // the page after the round shows the rest
    }
    if (rewards_.empty()) return;
    TcRewardMessage& now = rewards_.front();
    if (now.number == 0u) {
        if (seen && !over) now.number = ++rewards_told_;
        return;
    }
    now.age_sec += dt;
    const bool read = now.age_sec > kReadIn + now.Stays() - 5.0f;
    if (read && now.look != TcRewardLook::DogTags && rewards_.size() > 1u && rewards_[1].look == TcRewardLook::DogTags) now.age_sec = std::max(now.age_sec, now.Stays());
    if (now.age_sec >= now.Stays() + TcRewardMessage::kLeaves || (!seen && read)) rewards_.erase(rewards_.begin());
    else if (!seen) { // once more, later
        now.number = 0u;
        now.age_sec = 0.0f;
    }
}

// How far they have got, and what has just been won
void WarSimulation::Impl::tc_fill_career(TcMatchHud& m) const {
    m.reward = !rewards_.empty() && rewards_.front().number != 0u ? rewards_.front() : TcRewardMessage{};
    m.rank = static_cast<uint8_t>(std::min(255u, career_.Rank()));
    m.career_score = career_.Points();
    m.rank01 = career_.RankProgress();
}

// The player of this computer has joined a server. It tells what they do there; it counts here, and what the career has to say
// about it belongs into their picture `f`.
void WarSimulation::Impl::tc_career_elsewhere(const std::vector<TcDeed>& deeds, RenderFrameData& f, float dt) {
    if (!config_.keeps_career) return;
    TcMatchHud& m = f.hud.tc;
    player_.team = m.side != 0u ? std::min<uint8_t>(m.side, kMaxSides) : f.hud.player_team; // rewards and soldiers have the side's names
    constexpr int32_t kMostAtOnce = 10000; // nothing anybody does at once counts for more
    for (const TcDeed& d : deeds) {
        career_.PlayAs(d.cls);
        switch (d.kind) {
        case TcDeed::Kind::Stat: career_.Count(static_cast<TcStat>(d.stat), d.x, d.y, std::min(d.amount, kMostAtOnce)); break;
        case TcDeed::Kind::Points: career_.Score(std::min(d.amount, kMostAtOnce), d.vehicle); break;
        case TcDeed::Kind::Life: career_.NewLife(); break;
        case TcDeed::Kind::Tags: tc_show_tags(d.name, d.tags); break;
        default:
            career_.NewRound();
            rewards_.clear();
            break;
        }
    }
    if (!m.active) return;
    const bool over = f.hud.round_over;
    tc_tell_rewards(dt, over, f.hud.player_alive && m.preround_sec <= 0.0f && m.out_of_bounds_sec < 0.0f);
    tc_fill_career(m);
    if (!m.round_end.active) return;
    if (end_counted_ != career_.Revision() || round_end_.career.levels.empty()) { // the last points may come a little later
        end_counted_ = career_.Revision();
        round_end_ = TcRoundEnd{};
        tc_fill_awards(round_end_);
        tc_fill_tracks(round_end_);
    }
    m.round_end.your_tags = round_end_.your_tags;
    m.round_end.award_score = round_end_.award_score;
    m.round_end.awards = round_end_.awards;
    m.round_end.career = round_end_.career;
    m.round_end.classes = round_end_.classes;
    m.round_end.vehicles = round_end_.vehicles;
}

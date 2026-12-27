#include "tc_voice.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace turncoat::audio {

using namespace assets;

namespace {

constexpr uint32_t kStart = TcFieldHash("Start");
constexpr uint32_t kStop = TcFieldHash("Stop");
constexpr uint32_t kVoiceTag = TcName("tag/voice");
constexpr uint32_t kRadioTag = TcName("tag/radio");

// Lines of one kind share a clock, whoever says them: TC lets one soldier speak, then nobody for a few seconds.
// So a thousand soldiers are no louder than sixty.
enum class Clock : uint8_t { None = 0, Danger = 1, Attack = 2, Support = 3, Spotted = 4, Reply = 5, Count = 6 };

float seconds_between(Clock c, bool radio) {
    if (c == Clock::Spotted) return radio ? 10.0f : 5.0f;
    return c == Clock::None ? 0.0f : 4.0f;
}

// Recordings of one line: shouted, over the radio, and by the player's own soldier. Parts are separated by spaces;
// a leading "@" means the name is complete, otherwise the side's folder and prefix are added.
struct Line {
    TcVoice line;
    const char* shout;      // below autotriggers, comrose or gamemode
    const char* radio;
    const char* self;
    int rank;               // a higher one interrupts
    float again;            // seconds until the same soldier may say it again
    float gap;              // seconds until anybody near may say it again
    Clock clock = Clock::None;
    int percent = 100;      // how often they say it at all
};

constexpr Line kVoiceLines[] = {
    {TcVoice::Pain, "autotriggers/*comment_soldierhit", "", "", 4, 9.0f, 2.5f},
    {TcVoice::Death, "", "", "", 9, 0.0f, 0.0f},
    {TcVoice::Reloading, "autotriggers/inform/*inform_reloading", "", "", 2, 14.0f, 2.2f},
    {TcVoice::ThrowGrenade, "autotriggers/inform/*inform_throw_grenade", "", "autotriggers/inform/*inform_throw_grenade", 6, 2.0f, 0.4f},
    {TcVoice::IncomingGrenade, "autotriggers/*alert_grenade", "", "", 7, 4.0f, 1.0f},
    {TcVoice::IncomingRocket, "autotriggers/*alert_rpg", "", "", 7, 5.0f, 1.5f, Clock::Danger},
    {TcVoice::SpotInfantry, "comrose/*comrose_spotted_soldier", "comrose/radio/*comrose_spotted_soldier_r", "comrose/*comrose_spotted_soldier", 3, 6.0f, 1.8f, Clock::Spotted},
    {TcVoice::SpotSniper, "comrose/*comrose_spotted_sniper", "comrose/radio/*comrose_spotted_sniper_r", "comrose/*comrose_spotted_sniper", 4, 6.0f, 1.8f, Clock::Spotted},
    {TcVoice::SpotMachineGun, "comrose/*comrose_spotted_machinegunner", "comrose/radio/*comrose_spotted_machinegunner_r", "comrose/*comrose_spotted_machinegunner", 4, 6.0f, 1.8f, Clock::Spotted},
    {TcVoice::SpotRocketeer, "comrose/*comrose_spotted_at_soldier", "comrose/radio/*comrose_spotted_at_soldier_r", "comrose/*comrose_spotted_at_soldier", 4, 6.0f, 1.8f, Clock::Spotted},
    {TcVoice::SpotVehicle, "comrose/*comrose_spotted_vehicle", "comrose/radio/*comrose_spotted_vehicle_r", "comrose/*comrose_spotted_vehicle", 4, 6.0f, 1.8f, Clock::Spotted},
    {TcVoice::NeedMedic, "comrose/*comrose_request_medic", "", "comrose/*comrose_request_medic", 5, 7.0f, 1.0f},
    {TcVoice::NeedAmmo, "comrose/*comrose_request_ammo autotriggers/inform/*inform_outofammo", "", "comrose/*comrose_request_ammo", 3, 12.0f, 2.0f},
    {TcVoice::HereIsMedkit, "autotriggers/inform/*inform_throw_medkit", "comrose/radio/*comrose_request_letme_heal_r", "autotriggers/inform/*inform_throw_medkit", 3, 8.0f, 1.5f},
    {TcVoice::HereIsAmmo, "autotriggers/inform/*inform_throw_ammo", "", "autotriggers/inform/*inform_throw_ammo", 3, 8.0f, 1.5f},
    {TcVoice::Reviving, "autotriggers/inform/*inform_reviving", "", "", 4, 5.0f, 1.0f},
    {TcVoice::Revived, "autotriggers/*comment_revived", "", "", 4, 5.0f, 1.0f},
    {TcVoice::EnemyDown, "autotriggers/inform/*inform_destroyed_soldier autotriggers/*comment_niceshot", "", "", 2, 12.0f, 2.5f},
    {TcVoice::ManDown, "autotriggers/*comment_mandown", "autotriggers/radio/*comment_mandown_r", "", 4, 12.0f, 2.5f},
    {TcVoice::UnderFire, "autotriggers/*comment_suppressed autotriggers/*comment_intense_battle", "", "", 3, 14.0f, 3.0f},
    {TcVoice::Suppressing, "autotriggers/inform/*inform_fire autotriggers/*comment_suppressed_hostile", "", "", 2, 14.0f, 3.0f, Clock::Attack, 5},
    {TcVoice::Moving, "comrose/*comrose_request_gogogo", "", "comrose/*comrose_request_gogogo", 2, 14.0f, 2.5f},
    {TcVoice::FollowMe, "comrose/*comrose_request_gogogo", "comrose/radio/*comrose_request_followme_r", "comrose/*comrose_request_followme", 4, 6.0f, 2.0f},
    {TcVoice::AttackOrder, "comrose/trose/*trose_order_issue", "comrose/radio/*comrose_order_objective_attack_r", "comrose/*comrose_order_objective_attack", 5, 4.0f, 1.5f},
    {TcVoice::DefendOrder, "comrose/trose/*trose_order_issue", "comrose/radio/*comrose_order_objective_defend_r", "comrose/*comrose_order_objective_defend", 5, 4.0f, 1.5f},
    {TcVoice::Affirmative, "comrose/*comrose_reply_yes", "", "comrose/*comrose_reply_yes", 3, 3.0f, 0.8f},
    {TcVoice::Negative, "comrose/*comrose_reply_no", "", "comrose/*comrose_reply_no", 3, 3.0f, 0.8f},
    {TcVoice::Thanks, "comrose/*comrose_thank_you", "", "comrose/*comrose_thank_you", 3, 4.0f, 0.8f, Clock::Reply},
    {TcVoice::Sorry, "comrose/*comrose_sorry", "", "comrose/*comrose_sorry", 3, 4.0f, 0.8f},
    {TcVoice::TakingFlag, "gamemode/*gm_gen_inform_objective_occupying", "", "", 3, 20.0f, 5.0f},
    {TcVoice::HoldingFlag, "comrose/*comrose_request_backup", "", "comrose/*comrose_request_backup", 3, 20.0f, 5.0f},
    {TcVoice::ArmingMcom, "autotriggers/inform/*inform_c4_placing", "", "autotriggers/inform/*inform_c4_placing", 5, 6.0f, 2.0f},
    {TcVoice::DisarmingMcom, "comrose/*comrose_request_backup", "", "comrose/*comrose_request_backup", 5, 6.0f, 2.0f},
    {TcVoice::Cheer, "comrose/trose/*trose_morale_boost", "", "", 3, 10.0f, 3.0f, Clock::Support},
    {TcVoice::ExplosionClose, "autotriggers/*alert_explosion_close", "", "", 4, 9.0f, 1.0f, Clock::Danger},
    {TcVoice::AlertSniper, "autotriggers/*alert_sniper", "", "", 5, 8.0f, 1.0f, Clock::Danger},
    {TcVoice::OutOfAmmo, "autotriggers/inform/*inform_outofammo", "", "", 3, 14.0f, 2.0f, Clock::Danger, 10},
    {TcVoice::LeaderDown, "autotriggers/*comment_mandown_actual", "autotriggers/radio/*comment_mandown_actual_r", "", 5, 10.0f, 2.0f},
    {TcVoice::Healing, "autotriggers/inform/*inform_healing", "", "", 5, 4.0f, 1.0f},
    {TcVoice::PlacingCharge, "autotriggers/inform/*inform_c4_placing", "", "autotriggers/inform/*inform_c4_placing", 4, 6.0f, 1.0f, Clock::Attack},
    {TcVoice::Detonating, "autotriggers/inform/*inform_c4_detonating", "", "autotriggers/inform/*inform_c4_detonating", 4, 4.0f, 1.0f, Clock::Attack},
    {TcVoice::ZapEnemy, "autotriggers/*comment_zap_enemy", "", "autotriggers/*comment_zap_enemy comrose/*comment_zap_enemy", 5, 4.0f, 1.0f},
    {TcVoice::LetMeHeal, "autotriggers/inform/*inform_healing", "comrose/radio/*comrose_request_letme_heal_r", "comrose/*comrose_request_letme_heal", 5, 4.0f, 1.0f},
    {TcVoice::FriendlyFire, "autotriggers/*alert_friendly_fire", "", "autotriggers/*alert_friendly_fire", 6, 4.0f, 0.5f},
    {TcVoice::NeedBackup, "comrose/*comrose_request_backup", "", "comrose/*comrose_request_backup", 4, 6.0f, 1.0f},
    // The Russians have a pickup only in the player's own voice
    {TcVoice::NeedPickup, "comrose/*comrose_request_pickup comrose/vo_ru_mp_comrose_request_backup", "", "comrose/*comrose_request_pickup", 4, 6.0f, 1.0f},
};

struct Order {
    TcAnnounce line;
    const char* us;
    const char* ru;
    int rank;
    bool rush;              // only the wording for Rush
};

// The commanders have their own recordings for most events; where one side has none, the nearest in meaning is used.
constexpr Order kOrderLines[] = {
    {TcAnnounce::ConquestStart, "comrose/radio/*comrose_order_objective_attack_r", "comrose/radio/*comrose_order_objective_attack_r", 5, false},
    {TcAnnounce::AttackStart, "gamemode/rush/radio/*gm_rush_move_up_r", "gamemode/rush/radio/*gm_rush_move_up_r", 5, false},
    {TcAnnounce::DefendStart, "comrose/radio/*comrose_order_objective_defend_r", "comrose/radio/*comrose_order_objective_defend_r", 5, false},
    {TcAnnounce::DeathmatchStart, "gamemode/rush/radio/*gm_rush_move_up_r", "gamemode/rush/radio/*gm_rush_move_up_r", 5, false},
    {TcAnnounce::FlagCaptured, "gamemode/conquest/radio/*gm_conquest_inform_objective_taken_r", "gamemode/conquest/radio/*gm_conquest_inform_objective_taken_r", 4, false},
    {TcAnnounce::FlagLost, "gamemode/conquest/radio/*gm_conquest_inform_objective_lost_r", "gamemode/conquest/radio/*gm_conquest_inform_objective_lost_r", 4, false},
    {TcAnnounce::FlagNeutralized, "gamemode/conquest/radio/*gm_conquest_inform_objective_neutralized_r", "gamemode/conquest/radio/*gm_conquest_inform_objective_neutralized_r", 3, false},
    {TcAnnounce::FlagContested, "comrose/radio/*comrose_order_objective_defend_r", "comrose/radio/*comrose_order_objective_defend_r", 2, false},
    {TcAnnounce::WeHoldAll, "gamemode/radio/*gm_gen_inform_winning_big_r", "gamemode/*gm_gen_inform_winning_big_r", 5, false},
    {TcAnnounce::TheyHoldAll, "gamemode/radio/*gm_gen_inform_losing_big_r", "gamemode/*gm_gen_inform_losing_big_r", 5, false},
    {TcAnnounce::WeBleed, "gamemode/radio/*gm_gen_inform_losing_r", "gamemode/*gm_gen_inform_losing_r", 3, false},
    {TcAnnounce::TheyBleed, "gamemode/radio/*gm_gen_inform_winning_r", "gamemode/*gm_gen_inform_winning_r", 3, false},
    {TcAnnounce::Winning, "gamemode/radio/*gm_gen_inform_winning_r", "gamemode/*gm_gen_inform_winning_r", 3, false},
    {TcAnnounce::Losing, "gamemode/radio/*gm_gen_inform_losing_r", "gamemode/*gm_gen_inform_losing_r", 3, false},
    {TcAnnounce::OurTicketsLow, "gamemode/conquest/radio/*gm_conquest_inform_endgame_losing_r", "gamemode/conquest/radio/*gm_conquest_inform_endgame_losing_r", 6, false},
    {TcAnnounce::TheirTicketsLow, "gamemode/conquest/radio/*gm_conquest_inform_endgame_winning_r", "gamemode/conquest/radio/*gm_conquest_inform_endgame_winning_r", 6, false},
    {TcAnnounce::McomArmedByUs, "gamemode/rush/radio/*gm_rush_charge_armed_friendly_r", "gamemode/rush/radio/*gm_rush_charge_armed_friendly_r", 7, false},
    {TcAnnounce::McomArmedByThem, "gamemode/rush/radio/*gm_rush_charge_armed_hostile_r", "gamemode/rush/radio/*gm_rush_charge_armed_hostile_r", 7, false},
    {TcAnnounce::McomDisarmedByUs, "gamemode/rush/radio/*gm_rush_charge_defused_hostile_r", "gamemode/*gm_gen_inform_winning_r", 6, false},
    {TcAnnounce::McomDisarmedByThem, "comrose/radio/*comrose_order_objective_attack_r", "gamemode/rush/radio/*gm_rush_charge_defused_friendly_r", 6, false},
    {TcAnnounce::McomDestroyedByUs, "gamemode/rush/radio/*gm_rush_objective_taken_r", "gamemode/rush/radio/*gm_rush_objective_taken_r", 7, false},
    {TcAnnounce::McomDestroyedByThem, "gamemode/rush/radio/*gm_rush_objective_lost_r", "gamemode/rush/radio/*gm_rush_objective_lost_r", 7, false},
    {TcAnnounce::AdvanceToNextBase, "gamemode/rush/radio/*gm_rush_objectives_taken_r", "gamemode/rush/radio/*gm_rush_objectives_taken_r", 8, false},
    {TcAnnounce::FallBackToNextBase, "gamemode/rush/radio/*gm_rush_objectives_lost_r", "gamemode/rush/radio/*gm_rush_objectives_lost_r", 8, false},
    {TcAnnounce::MoveUp, "gamemode/rush/radio/*gm_rush_move_up_r", "gamemode/rush/radio/*gm_rush_move_up_r", 8, false},
    {TcAnnounce::FallBack, "gamemode/rush/radio/*gm_rush_fall_back_r", "gamemode/rush/radio/*gm_rush_fall_back_r", 8, false},
    {TcAnnounce::OutOfBounds, "@sound/vo/en/mp/autotriggers/inform/radio/vo_us_mp_inform_leaving_area_r", "@sound/vo/en/sp/ai/ru/ru2/vo_ru_ai_ru2_inform_leaving_area", 9, false},
    {TcAnnounce::Victory, "gamemode/radio/*gm_gen_inform_winning_big_r", "gamemode/*gm_gen_inform_winning_big_r", 9, false},
    {TcAnnounce::Defeat, "gamemode/radio/*gm_gen_inform_losing_big_r", "gamemode/*gm_gen_inform_losing_big_r", 9, false},
    {TcAnnounce::TimeRunningOut, "gamemode/conquest/radio/*gm_conquest_inform_endgame_losing_r", "gamemode/conquest/radio/*gm_conquest_inform_endgame_losing_r", 6, false},
    {TcAnnounce::Overtime, "gamemode/rush/radio/*gm_rush_reinforcements_r", "gamemode/rush/radio/*gm_rush_reinforcements_r", 6, false},
    {TcAnnounce::FirstKill, "gamemode/sdm/radio/*gm_sdm_kill_first_r", "gamemode/sdm/radio/*gm_sdm_kill_first_r", 4, false},
    {TcAnnounce::Halfway, "gamemode/sdm/radio/*gm_sdm_kills_halfway_r", "gamemode/sdm/radio/*gm_sdm_kills_halfway_r", 5, false},
    {TcAnnounce::FiveToGo, "gamemode/sdm/radio/*gm_sdm_kills_to_go_5_r", "gamemode/sdm/radio/*gm_sdm_kills_to_go_5_r", 7, false},
    {TcAnnounce::FiveToGoThem, "gamemode/sdm/radio/*gm_sdm_kills_to_go_5_hostile_r", "gamemode/sdm/radio/*gm_sdm_kills_to_go_5_hostile_r", 7, false},
    {TcAnnounce::ThreeToGo, "gamemode/sdm/radio/*gm_sdm_kills_to_go_3_r", "gamemode/sdm/radio/*gm_sdm_kills_to_go_3_r", 7, false},
    {TcAnnounce::TwoToGo, "gamemode/sdm/radio/*gm_sdm_kills_to_go_2_r", "gamemode/sdm/radio/*gm_sdm_kills_to_go_2_r", 7, false},
    {TcAnnounce::OneToGo, "gamemode/sdm/radio/*gm_sdm_kills_to_go_1_r", "gamemode/sdm/radio/*gm_sdm_kills_to_go_1_r", 7, false},
    {TcAnnounce::LeadTaken, "gamemode/tdm/radio/*gm_tdm_lead_taken_r", "gamemode/tdm/radio/*gm_tdm_lead_taken_r", 4, false},
    {TcAnnounce::LeadLost, "gamemode/tdm/radio/*gm_tdm_lead_lost_r", "gamemode/tdm/radio/*gm_tdm_lead_lost_r", 4, false},
    // In Rush the attackers run out of reinforcements.
    {TcAnnounce::OurTicketsLow, "gamemode/rush/radio/*gm_rush_reinforcements_r", "gamemode/rush/radio/*gm_rush_reinforcements_r", 6, true},
};

// TC has one clock of 40 s for all flags that are taken, one for all that come down, and one for the lead.
constexpr double kOrderClock = 40.0;

int clock_of(TcAnnounce a) {
    switch (a) {
    case TcAnnounce::FlagCaptured: return 0;
    case TcAnnounce::FlagLost:
    case TcAnnounce::FlagNeutralized: return 1;
    case TcAnnounce::LeadTaken:
    case TcAnnounce::LeadLost: return 2;
    default: return -1;
    }
}

bool counts_down(uint32_t line) {
    return line >= static_cast<uint32_t>(TcAnnounce::FiveToGo) && line <= static_cast<uint32_t>(TcAnnounce::OneToGo);
}

int rank_of(TcAnnounce a) {
    for (const Order& o : kOrderLines) if (o.line == a) return o.rank;
    return 0;
}

const Line* line_of(TcVoice v) {
    for (const Line& l : kVoiceLines) if (l.line == v) return &l;
    return nullptr;
}

} // namespace

TcVoices::TcVoices(const TcSoundLibrary& lib, TcSoundStore& store, TcSoundRuntime& runtime, uint32_t seed)
    : lib_(lib), store_(store), rt_(runtime), rng_(seed) {
    talk_ = lib_.Find("sound/vo/vo_talk_mp");
    talk_self_ = lib_.Find("sound/vo/vo_talk_self");
    radio_ = lib_.Find("sound/vo/vo_radio_mp");
    radio_self_ = lib_.Find("sound/vo/vo_radio_mp_self");
    scream_ = lib_.Find("sound/character/death_screams/us/death_screams_us");
    static_assert(static_cast<size_t>(Clock::Count) == kClocks);
    for (auto& a : heard_) a.fill(-100.0);
    clocks_.fill(-100.0);
    order_clocks_.fill(-100.0);

    const std::array<std::string, 2> folder = {"sound/vo/en/mp/", "sound/vo/common/ru/"};
    const std::array<std::string, 2> prefix = {"vo_us_mp_", "vo_ru_mp_"};
    const auto add = [&](Waves& to, const std::string& name) {
        const int32_t a = lib_.Find(name);
        if (a >= 0 && lib_.assets[static_cast<size_t>(a)].kind == TcSoundAsset::Wave) to.push_back(lib_.assets[static_cast<size_t>(a)].index);
    };
    const auto each = [](const char* list, auto&& fn) {
        std::string word;
        for (const char* c = list;; ++c) {
            if (*c != ' ' && *c != '\0') { word += *c; continue; }
            if (!word.empty()) fn(word);
            word.clear();
            if (*c == '\0') break;
        }
    };
    const auto put = [](std::string word, const std::string& with) {
        const size_t star = word.find('*');
        if (star != std::string::npos) word.replace(star, 1u, with);
        return word;
    };
    for (const Line& l : kVoiceLines) {
        const size_t i = static_cast<size_t>(l.line);
        for (size_t side = 0; side < 2u; ++side) {
            each(l.shout, [&](const std::string& w) { add(shout_[i][side], folder[side] + put(w, prefix[side])); });
            each(l.radio, [&](const std::string& w) { add(over_radio_[i][side], folder[side] + put(w, prefix[side])); });
            each(l.self, [&](const std::string& w) {
                const size_t slash = w.rfind('/');
                if (side == 0u) {
                    add(self_[i][0], "sound/vo/en/mp/self/" + put(w, "vo_us_mp_self_"));
                } else {
                    const std::string at = "sound/vo/en/mp/self/" + w.substr(0, slash) + "/ru" + w.substr(slash);
                    add(self_[i][1], put(at, "vo_us_mp_self_ru_"));
                    add(self_[i][1], put(at, "vo_ru_mp_self_"));
                }
            });
        }
    }
    for (const Order& o : kOrderLines) {
        const size_t i = static_cast<size_t>(o.line);
        for (size_t side = 0; side < 2u; ++side) {
            each(side == 0u ? o.us : o.ru, [&](const std::string& w) {
                add((o.rush ? orders_rush_ : orders_)[i][side], w[0] == '@' ? w.substr(1u) : folder[side] + put(w, prefix[side]));
            });
        }
    }
}

int32_t TcVoices::variation(int32_t wave) {
    const size_t n = lib_.waves[static_cast<size_t>(wave)].variations.size();
    if (n <= 1u) return 0;
    // One of those heard least so far.
    std::vector<uint8_t>& used = used_[wave];
    used.resize(n, 0u);
    const uint8_t low = *std::min_element(used.begin(), used.end());
    size_t count = 0;
    for (const uint8_t u : used) count += u == low;
    size_t pick = rng_() % count;
    for (size_t i = 0; i < n; ++i) {
        if (used[i] != low || pick-- != 0u) continue;
        if (++used[i] == 255u) std::fill(used.begin(), used.end(), uint8_t(0));
        return static_cast<int32_t>(i);
    }
    return 0;
}

int32_t TcVoices::choose(const Waves& w) {
    // Recordings with more variations are used more often.
    size_t total = 0;
    for (const int32_t i : w) total += lib_.waves[static_cast<size_t>(i)].variations.size();
    if (total == 0u) return -1;
    size_t pick = rng_() % total;
    for (const int32_t i : w) {
        const size_t n = lib_.waves[static_cast<size_t>(i)].variations.size();
        if (pick < n) return i;
        pick -= n;
    }
    return w.front();
}

float TcVoices::seconds(int32_t wave, int32_t variation) const {
    const TcSoundWave& w = lib_.waves[static_cast<size_t>(wave)];
    const TcSoundVariation& v = w.variations[static_cast<size_t>(variation)];
    float s = 0.0f;
    for (uint32_t k = 0; k < v.segment_count; ++k) s += w.segments[v.segment + k].seconds;
    return s;
}

uint32_t TcVoices::transmit(int32_t patch, int32_t wave, int32_t var, float pitch, float* length) {
    if (patch < 0) return 0u;
    const float s = seconds(wave, var) / std::max(0.5f, pitch);
    if (length) *length = s;
    TcPlay p;
    p.asset = patch;
    p.at_ears = true;
    p.wave = wave;
    p.variation = var;
    p.pitch = pitch;
    p.event = kStart;
    p.tag = kRadioTag;
    const uint32_t h = rt_.Start(p);
    // The radio's own noise goes on until it is told that the message is over.
    rt_.Raise(h, kStop, s + 0.05f);
    return h;
}

bool TcVoices::HasLine(TcVoice line, uint8_t team, bool by_player, bool radio) const {
    const size_t i = static_cast<size_t>(line), side = team == 2u ? 1u : 0u;
    if (i >= kLines) return false;
    if (line == TcVoice::Death) return !by_player && scream_ >= 0;
    if (by_player) return !self_[i][side].empty();
    return !shout_[i][side].empty() || (radio && !over_radio_[i][side].empty());
}

bool TcVoices::HasAnnouncement(TcAnnounce line, uint8_t team, bool rush) const {
    const size_t i = static_cast<size_t>(line), side = team == 2u ? 1u : 0u;
    return i < kOrders && ((rush && !orders_rush_[i][side].empty()) || !orders_[i][side].empty());
}

bool TcVoices::Talking(int32_t soldier) const { return talking_.count(soldier) != 0u; }

bool TcVoices::Say(const TcVoiceEvent& e, float distance, float occlusion) {
    const size_t i = static_cast<size_t>(e.line), side = e.team == 2u ? 1u : 0u;
    if (i >= kLines) return false;
    const bool death = e.line == TcVoice::Death;
    const Line* line = line_of(e.line);
    if (!line) return false;
    // A shout does not reach far through a battle.
    const float reach = e.radio || e.by_player ? 1.0e9f : death ? 60.0f : 75.0f;
    if (distance > reach) return false;

    const auto now_talking = talking_.find(e.soldier);
    if (now_talking != talking_.end() && e.soldier >= 0 && line->rank <= now_talking->second.rank + (death ? -1 : 0)) return false;
    const uint64_t key = (static_cast<uint64_t>(static_cast<uint32_t>(e.soldier)) << 8) | i;
    if (e.soldier >= 0 || e.by_player) {
        const auto s = said_.find(key);
        if (s != said_.end() && now_ - s->second < line->again) return false;
    }
    if (!e.by_player && now_ - heard_[i][side] < line->gap) return false;
    double& clock = clocks_[static_cast<size_t>(line->clock)];
    if (!e.by_player && line->clock != Clock::None && now_ - clock < seconds_between(line->clock, e.radio)) return false;
    if (!e.by_player && line->percent < 100 && static_cast<int>(rng_() % 100u) >= line->percent) return false;
    if (!e.by_player && !e.radio) {
        // The nearest few are heard; a more urgent or much nearer voice takes the place of the farthest.
        const int limit = death ? 7 : 5;
        int count = 0;
        const Talk* far_one = nullptr;
        int32_t far_soldier = -1;
        for (const auto& [soldier, t] : talking_) {
            if (!t.near_line) continue;
            ++count;
            if (!far_one || t.distance > far_one->distance) { far_one = &t; far_soldier = soldier; }
        }
        if (count >= limit) {
            if (!far_one || (distance > far_one->distance * 0.6f && line->rank <= far_one->rank)) return false;
            rt_.Kill(far_one->handle, 0.12f);
            talking_.erase(far_soldier);
        }
    }

    Talk t;
    t.rank = line->rank;
    t.distance = distance;
    float length = 1.0f;
    // Every soldier's voice is a little higher or lower than the next one's.
    const float pitch = e.by_player ? 1.0f : 0.945f + 0.0367f * static_cast<float>((e.voice + 1u) % 4u);
    if (death) {
        if (e.by_player || scream_ < 0) return false;
        TcPlay p;
        p.asset = scream_;
        p.pos = {e.pos.x, e.pos.y + 1.3f, e.pos.z};
        p.occlusion = occlusion;
        p.pitch = pitch;
        p.tag = kVoiceTag;
        t.handle = rt_.Start(p);
        t.near_line = true;
        length = 1.3f;
    } else if (e.by_player) {
        const Waves& own = self_[i][side];
        const int32_t w = choose(own);
        if (w < 0) return false;
        const int32_t v = variation(w);
        length = seconds(w, v);
        TcPlay p;
        p.asset = talk_self_;
        p.at_ears = true;
        p.wave = w;
        p.variation = v;
        p.event = kStart;
        p.tag = kVoiceTag;
        t.handle = rt_.Start(p);
    } else if (e.radio) {
        const Waves& r = over_radio_[i][side].empty() ? shout_[i][side] : over_radio_[i][side];
        const int32_t w = choose(r);
        if (w < 0 || now_ < radio_free_) return false;
        t.handle = transmit(radio_, w, variation(w), pitch, &length);
        radio_free_ = now_ + length + 0.3;
    } else {
        const int32_t w = choose(shout_[i][side]);
        if (w < 0) return false;
        const int32_t v = variation(w);
        length = seconds(w, v) / pitch;
        TcPlay p;
        p.asset = talk_;
        p.pos = {e.pos.x, e.pos.y + 1.55f, e.pos.z};
        p.occlusion = occlusion;
        p.pitch = pitch;
        p.wave = w;
        p.variation = v;
        p.event = kStart;
        p.tag = kVoiceTag;
        t.handle = rt_.Start(p);
        t.near_line = true;
    }
    if (t.handle == 0u) return false;
    if (now_talking != talking_.end()) rt_.Kill(now_talking->second.handle, 0.04f);
    t.until = now_ + length + 0.15;
    talking_[e.soldier] = t;
    said_[key] = now_;
    if (!e.by_player) heard_[i][side] = clock = now_;
    return true;
}

void TcVoices::Move(int32_t soldier, const Vec3& pos) {
    const auto t = talking_.find(soldier);
    if (t != talking_.end() && t->second.near_line) rt_.Move(t->second.handle, {pos.x, pos.y + 1.55f, pos.z}, {});
}

void TcVoices::Announce(const TcAnnounceEvent& e, uint8_t own_team, bool rush) {
    const size_t i = static_cast<size_t>(e.line), side = own_team == 2u ? 1u : 0u;
    if (i >= kOrders || e.team != own_team) return;
    const Waves& w = rush && !orders_rush_[i][side].empty() ? orders_rush_[i][side] : orders_[i][side];
    if (w.empty()) return;
    const uint32_t key = static_cast<uint32_t>(i) * 16u + static_cast<uint32_t>(e.arg + 1);
    const auto before = announced_.find(key);
    if (before != announced_.end() && now_ - before->second < 6.0) return;
    if (const int c = clock_of(e.line); c >= 0) {
        double& last = order_clocks_[static_cast<size_t>(c)];
        if (now_ - last < kOrderClock) return;
        last = now_;
    }
    announced_[key] = now_;
    // Of the kills that are left only the latest number is worth saying.
    if (counts_down(static_cast<uint32_t>(i))) std::erase_if(queue_, [](const Radio& r) { return counts_down(r.key / 16u); });
    const int rank = rank_of(e.line);
    Radio r;
    r.wave = choose(w);
    r.rank = rank;
    r.expires = now_ + (rank >= 7 ? 14.0 : 7.0);
    r.key = key;
    auto at = queue_.end();
    while (at != queue_.begin() && std::prev(at)->rank < rank) --at;
    queue_.insert(at, r);
    while (queue_.size() > 4u) queue_.pop_back();
}

void TcVoices::Update(float dt) {
    now_ += dt;
    for (auto it = talking_.begin(); it != talking_.end();) it = it->second.until < now_ ? talking_.erase(it) : std::next(it);
    if (said_.size() > 4096u) {
        for (auto it = said_.begin(); it != said_.end();) it = now_ - it->second > 25.0 ? said_.erase(it) : std::next(it);
    }
    while (!queue_.empty() && now_ >= radio_free_) {
        const Radio r = queue_.front();
        queue_.pop_front();
        if (r.expires < now_) continue;
        float length = 0.0f;
        transmit(radio_, r.wave, variation(r.wave), 1.0f, &length);
        radio_free_ = now_ + length + 0.45;
    }
}

void TcVoices::Reset() {
    rt_.StopTagged(kVoiceTag);
    rt_.StopTagged(kRadioTag);
    talking_.clear();
    said_.clear();
    announced_.clear();
    queue_.clear();
    for (auto& a : heard_) a.fill(-100.0);
    clocks_.fill(-100.0);
    order_clocks_.fill(-100.0);
    radio_free_ = now_;
}

} // namespace turncoat::audio

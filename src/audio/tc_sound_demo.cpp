#include "tc_sound_demo.h"

#include "../assets/tc_sound_library.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ostream>

namespace turncoat::audio {

namespace {

struct Stage {
    float t0, t1;                   // this frame, within the part
    RenderFrameData& f;
    Vec3 fwd, right;

    // True in the frame in which `t` falls.
    bool At(float t) const { return t >= t0 && t < t1; }
    // The place `ahead` metres in front and `side` metres to the right of the camera.
    Vec3 Place(float ahead, float side, float up = 0.0f) const {
        const Vec3& c = f.camera_pos;
        return {c.x + fwd.x * ahead + right.x * side, c.y + up, c.z + fwd.z * ahead + right.z * side};
    }
    void Shot(PrimaryWeaponId w, uint8_t team, Vec3 pos, int32_t who, bool silenced = false, uint8_t held = 0u, Vec3 dir = {0, 1, 0}) {
        TcShotEvent s;
        s.pos = pos;
        s.dir = dir;
        s.soldier = who;
        s.team = team;
        s.weapon = static_cast<uint8_t>(w);
        s.held = held;
        s.silenced = silenced;
        f.shots.push_back(s);
    }
    void Burst(float start, int shots, float rpm, PrimaryWeaponId w, uint8_t team, Vec3 pos, int32_t who, bool silenced = false) {
        for (int i = 0; i < shots; ++i) if (At(start + static_cast<float>(i) * 60.0f / rpm)) Shot(w, team, pos, who, silenced);
    }
    AudioEvent& Event(SoundEventType type, const char* name, bool own = true) {
        AudioEvent e;
        e.type = type;
        e.sound_name = name;
        e.pos = f.camera_pos;
        e.is_player = own;
        e.team = f.hud.player_team;
        f.audio_events.push_back(e);
        return f.audio_events.back();
    }
    void Own(float start, int shots, float rpm, PrimaryWeaponId w, BarrelAttachment barrel = BarrelAttachment::Standard) {
        for (int i = 0; i < shots; ++i) {
            if (!At(start + static_cast<float>(i) * 60.0f / rpm)) continue;
            const bool quiet = barrel == BarrelAttachment::Suppressor;
            AudioEvent& e = Event(quiet ? SoundEventType::CustomSound : SoundEventType::RifleShot, quiet ? "rifle_suppressed" : "");
            e.primary_weapon_id = static_cast<uint8_t>(w);
            e.barrel = static_cast<uint8_t>(barrel);
            e.silenced = quiet ? 1u : 0u;
        }
    }
};

struct PartDef {
    const char* name;
    float seconds;
};
enum Which : size_t { OwnGuns, OtherGuns, Impacts, Flybys, Explosions, Breaking, Steps, Grenade, VoicesUs, VoicesRu, Announcer, Rush, Interface, Hearing, Music };
constexpr PartDef kParts[] = {
    {"own", 19.0f}, {"guns", 19.0f}, {"impacts", 13.0f}, {"flybys", 6.0f}, {"explosions", 15.0f}, {"breaking", 16.0f}, {"steps", 22.0f},
    {"grenade", 5.0f}, {"voices_us", 85.0f}, {"voices_ru", 85.0f}, {"announcer", 138.0f}, {"rush", 14.0f}, {"interface", 17.0f}, {"hearing", 22.0f}, {"music", 50.0f}};

} // namespace

std::vector<std::string> TcSoundDemo::Parts() {
    std::vector<std::string> n;
    for (const PartDef& p : kParts) n.emplace_back(p.name);
    return n;
}

TcSoundDemo::TcSoundDemo(const assets::TcSoundLibrary& lib, const std::string& part) : lib_(lib) {
    for (size_t i = 0; i < std::size(kParts); ++i) if (part.empty() || part == "all" || part == kParts[i].name) order_.push_back(i);
}

void TcSoundDemo::Step(float dt, RenderFrameData& f) {
    if (wait_ > 0.0f) {
        wait_ -= dt;
        part_.clear();
        return;
    }
    if (at_ >= order_.size()) {
        part_.clear();
        return;
    }
    const size_t which = order_[at_];
    part_ = kParts[which].name;
    Stage s{t_, t_ + dt, f, {}, {}};
    const float flat = std::sqrt(f.camera_fwd.x * f.camera_fwd.x + f.camera_fwd.z * f.camera_fwd.z);
    s.fwd = flat > 0.01f ? Vec3{f.camera_fwd.x / flat, 0.0f, f.camera_fwd.z / flat} : Vec3{0, 0, 1};
    s.right = {s.fwd.z, 0.0f, -s.fwd.x};
    PlayerHudState& h = f.hud;
    h.player_alive = true;

    switch (which) {
        case OwnGuns: {
            h.primary_weapon_id = static_cast<uint8_t>(PrimaryWeaponId::M16A3);
            s.Own(0.1f, 10, 800.0f, PrimaryWeaponId::M16A3);
            s.Own(2.5f, 3, 180.0f, PrimaryWeaponId::M16A3);
            s.Own(5.0f, 8, 800.0f, PrimaryWeaponId::M16A3, BarrelAttachment::Suppressor);
            s.Own(7.0f, 8, 800.0f, PrimaryWeaponId::M16A3, BarrelAttachment::HeavyBarrel);
            if (s.At(9.0f)) {
                AudioEvent& e = s.Event(SoundEventType::CustomSound, "reload");
                e.primary_weapon_id = h.primary_weapon_id;
                e.is_reload_empty = 1u;
            }
            for (int i = 0; i < 3; ++i) if (s.At(12.5f + 0.25f * static_cast<float>(i))) s.Event(SoundEventType::CustomSound, "pistol_m9");
            if (s.At(14.5f)) s.Event(SoundEventType::SniperShot, "").primary_weapon_id = static_cast<uint8_t>(PrimaryWeaponId::M98B);
            if (s.At(15.0f)) s.Event(SoundEventType::CustomSound, "sniper_bolt");
            if (s.At(17.0f)) s.Event(SoundEventType::CustomSound, "knife_slash");
            break;
        }
        case OtherGuns:
            s.Burst(0.1f, 8, 650.0f, PrimaryWeaponId::Ak74m, 2u, s.Place(8.0f, 3.0f), 1);
            s.Burst(2.5f, 8, 650.0f, PrimaryWeaponId::Ak74m, 2u, s.Place(25.0f, -8.0f), 2);
            s.Burst(5.0f, 8, 650.0f, PrimaryWeaponId::Ak74m, 2u, s.Place(55.0f, 10.0f), 3);
            s.Burst(7.5f, 8, 650.0f, PrimaryWeaponId::Ak74m, 2u, s.Place(150.0f, 0.0f), 4);
            s.Burst(10.0f, 8, 800.0f, PrimaryWeaponId::M16A3, 1u, s.Place(20.0f, 8.0f), 5, true);
            if (s.At(12.0f)) s.Shot(PrimaryWeaponId::Sv98, 2u, s.Place(60.0f, 5.0f), 6);
            s.Burst(14.0f, 12, 800.0f, PrimaryWeaponId::M249, 1u, s.Place(12.0f, -9.0f), 7);
            if (s.At(16.5f)) s.Shot(PrimaryWeaponId::KitDefault, 2u, s.Place(30.0f, -12.0f), 8, false, 2u, s.right);
            break;
        case Impacts:
            for (int i = 0; i < static_cast<int>(TcSurface::Count); ++i) {
                if (!s.At(0.1f + 0.35f * static_cast<float>(i))) continue;
                TcImpactEvent e;
                e.pos = s.Place(5.0f, (i & 1) ? 1.5f : -1.5f);
                e.surface = static_cast<TcSurface>(i);
                f.impacts.push_back(e);
            }
            for (int i = 1; i <= static_cast<int>(TcImpactKind::Exit); ++i) {
                if (!s.At(9.0f + 0.5f * static_cast<float>(i))) continue;
                TcImpactEvent e;
                e.pos = s.Place(5.0f, 0.0f);
                e.surface = i == static_cast<int>(TcImpactKind::Knife) ? TcSurface::Flesh : TcSurface::MetalThin;
                e.kind = static_cast<TcImpactKind>(i);
                f.impacts.push_back(e);
            }
            break;
        case Flybys: {
            const Vec3 back{-s.fwd.x, 0.0f, -s.fwd.z};
            for (int i = 0; i < 8; ++i) {
                if (!s.At(0.2f + 0.6f * static_cast<float>(i))) continue;
                s.Shot(i >= 5 ? PrimaryWeaponId::Sv98 : PrimaryWeaponId::Ak74m, 2u, s.Place(60.0f, (i & 1) ? 1.5f : -2.0f), 20 + i, false, 0u, back);
            }
            break;
        }
        case Explosions: {
            const float far_off[] = {70.0f, 30.0f, 12.0f, 4.0f};
            for (int i = 0; i < 4; ++i) {
                if (!s.At(0.2f + 3.2f * static_cast<float>(i))) continue;
                AudioEvent& e = s.Event(SoundEventType::Explosion, "", false);
                e.pos = s.Place(far_off[i], 2.0f);
            }
            break;
        }
        case Breaking: {
            // What the level's breakable things sound like, each sound once.
            std::vector<int32_t> done;
            for (const auto& [name, asset] : lib_.carriers) {
                if (done.size() >= 30u) break;
                if (std::string_view(lib_.AssetName(asset)).find("sound/destruction/") == std::string_view::npos || std::find(done.begin(), done.end(), asset) != done.end()) continue;
                const size_t n = done.size();
                if (s.At(0.2f + 0.5f * static_cast<float>(n))) f.named_sounds.push_back({name, s.Place(6.0f, (n & 1u) ? 3.0f : -3.0f), 1.0f});
                done.push_back(asset);
            }
            break;
        }
        case Steps: {
            const TcSurface on[] = {TcSurface::Concrete, TcSurface::Grass, TcSurface::Gravel, TcSurface::Metal, TcSurface::Wood, TcSurface::Water, TcSurface::Glass, TcSurface::Dirt};
            for (int i = 0; i < 32; ++i) {
                if (s.At(0.1f + 0.35f * static_cast<float>(i))) s.Event(SoundEventType::CustomSound, "step_concrete").tc_surface = static_cast<uint8_t>(on[i / 4]);
            }
            // Somebody walks past from the left to the right, then runs back.
            if (t_ > 12.0f) {
                const float speed = t_ < 17.0f ? 2.6f : 6.2f;
                const float x = t_ < 17.0f ? -6.5f + (t_ - 12.0f) * speed : 6.5f - (t_ - 17.0f) * speed;
                phase_ += dt * speed * 2.3f;
                SoldierInstance b{};
                b.pos = s.Place(3.0f, x, -1.6f);
                b.team_and_flags = 2u;
                b.anim_phase = phase_;
                f.soldiers.push_back(b);
            }
            break;
        }
        case Grenade: {
            if (s.At(0.05f)) s.Event(SoundEventType::GrenadeThrow, "");
            if (t_ < 0.3f) {
                grenade_ = s.Place(1.0f, 0.3f);
                grenade_vel_ = {s.fwd.x * 6.0f, 3.0f, s.fwd.z * 6.0f};
            } else if (t_ < 3.2f) {
                const float floor = f.camera_pos.y - 1.6f;
                grenade_vel_.y -= 9.8f * dt;
                grenade_ = {grenade_.x + grenade_vel_.x * dt, grenade_.y + grenade_vel_.y * dt, grenade_.z + grenade_vel_.z * dt};
                if (grenade_.y < floor) {
                    grenade_.y = floor;
                    grenade_vel_ = {grenade_vel_.x * 0.55f, -grenade_vel_.y * 0.4f, grenade_vel_.z * 0.55f};
                }
                f.active_grenades.push_back(grenade_);
            }
            if (s.At(3.2f)) s.Event(SoundEventType::Explosion, "", false).pos = grenade_;
            break;
        }
        case VoicesUs:
        case VoicesRu:
            for (int k = 0; k < static_cast<int>(TcVoice::Count); ++k) {
                if (!s.At(0.1f + 2.0f * static_cast<float>(k))) continue;
                const int i = (k * 17) % static_cast<int>(TcVoice::Count); // lines of one kind have to wait for each other
                TcVoiceEvent v;
                v.line = static_cast<TcVoice>(i);
                v.team = which == VoicesUs ? 1u : 2u;
                v.voice = static_cast<uint8_t>(i & 3);
                v.soldier = 1000 + i;
                v.pos = s.Place(5.0f, (i & 1) ? 2.0f : -2.0f, -0.2f);
                v.radio = i % 5 == 4;
                f.voices.push_back(v);
            }
            break;
        case Announcer:
            for (int k = 0; k < static_cast<int>(TcAnnounce::Count); ++k) {
                if (!s.At(0.1f + 3.5f * static_cast<float>(k))) continue;
                const int i = (k * 14) % static_cast<int>(TcAnnounce::Count);
                TcAnnounceEvent a;
                a.line = static_cast<TcAnnounce>(i);
                a.team = h.player_team;
                a.arg = static_cast<int8_t>(i % 3);
                f.announcements.push_back(a);
            }
            break;
        case Rush: {
            h.rush_active = true;
            h.rush_sector = 0u;
            h.rush_mcom_count = 1u;
            RushMcomState m{};
            m.pos = s.Place(4.0f, 1.0f, -1.6f);
            if (t_ > 2.0f && t_ < 4.5f) m.arm_progress = (t_ - 2.0f) / 2.5f;
            if (t_ >= 4.5f) m.state = 1u;
            if (t_ > 8.0f && t_ < 10.0f) m.defuse_progress = (t_ - 8.0f) / 5.0f;
            if (t_ >= 12.0f) m.state = 2u;
            h.rush_mcoms[0] = m;
            break;
        }
        case Interface: {
            if (t_ < 6.0f) {
                h.tc.capture_state = TcCaptureState::Capturing;
                h.tc.capture_friends = t_ < 3.0f ? 1 : 4;
                h.tc.capture01 = t_ / 6.0f;
            } else {
                h.tc.capture_state = t_ < 6.5f ? TcCaptureState::Held : TcCaptureState::None;
            }
            if (s.At(8.0f)) s.Event(SoundEventType::KillConfirm, "");
            if (s.At(9.5f)) s.Event(SoundEventType::HeadshotKill, "");
            h.tc.reward = {};
            if (t_ > 11.0f) { // a ribbon, a promotion, a medal
                const int i = std::min(2, static_cast<int>((t_ - 11.0f) / 2.0f));
                h.tc.reward.number = static_cast<uint32_t>(i + 1);
                h.tc.reward.look = static_cast<TcRewardLook>(i);
                h.tc.reward.age_sec = t_ - 11.0f - 2.0f * static_cast<float>(i);
            }
            break;
        }
        case Hearing:
            // A steady gun to hear the difference on.
            for (int i = 0; i < 40; ++i) s.Burst(0.2f + 0.55f * static_cast<float>(i), 3, 650.0f, PrimaryWeaponId::Ak74m, 2u, s.Place(18.0f, 4.0f), 40);
            h.max_hp = 100.0f;
            h.hp = t_ > 4.0f && t_ < 8.0f ? 12.0f : 100.0f;
            h.suppression = t_ > 9.0f && t_ < 13.0f ? 1.0f : 0.0f;
            if (t_ > 15.0f && t_ < 19.0f) {
                h.player_alive = false;
                h.tc.active = true;
                h.tc.life = TcLifeState::ManDown;
            }
            break;
        case Music:
            h.rush_active = false;
            h.tc.active = true;
            h.tc.tickets_max = 100;
            h.tc.tickets[1] = 40;
            h.tc.tickets[2] = t_ < 12.0f ? 16 : t_ < 24.0f ? 9 : t_ < 36.0f ? 3 : 0;
            if (t_ > 36.0f) {
                h.round_over = true;
                h.winner_team = 1u;
            }
            break;
        default: break;
    }
    t_ += dt;
    if (t_ >= kParts[which].seconds) {
        t_ = 0.0f;
        wait_ = 1.5f;
        ++at_;
    }
}

void LogTcReports(std::ostream& log, double now, const assets::TcSoundLibrary& lib, const RenderFrameData& f) {
    char line[320];
    const auto away = [&](const Vec3& p) {
        const Vec3 d{p.x - f.camera_pos.x, p.y - f.camera_pos.y, p.z - f.camera_pos.z};
        return std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
    };
    const auto put = [&] { log << line; };
    const auto asset_of = [&](uint32_t name) {
        int32_t a = lib.FindHash(name);
        for (const auto& [n, c] : lib.carriers) if (a < 0 && n == name) a = c;
        return a;
    };
    for (const AudioEvent& e : f.audio_events) {
        std::snprintf(line, sizeof(line), "%9.3f > event %u '%s' own=%d gun=%u gadget=%u team=%u empty=%u surface=%u volume=%.2f %.1f m\n", now,
                      static_cast<uint32_t>(e.type), e.sound_name.c_str(), e.is_player ? 1 : 0, e.primary_weapon_id, e.gadget_id, e.team, e.is_reload_empty,
                      e.tc_surface, e.volume, away(e.pos));
        put();
    }
    for (const TcNamedSound& n : f.named_sounds) {
        const int32_t a = asset_of(n.sound);
        std::snprintf(line, sizeof(line), "%9.3f > named %08x %s volume=%.2f %.1f m\n", now, n.sound, a >= 0 ? lib.AssetName(a) : "-", n.volume, away(n.pos));
        put();
    }
    for (const TcFxEvent& e : f.fx_events) {
        const int32_t a = asset_of(e.fx);
        std::snprintf(line, sizeof(line), "%9.3f > effect %08x %s %.1f m\n", now, e.fx, a >= 0 ? lib.AssetName(a) : "-", away(e.pos));
        put();
    }
    for (const TcImpactEvent& e : f.impacts) {
        std::snprintf(line, sizeof(line), "%9.3f > impact surface=%u kind=%u own=%d %.1f m\n", now, static_cast<uint32_t>(e.surface), static_cast<uint32_t>(e.kind),
                      e.by_player ? 1 : 0, away(e.pos));
        put();
    }
    for (const TcShotEvent& s : f.shots) {
        std::snprintf(line, sizeof(line), "%9.3f > shot by=%d team=%u gun=%u held=%u silenced=%d own=%d at %.0f/%.0f/%.0f %.1f m\n", now, s.soldier, s.team, s.weapon, s.held,
                      s.silenced ? 1 : 0, s.by_player ? 1 : 0, s.pos.x, s.pos.y, s.pos.z, away(s.pos));
        put();
    }
    for (const TcVoiceEvent& v : f.voices) {
        std::snprintf(line, sizeof(line), "%9.3f > voice %u team=%u voice=%u by=%d own=%d radio=%d %.1f m\n", now, static_cast<uint32_t>(v.line), v.team, v.voice,
                      v.soldier, v.by_player ? 1 : 0, v.radio ? 1 : 0, away(v.pos));
        put();
    }
    for (const TcAnnounceEvent& a : f.announcements) {
        std::snprintf(line, sizeof(line), "%9.3f > announce %u team=%u arg=%d\n", now, static_cast<uint32_t>(a.line), a.team, a.arg);
        put();
    }
}

} // namespace turncoat::audio

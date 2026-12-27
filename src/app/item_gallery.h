#pragma once

// --gallery <folder>:<what>: one picture after the other of the TC items in the player's own hands, from the hip and aimed.
//   what = guns | sidearms | gadgets | sights=<gun> | slot2=<gun> | slot3=<gun>
//          soldiers[=<n>]: the camera beside one soldier after the other, to see what they carry
//          down[=<n>]: the player's own body: waits until they are shot, then n pictures
//          moves=<gun>[/<n>] | moves=sidearm[/<n>] | moves=gadget1[/<n>]: a shot and a reload in small steps with the loadout of the
//          command line, the reload every n pictures
// The player is deployed again for every item, so everything goes the way it does in a match.

#include "../core/types.h"
#include "../sim/kit_loadout.h"

#include <cstdint>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

namespace turncoat {

class ItemGallery {
public:
    // Fills the list; `base` is the deployment that every picture starts from.
    void Start(const std::string& text, const DeployRequest& base) {
        const size_t colon = text.rfind(':');
        folder_ = text.substr(0, colon);
        std::string what = colon == std::string::npos ? "guns" : text.substr(colon + 1u);
        std::string gun = "m416";
        if (const size_t eq = what.find('='); eq != std::string::npos) { gun = what.substr(eq + 1u); what = what.substr(0, eq); }
        base_ = base;
        std::error_code ec;
        std::filesystem::create_directories(folder_, ec);
        if (what == "guns") {
            for (uint32_t i = 1u; i < static_cast<uint32_t>(PrimaryWeaponId::Count); ++i) Gun(static_cast<PrimaryWeaponId>(i), kTcPrimaries[i].ini, [](KitLoadoutSelection&) {});
        } else if (what == "sidearms") {
            for (uint8_t i = 1u; i < kTcSidearmCount; ++i) Add(kTcSidearms[i].ini, 2, [i](KitLoadoutSelection& s) { s.sidearm_id = i; }, [i](const KitLoadoutSelection& s) { return s.sidearm_id == i; });
        } else if (what == "gadgets") {
            for (uint32_t i = 1u; i < static_cast<uint32_t>(KitGadgetId::Count); ++i) {
                const auto id = static_cast<KitGadgetId>(i);
                const std::string name = "gadget" + std::to_string(i);
                if (!Add(name, 3, [id](KitLoadoutSelection& s) { s.gadget1 = id; }, [id](const KitLoadoutSelection& s) { return s.gadget1 == id; })) {
                    Add(name, 4, [id](KitLoadoutSelection& s) { s.gadget2 = id; }, [id](const KitLoadoutSelection& s) { return s.gadget2 == id; });
                }
            }
            Add("grenade", 5, [](KitLoadoutSelection&) {}, [](const KitLoadoutSelection&) { return true; });
            Add("knife", 6, [](KitLoadoutSelection&) {}, [](const KitLoadoutSelection&) { return true; });
        } else if (what == "down") {
            const uint32_t n = static_cast<uint32_t>(std::max(1, std::atoi(gun.c_str())));
            for (uint32_t i = 0u; i < n; ++i) {
                char name[24];
                std::snprintf(name, sizeof(name), "down%02u", i);
                list_.push_back({ name, base_, kDown, 0u });
            }
        } else if (what == "soldiers") {
            const uint32_t n = static_cast<uint32_t>(std::max(1, std::atoi(gun.c_str())));
            for (uint32_t i = 0u; i < n; ++i) {
                char name[24];
                std::snprintf(name, sizeof(name), "soldier%02u", i);
                list_.push_back({ name, base_, 0, 0u });
            }
        } else if (what == "moves") {
            uint32_t every = 14u;
            if (const size_t bar = gun.find('/'); bar != std::string::npos) { every = static_cast<uint32_t>(std::max(1, std::atoi(gun.c_str() + bar + 1u))); gun = gun.substr(0, bar); }
            const PrimaryWeaponId id = ParsePrimaryWeaponIdIni(gun);
            const int32_t slot = gun == "sidearm" ? 2 : gun == "gadget1" ? 3 : gun == "gadget2" ? 4 : 1;
            if (slot != 1) list_.push_back({ gun, base_, slot, 0u });
            else Add(gun, slot, [&](KitLoadoutSelection& s) { s.primary_weapon_id = static_cast<uint16_t>(id); },
                [&](const KitLoadoutSelection& s) { return s.primary_weapon_id == static_cast<uint16_t>(id); });
            if (!list_.empty()) list_.back().every = every;
        } else {
            const PrimaryWeaponId id = ParsePrimaryWeaponIdIni(gun);
            const auto& parts = assets::TcGun(id).parts;
            if (what == "sights") {
                for (size_t o = 0u; o < parts.optic.size(); ++o) {
                    if (o != 0u && parts.optic[o].empty()) continue;
                    Gun(id, gun + "_sight" + std::to_string(o), [o](KitLoadoutSelection& s) { s.optic = static_cast<OpticAttachment>(o); });
                }
            } else if (what == "slot2") {
                for (size_t o = 0u; o < parts.slot2.size(); ++o) {
                    if (o != 0u && parts.slot2[o].empty()) continue;
                    Gun(id, gun + "_two" + std::to_string(o), [o](KitLoadoutSelection& s) { s.underbarrel = static_cast<UnderbarrelAttachment>(o); });
                }
            } else {
                for (size_t o = 0u; o < parts.slot3.size(); ++o) {
                    if (o != 0u && parts.slot3[o].empty()) continue;
                    Gun(id, gun + "_three" + std::to_string(o), [o](KitLoadoutSelection& s) { s.barrel = static_cast<BarrelAttachment>(o); });
                }
            }
        }
        std::printf("[Turncoat] Gallery: %zu items into %s\n", list_.size(), folder_.c_str());
    }

    bool Active() const { return at_ < list_.size(); }
    void Again() { if (Active() && list_[at_].slot == kDown) return; if (clock_ > 1u) clock_ = 0u; }
    bool Finished() const { return !list_.empty() && at_ >= list_.size(); }
    uint32_t EmptyHands() const { return empty_; } // pictures without anything in the hands

    // Once per picture, `held` = what the last picture showed. True = deploy again with `out`.
    bool Step(PlayerInputState& in, DeployRequest& out, const void* held) {
        if (!Active()) return false;
        const Item& i = list_[at_];
        if (i.slot == kDown) return false;
        if (i.slot == 0) { ++clock_; return false; }
        if (!held && at_ + clock_ > 1u) ++empty_;
        if (clock_ == 0u) {
            before_ = held;
            waited_ = 0u;
            clock_ = 1u;
            out = i.req;
            return true;
        }
        ++waited_;
        if (waited_ == 3u && i.slot != 1) in.equip_slot = i.slot;
        // The clock starts when the item is loaded and in the hands
        if (clock_ > 1u || (waited_ > 6u && held != before_) || waited_ > 240u) ++clock_;
        if (i.every != 0u) {
            in.fire = clock_ >= kHip + 3u && clock_ < kHip + 5u;
            in.reload = clock_ >= kReload && clock_ < kReload + 3u;
        } else if (clock_ > kHip) {
            in.alt_fire = true;
        }
        return false;
    }
    // Pictures of soldiers: the camera goes there.
    void Camera(RenderFrameData& f) {
        if (!Active() || f.soldiers.empty()) return;
        if (list_[at_].slot == kDown) {
            if (!f.player_downed_3p) return;
            ++clock_;
            const float side = f.player_downed_yaw + 1.2f;
            LookAt(f, f.player_downed_pos + Vec3{ std::sin(side) * 2.4f, 1.2f, std::cos(side) * 2.4f }, f.player_downed_pos + Vec3{ 0.0f, 0.3f, 0.0f });
            return;
        }
        if (list_[at_].slot != 0) return;
        const auto fit = [&](uint32_t i) {
            const uint32_t fl = f.soldiers[i].team_and_flags;
            return (fl & 64u) == 0u && !unpack_soldier_swimming(fl);
        };
        if (clock_ <= 1u || who_ >= f.soldiers.size()) {
            who_ = static_cast<uint32_t>((at_ * 41u + 7u) % f.soldiers.size());
            for (size_t n = 0u; n < f.soldiers.size() && !fit(who_); ++n) who_ = (who_ + 1u) % static_cast<uint32_t>(f.soldiers.size());
        }
        const SoldierInstance& s = f.soldiers[who_];
        if (clock_ == 23u) std::printf("[Turncoat] %s: soldier %u at %.1f %.1f %.1f, yaw %.2f\n", list_[at_].name.c_str(), who_, s.pos.x, s.pos.y, s.pos.z, s.yaw);
        const float side = s.yaw + ((at_ & 1u) ? -0.9f : 1.0f);
        const Vec3 aim = s.pos + Vec3{ 0.0f, unpack_soldier_prone(s.team_and_flags) ? 0.35f : 1.15f, 0.0f };
        const Vec3 eye = aim + Vec3{ std::sin(side) * 1.9f, 0.25f, std::cos(side) * 1.9f };
        LookAt(f, eye, aim);
    }
    void LookAt(RenderFrameData& f, const Vec3& eye, const Vec3& aim) const {
        const float aspect = std::fabs(f.camera_proj.m[0][0]) > 1e-4f ? f.camera_proj.m[1][1] / f.camera_proj.m[0][0] : 1.777f;
        f.camera_pos = eye;
        f.camera_fwd = normalize(aim - eye);
        f.camera_right = normalize(cross(Vec3{ 0.0f, 1.0f, 0.0f }, f.camera_fwd));
        f.camera_up = cross(f.camera_fwd, f.camera_right);
        f.camera_fov_deg = 42.0f;
        f.camera_view = Mat4::look_at_lh(eye, aim, f.camera_up);
        f.camera_proj = Mat4::perspective_lh(deg_to_rad(f.camera_fov_deg), aspect, 0.05f, 3500.0f);
        f.camera_view_proj = f.camera_view * f.camera_proj;
        f.hud.free_cam = true; // nothing of the player's own in the way
        f.held_model.reset();
        std::erase_if(f.skinned_draws, [](const SkinnedMeshDraw& d) { return d.is_1p_overlay; });
    }
    // After the picture is drawn: the file to write it to, or empty.
    std::string Picture() {
        if (!Active()) return {};
        if (list_[at_].slot == 0 || list_[at_].slot == kDown) {
            if (clock_ < (list_[at_].slot == 0 ? 24u : 12u)) return {};
            clock_ = 0u;
            return folder_ + "/" + list_[at_++].name + "_hip.png";
        }
        const std::string name = folder_ + "/" + list_[at_].name;
        if (const uint32_t every = list_[at_].every; every != 0u) {
            const bool shot = clock_ >= kHip + 3u && clock_ < kReload && (clock_ - kHip) % 7u == 4u;
            const bool reload = clock_ >= kReload && (clock_ - kReload) % every == every / 2u;
            if (clock_ <= 1u || !(shot || reload)) return {};
            char n[16];
            std::snprintf(n, sizeof(n), "%s%03u.png", shot ? "_a" : "_b", clock_);
            if (clock_ > kReload + every * 15u) { clock_ = 0u; ++at_; }
            return name + n;
        }
        if (clock_ == kHip) return name + "_hip.png";
        if (clock_ < kAimed) return {};
        clock_ = 0u;
        ++at_;
        return name + "_aim.png";
    }

private:
    static constexpr uint32_t kHip = 75u, kAimed = 120u, kReload = 145u;
    struct Item { std::string name; DeployRequest req; int32_t slot = 1; uint32_t every = 0u; };

    // For the first class that may carry it.
    template <class Set, class Kept>
    bool Add(const std::string& name, int32_t slot, Set set, Kept kept) {
        for (uint8_t k = 0u; k < static_cast<uint8_t>(KitId::Count); ++k) {
            DeployRequest r = base_;
            r.kit = static_cast<KitId>(k);
            KitLoadoutSelection& s = r.loadout.for_kit(r.kit);
            set(s);
            s = sim::SanitizeKitLoadout(r.kit, s, static_cast<uint8_t>(r.team));
            if (!kept(s)) continue;
            r.primary_weapon_id = static_cast<uint8_t>(s.primary_weapon_id);
            list_.push_back({ name, r, slot, 0u });
            return true;
        }
        std::printf("[Turncoat] Gallery: no class carries %s\n", name.c_str());
        return false;
    }
    template <class Set>
    void Gun(PrimaryWeaponId id, const std::string& name, Set set) {
        Add(name, 1, [&](KitLoadoutSelection& s) {
            s.primary_weapon_id = static_cast<uint16_t>(id);
            s.optic = OpticAttachment::IronSights;
            s.underbarrel = UnderbarrelAttachment::None;
            s.barrel = BarrelAttachment::Standard;
            set(s);
        }, [id](const KitLoadoutSelection& s) { return s.primary_weapon_id == static_cast<uint16_t>(id); });
    }

    std::string folder_;
    DeployRequest base_;
    std::vector<Item> list_;
    size_t at_ = 0u;
    static constexpr int32_t kDown = -1;
    uint32_t clock_ = 0u, waited_ = 0u, empty_ = 0u, who_ = 0u;
    const void* before_ = nullptr;
};

} // namespace turncoat

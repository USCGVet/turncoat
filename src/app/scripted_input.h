#pragma once

// Keys pressed by the command line, for pictures of a certain moment:
//   --do "aim@60,fire@100-160,reload@200,slot2@30"
// name@first-last in pictures from the start of the program; without "-last" one picture long, without "@" all the time.
//   shot@300                       saves an extra picture next to the one of --screenshot
//   snaps                          one more after every change of screen or of the player's state
//   place:82.7/64.3/-313/180@30    puts the player there (x, y, z, degrees)
//   wheel:3/90/5@30                next to vehicle 3, on its right (degrees from its front), 5 m from its middle, looking at it
//   seat2, flares, camera          in a vehicle
//   safe@400-600                   nobody can hurt the player
//   win@400, lose@400              ends the round
//   behind@400, before@400         puts them right behind, or with their back right before the nearest enemy
//   mate:90@400                    puts them 2.2 m from a comrade, looking at them from 90 degrees to the right of straight ahead;
//                                  each time the next one, the nearest first
//   ourspy@400-900, theirspy@...   before the spy of either side, as soon as there is one; then:fire@20-60 = 20 pictures after that
//                                  (the same with see: below)
//   bare@400-600                   leaves out the player's own hands and gun
//   eye:82/66/-313/76/67/-310@400-600   the picture is taken from there (x, y, z), looking at the second place
//   beside:3/90/5/1.2@400-600      the picture is taken from beside vehicle 3, going along with it: on its right (degrees from its front), 5 m away,
//                                  1.2 m up; beside:mine/... = the one the player sits in
//   outside@300                    the camera over the shoulder, and back into the eyes with the next one
//   map@300                        opens the large map, and closes it with the next one
//   rest                           it also leaves them by itself after 30 s without a key, as in a game somebody plays
//   scroll@300-310                 turns the wheel of the mouse towards the player, in a menu
//   step_left@300, step_right, step_up, step_down, tab@300   the arrow keys and TAB, in a menu
//   click:640/360@300              the left button of the mouse there, in the menus' own 1280 x 720; type:abc@300 writes that
//   press:LCTRL@300-320            the key itself, with the messages Windows sends for it; names as in [Keys] of the ini
//   "@+10-20" counts from the picture in which it is read: for --do-file, whose lines may be written while the program runs
//   see:pistol+crouched/90@300-900 as soon as somebody does all of that (WarSimulation::WhatTheyDo): next to them, looking at them
//                                  from 90 degrees to their right, with four pictures of it; one more "/12" = from 12 m away

#include "../core/engine_interfaces.h"
#include "../core/types.h"
#include "../input/key_bindings.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <iterator>
#include <string>
#include <vector>

namespace turncoat {

struct ScriptedInput {
    struct Key {
        std::string name;
        uint32_t from = 0u, to = UINT32_MAX;
    };
    std::vector<Key> keys;
    std::string file;      // --do-file
    size_t file_read = 0u;

    // What has been written to the file since, by whoever plays from outside
    void Follow(uint32_t frame) {
        if (file.empty() || frame % 4u != 0u) return;
        std::ifstream f(file, std::ios::binary);
        if (!f.seekg(static_cast<std::streamoff>(file_read))) return;
        std::string more{ std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>() };
        more.resize(more.rfind('\n') + 1u); // half a line comes with the next picture; no line at all: npos + 1 = 0
        file_read += more.size();
        for (char& c : more) if (c == '\n' || c == '\r') c = ',';
        Parse(more, frame);
    }

    void Parse(const std::string& text, uint32_t now = 0u) {
        for (size_t at = 0; at < text.size();) {
            const size_t end = std::min(text.find(',', at), text.size());
            const std::string one = text.substr(at, end - at);
            at = end + 1u;
            if (one.empty()) continue;
            Key k;
            const size_t a = one.find('@');
            k.name = one.substr(0, a);
            if (a != std::string::npos) {
                const std::string when = one.substr(a + 1u);
                const size_t dash = when.find('-');
                const uint32_t since = when[0] == '+' ? now : 0u;
                k.from = since + static_cast<uint32_t>(std::strtoul(when.c_str(), nullptr, 10));
                k.to = dash == std::string::npos ? k.from : since + static_cast<uint32_t>(std::strtoul(when.c_str() + dash + 1u, nullptr, 10));
            }
            keys.push_back(k);
        }
    }

    void Apply(PlayerInputState& in, uint32_t frame) const {
        for (const Key& k : keys) {
            if (frame < k.from || frame > k.to) continue;
            if (k.name == "aim") in.alt_fire = true;
            else if (k.name == "fire") in.fire = true;
            else if (k.name == "reload") in.reload = true;
            else if (k.name == "pickup") { in.reload = frame == k.from; in.reload_held = true; }
            else if (k.name == "forward") in.move_forward = 1.0f;
            else if (k.name == "back") in.move_forward = -1.0f;
            else if (k.name == "strafe_left" || k.name == "strafe_right") in.move_right = k.name == "strafe_right" ? 1.0f : -1.0f;
            else if (k.name == "sprint") { in.move_forward = 1.0f; in.sprint = true; }
            else if (k.name == "crouch") in.crouch = true;
            else if (k.name == "duck") in.crouch_key = true; // one press of the key
            else if (k.name == "prone") in.toggle_prone_z = true;
            else if (k.name == "grenade") { in.throw_grenade_g = frame == k.from; in.grenade_held = true; }
            else if (k.name == "up") in.mouse_dy = -40.0f;
            else if (k.name == "down") in.mouse_dy = 40.0f;
            else if (k.name == "left") in.mouse_dx = -40.0f;
            else if (k.name == "right") in.mouse_dx = 40.0f;
            else if (k.name == "jump") in.jump = true;
            else if (k.name == "use") { in.interact_e = frame == k.from; in.interact_held = true; }
            else if (k.name == "spot") in.heal_q = true;
            else if (k.name == "knife") in.toggle_freecam_f = true;
            else if (k.name == "melee") { in.melee = frame == k.from; in.melee_held = true; }
            else if (k.name == "mode") in.toggle_ordnance_v = true;
            else if (k.name == "outside") in.toggle_outside = true;
            else if (k.name == "suicide") in.tc_give_up = true;
            else if (k.name == "follow") in.requested_order = SquadOrderType::FollowMe;
            else if (k.name == "order") in.requested_order = SquadOrderType::AttackFlag;
            else if (k.name.rfind("call", 0) == 0) in.tc_call = static_cast<uint8_t>(std::atoi(k.name.c_str() + 4) + 1);
            else if (k.name.rfind("slot", 0) == 0) in.equip_slot = std::atoi(k.name.c_str() + 4);
            else if (k.name.rfind("seat", 0) == 0) in.seat_select = std::atoi(k.name.c_str() + 4);
            else if (k.name == "flares") in.deploy_flares_x = true;
            else if (k.name == "camera") in.toggle_veh_cam_c = true;
        }
    }

    // Menus
    void Apply(UiMouseInput& in, uint32_t frame, uint32_t wide, uint32_t high) const {
        in.enter = in.enter || Now("enter", frame);
        for (const Key& k : keys) { // "click:<x>/<y>": with the mouse, in the menus' own 1280 x 720
            if (k.name.rfind("click:", 0) != 0 || frame < k.from || frame > k.to) continue;
            const size_t slash = k.name.find('/');
            const float zoom = std::min(static_cast<float>(wide) / 1280.0f, static_cast<float>(high) / 720.0f);
            in.x = 0.5f * static_cast<float>(wide) + (std::strtof(k.name.c_str() + 6, nullptr) - 640.0f) * zoom;
            in.y = 0.5f * static_cast<float>(high) + ((slash == std::string::npos ? 0.0f : std::strtof(k.name.c_str() + slash + 1u, nullptr)) - 360.0f) * zoom;
            in.lmb_clicked = in.lmb_clicked || frame == k.from;
        }
        for (const Key& k : keys) { // "type:<letters>": one in every picture
            if (k.name.rfind("type:", 0) == 0 && frame >= k.from && frame - k.from < k.name.size() - 5u) in.typed_char = k.name[5u + frame - k.from];
        }
        in.escape = in.escape || Now("escape", frame);
        if (Now("scroll", frame)) in.wheel_delta = -1;
        if (Now("step_left", frame) || Now("step_right", frame)) in.step_x = Now("step_right", frame) ? 1 : -1;
        if (Now("step_up", frame) || Now("step_down", frame)) in.step_y = Now("step_down", frame) ? 1 : -1;
        if (Now("tab", frame)) in.tab = 1;
    }

    // Calls tell(key, down) for every "press:" that begins or ends in this picture
    template <class Tell>
    void Press(uint32_t frame, Tell tell) const {
        for (const Key& k : keys) {
            input::KeyCode key = input::kNoKey;
            if (k.name.rfind("press:", 0) != 0 || (frame != k.from && frame != k.to + 1u) || !input::KeyOfIniName(k.name.substr(6u), key)) continue;
            tell(key, frame == k.from);
        }
    }

    bool Has(const char* name) const {
        for (const Key& k : keys) if (k.name == name) return true;
        return false;
    }
    bool Now(const char* name, uint32_t frame) const {
        for (const Key& k : keys) if (frame >= k.from && frame <= k.to && k.name == name) return true;
        return false;
    }

    // Somebody they were told to look for
    struct Seen {
        uint32_t who = UINT32_MAX, since = 0u;
    };
    mutable std::vector<Seen> seen;

    bool Look(uint32_t frame, const RenderFrameData& last, const std::function<std::string(uint32_t)>& doing, Vec3& pos, float& yaw_deg, float& pitch) {
        seen.resize(keys.size());
        size_t q = 0u;
        while (q < keys.size() && (seen[q].who == UINT32_MAX || frame > seen[q].since + kLooks)) ++q;
        for (size_t next = 0u; q == keys.size() && next < keys.size(); ++next) {
            const Key& k = keys[next];
            if (k.name.rfind("see:", 0) != 0 || seen[next].who != UINT32_MAX || frame < k.from || frame > k.to) continue;
            const std::string what = k.name.substr(4u, std::min(k.name.find('/'), k.name.size()) - 4u);
            for (size_t i = 0u; i < last.soldiers.size() && i < last.soldier_ids.size(); ++i) {
                const std::string acts = " " + doing(last.soldier_ids[i]) + " ";
                bool all = true;
                for (size_t at = 0u; at < what.size() && all;) {
                    const size_t end = std::min(what.find('+', at), what.size());
                    all = acts.find(" " + what.substr(at, end - at) + " ") != std::string::npos;
                    at = end + 1u;
                }
                if (!all) continue;
                seen[next] = { last.soldier_ids[i], frame };
                q = next;
                Then(frame);
                break;
            }
        }
        for (size_t i = 0u; q < keys.size() && i < last.soldiers.size() && i < last.soldier_ids.size(); ++i) {
            if (seen[q].who != last.soldier_ids[i]) continue;
            const size_t slash = keys[q].name.find('/');
            const SoldierInstance& s = last.soldiers[i];
            char* rest = nullptr;
            const float from = s.yaw + deg_to_rad(slash == std::string::npos ? 90.0f : std::strtof(keys[q].name.c_str() + slash + 1u, &rest));
            const float away = rest && *rest == '/' ? std::strtof(rest + 1, nullptr) : 2.2f;
            pos = s.pos + Vec3{ std::sin(from), 0.0f, std::cos(from) } * away;
            yaw_deg = rad_to_deg(from) + 180.0f;
            pitch = ((s.team_and_flags & ((1u << 6) | (1u << 16))) != 0u ? -0.55f : -0.12f) * std::min(1.0f, 2.2f / away); // the head of somebody who lies there
            return true;
        }
        return false;
    }
    // A picture of it every so often
    static constexpr uint32_t kLooks = 144u;
    bool Shows(uint32_t frame) const {
        for (const Seen& s : seen) if (s.who != UINT32_MAX && frame > s.since && frame <= s.since + kLooks && (frame - s.since) % 12u == 4u) return true;
        return false;
    }

    // The frames of every "then:<key>" count from this one on
    void Then(uint32_t frame) {
        for (Key& k : keys) {
            if (k.name.rfind("then:", 0) != 0) continue;
            k.name.erase(0, 5);
            k.from += frame;
            k.to = k.to == UINT32_MAX ? k.to : k.to + frame;
        }
    }

    bool Eye(uint32_t frame, const RenderFrameData& last, Vec3& from, Vec3& at) const {
        for (const Key& k : keys) {
            if (frame >= k.from && frame <= k.to && k.name.rfind("beside:", 0) == 0) {
                const char* p = k.name.c_str() + 7;
                char* end = nullptr;
                size_t n = std::strtoul(p, &end, 10);
                if (end == p) { // the one the player sits in
                    for (n = 0u; n < last.vehicles.size() && !last.vehicles[n].player_occupied; ++n) {}
                    while (*end != '\0' && *end != '/') ++end;
                }
                if (n >= last.vehicles.size()) continue;
                float v[3] = { 90.0f, 5.0f, 1.0f };
                for (float& x : v) if (*end == '/') x = std::strtof(end + 1, &end);
                const VehicleRenderState& w = last.vehicles[n];
                const float a = w.yaw + deg_to_rad(v[0]);
                at = w.transform.transform_point({ 0.0f, 0.8f, 0.0f });
                from = w.pos + Vec3{ std::sin(a) * v[1], v[2], std::cos(a) * v[1] };
                return true;
            }
            if (frame < k.from || frame > k.to || k.name.rfind("eye:", 0) != 0) continue;
            float v[6] = {};
            const char* p = k.name.c_str() + 4;
            for (float& x : v) {
                char* end = nullptr;
                x = std::strtof(p, &end);
                p = *end == '/' ? end + 1 : end;
            }
            from = { v[0], v[1], v[2] };
            at = { v[3], v[4], v[5] };
            return true;
        }
        return false;
    }

    bool Place(uint32_t frame, const RenderFrameData& last, Vec3& pos, float& yaw_deg) {
        for (const Key& k : keys) {
            if (frame == k.from && k.name.rfind("wheel:", 0) == 0) {
                const char* at = k.name.c_str() + 6;
                char* end = nullptr;
                const size_t n = std::strtoul(at, &end, 10);
                const float side = *end == '/' ? std::strtof(end + 1, &end) : 90.0f, away = *end == '/' ? std::strtof(end + 1, &end) : 4.0f;
                if (n >= last.vehicles.size()) continue;
                const float a = last.vehicles[n].yaw + deg_to_rad(side);
                pos = last.vehicles[n].pos + Vec3{ std::sin(a), 0.0f, std::cos(a) } * away;
                yaw_deg = rad_to_deg(a) + 180.0f;
                return true;
            }
            if (frame != k.from || k.name.rfind("place:", 0) != 0) continue;
            float v[4] = {};
            const char* at = k.name.c_str() + 6;
            for (float& x : v) {
                char* end = nullptr;
                x = std::strtof(at, &end);
                at = *end == '/' ? end + 1 : end;
            }
            pos = { v[0], v[1], v[2] };
            yaw_deg = v[3];
            return true;
        }
        const auto side = [&](const SoldierInstance& s) -> uint32_t { // a spy wears the other side's uniform
            const size_t at = static_cast<size_t>(&s - last.soldiers.data());
            const bool other = at < last.soldier_iff_flags.size() && (last.soldier_iff_flags[at] & 16u) != 0u;
            return other ? 3u - (s.team_and_flags & 3u) : s.team_and_flags & 3u;
        };
        size_t mates = 0u;
        for (const Key& k : keys) {
            if (k.name.rfind("mate:", 0) != 0) continue;
            if (frame != k.from) {
                if (k.from < frame) ++mates;
                continue;
            }
            std::vector<const SoldierInstance*> near_by;
            for (const SoldierInstance& s : last.soldiers) {
                if (side(s) == last.hud.player_team && (s.team_and_flags & (1u << 6u)) == 0u) near_by.push_back(&s);
            }
            if (near_by.empty()) return false;
            std::sort(near_by.begin(), near_by.end(), [&](const SoldierInstance* a, const SoldierInstance* b) {
                return distance_sq(a->pos, last.hud.pos) < distance_sq(b->pos, last.hud.pos);
            });
            const SoldierInstance& s = *near_by[std::min(mates % 4u, near_by.size() - 1u)];
            const float from = s.yaw + deg_to_rad(std::strtof(k.name.c_str() + 5, nullptr));
            pos = s.pos + Vec3{ std::sin(from), 0.0f, std::cos(from) } * 2.2f;
            yaw_deg = rad_to_deg(from) + 180.0f;
            return true;
        }
        // "ourspy": before the spy of one's own side; "theirspy": before whoever goes about among one's own people with nothing but a knife.
        // With "@first-last" as soon as there is one.
        if (const bool ours = Now("ourspy", frame); ours || Now("theirspy", frame)) {
            for (const SoldierInstance& s : last.soldiers) {
                const size_t at = static_cast<size_t>(&s - last.soldiers.data());
                const uint32_t bits = at < last.soldier_iff_flags.size() ? last.soldier_iff_flags[at] : 0u;
                if ((s.team_and_flags & (1u << 6u)) != 0u) continue;
                if (ours ? (bits & 32u) == 0u : side(s) != last.hud.player_team || (bits & 49u) != 0u || ((s.team_and_flags >> 2u) & 3u) != 3u) continue;
                pos = s.pos + Vec3{ std::sin(s.yaw), 0.0f, std::cos(s.yaw) } * 2.6f;
                yaw_deg = rad_to_deg(s.yaw) + 180.0f;
                for (Key& k : keys) if (k.name == (ours ? "ourspy" : "theirspy") && frame >= k.from && frame <= k.to) k.to = frame;
                Then(frame);
                return true;
            }
            return false;
        }
        const bool behind = Now("behind", frame), before = Now("before", frame), lying = Now("lying", frame);
        if (!behind && !before) return false;
        const SoldierInstance* next = nullptr;
        for (const SoldierInstance& s : last.soldiers) {
            if (side(s) == last.hud.player_team || (s.team_and_flags & (1u << 6u)) != 0u) continue;
            if (lying && (s.team_and_flags & (1u << 16u)) == 0u) continue;
            if (!next || distance_sq(s.pos, last.hud.pos) < distance_sq(next->pos, last.hud.pos)) next = &s;
        }
        if (!next) return false;
        pos = next->pos + Vec3{ std::sin(next->yaw), 0.0f, std::cos(next->yaw) } * (behind ? -1.6f : 1.6f);
        yaw_deg = rad_to_deg(next->yaw);
        return true;
    }
};

} // namespace turncoat

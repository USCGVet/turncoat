// How Turncoat's soldiers move.
//
// The movements themselves are in assets/animations/soldier_moves.tcmove. They were made from scratch for Turncoat with an open
// motion generator and our own tools (tools/soldier_moves); nothing in them comes out of another game. What the hands do is not in
// there: it is worked out here. The gun points where the soldier aims, its butt sits in the shoulder, and both arms reach for it,
// whatever the rest of the body is doing.
//
// Everything is in the soldier's own space: x to the right, y up, z ahead.

#include "tc_soldier_moves.h"
#include "tc_turns.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace turncoat::assets {

namespace {

using namespace turns;
using turns::back_of; // places have them too
using turns::mixed;

// ---------------------------------------------------------------------------------------------------------------------
// The movements
// ---------------------------------------------------------------------------------------------------------------------

// The bones with a movement of their own, in the order of the skeleton
enum Part : size_t {
    Pelvis, Spine1, Spine2, Chest, ClavL, UpperL, LowerL, HandL, ClavR, UpperR, LowerR, HandR, Neck, Head,
    ThighL, CalfL, FootL, BallL, ThighR, CalfR, FootR, BallR, kParts
};
constexpr const char* kPartNames[kParts] = {
    "pelvis", "spine_01", "spine_02", "spine_03", "clavicle_l", "upperarm_l", "lowerarm_l", "hand_l", "clavicle_r", "upperarm_r", "lowerarm_r",
    "hand_r", "neck_01", "head", "thigh_l", "calf_l", "foot_l", "ball_l", "thigh_r", "calf_r", "foot_r", "ball_r"
};
constexpr size_t kLeft = 0u, kRight = 1u;
constexpr size_t kArm[2] = { UpperL, UpperR }, kLeg[2] = { ThighL, ThighR }; // the next two follow

struct Local { // a body: where the hips are, and how every part is turned next to the one it hangs on
    Vec3 hips{};
    std::array<Quat, kParts> q{};
};

struct Move {
    std::string name;
    float seconds = 1.0f, metres = 0.0f;
    bool loops = false;
    std::vector<float> way; // in even steps, how far they have come: stepping round (radians, the feet), diving (m, the hips)
    std::vector<Local> pictures;

    Local at(float share) const { // 0..1 of the whole
        const size_t n = pictures.size();
        if (n == 0u) return {};
        if (n == 1u) return pictures[0];
        const float f = loops ? part_of(share) * static_cast<float>(n) : clamp_val(share, 0.0f, 1.0f) * static_cast<float>(n - 1u);
        const size_t a = std::min(static_cast<size_t>(f), n - 1u), b = loops ? (a + 1u) % n : std::min(a + 1u, n - 1u);
        const float t = f - static_cast<float>(a);
        Local l;
        const Local &x = pictures[a], &y = pictures[b];
        l.hips = lerp(x.hips, y.hips, t);
        for (size_t k = 0u; k < kParts; ++k) l.q[k] = mixed(x.q[k], y.q[k], t);
        return l;
    }
    float lowest_until(float high) const { // share of it at which the hips are first below that
        for (size_t i = 0u; i < pictures.size(); ++i) if (pictures[i].hips.y < high) return static_cast<float>(i) / static_cast<float>(std::max<size_t>(1u, pictures.size() - 1u));
        return 1.0f;
    }
};

struct Pack {
    bool loaded = false;
    TcSkeleton skel;
    std::vector<Move> moves;
    std::array<uint16_t, kParts> bone{};     // number in the skeleton
    std::array<int8_t, kParts> parent{};     // among the parts
    std::vector<Quat> rest;                  // how all bones are turned in the rest pose,
    std::array<Quat, kParts> bind{};         // the parts among them,
    std::array<Vec3, kParts> bind_at{};      // where they are there,
    std::array<Vec3, kParts> off{};          // and next to the one they hang on
    Vec3 root{};
    int32_t gun = -1;                        // the bone of the gun
    float arm[2][2]{}, leg[2][2]{};          // lengths: upper, lower
    Vec3 arm_way[2][2]{}, hinge[2]{};        // the arms of the rest pose: where they point, and what the elbow turns about
    Quat hand_axes[2]{};                     // in the rest pose: along the fingers, out of the palm, and what they curl about
    std::array<std::array<uint16_t, 15>, 2> fingers{};    // index, middle, ring, little finger, thumb: three each
    enum { Flat, Grip, Under, Fist, kHands };
    std::array<std::array<std::array<Quat, 15>, 2>, kHands> closed{}; // how they are turned next to the bone before them

    const Move *still[3]{}, *walk[8]{}, *run[8]{}, *sneak[8]{}, *crawl[4]{}, *sprint = nullptr, *down = nullptr, *up = nullptr, *dive = nullptr;
    const Move *turns[3][4]{}, *hop = nullptr, *leap = nullptr, *fall_back = nullptr, *fall_front = nullptr, *fall_knees = nullptr, *fall_run = nullptr, *fall_low = nullptr;
    const Move *throws = nullptr, *slash = nullptr;
};

struct Reader {
    std::vector<char> all;
    size_t at = 0u;
    bool good = true;
    template <class T> T get() {
        T v{};
        if (at + sizeof(T) > all.size()) { good = false; return v; }
        std::memcpy(&v, all.data() + at, sizeof(T));
        at += sizeof(T);
        return v;
    }
    std::string text(size_t n) {
        if (at + n > all.size()) { good = false; return {}; }
        std::string s(all.data() + at, n);
        at += n;
        return s;
    }
    Vec3 vec() { const float x = get<float>(), y = get<float>(), z = get<float>(); return { x, y, z }; }
    Quat quat() { const float x = get<float>(), y = get<float>(), z = get<float>(), w = get<float>(); return Quat{ x, y, z, w }.normalized(); }
};

// A hand of the rest pose, closed: every finger by so much at its knuckle and at its two other joints
void close_hand(Pack& p, size_t side, size_t how, const std::array<float, 3>& fingers, const std::array<float, 3>& thumb, float thumb_across) {
    const Vec3 f = turned(p.hand_axes[side], { 1.0f, 0.0f, 0.0f }), curl = turned(p.hand_axes[side], { 0.0f, 0.0f, 1.0f }); // from the fingers toward the palm
    for (size_t k = 0u; k < 5u; ++k) {
        Quat before = Quat::identity(), above = p.bind[side == kLeft ? HandL : HandR];
        for (size_t j = 0u; j < 3u; ++j) {
            const size_t bone = p.fingers[side][3u * k + j];
            Quat now = before * about(curl, k == 4u ? thumb[j] : fingers[j]);
            if (k == 4u && j == 0u) now = about(f, side == kLeft ? -thumb_across : thumb_across) * now;
            p.closed[how][side][3u * k + j] = (back_of(before * above) * now * p.rest[bone]).normalized();
            before = now;
            above = p.rest[bone];
        }
    }
}

Pack load_pack() {
    Pack p;
    static constexpr const char* kPlaces[] = { "assets/animations/soldier_moves.tcmove", "../assets/animations/soldier_moves.tcmove" };
    Reader in;
    for (const char* place : kPlaces) {
        std::ifstream f(place, std::ios::binary);
        if (!f) continue;
        in.all.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
        break;
    }
    if (in.all.size() < 20u) return p;
    const std::string magic = in.text(4u);
    const uint32_t version = in.get<uint32_t>(), bones = in.get<uint32_t>(), parts = in.get<uint32_t>(), count = in.get<uint32_t>();
    if (magic != "TCMV" || version != 2u || bones == 0u || bones > 200u || parts != kParts || count > 500u) return p;

    TcSkeleton& sk = p.skel;
    sk.name = "tc_mpfb2_54";
    std::vector<Quat> turns(bones);
    std::vector<Vec3> places(bones);
    for (uint32_t b = 0u; b < bones; ++b) {
        const uint16_t len = in.get<uint16_t>();
        sk.parent_indices.push_back(in.get<int16_t>());
        sk.bone_names.push_back(in.text(len));
        places[b] = in.vec();
        turns[b] = in.quat();
        if (sk.parent_indices[b] >= static_cast<int32_t>(b)) return p;
        const Mat4 model = matrix_of(turns[b], places[b]);
        const int32_t up = sk.parent_indices[b];
        sk.model_bind_poses.push_back(model);
        sk.inv_bind_poses.push_back(matrix_of(back_of(turns[b]), turned(back_of(turns[b]), places[b] * -1.0f)));
        sk.local_bind_poses.push_back(up < 0 ? model
            : matrix_of(back_of(turns[static_cast<size_t>(up)]) * turns[b], turned(back_of(turns[static_cast<size_t>(up)]), places[b] - places[static_cast<size_t>(up)])));
    }
    if (!in.good) return p;
    sk.Prepare();
    p.rest = turns;

    for (size_t k = 0u; k < kParts; ++k) p.bone[k] = in.get<uint16_t>();
    for (size_t k = 0u; k < kParts; ++k) {
        if (p.bone[k] >= bones || sk.bone_names[p.bone[k]] != kPartNames[k]) return p;
        p.bind[k] = turns[p.bone[k]];
        p.bind_at[k] = places[p.bone[k]];
        p.parent[k] = -1;
        for (size_t j = 0u; j < k; ++j) if (sk.parent_indices[p.bone[k]] == static_cast<int32_t>(p.bone[j])) p.parent[k] = static_cast<int8_t>(j);
        if (k > 0u && p.parent[k] < 0) return p;
        if (k > 0u) p.off[k] = turned(back_of(p.bind[static_cast<size_t>(p.parent[k])]), p.bind_at[k] - p.bind_at[static_cast<size_t>(p.parent[k])]);
    }
    if (sk.parent_indices[p.bone[Pelvis]] >= 0) p.root = places[static_cast<size_t>(sk.parent_indices[p.bone[Pelvis]])];
    p.gun = sk.find_bone("wep_root");

    p.moves.resize(count);
    for (Move& m : p.moves) {
        m.name = in.text(in.get<uint16_t>());
        const uint32_t pictures = in.get<uint32_t>();
        m.seconds = std::max(0.05f, in.get<float>());
        m.metres = in.get<float>();
        m.loops = in.get<uint32_t>() != 0u;
        const uint32_t ways = in.get<uint8_t>();
        if (!in.good || pictures > 5000u || ways > 100u) return p;
        for (uint32_t i = 0u; i < ways; ++i) m.way.push_back(in.get<float>());
        m.pictures.resize(pictures);
        for (Local& l : m.pictures) {
            l.hips = in.vec();
            for (Quat& q : l.q) q = in.quat();
        }
    }
    if (!in.good || in.at != in.all.size()) return p;

    std::map<std::string, const Move*> by_name;
    for (const Move& m : p.moves) by_name[m.name] = &m;
    bool all = true;
    const auto find = [&](const std::string& name) {
        const auto it = by_name.find(name);
        if (it != by_name.end() && !it->second->pictures.empty()) return it->second;
        std::printf("[Turncoat] soldier_moves.tcmove has no '%s'\n", name.c_str());
        all = false;
        return static_cast<const Move*>(nullptr);
    };
    p.still[0] = find("stand");
    p.still[1] = find("kneel");
    p.still[2] = find("lie");
    for (size_t i = 0u; i < 8u; ++i) {
        p.walk[i] = find("walk_" + std::to_string(i));
        p.run[i] = find("run_" + std::to_string(i));
        p.sneak[i] = find("sneak_" + std::to_string(i));
        if ((i & 1u) == 0u) p.crawl[i / 2u] = find("crawl_" + std::to_string(i));
    }
    p.sprint = find("sprint");
    p.down = find("down");
    p.up = find("up");
    p.dive = find("dive");
    p.hop = find("hop");
    p.leap = find("leap");
    static constexpr const char* kTurns[3][4] = { { "turn_l", "turn_ll", "turn_r", "turn_rr" }, { "cturn_l", "cturn_l", "cturn_r", "cturn_r" }, { "pturn_l", "pturn_l", "pturn_r", "pturn_r" } };
    for (size_t s = 0u; s < 3u; ++s) for (size_t k = 0u; k < 4u; ++k) p.turns[s][k] = find(kTurns[s][k]);
    p.fall_back = find("fall_back");
    p.fall_front = find("fall_front");
    p.fall_knees = find("fall_knees");
    p.fall_run = find("fall_run");
    p.fall_low = find("fall_low");
    p.throws = find("throw");
    p.slash = find("slash");
    if (!all) return p;

    static constexpr const char* kFingers[5] = { "index_0", "middle_0", "ring_0", "pinky_0", "thumb_0" };
    for (size_t side = 0u; side < 2u; ++side) {
        const std::string end = side == kLeft ? "_l" : "_r";
        for (size_t k = 0u; k < 15u; ++k) {
            const int32_t b = sk.find_bone(kFingers[k / 3u] + std::to_string(k % 3u + 1u) + end);
            if (b < 0) return p;
            p.fingers[side][k] = static_cast<uint16_t>(b);
        }
        const size_t u = kArm[side], t = kLeg[side];
        p.arm[side][0] = length(p.bind_at[u + 1u] - p.bind_at[u]);
        p.arm[side][1] = length(p.bind_at[u + 2u] - p.bind_at[u + 1u]);
        p.leg[side][0] = length(p.bind_at[t + 1u] - p.bind_at[t]);
        p.leg[side][1] = length(p.bind_at[t + 2u] - p.bind_at[t + 1u]);
        // The fingers of the rest pose hang down with the thumb ahead and the palm toward the body
        const Vec3 f = normalize(Vec3{ side == kLeft ? -0.2036f : 0.2036f, -0.9394f, 0.276f }), w = normalize(Vec3{ 0.0f, 0.0f, 1.0f } - f * f.z);
        const Vec3 n = side == kLeft ? cross(w, f) : cross(f, w);
        p.hand_axes[side] = of_axes(f, n, cross(f, n));
        for (size_t k = 0u; k < 2u; ++k) p.arm_way[side][k] = normalize(p.bind_at[u + k + 1u] - p.bind_at[u + k]);
        p.hinge[side] = normalize(cross(p.arm_way[side][0], p.arm_way[side][1]));
        close_hand(p, side, Pack::Flat, { 0.12f, 0.10f, 0.08f }, { 0.0f, 0.0f, 0.0f }, 0.0f);
        close_hand(p, side, Pack::Grip, { 0.95f, 1.15f, 0.60f }, { 0.25f, 0.45f, 0.35f }, 0.5f);
        close_hand(p, side, Pack::Under, { 0.70f, 0.80f, 0.45f }, { 0.10f, 0.25f, 0.20f }, 0.25f);
        close_hand(p, side, Pack::Fist, { 1.25f, 1.35f, 0.75f }, { 0.35f, 0.55f, 0.45f }, 0.6f);
    }
    p.loaded = true;
    std::printf("[Turncoat] Loaded %zu movements for the soldiers (%u bones)\n", p.moves.size(), bones);
    return p;
}

const Pack& the_pack() {
    static const Pack p = load_pack();
    return p;
}

// ---------------------------------------------------------------------------------------------------------------------
// The guns, as the hands know them (in the gun's own space: its muzzle ahead)
// ---------------------------------------------------------------------------------------------------------------------

struct GunHold {
    Vec3 grip;              // middle of the pistol grip
    Vec3 butt;              // middle of what rests against the shoulder
    Vec2 sight;             // where the line of sight runs: to the right, up
    Vec3 guard;             // what the left hand holds, as far ahead as one would like to,
    float guard_back;       // and as far back as it can go (z)
    bool upright;           // a grip of its own stands there
    Vec3 magazine, bolt;
    bool on_shoulder;       // a tube: it lies on the shoulder instead of standing against it
    float fists;            // a pistol: so far ahead of the shoulders both hands hold it to aim; 0 for everything else
    float kick;
};
constexpr float kDivePace = 1.05f, kDiveReach = 1.35f; // quicker, and further out of a full sprint, than in the recording
constexpr uint8_t kNoGun = 254u; // a knife, or nothing at all; 255: not known, held like a rifle
constexpr GunHold kGuns[7] = { // the five classes' own guns, the pistol, the launcher
    { { 0.0f, -0.052f, -0.029f }, { 0.0f, -0.004f, -0.302f }, { 0.0f, 0.1075f }, { 0.0f, 0.010f, 0.300f }, 0.225f, false, { 0.0f, -0.115f, 0.118f }, { -0.02f, 0.045f, 0.050f }, false, 0.0f, 0.022f },
    { { 0.0f, -0.052f, -0.029f }, { 0.0f, -0.009f, -0.316f }, { 0.0f, 0.0990f }, { 0.0f, 0.003f, 0.325f }, 0.240f, false, { 0.0f, -0.125f, 0.122f }, { -0.02f, 0.045f, 0.050f }, false, 0.0f, 0.022f },
    { { 0.0f, -0.052f, -0.029f }, { 0.0f, -0.008f, -0.286f }, { 0.0f, 0.1075f }, { 0.0f, 0.004f, 0.255f }, 0.205f, false, { 0.0f, -0.115f, 0.118f }, { -0.02f, 0.045f, 0.050f }, false, 0.0f, 0.022f },
    { { 0.0f, -0.052f, -0.029f }, { 0.0f, -0.008f, -0.312f }, { 0.0f, 0.1075f }, { 0.0f, 0.006f, 0.340f }, 0.245f, false, { 0.0f, -0.100f, 0.115f }, { -0.02f, 0.045f, 0.050f }, false, 0.0f, 0.026f },
    { { 0.0f, -0.052f, -0.029f }, { 0.0f, -0.005f, -0.308f }, { 0.0f, 0.1010f }, { 0.0f, 0.009f, 0.300f }, 0.225f, false, { 0.0f, -0.110f, 0.122f }, { -0.02f, 0.045f, 0.050f }, false, 0.0f, 0.022f },
    { { 0.0f, -0.040f, -0.026f }, { 0.0f, -0.040f, -0.026f }, { 0.0f, 0.0586f }, { 0.0f, -0.052f, 0.002f }, 0.002f, true, { 0.0f, -0.085f, -0.045f }, { 0.00f, 0.040f, -0.020f }, false, 0.46f, 0.110f },
    { { 0.0f, -0.052f, -0.029f }, { 0.0f, -0.005f, -0.150f }, { -0.092f, 0.0740f }, { 0.0f, -0.058f, 0.163f }, 0.163f, true, { 0.0f, 0.058f, 0.450f }, { 0.0f, 0.058f, 0.470f }, true, 0.0f, 0.040f },
};
const GunHold& gun_of(const SoldierAntState& st) { return kGuns[st.gun < std::size(kGuns) ? st.gun : 0u]; }

// ---------------------------------------------------------------------------------------------------------------------
// A body
// ---------------------------------------------------------------------------------------------------------------------

struct Place { // where something is, and how it is turned
    Quat turn = Quat::identity();
    Vec3 at{};
    Vec3 operator()(const Vec3& v) const { return at + turned(turn, v); }
};
Place operator*(const Place& a, const Place& b) { return { (a.turn * b.turn).normalized(), a(b.at) }; }
Place back_of(const Place& a) {
    const Quat q = back_of(a.turn);
    return { q, turned(q, a.at * -1.0f) };
}
Place mixed(const Place& a, const Place& b, float t) { return { mixed(a.turn, b.turn, t), lerp(a.at, b.at, t) }; }

Local mixed(const Local& a, const Local& b, float t) {
    Local l;
    l.hips = lerp(a.hips, b.hips, t);
    for (size_t k = 0u; k < kParts; ++k) l.q[k] = mixed(a.q[k], b.q[k], t);
    return l;
}

struct Body {
    const Pack& p;
    Local l;
    std::array<Quat, kParts> g{}; // how the parts are turned, and where they are, in the soldier's space
    std::array<Vec3, kParts> x{};

    explicit Body(const Pack& pack) : p(pack) {}
    void put(const Local& to) {
        l = to;
        settle(0u);
    }
    void settle(size_t from) {
        for (size_t k = from; k < kParts; ++k) {
            if (k == 0u) {
                g[0] = l.q[0];
                x[0] = p.root + l.hips;
                continue;
            }
            const size_t up = static_cast<size_t>(p.parent[k]);
            g[k] = g[up] * l.q[k];
            x[k] = x[up] + turned(g[up], p.off[k]);
        }
    }
    Quat above(size_t k) const { return k == 0u ? Quat::identity() : g[static_cast<size_t>(p.parent[k])]; }
    Quat since(size_t k) const { return g[k] * back_of(p.bind[k]); } // the way it has been turned out of the rest pose
    Place place(size_t k) const { return { g[k], x[k] }; }
    void turn_part(size_t k, const Quat& by) { // with all that hangs on it
        l.q[k] = (back_of(above(k)) * by * g[k]).normalized();
        settle(k);
    }
    void turn_all(const Quat& by) {
        l.hips = turned(by, p.root + l.hips) - p.root;
        l.q[0] = (by * l.q[0]).normalized();
        settle(0u);
    }
    // A leg until its ankle is there. The knee stays on the side where it is
    void reach_leg(size_t side, const Vec3& to, const Quat& foot) {
        const size_t t = kLeg[side], c = t + 1u, f = t + 2u;
        const float a = p.leg[side][0], b = p.leg[side][1];
        const Vec3 d = to - x[t], n = normalize(d);
        const float far = clamp_val(length(d), std::fabs(a - b) + 0.12f, a + b - 0.003f);
        Vec3 out = x[c] - x[t];
        out = out - n * dot(out, n);
        if (length_sq(out) < 1e-5f) {
            out = turned(since(t), { 0.0f, 0.0f, 1.0f });
            out = out - n * dot(out, n);
        }
        const float along = (a * a - b * b + far * far) / (2.0f * far), aside = std::sqrt(std::max(0.0f, a * a - along * along));
        const Vec3 knee = n * along + normalize(out) * aside, end = n * far;
        const Quat thigh = between(normalize(x[c] - x[t]), normalize(knee));
        const Quat calf = between(normalize(turned(thigh, x[f] - x[c])), normalize(end - knee)) * thigh;
        const Quat gt = (thigh * g[t]).normalized(), gc = (calf * g[c]).normalized();
        l.q[t] = (back_of(above(t)) * gt).normalized();
        l.q[c] = (back_of(gt) * gc).normalized();
        l.q[f] = (back_of(gc) * foot).normalized();
        settle(t);
    }
    // Nothing holds the lower leg up any more: from the knee on it comes to lie on the ground, and the toes do not go into it
    void drop_leg(size_t side, float share) {
        constexpr float kAnkle = 0.095f, kToes = 0.045f;
        const size_t t = kLeg[side], c = t + 1u, f = t + 2u, e = t + 3u;
        const auto lowered = [](const Vec3& d, float up, const Vec3& instead) { // the same way seen from above
            const float far = std::max(1e-4f, length(d));
            Vec3 flat = Vec3{ d.x, 0.0f, d.z } + instead * (0.25f * far);
            flat = normalize(flat, instead);
            const float y = clamp_val(up / far, -0.98f, 0.98f);
            return flat * std::sqrt(1.0f - y * y) + Vec3{ 0.0f, y, 0.0f };
        };
        const Vec3 thigh = x[c] - x[t], ahead = normalize(Vec3{ thigh.x, 0.0f, thigh.z }, { 0.0f, 0.0f, -1.0f });
        if (x[f].y > kAnkle) {
            const Vec3 d = x[f] - x[c];
            turn_part(c, mixed(Quat::identity(), between(normalize(d), lowered(d, kAnkle - x[c].y, ahead)), share));
        }
        const Vec3 d = x[e] - x[f], shin = x[f] - x[c];
        if (x[e].y < kToes) turn_part(f, between(normalize(d), lowered(d, kToes - x[f].y, normalize(Vec3{ shin.x, 0.0f, shin.z }, ahead))));
    }
    // An arm until its wrist is there and the hand turned like that. The elbow goes toward `pole` and never below `floor`
    void reach_arm(size_t side, const Vec3& to, const Quat& hand, const Vec3& pole, float floor) {
        const size_t u = kArm[side], f = u + 1u, h = u + 2u;
        const float a = p.arm[side][0], b = p.arm[side][1];
        const Vec3 s = x[u], d = to - s, n = normalize(d);
        const float far = clamp_val(length(d), std::fabs(a - b) + 0.08f, a + b - 0.003f);
        const float along = (a * a - b * b + far * far) / (2.0f * far), aside = std::sqrt(std::max(0.0f, a * a - along * along));
        const Vec3 out = normalize(pole - n * dot(pole, n), { 0.0f, -1.0f, 0.0f }), beside = cross(n, out);
        Vec3 e = s + n * along + out * aside;
        for (int i = 1; e.y < floor && i <= 24; ++i) {
            const float w = 0.13f * static_cast<float>((i + 1) / 2) * ((i & 1) != 0 ? 1.0f : -1.0f);
            const Vec3 other = s + n * along + (out * std::cos(w) + beside * std::sin(w)) * aside;
            if (other.y > e.y) e = other;
        }
        const Vec3 end = s + n * far, up = normalize(e - s), low = normalize(end - e);
        Vec3 bends = cross(up, low);
        bends = length_sq(bends) > 1e-5f ? normalize(bends) : normalize(cross(n, out)) * -1.0f;
        const size_t collar = static_cast<size_t>(p.parent[u]);
        const Quat hangs = since(collar), full = frame(up, bends) * back_of(frame(p.arm_way[side][0], p.hinge[side]));
        const Quat lazy = between(turned(hangs, p.arm_way[side][0]), up) * hangs;
        const Quat upper = mixed(lazy, full, 0.7f);
        Quat fore = frame(low, bends) * back_of(frame(p.arm_way[side][1], p.hinge[side]));
        // Half of what the hand is turned about the forearm is turned by the forearm itself
        const Quat rest = back_of(fore) * hand * back_of(p.bind[h]);
        const Vec3 axis = p.arm_way[side][1];
        float twist = 2.0f * std::atan2(rest.x * axis.x + rest.y * axis.y + rest.z * axis.z, rest.w);
        if (twist > 3.14159265f) twist -= kRound;
        if (twist < -3.14159265f) twist += kRound;
        fore = fore * about(axis, 0.6f * twist);
        const Quat gu = (upper * p.bind[u]).normalized(), gf = (fore * p.bind[f]).normalized();
        l.q[u] = (back_of(above(u)) * gu).normalized();
        l.q[f] = (back_of(gu) * gf).normalized();
        l.q[h] = (back_of(gf) * hand).normalized();
        settle(u);
    }
    // The shoulder comes along when an arm has to reach far
    void shrug(size_t side, const Vec3& to) {
        const size_t c = side == kLeft ? ClavL : ClavR, u = kArm[side];
        const Vec3 d = to - x[u];
        const float far = length(d) / (p.arm[side][0] + p.arm[side][1]);
        const float by = 0.30f * clamp_val((far - 0.72f) / 0.30f, 0.0f, 1.0f);
        if (by < 0.005f) return;
        const Vec3 n = cross(x[u] - x[c], d);
        if (length_sq(n) > 1e-8f) turn_part(c, about(normalize(n), by));
    }
};

// How the bone of a hand is turned when its fingers point there and its palm faces there
Quat hand_turn(const Pack& p, size_t side, const Vec3& fingers, const Vec3& palm) {
    const Vec3 f = normalize(fingers), n = normalize(palm - f * dot(palm, f));
    return (of_axes(f, n, cross(f, n)) * back_of(p.hand_axes[side]) * p.bind[side == kLeft ? HandL : HandR]).normalized();
}
// Where a wrist is when this is in the closed hand
Place holding(const Pack& p, size_t side, const Vec3& what, const Vec3& fingers, const Vec3& palm, float deep = 0.066f, float before = 0.006f) {
    const Vec3 f = normalize(fingers), n = normalize(palm - f * dot(palm, f));
    return { hand_turn(p, side, f, n), what - f * deep - n * before };
}
Place right_on(const Pack& p, const GunHold& h) { return holding(p, kRight, h.grip, { -0.10f, -0.24f, 0.97f }, { -1.0f, 0.0f, -0.10f }); }
Place left_on(const Pack& p, const GunHold& h, float z) {
    if (h.fists > 0.0f) return holding(p, kLeft, { h.guard.x, h.guard.y, z }, { 0.34f, -0.22f, 0.92f }, { 0.94f, 0.10f, -0.30f }, 0.062f, 0.026f); // around the right one
    if (h.upright) return holding(p, kLeft, { h.guard.x, h.guard.y, z }, { 0.10f, -0.15f, 0.98f }, { 1.0f, 0.0f, -0.10f });
    return holding(p, kLeft, { h.guard.x, h.guard.y, z }, { 0.62f, 0.10f, 0.77f }, { -0.14f, 0.99f, 0.0f }, 0.060f, -0.004f);
}

// ---------------------------------------------------------------------------------------------------------------------
// What a soldier does
// ---------------------------------------------------------------------------------------------------------------------

struct Hands { // what both of them do
    Place gun;
    std::array<float, 2> on{ 1.0f, 1.0f };   // how much each of them is on the gun
    std::array<uint8_t, 2> shut{ Pack::Under, Pack::Grip };
    bool led = false;                        // the gun goes where the right hand goes
};

class Doing {
public:
    Doing(const Pack& p, const SoldierAntState& st) : p_(p), st_(st), b_(p) {
        now_ = std::min<uint8_t>(st.stance, 2u);
        was_ = std::min<uint8_t>(st.stance_before, 2u);
        speed_ = st.moving && !st.dead ? st.move_speed : 0.0f;
        walks_ = eased((speed_ - 0.2f) / 0.8f);
        gait_ = soldier_gait(now_, speed_, st.forward_dot, st.right_dot);
        phase_ = st.gait_cycles >= 0.0f ? st.gait_cycles : st.anim_time;
        has_gun_ = st.gun != kNoGun && !st.melee;
        off_ = st.dead ? 0.0f : clamp_val(st.aim_yaw_offset_rad, -1.9f, 1.9f);
        pitch_ = clamp_val(st.aim_pitch_rad, -1.35f, 1.35f);
    }

    void Run() {
        if (st_.dead) {
            Falls();
        } else {
            Legs();
            Aims();
            Holds();
        }
        key_ |= static_cast<uint32_t>(st_.gun & 7u) << 20u;
    }

    const Body& body() const { return b_; }
    const Hands& hands() const { return h_; }
    uint32_t key() const { return key_; }
    const char* what() const { return what_; }

private:
    const Pack& p_;
    const SoldierAntState& st_;
    Body b_;
    Hands h_;
    SoldierGait gait_;
    uint8_t now_ = 0u, was_ = 0u;
    float speed_ = 0.0f, walks_ = 0.0f, phase_ = 0.0f, off_ = 0.0f, pitch_ = 0.0f;
    bool has_gun_ = true;
    float flat_ = 0.0f;         // how much of the body lies on the ground
    float loose_ = 0.0f;        // the left hand is needed on the ground, the right one has the gun
    float runs_ = 0.0f;         // sprinting: the gun goes across the chest
    std::array<Place, 2> own_;  // where the hands are in the recording
    uint32_t key_ = 0u;
    const char* what_ = "stand";

    static Local stepping(const Move* const* loops, const SoldierGait::Step& s, float phase) {
        Local l = loops[s.a]->at(phase);
        return s.share > 0.02f ? mixed(l, loops[s.b]->at(phase), s.share) : l;
    }
    // Standing, kneeling or lying there, or on the way like that
    Local goes(uint8_t stance) const {
        const Local still = p_.still[stance]->at(0.0f);
        if (walks_ < 0.01f) return still;
        Local m;
        if (stance == 2u) {
            m = stepping(p_.crawl, gait_.walk, phase_);
        } else if (stance == 1u) {
            m = stepping(p_.sneak, gait_.walk, phase_);
        } else {
            if (gait_.sprints < 0.98f) {
                if (gait_.runs < 0.98f) m = stepping(p_.walk, gait_.walk, phase_);
                if (gait_.runs > 0.02f) m = gait_.runs < 0.98f ? mixed(m, stepping(p_.run, gait_.run, phase_), gait_.runs) : stepping(p_.run, gait_.run, phase_);
            }
            if (gait_.sprints > 0.02f) m = gait_.sprints < 0.98f ? mixed(m, p_.sprint->at(phase_), gait_.sprints) : p_.sprint->at(phase_);
        }
        return walks_ > 0.99f ? m : mixed(still, m, walks_);
    }

    // Up from the knee or down onto it: the feet go from one place to the other on their own
    void Kneels(float t) {
        Body from(p_), to(p_);
        from.put(goes(was_));
        to.put(goes(now_));
        b_.put(mixed(from.l, to.l, t));
        const size_t first = (to.x[FootL].z > to.x[FootR].z) == (now_ == 1u) ? kLeft : kRight; // one after the other: down the front one, up the one behind
        for (size_t side = 0u; side < 2u; ++side) {
            const size_t f = kLeg[side] + 2u;
            const float u = eased(clamp_val(side == first ? t / 0.55f : (t - 0.35f) / 0.65f, 0.0f, 1.0f));
            Vec3 at = lerp(from.x[f], to.x[f], u);
            const Vec3 d = to.x[f] - from.x[f];
            at.y += std::min(0.05f, 0.3f * std::hypot(d.x, d.z)) * 4.0f * u * (1.0f - u);
            b_.reach_leg(side, at, mixed(from.g[f], to.g[f], u));
        }
    }

    void Legs() {
        key_ = now_ | (st_.moving ? 4u : 0u);
        flat_ = now_ == 2u ? 1.0f : 0.0f;
        const bool flies = st_.airborne && now_ != 2u;
        bool done = false;
        if (flies) {
            const float share = clamp_val((st_.air_time >= 0.0f ? st_.air_time : 0.3f) / p_.hop->seconds, 0.0f, 1.0f);
            const float far = eased((speed_ - 1.5f) / 2.0f) * eased((st_.forward_dot + 0.2f) / 0.7f);
            const Local hop = mixed(p_.hop->at(share), goes(0u), 0.4f); // with a gun and a vest nobody gets their knees up that far
            b_.put(far < 0.02f ? hop : far > 0.98f ? p_.leap->at(share) : mixed(hop, p_.leap->at(share), far));
            key_ |= 64u;
            what_ = "jump";
            done = true;
        } else if (st_.stance_time >= 0.0f && was_ != now_) {
            if (now_ != 2u && was_ != 2u) {
                const float t = st_.stance_time / 0.36f;
                if (t < 1.0f) {
                    Kneels(eased(t));
                    key_ |= 1u << 7u;
                    what_ = now_ == 0u ? "rise" : "kneel";
                    done = true;
                }
            } else {
                const Move& m = now_ == 2u ? (st_.dives ? *p_.dive : *p_.down) : *p_.up;
                const float pace = now_ == 2u ? (st_.dives ? kDivePace : 1.25f) : 1.2f, knee = p_.still[1]->pictures[0].hips.y;
                const float begins = now_ == 2u && was_ == 1u ? m.lowest_until(knee + 0.05f) : 0.0f;
                float ends = 1.0f;
                if (now_ == 1u) for (size_t i = 0u; i < m.pictures.size(); ++i) if (m.pictures[i].hips.y > knee + 0.03f) { ends = static_cast<float>(i) / static_cast<float>(m.pictures.size() - 1u); break; }
                const float t = begins + st_.stance_time * pace / m.seconds, over = walks_ > 0.3f && now_ != 2u ? 0.40f : 0.25f;
                const float rest = now_ == 1u ? 0.30f : 0.0f; // the last bit onto the knee is their own way
                if (t < ends + rest) {
                    const float into = eased((t - (ends + rest - over)) / over);
                    const Local l = m.at(std::min(t, ends));
                    b_.put(into > 0.01f ? mixed(l, goes(now_), into) : l);
                    loose_ = eased((t - begins - 0.02f) / 0.14f) * (1.0f - into);
                    flat_ = now_ == 2u ? eased((t - 0.35f) / 0.4f) : 1.0f - eased((t - 0.15f) / 0.4f);
                    key_ |= (now_ == 2u ? (st_.dives ? 3u : 1u) : 2u) << 8u;
                    what_ = m.name.c_str();
                    done = true;
                }
            }
        } else if (st_.turn != 0u && st_.turn_time >= 0.0f && !st_.moving) {
            const Move& m = *p_.turns[now_][(st_.turn - 1u) & 3u];
            b_.put(m.at(st_.turn_time / m.seconds));
            key_ |= static_cast<uint32_t>(st_.turn & 7u) << 10u;
            what_ = m.name.c_str();
            done = true;
        }
        if (!done) {
            b_.put(goes(now_));
            static constexpr const char* kNames[3][2] = { { "stand", "walk" }, { "kneel", "sneak" }, { "lie", "crawl" } };
            what_ = kNames[now_][walks_ > 0.5f ? 1u : 0u];
            if (now_ == 0u && walks_ > 0.5f) what_ = gait_.sprints > 0.5f ? "sprint" : gait_.runs > 0.5f ? "run" : "walk";
            if (now_ == 2u) loose_ = walks_;
            Longer();
            Breathes();
        }
        if (st_.moving && !flies) key_ |= static_cast<uint32_t>(gait_.walk.share < 0.5f ? gait_.walk.a : gait_.walk.b) << 3u; // which way they go
        runs_ = now_ == 0u && !flies ? gait_.sprints * walks_ : 0.0f;
        if (flies) runs_ = 0.6f * eased((speed_ - 4.8f) / 1.2f);
        if (std::fabs(off_) > 1e-3f) b_.turn_all(turn(-off_, 0.0f));
        if (flat_ > 0.01f && (st_.rise_ahead != 0.0f || st_.rise_right != 0.0f)) b_.turn_all(turn(0.0f, -std::atan(st_.rise_ahead) * flat_, std::atan(st_.rise_right) * flat_));
        own_ = { b_.place(HandL), b_.place(HandR) };
    }

    // Steps longer than in the recording, for who goes faster than that
    void Longer() {
        const float k = 1.0f + (gait_.stretch - 1.0f) * walks_;
        if (k < 1.01f || now_ == 2u) return;
        const float a = std::atan2(st_.right_dot, st_.forward_dot);
        const Vec3 way{ std::sin(a), 0.0f, std::cos(a) };
        std::array<Vec3, 2> to{};
        std::array<Quat, 2> foot{};
        float drop = 0.0f;
        for (size_t side = 0u; side < 2u; ++side) {
            const Vec3 hip = b_.x[kLeg[side]], f = b_.x[kLeg[side] + 2u];
            foot[side] = b_.g[kLeg[side] + 2u];
            to[side] = f + way * (dot(f - hip, way) * (k - 1.0f));
            const float whole = p_.leg[side][0] + p_.leg[side][1] - 0.01f, flat = std::hypot(to[side].x - hip.x, to[side].z - hip.z);
            const float high = to[side].y + std::sqrt(std::max(0.0f, whole * whole - flat * flat));
            drop = std::max(drop, (hip.y - high) * (1.0f - eased((f.y - 0.16f) / 0.14f))); // a foot in the air does not pull
        }
        b_.l.hips.y -= std::min(drop, 0.10f);
        b_.settle(0u);
        for (size_t side = 0u; side < 2u; ++side) b_.reach_leg(side, to[side], foot[side]);
    }

    void Breathes() {
        const float t = st_.anim_time * (1.0f / 0.35f), in = std::sin(t * 1.75f), still = 1.0f - walks_;
        if (now_ == 0u && still > 0.05f) { // the weight goes from one leg to the other
            const std::array<Vec3, 2> at{ b_.x[FootL], b_.x[FootR] };
            const std::array<Quat, 2> foot{ b_.g[FootL], b_.g[FootR] };
            b_.l.hips.x += 0.010f * std::sin(t * 0.61f) * still;
            b_.l.hips.y -= 0.004f * (1.0f + std::sin(t * 1.22f)) * still;
            b_.settle(0u);
            for (size_t side = 0u; side < 2u; ++side) b_.reach_leg(side, at[side], foot[side]);
        }
        b_.turn_part(Spine2, turn(0.0f, -0.010f * in * (1.0f - 0.5f * flat_)));
        b_.turn_part(ClavL, turn(0.0f, 0.0f, -0.020f * in));
        b_.turn_part(ClavR, turn(0.0f, 0.0f, 0.020f * in));
    }

    void Aims() {
        // The hips turn a bit toward where they look, on feet that stay
        float aside = off_;
        if (std::fabs(off_) > 0.02f && flat_ < 0.5f && loose_ < 0.5f) {
            const std::array<Vec3, 2> at{ b_.x[FootL], b_.x[FootR] };
            const std::array<Quat, 2> foot{ b_.g[FootL], b_.g[FootR] };
            const float hips = (now_ == 1u ? 0.12f : 0.25f) * off_;
            b_.turn_part(Pelvis, turn(hips, 0.0f));
            for (size_t side = 0u; side < 2u; ++side) b_.reach_leg(side, at[side], foot[side]);
            aside -= hips;
        }
        const float bends = 1.0f - 0.8f * loose_;
        const float yaw = lerp(0.92f * aside, clamp_val(0.5f * aside, -0.45f, 0.45f), flat_) * bends;
        const float lean = -pitch_ * lerp(pitch_ > 0.0f ? 0.55f : 0.45f, pitch_ > 0.0f ? 0.30f : 0.10f, flat_) * bends;
        // A hit pushes the chest away from where it came
        float back = 0.0f, over = 0.0f, round = 0.0f;
        if (st_.hit_age >= 0.0f && st_.hit_age < 0.55f) {
            const float t = st_.hit_age, push = (t < 0.07f ? eased(t / 0.07f) : 1.0f - eased((t - 0.07f) / 0.48f)) * (st_.hit_row & 1u ? 0.8f : 1.0f);
            switch (st_.hit_dir_quad & 3u) {
            case 0u: back = -0.17f * push; round = ((st_.hit_row & 1u) != 0u ? -0.12f : 0.12f) * push; break;
            case 1u: back = 0.20f * push; break;
            case 2u: over = -0.14f * push; round = 0.14f * push; break;
            default: over = 0.14f * push; round = -0.14f * push; break;
            }
        }
        constexpr float kShare[3] = { 0.30f, 0.34f, 0.36f };
        for (size_t i = 0u; i < 3u; ++i) b_.turn_part(Spine1 + i, turn((yaw + round) * kShare[i], (lean + back) * kShare[i], over * kShare[i]));
        if (st_.reloading && has_gun_) b_.turn_part(Chest, turn(-0.10f * works(), 0.05f * works()));

        // The head looks where they aim, with the cheek on the gun if they do
        const float cheek = st_.aiming && has_gun_ && !gun_of(st_).on_shoulder && gun_of(st_).fists == 0.0f ? 1.0f - runs_ : 0.0f;
        float down = -0.92f * pitch_ + 0.10f * cheek + 0.05f;
        if (st_.reloading) down += 0.22f * works();
        const float leans = has_gun_ && gun_of(st_).on_shoulder ? 1.0f - runs_ : 0.0f; // beside the tube, to look through what sits on its left
        const Quat want = turn(0.0f, down + 0.10f * leans, -0.20f * cheek + 0.14f * leans);
        const float holds = (1.0f - 0.30f * runs_) * (1.0f - 0.45f * loose_ * (now_ == 2u && walks_ > 0.5f ? 0.0f : 1.0f));
        const auto turns = [&](float most) {
            const Quat d = want * back_of(b_.since(Head));
            const float a = 2.0f * std::acos(clamp_val(std::fabs(d.w), 0.0f, 1.0f));
            return share_of(d, holds * (a > most ? most / a : 1.0f));
        };
        b_.turn_part(Neck, share_of(turns(1.5f), 0.5f));
        b_.turn_part(Head, turns(1.0f));
    }

    // How far the hands are at work on the gun: 0..1..0 over the whole of a reload
    float works() const {
        const float t = loads();
        return t < 0.0f ? 0.0f : eased(t / 0.14f) * (1.0f - eased((t - 0.84f) / 0.16f));
    }
    float loads() const { // share of a reload that is over, below 0: none
        if (!st_.reloading) return -1.0f;
        return clamp_val(st_.reload_time / std::max(0.4f, st_.reload_length > 0.0f ? st_.reload_length : 1.85f), 0.0f, 1.0f);
    }

    Vec3 between_shoulders() const { return (b_.x[UpperL] + b_.x[UpperR]) * 0.5f; }

    // The gun in the shoulder, pointed where they aim
    Place aimed(const GunHold& h) const {
        const Quat a = turn(0.0f, -pitch_), u = back_of(a);
        const Vec3 pocket = b_.x[UpperR] + turned(b_.since(Chest), { -0.045f, -0.005f, 0.085f });
        const Vec3 eye = b_.x[Head] + turned(b_.since(Head), { h.on_shoulder ? 0.0f : 0.030f, 0.075f, 0.095f });
        const Vec3 s = turned(u, pocket), e = turned(u, eye);
        const float looks = st_.aiming ? 1.0f - runs_ : 0.0f;
        Vec3 o;
        if (h.on_shoulder) {
            const Vec3 top = turned(u, b_.x[UpperR]);
            o = { lerp(top.x - 0.02f, std::max(e.x - h.sight.x, top.x - 0.06f), looks), top.y + 0.058f, top.z - h.butt.z };
        } else if (h.fists > 0.0f) {
            const Vec3 m = turned(u, between_shoulders());
            o = { lerp(lerp(m.x, e.x, 0.5f), e.x, looks), e.y - h.sight.y - 0.16f * (1.0f - looks), m.z + lerp(0.36f, h.fists, looks) - h.grip.z };
        } else {
            const float low = std::min(s.y - h.butt.y + 0.015f, e.y - h.sight.y - 0.05f), high = clamp_val(e.y - h.sight.y, low, s.y - h.butt.y + 0.10f);
            o = { lerp(lerp(s.x, e.x, 0.3f), e.x - h.sight.x, looks), lerp(low, high, looks), s.z - h.butt.z };
        }
        Place g{ a, turned(a, o) };
        const float jogs = now_ == 0u ? gait_.runs * walks_ * (1.0f - runs_) * (1.0f - looks) : 0.0f; // it hangs a little lower at a run
        if (jogs > 0.01f) {
            const Quat dip = turn(-0.10f * jogs, 0.13f * jogs);
            const Vec3 at = g(h.butt);
            g.turn = (g.turn * dip).normalized();
            g.at = at - turned(g.turn, h.butt) + Vec3{ 0.0f, -0.03f * jogs + 0.006f * jogs * std::sin(2.0f * kRound * phase_), 0.0f };
        }
        return g;
    }
    // Across the chest, for who runs as fast as they can: it swings with the shoulders
    Place across(const GunHold& h) const {
        const float s = std::sin(kRound * phase_), d = std::sin(2.0f * kRound * phase_);
        const Quat c = b_.since(Chest);
        const Quat way = (c * turn(h.on_shoulder ? -0.75f : -0.98f, -0.42f + 0.05f * d, 0.25f) * turn(0.07f * s, 0.0f)).normalized();
        const Vec3 grip = between_shoulders() + turned(c, { 0.150f + 0.02f * s, -0.290f + 0.012f * d, 0.215f + 0.03f * s });
        return { way, grip - turned(way, h.grip) };
    }
    // Level in the right hand, which has its own way to go
    Place carried(const GunHold& h) const {
        const Quat way = turn(-0.12f, -0.04f);
        const Place on = right_on(p_, h);
        Vec3 wrist = own_[kRight].at;
        wrist.y = std::max(wrist.y, 0.155f);
        return { way, wrist - turned(way, on.at) };
    }

    void Holds() {
        const GunHold& h = gun_of(st_);
        if (!has_gun_) {
            Bare();
            return;
        }
        Place g = aimed(h);
        if (runs_ > 0.01f) g = mixed(g, across(h), runs_);
        if (loose_ > 0.01f) g = mixed(g, carried(h), loose_);

        // Kick
        if (st_.shot_age >= 0.0f && st_.shot_age < 0.16f) {
            const float t = st_.shot_age, k = t < 0.02f ? t / 0.02f : 1.0f - eased((t - 0.02f) / 0.14f);
            const Vec3 at = g(h.butt);
            g.turn = (g.turn * turn(0.0f, -h.kick * k)).normalized();
            g.at = at - turned(g.turn, h.butt) + turned(g.turn, { 0.0f, 0.0f, -0.018f * k });
        }
        // Out from below when they have just taken it
        if (st_.draw_time >= 0.0f && st_.draw_time < 0.5f) {
            const float k = 1.0f - eased(st_.draw_time / 0.5f);
            const Vec3 at = g(h.grip) + Vec3{ 0.04f * k, -0.22f * k, -0.05f * k };
            g.turn = (g.turn * turn(-0.35f * k, 0.8f * k)).normalized();
            g.at = at - turned(g.turn, h.grip);
        }
        const float work = works();
        if (work > 0.0f) {
            const Vec3 at = g(h.grip) + Vec3{ -0.02f * work, -0.035f * work, 0.0f };
            g.turn = (g.turn * turn(-0.16f * work, -0.16f * work, -0.32f * work)).normalized();
            g.at = at - turned(g.turn, h.grip);
        }

        // One hand throws or puts something down: the other one keeps the gun
        const float throws = st_.throw_time >= 0.0f ? eased(st_.throw_time / 0.14f) * (1.0f - eased((st_.throw_time - 0.95f) / 0.25f)) : 0.0f;
        const float puts = st_.put_time >= 0.0f ? eased(st_.put_time / 0.22f) * (1.0f - eased((st_.put_time - 0.75f) / 0.35f)) : 0.0f;
        const float away = std::max({ throws, puts, st_.paddles_time >= 0.0f ? 1.0f : 0.0f });
        if (away > 0.01f && loose_ < 0.5f) {
            if (throws > 0.01f) {
                const Local t = p_.throws->at(st_.throw_time * 0.9f / p_.throws->seconds);
                for (const size_t k : { static_cast<size_t>(Chest), static_cast<size_t>(ClavR), static_cast<size_t>(UpperR), static_cast<size_t>(LowerR), static_cast<size_t>(HandR) }) {
                    b_.l.q[k] = mixed(b_.l.q[k], t.q[k], k == Chest ? 0.6f * throws : throws);
                }
                b_.settle(Chest);
            }
            const Quat c = b_.since(Chest), way = (c * turn(-0.75f, -0.55f, 0.3f)).normalized();
            const float z = 0.5f * (h.guard.z + h.guard_back);
            const Vec3 at = between_shoulders() + turned(c, { -0.10f, -0.27f, 0.24f });
            g = mixed(g, Place{ way, at - turned(way, { h.guard.x, h.guard.y, z }) }, away);
        }

        h_.gun = g;
        // The right hand
        Place right = g * right_on(p_, h);
        const float floor = 0.045f;
        const Quat c = b_.since(Chest);
        if (away > 0.01f && loose_ < 0.5f) {
            Place other = b_.place(HandR);
            if (throws < puts || st_.paddles_time >= 0.0f) {
                const float low = b_.x[Pelvis].y - (now_ == 0u ? 0.25f : 0.20f);
                other = holding(p_, kRight, { 0.10f, std::max(0.12f, low), 0.52f }, { -0.1f, -0.35f, 0.9f }, { -0.5f, -0.85f, 0.0f });
            }
            if (throws >= puts && away > 0.98f) {
                own_[kRight] = other; // the arm is there already
            } else {
                right = mixed(right, other, away);
                b_.reach_arm(kRight, right.at, right.turn, turned(c, { 0.55f, -0.80f, -0.15f }), floor);
            }
            h_.on[kRight] = 1.0f - away;
            h_.shut[kRight] = Pack::Fist;
        } else {
            b_.shrug(kRight, right.at);
            const Vec3 pole = lerp(Vec3{ 0.50f, -0.85f, -0.10f }, Vec3{ 0.90f, -0.35f, -0.10f }, std::max(flat_, 0.6f * runs_));
            b_.reach_arm(kRight, right.at, right.turn, turned(turn(0.0f, 0.0f), pole), floor);
        }

        // The left one, as far ahead on the gun as it gets
        Place left = g * left_on(p_, h, h.guard.z);
        b_.shrug(kLeft, left.at);
        if (h.guard.z > h.guard_back) {
            const float most = 0.985f * (p_.arm[kLeft][0] + p_.arm[kLeft][1]);
            const Vec3 along = turned(g.turn, { 0.0f, 0.0f, 1.0f }), from = left.at - b_.x[UpperL];
            const float ahead = dot(from, along), beside = length_sq(from) - ahead * ahead;
            const float farthest = std::sqrt(std::max(0.0f, most * most - beside)) - ahead; // so much further it could go
            left = g * left_on(p_, h, clamp_val(h.guard.z + std::min(0.0f, farthest), h.guard_back, h.guard.z));
        }
        h_.shut[kLeft] = static_cast<uint8_t>(h.upright ? Pack::Grip : Pack::Under);
        if (work > 0.0f) left = Loads(g, h, left);
        const float free = loose_;
        if (free > 0.01f) {
            left = mixed(left, own_[kLeft], free);
            h_.on[kLeft] = 1.0f - free;
            if (free > 0.5f) h_.shut[kLeft] = Pack::Flat;
        }
        const Vec3 pole = lerp(Vec3{ -0.42f, -0.90f, 0.05f }, Vec3{ -0.90f, -0.35f, 0.0f }, std::max(flat_, 0.7f * runs_));
        b_.reach_arm(kLeft, left.at, left.turn, pole, floor);
        if (st_.aiming) key_ |= 1u << 13u;
        if (st_.reloading) key_ |= 1u << 14u;
        if (throws > 0.0f) key_ |= 1u << 15u;
        if (puts > 0.0f) key_ |= 1u << 17u;
        if (st_.paddles_time >= 0.0f) key_ |= 1u << 18u;
    }

    // The left hand takes the old magazine out, a new one from the belt, and pulls the bolt
    Place Loads(const Place& g, const GunHold& h, const Place& home) {
        const float t = loads();
        const auto on = [&](const Vec3& at) { return g * holding(p_, kLeft, at, { 0.45f, 0.35f, 0.82f }, { 0.75f, 0.60f, -0.25f }); };
        const Quat c = b_.since(Pelvis);
        const Place belt = holding(p_, kLeft, b_.x[Pelvis] + turned(turn(0.0f, 0.0f), { -0.19f, 0.10f, 0.10f }), { 0.35f, -0.80f, 0.35f }, { 0.75f, 0.25f, -0.40f });
        (void)c;
        struct Key { float when; Place at; };
        const Key keys[] = {
            { 0.00f, home }, { 0.17f, on(h.magazine) }, { 0.23f, on(h.magazine) }, { 0.32f, on(h.magazine + Vec3{ -0.02f, -0.17f, 0.02f }) }, { 0.45f, belt }, { 0.51f, belt },
            { 0.64f, on(h.magazine + Vec3{ -0.02f, -0.12f, 0.02f }) }, { 0.70f, on(h.magazine) }, { 0.74f, on(h.magazine) }, { 0.83f, on(h.bolt + Vec3{ 0.0f, 0.0f, 0.05f }) },
            { 0.88f, on(h.bolt + Vec3{ 0.0f, 0.0f, -0.03f }) }, { 1.00f, home }
        };
        if (t > 0.12f && t < 0.93f) h_.shut[kLeft] = Pack::Grip;
        for (size_t i = 1u; i < std::size(keys); ++i) {
            if (t < keys[i].when) return mixed(keys[i - 1u].at, keys[i].at, eased((t - keys[i - 1u].when) / (keys[i].when - keys[i - 1u].when)));
        }
        return home;
    }

    // No gun: a knife in the right fist, or nothing
    void Bare() {
        key_ |= 1u << 16u;
        h_.shut = { Pack::Flat, Pack::Fist };
        const Quat c = b_.since(Chest);
        const Vec3 m = between_shoulders();
        const float s = std::sin(kRound * phase_) * walks_, wide = now_ == 0u ? lerp(0.05f, 0.20f, gait_.sprints) + 0.04f * gait_.runs : 0.03f;
        std::array<Place, 2> to{
            holding(p_, kLeft, m + turned(c, { -0.24f, -0.40f + 0.05f * s, 0.24f + wide * s }), { 0.35f, 0.10f, 0.92f }, { 0.90f, -0.30f, -0.2f }),
            holding(p_, kRight, m + turned(c, { 0.22f, -0.36f - 0.05f * s, 0.30f - wide * s }), { -0.25f, 0.15f, 0.95f }, { -0.95f, -0.15f, 0.0f })
        };
        if (loose_ > 0.01f) for (size_t side = 0u; side < 2u; ++side) to[side] = mixed(to[side], own_[side], loose_);
        for (size_t side = 0u; side < 2u; ++side) {
            const float x = side == kLeft ? -1.0f : 1.0f;
            b_.reach_arm(side, to[side].at, to[side].turn, lerp(Vec3{ 0.55f * x, -0.80f, -0.25f }, Vec3{ 0.90f * x, -0.35f, 0.0f }, flat_), 0.045f);
        }
        if (st_.melee && st_.melee_time < 0.85f && now_ != 2u) {
            const float share = eased(st_.melee_time / 0.08f) * (1.0f - eased((st_.melee_time - 0.62f) / 0.22f));
            const Local cut = p_.slash->at(st_.melee_time / p_.slash->seconds);
            for (const size_t k : { static_cast<size_t>(Spine2), static_cast<size_t>(Chest), static_cast<size_t>(ClavL), static_cast<size_t>(UpperL), static_cast<size_t>(LowerL), static_cast<size_t>(HandL),
                                    static_cast<size_t>(ClavR), static_cast<size_t>(UpperR), static_cast<size_t>(LowerR), static_cast<size_t>(HandR) }) {
                b_.l.q[k] = mixed(b_.l.q[k], cut.q[k], k <= Chest ? 0.7f * share : share);
            }
            b_.settle(Spine2);
            key_ |= 1u << 19u;
        }
        h_.on = { 0.0f, 0.0f };
        h_.gun = b_.place(HandR) * back_of(right_on(p_, kGuns[0]));
        h_.led = true;
    }

    void Falls() {
        const uint32_t third = st_.death_variant % 3u, side = st_.hit_dir_quad & 3u;
        const Move* m = nullptr;
        if (now_ == 1u) m = p_.fall_low;
        else if (st_.explosive_death || side == 0u) m = third == 2u && !st_.explosive_death ? p_.fall_knees : p_.fall_back;
        else if (side == 1u) m = third == 2u ? p_.fall_knees : p_.fall_front;
        else m = third == 0u ? p_.fall_knees : (third == 1u ? p_.fall_back : p_.fall_front);
        const float t = std::max(0.0f, st_.death_time);
        if (now_ == 2u) {
            // Who lies already just goes limp: like somebody who has fallen onto the face, in the same place
            m = p_.fall_front;
            Local l = m->pictures.back();
            const Local lies = p_.still[2]->at(0.0f);
            l.hips.x = lies.hips.x;
            l.hips.z = lies.hips.z;
            b_.put(mixed(lies, l, eased(t / 0.6f)));
        } else {
            b_.put(m->at(t / m->seconds));
            const float u = clamp_val((t - 0.85f * m->seconds) / 0.42f, 0.0f, 1.0f);
            for (size_t leg = 0u; leg < 2u && u > 0.0f; ++leg) b_.drop_leg(leg, u * u * (1.6f - 0.6f * u));
        }
        what_ = m->name.c_str();
        flat_ = now_ == 2u ? 1.0f : eased((t / m->seconds - 0.3f) / 0.4f);
        if (flat_ > 0.01f && (st_.rise_ahead != 0.0f || st_.rise_right != 0.0f)) b_.turn_all(turn(0.0f, -std::atan(st_.rise_ahead) * flat_, std::atan(st_.rise_right) * flat_));
        key_ = 0x100000u | static_cast<uint32_t>(m == p_.fall_back ? 1u : m == p_.fall_front ? 2u : m == p_.fall_knees ? 3u : 4u) | (now_ == 2u ? 8u : 0u);
        key_ |= 0x40000000u;
        h_.gun = b_.place(HandR) * back_of(right_on(p_, gun_of(st_)));
        h_.on = { 0.0f, 0.0f };
        h_.shut = { Pack::Flat, Pack::Under };
        h_.led = true;
    }
};

void write_pose(const Body& b, const Hands& h, std::vector<BoneTrs>& pose) {
    const Pack& p = b.p;
    pose = p.skel.local_bind_trs;
    for (size_t k = 0u; k < kParts; ++k) {
        BoneTrs& t = pose[p.bone[k]];
        t.rotation = b.l.q[k];
        t.translation = k == 0u ? b.l.hips : p.off[k];
    }
    for (size_t side = 0u; side < 2u; ++side) for (size_t k = 0u; k < 15u; ++k) pose[p.fingers[side][k]].rotation = p.closed[h.shut[side]][side][k];
    if (p.gun >= 0) {
        BoneTrs& t = pose[static_cast<size_t>(p.gun)];
        t.rotation = h.gun.turn;
        t.translation = h.gun.at;
    }
}

BoneTrs kept(const Place& a) {
    BoneTrs t{};
    t.rotation = a.turn;
    t.translation = a.at;
    return t;
}
Place kept(const BoneTrs& t) { return { t.rotation, t.translation }; }

// ---------------------------------------------------------------------------------------------------------------------
// The arms of a model onto those of the skeleton
// ---------------------------------------------------------------------------------------------------------------------

constexpr size_t kLinePoints = 36u;
using ArmLine = std::array<Vec3, kLinePoints>;

// The middle of an arm from the shoulder to the tips of the fingers, by its shape alone. All of it on the right side.
// `looks`: the way the skin looks at each of them. An arm's skin looks away from its middle, that of a pouch beside it looks at it.
bool line_of_arm(const std::vector<Vec3>& all, const std::vector<Vec3>& looks, ArmLine& at, float& whole) {
    Vec3 tip{ 0.0f, 9.0f, 0.0f };
    for (const Vec3& q : all) if (q.x > 0.36f && q.y > 0.6f && q.y < 1.2f && q.y < tip.y) tip = q;
    if (tip.y > 1.2f) return false;
    std::vector<size_t> near;
    for (size_t i = 0u; i < all.size(); ++i) if (all[i].x > 0.10f && all[i].y > tip.y - 0.05f && all[i].y < 1.60f) near.push_back(i);
    const Vec3 shoulder{ 0.215f, 1.405f, -0.020f };
    constexpr float kLast = static_cast<float>(kLinePoints - 1u);
    for (size_t i = 0u; i < kLinePoints; ++i) at[i] = lerp(shoulder, tip, static_cast<float>(i) / kLast);
    const auto edge = [](int i) { return static_cast<size_t>(clamp_val(i, 0, static_cast<int>(kLinePoints) - 1)); };
    const auto smoothed = [&](const ArmLine& v, const std::array<float, 5>& w) {
        ArmLine s{};
        for (int i = 0; i < static_cast<int>(kLinePoints); ++i) for (int k = 0; k < 5; ++k) s[static_cast<size_t>(i)] += v[edge(i + k - 2)] * w[static_cast<size_t>(k)];
        return s;
    };
    float wide = 0.15f;
    std::vector<float> xs, ys;
    for (int round = 0; round < 8; ++round) {
        ArmLine way{};
        for (int i = 0; i < static_cast<int>(kLinePoints); ++i) way[static_cast<size_t>(i)] = normalize(at[edge(i + 1)] - at[edge(i - 1)]);
        way = smoothed(way, { 0.2f, 0.2f, 0.2f, 0.2f, 0.2f });
        ArmLine next = at;
        for (size_t i = 0u; i < kLinePoints; ++i) {
            const Vec3 d = normalize(way[i]), a = normalize(cross(d, { 0.0f, 0.0f, 1.0f })), b = cross(d, a);
            xs.clear();
            ys.clear();
            for (const size_t v : near) {
                const Vec3 o = all[v] - at[i];
                if (std::fabs(dot(o, d)) > 0.016f || dot(o, looks[v]) < 0.35f * length(o)) continue;
                const float x = dot(o, a), y = dot(o, b);
                if (x * x + y * y > wide * wide) continue;
                xs.push_back(x);
                ys.push_back(y);
            }
            if (xs.size() < 12u) continue;
            const auto middle = [](std::vector<float>& v) {
                const size_t lo = v.size() / 50u, hi = v.size() - 1u - lo;
                std::nth_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(lo), v.end());
                const float l = v[lo];
                std::nth_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(hi), v.end());
                return 0.5f * (l + v[hi]);
            };
            next[i] = at[i] + a * (0.7f * middle(xs)) + b * (0.7f * middle(ys));
        }
        next = smoothed(next, { 1.0f / 9.0f, 2.0f / 9.0f, 3.0f / 9.0f, 2.0f / 9.0f, 1.0f / 9.0f });
        next.back() = lerp(tip, next.back(), 0.5f);
        std::array<float, kLinePoints> far{};
        for (size_t i = 1u; i < kLinePoints; ++i) far[i] = far[i - 1u] + length(next[i] - next[i - 1u]);
        whole = far.back();
        size_t k = 0u;
        for (size_t i = 0u; i < kLinePoints; ++i) {
            const float w = whole * static_cast<float>(i) / kLast;
            while (k + 2u < kLinePoints && far[k + 1u] < w) ++k;
            at[i] = lerp(next[k], next[k + 1u], clamp_val((w - far[k]) / std::max(1e-5f, far[k + 1u] - far[k]), 0.0f, 1.0f));
        }
        wide = std::max(0.125f, wide - 0.01f);
    }
    return whole > 0.45f && whole < 0.85f;
}

struct ArmFit { // the three pieces of an arm: from where they are in the model to where they are in the skeleton
    ArmLine line;
    float whole = 0.0f, elbow = 0.0f, wrist = 0.0f; // m from the shoulder, along the line
    std::array<Place, 3> from, to;
    std::array<float, 3> longer{ 1.0f, 1.0f, 1.0f };

    Vec3 along(float share) const {
        const float f = clamp_val(share, 0.0f, 1.0f) * static_cast<float>(kLinePoints - 1u);
        const size_t i = std::min(static_cast<size_t>(f), kLinePoints - 2u);
        return lerp(line[i], line[i + 1u], f - static_cast<float>(i));
    }
    Vec3 moved(size_t k, const Vec3& v) const {
        Vec3 q = turned(back_of(from[k].turn), v - from[k].at);
        q.x *= longer[k];
        return to[k](q);
    }
};

bool fit_of_arm(const Pack& p, const std::vector<Vec3>& all, const std::vector<Vec3>& looks, ArmFit& f) {
    if (!line_of_arm(all, looks, f.line, f.whole)) return false;
    const Vec3 up{ 0.0f, 0.0f, 1.0f }, s = p.bind_at[UpperR], w = f.along(0.715f), t = f.line.back();
    float best = 9.0f, share = 0.42f;
    for (int i = 0; i <= 80; ++i) {
        const float u = 0.2f + 0.005f * static_cast<float>(i), a = length(f.along(u) - s), b = length(w - f.along(u)), miss = std::fabs(a - 0.55f * (a + b));
        if (miss < best) { best = miss; share = u; }
    }
    const Vec3 e = f.along(share);
    f.elbow = share * f.whole;
    f.wrist = 0.715f * f.whole;
    const Vec3 hand = turned(p.hand_axes[kRight], { 1.0f, 0.0f, 0.0f });
    f.from = { Place{ frame(e - s, up), s }, Place{ frame(w - e, up), e }, Place{ frame(t - w, up), w } };
    f.to = { Place{ frame(p.bind_at[LowerR] - s, up), s }, Place{ frame(p.bind_at[HandR] - p.bind_at[LowerR], up), p.bind_at[LowerR] }, Place{ frame(hand, up), p.bind_at[HandR] } };
    f.longer = { p.arm[kRight][0] / std::max(0.1f, length(e - s)), p.arm[kRight][1] / std::max(0.1f, length(w - e)), clamp_val(0.176f / std::max(0.05f, length(t - w)), 0.88f, 1.14f) };
    return true;
}
} // namespace

bool HasSoldierMoves() { return the_pack().loaded; }
void TeachTheDive(TcMovementRules& rules) {
    const Pack& p = the_pack();
    if (!p.loaded || p.dive->way.size() < 2u || !rules.dive.path.empty()) return;
    const size_t last = p.dive->way.size() - 1u;
    for (size_t i = 0u; i <= last; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(last);
        rules.dive.path.push_back({ t * p.dive->seconds / kDivePace, { 0.0f, 0.0f, p.dive->way[i] * kDiveReach } });
    }
}

const TcSkeleton& SoldierMovesSkeleton() { return the_pack().skel; }

void FillSoldierMovesBank(TcSoldierAnimBank& bank) {
    const Pack& p = the_pack();
    if (!p.loaded) return;
    bank = TcSoldierAnimBank{};
    for (auto& h : bank.moves) h.fill(-1);
    bank.bank_mp.name = "turncoat_soldier_moves";
    for (const Move& m : p.moves) {
        AntClip c;
        c.name = m.name;
        c.frame_count = static_cast<uint32_t>(m.pictures.size());
        c.fps = static_cast<float>(std::max<size_t>(2u, m.pictures.size()) - 1u) / m.seconds;
        c.looping = m.loops;
        if (m.name == "stand") for (auto& h : bank.moves) h[static_cast<size_t>(TcSoldierAnimClipId::StandIdle)] = static_cast<int32_t>(bank.bank_mp.clips.size());
        bank.bank_mp.clips.push_back(std::move(c));
    }
    for (auto& hold : bank.turns) {
        for (size_t s = 0u; s < 3u; ++s) {
            for (size_t k = 0u; k < 4u; ++k) {
                const Move& m = *p.turns[s][k];
                if (m.way.size() != hold[s][k].way.size()) continue;
                hold[s][k].seconds = m.seconds;
                std::copy(m.way.begin(), m.way.end(), hold[s][k].way.begin());
            }
        }
    }
    bank.hips_bone = p.skel.find_bone("pelvis");
    bank.right_hand_bone = p.skel.find_bone("hand_r");
    bank.wep_root_bone = p.gun;
    bank.resolved_clip_count = static_cast<uint32_t>(p.moves.size());
}

// ---------------------------------------------------------------------------------------------------------------------

void PoseSoldier(const SoldierAntState& state, std::vector<BoneTrs>& pose, const char** what, uint32_t* kind) {
    const Pack& p = the_pack();
    if (!p.loaded) return;
    Doing d(p, state);
    d.Run();
    write_pose(d.body(), d.hands(), pose);
    if (what) *what = d.what();
    if (kind) *kind = d.key();
}

void CarrySoldierOver(TcPoseBlend& blend, const SoldierAntState& state, std::vector<BoneTrs>& pose, uint32_t kind, float dt) {
    const Pack& p = the_pack();
    if (!p.loaded || p.gun < 0 || pose.size() != p.skel.bone_names.size()) return;
    const size_t gun = static_cast<size_t>(p.gun);
    const auto body_of = [&](const std::vector<BoneTrs>& from) {
        Body b(p);
        for (size_t k = 0u; k < kParts; ++k) b.l.q[k] = from[p.bone[k]].rotation;
        b.l.hips = from[p.bone[Pelvis]].translation;
        b.settle(0u);
        return b;
    };
    // The hands are on the gun, or the gun goes with the right hand
    const bool led = state.dead || state.melee || state.gun == kNoGun;
    const bool ground = state.stance == 2u || (state.stance_time >= 0.0f && state.stance_time < 1.2f && state.stance_before == 2u);
    const std::array<float, 2> on{ led || (ground && (state.moving || state.stance_time >= 0.0f)) ? 0.0f : 1.0f,
                                   led || state.throw_time >= 0.0f || state.put_time >= 0.0f || state.paddles_time >= 0.0f ? 0.0f : 1.0f };

    const bool known = blend.shown.size() == pose.size();
    const bool flies = state.airborne && !state.dead;
    blend.age += dt;
    Body b = body_of(pose);
    Place held = kept(pose[gun]);
    std::array<Place, 2> hand{ back_of(held) * b.place(HandL), back_of(held) * b.place(HandR) }; // as the gun sees them
    const auto feet_point = [&](const Vec3& v) { // from where they look to where their feet point
        const float s = std::sin(state.aim_yaw_offset_rad), c = std::cos(state.aim_yaw_offset_rad);
        return Vec3{ v.x * c + v.z * s, v.y, v.z * c - v.x * s };
    };
    const auto look_point = [&](const Vec3& v) {
        const float s = std::sin(state.aim_yaw_offset_rad), c = std::cos(state.aim_yaw_offset_rad);
        return Vec3{ v.x * c - v.z * s, v.y, v.z * c + v.x * s };
    };

    if (!known) {
        blend.length = 0.0f;
        blend.feet_age = blend.landed = -1.0f;
    } else if (kind != blend.kind) {
        const Body was = body_of(blend.shown);
        blend.off.resize(kParts + 1u);
        for (size_t k = 0u; k < kParts; ++k) blend.off[k].rotation = (was.l.q[k] * back_of(b.l.q[k])).normalized();
        blend.off[0].translation = was.l.hips - b.l.hips;
        // The gun as the chest sees it
        const Place chest_was = was.place(Chest), chest = b.place(Chest), gun_was = kept(blend.shown[gun]);
        const Place a = back_of(chest_was) * gun_was, c = back_of(chest) * held;
        blend.off[kParts].rotation = (a.turn * back_of(c.turn)).normalized();
        blend.off[kParts].translation = a.at - c.at;
        for (size_t side = 0u; side < 2u; ++side) {
            blend.hand_was[side] = kept(back_of(gun_was) * was.place(side == kLeft ? HandL : HandR));
            blend.on_was[side] = blend.on[side];
        }
        const bool falls = state.dead && (blend.kind & 0x40000000u) == 0u;
        blend.age = dt;
        blend.length = falls ? 0.16f : ((kind ^ blend.kind) & 0x700u) != 0u ? 0.20f : 0.24f;
        if (known && !flies && !state.dead && (blend.kind & 64u) != 0u && (kind & 64u) == 0u && state.stance != 2u) blend.landed = 0.0f;
    }
    if (known && !state.dead && blend.feet_age < 0.0f && state.stop_time >= 0.0f && blend.stop_time < 0.0f && state.stance != 2u && !flies) {
        // Who comes to a halt puts one foot after the other where it belongs
        const Body was = body_of(blend.shown);
        blend.feet_age = 0.0f;
        blend.feet = { feet_point(was.x[FootL]), feet_point(was.x[FootR]) };
        blend.first_foot = blend.feet[0].y > blend.feet[1].y ? 0u : 1u; // the one that is in the air
    }
    blend.kind = kind;
    blend.stop_time = state.stop_time;
    blend.on = on;

    const std::array<Vec3, 2> there{ b.x[FootL], b.x[FootR] };
    const std::array<Quat, 2> foot{ b.g[FootL], b.g[FootR] };
    bool moved = false;
    std::array<float, 2> share = on;
    if (blend.length > 0.0f) {
        const float left = 1.0f - eased(blend.age / blend.length);
        if (left <= 0.001f) {
            blend.length = 0.0f;
        } else {
            const Place seen = back_of(b.place(Chest)) * held;
            for (size_t k = 0u; k < kParts; ++k) b.l.q[k] = (share_of(blend.off[k].rotation, left) * b.l.q[k]).normalized();
            b.l.hips += blend.off[0].translation * left;
            b.settle(0u);
            held = b.place(Chest) * Place{ (share_of(blend.off[kParts].rotation, left) * seen.turn).normalized(), seen.at + blend.off[kParts].translation * left };
            for (size_t side = 0u; side < 2u; ++side) {
                share[side] = lerp(on[side], blend.on_was[side], left);
                if (on[side] < 0.5f) hand[side] = kept(blend.hand_was[side]); // where it was on the gun
            }
            moved = true;
        }
    }
    if (blend.landed >= 0.0f) {
        blend.landed += dt;
        const float t = blend.landed / 0.34f;
        if (t >= 1.0f) {
            blend.landed = -1.0f;
        } else { // the knees take it
            const float dip = 0.085f * std::sin(3.14159265f * std::sqrt(t)) * (1.0f - 0.3f * t);
            const std::array<Vec3, 2> at{ b.x[FootL], b.x[FootR] };
            const std::array<Quat, 2> turn_of{ b.g[FootL], b.g[FootR] };
            b.l.hips.y -= dip;
            b.settle(0u);
            for (size_t side = 0u; side < 2u; ++side) b.reach_leg(side, at[side], turn_of[side]);
            held.at.y -= dip;
            moved = true;
        }
    }
    if (blend.feet_age >= 0.0f) {
        constexpr float kEach = 0.24f, kNext = 0.13f; // s for one foot, and until the other one follows
        blend.feet_age += dt;
        if (state.stop_time < 0.0f || state.stance == 2u || flies || state.dead || blend.feet_age > kEach + kNext) {
            blend.feet_age = -1.0f;
        } else {
            for (size_t side = 0u; side < 2u; ++side) {
                const Vec3 was = look_point(blend.feet[side]);
                const float t = clamp_val((blend.feet_age - (side == blend.first_foot ? 0.0f : kNext)) / kEach, 0.0f, 1.0f);
                Vec3 at = lerp(was, there[side], eased(t));
                at.y += std::min(0.09f, 0.3f * std::hypot(there[side].x - was.x, there[side].z - was.z)) * 4.0f * t * (1.0f - t);
                b.reach_leg(side, at, mixed(b.g[kLeg[side] + 2u], foot[side], t));
            }
            moved = true;
        }
    }
    if (!flies && !state.dead) { // going from one thing over into the next, no knee goes through the ground
        const auto high = [&](size_t k) { return b.x[k].y - state.rise_ahead * b.x[k].z - state.rise_right * b.x[k].x; };
        const float under = std::min(0.15f, 0.05f - std::min(high(kLeg[kLeft] + 1u), high(kLeg[kRight] + 1u)));
        if (under > 0.002f) {
            b.l.hips.y += under;
            b.settle(0u);
            held.at.y += under;
            moved = true;
        }
    }
    if (moved) {
        if (led) {
            held = b.place(HandR) * back_of(hand[kRight]);
            if (on[kRight] < 0.5f) held = b.place(HandR) * back_of(back_of(kept(pose[gun])) * body_of(pose).place(HandR));
        }
        for (size_t side = 0u; side < 2u; ++side) {
            if (share[side] < 0.01f || (led && side == kRight)) continue;
            const size_t h = side == kLeft ? HandL : HandR;
            const Place to = mixed(b.place(h), held * hand[side], share[side]);
            b.reach_arm(side, to.at, to.turn, b.x[h - 1u] - (b.x[h] + b.x[h - 2u]) * 0.5f, 0.045f); // the elbow stays on its side
        }
        for (size_t k = 0u; k < kParts; ++k) pose[p.bone[k]].rotation = b.l.q[k];
        pose[p.bone[Pelvis]].translation = b.l.hips;
        pose[gun].rotation = held.turn;
        pose[gun].translation = held.at;
        if (blend.length > 0.0f && known) { // fingers open and close as well
            const float t = eased(blend.age / blend.length);
            for (size_t side = 0u; side < 2u; ++side) for (const uint16_t f : p.fingers[side]) pose[f].rotation = mixed(blend.shown[f].rotation, pose[f].rotation, std::max(0.15f, t));
        }
    }
    blend.shown = pose;
}

namespace {

// Vertices at the same place count as one: the number of the first one there, for each.
std::vector<uint32_t> welded(const LoadedMesh& m) {
    std::vector<uint32_t> one(m.vertices.size());
    std::unordered_map<uint64_t, uint32_t> seen;
    seen.reserve(one.size() * 2u);
    for (size_t i = 0u; i < one.size(); ++i) {
        const Vec3& v = m.vertices[i].pos;
        const auto step = [](float f) { return static_cast<uint64_t>(std::lround(f * 5000.0f) + (1 << 20)) & 0x1FFFFFu; };
        one[i] = seen.emplace(step(v.x) | step(v.y) << 21 | step(v.z) << 42, static_cast<uint32_t>(i)).first->second;
    }
    return one;
}

// The models are hollow: behind the skin one sees there is a second one a few millimetres deeper, looking inward. It costs as much
// to draw as the first and gets in the way when arms and body are to be told apart, so it goes. Who can be seen from outside, from
// any of many sides, belongs to the outer skin; who cannot, and has a seen one right behind their back, to the inner one; what is
// left over goes with its neighbours.
void take_inner_skin_off(LoadedMesh& m) {
    const uint32_t n = static_cast<uint32_t>(m.indices.size() / 3u);
    if (n == 0u || m.submeshes.size() != 1u || m.submeshes[0].index_offset != 0u || m.submeshes[0].index_count != m.indices.size()) return;
    std::vector<Vec3> middle(n), looks(n);
    AABB box;
    for (const MeshVertex& v : m.vertices) box.expand(v.pos);
    for (uint32_t t = 0u; t < n; ++t) {
        const MeshVertex &a = m.vertices[m.indices[t * 3u]], &b = m.vertices[m.indices[t * 3u + 1u]], &c = m.vertices[m.indices[t * 3u + 2u]];
        const Vec3 flat = cross(b.pos - a.pos, c.pos - a.pos), round = a.normal + b.normal + c.normal;
        middle[t] = (a.pos + b.pos + c.pos) / 3.0f;
        looks[t] = normalize(dot(flat, round) < 0.0f ? flat * -1.0f : flat, { 0.0f, 1.0f, 0.0f });
    }
    constexpr int kSides = 160, kWide = 480;
    constexpr float kDot = 0.0042f; // m
    const Vec3 centre = (box.min_pt + box.max_pt) * 0.5f;
    std::vector<std::atomic<uint16_t>> seen(n);
    std::atomic<int> next{ 0 };
    const auto look = [&] {
        std::vector<float> depth(static_cast<size_t>(kWide) * kWide);
        std::vector<uint32_t> who(depth.size());
        std::vector<Vec3> at(m.vertices.size());
        std::vector<uint8_t> found(n);
        for (int s; (s = next.fetch_add(1)) < kSides;) {
            const float y = 1.0f - 2.0f * (static_cast<float>(s) + 0.5f) / static_cast<float>(kSides), ring = std::sqrt(1.0f - y * y), round = 2.39996323f * static_cast<float>(s);
            const Vec3 to{ ring * std::cos(round), y, ring * std::sin(round) }; // toward the one who looks
            const Vec3 a = normalize(cross(std::fabs(to.y) > 0.9f ? Vec3{ 1.0f, 0.0f, 0.0f } : Vec3{ 0.0f, 1.0f, 0.0f }, to)), b = cross(to, a);
            for (size_t i = 0u; i < at.size(); ++i) {
                const Vec3 q = m.vertices[i].pos - centre;
                at[i] = { dot(q, a) / kDot + 0.5f * kWide, dot(q, b) / kDot + 0.5f * kWide, dot(q, to) };
            }
            std::fill(depth.begin(), depth.end(), -9.0f);
            std::fill(who.begin(), who.end(), UINT32_MAX);
            for (uint32_t t = 0u; t < n; ++t) {
                const Vec3 &p = at[m.indices[t * 3u]], &q = at[m.indices[t * 3u + 1u]], &r = at[m.indices[t * 3u + 2u]];
                const float area = (q.x - p.x) * (r.y - p.y) - (r.x - p.x) * (q.y - p.y);
                if (std::fabs(area) < 1e-4f) continue;
                const float per = 1.0f / area;
                const int x0 = std::max(0, static_cast<int>(std::ceil(std::min({ p.x, q.x, r.x }) - 0.5f))), x1 = std::min(kWide - 1, static_cast<int>(std::floor(std::max({ p.x, q.x, r.x }) - 0.5f)));
                const int y0 = std::max(0, static_cast<int>(std::ceil(std::min({ p.y, q.y, r.y }) - 0.5f))), y1 = std::min(kWide - 1, static_cast<int>(std::floor(std::max({ p.y, q.y, r.y }) - 0.5f)));
                for (int v = y0; v <= y1; ++v) {
                    const float py = static_cast<float>(v) + 0.5f;
                    for (int u = x0; u <= x1; ++u) {
                        const float px = static_cast<float>(u) + 0.5f;
                        const float i = ((q.x - px) * (r.y - py) - (r.x - px) * (q.y - py)) * per, j = ((r.x - px) * (p.y - py) - (p.x - px) * (r.y - py)) * per, k = 1.0f - i - j;
                        if (i < -1e-3f || j < -1e-3f || k < -1e-3f) continue;
                        const float z = p.z * i + q.z * j + r.z * k;
                        const size_t o = static_cast<size_t>(v) * kWide + static_cast<size_t>(u);
                        if (z > depth[o]) { depth[o] = z; who[o] = t; }
                    }
                }
            }
            std::fill(found.begin(), found.end(), uint8_t{ 0u });
            for (const uint32_t t : who) if (t != UINT32_MAX && dot(looks[t], to) > 0.05f) found[t] = 1u;
            for (uint32_t t = 0u; t < n; ++t) if (found[t] != 0u) seen[t].fetch_add(1u, std::memory_order_relaxed);
        }
    };
    std::vector<std::thread> others;
    for (uint32_t k = 1u; k < std::clamp(std::thread::hardware_concurrency() / 2u, 1u, 16u); ++k) others.emplace_back(look);
    look();
    for (std::thread& t : others) t.join();

    // Who lies right behind whose back
    constexpr float kCell = 0.014f;
    const auto cell = [&](const Vec3& p, int dx, int dy, int dz) {
        const auto step = [&](float f, int d) { return static_cast<uint64_t>(static_cast<int>(std::floor(f / kCell)) + d + 1024) & 0x7FFu; };
        return step(p.x, dx) | step(p.y, dy) << 11 | step(p.z, dz) << 22;
    };
    std::unordered_map<uint64_t, std::vector<uint32_t>> cells;
    for (uint32_t t = 0u; t < n; ++t) if (seen[t] > 1u) cells[cell(middle[t], 0, 0, 0)].push_back(t);
    enum Skin : uint8_t { kOpen, kOuter, kInner };
    std::vector<uint8_t> skin(n, kOpen);
    for (uint32_t t = 0u; t < n; ++t) {
        if (seen[t] > 1u) { skin[t] = kOuter; continue; }
        for (int d = 0; d < 27 && skin[t] == kOpen; ++d) {
            const auto c = cells.find(cell(middle[t], d % 3 - 1, d / 3 % 3 - 1, d / 9 - 1));
            if (c == cells.end()) continue;
            for (const uint32_t o : c->second) {
                const Vec3 by = middle[o] - middle[t];
                if (dot(looks[o], looks[t]) < -0.5f && dot(by, looks[t]) < 0.0f && length_sq(by) < 0.014f * 0.014f) { skin[t] = kInner; break; }
            }
        }
    }

    // The rest goes with its neighbours, and so do specks of one in the midst of the other
    const std::vector<uint32_t> one = welded(m);
    std::vector<std::pair<uint64_t, uint32_t>> edges;
    edges.reserve(static_cast<size_t>(n) * 3u);
    for (uint32_t t = 0u; t < n; ++t) {
        for (uint32_t k = 0u; k < 3u; ++k) {
            const uint64_t a = one[m.indices[t * 3u + k]], b = one[m.indices[t * 3u + (k + 1u) % 3u]];
            if (a != b) edges.emplace_back(std::min(a, b) << 32 | std::max(a, b), t);
        }
    }
    std::sort(edges.begin(), edges.end());
    std::vector<std::vector<uint32_t>> beside(n);
    for (size_t a = 0u; a < edges.size();) {
        size_t b = a;
        while (b < edges.size() && edges[b].first == edges[a].first) ++b;
        for (size_t i = a; i < b; ++i) for (size_t j = a; j < b; ++j) if (i != j && dot(looks[edges[i].second], looks[edges[j].second]) > -0.6f) beside[edges[i].second].push_back(edges[j].second);
        a = b;
    }
    std::vector<uint32_t> line;
    for (uint32_t t = 0u; t < n; ++t) if (skin[t] != kOpen) line.push_back(t);
    for (size_t k = 0u; k < line.size(); ++k) for (const uint32_t o : beside[line[k]]) if (skin[o] == kOpen) { skin[o] = skin[line[k]]; line.push_back(o); }
    for (const uint32_t small : { 12u, 60u }) {
        std::vector<uint8_t> done(n, 0u);
        for (uint32_t t = 0u; t < n; ++t) {
            if (done[t] != 0u) continue;
            done[t] = 1u;
            line.assign(1u, t);
            size_t others_near = 0u;
            for (size_t k = 0u; k < line.size(); ++k) {
                for (const uint32_t o : beside[line[k]]) {
                    if (skin[o] != skin[t]) ++others_near;
                    else if (done[o] == 0u) { done[o] = 1u; line.push_back(o); }
                }
            }
            if (line.size() < small && others_near > 0u) for (const uint32_t o : line) skin[o] = skin[o] == kInner ? kOuter : kInner;
        }
    }

    // Only what is left is kept, with its vertices
    std::vector<uint32_t> now(m.vertices.size(), UINT32_MAX), indices;
    std::vector<MeshVertex> vertices;
    std::vector<SkinVertexData> skins;
    for (uint32_t t = 0u; t < n; ++t) {
        if (skin[t] == kInner) continue;
        for (uint32_t k = 0u; k < 3u; ++k) {
            const uint32_t v = m.indices[t * 3u + k];
            if (now[v] == UINT32_MAX) {
                now[v] = static_cast<uint32_t>(vertices.size());
                vertices.push_back(m.vertices[v]);
                skins.push_back(m.skin_vertices[v]);
            }
            indices.push_back(now[v]);
        }
    }
    if (indices.size() < m.indices.size() / 4u) return; // it was not hollow after all
    m.vertices = std::move(vertices);
    m.skin_vertices = std::move(skins);
    m.indices = std::move(indices);
    m.submeshes[0].index_count = static_cast<uint32_t>(m.indices.size());
}

// The soldiers were made as one skin: where an arm hung against the belt or the leg the two have grown together. This finds out
// what is arm, cuts the false bridges between it and the body and closes the holes they leave.
struct ArmsApart {
    struct At { float r = 9.0f, share = 0.0f; Vec3 mid{}; }; // the place on the arm next to it, 0 at the shoulder .. 1 at the fingertip
    static constexpr float kPit = 0.27f;                     // from here on nothing joins an arm to the body
    std::vector<uint32_t> one;                               // of each vertex: the first one at the same place
    std::vector<At> at;
    std::vector<float> in;                                   // how much of it is arm

    void learn(const LoadedMesh& m, const std::array<ArmFit, 2>& fit, const std::vector<uint8_t>& arm_of);
    void close(LoadedMesh& m) const;

private:
    std::vector<uint32_t> first_, next_;

    void neighbours(const LoadedMesh& m);
    void smooth(std::vector<float>& v, int rounds, const std::vector<uint8_t>& where) const;
    void islands(std::vector<uint8_t>& arm, const std::vector<uint8_t>& side) const;
};

void ArmsApart::neighbours(const LoadedMesh& m) {
    const size_t n = m.vertices.size();
    one = welded(m);
    std::vector<uint64_t> pairs;
    pairs.reserve(m.indices.size() * 2u);
    for (size_t t = 0u; t + 2u < m.indices.size(); t += 3u) {
        for (size_t k = 0u; k < 3u; ++k) {
            const uint64_t a = one[m.indices[t + k]], b = one[m.indices[t + (k + 1u) % 3u]];
            if (a == b) continue;
            pairs.push_back(a << 32 | b);
            pairs.push_back(b << 32 | a);
        }
    }
    std::sort(pairs.begin(), pairs.end());
    pairs.erase(std::unique(pairs.begin(), pairs.end()), pairs.end());
    first_.assign(n + 1u, 0u);
    next_.resize(pairs.size());
    for (size_t k = 0u; k < pairs.size(); ++k) {
        ++first_[static_cast<size_t>(pairs[k] >> 32) + 1u];
        next_[k] = static_cast<uint32_t>(pairs[k] & 0xFFFFFFFFu);
    }
    for (size_t i = 0u; i < n; ++i) first_[i + 1u] += first_[i];
}

void ArmsApart::smooth(std::vector<float>& v, int rounds, const std::vector<uint8_t>& where) const {
    std::vector<float> was;
    for (int r = 0; r < rounds; ++r) {
        was = v;
        for (size_t i = 0u; i < v.size(); ++i) {
            if (where[i] == 0u || first_[i] == first_[i + 1u]) continue;
            float sum = 0.0f;
            for (uint32_t k = first_[i]; k < first_[i + 1u]; ++k) sum += was[next_[k]];
            v[i] = 0.5f * was[i] + 0.5f * sum / static_cast<float>(first_[i + 1u] - first_[i]);
        }
    }
}

// Specks of one kind in the midst of the other go over to it.
void ArmsApart::islands(std::vector<uint8_t>& arm, const std::vector<uint8_t>& side) const {
    struct Piece { uint32_t size = 0u, others = 0u, start = 0u; };
    std::vector<Piece> pieces;
    std::vector<uint32_t> piece(arm.size(), UINT32_MAX), todo;
    for (uint32_t i = 0u; i < arm.size(); ++i) {
        if (one[i] != i || piece[i] != UINT32_MAX) continue;
        const uint32_t id = static_cast<uint32_t>(pieces.size());
        pieces.push_back({ 0u, 0u, i });
        piece[i] = id;
        todo.assign(1u, i);
        while (!todo.empty()) {
            const uint32_t v = todo.back();
            todo.pop_back();
            ++pieces[id].size;
            for (uint32_t k = first_[v]; k < first_[v + 1u]; ++k) {
                const uint32_t o = next_[k];
                if (arm[o] != arm[v]) {
                    ++pieces[id].others;
                } else if (piece[o] == UINT32_MAX) {
                    piece[o] = id;
                    todo.push_back(o);
                }
            }
        }
    }
    std::array<uint32_t, 3> main{ UINT32_MAX, UINT32_MAX, UINT32_MAX };
    for (uint32_t k = 0u; k < pieces.size(); ++k) {
        uint32_t& best = main[arm[pieces[k].start]];
        if (best == UINT32_MAX || pieces[k].size > pieces[best].size) best = k;
    }
    const std::vector<uint8_t> was = arm;
    for (uint32_t i = 0u; i < arm.size(); ++i) {
        if (one[i] != i) continue;
        const Piece& p = pieces[piece[i]];
        if (piece[i] == main[was[i]] || (p.others == 0u && p.size > 60u)) continue;
        if (was[i] != 0u) arm[i] = p.others != 0u || at[i].r > 0.09f ? uint8_t{ 0u } : was[i];
        else if (at[i].share > kPit && at[i].r < 0.17f && p.others != 0u) arm[i] = side[i];
    }
}

void ArmsApart::learn(const LoadedMesh& m, const std::array<ArmFit, 2>& fit, const std::vector<uint8_t>& arm_of) {
    neighbours(m);
    const size_t n = m.vertices.size();
    at.assign(n, {});
    in.assign(n, 0.0f);
    std::vector<Vec3> out(n, Vec3{}); // the way the skin looks there
    std::vector<float> old(n, 0.0f), score(n, -2.0f);
    for (size_t i = 0u; i < n; ++i) {
        const float x = m.vertices[one[i]].pos.x < 0.0f ? -1.0f : 1.0f;
        const Vec3& v = m.vertices[i].normal;
        out[one[i]] += { v.x * x, v.y, v.z };
        if (one[i] != i) continue;
        const SkinVertexData& sv = m.skin_vertices[i];
        const uint8_t side = m.vertices[i].pos.x < 0.0f ? 1u : 2u;
        float sum = 0.0f;
        for (int k = 0; k < 4; ++k) {
            sum += static_cast<float>(sv.bone_weights[k]);
            if (arm_of[sv.bone_indices[k]] == side) old[i] += static_cast<float>(sv.bone_weights[k]);
        }
        old[i] /= std::max(1.0f, sum);
    }
    std::vector<uint8_t> low(n, 0u), high(n, 0u);
    for (size_t i = 0u; i < n; ++i) {
        if (one[i] != i) continue;
        const Vec3& v = m.vertices[i].pos;
        const ArmFit& f = fit[v.x < 0.0f ? kLeft : kRight];
        const Vec3 q{ std::fabs(v.x), v.y, v.z };
        if (q.x < 0.09f || q.y < 0.55f || q.y > 1.62f) continue;
        At& a = at[i];
        float r2 = 9.0f;
        for (size_t k = 0u; k + 1u < kLinePoints; ++k) {
            const Vec3 b = f.line[k], d = f.line[k + 1u] - b;
            const float t = clamp_val(dot(q - b, d) / std::max(1e-9f, length_sq(d)), 0.0f, 1.0f), far = distance_sq(q, b + d * t);
            if (far < r2) { r2 = far; a.share = (static_cast<float>(k) + t) / static_cast<float>(kLinePoints - 1u); }
        }
        a.r = std::sqrt(r2);
        a.mid = f.along(a.share);
        if (a.r > 0.25f) continue;
        // Away from the body nothing but the arm is there. On the other side the skin of an arm looks away from its middle, that
        // of a belt or a leg looks at it.
        const float hand = eased((a.share - 0.68f) / 0.08f), away = eased((q.x - a.mid.x - lerp(-0.03f, 0.012f, hand)) / 0.035f);
        const float wide = lerp(lerp(0.084f, 0.052f, hand), lerp(0.18f, 0.085f, hand), away);
        score[i] = clamp_val((wide - a.r) / 0.022f, -2.0f, 2.0f) + 1.7f * (1.0f - away) * dot(normalize(out[i]), (q - a.mid) / std::max(1e-4f, a.r));
        low[i] = a.share > 0.08f ? 1u : 0u;
        high[i] = a.share < kPit + 0.10f ? 1u : 0u;
        old[i] *= 1.0f - eased((a.r - 0.17f) / 0.06f);
    }
    smooth(score, 8, low);
    std::vector<uint8_t> arm(n, 0u), side(n, 1u); // 1 the left one, 2 the right one
    for (size_t i = 0u; i < n; ++i) if (m.vertices[i].pos.x >= 0.0f) side[i] = 2u;
    for (size_t i = 0u; i < n; ++i) arm[i] = at[i].share < kPit - 0.04f || score[i] <= 0.0f ? uint8_t{ 0u } : side[i];
    islands(arm, side);
    // Up to the shoulder the skin goes over softly, by its shape as well and not only by the weights it came with
    for (size_t i = 0u; i < n; ++i) if (one[i] == i && at[i].r <= 0.25f) old[i] = lerp(old[i], eased(0.5f + 0.5f * score[i]), eased((at[i].share - 0.08f) / 0.10f));
    smooth(old, 8, high);
    for (size_t i = 0u; i < n; ++i) {
        const size_t o = one[i];
        in[i] = at[o].r > 0.25f ? 0.0f : lerp(old[o], arm[o] != 0u ? 1.0f : 0.0f, eased((at[o].share - kPit + 0.03f) / 0.06f));
        at[i] = at[o];
    }
}

void ArmsApart::close(LoadedMesh& m) const {
    struct Edge { uint32_t from, to; bool used; }; // vertices of the skin that goes, in its way round
    std::vector<Edge> cut;
    std::unordered_map<uint64_t, uint32_t> stays; // edges of what stays
    const auto key = [&](uint32_t a, uint32_t b) { return static_cast<uint64_t>(one[a]) << 32 | one[b]; };
    std::vector<size_t> goes;
    for (size_t t = 0u; t + 2u < m.indices.size(); t += 3u) {
        const uint32_t a = m.indices[t], b = m.indices[t + 1u], c = m.indices[t + 2u];
        const float most = std::max({ in[a], in[b], in[c] }), least = std::min({ in[a], in[b], in[c] });
        if (most - least > 0.4f && std::min({ at[a].share, at[b].share, at[c].share }) > kPit - 0.02f) {
            goes.push_back(t);
            continue;
        }
        ++stays[key(a, b)];
        ++stays[key(b, c)];
        ++stays[key(c, a)];
    }
    if (goes.empty()) return;
    std::unordered_map<uint32_t, std::vector<uint32_t>> starts;
    for (const size_t t : goes) {
        for (size_t k = 0u; k < 3u; ++k) {
            const uint32_t a = m.indices[t + k], b = m.indices[t + (k + 1u) % 3u];
            if (one[a] == one[b] || stays.find(key(b, a)) == stays.end()) continue;
            starts[one[a]].push_back(static_cast<uint32_t>(cut.size()));
            cut.push_back({ a, b, false });
        }
    }
    for (const size_t t : goes) m.indices[t + 1u] = m.indices[t + 2u] = m.indices[t]; // nothing to be seen of it any more

    std::vector<uint32_t> more;
    for (uint32_t s = 0u; s < cut.size(); ++s) {
        if (cut[s].used) continue;
        std::vector<uint32_t> rim;
        for (uint32_t e = s; e != UINT32_MAX;) {
            cut[e].used = true;
            rim.push_back(e);
            const auto next = starts.find(one[cut[e].to]);
            e = UINT32_MAX;
            if (next == starts.end()) break;
            for (const uint32_t o : next->second) if (!cut[o].used) { e = o; break; }
        }
        // Up at the armpit both sides of the cut meet: each closes its own
        for (const bool of_arm : { true, false }) {
            std::vector<uint32_t> own;
            for (const uint32_t e : rim) if ((in[cut[e].from] + in[cut[e].to] > 1.0f) == of_arm) own.push_back(e);
            if (own.size() < 2u) continue;
            Vec3 mid{}, way{}, looks{};
            for (const uint32_t e : own) mid += (m.vertices[cut[e].from].pos + m.vertices[cut[e].to].pos) * 0.5f;
            mid = mid / static_cast<float>(own.size());
            for (const uint32_t e : own) {
                way += cross(m.vertices[cut[e].from].pos - mid, m.vertices[cut[e].to].pos - mid);
                looks += m.vertices[cut[e].from].normal;
            }
            way = normalize(way);
            const auto patch = [&](uint32_t from, uint32_t to, uint32_t colour) {
                for (int k = 0; k < 3; ++k) {
                    MeshVertex v = m.vertices[k == 1 ? to : from];
                    const SkinVertexData sv = m.skin_vertices[k == 1 ? to : from];
                    v.uv = m.vertices[colour].uv;
                    v.normal = dot(way, looks) < 0.0f ? way * -1.0f : way;
                    if (k == 2) v.pos = mid;
                    more.push_back(static_cast<uint32_t>(m.vertices.size()));
                    m.vertices.push_back(v);
                    m.skin_vertices.push_back(sv);
                }
            };
            for (size_t k = 0u; k < own.size(); ++k) {
                const Edge &e = cut[own[k]], &after = cut[own[(k + 1u) % own.size()]];
                patch(e.from, e.to, e.from);
                if (one[e.to] != one[after.from]) patch(e.to, after.from, e.to); // where the other side's part has been
            }
        }
    }
    if (more.empty()) return;
    // They belong to the first part, which is the only one the soldiers have; the parts after it move on
    SubMesh& sm = m.submeshes.front();
    const uint32_t end = sm.index_offset + sm.index_count, count = static_cast<uint32_t>(more.size());
    m.indices.insert(m.indices.begin() + static_cast<std::ptrdiff_t>(end), more.begin(), more.end());
    sm.index_count += count;
    for (size_t k = 1u; k < m.submeshes.size(); ++k) if (m.submeshes[k].index_offset >= end) m.submeshes[k].index_offset += count;
}

} // namespace

// A vertex can follow four bones: the four that matter most.
void keep_four(SkinVertexData& sv, const std::vector<float>& w) {
    std::array<size_t, 4> top{ 0u, 0u, 0u, 0u };
    std::array<float, 4> most{};
    for (size_t b = 0u; b < w.size(); ++b) {
        for (size_t k = 0u; k < 4u; ++k) {
            if (w[b] <= most[k]) continue;
            for (size_t j = 3u; j > k; --j) { top[j] = top[j - 1u]; most[j] = most[j - 1u]; }
            top[k] = b;
            most[k] = w[b];
            break;
        }
    }
    const float whole = most[0] + most[1] + most[2] + most[3];
    int left = 255;
    for (size_t k = 0u; k < 4u; ++k) {
        const int part = k == 3u ? 0 : static_cast<int>(std::lround(255.0f * most[k] / std::max(1e-6f, whole)));
        sv.bone_indices[k] = static_cast<uint8_t>(top[k]);
        sv.bone_weights[k] = static_cast<uint8_t>(k == 3u ? std::max(0, left) : std::min(left, part));
        left -= sv.bone_weights[k];
    }
    if (left > 0) sv.bone_weights[0] = static_cast<uint8_t>(sv.bone_weights[0] + left);
}

// Where the legs meet the models jump from one leg to the other. The hips carry that place, so the trousers do not span like a
// web between legs that spread.
void soften_the_crotch(LoadedMesh& m, const Pack& p) {
    const size_t l = p.bone[kLeg[kLeft]], r = p.bone[kLeg[kRight]];
    std::vector<float> w(p.skel.bone_names.size());
    for (size_t i = 0u; i < m.vertices.size(); ++i) {
        const Vec3& v = m.vertices[i].pos;
        const float near = eased((v.y - 0.70f) / 0.07f) * (1.0f - eased((v.y - 0.86f) / 0.08f)) * (1.0f - eased((std::fabs(v.x) - 0.01f) / 0.09f));
        if (near <= 0.01f) continue;
        SkinVertexData& sv = m.skin_vertices[i];
        std::fill(w.begin(), w.end(), 0.0f);
        for (size_t k = 0u; k < 4u; ++k) w[sv.bone_indices[k]] += static_cast<float>(sv.bone_weights[k]);
        const float legs = w[l] + w[r];
        if (legs <= 0.0f) continue;
        const float right = lerp(w[r] / legs, 0.5f + 0.5f * clamp_val(v.x / 0.05f, -1.0f, 1.0f), near), hips = 0.75f * near;
        w[p.bone[Pelvis]] += legs * hips;
        w[l] = legs * (1.0f - hips) * (1.0f - right);
        w[r] = legs * (1.0f - hips) * right;
        keep_four(sv, w);
    }
}

bool FitSoldierArms(LoadedMesh& m) {
    const Pack& p = the_pack();
    if (!p.loaded || !m.skinning_valid()) return false;
    take_inner_skin_off(m);
    const size_t bones = p.skel.bone_names.size();
    // Which arm a bone belongs to: 1 left, 2 right; the collar bones stay with the body
    std::vector<uint8_t> arm_of(bones, 0u);
    for (size_t side = 0u; side < 2u; ++side) {
        for (size_t k = 0u; k < 3u; ++k) arm_of[p.bone[kArm[side] + k]] = static_cast<uint8_t>(side + 1u);
        for (const uint16_t f : p.fingers[side]) arm_of[f] = static_cast<uint8_t>(side + 1u);
    }
    std::array<ArmFit, 2> fit;
    std::array<std::vector<Vec3>, 2> all, looks;
    for (size_t side = 0u; side < 2u; ++side) {
        const float x = side == kLeft ? -1.0f : 1.0f;
        all[side].reserve(m.vertices.size());
        looks[side].reserve(m.vertices.size());
        for (const MeshVertex& v : m.vertices) {
            all[side].push_back({ v.pos.x * x, v.pos.y, v.pos.z });
            looks[side].push_back({ v.normal.x * x, v.normal.y, v.normal.z });
        }
        if (!fit_of_arm(p, all[side], looks[side], fit[side])) {
            std::printf("[Turncoat] No arms found on the soldier '%s'; they stay as they are\n", m.name.c_str());
            return false;
        }
    }
    ArmsApart apart;
    apart.learn(m, fit, arm_of);
    const Vec3 thumb[4] = { { 0.020f, 0.022f, 0.010f }, { 0.055f, 0.044f, 0.018f }, { 0.087f, 0.050f, 0.028f }, { 0.112f, 0.053f, 0.038f } }; // along the hand, toward the thumb, out of the palm
    std::vector<float> w(bones);
    for (size_t i = 0u; i < m.vertices.size(); ++i) {
        MeshVertex& v = m.vertices[i];
        SkinVertexData& sv = m.skin_vertices[i];
        std::fill(w.begin(), w.end(), 0.0f);
        float sum = 0.0f;
        for (int k = 0; k < 4; ++k) sum += static_cast<float>(sv.bone_weights[k]);
        if (sum <= 0.0f) continue;
        std::array<float, 3> old{};
        for (int k = 0; k < 4; ++k) {
            const float by = static_cast<float>(sv.bone_weights[k]) / sum;
            w[sv.bone_indices[k]] += by;
            old[arm_of[sv.bone_indices[k]]] += by;
        }
        const size_t side = v.pos.x < 0.0f ? kLeft : kRight;
        const float x = side == kLeft ? -1.0f : 1.0f;
        const ArmFit& f = fit[side];
        const Vec3 q = all[side][i];
        const float share = apart.at[i].share, in = apart.in[i];
        if (in <= 0.0f && old[1] + old[2] <= 0.0f) continue;

        // Out with the arms' old share; what hangs on the belt or the leg goes with the body
        float rest = 0.0f;
        for (size_t b = 0u; b < bones; ++b) {
            if (arm_of[b] != 0u) w[b] = 0.0f;
            rest += w[b];
        }
        if (rest < 0.02f) {
            const size_t home = q.y < 1.06f ? Pelvis : q.y < 1.20f ? Spine2 : Chest;
            w[p.bone[home]] += 1.0f - rest;
            rest = 1.0f;
        }
        for (float& b : w) b *= (1.0f - in) / rest;

        if (in > 0.0f) {
            const float at = share * f.whole;
            const float low = eased((at - f.elbow + 0.045f) / 0.09f), end = eased((at - f.wrist + 0.025f) / 0.05f);
            const std::array<float, 3> piece{ 1.0f - low, low * (1.0f - end), low * end };
            Vec3 pos{}, normal{}, tangent{};
            for (size_t k = 0u; k < 3u; ++k) {
                if (piece[k] <= 0.0f) continue;
                const Quat by = f.to[k].turn * back_of(f.from[k].turn);
                pos += f.moved(k, q) * piece[k];
                normal += turned(by, { v.normal.x * x, v.normal.y, v.normal.z }) * piece[k];
                tangent += turned(by, { v.tangent.x * x, v.tangent.y, v.tangent.z }) * piece[k];
            }
            // Fingers: the four of them as one, the thumb on its own
            const Vec3 h = turned(back_of(f.to[2].turn), pos - f.to[2].at);
            float is_thumb = 0.0f, thumb_at = 0.0f;
            {
                float best = 9.0f;
                for (size_t k = 0u; k < 3u; ++k) {
                    const Vec3 d = thumb[k + 1u] - thumb[k];
                    const float t = clamp_val(dot(h - thumb[k], d) / length_sq(d), 0.0f, 1.0f), far = distance(h, thumb[k] + d * t);
                    if (far < best) { best = far; thumb_at = static_cast<float>(k) + t; }
                }
                is_thumb = (1.0f - eased((best - 0.015f) / 0.010f)) * eased((thumb_at - 0.15f) / 0.5f) * eased((h.z + 0.006f) / 0.010f);
            }
            const float finger = eased((h.x - 0.068f) / 0.018f) * (1.0f - is_thumb), second = eased((h.x - 0.112f) / 0.016f), third = eased((h.x - 0.140f) / 0.014f);
            const float hand = piece[2] * in;
            const auto& bone = p.fingers[side];
            w[p.bone[kArm[side]]] += piece[0] * in;
            w[p.bone[kArm[side] + 1u]] += piece[1] * in;
            w[p.bone[kArm[side] + 2u]] += hand * (1.0f - finger) * (1.0f - is_thumb);
            w[bone[3]] += hand * finger * (1.0f - second);
            w[bone[4]] += hand * finger * second * (1.0f - third);
            w[bone[5]] += hand * finger * second * third;
            const float two = eased(thumb_at - 0.5f), three = eased(thumb_at - 1.5f);
            w[bone[12]] += hand * is_thumb * (1.0f - two);
            w[bone[13]] += hand * is_thumb * two * (1.0f - three);
            w[bone[14]] += hand * is_thumb * two * three;

            pos = lerp(q, pos, in);
            v.pos = { pos.x * x, pos.y, pos.z };
            const Vec3 n = normalize(lerp(Vec3{ v.normal.x * x, v.normal.y, v.normal.z }, normal, in)), t = normalize(lerp(Vec3{ v.tangent.x * x, v.tangent.y, v.tangent.z }, tangent, in), { 1.0f, 0.0f, 0.0f });
            v.normal = { n.x * x, n.y, n.z };
            v.tangent = { t.x * x, t.y, t.z, v.tangent.w };
        }

        keep_four(sv, w);
    }
    soften_the_crotch(m, p);
    apart.close(m);
    return true;
}

} // namespace turncoat::assets

// The player's own arms.
//
// own_arms_t1.glb and own_arms_t2.glb are the arm of the free MakeHuman body with a sleeve and a glove sewn onto it. How a hand lies on a
// gun was worked out beforehand, finger by finger against the gun's own surface (tools/own_hands), and is written down in own_hands.txt.
// Here the two come together. Nothing in them comes out of another game.
//
// Everything is worked out for the left arm. A right arm is the left one of the mirror picture.

#include "tc_own_hands.h"
#include "tc_turns.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace turncoat::assets {

namespace {

using namespace turns;

enum Bone : size_t { Upper, Lower, Fore1, Fore2, Fore3, Palm, Fingers }; // the forearm's own turn is shared out over three bones
constexpr const char* kBoneNames[kOwnArmBones] = {
    "upperarm", "lowerarm", "fore_1", "fore_2", "fore_3", "hand", "thumb_01", "thumb_02", "thumb_03", "index_01", "index_02", "index_03",
    "middle_01", "middle_02", "middle_03", "ring_01", "ring_02", "ring_03", "pinky_01", "pinky_02", "pinky_03"
};
constexpr const char* kGunNames[kOwnGuns] = { "assault", "support", "antitank", "sniper", "medic", "pistol", "launcher" };

struct Hands {
    bool good = false;
    std::array<Vec3, kOwnArmBones> at{};        // the left arm at rest
    float upper = 0.0f, lower = 0.0f;           // m
    Vec3 fore{};                                // where the forearm points at rest,
    Quat upper_rest, lower_rest;                // and how both halves are turned there
    std::array<OwnGun, kOwnGuns> guns{};
};

Quat mirrored(const Quat& q) { return { q.x, -q.y, -q.z, q.w }; }
Vec3 mirrored(const Vec3& v) { return { -v.x, v.y, v.z }; }

Hands read_hands() {
    Hands h;
    std::ifstream f("assets/animations/own_hands.txt");
    if (!f) f.open("../assets/animations/own_hands.txt");
    if (!f) return h;
    std::string line, word;
    size_t joints = 0u, holds = 0u;
    bool right_file = false, bad = false;
    const auto quat = [](std::istream& in) { Quat q; in >> q.x >> q.y >> q.z >> q.w; return q.normalized(); };
    const auto gun = [&](const std::string& name) -> OwnGun* {
        for (size_t k = 0u; k < kOwnGuns; ++k) if (name == kGunNames[k]) return &h.guns[k];
        bad = true;
        return nullptr;
    };
    while (std::getline(f, line)) {
        std::istringstream in(line);
        if (!(in >> word) || word[0] == '#') continue;
        std::string name, what;
        if (word == "own_hands") {
            int version = 0;
            in >> version;
            right_file = version == 1;
        } else if (word == "joint") {
            Vec3 p;
            in >> name >> what >> p.x >> p.y >> p.z;
            if (joints >= kOwnArmBones || name != kBoneNames[joints]) bad = true;
            else h.at[joints++] = p;
        } else if (word == "hold") {
            std::string side;
            in >> name >> what >> side;
            OwnHold hold;
            in >> hold.wrist.x >> hold.wrist.y >> hold.wrist.z;
            hold.palm = quat(in);
            for (Quat& q : hold.fingers) q = quat(in);
            hold.there = true;
            if (OwnGun* const g = gun(name)) (what == "grip" ? g->grip : what == "front" ? g->front : g->magazine) = hold;
            ++holds;
        } else if (word == "press") {
            in >> name;
            if (OwnGun* const g = gun(name)) for (Quat& q : g->pressed) q = quat(in);
        } else if (word == "muzzle") {
            in >> name;
            if (OwnGun* const g = gun(name)) in >> g->muzzle.x >> g->muzzle.y >> g->muzzle.z;
        } else if (word == "bolt") {
            in >> name;
            if (OwnGun* const g = gun(name)) in >> g->bolt;
        } else if (word == "port") {
            in >> name;
            if (OwnGun* const g = gun(name)) in >> g->port.x >> g->port.y >> g->port.z;
        } else if (word == "magazine") {
            in >> name;
            if (OwnGun* const g = gun(name)) {
                in >> g->low.y >> g->low.z >> g->high.y >> g->high.z >> g->half >> g->left >> g->right;
                g->low.x = g->high.x = 0.5f * (g->left + g->right);
                g->loose = true;
            }
        } else {
            bad = true;
        }
        if (in.fail()) bad = true;
    }
    for (const OwnGun& g : h.guns) if (!g.grip.there || !g.front.there || (g.loose && !g.magazine.there)) bad = true;
    if (!right_file || bad || joints != kOwnArmBones || holds == 0u) {
        std::printf("[Turncoat] own_hands.txt is damaged; the older arms are used\n");
        return h;
    }
    const Vec3 up = h.at[Lower] - h.at[Upper], fore = h.at[Palm] - h.at[Lower];
    h.upper = length(up);
    h.lower = length(fore);
    h.fore = normalize(fore);
    const Vec3 hinge = cross(up, fore);
    h.upper_rest = frame(up, hinge);
    h.lower_rest = frame(fore, hinge);
    h.good = true;
    return h;
}

const Hands& hands() {
    static const Hands h = read_hands();
    return h;
}

} // namespace

bool HasOwnHands() { return hands().good; }
const OwnGun& OwnGunOf(size_t gun) { return hands().guns[std::min(gun, kOwnGuns - 1u)]; }

bool BindOwnArms(LoadedMesh& arms) {
    const Hands& h = hands();
    if (!h.good || !arms.skinning_valid()) return false;
    std::string names;
    for (const char* side : { "_l", "_r" }) for (const char* n : kBoneNames) names += (names.empty() ? "" : "|") + std::string(n) + side;
    if (arms.skeleton_name != names) return false;
    arms.inv_bind_poses.clear();
    arms.mesh_bone_to_skeleton.clear();
    for (size_t b = 0u; b < 2u * kOwnArmBones; ++b) {
        const Vec3& p = h.at[b % kOwnArmBones];
        arms.inv_bind_poses.push_back(Mat4::translation((b < kOwnArmBones ? p : mirrored(p)) * -1.0f));
        arms.mesh_bone_to_skeleton.push_back(static_cast<uint32_t>(b));
    }
    arms.inv_bind_poses_are_lh = true;
    arms.is_x_mirrored_lh = false;
    arms.skeleton_name = kOwnArms;
    return true;
}

bool BindOwnGun(LoadedMesh& gun) {
    if (!gun.skinning_valid() || gun.skeleton_name != "gun|magazine|round|bolt|rest") return false;
    gun.inv_bind_poses.assign(kOwnGunBones, Mat4::identity());
    gun.mesh_bone_to_skeleton = { 0u, 1u, 2u, 3u, 4u };
    gun.inv_bind_poses_are_lh = true;
    gun.is_x_mirrored_lh = false;
    gun.skeleton_name = "own_gun";
    return true;
}

void ReachForGun(bool right, const Quat& gun, const Vec3& gun_at, const OwnHold& hold, const Vec3& shoulder, const Vec3& elbow, Mat4* bones) {
    const Hands& h = hands();
    if (!h.good) return;
    const Quat g = right ? mirrored(gun) : gun;
    const Quat palm = g * hold.palm;
    const Vec3 wrist = (right ? mirrored(gun_at) : gun_at) + turned(g, hold.wrist), aside = right ? mirrored(elbow) : elbow;
    Vec3 from = right ? mirrored(shoulder) : shoulder;

    // Two bones from the shoulder to the wrist
    const float longest = (h.upper + h.lower) * 0.985f;
    float far = length(wrist - from);
    if (far > longest) {
        from = wrist - (wrist - from) * (longest / far);
        far = longest;
    }
    far = std::max(far, 0.12f);
    const Vec3 way = normalize(wrist - from);
    const float x = (h.upper * h.upper - h.lower * h.lower + far * far) / (2.0f * far), y = std::sqrt(std::max(h.upper * h.upper - x * x, 1.0e-8f));
    const Vec3 bend = from + way * x + normalize(aside - way * dot(way, aside), { 0.0f, -1.0f, 0.0f }) * y;
    const Vec3 hinge = cross(bend - from, wrist - bend);

    std::array<Quat, kOwnArmBones> q;
    std::array<Vec3, kOwnArmBones> at;
    q[Upper] = frame(bend - from, hinge) * back_of(h.upper_rest);
    at[Upper] = from;
    q[Lower] = frame(wrist - bend, hinge) * back_of(h.lower_rest);
    at[Lower] = bend;
    q[Palm] = palm;
    at[Palm] = wrist;

    // A hand turns with the forearm: more and more towards the wrist. It gets further palm up than palm down
    const Quat t = back_of(q[Lower]) * palm;
    constexpr float kMiddle = 60.0f * kDeg;
    float twist = 2.0f * std::atan2(dot(Vec3{ t.x, t.y, t.z }, h.fore), t.w) - kMiddle;
    twist -= std::floor(twist / kRound + 0.5f) * kRound;
    twist += kMiddle;
    for (size_t k = 0u; k < 3u; ++k) {
        const float share = static_cast<float>(k + 1u) / 3.0f;
        q[Fore1 + k] = q[Lower] * about(h.fore, twist * share);
        at[Fore1 + k] = lerp(bend, wrist, share);
    }
    for (size_t k = 0u; k < hold.fingers.size(); ++k) {
        const size_t b = Fingers + k, on = k % 3u == 0u ? static_cast<size_t>(Palm) : b - 1u;
        at[b] = at[on] + turned(q[on], h.at[b] - h.at[on]);
        q[b] = q[on] * hold.fingers[k];
    }
    for (size_t b = 0u; b < kOwnArmBones; ++b) {
        const Quat r = right ? mirrored(q[b]) : q[b];
        const Vec3 rest = right ? mirrored(h.at[b]) : h.at[b], now = right ? mirrored(at[b]) : at[b];
        bones[b] = matrix_of(r, now - turned(r, rest));
    }
}

void LoosenMagazine(LoadedMesh& gun, size_t kit) {
    const OwnGun& g = OwnGunOf(kit);
    if (!HasOwnHands() || !g.loose || !gun.valid() || gun.has_skinning) return;
    const float length_m = length(g.high - g.low);
    const Vec3 axis = normalize(g.high - g.low), along = normalize(cross(axis, { 1.0f, 0.0f, 0.0f }));
    const auto high = [&](const Vec3& p) { return dot(p - g.low, axis) - length_m; }; // over the cut
    const auto inside = [&](const Vec3& p) {
        return p.x > g.left && p.x < g.right && std::fabs(dot(p - g.low, along)) < g.half && high(p) > -length_m - 0.02f;
    };

    std::vector<MeshVertex> points = gun.vertices;
    std::vector<uint8_t> loose(points.size(), 0u);
    const auto add = [&](const MeshVertex& v, bool comes_off, uint8_t bone = 1u) {
        points.push_back(v);
        loose.push_back(comes_off ? bone : uint8_t{ 0u });
        return static_cast<uint32_t>(points.size() - 1u);
    };
    const auto between_them = [](const MeshVertex& a, const MeshVertex& b, float t) {
        MeshVertex v = a;
        v.pos = lerp(a.pos, b.pos, t);
        v.normal = normalize(lerp(a.normal, b.normal, t), a.normal);
        v.uv = { lerp(a.uv.x, b.uv.x, t), lerp(a.uv.y, b.uv.y, t) };
        return v;
    };
    std::unordered_map<uint32_t, uint32_t> twin;    // points both have
    struct Edge { MeshVertex a, b; };
    std::vector<Edge> cut;
    std::vector<uint32_t> indices;
    std::vector<SubMesh> parts;
    size_t taken = 0u;
    for (const SubMesh& sm : gun.submeshes) {
        SubMesh part = sm;
        part.index_offset = static_cast<uint32_t>(indices.size());
        for (uint32_t i = sm.index_offset; i + 2u < sm.index_offset + sm.index_count; i += 3u) {
            const uint32_t t[3] = { gun.indices[i], gun.indices[i + 1u], gun.indices[i + 2u] };
            const MeshVertex v[3] = { gun.vertices[t[0]], gun.vertices[t[1]], gun.vertices[t[2]] };
            const float h[3] = { high(v[0].pos), high(v[1].pos), high(v[2].pos) };
            std::vector<MeshVertex> below, above;
            MeshVertex out{}, back{};                   // where its rim leaves the lower part and comes back into it
            bool crosses = false;
            for (size_t k = 0u; k < 3u; ++k) {
                const size_t n = (k + 1u) % 3u;
                (h[k] < 0.0f ? below : above).push_back(v[k]);
                if ((h[k] < 0.0f) == (h[n] < 0.0f)) continue;
                const MeshVertex c = between_them(v[k], v[n], h[k] / (h[k] - h[n]));
                below.push_back(c);
                above.push_back(c);
                (h[k] < 0.0f ? out : back) = c;
                crosses = true;
            }
            const bool comes = !below.empty() && std::all_of(below.begin(), below.end(), [&](const MeshVertex& p) { return inside(p.pos); });
            if (!comes) {
                indices.insert(indices.end(), { t[0], t[1], t[2] });
                continue;
            }
            ++taken;
            if (!crosses) {
                for (const uint32_t one : t) {
                    const auto [it, fresh] = twin.try_emplace(one, 0u);
                    if (fresh) it->second = add(gun.vertices[one], true);
                    indices.push_back(it->second);
                }
                continue;
            }
            for (const bool off : { true, false }) {
                const std::vector<MeshVertex>& p = off ? below : above;
                const uint32_t first = add(p[0], off);
                for (size_t k = 1u; k < p.size(); ++k) add(p[k], off);
                for (uint32_t k = 1u; k + 1u < static_cast<uint32_t>(p.size()); ++k) indices.insert(indices.end(), { first, first + k, first + k + 1u });
            }
            cut.push_back({ out, back });
        }
        part.index_count = static_cast<uint32_t>(indices.size()) - part.index_offset;
        parts.push_back(std::move(part));
    }
    if (taken == 0u || cut.empty()) return;

    Vec3 middle{};
    for (const Edge& e : cut) middle += (e.a.pos + e.b.pos) * (0.5f / static_cast<float>(cut.size()));
    const float more = kit == 1u ? 0.0f : 0.045f;       // a box ends where the gun begins
    const auto begin = [&](const char* name, const Vec4& colour, float rough, float metal) {
        SubMesh s;
        s.material_name = name;
        s.base_color = colour;
        s.roughness_scale = rough;
        s.metallic_scale = metal;
        s.double_sided = true;
        s.index_offset = static_cast<uint32_t>(indices.size());
        parts.push_back(s);
    };
    const auto end = [&]() { parts.back().index_count = static_cast<uint32_t>(indices.size()) - parts.back().index_offset; };
    if (more > 0.0f) { // what is inside the gun comes out with it: its sides go on for a while
        SubMesh s = gun.submeshes.front();
        s.double_sided = true;
        s.index_offset = static_cast<uint32_t>(indices.size());
        parts.push_back(s);
        for (const Edge& e : cut) {
            MeshVertex a = e.a, b = e.b;
            const uint32_t n = add(a, true);
            add(b, true);
            a.pos += axis * more;
            b.pos += axis * more;
            add(b, true);
            add(a, true);
            indices.insert(indices.end(), { n + 1u, n, n + 3u, n + 1u, n + 3u, n + 2u });
        }
        end();
    }
    begin("own_hole", { 0.012f, 0.012f, 0.013f, 1.0f }, 0.9f, 0.0f);
    for (const bool off : { false, true }) {
        MeshVertex c;
        c.normal = off ? axis : axis * -1.0f;
        const Vec3 lift = off ? axis * more : Vec3{};
        c.pos = middle + lift;
        const uint32_t m = add(c, off);
        const Vec3 from = c.pos;
        for (const Edge& e : cut) {
            c.pos = e.a.pos + lift;
            const Vec3 one = c.pos - from;
            const uint32_t a = add(c, off);
            c.pos = e.b.pos + lift;
            const bool round_the_right_way = dot(cross(one, c.pos - from), c.normal) > 0.0f; // they all have to face the same side
            const uint32_t b = add(c, off);
            indices.insert(indices.end(), { m, round_the_right_way ? a : b, round_the_right_way ? b : a });
        }
    }
    end();
    if (more > 0.0f) { // the round on top
        begin("own_round", { 0.50f, 0.34f, 0.13f, 1.0f }, 0.35f, 0.85f);
        constexpr size_t kRoundIt = 10u;
        const float ring[6][2] = { { -0.026f, 0.0f }, { -0.026f, 0.0048f }, { 0.006f, 0.0046f }, { 0.011f, 0.0031f }, { 0.018f, 0.0030f }, { 0.030f, 0.0004f } }; // along, radius
        const Vec3 ahead = along.z > 0.0f ? along : along * -1.0f, side = { 1.0f, 0.0f, 0.0f }, over = middle + axis * (more + 0.0035f);
        uint32_t before = 0u;
        for (size_t r = 0u; r < 6u; ++r) {
            const uint32_t first = static_cast<uint32_t>(points.size());
            for (size_t k = 0u; k < kRoundIt; ++k) {
                const float a = kRound * static_cast<float>(k) / static_cast<float>(kRoundIt);
                const Vec3 out = side * std::cos(a) + axis * std::sin(a);
                MeshVertex v;
                v.pos = over + ahead * ring[r][0] + out * ring[r][1];
                v.normal = r < 1u ? ahead * -1.0f : out;
                add(v, true, 2u);
            }
            for (uint32_t k = 0u; r > 0u && k < kRoundIt; ++k) {
                const uint32_t n = (k + 1u) % kRoundIt;
                indices.insert(indices.end(), { before + k, before + n, first + n, before + k, first + n, first + k });
            }
            before = first;
        }
        end();
    }

    gun.vertices = std::move(points);
    gun.indices = std::move(indices);
    gun.submeshes = std::move(parts);
    gun.skin_vertices.assign(gun.vertices.size(), SkinVertexData{});
    for (size_t k = 0u; k < gun.vertices.size(); ++k) {
        gun.skin_vertices[k].bone_indices[0] = loose[k];
        gun.skin_vertices[k].bone_weights[0] = 255u;
    }
    gun.has_skinning = true;
    gun.inv_bind_poses_are_lh = true;
    gun.is_x_mirrored_lh = false;
    gun.inv_bind_poses.assign(kOwnGunBones, Mat4::identity());
    gun.mesh_bone_to_skeleton = { 0u, 1u, 2u, 3u, 4u };
    gun.skeleton_name = "own_gun";
}

} // namespace turncoat::assets

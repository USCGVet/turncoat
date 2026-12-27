#include "holiday_tree.h"

#include "holiday_builder.h"

namespace turncoat::render {

using namespace holiday;

namespace {

constexpr float kTall = 1.92f, kWide = 0.68f; // m, without the star

// How far its branches reach at a height
float Reach(float y) { return lerp(kWide, 0.05f, std::pow(saturate(y / kTall), 0.85f)); }

// A twig with its needles, from the stem at the lower edge of the picture outwards
int32_t AddTwig(LoadedLevel& level) {
    constexpr int kSize = 128;
    std::vector<Vec4> canvas(static_cast<size_t>(kSize) * kSize, Vec4{ 0.075f, 0.19f, 0.085f, 0.0f });
    const auto stroke = [&](const Vec2& from, const Vec2& to, float width, const Vec3& color) {
        const float s = static_cast<float>(kSize);
        const Vec2 a = from * s, d = (to - from) * s;
        const float w = width * s, len2 = std::max(1e-6f, d.x * d.x + d.y * d.y);
        const int x0 = std::max(0, static_cast<int>(std::min(a.x, a.x + d.x) - w) - 1), x1 = std::min(kSize - 1, static_cast<int>(std::max(a.x, a.x + d.x) + w) + 1);
        const int y0 = std::max(0, static_cast<int>(std::min(a.y, a.y + d.y) - w) - 1), y1 = std::min(kSize - 1, static_cast<int>(std::max(a.y, a.y + d.y) + w) + 1);
        for (int y = y0; y <= y1; ++y) {
            for (int x = x0; x <= x1; ++x) {
                const Vec2 p{ static_cast<float>(x) + 0.5f - a.x, static_cast<float>(y) + 0.5f - a.y };
                const float t = saturate((p.x * d.x + p.y * d.y) / len2);
                const Vec2 off = p - d * t;
                const float in = saturate(w * (1.0f - 0.6f * t) + 0.5f - std::sqrt(off.x * off.x + off.y * off.y));
                Vec4& c = canvas[static_cast<size_t>(y) * kSize + static_cast<size_t>(x)];
                c = { lerp(c.x, color.x, in), lerp(c.y, color.y, in), lerp(c.z, color.z, in), std::max(c.w, in) };
            }
        }
    };
    int n = 0;
    const auto needles = [&](const Vec2& from, const Vec2& to, float size) {
        const Vec2 way = to - from;
        const float len = std::sqrt(way.x * way.x + way.y * way.y);
        const Vec2 u = way / std::max(1e-5f, len), v{ -u.y, u.x };
        for (float at = 0.02f; at < len; at += 0.017f) {
            for (const float side : { -1.0f, 1.0f }) {
                const float lean = lerp(0.55f, 0.95f, Hash01(n, 3)), light = Hash01(n, 5), long_ = size * lerp(0.75f, 1.1f, Hash01(n, 7)) * lerp(1.0f, 0.6f, at / len);
                ++n;
                const Vec2 root = from + u * at;
                stroke(root, root + (u * std::cos(lean) + v * (side * std::sin(lean))) * long_, 0.0065f, { 0.07f + 0.10f * light, 0.20f + 0.22f * light, 0.08f + 0.09f * light });
            }
        }
        stroke(from, to, 0.008f, { 0.24f, 0.17f, 0.10f });
    };
    for (int k = 0; k < 7; ++k) {
        const float at = 0.04f + 0.125f * static_cast<float>(k), len = 0.44f * (1.0f - 0.55f * at);
        for (const float side : { -1.0f, 1.0f }) needles({ 0.5f, at }, { 0.5f + side * len * 0.86f, at + 0.03f * side + len * 0.52f }, 0.085f);
    }
    needles({ 0.5f, 0.0f }, { 0.5f, 0.93f }, 0.085f);
    return AddPicture(level, "holiday_fir", kSize, [&](float u, float v) {
        return canvas[static_cast<size_t>(v * static_cast<float>(kSize)) * kSize + static_cast<size_t>(u * static_cast<float>(kSize))];
    });
}

// A branch: a strip that hangs down from the stem to `y`, bent up a little at its end, folded along its middle like a roof
void Branch(Builder& b, float around, float y, float reach, float width, int pieces) {
    const Vec3 out{ std::sin(around), 0.0f, std::cos(around) }, side{ out.z, 0.0f, -out.x };
    uint32_t before[3] = {};
    for (int i = 0; i <= pieces; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(pieces);
        const Vec3 mid = out * (reach * t) + Vec3{ 0.0f, y + reach * (1.02f - 1.32f * t + 0.30f * t * t * t), 0.0f };
        const float w = 0.5f * width * lerp(1.0f, 0.86f, t), low = 0.45f * w;
        const uint32_t now[3] = { b.Corner(mid - side * w - Vec3{ 0.0f, low, 0.0f }, 0.0f, 0.02f + 0.96f * t), b.Corner(mid, 0.5f, 0.02f + 0.96f * t), b.Corner(mid + side * w - Vec3{ 0.0f, low, 0.0f }, 1.0f, 0.02f + 0.96f * t) };
        for (int k = 0; i > 0 && k < 2; ++k) {
            b.Face(before[k], now[k], now[k + 1]);
            b.Face(before[k], now[k + 1], before[k + 1]);
        }
        std::copy(now, now + 3, before);
    }
    b.Smooth();
}

// A cone of `around` corners, or with every other one pulled in: the crown of a tree seen from far away
void Skirt(Builder& b, float low, float high, float wide, int around, float pulled) {
    std::vector<Builder::Ring> rings(2u);
    for (int i = 0; i < around; ++i) {
        const float a = 2.0f * kPi * static_cast<float>(i) / static_cast<float>(around), r = wide * ((i & 1) != 0 ? pulled : 1.0f);
        rings[0].push_back({ std::sin(a) * r, low, std::cos(a) * r });
        rings[1].push_back({ std::sin(a) * 0.02f, high, std::cos(a) * 0.02f });
    }
    b.Skin(rings, 6.0f, 2.0f);
    b.Smooth();
}

void Star(Builder& b, const Vec3& at, float size) {
    for (const float side : { 1.0f, -1.0f }) {
        const uint32_t middle = b.Corner(at + Vec3{ 0.0f, 0.0f, side * 0.26f * size }, 0.5f, 0.5f);
        uint32_t first = 0u, last = 0u;
        for (int i = 0; i < 10; ++i) {
            const float a = kPi * static_cast<float>(i) / 5.0f, r = (i & 1) != 0 ? 0.42f * size : size;
            const uint32_t now = b.Corner(at + Vec3{ std::sin(a) * r, std::cos(a) * r, 0.0f }, 0.5f + 0.5f * std::sin(a), 0.5f);
            if (i == 0) first = now;
            else if (side > 0.0f) b.Face(middle, now, last);
            else b.Face(middle, last, now);
            last = now;
        }
        if (side > 0.0f) b.Face(middle, first, last);
        else b.Face(middle, last, first);
        b.Smooth();
    }
}

MeshLodLevel Tree(int32_t twig, int detail) {
    const MaterialClass shiny = MaterialClass::Clearcoat;
    Builder b;
    b.Begin({ "holiday_fir_inside", { 0.010f, 0.028f, 0.012f, 1.0f }, -1, -1, 1.0f });
    for (int k = 0; k < (detail < 2 ? 1 : 4); ++k) {
        const float y = 0.16f + 0.42f * static_cast<float>(k);
        Skirt(b, y, detail < 2 ? kTall : std::min(kTall, y + 0.75f), Reach(y) * (detail < 2 ? 0.30f : 0.95f), detail < 2 ? 9 : 14, detail < 2 ? 1.0f : 0.72f);
    }
    b.Begin({ "holiday_stem", { 0.055f, 0.032f, 0.018f, 1.0f }, -1, -1, 1.0f });
    Skirt(b, -0.25f, 0.9f, 0.035f, 7, 1.0f);
    if (detail < 3) {
        b.Begin({ "holiday_fir", { 1.0f, 1.0f, 1.0f, 1.0f }, twig, -1, 1.0f, true, 0.0f, MaterialClass::CarcMatte, true });
        const int tiers = detail < 2 ? 12 : 8;
        int n = 0;
        for (int k = 0; k < tiers; ++k) {
            const float y = lerp(0.06f, kTall - 0.12f, static_cast<float>(k) / static_cast<float>(tiers - 1)), reach = Reach(y);
            const int branches = std::max(4, static_cast<int>(std::lround(lerp(12.0f, 5.0f, y / kTall))));
            for (int i = 0; i < branches; ++i, ++n) {
                const float a = 2.0f * kPi * (static_cast<float>(i) + 0.45f * static_cast<float>(k) + 0.35f * Hash01(n, 11)) / static_cast<float>(branches);
                Branch(b, a, y + 0.07f * (Hash01(n, 12) - 0.5f), reach * lerp(0.86f, 1.08f, Hash01(n, 13)), 0.16f + 0.42f * reach, detail < 2 ? 3 : 1);
            }
        }
    }
    static constexpr struct { const char* name; Vec4 color; } kBalls[] = {
        { "holiday_ball_red", { 0.60f, 0.006f, 0.012f, 1.0f } }, { "holiday_ball_gold", { 0.72f, 0.36f, 0.05f, 1.0f } },
        { "holiday_ball_blue", { 0.012f, 0.07f, 0.55f, 1.0f } }, { "holiday_ball_silver", { 0.62f, 0.64f, 0.68f, 1.0f } } };
    const int corners = std::array{ 12, 8, 5, 4 }[static_cast<size_t>(detail)];
    for (int c = 0; c < 4; ++c) {
        b.Begin({ kBalls[c].name, kBalls[c].color, -1, -1, 0.30f, false, 0.0f, shiny });
        for (int i = c; i < 30; i += 4) {
            const float y = 0.14f + 1.42f * std::pow(static_cast<float>(i) / 29.0f, 1.15f), a = 2.39996f * static_cast<float>(i) + 0.5f;
            const Vec3 at{ std::sin(a) * Reach(y) * 0.88f, y, std::cos(a) * Reach(y) * 0.88f };
            Bobble(b, at, lerp(0.043f, 0.028f, y / kTall), corners, 0.0f);
        }
    }
    b.Begin({ "holiday_light", { 1.0f, 0.42f, 0.10f, 1.0f }, -1, -1, 1.0f, false, 1.5f });
    for (int i = 0; i < 44; ++i) {
        const float t = static_cast<float>(i) / 43.0f, y = 0.10f + 1.62f * t, a = 2.0f * kPi * 5.2f * std::pow(t, 0.8f);
        Bobble(b, { std::sin(a) * Reach(y) * 0.86f, y + 0.05f, std::cos(a) * Reach(y) * 0.86f }, detail < 2 ? 0.012f : 0.016f, detail < 2 ? 5 : 4, 0.0f);
    }
    b.Begin({ "holiday_star", { 1.0f, 0.46f, 0.05f, 1.0f }, -1, -1, 0.35f, true, 0.8f, shiny });
    Star(b, { 0.0f, kTall + 0.07f, 0.0f }, 0.13f);
    return b.Take();
}

} // namespace

void HolidayTree::Plant(LoadedLevel& level) {
    *this = {};
    if (level.map_name != "MP_Subway") return;
    // The flower box to the right of the ticket booth, seen from the flag
    const Vec3 near_by{ 89.1f, 65.0f, -226.3f };
    for (size_t i = 0u; i < level.static_placements.size(); ++i) {
        const StaticPlacement& p = level.static_placements[i];
        if (p.destruct_type < 0 || p.mesh_id < 0 || static_cast<size_t>(p.mesh_id) >= level.meshes.size()) continue;
        const LoadedMesh& mesh = level.meshes[static_cast<size_t>(p.mesh_id)];
        const bool box = mesh.name.find("coverbox_01") != std::string::npos;
        if (!box && mesh.name.find("ticketbooth_01_wall") == std::string::npos) continue;
        const Vec3 middle = p.transform.transform_point(mesh.bounds.center());
        if (distance_sq(middle, near_by) > (box ? 1.0f : 36.0f)) continue;
        holds_.push_back(static_cast<uint32_t>(i));
        if (box) foot_ = { middle.x, 65.16f, middle.z + 0.04f };
    }
    if (foot_.y == 0.0f) return;
    const int32_t twig = AddTwig(level);
    std::vector<MeshLodLevel> levels;
    for (int detail = 0; detail < 4; ++detail) levels.push_back(Tree(twig, detail));
    mesh_ = AddMesh(level, "holiday_fir", std::move(levels));
    level_ = &level;
}

// Until something close to it has been broken
bool HolidayTree::Stands(const RenderFrameData& f) const {
    for (const PieceMaskState& m : f.piece_masks) {
        if (std::find(holds_.begin(), holds_.end(), m.placement_idx) == holds_.end()) continue;
        const StaticPlacement& p = level_->static_placements[m.placement_idx];
        for (const DestructPart& part : level_->destruction.types[static_cast<size_t>(p.destruct_type)].parts) {
            if (part.states.empty() || part.states.front().piece < 0 || (m.hidden >> part.states.front().piece & 1u) == 0u) continue;
            if (distance_sq(p.transform.transform_point(part.bounds.center()), foot_ + Vec3{ 0.0f, 0.8f, 0.0f }) < 1.7f * 1.7f) return false;
        }
    }
    return true;
}

void HolidayTree::Show(RenderFrameData& f, uint32_t id) const {
    if (mesh_ < 0 || distance_sq(foot_, f.camera_pos) > 120.0f * 120.0f || !Stands(f)) return;
    f.loose_meshes.push_back({ mesh_, id, Mat4::translation(foot_) });
    if (f.fx.active && distance_sq(foot_, f.camera_pos) < 45.0f * 45.0f) {
        TcFxLight l;
        l.pos = foot_ + Vec3{ 0.0f, 0.9f, 0.75f };
        l.radius = 3.5f;
        l.color = { 1.15f, 0.56f, 0.20f };
        f.fx.lights.push_back(l);
    }
}

} // namespace turncoat::render

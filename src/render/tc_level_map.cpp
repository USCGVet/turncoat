#include "tc_level_map.h"

#include "../assets/tc_ui_assets.h"

#include <algorithm>
#include <cmath>

namespace turncoat::render {

namespace {

struct Layer {
    int w = 0, h = 0;
    std::vector<uint8_t> level;   // one byte per texel
    bool ok() const { return w > 0; }
    float At(int x, int y) const {
        x = std::clamp(x, 0, w - 1);
        y = std::clamp(y, 0, h - 1);
        return static_cast<float>(level[static_cast<size_t>(y) * w + x]);
    }
    float Sample(float u, float v) const {
        const float fx = u * static_cast<float>(w) - 0.5f, fy = v * static_cast<float>(h) - 0.5f;
        const int x = static_cast<int>(std::floor(fx)), y = static_cast<int>(std::floor(fy));
        const float tx = fx - static_cast<float>(x), ty = fy - static_cast<float>(y);
        const float a = At(x, y) + (At(x + 1, y) - At(x, y)) * tx;
        const float b = At(x, y + 1) + (At(x + 1, y + 1) - At(x, y + 1)) * tx;
        return (a + (b - a) * ty) * (1.0f / 255.0f);
    }
};

Layer Load(const assets::TcUiAssets& ui, int image) {
    Layer l;
    std::vector<uint8_t> px;
    if (image < 0 || !ui.DecodeImage(image, px)) return l;
    l.w = ui.images[static_cast<size_t>(image)].w;
    l.h = ui.images[static_cast<size_t>(image)].h;
    l.level.resize(static_cast<size_t>(l.w) * l.h);
    for (size_t i = 0u; i < l.level.size(); ++i) l.level[i] = px[i * 4u];
    return l;
}

float Sat(float v) { return std::clamp(v, 0.0f, 1.0f); }

} // namespace

struct TcLevelMap::Own { Layer picture, borders; };

TcLevelMap::~TcLevelMap() {
    if (bake_ && bake_->thread.joinable()) bake_->thread.join();
}

bool TcLevelMap::Init(const assets::TcUiAssets& ui, const std::string& map_name) {
    ui_ = &ui;
    valid_ = false;
    const assets::TcLevelInfo& level = assets::TcLevelInfoFor(map_name);
    if (level.parts.empty()) return false;
    folder_ = level.folder + "ui/";
    for (size_t i = 0u; i < ui.images.size(); ++i) {
        const std::string& n = ui.images[i].name;
        if (n.compare(0u, folder_.size(), folder_) != 0) continue;
        if (n.find("_satellite") != std::string::npos) satellite_ = static_cast<int>(i);
        else if (n.find("_detail_distancefield") != std::string::npos) detail_ = static_cast<int>(i);
        else if (n.find("_vegetation_distancefield") != std::string::npos) plants_ = static_cast<int>(i);
    }
    center_x_ = level.place.middle_x - level.map_x;
    center_z_ = level.map_z - level.place.middle_z;
    size_ = level.map_size;
    storeys_ = level.storeys;
    // The large map shows a little more around a building than its picture has
    const float more = storeys_.empty() ? 0.0f : 0.25f * size_;
    x0_ = level.map_x0 - more; x1_ = level.map_x1 + more; z0_ = level.map_z0 - more; z1_ = level.map_z1 + more;
    opacity_ = level.map_opacity;
    plan_edge_ = level.plan_edge;
    plan_opacity_ = level.plan_opacity;
    valid_ = satellite_ >= 0;
    return valid_;
}

bool TcLevelMap::Init(const assets::TcUiAssets& ui, const LoadedLevel& level) {
    if (!level.tc_rules) return Init(ui, level.map_name);
    const TextureData& map = level.minimap_override;
    const MinimapWorldBounds& all = level.minimap_bounds;
    valid_ = map.format == TextureFormat::RGBA8 && all.valid() && map.data.size() >= static_cast<size_t>(map.width) * map.height * 4u;
    if (!valid_) return false;
    ui_ = &ui;
    center_x_ = 0.5f * (all.min_x + all.max_x);
    center_z_ = 0.5f * (all.min_z + all.max_z);
    size_ = all.max_x - all.min_x;
    opacity_ = 0.8f;
    auto own = std::make_shared<Own>();
    Layer& picture = own->picture;
    picture.w = static_cast<int>(map.width);
    picture.h = static_cast<int>(map.height);
    picture.level.resize(static_cast<size_t>(map.width) * map.height);
    for (size_t i = 0u; i < picture.level.size(); ++i) {
        const uint8_t* const c = &map.data[i * 4u];
        picture.level[i] = static_cast<uint8_t>((c[0] * 77u + c[1] * 150u + c[2] * 29u) >> 8u);
    }
    x0_ = all.min_x; x1_ = all.max_x; z0_ = all.min_z; z1_ = all.max_z;
    if (!level.play_areas.empty() && level.play_areas.front().outline.size() >= 3u) {
        constexpr int kSide = 512;
        constexpr float kRim = 60.0f; // m
        const std::vector<Vec2>& o = level.play_areas.front().outline;
        Layer& out = own->borders;
        out.w = out.h = kSide;
        out.level.assign(static_cast<size_t>(kSide) * kSide, 255u);
        std::vector<float> cuts;
        for (int y = 0; y < kSide; ++y) {
            const float z = all.max_z - (static_cast<float>(y) + 0.5f) * size_ / kSide;
            cuts.clear();
            for (size_t i = 0u, j = o.size() - 1u; i < o.size(); j = i++) if ((o[i].y > z) != (o[j].y > z)) cuts.push_back(o[i].x + (o[j].x - o[i].x) * (z - o[i].y) / (o[j].y - o[i].y));
            std::sort(cuts.begin(), cuts.end());
            for (size_t k = 0u; k + 1u < cuts.size(); k += 2u) {
                const int a = std::max(0, static_cast<int>((cuts[k] - all.min_x) * kSide / size_)), b = std::min(kSide - 1, static_cast<int>((cuts[k + 1u] - all.min_x) * kSide / size_));
                for (int x = a; x <= b; ++x) out.level[static_cast<size_t>(y) * kSide + x] = 0u;
            }
        }
        float lo_x = 1e9f, hi_x = -1e9f, lo_z = 1e9f, hi_z = -1e9f;
        for (const Vec2& p : o) { lo_x = std::min(lo_x, p.x); hi_x = std::max(hi_x, p.x); lo_z = std::min(lo_z, p.y); hi_z = std::max(hi_z, p.y); }
        for (const ControlPointDef& cp : level.control_points) { // a base may lie outside
            lo_x = std::min(lo_x, cp.pos.x); hi_x = std::max(hi_x, cp.pos.x); lo_z = std::min(lo_z, cp.pos.z); hi_z = std::max(hi_z, cp.pos.z);
        }
        x0_ = std::max(x0_, lo_x - kRim); x1_ = std::min(x1_, hi_x + kRim); z0_ = std::max(z0_, lo_z - kRim); z1_ = std::min(z1_, hi_z + kRim);
    }
    own_ = std::move(own);
    return true;
}

void TcLevelMap::Update(TcMapBorders borders, uint8_t team, uint8_t attackers, uint8_t stage, float pixels_per_meter, const Vec3& viewer) {
    if (!valid_) return;
    int storey = -1, beside = -1; // beside the building: the floor at that height
    for (size_t i = 0u; i < storeys_.size(); ++i) {
        const Vec3 &a = storeys_[i].low, &b = storeys_[i].high;
        const bool in = viewer.x >= a.x && viewer.x < b.x && viewer.y >= a.y && viewer.y < b.y && viewer.z >= a.z && viewer.z < b.z;
        if (in) { storey = static_cast<int>(i); break; }
        if (storeys_[i].otherwise) storey = static_cast<int>(i);
        if (viewer.y >= a.y && viewer.y < b.y) beside = static_cast<int>(i);
    }
    if (storey < 0) storey = beside;
    const char side = team == 2u ? '2' : '1';
    const bool attack = attackers == 0u || attackers == team;
    const char n = static_cast<char>('1' + std::min<uint8_t>(stage, 3u));
    std::string area;
    switch (borders) {
    case TcMapBorders::Conquest: area = std::string("dfcs") + side; break;
    case TcMapBorders::Rush: area = std::string(attack ? "rushattacker" : "rushdefender") + n; break;
    case TcMapBorders::SquadRush: area = std::string(attack ? "dfsra" : "dfsrd") + (stage > 0u ? '2' : '1'); break;
    case TcMapBorders::TeamDeathmatch: area = "dftdm"; break;
    case TcMapBorders::SquadDeathmatch: area = "dfsdm"; break;
    }
    float ppm = pixels_per_meter > 3.0f ? 4.0f : (pixels_per_meter > 2.0f ? 3.0f : 2.0f);
    if (own_) ppm = std::min(ppm, std::max(1.0f, std::floor(4096.0f / std::max(x1_ - x0_, z1_ - z0_)))); // some are two kilometres wide
    wanted_ = area + static_cast<char>('0' + static_cast<int>(ppm));

    if (bake_) {
        if (!bake_->done.load(std::memory_order_acquire)) return;
        bake_->thread.join();
        texture_.Resize(bake_->w, bake_->h);
        texture_.rgba.swap(bake_->rgba);
        shown_ = bake_->borders;
        shown_storey_ = bake_->storey;
        bake_.reset();
    }
    if (shown_ == wanted_ && shown_storey_ == storey) return;
    bake_ = std::make_unique<Bake>();
    bake_->borders = wanted_;
    bake_->storey = storey;
    bake_->w = static_cast<uint32_t>((x1_ - x0_) * ppm);
    bake_->h = static_cast<uint32_t>((z1_ - z0_) * ppm);
    Bake* b = bake_.get();
    b->thread = std::thread([this, b] { Run(*b); b->done.store(true, std::memory_order_release); });
}

void TcLevelMap::Run(Bake& b) const {
    const Layer sat = own_ ? own_->picture : Load(*ui_, satellite_), detail = Load(*ui_, detail_), plants = Load(*ui_, plants_);
    const Layer area = own_ ? own_->borders : Load(*ui_, ui_->FindImage(folder_ + "combatarea/" + b.borders.substr(0u, b.borders.size() - 1u) + "_win32_sdf"));
    const Layer hatch = Load(*ui_, ui_->FindImage("ui/hud/minimap/combatarea"));
    const Layer plan = Load(*ui_, b.storey < 0 ? -1 : ui_->FindImage(storeys_[static_cast<size_t>(b.storey)].plan + "_win32_sdf"));
    b.rgba.assign(static_cast<size_t>(b.w) * b.h * 4u, 0u);
    if (!sat.ok()) return;

    // Colors and slopes as set in the level's UI description.
    const float ppm = static_cast<float>(b.w) / (x1_ - x0_);
    const float edge = 4.0f * ppm;
    const float line = plan.ok() ? 50.0f * ppm * size_ / static_cast<float>(plan.w) : 0.0f; // the plan falls by a fiftieth a texel
    auto rows = [&](uint32_t from, uint32_t to) {
        for (uint32_t y = from; y < to; ++y) {
            const float z = z1_ - (static_cast<float>(y) + 0.5f) / ppm;
            const float v = 0.5f - (z - center_z_) / size_;
            uint8_t* px = b.rgba.data() + static_cast<size_t>(y) * b.w * 4u;
            for (uint32_t x = 0u; x < b.w; ++x, px += 4) {
                const float u = 0.5f + (x0_ + (static_cast<float>(x) + 0.5f) / ppm - center_x_) / size_;
                const float mu = u > 1.0f ? 2.0f - u : std::fabs(u);     // the town goes on, mirrored, where the picture ends
                const float mv = v > 1.0f ? 2.0f - v : std::fabs(v);
                const float s = sat.Sample(mu, mv);
                float r = s * 0.3f, g = s * 0.6f, bl = s * 0.8f, cover = opacity_;
                auto over = [&](float cr, float cg, float cb, float a) {
                    const float all = cover + (1.0f - cover) * a, share = all > 0.0f ? a / all : 0.0f;
                    r += (cr - r) * share; g += (cg - g) * share; bl += (cb - bl) * share;
                    cover = all;
                };
                if (detail.ok()) over(0.9f, 1.0f, 1.0f, 0.3f * Sat((detail.Sample(mu, v) - 0.5f) * 2.0f * edge + 0.5f));
                if (plants.ok()) over(0.9f, 1.0f, 1.0f, 0.1f * Sat((plants.Sample(mu, v) - 0.5f) * 5.0f * edge + 0.5f));
                if (plan.ok()) over(0.9f, 1.0f, 1.0f, plan_opacity_ * Sat((plan.Sample(u, v) - plan_edge_) * line + 0.5f));
                if (area.ok()) {
                    const float out = Sat((area.Sample(u, v) - 0.496f) * 18.75f + 0.5f);
                    if (out > 0.0f) {
                        const float hu = u * 70.0f, hv = v * 70.0f;
                        const float h = hatch.ok() ? hatch.Sample(hu - std::floor(hu), hv - std::floor(hv)) : 1.0f;
                        over(0.991f, 0.706f, 0.513f, 0.45f * out * h);
                    }
                }
                px[0] = static_cast<uint8_t>(Sat(r) * 255.0f + 0.5f);
                px[1] = static_cast<uint8_t>(Sat(g) * 255.0f + 0.5f);
                px[2] = static_cast<uint8_t>(Sat(bl) * 255.0f + 0.5f);
                // The rim is clear, so that nothing smears where the picture ends.
                px[3] = x == 0u || y == 0u || x + 1u == b.w || y + 1u == b.h ? 0u : static_cast<uint8_t>(Sat(cover) * 255.0f + 0.5f);
            }
        }
    };
    constexpr uint32_t kParts = 4u;
    std::vector<std::thread> pool;
    for (uint32_t i = 1u; i < kParts; ++i) pool.emplace_back(rows, b.h * i / kParts, b.h * (i + 1u) / kParts);
    rows(0u, b.h / kParts);
    for (std::thread& t : pool) t.join();
}

} // namespace turncoat::render

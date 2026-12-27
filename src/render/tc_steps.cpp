#include "tc_effects.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace turncoat::render {

namespace {

// Of TC's foot plants (SoldierFootplantEffectComponentData): how far away they are still looked at, how fast somebody has
// to be, and how close to the ground a boot counts as down
constexpr float kReach = 20.0f, kSpeed = 1.1f, kDown = 0.06f;

} // namespace

void TcSteps::SetLevel(const LoadedLevel& level) {
    models_.assign(level.soldier_variant_meshes.size(), {});
    walkers_.clear();
    before_.clear();
    steps.clear();
    for (size_t v = 0u; v < models_.size(); ++v) {
        const LoadedMesh& m = level.soldier_variant_meshes[v];
        Model& o = models_[v];
        if (!m.valid() || !m.skinning_valid()) continue;
        o.mirror = m.needs_palette_mirror_x();
        o.moved = m.has_skin_post_transform;
        if (o.moved) {
            o.post = m.skin_post_transform;
            o.inv_post = o.post.inverse();
        }
        const float ground = m.bounds.min_pt.y; // some models have a stray triangle below their feet, which the bounds leave out
        for (int side = 0; side < 2; ++side) {
            std::unordered_map<uint32_t, uint32_t> votes;
            Vec3 sum{};
            uint32_t n = 0u, most = 0u;
            for (size_t i = 0u; i < m.vertices.size(); ++i) {
                const Vec3& p = m.vertices[i].pos;
                if (std::fabs(p.y - ground) > 0.03f || (p.x < 0.0f) != (side == 0)) continue;
                const SkinVertexData& w = m.skin_vertices[i];
                int best = 0;
                for (int k = 1; k < 4; ++k) if (w.bone_weights[k] > w.bone_weights[best]) best = k;
                ++votes[w.bone_indices[best]];
                sum += p;
                ++n;
            }
            if (n == 0u) continue;
            Model::Sole& s = o.soles[side];
            s.pos = sum / static_cast<float>(n);
            s.found = true;
            for (const auto& [bone, count] : votes) if (count > most || (count == most && bone < s.bone)) { most = count; s.bone = bone; }
        }
    }
}

void TcSteps::Update(const RenderFrameData& f, float dt) {
    steps.clear();
    if (dt <= 0.0f) return;
    walkers_.swap(before_);
    walkers_.clear();
    const size_t count = std::min({ f.soldiers.size(), f.soldier_ids.size(), f.soldier_palette_offsets.size(), f.soldier_palette_counts.size(), f.soldier_variant_indices.size() });
    for (size_t i = 0u; i < count; ++i) {
        const SoldierInstance& s = f.soldiers[i];
        if ((s.team_and_flags & (1u << 6)) != 0u || distance_sq(s.pos, f.camera_pos) > kReach * kReach) continue;
        const uint32_t model = f.soldier_variant_indices[i], first = f.soldier_palette_offsets[i], bones = f.soldier_palette_counts[i];
        if (model >= models_.size() || first == UINT32_MAX || static_cast<size_t>(first) + bones > f.skin_palettes.size()) continue;
        const Model& m = models_[model];
        Walker w;
        w.id = f.soldier_ids[i];
        w.pos = s.pos;
        const Mat4 place = Mat4::rotation_y(s.yaw) * Mat4::translation(s.pos);
        Vec3 sole[2];
        for (int k = 0; k < 2; ++k) {
            const Model::Sole& o = m.soles[k];
            sole[k] = s.pos;
            if (!o.found || o.bone >= bones) continue;
            const Mat4& raw = f.skin_palettes[first + o.bone];
            Vec3 p = m.moved ? m.inv_post.transform_point(o.pos) : o.pos;
            p = (m.mirror ? ConjugateMirrorX(raw) : raw).transform_point(p);
            if (m.moved) p = m.post.transform_point(p);
            w.height[k] = p.y - o.pos.y;
            sole[k] = place.transform_point(p);
        }
        const auto was = std::find_if(before_.begin(), before_.end(), [&](const Walker& b) { return b.id == w.id; });
        if (was != before_.end() && distance_sq(was->pos, w.pos) < 1.0f) {
            const Vec3 way = w.pos - was->pos;
            const float speed = std::min(9.0f, std::sqrt(way.x * way.x + way.z * way.z) / dt);
            w.speed = was->speed + (speed - was->speed) * std::min(1.0f, dt * 8.0f);
            for (int k = 0; k < 2; ++k) {
                if (w.speed > kSpeed && w.height[k] < kDown && was->height[k] >= kDown) steps.push_back({ sole[k], way * (1.0f / std::max(1e-4f, length(way))), false });
            }
        }
        walkers_.push_back(w);
    }
    // One's own come with their sound: there is no picture of one's own legs
    for (const AudioEvent& e : f.audio_events) {
        if (e.is_player && e.sound_name.rfind("step_", 0u) == 0u && e.sound_name != "step_ladder") steps.push_back({ e.pos, f.camera_fwd, true });
    }
    std::sort(steps.begin(), steps.end(), [&](const Step& a, const Step& b) { return distance_sq(a.pos, f.camera_pos) < distance_sq(b.pos, f.camera_pos); });
}

void TcEffects::TakeSteps(const RenderFrameData& f, float dt) {
    constexpr float kEachSecond = 40.0f, kAtOnce = 10.0f; // in a crowd only the nearest do
    constexpr size_t kSpareParticles = 1500u, kSpareSources = 400u;
    steps_left_ = std::min(kAtOnce, steps_left_ + dt * kEachSecond);
    steps_.Update(f, dt);
    for (const TcSteps::Step& s : steps_.steps) {
        // Dust under boots is the first thing to go when there is much else in the air
        if (steps_left_ < 1.0f || !ground_ || free_particles_.size() < kSpareParticles || free_sources_.size() < kSpareSources) return;
        const uint8_t on = ground_(s.pos);
        const int32_t effect = on < data_->steps.size() ? data_->steps[on] : -1;
        if (effect < 0) continue;
        steps_left_ -= 1.0f;
        // They throw it behind them
        Start(effect, Mat4::rotation_y(std::atan2(s.dir.x, s.dir.z)) * Mat4::translation(s.pos + Vec3{ 0.0f, 0.05f, 0.0f }), 1.0f, -1, kReach);
    }
}

} // namespace turncoat::render

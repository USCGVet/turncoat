#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

#include "../core/types.h"
#include "helpers.h"

namespace turncoat::render {

// A picture's bone matrices the way the meshes want them: some mirrored, some moved into the space of a mesh. Only the
// stretches somebody asks for are made, one behind the other, each once per wish: whoever asks for the same is sent to the
// same place.
class PaletteSlices {
public:
    // `raw` and the meshes asked for have to stay as they are until Write()
    void Begin(const std::vector<Mat4>& raw) {
        raw_ = raw.data();
        first_.assign(raw.size(), -1);
        made_.clear();
        count_ = 0u;
    }

    // The stretch has to lie inside the raw matrices.
    template <class Mesh>
    uint32_t Find(const Mesh* mesh, uint32_t at, uint32_t bones, bool in_mesh_space) {
        const bool mirror = !in_mesh_space && mesh && mesh->needs_palette_mirror_x;
        const bool moved = !in_mesh_space && mesh && mesh->has_skin_post_xform;
        const Mat4* before = moved ? &mesh->skin_inv_post_xform : nullptr;
        const Mat4* after = moved ? &mesh->skin_post_xform : nullptr;
        for (int32_t k = first_[at]; k >= 0; k = made_[static_cast<size_t>(k)].next) {
            const Made& m = made_[static_cast<size_t>(k)];
            if (m.bones < bones || m.mirror != mirror || (m.after != nullptr) != moved) continue;
            if (m.after == after || std::memcmp(m.after, after, sizeof(Mat4)) == 0) return m.to;
        }
        made_.push_back({ before, after, at, count_, bones, first_[at], mirror });
        first_[at] = static_cast<int32_t>(made_.size()) - 1;
        count_ += bones;
        return made_.back().to;
    }

    uint32_t Count() const { return count_; } // matrices

    // `to` has room for `room` matrices and is only written to: it may be memory the card reads from
    void Write(Mat4* to, uint32_t room) const {
        const auto some = [&](uint32_t, uint32_t begin, uint32_t end) {
            for (uint32_t k = begin; k < end; ++k) {
                const Made& m = made_[k];
                const uint32_t n = m.to < room ? std::min(m.bones, room - m.to) : 0u;
                const Mat4* from = raw_ + m.from;
                Mat4* out = to + m.to;
                if (!m.mirror && !m.after) {
                    std::memcpy(static_cast<void*>(out), from, n * sizeof(Mat4));
                } else if (!m.after) {
                    for (uint32_t b = 0u; b < n; ++b) out[b] = ConjugateMirrorX(from[b]);
                } else {
                    for (uint32_t b = 0u; b < n; ++b) out[b] = *m.before * (m.mirror ? ConjugateMirrorX(from[b]) : from[b]) * *m.after;
                }
            }
        };
        const uint32_t n = static_cast<uint32_t>(made_.size());
        if (n < 24u) {
            some(0u, 0u, n);
        } else {
            Helpers().parallel_for(n, 8u, some);
        }
    }

private:
    struct Made {
        const Mat4* before;
        const Mat4* after; // null = not moved
        uint32_t from, to, bones;
        int32_t next;
        bool mirror;
    };

    const Mat4* raw_ = nullptr;
    std::vector<int32_t> first_; // by place in the raw matrices: into made_ or -1
    std::vector<Made> made_;
    uint32_t count_ = 0u;
};

// What the tests want to know about a picture's matrices, worked out from some hundred of them when somebody asks
class PaletteFacts {
public:
    void Take(const std::vector<Mat4>& now) {
        before_.swap(now_);
        before_of_ = of_;
        of_ = now.size();
        now_.clear();
        for (size_t i = 0u; i < of_; i += Step()) now_.push_back(now[i]);
    }

    void AddTo(SkinningRuntimeStats& s) const {
        if (now_.empty()) return;
        uint64_t hash = 14695981039346656037ull;
        size_t not_identity = 0u;
        float change = 0.0f; // largest step since the picture before
        for (size_t i = 0u; i < now_.size(); ++i) {
            float off = 0.0f;
            for (int r = 0; r < 4; ++r) {
                for (int c = 0; c < 4; ++c) {
                    const float v = now_[i].m[r][c] == 0.0f ? 0.0f : now_[i].m[r][c]; // -0 counts as 0
                    off = std::max(off, std::fabs(v - (r == c ? 1.0f : 0.0f)));
                    uint32_t bits = 0u;
                    std::memcpy(&bits, &v, 4);
                    hash = (hash ^ bits) * 1099511628211ull;
                    if (before_of_ == of_) change = std::max(change, std::fabs(v - before_[i].m[r][c]));
                }
            }
            if (off > 1e-4f) not_identity += Step();
        }
        s.non_identity_palette_matrices = static_cast<uint32_t>(std::min(not_identity, of_));
        s.palette_hash = hash;
        s.palette_frame_delta = change;
    }

private:
    size_t Step() const { return std::max<size_t>(1u, of_ / 512u); }

    std::vector<Mat4> now_, before_;
    size_t of_ = 0u, before_of_ = 0u; // so many there were
};

} // namespace turncoat::render

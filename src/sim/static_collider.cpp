#include "static_collider.h"
#include "../core/on_all_cores.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <mutex>
#include <string>
#include <type_traits>
#include <unordered_map>

namespace turncoat::sim {

namespace {

inline float sample_terrain_exact_local(const TerrainData& terrain, float wx, float wz) {
    if (!terrain.valid()) return 0.0f;
    const float u = clamp_val((wx / terrain.world_size_x) + 0.5f, 0.0f, 1.0f);
    const float v = clamp_val((wz / terrain.world_size_z) + 0.5f, 0.0f, 1.0f);

    const float fx = u * static_cast<float>(terrain.width - 1u);
    const float fz = v * static_cast<float>(terrain.height - 1u);
    const uint32_t x0 = static_cast<uint32_t>(fx);
    const uint32_t z0 = static_cast<uint32_t>(fz);
    const uint32_t x1 = std::min(x0 + 1u, terrain.width - 1u);
    const uint32_t z1 = std::min(z0 + 1u, terrain.height - 1u);
    const float tx = fx - static_cast<float>(x0);
    const float tz = fz - static_cast<float>(z0);

    const float h00 = terrain.heights[static_cast<size_t>(z0) * terrain.width + x0];
    const float h10 = terrain.heights[static_cast<size_t>(z0) * terrain.width + x1];
    const float h01 = terrain.heights[static_cast<size_t>(z1) * terrain.width + x0];
    const float h11 = terrain.heights[static_cast<size_t>(z1) * terrain.width + x1];
    if (terrain.is_open(h00, h10, h01, h11)) return terrain.open_height;

    if (tx + tz <= 1.0f) {
        return h00 + (h10 - h00) * tx + (h01 - h00) * tz;
    }
    return h11 + (h01 - h11) * (1.0f - tx) + (h10 - h11) * (1.0f - tz);
}

inline bool is_finite_vec3(const Vec3& p) {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}

bool is_carrier_name_hint(const std::string& s) {
    return s.find("carrier") != std::string::npos ||
           s.find("essex") != std::string::npos ||
           s.find("wasp") != std::string::npos ||
           s.find("nimitz") != std::string::npos ||
           s.find("ship_deck") != std::string::npos;
}

bool is_bridge_name_hint(const std::string& s) {
    return s.find("bridge") != std::string::npos ||
           s.find("viaduct") != std::string::npos ||
           s.find("overpass") != std::string::npos ||
           s.find("pier") != std::string::npos ||
           s.find("dock") != std::string::npos;
}

std::string to_lower_ascii(const std::string& s) {
    std::string out = s;
    for (char& c : out) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

bool contains_ci(const std::string& hay, const char* needle) {
    return hay.find(needle) != std::string::npos;
}

bool is_foliage_or_non_solid_name(const std::string& name_lo) {
    if (name_lo.empty()) return false;

    // Foliage, undergrowth, palms, bushes, grass, decals, thin wire fences, clutter
    static const char* kSkipKeywords[] = {
        "palm", "bush", "shrub", "grass", "fern", "weed", "foliage",
        "undergrowth", "overgrowth", "vegetation", "veg_", "hedge",
        "bamboo", "cactus", "flower", "plant", "vine", "ivy", "leaf", "leaves",
        "pine", "cypress", "olive", "eucalyptus", "oak", "birch", "spruce",
        "willow", "poplar", "maple", "jungle", "canopy", "branch", "twig",
        "waterlily", "lilypad", "azalea", "hawthorn", "e3fulhack",
        "decal", "puddle", "roadspline", "flagpole", "barbed", "barbwire",
        "razorwire", "wirefence", "chainlink", "fence_wire", "chickenwire",
        "fence", "powerline", "cable", "clothesline", "lamp", "streetlight",
        "lightpost", "signpost", "ambient", "emitter", "effect", "ladder",
        "netting", "rope", "trash", "rubbish", "litter", "paper", "cardboard"
    };

    const bool has_cabledrum = contains_ci(name_lo, "cabledrum");
    for (const char* kw : kSkipKeywords) {
        if (has_cabledrum && std::strcmp(kw, "cable") == 0) continue;
        if (contains_ci(name_lo, kw)) return true;
    }

    // Check "tree" without matching "street"
    size_t pos = name_lo.find("tree");
    while (pos != std::string::npos) {
        const bool is_street = (pos >= 1 && name_lo[pos - 1] == 's');
        if (!is_street) return true;
        pos = name_lo.find("tree", pos + 4);
    }

    return false;
}

bool is_all_alpha_test_mesh(const LoadedMesh& mesh) {
    if (mesh.submeshes.empty()) return false;
    for (const auto& sm : mesh.submeshes) {
        if (!sm.alpha_test && !sm.alpha_blend && !sm.skip_collision) return false;
    }
    return true;
}

struct LocalSubBox {
    Vec3 min_p;
    Vec3 max_p;
};

// Sprint 18: Exact 3D Sutherland-Hodgman clipping of a triangle against horizontal Y-slab [y_lo, y_hi].
// Produces 0..5 vertices so doorway lintels (y=2.1..3.0m) NEVER bleed into doorway openings (y=0..2.1m)!
int clip_tri_to_y_band(
    const Vec3& v0,
    const Vec3& v1,
    const Vec3& v2,
    float y_lo,
    float y_hi,
    Vec3 out_poly[8])
{
    Vec3 tmp[8];
    Vec3 src[3] = { v0, v1, v2 };

    // Pass 1: Clip against y >= y_lo
    int n_tmp = 0;
    for (int i = 0; i < 3; ++i) {
        const Vec3& a = src[i];
        const Vec3& b = src[(i + 1) % 3];
        const bool a_in = (a.y >= y_lo);
        const bool b_in = (b.y >= y_lo);
        if (a_in && b_in) {
            tmp[n_tmp++] = b;
        } else if (a_in && !b_in) {
            const float denom = b.y - a.y;
            const float t = (std::abs(denom) > 1e-7f) ? clamp_val((y_lo - a.y) / denom, 0.0f, 1.0f) : 0.0f;
            tmp[n_tmp++] = a + (b - a) * t;
        } else if (!a_in && b_in) {
            const float denom = b.y - a.y;
            const float t = (std::abs(denom) > 1e-7f) ? clamp_val((y_lo - a.y) / denom, 0.0f, 1.0f) : 0.0f;
            tmp[n_tmp++] = a + (b - a) * t;
            tmp[n_tmp++] = b;
        }
    }
    if (n_tmp < 3) return 0;

    // Pass 2: Clip against y <= y_hi
    int n_out = 0;
    for (int i = 0; i < n_tmp; ++i) {
        const Vec3& a = tmp[i];
        const Vec3& b = tmp[(i + 1) % n_tmp];
        const bool a_in = (a.y <= y_hi);
        const bool b_in = (b.y <= y_hi);
        if (a_in && b_in) {
            out_poly[n_out++] = b;
        } else if (a_in && !b_in) {
            const float denom = b.y - a.y;
            const float t = (std::abs(denom) > 1e-7f) ? clamp_val((y_hi - a.y) / denom, 0.0f, 1.0f) : 0.0f;
            out_poly[n_out++] = a + (b - a) * t;
        } else if (!a_in && b_in) {
            const float denom = b.y - a.y;
            const float t = (std::abs(denom) > 1e-7f) ? clamp_val((y_hi - a.y) / denom, 0.0f, 1.0f) : 0.0f;
            out_poly[n_out++] = a + (b - a) * t;
            out_poly[n_out++] = b;
        }
    }
    return (n_out >= 3) ? n_out : 0;
}

// Exact 2D triangle vs axis-aligned rectangle overlap test on the XZ plane.
// Prevents diagonal walls from filling empty corner cells with invisible barriers!
bool tri_overlaps_rect_xz(
    float ax, float az,
    float bx, float bz,
    float cx, float cz,
    float rx0, float rz0,
    float rx1, float rz1)
{
    const float tmin_x = std::min({ax, bx, cx});
    const float tmax_x = std::max({ax, bx, cx});
    if (tmax_x < rx0 || tmin_x > rx1) return false;

    const float tmin_z = std::min({az, bz, cz});
    const float tmax_z = std::max({az, bz, cz});
    if (tmax_z < rz0 || tmin_z > rz1) return false;

    // Separating-axis test against the 3 triangle edge normals
    const float ex[3] = {bx - ax, cx - bx, ax - cx};
    const float ez[3] = {bz - az, cz - bz, az - cz};
    const float vx[3] = {ax, bx, cx};
    const float vz[3] = {az, bz, cz};

    // Winding sign (2D cross product)
    const float area2 = (bx - ax) * (cz - az) - (bz - az) * (cx - ax);
    const float sign = (area2 >= 0.0f) ? 1.0f : -1.0f;

    for (int i = 0; i < 3; ++i) {
        // Outward normal for CCW/CW triangle
        const float nx =  ez[i] * sign;
        const float nz = -ex[i] * sign;
        // Minimum signed distance of any rectangle corner to this edge
        const float px = (nx >= 0.0f) ? rx0 : rx1;
        const float pz = (nz >= 0.0f) ? rz0 : rz1;
        if ((px - vx[i]) * nx + (pz - vz[i]) * nz > 1e-4f) {
            return false; // Entire rectangle lies outside this edge
        }
    }
    return true;
}

// Decomposes a LoadedMesh's ACTUAL rendered opaque wall triangles into tight merged
// local-space sub-boxes! Eliminates invisible barriers in L-shaped buildings, open
// hangars, courtyards, archways, under bridges/overhangs, and over flat docks/piers.
// `pieces`: only these pieces of a breakable mesh.
void decompose_mesh_solid_subboxes(const LoadedMesh& mesh, std::vector<LocalSubBox>& out_boxes, bool trunk_only = false,
                                   uint64_t pieces = ~0ull) {
    out_boxes.clear();
    if (!mesh.bounds.valid()) return;

    // Synthetic bounds-only test meshes (no triangle buffers): preserve single-box fallback
    if (mesh.vertices.empty() || mesh.indices.size() < 3) {
        out_boxes.push_back({mesh.bounds.min_pt, mesh.bounds.max_pt});
        return;
    }

    const float trunk_y_lo = mesh.bounds.min_pt.y;
    const float trunk_y_hi = mesh.bounds.min_pt.y + 2.8f;

    // Pass 1: Compute tight bounds of ONLY opaque, non-horizontal wall triangles
    AABB wall_bounds;
    uint32_t wall_tri_count = 0;
    for (const auto& sm : mesh.submeshes) {
        if (sm.alpha_test || sm.alpha_blend || sm.skip_collision) continue;
        const size_t iend = std::min(static_cast<size_t>(sm.index_offset + sm.index_count), mesh.indices.size());
        for (size_t idx = sm.index_offset; idx + 2 < iend; idx += 3) {
            const uint32_t i0 = mesh.indices[idx];
            const uint32_t i1 = mesh.indices[idx + 1];
            const uint32_t i2 = mesh.indices[idx + 2];
            if (i0 >= mesh.vertices.size() || i1 >= mesh.vertices.size() || i2 >= mesh.vertices.size()) continue;
            if (((pieces >> DecodePieceTag(mesh.vertices[i0].tangent.w)) & 1ull) == 0ull) continue;
            const Vec3& v0 = mesh.vertices[i0].pos;
            const Vec3& v1 = mesh.vertices[i1].pos;
            const Vec3& v2 = mesh.vertices[i2].pos;
            const Vec3 cr = cross(v1 - v0, v2 - v0);
            const float area2 = length(cr);
            if (area2 < 1e-4f) continue;

            const float tmin_y = std::min({v0.y, v1.y, v2.y});
            const float tmax_y = std::max({v0.y, v1.y, v2.y});
            const float ny = std::abs(cr.y) / area2;
            // Skip flat/walkable floors, bridge decks, runways, pier decks, flat roofs
            if (ny > 0.68f && (tmax_y - tmin_y) < 0.65f) continue;

            if (trunk_only) {
                Vec3 clipped[6];
                const int nclip = clip_tri_to_y_band(v0, v1, v2, trunk_y_lo, trunk_y_hi, clipped);
                if (nclip < 3) continue;
                for (int ci = 0; ci < nclip; ++ci) {
                    wall_bounds.expand(clipped[ci]);
                }
                ++wall_tri_count;
                continue;
            }

            wall_bounds.expand(v0);
            wall_bounds.expand(v1);
            wall_bounds.expand(v2);
            ++wall_tri_count;
        }
    }

    if (wall_tri_count == 0 || !wall_bounds.valid()) {
        return;
    }

    const Vec3 span = wall_bounds.max_pt - wall_bounds.min_pt;
    const float max_xz = std::max(span.x, span.z);
    const std::string mesh_lo = to_lower_ascii(mesh.name);
    const bool is_tc_cover_prop = contains_ci(mesh_lo, "tc_prop_") && !contains_ci(mesh_lo, "razorwire");
    const bool is_barricade_prop = contains_ci(mesh_lo, "woodenboard") || contains_ci(mesh_lo, "osbboard");
    const bool is_railing_prop = contains_ci(mesh_lo, "railing") || contains_ci(mesh_lo, "handrail") ||
                                 contains_ci(mesh_lo, "guardrail") || contains_ci(mesh_lo, "balustrade");
    const float min_xz_thresh = (is_tc_cover_prop || is_barricade_prop || is_railing_prop) ? 0.08f : 0.35f;
    const float min_y_thresh  = (is_tc_cover_prop || is_barricade_prop) ? 0.15f : (is_railing_prop ? 0.40f : 0.55f);
    if (max_xz < min_xz_thresh || span.y < min_y_thresh || max_xz > 260.0f) {
        return;
    }

    // Compact props/crates/pillars/tree-trunks (< 2.6m wide) stay as 1 tight wall-triangle box
    if (trunk_only || (max_xz <= 2.6f && span.y <= 3.6f)) {
        if (trunk_only && max_xz > 2.6f) {
            return;
        }
        out_boxes.push_back({wall_bounds.min_pt, wall_bounds.max_pt});
        return;
    }

    // Pass 2: Sprint 18 Doorway-Aware 3D Voxelization
    // High-resolution XZ grid (0.36..0.72m cells, max 96x96) x 0.85m Y-bands + exact 3D
    // Sutherland-Hodgman triangle-to-Y-slab clipping so 1.2m TC2 doorways stay 100% open!
    const float cell_xz = clamp_val(max_xz / 96.0f, 0.36f, 0.72f);
    const float band_y = 0.85f;
    // Clamp thin vertical wall panels (<= 0.48m thick along one horizontal axis, e.g. 0.38m
    // destructible walls) to 1 voxel along the thickness axis so front/back skins never split
    // into two disconnected <=0.19m layers with no interior cells for Pass 2.5.
    const bool thin_z_wall = (span.z <= 0.48f && span.x >= 0.8f && span.y >= 1.5f);
    const bool thin_x_wall = (span.x <= 0.48f && span.z >= 0.8f && span.y >= 1.5f);
    const int nx = thin_x_wall ? 1 : clamp_val(static_cast<int>(std::ceil(span.x / cell_xz)), 1, 96);
    const int nz = thin_z_wall ? 1 : clamp_val(static_cast<int>(std::ceil(span.z / cell_xz)), 1, 96);
    const int ny_bands = clamp_val(static_cast<int>(std::ceil(span.y / band_y)), 1, 18);

    const float dx = std::max(0.1f, span.x / static_cast<float>(nx));
    const float dz = std::max(0.1f, span.z / static_cast<float>(nz));
    const float dy = std::max(0.25f, span.y / static_cast<float>(ny_bands));
    const float inv_dx = 1.0f / dx;
    const float inv_dz = 1.0f / dz;
    const float inv_dy = 1.0f / dy;

    struct VoxelCell {
        bool occupied = false;
        float min_x = 1e30f, max_x = -1e30f;
        float min_y = 1e30f, max_y = -1e30f;
        float min_z = 1e30f, max_z = -1e30f;
    };

    const size_t slice_stride = static_cast<size_t>(nx) * static_cast<size_t>(nz);
    std::vector<VoxelCell> grid(static_cast<size_t>(ny_bands) * slice_stride);

    for (const auto& sm : mesh.submeshes) {
        if (sm.alpha_test || sm.alpha_blend || sm.skip_collision) continue;
        const size_t iend = std::min(static_cast<size_t>(sm.index_offset + sm.index_count), mesh.indices.size());
        for (size_t idx = sm.index_offset; idx + 2 < iend; idx += 3) {
            const uint32_t i0 = mesh.indices[idx];
            const uint32_t i1 = mesh.indices[idx + 1];
            const uint32_t i2 = mesh.indices[idx + 2];
            if (i0 >= mesh.vertices.size() || i1 >= mesh.vertices.size() || i2 >= mesh.vertices.size()) continue;
            if (((pieces >> DecodePieceTag(mesh.vertices[i0].tangent.w)) & 1ull) == 0ull) continue;
            const Vec3& v0 = mesh.vertices[i0].pos;
            const Vec3& v1 = mesh.vertices[i1].pos;
            const Vec3& v2 = mesh.vertices[i2].pos;
            const Vec3 cr = cross(v1 - v0, v2 - v0);
            const float area2 = length(cr);
            if (area2 < 1e-4f) continue;

            const float tmin_y = std::min({v0.y, v1.y, v2.y});
            const float tmax_y = std::max({v0.y, v1.y, v2.y});
            const float ny = std::abs(cr.y) / area2;
            if (ny > 0.68f && (tmax_y - tmin_y) < 0.65f) continue;

            const int iy0 = clamp_val(static_cast<int>(std::floor((tmin_y - wall_bounds.min_pt.y) * inv_dy)), 0, ny_bands - 1);
            const int iy1 = clamp_val(static_cast<int>(std::floor((tmax_y - wall_bounds.min_pt.y) * inv_dy)), 0, ny_bands - 1);

            for (int iy = iy0; iy <= iy1; ++iy) {
                const float cy0 = wall_bounds.min_pt.y + static_cast<float>(iy) * dy;
                const float cy1 = cy0 + dy;

                Vec3 poly[8];
                const int poly_n = clip_tri_to_y_band(v0, v1, v2, cy0, cy1, poly);
                if (poly_n < 3) continue;

                float cmin_x = poly[0].x, cmax_x = poly[0].x;
                float cmin_y = poly[0].y, cmax_y = poly[0].y;
                float cmin_z = poly[0].z, cmax_z = poly[0].z;
                for (int k = 1; k < poly_n; ++k) {
                    cmin_x = std::min(cmin_x, poly[k].x);
                    cmax_x = std::max(cmax_x, poly[k].x);
                    cmin_y = std::min(cmin_y, poly[k].y);
                    cmax_y = std::max(cmax_y, poly[k].y);
                    cmin_z = std::min(cmin_z, poly[k].z);
                    cmax_z = std::max(cmax_z, poly[k].z);
                }
                if (cmax_y - cmin_y < 0.04f) continue;

                const int ix0 = clamp_val(static_cast<int>(std::floor((cmin_x - wall_bounds.min_pt.x) * inv_dx)), 0, nx - 1);
                const int ix1 = clamp_val(static_cast<int>(std::floor((cmax_x - wall_bounds.min_pt.x) * inv_dx)), 0, nx - 1);
                const int iz0 = clamp_val(static_cast<int>(std::floor((cmin_z - wall_bounds.min_pt.z) * inv_dz)), 0, nz - 1);
                const int iz1 = clamp_val(static_cast<int>(std::floor((cmax_z - wall_bounds.min_pt.z) * inv_dz)), 0, nz - 1);
                const size_t y_base = static_cast<size_t>(iy) * slice_stride;

                for (int iz = iz0; iz <= iz1; ++iz) {
                    const float cz0 = wall_bounds.min_pt.z + static_cast<float>(iz) * dz;
                    const float cz1 = cz0 + dz;
                    const size_t z_off = y_base + static_cast<size_t>(iz) * static_cast<size_t>(nx);
                    for (int ix = ix0; ix <= ix1; ++ix) {
                        const float cx0 = wall_bounds.min_pt.x + static_cast<float>(ix) * dx;
                        const float cx1 = cx0 + dx;

                        bool overlaps = false;
                        for (int k = 1; k + 1 < poly_n; ++k) {
                            if (tri_overlaps_rect_xz(
                                    poly[0].x, poly[0].z,
                                    poly[k].x, poly[k].z,
                                    poly[k + 1].x, poly[k + 1].z,
                                    cx0, cz0, cx1, cz1)) {
                                overlaps = true;
                                break;
                            }
                        }
                        if (!overlaps) continue;

                        const float cl_min_x = std::max(cmin_x, cx0);
                        const float cl_max_x = std::min(cmax_x, cx1);
                        const float cl_min_z = std::max(cmin_z, cz0);
                        const float cl_max_z = std::min(cmax_z, cz1);

                        VoxelCell& cell = grid[z_off + static_cast<size_t>(ix)];
                        cell.occupied = true;
                        cell.min_x = std::min(cell.min_x, cl_min_x);
                        cell.max_x = std::max(cell.max_x, cl_max_x);
                        cell.min_y = std::min(cell.min_y, cmin_y);
                        cell.max_y = std::max(cell.max_y, cmax_y);
                        cell.min_z = std::min(cell.min_z, cl_min_z);
                        cell.max_z = std::max(cell.max_z, cl_max_z);
                    }
                }
            }
        }
    }

    // Pass 2.5: Sealed Solid Prism Interior Fill per Y-band
    // Thick hollow box walls/pillars (e.g. 2.0m concrete walls & bridge piers) have empty cells
    // completely enclosed by 4 occupied skin walls. Flood-fill from the grid boundary marks all
    // open air, courtyards, archways, doorways, and enterable building interiors as exterior;
    // only hermetically sealed narrow interior cavities (min_dim <= 2.8m) are filled solid!
    {
        std::vector<uint8_t> state(slice_stride, uint8_t{0}); // 0=unvisited, 1=exterior, 2=visited_sealed
        std::vector<uint32_t> bfs_q;
        std::vector<uint32_t> comp;
        bfs_q.reserve(slice_stride);
        comp.reserve(64);

        for (int iy = 0; iy < ny_bands; ++iy) {
            const size_t base = static_cast<size_t>(iy) * slice_stride;
            std::fill(state.begin(), state.end(), uint8_t{0});
            bfs_q.clear();

            // Seed exterior flood-fill from all unoccupied boundary cells
            for (int ix = 0; ix < nx; ++ix) {
                const uint32_t c_top = static_cast<uint32_t>(ix);
                if (!grid[base + c_top].occupied && state[c_top] == 0u) {
                    state[c_top] = 1u;
                    bfs_q.push_back(c_top);
                }
                const uint32_t c_bot = static_cast<uint32_t>((nz - 1) * nx + ix);
                if (!grid[base + c_bot].occupied && state[c_bot] == 0u) {
                    state[c_bot] = 1u;
                    bfs_q.push_back(c_bot);
                }
            }
            for (int iz = 1; iz < nz - 1; ++iz) {
                const uint32_t c_l = static_cast<uint32_t>(iz * nx);
                if (!grid[base + c_l].occupied && state[c_l] == 0u) {
                    state[c_l] = 1u;
                    bfs_q.push_back(c_l);
                }
                const uint32_t c_r = static_cast<uint32_t>(iz * nx + (nx - 1));
                if (!grid[base + c_r].occupied && state[c_r] == 0u) {
                    state[c_r] = 1u;
                    bfs_q.push_back(c_r);
                }
            }

            size_t head = 0;
            while (head < bfs_q.size()) {
                const uint32_t cur = bfs_q[head++];
                const int cx_i = static_cast<int>(cur % static_cast<uint32_t>(nx));
                const int cz_i = static_cast<int>(cur / static_cast<uint32_t>(nx));
                const int dxs[4] = { -1, 1, 0, 0 };
                const int dzs[4] = { 0, 0, -1, 1 };
                for (int d = 0; d < 4; ++d) {
                    const int nx_i = cx_i + dxs[d];
                    const int nz_i = cz_i + dzs[d];
                    if (nx_i < 0 || nx_i >= nx || nz_i < 0 || nz_i >= nz) continue;
                    const uint32_t nc = static_cast<uint32_t>(nz_i * nx + nx_i);
                    if (state[nc] == 0u && !grid[base + nc].occupied) {
                        state[nc] = 1u;
                        bfs_q.push_back(nc);
                    }
                }
            }

            // Collect hermetically sealed unoccupied components and fill narrow solid wall/pillar cores
            for (int iz = 1; iz < nz - 1; ++iz) {
                for (int ix = 1; ix < nx - 1; ++ix) {
                    const uint32_t start = static_cast<uint32_t>(iz * nx + ix);
                    if (state[start] != 0u || grid[base + start].occupied) continue;

                    comp.clear();
                    state[start] = 2u;
                    comp.push_back(start);

                    int min_cx = ix, max_cx = ix;
                    int min_cz = iz, max_cz = iz;
                    float y_lo_sum = 0.0f;
                    float y_hi_sum = 0.0f;
                    uint32_t wall_nb_cnt = 0u;

                    size_t chead = 0;
                    while (chead < comp.size()) {
                        const uint32_t cur = comp[chead++];
                        const int cx_i = static_cast<int>(cur % static_cast<uint32_t>(nx));
                        const int cz_i = static_cast<int>(cur / static_cast<uint32_t>(nx));
                        min_cx = std::min(min_cx, cx_i);
                        max_cx = std::max(max_cx, cx_i);
                        min_cz = std::min(min_cz, cz_i);
                        max_cz = std::max(max_cz, cz_i);

                        const int dxs[4] = { -1, 1, 0, 0 };
                        const int dzs[4] = { 0, 0, -1, 1 };
                        for (int d = 0; d < 4; ++d) {
                            const int nx_i = cx_i + dxs[d];
                            const int nz_i = cz_i + dzs[d];
                            if (nx_i < 0 || nx_i >= nx || nz_i < 0 || nz_i >= nz) continue;
                            const uint32_t nc = static_cast<uint32_t>(nz_i * nx + nx_i);
                            if (grid[base + nc].occupied) {
                                y_lo_sum += grid[base + nc].min_y;
                                y_hi_sum += grid[base + nc].max_y;
                                ++wall_nb_cnt;
                            } else if (state[nc] == 0u) {
                                state[nc] = 2u;
                                comp.push_back(nc);
                            }
                        }
                    }

                    if (wall_nb_cnt == 0u) continue;
                    const float comp_w = static_cast<float>(max_cx - min_cx + 1) * dx;
                    const float comp_d = static_cast<float>(max_cz - min_cz + 1) * dz;
                    if (std::min(comp_w, comp_d) > 2.8f) continue; // Keep large sealed rooms/ceilings hollow

                    const float fill_y0 = y_lo_sum / static_cast<float>(wall_nb_cnt);
                    const float fill_y1 = y_hi_sum / static_cast<float>(wall_nb_cnt);
                    if (fill_y1 - fill_y0 < 0.12f) continue;

                    for (uint32_t c_idx : comp) {
                        const int cx_i = static_cast<int>(c_idx % static_cast<uint32_t>(nx));
                        const int cz_i = static_cast<int>(c_idx / static_cast<uint32_t>(nx));
                        const float cx0 = wall_bounds.min_pt.x + static_cast<float>(cx_i) * dx;
                        const float cx1 = cx0 + dx;
                        const float cz0 = wall_bounds.min_pt.z + static_cast<float>(cz_i) * dz;
                        const float cz1 = cz0 + dz;

                        VoxelCell& vc = grid[base + c_idx];
                        vc.occupied = true;
                        vc.min_x = cx0;
                        vc.max_x = cx1;
                        vc.min_y = fill_y0;
                        vc.max_y = fill_y1;
                        vc.min_z = cz0;
                        vc.max_z = cz1;
                    }

                    // Stitch inner face of enclosing skin cells to filled core (never expands outer wall face!)
                    for (uint32_t c_idx : comp) {
                        const int cx_i = static_cast<int>(c_idx % static_cast<uint32_t>(nx));
                        const int cz_i = static_cast<int>(c_idx / static_cast<uint32_t>(nx));
                        const float cx0 = wall_bounds.min_pt.x + static_cast<float>(cx_i) * dx;
                        const float cx1 = cx0 + dx;
                        const float cz0 = wall_bounds.min_pt.z + static_cast<float>(cz_i) * dz;
                        const float cz1 = cz0 + dz;

                        if (cx_i > 0) {
                            const uint32_t nb = static_cast<uint32_t>(cz_i * nx + (cx_i - 1));
                            if (state[nb] == 0u && grid[base + nb].occupied) {
                                grid[base + nb].max_x = std::max(grid[base + nb].max_x, cx0);
                            }
                        }
                        if (cx_i + 1 < nx) {
                            const uint32_t nb = static_cast<uint32_t>(cz_i * nx + (cx_i + 1));
                            if (state[nb] == 0u && grid[base + nb].occupied) {
                                grid[base + nb].min_x = std::min(grid[base + nb].min_x, cx1);
                            }
                        }
                        if (cz_i > 0) {
                            const uint32_t nb = static_cast<uint32_t>((cz_i - 1) * nx + cx_i);
                            if (state[nb] == 0u && grid[base + nb].occupied) {
                                grid[base + nb].max_z = std::max(grid[base + nb].max_z, cz0);
                            }
                        }
                        if (cz_i + 1 < nz) {
                            const uint32_t nb = static_cast<uint32_t>((cz_i + 1) * nx + cx_i);
                            if (state[nb] == 0u && grid[base + nb].occupied) {
                                grid[base + nb].min_z = std::min(grid[base + nb].min_z, cz1);
                            }
                        }
                    }
                }
            }
        }
    }

    // Pass 3: Non-Bridging Greedy 2D rectangle merging per Y-band
    // Only merges adjacent cells when their tight triangle bounds actually touch (<= 0.08m gap)
    // and Y-ranges match within 0.30m — NEVER bridges across doorway or window gaps!
    std::vector<LocalSubBox> raw_boxes;
    raw_boxes.reserve(64);
    std::vector<uint8_t> visited(slice_stride, uint8_t{0});

    for (int iy = 0; iy < ny_bands; ++iy) {
        std::fill(visited.begin(), visited.end(), uint8_t{0});
        const size_t base = static_cast<size_t>(iy) * slice_stride;

        for (int iz = 0; iz < nz; ++iz) {
            for (int ix = 0; ix < nx; ++ix) {
                const size_t c0 = static_cast<size_t>(iz) * static_cast<size_t>(nx) + static_cast<size_t>(ix);
                if (visited[c0] || !grid[base + c0].occupied) continue;

                const VoxelCell& seed = grid[base + c0];
                auto y_compat = [&](const VoxelCell& other) -> bool {
                    return other.occupied &&
                           std::abs(other.min_y - seed.min_y) <= 0.30f &&
                           std::abs(other.max_y - seed.max_y) <= 0.30f;
                };

                // Expand X run (strictly non-bridging!)
                int x_end = ix;
                while (x_end + 1 < nx) {
                    const size_t cp = static_cast<size_t>(iz) * static_cast<size_t>(nx) + static_cast<size_t>(x_end);
                    const size_t cn = cp + 1u;
                    const VoxelCell& prev = grid[base + cp];
                    const VoxelCell& next = grid[base + cn];
                    if (visited[cn] || !y_compat(next)) break;
                    if (next.min_x > prev.max_x + 0.08f) break;
                    if (next.min_z > prev.max_z + 0.08f || prev.min_z > next.max_z + 0.08f) break;
                    ++x_end;
                }

                // Expand Z run for full X span (strictly non-bridging!)
                int z_end = iz;
                while (z_end + 1 < nz) {
                    bool row_ok = true;
                    for (int rx = ix; rx <= x_end; ++rx) {
                        const size_t cp = static_cast<size_t>(z_end) * static_cast<size_t>(nx) + static_cast<size_t>(rx);
                        const size_t cn = static_cast<size_t>(z_end + 1) * static_cast<size_t>(nx) + static_cast<size_t>(rx);
                        const VoxelCell& prev = grid[base + cp];
                        const VoxelCell& next = grid[base + cn];
                        if (visited[cn] || !y_compat(next) ||
                            next.min_z > prev.max_z + 0.08f ||
                            next.min_x > prev.max_x + 0.08f ||
                            prev.min_x > next.max_x + 0.08f) {
                            row_ok = false;
                            break;
                        }
                    }
                    if (!row_ok) break;
                    ++z_end;
                }

                LocalSubBox box;
                box.min_p = {1e30f, 1e30f, 1e30f};
                box.max_p = {-1e30f, -1e30f, -1e30f};
                for (int rz = iz; rz <= z_end; ++rz) {
                    for (int rx = ix; rx <= x_end; ++rx) {
                        const size_t cn = static_cast<size_t>(rz) * static_cast<size_t>(nx) + static_cast<size_t>(rx);
                        visited[cn] = 1u;
                        const VoxelCell& vc = grid[base + cn];
                        box.min_p.x = std::min(box.min_p.x, vc.min_x);
                        box.max_p.x = std::max(box.max_p.x, vc.max_x);
                        box.min_p.y = std::min(box.min_p.y, vc.min_y);
                        box.max_p.y = std::max(box.max_p.y, vc.max_y);
                        box.min_p.z = std::min(box.min_p.z, vc.min_z);
                        box.max_p.z = std::max(box.max_p.z, vc.max_z);
                    }
                }
                const float min_slice_h = (thin_z_wall || thin_x_wall) ? 0.08f : 0.12f;
                if ((box.max_p.y - box.min_p.y) >= min_slice_h &&
                    std::max(box.max_p.x - box.min_p.x, box.max_p.z - box.min_p.z) >= 0.18f) {
                    raw_boxes.push_back(box);
                }
            }
        }
    }

    // Pass 3.5: For thin vertical wall panels, absorb sub-0.45m horizontal sill/lintel slivers
    // (split across Y-band boundaries between flanking piers) into their vertically adjacent
    // full-width sill/lintel box whenever the flanking spans are already covered by solid piers.
    if (thin_z_wall || thin_x_wall) {
        auto box_valid = [](const LocalSubBox& b) -> bool {
            return b.min_p.x <= b.max_p.x;
        };
        auto thin_match = [&](const LocalSubBox& a, const LocalSubBox& b) -> bool {
            if (thin_z_wall) {
                return std::abs(a.min_p.z - b.min_p.z) <= 0.10f &&
                       std::abs(a.max_p.z - b.max_p.z) <= 0.10f;
            }
            return std::abs(a.min_p.x - b.min_p.x) <= 0.10f &&
                   std::abs(a.max_p.x - b.max_p.x) <= 0.10f;
        };
        auto wide_min = [&](const LocalSubBox& b) -> float {
            return thin_z_wall ? b.min_p.x : b.min_p.z;
        };
        auto wide_max = [&](const LocalSubBox& b) -> float {
            return thin_z_wall ? b.max_p.x : b.max_p.z;
        };
        auto span_covered = [&](float w0, float w1, float y0, float y1, size_t skip_a, size_t skip_b, const LocalSubBox& ref) -> bool {
            if (w1 - w0 <= 0.05f) return true;
            float cur_w = w0;
            bool progressed = true;
            while (cur_w < w1 - 0.05f && progressed) {
                progressed = false;
                for (size_t fi = 0; fi < raw_boxes.size(); ++fi) {
                    if (fi == skip_a || fi == skip_b) continue;
                    const LocalSubBox& fb = raw_boxes[fi];
                    if (!box_valid(fb) || !thin_match(fb, ref)) continue;
                    if (fb.min_p.y > y0 + 0.05f || fb.max_p.y < y1 - 0.05f) continue;
                    const float fw0 = wide_min(fb);
                    const float fw1 = wide_max(fb);
                    if (fw0 <= cur_w + 0.05f && fw1 > cur_w + 0.02f) {
                        cur_w = fw1;
                        progressed = true;
                    }
                }
            }
            return cur_w >= w1 - 0.05f;
        };

        for (size_t i = 0; i < raw_boxes.size(); ++i) {
            const LocalSubBox& sl = raw_boxes[i];
            if (!box_valid(sl)) continue;
            const float sl_h = sl.max_p.y - sl.min_p.y;
            if (sl_h >= 0.45f) continue;
            const float sl_w0 = wide_min(sl);
            const float sl_w1 = wide_max(sl);
            for (size_t k = 0; k < raw_boxes.size(); ++k) {
                if (k == i) continue;
                LocalSubBox& host = raw_boxes[k];
                if (!box_valid(host)) continue;
                if ((host.max_p.y - host.min_p.y) < 0.45f) continue;
                if (!thin_match(host, sl)) continue;
                if (sl.min_p.y > host.max_p.y + 0.08f || sl.max_p.y < host.min_p.y - 0.08f) continue;
                const float hw0 = wide_min(host);
                const float hw1 = wide_max(host);
                if (sl_w0 < hw0 - 0.05f || sl_w1 > hw1 + 0.05f) continue;
                if (!span_covered(hw0, sl_w0, sl.min_p.y, sl.max_p.y, i, k, host)) continue;
                if (!span_covered(sl_w1, hw1, sl.min_p.y, sl.max_p.y, i, k, host)) continue;

                host.min_p.y = std::min(host.min_p.y, sl.min_p.y);
                host.max_p.y = std::max(host.max_p.y, sl.max_p.y);
                raw_boxes[i].min_p.x = 1.0f;
                raw_boxes[i].max_p.x = -1.0f;
                break;
            }
        }
    }

    // Pass 4: Coalesce vertically stacked wall slices with identical XZ footprints (within 0.10m)
    // Preserves every doorway/window opening while restoring full wall height for cover & OBB speed!
    for (size_t i = 0; i < raw_boxes.size(); ++i) {
        LocalSubBox cur = raw_boxes[i];
        if (cur.min_p.x > cur.max_p.x) continue; // already absorbed

        bool merged_any = true;
        while (merged_any) {
            merged_any = false;
            for (size_t j = i + 1u; j < raw_boxes.size(); ++j) {
                const LocalSubBox& oth = raw_boxes[j];
                if (oth.min_p.x > oth.max_p.x) continue;
                if (std::abs(oth.min_p.x - cur.min_p.x) <= 0.10f &&
                    std::abs(oth.max_p.x - cur.max_p.x) <= 0.10f &&
                    std::abs(oth.min_p.z - cur.min_p.z) <= 0.10f &&
                    std::abs(oth.max_p.z - cur.max_p.z) <= 0.10f &&
                    oth.min_p.y <= cur.max_p.y + 0.08f &&
                    oth.max_p.y >= cur.min_p.y - 0.08f) {
                    cur.min_p.x = std::min(cur.min_p.x, oth.min_p.x);
                    cur.max_p.x = std::max(cur.max_p.x, oth.max_p.x);
                    cur.min_p.y = std::min(cur.min_p.y, oth.min_p.y);
                    cur.max_p.y = std::max(cur.max_p.y, oth.max_p.y);
                    cur.min_p.z = std::min(cur.min_p.z, oth.min_p.z);
                    cur.max_p.z = std::max(cur.max_p.z, oth.max_p.z);
                    raw_boxes[j].min_p.x = 1.0f;
                    raw_boxes[j].max_p.x = -1.0f;
                    merged_any = true;
                }
            }
        }

        const float bw = cur.max_p.x - cur.min_p.x;
        const float bh = cur.max_p.y - cur.min_p.y;
        const float bd = cur.max_p.z - cur.min_p.z;
        const float min_h = std::min(bw, bd);
        const float max_h = std::max(bw, bd);

        if (bh < 0.45f || max_h < 0.25f) continue;
        // Skip thin interior door-leaf / frame slivers (< 0.14m thick & narrow) while keeping all real walls solid
        if (min_h < 0.14f && max_h < 1.15f && bh < 2.35f) continue;

        // Shrink merged wall sub-boxes inward by up to 0.04m on thick faces (> 0.30m) for effortless doorway entry
        if (bw > 0.30f) {
            const float inset = std::min(0.04f, (bw - 0.26f) * 0.5f);
            cur.min_p.x += inset;
            cur.max_p.x -= inset;
        }
        if (bd > 0.30f) {
            const float inset = std::min(0.04f, (bd - 0.26f) * 0.5f);
            cur.min_p.z += inset;
            cur.max_p.z -= inset;
        }
        out_boxes.push_back(cur);
    }
}

} // namespace

void StaticCollider::Clear() {
    obbs_.clear();
    dynamic_mcom_obbs_.clear();
    cell_offsets_.clear();
    cell_obbs_.clear();
    walkable_tris_.clear();
    walk_cell_offsets_.clear();
    walk_cell_tris_.clear();
    carrier_wall_tris_.clear();
    carrier_wall_cell_offsets_.clear();
    carrier_wall_cell_tris_.clear();
    ceiling_tris_.clear();
    ceiling_cell_offsets_.clear();
    ceiling_cell_tris_.clear();
    stair_placement_flags_.clear();
    deck_infos_.clear();
    hidden_.clear();
    cover_nodes_.clear();
    cover_cell_offsets_.clear();
    cover_cell_nodes_.clear();
    crater_voids_.clear();
    crater_void_cursor_ = 0;
    terrain_ = nullptr;
    tc_map_ = false;
    mode_only_.clear();
    mode_ = kModeBitConquest;
    soldier_walls_ = false;
    movers_.clear();
    town_.clear();
    town_w_ = town_h_ = 0u;
}

void StaticCollider::DisablePlacement(uint32_t placement_idx) { SetHidden(placement_idx, kAllPiecesHidden); }

void StaticCollider::EnablePlacement(uint32_t placement_idx) { SetHidden(placement_idx, 0ull); }

void StaticCollider::SetHidden(uint32_t placement_idx, uint64_t pieces) {
    if (placement_idx < hidden_.size()) hidden_[placement_idx] = pieces;
}

void StaticCollider::SetGameMode(uint8_t mode_bit) {
    mode_ = mode_bit;
    for (const ModeOnly& m : mode_only_) hidden_[m.index] = (m.modes & mode_bit) ? m.start : kAllPiecesHidden;
}

void StaticCollider::SetDynamicMcomBoxes(const std::vector<StaticOBB>& boxes) {
    dynamic_mcom_obbs_ = boxes;
    for (StaticOBB& obb : dynamic_mcom_obbs_) {
        const Vec3& ax = obb.axis_x;
        const Vec3& ay = obb.axis_y;
        const Vec3& az = obb.axis_z;
        const Vec3& he = obb.half_extents;
        const Vec3 abs_ext = {
            std::abs(ax.x) * he.x + std::abs(ay.x) * he.y + std::abs(az.x) * he.z,
            std::abs(ax.y) * he.x + std::abs(ay.y) * he.y + std::abs(az.y) * he.z,
            std::abs(ax.z) * he.x + std::abs(ay.z) * he.y + std::abs(az.z) * he.z
        };
        obb.aabb_min = obb.center - abs_ext;
        obb.aabb_max = obb.center + abs_ext;
        obb.placement_idx = UINT32_MAX;
    }
}

void StaticCollider::ClearDynamicMcomBoxes() {
    dynamic_mcom_obbs_.clear();
}

bool StaticCollider::IsPlacementDisabled(uint32_t placement_idx) const {
    return placement_idx < hidden_.size() && hidden_[placement_idx] == kAllPiecesHidden;
}

void StaticCollider::RegisterCrater(float cx, float cz, float radius, float pre_ground_y) {
    if (radius <= 0.1f || !std::isfinite(cx) || !std::isfinite(cz) || !std::isfinite(pre_ground_y)) {
        return;
    }
    CraterVoid cv;
    cv.cx = cx;
    cv.cz = cz;
    cv.radius_sq = radius * radius;
    cv.floor_y = pre_ground_y;
    if (crater_voids_.size() < kMaxCraterVoids) {
        crater_voids_.push_back(cv);
    } else {
        crater_voids_[crater_void_cursor_ % kMaxCraterVoids] = cv;
    }
    ++crater_void_cursor_;
}

bool StaticCollider::IsPointInCraterVoid(float wx, float wz, float y) const {
    return !crater_voids_.empty() && is_in_crater_void_fast(wx, wz, y);
}

void StaticCollider::SetTerrain(const TerrainData* terrain) {
    terrain_ = (terrain && terrain->valid()) ? terrain : nullptr;
}

void StaticCollider::add_tc_shape(const Mat4& tm, const DestructType& kind, uint32_t pi, std::vector<StaticOBB>& cover_boxes) {
    const bool turned = dot(cross(tm.right_axis(), tm.up_axis()), tm.forward_axis()) < 0.0f;

    const auto add = [&](const Vec3& a, const Vec3& b, const Vec3& c, uint32_t piece, bool soldiers_only, bool walls) {
        Vec3 n = cross(b - a, c - a);
        const float area2 = length(n);
        if (area2 < 2e-4f) return;
        n = n * (1.0f / area2);
        const auto fill = [&](auto t) {
            t.v0 = a;
            t.v1 = b;
            t.v2 = c;
            t.min_x = std::min({ a.x, b.x, c.x });
            t.max_x = std::max({ a.x, b.x, c.x });
            t.min_y = std::min({ a.y, b.y, c.y });
            t.max_y = std::max({ a.y, b.y, c.y });
            t.min_z = std::min({ a.z, b.z, c.z });
            t.max_z = std::max({ a.z, b.z, c.z });
            t.placement_idx = pi;
            t.piece = piece;
            t.soldiers_only = soldiers_only ? 1u : 0u;
            return t;
        };
        const bool flat = std::abs((b.x - a.x) * (c.z - a.z) - (b.z - a.z) * (c.x - a.x)) > 1e-4f; // seen from above
        if (n.y >= 0.48f) {
            if (flat) walkable_tris_.push_back(fill(WalkableTri{}));
        } else if (n.y > -0.55f) {
            if (!walls) return;
            CarrierWallTri t = fill(CarrierWallTri{});
            t.normal = n;
            carrier_wall_tris_.push_back(t);
        } else if (flat && !soldiers_only) {
            CeilingTri t = fill(CeilingTri{});
            t.normal = n;
            ceiling_tris_.push_back(t);
        }
    };

    for (const SolidBox& s : kind.solid_boxes) {
        // Its axes in the world, the most upright one as y
        Vec3 axis[3] = { tm.transform_dir(s.axis_x), tm.transform_dir(s.axis_y), tm.transform_dir(s.axis_z) };
        float half[3] = { s.half.x, s.half.y, s.half.z };
        for (int i = 0; i < 3; ++i) {
            const float len = std::max(length(axis[i]), 1e-5f);
            axis[i] = axis[i] * (1.0f / len);
            half[i] *= len;
        }
        int up = 0;
        for (int i = 1; i < 3; ++i) if (std::abs(axis[i].y) > std::abs(axis[up].y)) up = i;
        const int s1 = (up + 1) % 3, s2 = (up + 2) % 3;
        StaticOBB box;
        box.center = tm.transform_point(s.center);
        box.axis_y = axis[up].y < 0.0f ? -axis[up] : axis[up];
        box.axis_x = axis[s1];
        box.axis_z = axis[s2];
        box.half_extents = { half[s1], half[up], half[s2] };
        box.placement_idx = pi;
        box.piece = s.piece;
        box.soldiers_only = s.soldiers_only;
        const Vec3 ex = box.axis_x * box.half_extents.x, ey = box.axis_y * box.half_extents.y, ez = box.axis_z * box.half_extents.z;
        const Vec3 reach = { std::abs(ex.x) + std::abs(ey.x) + std::abs(ez.x), std::abs(ex.y) + std::abs(ey.y) + std::abs(ez.y), std::abs(ex.z) + std::abs(ey.z) + std::abs(ez.z) };
        box.aabb_min = box.center - reach;
        box.aabb_max = box.center + reach;
        const bool upright = box.axis_y.y > 0.94f;
        if (upright) obbs_.push_back(box);
        const Vec3 edge[3] = { ex, ey, ez };
        for (int f = 0; f < 6; ++f) {
            const Vec3 out = f < 3 ? edge[f] : -edge[f - 3];
            const Vec3 u = edge[(f + 1) % 3], v = edge[(f + 2) % 3];
            Vec3 q[4] = { box.center + out - u - v, box.center + out + u - v, box.center + out + u + v, box.center + out - u + v };
            if (dot(cross(q[1] - q[0], q[2] - q[0]), out) < 0.0f) std::swap(q[1], q[3]);
            add(q[0], q[1], q[2], s.piece, s.soldiers_only, !upright);
            add(q[0], q[2], q[3], s.piece, s.soldiers_only, !upright);
        }
    }

    AABB whole;
    for (const SolidTri& t : kind.solid_tris) {
        const Vec3 a = tm.transform_point(t.v[0]), b = tm.transform_point(t.v[1]), c = tm.transform_point(t.v[2]);
        if (turned) add(a, c, b, t.piece, t.soldiers_only, true);
        else add(a, b, c, t.piece, t.soldiers_only, true);
        if (!t.soldiers_only) for (const Vec3& v : t.v) whole.expand(v);
    }
    // Hulls and meshes give cover like the box around them, as long as it is a thing of modest size
    if (whole.valid()) {
        const Vec3 half = whole.extents();
        const Vec3 ax = tm.right_axis(), ay = tm.up_axis(), az = tm.forward_axis();
        const float sx = length(ax), sy = length(ay), sz = length(az);
        if (std::max(half.x, half.z) < 3.5f && half.y > 0.4f && half.y < 2.0f && sx > 1e-4f && sy > 1e-4f && sz > 1e-4f && ay.y > 0.9f * sy) {
            StaticOBB box;
            box.center = tm.transform_point(whole.center());
            box.axis_x = ax * (1.0f / sx);
            box.axis_y = ay * (1.0f / sy);
            box.axis_z = az * (1.0f / sz);
            box.half_extents = { half.x * sx, half.y * sy, half.z * sz };
            const Vec3 ex = box.axis_x * box.half_extents.x, ey = box.axis_y * box.half_extents.y, ez = box.axis_z * box.half_extents.z;
            const Vec3 reach = { std::abs(ex.x) + std::abs(ey.x) + std::abs(ez.x), std::abs(ex.y) + std::abs(ey.y) + std::abs(ez.y), std::abs(ex.z) + std::abs(ey.z) + std::abs(ez.z) };
            box.aabb_min = box.center - reach;
            box.aabb_max = box.center + reach;
            box.placement_idx = pi;
            cover_boxes.push_back(box);
        }
    }
}

namespace {

StaticOBB moved(StaticOBB b, const Mat4& by) {
    b.center = by.transform_point(b.center);
    b.axis_x = by.transform_dir(b.axis_x);
    b.axis_y = by.transform_dir(b.axis_y);
    b.axis_z = by.transform_dir(b.axis_z);
    const Vec3 ex = b.axis_x * b.half_extents.x, ey = b.axis_y * b.half_extents.y, ez = b.axis_z * b.half_extents.z;
    const Vec3 reach = { std::abs(ex.x) + std::abs(ey.x) + std::abs(ez.x), std::abs(ex.y) + std::abs(ey.y) + std::abs(ez.y), std::abs(ex.z) + std::abs(ey.z) + std::abs(ez.z) };
    b.aabb_min = b.center - reach;
    b.aabb_max = b.center + reach;
    return b;
}

template <typename Tri>
Tri moved(Tri t, const Mat4& by) {
    t.v0 = by.transform_point(t.v0);
    t.v1 = by.transform_point(t.v1);
    t.v2 = by.transform_point(t.v2);
    if constexpr (requires { t.normal; }) t.normal = by.transform_dir(t.normal);
    t.min_x = std::min({ t.v0.x, t.v1.x, t.v2.x });
    t.max_x = std::max({ t.v0.x, t.v1.x, t.v2.x });
    t.min_y = std::min({ t.v0.y, t.v1.y, t.v2.y });
    t.max_y = std::max({ t.v0.y, t.v1.y, t.v2.y });
    t.min_z = std::min({ t.v0.z, t.v1.z, t.v2.z });
    t.max_z = std::max({ t.v0.z, t.v1.z, t.v2.z });
    return t;
}

} // namespace

// Objects that move are kept as they stand at first, and the cells of the grid are told of them wherever they may get to
void StaticCollider::prepare_movers(const LoadedLevel& level) {
    movers_.clear();
    struct Reach { uint32_t item; float x0, x1, z0, z1; };
    std::vector<Reach> reach[4]; // boxes, floors, walls, ceilings
    std::vector<uint8_t> moves(level.static_placements.size(), 0u);
    for (const LevelSequence& s : level.sequences) {
        for (const LevelMove& move : s.moves) if (!s.scenery && move.placement < moves.size()) moves[move.placement] = 1u;
    }
    std::unordered_map<uint32_t, std::vector<uint32_t>> parts[4]; // of each of them, in their order
    const auto sort_out = [&](const auto& all, auto& own) {
        for (uint32_t i = 0u; i < all.size(); ++i) {
            const uint32_t of = static_cast<uint32_t>(all[i].placement_idx);
            if (of < moves.size() && moves[of] != 0u) own[of].push_back(i);
        }
    };
    sort_out(obbs_, parts[0]);
    sort_out(walkable_tris_, parts[1]);
    sort_out(carrier_wall_tris_, parts[2]);
    sort_out(ceiling_tris_, parts[3]);
    for (const LevelSequence& s : level.sequences) {
        if (s.scenery) continue;
        for (const LevelMove& move : s.moves) {
            if (is_mover(move.placement)) continue;
            Mover m;
            m.placement = move.placement;
            std::vector<Mat4> places;
            s.EachMoment([&](float t) { places.push_back(move.At(t)); });
            const auto take = [&](const auto& all, auto& own, std::vector<Reach>& wide) {
                for (const uint32_t i : parts[&wide - reach][static_cast<uint32_t>(m.placement)]) {
                    own.push_back({ i, all[i] });
                    Reach r{ i, 1e9f, -1e9f, 1e9f, -1e9f };
                    for (const Mat4& by : places) {
                        const auto at = moved(all[i], by);
                        if constexpr (requires { at.aabb_min; }) {
                            r = { i, std::min(r.x0, at.aabb_min.x), std::max(r.x1, at.aabb_max.x), std::min(r.z0, at.aabb_min.z), std::max(r.z1, at.aabb_max.z) };
                        } else {
                            r = { i, std::min(r.x0, at.min_x), std::max(r.x1, at.max_x), std::min(r.z0, at.min_z), std::max(r.z1, at.max_z) };
                        }
                    }
                    wide.push_back(r);
                }
            };
            take(obbs_, m.boxes, reach[0]);
            take(walkable_tris_, m.floors, reach[1]);
            take(carrier_wall_tris_, m.walls, reach[2]);
            take(ceiling_tris_, m.ceilings, reach[3]);
            movers_.push_back(std::move(m));
        }
    }
    const auto widen = [&](std::vector<uint32_t>& offsets, std::vector<uint32_t>& items, const std::vector<Reach>& wide) {
        if (offsets.empty() || wide.empty()) return;
        std::vector<std::pair<uint32_t, uint32_t>> more; // cell and item
        for (const Reach& r : wide) {
            for (int cz = cell_z(r.z0 - 0.05f); cz <= cell_z(r.z1 + 0.05f); ++cz) {
                for (int cx = cell_x(r.x0 - 0.05f); cx <= cell_x(r.x1 + 0.05f); ++cx) {
                    const uint32_t c = static_cast<uint32_t>(cz * grid_dim_ + cx);
                    const auto first = items.begin() + offsets[c], last = items.begin() + offsets[c + 1u];
                    if (std::find(first, last, r.item) == last) more.push_back({ c, r.item });
                }
            }
        }
        std::sort(more.begin(), more.end());
        std::vector<uint32_t> all;
        all.reserve(items.size() + more.size());
        size_t next = 0u;
        for (uint32_t c = 0u; c < num_cells_; ++c) {
            const uint32_t first = offsets[c], last = offsets[c + 1u];
            offsets[c] = static_cast<uint32_t>(all.size());
            all.insert(all.end(), items.begin() + first, items.begin() + last);
            for (; next < more.size() && more[next].first == c; ++next) all.push_back(more[next].second);
        }
        offsets[num_cells_] = static_cast<uint32_t>(all.size());
        items = std::move(all);
    };
    widen(cell_offsets_, cell_obbs_, reach[0]);
    widen(walk_cell_offsets_, walk_cell_tris_, reach[1]);
    widen(carrier_wall_cell_offsets_, carrier_wall_cell_tris_, reach[2]);
    widen(ceiling_cell_offsets_, ceiling_cell_tris_, reach[3]);
}

const LevelHurt* StaticCollider::HurtAt(const Vec3& feet, float height) const {
    for (const Hurt& h : hurts_) {
        if (feet.x < h.lo.x || feet.x > h.hi.x || feet.z < h.lo.y || feet.z > h.hi.y || (h.what.modes & mode_) == 0u) continue;
        if (h.what.area.Holds(feet, height)) return &h.what;
    }
    return nullptr;
}

bool StaticCollider::WalksIntoHurt(const Vec3& a, const Vec3& b) const {
    const auto side = [](const Vec2& p, const Vec2& q, float x, float z) { return (q.x - p.x) * (z - p.y) - (q.y - p.y) * (x - p.x); };
    for (const Hurt& h : hurts_) {
        if (std::max(a.x, b.x) < h.lo.x || std::min(a.x, b.x) > h.hi.x || std::max(a.z, b.z) < h.lo.y || std::min(a.z, b.z) > h.hi.y ||
            (h.what.modes & mode_) == 0u || h.what.area.Holds(a, 1.2f)) continue;
        if (h.what.area.Holds(b, 1.2f)) return true;
        const Vec3 mid = (a + b) * 0.5f;
        if (mid.y >= h.what.area.y1 || mid.y + 1.2f <= h.what.area.y0) continue;
        const std::vector<Vec2>& o = h.what.area.outline;
        const Vec2 from{ a.x, a.z }, to{ b.x, b.z };
        for (size_t i = 0u, j = o.size() - 1u; i < o.size(); j = i++) {
            if (side(from, to, o[i].x, o[i].y) * side(from, to, o[j].x, o[j].y) < 0.0f && side(o[i], o[j], a.x, a.z) * side(o[i], o[j], b.x, b.z) < 0.0f) return true;
        }
    }
    return false;
}

void StaticCollider::MovePlacement(uint32_t placement_idx, const Mat4& by) {
    for (const Mover& m : movers_) {
        if (m.placement != placement_idx) continue;
        for (const auto& [i, b] : m.boxes) obbs_[i] = moved(b, by);
        for (const auto& [i, t] : m.floors) walkable_tris_[i] = moved(t, by);
        for (const auto& [i, t] : m.walls) carrier_wall_tris_[i] = moved(t, by);
        for (const auto& [i, t] : m.ceilings) ceiling_tris_[i] = moved(t, by);
    }
}

void StaticCollider::add_steep_ground(const TerrainData& ground, uint32_t pi) {
    if (!ground.valid()) return;
    const float dx = ground.world_size_x / static_cast<float>(ground.width - 1u), dz = ground.world_size_z / static_cast<float>(ground.height - 1u);
    const float x0 = -0.5f * ground.world_size_x, z0 = -0.5f * ground.world_size_z;
    for (uint32_t z = 0u; z + 1u < ground.height; ++z) {
        for (uint32_t x = 0u; x + 1u < ground.width; ++x) {
            const float* row = &ground.heights[static_cast<size_t>(z) * ground.width + x];
            const float h00 = row[0], h10 = row[1], h01 = row[ground.width], h11 = row[ground.width + 1u];
            if (ground.is_open(h00, h10, h01, h11)) continue;
            const float ax = x0 + static_cast<float>(x) * dx, az = z0 + static_cast<float>(z) * dz;
            const Vec3 v00{ax, h00, az}, v10{ax + dx, h10, az}, v01{ax, h01, az + dz}, v11{ax + dx, h11, az + dz};
            for (const auto& [a, b, c] : { std::array<Vec3, 3>{v00, v01, v10}, std::array<Vec3, 3>{v11, v10, v01} }) {
                const Vec3 n = normalize(cross(b - a, c - a), {0.0f, 1.0f, 0.0f});
                if (n.y >= kFlatEnough) continue;
                CarrierWallTri t;
                t.v0 = a;
                t.v1 = b;
                t.v2 = c;
                t.normal = n;
                t.min_x = ax;
                t.max_x = ax + dx;
                t.min_y = std::min({a.y, b.y, c.y});
                t.max_y = std::max({a.y, b.y, c.y});
                t.min_z = az;
                t.max_z = az + dz;
                t.placement_idx = pi;
                t.piece = 0u;
                t.soldiers_only = 1u; // shots meet the ground itself
                carrier_wall_tris_.push_back(t);
            }
        }
    }
}

namespace { constexpr float kTownCell = 2.0f; }

// TC has no bodies for the town around a high building, nobody is meant to get there. Whoever jumps lands on what they see.
void StaticCollider::look_at_town(const LoadedLevel& level) {
    constexpr float kDeep = 30.0f, kAround = 130.0f;    // m: below the lowest floor, and as far as somebody gets on the way down
    const float x0 = place_.middle_x - place_.close_x1 - kAround, x1 = place_.middle_x - place_.close_x0 + kAround;
    const float z0 = place_.close_z0 - place_.middle_z - kAround, z1 = place_.close_z1 - place_.middle_z + kAround;
    const float top = place_.low - kDeep;
    if (!(x1 > x0) || !(z1 > z0)) return;
    town_x_ = x0;
    town_z_ = z0;
    town_w_ = static_cast<uint32_t>((x1 - x0) / kTownCell) + 1u;
    town_h_ = static_cast<uint32_t>((z1 - z0) / kTownCell) + 1u;
    town_.assign(static_cast<size_t>(town_w_) * town_h_, -1e30f);
    for (const StaticPlacement& sp : level.static_placements) {
        if (sp.mesh_id < 0 || sp.collider_only || sp.start_hidden || static_cast<size_t>(sp.mesh_id) >= level.meshes.size()) continue;
        const LoadedMesh& m = level.meshes[static_cast<size_t>(sp.mesh_id)];
        AABB around;
        for (uint32_t k = 0u; k < 8u; ++k) {
            const AABB& b = m.bounds;
            around.expand(sp.transform.transform_point({ k & 1u ? b.max_pt.x : b.min_pt.x, k & 2u ? b.max_pt.y : b.min_pt.y, k & 4u ? b.max_pt.z : b.min_pt.z }));
        }
        if (around.min_pt.y > top || around.max_pt.x < x0 || around.min_pt.x > x1 || around.max_pt.z < z0 || around.min_pt.z > z1) continue;
        for (size_t i = 0u; i + 2u < m.indices.size(); i += 3u) {
            Vec3 v[3];
            for (size_t k = 0u; k < 3u; ++k) v[k] = sp.transform.transform_point(m.vertices[m.indices[i + k]].pos);
            if (std::max({ v[0].y, v[1].y, v[2].y }) > top) continue;
            const float turn = (v[1].x - v[0].x) * (v[2].z - v[0].z) - (v[2].x - v[0].x) * (v[1].z - v[0].z);
            if (std::fabs(turn) < 1e-3f) continue;     // upright
            const auto cell = [](float at, float from, uint32_t n) { return std::clamp((at - from) / kTownCell, 0.0f, static_cast<float>(n - 1u)); };
            const uint32_t cx0 = static_cast<uint32_t>(std::ceil(cell(std::min({ v[0].x, v[1].x, v[2].x }), x0, town_w_)));
            const uint32_t cx1 = static_cast<uint32_t>(cell(std::max({ v[0].x, v[1].x, v[2].x }), x0, town_w_));
            const uint32_t cz0 = static_cast<uint32_t>(std::ceil(cell(std::min({ v[0].z, v[1].z, v[2].z }), z0, town_h_)));
            const uint32_t cz1 = static_cast<uint32_t>(cell(std::max({ v[0].z, v[1].z, v[2].z }), z0, town_h_));
            for (uint32_t cz = cz0; cz <= cz1; ++cz) {
                for (uint32_t cx = cx0; cx <= cx1; ++cx) {
                    const float x = x0 + static_cast<float>(cx) * kTownCell, z = z0 + static_cast<float>(cz) * kTownCell;
                    const float a = ((x - v[0].x) * (v[2].z - v[0].z) - (v[2].x - v[0].x) * (z - v[0].z)) / turn;
                    const float b = ((v[1].x - v[0].x) * (z - v[0].z) - (x - v[0].x) * (v[1].z - v[0].z)) / turn;
                    if (a < 0.0f || b < 0.0f || a + b > 1.0f) continue;
                    float& y = town_[static_cast<size_t>(cz) * town_w_ + cx];
                    y = std::max(y, v[0].y + a * (v[1].y - v[0].y) + b * (v[2].y - v[0].y));
                }
            }
        }
    }
}

float StaticCollider::town_at(float wx, float wz) const {
    const float fx = clamp_val((wx - town_x_) / kTownCell, 0.0f, static_cast<float>(town_w_) - 1.01f);
    const float fz = clamp_val((wz - town_z_) / kTownCell, 0.0f, static_cast<float>(town_h_) - 1.01f);
    const uint32_t x0 = static_cast<uint32_t>(fx), z0 = static_cast<uint32_t>(fz);
    const float tx = fx - static_cast<float>(x0), tz = fz - static_cast<float>(z0);
    const float* row = &town_[static_cast<size_t>(z0) * town_w_ + x0];
    const float h[4] = { row[0], row[1], row[town_w_], row[town_w_ + 1u] };
    // A slope goes on from one point to the next, a roof ends between them
    if (*std::max_element(h, h + 4) - *std::min_element(h, h + 4) < 1.5f) return lerp(lerp(h[0], h[1], tx), lerp(h[2], h[3], tx), tz);
    return h[(tx < 0.5f ? 0 : 1) + (tz < 0.5f ? 0 : 2)];
}

void StaticCollider::Build(const LoadedLevel& level) {
    Clear();

    tc_map_ = to_lower_ascii(level.mod_name) == "tc" || to_lower_ascii(level.map_name) == "mp_subway";
    place_ = level.tc_place;

    if (level.static_placements.empty() || level.meshes.empty()) {
        return;
    }

    hidden_ = InitialPieceMasks(level);
    stair_placement_flags_.assign(level.static_placements.size(), 0u);
    if (level.destruction_lab.valid &&
        level.destruction_lab.bay1_ruin_placement < hidden_.size()) {
        hidden_[level.destruction_lab.bay1_ruin_placement] = kAllPiecesHidden;
    }
    for (const auto& rs : level.map_ruin_swaps) {
        if (rs.ruin_placement < hidden_.size()) {
            hidden_[rs.ruin_placement] = kAllPiecesHidden;
        }
    }

    // Cache triangle-accurate solid sub-boxes per unique mesh_id (fast O(unique_meshes))
    std::vector<uint8_t> mesh_cached(level.meshes.size(), 0u);
    std::vector<std::vector<LocalSubBox>> mesh_subboxes(level.meshes.size());
    std::vector<uint8_t> mesh_trunk_cached(level.meshes.size(), 0u);
    std::vector<std::vector<LocalSubBox>> mesh_trunk_subboxes(level.meshes.size());
    std::unordered_map<int32_t, std::vector<std::vector<LocalSubBox>>> piece_subboxes; // breakable meshes, by piece

    obbs_.reserve(level.static_placements.size() * 4u);
    walkable_tris_.reserve(level.static_placements.size() * 16u);
    ceiling_tris_.reserve(level.static_placements.size() * 8u);

    std::vector<StaticOBB> cover_boxes; // things to hide behind that are not made of upright boxes
    float world_min_x = level.terrain.valid() ? -level.terrain.world_size_x * 0.5f : -512.0f;
    float world_max_x = level.terrain.valid() ? level.terrain.world_size_x * 0.5f : 512.0f;
    float world_min_z = level.terrain.valid() ? -level.terrain.world_size_z * 0.5f : -512.0f;
    float world_max_z = level.terrain.valid() ? level.terrain.world_size_z * 0.5f : 512.0f;

    for (uint32_t pi = 0; pi < static_cast<uint32_t>(level.static_placements.size()); ++pi) {
        const auto& sp = level.static_placements[pi];
        if (sp.mesh_id < 0 || static_cast<size_t>(sp.mesh_id) >= level.meshes.size()) {
            continue;
        }
        const size_t mid = static_cast<size_t>(sp.mesh_id);
        const LoadedMesh& mesh = level.meshes[mid];
        if (!mesh.bounds.valid()) {
            continue;
        }

        // TC's own collision shapes. What has none there is only for the eye; of that only big backdrops still stop anybody.
        const DestructType* kind = (sp.destruct_type >= 0 && static_cast<size_t>(sp.destruct_type) < level.destruction.types.size())
            ? &level.destruction.types[static_cast<size_t>(sp.destruct_type)] : nullptr;
        if (kind && (tc_map_ || level.tc_rules) && (!kind->solid_boxes.empty() || !kind->solid_tris.empty())) {
            add_tc_shape(sp.transform, *kind, pi, cover_boxes);
            continue;
        }
        if (tc_map_) {
            const Vec3 half = mesh.bounds.extents();
            if (sp.passable && (std::min(half.x, half.z) < 0.35f || half.y < 0.3f)) continue;
        }

        // Smart name/template filtering for undergrowth/palms/bushes/fences/clutter
        const std::string tpl_lo = to_lower_ascii(sp.template_name);
        const std::string path_lo = to_lower_ascii(sp.mesh_path);
        const std::string mesh_lo = to_lower_ascii(mesh.name);
        const bool is_carrier_pl = is_carrier_name_hint(tpl_lo) ||
                                   is_carrier_name_hint(path_lo) ||
                                   is_carrier_name_hint(mesh_lo);
        const bool is_stair_pl = contains_ci(tpl_lo, "stair") ||
                                 contains_ci(path_lo, "stair") ||
                                 contains_ci(mesh_lo, "stair") ||
                                 contains_ci(tpl_lo, "catwalk") ||
                                 contains_ci(path_lo, "catwalk") ||
                                 contains_ci(tpl_lo, "escalator") ||
                                 contains_ci(path_lo, "escalator") ||
                                 contains_ci(mesh_lo, "escalator");
        if (is_stair_pl) {
            stair_placement_flags_[pi] = 1u;
        }
        const bool is_explicit_ceiling_pl =
            contains_ci(tpl_lo, "ceiling") || contains_ci(path_lo, "ceiling") || contains_ci(mesh_lo, "ceiling") ||
            contains_ci(tpl_lo, "roof")    || contains_ci(path_lo, "roof")    || contains_ci(mesh_lo, "roof");
        const bool skip_ceiling_prop =
            contains_ci(tpl_lo, "escalator") || contains_ci(path_lo, "escalator") ||
            contains_ci(tpl_lo, "debris")    || contains_ci(path_lo, "debris")    ||
            contains_ci(tpl_lo, "tilepile")  || contains_ci(path_lo, "tilepile")  ||
            contains_ci(tpl_lo, "rubble")    || contains_ci(path_lo, "rubble")    ||
            contains_ci(tpl_lo, "wire")      || contains_ci(path_lo, "wire")      ||
            contains_ci(tpl_lo, "train")     || contains_ci(path_lo, "train")     ||
            contains_ci(tpl_lo, "seat")      || contains_ci(path_lo, "seat")      ||
            contains_ci(tpl_lo, "bench")     || contains_ci(path_lo, "bench")     ||
            contains_ci(tpl_lo, "sign")      || contains_ci(path_lo, "sign")      ||
            contains_ci(tpl_lo, "booth")     || contains_ci(path_lo, "booth")     ||
            contains_ci(tpl_lo, "shop")      || contains_ci(path_lo, "shop")      ||
            contains_ci(tpl_lo, "pillar")    || contains_ci(path_lo, "pillar")    ||
            contains_ci(tpl_lo, "door")      || contains_ci(path_lo, "door")      ||
            contains_ci(tpl_lo, "fence")     || contains_ci(path_lo, "fence")     ||
            contains_ci(tpl_lo, "pipe")      || contains_ci(path_lo, "pipe")      ||
            contains_ci(tpl_lo, "airduct")   || contains_ci(path_lo, "airduct");
        // M1: Skip swung-open / dynamic door leaves on Turncoat portal maps so open doorways and train doors stay passable
        if (tc_map_) {
            const bool is_open_door_leaf =
                contains_ci(mesh_lo, "metaldoor_01_mesh") ||
                contains_ci(tpl_lo, "metaldoor_01_mesh") ||
                (contains_ci(tpl_lo, "metaldoor_01") && !contains_ci(tpl_lo, "frame") && !contains_ci(mesh_lo, "frame") && !contains_ci(path_lo, "frame")) ||
                contains_ci(mesh_lo, "metaldoor_02_standalone") ||
                contains_ci(tpl_lo, "metaldoor_02_standalone") ||
                contains_ci(path_lo, "metaldoor_02_standalone") ||
                contains_ci(mesh_lo, "subwaytrain_01_door") ||
                contains_ci(tpl_lo, "subwaytrain_01_door") ||
                contains_ci(path_lo, "subwaytrain_01_door") ||
                contains_ci(mesh_lo, "metalshutter_01_mesh") ||
                contains_ci(tpl_lo, "metalshutter_01_mesh") ||
                contains_ci(path_lo, "metalshutter_01_mesh");
            if (is_open_door_leaf) {
                continue;
            }
        }

        const DestructType* breaks = (kind && kind->breakable) ? kind : nullptr;
        const bool is_subway_or_tunnel_pl = (breaks && breaks->wall) ||
            !contains_ci(tpl_lo, "recyclebin") && !contains_ci(path_lo, "recyclebin") && (
            contains_ci(tpl_lo, "sub_") ||
            contains_ci(path_lo, "sub_") ||
            contains_ci(mesh_lo, "sub_") ||
            contains_ci(tpl_lo, "subway") ||
            contains_ci(mesh_lo, "subway") ||
            contains_ci(path_lo, "subwaytrain") ||
            contains_ci(path_lo, "subwaystation") ||
            contains_ci(path_lo, "subway_") ||
            contains_ci(tpl_lo, "tunnel") ||
            contains_ci(path_lo, "tunnel") ||
            contains_ci(tpl_lo, "tickethall") ||
            contains_ci(path_lo, "tickethall") ||
            contains_ci(tpl_lo, "ticketbooth") ||
            contains_ci(path_lo, "ticketbooth") ||
            contains_ci(tpl_lo, "servicetunnel") ||
            contains_ci(path_lo, "servicetunnel") ||
            contains_ci(tpl_lo, "parkentrance") ||
            contains_ci(path_lo, "parkentrance") ||
            contains_ci(tpl_lo, "escalator") ||
            contains_ci(path_lo, "escalator") ||
            contains_ci(tpl_lo, "railstop") ||
            contains_ci(path_lo, "railstop") ||
            contains_ci(tpl_lo, "parisstorefront") ||
            contains_ci(path_lo, "parisstorefront") ||
            contains_ci(tpl_lo, "buildingblock") ||
            contains_ci(path_lo, "buildingblock") ||
            contains_ci(mesh_lo, "buildingblock") ||
            contains_ci(tpl_lo, "plaza_") ||
            contains_ci(path_lo, "plaza_") ||
            contains_ci(mesh_lo, "plaza_") ||
            contains_ci(tpl_lo, "groundplane") ||
            contains_ci(path_lo, "groundplane") ||
            contains_ci(mesh_lo, "groundplane") ||
            contains_ci(tpl_lo, "road/") ||
            contains_ci(path_lo, "road/") ||
            contains_ci(mesh_lo, "road/") ||
            (tc_map_ && (
                contains_ci(tpl_lo, "metaldoor") || contains_ci(path_lo, "metaldoor") || contains_ci(mesh_lo, "metaldoor") ||
                contains_ci(tpl_lo, "doubledoor") || contains_ci(path_lo, "doubledoor") || contains_ci(mesh_lo, "doubledoor") ||
                contains_ci(tpl_lo, "elevatordoor") || contains_ci(path_lo, "elevatordoor") || contains_ci(mesh_lo, "elevatordoor") ||
                contains_ci(tpl_lo, "stair_01") || contains_ci(path_lo, "stair_01") || contains_ci(mesh_lo, "stair_01") ||
                contains_ci(tpl_lo, "parisstairwell") || contains_ci(path_lo, "parisstairwell") || contains_ci(mesh_lo, "parisstairwell") ||
                contains_ci(tpl_lo, "sidewalkstair") || contains_ci(path_lo, "sidewalkstair") || contains_ci(mesh_lo, "sidewalkstair") ||
                contains_ci(tpl_lo, "cws_stairs") || contains_ci(path_lo, "cws_stairs") || contains_ci(mesh_lo, "cws_stairs") ||
                contains_ci(tpl_lo, "brokenstair") || contains_ci(path_lo, "brokenstair") || contains_ci(mesh_lo, "brokenstair") ||
                contains_ci(tpl_lo, "sub_tunnel_stairs") || contains_ci(path_lo, "sub_tunnel_stairs") || contains_ci(mesh_lo, "sub_tunnel_stairs") ||
                contains_ci(tpl_lo, "bathroomstall") || contains_ci(path_lo, "bathroomstall") || contains_ci(mesh_lo, "bathroomstall") ||
                contains_ci(tpl_lo, "shopcounter") || contains_ci(path_lo, "shopcounter") || contains_ci(mesh_lo, "shopcounter") ||
                contains_ci(tpl_lo, "metalshutter") || contains_ci(path_lo, "metalshutter") || contains_ci(mesh_lo, "metalshutter") ||
                contains_ci(tpl_lo, "subwaytrain") || contains_ci(path_lo, "subwaytrain") || contains_ci(mesh_lo, "subwaytrain") ||
                contains_ci(tpl_lo, "parkentrance") || contains_ci(path_lo, "parkentrance") || contains_ci(mesh_lo, "parkentrance"))));

        const bool has_foliage_name =
            is_foliage_or_non_solid_name(tpl_lo) ||
            is_foliage_or_non_solid_name(path_lo) ||
            is_foliage_or_non_solid_name(mesh_lo);
        const bool is_metro_tree_trunk_pl =
            tc_map_ &&
            !contains_ci(tpl_lo, "twig") && !contains_ci(mesh_lo, "twig") &&
            !contains_ci(tpl_lo, "leaf") && !contains_ci(mesh_lo, "leaf") &&
            !contains_ci(tpl_lo, "leaves") && !contains_ci(mesh_lo, "leaves") &&
            !contains_ci(tpl_lo, "hedge") && !contains_ci(mesh_lo, "hedge") &&
            !contains_ci(tpl_lo, "bush") && !contains_ci(mesh_lo, "bush") &&
            !contains_ci(tpl_lo, "shrub") && !contains_ci(mesh_lo, "shrub") &&
            (contains_ci(tpl_lo, "treeparis") || contains_ci(mesh_lo, "treeparis") || contains_ci(path_lo, "treeparis") ||
             contains_ci(tpl_lo, "treelinden") || contains_ci(mesh_lo, "treelinden") || contains_ci(path_lo, "treelinden") ||
             contains_ci(tpl_lo, "treeaspen") || contains_ci(mesh_lo, "treeaspen") || contains_ci(path_lo, "treeaspen") ||
             contains_ci(tpl_lo, "treepark") || contains_ci(mesh_lo, "treepark") || contains_ci(path_lo, "treepark"));

        // Skip alpha-tested / translucent-only meshes (leaves/bushes/wire/netting),
        // EXCEPT carrier / stair / catwalk / subway structural meshes (and Metro solid tree trunks)!
        if (!is_carrier_pl && !is_stair_pl && !is_subway_or_tunnel_pl && !is_metro_tree_trunk_pl && is_all_alpha_test_mesh(mesh)) {
            continue;
        }

        if (!is_carrier_pl && !is_stair_pl && !is_subway_or_tunnel_pl && !is_metro_tree_trunk_pl && has_foliage_name) {
            continue;
        }
        // Explicitly skip foliage/undergrowth props even if placed in Turncoat map paths
        if (tc_map_ && !is_carrier_pl && !is_stair_pl && !is_metro_tree_trunk_pl &&
            (has_foliage_name || is_all_alpha_test_mesh(mesh))) {
            continue;
        }

        const Vec3 raw_x = sp.transform.right_axis();
        const Vec3 raw_y = sp.transform.up_axis();
        const Vec3 raw_z = sp.transform.forward_axis();
        const float sx = length(raw_x);
        const float sy = length(raw_y);
        const float sz = length(raw_z);
        if (sx < 1e-4f || sy < 1e-4f || sz < 1e-4f) {
            continue;
        }

        Vec3 ax = raw_x / sx;
        Vec3 ay = raw_y / sy;
        Vec3 az = raw_z / sz;

        // Orthonormalize basis while preserving handedness for mirrored placements
        const float det_sign = (dot(cross(raw_x, raw_y), raw_z) < 0.0f) ? -1.0f : 1.0f;
        Vec3 ortho_z = cross(ax, ay);
        if (length_sq(ortho_z) > 1e-6f) {
            ortho_z = normalize(ortho_z);
            if (dot(ortho_z, az) < 0.0f) ortho_z = -ortho_z;
            az = ortho_z;
            Vec3 ortho_y = cross(az, ax);
            if (length_sq(ortho_y) > 1e-6f) {
                ortho_y = normalize(ortho_y);
                if (dot(ortho_y, ay) < 0.0f) ortho_y = -ortho_y;
                ay = ortho_y;
            }
        }

        // 1. Sprint 14+28: Extract world-space walkable static surface triangles AND
        //    exact carrier interior bulkhead/wall/railing triangles!
        uint32_t placement_tri_begin = static_cast<uint32_t>(walkable_tris_.size());
        uint32_t placement_tri_end = placement_tri_begin;
        float placement_walk_max_y = -1e30f;
        const bool is_bridge_pl = is_bridge_name_hint(tpl_lo) ||
                                  is_bridge_name_hint(path_lo) ||
                                  is_bridge_name_hint(mesh_lo) ||
                                  contains_ci(tpl_lo, "ramp") ||
                                  contains_ci(path_lo, "ramp") ||
                                  contains_ci(tpl_lo, "road") ||
                                  contains_ci(path_lo, "road");
        const bool stair_walk_rules = is_carrier_pl || is_stair_pl || is_subway_or_tunnel_pl;
        const bool is_portal_map = tc_map_;

        if (!mesh.vertices.empty() && mesh.indices.size() >= 3u) {
            const uint32_t tri_begin = static_cast<uint32_t>(walkable_tris_.size());
            float placement_walk_area = 0.0f;

            auto emit_walkable_and_carrier_range = [&](size_t idx_start, size_t idx_end, bool double_sided) {
                for (size_t idx = idx_start; idx + 2u < idx_end; idx += 3u) {
                    const uint32_t i0 = mesh.indices[idx];
                    const uint32_t i1 = mesh.indices[idx + 1u];
                    const uint32_t i2 = mesh.indices[idx + 2u];
                    if (i0 >= mesh.vertices.size() || i1 >= mesh.vertices.size() || i2 >= mesh.vertices.size()) {
                        continue;
                    }

                    const Vec3 w0 = sp.transform.transform_point(mesh.vertices[i0].pos);
                    const Vec3 w1 = sp.transform.transform_point(mesh.vertices[i1].pos);
                    const Vec3 w2 = sp.transform.transform_point(mesh.vertices[i2].pos);
                    if (!is_finite_vec3(w0) || !is_finite_vec3(w1) || !is_finite_vec3(w2)) {
                        continue;
                    }

                    Vec3 cr = cross(w1 - w0, w2 - w0);
                    if (det_sign < 0.0f) {
                        cr = -cr;
                    }
                    const float area2 = length(cr);
                    if (area2 <= 0.01f) {
                        continue;
                    }
                    const uint32_t piece = DecodePieceTag(mesh.vertices[i0].tangent.w);

                    const float ny = cr.y / area2;
                    // On carriers & stairs: accept all upward floors/treads (ny > 0.40) AND steep sloped
                    // companionway stairs of either winding (|ny| in (0.40..0.72]), while rejecting flat
                    // downward-facing ceilings / underwater hull bottoms (ny < -0.72 unless double_sided)!
                    // On underground subway/tunnel/portal structures (including escalators/stairs, subway trains,
                    // buildingblock, plaza_, groundplane, road/): classify strictly upward surfaces (ny >= 0.48f)
                    // as WalkableTri and vertical walls/pillars/cars (|ny| < 0.48f) as CarrierWallTri, rejecting
                    // all downward-facing overhang/tunnel ceilings (ny < 0) even when double_sided == true!
                    const bool upward = is_subway_or_tunnel_pl && !is_carrier_pl
                        ? (ny >= 0.48f)
                        : (is_portal_map && !is_carrier_pl
                            ? (stair_walk_rules ? (ny >= 0.48f) : (ny > 0.65f))
                            : (stair_walk_rules
                                ? (ny > 0.40f || (double_sided && std::abs(ny) > 0.40f) || (std::abs(ny) > 0.40f && std::abs(ny) <= 0.72f))
                                : (double_sided ? (std::abs(ny) > 0.65f) : (ny > 0.65f))));

                    if (upward) {
                        // Sprint 28: Keep narrow stair treads on carrier/stair structures (area2 > 0.02 -> area > 0.01 m^2)
                        const float min_area2 = stair_walk_rules ? 0.02f : 0.30f;
                        if (area2 <= min_area2) {
                            continue;
                        }

                        // Ensure non-degenerate 2D XZ projection for exact barycentric height sampling
                        const float xz_det = (w1.x - w0.x) * (w2.z - w0.z) - (w1.z - w0.z) * (w2.x - w0.x);
                        if (std::abs(xz_det) < 1e-4f) {
                            continue;
                        }

                        WalkableTri wt;
                        wt.v0 = w0;
                        wt.v1 = w1;
                        wt.v2 = w2;
                        wt.min_x = std::min({w0.x, w1.x, w2.x});
                        wt.max_x = std::max({w0.x, w1.x, w2.x});
                        wt.min_z = std::min({w0.z, w1.z, w2.z});
                        wt.max_z = std::max({w0.z, w1.z, w2.z});
                        wt.min_y = std::min({w0.y, w1.y, w2.y});
                        wt.max_y = std::max({w0.y, w1.y, w2.y});
                        wt.placement_idx = pi;
                        wt.piece = piece;

                        world_min_x = std::min(world_min_x, wt.min_x);
                        world_max_x = std::max(world_max_x, wt.max_x);
                        world_min_z = std::min(world_min_z, wt.min_z);
                        world_max_z = std::max(world_max_z, wt.max_z);
                        placement_walk_max_y = std::max(placement_walk_max_y, wt.max_y);

                        walkable_tris_.push_back(wt);
                        placement_walk_area += 0.5f * std::abs(xz_det);

                        // If an explicit double-sided roof/ceiling mesh only has upward faces, emit flipped ceiling face too.
                        if (double_sided && is_subway_or_tunnel_pl && !is_carrier_pl && !is_stair_pl && is_explicit_ceiling_pl) {
                            CeilingTri ct;
                            ct.v0 = w0;
                            ct.v1 = w2;
                            ct.v2 = w1;
                            ct.min_x = wt.min_x;
                            ct.max_x = wt.max_x;
                            ct.min_y = wt.min_y;
                            ct.max_y = wt.max_y;
                            ct.min_z = wt.min_z;
                            ct.max_z = wt.max_z;
                            ct.normal = -(cr * (1.0f / area2));
                            ct.placement_idx = pi;
                            ct.piece = piece;
                            ceiling_tris_.push_back(ct);
                        }
                    } else if ((is_carrier_pl && std::abs(ny) <= 0.40f) ||
                               (is_subway_or_tunnel_pl && ny > -0.55f && ny < 0.48f)) {
                        // Sprint 28 / M2B: Exact triangle-level carrier bulkhead, subway wall/pillar/train & rail collider!
                        CarrierWallTri cwt;
                        cwt.v0 = w0;
                        cwt.v1 = w1;
                        cwt.v2 = w2;
                        cwt.normal = cr * (1.0f / area2);
                        cwt.min_x = std::min({w0.x, w1.x, w2.x});
                        cwt.max_x = std::max({w0.x, w1.x, w2.x});
                        cwt.min_z = std::min({w0.z, w1.z, w2.z});
                        cwt.max_z = std::max({w0.z, w1.z, w2.z});
                        cwt.min_y = std::min({w0.y, w1.y, w2.y});
                        cwt.max_y = std::max({w0.y, w1.y, w2.y});
                        cwt.placement_idx = pi;
                        cwt.piece = piece;

                        world_min_x = std::min(world_min_x, cwt.min_x);
                        world_max_x = std::max(world_max_x, cwt.max_x);
                        world_min_z = std::min(world_min_z, cwt.min_z);
                        world_max_z = std::max(world_max_z, cwt.max_z);

                        carrier_wall_tris_.push_back(cwt);
                    } else if ((is_subway_or_tunnel_pl || is_explicit_ceiling_pl) && !is_carrier_pl && !skip_ceiling_prop && ny <= -0.55f) {
                        // Wave B.2: Downward-facing underground ceiling / tunnel roof triangles for containment!
                        if (area2 <= 0.02f) {
                            continue;
                        }
                        const float xz_det = (w1.x - w0.x) * (w2.z - w0.z) - (w1.z - w0.z) * (w2.x - w0.x);
                        if (std::abs(xz_det) < 1e-4f) {
                            continue;
                        }
                        CeilingTri ct;
                        ct.v0 = w0;
                        ct.v1 = w1;
                        ct.v2 = w2;
                        ct.min_x = std::min({w0.x, w1.x, w2.x});
                        ct.max_x = std::max({w0.x, w1.x, w2.x});
                        ct.min_y = std::min({w0.y, w1.y, w2.y});
                        ct.max_y = std::max({w0.y, w1.y, w2.y});
                        ct.min_z = std::min({w0.z, w1.z, w2.z});
                        ct.max_z = std::max({w0.z, w1.z, w2.z});
                        ct.normal = cr * (1.0f / area2);
                        ct.placement_idx = pi;
                        ct.piece = piece;

                        world_min_x = std::min(world_min_x, ct.min_x);
                        world_max_x = std::max(world_max_x, ct.max_x);
                        world_min_z = std::min(world_min_z, ct.min_z);
                        world_max_z = std::max(world_max_z, ct.max_z);

                        ceiling_tris_.push_back(ct);
                    }
                }
            };

            if (mesh.submeshes.empty()) {
                emit_walkable_and_carrier_range(0u, mesh.indices.size(), false);
            } else {
                const bool is_sub_tunnel_rooms =
                    tc_map_ &&
                    (contains_ci(mesh_lo, "sub_tunnel_rooms") ||
                     contains_ci(tpl_lo, "sub_tunnel_rooms") ||
                     contains_ci(path_lo, "sub_tunnel_rooms"));
                for (const auto& sm : mesh.submeshes) {
                    if (sm.skip_collision || sm.is_collision_proxy) continue;
                    if (tc_map_ && !sm.material_name.empty()) {
                        const std::string mat_lo = to_lower_ascii(sm.material_name);
                        if (contains_ci(mat_lo, "collision") ||
                            contains_ci(mat_lo, "occluder") ||
                            contains_ci(mat_lo, "shadowproxy")) {
                            continue;
                        }
                        if (is_sub_tunnel_rooms && mat_lo.rfind("m_door", 0) == 0) {
                            continue;
                        }
                    }
                    // Sprint 28: Never skip alpha_test metal grates on carriers/stairs (only skip alpha_blend glass!)
                    if (sm.alpha_blend) continue;
                    if (sm.alpha_test && !stair_walk_rules) continue;
                    const size_t iend = std::min(static_cast<size_t>(sm.index_offset + sm.index_count), mesh.indices.size());
                    emit_walkable_and_carrier_range(sm.index_offset, iend, sm.double_sided);
                }
            }

            const uint32_t tri_end = static_cast<uint32_t>(walkable_tris_.size());
            placement_tri_begin = tri_begin;
            placement_tri_end = tri_end;
            if (tri_end > tri_begin && placement_walk_area >= 12.0f) {
                PlacementDeckInfo info;
                info.tri_begin = tri_begin;
                info.tri_end = tri_end;
                info.axis_x = ax;
                info.axis_z = az;
                info.total_area = placement_walk_area;
                info.is_carrier_hint = is_carrier_pl;
                info.is_bridge_hint = is_bridge_name_hint(tpl_lo) ||
                                      is_bridge_name_hint(path_lo) ||
                                      is_bridge_name_hint(mesh_lo);
                deck_infos_.push_back(info);
            }
        }

        // Sprint 28 / M2B: Carrier and subway/tunnel structures use centimeter-accurate carrier_wall_tris_
        // instead of coarse 96x96 voxel OBBs (which missed thin interior walls or blocked doors/tunnels/stairs!).
        if (is_carrier_pl || is_subway_or_tunnel_pl) {
            continue;
        }

        // 2. Wall OBB decomposition (cached per unique mesh_id)
        if (is_metro_tree_trunk_pl) {
            if (!mesh_trunk_cached[mid]) {
                mesh_trunk_cached[mid] = 1u;
                decompose_mesh_solid_subboxes(mesh, mesh_trunk_subboxes[mid], true);
            }
        } else if (!mesh_cached[mid]) {
            mesh_cached[mid] = 1u;
            decompose_mesh_solid_subboxes(mesh, mesh_subboxes[mid], false, breaks ? ~breaks->hidden : ~0ull);
        }
        const auto& subboxes = is_metro_tree_trunk_pl ? mesh_trunk_subboxes[mid] : mesh_subboxes[mid];

        const bool is_metro_railing_prop =
            tc_map_ && (
            contains_ci(mesh_lo, "railing")    || contains_ci(tpl_lo, "railing")    || contains_ci(path_lo, "railing") ||
            contains_ci(mesh_lo, "handrail")   || contains_ci(tpl_lo, "handrail")   || contains_ci(path_lo, "handrail") ||
            contains_ci(mesh_lo, "guardrail")  || contains_ci(tpl_lo, "guardrail")  || contains_ci(path_lo, "guardrail") ||
            contains_ci(mesh_lo, "balustrade") || contains_ci(tpl_lo, "balustrade") || contains_ci(path_lo, "balustrade"));
        const bool is_tc_cover_prop =
            (contains_ci(mesh_lo, "tc_prop_") || contains_ci(tpl_lo, "tc_prop_")) &&
            !contains_ci(mesh_lo, "razorwire") && !contains_ci(tpl_lo, "razorwire");
        const bool is_barricade_prop =
            contains_ci(mesh_lo, "woodenboard") || contains_ci(tpl_lo, "woodenboard") || contains_ci(path_lo, "woodenboard") ||
            contains_ci(mesh_lo, "osbboard")    || contains_ci(tpl_lo, "osbboard")    || contains_ci(path_lo, "osbboard");

        const auto half_size = [&](const LocalSubBox& sb) -> Vec3 {
            const Vec3 local_ext = (sb.max_p - sb.min_p) * 0.5f;
            return { std::max(0.05f, local_ext.x * sx), std::max(0.05f, local_ext.y * sy), std::max(0.05f, local_ext.z * sz) };
        };
        // Is it big enough to get in somebody's way?
        const auto in_the_way = [&](const LocalSubBox& sb) -> bool {
            const Vec3 he = half_size(sb);
            const float full_y = he.y * 2.0f;
            const float max_horiz = std::max(he.x, he.z) * 2.0f;
            const float min_horiz = std::min(he.x, he.z) * 2.0f;
            if (max_horiz > 260.0f) return false;
            if (is_tc_cover_prop) return max_horiz >= 0.18f && full_y >= 0.22f;
            if (is_barricade_prop) return max_horiz >= 0.12f && full_y >= 0.15f;
            if (is_metro_railing_prop) return max_horiz >= 0.30f && full_y >= 0.40f;
            if (max_horiz < 0.30f || full_y < 0.50f) return false;
            if (full_y < 0.85f && max_horiz > 6.5f && min_horiz > 2.5f) return false; // Flat ground slab / runway / road plate
            return !(min_horiz < 0.25f && full_y < 1.35f);                            // Low curb / thin railing
        };

        struct SolidBox { LocalSubBox box; uint32_t piece; };
        std::vector<SolidBox> solid;
        for (const auto& sb : subboxes) if (in_the_way(sb)) solid.push_back({ sb, kNoMeshPiece });
        if (breaks && !is_metro_tree_trunk_pl) {
            // An object made of pieces: each piece blocks for itself, but only where the whole object did
            auto& by_piece = piece_subboxes[sp.mesh_id];
            if (by_piece.empty()) {
                by_piece.resize(64u);
                uint64_t used = 0ull;
                for (const MeshVertex& v : mesh.vertices) used |= 1ull << DecodePieceTag(v.tangent.w);
                if ((used & (used - 1ull)) != 0ull || (used & breaks->hidden) != 0ull) {
                    for (uint32_t p = 0u; p < 64u; ++p) {
                        if ((used >> p) & 1ull) decompose_mesh_solid_subboxes(mesh, by_piece[p], false, 1ull << p);
                    }
                }
            }
            std::vector<SolidBox> pieces;
            bool any = false;
            for (uint32_t p = 0u; p < 64u; ++p) {
                const bool later = ((breaks->hidden >> p) & 1ull) != 0ull;
                for (const LocalSubBox& sb : by_piece[p]) {
                    if (later) {
                        any = true;
                        if (in_the_way(sb)) pieces.push_back({ sb, p });
                        continue;
                    }
                    const Vec3 mid_p = (sb.min_p + sb.max_p) * 0.5f, he = half_size(sb);
                    if (std::max(he.x, he.z) < 0.06f || he.y < 0.075f) continue;
                    const bool part_of_whole = std::any_of(solid.begin(), solid.end(), [&](const SolidBox& w) {
                        return mid_p.x > w.box.min_p.x - 0.12f && mid_p.x < w.box.max_p.x + 0.12f &&
                               mid_p.y > w.box.min_p.y - 0.12f && mid_p.y < w.box.max_p.y + 0.12f &&
                               mid_p.z > w.box.min_p.z - 0.12f && mid_p.z < w.box.max_p.z + 0.12f;
                    });
                    if (part_of_whole) { any = true; pieces.push_back({ sb, p }); }
                }
            }
            if (any) solid = std::move(pieces);
        }

        for (const SolidBox& sbx : solid) {
            const Vec3 local_center = (sbx.box.min_p + sbx.box.max_p) * 0.5f;
            const Vec3 he = half_size(sbx.box);

            StaticOBB obb;
            obb.center = sp.transform.transform_point(local_center);
            obb.axis_x = ax;
            obb.axis_y = ay;
            obb.axis_z = az;
            obb.half_extents = he;
            obb.placement_idx = pi;
            obb.piece = sbx.piece;

            const Vec3 abs_ext = {
                std::abs(ax.x) * he.x + std::abs(ay.x) * he.y + std::abs(az.x) * he.z,
                std::abs(ax.y) * he.x + std::abs(ay.y) * he.y + std::abs(az.y) * he.z,
                std::abs(ax.z) * he.x + std::abs(ay.z) * he.y + std::abs(az.z) * he.z
            };
            obb.aabb_min = obb.center - abs_ext;
            obb.aabb_max = obb.center + abs_ext;

            // Sprint 27 Fix 3: Clean Bridge / Ramp / Pier / Carrier Deck Separation!
            // Compute dominant (largest-area) walkable deck Y band for this placement so bridge
            // deck slabs, ramp beams, underside girders & low curbs (<= deck + 0.65m) NEVER block
            // vehicles, while tall bridge pillars/arches/guardrails & carrier superstructures stay 100% solid!
            if (placement_tri_end > placement_tri_begin && (is_bridge_pl || is_carrier_pl)) {
                float dominant_deck_y = placement_walk_max_y;
                // Find the 1.5m Y-band with the greatest horizontal walkable area
                struct DeckBand { int bucket; float area; float max_y; };
                DeckBand bands[16]{};
                int n_bands = 0;
                for (uint32_t ti = placement_tri_begin; ti < placement_tri_end; ++ti) {
                    const WalkableTri& wt = walkable_tris_[ti];
                    const float tri_a = 0.5f * std::abs((wt.v1.x - wt.v0.x) * (wt.v2.z - wt.v0.z) -
                                                        (wt.v1.z - wt.v0.z) * (wt.v2.x - wt.v0.x));
                    const float avg_y = (wt.v0.y + wt.v1.y + wt.v2.y) * (1.0f / 3.0f);
                    const int b = static_cast<int>(std::floor(avg_y / 1.5f));
                    int slot = -1;
                    for (int k = 0; k < n_bands; ++k) {
                        if (bands[k].bucket == b) { slot = k; break; }
                    }
                    if (slot < 0 && n_bands < 16) {
                        slot = n_bands++;
                        bands[slot] = { b, 0.0f, wt.max_y };
                    }
                    if (slot >= 0) {
                        bands[slot].area += tri_a;
                        bands[slot].max_y = std::max(bands[slot].max_y, wt.max_y);
                    }
                }
                float best_a = -1.0f;
                for (int k = 0; k < n_bands; ++k) {
                    if (bands[k].area > best_a) {
                        best_a = bands[k].area;
                        dominant_deck_y = bands[k].max_y;
                    }
                }

                if (is_bridge_pl && obb.aabb_max.y <= dominant_deck_y + 0.65f) {
                    continue;
                }
                if (is_carrier_pl && obb.aabb_max.y <= dominant_deck_y + 0.50f &&
                    obb.aabb_min.y >= dominant_deck_y - 2.20f) {
                    continue;
                }
            }

            world_min_x = std::min(world_min_x, obb.aabb_min.x);
            world_max_x = std::max(world_max_x, obb.aabb_max.x);
            world_min_z = std::min(world_min_z, obb.aabb_min.z);
            world_max_z = std::max(world_max_z, obb.aabb_max.z);

            obbs_.push_back(obb);
        }
    }

    if (tc_map_) {
        for (uint32_t i = 0u; i < level.static_placements.size(); ++i) {
            if (level.static_placements[i].modes != kModeBitAll) mode_only_.push_back({ i, level.static_placements[i].modes, hidden_[i] });
        }
        uint32_t next = static_cast<uint32_t>(level.static_placements.size());
        for (const InvisibleWall& w : level.destruction.invisible_walls) {
            if (w.type < 0 || static_cast<size_t>(w.type) >= level.destruction.types.size()) continue;
            add_tc_shape(w.transform, level.destruction.types[static_cast<size_t>(w.type)], next, cover_boxes);
            if (w.modes != kModeBitAll) mode_only_.push_back({ next, w.modes, 0ull });
            ++next;
        }
        if (level.terrain.lowest_floor) add_steep_ground(level.terrain, next);
        if (place_.one_building) look_at_town(level);
        hidden_.resize(next + 1u, 0ull);
        soldier_walls_ = true;
        SetGameMode(kModeBitConquest);
    }

    if (obbs_.empty() && walkable_tris_.empty() && carrier_wall_tris_.empty() && ceiling_tris_.empty()) {
        return;
    }

    if (tc_map_) {
        const auto grow = [&](const auto& list) {
            for (const auto& t : list) {
                world_min_x = std::min(world_min_x, t.min_x);
                world_max_x = std::max(world_max_x, t.max_x);
                world_min_z = std::min(world_min_z, t.min_z);
                world_max_z = std::max(world_max_z, t.max_z);
            }
        };
        grow(walkable_tris_);
        grow(carrier_wall_tris_);
        for (const StaticOBB& b : obbs_) {
            world_min_x = std::min(world_min_x, b.aabb_min.x);
            world_max_x = std::max(world_max_x, b.aabb_max.x);
            world_min_z = std::min(world_min_z, b.aabb_min.z);
            world_max_z = std::max(world_max_z, b.aabb_max.z);
        }
    }

    // Build cache-friendly 2D CSR spatial grid over shared world bounds
    grid_dim_ = 128;
    if (tc_map_) {
        // Dense map with a far backdrop: fine cells over the part where nearly everything stands, the rest goes into the rim
        std::vector<float> xs, zs;
        xs.reserve(carrier_wall_tris_.size() + obbs_.size());
        zs.reserve(carrier_wall_tris_.size() + obbs_.size());
        for (const CarrierWallTri& t : carrier_wall_tris_) {
            xs.push_back(0.5f * (t.min_x + t.max_x));
            zs.push_back(0.5f * (t.min_z + t.max_z));
        }
        for (const StaticOBB& b : obbs_) {
            xs.push_back(b.center.x);
            zs.push_back(b.center.z);
        }
        const auto span_of = [](std::vector<float>& v, float& lo, float& hi) {
            if (v.size() < 1000u) return;
            const size_t cut = v.size() / 500u;
            std::nth_element(v.begin(), v.begin() + static_cast<ptrdiff_t>(cut), v.end());
            const float a = v[cut];
            std::nth_element(v.begin(), v.end() - static_cast<ptrdiff_t>(cut + 1u), v.end());
            const float b = v[v.size() - cut - 1u];
            lo = std::max(lo, a - 24.0f);
            hi = std::min(hi, b + 24.0f);
        };
        span_of(xs, world_min_x, world_max_x);
        span_of(zs, world_min_z, world_max_z);
        if (place_.one_building) { // the town around it goes into the rim, too, however much of it there is
            constexpr float kAround = 24.0f;
            world_min_x = std::max(world_min_x, place_.middle_x - place_.close_x1 - kAround);
            world_max_x = std::min(world_max_x, place_.middle_x - place_.close_x0 + kAround);
            world_min_z = std::max(world_min_z, place_.close_z0 - place_.middle_z - kAround);
            world_max_z = std::min(world_max_z, place_.close_z1 - place_.middle_z + kAround);
        }
        grid_dim_ = 512;
    }
    num_cells_ = static_cast<uint32_t>(grid_dim_ * grid_dim_);
    min_x_ = world_min_x - 16.0f;
    min_z_ = world_min_z - 16.0f;
    const float span_x = std::max(64.0f, (world_max_x - world_min_x) + 32.0f);
    const float span_z = std::max(64.0f, (world_max_z - world_min_z) + 32.0f);
    cell_w_ = span_x / static_cast<float>(grid_dim_);
    cell_d_ = span_z / static_cast<float>(grid_dim_);
    inv_cell_w_ = 1.0f / cell_w_;
    inv_cell_d_ = 1.0f / cell_d_;

    if (!obbs_.empty()) {
        std::vector<uint32_t> counts(num_cells_, 0u);
        for (const auto& obb : obbs_) {
            const int x0 = cell_x(obb.aabb_min.x);
            const int x1 = cell_x(obb.aabb_max.x);
            const int z0 = cell_z(obb.aabb_min.z);
            const int z1 = cell_z(obb.aabb_max.z);
            for (int cz = z0; cz <= z1; ++cz) {
                const uint32_t row = static_cast<uint32_t>(cz * grid_dim_);
                for (int cx = x0; cx <= x1; ++cx) {
                    ++counts[row + static_cast<uint32_t>(cx)];
                }
            }
        }

        cell_offsets_.resize(num_cells_ + 1u);
        uint32_t total_refs = 0u;
        for (uint32_t c = 0; c < num_cells_; ++c) {
            cell_offsets_[c] = total_refs;
            total_refs += counts[c];
        }
        cell_offsets_[num_cells_] = total_refs;

        cell_obbs_.resize(total_refs);
        std::vector<uint32_t> write_cursor = cell_offsets_;
        for (uint32_t oi = 0; oi < static_cast<uint32_t>(obbs_.size()); ++oi) {
            const auto& obb = obbs_[oi];
            const int x0 = cell_x(obb.aabb_min.x);
            const int x1 = cell_x(obb.aabb_max.x);
            const int z0 = cell_z(obb.aabb_min.z);
            const int z1 = cell_z(obb.aabb_max.z);
            for (int cz = z0; cz <= z1; ++cz) {
                const uint32_t row = static_cast<uint32_t>(cz * grid_dim_);
                for (int cx = x0; cx <= x1; ++cx) {
                    const uint32_t cell = row + static_cast<uint32_t>(cx);
                    cell_obbs_[write_cursor[cell]++] = oi;
                }
            }
        }
    }

    const auto put_faces_in_cells = [&]() {
    // Build 128x128 CSR walkable triangle grid using exact 2D triangle-vs-cell overlap
    if (!walkable_tris_.empty()) {
        std::vector<uint32_t> wcounts(num_cells_, 0u);
        for (const auto& wt : walkable_tris_) {
            const int x0 = cell_x(wt.min_x);
            const int x1 = cell_x(wt.max_x);
            const int z0 = cell_z(wt.min_z);
            const int z1 = cell_z(wt.max_z);
            for (int cz = z0; cz <= z1; ++cz) {
                const float rz0 = min_z_ + static_cast<float>(cz) * cell_d_;
                const float rz1 = rz0 + cell_d_;
                const uint32_t row = static_cast<uint32_t>(cz * grid_dim_);
                for (int cx = x0; cx <= x1; ++cx) {
                    const float rx0 = min_x_ + static_cast<float>(cx) * cell_w_;
                    const float rx1 = rx0 + cell_w_;
                    if (tri_overlaps_rect_xz(wt.v0.x, wt.v0.z, wt.v1.x, wt.v1.z, wt.v2.x, wt.v2.z, rx0, rz0, rx1, rz1)) {
                        ++wcounts[row + static_cast<uint32_t>(cx)];
                    }
                }
            }
        }

        walk_cell_offsets_.resize(num_cells_ + 1u);
        uint32_t total_wrefs = 0u;
        for (uint32_t c = 0; c < num_cells_; ++c) {
            walk_cell_offsets_[c] = total_wrefs;
            total_wrefs += wcounts[c];
        }
        walk_cell_offsets_[num_cells_] = total_wrefs;

        walk_cell_tris_.resize(total_wrefs);
        std::vector<uint32_t> wcursor = walk_cell_offsets_;
        for (uint32_t ti = 0; ti < static_cast<uint32_t>(walkable_tris_.size()); ++ti) {
            const auto& wt = walkable_tris_[ti];
            const int x0 = cell_x(wt.min_x);
            const int x1 = cell_x(wt.max_x);
            const int z0 = cell_z(wt.min_z);
            const int z1 = cell_z(wt.max_z);
            for (int cz = z0; cz <= z1; ++cz) {
                const float rz0 = min_z_ + static_cast<float>(cz) * cell_d_;
                const float rz1 = rz0 + cell_d_;
                const uint32_t row = static_cast<uint32_t>(cz * grid_dim_);
                for (int cx = x0; cx <= x1; ++cx) {
                    const float rx0 = min_x_ + static_cast<float>(cx) * cell_w_;
                    const float rx1 = rx0 + cell_w_;
                    if (tri_overlaps_rect_xz(wt.v0.x, wt.v0.z, wt.v1.x, wt.v1.z, wt.v2.x, wt.v2.z, rx0, rz0, rx1, rz1)) {
                        const uint32_t cell = row + static_cast<uint32_t>(cx);
                        walk_cell_tris_[wcursor[cell]++] = ti;
                    }
                }
            }
        }
    }

    // Sprint 28: Build 128x128 CSR exact carrier wall/bulkhead triangle grid
    if (!carrier_wall_tris_.empty()) {
        std::vector<uint32_t> cwcounts(num_cells_, 0u);
        for (const auto& cwt : carrier_wall_tris_) {
            const int x0 = cell_x(cwt.min_x);
            const int x1 = cell_x(cwt.max_x);
            const int z0 = cell_z(cwt.min_z);
            const int z1 = cell_z(cwt.max_z);
            const bool small_span = (x1 - x0 <= 1 && z1 - z0 <= 1);
            for (int cz = z0; cz <= z1; ++cz) {
                const float rz0 = min_z_ + static_cast<float>(cz) * cell_d_;
                const float rz1 = rz0 + cell_d_;
                const uint32_t row = static_cast<uint32_t>(cz * grid_dim_);
                for (int cx = x0; cx <= x1; ++cx) {
                    const float rx0 = min_x_ + static_cast<float>(cx) * cell_w_;
                    const float rx1 = rx0 + cell_w_;
                    if (small_span || tri_overlaps_rect_xz(cwt.v0.x, cwt.v0.z, cwt.v1.x, cwt.v1.z, cwt.v2.x, cwt.v2.z, rx0, rz0, rx1, rz1)) {
                        ++cwcounts[row + static_cast<uint32_t>(cx)];
                    }
                }
            }
        }

        carrier_wall_cell_offsets_.resize(num_cells_ + 1u);
        uint32_t total_cwrefs = 0u;
        for (uint32_t c = 0; c < num_cells_; ++c) {
            carrier_wall_cell_offsets_[c] = total_cwrefs;
            total_cwrefs += cwcounts[c];
        }
        carrier_wall_cell_offsets_[num_cells_] = total_cwrefs;

        carrier_wall_cell_tris_.resize(total_cwrefs);
        std::vector<uint32_t> cwcursor = carrier_wall_cell_offsets_;
        for (uint32_t ti = 0; ti < static_cast<uint32_t>(carrier_wall_tris_.size()); ++ti) {
            const auto& cwt = carrier_wall_tris_[ti];
            const int x0 = cell_x(cwt.min_x);
            const int x1 = cell_x(cwt.max_x);
            const int z0 = cell_z(cwt.min_z);
            const int z1 = cell_z(cwt.max_z);
            const bool small_span = (x1 - x0 <= 1 && z1 - z0 <= 1);
            for (int cz = z0; cz <= z1; ++cz) {
                const float rz0 = min_z_ + static_cast<float>(cz) * cell_d_;
                const float rz1 = rz0 + cell_d_;
                const uint32_t row = static_cast<uint32_t>(cz * grid_dim_);
                for (int cx = x0; cx <= x1; ++cx) {
                    const float rx0 = min_x_ + static_cast<float>(cx) * cell_w_;
                    const float rx1 = rx0 + cell_w_;
                    if (small_span || tri_overlaps_rect_xz(cwt.v0.x, cwt.v0.z, cwt.v1.x, cwt.v1.z, cwt.v2.x, cwt.v2.z, rx0, rz0, rx1, rz1)) {
                        const uint32_t cell = row + static_cast<uint32_t>(cx);
                        carrier_wall_cell_tris_[cwcursor[cell]++] = ti;
                    }
                }
            }
        }
    }
    };
    put_faces_in_cells();

    // Wave B.2: Build 128x128 CSR downward-facing ceiling triangle grid
    if (!ceiling_tris_.empty()) {
        std::vector<uint32_t> ccounts(num_cells_, 0u);
        for (const auto& ct : ceiling_tris_) {
            const int x0 = cell_x(ct.min_x);
            const int x1 = cell_x(ct.max_x);
            const int z0 = cell_z(ct.min_z);
            const int z1 = cell_z(ct.max_z);
            for (int cz = z0; cz <= z1; ++cz) {
                const float rz0 = min_z_ + static_cast<float>(cz) * cell_d_;
                const float rz1 = rz0 + cell_d_;
                const uint32_t row = static_cast<uint32_t>(cz * grid_dim_);
                for (int cx = x0; cx <= x1; ++cx) {
                    const float rx0 = min_x_ + static_cast<float>(cx) * cell_w_;
                    const float rx1 = rx0 + cell_w_;
                    if (tri_overlaps_rect_xz(ct.v0.x, ct.v0.z, ct.v1.x, ct.v1.z, ct.v2.x, ct.v2.z, rx0, rz0, rx1, rz1)) {
                        ++ccounts[row + static_cast<uint32_t>(cx)];
                    }
                }
            }
        }

        ceiling_cell_offsets_.resize(num_cells_ + 1u);
        uint32_t total_crefs = 0u;
        for (uint32_t c = 0; c < num_cells_; ++c) {
            ceiling_cell_offsets_[c] = total_crefs;
            total_crefs += ccounts[c];
        }
        ceiling_cell_offsets_[num_cells_] = total_crefs;

        ceiling_cell_tris_.resize(total_crefs);
        std::vector<uint32_t> ccursor = ceiling_cell_offsets_;
        for (uint32_t ti = 0; ti < static_cast<uint32_t>(ceiling_tris_.size()); ++ti) {
            const auto& ct = ceiling_tris_[ti];
            const int x0 = cell_x(ct.min_x);
            const int x1 = cell_x(ct.max_x);
            const int z0 = cell_z(ct.min_z);
            const int z1 = cell_z(ct.max_z);
            for (int cz = z0; cz <= z1; ++cz) {
                const float rz0 = min_z_ + static_cast<float>(cz) * cell_d_;
                const float rz1 = rz0 + cell_d_;
                const uint32_t row = static_cast<uint32_t>(cz * grid_dim_);
                for (int cx = x0; cx <= x1; ++cx) {
                    const float rx0 = min_x_ + static_cast<float>(cx) * cell_w_;
                    const float rx1 = rx0 + cell_w_;
                    if (tri_overlaps_rect_xz(ct.v0.x, ct.v0.z, ct.v1.x, ct.v1.z, ct.v2.x, ct.v2.z, rx0, rz0, rx1, rz1)) {
                        const uint32_t cell = row + static_cast<uint32_t>(cx);
                        ceiling_cell_tris_[ccursor[cell]++] = ti;
                    }
                }
            }
        }
    }

    if (tc_map_ && close_hollow_rocks(level)) put_faces_in_cells();
    if (!level.sequences.empty()) prepare_movers(level);
    hurts_.clear();
    for (const LevelHurt& h : level.hurts) {
        if (h.area.outline.size() < 3u) continue;
        Hurt x{ h, h.area.outline.front(), h.area.outline.front() };
        for (const Vec2& p : h.area.outline) {
            x.lo = { std::min(x.lo.x, p.x), std::min(x.lo.y, p.y) };
            x.hi = { std::max(x.hi.x, p.x), std::max(x.hi.y, p.y) };
        }
        hurts_.push_back(std::move(x));
    }

    // Sprint 18: Lock-Free Tactical Cover Node Extraction + 128x128 CSR Spatial Grid
    if (!obbs_.empty() && !cell_offsets_.empty()) {
        const bool has_terrain = level.terrain.valid();
        const float water_y = has_terrain ? level.terrain.water_height : -1e9f;
        const float half_wx = has_terrain ? level.terrain.world_size_x * 0.49f : 1e9f;
        const float half_wz = has_terrain ? level.terrain.world_size_z * 0.49f : 1e9f;

        cover_nodes_.reserve(std::min<size_t>(obbs_.size() * 4u, 24000u));
        // Lightweight per-cell dedup bucket list to prevent duplicate cover nodes on adjacent wall OBBs
        std::vector<std::vector<uint32_t>> dedup_cells(num_cells_);

        constexpr float kCoverOffset = 0.78f;
        constexpr float kCoverSpacing = 3.5f;
        constexpr float kDedupDist2 = 1.15f * 1.15f;

        cover_boxes.insert(cover_boxes.begin(), obbs_.begin(), obbs_.end());
        for (const auto& obb : cover_boxes) {
            const float full_y = obb.half_extents.y * 2.0f;
            if (full_y < 0.85f || lets_pass(obb) || is_mover(obb.placement_idx)) continue;
            if (std::abs(obb.axis_y.y) < 0.75f) continue;

            const Vec3 ax_xz = normalize(Vec3{ obb.axis_x.x, 0.0f, obb.axis_x.z }, { 1.0f, 0.0f, 0.0f });
            const Vec3 az_xz = normalize(Vec3{ obb.axis_z.x, 0.0f, obb.axis_z.z }, { 0.0f, 0.0f, 1.0f });

            const float center_sup = SampleSupportHeight(
                level.terrain, obb.center.x, obb.center.z, obb.aabb_min.y + 0.8f, 1.2f);
            // Only extract cover from ground-level / walkable-floor walls (skip floating upper stories)
            if (obb.aabb_min.y > center_sup + 0.90f) continue;
            if (obb.aabb_max.y < center_sup + 0.80f) continue;

            struct FaceSpec {
                Vec3 outward;
                Vec3 tangent;
                float face_dist;
                float half_w;
            };
            const FaceSpec faces[4] = {
                {  ax_xz, az_xz, obb.half_extents.x, obb.half_extents.z },
                { -ax_xz, az_xz, obb.half_extents.x, obb.half_extents.z },
                {  az_xz, ax_xz, obb.half_extents.z, obb.half_extents.x },
                { -az_xz, ax_xz, obb.half_extents.z, obb.half_extents.x }
            };

            for (const auto& f : faces) {
                if (f.half_w * 2.0f < 0.65f) continue;

                const float usable = std::max(0.0f, f.half_w - 0.55f);
                int num_samples = 1;
                if (usable > 0.75f) {
                    num_samples = std::max(2, static_cast<int>(std::floor((2.0f * usable) / kCoverSpacing)) + 1);
                    num_samples = std::min(num_samples, 16);
                }

                const Vec3 wall_normal = -f.outward; // unit horizontal vector pointing INTO solid cover wall
                for (int s = 0; s < num_samples; ++s) {
                    const float t = (num_samples == 1)
                        ? 0.0f
                        : lerp(-usable, usable, static_cast<float>(s) / static_cast<float>(num_samples - 1));

                    Vec3 cand = {
                        obb.center.x + f.outward.x * (f.face_dist + kCoverOffset) + f.tangent.x * t,
                        obb.aabb_min.y,
                        obb.center.z + f.outward.z * (f.face_dist + kCoverOffset) + f.tangent.z * t
                    };

                    if (has_terrain && (std::abs(cand.x) > half_wx || std::abs(cand.z) > half_wz)) {
                        continue;
                    }

                    const float ground_y = SampleSupportHeight(
                        level.terrain, cand.x, cand.z, obb.aabb_min.y + 0.8f, 1.2f);
                    cand.y = ground_y;

                    if (has_terrain && cand.y < water_y + 0.30f) {
                        continue;
                    }

                    const float cover_top = obb.aabb_max.y - cand.y;
                    const float cover_bot = obb.aabb_min.y - cand.y;
                    if (cover_top < 0.80f || cover_bot > 0.65f) {
                        continue;
                    }

                    // Reject any candidate that overlaps another solid OBB
                    Vec3 probe = cand;
                    if (ResolveCircleXZ(probe, 0.40f, 1.65f)) {
                        continue;
                    }

                    const int cx = cell_x(cand.x);
                    const int cz = cell_z(cand.z);
                    const uint32_t cell_id = static_cast<uint32_t>(cz * grid_dim_ + cx);

                    bool dup = false;
                    for (uint32_t existing_idx : dedup_cells[cell_id]) {
                        const CoverNode& ex = cover_nodes_[existing_idx];
                        const float ddx = ex.pos.x - cand.x;
                        const float ddz = ex.pos.z - cand.z;
                        if (ddx * ddx + ddz * ddz < kDedupDist2 &&
                            std::abs(ex.pos.y - cand.y) < 1.2f &&
                            dot(ex.wall_normal, wall_normal) > 0.82f) {
                            dup = true;
                            break;
                        }
                    }
                    if (dup) continue;

                    CoverNode node;
                    node.pos = cand;
                    node.wall_normal = wall_normal;
                    node.placement_idx = obb.placement_idx;
                    node.piece = static_cast<uint8_t>(obb.piece);
                    node.low_cover = (cover_top <= 1.65f) ? uint8_t{1} : uint8_t{0};

                    const uint32_t new_idx = static_cast<uint32_t>(cover_nodes_.size());
                    cover_nodes_.push_back(node);
                    dedup_cells[cell_id].push_back(new_idx);
                }
            }
        }

        if (!cover_nodes_.empty()) {
            cover_cell_offsets_.resize(num_cells_ + 1u);
            uint32_t total_crefs = 0u;
            for (uint32_t c = 0; c < num_cells_; ++c) {
                cover_cell_offsets_[c] = total_crefs;
                total_crefs += static_cast<uint32_t>(dedup_cells[c].size());
            }
            cover_cell_offsets_[num_cells_] = total_crefs;

            cover_cell_nodes_.resize(total_crefs);
            for (uint32_t c = 0; c < num_cells_; ++c) {
                uint32_t cursor = cover_cell_offsets_[c];
                for (uint32_t ni : dedup_cells[c]) {
                    cover_cell_nodes_[cursor++] = ni;
                }
            }
        }
    }
}

bool StaticCollider::SampleWalkableSurface(
    float wx, float wz, float ref_y, float step_up, float& out_y) const
{
    if (walkable_tris_.empty() || walk_cell_offsets_.empty()) {
        return false;
    }

    const int cx = static_cast<int>(std::floor((wx - min_x_) * inv_cell_w_));
    const int cz = static_cast<int>(std::floor((wz - min_z_) * inv_cell_d_));
    if (cx < 0 || cx >= grid_dim_ || cz < 0 || cz >= grid_dim_) {
        return false;
    }

    const uint32_t cell = static_cast<uint32_t>(cz * grid_dim_ + cx);
    const uint32_t beg = walk_cell_offsets_[cell];
    const uint32_t end = walk_cell_offsets_[cell + 1u];
    if (beg == end) {
        return false; // O(1) empty-cell fast path on open terrain!
    }

    const float max_y_allowed = ref_y + step_up;
    float best_y = -1e30f;
    bool found = false;

    constexpr float kBaryEps = -2e-3f;
    constexpr float kAabbPad = 3e-3f;

    for (uint32_t idx = beg; idx < end; ++idx) {
        const WalkableTri& tri = walkable_tris_[walk_cell_tris_[idx]];
        if (is_gone(tri)) continue;

        if (wx < tri.min_x - kAabbPad || wx > tri.max_x + kAabbPad ||
            wz < tri.min_z - kAabbPad || wz > tri.max_z + kAabbPad) {
            continue;
        }
        if (tri.min_y > max_y_allowed) {
            continue;
        }
        if (found && tri.max_y <= best_y) {
            continue;
        }

        const float e0x = tri.v1.x - tri.v0.x;
        const float e0z = tri.v1.z - tri.v0.z;
        const float e1x = tri.v2.x - tri.v0.x;
        const float e1z = tri.v2.z - tri.v0.z;
        const float denom = e0x * e1z - e0z * e1x;
        if (std::abs(denom) < 1e-7f) {
            continue;
        }

        const float inv_denom = 1.0f / denom;
        const float px = wx - tri.v0.x;
        const float pz = wz - tri.v0.z;
        const float u = (px * e1z - pz * e1x) * inv_denom;
        if (u < kBaryEps || u > 1.0f - kBaryEps) {
            continue;
        }
        const float v = (e0x * pz - e0z * px) * inv_denom;
        if (v < kBaryEps || (u + v) > 1.0f - kBaryEps) {
            continue;
        }

        const float hy = tri.v0.y + u * (tri.v1.y - tri.v0.y) + v * (tri.v2.y - tri.v0.y);
        // Sprint 29: Skip ground-level building apron/porch/threshold triangles inside any
        // carved shell crater void so players walk cleanly down to the crater floor!
        if (!crater_voids_.empty() && is_in_crater_void_fast(wx, wz, hy)) {
            continue;
        }
        if (hy <= max_y_allowed && (!found || hy > best_y)) {
            best_y = hy;
            found = true;
        }
    }

    if (found) {
        out_y = best_y;
    }
    return found;
}

bool StaticCollider::SampleWalkableFootprint(
    float wx, float wz, float ref_y, float step_up, float foot_radius, float& out_y) const
{
    if (walkable_tris_.empty() || walk_cell_offsets_.empty()) {
        return false;
    }

    // Sprint 29: If the player's center stands inside a carved shell crater void at ground
    // level and no elevated floor sits directly underfoot, do NOT let fringe footprint probes
    // (r = 0.24m) catch a nearby building corner apron/porch slab and float the player!
    float center_y = 0.0f;
    const bool center_hit = SampleWalkableSurface(wx, wz, ref_y, step_up, center_y);
    if (!center_hit && !crater_voids_.empty() && is_in_crater_void_fast(wx, wz, ref_y)) {
        return false;
    }

    const float r = std::max(0.0f, foot_radius);
    const float offsets[4][2] = {
        {    r, 0.0f },
        {   -r, 0.0f },
        { 0.0f,    r },
        { 0.0f,   -r }
    };

    bool found = center_hit;
    float best_y = center_hit ? center_y : -1e30f;
    if (r > 1e-4f) {
        for (int p = 0; p < 4; ++p) {
            float hy = 0.0f;
            if (SampleWalkableSurface(wx + offsets[p][0], wz + offsets[p][1], ref_y, step_up, hy)) {
                if (!crater_voids_.empty() && is_in_crater_void_fast(wx, wz, hy)) {
                    continue;
                }
                if (!found || hy > best_y) {
                    best_y = hy;
                    found = true;
                }
            }
        }
    }
    if (found) {
        out_y = best_y;
    }
    return found;
}

bool StaticCollider::SampleHighestDeck(float wx, float wz, float& out_y) const {
    return SampleWalkableSurface(wx, wz, 1e20f, 0.0f, out_y);
}

bool StaticCollider::SampleCeilingAbove(
    float wx, float wz, float ref_y, float max_probe_h, float& out_ceiling_y) const
{
    if (ceiling_tris_.empty() || ceiling_cell_offsets_.empty() || max_probe_h < 0.0f) {
        return false;
    }

    const int cx = static_cast<int>(std::floor((wx - min_x_) * inv_cell_w_));
    const int cz = static_cast<int>(std::floor((wz - min_z_) * inv_cell_d_));
    if (cx < 0 || cx >= grid_dim_ || cz < 0 || cz >= grid_dim_) {
        return false;
    }

    const uint32_t cell = static_cast<uint32_t>(cz * grid_dim_ + cx);
    const uint32_t beg = ceiling_cell_offsets_[cell];
    const uint32_t end = ceiling_cell_offsets_[cell + 1u];
    if (beg == end) {
        return false;
    }

    const float max_y_allowed = ref_y + max_probe_h;
    float best_y = 1e30f;
    bool found = false;

    constexpr float kBaryEps = -2e-3f;
    constexpr float kAabbPad = 3e-3f;

    for (uint32_t idx = beg; idx < end; ++idx) {
        const CeilingTri& tri = ceiling_tris_[ceiling_cell_tris_[idx]];
        if (is_gone(tri)) continue;

        if (wx < tri.min_x - kAabbPad || wx > tri.max_x + kAabbPad ||
            wz < tri.min_z - kAabbPad || wz > tri.max_z + kAabbPad) {
            continue;
        }
        if (tri.max_y < ref_y || tri.min_y > max_y_allowed) {
            continue;
        }
        if (found && tri.min_y >= best_y) {
            continue;
        }

        const float e0x = tri.v1.x - tri.v0.x;
        const float e0z = tri.v1.z - tri.v0.z;
        const float e1x = tri.v2.x - tri.v0.x;
        const float e1z = tri.v2.z - tri.v0.z;
        const float denom = e0x * e1z - e0z * e1x;
        if (std::abs(denom) < 1e-7f) {
            continue;
        }

        const float inv_denom = 1.0f / denom;
        const float px = wx - tri.v0.x;
        const float pz = wz - tri.v0.z;
        const float u = (px * e1z - pz * e1x) * inv_denom;
        if (u < kBaryEps || u > 1.0f - kBaryEps) {
            continue;
        }
        const float v = (e0x * pz - e0z * px) * inv_denom;
        if (v < kBaryEps || (u + v) > 1.0f - kBaryEps) {
            continue;
        }

        const float hy = tri.v0.y + u * (tri.v1.y - tri.v0.y) + v * (tri.v2.y - tri.v0.y);
        if (hy >= ref_y && hy <= max_y_allowed && (!found || hy < best_y)) {
            best_y = hy;
            found = true;
        }
    }

    if (found) {
        out_ceiling_y = best_y;
    }
    return found;
}

bool StaticCollider::HasOverheadCeiling(
    float wx, float wz, float ref_y, float max_probe_h, float* out_ceiling_y) const
{
    float cy = 0.0f;
    if (SampleCeilingAbove(wx, wz, ref_y, max_probe_h, cy)) {
        if (out_ceiling_y) *out_ceiling_y = cy;
        return true;
    }
    return false;
}

bool StaticCollider::IsUndergroundPoint(
    const TerrainData& terrain, float wx, float wz, float ref_y) const
{
    if (HasOverheadCeiling(wx, wz, ref_y + 0.30f, 16.0f)) {
        return true;
    }
    return terrain.valid() && terrain.lowest_floor && ref_y < sample_terrain_exact_local(terrain, wx, wz) - 0.35f;
}

// The highest thing within a step's reach holds the feet, floor or ground, but never one above the ceiling. Floors are
// made of pieces: a gap narrower than a boot is none. With nothing below them at all the feet stay where they are.
float StaticCollider::support_over_lowest_floor(float wx, float wz, float ref_y, float step_up, float foot_radius, float ground_y) const {
    constexpr float kGap = 0.30f, kNone = -1e30f;
    float reach = ref_y + step_up, ceil_y = 0.0f;
    if (HasOverheadCeiling(wx, wz, ref_y + 0.30f, step_up, &ceil_y)) reach = std::min(reach, ceil_y - 0.25f);
    if (!town_.empty()) ground_y = std::max(ground_y, town_at(wx, wz));
    float y = ground_y <= reach ? ground_y : kNone, walk_y = 0.0f;
    const float ref = reach - step_up;
    if (foot_radius > 0.0f ? SampleWalkableFootprint(wx, wz, ref, step_up, foot_radius, walk_y)
                           : SampleWalkableSurface(wx, wz, ref, step_up, walk_y)) y = std::max(y, walk_y);
    if (y < ref_y - 0.35f && foot_radius < kGap && SampleWalkableFootprint(wx, wz, ref, step_up, kGap, walk_y)) y = std::max(y, walk_y);
    return y > kNone ? y : ref_y;
}

float StaticCollider::SampleSupportHeight(
    const TerrainData& terrain, float wx, float wz, float ref_y, float step_up, float* out_terr_y) const
{
    const bool has_terrain = terrain.valid();
    const float terr_y = has_terrain ? sample_terrain_exact_local(terrain, wx, wz) : 0.0f;
    if (out_terr_y) *out_terr_y = terr_y;

    if (has_terrain && terrain.lowest_floor) return support_over_lowest_floor(wx, wz, ref_y, step_up, 0.0f, terr_y);

    float ceil_y = 0.0f;
    if (HasOverheadCeiling(wx, wz, ref_y + 0.30f, 16.0f, &ceil_y)) {
        const float clamped_ref = std::min(ref_y + step_up, ceil_y - 0.25f) - step_up;
        float walk_y = 0.0f;
        if (SampleWalkableSurface(wx, wz, clamped_ref, step_up, walk_y)) return walk_y;
        // Seam-safe footprint fallback before ever falling back to ref_y
        if (SampleWalkableFootprint(wx, wz, clamped_ref, step_up, 0.55f, walk_y)) return walk_y;
        if (has_terrain && terr_y < ceil_y - 1.2f) return terr_y;
        return std::min(ref_y, ceil_y - 0.35f);
    }

    float walk_y = 0.0f;
    if (SampleWalkableSurface(wx, wz, ref_y, step_up, walk_y)) {
        return has_terrain ? std::max(terr_y, walk_y) : walk_y;
    }
    return terr_y;
}

float StaticCollider::SampleSupportHeightFootprint(
    const TerrainData& terrain,
    float wx, float wz,
    float ref_y,
    float step_up,
    float foot_radius) const
{
    const bool has_terrain = terrain.valid();
    const float terr_y = has_terrain ? sample_terrain_exact_local(terrain, wx, wz) : 0.0f;

    if (has_terrain && terrain.lowest_floor) return support_over_lowest_floor(wx, wz, ref_y, step_up, foot_radius, terr_y);

    float ceil_y = 0.0f;
    if (HasOverheadCeiling(wx, wz, ref_y + 0.30f, 16.0f, &ceil_y)) {
        const float clamped_ref = std::min(ref_y + step_up, ceil_y - 0.25f) - step_up;
        float walk_y = 0.0f;
        if (SampleWalkableFootprint(wx, wz, clamped_ref, step_up, std::max(foot_radius, 0.25f), walk_y)) return walk_y;
        if (SampleWalkableFootprint(wx, wz, clamped_ref, step_up, std::max(foot_radius, 0.65f), walk_y)) return walk_y;
        if (has_terrain && terr_y < ceil_y - 1.2f) return terr_y;
        return std::min(ref_y, ceil_y - 0.35f);
    }

    float walk_y = 0.0f;
    if (SampleWalkableFootprint(wx, wz, ref_y, step_up, foot_radius, walk_y)) {
        return has_terrain ? std::max(terr_y, walk_y) : walk_y;
    }
    return terr_y;
}

bool StaticCollider::FindProminentElevatedDeck(
    const TerrainData& terrain, Vec3& out_pos, float& out_yaw) const
{
    if (walkable_tris_.empty() || walk_cell_offsets_.empty() || deck_infos_.empty()) {
        return false;
    }

    const bool has_terrain = terrain.valid();
    const float water_y = has_terrain ? terrain.water_height : 0.0f;
    const float half_x = has_terrain ? terrain.world_size_x * 0.48f : 490.0f;
    const float half_z = has_terrain ? terrain.world_size_z * 0.48f : 490.0f;

    float best_score = -1.0f;
    Vec3 best_pos{};
    float best_yaw = 0.0f;
    bool found_any = false;

    for (const auto& info : deck_infos_) {
        if (info.tri_end <= info.tri_begin || info.tri_end > walkable_tris_.size()) continue;

        // Bucket elevated triangles by 1.5m Y bands to isolate the main flight deck / bridge roadway
        // rather than a small elevated radar mast or roof spire.
        std::unordered_map<int, float> band_area;
        for (uint32_t ti = info.tri_begin; ti < info.tri_end; ++ti) {
            const WalkableTri& wt = walkable_tris_[ti];
            const Vec3 c = (wt.v0 + wt.v1 + wt.v2) * (1.0f / 3.0f);
            if (std::abs(c.x) > half_x || std::abs(c.z) > half_z) continue;
            const float ty = has_terrain ? sample_terrain_exact_local(terrain, c.x, c.z) : 0.0f;
            if (c.y <= water_y + 3.2f || c.y <= ty + 2.2f) continue;
            const float xz_area = 0.5f * std::abs((wt.v1.x - wt.v0.x) * (wt.v2.z - wt.v0.z) -
                                                  (wt.v1.z - wt.v0.z) * (wt.v2.x - wt.v0.x));
            const int bucket = static_cast<int>(std::floor(c.y / 1.5f));
            band_area[bucket] += xz_area;
        }
        if (band_area.empty()) continue;

        int best_bucket = 0;
        float max_bucket_area = -1.0f;
        for (const auto& kv : band_area) {
            if (kv.second > max_bucket_area) {
                max_bucket_area = kv.second;
                best_bucket = kv.first;
            }
        }
        if (max_bucket_area < 12.0f) continue;

        const float approx_band_y = (static_cast<float>(best_bucket) + 0.5f) * 1.5f;

        // Compute area-weighted centroid and principal XZ axis across the dominant deck band
        double sum_a = 0.0;
        double sum_x = 0.0, sum_y = 0.0, sum_z = 0.0;
        double over_water_a = 0.0;
        std::vector<uint32_t> band_tris;
        band_tris.reserve(info.tri_end - info.tri_begin);

        for (uint32_t ti = info.tri_begin; ti < info.tri_end; ++ti) {
            const WalkableTri& wt = walkable_tris_[ti];
            const Vec3 c = (wt.v0 + wt.v1 + wt.v2) * (1.0f / 3.0f);
            if (std::abs(c.x) > half_x || std::abs(c.z) > half_z) continue;
            if (std::abs(c.y - approx_band_y) > 1.75f) continue;
            const float ty = has_terrain ? sample_terrain_exact_local(terrain, c.x, c.z) : 0.0f;
            if (c.y <= water_y + 3.2f || c.y <= ty + 2.2f) continue;
            const double xz_area = 0.5 * std::abs(static_cast<double>(wt.v1.x - wt.v0.x) * static_cast<double>(wt.v2.z - wt.v0.z) -
                                                  static_cast<double>(wt.v1.z - wt.v0.z) * static_cast<double>(wt.v2.x - wt.v0.x));
            sum_a += xz_area;
            sum_x += xz_area * static_cast<double>(c.x);
            sum_y += xz_area * static_cast<double>(c.y);
            sum_z += xz_area * static_cast<double>(c.z);
            if (!has_terrain || ty < water_y + 0.5f) {
                over_water_a += xz_area;
            }
            band_tris.push_back(ti);
        }
        if (sum_a < 12.0 || band_tris.empty()) continue;

        const float cx = static_cast<float>(sum_x / sum_a);
        const float cy = static_cast<float>(sum_y / sum_a);
        const float cz = static_cast<float>(sum_z / sum_a);

        // Principal long axis via 2D XZ covariance matrix
        double cov_xx = 0.0, cov_xz = 0.0, cov_zz = 0.0;
        for (uint32_t ti : band_tris) {
            const WalkableTri& wt = walkable_tris_[ti];
            const Vec3 c = (wt.v0 + wt.v1 + wt.v2) * (1.0f / 3.0f);
            const double xz_area = 0.5 * std::abs(static_cast<double>(wt.v1.x - wt.v0.x) * static_cast<double>(wt.v2.z - wt.v0.z) -
                                                  static_cast<double>(wt.v1.z - wt.v0.z) * static_cast<double>(wt.v2.x - wt.v0.x));
            const double dx = static_cast<double>(c.x - cx);
            const double dz = static_cast<double>(c.z - cz);
            cov_xx += xz_area * dx * dx;
            cov_xz += xz_area * dx * dz;
            cov_zz += xz_area * dz * dz;
        }

        Vec3 long_dir = normalize(Vec3{ info.axis_z.x, 0.0f, info.axis_z.z }, { 0.0f, 0.0f, 1.0f });
        if (std::abs(cov_xx - cov_zz) + std::abs(cov_xz) > 1.0) {
            const float ang = 0.5f * static_cast<float>(std::atan2(2.0 * cov_xz, cov_xx - cov_zz));
            long_dir = { std::cos(ang), 0.0f, std::sin(ang) };
        }
        // Orient runway/bridge direction roughly toward map center (0, 0) for dramatic framing!
        const Vec3 to_origin{ -cx, 0.0f, -cz };
        if (dot(long_dir, to_origin) < 0.0f) {
            long_dir = -long_dir;
        }
        const Vec3 lat_dir{ -long_dir.z, 0.0f, long_dir.x };

        // Compute longitudinal extent along long_dir to bias carrier spawns slightly aft for runway view
        float min_proj = 1e30f, max_proj = -1e30f;
        for (uint32_t ti : band_tris) {
            const WalkableTri& wt = walkable_tris_[ti];
            const Vec3 pts[3] = { wt.v0, wt.v1, wt.v2 };
            for (const Vec3& p : pts) {
                const float pr = (p.x - cx) * long_dir.x + (p.z - cz) * long_dir.z;
                min_proj = std::min(min_proj, pr);
                max_proj = std::max(max_proj, pr);
            }
        }
        const float deck_len = std::max(0.0f, max_proj - min_proj);

        // Evaluate candidate spots across the deck to find a wide, obstacle-free flat runway/roadway spot
        float best_spot_q = -1.0f;
        Vec3 best_spot{};

        const float long_offsets[5] = {
            -deck_len * 0.22f,
            0.0f,
            -deck_len * 0.10f,
            deck_len * 0.10f,
            deck_len * 0.22f
        };
        const float lat_offsets[5] = { 0.0f, -3.5f, 3.5f, -7.0f, 7.0f };

        auto eval_spot = [&](float sx_p, float sz_p, float& out_q, Vec3& out_pt) -> bool {
            if (std::abs(sx_p) > half_x || std::abs(sz_p) > half_z) return false;
            float sy_p = 0.0f;
            if (!SampleWalkableSurface(sx_p, sz_p, cy + 1.5f, 1.5f, sy_p)) return false;
            const float ty = has_terrain ? sample_terrain_exact_local(terrain, sx_p, sz_p) : 0.0f;
            if (sy_p <= water_y + 3.2f || sy_p <= ty + 2.2f) return false;

            // Measure flat runway/deck footprint clearance around candidate point
            int wide_ok = 0;
            const float probe_l[4] = { 5.0f, -5.0f, 0.0f, 0.0f };
            const float probe_r[4] = { 0.0f, 0.0f, 3.2f, -3.2f };
            for (int p = 0; p < 4; ++p) {
                const float px = sx_p + long_dir.x * probe_l[p] + lat_dir.x * probe_r[p];
                const float pz = sz_p + long_dir.z * probe_l[p] + lat_dir.z * probe_r[p];
                float py = 0.0f;
                if (SampleWalkableSurface(px, pz, sy_p + 0.8f, 0.8f, py) && std::abs(py - sy_p) <= 0.85f) {
                    ++wide_ok;
                }
            }

            // Also check runway ahead (12m forward) so jet has clear takeoff deck in front!
            float ahead_y = 0.0f;
            const bool ahead_ok = SampleWalkableSurface(
                sx_p + long_dir.x * 12.0f, sz_p + long_dir.z * 12.0f,
                sy_p + 1.0f, 1.0f, ahead_y) && std::abs(ahead_y - sy_p) <= 1.1f;

            // Check no OBB wall obstruction (e.g. carrier island superstructure!)
            Vec3 obb_probe{ sx_p, sy_p + 0.6f, sz_p };
            const bool wall_blocked = ResolveCircleXZ(obb_probe, 4.0f, 2.8f);

            out_pt = { sx_p, sy_p, sz_p };
            out_q = static_cast<float>(wide_ok) * 2.0f +
                    (ahead_ok ? 3.0f : 0.0f) +
                    (wall_blocked ? 0.0f : 6.0f);
            return true;
        };

        for (float loff : long_offsets) {
            for (float latoff : lat_offsets) {
                const float sx_p = cx + long_dir.x * loff + lat_dir.x * latoff;
                const float sz_p = cz + long_dir.z * loff + lat_dir.z * latoff;
                float q = 0.0f;
                Vec3 pt{};
                if (eval_spot(sx_p, sz_p, q, pt) && q > best_spot_q) {
                    best_spot_q = q;
                    best_spot = pt;
                }
            }
        }

        // Fallback: try triangle centroids directly if centroid offset grid missed a curved/L-shaped deck
        if (best_spot_q < 0.0f) {
            const size_t stride = std::max<size_t>(1u, band_tris.size() / 16u);
            for (size_t idx = 0; idx < band_tris.size(); idx += stride) {
                const WalkableTri& wt = walkable_tris_[band_tris[idx]];
                const Vec3 c = (wt.v0 + wt.v1 + wt.v2) * (1.0f / 3.0f);
                float q = 0.0f;
                Vec3 pt{};
                if (eval_spot(c.x, c.z, q, pt) && q > best_spot_q) {
                    best_spot_q = q;
                    best_spot = pt;
                }
            }
        }

        if (best_spot_q < 0.0f) continue;

        float score = static_cast<float>(sum_a);
        if (over_water_a > sum_a * 0.35) score *= 2.2f;
        if (info.is_carrier_hint) score *= 4.0f;
        else if (info.is_bridge_hint) score *= 2.0f;
        if (best_spot.y > water_y + 6.0f) score *= 1.35f;
        score *= (0.5f + 0.1f * best_spot_q);

        if (score > best_score) {
            best_score = score;
            best_pos = best_spot;
            best_yaw = std::atan2(long_dir.x, long_dir.z);
            found_any = true;
        }
    }

    if (found_any) {
        out_pos = best_pos;
        out_yaw = best_yaw;
    }
    return found_any;
}

bool StaticCollider::ResolveCircleXZ(Vec3& pos, float radius, float entity_height) const {
    const bool has_obbs = !obbs_.empty() && !cell_offsets_.empty();
    const bool has_dynamic_obbs = !dynamic_mcom_obbs_.empty();
    const bool has_carrier_walls = !carrier_wall_tris_.empty() && !carrier_wall_cell_offsets_.empty();
    if (!has_obbs && !has_dynamic_obbs && !has_carrier_walls) {
        return false;
    }

    bool any_pushed = false;
    const float half_h = entity_height * 0.5f;
    const float r2 = radius * radius;
    const int max_iters = has_carrier_walls ? 3 : 2;

    // 2-3 solver passes smoothly resolve corner intersections against adjacent buildings & carrier bulkheads
    for (int iter = 0; iter < max_iters; ++iter) {
        bool pushed_this_pass = false;

        const int x0 = cell_x(pos.x - radius);
        const int x1 = cell_x(pos.x + radius);
        const int z0 = cell_z(pos.z - radius);
        const int z1 = cell_z(pos.z + radius);
        const bool single_cell = (x0 == x1 && z0 == z1);

        if (has_obbs) {
            uint32_t seen_obbs[64];
            uint32_t seen_obb_count = 0u;
            std::vector<uint32_t> seen_obbs_overflow;

            for (int cz = z0; cz <= z1; ++cz) {
                const uint32_t row = static_cast<uint32_t>(cz * grid_dim_);
                for (int cx = x0; cx <= x1; ++cx) {
                    const uint32_t cell = row + static_cast<uint32_t>(cx);
                    const uint32_t beg = cell_offsets_[cell];
                    const uint32_t end = cell_offsets_[cell + 1u];

                    for (uint32_t idx = beg; idx < end; ++idx) {
                        const uint32_t oi = cell_obbs_[idx];
                        const StaticOBB& obb = obbs_[oi];
                        if (is_gone(obb)) continue;

                        // Fast Y + 2D circle-vs-AABB pre-reject before dedup & local-frame math
                        if (pos.y + entity_height <= obb.aabb_min.y + 0.12f) continue;
                        if (pos.y + 0.45f >= obb.aabb_max.y) continue;
                        const float cl_aabb_x = clamp_val(pos.x, obb.aabb_min.x, obb.aabb_max.x);
                        const float cl_aabb_z = clamp_val(pos.z, obb.aabb_min.z, obb.aabb_max.z);
                        const float aabb_dx = pos.x - cl_aabb_x;
                        const float aabb_dz = pos.z - cl_aabb_z;
                        if (aabb_dx * aabb_dx + aabb_dz * aabb_dz >= r2) continue;

                        if (!single_cell) {
                            bool dup = false;
                            for (uint32_t s = 0u; s < seen_obb_count; ++s) {
                                if (seen_obbs[s] == oi) {
                                    dup = true;
                                    break;
                                }
                            }
                            if (!dup && !seen_obbs_overflow.empty()) {
                                for (const uint32_t s_oi : seen_obbs_overflow) {
                                    if (s_oi == oi) {
                                        dup = true;
                                        break;
                                    }
                                }
                            }
                            if (dup) continue;
                            if (seen_obb_count < 64u) {
                                seen_obbs[seen_obb_count++] = oi;
                            } else {
                                seen_obbs_overflow.push_back(oi);
                            }
                        }

                        // Transform entity midpoint into OBB local frame
                        const Vec3 mid = { pos.x, pos.y + half_h, pos.z };
                        const Vec3 d = mid - obb.center;
                        const float lx = dot(d, obb.axis_x);
                        const float ly = dot(d, obb.axis_y);
                        const float lz = dot(d, obb.axis_z);

                        // Local Y vertical span test
                        if (ly + half_h <= -obb.half_extents.y + 0.12f) continue;
                        if (ly - half_h + 0.45f >= obb.half_extents.y) continue;

                        const float hx = obb.half_extents.x;
                        const float hz = obb.half_extents.z;

                        const float clx = clamp_val(lx, -hx, hx);
                        const float clz = clamp_val(lz, -hz, hz);
                        const float dx = lx - clx;
                        const float dz = lz - clz;
                        const float dist2 = dx * dx + dz * dz;

                        if (dist2 >= r2) {
                            continue;
                        }

                        Vec3 world_push{};
                        if (dist2 > 1e-8f) {
                            const float dist = std::sqrt(dist2);
                            const float pen = (radius - dist) + 0.005f;
                            const float inv_d = 1.0f / dist;
                            world_push = (obb.axis_x * (dx * inv_d) + obb.axis_z * (dz * inv_d)) * pen;
                        } else {
                            // Entity center is inside the OBB: push out along shallowest horizontal face
                            const float pen_x = hx - std::abs(lx);
                            const float pen_z = hz - std::abs(lz);
                            if (pen_x < pen_z) {
                                const float sign = (lx >= 0.0f) ? 1.0f : -1.0f;
                                world_push = obb.axis_x * (sign * (pen_x + radius + 0.005f));
                            } else {
                                const float sign = (lz >= 0.0f) ? 1.0f : -1.0f;
                                world_push = obb.axis_z * (sign * (pen_z + radius + 0.005f));
                            }
                        }

                        // Keep push purely horizontal (terrain grounding handles Y)
                        pos.x += world_push.x;
                        pos.z += world_push.z;
                        pushed_this_pass = true;
                        any_pushed = true;
                    }
                }
            }
        }

        if (has_dynamic_obbs) {
            for (const StaticOBB& obb : dynamic_mcom_obbs_) {
                if (pos.y + entity_height <= obb.aabb_min.y + 0.12f) continue;
                if (pos.y + 0.45f >= obb.aabb_max.y) continue;
                const float cl_aabb_x = clamp_val(pos.x, obb.aabb_min.x, obb.aabb_max.x);
                const float cl_aabb_z = clamp_val(pos.z, obb.aabb_min.z, obb.aabb_max.z);
                const float aabb_dx = pos.x - cl_aabb_x;
                const float aabb_dz = pos.z - cl_aabb_z;
                if (aabb_dx * aabb_dx + aabb_dz * aabb_dz >= r2) continue;

                const Vec3 mid = { pos.x, pos.y + half_h, pos.z };
                const Vec3 d = mid - obb.center;
                const float lx = dot(d, obb.axis_x);
                const float ly = dot(d, obb.axis_y);
                const float lz = dot(d, obb.axis_z);

                if (ly + half_h <= -obb.half_extents.y + 0.12f) continue;
                if (ly - half_h + 0.45f >= obb.half_extents.y) continue;

                const float hx = obb.half_extents.x;
                const float hz = obb.half_extents.z;

                const float clx = clamp_val(lx, -hx, hx);
                const float clz = clamp_val(lz, -hz, hz);
                const float dx = lx - clx;
                const float dz = lz - clz;
                const float dist2 = dx * dx + dz * dz;

                if (dist2 >= r2) {
                    continue;
                }

                Vec3 world_push{};
                if (dist2 > 1e-8f) {
                    const float dist = std::sqrt(dist2);
                    const float pen = (radius - dist) + 0.005f;
                    const float inv_d = 1.0f / dist;
                    world_push = (obb.axis_x * (dx * inv_d) + obb.axis_z * (dz * inv_d)) * pen;
                } else {
                    const float pen_x = hx - std::abs(lx);
                    const float pen_z = hz - std::abs(lz);
                    if (pen_x < pen_z) {
                        const float sign = (lx >= 0.0f) ? 1.0f : -1.0f;
                        world_push = obb.axis_x * (sign * (pen_x + radius + 0.005f));
                    } else {
                        const float sign = (lz >= 0.0f) ? 1.0f : -1.0f;
                        world_push = obb.axis_z * (sign * (pen_z + radius + 0.005f));
                    }
                }

                pos.x += world_push.x;
                pos.z += world_push.z;
                pushed_this_pass = true;
                any_pushed = true;
            }
        }

        // Sprint 28: Exact triangle-level carrier bulkhead, corridor & stairwell railing collision!
        // Bottom clearance +0.35m ensures stair risers NEVER block climbing while waist/chest/head
        // bulkheads & stairwell rails hold the player solidly inside corridors & stairwells!
        if (has_carrier_walls) {
            const float y_lo = pos.y + 0.35f;
            const float y_hi = pos.y + std::max(entity_height - 0.05f, 0.45f);
            uint32_t seen_tris[256];
            uint32_t seen_tri_count = 0u;
            std::vector<uint32_t> seen_tris_overflow;

            for (int cz = z0; cz <= z1; ++cz) {
                const uint32_t row = static_cast<uint32_t>(cz * grid_dim_);
                for (int cx = x0; cx <= x1; ++cx) {
                    const uint32_t cell = row + static_cast<uint32_t>(cx);
                    const uint32_t beg = carrier_wall_cell_offsets_[cell];
                    const uint32_t end = carrier_wall_cell_offsets_[cell + 1u];
                    if (beg == end) continue;

                    for (uint32_t idx = beg; idx < end; ++idx) {
                        const uint32_t ti = carrier_wall_cell_tris_[idx];
                        if (!single_cell) {
                            bool dup = false;
                            for (uint32_t s = 0u; s < seen_tri_count; ++s) {
                                if (seen_tris[s] == ti) {
                                    dup = true;
                                    break;
                                }
                            }
                            if (!dup && !seen_tris_overflow.empty()) {
                                for (const uint32_t s_ti : seen_tris_overflow) {
                                    if (s_ti == ti) {
                                        dup = true;
                                        break;
                                    }
                                }
                            }
                            if (dup) continue;
                            if (seen_tri_count < 256u) {
                                seen_tris[seen_tri_count++] = ti;
                            } else {
                                seen_tris_overflow.push_back(ti);
                            }
                        }

                        const CarrierWallTri& tri = carrier_wall_tris_[ti];
                        if (is_gone(tri)) continue;
                        if (tri.placement_idx < stair_placement_flags_.size() &&
                            stair_placement_flags_[tri.placement_idx] != 0u &&
                            tri.max_y <= pos.y + 0.62f &&
                            (tri.max_y - tri.min_y) <= 0.65f) {
                            continue;
                        }
                        if (pos.x + radius < tri.min_x || pos.x - radius > tri.max_x) continue;
                        if (pos.z + radius < tri.min_z || pos.z - radius > tri.max_z) continue;
                        if (tri.max_y <= y_lo || tri.min_y >= y_hi) continue;

                        Vec3 poly[8];
                        const int n_poly = clip_tri_to_y_band(tri.v0, tri.v1, tri.v2, y_lo, y_hi, poly);
                        if (n_poly < 3) continue;

                        // Find closest point in XZ on the clipped wall cross-section polygon
                        float best_d2 = 1e30f;
                        float best_cx = poly[0].x;
                        float best_cz = poly[0].z;
                        for (int k = 0; k < n_poly; ++k) {
                            const Vec3& pa = poly[k];
                            const Vec3& pb = poly[(k + 1) % n_poly];
                            const float ex = pb.x - pa.x;
                            const float ez = pb.z - pa.z;
                            const float el2 = ex * ex + ez * ez;
                            float t = 0.0f;
                            if (el2 > 1e-8f) {
                                t = clamp_val(((pos.x - pa.x) * ex + (pos.z - pa.z) * ez) / el2, 0.0f, 1.0f);
                            }
                            const float qx = pa.x + ex * t;
                            const float qz = pa.z + ez * t;
                            const float dx = pos.x - qx;
                            const float dz = pos.z - qz;
                            const float d2 = dx * dx + dz * dz;
                            if (d2 < best_d2) {
                                best_d2 = d2;
                                best_cx = qx;
                                best_cz = qz;
                            }
                        }

                        if (best_d2 >= r2) {
                            continue;
                        }

                        if (best_d2 > 1e-8f) {
                            const float dist = std::sqrt(best_d2);
                            const float pen = (radius - dist) + 0.004f;
                            const float inv_d = 1.0f / dist;
                            pos.x += (pos.x - best_cx) * inv_d * pen;
                            pos.z += (pos.z - best_cz) * inv_d * pen;
                        } else {
                            // Player center sits exactly on the wall plane: push along horizontal face normal
                            float nx = tri.normal.x;
                            float nz = tri.normal.z;
                            const float nlen2 = nx * nx + nz * nz;
                            if (nlen2 > 1e-6f) {
                                const float inv_n = 1.0f / std::sqrt(nlen2);
                                nx *= inv_n;
                                nz *= inv_n;
                            } else {
                                nx = 1.0f;
                                nz = 0.0f;
                            }
                            const float pen = radius + 0.004f;
                            pos.x += nx * pen;
                            pos.z += nz * pen;
                        }
                        pushed_this_pass = true;
                        any_pushed = true;
                    }
                }
            }
        }

        if (!pushed_this_pass) break;
    }

    return any_pushed;
}

bool StaticCollider::RayIntersectOBB(
    const StaticOBB& obb,
    const Vec3& orig,
    const Vec3& seg,
    float max_t,
    float& out_t,
    Vec3& out_normal)
{
    const Vec3 rel = orig - obb.center;
    const Vec3 axes[3] = { obb.axis_x, obb.axis_y, obb.axis_z };
    const float ext[3] = { obb.half_extents.x, obb.half_extents.y, obb.half_extents.z };

    float t_min = 0.0f;
    float t_max = max_t;
    int hit_axis = -1;
    float hit_sign = 1.0f;

    for (int a = 0; a < 3; ++a) {
        const float o = dot(rel, axes[a]);
        const float d = dot(seg, axes[a]);
        const float e = ext[a];

        if (std::abs(d) < 1e-7f) {
            if (o < -e || o > e) return false;
        } else {
            const float inv_d = 1.0f / d;
            float t0 = (-e - o) * inv_d;
            float t1 = (e - o) * inv_d;
            float s = -1.0f;
            if (t0 > t1) {
                std::swap(t0, t1);
                s = 1.0f;
            }
            if (t0 > t_min) {
                t_min = t0;
                hit_axis = a;
                hit_sign = s;
            }
            if (t1 < t_max) {
                t_max = t1;
            }
            if (t_min > t_max) {
                return false;
            }
        }
    }

    if (t_min < 0.0f || t_min > max_t) {
        return false;
    }

    out_t = t_min;
    if (hit_axis >= 0) {
        out_normal = axes[hit_axis] * hit_sign;
    } else {
        // Segment started inside OBB: normal points opposite segment direction
        out_normal = normalize(-seg, {0.0f, 1.0f, 0.0f});
    }
    return true;
}

bool StaticCollider::RayIntersectsOBBBool(
    const StaticOBB& obb,
    const Vec3& orig,
    const Vec3& seg,
    float min_t,
    float max_t)
{
    const Vec3 rel = orig - obb.center;
    float t_min = 0.0f;
    float t_max = max_t;

    {
        const float o = dot(rel, obb.axis_x);
        const float d = dot(seg, obb.axis_x);
        const float e = obb.half_extents.x;
        if (std::abs(d) < 1e-7f) {
            if (o < -e || o > e) return false;
        } else {
            const float inv_d = 1.0f / d;
            float t0 = (-e - o) * inv_d;
            float t1 = (e - o) * inv_d;
            if (t0 > t1) std::swap(t0, t1);
            t_min = (t0 > t_min) ? t0 : t_min;
            t_max = (t1 < t_max) ? t1 : t_max;
            if (t_min > t_max) return false;
        }
    }
    {
        const float o = dot(rel, obb.axis_y);
        const float d = dot(seg, obb.axis_y);
        const float e = obb.half_extents.y;
        if (std::abs(d) < 1e-7f) {
            if (o < -e || o > e) return false;
        } else {
            const float inv_d = 1.0f / d;
            float t0 = (-e - o) * inv_d;
            float t1 = (e - o) * inv_d;
            if (t0 > t1) std::swap(t0, t1);
            t_min = (t0 > t_min) ? t0 : t_min;
            t_max = (t1 < t_max) ? t1 : t_max;
            if (t_min > t_max) return false;
        }
    }
    {
        const float o = dot(rel, obb.axis_z);
        const float d = dot(seg, obb.axis_z);
        const float e = obb.half_extents.z;
        if (std::abs(d) < 1e-7f) {
            if (o < -e || o > e) return false;
        } else {
            const float inv_d = 1.0f / d;
            float t0 = (-e - o) * inv_d;
            float t1 = (e - o) * inv_d;
            if (t0 > t1) std::swap(t0, t1);
            t_min = (t0 > t_min) ? t0 : t_min;
            t_max = (t1 < t_max) ? t1 : t_max;
            if (t_min > t_max) return false;
        }
    }

    // If the ray originates strictly outside the box (t_min > 1e-4f) and enters/exits across
    // the occlusion interval (t_max > min_t && t_min <= max_t), it genuinely passes through solid geometry
    // (critical for sticky C4 planted 4cm off a cover wall face!).
    if (t_min > 1e-4f) {
        return (t_max > min_t && t_min <= max_t);
    }
    return (t_min > min_t && t_min <= max_t);
}

bool StaticCollider::RayIntersectTri(
    const Vec3& v0,
    const Vec3& v1,
    const Vec3& v2,
    const Vec3& orig,
    const Vec3& seg,
    float max_t,
    float& out_t,
    Vec3& out_normal)
{
    const Vec3 e1 = v1 - v0;
    const Vec3 e2 = v2 - v0;
    const Vec3 pvec = cross(seg, e2);
    const float det = dot(e1, pvec);
    if (std::abs(det) < 1e-7f) {
        return false;
    }
    const float inv_det = 1.0f / det;
    const Vec3 tvec = orig - v0;
    const float u = dot(tvec, pvec) * inv_det;
    if (u < -1e-4f || u > 1.0001f) {
        return false;
    }
    const Vec3 qvec = cross(tvec, e1);
    const float v = dot(seg, qvec) * inv_det;
    if (v < -1e-4f || (u + v) > 1.0001f) {
        return false;
    }
    const float t = dot(e2, qvec) * inv_det;
    if (t < 0.0f || t > max_t) {
        return false;
    }
    out_t = t;
    Vec3 n = normalize(cross(e1, e2), { 0.0f, 1.0f, 0.0f });
    if (dot(n, seg) > 0.0f) {
        n = -n;
    }
    out_normal = n;
    return true;
}

bool StaticCollider::RaycastSegment(const Vec3& a, const Vec3& b, Vec3& out_hit_pos, Vec3& out_normal) const {
    float t = 0.0f;
    if (!RaycastSegment(a, b, t, out_normal)) {
        return false;
    }
    out_hit_pos = lerp(a, b, t);
    return true;
}

bool StaticCollider::RaycastSegment(const Vec3& a, const Vec3& b, float& out_t, Vec3& out_normal) const {
    return RaycastSegment(a, b, out_t, out_normal, nullptr);
}

bool StaticCollider::RaycastSegment(const Vec3& a, const Vec3& b, float& out_t, Vec3& out_normal, int32_t* out_placement_idx) const {
    if (out_placement_idx) {
        *out_placement_idx = -1;
    }
    const bool has_obbs = !obbs_.empty() && !cell_offsets_.empty();
    const bool has_dynamic_obbs = !dynamic_mcom_obbs_.empty();
    const bool has_carrier_walls = !carrier_wall_tris_.empty() && !carrier_wall_cell_offsets_.empty();
    const bool has_walkable = !walkable_tris_.empty() && !walk_cell_offsets_.empty();
    const bool has_ceilings = !ceiling_tris_.empty() && !ceiling_cell_offsets_.empty();
    if (!has_obbs && !has_dynamic_obbs && !has_carrier_walls && !has_walkable && !has_ceilings) {
        return false;
    }

    const Vec3 seg = b - a;
    const float seg_min_x = std::min(a.x, b.x);
    const float seg_max_x = std::max(a.x, b.x);
    const float seg_min_y = std::min(a.y, b.y);
    const float seg_max_y = std::max(a.y, b.y);
    const float seg_min_z = std::min(a.z, b.z);
    const float seg_max_z = std::max(a.z, b.z);

    float best_t = 1.0f;
    Vec3 best_n = {0.0f, 1.0f, 0.0f};
    int32_t best_pidx = -1;
    bool hit = false;

    if (has_dynamic_obbs) {
        for (const StaticOBB& obb : dynamic_mcom_obbs_) {
            if (seg_max_y < obb.aabb_min.y || seg_min_y > obb.aabb_max.y ||
                seg_max_x < obb.aabb_min.x || seg_min_x > obb.aabb_max.x ||
                seg_max_z < obb.aabb_min.z || seg_min_z > obb.aabb_max.z) continue;
            float t = 0.0f;
            Vec3 n{};
            if (RayIntersectOBB(obb, a, seg, best_t, t, n)) {
                if (t < best_t || (!hit && t <= best_t)) {
                    best_t = t;
                    best_n = n;
                    best_pidx = -1;
                    hit = true;
                }
            }
        }
    }

    if (has_obbs || has_carrier_walls || has_walkable || has_ceilings) {
        int cx = cell_x(a.x);
        int cz = cell_z(a.z);
        const int end_cx = cell_x(b.x);
        const int end_cz = cell_z(b.z);
        const bool multi_cell = (cx != end_cx || cz != end_cz);
        uint32_t seen_obbs[16]{};
        uint32_t seen_obb_count = 0u;

    auto test_cell = [&](int cell_cx, int cell_cz) {
        const uint32_t cell = static_cast<uint32_t>(cell_cz * grid_dim_ + cell_cx);
        if (has_obbs) {
            const uint32_t beg = cell_offsets_[cell];
            const uint32_t end = cell_offsets_[cell + 1u];
            for (uint32_t idx = beg; idx < end; ++idx) {
                const uint32_t oi = cell_obbs_[idx];
                const StaticOBB& obb = obbs_[oi];
                if (lets_pass(obb)) continue;
                if (seg_max_y < obb.aabb_min.y || seg_min_y > obb.aabb_max.y ||
                    seg_max_x < obb.aabb_min.x || seg_min_x > obb.aabb_max.x ||
                    seg_max_z < obb.aabb_min.z || seg_min_z > obb.aabb_max.z) continue;
                if (multi_cell) {
                    bool dup = false;
                    for (uint32_t s = 0; s < seen_obb_count; ++s) {
                        if (seen_obbs[s] == oi) {
                            dup = true;
                            break;
                        }
                    }
                    if (dup) continue;
                    if (seen_obb_count < 16u) seen_obbs[seen_obb_count++] = oi;
                }
                float t = 0.0f;
                Vec3 n{};
                if (RayIntersectOBB(obb, a, seg, best_t, t, n)) {
                    if (t < best_t || (!hit && t <= best_t)) {
                        best_t = t;
                        best_n = n;
                        best_pidx = static_cast<int32_t>(obb.placement_idx);
                        hit = true;
                    }
                }
            }
        }
        if (has_carrier_walls) {
            const uint32_t beg = carrier_wall_cell_offsets_[cell];
            const uint32_t end = carrier_wall_cell_offsets_[cell + 1u];
            for (uint32_t idx = beg; idx < end; ++idx) {
                const CarrierWallTri& tri = carrier_wall_tris_[carrier_wall_cell_tris_[idx]];
                if (lets_pass(tri)) continue;
                if (seg_max_y < tri.min_y || seg_min_y > tri.max_y) continue;
                if (seg_max_x < tri.min_x || seg_min_x > tri.max_x) continue;
                if (seg_max_z < tri.min_z || seg_min_z > tri.max_z) continue;
                float t = 0.0f;
                Vec3 n{};
                if (RayIntersectTri(tri.v0, tri.v1, tri.v2, a, seg, best_t, t, n)) {
                    if (t < best_t || (!hit && t <= best_t)) {
                        best_t = t;
                        best_n = n;
                        best_pidx = static_cast<int32_t>(tri.placement_idx);
                        hit = true;
                    }
                }
            }
        }
        if (has_walkable) {
            const uint32_t beg = walk_cell_offsets_[cell];
            const uint32_t end = walk_cell_offsets_[cell + 1u];
            for (uint32_t idx = beg; idx < end; ++idx) {
                const WalkableTri& tri = walkable_tris_[walk_cell_tris_[idx]];
                if (lets_pass(tri)) continue;
                if (seg_max_y < tri.min_y || seg_min_y > tri.max_y) continue;
                if (seg_max_x < tri.min_x || seg_min_x > tri.max_x) continue;
                if (seg_max_z < tri.min_z || seg_min_z > tri.max_z) continue;
                float t = 0.0f;
                Vec3 n{};
                if (RayIntersectTri(tri.v0, tri.v1, tri.v2, a, seg, best_t, t, n)) {
                    if (t < best_t || (!hit && t <= best_t)) {
                        best_t = t;
                        best_n = n;
                        best_pidx = static_cast<int32_t>(tri.placement_idx);
                        hit = true;
                    }
                }
            }
        }
        if (has_ceilings) {
            const uint32_t beg = ceiling_cell_offsets_[cell];
            const uint32_t end = ceiling_cell_offsets_[cell + 1u];
            for (uint32_t idx = beg; idx < end; ++idx) {
                const CeilingTri& tri = ceiling_tris_[ceiling_cell_tris_[idx]];
                if (lets_pass(tri)) continue;
                if (seg_max_y < tri.min_y || seg_min_y > tri.max_y) continue;
                if (seg_max_x < tri.min_x || seg_min_x > tri.max_x) continue;
                if (seg_max_z < tri.min_z || seg_min_z > tri.max_z) continue;
                float t = 0.0f;
                Vec3 n{};
                if (RayIntersectTri(tri.v0, tri.v1, tri.v2, a, seg, best_t, t, n)) {
                    if (t < best_t || (!hit && t <= best_t)) {
                        best_t = t;
                        best_n = n;
                        best_pidx = static_cast<int32_t>(tri.placement_idx);
                        hit = true;
                    }
                }
            }
        }
    };

    test_cell(cx, cz);

    if (multi_cell) {
        const int step_x = (seg.x > 0.0f) ? 1 : ((seg.x < 0.0f) ? -1 : 0);
        const int step_z = (seg.z > 0.0f) ? 1 : ((seg.z < 0.0f) ? -1 : 0);

        float t_max_x = 1e30f;
        float t_delta_x = 1e30f;
        if (step_x != 0) {
            const float next_bx = min_x_ + static_cast<float>(cx + (step_x > 0 ? 1 : 0)) * cell_w_;
            t_max_x = (next_bx - a.x) / seg.x;
            t_delta_x = (cell_w_ * static_cast<float>(step_x)) / seg.x;
        }

        float t_max_z = 1e30f;
        float t_delta_z = 1e30f;
        if (step_z != 0) {
            const float next_bz = min_z_ + static_cast<float>(cz + (step_z > 0 ? 1 : 0)) * cell_d_;
            t_max_z = (next_bz - a.z) / seg.z;
            t_delta_z = (cell_d_ * static_cast<float>(step_z)) / seg.z;
        }

        // Bounded DDA walk across at most 2 * grid_dim_ cells
        for (int step = 0; step < grid_dim_ * 2; ++step) {
            if (cx == end_cx && cz == end_cz) break;

            float next_t = 0.0f;
            if (t_max_x < t_max_z) {
                next_t = t_max_x;
                t_max_x += t_delta_x;
                cx += step_x;
            } else {
                next_t = t_max_z;
                t_max_z += t_delta_z;
                cz += step_z;
            }

            if (next_t > best_t) break;
            if (cx < 0 || cx >= grid_dim_ || cz < 0 || cz >= grid_dim_) break;

            test_cell(cx, cz);
        }
    }
    }

    if (hit) {
        out_t = best_t;
        out_normal = best_n;
        if (out_placement_idx) {
            *out_placement_idx = best_pidx;
        }
    }
    return hit;
}

bool StaticCollider::CrossesSoldierWall(const Vec3& a, const Vec3& b) const {
    if (!soldier_walls_) return false;
    const Vec3 seg = b - a;
    const int x0 = cell_x(std::min(a.x, b.x)), x1 = cell_x(std::max(a.x, b.x));
    const int z0 = cell_z(std::min(a.z, b.z)), z1 = cell_z(std::max(a.z, b.z));
    for (int cz = z0; cz <= z1; ++cz) {
        for (int cx = x0; cx <= x1; ++cx) {
            const uint32_t cell = static_cast<uint32_t>(cz * grid_dim_ + cx);
            if (!cell_offsets_.empty()) {
                for (uint32_t k = cell_offsets_[cell]; k < cell_offsets_[cell + 1u]; ++k) {
                    const StaticOBB& box = obbs_[cell_obbs_[k]];
                    if (box.soldiers_only && !is_gone(box) && RayIntersectsOBBBool(box, a, seg, 0.0f, 1.0f)) return true;
                }
            }
            if (!carrier_wall_cell_offsets_.empty()) {
                for (uint32_t k = carrier_wall_cell_offsets_[cell]; k < carrier_wall_cell_offsets_[cell + 1u]; ++k) {
                    const CarrierWallTri& tri = carrier_wall_tris_[carrier_wall_cell_tris_[k]];
                    float t = 0.0f;
                    Vec3 n{};
                    if (tri.soldiers_only && !is_gone(tri) && RayIntersectTri(tri.v0, tri.v1, tri.v2, a, seg, 1.0f, t, n)) return true;
                }
            }
        }
    }
    return false;
}

bool StaticCollider::HasLineOfSight(const Vec3& a, const Vec3& b) const {
    const bool has_obbs = !obbs_.empty() && !cell_offsets_.empty();
    const bool has_dynamic_obbs = !dynamic_mcom_obbs_.empty();
    const bool has_carrier_walls = !carrier_wall_tris_.empty() && !carrier_wall_cell_offsets_.empty();
    const bool has_ceilings = !ceiling_tris_.empty() && !ceiling_cell_offsets_.empty();
    if (!has_obbs && !has_dynamic_obbs && !has_carrier_walls && !has_ceilings) {
        return true;
    }

    const Vec3 seg = b - a;
    const float seg_len = length(seg);
    if (seg_len < 1e-4f) {
        return true;
    }
    const float eps = clamp_val(0.05f / std::max(seg_len, 0.1f), 1e-5f, 0.05f);
    const float max_t = 1.0f - eps;
    const float seg_min_x = std::min(a.x, b.x);
    const float seg_max_x = std::max(a.x, b.x);
    const float seg_min_y = std::min(a.y, b.y);
    const float seg_max_y = std::max(a.y, b.y);
    const float seg_min_z = std::min(a.z, b.z);
    const float seg_max_z = std::max(a.z, b.z);

    if (has_dynamic_obbs) {
        for (const StaticOBB& obb : dynamic_mcom_obbs_) {
            if (seg_max_y < obb.aabb_min.y || seg_min_y > obb.aabb_max.y ||
                seg_max_x < obb.aabb_min.x || seg_min_x > obb.aabb_max.x ||
                seg_max_z < obb.aabb_min.z || seg_min_z > obb.aabb_max.z) continue;
            if (RayIntersectsOBBBool(obb, a, seg, eps, max_t)) {
                return false;
            }
        }
    }

    if (has_obbs || has_carrier_walls || has_ceilings) {
    int cx = cell_x(a.x);
    int cz = cell_z(a.z);
    const int end_cx = cell_x(b.x);
    const int end_cz = cell_z(b.z);
    const bool multi_cell = (cx != end_cx || cz != end_cz);
    uint32_t seen_obbs[16]{};
    uint32_t seen_obb_count = 0u;

    auto cell_blocks = [&](int cell_cx, int cell_cz) -> bool {
        const uint32_t cell = static_cast<uint32_t>(cell_cz * grid_dim_ + cell_cx);
        if (has_obbs) {
            const uint32_t beg = cell_offsets_[cell];
            const uint32_t end = cell_offsets_[cell + 1u];
            for (uint32_t idx = beg; idx < end; ++idx) {
                const uint32_t oi = cell_obbs_[idx];
                const StaticOBB& obb = obbs_[oi];
                if (lets_pass(obb)) continue;
                if (seg_max_y < obb.aabb_min.y || seg_min_y > obb.aabb_max.y ||
                    seg_max_x < obb.aabb_min.x || seg_min_x > obb.aabb_max.x ||
                    seg_max_z < obb.aabb_min.z || seg_min_z > obb.aabb_max.z) continue;
                if (multi_cell) {
                    bool dup = false;
                    for (uint32_t s = 0; s < seen_obb_count; ++s) {
                        if (seen_obbs[s] == oi) {
                            dup = true;
                            break;
                        }
                    }
                    if (dup) continue;
                    if (seen_obb_count < 16u) seen_obbs[seen_obb_count++] = oi;
                }
                if (RayIntersectsOBBBool(obb, a, seg, eps, max_t)) {
                    return true;
                }
            }
        }
        if (has_carrier_walls) {
            const uint32_t beg = carrier_wall_cell_offsets_[cell];
            const uint32_t end = carrier_wall_cell_offsets_[cell + 1u];
            for (uint32_t idx = beg; idx < end; ++idx) {
                const CarrierWallTri& tri = carrier_wall_tris_[carrier_wall_cell_tris_[idx]];
                if (lets_pass(tri)) continue;
                if (seg_max_y < tri.min_y || seg_min_y > tri.max_y) continue;
                if (seg_max_x < tri.min_x || seg_min_x > tri.max_x) continue;
                if (seg_max_z < tri.min_z || seg_min_z > tri.max_z) continue;
                float t = 0.0f;
                Vec3 n{};
                if (RayIntersectTri(tri.v0, tri.v1, tri.v2, a, seg, max_t, t, n)) {
                    if (t > eps) {
                        return true;
                    }
                }
            }
        }
        if (has_ceilings) {
            const uint32_t beg = ceiling_cell_offsets_[cell];
            const uint32_t end = ceiling_cell_offsets_[cell + 1u];
            for (uint32_t idx = beg; idx < end; ++idx) {
                const CeilingTri& tri = ceiling_tris_[ceiling_cell_tris_[idx]];
                if (lets_pass(tri)) continue;
                if (seg_max_y < tri.min_y || seg_min_y > tri.max_y) continue;
                if (seg_max_x < tri.min_x || seg_min_x > tri.max_x) continue;
                if (seg_max_z < tri.min_z || seg_min_z > tri.max_z) continue;
                float t = 0.0f;
                Vec3 n{};
                if (RayIntersectTri(tri.v0, tri.v1, tri.v2, a, seg, max_t, t, n)) {
                    if (t > eps) {
                        return true;
                    }
                }
            }
        }
        return false;
    };

    if (cell_blocks(cx, cz)) return false;

    if (multi_cell) {
        const int step_x = (seg.x > 0.0f) ? 1 : ((seg.x < 0.0f) ? -1 : 0);
        const int step_z = (seg.z > 0.0f) ? 1 : ((seg.z < 0.0f) ? -1 : 0);

        float t_max_x = 1e30f;
        float t_delta_x = 1e30f;
        if (step_x != 0) {
            const float next_bx = min_x_ + static_cast<float>(cx + (step_x > 0 ? 1 : 0)) * cell_w_;
            t_max_x = (next_bx - a.x) / seg.x;
            t_delta_x = (cell_w_ * static_cast<float>(step_x)) / seg.x;
        }

        float t_max_z = 1e30f;
        float t_delta_z = 1e30f;
        if (step_z != 0) {
            const float next_bz = min_z_ + static_cast<float>(cz + (step_z > 0 ? 1 : 0)) * cell_d_;
            t_max_z = (next_bz - a.z) / seg.z;
            t_delta_z = (cell_d_ * static_cast<float>(step_z)) / seg.z;
        }

        for (int step = 0; step < grid_dim_ * 2; ++step) {
            if (cx == end_cx && cz == end_cz) break;

            float next_t = 0.0f;
            if (t_max_x < t_max_z) {
                next_t = t_max_x;
                t_max_x += t_delta_x;
                cx += step_x;
            } else {
                next_t = t_max_z;
                t_max_z += t_delta_z;
                cz += step_z;
            }

            if (next_t > 1.0f) break;
            if (cx < 0 || cx >= grid_dim_ || cz < 0 || cz >= grid_dim_) break;

            if (cell_blocks(cx, cz)) return false;
        }
    }
    }

    return true;
}

bool StaticCollider::FindBestCover(
    const Vec3& pos,
    const Vec3& threat_pos,
    float search_radius,
    Vec3& out_cover_pos,
    Vec3& out_wall_normal,
    bool& out_low_cover,
    uint32_t seed_salt,
    const std::function<float(const Vec3&)>* crowded) const
{
    if (cover_nodes_.empty() || cover_cell_offsets_.empty() || search_radius <= 0.1f) {
        return false;
    }

    const int x0 = cell_x(pos.x - search_radius);
    const int x1 = cell_x(pos.x + search_radius);
    const int z0 = cell_z(pos.z - search_radius);
    const int z1 = cell_z(pos.z + search_radius);
    const float r2 = search_radius * search_radius;
    const Vec3 threat_eye = { threat_pos.x, threat_pos.y + 1.4f, threat_pos.z };

    bool found = false;
    float best_score = -1e30f;
    uint32_t best_idx = 0u;

    for (int cz = z0; cz <= z1; ++cz) {
        const uint32_t row = static_cast<uint32_t>(cz * grid_dim_);
        for (int cx = x0; cx <= x1; ++cx) {
            const uint32_t cell = row + static_cast<uint32_t>(cx);
            const uint32_t beg = cover_cell_offsets_[cell];
            const uint32_t end = cover_cell_offsets_[cell + 1u];

            for (uint32_t idx = beg; idx < end; ++idx) {
                const uint32_t ni = cover_cell_nodes_[idx];
                const CoverNode& node = cover_nodes_[ni];
                if (is_gone(node)) continue;

                const float dx = node.pos.x - pos.x;
                const float dz = node.pos.z - pos.z;
                const float d2 = dx * dx + dz * dz;
                if (d2 > r2) continue;
                if (std::abs(node.pos.y - pos.y) > 4.5f) continue;

                const float tx = threat_pos.x - node.pos.x;
                const float tz = threat_pos.z - node.pos.z;
                const float td2 = tx * tx + tz * tz;
                if (td2 < 4.0f) continue;

                const float inv_td = 1.0f / std::sqrt(td2);
                const float face_dot = (tx * inv_td) * node.wall_normal.x + (tz * inv_td) * node.wall_normal.z;
                if (face_dot <= 0.32f) continue;

                // Deterministic per-soldier hash jitter so squads fan out across nearby cover spots
                uint32_t h = ni * 747796405u + seed_salt * 2891336453u + 277803737u;
                h = ((h >> ((h >> 28u) + 4u)) ^ h) * 277803737u;
                h = (h >> 22u) ^ h;
                const float jitter_01 = static_cast<float>(h & 0xFFFFu) * (1.0f / 65535.0f);

                const float dist = std::sqrt(d2);
                float score = -dist + face_dot * 4.5f + jitter_01 * 5.5f;
                if (found && score <= best_score) continue;
                if (crowded) { // somebody is there already
                    score -= (*crowded)(node.pos);
                    if (found && score <= best_score) continue;
                    if (score < -100.0f) continue;
                }

                // Verify solid occlusion between crouched/covered eye height and threat
                const Vec3 cover_eye = { node.pos.x, node.pos.y + 1.0f, node.pos.z };
                if (HasLineOfSight(cover_eye, threat_eye)) continue;

                best_score = score;
                best_idx = ni;
                found = true;
            }
        }
    }

    if (found) {
        const CoverNode& best = cover_nodes_[best_idx];
        out_cover_pos = best.pos;
        out_wall_normal = best.wall_normal;
        out_low_cover = (best.low_cover != 0u);
    }
    return found;
}

bool StaticCollider::RaycastGroundAndStations(const Vec3& a, const Vec3& b, float& out_t, Vec3& out_normal, bool& out_station) const {
    bool hit = RaycastTerrainSegment(a, b, 1.0f, out_t, out_normal);
    out_station = false;
    for (const StaticOBB& box : dynamic_mcom_obbs_) {
        float t = 1.0f;
        Vec3 n{};
        if (RayIntersectOBB(box, a, b - a, hit ? out_t : 1.0f, t, n) && (!hit || t < out_t)) {
            hit = true;
            out_t = t;
            out_normal = n;
            out_station = true;
        }
    }
    return hit;
}

bool StaticCollider::RaycastTerrainSegment(
    const Vec3& a,
    const Vec3& b,
    float max_t,
    float& out_t,
    Vec3& out_normal) const
{
    if (!terrain_ || !terrain_->valid() || max_t <= 0.0f) {
        return false;
    }
    if (!is_finite_vec3(a) || !is_finite_vec3(b)) {
        return false;
    }
    if (terrain_->max_height >= terrain_->min_height) {
        const float seg_min_y = std::min(a.y, b.y);
        const float seg_max_y = std::max(a.y, b.y);
        if (seg_min_y > terrain_->max_height + 0.05f || seg_max_y < terrain_->min_height - 0.05f) {
            return false;
        }
    }

    const Vec3 seg = b - a;
    const float half_wx = 0.5f * terrain_->world_size_x;
    const float half_wz = 0.5f * terrain_->world_size_z;
    if (half_wx <= 0.0f || half_wz <= 0.0f) {
        return false;
    }

    float t_enter = 0.0f;
    float t_exit = clamp_val(max_t, 0.0f, 1.0f);
    if (std::abs(seg.x) < 1e-7f) {
        if (a.x < -half_wx || a.x > half_wx) return false;
    } else {
        const float inv_x = 1.0f / seg.x;
        float tx0 = (-half_wx - a.x) * inv_x;
        float tx1 = ( half_wx - a.x) * inv_x;
        if (tx0 > tx1) std::swap(tx0, tx1);
        t_enter = std::max(t_enter, tx0);
        t_exit = std::min(t_exit, tx1);
        if (t_enter > t_exit) return false;
    }
    if (std::abs(seg.z) < 1e-7f) {
        if (a.z < -half_wz || a.z > half_wz) return false;
    } else {
        const float inv_z = 1.0f / seg.z;
        float tz0 = (-half_wz - a.z) * inv_z;
        float tz1 = ( half_wz - a.z) * inv_z;
        if (tz0 > tz1) std::swap(tz0, tz1);
        t_enter = std::max(t_enter, tz0);
        t_exit = std::min(t_exit, tz1);
        if (t_enter > t_exit) return false;
    }

    const uint32_t w = terrain_->width;
    const uint32_t h = terrain_->height;
    const int max_qx = static_cast<int>(w) - 2;
    const int max_qz = static_cast<int>(h) - 2;
    if (max_qx < 0 || max_qz < 0) return false;

    const float cell_x_sz = terrain_->world_size_x / static_cast<float>(w - 1u);
    const float cell_z_sz = terrain_->world_size_z / static_cast<float>(h - 1u);
    const float inv_cell_x = 1.0f / std::max(cell_x_sz, 1e-6f);
    const float inv_cell_z = 1.0f / std::max(cell_z_sz, 1e-6f);

    const Vec3 p_start = a + seg * t_enter;
    const Vec3 p_end = a + seg * t_exit;
    int qx = clamp_val(static_cast<int>(std::floor((p_start.x + half_wx) * inv_cell_x)), 0, max_qx);
    int qz = clamp_val(static_cast<int>(std::floor((p_start.z + half_wz) * inv_cell_z)), 0, max_qz);
    const int end_qx = clamp_val(static_cast<int>(std::floor((p_end.x + half_wx) * inv_cell_x)), 0, max_qx);
    const int end_qz = clamp_val(static_cast<int>(std::floor((p_end.z + half_wz) * inv_cell_z)), 0, max_qz);

    float best_t = t_exit;
    Vec3 best_n = {0.0f, 1.0f, 0.0f};
    bool hit = false;

    auto test_quad = [&](int cx, int cz) {
        const float x0 = -half_wx + static_cast<float>(cx) * cell_x_sz;
        const float x1 = x0 + cell_x_sz;
        const float z0 = -half_wz + static_cast<float>(cz) * cell_z_sz;
        const float z1 = z0 + cell_z_sz;

        const size_t row0 = static_cast<size_t>(cz) * w + static_cast<size_t>(cx);
        const size_t row1 = row0 + w;
        const float h00 = terrain_->heights[row0];
        const float h10 = terrain_->heights[row0 + 1u];
        const float h01 = terrain_->heights[row1];
        const float h11 = terrain_->heights[row1 + 1u];
        if (terrain_->is_open(h00, h10, h01, h11)) return;

        const float min_h = std::min({h00, h10, h01, h11});
        const float max_h = std::max({h00, h10, h01, h11});
        const float y_at_enter = a.y + seg.y * t_enter;
        const float y_at_exit = a.y + seg.y * best_t;
        if (std::max(y_at_enter, y_at_exit) < min_h - 0.05f ||
            std::min(y_at_enter, y_at_exit) > max_h + 0.05f) {
            return;
        }

        const Vec3 v00{ x0, h00, z0 };
        const Vec3 v10{ x1, h10, z0 };
        const Vec3 v01{ x0, h01, z1 };
        const Vec3 v11{ x1, h11, z1 };

        float t = 0.0f;
        Vec3 n{};
        if (RayIntersectTri(v00, v01, v10, a, seg, best_t, t, n)) {
            if (t >= 0.0f && (t < best_t || !hit)) {
                best_t = t;
                best_n = n;
                hit = true;
            }
        }
        if (RayIntersectTri(v11, v10, v01, a, seg, best_t, t, n)) {
            if (t >= 0.0f && (t < best_t || !hit)) {
                best_t = t;
                best_n = n;
                hit = true;
            }
        }
    };

    test_quad(qx, qz);

    if (qx != end_qx || qz != end_qz) {
        const int step_x = (seg.x > 0.0f) ? 1 : ((seg.x < 0.0f) ? -1 : 0);
        const int step_z = (seg.z > 0.0f) ? 1 : ((seg.z < 0.0f) ? -1 : 0);

        float t_max_x = 1e30f;
        float t_delta_x = 1e30f;
        if (step_x != 0) {
            const float next_bx = -half_wx + static_cast<float>(qx + (step_x > 0 ? 1 : 0)) * cell_x_sz;
            t_max_x = (next_bx - a.x) / seg.x;
            t_delta_x = (cell_x_sz * static_cast<float>(step_x)) / seg.x;
        }

        float t_max_z = 1e30f;
        float t_delta_z = 1e30f;
        if (step_z != 0) {
            const float next_bz = -half_wz + static_cast<float>(qz + (step_z > 0 ? 1 : 0)) * cell_z_sz;
            t_max_z = (next_bz - a.z) / seg.z;
            t_delta_z = (cell_z_sz * static_cast<float>(step_z)) / seg.z;
        }

        const int max_steps = static_cast<int>(w + h) * 2;
        for (int step = 0; step < max_steps; ++step) {
            if (qx == end_qx && qz == end_qz) break;

            float next_t = 0.0f;
            if (t_max_x < t_max_z) {
                next_t = t_max_x;
                t_max_x += t_delta_x;
                qx += step_x;
            } else {
                next_t = t_max_z;
                t_max_z += t_delta_z;
                qz += step_z;
            }

            if (next_t > best_t) break;
            if (qx < 0 || qx > max_qx || qz < 0 || qz > max_qz) break;
            test_quad(qx, qz);
        }
    }

    if (hit) {
        out_t = best_t;
        out_normal = best_n;
    }
    return hit;
}

bool StaticCollider::RaycastStaticAndTerrain(
    const Vec3& a,
    const Vec3& b,
    float& out_t,
    Vec3& out_normal,
    int32_t* out_placement_idx,
    bool include_walkable,
    bool include_terrain) const
{
    if (out_placement_idx) {
        *out_placement_idx = -1;
    }
    if (!is_finite_vec3(a) || !is_finite_vec3(b)) {
        return false;
    }

    const bool has_obbs = !obbs_.empty() && !cell_offsets_.empty();
    const bool has_dynamic_obbs = !dynamic_mcom_obbs_.empty();
    const bool has_carrier_walls = !carrier_wall_tris_.empty() && !carrier_wall_cell_offsets_.empty();
    const bool has_walkable = include_walkable && !walkable_tris_.empty() && !walk_cell_offsets_.empty();
    const bool has_ceilings = !ceiling_tris_.empty() && !ceiling_cell_offsets_.empty();
    const bool has_terrain = include_terrain && terrain_ != nullptr && terrain_->valid();
    if (!has_obbs && !has_dynamic_obbs && !has_carrier_walls && !has_walkable && !has_ceilings && !has_terrain) {
        return false;
    }

    float best_t = 1.0f;
    Vec3 best_n = {0.0f, 1.0f, 0.0f};
    int32_t best_pidx = -1;
    bool hit = false;

    if (has_dynamic_obbs) {
        const Vec3 seg = b - a;
        const float seg_min_x = std::min(a.x, b.x);
        const float seg_max_x = std::max(a.x, b.x);
        const float seg_min_y = std::min(a.y, b.y);
        const float seg_max_y = std::max(a.y, b.y);
        const float seg_min_z = std::min(a.z, b.z);
        const float seg_max_z = std::max(a.z, b.z);
        for (const StaticOBB& obb : dynamic_mcom_obbs_) {
            if (seg_max_y < obb.aabb_min.y || seg_min_y > obb.aabb_max.y ||
                seg_max_x < obb.aabb_min.x || seg_min_x > obb.aabb_max.x ||
                seg_max_z < obb.aabb_min.z || seg_min_z > obb.aabb_max.z) continue;
            float t = 0.0f;
            Vec3 n{};
            if (RayIntersectOBB(obb, a, seg, best_t, t, n)) {
                if (t < best_t || (!hit && t <= best_t)) {
                    best_t = t;
                    best_n = n;
                    best_pidx = -1;
                    hit = true;
                }
            }
        }
    }

    if (has_obbs || has_carrier_walls || has_walkable || has_ceilings) {
        const Vec3 seg = b - a;
        const float seg_min_x = std::min(a.x, b.x);
        const float seg_max_x = std::max(a.x, b.x);
        const float seg_min_y = std::min(a.y, b.y);
        const float seg_max_y = std::max(a.y, b.y);
        const float seg_min_z = std::min(a.z, b.z);
        const float seg_max_z = std::max(a.z, b.z);

        int cx = cell_x(a.x);
        int cz = cell_z(a.z);
        const int end_cx = cell_x(b.x);
        const int end_cz = cell_z(b.z);
        const bool multi_cell = (cx != end_cx || cz != end_cz);

        uint32_t seen_obbs_ray[64];
        uint32_t seen_obbs_ray_count = 0u;
        std::vector<uint32_t> seen_obbs_ray_overflow;

        auto test_cell = [&](int cell_cx, int cell_cz) {
            const uint32_t cell = static_cast<uint32_t>(cell_cz * grid_dim_ + cell_cx);
            if (has_obbs) {
                const uint32_t beg = cell_offsets_[cell];
                const uint32_t end = cell_offsets_[cell + 1u];
                for (uint32_t idx = beg; idx < end; ++idx) {
                    const uint32_t oi = cell_obbs_[idx];
                    const StaticOBB& obb = obbs_[oi];
                    if (lets_pass(obb)) continue;
                    if (seg_max_y < obb.aabb_min.y || seg_min_y > obb.aabb_max.y ||
                        seg_max_x < obb.aabb_min.x || seg_min_x > obb.aabb_max.x ||
                        seg_max_z < obb.aabb_min.z || seg_min_z > obb.aabb_max.z) continue;
                    if (multi_cell) {
                        bool dup = false;
                        for (uint32_t s = 0u; s < seen_obbs_ray_count; ++s) {
                            if (seen_obbs_ray[s] == oi) {
                                dup = true;
                                break;
                            }
                        }
                        if (!dup && !seen_obbs_ray_overflow.empty()) {
                            for (const uint32_t s_oi : seen_obbs_ray_overflow) {
                                if (s_oi == oi) {
                                    dup = true;
                                    break;
                                }
                            }
                        }
                        if (dup) continue;
                        if (seen_obbs_ray_count < 64u) {
                            seen_obbs_ray[seen_obbs_ray_count++] = oi;
                        } else {
                            seen_obbs_ray_overflow.push_back(oi);
                        }
                    }
                    float t = 0.0f;
                    Vec3 n{};
                    if (RayIntersectOBB(obb, a, seg, best_t, t, n)) {
                        if (t < best_t || (!hit && t <= best_t)) {
                            best_t = t;
                            best_n = n;
                            best_pidx = static_cast<int32_t>(obb.placement_idx);
                            hit = true;
                        }
                    }
                }
            }
            if (has_carrier_walls) {
                const uint32_t beg = carrier_wall_cell_offsets_[cell];
                const uint32_t end = carrier_wall_cell_offsets_[cell + 1u];
                for (uint32_t idx = beg; idx < end; ++idx) {
                    const CarrierWallTri& tri = carrier_wall_tris_[carrier_wall_cell_tris_[idx]];
                    if (lets_pass(tri)) continue;
                    if (seg_max_y < tri.min_y || seg_min_y > tri.max_y) continue;
                    if (seg_max_x < tri.min_x || seg_min_x > tri.max_x) continue;
                    if (seg_max_z < tri.min_z || seg_min_z > tri.max_z) continue;
                    float t = 0.0f;
                    Vec3 n{};
                    if (RayIntersectTri(tri.v0, tri.v1, tri.v2, a, seg, best_t, t, n)) {
                        if (t < best_t || (!hit && t <= best_t)) {
                            best_t = t;
                            best_n = n;
                            best_pidx = static_cast<int32_t>(tri.placement_idx);
                            hit = true;
                        }
                    }
                }
            }
            if (has_walkable) {
                const uint32_t beg = walk_cell_offsets_[cell];
                const uint32_t end = walk_cell_offsets_[cell + 1u];
                for (uint32_t idx = beg; idx < end; ++idx) {
                    const WalkableTri& tri = walkable_tris_[walk_cell_tris_[idx]];
                    if (lets_pass(tri)) continue;
                    if (seg_max_y < tri.min_y || seg_min_y > tri.max_y) continue;
                    if (seg_max_x < tri.min_x || seg_min_x > tri.max_x) continue;
                    if (seg_max_z < tri.min_z || seg_min_z > tri.max_z) continue;
                    float t = 0.0f;
                    Vec3 n{};
                    if (RayIntersectTri(tri.v0, tri.v1, tri.v2, a, seg, best_t, t, n)) {
                        if (t < best_t || (!hit && t <= best_t)) {
                            best_t = t;
                            best_n = n;
                            best_pidx = static_cast<int32_t>(tri.placement_idx);
                            hit = true;
                        }
                    }
                }
            }
            if (has_ceilings) {
                const uint32_t beg = ceiling_cell_offsets_[cell];
                const uint32_t end = ceiling_cell_offsets_[cell + 1u];
                for (uint32_t idx = beg; idx < end; ++idx) {
                    const CeilingTri& tri = ceiling_tris_[ceiling_cell_tris_[idx]];
                    if (lets_pass(tri)) continue;
                    if (seg_max_y < tri.min_y || seg_min_y > tri.max_y) continue;
                    if (seg_max_x < tri.min_x || seg_min_x > tri.max_x) continue;
                    if (seg_max_z < tri.min_z || seg_min_z > tri.max_z) continue;
                    float t = 0.0f;
                    Vec3 n{};
                    if (RayIntersectTri(tri.v0, tri.v1, tri.v2, a, seg, best_t, t, n)) {
                        if (t < best_t || (!hit && t <= best_t)) {
                            best_t = t;
                            best_n = n;
                            best_pidx = static_cast<int32_t>(tri.placement_idx);
                            hit = true;
                        }
                    }
                }
            }
        };

        test_cell(cx, cz);

        if (multi_cell) {
            const int step_x = (seg.x > 0.0f) ? 1 : ((seg.x < 0.0f) ? -1 : 0);
            const int step_z = (seg.z > 0.0f) ? 1 : ((seg.z < 0.0f) ? -1 : 0);

            float t_max_x = 1e30f;
            float t_delta_x = 1e30f;
            if (step_x != 0) {
                const float next_bx = min_x_ + static_cast<float>(cx + (step_x > 0 ? 1 : 0)) * cell_w_;
                t_max_x = (next_bx - a.x) / seg.x;
                t_delta_x = (cell_w_ * static_cast<float>(step_x)) / seg.x;
            }

            float t_max_z = 1e30f;
            float t_delta_z = 1e30f;
            if (step_z != 0) {
                const float next_bz = min_z_ + static_cast<float>(cz + (step_z > 0 ? 1 : 0)) * cell_d_;
                t_max_z = (next_bz - a.z) / seg.z;
                t_delta_z = (cell_d_ * static_cast<float>(step_z)) / seg.z;
            }

            for (int step = 0; step < grid_dim_ * 2; ++step) {
                if (cx == end_cx && cz == end_cz) break;

                float next_t = 0.0f;
                if (t_max_x < t_max_z) {
                    next_t = t_max_x;
                    t_max_x += t_delta_x;
                    cx += step_x;
                } else {
                    next_t = t_max_z;
                    t_max_z += t_delta_z;
                    cz += step_z;
                }

                if (next_t > best_t) break;
                if (cx < 0 || cx >= grid_dim_ || cz < 0 || cz >= grid_dim_) break;
                test_cell(cx, cz);
            }
        }
    }

    if (has_terrain) {
        float terr_t = 0.0f;
        Vec3 terr_n{};
        if (RaycastTerrainSegment(a, b, best_t, terr_t, terr_n)) {
            if (!hit || terr_t < best_t) {
                best_t = terr_t;
                best_n = terr_n;
                best_pidx = -1;
                hit = true;
            }
        }
    }

    if (hit) {
        out_t = best_t;
        out_normal = best_n;
        if (out_placement_idx) {
            *out_placement_idx = best_pidx;
        }
    }
    return hit;
}

bool StaticCollider::AnyHitTerrainSegment(const Vec3& a, const Vec3& b) const
{
    if (!terrain_ || !terrain_->valid()) {
        return false;
    }
    if (!is_finite_vec3(a) || !is_finite_vec3(b)) {
        return false;
    }
    if (terrain_->max_height >= terrain_->min_height) {
        const float seg_min_y = std::min(a.y, b.y);
        const float seg_max_y = std::max(a.y, b.y);
        if (seg_min_y > terrain_->max_height + 0.05f || seg_max_y < terrain_->min_height - 0.05f) {
            return false;
        }
    }

    const Vec3 seg = b - a;
    const float half_wx = 0.5f * terrain_->world_size_x;
    const float half_wz = 0.5f * terrain_->world_size_z;
    if (half_wx <= 0.0f || half_wz <= 0.0f) {
        return false;
    }

    float t_enter = 0.0f;
    float t_exit = 1.0f;
    if (std::abs(seg.x) < 1e-7f) {
        if (a.x < -half_wx || a.x > half_wx) return false;
    } else {
        const float inv_x = 1.0f / seg.x;
        float tx0 = (-half_wx - a.x) * inv_x;
        float tx1 = ( half_wx - a.x) * inv_x;
        if (tx0 > tx1) std::swap(tx0, tx1);
        t_enter = std::max(t_enter, tx0);
        t_exit = std::min(t_exit, tx1);
        if (t_enter > t_exit) return false;
    }
    if (std::abs(seg.z) < 1e-7f) {
        if (a.z < -half_wz || a.z > half_wz) return false;
    } else {
        const float inv_z = 1.0f / seg.z;
        float tz0 = (-half_wz - a.z) * inv_z;
        float tz1 = ( half_wz - a.z) * inv_z;
        if (tz0 > tz1) std::swap(tz0, tz1);
        t_enter = std::max(t_enter, tz0);
        t_exit = std::min(t_exit, tz1);
        if (t_enter > t_exit) return false;
    }

    const uint32_t w = terrain_->width;
    const uint32_t h = terrain_->height;
    const int max_qx = static_cast<int>(w) - 2;
    const int max_qz = static_cast<int>(h) - 2;
    if (max_qx < 0 || max_qz < 0) return false;

    const float cell_x_sz = terrain_->world_size_x / static_cast<float>(w - 1u);
    const float cell_z_sz = terrain_->world_size_z / static_cast<float>(h - 1u);
    const float inv_cell_x = 1.0f / std::max(cell_x_sz, 1e-6f);
    const float inv_cell_z = 1.0f / std::max(cell_z_sz, 1e-6f);

    const Vec3 p_start = a + seg * t_enter;
    const Vec3 p_end = a + seg * t_exit;
    int qx = clamp_val(static_cast<int>(std::floor((p_start.x + half_wx) * inv_cell_x)), 0, max_qx);
    int qz = clamp_val(static_cast<int>(std::floor((p_start.z + half_wz) * inv_cell_z)), 0, max_qz);
    const int end_qx = clamp_val(static_cast<int>(std::floor((p_end.x + half_wx) * inv_cell_x)), 0, max_qx);
    const int end_qz = clamp_val(static_cast<int>(std::floor((p_end.z + half_wz) * inv_cell_z)), 0, max_qz);

    const float y_at_enter = a.y + seg.y * t_enter;
    const float y_at_exit = a.y + seg.y * t_exit;
    const float seg_y_min = std::min(y_at_enter, y_at_exit);
    const float seg_y_max = std::max(y_at_enter, y_at_exit);

    auto test_quad = [&](int cx, int cz) -> bool {
        const size_t row0 = static_cast<size_t>(cz) * w + static_cast<size_t>(cx);
        const size_t row1 = row0 + w;
        const float h00 = terrain_->heights[row0];
        const float h10 = terrain_->heights[row0 + 1u];
        const float h01 = terrain_->heights[row1];
        const float h11 = terrain_->heights[row1 + 1u];
        if (terrain_->is_open(h00, h10, h01, h11)) return false;

        const float min_h = std::min({h00, h10, h01, h11});
        const float max_h = std::max({h00, h10, h01, h11});
        if (seg_y_max < min_h - 0.05f || seg_y_min > max_h + 0.05f) {
            return false;
        }

        const float x0 = -half_wx + static_cast<float>(cx) * cell_x_sz;
        const float x1 = x0 + cell_x_sz;
        const float z0 = -half_wz + static_cast<float>(cz) * cell_z_sz;
        const float z1 = z0 + cell_z_sz;

        const Vec3 v00{ x0, h00, z0 };
        const Vec3 v10{ x1, h10, z0 };
        const Vec3 v01{ x0, h01, z1 };
        const Vec3 v11{ x1, h11, z1 };

        float t = 0.0f;
        Vec3 n{};
        if (RayIntersectTri(v00, v01, v10, a, seg, t_exit, t, n) && t >= 0.0f) return true;
        if (RayIntersectTri(v11, v10, v01, a, seg, t_exit, t, n) && t >= 0.0f) return true;
        return false;
    };

    if (test_quad(qx, qz)) {
        return true;
    }

    if (qx != end_qx || qz != end_qz) {
        const int step_x = (seg.x > 0.0f) ? 1 : ((seg.x < 0.0f) ? -1 : 0);
        const int step_z = (seg.z > 0.0f) ? 1 : ((seg.z < 0.0f) ? -1 : 0);

        float t_max_x = 1e30f;
        float t_delta_x = 1e30f;
        if (step_x != 0) {
            const float next_bx = -half_wx + static_cast<float>(qx + (step_x > 0 ? 1 : 0)) * cell_x_sz;
            t_max_x = (next_bx - a.x) / seg.x;
            t_delta_x = (cell_x_sz * static_cast<float>(step_x)) / seg.x;
        }

        float t_max_z = 1e30f;
        float t_delta_z = 1e30f;
        if (step_z != 0) {
            const float next_bz = -half_wz + static_cast<float>(qz + (step_z > 0 ? 1 : 0)) * cell_z_sz;
            t_max_z = (next_bz - a.z) / seg.z;
            t_delta_z = (cell_z_sz * static_cast<float>(step_z)) / seg.z;
        }

        const int max_steps = static_cast<int>(w + h) * 2;
        for (int step = 0; step < max_steps; ++step) {
            if (qx == end_qx && qz == end_qz) break;

            float next_t = 0.0f;
            if (t_max_x < t_max_z) {
                next_t = t_max_x;
                t_max_x += t_delta_x;
                qx += step_x;
            } else {
                next_t = t_max_z;
                t_max_z += t_delta_z;
                qz += step_z;
            }

            if (next_t > t_exit) break;
            if (qx < 0 || qx > max_qx || qz < 0 || qz > max_qz) break;
            if (test_quad(qx, qz)) {
                return true;
            }
        }
    }

    return false;
}

void StaticCollider::GatherSolids(const Vec3& lo, const Vec3& hi, float walk_over_y, NearbySolids& out) const {
    out.clear();
    if (!is_finite_vec3(lo) || !is_finite_vec3(hi)) return;
    const int x0 = cell_x(lo.x), x1 = cell_x(hi.x), z0 = cell_z(lo.z), z1 = cell_z(hi.z);

    // Calls take(index) once for every primitive listed in the cells under the box
    auto each = [&](const std::vector<uint32_t>& offsets, const std::vector<uint32_t>& cells, auto&& take) {
        if (offsets.empty()) return;
        out.seen.clear();
        const bool one_cell = (x0 == x1 && z0 == z1);
        for (int cz = z0; cz <= z1; ++cz) {
            for (int cx = x0; cx <= x1; ++cx) {
                const uint32_t cell = static_cast<uint32_t>(cz * grid_dim_ + cx);
                for (uint32_t k = offsets[cell]; k < offsets[cell + 1u]; ++k) {
                    if (!take(cells[k], true)) continue;
                    if (!one_cell) {
                        if (std::find(out.seen.begin(), out.seen.end(), cells[k]) != out.seen.end()) continue;
                        out.seen.push_back(cells[k]);
                    }
                    take(cells[k], false);
                }
            }
        }
    };
    auto touches = [&](const auto& t) {
        return t.max_x >= lo.x && t.min_x <= hi.x && t.max_y >= lo.y && t.min_y <= hi.y && t.max_z >= lo.z && t.min_z <= hi.z &&
               !lets_pass(t);
    };

    if (!walkable_tris_.empty()) {
        each(walk_cell_offsets_, walk_cell_tris_, [&](uint32_t i, bool probe) {
            const WalkableTri& t = walkable_tris_[i];
            if (probe) {
                return touches(t) &&
                       !(!crater_voids_.empty() && is_in_crater_void_fast((t.v0.x + t.v1.x + t.v2.x) / 3.0f, (t.v0.z + t.v1.z + t.v2.z) / 3.0f, t.max_y));
            }
            Vec3 n = cross(t.v1 - t.v0, t.v2 - t.v0);
            const float len = length(n);
            if (len < 1e-8f) return false;
            n = n * ((n.y < 0.0f ? -1.0f : 1.0f) / len);
            out.tris.push_back({ t.v0, t.v1, t.v2, n, true });
            return true;
        });
    }
    if (!carrier_wall_tris_.empty()) {
        each(carrier_wall_cell_offsets_, carrier_wall_cell_tris_, [&](uint32_t i, bool probe) {
            const CarrierWallTri& t = carrier_wall_tris_[i];
            if (probe) return touches(t);
            out.tris.push_back({ t.v0, t.v1, t.v2, t.normal, false });
            return true;
        });
    }
    if (!ceiling_tris_.empty()) {
        each(ceiling_cell_offsets_, ceiling_cell_tris_, [&](uint32_t i, bool probe) {
            const CeilingTri& t = ceiling_tris_[i];
            if (probe) return touches(t);
            out.tris.push_back({ t.v0, t.v1, t.v2, t.normal, true });
            return true;
        });
    }
    auto box_touches = [&](const StaticOBB& b) {
        return b.aabb_max.x >= lo.x && b.aabb_min.x <= hi.x && b.aabb_max.y >= lo.y && b.aabb_min.y <= hi.y &&
               b.aabb_max.z >= lo.z && b.aabb_min.z <= hi.z && b.aabb_max.y > walk_over_y;
    };
    if (!obbs_.empty()) {
        each(cell_offsets_, cell_obbs_, [&](uint32_t i, bool probe) {
            const StaticOBB& b = obbs_[i];
            if (probe) return box_touches(b) && !lets_pass(b);
            out.boxes.push_back(b);
            return true;
        });
    }
    for (const StaticOBB& b : dynamic_mcom_obbs_) {
        if (box_touches(b)) out.boxes.push_back(b);
    }
}

bool StaticCollider::AnyHitStaticAndTerrain(const Vec3& a, const Vec3& b) const
{
    if (!is_finite_vec3(a) || !is_finite_vec3(b)) {
        return false;
    }

    const bool has_obbs = !obbs_.empty() && !cell_offsets_.empty();
    const bool has_dynamic_obbs = !dynamic_mcom_obbs_.empty();
    const bool has_carrier_walls = !carrier_wall_tris_.empty() && !carrier_wall_cell_offsets_.empty();
    const bool has_walkable = !walkable_tris_.empty() && !walk_cell_offsets_.empty();
    const bool has_ceilings = !ceiling_tris_.empty() && !ceiling_cell_offsets_.empty();
    const bool has_terrain = terrain_ != nullptr && terrain_->valid();
    if (!has_obbs && !has_dynamic_obbs && !has_carrier_walls && !has_walkable && !has_ceilings && !has_terrain) {
        return false;
    }

    if (has_dynamic_obbs) {
        const Vec3 seg = b - a;
        const float seg_min_x = std::min(a.x, b.x);
        const float seg_max_x = std::max(a.x, b.x);
        const float seg_min_y = std::min(a.y, b.y);
        const float seg_max_y = std::max(a.y, b.y);
        const float seg_min_z = std::min(a.z, b.z);
        const float seg_max_z = std::max(a.z, b.z);
        for (const StaticOBB& obb : dynamic_mcom_obbs_) {
            if (seg_max_y < obb.aabb_min.y || seg_min_y > obb.aabb_max.y ||
                seg_max_x < obb.aabb_min.x || seg_min_x > obb.aabb_max.x ||
                seg_max_z < obb.aabb_min.z || seg_min_z > obb.aabb_max.z) continue;
            if (RayIntersectsOBBBool(obb, a, seg, 1e-4f, 1.0f)) {
                return true;
            }
        }
    }

    if (has_obbs || has_carrier_walls || has_walkable || has_ceilings) {
        const Vec3 seg = b - a;
        const float seg_min_x = std::min(a.x, b.x);
        const float seg_max_x = std::max(a.x, b.x);
        const float seg_min_y = std::min(a.y, b.y);
        const float seg_max_y = std::max(a.y, b.y);
        const float seg_min_z = std::min(a.z, b.z);
        const float seg_max_z = std::max(a.z, b.z);

        int cx = cell_x(a.x);
        int cz = cell_z(a.z);
        const int end_cx = cell_x(b.x);
        const int end_cz = cell_z(b.z);
        const bool multi_cell = (cx != end_cx || cz != end_cz);

        uint32_t seen_obbs_ray[64];
        uint32_t seen_obbs_ray_count = 0u;
        std::vector<uint32_t> seen_obbs_ray_overflow;

        auto test_cell = [&](int cell_cx, int cell_cz) -> bool {
            const uint32_t cell = static_cast<uint32_t>(cell_cz * grid_dim_ + cell_cx);
            if (has_obbs) {
                const uint32_t beg = cell_offsets_[cell];
                const uint32_t end = cell_offsets_[cell + 1u];
                for (uint32_t idx = beg; idx < end; ++idx) {
                    const uint32_t oi = cell_obbs_[idx];
                    const StaticOBB& obb = obbs_[oi];
                    if (lets_pass(obb)) continue;
                    if (seg_max_y < obb.aabb_min.y || seg_min_y > obb.aabb_max.y ||
                        seg_max_x < obb.aabb_min.x || seg_min_x > obb.aabb_max.x ||
                        seg_max_z < obb.aabb_min.z || seg_min_z > obb.aabb_max.z) continue;
                    if (multi_cell) {
                        bool dup = false;
                        for (uint32_t s = 0u; s < seen_obbs_ray_count; ++s) {
                            if (seen_obbs_ray[s] == oi) {
                                dup = true;
                                break;
                            }
                        }
                        if (!dup && !seen_obbs_ray_overflow.empty()) {
                            for (const uint32_t s_oi : seen_obbs_ray_overflow) {
                                if (s_oi == oi) {
                                    dup = true;
                                    break;
                                }
                            }
                        }
                        if (dup) continue;
                        if (seen_obbs_ray_count < 64u) {
                            seen_obbs_ray[seen_obbs_ray_count++] = oi;
                        } else {
                            seen_obbs_ray_overflow.push_back(oi);
                        }
                    }
                    if (RayIntersectsOBBBool(obb, a, seg, -1e-4f, 1.0f)) {
                        return true;
                    }
                }
            }
            if (has_carrier_walls) {
                const uint32_t beg = carrier_wall_cell_offsets_[cell];
                const uint32_t end = carrier_wall_cell_offsets_[cell + 1u];
                for (uint32_t idx = beg; idx < end; ++idx) {
                    const CarrierWallTri& tri = carrier_wall_tris_[carrier_wall_cell_tris_[idx]];
                    if (lets_pass(tri)) continue;
                    if (seg_max_y < tri.min_y || seg_min_y > tri.max_y) continue;
                    if (seg_max_x < tri.min_x || seg_min_x > tri.max_x) continue;
                    if (seg_max_z < tri.min_z || seg_min_z > tri.max_z) continue;
                    float t = 0.0f;
                    Vec3 n{};
                    if (RayIntersectTri(tri.v0, tri.v1, tri.v2, a, seg, 1.0f, t, n)) {
                        return true;
                    }
                }
            }
            if (has_walkable) {
                const uint32_t beg = walk_cell_offsets_[cell];
                const uint32_t end = walk_cell_offsets_[cell + 1u];
                for (uint32_t idx = beg; idx < end; ++idx) {
                    const WalkableTri& tri = walkable_tris_[walk_cell_tris_[idx]];
                    if (lets_pass(tri)) continue;
                    if (seg_max_y < tri.min_y || seg_min_y > tri.max_y) continue;
                    if (seg_max_x < tri.min_x || seg_min_x > tri.max_x) continue;
                    if (seg_max_z < tri.min_z || seg_min_z > tri.max_z) continue;
                    float t = 0.0f;
                    Vec3 n{};
                    if (RayIntersectTri(tri.v0, tri.v1, tri.v2, a, seg, 1.0f, t, n)) {
                        return true;
                    }
                }
            }
            if (has_ceilings) {
                const uint32_t beg = ceiling_cell_offsets_[cell];
                const uint32_t end = ceiling_cell_offsets_[cell + 1u];
                for (uint32_t idx = beg; idx < end; ++idx) {
                    const CeilingTri& tri = ceiling_tris_[ceiling_cell_tris_[idx]];
                    if (lets_pass(tri)) continue;
                    if (seg_max_y < tri.min_y || seg_min_y > tri.max_y) continue;
                    if (seg_max_x < tri.min_x || seg_min_x > tri.max_x) continue;
                    if (seg_max_z < tri.min_z || seg_min_z > tri.max_z) continue;
                    float t = 0.0f;
                    Vec3 n{};
                    if (RayIntersectTri(tri.v0, tri.v1, tri.v2, a, seg, 1.0f, t, n)) {
                        return true;
                    }
                }
            }
            return false;
        };

        if (test_cell(cx, cz)) {
            return true;
        }

        if (multi_cell) {
            const int step_x = (seg.x > 0.0f) ? 1 : ((seg.x < 0.0f) ? -1 : 0);
            const int step_z = (seg.z > 0.0f) ? 1 : ((seg.z < 0.0f) ? -1 : 0);

            float t_max_x = 1e30f;
            float t_delta_x = 1e30f;
            if (step_x != 0) {
                const float next_bx = min_x_ + static_cast<float>(cx + (step_x > 0 ? 1 : 0)) * cell_w_;
                t_max_x = (next_bx - a.x) / seg.x;
                t_delta_x = (cell_w_ * static_cast<float>(step_x)) / seg.x;
            }

            float t_max_z = 1e30f;
            float t_delta_z = 1e30f;
            if (step_z != 0) {
                const float next_bz = min_z_ + static_cast<float>(cz + (step_z > 0 ? 1 : 0)) * cell_d_;
                t_max_z = (next_bz - a.z) / seg.z;
                t_delta_z = (cell_d_ * static_cast<float>(step_z)) / seg.z;
            }

            for (int step = 0; step < grid_dim_ * 2; ++step) {
                if (cx == end_cx && cz == end_cz) break;

                float next_t = 0.0f;
                if (t_max_x < t_max_z) {
                    next_t = t_max_x;
                    t_max_x += t_delta_x;
                    cx += step_x;
                } else {
                    next_t = t_max_z;
                    t_max_z += t_delta_z;
                    cz += step_z;
                }

                if (next_t > 1.0f) break;
                if (cx < 0 || cx >= grid_dim_ || cz < 0 || cz >= grid_dim_) break;
                if (test_cell(cx, cz)) {
                    return true;
                }
            }
        }
    }

    if (has_terrain && AnyHitTerrainSegment(a, b)) {
        return true;
    }

    return false;
}

float StaticCollider::ComputeExplosiveVisibility(
    const Vec3& blast_pos,
    const Vec3& victim_foot_pos,
    VictimStance stance) const
{
    if (!is_finite_vec3(blast_pos) || !is_finite_vec3(victim_foot_pos)) {
        return 0.0f;
    }

    float h0 = 0.75f;
    float h1 = 1.25f;
    float h2 = 1.65f;
    if (stance == VictimStance::Crouched) {
        h0 = 0.50f;
        h1 = 0.85f;
        h2 = 1.15f;
    } else if (stance == VictimStance::Prone) {
        h0 = 0.22f;
        h1 = 0.35f;
        h2 = 0.48f;
    }

    const float probe_heights[3] = { h0, h1, h2 };

    int visible = 0;
    for (const float ph : probe_heights) {
        const Vec3 target{ victim_foot_pos.x, victim_foot_pos.y + ph, victim_foot_pos.z };
        const Vec3 delta = target - blast_pos;
        const float dist = length(delta);
        if (dist <= 0.08f) {
            ++visible;
            continue;
        }
        const Vec3 dir = delta * (1.0f / dist);
        const float start_nudge = std::min(0.02f, dist * 0.08f);
        const float end_nudge = std::min(0.03f, dist * 0.08f);
        const Vec3 ray_a = blast_pos + dir * start_nudge;
        const Vec3 ray_b = target - dir * end_nudge;

        if (!AnyHitStaticAndTerrain(ray_a, ray_b)) {
            ++visible;
        }
    }

    return static_cast<float>(visible) / 3.0f;
}

bool StaticCollider::GroundWalkable(float x, float z) const {
    if (terrain_ == nullptr || !terrain_->lowest_floor) return true;
    const TerrainData& g = *terrain_;
    if (g.is_open_at(x, z)) return false;
    const float dx = g.world_size_x / static_cast<float>(g.width - 1u), dz = g.world_size_z / static_cast<float>(g.height - 1u);
    const float fx = clamp_val(x / dx + 0.5f * static_cast<float>(g.width - 1u), 0.0f, static_cast<float>(g.width - 1u) - 0.001f);
    const float fz = clamp_val(z / dz + 0.5f * static_cast<float>(g.height - 1u), 0.0f, static_cast<float>(g.height - 1u) - 0.001f);
    const float* row = &g.heights[static_cast<size_t>(fz) * g.width + static_cast<size_t>(fx)];
    const float h10 = row[1], h01 = row[g.width];
    const bool near_half = (fx - std::floor(fx)) + (fz - std::floor(fz)) <= 1.0f;
    const float sx = near_half ? (h10 - row[0]) / dx : (row[g.width + 1u] - h01) / dx;
    const float sz = near_half ? (h01 - row[0]) / dz : (row[g.width + 1u] - h10) / dz;
    return 1.0f >= kFlatEnough * std::sqrt(1.0f + sx * sx + sz * sz);
}

void StaticCollider::SampleAllSupportLayers(
    float x,
    float z,
    std::vector<SupportLayerHit>& out_hits) const
{
    out_hits.clear();

    std::vector<SupportLayerHit> static_hits;
    if (!walkable_tris_.empty() && !walk_cell_offsets_.empty()) {
        const int cx = static_cast<int>(std::floor((x - min_x_) * inv_cell_w_));
        const int cz = static_cast<int>(std::floor((z - min_z_) * inv_cell_d_));
        if (cx >= 0 && cx < grid_dim_ && cz >= 0 && cz < grid_dim_) {
            const uint32_t cell = static_cast<uint32_t>(cz * grid_dim_ + cx);
            const uint32_t beg = walk_cell_offsets_[cell];
            const uint32_t end = walk_cell_offsets_[cell + 1u];

            constexpr float kBaryEps = -2e-3f;
            constexpr float kAabbPad = 3e-3f;

            for (uint32_t idx = beg; idx < end; ++idx) {
                const WalkableTri& tri = walkable_tris_[walk_cell_tris_[idx]];
                if (is_gone(tri)) continue;

                if (x < tri.min_x - kAabbPad || x > tri.max_x + kAabbPad ||
                    z < tri.min_z - kAabbPad || z > tri.max_z + kAabbPad) {
                    continue;
                }

                const float e0x = tri.v1.x - tri.v0.x;
                const float e0z = tri.v1.z - tri.v0.z;
                const float e1x = tri.v2.x - tri.v0.x;
                const float e1z = tri.v2.z - tri.v0.z;
                const float denom = e0x * e1z - e0z * e1x;
                if (std::abs(denom) < 1e-7f) {
                    continue;
                }

                const float inv_denom = 1.0f / denom;
                const float px = x - tri.v0.x;
                const float pz = z - tri.v0.z;
                const float u = (px * e1z - pz * e1x) * inv_denom;
                if (u < kBaryEps || u > 1.0f - kBaryEps) {
                    continue;
                }
                const float v = (e0x * pz - e0z * px) * inv_denom;
                if (v < kBaryEps || (u + v) > 1.0f - kBaryEps) {
                    continue;
                }

                const float hy = tri.v0.y + u * (tri.v1.y - tri.v0.y) + v * (tri.v2.y - tri.v0.y);
                if (!crater_voids_.empty() && is_in_crater_void_fast(x, z, hy)) {
                    continue;
                }

                static_hits.push_back(SupportLayerHit{ hy, false, tri.placement_idx });
            }
        }
    }

    std::sort(static_hits.begin(), static_hits.end(), [](const SupportLayerHit& a, const SupportLayerHit& b) {
        return a.y > b.y;
    });

    constexpr float kLayerMergeTol = 0.15f;
    for (const SupportLayerHit& sh : static_hits) {
        if (out_hits.empty() || sh.y < out_hits.back().y - kLayerMergeTol) {
            out_hits.push_back(sh);
        }
    }

    if (terrain_ != nullptr && terrain_->valid() && !terrain_->is_open_at(x, z)) {
        const float terr_y = sample_terrain_exact_local(*terrain_, x, z);
        const bool covered = std::any_of(out_hits.begin(), out_hits.end(), [&](const SupportLayerHit& sh) {
            return std::abs(sh.y - terr_y) <= kLayerMergeTol;
        });
        if (!covered) {
            out_hits.push_back(SupportLayerHit{ terr_y, true, UINT32_MAX });
            std::sort(out_hits.begin(), out_hits.end(), [](const SupportLayerHit& a, const SupportLayerHit& b) {
                return a.y > b.y;
            });
        }
    }
}

#include "hollow_rocks.inl"

} // namespace turncoat::sim

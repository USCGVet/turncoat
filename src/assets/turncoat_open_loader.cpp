#include "turncoat_open_loader.h"
#include "tc_soldier_moves.h"
#include "tc_own_hands.h"

#include "../ai/ai_json.h"
#include "tc_ant_decoder.h"
#include "wav_loader.h"

#ifndef TURNCOAT_SERVER
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>
#endif

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace turncoat::assets {

namespace {

namespace fs = std::filesystem;
using ai::Json;

std::string ToLower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

fs::path ResolveAssetsRoot(const std::string& hint) {
    std::error_code ec;
    if (!hint.empty()) {
        fs::path p(hint);
        if (fs::exists(p / "maps", ec) || fs::exists(p / "audio", ec)) return p;
        if (fs::exists(p / "assets" / "maps", ec)) return p / "assets";
    }
    const fs::path cwd = fs::current_path(ec);
    for (const fs::path& cand : { cwd / "assets", cwd.parent_path() / "assets", fs::path("assets") }) {
        if (!cand.empty() && (fs::exists(cand / "maps", ec) || fs::exists(cand / "audio", ec))) return cand;
    }
    return cwd / "assets";
}

bool ReadFileBytes(const fs::path& p, std::vector<uint8_t>& out) {
    std::ifstream f(p, std::ios::binary | std::ios::ate);
    if (!f) return false;
    const auto sz = f.tellg();
    if (sz <= 0) return false;
    out.resize(static_cast<size_t>(sz));
    f.seekg(0, std::ios::beg);
    return static_cast<bool>(f.read(reinterpret_cast<char*>(out.data()), sz));
}

bool ReadFileText(const fs::path& p, std::string& out) {
    std::ifstream f(p, std::ios::binary | std::ios::ate);
    if (!f) return false;
    const auto sz = f.tellg();
    if (sz < 0) return false;
    out.resize(static_cast<size_t>(sz));
    f.seekg(0, std::ios::beg);
    return sz == 0 || static_cast<bool>(f.read(out.data(), sz));
}

double JsonNum(const Json* j, double fallback = 0.0) {
    if (!j || j->kind != Json::Kind::Number) return fallback;
    try { return std::stod(j->text); } catch (...) { return fallback; }
}

float JsonFloat(const Json* obj, std::string_view key, float fallback = 0.0f) {
    if (!obj || obj->kind != Json::Kind::Object) return fallback;
    return static_cast<float>(JsonNum(obj->Find(key), fallback));
}

int32_t JsonInt(const Json* obj, std::string_view key, int32_t fallback = 0) {
    if (!obj || obj->kind != Json::Kind::Object) return fallback;
    return static_cast<int32_t>(std::llround(JsonNum(obj->Find(key), fallback)));
}

bool JsonBool(const Json* obj, std::string_view key, bool fallback = false) {
    if (!obj || obj->kind != Json::Kind::Object) return fallback;
    const Json* v = obj->Find(key);
    return (v && v->kind == Json::Kind::Bool) ? v->yes : fallback;
}

Vec3 JsonVec3(const Json* obj, std::string_view key, Vec3 fallback = {}) {
    if (!obj || obj->kind != Json::Kind::Object) return fallback;
    const Json* arr = obj->Find(key);
    if (!arr || arr->kind != Json::Kind::Array || arr->items.size() < 3u) return fallback;
    return {
        static_cast<float>(JsonNum(&arr->items[0], fallback.x)),
        static_cast<float>(JsonNum(&arr->items[1], fallback.y)),
        static_cast<float>(JsonNum(&arr->items[2], fallback.z)),
    };
}

Vec4 JsonVec4(const Json* obj, std::string_view key, Vec4 fallback = { 1.0f, 1.0f, 1.0f, 1.0f }) {
    if (!obj || obj->kind != Json::Kind::Object) return fallback;
    const Json* arr = obj->Find(key);
    if (!arr || arr->kind != Json::Kind::Array || arr->items.size() < 4u) return fallback;
    return {
        static_cast<float>(JsonNum(&arr->items[0], fallback.x)),
        static_cast<float>(JsonNum(&arr->items[1], fallback.y)),
        static_cast<float>(JsonNum(&arr->items[2], fallback.z)),
        static_cast<float>(JsonNum(&arr->items[3], fallback.w)),
    };
}

#ifndef TURNCOAT_SERVER
bool DecodeImageWic(const uint8_t* bytes, size_t size, TextureData& out, const std::string& name) {
    if (!bytes || size == 0u) return false;
    struct Com { // goes last, when everything below has been released: a program without windows has nobody else who keeps it
        const bool owned = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
        ~Com() { if (owned) CoUninitialize(); }
    } com;

    Microsoft::WRL::ComPtr<IWICImagingFactory> factory;
    Microsoft::WRL::ComPtr<IWICStream> stream;
    Microsoft::WRL::ComPtr<IWICBitmapDecoder> decoder;
    Microsoft::WRL::ComPtr<IWICBitmapFrameDecode> frame;
    Microsoft::WRL::ComPtr<IWICFormatConverter> conv;

    bool ok = false;
    if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) &&
        SUCCEEDED(factory->CreateStream(&stream)) &&
        SUCCEEDED(stream->InitializeFromMemory(const_cast<BYTE*>(bytes), static_cast<DWORD>(size))) &&
        SUCCEEDED(factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder)) &&
        SUCCEEDED(decoder->GetFrame(0, &frame)) &&
        SUCCEEDED(factory->CreateFormatConverter(&conv)) &&
        SUCCEEDED(conv->Initialize(frame.Get(), GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
        UINT w = 0, h = 0;
        if (SUCCEEDED(conv->GetSize(&w, &h)) && w > 0u && h > 0u) {
            const uint32_t pitch = w * 4u;
            const uint32_t total = pitch * h;
            out = TextureData{};
            out.name = name;
            out.width = w;
            out.height = h;
            out.mip_count = 1u;
            out.format = TextureFormat::RGBA8;
            out.data.resize(total);
            out.mips.push_back({ w, h, pitch, total, 0u, total });
            ok = SUCCEEDED(conv->CopyPixels(nullptr, pitch, total, out.data.data()));
        }
    }
    return ok;
}
#endif

TcArea MakeRectArea(float x0, float z0, float x1, float z1, float y0 = 0.0f, float height = 0.0f) {
    TcArea a;
    a.outline = { { x0, z0 }, { x1, z0 }, { x1, z1 }, { x0, z1 } };
    a.y0 = y0;
    a.height = height;
    return a;
}

TcArea MakeCircleArea(Vec3 center, float radius, float height = 10.0f) {
    TcArea a;
    constexpr int kSegs = 12;
    a.outline.reserve(kSegs);
    for (int i = 0; i < kSegs; ++i) {
        const float ang = static_cast<float>(i) * (6.28318530718f / static_cast<float>(kSegs));
        a.outline.push_back({ center.x + std::cos(ang) * radius, center.z + std::sin(ang) * radius });
    }
    a.y0 = center.y - 1.5f;
    a.height = height;
    return a;
}

std::vector<TcSpawnPoint> ParseSpawns(const Json* arr, Vec3 fallback_center, float fallback_yaw) {
    std::vector<TcSpawnPoint> out;
    if (arr && arr->kind == Json::Kind::Array) {
        for (const Json& item : arr->items) {
            if (item.kind != Json::Kind::Object) continue;
            TcSpawnPoint sp;
            sp.pos = JsonVec3(&item, "pos", fallback_center);
            sp.yaw = deg_to_rad(JsonFloat(&item, "yaw_deg", fallback_yaw));
            out.push_back(sp);
        }
    }
    if (out.empty()) {
        for (int i = 0; i < 6; ++i) {
            const float ang = static_cast<float>(i) * 1.04719755f;
            out.push_back({ fallback_center + Vec3{ std::cos(ang) * 3.0f, 0.0f, std::sin(ang) * 3.0f }, deg_to_rad(fallback_yaw) });
        }
    }
    return out;
}

bool FindMapJson(const std::string& map_name, const std::string& assets_root, fs::path& out_dir, fs::path& out_json) {
    const fs::path maps_dir = ResolveAssetsRoot(assets_root) / "maps";
    std::error_code ec;
    if (!fs::exists(maps_dir, ec)) return false;
    const std::string want = ToLower(map_name);
    for (const fs::directory_entry& e : fs::directory_iterator(maps_dir, ec)) {
        if (!e.is_directory(ec)) continue;
        const fs::path jf = e.path() / "level.json";
        if (!fs::exists(jf, ec)) continue;
        if (ToLower(e.path().filename().string()) == want) {
            out_dir = e.path();
            out_json = jf;
            return true;
        }
    }
    return false;
}

bool ParseLevelRulesAndInfo(const Json& root, const std::string& map_name, TcRules& rules, TcLevelInfo& info) {
    rules = TcRules{};
    TeachTheDive(rules.movement);
    info = TcLevelInfo{};
    info.map = map_name;
    info.folder = "assets/maps/" + ToLower(map_name) + "/";
    info.low = JsonVec3(&root, "bounds_min", { -160.0f, -10.0f, -160.0f });
    info.high = JsonVec3(&root, "bounds_max", { 160.0f, 40.0f, 160.0f });
    info.map_size = std::max(info.high.x - info.low.x, info.high.z - info.low.z);
    info.map_x0 = info.low.x; info.map_x1 = info.high.x;
    info.map_z0 = info.low.z; info.map_z1 = info.high.z;
    info.place.low = info.low.y;
    info.place.high = info.high.y;

    const Json* cq = root.Find("conquest");
    if (!cq || cq->kind != Json::Kind::Object) return false;

    rules.from_game = true;
    rules.conquest.valid = true;
    rules.conquest.tickets = JsonInt(cq, "tickets", 350);
    rules.conquest.bleed_per_min = JsonFloat(cq, "bleed_per_min", 15.0f);
    rules.conquest.capture_s = JsonFloat(cq, "capture_s", 16.0f);
    rules.conquest.neutralize_s = JsonFloat(cq, "neutralize_s", 16.0f);

    const Vec3 cmin = JsonVec3(cq, "combat_min", info.low);
    const Vec3 cmax = JsonVec3(cq, "combat_max", info.high);
    rules.conquest.combat[0] = MakeRectArea(cmin.x, cmin.z, cmax.x, cmax.z);
    rules.conquest.combat[1] = MakeRectArea(cmin.x, cmin.z, cmax.x, cmax.z);

    if (const Json* b1 = cq->Find("base_t1"); b1 && b1->kind == Json::Kind::Object) {
        rules.conquest.base_pos[0] = JsonVec3(b1, "pos", { 0.0f, 0.0f, -100.0f });
        rules.conquest.base_spawns[0] = ParseSpawns(b1->Find("spawns"), rules.conquest.base_pos[0], 0.0f);
    }
    if (const Json* b2 = cq->Find("base_t2"); b2 && b2->kind == Json::Kind::Object) {
        rules.conquest.base_pos[1] = JsonVec3(b2, "pos", { 0.0f, 0.0f, 100.0f });
        rules.conquest.base_spawns[1] = ParseSpawns(b2->Find("spawns"), rules.conquest.base_pos[1], 180.0f);
    }

    if (const Json* flags = cq->Find("flags"); flags && flags->kind == Json::Kind::Array) {
        for (const Json& f : flags->items) {
            if (f.kind != Json::Kind::Object) continue;
            TcFlag flag;
            flag.name_id = f.Text("name");
            if (flag.name_id.empty()) flag.name_id = "OBJECTIVE";
            flag.pos = JsonVec3(&f, "pos", {});
            const float rad = JsonFloat(&f, "radius", 10.0f);
            flag.area = MakeCircleArea(flag.pos, rad, JsonFloat(&f, "height", 8.0f));
            flag.owner = JsonInt(&f, "owner", 0);
            flag.at = Mat4::translation(flag.pos);
            flag.spawns[0] = ParseSpawns(f.Find("spawns_t1"), flag.pos + Vec3{ 0.0f, 0.0f, -rad * 0.6f }, 0.0f);
            flag.spawns[1] = ParseSpawns(f.Find("spawns_t2"), flag.pos + Vec3{ 0.0f, 0.0f, rad * 0.6f }, 180.0f);
            rules.conquest.flags.push_back(std::move(flag));
        }
    }
    return !rules.conquest.flags.empty();
}

struct TerrainKnot { float z; float y; };

void BuildFlatTerrain(TerrainData& terrain, float size_xz, float ground_y, float water_y,
                      const std::vector<TerrainKnot>& z_profile = {}) {
    constexpr uint32_t kDim = 257u;
    terrain = TerrainData{};
    terrain.width = kDim;
    terrain.height = kDim;
    terrain.world_size_x = size_xz;
    terrain.world_size_z = size_xz;
    terrain.height_scale = 1.0f;
    terrain.water_height = water_y;
    terrain.heights.resize(static_cast<size_t>(kDim) * kDim, ground_y);

    float min_h = ground_y, max_h = ground_y;
    if (!z_profile.empty()) {
        const float half = size_xz * 0.5f;
        for (uint32_t iz = 0; iz < kDim; ++iz) {
            const float wz = -half + (static_cast<float>(iz) / static_cast<float>(kDim - 1u)) * size_xz;
            float hy = z_profile.front().y;
            if (wz >= z_profile.back().z) {
                hy = z_profile.back().y;
            } else {
                for (size_t k = 0; k + 1u < z_profile.size(); ++k) {
                    if (wz >= z_profile[k].z && wz <= z_profile[k + 1u].z) {
                        const float span = std::max(1e-4f, z_profile[k + 1u].z - z_profile[k].z);
                        const float t = (wz - z_profile[k].z) / span;
                        hy = z_profile[k].y + (z_profile[k + 1u].y - z_profile[k].y) * t;
                        break;
                    }
                }
            }
            min_h = std::min(min_h, hy);
            max_h = std::max(max_h, hy);
            for (uint32_t ix = 0; ix < kDim; ++ix) {
                terrain.heights[static_cast<size_t>(iz) * kDim + ix] = hy;
            }
        }
    }
    terrain.min_height = min_h;
    terrain.max_height = std::max(min_h + 1.0f, max_h);

    // 64x64 cool steel-blue concrete/asphalt terrain colormap
    constexpr uint32_t kTex = 64u;
    terrain.colormap.name = "turncoat_ground_base";
    terrain.colormap.width = kTex;
    terrain.colormap.height = kTex;
    terrain.colormap.mip_count = 1u;
    terrain.colormap.format = TextureFormat::RGBA8;
    terrain.colormap.data.resize(kTex * kTex * 4u);
    terrain.colormap.mips.push_back({ kTex, kTex, kTex * 4u, kTex * kTex * 4u, 0u, kTex * kTex * 4u });
    for (uint32_t y = 0; y < kTex; ++y) {
        for (uint32_t x = 0; x < kTex; ++x) {
            const uint32_t h = ((x * 73856093u) ^ (y * 19349663u)) & 15u;
            const uint8_t v = static_cast<uint8_t>(52u + h);
            const size_t i = (static_cast<size_t>(y) * kTex + x) * 4u;
            terrain.colormap.data[i + 0] = v;
            terrain.colormap.data[i + 1] = static_cast<uint8_t>(v + 6u);
            terrain.colormap.data[i + 2] = static_cast<uint8_t>(v + 14u);
            terrain.colormap.data[i + 3] = 255u;
        }
    }
}

struct GlbAccessor {
    int buffer_view = -1;
    size_t byte_offset = 0;
    int component_type = 0;
    size_t count = 0;
    std::string type;
};

struct GlbBufferView {
    size_t byte_offset = 0;
    size_t byte_length = 0;
    size_t byte_stride = 0;
};

Mat4 NodeLocalMatrix(const Json& node) {
    if (const Json* m = node.Find("matrix"); m && m->kind == Json::Kind::Array && m->items.size() == 16u) {
        // glTF stores column-major; transpose into row-major Mat4
        Mat4 out = Mat4::identity();
        for (int col = 0; col < 4; ++col) {
            for (int row = 0; row < 4; ++row) {
                out.m[row][col] = static_cast<float>(JsonNum(&m->items[static_cast<size_t>(col * 4 + row)], row == col ? 1.0 : 0.0));
            }
        }
        return out;
    }
    const Vec3 t = JsonVec3(&node, "translation", { 0.0f, 0.0f, 0.0f });
    const Vec3 s = JsonVec3(&node, "scale", { 1.0f, 1.0f, 1.0f });
    Vec4 q = JsonVec4(&node, "rotation", { 0.0f, 0.0f, 0.0f, 1.0f });
    // Build row-major T * R * S (applying S then R then T for row-vector v * M)
    const float xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z;
    const float xy = q.x * q.y, xz = q.x * q.z, yz = q.y * q.z;
    const float wx = q.w * q.x, wy = q.w * q.y, wz = q.w * q.z;
    Mat4 r = Mat4::identity();
    // Transpose of column-major quat matrix -> row-vector convention
    r.m[0][0] = 1.0f - 2.0f * (yy + zz); r.m[0][1] = 2.0f * (xy + wz);        r.m[0][2] = 2.0f * (xz - wy);
    r.m[1][0] = 2.0f * (xy - wz);        r.m[1][1] = 1.0f - 2.0f * (xx + zz); r.m[1][2] = 2.0f * (yz + wx);
    r.m[2][0] = 2.0f * (xz + wy);        r.m[2][1] = 2.0f * (yz - wx);        r.m[2][2] = 1.0f - 2.0f * (xx + yy);
    Mat4 sm = Mat4::scale(s);
    Mat4 tm = Mat4::translation(t);
    return sm * r * tm;
}

Vec3 TransformPoint(const Vec3& p, const Mat4& m) {
    return {
        p.x * m.m[0][0] + p.y * m.m[1][0] + p.z * m.m[2][0] + m.m[3][0],
        p.x * m.m[0][1] + p.y * m.m[1][1] + p.z * m.m[2][1] + m.m[3][1],
        p.x * m.m[0][2] + p.y * m.m[1][2] + p.z * m.m[2][2] + m.m[3][2],
    };
}

Vec3 TransformNormal(const Vec3& n, const Mat4& m) {
    Vec3 r{
        n.x * m.m[0][0] + n.y * m.m[1][0] + n.z * m.m[2][0],
        n.x * m.m[0][1] + n.y * m.m[1][1] + n.z * m.m[2][1],
        n.x * m.m[0][2] + n.y * m.m[1][2] + n.z * m.m[2][2],
    };
    const float len = std::sqrt(r.x * r.x + r.y * r.y + r.z * r.z);
    return len > 1e-6f ? Vec3{ r.x / len, r.y / len, r.z / len } : Vec3{ 0.0f, 1.0f, 0.0f };
}

} // namespace

std::vector<MapCatalogEntry> ScanOpenMaps(const std::string& assets_root) {
    std::vector<MapCatalogEntry> out;
    const fs::path maps_dir = ResolveAssetsRoot(assets_root) / "maps";
    std::error_code ec;
    if (!fs::exists(maps_dir, ec)) return out;
    for (const fs::directory_entry& e : fs::directory_iterator(maps_dir, ec)) {
        if (!e.is_directory(ec)) continue;
        if (!fs::exists(e.path() / "level.json", ec)) continue;
        MapCatalogEntry m;
        m.mod_name = "Turncoat";
        m.map_name = e.path().filename().string();
        m.max_coop_size = 64;
        m.is_tc = true;
        m.supports_rush = false;
        out.push_back(std::move(m));
    }
    std::sort(out.begin(), out.end(), [](const MapCatalogEntry& a, const MapCatalogEntry& b) {
        return a.map_name < b.map_name;
    });
    return out;
}

bool LoadGlbMesh(const fs::path& glb_path,
                 LoadedMesh& out_mesh,
                 std::vector<TextureData>& io_textures,
                 bool load_textures,
                 std::string* out_error) {
    std::vector<uint8_t> raw;
    if (!ReadFileBytes(glb_path, raw) || raw.size() < 20u) {
        if (out_error) *out_error = "Failed to read GLB: " + glb_path.string();
        return false;
    }
    uint32_t magic = 0, version = 0, total_len = 0;
    std::memcpy(&magic, raw.data() + 0, 4);
    std::memcpy(&version, raw.data() + 4, 4);
    std::memcpy(&total_len, raw.data() + 8, 4);
    if (magic != 0x46546C67u || version != 2u || total_len > raw.size()) {
        if (out_error) *out_error = "Invalid GLB header: " + glb_path.string();
        return false;
    }

    std::string_view json_view;
    const uint8_t* bin_data = nullptr;
    size_t bin_size = 0;
    size_t off = 12u;
    while (off + 8u <= total_len) {
        uint32_t clen = 0, ctype = 0;
        std::memcpy(&clen, raw.data() + off, 4);
        std::memcpy(&ctype, raw.data() + off + 4, 4);
        off += 8u;
        if (off + clen > total_len) break;
        if (ctype == 0x4E4F534Au) json_view = std::string_view(reinterpret_cast<const char*>(raw.data() + off), clen);
        else if (ctype == 0x004E4942u) { bin_data = raw.data() + off; bin_size = clen; }
        off += clen;
    }
    Json doc;
    if (json_view.empty() || !Json::Read(json_view, doc) || doc.kind != Json::Kind::Object) {
        if (out_error) *out_error = "Invalid GLB JSON chunk: " + glb_path.string();
        return false;
    }

    std::vector<GlbBufferView> views;
    if (const Json* arr = doc.Find("bufferViews"); arr && arr->kind == Json::Kind::Array) {
        for (const Json& v : arr->items) {
            views.push_back({
                static_cast<size_t>(JsonInt(&v, "byteOffset", 0)),
                static_cast<size_t>(JsonInt(&v, "byteLength", 0)),
                static_cast<size_t>(JsonInt(&v, "byteStride", 0)),
            });
        }
    }
    std::vector<GlbAccessor> accs;
    if (const Json* arr = doc.Find("accessors"); arr && arr->kind == Json::Kind::Array) {
        for (const Json& a : arr->items) {
            accs.push_back({
                JsonInt(&a, "bufferView", -1),
                static_cast<size_t>(JsonInt(&a, "byteOffset", 0)),
                JsonInt(&a, "componentType", 0),
                static_cast<size_t>(JsonInt(&a, "count", 0)),
                a.Text("type"),
            });
        }
    }

    // Decode images (external URI or embedded bufferView) with deduplication by name/path
    std::vector<int32_t> img_tex_ids;
    if (const Json* imgs = doc.Find("images"); imgs && imgs->kind == Json::Kind::Array) {
        img_tex_ids.assign(imgs->items.size(), -1);
#ifndef TURNCOAT_SERVER
        if (load_textures) {
            auto find_existing = [&](const std::string& key) -> int32_t {
                for (size_t ti = 0; ti < io_textures.size(); ++ti) {
                    if (io_textures[ti].name == key) return static_cast<int32_t>(ti);
                }
                return -1;
            };
            const fs::path base_dir = glb_path.parent_path();
            for (size_t i = 0; i < imgs->items.size(); ++i) {
                const std::string uri = imgs->items[i].Text("uri");
                const std::string img_name = imgs->items[i].Text("name");
                if (!uri.empty()) {
                    const fs::path tp = (base_dir / uri).lexically_normal();
                    const std::string key = ToLower(tp.filename().string());
                    if (const int32_t ex = find_existing(key); ex >= 0) { img_tex_ids[i] = ex; continue; }
                    std::vector<uint8_t> fbytes;
                    TextureData td;
                    if (ReadFileBytes(tp, fbytes) && DecodeImageWic(fbytes.data(), fbytes.size(), td, key)) {
                        img_tex_ids[i] = static_cast<int32_t>(io_textures.size());
                        io_textures.push_back(std::move(td));
                    }
                    continue;
                }
                if (!bin_data) continue;
                const int bv = JsonInt(&imgs->items[i], "bufferView", -1);
                if (bv < 0 || static_cast<size_t>(bv) >= views.size()) continue;
                const auto& v = views[static_cast<size_t>(bv)];
                if (v.byte_offset + v.byte_length > bin_size) continue;
                const std::string low_name = ToLower(img_name);
                const bool is_shared_pbr = !low_name.empty() &&
                    (low_name.find("_color") != std::string::npos || low_name.find("_normal") != std::string::npos);
                const std::string key = is_shared_pbr
                    ? low_name
                    : (ToLower(glb_path.stem().string()) + "_" + (low_name.empty() ? ("img" + std::to_string(i)) : low_name));
                if (const int32_t ex = find_existing(key); ex >= 0) { img_tex_ids[i] = ex; continue; }
                TextureData td;
                if (DecodeImageWic(bin_data + v.byte_offset, v.byte_length, td, key)) {
                    img_tex_ids[i] = static_cast<int32_t>(io_textures.size());
                    io_textures.push_back(std::move(td));
                }
            }
        }
#else
        (void)load_textures;
        (void)io_textures;
#endif
    }

    std::vector<int32_t> gltf_tex_to_id;
    if (const Json* texs = doc.Find("textures"); texs && texs->kind == Json::Kind::Array) {
        for (const Json& t : texs->items) {
            const int src_i = JsonInt(&t, "source", -1);
            gltf_tex_to_id.push_back((src_i >= 0 && static_cast<size_t>(src_i) < img_tex_ids.size()) ? img_tex_ids[static_cast<size_t>(src_i)] : -1);
        }
    }

    struct MatInfo {
        std::string name;
        Vec4 base_color{ 0.75f, 0.75f, 0.75f, 1.0f };
        int32_t diffuse_id = -1;
        int32_t normal_id = -1;
        int32_t surface_id = -1;
        float roughness = 0.8f;
        float metallic = 0.0f;
        bool double_sided = false;
    };
    std::vector<MatInfo> mats;
    if (const Json* marr = doc.Find("materials"); marr && marr->kind == Json::Kind::Array) {
        for (const Json& m : marr->items) {
            MatInfo mi;
            mi.name = m.Text("name");
            mi.double_sided = JsonBool(&m, "doubleSided", false);
            if (const Json* pbr = m.Find("pbrMetallicRoughness"); pbr && pbr->kind == Json::Kind::Object) {
                mi.base_color = JsonVec4(pbr, "baseColorFactor", mi.base_color);
                mi.roughness = JsonFloat(pbr, "roughnessFactor", 0.8f);
                mi.metallic = JsonFloat(pbr, "metallicFactor", 0.0f);
                if (const Json* bt = pbr->Find("baseColorTexture"); bt && bt->kind == Json::Kind::Object) {
                    const int ti = JsonInt(bt, "index", -1);
                    if (ti >= 0 && static_cast<size_t>(ti) < gltf_tex_to_id.size()) mi.diffuse_id = gltf_tex_to_id[static_cast<size_t>(ti)];
                }
                if (const Json* st = pbr->Find("metallicRoughnessTexture"); st && st->kind == Json::Kind::Object) {
                    const int ti = JsonInt(st, "index", -1);
                    if (ti >= 0 && static_cast<size_t>(ti) < gltf_tex_to_id.size()) mi.surface_id = gltf_tex_to_id[static_cast<size_t>(ti)];
                }
            }
            if (const Json* nt = m.Find("normalTexture"); nt && nt->kind == Json::Kind::Object) {
                const int ti = JsonInt(nt, "index", -1);
                if (ti >= 0 && static_cast<size_t>(ti) < gltf_tex_to_id.size()) mi.normal_id = gltf_tex_to_id[static_cast<size_t>(ti)];
            }
            mats.push_back(std::move(mi));
        }
    }

    auto read_floats = [&](int acc_idx, size_t elems_per_item) -> std::vector<float> {
        if (acc_idx < 0 || static_cast<size_t>(acc_idx) >= accs.size() || !bin_data) return {};
        const auto& a = accs[static_cast<size_t>(acc_idx)];
        if (a.buffer_view < 0 || static_cast<size_t>(a.buffer_view) >= views.size() || a.component_type != 5126) return {};
        const auto& v = views[static_cast<size_t>(a.buffer_view)];
        const size_t elem_bytes = elems_per_item * sizeof(float);
        const size_t stride = v.byte_stride ? v.byte_stride : elem_bytes;
        const size_t base = v.byte_offset + a.byte_offset;
        if (base + (a.count > 0 ? (a.count - 1) * stride + elem_bytes : 0) > bin_size) return {};
        std::vector<float> out(a.count * elems_per_item, 0.0f);
        for (size_t i = 0; i < a.count; ++i) {
            std::memcpy(out.data() + i * elems_per_item, bin_data + base + i * stride, elem_bytes);
        }
        return out;
    };

    auto read_indices = [&](int acc_idx, size_t vert_count) -> std::vector<uint32_t> {
        if (acc_idx < 0 || static_cast<size_t>(acc_idx) >= accs.size() || !bin_data) {
            std::vector<uint32_t> seq(vert_count);
            for (size_t i = 0; i < vert_count; ++i) seq[i] = static_cast<uint32_t>(i);
            return seq;
        }
        const auto& a = accs[static_cast<size_t>(acc_idx)];
        if (a.buffer_view < 0 || static_cast<size_t>(a.buffer_view) >= views.size()) return {};
        const auto& v = views[static_cast<size_t>(a.buffer_view)];
        const size_t base = v.byte_offset + a.byte_offset;
        std::vector<uint32_t> out(a.count, 0u);
        if (a.component_type == 5123) { // uint16
            const size_t stride = v.byte_stride ? v.byte_stride : 2u;
            if (base + (a.count > 0 ? (a.count - 1) * stride + 2u : 0) > bin_size) return {};
            for (size_t i = 0; i < a.count; ++i) {
                uint16_t idx = 0;
                std::memcpy(&idx, bin_data + base + i * stride, 2u);
                out[i] = idx;
            }
        } else if (a.component_type == 5125) { // uint32
            const size_t stride = v.byte_stride ? v.byte_stride : 4u;
            if (base + (a.count > 0 ? (a.count - 1) * stride + 4u : 0) > bin_size) return {};
            for (size_t i = 0; i < a.count; ++i) {
                uint32_t idx = 0;
                std::memcpy(&idx, bin_data + base + i * stride, 4u);
                out[i] = idx;
            }
        } else if (a.component_type == 5121) { // uint8
            const size_t stride = v.byte_stride ? v.byte_stride : 1u;
            if (base + (a.count > 0 ? (a.count - 1) * stride + 1u : 0) > bin_size) return {};
            for (size_t i = 0; i < a.count; ++i) out[i] = bin_data[base + i * stride];
        }
        return out;
    };

    auto read_joints_u8 = [&](int acc_idx) -> std::vector<uint8_t> {
        if (acc_idx < 0 || static_cast<size_t>(acc_idx) >= accs.size() || !bin_data) return {};
        const auto& a = accs[static_cast<size_t>(acc_idx)];
        if (a.buffer_view < 0 || static_cast<size_t>(a.buffer_view) >= views.size()) return {};
        const auto& v = views[static_cast<size_t>(a.buffer_view)];
        const size_t base = v.byte_offset + a.byte_offset;
        std::vector<uint8_t> out(a.count * 4u, 0u);
        if (a.component_type == 5121) { // uint8 VEC4
            const size_t stride = v.byte_stride ? v.byte_stride : 4u;
            if (base + (a.count > 0 ? (a.count - 1) * stride + 4u : 0) > bin_size) return {};
            for (size_t i = 0; i < a.count; ++i) {
                std::memcpy(out.data() + i * 4u, bin_data + base + i * stride, 4u);
            }
        } else if (a.component_type == 5123) { // uint16 VEC4
            const size_t stride = v.byte_stride ? v.byte_stride : 8u;
            if (base + (a.count > 0 ? (a.count - 1) * stride + 8u : 0) > bin_size) return {};
            for (size_t i = 0; i < a.count; ++i) {
                uint16_t tmp[4]{};
                std::memcpy(tmp, bin_data + base + i * stride, 8u);
                for (int k = 0; k < 4; ++k) out[i * 4u + k] = static_cast<uint8_t>(std::min<uint16_t>(tmp[k], 255u));
            }
        }
        return out;
    };

    auto read_weights_u8 = [&](int acc_idx) -> std::vector<uint8_t> {
        if (acc_idx < 0 || static_cast<size_t>(acc_idx) >= accs.size() || !bin_data) return {};
        const auto& a = accs[static_cast<size_t>(acc_idx)];
        if (a.buffer_view < 0 || static_cast<size_t>(a.buffer_view) >= views.size()) return {};
        const auto& v = views[static_cast<size_t>(a.buffer_view)];
        const size_t base = v.byte_offset + a.byte_offset;
        std::vector<uint8_t> out(a.count * 4u, 0u);
        if (a.component_type == 5126) { // float VEC4
            const size_t stride = v.byte_stride ? v.byte_stride : 16u;
            if (base + (a.count > 0 ? (a.count - 1) * stride + 16u : 0) > bin_size) return {};
            for (size_t i = 0; i < a.count; ++i) {
                float wf[4]{};
                std::memcpy(wf, bin_data + base + i * stride, 16u);
                float sum = wf[0] + wf[1] + wf[2] + wf[3];
                if (sum <= 1e-6f) { wf[0] = 1.0f; wf[1] = wf[2] = wf[3] = 0.0f; sum = 1.0f; }
                int rem = 255;
                for (int k = 0; k < 3; ++k) {
                    int q = static_cast<int>(std::lround(std::clamp(wf[k] / sum, 0.0f, 1.0f) * 255.0f));
                    q = std::clamp(q, 0, rem);
                    out[i * 4u + k] = static_cast<uint8_t>(q);
                    rem -= q;
                }
                out[i * 4u + 3] = static_cast<uint8_t>(std::clamp(rem, 0, 255));
            }
        } else if (a.component_type == 5121) { // uint8 VEC4
            const size_t stride = v.byte_stride ? v.byte_stride : 4u;
            if (base + (a.count > 0 ? (a.count - 1) * stride + 4u : 0) > bin_size) return {};
            for (size_t i = 0; i < a.count; ++i) {
                std::memcpy(out.data() + i * 4u, bin_data + base + i * stride, 4u);
            }
        } else if (a.component_type == 5123) { // uint16 VEC4
            const size_t stride = v.byte_stride ? v.byte_stride : 8u;
            if (base + (a.count > 0 ? (a.count - 1) * stride + 8u : 0) > bin_size) return {};
            for (size_t i = 0; i < a.count; ++i) {
                uint16_t wu[4]{};
                std::memcpy(wu, bin_data + base + i * stride, 8u);
                for (int k = 0; k < 4; ++k) out[i * 4u + k] = static_cast<uint8_t>(wu[k] >> 8);
            }
        }
        return out;
    };

    // Optional glTF skin joint node names (for exact bone-name mapping to TcSkeleton)
    std::vector<std::string> gltf_joint_names;
    const Json* skins_arr = doc.Find("skins");
    const Json* nodes_arr_skin = doc.Find("nodes");
    if (skins_arr && skins_arr->kind == Json::Kind::Array && !skins_arr->items.empty() &&
        nodes_arr_skin && nodes_arr_skin->kind == Json::Kind::Array) {
        const Json* jarr = skins_arr->items[0].Find("joints");
        if (jarr && jarr->kind == Json::Kind::Array) {
            gltf_joint_names.reserve(jarr->items.size());
            for (const Json& jv : jarr->items) {
                int ni = static_cast<int>(JsonNum(&jv, -1.0));
                if (ni >= 0 && static_cast<size_t>(ni) < nodes_arr_skin->items.size()) {
                    const Json* nname = nodes_arr_skin->items[static_cast<size_t>(ni)].Find("name");
                    gltf_joint_names.push_back((nname && nname->kind == Json::Kind::String) ? nname->text : "");
                } else {
                    gltf_joint_names.emplace_back();
                }
            }
        }
    }

    out_mesh = LoadedMesh{};
    out_mesh.name = glb_path.stem().string();
    out_mesh.bounds.min_pt = { 1e9f, 1e9f, 1e9f };
    out_mesh.bounds.max_pt = { -1e9f, -1e9f, -1e9f };

    const Json* meshes_arr = doc.Find("meshes");
    if (!meshes_arr || meshes_arr->kind != Json::Kind::Array) return false;

    auto append_mesh = [&](int mesh_idx, const Mat4& world_m) {
        if (mesh_idx < 0 || static_cast<size_t>(mesh_idx) >= meshes_arr->items.size()) return;
        const Json& m = meshes_arr->items[static_cast<size_t>(mesh_idx)];
        const Json* prims = m.Find("primitives");
        if (!prims || prims->kind != Json::Kind::Array) return;
        for (const Json& prim : prims->items) {
            const Json* attrs = prim.Find("attributes");
            if (!attrs || attrs->kind != Json::Kind::Object) continue;
            const auto pos = read_floats(JsonInt(attrs, "POSITION", -1), 3);
            if (pos.empty()) continue;
            const size_t nv = pos.size() / 3u;
            const auto nrm = read_floats(JsonInt(attrs, "NORMAL", -1), 3);
            const auto uv = read_floats(JsonInt(attrs, "TEXCOORD_0", -1), 2);
            const auto jnt = read_joints_u8(JsonInt(attrs, "JOINTS_0", -1));
            const auto wgt = read_weights_u8(JsonInt(attrs, "WEIGHTS_0", -1));
            const auto idx = read_indices(JsonInt(&prim, "indices", -1), nv);
            if (idx.size() < 3u) continue;

            const uint32_t base_v = static_cast<uint32_t>(out_mesh.vertices.size());
            const uint32_t base_i = static_cast<uint32_t>(out_mesh.indices.size());
            out_mesh.vertices.reserve(out_mesh.vertices.size() + nv);
            const bool prim_skinned = (jnt.size() == nv * 4u && wgt.size() == nv * 4u && !gltf_joint_names.empty());
            if (prim_skinned) {
                out_mesh.skin_vertices.reserve(out_mesh.vertices.size() + nv);
            }
            for (size_t i = 0; i < nv; ++i) {
                Vec3 p_rh{ pos[i * 3 + 0], pos[i * 3 + 1], pos[i * 3 + 2] };
                p_rh = TransformPoint(p_rh, world_m);
                // Convert glTF RH -> D3D LH (negate Z)
                Vec3 p_lh{ p_rh.x, p_rh.y, -p_rh.z };
                Vec3 n_rh = (nrm.size() == nv * 3u) ? Vec3{ nrm[i * 3 + 0], nrm[i * 3 + 1], nrm[i * 3 + 2] } : Vec3{ 0.0f, 1.0f, 0.0f };
                n_rh = TransformNormal(n_rh, world_m);
                Vec3 n_lh{ n_rh.x, n_rh.y, -n_rh.z };
                Vec2 t0 = (uv.size() == nv * 2u) ? Vec2{ uv[i * 2 + 0], uv[i * 2 + 1] } : Vec2{ 0.0f, 0.0f };
                MeshVertex mv{};
                mv.pos = p_lh;
                mv.normal = n_lh;
                mv.uv = t0;
                mv.tangent = { 1.0f, 0.0f, 0.0f, 1.0f };
                out_mesh.vertices.push_back(mv);
                if (prim_skinned) {
                    SkinVertexData sv{};
                    for (int k = 0; k < 4; ++k) {
                        sv.bone_indices[k] = jnt[i * 4u + k];
                        sv.bone_weights[k] = wgt[i * 4u + k];
                    }
                    out_mesh.skin_vertices.push_back(sv);
                }
                out_mesh.bounds.min_pt.x = std::min(out_mesh.bounds.min_pt.x, p_lh.x);
                out_mesh.bounds.min_pt.y = std::min(out_mesh.bounds.min_pt.y, p_lh.y);
                out_mesh.bounds.min_pt.z = std::min(out_mesh.bounds.min_pt.z, p_lh.z);
                out_mesh.bounds.max_pt.x = std::max(out_mesh.bounds.max_pt.x, p_lh.x);
                out_mesh.bounds.max_pt.y = std::max(out_mesh.bounds.max_pt.y, p_lh.y);
                out_mesh.bounds.max_pt.z = std::max(out_mesh.bounds.max_pt.z, p_lh.z);
            }
            if (prim_skinned) {
                out_mesh.has_skinning = true;
                out_mesh.inv_bind_poses_are_lh = true;
                out_mesh.is_x_mirrored_lh = false;
                // Stash joint names in skeleton_name (pipe-separated) so LoadOpenLevel can bind 1:1 to TcSkeleton!
                if (out_mesh.skeleton_name.empty()) {
                    for (size_t ji = 0; ji < gltf_joint_names.size(); ++ji) {
                        if (ji > 0) out_mesh.skeleton_name.push_back('|');
                        out_mesh.skeleton_name += gltf_joint_names[ji];
                    }
                }
            }
            // Flip triangle winding for RH -> LH
            out_mesh.indices.reserve(out_mesh.indices.size() + idx.size());
            for (size_t i = 0; i + 2 < idx.size(); i += 3) {
                out_mesh.indices.push_back(base_v + idx[i + 0]);
                out_mesh.indices.push_back(base_v + idx[i + 2]);
                out_mesh.indices.push_back(base_v + idx[i + 1]);
            }

            SubMesh sm{};
            sm.index_offset = base_i;
            sm.index_count = static_cast<uint32_t>(out_mesh.indices.size() - base_i);
            const int mat_idx = JsonInt(&prim, "material", -1);
            if (mat_idx >= 0 && static_cast<size_t>(mat_idx) < mats.size()) {
                const auto& mi = mats[static_cast<size_t>(mat_idx)];
                sm.material_id = static_cast<uint32_t>(mat_idx);
                sm.material_name = mi.name;
                sm.base_color = mi.base_color;
                sm.diffuse_tex_id = mi.diffuse_id;
                sm.normal_tex_id = mi.normal_id;
                sm.roughness_scale = mi.roughness;
                sm.metallic_scale = mi.metallic;
                sm.double_sided = mi.double_sided;
                if (mi.name == "own_gun") {             // our own guns, see tools/own_guns
                    sm.specular_tex_id = mi.surface_id;
                    sm.material_class = MaterialClass::OwnPictures;
                } else if (mi.name == "own_glass") {    // of their sights: a real one, which needs no dot painted onto it
                    sm.is_optic_glass = true;
                    sm.material_class = MaterialClass::OpticGlass;
                } else if (mi.name == "own_mark" || mi.name == "own_dot") {     // what one aims with there: hangs in the distance, wherever
                    sm.alpha_blend = true;                                      // the glass is. A ring with a dot, or the dot alone
                    sm.material_class = MaterialClass::SightMark;
                    sm.base_color.w = mi.name == "own_dot" ? 3.0f : 2.0f;
                }
            }
            out_mesh.submeshes.push_back(std::move(sm));
        }
    };

    const Json* nodes_arr = doc.Find("nodes");
    if (nodes_arr && nodes_arr->kind == Json::Kind::Array && !nodes_arr->items.empty()) {
        std::vector<bool> is_child(nodes_arr->items.size(), false);
        for (const Json& n : nodes_arr->items) {
            if (const Json* ch = n.Find("children"); ch && ch->kind == Json::Kind::Array) {
                for (const Json& c : ch->items) {
                    const int ci = static_cast<int>(std::llround(JsonNum(&c, -1)));
                    if (ci >= 0 && static_cast<size_t>(ci) < is_child.size()) is_child[static_cast<size_t>(ci)] = true;
                }
            }
        }
        auto visit = [&](auto&& self, int ni, const Mat4& parent_m) -> void {
            if (ni < 0 || static_cast<size_t>(ni) >= nodes_arr->items.size()) return;
            const Json& n = nodes_arr->items[static_cast<size_t>(ni)];
            const Mat4 wm = NodeLocalMatrix(n) * parent_m;
            const int mi = JsonInt(&n, "mesh", -1);
            if (mi >= 0) append_mesh(mi, wm);
            if (const Json* ch = n.Find("children"); ch && ch->kind == Json::Kind::Array) {
                for (const Json& c : ch->items) self(self, static_cast<int>(std::llround(JsonNum(&c, -1))), wm);
            }
        };
        for (size_t i = 0; i < nodes_arr->items.size(); ++i) {
            if (!is_child[i]) visit(visit, static_cast<int>(i), Mat4::identity());
        }
    } else {
        for (size_t i = 0; i < meshes_arr->items.size(); ++i) append_mesh(static_cast<int>(i), Mat4::identity());
    }

    return !out_mesh.vertices.empty() && !out_mesh.indices.empty();
}

const TcRules& OpenRulesFor(const std::string& map_name, const std::string& assets_root) {
    static std::mutex mtx;
    static std::map<std::string, TcRules> cache;
    std::lock_guard<std::mutex> lock(mtx);
    const std::string key = ToLower(map_name);
    if (auto it = cache.find(key); it != cache.end()) return it->second;

    TcRules rules;
    TcLevelInfo info;
    fs::path dir, jf;
    std::string txt;
    Json root;
    if (FindMapJson(map_name, assets_root, dir, jf) && ReadFileText(jf, txt) && Json::Read(txt, root)) {
        ParseLevelRulesAndInfo(root, map_name, rules, info);
    }
    return cache.emplace(key, std::move(rules)).first->second;
}

const TcLevelInfo& OpenLevelInfoFor(const std::string& map_name, const std::string& assets_root) {
    static std::mutex mtx;
    static std::map<std::string, TcLevelInfo> cache;
    std::lock_guard<std::mutex> lock(mtx);
    const std::string key = ToLower(map_name);
    if (auto it = cache.find(key); it != cache.end()) return it->second;

    TcRules rules;
    TcLevelInfo info;
    fs::path dir, jf;
    std::string txt;
    Json root;
    if (FindMapJson(map_name, assets_root, dir, jf) && ReadFileText(jf, txt) && Json::Read(txt, root)) {
        ParseLevelRulesAndInfo(root, map_name, rules, info);
    }
    return cache.emplace(key, std::move(info)).first->second;
}

bool LoadOpenLevel(const LoadLevelOptions& opts, LoadedLevel& out_level, std::string* out_error) {
    fs::path map_dir, jf;
    std::string map_to_load = opts.map_name;
    if (!FindMapJson(map_to_load, opts.game_root, map_dir, jf)) {
        const auto maps = ScanOpenMaps(opts.game_root);
        if (!maps.empty()) {
            map_to_load = maps.front().map_name;
            FindMapJson(map_to_load, opts.game_root, map_dir, jf);
        }
    }
    if (jf.empty()) {
        if (out_error) *out_error = "No open map found under assets/maps/ (requested '" + opts.map_name + "').";
        return false;
    }

    std::string txt;
    Json root;
    if (!ReadFileText(jf, txt) || !Json::Read(txt, root) || root.kind != Json::Kind::Object) {
        if (out_error) *out_error = "Failed to parse " + jf.string();
        return false;
    }

    out_level = LoadedLevel{};
    out_level.map_name = map_to_load;
    out_level.mod_name = "Turncoat";
    out_level.game_root = ResolveAssetsRoot(opts.game_root).string();
    out_level.tc_rules = true;
    out_level.in_town = true;

    auto rules = std::make_shared<TcRules>();
    TcLevelInfo info;
    ParseLevelRulesAndInfo(root, map_to_load, *rules, info);
    out_level.own_rules = rules;
    out_level.tc_place = info.place;

    // Populate ControlPointDefs & spawn points from Conquest flags so players & bots spawn inside the map
    for (const auto& f : rules->conquest.flags) {
        ControlPointDef cp{};
        cp.name = f.name_id;
        cp.pos = f.pos;
        cp.radius = 14.0f;
        cp.initial_team = f.owner;
        for (const auto& sp : f.spawns[0]) { cp.spawn_points.push_back(sp.pos); cp.spawn_yaws.push_back(sp.yaw); }
        for (const auto& sp : f.spawns[1]) { cp.spawn_points.push_back(sp.pos); cp.spawn_yaws.push_back(sp.yaw); }
        if (cp.spawn_points.empty()) cp.spawn_points.push_back(f.pos);
        out_level.control_points.push_back(std::move(cp));
    }

    const float ground_y = JsonFloat(&root, "ground_y", -2.0f);
    const float water_y = JsonFloat(&root, "water_y", -50.0f);
    const float terrain_size = JsonFloat(&root, "terrain_size", 512.0f);
    std::vector<TerrainKnot> z_profile;
    if (const Json* tprof = root.Find("terrain_profile_z"); tprof && tprof->kind == Json::Kind::Array) {
        for (const Json& k : tprof->items) {
            if (k.kind == Json::Kind::Array && k.items.size() >= 2u) {
                z_profile.push_back({
                    static_cast<float>(JsonNum(&k.items[0], 0.0)),
                    static_cast<float>(JsonNum(&k.items[1], ground_y))
                });
            }
        }
    }
    BuildFlatTerrain(out_level.terrain, terrain_size, ground_y, water_y, z_profile);
    out_level.terrain.sun_dir       = JsonVec3(&root, "sun_dir",       out_level.terrain.sun_dir);
    out_level.terrain.sun_color     = JsonVec3(&root, "sun_color",     out_level.terrain.sun_color);
    out_level.terrain.ambient_color = JsonVec3(&root, "ambient_color", out_level.terrain.ambient_color);
    out_level.terrain.sky_top       = JsonVec3(&root, "sky_top",       out_level.terrain.sky_top);
    out_level.terrain.sky_horizon   = JsonVec3(&root, "sky_horizon",   out_level.terrain.sky_horizon);
    out_level.terrain.fog_color     = JsonVec3(&root, "fog_color",     out_level.terrain.fog_color);
    out_level.terrain.fog_start     = JsonFloat(&root, "fog_start",    out_level.terrain.fog_start);
    out_level.terrain.fog_end       = JsonFloat(&root, "fog_end",      out_level.terrain.fog_end);

    // Load meshes declared in level.json
    std::map<std::string, int32_t> mesh_by_id;
    if (const Json* marr = root.Find("meshes"); marr && marr->kind == Json::Kind::Array) {
        for (const Json& m : marr->items) {
            if (m.kind != Json::Kind::Object) continue;
            const std::string id = m.Text("id");
            const std::string file = m.Text("file");
            if (id.empty() || file.empty()) continue;
            fs::path glb = map_dir / file;
            std::error_code ec;
            if (!fs::exists(glb, ec)) glb = ResolveAssetsRoot(opts.game_root) / file;
            LoadedMesh lm;
            std::string err;
            if (LoadGlbMesh(glb, lm, out_level.textures, opts.load_static_meshes, &err)) {
                lm.name = id;
                mesh_by_id[id] = static_cast<int32_t>(out_level.meshes.size());
                out_level.meshes.push_back(std::move(lm));
            } else {
                std::fprintf(stderr, "[Turncoat] WARN: %s\n", err.c_str());
            }
        }
    }

    // Create static placements
    if (const Json* parr = root.Find("placements"); parr && parr->kind == Json::Kind::Array) {
        for (const Json& p : parr->items) {
            if (p.kind != Json::Kind::Object) continue;
            const std::string mid = p.Text("mesh");
            const auto it = mesh_by_id.find(mid);
            if (it == mesh_by_id.end()) continue;

            StaticPlacement sp{};
            sp.mesh_id = it->second;
            sp.mesh_path = mid;
            sp.template_name = mid;
            sp.pos = JsonVec3(&p, "pos", {});
            sp.rotation_deg = JsonVec3(&p, "rot_deg", {});
            sp.scale = JsonVec3(&p, "scale", { 1.0f, 1.0f, 1.0f });
            sp.passable = JsonBool(&p, "passable", false);
            sp.transform = Mat4::scale(sp.scale)
                         * Mat4::rotation_z(deg_to_rad(sp.rotation_deg.z))
                         * Mat4::rotation_x(deg_to_rad(sp.rotation_deg.y))
                         * Mat4::rotation_y(deg_to_rad(sp.rotation_deg.x))
                         * Mat4::translation(sp.pos);
            const AABB& b = out_level.meshes[static_cast<size_t>(sp.mesh_id)].bounds;
            const Vec3 ext = (b.max_pt - b.min_pt) * 0.5f;
            sp.radius = std::max(1.0f, std::sqrt(ext.x * ext.x + ext.y * ext.y + ext.z * ext.z)
                                       * std::max({ sp.scale.x, sp.scale.y, sp.scale.z }));
            out_level.static_placements.push_back(std::move(sp));
        }
    }

    // Parse static interior/street point lights
    if (const Json* larr = root.Find("lights"); larr && larr->kind == Json::Kind::Array) {
        for (const Json& l : larr->items) {
            if (l.kind != Json::Kind::Object) continue;
            StaticPointLightDef sl{};
            sl.pos = JsonVec3(&l, "pos", {});
            sl.color = JsonVec3(&l, "color", { 1.0f, 0.96f, 0.88f });
            sl.radius = static_cast<float>(JsonNum(l.Find("radius"), 16.0));
            sl.intensity = static_cast<float>(JsonNum(l.Find("intensity"), 1.6));
            out_level.static_lights.push_back(sl);
        }
    }

    // Load original modular 1P / 3P weapon .glb meshes for all 5 kits if present
    {
        struct WeaponKitSpec {
            const char* file;
            Vec3 sight;
            float rear_z;
            bool optic;
        };
        static constexpr WeaponKitSpec kSpecs[5] = {
            { "models/weapons/fp_assault.glb",  {  0.000f, 0.142f,  0.055f },  0.015f, true  },
            { "models/weapons/fp_support.glb",  {  0.019f, 0.172f, -0.050f }, -0.080f, true  }, // over its telescope, which has no glass
            { "models/weapons/fp_antitank.glb", {  0.004f, 0.188f, -0.100f }, -0.130f, true  }, // through both rings on top
            { "models/weapons/fp_sniper.glb",   {  0.000f, 0.145f, -0.060f }, -0.060f, true  },
            { "models/weapons/fp_medic.glb",    { -0.006f, 0.170f, -0.040f }, -0.040f, false },
        };
        // Our own guns (tools/own_guns), each in the place of the older one: what one aims along, and where that ends next to the eye
        struct OwnGunSpec {
            const char* name;
            Vec3 sight;
            float rear_z;
            bool optic;
        };
        static constexpr OwnGunSpec kOwn[kOwnGuns] = {
            { "assault",  { 0.0f, 0.1075f,  0.0740f },  0.0400f, true  },
            { "support",  { 0.0f, 0.0990f, -0.0360f }, -0.0400f, false },
            { "antitank", { 0.0f, 0.1075f,  0.0490f },  0.0490f, true  },
            { "sniper",   { 0.0f, 0.1075f, -0.1000f }, -0.1000f, true  },
            { "medic",    { 0.0f, 0.1010f, -0.0380f }, -0.0420f, false },
            { "pistol",   { 0.0f, 0.0586f, -0.0300f }, -0.0340f, false },
            { "launcher", { -0.0920f, 0.0740f, 0.1100f }, 0.1100f, true },
        };
        const fs::path assets_dir = ResolveAssetsRoot(opts.game_root);
        const auto load_own_gun = [&](size_t k) {
            const std::string base = std::string("models/weapons/own_") + kOwn[k].name;
            const fs::path near_path = assets_dir / (base + ".glb"), far_path = assets_dir / (base + "_far.glb");
            std::error_code ec;
            std::string err;
            LoadedMesh held, carried;
            if (!fs::exists(near_path, ec) || !fs::exists(far_path, ec)) return false;
            if (!LoadGlbMesh(near_path, held, out_level.textures, opts.load_static_meshes, &err) || !BindOwnGun(held)) return false;
            if (!LoadGlbMesh(far_path, carried, out_level.textures, opts.load_static_meshes, &err)) return false;
            carried.has_skinning = false;       // seen from outside it is all one piece
            carried.skin_vertices.clear();
            carried.skeleton_name.clear();
            held.name = base;
            carried.name = base + "_far";
            for (LoadedMesh* m : { &held, &carried }) {
                m->is_procedural_fallback = false;
                m->has_explicit_sight = true;
                m->fp_sight_anchor = kOwn[k].sight;
                m->fp_sight_rear_z = kOwn[k].rear_z;
                m->fp_has_optic_lens = kOwn[k].optic;
            }
            if (k == kOwnPistol || k == kOwnLauncher) {
                const size_t tube = static_cast<size_t>(KitGadgetId::AtLauncher);
                (k == kOwnPistol ? out_level.fp_sidearm_ant_mesh : out_level.fp_gadget_ant_meshes[tube]) = std::move(held);
                (k == kOwnPistol ? out_level.tp_sidearm_mesh : out_level.gadget_meshes[tube]) = std::move(carried);
                return true;
            }
            out_level.fp_weapon_meshes[k] = std::move(held);
            out_level.tp_weapon_meshes_t1[k] = carried;
            out_level.tp_weapon_meshes_t2[k] = std::move(carried);
            return true;
        };
        if (HasOwnHands()) for (const size_t k : { kOwnPistol, kOwnLauncher }) load_own_gun(k);
        size_t loaded_weapons = 0;
        for (size_t k = 0; k < 5u; ++k) {
            if (load_own_gun(k)) {
                ++loaded_weapons;
                continue;
            }
            const fs::path wpath = assets_dir / kSpecs[k].file;
            std::error_code ec;
            if (!fs::exists(wpath, ec)) continue;
            LoadedMesh wm;
            std::string werr;
            if (LoadGlbMesh(wpath, wm, out_level.textures, opts.load_static_meshes, &werr)) {
                wm.name = kSpecs[k].file;
                wm.is_procedural_fallback = false;
                wm.has_explicit_sight = true;
                wm.fp_sight_anchor = kSpecs[k].sight;
                wm.fp_sight_rear_z = kSpecs[k].rear_z;
                wm.fp_has_optic_lens = kSpecs[k].optic;
                if (k == 1u || k == 2u) {
                    // These two were modelled the other way round, with their muzzles towards the shoulder. Mirrored, so that the belt
                    // comes from the left.
                    for (auto& v : wm.vertices) {
                        v.pos.z = -v.pos.z;
                        v.normal.z = -v.normal.z;
                        v.tangent = { v.tangent.x, v.tangent.y, -v.tangent.z, -v.tangent.w };
                    }
                    for (size_t t = 0; t + 2u < wm.indices.size(); t += 3u) std::swap(wm.indices[t + 1u], wm.indices[t + 2u]);
                    wm.bounds = AABB{};
                    for (const auto& v : wm.vertices) wm.bounds.expand(v.pos);
                }
                out_level.fp_weapon_meshes[k] = wm;
                if (k == 1u) { // the player's own hands do not move along a gun: its grip and its handguard go where they are
                    constexpr float kToHands = 0.27f;
                    LoadedMesh& own = out_level.fp_weapon_meshes[k];
                    for (auto& v : own.vertices) v.pos.z += kToHands;
                    own.bounds.min_pt.z += kToHands;
                    own.bounds.max_pt.z += kToHands;
                }
                LoosenMagazine(out_level.fp_weapon_meshes[k], k);
                out_level.tp_weapon_meshes_t1[k] = wm;
                out_level.tp_weapon_meshes_t2[k] = std::move(wm);
                ++loaded_weapons;
            }
        }
        if (loaded_weapons > 0) {
            std::printf("[Turncoat] Loaded %zu/5 open weapon .glb kits\n", loaded_weapons);
        }

        // The player's own arms: those with elbows and fingers, which hold each gun as it wants to be held
        const auto load_own_arms = [&](const char* file, const char* name, LoadedMesh& out) {
            const fs::path path = assets_dir / file;
            std::error_code ec;
            std::string err;
            LoadedMesh arms;
            if (!HasOwnHands() || !fs::exists(path, ec) || !LoadGlbMesh(path, arms, out_level.textures, opts.load_static_meshes, &err)) return false;
            if (!BindOwnArms(arms)) return false;
            arms.name = name;
            arms.is_procedural_fallback = false;
            out = std::move(arms);
            return true;
        };
        const bool own_arms = load_own_arms("models/weapons/own_arms_t1.glb", "own_arms_t1", out_level.fp_arms_mesh_t1) &&
                              load_own_arms("models/weapons/own_arms_t2.glb", "own_arms_t2", out_level.fp_arms_mesh_t2);

        // Load original CC0 MPFB2 1P gloved tactical arms/hands (T1 Coalition & T2 OPFOR) if present
        if (!own_arms) {
            out_level.fp_arms_mesh_t1 = LoadedMesh{};
            const fs::path a1 = assets_dir / "models/weapons/fp_arms_t1.glb";
            const fs::path a2 = assets_dir / "models/weapons/fp_arms_t2.glb";
            std::error_code aec;
            std::string aerr;
            if (fs::exists(a1, aec) && LoadGlbMesh(a1, out_level.fp_arms_mesh_t1, out_level.textures, opts.load_static_meshes, &aerr)) {
                out_level.fp_arms_mesh_t1.name = "fp_arms_t1";
                out_level.fp_arms_mesh_t1.is_procedural_fallback = false;
            }
            if (fs::exists(a2, aec) && LoadGlbMesh(a2, out_level.fp_arms_mesh_t2, out_level.textures, opts.load_static_meshes, &aerr)) {
                out_level.fp_arms_mesh_t2.name = "fp_arms_t2";
                out_level.fp_arms_mesh_t2.is_procedural_fallback = false;
            }
        }

        // Load open 54-bone MPFB2 soldier skeleton if present so skinned .glb soldiers bind 1:1 to GPU skinning!
        TcSkeleton open_skel;
        const bool has_open_skel = LoadTcSkeleton("tc_mpfb2_54", open_skel, true, true, "");

        // Orient MPFB2-skinned TRELLIS.2 soldier (+Z forward in engine LH), bind glTF joints 1:1 to TcSkeleton,
        // and tag anatomical partIds (v.tangent.w) as clean fallback.
        auto tag_and_pose_soldier = [&](LoadedMesh& m) {
            m.bounds = AABB{};
            for (auto& v : m.vertices) {
                // 1. Rotate 180 deg around Y so TRELLIS.2 front (-Z after glTF LH Z-flip) faces engine +Z forward!
                v.pos.x = -v.pos.x;
                v.pos.z = -v.pos.z;
                v.normal.x = -v.normal.x;
                v.normal.z = -v.normal.z;
                v.tangent.x = -v.tangent.x;
                v.tangent.z = -v.tangent.z;

                const Vec3 p0 = v.pos;
                const float ax = std::abs(p0.x);

                // 2. Fallback anatomical partId tagging
                float part_id = 0.0f;
                const bool is_arm_vert = (p0.y >= 1.04f && p0.y <= 1.48f && p0.z > 0.14f) ||
                                         (p0.y >= 1.12f && p0.y <= 1.48f && ax > 0.20f);
                if (p0.y >= 1.48f && ax < 0.24f && p0.z < 0.22f) {
                    part_id = 1.0f; // Head / Helmet
                } else if (is_arm_vert) {
                    part_id = (p0.z > 0.32f || p0.x < 0.0f) ? 4.0f : 5.0f;
                } else if (p0.y < 0.88f) {
                    part_id = (p0.x < 0.0f) ? 2.0f : 3.0f; // Left (-X) / Right (+X) Leg
                }
                v.tangent.w = part_id;
                m.bounds.expand(v.pos);
            }

            // 3. Bind glTF JOINTS_0 + WEIGHTS_0 directly to our 54-bone open TcSkeleton!
            if (has_open_skel && m.has_skinning && m.skin_vertices.size() == m.vertices.size() && !m.skeleton_name.empty()) {
                std::vector<uint8_t> joint_remap;
                size_t pos = 0;
                while (pos <= m.skeleton_name.size()) {
                    size_t bar = m.skeleton_name.find('|', pos);
                    std::string jname = (bar == std::string::npos)
                        ? m.skeleton_name.substr(pos)
                        : m.skeleton_name.substr(pos, bar - pos);
                    int32_t sk = open_skel.find_bone(jname);
                    joint_remap.push_back(sk >= 0 ? static_cast<uint8_t>(sk) : 0u);
                    if (bar == std::string::npos) break;
                    pos = bar + 1;
                }
                for (auto& sv : m.skin_vertices) {
                    for (int k = 0; k < 4; ++k) {
                        uint8_t j = sv.bone_indices[k];
                        sv.bone_indices[k] = (j < joint_remap.size()) ? joint_remap[j] : 0u;
                    }
                }
                const size_t nb = open_skel.bone_names.size();
                m.inv_bind_poses = open_skel.inv_bind_poses;
                m.mesh_bone_to_skeleton.resize(nb);
                for (size_t b = 0; b < nb; ++b) m.mesh_bone_to_skeleton[b] = static_cast<uint32_t>(b);
                m.skeleton_name = open_skel.name;
                m.inv_bind_poses_are_lh = true;
                m.is_x_mirrored_lh = false;
                FitSoldierArms(m); // the arms of the models hang in another way than those of the skeleton
            }
        };

        // Load all 8 original per-class soldier models (4 Coalition + 4 OPFOR) into soldier_variant_meshes
        static constexpr const char* kClassFiles[2][4] = {
            { "models/characters/t1_assault.glb", "models/characters/t1_engineer.glb",
              "models/characters/t1_support.glb", "models/characters/t1_recon.glb" },
            { "models/characters/t2_assault.glb", "models/characters/t2_engineer.glb",
              "models/characters/t2_support.glb", "models/characters/t2_recon.glb" },
        };
        for (int t = 0; t < 2; ++t) {
            for (int c = 0; c < 4; ++c) {
                for (int v = 0; v < 4; ++v) out_level.soldier_variant_map[t][c][v] = -1;
            }
        }
        size_t loaded_class_soldiers = 0;
        for (int t = 0; t < 2; ++t) {
            for (int c = 0; c < 4; ++c) {
                const fs::path cpath = assets_dir / kClassFiles[t][c];
                std::error_code cec;
                if (!fs::exists(cpath, cec)) continue;
                LoadedMesh sm;
                std::string serr;
                if (LoadGlbMesh(cpath, sm, out_level.textures, opts.load_static_meshes, &serr)) {
                    sm.name = kClassFiles[t][c];
                    sm.is_procedural_fallback = false;
                    tag_and_pose_soldier(sm);
                    const int32_t idx = static_cast<int32_t>(out_level.soldier_variant_meshes.size());
                    out_level.soldier_variant_meshes.push_back(std::move(sm));
                    out_level.soldier_variant_map[t][c][0] = idx;
                    ++loaded_class_soldiers;
                }
            }
        }
        if (loaded_class_soldiers > 0) {
            std::printf("[Turncoat] Loaded %zu/8 distinct per-class soldier .glb models\n", loaded_class_soldiers);
        }

        // Load fallback team soldier meshes (T1 Coalition & T2 OPFOR) if present
        const fs::path t1_path = assets_dir / "models/characters/soldier_t1.glb";
        const fs::path t2_path = assets_dir / "models/characters/soldier_t2.glb";
        std::error_code ec;
        if (fs::exists(t1_path, ec)) {
            LoadedMesh sm;
            std::string serr;
            if (LoadGlbMesh(t1_path, sm, out_level.textures, opts.load_static_meshes, &serr)) {
                sm.name = "soldier_t1";
                sm.is_procedural_fallback = false;
                tag_and_pose_soldier(sm);
                out_level.soldier_mesh_t1 = std::move(sm);
            }
        }
        if (fs::exists(t2_path, ec)) {
            LoadedMesh sm;
            std::string serr;
            if (LoadGlbMesh(t2_path, sm, out_level.textures, opts.load_static_meshes, &serr)) {
                sm.name = "soldier_t2";
                sm.is_procedural_fallback = false;
                tag_and_pose_soldier(sm);
                out_level.soldier_mesh_t2 = std::move(sm);
            }
        }
    }

    std::printf("[Turncoat] Loaded open map '%s': %zu meshes, %zu textures, %zu placements, %zu lights, %zu Conquest flags\n",
                map_to_load.c_str(), out_level.meshes.size(), out_level.textures.size(),
                out_level.static_placements.size(), out_level.static_lights.size(), rules->conquest.flags.size());
    return true;
}

bool LoadOpenAudioPack(TcAudioPack& out_pack, const std::string& assets_root) {
    out_pack = TcAudioPack{};
    const fs::path audio_dir = ResolveAssetsRoot(assets_root) / "audio";
    std::error_code ec;
    if (!fs::exists(audio_dir, ec)) return false;

    for (const fs::directory_entry& e : fs::recursive_directory_iterator(audio_dir, ec)) {
        if (!e.is_regular_file(ec)) continue;
        if (ToLower(e.path().extension().string()) != ".wav") continue;
        std::vector<uint8_t> bytes;
        WavSoundData wav;
        if (ReadFileBytes(e.path(), bytes) && ParseWav(bytes.data(), bytes.size(), wav, e.path().filename().string())) {
            out_pack.clips[ToLower(e.path().stem().string())] = std::move(wav);
            ++out_pack.from_cache_count;
        }
    }
    return !out_pack.clips.empty();
}

} // namespace turncoat::assets

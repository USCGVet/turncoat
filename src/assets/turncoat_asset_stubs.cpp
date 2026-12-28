// Turncoat open-engine asset stubs.
// Keeps the ported engine compiling and linking cleanly without any proprietary
// retail archive readers or decryption code. Open-format (.glb/.wav/.png/JSON)
// loaders under assets/ replace these stubs incrementally.

#include "tc2_level_loader.h"
#include "tc_ant_decoder.h"
#include "tc_arsenal_loader.h"
#include "tc_arsenal_models.h"
#include "tc_data_reader.h"
#include "tc_turncoat_loader.h"
#include "tc_held_pose.h"
#include "tc_level_info.h"
#include "tc_people_paint.h"
#include "tc_rules_loader.h"
#include "tc_soldier_moves.h"
#include "tc_sound_library.h"
#include "tc_ui_assets.h"
#include "tc_wheels_loader.h"
#include "game_folders.h"
#include "turncoat_open_loader.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace turncoat::assets {

namespace {

std::filesystem::path TurncoatAssetsDir() {
    std::error_code ec;
    const auto local = std::filesystem::current_path(ec) / "assets";
    if (!ec && std::filesystem::exists(local, ec)) return local;
    return std::filesystem::path("assets");
}

} // namespace

// --- game_folders.h (standalone open build: never asks for retail games) ---

bool GameFolder::NoMetro() const { return false; }

GameFolder FindOwnGame(OwnGame game, const std::filesystem::path&, const std::filesystem::path&) {
    GameFolder g;
    g.game = game;
    g.folder = TurncoatAssetsDir();
    g.root = g.folder.string();
    return g;
}

std::vector<GamePlace> UsualPlaces(OwnGame, const std::vector<std::filesystem::path>&) { return {}; }
bool LookForGame(GameFolder& g, const std::vector<GamePlace>&) { return g.Ready(); }

GameFolder GameInPickedFolder(OwnGame game, const std::filesystem::path& picked) {
    GameFolder g;
    g.game = game;
    g.folder = picked;
    g.root = picked.string();
    return g;
}

std::filesystem::path PathFromArgument(const std::string& text) { return std::filesystem::path(text); }
std::filesystem::path PathFromIni(const std::string& text) { return std::filesystem::path(text); }
std::string PathForIni(const std::filesystem::path& folder) { return folder.string(); }
uint32_t TcExpansions(const std::filesystem::path&) { return 0u; }
std::wstring MissingGamesTitle(const OwnGames&) { return L"Turncoat"; }
std::wstring MissingGamesText(const OwnGames&) { return L""; }
std::wstring LookedForText(const OwnGames&) { return L""; }
std::wstring WrongFolderText(const GameFolder&, const std::filesystem::path&) { return L""; }
const wchar_t* GameName(OwnGame) { return L"Turncoat"; }
void SayOwnGames(const OwnGames&) {}

bool RequireOwnGames(std::string& tc2_root, std::string& tc_root) {
    const std::string dir = TurncoatAssetsDir().string();
    if (tc2_root.empty()) tc2_root = dir;
    if (tc_root.empty()) tc_root = dir;
    return true;
}

bool RequireOwnGames() { return true; }

// --- tc2_level_loader.h (delegates to open-format Turncoat loader) ---

std::vector<MapCatalogEntry> ScanInstalledMaps(const std::string& root) { return ScanOpenMaps(root); }
bool LoadLevel(const LoadLevelOptions& opts, LoadedLevel& out_level, std::string* out_error) {
    return LoadOpenLevel(opts, out_level, out_error);
}

// --- tc_data_reader.h ---

struct TcDataReader::Impl {
    std::string root;
    std::vector<std::string> names;
    std::vector<std::string> files;
};

TcDataReader::TcDataReader() : impl_(std::make_unique<Impl>()) {}
TcDataReader::~TcDataReader() = default;
bool TcDataReader::Open(const std::string&, const std::string&) { return false; }
bool TcDataReader::Borrow(const std::string&, const std::vector<std::string>&) { return false; }
const std::string& TcDataReader::Root() const { return impl_->root; }
const std::vector<std::string>& TcDataReader::Names() const { return impl_->names; }
bool TcDataReader::ReadRaw(const std::string&, std::vector<uint8_t>&) { return false; }
bool TcDataReader::Read(const std::string&, Fb2EbxDocument&) { return false; }
bool TcDataReader::ReadGroupPlaces(const std::string&, uint32_t, std::vector<Mat4>&) { return false; }
bool TcDataReader::FindChunk(const TcGuid&, TcChunkPlace&) const { return false; }
const std::vector<std::string>& TcDataReader::Files() const { return impl_->files; }

bool TcUnpackChunk(const std::vector<uint8_t>& raw, std::vector<uint8_t>& out) {
    out = raw;
    return true;
}

Vec3 TcSubwayToGame(const Vec3& p) { return p; }
std::string TcInstallDir(const std::string&) { return {}; }

// --- tc_turncoat_loader.h ---

void SetTurncoatRootOverride(const std::string&) {}
std::string ResolveTcRoot(const std::string&) { return {}; }
std::vector<MapCatalogEntry> ScanTcInstalledMaps(const std::string& root) { return ScanOpenMaps(root); }

bool LoadTurncoatAudioPack(TcAudioPack& out_pack, const std::string& root, const std::string&) {
    return LoadOpenAudioPack(out_pack, root);
}
bool LoadTurncoatUiAssets(TcUiAssetPack&, const std::string&) { return false; }

const TcWeaponBallisticSpec& GetTcWeaponBallisticSpec(PrimaryWeaponId, const std::string&) {
    static const TcWeaponBallisticSpec kEmpty{};
    return kEmpty;
}

const TcWeaponBallisticSpec& GetTcKitDefaultBallisticSpec(KitId, uint8_t, const std::string&) {
    static const TcWeaponBallisticSpec kEmpty{};
    return kEmpty;
}

const TcWeaponBallisticSpec& GetTcSidearmBallisticSpec(const std::string&) {
    static const TcWeaponBallisticSpec kEmpty{};
    return kEmpty;
}

const TcVehicleWeaponSpec& GetTcVehicleWeaponSpec(TcVehicleWeaponRole, const std::string&) {
    static const TcVehicleWeaponSpec kEmpty{};
    return kEmpty;
}

// --- tc_level_info.h / tc_rules_loader.h / tc_wheels_loader.h ---

const std::string& TcLevelInfo::PartFor(uint8_t) const {
    static const std::string kEmpty;
    return kEmpty;
}

const TcLevelInfo& TcMetro() { return OpenLevelInfoFor("tc_transit"); }

const TcLevelInfo& TcLevelInfoFor(const std::string& map, const std::string& root) {
    return OpenLevelInfoFor(map, root);
}

std::filesystem::path TcLevelFile(const std::string&, const std::string&) { return {}; }

const TcRules& TcRulesFor(const std::string& map, const std::string& root) {
    return OpenRulesFor(map, root);
}

const TcWheelData& TcWheels() {
    static const TcWheelData kEmpty{};
    return kEmpty;
}

// --- tc_arsenal_loader.h ---

const TcArsenalData& TcArsenal(const std::string&) {
    static const TcArsenalData kEmpty{};
    return kEmpty;
}

void PublishTcArsenal(const std::string&) {}

// No gun has data of its own yet. What stands on the telescopes counts for all of them: 8x is eight times as near as the view from the hip
const TcCarriedItem& TcGun(PrimaryWeaponId) {
    static const TcCarriedItem kAny = [] {
        TcCarriedItem any{};
        for (size_t o = 0u; o < static_cast<size_t>(OpticAttachment::Count) && o < kOpticSlots; ++o) {
            const float zoom = OpticZoomMultiplier(static_cast<OpticAttachment>(o));
            if (zoom < 2.0f) continue;
            TcSightView& v = any.spec.sights[o];
            v.fov_deg = rad_to_deg(2.0f * std::atan(std::tan(deg_to_rad(55.0f) * 0.5f) / zoom));
            v.look_mult = 1.0f / zoom;
            if (zoom < 5.9f) continue;
            v.zoom_in_s = v.view_in_s = 0.24f;
            v.breath_control = true; // the hand is never still
            v.sway_pitch = deg_to_rad(0.20f);
            v.sway_yaw = deg_to_rad(0.26f);
        }
        return any;
    }();
    return kAny;
}

const TcCarriedItem& TcSidearmItem(SidearmId, uint8_t) {
    static const TcCarriedItem kEmpty{};
    return kEmpty;
}

const TcCarriedItem& TcGadgetItem(KitGadgetId, uint8_t) {
    static const TcCarriedItem kEmpty{};
    return kEmpty;
}

const TcCarriedItem& TcKnifeItem(uint8_t) {
    static const TcCarriedItem kEmpty{};
    return kEmpty;
}

const TcWeaponBallisticSpec& GetTcSidearmBallisticSpec(SidearmId, uint8_t) {
    static const TcWeaponBallisticSpec kEmpty{};
    return kEmpty;
}

TcPart ClassifyTcUnlock(std::string_view) { return {}; }

// --- tc_arsenal_models.h / tc_held_pose.h ---

struct TcHeldItems::Impl {
    TcSkeleton skel{};
    HoldRange range{};
    std::array<Vec4, 8> ir{};
};

TcHeldItems::TcHeldItems(const std::string&) : p_(std::make_unique<Impl>()) {}
TcHeldItems::~TcHeldItems() = default;
std::shared_ptr<const HeldItem> TcHeldItems::Get(const HeldItemKey&) { return {}; }
std::shared_ptr<const HeldItem> TcHeldItems::Load(const HeldItemKey&) { return {}; }
const TcSkeleton& TcHeldItems::skeleton() const { return p_->skel; }
const TcHeldItems::HoldRange& TcHeldItems::hold_range() const { return p_->range; }
const std::array<Vec4, 8>& TcHeldItems::infrared_colors() const { return p_->ir; }
bool TcHeldItems::ok() const { return false; }
void TcHeldItems::Stop() {}

TcHeldItems& SharedHeldItems() {
    static TcHeldItems* s = new TcHeldItems();
    return *s;
}

void StopHeldItems() {}
void PreloadHeldItems(const KitLoadoutSelection&, uint8_t) {}

std::shared_ptr<const CarriedSet> LoadTcCarriedSet(const std::string&, TcCarriedReport*) { return {}; }

HeldItemKey HeldPrimaryKey(const KitLoadoutSelection&, uint8_t) { return {}; }
HeldItemKey HeldCoatKey(const HeldItemKey&) { return {}; }
HeldItemKey HeldSidearmKey(const KitLoadoutSelection&, uint8_t) { return {}; }
HeldItemKey HeldGadgetKey(KitGadgetId, uint8_t) { return {}; }
HeldItemKey HeldKnifeKey(uint8_t, uint8_t) { return {}; }
uint8_t LauncherUnderBarrel(const KitLoadoutSelection&) { return 0u; }
std::string HeldItemAnimations(const HeldItemKey&) { return {}; }

Vec3 HoldShift(const TcHoldOffsets&, const TcHeldItems::HoldRange&, float, float) { return {}; }
void EvaluateHeldItem(const HeldItem&, const TcHeldItems&, const HeldPoseInput&, bool, HeldPose&) {}
void HeldModelPalette(const HeldModel&, const TcSkeleton&, const HeldPose&, std::vector<Mat4>& out) { out.clear(); }
void EvaluatePostPose(const HeldClips&, const TcSkeleton&, float, float, HeldPose&) {}
void BipodMoves::Step(const HeldClips&, const Now&, float) {}
void BipodMoves::Into(HeldPoseInput&) const {}

// --- tc_ant_decoder.h ---

namespace {

struct OpenAnimClip {
    std::string name;
    uint32_t frame_count = 0u;
    float fps = 15.0f;
    std::vector<BoneTrs> frames; // [frame * bone_count + bone]
};

struct OpenAnimPack {
    bool loaded = false;
    TcSkeleton skel;
    std::vector<OpenAnimClip> clips;
    int32_t find_clip(const char* name) const {
        for (size_t i = 0; i < clips.size(); ++i) {
            if (clips[i].name == name) return static_cast<int32_t>(i);
        }
        return -1;
    }
};

static Quat QuatSlerpSafe(Quat a, Quat b, float t) {
    float dot = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
    if (dot < 0.0f) {
        b.x = -b.x; b.y = -b.y; b.z = -b.z; b.w = -b.w;
        dot = -dot;
    }
    if (dot > 0.9995f) {
        return Quat{ lerp(a.x, b.x, t), lerp(a.y, b.y, t), lerp(a.z, b.z, t), lerp(a.w, b.w, t) }.normalized();
    }
    const float theta0 = std::acos(std::clamp(dot, -1.0f, 1.0f));
    const float sin0 = std::sin(theta0);
    const float s0 = std::sin((1.0f - t) * theta0) / sin0;
    const float s1 = std::sin(t * theta0) / sin0;
    return Quat{ a.x * s0 + b.x * s1, a.y * s0 + b.y * s1, a.z * s0 + b.z * s1, a.w * s0 + b.w * s1 }.normalized();
}

static Mat4 BoneTrsToMat4(const BoneTrs& trs) {
    Mat4 m = trs.rotation.to_mat4();
    m.m[3][0] = trs.translation.x;
    m.m[3][1] = trs.translation.y;
    m.m[3][2] = trs.translation.z;
    m.m[3][3] = 1.0f;
    return m;
}

static const OpenAnimPack& GetOpenAnimPack() {
    static OpenAnimPack s_pack;
    static bool s_tried = false;
    if (s_tried) return s_pack;
    s_tried = true;

    const std::filesystem::path candidates[] = {
        "assets/animations/soldier_clips.tcanim",
        "../assets/animations/soldier_clips.tcanim",
        "C:/GithubProjs/turncoat/assets/animations/soldier_clips.tcanim",
    };
    std::filesystem::path found;
    for (const auto& c : candidates) {
        std::error_code ec;
        if (std::filesystem::exists(c, ec)) { found = c; break; }
    }
    if (found.empty()) return s_pack;

    std::ifstream in(found, std::ios::binary);
    if (!in) return s_pack;

    char magic[4]{};
    uint32_t ver = 0u, bone_cnt = 0u, clip_cnt = 0u;
    in.read(magic, 4);
    in.read(reinterpret_cast<char*>(&ver), 4);
    in.read(reinterpret_cast<char*>(&bone_cnt), 4);
    in.read(reinterpret_cast<char*>(&clip_cnt), 4);
    if (!in || std::memcmp(magic, "TCAN", 4) != 0 || ver != 1u || bone_cnt == 0u || bone_cnt > 256u) {
        return s_pack;
    }

    TcSkeleton& sk = s_pack.skel;
    sk.name = "tc_mpfb2_54";
    sk.bone_names.resize(bone_cnt);
    sk.parent_indices.resize(bone_cnt, -1);
    sk.local_bind_poses.resize(bone_cnt);
    sk.model_bind_poses.resize(bone_cnt);
    sk.inv_bind_poses.resize(bone_cnt);

    for (uint32_t b = 0u; b < bone_cnt; ++b) {
        uint16_t nlen = 0u;
        int32_t parent = -1;
        in.read(reinterpret_cast<char*>(&nlen), 2);
        in.read(reinterpret_cast<char*>(&parent), 4);
        sk.parent_indices[b] = parent;
        sk.bone_names[b].resize(nlen);
        if (nlen > 0u) in.read(sk.bone_names[b].data(), nlen);
        in.read(reinterpret_cast<char*>(&sk.local_bind_poses[b].m[0][0]), 64);
        in.read(reinterpret_cast<char*>(&sk.model_bind_poses[b].m[0][0]), 64);
        in.read(reinterpret_cast<char*>(&sk.inv_bind_poses[b].m[0][0]), 64);
    }
    sk.Prepare();

    s_pack.clips.resize(clip_cnt);
    for (uint32_t ci = 0u; ci < clip_cnt; ++ci) {
        uint16_t clen = 0u;
        uint32_t fcnt = 0u;
        float fps = 15.0f;
        in.read(reinterpret_cast<char*>(&clen), 2);
        in.read(reinterpret_cast<char*>(&fcnt), 4);
        in.read(reinterpret_cast<char*>(&fps), 4);
        OpenAnimClip& cl = s_pack.clips[ci];
        cl.name.resize(clen);
        if (clen > 0u) in.read(cl.name.data(), clen);
        cl.frame_count = fcnt;
        cl.fps = std::max(1.0f, fps);
        cl.frames.resize(static_cast<size_t>(fcnt) * bone_cnt);
        for (size_t k = 0; k < cl.frames.size(); ++k) {
            float v[7]{};
            in.read(reinterpret_cast<char*>(v), 28);
            cl.frames[k].translation = { v[0], v[1], v[2] };
            cl.frames[k].rotation = Quat{ v[3], v[4], v[5], v[6] }.normalized();
            cl.frames[k].scale = { 1.0f, 1.0f, 1.0f };
        }
    }
    if (!in) { s_pack = OpenAnimPack{}; return s_pack; }
    s_pack.loaded = true;
    std::printf("[Turncoat] Loaded open skeletal animation pack '%s': %u bones, %u optical-mocap clips\n",
                found.filename().string().c_str(), bone_cnt, clip_cnt);
    return s_pack;
}

static void SampleOpenClip(const OpenAnimPack& pack, int32_t clip_idx, float time_sec, bool loop,
                           std::vector<BoneTrs>& out_trs) {
    const size_t nb = pack.skel.bone_names.size();
    out_trs.resize(nb);
    if (clip_idx < 0 || static_cast<size_t>(clip_idx) >= pack.clips.size() || pack.clips[clip_idx].frame_count == 0u) {
        out_trs = pack.skel.local_bind_trs;
        return;
    }
    const OpenAnimClip& cl = pack.clips[static_cast<size_t>(clip_idx)];
    const float dur = static_cast<float>(std::max<uint32_t>(1u, cl.frame_count - 1u)) / cl.fps;
    float t = time_sec;
    if (dur > 1e-4f) {
        if (loop) {
            t = std::fmod(t, dur);
            if (t < 0.0f) t += dur;
        } else {
            t = std::clamp(t, 0.0f, dur);
        }
    } else {
        t = 0.0f;
    }
    const float fpos = t * cl.fps;
    const uint32_t f0 = std::min<uint32_t>(static_cast<uint32_t>(fpos), cl.frame_count - 1u);
    const uint32_t f1 = loop ? ((f0 + 1u) % cl.frame_count) : std::min<uint32_t>(f0 + 1u, cl.frame_count - 1u);
    const float alpha = std::clamp(fpos - std::floor(fpos), 0.0f, 1.0f);

    const BoneTrs* row0 = cl.frames.data() + static_cast<size_t>(f0) * nb;
    const BoneTrs* row1 = cl.frames.data() + static_cast<size_t>(f1) * nb;
    for (size_t b = 0; b < nb; ++b) {
        out_trs[b].translation = lerp(row0[b].translation, row1[b].translation, alpha);
        out_trs[b].rotation = QuatSlerpSafe(row0[b].rotation, row1[b].rotation, alpha);
        out_trs[b].scale = { 1.0f, 1.0f, 1.0f };
    }
}

} // namespace

void TcSkeleton::Prepare() {
    const size_t nb = bone_names.size();
    local_bind_trs.resize(nb);
    parents_first = true;
    for (size_t b = 0; b < nb; ++b) {
        if (parent_indices[b] >= static_cast<int32_t>(b)) parents_first = false;
        const Mat4& m = local_bind_poses[b];
        local_bind_trs[b].translation = { m.m[3][0], m.m[3][1], m.m[3][2] };
        // Extract unit quaternion from row-vector 3x3 rotation matrix
        const float tr = m.m[0][0] + m.m[1][1] + m.m[2][2];
        Quat q = Quat::identity();
        if (tr > 0.0f) {
            const float s = std::sqrt(tr + 1.0f) * 2.0f;
            q.w = 0.25f * s;
            q.x = (m.m[1][2] - m.m[2][1]) / s;
            q.y = (m.m[2][0] - m.m[0][2]) / s;
            q.z = (m.m[0][1] - m.m[1][0]) / s;
        } else if (m.m[0][0] > m.m[1][1] && m.m[0][0] > m.m[2][2]) {
            const float s = std::sqrt(1.0f + m.m[0][0] - m.m[1][1] - m.m[2][2]) * 2.0f;
            q.w = (m.m[1][2] - m.m[2][1]) / s;
            q.x = 0.25f * s;
            q.y = (m.m[0][1] + m.m[1][0]) / s;
            q.z = (m.m[2][0] + m.m[0][2]) / s;
        } else if (m.m[1][1] > m.m[2][2]) {
            const float s = std::sqrt(1.0f + m.m[1][1] - m.m[0][0] - m.m[2][2]) * 2.0f;
            q.w = (m.m[2][0] - m.m[0][2]) / s;
            q.x = (m.m[0][1] + m.m[1][0]) / s;
            q.y = 0.25f * s;
            q.z = (m.m[1][2] + m.m[2][1]) / s;
        } else {
            const float s = std::sqrt(1.0f + m.m[2][2] - m.m[0][0] - m.m[1][1]) * 2.0f;
            q.w = (m.m[0][1] - m.m[1][0]) / s;
            q.x = (m.m[2][0] + m.m[0][2]) / s;
            q.y = (m.m[1][2] + m.m[2][1]) / s;
            q.z = 0.25f * s;
        }
        local_bind_trs[b].rotation = q.normalized();
        local_bind_trs[b].scale = { 1.0f, 1.0f, 1.0f };
    }
}

int32_t TcSkeleton::find_bone(const std::string& bone_name) const {
    for (size_t i = 0; i < bone_names.size(); ++i) {
        if (bone_names[i] == bone_name) return static_cast<int32_t>(i);
    }
    return -1;
}

float ClipSeconds(const AntClip& c) {
    if (c.frame_count <= 1u || c.fps <= 0.0f) return 1.0f;
    return static_cast<float>(c.frame_count - 1u) / c.fps;
}
void BindAntClipToSkeleton(AntClip&, const TcSkeleton&) {}
void EvaluateAntClip(const AntClip&, float, const TcSkeleton& skel, std::vector<BoneTrs>& out) {
    out = skel.local_bind_trs;
}

bool LoadTcSkeleton(const std::string& name, TcSkeleton& out_skel, bool, bool, const std::string&) {
    if (name.find("1p") != std::string::npos) return false; // there are no recordings of the player's own hands: see tc_own_hands.cpp
    if (HasSoldierMoves()) {
        out_skel = SoldierMovesSkeleton();
        return out_skel.valid();
    }
    const OpenAnimPack& pack = GetOpenAnimPack();
    if (!pack.loaded) return false;
    out_skel = pack.skel;
    return out_skel.valid();
}

bool LoadTcSoldierAnimBank(TcSoldierAnimBank& out_bank, const TcSkeleton& skel, bool, bool, const std::string&) {
    if (HasSoldierMoves()) {
        FillSoldierMovesBank(out_bank);
        return out_bank.valid();
    }
    const OpenAnimPack& pack = GetOpenAnimPack();
    if (!pack.loaded || !skel.valid()) return false;
    out_bank = TcSoldierAnimBank{};
    for (auto& h : out_bank.moves) h.fill(-1);
    out_bank.bank_mp.name = "turncoat_kimodo_mpfb2";
    out_bank.bank_mp.clips.resize(pack.clips.size());
    for (size_t i = 0; i < pack.clips.size(); ++i) {
        AntClip& ac = out_bank.bank_mp.clips[i];
        ac.name = pack.clips[i].name;
        ac.frame_count = pack.clips[i].frame_count;
        ac.fps = pack.clips[i].fps;
        ac.looping = (pack.clips[i].name != "jump_leap");
    }

    auto set_all_holds = [&](TcSoldierAnimClipId id, const char* clip_name) {
        const int32_t ci = pack.find_clip(clip_name);
        if (ci < 0) return;
        const size_t idx = static_cast<size_t>(id);
        for (size_t h = 0; h < TcSoldierAnimBank::kHolds; ++h) out_bank.moves[h][idx] = ci;
    };
    set_all_holds(TcSoldierAnimClipId::StandIdle,   "stand_idle");
    set_all_holds(TcSoldierAnimClipId::StandAimed,  "stand_aim");
    set_all_holds(TcSoldierAnimClipId::WalkFwd,     "walk_fwd");
    set_all_holds(TcSoldierAnimClipId::WalkBwd,     "walk_fwd");
    set_all_holds(TcSoldierAnimClipId::WalkLeft,    "walk_fwd");
    set_all_holds(TcSoldierAnimClipId::WalkRight,   "walk_fwd");
    set_all_holds(TcSoldierAnimClipId::RunFwd,      "run_fwd");
    set_all_holds(TcSoldierAnimClipId::RunBwd,      "run_fwd");
    set_all_holds(TcSoldierAnimClipId::RunLeft,     "run_fwd");
    set_all_holds(TcSoldierAnimClipId::RunRight,    "run_fwd");
    set_all_holds(TcSoldierAnimClipId::Sprint,      "sprint");
    set_all_holds(TcSoldierAnimClipId::JumpStill,   "jump_leap");
    set_all_holds(TcSoldierAnimClipId::JumpInAir,   "jump_leap");
    set_all_holds(TcSoldierAnimClipId::SprintJump,  "jump_leap");
    set_all_holds(TcSoldierAnimClipId::CrouchIdle,  "kneel_aim");
    set_all_holds(TcSoldierAnimClipId::SneakFwd,    "crouch_walk");
    set_all_holds(TcSoldierAnimClipId::SneakBwd,    "crouch_walk");
    set_all_holds(TcSoldierAnimClipId::SneakLeft,   "crouch_walk");
    set_all_holds(TcSoldierAnimClipId::SneakRight,  "crouch_walk");
    set_all_holds(TcSoldierAnimClipId::ProneIdle,   "prone_aim");
    set_all_holds(TcSoldierAnimClipId::CrawlFwd,    "prone_crawl");
    set_all_holds(TcSoldierAnimClipId::CrawlBwd,    "prone_crawl");
    set_all_holds(TcSoldierAnimClipId::CrawlLeft,   "prone_crawl");
    set_all_holds(TcSoldierAnimClipId::CrawlRight,  "prone_crawl");

    out_bank.hips_bone = skel.find_bone("pelvis");
    out_bank.right_hand_bone = skel.find_bone("hand_r");
    out_bank.wep_root_bone = skel.find_bone("wep_root");
    out_bank.resolved_clip_count = static_cast<uint32_t>(pack.clips.size());
    return out_bank.valid();
}

bool LoadTcSoldierRagdoll(const TcSkeleton&, RagdollDef&, const std::string&) { return false; }
bool LoadTcFpAnimBank(TcFpAnimBank&, const std::string&, const TcSkeleton&, const std::string&) { return false; }

const char* TcPrimaryWeaponAntPackageEbx(PrimaryWeaponId, KitId, uint8_t) { return ""; }
const char* TcKitDefaultWeaponAntPackageEbx(KitId, uint8_t) { return ""; }
const char* TcGadgetAntPackageEbx(KitGadgetId) { return ""; }

void EvaluateSoldierAntPose(const TcSoldierAnimBank&, const TcSkeleton& skel, const SoldierAntState& st,
                            std::vector<BoneTrs>& out_trs, const char** out_clip_name, uint32_t* out_kind) {
    if (HasSoldierMoves()) {
        PoseSoldier(st, out_trs, out_clip_name, out_kind);
        return;
    }
    const OpenAnimPack& pack = GetOpenAnimPack();
    if (!pack.loaded) { out_trs = skel.local_bind_trs; return; }

    const char* cname = "stand_idle";
    uint32_t kind = 0u;
    bool loop = true;
    float play_t = st.anim_time;

    if (st.airborne) {
        cname = "jump_leap"; kind = 10u; loop = false;
        play_t = std::fmod(std::max(0.0f, st.anim_time), 1.4f);
    } else if (st.stance == 2u) { // Prone
        if (st.moving && st.move_speed > 0.15f) {
            cname = "prone_crawl"; kind = 21u;
            play_t = (st.gait_cycles >= 0.0f) ? (st.gait_cycles * 1.4f) : st.anim_time;
        } else {
            cname = "prone_aim"; kind = 20u;
        }
    } else if (st.stance == 1u) { // Kneeling / Crouch
        if (st.moving && st.move_speed > 0.20f) {
            cname = "crouch_walk"; kind = 11u;
            play_t = (st.gait_cycles >= 0.0f) ? (st.gait_cycles * 1.15f) : st.anim_time;
        } else {
            cname = "kneel_aim"; kind = 10u;
        }
    } else { // Standing
        if (st.sprinting || (st.moving && st.move_speed > 4.6f)) {
            cname = "sprint"; kind = 4u;
            play_t = (st.gait_cycles >= 0.0f) ? (st.gait_cycles * 0.72f) : (st.anim_time * 1.35f);
        } else if (st.moving && st.move_speed > 2.3f) {
            cname = "run_fwd"; kind = 3u;
            play_t = (st.gait_cycles >= 0.0f) ? (st.gait_cycles * 0.88f) : (st.anim_time * 1.15f);
        } else if (st.moving && st.move_speed > 0.20f) {
            cname = "walk_fwd"; kind = 2u;
            play_t = (st.gait_cycles >= 0.0f) ? (st.gait_cycles * 1.10f) : st.anim_time;
        } else if (st.aiming || st.firing) {
            cname = "stand_aim"; kind = 1u;
        } else {
            cname = "stand_idle"; kind = 0u;
        }
    }

    const int32_t ci = pack.find_clip(cname);
    SampleOpenClip(pack, ci, play_t, loop, out_trs);

    // Smooth additive aim pitch on upper spine, head, and weapon root
    const float pitch = std::clamp(st.aim_pitch_rad, -0.75f, 0.75f);
    if (std::fabs(pitch) > 0.01f && st.stance != 2u) {
        auto add_pitch = [&](const char* bname, float frac) {
            const int32_t bi = skel.find_bone(bname);
            if (bi >= 0 && static_cast<size_t>(bi) < out_trs.size()) {
                Quat dq = Quat::from_axis_angle({ 1.0f, 0.0f, 0.0f }, -pitch * frac);
                out_trs[static_cast<size_t>(bi)].rotation = (dq * out_trs[static_cast<size_t>(bi)].rotation).normalized();
            }
        };
        add_pitch("spine_02", 0.35f);
        add_pitch("spine_03", 0.35f);
        add_pitch("head",     0.25f);
        add_pitch("wep_root", 0.70f);
    }

    if (out_clip_name) *out_clip_name = cname;
    if (out_kind) *out_kind = kind;
}

void CarryPoseOver(TcPoseBlend& blend, const TcSoldierAnimBank&, const TcSkeleton&, const SoldierAntState& st,
                   std::vector<BoneTrs>& pose, uint32_t kind, float dt) {
    if (HasSoldierMoves()) {
        CarrySoldierOver(blend, st, pose, kind, dt);
        return;
    }
    if (pose.empty()) return;
    if (blend.shown.size() != pose.size()) {
        blend.shown = pose;
        blend.kind = kind;
        blend.age = 0.0f;
        blend.length = 0.0f;
        return;
    }
    if (kind != blend.kind) {
        blend.off = blend.shown;
        blend.kind = kind;
        blend.age = 0.0f;
        blend.length = 0.16f;
    }
    if (blend.length > 1e-4f && blend.age < blend.length && blend.off.size() == pose.size()) {
        blend.age += std::max(0.0f, dt);
        const float t = std::clamp(blend.age / blend.length, 0.0f, 1.0f);
        const float s = t * t * (3.0f - 2.0f * t);
        for (size_t i = 0; i < pose.size(); ++i) {
            pose[i].translation = lerp(blend.off[i].translation, pose[i].translation, s);
            pose[i].rotation = QuatSlerpSafe(blend.off[i].rotation, pose[i].rotation, s);
        }
    }
    blend.shown = pose;
}

void EvaluateFpWeaponAndArmsAntPose(const TcFpAnimBank&, const TcSkeleton&, const TcFpAnimState&,
                                    std::vector<BoneTrs>&, Mat4*, Mat4*, const char**) {}

Mat4 ComputeSkeletonBoneModelTransform(const TcSkeleton& skel, const std::vector<BoneTrs>& local_trs, int target_bone) {
    if (target_bone < 0 || static_cast<size_t>(target_bone) >= skel.bone_names.size() ||
        local_trs.size() < skel.bone_names.size()) {
        return Mat4::identity();
    }
    Mat4 m = BoneTrsToMat4(local_trs[static_cast<size_t>(target_bone)]);
    int32_t p = skel.parent_indices[static_cast<size_t>(target_bone)];
    int guard = 0;
    while (p >= 0 && static_cast<size_t>(p) < skel.bone_names.size() && guard++ < 128) {
        m = m * BoneTrsToMat4(local_trs[static_cast<size_t>(p)]);
        p = skel.parent_indices[static_cast<size_t>(p)];
    }
    return m;
}

void BuildSkinningPalette(const TcSkeleton& skel, const std::vector<BoneTrs>& local_trs,
                          const std::vector<Mat4>& mesh_inv_bind_poses,
                          const std::vector<uint32_t>& bone_map, std::vector<Mat4>& out,
                          const std::vector<std::pair<int, Mat4>>* placed) {
    const size_t nb = skel.bone_names.size();
    const size_t np = mesh_inv_bind_poses.size();
    out.assign(np, Mat4::identity());
    if (nb == 0u || local_trs.size() < nb) return;

    std::vector<Mat4> globals(nb, Mat4::identity());
    for (size_t b = 0; b < nb; ++b) {
        const Mat4 loc = BoneTrsToMat4(local_trs[b]);
        const int32_t p = skel.parent_indices[b];
        globals[b] = (p >= 0 && static_cast<size_t>(p) < b) ? (loc * globals[static_cast<size_t>(p)]) : loc;
    }
    if (placed) {
        for (const auto& kv : *placed) {
            if (kv.first >= 0 && static_cast<size_t>(kv.first) < nb) globals[static_cast<size_t>(kv.first)] = kv.second;
        }
    }
    for (size_t j = 0; j < np; ++j) {
        const uint32_t sk_b = (j < bone_map.size()) ? bone_map[j] : static_cast<uint32_t>(j);
        if (sk_b < nb) {
            out[j] = mesh_inv_bind_poses[j] * globals[sk_b];
        }
    }
}

void TcFaceNow::Step(bool, bool, bool, float) {}
void PoseTcFace(const TcSoldierAnimBank&, const TcFaceLibrary&, const TcFaceNow&,
                 float, const AntClip*, float, std::vector<BoneTrs>&) {}

bool TcDestructionAnimBanks::Load(const std::string&) { return false; }
bool TcDestructionAnimBanks::EvaluateCollapsePalette(uint8_t, float, const LoadedMesh&,
                                                       std::vector<Mat4>&, float*) const { return false; }
bool TcDestructionAnimBanks::EvaluateBigRadioTowerWiresPalette(float, const LoadedMesh&,
                                                                 std::vector<Mat4>&) const { return false; }

bool TcVehicleAnimTracks::Load(const std::string&) { return false; }
const AnimTrackClip* TcVehicleAnimTracks::find_clip_ci(TcVehicleAnimTrackKey, const char*) const { return nullptr; }
AnimTrackEvalResult EvaluateAnimTrack(const AnimTrackClip&, float) { return {}; }

bool TcVehicleOccupantBanks::Load(const TcSkeleton&, const std::string&) { return false; }
bool TcVehicleOccupantBanks::EvaluateOccupantPose(TcVehicleBankKey, uint8_t, float, float, float, bool,
                                                   const TcSkeleton&, std::vector<BoneTrs>&, std::string*) const {
    return false;
}

// --- tc_sound_library.h ---

bool TcSoundLibrary::Load(const std::string&, const std::string&, const std::string&) { return false; }
int TcSoundLibrary::Find(std::string_view) const { return -1; }
int TcSoundLibrary::FindHash(uint32_t) const { return -1; }
int TcSoundLibrary::FindState(std::string_view) const { return -1; }
const char* TcSoundLibrary::AssetName(int) const { return ""; }
int TcSoundLibrary::Add(TcSoundPatch patch) {
    patches.push_back(std::move(patch));
    return static_cast<int>(patches.size()) - 1;
}

// --- tc_ui_assets.h ---

int TcUiFont::Find(uint32_t) const { return -1; }
float TcUiFont::Kerning(uint32_t, uint32_t) const { return 0.0f; }

int TcUiAssets::FindImage(std::string_view) const { return -1; }
int TcUiAssets::FindSprite(std::string_view) const { return -1; }
const char* TcUiAssets::Text(std::string_view) const { return nullptr; }
const char* TcUiAssets::TextOr(std::string_view, const char* fallback) const { return fallback; }
bool TcUiAssets::DecodeImage(int, std::vector<uint8_t>&) const { return false; }

bool LoadTcUiAssets(TcUiAssets&, const std::string&, std::string* out_error) {
    if (out_error) *out_error = "Open UI loader not wired yet.";
    return false;
}

void StartLoadingTcUiAssets(const std::string&, const std::string&) {}
const TcUiAssets* GetTcUiAssets() { return nullptr; }
const TcUiAssets* WaitForTcUiAssets() { return nullptr; }
const char* TcUiText(const char*, const char* fallback) { return fallback; }
TcUiName TcGunCamoUi(PrimaryWeaponId, uint8_t) { return {}; }
TcUiName TcUnlockUi(const TcAwards&, const TcUnlock&, uint8_t) { return {}; }

} // namespace turncoat::assets

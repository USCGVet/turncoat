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
#include "tc_sound_library.h"
#include "tc_ui_assets.h"
#include "tc_wheels_loader.h"
#include "game_folders.h"
#include "turncoat_open_loader.h"

#include <array>
#include <cctype>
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

const TcCarriedItem& TcGun(PrimaryWeaponId) {
    static const TcCarriedItem kEmpty{};
    return kEmpty;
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

int32_t TcSkeleton::find_bone(const std::string& bone_name) const {
    for (size_t i = 0; i < bone_names.size(); ++i) {
        if (bone_names[i] == bone_name) return static_cast<int32_t>(i);
    }
    return -1;
}

float ClipSeconds(const AntClip&) { return 0.0f; }
void BindAntClipToSkeleton(AntClip&, const TcSkeleton&) {}
void EvaluateAntClip(const AntClip&, float, const TcSkeleton&, std::vector<BoneTrs>&) {}

bool LoadTcSkeleton(const std::string&, TcSkeleton&, bool, bool, const std::string&) { return false; }
bool LoadTcSoldierAnimBank(TcSoldierAnimBank&, const TcSkeleton&, bool, bool, const std::string&) { return false; }
bool LoadTcSoldierRagdoll(const TcSkeleton&, RagdollDef&, const std::string&) { return false; }
bool LoadTcFpAnimBank(TcFpAnimBank&, const std::string&, const TcSkeleton&, const std::string&) { return false; }

const char* TcPrimaryWeaponAntPackageEbx(PrimaryWeaponId, KitId, uint8_t) { return ""; }
const char* TcKitDefaultWeaponAntPackageEbx(KitId, uint8_t) { return ""; }
const char* TcGadgetAntPackageEbx(KitGadgetId) { return ""; }

void EvaluateSoldierAntPose(const TcSoldierAnimBank&, const TcSkeleton&, const SoldierAntState&,
                            std::vector<BoneTrs>&, const char**, uint32_t*) {}
void CarryPoseOver(TcPoseBlend&, const TcSoldierAnimBank&, const TcSkeleton&, const SoldierAntState&,
                   std::vector<BoneTrs>&, uint32_t, float) {}
void EvaluateFpWeaponAndArmsAntPose(const TcFpAnimBank&, const TcSkeleton&, const TcFpAnimState&,
                                    std::vector<BoneTrs>&, Mat4*, Mat4*, const char**) {}

Mat4 ComputeSkeletonBoneModelTransform(const TcSkeleton&, const std::vector<BoneTrs>&, int) { return Mat4::identity(); }
void BuildSkinningPalette(const TcSkeleton&, const std::vector<BoneTrs>&, const std::vector<Mat4>&,
                          const std::vector<uint32_t>&, std::vector<Mat4>& out,
                          const std::vector<std::pair<int, Mat4>>*) { out.clear(); }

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

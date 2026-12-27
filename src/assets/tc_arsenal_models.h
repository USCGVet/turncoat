#pragma once

// Models and animations of everything the four TC classes carry, read from the player's own TC installation
// (see tc_turncoat_loader.h for the ownership rule).
//
//   TcHeldItems      first person: one item with its attachments, built in the background when it is picked
//   LoadTcCarriedSet third person: all guns, pistols, gadgets and attachments at once, for the level load

#include "tc_ant_decoder.h"
#include "tc_arsenal_loader.h"
#include "tc_held_pose.h"
#include "../core/tc_held_model.h"

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace turncoat::assets {

using turncoat::HeldItemKey;

struct HeldItem {
    HeldItemKey key;
    std::shared_ptr<const HeldModel> model;         // null when TC's files could not be read; all there is of a coat
    std::shared_ptr<const TcFpAnimBank> bank;
    TcHoldOffsets hold;                            // of the chosen sight
    std::array<HeldClips, 2> clips;                 // [1] = the hands on the launcher under the barrel
    Vec3 aim_fix;                                   // brings the reticle to the middle of the picture when aiming
    Vec3 rest_fix;                                  // the same for a gun on its bipod
    std::string problem;                            // what is missing, "" = all there
    float load_ms = 0.0f;
    bool ok() const { return model && bank && bank->valid(); }
};

// Keys for the things of a loadout. An M320 or M26 hangs under a rifle that can carry it unless a foregrip or
// bipod is in the way.
HeldItemKey HeldPrimaryKey(const KitLoadoutSelection& sel, uint8_t team);
HeldItemKey HeldCoatKey(const HeldItemKey& gun);             // of a gun in one of its patterns; none for all others
HeldItemKey HeldSidearmKey(const KitLoadoutSelection& sel, uint8_t team);
HeldItemKey HeldGadgetKey(KitGadgetId id, uint8_t team);
HeldItemKey HeldKnifeKey(uint8_t knife, uint8_t team); // TcKnife
// TC's crossbow carries an arrow of each kind at once: the bone of the weapon each hangs on (Wep_Physic1 to 3, Wep_Extra2), by
// CrossbowBolt. In third person HeldItemKey::slot2 says which one is there.
inline constexpr std::array<uint8_t, kCrossbowBolts> kBoltBones{ 9u, 10u, 11u, 22u };
uint8_t LauncherUnderBarrel(const KitLoadoutSelection& sel); // 0 = none, 1 = M320, 2 = M26

// Name of the animations of an item ("animations/antanimations/m16"), "" if it has none.
std::string HeldItemAnimations(const HeldItemKey& key);

class TcHeldItems {
public:
    explicit TcHeldItems(const std::string& explicit_tc_root = "");
    ~TcHeldItems();
    TcHeldItems(const TcHeldItems&) = delete;
    TcHeldItems& operator=(const TcHeldItems&) = delete;

    // The item, or null while it is still being built. Asking starts the work.
    std::shared_ptr<const HeldItem> Get(const HeldItemKey& key);
    // Waits for it.
    std::shared_ptr<const HeldItem> Load(const HeldItemKey& key);
    const TcSkeleton& skeleton() const;            // of the arms and the weapon ("venice1pske01")
    // How far the game's "hold the gun further up, left, ..." animations go, in metres: [0] = up, right, forward,
    // [1] = down, left, back; from the hip and aimed.
    struct HoldRange { Vec3 hip[2]; Vec3 aimed[2]; };
    const HoldRange& hold_range() const;
    // Colours of the infrared sight from cold to hot, as shown on the screen.
    const std::array<Vec4, 8>& infrared_colors() const;
    bool ok() const;                                // TC is there
    void Stop();                                    // waits for what is being read; nothing is built any more

private:
    struct Impl;
    std::unique_ptr<Impl> p_;
};

// Where the documents want the gun to be held, camera space (x right, y up, z forward). From the hip a gun on its bipod is not
// moved (node MountedNode of TC's 1P_ProceduralPoseStateFlow).
Vec3 HoldShift(const TcHoldOffsets& hold, const TcHeldItems::HoldRange& range, float aim_blend, float on_bipod = 0.0f);

// Pose of an item from the hip to the eye; `launcher` = the hands are on the launcher under the barrel.
void EvaluateHeldItem(const HeldItem& item, const TcHeldItems& items, const HeldPoseInput& in, bool launcher, HeldPose& out);
// Matrices for the vertices of its model, left-handed camera space.
void HeldModelPalette(const HeldModel& model, const TcSkeleton& arms, const HeldPose& pose, std::vector<Mat4>& out);

// The one all of the game uses. Made when it is first asked for, never destroyed: its threads reach for statics, which
// would wait for the exit handlers for ever. So main() calls StopHeldItems() before it ends.
TcHeldItems& SharedHeldItems();
void StopHeldItems();
// Starts loading all things of a loadout, or keeps them from being thrown out again.
void PreloadHeldItems(const KitLoadoutSelection& sel, uint8_t team);

struct TcCarriedReport {
    uint32_t meshes = 0u, textures = 0u, vertices = 0u, missing = 0u;
    size_t texture_bytes = 0u;
    float ms = 0.0f;
    std::vector<std::string> problems;
};
std::shared_ptr<const CarriedSet> LoadTcCarriedSet(const std::string& explicit_tc_root = "", TcCarriedReport* report = nullptr);

} // namespace turncoat::assets

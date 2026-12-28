#pragma once

// The player's own arms before their eyes: a sleeve, a glove and every finger in it, and how they lie on each gun. See tc_own_hands.cpp.

#include "../core/types.h"

#include <array>
#include <cstddef>

namespace turncoat::assets {

constexpr size_t kOwnArmBones = 21u;            // of one arm; the mesh has the left arm's first, then the right one's
constexpr size_t kOwnGunBones = 5u;             // of a gun: itself, the magazine, the round on top of it, the bolt with its handle, the rounds below
constexpr const char* kOwnArms = "own_arms";    // LoadedMesh::skeleton_name of the arms that have them
constexpr size_t kOwnGuns = 7u;                 // the main weapons of the five kits, and
constexpr size_t kOwnPistol = 5u, kOwnLauncher = 6u; // what they carry besides

// How a hand lies on a gun, in the gun's own space
struct OwnHold {
    bool there = false;
    Vec3 wrist{};
    Quat palm = Quat::identity();               // from rest
    std::array<Quat, 15> fingers{};             // thumb, index, middle, ring and little finger: three joints each, next to the one before
};

struct OwnGun {
    OwnHold grip;                               // the right hand, given as a left one on the mirror picture of the gun
    OwnHold front, magazine;                    // the left hand
    std::array<Quat, 3> pressed{};              // the forefinger with the trigger pulled
    bool loose = false;                         // the magazine comes out
    Vec3 low{}, high{};                         // its middle line, from its lower end to where it leaves the gun
    float half = 0.0f, left = 0.0f, right = 0.0f; // half its depth along the gun; how far it reaches to the sides
    Vec3 muzzle{ 0.0f, 0.0f, 0.6f };            // where a shot leaves the gun
    float bolt = 0.0f;                          // how far its bolt goes back, m
    Vec3 port{ 0.0205f, 0.038f, 0.088f };       // where the empty cases fly out, on its right side
};

// Whether assets/animations/own_hands.txt is there and whole. Without it nothing below does anything.
bool HasOwnHands();
const OwnGun& OwnGunOf(size_t gun);

// Gives the arms of own_arms_t1.glb and own_arms_t2.glb their bones. False: these are other arms.
bool BindOwnArms(LoadedMesh& arms);

// Gives a gun of own_<name>.glb its bones. False: this is another gun.
bool BindOwnGun(LoadedMesh& gun);
// Cuts the magazine off a gun that is all one piece, so that a hand can take it out. In first person only.
void LoosenMagazine(LoadedMesh& gun, size_t kit);

// Lets an arm reach from the shoulder to the gun, its elbow on the side of `elbow`, and writes its 21 bones (rest -> where the gun's
// place is given). A shoulder that is too far away comes along.
void ReachForGun(bool right, const Quat& gun, const Vec3& gun_at, const OwnHold& hold, const Vec3& shoulder, const Vec3& elbow, Mat4* bones);

} // namespace turncoat::assets

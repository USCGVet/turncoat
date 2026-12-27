#pragma once

// What soldiers carry on TC maps, put together and ready for the renderers. Built by
// assets/tc_arsenal_models.*; both renderers only see these plain structs.

#include "tc_held_item.h"
#include "types.h"

#include <array>
#include <compare>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace turncoat {

// How a shader of TC paints a piece of a gun, see render/tc_gun_hlsl.h. Textures are indices into HeldModel::textures,
// colours are linear.
struct GunPaint {
    enum Kind : uint32_t {
        None = 0,
        Camo,       // a pattern over the bare gun; along the edges it is worn off, scratches run through it
        Shaded,     // without a pattern; like Camo it has the shade painted into the specular texture
        Plain,      // the small parts, whose specular texture says where they are smooth
        CamoFar,    // Camo on the guns of others
        PlainFar,
        Brass,      // cartridges
        Cloth       // tape, cloth, bags: made of one picture
    };
    Kind kind = None;
    int32_t diffuse = -1, specular = -1, camo = -1, scratches = -1, normal = -1;
    Vec3 dark{ 1.0f, 1.0f, 1.0f };              // the diffuse texture is multiplied by it
    Vec3 camo_dark{ 1.0f, 1.0f, 1.0f };
    Vec2 camo_tiles{ 4.0f, 4.0f }, scratch_tiles{ 6.0f, 6.0f }, normal_tiles{ 10.0f, 10.0f };
    float wear = 40.0f, wear_power = 5.0f;
    float smooth_worn = 0.55f, smooth = 0.3f, smooth_masked = 0.3f;
    float shine = 0.0f;                         // Cloth: reflectance per brightness
    float grey = 0.0f;                          // Brass: how much of its colour the picture loses
    bool scoped = false;                        // a sight is mounted, which shades the gun below it
};

// A gun, pistol or gadget as the player sees it in their own hands, with the chosen attachments.
struct HeldModel {
    // Everything that appears and vanishes together is one mesh.
    enum Part : uint8_t { Always = 0, Hip, Aimed, PartCount };

    uint64_t serial = 0u;                       // never used twice: a renderer recognises the model by it
    std::string name;
    std::array<LoadedMesh, PartCount> parts;    // texture ids are indices into `textures`
    std::vector<TextureData> textures;
    std::vector<GunPaint> paints;               // SubMesh::paint
    std::vector<Mat4> inv_bind_poses;           // one palette for all parts
    std::vector<uint32_t> bone_map;             // -> bones of the first-person skeleton
    WeaponMountAnchors anchors;                 // muzzle and laser, relative to the weapon's root bone
    bool has_beam = false;                      // carries a laser or a light
    bool has_sight = false;
    Vec3 sight;                                 // middle of the reticle ...
    uint8_t sight_bone = 1u;                    // ... in the bind pose of this bone of the palette
    bool magnified = false;                     // the sight brings its own black surround: no scope overlay on top
    Vec3 glass;                                 // middle of the glass an infrared sight shows its picture on, like `sight`
    float glass_radius = 0.0f;                  // 0 = not such a sight
    bool has_screen = false;                    // carries a display the HUD draws on: the launch unit of the Javelin
    std::array<Vec3, 3> screen{};               // upper left, upper right and lower left corner of its picture, like `sight`
    uint8_t screen_bone = 1u;
};

// Lets the renderer copy a finished model to the graphics card on the loading thread, before the game shows it.
class HeldModelUploads {
public:
    using Upload = std::function<void(const std::shared_ptr<const HeldModel>&)>;
    static HeldModelUploads& Get() {
        static HeldModelUploads u;
        return u;
    }
    void Set(const void* owner, Upload f) {
        std::lock_guard<std::mutex> lk(mtx_);
        owner_ = owner;
        f_ = std::move(f);
        for (const auto& w : early_) if (const auto m = w.lock()) f_(m);
        early_.clear();
    }
    // Afterwards nothing of the owner is running any more.
    void Clear(const void* owner) {
        std::lock_guard<std::mutex> lk(mtx_);
        if (owner_ != owner) return;
        owner_ = nullptr;
        f_ = nullptr;
    }
    void Run(const std::shared_ptr<const HeldModel>& m) {
        std::lock_guard<std::mutex> lk(mtx_);
        if (!m) return;
        if (f_) f_(m);
        else early_.push_back(m); // loaded before there was a renderer
    }

private:
    std::mutex mtx_;
    const void* owner_ = nullptr;
    std::vector<std::weak_ptr<const HeldModel>> early_;
    Upload f_;
};

// The third-person things of all soldiers. Pieces are finished models around the grip of the soldier's weapon bone.
struct CarriedSet {
    struct Piece {
        uint16_t mesh = 0u;
        uint16_t place = 0u;                    // index into `places`
    };
    struct Light {
        GunLight::Kind kind = GunLight::Kind::Lamp;
        uint16_t place = 0u;                    // where its glass is; it shines along z
        uint8_t slot = 0u, option = 0u;         // comes with this choice of the optic (1), slot2 (2) or slot3 (3), 0 = always there
    };
    // What can be seen of the light right before the glass
    struct Beam { float length = 0.0f, width_at_lens = 0.0f, width = 0.0f; }; // metres, the widths from the middle
    struct Item {
        std::vector<Piece> base;                // the thing itself, then all that never comes off
        std::array<std::vector<Piece>, 16> optic{};
        std::array<std::vector<Piece>, 16> slot2{};
        std::array<std::vector<Piece>, 16> slot3{};
        std::vector<Piece> with_m320;
        std::vector<Piece> with_m26;
        std::vector<Light> lights;
        bool valid() const { return !base.empty() || !slot2[0].empty(); }
    };
    struct Level { uint32_t first_sub = 0u, subs = 0u; };
    struct Shape { std::array<Level, 4> level{}; float radius = 0.0f; };
    std::vector<LoadedMesh> meshes;             // names, bounds and materials; the triangles are in `all`
    std::shared_ptr<const HeldModel> all;       // every mesh with its levels of detail as one: another gun is only another part of it
    std::vector<Shape> shapes;                  // where a mesh is in there
    std::vector<Mat4> places;                   // [0] = identity
    std::vector<Item> guns;                     // by PrimaryWeaponId
    std::vector<Item> sidearms;                 // by SidearmId
    std::array<std::vector<Item>, 2> gadgets;   // US, RU, by KitGadgetId ([None] = hand grenade)
    std::array<std::vector<int32_t>, 2> placed; // mesh of a gadget lying about or flying, -1 = none
    std::array<Beam, 2> beams{ { { 0.43f, 0.01f, 0.12f }, { 1.4f, 0.0005f, 0.0005f } } }; // of a lamp, of a laser

    const Item* ItemOf(const HeldItemKey& k) const {
        const std::vector<Item>& of = k.kind == HeldItemKey::Kind::Primary ? guns : k.kind == HeldItemKey::Kind::Sidearm ? sidearms : gadgets[UniformOf(k.team) - 1u];
        return k.kind == HeldItemKey::Kind::None || k.id >= of.size() ? nullptr : &of[k.id];
    }
    // Calls f(piece) for a thing with the attachments of the key.
    template <class F>
    void ForPieces(const HeldItemKey& k, F&& f) const {
        const Item* of = ItemOf(k);
        if (!of) return;
        const Item& it = *of;
        const auto all_of = [&](const std::vector<Piece>& v) { for (const Piece& p : v) f(p); };
        all_of(it.base);
        if (k.optic < it.optic.size()) all_of(it.optic[k.optic]);
        if (k.launcher != 0u) all_of(k.launcher == 1u ? it.with_m320 : it.with_m26);
        else if (k.slot2 < it.slot2.size()) all_of(it.slot2[k.slot2]);
        if (k.slot3 < it.slot3.size()) all_of(it.slot3[k.slot3]);
    }
    // Calls f(light) for what shines on it with the attachments of the key.
    template <class F>
    void ForLights(const HeldItemKey& k, F&& f) const {
        const Item* it = ItemOf(k);
        if (!it) return;
        for (const Light& l : it->lights) {
            const bool there = l.slot == 0u || (l.slot == 1u && l.option == k.optic) || (l.slot == 2u && l.option == k.slot2 && k.launcher == 0u) || (l.slot == 3u && l.option == k.slot3);
            if (there) f(l);
        }
    }
    // Calls f(list) for every list of pieces there is.
    template <class F>
    void ForLists(F&& f) {
        const auto item = [&](Item& i) {
            f(i.base);
            for (auto* a : { &i.optic, &i.slot2, &i.slot3 }) for (auto& v : *a) f(v);
            f(i.with_m320);
            f(i.with_m26);
        };
        for (Item& i : guns) item(i);
        for (Item& i : sidearms) item(i);
        for (auto& g : gadgets) for (Item& i : g) item(i);
    }
};

} // namespace turncoat

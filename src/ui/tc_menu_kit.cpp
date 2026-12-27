#include "tc_menu.h"

#include "tc_menu_pen.h"

#include "../assets/tc_turncoat_loader.h"
#include "../sim/tc_career.h"
#include "../sim/kit_loadout.h"

#include <cstring>

namespace turncoat::ui {
namespace {

const sim::TcCareer* s_career = nullptr;

// Takes off what the player has not earned for this gun.
void DropLockedParts(KitLoadoutSelection& s, uint8_t team) {
    const PrimaryWeaponId gun = static_cast<PrimaryWeaponId>(s.primary_weapon_id);
    const TcGunSetup first = TcDefaultGunSetup(gun);
    const auto locked = [&](TcSlot slot, auto part) { return TcLockOn(slot, static_cast<int>(part), gun, team) != nullptr; };
    if (locked(TcSlot::Optic, s.optic)) s.optic = locked(TcSlot::Optic, first.optic) ? OpticAttachment::IronSights : first.optic;
    if (locked(TcSlot::Slot2, s.underbarrel)) s.underbarrel = locked(TcSlot::Slot2, first.slot2) ? UnderbarrelAttachment::None : first.slot2;
    if (locked(TcSlot::Slot3, s.barrel)) s.barrel = first.slot3;
    if (locked(TcSlot::GunCamo, s.gun_camo)) s.gun_camo = 0u;
}

// What the soldier would go in with: the side's own gun in place of "default", nothing that does not fit or has not been earned.
KitLoadoutSelection Selection(const PlayerLoadoutConfig& l, TcSoldierClass cls, uint8_t team) {
    const KitId kit = TcClassKit(cls);
    const uint8_t side = UniformOf(team);
    KitLoadoutSelection s = SanitizeTcLoadout(kit, l.tc_kits[static_cast<size_t>(kit)], side);
    if (!s_career || !s_career->Earning()) return s;
    const auto locked = [&](TcSlot slot, int value) { return TcLockOn(slot, value, PrimaryWeaponId::KitDefault, side) != nullptr; };
    if (locked(TcSlot::Primary, s.primary_weapon_id)) {
        const PrimaryWeaponId own = TcDefaultPrimary(kit, side);
        const TcGunSetup& g = l.tc_guns[static_cast<size_t>(own)];
        s.primary_weapon_id = static_cast<uint16_t>(own);
        s.optic = g.optic;
        s.underbarrel = g.slot2;
        s.barrel = g.slot3;
        s.gun_camo = g.camo;
        s = SanitizeTcLoadout(kit, s, side);
    }
    DropLockedParts(s, side);
    if (locked(TcSlot::Sidearm, s.sidearm_id)) s.sidearm_id = 0u;
    for (int n = 1; n <= 2; ++n) {
        const TcSlot slot = n == 1 ? TcSlot::Gadget1 : TcSlot::Gadget2;
        KitGadgetId& g = n == 1 ? s.gadget1 : s.gadget2;
        if (!locked(slot, static_cast<int>(g))) continue;
        g = TcDefaultGadget(cls, n);
        if (locked(slot, static_cast<int>(g))) g = KitGadgetId::None;
    }
    for (uint8_t k = 1u; k < kCrossbowBolts; ++k) if (locked(TcSlot::Bolt, k)) s.bolts &= static_cast<uint8_t>(~(1u << k));
    if (((s.bolts >> s.bolt) & 1u) == 0u) s.bolt = 0u;
    if (locked(TcSlot::Spec, s.specialization)) s.specialization = 0u;
    if (locked(TcSlot::Camo, static_cast<int>(s.soldier_camo))) s.soldier_camo = SoldierCamoId::AutoDefault;
    return s;
}

PrimaryWeaponId GunOf(const PlayerLoadoutConfig& l, TcSoldierClass cls, uint8_t team) {
    return static_cast<PrimaryWeaponId>(Selection(l, cls, team).primary_weapon_id);
}

// What hangs on a gun: on the one in use, or on another one since it was put away.
TcGunSetup SetupOf(const PlayerLoadoutConfig& l, TcSoldierClass cls, uint8_t team, PrimaryWeaponId gun) {
    const KitId kit = TcClassKit(cls);
    KitLoadoutSelection s = l.tc_kits[static_cast<size_t>(kit)];
    if (gun != GunOf(l, cls, team)) {
        const TcGunSetup& g = l.tc_guns[static_cast<size_t>(gun)];
        s.optic = g.optic;
        s.underbarrel = g.slot2;
        s.barrel = g.slot3;
        s.gun_camo = g.camo;
    }
    s.primary_weapon_id = static_cast<uint16_t>(gun);
    s = SanitizeTcLoadout(kit, s, UniformOf(team));
    DropLockedParts(s, team);
    return {s.optic, s.underbarrel, s.barrel, s.gun_camo};
}

const char* CaliberOf(PrimaryWeaponId id) {
    using P = PrimaryWeaponId;
    if (TcPrimary(id).cat == TcWeaponCategory::Shotgun) return "12 GAUGE";
    const char* n = TcPrimary(id).ini;
    struct Row { const char* key; const char* text; };
    static constexpr Row kRows[] = {
        {"pp19", "9x18mm"}, {"mp5k", "9x19mm"}, {"pp2000", "9x19mm"}, {"ump", ".45 ACP"}, {"mp7", "4.6x30mm"}, {"p90", "5.7x28mm"},
        {"val", "9x39mm"}, {"qb", "5.8x42mm"}, {"type88", "5.8x42mm"}, {"l96", "7.62x51mm NATO"}, {"hk417", "7.62x51mm NATO"},
        {"jng90", "7.62x51mm NATO"}, {"g3", "7.62x51mm NATO"}, {"scarh", "7.62x51mm NATO"}, {"m240", "7.62x51mm NATO"}, {"m60", "7.62x51mm NATO"},
        {"mk11", "7.62x51mm NATO"}, {"m40a5", "7.62x51mm NATO"}, {"m39", "7.62x51mm NATO"}, {"m98", ".338 LAPUA"},
        {"sv98", "7.62x54mmR"}, {"svd", "7.62x54mmR"}, {"pkp", "7.62x54mmR"}, {"pecheneg", "7.62x54mmR"}, {"sks", "7.62x39mm"},
        {"aks", "5.45x39mm"}, {"ak74", "5.45x39mm"}, {"aek", "5.45x39mm"}, {"an94", "5.45x39mm"}, {"rpk", "5.45x39mm"},
    };
    if (std::strstr(n, "g36")) return "5.56x45mm NATO";
    for (const Row& r : kRows) if (std::strstr(n, r.key)) return r.text;
    return "5.56x45mm NATO";
}

struct GunStats {
    float damage = 0.0f, accuracy = 0.0f, stability = 0.0f, hip = 0.0f, range = 0.0f;   // 0..1
    int rpm = 0, mag = 0, range_m = 0, muzzle = 0;
    uint8_t modes = 1u;
};

GunStats StatsOf(PrimaryWeaponId gun, const TcGunSetup& setup) {
    const TcWeaponBallisticSpec& spec = assets::GetTcWeaponBallisticSpec(gun);
    KitLoadoutSelection sel;
    sel.primary_weapon_id = static_cast<uint16_t>(gun);
    sel.optic = setup.optic;
    sel.underbarrel = setup.slot2;
    sel.barrel = setup.slot3;
    const sim::TcEvaluatedShotBallistics shot = sim::EvalTcShotBallistics(spec, sel);
    const bool rests = setup.slot2 == UnderbarrelAttachment::Bipod;
    const sim::TcEvaluatedSpreadResult aimed = sim::EvalTcGunSpreadCone(spec, sel, true, false, rests, false, false, false, SelHasLaser(sel));
    const sim::TcEvaluatedSpreadResult hip = sim::EvalTcGunSpreadCone(spec, sel, false, false, false, false, false, false, SelHasLaser(sel));
    auto sat = [](float v) { return std::clamp(v, 0.04f, 1.0f); };
    GunStats o;
    const float hurt = shot.start_damage * static_cast<float>(shot.pellets_per_shot);
    o.damage = sat(std::sqrt(hurt / 130.0f));
    o.accuracy = sat(1.0f - std::sqrt(std::max(0.0f, aimed.cone.min_angle_deg) / 1.6f));
    o.stability = sat(1.0f - std::sqrt((aimed.recoil_pitch_deg + aimed.recoil_yaw_abs_deg) / 3.2f));
    o.hip = sat(1.0f - hip.cone.min_angle_deg / 6.0f);
    const float reach = shot.falloff_start_m + (shot.falloff_end_m - shot.falloff_start_m) * (shot.end_damage / std::max(1.0f, shot.start_damage));
    o.range = sat(std::sqrt(reach * shot.end_damage / 5200.0f));
    o.rpm = static_cast<int>(std::lround(spec.effective_rpm > 1.0f ? spec.effective_rpm : spec.rate_of_fire_rpm));
    o.mag = spec.mag_size;
    if (SelHasExtendedMag(sel)) o.mag = static_cast<int>(static_cast<float>(o.mag) * 1.5f);
    o.range_m = static_cast<int>(std::lround(shot.falloff_end_m));
    o.muzzle = static_cast<int>(std::lround(shot.muzzle_speed_mps));
    o.modes = spec.handling.fire_modes;
    return o;
}

template <typename E>
void AddFitting(std::vector<TcItem>& out, uint32_t mask, TcUiName (*name)(E)) {
    for (int i = 0; i < static_cast<int>(E::Count); ++i) {
        if ((mask >> i) & 1u) out.push_back({i, name(static_cast<E>(i)), ""});
    }
}

bool IsCloth(TcSlot slot, const TcUiName& ui) { return slot == TcSlot::Camo || (slot == TcSlot::GunCamo && std::strstr(ui.picture, "camo/")); }

// What the player has to do for a thing: in a word or two, or with how far they have got. The points for co-op missions are those of
// the career, because there are no such missions here.
struct Goal { std::string brief, whole, progress; float part = 0.0f; };

Goal GoalOf(const TcUnlockWay& w, PrimaryWeaponId gun) {
    using By = TcUnlockWay::By;
    const TcRules& rules = *s_career->Rules();
    const int32_t got = std::min(s_career->Reached(w), w.need);
    Goal g;
    g.part = static_cast<float>(got) / static_cast<float>(std::max(1, w.need));
    g.progress = std::to_string(got) + " / " + std::to_string(w.need) + (w.by == By::Kills || w.by == By::Award ? "" : " PTS");
    g.brief = g.progress;
    switch (w.by) {
    case By::Rank:
        g.brief = "RANK " + std::to_string(w.of);
        g.whole = "REACH RANK " + std::to_string(w.of) + ": " + UpperText(assets::TcUiText(rules.career.ranks[static_cast<size_t>(w.of)].name_id.c_str(), ""));
        break;
    case By::Class: g.whole = "SCORE AS " + std::string(ClassName(static_cast<TcSoldierClass>(w.of))); break;
    case By::Coop: g.whole = "SCORE IN ANY MATCH"; break;
    case By::Kills:
        g.brief += " KILLS";
        g.whole = "KILLS WITH THE " + NameOfItem(TcPrimaryUi(gun));
        break;
    case By::Award:
        g.brief = "ASSIGNMENT";
        g.whole = "WIN " + UpperText(assets::TcUiText(rules.awards.awards[static_cast<size_t>(w.of)].name.c_str(), "THE ASSIGNMENT"));
        break;
    }
    return g;
}

} // namespace

void TcUseCareer(const sim::TcCareer* career) { s_career = career; }
const sim::TcCareer* TcCareerInUse() { return s_career; }

const TcUnlockWay* TcLockOn(TcSlot slot, int value, PrimaryWeaponId gun, uint8_t team) {
    if (!s_career || !s_career->Earning() || !s_career->Rules()) return nullptr;
    const uint8_t v = static_cast<uint8_t>(value);
    const int32_t weapon = TcAwards::At(s_career->Rules()->awards.gun, static_cast<size_t>(gun));
    const auto part = [&](size_t place) { return s_career->LockOnPart(weapon, place, v); };
    switch (slot) {
    case TcSlot::Primary: return s_career->LockOn(TcUnlockKind::Gun, v, team);
    case TcSlot::Optic:   return part(0u);
    case TcSlot::Slot2:   return part(1u);
    case TcSlot::Slot3:   return part(2u);
    case TcSlot::GunCamo: return s_career->LockOnCamo(weapon, v);
    case TcSlot::Sidearm: return s_career->LockOn(TcUnlockKind::Sidearm, v, team);
    case TcSlot::Gadget1:
    case TcSlot::Gadget2: return s_career->LockOn(TcUnlockKind::Gadget, v, team);
    case TcSlot::Bolt:    return s_career->LockOn(TcUnlockKind::Bolt, v, team);
    case TcSlot::Spec:    return s_career->LockOn(TcUnlockKind::Spec, v, team);
    case TcSlot::Camo:    return s_career->LockOn(TcUnlockKind::Camo, v, team);
    default: return nullptr;
    }
}

std::vector<TcItem> TcItemsFor(TcSlot slot, TcSoldierClass cls, uint8_t team, const PlayerLoadoutConfig& l) {
    std::vector<TcItem> out;
    const PrimaryWeaponId gun = GunOf(l, cls, team);
    switch (slot) {
    case TcSlot::Primary: {
        // The class's own guns first, then what every class may carry
        const uint8_t bit = KitClassBit(TcClassKit(cls));
        for (int pass = 0; pass < 3; ++pass) {
            for (size_t i = 1u; i < kTcPrimaryCount; ++i) {
                const TcPrimaryInfo& p = kTcPrimaries[i];
                if (!(p.classes & bit)) continue;
                const int group = p.cat == TcWeaponCategory::Shotgun ? 2 : (p.cat == TcWeaponCategory::Pdw ? 1 : 0);
                if (group != pass) continue;
                out.push_back({static_cast<int>(i), TcPrimaryUi(static_cast<PrimaryWeaponId>(i)), TcWeaponCategoryName(p.cat)});
            }
        }
        break;
    }
    case TcSlot::Optic: AddFitting<OpticAttachment>(out, TcGunOptionsFor(gun).optics, TcOpticUi); break;
    case TcSlot::Slot2: AddFitting<UnderbarrelAttachment>(out, TcGunOptionsFor(gun).slot2, TcSlot2Ui); break;
    case TcSlot::Slot3: {
        uint32_t mask = TcGunOptionsFor(gun).slot3;
        if (mask & OptBit(BarrelAttachment::Buckshot)) mask &= ~1u;    // a shotgun always has some kind of shell
        AddFitting<BarrelAttachment>(out, mask, TcSlot3Ui);
        break;
    }
    case TcSlot::GunCamo:
        for (uint8_t i = 0u; i <= kTcGunCamos; ++i) if (TcGunOptionsFor(gun).fits_camo(i)) out.push_back({i, assets::TcGunCamoUi(gun, i), ""});
        break;
    case TcSlot::Sidearm:
        for (size_t i = 1u; i < kTcSidearmCount; ++i) out.push_back({static_cast<int>(i), TcSidearmUi(static_cast<uint8_t>(i), team), ""});
        break;
    case TcSlot::Gadget1:
    case TcSlot::Gadget2: {
        const int n = slot == TcSlot::Gadget1 ? 1 : 2;
        const KitGadgetId first = TcDefaultGadget(cls, n);
        out.push_back({static_cast<int>(first), TcGadgetUi(first, team), ""});
        for (int i = 1; i < static_cast<int>(KitGadgetId::Count); ++i) {
            const KitGadgetId g = static_cast<KitGadgetId>(i);
            if (g != first && IsTcGadgetValid(cls, n, g)) out.push_back({i, TcGadgetUi(g, team), ""});
        }
        if (IsTcGadgetValid(cls, n, KitGadgetId::None)) out.push_back({0, TcGadgetUi(KitGadgetId::None, team), ""});
        break;
    }
    case TcSlot::Bolt:
        if (TcSlotShown(slot, cls, team, l)) for (uint8_t i = 0u; i < kCrossbowBolts; ++i) out.push_back({i, TcBoltUi(i), ""});
        break;
    case TcSlot::Knife:
        for (uint8_t i = 0u; i < kTcKnives; ++i) out.push_back({i, TcKnifeUi(i), ""});
        break;
    case TcSlot::Spec:
        for (int i = 0; i < 16; ++i) if (i != 8) out.push_back({i, TcSpecUi(static_cast<uint8_t>(i)), i < 8 ? "YOURSELF" : "WHOLE SQUAD"});
        break;
    case TcSlot::Camo:
        for (int i = 0; i < static_cast<int>(SoldierCamoId::Count); ++i) {
            if (static_cast<SoldierCamoId>(i) == SoldierCamoId::Desert) continue;      // the same cloth as the default
            out.push_back({i, TcCamoUi(static_cast<SoldierCamoId>(i), team), ""});
        }
        break;
    default: break;
    }
    return out;
}

int TcItemInUse(TcSlot slot, TcSoldierClass cls, uint8_t team, const PlayerLoadoutConfig& l) {
    const KitLoadoutSelection s = Selection(l, cls, team);
    switch (slot) {
    case TcSlot::Primary: return static_cast<int>(s.primary_weapon_id);
    case TcSlot::Optic:   return static_cast<int>(s.optic);
    case TcSlot::Slot2:   return static_cast<int>(s.underbarrel);
    case TcSlot::Slot3:   return static_cast<int>(s.barrel);
    case TcSlot::GunCamo: return static_cast<int>(s.gun_camo);
    case TcSlot::Sidearm: return static_cast<int>(TcSidearm(s.sidearm_id, team).id);
    case TcSlot::Gadget1: return static_cast<int>(s.gadget1);
    case TcSlot::Gadget2: return static_cast<int>(s.gadget2);
    case TcSlot::Bolt:    return static_cast<int>(s.bolt);
    case TcSlot::Knife:   return static_cast<int>(s.knife);
    case TcSlot::Spec:    return static_cast<int>(s.specialization);
    case TcSlot::Camo:    return static_cast<int>(s.soldier_camo);
    default: return 0;
    }
}

void TcEquip(TcSlot slot, int value, TcSoldierClass cls, uint8_t team, PlayerLoadoutConfig& l) {
    const KitId kit = TcClassKit(cls);
    KitLoadoutSelection& s = l.tc_kits[static_cast<size_t>(kit)];
    switch (slot) {
    case TcSlot::Primary: {
        // The gun that goes away keeps its attachments and its paint, the other one comes with those it had
        const KitLoadoutSelection now = Selection(l, cls, team);
        if (value == static_cast<int>(now.primary_weapon_id)) return;
        l.tc_guns[now.primary_weapon_id] = {now.optic, now.underbarrel, now.barrel, now.gun_camo};
        const TcGunSetup& g = l.tc_guns[static_cast<size_t>(ClampPrimaryWeaponId(static_cast<uint32_t>(value)))];
        s.optic = g.optic;
        s.underbarrel = g.slot2;
        s.barrel = g.slot3;
        s.gun_camo = g.camo;
        // The side's own gun is kept as "default", so that it follows a change of sides
        s.primary_weapon_id = static_cast<PrimaryWeaponId>(value) == TcDefaultPrimary(kit, team) ? 0u : static_cast<uint16_t>(value);
        break;
    }
    case TcSlot::Optic:   s.optic = static_cast<OpticAttachment>(value); break;
    case TcSlot::Slot2:   s.underbarrel = static_cast<UnderbarrelAttachment>(value); break;
    case TcSlot::Slot3:   s.barrel = static_cast<BarrelAttachment>(value); break;
    case TcSlot::GunCamo: s.gun_camo = static_cast<uint8_t>(value); break;
    case TcSlot::Sidearm: s.sidearm_id = value == static_cast<int>(TcSidearm(0u, team).id) ? 0u : static_cast<uint8_t>(value); break;
    case TcSlot::Gadget1: s.gadget1 = static_cast<KitGadgetId>(value); break;
    case TcSlot::Gadget2: s.gadget2 = static_cast<KitGadgetId>(value); break;
    case TcSlot::Bolt:    s.bolt = static_cast<uint8_t>(value); break;
    case TcSlot::Knife:   s.knife = static_cast<uint8_t>(value); break;
    case TcSlot::Spec:    s.specialization = static_cast<uint8_t>(value); break;
    case TcSlot::Camo:    s.soldier_camo = static_cast<SoldierCamoId>(value); break;
    default: break;
    }
}

bool TcSlotShown(TcSlot slot, TcSoldierClass cls, uint8_t team, const PlayerLoadoutConfig& l) {
    if (slot != TcSlot::Bolt) return true;
    const KitLoadoutSelection s = Selection(l, cls, team);
    return IsCrossbow(s.gadget1) || IsCrossbow(s.gadget2);
}

const char* TcSlotName(TcSlot slot, TcSoldierClass cls, uint8_t team, const PlayerLoadoutConfig& l) {
    switch (slot) {
    case TcSlot::Primary: return assets::TcUiText("ID_P_CAT_MAINWEAPON", "PRIMARY WEAPON");
    case TcSlot::Optic:   return assets::TcUiText("ID_P_CAT_OPTICS", "OPTICS");
    case TcSlot::Slot2:   return "PRIMARY ATTACHMENT";
    case TcSlot::Slot3:
        return TcGunOptionsFor(GunOf(l, cls, team)).fits(BarrelAttachment::Buckshot)
            ? assets::TcUiText("ID_P_CAT_AMMO", "AMMO TYPE") : "SECONDARY ATTACHMENT";
    case TcSlot::GunCamo: return "WEAPON CAMOUFLAGE";
    case TcSlot::Sidearm: return assets::TcUiText("ID_P_CAT_SIDEARM", "SIDEARM");
    case TcSlot::Gadget1: return "GADGET 1";
    case TcSlot::Gadget2: return "GADGET 2";
    case TcSlot::Bolt:    return assets::TcUiText("ID_P_CAT_AMMO", "AMMO TYPE");
    case TcSlot::Knife:   return assets::TcUiText("ID_P_WNAME_knife", "KNIFE");
    case TcSlot::Spec:    return assets::TcUiText("ID_P_CAT_SPECIALIZATION", "SPECIALIZATION");
    case TcSlot::Camo:    return assets::TcUiText("ID_P_CAT_CAMO", "CAMOUFLAGE PATTERN");
    default: return "";
    }
}

DeployRequest TcDeployRequest(const DeployRequest& request) {
    DeployRequest r = request;
    const TcSoldierClass cls = KitToTcSoldierClass(r.kit);
    r.kit = TcClassKit(cls);
    const KitLoadoutSelection s = Selection(request.loadout, cls, static_cast<uint8_t>(r.team));
    r.loadout.SetTcRules(true);
    r.loadout.for_kit(r.kit) = s;
    r.primary_weapon_id = static_cast<uint8_t>(s.primary_weapon_id);
    r.soldier_camo = static_cast<uint8_t>(s.soldier_camo);
    return r;
}

// ---------------------------------------------------------------------------
// Tiles, the grid of choices and the panel with the data of an item
// ---------------------------------------------------------------------------

void TcMenu::ItemTile(TcPen& p, float x, float y, float w, float h, const TcUiName& ui, TcSlot slot, bool selected, bool hot, bool named, const std::string& locked) {
    if (selected) p.Down(x, y, w, h, Rgb(246, 249, 251, 0.97f), Rgb(186, 197, 205, 0.97f));
    else if (hot) p.Down(x, y, w, h, Rgb(92, 128, 152, 0.96f), Rgb(82, 110, 130, 0.96f));
    else p.Down(x, y, w, h, Rgb(34, 48, 57, 0.94f), Rgb(46, 64, 75, 0.94f));
    const float label = named ? 13.0f : 0.0f;
    const bool cloth = IsCloth(slot, ui);
    const Vec4 ink = selected ? Rgb(16, 26, 34) : (hot ? Rgb(255, 255, 255) : Rgb(208, 230, 242, 0.95f));
    if (cloth) p.Persistence(ui.picture, x + 5.0f, y + 4.0f, w - 10.0f, h - 8.0f - label, {1.0f, 1.0f, 1.0f, 1.0f});
    else p.Persistence(ui.picture, x + 5.0f, y + 3.0f, w - 10.0f, h - 6.0f - label, ink);
    if (named) p.Ink(x + 5.0f, y + h - 4.5f, NameOfItem(ui), 12.0f, selected ? Rgb(16, 26, 34) : Rgb(222, 238, 247), 0, w - 10.0f, TcFace::MenuBold);
    p.Frame(x, y, w, h, selected ? Rgb(255, 255, 255, 0.9f) : Rgb(170, 215, 240, hot ? 0.55f : 0.13f));
    if (!locked.empty()) {
        p.Rect(x + 1.0f, y + 1.0f, w - 2.0f, h - 2.0f - label, Rgb(8, 12, 15, 0.62f));
        p.Icon("iconsshared/iconsshared_padlock", x + 5.0f, y + 4.0f, 0.46f);
        p.Ink(x + 22.0f, y + 15.5f, locked, 12.0f, Rgb(255, 176, 84), 0, w - 27.0f, TcFace::MenuBold);
    } else if (hot && !selected) p.Icon("button/plussign", x + w - 20.0f, y + 1.0f, 0.8f);
}

int TcMenu::ItemGrid(TcPen& p, float x, float y, float w, float h, int columns, float tile_h, TcSlot slot, DeployRequest& deploy, bool live) {
    const TcSoldierClass cls = KitToTcSoldierClass(deploy.kit);
    const std::vector<TcItem> items = TcItemsFor(slot, cls, deploy.team, deploy.loadout);
    const int in_use = TcItemInUse(slot, cls, deploy.team, deploy.loadout);
    const PrimaryWeaponId gun = GunOf(deploy.loadout, cls, deploy.team);
    const float gap = 3.0f, bar = 7.0f, head = 21.0f;
    const float tile_w = (w - bar - gap * static_cast<float>(columns)) / static_cast<float>(columns);

    struct Place { float x, y; bool heading; };
    std::vector<Place> at(items.size());
    float yy = 0.0f;
    int col = 0;
    const char* group = "";
    std::vector<std::pair<float, const char*>> heads;
    for (size_t i = 0u; i < items.size(); ++i) {
        if (items[i].group[0] && std::strcmp(group, items[i].group) != 0) {
            if (col > 0) { yy += tile_h + gap; col = 0; }
            group = items[i].group;
            heads.push_back({yy, group});
            yy += head;
        }
        at[i] = {static_cast<float>(col) * (tile_w + gap), yy, false};
        if (++col == columns) { col = 0; yy += tile_h + gap; }
    }
    if (col > 0) yy += tile_h + gap;
    const float most = std::max(0.0f, yy - gap - h);
    if (grid_slot_ != slot) {
        grid_slot_ = slot;
        scroll_ = 0.0f;
        for (size_t i = 0u; i < items.size(); ++i) {
            if (items[i].value == in_use && at[i].y + tile_h > h) scroll_ = at[i].y + tile_h - h * 0.6f;
        }
    }
    if (live && p.in.wheel_delta != 0 && p.Over(x, y, w, h)) scroll_ -= (p.in.wheel_delta > 0 ? 1.0f : -1.0f) * (tile_h + gap);
    scroll_ = std::clamp(scroll_, 0.0f, most);

    p.Clip(x, y, w, h);
    for (const auto& g : heads) {
        const float gy = y + g.first - scroll_;
        if (gy + head > y && gy < y + h) p.Bold(x + 3.0f, gy + 15.5f, g.second, 14.0f, TcLook::Friend);
    }
    int hovered = -1;
    for (size_t i = 0u; i < items.size(); ++i) {
        const float tx = x + at[i].x, ty = y + at[i].y - scroll_;
        if (ty + tile_h < y || ty > y + h) continue;
        const bool hot = live && p.my >= y && p.my < y + h && p.Hot(tx, ty, tile_w, tile_h);
        const TcUnlockWay* lock = TcLockOn(slot, items[i].value, gun, deploy.team);
        ItemTile(p, tx, ty, tile_w, tile_h, items[i].ui, slot, items[i].value == in_use, hot, true, lock ? GoalOf(*lock, gun).brief : "");
        if (!hot) continue;
        hovered = items[i].value;
        if (p.in.lmb_clicked && !lock) TcEquip(slot, items[i].value, cls, deploy.team, deploy.loadout);
    }
    p.Unclip();
    if (most > 0.5f) {
        const float bx = x + w - bar + 2.0f, len = std::max(24.0f, h * h / yy);
        p.Rect(bx, y, bar - 3.0f, h, Rgb(170, 215, 240, 0.10f));
        p.Rect(bx, y + (h - len) * scroll_ / most, bar - 3.0f, len, Rgb(170, 215, 240, 0.60f));
        if (live && p.in.lmb_down && p.Over(bx - 5.0f, y, bar + 8.0f, h)) scroll_ = std::clamp((p.my - y - len * 0.5f) / std::max(1.0f, h - len), 0.0f, 1.0f) * most;
    }
    return hovered;
}

TcGunFacts TcFactsOf(PrimaryWeaponId gun) {
    const GunStats s = StatsOf(gun, {});
    return {CaliberOf(gun), s.rpm, s.range_m, s.modes};
}

void TcFireModes(TcPen& p, uint8_t modes, float x, float y) {
    // One shot (also bolt and pump), burst, automatic
    static constexpr struct { uint8_t bits; const char* icon; } kModes[3] = {
        {28u, "hudtextures/misc/single"}, {2u, "hudtextures/misc/burst"}, {1u, "hudtextures/misc/auto"}};
    for (int i = 0; i < 3; ++i) {
        const bool has = (modes & kModes[i].bits) != 0u;
        p.IconIn(kModes[i].icon, x + 34.0f * static_cast<float>(i), y, 30.0f, 16.0f, {1.0f, 1.0f, 1.0f, has ? 1.0f : 0.18f});
    }
}

void TcMenu::Intel(TcPen& p, float x, float y, float w, float h, TcSlot slot, int value, const DeployRequest& deploy) {
    const TcSoldierClass cls = KitToTcSoldierClass(deploy.kit);
    const uint8_t team = deploy.team;
    TcUiName ui{};
    for (const TcItem& i : TcItemsFor(slot, cls, team, deploy.loadout)) if (i.value == value) ui = i.ui;
    const PrimaryWeaponId carried = GunOf(deploy.loadout, cls, team);
    const bool attachment = slot == TcSlot::Optic || slot == TcSlot::Slot2 || slot == TcSlot::Slot3;
    const bool gun = slot == TcSlot::Primary;

    p.Panel(x, y, w, h);
    const float pic_h = std::min(h * 0.30f, 116.0f);
    p.Across(x, y, w, pic_h, Rgb(62, 104, 132, 0.55f), Rgb(30, 44, 54, 0.45f));
    if (IsCloth(slot, ui)) p.Persistence(ui.picture, x + 14.0f, y + 12.0f, w - 28.0f, pic_h - 24.0f);
    else p.Persistence(ui.picture, x + 14.0f, y + 8.0f, w - 28.0f, pic_h - 16.0f, Rgb(228, 243, 251));
    float ty = y + pic_h + 24.0f;
    p.Bold(x + 9.0f, ty, NameOfItem(ui), 22.0f, TcLook::Hud, 0, w - 18.0f);

    const float bars = gun || attachment ? (h > 330.0f ? 216.0f : 196.0f) : 0.0f;
    const char* text = ui.desc_id[0] ? assets::TcUiText(ui.desc_id, "") : "";
    if (slot == TcSlot::Spec && !text[0]) text = TcSpecInfo(static_cast<uint8_t>(value)).text;
    ty += 19.0f;
    if (const TcUnlockWay* lock = TcLockOn(slot, value, carried, team); lock && y + h - bars - ty < 48.0f) { // over the picture, for want of room
        p.Icon("iconsshared/iconsshared_padlock", x + 8.0f, y + 6.0f, 0.46f);
        p.Bold(x + 26.0f, y + 18.0f, GoalOf(*lock, carried).whole, 14.0f, TcLook::Orange, 0, w - 34.0f);
    } else if (lock) {
        const Goal g = GoalOf(*lock, carried);
        p.Icon("iconsshared/iconsshared_padlock", x + 10.0f, ty - 11.0f, 0.55f);
        p.Bold(x + 32.0f, ty + 2.0f, g.whole, 15.0f, TcLook::Orange, 0, w - 42.0f);
        p.Rect(x + 32.0f, ty + 9.0f, w - 160.0f, 8.0f, Rgb(0, 0, 0, 0.55f));
        p.Across(x + 32.0f, ty + 9.0f, (w - 160.0f) * g.part, 8.0f, Rgb(226, 138, 46), Rgb(255, 178, 92));
        p.Bold(x + w - 9.0f, ty + 17.5f, g.progress, 14.0f, TcLook::Hud, 2, 112.0f);
        ty += 38.0f;
    }
    const float text_room = y + h - bars - ty - 10.0f;
    if (text && text[0] && text_room > 14.0f) {
        for (const std::string& line : p.Wrap(text, 14.0f, w - 20.0f, static_cast<size_t>(text_room / 16.5f) + 1u)) {
            p.Text(x + 9.0f, ty, line, 14.0f, TcLook::Dim);
            ty += 16.5f;
        }
    }
    if (bars <= 0.0f) return;

    // TC's intel box, with bars that show what the attachment under the mouse would change
    const PrimaryWeaponId shown = gun ? static_cast<PrimaryWeaponId>(value) : carried;
    const TcGunSetup now = SetupOf(deploy.loadout, cls, team, shown);
    TcGunSetup then = now;
    if (slot == TcSlot::Optic) then.optic = static_cast<OpticAttachment>(value);
    if (slot == TcSlot::Slot2) then.slot2 = static_cast<UnderbarrelAttachment>(value);
    if (slot == TcSlot::Slot3) then.slot3 = static_cast<BarrelAttachment>(value);
    const GunStats a = StatsOf(shown, now), b = then == now ? a : StatsOf(shown, then);
    float ry = y + h - bars + 18.0f;
    p.Rect(x + 9.0f, ry - 19.0f, w - 18.0f, 1.0f, Rgb(170, 215, 240, 0.25f));
    p.Bold(x + 9.0f, ry, assets::TcUiText("ID_M_CUST_INFOHEADER", "INTEL"), 19.0f, TcLook::Orange);
    p.Bold(x + 9.0f + p.Width(assets::TcUiText("ID_M_CUST_INFOHEADER", "INTEL"), 19.0f, TcFace::MenuBold) + 5.0f, ry, "//", 19.0f, TcLook::Hud);
    auto fact = [&](const char* label, const std::string& v) {
        ry += 18.0f;
        p.Bold(x + 9.0f, ry, label, 14.0f, TcLook::Hud);
        if (!v.empty()) p.Bold(x + w - 9.0f, ry, v, 14.0f, TcLook::Friend, 2);
    };
    char t[48];
    fact(assets::TcUiText("ID_M_CUST_AMMO", "AMMO"), std::string(CaliberOf(shown)));
    std::snprintf(t, sizeof(t), "%d", b.rpm);
    fact(assets::TcUiText("ID_M_CUST_ROF", "RATE OF FIRE"), t);
    std::snprintf(t, sizeof(t), "%d", b.mag);
    fact("MAGAZINE", t);
    fact(assets::TcUiText("ID_M_CUST_FIREMODES", "FIRE MODES"), "");
    TcFireModes(p, b.modes, x + w - 107.0f, ry - 13.0f);
    ry += 6.0f;
    auto bar = [&](const char* label, float from, float to) {
        ry += 17.0f;
        p.Text(x + 9.0f, ry, label, 13.0f, TcLook::Plain);
        const float bx = x + 104.0f, bw = w - 113.0f, by = ry - 8.5f, bh = 8.0f;
        p.Rect(bx, by, bw, bh, Rgb(0, 0, 0, 0.55f));
        const float low = std::min(from, to), high = std::max(from, to);
        p.Across(bx, by, bw * low, bh, Rgb(110, 170, 205, 0.95f), Rgb(196, 230, 246, 0.95f));
        if (high - low > 0.004f) p.Rect(bx + bw * low, by, std::max(2.0f, bw * (high - low)), bh, to > from ? Rgb(120, 214, 70) : Rgb(236, 74, 52));
    };
    bar("DAMAGE", a.damage, b.damage);
    bar("ACCURACY", a.accuracy, b.accuracy);
    bar("STABILITY", a.stability, b.stability);
    bar("HIP FIRE", a.hip, b.hip);
    bar("RANGE", a.range, b.range);
}

// ---------------------------------------------------------------------------
// Customize screen
// ---------------------------------------------------------------------------

MenuAction TcMenu::Customize(TcPen& p, DeployRequest& deploy) {
    MenuAction act;
    Backdrop(p, 0.60f);
    Title(p, assets::TcUiText("ID_M_CUST_KITSSUB_TITLE_PATH", "CUSTOMIZE / KITS"), assets::TcUiText("ID_M_CUST_KITSSUB_TITLE", "LOADOUT"));

    // The four classes
    TcSoldierClass cls = KitToTcSoldierClass(deploy.kit);
    for (int i = 0; i < 4; ++i) {
        const TcSoldierClass c = static_cast<TcSoldierClass>(i);
        const float x = 96.0f + static_cast<float>(i) * 163.0f, w = 160.0f;
        const bool on = c == cls, hot = p.Hot(x, 97.0f, w, 34.0f);
        if (on) p.Bar(x, 97.0f, w, 34.0f, TcBar::Orange);
        else p.Row(x, 97.0f, w, 34.0f, false, hot);
        p.Picture(ClassPicture(c), x + 7.0f, 101.0f, 26.0f, 26.0f, on ? Rgb(20, 22, 24) : Rgb(255, 255, 255, 0.92f));
        p.Bold(x + 40.0f, 120.5f, ClassName(c), 18.0f, on ? TcLook::Dark : TcLook::Hud, 0, w - 46.0f);
        const bool key = p.in.typed_char == static_cast<char>('1' + i);
        if ((hot && p.in.lmb_clicked) || key) { deploy.kit = TcClassKit(c); deploy.spy = false; cls = c; grid_slot_ = TcSlot::Count; }
    }
    p.Bar(749.0f, 97.0f, 435.0f, 34.0f, UniformOf(deploy.team) == 2u ? TcBar::Enemy : TcBar::Friend);
    p.Bold(758.0f, 120.5f, UniformOf(deploy.team) == 2u ? "RU" : "US", 20.0f, TcLook::Hud);
    p.Bold(1175.0f, 120.5f, TcSlotName(custom_slot_, cls, deploy.team, deploy.loadout), 18.0f, TcLook::Hud, 2, 330.0f);

    // The arrow keys: up and down through the places, to the sides through what may go there
    std::vector<TcSlot> places; // the bolt right under the crossbow it goes on
    for (int i = 0; i < static_cast<int>(TcSlot::Count); ++i) {
        const TcSlot slot = static_cast<TcSlot>(i);
        if (slot != TcSlot::Bolt) places.push_back(slot);
        if ((slot == TcSlot::Gadget1 || slot == TcSlot::Gadget2) && IsCrossbow(static_cast<KitGadgetId>(TcItemInUse(slot, cls, deploy.team, deploy.loadout)))) places.push_back(TcSlot::Bolt);
    }
    const int n_places = static_cast<int>(places.size());
    int place = static_cast<int>(std::find(places.begin(), places.end(), custom_slot_) - places.begin());
    if (place == n_places) custom_slot_ = TcSlot::Gadget1; // no crossbow any more
    else if (p.in.step_y != 0) custom_slot_ = places[static_cast<size_t>(((place + p.in.step_y) % n_places + n_places) % n_places)];
    if (p.in.step_x != 0) {
        const std::vector<TcItem> items = TcItemsFor(custom_slot_, cls, deploy.team, deploy.loadout);
        const int in_use = TcItemInUse(custom_slot_, cls, deploy.team, deploy.loadout), n = static_cast<int>(items.size());
        const PrimaryWeaponId gun = GunOf(deploy.loadout, cls, deploy.team);
        int at = 0;
        while (at < n && items[static_cast<size_t>(at)].value != in_use) ++at;
        for (int i = 1; i < n; ++i) {
            const TcItem& next = items[static_cast<size_t>(((at + i * p.in.step_x) % n + n) % n)];
            if (TcLockOn(custom_slot_, next.value, gun, deploy.team)) continue;
            TcEquip(custom_slot_, next.value, cls, deploy.team, deploy.loadout);
            grid_slot_ = TcSlot::Count;
            break;
        }
    }

    // What the soldier carries
    const float list_y = 134.0f, row_h = 445.0f / static_cast<float>(n_places) - 2.0f, k = row_h / 42.5f;
    p.Panel(96.0f, list_y, 262.0f, 445.0f);
    float y = list_y;
    for (const TcSlot slot : places) {
        const bool part = slot == TcSlot::Optic || slot == TcSlot::Slot2 || slot == TcSlot::Slot3 || slot == TcSlot::GunCamo || slot == TcSlot::Bolt;
        const float x = part ? 110.0f : 96.0f, w = part ? 248.0f : 262.0f;
        const bool on = slot == custom_slot_, hot = p.Hot(x, y, w, row_h);
        TcUiName ui{};
        const int in_use = TcItemInUse(slot, cls, deploy.team, deploy.loadout);
        for (const TcItem& it : TcItemsFor(slot, cls, deploy.team, deploy.loadout)) if (it.value == in_use) ui = it.ui;
        p.Row(x, y, w, row_h, on, hot);
        if (on) p.Rect(x, y, 3.0f, row_h, Rgb(255, 146, 43));
        p.Text(x + 9.0f, y + 13.5f * k, TcSlotName(slot, cls, deploy.team, deploy.loadout), 11.5f, TcLook::Dim, 0, 140.0f);
        p.Bold(x + 9.0f, y + 31.5f * k, NameOfItem(ui), 16.0f, on ? TcLook::Hud : TcLook::Plain, 0, w - 116.0f);
        if (IsCloth(slot, ui)) p.Persistence(ui.picture, x + w - 100.0f, y + 9.0f, 94.0f, 24.0f);
        else p.Persistence(ui.picture, x + w - 102.0f, y + 4.0f, 96.0f, row_h - 8.0f, Rgb(220, 239, 249, on ? 1.0f : 0.80f));
        if (hot && p.in.lmb_clicked) custom_slot_ = slot;
        y += row_h + 2.0f;
    }

    const int columns = custom_slot_ == TcSlot::Spec ? 2 : 3;
    p.Rect(361.0f, list_y, 385.0f, 445.0f, Rgb(6, 10, 13, 0.55f));
    const int hovered = ItemGrid(p, 364.0f, list_y + 3.0f, 382.0f, 439.0f, columns, 58.0f, custom_slot_, deploy, true);
    const int shown = hovered >= 0 ? hovered : TcItemInUse(custom_slot_, cls, deploy.team, deploy.loadout);
    Intel(p, 749.0f, list_y, 435.0f, 445.0f, custom_slot_, shown, deploy);

    if (in_front_) return act;
    const bool back = p.Button(96.0f, 592.0f, 160.0f, 34.0f, "BACK") || p.in.escape || p.in.backspace;
    if (p.Button(1024.0f, 592.0f, 160.0f, 34.0f, "DONE", TcBtn::Main) || p.in.enter || back) page_ = TcPage::Deploy;
    if (p.Button(259.0f, 592.0f, 160.0f, 34.0f, "RESET CLASS")) {
        ResetClass(deploy);
        grid_slot_ = TcSlot::Count;
    }
    return act;
}

void TcMenu::ResetClass(DeployRequest& deploy) {
    const TcSoldierClass cls = KitToTcSoldierClass(deploy.kit);
    const PrimaryWeaponId gun = GunOf(deploy.loadout, cls, static_cast<uint8_t>(deploy.team));
    deploy.loadout.tc_guns[static_cast<size_t>(gun)] = TcDefaultGunSetup(gun);
    deploy.loadout.tc_kits[static_cast<size_t>(TcClassKit(cls))] = DefaultTcLoadout(TcClassKit(cls));
}

} // namespace turncoat::ui

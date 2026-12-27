// Loadouts and what the soldiers carry on TC maps. Included by test_sim.cpp.

static bool test_tc_loadout_rules() {
    bool ok = true;
    const auto check = [&](bool c, const std::string& what) {
        if (!c) { std::fprintf(stderr, "[FAIL] TC loadouts: %s\n", what.c_str()); ok = false; }
        return c;
    };
    const auto same = [](const KitLoadoutSelection& a, const KitLoadoutSelection& b) {
        return a.primary_weapon_id == b.primary_weapon_id && a.optic == b.optic && a.barrel == b.barrel && a.underbarrel == b.underbarrel &&
               a.gadget1 == b.gadget1 && a.gadget2 == b.gadget2 && a.gadget3 == b.gadget3 && a.sidearm_id == b.sidearm_id &&
               a.specialization == b.specialization && a.tc_rules == b.tc_rules;
    };
    assets::PublishTcArsenal();

    // Every gun with every attachment on both sides: what comes back can be carried, and stays as it is
    // when it is checked again. TC2 maps refuse the guns that came with the TC arsenal.
    for (uint8_t k = 0u; k < static_cast<uint8_t>(KitId::Count); ++k) {
        const KitId kit = static_cast<KitId>(k);
        const TcSoldierClass cls = KitToTcSoldierClass(kit);
        for (uint32_t id = 0u; id < kTcPrimaryCount; ++id) {
            const auto gun = static_cast<PrimaryWeaponId>(id);
            const std::string who = std::string(kTcPrimaries[id].ini) + " kit " + std::to_string(k);
            const bool allowed = (TcPrimary(gun).classes & KitClassBit(kit)) != 0u;
            for (uint32_t n = 0u; n < kOpticSlots * kBarrelSlots * kUnderbarrelSlots; ++n) {
                KitLoadoutSelection raw = DefaultTcLoadout(kit);
                raw.primary_weapon_id = static_cast<uint16_t>(id);
                raw.optic = static_cast<OpticAttachment>(n % kOpticSlots);
                raw.barrel = static_cast<BarrelAttachment>(n / kOpticSlots % kBarrelSlots);
                raw.underbarrel = static_cast<UnderbarrelAttachment>(n / kOpticSlots / kBarrelSlots);
                raw.gadget1 = static_cast<KitGadgetId>(n % static_cast<uint32_t>(KitGadgetId::Count));
                raw.gadget2 = static_cast<KitGadgetId>((n / 3u) % static_cast<uint32_t>(KitGadgetId::Count));
                raw.sidearm_id = static_cast<uint8_t>(n % 24u);
                raw.specialization = static_cast<uint8_t>(n % 19u);
                const uint8_t team = static_cast<uint8_t>(1u + n % 2u);
                const KitLoadoutSelection s = sim::SanitizeKitLoadout(kit, raw, team);
                const auto carried = static_cast<PrimaryWeaponId>(s.primary_weapon_id);
                const TcGunOptions& fits = TcGunOptionsFor(carried);
                const bool good = s.tc_rules && carried == ((allowed && id != 0u) ? gun : TcDefaultPrimary(kit, team)) &&
                    fits.fits(s.optic) && fits.fits(s.barrel) && fits.fits(s.underbarrel) &&
                    IsTcGadgetValid(cls, 1, s.gadget1) && IsTcGadgetValid(cls, 2, s.gadget2) &&
                    s.sidearm_id < kTcSidearmCount && s.specialization < static_cast<uint8_t>(TcSpecialization::Count) &&
                    same(s, sim::SanitizeKitLoadout(kit, s, team));
                const bool kept = !allowed || id == 0u ||
                    ((!fits.fits(raw.optic) || s.optic == raw.optic) && (!fits.fits(raw.underbarrel) || s.underbarrel == raw.underbarrel));
                if (!check(good && kept, who + " choice " + std::to_string(n))) break;
            }
            KitLoadoutSelection old_rules = DefaultKitLoadout(kit);
            old_rules.primary_weapon_id = static_cast<uint16_t>(id);
            const auto got = sim::SanitizeKitLoadout(kit, old_rules).primary_weapon_id;
            check(id <= static_cast<uint32_t>(PrimaryWeaponId::P90) || got == 0u, who + " must not reach TC2 maps");
        }
    }

    // Bots: always something a player could choose, the same for the same seed, varied but mostly the side's own.
    for (uint8_t k = 0u; k < static_cast<uint8_t>(KitId::Count); ++k) {
        for (uint8_t team = 1u; team <= 2u; ++team) {
            const KitId kit = static_cast<KitId>(k);
            const std::string who = "bots, kit " + std::to_string(k) + " team " + std::to_string(team);
            std::array<uint32_t, kTcPrimaryCount> guns{};
            std::array<uint32_t, kTcSidearmCount> pistols{};
            uint32_t optics = 0u;
            constexpr uint32_t kBots = 4000u;
            for (uint32_t n = 0u; n < kBots; ++n) {
                const uint64_t seed = 0x9E3779B97F4A7C15ULL * (n + 1u);
                const sim::BotGear g = sim::PickBotGear(kit, team, seed), again = sim::PickBotGear(kit, team, seed);
                if (!check(std::memcmp(&g, &again, sizeof(g)) == 0, who + ": not repeatable")) break;
                const KitLoadoutSelection s = sim::GearSelection(g);
                if (!check(g.gun != 0u && same(s, sim::SanitizeKitLoadout(kit, s, team)), who + ": gear nobody may carry, seed " + std::to_string(n))) break;
                if (!check(s.gun_camo == 0u, who + ": a painted gun")) break;
                ++guns[g.gun];
                ++pistols[g.sidearm];
                optics |= 1u << g.optic;
            }
            const uint32_t issue = guns[static_cast<size_t>(TcDefaultPrimary(kit, team))];
            const auto kinds = std::count_if(guns.begin(), guns.end(), [](uint32_t c) { return c > 0u; });
            const auto pistol_kinds = std::count_if(pistols.begin(), pistols.end(), [](uint32_t c) { return c > 0u; });
            check(issue > kBots / 6u && issue < kBots * 6u / 10u, who + ": issue gun " + std::to_string(issue));
            check(kinds >= 10 && pistol_kinds >= 3 && std::popcount(optics) >= 4, who + ": too little variety");
        }
    }

    // A match by TC rules: magazines, sidearm and names are the ones of the chosen gear.
    LoadedLevel level = make_wake_island_test_level();
    level.mod_name = "TC";
    level.map_name = "MP_Subway";
    sim::SimConfig match;
    match.initial_bot_count = 64;
    match.thread_count = 4;
    sim::WarSimulation game;
    game.Init(level, match);
    const struct { KitId kit; uint8_t team; PrimaryWeaponId gun; uint8_t sidearm; PrimaryWeaponId expect; } cases[] = {
        { KitId::Assault, 1, PrimaryWeaponId::KitDefault, 0, PrimaryWeaponId::M16A3 },
        { KitId::AntiTank, 2, PrimaryWeaponId::KitDefault, 0, PrimaryWeaponId::Aks74u },
        { KitId::Support, 1, PrimaryWeaponId::M249, 11, PrimaryWeaponId::M249 },
        { KitId::Sniper, 2, PrimaryWeaponId::M98B, 18, PrimaryWeaponId::M98B },
        { KitId::Sniper, 1, PrimaryWeaponId::M416, 13, PrimaryWeaponId::Mk11 }, // not a recon's gun
    };
    for (const auto& c : cases) {
        DeployRequest req{};
        req.team = c.team;
        req.kit = c.kit;
        req.loadout.tc_kits[static_cast<size_t>(c.kit)].primary_weapon_id = static_cast<uint16_t>(c.gun);
        req.loadout.tc_kits[static_cast<size_t>(c.kit)].sidearm_id = c.sidearm;
        game.DeployPlayer(req);
        game.Tick(1.0f / 60.0f, PlayerInputState{});
        RenderFrameData f{};
        game.BuildRenderFrame(f);
        const auto& gun = assets::TcGun(c.expect);
        const auto& pistol = assets::TcSidearmItem(static_cast<SidearmId>(c.sidearm), c.team);
        const std::string who = TcPrimary(c.expect).name;
        check(f.hud.primary_weapon_id == static_cast<uint8_t>(c.expect), who + " is not in the player's hands but " + std::to_string(f.hud.primary_weapon_id));
        check(f.hud.primary_ammo == gun.spec.mag_size, who + ": magazine " + std::to_string(f.hud.primary_ammo));
        check(f.hud.sidearm_ammo == pistol.spec.mag_size && std::string(f.hud.sidearm_name) == TcSidearm(c.sidearm, c.team).name,
              who + ": sidearm " + f.hud.sidearm_name + " " + std::to_string(f.hud.sidearm_ammo));
    }
    std::printf("[TC loadouts] every gun x attachment, bots' gear, player's gear by TC rules -> %s\n", ok ? "OK" : "FAIL");
    return ok;
}

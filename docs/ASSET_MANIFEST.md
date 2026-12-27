# Turncoat Asset Manifest

Every file committed under `assets/` must be listed here with its **source / tool**, **license**, and **notes**. Raw staging files stay inside `asset_src/` (gitignored) until verified and exported.

## Allowed Asset Classes

- **Original / Procedural** (custom Blender scripts, custom Python/FFmpeg DSP)
- **CC0 / Public Domain** (e.g., ambientCG, Poly Haven, Quaternius, Freesound CC0)
- **Permissive Open-Weights AI Outputs** (verify each model card's license before adding — e.g., MIT / Apache 2.0)
- **Licensed Paid API Outputs** (verify commercial + public redistribution terms before adding)
- **CC-BY** (must include exact attribution string below)

> **Never add:** retail game files, extracted caches, raw Mixamo `.fbx` files, or unvetted non-commercial model outputs.

## Inventory

| Path | Category | Source / Tool | License | Attribution / Notes |
|---|---|---|---|---|
| `assets/audio/music/elevator/1_its_not_over_til_the_bossa_nova.mp3` | Music | Shane Ivers (silvermansound.com) | CC-BY 4.0 | *"It's Not Over 'Til The Bossa Nova"* — https://www.silvermansound.com — https://creativecommons.org/licenses/by/4.0/ (mono 64 kbps elevator mix) |
| `assets/audio/music/elevator/2_local_forecast_elevator.mp3` | Music | Kevin MacLeod (incompetech.com) | CC-BY 3.0 | *"Local Forecast - Elevator"* — https://creativecommons.org/licenses/by/3.0/ (mono 64 kbps elevator mix) |
| `assets/audio/music/elevator/3_lobby_time.mp3` | Music | Kevin MacLeod (incompetech.com) | CC-BY 3.0 | *"Lobby Time"* — https://creativecommons.org/licenses/by/3.0/ (mono 64 kbps elevator mix) |
| `assets/audio/music/elevator/4_bossa_antigua.mp3` | Music | Kevin MacLeod (incompetech.com) | CC-BY 3.0 | *"Bossa Antigua"* — https://creativecommons.org/licenses/by/3.0/ (mono 64 kbps elevator mix) |
| `assets/audio/music/elevator/5_opening_move.mp3` | Music | Shane Ivers (silvermansound.com) | CC-BY 4.0 | *"Opening Move"* — https://www.silvermansound.com — https://creativecommons.org/licenses/by/4.0/ (mono 64 kbps elevator mix) |
| `assets/audio/music/elevator/CREDITS.txt` | License | Project credit file | — | Keeps full attribution for the 5 elevator tracks |
| `assets/textures/pbr/*.jpg` *(16 files)* | PBR Textures | ambientCG (`Asphalt012`, `Concrete034`, `Fabric030`, `Metal032`, `PavingStones138`, `Plaster003`, `Tiles074`, `Wood066`) | CC0 1.0 | 8 CC0 1K albedo + normal map pairs (FFmpeg-optimized JPGs, 3.43 MB total) shared by `tc_transit` and modular props |
| `assets/maps/tc_transit/transit_shell.glb` | Map Geometry | Original Blender 5.2 script (`tools/build_transit_map.py`) + CC0 PBR textures | Original + CC0 | Central Transit 3-level Conquest architectural shell (Street Plaza `y=8.4m` → Ticket Hall Mezzanine & 4-lane stainless-balustrade escalators `y=4.2m` → Curved semicircular vaulted subway tunnel with arch ribs, 3D steel rails/ties & hanging station signs `y=0.0m`) |
| `assets/maps/tc_transit/level.json` | Map Manifest | Original (`tools/build_transit_map.py`) | Original | 3-flag Conquest layout, spawns, 142 modular placements, and 31 interior/street point lights |
| `assets/models/transit/*.glb` *(17 files)* | Modular Props | Original Blender 5.2 script (`tools/build_transit_props.py`) + CC0 PBR textures | Original + CC0 | `concourse_pillar`, `ticket_booth`, `turnstile_gate`, `station_bench`, `locker_bank`, `concrete_barrier`, `sandbag_wall`, `supply_crate`, `plaza_planter`, `light_fixture`, `kiosk_booth`, `subway_car`, `escalator_rail`, `oil_drum`, `trash_bin`, `apartment_facade`, `street_lamp` |
| `assets/models/transit/hero_cafe_set.glb` | Hero Prop | Gemini 3.1 Flash Image → local Microsoft TRELLIS.2-4B (`tools/run_trellis2_props.py`) → Blender normalize (`tools/normalize_hero_props.py`) | Original + MIT (TRELLIS.2) | Parisian outdoor café bistro table & chairs (7.8K polys, 1K PBR, 556 KB) |
| `assets/models/transit/hero_ticket_machine.glb` | Hero Prop | Gemini 3.1 Flash Image → local Microsoft TRELLIS.2-4B (`tools/run_trellis2_props.py`) → Blender normalize (`tools/normalize_hero_props.py`) | Original + MIT (TRELLIS.2) | European subway automatic ticket vending kiosk (7.5K polys, 1K PBR, 459 KB) |
| `assets/models/transit/hero_rubble_cover.glb` | Hero Prop | Gemini 3.1 Flash Image → local Microsoft TRELLIS.2-4B (`tools/run_trellis2_props.py`) → Blender normalize (`tools/normalize_hero_props.py`) | Original + MIT (TRELLIS.2) | War-torn urban concrete & rebar rubble cover barricade (7.8K polys, 1K PBR, 811 KB) |
| `assets/models/weapons/fp_*.glb` *(5 files)* | 1P & 3P Hero Weapons | Gemini 3.1 Flash Image → local Microsoft TRELLIS.2-4B (`tools/run_trellis2_weapons.py`) → Blender 2K sharpen (`tools/normalize_hero_weapons.py`) | Original + MIT (TRELLIS.2) | `fp_assault` (TC-416 carbine w/ holo optic, 11.3K polys), `fp_support` (TC-249 LMG w/ box mag, 11.3K polys), `fp_antitank` (TC-84 launcher, 12.0K polys), `fp_sniper` (TC-338 sniper w/ scope, 11.6K polys), `fp_medic` (TC-9 suppressed carbine, 11.4K polys); 2K sharpened PBR (~1.1 MB each) |
| `assets/models/weapons/spy_knife.glb` | Melee Weapon | Original Blender 5.2 script (`tools/build_weapons.py`) + CC0 PBR textures | Original + CC0 | Turncoat Spy combat knife |
| `assets/models/characters/t1_{assault,engineer,support,recon}.glb` *(4 files + `soldier_t1.glb`)* | 3D Characters (T1 Coalition) | Gemini 3.1 Flash Image (`tools/gen_roster_concepts.py`) → local Microsoft TRELLIS.2-4B (`tools/run_trellis2_roster.py`) → Blender 2K sharpen (`tools/normalize_and_render_roster.py`) | Original + MIT (TRELLIS.2) | Full 4-class Coalition roster (Assault, Engineer, Support, Recon; ~24K tris, 2K sharpened PBR, 1.5–1.7 MB each) |
| `assets/models/characters/t2_{assault,engineer,support,recon}.glb` *(4 files + `soldier_t2.glb`)* | 3D Characters (T2 OPFOR) | Gemini 3.1 Flash Image (`tools/gen_roster_concepts.py`) → local Microsoft TRELLIS.2-4B (`tools/run_trellis2_roster.py`) → Blender 2K sharpen (`tools/normalize_and_render_roster.py`) | Original + MIT (TRELLIS.2) | Full 4-class OPFOR roster (Assault, Engineer w/ gas mask, Support w/ visor helmet, Recon w/ sniper hood; ~24K tris, 2K sharpened PBR, 1.3–1.6 MB each) |
| `assets/audio/sfx/*.wav` *(gitignored — local/release only)* | Combat & UI SFX | ElevenLabs Sound Effects (`eleven_text_to_sound_v2`, paid Creator license; `tools/gen_sfx_wave*.py`) | Commercial / Packaged Release Only | **Not committed to public git** per [ElevenLabs Sound Effects Terms](https://elevenlabs.io/sound-effects-terms) (prohibits distributing loose standalone audio files in a public repository). Kept locally for development and packaged only inside compiled game releases, or replaceable with CC0/open SFX. |
| `assets/audio/vo/*.wav` *(32 files)* | Tactical Radio VO | Local Qwen3-TTS 1.7B-CustomVoice (`tools/gen_vo_qwen3.py`) + `tools/audio_post.py --radio` | Apache 2.0 | 32 original 24 kHz mono tactical radio callouts: Wave 1 (16 clips: flags A/B/C, contact, grenades, reload, medic/ammo, Spy warning/takedown, round start/victory/defeat) + Wave 2 (16 clips: sniper spotted, taking fire, man down, flanking, suppressing, C4 planted, medkit/ammo drops, enemy down, push/hold orders, low tickets, Spy disguised, RPG incoming, sector clear) |
| `assets/audio/music/turncoat_main_theme.wav` | Menu Music | Local ACE-Step 1.5 Turbo (`tools/gen_music_acestep.py`) + `tools/audio_post.py --loop-xfade` | MIT | 45-second seamless-looping original dark tactical synth/industrial main menu & loading theme |

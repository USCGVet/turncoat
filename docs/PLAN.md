# Turncoat — Project Intent & Plan

## 1. Intent & Goals

**Turncoat** is an original, standalone, open-source large-scale combined-arms tactical FPS engine—featuring infantry squads, land/sea/air vehicles, destructible environments, AI bots, and a signature **Spy** kit (disguise as the enemy team and silent takedowns).

**North Star: High quality, low cost** (target **≤ \$200 total**, ideally **~\$42–\$82**), aiming for **crisp early-2010s tactical-shooter fidelity (~2011-era)** — *not* bleeding-edge next-gen photogrammetry — so GPU VRAM and frame time stay wide open for **in-game local LLM players**.

### Performance & Quality Target (2011-Era Budgets)
Keeping asset specs right-sized makes assets look sharp, cohesive, and *actually easier* to produce cheaply while leaving GPU headroom for local LLM inference:
- **Textures:** `512 px` small props/UI, `1024 px` standard props/weapons/soldiers, `2048 px` max for hero vehicles/trim sheets (BC1/BC3/BC7/DXT-friendly, shared atlases — skip 4K/8K runtime textures).
- **Meshes & LODs:** Low-to-mid poly budgets (clean silhouettes + baked normal maps do the heavy lifting, not raw triangle count), simple collision hulls, 2–3 LODs where helpful.
- **Audio:** Punchy, clean `24–48 kHz` mono PCM16 for 3D spatial SFX (trimmed tight for fast mixing & small repo size); stereo only for music/ambience/UI.
- **VRAM Headroom:** Keep total active runtime asset footprint lean so the renderer and local LLM player server coexist comfortably on one GPU.

Core goals for a clean, legitimate public repository:
- **High visual & audio quality** — assets should feel crisp, cohesive, grounded, and tactile rather than "cheap AI slop."
- **Low total cost** — run everything possible locally on the RTX 4090 at **\$0**, use true **CC0** assets where pro quality already exists, and spend paid API credits *only* where human ears/eyes immediately notice the difference.
- **Clean-slate Git history** — brand-new repo (`https://github.com/USCGVet/turncoat`), zero history carried over from earlier prototypes.
- **No third-party game files or bypass code** — zero retail archives, extracted caches, screenshots of copyrighted artwork, decryption code, keys, or instructions pointing to them.
- **Open, game-agnostic asset formats** — `.glb` (glTF 2.0 + PBR), `.wav` (PCM16), `.png`, open fonts, and JSON manifests under `assets/`.
- **Neutral branding** — original project name, UI text, weapon/vehicle/map naming, and visual identity.
- **Strict asset provenance** — every file committed under `assets/` is logged in [ASSET_MANIFEST.md](ASSET_MANIFEST.md) with its exact source/tool and license.

### How We Achieve High Quality at Low Cost

1. **Iterate free locally, pay only for final polish:** Use local RTX 4090 tools (`Stable Audio 3`, `Qwen3-TTS`, `ACE-Step 1.5`, `TRELLIS.2`, `Kimodo`) and FFmpeg/Blender scripts to dial in naming, timing, proportions, and prompts at **\$0** before turning on any paid subscription.
2. **Focus paid dollars strictly on "hero" assets:**
   - **Audio:** Spend **ElevenLabs SFX v3** credits only on hard, dry combat transients (gunshots, reloads, impacts, explosions, footsteps, engine loops) at **40 credits/sec**—never on UI beeps, voices, or music.
   - **3D:** Spend **Tripo Pro** credits only on hero 1P weapons, core vehicles, and rigged soldier bases—never on crates, barrels, walls, or terrain surfaces.
3. **Layer & post-process instead of trusting raw outputs:**
   - **SFX:** Trim silence, layer sub-bass/transient/tail elements, apply FFmpeg loudness/EQ/radio filtering, and build seamless loops with `tools/audio_post.py`.
   - **3D:** Inspect every mesh visually in **Blender 5.2.2 LTS** (fixing scale, pivots, normals, topology, UV seams, LODs, and collision hulls) rather than dumping raw AI exports straight into the engine.
   - **Textures/Materials:** Prefer real CC0 PBR sets (**ambientCG** / **Poly Haven**) for realistic concrete, asphalt, rust, mud, wood, and HDRIs—they beat AI textures on tiling and surface fidelity at **\$0**.
4. **Build cohesive modular kits, not one-off piles:** Reuse clean modular wall/floor/pillar/cover pieces and shared trim sheets across maps so a small, well-crafted kit reads like a cohesive AAA level and cuts asset count dramatically.
5. **Automate QA & batch generation:** Drive generation from JSON manifests, run **Whisper** / loudness checks on voice lines and SFX, render Blender turntable contact sheets for 3D review, and keep every paid month short and scripted (subscribe → batch generate → verify → cancel).
6. **Human taste stays in the loop:** Automated tools build the batches; quick listen/visual reviews catch anything flat, plastic, or mismatched so only keepers enter `assets/`.

## 2. Current Status (2026-12-27)

- **Done**
  - Clean repository scaffold created at `C:\GithubProjs\turncoat` and pushed to `origin/main`.
  - Gitignored local staging area (`asset_src/`) and retail-extension guardrails in `.gitignore`.
  - **\$0 local RTX 4090 asset pipeline verified** (full paths and commands in [../tools/LOCAL_PIPELINE.md](../tools/LOCAL_PIPELINE.md)):
    - **3D Generation:** `TRELLIS.2` (`MIT`) built in WSL2 `Ubuntu-22.04` (`CUDA 12.4`, all extensions OK).
    - **3D Editing / Export:** Blender `5.2.2 LTS` headless glTF 2.0 export OK; `blender-mcp` addon updated to protocol 23.
    - **SFX / Foley:** `Stable Audio 3 small-sfx` verified (`< 0.5 s` per 2.5 s WAV).
    - **Voice / Radio:** `Qwen3-TTS 1.7B-CustomVoice` (`Apache 2.0`) verified in isolated venv `C:\TurncoatTools\qwen3-tts` (9 speakers + style instructions).
    - **Music:** `ACE-Step 1.5` (`MIT`) verified with cached checkpoints.
    - **Motion:** `NVIDIA Kimodo-SOMA-RP-v1.2` (`Apache 2.0` repo / NVIDIA Open Model, 700 hr mocap) verified with cached weights.
    - **Audio DSP:** [../tools/audio_post.py](../tools/audio_post.py) verified (trim, mono/rate convert, radio bandpass/compression, loudness norm, seamless loop crossfade).
- **Waiting**
  - Finish active coding on the earlier prototype before doing the clean source-code port into `src/`.

## 3. Target Content Scope (Reference Scale)

Rather than rebuilding everything at once, start with a tight **vertical slice** and scale out in waves:

| Area | Vertical Slice Target | Full-Parity Ballpark |
|---|---|---|
| **Maps** | 1 modular playable map (CQB or combined-arms) | ~8+ varied maps (urban, indoor, coastal, industrial) |
| **Vehicles & Emplacements** | 2–4 core vehicles (+ wrecks) | ~27 vehicles/emplacements + wrecks + ordnance |
| **Weapons & Gadgets** | 4–6 primary guns, 1–2 sidearms, core gadgets + **Spy** kit | ~60 primaries, ~7–18 sidearms, ~29 gadgets, optics/attachments, camos |
| **Soldiers** | 2 factions (base + **Spy** disguise swap) | Modular heads/helmets/torsos/legs/FP arms + ~18 camo patterns |
| **Props / Architecture** | 1 modular kit + ~30–50 cover/destructible props | Hundreds to thousands of unique map props/destructibles |
| **Animations** | Core locomotion, aim/fire/reload, crouch/prone, knife takedown | ~85–100+ animation sets |
| **Audio** | ~50–100 core SFX + ~15 radio lines + 1–2 music tracks | ~570+ unique SFX bases, ~750+ wave sets, full VO & music |
| **UI** | Core HUD, deploy screen, minimap, Spy indicators, open font | Full icon/badge/award/minimap sets + localized strings |

## 4. Tooling, License Rules & Budget (≤ \$200 Max)

### Green-Lit \$0 Local & CC0 Stack
- **Local AI:** `TRELLIS.2` (`MIT`), `Stable Audio 3 small-sfx` (Stability Community, free < \$1M/yr rev), `Qwen3-TTS` (`Apache 2.0`), `ACE-Step 1.5` (`MIT`), `Kimodo-SOMA-RP-v1.2` (NVIDIA Open Model), `Nano Banana` (2D icons/UI/references).
- **CC0 Asset Libraries:** `ambientCG` (PBR textures), `Poly Haven` (HDRIs + realistic industrial props), `Quaternius` (starter low-poly packs), `Freesound` (**strictly CC0 filter only**).
- **Existing CC-BY Music:** Keep credits properly recorded in `ASSET_MANIFEST.md` if carried over.

### Do Not Use in This Public Repo
- `Breeze-TTS-2` (non-commercial license)
- `VibeVoice-1.5B` (research-only disclaimer + embedded watermarks/disclaimers)
- `chatterbox` (officially retired)
- Raw research checkpoints of `MMAudio`, `TangoFlux`, or `AudioX` (non-commercial)
- Raw `Mixamo` `.fbx` files committed to Git (Adobe forbids raw standalone redistribution)
- `Sonniss GDC` raw `.wav` files relicensed under MIT/GPL or mirrored as a standalone pack (and never train AI on them)
- Any retail game assets, caches, screenshots, or trademarked names/logos

### Optional Paid Sprint (Only After Evaluating \$0 Local Quality)
Target spend: **~\$42–\$82** (well under the \$200 ceiling). Subscribe **monthly**, batch-generate from pre-written scripts, curate, and cancel:

| Service | Cost | Purpose |
|---|---|---|
| **ElevenLabs Creator** | **\$22/mo** (1 mo) | `eleven_text_to_sound_v3` for crisp, dry combat SFX (manual duration = **40 credits/sec** → ~1,500–3,000 short 1–2 s clips on 121k credits). Don't waste credits on voices, music, or simple UI beeps. |
| **Tripo Pro** | **\$20/mo** (1–2 mo) | Hero 3D models (1P weapons, core vehicles, rigged soldier bases) where local `TRELLIS.2` needs extra polish (~3,000 credits/mo ≈ 200+ models). Don't waste credits on crates/barrels/walls. |
| **Google AI Ultra** *(already subscribed)* | **\$0 extra** | Already active — includes higher Cloud/Gemini API credits for `Lyria 4` (flagship music), `Gemini TTS` (shouted hero lines), `Nano Banana 3` (icons/UI/3D references), and `Veo` / `Google Flow`. |

## 5. Phased Plan

### Phase 0 — Repo & Machine Prep *(Complete)*
- Fresh repo on GitHub (`USCGVet/turncoat`), clean `.gitignore`, `ASSET_MANIFEST.md`, verified local RTX 4090 pipeline.

### Phase 1 — \$0 Vertical-Slice Asset Test *(Can start anytime while prototype finishes)*
- Review smoke-test audio (`asset_src/raw_audio/smoke_*.wav`).
- Run first `TRELLIS.2` image-to-3D `.glb` test → import/inspect/clean in Blender 5.2.2 LTS.
- Pull a small CC0 starter pack from `ambientCG` + `Poly Haven` into `asset_src/downloads/`.
- Test one `ACE-Step 1.5` menu/loading track and one `Kimodo-SOMA-RP-v1.2` animation clip.

### Phase 2 — Clean Engine Code Cut *(After prototype coding wraps)*
- Audit and port reusable C++ engine subsystems into `src/` (renderer, sim, AI, netcode, audio mixer, UI framework).
- **Explicitly exclude:** proprietary archive readers, decryption routines/keys, extracted caches, screenshots, compiled binaries/INIs/DLLs, and legacy/trademarked docs or hardcoded asset catalogs.
- Replace asset loaders with clean open-format loaders (`.glb`, `.wav`, `.png`, JSON manifests).
- Pick and add the final `LICENSE` file before the first public release.

### Phase 3 — Focused Paid Asset Sprint *(1–2 months, ≤ \$82 typical / \$200 cap)*
- Lock exact asset prompt lists first (JSON manifests).
- Batch-generate dry combat SFX with **ElevenLabs SFX v3**, post-process via `tools/audio_post.py`, and log everything in `ASSET_MANIFEST.md`.
- Batch-generate hero 3D weapons/vehicles/characters with **Tripo Pro**, clean/rig/LOD/export in Blender.
- Keep `Qwen3-TTS`, `ACE-Step 1.5`, `TRELLIS.2`, `Kimodo`, and CC0 packs covering everything local/free does well.

### Phase 4 — Expansion & Playable Releases
- Expand from vertical slice → additional maps, destructible modular kits, vehicles, gadgets, and polish.
- Run automated license/gitignore audits before each public push (no stray proprietary files or secrets).
- Build and ship standalone Turncoat releases that run out of the box using only `assets/`.

## 6. Open Decisions
- Final software license for `src/` (e.g., GPLv3 vs. MIT/Apache 2.0) and separate asset license (e.g., CC0 / CC-BY).
- Exact vertical-slice theme & flagship map setting.
- Whether `Stable Audio 3 small-sfx` + DSP is good enough for weapons/explosions, or whether to trigger the 1-month ElevenLabs Creator sprint.
- Whether to install `stable-audio-3-medium` locally (requires Flash Attention 2 wheel on Windows) for richer local SFX.

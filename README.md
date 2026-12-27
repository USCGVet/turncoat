# Turncoat

An original, standalone large-scale combined-arms tactical FPS engine—featuring squads, vehicles, destructible environments, and a disguise-and-takedown **Spy** kit.

## Project Goals

- **100% original repository & history** — clean-slate Git history with no third-party retail game files, decryption code, keys, or extracted caches.
- **Open, game-agnostic asset pipeline** — standard formats (`.glb`, `.wav`, `.png`/PBR, open JSON manifests) under `assets/`.
- **Tracked asset provenance** — every asset committed under `assets/` is logged in [docs/ASSET_MANIFEST.md](docs/ASSET_MANIFEST.md) with its exact origin, tool/generator, and license.

## Directory Layout

- `src/` — C++ engine source (`ai`, `app`, `assets`, `audio`, `config`, `core`, `input`, `net`, `render`, `server`, `sim`, `ui`).
- `assets/` — Curated, redistributable runtime assets (`audio`, `models`, `textures`, `animations`, `maps`, `ui`).
- `asset_src/` — Local-only staging workspace (**gitignored**) for raw Blender files, AI generations, downloads, and preview renders.
- `tools/` — Asset generation, audio DSP, Blender export, and manifest validation scripts.
- `tests/` — Engine and asset tests.
- `docs/` — Project documentation, [PLAN.md](docs/PLAN.md), and [ASSET_MANIFEST.md](docs/ASSET_MANIFEST.md).

## License

- **Engine source code (`src/`, `tools/`, `tests/`):** Licensed under the [MIT License](LICENSE).
- **Curated assets (`assets/`):** Each asset family carries its own permissive license (CC0, MIT, Apache 2.0, or CC-BY with attribution) documented in [docs/ASSET_MANIFEST.md](docs/ASSET_MANIFEST.md). Commercial API-generated sound effects (`assets/audio/sfx/*.wav`) are excluded from this public repository to comply with provider terms.

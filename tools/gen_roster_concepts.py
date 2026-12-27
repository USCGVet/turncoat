#!/usr/bin/env python3
"""Generate the 7 remaining high-contrast V3 sharp-camo tactical soldier class concepts
(4 Coalition + 4 OPFOR total; t1_assault is already generated as hero_soldier_v3_sharpcamo.png).
"""
from __future__ import annotations

import base64
import json
import shutil
import urllib.request
from pathlib import Path

ROOT = Path(r"C:\GithubProjs\turncoat")
OUT_DIR = ROOT / "asset_src" / "concepts" / "roster"
OUT_DIR.mkdir(parents=True, exist_ok=True)

# Reuse our verified V3 Coalition Assault concept
v3_assault = ROOT / "asset_src" / "concepts" / "hero_soldier_v3_sharpcamo.png"
if v3_assault.exists() and not (OUT_DIR / "t1_assault.png").exists():
    shutil.copy2(v3_assault, OUT_DIR / "t1_assault.png")

BASE_RULES = (
    "Single full-body front-view 3D game character render ONLY (NO side views, NO insets, NO extra heads, NO text, NO weapon), "
    "standing straight head-to-toe in a symmetrical relaxed A-pose with empty gloved hands angled slightly down away from hips, "
    "centered with generous margin on a pure solid white #FFFFFF background with no floor shadow. "
    "Photorealistic 2011 AAA military shooter texture crispness, sharp dark crevice outlines around every strap and pouch, visible silver metallic rivets on hard-shell kneepads, neutral even studio lighting. "
)

T1_CAMO = (
    "BOLD, RAZOR-SHARP, HIGH-CONTRAST digital camouflage on shirt and cargo pants with DEEP DARK CHOCOLATE-BROWN and JET-BLACK crisp blotches "
    "strongly contrasting against BRIGHT LIGHT-SAND/CREAM cloth (NOT washed-out grey). Contrasting matte DARK SLATE-GREY and MATTE BLACK armor, belt, riveted kneepads, knuckle gloves, and matte black lace-up combat boots. "
)

T2_CAMO = (
    "BOLD, RAZOR-SHARP, HIGH-CONTRAST Eastern-bloc urban digital camouflage on combat jacket and cargo pants with DEEP JET-BLACK and DARK FOREST-CHARCOAL crisp blotches "
    "strongly contrasting against BRIGHT PALE-OLIVE / SAGE-GREY cloth (NOT muddy or washed-out). Contrasting matte JET-BLACK and DARK CHARCOAL armor, heavy black utility belt, riveted black hard-shell kneepads, black gloves, and matte black combat boots. "
)

SPECS: list[tuple[str, str]] = [
    ("t1_engineer", BASE_RULES + T1_CAMO + (
        "Coalition ENGINEER class silhouette: dark charcoal baseball tactical cap worn backwards with clear/smoked ballistic goggles resting on forehead and black tactical comms headset with boom mic; "
        "dark slate-grey tactical chest rig loaded with heavy utility pouches, silver carabiner, folded tool kit, radio with antenna, and black shoulder sling straps."
    )),
    ("t1_support", BASE_RULES + T1_CAMO + (
        "Coalition SUPPORT heavy gunner silhouette: bulky matte dark-slate ballistic helmet with thick smoked wrap-around blast goggles, comms headset, and heavy armored neck/shoulder collar; "
        "heavy dark charcoal-black ballistic plate carrier with oversized rectangular LMG box-magazine pouches, visible brass linked machine-gun ammo belt draped across chest, heavy armored shoulder pads, and oversized riveted kneepads."
    )),
    ("t1_recon", BASE_RULES + T1_CAMO + (
        "Coalition RECON sniper silhouette: dark charcoal-olive tactical boonie hat (or knit tactical beanie) with dark polarized ballistic sunglasses, patterned dark-and-tan shemagh scarf wrapped around neck, and ear-piece comms; "
        "streamlined low-profile dark slate chest harness with slim sniper mag pouches, compact rangefinder pouch, rolled sleeves, and dark riveted kneepads."
    )),
    ("t2_assault", BASE_RULES + T2_CAMO + (
        "OPFOR ASSAULT class silhouette: matte black modern combat helmet with dark smoked tactical goggles over eyes, black half-face tactical balaclava covering nose and mouth, comms headset; "
        "dark charcoal-black MOLLE plate carrier vest with 4 crisp dark-outlined rifle magazine pouches, silver carabiner, black radio with whip antenna, drop-leg holster, and dark dump pouch."
    )),
    ("t2_engineer", BASE_RULES + T2_CAMO + (
        "OPFOR ENGINEER class silhouette: iconic matte black tactical FULL-FACE GAS MASK / RESPIRATOR with twin dark round filter canisters and dark eye lenses, worn with a matte black combat helmet and comms mic; "
        "dark charcoal-black tactical chest rig with heavy demolition/tool pouches, metallic clasps, black utility belt, and dark riveted kneepads."
    )),
    ("t2_support", BASE_RULES + T2_CAMO + (
        "OPFOR SUPPORT heavy gunner silhouette: iconic heavy Russian Altyn-style matte black armored helmet with thick raised ballistic visor shield and dark goggles underneath; "
        "bulky heavy matte-black armored plate carrier with thick armored shoulder pauldrons, large LMG ammo drum/box pouches, visible brass bullet belt across torso, and heavy riveted kneepads."
    )),
    ("t2_recon", BASE_RULES + T2_CAMO + (
        "OPFOR RECON sniper silhouette: dark charcoal-and-camo tactical sniper hood pulled up over head with black balaclava mask and dark tactical goggles, lightweight camo-mesh shoulder drape over chest; "
        "sleek matte-black sniper chest rig with slim rifle magazine pouches, compact radio, black tactical belt, and dark riveted kneepads."
    )),
]


def load_key() -> str:
    for line in (ROOT / ".env").read_text(encoding="utf-8").splitlines():
        if line.startswith("GEMINI_API_KEY="):
            return line.split("=", 1)[1].strip()
    raise RuntimeError("GEMINI_API_KEY missing in .env")


def main() -> None:
    key = load_key()
    for name, prompt in SPECS:
        out_p = OUT_DIR / f"{name}.png"
        if out_p.exists():
            print(f"SKIP {name}.png (exists)", flush=True)
            continue
        print(f"Generating {name}.png...", flush=True)
        for model in ("gemini-3.1-flash-image", "gemini-2.5-flash-image"):
            url = f"https://generativelanguage.googleapis.com/v1beta/models/{model}:generateContent?key={key}"
            body = json.dumps({
                "contents": [{"parts": [{"text": prompt}]}],
                "generationConfig": {"responseModalities": ["IMAGE"]},
            }).encode("utf-8")
            req = urllib.request.Request(url, data=body, headers={"Content-Type": "application/json"})
            try:
                data = json.loads(urllib.request.urlopen(req, timeout=90).read())
                for part in data["candidates"][0]["content"]["parts"]:
                    if "inlineData" in part:
                        out_p.write_bytes(base64.b64decode(part["inlineData"]["data"]))
                        print(f"  OK {name}.png via {model} ({out_p.stat().st_size // 1024} KB)", flush=True)
                        break
                else:
                    continue
                break
            except Exception as e:
                print(f"  WARN {name} {model}: {e}", flush=True)
    print("ROSTER_CONCEPTS_DONE", flush=True)


if __name__ == "__main__":
    main()

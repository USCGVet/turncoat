#!/usr/bin/env python3
"""Generate Turncoat Wave 2 combat SFX pack (+36 clips) via ElevenLabs Sound Effects API
and post-process to 48kHz mono 16-bit PCM WAV via tools/audio_post.py.
"""
from __future__ import annotations

import json
import os
import subprocess
import sys
import urllib.error
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
ENV_FILE = ROOT / ".env"
RAW_DIR = ROOT / "asset_src" / "raw_audio" / "elevenlabs_sfx"
OUT_DIR = ROOT / "assets" / "audio" / "sfx"
AUDIO_POST = ROOT / "tools" / "audio_post.py"

WAVE2_SPECS: list[dict] = [
    # Extra firearm variations for natural non-repetitive auto fire
    {"name": "rifle_2", "dur": 1.3, "prompt": "Sharp 5.56mm tactical rifle single shot inside concrete urban corridor, tight punchy crack and metallic bolt cycle, dry shooter SFX"},
    {"name": "rifle_3", "dur": 1.3, "prompt": "Crisp 5.56mm assault carbine single gunshot crack, punchy mid-low transient and bolt snap, dry military foley"},
    {"name": "mg_2", "dur": 1.4, "prompt": "Heavy 7.62mm squad machine gun single round blast, deep authoritative punch and metallic receiver clank, dry tactical audio"},
    {"name": "wep_distant_oneshot", "dur": 1.6, "prompt": "Distant echoing assault rifle gunshot across urban city streets and subway tunnels, muffled sharp crack with concrete reverb tail"},
    {"name": "wep_distant_lmg", "dur": 1.8, "prompt": "Distant echoing heavy machine gun burst far down an underground concrete subway tunnel, muffled booming military fire"},
    {"name": "m320_fire", "dur": 1.3, "prompt": "40mm underslung tactical grenade launcher firing hollow metallic thump pop, crisp military weapon SFX"},
    {"name": "pistol_m9_1", "dur": 1.0, "prompt": "9mm military sidearm single gunshot crack, snappy slide cycle and tight transient, dry close recording"},
    {"name": "shotgun_1", "dur": 1.5, "prompt": "12-gauge combat shotgun single booming blast followed by crisp pump-action rack clack, dry military SFX"},
    # Bullet whizzes, cracks & surface impacts
    {"name": "bullet_whiz_0", "dur": 0.6, "prompt": "Supersonic rifle bullet snapping and whizzing closely past ear, sharp high-velocity air crack, dry combat SFX"},
    {"name": "bullet_whiz_1", "dur": 0.6, "prompt": "Fast incoming rifle round zipping and cracking sharply past head in urban combat, dry tactical audio"},
    {"name": "impact_concrete_0", "dur": 0.7, "prompt": "High-velocity rifle bullet striking solid concrete subway pillar with sharp crack and small stone chip spray, dry foley"},
    {"name": "impact_concrete_1", "dur": 0.7, "prompt": "Bullet ricochet and sharp concrete impact chip hitting urban stone wall, crisp military foley"},
    {"name": "impact_metal_0", "dur": 0.7, "prompt": "Rifle bullet impacting thick steel subway train car body with sharp metallic clang and ping, dry foley"},
    {"name": "impact_metal_1", "dur": 0.7, "prompt": "Bullet ricochet striking steel subway railing with crisp metallic whine and spark clink, dry foley"},
    {"name": "impact_glass_0", "dur": 0.9, "prompt": "Rifle bullet shattering tempered subway ticket booth glass pane with sharp crash and tinkling shards, dry foley"},
    {"name": "player_hit_1", "dur": 0.6, "prompt": "Heavy bullet thud impacting tactical kevlar plate carrier vest with muffled grunt impact, dry close foley"},
    # Explosions & destruction debris
    {"name": "explosion_1", "dur": 2.4, "prompt": "Close 40mm grenade explosion inside concrete metro concourse, violent concussive boom with echoing tile and concrete debris"},
    {"name": "explosion_distant", "dur": 2.8, "prompt": "Distant heavy explosion rumbling deep through underground concrete subway tunnels, low bass thump and muffled echo"},
    {"name": "explosion_debris", "dur": 2.0, "prompt": "Shower of broken concrete chunks, plaster dust, and glass falling onto subway tile floor after an explosion, dry foley"},
    # Reloads, weapon handling & casings
    {"name": "reload_1", "dur": 1.8, "prompt": "Fast tactical carbine magazine swap, mag pull, crisp lock-in click and charging handle rack, dry close weapon foley"},
    {"name": "reload_at", "dur": 2.0, "prompt": "Anti-tank rocket launcher heavy tube reload, breech latch clank, rocket warhead sliding into tube and locking shut, dry military foley"},
    {"name": "equip_m4a1", "dur": 0.8, "prompt": "Tactical assault rifle raised quickly into shoulder ready position, crisp polymer and metal sling rustle click, dry foley"},
    {"name": "casing_drop_1", "dur": 0.7, "prompt": "Spent brass 5.56mm shell casing clinking twice on hard concrete floor, crisp dry foley"},
    {"name": "casing_drop_2", "dur": 0.7, "prompt": "Spent brass shell casing bouncing on tiled subway floor with delicate metallic ring, dry foley"},
    # Spy knife & gadgets
    {"name": "knife_kill", "dur": 0.9, "prompt": "Swift lethal tactical combat knife stealth takedown impact with muffled cloth thud and sharp blade pull, dry cinematic foley"},
    {"name": "defib_charge", "dur": 1.0, "prompt": "Tactical field defibrillator high-pitched electronic capacitor charging whine rising smoothly, dry gadget SFX"},
    {"name": "defib_zap", "dur": 0.8, "prompt": "Tactical defibrillator sharp electric arc discharge snap and shock thump, dry gadget SFX"},
    {"name": "bag_throw", "dur": 0.7, "prompt": "Heavy nylon tactical medkit pouch tossed through air with crisp fabric whoosh, dry foley"},
    {"name": "bag_drop", "dur": 0.7, "prompt": "Heavy nylon tactical ammo bag landing with a solid thump and metallic clip rattle on concrete floor, dry foley"},
    {"name": "ammo_pickup", "dur": 0.6, "prompt": "Tactical rifle magazine pouch velcro pull and crisp metallic ammo click resupply confirmation sound, dry UI/foley"},
    {"name": "c4_beep", "dur": 0.5, "prompt": "Short sharp high-pitched electronic C4 explosive armed warning beep, dry tactical gadget SFX"},
    # Footstep variations (concrete, sprint, metal)
    {"name": "step_concrete_1", "dur": 0.5, "prompt": "Single military combat boot footstep walking on gritty concrete pavement, dry close foley"},
    {"name": "step_concrete_2", "dur": 0.5, "prompt": "Single tactical boot heel-to-toe footstep on hard stone subway floor, dry close foley"},
    {"name": "step_concrete_sprint_1", "dur": 0.5, "prompt": "Single heavy sprinting combat boot impact on concrete tile with subtle tactical gear clink, dry foley"},
    {"name": "step_metal_1", "dur": 0.5, "prompt": "Single heavy combat boot footstep on steel subway escalator step with short metallic clank, dry foley"},
    {"name": "step_metal_2", "dur": 0.5, "prompt": "Single tactical boot step on hollow metal subway grating platform, dry close foley"},
]


def load_api_key() -> str:
    if os.environ.get("ELEVENLABS_API_KEY"):
        return os.environ["ELEVENLABS_API_KEY"].strip()
    for line in ENV_FILE.read_text(encoding="utf-8").splitlines():
        if line.strip().startswith("ELEVENLABS_API_KEY="):
            return line.split("=", 1)[1].strip().strip('"').strip("'")
    sys.exit("ERROR: ELEVENLABS_API_KEY not found")


def generate_sfx(api_key: str, prompt: str, dur: float) -> bytes:
    url = "https://api.elevenlabs.io/v1/sound-generation?output_format=mp3_44100_128"
    data = json.dumps({
        "text": prompt,
        "duration_seconds": dur,
        "prompt_influence": 0.45,
        "model_id": "eleven_text_to_sound_v2",
    }).encode("utf-8")
    req = urllib.request.Request(
        url, data=data,
        headers={"xi-api-key": api_key, "Content-Type": "application/json", "Accept": "audio/mpeg"},
        method="POST",
    )
    with urllib.request.urlopen(req, timeout=60) as resp:
        return resp.read()


def main() -> None:
    RAW_DIR.mkdir(parents=True, exist_ok=True)
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    todo = [s for s in WAVE2_SPECS if not (OUT_DIR / f"{s['name']}.wav").exists()]
    est_sec = sum(s["dur"] for s in todo)
    print(f"Wave 2 SFX: {len(todo)}/{len(WAVE2_SPECS)} clips (~{est_sec:.1f}s, ~{int(est_sec*40)} credits)", flush=True)
    if not todo:
        return
    api_key = load_api_key()
    ok = 0
    for idx, spec in enumerate(todo, 1):
        name, dur = spec["name"], float(spec["dur"])
        raw_mp3 = RAW_DIR / f"{name}.mp3"
        out_wav = OUT_DIR / f"{name}.wav"
        print(f"[{idx}/{len(todo)}] {name} ({dur}s)...", flush=True)
        try:
            raw_mp3.write_bytes(generate_sfx(api_key, spec["prompt"], dur))
            res = subprocess.run(
                [sys.executable, str(AUDIO_POST), str(raw_mp3), str(out_wav),
                 "--rate", "48000", "--mono", "--trim", "--norm", "-1.5"],
                capture_output=True, text=True,
            )
            if res.returncode == 0:
                ok += 1
        except Exception as e:
            print(f"  ERR {name}: {e}", file=sys.stderr)
    print(f"WAVE2_SFX_DONE {ok}/{len(todo)}", flush=True)


if __name__ == "__main__":
    main()

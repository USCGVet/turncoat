#!/usr/bin/env python3
"""Generate Turncoat core combat SFX via ElevenLabs Sound Effects API (v3/v2)
and post-process to 48kHz mono 16-bit PCM WAV via tools/audio_post.py.

Reads ELEVENLABS_API_KEY from C:\\GithubProjs\\turncoat\\.env (never printed).
Skips files that already exist unless --force is passed.
"""
from __future__ import annotations

import argparse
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

# Core Turncoat combat SFX pack (~28 clips, ~45 seconds total => ~1,800 credits at 40 cr/sec)
# Filenames match Turncoat's AudioEngine clip keys directly (including _0/_1 variations).
SFX_SPECS: list[dict] = [
    # Assault rifle (2 variations) + suppressed
    {"name": "rifle_0", "dur": 1.4, "prompt": "Close dry tactical 5.56mm assault rifle single gunshot crack, sharp mechanical bolt snap, punchy realistic military shooter foley, no music"},
    {"name": "rifle_1", "dur": 1.4, "prompt": "Crisp 5.56mm carbine rifle single shot outdoors, tight transient muzzle blast and crisp metallic bolt cycle, dry tactical military audio"},
    {"name": "rifle_suppressed", "dur": 1.0, "prompt": "Suppressed 5.56mm tactical rifle single shot, muted thump with sharp mechanical bolt clack, dry close microphone military foley"},
    # LMG / heavy automatic
    {"name": "mg_0", "dur": 1.4, "prompt": "Heavy 7.62mm light machine gun single gunshot boom, deep punchy muzzle blast with crisp steel receiver clank, dry military shooter SFX"},
    {"name": "mg_1", "dur": 1.4, "prompt": "Punchy 7.62mm squad automatic machine gun single round fired, loud crack and metallic action snap, dry close recording"},
    # Sniper rifle + bolt
    {"name": "sniper", "dur": 1.8, "prompt": "High-powered .338 bolt-action sniper rifle single gunshot, thunderous supersonic crack with tight acoustic tail, dry realistic military audio"},
    {"name": "sniper_suppressed", "dur": 1.2, "prompt": "Suppressed heavy bolt-action sniper rifle single shot, deep muffled pneumatic thump and crisp firing pin click, dry close recording"},
    {"name": "reload_sniper", "dur": 1.5, "prompt": "Crisp metallic bolt-action sniper rifle cycle, bolt lift pull back brass eject and firm forward lock, close dry weapon foley"},
    # Pistol + Shotgun + Rocket
    {"name": "pistol_m9", "dur": 1.0, "prompt": "9mm semi-automatic military sidearm pistol single gunshot, snappy crack and quick metallic slide cycle, dry close recording"},
    {"name": "shotgun", "dur": 1.5, "prompt": "12-gauge tactical pump shotgun single blast, heavy booming low-end punch and crisp scatter crack, dry military shooter SFX"},
    {"name": "rocket", "dur": 1.8, "prompt": "Shoulder-fired anti-tank rocket launcher firing whoosh, sharp initial ignition pop followed by roaring propellant thrust tail, dry military SFX"},
    # Reloads, weapon handling, casings
    {"name": "reload", "dur": 1.8, "prompt": "Tactical assault rifle magazine reload, magazine release click, fresh mag firmly inserted and metallic bolt release slap, dry close foley"},
    {"name": "pistol_deploy", "dur": 0.9, "prompt": "Quick tactical pistol draw from polymer holster with crisp metallic slide rack, dry close military foley"},
    {"name": "casing_drop_0", "dur": 0.8, "prompt": "Single spent brass rifle shell casing bouncing and clinking on hard concrete subway tile floor, crisp dry foley"},
    # Spy / Melee knife
    {"name": "knife_deploy", "dur": 0.8, "prompt": "Sharp tactical combat knife unsheathed quickly from kydex sheath, crisp metallic ring and scrape, dry close foley"},
    {"name": "knife_swing", "dur": 0.7, "prompt": "Fast sharp tactical knife slash whoosh through air, crisp aggressive melee swipe, dry foley"},
    # Explosions & Grenades
    {"name": "explosion_0", "dur": 2.4, "prompt": "Close fragmentation grenade explosion in concrete urban subway station, sharp concussive blast wave followed by falling concrete rubble debris"},
    {"name": "explosion_heavy", "dur": 2.8, "prompt": "Heavy C4 demolition charge explosion, massive deep sub-bass shockwave blast with sharp concrete and steel debris shower"},
    {"name": "grenade_throw", "dur": 0.8, "prompt": "Tactical soldier hand grenade pin pull metallic ring click and quick cloth arm throw whoosh, dry close foley"},
    {"name": "grenade_bounce", "dur": 0.9, "prompt": "Heavy metal fragmentation grenade hitting and bouncing twice on concrete floor with dull metallic clank, dry foley"},
    # Combat feedback & gadgets
    {"name": "hitmarker", "dur": 0.5, "prompt": "Crisp subtle tactical FPS hit confirmation tick sound, very short clean punchy percussive click, dry UI sound"},
    {"name": "player_hit", "dur": 0.7, "prompt": "Bullet impact thud hitting tactical kevlar body armor vest, sharp dull flesh and ceramic plate impact, dry close foley"},
    {"name": "medic_revive", "dur": 1.2, "prompt": "Military field defibrillator rapid capacitor whine charge followed by sharp electric discharge zap, dry tactical gadget SFX"},
    {"name": "c4_plant", "dur": 1.0, "prompt": "Tactical C4 explosive brick pressed firmly onto concrete wall followed by two quiet electronic arming beeps, dry close foley"},
    {"name": "c4_detonator", "dur": 0.7, "prompt": "Handheld military radio clacker detonator switch thumb press with crisp mechanical click and short confirmation beep"},
    # Footsteps (concrete & metal)
    {"name": "step_concrete_0", "dur": 0.6, "prompt": "Single heavy combat boot footstep walking on concrete subway station tile floor with subtle grit, dry close foley"},
    {"name": "step_concrete_sprint_0", "dur": 0.6, "prompt": "Single hard sprinting military combat boot footstep stomp on concrete pavement with slight tactical gear rattle, dry foley"},
    {"name": "step_metal_0", "dur": 0.6, "prompt": "Single heavy military combat boot footstep on hollow steel subway grating platform with subtle metallic ring, dry foley"},
    # Menu UI (3 clean tactical clicks)
    {"name": "tc_menu_highlight", "dur": 0.5, "prompt": "Subtle modern military tactical UI menu hover tick, very short crisp electronic click, clean dry sound"},
    {"name": "tc_menu_select", "dur": 0.6, "prompt": "Clean modern tactical FPS menu confirm button click, punchy low-mid electronic lock sound, dry UI audio"},
    {"name": "tc_menu_page", "dur": 0.7, "prompt": "Subtle tactical HUD screen transition whoosh click, short clean metallic digital swipe, dry UI audio"},
    # Seamless urban subway distant combat ambience loop
    {"name": "ambient_war_roar", "dur": 8.0, "loop": True, "prompt": "Distant urban combat and underground subway station ventilation hum, low muffled rumble of faraway gunfire and subway tunnel air draft, atmospheric seamless background bed, no music"},
]


def load_api_key() -> str:
    if os.environ.get("ELEVENLABS_API_KEY"):
        return os.environ["ELEVENLABS_API_KEY"].strip()
    if ENV_FILE.exists():
        for line in ENV_FILE.read_text(encoding="utf-8").splitlines():
            line = line.strip()
            if line.startswith("ELEVENLABS_API_KEY="):
                return line.split("=", 1)[1].strip().strip('"').strip("'")
    sys.exit("ERROR: ELEVENLABS_API_KEY not found in environment or .env")


def generate_sfx(api_key: str, prompt: str, duration_seconds: float, loop: bool = False) -> bytes:
    url = "https://api.elevenlabs.io/v1/sound-generation?output_format=pcm_44100"
    payload: dict = {
        "text": prompt,
        "duration_seconds": duration_seconds,
        "prompt_influence": 0.45,
        "model_id": "eleven_text_to_sound_v2",
    }
    if loop:
        payload["loop"] = True
    data = json.dumps(payload).encode("utf-8")
    req = urllib.request.Request(
        url,
        data=data,
        headers={
            "xi-api-key": api_key,
            "Content-Type": "application/json",
            "Accept": "audio/mpeg",
        },
        method="POST",
    )
    # Request mp3_44100_128 (supported across all tiers; ffmpeg converts cleanly to 48kHz PCM16 WAV)
    req.full_url = "https://api.elevenlabs.io/v1/sound-generation?output_format=mp3_44100_128"
    with urllib.request.urlopen(req, timeout=60) as resp:
        return resp.read()


def main() -> None:
    p = argparse.ArgumentParser(description="Generate Turncoat combat SFX pack via ElevenLabs.")
    p.add_argument("--force", action="store_true", help="Regenerate existing WAV files")
    p.add_argument("--only", nargs="*", help="Only generate specific clip names")
    p.add_argument("--dry-run", action="store_true", help="Print plan and estimated credits only")
    args = p.parse_args()

    RAW_DIR.mkdir(parents=True, exist_ok=True)
    OUT_DIR.mkdir(parents=True, exist_ok=True)

    specs = SFX_SPECS
    if args.only:
        wanted = set(args.only)
        specs = [s for s in specs if s["name"] in wanted]

    todo = [s for s in specs if args.force or not (OUT_DIR / f"{s['name']}.wav").exists()]
    est_sec = sum(s["dur"] for s in todo)
    print(f"Plan: {len(todo)}/{len(specs)} clips to generate (~{est_sec:.1f}s total, ~{int(est_sec * 40)} credits)")
    if args.dry_run:
        for s in todo:
            print(f"  - {s['name']}.wav ({s['dur']}s)")
        return

    api_key = load_api_key()
    ok = 0
    for idx, spec in enumerate(todo, 1):
        name = spec["name"]
        dur = float(spec["dur"])
        is_loop = bool(spec.get("loop", False))
        raw_mp3 = RAW_DIR / f"{name}.mp3"
        out_wav = OUT_DIR / f"{name}.wav"
        print(f"[{idx}/{len(todo)}] Generating {name} ({dur}s)...", flush=True)
        try:
            mp3_bytes = generate_sfx(api_key, spec["prompt"], dur, loop=is_loop)
            raw_mp3.write_bytes(mp3_bytes)
        except urllib.error.HTTPError as e:
            body = e.read().decode("utf-8", errors="replace")
            print(f"  ERROR HTTP {e.code} on {name}: {body[:240]}", file=sys.stderr)
            continue
        except Exception as e:
            print(f"  ERROR on {name}: {e}", file=sys.stderr)
            continue

        post_cmd = [
            sys.executable,
            str(AUDIO_POST),
            str(raw_mp3),
            str(out_wav),
            "--rate", "48000",
        ]
        if is_loop:
            post_cmd += ["--loop-xfade", "1.2", "--norm", "-8.0"]
        else:
            post_cmd += ["--mono", "--trim", "--norm", "-1.5"]
        res = subprocess.run(post_cmd, capture_output=True, text=True)
        if res.returncode != 0:
            print(f"  POST ERROR on {name}: {res.stderr.strip()}", file=sys.stderr)
            continue
        ok += 1

    print(f"Done! Generated and post-processed {ok}/{len(todo)} SFX clips in {OUT_DIR}")


if __name__ == "__main__":
    main()

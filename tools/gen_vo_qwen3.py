#!/usr/bin/env python3
"""Generate Turncoat's original tactical radio voiceovers ($0 local) using Qwen3-TTS 1.7B-CustomVoice
(Apache 2.0) + tools/audio_post.py --radio bandpass/compression filter.

Run via the isolated Qwen3-TTS venv:
  C:\\TurncoatTools\\qwen3-tts\\Scripts\\python.exe tools/gen_vo_qwen3.py
"""
from __future__ import annotations

import subprocess
import sys
from pathlib import Path

import soundfile as sf
import torch
from qwen_tts import Qwen3TTSModel

ROOT = Path(__file__).resolve().parent.parent
RAW_DIR = ROOT / "asset_src" / "raw_audio" / "qwen3_vo"
OUT_DIR = ROOT / "assets" / "audio" / "vo"
AUDIO_POST = ROOT / "tools" / "audio_post.py"

LINES: list[tuple[str, str, str, str]] = [
    # (filename_stem, speaker, instruct, text)
    ("vo_flag_a_taken",    "Ryan",   "Urgent military radio commander, crisp and authoritative", "Alpha is ours! Push down into the ticket hall!"),
    ("vo_flag_b_taken",    "Ryan",   "Urgent military radio commander, crisp and authoritative", "We've locked down Bravo! Hold the escalators!"),
    ("vo_flag_c_taken",    "Ryan",   "Urgent military radio commander, crisp and authoritative", "Charlie platform is secure! Lock down the tunnels!"),
    ("vo_flag_lost",       "Ryan",   "Tense urgent military radio commander", "We just lost an objective! Regroup and take it back!"),
    ("vo_enemy_spotted",   "Aiden",  "Urgent tactical soldier whispering loudly on combat radio", "Contact! Enemy infantry moving on the escalators!"),
    ("vo_grenade_out",     "Aiden",  "Shouting urgent combat callout", "Frag out! Clear the doorway!"),
    ("vo_grenade_in",      "Aiden",  "Panicked urgent combat callout", "Grenade! Get down!"),
    ("vo_reloading",       "Aiden",  "Urgent tactical soldier under fire", "Reloading! Cover me!"),
    ("vo_need_medic",      "Aiden",  "Strained urgent soldier calling for medical help", "I'm hit! Need a medic over here!"),
    ("vo_need_ammo",       "Aiden",  "Urgent soldier calling for resupply", "Running dry! Drop an ammo crate!"),
    ("vo_medic_revive",    "Ryan",   "Reassuring urgent field medic", "Stay with me, you're back in the fight!"),
    ("vo_spy_warning",     "Ryan",   "Sharp tense military radio warning", "Watch your six! Enemy turncoat spotted in friendly uniform!"),
    ("vo_spy_takedown",    "Aiden",  "Cold calm tactical whisper", "Target neutralized. Moving on."),
    ("vo_round_start",     "Ryan",   "Commanding military briefing over radio", "All squads move out. Control Central Transit and bleed their tickets."),
    ("vo_victory",         "Ryan",   "Triumphant military commander over radio", "Outstanding work. The transit hub is ours. Area secure."),
    ("vo_defeat",          "Ryan",   "Grim military commander over radio", "We're out of reinforcements. Fall back and regroup."),
    # Wave 2: Squad combat chatter, suppression, sniper/LMG/flank/C4/ticket warnings
    ("vo_sniper_spotted",  "Aiden",  "Urgent tense combat callout", "Sniper! Watch the far end of the platform!"),
    ("vo_taking_fire",     "Aiden",  "Shouting under heavy gunfire", "Taking heavy fire! Keep your heads down!"),
    ("vo_man_down",        "Aiden",  "Urgent distressed squad callout", "Man down! We need a medic up here now!"),
    ("vo_flanking",        "Ryan",   "Crisp tactical squad order", "Flanking through the side stairs! Pin them down!"),
    ("vo_suppressing",     "Aiden",  "Loud aggressive combat callout", "Laying down suppressing fire! Move up!"),
    ("vo_c4_planted",      "Aiden",  "Tense urgent callout", "Charge is set! Clear the blast zone!"),
    ("vo_medkit_dropped",  "Ryan",   "Urgent helpful squad callout", "Medkit down! Patch yourself up!"),
    ("vo_ammo_dropped",    "Ryan",   "Urgent helpful squad callout", "Ammo crate on the deck! Grab what you need!"),
    ("vo_enemy_down",      "Aiden",  "Confident crisp combat confirmation", "Tango down! One less to worry about."),
    ("vo_push_forward",    "Ryan",   "Commanding urgent radio order", "Don't stall on the stairs! Push through to the concourse!"),
    ("vo_hold_line",       "Ryan",   "Firm commanding radio order", "Hold the choke point! Do not let them past the escalators!"),
    ("vo_low_tickets_us",  "Ryan",   "Urgent warning military commander", "Reinforcements are critical! Every ticket counts now!"),
    ("vo_low_tickets_en",  "Ryan",   "Energized military commander", "Enemy forces are nearly depleted! Finish them off!"),
    ("vo_spy_disguised",   "Aiden",  "Quiet sly tactical whisper", "Infiltrator in position. Blending right in."),
    ("vo_rpg_incoming",    "Aiden",  "Panicked shouting combat warning", "Rocket! Incoming rocket, get to cover!"),
    ("vo_sector_clear",    "Ryan",   "Calm crisp tactical confirmation", "Platform is clear. Reload and check corners."),
]


def main() -> None:
    RAW_DIR.mkdir(parents=True, exist_ok=True)
    OUT_DIR.mkdir(parents=True, exist_ok=True)

    todo = [item for item in LINES if not (OUT_DIR / f"{item[0]}.wav").exists()]
    if not todo:
        print(f"All {len(LINES)} VO clips already exist in {OUT_DIR}")
        return

    print(f"Loading Qwen3-TTS-12Hz-1.7B-CustomVoice for {len(todo)}/{len(LINES)} clips...", flush=True)
    model = Qwen3TTSModel.from_pretrained(
        "Qwen/Qwen3-TTS-12Hz-1.7B-CustomVoice",
        device_map="cuda:0",
        dtype=torch.bfloat16,
    )

    for idx, (stem, speaker, instruct, text) in enumerate(todo, 1):
        raw_wav = RAW_DIR / f"{stem}_raw.wav"
        out_wav = OUT_DIR / f"{stem}.wav"
        print(f"[{idx}/{len(todo)}] Synthesizing {stem} ({speaker})...", flush=True)
        wavs, sr = model.generate_custom_voice(
            text=text,
            language="English",
            speaker=speaker,
            instruct=instruct,
        )
        sf.write(str(raw_wav), wavs[0], sr)

        cmd = [
            sys.executable, str(AUDIO_POST),
            str(raw_wav), str(out_wav),
            "--mono", "--rate", "24000", "--trim", "--radio", "--norm", "-2.5",
        ]
        res = subprocess.run(cmd, capture_output=True, text=True)
        if res.returncode != 0:
            print(f"  POST ERROR on {stem}: {res.stderr.strip()}", file=sys.stderr)

    print(f"Done! Generated tactical radio VO clips in {OUT_DIR}")


if __name__ == "__main__":
    main()

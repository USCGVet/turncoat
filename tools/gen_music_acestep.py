#!/usr/bin/env python3
"""Generate Turncoat's original gritty tactical FPS menu/loading music theme ($0 local)
using ACE-Step 1.5 Turbo (MIT license) + tools/audio_post.py loop crossfade.

Run via ACE-Step venv:
  C:\\GithubProjs\\ace-step-music\\.venv\\Scripts\\python.exe tools/gen_music_acestep.py
"""
from __future__ import annotations

import os
import subprocess
import sys
from pathlib import Path

ACE_ROOT = Path(r"C:\GithubProjs\ace-step-music")
sys.path.insert(0, str(ACE_ROOT))

from acestep.handler import AceStepHandler
from acestep.inference import GenerationConfig, GenerationParams, generate_music

ROOT = Path(__file__).resolve().parent.parent
RAW_DIR = ROOT / "asset_src" / "raw_audio" / "acestep_music"
OUT_DIR = ROOT / "assets" / "audio" / "music"
AUDIO_POST = ROOT / "tools" / "audio_post.py"


def main() -> None:
    RAW_DIR.mkdir(parents=True, exist_ok=True)
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    out_wav = OUT_DIR / "turncoat_main_theme.wav"
    if out_wav.exists():
        print(f"Already exists: {out_wav}")
        return

    print("Loading ACE-Step 1.5 Turbo DiT on CUDA...", flush=True)
    dit = AceStepHandler()
    msg, ok = dit.initialize_service(
        project_root=str(ACE_ROOT),
        config_path="acestep-v15-turbo",
        device="cuda",
        offload_to_cpu=False,
    )
    if not ok:
        sys.exit(f"ACE-Step init failed: {msg}")

    params = GenerationParams(
        task_type="text2music",
        thinking=False,
        caption=(
            "Gritty modern military tactical shooter main menu theme, dark pulsing analog synth bass, "
            "heavy industrial percussion hits, tense cinematic brass stabs, atmospheric urban warfare undertone, "
            "instrumental only, no vocals, dramatic 2011 tactical espionage vibe"
        ),
        lyrics="[Instrumental]",
        bpm=112,
        keyscale="D minor",
        timesignature="4/4",
        vocal_language="en",
        duration=45.0,
        inference_steps=8,
        guidance_scale=3.0,
        seed=20261227,
    )
    cfg = GenerationConfig(batch_size=1, audio_format="wav")
    print("Generating 45s Turncoat main menu theme...", flush=True)
    res = generate_music(dit, None, params=params, config=cfg, save_dir=str(RAW_DIR))
    if not res.success or not res.audios:
        sys.exit(f"Generation failed: {res.status_message}")

    raw_path = Path(res.audios[0]["path"])
    cmd = [
        sys.executable, str(AUDIO_POST),
        str(raw_path), str(out_wav),
        "--rate", "44100", "--loop-xfade", "2.0", "--norm", "-6.0",
    ]
    subprocess.run(cmd, check=True)
    print(f"Done! Wrote seamless menu theme: {out_wav}")


if __name__ == "__main__":
    main()

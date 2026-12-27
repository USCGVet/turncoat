"""Generate 10 real optical-mocap soldier animation clips ($0 local on RTX 4090)
using NVIDIA Kimodo-SOMA-RP-v1.2 (30 FPS, 77-joint SOMA skeleton):
  stand_idle, stand_aim, walk_fwd, run_fwd, sprint, jump_leap,
  kneel_aim, crouch_walk, prone_aim, prone_crawl.

Run via Kimodo venv:
  TEXT_ENCODER_DEVICE=cpu C:\Kimodo\env\Scripts\python.exe tools/gen_kimodo_soldier_clips.py
"""
import os
from pathlib import Path
import numpy as np
import torch

os.environ["TEXT_ENCODER_DEVICE"] = "cpu"
from kimodo.model.load_model import load_model

OUT_DIR = Path(r"C:\GithubProjs\turncoat\asset_src\mocap")
OUT_DIR.mkdir(parents=True, exist_ok=True)

CLIPS = [
    ("stand_idle",  "A soldier stands alert at low ready holding a rifle relaxed across the chest, subtle breathing and slight weight shift, stationary.", 3.0),
    ("stand_aim",   "A soldier stands in a balanced combat stance holding and aiming a rifle steady at shoulder level.", 2.5),
    ("walk_fwd",    "A soldier walks forward steadily at a tactical combat pace while holding a rifle ready at chest height.", 2.5),
    ("run_fwd",     "A soldier jogs forward at a brisk combat run holding a rifle in both hands.", 2.0),
    ("sprint",      "A soldier sprints forward fast leaning into the run holding a rifle across the chest.", 2.0),
    ("jump_leap",   "A soldier leaps forward in an athletic combat jump over an obstacle and lands cleanly on both feet.", 2.2),
    ("kneel_aim",   "A soldier kneels down on one knee in a steady tactical crouch aiming a rifle forward.", 2.5),
    ("crouch_walk", "A soldier walks forward slowly in a low crouched tactical sneak stance holding a rifle.", 2.5),
    ("prone_aim",   "A soldier lies flat belly down on the ground in a prone sniper position bracing elbows forward to aim a rifle.", 2.5),
    ("prone_crawl", "A soldier crawls forward low on their belly and elbows in a military tactical crawl.", 2.5),
]


def main():
    todo = [(n, p, d) for (n, p, d) in CLIPS if not (OUT_DIR / f"{n}.npz").exists()]
    if not todo:
        print(f"All {len(CLIPS)} Kimodo clips already exist in {OUT_DIR}")
        return

    print(f"Loading NVIDIA Kimodo-SOMA-RP-v1.2 for {len(todo)}/{len(CLIPS)} clips...", flush=True)
    model = load_model(modelname="Kimodo-SOMA-RP-v1.2", device="cuda")

    for i, (name, prompt, dur_s) in enumerate(todo, 1):
        n_frames = int(round(dur_s * 30))
        print(f"[{i}/{len(todo)}] Generating {name} ({n_frames} frames @ 30fps)...", flush=True)
        torch.manual_seed(42 + i)
        with torch.no_grad():
            out = model(
                prompts=[prompt],
                num_frames=[n_frames],
                num_denoising_steps=50,
                num_samples=1,
            )
        pj = out["posed_joints"]
        if isinstance(pj, torch.Tensor):
            pj = pj.detach().cpu().numpy()
        if pj.ndim == 4:
            pj = pj[0]
        np.savez_compressed(str(OUT_DIR / f"{name}.npz"), posed_joints=pj.astype(np.float32), fps=30.0)
        print(f"  Saved {name}.npz: shape={pj.shape}", flush=True)

    print("KIMODO_SOLDIER_CLIPS_DONE")


if __name__ == "__main__":
    main()

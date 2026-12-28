# Takes motion jobs from a folder, one after the other, and keeps the generator loaded in between:  python gen_server.py <work folder>
# The jobs of our movements are listed in jobs.json. They go into <work folder>/jobs the first time, the takes come out in <work folder>/raw.
import json, os, sys, time, hashlib, traceback
os.environ["TEXT_ENCODER_DEVICE"] = "cpu"
os.environ.setdefault("HF_HUB_OFFLINE", "1")
os.environ.setdefault("TRANSFORMERS_OFFLINE", "1")
root = sys.argv[1]
import numpy as np, torch
from kimodo.model.load_model import load_model
from kimodo.constraints import Root2DConstraintSet, FullBodyConstraintSet
jobs, raw, text = (os.path.join(root, d) for d in ("jobs", "raw", "text"))
if not os.path.exists(jobs):
    for d in (jobs, raw, text): os.makedirs(d, exist_ok=True)
    for k, j in enumerate(json.load(open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "jobs.json"), encoding="utf-8"))):
        json.dump(j, open(os.path.join(jobs, f"{k:03d}_{j['name']}.json"), "w", encoding="utf-8"))
t0 = time.time()
model = load_model(modelname="Kimodo-SOMA-RP-v1.2", device="cuda")
print(f"loaded in {time.time()-t0:.0f} s", flush=True)
real = model.text_encoder
class Known:  # every sentence is read only once
    def __init__(self): self.dim = getattr(real, "llm_dim", 4096)
    def __getattr__(self, n): return getattr(real, n)
    def one(self, t):
        f = os.path.join(text, hashlib.sha1(t.encode()).hexdigest() + ".npy")
        if not os.path.exists(f):
            s = time.time(); e, n = real([t]); np.save(f, e.float().cpu().numpy()); print(f"   read in {time.time()-s:.1f} s", flush=True)
        return torch.from_numpy(np.load(f))
    def __call__(self, ts):
        if isinstance(ts, str): ts = [ts]
        e = torch.cat([self.one(t) for t in ts], 0)
        return e, [1] * len(ts)
model.text_encoder = Known()
skel = model.skeleton
dev = "cuda"
def run(j):
    n, k = int(j["frames"]), int(j.get("samples", 8))
    cons = []
    if "path" in j:
        p = j["path"]; f = np.arange(n) / 30.0
        way = np.stack([p["vx"] * f, p["vz"] * f], -1)
        if "xz" in p: way = np.array(p["xz"], float)
        h = np.radians(np.array(p["headings"], float)) if "headings" in p else np.full(n, np.radians(p.get("heading", 0.0)))
        idx = np.arange(n) if "at" not in p else np.array(p["at"])
        cons.append(Root2DConstraintSet(skel, torch.tensor(idx, device=dev), torch.tensor(way[idx], dtype=torch.float32, device=dev),
            global_root_heading=None if p.get("free_heading") else torch.tensor(np.stack([np.cos(h), np.sin(h)], -1)[idx], dtype=torch.float32, device=dev)))
    if j.get("keys"):
        fr, pos, rot = [], [], []
        for q in j["keys"]:
            z = np.load(os.path.join(root, q["file"])); a = z["local_rot_mats"][q["sample"], q["frame"]]; r = z["root_positions"][q["sample"], q["frame"]].copy()
            if "at" in q: r[0], r[2] = q["at"]
            if "y" in q: r[1] = q["y"]
            l = skel.from_SOMASkeleton77(torch.tensor(a[None], dtype=torch.float32, device=dev))
            if "turn" in q:
                c, s = np.cos(np.radians(q["turn"])), np.sin(np.radians(q["turn"]))
                l[:, 0] = torch.tensor([[c, 0, s], [0, 1, 0], [-s, 0, c]], dtype=torch.float32, device=dev) @ l[:, 0]
            g, x, _ = skel.fk(l, torch.tensor(r[None], dtype=torch.float32, device=dev))
            fr.append(q["to"]); pos.append(x[0]); rot.append(g[0])
        cons.append(FullBodyConstraintSet(skel, torch.tensor(fr, device=dev), torch.stack(pos), torch.stack(rot)))
    torch.manual_seed(int(j.get("seed", 1)))
    with torch.no_grad():
        o = model(prompts=j["prompt"], num_frames=n, num_denoising_steps=int(j.get("steps", 50)), constraint_lst=cons, cfg_weight=j.get("cfg", [2.0, 2.0]), num_samples=k,
                  first_heading_angle=float(np.radians(j.get("path", {}).get("heading", j.get("first", 0.0)))), post_processing=bool(j.get("post", False)), return_numpy=True, progress_bar=lambda x: x)
    np.savez(os.path.join(raw, j["name"] + ".npz"), prompt=j["prompt"], fps=30.0, **{q: o[q].astype(np.float32) for q in ("posed_joints", "global_rot_mats", "local_rot_mats", "root_positions", "smooth_root_pos", "foot_contacts", "global_root_heading") if q in o})
last = time.time()
while True:
    todo = sorted(f for f in os.listdir(jobs) if f.endswith(".json"))
    if not todo:
        if os.path.exists(os.path.join(jobs, "stop")) or time.time() - last > 5400: break
        time.sleep(0.5); continue
    f = os.path.join(jobs, todo[0]); j = json.load(open(f, encoding="utf-8")); s = time.time()
    try: run(j); print(f"{j['name']}: {time.time()-s:.1f} s", flush=True); os.replace(f, f[:-5] + ".done")
    except Exception: traceback.print_exc(); sys.stdout.flush(); sys.stderr.flush(); os.replace(f, f[:-5] + ".bad")
    last = time.time()
print("ends", flush=True)

# All movements of the soldiers, from the takes to what the game loads.
import sys, struct, numpy as np; sys.path.insert(0, sys.argv[1]); import rig, moves, math
from moves import *
from still import *
root, old, out = sys.argv[1], sys.argv[2], sys.argv[3]; CHAR = sys.argv[4] if len(sys.argv) > 4 else None; R = rig.Rig(old, root + "/neutral.npz"); I = R.id; N = 32; CL = []
def go(deg, v): a = math.radians(deg); return (v * math.sin(a), v * math.cos(a))
def note(name, body, seconds, metres=0.0, loop=True, phase=0.0): CL.append(dict(name=name, body=body, data=body.done(), seconds=seconds, metres=metres, loop=loop, phase=phase))
def loop(name, raw, take, deg, v, lo, hi, up, height=0.0, n=N, floats=False, out=None):
    t = Take(root, raw, take); vel = go(deg, v); a, L, err = find_loop(t, vel, lo, hi); P, q, c = ring(t, vel, a, L, n); dt = L / 30 / n
    k = int(round(left_down(P) * n)); P, q, c = np.roll(P, -k, 0), np.roll(q, -k, 0), np.roll(c, -k, 0); drift = P[:, 0, [0, 2]].mean(0); P[..., [0, 2]] -= drift
    b = Body(R, P, q, c); b.hip[:, 1] += height
    if floats: b.level()
    g = b.on_ground(vel, dt); was = b.slide(vel, dt, g); f = b.plant(vel, dt); b.clear(g); b.ground(); b.legs(); now = b.slide(vel, dt, g); b.upper(**up)
    note(name, b, L / 30, v * L / 30)
    print(f"{name:10s} {raw}:{take} from {a} length {L:5.2f} ({L/30:.2f} s, {v*L/30:.2f} m) seam {err:.3f}  stands l {f['l'][0]:.2f} r {f['r'][0]:.2f}, moved by up to {100*f['l'][1]:.0f}/{100*f['r'][1]:.0f} cm, slides {was[0]:.2f}/{was[1]:.2f} -> {now[0]:.2f}/{now[1]:.2f} m/s, hips {b.pelvis[:,1].mean():.3f} (lower by {100*b.low:.0f} cm), feet {b.foot['l'][:,0].mean():+.2f} {b.foot['r'][:,0].mean():+.2f}")
def best(raw, deg, v, lo, hi):  # the take that repeats best
    z = np.load(f"{root}/raw/{raw}.npz"); r = []
    for s in range(len(z["posed_joints"])):
        t = Take(root, raw, s); a, L, e = find_loop(t, go(deg, v), lo, hi); r.append((e, s, L))
    return sorted(r)
def main():
    if out == "best":
        from multiprocessing import Pool
        J = [("walk_f",0,1.7,20,34),("walk_fr",45,1.6,18,34),("walk_r",90,1.4,14,34),("walk_br",135,1.4,18,34),("walk_b",180,1.4,18,34),("walk_bl",225,1.4,18,34),("walk_l",270,1.4,14,34),("walk_fl",315,1.6,18,34),
             ("run_f",0,4,14,24),("run_fr",45,3.6,14,24),("run_r",90,3,12,24),("run_r35",90,3,12,24),("run_br",135,3,12,24),("run_b",180,3,12,24),("run_bl",225,3,12,24),("run_l",270,3,12,24),("run_l35",270,3,12,24),("run_fl",315,3.6,14,24),
             ("sprint_a",0,6.5,13,20),("sprint_b",0,6.5,13,20),("sprint_c",0,5.6,13,20),("sprint_d",0,6,13,20),("sprint_e",0,5.8,13,20),
             ("sneak_f",0,2,16,30),("sneak_fr",45,1.8,16,30),("sneak_r",90,1.6,14,30),("sneak_br",135,1.6,16,30),("sneak_b",180,1.6,16,30),("sneak_bl",225,1.6,16,30),("sneak_l",270,1.6,14,30),("sneak_fl",315,1.8,16,30),
             ("crawl_f",0,.9,24,56),("crawl_b",180,.45,24,56),("crawl_r",90,.63,20,56),("crawl_l",270,.63,20,56)]
        with Pool(16) as p:
            for j, r in zip(J, p.starmap(best, J)): print(f"{j[0]:9s}", "  ".join(f"{s}:{e:.3f}/{L:.1f}" for e, s, L in r[:6]))
        sys.exit()
    make()
# ---- what rests on the ground
def part_of(n): return 0 if any(n.startswith(w) for w in ("pelvis", "spine", "neck", "head", "clavicle")) else 1 if n == "thigh_l" else 2 if n == "thigh_r" else 3 if n in ("calf_l", "foot_l", "ball_l") else 4 if n in ("calf_r", "foot_r", "ball_r") else 5
import skin
SO = skin.soldier(R, CHAR or old.replace("animations/soldier_clips.tcanim", "models/characters/t1_assault.glb")); _p = np.array([part_of(n) for n in R.names])[SO[2][np.arange(len(SO[2])), SO[3].argmax(1)]]; _pick = np.concatenate([np.where(_p == k)[0][::(6 if k == 0 else 3)] for k in range(5)]); SMALL = (SO[0][_pick], None, SO[2][_pick], SO[3][_pick]); SPART = _p[_pick]
def lows(b):  # lowest place of trunk, thighs, lower legs in every picture
    X = b.places(); out = np.zeros((b.n, 5))
    for f in range(b.n):
        y = skin.verts(R, SMALL, b.G[f], X[f])[:, 1]; out[f] = [y[SPART == k].min() for k in range(5)]
    return out
def envelope(v, k=2, closed=False):
    if closed: m = np.max([np.roll(v, i, 0) for i in range(-k, k + 1)], 0); return smooth_ring(m, k)
    p = np.pad(v, k, mode="edge"); m = np.array([p[i:i + 2 * k + 1].max() for i in range(len(v))]); p = np.pad(m, k, mode="edge"); w = np.hanning(2 * k + 3)[1:-1]; w /= w.sum(); return np.array([(p[i:i + 2 * k + 1] * w).sum() for i in range(len(v))])
def rest(b, sinks=0.035, closed=False, rounds=3):  # nothing goes deeper into the ground than soft things give way
    for _ in range(rounds):
        y = lows(b); up = envelope(np.maximum(0, -sinks - y[:, :3].min(1)), closed=closed); b.hip[:, 1] += up
        for s, k in (("l", 3), ("r", 4)): b.foot[s][:, 1] += envelope(np.maximum(0, -0.02 - y[:, k]), closed=closed)
        b.legs(closed=closed, drop=False)
    y = lows(b); return y.min(0)
STAND = dict(hip=(0.0, 0.875, -0.015), hips=(14, 6), l=((-0.12, R.ankle, 0.15), 4), r=((0.15, R.ankle, -0.17), 36))
def stand():
    b = blank(R, Take(root, "stand_ready", 2).q[30:31]); set_hips(b, *([STAND["hip"]] + list(STAND["hips"]))); set_foot(b, "l", *STAND["l"]); set_foot(b, "r", *STAND["r"]); set_knee(b, "l", (0.0, 0, 1)); set_knee(b, "r", (0.45, 0, 1)); b.legs(closed=False); b.upper(yaw=22*D, lean=12*D, keep=0.0); return b
def kneel():
    b = blank(R, Take(root, "stand_ready", 2).q[30:31]); set_hips(b, (0.03, 0.435, -0.05), 22, 10); set_foot(b, "l", (-0.13, R.ankle, 0.30), 2); set_foot(b, "r", (0.19, 0.135, -0.30), 25, 58, 58); set_knee(b, "l", (-0.05, 1, 1)); set_knee(b, "r", (0.25, -1, 1)); b.legs(closed=False); b.upper(yaw=24*D, lean=14*D, keep=0.0); return b
def move(b, d):  # everything by so much (one vector for all pictures or one for each)
    d = np.broadcast_to(np.asarray(d, float), (b.n, 3)); b.hip = b.hip + d; b.P = b.P + d[:, None]; b.foot = {s: b.foot[s] + d for s in "lr"}
def lie():
    t = Take(root, "prone_aim", 3); P, q, c = t.at(np.array([60.0])); b = Body(R, P, q, c); move(b, [-b.hip[0, 0], 0, -b.hip[0, 2] - 0.08]); b.legs(closed=False, drop=False); b.upper(yaw=0.0, lean=76*D, keep=0.0, look=2*D, headkeep=0.0); rest(b); return b
def feet_from_to(b, first, last, flags):  # where the feet are at the beginning and at the end; what they are off by goes away while they are in the air
    for s in "lr":
        p = b.foot[s]; v = np.linalg.norm(np.diff(p[:, [0, 2]], axis=0, prepend=p[:1, [0, 2]]), axis=1); on = flags[s][0] | flags[s][1]; v = np.where(on, 0, v) + 1e-6; x = np.cumsum(v); x = (x - x[0]) / (x[-1] - x[0])
        a = np.zeros(3) if first is None else np.array([first[s][0], 0, first[s][2]]) - p[0] * [1, 0, 1]; e = np.zeros(3) if last is None else np.array([last[s][0], 0, last[s][2]]) - p[-1] * [1, 0, 1]
        if first is None: a = e * 0
        b.foot[s] = p + a * (1 - x)[:, None] + e * x[:, None]
def once(name, raw, take, f0, f1, seconds, begin=None, end=None, feet0=None, feet1=None, lifts=True, plants=True, stays=False):
    # begin, end: where the hips are to be then (x, z); feet0, feet1: and the feet
    t = Take(root, raw, take); n = int(round(seconds * 30)) + 1; f = np.linspace(f0, f1, n); P, q, c = t.at(f); dt = seconds / (n - 1)
    h = P[:, 0]; a = np.array([h[0, 0], 0, h[0, 2]]); e = np.array([h[-1, 0], 0, h[-1, 2]]); x = np.linspace(0, 1, n); x = x * x * (3 - 2 * x); B = np.array([begin[0], 0, begin[1]]) if begin is not None else np.zeros(3); E = np.array([end[0], 0, end[1]]) if end is not None else B + e - a; P = P + ((B - a) * (1 - x)[:, None] + (E - e) * x[:, None])[:, None]
    if stays: P = P - (P[:, 0] * [1, 0, 1] - B * (1 - x)[:, None] - E * x[:, None])[:, None]  # the game itself carries them on, by the way they have gone
    b = Body(R, P, q, c); g = b.on_ground((0, 0), dt, closed=False, quick=0.5); was = b.slide((0, 0), dt, g, closed=False)
    if plants: b.plant((0, 0), dt, closed=False)
    if feet0 is not None or feet1 is not None: feet_from_to(b, feet0, feet1, g)
    b.legs(closed=False); low = rest(b) if lifts else lows(b).min(0); b.arms(); note(name, b, seconds, loop=False); now = b.slide((0, 0), dt, g, closed=False)
    if stays: CL[-1]["way"] = np.interp(np.linspace(0, 1, 25), np.linspace(0, 1, n), h[:, 2] - h[0, 2])
    print(f"{name:10s} {raw}:{take} {f0}..{f1} in {seconds:.2f} s, stands l {np.mean(g['l'][0]|g['l'][1]):.2f} r {np.mean(g['r'][0]|g['r'][1]):.2f}, slides {was[0]:.2f}/{was[1]:.2f} -> {now[0]:.2f}/{now[1]:.2f}, lowest {low.round(3)}, hips {b.pelvis[0].round(2)} -> {b.pelvis[-1].round(2)}"); return b
def spin(name, raw, take, f0, f1, seconds, degrees, still, lifts=False):  # round on the spot; kept as seen from the feet, which have gone round by `way`
    t = Take(root, raw, take); n = int(round(seconds * 30)) + 1; f = np.linspace(f0, f1, n); P, q, c = t.at(f); dt = seconds / (n - 1); along = mat(q[:, 0]) @ Y; back = np.unwrap(np.arctan2(along[:, 0], along[:, 2])); y = back if lifts else np.unwrap(tilt(mat(q[:, 69]))[0]) * 0.5 + np.unwrap(tilt(mat(q[:, 74]))[0]) * 0.5
    y = y - y[0]; full = degrees * D; way = np.clip(y / y[-1], 0, 1); way = np.maximum.accumulate(way) * full; h = P[:, 0].mean(0); P = P - [h[0], 0, h[2]]; hy = back if lifts else np.unwrap(tilt(mat(q[:, 0]))[0]); q0 = quat(about(Y, np.full((n, 77), -hy[0])) @ mat(q)); P = np.einsum("ij,nkj->nki", about(Y, -hy[0]), P)
    b = Body(R, P, q0, c); g = b.on_ground((0, 0), dt, closed=False, quick=0.5)
    if not lifts:
        b.plant((0, 0), dt, closed=False); F = still.foot; T = about(Y, full); feet_from_to(b, {s: F[s][0] for s in "lr"}, {s: T @ F[s][0] for s in "lr"}, g)
    b.legs(closed=False); low = rest(b) if lifts else lows(b).min(0); X = about(Y, -way)  # and now as seen from where the feet point
    now = b.slide((0, 0), dt, g, closed=False); b.P = np.einsum("nij,nkj->nki", X, b.P); b.G = X[:, None] @ b.G; b.G[:, [i for i, p in enumerate(R.parent) if p < 0]] = np.eye(3); b.pelvis = np.einsum("nij,nj->ni", X, b.pelvis); b.foot = {s: np.einsum("nij,nj->ni", X, b.foot[s]) for s in "lr"}
    b.arms(); note(name, b, seconds, loop=False); CL[-1]["way"] = np.interp(np.linspace(0, 1, 25), np.linspace(0, 1, n), way); print(f"{name:10s} {raw}:{take} {f0}..{f1} in {seconds:.2f} s, slides {now[0]:.2f}/{now[1]:.2f}, lowest {low.round(3)}, hips {b.pelvis[0].round(2)} -> {b.pelvis[-1].round(2)}")
def air(name, raw, take, seconds=0.7):  # from leaving the ground to touching it; the game itself carries them up and down
    t = Take(root, raw, take); low = np.minimum(t.P[:, [69, 70, 71], 1].min(1), t.P[:, [74, 75, 76], 1].min(1)); k = low[10:60].argmax() + 10; a = e = k
    while low[a - 1] > 0.03: a -= 1
    while low[e + 1] > 0.03: e += 1
    n = int(round(seconds * 30)) + 1; P, q, c = t.at(np.linspace(a - 1, e + 1, n)); h = P[:, 0]; x = np.linspace(0, 1, n); want = 0.93 - 0.06 * np.sin(np.pi * x) - 0.03 * x; way = h * [1, 0, 1]; P = P - way[:, None]; P[..., 1] += (want - h[:, 1])[:, None]
    b = Body(R, P, q, c, ground=0.0); b.legs(closed=False, drop=False); note(name, b, seconds, loop=False); print(f"{name:10s} {raw}:{take} in the air {a}..{e}, feet {min(b.foot['l'][:,1].min(), b.foot['r'][:,1].min()):.2f}..{max(b.foot['l'][:,1].max(), b.foot['r'][:,1].max()):.2f}, hips {b.pelvis[:,1].min():.2f}..{b.pelvis[:,1].max():.2f}")
def make():
    T0 = __import__("time").time(); s, k, l = stand(), kneel(), lie(); note("stand", s, 1.0); note("kneel", k, 1.0); note("lie", l, 1.0)
    for b in (s, k, l): print("still: hips", b.pelvis[0].round(3), "head", b.places()[0][R.id["head"]].round(3), "lowest", lows(b)[0].round(3))
    G = dict(yaw=20*D, lean=12*D, keep=0.5); C = dict(yaw=20*D, lean=27*D, keep=0.5, look=2*D); F = dict(yaw=8*D, lean=19*D, keep=0.9, headkeep=0.3)
    for i, (d, tk) in enumerate([("f", 7), ("fr", 1), ("r", 2), ("br", 6), ("b", 6), ("bl", 5), ("l", 1), ("fl", 6)]): loop(f"walk_{i}", "walk_" + d, tk, 45 * i, [1.7, 1.6, 1.4, 1.4, 1.4, 1.4, 1.4, 1.6][i], 15 if i in (2, 6) else 18, 34, G)
    for i, (d, tk) in enumerate([("f", 0), ("fr", 2), ("r", 7), ("br", 3), ("b", 6), ("bl", 0), ("l", 0), ("fl", 0)]): loop(f"run_{i}", "run_" + d, tk, 45 * i, [4.0, 3.6, 3.0, 3.0, 3.0, 3.0, 3.0, 3.6][i], 12, 24, G)
    loop("sprint", "sprint_e", 6, 0, 5.8, 13, 20, F, floats=True); loop("sprint_c", "sprint_c", 8, 0, 5.6, 13, 20, F, floats=True)
    for i, (d, tk) in enumerate([("f", 6), ("fr", 1), ("r", 0), ("br", 2), ("b", 5), ("bl", 4), ("l", 0), ("fl", 1)]): loop(f"sneak_{i}", "sneak_" + d, tk, 45 * i, [2.0, 1.8, 1.6, 1.6, 1.6, 1.6, 1.6, 1.8][i], 14, 30, C)
    for i, d, tk, v, lo, hi in ((0, "f", 2, 0.9, 24, 56), (2, "r", 3, 0.63, 24, 56), (4, "b", 6, 0.45, 24, 56), (6, "l", 5, 0.63, 24, 56)): crawl(f"crawl_{i}", "crawl_" + d, tk, 45 * i, v, lo, hi)
    A = {x: s.foot[x][0] for x in "lr"}
    once("down", "stand_prone", 7, 14, 62, 1.05, (0.0, -0.015), (0.0, -0.08), A); once("down_b", "stand_prone", 1, 4, 56, 1.05, (0.0, -0.015), (0.0, -0.08), A)
    once("up", "prone_stand2", 5, 22, 80, 1.15, (0.0, -0.08), (0.0, -0.015), None, A); once("up_b", "prone_stand2", 2, 22, 82, 1.15, (0.0, -0.08), (0.0, -0.015), None, A); once("up_c", "prone_stand2", 0, 22, 78, 1.15, (0.0, -0.08), (0.0, -0.015), None, A)
    once("dive", "dive", 2, 28, 62, 0.95, (0.0, 0.0), (0.0, -0.08), plants=False, stays=True)
    spin("turn_l", "turn_l90", 9, 12, 44, 0.75, -90, s); spin("turn_r", "turn_r90", 7, 12, 44, 0.75, 90, s); spin("turn_ll", "turn_l180", 7, 12, 56, 1.0, -180, s); spin("turn_rr", "turn_r180", 0, 12, 56, 1.0, 180, s)
    spin("cturn_l", "cturn_l90", 1, 12, 44, 0.8, -90, k); spin("cturn_r", "cturn_r90", 6, 12, 44, 0.8, 90, k); spin("pturn_l", "pturn_l90", 6, 8, 64, 1.1, -90, l, True); spin("pturn_r", "pturn_r90", 5, 8, 64, 1.1, 90, l, True)
    air("hop", "hop_a", 4); air("leap", "leap_c", 2); air("leap_b", "leap_a", 2)
    once("fall_back", "fall_back", 0, 20, 70, 1.35, (0, 0)); once("fall_front", "fall_front", 2, 28, 82, 1.4, (0, 0)); once("fall_knees", "fall_knees", 3, 2, 96, 2.3, (0, 0)); once("fall_run", "fall_run", 3, 30, 72, 1.2, (0, 0), (0.0, 1.9), plants=False); once("fall_low", "fall_crouch", 0, 6, 62, 1.5, (0, 0))
    once("throw", "throw", 2, 4, 58, 1.2, (0, 0), lifts=False); once("slash", "slash", 1, 22, 46, 0.7, (0, 0), lifts=False)
    print("took %.1f s" % (__import__("time").time() - T0)); save(out)
def crawl(name, raw, take, deg, v, lo, hi):
    t = Take(root, raw, take); vel = go(deg, v); a, L, err = find_loop(t, vel, lo, hi); P, q, c = ring(t, vel, a, L, N); m = P[:, 0, [0, 2]].mean(0); P[..., [0, 2]] -= m + [0, 0.08]; h = mean(mat(q[:, 0])); b = Body(R, P, q, c); b.legs(drop=False); low = rest(b, closed=True); b.arms(closed=True)
    note(name, b, L / 30, v * L / 30); print(f"{name:10s} {raw}:{take} from {a} length {L:5.2f} ({L/30:.2f} s, {v*L/30:.2f} m) seam {err:.3f}, lowest {low.round(3)}, hips {b.pelvis[:,1].mean():.3f}, head {b.places()[:, R.id['head']].mean(0).round(2)}")
def save(path):
    B = [i for i, n in enumerate(R.names) if n in rig.SRC]; o = open(path, "wb"); o.write(struct.pack("<4sIIII", b"TCMV", 2, len(R.names), len(B), len(CL)))
    for i, n in enumerate(R.names): n = n.encode(); o.write(struct.pack("<Hh", len(n), R.parent[i]) + n + np.concatenate([R.P[i], rig.quat(R.R[i])]).astype("<f4").tobytes())
    o.write(struct.pack(f"<{len(B)}H", *B))
    for c in CL:
        d = c["data"]; n = c["name"].encode(); w = c.get("way"); o.write(struct.pack("<H", len(n)) + n + struct.pack("<IffIB", len(d), c["seconds"], c["metres"], 1 if c["loop"] else 0, 0 if w is None else len(w))); 
        if w is not None: o.write(np.asarray(w, "<f4").tobytes())
        o.write(np.concatenate([d[:, I["pelvis"], :3], d[:, B, 3:].reshape(len(d), -1)], 1).astype("<f4").tobytes())
    o.close(); import os; print(len(CL), "movements,", sum(len(c["data"]) for c in CL), "pictures,", os.path.getsize(path) // 1024, "KB")
if __name__ == "__main__": main()

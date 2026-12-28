# Measures every take of a movement and draws the best ones as stick figures.
import sys, os, numpy as np
from PIL import Image, ImageDraw
root = sys.argv[1]; names = sys.argv[2].split(","); out = sys.argv[3]; show = int(sys.argv[4]) if len(sys.argv) > 4 else 3
HIP, S1, S2, CH, N1, HD, HE = 0, 1, 2, 3, 4, 6, 7
LS, LA, LF, LH, RS, RA, RF, RH = 11, 12, 13, 14, 39, 40, 41, 42
LL, LK, LAN, LT, LTE, RL, RK, RAN, RT, RTE = 67, 68, 69, 70, 71, 72, 73, 74, 75, 76
BONES = [(HIP, S1), (S1, S2), (S2, CH), (CH, N1), (N1, HD), (HD, HE), (N1, LS), (LS, LA), (LA, LF), (LF, LH), (N1, RS), (RS, RA), (RA, RF), (RF, RH), (HIP, LL), (LL, LK), (LK, LAN), (LAN, LT), (LT, LTE), (HIP, RL), (RL, RK), (RK, RAN), (RAN, RT), (RT, RTE)]
BODY = [HIP, S1, S2, CH, N1, HD, LS, LA, LF, LH, RS, RA, RF, RH, LL, LK, LAN, LT, RL, RK, RAN, RT]
def local(P, H):  # in the frame of the smoothed way, x to the right, z ahead (by the wanted heading 0)
    Q = P.copy(); Q[..., 0] = -Q[..., 0]; return Q
def yaw(a, b):  # which way a line from right to left points: 0 = across the way ahead
    d = a - b; return np.degrees(np.arctan2(d[..., 2], d[..., 0]))  # a right point, b left point, x to the right: positive = right side ahead
def period(X):  # best number of pictures after which it repeats
    n = len(X); best = []
    for k in range(9, min(75, n // 2 + 1)):
        e = np.sqrt(((X[k:] - X[:-k]) ** 2).sum(-1).mean()); best.append((e, k))
    return best
def study(z, s):
    P = local(z["posed_joints"][s].astype(float), None); W = z["smooth_root_pos"][s].astype(float).copy(); W[:, 0] *= -1
    r = P.copy(); r[..., 0] -= W[:, None, 0]; r[..., 2] -= W[:, None, 2]
    c = z["foot_contacts"][s] > 0.5; v = {}
    vel = np.gradient(P, axis=0) * 30
    sl = [np.linalg.norm(vel[c[:, k], j][:, [0, 2]], axis=-1) for j, k in ((LAN, 0), (LT, 1), (RAN, 3), (RT, 4))]
    v["slide"] = np.concatenate(sl).mean() if sum(map(len, sl)) else 9
    v["hip"] = P[:, HIP, 1].mean(); v["bob"] = np.ptp(P[:, HIP, 1])
    v["low"] = P[:, [LAN, LT, LTE, RAN, RT, RTE], 1].min()
    v["wide"] = np.median(r[:, RAN, 0] - r[:, LAN, 0]); v["ahead"] = np.median(r[:, LAN, 2] - r[:, RAN, 2])
    v["hipyaw"] = np.mean(yaw(r[:, RL], r[:, LL])); v["chyaw"] = np.mean(yaw(r[:, RA], r[:, LA])); v["chsw"] = np.ptp(yaw(r[:, RA], r[:, LA]))
    t = r[:, N1] - r[:, HIP]; v["lean"] = np.degrees(np.arctan2(t[:, 2], t[:, 1])).mean(); v["roll"] = np.degrees(np.arctan2(t[:, 0], t[:, 1])).mean()
    h = r[:, HE] - r[:, HD]; v["nod"] = np.degrees(np.arctan2(h[:, 2], h[:, 1])).mean()
    v["eye"] = (P[:, HD, 1] + 0.06).mean()
    X = r[:, BODY].reshape(len(r), -1); pr = period(X[10:-5]); L = {}
    e = np.array([a for a, _ in pr]); k = np.array([b for _, b in pr]); lo = [i for i in range(1, len(e) - 1) if e[i] < e[i-1] and e[i] <= e[i+1]]
    if lo:
        m = min(e[i] for i in lo); i = [i for i in lo if e[i] < 1.35 * m + 0.02][0]; v["per"] = k[i] / 30; v["rep"] = e[i]
    else: v["per"] = 0; v["rep"] = e.min()
    v["still"] = np.abs(np.gradient(r[:, BODY], axis=0)).mean() * 30
    g = r[:, LH] - r[:, RH]; v["hands"] = np.linalg.norm(g, axis=-1).mean(); v["gunyaw"] = np.degrees(np.arctan2(g[:, 0], g[:, 2])).mean(); v["rhy"] = (r[:, RH, 1] - r[:, RA, 1]).mean()
    v["jerk"] = np.linalg.norm(np.diff(P[:, BODY], 3, axis=0), axis=-1).mean() * 27000 / 1000
    return v, r
def figure(d, r, ox, oy, sc, ax, near):
    ln = []
    for a, b in BONES:
        p, q = r[a], r[b]; right = a >= 39 and (a < 67 or a >= 72) or b >= 72 or (39 <= b < 67); left = (11 <= b <= 14) or (67 <= b <= 71)
        ln.append(((p[near[0]] + q[near[0]]) * near[1], (ox + sc * p[ax[0]] * ax[1], oy - sc * p[1]), (ox + sc * q[ax[0]] * ax[1], oy - sc * q[1]), (200, 40, 40) if right else ((30, 90, 210) if left else (40, 40, 40))))
    for _, p, q, c in sorted(ln, key=lambda t: t[0]): d.line([p, q], fill=c, width=3)
    d.ellipse([ox + sc * r[HD][ax[0]] * ax[1] - 0.09 * sc, oy - sc * r[HD][1] - 0.15 * sc, ox + sc * r[HD][ax[0]] * ax[1] + 0.09 * sc, oy - sc * r[HD][1] + 0.04 * sc], outline=(40, 40, 40), width=2)
rows = []
for n in names:
    z = np.load(f"{root}/raw/{n}.npz"); S = z["posed_joints"].shape[0]; V = [study(z, s) for s in range(S)]
    print(f"== {n}: {str(z['prompt'])[:90]}")
    keys = list(V[0][0]); print("  s " + " ".join(f"{k:>6}" for k in keys))
    moving = np.linalg.norm(np.diff(z["smooth_root_pos"][0][:, [0, 2]], axis=0), axis=-1).mean() * 30 > 0.2
    score = [v["rep"] * 1.0 + 0.6 * v["slide"] + (0.0 if moving else 1.0 * v["still"]) for v, _ in V]; order = np.argsort(score)
    for s in order: print(f"{s:3d} " + " ".join(f"{V[s][0][k]:6.2f}" for k in keys))
    im = Image.new("RGB", (1960, 210 * min(show, S)), (246, 246, 246)); d = ImageDraw.Draw(im)
    for i, s in enumerate(order[:show]):
        v, r = V[s]; oy = 210 * i + 200; per = max(10, int(round(v["per"] * 30))) if moving else 60; a0 = 20
        d.line([(0, oy), (1960, oy)], fill=(170, 170, 170)); d.text((4, 210 * i + 4), f"{n} take {s}  {v['per']:.2f} s  repeat {v['rep']:.3f} slide {v['slide']:.2f}", fill=(0, 0, 0))
        for k in range(8):
            q = r[min(len(r) - 1, a0 + int(round(per * k / 8)))]
            figure(d, q, 70 + 122 * k, oy, 100, (2, 1), (0, 1)); figure(d, q, 1050 + 118 * k, oy, 100, (0, -1), (2, 1))
    rows.append(im)
H = sum(i.height + 6 for i in rows); big = Image.new("RGB", (1960, H), (0, 0, 0)); y = 0
for i in rows: big.paste(i, (0, y)); y += i.height + 6
big.save(out)

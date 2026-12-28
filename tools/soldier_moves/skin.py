# A soldier of Turncoat in any pose, as a quick picture.
import numpy as np, glb
from PIL import Image, ImageDraw
def soldier(rig, path):
    js, acc = glb.load(path); sk = js["skins"][0]; names = [js["nodes"][j]["name"] for j in sk["joints"]]; to = np.array([rig.id.get(n, 0) for n in names]); W = glb.world(js); V, F, J, Wt, o = [], [], [], [], 0
    for i, q in enumerate(js["nodes"]):
        if "mesh" not in q: continue
        for p in js["meshes"][q["mesh"]]["primitives"]:
            v = acc(p["attributes"]["POSITION"]).astype(float)
            if "skin" not in q: v = v @ W[i][:3, :3].T + W[i][:3, 3]
            f = acc(p["indices"]).reshape(-1, 3).astype(int); w = acc(p["attributes"]["WEIGHTS_0"]).astype(float); w /= np.maximum(w.sum(1, keepdims=True), 1e-9); V.append(v * [-1, 1, 1]); F.append(f + o); J.append(to[acc(p["attributes"]["JOINTS_0"]).astype(int)]); Wt.append(w); o += len(v)
    return np.concatenate(V), np.concatenate(F), np.concatenate(J), np.concatenate(Wt)
def posed(rig, s, G, X):
    V, F, J, W = s; R = G @ np.swapaxes(rig.R, -1, -2); t = X - np.einsum("bij,bj->bi", R, rig.P); return (np.einsum("nkij,nj->nki", R[J], V) + t[J])[..., :] .transpose(0, 2, 1) @ W[..., None]
def verts(rig, s, G, X): return posed(rig, s, G, X)[..., 0]
K = 7; BC = np.array([(i / K, j / K, 1 - i / K - j / K) for i in range(K + 1) for j in range(K + 1 - i)])
def picture(parts, az=90.0, w=360, h=480, scale=230.0, centre=(0, 0.85, 0), el=0.0, floor=True):
    # az: where the camera stands: 0 = in front of them, 90 = at their right side
    a, e = np.radians(az), np.radians(el); f = np.array([np.sin(a) * np.cos(e), np.sin(e), np.cos(a) * np.cos(e)]); r = np.array([-np.cos(a), 0, np.sin(a)]); u = np.cross(f, r); u = u if u[1] > 0 else -u; C = np.array(centre, float)
    img = np.full((h, w, 3), 0.92); 
    if floor and el == 0:
        y = int(h / 2 + C[1] * scale); img[max(0, min(h - 1, y)):] = 0.80
    zb = np.full(h * w, -1e9); flat = img.reshape(-1, 3).copy(); L = np.array([0.35, 0.8, 0.0]) + 0.5 * f + 0.15 * r; L /= np.linalg.norm(L); PX, Z, S = [], [], []
    for V, F, col in parts:
        T = V[F]; n = np.cross(T[:, 1] - T[:, 0], T[:, 2] - T[:, 0]); n /= np.linalg.norm(n, axis=1, keepdims=True) + 1e-12; sh = 0.28 + 0.72 * np.abs(n @ L); Q = np.einsum("kc,tcd->tkd", BC, T).reshape(-1, 3) - C
        x = np.round(Q @ r * scale + w / 2).astype(int); y = np.round(h / 2 - Q @ u * scale).astype(int); ok = (x >= 0) & (x < w) & (y >= 0) & (y < h); c = np.broadcast_to(np.asarray(col, float), (len(F), 3)) * sh[:, None]; PX.append((y * w + x)[ok]); Z.append((Q @ f)[ok]); S.append(np.repeat(c, len(BC), 0)[ok])
    PX, Z, S = np.concatenate(PX), np.concatenate(Z), np.concatenate(S); o = np.argsort(Z, kind="stable"); flat[PX[o]] = S[o]; return flat.reshape(h, w, 3)
def limbs(rig, s):  # left blue, right red, so one can tell them apart
    V, F, J, W = s; main = J[np.arange(len(J)), W.argmax(1)]; col = np.array([(0.45, 0.55, 0.8) if n.endswith("_l") else (0.82, 0.5, 0.45) if n.endswith("_r") else (0.62, 0.65, 0.55) for n in rig.names]); return col[main[F[:, 0]]]
def sheet(rows, path, labels=None):
    im = np.concatenate([np.concatenate(r, 1) for r in rows], 0); I = Image.fromarray((np.clip(im, 0, 1) * 255).astype(np.uint8)); d = ImageDraw.Draw(I); y = 0
    for i, r in enumerate(rows):
        if labels: d.text((6, y + 4), labels[i], fill=(0, 0, 0))
        y += r[0].shape[0]
    I.save(path)

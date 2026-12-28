# Puts the generator's movements onto Turncoat's skeleton. Everything in the game's space: x to the right, y up, z ahead (left-handed),
# rotations as matrices for columns.
import numpy as np, pack
M = np.diag([-1.0, 1.0, 1.0])
SRC = dict(pelvis=0, spine_01=1, spine_02=2, spine_03=3, neck_01=4, head=6,
           clavicle_l=11, upperarm_l=12, lowerarm_l=13, hand_l=14, clavicle_r=39, upperarm_r=40, lowerarm_r=41, hand_r=42,
           thigh_l=67, calf_l=68, foot_l=69, ball_l=70, thigh_r=72, calf_r=73, foot_r=74, ball_r=75)
TOWARD = dict(clavicle_l=("upperarm_l", 12), upperarm_l=("lowerarm_l", 13), lowerarm_l=("hand_l", 14), hand_l=("middle_01_l", None), clavicle_r=("upperarm_r", 40), upperarm_r=("lowerarm_r", 41), lowerarm_r=("hand_r", 42),
              hand_r=("middle_01_r", None), thigh_l=("calf_l", 68), calf_l=("foot_l", 69), thigh_r=("calf_r", 73), calf_r=("foot_r", 74))
def unit(v): return v / np.maximum(np.linalg.norm(v, axis=-1, keepdims=True), 1e-12)
def about(axis, a):  # rotation about an axis (radians), for columns
    a = np.asarray(a, float); k = unit(np.broadcast_to(np.asarray(axis, float), a.shape + (3,))); c, s = np.cos(a), np.sin(a); x, y, z = k[..., 0], k[..., 1], k[..., 2]; C = 1 - c
    return np.stack([np.stack([c + x*x*C, x*y*C - z*s, x*z*C + y*s], -1), np.stack([y*x*C + z*s, c + y*y*C, y*z*C - x*s], -1), np.stack([z*x*C - y*s, z*y*C + x*s, c + z*z*C], -1)], -2)
def between(a, b):  # the shortest turn from a to b
    a, b = unit(np.asarray(a, float)), unit(np.asarray(b, float)); n = np.cross(a, b); s = np.linalg.norm(n, axis=-1); c = (a * b).sum(-1)
    return about(np.where(s[..., None] > 1e-9, n, np.array([1.0, 0, 0])), np.arctan2(s, c))
def quat(R):  # x y z w
    R = np.asarray(R, float); q = np.empty(R.shape[:-2] + (4,)); t = R[..., 0, 0], R[..., 1, 1], R[..., 2, 2]
    k = np.stack([t[0] - t[1] - t[2], t[1] - t[0] - t[2], t[2] - t[0] - t[1], t[0] + t[1] + t[2]], -1); b = k.argmax(-1); v = np.sqrt(np.maximum(np.take_along_axis(k, b[..., None], -1)[..., 0] + 1, 1e-12)) / 2; m = 0.25 / v
    a = dict(xy=R[..., 0, 1] + R[..., 1, 0], xz=R[..., 0, 2] + R[..., 2, 0], yz=R[..., 1, 2] + R[..., 2, 1], wx=R[..., 2, 1] - R[..., 1, 2], wy=R[..., 0, 2] - R[..., 2, 0], wz=R[..., 1, 0] - R[..., 0, 1])
    P = [(v, a["xy"] * m, a["xz"] * m, a["wx"] * m), (a["xy"] * m, v, a["yz"] * m, a["wy"] * m), (a["xz"] * m, a["yz"] * m, v, a["wz"] * m), (a["wx"] * m, a["wy"] * m, a["wz"] * m, v)]
    for i in range(4):
        w = b == i
        for c in range(4): q[..., c][w] = np.broadcast_to(P[i][c], b.shape)[w]
    return unit(q)
def mat(q):
    q = unit(np.asarray(q, float)); x, y, z, w = (q[..., i] for i in range(4))
    return np.stack([np.stack([1-2*(y*y+z*z), 2*(x*y-z*w), 2*(x*z+y*w)], -1), np.stack([2*(x*y+z*w), 1-2*(x*x+z*z), 2*(y*z-x*w)], -1), np.stack([2*(x*z-y*w), 2*(y*z+x*w), 1-2*(x*x+y*y)], -1)], -2)
def mix(qa, qb, w):  # quaternions, the short way round
    w = np.asarray(w, float)[..., None]; s = np.where((qa * qb).sum(-1, keepdims=True) < 0, -1.0, 1.0); return unit(qa * (1 - w) + qb * s * w)
def part(R, k):  # that share of a turn
    q = quat(R); q = np.where(q[..., 3:] < 0, -q, q); a = 2 * np.arccos(np.clip(q[..., 3], -1, 1)); return about(np.where(np.linalg.norm(q[..., :3], axis=-1, keepdims=True) > 1e-9, q[..., :3], [1.0, 0, 0]), a * k)
def mean(R):
    q = quat(R); q = np.where((q * q[:1]).sum(-1, keepdims=True) < 0, -q, q); return mat(q.mean(0))
def frame(a, b):  # columns: a, b made square to it, and what is square to both
    a = unit(a); b = unit(b - a * (a * b).sum(-1, keepdims=True)); return np.stack([a, b, np.cross(a, b)], -1)
class Rig:
    def __init__(self, path, neutral, arms=True):
        _, self.bones, self.old = pack.read(path); self.names = [b["name"] for b in self.bones]; self.id = {n: i for i, n in enumerate(self.names)}; self.parent = [b["parent"] for b in self.bones]
        self.R = np.stack([b["model"][:3, :3].T for b in self.bones]); self.P = np.stack([b["model"][3, :3] for b in self.bones])
        if arms: self.new_arms()
        self.off = np.stack([self.R[p].T @ (self.P[i] - self.P[p]) if p >= 0 else self.P[i] for i, p in enumerate(self.parent)]); self.loc = np.stack([self.R[p].T @ self.R[i] if p >= 0 else self.R[i] for i, p in enumerate(self.parent)])
        n = np.load(neutral); self.n = n["neutral"] @ M; I = self.id; self.A = {}
        for b, j in SRC.items():
            if b.startswith("clavicle"):  # only how high the shoulder stands; the joints lie elsewhere in the two bodies
                d, e = self.P[I[TOWARD[b][0]]] - self.P[I[b]], self.n[TOWARD[b][1]] - self.n[j]; self.A[b] = between([d[0], d[1], 0], [e[0], e[1], 0])
            elif b in TOWARD and TOWARD[b][1] is not None: self.A[b] = between(self.P[I[TOWARD[b][0]]] - self.P[I[b]], self.n[TOWARD[b][1]] - self.n[j])
            elif b.startswith("hand"): m = {"l": 14 + 9, "r": 42 + 9}[b[-1]]; self.A[b] = between(self.hand[b[-1]][:, 0], self.n[m] - self.n[j]) if arms else self.A["lowerarm_" + b[-1]]
            else: self.A[b] = np.eye(3)
        for s in "lr":  # flat on the ground in both, only the way they point differs
            d = self.P[I["ball_" + s]] - self.P[I["foot_" + s]]; self.A["foot_" + s] = self.A["ball_" + s] = about([0, 1.0, 0], -np.arctan2(d[0], d[2]))
        self.leg = {s: (np.linalg.norm(self.P[I["calf_" + s]] - self.P[I["thigh_" + s]]), np.linalg.norm(self.P[I["foot_" + s]] - self.P[I["calf_" + s]])) for s in "lr"}
        self.hipmid = (self.P[I["thigh_l"]] + self.P[I["thigh_r"]]) / 2 - self.P[I["pelvis"]]
        self.ankle = self.P[I["foot_l"]][1]; self.ball = self.P[I["ball_l"]][1]
    def new_arms(self):  # The older bones do not run through the arms of the models. These do: the average arm of all eight soldiers. Only the places move.
        I = self.id; self.hand = {}
        for s, x in (("r", 1.0), ("l", -1.0)):
            m = np.array([x, 1, 1]); S = np.array([0.205, 1.41, -0.03]); E = S + 0.285 * unit(np.array([0.5514, -0.8287, -0.0965])); W = E + 0.255 * unit(np.array([0.5391, -0.765, 0.3523])); f = unit(np.array([0.2036, -0.9394, 0.276])); w = unit(np.array([0, 0, 1.0]) - f * f[2]); n = np.cross(f, w)
            for b, p in (("upperarm_", S), ("lowerarm_", E), ("hand_", W)): self.P[I[b + s]] = p * m
            for b, (a, c, d) in dict(index=(0.075, -0.028, 0.034), middle=(0.078, -0.030, 0.010), ring=(0.074, -0.029, -0.014), pinky=(0.066, -0.026, -0.036)).items():
                for k, (u, v) in enumerate(((0, 0), (0.042, 0.011), (0.070, 0.027))): self.P[I[f"{b}_0{k+1}_{s}"]] = (W + f * (a + u) + n * (c + v) + w * d) * m
            for k, (a, c, d) in enumerate(((0.020, 0.010, 0.022), (0.055, 0.018, 0.044), (0.087, 0.028, 0.050))): self.P[I[f"thumb_0{k+1}_{s}"]] = (W + f * a + n * c + w * d) * m
            self.hand[s] = np.stack([f * m, n * m, w * m], -1)  # along the fingers, out of the palm, toward the thumb
    # global turns of all bones and the place of the pelvis -> places of all bones
    def places(self, G, pelvis):
        n = len(pelvis); X = np.zeros((n, len(self.bones), 3))
        for i, p in enumerate(self.parent):
            if self.names[i] == "pelvis": X[:, i] = pelvis
            elif p < 0: X[:, i] = self.P[i]
            else: X[:, i] = X[:, p] + np.einsum("nij,j->ni", G[:, p], self.off[i])
        return X
    def locals(self, G, pelvis):  # what the game stores: place and turn next to the parent
        n = len(pelvis); out = np.zeros((n, len(self.bones), 7))
        for i, p in enumerate(self.parent):
            if p < 0: out[:, i, :3] = self.P[i]; out[:, i, 3:] = quat(G[:, i]); continue
            out[:, i, 3:] = quat(np.einsum("nji,njk->nik", G[:, p], G[:, i])); out[:, i, :3] = np.einsum("nji,nj->ni", G[:, p], pelvis - self.P[p]) if self.names[i] == "pelvis" else self.off[i]
        return out
    def empty(self, n): return np.broadcast_to(np.eye(3), (n, len(self.bones), 3, 3)).copy()
    def follow(self, G, start):  # bones without a movement of their own keep their place next to the parent
        for i, p in enumerate(self.parent):
            if p >= 0 and self.names[i] not in SRC: G[:, i] = G[:, p] @ self.loc[i]
        return G
    def leg_to(self, G, s, H, K, A, axis):  # thigh and shin through these three places; axis: which way the knee's hinge points
        I = self.id; e = np.array([1.0, 0, 0]); t = self.P[I["calf_" + s]] - self.P[I["thigh_" + s]]; c = self.P[I["foot_" + s]] - self.P[I["calf_" + s]]
        G[:, I["thigh_" + s]] = frame(K - H, axis) @ frame(t, e).T @ self.R[I["thigh_" + s]]; G[:, I["calf_" + s]] = frame(A - K, axis) @ frame(c, e).T @ self.R[I["calf_" + s]]
    def knee(self, H, A, s, pole):  # where it is when hip and ankle are there; never quite straight
        a, b = self.leg[s]; d = A - H; l = np.linalg.norm(d, axis=-1, keepdims=True); m = np.clip(l, abs(a - b) + 0.05, 0.992 * (a + b)); u = d / np.maximum(l, 1e-9); A = H + u * m
        x = (a * a - b * b + m * m) / (2 * m); h = np.sqrt(np.maximum(a * a - x * x, 0)); p = pole - u * (pole * u).sum(-1, keepdims=True); return H + u * x + unit(p) * h, A

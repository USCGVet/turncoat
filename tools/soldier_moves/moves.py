import numpy as np, rig
from rig import M, unit, about, between, quat, mat, mix, part, mean, frame
Y, X_, Z = np.array([0, 1.0, 0]), np.array([1.0, 0, 0]), np.array([0, 0, 1.0])
BODY = [0, 1, 2, 3, 4, 6, 11, 12, 13, 14, 39, 40, 41, 42, 67, 68, 69, 70, 72, 73, 74, 75]
D = np.pi / 180
class Take:
    def __init__(self, root, name, take):
        z = np.load(f"{root}/raw/{name}.npz"); self.name, self.take = name, take
        self.P = z["posed_joints"][take].astype(float) @ M; self.G = M @ z["global_rot_mats"][take].astype(float) @ M; self.c = z["foot_contacts"][take].astype(float); self.w = z["smooth_root_pos"][take].astype(float) @ M; self.fps = 30.0; self.n = len(self.P)
        self.G[:, 2] = mat(mix(quat(self.G[:, 1]), quat(self.G[:, 3]), np.full(self.n, 0.5)))  # the generator loses this one of the spine's joints as soon as somebody lies down
    def at(self, f, vel=None, start=0.0):  # between two pictures; vel: taken out of the way they go
        f = np.clip(np.asarray(f, float), 0, self.n - 1.001); a = f.astype(int); w = f - a
        P = self.P[a] * (1 - w)[:, None, None] + self.P[a + 1] * w[:, None, None]
        q = mix(self.q[a], self.q[a + 1], np.broadcast_to(w[:, None], (len(f), 77))); c = self.c[a] * (1 - w)[:, None] + self.c[a + 1] * w[:, None]
        if vel is not None: P = P - (f / self.fps)[:, None, None] * np.array([vel[0], 0, vel[1]])
        return P, q, c
    @property
    def q(self):
        if not hasattr(self, "_q"): self._q = quat(self.G)
        return self._q
def tilt(R):  # yaw to the right, leaning ahead, roll
    f = R @ Z; yaw = np.arctan2(f[..., 0], f[..., 2]); lean = np.arctan2(-f[..., 1], np.hypot(f[..., 0], f[..., 2])); L = about(Y, yaw) @ about(X_, lean); r = np.swapaxes(L, -1, -2) @ R; return yaw, lean, np.arctan2(r[..., 1, 0], r[..., 0, 0])
def turn(yaw=0.0, lean=0.0, roll=0.0): return about(Y, np.asarray(yaw, float)) @ about(X_, np.asarray(lean, float)) @ about(Z, np.asarray(roll, float))
def smooth_ring(v, k):  # over the seam as well
    w = np.hanning(2 * k + 3)[1:-1]; w /= w.sum(); return sum(w[i + k] * np.roll(v, i, 0) for i in range(-k, k + 1))
def find_loop(t, vel, lo, hi, first=6, last=4):  # the stretch that comes back to where it began
    P = t.P[:, BODY] - (np.arange(t.n) / t.fps)[:, None, None] * np.array([vel[0], 0, vel[1]]); F = np.concatenate([P.reshape(t.n, -1), np.gradient(P, axis=0).reshape(t.n, -1) * 2.0], 1); best = None
    for L in range(lo, hi + 1):
        e = ((F[L:] - F[:-L]) ** 2).sum(1); e = np.convolve(e, [0.25, 0.5, 0.25], "same")
        for a in range(first, t.n - 2 * L - last):  # two rounds are needed for a clean seam
            v = e[a] + 0.35 * e[a + 1:a + L].mean()
            if best is None or v < best[0]: best = (v, a, L)
    v, a, L = best; E = [((F[a + k] - F[a:][:t.n - a - k].take(0, 0)) ** 2).sum() for k in (L - 1, L, L + 1)]; d = E[0] - 2 * E[1] + E[2]; fine = L + (0.5 * (E[0] - E[2]) / d if d > 1e-9 else 0.0)
    return a, float(np.clip(fine, L - 0.5, L + 0.5)), np.sqrt(v / len(BODY))
def ring(t, vel, a, L, N, seam=0.45):  # N places evenly over the loop, closed by fading into the round after it
    u = np.arange(N) / N; w = np.clip(1 - u / seam, 0, 1); w = w * w * (3 - 2 * w); P0, q0, c0 = t.at(a + u * L, vel); P1, q1, c1 = t.at(a + u * L + L, vel)
    P1 = P1; k = w[:, None, None]; return P0 * (1 - k) + P1 * k, mix(q0, q1, np.broadcast_to(w[:, None], (N, 77))), c0 * (1 - w[:, None]) + c1 * w[:, None]
class Body:  # one movement on the soldier's skeleton
    def __init__(self, r, P, q, c, ground=None):
        self.r, self.P, self.Q, self.c, self.n = r, P.copy(), mat(q), c, len(P); I = r.id
        self.G = r.empty(self.n)
        for b, j in rig.SRC.items(): self.G[:, I[b]] = self.Q[:, j] @ r.A[b] @ r.R[I[b]]
        toes = [P[c[:, k] > 0.5, j, 1] for j, k in ((70, 1), (75, 4))]; toes = np.concatenate(toes) if sum(map(len, toes)) > 2 else np.array([min(P[:, 70, 1].min(), P[:, 75, 1].min())])
        self.dy = r.ball - (np.median(toes) if ground is None else ground); self.P[..., 1] += self.dy
        self.hip = (self.P[:, 67] + self.P[:, 72]) / 2; self.foot = {s: self.P[:, j].copy() for s, j in (("l", 69), ("r", 74))}; self.kneeat = {s: self.P[:, j].copy() for s, j in (("l", 68), ("r", 73))}
        off = r.off
        self.ballat = {s: self.foot[s] + np.einsum("nij,j->ni", self.G[:, I["foot_" + s]], off[I["ball_" + s]]) for s in "lr"}
    def heel(self, s): return self.foot[s] + np.einsum("nij,j->ni", self.G[:, self.r.id["foot_" + s]], self.r.R[self.r.id["foot_" + s]].T @ np.array([0, -self.r.ankle, -0.055]))
    def on_ground(self, vel, dt, closed=True, high=0.03, quick=None):  # which ball and which heel stands: low, and hardly moving over the ground
        v = np.array([vel[0], 0, vel[1]]); quick = quick if quick is not None else 0.35 + 0.2 * np.linalg.norm(v); r, out = self.r, {}
        for s in "lr":
            ball = self.foot[s] + np.einsum("nij,j->ni", self.G[:, r.id["foot_" + s]], r.off[r.id["ball_" + s]]); got = []
            for p, h in ((ball, r.ball + high), (self.heel(s), high + 0.01)):
                q = (np.roll(p, -1, 0) - np.roll(p, 1, 0)) / (2 * dt) if closed else np.gradient(p, dt, axis=0); w = np.linalg.norm((q + v)[:, [0, 2]], axis=1); on = (p[:, 1] < h) & (w < quick)
                n = len(on); got.append(np.array([on[i] or ((on[i - 1] or not closed and i == 0) and (on[(i + 1) % n] or not closed and i == n - 1)) for i in range(n)]))
            out[s] = got
        return out
    def level(self):  # a run that floats: each foot reaches the ground once in every round
        n = self.n; u = np.arange(n) / n * 2 * np.pi; low = {s: np.minimum(self.foot[s][:, 1] + np.einsum("nij,j->ni", self.G[:, self.r.id["foot_" + s]], self.r.off[self.r.id["ball_" + s]])[:, 1] - self.r.ball, self.heel(s)[:, 1]) for s in "lr"}
        for _ in range(12):
            i, k = low["l"].argmin(), low["r"].argmin(); A = np.array([[1, np.cos(u[i] - u[i])], [1, np.cos(u[k] - u[i])]]); c = np.linalg.lstsq(A, -np.array([low["l"][i], low["r"][k]]), rcond=None)[0]; d = c[0] + c[1] * np.cos(u - u[i])
            for s in "lr": self.foot[s][:, 1] += d; low[s] = low[s] + d
            self.hip[:, 1] += d; self.P[..., 1] += d[:, None]
            if np.abs(d).max() < 1e-3: break
    def slide(self, vel, dt, flags, closed=True):  # how fast what stands on the ground still goes over it (m/s: on average, at most)
        v = np.array([vel[0], 0, vel[1]]); r, S = self.r, []
        for s in "lr":
            G = self.G[:, r.id["foot_" + s]]; toe, heel = flags[s]
            for p, on in ((self.foot[s] + np.einsum("nij,j->ni", G, r.off[r.id["ball_" + s]]), toe), (self.heel(s), heel & ~toe)):
                w = np.linalg.norm(((np.roll(p, -1, 0) - p) / dt + v)[:, [0, 2]], axis=1); two = on & np.roll(on, -1); two[-1] &= closed; S.append(w[two])
        S = np.concatenate(S); return (S.mean(), S.max()) if len(S) else (0.0, 0.0)
    def clear(self, flags, much=0.022, closed=True):  # a foot on its way does not scrape along the ground
        n, r = self.n, self.r
        for s in "lr":
            on = flags[s][0] | flags[s][1]
            if on.all() or not on.any(): continue
            low = np.minimum(self.foot[s][:, 1] + np.einsum("nij,j->ni", self.G[:, r.id["foot_" + s]], r.off[r.id["ball_" + s]])[:, 1] - r.ball, self.heel(s)[:, 1]); first = [i for i in range(n) if not on[i] and (on[i - 1] or not closed and i == 0)]
            for a in first:
                run = []; i = a
                while not on[i % n] and len(run) < n and (closed or i < n): run.append(i % n); i += 1
                k = np.array(run); x = (np.arange(len(k)) + 1) / (len(k) + 1); need = np.maximum(0, much * np.sin(np.pi * x) - low[k]); self.foot[s][k, 1] += np.convolve(np.pad(need, 1, mode="edge"), [0.25, 0.5, 0.25], "valid") * np.minimum(1, 4 * np.minimum(x, 1 - x))
    def plant(self, vel, dt, closed=True):  # what stands on the ground moves back exactly as fast as the soldier goes ahead
        r, n, v = self.r, self.n, -np.array([vel[0], 0, vel[1]]); info = {}; flags = self.on_ground(vel, dt, closed)
        for s, h, b in (("l", 0, 1), ("r", 3, 4)):
            toe, heel = flags[s]; ball = self.foot[s] + np.einsum("nij,j->ni", self.G[:, r.id["foot_" + s]], r.off[r.id["ball_" + s]]); hl = self.heel(s); d = np.zeros((n, 3)); have = np.zeros(n, bool)
            on = toe | heel
            if not on.any() or on.all(): info[s] = (float(on.mean()), 0.0); continue
            start = [i for i in range(n) if on[i] and not on[i - 1]] if closed else [i for i in range(n) if on[i] and (i == 0 or not on[i - 1])]
            err = []
            for a in start:
                run = [];  i = a
                while len(run) < n and on[i % n] and (closed or i < n): run.append(i); i += 1
                if len(run) < 2: continue
                k = np.array(run); t = (k - k[0]) * dt; ix = k % n; T = toe[ix]
                if T.sum() >= 1: base = (ball[ix] - v * t[:, None])[T].mean(0); base[1] = r.ball; want = base + v * t[:, None]; dd = want - ball[ix]; f = np.where(T)[0]
                else: base = (hl[ix] - v * t[:, None]).mean(0); base[1] = max(0.0, base[1] * 0.3); want = base + v * t[:, None]; dd = want - hl[ix]; f = np.arange(len(k))
                if T.any() and not T.all():  # the heel alone: before the toes are down, or after they have left
                    for m in range(len(k)):
                        if T[m]: continue
                        g = f[np.abs(f - m).argmin()]; dd[m] = hl[ix[g]] + dd[g] + v * (t[m] - t[g]) - hl[ix[m]]
                dd = smooth_ends(dd); err.append(np.linalg.norm(dd[:, [0, 2]] , axis=1).max()); d[ix] = dd; have[ix] = True
            if have.any() and not have.all(): d = bridge(d, have, closed)
            self.foot[s] = self.foot[s] + d; info[s] = (float(on.mean()), max(err) if err else 0.0)
        return info
    def ground(self):  # nothing below it
        for s in "lr":
            b = self.foot[s] + np.einsum("nij,j->ni", self.G[:, self.r.id["foot_" + s]], self.r.off[self.r.id["ball_" + s]]); h = self.heel(s); self.foot[s][:, 1] += np.maximum(0, np.maximum(self.r.ball - b[:, 1], -h[:, 1]))
    def legs(self, closed=True, drop=True):
        r, I = self.r, self.r.id; Gp = self.G[:, I["pelvis"]]; hips = {s: r.R[I["pelvis"]].T @ (r.P[I["thigh_" + s]] - r.P[I["pelvis"]]) for s in "lr"}; mid = r.R[I["pelvis"]].T @ r.hipmid; self.pelvis = self.hip - Gp @ mid
        if drop:
            need = np.zeros(self.n)
            for s in "lr":
                H = self.pelvis + Gp @ hips[s]; m = 0.988 * sum(r.leg[s]); d = self.foot[s] - H; need = np.maximum(need, (H[:, 1] - self.foot[s][:, 1]) - np.sqrt(np.maximum(m * m - d[:, 0] ** 2 - d[:, 2] ** 2, 0.01)))
            need = np.maximum(need, 0)
            if closed: need = np.maximum(need, smooth_ring(need, 2)); need = smooth_ring(need, 2)
            self.pelvis[:, 1] -= need; self.low = need.max()
        for s, j, jk, ja in (("l", 67, 68, 69), ("r", 72, 73, 74)):
            H = self.pelvis + Gp @ hips[s]; A = self.foot[s]; u = unit(self.P[:, ja] - self.P[:, j]); pole = self.P[:, jk] - self.P[:, j]; pole = pole - u * (pole * u).sum(-1, keepdims=True); straight = np.linalg.norm(pole, axis=-1, keepdims=True); front = self.G[:, I["foot_" + s]] @ r.R[I["foot_" + s]].T @ Z
            K, A2 = r.knee(H, A, s, unit(pole) * np.minimum(1, straight / 0.05) + front * np.maximum(0, 1 - straight / 0.05)); hinge = self.Q[:, j] @ X_; r.leg_to(self.G, s, H, K, A2, hinge); self.foot[s] = A2
        return self
    def upper(self, yaw, lean, roll=0.0, keep=0.5, look=0.05, headkeep=0.4, shares=(0.35, 0.7), up=None):  # chest and head: how they are held on the whole, and how much of the movement stays
        r, I = self.r, self.r.id; c = self.Q[:, 3]; m = mean(c); _, _, _ = tilt(m); dev = part(c @ m.T, keep); chest = dev @ turn(yaw, lean, roll); p = self.Q[:, 0]; qp, qc = quat(p), quat(chest)
        self.G[:, I["spine_01"]] = mat(mix(qp, qc, np.full(self.n, shares[0]))) @ r.R[I["spine_01"]]; self.G[:, I["spine_02"]] = mat(mix(qp, qc, np.full(self.n, shares[1]))) @ r.R[I["spine_02"]]; self.G[:, I["spine_03"]] = chest @ r.R[I["spine_03"]]
        h = self.Q[:, 6]; mh = mean(h); head = part(h @ mh.T, headkeep) @ turn(0.0, look); self.G[:, I["head"]] = head @ r.R[I["head"]]; self.G[:, I["neck_01"]] = mat(mix(qc, quat(head), np.full(self.n, 0.45))) @ r.R[I["neck_01"]]
        for s, (k, a, f, w) in dict(l=(11, 12, 13, 14), r=(39, 40, 41, 42)).items():  # the arms go along with the chest
            for b, j in (("clavicle_", k), ("upperarm_", a), ("lowerarm_", f), ("hand_", w)): self.G[:, I[b + s]] = chest @ np.swapaxes(c, -1, -2) @ self.Q[:, j] @ r.A[b + s] @ r.R[I[b + s]]
        return self
    def arms(self, closed=False, down=0.12, free=0.42):  # a hand that leans on the ground leans on it, not in it
        r, I = self.r, self.r.id; self.r.follow(self.G, None); X = r.places(self.G, self.pelvis)
        for s, jw, je in (("l", 14, 13), ("r", 42, 41)):
            u, f, h, tip = I["upperarm_" + s], I["lowerarm_" + s], I["hand_" + s], I["middle_03_" + s]; S, E, W = X[:, u], X[:, f], X[:, h]; want = self.P[:, jw].copy(); w = np.clip((free - want[:, 1]) / (free - down), 0, 1); w = (w * w * (3 - 2 * w))[:, None]; want[:, 1] = np.maximum(want[:, 1], 0.05); A = W * (1 - w) + want * w
            Hr = self.G[:, h]; o = np.einsum("nij,j->ni", Hr, r.R[h].T @ (r.P[tip] - r.P[h]) * 1.15); l = np.linalg.norm(o, axis=1); low = np.minimum(A[:, 1] + o[:, 1], 9.0); deep = np.maximum(0.012 - low, 0)  # fingers: laid flat rather than pushed in
            a0 = np.arcsin(np.clip(o[:, 1] / l, -1, 1)); a1 = np.arcsin(np.clip((o[:, 1] + deep) / l, -1, 1)); flat = o * [1, 0, 1]; ax = unit(np.cross(flat, np.array([0, 1.0, 0]))); T = about(ax, a1 - a0); self.G[:, h] = T @ Hr
            a, b = np.linalg.norm(r.P[f] - r.P[u]), np.linalg.norm(r.P[h] - r.P[f]); d = A - S; n = np.linalg.norm(d, axis=1, keepdims=True); m = np.clip(n, abs(a - b) + 0.03, 0.995 * (a + b)); k = d / n; A = S + k * m; x = (a * a - b * b + m * m) / (2 * m); hh = np.sqrt(np.maximum(a * a - x * x, 0)); pole = E - S; pole = unit(pole - k * (pole * k).sum(1, keepdims=True)); K = S + k * x + pole * hh
            for _ in range(6):  # elbows as well
                sink = np.maximum(0.055 - K[:, 1:2], 0); pole = unit(pole + np.array([0, 1.0, 0]) * sink / np.maximum(hh, 0.03)); pole = unit(pole - k * (pole * k).sum(1, keepdims=True)); K = S + k * x + pole * hh
            for i, p, q in ((u, S, K), (f, K, A)):
                c = I[{"u": "lowerarm_", "f": "hand_"}["u" if i == u else "f"] + s]; now = np.einsum("nij,j->ni", self.G[:, i], r.R[i].T @ (r.P[c] - r.P[i])); self.G[:, i] = between(now, q - p) @ self.G[:, i]
        return self
    def done(self): self.r.follow(self.G, None); return self.r.locals(self.G, self.pelvis)
    def places(self): self.r.follow(self.G, None); return self.r.places(self.G, self.pelvis)
def smooth_ends(d): return d
def bridge(d, have, closed):  # from one step to the next
    n = len(d); ix = np.where(have)[0]
    for i in range(n):
        if have[i]: continue
        a = max((k for k in ix if k < i), default=None); b = min((k for k in ix if k > i), default=None)
        if closed: a = a if a is not None else ix[-1] - n; b = b if b is not None else ix[0] + n
        if a is None: d[i] = d[b]; continue
        if b is None: d[i] = d[a]; continue
        x = (i - a) / (b - a); x = x * x * (3 - 2 * x); d[i] = d[a % n] * (1 - x) + d[b % n] * x
    return d
def left_down(P):  # when the left foot is lowest against the right one, as a share of the loop
    h = P[:, 69, 1] - P[:, 74, 1]; u = np.arange(len(h)) / len(h) * 2 * np.pi; return (np.arctan2(-(h * np.sin(u)).sum(), -(h * np.cos(u)).sum()) / (2 * np.pi)) % 1.0

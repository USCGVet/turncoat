# The poses of somebody who does not move: standing, kneeling, lying. Legs and hips are set by hand.
import numpy as np, rig
from moves import *
def set_foot(b, s, at, out, pitch=0.0, toe=0.0):  # ankle there, pointing out by so much (degrees to the right), heel raised by pitch
    r, I = b.r, b.r.id; R = turn(out * D, pitch * D); b.foot[s] = np.broadcast_to(np.array(at, float), (b.n, 3)).copy(); b.G[:, I["foot_" + s]] = R @ r.R[I["foot_" + s]]; b.G[:, I["ball_" + s]] = R @ about(X_, -toe * D) @ r.R[I["ball_" + s]]
def set_hips(b, at, yaw, lean, roll=0.0):
    r, I = b.r, b.r.id; R = turn(yaw * D, lean * D, roll * D); b.Q[:, 0] = R; b.G[:, I["pelvis"]] = R @ r.R[I["pelvis"]]; b.hip = np.broadcast_to(np.array(at, float), (b.n, 3)) + (R @ np.array([0, 0.0, 0]))
def set_knee(b, s, way):  # which way the knee points
    jt, js, ja = (67, 68, 69) if s == "l" else (72, 73, 74); w = unit(np.array(way, float)); b.P[:, jt] = b.hip; b.P[:, ja] = b.foot[s]; b.P[:, js] = (b.hip + b.foot[s]) / 2 + w * 0.2; f = unit(b.foot[s] - b.hip); h = unit(np.cross(np.broadcast_to(w, f.shape), f)); b.Q[:, jt] = np.stack([h, -f, np.cross(h, -f)], -1)
def blank(R, q):  # a body to be filled in
    P = np.zeros((1, 77, 3)); return Body(R, P, q[:1], np.zeros((1, 6)), ground=0.0)

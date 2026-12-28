import json, struct, numpy as np
def load(path):
    b = open(path, "rb").read(); n = struct.unpack_from("<I", b, 12)[0]; js = json.loads(b[20:20+n]); bin_ = b[28+n:]
    T = {5120: np.int8, 5121: np.uint8, 5122: np.int16, 5123: np.uint16, 5125: np.uint32, 5126: np.float32}; C = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}
    def acc(i):
        a = js["accessors"][i]; v = js["bufferViews"][a["bufferView"]]; o = v.get("byteOffset", 0) + a.get("byteOffset", 0); c = C[a["type"]]; t = T[a["componentType"]]; s = v.get("byteStride", 0); w = c * np.dtype(t).itemsize
        if s and s != w: return np.stack([np.frombuffer(bin_, t, c, o + k * s) for k in range(a["count"])])
        return np.frombuffer(bin_, t, a["count"] * c, o).reshape(-1, c)
    return js, acc
def world(js):
    N = js["nodes"]; W = [None] * len(N)
    def loc(n):
        if "matrix" in n: return np.array(n["matrix"], float).reshape(4, 4).T
        m = np.eye(4); q = n.get("rotation", [0, 0, 0, 1]); x, y, z, w = q
        m[:3, :3] = [[1-2*(y*y+z*z), 2*(x*y-z*w), 2*(x*z+y*w)], [2*(x*y+z*w), 1-2*(x*x+z*z), 2*(y*z-x*w)], [2*(x*z-y*w), 2*(y*z+x*w), 1-2*(x*x+y*y)]]
        m[:3, :3] = m[:3, :3] * np.array(n.get("scale", [1, 1, 1])); m[:3, 3] = n.get("translation", [0, 0, 0]); return m
    def go(i, up):
        W[i] = up @ loc(N[i])
        for c in N[i].get("children", []): go(c, W[i])
    for r in js["scenes"][js.get("scene", 0)]["nodes"]: go(r, np.eye(4))
    return W

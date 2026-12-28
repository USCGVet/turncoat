import struct, numpy as np
def read(path):
    b = open(path, "rb").read(); m, v, nb, nc = struct.unpack_from("<4sIII", b, 0); o = 16
    bones = []
    for _ in range(nb):
        n, p = struct.unpack_from("<Hi", b, o); o += 6; name = b[o:o+n].decode(); o += n
        f = np.frombuffer(b, "<f4", 48, o).reshape(3, 4, 4).astype(float); o += 192
        bones.append(dict(name=name, parent=p, local=f[0], model=f[1], inv=f[2]))
    clips = {}
    for _ in range(nc):
        n, fr, fps = struct.unpack_from("<HIf", b, o); o += 10; name = b[o:o+n].decode(); o += n
        clips[name] = (fps, np.frombuffer(b, "<f4", fr * nb * 7, o).reshape(fr, nb, 7).astype(float)); o += fr * nb * 28
    assert o == len(b), (o, len(b))
    return v, bones, clips

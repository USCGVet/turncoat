"""The last step, outside of Blender:  python files.py <gun> <folder of make.py> <folder of the game's weapons> [size of the pictures]
   own_<gun>.glb (near), own_<gun>_far.glb, own_<gun>_color.png, own_<gun>_normal.png, own_<gun>_orm.png (red: open to the light, green: rough, blue: metal)"""
import sys, os, json, struct, numpy as np
from PIL import Image
from scipy import ndimage as nd
name, src, dst = sys.argv[1:4]; SIZE = int(sys.argv[4]) if len(sys.argv) > 4 else 2048; Image.MAX_IMAGE_PIXELS = None
def picture(kind):
    a = np.asarray(Image.open(os.path.join(src, f'{name}_{kind}.png')).convert('RGBA')).astype(np.float32)/255; c, w = a[..., :3], (a[..., 3] > 0.5).astype(np.float32); k = c.shape[0]//SIZE
    if kind == 'colour': c = np.where(c <= 0.04045, c/12.92, ((c+0.055)/1.055)**2.4)
    if kind == 'normal': c = c*2-1
    if k > 1: q = lambda x: x.reshape(SIZE, k, SIZE, k, -1).sum((1, 3)); s = q(w[..., None]); c = q(c*w[..., None])/np.maximum(s, 1e-6); w = (s[..., 0] > 0).astype(np.float32)
    i = nd.distance_transform_edt(w == 0, return_distances=False, return_indices=True); c = c[i[0], i[1]]          # everything between the pieces gets the colour of the nearest one
    if kind == 'colour': c = np.where(c <= 0.0031308, c*12.92, 1.055*np.maximum(c, 1e-9)**(1/2.4)-0.055)
    if kind == 'normal': c = c/np.maximum(np.linalg.norm(c, axis=-1, keepdims=True), 1e-6)*0.5+0.5
    f = f"own_{name}_{dict(colour='color', pack='orm', normal='normal')[kind]}.png"; Image.fromarray(np.round(np.clip(c, 0, 1)*255).astype(np.uint8)).save(os.path.join(dst, f), optimize=False, compress_level=9); return f
files = [picture(k) for k in ('colour', 'normal', 'pack')]; d = np.load(os.path.join(src, name+'.npz')); BONES = ['gun', 'magazine', 'round', 'bolt', 'rest']
def glb(out, groups):
    B = bytearray(); views, accs, prims = [], [], []
    def acc(a, kind, ct, target, ends=False, norm=False):
        while len(B) % 4: B.append(0)
        views.append({k: v for k, v in dict(buffer=0, byteOffset=len(B), byteLength=a.nbytes, target=target).items() if v is not None}); B.extend(a.tobytes()); e = dict(bufferView=len(views)-1, componentType=ct, count=len(a), type=kind)
        if ends: e['min'], e['max'] = a.min(0).tolist(), a.max(0).tolist()
        if norm: e['normalized'] = True
        accs.append(e); return len(accs)-1
    mats = [dict(name='own_gun', pbrMetallicRoughness=dict(baseColorTexture=dict(index=0), metallicRoughnessTexture=dict(index=2), roughnessFactor=1.0, metallicFactor=1.0), normalTexture=dict(index=1), occlusionTexture=dict(index=2)),
            dict(name='own_glass', alphaMode='BLEND', doubleSided=True, pbrMetallicRoughness=dict(baseColorFactor=[0.30, 0.36, 0.36, 0.12], roughnessFactor=0.05, metallicFactor=0.0)), dict(name=str(d['aim']) if 'aim' in d else 'own_mark', pbrMetallicRoughness=dict(baseColorFactor=[1.0, 0.13, 0.04, 1.0], roughnessFactor=0.6, metallicFactor=0.0), emissiveFactor=[1.0, 0.13, 0.04])]
    n = 0
    for g, m in groups:
        if g+'_P' not in d: continue
        P, N, U, b = (d[f'{g}_{k}'] for k in 'PNUB'); P = P*[1, 1, -1]; N = N*[1, 1, -1]                                    # the file is right-handed: z towards the viewer
        if g == 'glass': lo, hi = P.min(0), P.max(0); U = (P[:, :2]-lo[:2])/(hi-lo)[:2]
        r = np.concatenate([np.round(P, 6), np.round(N, 4), np.round(U, 6), b[:, None]], 1).astype(np.float64); r, i = np.unique(r, axis=0, return_inverse=True); i = i.reshape(-1, 3); i = i[(i[:, 0] != i[:, 1]) & (i[:, 1] != i[:, 2]) & (i[:, 0] != i[:, 2])]; i = order(i, len(r)); first = np.full(len(r), -1); seq, at = np.unique(i.ravel(), return_index=True); o = seq[np.argsort(at)]; first[o] = np.arange(len(o)); i = first[i]; r = r[o]
        J = np.zeros((len(r), 4), np.uint8); J[:, 0] = r[:, 8]; W = np.zeros((len(r), 4), np.uint8); W[:, 0] = 255; Nn = r[:, 3:6]/np.maximum(np.linalg.norm(r[:, 3:6], axis=1, keepdims=True), 1e-9)
        prims.append(dict(attributes=dict(POSITION=acc(r[:, :3].astype('<f4'), 'VEC3', 5126, 34962, True), NORMAL=acc(Nn.astype('<f4'), 'VEC3', 5126, 34962), TEXCOORD_0=acc(r[:, 6:8].astype('<f4'), 'VEC2', 5126, 34962), JOINTS_0=acc(J, 'VEC4', 5121, 34962), WEIGHTS_0=acc(W, 'VEC4', 5121, 34962, norm=True)), indices=acc(i.astype('<u2' if len(r) < 65536 else '<u4').reshape(-1, 1), 'SCALAR', 5123 if len(r) < 65536 else 5125, 34963), material=m)); n += len(i)
    ib = np.tile(np.eye(4, dtype='<f4'), (5, 1, 1)); j = dict(asset=dict(version='2.0', generator='own_guns/files.py', copyright='Design, model and pictures: this project'), scene=0, scenes=[dict(nodes=[0, 1])], nodes=[dict(name='own_'+name, mesh=0, skin=0), dict(name='gun', children=[2, 3, 4, 5]), *(dict(name=q) for q in BONES[1:])], meshes=[dict(name='own_'+name, primitives=prims)], skins=[dict(joints=[1, 2, 3, 4, 5], inverseBindMatrices=acc(ib.reshape(5, 16), 'MAT4', 5126, None))], materials=mats, textures=[dict(source=0), dict(source=1), dict(source=2)], images=[dict(uri=f) for f in files], accessors=accs, bufferViews=views, buffers=[dict(byteLength=len(B))])
    while len(B) % 4: B.append(0)
    t = json.dumps(j, separators=(',', ':')).encode(); t += b' '*(-len(t) % 4); open(os.path.join(dst, out), 'wb').write(struct.pack('<III', 0x46546C67, 2, 28+len(t)+len(B))+struct.pack('<II', len(t), 0x4E4F534A)+t+struct.pack('<II', len(B), 0x004E4942)+bytes(B)); print(out, n, 'triangles', accs[prims[0]['attributes']['POSITION']]['count'], 'points', round((28+len(t)+len(B))/1e6, 2), 'MB')
def order(i, n): return i[np.argsort(i.min(1), kind='stable')]
glb(f'own_{name}.glb', [('gun', 0), ('mark', 2), ('glass', 1)]); glb(f'own_{name}_far.glb', [('far', 0)]); print({f: round(os.path.getsize(os.path.join(dst, f))/1e6, 2) for f in files})

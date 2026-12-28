"""Reads the triangles of a .glb into the game's own axes: x right, y up, z ahead (left-handed)."""
import json, struct, numpy as np
def quat_m(q):
    x,y,z,w=q; return np.array([[1-2*(y*y+z*z),2*(x*y-z*w),2*(x*z+y*w)],[2*(x*y+z*w),1-2*(x*x+z*z),2*(y*z-x*w)],[2*(x*z-y*w),2*(y*z+x*w),1-2*(x*x+y*y)]])
def load(p, flip=False, shift=0.0):
    f=open(p,'rb').read(); n=struct.unpack('<I',f[12:16])[0]; j=json.loads(f[20:20+n]); b=f[20+n+8:]
    def acc(k):
        a=j['accessors'][k]; v=j['bufferViews'][a['bufferView']]; o=v.get('byteOffset',0)+a.get('byteOffset',0)
        c={'SCALAR':1,'VEC2':2,'VEC3':3,'VEC4':4}[a['type']]; t={5126:'<f4',5123:'<u2',5125:'<u4',5121:'u1'}[a['componentType']]; e=np.dtype(t).itemsize
        return np.ndarray((a['count'],c),t,b,o,(v.get('byteStride',c*e),e)).copy()
    P,I,N,M,base=[],[],[],[],0
    def visit(k,W):
        nonlocal base
        nd=j['nodes'][k]; L=np.eye(4)
        if 'matrix' in nd: L=np.array(nd['matrix'],float).reshape(4,4).T
        else:
            L[:3,:3]=quat_m(nd.get('rotation',[0,0,0,1]))*np.array(nd.get('scale',[1,1,1])); L[:3,3]=nd.get('translation',[0,0,0])
        W=W@L
        if 'mesh' in nd:
            for q in j['meshes'][nd['mesh']]['primitives']:
                v=acc(q['attributes']['POSITION'])@W[:3,:3].T+W[:3,3]; nn=acc(q['attributes']['NORMAL'])@np.linalg.inv(W[:3,:3]); i=acc(q['indices']).astype(int).ravel().reshape(-1,3)
                P.append(v); N.append(nn); I.append(i[:,[0,2,1]]+base); M.extend([j['materials'][q['material']].get('name','') if 'material' in q else '']*len(i)); base+=len(v)
        for c in nd.get('children',[]): visit(c,W)
    kids={c for nd in j['nodes'] for c in nd.get('children',[])}
    for k in range(len(j['nodes'])):
        if k not in kids: visit(k,np.eye(4))
    P=np.concatenate(P); N=np.concatenate(N); I=np.concatenate(I); P[:,2]*=-1; N[:,2]*=-1; N/=np.linalg.norm(N,axis=1,keepdims=True)+1e-12
    if flip: P[:,2]*=-1; N[:,2]*=-1; I=I[:,[0,2,1]]
    P[:,2]+=shift
    return P,I,N,np.array(M)

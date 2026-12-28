"""How far a point is from a thing, below zero inside it. Inside is what a flood from outside does not reach, so hidden inner walls do not matter."""
import numpy as np, os
BALL=0.0045          # what a ball of this size cannot get into counts as inside: slots and grooves, which a finger does not feel either
from scipy import ndimage as nd
VOX=0.002
class Solid:
    def __init__(s,V,F,cache=None,ball=BALL):
        if cache and os.path.exists(cache):
            d=np.load(cache); s.lo,s.g=d['lo'],d['g'].astype(np.float32); return
        a,b,c=V[F[:,0]],V[F[:,1]],V[F[:,2]]; ar=np.linalg.norm(np.cross(b-a,c-a),axis=1)/2; r=np.random.default_rng(3); k=np.maximum(3,np.ceil(ar/(0.0007**2))).astype(int); i=np.repeat(np.arange(len(F)),k)
        u,v=r.random(len(i)),r.random(len(i)); m=u+v>1; u[m],v[m]=1-u[m],1-v[m]; P=np.concatenate([a[i]+(b-a)[i]*u[:,None]+(c-a)[i]*v[:,None],V])
        s.lo=V.min(0)-0.05; n=np.ceil((V.max(0)+0.05-s.lo)/VOX).astype(int)+1; wall=np.zeros(n,bool); q=np.rint((P-s.lo)/VOX).astype(int); wall[q[:,0],q[:,1],q[:,2]]=True
        free=nd.distance_transform_edt(~wall)*VOX>ball; lab,cnt=nd.label(free); out=nd.distance_transform_edt(lab!=lab[0,0,0])*VOX<=ball; so=nd.distance_transform_edt(out).astype(np.float32); si=nd.distance_transform_edt(~out).astype(np.float32)
        s.g=np.where(out,so,-(si-1.0)).astype(np.float32)*VOX
        if cache: np.savez(cache,lo=s.lo,g=s.g.astype(np.float16))
    def far(s,p):
        q=(np.asarray(p)-s.lo)/VOX; n=np.array(s.g.shape); q=np.clip(q,0.001,n-1.002); i=q.astype(int); f=q-i; o=0
        for dx in (0,1):
            for dy in (0,1):
                for dz in (0,1):
                    o=o+(f[:,0] if dx else 1-f[:,0])*(f[:,1] if dy else 1-f[:,1])*(f[:,2] if dz else 1-f[:,2])*s.g[i[:,0]+dx,i[:,1]+dy,i[:,2]+dz]
        return o
    def look(s,p,e=0.0025):
        o=np.stack([s.far(p+np.eye(3)[k]*e)-s.far(p-np.eye(3)[k]*e) for k in range(3)],-1); return o/(np.linalg.norm(o,axis=1,keepdims=True)+1e-9)

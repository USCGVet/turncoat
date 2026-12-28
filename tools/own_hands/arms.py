"""Both arms as the game moves them: 21 bones each, the hand where the hold wants it, the elbow down and out, the wrist's turn shared out along the forearm"""
import numpy as np, os
from hand import *
h=Hand(1); HEADS={n:h.head[h.ix[n]] for n in h.names}; EL,WR,SH=HEADS['lowerarm'],h.wrist,HEADS['upperarm']; UP,FO=unit(EL-SH),unit(WR-EL); L1,L2=np.linalg.norm(EL-SH),np.linalg.norm(WR-EL); HINGE=unit(np.cross(UP,FO))
NAMES=['upperarm','lowerarm','fore_1','fore_2','fore_3','hand']+h.fingers
for k in (1,2,3): HEADS[f'fore_{k}']=EL+(WR-EL)*k/3
PAR={'upperarm':None,'lowerarm':'upperarm','fore_1':'lowerarm','fore_2':'lowerarm','fore_3':'lowerarm','hand':'lowerarm',**{n:h.par[n] for n in h.fingers}}
M=np.diag([-1.0,1,1])
def weights(V,W,names):
    """the forearm's share goes to the two bones nearest along it"""
    names=[str(n) for n in names]; o=np.zeros((len(V),21)); t=np.clip((V-EL)@FO/L2,0,1)*3; i=np.minimum(t.astype(int),2); f=t-i
    for k,n in enumerate(names):
        if n=='lowerarm':
            for a,b in ((i,1-f),(i+1,f)): o[np.arange(len(V)),1+a]+=W[:,k]*b
        else: o[:,NAMES.index(n)]+=W[:,k]
    keep=np.argsort(-o,1)[:,:4]; q=np.zeros_like(o); np.put_along_axis(q,keep,np.take_along_axis(o,keep,1),1); return q/np.maximum(q.sum(1,keepdims=True),1e-9)
def frame(a,b): a=unit(a); b=unit(b-a*b.dot(a)); return np.stack([a,b,np.cross(a,b)],1)
def pose(right,Rh,w,T,shoulder,pole):
    """Rh, w: turn of the hand from rest and place of the wrist, for the arm that is meant (not mirrored). Returns turn and place of every bone"""
    m=M if right else np.eye(3); Rh=m@Rh@m; w=m@w; S=m@np.asarray(shoulder,float); pl=m@np.asarray(pole,float)      # everything as if it were the left one
    d=w-S; l=np.linalg.norm(d); most=(L1+L2)*0.985
    if l>most: S=w-d/l*most; d=w-S; l=most
    l=max(l,0.12); a=unit(d); x=(L1*L1-L2*L2+l*l)/(2*l); y=np.sqrt(max(L1*L1-x*x,1e-8)); out=unit(pl-a*pl.dot(a)); E=S+a*x+out*y; u,f=unit(E-S),unit(w-E); hg=unit(np.cross(u,f)); R={},{}
    R,P={},{}; R['upperarm']=frame(u,hg)@frame(UP,HINGE).T; P['upperarm']=S; R['lowerarm']=frame(f,hg)@frame(FO,HINGE).T; P['lowerarm']=E
    # how far the hand is turned about the forearm
    q=R['lowerarm'].T@Rh; v=np.array([q[2,1]-q[1,2],q[0,2]-q[2,0],q[1,0]-q[0,1]]); tw=2*np.arctan2(v@FO,1+np.trace(q)) if 1+np.trace(q)>1e-6 else np.pi; tw=(tw+np.pi)%(2*np.pi)-np.pi
    for k in (1,2,3): R[f'fore_{k}']=R['lowerarm']@rot(FO,tw*k/3); P[f'fore_{k}']=E+(w-E)*k/3
    R['hand'],P['hand']=Rh,w
    for n in h.fingers: p=PAR[n]; P[n]=P[p]+R[p]@(HEADS[n]-HEADS[p]); R[n]=R[p]@T.get(n,np.eye(3))
    return {n:m@R[n]@m for n in NAMES},{n:m@P[n] for n in NAMES},np.degrees(tw),np.linalg.norm(S-m@np.asarray(shoulder,float))
def skin(right,RP,V,W):
    R,P=RP[:2]; m=M if right else np.eye(3); o=np.zeros_like(V); V=V@m
    for k,n in enumerate(NAMES):
        i=np.where(W[:,k]>1e-5)[0]; o[i]+=W[i,k,None]*((V[i]-m@HEADS[n])@R[n].T+P[n])
    return o

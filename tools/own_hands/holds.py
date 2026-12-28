"""All the ways the hands hold the five guns. python holds.py <tree> <gun> [hold ...]  -> hold_<gun>_<hold>.npz and pictures"""
import numpy as np,sys,time,os; from hand import *; from grip import *; from solid import Solid,BALL; from glbio import load
GUN=('assault','support','antitank','sniper','medic','pistol','launcher')
FIST=dict(start=dict(index=(25,20,10,4),middle=(25,20,10,1),ring=(25,20,10,-3),pinky=(25,20,10,-8),thumb=(-5,12,0,0,0)),limits=dict(index=(90,105,65,4),middle=(90,105,65,1),ring=(90,105,65,-3),pinky=(90,105,65,-8),thumb=(45,12,0,55,55)))
def cl(**k):
    o=dict(start=dict(FIST['start']),limits=dict(FIST['limits']))
    for f,(a,b) in k.items(): o['start'][f]=a; o['limits'][f]=b
    return o
TRIG=dict(index=((-6,0,0,6),(50,75,40,6)))
TRIGGER=(0,-0.020,0.0465); TRIGGERS={'pistol':(0,-0.0065,0.0372)}
THUMB={'grip':((0.0,-0.25,1.0)),'front':None,'mag':None}; THUMBS={('pistol','grip'):(0.0,0.10,1.0),('pistol','front'):(0.0,0.05,1.0),('launcher','front'):(0.5,-0.25,0.8)}
# hand, ahead, side (towards the thumb), spot of the hand, where it goes, the rest
GRIP=('r',(0.18,-0.02,1.0),(0,1.0,0.22),'web',(0.000,-0.016,-0.041),dict(free=(6,8,10),give=(0.012,0.005,0.006)),cl(**TRIG))
def below(x,y,z,**k): return ('l',(0.82,0.05,0.57),(-0.57,0.0,0.82),'palm',(x,y,z),dict(free=(12,16,14),give=(0.012,0.008,0.02),**k),cl())      # the gun lies in it
def beside(x,y,z,**k): return ('l',(0.52,0.10,0.85),(-0.45,0.86,0.20),'crease',(x,y,z),dict(free=(12,16,14),give=(0.010,0.010,0.014),back=0.01,**k),cl())  # from the left and from below, thumb ahead
def magazine(x,y,z): return ('l',(0.18,0.10,0.98),(0.0,0.96,-0.20),'crease',(x,y,z),dict(free=(12,14,12),give=(0.010,0.012,0.012),back=0.01),cl())
H={
 'assault':{'grip':GRIP,'front':below(-0.004,0.010,0.290),'mag':magazine(-0.015,-0.125,0.122)},
 'support':{'grip':GRIP,'front':below(0.002,0.003,0.318),'mag':magazine(-0.0155,-0.130,0.126)},
 'antitank':{'grip':GRIP,'front':below(-0.004,0.004,0.246),'mag':magazine(-0.015,-0.125,0.122)},
 'sniper':{'grip':GRIP,'front':below(0.002,0.006,0.330),'mag':magazine(-0.0175,-0.108,0.120)},
 'medic':{'grip':GRIP,'front':below(0.002,0.009,0.292),'mag':magazine(-0.0155,-0.125,0.128)},
 # both hands on it: the left one lies on the free side of the grip and over the fingers of the right one
 'pistol':{'grip':('r',(0.45,0.12,1.0),(-0.10,1.0,0.22),'web',(0.006,-0.006,-0.046),dict(free=(4,4,5),give=(0.003,0.003,0.004)),cl(**TRIG)),'front':('l',(0.35,-0.40,0.85),(0.0,0.90,0.42),'palm',(-0.026,-0.045,-0.012),dict(free=(6,6,8),give=(0.006,0.008,0.010)),cl()),
           'mag':('l',(0.55,0.05,0.83),(-0.80,0.10,0.55),'palm',(-0.004,-0.092,-0.036),dict(free=(6,6,8),give=(0.006,0.004,0.008)),cl())},
 'launcher':{'grip':GRIP,'front':('l',(0.42,0.05,1.0),(0.05,1.0,0.10),'web',(-0.004,-0.012,0.146),dict(free=(6,6,6),give=(0.004,0.004,0.005)),cl()),'mag':below(-0.006,0.004,0.476)},
}
MIR=np.array([-1.0,1,1])
if os.path.exists(os.path.join(HERE,'best.json')):              # what search.py found
    import json
    for _t,_b in json.load(open(os.path.join(HERE,'best.json'))).items():
        for _g in ([x for x in GUN if x!='pistol'] if _t=='grip' else [_t.split(':')[0]]):
            _k=_t.split(':')[-1]; _h=H[_g][_k]; _give=(0.003,0.003,0.004) if _k=='grip' or _g=='launcher' else (0.006,0.006,0.010); H[_g][_k]=(_h[0],tuple(_b['ahead']),tuple(_b['side']),_b['spot'],tuple(_b['at']),dict(_h[5],free=(4,4,5),give=_give),_h[6])
def spots(h):
    p=lambda n: h.head[h.ix[n]]; c=h.wrist+h.ahead*0.062; k=np.where((h.N@h.palm)>0.5)[0]; j=k[np.argmin(np.linalg.norm((h.V[k]-c)-np.outer((h.V[k]-c)@h.palm,h.palm),axis=1))]
    # the skin between thumb and forefinger: the point of the web nearest to the wrist on the thumb's side
    e=p('index_01')*0.5+p('thumb_02')*0.5; w=np.where(h.W[:,h.ix['hand']]+h.W[:,h.ix['thumb_01']]>0.6)[0]; g=(h.V[w]-e); s=g@h.side; near=np.linalg.norm(g-np.outer(s,h.side),axis=1)<0.006; web=h.V[w[near]][np.argmax(s[near])]
    c=h.wrist+h.ahead*0.084; i=k[np.argmin(np.linalg.norm((h.V[k]-c)-np.outer((h.V[k]-c)@h.palm,h.palm),axis=1))]
    return dict(palm=h.V[j],web=web,crease=h.V[i])
def two_handed(P,I):
    """the pistol with the right hand already on it: that is what the left one finds"""
    h=Hand(1); s,R,w,a=hold(h,'pistol','grip'); v=h.skin(h.pose(h.bend(**a),(R,w)))*MIR; F=h.F[:,[0,2,1]]; e=np.sort(np.concatenate([F[:,[0,1]],F[:,[1,2]],F[:,[2,0]]]),1); u,n=np.unique(e,axis=0,return_counts=True); rim=u[n==1]
    par={}                                                         # its open end gets a lid
    def top(x):
        while par.get(x,x)!=x: x=par[x]
        return x
    for x,y in rim: par[top(x)]=top(y)
    G={}
    for x,y in rim: G.setdefault(top(x),[]).append((x,y))
    V=[v]; L=[F]; k=len(v)
    for q in G.values(): q=np.array(q); V.append(v[np.unique(q)].mean(0)[None]); L.append(np.stack([q[:,0],q[:,1],np.full(len(q),k)],1)); k+=1
    V=np.concatenate(V); L=np.concatenate(L); return np.concatenate([P,V]),np.concatenate([I,L+len(P)])
def solid(g,k,P=None,I=None):
    if g=='pistol' and k=='front':
        if P is not None: P,I=two_handed(P,I)
        return Solid(P,I,os.path.join(HERE,'solid2_pistol.npz'),0.0030)
    return Solid(P,I,os.path.join(HERE,f"solid{'g' if k=='grip' else ''}_{g}.npz"),0.0022 if k=='grip' else BALL)     # round the grip every corner counts
def solve(tree,g,k,quiet=False):
    here=os.path.dirname(os.path.abspath(__file__)); P,I,N,M=load(tree+f'/assets/models/weapons/own_{g}.glb'); I=I[~np.isin(M,('own_glass','own_mark','own_dot'))]; so=solid(g,k,P,I); h=Hand(1); side,ah,sd,spot,at,pl,cl_=H[g][k]; ah,sd,at=(np.array(x,float) for x in (ah,sd,at)); th=so
    if side=='r':
        class M_:                      # the right hand is the left one at the gun's mirror picture
            far=staticmethod(lambda p: so.far(p*MIR)); look=staticmethod(lambda p,e=0.0025: so.look(p*MIR,e)*MIR)
        th=M_; ah,sd,at=ah*MIR,sd*MIR,at*MIR
    f=Fit(th,h); sp=spots(h); t0=time.time(); R,w,c=place(f,turn_to(ah,sd,h),at,sp[spot],quiet=quiet,**pl); a,t=f.close((R,w),only=F5[1:],**cl_)
    if k=='grip':
        # the three lower fingers pass under the guard: the sideways turn with which they get farthest round the grip
        best=None
        for q in (3,-1,-4,-8,-11):
            st={x:tuple(v) for x,v in cl_['start'].items()}; li={x:tuple(v) for x,v in cl_['limits'].items()}
            for x,e,up in (('middle',0,14),('ring',-1,14),('pinky',-3,14)): st[x]=(up,12,6,q+e); li[x]=(90,105,65,q+e)
            b_,tb=f.close((R,w),st,li,only=('middle','ring','pinky')); pts=0.0
            for x,wt in (('middle',1.3),('ring',1.0),('pinky',0.8)): pts+=wt*(0.5*min(b_[x][0],70)+min(b_[x][1],85))-abs(q)*0.2
            if best is None or pts>best[0]: best=(pts,b_,tb,q)
        for x in ('middle','ring','pinky'): a[x]=best[1][x]
        if not quiet: print('   lower fingers %d degrees down, %.0f round'%(-best[3],best[0]))
        a['index'],d_,dp=point(f,(R,w),np.array(TRIGGERS.get(g,TRIGGER))*(MIR if side=='r' else 1)); t={**t,'index3':True}
        if not quiet: print('   the pad lies %.0f mm from the trigger, deepest %.1f mm'%(d_*1000,dp*1000))
    al=THUMBS.get((g,k),THUMB[k]); a['thumb'],tc=lay_thumb(f,(R,w),along=None if al is None else np.array(al)*(MIR if side=='r' else 1))
    v=h.skin(h.pose(h.bend(**a),(R,w))); d=th.far(v[f.allv])-GLOVE
    if not quiet: print(g,k,'%.1f s'%(time.time()-t0),{x:y.round(0).astype(int).tolist() for x,y in a.items()},'touch',''.join(sorted(x[0]+x[-1]+' ' for x in t)),'deepest %.1f mm, %d of %d deeper than 2 mm'%(d.min()*1000,(d<-0.002).sum(),len(d)))
    np.savez(os.path.join(here,f'hold_{g}_{k}.npz'),R=R,w=w,side=side,**{'a_'+x:y for x,y in a.items()}); return P,I
def hold(h,g,k):
    d=np.load(os.path.join(os.path.dirname(os.path.abspath(__file__)),f'hold_{g}_{k}.npz')); a={x[2:]:d[x] for x in d.files if x.startswith('a_')}; return str(d['side']),d['R'],d['w'],a
def shape(h,g,k):
    s,R,w,a=hold(h,g,k); v=h.skin(h.pose(h.bend(**a),(R,w))); F=h.F
    if s=='r': v=v*MIR; F=F[:,[0,2,1]]
    return v,F[np.isin(F,h.hv).all(1)]
if __name__=='__main__':
    from draw import draw
    tree,g=sys.argv[1:3]; ks=sys.argv[3:] or list(H[g]); h=Hand(1); parts=[]
    for k in ks:
        P,I=solve(tree,g,k); v,F=shape(h,g,k); q=np.array(H[g][k][4],float); s=0.42 if k!='grip' else 0.36; col=(0.62,0.52,0.38)
        draw([(P,I,(0.30,0.31,0.33)),(v,F,col)],[[1.2,q[1],q[2]+0.02,0,q[1],q[2]+0.02,-s],[-1.2,q[1],q[2]+0.02,0,q[1],q[2]+0.02,-s],[0.02,q[1]-1.2,q[2]+0.02,0.02,q[1],q[2]+0.021,-s],[-0.45,q[1]+0.28,q[2]-0.42,0,q[1],q[2]+0.02,34]],f'h_{g}_{k}.jpg',480,400,4)

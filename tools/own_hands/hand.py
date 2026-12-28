"""The left arm of the free human model in the game's axes (x right, y up, z ahead), with joints that turn about axes of their own."""
import numpy as np, os
HERE=os.path.dirname(os.path.abspath(__file__))
def unit(v): return v/(np.linalg.norm(v,axis=-1,keepdims=True)+1e-12)
def rot(axis,ang):
    a=unit(np.asarray(axis,float)); c,s=np.cos(ang),np.sin(ang); x,y,z=a
    return np.array([[c+x*x*(1-c),x*y*(1-c)-z*s,x*z*(1-c)+y*s],[y*x*(1-c)+z*s,c+y*y*(1-c),y*z*(1-c)-x*s],[z*x*(1-c)-y*s,z*y*(1-c)+x*s,c+z*z*(1-c)]])
E=lambda p: np.stack([-p[...,0],p[...,2],-p[...,1]],-1)          # the model faces -y in Blender
F5=('thumb','index','middle','ring','pinky')
class Hand:
    def __init__(s,lv=2):
        d=np.load(os.path.join(HERE,'arm_raw.npz')); s.V=E(d[f'V{lv}']); s.N=E(d[f'N{lv}']); q=d[f'Q{lv}']; s.Q=q[:,::-1]; s.W=d[f'W{lv}']; s.W=s.W/np.maximum(s.W.sum(1,keepdims=True),1e-9)
        s.names=[str(n)[:-2] for n in d['names']]; s.head=E(d['head']); s.tail=E(d['tail']); s.ix={n:k for k,n in enumerate(s.names)}
        s.F=np.concatenate([s.Q[:,[0,1,2]],s.Q[:,[0,2,3]]])
        p=lambda n: s.head[s.ix[n]]
        s.wrist=p('hand'); s.ahead=unit(p('middle_01')-s.wrist); side=p('index_01')-p('pinky_01'); s.side=unit(side-s.ahead*side.dot(s.ahead))   # towards the thumb
        s.palm=unit(np.cross(s.ahead,s.side))                                                                                                      # out of the palm, sign below
        # the thumb's side of the palm tells which way the palm looks: fingers are bent a little towards it
        bent=sum(np.cross(np.cross(p(f+'_02')-p(f+'_01'),s.tail[s.ix[f+'_03']]-p(f+'_02')),p(f+'_02')-p(f+'_01')) for f in F5[1:])
        if bent.dot(s.palm)<0: s.palm=-s.palm
        s.axis={}
        for f in F5[1:]:
            for k in ('01','02','03'):
                n=f'{f}_{k}'; dr=unit(s.tail[s.ix[n]]-p(n)); s.axis[n]=unit(np.cross(dr,s.palm))      # a turn by a positive angle takes dr towards the palm
        # the thumb: its pad looks across the palm
        t=[p('thumb_01'),p('thumb_02'),p('thumb_03'),s.tail[s.ix['thumb_03']]]
        for k,n in enumerate(('thumb_01','thumb_02','thumb_03')):
            dr=unit(t[k+1]-t[k]); to=p('pinky_01')*0.5+p('ring_02')*0.5+s.palm*0.02-t[k]; to=unit(to-dr*to.dot(dr)); s.axis[n]=unit(np.cross(dr,to))
        s.par={}
        for f in F5:
            s.par[f+'_01']='hand'; s.par[f+'_02']=f+'_01'; s.par[f+'_03']=f+'_02'
        s.fingers=[f'{f}_{k}' for f in F5 for k in ('01','02','03')]
        s.hv=np.where(s.W[:,[s.ix['hand']]+[s.ix[n] for n in s.fingers]].sum(1)>0.02)[0]
    def pose(s,turns,hand=(np.eye(3),None),fore=None):
        """turns: joint -> 3x3 about its rest axes; hand: (turn, place of the wrist). Returns turn and place of every joint"""
        R,P={},{}; R['hand']=np.asarray(hand[0]); P['hand']=s.wrist if hand[1] is None else np.asarray(hand[1])
        for n in s.fingers:
            q=s.par[n]; P[n]=P[q]+R[q]@(s.head[s.ix[n]]-s.head[s.ix[q]]); R[n]=R[q]@turns.get(n,np.eye(3))
        R['lowerarm']=R['upperarm']=R['hand'] if fore is None else fore; P['lowerarm']=P['hand']+R['lowerarm']@(s.head[s.ix['lowerarm']]-s.wrist); P['upperarm']=P['lowerarm']+R['upperarm']@(s.head[s.ix['upperarm']]-s.head[s.ix['lowerarm']])
        return R,P
    def skin(s,RP,V=None,W=None,names=None):
        R,P=RP; V=s.V if V is None else V; W=s.W if W is None else W; names=s.names if names is None else names; o=np.zeros_like(V)
        for k,n in enumerate(names):
            w=W[:,k]; i=np.where(w>1e-5)[0]
            if len(i): o[i]+=w[i,None]*((V[i]-s.head[s.ix[n]])@R[n].T+P[n])
        return o
    def bend(s,**a):
        """index=(knuckle, middle, tip, sideways) in degrees, thumb=(root bend, root away from the palm, root roll, middle, tip)"""
        T={}
        for f,v in a.items():
            v=np.radians(np.asarray(v,float))
            if f=='thumb':
                p=lambda n: s.head[s.ix[n]]; dr=unit(p('thumb_02')-p('thumb_01')); ax=s.axis['thumb_01']; away=np.cross(dr,ax)
                T['thumb_01']=rot(ax,v[0])@rot(away,v[1])@rot(dr,v[2]); T['thumb_02']=rot(s.axis['thumb_02'],v[3]); T['thumb_03']=rot(s.axis['thumb_03'],v[4])
            else:
                T[f+'_01']=rot(s.palm,v[3] if len(v)>3 else 0.0)@rot(s.axis[f+'_01'],v[0]); T[f+'_02']=rot(s.axis[f+'_02'],v[1]); T[f+'_03']=rot(s.axis[f+'_03'],v[2])
        return T

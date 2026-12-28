"""Lets the hand close around a thing: the wrist finds its seat by touch, every finger bends until it feels something."""
import numpy as np
from hand import *
GLOVE=0.0022
def turn_to(ahead,side,h):
    """the turn that lays the hand's own directions into these"""
    a=unit(np.asarray(ahead,float)); s_=np.asarray(side,float); s_=unit(s_-a*s_.dot(a)); A=np.stack([h.ahead,h.side,np.cross(h.ahead,h.side)],1); B=np.stack([a,s_,np.cross(a,s_)],1); return B@A.T
def small(w):
    t=np.linalg.norm(w); return np.eye(3) if t<1e-9 else rot(w/t,t)
class Fit:
    def __init__(s,thing,h=None):
        s.h=h or Hand(1); s.t=thing; h=s.h; ix=h.ix; W=h.W; s.link={}
        for n in h.fingers:
            f=n[:-3]; v=np.where(W[:,ix[n]]>0.55)[0]; look=h.palm if f!='thumb' else unit(np.cross(h.axis[n],unit(h.tail[ix[n]]-h.head[ix[n]]))); s.link[n]=v[(h.N[v]@look)>0.0]
        pv=np.where(W[:,ix['hand']]+W[:,[ix[f+'_01'] for f in F5[1:]]].sum(1)*0.7+W[:,ix['thumb_01']]*0.8>0.55)[0]; pv=pv[(h.N[pv]@h.palm)>0.1]; a=(h.V[pv]-h.wrist)@h.ahead; s.palmv=pv[(a>0.005)&(a<0.125)]
        hv=h.hv; s.allv=hv[((h.V[hv]-h.wrist)@h.ahead)>-0.03]
        # what must stay outside while the open hand comes near: everything but the thumb's own two ends
        op=h.skin(h.pose(h.bend(index=(-8,-4,-4,4),middle=(-8,-4,-4,1),ring=(-8,-4,-4,-3),pinky=(-8,-4,-4,-8),thumb=(0,10,0,0,0)))); so=hv[W[hv][:,[ix['thumb_02'],ix['thumb_03']]].sum(1)<0.3]; so=so[((h.V[so]-h.wrist)@h.ahead)>-0.05][::3]; s.open=op[so]
        f=np.where(W[:,ix['lowerarm']]>0.6)[0]; fa=(h.V[f]-h.wrist)@h.ahead; s.fore=f[fa>-0.16][::4]
    def links(s,n,R,P):
        h=s.h; v=s.link[n]; return (h.V[v]-h.head[h.ix[n]])@R[n].T+P[n]
    def feel(s,n,R,P):
        d=s.t.far(s.links(n,R,P)); k=min(4,len(d)-1); return np.partition(d,k)[k]
    def close(s,hand,start,limits,speed={},step=2.0,only=None):
        """start: finger -> angles it begins with; limits: finger -> angles it never passes. A joint stops when what it carries touches"""
        h=s.h; ang={f:np.array(start[f],float) for f in F5}; touch={}
        for f in F5:
            if only and f not in only or limits.get(f) is None: continue
            lim=np.array(limits[f],float); j=[0,1,2] if f!='thumb' else [0,3,4]; sp=np.array(speed.get(f,(1.0,1.1,0.65))); free=[True]*3
            def clear():
                R,P=h.pose(h.bend(**{f:ang[f]}),hand); return min(s.feel(f'{f}_0{m+1}',R,P) for m in range(3))>=GLOVE
            # begins inside something: opens until it is free
            for back in range(9):
                if clear(): break
                if f=='thumb': ang[f][0]-=5; ang[f][1]+=3
                else:
                    ang[f][0]-=6; ang[f][1]=max(-5,ang[f][1]-8); ang[f][2]=max(-5,ang[f][2]-8)
            for it in range(90):
                go=False
                for k in range(3):
                    if not free[k] or abs(ang[f][j[k]]-lim[j[k]])<1e-6: continue
                    was=ang[f][j[k]]; dr=np.sign(lim[j[k]]-was); ang[f][j[k]]=was+dr*min(step*sp[k],abs(lim[j[k]]-was)); R,P=h.pose(h.bend(**{f:ang[f]}),hand)
                    if min(s.feel(f'{f}_0{m+1}',R,P) for m in range(k,3))<GLOVE:
                        # the part itself touches: this joint is done, and those before it; a part further out touches: only this one waits
                        ang[f][j[k]]=was; hit=[m for m in range(k,3) if s.feel(f'{f}_0{m+1}',R,P)<GLOVE]
                        for m in range(k+1): free[m]=False
                        for m in hit: touch[f'{f}{m+1}']=True
                    else: go=True
                if not go: break
        # a finger that finds nothing does as the one next to it does
        for f,n in (('ring','middle'),('pinky','ring'),('middle','ring')):
            if limits.get(f) is not None and not any(k.startswith(f) for k in touch) and any(k.startswith(n) for k in touch): ang[f][:3]=ang[n][:3]+np.array([4,4,2])
        return ang,touch
def lay_thumb(fit,hand,like=(8,8,0,14,14),room=(30,16,25,25,28),tries=420,seed=0,along=None):
    """The thumb lies down on the thing: near it with its pad, never inside, bent as thumbs like it. along: which way it should point, if that matters"""
    h=fit.h; ix=h.ix; W=h.W; v=np.where(W[:,[ix['thumb_01'],ix['thumb_02'],ix['thumb_03']]].sum(1)>0.5)[0]; m=[np.where(W[v,ix[n]]>0.5)[0] for n in ('thumb_02','thumb_03')]
    pad=[k[(h.N[v[k]]@unit(np.cross(h.axis[n],unit(h.tail[ix[n]]-h.head[ix[n]]))))>0.3] for k,n in zip(m,('thumb_02','thumb_03'))]; V,WW=h.V[v],W[v]; like,room=np.array(like,float),np.array(room,float)
    lo,hi=np.array([-35,-10,-35,-8,-10.0]),np.array([55,35,35,62,70.0]); al=None if along is None else unit(np.asarray(along,float))
    def cost(x):
        a=np.clip(like+x*room,lo,hi); RP=h.pose(h.bend(thumb=a),hand); d=fit.t.far(h.skin(RP,V,WW))-GLOVE; c=np.mean(np.minimum(np.maximum(0,-d-0.0004),0.01)**2)*9e5-0.9*np.exp(-(np.maximum(d[pad[0]],0)/0.006)**2).mean()-1.3*np.exp(-(np.maximum(d[pad[1]],0)/0.005)**2).mean()+0.09*np.sum(x**2)
        if al is not None: c-=0.8*float(unit(RP[0]['thumb_03']@(h.tail[ix['thumb_03']]-h.head[ix['thumb_02']]))@al)
        return c,a
    r=np.random.default_rng(seed); out=[]
    for go in range(3):
        b=r.normal(size=5)*0.4*(go>0); bc=cost(b)[0]; sg=0.5
        for _ in range(tries//3):
            x=b+r.normal(size=5)*sg; c=cost(x)[0]
            if c<bc: b,bc,sg=x,c,min(0.6,sg*1.3)
            else: sg=max(0.03,sg*0.97)
        out.append((bc,b))
    bc,b=min(out,key=lambda t:t[0]); return cost(b)[1],bc
def reach(fit,hand,start,limits,to,sides=range(-8,27,3)):
    """the forefinger looks for the trigger: the sideways turn that brings its last two parts nearest"""
    best=None
    for q in sides:
        a={**start,'index':(*start['index'][:3],q)}; l={**limits,'index':(*limits['index'][:3],q)}; g,t=fit.close(hand,a,l,only=('index',)); R,P=fit.h.pose(fit.h.bend(index=g['index']),hand)
        d=min(np.linalg.norm(fit.links(n,R,P)-to,axis=1).min()+e for n,e in (('index_03',0.0),('index_02',0.006)))
        if best is None or d<best[0]: best=(d,g['index'],q)
    return best
def place(fit,R0,at,spot,free=(18,18,18),give=(0.02,0.02,0.02),tries=700,seeds=(0,1,2),prior=1.0,quiet=True,back=None,arm=None):
    """The hand looks for its seat. R0: turn to start from; at: where the spot (a place in the hand, rest pose) wants to be; free: degrees, give: metres it may stray per axis of the thing"""
    h=fit.h; V=h.V; pv=fit.palmv; NP=h.N[pv]; so=fit.open; free=np.array(free,float); give=np.array(give,float); spot=np.asarray(spot); at=np.asarray(at,float)
    def cost(x,full=False):
        R=small(np.radians(x[:3]*free))@R0; w=at+x[3:]*give-R@(spot-h.wrist); q=(V[pv]-h.wrist)@R.T+w; d=fit.t.far(q)-GLOVE; near=d<0.012; face=np.zeros(len(d))
        if near.any(): face[near]=(fit.t.look(q[near])*(NP[near]@R.T)).sum(1)<-0.25
        c=-3.0*(np.exp(-(np.maximum(d,0)/0.006)**2)*face).mean(); e=fit.t.far((so-h.wrist)@R.T+w)-GLOVE; c+=np.mean(np.minimum(np.maximum(0,-e-0.0005),0.012)**2)*8.0e5+prior*0.12*np.sum(x**2)
        return (c,R,w) if full else c
    res=[]
    for sd in seeds:
        r=np.random.default_rng(sd); best=np.zeros(6); off=-(R0@h.palm)*(0.02 if back is None else back); best[3:]=np.clip(off/np.maximum(give,1e-6),-1.5,1.5); bc=cost(best); sg=0.5
        for it in range(tries):
            x=np.clip(best+r.normal(size=6)*sg,-1.6,1.6); c=cost(x)
            if c<bc: best,bc,sg=x,c,min(0.7,sg*1.3)
            else: sg=max(0.02,sg*0.98)
        res.append((bc,best))
    bc,best=min(res,key=lambda t:t[0]); c,R,w=cost(best,True)
    if not quiet: print('  seat %.3f (%s)'%(c,' '.join('%.2f'%t[0] for t in res)),'strayed',np.round(best,2))
    return R,w,c

def point(fit,hand,to,like=(24,38,22,5),room=(26,30,20,10),tries=900,seeds=(0,1,2,3),front=(0,0,1.0),start=None):
    """The forefinger's pad lies on the trigger: before it, never inside anything, bent as a finger likes to be. to: middle of the trigger, front: the side the pad comes from"""
    h=fit.h; ix=h.ix; W=h.W; ns=('index_01','index_02','index_03'); v=np.where(W[:,[ix[n] for n in ns]].sum(1)>0.45)[0]; V,WW=h.V[v],W[v]; k=np.where(W[v,ix['index_03']]>0.6)[0]; q=(V[k]-h.tail[ix['index_03']])@unit(h.tail[ix['index_03']]-h.head[ix['index_03']])
    pad=k[((h.N[v[k]]@h.palm)>0.55)&(q>-0.022)&(q<-0.004)]; like,room=np.array(like,float),np.array(room,float); lo,hi=np.array([-14,-4,-4,-9.0]),np.array([82,100,62,24.0]); fr=unit(np.asarray(front,float)); goal=np.asarray(to,float)+fr*GLOVE
    def cost(x):
        a=np.clip(like+x*room,lo,hi); RP=h.pose(h.bend(index=a),hand); p=h.skin(RP,V,WW); d=fit.t.far(p)-GLOVE; m=p[pad].mean(0); g=np.linalg.norm(m-goal); look=RP[0]['index_03']@h.palm
        return np.mean(np.minimum(np.maximum(0,-d-0.0004),0.01)**2)*1.6e6+3.2*min(g/0.012,1)**2+18*max(0,g-0.012)/0.03-0.35*float(-look@fr)+0.10*np.sum(x**2),a,g,d.min()
    out=[]
    for sd in seeds:
        r=np.random.default_rng(sd); b=r.normal(size=4)*0.7*(sd>0); bc=cost(b)[0]; sg=0.6
        for _ in range(tries//len(seeds)):
            x=b+r.normal(size=4)*sg; c=cost(x)[0]
            if c<bc: b,bc,sg=x,c,min(0.8,sg*1.3)
            else: sg=max(0.03,sg*0.96)
        out.append((bc,b))
    bc,b=min(out,key=lambda t:t[0]); c,a,g,deep=cost(b); return a,g,deep

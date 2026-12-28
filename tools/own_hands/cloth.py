"""Sews a sleeve and a glove onto the free arm and paints them. Everything here is drawn by rule: noise, distances, seams.   python cloth.py sleeve|glove [size] -> cloth_<name>.npz and pictures"""
import numpy as np, sys
from scipy import ndimage as nd
from PIL import Image
from hand import *
SIZE=int(sys.argv[2]) if len(sys.argv)>2 and sys.argv[2].isdigit() else 1024
# ---- noise -------------------------------------------------------------------------------------------------------------------------------------
def _h(i,s):
    x=(i[...,0]*374761393+i[...,1]*668265263+i[...,2]*2147483647+s*1274126177)&0xffffffff; x=((x^(x>>13))*1274126177)&0xffffffff; return ((x^(x>>16))&0xffff)/65535.0
def noise(p,f,s=0):
    q=p*f; i=np.floor(q).astype(np.int64); t=q-i; t=t*t*(3-2*t); o=0.0
    for a in (0,1):
        for b in (0,1):
            for c in (0,1): o=o+_h(i+np.array([a,b,c]),s)*(t[...,0] if a else 1-t[...,0])*(t[...,1] if b else 1-t[...,1])*(t[...,2] if c else 1-t[...,2])
    return o
def fbm(p,f,n=4,s=0):
    o,a,w=0.0,0.5,0.0
    for k in range(n): o=o+a*noise(p,f*2**k,s+k*7); w+=a; a*=0.5
    return o/w
step=lambda a,b,x: (lambda t:t*t*(3-2*t))(np.clip((x-a)/(b-a),0,1))
# ---- the arm ------------------------------------------------------------------------------------------------------------------------------------
h1,h2=Hand(1),Hand(2); raw=np.load('arm_raw.npz')
class Body:
    def __init__(s,h,lv):
        s.h=h; s.U=raw[f'U{lv}'][:,::-1]; s.Q=h.Q; m=s.U.reshape(len(s.Q),4,2).mean(1); s.is_arm=m[:,1]>0.5          # two sheets: the arm above, the hand below
B1,B2=Body(h1,1),Body(h2,2); elbow=h2.head[h2.ix['lowerarm']]; wrist=h2.wrist; shoulder=h2.head[h2.ix['upperarm']]; fore=unit(wrist-elbow); up_=unit(elbow-shoulder); L=np.linalg.norm(wrist-elbow)
def along(p):
    """metres up the arm from the wrist, bent round the elbow"""
    a=(wrist-p)@fore; b=(elbow-p)@up_; e=step(-0.03,0.03,b-0.0)*(a>L*0.7); return np.where(a>L*0.7,a*(1-e)+(L+np.maximum(b,0))*e,a)
def folds(p,n):
    """how the cloth lies in folds: rings that run aslant round the arm, tight at elbow and wrist, slack between"""
    a=along(p); g=np.arctan2(n@h2.side,n@(-h2.palm)); w=0.45*np.exp(-((a-0.035)/0.03)**2)+0.95*np.exp(-((a-L+0.01)/0.055)**2)+0.32
    q=np.stack([a*46+0.9*np.sin(g+0.6)+2.2*fbm(p,16,2,3),0.8*np.cos(g),0.8*np.sin(g)],-1); r=1-np.abs(2*noise(q,1.0,11)-1); r2=1-np.abs(2*noise(q*np.array([1.9,1.6,1.6])+7,1.0,12)-1); return w*(0.0052*(r**2.2-0.35)+0.0022*(r2**2-0.35))
def compact(V,N,W,Q,U):
    """corner-wise texture places to split points"""
    k=np.concatenate([Q.reshape(-1,1),np.round(U.reshape(-1,2)*65536).astype(np.int64)],1); u,first,inv=np.unique(k,axis=0,return_index=True,return_inverse=True); v=u[:,0]; q=inv.reshape(-1,4); return V[v],N[v],W[v],U.reshape(-1,2)[first],np.concatenate([q[:,[0,1,2]],q[:,[0,2,3]]])
def normals(V,Q):
    n=np.cross(V[Q[:,2]]-V[Q[:,0]],V[Q[:,3]]-V[Q[:,1]]); o=np.zeros_like(V); [np.add.at(o,Q[:,k],n) for k in range(4)]; return unit(o)
def fit_uv(U,pad=0.012):
    lo,hi=U.reshape(-1,2).min(0),U.reshape(-1,2).max(0); return pad+(U-lo)/(hi-lo)*(1-2*pad)
def edge_loop(Q,sel):
    """edges of one face only, with the face and the corner they come from"""
    e={}
    for f in np.where(sel)[0]:
        for k in range(4):
            a,b=int(Q[f,k]),int(Q[f,(k+1)%4]); e.setdefault((min(a,b),max(a,b)),[]).append((a,b,f,k))
    return [x[0] for x in e.values() if len(x)==1]
def sleeve():
    b=B2; h=b.h; V,N,Q=h.V,h.N,b.Q; f=b.is_arm; U=fit_uv(b.U[f],0.03); Qs=Q[f]; a=along(V); used=np.unique(Qs)
    thick=0.0062+0.0030*step(0.02,0.12,a)+0.004*step(0.20,0.34,a); D=V+N*(thick+folds(V,N))[:,None]
    # the hem: cloth goes on over the glove's wrist, then turns in
    E=[x for x in edge_loop(Q,f) if along(V[[x[0],x[1]]]).max()<0.05]; ids=sorted({i for x in E for i in x[:2]}); idx={v:k for k,v in enumerate(ids)}; rim=D[ids]; base=V[ids]; nr=N[ids]; W=h.W; ahead=unit(fore*0.75+h.ahead*0.25); lastf={x[2]:0 for x in E}
    pos=np.where(f)[0]; at={v:k for k,v in enumerate(pos)}
    rings=[(0.008,0.0004),(0.0165,0.0010),(0.0180,-0.0010),(0.0165,-0.0032),(0.004,-0.0036)]; VV,WW=[D],[W]; n0=len(V); start=[]
    for s_,o in rings: start.append(n0); VV.append(rim+ahead*s_+nr*o); WW.append(W[ids]); n0+=len(ids)
    Qx,Ux=[],[]; dv=0.0
    for x in E:
        p,q,ff,k=x; uf=U[at[ff]]; ua,ub=uf[k],uf[(k+1)%4]; other=uf[(k+2)%4]; out=(ua+ub)/2-(other+uf[(k+3)%4])/2; out=out/np.linalg.norm(out)
        A,Bb=[p]+[s0+idx[p] for s0 in start],[q]+[s0+idx[q] for s0 in start]; ln=np.cumsum([0,0.008,0.0085,0.0026,0.003,0.012])*1.25
        for r in range(len(rings)): Qx.append([A[r+1],Bb[r+1],Bb[r],A[r]]); Ux.append([ua+out*ln[r+1],ub+out*ln[r+1],ub+out*ln[r],ua+out*ln[r]])
    V2,W2=np.concatenate(VV),np.concatenate(WW); Q2=np.concatenate([Qs,np.array(Qx)]); U2=np.concatenate([U,np.array(Ux)]); N2=normals(V2,Q2); rest=np.concatenate([V]+[base+ahead*s_ for s_,_ in rings]); return V2,N2,W2,Q2,U2,rest
F_=lambda h,n: h.head[h.ix[n]]
def pads(h,p,n):
    """raised parts of the glove: knuckle guard, ribs over the finger joints, strap. Returns metres"""
    back=step(0.15,0.65,n@(-h.palm)); o=np.zeros(len(p)); kn=np.zeros(len(p)); a=(p-h.wrist)@h.ahead
    for f in F5[1:]:
        c=F_(h,f+'_01')-h.palm*0.010-h.ahead*0.003; d=np.linalg.norm((p-c)*1.0-np.outer((p-c)@h.palm,h.palm)*0.6,axis=1); kn=np.maximum(kn,step(0.0125,0.0095,d))
        for j,w in (('_02',0.0036),('_03',0.0030)):
            c=F_(h,f+j); dr=unit(h.tail[h.ix[f+'_01']]-F_(h,f+'_01')) if j=='_02' else unit(F_(h,f+'_03')-F_(h,f+'_02')); t=(p-c)@dr; near=step(0.016,0.011,np.linalg.norm(p-c,axis=1)); b=step(-0.2,0.35,n@(-h.palm)); o=np.maximum(o,0.0010*near*b*(0.5+0.5*np.cos(np.clip(t/w,-2.6,2.6)*2*np.pi/1.0*0.5))**1.0)
    bar=step(0.012,0.008,np.abs(a-0.100))*step(0.047,0.041,np.abs((p-h.wrist)@h.side-0.004)); o=np.maximum(o,back*np.maximum(kn*0.0042,bar*0.0022)); strap=step(0.0135,0.0115,np.abs(a-0.006)); return np.maximum(o,strap*0.0019),kn*back,bar*back,strap
def no_nails(h,Q):
    """cloth over the nails: the ends of the fingers become round again without getting thinner"""
    V=h.V.copy(); m=np.zeros(len(V))
    for f in F5:
        t=h.tail[h.ix[f+'_03']]; dr=unit(t-F_(h,f+'_03')); m=np.maximum(m,step(-0.026,-0.018,(V-t)@dr)*(np.linalg.norm(V-t,axis=1)<0.032)*(h.W[:,h.ix[f+'_03']]>0.3))
    e=np.unique(np.sort(np.concatenate([Q[:,[k,(k+1)%4]] for k in range(4)]),1),axis=0); n=np.zeros(len(V)); np.add.at(n,e[:,0],1); np.add.at(n,e[:,1],1); n=np.maximum(n,1)
    for it in range(80):
        a=np.zeros_like(V); np.add.at(a,e[:,0],V[e[:,1]]); np.add.at(a,e[:,1],V[e[:,0]]); V+=(m*(0.5 if it%2==0 else -0.515))[:,None]*(a/n[:,None]-V)
    return V
def glove():
    b=B1; h=b.h; f=~b.is_arm; Q=b.Q[f]; U=fit_uv(b.U[f],0.012); V=no_nails(h,Q); n=normals(V,Q); o,kn,bar,st=pads(h,h.V,h.N)
    D=V+n*(0.0022+o)[:,None]; N=normals(D,Q); return D,N,h.W,Q,U,h.V
# ---- painting -----------------------------------------------------------------------------------------------------------------------------------
def bake(P,N,U,T):
    """place and way of looking of every spot of the picture"""
    n=SIZE; uv=U*n; e=np.max([np.linalg.norm(uv[T[:,a]]-uv[T[:,b]],axis=1) for a,b in ((0,1),(1,2),(2,0))],axis=0); k=np.clip(np.ceil(e*1.35).astype(int)+1,2,400); pi=np.zeros((n,n,3),np.float32); ni=np.zeros((n,n,3),np.float32); hit=np.zeros((n,n),bool)
    for m in np.unique(k):
        t=T[k==m]; i,j=np.meshgrid(np.arange(m+1),np.arange(m+1),indexing='ij'); g=i+j<=m; a=(i[g]/m)[None,:,None]; b=(j[g]/m)[None,:,None]; c=1-a-b
        w=lambda X: (X[t[:,0]][:,None]*a+X[t[:,1]][:,None]*b+X[t[:,2]][:,None]*c).reshape(-1,X.shape[1]); q=np.clip(w(uv).astype(int),0,n-1); pi[q[:,1],q[:,0]]=w(P); ni[q[:,1],q[:,0]]=w(N); hit[q[:,1],q[:,0]]=True
    d,ij=nd.distance_transform_edt(~hit,return_indices=True); pi=pi[ij[0],ij[1]]; ni=ni[ij[0],ij[1]]; return pi,unit(ni),hit
def relief(P,H,hit):
    """a picture of slopes out of heights"""
    du=np.linalg.norm(np.gradient(P,axis=1),axis=2)+1e-7; dv=np.linalg.norm(np.gradient(P,axis=0),axis=2)+1e-7; med=np.median(du[hit]),np.median(dv[hit]); du=np.clip(du,med[0]*0.4,med[0]*3); dv=np.clip(dv,med[1]*0.4,med[1]*3)
    x=-np.gradient(H,axis=1)/du; y=-np.gradient(H,axis=0)/dv; l=np.sqrt(x*x+y*y); s=np.minimum(1,1.1/np.maximum(l,1e-6)); n=np.stack([x*s,y*s,np.ones_like(x)],-1); return unit(n)
LOOK={'t1':dict(camo=[(158,142,112),(126,108,80),(92,80,60),(178,164,136)],shell=(112,95,70),palm=(70,60,47),hard=(38,37,35),strap=(58,52,43)),
      't2':dict(camo=[(92,98,66),(66,74,46),(44,48,34),(118,112,78)],shell=(50,52,48),palm=(38,37,35),hard=(26,27,28),strap=(34,35,34))}
def paint_sleeve(P,N,hit,L_):
    p=P.reshape(-1,3).astype(float); n=N.reshape(-1,3).astype(float); a=along(p); g=np.arctan2(n@h2.side,n@(-h2.palm)); cell=0.0024; gq=np.round(g*0.045/cell)*cell/0.045; q=np.stack([np.round(a/cell)*cell,0.045*np.cos(gq),0.045*np.sin(gq)],-1)                      # small squares, as printed cloth has them
    n1,n2,n3=fbm(q*np.array([1,1,1]),22,3,31),fbm(q,30,3,57),fbm(q,46,2,83); col=np.array(L_['camo'],float); c=np.repeat(col[:1],len(p),0); c=np.where((n1>0.56)[:,None],col[1],c); c=np.where((n2>0.60)[:,None],col[2],c); c=np.where((n3>0.66)[:,None],col[3],c)
    f=folds(p,n); ao=np.clip(0.80+f*46,0.55,1.12); wear=0.93+0.14*fbm(p,60,3,5); hem=np.exp(-((a+0.0035)/0.0009)**2)+np.exp(-((a-0.006)/0.0009)**2); u=a/0.0011; v=g*0.045/0.0011
    weave=0.5+0.5*np.sin(u*2*np.pi)*np.sin(v*2*np.pi); rip=np.maximum(np.exp(-((a/0.0062-np.round(a/0.0062))/0.10)**2),np.exp(-((g*0.045/0.0062-np.round(g*0.045/0.0062))/0.10)**2)); st=(np.sin(g*0.04/0.0022*2*np.pi)>-0.2)*hem
    seam=np.exp(-((g*0.045-0.052)/0.0011)**2); H=0.000045*weave+0.000035*rip+0.0011*(fbm(np.stack([a*2.2,np.cos(g)*0.045,np.sin(g)*0.045],-1),70,3,19)-0.5)-0.0006*seam-0.0004*np.exp(-((a-0.006)/0.0016)**2)+0.0003*st
    c=c*(ao*wear*(0.965+0.05*weave)*(1-0.30*seam)*(1-0.18*np.exp(-((a-0.006)/0.0014)**2)))[:,None]*(1+0.10*st[:,None]); return np.clip(c,0,255).reshape(SIZE,SIZE,3),H.reshape(SIZE,SIZE)
def paint_glove(P,N,hit,L_):
    h=h1; p=P.reshape(-1,3).astype(float); n=N.reshape(-1,3).astype(float); o,kn,bar,strap=pads(h,p,n); a=(p-h.wrist)@h.ahead; s=(p-h.wrist)@h.side; inn=n@h.palm
    # inner side of the thumb and fingertips are leather too
    lea=step(0.05,0.20,inn+0.10*(fbm(p,40,2,3)-0.5)); tips=np.zeros(len(p))
    for f in F5:
        t=h.tail[h.ix[f+'_03']]; dr=unit(t-F_(h,f+'_03')); tips=np.maximum(tips,step(-0.021,-0.0185,(p-t)@dr)*step(0.030,0.026,np.linalg.norm(p-t,axis=1)))
    lea=np.maximum(lea,tips); edge=np.exp(-((lea-0.5)/0.16)**2)*(1-kn)*(1-strap); wv=0.5+0.5*np.sin((a+s)/0.0011*2*np.pi)*np.sin((a-s)/0.0011*2*np.pi)
    C=lambda k: np.array(L_[k],float); c=C('shell')*(0.90+0.16*wv)[:,None]*(0.90+0.20*fbm(p,90,3,8))[:,None]; g=0.86+0.28*fbm(p,170,3,21); c=c*(1-lea[:,None])+C('palm')*g[:,None]*lea[:,None]; hard=np.maximum(kn,bar); c=c*(1-hard[:,None])+C('hard')*(0.92+0.12*fbm(p,240,2,4))[:,None]*hard[:,None]
    c=c*(1-strap[:,None])+C('strap')*(0.93+0.10*np.sin(a/0.0009*2*np.pi))[:,None]*strap[:,None]; stitch=edge*(0.55+0.45*np.sign(np.sin((a*0.8+s*0.6)/0.0030*2*np.pi)))
    crease=np.zeros(len(p))
    for f in F5:
        for j in ('_02','_03'):
            q=F_(h,f+j); dr=unit(h.tail[h.ix[f+'_03']]-F_(h,f+'_02')); t=(p-q)@dr; crease=np.maximum(crease,step(0.017,0.012,np.linalg.norm(p-q,axis=1))*(np.exp(-((t-0.0012)/0.0007)**2)+0.6*np.exp(-((t+0.0022)/0.0006)**2))*step(0.0,0.4,inn))
    rib=np.clip(o/0.0010,0,1)*(1-hard)*(1-strap); c=c*(0.80+0.20*np.clip(rib*1.2+0.4,0,1))[:,None]*(1-0.35*edge)[:,None]*(1+0.35*np.maximum(stitch,0))[:,None]*(1-0.30*crease)[:,None]
    # deep places between the fingers are darker
    H=0.00010*wv*(1-lea)*(1-hard)*(1-strap)+0.00030*(fbm(p,330,3,2)-0.5)*lea+o*0.35-0.0006*edge+0.0004*np.maximum(stitch,0)-0.0007*crease+0.0006*(fbm(p,55,3,77)-0.5)*(1-hard)+0.00012*np.sin(a/0.0009*2*np.pi)*strap
    return np.clip(c,0,255).reshape(SIZE,SIZE,3),H.reshape(SIZE,SIZE)
if __name__=='__main__':
    out={}
    for nm,make,pt in (('sleeve',sleeve,paint_sleeve),('glove',glove,paint_glove)):
        if nm!=sys.argv[1]: continue
        V,N,W,Q,U,rest=make()
        v,n,w,u,T=compact(V,N,W,Q,U); r=compact(rest,N,W,Q,U)[0]; print(nm,'points',len(v),'triangles',len(T)); P,NN,hit=bake(r,n,u,T); out.update({f'{nm}_V':v,f'{nm}_N':n,f'{nm}_W':w,f'{nm}_U':u,f'{nm}_T':T})
        for t,L_ in LOOK.items():
            c,H=pt(P,NN,hit,L_); Image.fromarray(c.astype(np.uint8)).save(f'{nm}_{t}.png')
        Image.fromarray(np.clip(relief(P,H,hit)*127.5+127.5,0,255).astype(np.uint8)).save(f'{nm}_relief.png')
    np.savez(f'cloth_{sys.argv[1]}.npz',names=np.array(h1.names),**out)

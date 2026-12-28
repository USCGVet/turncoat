"""python search.py <tree> grip|<gun>:<hold> ... : tries ways of laying a hand on, keeps the one that looks most like a hand -> best.json, which holds.py reads"""
import sys,itertools,json,os; import holds; from holds import *; from multiprocessing import Pool
tree=sys.argv[1]
def neat(b,start=None):
    """fingers bend alike, and none of them backwards"""
    c=0.0; fs=('index','middle','ring','pinky')
    for x in fs: c+=0.030*max(0,-b[x][0]-4)+0.010*max(0,-b[x][1])+0.012*max(0,b[x][0]-78)
    for x,y in zip(fs,fs[1:]): c+=0.016*max(0,abs(b[x][0]-b[y][0])-12)+0.010*max(0,abs(b[x][1]-b[y][1])-18)+0.006*max(0,abs(b[x][2]-b[y][2])-18)
    return c
def go(job):
    g,k,ah,sd,at,spot,give=job; h=Hand(1); so=solid(g,k); side,_,_,_,_,pl,cl_=H[g][k]; ah,sd,at=(np.array(x,float) for x in (ah,sd,at)); th=so
    if side=='r':
        class M_:
            far=staticmethod(lambda p: so.far(p*MIR)); look=staticmethod(lambda p,e=0.0025: so.look(p*MIR,e)*MIR)
        th=M_; ah,sd,at=ah*MIR,sd*MIR,at*MIR
    f=Fit(th,h); sp=spots(h); pl=dict(pl); pl['give']=give; pl['free']=(4,4,5); R,w,c=place(f,turn_to(ah,sd,h),at,sp[spot],tries=240,seeds=(0,1),**pl); far=lambda a: th.far(h.skin(h.pose(h.bend(**a),(R,w)))[f.allv])-GLOVE
    if k=='grip':
        best=None
        for q in (3,-4,-11):
            st={**FIST['start']}; li={**FIST['limits']}
            for x,e in (('middle',0),('ring',-1),('pinky',-3)): st[x]=(14,12,6,q+e); li[x]=(90,105,65,q+e)
            b,t=f.close((R,w),st,li,only=('middle','ring','pinky')); pts=1.2*(b['middle'][1]+0.6*b['middle'][0])+b['ring'][1]+0.6*b['ring'][0]+0.8*(b['pinky'][1]+0.6*b['pinky'][0])-0.5*abs(q)
            if best is None or pts>best[0]: best=(pts,b,q)
        b=best[1]; a={**{x:np.array(FIST['start'][x],float) for x in F5},**{x:b[x] for x in ('middle','ring','pinky')}}; a['index'],d_,dp=point(f,(R,w),np.array(TRIGGERS.get(g,TRIGGER))*MIR,tries=360,seeds=(0,1)); n=0.016*sum(max(0,abs(b[x][0]-b[y][0])-10)+max(0,abs(b[x][1]-b[y][1])-16) for x,y in (('middle','ring'),('ring','pinky')))
        nt=(h.W[f.allv][:,[h.ix[x] for x in ('thumb_01','thumb_02','thumb_03')]].sum(1)<0.4); d=far(a)[nt]; bad=float((np.maximum(0,-d-0.0015)).sum()*1000); s=best[0]/100-n-0.004*bad-90*max(0,d_-0.006)-0.3*c; extra=(round(best[0]),best[2],round(d_*1000,1))
    else:
        b,t=f.close((R,w),only=F5[1:],**cl_); a={**b,'thumb':np.array(FIST['start']['thumb'],float)}; nt=(h.W[f.allv][:,[h.ix[x] for x in ('thumb_01','thumb_02','thumb_03')]].sum(1)<0.4); d=far(a)[nt]; bad=float((np.maximum(0,-d-0.0015)).sum()*1000); tips=sum(1 for x in F5[1:] if f'{x}3' in t or f'{x}2' in t); s=-1.0*c-neat(b)*1.6-0.004*bad+0.30*tips; extra=(tips,round(neat(b),2))
    return round(s,3),g,k,[np.round(x,3).tolist() for x in job[2:5]],spot,round(c,2),round(bad),extra,{x:b[x].astype(int).tolist() for x in ('index','middle','ring','pinky') if x in b}
if __name__=='__main__':
    for g,k in {(t.split(':')[0] if ':' in t else 'sniper',t.split(':')[-1]) for t in sys.argv[2:]}:
            if (g,k)==('pistol','front') or not os.path.exists(f"solid{'g' if k=='grip' else ''}_{g}.npz"): P,I,N,M=load(tree+f'/assets/models/weapons/own_{g}.glb'); solid(g,k,P,I[~np.isin(M,('own_glass','own_mark','own_dot'))])
    jobs={}
    for t in sys.argv[2:]:
        if t=='grip': jobs[t]=[('sniper','grip',(ax,ay,1.0),(sx,1.0,0.22+sz),(dx,-0.016+dy,-0.041+dz),'web',(0.003,0.003,0.004)) for ax,ay,sx,sz,dx,dy,dz in itertools.product((0.62,0.50,0.38),(0.28,0.18,0.08),(-0.22,-0.10),(0.0,),(0.008,0.013),(0.004,-0.004),(-0.004,0.001))]
        elif t=='pistol:grip': jobs[t]=[('pistol','grip',(ax,ay,1.0),(sx,1.0,sz),(dx,-0.005+dy,-0.0455+dz),'web',(0.003,0.003,0.004)) for ax,ay,sx,sz,dx,dy,dz in itertools.product((0.62,0.48,0.34),(0.20,0.05,-0.10),(-0.20,-0.05),(0.22,),(0.004,0.010),(0.004,-0.003),(-0.003,0.002))]
        elif t=='pistol:front': jobs[t]=[('pistol','front',(ax,ay,0.85),(sx,0.9,-ay*0.9/0.85),np.array([-0.026,-0.047,-0.012])+np.array([dx,dy,dz]),'palm',(0.006,0.008,0.008)) for ax,ay,sx,dx,dy,dz in itertools.product((0.10,0.25,0.40),(-0.22,-0.08,0.04),(-0.18,0.0),(-0.004,0.004),(0.006,-0.006),(-0.008,0.004))]
        elif t=='launcher:front': jobs[t]=[('launcher','front',(ax,ay,0.9),(sx,1.0,-ay),(-0.018+dx,-0.060+dy,0.166+dz),'palm',(0.003,0.003,0.004)) for ax,ay,sx,dx,dy,dz in itertools.product((0.05,0.20,0.35),(0.20,0.08),(-0.12,0.0),(-0.004,0.002),(0.004,-0.004),(-0.012,-0.005,0.002))]
        elif t=='launcher:mag': jobs[t]=[('launcher','mag',(ax,0.05,az),(-np.sin(r)*az,np.cos(r),np.sin(r)*ax),(-0.006+dx,0.004+dy,0.476+dz),sp,(0.006,0.006,0.010)) for (ax,az),r,(dx,dy),dz,sp in itertools.product(((0.45,0.89),(0.60,0.80),(0.74,0.67),(0.85,0.53)),np.radians((55,70,85,98)),((0,0),(0.010,-0.002),(-0.012,0.004)),(0.0,0.008),('palm','crease'))]
        else:
            g,k=t.split(':'); _,ah,sd,spot,at,pl,_=H[g][k]; A=np.array(at,float)
            jobs[t]=[(g,k,(ax,0.05,az),(-np.sin(r)*az+0.0,np.cos(r),np.sin(r)*ax),A+np.array([dx,dy,0]),sp,(0.006,0.006,0.012)) for (ax,az),r,(dx,dy),sp in itertools.product(((0.45,0.89),(0.60,0.80),(0.74,0.67),(0.85,0.53)),np.radians((62,75,88,100)),((0,0),(0.010,-0.003),(-0.008,0.003)),('palm','crease'))]
    P=os.path.join(HERE,'best.json'); B=json.load(open(P)) if os.path.exists(P) else {}
    with Pool(14) as p:
        for t,J in jobs.items():
            r=sorted(p.map(go,J,chunksize=2),key=lambda q:-q[0]); print('==',t,len(J))
            for x in r[:3]: print('  ',*x)
            B[t]=dict(ahead=r[0][3][0],side=r[0][3][1],at=r[0][3][2],spot=r[0][4])
    json.dump(B,open(P,'w'),indent=1)

"""Writes the player's two arms and how they hold every gun:  python arms_make.py <tree> [folder of the pictures]   (without the folder only the holds are written)
   assets/models/weapons/own_arms_t1.glb, own_arms_t2.glb  and  assets/animations/own_hands.txt"""
import numpy as np, sys, io, json, struct, os
from PIL import Image
from scipy.spatial.transform import Rotation as Ro
from arms import *; from holds import GUN, H, hold
# The middle line of a magazine, lower and upper end (y, z), half its depth along the gun, from left to right; where a shot leaves; how far the bolt goes back
MAG={'assault':((-0.190,0.133),(-0.045,0.115),0.032,(-0.013,0.013)),'support':((-0.208,0.139),(-0.045,0.115),0.032,(-0.013,0.013)),'antitank':((-0.190,0.133),(-0.045,0.115),0.032,(-0.013,0.013)),'sniper':((-0.142,0.121),(-0.042,0.118),0.041,(-0.015,0.015)),'medic':((-0.183,0.139),(-0.035,0.115),0.034,(-0.013,0.013)),'pistol':((-0.090,-0.039),(0.018,-0.003),0.025,(-0.0145,0.0145)),'launcher':((0.058,0.510),(0.058,0.440),0.051,(-0.051,0.051))}
MUZZLE={'assault':0.551,'support':0.710,'antitank':0.454,'sniper':0.792,'medic':0.593,'pistol':0.149,'launcher':(0.058,0.424)}
BOLT={'assault':0.062,'support':0.074,'antitank':0.062,'sniper':0.078,'medic':0.062,'pistol':0.036}
PORT={'assault':(0.0205,0.038,0.088),'support':(0.0225,0.038,0.09),'antitank':(0.0196,0.038,0.084),'sniper':(0.0215,0.038,0.09),'medic':(0.0205,0.037,0.09),'pistol':(0.01,0.048,0.046)}
tree=sys.argv[1]; pics=sys.argv[2] if len(sys.argv)>2 else '.'
c={} if len(sys.argv)<3 else {n:np.load(os.path.join(pics,f'cloth_{n}.npz')) for n in ('sleeve','glove')}
def jpg(p,q): b=io.BytesIO(); Image.open(p).convert('RGB').save(b,'JPEG',quality=q,subsampling=0); return b.getvalue()
def glb(team,out):
    B=bytearray(); views,accs,imgs,texs,mats,prims=[],[],[],[],[],[]
    def view(b,target=None):
        while len(B)%4: B.append(0)
        v=dict(buffer=0,byteOffset=len(B),byteLength=len(b)); 
        if target: v['target']=target
        B.extend(b); views.append(v); return len(views)-1
    def acc(a,kind,ct,target,ends=False):
        d=dict(bufferView=view(a.tobytes(),target),componentType=ct,count=len(a),type=kind)
        if ends: d['min'],d['max']=a.min(0).tolist(),a.max(0).tolist()
        accs.append(d); return len(accs)-1
    joints=[f'{n}_{s}' for s in 'lr' for n in NAMES]
    for n in ('sleeve','glove'):
        for name,file,q in ((f'own_{n}_{team}',f'{n}_{team}.png',88),(f'own_{n}_normal',f'{n}_relief.png',90)):
            imgs.append(dict(name=name,mimeType='image/jpeg',bufferView=view(jpg(os.path.join(pics,file),q)))); texs.append(dict(source=len(imgs)-1))
        mats.append(dict(name=f'own_{n}_{team}',pbrMetallicRoughness=dict(baseColorFactor=[1,1,1,1],baseColorTexture=dict(index=len(texs)-2),roughnessFactor=0.86 if n=='sleeve' else 0.68,metallicFactor=0.0),normalTexture=dict(index=len(texs)-1)))
        d=c[n]; V,N,U,F=d[n+'_V'],d[n+'_N'],d[n+'_U'],d[n+'_T']; W=weights(V,d[n+'_W'],d['names']); P2,N2,J2,W2,I2=[],[],[],[],[]
        k=np.argsort(-W,1)[:,:4]; w=np.take_along_axis(W,k,1); w8=np.round(w/w.sum(1,keepdims=True)*255).astype(int); w8[:,0]+=255-w8.sum(1)
        for s in (0,1):
            m=np.array([1,1,-1.0])*(MR if s else 1)                     # the file's axes: z the other way round
            P2.append(V*m); N2.append(N*m); J2.append(k+21*s); W2.append(w8); f=F if s else F[:,[0,2,1]]; I2.append(f+len(V)*s)
        i=np.concatenate(I2).astype(np.uint16).reshape(-1,1); assert np.concatenate(I2).max()<65536
        prims.append(dict(attributes=dict(POSITION=acc(np.concatenate(P2).astype('<f4'),'VEC3',5126,34962,True),NORMAL=acc(unit(np.concatenate(N2)).astype('<f4'),'VEC3',5126,34962),TEXCOORD_0=acc(np.concatenate([U,U]).astype('<f4'),'VEC2',5126,34962),
              JOINTS_0=acc(np.concatenate(J2).astype('u1'),'VEC4',5121,34962),WEIGHTS_0=dict_w(acc,np.concatenate(W2))),indices=acc(i,'SCALAR',5123,34963),material=len(mats)-1))
    ib=np.stack([np.eye(4)]*42); heads=[HEADS[n]*(MR if s else 1) for s in (0,1) for n in NAMES]
    for k,p in enumerate(heads): ib[k,3,:3]=-p*np.array([1,1,-1.0])                    # columns first, as the format wants it
    nodes=[dict(name='own_arms',mesh=0,skin=0,children=[])]
    for s in (0,1):
        for n in NAMES:
            me=1+NAMES.index(n)+21*s; p=PAR[n]; q=HEADS[n]-(HEADS[p] if p else 0); nodes.append(dict(name=joints[me-1],translation=(q*(MR if s else 1)*np.array([1,1,-1.0])).round(6).tolist())); par=nodes[0] if p is None else nodes[1+NAMES.index(p)+21*s]; par.setdefault('children',[]).append(me)
    # the joints hang beside the mesh, not under it
    roots=nodes[0].pop('children'); skin=dict(joints=list(range(1,43)),inverseBindMatrices=acc(ib.astype('<f4').reshape(42,16),'MAT4',5126,None))
    j=dict(asset=dict(version='2.0',generator='own_hands/arms_make.py',copyright='Arm of the MakeHuman base mesh (CC0). Sleeve, glove, pictures and joints: this project'),scene=0,scenes=[dict(nodes=[0]+roots)],nodes=nodes,meshes=[dict(name='own_arms',primitives=prims)],skins=[skin],materials=mats,textures=texs,images=imgs,accessors=accs,bufferViews=views,buffers=[dict(byteLength=len(B))])
    while len(B)%4: B.append(0)
    t=json.dumps(j,separators=(',',':')).encode(); t+=b' '*(-len(t)%4); open(out,'wb').write(struct.pack('<III',0x46546C67,2,28+len(t)+len(B))+struct.pack('<II',len(t),0x4E4F534A)+t+struct.pack('<II',len(B),0x004E4942)+bytes(B)); print(out,round((28+len(t)+len(B))/1e6,2),'MB, points',sum(len(c[n][n+'_V'])*2 for n in c),'triangles',sum(len(c[n][n+'_T'])*2 for n in c))
def dict_w(acc,w):
    k=acc(w.astype('u1'),'VEC4',5121,34962); return k
MR=np.array([-1.0,1,1])
def q4(R): q=Ro.from_matrix(R).as_quat(); q=q if q[3]>=0 else -q; return ' '.join('%.5f'%x for x in q)
def hands(out):
    L=['own_hands 1','# The left arm at rest: joint, the one it hangs on, its place in metres (x right, y up, z ahead). The right arm is its mirror picture.']
    for n in NAMES: L.append('joint %s %s %.5f %.5f %.5f'%(n,PAR[n] or '-',*HEADS[n]))
    L+=['# How a hand lies on a gun: gun, hold, hand, place of the wrist, its turn from rest (x y z w), then the turns of the 15 finger joints. Right hands','# are given for the mirror picture of the gun, as if they were left ones. press: the forefinger with the trigger pulled.']
    for g in GUN:
        for k in H[g]:
            s,R,w,a=hold(h,g,k); T=h.bend(**a); L.append('hold %s %s %s %.5f %.5f %.5f %s '%(g,k,s,*w,q4(R))+' '.join(q4(T[n]) for n in h.fingers))
            if k=='grip':
                b=dict(a); b['index']=np.array(a['index'])+np.array([1.5,7,6,0]); T=h.bend(index=b['index']); L.append('press %s '%g+' '.join(q4(T[f'index_0{m}']) for m in (1,2,3)))
    L+=['# The magazine of a gun: lower and upper end of its middle line, half its depth along the gun, from left to right.']
    for g,((y0,z0),(y1,z1),hd,(x0,x1)) in MAG.items(): L.append('magazine %s %.4f %.4f %.4f %.4f %.4f %.4f %.4f'%(g,y0,z0,y1,z1,hd,x0,x1))
    L+=['# Where a shot leaves a gun.']+['muzzle %s 0.000 %.3f %.3f'%((g,)+(m if isinstance(m,tuple) else (0.036,m))) for g,m in MUZZLE.items()]+['# How far its bolt goes back.']+['bolt %s %.3f'%(g,m) for g,m in BOLT.items()]+['# Where the empty cases fly out of it.']+['port %s %.4f %.4f %.4f'%((g,)+p) for g,p in PORT.items()]
    open(out,'w',newline='\n').write('\n'.join(L)+'\n'); print(out,len('\n'.join(L)))
if __name__=='__main__':
    for t in ('t1','t2') if len(sys.argv)>2 else (): glb(t,tree+f'/assets/models/weapons/own_arms_{t}.glb')
    hands(tree+'/assets/animations/own_hands.txt')

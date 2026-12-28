import numpy as np, subprocess, os
from PIL import Image
BL=os.environ.get('BLENDER','blender'); HERE=os.path.dirname(os.path.abspath(__file__))
def draw(meshes, cams, out, W=640, H=480, cols=4):
    """meshes: [(verts, faces, colour)]; cams: [from xyz, at xyz, field of view or -width]"""
    out=os.path.abspath(out); d=dict(n=len(meshes),cams=np.array(cams,float)); t=os.path.join(HERE,'_scene.%d.npz'%os.getpid())
    for k,m in enumerate(meshes):
        d[f'v{k}'],d[f'f{k}'],d[f'c{k}']=m[0],m[1],np.array(m[2],float)
        if len(m)>3: d[f'u{k}'],d[f't{k}']=m[3],np.array(os.path.abspath(m[4]))
    np.savez(t,**d); r=subprocess.run([BL,'--background','--python',os.path.join(HERE,'preview.py'),'--',t,out,str(W),str(H)],capture_output=True,text=True)
    n=len(cams); ims=[]
    for i in range(n):
        p=f'{out}.{i}.png'
        if not os.path.exists(p): print(r.stdout[-1500:],r.stderr[-1500:]); raise SystemExit(1)
        ims.append(Image.open(p).convert('RGB').copy()); os.remove(p)
    os.remove(t); c=min(cols,n); o=Image.new('RGB',(c*W,((n+c-1)//c)*H))
    for i,m in enumerate(ims): o.paste(m,((i%c)*W,(i//c)*H))
    o.save(out,quality=90) if out.endswith('.jpg') else o.save(out)

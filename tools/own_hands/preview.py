"""blender --background --python preview.py -- scene.npz out.png W H : draws meshes given in the game's axes. scene.npz: n, v0,f0,c0,... cams (k x 7: from, at, lens scale; <0 = flat), cols"""
import bpy, sys, numpy as np
from mathutils import Vector
a=sys.argv[sys.argv.index('--')+1:]; d=np.load(a[0]); W,H=int(a[2]),int(a[3])
bpy.ops.wm.read_factory_settings(use_empty=True); sc=bpy.context.scene
E=lambda p: np.stack([p[...,0],p[...,2],p[...,1]],-1) # left-handed to Blender's axes: x right, y ahead, z up
for k in range(int(d['n'])):
    v=E(d[f'v{k}'].astype(float)); f=d[f'f{k}'][:,[0,2,1]]; m=bpy.data.meshes.new(f'm{k}'); m.from_pydata(v.tolist(),[],f.tolist()); m.update(); o=bpy.data.objects.new(f'm{k}',m); sc.collection.objects.link(o)
    mat=bpy.data.materials.new(f'c{k}'); mat.use_nodes=True; b=mat.node_tree.nodes['Principled BSDF']; b.inputs['Base Color'].default_value=(*d[f'c{k}'][:3],1.0); b.inputs['Roughness'].default_value=0.6; m.materials.append(mat); mat.diffuse_color=(*d[f'c{k}'][:3],1.0)
    for q in m.polygons: q.use_smooth=True
    if f't{k}' in d.files:
        ul=m.uv_layers.new(name='u').data; u=d[f'u{k}']
        for l in m.loops: ul[l.index].uv=(u[l.vertex_index,0],1-u[l.vertex_index,1])
        tn=mat.node_tree.nodes.new('ShaderNodeTexImage'); tn.image=bpy.data.images.load(str(d[f't{k}'])); mat.node_tree.links.new(b.inputs['Base Color'],tn.outputs['Color']); mat.node_tree.nodes.active=tn
sc.render.engine='BLENDER_WORKBENCH'; s=sc.display.shading; s.light='STUDIO'; s.color_type='TEXTURE' if any(x[0]=='t' for x in d.files) else 'MATERIAL'; s.show_cavity=True; s.cavity_type='BOTH'; s.show_shadows=True; s.shadow_intensity=0.35
sc.render.resolution_x,sc.render.resolution_y=W,H; sc.render.film_transparent=False; sc.world=bpy.data.worlds.new('w'); sc.world.color=(0.75,0.77,0.80); sc.display.render_aa='8'
cams=d['cams']; ims=[]
for i,c in enumerate(cams):
    cam=bpy.data.cameras.new('c'); co=bpy.data.objects.new('c',cam); sc.collection.objects.link(co); co.location=E(c[:3]); dr=Vector(E(c[3:6]))-Vector(E(c[:3])); co.rotation_euler=dr.to_track_quat('-Z','Y').to_euler()
    if abs(dr.normalized().z)>0.99: co.rotation_euler=dr.to_track_quat('-Z','X' if False else 'Y').to_euler()
    if c[6]<0: cam.type='ORTHO'; cam.ortho_scale=-c[6]
    else: cam.angle=np.radians(c[6])
    cam.clip_start=0.01; sc.camera=co; sc.render.filepath=a[1]+f'.{i}.png'; bpy.ops.render.render(write_still=True)

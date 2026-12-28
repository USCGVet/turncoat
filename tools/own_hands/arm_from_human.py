"""Blender: the left arm of a grown man out of MakeHuman's free (CC0) body, finely divided, with its joints and weights.
   blender --background --python arm_from_human.py -- arm_raw.npz"""
import bpy, sys, numpy as np
from bl_ext.blender_org.mpfb.services.humanservice import HumanService
from bl_ext.blender_org.mpfb.services.targetservice import TargetService
out=sys.argv[sys.argv.index('--')+1]
bpy.ops.wm.read_factory_settings(use_empty=True)
macro=TargetService.get_default_macro_info_dict(); macro.update(dict(gender=1.0,age=0.55,muscle=0.72,weight=0.55,height=0.55,proportions=0.6)); print('macro',macro)
h=HumanService.create_human(macro_detail_dict=macro); rig=HumanService.add_builtin_rig(h,'game_engine',import_weights=True)
bpy.context.view_layer.update()
# the shape as it stands, without helpers
bpy.context.view_layer.objects.active=h; h.select_set(True)
names=[g.name for g in h.vertex_groups]; body=h.vertex_groups['body'].index
dg=bpy.context.evaluated_depsgraph_get()
for m in list(h.modifiers):
    if m.type=='ARMATURE': m.show_viewport=False; m.show_render=False
dg.update(); ev=h.evaluated_get(dg); me=ev.to_mesh(); co=np.array([v.co[:] for v in me.vertices]); print('evaluated',len(co),'z',co[:,2].min(),co[:,2].max())
scale=1.80/(co[:,2].max()-co[:,2].min())
arm=[b.name for b in rig.data.bones if b.name.endswith('_l') and any(k in b.name for k in ('upperarm','lowerarm','hand','thumb','index','middle','ring','pinky'))]
gi={names.index(n):k for k,n in enumerate(arm)}; cl=names.index('clavicle_l')
W=np.zeros((len(me.vertices),len(arm))); C=np.zeros(len(me.vertices))
for v in me.vertices:
    for g in v.groups:
        if g.group in gi: W[v.index,gi[g.group]]=g.weight
        elif g.group==cl: C[v.index]=g.weight
keep=(W.sum(1)>0.45); faces=[p.vertices[:] for p in me.polygons]; F=[f for f in faces if all(keep[i] for i in f)]
used=np.unique(np.concatenate([np.array(f) for f in F])); new=-np.ones(len(co),int); new[used]=np.arange(len(used)); print('arm verts',len(used),'faces',len(F))
mesh=bpy.data.meshes.new('arm'); mesh.from_pydata((co[used]*scale).tolist(),[],[[int(new[i]) for i in f] for f in F]); mesh.update()
src=me.uv_layers.active.data; loops={tuple(p.vertices[:]):[tuple(src[l].uv) for l in p.loop_indices] for p in me.polygons}; ul=mesh.uv_layers.new(name='u').data
for p,f in zip(mesh.polygons,F):
    for l,q in zip(p.loop_indices,loops[tuple(f)]): ul[l].uv=q
o=bpy.data.objects.new('arm',mesh); bpy.context.scene.collection.objects.link(o)
for k,n in enumerate(arm):
    g=o.vertex_groups.new(name=n)
    for i,u in enumerate(used):
        if W[u,k]>0: g.add([i],float(W[u,k]),'REPLACE')
J={}
for b in rig.data.bones:
    if b.name in arm: J[b.name]=(np.array(b.head_local)*scale,np.array(b.tail_local)*scale,b.parent.name)
res={}
for lv in (1,2):
    md=o.modifiers.new('s','SUBSURF'); md.levels=lv; md.render_levels=lv; bpy.context.view_layer.update(); dg=bpy.context.evaluated_depsgraph_get(); e=o.evaluated_get(dg); m=e.to_mesh()
    V=np.array([v.co[:] for v in m.vertices]); N=np.array([v.normal[:] for v in m.vertices]); Q=np.array([p.vertices[:] for p in m.polygons]); ud=m.uv_layers.active.data; U=np.array([[ud[l].uv[:] for l in p.loop_indices] for p in m.polygons]); w=np.zeros((len(V),len(arm)))
    for v in m.vertices:
        for g in v.groups: w[v.index,g.group]=g.weight
    res.update({f'V{lv}':V,f'N{lv}':N,f'Q{lv}':Q,f'U{lv}':U,f'W{lv}':w}); print('level',lv,'verts',len(V),'quads',len(Q)); e.to_mesh_clear(); o.modifiers.remove(md)
np.savez(out,names=np.array(arm),head=np.array([J[n][0] for n in arm]),tail=np.array([J[n][1] for n in arm]),parent=np.array([J[n][2] for n in arm]),scale=scale,**res)
print('DONE')

"""The engineer's carbine: short, with four rails round the barrel, sand-coloured furniture, a sliding butt and a small tube with a red dot"""
from common import *
def tube(g, z=88.0):
    """a tube one looks through; the dot hangs in the distance"""
    y = TOP
    g.slab('foot', [(z-26, y-6, 1.5), (z+26, y-6, 1.5), (z+26, y+4), (z-26, y+4)], -13.5, 13.5, 'alu2', bevel=1.0, sym=True, den=1.2); g.slab('riser', both([(0, y+2), (11.5, y+2), (8.0, y+10, 5), (10.5, y+24, 3), (0, y+24)]), z-21, z+21, 'matte', plane='front', bevel=1.1, seg=2, sym=True, den=1.3)
    p = [(-39, 14.6), (-39, 18.0), (-37.5, 19.0), (-30, 19.0), (-28.5, 17.4), (28.5, 17.4), (30, 19.0), (41, 19.0), (43, 18.0), (43, 14.6), (-39, 14.6)]; g.lathe('tube', p, 'matte', at=(0, EYE, z), n=48, sym=True, seam=False, den=1.5, flat=30)
    for zz in (z-30, z+34): g.lathe('pane', [(0, 14.8), (0.6, 14.8), (0.6, 0)], 'glass', at=(0, EYE, zz), n=32, seam=False)
    g.lathe('mark', [(0, 14.7), (0.2, 14.7), (0.2, 0)], 'mark', at=(0, EYE, z+22), n=32, seam=False)
    g.lathe('knob', [(0, 9.0), (4, 9.0), (4.6, 10.4), (13, 10.4), (14, 9.4), (14, 0)], 'alu2', at=(15, EYE, z+4), axis=(1, 0, 0), n=28, den=1.3); g.screw('kc', (29.0, EYE, z+4), (1, 0, 0), 6.4, 0.8, 'steel', 'slot')
    for k in range(10): q = 2*math.pi*k/10; g.lathe('grips', [(5.6, 0), (5.6, 1.1), (12.2, 1.1), (12.2, 0)], 'alu2', at=(15, EYE+10.2*math.sin(q), z+4+10.2*math.cos(q)), axis=(1, 0, 0), n=8, den=0.8)
    g.lathe('cap', [(0, 6.6), (4, 6.6), (4.8, 7.2), (9, 7.2), (10, 6.2), (10, 0)], 'alu2', at=(0, EYE+16.0, z+4), axis=(0, 1, 0), n=22, sym=False, den=1.2); g.screw('cs', (0, EYE+26, z+4), (0, 1, 0), 4.0, 0.6, 'steel', 'slot')
    for zz in (z-16, z+16): g.screw('nut', (13.5, y-1, zz), (1, 0, 0), 4.2, 3.0, 'steel', 'hex')
def design(g):
    b = BORE
    up = g.slab('upper', both([(0, 58), (11.5, 58), (19.6, 49.5), (19.6, 19), (16.5, 13), (0, 13)]), -60, 150, 'alu2', plane='front', bevel=1.1, seg=2, den=1.25)
    up.cut(g.slab('c', [(52, 28, 5), (116, 28, 5), (116, 47, 5), (52, 47, 5)], 12.5, 30, 'alu'), g.slab('c', [(-70, 62), (-70, 46), (-52, 46), (-44, 62)], -30, 30, 'alu'), g.slab('c', [(126, 30, 5), (156, 30), (156, 47), (126, 47, 5)], 17.8, 30, 'alu'), g.slab('c', [(126, 30, 5), (156, 30), (156, 47), (126, 47, 5)], -30, -17.8, 'alu'))
    bolt(g, 19.6, 40, 114, 29, 46, 'bare')
    g.slab('lid', [(54, 13.5, 2), (115, 13.5, 2), (115, 27, 1.5), (54, 27, 1.5)], 19.4, 21.2, 'steel', bevel=0.5); g.wire('hinge', [(20.6, 27.4, 50), (20.6, 27.4, 119)], 1.3, 'steel'); g.slab('kick', [(28, 26, 3), (46, 26, 2), (46, 46, 2), (36, 46, 4)], 18.4, 25, 'alu2', bevel=2.0, seg=2)
    g.lathe('press', [(0, 6.4), (10, 6.4), (11.5, 7.6), (16, 7.6), (17, 6.6), (17, 0)], 'steel', at=(17.0, 41, 22), axis=(0.72, 0.05, -0.70), n=24, den=1.2)     # pushes a stuck bolt home
    # the loading handle: a T behind the rail
    g.slab('T', both([(0, -63), (11, -63, 2), (24, -58, 3), (24, -49, 3), (11, -50), (0, -50)]), 49, 56.5, 'alu', plane='top', bevel=1.4, seg=2, sym=True, den=1.2); g.slab('Tl', [(-26, -60, 2), (-19, -60, 2), (-19, -46, 3), (-26, -46, 2)], 48, 57.4, 'steel', plane='top', bevel=0.8, den=1.2)
    # ---- four rails
    core = g.slab('guard', both([(0, 57.5), (12, 57.5), (19.8, 48.5), (19.8, 23.5), (12, 14.5), (0, 14.5)]), 152, 330, 'alu2', holes=[both([(0, 53), (10.4, 53), (16.6, 46), (16.6, 26), (10.6, 18), (0, 18)])], plane='front', bevel=1.0, sym=True, den=1.0); a = 43; cs = []
    for k in range(6):
        for up_ in (1, -1): c = g.slab('c', slot(172+k*28, 0, 17, 6.4), 8, 30, 'alu'); c.turn((0, 0, 1), -49*up_); c.shift(1.0, b+1.0*up_, 0); cs.append(c)
    core.cut(*cs)
    g.rail(-49, 327, TOP, 'alu2', den=1.0)
    for s in (1, -1): g.rail(156, 327, 0, 'alu2', at=(27.2*s, b), turn=90*s, den=0.9)
    r = g.rail(156, 327, 0, 'alu2', turn=180, den=0.9)
    for p in r: p.shift(0, 7.4, 0)
    # sand-coloured covers with ribs on three of them
    for name, t, off in (('coverR', 90, (0, b)), ('coverL', -90, (0, b)), ('coverB', 180, (0, 7.4-0+27.2))):
        q = g.slab(name, both([(0, 29.6), (12.2, 29.6), (14.0, 27.6), (14.0, 22.4), (11.4, 22.4), (11.4, 27.0), (0, 27.0)]), 172, 300, 'tan', plane='front', bevel=0.7, den=0.9); q.turn((0, 0, 1), t); q.shift(off[0], off[1], 0)
        q = g.slab(name+'r', both([(0, 31.0), (10.8, 31.0), (12.0, 29.4), (0, 29.4)]), 177, 181.6, 'tan', plane='front', bevel=0.45, den=0.9); q.turn((0, 0, 1), t); q.shift(off[0], off[1], 0); q.row(14, (0, 0, 9.0))
    g.slab('collar', both([(0, 57), (11, 57), (18.6, 48), (18.6, 24), (12, 15.6), (0, 15.6)]), 149, 153, 'dark', plane='front', sym=True)
    # ---- short barrel with three prongs
    g.lathe('barrel', [(140, 10), (330, 9.6), (331, 9.0), (392, 9.0), (393, 8.0), (408, 8.0)], 'steel', at=(0, b, 0), n=32, sym=True, seam=False); g.slab('gas', both([(0, 54), (6, 53), (10, 46), (12.6, 38), (9, 26), (0, 24)]), 332, 352, 'steel', plane='front', bevel=1.2, sym=True); g.lathe('pipe', [(300, 3.4), (334, 3.4)], 'steel', at=(0, 49, 0), n=14, sym=True, seam=False)
    m = g.lathe('brake', [(396, 8.0), (396, 10.4), (398, 11.4), (408, 11.4), (409.5, 10.2), (412, 10.2), (413.5, 11.0), (452, 11.0), (454, 9.6), (454, 6.6), (418, 5.6), (418, 0)], 'steel', at=(0, b, 0), n=36, den=1.1)
    m.cut(*[g.slab('c', [(422, b-2.6, 2.4), (470, b-2.6), (470, b+2.6), (422, b+2.6, 2.4)], 0, 20, 'steel').turn((0, 0, 1), t, (0, b, 0)) for t in (90, -30, 210)])
    folded(g, -38, 1); folded(g, 318, -1)
    # a box with a pointer on the rail, off to the side of what one sees
    g.slab('laser', arc([(236, TOP+1, 1), (292, TOP+1, 1), (292, TOP+17, 3), (284, TOP+20, 3), (236, TOP+20, 3)], 3), -20, 20, 'tan', bevel=1.8, seg=2, den=1.2); g.slab('lfoot', [(240, TOP-6, 1), (288, TOP-6, 1), (288, TOP+3), (240, TOP+3)], -13, 13, 'alu2', bevel=0.8, sym=True)
    for x, r in ((-11, 6.0), (11, 4.6)): g.lathe('eye', [(0, r+1.6), (3, r+1.6), (3, r), (1, r), (1, 0)], 'alu', at=(x, TOP+10.5, 291.5), axis=(0, 0, 1), n=22, den=1.2)
    g.slab('switch', rr(9, 6, 2, -10, TOP+11), 234.4, 236.6, 'rubber', plane='front', bevel=0.6); g.lathe('cell', [(0, 7.4), (2.4, 7.4), (3.2, 6.6), (3.2, 0)], 'alu', at=(10, TOP+10.5, 236.4), axis=(0, 0, -1), n=22); g.screw('ls', (20, TOP+8, 264), (1, 0, 0), 3, 1, 'steel', 'hex')
    # ---- the lower
    g.slab('lower', [(-60, 13.4), (149, 13.4), (149, 0), (144, -5), (66, -5), (-16, -5), (-50, -3, 3), (-60, 5, 3)], -16.4, 16.4, 'alu2', bevel=1.4, seg=2, den=1.25)
    w = g.slab('well', [(71, -2), (149, -2), (152, -34, 2), (148, -41, 2), (79, -41, 2), (75, -34, 2)], -15.8, 15.8, 'alu2', bevel=1.8, seg=2, den=1.1); l = g.slab('lip', arc([(74, -36, 2), (155, -36, 2), (156, -46, 3), (77, -44, 3)], 3), -18.4, 18.4, 'alu2', bevel=2.6, seg=2, sym=True)
    for p in (w, l): p.cut(g.slab('c', [(80, -62), (147.0, -62), (143, 6), (77.5, 6)], -12.4, 12.4, 'plastic'))
    for s in (-1, 1): g.slab('panel', arc([(88, -8, 3), (138, -8, 3), (142, -31, 3), (92, -31, 3)], 3), min(s*15.2, s*16.8), max(s*15.2, s*16.8), 'alu2', bevel=0.7, den=1.35)
    trigger(g, 'alu2', 78, 5.0); grip(g, 'tangrip', 'tan'); controls(g, 16.4, pins=((136, 6.5), (-46, 6.5)), body='alu2')
    # ---- a tube and the butt that slides on it
    g.lathe('ringnut', [(-68, 0), (-68, 17.0), (-61, 17.0), (-59.5, 16), (-59.5, 0)], 'steel', at=(0, 33, 0), n=12, sym=True, seam=False, den=1.0); g.lathe('tube', [(-236, 0), (-236, 13.6), (-234, 15.0), (-66, 15.0)], 'alu2', at=(0, 33, 0), n=36, sym=True, seam=False, den=0.8)
    g.slab('butt', arc([(-140, 53, 6), (-262, 53, 5), (-270, 40, 8), (-276, -64, 8), (-256, -68, 8), (-236, -40, 14), (-190, 2, 30), (-160, 10, 8), (-140, 14, 5)], 5), -17, 17, 'tan', holes=[arc([(-252, 10, 6), (-256, -36, 7), (-243, -30, 9), (-214, 2, 14), (-208, 10, 5)], 4)], bevel=4.0, seg=3, sym=True, den=0.7)
    g.slab('rest', arc([(-146, 50, 5), (-154, 57, 6), (-254, 57, 6), (-262, 50, 5), (-254, 40, 4), (-154, 40, 4)], 4), -19.5, 19.5, 'tan', bevel=4.6, seg=3, sym=True, den=0.7)
    g.slab('latch', arc([(-170, 16, 3), (-196, 3, 4), (-205, -9, 5), (-195, -10, 4), (-164, 8, 3)], 4), -6, 6, 'steel', bevel=1.2, seg=2, sym=True); pad(g, -268, -66, 52, 16.5, 8)
    tube(g); magazine(g, 'tan', style='waffle')
MARKS = dict(region=(-65, 160, -50, 62)); MARK = 'dot'

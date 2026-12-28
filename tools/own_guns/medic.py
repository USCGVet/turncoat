"""The medic's rifle: a long one with a rib over its whole length, iron sights on top of that, dark brown furniture and a steel magazine"""
from common import *
SEES = 101.0
def design(g):
    b = BORE
    # ---- a rounded receiver, the rib grows out of it
    up = g.slab('upper', arc(both([(0, 57), (9, 57, 3), (19, 49, 8), (20.5, 40, 6), (20.5, 20, 3), (17, 13), (0, 13)]), 4), -62, 168, 'alu', plane='front', bevel=1.1, seg=2, den=1.2)
    up.cut(g.slab('c', [(56, 28, 6), (118, 28, 6), (118, 46, 6), (56, 46, 6)], 13, 30, 'alu'), g.slab('c', slot(120, 40.5, 86, 6.0), 14, 30, 'alu'))
    bolt(g, 20.5, 44, 120, 28.5, 45.5, 'bare')
    g.slab('sledge', slot(150, 40.5, 24, 5.2), 14, 19.2, 'steel', bevel=0.6, bone=3); g.slab('arm', arc([(145, 36.5, 2), (156, 36.5, 3), (158, 44.5, 3), (147, 44.5, 2)], 3), 18.0, 31, 'steel', bevel=1.4, seg=2, bone=3, den=1.2)
    g.lathe('knob', [(0, 0), (0, 4.6), (2, 6.0), (9, 6.6), (13, 5.2), (14.5, 3.0), (14.5, 0)], 'steel', at=(28, 40.5, 152), axis=(1, 0.05, 0.10), n=22, bone=3, den=1.2)
    for s in (-1, 1): g.slab('rim', [(-58, 14.5, 1), (164, 14.5, 1), (164, 19.5, 1), (-58, 19.5, 1)], min(s*19.6, s*21.6), max(s*19.6, s*21.6), 'alu', bevel=0.7)
    for s in (-1, 1): g.slab('groove', slot(-14, 40, 62, 3.0), min(s*20.1, s*20.7), max(s*20.1, s*20.7), 'dark')
    # the rib: a low bridge with windows, straight from the rear sight to the front one
    holes = [[(z0+3, 60.5, 3), (z0+34, 60.5, 3), (z0+34, 73.5, 5), (z0+3, 73.5, 5)] for z0 in (4+k*39.5 for k in range(9))]
    g.slab('rib', arc([(-60, 54), (398, 54), (398, 66, 4), (386, 80, 6), (-8, 80, 10), (-24, 74, 8), (-60, 70, 8)], 4), -6.8, 6.8, 'alu', holes=holes, bevel=1.4, seg=2, sym=True, den=1.0)
    for k in range(38): g.slab('line', [(4+k*10, 79.4), (9+k*10, 79.4), (9+k*10, 80.9), (4+k*10, 80.9)], -5.0, 5.0, 'matte', bevel=0.35, sym=True, den=0.8)
    aperture(g, -38, 72, SEES, hole=8.2); post(g, 382, 78, SEES, r=11.0, wide=2.4, t=4.6)
    # ---- a round guard with ribs all round, dark brown
    L = [oval(172, 33, 21, 21), oval(176, 33, 24.5, 24.0)]
    for k in range(15):
        z = 178+k*13.2; L += [oval(z, 33, 24.5, 24.0), oval(z+7.4, 33, 24.5, 24.0), oval(z+8.6, 33, 23.1, 22.6), oval(z+12.0, 33, 23.1, 22.6)]
    L += [oval(377, 33, 24.5, 24.0), oval(388, 33, 23.5, 23.0), oval(392, 33, 20, 19.5)]; g.loft('guard', L, 'earth', sym=True, seam=0, flat=24, den=0.85)
    g.lathe('ring', [(166, 0), (166, 23.6), (168, 24.8), (173, 24.8), (175, 23.2), (175, 0)], 'steel', at=(0, 33.5, 0), n=40, sym=True, seam=False); g.slab('nose', arc(both([(0, 60), (8, 60, 3), (20, 48, 10), (20.5, 26, 14), (8, 13, 6), (0, 13)]), 5), 389, 402, 'steel', plane='front', bevel=1.6, seg=2, sym=True)
    # ---- a slim barrel, a lug below, a birdcage in front
    g.lathe('barrel', [(398, 9.6), (430, 9.6), (431, 8.8), (536, 8.4), (537, 7.8), (548, 7.8)], 'steel', at=(0, b, 0), n=32, sym=True, seam=False); g.slab('gas', both([(0, 52), (5.5, 51), (8, 46), (12.5, 41), (12.5, 30), (6, 25), (0, 25)]), 424, 456, 'steel', plane='front', bevel=1.2, seg=2, sym=True); g.slab('lug', [(430, 14, 2), (452, 14, 2), (452, 27), (430, 27)], -5, 5, 'steel', bevel=0.8, sym=True)
    m = g.lathe('brake', [(536, 7.8), (536, 10.0), (538, 11.0), (546, 11.0), (547.5, 9.9), (550, 9.9), (551.5, 10.8), (580, 11.2), (590, 10.4), (593, 8.6), (593, 4.6), (556, 4.2), (556, 0)], 'steel', at=(0, b, 0), n=36, den=1.1)
    m.cut(*[g.slab('c', slot(571, b, 24, 3.8), 0, 20, 'steel').turn((0, 0, 1), t, (0, b, 0)) for t in (90, 30, -30, 150, 210)]); loop(g, 438, 8)
    # ---- the lower
    g.slab('lower', [(-62, 13.4), (150, 13.4), (150, 2), (143, -5), (66, -5), (-16, -5), (-50, -3, 3), (-62, 5, 3)], -16.6, 16.6, 'alu', bevel=1.8, seg=2, den=1.2)
    w = g.slab('well', [(71, -2), (149, -2), (151, -24, 2), (147, -30, 2), (79, -30, 2), (74, -24, 2)], -15.8, 15.8, 'alu', bevel=1.8, seg=2, den=1.1); l = g.slab('lip', [(73, -27, 2), (152, -27, 2), (152, -33, 3), (75, -33, 3)], -17.4, 17.4, 'alu', bevel=2.0, seg=2, sym=True)
    for p in (w, l): p.cut(g.slab('c', [(79.5, -62), (148.0, -62), (143.6, 6), (77.0, 6)], -12.6, 12.6, 'alu'))
    trigger(g, 'alu', 78, 9.0); grip(g, 'earthgrip', 'earth'); controls(g, 16.6, pins=((138, 6.5), (-48, 6.5)), body='alu')
    # ---- the butt: one full piece, rounded, with a lid in its back
    def cut_(z, y0, y1, w_): return [(x, y, z) for x, y in arc([(-w_, y0, w_*0.9), (w_, y0, w_*0.9), (w_, y1, w_*0.8), (-w_, y1, w_*0.8)], 6)]
    st = [(-60, 6, 50, 17.0), (-74, 5, 51, 17.6), (-110, 0, 53, 17.8), (-160, -13, 55.5, 18.0), (-210, -31, 56.5, 18.6), (-260, -52, 57, 19.0), (-294, -67, 57, 19.0)]; g.loft('butt', [cut_(*q) for q in st], 'earth', sym=True, flat=50, den=0.6)
    g.slab('ferrule', [(-68, 53, 3), (-58, 53, 2), (-58, 3, 2), (-68, 1, 4)], -18.6, 18.6, 'steel', bevel=2.4, seg=2, sym=True); pad(g, -291, -67, 57, 18.6, 8); loop(g, -232, -47)
    for s in (-1, 1): g.lathe('eyelet', [(0, 0), (0, 8.4), (1.4, 8.4), (2.2, 7.4), (2.2, 5.0), (0.6, 4.4), (0.6, 0)], 'steel', at=(s*18.2, 20, -226), axis=(s, 0, 0), n=26, den=1.0)
    magazine(g, 'steel', 110, 186, 5.0, 24.0, style='steel', w=23.6)
MARKS = dict(region=(-65, 175, -35, 62))

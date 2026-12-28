"""The support's automatic rifle: a tall steel box, a long guard with cooling holes, a heavy grooved barrel, legs folded forward, iron sights"""
from common import *
SEES = 99.0
def design(g):
    b = BORE
    # ---- the receiver: a pressed steel box with a stepped roof
    up = g.slab('upper', both([(0, 58), (13.5, 58), (22.5, 49), (22.5, 14), (18.5, 9.5), (0, 9.5)]), -66, 186, 'steel', plane='front', bevel=1.3, seg=2, den=1.15)
    up.cut(g.slab('c', [(50, 28, 4), (124, 28, 4), (124, 47.5, 4), (50, 47.5, 4)], 15, 32, 'steel'), g.slab('c', slot(136, 41, 78, 6.4), -32, -17.5, 'steel'), g.slab('c', slot(4, 41, 74, 5.0), 21.3, 32, 'steel'), g.slab('c', slot(4, 24, 74, 5.0), 21.3, 32, 'steel'), g.slab('c', slot(4, 41, 74, 5.0), -32, -21.3, 'steel'), g.slab('c', slot(150, 24, 48, 5.0), 21.3, 32, 'steel'))
    bolt(g, 22.5, 42, 122, 29, 46.5, 'bare')
    g.slab('lid', [(52, 13, 2), (122, 13, 2), (122, 26.5, 1.5), (52, 26.5, 1.5)], 22.3, 24.2, 'steel', bevel=0.5); g.wire('hinge', [(23.6, 26.8, 48), (23.6, 26.8, 126)], 1.4, 'steel')
    g.slab('kick', [(26, 26, 3), (45, 26, 2), (45, 47, 2), (34, 47, 4)], 21, 28.5, 'steel', bevel=2.2, seg=2)
    for s in (-1, 1):
        for z in (-54, 46.5, 132, 176): g.screw('rivet', (s*22.4, 18.5, z), (s, 0, 0), 2.6, 1.3, 'steel', 'dome', n=14)
    # the loading handle: a folding hook on the left
    g.slab('sledge', slot(160, 41, 28, 5.6), -21.4, -16, 'steel', bevel=0.6, bone=3); g.slab('hook', arc([(158, 36.5, 2), (170, 36.5, 3), (170, 45.5, 3), (158, 45.5, 2)], 3), -31, -20.5, 'steel', bevel=1.5, seg=2, bone=3, den=1.2)
    g.lathe('knob', [(0, 0), (0, 5.0), (2, 6.2), (11, 6.2), (13.5, 4.4), (13.5, 0)], 'plastic', at=(-30, 41, 164), axis=(-1, 0.05, 0.18), n=22, bone=3, den=1.2)
    # ---- the guard: olive, with holes for the air, a steel tunnel inside
    O = both([(0, 57), (13.5, 57), (25.5, 45), (25.5, 17), (15.5, 4.5), (0, 4.5)]); I = both([(0, 52), (11.5, 52), (22.3, 42.6), (22.3, 18.6), (14, 7.8), (0, 7.8)]); h = g.slab('guard', O, 188, 452, 'olive', holes=[I], plane='front', bevel=1.7, seg=2, sym=True, den=1.0); a = math.degrees(math.atan2(-12.5, 10)); cs = []
    for k in range(9): cs.append(g.slab('c', slot(212+k*27, 37.5, 15, 8.4), 10, 40, 'olive'))
    for k in range(8): cs.append(g.slab('c', slot(225.5+k*27, 24.5, 15, 8.4), 10, 40, 'olive'))
    h.cut(*cs)
    for z in (192, 444): g.slab('band', both([(0, 57.8), (13.9, 57.8), (26.4, 45.3), (26.4, 16.6), (15.9, 3.6), (0, 3.6)]), z-4.5, z+4.5, 'steel', plane='front', bevel=0.9, sym=True)
    for k in range(11): g.slab('tread', both([(0, 5.6), (14.6, 5.6), (15.6, 4.2), (14.6, 3.2), (0, 3.2)]), 222+k*18, 229+k*18, 'olive', plane='front', bevel=0.5, sym=True, den=0.8)
    g.lathe('tunnel', [(186, 17.5), (452, 17.5)], 'dark', at=(0, b, 0), n=24, sym=True, seam=False, den=0.5)
    g.rail(-58, 450, TOP, 'steel', den=0.95)
    # ---- heavy barrel with grooves, gas block, front sight, slotted brake
    B = g.lathe('barrel', [(446, 13.2), (470, 13.2), (472, 11.8), (628, 11.0), (629, 9.6), (650, 9.6)], 'steel', at=(0, b, 0), n=40, seam=False, sym=True, den=0.95); flutes(g, B, 6, 11.3, 556, 616)
    g.slab('gas', both([(0, 59), (7, 57), (9.5, 50), (15.5, 42), (15.5, 29), (9, 22), (0, 22)]), 494, 534, 'steel', plane='front', bevel=1.4, seg=2, sym=True); g.lathe('valve', [(534, 5.4), (546, 5.4), (547.5, 4.4), (547.5, 0)], 'steel', at=(0, 50.5, 0), n=20, sym=True, seam=False); g.lathe('pipe', [(450, 4.2), (496, 4.2)], 'steel', at=(0, 50.5, 0), n=16, sym=True, seam=False)
    post(g, 512, 57, SEES, r=12.0, wide=2.6, t=5.5)
    m = g.lathe('brake', [(638, 9.6), (638, 11.8), (641, 13.2), (650, 13.2), (651.5, 12.2), (654, 12.2), (655.5, 13.2), (706, 13.2), (710, 11.0), (710, 4.4), (664, 3.8), (664, 0)], 'steel', at=(0, b, 0), n=40, den=1.0)
    cs = []
    for t in (90, 45, -45, 135, 225, 0, 180): c = g.slab('c', slot(680, b, 40, 5.2), 0, 22, 'steel').turn((0, 0, 1), t, (0, b, 0)); cs.append(c)
    m.cut(*cs); bipod(g, 470, 9, n=186)
    # ---- rear sight on a raised foot
    aperture(g, -36, TOP, SEES, hole=8.2)
    # ---- the lower and its magazine
    g.slab('lower', [(-66, 10.5), (156, 10.5), (156, -1), (150, -6), (66, -6), (-16, -6), (-52, -4, 3), (-66, 4, 3)], -18.2, 18.2, 'plastic', bevel=1.6, seg=2, den=1.15)
    w = g.slab('well', [(70, -3), (155, -3), (157, -34, 2), (153, -40, 2), (78, -40, 2), (74, -34, 2)], -17, 17, 'plastic', bevel=2.0, seg=2, den=1.1); l = g.slab('lip', [(72, -36, 2), (159, -36, 2), (158, -44, 3), (76, -44, 3)], -19, 19, 'plastic', bevel=2.4, seg=2, sym=True)
    for p in (w, l): p.cut(g.slab('c', [(80, -62), (147.5, -62), (143, 6), (77.5, 6)], -12.6, 12.6, 'plastic'))
    for s in (-1, 1): g.slab('panel', arc([(84, -9, 3), (146, -9, 3), (146, -31, 3), (86, -31, 3)], 3), min(s*16.4, s*18.0), max(s*16.4, s*18.0), 'plastic', bevel=0.7, den=1.3)
    trigger(g); grip(g); controls(g, 18.2, pins=((143, 3), (-52, 3)))
    # ---- the butt: a solid wedge with a hold for the left hand
    g.slab('hinge', [(-84, 54, 3), (-64, 54, 2), (-64, 2, 2), (-84, 4, 4)], -17.5, 17.5, 'steel', bevel=1.8, seg=2, sym=True); g.screw('lock', (17.3, 30, -75), (1, 0, 0), 5.4, 2.4, 'steel', 'pin', n=24).twin()
    g.slab('butt', arc([(-70, 53, 2), (-120, 57, 30), (-290, 57, 8), (-300, 40, 10), (-300, -72, 9), (-268, -74, 12), (-252, -46, 12), (-216, -34, 24), (-168, -26, 40), (-120, 0, 40), (-70, 5, 2)], 5), -17.0, 17.0, 'olive', bevel=5.0, seg=3, sym=True, den=0.6)
    for s in (-1, 1): g.slab('side', arc([(-106, 42, 8), (-272, 42, 8), (-272, 8, 10), (-226, -8, 16), (-160, -2, 30), (-106, 20, 14)], 4), min(s*16.6, s*18.4), max(s*16.6, s*18.4), 'olive', bevel=1.2, den=0.6)
    pad(g, -298, -72, 55, 17.5); loop(g, -240, -44)
    magazine(g, 'steel', 110, 214, 4.0, 25.0, style='steel', w=23.8)
MARKS = dict(region=(-70, 190, -60, 62)); FAR = 3400

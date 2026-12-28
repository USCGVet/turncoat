"""The sniper's rifle: loads itself, a long smooth tube round a heavy barrel, a big telescope, legs, a butt that fits everybody"""
from common import *
def scope(g):
    """the telescope: eyepiece, wheels, a hood in front. Its glass is dark: one looks through it only in the picture of the sight"""
    y = EYE; at = (0, y, 0); k = dict(at=at, sym=True, seam=False, flat=34)
    g.lathe('eyepiece', [(-96, 19.6), (-96, 22.4), (-94, 23.4), (-78, 23.4), (-76, 22.2), (-52, 22.2), (-38, 18.6), (-34, 17.4), (-30, 17.4), (-30, 15), (-96, 19.6)], 'alu', n=48, den=1.2, **k); g.lathe('rubber', [(-100, 19.0), (-100, 23.0), (-97, 24.6), (-86, 24.6), (-84.5, 23.4), (-96, 19.4), (-100, 19.0)], 'rubber', n=48, den=1.1, **k)
    for i in range(24): q = 2*math.pi*(i+0.5)/24; g.lathe('gr', [(-72, 0), (-72, 1.2), (-55, 1.2), (-55, 0)], 'alu', at=(22.2*math.cos(q), y+22.2*math.sin(q), 0), n=6, den=0.6)
    g.lathe('zoom', [(-33, 17.4), (-33, 20.0), (-31.5, 21.0), (-18, 21.0), (-16.5, 20.0), (-16.5, 17.0)], 'alu2', n=48, den=1.1, **k); g.slab('fin', [(-30, y+20, 1), (-19, y+20, 1), (-21, y+27, 2), (-28, y+27, 2)], -2.4, 2.4, 'alu2', bevel=0.8, sym=True)
    g.lathe('tube', [(-32, 17.0), (150, 17.0), (186, 27.5), (196, 30.0), (252, 30.0), (253.5, 29.0), (256, 29.0), (257, 30.6), (306, 30.6), (308, 29.6), (308, 27.4), (262, 27.0)], 'alu', n=48, den=1.0, **k)
    g.lathe('front', [(258, 27.2), (262, 25.0), (264.5, 17.0), (265.5, 0)], 'lens', n=40, **k); g.lathe('back', [(-88, 19.8), (-90.5, 14), (-91.5, 0)], 'lens', n=36, **k)
    # the saddle with its three wheels
    g.slab('saddle', arc([(54, y-20, 6), (98, y-20, 6), (98, y+20, 6), (54, y+20, 6)], 4), -19.5, 19.5, 'alu', bevel=5, seg=3, sym=True, den=1.1)
    def wheel(name, axis, at_, r, h): g.lathe(name, [(0, r*0.80), (3, r*0.80), (3.6, r*0.72), (5, r*0.72), (5.8, r*0.94), (6.6, r), (h-1.4, r), (h, r*0.92), (h, 0)], 'alu2', at=at_, axis=axis, n=36, den=1.2)
    wheel('high', (0, 1, 0), (0, y+18, 76), 16.0, 25); wheel('side', (1, 0, 0), (18, y, 76), 15.0, 22); wheel('focus', (-1, 0, 0), (-18, y, 76), 17.0, 17)
    for i in range(20):
        q = 2*math.pi*i/20
        g.lathe('gr', [(8, 0), (8, 1.0), (22.4, 1.0), (22.4, 0)], 'alu2', at=(16*math.cos(q), y+18, 76+16*math.sin(q)), axis=(0, 1, 0), n=6, den=0.6); g.lathe('gr', [(8, 0), (8, 1.0), (19.4, 1.0), (19.4, 0)], 'alu2', at=(18, y+15*math.sin(q), 76+15*math.cos(q)), axis=(1, 0, 0), n=6, den=0.6)
    g.screw('coin', (0, y+43, 76), (0, 1, 0), 6.0, 0.8, 'steel', 'slot'); g.screw('coin', (40, y, 76), (1, 0, 0), 5.6, 0.8, 'steel', 'slot')
    # two rings on the rail
    for z in (20, 128):
        g.lathe('clamp', [(z-11, 16.6), (z-11, 21.0), (z-10, 22.0), (z+10, 22.0), (z+11, 21.0), (z+11, 16.6)], 'alu2', at=at, n=40, sym=True, seam=False, den=1.1)
        g.slab('block', both([(0, TOP-6), (13.8, TOP-6, 1), (13.8, TOP+4, 2), (10, TOP+10, 4), (12, y-12, 3), (0, y-12)]), z-11, z+11, 'alu2', plane='front', bevel=1.0, seg=2, sym=True, den=1.1)
        for s in (-1, 1): g.slab('ear', arc([(z-10.5, y-5, 2), (z+10.5, y-5, 2), (z+10.5, y+5, 2), (z-10.5, y+5, 2)], 3), min(s*19, s*25), max(s*19, s*25), 'alu2', bevel=1.2, den=1.0); [g.screw('rs', (s*22, y+4.6, z+o), (0, 1, 0), 2.4, 1.0, 'steel', 'hex', n=14) for o in (-6, 6)]
        g.screw('nut', (13.8, TOP-1, z), (1, 0, 0), 5.0, 4.0, 'steel', 'hex')
def design(g):
    b = BORE
    up = g.slab('upper', both([(0, 58), (12.5, 58), (21.5, 49), (21.5, 16), (18, 10.5), (0, 10.5)]), -64, 194, 'alu', plane='front', bevel=1.3, seg=2, den=1.1)
    up.cut(g.slab('c', [(46, 27, 4), (128, 27, 4), (128, 48, 4), (46, 48, 4)], 14, 30, 'alu'), g.slab('c', [(140, 24, 6), (200, 24), (200, 46), (140, 46, 6)], 19.6, 30, 'alu'), g.slab('c', [(140, 24, 6), (200, 24), (200, 46), (140, 46, 6)], -30, -19.6, 'alu'), g.slab('c', slot(0, 30, 84, 12), -30, -19.8, 'alu'))
    bolt(g, 21.5, 36, 126, 28, 47, 'bare'); g.slab('kick', [(22, 26, 3), (42, 26, 2), (42, 48, 2), (31, 48, 4)], 20, 27, 'alu', bevel=2.2, seg=2)
    g.slab('lid', [(48, 12, 2), (127, 12, 2), (127, 26, 1.5), (48, 26, 1.5)], 21.3, 23.1, 'steel', bevel=0.5); g.wire('hinge', [(22.6, 26.4, 44), (22.6, 26.4, 131)], 1.4, 'steel')
    g.slab('T', both([(0, -68), (12, -68, 2), (26, -63, 3), (26, -53, 3), (12, -54), (0, -54)]), 48, 56.5, 'alu2', plane='top', bevel=1.4, seg=2, sym=True, den=1.2)
    # ---- the guard: a smooth tube with rows of openings, olive
    h = g.lathe('guard', [(196, 22.6), (196, 25.4), (198.5, 27.0), (498, 27.0), (504, 24.6), (504, 21.6), (498, 23.6), (199, 23.6), (196, 22.6)], 'odpaint', at=(0, 33, 0), n=48, sym=True, seam=False, den=0.95, flat=26); cs = []
    for k in range(6):
        for t in (90, 135): c = g.slab('c', slot(238+k*42, 0, 26, 7.0), 14, 40, 'alu'); c.turn((0, 0, 1), t-90 if t == 90 else -45); c.shift(0, 33, 0); cs.append(c)
    h.cut(*cs); g.lathe('nut', [(190, 0), (190, 25.6), (191, 26.6), (196.5, 26.6), (197.5, 25.6), (197.5, 0)], 'alu2', at=(0, 33, 0), n=48, sym=True, seam=False)
    g.slab('spine', both([(0, 54), (12, 54), (12, 59.5), (0, 59.5)]), 194, 497, 'alu', plane='front', bevel=0.6, sym=True, den=0.8); g.rail(-52, 495, TOP, 'alu', den=0.9)
    # ---- a heavy grooved barrel, a brake with two chambers
    B = g.lathe('barrel', [(300, 12.6), (520, 12.4), (522, 11.6), (716, 10.8), (717, 9.6), (730, 9.6)], 'steel', at=(0, b, 0), n=40, sym=True, seam=False, den=0.85); flutes(g, B, 6, 11.4, 530, 690, 4.8, 1.8)
    m = g.slab('brake', arc(both([(0, b-13.5), (10, b-13.5, 5), (14.5, b-6, 5), (14.5, b+6, 5), (10, b+13.5, 5), (0, b+13.5)]), 4), 722, 792, 'steel', plane='front', bevel=2.2, seg=2, den=1.0)
    m.cut(*[g.slab('c', arc([(z, b-9, 3), (z+17, b-9, 3), (z+12, b+9, 3), (z-5, b+9, 3)], 3), -30, 30, 'steel') for z in (742, 768)], g.lathe('c', [(730, 5.2), (800, 5.2)], 'steel', at=(0, b, 0), n=20))
    g.lathe('mouth', [(792.4, 5.2), (792.4, 7.4), (791.4, 7.6), (760, 5.2)], 'dark', at=(0, b, 0), n=24, seam=False); g.lathe('jam', [(712, 9.6), (712, 13.4), (713.2, 14.4), (720.5, 14.4), (721.7, 13.4), (721.7, 0)], 'steel', at=(0, b, 0), n=36, seam=False); bipod(g, 474, -1, n=200, x=14)
    # ---- the lower
    g.slab('lower', [(-64, 11), (164, 11), (164, -1), (157, -6), (66, -6), (-16, -6), (-51, -4, 3), (-64, 4, 3)], -17.8, 17.8, 'alu', bevel=1.7, seg=2, den=1.1)
    w = g.slab('well', [(68, -3), (163, -3), (165, -32, 2), (161, -39, 2), (76, -39, 2), (71, -32, 2)], -17.4, 17.4, 'alu', bevel=2.0, seg=2, den=1.05); l = g.slab('lip', [(70, -35, 2), (168, -35, 2), (167, -43, 3), (74, -43, 3)], -19.6, 19.6, 'alu', bevel=2.4, seg=2, sym=True)
    for p in (w, l): p.cut(g.slab('c', [(77, -62), (158.0, -62), (155, 6), (75, 6)], -14.2, 14.2, 'alu'))
    for s in (-1, 1): g.slab('panel', arc([(82, -9, 3), (152, -9, 3), (153, -30, 3), (86, -30, 3)], 3), min(s*16.8, s*18.3), max(s*16.8, s*18.3), 'alu', bevel=0.7, den=1.3)
    trigger(g, 'alu', 76, 7.0); grip(g, 'grip', 'plastic'); controls(g, 17.8, pins=((148, 3), (-50, 3)), body='alu')
    # ---- the butt: a spine, a cheek rest on two posts, a plate one can move
    g.lathe('stub', [(-104, 0), (-104, 16.4), (-62, 16.4), (-61, 15), (-61, 0)], 'alu', at=(0, 33, 0), n=36, sym=True, seam=False)
    g.slab('butt', arc([(-80, 50, 6), (-150, 52, 12), (-276, 52, 6), (-282, 44, 6), (-282, -66, 8), (-262, -70, 10), (-244, -46, 12), (-200, -22, 30), (-150, -8, 40), (-80, 13, 6)], 5), -17.5, 17.5, 'odpaint', holes=[arc([(-262, 30, 8), (-262, -26, 10), (-236, -16, 20), (-196, 4, 24), (-150, 12, 10), (-150, 30, 8)], 5)], bevel=4.6, seg=3, sym=True, den=0.6)
    for z in (-168, -246): g.lathe('postc', [(44, 5.0), (68, 5.0)], 'bare', at=(0, 0, z), axis=(0, 1, 0), n=18, den=0.8)
    g.slab('cheek', arc([(-140, 62, 5), (-150, 72, 7), (-262, 72, 7), (-272, 62, 5), (-264, 57, 3), (-148, 57, 3)], 4), -19.0, 19.0, 'odpaint', bevel=5.0, seg=3, sym=True, den=0.6); g.lathe('cw', [(0, 0), (0, 8.6), (1, 9.4), (6, 9.4), (7, 8.4), (7, 0)], 'steel', at=(17.0, 44, -168), axis=(1, 0, 0), n=24)
    for yy in (30, -44): g.lathe('rod', [(-300, 4.4), (-276, 4.4)], 'bare', at=(0, yy, 0), n=16, sym=True, seam=False, den=0.7)
    for k in range(2): g.slab('plate', arc([(-284.5-k*5.6, 50, 4), (-284.5-k*5.6, -66, 4), (-289-k*5.6, -66, 4), (-289-k*5.6, 50, 4)], 2), -15, 15, 'alu', bevel=1.0, sym=True, den=0.6)
    pad(g, -295, -70, 54, 17.5, 9); g.slab('hookrail', [(-243, -43), (-203, -21), (-199, -28), (-239, -50)], -6, 6, 'alu2', bevel=0.8, sym=True); loop(g, -178, -21)
    scope(g); magazine(g, 'steel', 116, 152, 3.0, 0.0, d=(-38.5, 39.5), w=26.4, style='steel', big=1.26)
MARKS = dict(region=(-68, 200, -60, 62)); FAR = 3800

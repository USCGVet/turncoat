"""The assault rifle: a short rifle of our own with a one-piece top, a free handguard with long openings and a holographic sight"""
from kit import *
from common import filled
BORE = 36.0; TOP = 67.4; EYE = 107.5       # heights: barrel, top of the rail, middle of the sight's window
def sight(g, z=74.0):
    """a holographic sight with a hood of its own, clamped to the rail"""
    y = TOP
    g.slab('foot', [(z-46, y-6, 1.5), (z+46, y-6, 1.5), (z+46, y+4), (z-46, y+4)], -13.5, 13.5, 'alu2', bevel=1.0, sym=True, den=1.2)
    b = g.slab('house', [(z-50, y+2), (z+50, y+2), (z+50, y+18, 5), (z+12, y+21, 3), (z-30, y+21, 5), (z-50, y+15, 4)], -23, 23, 'matte', bevel=2.6, seg=3, sym=False, den=1.5)
    b.cut(g.slab('c', slot(z+2, y+11.5, 46, 5.0), 21.6, 30, 'alu'), g.slab('c', slot(z+2, y+11.5, 46, 5.0), -30, -21.6, 'alu'))
    # the hood: a frame round the window, leaning a little
    out = both([(0, y+17), (24.5, y+17, 2), (24.5, y+50, 7), (17, y+60.5, 5), (0, y+60.5)]); hole = both([(0, y+24), (17.6, y+24, 4), (17.6, y+48, 5), (12.5, y+54.8, 4), (0, y+54.8)])
    h = g.slab('hood', out, z+6, z+42, 'matte', holes=[hole], bevel=1.6, seg=2, plane='front', sym=True, den=1.5); k = 0.10
    h.move(Matrix(((1, 0, 0, 0), (0, 1, k, -k*(y+17)*MM), (0, 0, 1, 0), (0, 0, 0, 1))))
    for i, zz in enumerate((z+13, z+24, z+35)): g.slab('rib', both([(0, y+60), (13, y+60), (11, y+62.2), (0, y+62.2)]), zz+4.2-1.8, zz+4.2+1.8, 'alu', plane='front', bevel=0.5, sym=True)
    for zz in (z+12.5, z+40.5):
        q = g.slab('pane', both([(0, y+23.4), (18.2, y+23.4), (18.2, y+49), (12.8, y+55.4), (0, y+55.4)]), zz, zz+0.8, 'glass', plane='front', sym=False); q.move(Matrix(((1, 0, 0, 0), (0, 1, k, -k*(y+17)*MM), (0, 0, 1, 0), (0, 0, 0, 1))))
    # the mark hangs far away; this is only the pane through which one sees it (the shader draws it)
    q = g.slab('mark', both([(0, y+24.4), (17.2, y+24.4), (17.2, y+48), (12.2, y+54.4), (0, y+54.4)]), z+26, z+26.2, 'mark', plane='front', sym=False); q.move(Matrix(((1, 0, 0, 0), (0, 1, k, -k*(y+17)*MM), (0, 0, 1, 0), (0, 0, 0, 1))))
    # the back: two rubber keys, a lamp; at the side a lever and the lid of the battery
    for x in (-10.5, 10.5): g.slab('key', rr(14.5, 6.6, 2.6, x, y+10.4), z-51.6, z-48, 'rubber', plane='front', bevel=0.9, seg=2, den=1.6)
    for x, w, t in ((-10.5, 5.0, 1.1), (10.5, 5.0, 1.1), (10.5, 1.1, 5.0)): g.slab('sign', rr(w, t, 0.2, x, y+10.4), z-51.75, z-51.4, 'white', plane='front')
    g.lathe('lid', [(0, 0), (0, 8.6), (3.4, 8.6), (4.4, 7.8), (4.4, 0)], 'alu2', at=(22.6, y+10.5, z+34), axis=(1, 0, 0), n=28, den=1.2); g.screw('coin', (27.0, y+10.5, z+34), (1, 0, 0), 5.6, 0.8, 'steel', 'slot')
    g.slab('lever', [(z-24, y-5, 2), (z+16, y-5, 2), (z+22, y+1.5, 2), (z+16, y+3, 1), (z-24, y+3, 2)], -17.6, -13.2, 'steel', bevel=0.9, den=1.2); g.screw('pivot', (-17.6, y-1, z-17), (-1, 0, 0), 4.0, 1.6, 'steel', 'hex')
    for zz in (z-30, z+30): g.screw('nut', (13.5, y-1, zz), (1, 0, 0), 4.2, 3.0, 'steel', 'hex')
    for x in (-19, 19): g.screw('s', (x, y+19.6, z-12), (0, 1, 0), 2.0, 1.0, 'steel', 'hex')

def design(g):
    b = BORE
    # ---- the top: one piece from the butt to the front
    up = g.slab('upper', both([(0, 58), (12, 58), (20.5, 48.5), (20.5, 18), (18, 13), (0, 13)]), -62, 171, 'alu', plane='front', bevel=1.0, den=1.25)
    up.cut(g.slab('c', [(54, 29, 3), (120, 29, 3), (120, 47.5, 3), (54, 47.5, 3)], 13.5, 30, 'alu'), g.slab('c', slot(122, 40.5, 92, 6.2), -30, -15.5, 'alu'), g.slab('c', [(-70, 62), (-70, 50), (-54, 50), (-50, 62)], -30, 30, 'alu'))
    g.slab('step', [(-58, 14.5, 1), (166, 14.5, 1), (166, 20, 1), (-58, 20, 1)], -21.6, 21.6, 'alu', bevel=0.7, sym=True)
    # bolt with its claw, a brass-coloured rub mark behind it, the lid under the opening
    g.slab('bolt', [(40, 29.6), (118.5, 29.6), (118.5, 47), (40, 47)], 0, 15.6, 'bare', bevel=1.4, seg=2, bone=3, den=1.1); g.slab('claw', [(96, 41, 1), (117, 41, 1), (117, 45, 1), (96, 45, 1)], 15.2, 16.6, 'steel', bevel=0.4, bone=3); g.lathe('bolt2', [(118, 7.2), (121, 7.2)], 'bare', at=(9, b, 0), n=20, bone=3)
    for k in range(4): g.slab('cut', [(47+k*7, 31.5), (50+k*7, 31.5), (50+k*7, 45), (47+k*7, 45)], 15.2, 16.1, 'dark', bone=3)
    g.slab('lid', [(55, 14.5, 2), (119, 14.5, 2), (119, 28, 1.5), (55, 28, 1.5)], 20.4, 22.2, 'steel', bevel=0.5); g.wire('hinge', [(21.6, 28.2, 52), (21.6, 28.2, 122)], 1.3, 'steel'); g.slab('kick', [(30, 27, 3), (47, 27, 2), (47, 46, 2), (38, 46, 4)], 19, 26, 'alu', bevel=2.2, seg=2)
    # the handle that loads it, on the left
    g.slab('sledge', slot(122+30, 40.5, 26, 5.4), -19.0, -14, 'steel', bevel=0.6, bone=3)
    g.lathe('knob', [(0, 3.4), (3, 3.4), (3.6, 4.6), (8, 4.6), (8.5, 4.1), (9.5, 4.1), (10, 4.6), (12, 4.6), (12.5, 4.1), (13.5, 4.1), (14, 4.6), (16, 4.6), (16.5, 4.1), (17.5, 4.1), (18, 4.6), (20.5, 4.6), (22, 3.4), (22, 0)], 'steel', at=(-18, 40.5, 156), axis=(-1, 0.12, 0.30), n=20, bone=3, den=1.3)
    # ---- handguard with long openings, the barrel shows through them
    O = both([(0, 58), (12, 58), (22.5, 46.5), (22.5, 26), (12.5, 9.5), (0, 9.5)]); I = both([(0, 53), (10.6, 53), (19.4, 44), (19.4, 27.5), (11, 12.6), (0, 12.6)])
    h = g.slab('guard', O, 173, 404, 'alu', holes=[I], plane='front', bevel=1.1, seg=2, sym=True, den=1.1); a = math.degrees(math.atan2(-10, 16.5)); cs = []
    for k in range(5):
        z = 201+k*41
        c = g.slab('c', slot(z, 36.2, 30, 7.6), 10, 40, 'alu'); cs.append(c)
        c = g.slab('c', slot(z, 0, 30, 7.6), -8, 12, 'alu'); c.turn((0, 0, 1), a); c.shift(17.5, 17.7, 0); cs.append(c)
    cs.append(g.slab('c', [(374, 0), (420, 0), (420, 58), (399, 58)], -40, 40, 'alu')); h.cut(*cs)
    for z in (180.5, 391): g.screw('hs', (22.2, 36.2 if z < 300 else 45.5, z), (1, 0, 0), 3.0, 1.4, 'steel', 'hex').twin()
    g.slab('collar', both([(0, 57.5), (11.5, 57.5), (21.3, 47), (21.3, 24), (13, 11), (0, 11)]), 170, 174, 'dark', plane='front', sym=True)
    g.rail(-51, 401, TOP, 'alu', den=1.0)
    # ---- barrel and brake
    g.lathe('barrel', [(120, 11), (300, 10.4), (300, 9.4), (430, 9.4), (431, 8.6), (489, 8.6)], 'steel', at=(0, b, 0), sym=True, seam=False, n=32); g.slab('gas', both([(0, 58-6), (6, 52), (9, 46), (12, 36), (8, 26), (0, 24)]), 292, 318, 'steel', plane='front', bevel=1, sym=True); g.lathe('pipe', [(150, 3.4), (292, 3.4)], 'steel', at=(0, 49.5, 0), sym=True, seam=False, n=14)
    m = g.lathe('brake', [(486, 8.6), (486, 10.2), (489, 11.4), (497, 11.4), (498, 10.6), (500, 10.6), (501, 11.4), (548, 11.4), (551, 9.8), (551, 4.0), (512, 3.4), (512, 0)], 'steel', at=(0, b, 0), sym=False, n=36, den=1.1)
    m.cut(*[g.slab('c', slot(525, b, 34, 4.4), -20 if k else 0, 0 if k else 20, 'steel').turn((0, 0, 1), t, (0, b, 0)) for k, t in ((0, 35), (0, -25), (1, -35), (1, 25))], g.slab('c', slot(525, b, 34, 4.4), 0, 20, 'steel').turn((0, 0, 1), 90, (0, b, 0)))
    # ---- folding sights, lying down
    for z, s in ((-41, 1), (372, -1)):
        g.slab('flap', [(z-7, TOP-4, 1), (z+7, TOP-4, 1), (z+7, TOP+6.5, 2.5), (z-7, TOP+6.5, 2.5)], -12.5, 12.5, 'steel', bevel=0.8, sym=True); g.slab('leaf', [(z+s*4, TOP+1.2), (z+s*30, TOP+1.2, 1), (z+s*30, TOP+5.2, 1.5), (z+s*4, TOP+5.8)][::s], -8.5, 8.5, 'steel', bevel=0.6, sym=True); g.screw('fp', (12.5, TOP+2, z), (1, 0, 0), 2.6, 1.2, 'steel', 'slot'); g.lathe('ear', [(0, 5.2), (3, 5.2), (3.6, 4.6), (3.6, 0)], 'steel', at=(-12.4, TOP+1.5, z), axis=(-1, 0, 0), n=20)
    # ---- the lower
    g.slab('lower', [(-63, 13.6), (151, 13.6), (151, 1), (146, -5), (66, -5), (-16, -5), (-50, -3, 3), (-63, 5, 3)], -16.6, 16.6, 'plastic', bevel=1.6, seg=2, den=1.25)
    w = g.slab('well', [(71, -2), (151, -2), (155, -41, 2), (151, -47, 2), (79, -47, 2), (75, -41, 2)], -16, 16, 'plastic', bevel=2.0, seg=2, den=1.1); g.slab('lip', [(72, -44, 2), (158, -44, 2), (157, -51.5, 3), (75, -51.5, 3)], -18, 18, 'plastic', bevel=2.4, seg=2, sym=True)
    for p in (w, g.parts[-1]): p.cut(g.slab('c', [(80, -62), (147.5, -62), (143, 6), (77.5, 6)], -12.4, 12.4, 'plastic'))
    for k in range(5): g.slab('rib', [(151.5-(-8-k*6)*0.0+k*0.6, -9-k*6.4), (156.0+k*0.6, -10-k*6.4), (156.2+k*0.6, -12.6-k*6.4), (151.5+k*0.6, -13.6-k*6.4)], -11, 11, 'plastic', bevel=0.5, sym=True)
    for s in (-1, 1): g.slab('panel', [(86, -10, 3), (140, -10, 3), (143, -36, 3), (90, -36, 3)], min(s*15.4, s*17.3), max(s*15.4, s*17.3), 'plastic', bevel=0.8, seg=1, den=1.35)
    # ---- trigger and its guard
    g.slab('hoop', [(78, -3), (78, -43.5, 7), (6, -43.5, 9), (-8, -30, 6), (-8, -3)], -6.2, 6.2, 'plastic', holes=[[(71, -6, 2), (71, -36.5, 7), (10, -36.5, 9), (4.5, -26, 6), (4.5, -6, 2)]], bevel=1.7, seg=2, sym=True)
    g.slab('trigger', arc([(35, -1), (47, -1), (44.6, -9, 14), (45.6, -19, 16), (51.5, -28.5, 1.4), (47.5, -30.5, 1.8), (40, -21, 14), (36.5, -10, 14)], 5), -3.8, 3.8, 'steel', bevel=1.2, seg=2, sym=True, bone=0, den=1.2)
    # ---- grip
    def sec(y, zc, hd, hw, e=2.6, n=36): return [(math.copysign(abs(math.cos(q))**(2/e), math.cos(q))*hw, y, zc+math.copysign(abs(math.sin(q))**(2/e), math.sin(q))*hd) for q in (2*math.pi*i/n for i in range(n))]
    st = [(-3, 22.5, 14.2), (-12, 21.6, 14.4), (-24, 20.6, 14.9), (-40, 20.8, 15.9), (-58, 21.6, 16.4), (-76, 22.0, 16.0), (-92, 22.6, 15.8), (-101, 22.8, 15.9), (-105, 21.4, 14.6), (-106.2, 19, 12.6)]
    g.loft('grip', [sec(y, -10.5+(y+3)*0.385, hd, hw) for y, hd, hw in st], 'grip', sym=True, flat=50, den=0.95); g.slab('tang', arc([(-60, 8), (-20, 4), (-24, -16, 6), (-38, -12.5, 6), (-52, -3.5, 8), (-62, -1, 2)], 5), -11, 11, 'plastic', bevel=3.6, seg=3, sym=True)
    g.slab('plug', [(-68, -103.5, 3), (-29, -103.5, 3), (-29.5, -108.6, 2), (-68, -108.6, 2)], -12.8, 12.8, 'plastic', bevel=1.4, seg=2, sym=True)
    # ---- small things on the lower: safety, release, pins
    for s in (-1, 1):
        x = 16.5*s
        g.screw('axle', (x, 3.5, 14), (s, 0, 0), 6.6, 2.6, 'steel', 'pin', n=26, den=1.2); g.slab('safety', arc([(12, 7.4), (30, 9.4, 2), (33, 6.4, 2.4), (31, 3.6, 2), (14, -0.6), (10, 1)], 3), min(x+s*1.6, x+s*5.4), max(x+s*1.6, x+s*5.4), 'steel', bevel=1.0, seg=2, den=1.3)
        for z, y, r in ((139, 7, 4.6), (-49, 6.5, 4.6)): g.screw('pin', (x, y, z), (s, 0, 0), r, 1.6, 'steel', 'pin', n=22, den=1.2)
        for z, y in ((40, 6.8), (28.5, -1.0)): g.screw('pin2', (x, y, z), (s, 0, 0), 2.4, 0.7, 'steel', 'pin', n=16)
    g.slab('release', arc([(60, 10, 2), (80, 10, 3), (82, 2, 3), (74, -4, 3), (66, -2, 3), (58, 4, 2)], 3), -21.4, -16.2, 'steel', bevel=1.3, seg=2, den=1.4)
    for k in range(3): g.slab('rel', [(66.0+k*4.2, -0.5), (67.8+k*4.2, -0.5), (67.8+k*4.2, 8), (66.0+k*4.2, 8)], -22.1, -21.2, 'steel', bevel=0.3)
    g.slab('catch', arc([(56, -7, 3), (68, -7, 3), (69, -16, 4), (62, -21, 4), (55, -15, 4)], 3), 5.8, 11.8, 'steel', bevel=1.4, seg=2, den=1.1).twin(); g.slab('fence', arc([(82, 9, 3), (128, 9, 3), (128, 5.4, 1.6), (86, 5.4, 1.6)], 3), 16.2, 18.6, 'plastic', bevel=0.9)
    # ---- butt: hinge, back piece with an opening, rubber
    g.slab('hinge', [(-78, 54, 3), (-61, 54, 2), (-61, 4, 2), (-78, 8, 4)], -16.5, 16.5, 'steel', bevel=1.8, seg=2, sym=True); g.lathe('hingepin', [(4, 0), (4, 5.4), (52, 5.4), (53.5, 4.2), (53.5, 0)], 'steel', at=(-17.5, 0, -70), axis=(0, 1, 0), n=20); g.screw('lock', (16.4, 32, -69), (1, 0, 0), 5.2, 2.6, 'steel', 'pin', n=24)
    g.slab('butt', arc([(-77, 53, 5), (-128, 56, 30), (-150, 64, 20), (-276, 64, 6), (-286, 50, 10), (-287, -68, 8), (-268, -70, 10), (-214, -20, 40), (-150, -1, 40), (-77, 9, 4)], 5), -15.5, 15.5, 'plastic', holes=[arc([(-262, 40, 7), (-262, -30, 9), (-206, 8, 24), (-150, 17, 10), (-150, 40, 7)], 5)], bevel=4.2, seg=3, sym=True, den=0.6)
    g.slab('cheek', arc([(-146, 63, 6), (-160, 69, 6), (-262, 69, 6), (-272, 63, 6), (-262, 50, 4), (-156, 50, 4)], 4), -17.6, 17.6, 'plastic', bevel=5.0, seg=3, sym=True, den=0.6)
    g.slab('pad', arc([(-284, 62, 8), (-298, 60, 14), (-302, 0, 60), (-300, -66, 14), (-284, -70, 6)], 5), -16.5, 16.5, 'rubber', bevel=4.0, seg=3, sym=True, den=0.5)
    for k in range(9): g.slab('groove', [(-300.6, 48-k*13), (-296, 48-k*13), (-296, 44.6-k*13), (-300.6, 44.6-k*13)], -15, 15, 'dark', sym=True, den=0.4)
    g.slab('loop', arc([(-206, -9, 3), (-190, -4, 3), (-190, -16, 6), (-206, -20, 6)], 3), -3, 3, 'steel', holes=[slot(-198, -13.4, 9, 4.2, 14)], bevel=0.9, sym=True)
    sight(g)
    magazine(g)

def magazine(g, z0=110.0, bone=1):
    """30 rounds in a slightly bent box with ribs and a window"""
    def way(t): a = 0.058*t; return z0+2.0+t*210*0.020+(a*a)*0.0+18.5*t*t, 8-t*196           # from the top down
    def box(w, d0, d1, ts, r): return [[(x, *way_(t, dd)) for x, dd in rr(w, d1-d0, r, 0, (d0+d1)/2)] for t in ts]
    def way_(t, d): z, y = way(t); q = way(t+0.01); a = math.atan2(q[0]-z, -(q[1]-y)); return (y+math.sin(a)*d, z+math.cos(a)*d)
    T = lambda a, b, n: [a+(b-a)*k/n for k in range(n+1)]
    core = g.loft('core', box(20.6, -29.5, 29.5, T(0.0, 0.955, 14), 1.6), 'plastic', sym=True, bone=bone, den=1.0); g.loft('spine', box(23.6, -30.6, -20.5, T(0.04, 0.955, 14), 2.2), 'plastic', sym=True, bone=bone); g.loft('nose', box(23.6, 22.5, 30.8, T(0.04, 0.955, 14), 2.2), 'plastic', sym=True, bone=bone)
    for k in range(7): t = 0.44+k*0.068; g.loft('mrib', box(23.0, -21.5, 23.5, (t, t+0.030), 1.0), 'plastic', sym=True, bone=bone)
    g.loft('band', box(24.4, -31.0, 31.2, (0.345, 0.375), 2.4), 'plastic', sym=True, bone=bone); g.loft('base', box(26.8, -32.6, 33.8, (0.950, 0.958, 0.992, 1.0), 3.0), 'plastic', sym=True, bone=bone, flat=40); g.loft('stop', box(12, -36.5, -29.0, (0.955, 0.995), 1.0), 'plastic', sym=True, bone=bone)
    # window with rounds behind it, on both sides
    g.loft('glasspane', box(21.4, 5.5, 13.5, T(0.094, 0.345, 3), 1.0), 'dark', sym=True, bone=bone)
    for k in range(5): t = 0.119+k*0.0505; y, z = way_(t, 9.5); g.lathe('seen', [(-3.6, 0), (-3.6, 4.7), (3.6, 4.7), (3.6, 0)], 'brass', at=(6.3, y, z), n=14, bone=4, den=0.7).twin()
    filled(g, core, z0, -31.0, 31.0, 10.3, 1.0, bone)
MARKS = dict(region=(-65, 175, -60, 62))

"""The pistol all of them carry: a dark slide on a grip of plastic, 17 rounds, three white dots"""
from common import *
SEES = 58.6
def body(rows, mat, g, name, **k): return g.loft(name, rows, mat, **k)
def hand(y, a, b, w, e=3.2, n=44):
    """a slice through the grip: from a (behind) to b (in front), w = half its width"""
    return sec(y, (a+b)/2, (b-a)/2, w, e, n)
def design(g):
    b = BORE
    # ---- the slide: one block with sloping shoulders, grooves behind and in front to pull it by
    half = [(0, 52), (8.2, 52), (12.7, 46.5), (12.7, 24.4), (0, 24.4)]
    s = g.slab('slide', both(half), -43, 146, 'alu', plane='front', bevel=0.9, seg=2, bone=3, den=1.5)
    s.cut(g.slab('c', [(-60, 58), (-60, 50), (-43.5, 50), (-36, 58)], -30, 30, 'alu'),                       # the back edge is broken
          g.slab('c', [(128, 60), (150, 60), (150, 47.5), (143, 49.0)], -30, 30, 'alu'),
          g.slab('c', [(28, 37.5, 2.5), (66, 37.5, 2.5), (66, 60), (28, 60)], 1.4, 30, 'alu'))                  # where the cases leave
    for z0, n in ((-38, 8), (110, 6)):
        for k in range(n):
            for q in (-1, 1): s.cut(g.slab('c', [(z0+k*4.3, 26), (z0+k*4.3+2.0, 26), (z0+k*4.3+7.2, 45.4), (z0+k*4.3+5.2, 45.4)], min(q*11.6, q*20), max(q*11.6, q*20), 'alu'))
    for q in (-1, 1): s.cut(g.slab('c', [(12, 41.5), (104, 41.5), (108, 45.2), (12, 45.2)], min(q*12.0, q*20), max(q*12.0, q*20), 'alu'))      # a long flat step
    g.slab('chamber', [(29, 38), (65, 38), (65, 50.6, 2), (29, 50.6, 1)], 0.2, 11.0, 'bare', bevel=0.8, seg=2, bone=3, den=1.6); g.slab('hook', [(16, 40, 1), (28, 40, 1), (28, 43.4, 1), (16, 43.4, 1)], 12.4, 13.5, 'steel', bevel=0.4, bone=3, den=1.5)
    # ---- muzzle
    g.lathe('barrel', [(118, 6.9), (147.6, 6.9), (148.6, 6.2), (148.6, 4.6), (120, 4.5), (120, 0)], 'steel', at=(0, b, 0), n=30, sym=True, seam=False, den=1.3); g.lathe('crown', [(145.4, 9.0), (146.8, 9.0), (146.8, 7.0), (145.4, 7.0), (145.4, 9.0)], 'dark', at=(0, b, 0), n=30, sym=True, seam=False, bone=3)
    g.lathe('rod', [(120, 4.6), (146.4, 4.6), (147.4, 3.8), (147.4, 2.0), (144, 1.8), (144, 0)], 'steel', at=(0, b-9.8, 0), n=22, sym=True, seam=False, den=1.2)
    # ---- sights: a notch and a post, with three dots
    g.slab('rear', both([(0, 51), (10.4, 51), (9.6, SEES-0.6, 1.2), (2.5, SEES-0.6), (2.5, SEES-4.4), (0, SEES-4.4)]), -34, -25.5, 'matte', plane='front', bevel=0.35, bone=3, sym=True, den=1.7)
    g.slab('post', both([(0, 50), (2.2, 50), (1.75, SEES), (0, SEES)]), 131, 137.5, 'matte', plane='front', bevel=0.3, bone=3, sym=True, den=1.7)
    for x, y, z, r in ((-6.0, SEES-3.1, -34.05, 1.15), (6.0, SEES-3.1, -34.05, 1.15), (0, SEES-2.0, 130.95, 1.0)): g.lathe('dot', [(0, r), (0.25, r), (0.25, 0)], 'white', at=(x, y, z), axis=(0, 0, -1), n=16, bone=3, den=1.6)
    # ---- the frame: rails, dust cover with a short rail for a lamp
    g.slab('frame', [(-40, 23.8, 1), (140, 23.8, 1), (140, 14, 3), (136, 9, 3), (64, 9), (60, 7), (20, 7), (-8, 9), (-44, 13, 5)], -12.2, 12.2, 'plastic', bevel=1.4, seg=2, den=1.35)
    for k in range(3): g.slab('lug', [(88+k*12, 9.6), (94.6+k*12, 9.6), (94.6+k*12, 5.2, 0.8), (88+k*12, 5.2, 0.8)], -10.4, 10.4, 'plastic', bevel=0.7, sym=True, den=1.2)
    for q in (-1, 1): g.slab('step', [(66, 14, 1), (138, 14, 1), (138, 17.4, 1), (66, 17.4, 1)], min(q*11.6, q*13.1), max(q*11.6, q*13.1), 'plastic', bevel=0.5, den=1.2)
    # ---- the grip: swells in the palm, room for the web of the hand
    st = [(14, -47, 12, 11.2), (9, -47.5, 11, 12.2), (3, -44.5, 10, 13.2), (-6, -42.5, 9.0, 14.2), (-18, -45.0, 6.2, 14.9), (-31, -49.5, 2.6, 15.4), (-45, -54.0, -1.6, 15.4), (-59, -58.0, -5.8, 15.0), (-70, -61.0, -8.6, 14.9), (-76, -62.6, -9.8, 15.2), (-79, -63.0, -10.4, 15.2), (-80.2, -61.6, -11.8, 14.0)]
    body([hand(*x) for x in st], 'grip', g, 'grip', sym=True, flat=50, den=1.0)
    g.slab('beaver', arc([(-14, 14, 3), (-40, 15.0, 3), (-52.5, 15.8, 2.2), (-51.5, 11.2, 2.2), (-45.5, 5.0, 8), (-38, -2, 6), (-14, 2, 3)], 6), -9.4, 9.4, 'plastic', bevel=1.9, seg=3, sym=True, den=1.1)
    for k in range(3): y = -28-16.5*k; f = 9.4+(y+6)*0.30; g.slab('swell', arc([(f-1, y+7, 5), (f+2.6, y, 5), (f-4.4, y-7, 5), (f-9, y, 5)], 4), -8.6, 8.6, 'grip', bevel=2.6, seg=3, sym=True, den=1.0)
    # ---- guard and trigger
    g.slab('hoop', arc([(63.5, 10), (66.5, -26.4, 14), (24, -26.4, 12), (4, -21, 5), (4, 9)], 7), -6.0, 6.0, 'plastic', holes=[arc([(58.2, 7.6, 2), (60.6, -21.2, 9.5), (24, -21.2, 10), (11, -14, 8), (10.5, 7.6, 2)], 7)], bevel=1.7, seg=2, sym=True, den=1.2)
    g.slab('trigger', arc([(26, 8), (38, 8), (36.0, 0, 12), (36.4, -8, 12), (41.4, -16.6, 1.2), (37.6, -18.6, 1.6), (31, -10, 12), (28, 0, 12)], 5), -3.7, 3.7, 'steel', bevel=1.1, seg=2, sym=True, den=1.4); g.slab('blade', arc([(36, 2), (37.8, 2, 0.6), (38.2, -10, 3), (36.4, -10)], 3), -1.2, 1.2, 'plastic', sym=True)
    # ---- small parts
    g.slab('stop', arc([(20, 21, 1.5), (52, 21, 1.5), (54, 18, 1.5), (46, 16.6, 2), (30, 17.4), (20, 15.4, 1.5)], 3), -15.0, -12.0, 'steel', bevel=0.8, seg=2, den=1.4)
    for k in range(4): g.slab('ridge', [(24+k*2.6, 17), (25.2+k*2.6, 17), (25.2+k*2.6, 21), (24+k*2.6, 21)], -15.7, -14.9, 'steel', bevel=0.25)
    for q in (-1, 1):
        g.slab('down', arc([(56, 20.6, 1.2), (64, 20.6, 1.2), (64, 16.6, 1.2), (56, 16.6, 1.2)], 3), min(q*12.0, q*13.7), max(q*12.0, q*13.7), 'steel', bevel=0.6, den=1.4)
        for z, y, r in ((44, 12.6, 2.4), (-30, 10.4, 2.2), (10, 12.6, 2.2)): g.screw('pin', (q*12.0, y, z), (q, 0, 0), r, 0.7, 'steel', 'pin', n=18, den=1.3)
    g.slab('button', arc([(4.5, -13.5, 3), (12.6, -13.5, 3), (11.4, -21, 3), (3.4, -21, 3)], 4), -16.4, -8, 'plastic', bevel=1.2, seg=2, den=1.3)
    # ---- the magazine: a steel box with a foot, its line leans with the grip
    lean = lambda y: -14.0+(y+14)*0.335; box = lambda y, w, a, b_, r: [(x, y, lean(y)+dd) for x, dd in rr(w, b_-a, r, 0, (a+b_)/2)]
    k_ = dict(bone=1, sym=True); tin = g.loft('box', [box(y, 21.6, -17.5, 17.5, 3.0) for y in (-82, -50, -10, 18)], 'steel', den=0.9, **k_); g.loft('foot', [box(y, w, -25.5, 23.0, 4.0) for y, w in ((-90.0, 26.0), (-88.8, 28.4), (-82.6, 29.0), (-80.8, 28.2))], 'plastic', flat=40, den=1.2, **k_)
    z = lean(20); tin.cut(g.slab('c', [(z-14.4, 5.0), (z+9.8, 5.0), (z+16.1, 24), (z-14.4, 24)], -5.0, 5.0, 'dark'))              # open at the top: when it is empty one sees the follower
    g.slab('follow', arc([(z-13.6, 5.4), (z-13.6, 15.8, 1), (z+5.0, 15.8, 3), (z+7.6, 8.4, 2), (z+10.2, 7.8, 0.6), (z+9.4, 5.4)], 4), -4.6, 4.6, 'follow', bevel=1.2, seg=2, den=1.2, **k_)
    for q in (-1, 1): g.slab('lips', [(lean(20)-15, 14), (lean(20)+9, 14), (lean(20)+4, 22.6, 2), (lean(20)-15, 22.6, 2)], min(q*5.0, q*7.4), max(q*5.0, q*7.4), 'steel', bevel=0.5, bone=1)
    o = (0, 21.4, lean(20)-14); g.lathe('case', [(0, 0), (0, 4.9), (1.0, 4.9), (1.4, 4.2), (2.2, 4.2), (2.6, 4.9), (19, 4.85)], 'brass', at=o, n=22, bone=2, den=1.4, sym=True, seam=False); g.lathe('bullet', [(18.6, 4.5), (22.5, 4.4), (26, 3.5), (28.6, 1.9), (29.6, 0)], 'copper', at=o, n=22, bone=2, den=1.4, sym=True, seam=False)
MARKS = dict(region=(-70, 150, -60, 54)); FAR = 1200

"""What the rifles of our house have in common: grip, trigger, small parts, magazines, sights. All of it our own shapes"""
from kit import *
BORE, TOP, EYE = 36.0, 67.4, 107.5           # heights: barrel, top of the rail, line of sight
def sec(y, zc, hd, hw, e=2.6, n=36): return [(math.copysign(abs(math.cos(q))**(2/e), math.cos(q))*hw, y, zc+math.copysign(abs(math.sin(q))**(2/e), math.sin(q))*hd) for q in (2*math.pi*i/n for i in range(n))]
def oval(z, y, hw, hh, e=2.3, n=40): return [(math.copysign(abs(math.cos(q))**(2/e), math.cos(q))*hw, y+math.copysign(abs(math.sin(q))**(2/e), math.sin(q))*hh, z) for q in (2*math.pi*i/n-math.pi/2 for i in range(n))]
def grip(g, mat='grip', body='plastic'):
    """the same grip on all of them: one hand fits them all"""
    st = [(-3, 22.5, 14.2), (-12, 21.6, 14.4), (-24, 20.6, 14.9), (-40, 20.8, 15.9), (-58, 21.6, 16.4), (-76, 22.0, 16.0), (-92, 22.6, 15.8), (-101, 22.8, 15.9), (-105, 21.4, 14.6), (-106.2, 19, 12.6)]
    g.loft('grip', [sec(y, -10.5+(y+3)*0.385, hd, hw) for y, hd, hw in st], mat, sym=True, flat=50, den=0.95)
    g.slab('tang', arc([(-60, 8), (-20, 4), (-24, -16, 6), (-38, -12.5, 6), (-52, -3.5, 8), (-62, -1, 2)], 5), -11, 11, body, bevel=3.6, seg=3, sym=True)
    g.slab('plug', [(-68, -103.5, 3), (-29, -103.5, 3), (-29.5, -108.6, 2), (-68, -108.6, 2)], -12.8, 12.8, body, bevel=1.4, seg=2, sym=True)
def trigger(g, mat='plastic', front=78.0, square=7.0):
    g.slab('hoop', [(front, -3), (front, -43.5, square), (6, -43.5, 9), (-8, -30, 6), (-8, -3)], -6.2, 6.2, mat, holes=[[(front-7, -6, 2), (front-7, -36.5, square), (10, -36.5, 9), (4.5, -26, 6), (4.5, -6, 2)]], bevel=1.7, seg=2, sym=True)
    g.slab('trigger', arc([(35, -1), (47, -1), (44.6, -9, 14), (45.6, -19, 16), (51.5, -28.5, 1.4), (47.5, -30.5, 1.8), (40, -21, 14), (36.5, -10, 14)], 5), -3.8, 3.8, 'steel', bevel=1.2, seg=2, sym=True, den=1.2)
def controls(g, w=16.5, pins=((139, 7), (-49, 6.5)), fence=True, body='plastic'):
    """safety, pins, the catch of the magazine on both sides, the release of the bolt on the left"""
    for s in (-1, 1):
        x = w*s
        g.screw('axle', (x, 3.5, 14), (s, 0, 0), 6.6, 2.6, 'steel', 'pin', n=26, den=1.2)
        g.slab('safety', arc([(12, 7.4), (30, 9.4, 2), (33, 6.4, 2.4), (31, 3.6, 2), (14, -0.6), (10, 1)], 3), min(x+s*1.6, x+s*5.4), max(x+s*1.6, x+s*5.4), 'steel', bevel=1.0, seg=2, den=1.3)
        for z, y in pins: g.screw('pin', (x, y, z), (s, 0, 0), 4.6, 1.6, 'steel', 'pin', n=22, den=1.2)
        for z, y in ((40, 6.8), (28.5, -1.0)): g.screw('pin2', (x, y, z), (s, 0, 0), 2.4, 0.7, 'steel', 'pin', n=16)
    k = w-16.5
    g.slab('release', arc([(60, 10, 2), (80, 10, 3), (82, 2, 3), (74, -4, 3), (66, -2, 3), (58, 4, 2)], 3), -21.4-k, -16.2-k, 'steel', bevel=1.3, seg=2, den=1.4)
    for i in range(3): g.slab('rel', [(66.0+i*4.2, -0.5), (67.8+i*4.2, -0.5), (67.8+i*4.2, 8), (66.0+i*4.2, 8)], -22.1-k, -21.2-k, 'steel', bevel=0.3)
    g.slab('catch', arc([(56, -7, 3), (68, -7, 3), (69, -16, 4), (62, -21, 4), (55, -15, 4)], 3), 5.8, 11.8, 'steel', bevel=1.4, seg=2, den=1.1).twin()
    if fence: g.slab('fence', arc([(82, 9, 3), (128, 9, 3), (128, 5.4, 1.6), (86, 5.4, 1.6)], 3), 16.2+k, 18.6+k, body, bevel=0.9)
def bolt(g, w, z0=40.0, z1=118.5, y0=29.6, y1=47.0, mat='bare'):
    """what one sees of it through the opening on the right; w = half the width of the receiver"""
    g.slab('bolt', [(z0, y0), (z1, y0), (z1, y1), (z0, y1)], 0, w-4.9, mat, bevel=1.4, seg=2, bone=3, den=1.1); g.slab('claw', [(z1-22, y1-6, 1), (z1-1.5, y1-6, 1), (z1-1.5, y1-2, 1), (z1-22, y1-2, 1)], w-5.3, w-3.9, 'steel', bevel=0.4, bone=3)
    for k in range(4): g.slab('cut', [(z0+7+k*7, y0+2), (z0+10+k*7, y0+2), (z0+10+k*7, y1-2), (z0+7+k*7, y1-2)], w-5.3, w-4.4, 'dark', bone=3)
def filled(g, core, way0, a, b, half, big=1.0, bone=1):
    """the open top of a magazine: a pocket, the follower in it, steel lips and the rounds in two rows. The box and its follower hang on one bone, the
       round on top on another, those below on a third: an empty magazine shows the follower"""
    z0 = way0; lo, hi = z0+a+4.4, z0+b-5.4; top, step, r = 9.2, 5.2*big, 4.75*big; deep = top-2*step-r-1.6; hw = min(9.2*big, half-1.2); right, left = 3.7*big, -4.3*big
    core.cut(g.slab('c', [(lo, deep), (hi, deep), (hi, 14), (lo, 14)], -hw, hw, 'dark'))
    k = dict(bone=bone, den=1.1); up = top-2*step+0.9; q = lo+0.8; far = q+(hi-q)*0.62
    g.slab('follow', arc([(q, deep+0.2), (q, up-3.4, 1), (far, up-3.4, 2), (far+5, deep+2.4, 1), (hi-0.8, deep+2.4, 1), (hi-0.8, deep+0.2)], 3), -hw+0.5, hw-0.5, 'follow', bevel=0.5, **k)
    g.slab('ridge', arc([(q, up-3.8), (q, up, 1.2), (far-3, up, 3), (far, up-3.8)], 4), right-3.6*big, min(right+3.6*big, hw-0.8), 'follow', bevel=1.1, seg=2, **k)
    o = 8.2*big
    for s in (-1, 1): g.slab('lips', [(z0+a+4, 4), (z0+b-7, 4), (z0+b-13, 11.4, 2), (z0+a+4, 11.4, 2)], min(s*o, s*(o+2.4)), max(s*o, s*(o+2.4)), 'steel', bevel=0.5, bone=bone)
    K = lambda p: [(x*big, y*big) for x, y in p]; CASE = K([(0, 0), (0, 4.7), (1.0, 4.7), (1.3, 4.1), (2.2, 4.1), (2.8, 4.75), (35, 4.45), (39, 3.2), (44, 3.15)]); BULLET = K([(43, 2.82), (48, 2.8), (52, 2.35), (55.5, 1.35), (57.2, 0.5), (57.4, 0)])
    for name, prof, mat in (('case', CASE, 'brass'), ('bullet', BULLET, 'copper')):
        g.lathe(name, prof, mat, at=(right, top, z0+a+5), n=24, bone=2, den=1.4)
        g.lathe(name+'2', prof, mat, at=(left, top-step, z0+a+5), n=18, bone=4, den=1.2).also(Matrix.Translation(V(right-left, -step, 0)))
def magazine(g, mat='plastic', z0=110.0, length=196.0, lean=4.2, bend=18.5, d=(-31.0, 31.2), w=23.6, style='ribs', big=1.0, foot=True, bone=1):
    """a box that leans and bends; style: ribs (moulded), steel (pressed, with grooves along it), plain. big = of the round, against 5.56"""
    def way(t): return z0+2.0+lean*t+bend*t*t, 8-t*length
    def way_(t, a): z, y = way(t); q = way(t+0.01); r = math.atan2(q[0]-z, -(q[1]-y)); return (y+math.sin(r)*a, z+math.cos(r)*a)
    def box(w_, d0, d1, ts, r): return [[(x, *way_(t, dd)) for x, dd in rr(w_, d1-d0, r, 0, (d0+d1)/2)] for t in ts]
    T = lambda a, b, n: [a+(b-a)*k/n for k in range(n+1)]; a, b = d; n = 14 if bend else 4; k_ = dict(sym=True, bone=bone)
    if style == 'steel':
        core = g.loft('core', box(w, a, b, T(0.0, 0.965, n), 2.6), mat, den=1.0, **k_); half_ = w/2
        for c in (-0.52, 0.0, 0.52): m = (a+b)/2+c*(b-a)/2; g.loft('press', box(w+1.5, m-(b-a)*0.055, m+(b-a)*0.055, T(0.32, 0.90, max(2, n-4)), 2.0), mat, **k_)
        g.loft('base', box(w+2.6, a-1.8, b+2.0, (0.955, 0.962, 0.992, 1.0), 2.6), mat, flat=40, **k_)
        if not bend: g.slab('tab', [(way_(0.99, 0)[1]-9, way(1.0)[1]-0.6), (way_(0.99, 0)[1]+9, way(1.0)[1]-0.6), (way_(0.99, 0)[1]+9, way(1.0)[1]+1), (way_(0.99, 0)[1]-9, way(1.0)[1]+1)], -5, 5, 'bare', bevel=0.4, **k_)
    else:
        core = g.loft('core', box(w-3.0, a+1.5, b-1.7, T(0.0, 0.955, n), 1.6), mat, den=1.0, **k_); half_ = w/2-1.5; g.loft('spine', box(w, a+0.4, a+10.5, T(0.04, 0.955, n), 2.2), mat, **k_); g.loft('nose', box(w, b-8.7, b-0.4, T(0.04, 0.955, n), 2.2), mat, **k_)
        if style == 'ribs':
            for k in range(7): t = 0.44+k*0.068; g.loft('mrib', box(w-0.6, a+9.5, b-7.7, (t, t+0.030), 1.0), mat, **k_)
        elif style == 'waffle':
            for k in range(5):
                t = 0.42+k*0.100
                for c in (-0.36, 0.02, 0.40): m = a+10+(b-a-18)*(0.5+c); g.loft('tile', box(w-0.6, m-(b-a)*0.12, m+(b-a)*0.12, (t, t+0.074), 1.4), mat, **k_)
        g.loft('band', box(w+0.8, a, b, (0.345, 0.375), 2.4), mat, **k_); g.loft('base', box(w+3.2, a-1.6, b+2.6, (0.950, 0.958, 0.992, 1.0), 3.0), mat, flat=40, **k_)
    filled(g, core, z0, a, b, half_, big, bone)
def flutes(g, p, n, r, z0, z1, wide=4.6, deep=1.7, at=None):
    """grooves along a barrel"""
    b = BORE if at is None else at; cs = []
    for k in range(n): c = g.slab('c', slot((z0+z1)/2, 0, z1-z0, wide), r-deep, r+6, 'steel'); c.turn((0, 0, 1), 360*(k+0.5)/n); c.shift(0, b, 0); cs.append(c)
    p.cut(*cs)
def folded(g, z, s):
    """a folding sight that lies down"""
    g.slab('flap', [(z-7, TOP-4, 1), (z+7, TOP-4, 1), (z+7, TOP+6.5, 2.5), (z-7, TOP+6.5, 2.5)], -12.5, 12.5, 'steel', bevel=0.8, sym=True); g.slab('leaf', [(z+s*4, TOP+1.2), (z+s*30, TOP+1.2, 1), (z+s*30, TOP+5.2, 1.5), (z+s*4, TOP+5.8)][::s], -8.5, 8.5, 'steel', bevel=0.6, sym=True)
    g.screw('fp', (12.5, TOP+2, z), (1, 0, 0), 2.6, 1.2, 'steel', 'slot'); g.lathe('ear', [(0, 5.2), (3, 5.2), (3.6, 4.6), (3.6, 0)], 'steel', at=(-12.4, TOP+1.5, z), axis=(-1, 0, 0), n=20)
def aperture(g, z, base, eye, hole=8.0, mat='steel'):
    """the rear sight: a ring to look through, between two ears, with a wheel for the distance"""
    g.slab('rfoot', [(z-15, base-5, 1), (z+15, base-5, 1), (z+15, base+5, 2), (z+9, base+9, 2), (z-9, base+9, 2), (z-15, base+5, 2)], -13.5, 13.5, 'matte', bevel=0.9, sym=True)
    R = hole+2.7; head = [(R*math.cos(math.radians(q)), eye+R*math.sin(math.radians(q))) for q in range(-42, 91, 6)]
    g.slab('rring', both([(0, base+6), (7.6, base+6), (6.9, eye-R*0.95)]+head), z-2.4, z+2.4, 'matte', holes=[ring(hole, 36, 0, eye)], bevel=0.7, seg=2, plane='front', sym=True, den=1.6, flat=40)
    for s in (-1, 1): g.slab('rear', arc([(z-9, base+7), (z+9, base+7), (z+7, eye-1, 5), (z-3, eye+4, 4), (z-7, eye-1, 5)], 4), min(s*13.2, s*16.2), max(s*13.2, s*16.2), 'matte', bevel=0.8, sym=False, den=1.2)
    g.lathe('wheel', [(0, 0), (0, 7.4), (0.8, 8.2), (4.6, 8.2), (5.4, 7.4), (5.4, 0)], mat, at=(16.2, base+15, z), axis=(1, 0, 0), n=24, den=1.2); g.screw('wn', (21.6, base+15, z), (1, 0, 0), 3.4, 0.9, mat, 'slot')
def post(g, z, base, eye, r=11.0, wide=2.2, mat='steel', t=5.0):
    """the front sight: a post in a ring"""
    g.lathe('hood', [(-7, r-2.0), (-7, r), (7, r), (7, r-2.0), (-7, r-2.0)], 'matte', at=(0, eye, z), n=36, sym=True, den=1.4, seam=False, flat=30)
    g.slab('ptower', both([(0, base), (t+2.5, base), (t+2.5, base+4, 2), (t, eye-r-6, 6), (t+0.5, eye-r+2.2), (0, eye-r+1.6)]), z-6, z+6, mat, bevel=0.8, plane='front', sym=True, den=1.2)
    g.slab('pin', both([(0, eye-r+1), (wide/2+0.4, eye-r+1), (wide/2, eye), (0, eye)]), z-1.3, z+1.3, 'matte', plane='front', sym=True, den=2.0)
def bipod(g, z, y, n=190.0, x=13.0, mat='steel'):
    """folded forward under the barrel"""
    g.slab('bhead', [(z-20, y+7, 2), (z+16, y+7, 2), (z+16, y-5, 4), (z+4, y-10, 5), (z-12, y-10, 5), (z-20, y-3, 3)], -10, 10, mat, bevel=1.4, seg=2, sym=True)
    for s in (-1, 1):
        a = (s*(x-1), y-3, z+2); ax = (0.012*s, 0.02, 1)
        g.lathe('leg', [(-7, 0), (-7, 5.2), (-5.5, 6.2), (6, 6.2), (8, 5.2), (n*0.56, 5.2), (n*0.56+1, 6.4), (n*0.56+13, 6.4), (n*0.56+14, 5.0), (n*0.56+14, 0)], mat, at=a, axis=ax, n=20, den=0.9); g.lathe('leg2', [(n*0.5, 3.6), (n*0.93, 3.6)], 'bare', at=a, axis=ax, n=16, den=0.7)
        g.lathe('foot', [(n*0.90, 0), (n*0.90, 5.4), (n*0.92, 6.6), (n*0.985, 7.4), (n, 6.2), (n, 0)], 'rubber', at=a, axis=ax, n=20, den=0.8); g.screw('bs', (s*(x+4.6), y-3, z+2), (s, 0, 0), 4.2, 1.8, mat, 'hex')
def pad(g, z, y0, y1, w=16.5, k=9):
    """the rubber at the shoulder; its back is at z-18"""
    g.slab('pad', arc([(z, y1-2, 8), (z-14, y1-4, 14), (z-18, (y0+y1)/2, 60), (z-16, y0+4, 14), (z, y0, 6)], 5), -w, w, 'rubber', bevel=4.0, seg=3, sym=True, den=0.5); h = (y1-y0-24)/k
    for i in range(k): g.slab('groove', [(z-16.8, y1-14-i*h), (z-12, y1-14-i*h), (z-12, y1-17.4-i*h), (z-16.8, y1-17.4-i*h)], -w+1.5, w-1.5, 'dark', sym=True, den=0.4)
def loop(g, z, y): g.slab('loop', arc([(z-8, y+5, 3), (z+8, y+5, 3), (z+8, y-7, 6), (z-8, y-7, 6)], 3), -3, 3, 'steel', holes=[slot(z, y-2.4, 9, 4.2)], bevel=0.9, sym=True)

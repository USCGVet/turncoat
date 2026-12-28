"""The engineer's launcher: a tube for the shoulder; the rocket goes in from the front, and one sees its fat head when there is one; a box to look through on its left"""
from common import *
AX = 58.0; R = 46.0          # the axis of the tube lies above the grip; its radius
SX, SY = -92.0, 74.0          # where one looks through
def design(g):
    c = (0, AX, 0); T = lambda name, p, m, **k: g.lathe(name, p, m, at=c, n=k.pop('n', 56), sym=k.pop('sym', True), seam=k.pop('seam', False), **k)
    # ---- the tube, its mouth and its bell
    T('tube', [(-330, R), (392, R)], 'odpaint', den=0.75, sym=False, seam=True)
    T('mouth', [(388, R+0.5), (388, R+5.0), (391, R+7.5), (420, R+7.5), (424, R+5.0), (424, R-5.6), (372, R-6.0), (372, 0)], 'plastic', den=1.0)
    for z in (398, 406, 414): T('ringlet', [(z, R+7.2), (z, R+8.3), (z+3.4, R+8.3), (z+3.4, R+7.2)], 'rubber', den=0.7)
    T('band1', [(120, R), (120, R+2.6), (121.6, R+3.6), (140, R+3.6), (141.6, R+2.6), (141.6, R)], 'steel', den=0.9); T('band2', [(-76, R), (-76, R+2.6), (-74.4, R+3.6), (-56, R+3.6), (-54.4, R+2.6), (-54.4, R)], 'steel', den=0.9)
    T('stripe', [(330, R+0.25), (344, R+0.25)], 'red', den=0.8); T('stripe2', [(350, R+0.25), (354, R+0.25)], 'white', den=0.8)
    T('lock', [(-346, R), (-346, R+8), (-343, R+10.5), (-306, R+10.5), (-303, R+8), (-303, R)], 'alu2', den=0.7)
    for k in range(8): q = 2*math.pi*(k+0.5)/8; g.lathe('nub', [(-340, 0), (-340, 4.6), (-338, 6), (-311, 6), (-309, 4.6), (-309, 0)], 'alu2', at=((R+10)*math.cos(q), AX+(R+10)*math.sin(q), 0), n=12, den=0.6)
    T('bell', [(-346, R+2), (-372, R-2), (-392, R-1), (-452, R+22), (-456, R+22), (-456, R+18), (-396, R-6), (-372, R-10), (-372, 0)], 'steel', den=0.55)
    # ---- the rocket: its head sits before the mouth, its body in the tube (gone after the shot; the left hand pushes the next one in)
    T('head', [(428, 0), (428, 33), (432, 41), (439, 49), (443, 51), (506, 51), (510, 50), (536, 36.5), (552, 27), (553, 23.5), (562, 23.5), (564, 21.5), (572, 12), (574, 10), (574, 0)], 'tan', bone=2, den=1.15, n=56); T('hband', [(458, 50.8), (458, 51.9), (459, 52.2), (471, 52.2), (472, 51.9), (472, 50.8)], 'red', bone=2, den=1.0); T('hring', [(494, 50.8), (494, 51.8), (500, 51.8), (500, 50.8)], 'dark', bone=2, den=0.9)
    T('fuse', [(554.5, 23.2), (554.5, 24.6), (560.5, 24.6), (560.5, 23.2)], 'brass', bone=2, den=1.2, n=36); T('body', [(428, 37), (262, 37), (252, 33), (246, 26), (236, 24), (232, 21), (232, 14), (246, 9), (246, 0)], 'alu2', bone=2, den=0.8, n=40)
    for z in (300, 404): T('gasket', [(z, 36.8), (z, 38.6), (z+7, 38.6), (z+7, 36.8)], 'rubber', bone=2, den=0.7, n=40)
    for k in range(6):
        q = 2*math.pi*k/6; f = g.slab('fin', arc([(238, 24, 1), (250, 24), (262, 34.5), (296, 38.4), (296, 40.6, 1), (244, 40.6, 5), (238, 34, 2)], 3), -0.9, 0.9, 'steel', bevel=0.3, bone=2, den=0.8); f.turn((0, 0, 1), 60*k, (0, AX, 0))
    # ---- grip with its trigger, on a long shoe under the tube
    g.slab('shoe', arc([(-62, 18), (210, 18), (210, 5, 4), (196, -3, 6), (-34, -3, 6), (-62, 9, 5)], 4), -15.6, 15.6, 'alu2', bevel=2.0, seg=2, den=1.0); g.slab('shoe2', arc([(-52, 24), (200, 24), (194, 10), (-46, 10)], 4), -21, 21, 'alu2', bevel=1.6, seg=2, sym=True, den=0.8)
    trigger(g, 'alu2', 78, 7.0); grip(g, 'grip', 'plastic')
    for q in (-1, 1):
        g.screw('axle', (q*15.4, 3.5, 14), (q, 0, 0), 6.6, 2.6, 'steel', 'pin', n=26, den=1.2); g.slab('safety', arc([(12, 7.4), (30, 9.4, 2), (33, 6.4, 2.4), (31, 3.6, 2), (14, -0.6), (10, 1)], 3), min(q*17, q*20.8), max(q*17, q*20.8), 'steel', bevel=1.0, seg=2, den=1.3)
        for z in (-44, 100, 190): g.screw('bolt', (q*15.4, 9.5, z), (q, 0, 0), 5.0, 2.2, 'steel', 'hex', n=22, den=1.1)
    # ---- the second grip, for the left hand
    st = [(-1, 21, 16), (-10, 19.5, 16.2), (-26, 19.0, 17.4), (-46, 20, 18.0), (-66, 19.4, 17.4), (-84, 19.8, 17.2), (-98, 21.4, 18.4), (-103, 21.0, 18.0), (-105, 18.4, 15.4)]
    g.loft('front', [sec(y, 168-(y+1)*0.10, hd, hw, 2.4, 40) for y, hd, hw in st], 'grip', sym=True, flat=50, den=0.95)
    # ---- the rest for the shoulder and a soft one for the cheek
    g.slab('rest', arc([(-90, 22), (-196, 22), (-206, 10, 10), (-214, -34, 12), (-200, -40, 8), (-176, -16, 22), (-146, -2, 26), (-100, 2, 10)], 6), -19, 19, 'rubber', bevel=5.0, seg=3, sym=True, den=0.6); g.slab('restp', arc([(-84, 26), (-204, 26), (-200, 12), (-90, 12)], 4), -14, 14, 'alu2', bevel=1.4, sym=True, den=0.7)
    ck = [(math.radians(q)) for q in range(108, 190, 7)]; g.slab('cheek', [((R+8)*math.cos(q), AX+(R+8)*math.sin(q)) for q in ck]+[((R-1)*math.cos(q), AX+(R-1)*math.sin(q)) for q in ck[::-1]], -40, 92, 'rubber', plane='front', bevel=2.4, seg=2, den=0.6)
    # ---- what one looks through: a box on an arm, a plate with our own lines in it
    g.slab('arm', [(-R+4, SY-36, 3), (SX+14, SY-31, 4), (SX+14, SY-21, 3), (-R+4, SY-18, 3)], 148, 178, 'alu2', plane='front', bevel=1.8, seg=2, den=1.0)
    box = [(SX-23, SY-25, 7), (SX+23, SY-25, 7), (SX+23, SY+23, 7), (SX-23, SY+23, 7)]; g.slab('sight', box, 116, 206, 'matte', holes=[[(SX-17.4, SY-17.6, 4), (SX+17.4, SY-17.6, 4), (SX+17.4, SY+17.4, 4), (SX-17.4, SY+17.4, 4)]], plane='front', bevel=1.6, seg=2, den=1.3)
    for z in (113, 203): g.slab('rim', [(SX-25, SY-27, 8), (SX+25, SY-27, 8), (SX+25, SY+25, 8), (SX-25, SY+25, 8)], z-3, z+6, 'rubber', holes=[[(SX-18.4, SY-18.6, 4), (SX+18.4, SY-18.6, 4), (SX+18.4, SY+18.4, 4), (SX-18.4, SY+18.4, 4)]], plane='front', bevel=1.4, seg=2, den=1.0)
    hole = [(SX-17.6, SY-17.8), (SX+17.6, SY-17.8), (SX+17.6, SY+17.6), (SX-17.6, SY+17.6)]; g.slab('pane', hole, 124, 124.8, 'glass', plane='front'); g.slab('mark', hole, 188, 188.4, 'mark', plane='front')
    g.slab('batt', arc([(134, SY+22, 3), (178, SY+22, 3), (178, SY+33, 5), (134, SY+33, 5)], 4), SX-12, SX+12, 'matte', bevel=1.6, seg=2, den=1.2); g.lathe('knob', [(0, 9), (5, 9), (6, 8), (6, 0)], 'alu', at=(SX-23, SY+4, 160), axis=(-1, 0, 0), n=24, den=1.2); g.screw('ks', (SX-29, SY+4, 160), (-1, 0, 0), 4.6, 0.8, 'steel', 'slot')
    for z in (140, 172): g.screw('as', (SX+14.2, SY-26, z), (0.2, -1, 0), 3.4, 2.0, 'steel', 'hex')
    # ---- a sling
    for z in (300, -240): T('sband', [(z, R), (z, R+2.2), (z+12, R+2.2), (z+12, R)], 'plastic', den=0.7); g.slab('sl', arc([(z-3, AX-R-0.5), (z+15, AX-R-0.5), (z+15, AX-R-11, 5), (z-3, AX-R-11, 5)], 4), -3, 3, 'steel', holes=[slot(z+6, AX-R-6.2, 10, 4.6)], bevel=0.9, sym=True)
MARKS = dict(region=(-330, 392, 20, 100), on={'odpaint'}); FAR = 2600; SEEN = ('head', 'hband', 'hring', 'fuse')      # only the tube is written on; what sticks out of it is seen from afar too

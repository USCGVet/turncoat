"""What is written on the guns, drawn flat for each side:  python marks.py [gun ...]  -> <gun>_paint_l.png, <gun>_relief_l.png and the same for the right side"""
import sys, os
from PIL import Image, ImageDraw, ImageFont, ImageFilter
HERE = os.path.dirname(os.path.abspath(__file__)); PX = 14                    # dots per millimetre
# Our own letters, single strokes on a field of 4 x 6 as an engraving machine cuts them: glyph -> (width, strokes)
O_ = [(1.2, 0), (0, 1.2), (0, 4.8), (1.2, 6), (2.8, 6), (4, 4.8), (4, 1.2), (2.8, 0), (1.2, 0)]; P_ = [(0, 0), (0, 6), (2.8, 6), (4, 5.1), (4, 3.6), (2.8, 2.7), (0, 2.7)]
GLYPHS = {'A': (4, [[(0, 0), (2, 6), (4, 0)], [(0.7, 2), (3.3, 2)]]), 'B': (4, [[(2.6, 3.2), (0, 3.2), (0, 6), (2.6, 6), (3.6, 5.3), (3.6, 3.9), (2.6, 3.2), (4, 2.4), (4, 0.8), (2.8, 0), (0, 0), (0, 3.2)]]), 'C': (4, [[(4, 4.8), (3, 6), (1.2, 6), (0, 4.8), (0, 1.2), (1.2, 0), (3, 0), (4, 1.2)]]),
 'D': (4, [[(0, 0), (0, 6), (2.4, 6), (4, 4.6), (4, 1.4), (2.4, 0), (0, 0)]]), 'E': (3.7, [[(3.7, 6), (0, 6), (0, 0), (3.7, 0)], [(0, 3.1), (3, 3.1)]]), 'F': (3.6, [[(3.6, 6), (0, 6), (0, 0)], [(0, 3.1), (3, 3.1)]]), 'G': (4, [[(4, 4.8), (3, 6), (1.2, 6), (0, 4.8), (0, 1.2), (1.2, 0), (3, 0), (4, 1.2), (4, 2.8), (2.4, 2.8)]]),
 'H': (4, [[(0, 0), (0, 6)], [(4, 0), (4, 6)], [(0, 3.1), (4, 3.1)]]), 'I': (0.4, [[(0.2, 0), (0.2, 6)]]), 'J': (3.4, [[(3.4, 6), (3.4, 1.2), (2.4, 0), (1, 0), (0, 1.2)]]), 'K': (4, [[(0, 0), (0, 6)], [(4, 6), (0, 2.4)], [(1.4, 3.7), (4, 0)]]), 'L': (3.5, [[(0, 6), (0, 0), (3.5, 0)]]),
 'M': (4.6, [[(0, 0), (0, 6), (2.3, 2.4), (4.6, 6), (4.6, 0)]]), 'N': (4, [[(0, 0), (0, 6), (4, 0), (4, 6)]]), 'O': (4, [O_]), 'P': (4, [P_]), 'Q': (4, [O_, [(2.4, 1.6), (4.2, -0.4)]]), 'R': (4, [P_, [(2, 2.7), (4, 0)]]), 'S': (4, [[(4, 5), (3, 6), (1, 6), (0, 5), (0, 4), (1, 3.2), (3, 2.8), (4, 2), (4, 1), (3, 0), (1, 0), (0, 1)]]),
 'T': (4, [[(0, 6), (4, 6)], [(2, 6), (2, 0)]]), 'U': (4, [[(0, 6), (0, 1.2), (1.2, 0), (2.8, 0), (4, 1.2), (4, 6)]]), 'V': (4, [[(0, 6), (2, 0), (4, 6)]]), 'W': (5.2, [[(0, 6), (1.3, 0), (2.6, 4.4), (3.9, 0), (5.2, 6)]]), 'X': (4, [[(0, 0), (4, 6)], [(0, 6), (4, 0)]]), 'Y': (4, [[(0, 6), (2, 3), (4, 6)], [(2, 3), (2, 0)]]), 'Z': (4, [[(0, 6), (4, 6), (0, 0), (4, 0)]]),
 '0': (4, [O_]), '1': (1.4, [[(0, 4.8), (1.2, 6), (1.2, 0)]]), '2': (3.8, [[(0, 4.9), (1, 6), (2.8, 6), (3.8, 4.9), (3.8, 3.9), (0, 0), (3.8, 0)]]), '3': (3.9, [[(0, 5.2), (1, 6), (2.8, 6), (3.7, 5.1), (3.7, 4), (2.7, 3.2), (1.4, 3.2)], [(2.7, 3.2), (3.9, 2.3), (3.9, 1), (2.8, 0), (1, 0), (0, 0.9)]]), '4': (4, [[(2.9, 0), (2.9, 6), (0, 1.8), (4, 1.8)]]),
 '5': (3.8, [[(3.7, 6), (0.4, 6), (0.2, 3.4), (1.2, 3.9), (2.6, 3.9), (3.8, 3), (3.8, 1.1), (2.7, 0), (1, 0), (0, 0.9)]]), '6': (3.8, [[(3.5, 5.4), (2.6, 6), (1.4, 6), (0, 4.4), (0, 1.2), (1.1, 0), (2.7, 0), (3.8, 1.1), (3.8, 2.5), (2.7, 3.5), (1.1, 3.5), (0, 2.5)]]), '7': (3.8, [[(0, 6), (3.8, 6), (1.4, 0)]]),
 '8': (3.8, [[(1.1, 3.2), (0.2, 4.1), (0.2, 5.1), (1.1, 6), (2.7, 6), (3.6, 5.1), (3.6, 4.1), (2.7, 3.2), (1.1, 3.2), (0, 2.2), (0, 1), (1.1, 0), (2.7, 0), (3.8, 1), (3.8, 2.2), (2.7, 3.2)]]), '9': (3.8, [[(0.3, 0.6), (1.2, 0), (2.4, 0), (3.8, 1.6), (3.8, 4.8), (2.7, 6), (1.1, 6), (0, 4.9), (0, 3.5), (1.1, 2.5), (2.7, 2.5), (3.8, 3.5)]]),
 '.': (0.4, [[(0.2, 0), (0.2, 0.3)]]), ',': (0.6, [[(0.5, 0.4), (0, -1)]]), '-': (2.4, [[(0, 2.9), (2.4, 2.9)]]), '+': (3, [[(0, 2.9), (3, 2.9)], [(1.5, 4.4), (1.5, 1.4)]]), 'x': (2.8, [[(0, 0.8), (2.8, 3.8)], [(0, 3.8), (2.8, 0.8)]]), "'": (0.4, [[(0.2, 6), (0.2, 4.5)]]), '!': (0.4, [[(0.2, 6), (0.2, 1.9)], [(0.2, 0), (0.2, 0.3)]]), '?': (3.6, [[(0, 5), (1, 6), (2.6, 6), (3.6, 5), (3.6, 4.2), (1.8, 2.8), (1.8, 1.9)], [(1.8, 0), (1.8, 0.3)]]),
 '>': (3.4, [[(0, 5.2), (3.4, 2.9), (0, 0.6)]]), '<': (3.4, [[(3.4, 5.2), (0, 2.9), (3.4, 0.6)]]), '/': (3, [[(0, 0), (3, 6)]]), ':': (0.4, [[(0.2, 0.8), (0.2, 1.1)], [(0.2, 3.6), (0.2, 3.9)]]), ' ': (2.6, [])}
class Side:
    def __init__(s, region, side):
        s.z0, s.z1, s.y0, s.y1 = region; s.side = side; s.size = (round((s.z1-s.z0)*PX), round((s.y1-s.y0)*PX)); s.paint = Image.new('RGBA', s.size, (255, 255, 255, 0)); s.relief = Image.new('L', s.size, 0); s.p, s.r = ImageDraw.Draw(s.paint), ImageDraw.Draw(s.relief)
    def at(s, z, y): return ((s.z1-z if s.side == 'l' else z-s.z0)*PX, (s.y1-y)*PX)
    def text(s, z, y, t, h, cut=1.0, paint=None, font='plain', anchor='lm'):
        """starts at z, y (middle of the line), h = height of the capitals in millimetres"""
        k = h/6*(0.92 if font != 'bold' else 1.0); w = h*(0.24 if font == 'bold' else 0.15); d = -1 if s.side == 'l' else 1; t = t.replace('mm', 'MM'); whole = sum(GLYPHS[c][0]+1.5 for c in t)*k; x = z-d*(whole/2 if anchor == 'mm' else 0)
        for c in t:
            for q in GLYPHS[c][1]: s.line([(x+d*a*k, y+(b-3)*h/6) for a, b in q], w, cut, paint)
            x += d*(GLYPHS[c][0]+1.5)*k
    def line(s, pts, w, cut=1.0, paint=None):
        q = [s.at(*p) for p in pts]
        for d_, col in ((s.r, round(255*cut) if cut else None), (s.p, (*paint, 255) if paint else None)):
            if col is not None: e = max(1, round(w*PX))/2-0.5; [d_.ellipse((a-e, b-e, a+e, b+e), fill=col) for a, b in q]            # round ends
        if cut: s.r.line(q, fill=round(255*cut), width=max(1, round(w*PX)), joint='curve')
        if paint: s.p.line(q, fill=(*paint, 255), width=max(1, round(w*PX)), joint='curve')
    def dot(s, z, y, r, cut=1.0, paint=None):
        a, b = s.at(z, y); e = (a-r*PX, b-r*PX, a+r*PX, b+r*PX)
        if cut: s.r.ellipse(e, fill=round(255*cut))
        if paint: s.p.ellipse(e, fill=(*paint, 255))
    def shield(s, z, y, h):
        """our mark: a coat of arms with one half turned inside out"""
        k = h/20; P = lambda a, b: s.at(z+(a*k if s.side == 'r' else -a*k), y+b*k); out = [(-8, 9), (8, 9), (8, -1), (5.5, -6), (0, -10), (-5.5, -6), (-8, -1)]; s.r.polygon([P(*p) for p in out], outline=230, width=max(1, round(1.1*k*PX))); s.r.polygon([P(*p) for p in [(0, 9), (8, 9), (8, -1), (5.5, -6), (0, -10)]], fill=230); s.r.polygon([P(*p) for p in [(1.2, 4), (6.5, 4), (6.5, 1.6), (1.2, 1.6)]], fill=0); s.r.polygon([P(*p) for p in [(-1.2, 4), (-6.5, 4), (-6.5, 1.6), (-1.2, 1.6)]], fill=230)
    def bullets(s, z, y, n, paint, cross=False, h=3.4):
        for i in range(n):
            a = z+(-1 if s.side == 'l' else 1)*i*h*0.62; w = h*0.21; s.p.polygon([s.at(*p) for p in ((a-w, y-h/2), (a+w, y-h/2), (a+w, y+h*0.12), (a+w*0.55, y+h*0.42), (a, y+h/2), (a-w*0.55, y+h*0.42), (a-w, y+h*0.12))], fill=(*paint, 255))
        if cross: s.p.line([s.at(z-h*0.45, y-h*0.45), s.at(z+h*0.45, y+h*0.45)], fill=(*paint, 255), width=round(0.55*PX))
    def save(s, gun): s.paint.save(os.path.join(HERE, f'{gun}_paint_{s.side}.png')); g = s.relief.filter(ImageFilter.GaussianBlur(0.9)); Image.merge('LA', (g, Image.new('L', s.size, 255))).save(os.path.join(HERE, f'{gun}_relief_{s.side}.png'))
W, R, Y = (222, 222, 214), (214, 40, 26), (226, 190, 60)
def assault(s):
    if s.side == 'l':
        s.text(66, 30.5, 'TURNCOAT WORKS', 4.0, 0.9); s.text(66, 24.4, 'MODEL 7 CARBINE   CAL. 5.56 mm', 2.7, 0.8); s.text(12, 30.5, 'TC-7 0012731', 3.4, 0.9, font='type'); s.text(12, 25, 'MADE FROM SCRATCH', 2.1, 0.7)
        s.shield(116, -23, 17); s.text(103, -18.5, 'M7', 7.0, 0.8, font='bold'); s.text(103.2, -28.5, '30 RDS', 2.8, 0.7)
        s.bullets(4.0, 8.8, 1, W, cross=True); s.bullets(4.0, 3.6, 1, R); s.bullets(4.0, -1.4, 3, R)
        s.line([(166, 54.0), (166, 60)], 0.4, 0.8)
    else:
        s.text(-40, 38, 'TC-7 0012731', 3.4, 0.9, font='type'); s.text(-40, 32, '5.56 x 45 mm', 2.8, 0.8); s.text(128, 38, 'CARBON STEEL', 2.0, 0.6); s.shield(103, -23, 17); s.text(116, -20, 'M7', 7.0, 0.8, font='bold', anchor='lm')
        s.bullets(4.0, 8.8, 1, W, cross=True); s.bullets(4.0, 3.6, 1, R); s.bullets(4.0, -1.4, 3, R)
def well(s, z, y, name, small, k=1.0):
    """our mark and the number of the model, on the panel of the magazine well"""
    if s.side == 'l': s.shield(z+14*k, y, 15*k); s.text(z+3*k, y+3.4*k, name, 6.0*k, 0.8, font='bold'); s.text(z+3*k, y-5.2*k, small, 2.5*k, 0.7)
    else: s.shield(z-14*k, y, 15*k); s.text(z-3*k, y+3.4*k, name, 6.0*k, 0.8, font='bold'); s.text(z-3*k, y-5.2*k, small, 2.5*k, 0.7)
def switch(s): s.bullets(4.0, 8.8, 1, W, cross=True); s.bullets(4.0, 3.6, 1, R); s.bullets(4.0, -1.4, 3, R)
def support(s):
    well(s, 116, -20, 'M9', '30 RDS', 0.92); switch(s)
    if s.side == 'l': s.text(118, 31.5, 'TURNCOAT WORKS', 3.8, 0.9); s.text(118, 25.6, 'MODEL 9 AUTOMATIC RIFLE', 2.5, 0.8); s.text(34, 31.5, 'TC-9 0004177', 3.3, 0.9); s.text(34, 25.8, 'TALKS A LOT', 2.0, 0.7)
    else: s.text(-56, 32.5, 'TC-9 0004177', 3.0, 0.9); s.text(134, 32.5, '5.56 x 45 mm', 2.6, 0.8)
def antitank(s):
    well(s, 114, -19, 'M4', '30 RDS', 0.86); switch(s)
    if s.side == 'l': s.text(112, 33, 'TURNCOAT WORKS', 3.8, 0.9); s.text(112, 27, 'MODEL 4 CARBINE   CAL. 5.56 mm', 2.5, 0.8); s.text(20, 33, 'TC-4 0083350', 3.3, 0.9); s.text(20, 27.4, 'FIXES THINGS', 2.0, 0.7)
    else: s.text(-50, 38, 'TC-4 0083350', 3.0, 0.9); s.text(-50, 32, '5.56 x 45 mm', 2.6, 0.8)
def medic(s):
    switch(s)
    if s.side == 'l': s.text(150, 32.5, 'TURNCOAT WORKS', 3.8, 0.9); s.text(150, 26.5, 'MODEL 16 RIFLE   CAL. 5.56 mm', 2.5, 0.8); s.text(56, 32.5, 'TC-16 0021947', 3.3, 0.9); s.text(56, 26.8, 'FIRST, DO SOME HARM', 2.0, 0.7); s.shield(126, -14, 15); s.text(115, -14, 'M16', 5.6, 0.8, font='bold')
    else: s.text(-46, 32, 'TC-16 0021947', 3.0, 0.9); s.text(126, 26, '5.56 x 45 mm', 2.4, 0.8); s.shield(94, -14, 15); s.text(105, -14, 'M16', 5.6, 0.8, font='bold')
def sniper(s):
    well(s, 118, -19.5, 'M11', '20 RDS', 0.9); switch(s)
    if s.side == 'l': s.text(134, 42, 'TURNCOAT WORKS', 3.8, 0.9); s.text(134, 36, 'MODEL 11 PRECISION RIFLE', 2.5, 0.8); s.text(134, 28, 'TC-11 0000808', 3.3, 0.9); s.text(36, 30, 'SAY CHEESE', 4.0, 0.8)
    else: s.text(-56, 38, 'TC-11 0000808', 3.0, 0.9); s.text(-56, 32, '7.62 x 51 mm', 2.6, 0.8)
def pistol(s):
    if s.side == 'l': s.text(98, 34.5, 'TURNCOAT WORKS', 3.0, 0.9); s.text(98, 29.6, 'MODEL 2   CAL. 9 mm', 2.2, 0.8); s.shield(-22, -34, 15); s.text(40, 34.5, 'LAST WORD', 2.4, 0.8)
    else: s.text(-2, 34.5, 'TC-2 0066123', 2.8, 0.9); s.text(-2, 29.8, '9 x 19 mm', 2.2, 0.8); s.shield(-22, -34, 15)
def launcher(s):
    if s.side == 'l': s.text(296, 76, 'TURNCOAT WORKS', 6.6, 0, paint=Y); s.text(296, 66, 'MODEL 83 LAUNCHER', 4.2, 0, paint=Y); s.text(296, 53, '< TOWARDS ENEMY', 6.0, 0, paint=W); s.text(-92, 66, 'KEEP CLEAR OF THE BACK', 5.6, 0, paint=R); s.text(-92, 56, 'SERIOUSLY', 4.4, 0, paint=R)
    else: s.text(-40, 80, 'TC-83 0000412', 7.0, 0, paint=Y); s.text(150, 80, 'THIS END TOWARDS ENEMY >', 6.4, 0, paint=W); s.text(-40, 68, 'RENT, NOT SOLD', 4.6, 0, paint=Y); s.text(-222, 72, 'KEEP CLEAR OF THE BACK', 5.4, 0, paint=R)
GUNS = dict(pistol=(pistol, (-70, 150, -60, 54)), launcher=(launcher, (-330, 392, 20, 100)), assault=(assault, (-65, 175, -60, 62)), support=(support, (-70, 190, -60, 62)), antitank=(antitank, (-65, 160, -50, 62)), medic=(medic, (-65, 175, -35, 62)), sniper=(sniper, (-68, 200, -60, 62)))
if __name__ == '__main__':
    for g in sys.argv[1:] or GUNS:
        for side in 'lr': s = Side(GUNS[g][1], side); GUNS[g][0](s); s.save(g)
        print(g, s.size)

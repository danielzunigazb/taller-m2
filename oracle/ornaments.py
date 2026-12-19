#!/usr/bin/env python3
"""Cuatro adornos colgantes sobre una lámina detectada con la cámara.
Uso: ornaments.py <cx> <cy> <angulo_grados>  (centro del rectángulo limpio del material y su giro)
Genera work/orn_mark.svg y work/orn_cut.svg (mm; esquina sup-izq = origen) y work/orn_place.json con
centro y ancho de cada uno para colocarlos con test_job (escala 1)."""
import json, math, sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mkjob import mandala, circle

HERE = os.path.dirname(os.path.abspath(__file__))
cx, cy, ang = float(sys.argv[1]), float(sys.argv[2]), float(sys.argv[3])
t = math.radians(ang)
R_DISC, R_MANDALA, HOLE_R, HOLE_AT, PITCH = 32.0, 25.0, 1.5, 29.2, 80.0

def rot(u, v):
    return cx + u * math.cos(t) - v * math.sin(t), cy + u * math.sin(t) + v * math.cos(t)

centers = [rot(u, 0) for u in (-1.5 * PITCH, -0.5 * PITCH, 0.5 * PITCH, 1.5 * PITCH)]
holes = [rot(u, -HOLE_AT) for u in (-1.5 * PITCH, -0.5 * PITCH, 0.5 * PITCH, 1.5 * PITCH)]

def scaled_mandala(x, y):
    k = R_MANDALA / 34.0
    return [[(x + (px - x) * k, y + (py - y) * k) for (px, py) in path] for path in mandala(x, y)]

def write_svg(paths, name):
    xs = [p[0] for pa in paths for p in pa]; ys = [p[1] for pa in paths for p in pa]
    x0, y0, x1, y1 = min(xs), min(ys), max(xs), max(ys)
    w, h = x1 - x0, y1 - y0
    d = " ".join("M%.4f %.4f " % (pa[0][0] - x0, pa[0][1] - y0) + " ".join("L%.4f %.4f" % (p[0] - x0, p[1] - y0) for p in pa[1:]) + " Z" for pa in paths)
    open(os.path.join(HERE, "work", name), "w").write(
        '<svg xmlns="http://www.w3.org/2000/svg" width="%.4fmm" height="%.4fmm" viewBox="0 0 %.4f %.4f"><path d="%s" fill="none" stroke="black"/></svg>\n' % (w, h, w, h, d))
    return dict(cx=(x0 + x1) / 2, cy=(y0 + y1) / 2, w=w, bbox=[x0, y0, x1, y1])

mark = [pa for (x, y) in centers for pa in scaled_mandala(x, y)]
cut = [pa for (x, y) in holes for pa in circle(x, y, HOLE_R, 72)] + [pa for (x, y) in centers for pa in circle(x, y, R_DISC, 360)]
info = dict(mark=write_svg(mark, "orn_mark.svg"), cut=write_svg(cut, "orn_cut.svg"), centers=centers, holes=holes)
json.dump(info, open(os.path.join(HERE, "work", "orn_place.json"), "w"), indent=1)
for k in ("mark", "cut"):
    b = info[k]["bbox"]
    print("%s: bbox X %.1f..%.1f  Y %.1f..%.1f  (%.1f x %.1f mm)" % (k, b[0], b[2], b[1], b[3], b[2] - b[0], b[3] - b[1]))
print("centros de los discos:", [(round(a, 1), round(b, 1)) for a, b in centers])
